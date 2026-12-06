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

#include "ps2gl/context.h"

#include <string.h>

#include <GL/gl.h>
#include <tamtypes.h>

#include "ps2gl/matrix.h"
#include "ps2gl/render.h"
#include "ps2gl/texture.h"

PS2GL_Context gl;

/** The renderer SwapBuffers called by the application: the pending quads
 *  belong to the frame being finished */
static void (*PS2GL_RendererSwapBuffers) (PS2GL_Renderer *);

static void
PS2GL_SwapBuffers (PS2GL_Renderer *r)
{
    PS2GL_FLUSH_QUADS ();
    PS2GL_RendererSwapBuffers (r);
    PS2GL_FreeDeletedLists ();
}

void
PS2GL_Init (PS2GL_Renderer *r)
{
    memset (&gl, 0, sizeof gl);
    memset (&gl.Draw, 0, sizeof gl.Draw);
    PS2GL_InvalidateDrawCaches ();
    memset (&gl.Tex, 0, sizeof gl.Tex);

    gl.Renderer = r;
    if (r->SwapBuffers != PS2GL_SwapBuffers)
    {
        PS2GL_RendererSwapBuffers = r->SwapBuffers;
        r->SwapBuffers = PS2GL_SwapBuffers;
    }

    gl.ViewportWidth = r->GetWidth (r);
    gl.ViewportHeight = r->GetHeight (r);
    gl.Matrix.Mode = GL_MODELVIEW;
    gl.CurrentError = 0;

    PS2GL_MatrixIdentity (gl.Matrix.ModelView);
    PS2GL_MatrixIdentity (gl.Matrix.Projection);

    /** TODO: implement all the OpenGL Capabilities */
    gl.Caps.Texture2D = 0;
    gl.Caps.Scissor = 0;
    gl.Caps.AlphaTest = 0;
    gl.Caps.DepthBufferWriteEnable = 1;
    gl.Caps.DepthTest = 0;
    gl.Caps.Blend = 0;
    gl.Caps.CullFace = 0;
    gl.Caps.Lighting = 0;

    gl.Hints.LineSmooth = GL_DONT_CARE;
    gl.Hints.PolygonSmooth = GL_DONT_CARE;
    gl.Hints.PointSmooth = GL_DONT_CARE;
    gl.Hints.PerpectiveCorrection = GL_DONT_CARE;
    gl.Hints.Fog = GL_DONT_CARE;

    /** OpenGL defaults */
    gl.Draw.Current.Color[0] = 1.f;
    gl.Draw.Current.Color[1] = 1.f;
    gl.Draw.Current.Color[2] = 1.f;
    gl.Draw.Current.Color[3] = 1.f;

    gl.Draw.ClearColor[0] = 0.f;
    gl.Draw.ClearColor[1] = 0.f;
    gl.Draw.ClearColor[2] = 0.f;
    gl.Draw.ClearColor[3] = 0.f;
    gl.Draw.ClearDepth = 1.f;

    gl.Draw.Current.Normal[0] = 0.f;
    gl.Draw.Current.Normal[1] = 0.f;
    gl.Draw.Current.Normal[2] = 1.f;

    gl.Draw.CurrentDepthFunc = GL_LESS;
    gl.Draw.CurrentShadeModel = GL_SMOOTH;
    gl.Draw.CurrentMode = GL_TRIANGLES;

    gl.Draw.BlendSrc = GL_ONE;
    gl.Draw.BlendDst = GL_ZERO;
    gl.Draw.BlendEquation = GL_FUNC_ADD;
    gl.Draw.CullFaceMode = GL_BACK;
    gl.Draw.FrontFace = GL_CCW;

    gl.Draw.LineWidth = 1.f;
    gl.Draw.PointSize = 1.f;
    gl.Draw.Polygon.FrontMode = GL_FILL;
    gl.Draw.Polygon.BackMode = GL_FILL;
    gl.Draw.AlphaFunc = GL_ALWAYS;
    gl.Draw.AlphaRef = 0.f;

    gl.Draw.Scissor.X = 0;
    gl.Draw.Scissor.Y = 0;
    gl.Draw.Scissor.Width = 0;
    gl.Draw.Scissor.Height = 0;

    gl.Draw.Current.TexCoords[0] = 0.f;
    gl.Draw.Current.TexCoords[1] = 0.f;
}

void
PS2GL_Shutdown (void)
{
    gl.Draw.PendingQuads = GL_FALSE;
    if (gl.Renderer && gl.Renderer->SwapBuffers == PS2GL_SwapBuffers)
        gl.Renderer->SwapBuffers = PS2GL_RendererSwapBuffers;
    for (GLuint id = 1; id < PS2GL_TEXTURES_MAX; id++)
    {
        if (gl.Tex.Textures[id].Used)
            glDeleteTextures (1, &id);
    }

    PS2GL_FreeDeletedLists ();

    if (gl.Renderer && gl.Renderer->DeInit)
        gl.Renderer->DeInit (gl.Renderer);

    gl.Renderer = NULL;
}
