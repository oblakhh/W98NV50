/* SPDX-License-Identifier: MIT */
/*
 * eval.c - evaluators (GL 1.1 5.1; docs/plans/gl11-plan.md WP6): glMap1,
 * glMap2, glMapGrid, glEvalCoord (the d and v forms derive from the f
 * ones, tools/gen/gldispatch.py), glEvalPoint, glEvalMesh, glGetMap, and
 * glGet's grid values. The map enables are gl_state.eval_en (state.c
 * keeps them). Skeletons with the stub behaviour until WP6 builds them.
 */
#include "gl_int.h"

void gli_Map1d(struct gl_context *c, GLenum target, GLdouble u1, GLdouble u2, GLint stride, GLint order,
               const GLdouble *points)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_Map1f(struct gl_context *c, GLenum target, GLfloat u1, GLfloat u2, GLint stride, GLint order,
               const GLfloat *points)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_Map2d(struct gl_context *c, GLenum target, GLdouble u1, GLdouble u2, GLint ustride, GLint uorder,
               GLdouble v1, GLdouble v2, GLint vstride, GLint vorder, const GLdouble *points)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_Map2f(struct gl_context *c, GLenum target, GLfloat u1, GLfloat u2, GLint ustride, GLint uorder,
               GLfloat v1, GLfloat v2, GLint vstride, GLint vorder, const GLfloat *points)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_MapGrid1f(struct gl_context *c, GLint un, GLfloat u1, GLfloat u2)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_MapGrid2f(struct gl_context *c, GLint un, GLfloat u1, GLfloat u2, GLint vn, GLfloat v1, GLfloat v2)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_EvalCoord1f(struct gl_context *c, GLfloat u)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_EvalCoord2f(struct gl_context *c, GLfloat u, GLfloat v)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_EvalPoint1(struct gl_context *c, GLint i)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_EvalPoint2(struct gl_context *c, GLint i, GLint j)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_EvalMesh1(struct gl_context *c, GLenum mode, GLint i1, GLint i2)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_EvalMesh2(struct gl_context *c, GLenum mode, GLint i1, GLint i2, GLint j1, GLint j2)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_GetMapdv(struct gl_context *c, GLenum target, GLenum query, GLdouble *v)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_GetMapfv(struct gl_context *c, GLenum target, GLenum query, GLfloat *v)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_GetMapiv(struct gl_context *c, GLenum target, GLenum query, GLint *v)
{
    gl_stub_hit(gl_entry_cur);
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

void gl_eval_context_fini(struct gl_context *c)
{
}

int gl_eval_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    return 0;
}
