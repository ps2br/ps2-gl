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
#include <string.h>

#include <GL/gl.h>
#include <dmaKit.h>
#include <kernel.h>
#include <gsKit.h>
#include <gsInline.h>
#include <screenshot.h>

#include "ps2gl/types.h"

#define CLAMP01(x) (fminf (fmaxf ((x), 0.0f), 1.0f))

/** VRAM reserved for a render target, see GSKit_AllocVram */
typedef struct gskit_vram_block_t
{
    u32 Start, Size;
    GLboolean Used;
    struct gskit_vram_block_t *Next;
} GSKit_VramBlock;

struct ps2gl_renderer_platform_t
{
    GSGLOBAL *Gs;
    int DepthFunc; /** GSKit_ZTestMode used while depth test is enabled */
    /** OpenGL only writes depth while the depth test is enabled and
     *  glDepthMask is GL_TRUE: ZMSK of ZBUF_1 follows both. ZMask is the
     *  value last sent (0 after gsKit_init_screen) */
    GLboolean DepthWrite, DepthTest;
    int ZMask;
    u32 ZMax;      /** Biggest Z value for the current Z buffer format */
    /** float bits of the last sprite color and its RGBAQ (GSKit_TexColorCached),
     *  zero bits convert to zero */
    u32 SpriteColor[4];
    u64 SpriteRGBAQ;
    u32 ScreenZMax; /** ZMax of the screen Z buffer */

    /** the gsKit queue goes through VIF1 and DrawTransformed runs on the VU1
     *  (GSKit_InitVU1). VU1Buffer: VU1 data buffer of the next batch */
    GLboolean VU1;
    int VU1Buffer;

    /** textures destroyed during the frame, freed after the queue runs */
    PS2GL_ImplTexture *PendingFree;

    /** texture bound with the texture manager during this frame: binding
     *  it again is only needed after another texture was bound */
    PS2GL_ImplTexture *BoundTexture;
    /** TEX0/TEX1 last sent to the GS, 0 = unknown */
    u64 Tex0, Tex1, Clamp;
    /** what Tex0/Tex1 were computed from */
    PS2GL_ImplTexture *Tex0Texture;
    u32 Tex0Vram, Tex0VramClut;
    u8 Tex0Alpha, Tex0Filter, Tex0Clamp;

    /** render to texture: the texture drawn into, NULL for the screen */
    PS2GL_ImplTexture *RenderTarget;
    /** gs->Width/Height of the screen, gs->Width/Height hold the size of
     *  the render target while drawing into it (gsKit_clear, the scissor
     *  reset... use them) */
    int ScreenWidth, ScreenHeight;
    /** VRAM of the render targets, by address, between the frame/Z
     *  buffers and the VRAM of the texture manager */
    GSKit_VramBlock *VramBlocks;
    /** the 3 CLUTs of GL_PS2_channel_lut */
    GSKit_VramBlock *LutBlock;
};

static void GSKit_FreePendingTextures (PS2GL_Renderer *self);
static void GSKit_FreeVram (PS2GL_Renderer *self, GSKit_VramBlock *block);
static inline u64 *GSKit_Packet (GSGLOBAL *gs, int qwords);
static void GSKit_SetZMask (PS2GL_Renderer *self, int zmsk);
static void GSKit_UpdateZBuffer (PS2GL_Renderer *self);
static void GSKit_SetRenderTarget (PS2GL_Renderer *self,
                                   PS2GL_ImplTexture *texture);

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

    /** the clear also resets the depth buffer: Z writes must be on */
    GSKit_SetZMask (self, 0);

    /** the clear must never be blended with the previous frame */
    int alphaEnable = gs->PrimAlphaEnable;
    gs->PrimAlphaEnable = GS_SETTING_OFF;

    gsKit_clear (gs, GS_SETREG_RGBAQ ((u8)(color[0] * 255.f + 0.5f),
                                      (u8)(color[1] * 255.f + 0.5f),
                                      (u8)(color[2] * 255.f + 0.5f),
                                      (u8)(color[3] * 128.f + 0.5f), 0));

    gs->PrimAlphaEnable = alphaEnable;
    GSKit_UpdateZBuffer (self);
}

static void GSKit_WaitQueueDMA (PS2GL_RendererPlatform *p);

static void
GSKit_SwapBuffers (PS2GL_Renderer *self)
{
    /** the flip expects the screen as the frame buffer: a render target
     *  still bound is bound again for the next frame */
    PS2GL_ImplTexture *target = self->Platform->RenderTarget;
    if (target)
        GSKit_SetRenderTarget (self, NULL);

    /** Execute the queued drawing first, then wait for vsync and flip */
    gsKit_queue_exec (self->Platform->Gs);
    GSKit_FreePendingTextures (self);
    /** the flip shows the buffer at the vsync: it must be fully drawn.
     *  The queue ends with a FINISH (gsKit_set_finish), CSR.FINISH is set
     *  once the GS has drawn everything before it. Without this wait a frame
     *  longer than a vsync shows partly drawn (flashes of the clear color) */
    GSKit_WaitQueueDMA (self->Platform);
    gsKit_finish ();
    gsKit_sync_flip (self->Platform->Gs);
    /** lets the texture manager reuse VRAM of textures not drawn anymore */
    gsKit_TexManager_nextFrame (self->Platform->Gs);
    self->Platform->BoundTexture = NULL;
    self->Platform->Tex0 = self->Platform->Tex1 = 0;

    if (target)
        GSKit_SetRenderTarget (self, target);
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
    self->Platform->DepthWrite = flag;
    GSKit_UpdateZBuffer (self);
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

    self->Platform->DepthTest = enabled;
    GSKit_UpdateZBuffer (self);
}

/** GS_SETREG_ALPHA(A, B, C, D, FIX) => ((A - B) * C >> 7) + D
 *  A/B/D: 0 = Cs (source), 1 = Cd (destination), 2 = 0
 *  C:     0 = As, 1 = Ad, 2 = FIX (0x80 = 1.0)
 *  The GS can only scale by an alpha, not by a color: GL_SRC_COLOR,
 *  GL_DST_COLOR and the like have no equivalent and use alpha blending.
 *  Results are clamped to 0..255 (COLCLAMP). */
#define GSKIT_CS 0
#define GSKIT_CD 1
#define GSKIT_0 2
#define GSKIT_AS 0
#define GSKIT_AD 1
#define GSKIT_FIX 2
static GLboolean
GSKit_BlendToAlpha (GLenum src, GLenum dst, GLenum eq, u64 *alpha)
{
#define BLEND(s, d, e, a, b, c, dd, fix)                                       \
    if (src == (s) && dst == (d) && eq == (e))                               \
    {                                                                          \
        *alpha = GS_SETREG_ALPHA ((a), (b), (c), (dd), (fix));                 \
        return GL_TRUE;                                                        \
    }
    const GLenum ADD = GL_FUNC_ADD, SUB = GL_FUNC_SUBTRACT,
                 RSUB = GL_FUNC_REVERSE_SUBTRACT;
    /** Cs*As + Cd*(1-As) = (Cs - Cd)*As + Cd */
    BLEND (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, ADD, GSKIT_CS, GSKIT_CD, GSKIT_AS, GSKIT_CD, 0)
    /** Cs*(1-As) + Cd*As = (Cd - Cs)*As + Cs */
    BLEND (GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, ADD, GSKIT_CD, GSKIT_CS, GSKIT_AS, GSKIT_CS, 0)
    /** Cs*Ad + Cd*(1-Ad) = (Cs - Cd)*Ad + Cd */
    BLEND (GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, ADD, GSKIT_CS, GSKIT_CD, GSKIT_AD, GSKIT_CD, 0)
    /** additive: Cs*As + Cd */
    BLEND (GL_SRC_ALPHA, GL_ONE, ADD, GSKIT_CS, GSKIT_0, GSKIT_AS, GSKIT_CD, 0)
    BLEND (GL_ONE, GL_ONE, ADD, GSKIT_CS, GSKIT_0, GSKIT_FIX, GSKIT_CD, 0x80)
    BLEND (GL_ONE, GL_ZERO, ADD, GSKIT_CS, GSKIT_0, GSKIT_FIX, GSKIT_0, 0x80)
    BLEND (GL_ZERO, GL_ONE, ADD, GSKIT_0, GSKIT_0, GSKIT_FIX, GSKIT_CD, 0)
    BLEND (GL_SRC_ALPHA, GL_ZERO, ADD, GSKIT_CS, GSKIT_0, GSKIT_AS, GSKIT_0, 0)
    /** Cd*As, Cd*(1-As) */
    BLEND (GL_ZERO, GL_SRC_ALPHA, ADD, GSKIT_CD, GSKIT_0, GSKIT_AS, GSKIT_0, 0)
    BLEND (GL_ZERO, GL_ONE_MINUS_SRC_ALPHA, ADD, GSKIT_0, GSKIT_CD, GSKIT_AS, GSKIT_CD, 0)
    /** subtract: Cs - Cd, (Cs - Cd)*As */
    BLEND (GL_ONE, GL_ONE, SUB, GSKIT_CS, GSKIT_CD, GSKIT_FIX, GSKIT_0, 0x80)
    BLEND (GL_SRC_ALPHA, GL_SRC_ALPHA, SUB, GSKIT_CS, GSKIT_CD, GSKIT_AS, GSKIT_0, 0)
    /** reverse subtract: Cd - Cs, Cd - Cs*As */
    BLEND (GL_ONE, GL_ONE, RSUB, GSKIT_CD, GSKIT_CS, GSKIT_FIX, GSKIT_0, 0x80)
    BLEND (GL_SRC_ALPHA, GL_ONE, RSUB, GSKIT_0, GSKIT_CS, GSKIT_AS, GSKIT_CD, 0)
#undef BLEND
    return GL_FALSE;
}

static void
GSKit_SetBlend (PS2GL_Renderer *self, GLboolean enabled, GLenum src,
                GLenum dst, GLenum equation)
{
    GSGLOBAL *gs = self->Platform->Gs;

    if (!enabled)
    {
        gs->PrimAlphaEnable = GS_SETTING_OFF;
        return;
    }

    u64 alpha;
    if (!GSKit_BlendToAlpha (src, dst, equation, &alpha))
        GSKit_BlendToAlpha (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_FUNC_ADD,
                            &alpha);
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
    u8 TW, TH;          /** log2 of the size rounded up, for TEX0 */
    int UMax, VMax;     /** biggest U/V (12.4 fixed point): just inside the last texel, so
                         *  a coordinate of 1.0 never reads the next one */

    /** render target: its own VRAM (never evicted) and its depth buffer */
    GSKit_VramBlock *Block;
    u32 ZVram;

    /** the image is the screen buffer being drawn (GL_PS2_screen_texture) */
    GLboolean Screen;

    /** GL_CLAMP(_TO_EDGE) on S/T: REGION_CLAMP to the image, so the
     *  texels between the image and the power of 2 size are never read */
    u8 Clamp; /** bit 0 = S, bit 1 = T */
};

static u8
GSKit_Log2 (int size)
{
    u8 l = 0;
    while ((1 << l) < size)
        l++;
    return l;
}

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
    case PS2GL_PSM_T8:
        return GS_PSM_T8;
    case PS2GL_PSM_T4:
        return GS_PSM_T4;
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
    if (psm == PS2GL_PSM_T8 || psm == PS2GL_PSM_T4)
    {
        /** CLUT: 16x16 (T8) or 8x2 (T4) RGBA32 entries */
        gs->Clut = memalign (128, 256 * 4);
        if (gs->Clut)
            memset (gs->Clut, 0, 256 * 4);
        gs->ClutPSM = GS_PSM_CT32;
        gs->ClutStorageMode = GS_CLUT_STORAGE_CSM1;
    }
    self->TW = GSKit_Log2 (width);
    self->TH = GSKit_Log2 (height);
    /** the GS UV registers are 14 bits */
    self->UMax = width * 16 > 0x3FFF ? 0x3FFF : width * 16 - 1;
    self->VMax = height * 16 > 0x3FFF ? 0x3FFF : height * 16 - 1;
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
    if (self->Platform->BoundTexture == texture)
        self->Platform->BoundTexture = NULL;
    /** a new texture may get the same address */
    self->Platform->Tex0Texture = NULL;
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
    if (self->Platform->BoundTexture == texture)
        self->Platform->BoundTexture = NULL;
    /** a new texture may get the same address */
    self->Platform->Tex0Texture = NULL;
}

static void
GSKit_DestroyImplTexture (PS2GL_Renderer *self, PS2GL_ImplTexture *texture)
{
    if (!texture)
        return;

    if (self->Platform->RenderTarget == texture)
        self->SetRenderTarget (self, NULL);

    gsKit_TexManager_free (self->Platform->Gs, &texture->Gs);
    if (self->Platform->BoundTexture == texture)
        self->Platform->BoundTexture = NULL;
    /** a new texture may get the same address */
    self->Platform->Tex0Texture = NULL;

    /** the drawing queued in this frame may still read the image (it runs
     *  in SwapBuffers), so the memory is released after that */
    texture->NextPendingFree = self->Platform->PendingFree;
    self->Platform->PendingFree = texture;
}

/** Waits for the end of the DMA sending the gsKit queue */
static void
GSKit_WaitQueueDMA (PS2GL_RendererPlatform *p)
{
    if (p->VU1)
        while (*(volatile u32 *)0x10009000 & 0x100) /** D1_CHCR.STR */
            ;
    else
        dmaKit_wait (DMA_CHANNEL_GIF, 0);
}

static void
GSKit_FreePendingTextures (PS2GL_Renderer *self)
{
    PS2GL_ImplTexture *texture = self->Platform->PendingFree;
    if (!texture)
        return;

    /** the DMA of the queue must be done reading the images */
    GSKit_WaitQueueDMA (self->Platform);
    self->Platform->PendingFree = NULL;

    while (texture)
    {
        PS2GL_ImplTexture *next = texture->NextPendingFree;
        if (texture->Block)
            GSKit_FreeVram (self, texture->Block);
        free (texture->Gs.Mem);
        free (texture->Gs.Clut);
        free (texture);
        texture = next;
    }
}

/**
 * Render to texture.
 *
 * The texture manager uses the VRAM from gs->CurrentPointer (after the
 * frame/Z buffers) to the end. A render target can't be evicted (its image
 * only exists in VRAM):
 *  - gsKit with gsKit_TexManager_reserve (ps2br/ps2-gs): the VRAM is reserved
 *    in the texture manager, only the textures in the way are evicted
 *  - otherwise it is taken from the start of that area: gs->CurrentPointer
 *    moves up and the texture manager starts again (the textures are uploaded
 *    again when they are drawn). The VRAM of deleted render targets is
 *    reused, and given back when it is at the end.
 */
#define GSKIT_VRAM_SIZE (4 * 1024 * 1024)
#define GSKIT_VRAM_PAGE 8192
/** VRAM always left to the texture manager */
#define GSKIT_TEXTURE_VRAM_MIN (128 * 1024)

#ifndef GSKIT_TEXMANAGER_RESERVE
static void
GSKit_ResetTextureManager (PS2GL_Renderer *self)
{
    gsKit_TexManager_init (self->Platform->Gs);
    self->Platform->BoundTexture = NULL;
    self->Platform->Tex0Texture = NULL;
    self->Platform->Tex0 = self->Platform->Tex1 = 0;
}
#endif

#ifdef GSKIT_TEXMANAGER_RESERVE
static GSKit_VramBlock *
GSKit_AllocVram (PS2GL_Renderer *self, u32 size)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSGLOBAL *gs = p->Gs;

    u32 reserved = 0;
    for (GSKit_VramBlock *b = p->VramBlocks; b; b = b->Next)
        reserved += b->Size;
    if (gs->CurrentPointer + reserved + size + GSKIT_TEXTURE_VRAM_MIN
        > GSKIT_VRAM_SIZE)
        return NULL;

    GSKit_VramBlock *b = calloc (1, sizeof *b);
    if (!b)
        return NULL;

    /** textures may be evicted, also when the reservation fails: the bound
     *  texture must be bound again */
    u32 start = gsKit_TexManager_reserve (gs, size, GSKIT_VRAM_PAGE);
    p->BoundTexture = NULL;
    p->Tex0Texture = NULL;
    p->Tex0 = p->Tex1 = 0;
    if (start == GSKIT_ALLOC_ERROR)
    {
        free (b);
        return NULL;
    }
    b->Start = start;
    b->Size = size;
    b->Used = GL_TRUE;
    b->Next = p->VramBlocks;
    p->VramBlocks = b;
    return b;
}

static void
GSKit_FreeVram (PS2GL_Renderer *self, GSKit_VramBlock *block)
{
    PS2GL_RendererPlatform *p = self->Platform;

    for (GSKit_VramBlock **link = &p->VramBlocks; *link;
         link = &(*link)->Next)
    {
        if (*link == block)
        {
            *link = block->Next;
            break;
        }
    }
    gsKit_TexManager_release (p->Gs, block->Start);
    free (block);
}
#else
static GSKit_VramBlock *
GSKit_AllocVram (PS2GL_Renderer *self, u32 size)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSGLOBAL *gs = p->Gs;

    GSKit_VramBlock **last = &p->VramBlocks;
    for (GSKit_VramBlock *b = p->VramBlocks; b; b = b->Next)
    {
        if (!b->Used && b->Size >= size)
        {
            b->Used = GL_TRUE;
            return b;
        }
        last = &b->Next;
    }

    u32 start = gs->CurrentPointer;
    if (start + size + GSKIT_TEXTURE_VRAM_MIN > GSKIT_VRAM_SIZE)
        return NULL;

    GSKit_VramBlock *b = calloc (1, sizeof *b);
    if (!b)
        return NULL;
    b->Start = start;
    b->Size = size;
    b->Used = GL_TRUE;
    *last = b;

    gs->CurrentPointer = start + size;
    GSKit_ResetTextureManager (self);
    return b;
}

static void
GSKit_FreeVram (PS2GL_Renderer *self, GSKit_VramBlock *block)
{
    PS2GL_RendererPlatform *p = self->Platform;
    block->Used = GL_FALSE;

    /** the free blocks at the end go back to the texture manager */
    GLboolean released = GL_FALSE;
    for (;;)
    {
        GSKit_VramBlock **link = &p->VramBlocks;
        while (*link && (*link)->Next)
            link = &(*link)->Next;
        if (!*link || (*link)->Used)
            break;

        p->Gs->CurrentPointer = (*link)->Start;
        free (*link);
        *link = NULL;
        released = GL_TRUE;
    }

    if (released)
        GSKit_ResetTextureManager (self);
}
#endif

static int
GSKit_ScreenWidth (PS2GL_RendererPlatform *p)
{
    return p->RenderTarget ? p->ScreenWidth : p->Gs->Width;
}

static int
GSKit_ScreenHeight (PS2GL_RendererPlatform *p)
{
    return p->RenderTarget ? p->ScreenHeight : p->Gs->Height;
}

static GLboolean
GSKit_MakeRenderTarget (PS2GL_Renderer *self, PS2GL_ImplTexture *texture)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSGLOBAL *gs = p->Gs;
    GSTEXTURE *t = &texture->Gs;

    if (texture->Block)
        return GL_TRUE;
    if (t->PSM != GS_PSM_CT32)
        return GL_FALSE;

    /** frame buffers are made of 8 KB pages of 64x32 pixels (32 bits) or
     *  64x64 pixels (16 bits) */
    u32 fbw = (t->Width + 63) / 64;
    u32 size = fbw * ((t->Height + 31) / 32) * GSKIT_VRAM_PAGE;

    /** the screen depth buffer is reused when the target fits in it, the
     *  depth is cleared with the color at the start of a texture pass */
    GLboolean ownDepth = t->Width > GSKit_ScreenWidth (p)
                         || t->Height > GSKit_ScreenHeight (p);

    GSKit_VramBlock *block = GSKit_AllocVram (self, ownDepth ? 2 * size : size);
    if (!block)
    {
        /** not enough VRAM for 32 bits (e.g. a screen sized target): 16 bits
         *  (RGBA 5551, dithered) and a 16 bit depth buffer take half */
        size = fbw * ((t->Height + 63) / 64) * GSKIT_VRAM_PAGE;
        block = GSKit_AllocVram (self, ownDepth ? 2 * size : size);
        if (!block)
            return GL_FALSE;
        t->PSM = GS_PSM_CT16;
    }

    /** the image now only lives in VRAM */
    gsKit_TexManager_free (gs, t);
    free (t->Mem);
    t->Mem = NULL;

    texture->Block = block;
    t->Vram = block->Start;
    t->TBW = fbw;
    texture->ZVram = ownDepth ? block->Start + size : gs->ZBuffer;

    if (p->BoundTexture == texture)
        p->BoundTexture = NULL;
    p->Tex0Texture = NULL;
    return GL_TRUE;
}


/**
 * GL_PS2_channel_lut: the GS can't move a color channel into another one,
 * but it can read a 32-bit buffer as an 8-bit indexed (PSMT8) texture: each
 * texel is then one byte (R, G, B or A) of a pixel, and the CLUT turns it
 * into any color. Three passes (R, G, B bytes through their own CLUT, added)
 * give out = lutR[R] + lutG[G] + lutB[B]: grayscale, sepia, color matrices,
 * negative, posterization...
 *
 * Where the bytes of a PSMCT32 pixel land in PSMT8 (both formats share the
 * page and block arrangement; a 64x32 CT32 page is a 128x64 T8 page, an 8x8
 * CT32 block a 16x16 T8 block). In a block, CT32 rows 2c and 2c+1 are the
 * T8 rows 4c..4c+3:
 *   row 4c + r      x 0..7: R of pixels x of row 2c + r, x 8..15: B
 *   row 4c + 2 + r  x 0..7: G of pixels x,                x 8..15: A
 * with the two 4 pixel halves swapped for R/B in odd columns c and for G/A
 * in even ones. So each 8x2 pixel cell of a channel is one or two sprites.
 */

static u64 *
GSKit_PacketSafe (GSGLOBAL *gs, int qwords)
{
    /** big effects can fill the drawing queue: send it to the GS first */
    GSQUEUE *q = gs->CurQueue;
    if ((u8 *)q->pool_cur + (qwords + 8) * 16 >= (u8 *)q->pool_max[q->dbuf])
        gsKit_queue_exec (gs);
    return GSKit_Packet (gs, qwords);
}

/** Sprites of channel ch (0 R, 1 G, 2 B) for the pixels [x0, x1) x [y0, y1)
 *  of a page (0..63 x 0..31), drawn at (ox + x, oy + y). d = NULL counts them.
 *  Cells whose halves are not swapped are one 8 pixel sprite */
static int
GSKit_LutSprites (u64 *d, int ch, int x0, int y0, int x1, int y1, int ox,
                  int oy)
{
    int count = 0;
    for (int y = y0 & ~1; y < y1; y += 2)
    {
        int ya = y < y0 ? y0 : y, yb = y + 2 > y1 ? y1 : y + 2;
        int c = (y & 7) >> 1;
        int ty = (y >> 3) * 16 + c * 4 + (ch == 1 ? 2 : 0) + (ya - y);
        int swap = (ch == 1) ? !(c & 1) : (c & 1);

        for (int x = x0 & ~7; x < x1; x += 8)
        {
            int tx = (x >> 3) * 16 + (ch == 2 ? 8 : 0);
            for (int h = 0; h < 2; h++)
            {
                /** half h (4 pixels) of the cell reads texels of half h^swap */
                int xa = x + h * 4, xb = swap ? xa + 4 : x + 8;
                if (xa < x0)
                    xa = x0;
                if (xb > x1)
                    xb = x1;
                if (xa >= xb)
                    continue;
                count++;
                if (d)
                {
                    int u = tx + (swap ? (h ^ 1) * 4 - h * 4 : 0) + (xa - x);
                    d[0] = GS_SETREG_UV (u * 16 + 8, ty * 16 + 8);
                    d[1] = GS_SETREG_XYZ2 ((ox + xa) << 4, (oy + ya) << 4, 0);
                    d[2] = GS_SETREG_UV ((u + xb - xa) * 16 + 8,
                                         (ty + yb - ya) * 16 + 8);
                    d[3] = GS_SETREG_XYZ2 ((ox + xb) << 4, (oy + yb) << 4, 0);
                    d += 4;
                }
                if (!swap)
                    break; /** one sprite for the cell */
            }
        }
    }
    return count;
}

/** Sprites of a whole page per channel, 8 pixel columns one after the other
 *  (a range of full columns is a slice), at (GSKIT_LUT_ORIGIN + x, ...):
 *  XYOFFSET moves them to each page */
#define GSKIT_LUT_ORIGIN 1024
#define GSKIT_LUT_COLUMN_MAX 32 /** sprites of a 8x32 column */
static u64 GSKit_LutPage[3][8 * GSKIT_LUT_COLUMN_MAX * 4]
    __attribute__ ((aligned (16)));
static int GSKit_LutColumn[3][9]; /** first sprite of each column */

static void
GSKit_InitLutPages (void)
{
    if (GSKit_LutColumn[0][8])
        return;
    for (int ch = 0; ch < 3; ch++)
    {
        int n = 0;
        for (int c = 0; c < 8; c++)
        {
            GSKit_LutColumn[ch][c] = n;
            n += GSKit_LutSprites (&GSKit_LutPage[ch][n * 4], ch, c * 8, 0,
                                   c * 8 + 8, 32, GSKIT_LUT_ORIGIN,
                                   GSKIT_LUT_ORIGIN);
        }
        GSKit_LutColumn[ch][8] = n;
    }
    /** sent by DMA from memory: written back from the data cache */
    FlushCache (0);
}

/** Sends n sprites of the page sprites, the DMA reads them where they are
 *  (REF tag in the gsKit chain) instead of copying them into the queue */
static void
GSKit_LutRef (GSGLOBAL *gs, const u64 *sprites, int n)
{
    GSQUEUE *q = gs->CurQueue;
    if ((u8 *)q->pool_cur + 64 >= (u8 *)q->pool_max[q->dbuf])
        gsKit_queue_exec (gs);

    /** the GIF tag in the queue, the sprites follow it in the GIF stream */
    u64 *d = GSKit_Packet (gs, 0);
    d[0] = (u64)n | 1ull << 15 | (u64)GSKIT_GIF_FLG_REGLIST << 58 | 4ull << 60;
    d[1] = (u64)GS_UV | (u64)GS_XYZ2 << 4 | (u64)GS_UV << 8
           | (u64)GS_XYZ2 << 12;

    /** closes the CNT block of the queue, the DMA reads this tag next */
    u64 *tag = gsKit_heap_alloc_dma (gs, 1, 16);
    tag[0] = DMA_TAG (n * 2, 0, DMA_REF, 0,
                      (u32)(uintptr_t)sprites & 0x0FFFFFFF, 0);
#ifdef GSKIT_QUEUE_VIF1
    /** VIF1 (GSKit_InitVU1): the sprites go to the GIF through PATH2 */
    tag[1] = GSKIT_DMA_TAG_DIRECT (n * 2);
#else
    tag[1] = 0;
#endif
}

/** REGLIST packet of n sprites (UV, XYZ2, UV, XYZ2), returns where they go */
static u64 *
GSKit_LutPacket (GSGLOBAL *gs, int n)
{
    u64 *d = GSKit_PacketSafe (gs, n * 2);
    *d++ = (u64)n | 1ull << 15 | (u64)GSKIT_GIF_FLG_REGLIST << 58 | 4ull << 60;
    *d++ = (u64)GS_UV | (u64)GS_XYZ2 << 4 | (u64)GS_UV << 8
           | (u64)GS_XYZ2 << 12;
    return d;
}

static void
GSKit_LutPartial (GSGLOBAL *gs, int ch, int x0, int y0, int x1, int y1)
{
    if (x0 >= x1 || y0 >= y1)
        return;
    int n = GSKit_LutSprites (NULL, ch, x0, y0, x1, y1, GSKIT_LUT_ORIGIN,
                              GSKIT_LUT_ORIGIN);
    if (n > 0)
        GSKit_LutSprites (GSKit_LutPacket (gs, n), ch, x0, y0, x1, y1,
                          GSKIT_LUT_ORIGIN, GSKIT_LUT_ORIGIN);
}

static GLboolean
GSKit_DrawChannelLut (PS2GL_Renderer *self, PS2GL_ImplTexture *src,
                      const u32 *const luts[3], int sx, int sy, int width,
                      int height, int dx, int dy)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSGLOBAL *gs = p->Gs;
    GSTEXTURE *t = &src->Gs;

    if (t->PSM != GS_PSM_CT32 && t->PSM != GS_PSM_CT24)
        return GL_FALSE;
    if (!src->Block && !src->Screen)
        return GL_FALSE;

    /** 3 CLUTs of 256 colors (16x16 CT32), kept in reserved VRAM */
    if (!p->LutBlock)
    {
        p->LutBlock = GSKit_AllocVram (self, 3 * 1024);
        if (!p->LutBlock)
            return GL_FALSE;
    }

    u32 vram = src->Screen ? gs->ScreenBuffer[gs->ActiveBuffer & 1] : t->Vram;
    int sx1 = sx + width, sy1 = sy + height;
    if (sx < 0)
        sx = 0;
    if (sy < 0)
        sy = 0;
    if (sx1 > t->Width)
        sx1 = t->Width;
    if (sy1 > t->Height)
        sy1 = t->Height;
    if (sx >= sx1 || sy >= sy1)
        return GL_TRUE;
    int ox = dx - sx, oy = dy - sy;
    GSKit_InitLutPages ();

    /** upload the CLUTs (PSMT8 CLUTs swap entries 8-15 and 16-23 of each
     *  group of 32) */
    for (int ch = 0; ch < 3; ch++)
    {
        u32 cbp = p->LutBlock->Start + ch * 1024;
        u64 *d = GSKit_PacketSafe (gs, 4);
        *d++ = GIF_TAG_AD (4);
        *d++ = GIF_AD;
        *d++ = GS_SETREG_BITBLTBUF (0, 0, 0, cbp / 256, 1, GS_PSM_CT32);
        *d++ = GS_BITBLTBUF;
        *d++ = GS_SETREG_TRXPOS (0, 0, 0, 0, 0);
        *d++ = GS_TRXPOS;
        *d++ = GS_SETREG_TRXREG (16, 16);
        *d++ = GS_TRXREG;
        *d++ = GS_SETREG_TRXDIR (0);
        *d++ = GS_TRXDIR;

        d = GSKit_PacketSafe (gs, 64);
        *d++ = GIF_TAG (64, 1, 0, 0, GSKIT_GIF_FLG_IMAGE, 0);
        *d++ = 0;
        u32 *clut = (u32 *)d;
        for (int i = 0; i < 256; i++)
            clut[(i & ~0x18) | ((i & 0x08) << 1) | ((i & 0x10) >> 1)]
                = luts[ch][i];
    }

    u64 *d = GSKit_PacketSafe (gs, 6);
    *d++ = GIF_TAG_AD (6);
    *d++ = GIF_AD;
    *d++ = 0;
    *d++ = GS_TEXFLUSH;
    *d++ = GS_SETREG_TEX1 (0, 0, 0, 0, 0, 0, 0); /** nearest */
    *d++ = GS_TEX1_1 + gs->PrimContext;
    *d++ = 0; /** repeat */
    *d++ = GS_CLAMP_1 + gs->PrimContext;
    *d++ = GS_SETREG_ALPHA (0, 2, 2, 1, 0x80); /** Cs + Cd */
    *d++ = GS_ALPHA_1 + gs->PrimContext;
    *d++ = GS_SETREG_RGBAQ (0x80, 0x80, 0x80, 0x80, 0);
    *d++ = GS_RGBAQ;
    *d++ = 0;
    *d++ = 0x7f; /** NOP */

    for (int ch = 0; ch < 3; ch++)
    {
        u32 cbp = p->LutBlock->Start + ch * 1024;
        /** page by page: the T8 texture starts at the page, XYOFFSET puts
         *  the page sprites at the destination */
        for (int ty = sy & ~31; ty < sy1; ty += 32)
            for (int tx = sx & ~63; tx < sx1; tx += 64)
            {
                int x0 = sx > tx ? sx - tx : 0, y0 = sy > ty ? sy - ty : 0;
                int x1 = sx1 - tx > 64 ? 64 : sx1 - tx;
                int y1 = sy1 - ty > 32 ? 32 : sy1 - ty;
                u32 tbp = vram / 256 + ((ty / 32) * t->TBW + tx / 64) * 32;

                d = GSKit_PacketSafe (gs, 3);
                *d++ = GIF_TAG_AD (3);
                *d++ = GIF_AD;
                *d++ = GS_SETREG_TEX0 (tbp, t->TBW * 2, GS_PSM_T8, 7, 6, 1,
                                       1 /** decal */, cbp / 256,
                                       GS_PSM_CT32, 0, 0,
                                       GS_CLUT_STOREMODE_LOAD);
                *d++ = GS_TEX0_1 + gs->PrimContext;
                *d++ = GS_SETREG_XYOFFSET ((GSKIT_LUT_ORIGIN - ox - tx) << 4,
                                           (GSKIT_LUT_ORIGIN - oy - ty) << 4);
                *d++ = GS_XYOFFSET_1 + gs->PrimContext;
                *d++ = GS_SETREG_PRIM (GS_PRIM_PRIM_SPRITE, 0, 1, 0,
                                       ch > 0, 0, 1, gs->PrimContext, 0);
                *d++ = GS_PRIM;

                if (y0 != 0 || y1 != 32)
                {
                    GSKit_LutPartial (gs, ch, x0, y0, x1, y1);
                    continue;
                }
                /** full 8 pixel columns from the page sprites */
                int c0 = (x0 + 7) >> 3, c1 = x1 >> 3;
                if (c0 >= c1)
                {
                    GSKit_LutPartial (gs, ch, x0, 0, x1, 32);
                    continue;
                }
                GSKit_LutPartial (gs, ch, x0, 0, c0 * 8, 32);
                int first = GSKit_LutColumn[ch][c0];
                int n = GSKit_LutColumn[ch][c1] - first;
                GSKit_LutRef (gs, &GSKit_LutPage[ch][first * 4], n);
                GSKit_LutPartial (gs, ch, c1 * 8, 0, x1, 32);
            }
    }

    d = GSKit_PacketSafe (gs, 1);
    *d++ = GIF_TAG_AD (1);
    *d++ = GIF_AD;
    *d++ = GS_SETREG_XYOFFSET (gs->OffsetX, gs->OffsetY);
    *d++ = GS_XYOFFSET_1 + gs->PrimContext;

    /** the cached texture and blending registers were changed */
    p->Tex0 = p->Tex1 = p->Clamp = 0;
    p->Tex0Texture = NULL;
    gs->PrimAlpha = ~0ull;
    return GL_TRUE;
}

/** Copies the pixels [x, x + width) x [y, y + height) (rows from the top of
 *  the GS buffer) of a render target or screen texture, or of the buffer
 *  drawn into when texture is NULL, to rgba (RGBA8, rows top-down).
 *  Waits for the drawing queued so far. Whole rows of the buffer are read
 *  with libdebug's ps2_screenshot (GS -> EE transfer through VIF1) */
static GLboolean
GSKit_ReadBuffer (PS2GL_Renderer *self, PS2GL_ImplTexture *texture, int x,
                  int y, int width, int height, GLubyte *rgba)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSGLOBAL *gs = p->Gs;
    if (!texture)
        texture = p->RenderTarget;
    if (texture && texture->Screen)
        texture = NULL; /** the screen being drawn */
    if (texture && !texture->Block)
        return GL_FALSE; /** not in VRAM */
    u32 vram = texture ? texture->Gs.Vram
                       : gs->ScreenBuffer[gs->ActiveBuffer & 1];
    int psm = texture ? texture->Gs.PSM : gs->PSM;
    int bufWidth = texture ? texture->Gs.TBW * 64 : (p->RenderTarget ? p->ScreenWidth : gs->Width);
    int bufHeight = texture ? texture->Gs.Height : (p->RenderTarget ? p->ScreenHeight : gs->Height);
    if (!texture)
        bufWidth = (bufWidth + 63) & ~63;

    int bpp = psm == GS_PSM_CT32 ? 4 : psm == GS_PSM_CT24 ? 3
              : psm == GS_PSM_CT16 || psm == GS_PSM_CT16S ? 2 : 0;
    if (!bpp || x < 0 || y < 0 || x + width > bufWidth
        || y + height > bufHeight)
        return GL_FALSE;
    if (width == 0 || height == 0)
        return GL_TRUE;

    /** the frame must be drawn up to here (an empty queue sends nothing,
     *  no FINISH to wait for) */
    if (gs->CurQueue->tag_size)
    {
        gsKit_queue_exec (gs);
        gsKit_finish ();
    }
    dmaKit_wait_fast ();

    /** rows per transfer: one DMA of at most 0xFFFF qwords */
    int rowBytes = bufWidth * bpp;
    int rows = (0xFFFF * 16) / rowBytes;
    if (rows > height)
        rows = height;
    while ((rowBytes * rows) & 15)
        rows--;
    u8 *buffer = memalign (64, rowBytes * rows);
    if (!buffer)
        return GL_FALSE;

    for (int row = 0; row < height;)
    {
        int n = height - row < rows ? height - row : rows;
        /** a last chunk whose size is not whole qwords reads more rows */
        int read = n;
        while ((rowBytes * read) & 15)
            read++;
        int ry = y + row;
        if (ry + read > bufHeight)
            ry = bufHeight - read;
        ps2_screenshot (buffer, vram / 256, 0, ry, bufWidth, read,
                        psm == GS_PSM_CT32 ? 0 : psm == GS_PSM_CT24 ? 1 : 2);

        for (int r = 0; r < n; r++)
        {
            const u8 *src = buffer + (y + row + r - ry) * rowBytes + x * bpp;
            GLubyte *dst = rgba + ((row + r) * width) * 4;
            for (int i = 0; i < width; i++, dst += 4)
            {
                if (bpp == 2)
                {
                    u32 c = src[i * 2] | src[i * 2 + 1] << 8;
                    dst[0] = (c & 31) << 3 | (c & 31) >> 2;
                    dst[1] = (c >> 5 & 31) << 3 | (c >> 5 & 31) >> 2;
                    dst[2] = (c >> 10 & 31) << 3 | (c >> 10 & 31) >> 2;
                    dst[3] = c & 0x8000 ? 255 : 0;
                    continue;
                }
                const u8 *c = src + i * bpp;
                dst[0] = c[0];
                dst[1] = c[1];
                dst[2] = c[2];
                /** alpha 0x80 = 1.0 in the GS */
                dst[3] = bpp == 3 ? 255 : c[3] >= 0x80 ? 255 : c[3] * 2;
            }
        }
        row += n;
    }
    free (buffer);

    /** ps2_screenshot clears the FINISH flag that gsKit waits for before
     *  sending the next queue: set it again */
    u64 *d = (u64 *)gs->dma_misc;
    d[0] = GIF_TAG (1, 1, 0, 0, GSKIT_GIF_FLG_PACKED, 1);
    d[1] = GIF_AD;
    d[2] = 0;
    d[3] = GS_FINISH;
    dmaKit_wait_fast ();
    dmaKit_send_ucab (DMA_CHANNEL_GIF, d, 2);
    dmaKit_wait_fast ();
    gsKit_finish ();
    return GL_TRUE;
}

static GLboolean
GSKit_ReadPixels (PS2GL_Renderer *self, int x, int y, int width, int height,
                  GLubyte *rgba)
{
    return GSKit_ReadBuffer (self, NULL, x, y, width, height, rgba);
}

static GLboolean
GSKit_ReadTexturePixels (PS2GL_Renderer *self, PS2GL_ImplTexture *texture,
                         GLubyte *rgba)
{
    if (!texture->Block && !texture->Screen)
        return GL_FALSE;
    int w = texture->Screen ? self->GetWidth (self) : texture->Gs.Width;
    int h = texture->Screen ? self->GetHeight (self) : texture->Gs.Height;
    return GSKit_ReadBuffer (self, texture, 0, 0, w, h, rgba);
}

static GLboolean
GSKit_MakeScreenTexture (PS2GL_Renderer *self, PS2GL_ImplTexture *texture,
                         int *width, int *height)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSGLOBAL *gs = p->Gs;
    GSTEXTURE *t = &texture->Gs;

    if (texture->Block)
        return GL_FALSE;

    gsKit_TexManager_free (gs, t);
    free (t->Mem);
    t->Mem = NULL;

    t->Width = GSKit_ScreenWidth (p);
    t->Height = GSKit_ScreenHeight (p);
    t->PSM = gs->PSM;
    t->TBW = t->Width / 64;
    t->Vram = gs->ScreenBuffer[gs->ActiveBuffer & 1];
    texture->TW = GSKit_Log2 (t->Width);
    texture->TH = GSKit_Log2 (t->Height);
    texture->UMax = t->Width * 16 > 0x3FFF ? 0x3FFF : t->Width * 16 - 1;
    texture->VMax = t->Height * 16 > 0x3FFF ? 0x3FFF : t->Height * 16 - 1;
    texture->Screen = GL_TRUE;

    if (p->BoundTexture == texture)
        p->BoundTexture = NULL;
    p->Tex0Texture = NULL;

    *width = t->Width;
    *height = t->Height;
    return GL_TRUE;
}

static void
GSKit_SetRenderTarget (PS2GL_Renderer *self, PS2GL_ImplTexture *texture)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSGLOBAL *gs = p->Gs;

    if (p->RenderTarget == texture || (texture && !texture->Block))
        return;

    if (!p->RenderTarget)
    {
        p->ScreenWidth = gs->Width;
        p->ScreenHeight = gs->Height;
    }

    int zmsk = p->ZMask > 0;
    u64 frame, zbuf;

    GLboolean bits16 = texture && texture->Gs.PSM == GS_PSM_CT16;

    if (texture)
    {
        gs->Width = texture->Gs.Width;
        gs->Height = texture->Gs.Height;
        frame = GS_SETREG_FRAME_1 (texture->Gs.Vram / GSKIT_VRAM_PAGE,
                                   texture->Gs.TBW, texture->Gs.PSM, 0);
        zbuf = GS_SETREG_ZBUF_1 (texture->ZVram / GSKIT_VRAM_PAGE,
                                 bits16 ? GS_PSMZ_16 : gs->PSMZ, zmsk);
    }
    else
    {
        gs->Width = p->ScreenWidth;
        gs->Height = p->ScreenHeight;
        frame = GS_SETREG_FRAME_1 (
            gs->ScreenBuffer[gs->ActiveBuffer & 1] / GSKIT_VRAM_PAGE,
            gs->Width / 64, gs->PSM, 0);
        zbuf = GS_SETREG_ZBUF_1 (gs->ZBuffer / GSKIT_VRAM_PAGE, gs->PSMZ,
                                 zmsk);
    }
    p->RenderTarget = texture;
    p->ZMax = bits16 ? 0xFFFF : p->ScreenZMax;

    u64 *d = GSKit_Packet (gs, 5);
    *d++ = GIF_TAG_AD (5);
    *d++ = GIF_AD;
    /** dithering hides the banding of 16 bit targets */
    *d++ = bits16;
    *d++ = GS_DTHE;
    *d++ = frame;
    *d++ = GS_FRAME_1 + gs->PrimContext;
    *d++ = zbuf;
    *d++ = GS_ZBUF_1 + gs->PrimContext;
    *d++ = GS_SETREG_SCISSOR (0, gs->Width - 1, 0, gs->Height - 1);
    *d++ = GS_SCISSOR_1 + gs->PrimContext;
    /** the texture just drawn into may be read next */
    *d++ = 0;
    *d++ = GS_TEXFLUSH;
}

/** Z buffer of the current render target (screen or texture) */
static u32
GSKit_CurrentZBuffer (PS2GL_RendererPlatform *p)
{
    return p->RenderTarget ? p->RenderTarget->ZVram : p->Gs->ZBuffer;
}

/** Z buffer format of the current render target */
static int
GSKit_CurrentZPSM (PS2GL_RendererPlatform *p)
{
    return p->RenderTarget && p->RenderTarget->Gs.PSM == GS_PSM_CT16
               ? GS_PSMZ_16
               : p->Gs->PSMZ;
}

static void
GSKit_UpdateZBuffer (PS2GL_Renderer *self)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSKit_SetZMask (self, !(p->DepthTest && p->DepthWrite));
}

static void
GSKit_SetZMask (PS2GL_Renderer *self, int zmsk)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSGLOBAL *gs = p->Gs;

    if (zmsk == p->ZMask)
        return;
    p->ZMask = zmsk;

    u64 *d = GSKit_Packet (gs, 1);
    *d++ = GIF_TAG_AD (1);
    *d++ = GIF_AD;
    *d++ = GS_SETREG_ZBUF_1 (GSKit_CurrentZBuffer (p) / GSKIT_VRAM_PAGE,
                             GSKit_CurrentZPSM (p), zmsk);
    *d++ = GS_ZBUF_1 + gs->PrimContext;
}

static void
GSKit_DeInit (PS2GL_Renderer *self)
{
    GSKit_FreePendingTextures (self);
    gsKit_deinit_global (self->Platform->Gs);
    free (self->Platform);
    free (self);
}

/**
 * In CSM1 the 256 entries of a T8 CLUT are stored in blocks of 8 where the
 * 2nd and 3rd block of every 32 entries are swapped (bits 3 and 4 of the
 * index). The 16 entries of a T4 CLUT are stored in order.
 */
static void
GSKit_SetImplTexturePalette (PS2GL_ImplTexture *self, const u32 *colors,
                             int count)
{
    u32 *clut = (u32 *)self->Gs.Clut;
    if (!clut)
        return;

    int max = self->Gs.PSM == GS_PSM_T8 ? 256 : 16;
    for (int i = 0; i < max; i++)
    {
        u32 color = i < count ? colors[i] : 0;
        int pos = i;
        if (self->Gs.PSM == GS_PSM_T8)
            pos = (i & ~0x18) | ((i & 0x08) << 1) | ((i & 0x10) >> 1);
        clut[pos] = color;
    }
}

static void
GSKit_SetImplTextureFilter (PS2GL_ImplTexture *self,
                            PS2GL_TextureFilter filter)
{
    self->Gs.Filter = GSKit_TextureFilterToGsKit (filter);
}

static void
GSKit_SetImplTextureWrap (PS2GL_ImplTexture *self, GLboolean clampS,
                          GLboolean clampT)
{
    self->Clamp = (clampS ? 1 : 0) | (clampT ? 2 : 0);
}

/** Untextured primitives: RGB is used as is (0..255),
 *  alpha 0x80 means fully opaque for the GS blending unit */
/** A color channel in [0, scale]. Converted through int: the EE FPU only
 *  converts to signed integers, a conversion to an unsigned type adds a
 *  compare and a branch (same result, the value is already clamped) */
static inline u64
GSKit_Channel (float c, float scale)
{
    return (u64)(int)(CLAMP01 (c) * scale + 0.5f);
}

static inline u64
GSKit_Color (const PS2GL_Vertex *v)
{
    return GS_SETREG_RGBAQ (GSKit_Channel (v->Color[0], 255.0f),
                            GSKit_Channel (v->Color[1], 255.0f),
                            GSKit_Channel (v->Color[2], 255.0f),
                            GSKit_Channel (v->Color[3], 128.0f), 0);
}

/** Textured primitives use MODULATE: out = texel * color / 128,
 *  so 0x80 is the neutral (1.0) value for every channel */
static inline u64
GSKit_TexColor (const PS2GL_Vertex *v)
{
    return GS_SETREG_RGBAQ (GSKit_Channel (v->Color[0], 128.0f),
                            GSKit_Channel (v->Color[1], 128.0f),
                            GSKit_Channel (v->Color[2], 128.0f),
                            GSKit_Channel (v->Color[3], 128.0f), 0);
}

/** GSKit_TexColor of the last sprite: text and sprites in a row mostly
 *  share their color */
static inline u64
GSKit_TexColorCached (PS2GL_RendererPlatform *p, const PS2GL_Vertex *v)
{
    const u32 *c = (const u32 *)v->Color;
    if (c[0] != p->SpriteColor[0] || c[1] != p->SpriteColor[1]
        || c[2] != p->SpriteColor[2] || c[3] != p->SpriteColor[3])
    {
        for (int k = 0; k < 4; k++)
            p->SpriteColor[k] = c[k];
        p->SpriteRGBAQ = GSKit_TexColor (v);
    }
    return p->SpriteRGBAQ;
}

/** Converts a window space depth in [0, 1] into an inverted GS Z value
 *  (near => biggest Z), see GSKit_SetDepthFunc */
static inline int
GSKit_DepthToZ (PS2GL_Renderer *self, float depth)
{
    return (int)((1.0f - CLAMP01 (depth)) * (float)(int)self->Platform->ZMax);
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

/**
 * Primitives are written straight into the gsKit drawing queue as GIF
 * packets: a REGLIST tag followed by the PRIM and vertex registers. The texture registers are only sent when they
 * change, instead of with every primitive.
 */

/** GIF tag REGLIST with NLOOP 1 and EOP. The PRIM field of the tag is
 *  ignored in REGLIST mode, PRIM is the first register of the list.
 *  (gsKit GIF_TAG ends with a ';', it can't be used in an expression) */
#define GSKIT_GIF_TAG_REGLIST(nreg)                                            \
    (1ull | 1ull << 15 | (u64)GSKIT_GIF_FLG_REGLIST << 58 | (u64)(nreg) << 60)

/** REGLIST register descriptors */
#define R_PRIM ((u64)GS_PRIM)
#define R_RGBAQ ((u64)GS_RGBAQ)
#define R_UV ((u64)GS_UV)
#define R_XYZ2 ((u64)GS_XYZ2)
#define R_NOP ((u64)GIF_NOP)

/** Bytes of drawing sent to the GS at once: the GS draws them while the EE
 *  writes the next ones in the other gsKit queue buffer, instead of starting
 *  once the whole frame is written (EE and GS time then overlap) */
#ifndef GSKIT_KICK_BYTES
#define GSKIT_KICK_BYTES (32 * 1024)
#endif

static void __attribute__ ((noinline)) GSKit_Kick (GSGLOBAL *gs)
{
    gsKit_queue_exec (gs);
}

/** Reserves a packet of qwords data qwords plus its GIF tag. A packet of 0
 *  qwords is followed by data of the caller (no kick in between) */
static inline u64 *
GSKit_Packet (GSGLOBAL *gs, int qwords)
{
    GSQUEUE *q = gs->CurQueue;
    /** the previous primitive is complete: a good place to send the queue */
    if (qwords && (u8 *)q->pool_cur - (u8 *)q->pool[q->dbuf] >= GSKIT_KICK_BYTES)
        GSKit_Kick (gs);
    /** GIF_AD packets are never merged by gsKit, the caller writes the
     *  whole GIF tag in the first qword */
    return gsKit_heap_alloc (gs, qwords, qwords * 16, GIF_AD);
}

/** OpenGL samples pixels at their center (x + 0.5), the GS at their top-left
 *  corner: moving the geometry by half a pixel (8 in 12.4 fixed point)
 *  makes both the covered pixels and the interpolated texture coordinates
 *  match OpenGL (a 1:1 sprite then shows texel x at pixel x) */
#define GSKIT_PIXEL_CENTER 8

static inline u64
GSKit_XYZ (PS2GL_Renderer *self, const PS2GL_Vertex *v)
{
    GSGLOBAL *gs = self->Platform->Gs;
    return GS_SETREG_XYZ2 (
        gsKit_float_to_int_x (gs, v->Coords[0]) - GSKIT_PIXEL_CENTER,
        gsKit_float_to_int_y (gs, v->Coords[1]) - GSKIT_PIXEL_CENTER,
                           GSKit_DepthToZ (self, v->Coords[2]));
}

static inline int
GSKit_UV (float t, float size, int max)
{
    int i = (int)(t * size * 16.0f);
    return i < 0 ? 0 : (i > max ? max : i);
}

static inline u64
GSKit_TexUV (const PS2GL_ImplTexture *texture, const PS2GL_Vertex *v)
{
    return GS_SETREG_UV (
        GSKit_UV (v->TexCoords[0], (float)(int)texture->Gs.Width, texture->UMax),
        GSKit_UV (v->TexCoords[1], (float)(int)texture->Gs.Height, texture->VMax));
}

static inline u64
GSKit_Prim (GSGLOBAL *gs, int prim, int gouraud, int textured)
{
    return GS_SETREG_PRIM (prim, gouraud, textured, gs->PrimFogEnable,
                           gs->PrimAlphaEnable, gs->PrimAAEnable, 1,
                           gs->PrimContext, 0);
}

/** Makes the texture resident in VRAM and selects it */
PS2GL_HOT static void
GSKit_UseTexture (PS2GL_Renderer *self, PS2GL_ImplTexture *texture)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSGLOBAL *gs = p->Gs;

    if (p->BoundTexture != texture)
    {
        /** uploads the texture to VRAM when it is not there (render
         *  targets always are), the screen alternates between 2 buffers */
        if (texture->Screen)
            texture->Gs.Vram = gs->ScreenBuffer[gs->ActiveBuffer & 1];
        else if (!texture->Block)
            gsKit_TexManager_bind (gs, &texture->Gs);
        p->BoundTexture = texture;
    }

    GSTEXTURE *t = &texture->Gs;

    /** nothing changed since the last primitive */
    if (p->Tex0 && p->Tex0Texture == texture && p->Tex0Vram == t->Vram
        && p->Tex0VramClut == t->VramClut
        && p->Tex0Alpha == gs->PrimAlphaEnable && p->Tex0Filter == t->Filter
        && p->Tex0Clamp == texture->Clamp)
        return;
    p->Tex0Texture = texture;
    p->Tex0Vram = t->Vram;
    p->Tex0VramClut = t->VramClut;
    p->Tex0Alpha = gs->PrimAlphaEnable;
    p->Tex0Filter = t->Filter;
    p->Tex0Clamp = texture->Clamp;

    /** paletted textures load their CLUT into the GS CLUT buffer when
     *  TEX0 is written */
    u64 tex0
        = t->Clut ? GS_SETREG_TEX0 (t->Vram / 256, t->TBW, t->PSM, texture->TW,
                                    texture->TH, gs->PrimAlphaEnable, 0,
                                    t->VramClut / 256, t->ClutPSM,
                                    t->ClutStorageMode, 0,
                                    GS_CLUT_STOREMODE_LOAD)
                  : GS_SETREG_TEX0 (t->Vram / 256, t->TBW, t->PSM, texture->TW,
                                    texture->TH, gs->PrimAlphaEnable, 0, 0, 0,
                                    0, 0, GS_CLUT_STOREMODE_NOLOAD);
    u64 tex1 = GS_SETREG_TEX1 (0, 0, t->Filter, t->Filter, 0, 0, 0);
    /** REPEAT is 0, REGION_CLAMP (2) keeps U/V inside the image. The GS
     *  repeats at 2^TW texels: an image of another size is clamped instead
     *  (the UV of the EE path is clamped anyway, the STQ of the VU1 path
     *  would show what is after the image) */
    GLboolean clampU = (texture->Clamp & 1) || (int)t->Width != 1 << texture->TW;
    GLboolean clampV = (texture->Clamp & 2) || (int)t->Height != 1 << texture->TH;
    u64 clamp = GS_SETREG_CLAMP (clampU ? 2 : 0, clampV ? 2 : 0, 0,
                                 t->Width - 1, 0, t->Height - 1);

    if (tex0 == p->Tex0 && tex1 == p->Tex1 && clamp == p->Clamp)
        return;

    u64 *d = GSKit_Packet (gs, 3);
    *d++ = GIF_TAG_AD (3);
    *d++ = GIF_AD;
    *d++ = tex0;
    *d++ = GS_TEX0_1 + gs->PrimContext;
    *d++ = tex1;
    *d++ = GS_TEX1_1 + gs->PrimContext;
    *d++ = clamp;
    *d++ = GS_CLAMP_1 + gs->PrimContext;

    p->Tex0 = tex0;
    p->Tex1 = tex1;
    p->Clamp = clamp;
}

PS2GL_HOT static void
GSKit_DrawSprite (PS2GL_Renderer *self, PS2GL_Vertex *a, PS2GL_Vertex *b,
                  PS2GL_ImplTexture *texture)
{
    GSGLOBAL *gs = self->Platform->Gs;

    if (!texture)
    {
        u64 *d = GSKit_Packet (gs, 2);
        *d++ = GSKIT_GIF_TAG_REGLIST (4);
        *d++ = R_PRIM | R_RGBAQ << 4 | R_XYZ2 << 8 | R_XYZ2 << 12;
        *d++ = GSKit_Prim (gs, GS_PRIM_PRIM_SPRITE, 0, 0);
        *d++ = GSKit_Color (b);
        *d++ = GSKit_XYZ (self, a);
        *d++ = GSKit_XYZ (self, b);
        return;
    }

    GSKit_UseTexture (self, texture);

    u64 *d = GSKit_Packet (gs, 3);
    *d++ = GSKIT_GIF_TAG_REGLIST (6);
    *d++ = R_PRIM | R_RGBAQ << 4 | R_UV << 8 | R_XYZ2 << 12 | R_UV << 16
           | R_XYZ2 << 20;
    *d++ = GSKit_Prim (gs, GS_PRIM_PRIM_SPRITE, 0, 1);
    *d++ = GSKit_TexColorCached (self->Platform, b);
    *d++ = GSKit_TexUV (texture, a);
    *d++ = GSKit_XYZ (self, a);
    *d++ = GSKit_TexUV (texture, b);
    *d++ = GSKit_XYZ (self, b);
}

PS2GL_HOT static void
GSKit_DrawFilledTriangle (PS2GL_Renderer *self, GLenum shadeModel,
                          PS2GL_Vertex *a, PS2GL_Vertex *b, PS2GL_Vertex *c)
{
    GSGLOBAL *gs = self->Platform->Gs;
    /** OpenGL uses the last vertex as the provoking vertex */
    u64 cc = GSKit_Color (c);
    GLboolean flat = shadeModel == GL_FLAT;

    /** 7 registers + 1 padding */
    u64 *d = GSKit_Packet (gs, 4);
    *d++ = GSKIT_GIF_TAG_REGLIST (8);
    *d++ = R_PRIM | R_RGBAQ << 4 | R_XYZ2 << 8 | R_RGBAQ << 12
           | R_XYZ2 << 16 | R_RGBAQ << 20 | R_XYZ2 << 24 | R_NOP << 28;
    *d++ = GSKit_Prim (gs, GS_PRIM_PRIM_TRIANGLE, !flat, 0);
    *d++ = flat ? cc : GSKit_Color (a);
    *d++ = GSKit_XYZ (self, a);
    *d++ = flat ? cc : GSKit_Color (b);
    *d++ = GSKit_XYZ (self, b);
    *d++ = cc;
    *d++ = GSKit_XYZ (self, c);
    *d++ = 0;
}

PS2GL_HOT static void
GSKit_DrawFilledTexturedTriangle (PS2GL_Renderer *self, GLenum shadeModel,
                                  PS2GL_Vertex *a, PS2GL_Vertex *b,
                                  PS2GL_Vertex *c, PS2GL_ImplTexture *texture)
{
    GSGLOBAL *gs = self->Platform->Gs;

    GSKit_UseTexture (self, texture);

    u64 cc = GSKit_TexColor (c);
    GLboolean flat = shadeModel == GL_FLAT;

    /** 10 registers */
    u64 *d = GSKit_Packet (gs, 5);
    *d++ = GSKIT_GIF_TAG_REGLIST (10);
    *d++ = R_PRIM | R_RGBAQ << 4 | R_UV << 8 | R_XYZ2 << 12 | R_RGBAQ << 16
           | R_UV << 20 | R_XYZ2 << 24 | R_RGBAQ << 28 | R_UV << 32
           | R_XYZ2 << 36;
    *d++ = GSKit_Prim (gs, GS_PRIM_PRIM_TRIANGLE, !flat, 1);
    *d++ = flat ? cc : GSKit_TexColor (a);
    *d++ = GSKit_TexUV (texture, a);
    *d++ = GSKit_XYZ (self, a);
    *d++ = flat ? cc : GSKit_TexColor (b);
    *d++ = GSKit_TexUV (texture, b);
    *d++ = GSKit_XYZ (self, b);
    *d++ = cc;
    *d++ = GSKit_TexUV (texture, c);
    *d++ = GSKit_XYZ (self, c);
}

#if defined(GSKIT_QUEUE_VIF1) && defined(PS2GL_VU1)

/**
 * VU1 path (src/vu1_draw.vsm): the gsKit queue goes through VIF1, so the
 * VU1 batches are in the same DMA chain as the rest of the drawing and reach
 * the GS in order. A batch is a single DMA tag: UNPACK of the header + the
 * vertices into one of the two VU1 buffers, then MSCAL. The EE only copies
 * the vertices (3 qwords each).
 */
extern u32 PS2GL_VU1Draw_CodeStart[], PS2GL_VU1Draw_CodeEnd[];

#define VU1_BUFFER_QWORDS 512
#define VU1_HEADER_QWORDS 11
#define VIF_STCYCL(cl, wl) (0x01000000u | (wl) << 8 | (cl))
#define VIF_UNPACK_V4_32(num, addr) (0x6C000000u | ((num) & 0xFF) << 16 | (addr))
#define VIF_MSCAL(addr) (0x14000000u | (addr))
#define VIF_MPG(num, addr) (0x4A000000u | ((num) & 0xFF) << 16 | (addr))

/** n quadwords with lq/sq (the 128 bit C copies become ld/sd pairs) */
static inline void
GSKit_CopyQwords (void *dst, const void *src, int n)
{
    u8 *d = dst;
    const u8 *s = src;
    for (; n >= 3; n -= 3, d += 48, s += 48)
        __asm__ volatile ("lq      $8, 0(%1)\n"
                          "lq      $9, 16(%1)\n"
                          "lq      $10, 32(%1)\n"
                          "sq      $8, 0(%0)\n"
                          "sq      $9, 16(%0)\n"
                          "sq      $10, 32(%0)\n"
                          :
                          : "r"(d), "r"(s)
                          : "$8", "$9", "$10", "memory");
    for (; n > 0; n--, d += 16, s += 16)
        __asm__ volatile ("lq      $8, 0(%1)\n"
                          "sq      $8, 0(%0)\n"
                          :
                          : "r"(d), "r"(s)
                          : "$8", "memory");
}

/** The header of a batch (see src/vu1_draw.vsm): colorScale multiplies the
 *  color scale (1 / 255 when the colors are integers) */
static void
GSKit_VU1Header (PS2GL_Renderer *self, float *h,
                 const PS2GL_TransformParams *params, int outVertices,
                 int prims, float colorScale)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSGLOBAL *gs = p->Gs;
    PS2GL_ImplTexture *texture = params->Texture;
    const float *mvp = params->MVP;
    for (int i = 0; i < 16; i++)
        h[i] = mvp[i];

    float zmax = (float)(int)p->ZMax;
    /** x/y in 1/16 pixels moved by half a pixel (GSKit_XYZ), Z as in
     *  GSKit_DepthToZ: (1 - depth) * ZMax */
    h[16] = params->ScaleX * 16.0f;
    h[17] = params->ScaleY * 16.0f;
    h[18] = -0.5f * zmax;
    h[19] = 0.0f;
    h[20] = params->OffsetX * 16.0f
            + (float)(gs->OffsetX - GSKIT_PIXEL_CENTER);
    h[21] = params->OffsetY * 16.0f
            + (float)(gs->OffsetY - GSKIT_PIXEL_CENTER);
    h[22] = 0.5f * zmax;
    h[23] = 0.0f;

    /** GSKit_Color / GSKit_TexColor */
    float rgb = texture ? 128.0f : 255.0f;
    h[24] = h[25] = h[26] = rgb * colorScale;
    h[27] = 128.0f * colorScale;

    /** STQ: the GS multiplies S/Q by 2^TW, the image is Width texels */
    h[28] = texture ? (float)(int)texture->Gs.Width / (float)(1 << texture->TW)
                    : 0.0f;
    h[29] = texture
                ? (float)(int)texture->Gs.Height / (float)(1 << texture->TH)
                : 0.0f;
    h[30] = -params->Cull * 1e20f;
    h[31] = 32768.0f;

    u64 prim = GS_SETREG_PRIM (GS_PRIM_PRIM_TRIANGLE,
                               params->ShadeModel != GL_FLAT, texture != NULL,
                               gs->PrimFogEnable, gs->PrimAlphaEnable,
                               gs->PrimAAEnable, 0, gs->PrimContext, 0);
    u64 *tag = (u64 *)(h + 32);
    tag[0] = (u64)outVertices | 1ull << 15 | 1ull << 46 | prim << 47
             | (u64)GSKIT_GIF_FLG_PACKED << 58 | 3ull << 60;
    tag[1] = (u64)GS_ST | (u64)GS_RGBAQ << 4 | (u64)GS_XYZ2 << 8;

    h[36] = h[37] = h[38] = h[39] = 0.5f;

    u32 *n = (u32 *)(h + 40);
    n[0] = prims;
    n[1] = n[2] = n[3] = 0;
}

static GLboolean
GSKit_DrawTransformed (PS2GL_Renderer *self, GLenum mode, const PS2GL_Vertex *v,
                       int count, const PS2GL_TransformParams *params)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSGLOBAL *gs = p->Gs;
    GLboolean quads = mode == GL_QUADS;

    if (!p->VU1 || count <= 0 || count > PS2GL_TRANSFORMED_MAX_VERTICES
        || (mode != GL_TRIANGLES && !quads))
        return GL_FALSE;

    PS2GL_ImplTexture *texture = params->Texture;
    if (texture)
        GSKit_UseTexture (self, texture);

    int prims = quads ? count / 4 : count / 3;
    int outVertices = quads ? prims * 6 : prims * 3;
    int dataq = VU1_HEADER_QWORDS + 3 * count;

    /** like GSKit_Packet: the previous primitive is complete */
    GSQUEUE *q = gs->CurQueue;
    if ((u8 *)q->pool_cur - (u8 *)q->pool[q->dbuf] >= GSKIT_KICK_BYTES)
        GSKit_Kick (gs);

    /** DMA tag + data + MSCAL */
    u64 *d = gsKit_heap_alloc_dma (gs, dataq + 2, (dataq + 2) * 16);
    /** the GIF data after the batch waits for its XGKICK (VIF FLUSH) */
    q->tag_flush = 1;
    int buffer = p->VU1Buffer;
    p->VU1Buffer ^= 1;

    d[0] = DMA_TAG (dataq + 1, 0, DMA_CNT, 0, 0, 0);
    d[1] = VIF_STCYCL (1, 1)
           | (u64)VIF_UNPACK_V4_32 (dataq, buffer * VU1_BUFFER_QWORDS) << 32;

    /** built in cached memory, the queue is uncached: copied as qwords */
    float h[VU1_HEADER_QWORDS * 4] __attribute__ ((aligned (16)));
    GSKit_VU1Header (self, h, params, outVertices, prims, 1.0f);

    u8 *dst = (u8 *)(d + 2);
    GSKit_CopyQwords (dst, h, VU1_HEADER_QWORDS);
    dst += VU1_HEADER_QWORDS * 16;
    GSKit_CopyQwords (dst, v, 3 * count);

    u32 *call = (u32 *)(dst + 3 * count * 16);
    call[0] = VIF_MSCAL ((quads ? 4 : 0) + 2 * buffer);
    call[1] = call[2] = call[3] = 0;
    return GL_TRUE;
}

#define VIF_UNPACK_V3_32(num, addr) (0x68000000u | ((num) & 0xFF) << 16 | (addr))
/** unsigned bytes, as integers 0-255 */
#define VIF_UNPACK_V4_8U(num, addr)                                            \
    (0x6E000000u | ((num) & 0xFF) << 16 | 0x4000u | (addr))
#define VIF_NOP 0u

/**
 * Compact triangles of a display list: the vertex arrays aren't copied, the
 * DMA reads them where they are (REF tags). VIF1 spreads them in the VU1
 * buffer (STCYCL 2, 1: a qword written, one skipped): the positions in the
 * first qword of every vertex, the colors in the second one.
 */
static GLboolean
GSKit_DrawCompact (PS2GL_Renderer *self, const PS2GL_CompactVertices *v,
                   const PS2GL_TransformParams *params)
{
    PS2GL_RendererPlatform *p = self->Platform;
    GSGLOBAL *gs = p->Gs;
    int count = v->Count;

    if (!p->VU1 || count <= 0 || count > PS2GL_COMPACT_MAX_VERTICES
        || count % 3)
        return GL_FALSE;

    PS2GL_ImplTexture *texture = params->Texture;
    if (texture)
        GSKit_UseTexture (self, texture);

    int prims = count / 3;
    int headq = VU1_HEADER_QWORDS + 1;

    GSQUEUE *q = gs->CurQueue;
    if ((u8 *)q->pool_cur - (u8 *)q->pool[q->dbuf] >= GSKIT_KICK_BYTES)
        GSKit_Kick (gs);

    /** CNT tag + header, REF positions, REF colors, CNT tag with MSCAL */
    u64 *d = gsKit_heap_alloc_dma (gs, headq + 4, (headq + 4) * 16);
    q->tag_flush = 1;
    int buffer = p->VU1Buffer;
    p->VU1Buffer ^= 1;
    u32 base = buffer * VU1_BUFFER_QWORDS;

    d[0] = DMA_TAG (headq, 0, DMA_CNT, 0, 0, 0);
    d[1] = VIF_STCYCL (1, 1) | (u64)VIF_UNPACK_V4_32 (headq, base) << 32;

    float h[(VU1_HEADER_QWORDS + 1) * 4] __attribute__ ((aligned (16)));
    GSKit_VU1Header (self, h, params, prims * 3, prims, 1.0f / 255.0f);
    float *st = h + VU1_HEADER_QWORDS * 4;
    st[0] = v->S * h[28];
    st[1] = v->T * h[29];
    st[2] = st[3] = 0.0f;
    GSKit_CopyQwords (d + 2, h, headq);

    u64 *t = d + 2 + 2 * headq;
    t[0] = DMA_TAG ((count * 12 + 15) / 16, 0, DMA_REF, 0,
                    (u32)v->Positions, 0);
    t[1] = VIF_STCYCL (2, 1)
           | (u64)VIF_UNPACK_V3_32 (count, base + headq) << 32;
    t[2] = DMA_TAG ((count * 4 + 15) / 16, 0, DMA_REF, 0, (u32)v->Colors, 0);
    t[3] = VIF_NOP | (u64)VIF_UNPACK_V4_8U (count, base + headq + 1) << 32;
    t[4] = DMA_TAG (0, 0, DMA_CNT, 0, 0, 0);
    t[5] = VIF_MSCAL (8 + 2 * buffer) | (u64)VIF_NOP << 32;
    return GL_TRUE;
}

/** Uploads the microprogram and makes the gsKit queue go through VIF1 */
static void
GSKit_InitVU1 (PS2GL_Renderer *self)
{
    /** an MPG loads up to 256 instructions: a REF tag per 256 */
    static u64 chain[2 * 9] __attribute__ ((aligned (64)));
    u32 instructions
        = (u32)(PS2GL_VU1Draw_CodeEnd - PS2GL_VU1Draw_CodeStart) / 2;

    /** the VU1 micro memory holds 2048 instructions */
    if (instructions > 2048)
        return;

    dmaKit_chan_init (DMA_CHANNEL_VIF1);

    int t = 0;
    for (u32 done = 0; done < instructions; done += 256)
    {
        u32 n = instructions - done < 256 ? instructions - done : 256;
        chain[t++] = DMA_TAG ((n + 1) / 2, 0, DMA_REF, 0,
                              (u32)(PS2GL_VU1Draw_CodeStart + done * 2), 0);
        chain[t++] = (u64)VIF_MPG (n, done) << 32;
    }
    chain[t++] = DMA_TAG (0, 0, DMA_END, 0, 0, 0);
    chain[t++] = 0;
    FlushCache (0);
    dmaKit_send_chain (DMA_CHANNEL_VIF1, chain, 0);
    while (*(volatile u32 *)0x10009000 & 0x100)
        ;

    gsKit_queue_set_vif1 (self->Platform->Gs, 1);
    self->Platform->VU1 = GL_TRUE;
    self->DrawTransformed = GSKit_DrawTransformed;
    self->DrawCompact = GSKit_DrawCompact;
}

#endif

PS2GL_Renderer *
PS2GL_InitGSKitRenderer (void)
{
    PS2GL_Renderer *self = calloc (1, sizeof *self);
    self->Platform = calloc (1, sizeof *self->Platform);

    self->Platform->Gs = gsKit_init_global ();
    gsKit_init_screen (self->Platform->Gs);
    /** the VRAM left after the frame/Z buffers belongs to the textures */
    /** render targets need page aligned VRAM, see GSKit_AllocVram */
    self->Platform->Gs->CurrentPointer
        = (self->Platform->Gs->CurrentPointer + GSKIT_VRAM_PAGE - 1)
          & ~(GSKIT_VRAM_PAGE - 1);
    gsKit_TexManager_init (self->Platform->Gs);
    dmaKit_init (D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC,
                 D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init (DMA_CHANNEL_GIF);

#if defined(GSKIT_QUEUE_VIF1) && defined(PS2GL_VU1)
    GSKit_InitVU1 (self);
#endif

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
    self->Platform->ScreenZMax = self->Platform->ZMax;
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
    self->SetImplTextureWrap = GSKit_SetImplTextureWrap;
    self->SetImplTexturePalette = GSKit_SetImplTexturePalette;

    self->DrawLine = GSKit_DrawLine;
    self->DrawFilledTriangle = GSKit_DrawFilledTriangle;
    self->DrawFilledTexturedTriangle = GSKit_DrawFilledTexturedTriangle;
    self->DrawSprite = GSKit_DrawSprite;
    self->MakeRenderTarget = GSKit_MakeRenderTarget;
    self->SetRenderTarget = GSKit_SetRenderTarget;
    self->MakeScreenTexture = GSKit_MakeScreenTexture;
    self->DrawChannelLut = GSKit_DrawChannelLut;
    self->ReadPixels = GSKit_ReadPixels;
    self->ReadTexturePixels = GSKit_ReadTexturePixels;

    return self;
}
