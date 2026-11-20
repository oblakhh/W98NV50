/* SPDX-License-Identifier: MIT */
/*
 * attrib.c - the attribute stacks (GL 1.1 6.1.14; docs/plans/gl11-plan.md
 * WP2): glPushAttrib, glPopAttrib, glPushClientAttrib, glPopClientAttrib,
 * their depths for glGet, and gl_drv_copy for DrvCopyContext. Skeletons
 * with the stub behaviour until WP2 builds them; gl_drv_copy refuses, as
 * DrvCopyContext does today.
 */
#include "gl_int.h"

void gli_PushAttrib(struct gl_context *c, GLbitfield mask)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_PopAttrib(struct gl_context *c)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_PushClientAttrib(struct gl_context *c, GLbitfield mask)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_PopClientAttrib(struct gl_context *c)
{
    gl_stub_hit(gl_entry_cur);
}

/* ------------------------------------------------------------ hooks (gl_int.h, gl_drv.h) */

int gl_drv_copy(struct gl_context *src, struct gl_context *dst, u32 mask)
{
    return 1;
}

void gl_attrib_context_fini(struct gl_context *c)
{
}

int gl_attrib_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    return 0;
}
