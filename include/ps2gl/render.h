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

/** PS2GL Renderer Interface */

#ifndef ps2gl_render_h
#define ps2gl_render_h

#include <GL/gl.h>
#include <tamtypes.h>

#include "ps2gl/types.h"

/** Renderer, Implementation specific */
typedef struct ps2gl_renderer_t PS2GL_Renderer;

/** Renderer platform, Implementation specific */
typedef struct ps2gl_renderer_platform_t PS2GL_RendererPlatform;

/** Texture, Implementation-specific */
/** ex: in gsKit it may be GSTEXTURE */
typedef struct ps2gl_impl_texture_t PS2GL_ImplTexture;

/** Most vertices passed to DrawTransformed at once */
#define PS2GL_TRANSFORMED_MAX_VERTICES 64

/** How DrawTransformed maps the vertices (same as the EE path) */
typedef struct ps2gl_transform_params_t
{
    /** Projection * ModelView, column major */
    const float *MVP;
    /** window = Offset + Scale * clip / w (pixels), depth = 0.5 + 0.5 * z / w */
    float ScaleX, ScaleY, OffsetX, OffsetY;
    /** a triangle is culled when its window space signed area (see
     *  PS2GL_SignedArea) times Cull is negative: +1, -1 or 0 (no culling) */
    float Cull;
    GLenum ShadeModel;
    /** NULL: untextured */
    PS2GL_ImplTexture *Texture;
} PS2GL_TransformParams;

/** Most vertices of a PS2GL_CompactVertices batch (a multiple of 3) */
#define PS2GL_COMPACT_MAX_VERTICES 96

/**
 * GL_TRIANGLES of a display list (glNewList) whose vertices all share the
 * normal and the texture coordinates: only the positions and the colors.
 * The arrays are read by the renderer while it draws (DMA): they must stay
 * as they are until the end of the frame (the next SwapBuffers).
 */
typedef struct ps2gl_compact_vertices_t
{
    /** x, y, z of every vertex, 16 byte aligned, zeros after the last one
     *  up to a multiple of 16 bytes */
    const float *Positions;
    /** RGBA8 of every vertex, 16 byte aligned, zeros up to a multiple of
     *  16 bytes */
    const unsigned char *Colors;
    /** a multiple of 3, at most PS2GL_COMPACT_MAX_VERTICES */
    int Count;
    /** the texture coordinates of every vertex */
    float S, T;
} PS2GL_CompactVertices;

typedef enum ps2gl_texture_psm_t
{
    PS2GL_PSM_24,
    PS2GL_PSM_32,
    PS2GL_PSM_T8, /** 8 bit indices into a 256 color palette */
    PS2GL_PSM_T4  /** 4 bit indices into a 16 color palette, the first
                      texel of a byte in the low nibble */
} PS2GL_TexturePSM;

typedef enum ps2gl_texture_filter_t
{
    PS2GL_FILTER_NEAREST,
    PS2GL_FILTER_LINEAR
} PS2GL_TextureFilter;

struct ps2gl_renderer_t
{
    PS2GL_RendererPlatform *Platform;

    GLsizei (*GetWidth) (PS2GL_Renderer *);
    GLsizei (*GetHeight) (PS2GL_Renderer *);
    void (*ClearColor) (PS2GL_Renderer *, PS2GL_Color);
    void (*SwapBuffers) (PS2GL_Renderer *);
    void (*SetScissor) (PS2GL_Renderer *, GLint x, GLint y, GLsizei width,
                        GLsizei height);
    void (*ResetScissor) (PS2GL_Renderer *);
    void (*SetDepthMask) (PS2GL_Renderer *, GLboolean flag);
    void (*SetDepthFunc) (PS2GL_Renderer *, GLenum func);
    void (*EnableDepthTest) (PS2GL_Renderer *, GLboolean enabled);

    /** Enables/disables blending with an OpenGL blend function pair and
     *  equation (GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT) */
    void (*SetBlend) (PS2GL_Renderer *, GLboolean enabled, GLenum src,
                      GLenum dst, GLenum equation);

    /** Enables/disables the alpha test, ref is in [0, 1] */
    void (*SetAlphaTest) (PS2GL_Renderer *, GLboolean enabled, GLenum func,
                          GLclampf ref);
    void (*DeInit) (PS2GL_Renderer *);

    /** Allocates the ImplTexture and fills Implementation-Specic data */
    /** NOTE: this don't fills the image data (pixels) */
    PS2GL_ImplTexture *(*CreateImplTexture) (int width, int height,
                                             PS2GL_TexturePSM psm,
                                             PS2GL_TextureFilter filter);

    /** Returns a pointer of allocate memory of Texture image
     * Should be filled by user
     * if PSM is 32, width is 200 and Heighr is 300
     * the allocated size is (200 * height * 4) => 240000 (bytes)
     */
    void *(*AllocateImplTextureMem) (PS2GL_ImplTexture *);

    u32 (*GetImplTextureSize) (PS2GL_ImplTexture *);

    /** Called once the image data has been written, the texture becomes
     *  usable for drawing. The image stays in RAM (the renderer may upload
     *  it to VRAM on demand) until DestroyImplTexture */
    void (*FinishImplTextureCreation) (PS2GL_Renderer *, PS2GL_ImplTexture *);

    /** Image data (in RAM) of a finished texture, see AllocateImplTextureMem */
    void *(*GetImplTextureMem) (PS2GL_ImplTexture *);

    /** The image data changed, the renderer must use the new data */
    void (*InvalidateImplTexture) (PS2GL_Renderer *, PS2GL_ImplTexture *);

    /** Releases the texture: VRAM, image data and the ImplTexture itself */
    void (*DestroyImplTexture) (PS2GL_Renderer *, PS2GL_ImplTexture *);

    void (*SetImplTextureFilter) (PS2GL_ImplTexture *, PS2GL_TextureFilter);

    /** GL_TEXTURE_WRAP_S/T: TRUE clamps to the image edge, FALSE repeats.
     *  May be NULL: textures always repeat */
    void (*SetImplTextureWrap) (PS2GL_ImplTexture *, GLboolean clampS,
                                GLboolean clampT);

    /** Palette of a PS2GL_PSM_T8/T4 texture: count colors in the RGBA32
     *  texel format (alpha 0x80 = 1.0), set before
     *  FinishImplTextureCreation. NULL when paletted textures are not
     *  supported */
    void (*SetImplTexturePalette) (PS2GL_ImplTexture *, const u32 *colors,
                                   int count);

    /**
     * Vertices passed to the Draw* callbacks are already in window space:
     * Coords[0..1] in pixels and Coords[2] is the depth in [0, 1]
     * (0 = near, 1 = far), Color channels are in [0, 1].
     */
    void (*DrawLine) (PS2GL_Renderer *, GLenum shadeModel, PS2GL_Vertex *a,
                      PS2GL_Vertex *b);

    void (*DrawFilledTriangle) (PS2GL_Renderer *, GLenum shadeModel,
                                PS2GL_Vertex *a, PS2GL_Vertex *b,
                                PS2GL_Vertex *c);

    void (*DrawFilledTexturedTriangle) (PS2GL_Renderer *, GLenum shadeModel,
                                        PS2GL_Vertex *a, PS2GL_Vertex *b,
                                        PS2GL_Vertex *c,
                                        PS2GL_ImplTexture *texture);

    /** Optional: axis aligned rectangle from the top-left vertex a to the
     *  bottom-right vertex b (exclusive), with the depth and color of b.
     *  The texture coordinates of a/b are mapped to the corners, texture
     *  is NULL for an untextured rectangle. When NULL, rectangles are
     *  drawn as two triangles */
    void (*DrawSprite) (PS2GL_Renderer *, PS2GL_Vertex *a, PS2GL_Vertex *b,
                        PS2GL_ImplTexture *texture);

    /** Optional, render to texture (NULL when not supported) */

    /** Gives an RGBA32 texture its own VRAM for drawing into it: the image
     *  in RAM is released, the texture is never evicted. Returns GL_FALSE
     *  when there isn't enough VRAM */
    GLboolean (*MakeRenderTarget) (PS2GL_Renderer *, PS2GL_ImplTexture *);

    /** Draws into a render target texture, NULL draws to the screen.
     *  GetWidth/GetHeight and the scissor reset follow the target */
    void (*SetRenderTarget) (PS2GL_Renderer *, PS2GL_ImplTexture *);

    /** Optional (GL_PS2_screen_texture): the texture image becomes the
     *  screen buffer being drawn (its image in RAM is released). Sets the
     *  size of the screen. Returns GL_FALSE when not supported */
    GLboolean (*MakeScreenTexture) (PS2GL_Renderer *, PS2GL_ImplTexture *,
                                    int *width, int *height);

    /** Optional (GL_PS2_channel_lut): draws the [sx, sx + width) x
     *  [sy, sy + height) pixels of a render target or screen texture at
     *  (dx, dy) of the current target as luts[0][R] + luts[1][G] + luts[2][B]
     *  (colors in the texel format: alpha 0x80 = 1.0). Pixel coordinates
     *  from the top-left corner of the buffers. Returns GL_FALSE when the
     *  texture can't be read that way */
    /** Copies [x, x + width) x [y, y + height) of the buffer drawn into (rows
     *  from the top of the GS buffer) to rgba, RGBA8 rows top-down; waits for
     *  the drawing. May be NULL */
    GLboolean (*ReadPixels) (PS2GL_Renderer *, int x, int y, int width,
                             int height, GLubyte *rgba);
    /** Copies the whole image of a render target or screen texture (first
     *  row first) to rgba, RGBA8; waits for the drawing. May be NULL */
    GLboolean (*ReadTexturePixels) (PS2GL_Renderer *, PS2GL_ImplTexture *,
                                    GLubyte *rgba);
    GLboolean (*DrawChannelLut) (PS2GL_Renderer *, PS2GL_ImplTexture *,
                                 const u32 *const luts[3], int sx, int sy,
                                 int width, int height, int dx, int dy);

    /** Optional (the VU1 on the PS2): draws count vertices (at most
     *  PS2GL_TRANSFORMED_MAX_VERTICES, a multiple of 3 for GL_TRIANGLES or 4
     *  for GL_QUADS) still in object space: the renderer transforms them.
     *  Every vertex is inside the guard band, nothing needs clipping.
     *  Returns GL_FALSE when it didn't draw them */
    GLboolean (*DrawTransformed) (PS2GL_Renderer *, GLenum mode,
                                  const PS2GL_Vertex *v, int count,
                                  const PS2GL_TransformParams *params);
    /** Optional, like DrawTransformed: draws GL_TRIANGLES given as
     *  PS2GL_CompactVertices, without copying them */
    GLboolean (*DrawCompact) (PS2GL_Renderer *, const PS2GL_CompactVertices *v,
                              const PS2GL_TransformParams *params);
};

/** Inits a gsKit implementation of PS2GL Renderer */
PS2GL_Renderer *PS2GL_InitGSKitRenderer (void);

#endif
