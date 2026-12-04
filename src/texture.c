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
    PS2GL_FLUSH_QUADS ();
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
                gl.Tex.Textures[id].WrapS = GL_REPEAT;
                gl.Tex.Textures[id].WrapT = GL_REPEAT;
                textures[i] = id;
                break;
            }
        }

        if (textures[i] == 0)
            gl.CurrentError = GL_OUT_OF_MEMORY;
    }
}

PS2GL_HOT void
glTexCoord2f (GLfloat u, GLfloat v)
{
    gl.Draw.Current.TexCoords[0] = u;
    gl.Draw.Current.TexCoords[1] = v;
}

void
glTexCoordPointer (GLint size, GLenum type, GLsizei stride,
                   const GLvoid *pointer)
{
    PS2GL_FLUSH_QUADS ();
    gl.Tex.CurrentTexCoordsArray.Size = size;
    gl.Tex.CurrentTexCoordsArray.Type = type;
    gl.Tex.CurrentTexCoordsArray.Stride = stride;
    gl.Tex.CurrentTexCoordsArray.Pointer = pointer;
}

void
glDeleteTextures (GLsizei n, const GLuint *textures)
{
    PS2GL_FLUSH_QUADS ();
    for (GLsizei i = 0; i < n; i++)
    {
        GLuint id = textures[i];
        if (id == 0 || id >= PS2GL_TEXTURES_MAX)
            continue;

        PS2GL_Texture *tex = &gl.Tex.Textures[id];
        /** detached from the framebuffers first: the renderer stops drawing
         *  into it */
        if (tex->IsRenderTarget)
            PS2GL_FramebufferTextureChanged (id, GL_TRUE);
        if (tex->ImplTexture)
            gl.Renderer->DestroyImplTexture (gl.Renderer, tex->ImplTexture);
        free (tex->Palette);
        memset (tex, 0, sizeof *tex);

        if (gl.Tex.BoundTexture == id)
            gl.Tex.BoundTexture = 0;
    }
}

PS2GL_HOT void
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
/** GL_CLAMP and GL_CLAMP_TO_EDGE both clamp to the image: the GS has
 *  no border color */
static void
PS2GL_ApplyTextureWrap (PS2GL_Texture *tex)
{
    if (tex->ImplTexture && gl.Renderer->SetImplTextureWrap)
        gl.Renderer->SetImplTextureWrap (tex->ImplTexture,
                                         tex->WrapS == GL_CLAMP
                                             || tex->WrapS == GL_CLAMP_TO_EDGE,
                                         tex->WrapT == GL_CLAMP
                                             || tex->WrapT == GL_CLAMP_TO_EDGE);
}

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

/**
 * Lists the different texels of an image into palette (at most 256) and
 * writes the index of every texel. Returns the number of colors, or -1
 * when there are more than 256.
 */
static int
PS2GL_BuildPalette (const u32 *texels, size_t count, u32 *palette,
                    u8 *indices)
{
    /** open addressing hash table: color => index + 1 (0 = empty) */
    enum { SLOTS = 1024 };
    u32 keys[SLOTS];
    u16 values[SLOTS];
    memset (values, 0, sizeof values);

    int colors = 0;
    u32 last = 0;
    int last_index = -1;

    for (size_t i = 0; i < count; i++)
    {
        u32 c = texels[i];

        /** runs of the same color are common */
        if (c == last && last_index >= 0)
        {
            indices[i] = (u8)last_index;
            continue;
        }

        u32 h = (c * 2654435761u) >> 22; /** 10 bits */
        while (values[h] && keys[h] != c)
            h = (h + 1) & (SLOTS - 1);

        if (!values[h])
        {
            if (colors == 256)
                return -1;
            keys[h] = c;
            values[h] = (u16)(colors + 1);
            palette[colors++] = c;
        }

        last = c;
        last_index = values[h] - 1;
        indices[i] = (u8)last_index;
    }

    return colors;
}

void
PS2GL_SetAutoPalette (GLboolean enabled)
{
    gl.Tex.NoAutoPalette = !enabled;
}

static GLboolean PS2GL_DepaletteTexture (PS2GL_Texture *tex);

void
glTexImage2D (GLenum target, GLint level, GLint internal_format, GLsizei width,
              GLsizei height, GLint border, GLenum format, GLenum type,
              const GLvoid *pixels)
{
    PS2GL_FLUSH_QUADS ();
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

    /** a render target gets a new image: the renderer stops drawing into the
     *  old one, the framebuffers are pointed to the new one at the end */
    GLboolean renderTarget = tex->IsRenderTarget;
    tex->IsRenderTarget = GL_FALSE;
    tex->IsScreenTexture = GL_FALSE;
    tex->IsWhite = GL_FALSE;
    if (renderTarget && gl.Fb.DrawingToTexture && gl.Renderer->SetRenderTarget)
        gl.Renderer->SetRenderTarget (gl.Renderer, NULL);

    if (tex->ImplTexture)
    {
        gl.Renderer->DestroyImplTexture (gl.Renderer, tex->ImplTexture);
        tex->ImplTexture = NULL;
    }
    free (tex->Palette);
    tex->Palette = NULL;
    tex->PaletteBits = 0;

    tex->Width = width;
    tex->Height = height;

    size_t count = (size_t)width * height;
    u32 *rgba = malloc (count * 4);
    if (!rgba)
    {
        gl.CurrentError = GL_OUT_OF_MEMORY;
        return;
    }

    /** Every format is converted to RGBA32 first, it keeps the conversion
     *  simple and allows alpha on every format */
    if (pixels)
        PS2GL_ConvertPixels ((u8 *)rgba, pixels, count, format);
    else
        memset (rgba, 0, count * 4);

    if (pixels && !renderTarget)
    {
        size_t i = 0;
        while (i < count && rgba[i] == 0x80FFFFFFu) /** alpha 0x80 = 1.0 */
            i++;
        tex->IsWhite = i == count;
    }

    /** few colors: indices + palette */
    u8 *indices = NULL;
    u32 palette[256];
    int colors = -1;

    if (!gl.Tex.NoAutoPalette && !renderTarget
        && gl.Renderer->SetImplTexturePalette)
    {
        indices = malloc (count);
        if (indices)
            colors = PS2GL_BuildPalette (rgba, count, palette, indices);
    }

    if (colors > 0)
    {
        /** T4 packs 2 texels per byte along the rows */
        tex->PaletteBits = (colors <= 16 && !(width & 1)) ? 4 : 8;
        tex->Palette = malloc (colors * sizeof (u32));
        if (!tex->Palette)
            colors = -1;
        else
            memcpy (tex->Palette, palette, colors * sizeof (u32));
    }
    if (colors <= 0)
        tex->PaletteBits = 0;

    PS2GL_TexturePSM psm = tex->PaletteBits == 4   ? PS2GL_PSM_T4
                           : tex->PaletteBits == 8 ? PS2GL_PSM_T8
                                                   : PS2GL_PSM_32;

    tex->ImplTexture = gl.Renderer->CreateImplTexture (
        width, height, psm, PS2GL_GLFilterToFilter (tex->MagFilter));
    PS2GL_ApplyTextureWrap (tex);

    u8 *mem = gl.Renderer->AllocateImplTextureMem (tex->ImplTexture);
    if (!mem)
    {
        gl.Renderer->DestroyImplTexture (gl.Renderer, tex->ImplTexture);
        tex->ImplTexture = NULL;
        free (tex->Palette);
        tex->Palette = NULL;
        tex->PaletteBits = 0;
        free (indices);
        free (rgba);
        gl.CurrentError = GL_OUT_OF_MEMORY;
        return;
    }

    if (tex->PaletteBits == 4)
    {
        for (size_t i = 0; i < count; i += 2)
            mem[i / 2] = indices[i] | (indices[i + 1] << 4);
    }
    else if (tex->PaletteBits == 8)
        memcpy (mem, indices, count);
    else
        memcpy (mem, rgba, count * 4);

    if (tex->PaletteBits)
        gl.Renderer->SetImplTexturePalette (tex->ImplTexture, tex->Palette,
                                            colors);

    free (indices);
    free (rgba);

    gl.Renderer->FinishImplTextureCreation (gl.Renderer, tex->ImplTexture);

    if (renderTarget)
    {
        if (!PS2GL_MakeTextureRenderTarget (gl.Tex.BoundTexture))
            gl.CurrentError = GL_OUT_OF_MEMORY;
        PS2GL_FramebufferTextureChanged (gl.Tex.BoundTexture, GL_FALSE);
    }
}

GLboolean
PS2GL_MakeTextureRenderTarget (GLuint texture)
{
    if (texture == 0 || texture >= PS2GL_TEXTURES_MAX)
        return GL_FALSE;

    PS2GL_Texture *tex = &gl.Tex.Textures[texture];
    if (tex->IsRenderTarget)
        return GL_TRUE;
    if (!tex->ImplTexture || !gl.Renderer->MakeRenderTarget)
        return GL_FALSE;

    /** the GS draws RGBA32 */
    if (tex->PaletteBits && !PS2GL_DepaletteTexture (tex))
        return GL_FALSE;

    if (!gl.Renderer->MakeRenderTarget (gl.Renderer, tex->ImplTexture))
        return GL_FALSE;

    tex->IsRenderTarget = GL_TRUE;
    tex->IsWhite = GL_FALSE;
    return GL_TRUE;
}

void
glTexImageScreenPS2 (GLenum target)
{
    PS2GL_FLUSH_QUADS ();
    if (target != GL_TEXTURE_2D)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }
    if (gl.Tex.BoundTexture == 0 || !gl.Renderer->MakeScreenTexture)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    /** a 1x1 RGBA32 image, replaced by the screen */
    static const GLubyte texel[4] = { 0, 0, 0, 0xFF };
    GLboolean noAutoPalette = gl.Tex.NoAutoPalette;
    gl.Tex.NoAutoPalette = GL_TRUE;
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, texel);
    gl.Tex.NoAutoPalette = noAutoPalette;

    PS2GL_Texture *tex = &gl.Tex.Textures[gl.Tex.BoundTexture];
    int width, height;
    if (!tex->ImplTexture
        || !gl.Renderer->MakeScreenTexture (gl.Renderer, tex->ImplTexture,
                                            &width, &height))
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }
    tex->Width = width;
    tex->Height = height;
    tex->IsScreenTexture = GL_TRUE;
}

/** Turns a paletted texture back into RGBA32 (before its texels are
 *  changed with colors that may not be in the palette) */
static GLboolean
PS2GL_DepaletteTexture (PS2GL_Texture *tex)
{
    size_t count = (size_t)tex->Width * tex->Height;
    PS2GL_ImplTexture *impl = gl.Renderer->CreateImplTexture (
        tex->Width, tex->Height, PS2GL_PSM_32,
        PS2GL_GLFilterToFilter (tex->MagFilter));
    u32 *dst = gl.Renderer->AllocateImplTextureMem (impl);
    if (!dst)
    {
        gl.Renderer->DestroyImplTexture (gl.Renderer, impl);
        return GL_FALSE;
    }

    const u8 *src = gl.Renderer->GetImplTextureMem (tex->ImplTexture);
    for (size_t i = 0; i < count; i++)
    {
        int index = tex->PaletteBits == 4 ? (src[i / 2] >> ((i & 1) * 4)) & 0xF
                                          : src[i];
        dst[i] = tex->Palette[index];
    }

    gl.Renderer->DestroyImplTexture (gl.Renderer, tex->ImplTexture);
    tex->ImplTexture = impl;
    PS2GL_ApplyTextureWrap (tex);
    free (tex->Palette);
    tex->Palette = NULL;
    tex->PaletteBits = 0;

    gl.Renderer->FinishImplTextureCreation (gl.Renderer, impl);
    return GL_TRUE;
}

void
glTexSubImage2D (GLenum target, GLint level, GLint xoffset, GLint yoffset,
                 GLsizei width, GLsizei height, GLenum format, GLenum type,
                 const GLvoid *pixels)
{
    PS2GL_FLUSH_QUADS ();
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

    /** the image of a render target (or the screen) only exists in VRAM */
    if (tex->IsRenderTarget || tex->IsScreenTexture)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }
    tex->IsWhite = GL_FALSE;

    if (tex->PaletteBits && !PS2GL_DepaletteTexture (tex))
    {
        gl.CurrentError = GL_OUT_OF_MEMORY;
        return;
    }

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
    PS2GL_FLUSH_QUADS ();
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
        if (param != GL_REPEAT && param != GL_CLAMP
            && param != GL_CLAMP_TO_EDGE)
        {
            gl.CurrentError = GL_INVALID_ENUM;
            return;
        }
        if (pname == GL_TEXTURE_WRAP_S)
            tex->WrapS = param;
        else
            tex->WrapT = param;
        PS2GL_ApplyTextureWrap (tex);
        break;
    default:
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    };
}

void
glTexParameterf (GLenum target, GLenum pname, GLfloat param)
{
    PS2GL_FLUSH_QUADS ();
    glTexParameteri (target, pname, (GLint)param);
}

static size_t
PS2GL_PixelsSize (GLsizei width, GLsizei height, GLenum format, GLenum type)
{
    int components = PS2GL_FormatComponents (format);
    size_t typeSize = (type == GL_FLOAT) ? 4 : (type == GL_UNSIGNED_SHORT) ? 2 : 1;
    return (size_t)width * height * (components ? components : 4) * typeSize;
}

/** GS alpha (0x80 = 1.0) to OpenGL alpha */
static inline GLubyte
PS2GL_GLAlpha (u32 alpha)
{
    return alpha >= 0x80 ? 255 : (GLubyte)(alpha * 2);
}

/** RGBA8 to the client format (GL_RGBA: nothing to do) */
static void
PS2GL_PackPixels (GLvoid *pixels, const GLubyte *rgba, size_t count,
                  GLenum format)
{
    GLubyte *out = pixels;
    if (format == GL_RGB)
        for (size_t i = 0; i < count; i++)
        {
            out[i * 3] = rgba[i * 4];
            out[i * 3 + 1] = rgba[i * 4 + 1];
            out[i * 3 + 2] = rgba[i * 4 + 2];
        }
}

void
glGetTexImage (GLenum target, GLint level, GLenum format, GLenum type,
               GLvoid *pixels)
{
    PS2GL_FLUSH_QUADS ();
    if (target != GL_TEXTURE_2D || level < 0)
    {
        gl.CurrentError = level < 0 ? GL_INVALID_VALUE : GL_INVALID_ENUM;
        return;
    }
    if ((format != GL_RGBA && format != GL_RGB) || type != GL_UNSIGNED_BYTE)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }
    if (gl.Tex.BoundTexture == 0 || !pixels)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    PS2GL_Texture *tex = &gl.Tex.Textures[gl.Tex.BoundTexture];
    size_t count = (size_t)tex->Width * tex->Height;
    /** only the base level exists */
    if (level != 0 || !tex->ImplTexture || count == 0)
        return;

    GLubyte *rgba = format == GL_RGBA ? pixels : malloc (count * 4);
    if (!rgba)
    {
        gl.CurrentError = GL_OUT_OF_MEMORY;
        return;
    }

    GLboolean ok = GL_TRUE;
    if (tex->IsRenderTarget || tex->IsScreenTexture)
    {
        /** the image only exists in VRAM */
        PS2GL_Renderer *r = gl.Renderer;
        ok = r->ReadTexturePixels
             && r->ReadTexturePixels (r, tex->ImplTexture, rgba);
    }
    else
    {
        const u8 *mem = gl.Renderer->GetImplTextureMem
                            ? gl.Renderer->GetImplTextureMem (tex->ImplTexture)
                            : NULL;
        ok = mem != NULL;
        for (size_t i = 0; ok && i < count; i++)
        {
            u32 c;
            if (tex->PaletteBits == 4)
                c = tex->Palette[(mem[i / 2] >> ((i & 1) * 4)) & 0xF];
            else if (tex->PaletteBits == 8)
                c = tex->Palette[mem[i]];
            else
                c = mem[i * 4] | mem[i * 4 + 1] << 8 | mem[i * 4 + 2] << 16
                    | (u32)mem[i * 4 + 3] << 24;
            rgba[i * 4] = c & 0xFF;
            rgba[i * 4 + 1] = c >> 8 & 0xFF;
            rgba[i * 4 + 2] = c >> 16 & 0xFF;
            rgba[i * 4 + 3] = PS2GL_GLAlpha (c >> 24);
        }
    }

    if (!ok)
    {
        memset (pixels, 0, PS2GL_PixelsSize (tex->Width, tex->Height, format, type));
        gl.CurrentError = GL_INVALID_OPERATION;
    }
    else
        PS2GL_PackPixels (pixels, rgba, count, format);
    if (rgba != pixels)
        free (rgba);
}

void
glReadPixels (GLint x, GLint y, GLsizei width, GLsizei height, GLenum format,
              GLenum type, GLvoid *pixels)
{
    PS2GL_FLUSH_QUADS ();
    if (width < 0 || height < 0 || !pixels)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }
    if ((format != GL_RGBA && format != GL_RGB) || type != GL_UNSIGNED_BYTE)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }
    if (width == 0 || height == 0)
        return;

    PS2GL_Renderer *r = gl.Renderer;
    GLubyte *rgba = NULL;
    /** the screen is drawn with Y flipped: OpenGL row y is GS row h - 1 - y */
    GLboolean flip = !gl.Fb.DrawingToTexture;
    int gsY = flip ? r->GetHeight (r) - y - height : y;
    if (r->ReadPixels && x >= 0 && gsY >= 0)
        rgba = format == GL_RGBA ? (GLubyte *)pixels
                                 : malloc ((size_t)width * height * 4);
    if (!rgba || !r->ReadPixels (r, x, gsY, width, height, rgba))
    {
        /** outside of the buffer or no renderer support */
        if (rgba && rgba != pixels)
            free (rgba);
        memset (pixels, 0, PS2GL_PixelsSize (width, height, format, type));
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    /** OpenGL rows go up, the GS rows go down */
    size_t rowSize = (size_t)width * 4;
    if (flip)
    {
        GLubyte *top = rgba, *bottom = rgba + (height - 1) * rowSize;
        for (; top < bottom; top += rowSize, bottom -= rowSize)
            for (size_t i = 0; i < rowSize; i++)
            {
                GLubyte c = top[i];
                top[i] = bottom[i];
                bottom[i] = c;
            }
    }
    if (format == GL_RGB)
    {
        PS2GL_PackPixels (pixels, rgba, (size_t)width * height, format);
        free (rgba);
    }
}
