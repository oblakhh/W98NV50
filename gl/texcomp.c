/* SPDX-License-Identifier: MIT */
/*
 * texcomp.c - compressed textures (GL 1.3 3.8.1, 3.8.3, 6.1.3, 6.1.4;
 * GL_ARB_texture_compression, GL_EXT_texture_compression_s3tc, GL_S3_s3tc;
 * docs/history/plans/gl13-plan.md WP6, docs/history/plans/s3tc-plan.md WP2):
 * glCompressedTexImage1D/2D/3D, glCompressedTexSubImage1D/2D/3D,
 * glGetCompressedTexImage, the specific and generic compressed internal
 * formats of glTexImage* and glCopyTexImage*, GL_TEXTURE_COMPRESSED's
 * answer and the image size, GL_NUM_COMPRESSED_TEXTURE_FORMATS and
 * GL_COMPRESSED_TEXTURE_FORMATS. glext.in hands the entries out only while
 * GL 1.3 is in force (caps.c gl_caps_core; their ARB names while
 * GL_ARB_texture_compression is), and the generic formats are internal
 * formats only then.
 *
 * The specific formats (the table below; docs/history/plans/s3tc-plan.md 2): the
 * four of GL_EXT_texture_compression_s3tc and GL_S3_s3tc's four names over
 * the RGB DXT1 and DXT3 storages, each in force while its caps.c row is
 * (gl_has_s3tc, gl_has_s3names; reported, or pending under
 * GL_OPT_EXT_TEST). A row not in force is not a format at all: its value is
 * GL_INVALID_ENUM in the compressed commands and GL_INVALID_VALUE as an
 * internal format, as before S3TC (exception X3's letter).
 *
 * - glCompressedTexImage2D of a format in force: GL_TEXTURE_2D, the six
 *   cube-map faces and both 2D proxies; the level, sizes and proxies
 *   checked and defined as glTexImage2D does (3.8.3: they "have the same
 *   meaning"; tex.c gl_tex_image), border 0 (else GL_INVALID_OPERATION,
 *   the extension), imageSize ceil(w / 4) ceil(h / 4) blocks of 8 or 16
 *   bytes (else GL_INVALID_VALUE: the appendix's size; Unreal Tournament
 *   436 and Deus Ex pass w * h / 2 for DXT1, which is right while both
 *   sides are 4 or more, docs/software.md); the blocks copied raw into the
 *   level (tex.c gl_tex_put_blocks), no pixel store applying;
 * - glCompressedTexSubImage2D: the level defined with that very format
 *   (GL_INVALID_OPERATION), inside it (GL_INVALID_VALUE), at block offsets
 *   with sizes of whole blocks or reaching the level's edge (the
 *   extension's rule, GL_INVALID_OPERATION), imageSize the rectangle's
 *   blocks (GL_INVALID_VALUE); the blocks replaced, every other block kept;
 * - glCompressedTexImage1D/3D and glCompressedTexSubImage1D/3D take no
 *   format: an S3TC format is GL_INVALID_ENUM there (the extension's
 *   Errors), as is every other value (3.8.3: the generic formats; anything
 *   else is no specific compressed format);
 * - glGetCompressedTexImage of a level stored compressed: its blocks read
 *   back raw (tex.c gl_tex_get_rows) and written tightly, no pack state
 *   (6.1.4: GL_TEXTURE_COMPRESSED_IMAGE_SIZE bytes); an uncompressed level
 *   is GL_INVALID_OPERATION and nothing is written;
 * - glTexImage2D, glCopyTexImage2D (teximage.c) and their sub-image calls
 *   into a level of S3TC blocks: the image made RGBA bytes by the pixel
 *   core (the unpack state and the transfer operations, as for any internal
 *   format; a copy's pixels as glCopyPixels reads them), encoded a row of
 *   blocks at a time by dxtc.c and uploaded (gl_tc_put_rgba; the plan's
 *   D1). 1D, 3D and bordered images of an S3TC internal format are stored
 *   as its base format, uncompressed (3.8.1: "can not support images
 *   compressed in the chosen internal format for any reason (e.g., ... 3D
 *   textures or borders)"; the plan's D7), and answer the base format;
 * - glTexSubImage2D and glCopyTexSubImage2D into an S3TC level follow the
 *   extension's amendment of 3.8.2 (gl_tc_sub_ok): GL_INVALID_OPERATION when
 *   an offset is no multiple of 4, or, unless both offsets are 0, a size is
 *   no multiple of 4 and does not reach the level's edge. So every block the
 *   rectangle touches lies inside it but at the level's edge and in the
 *   last block column or row of a rectangle at (0, 0): such a block is
 *   encoded from the rectangle's texels alone (dxtc.h's repetition), and its
 *   texels outside the rectangle are undefined, as the extension leaves them
 *   ("the contents of any 4x4 block ... that does not intersect the area
 *   being modified are preserved");
 * - the generic formats (table 3.18): while GL_EXT_texture_compression_s3tc
 *   is in force GL_COMPRESSED_RGB becomes GL_COMPRESSED_RGB_S3TC_DXT1_EXT
 *   and GL_COMPRESSED_RGBA GL_COMPRESSED_RGBA_S3TC_DXT5_EXT (the plan's D2,
 *   Mesa's st_format.c choice), which GL_TEXTURE_INTERNAL_FORMAT answers
 *   (3.8.1: "its value is replaced by the symbolic constant for a specific
 *   compressed internal format"); the other four, and both before the row,
 *   by their base formats (3.8.1: "If no specific compressed format is
 *   available"). The choice depends on the call's dimensionality and border
 *   only, never on other state or the data (3.8.1's invariance);
 * - GL_NUM_COMPRESSED_TEXTURE_FORMATS counts the rows in force fit for
 *   general use (3.8.1): RGB DXT1, DXT3, DXT5; RGBA DXT1's one bit of
 *   alpha is not (Mesa's reading), nor are the S3 names (aliases).
 *
 * GL 1.4's GL_GENERATE_MIPMAP (genmip.c): glCompressedTexImage2D of the
 * base level generates the levels below it from the client's blocks
 * (decoded by the card's rule: no read-back), glCompressedTexSubImage2D
 * from the level read back.
 *
 * Display lists: the six image commands are compiled as themselves with
 * imageSize bytes of the data (list.c), so their errors come at the run,
 * and so does a proxy target's (GL 1.3 5.4 executes only glTexImage* of a
 * proxy at once; Mesa also glCompressedTexImage2D of GL_PROXY_TEXTURE_2D);
 * glGetCompressedTexImage is executed when called (gl_list.in: now).
 */
#include "tex_int.h"
#include "dxtc.h"

/* a specific compressed internal format gl/ supports (1.3 table 3.17) */
struct gl_tc_format {
    GLenum format;                  /* the GL value; 0 ends the table */
    u8 base;                        /* enum gl_base */
    u8 th;                          /* the storage, enum gl_th (tex.c gl_tex_fmt: its G3D_TF_*) */
    u8 bw, bh;                      /* the block in texels */
    u8 bbytes;                      /* bytes a block */
    u8 dims;                        /* the dimensionalities it takes, GL_TT_* (S3TC: 2D and cube faces) */
    u8 general;                     /* fit for general-purpose use (3.8.1): in GL_COMPRESSED_TEXTURE_FORMATS */
    u8 row;                         /* the caps.c row that must be in force, TC_ROW_* */
};
#define TC_ROW_EXT 1u               /* GL_EXT_texture_compression_s3tc (gl_has_s3tc) */
#define TC_ROW_S3  2u               /* GL_S3_s3tc (gl_has_s3names) */

/* docs/history/plans/s3tc-plan.md 2: the four formats of GL_EXT_texture_compression_s3tc
 * (RGBA DXT1 not for general use: one bit of alpha, Mesa's reading), then
 * GL_S3_s3tc's names as aliases of the RGB DXT1 and DXT3 storages (D3:
 * Mesa's mapping; never listed) */
static const struct gl_tc_format gl_tc_formats[] = {
    { GL_COMPRESSED_RGB_S3TC_DXT1_EXT, GL_BASE_RGB, GL_TH_DXT1_RGB, 4, 4, 8, GL_TT_2D, 1, TC_ROW_EXT },
    { GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, GL_BASE_RGBA, GL_TH_DXT1, 4, 4, 8, GL_TT_2D, 0, TC_ROW_EXT },
    { GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, GL_BASE_RGBA, GL_TH_DXT3, 4, 4, 16, GL_TT_2D, 1, TC_ROW_EXT },
    { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_BASE_RGBA, GL_TH_DXT5, 4, 4, 16, GL_TT_2D, 1, TC_ROW_EXT },
    { GL_RGB_S3TC, GL_BASE_RGB, GL_TH_DXT1_RGB, 4, 4, 8, GL_TT_2D, 0, TC_ROW_S3 },
    { GL_RGB4_S3TC, GL_BASE_RGB, GL_TH_DXT1_RGB, 4, 4, 8, GL_TT_2D, 0, TC_ROW_S3 },
    { GL_RGBA_S3TC, GL_BASE_RGBA, GL_TH_DXT3, 4, 4, 16, GL_TT_2D, 0, TC_ROW_S3 },
    { GL_RGBA4_S3TC, GL_BASE_RGBA, GL_TH_DXT3, 4, 4, 16, GL_TT_2D, 0, TC_ROW_S3 },
    { 0, 0, 0, 0, 0, 0, 0, 0, 0 },
};

/* is a row in force: its caps.c row reported (or pending under GL_OPT_EXT_TEST) */
static int tc_in_force(const struct gl_tc_format *f)
{
    return f->row == TC_ROW_EXT ? gl_has_s3tc() : f->row == TC_ROW_S3 ? gl_has_s3names() : 0;
}

static const struct gl_tc_format *tc_find(GLenum f)
{
    u32 i;
    for (i = 0; gl_tc_formats[i].format; i++)
        if (gl_tc_formats[i].format == f) return tc_in_force(&gl_tc_formats[i]) ? &gl_tc_formats[i] : NULL;
    return NULL;
}

/* the bytes of a w x h image of format f: ceil(w / 4) ceil(h / 4) blocks
 * (the extension's appendix) */
static u64 tc_size(const struct gl_tc_format *f, u32 w, u32 h)
{
    return (u64)((w + f->bw - 1u) / f->bw) * ((h + f->bh - 1u) / f->bh) * f->bbytes;
}

/* table 3.18's six generic formats: the base format and, while the row
 * of GL_EXT_texture_compression_s3tc is in force, the specific format the
 * GL chooses for them (the plan's D2; Mesa's st_format.c: RGB DXT1 and
 * DXT5); 0: none (no S3TC format has the other four's base formats) */
static const struct { GLint generic; u8 base; GLenum specific; } tc_generic[6] = {
    { GL_COMPRESSED_ALPHA, GL_BASE_ALPHA, 0 },
    { GL_COMPRESSED_LUMINANCE, GL_BASE_LUMINANCE, 0 },
    { GL_COMPRESSED_LUMINANCE_ALPHA, GL_BASE_LUMINANCE_ALPHA, 0 },
    { GL_COMPRESSED_INTENSITY, GL_BASE_INTENSITY, 0 },
    { GL_COMPRESSED_RGB, GL_BASE_RGB, GL_COMPRESSED_RGB_S3TC_DXT1_EXT },
    { GL_COMPRESSED_RGBA, GL_BASE_RGBA, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT },
};

/* the row of tc_generic for f, -1 for any other value or while GL 1.3 is
 * not in force */
static int tc_generic_of(GLint f)
{
    u32 i;
    if (!gl_caps_core(13)) return -1;
    for (i = 0; i < 6u; i++)
        if (tc_generic[i].generic == f) return (int)i;
    return -1;
}

/* table 3.18: the base format of a generic compressed internal format,
 * 0 for any other value or while GL 1.3 is not in force */
u32 gl_tc_generic_base(GLint f)
{
    int g = tc_generic_of(f);
    return g < 0 ? GL_BASE_NONE : tc_generic[g].base;
}

/* the base format of a compressed internal format (generic, or a specific
 * one in force), 0 for any other value */
u32 gl_tc_base(GLint f)
{
    const struct gl_tc_format *t = tc_find((GLenum)f);
    return t ? t->base : gl_tc_generic_base(f);
}

/* 3.8.1: the internal format a level of dimensionality dims (1, 2, 3) and
 * border is given for internal format f. A generic compressed format
 * becomes the specific one the GL chooses for it (tc_generic: RGB and RGBA
 * while the EXT row is in force), else its base format; a specific one
 * that cannot be stored compressed there (S3TC: 1D, 3D, a border; the
 * plan's D7) its base format too; every other value stays */
GLint gl_tc_internal(GLint f, u32 dims, GLint border)
{
    static const GLint base_enum[] = { 0, GL_ALPHA, GL_LUMINANCE, GL_LUMINANCE_ALPHA, GL_INTENSITY, GL_RGB, GL_RGBA };
    const struct gl_tc_format *t;
    int g = tc_generic_of(f);
    if (g >= 0) {
        if (!tc_generic[g].specific || !tc_find(tc_generic[g].specific)) return base_enum[tc_generic[g].base];
        f = (GLint)tc_generic[g].specific;
    }
    t = tc_find((GLenum)f);
    if (t) return (t->dims & (1u << (dims - 1u))) && !border ? f : base_enum[t->base];
    return f;
}

/* the storage (enum gl_th) of a level of internal format f as
 * gl_tc_internal gives it: a specific compressed format's, or GL_TH_COUNT
 * for every other value (the base format's storage) */
u32 gl_tc_storage(GLint f)
{
    const struct gl_tc_format *t = tc_find((GLenum)f);
    return t ? t->th : GL_TH_COUNT;
}

/* whether a level (or a proxy's) is stored compressed: its storage is one
 * of blocks */
int gl_tc_level_compressed(const struct gl_tex_image *im)
{
    return im->w != 0 && gl_th_block(im->hw) == 4;
}

/* GL_TEXTURE_COMPRESSED_IMAGE_SIZE of a compressed level: its blocks' bytes */
u32 gl_tc_level_size(const struct gl_tex_image *im)
{
    return ((im->w + 3u) / 4u) * ((im->h + 3u) / 4u) * gl_th_bytes(im->hw);
}

/* the extension's amendment of 3.8.2 for glTexSubImage2D and
 * glCopyTexSubImage2D into a level stored compressed (the bounds checked
 * before): GL_INVALID_OPERATION "only if" an offset is no multiple of 4,
 * or a size is no multiple of 4, does not reach the level's edge and an
 * offset is not 0. 1, or 0 with the error set */
int gl_tc_sub_ok(struct gl_context *c, const struct gl_tex_image *im, GLint x, GLint y, GLsizei w, GLsizei h)
{
    int at0 = !x && !y;
    if (!gl_tc_level_compressed(im)) return 1;
    if ((x & 3) || (y & 3) || (!at0 && (w & 3) && (s64)x + w != (s64)im->w) ||
        (!at0 && (h & 3) && (s64)y + h != (s64)im->h)) {
        gl_error_why(c, GL_INVALID_OPERATION, "(%d, %d) %dx%d into a %ux%u S3TC level: offsets of 4 texels, sizes "
                     "too short of the edge (the extension's rule)",
                     (int)x, (int)y, (int)w, (int)h, im->w, im->h);
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------ the encoder's path */

static const char *tc_name(u32 th)
{
    switch (th) {
    case GL_TH_DXT1_RGB: return "RGB DXT1";
    case GL_TH_DXT1: return "RGBA DXT1";
    case GL_TH_DXT3: return "DXT3";
    default: return "DXT5";
    }
}

/* a row of blocks from up to four RGBA rows the caller's function makes,
 * encoded into memory of the process and then copied into the vertex
 * ring whole: the encoder reads back what it writes (DXT3's alpha nibbles
 * are or-ed in), and the ring is write-combined VRAM, which a read of the
 * CPU crosses the bus for (in the guest DXT3 took ten times DXT5's time,
 * 65 against 6.4 ms a 256x256 image, gltest dxtspeed, 2026-11-23) */
struct tc_enc {
    gl_tex_row_fn src;
    void *ctx;
    u32 th, w, h, bytes;
    u8 *rgba;                       /* four rows of w RGBA texels */
    u8 *blocks;                     /* the row of blocks, `bytes` */
};

static void tc_enc_row(void *ctx, u32 br, u8 *dst)
{
    const struct tc_enc *k = (const struct tc_enc *)ctx;
    u32 j, n = k->h - 4u * br < 4u ? k->h - 4u * br : 4u;
    for (j = 0; j < n; j++) k->src(k->ctx, 4u * br + j, k->rgba + j * k->w * 4u);
    gl_dxt_encode_row(k->th, k->rgba, k->w * 4u, k->w, n, k->blocks);
    memcpy(dst, k->blocks, k->bytes);
}

int gl_tc_put_rgba(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 l, u32 x, u32 y, u32 w, u32 h,
                   gl_tex_row_fn src, void *ctx)
{
    const struct gl_tex_image *im = gl_tex_image_of(t, fc, l);
    struct tc_enc k;
    u64 t0 = 0, us = 0;
    u32 n = w * h;
    int r;
    if (!w || !h) return 0;
    k.src = src;
    k.ctx = ctx;
    k.th = im->hw;
    k.w = w;
    k.h = h;
    k.bytes = (w + 3u) / 4u * gl_th_bytes(k.th);
    if (!(k.rgba = (u8 *)gl_alloc(w * 16u + k.bytes))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return 1;
    }
    k.blocks = k.rgba + w * 16u;
    if (gl_scr.os.time_us) t0 = gl_scr.os.time_us(gl_scr.os.ctx);
    r = gl_tex_put_blocks(t, fc, l, x / 4u, y / 4u, (w + 3u) / 4u, (h + 3u) / 4u, tc_enc_row, &k);
    if (gl_scr.os.time_us) us = gl_scr.os.time_us(gl_scr.os.ctx) - t0;
    gl_free(k.rgba);
    /* the statistics (context.c's last lines), and the first large image's time */
    c->stat.tc_t += n & 1023u;
    c->stat.tc_kt += (n >> 10) + (c->stat.tc_t >> 10);
    c->stat.tc_t &= 1023u;
    c->stat.tc_us += us;
    if (n >= 65536u && !(c->logged & GL_LOG_TEXFMT)) {
        c->logged |= GL_LOG_TEXFMT;
        gl_log("texture %u: %ux%u texels encoded as %s and uploaded in %u us (the first of 64 K texels or more of "
               "this context)", t->name, w, h, tc_name(k.th), (u32)us);
    }
    return r;
}

/* glGet's GL_NUM_COMPRESSED_TEXTURE_FORMATS and GL_COMPRESSED_TEXTURE_FORMATS
 * (1.3 table 6.26; while GL 1.3 is in force) */
int gl_texcomp_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    u32 i, n = 0;
    GLenum list[16];                    /* gl_val holds 16 */
    (void)c;
    if (!gl_caps_core(13)) return 0;
    for (i = 0; gl_tc_formats[i].format; i++)
        if (gl_tc_formats[i].general && tc_in_force(&gl_tc_formats[i]) && n < 16u) list[n++] = gl_tc_formats[i].format;
    if (pname == GL_NUM_COMPRESSED_TEXTURE_FORMATS) {
        gl_set1(r, GL_K_INT, (GLdouble)n);
        return 1;
    }
    if (pname == GL_COMPRESSED_TEXTURE_FORMATS) {
        r->kind = GL_K_ENUM;
        r->n = n;
        for (i = 0; i < n; i++) r->v[i] = list[i];
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ the blocks */

/* rows of blocks from the client's data: `bytes` a row, tightly packed
 * (3.8.3: no pixel store applies) */
struct tc_in {
    const u8 *data;
    u32 bytes;
};

static void tc_in_row(void *ctx, u32 r, u8 *dst)
{
    const struct tc_in *k = (const struct tc_in *)ctx;
    memcpy(dst, k->data + (u64)r * k->bytes, k->bytes);
}

/* the w x h texels at block (bx, by) of level l of face fc from data */
static void tc_put(struct gl_texobj *t, u32 fc, u32 l, u32 bx, u32 by, u32 w, u32 h, const GLvoid *data)
{
    const struct gl_tex_image *im = gl_tex_image_of(t, fc, l);
    struct tc_in k;
    u32 nbx = (w + 3u) / 4u, nby = (h + 3u) / 4u;
    k.data = (const u8 *)data;
    k.bytes = nbx * gl_th_bytes(im->hw);
    gl_tex_put_blocks(t, fc, l, bx, by, nbx, nby, tc_in_row, &k);
}

/* GL 1.4's mipmap generation from glCompressedTexImage2D's blocks (genmip.c):
 * the level's texels decoded by the card's rule, RGBA rows `pitch` bytes
 * apart (D6: what the card samples) */
struct tc_dec {
    const u8 *data;
    u32 th, w, bytes;               /* the storage, the width, the bytes of a row of blocks */
};

static void tc_dec_fill(void *ctx, u32 z, u32 h, u8 *dst, u32 pitch)
{
    const struct tc_dec *k = (const struct tc_dec *)ctx;
    u32 r;
    (void)z;
    for (r = 0; 4u * r < h; r++)
        gl_dxt_decode_row(k->th, k->data + (u64)r * k->bytes, k->w, h - 4u * r < 4u ? h - 4u * r : 4u,
                          dst + (u64)4u * r * pitch, pitch);
}

/* rows of blocks into the client's memory, tightly packed (6.1.4) */
struct tc_out {
    u8 *img;
    u32 bytes;
};

static void tc_out_row(void *ctx, u32 r, const u8 *src)
{
    const struct tc_out *k = (const struct tc_out *)ctx;
    memcpy(k->img + (u64)r * k->bytes, src, k->bytes);
}

/* ------------------------------------------------------------ the commands */

/* The checks every compressed command makes first (3.8.3: target, level,
 * internalformat, width, height, depth and border "have the same meaning"
 * as in glTexImage*): the target of the call's dimensionality (proxies for
 * the image commands, not for the sub-image ones), the level, sizes and
 * imageSize not negative, a border of 0 or 1. Then the format: one not in
 * the table (or not in force) is GL_INVALID_ENUM, and so is an S3TC format
 * in a call of another dimensionality than 2 (the extension's Errors). The
 * format, or NULL with the error set */
static const struct gl_tc_format *tc_check(struct gl_context *c, u32 dims, GLenum target, GLint level, GLenum format,
                                           GLsizei w, GLsizei h, GLsizei d, GLint border, GLsizei size, int proxies,
                                           struct gl_tex_target *tt)
{
    const struct gl_tc_format *f;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return NULL;
    }
    if (!gl_tex_target_of(c, target, 1u << (dims - 1u), proxies, tt)) return NULL;
    if (!gl_tex_level_ok(tt, level) || w < 0 || h < 0 || d < 0 || border < 0 || border > 1 || size < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return NULL;
    }
    if (!(f = tc_find(format)) || !(f->dims & (1u << (dims - 1u)))) {
        gl_error(c, GL_INVALID_ENUM);
        return NULL;
    }
    return f;
}

void gli_CompressedTexImage3D(struct gl_context *c, GLenum target, GLint level, GLenum internalformat, GLsizei width,
                              GLsizei height, GLsizei depth, GLint border, GLsizei imageSize, const GLvoid *data)
{
    struct gl_tex_target tt;
    (void)data;
    (void)tc_check(c, 3, target, level, internalformat, width, height, depth, border, imageSize, 1, &tt);
}

void gli_CompressedTexImage2D(struct gl_context *c, GLenum target, GLint level, GLenum internalformat, GLsizei width,
                              GLsizei height, GLint border, GLsizei imageSize, const GLvoid *data)
{
    struct gl_tex_target tt;
    struct gl_tex_image *im;
    const struct gl_tc_format *f = tc_check(c, 2, target, level, internalformat, width, height, 1, border, imageSize, 1,
                                            &tt);
    if (!f) return;
    if (border) {                       /* the extension: S3TC images have no border */
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if ((u64)imageSize != tc_size(f, (u32)width, (u32)height)) {
        gl_error_why(c, GL_INVALID_VALUE, "imageSize %d, the %dx%d image of format %x takes %u bytes", (int)imageSize,
                     (int)width, (int)height, (u32)internalformat, (u32)tc_size(f, (u32)width, (u32)height));
        return;
    }
    /* the level as glTexImage2D defines it: sizes, square faces, the chain, a proxy recorded or zeroed */
    im = gl_tex_image(c, 2, target, level, (GLint)internalformat, width, height, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    if (im && data) {
        tc_put(tt.obj, tt.face, (u32)level, 0, 0, im->w, im->h, data);
        if (gl_tex_genmip_on(tt.obj, (u32)level)) {    /* GL 1.4 3.8.8 (genmip.c): from the client's blocks */
            struct tc_dec k;
            struct gl_genmip_src src;
            k.data = (const u8 *)data;
            k.th = im->hw;
            k.w = im->w;
            k.bytes = ((im->w + 3u) / 4u) * gl_th_bytes(im->hw);
            src.fill = tc_dec_fill;
            src.ctx = &k;
            src.stored = 1;
            gl_tex_genmip(c, tt.obj, tt.face, (u32)level, &src, 1);
        }
    }
}

void gli_CompressedTexImage1D(struct gl_context *c, GLenum target, GLint level, GLenum internalformat, GLsizei width,
                              GLint border, GLsizei imageSize, const GLvoid *data)
{
    struct gl_tex_target tt;
    (void)data;
    (void)tc_check(c, 1, target, level, internalformat, width, 1, 1, border, imageSize, 1, &tt);
}

void gli_CompressedTexSubImage3D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset,
                                 GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format,
                                 GLsizei imageSize, const GLvoid *data)
{
    struct gl_tex_target tt;
    (void)xoffset, (void)yoffset, (void)zoffset, (void)data;
    (void)tc_check(c, 3, target, level, format, width, height, depth, 0, imageSize, 0, &tt);
}

/* 3.8.3 and the extension, in Mesa's order (compressed_subtexture_error_check):
 * the level defined with this format (GL_INVALID_OPERATION), the rectangle
 * inside it (GL_INVALID_VALUE: a compressed level has no border), the
 * block rule (GL_INVALID_OPERATION), the rectangle's size (GL_INVALID_VALUE) */
void gli_CompressedTexSubImage2D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset,
                                 GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const GLvoid *data)
{
    struct gl_tex_target tt;
    struct gl_tex_image *im;
    const struct gl_tc_format *f = tc_check(c, 2, target, level, format, width, height, 1, 0, imageSize, 0, &tt);
    if (!f) return;
    im = gl_tex_image_of(tt.obj, tt.face, (u32)level);
    if (!im->w || im->internal != (GLint)format) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if (xoffset < 0 || yoffset < 0 || (s64)xoffset + width > (s64)im->w || (s64)yoffset + height > (s64)im->h) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if ((xoffset & 3) || (yoffset & 3) || ((width & 3) && (u32)(xoffset + width) != im->w) ||
        ((height & 3) && (u32)(yoffset + height) != im->h)) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if ((u64)imageSize != tc_size(f, (u32)width, (u32)height)) {
        gl_error_why(c, GL_INVALID_VALUE, "imageSize %d, the %dx%d rectangle of format %x takes %u bytes",
                     (int)imageSize, (int)width, (int)height, (u32)format, (u32)tc_size(f, (u32)width, (u32)height));
        return;
    }
    if (!width || !height || !data || gl_scr.lost) return;
    if (!im->in_bo) {
        if (!(tt.obj->logged & 4)) {
            tt.obj->logged |= 4;
            gl_log("texture %u: glCompressedTexSubImage2D of level %d, which has no place in the chain: not stored",
                   tt.obj->name, level);
        }
        return;
    }
    tt.obj->version++;
    tc_put(tt.obj, tt.face, (u32)level, (u32)xoffset / 4u, (u32)yoffset / 4u, (u32)width, (u32)height, data);
    /* GL 1.4 3.8.8: the base level changed over the blocks (genmip.c) */
    gl_tex_genmip_rect(c, tt.obj, tt.face, (u32)level, (u32)xoffset, (u32)yoffset, 0, (u32)width, (u32)height, 1);
}

void gli_CompressedTexSubImage1D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLsizei width,
                                 GLenum format, GLsizei imageSize, const GLvoid *data)
{
    struct gl_tex_target tt;
    (void)xoffset, (void)data;
    (void)tc_check(c, 1, target, level, format, width, 1, 1, 0, imageSize, 0, &tt);
}

/* 6.1.4: glGetTexImage's targets (no proxy) and levels; a level stored
 * uncompressed (or not defined) is GL_INVALID_OPERATION and nothing is
 * written; else its GL_TEXTURE_COMPRESSED_IMAGE_SIZE bytes */
void gli_GetCompressedTexImage(struct gl_context *c, GLenum target, GLint lod, GLvoid *img)
{
    struct gl_tex_target tt;
    struct gl_tex_image *im;
    struct tc_out k;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if (!gl_tex_target_of(c, target, GL_TT_ANY, 0, &tt)) return;
    if (!gl_tex_level_ok(&tt, lod)) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    im = gl_tex_image_of(tt.obj, tt.face, (u32)lod);
    if (!gl_tc_level_compressed(im)) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if (!img || gl_scr.lost || !gl_scr.pb) return;
    if (!im->in_bo) {
        if (!(tt.obj->logged & 8)) {
            tt.obj->logged |= 8;
            gl_log("texture %u: glGetCompressedTexImage of level %d, which has no place in the chain: nothing returned",
                   tt.obj->name, lod);
        }
        return;
    }
    k.img = (u8 *)img;
    k.bytes = ((im->w + 3u) / 4u) * gl_th_bytes(im->hw);
    gl_tex_get_rows(tt.obj, tt.face, (u32)lod, 0, tc_out_row, &k);
}
