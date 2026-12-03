# Playstation2 GL
  A OpenGL implementation for PS2  
  It can be confused with [ps2dev/ps2gl](https://github.com/ps2dev/ps2gl)  
  But it's different projects with same purpose.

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

# Render to texture
  `<ps2gl/framebuffer.h>` implements the part of `GL_EXT_framebuffer_object` used
  to draw into a texture: `glGenFramebuffersEXT`, `glBindFramebufferEXT`,
  `glFramebufferTexture2DEXT` (color), renderbuffers for the depth attachment,
  `glCheckFramebufferStatusEXT` and `glGetFramebufferAttachmentParameterivEXT`.
  - The color texture is RGBA32 and stays in VRAM while it is attached: it is
    never evicted by the texture manager. A 640x448 screen leaves ~0.8 MB of VRAM,
    e.g. a 256x256 target takes 256 KB.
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
    - [ ] glReadPixels (stub, returns zeroed pixels)
    - [ ] glGetTexImage (stub, returns zeroed pixels)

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
