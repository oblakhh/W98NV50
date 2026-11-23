/* SPDX-License-Identifier: MIT */
/*
 * texcomp.c - compressed textures (GL 1.3 3.8.1, 3.8.3, 6.1.3, 6.1.4;
 * docs/history/plans/gl13-plan.md WP6, exception X3): glCompressedTexImage1D/2D/3D,
 * glCompressedTexSubImage1D/2D/3D, glGetCompressedTexImage, the generic
 * compressed internal formats of glTexImage* and glCopyTexImage*,
 * GL_NUM_COMPRESSED_TEXTURE_FORMATS and GL_COMPRESSED_TEXTURE_FORMATS.
 * glext.in hands the entries out only while GL 1.3 is in force (caps.c
 * gl_caps_core), and the generic formats are internal formats only then.
 *
 * GL 1.3 defines no specific compressed format (table 3.17 is empty) and
 * neither does gl/: the format table below has no row, so
 * GL_NUM_COMPRESSED_TEXTURE_FORMATS is 0 (1.3's minimum) and
 * GL_COMPRESSED_TEXTURE_FORMATS has no value. What follows from it is
 * 1.3's letter, not a deviation:
 *
 * - a generic compressed internal format (table 3.18) finds no specific
 *   format and is replaced by its base internal format (3.8.1): the level
 *   is stored as glTexImage stores that base format, uncompressed, and
 *   GL_TEXTURE_INTERNAL_FORMAT answers the base format (gl_tc_internal);
 *   GL_TEXTURE_COMPRESSED is false (teximage.c's level parameters);
 * - glCompressedTexImage* and glCompressedTexSubImage* name a format
 *   that is not in the table: GL_INVALID_ENUM after the checks of the
 *   target, level and sizes (the generic formats are named by 3.8.3 as
 *   INVALID_ENUM; any other value is not a specific compressed format);
 * - no level is compressed: glGetCompressedTexImage and
 *   GL_TEXTURE_COMPRESSED_IMAGE_SIZE are GL_INVALID_OPERATION (6.1.3,
 *   6.1.4; the latter also on every proxy).
 *
 * The table is laid out for a later S3TC row (parked: docs/history.md
 * "Overturned and parked"; the card samples DXT1/3/5, g3d_tex.h
 * G3D_TF_DXT*): a row names the GL format, its base format, the storage,
 * its block and the dimensionalities it takes. Such a row would add the
 * image size check (3.8.3: GL_INVALID_VALUE when imageSize is not the
 * blocks' size), a raw upload of the blocks into the chain, its read-back
 * for glGetCompressedTexImage and an answer in GL_TEXTURE_COMPRESSED;
 * nothing of that is written while no row exists.
 *
 * Display lists: the six image commands are compiled as themselves with
 * imageSize bytes of the data (list.c), so their error comes at the run;
 * glGetCompressedTexImage is executed when called (gl_list.in: now).
 */
#include "tex_int.h"

/* a specific compressed internal format gl/ supports (1.3 table 3.17) */
struct gl_tc_format {
    GLenum format;                  /* the GL value; 0 ends the table */
    u8 base;                        /* enum gl_base */
    u8 tf;                          /* the storage, G3D_TF_* */
    u8 bw, bh;                      /* the block in texels */
    u8 bbytes;                      /* bytes a block */
    u8 dims;                        /* the dimensionalities it takes, GL_TT_* (S3TC: 2D and cube faces) */
};

/* no row (X3); a row here is enumerated by GL_COMPRESSED_TEXTURE_FORMATS
 * when it is fit for general-purpose use (3.8.1) */
static const struct gl_tc_format gl_tc_formats[] = {
    { 0, 0, 0, 0, 0, 0, 0 },
};

static const struct gl_tc_format *tc_find(GLenum f)
{
    u32 i;
    for (i = 0; gl_tc_formats[i].format; i++)
        if (gl_tc_formats[i].format == f) return &gl_tc_formats[i];
    return NULL;
}

/* table 3.18: the base format of a generic compressed internal format,
 * 0 for any other value or while GL 1.3 is not in force */
u32 gl_tc_generic_base(GLint f)
{
    if (!gl_caps_core(13)) return GL_BASE_NONE;
    switch (f) {
    case GL_COMPRESSED_ALPHA: return GL_BASE_ALPHA;
    case GL_COMPRESSED_LUMINANCE: return GL_BASE_LUMINANCE;
    case GL_COMPRESSED_LUMINANCE_ALPHA: return GL_BASE_LUMINANCE_ALPHA;
    case GL_COMPRESSED_INTENSITY: return GL_BASE_INTENSITY;
    case GL_COMPRESSED_RGB: return GL_BASE_RGB;
    case GL_COMPRESSED_RGBA: return GL_BASE_RGBA;
    }
    return GL_BASE_NONE;
}

/* 3.8.1: the internal format a level is given for internal format f. A
 * generic compressed format becomes a specific one of the same base
 * format the table offers for general use, or (none) the base format
 * itself; every other value stays */
GLint gl_tc_internal(GLint f)
{
    static const GLint base_enum[] = { 0, GL_ALPHA, GL_LUMINANCE, GL_LUMINANCE_ALPHA, GL_INTENSITY, GL_RGB, GL_RGBA };
    u32 b = gl_tc_generic_base(f), i;
    if (!b) return f;
    for (i = 0; gl_tc_formats[i].format; i++)
        if (gl_tc_formats[i].base == b) return (GLint)gl_tc_formats[i].format;
    return base_enum[b];
}

/* whether a level is stored compressed: never (no row) */
int gl_tc_level_compressed(const struct gl_tex_image *im)
{
    return tc_find((GLenum)im->internal) != NULL && im->w != 0;
}

/* glGet's GL_NUM_COMPRESSED_TEXTURE_FORMATS and GL_COMPRESSED_TEXTURE_FORMATS
 * (1.3 table 6.26; while GL 1.3 is in force) */
int gl_texcomp_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    u32 n;
    (void)c;
    if (!gl_caps_core(13)) return 0;
    for (n = 0; gl_tc_formats[n].format; n++)
        ;
    if (pname == GL_NUM_COMPRESSED_TEXTURE_FORMATS) {
        gl_set1(r, GL_K_INT, (GLdouble)n);
        return 1;
    }
    if (pname == GL_COMPRESSED_TEXTURE_FORMATS) {
        u32 i;
        r->kind = GL_K_ENUM;
        r->n = n < 16u ? n : 16u;       /* gl_val holds 16 */
        for (i = 0; i < r->n; i++) r->v[i] = gl_tc_formats[i].format;
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ the commands */

/* The checks every image command makes first (3.8.3: target, level,
 * internalformat, width, height, depth and border "have the same meaning"
 * as in glTexImage*): the target of the call's dimensionality (proxies for
 * the image commands, not for the sub-image ones), the level, sizes and
 * imageSize not negative, a border of 0 or 1. Then the format: one not in
 * the table is GL_INVALID_ENUM, one in it that the target's dimensionality
 * does not take GL_INVALID_OPERATION (3.8.3's format restrictions). 1: all
 * passed (a row's work would follow), 0: the error is set */
static int tc_check(struct gl_context *c, u32 dims, GLenum target, GLint level, GLenum format, GLsizei w, GLsizei h,
                    GLsizei d, GLint border, GLsizei size, int proxies)
{
    struct gl_tex_target tt;
    const struct gl_tc_format *f;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    if (!gl_tex_target_of(c, target, 1u << (dims - 1u), proxies, &tt)) return 0;
    if (!gl_tex_level_ok(&tt, level) || w < 0 || h < 0 || d < 0 || border < 0 || border > 1 || size < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return 0;
    }
    if (!(f = tc_find(format))) {
        gl_error(c, GL_INVALID_ENUM);
        return 0;
    }
    if (!(f->dims & (1u << (dims - 1u)))) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    return 1;
}

/* where a row's specification and upload would go (none can come here) */
static void tc_unreached(struct gl_context *c)
{
    gl_error(c, GL_INVALID_OPERATION);
}

void gli_CompressedTexImage3D(struct gl_context *c, GLenum target, GLint level, GLenum internalformat, GLsizei width,
                              GLsizei height, GLsizei depth, GLint border, GLsizei imageSize, const GLvoid *data)
{
    (void)data;
    if (tc_check(c, 3, target, level, internalformat, width, height, depth, border, imageSize, 1)) tc_unreached(c);
}

void gli_CompressedTexImage2D(struct gl_context *c, GLenum target, GLint level, GLenum internalformat, GLsizei width,
                              GLsizei height, GLint border, GLsizei imageSize, const GLvoid *data)
{
    (void)data;
    if (tc_check(c, 2, target, level, internalformat, width, height, 1, border, imageSize, 1)) tc_unreached(c);
}

void gli_CompressedTexImage1D(struct gl_context *c, GLenum target, GLint level, GLenum internalformat, GLsizei width,
                              GLint border, GLsizei imageSize, const GLvoid *data)
{
    (void)data;
    if (tc_check(c, 1, target, level, internalformat, width, 1, 1, border, imageSize, 1)) tc_unreached(c);
}

/* 3.8.3: a sub-image's offsets are any (a row would demand -border and
 * the level's whole size: GL_INVALID_OPERATION), its format must be the
 * level's (GL_INVALID_OPERATION); before that the same checks without
 * proxies and without a border */
void gli_CompressedTexSubImage3D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset,
                                 GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format,
                                 GLsizei imageSize, const GLvoid *data)
{
    (void)xoffset, (void)yoffset, (void)zoffset, (void)data;
    if (tc_check(c, 3, target, level, format, width, height, depth, 0, imageSize, 0)) tc_unreached(c);
}

void gli_CompressedTexSubImage2D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset,
                                 GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const GLvoid *data)
{
    (void)xoffset, (void)yoffset, (void)data;
    if (tc_check(c, 2, target, level, format, width, height, 1, 0, imageSize, 0)) tc_unreached(c);
}

void gli_CompressedTexSubImage1D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLsizei width,
                                 GLenum format, GLsizei imageSize, const GLvoid *data)
{
    (void)xoffset, (void)data;
    if (tc_check(c, 1, target, level, format, width, 1, 1, 0, imageSize, 0)) tc_unreached(c);
}

/* 6.1.4: glGetTexImage's targets (no proxy) and levels; a level stored
 * uncompressed (every level: no row) is GL_INVALID_OPERATION and nothing
 * is written */
void gli_GetCompressedTexImage(struct gl_context *c, GLenum target, GLint lod, GLvoid *img)
{
    struct gl_tex_target tt;
    (void)img;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if (!gl_tex_target_of(c, target, GL_TT_ANY, 0, &tt)) return;
    if (!gl_tex_level_ok(&tt, lod)) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (!gl_tc_level_compressed(gl_tex_image_of(tt.obj, tt.face, (u32)lod))) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    tc_unreached(c);
}
