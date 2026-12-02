#include "ps2gl/render.h"
#include <GL/gl.h>
#include <gsKit.h>
#include <ps2gl/context.h>

static GLfloat vertices[] = {
    -.5f, -.5f, 0.f, // left bottom
    .5f,  -.5f, 0.f, // right bottom
    .5f,  .5f,  0.f, // right top
    -.5f, .5f,  0.f  // left top
};

static GLfloat texcoords[] = {
    0.f, 0.f, // 0
    1.f, 0.f, // 1
    1.f, 1.f, // 2
    0.f, 1.f  // 3
};

static GLubyte indices[] = {
    0, 1, 2, // 1 triangle
    2, 3, 0  // 2 triangle
};

int
main (void)
{
    PS2GL_Renderer *renderer = PS2GL_InitGSKitRenderer ();
    PS2GL_Init (renderer);

    glViewport (0, 0, renderer->GetWidth (renderer),
                renderer->GetHeight (renderer));

    glMatrixMode (GL_PROJECTION);
    glLoadIdentity ();
    glFrustum (-1.f, 1.f, -1.f, 1.f, 1.f, 100.f);

    float angle = 0.f;

    GLuint texs[2];

    GLubyte ub_pixels[] = { 255, 0, 0,   255, 0,   255, 0,   255,
                            0,   0, 255, 255, 255, 255, 255, 255 };

    GLubyte rgb_pixels[] = { 255, 255, 255, 0, 0, 255,
                             0,   255, 0,   255, 0, 0 };

    glGenTextures (2, texs);

    glBindTexture (GL_TEXTURE_2D, texs[0]);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, ub_pixels);

    glBindTexture (GL_TEXTURE_2D, texs[1]);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RGB, 2, 2, 0, GL_RGB, GL_UNSIGNED_BYTE,
                  rgb_pixels);

    glEnableClientState (GL_VERTEX_ARRAY);
    glEnableClientState (GL_TEXTURE_COORD_ARRAY);

    glVertexPointer (3, GL_FLOAT, 0, vertices);
    glTexCoordPointer (2, GL_FLOAT, 0, texcoords);

    while (1)
    {
        glClearColor (0.f, 0.f, 0.f, 1.f);
        glClear (GL_COLOR_BUFFER_BIT);

        glMatrixMode (GL_MODELVIEW);
        glLoadIdentity ();

        /** floor that goes behind the camera: needs near plane clipping,
         *  without it the whole quad would be dropped */
        glDisable (GL_TEXTURE_2D);
        glBegin (GL_QUADS);
        glColor4ub (255, 0, 255, 255);
        glVertex3f (-3.f, -1.f, 2.f);
        glVertex3f (3.f, -1.f, 2.f);
        glVertex3f (3.f, -1.f, -30.f);
        glVertex3f (-3.f, -1.f, -30.f);
        glEnd ();

        glTranslatef (0.f, 0.f, -5.f);
        glRotatef (angle, 0.f, 1.f, 0.f);

        glEnable (GL_TEXTURE_2D);
        glColor4ub (255, 255, 255, 255);
        glBindTexture (GL_TEXTURE_2D, texs[0]);

        glDrawElements (GL_TRIANGLES, 6, GL_UNSIGNED_BYTE, indices);

        /** 2D overlay: untextured quad + line drawn in immediate mode */
        glDisable (GL_TEXTURE_2D);
        glMatrixMode (GL_PROJECTION);
        glPushMatrix ();
        glLoadIdentity ();
        glOrtho (0, renderer->GetWidth (renderer),
                 renderer->GetHeight (renderer), 0, -1, 1);
        glMatrixMode (GL_MODELVIEW);
        glLoadIdentity ();

        glEnable (GL_BLEND);
        glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        glBegin (GL_QUADS);
        glColor4ub (255, 255, 0, 128);
        glVertex2f (20.f, 20.f);
        glVertex2f (20.f, 80.f);
        glVertex2f (140.f, 80.f);
        glVertex2f (140.f, 20.f);
        glEnd ();

        glBegin (GL_LINES);
        glColor4ub (0, 255, 255, 255);
        glVertex2f (20.f, 100.f);
        glVertex2f (300.f, 100.f);
        glEnd ();

        glDisable (GL_BLEND);

        /** alpha test: the orange quad (alpha 0.25) must be rejected */
        glEnable (GL_ALPHA_TEST);
        glAlphaFunc (GL_GREATER, 0.5f);
        glBegin (GL_QUADS);
        glColor4ub (255, 128, 0, 64);
        glVertex2f (160.f, 20.f);
        glVertex2f (160.f, 80.f);
        glVertex2f (220.f, 80.f);
        glVertex2f (220.f, 20.f);
        glEnd ();
        glDisable (GL_ALPHA_TEST);

        /** scissor: only a 60x60 square of this wide pink quad is drawn
         *  (glScissor uses a bottom-left origin) */
        glEnable (GL_SCISSOR_TEST);
        glScissor (400, renderer->GetHeight (renderer) - 180, 60, 60);
        glBegin (GL_QUADS);
        glColor4ub (255, 0, 128, 255);
        glVertex2f (240.f, 120.f);
        glVertex2f (240.f, 180.f);
        glVertex2f (620.f, 180.f);
        glVertex2f (620.f, 120.f);
        glEnd ();
        glDisable (GL_SCISSOR_TEST);

        /** a texture created, updated and deleted every frame: without
         *  releasing VRAM this runs out of memory after a few frames.
         *  Left half spring green (glTexSubImage2D), right half violet */
        {
            static GLubyte image[128 * 128 * 4];
            static GLubyte half[64 * 128 * 3];
            for (int i = 0; i < 128 * 128; i++)
            {
                image[i * 4 + 0] = 128;
                image[i * 4 + 1] = 0;
                image[i * 4 + 2] = 255;
                image[i * 4 + 3] = 255;
            }
            for (int i = 0; i < 64 * 128; i++)
            {
                half[i * 3 + 0] = 0;
                half[i * 3 + 1] = 255;
                half[i * 3 + 2] = 128;
            }

            GLuint frameTex;
            glGenTextures (1, &frameTex);
            glBindTexture (GL_TEXTURE_2D, frameTex);
            glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA, 128, 128, 0, GL_RGBA,
                          GL_UNSIGNED_BYTE, image);
            glTexSubImage2D (GL_TEXTURE_2D, 0, 0, 0, 64, 128, GL_RGB,
                             GL_UNSIGNED_BYTE, half);

            glEnable (GL_TEXTURE_2D);
            glColor4ub (255, 255, 255, 255);
            glBegin (GL_QUADS);
            glTexCoord2f (0.f, 0.f);
            glVertex2f (480.f, 20.f);
            glTexCoord2f (0.f, 1.f);
            glVertex2f (480.f, 140.f);
            glTexCoord2f (1.f, 1.f);
            glVertex2f (600.f, 140.f);
            glTexCoord2f (1.f, 0.f);
            glVertex2f (600.f, 20.f);
            glEnd ();
            glDisable (GL_TEXTURE_2D);

            glDeleteTextures (1, &frameTex);
        }

        glMatrixMode (GL_PROJECTION);
        glPopMatrix ();

        gl.Renderer->SwapBuffers (gl.Renderer);

        angle += 2.f;
        if (angle >= 360.f)
            angle = 0.f;
    }

    PS2GL_Shutdown ();
    return 0;
}
