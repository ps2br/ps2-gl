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

# Known limitations
  - Triangles crossing the near plane are dropped (no clipping yet).
  - Texture VRAM is not released by `glDeleteTextures`.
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
    - [ ] glTexSubImage2D
    - [X] glLineWidth / glPointSize (stored only)
    - [X] glLoadMatrixf
    - [X] glIsEnabled
