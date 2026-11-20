/* SPDX-License-Identifier: MIT */
/*
 * rpos.c - the current raster position (GL 1.1 2.12;
 * docs/plans/gl11-plan.md WP3): glRasterPos (every form derives from
 * glRasterPos4f, tools/gen/gldispatch.py) and glGet's
 * GL_CURRENT_RASTER_* values. A skeleton with the stub behaviour until
 * WP3 builds it.
 */
#include "gl_int.h"

void gli_RasterPos4f(struct gl_context *c, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
    gl_stub_hit(gl_entry_cur);
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

int gl_rpos_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    return 0;
}
