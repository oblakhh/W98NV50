/* SPDX-License-Identifier: MIT */
/*
 * index.c - colour index (docs/history/plans/gl11-plan.md WP9, exception E1):
 * glIndex (every form derives from glIndexf, tools/gen/gldispatch.py),
 * glIndexMask, glClearIndex, glGet's index values.
 *
 * No pixel format is colour-index (caps.c, gl32's pixel formats): every
 * context is an RGBA one, and in an RGBA context GL keeps the index state
 * without using it (GL 1.1 2.7: the current index; 4.2.2: the index
 * write mask; 4.2.3: the clear index; 4.1.9: GL_INDEX_LOGIC_OP, a cap
 * state.c records). So the calls set what glGet answers and nothing draws
 * with it: no error, no log line. GL_INDEX_BITS is 0 and GL_INDEX_MODE
 * false; GL_RGBA_MODE is get.c's. The other index state of GL 1.1 lives
 * with its group: GL_FOG_INDEX (state.c), GL_COLOR_INDEXES (light.c), the
 * index array (arrays.c), the index transfer and maps (pixel.c), the
 * raster index (rpos.c).
 */
#include "gl_int.h"

/* 2.7: the current index, a float as given (Index{d,f,i,s,ub} are not
 * normalised); allowed between glBegin and glEnd like every current value */
void gli_Indexf(struct gl_context *c, GLfloat c_)
{
    c->index = c_;
}

/* 4.2.3: kept as given; in colour-index mode the clear would take its
 * integer part masked to the index bits (none here) */
void gli_ClearIndex(struct gl_context *c, GLfloat c_)
{
    GL_OUTSIDE(c);
    c->st.clear_index = c_;
}

/* 4.2.2 */
void gli_IndexMask(struct gl_context *c, GLuint mask)
{
    GL_OUTSIDE(c);
    c->st.index_mask = mask;
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

/* tables 6.5, 6.15, 6.19, 6.20: the index is rounded by glGetIntegerv
 * (6.1.2: not a colour component), the mask exact */
int gl_index_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    switch (pname) {
    case GL_CURRENT_INDEX: gl_set1(r, GL_K_INT, c->index); return 1;
    case GL_INDEX_CLEAR_VALUE: gl_set1(r, GL_K_INT, c->st.clear_index); return 1;
    case GL_INDEX_WRITEMASK: gl_set1(r, GL_K_ENUM, c->st.index_mask); return 1;
    case GL_INDEX_BITS: gl_set1(r, GL_K_INT, 0); return 1;
    case GL_INDEX_MODE: gl_set1(r, GL_K_ENUM, GL_FALSE); return 1;
    }
    return 0;
}
