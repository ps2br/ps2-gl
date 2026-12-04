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

#ifndef ps2gl_matrix_h
#define ps2gl_matrix_h

#include <GL/gl.h>
#include <linmath.h>

#define PS2GL_MATRIX_STACK_MAX 32

typedef struct ps2gl_matrix_context
{
    /** 16 byte aligned: the VU0 reads the columns as quadwords */
    mat4x4 ModelView __attribute__ ((aligned (16)));
    mat4x4 Projection __attribute__ ((aligned (16)));

    mat4x4 ModelViewStack[PS2GL_MATRIX_STACK_MAX] __attribute__ ((aligned (16)));
    mat4x4 ProjectionStack[PS2GL_MATRIX_STACK_MAX] __attribute__ ((aligned (16)));

    int ModelViewTop;
    int ProjectionTop;

    GLenum Mode;

    /** incremented every time ModelView or Projection may have changed */
    unsigned Serial;
} PS2GL_MatrixContext;

mat4x4 *PS2GL_CurrentMatrix (void);
void PS2GL_MatrixIdentity (mat4x4);
/** out = a * b, the 3 may be the same matrix. On the PS2 the 3 must be 16 byte
 *  aligned (VU0) */
void PS2GL_MatrixMultiply (mat4x4 out, const mat4x4 a, const mat4x4 b);
void PS2GL_TransformVertex (float, float, float, float *, float *, float *);

#endif
