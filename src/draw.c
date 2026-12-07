/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (C) 2026 ps2br.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "ps2gl/draw.h"

#include <GL/gl.h>
#include <debug.h>
#if defined(_EE)
#include <kernel.h>
#endif
#include <linmath.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "ps2gl/context.h"
#include "ps2gl/render.h"
#include "ps2gl/texture.h"
#include "ps2gl/types.h"

/** between glNewList and glEndList */
static GLboolean listCompiling;

PS2GL_HOT void
glBegin (GLenum mode)
{
    if (gl.Draw.PendingQuads)
    {
        /** more quads with the same texture: appended to the pending ones
         *  (any other state change already flushed them). Not while a
         *  display list is compiled: glEnd records the vertices given */
        if (mode == GL_QUADS && !listCompiling && gl.Caps.Texture2D == gl.Draw.PendingTexture2D
            && gl.Tex.BoundTexture == gl.Draw.PendingBoundTexture
            && gl.Draw.VertexCount <= PS2GL_DRAW_MAX_VERTICES - 64)
            return;
        PS2GL_FlushQuads ();
    }
    gl.Draw.VertexCount = 0;
    gl.Draw.CurrentMode = mode;
}

/** Vertex attributes + clip space position */
typedef struct ps2gl_xvertex_t
{
    PS2GL_Vertex V; /** attributes, Coords are replaced by window coords */
    vec4 Clip __attribute__ ((aligned (16))); /** clip space position */
    unsigned Out; /** bitmask of the clip planes the vertex is outside of */
} __attribute__ ((aligned (16))) PS2GL_XVertex;

/** the VU0 transform moves a vertex as 3 quadwords and the clip position as 1 */
_Static_assert (sizeof (PS2GL_Vertex) == 48, "PS2GL_Vertex is 3 quadwords");
_Static_assert (offsetof (PS2GL_XVertex, Clip) == 48, "Clip follows V");

static PS2GL_XVertex xverts[PS2GL_DRAW_MAX_VERTICES];

/**
 * Clipping is done against the near and far planes and a guard band
 * around the viewport. The guard band keeps the window coordinates inside
 * the range the GS can represent (12.4 fixed point around the 2048 offset)
 * while letting the GS scissor do the cheap per-pixel clipping.
 */
#define PS2GL_GUARD_BAND 4.f
#define PS2GL_CLIP_PLANES 6
/** a convex polygon clipped against 6 planes gets at most 3 + 6 vertices */
#define PS2GL_CLIP_MAX_VERTICES (3 + PS2GL_CLIP_PLANES)

/** Signed distance to a clip plane, negative means outside */
static float
PS2GL_PlaneDistance (const vec4 c, int plane)
{
    switch (plane)
    {
    case 0: /** near */
        return c[2] + c[3];
    case 1: /** far */
        return c[3] - c[2];
    case 2: /** left */
        return c[0] + PS2GL_GUARD_BAND * c[3];
    case 3: /** right */
        return PS2GL_GUARD_BAND * c[3] - c[0];
    case 4: /** bottom */
        return c[1] + PS2GL_GUARD_BAND * c[3];
    default: /** top */
        return PS2GL_GUARD_BAND * c[3] - c[1];
    }
}

static void
PS2GL_ApplyLighting (PS2GL_Vertex *v)
{
    /** Minimal directional light pointing to the viewer
     * TODO: implement glLight* / glMaterial* */
    float dot = v->Normal[2];

    if (dot < 0.f)
        dot = 0.f;

    v->Color[0] *= dot;
    v->Color[1] *= dot;
    v->Color[2] *= dot;
}

/** Clip space => window space mapping of the current viewport */
typedef struct ps2gl_window_map_t
{
    float ScaleX, OffsetX;
    float ScaleY, OffsetY; /** OpenGL is bottom-left, the GS is top-left */
} PS2GL_WindowMap;

static PS2GL_WindowMap wmap;
static GLboolean wmapValid;
static unsigned wmapSerial;

static void PS2GL_UpdateWindowMapSlow (void);

/** cheap check inlined in glEnd, the update is out of the hot section */
static inline void
PS2GL_UpdateWindowMap (void)
{
    /** the viewport is part of the state serial */
    if (wmapValid && wmapSerial == gl.Draw.StateSerial)
        return;
    PS2GL_UpdateWindowMapSlow ();
}

static void __attribute__ ((noinline))
PS2GL_UpdateWindowMapSlow (void)
{
    wmapValid = GL_TRUE;
    wmapSerial = gl.Draw.StateSerial;

    float half_w = 0.5f * gl.ViewportWidth;
    float half_h = 0.5f * gl.ViewportHeight;

    wmap.ScaleX = half_w;
    wmap.OffsetX = gl.ViewportX + half_w;
    if (gl.Fb.DrawingToTexture)
    {
        /** the first row of a texture is the bottom of the image */
        wmap.ScaleY = half_h;
        wmap.OffsetY = gl.ViewportY + half_h;
    }
    else
    {
        wmap.ScaleY = -half_h;
        wmap.OffsetY = (gl.Renderer->GetHeight (gl.Renderer) - gl.ViewportY
                        - gl.ViewportHeight)
                       + half_h;
    }
}

/** Clip space => NDC => window space, only valid when w > 0 */
static inline void
PS2GL_ProjectToWindow (PS2GL_XVertex *v)
{
    float invw = 1.f / v->Clip[3];

    v->V.Coords[0] = wmap.OffsetX + v->Clip[0] * invw * wmap.ScaleX;
    v->V.Coords[1] = wmap.OffsetY + v->Clip[1] * invw * wmap.ScaleY;
    v->V.Coords[2] = 0.5f + 0.5f * v->Clip[2] * invw;
}

/**
 * Model-View-Projection matrix, recomputed only when one of the matrices
 * changed (gl.Matrix.Serial). affine: the last row is (0, 0, 0, 1), so w is
 * always 1 (2D and orthographic projections) and the perspective divide can
 * be skipped.
 */
static struct
{
    GLboolean Valid;
    GLboolean Affine;
    unsigned Serial;
    mat4x4 MVP __attribute__ ((aligned (16)));
} mvpCache;

static void PS2GL_UpdateMVPSlow (void);

/** cheap check inlined in glEnd, the update is out of the hot section */
static inline void
PS2GL_UpdateMVP (void)
{
    if (mvpCache.Valid && mvpCache.Serial == gl.Matrix.Serial)
        return;
    PS2GL_UpdateMVPSlow ();
}

static void __attribute__ ((noinline))
PS2GL_UpdateMVPSlow (void)
{

    mvpCache.Serial = gl.Matrix.Serial;
    PS2GL_MatrixMultiply (mvpCache.MVP, gl.Matrix.Projection,
                          gl.Matrix.ModelView);

    /** linmath matrices are column major: m[column][row] */
    mvpCache.Affine = mvpCache.MVP[0][3] == 0.f && mvpCache.MVP[1][3] == 0.f
                      && mvpCache.MVP[2][3] == 0.f
                      && mvpCache.MVP[3][3] == 1.f;
    mvpCache.Valid = GL_TRUE;
}

/** Bitmask of the planes of PS2GL_PlaneDistance a clip position is outside of */
static inline unsigned
PS2GL_OutCode (float cx, float cy, float cz, float cw)
{
    float gw = PS2GL_GUARD_BAND * cw;
    unsigned code = (cz + cw < 0.f) ? 1u : 0u;
    code |= (cw - cz < 0.f) ? 2u : 0u;
    code |= (cx + gw < 0.f) ? 4u : 0u;
    code |= (gw - cx < 0.f) ? 8u : 0u;
    code |= (cy + gw < 0.f) ? 16u : 0u;
    code |= (gw - cy < 0.f) ? 32u : 0u;
    return code;
}

#if defined(_EE)

/**
 * VU0 macro mode version: the matrix product, the 6 clip tests (VCLIP)
 * and the window mapping are vector instructions run by the EE.
 * vf1-vf4: MVP columns, vf10: clip scale (1/guard band), vf11/vf12: window
 * scale/offset. Nothing else uses the VU0 registers between the asm blocks.
 */

/** VCLIP flags (+x -x +y -y +z -z) => PS2GL_OutCode bits */
static inline unsigned
PS2GL_ClipFlagsToOut (unsigned c)
{
    return ((c & 1u) << 3) | ((c & 2u) << 1) | ((c & 4u) << 3)
           | ((c & 8u) << 1) | ((c & 16u) >> 3) | ((c & 32u) >> 5);
}

/** Object space => clip space (+ window space when nothing is clipped) */
PS2GL_HOT static void
PS2GL_TransformVertices (const PS2GL_Vertex *in, PS2GL_XVertex *out, int n)
{
    static const float clipScale[4] __attribute__ ((aligned (16)))
    = { 1.f / PS2GL_GUARD_BAND, 1.f / PS2GL_GUARD_BAND, 1.f, 1.f };
    float scale[4] __attribute__ ((aligned (16)))
    = { wmap.ScaleX, wmap.ScaleY, 0.5f, 0.f };
    float offset[4] __attribute__ ((aligned (16)))
    = { wmap.OffsetX, wmap.OffsetY, 0.5f, 0.f };
    mat4x4 m __attribute__ ((aligned (16)));
    memcpy (m, mvpCache.MVP, sizeof m);
    const GLboolean affine = mvpCache.Affine;
    const GLboolean lighting = gl.Caps.Lighting;

    __asm__ volatile ("lqc2    $vf1, 0x00(%0)\n"
                      "lqc2    $vf2, 0x10(%0)\n"
                      "lqc2    $vf3, 0x20(%0)\n"
                      "lqc2    $vf4, 0x30(%0)\n"
                      "lqc2    $vf10, 0(%1)\n"
                      "lqc2    $vf11, 0(%2)\n"
                      "lqc2    $vf12, 0(%3)\n"
                      :
                      : "r"(m), "r"(clipScale), "r"(scale), "r"(offset)
                      : "memory");

    for (int i = 0; i < n; i++, in++, out++)
    {
        unsigned flags;

        /** copy the attributes, clip = MVP * (x, y, z, 1), VCLIP against
         *  (guard band * w, guard band * w, w) */
        __asm__ volatile ("lqc2    $vf5, 0x00(%1)\n"
                          "lqc2    $vf13, 0x10(%1)\n"
                          "lqc2    $vf14, 0x20(%1)\n"
                          "vmulax.xyzw  $ACC, $vf1, $vf5x\n"
                          "vmadday.xyzw $ACC, $vf2, $vf5y\n"
                          "vmaddaz.xyzw $ACC, $vf3, $vf5z\n"
                          "vmaddw.xyzw  $vf6, $vf4, $vf0w\n"
                          "sqc2    $vf5, 0x00(%2)\n"
                          "sqc2    $vf13, 0x10(%2)\n"
                          "sqc2    $vf14, 0x20(%2)\n"
                          "vmul.xyzw    $vf7, $vf6, $vf10\n"
                          "sqc2    $vf6, 0x30(%2)\n"
                          "vclipw.xyz   $vf7, $vf7w\n"
                          "vnop\n"
                          "vnop\n"
                          "vnop\n"
                          "vnop\n"
                          "cfc2    %0, $vi18\n"
                          : "=r"(flags)
                          : "r"(in), "r"(out)
                          : "memory");

        if (out->Clip[3] > 0.f)
            out->Out = PS2GL_ClipFlagsToOut (flags & 0x3f);
        else /** VCLIP compares against |w| */
            out->Out = PS2GL_OutCode (out->Clip[0], out->Clip[1],
                                      out->Clip[2], out->Clip[3]);

        if (lighting)
            PS2GL_ApplyLighting (&out->V);

        if (out->Out)
            continue;

        /** window = offset + scale * clip / w, Normal[0] (the w of the
         *  first quadword) is kept */
        if (affine)
            __asm__ volatile ("vmul.xyz     $vf8, $vf6, $vf11\n"
                              "vadd.xyz     $vf5, $vf8, $vf12\n"
                              "sqc2    $vf5, 0x00(%0)\n"
                              :
                              : "r"(out)
                              : "memory");
        else
            __asm__ volatile ("vdiv    $Q, $vf0w, $vf6w\n"
                              "vwaitq\n"
                              "vmulq.xyz    $vf8, $vf6, $Q\n"
                              "vmul.xyz     $vf8, $vf8, $vf11\n"
                              "vadd.xyz     $vf5, $vf8, $vf12\n"
                              "sqc2    $vf5, 0x00(%0)\n"
                              :
                              : "r"(out)
                              : "memory");
    }
}

#else

/** Object space => clip space (+ window space when nothing is clipped) */
PS2GL_HOT static void
PS2GL_TransformVertices (const PS2GL_Vertex *in, PS2GL_XVertex *out, int n)
{
    mat4x4 m;
    memcpy (m, mvpCache.MVP, sizeof m);
    const GLboolean affine = mvpCache.Affine;
    const GLboolean lighting = gl.Caps.Lighting;

    for (int i = 0; i < n; i++, in++, out++)
    {
        float x = in->Coords[0], y = in->Coords[1], z = in->Coords[2];
        float cx = m[0][0] * x + m[1][0] * y + m[2][0] * z + m[3][0];
        float cy = m[0][1] * x + m[1][1] * y + m[2][1] * z + m[3][1];
        float cz = m[0][2] * x + m[1][2] * y + m[2][2] * z + m[3][2];
        float cw = affine
                       ? 1.f
                       : m[0][3] * x + m[1][3] * y + m[2][3] * z + m[3][3];

        out->Clip[0] = cx;
        out->Clip[1] = cy;
        out->Clip[2] = cz;
        out->Clip[3] = cw;

        out->V = *in;
        if (lighting)
            PS2GL_ApplyLighting (&out->V);

        out->Out = PS2GL_OutCode (cx, cy, cz, cw);
        if (out->Out)
            continue;

        if (affine)
        {
            out->V.Coords[0] = wmap.OffsetX + cx * wmap.ScaleX;
            out->V.Coords[1] = wmap.OffsetY + cy * wmap.ScaleY;
            out->V.Coords[2] = 0.5f + 0.5f * cz;
        }
        else
            PS2GL_ProjectToWindow (out);
    }
}

#endif

/** out = a + (b - a) * t, for the clip position and every attribute */
static void
PS2GL_LerpVertex (PS2GL_XVertex *out, const PS2GL_XVertex *a,
                  const PS2GL_XVertex *b, float t)
{
    for (int i = 0; i < 4; i++)
        out->Clip[i] = a->Clip[i] + (b->Clip[i] - a->Clip[i]) * t;
    for (int i = 0; i < 4; i++)
        out->V.Color[i] = a->V.Color[i] + (b->V.Color[i] - a->V.Color[i]) * t;
    for (int i = 0; i < 2; i++)
        out->V.TexCoords[i]
            = a->V.TexCoords[i] + (b->V.TexCoords[i] - a->V.TexCoords[i]) * t;
    for (int i = 0; i < 3; i++)
        out->V.Normal[i]
            = a->V.Normal[i] + (b->V.Normal[i] - a->V.Normal[i]) * t;
}

/** Sutherland-Hodgman, returns the number of vertices of the clipped
 *  polygon (0 when it is completely outside) */
static int
PS2GL_ClipPolygon (PS2GL_XVertex *poly, int n, unsigned planes)
{
    PS2GL_XVertex tmp[PS2GL_CLIP_MAX_VERTICES];

    for (int p = 0; p < PS2GL_CLIP_PLANES && n > 0; p++)
    {
        if (!(planes & (1u << p)))
            continue;

        int m = 0;
        for (int i = 0; i < n; i++)
        {
            PS2GL_XVertex *a = &poly[i];
            PS2GL_XVertex *b = &poly[(i + 1) % n];
            float da = PS2GL_PlaneDistance (a->Clip, p);
            float db = PS2GL_PlaneDistance (b->Clip, p);

            /** a convex polygon gains at most one vertex per plane, but
             *  rounding can make a thin one cross a plane more than twice:
             *  never past the array (the extra vertices are dropped) */
            if (da >= 0.f && m < PS2GL_CLIP_MAX_VERTICES)
                tmp[m++] = *a;
            if ((da >= 0.f) != (db >= 0.f) && m < PS2GL_CLIP_MAX_VERTICES)
                PS2GL_LerpVertex (&tmp[m++], a, b, da / (da - db));
        }

        for (int i = 0; i < m; i++)
            poly[i] = tmp[i];
        n = m;
    }

    return n;
}

/** Texture used by the textured primitives, NULL when texturing is off */
static PS2GL_ImplTexture *
PS2GL_ActiveTexture (void)
{
    if (!gl.Caps.Texture2D || gl.Tex.BoundTexture == 0)
        return NULL;
    const PS2GL_Texture *tex = &gl.Tex.Textures[gl.Tex.BoundTexture];
    /** white * color = color: exact and faster untextured */
    return tex->IsWhite ? NULL : tex->ImplTexture;
}

/** Face culling from the signed area of a triangle in window space (Y grows
 *  downwards). Returns GL_FALSE when it is culled, otherwise the polygon mode
 *  to draw it with */
static inline GLboolean
PS2GL_FaceModeFromArea (float area, GLenum *polygon_mode)
{
    /** the screen Y axis goes down (counter clockwise is a negative area),
     *  textures are drawn without flipping */
    GLboolean ccw = gl.Fb.DrawingToTexture ? area > 0.f : area < 0.f;
    GLboolean front = (gl.Draw.FrontFace == GL_CW) ? !ccw : ccw;

    if (gl.Caps.CullFace)
    {
        if (gl.Draw.CullFaceMode == GL_FRONT_AND_BACK)
            return GL_FALSE;
        if (gl.Draw.CullFaceMode == GL_FRONT && front)
            return GL_FALSE;
        if (gl.Draw.CullFaceMode == GL_BACK && !front)
            return GL_FALSE;
    }

    *polygon_mode = front ? gl.Draw.Polygon.FrontMode : gl.Draw.Polygon.BackMode;
    return GL_TRUE;
}

static inline float
PS2GL_SignedArea (float ax, float ay, float bx, float by, float cx, float cy)
{
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

/** Face culling of a triangle in window space */
static GLboolean
PS2GL_FaceMode (const PS2GL_Vertex *a, const PS2GL_Vertex *b,
                const PS2GL_Vertex *c, GLenum *polygon_mode)
{
    return PS2GL_FaceModeFromArea (
        PS2GL_SignedArea (a->Coords[0], a->Coords[1], b->Coords[0],
                          b->Coords[1], c->Coords[0], c->Coords[1]),
        polygon_mode);
}

/** Culling + rasterization of a triangle already in window space */
PS2GL_HOT static void
PS2GL_RasterTriangle (PS2GL_Vertex *a, PS2GL_Vertex *b, PS2GL_Vertex *c)
{
    GLenum polygon_mode;
    if (!PS2GL_FaceMode (a, b, c, &polygon_mode))
        return;

    switch (polygon_mode)
    {
    case GL_FILL:
    {
        PS2GL_ImplTexture *texture = PS2GL_ActiveTexture ();
        if (texture)
            gl.Renderer->DrawFilledTexturedTriangle (
                gl.Renderer, gl.Draw.CurrentShadeModel, a, b, c, texture);
        else
            gl.Renderer->DrawFilledTriangle (
                gl.Renderer, gl.Draw.CurrentShadeModel, a, b, c);
        break;
    }
    case GL_LINE:
        gl.Renderer->DrawLine (gl.Renderer, gl.Draw.CurrentShadeModel, a, b);
        gl.Renderer->DrawLine (gl.Renderer, gl.Draw.CurrentShadeModel, b, c);
        gl.Renderer->DrawLine (gl.Renderer, gl.Draw.CurrentShadeModel, c, a);
        break;
    default:
        /** TODO: GL_POINT polygon mode */
        break;
    }
}

static inline u32
PS2GL_FloatBits (float f)
{
    union { float f; u32 u; } x = { .f = f };
    return x.u;
}

static inline float
PS2GL_BitsFloat (u32 u)
{
    union { u32 u; float f; } x = { .u = u };
    return x.f;
}

static inline GLboolean
PS2GL_SameColor (const PS2GL_Vertex *a, const PS2GL_Vertex *b)
{
    return a->Color[0] == b->Color[0] && a->Color[1] == b->Color[1]
           && a->Color[2] == b->Color[2] && a->Color[3] == b->Color[3];
}

/**
 * A quad that is an axis aligned rectangle on the screen, with a constant
 * depth and color and a texture mapping that doesn't rotate, is drawn as a
 * single GS sprite instead of two triangles (2D sprites, text, rectangles).
 * Returns GL_FALSE when the quad must be drawn as triangles.
 */
PS2GL_HOT static GLboolean
PS2GL_TryDrawSprite (PS2GL_XVertex *q)
{
    if (!gl.Renderer->DrawSprite || (q[0].Out | q[1].Out | q[2].Out | q[3].Out))
        return GL_FALSE;

    const PS2GL_Vertex *a = &q[0].V, *b = &q[1].V, *c = &q[2].V, *d = &q[3].V;
    PS2GL_ImplTexture *texture = PS2GL_ActiveTexture ();

    if (a->Coords[2] != b->Coords[2] || a->Coords[2] != c->Coords[2]
        || a->Coords[2] != d->Coords[2])
        return GL_FALSE;

    if (a->Coords[0] == b->Coords[0] && b->Coords[1] == c->Coords[1]
        && c->Coords[0] == d->Coords[0] && d->Coords[1] == a->Coords[1])
    {
        /** a-b and c-d are vertical edges, b-c and d-a horizontal ones */
        if (texture
            && (a->TexCoords[0] != b->TexCoords[0]
                || c->TexCoords[0] != d->TexCoords[0]
                || b->TexCoords[1] != c->TexCoords[1]
                || d->TexCoords[1] != a->TexCoords[1]))
            return GL_FALSE;
    }
    else if (a->Coords[1] == b->Coords[1] && b->Coords[0] == c->Coords[0]
             && c->Coords[1] == d->Coords[1] && d->Coords[0] == a->Coords[0])
    {
        /** a-b and c-d are horizontal edges, b-c and d-a vertical ones */
        if (texture
            && (a->TexCoords[1] != b->TexCoords[1]
                || c->TexCoords[1] != d->TexCoords[1]
                || b->TexCoords[0] != c->TexCoords[0]
                || d->TexCoords[0] != a->TexCoords[0]))
            return GL_FALSE;
    }
    else
        return GL_FALSE;

    /** OpenGL flat shaded quads use the color of their last vertex */
    if (gl.Draw.CurrentShadeModel != GL_FLAT
        && (!PS2GL_SameColor (a, b) || !PS2GL_SameColor (a, c)
            || !PS2GL_SameColor (a, d)))
        return GL_FALSE;

    GLenum polygon_mode;
    if (!PS2GL_FaceMode (a, b, c, &polygon_mode))
        return GL_TRUE; /** culled */
    if (polygon_mode != GL_FILL)
        return GL_FALSE;

    /** a and c are opposite corners: top-left/bottom-right sprite corners */
    PS2GL_Vertex tl = *d, br = *d;
    GLboolean ax = a->Coords[0] <= c->Coords[0];
    GLboolean ay = a->Coords[1] <= c->Coords[1];

    tl.Coords[0] = ax ? a->Coords[0] : c->Coords[0];
    br.Coords[0] = ax ? c->Coords[0] : a->Coords[0];
    tl.Coords[1] = ay ? a->Coords[1] : c->Coords[1];
    br.Coords[1] = ay ? c->Coords[1] : a->Coords[1];
    tl.TexCoords[0] = ax ? a->TexCoords[0] : c->TexCoords[0];
    br.TexCoords[0] = ax ? c->TexCoords[0] : a->TexCoords[0];
    tl.TexCoords[1] = ay ? a->TexCoords[1] : c->TexCoords[1];
    br.TexCoords[1] = ay ? c->TexCoords[1] : a->TexCoords[1];

    if (tl.Coords[0] < br.Coords[0] && tl.Coords[1] < br.Coords[1])
        gl.Renderer->DrawSprite (gl.Renderer, &tl, &br, texture);

    return GL_TRUE;
}

PS2GL_HOT static void
PS2GL_DrawTriangle (PS2GL_XVertex *xa, PS2GL_XVertex *xb, PS2GL_XVertex *xc)
{
    /** fast paths: fully inside, or fully outside of the same plane */
    if (!(xa->Out | xb->Out | xc->Out))
    {
        PS2GL_RasterTriangle (&xa->V, &xb->V, &xc->V);
        return;
    }
    if (xa->Out & xb->Out & xc->Out)
        return;

    PS2GL_XVertex poly[PS2GL_CLIP_MAX_VERTICES] = { *xa, *xb, *xc };
    int n = PS2GL_ClipPolygon (poly, 3, xa->Out | xb->Out | xc->Out);

    for (int i = 0; i < n; i++)
        PS2GL_ProjectToWindow (&poly[i]);

    /** OpenGL flat shading uses the color of the last vertex */
    if (gl.Draw.CurrentShadeModel == GL_FLAT)
        for (int i = 0; i < n; i++)
            for (int k = 0; k < 4; k++)
                poly[i].V.Color[k] = xc->V.Color[k];

    for (int i = 1; i + 1 < n; i++)
        PS2GL_RasterTriangle (&poly[0].V, &poly[i].V, &poly[i + 1].V);
}

static void
PS2GL_DrawLine (PS2GL_XVertex *xa, PS2GL_XVertex *xb)
{
    if (xa->Out & xb->Out)
        return;

    PS2GL_XVertex a = *xa, b = *xb;

    if (xa->Out | xb->Out)
    {
        /** parametric clipping of the segment against each plane */
        float t0 = 0.f, t1 = 1.f;
        unsigned planes = xa->Out | xb->Out;

        for (int p = 0; p < PS2GL_CLIP_PLANES; p++)
        {
            if (!(planes & (1u << p)))
                continue;

            float da = PS2GL_PlaneDistance (xa->Clip, p);
            float db = PS2GL_PlaneDistance (xb->Clip, p);
            float t = da / (da - db);

            if (da < 0.f)
                t0 = t > t0 ? t : t0;
            else
                t1 = t < t1 ? t : t1;
        }

        if (t0 >= t1)
            return;

        PS2GL_LerpVertex (&a, xa, xb, t0);
        PS2GL_LerpVertex (&b, xa, xb, t1);
        PS2GL_ProjectToWindow (&a);
        PS2GL_ProjectToWindow (&b);
    }

    gl.Renderer->DrawLine (gl.Renderer, gl.Draw.CurrentShadeModel, &a.V,
                           &b.V);
}

/** Quad transform of PS2GL_DrawQuadsAffine: clip and window space of 4
 *  vertices, returns non zero when one is outside of the clip volume
 *  (|x|, |y| > guard band, |z| > 1, w is 1) */
#if defined(_EE)

/** VU0 constants (same registers as PS2GL_TransformVertices) */
static inline void
PS2GL_QuadSetup (void)
{
    static const float clipScale[4] __attribute__ ((aligned (16)))
    = { 1.f / PS2GL_GUARD_BAND, 1.f / PS2GL_GUARD_BAND, 1.f, 1.f };
    float scale[4] __attribute__ ((aligned (16)))
    = { wmap.ScaleX, wmap.ScaleY, 0.5f, 0.f };
    float offset[4] __attribute__ ((aligned (16)))
    = { wmap.OffsetX, wmap.OffsetY, 0.5f, 0.f };
    mat4x4 m __attribute__ ((aligned (16)));
    memcpy (m, mvpCache.MVP, sizeof m);

    __asm__ volatile ("lqc2    $vf1, 0x00(%0)\n"
                      "lqc2    $vf2, 0x10(%0)\n"
                      "lqc2    $vf3, 0x20(%0)\n"
                      "lqc2    $vf4, 0x30(%0)\n"
                      "lqc2    $vf10, 0(%1)\n"
                      "lqc2    $vf11, 0(%2)\n"
                      "lqc2    $vf12, 0(%3)\n"
                      :
                      : "r"(m), "r"(clipScale), "r"(scale), "r"(offset)
                      : "memory");
}

#define PS2GL_QUAD_VERTEX(in, out)                                             \
    "lqc2    $vf5, " in "(%1)\n"                                               \
    "vmulax.xyzw  $ACC, $vf1, $vf5x\n"                                         \
    "vmadday.xyzw $ACC, $vf2, $vf5y\n"                                         \
    "vmaddaz.xyzw $ACC, $vf3, $vf5z\n"                                         \
    "vmaddw.xyzw  $vf6, $vf4, $vf0w\n"                                         \
    "vmul.xyzw    $vf7, $vf6, $vf10\n"                                         \
    "vmul.xyz     $vf8, $vf6, $vf11\n"                                         \
    "sqc2    $vf6, " out "(%2)\n"                                              \
    "vclipw.xyz   $vf7, $vf7w\n"                                               \
    "vadd.xyz     $vf9, $vf8, $vf12\n"                                         \
    "sqc2    $vf9, " out "(%3)\n"

static inline u32
PS2GL_QuadTransform (const PS2GL_Vertex *v, u32 clip[4][4], float win[4][4])
{
    u32 flags;
    /** VCLIP shifts the flags of the previous vertices up: 6 bits each */
    __asm__ volatile (PS2GL_QUAD_VERTEX ("0", "0x00")
                      PS2GL_QUAD_VERTEX ("48", "0x10")
                      PS2GL_QUAD_VERTEX ("96", "0x20")
                      PS2GL_QUAD_VERTEX ("144", "0x30")
                      "vnop\n"
                      "vnop\n"
                      "vnop\n"
                      "vnop\n"
                      "cfc2    %0, $vi18\n"
                      : "=r"(flags)
                      : "r"(v), "r"(clip), "r"(win)
                      : "memory");
    return flags & 0xffffff;
}

#else

static inline void
PS2GL_QuadSetup (void)
{
}

static inline u32
PS2GL_QuadTransform (const PS2GL_Vertex *v, u32 clip[4][4], float win[4][4])
{
    const mat4x4 *mvp = (const mat4x4 *)&mvpCache.MVP;
    const u32 gbits = PS2GL_FloatBits (PS2GL_GUARD_BAND),
              onebits = PS2GL_FloatBits (1.f);
    u32 outside = 0;

    for (int k = 0; k < 4; k++)
    {
        float x = v[k].Coords[0], y = v[k].Coords[1], z = v[k].Coords[2];
        float cx = (*mvp)[0][0] * x + (*mvp)[1][0] * y + (*mvp)[2][0] * z + (*mvp)[3][0];
        float cy = (*mvp)[0][1] * x + (*mvp)[1][1] * y + (*mvp)[2][1] * z + (*mvp)[3][1];
        float cz = (*mvp)[0][2] * x + (*mvp)[1][2] * y + (*mvp)[2][2] * z + (*mvp)[3][2];
        clip[k][0] = PS2GL_FloatBits (cx);
        clip[k][1] = PS2GL_FloatBits (cy);
        clip[k][2] = PS2GL_FloatBits (cz);
        win[k][0] = wmap.OffsetX + cx * wmap.ScaleX;
        win[k][1] = wmap.OffsetY + cy * wmap.ScaleY;
        win[k][2] = 0.5f + 0.5f * cz;
        /** NaN is outside */
        outside |= ((clip[k][0] & 0x7fffffff) > gbits)
                   | ((clip[k][1] & 0x7fffffff) > gbits)
                   | ((clip[k][2] & 0x7fffffff) > onebits);
    }
    return outside;
}

#endif

/**
 * GL_QUADS with an affine Model-View-Projection (2D, orthographic) and no
 * lighting: the common case of raylib sprites, text and rectangles, drawn
 * one quad per glBegin/glEnd. Each quad is transformed, checked and sent as
 * a sprite in one go, without the generic per vertex work. Quads that are
 * not screen aligned rectangles go through the generic path.
 */
PS2GL_HOT static void
PS2GL_DrawQuadsAffine (const PS2GL_Vertex *v, int n)
{
    PS2GL_ImplTexture *texture = PS2GL_ActiveTexture ();
    const GLboolean flat = gl.Draw.CurrentShadeModel == GL_FLAT;

    /** The checks compare the bits of the floats as integers, without
     *  the compare + branch of each float comparison on the EE. Bits are
     *  only equal for equal floats: at worst (0 vs -0) a quad that could
     *  be a sprite goes through the generic path, drawn the same */
    u32 clip[4][4] __attribute__ ((aligned (16)));
    float win[4][4] __attribute__ ((aligned (16)));
    PS2GL_QuadSetup ();

    for (int i = 0; i + 3 < n; i += 4, v += 4)
    {
        u32 outside = PS2GL_QuadTransform (v, clip, win);
        const u32 cx[4] = { clip[0][0], clip[1][0], clip[2][0], clip[3][0] };
        const u32 cy[4] = { clip[0][1], clip[1][1], clip[2][1], clip[3][1] };
        const u32 cz[4] = { clip[0][2], clip[1][2], clip[2][2], clip[3][2] };

        const PS2GL_Vertex *a = &v[0], *b = &v[1], *c = &v[2], *d = &v[3];
        GLboolean sprite
            = !(outside | (cz[0] ^ cz[1]) | (cz[0] ^ cz[2]) | (cz[0] ^ cz[3]));

        /** a-b vertical (vertical == GL_TRUE) or horizontal, the edges
         *  alternate around the rectangle */
        GLboolean vertical = GL_FALSE;
        if (sprite)
        {
            if (!((cx[0] ^ cx[1]) | (cy[1] ^ cy[2]) | (cx[2] ^ cx[3])
                  | (cy[3] ^ cy[0])))
                vertical = GL_TRUE;
            else if ((cy[0] ^ cy[1]) | (cx[1] ^ cx[2]) | (cy[2] ^ cy[3])
                     | (cx[3] ^ cx[0]))
                sprite = GL_FALSE;
        }

        if (sprite && texture)
        {
            /** u must only depend on x and v on y */
            int s = vertical ? 0 : 1, t = vertical ? 1 : 0;
            const u32 *ta = (const u32 *)a->TexCoords, *tb = (const u32 *)b->TexCoords,
                      *tc = (const u32 *)c->TexCoords, *td = (const u32 *)d->TexCoords;
            sprite = !((ta[s] ^ tb[s]) | (tc[s] ^ td[s]) | (tb[t] ^ tc[t])
                       | (td[t] ^ ta[t]));
        }

        if (sprite && !flat)
        {
            const u32 *ca = (const u32 *)a->Color, *cb = (const u32 *)b->Color,
                      *cc = (const u32 *)c->Color, *cd = (const u32 *)d->Color;
            u32 diff = 0;
            for (int k = 0; k < 4; k++)
                diff |= (ca[k] ^ cb[k]) | (ca[k] ^ cc[k]) | (ca[k] ^ cd[k]);
            sprite = !diff;
        }

        if (sprite)
        {
            /** window space */
            float ax = win[0][0], ay = win[0][1];
            float bx = win[1][0], by = win[1][1];
            float cxw = win[2][0], cyw = win[2][1];

            GLenum polygon_mode;
            if (!PS2GL_FaceModeFromArea (
                    PS2GL_SignedArea (ax, ay, bx, by, cxw, cyw),
                    &polygon_mode))
                continue; /** culled */

            if (polygon_mode == GL_FILL)
            {
                /** a and c are opposite corners */
                PS2GL_Vertex tl, br;
                GLboolean lx = ax <= cxw, ly = ay <= cyw;

                tl.Coords[0] = lx ? ax : cxw;
                br.Coords[0] = lx ? cxw : ax;
                tl.Coords[1] = ly ? ay : cyw;
                br.Coords[1] = ly ? cyw : ay;
                tl.Coords[2] = br.Coords[2] = win[0][2];
                tl.TexCoords[0] = lx ? a->TexCoords[0] : c->TexCoords[0];
                br.TexCoords[0] = lx ? c->TexCoords[0] : a->TexCoords[0];
                tl.TexCoords[1] = ly ? a->TexCoords[1] : c->TexCoords[1];
                br.TexCoords[1] = ly ? c->TexCoords[1] : a->TexCoords[1];
                /** OpenGL flat shaded quads use the color of the last vertex */
                for (int k = 0; k < 4; k++)
                    br.Color[k] = d->Color[k];

                if (tl.Coords[0] < br.Coords[0] && tl.Coords[1] < br.Coords[1])
                    gl.Renderer->DrawSprite (gl.Renderer, &tl, &br, texture);
                continue;
            }
        }

        /** generic path */
        PS2GL_XVertex *q = xverts;
        PS2GL_TransformVertices (v, q, 4);
        PS2GL_DrawTriangle (&q[0], &q[1], &q[2]);
        PS2GL_DrawTriangle (&q[0], &q[2], &q[3]);
        PS2GL_QuadSetup ();
    }
}

/** Render state last sent to the renderer, only changes are sent */
typedef struct ps2gl_render_state_t
{
    GLboolean Scissor;
    GLint ScissorX, ScissorY;
    GLsizei ScissorWidth, ScissorHeight;
    GLboolean DepthMask;
    GLenum DepthFunc;
    GLboolean DepthTest;
    GLboolean Blend;
    GLenum BlendSrc, BlendDst, BlendEquation;
    GLboolean AlphaTest;
    GLenum AlphaFunc;
    GLclampf AlphaRef;
} PS2GL_RenderState;

static PS2GL_RenderState appliedState;
static GLboolean appliedStateValid;
static unsigned appliedStateSerial;

void
PS2GL_InvalidateDrawCaches (void)
{
    appliedStateValid = GL_FALSE;
    wmapValid = GL_FALSE;
    mvpCache.Valid = GL_FALSE;
}

static void PS2GL_ApplyRenderStateSlow (void);

/** cheap check inlined in glEnd, the update is out of the hot section */
static inline void
PS2GL_ApplyRenderState (void)
{
    if (appliedStateValid && appliedStateSerial == gl.Draw.StateSerial)
        return;
    PS2GL_ApplyRenderStateSlow ();
}

static void __attribute__ ((noinline))
PS2GL_ApplyRenderStateSlow (void)
{
    appliedStateSerial = gl.Draw.StateSerial;

    PS2GL_RenderState s;
    memset (&s, 0, sizeof s); /** padding takes part in the memcmp */

    s.Scissor = gl.Caps.Scissor;
    if (s.Scissor)
    {
        /** OpenGL scissor origin is bottom-left */
        s.ScissorX = gl.Draw.Scissor.X;
        s.ScissorY = gl.Fb.DrawingToTexture
                         ? gl.Draw.Scissor.Y
                         : gl.Renderer->GetHeight (gl.Renderer)
                               - gl.Draw.Scissor.Y - gl.Draw.Scissor.Height;
        s.ScissorWidth = gl.Draw.Scissor.Width;
        s.ScissorHeight = gl.Draw.Scissor.Height;
    }
    s.DepthMask = gl.Caps.DepthBufferWriteEnable;
    s.DepthFunc = gl.Draw.CurrentDepthFunc;
    s.DepthTest = gl.Caps.DepthTest;
    s.Blend = gl.Caps.Blend;
    s.BlendSrc = gl.Draw.BlendSrc;
    s.BlendDst = gl.Draw.BlendDst;
    s.BlendEquation = gl.Draw.BlendEquation;
    s.AlphaTest = gl.Caps.AlphaTest;
    s.AlphaFunc = gl.Draw.AlphaFunc;
    s.AlphaRef = gl.Draw.AlphaRef;

    if (appliedStateValid && !memcmp (&s, &appliedState, sizeof s))
        return;

    if (s.Scissor)
        gl.Renderer->SetScissor (gl.Renderer, s.ScissorX, s.ScissorY,
                                 s.ScissorWidth, s.ScissorHeight);
    else
        gl.Renderer->ResetScissor (gl.Renderer);

    gl.Renderer->SetDepthMask (gl.Renderer, s.DepthMask);
    gl.Renderer->SetDepthFunc (gl.Renderer, s.DepthFunc);
    gl.Renderer->EnableDepthTest (gl.Renderer, s.DepthTest);
    gl.Renderer->SetBlend (gl.Renderer, s.Blend, s.BlendSrc, s.BlendDst,
                          s.BlendEquation);
    gl.Renderer->SetAlphaTest (gl.Renderer, s.AlphaTest, s.AlphaFunc,
                               s.AlphaRef);

    appliedState = s;
    appliedStateValid = GL_TRUE;
}

/** Draws the first n vertices of xverts (transformed) as primitives of mode */
static void
PS2GL_DrawXVertices (GLenum mode, int n)
{
    switch (mode)
    {
    case GL_TRIANGLES:
        for (int i = 0; i + 2 < n; i += 3)
            PS2GL_DrawTriangle (&xverts[i], &xverts[i + 1], &xverts[i + 2]);
        break;
    case GL_TRIANGLE_STRIP:
        for (int i = 0; i + 2 < n; i++)
        {
            /** keep the winding consistent */
            if (i & 1)
                PS2GL_DrawTriangle (&xverts[i + 1], &xverts[i],
                                    &xverts[i + 2]);
            else
                PS2GL_DrawTriangle (&xverts[i], &xverts[i + 1],
                                    &xverts[i + 2]);
        }
        break;
    case GL_TRIANGLE_FAN:
    case GL_POLYGON:
        for (int i = 1; i + 1 < n; i++)
            PS2GL_DrawTriangle (&xverts[0], &xverts[i], &xverts[i + 1]);
        break;
    case GL_QUADS:
        for (int i = 0; i + 3 < n; i += 4)
        {
            if (PS2GL_TryDrawSprite (&xverts[i]))
                continue;
            PS2GL_DrawTriangle (&xverts[i], &xverts[i + 1], &xverts[i + 2]);
            PS2GL_DrawTriangle (&xverts[i], &xverts[i + 2], &xverts[i + 3]);
        }
        break;
    case GL_QUAD_STRIP:
        for (int i = 0; i + 3 < n; i += 2)
        {
            PS2GL_DrawTriangle (&xverts[i], &xverts[i + 1], &xverts[i + 3]);
            PS2GL_DrawTriangle (&xverts[i], &xverts[i + 3], &xverts[i + 2]);
        }
        break;
    case GL_LINES:
        for (int i = 0; i + 1 < n; i += 2)
            PS2GL_DrawLine (&xverts[i], &xverts[i + 1]);
        break;
    case GL_LINE_STRIP:
/** the ps2sdk-ports GL/gl.h defines GL_LINE_LOOP as GL_LINE_STRIP */
#if GL_LINE_LOOP != GL_LINE_STRIP
    case GL_LINE_LOOP:
#endif
        for (int i = 0; i + 1 < n; i++)
            PS2GL_DrawLine (&xverts[i], &xverts[i + 1]);
        if (GL_LINE_LOOP != GL_LINE_STRIP
            && mode == GL_LINE_LOOP && n > 2)
            PS2GL_DrawLine (&xverts[n - 1], &xverts[0]);
        break;
    default:
        /** TODO: GL_POINTS */
        break;
    }
}


/**
 * Renderer side transform (DrawTransformed, the VU1): glEnd only checks,
 * for chunks of at most PS2GL_TRANSFORMED_MAX_VERTICES vertices, that the
 * bounding box of the chunk is inside the guard band (nothing to clip). A
 * chunk outside of one plane is skipped, a chunk that crosses a plane goes
 * through the EE path, which clips.
 */
static GLboolean
PS2GL_CanDrawTransformed (void)
{
    return gl.Renderer->DrawTransformed && !gl.Caps.Lighting
           && gl.Draw.Polygon.FrontMode == GL_FILL
           && gl.Draw.Polygon.BackMode == GL_FILL
           && !(gl.Caps.CullFace && gl.Draw.CullFaceMode == GL_FRONT_AND_BACK);
}

/** Factor of PS2GL_TransformParams.Cull, see PS2GL_FaceModeFromArea */
static float
PS2GL_CullFactor (void)
{
    if (!gl.Caps.CullFace)
        return 0.f;
    /** a front face has a negative window area */
    GLboolean frontNegative
        = !gl.Fb.DrawingToTexture != (gl.Draw.FrontFace == GL_CW);
    GLboolean back = gl.Draw.CullFaceMode == GL_BACK;
    return (frontNegative == back) ? -1.f : 1.f;
}

#define PS2GL_BOUNDS_INSIDE 0
#define PS2GL_BOUNDS_OUTSIDE 1
#define PS2GL_BOUNDS_CROSSES 2

/** Where the box [lo, hi] (x, y, z, 16 byte aligned) is, in clip space */
static int
PS2GL_BoxClass (const float *lo, const float *hi)
{
    /** the 8 corners of the box in clip space */
    float corner[8][4] __attribute__ ((aligned (16)));

#if defined(_EE)
    /** corner = MVP column 0 * x + column 1 * y + (column 2 * z + column 3)
     *  with x, y, z the min (vf20) or max (vf21): 6 products, 12 sums */
    __asm__ volatile ("lqc2    $vf20, 0(%2)\n"
                      "lqc2    $vf21, 0(%3)\n"
                      "lqc2    $vf15, 0x00(%1)\n"
                      "lqc2    $vf16, 0x10(%1)\n"
                      "lqc2    $vf17, 0x20(%1)\n"
                      "lqc2    $vf18, 0x30(%1)\n"
                      "vmulx.xyzw   $vf22, $vf15, $vf20x\n"
                      "vmulx.xyzw   $vf23, $vf15, $vf21x\n"
                      "vmuly.xyzw   $vf24, $vf16, $vf20y\n"
                      "vmuly.xyzw   $vf25, $vf16, $vf21y\n"
                      "vmulaw.xyzw  $ACC, $vf18, $vf0w\n"
                      "vmaddz.xyzw  $vf26, $vf17, $vf20z\n"
                      "vmulaw.xyzw  $ACC, $vf18, $vf0w\n"
                      "vmaddz.xyzw  $vf27, $vf17, $vf21z\n"
                      "vadd.xyzw    $vf28, $vf22, $vf24\n"
                      "vadd.xyzw    $vf29, $vf23, $vf24\n"
                      "vadd.xyzw    $vf30, $vf22, $vf25\n"
                      "vadd.xyzw    $vf31, $vf23, $vf25\n"
                      "vadd.xyzw    $vf19, $vf28, $vf26\n"
                      "sqc2    $vf19, 0x00(%0)\n"
                      "vadd.xyzw    $vf19, $vf29, $vf26\n"
                      "sqc2    $vf19, 0x10(%0)\n"
                      "vadd.xyzw    $vf19, $vf30, $vf26\n"
                      "sqc2    $vf19, 0x20(%0)\n"
                      "vadd.xyzw    $vf19, $vf31, $vf26\n"
                      "sqc2    $vf19, 0x30(%0)\n"
                      "vadd.xyzw    $vf19, $vf28, $vf27\n"
                      "sqc2    $vf19, 0x40(%0)\n"
                      "vadd.xyzw    $vf19, $vf29, $vf27\n"
                      "sqc2    $vf19, 0x50(%0)\n"
                      "vadd.xyzw    $vf19, $vf30, $vf27\n"
                      "sqc2    $vf19, 0x60(%0)\n"
                      "vadd.xyzw    $vf19, $vf31, $vf27\n"
                      "sqc2    $vf19, 0x70(%0)\n"
                      :
                      : "r"(corner), "r"(mvpCache.MVP), "r"(lo), "r"(hi)
                      : "memory");
#else
    const float (*m)[4] = (const float (*)[4])mvpCache.MVP;
    for (int c = 0; c < 8; c++)
    {
        float x = (c & 1) ? hi[0] : lo[0];
        float y = (c & 2) ? hi[1] : lo[1];
        float z = (c & 4) ? hi[2] : lo[2];
        for (int r = 0; r < 4; r++)
            corner[c][r] = m[0][r] * x + m[1][r] * y + m[2][r] * z + m[3][r];
    }
#endif

    unsigned all = 63, any = 0;
    for (int c = 0; c < 8; c++)
    {
        unsigned code = PS2GL_OutCode (corner[c][0], corner[c][1],
                                       corner[c][2], corner[c][3]);
        all &= code;
        any |= code;
    }
    if (!any)
        return PS2GL_BOUNDS_INSIDE;
    return all ? PS2GL_BOUNDS_OUTSIDE : PS2GL_BOUNDS_CROSSES;
}

/** The bounding box of n vertices, into lo and hi (16 byte aligned) */
static void
PS2GL_VertexBounds (const PS2GL_Vertex *v, int n, float *lo, float *hi)
{
#if defined(_EE)
    /** VU0 macro mode: one load, one min and one max per vertex */
    __asm__ volatile ("lqc2    $vf20, 0(%0)\n"
                      "vmove.xyz $vf21, $vf20\n"
                      :
                      : "r"(v)
                      : "memory");
    for (int i = 1; i < n; i++)
        __asm__ volatile ("lqc2    $vf22, 0(%0)\n"
                          "vmini.xyz $vf20, $vf20, $vf22\n"
                          "vmax.xyz $vf21, $vf21, $vf22\n"
                          :
                          : "r"(&v[i])
                          : "memory");
    __asm__ volatile ("sqc2    $vf20, 0(%0)\n"
                      "sqc2    $vf21, 0(%1)\n"
                      :
                      : "r"(lo), "r"(hi)
                      : "memory");
#else
    for (int k = 0; k < 3; k++)
        lo[k] = hi[k] = v[0].Coords[k];
    for (int i = 1; i < n; i++)
        for (int k = 0; k < 3; k++)
        {
            float c = v[i].Coords[k];
            lo[k] = c < lo[k] ? c : lo[k];
            hi[k] = c > hi[k] ? c : hi[k];
        }
#endif
}

/** Where the bounding box of n vertices is, in clip space */
static int
PS2GL_BoundsClass (const PS2GL_Vertex *v, int n)
{
    float lo[4] __attribute__ ((aligned (16)));
    float hi[4] __attribute__ ((aligned (16)));
    PS2GL_VertexBounds (v, n, lo, hi);
    return PS2GL_BoxClass (lo, hi);
}

/** The parameters of DrawTransformed for the current state */
static void
PS2GL_TransformParamsInit (PS2GL_TransformParams *params)
{
    params->MVP = (const float *)mvpCache.MVP;
    params->ScaleX = wmap.ScaleX;
    params->ScaleY = wmap.ScaleY;
    params->OffsetX = wmap.OffsetX;
    params->OffsetY = wmap.OffsetY;
    params->Cull = PS2GL_CullFactor ();
    params->ShadeModel = gl.Draw.CurrentShadeModel;
    params->Texture = PS2GL_ActiveTexture ();
}

static void
PS2GL_DrawTransformedChunks (GLenum mode, int n)
{
    int per = mode == GL_QUADS ? 4 : 3;
    int chunk = PS2GL_TRANSFORMED_MAX_VERTICES / per * per;
    n -= n % per;

    PS2GL_TransformParams params;
    PS2GL_TransformParamsInit (&params);

    for (int start = 0; start < n; start += chunk)
    {
        int count = n - start < chunk ? n - start : chunk;
        const PS2GL_Vertex *v = &gl.Draw.Vertices[start];
        int bounds = PS2GL_BoundsClass (v, count);

        if (bounds == PS2GL_BOUNDS_OUTSIDE)
            continue;
        if (bounds == PS2GL_BOUNDS_INSIDE
            && gl.Renderer->DrawTransformed (gl.Renderer, mode, v, count,
                                             &params))
            continue;

        PS2GL_TransformVertices (v, xverts, count);
        PS2GL_DrawXVertices (mode, count);
    }
}

/** Draws the pending quads with the texture they were given with (the
 *  rest of the state can't have changed: changes flush them first) */
void
PS2GL_FlushQuads (void)
{
    int n = gl.Draw.VertexCount;
    gl.Draw.VertexCount = 0;
    gl.Draw.PendingQuads = GL_FALSE;

    GLboolean texture2D = gl.Caps.Texture2D;
    GLuint bound = gl.Tex.BoundTexture;
    gl.Caps.Texture2D = gl.Draw.PendingTexture2D;
    gl.Tex.BoundTexture = gl.Draw.PendingBoundTexture;

    PS2GL_DrawQuadsAffine (gl.Draw.Vertices, n);

    gl.Caps.Texture2D = texture2D;
    gl.Tex.BoundTexture = bound;
}

static void PS2GL_ListRecord (GLenum mode, const PS2GL_Vertex *v, int n);
static GLboolean PS2GL_ListRecordCompact (GLenum mode, GLint first,
                                          const GLvoid *indices, GLenum type,
                                          GLsizei count);
static GLboolean PS2GL_ListCompileOnly (void);

/** glEnd without the display list recording */
PS2GL_HOT static void
PS2GL_End (void)
{
    int n = gl.Draw.VertexCount;
    gl.Draw.VertexCount = 0;

    if (n <= 0)
        return;

    PS2GL_ApplyRenderState ();
    PS2GL_UpdateMVP ();
    PS2GL_UpdateWindowMap ();

    if (gl.Draw.CurrentMode == GL_QUADS && mvpCache.Affine
        && !gl.Caps.Lighting && gl.Renderer->DrawSprite)
    {
        /** drawn by PS2GL_FlushQuads, together with the next ones */
        gl.Draw.VertexCount = n;
        gl.Draw.PendingQuads = GL_TRUE;
        gl.Draw.PendingTexture2D = gl.Caps.Texture2D;
        gl.Draw.PendingBoundTexture = gl.Tex.BoundTexture;
        return;
    }

    if ((gl.Draw.CurrentMode == GL_TRIANGLES || gl.Draw.CurrentMode == GL_QUADS)
        && PS2GL_CanDrawTransformed ())
    {
        PS2GL_DrawTransformedChunks (gl.Draw.CurrentMode, n);
        return;
    }

    PS2GL_TransformVertices (gl.Draw.Vertices, xverts, n);
    PS2GL_DrawXVertices (gl.Draw.CurrentMode, n);
}

PS2GL_HOT void
glEnd (void)
{
    if (gl.Draw.CurrentMode == GL_QUADS)
    {
        /** an incomplete quad is dropped, the next ones stay aligned */
        gl.Draw.VertexCount &= ~3;
        if (gl.Draw.PendingQuads)
            return;
    }

    if (__builtin_expect (listCompiling, 0))
    {
        PS2GL_ListRecord (gl.Draw.CurrentMode, gl.Draw.Vertices,
                          gl.Draw.VertexCount);
        if (PS2GL_ListCompileOnly ())
        {
            gl.Draw.VertexCount = 0;
            return;
        }
    }
    PS2GL_End ();
}

/** Reads a component of a client array converting it to float.
 *  normalize: integer types are mapped to [0, 1] (colors) */
static GLfloat
PS2GL_ReadComponent (const char *p, GLenum type, int i, GLboolean normalize)
{
    switch (type)
    {
    case GL_UNSIGNED_BYTE:
        return normalize ? ((const GLubyte *)p)[i] / 255.f
                         : ((const GLubyte *)p)[i];
    case GL_BYTE:
        return normalize ? ((const GLbyte *)p)[i] / 127.f
                         : ((const GLbyte *)p)[i];
    case GL_UNSIGNED_SHORT:
        return normalize ? ((const GLushort *)p)[i] / 65535.f
                         : ((const GLushort *)p)[i];
    case GL_SHORT:
        return normalize ? ((const GLshort *)p)[i] / 32767.f
                         : ((const GLshort *)p)[i];
    case GL_INT:
        return ((const GLint *)p)[i];
    case GL_DOUBLE:
        return ((const GLdouble *)p)[i];
    case GL_FLOAT:
    default:
        return ((const GLfloat *)p)[i];
    }
}

static size_t
PS2GL_TypeSize (GLenum type)
{
    switch (type)
    {
    case GL_UNSIGNED_BYTE:
    case GL_BYTE:
        return 1;
    case GL_UNSIGNED_SHORT:
    case GL_SHORT:
        return 2;
    case GL_DOUBLE:
        return 8;
    default:
        return 4;
    }
}

static const char *
PS2GL_ArrayElement (const void *pointer, GLsizei stride, GLint size,
                    GLenum type, int index)
{
    size_t s = stride ? (size_t)stride : size * PS2GL_TypeSize (type);
    return (const char *)pointer + index * s;
}

static void
PS2GL_LoadColorArr (int index)
{
    PS2GL_Array *a = &gl.Draw.CurrentColorArray;
    const char *c
        = PS2GL_ArrayElement (a->Pointer, a->Stride, a->Size, a->Type, index);

    GLfloat r = PS2GL_ReadComponent (c, a->Type, 0, GL_TRUE);
    GLfloat g = PS2GL_ReadComponent (c, a->Type, 1, GL_TRUE);
    GLfloat b = PS2GL_ReadComponent (c, a->Type, 2, GL_TRUE);
    GLfloat alpha
        = (a->Size >= 4) ? PS2GL_ReadComponent (c, a->Type, 3, GL_TRUE) : 1.f;

    glColor4f (r, g, b, alpha);
}

static void
PS2GL_LoadTexCoordsArr (int index)
{
    PS2GL_Array *a = &gl.Tex.CurrentTexCoordsArray;
    const char *tc
        = PS2GL_ArrayElement (a->Pointer, a->Stride, a->Size, a->Type, index);

    glTexCoord2f (PS2GL_ReadComponent (tc, a->Type, 0, GL_FALSE),
                  (a->Size >= 2) ? PS2GL_ReadComponent (tc, a->Type, 1, GL_FALSE)
                                 : 0.f);
}

static void
PS2GL_LoadNormalArr (int index)
{
    PS2GL_Array_NoSize *a = &gl.Draw.CurrentNormalArray;
    const char *n = PS2GL_ArrayElement (a->Pointer, a->Stride, 3, a->Type, index);

    glNormal3f (PS2GL_ReadComponent (n, a->Type, 0, GL_TRUE),
                PS2GL_ReadComponent (n, a->Type, 1, GL_TRUE),
                PS2GL_ReadComponent (n, a->Type, 2, GL_TRUE));
}

static void
PS2GL_LoadVertexArr (int index)
{
    PS2GL_Array *a = &gl.Draw.CurrentVertexArray;
    const char *v
        = PS2GL_ArrayElement (a->Pointer, a->Stride, a->Size, a->Type, index);

    glVertex3f (PS2GL_ReadComponent (v, a->Type, 0, GL_FALSE),
                PS2GL_ReadComponent (v, a->Type, 1, GL_FALSE),
                (a->Size >= 3) ? PS2GL_ReadComponent (v, a->Type, 2, GL_FALSE)
                               : 0.f);
}

static void
PS2GL_LoadArrayElement (int idx)
{
    if (gl.Draw.CurrentColorArray.Enabled && gl.Draw.CurrentColorArray.Pointer)
        PS2GL_LoadColorArr (idx);

    if (gl.Tex.CurrentTexCoordsArray.Enabled
        && gl.Tex.CurrentTexCoordsArray.Pointer)
        PS2GL_LoadTexCoordsArr (idx);

    if (gl.Draw.CurrentNormalArray.Enabled
        && gl.Draw.CurrentNormalArray.Pointer)
        PS2GL_LoadNormalArr (idx);

    PS2GL_LoadVertexArr (idx);
}

/**
 * The common case of the client arrays (raylib's DrawMesh): float x, y, z
 * positions, optionally RGBA bytes, float s, t and float normals, tightly
 * packed, drawn as triangles or quads. The vertices are written straight into
 * the vertex buffer instead of through glColor4f / glVertex3f per element.
 * Returns GL_FALSE when the arrays are of another kind (the generic path).
 */
static GLboolean
PS2GL_FastArrays (GLenum mode)
{
    const PS2GL_Array *va = &gl.Draw.CurrentVertexArray;
    const PS2GL_Array *ca = &gl.Draw.CurrentColorArray;
    const PS2GL_Array *ta = &gl.Tex.CurrentTexCoordsArray;
    const PS2GL_Array_NoSize *na = &gl.Draw.CurrentNormalArray;

    if (mode != GL_TRIANGLES && mode != GL_QUADS)
        return GL_FALSE;
    if (va->Type != GL_FLOAT || va->Size != 3 || (va->Stride && va->Stride != 12))
        return GL_FALSE;
    if (ca->Enabled && ca->Pointer
        && (ca->Type != GL_UNSIGNED_BYTE || ca->Size != 4 || (ca->Stride && ca->Stride != 4)))
        return GL_FALSE;
    if (ta->Enabled && ta->Pointer
        && (ta->Type != GL_FLOAT || ta->Size != 2 || (ta->Stride && ta->Stride != 8)))
        return GL_FALSE;
    if (na->Enabled && na->Pointer && (na->Type != GL_FLOAT || (na->Stride && na->Stride != 12)))
        return GL_FALSE;

    return GL_TRUE;
}

/** i / 255 for the color bytes (a division is slow on the EE) */
static const GLfloat *
PS2GL_ByteToUnit (void)
{
    static GLfloat table[256];
    static GLboolean ready;
    if (!ready)
    {
        for (int i = 0; i < 256; i++)
            table[i] = i / 255.f;
        ready = GL_TRUE;
    }
    return table;
}

/** Vertex idx of the arrays PS2GL_FastArrays accepted, into the buffer */
static inline void
PS2GL_FastElement (GLuint idx, const GLfloat *unit)
{
    if (__builtin_expect (gl.Draw.VertexCount >= PS2GL_DRAW_MAX_VERTICES, 0))
    {
        /** a whole number of primitives: 4092 is a multiple of 3 and 4 */
        GLenum mode = gl.Draw.CurrentMode;
        glEnd ();
        glBegin (mode);
    }

    PS2GL_Vertex *v = &gl.Draw.Vertices[gl.Draw.VertexCount++];
    const GLfloat *p = (const GLfloat *)gl.Draw.CurrentVertexArray.Pointer + idx * 3;

    *v = gl.Draw.Current;
    v->Coords[0] = p[0];
    v->Coords[1] = p[1];
    v->Coords[2] = p[2];

    if (gl.Draw.CurrentColorArray.Enabled && gl.Draw.CurrentColorArray.Pointer)
    {
        const GLubyte *c = (const GLubyte *)gl.Draw.CurrentColorArray.Pointer + idx * 4;
        v->Color[0] = unit[c[0]];
        v->Color[1] = unit[c[1]];
        v->Color[2] = unit[c[2]];
        v->Color[3] = unit[c[3]];
    }
    if (gl.Tex.CurrentTexCoordsArray.Enabled && gl.Tex.CurrentTexCoordsArray.Pointer)
    {
        const GLfloat *t = (const GLfloat *)gl.Tex.CurrentTexCoordsArray.Pointer + idx * 2;
        v->TexCoords[0] = t[0];
        v->TexCoords[1] = t[1];
    }
    if (gl.Draw.CurrentNormalArray.Enabled && gl.Draw.CurrentNormalArray.Pointer)
    {
        const GLfloat *n = (const GLfloat *)gl.Draw.CurrentNormalArray.Pointer + idx * 3;
        v->Normal[0] = n[0];
        v->Normal[1] = n[1];
        v->Normal[2] = n[2];
    }
}

void
glDrawArrays (GLenum mode, GLint first, GLsizei count)
{
    PS2GL_FLUSH_QUADS ();
    if (!gl.Draw.CurrentVertexArray.Enabled
        || !gl.Draw.CurrentVertexArray.Pointer)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    if (PS2GL_ListRecordCompact (mode, first, NULL, GL_UNSIGNED_INT, count))
        return;

    glBegin (mode);
    if (PS2GL_FastArrays (mode))
    {
        const GLfloat *unit = PS2GL_ByteToUnit ();
        for (GLsizei i = 0; i < count; i++)
            PS2GL_FastElement ((GLuint)(first + i), unit);
    }
    else
        for (GLsizei i = 0; i < count; i++)
            PS2GL_LoadArrayElement (first + i);
    glEnd ();
}

void
glDrawElements (GLenum mode, GLsizei count, GLenum type, const GLvoid *indices)
{
    PS2GL_FLUSH_QUADS ();
    if (!gl.Draw.CurrentVertexArray.Enabled
        || !gl.Draw.CurrentVertexArray.Pointer)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    if (type != GL_UNSIGNED_BYTE && type != GL_UNSIGNED_SHORT
        && type != GL_UNSIGNED_INT)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    if (PS2GL_ListRecordCompact (mode, 0, indices, type, count))
        return;

    glBegin (mode);
    if (PS2GL_FastArrays (mode))
    {
        const GLfloat *unit = PS2GL_ByteToUnit ();
        if (type == GL_UNSIGNED_SHORT)
            for (GLsizei i = 0; i < count; i++)
                PS2GL_FastElement (((const GLushort *)indices)[i], unit);
        else if (type == GL_UNSIGNED_INT)
            for (GLsizei i = 0; i < count; i++)
                PS2GL_FastElement (((const GLuint *)indices)[i], unit);
        else
            for (GLsizei i = 0; i < count; i++)
                PS2GL_FastElement (((const GLubyte *)indices)[i], unit);
        glEnd ();
        return;
    }
    for (GLsizei i = 0; i < count; i++)
    {
        GLuint idx;
        if (type == GL_UNSIGNED_BYTE)
            idx = ((const GLubyte *)indices)[i];
        else if (type == GL_UNSIGNED_SHORT)
            idx = ((const GLushort *)indices)[i];
        else
            idx = ((const GLuint *)indices)[i];

        PS2GL_LoadArrayElement (idx);
    }
    glEnd ();
}

/**
 * Display lists (glNewList / glCallList). Only the geometry is recorded:
 * every glEnd (glBegin / glEnd pairs, glDrawArrays, glDrawElements) between
 * glNewList and glEndList keeps its vertices, with the color, normal and
 * texture coordinates they were given with. The other GL calls made while a
 * list is compiled are executed right away and not recorded. glCallList
 * draws the vertices with the state and the matrices of the moment.
 *
 * glEndList prepares the vertices for the VU1: GL_TRIANGLES and GL_QUADS
 * (as triangles) whose vertices share the normal and the texture
 * coordinates are kept compact (positions and RGBA8 colors, 16 bytes a
 * vertex, PS2GL_CompactVertices) in batches of PS2GL_COMPACT_MAX_VERTICES,
 * each with its bounding box: glCallList draws a batch inside the guard band
 * without copying it (the DMA reads it where it is). The others are kept as
 * PS2GL_Vertex in batches of PS2GL_TRANSFORMED_MAX_VERTICES.
 */

typedef struct ps2gl_list_batch_t
{
    /** bounding box (x, y, z) */
    float Lo[4] __attribute__ ((aligned (16)));
    float Hi[4] __attribute__ ((aligned (16)));
    GLenum Mode;
    int Count;
    /** GL_TRUE: the vertices are in C (GL_TRIANGLES), V is NULL */
    GLboolean Compact;
    PS2GL_CompactVertices C;
    float Normal[3];
    const PS2GL_Vertex *V;
} __attribute__ ((aligned (16))) PS2GL_ListBatch;

typedef struct ps2gl_list_t
{
    /** one allocation: the batches, then their vertex data (a single block
     *  of the same size for lists of the same size keeps the heap from
     *  fragmenting as lists are compiled again) */
    PS2GL_ListBatch *Batches;
    int BatchCount;
} PS2GL_List;

static PS2GL_List **lists;
static GLuint listCapacity;
static GLuint listNext = 1;
/** blocks freed after the end of the frame (the DMA may still read them),
 *  linked through their first word (the second one: what malloc gave) */
static void *listGarbage;

/** What glNewList / glEndList record */
static struct
{
    GLuint Name;
    GLenum Mode;
    PS2GL_Vertex *V;
    int Count, Capacity;
    /** the vertices recorded compact (PS2GL_ListRecordCompact): positions
     *  and RGBA8 colors */
    GLfloat *P;
    GLubyte *C;
    int CompactCount, CompactCapacity;
    struct
    {
        GLenum Mode;
        int First, Count;
        /** GL_TRUE: First and Count are in P and C, the vertices share
         *  Normal, S and T */
        GLboolean Compact;
        GLfloat Normal[3];
        GLfloat S, T;
    } *Draws;
    int DrawCount, DrawCapacity;
} rec;

static GLboolean
PS2GL_ListCompileOnly (void)
{
    return rec.Mode == GL_COMPILE;
}

static PS2GL_List *
PS2GL_GetList (GLuint name)
{
    return name && name < listCapacity ? lists[name] : NULL;
}

/** The list of a name, created when needed */
static PS2GL_List *
PS2GL_MakeList (GLuint name)
{
    if (name >= listCapacity)
    {
        GLuint capacity = listCapacity ? listCapacity : 64;
        while (capacity <= name)
            capacity *= 2;
        PS2GL_List **grown = realloc (lists, capacity * sizeof *lists);
        if (!grown)
            return NULL;
        memset (grown + listCapacity, 0,
                (capacity - listCapacity) * sizeof *lists);
        lists = grown;
        listCapacity = capacity;
    }
    if (!lists[name])
        lists[name] = calloc (1, sizeof (PS2GL_List));
    return lists[name];
}

/** Empties a list, its storage is freed after the frame */
static void
PS2GL_ClearList (PS2GL_List *list)
{
    if (list->Batches)
    {
        void **block = (void **)list->Batches;
        block[1] = block[-1];
        block[0] = listGarbage;
        listGarbage = block;
    }
    list->Batches = NULL;
    list->BatchCount = 0;
}

void
PS2GL_FreeDeletedLists (void)
{
    while (listGarbage)
    {
        void **block = listGarbage;
        listGarbage = block[0];
        free (block[1]);
    }
}

static inline unsigned char
PS2GL_ColorByte (float c)
{
    c = c < 0.f ? 0.f : c > 1.f ? 1.f : c;
    return (unsigned char)(c * 255.f + 0.5f);
}

/** Room for one more draw in rec.Draws */
static GLboolean
PS2GL_ListDrawSlot (void)
{
    if (rec.DrawCount < rec.DrawCapacity)
        return GL_TRUE;
    int capacity = rec.DrawCapacity ? rec.DrawCapacity * 2 : 16;
    void *grown = realloc (rec.Draws, capacity * sizeof *rec.Draws);
    if (!grown)
    {
        gl.CurrentError = GL_OUT_OF_MEMORY;
        return GL_FALSE;
    }
    rec.Draws = grown;
    rec.DrawCapacity = capacity;
    return GL_TRUE;
}

static void
PS2GL_ListRecord (GLenum mode, const PS2GL_Vertex *v, int n)
{
    /** independent primitives: the incomplete one isn't drawn, and the
     *  draws of the same mode in a row are joined into one */
    int per = mode == GL_TRIANGLES ? 3
              : mode == GL_QUADS   ? 4
              : mode == GL_LINES   ? 2
              : mode == GL_POINTS  ? 1
                                   : 0;
    if (per)
        n -= n % per;
    if (n <= 0)
        return;
    if (rec.Count + n > rec.Capacity)
    {
        int capacity = rec.Capacity ? rec.Capacity : 1024;
        while (capacity < rec.Count + n)
            capacity *= 2;
        PS2GL_Vertex *grown = realloc (rec.V, capacity * sizeof *grown);
        if (!grown)
        {
            gl.CurrentError = GL_OUT_OF_MEMORY;
            return;
        }
        rec.V = grown;
        rec.Capacity = capacity;
    }
    if (!PS2GL_ListDrawSlot ())
        return;
    memcpy (&rec.V[rec.Count], v, n * sizeof *v);
    if (per && rec.DrawCount && rec.Draws[rec.DrawCount - 1].Mode == mode
        && !rec.Draws[rec.DrawCount - 1].Compact)
    {
        rec.Draws[rec.DrawCount - 1].Count += n;
        rec.Count += n;
        return;
    }
    rec.Draws[rec.DrawCount].Mode = mode;
    rec.Draws[rec.DrawCount].First = rec.Count;
    rec.Draws[rec.DrawCount].Count = n;
    rec.Draws[rec.DrawCount].Compact = GL_FALSE;
    rec.DrawCount++;
    rec.Count += n;
}

/**
 * glDrawArrays / glDrawElements of triangles while a list is compiled
 * (GL_COMPILE), from float x, y, z positions and optionally RGBA bytes, with
 * no normal or texture coordinate arrays: the vertices are recorded straight
 * in the compact form (positions and RGBA8, what glEndList keeps), not as
 * PS2GL_Vertex (~5 times the bytes, the colors as floats). Returns GL_FALSE
 * when the arrays are of another kind (recorded through glEnd).
 */
static GLboolean
PS2GL_ListRecordCompact (GLenum mode, GLint first, const GLvoid *indices,
                         GLenum type, GLsizei count)
{
    const PS2GL_Array *va = &gl.Draw.CurrentVertexArray;
    const PS2GL_Array *ca = &gl.Draw.CurrentColorArray;
    GLboolean colors = ca->Enabled && ca->Pointer;

    if (!listCompiling || !PS2GL_ListCompileOnly () || mode != GL_TRIANGLES)
        return GL_FALSE;
    if (va->Type != GL_FLOAT || va->Size != 3 || (va->Stride && va->Stride != 12))
        return GL_FALSE;
    if (colors
        && (ca->Type != GL_UNSIGNED_BYTE || ca->Size != 4 || (ca->Stride && ca->Stride != 4)))
        return GL_FALSE;
    if ((gl.Tex.CurrentTexCoordsArray.Enabled && gl.Tex.CurrentTexCoordsArray.Pointer)
        || (gl.Draw.CurrentNormalArray.Enabled && gl.Draw.CurrentNormalArray.Pointer))
        return GL_FALSE;

    int n = count - count % 3;
    if (n <= 0)
        return GL_TRUE;

    if (rec.CompactCount + n > rec.CompactCapacity)
    {
        int capacity = rec.CompactCapacity ? rec.CompactCapacity : 1024;
        while (capacity < rec.CompactCount + n)
            capacity *= 2;
        GLfloat *p = realloc (rec.P, capacity * 3 * sizeof *p);
        if (p)
            rec.P = p;
        GLubyte *c = p ? realloc (rec.C, capacity * 4) : NULL;
        if (!c)
        {
            gl.CurrentError = GL_OUT_OF_MEMORY;
            return GL_TRUE;
        }
        rec.C = c;
        rec.CompactCapacity = capacity;
    }
    if (!PS2GL_ListDrawSlot ())
        return GL_TRUE;

    const GLfloat *positions = (const GLfloat *)va->Pointer;
    const GLubyte *rgba = (const GLubyte *)ca->Pointer;
    GLfloat *p = &rec.P[rec.CompactCount * 3];
    GLubyte *c = &rec.C[rec.CompactCount * 4];
    GLubyte current[4];
    for (int k = 0; k < 4; k++)
        current[k] = PS2GL_ColorByte (gl.Draw.Current.Color[k]);

    for (int i = 0; i < n; i++, p += 3, c += 4)
    {
        GLuint idx = !indices                    ? (GLuint)(first + i)
                     : type == GL_UNSIGNED_SHORT ? ((const GLushort *)indices)[i]
                     : type == GL_UNSIGNED_INT   ? ((const GLuint *)indices)[i]
                                                 : ((const GLubyte *)indices)[i];
        const GLfloat *src = positions + idx * 3;
        const GLubyte *color = colors ? rgba + idx * 4 : current;
        p[0] = src[0];
        p[1] = src[1];
        p[2] = src[2];
        c[0] = color[0];
        c[1] = color[1];
        c[2] = color[2];
        c[3] = color[3];
    }

    /** joined to the draw before when it shares the normal and the texture
     *  coordinates */
    const GLfloat *normal = gl.Draw.Current.Normal;
    const GLfloat *st = gl.Draw.Current.TexCoords;
    if (rec.DrawCount)
    {
        __typeof__ (rec.Draws[0]) *last = &rec.Draws[rec.DrawCount - 1];
        if (last->Compact && !memcmp (last->Normal, normal, sizeof last->Normal)
            && last->S == st[0] && last->T == st[1])
        {
            last->Count += n;
            rec.CompactCount += n;
            return GL_TRUE;
        }
    }
    __typeof__ (rec.Draws[0]) *draw = &rec.Draws[rec.DrawCount++];
    draw->Mode = GL_TRIANGLES;
    draw->First = rec.CompactCount;
    draw->Count = n;
    draw->Compact = GL_TRUE;
    memcpy (draw->Normal, normal, sizeof draw->Normal);
    draw->S = st[0];
    draw->T = st[1];
    rec.CompactCount += n;
    return GL_TRUE;
}

/** Vertex i of the triangles of n vertices of mode (GL_QUADS: 0 1 2, 0 2 3) */
static inline const PS2GL_Vertex *
PS2GL_TriangleVertex (const PS2GL_Vertex *v, GLenum mode, int i)
{
    static const unsigned char quad[6] = { 0, 1, 2, 0, 2, 3 };
    if (mode == GL_QUADS)
        return &v[i / 6 * 4 + quad[i % 6]];
    return &v[i];
}

/** Whether the n vertices share the normal and the texture coordinates */
static GLboolean
PS2GL_SameNormalTexCoords (const PS2GL_Vertex *v, int n)
{
    for (int i = 1; i < n; i++)
        if (memcmp (v[i].Normal, v[0].Normal, sizeof v->Normal)
            || memcmp (v[i].TexCoords, v[0].TexCoords, sizeof v->TexCoords))
            return GL_FALSE;
    return GL_TRUE;
}

#define PS2GL_ALIGN16(n) (((n) + 15) & ~15)

/**
 * The batches of the recorded vertices. With batches NULL only counts them
 * and the bytes of storage they need
 */
static void
PS2GL_BuildBatches (PS2GL_ListBatch *batches, unsigned char *storage,
                    int *batchCount, size_t *bytes)
{
    int b = 0;
    size_t used = 0;

    for (int d = 0; d < rec.DrawCount; d++)
    {
        GLenum mode = rec.Draws[d].Mode;
        int n = rec.Draws[d].Count;

        /** recorded compact: copied as they are */
        if (rec.Draws[d].Compact)
        {
            const GLfloat *p = &rec.P[rec.Draws[d].First * 3];
            const GLubyte *c = &rec.C[rec.Draws[d].First * 4];
            for (int start = 0; start < n;
                 start += PS2GL_COMPACT_MAX_VERTICES, b++)
            {
                int count = n - start < PS2GL_COMPACT_MAX_VERTICES
                                ? n - start
                                : PS2GL_COMPACT_MAX_VERTICES;
                size_t posBytes = PS2GL_ALIGN16 (count * 12);
                size_t colBytes = PS2GL_ALIGN16 (count * 4);
                if (batches)
                {
                    PS2GL_ListBatch *batch = &batches[b];
                    float *pos = (float *)(storage + used);
                    unsigned char *col = storage + used + posBytes;
                    const GLfloat *src = p + start * 3;
                    memset (pos + count * 3, 0, posBytes - count * 12);
                    memset (col + count * 4, 0, colBytes - count * 4);
                    memcpy (pos, src, count * 12);
                    memcpy (col, c + start * 4, count * 4);
                    for (int k = 0; k < 3; k++)
                        batch->Lo[k] = batch->Hi[k] = src[k];
                    for (int i = 1; i < count; i++)
                        for (int k = 0; k < 3; k++)
                        {
                            float v = src[i * 3 + k];
                            if (v < batch->Lo[k])
                                batch->Lo[k] = v;
                            if (v > batch->Hi[k])
                                batch->Hi[k] = v;
                        }
                    batch->Mode = GL_TRIANGLES;
                    batch->Count = count;
                    batch->Compact = GL_TRUE;
                    batch->C.Positions = pos;
                    batch->C.Colors = col;
                    batch->C.Count = count;
                    batch->C.S = rec.Draws[d].S;
                    batch->C.T = rec.Draws[d].T;
                    memcpy (batch->Normal, rec.Draws[d].Normal,
                            sizeof batch->Normal);
                    batch->V = NULL;
                }
                used += posBytes + colBytes;
            }
            continue;
        }

        const PS2GL_Vertex *v = &rec.V[rec.Draws[d].First];
        GLboolean polygons = mode == GL_TRIANGLES || mode == GL_QUADS;

        if (polygons)
            n -= n % (mode == GL_QUADS ? 4 : 3);
        if (n <= 0)
            continue;

        if (polygons && PS2GL_SameNormalTexCoords (v, n))
        {
            int triangles = mode == GL_QUADS ? n / 4 * 6 : n;
            for (int start = 0; start < triangles;
                 start += PS2GL_COMPACT_MAX_VERTICES, b++)
            {
                int count = triangles - start < PS2GL_COMPACT_MAX_VERTICES
                                ? triangles - start
                                : PS2GL_COMPACT_MAX_VERTICES;
                size_t posBytes = PS2GL_ALIGN16 (count * 12);
                size_t colBytes = PS2GL_ALIGN16 (count * 4);
                if (batches)
                {
                    PS2GL_ListBatch *batch = &batches[b];
                    float *pos = (float *)(storage + used);
                    unsigned char *col = storage + used + posBytes;
                    memset (pos, 0, posBytes + colBytes);
                    for (int i = 0; i < count; i++)
                    {
                        const PS2GL_Vertex *t
                            = PS2GL_TriangleVertex (v, mode, start + i);
                        for (int k = 0; k < 3; k++)
                        {
                            float c = t->Coords[k];
                            pos[i * 3 + k] = c;
                            if (!i || c < batch->Lo[k])
                                batch->Lo[k] = c;
                            if (!i || c > batch->Hi[k])
                                batch->Hi[k] = c;
                        }
                        for (int k = 0; k < 4; k++)
                            col[i * 4 + k] = PS2GL_ColorByte (t->Color[k]);
                    }
                    batch->Mode = GL_TRIANGLES;
                    batch->Count = count;
                    batch->Compact = GL_TRUE;
                    batch->C.Positions = pos;
                    batch->C.Colors = col;
                    batch->C.Count = count;
                    batch->C.S = v->TexCoords[0];
                    batch->C.T = v->TexCoords[1];
                    memcpy (batch->Normal, v->Normal, sizeof batch->Normal);
                    batch->V = NULL;
                }
                used += posBytes + colBytes;
            }
            continue;
        }

        /** as they are: polygons in batches for DrawTransformed, the other
         *  modes in one batch */
        int chunk = n;
        if (polygons)
        {
            int per = mode == GL_QUADS ? 4 : 3;
            chunk = PS2GL_TRANSFORMED_MAX_VERTICES / per * per;
        }
        for (int start = 0; start < n; start += chunk, b++)
        {
            int count = n - start < chunk ? n - start : chunk;
            if (batches)
            {
                PS2GL_ListBatch *batch = &batches[b];
                PS2GL_Vertex *copy = (PS2GL_Vertex *)(storage + used);
                memcpy (copy, v + start, count * sizeof *copy);
                PS2GL_VertexBounds (copy, count, batch->Lo, batch->Hi);
                batch->Mode = mode;
                batch->Count = count;
                batch->Compact = GL_FALSE;
                batch->V = copy;
            }
            used += count * sizeof (PS2GL_Vertex);
        }
    }

    *batchCount = b;
    *bytes = used;
}

/** The vertices of a compact batch as PS2GL_Vertex, into out */
static void
PS2GL_ExpandBatch (const PS2GL_ListBatch *batch, PS2GL_Vertex *out)
{
    const GLfloat *unit = PS2GL_ByteToUnit ();
    for (int i = 0; i < batch->Count; i++)
    {
        PS2GL_Vertex *v = &out[i];
        memcpy (v->Coords, &batch->C.Positions[i * 3], sizeof v->Coords);
        memcpy (v->Normal, batch->Normal, sizeof v->Normal);
        v->TexCoords[0] = batch->C.S;
        v->TexCoords[1] = batch->C.T;
        for (int k = 0; k < 4; k++)
            v->Color[k] = unit[batch->C.Colors[i * 4 + k]];
    }
}

GLuint
glGenLists (GLsizei range)
{
    PS2GL_FLUSH_QUADS ();
    if (range < 0)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return 0;
    }
    if (range == 0)
        return 0;

    GLuint first = listNext;
    for (GLsizei i = 0; i < range; i++)
        if (!PS2GL_MakeList (first + i))
        {
            gl.CurrentError = GL_OUT_OF_MEMORY;
            return 0;
        }
    listNext += range;
    return first;
}

GLboolean
glIsList (GLuint list)
{
    return PS2GL_GetList (list) != NULL;
}

void
glDeleteLists (GLuint list, GLsizei range)
{
    PS2GL_FLUSH_QUADS ();
    if (range < 0)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }
    for (GLsizei i = 0; i < range; i++)
    {
        PS2GL_List *l = PS2GL_GetList (list + i);
        if (!l)
            continue;
        PS2GL_ClearList (l);
        free (l);
        lists[list + i] = NULL;
    }
}

void
glNewList (GLuint list, GLenum mode)
{
    PS2GL_FLUSH_QUADS ();
    if (list == 0)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }
    if (mode != GL_COMPILE && mode != GL_COMPILE_AND_EXECUTE)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }
    if (listCompiling)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }
    rec.Name = list;
    rec.Mode = mode;
    rec.Count = 0;
    rec.CompactCount = 0;
    rec.DrawCount = 0;
    listCompiling = GL_TRUE;
}

void
glEndList (void)
{
    PS2GL_FLUSH_QUADS ();
    if (!listCompiling)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }
    listCompiling = GL_FALSE;

    PS2GL_List *list = PS2GL_MakeList (rec.Name);
    if (!list)
    {
        gl.CurrentError = GL_OUT_OF_MEMORY;
        return;
    }
    PS2GL_ClearList (list);

    int count;
    size_t bytes;
    PS2GL_BuildBatches (NULL, NULL, &count, &bytes);
    if (count == 0)
        return;

    /** 64 bytes: the storage is written back from the cache by lines */
    size_t head = (count * sizeof (PS2GL_ListBatch) + 63) & ~(size_t)63;
    bytes = (bytes + 63) & ~(size_t)63;
    /** not memalign: a block freed by it isn't used again for the same
     *  size (it asks for more), the heap would grow as lists are compiled
     *  again. 64 more bytes: the aligned start and what malloc gave */
    unsigned char *raw = malloc (head + bytes + 64);
    if (!raw)
    {
        gl.CurrentError = GL_OUT_OF_MEMORY;
        return;
    }
    unsigned char *block
        = (unsigned char *)(((size_t)raw + sizeof (void *) + 63) & ~(size_t)63);
    ((void **)block)[-1] = raw;
    PS2GL_ListBatch *batches = (PS2GL_ListBatch *)block;
    unsigned char *storage = block + head;
    PS2GL_BuildBatches (batches, storage, &count, &bytes);
#if defined(_EE)
    /** the DMA reads the storage from memory */
    SyncDCache (storage, storage + bytes - 1);
#endif
    list->Batches = batches;
    list->BatchCount = count;

    /** the recording buffer of a big list isn't kept */
    if (rec.Capacity > 8192)
    {
        free (rec.V);
        rec.V = NULL;
        rec.Capacity = 0;
    }
    if (rec.CompactCapacity > 32768)
    {
        free (rec.P);
        free (rec.C);
        rec.P = NULL;
        rec.C = NULL;
        rec.CompactCapacity = 0;
    }
}

/** Draws n vertices of mode through glEnd's path (without recording) */
static void
PS2GL_DrawListVertices (GLenum mode, const PS2GL_Vertex *v, int n)
{
    for (int start = 0; start < n; start += PS2GL_DRAW_MAX_VERTICES)
    {
        int count = n - start < PS2GL_DRAW_MAX_VERTICES
                        ? n - start
                        : PS2GL_DRAW_MAX_VERTICES;
        if (v + start != gl.Draw.Vertices)
            memcpy (gl.Draw.Vertices, v + start, count * sizeof *v);
        gl.Draw.CurrentMode = mode;
        gl.Draw.VertexCount = count;
        PS2GL_End ();
        /** the next vertices are copied over these */
        PS2GL_FLUSH_QUADS ();
    }
}

void
glCallList (GLuint name)
{
    PS2GL_FLUSH_QUADS ();
    PS2GL_List *list = PS2GL_GetList (name);
    if (!list || !list->BatchCount)
        return;

    /** called while a list is compiled: its vertices are recorded */
    if (listCompiling)
    {
        for (int i = 0; i < list->BatchCount; i++)
        {
            const PS2GL_ListBatch *batch = &list->Batches[i];
            const PS2GL_Vertex *v = batch->V;
            if (batch->Compact)
            {
                PS2GL_ExpandBatch (batch, gl.Draw.Vertices);
                v = gl.Draw.Vertices;
            }
            PS2GL_ListRecord (batch->Mode, v, batch->Count);
        }
        if (PS2GL_ListCompileOnly ())
            return;
    }

    PS2GL_ApplyRenderState ();
    PS2GL_UpdateMVP ();
    PS2GL_UpdateWindowMap ();

    GLboolean transformed = PS2GL_CanDrawTransformed ();
    PS2GL_TransformParams params;
    if (transformed)
        PS2GL_TransformParamsInit (&params);

    for (int i = 0; i < list->BatchCount; i++)
    {
        const PS2GL_ListBatch *batch = &list->Batches[i];
        GLenum mode = batch->Mode;
        int n = batch->Count;

        if (transformed && (mode == GL_TRIANGLES || mode == GL_QUADS))
        {
            int bounds = PS2GL_BoxClass (batch->Lo, batch->Hi);
            if (bounds == PS2GL_BOUNDS_OUTSIDE)
                continue;
            if (bounds == PS2GL_BOUNDS_INSIDE)
            {
                if (batch->Compact && gl.Renderer->DrawCompact
                    && gl.Renderer->DrawCompact (gl.Renderer, &batch->C,
                                                 &params))
                    continue;
                if (!batch->Compact
                    && gl.Renderer->DrawTransformed (gl.Renderer, mode,
                                                     batch->V, n, &params))
                    continue;
            }
        }

        const PS2GL_Vertex *v = batch->V;
        if (batch->Compact)
        {
            PS2GL_ExpandBatch (batch, gl.Draw.Vertices);
            v = gl.Draw.Vertices;
        }
        PS2GL_DrawListVertices (mode, v, n);
    }
}
