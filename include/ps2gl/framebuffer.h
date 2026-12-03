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

#ifndef ps2gl_framebuffer_h
#define ps2gl_framebuffer_h

#include <GL/gl.h>

/**
 * Render to texture: the subset of GL_EXT_framebuffer_object needed to draw
 * into a texture (a color texture attachment + a depth renderbuffer).
 *
 * PS2 notes:
 *  - the color texture is RGBA32 and lives in VRAM reserved for it while it
 *    is attached, it is never evicted by the texture manager
 *  - every render target gets its own depth buffer, attaching a depth
 *    renderbuffer is optional
 *  - like OpenGL, the first row of the texture is the bottom of the image
 */

#ifndef GL_FRAMEBUFFER_EXT
#define GL_FRAMEBUFFER_EXT 0x8D40
#define GL_RENDERBUFFER_EXT 0x8D41
#define GL_COLOR_ATTACHMENT0_EXT 0x8CE0
#define GL_DEPTH_ATTACHMENT_EXT 0x8D00
#define GL_STENCIL_ATTACHMENT_EXT 0x8D20
#define GL_FRAMEBUFFER_COMPLETE_EXT 0x8CD5
#define GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT_EXT 0x8CD6
#define GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT_EXT 0x8CD7
#define GL_FRAMEBUFFER_UNSUPPORTED_EXT 0x8CDD
#define GL_FRAMEBUFFER_BINDING_EXT 0x8CA6
#define GL_INVALID_FRAMEBUFFER_OPERATION_EXT 0x0506
#define GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE_EXT 0x8CD0
#define GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME_EXT 0x8CD1
#endif

#ifndef GL_DEPTH_COMPONENT16
#define GL_DEPTH_COMPONENT16 0x81A5
#define GL_DEPTH_COMPONENT24 0x81A6
#define GL_DEPTH_COMPONENT32 0x81A7
#endif

#define PS2GL_FRAMEBUFFERS_MAX 32
#define PS2GL_RENDERBUFFERS_MAX 32

typedef struct ps2gl_framebuffer_t
{
    GLboolean Used;
    GLuint ColorTexture;      /** 0: no color attachment */
    GLuint DepthRenderbuffer; /** 0: no depth attachment */
} PS2GL_Framebuffer;

typedef struct ps2gl_renderbuffer_t
{
    GLboolean Used;
    GLenum Format;
    GLsizei Width, Height;
} PS2GL_Renderbuffer;

typedef struct ps2gl_framebuffer_context_t
{
    PS2GL_Framebuffer Framebuffers[PS2GL_FRAMEBUFFERS_MAX];
    PS2GL_Renderbuffer Renderbuffers[PS2GL_RENDERBUFFERS_MAX];
    GLuint BoundFramebuffer;
    GLuint BoundRenderbuffer;

    /** drawing into a texture: no Y flip (the first row of the texture is
     *  the bottom of the image) */
    GLboolean DrawingToTexture;
} PS2GL_FramebufferContext;

void glGenFramebuffersEXT (GLsizei n, GLuint *framebuffers);
void glDeleteFramebuffersEXT (GLsizei n, const GLuint *framebuffers);
void glBindFramebufferEXT (GLenum target, GLuint framebuffer);
GLboolean glIsFramebufferEXT (GLuint framebuffer);
GLenum glCheckFramebufferStatusEXT (GLenum target);
void glFramebufferTexture2DEXT (GLenum target, GLenum attachment,
                                GLenum textarget, GLuint texture,
                                GLint level);

void glGenRenderbuffersEXT (GLsizei n, GLuint *renderbuffers);
void glDeleteRenderbuffersEXT (GLsizei n, const GLuint *renderbuffers);
void glBindRenderbufferEXT (GLenum target, GLuint renderbuffer);
void glRenderbufferStorageEXT (GLenum target, GLenum internalformat,
                               GLsizei width, GLsizei height);
void glFramebufferRenderbufferEXT (GLenum target, GLenum attachment,
                                   GLenum renderbuffertarget,
                                   GLuint renderbuffer);
/** OBJECT_TYPE (GL_TEXTURE, GL_RENDERBUFFER_EXT or GL_NONE) and OBJECT_NAME
 *  of the color and depth attachments */
void glGetFramebufferAttachmentParameterivEXT (GLenum target,
                                               GLenum attachment,
                                               GLenum pname, GLint *params);

/** Internal: a texture is being deleted or re-specified */
void PS2GL_FramebufferTextureChanged (GLuint texture, GLboolean deleted);

#endif
