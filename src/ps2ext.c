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

#include <math.h>

#include "ps2gl/context.h"

/**
 * GL_PS2_draw_bounds: while the bounds are tracked, the draw callbacks of the
 * renderer are replaced by ones that grow the rectangle and call the
 * original ones, so drawing costs nothing more when they are not tracked.
 */
static struct
{
    GLboolean Active;
    float X0, Y0, X1, Y1;
    void (*DrawLine) (PS2GL_Renderer *, GLenum, PS2GL_Vertex *,
                      PS2GL_Vertex *);
    void (*DrawFilledTriangle) (PS2GL_Renderer *, GLenum, PS2GL_Vertex *,
                                PS2GL_Vertex *, PS2GL_Vertex *);
    void (*DrawFilledTexturedTriangle) (PS2GL_Renderer *, GLenum,
                                        PS2GL_Vertex *, PS2GL_Vertex *,
                                        PS2GL_Vertex *, PS2GL_ImplTexture *);
    void (*DrawSprite) (PS2GL_Renderer *, PS2GL_Vertex *, PS2GL_Vertex *,
                        PS2GL_ImplTexture *);
} bounds;

static void
PS2GL_GrowBounds (const PS2GL_Vertex *v)
{
    float x = v->Coords[0], y = v->Coords[1];
    if (x < bounds.X0)
        bounds.X0 = x;
    if (x > bounds.X1)
        bounds.X1 = x;
    if (y < bounds.Y0)
        bounds.Y0 = y;
    if (y > bounds.Y1)
        bounds.Y1 = y;
}

static void
PS2GL_BoundsDrawLine (PS2GL_Renderer *r, GLenum shadeModel, PS2GL_Vertex *a,
                      PS2GL_Vertex *b)
{
    PS2GL_GrowBounds (a);
    PS2GL_GrowBounds (b);
    bounds.DrawLine (r, shadeModel, a, b);
}

static void
PS2GL_BoundsDrawFilledTriangle (PS2GL_Renderer *r, GLenum shadeModel,
                                PS2GL_Vertex *a, PS2GL_Vertex *b,
                                PS2GL_Vertex *c)
{
    PS2GL_GrowBounds (a);
    PS2GL_GrowBounds (b);
    PS2GL_GrowBounds (c);
    bounds.DrawFilledTriangle (r, shadeModel, a, b, c);
}

static void
PS2GL_BoundsDrawFilledTexturedTriangle (PS2GL_Renderer *r, GLenum shadeModel,
                                        PS2GL_Vertex *a, PS2GL_Vertex *b,
                                        PS2GL_Vertex *c,
                                        PS2GL_ImplTexture *texture)
{
    PS2GL_GrowBounds (a);
    PS2GL_GrowBounds (b);
    PS2GL_GrowBounds (c);
    bounds.DrawFilledTexturedTriangle (r, shadeModel, a, b, c, texture);
}

static void
PS2GL_BoundsDrawSprite (PS2GL_Renderer *r, PS2GL_Vertex *a, PS2GL_Vertex *b,
                        PS2GL_ImplTexture *texture)
{
    PS2GL_GrowBounds (a);
    PS2GL_GrowBounds (b);
    bounds.DrawSprite (r, a, b, texture);
}

void
glBeginBoundsPS2 (void)
{
    PS2GL_FLUSH_QUADS ();
    if (bounds.Active)
        return;

    PS2GL_Renderer *r = gl.Renderer;
    bounds.Active = GL_TRUE;
    bounds.X0 = bounds.Y0 = INFINITY;
    bounds.X1 = bounds.Y1 = -INFINITY;

    bounds.DrawLine = r->DrawLine;
    bounds.DrawFilledTriangle = r->DrawFilledTriangle;
    bounds.DrawFilledTexturedTriangle = r->DrawFilledTexturedTriangle;
    bounds.DrawSprite = r->DrawSprite;

    r->DrawLine = PS2GL_BoundsDrawLine;
    r->DrawFilledTriangle = PS2GL_BoundsDrawFilledTriangle;
    r->DrawFilledTexturedTriangle = PS2GL_BoundsDrawFilledTexturedTriangle;
    /** no sprites: rectangles are drawn as triangles */
    if (r->DrawSprite)
        r->DrawSprite = PS2GL_BoundsDrawSprite;
}

GLboolean
glEndBoundsPS2 (GLint *rect)
{
    PS2GL_FLUSH_QUADS ();
    if (!bounds.Active)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return GL_FALSE;
    }

    PS2GL_Renderer *r = gl.Renderer;
    bounds.Active = GL_FALSE;
    r->DrawLine = bounds.DrawLine;
    r->DrawFilledTriangle = bounds.DrawFilledTriangle;
    r->DrawFilledTexturedTriangle = bounds.DrawFilledTexturedTriangle;
    r->DrawSprite = bounds.DrawSprite;

    if (bounds.X1 < bounds.X0 || bounds.Y1 < bounds.Y0)
    {
        rect[0] = rect[1] = rect[2] = rect[3] = 0;
        return GL_FALSE;
    }

    /** the GS has 1/16 pixel precision: edges within 1/32 of a pixel are
     *  taken as on it. Without this, rounding errors of the transform (the
     *  EE FPU doesn't round like a PC) made a 160 pixel wide quad 161 wide
     *  on a console */
    const float snap = 1.f / 32.f;
    int w = r->GetWidth (r), h = r->GetHeight (r);
    int x0 = (int)floorf (bounds.X0 > 0.f ? bounds.X0 + snap : 0.f);
    int y0 = (int)floorf (bounds.Y0 > 0.f ? bounds.Y0 + snap : 0.f);
    int x1 = bounds.X1 < (float)w ? (int)ceilf (bounds.X1 - snap) : w;
    int y1 = bounds.Y1 < (float)h ? (int)ceilf (bounds.Y1 - snap) : h;

    if (x1 <= x0 || y1 <= y0)
    {
        rect[0] = rect[1] = rect[2] = rect[3] = 0;
        return GL_FALSE;
    }

    rect[0] = x0;
    rect[1] = y0;
    rect[2] = x1 - x0;
    rect[3] = y1 - y0;
    return GL_TRUE;
}

/** GL_PS2_channel_lut */
static u32 channelLuts[3][256];
static GLboolean channelLutsInit;

static void
PS2GL_InitChannelLuts (void)
{
    if (channelLutsInit)
        return;
    channelLutsInit = GL_TRUE;
    for (int i = 0; i < 256; i++)
    {
        channelLuts[0][i] = (u32)i | 0x80u << 24;
        channelLuts[1][i] = (u32)i << 8;
        channelLuts[2][i] = (u32)i << 16;
    }
}

void
glChannelLutPS2 (GLenum channel, const GLubyte *table)
{
    PS2GL_FLUSH_QUADS ();
    int ch = channel == GL_RED ? 0 : channel == GL_GREEN ? 1
                                 : channel == GL_BLUE  ? 2
                                                       : -1;
    if (ch < 0)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }
    if (!table)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }
    PS2GL_InitChannelLuts ();
    for (int i = 0; i < 256; i++)
    {
        const GLubyte *c = table + i * 4;
        /** alpha 0x80 = 1.0 in the GS */
        channelLuts[ch][i] = (u32)c[0] | (u32)c[1] << 8 | (u32)c[2] << 16
                             | (u32)((c[3] * 128 + 127) / 255) << 24;
    }
}

void
glDrawChannelLutPS2 (GLint sx, GLint sy, GLsizei width, GLsizei height,
                     GLint dx, GLint dy)
{
    PS2GL_FLUSH_QUADS ();
    if (width < 0 || height < 0)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }
    PS2GL_Texture *tex = gl.Tex.BoundTexture
                             ? &gl.Tex.Textures[gl.Tex.BoundTexture]
                             : NULL;
    if (!gl.Renderer->DrawChannelLut || !tex || !tex->ImplTexture
        || (!tex->IsRenderTarget && !tex->IsScreenTexture))
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }
    if (width == 0 || height == 0)
        return;

    PS2GL_InitChannelLuts ();
    const u32 *const luts[3]
        = { channelLuts[0], channelLuts[1], channelLuts[2] };
    if (!gl.Renderer->DrawChannelLut (gl.Renderer, tex->ImplTexture, luts, sx,
                                      sy, width, height, dx, dy))
        gl.CurrentError = GL_INVALID_OPERATION;

    /** the renderer state changed behind the cached one */
    PS2GL_InvalidateDrawCaches ();
}
