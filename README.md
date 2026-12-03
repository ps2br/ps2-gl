# Playstation2 GL
  A OpenGL implementation for PS2  
  It can be confused with [ps2dev/ps2gl](https://github.com/ps2dev/ps2gl)  
  But it's different projects with same purpose.

  Development notes (what is being done and why): [DEVELOPMENT.md](DEVELOPMENT.md)

# Our Focus
  We're focusing in implementing first the function required by RayLib  
  it doesn't means that we won't implement ALL opengl 1.1 subset, but it's not the focus.

# Primitives
  `glBegin`/`glDrawArrays`/`glDrawElements` support `GL_TRIANGLES`, `GL_TRIANGLE_STRIP`,
  `GL_TRIANGLE_FAN`, `GL_QUADS`, `GL_QUAD_STRIP`, `GL_POLYGON`, `GL_LINES` and `GL_LINE_STRIP`.
  `GL_POINTS` is not implemented yet.

# Clipping
  Primitives are clipped in clip space (Sutherland-Hodgman) against the near and
  far planes and a guard band 4x the viewport size, so geometry crossing the camera
  is cut instead of dropped and big triangles stay inside the coordinate range of the
  GS. Everything inside the guard band is clipped per pixel by the GS scissor.

# Performance
  - Primitives are written straight into the gsKit drawing queue as GIF packets,
    the texture registers are only sent when the texture changes.
  - Quads that are axis aligned rectangles on the screen (2D sprites, text,
    rectangles) are drawn as one GS sprite instead of two triangles.
  - The Model-View-Projection matrix is only recomputed when a matrix changes and
    the perspective divide is skipped for 2D/orthographic projections.
  - 3D vertices are transformed by the VU0 in macro mode: the matrix product,
    the clip tests (VCLIP) and the perspective divide are vector instructions.
  - The render state (blending, depth, alpha test, scissor) is only sent to the GS
    when it changes.

# Building
  ```sh
  ./playstation.sh                                   # library, installs into $PS2SDK/ports
  cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/ps2dev.cmake -DPS2GL_BUILD_SAMPLE=ON
  cmake --build build                                # library + sample ELF
  ```

# Tests
  The GL state machine can be tested on the host against a mock renderer:
  ```sh
  ./tests/host/run.sh
  ```

# Textures
  Textures are managed by the gsKit texture manager: images stay in RAM and are
  uploaded to VRAM when they are drawn, the VRAM of textures not used anymore is
  reused, so all the textures don't need to fit in VRAM at the same time.
  `glDeleteTextures` releases the VRAM right away and the RAM after the frame is drawn.

  Images with few colors are stored with a palette, without losing any color:
  up to 16 colors use 4 bits per texel, up to 256 colors 8 bits per texel, instead
  of 32. Fonts and pixel art take 4 to 8 times less VRAM and are uploaded faster.
  `glTexSubImage2D` on such a texture turns it back into a 32 bit texture.
  `PS2GL_SetAutoPalette(GL_FALSE)` keeps every texture at 32 bits.

  `GL_TEXTURE_WRAP_S/T`: `GL_REPEAT` (default), `GL_CLAMP` and `GL_CLAMP_TO_EDGE`
  (both clamp to the edge of the image, the GS has no border color). The GS works with
  power of 2 sizes: clamping also keeps the filtering of a 100x60 image from reading
  the unused texels up to 128x64.

  A texture whose texels are all opaque white is drawn untextured: the color is the
  same, exact and cheaper. Other textures are drawn with the GS MODULATE function
  (texel * color / 128), whose results can be 1 off the OpenGL ones.

# Reading pixels
  `glReadPixels` (`GL_RGBA` or `GL_RGB`, `GL_UNSIGNED_BYTE`) reads the screen being drawn
  or the bound render target back from VRAM (GS to EE transfer through the VIF1, with
  `ps2_screenshot` from ps2sdk's libdebug: link `-ldebug`). The drawing queued so far is
  sent and waited for first, so a read stalls the frame: fine for screenshots, not every
  frame.

  `glGetTexImage` (same formats) returns the image of the bound texture: converted from
  the copy in RAM (palettes expanded) for normal textures, read from VRAM like
  `glReadPixels` for render targets and the screen texture.

# Blending
  The GS blends with `((A - B) * C >> 7) + D`, where A/B/D are the source color, the
  destination color or 0 and C is the source alpha, the destination alpha or a constant.
  It can't multiply by a color. `glBlendFunc` + `glBlendEquation` (`GL_FUNC_ADD`,
  `GL_FUNC_SUBTRACT`, `GL_FUNC_REVERSE_SUBTRACT`, from OpenGL 1.2) support:

  | Factors (src, dst) | Equation | Result |
  |---|---|---|
  | `SRC_ALPHA, ONE_MINUS_SRC_ALPHA` | add | alpha blending |
  | `ONE_MINUS_SRC_ALPHA, SRC_ALPHA` | add | |
  | `DST_ALPHA, ONE_MINUS_DST_ALPHA` | add | |
  | `SRC_ALPHA, ONE` | add | additive |
  | `ONE, ONE` | add, subtract, reverse subtract | add / subtract colors |
  | `ONE, ZERO`, `ZERO, ONE`, `SRC_ALPHA, ZERO` | add | |
  | `ZERO, SRC_ALPHA`, `ZERO, ONE_MINUS_SRC_ALPHA` | add | darken the destination |
  | `SRC_ALPHA, SRC_ALPHA` | subtract | |
  | `SRC_ALPHA, ONE` | reverse subtract | subtractive (destination - source * alpha) |

  Other combinations (e.g. `DST_COLOR` multiply, premultiplied alpha) use alpha
  blending. `GL_MIN`/`GL_MAX` are `GL_INVALID_OPERATION`. Colors are clamped to 0..255.

# Render to texture
  `<ps2gl/framebuffer.h>` implements the part of `GL_EXT_framebuffer_object` used
  to draw into a texture: `glGenFramebuffersEXT`, `glBindFramebufferEXT`,
  `glFramebufferTexture2DEXT` (color), renderbuffers for the depth attachment,
  `glCheckFramebufferStatusEXT` and `glGetFramebufferAttachmentParameterivEXT`.
  - The color texture is RGBA32 and stays in VRAM while it is attached: it is
    never evicted by the texture manager. A 640x448 screen leaves ~0.8 MB of VRAM,
    e.g. a 256x256 target takes 256 KB. When a target does not fit in 32 bits it is
    made 16 bits (RGBA 5551, dithered, with a 16-bit depth buffer): a 640x448 target
    takes 560 KB.
  - Every target has a depth buffer: the screen one is reused when the target is
    not bigger than the screen, otherwise it gets its own.
  - Like OpenGL, the first row of the texture is the bottom of the image.
  - `glTexSubImage2D` on an attached texture is `GL_INVALID_OPERATION`.

  With [ps2br/ps2-gs](https://github.com/ps2br/ps2-gs) (gsKit with
  `gsKit_TexManager_reserve`) the VRAM of a render target is reserved in the
  texture manager and only the textures in its way are uploaded again; with the
  stock gsKit every texture is uploaded again when a render target is created.

  Depth is only written while `GL_DEPTH_TEST` is enabled and `glDepthMask` is
  `GL_TRUE`, like OpenGL (ZMSK of the GS Z buffer register follows both).

# PS2 extensions
  `<ps2gl/ps2ext.h>` (included by `<ps2gl/context.h>`) adds three extensions, listed in
  `GL_EXTENSIONS`, for screen effects made of GS operations (used by raylib to run its
  shaders as PS2 effects):
  - `GL_PS2_screen_texture`: `glTexImageScreenPS2(GL_TEXTURE_2D)` makes the bound
    texture the screen being drawn, without a copy: what was drawn so far this frame
    can be used as a texture (filtered, scaled, blended back).
  - `GL_PS2_draw_bounds`: `glBeginBoundsPS2()` / `glEndBoundsPS2(rect)` return the
    rectangle (x, y, width, height in pixels from the top-left corner of the buffer
    drawn into) covered by what was drawn in between, so an effect only works on it.
    Nothing is tracked, at no cost, outside of them.
  - `GL_PS2_channel_lut`: color effects that mix the channels (grayscale, sepia,
    color matrices, negative, posterization). `glChannelLutPS2(GL_RED, table)` sets
    256 RGBA colors per source channel, `glDrawChannelLutPS2(sx, sy, w, h, dx, dy)`
    draws a rectangle of the bound texture (a 32/24-bit render target or the screen
    texture) as `table_red[R] + table_green[G] + table_blue[B]`. The GS reads the
    image as an 8-bit indexed texture (one byte of a pixel per texel): 3 passes of
    small sprites, no CPU work on the pixels.

  Texture sampling follows OpenGL: ps2-gl moves the geometry by half a pixel (the GS
  samples at the top-left corner of a pixel, OpenGL at its center), so a 1:1 copy of
  a texture is exact, filtered or not, and scaling stays centered.

# Known limitations
  - The library is installed as `libps2gl.a`, the same name used by
    [ps2dev/ps2gl](https://github.com/ps2dev/ps2gl), which ships with ps2sdk-ports.

# TODO
    - [X] glClear
    - [X] glClearColor
    - [X] glViewport
    - [X] glBegin
    - [X] glEnd

    - [X] glMatrixMode
    - [X] glLoadIdentity
    - [X] glPushMatrix
    - [X] glPopMatrix
    - [X] glMultMatrixf
    - [X] glTranslatef
    - [X] glRotatef
    - [X] glScalef
    - [X] glOrtho
    - [X] glFrustum

    - [X] glVertex2i
    - [X] glVertex2f
    - [X] glVertex3f

    - [X] glNormal3f

    - [X] glColor3f
    - [X] glColor4f
    - [X] glColor4ub

    - [X] glEnable
    - [X] glDisable
    - [X] glEnableClientState
    - [X] glDisableClientState
  
    - [X] glPolygonMode
    - [X] glGetFloatv
    - [X] glReadPixels (GL_RGBA / GL_RGB, GL_UNSIGNED_BYTE)
    - [X] glGetTexImage (GL_RGBA / GL_RGB, GL_UNSIGNED_BYTE)

    - [X] glDrawArrays
    - [X] glDrawElements

    - [X] glNormalPointer
    - [X] glColorPointer
    - [X] glVertexPointer

    - [X] glDepthFunc (NEVER, ALWAYS, LESS, LEQUAL)
    - [X] glDepthMask
    - [X] glBlendFunc
    - [X] glCullFace
    - [X] glFrontFace
    - [ ] glColorMask (stub)
    - [X] glScissor
    - [X] glAlphaFunc (GL_ALPHA_TEST, done by the GS)
    - [X] glGetString
    - [X] glHint
    - [X] glShadeModel
    - [X] glClearDepth
    - [ ] glPixelStorei (stub)
    
    - [X] glGenTextures
    - [X] glTexImage2D
    - [X] glTexParameteri
    - [X] glTexCoord2f
    - [X] glBindTexture
    - [X] glTexCoordPointer
    - [X] glDeleteTextures
    - [X] glTexSubImage2D
    - [X] glLineWidth / glPointSize (stored only)
    - [X] glLoadMatrixf
    - [X] glIsEnabled
    - [X] glGetIntegerv (viewport, max texture size, texture and framebuffer bindings)
    - [X] glGetString (`GL_VERSION` is "1.1", `GL_EXTENSIONS` lists the extensions)
    - [X] GL_EXT_framebuffer_object (render to texture, see above)
