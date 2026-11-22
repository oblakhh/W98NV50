/* SPDX-License-Identifier: MIT */
/*
 * texcomp.c - compressed textures (GL 1.3 3.8.1, 3.8.3, 6.1.4;
 * docs/plans/gl13-plan.md WP6, exception X3): glCompressedTexImage1D/2D/3D,
 * glCompressedTexSubImage1D/2D/3D, glGetCompressedTexImage. Skeletons with
 * the stub behaviour until WP6 builds them; glext.in hands them out only
 * while GL 1.3 is in force (caps.c gl_caps_core).
 */
#include "gl_int.h"

void gli_CompressedTexImage3D(struct gl_context *c, GLenum target, GLint level, GLenum internalformat, GLsizei width,
                              GLsizei height, GLsizei depth, GLint border, GLsizei imageSize, const GLvoid *data)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_CompressedTexImage2D(struct gl_context *c, GLenum target, GLint level, GLenum internalformat, GLsizei width,
                              GLsizei height, GLint border, GLsizei imageSize, const GLvoid *data)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_CompressedTexImage1D(struct gl_context *c, GLenum target, GLint level, GLenum internalformat, GLsizei width,
                              GLint border, GLsizei imageSize, const GLvoid *data)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_CompressedTexSubImage3D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset,
                                 GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format,
                                 GLsizei imageSize, const GLvoid *data)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_CompressedTexSubImage2D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset,
                                 GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const GLvoid *data)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_CompressedTexSubImage1D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLsizei width,
                                 GLenum format, GLsizei imageSize, const GLvoid *data)
{
    gl_stub_hit(gl_entry_cur);
}

void gli_GetCompressedTexImage(struct gl_context *c, GLenum target, GLint lod, GLvoid *img)
{
    gl_stub_hit(gl_entry_cur);
}
