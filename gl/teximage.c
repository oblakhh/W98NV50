/* SPDX-License-Identifier: MIT */
/*
 * teximage.c - the texture image commands beyond glTexImage2D and
 * glTexSubImage2D (GL 1.1 3.8.1-3.8.3, 6.1.3; docs/plans/gl11-plan.md
 * WP4): 1D textures, glCopyTexImage1D/2D, glCopyTexSubImage1D/2D,
 * glGetTexImage, glGetTexLevelParameter, and glGet's
 * GL_TEXTURE_BINDING_1D. Skeletons with the stub behaviour until WP4
 * builds them.
 */
#include "gl_int.h"

void gli_TexImage1D(struct gl_context *c, GLenum target, GLint level, GLint components, GLsizei width,
                    GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_TexSubImage1D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLsizei width,
                       GLenum format, GLenum type, const GLvoid *pixels)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_CopyTexImage1D(struct gl_context *c, GLenum target, GLint level, GLenum internalFormat, GLint x, GLint y,
                        GLsizei width, GLint border)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_CopyTexImage2D(struct gl_context *c, GLenum target, GLint level, GLenum internalFormat, GLint x, GLint y,
                        GLsizei width, GLsizei height, GLint border)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_CopyTexSubImage1D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint x, GLint y,
                           GLsizei width)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_CopyTexSubImage2D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x,
                           GLint y, GLsizei width, GLsizei height)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_GetTexImage(struct gl_context *c, GLenum target, GLint level, GLenum format, GLenum type, GLvoid *pixels)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_GetTexLevelParameterfv(struct gl_context *c, GLenum target, GLint level, GLenum pname, GLfloat *params)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_GetTexLevelParameteriv(struct gl_context *c, GLenum target, GLint level, GLenum pname, GLint *params)
{
    gl_stub_hit(gl_entry_cur);
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

int gl_teximage_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    return 0;
}
