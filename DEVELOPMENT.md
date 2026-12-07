# ps2-gl development notes

This file is the working log of the ps2-gl work: what is being built, why, how
it works on the GS, what was measured and what comes next. `README.md` is the
user documentation; this file is for whoever continues the work.

## Context

ps2-gl is an OpenGL 1.1 subset for the PlayStation 2, written on top of
[gsKit](https://github.com/ps2dev/gsKit). Its first user is the raylib port
(`PLATFORM_PLAYSTATION2`), which runs raylib's OpenGL 1.1 backend (`GRAPHICS_API_OPENGL_11`)
on it. A game written with raylib for desktop/Android/consoles should build for
the PS2 without PS2-only code, so missing features are added to ps2-gl (or as GL
extensions) and not as PS2 functions in the game API.

Related repositories (organization `ps2br`):

| Repository | Role |
|---|---|
| `ps2-gl` | this library |
| `ps2-gs` | fork of gsKit, drop-in replacement that only adds functions (VRAM reservation) |
| `ps2-raylib` | raylib with `PLATFORM_PLAYSTATION2` and the PS2 samples |
| `ps2-kit` | toolchain / CMake support |

## Architecture

```
GL calls (src/*.c)            state machine: matrices, client arrays, texture objects,
                              framebuffers, clipping, error codes
      |
PS2GL_Renderer (render.h)     function table: draw line/triangle/sprite, textures,
                              render targets, state (blend, depth, alpha test, scissor)
      |
gsKit renderer (render.c)     GIF packets written into the gsKit drawing queue
      |                       (+ VU1 batches, src/vu1_draw.vsm)
gsKit queue -> VIF1 DMA       GIF data through PATH2 (VIF DIRECT), VU1 output
                              through PATH1 (XGKICK), in queue order
```

The renderer table is the only place that talks to the GS. It keeps the host tests
possible: `tests/host` runs the GL state machine against a mock renderer on the PC.

## Work done

### Drawing (raylib requirements)
- All primitives raylib uses: triangles, strips, fans, quads, quad strips,
  polygons, lines, line strips. Blending, depth test/func, alpha test, scissor,
  `glGetIntegerv`/`glGetFloatv`/`glIsEnabled`.
- Clipping in clip space (Sutherland-Hodgman) against the near/far planes and a
  guard band 4x the viewport: geometry crossing the camera is cut instead of
  dropped, and big triangles stay in the GS coordinate range (0..4095). The GS
  scissor clips the rest per pixel.

### Performance
- Primitives go straight into the gsKit queue as GIF packets (no per-vertex
  gsKit calls).
- Axis-aligned screen rectangles (2D sprites, text, rectangles) become one GS
  SPRITE instead of two triangles, with a direct path for 2D quads.
- State serials: the window mapping, MVP matrix and GS state are recomputed or
  resent only when something changed. TEX0/TEX1/CLAMP are cached per texture.
- 3D vertices are transformed on the VU0 in macro mode (matrix product, VCLIP
  clip flags, perspective divide).
- The per-primitive functions are grouped together so they stay in the EE
  instruction cache (8 KB) during a frame.
- **GL_QUADS batching**: raylib (OpenGL 1.1 path) draws every glyph and sprite
  in its own glBegin/glEnd. glEnd leaves 2D quads pending
  (`gl.Draw.PendingQuads`) and the next glBegin(GL_QUADS) with the same texture
  appends to them; `PS2GL_FlushQuads` draws them in one go. Rule: **every GL
  entry point starts with `PS2GL_FLUSH_QUADS ()`** except the vertex attributes
  (glVertex/glColor/glTexCoord/glNormal), glBegin/glEnd, glGetError,
  glBindTexture and glEnable/glDisable(GL_TEXTURE_2D): raylib switches texturing
  off and on around every quad, the pending quads keep the texture they were
  given with. A new GL function must add the flush, or it runs before quads
  given earlier. glFlush/glFinish and the renderer SwapBuffers (wrapped by
  PS2GL_Init) draw them; raylib `rlDrawRenderBatchActive()` calls glFlush.
- The quad path transforms its 4 vertices on the VU0 (clip + window space,
  VCLIP flags of the 4 read once) and compares floats by their bits as
  integers (equality, |x| <= limit): an EE float compare is a compare + branch.
- **Queue kick**: every 32 KB of drawing (`GSKIT_KICK_BYTES`, checked in
  `GSKit_Packet` before a new primitive) the gsKit queue is executed: the GS
  draws that part while the EE writes the next one in the other gsKit queue
  buffer. Before, the GS only started once the whole frame was written, so EE
  time + GS time had to fit in 16.6 ms; now it is about the bigger of both.
  The EE waits for the GS only if the GS is behind (gsKit_finish of the part
  before). Inline texture uploads are in the queue, so the order is kept. A
  packet of 0 qwords (the caller adds data after it, GSKit_LutRef) never kicks.
  PCSX2 does not time the GS: only a console shows the gain (benchmark scene
  `gs_fill`, build with `-DGSKIT_KICK_BYTES=0x7fffffff` to compare without).
- **VU1 path** (3D): GL_TRIANGLES and GL_QUADS (not the 2D quads of the
  sprite path) without lighting and with GL_FILL polygons are transformed on
  the VU1. glEnd splits them in chunks of 63 / 64 vertices
  (`PS2GL_TRANSFORMED_MAX_VERTICES`) and checks the bounding box of each chunk
  on the EE (VU0 min/max + its 8 corners through the MVP): inside the guard band
  -> `DrawTransformed` of the renderer, outside one plane -> nothing, crossing a
  plane -> the EE path (which clips). The renderer copies the vertices as they
  are (3 qwords, `PS2GL_Vertex`) after an 11 qword header (MVP, window
  scale/offset in 1/16 pixels and GS Z, color scale, ST scale, cull factor, GIF
  tag) into the gsKit queue as one DMA tag: VIF UNPACK into one of two VU1
  buffers (0 / 512) + MSCAL. The microprogram (`src/vu1_draw.vsm`, dvp-as)
  does the MVP product, 1/w, window mapping, ftoi of XYZ2/RGBAQ, clamped and
  rounded colors, and writes ST + Q: **textures are perspective correct** on
  this path (STQ, the EE path uses affine UV). Back face culling sets ADC on
  the last vertex of a triangle: `clamp(area * cull factor, 0, 32768)` is the
  w of its XYZ2 (no flag register reads). Quads are written as 2 triangles.
- **gsKit queue through VIF1** (ps2-gs `gsKit_queue_set_vif1`): every DMA tag
  of the queue carries `NOP, DIRECT qwc` in its upper half (the GIF channel
  ignores it), so the queue can be sent to VIF1 (TTE on). VU1 batches are DMA
  tags of their own in the same chain: they reach the GS in the order they
  were queued. After a batch the next GIF data starts with a VIF FLUSH (the
  caller sets `tag_flush`), which waits for the XGKICK of the batch. Never put
  a FLUSH after an IMAGE transfer: its GIF tags have no EOP, PATH2 doesn't end
  there and FLUSH waits forever. Without ps2-gs (`GSKIT_QUEUE_VIF1` not
  defined) or dvp-as, the VU1 path is left out.
- Float to integer conversions go through `int`: the EE FPU only converts to
  signed integers, a cast to `u8`/`u32` (or from `u32`) adds a compare and a
  branch (GSKit_Channel). The last sprite color conversion is cached.

Numbers from the raylib benchmark on PCSX2 (EE time per frame, all at 60 FPS):

| Scene | Before batching | Now |
|---|---|---|
| 1000 sprites | 7.9 ms | 5.5 ms |
| 150 cubes | 6.4 ms | 6.1 ms (2.7 ms with the VU1 path) |
| 40 lines of text (1400 glyphs) | 12.0 ms | 8.5 ms |

On a console: 8.06 -> 5.55 ms (sprites), 7.11 -> 6.48 ms (cubes), 12.38 ->
8.54 ms (text). With the VU1 path and the EE side work: 5.24 ms (sprites),
3.10 ms (cubes), 8.25 ms (text). PCSX2 timing is close to, not the same as, a
real console. The gs_fill scene (1000 sprites between 48 blended full screen
layers) takes 10.0 ms on a console against 5.7 ms on PCSX2: its layers are
~13.8 M blended pixels per frame, several ms of GS time that the EE waits for
when the queue fills (PCSX2 doesn't model the GS speed).
- **Flip only a finished frame**: gsKit_sync_flip shows the buffer just sent at
  the next vsync, even when the GS is still drawing it. SwapBuffers waits for
  the queue DMA and for CSR.FINISH (the FINISH register write that ends every
  gsKit queue) before the flip. Without it, a frame longer than a vsync flashed
  the clear color on a console (gs_fill before the chunked sending, at 46 FPS).

Where a glyph's time went before batching (PCSX2 EE cycles, ~2500 per glyph):
raylib DrawText/DrawTexturePro and the rl/gl calls ~40%, the quad transform
and sprite checks ~43%, the GS packet ~17%. gsKit itself only reserves queue
space (inline). Its queue is uncached (UCAB) memory and the EE builds a whole
frame before the GS starts drawing it: possible next steps, see below.

### Blending
- `glBlendEquation` (OpenGL 1.2) added: add, subtract, reverse subtract.
- Every (src, dst, equation) combination the GS formula `((A - B) * C >> 7) + D`
  can express is mapped (table in `README.md`); the rest falls back to alpha
  blending. Multiplying by a color (`GL_DST_COLOR`...) and premultiplied alpha
  (`ONE, ONE_MINUS_SRC_ALPHA`) are not possible in one pass.
- raylib uses it for `BeginBlendMode()` (alpha, additive, add/subtract colors,
  custom factors); the CI checks the additive and subtract colors.

### Textures
- Textures live in RAM and are uploaded by the gsKit texture manager when drawn,
  so they don't all need to fit in VRAM. `glDeleteTextures` releases the VRAM at
  once and the RAM after the frame is drawn (the queue may still read it).
- Automatic palettes: images with <= 16 colors are stored as 4-bit, <= 256 colors
  as 8-bit CLUT textures (no color lost). Fonts and pixel art use 4-8x less VRAM.
  `glTexSubImage2D` turns such a texture back into 32 bits.
  `PS2GL_SetAutoPalette(GL_FALSE)` disables it.
- Wrap modes: `GL_REPEAT`, `GL_CLAMP`, `GL_CLAMP_TO_EDGE` (GS CLAMP register,
  REGION_CLAMP to the image). The GS texture is a power of 2: without clamping,
  linear filtering of a 100x60 image reads the unused texels up to 128x64.
- Sprite texture coordinates stop just inside the last texel (`UMax = w*16 - 1`),
  so a coordinate of exactly 1.0 never reads the row/column after the image.

### Render to texture (`GL_EXT_framebuffer_object`)
- Framebuffers, color texture attachment, depth renderbuffers, status queries.
- The color texture is reserved in VRAM while attached (never evicted).
- Depth: the screen Z buffer is reused when the target is not bigger than the
  screen, otherwise the target gets its own.
- 16-bit fallback: when a target doesn't fit at 32 bits it becomes CT16 (dithered,
  `GS_PSMZ_16` depth, ZMax 0xFFFF). A 640x448 target takes 560 KB.
- `glDepthMask` is real: ZMSK follows `GL_DEPTH_TEST` and the depth mask, like
  OpenGL (gsKit only reads its Z setting at init, so ps2-gl writes ZBUF itself).
- With ps2-gs (`GSKIT_TEXMANAGER_RESERVE`), VRAM is reserved through
  `gsKit_TexManager_reserve`, page aligned, and only the textures in the way are
  uploaded again. With the stock gsKit every texture is uploaded again when a
  target is created. A failed reservation may still have evicted textures, so
  the cached texture state is invalidated either way.

### Reading pixels
- `glReadPixels` reads the screen being drawn or the bound render target (renderer hook
  `ReadPixels`). It uses `ps2_screenshot` from ps2sdk's libdebug, which does the GS to EE
  transfer: BITBLTBUF/TRXPOS/TRXREG with TRXDIR = 1, then BUSDIR = 1, VIF1 FDR and a VIF1
  DMA (channel 1) into memory. It reads whole buffer rows (its SBW comes from the width),
  at most 1 MB per DMA, then ps2-gl crops and converts (CT32/CT24/CT16 to RGBA8, alpha
  0x80 to 255) and flips the rows (OpenGL rows go up; render targets are not flipped).
- Before the transfer the gsKit queue is sent and waited for. An empty queue sends no
  FINISH, so ps2-gl only waits when something was queued.
- `ps2_screenshot` clears the CSR FINISH flag; gsKit waits for it before sending the next
  queue (it would hang on the next frame), so ps2-gl sends a FINISH packet afterwards.
- `glGetTexImage`: normal textures are converted from their RAM copy (the GS image
  is uploaded from it, palettes expanded, alpha 0x80 -> 255); render targets and the
  screen texture are read from VRAM with the same transfer (hook `ReadTexturePixels`),
  first row first, no flip (a render target stores OpenGL rows bottom-up already).
- raylib's `TakeScreenshot()` / `LoadImageFromScreen()` / `LoadImageFromTexture()` work
  on top of them; the CI sample reads back blend colors, a texture and a render texture,
  and saves a PNG.
- MODULATE precision: raylib draws shapes with a white texel of the font texture, the GS
  computes texel * color >> 7, so 255 * 100 >> 7 = 199 where OpenGL gives 200 (odd values
  can't be reached with a 255 texel). Untextured colors are rounded (they were truncated).
  Textures that are entirely opaque white are drawn untextured.

### PS2 extensions (`<ps2gl/ps2ext.h>`)
Listed in `GL_EXTENSIONS`, used by raylib to run its shaders as GS effects:
- `GL_PS2_screen_texture`: `glTexImageScreenPS2` makes the bound texture the
  screen buffer being drawn (no copy). It follows the double buffer.
- `GL_PS2_draw_bounds`: `glBeginBoundsPS2` / `glEndBoundsPS2` return the pixel
  rectangle covered by what was drawn in between. It swaps the renderer draw
  functions for tracking wrappers only while active: zero cost otherwise.
  Edges within 1/32 pixel of a whole pixel snap to it, so float rounding on the
  EE FPU cannot make the rect one pixel bigger on some frames (a 160-wide quad
  came out 161 on a console, so every user that sized buffers from the rect
  reallocated them each frame).

- `GL_PS2_channel_lut`: per-channel color tables, `out = lutR[R] + lutG[G] + lutB[B]`
  (details below). Covers every color matrix (grayscale, sepia, tint, swap) plus
  any per-channel curve (negative, posterization, gamma).

raylib builds bloom, blur and pixelizer from these plus render targets and
additive blending (`ps2-raylib/src/platforms/rlgl_effects_playstation2.c`).

## GS facts learned the hard way

- **Pixel center**: OpenGL samples a pixel at its center, the GS at its top-left
  corner. Before the fix every textured draw was shifted: a 1:1 copy moved the
  image by one pixel right/down (nearest) or blurred it (bilinear), and the last
  row/column of a sprite was lost. ps2-gl now moves all vertex XY by -0.5 px
  (`GSKIT_PIXEL_CENTER`, -8 in 12.4 fixed point) in `render.c`. Measured on PCSX2
  (native capture): 1:1 copies are exact (0 mismatched pixels, nearest and
  bilinear), 2x down is an exact average, 2x up is centered, chains of copies
  don't drift. Untextured fills cover the same pixels as before (the GS fills
  pixel centers inside the shape, the edges just move to the OpenGL rule).
  The earlier workaround (moving texture coordinates by 3/4 px in raylib) is gone.
  To confirm on hardware.
- **Downsampling**: one bilinear sample at the corner of 4 texels is their exact
  average, so reduce 2x per pass. A single 4x pass skips 3/4 of the pixels.
- **Texture coordinates are clamped per vertex** in the sprite path: offsetting a
  whole quad's coordinates past the image stretches it instead of moving it.
- **Channel shuffle** (`GL_PS2_channel_lut`): a CT32/CT24 buffer read as PSMT8
  with TBW = 2*FBW gives each byte of a pixel its own texel. The block layouts
  match: a 64x32 CT32 page is a 128x64 T8 page, an 8x8 CT32 block a 16x16 T8 block.
  In a block, CT32 rows 2c and 2c+1 become T8 rows 4c..4c+3: row 4c+r holds R of
  pixels 0..7 of row 2c+r at x 0..7 and B at x 8..15; row 4c+2+r holds G and A
  the same way. Groups of 4 pixels are swapped: R/B halves on odd c, G/A halves on
  even c. So one channel is drawn as sprites 4 pixels wide, 1 high, sampling
  nearest. Verified pixel exact on PCSX2. The CLUT is CT32 16x16 (CSM1, entries
  swizzled `(i & ~0x18) | (i & 8) << 1 | (i & 0x10) >> 1`); the three passes are
  R (replace), G and B (additive, `ALPHA(0,2,2,1,0x80)` i.e. Cs + Cd).
  Cells whose halves are not swapped are one 8x2 sprite, the others two 4x2.
  The source is drawn page by page (64x32 pixels, TBP0 = the page). The sprites
  of a whole page are computed once per channel, by 8-pixel column, at a fixed
  origin; XYOFFSET moves them to each destination page and a DMA REF tag inserted
  in the gsKit chain sends them from where they are (no copy into the queue).
  Only partial cells at the edges of the rectangle are generated per call.
  Measured on PCSX2 for 160x224 pixels: 4.7 ms of EE time with all sprites
  generated per call, 2.6 ms with 8-pixel sprites and precomputed pages copied,
  1.3 ms with REF tags (most of the rest is raylib's strips). The GS still
  draws one sprite per 4-8 pixels per channel.
- **TEXA** is (0, 0, 0x80): CT24 textures read alpha 0.
- **VRAM budget**: CT24 + Z32 double buffered at 640x448 leaves ~736 KB. A
  full-screen CT32 target (1.12 MB) doesn't fit, a CT16 one (573 KB) does.
  Pages: CT32 64x32, CT16/Z16 64x64. A CT16 frame needs a 16-bit Z buffer.
- **ZBUF**: gsKit applies `ZBuffering` only at init; changing it later needs the
  ZBUF register written directly.

## EE side of the 3D path

With the VU1 path the EE cost of a raylib DrawCube was (PCSX2 cycles per cube,
36 vertices): glVertex calls ~2600, bounds check ~1400, queue batch ~1600,
state/MVP ~1100, raylib ~1800. What was done about it (150 cubes: 4.4 -> 2.7 ms):

- **Vertex template**: `gl.Draw.Current` is a whole aligned `PS2GL_Vertex`
  (color, normal, texture coordinates). `PS2GL_PushVertex` copies its qwords 1
  and 2 and writes x/y/z and the first normal component; a full buffer goes to
  the out of line `PS2GL_PushVertexFull`, so glVertex3f is a leaf function.
- **Matrices** are 16-byte aligned. `PS2GL_MatrixMultiply` runs on the VU0
  (macro mode, vf15-vf23; C fallback off the EE). glMultMatrixf multiplies into
  an aligned temporary. glTranslatef only updates column 3, glScalef scales
  columns 0-2.
- **Bounds check**: the 8 corners of a chunk's box are transformed on the VU0
  (6 products and 12 sums, from the min/max of each axis), then classified in C.
- **Batch copy**: the VU1 header is built once per state in a cached local and
  copied with lq/sq (vertices too, 3 qwords at a time). Plain u128 C copies
  compile to ld/sd pairs.
- The VU0 macro code uses vf15-vf31; the quad path reloads vf1-vf12 when it
  flushes.
- **Client arrays** (`PS2GL_FastArrays`): glDrawArrays / glDrawElements of
  triangles or quads with float x/y/z positions and, optionally, RGBA byte
  colors, float s/t and float normals, tightly packed (raylib's DrawMesh),
  write the vertices straight into the buffer: a copy of the current vertex,
  the position, the colors through a byte to float table. The generic path
  called glColor4f / glVertex3f per element with a type switch per component.
  A terrain of 90 meshes of 160 triangles (indexed, 43k vertices): 85 -> 41 ms.

Two memory corruptions found with that terrain (procedural-map on PCSX2):

- **gsKit queue never sent** (fixed in ps2-gs, `gsKit_queue_exec_real`): it
  returned early when `tag_size` was 0, and `gsKit_heap_alloc_dma` (every VU1
  batch) leaves it at 0. A frame of VU1 batches only was never sent, so the
  queue grew past its 1 MB pool and wrote vertices over the heap. The test is
  now "nothing added since the buffer started".
- **Clipping**: `PS2GL_ClipPolygon` writes into arrays of
  `PS2GL_CLIP_MAX_VERTICES` (3 + 1 per plane, true for a convex polygon), but
  rounding can make a thin polygon cross a plane more than twice. Extra
  vertices are now dropped instead of written past the array.

## Display lists

`glGenLists` / `glNewList` / `glEndList` / `glCallList` / `glDeleteLists` /
`glIsList` (end of `src/draw.c`). Only the geometry is recorded: every glEnd
between glNewList and glEndList (glBegin/glEnd, glDrawArrays, glDrawElements)
keeps its vertices; the other GL calls inside a list run right away and are not
recorded (a nested glCallList is recorded: its vertices are copied).
Consecutive draws of the same independent mode (triangles, quads, lines,
points) are joined.

glEndList prepares the vertices for the VU1. GL_TRIANGLES and GL_QUADS (made
triangles) whose vertices share the normal and texture coordinates (client
arrays with positions and colors, raylib's DrawMesh) are kept **compact**:
x/y/z floats and RGBA8 colors, 16 bytes a vertex instead of 48, in batches of
96 vertices with a bounding box. glCallList tests each box (`PS2GL_BoxClass`,
the VU0 corner transform of the bounds check) and gives a batch inside the
guard band to the renderer's `DrawCompact`: the EE copies no vertex.
`GSKit_DrawCompact` sends a CNT tag with the header, then two REF tags that
make the DMA read the list's arrays where they are: VIF1 UNPACKs the positions
(V3_32) and the colors (V4_8 unsigned) with STCYCL 2,1 so they land
interleaved in the VU1 buffer, then MSCAL 8/10 runs the compact triangle loop
(`VERTC` in `vu1_draw.vsm`: itof0 of the colors, the color scale divided by
255, the shared ST from header qword 11). Batches crossing a plane are
expanded to `PS2GL_Vertex` and go through the EE path; the other lists are kept
as `PS2GL_Vertex` and use `DrawTransformed`.

- The arrays are read by DMA after glCallList returns: a list compiled again
  or deleted puts its block on a garbage list freed after the frame's DMA
  (`PS2GL_FreeDeletedLists`, called after SwapBuffers).
- One block per list (batches, then vertex data, 64-byte aligned for
  SyncDCache), allocated with malloc + 64 and aligned by hand: blocks freed by
  memalign were never used again for the same size (memalign asks for more), so
  a game compiling a few lists per frame grew the heap by ~75 KB per frame
  until it held 4.6 MB of holes.
- The microprogram passed 256 instructions: `GSKit_InitVU1` sends it with one
  MPG per 256.

procedural-map terrain (484 meshes of 192 triangles, 8 recompiled
per frame for the light), PCSX2: draw 38.3 -> 17.5 ms, frame 50 -> 33.4 ms
(20 -> 30 FPS), 4.7 MB of lists.

**Recording compact** (`PS2GL_ListRecordCompact`): glDrawArrays /
glDrawElements of GL_TRIANGLES inside a GL_COMPILE list, from float x/y/z
positions and optionally RGBA8 colors (without a color array the current
color), with no normal or texture coordinate array, record the vertices
straight in the compact form (`rec.P`, `rec.C`): no `PS2GL_Vertex` (48 bytes,
colors as floats) per vertex, no float to byte at glEndList, a recording buffer
of 16 bytes a vertex. The draw keeps the current normal and ST (the batch's);
a draw sharing them with the one before is joined to it. The rest (other
arrays, GL_COMPILE_AND_EXECUTE, glBegin/glEnd) is recorded through glEnd as
before, in order with them. Recording cost ~8 -> ~2 µs a vertex: procedural-map's
terrain relight (8 lists a frame) and vegetation tiles (up to ~9000 vertices
a list), PCSX2: draw 25 -> 18 ms.

## Testing

- Host tests: `PS2SDK=... sh tests/host/run.sh` builds every `src/*.c` except
  `render.c` against a mock renderer (state machine, textures, palettes,
  framebuffers, extensions, wrap modes, blend equation, channel tables, the
  chunks and cull factor given to DrawTransformed, display lists).
- CI (`.github/workflows/build.yml`): builds ps2-gs from the same branch (or its
  default), the library and the sample in the ps2dev container, then runs the
  sample on PCSX2 (software renderer) and checks pixel colors of the screenshot
  (`ci/check-screenshot.py`). The BIOS is stored encrypted; the job is skipped
  without the key.
- Real hardware is checked by hand (OPL apps folder), PCSX2 is not cycle exact.

## Known gaps / next steps

- `GL_POINTS` (needed by `DrawPixel` and some particles).
- `BLEND_MULTIPLIED` and `BLEND_ALPHA_PREMULTIPLY`: would need two passes or a
  different formula (e.g. multiply as destination * source alpha with the color
  moved to alpha).
- VU1 path on a console.
- VU1: clipping on the VU1 (today chunks crossing the near plane or the guard
  band go to the EE), lighting, GL_TRIANGLE_STRIP/FAN.
- gsKit queue in cached memory or the scratchpad: the EE writes every packet to
  uncached memory. After the batching, a console and PCSX2 (which doesn't model
  it) give the same text time and 1.5% more for sprites: not worth it (a cached
  queue would also push the game data out of the 8 KB data cache).
- Confirm the pixel center fix and the channel shuffle on a real console.
- `GL_PS2_channel_lut` cost on hardware (one sprite per 4 pixels per channel).
