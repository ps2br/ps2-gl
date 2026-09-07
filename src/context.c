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

PS2GL_Context gl;

void
PS2GL_Init (PS2GL_Renderer *r)
{
    memset (&gl, 0, sizeof gl);
    memset (&gl.Draw, 0, sizeof gl.Draw);
    memset (&gl.Tex, 0, sizeof gl.Tex);

    gl.Renderer = r;

    gl.ViewportWidth = r->GetWidth (r);
    gl.ViewportHeight = r->GetHeight (r);
    gl.Matrix.Mode = GL_MODELVIEW;
    gl.CurrentError = 0;

    PS2GL_MatrixIdentity (gl.Matrix.ModelView);
    PS2GL_MatrixIdentity (gl.Matrix.Projection);

    /** TODO: implement all the OpenGL Capabilities */
    gl.Caps.Texture2D = 0;
    gl.Caps.Scissor = 0;
    gl.Caps.DepthBufferWriteEnable = 1;
    gl.Caps.DepthTest = 0;

    gl.Hints.LineSmooth = GL_DONT_CARE;
    gl.Hints.PolygonSmooth = GL_DONT_CARE;
    gl.Hints.PointSmooth = GL_DONT_CARE;
    gl.Hints.PerpectiveCorrection = GL_DONT_CARE;
    gl.Hints.Fog = GL_DONT_CARE;

    gl.Draw.CurrentColor[0] = 0.f;
    gl.Draw.CurrentColor[1] = 0.f;
    gl.Draw.CurrentColor[2] = 0.f;
    gl.Draw.CurrentColor[3] = 1.f;

    gl.Draw.CurrentNormal[0] = 0.f;
    gl.Draw.CurrentNormal[1] = 0.f;
    gl.Draw.CurrentNormal[2] = 1.f;

    gl.Draw.CurrentDepthFunc = GL_ALWAYS;

    gl.Draw.LineWidth = 1.f;
    gl.Draw.PointSize = 1.f;
    gl.Draw.Polygon.FrontMode = GL_FILL;
    gl.Draw.Polygon.BackMode = GL_FILL;
    gl.Draw.Scissor.X = 0;
    gl.Draw.Scissor.Y = 0;
    gl.Draw.Scissor.Width = 0;
    gl.Draw.Scissor.Height = 0;

    gl.Tex.CurrentTexCoords[0] = 0.f;
    gl.Tex.CurrentTexCoords[1] = 0.f;
}

void
PS2GL_Shutdown (void)
{
}
