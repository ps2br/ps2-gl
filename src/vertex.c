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
#include <stddef.h>

#include "ps2gl/context.h"

/** 128 bit copies (lq/sq on the EE) */
typedef unsigned int PS2GL_QWord __attribute__ ((mode (TI)));

_Static_assert (sizeof (PS2GL_Vertex) == 48, "3 quadwords per vertex");
_Static_assert (offsetof (PS2GL_Vertex, Normal) == 12
                    && offsetof (PS2GL_Vertex, Color) == 32,
                "(x y z nx) (ny nz s t) (r g b a)");

/** Makes room for a new vertex, flushing independent primitives
 *  (lines, triangles, quads) when the buffer is full.
 *  Returns NULL if the vertex can't be stored. */
static inline PS2GL_Vertex *
PS2GL_NextVertex (void)
{
    if (gl.Draw.VertexCount >= PS2GL_DRAW_MAX_VERTICES)
    {
        GLenum mode = gl.Draw.CurrentMode;
        if (mode != GL_TRIANGLES && mode != GL_QUADS && mode != GL_LINES)
            return NULL;

        glEnd ();
        glBegin (mode);
    }

    return &gl.Draw.Vertices[gl.Draw.VertexCount++];
}

static void PS2GL_PushVertexFull (GLfloat x, GLfloat y, GLfloat z);

/** The position + the current normal, texture coordinates and color: the
 *  last 2 quadwords are copied from gl.Draw.Current as they are. A full
 *  buffer is handled out of line (tail call: no stack frame here) */
static inline void
PS2GL_PushVertex (GLfloat x, GLfloat y, GLfloat z)
{
    if (__builtin_expect (gl.Draw.VertexCount >= PS2GL_DRAW_MAX_VERTICES, 0))
    {
        PS2GL_PushVertexFull (x, y, z);
        return;
    }
    PS2GL_Vertex *v = &gl.Draw.Vertices[gl.Draw.VertexCount++];

    const PS2GL_QWord *cur = (const PS2GL_QWord *)&gl.Draw.Current;
    PS2GL_QWord *dst = (PS2GL_QWord *)v;
    dst[1] = cur[1];
    dst[2] = cur[2];
    v->Coords[0] = x;
    v->Coords[1] = y;
    v->Coords[2] = z;
    v->Normal[0] = gl.Draw.Current.Normal[0];
}

static void __attribute__ ((noinline))
PS2GL_PushVertexFull (GLfloat x, GLfloat y, GLfloat z)
{
    PS2GL_Vertex *v = PS2GL_NextVertex ();
    if (!v)
        return;
    *v = gl.Draw.Current;
    v->Coords[0] = x;
    v->Coords[1] = y;
    v->Coords[2] = z;
}

void
glVertex2i (GLint x, GLint y)
{
    PS2GL_PushVertex ((GLfloat)x, (GLfloat)y, 0.f);
}

PS2GL_HOT void
glVertex2f (GLfloat x, GLfloat y)
{
    PS2GL_PushVertex (x, y, 0.f);
}

PS2GL_HOT void
glVertex3f (GLfloat x, GLfloat y, GLfloat z)
{
    PS2GL_PushVertex (x, y, z);
}

void
glVertexPointer (GLint size, GLenum type, GLsizei stride,
                 const GLvoid *pointer)
{
    PS2GL_FLUSH_QUADS ();
    gl.Draw.CurrentVertexArray.Size = size;
    gl.Draw.CurrentVertexArray.Type = type;
    gl.Draw.CurrentVertexArray.Stride = stride;
    gl.Draw.CurrentVertexArray.Pointer = pointer;
}
