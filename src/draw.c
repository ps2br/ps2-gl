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
#include <linmath.h>
#include <stddef.h>

#include "ps2gl/context.h"
#include "ps2gl/render.h"
#include "ps2gl/texture.h"
#include "ps2gl/types.h"

void
glBegin (GLenum mode)
{
    gl.Draw.VertexCount = 0;
    gl.Draw.CurrentMode = mode;
}

/** Window space vertex + clip information */
typedef struct ps2gl_xvertex_t
{
    PS2GL_Vertex V;
    GLboolean Clipped; /** behind the eye (w <= 0), can't be projected */
} PS2GL_XVertex;

static PS2GL_XVertex xverts[PS2GL_DRAW_MAX_VERTICES];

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

/** Object space => clip space => NDC => window space */
static void
PS2GL_TransformToWindow (mat4x4 mvp, const PS2GL_Vertex *in,
                         PS2GL_XVertex *out)
{
    vec4 obj = { in->Coords[0], in->Coords[1], in->Coords[2], 1.f };
    vec4 clip;

    mat4x4_mul_vec4 (clip, mvp, obj);

    out->V = *in;
    out->Clipped = clip[3] <= 0.f;
    if (out->Clipped)
        return;

    float invw = 1.f / clip[3];
    float nx = clip[0] * invw;
    float ny = clip[1] * invw;
    float nz = clip[2] * invw;

    /** OpenGL viewport origin is bottom-left, the GS is top-left */
    out->V.Coords[0] = gl.ViewportX + (nx + 1.f) * 0.5f * gl.ViewportWidth;
    out->V.Coords[1]
        = (gl.Renderer->GetHeight (gl.Renderer) - gl.ViewportY
           - gl.ViewportHeight)
          + (1.f - ny) * 0.5f * gl.ViewportHeight;
    out->V.Coords[2] = (nz + 1.f) * 0.5f;

    if (gl.Caps.Lighting)
        PS2GL_ApplyLighting (&out->V);
}

static void
PS2GL_DrawTriangle (PS2GL_XVertex *xa, PS2GL_XVertex *xb, PS2GL_XVertex *xc)
{
    /** TODO: proper near plane clipping, for now the triangle is dropped */
    if (xa->Clipped || xb->Clipped || xc->Clipped)
        return;

    PS2GL_Vertex a = xa->V, b = xb->V, c = xc->V;

    /** Signed area in window space (Y grows downwards) */
    float area = (b.Coords[0] - a.Coords[0]) * (c.Coords[1] - a.Coords[1])
                 - (b.Coords[1] - a.Coords[1]) * (c.Coords[0] - a.Coords[0]);

    GLboolean ccw = area < 0.f;
    GLboolean front = (gl.Draw.FrontFace == GL_CW) ? !ccw : ccw;

    if (gl.Caps.CullFace)
    {
        if (gl.Draw.CullFaceMode == GL_FRONT_AND_BACK)
            return;
        if (gl.Draw.CullFaceMode == GL_FRONT && front)
            return;
        if (gl.Draw.CullFaceMode == GL_BACK && !front)
            return;
    }

    GLenum polygon_mode
        = front ? gl.Draw.Polygon.FrontMode : gl.Draw.Polygon.BackMode;

    switch (polygon_mode)
    {
    case GL_FILL:
        if (gl.Caps.Texture2D && gl.Tex.BoundTexture != 0
            && gl.Tex.Textures[gl.Tex.BoundTexture].ImplTexture)
        {
            PS2GL_Texture *texture = &gl.Tex.Textures[gl.Tex.BoundTexture];
            gl.Renderer->DrawFilledTexturedTriangle (
                gl.Renderer, gl.Draw.CurrentShadeModel, &a, &b, &c,
                texture->ImplTexture);
        }
        else
            gl.Renderer->DrawFilledTriangle (
                gl.Renderer, gl.Draw.CurrentShadeModel, &a, &b, &c);
        break;
    case GL_LINE:
        gl.Renderer->DrawLine (gl.Renderer, gl.Draw.CurrentShadeModel, &a,
                               &b);
        gl.Renderer->DrawLine (gl.Renderer, gl.Draw.CurrentShadeModel, &b,
                               &c);
        gl.Renderer->DrawLine (gl.Renderer, gl.Draw.CurrentShadeModel, &c,
                               &a);
        break;
    default:
        /** TODO: GL_POINT polygon mode */
        break;
    }
}

static void
PS2GL_DrawLine (PS2GL_XVertex *a, PS2GL_XVertex *b)
{
    if (a->Clipped || b->Clipped)
        return;

    gl.Renderer->DrawLine (gl.Renderer, gl.Draw.CurrentShadeModel, &a->V,
                           &b->V);
}

static void
PS2GL_ApplyRenderState (void)
{
    if (gl.Caps.Scissor)
    {
        /** OpenGL scissor origin is bottom-left */
        GLint y = gl.Renderer->GetHeight (gl.Renderer) - gl.Draw.Scissor.Y
                  - gl.Draw.Scissor.Height;
        gl.Renderer->SetScissor (gl.Renderer, gl.Draw.Scissor.X, y,
                                 gl.Draw.Scissor.Width,
                                 gl.Draw.Scissor.Height);
    }
    else
        gl.Renderer->ResetScissor (gl.Renderer);

    gl.Renderer->SetDepthMask (gl.Renderer, gl.Caps.DepthBufferWriteEnable);
    gl.Renderer->SetDepthFunc (gl.Renderer, gl.Draw.CurrentDepthFunc);
    gl.Renderer->EnableDepthTest (gl.Renderer, gl.Caps.DepthTest);
    gl.Renderer->SetBlend (gl.Renderer, gl.Caps.Blend, gl.Draw.BlendSrc,
                           gl.Draw.BlendDst);
}

void
glEnd (void)
{
    int n = gl.Draw.VertexCount;
    gl.Draw.VertexCount = 0;

    if (n <= 0)
        return;

    PS2GL_ApplyRenderState ();

    /** Model-View-Projection is computed once per batch */
    mat4x4 mvp;
    mat4x4_mul (mvp, gl.Matrix.Projection, gl.Matrix.ModelView);

    for (int i = 0; i < n; i++)
        PS2GL_TransformToWindow (mvp, &gl.Draw.Vertices[i], &xverts[i]);

    switch (gl.Draw.CurrentMode)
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
            && gl.Draw.CurrentMode == GL_LINE_LOOP && n > 2)
            PS2GL_DrawLine (&xverts[n - 1], &xverts[0]);
        break;
    default:
        /** TODO: GL_POINTS */
        break;
    }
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

void
glDrawArrays (GLenum mode, GLint first, GLsizei count)
{
    if (!gl.Draw.CurrentVertexArray.Enabled
        || !gl.Draw.CurrentVertexArray.Pointer)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    glBegin (mode);
    for (GLsizei i = 0; i < count; i++)
        PS2GL_LoadArrayElement (first + i);
    glEnd ();
}

void
glDrawElements (GLenum mode, GLsizei count, GLenum type, const GLvoid *indices)
{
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

    glBegin (mode);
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
