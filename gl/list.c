/* SPDX-License-Identifier: MIT */
/*
 * list.c - display lists (GL 1.1 5.4; docs/plans/gl11-plan.md WP1):
 * glNewList, glEndList, glCallList(s), glGenLists, glDeleteLists,
 * glIsList, glListBase, the list names shared by DrvShareLists, and
 * glGet's GL_LIST_* values.
 *
 * Until WP1 builds them: glNewList, glEndList, glGenLists and glListBase
 * are skeletons with the stub behaviour (GL_INVALID_OPERATION, the name
 * logged once), so no list is ever defined; glCallList(s), glIsList and
 * glDeleteLists answer for lists that are not defined (moved here from
 * state.c unchanged).
 */
#include "gl_int.h"

void gli_NewList(struct gl_context *c, GLuint list, GLenum mode)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_EndList(struct gl_context *c)
{
    gl_stub_hit(gl_entry_cur);
}

GLuint gli_GenLists(struct gl_context *c, GLsizei range)
{
    gl_stub_hit(gl_entry_cur);
    return 0;
}

void gli_ListBase(struct gl_context *c, GLuint base)
{
    gl_stub_hit(gl_entry_cur);
}

/* ------------------------------------------------------------ calling lists (none is defined) */

/* Display lists are not implemented (plan G12): glNewList and glGenLists
 * are stubs, so no list is ever defined. Calling a list that is not
 * defined does nothing and is no error (GL 1.1 5.4), between glBegin and
 * glEnd too, so glCallList and glCallLists are accepted, logged once a
 * context. Quake III calls glCallList for a surface type no shipped map
 * has (code/renderer/tr_surface.c RB_SurfaceDisplayList). */
static void no_list(struct gl_context *c, const char *what)
{
    if (!(c->logged & GL_LOG_LISTS)) {
        c->logged |= GL_LOG_LISTS;
        gl_log("%s: no display list is defined (display lists are not implemented): nothing called", what);
    }
}

void gli_CallList(struct gl_context *c, GLuint list)
{
    (void)list;
    no_list(c, "glCallList");
}

/* the lists are not read: none of them could name a list */
void gli_CallLists(struct gl_context *c, GLsizei n, GLenum type, const GLvoid *lists)
{
    (void)lists;
    if (n < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    switch (type) {
    case GL_BYTE: case GL_UNSIGNED_BYTE: case GL_SHORT: case GL_UNSIGNED_SHORT: case GL_INT: case GL_UNSIGNED_INT:
    case GL_FLOAT: case GL_2_BYTES: case GL_3_BYTES: case GL_4_BYTES:
        break;
    default:
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (n) no_list(c, "glCallLists");
}

GLboolean gli_IsList(struct gl_context *c, GLuint list)
{
    (void)list;
    if (c->in_begin) gl_error(c, GL_INVALID_OPERATION);
    return GL_FALSE;
}

/* names that are no lists are ignored (5.4) */
void gli_DeleteLists(struct gl_context *c, GLuint list, GLsizei range)
{
    (void)list;
    GL_OUTSIDE(c);
    if (range < 0) gl_error(c, GL_INVALID_VALUE);
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

int gl_list_context_init(struct gl_context *c)
{
    return 0;
}

void gl_list_context_fini(struct gl_context *c)
{
}

int gl_list_share(struct gl_context *a, struct gl_context *b)
{
    return 0;
}

int gl_list_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    return 0;
}
