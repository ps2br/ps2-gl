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

#include "ps2gl/render.h"

#include <malloc.h>
#include <math.h>
#include <stdlib.h>

#include <GL/gl.h>
#include <dmaKit.h>
#include <kernel.h>
#include <gsKit.h>

#include "ps2gl/types.h"

#define CLAMP01(x) (fminf (fmaxf ((x), 0.0f), 1.0f))

struct ps2gl_renderer_platform_t
{
    GSGLOBAL *Gs;
    int DepthFunc; /** GSKit_ZTestMode used while depth test is enabled */
    u32 ZMax;      /** Biggest Z value for the current Z buffer format */

    /** textures destroyed during the frame, freed after the queue runs */
    PS2GL_ImplTexture *PendingFree;
};

static void GSKit_FreePendingTextures (PS2GL_Renderer *self);

static GLsizei
GSKit_GetWidth (PS2GL_Renderer *self)
{
    return self->Platform->Gs->Width;
}

static GLsizei
GSKit_GetHeight (PS2GL_Renderer *self)
{
    return self->Platform->Gs->Height;
}

static void
GSKit_ClearColor (PS2GL_Renderer *self, PS2GL_Color color)
{
    GSGLOBAL *gs = self->Platform->Gs;

    /** the clear must never be blended with the previous frame */
    int alphaEnable = gs->PrimAlphaEnable;
    gs->PrimAlphaEnable = GS_SETTING_OFF;

    gsKit_clear (gs, GS_SETREG_RGBAQ ((u8)(color[0] * 255.f),
                                      (u8)(color[1] * 255.f),
                                      (u8)(color[2] * 255.f),
                                      (u8)(color[3] * 128.f), 0));

    gs->PrimAlphaEnable = alphaEnable;
}

static void
GSKit_SwapBuffers (PS2GL_Renderer *self)
{
    /** Execute the queued drawing first, then wait for vsync and flip */
    gsKit_queue_exec (self->Platform->Gs);
    GSKit_FreePendingTextures (self);
    gsKit_sync_flip (self->Platform->Gs);
    /** lets the texture manager reuse VRAM of textures not drawn anymore */
    gsKit_TexManager_nextFrame (self->Platform->Gs);
}

static void
GSKit_SetScissor (PS2GL_Renderer *self, GLint x, GLint y, GLsizei width,
                  GLsizei height)
{
    GSGLOBAL *gs = self->Platform->Gs;

    /** keep the rectangle inside the frame buffer */
    GLint x0 = x < 0 ? 0 : x;
    GLint y0 = y < 0 ? 0 : y;
    GLint x1 = x + width - 1;
    GLint y1 = y + height - 1;
    if (x1 > gs->Width - 1)
        x1 = gs->Width - 1;
    if (y1 > gs->Height - 1)
        y1 = gs->Height - 1;

    /** an empty rectangle must reject every pixel: the GS can't express
     *  it, so it is moved out of the visible area */
    if (x1 < x0 || y1 < y0)
    {
        x0 = x1 = gs->Width;
        y0 = y1 = gs->Height;
    }

    gsKit_set_scissor (gs, GS_SETREG_SCISSOR (x0, x1, y0, y1));
}

static void
GSKit_ResetScissor (PS2GL_Renderer *self)
{
    gsKit_set_scissor (self->Platform->Gs, GS_SCISSOR_RESET);
}

static void
GSKit_SetDepthMask (PS2GL_Renderer *self, GLboolean flag)
{
    self->Platform->Gs->ZBuffering
        = (flag == GL_TRUE) ? GS_SETTING_ON : GS_SETTING_OFF;
}

typedef enum gskit_ztest_mode_t
{
    GSKIT_ZNEVER = 0,
    GSKIT_ZALWAYS = 1,
    GSKIT_ZGEQUAL = 2,
    GSKIT_ZGREATER = 3
} GSKit_ZTestMode;

/**
 * The GS only knows "always", "never", "greater or equal" and "greater".
 * To support the usual OpenGL LESS/LEQUAL we store the depth inverted
 * (see GSKit_DepthToZ), so LESS becomes GREATER and LEQUAL becomes GEQUAL.
 * GREATER/GEQUAL/EQUAL/NOTEQUAL can't be expressed and fall back to GEQUAL.
 */
static void
GSKit_SetDepthFunc (PS2GL_Renderer *self, GLenum func)
{
    GSKit_ZTestMode mode;
    switch (func)
    {
    case GL_NEVER:
        mode = GSKIT_ZNEVER;
        break;
    case GL_ALWAYS:
        mode = GSKIT_ZALWAYS;
        break;
    case GL_LESS:
        mode = GSKIT_ZGREATER;
        break;
    case GL_LEQUAL:
    default:
        mode = GSKIT_ZGEQUAL;
        break;
    }

    self->Platform->DepthFunc = mode;
}

static void
GSKit_EnableDepthTest (PS2GL_Renderer *self, GLboolean enabled)
{
    GSGLOBAL *gs = self->Platform->Gs;

    /** Disabling ZTE is not allowed on some GS revisions, "always" is used
     * instead to emulate a disabled depth test */
    gs->Test->ZTST = enabled ? self->Platform->DepthFunc : GSKIT_ZALWAYS;
    gsKit_set_test (gs, GS_ZTEST_ON);
}

/** GS_SETREG_ALPHA(A, B, C, D, FIX) => ((A - B) * C >> 7) + D
 *  A/B/D: 0 = Cs (source), 1 = Cd (destination), 2 = 0
 *  C:     0 = As, 1 = Ad, 2 = FIX */
static u64
GSKit_BlendFuncToAlpha (GLenum src, GLenum dst)
{
    if (src == GL_SRC_ALPHA && dst == GL_ONE)
        return GS_SETREG_ALPHA (0, 2, 0, 1, 0); /** additive */
    if (src == GL_ONE && dst == GL_ONE)
        return GS_SETREG_ALPHA (0, 2, 2, 1, 0x80);
    if (src == GL_ONE && dst == GL_ZERO)
        return GS_SETREG_ALPHA (0, 2, 2, 2, 0x80);
    if (src == GL_ZERO && dst == GL_ONE)
        return GS_SETREG_ALPHA (2, 2, 2, 1, 0);

    /** GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA and fallback for the rest */
    return GS_SETREG_ALPHA (0, 1, 0, 1, 0);
}

static void
GSKit_SetBlend (PS2GL_Renderer *self, GLboolean enabled, GLenum src,
                GLenum dst)
{
    GSGLOBAL *gs = self->Platform->Gs;

    if (!enabled)
    {
        gs->PrimAlphaEnable = GS_SETTING_OFF;
        return;
    }

    u64 alpha = GSKit_BlendFuncToAlpha (src, dst);
    if (gs->PrimAlphaEnable != GS_SETTING_ON || gs->PrimAlpha != alpha)
        gsKit_set_primalpha (gs, alpha, 0);

    gs->PrimAlphaEnable = GS_SETTING_ON;
}

/** GS TEST register alpha test methods */
static u8
GSKit_AlphaFuncToATST (GLenum func)
{
    switch (func)
    {
    case GL_NEVER:
        return 0;
    case GL_LESS:
        return 2;
    case GL_LEQUAL:
        return 3;
    case GL_EQUAL:
        return 4;
    case GL_GEQUAL:
        return 5;
    case GL_GREATER:
        return 6;
    case GL_NOTEQUAL:
        return 7;
    case GL_ALWAYS:
    default:
        return 1;
    }
}

static void
GSKit_SetAlphaTest (PS2GL_Renderer *self, GLboolean enabled, GLenum func,
                    GLclampf ref)
{
    GSGLOBAL *gs = self->Platform->Gs;
    /** alpha is stored with 0x80 meaning 1.0 (see GSKit_Color) */
    u8 aref = (u8)(CLAMP01 (ref) * 128.0f);
    u8 atst = GSKit_AlphaFuncToATST (func);
    u8 ate = enabled ? 1 : 0;

    if (gs->Test->ATE == ate && gs->Test->ATST == atst
        && gs->Test->AREF == aref)
        return;

    gs->Test->ATST = atst;
    gs->Test->AREF = aref;
    gs->Test->AFAIL = 0; /** KEEP: neither color nor depth are written */
    gsKit_set_test (gs, enabled ? GS_ATEST_ON : GS_ATEST_OFF);
}


struct ps2gl_impl_texture_t
{
    GSTEXTURE Gs;
    PS2GL_ImplTexture *NextPendingFree;
};

static inline u32
GSKit_TextureFilterToGsKit (PS2GL_TextureFilter tf)
{
    switch (tf)
    {
    case PS2GL_FILTER_LINEAR:
        return GS_FILTER_LINEAR;
    case PS2GL_FILTER_NEAREST:
        return GS_FILTER_NEAREST;
    default:
        return GS_FILTER_NEAREST; // 0x00, default
    }
}

static inline u8
GSKit_TexturePSMToGsKit (PS2GL_TexturePSM psm)
{
    switch (psm)
    {
    case PS2GL_PSM_24:
        return GS_PSM_CT24;
    case PS2GL_PSM_32:
        return GS_PSM_CT32;
    default:
        return GS_PSM_CT32; // 0x00, // default
    }
}

static PS2GL_ImplTexture *
GSKit_CreateImplTexture (int width, int height, PS2GL_TexturePSM psm,
                         PS2GL_TextureFilter filter)
{
    PS2GL_ImplTexture *self = calloc (1, sizeof *self);
    GSTEXTURE *gs = &self->Gs;
    gs->Width = width;
    gs->Height = height;
    gs->Filter = GSKit_TextureFilterToGsKit (filter);
    gs->PSM = GSKit_TexturePSMToGsKit (psm);
    return self;
}

static u32
GSKit_GetImplTextureSize (PS2GL_ImplTexture *self)
{
    return gsKit_texture_size (self->Gs.Width, self->Gs.Height, self->Gs.PSM);
}

static void *
GSKit_AllocateImplTextureMem (PS2GL_ImplTexture *self)
{
    return (self->Gs.Mem = memalign (128, GSKit_GetImplTextureSize (self)));
}

/**
 * Textures are handled by the gsKit texture manager: the image stays in
 * RAM and is uploaded to VRAM when it is bound for drawing. VRAM of
 * textures not used anymore is reused (least recently used first), so
 * the textures don't need to fit in VRAM all at once.
 */
static void
GSKit_FinishImplTextureCreation (PS2GL_Renderer *self,
                                 PS2GL_ImplTexture *texture)
{
    /** the image is read by DMA: write the data cache back to RAM */
    FlushCache (0);
    gsKit_TexManager_invalidate (self->Platform->Gs, &texture->Gs);
}

static void *
GSKit_GetImplTextureMem (PS2GL_ImplTexture *self)
{
    return self->Gs.Mem;
}

static void
GSKit_InvalidateImplTexture (PS2GL_Renderer *self, PS2GL_ImplTexture *texture)
{
    FlushCache (0);
    gsKit_TexManager_invalidate (self->Platform->Gs, &texture->Gs);
}

static void
GSKit_DestroyImplTexture (PS2GL_Renderer *self, PS2GL_ImplTexture *texture)
{
    if (!texture)
        return;

    gsKit_TexManager_free (self->Platform->Gs, &texture->Gs);

    /** the drawing queued in this frame may still read the image (it runs
     *  in SwapBuffers), so the memory is released after that */
    texture->NextPendingFree = self->Platform->PendingFree;
    self->Platform->PendingFree = texture;
}

static void
GSKit_FreePendingTextures (PS2GL_Renderer *self)
{
    PS2GL_ImplTexture *texture = self->Platform->PendingFree;
    if (!texture)
        return;

    /** the GIF DMA of the queue must be done reading the images */
    dmaKit_wait (DMA_CHANNEL_GIF, 0);
    self->Platform->PendingFree = NULL;

    while (texture)
    {
        PS2GL_ImplTexture *next = texture->NextPendingFree;
        free (texture->Gs.Mem);
        free (texture);
        texture = next;
    }
}

static void
GSKit_DeInit (PS2GL_Renderer *self)
{
    GSKit_FreePendingTextures (self);
    gsKit_deinit_global (self->Platform->Gs);
    free (self->Platform);
    free (self);
}

static void
GSKit_SetImplTextureFilter (PS2GL_ImplTexture *self,
                            PS2GL_TextureFilter filter)
{
    self->Gs.Filter = GSKit_TextureFilterToGsKit (filter);
}

/** Untextured primitives: RGB is used as is (0..255),
 *  alpha 0x80 means fully opaque for the GS blending unit */
static inline u64
GSKit_Color (const PS2GL_Vertex *v)
{
    return GS_SETREG_RGBAQ ((u8)(CLAMP01 (v->Color[0]) * 255.0f),
                            (u8)(CLAMP01 (v->Color[1]) * 255.0f),
                            (u8)(CLAMP01 (v->Color[2]) * 255.0f),
                            (u8)(CLAMP01 (v->Color[3]) * 128.0f), 0);
}

/** Textured primitives use MODULATE: out = texel * color / 128,
 *  so 0x80 is the neutral (1.0) value for every channel */
static inline u64
GSKit_TexColor (const PS2GL_Vertex *v)
{
    return GS_SETREG_RGBAQ ((u8)(CLAMP01 (v->Color[0]) * 128.0f),
                            (u8)(CLAMP01 (v->Color[1]) * 128.0f),
                            (u8)(CLAMP01 (v->Color[2]) * 128.0f),
                            (u8)(CLAMP01 (v->Color[3]) * 128.0f), 0);
}

/** Converts a window space depth in [0, 1] into an inverted GS Z value
 *  (near => biggest Z), see GSKit_SetDepthFunc */
static inline int
GSKit_DepthToZ (PS2GL_Renderer *self, float depth)
{
    return (int)((1.0f - CLAMP01 (depth)) * (float)self->Platform->ZMax);
}

static void
GSKit_DrawLine (PS2GL_Renderer *self, GLenum shadeModel, PS2GL_Vertex *a,
                PS2GL_Vertex *b)
{
    GSGLOBAL *gs = self->Platform->Gs;
    u64 cb = GSKit_Color (b);
    u64 ca = (shadeModel == GL_FLAT) ? cb : GSKit_Color (a);

    gsKit_prim_line_goraud_3d (gs, a->Coords[0], a->Coords[1],
                               GSKit_DepthToZ (self, a->Coords[2]),
                               b->Coords[0], b->Coords[1],
                               GSKit_DepthToZ (self, b->Coords[2]), ca, cb);
}

static void
GSKit_DrawFilledTriangle (PS2GL_Renderer *self, GLenum shadeModel,
                          PS2GL_Vertex *a, PS2GL_Vertex *b, PS2GL_Vertex *c)
{
    GSGLOBAL *gs = self->Platform->Gs;
    int za = GSKit_DepthToZ (self, a->Coords[2]);
    int zb = GSKit_DepthToZ (self, b->Coords[2]);
    int zc = GSKit_DepthToZ (self, c->Coords[2]);

    if (shadeModel == GL_FLAT)
    {
        /** OpenGL uses the last vertex as the provoking vertex */
        gsKit_prim_triangle_3d (gs, a->Coords[0], a->Coords[1], za,
                                b->Coords[0], b->Coords[1], zb, c->Coords[0],
                                c->Coords[1], zc, GSKit_Color (c));
        return;
    }

    gsKit_prim_triangle_gouraud_3d (
        gs, a->Coords[0], a->Coords[1], za, b->Coords[0], b->Coords[1], zb,
        c->Coords[0], c->Coords[1], zc, GSKit_Color (a), GSKit_Color (b),
        GSKit_Color (c));
}

static void
GSKit_DrawFilledTexturedTriangle (PS2GL_Renderer *self, GLenum shadeModel,
                                  PS2GL_Vertex *a, PS2GL_Vertex *b,
                                  PS2GL_Vertex *c, PS2GL_ImplTexture *texture)
{
    GSGLOBAL *gs = self->Platform->Gs;
    float w = texture->Gs.Width;
    float h = texture->Gs.Height;

    /** uploads the texture to VRAM when it is not there */
    gsKit_TexManager_bind (gs, &texture->Gs);

    u64 cc = GSKit_TexColor (c);
    u64 ca = (shadeModel == GL_FLAT) ? cc : GSKit_TexColor (a);
    u64 cb = (shadeModel == GL_FLAT) ? cc : GSKit_TexColor (b);

    gsKit_prim_triangle_goraud_texture_3d (
        gs, &texture->Gs,

        a->Coords[0], a->Coords[1], GSKit_DepthToZ (self, a->Coords[2]),
        a->TexCoords[0] * w, a->TexCoords[1] * h,

        b->Coords[0], b->Coords[1], GSKit_DepthToZ (self, b->Coords[2]),
        b->TexCoords[0] * w, b->TexCoords[1] * h,

        c->Coords[0], c->Coords[1], GSKit_DepthToZ (self, c->Coords[2]),
        c->TexCoords[0] * w, c->TexCoords[1] * h,

        ca, cb, cc);
}

PS2GL_Renderer *
PS2GL_InitGSKitRenderer (void)
{
    PS2GL_Renderer *self = calloc (1, sizeof *self);
    self->Platform = calloc (1, sizeof *self->Platform);

    self->Platform->Gs = gsKit_init_global ();
    gsKit_init_screen (self->Platform->Gs);
    /** the VRAM left after the frame/Z buffers belongs to the textures */
    gsKit_TexManager_init (self->Platform->Gs);
    dmaKit_init (D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC,
                 D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init (DMA_CHANNEL_GIF);

    switch (self->Platform->Gs->PSMZ)
    {
    case GS_PSMZ_16:
    case GS_PSMZ_16S:
        self->Platform->ZMax = 0xFFFF;
        break;
    default:
        /** 24 bits keeps the value representable as a positive int */
        self->Platform->ZMax = 0xFFFFFF;
        break;
    }
    self->Platform->DepthFunc = GSKIT_ZGEQUAL;

    self->GetWidth = GSKit_GetWidth;
    self->GetHeight = GSKit_GetHeight;
    self->SwapBuffers = GSKit_SwapBuffers;
    self->ClearColor = GSKit_ClearColor;
    self->SetScissor = GSKit_SetScissor;
    self->ResetScissor = GSKit_ResetScissor;
    self->SetDepthMask = GSKit_SetDepthMask;
    self->SetDepthFunc = GSKit_SetDepthFunc;
    self->EnableDepthTest = GSKit_EnableDepthTest;
    self->SetBlend = GSKit_SetBlend;
    self->SetAlphaTest = GSKit_SetAlphaTest;
    self->DeInit = GSKit_DeInit;

    self->CreateImplTexture = GSKit_CreateImplTexture;
    self->AllocateImplTextureMem = GSKit_AllocateImplTextureMem;
    self->GetImplTextureSize = GSKit_GetImplTextureSize;
    self->FinishImplTextureCreation = GSKit_FinishImplTextureCreation;
    self->GetImplTextureMem = GSKit_GetImplTextureMem;
    self->InvalidateImplTexture = GSKit_InvalidateImplTexture;
    self->DestroyImplTexture = GSKit_DestroyImplTexture;
    self->SetImplTextureFilter = GSKit_SetImplTextureFilter;

    self->DrawLine = GSKit_DrawLine;
    self->DrawFilledTriangle = GSKit_DrawFilledTriangle;
    self->DrawFilledTexturedTriangle = GSKit_DrawFilledTexturedTriangle;

    return self;
}
