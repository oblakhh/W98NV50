/* SPDX-License-Identifier: MIT */
/*
 * accum.c - the accumulation buffer (docs/plans/gl11-plan.md WP9,
 * exception E2): glAccum, glClearAccum, glGet's accumulation values.
 * Skeletons with the stub behaviour until WP9 builds them.
 */
#include "gl_int.h"

void gli_Accum(struct gl_context *c, GLenum op, GLfloat value)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_ClearAccum(struct gl_context *c, GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha)
{
    gl_stub_hit(gl_entry_cur);
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

int gl_accum_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    return 0;
}
