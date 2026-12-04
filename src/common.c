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

#include <debug.h>
#include <string.h>

PS2GL_HOT void
glNormal3f (GLfloat nx, GLfloat ny, GLfloat nz)
{
    gl.Draw.Current.Normal[0] = nx;
    gl.Draw.Current.Normal[1] = ny;
    gl.Draw.Current.Normal[2] = nz;
}

/** Stores an OpenGL capability, unknown ones set GL_INVALID_ENUM */
PS2GL_HOT static void
PS2GL_SetCapability (GLenum cap, GLboolean value)
{
    switch (cap)
    {
    case GL_TEXTURE_2D:
        gl.Caps.Texture2D = value;
        break;
    case GL_SCISSOR_TEST:
        gl.Caps.Scissor = value;
        gl.Draw.StateSerial++;
        break;
    case GL_DEPTH_TEST:
        gl.Caps.DepthTest = value;
        gl.Draw.StateSerial++;
        break;
    case GL_BLEND:
        gl.Caps.Blend = value;
        gl.Draw.StateSerial++;
        break;
    case GL_CULL_FACE:
        gl.Caps.CullFace = value;
        break;
    case GL_LIGHTING:
        gl.Caps.Lighting = value;
        break;
    case GL_ALPHA_TEST:
        gl.Caps.AlphaTest = value;
        gl.Draw.StateSerial++;
        break;

    /** Accepted but without effect on the GS */
    case GL_DITHER:
    case GL_NORMALIZE:
    case GL_LIGHT0:
    case GL_COLOR_MATERIAL:
    case GL_FOG:
    case GL_LINE_SMOOTH:
    case GL_POLYGON_SMOOTH:
    case GL_POINT_SMOOTH:
    case GL_POLYGON_OFFSET_FILL:
    case GL_POLYGON_OFFSET_LINE:
    case GL_POLYGON_OFFSET_POINT:
    case GL_COLOR_LOGIC_OP:
    case GL_STENCIL_TEST:
#ifdef GL_RESCALE_NORMAL
    case GL_RESCALE_NORMAL:
#endif
        break;

    default:
        gl.CurrentError = GL_INVALID_ENUM;
        break;
    }
}

/** TODO: implement all the OpenGL Capabilities */
PS2GL_HOT void
glEnable (GLenum cap)
{
    /** raylib switches texturing on and off around every quad: the
     *  pending quads keep their texture (see glBegin) */
    if (cap == GL_TEXTURE_2D)
    {
        gl.Caps.Texture2D = GL_TRUE;
        return;
    }
    PS2GL_FLUSH_QUADS ();
    PS2GL_SetCapability (cap, GL_TRUE);
}

/** TODO: implement all the OpenGL Capabilities */
PS2GL_HOT void
glDisable (GLenum cap)
{
    /** raylib switches texturing on and off around every quad: the
     *  pending quads keep their texture (see glBegin) */
    if (cap == GL_TEXTURE_2D)
    {
        gl.Caps.Texture2D = GL_FALSE;
        return;
    }
    PS2GL_FLUSH_QUADS ();
    PS2GL_SetCapability (cap, GL_FALSE);
}

GLboolean
glIsEnabled (GLenum cap)
{
    PS2GL_FLUSH_QUADS ();
    switch (cap)
    {
    case GL_TEXTURE_2D:
        return gl.Caps.Texture2D;
    case GL_SCISSOR_TEST:
        return gl.Caps.Scissor;
    case GL_ALPHA_TEST:
        return gl.Caps.AlphaTest;
    case GL_DEPTH_TEST:
        return gl.Caps.DepthTest;
    case GL_BLEND:
        return gl.Caps.Blend;
    case GL_CULL_FACE:
        return gl.Caps.CullFace;
    case GL_LIGHTING:
        return gl.Caps.Lighting;
    default:
        return GL_FALSE;
    }
}

static void
PS2GL_SetClientState (GLenum cap, GLboolean value)
{
    switch (cap)
    {
    case GL_VERTEX_ARRAY:
        gl.Draw.CurrentVertexArray.Enabled = value;
        break;
    case GL_NORMAL_ARRAY:
        gl.Draw.CurrentNormalArray.Enabled = value;
        break;
    case GL_COLOR_ARRAY:
        gl.Draw.CurrentColorArray.Enabled = value;
        break;
    case GL_TEXTURE_COORD_ARRAY:
        gl.Tex.CurrentTexCoordsArray.Enabled = value;
        break;
    case GL_EDGE_FLAG_ARRAY:
    case GL_INDEX_ARRAY:
        /** not supported, ignored */
        break;
    default:
        gl.CurrentError = GL_INVALID_ENUM;
        break;
    }
}

void
glEnableClientState (GLenum cap)
{
    PS2GL_FLUSH_QUADS ();
    PS2GL_SetClientState (cap, GL_TRUE);
}

void
glDisableClientState (GLenum cap)
{
    PS2GL_FLUSH_QUADS ();
    PS2GL_SetClientState (cap, GL_FALSE);
}

void
glNormalPointer (GLenum type, GLsizei stride, const GLvoid *pointer)
{
    PS2GL_FLUSH_QUADS ();
    gl.Draw.CurrentNormalArray.Type = type;
    gl.Draw.CurrentNormalArray.Stride = stride;
    gl.Draw.CurrentNormalArray.Pointer = pointer;
}

const GLubyte *
glGetString (GLenum name)
{
    PS2GL_FLUSH_QUADS ();
    switch (name)
    {
    case GL_VENDOR:
        return (const GLubyte *)"ps2br-ps2gl";
    case GL_VERSION:
        return (const GLubyte *)"1.1";
    case GL_RENDERER:
        return (const GLubyte *)"PS2-gsKit";
    case GL_EXTENSIONS:
        return (const GLubyte *)"GL_EXT_framebuffer_object "
                                "GL_PS2_screen_texture GL_PS2_draw_bounds "
                                "GL_PS2_channel_lut";
    }
    gl.CurrentError = GL_INVALID_ENUM;
    return NULL;
}

GLenum
glGetError (void)
{
    GLenum error = gl.CurrentError;
    gl.CurrentError = GL_NO_ERROR;
    return error;
}

void
glHint (GLenum target, GLenum mode)
{
    PS2GL_FLUSH_QUADS ();
    if (mode != GL_FASTEST && mode != GL_NICEST && mode != GL_DONT_CARE)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    switch (target)
    {
    case GL_LINE_SMOOTH_HINT:
        gl.Hints.LineSmooth = mode;
        break;
    case GL_POLYGON_SMOOTH_HINT:
        gl.Hints.PolygonSmooth = mode;
        break;
    case GL_POINT_SMOOTH_HINT:
        gl.Hints.PointSmooth = mode;
        break;
    case GL_PERSPECTIVE_CORRECTION_HINT:
        gl.Hints.PerpectiveCorrection = mode;
        break;
    case GL_FOG_HINT:
        gl.Hints.Fog = mode;
        break;
    default:
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }
}

void
glGetFloatv (GLenum pname, GLfloat *params)
{
    PS2GL_FLUSH_QUADS ();
    if (!params)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    switch (pname)
    {
    case GL_LINE_WIDTH:
        *params = gl.Draw.LineWidth;
        break;
    case GL_POINT_SIZE:
        *params = gl.Draw.PointSize;
        break;
    case GL_MODELVIEW_MATRIX:
        memcpy (params, gl.Matrix.ModelView, sizeof (gl.Matrix.ModelView));
        break;
    case GL_PROJECTION_MATRIX:
        memcpy (params, gl.Matrix.Projection, sizeof (gl.Matrix.Projection));
        break;
    case GL_COLOR_CLEAR_VALUE:
        memcpy (params, gl.Draw.ClearColor, sizeof (gl.Draw.ClearColor));
        break;
    case GL_CURRENT_COLOR:
        memcpy (params, gl.Draw.Current.Color, sizeof (gl.Draw.Current.Color));
        break;
    default:
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }
}

void
glGetIntegerv (GLenum pname, GLint *params)
{
    PS2GL_FLUSH_QUADS ();
    if (!params)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    switch (pname)
    {
    case GL_VIEWPORT:
        params[0] = gl.ViewportX;
        params[1] = gl.ViewportY;
        params[2] = gl.ViewportWidth;
        params[3] = gl.ViewportHeight;
        break;
    case GL_MAX_TEXTURE_SIZE:
        *params = 1024;
        break;
    case GL_TEXTURE_BINDING_2D:
        *params = (GLint)gl.Tex.BoundTexture;
        break;
    case GL_FRAMEBUFFER_BINDING_EXT:
        *params = (GLint)gl.Fb.BoundFramebuffer;
        break;
    default:
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }
}

void
glPolygonMode (GLenum face, GLenum mode)
{
    PS2GL_FLUSH_QUADS ();
    if (mode != GL_POINT && mode != GL_LINE && mode != GL_FILL)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    switch (face)
    {
    case GL_FRONT:
        gl.Draw.Polygon.FrontMode = mode;
        break;
    case GL_BACK:
        gl.Draw.Polygon.BackMode = mode;
        break;
    case GL_FRONT_AND_BACK:
        gl.Draw.Polygon.FrontMode = mode;
        gl.Draw.Polygon.BackMode = mode;
        break;
    default:
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    };
}

void
glScissor (GLint x, GLint y, GLsizei width, GLsizei height)
{
    PS2GL_FLUSH_QUADS ();
    gl.Draw.Scissor.X = x;
    gl.Draw.Scissor.Y = y;
    gl.Draw.Scissor.Width = width;
    gl.Draw.Scissor.Height = height;
    gl.Draw.StateSerial++;
}

void
glDepthMask (GLboolean flag)
{
    PS2GL_FLUSH_QUADS ();
    gl.Caps.DepthBufferWriteEnable = flag;
    gl.Draw.StateSerial++;
}

void
glShadeModel (GLenum mode)
{
    PS2GL_FLUSH_QUADS ();
    if (mode != GL_SMOOTH && mode != GL_FLAT)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    gl.Draw.CurrentShadeModel = mode;
}

void
glDepthFunc (GLenum func)
{
    PS2GL_FLUSH_QUADS ();
    switch (func)
    {
    case GL_NEVER:
    case GL_LESS:
    case GL_EQUAL:
    case GL_LEQUAL:
    case GL_GREATER:
    case GL_NOTEQUAL:
    case GL_GEQUAL:
    case GL_ALWAYS:
        gl.Draw.CurrentDepthFunc = func;
        gl.Draw.StateSerial++;
        break;
    default:
        gl.CurrentError = GL_INVALID_ENUM;
    }
}

void
glBlendFunc (GLenum sfactor, GLenum dfactor)
{
    PS2GL_FLUSH_QUADS ();
    gl.Draw.BlendSrc = sfactor;
    gl.Draw.BlendDst = dfactor;
    gl.Draw.StateSerial++;
}

/** OpenGL 1.2 (ARB_imaging): the GS can add or subtract, not take the
 *  minimum/maximum */
void
glBlendEquation (GLenum mode)
{
    PS2GL_FLUSH_QUADS ();
    switch (mode)
    {
    case GL_FUNC_ADD:
    case GL_FUNC_SUBTRACT:
    case GL_FUNC_REVERSE_SUBTRACT:
        gl.Draw.BlendEquation = mode;
        gl.Draw.StateSerial++;
        break;
    case GL_MIN:
    case GL_MAX:
        gl.CurrentError = GL_INVALID_OPERATION;
        break;
    default:
        gl.CurrentError = GL_INVALID_ENUM;
    }
}

void
glCullFace (GLenum mode)
{
    PS2GL_FLUSH_QUADS ();
    if (mode != GL_FRONT && mode != GL_BACK && mode != GL_FRONT_AND_BACK)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    gl.Draw.CullFaceMode = mode;
}

void
glFrontFace (GLenum mode)
{
    PS2GL_FLUSH_QUADS ();
    if (mode != GL_CW && mode != GL_CCW)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    gl.Draw.FrontFace = mode;
}

void
glLineWidth (GLfloat width)
{
    PS2GL_FLUSH_QUADS ();
    if (width <= 0.f)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    /** TODO: the GS only draws 1 pixel wide lines */
    gl.Draw.LineWidth = width;
}

void
glPointSize (GLfloat size)
{
    PS2GL_FLUSH_QUADS ();
    if (size <= 0.f)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    gl.Draw.PointSize = size;
}

void
glColorMask (GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha)
{
    PS2GL_FLUSH_QUADS ();
    /** TODO: map into the GS FRAME register FBMSK */
    (void)red;
    (void)green;
    (void)blue;
    (void)alpha;
}

void
glPixelStorei (GLenum pname, GLint param)
{
    PS2GL_FLUSH_QUADS ();
    /** Pixel data is always read tightly packed */
    (void)pname;
    (void)param;
}

void
glFlush (void)
{
    PS2GL_FLUSH_QUADS ();
}

void
glFinish (void)
{
    PS2GL_FLUSH_QUADS ();
}

void
glAlphaFunc (GLenum func, GLclampf ref)
{
    PS2GL_FLUSH_QUADS ();
    switch (func)
    {
    case GL_NEVER:
    case GL_LESS:
    case GL_EQUAL:
    case GL_LEQUAL:
    case GL_GREATER:
    case GL_NOTEQUAL:
    case GL_GEQUAL:
    case GL_ALWAYS:
        break;
    default:
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    gl.Draw.AlphaFunc = func;
    gl.Draw.AlphaRef = ref < 0.f ? 0.f : (ref > 1.f ? 1.f : ref);
    gl.Draw.StateSerial++;
}
