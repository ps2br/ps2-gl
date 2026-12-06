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

#ifndef ps2gl_draw_h
#define ps2gl_draw_h

#include <GL/gl.h>

#include "ps2gl/types.h"

typedef struct ps2_polygon_t
{
    GLenum FrontMode;
    GLenum BackMode;
} PS2GL_Polygon;

typedef struct ps2_scissor
{
    GLint X, Y;
    GLsizei Width, Height;
} PS2GL_Scissor;

/** divisible by 2, 3 and 4 so big batches can be split safely */
#define PS2GL_DRAW_MAX_VERTICES 4092

typedef struct ps2_draw_context_t
{
    /** 16 byte aligned: the VU0 reads the vertices as quadwords */
    PS2GL_Vertex Vertices[PS2GL_DRAW_MAX_VERTICES] __attribute__ ((aligned (16)));
    int VertexCount;

    /** GL_QUADS of glBegin/glEnd pairs in a row are drawn together: glEnd
     *  leaves them pending, the next glBegin appends to them when the mode
     *  and texture are the same. Any other GL call flushes them first */
    GLboolean PendingQuads;
    GLboolean PendingTexture2D;
    GLuint PendingBoundTexture;

    /** current color, normal and texture coordinates (Coords unused),
     *  copied into every new vertex as whole quadwords */
    PS2GL_Vertex Current __attribute__ ((aligned (16)));
    PS2GL_Color ClearColor;
    GLclampf ClearDepth;

    GLenum CurrentMode;
    GLenum CurrentShadeModel;
    GLenum CurrentDepthFunc;

    GLenum BlendSrc;
    GLenum BlendDst;
    GLenum BlendEquation;
    GLenum CullFaceMode;
    GLenum FrontFace;

    GLenum AlphaFunc;
    GLclampf AlphaRef;

    GLfloat LineWidth;
    GLfloat PointSize;

    PS2GL_Polygon Polygon;
    PS2GL_Scissor Scissor;

    /** incremented by every change of the render state sent to the
     *  renderer (scissor, depth, blending, alpha test) and of the viewport */
    unsigned StateSerial;

    /** used for glDrawArrays */
    PS2GL_Array CurrentVertexArray;
    PS2GL_Array_NoSize CurrentNormalArray;
    PS2GL_Array CurrentColorArray;
} PS2GL_DrawContext;

/** Forgets the render state and matrices cached by glEnd, they are sent
 *  to the renderer again on the next draw */
void PS2GL_InvalidateDrawCaches (void);

/** Frees the storage of the display lists deleted or compiled again (the
 *  DMA of the frame could still read it): after the end of the frame */
void PS2GL_FreeDeletedLists (void);

/** Draws the pending GL_QUADS (see PendingQuads) */
void PS2GL_FlushQuads (void);

#endif
