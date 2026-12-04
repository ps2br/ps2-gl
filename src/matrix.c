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

#include "ps2gl/matrix.h"

#include <GL/gl.h>
#include <math.h>
#include <string.h>
#include <linmath.h>

#include "ps2gl/context.h"

void
PS2GL_MatrixIdentity (mat4x4 m)
{
    mat4x4_identity(m);
}

void
PS2GL_TransformVertex(float x, float y, float z,
                    float *outX, float *outY, float *outZ)
{
    vec4 v = { x, y, z, 1.0f };
    vec4 mv;
    vec4 clip;

    mat4x4_mul_vec4(mv, gl.Matrix.ModelView, v);
    mat4x4_mul_vec4(clip, gl.Matrix.Projection, mv);

    if (clip[3] != 0.0f)
    {
        clip[0] /= clip[3];
        clip[1] /= clip[3];
        clip[2] /= clip[3];
    }

    *outX = clip[0];
    *outY = clip[1];
    *outZ = clip[2];
}

mat4x4 *PS2GL_CurrentMatrix (void)
{
    /** scratch matrix while GL_TEXTURE is selected (not implemented) */
    static mat4x4 texture;

    if (gl.Matrix.Mode == GL_PROJECTION)
        return &gl.Matrix.Projection;
    if (gl.Matrix.Mode == GL_TEXTURE)
        return &texture;

    return &gl.Matrix.ModelView;
}

PS2GL_HOT void
PS2GL_MatrixMultiply (mat4x4 out, const mat4x4 a, const mat4x4 b)
{
    mat4x4_mul(out, a, b);
}

void
glMatrixMode (GLenum mode)
{
    PS2GL_FLUSH_QUADS ();
    switch (mode)
    {
    case GL_MODELVIEW:
    case GL_PROJECTION:
        gl.Matrix.Mode = mode;
        break;
    case GL_TEXTURE:
        /** TODO: texture matrix, operations on it are ignored */
        gl.Matrix.Mode = mode;
        break;
    default:
        gl.CurrentError = GL_INVALID_ENUM;
        break;
    }
}

void
glLoadIdentity (void)
{
    PS2GL_FLUSH_QUADS ();
    gl.Matrix.Serial++;
    if (gl.Matrix.Mode == GL_MODELVIEW)
    {
        PS2GL_MatrixIdentity (gl.Matrix.ModelView);
    }
    else if (gl.Matrix.Mode == GL_PROJECTION)
    {
        PS2GL_MatrixIdentity (gl.Matrix.Projection);
    }
}

PS2GL_HOT void
glPushMatrix (void)
{
    PS2GL_FLUSH_QUADS ();

    if (gl.Matrix.Mode == GL_MODELVIEW)
    {
        if (gl.Matrix.ModelViewTop >= PS2GL_MATRIX_STACK_MAX)
        {
            gl.CurrentError = GL_STACK_OVERFLOW;
            return;
        }
        memcpy (gl.Matrix.ModelViewStack[gl.Matrix.ModelViewTop++],
                gl.Matrix.ModelView, sizeof (GLfloat) * 16);
    }
    else if (gl.Matrix.Mode == GL_PROJECTION)
    {
        if (gl.Matrix.ProjectionTop >= PS2GL_MATRIX_STACK_MAX)
        {
            gl.CurrentError = GL_STACK_OVERFLOW;
            return;
        }
        memcpy (gl.Matrix.ProjectionStack[gl.Matrix.ProjectionTop++],
                gl.Matrix.Projection, sizeof (GLfloat) * 16);
    }
}

PS2GL_HOT void
glPopMatrix (void)
{
    PS2GL_FLUSH_QUADS ();
    gl.Matrix.Serial++;
    if (gl.Matrix.Mode == GL_MODELVIEW)
    {
        if (gl.Matrix.ModelViewTop <= 0)
        {
            gl.CurrentError = GL_STACK_UNDERFLOW;
            return;
        }
        memcpy (gl.Matrix.ModelView,
                gl.Matrix.ModelViewStack[--gl.Matrix.ModelViewTop],
                sizeof (GLfloat) * 16);
    }
    else if (gl.Matrix.Mode == GL_PROJECTION)
    {
        if (gl.Matrix.ProjectionTop <= 0)
        {
            gl.CurrentError = GL_STACK_UNDERFLOW;
            return;
        }
        memcpy (gl.Matrix.Projection,
                gl.Matrix.ProjectionStack[--gl.Matrix.ProjectionTop],
                sizeof (GLfloat) * 16);
    }
}

void
glMultMatrixf (const GLfloat *m)
{
    PS2GL_FLUSH_QUADS ();
    gl.Matrix.Serial++;
    mat4x4 temp;
    memcpy(temp, m, sizeof(temp));

    mat4x4 *current = PS2GL_CurrentMatrix();

    mat4x4 result;
    mat4x4_mul(result, *current, temp);

    memcpy(*current, result, sizeof(result));
}

PS2GL_HOT void
glTranslatef (GLfloat x, GLfloat y, GLfloat z)
{
    PS2GL_FLUSH_QUADS ();
    GLfloat m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1 };

    glMultMatrixf (m);
}

void
glScalef (GLfloat x, GLfloat y, GLfloat z)
{
    PS2GL_FLUSH_QUADS ();
    GLfloat m[16] = { x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1 };

    glMultMatrixf (m);
}

void
glRotatef (GLfloat angle, GLfloat x, GLfloat y, GLfloat z)
{
    PS2GL_FLUSH_QUADS ();
    GLfloat len = sqrtf (x * x + y * y + z * z);
    if (len == 0.f)
        return;
    x /= len;
    y /= len;
    z /= len;

    GLfloat rad = angle * 0.0174532925f;
    GLfloat c = cosf (rad);
    GLfloat s = sinf (rad);

    GLfloat m[16] = { x * x * (1 - c) + c,
                      y * x * (1 - c) + z * s,
                      x * z * (1 - c) - y * s,
                      0,

                      x * y * (1 - c) - z * s,
                      y * y * (1 - c) + c,
                      y * z * (1 - c) + x * s,
                      0,

                      x * z * (1 - c) + y * s,
                      y * z * (1 - c) - x * s,
                      z * z * (1 - c) + c,
                      0,

                      0,
                      0,
                      0,
                      1 };

    glMultMatrixf (m);
}

void
glOrtho (GLdouble left, GLdouble right, GLdouble bottom, GLdouble top,
         GLdouble znear, GLdouble zfar)
{
    PS2GL_FLUSH_QUADS ();
    GLfloat m[16] = { 0 };

    m[0] = 2.0f / (right - left);
    m[5] = 2.0f / (top - bottom);
    m[10] = -2.0f / (zfar - znear);

    m[12] = -(right + left) / (right - left);
    m[13] = -(top + bottom) / (top - bottom);
    m[14] = -(zfar + znear) / (zfar - znear);

    m[15] = 1.0f;

    glMultMatrixf (m);
}

void
glFrustum (GLdouble left, GLdouble right, GLdouble bottom, GLdouble top,
           GLdouble znear, GLdouble zfar)
{
    PS2GL_FLUSH_QUADS ();
    GLfloat m[16] = { 0 };

    m[0] = (2.0f * znear) / (right - left);

    m[5] = (2.0f * znear) / (top - bottom);

    m[8] = (right + left) / (right - left);

    m[9] = (top + bottom) / (top - bottom);

    m[10] = -(zfar + znear) / (zfar - znear);

    m[11] = -1.0f;

    m[14] = -(2.0f * zfar * znear) / (zfar - znear);

    glMultMatrixf (m);
}

void
glLoadMatrixf (const GLfloat *m)
{
    PS2GL_FLUSH_QUADS ();
    gl.Matrix.Serial++;
    memcpy (*PS2GL_CurrentMatrix (), m, sizeof (mat4x4));
}
