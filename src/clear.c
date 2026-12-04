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

#include <GL/gl.h>
#include <tamtypes.h>

#include "ps2gl/context.h"
#include "ps2gl/render.h"

void
glClearColor (GLclampf r, GLclampf g, GLclampf b, GLclampf a)
{
    PS2GL_FLUSH_QUADS ();
    if (r < 0.f)
        r = 0.f;
    if (r > 1.f)
        r = 1.f;

    if (g < 0.f)
        g = 0.f;
    if (g > 1.f)
        g = 1.f;

    if (b < 0.f)
        b = 0.f;
    if (b > 1.f)
        b = 1.f;

    if (a < 0.f)
        a = 0.f;
    if (a > 1.f)
        a = 1.f;

    gl.Draw.ClearColor[0] = r;
    gl.Draw.ClearColor[1] = g;
    gl.Draw.ClearColor[2] = b;
    gl.Draw.ClearColor[3] = a;
}

void
glClearDepth (GLclampd depth)
{
    PS2GL_FLUSH_QUADS ();
    if (depth < 0.0)
        depth = 0.0;
    if (depth > 1.0)
        depth = 1.0;

    /** TODO: the gsKit clear always resets the depth to the far plane */
    gl.Draw.ClearDepth = depth;
}

void
glClear (GLbitfield mask)
{
    PS2GL_FLUSH_QUADS ();
    /** NOTE: gsKit_clear also resets the depth buffer to the far plane,
     *  so GL_DEPTH_BUFFER_BIT is honoured together with the color.
     *  TODO: clear only the depth buffer */
    if (mask & (GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT))
        gl.Renderer->ClearColor (gl.Renderer, gl.Draw.ClearColor);
}
