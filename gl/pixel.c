/* SPDX-License-Identifier: MIT */
/*
 * pixel.c - the pixel core (GL 1.1 3.6, 4.3.2; docs/plans/gl11-plan.md
 * WP3 milestone 3.1): glPixelStore, glPixelTransfer, glPixelMap and
 * glGetPixelMap, the unpack and pack of pixel rectangles with the transfer
 * operations, glGet's pixel transfer, map size and zoom values.
 *
 * glPixelStorei is state.c's, moved here unchanged (the alignments; a row
 * length, a skip, swap bytes or LSB first other than 0 is refused); the
 * rest are skeletons with the stub behaviour until WP3 builds them.
 */
#include "gl_int.h"

void gli_PixelStorei(struct gl_context *c, GLenum pname, GLint param)
{
    GL_OUTSIDE(c);
    switch (pname) {
    case GL_PACK_ALIGNMENT:
    case GL_UNPACK_ALIGNMENT:
        if (param != 1 && param != 2 && param != 4 && param != 8) {
            gl_error(c, GL_INVALID_VALUE);
            return;
        }
        if (pname == GL_PACK_ALIGNMENT) c->pack.alignment = param;
        else c->unpack.alignment = param;
        return;
    case GL_PACK_ROW_LENGTH: case GL_PACK_SKIP_ROWS: case GL_PACK_SKIP_PIXELS: case GL_PACK_SWAP_BYTES:
    case GL_PACK_LSB_FIRST: case GL_UNPACK_ROW_LENGTH: case GL_UNPACK_SKIP_ROWS: case GL_UNPACK_SKIP_PIXELS:
    case GL_UNPACK_SWAP_BYTES: case GL_UNPACK_LSB_FIRST:
        if (param < 0) {
            gl_error(c, GL_INVALID_VALUE);
            return;
        }
        if (param == 0) return;         /* the initial value: what gl/ does anyway */
        /* G19 (plan 5.4): row lengths and skips are not implemented yet */
        gl_error(c, GL_INVALID_OPERATION);
        if (!(c->logged & GL_LOG_PIXSTORE)) {
            c->logged |= GL_LOG_PIXSTORE;
            gl_log("glPixelStorei(0x%x, %d) not implemented", pname, param);
        }
        return;
    default:
        gl_error(c, GL_INVALID_ENUM);
    }
}

void gli_PixelTransferf(struct gl_context *c, GLenum pname, GLfloat param)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_PixelMapfv(struct gl_context *c, GLenum map, GLint mapsize, const GLfloat *values)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_PixelMapuiv(struct gl_context *c, GLenum map, GLint mapsize, const GLuint *values)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_PixelMapusv(struct gl_context *c, GLenum map, GLint mapsize, const GLushort *values)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_GetPixelMapfv(struct gl_context *c, GLenum map, GLfloat *values)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_GetPixelMapuiv(struct gl_context *c, GLenum map, GLuint *values)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_GetPixelMapusv(struct gl_context *c, GLenum map, GLushort *values)
{
    gl_stub_hit(gl_entry_cur);
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

void gl_pixel_context_fini(struct gl_context *c)
{
}

int gl_pixel_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    return 0;
}
