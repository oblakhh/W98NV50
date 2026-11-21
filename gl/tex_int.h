/* SPDX-License-Identifier: MIT */
/*
 * tex_int.h - what tex.c gives teximage.c (docs/history/plans/gl11-plan.md WP4):
 * the image targets, the image specification shared by glTexImage1D/2D
 * and glCopyTexImage1D/2D, and the texel rows into a level.
 */
#ifndef NV50_GL_TEX_INT_H
#define NV50_GL_TEX_INT_H

#include "gl_int.h"

/* What an image call's target names (GL 1.1 3.8.1, 3.8.2;
 * GL_ARB_texture_cube_map's faces): the object and face, or for a proxy
 * target the context's proxy levels (obj NULL). dims 1 or 2: the call's
 * dimensionality; a target of the other is GL_INVALID_ENUM. */
struct gl_tex_target {
    struct gl_texobj *obj;          /* NULL: a proxy target */
    u32 face;                       /* a cube map's face, +X .. -Z as 0..5 */
    struct gl_tex_image *proxy;     /* the proxy's GL_TEX_LEVELS levels */
    u32 max;                        /* the largest level-0 size of the target */
};
/* 1, or 0 with the error set; proxies: whether proxy targets are allowed */
int gl_tex_target_of(struct gl_context *c, GLenum target, u32 dims, int proxies, struct gl_tex_target *tt);

/* level l of face f of t */
struct gl_tex_image *gl_tex_image_of(struct gl_texobj *t, u32 f, u32 l);

/* the base format (enum gl_base) of an internal format, 0: none (table 3.16) */
u32 gl_tex_base_of(GLint internal);

/* glTexImage1D/2D's work after the entry's own checks (3.8.1): level,
 * internal format, size (w and h with the border, h 1 for 1D), border,
 * format and type checked; proxies recorded or zeroed; the level defined
 * and given a place in the chain; pixels (NULL: none) uploaded through the
 * unpack state. Returns the image when it is in the chain (NULL otherwise
 * or on an error). E4: a border's texels are dropped, logged once. */
struct gl_tex_image *gl_tex_image(struct gl_context *c, u32 dims, GLenum target, GLint level, GLint internal,
                                  GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type,
                                  const GLvoid *pixels);

/* glTexSubImage1D/2D (3.8.2): offsets relative to the interior (a border
 * texel is at -1 and at the interior's size: dropped) */
void gl_tex_subimage(struct gl_context *c, u32 dims, GLenum target, GLint level, GLint x, GLint y, GLsizei w,
                     GLsizei h, GLenum format, GLenum type, const GLvoid *pixels);

/* Texel rows into level l of face fc of t's chain: rows y .. y + h - 1,
 * columns x .. x + w - 1 of the stored format, produced row by row by
 * row(ctx, r, dst) (r from 0; dst takes w texels of the image's storage),
 * staged in the vertex ring and copied raw by the 2D engine after
 * GRAPH_SERIALIZE (tex.c's upload). 0, or 1 if the ring gave nothing. */
typedef void (*gl_tex_row_fn)(void *ctx, u32 r, u8 *dst);
int gl_tex_put_rows(struct gl_texobj *t, u32 fc, u32 l, u32 x, u32 y, u32 w, u32 h, gl_tex_row_fn row, void *ctx);

/* a row of w RGBA bytes (R, G, B, A) into w texels of storage th (table
 * 3.15: L and I from R, A from A) */
void gl_tex_rgba_to_stored(u32 th, const u8 *rgba, u8 *dst, u32 w);
/* a row of w stored texels as RGBA bytes of the image's base format, by
 * GL 1.1's table 6.1 (glGetTexImage): ALPHA (0, 0, 0, A), LUMINANCE (L,
 * 0, 0, 1), LUMINANCE_ALPHA (L, 0, 0, A), INTENSITY (I, 0, 0, 1), RGB (R,
 * G, B, 1), RGBA */
void gl_tex_stored_to_rgba(u32 th, u32 base, const u8 *src, u8 *rgba, u32 w);

/* glCopyTex*'s path (teximage.c): 0 the blit where it applies, 1 the
 * read-back always (host tests compare the two) */
extern u32 gl_tex_copy_path;

#endif /* NV50_GL_TEX_INT_H */
