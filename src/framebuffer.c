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

#include "ps2gl/framebuffer.h"

#include <GL/gl.h>

#include "ps2gl/context.h"
#include "ps2gl/render.h"
#include "ps2gl/texture.h"

/** Render target texture of a framebuffer, NULL when it is incomplete */
static PS2GL_ImplTexture *
PS2GL_FramebufferTarget (const PS2GL_Framebuffer *fb)
{
    if (fb->ColorTexture == 0 || fb->ColorTexture >= PS2GL_TEXTURES_MAX)
        return NULL;

    PS2GL_Texture *tex = &gl.Tex.Textures[fb->ColorTexture];
    return tex->IsRenderTarget ? tex->ImplTexture : NULL;
}

/** Points the renderer to the bound framebuffer (or the screen) */
static void
PS2GL_ApplyFramebuffer (void)
{
    PS2GL_ImplTexture *target = NULL;

    if (gl.Fb.BoundFramebuffer)
        target = PS2GL_FramebufferTarget (
            &gl.Fb.Framebuffers[gl.Fb.BoundFramebuffer]);

    if (gl.Renderer->SetRenderTarget)
        gl.Renderer->SetRenderTarget (gl.Renderer, target);

    gl.Fb.DrawingToTexture = target != NULL;

    /** the window mapping and the scissor depend on the target */
    gl.Draw.StateSerial++;
}

static GLboolean
PS2GL_IsFramebufferTarget (GLenum target)
{
    if (target == GL_FRAMEBUFFER_EXT)
        return GL_TRUE;
    gl.CurrentError = GL_INVALID_ENUM;
    return GL_FALSE;
}

void
glGenFramebuffersEXT (GLsizei n, GLuint *framebuffers)
{
    PS2GL_FLUSH_QUADS ();
    if (n < 0)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    GLuint id = 1;
    for (GLsizei i = 0; i < n; i++)
    {
        while (id < PS2GL_FRAMEBUFFERS_MAX && gl.Fb.Framebuffers[id].Used)
            id++;

        if (id >= PS2GL_FRAMEBUFFERS_MAX)
        {
            framebuffers[i] = 0;
            gl.CurrentError = GL_OUT_OF_MEMORY;
            continue;
        }

        gl.Fb.Framebuffers[id] = (PS2GL_Framebuffer){ .Used = GL_TRUE };
        framebuffers[i] = id;
    }
}

void
glDeleteFramebuffersEXT (GLsizei n, const GLuint *framebuffers)
{
    PS2GL_FLUSH_QUADS ();
    for (GLsizei i = 0; i < n; i++)
    {
        GLuint id = framebuffers[i];
        if (id == 0 || id >= PS2GL_FRAMEBUFFERS_MAX)
            continue;

        gl.Fb.Framebuffers[id] = (PS2GL_Framebuffer){ 0 };

        if (gl.Fb.BoundFramebuffer == id)
        {
            gl.Fb.BoundFramebuffer = 0;
            PS2GL_ApplyFramebuffer ();
        }
    }
}

void
glBindFramebufferEXT (GLenum target, GLuint framebuffer)
{
    PS2GL_FLUSH_QUADS ();
    if (!PS2GL_IsFramebufferTarget (target))
        return;

    if (framebuffer >= PS2GL_FRAMEBUFFERS_MAX)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    /** like OpenGL, binding an unused name creates it */
    if (framebuffer)
        gl.Fb.Framebuffers[framebuffer].Used = GL_TRUE;

    gl.Fb.BoundFramebuffer = framebuffer;
    PS2GL_ApplyFramebuffer ();
}

GLboolean
glIsFramebufferEXT (GLuint framebuffer)
{
    PS2GL_FLUSH_QUADS ();
    return framebuffer && framebuffer < PS2GL_FRAMEBUFFERS_MAX
           && gl.Fb.Framebuffers[framebuffer].Used;
}

GLenum
glCheckFramebufferStatusEXT (GLenum target)
{
    PS2GL_FLUSH_QUADS ();
    if (!PS2GL_IsFramebufferTarget (target))
        return 0;

    if (gl.Fb.BoundFramebuffer == 0)
        return GL_FRAMEBUFFER_COMPLETE_EXT;

    const PS2GL_Framebuffer *fb = &gl.Fb.Framebuffers[gl.Fb.BoundFramebuffer];

    if (fb->ColorTexture == 0)
        return GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT_EXT;
    if (!gl.Renderer->SetRenderTarget)
        return GL_FRAMEBUFFER_UNSUPPORTED_EXT;
    if (!PS2GL_FramebufferTarget (fb))
        return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT_EXT;

    return GL_FRAMEBUFFER_COMPLETE_EXT;
}

void
glFramebufferTexture2DEXT (GLenum target, GLenum attachment, GLenum textarget,
                           GLuint texture, GLint level)
{
    PS2GL_FLUSH_QUADS ();
    if (!PS2GL_IsFramebufferTarget (target))
        return;

    if (gl.Fb.BoundFramebuffer == 0)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    if (texture && (textarget != GL_TEXTURE_2D || level != 0))
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    if (texture >= PS2GL_TEXTURES_MAX)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    /** every render target already has a depth buffer */
    if (attachment == GL_DEPTH_ATTACHMENT_EXT
        || attachment == GL_STENCIL_ATTACHMENT_EXT)
        return;

    if (attachment != GL_COLOR_ATTACHMENT0_EXT)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    if (texture && !PS2GL_MakeTextureRenderTarget (texture))
    {
        /** no texture image or no VRAM left */
        gl.CurrentError = GL_OUT_OF_MEMORY;
        texture = 0;
    }

    gl.Fb.Framebuffers[gl.Fb.BoundFramebuffer].ColorTexture = texture;
    PS2GL_ApplyFramebuffer ();
}

void
PS2GL_FramebufferTextureChanged (GLuint texture, GLboolean deleted)
{
    GLboolean bound = GL_FALSE;

    for (GLuint id = 1; id < PS2GL_FRAMEBUFFERS_MAX; id++)
    {
        PS2GL_Framebuffer *fb = &gl.Fb.Framebuffers[id];
        if (!fb->Used || fb->ColorTexture != texture)
            continue;
        if (deleted)
            fb->ColorTexture = 0;
        if (id == gl.Fb.BoundFramebuffer)
            bound = GL_TRUE;
    }

    if (bound)
        PS2GL_ApplyFramebuffer ();
}

void
glGenRenderbuffersEXT (GLsizei n, GLuint *renderbuffers)
{
    PS2GL_FLUSH_QUADS ();
    if (n < 0)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    GLuint id = 1;
    for (GLsizei i = 0; i < n; i++)
    {
        while (id < PS2GL_RENDERBUFFERS_MAX && gl.Fb.Renderbuffers[id].Used)
            id++;

        if (id >= PS2GL_RENDERBUFFERS_MAX)
        {
            renderbuffers[i] = 0;
            gl.CurrentError = GL_OUT_OF_MEMORY;
            continue;
        }

        gl.Fb.Renderbuffers[id] = (PS2GL_Renderbuffer){ .Used = GL_TRUE };
        renderbuffers[i] = id;
    }
}

void
glDeleteRenderbuffersEXT (GLsizei n, const GLuint *renderbuffers)
{
    PS2GL_FLUSH_QUADS ();
    for (GLsizei i = 0; i < n; i++)
    {
        GLuint id = renderbuffers[i];
        if (id == 0 || id >= PS2GL_RENDERBUFFERS_MAX)
            continue;

        gl.Fb.Renderbuffers[id] = (PS2GL_Renderbuffer){ 0 };
        if (gl.Fb.BoundRenderbuffer == id)
            gl.Fb.BoundRenderbuffer = 0;

        for (GLuint f = 1; f < PS2GL_FRAMEBUFFERS_MAX; f++)
            if (gl.Fb.Framebuffers[f].DepthRenderbuffer == id)
                gl.Fb.Framebuffers[f].DepthRenderbuffer = 0;
    }
}

void
glBindRenderbufferEXT (GLenum target, GLuint renderbuffer)
{
    PS2GL_FLUSH_QUADS ();
    if (target != GL_RENDERBUFFER_EXT)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    if (renderbuffer >= PS2GL_RENDERBUFFERS_MAX)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    if (renderbuffer)
        gl.Fb.Renderbuffers[renderbuffer].Used = GL_TRUE;
    gl.Fb.BoundRenderbuffer = renderbuffer;
}

void
glRenderbufferStorageEXT (GLenum target, GLenum internalformat, GLsizei width,
                          GLsizei height)
{
    PS2GL_FLUSH_QUADS ();
    if (target != GL_RENDERBUFFER_EXT)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    if (gl.Fb.BoundRenderbuffer == 0)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    if (width <= 0 || height <= 0 || width > 1024 || height > 1024)
    {
        gl.CurrentError = GL_INVALID_VALUE;
        return;
    }

    /** the storage is the depth buffer of the render target, see
     *  framebuffer.h */
    PS2GL_Renderbuffer *rb = &gl.Fb.Renderbuffers[gl.Fb.BoundRenderbuffer];
    rb->Format = internalformat;
    rb->Width = width;
    rb->Height = height;
}

void
glFramebufferRenderbufferEXT (GLenum target, GLenum attachment,
                              GLenum renderbuffertarget, GLuint renderbuffer)
{
    PS2GL_FLUSH_QUADS ();
    if (!PS2GL_IsFramebufferTarget (target))
        return;

    if (gl.Fb.BoundFramebuffer == 0)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    if ((renderbuffer && renderbuffertarget != GL_RENDERBUFFER_EXT)
        || renderbuffer >= PS2GL_RENDERBUFFERS_MAX)
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    if (attachment == GL_DEPTH_ATTACHMENT_EXT
        || attachment == GL_STENCIL_ATTACHMENT_EXT)
        gl.Fb.Framebuffers[gl.Fb.BoundFramebuffer].DepthRenderbuffer
            = renderbuffer;
    else
        gl.CurrentError = GL_INVALID_ENUM;
}

void
glGetFramebufferAttachmentParameterivEXT (GLenum target, GLenum attachment,
                                          GLenum pname, GLint *params)
{
    PS2GL_FLUSH_QUADS ();
    if (!PS2GL_IsFramebufferTarget (target))
        return;

    if (gl.Fb.BoundFramebuffer == 0 || !params)
    {
        gl.CurrentError = GL_INVALID_OPERATION;
        return;
    }

    const PS2GL_Framebuffer *fb = &gl.Fb.Framebuffers[gl.Fb.BoundFramebuffer];
    GLenum type;
    GLuint name;

    if (attachment == GL_COLOR_ATTACHMENT0_EXT)
    {
        name = fb->ColorTexture;
        type = name ? GL_TEXTURE : GL_NONE;
    }
    else if (attachment == GL_DEPTH_ATTACHMENT_EXT)
    {
        name = fb->DepthRenderbuffer;
        type = name ? GL_RENDERBUFFER_EXT : GL_NONE;
    }
    else if (attachment == GL_STENCIL_ATTACHMENT_EXT)
    {
        name = 0;
        type = GL_NONE;
    }
    else
    {
        gl.CurrentError = GL_INVALID_ENUM;
        return;
    }

    if (pname == GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE_EXT)
        *params = (GLint)type;
    else if (pname == GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME_EXT && type)
        *params = (GLint)name;
    else
        gl.CurrentError = GL_INVALID_ENUM;
}
