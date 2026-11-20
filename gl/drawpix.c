/* SPDX-License-Identifier: MIT */
/*
 * drawpix.c - pixel rectangles (GL 1.1 3.6.4, 3.7, 4.3.3;
 * docs/plans/gl11-plan.md WP3): glBitmap, glDrawPixels, glCopyPixels,
 * glPixelZoom. Skeletons with the stub behaviour until WP3 builds them.
 */
#include "gl_int.h"

void gli_Bitmap(struct gl_context *c, GLsizei width, GLsizei height, GLfloat xorig, GLfloat yorig, GLfloat xmove,
                GLfloat ymove, const GLubyte *bitmap)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_DrawPixels(struct gl_context *c, GLsizei width, GLsizei height, GLenum format, GLenum type,
                    const GLvoid *pixels)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_CopyPixels(struct gl_context *c, GLint x, GLint y, GLsizei width, GLsizei height, GLenum type)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_PixelZoom(struct gl_context *c, GLfloat xfactor, GLfloat yfactor)
{
    gl_stub_hit(gl_entry_cur);
}
