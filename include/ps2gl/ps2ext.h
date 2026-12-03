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

#ifndef ps2gl_ps2ext_h
#define ps2gl_ps2ext_h

#include <GL/gl.h>

/**
 * PS2 extensions, listed in glGetString(GL_EXTENSIONS). Used to build screen
 * effects (post-processing) out of what the GS can do, the GS has no
 * programmable pixel stage.
 */

/**
 * GL_PS2_screen_texture: a texture whose image is the screen buffer being
 * drawn, to read what was drawn on the screen (e.g. into a render target).
 * Its size is the size of the screen and it follows the double buffering.
 * Reading it while drawing to the screen is undefined.
 */
#define GL_PS2_screen_texture 1

/** The bound texture (GL_TEXTURE_2D) becomes the screen texture */
void glTexImageScreenPS2 (GLenum target);

/**
 * GL_PS2_draw_bounds: the rectangle covered by the primitives drawn between
 * glBeginBoundsPS2 and glEndBoundsPS2, in pixels of the buffer drawn into,
 * from its top-left corner (rows go down, like on the screen; in a render
 * target, row 0 is the first row of the texture).
 */
#define GL_PS2_draw_bounds 1

void glBeginBoundsPS2 (void);

/** rect: x, y, width, height clamped to the buffer. Returns GL_FALSE when
 *  nothing was drawn */
GLboolean glEndBoundsPS2 (GLint *rect);

#endif
