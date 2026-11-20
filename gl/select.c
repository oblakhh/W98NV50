/* SPDX-License-Identifier: MIT */
/*
 * select.c - selection and feedback (GL 1.1 5.2, 5.3;
 * docs/plans/gl11-plan.md WP7): glRenderMode, glSelectBuffer, the name
 * stack, glFeedbackBuffer, glPassThrough, and the draws while the render
 * mode is not GL_RENDER (gl_int.h gl_select_draw). Skeletons with the
 * stub behaviour until WP7 builds them; the render mode stays GL_RENDER,
 * so no draw reaches the hooks.
 */
#include "gl_int.h"

GLint gli_RenderMode(struct gl_context *c, GLenum mode)
{
    gl_stub_hit(gl_entry_cur);
    return 0;
}

void gli_SelectBuffer(struct gl_context *c, GLsizei size, GLuint *buffer)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_FeedbackBuffer(struct gl_context *c, GLsizei size, GLenum type, GLfloat *buffer)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_InitNames(struct gl_context *c)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_LoadName(struct gl_context *c, GLuint name)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_PushName(struct gl_context *c, GLuint name)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_PopName(struct gl_context *c)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_PassThrough(struct gl_context *c, GLfloat token)
{
    gl_stub_hit(gl_entry_cur);
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

void gl_select_draw(struct gl_context *c, GLenum prim, const void *v, u32 n, int wide)
{
}

void gl_select_arrays(struct gl_context *c, GLenum mode, u32 count, GLenum itype, const void *idx, u32 first)
{
}

void gl_select_pixels(struct gl_context *c, GLenum token)
{
}

GLvoid *gl_select_pointer(struct gl_context *c, GLenum pname)
{
    return pname == GL_SELECTION_BUFFER_POINTER ? (GLvoid *)c->sel.sel : (GLvoid *)c->sel.fb;
}

int gl_select_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    return 0;
}
