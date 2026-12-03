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

#ifndef ps2gl_texture_h
#define ps2gl_texture_h

#include <GL/gl.h>

#include "ps2gl/render.h"
#include "ps2gl/types.h"

#define PS2GL_TEXTURES_MAX 256

typedef struct ps2gl_texture_t
{
    PS2GL_ImplTexture *ImplTexture;
    int Width, Height;
    int Used;

    GLint MinFilter;
    GLint MagFilter;
    GLint WrapS, WrapT;

    /** Textures with up to 256 colors are stored as 4 or 8 bit indices into
     *  a palette (4 to 8 times less VRAM), see PS2GL_SetAutoPalette.
     *  Palette: the colors (RGBA32 texels), NULL for RGBA32 textures */
    u32 *Palette;
    int PaletteBits; /** 4, 8, or 0 for RGBA32 textures */

    /** color attachment of a framebuffer: RGBA32 in reserved VRAM */
    GLboolean IsRenderTarget;
    /** the image is the screen, see glTexImageScreenPS2 */
    GLboolean IsScreenTexture;
    /** every texel is opaque white (raylib's shapes texture): drawn
     *  untextured, the GS modulation (texel * color >> 7) can't give back
     *  every color exactly */
    GLboolean IsWhite;
} PS2GL_Texture;

typedef struct ps2_texture_context_t
{
    PS2GL_Texture Textures[PS2GL_TEXTURES_MAX];

    PS2GL_2DCoords CurrentTexCoords; // for immediate mode
    GLuint BoundTexture;

    PS2GL_Array CurrentTexCoordsArray;

    GLboolean NoAutoPalette; /** see PS2GL_SetAutoPalette */
} PS2GL_TextureContext;

/**
 * Textures specified with glTexImage2D that have at most 16 (256) different
 * colors are stored with 4 (8) bit indices into a palette: lossless, 8 (4)
 * times less VRAM and upload time than RGBA32. Enabled by default.
 * glTexSubImage2D on such a texture turns it back into RGBA32.
 */
void PS2GL_SetAutoPalette (GLboolean enabled);

/** Turns a texture into a render target (see framebuffer.h), returns
 *  GL_FALSE when it has no image, the renderer can't draw into textures or
 *  there is no VRAM left */
GLboolean PS2GL_MakeTextureRenderTarget (GLuint texture);

#endif
