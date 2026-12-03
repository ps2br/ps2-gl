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

    int w = r->GetWidth (r), h = r->GetHeight (r);
    int x0 = (int)floorf (bounds.X0 > 0.f ? bounds.X0 : 0.f);
    int y0 = (int)floorf (bounds.Y0 > 0.f ? bounds.Y0 : 0.f);
    int x1 = bounds.X1 < (float)w ? (int)ceilf (bounds.X1) : w;
    int y1 = bounds.Y1 < (float)h ? (int)ceilf (bounds.Y1) : h;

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
