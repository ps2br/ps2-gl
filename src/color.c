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

#include "ps2gl/context.h"

void
glColor3f (GLfloat red, GLfloat green, GLfloat blue)
{
    gl.Draw.Current.Color[0] = red;
    gl.Draw.Current.Color[1] = green;
    gl.Draw.Current.Color[2] = blue;
    gl.Draw.Current.Color[3] = 1.f;
}

void
glColor4f (GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha)
{
    gl.Draw.Current.Color[0] = red;
    gl.Draw.Current.Color[1] = green;
    gl.Draw.Current.Color[2] = blue;
    gl.Draw.Current.Color[3] = alpha;
}

PS2GL_HOT void
glColor4ub (GLubyte red, GLubyte green, GLubyte blue, GLubyte alpha)
{
    /** i / 255.f computed once: the same values as the division, which is
     *  slow on the EE */
    static GLfloat table[256];
    static GLboolean ready;
    if (!ready)
    {
        for (int i = 0; i < 256; i++)
            table[i] = i / 255.f;
        ready = GL_TRUE;
    }

    gl.Draw.Current.Color[0] = table[red];
    gl.Draw.Current.Color[1] = table[green];
    gl.Draw.Current.Color[2] = table[blue];
    gl.Draw.Current.Color[3] = table[alpha];
}

void
glColorPointer (GLint size, GLenum type, GLsizei stride, const GLvoid *pointer)
{
    PS2GL_FLUSH_QUADS ();
    gl.Draw.CurrentColorArray.Size = size;
    gl.Draw.CurrentColorArray.Type = type;
    gl.Draw.CurrentColorArray.Stride = stride;
    gl.Draw.CurrentColorArray.Pointer = pointer;
}
