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

#include "ps2gl/texture.h"

#include <GL/gl.h>
#include <stdlib.h>
#include <string.h>
#include <tamtypes.h>

#include "ps2gl/context.h"
#include "ps2gl/render.h"

void
glGenTextures (GLsizei n, GLuint *textures)
{
    if (n < 0)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    for (GLsizei i = 0; i < n; i++)
    {
        textures[i] = 0;
        for (int id = 1; id < PS2GL_TEXTURES_MAX; id++)
        {
            if (!gl.Tex.Textures[id].Used)
            {
                memset (&gl.Tex.Textures[id], 0, sizeof (PS2GL_Texture));
                gl.Tex.Textures[id].Used = 1;
                gl.Tex.Textures[id].MinFilter = GL_NEAREST_MIPMAP_LINEAR;
                gl.Tex.Textures[id].MagFilter = GL_LINEAR;
                textures[i] = id;
                break;
            }
        }

        if (textures[i] == 0)
            gl.CurrentError = GL_OUT_OF_MEMORY;
    }
}

void
glTexCoord2f (GLfloat u, GLfloat v)
{
    gl.Tex.CurrentTexCoords[0] = u;
    gl.Tex.CurrentTexCoords[1] = v;
}

void
glTexCoordPointer (GLint size, GLenum type, GLsizei stride,
                   const GLvoid *pointer)
{
    gl.Tex.CurrentTexCoordsArray.Size = size;
    gl.Tex.CurrentTexCoordsArray.Type = type;
    gl.Tex.CurrentTexCoordsArray.Stride = stride;
    gl.Tex.CurrentTexCoordsArray.Pointer = pointer;
}

void
glDeleteTextures (GLsizei n, const GLuint *textures)
{
    for (GLsizei i = 0; i < n; i++)
    {
        GLuint id = textures[i];
        if (id == 0 || id >= PS2GL_TEXTURES_MAX)
            continue;

        PS2GL_Texture *tex = &gl.Tex.Textures[id];
        if (tex->ImplTexture)
            gl.Renderer->DestroyImplTexture (gl.Renderer, tex->ImplTexture);
        memset (tex, 0, sizeof *tex);

        if (gl.Tex.BoundTexture == id)
            gl.Tex.BoundTexture = 0;
    }
}

void
glBindTexture (GLenum target, GLuint texture)
{
    if (target != GL_TEXTURE_2D)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    if (texture >= PS2GL_TEXTURES_MAX)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    gl.Tex.BoundTexture = texture;
}

static inline PS2GL_TextureFilter
PS2GL_GLFilterToFilter (GLint filter)
{
    switch (filter)
    {
    case GL_NEAREST:
    case GL_NEAREST_MIPMAP_NEAREST:
    case GL_NEAREST_MIPMAP_LINEAR:
        return PS2GL_FILTER_NEAREST;
    default:
        return PS2GL_FILTER_LINEAR;
    }
}

/** Number of components of a client pixel format, 0 if unsupported */
static int
PS2GL_FormatComponents (GLenum format)
{
    switch (format)
    {
    case GL_RGBA:
        return 4;
    case GL_RGB:
        return 3;
    case GL_LUMINANCE_ALPHA:
        return 2;
    case GL_LUMINANCE:
    case GL_ALPHA:
        return 1;
    default:
        return 0;
    }
}

/** GS texture alpha: 0x80 is fully opaque (1.0) */
#define PS2GL_GS_ALPHA(a) ((u8)(((a) + 1) >> 1))

/** Converts client pixels into GS RGBA32 (PSM_CT32) texels */
static void
PS2GL_ConvertPixels (u8 *dst, const GLubyte *src, GLsizei count,
                     GLenum format)
{
    for (GLsizei i = 0; i < count; i++, dst += 4)
    {
        switch (format)
        {
        case GL_RGBA:
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
            dst[3] = PS2GL_GS_ALPHA (src[3]);
            src += 4;
            break;
        case GL_RGB:
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
            dst[3] = 0x80;
            src += 3;
            break;
        case GL_LUMINANCE_ALPHA:
            dst[0] = dst[1] = dst[2] = src[0];
            dst[3] = PS2GL_GS_ALPHA (src[1]);
            src += 2;
            break;
        case GL_LUMINANCE:
            dst[0] = dst[1] = dst[2] = src[0];
            dst[3] = 0x80;
            src += 1;
            break;
        case GL_ALPHA:
            dst[0] = dst[1] = dst[2] = 0xFF;
            dst[3] = PS2GL_GS_ALPHA (src[0]);
            src += 1;
            break;
        }
    }
}

void
glTexImage2D (GLenum target, GLint level, GLint internal_format, GLsizei width,
              GLsizei height, GLint border, GLenum format, GLenum type,
              const GLvoid *pixels)
{
    (void)internal_format;
    (void)border;

    if (target != GL_TEXTURE_2D)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    if (gl.Tex.BoundTexture == 0)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    if (width <= 0 || height <= 0 || width > 1024 || height > 1024)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    /** TODO: mipmaps, only the base level is used */
    if (level != 0)
        return;

    int components = PS2GL_FormatComponents (format);

    // TODO: support other pixel types (GL_FLOAT, packed 16 bits, ...)
    if (components == 0 || type != GL_UNSIGNED_BYTE)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    PS2GL_Texture *tex = &gl.Tex.Textures[gl.Tex.BoundTexture];

    if (tex->ImplTexture)
    {
        gl.Renderer->DestroyImplTexture (gl.Renderer, tex->ImplTexture);
        tex->ImplTexture = NULL;
    }

    tex->Width = width;
    tex->Height = height;

    /** Everything is stored as RGBA32 on the GS, it keeps the conversion
     *  simple and allows alpha on every format */
    tex->ImplTexture = gl.Renderer->CreateImplTexture (
        width, height, PS2GL_PSM_32, PS2GL_GLFilterToFilter (tex->MagFilter));

    u8 *mem = gl.Renderer->AllocateImplTextureMem (tex->ImplTexture);
    if (!mem)
    {
        gl.Renderer->DestroyImplTexture (gl.Renderer, tex->ImplTexture);
        tex->ImplTexture = NULL;
        gl.CurrentError = GL_OUT_OF_MEMORY;
        return;
    }

    if (pixels)
        PS2GL_ConvertPixels (mem, pixels, width * height, format);
    else
        memset (mem, 0, gl.Renderer->GetImplTextureSize (tex->ImplTexture));

    gl.Renderer->FinishImplTextureCreation (gl.Renderer, tex->ImplTexture);
}

void
glTexSubImage2D (GLenum target, GLint level, GLint xoffset, GLint yoffset,
                 GLsizei width, GLsizei height, GLenum format, GLenum type,
                 const GLvoid *pixels)
{
    if (target != GL_TEXTURE_2D)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    if (gl.Tex.BoundTexture == 0)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    PS2GL_Texture *tex = &gl.Tex.Textures[gl.Tex.BoundTexture];

    if (xoffset < 0 || yoffset < 0 || xoffset + width > tex->Width
        || yoffset + height > tex->Height)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    GLint components = PS2GL_FormatComponents (format);
    if (components == 0 || type != GL_UNSIGNED_BYTE)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    /** only the base level exists */
    if (level != 0 || !tex->ImplTexture || !pixels || width <= 0 || height <= 0)
        return;

    /** the RAM copy is updated and uploaded again on the next draw */
    u8 *mem = gl.Renderer->GetImplTextureMem (tex->ImplTexture);
    const GLubyte *src = pixels;

    for (GLsizei row = 0; row < height; row++)
    {
        u8 *dst = mem + ((size_t)(yoffset + row) * tex->Width + xoffset) * 4;
        PS2GL_ConvertPixels (dst, src, width, format);
        src += (size_t)width * components;
    }

    gl.Renderer->InvalidateImplTexture (gl.Renderer, tex->ImplTexture);
}

void
glTexParameteri (GLenum target, GLenum pname, GLint param)
{
    if (target != GL_TEXTURE_2D)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    if (gl.Tex.BoundTexture == 0)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    PS2GL_Texture *tex = &gl.Tex.Textures[gl.Tex.BoundTexture];
    switch (pname)
    {
    case GL_TEXTURE_MIN_FILTER:
        /** The GS filter is chosen by the magnification filter */
        tex->MinFilter = param;
        break;
    case GL_TEXTURE_MAG_FILTER:
        tex->MagFilter = param;
        /** may be called before glTexImage2D, the filter is applied when
         *  the texture is created */
        if (tex->ImplTexture)
            gl.Renderer->SetImplTextureFilter (tex->ImplTexture,
                                               PS2GL_GLFilterToFilter (param));
        break;
    case GL_TEXTURE_WRAP_S:
    case GL_TEXTURE_WRAP_T:
        /** TODO: map to the GS CLAMP register, REPEAT is always used */
        break;
    default:
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    };
}

void
glTexParameterf (GLenum target, GLenum pname, GLfloat param)
{
    glTexParameteri (target, pname, (GLint)param);
}

static size_t
PS2GL_PixelsSize (GLsizei width, GLsizei height, GLenum format, GLenum type)
{
    int components = PS2GL_FormatComponents (format);
    size_t typeSize = (type == GL_FLOAT) ? 4 : (type == GL_UNSIGNED_SHORT) ? 2 : 1;
    return (size_t)width * height * (components ? components : 4) * typeSize;
}

void
glGetTexImage (GLenum target, GLint level, GLenum format, GLenum type,
               GLvoid *pixels)
{
    if (target != GL_TEXTURE_2D || gl.Tex.BoundTexture == 0 || !pixels)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    /** TODO: download the texture from the GS VRAM.
     *  Until then the pixels are returned zeroed. */
    PS2GL_Texture *tex = &gl.Tex.Textures[gl.Tex.BoundTexture];
    (void)level;
    memset (pixels, 0, PS2GL_PixelsSize (tex->Width, tex->Height, format, type));
}

void
glReadPixels (GLint x, GLint y, GLsizei width, GLsizei height, GLenum format,
              GLenum type, GLvoid *pixels)
{
    if (width < 0 || height < 0 || !pixels)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    /** TODO: download the framebuffer from the GS VRAM.
     *  Until then the pixels are returned zeroed. */
    (void)x;
    (void)y;
    memset (pixels, 0, PS2GL_PixelsSize (width, height, format, type));
}
