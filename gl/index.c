/* SPDX-License-Identifier: MIT */
/*
 * index.c - colour index (docs/plans/gl11-plan.md WP9, exception E1):
 * glIndex (every form derives from glIndexf, tools/gen/gldispatch.py),
 * glIndexMask, glClearIndex, glGet's index values. Skeletons with the stub
 * behaviour until WP9 builds them.
 */
#include "gl_int.h"

void gli_Indexf(struct gl_context *c, GLfloat c_)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_ClearIndex(struct gl_context *c, GLfloat c_)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_IndexMask(struct gl_context *c, GLuint mask)
{
    gl_stub_hit(gl_entry_cur);
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

int gl_index_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    return 0;
}
