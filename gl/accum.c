/* SPDX-License-Identifier: MIT */
/*
 * accum.c - the accumulation buffer (docs/history/plans/gl11-plan.md WP9,
 * exception E2): glAccum, glClearAccum, glGet's accumulation values.
 *
 * No pixel format has an accumulation buffer (cAccumBits 0: a buffer
 * needs pixel formats of its own, which would change what
 * ChoosePixelFormat and the games' own scoring pick). GL 1.1 says what a
 * context without one does: glAccum is GL_INVALID_OPERATION (4.2.4; here
 * also logged once a context, with the reason), glClearAccum keeps its
 * value for glGet (4.2.3), glClear(GL_ACCUM_BUFFER_BIT) clears nothing
 * (clear.c: the bit is accepted, no buffer is written) and
 * GL_ACCUM_*_BITS are 0 (table 6.20).
 */
#include "gl_int.h"

void gli_Accum(struct gl_context *c, GLenum op, GLfloat value)
{
    (void)value;
    GL_OUTSIDE(c);
    switch (op) {
    case GL_ACCUM: case GL_LOAD: case GL_RETURN: case GL_MULT: case GL_ADD: break;
    default:
        gl_error_enum(c, op, 0);
        return;
    }
    gl_error(c, GL_INVALID_OPERATION);
    if (!(c->logged & GL_LOG_ACCUM)) {
        c->logged |= GL_LOG_ACCUM;
        gl_log("glAccum: no pixel format has an accumulation buffer: GL_INVALID_OPERATION (gl/design.md 12, E2)");
    }
}

/* 4.2.3: each component clamped to [-1, 1] */
static GLfloat clamp1(GLfloat v)
{
    return v < -1.0f ? -1.0f : v > 1.0f ? 1.0f : v;
}

void gli_ClearAccum(struct gl_context *c, GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha)
{
    GL_OUTSIDE(c);
    c->st.clear_accum[0] = clamp1(red);
    c->st.clear_accum[1] = clamp1(green);
    c->st.clear_accum[2] = clamp1(blue);
    c->st.clear_accum[3] = clamp1(alpha);
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

/* tables 6.15 and 6.20: the clear value converts as a colour (6.1.2) */
int gl_accum_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    const GLfloat *a = c->st.clear_accum;
    switch (pname) {
    case GL_ACCUM_CLEAR_VALUE: gl_set4(r, GL_K_COLOR, a[0], a[1], a[2], a[3]); return 1;
    case GL_ACCUM_RED_BITS: case GL_ACCUM_GREEN_BITS: case GL_ACCUM_BLUE_BITS: case GL_ACCUM_ALPHA_BITS:
        gl_set1(r, GL_K_INT, 0);
        return 1;
    }
    return 0;
}
