/* SPDX-License-Identifier: MIT */
/*
 * teximage.c - the texture image commands beyond glTexImage2D and
 * glTexSubImage2D (GL 1.1 3.8.1-3.8.3, 6.1.3, 6.1.4;
 * docs/history/plans/gl11-plan.md WP4): 1D textures, glCopyTexImage1D/2D,
 * glCopyTexSubImage1D/2D, glGetTexImage, glGetTexLevelParameter, and
 * glGet's GL_TEXTURE_BINDING_1D; GL 1.2's glTexImage3D, glTexSubImage3D,
 * glCopyTexSubImage3D and GL_TEXTURE_BINDING_3D (1.2.1 3.8.1, 3.8.2,
 * 6.1.3, 6.1.4; docs/history/plans/gl13-plan.md WP3). The image specification
 * itself is tex.c's (tex_int.h).
 *
 * 1D images are 2D images of height 1 (tex.c), so glTexImage1D and
 * glTexSubImage1D are the 2D calls with one row and no border in t. 3D
 * images are tex.c's image calls with a depth: their slices one after the
 * other, each read from the client's image of the same number (the image
 * height and skip images of the unpack state).
 *
 * glCopyTex* (3.8.2): the rectangle of the colour buffer as glCopyPixels
 * would read it, its rows from the lowest up as the texture's rows from
 * t = 0 (glCopyTexSubImage3D: of slice zoffset; the read-back path only,
 * the plan's choice). After gl_fb_resolve (forced FSAA) the rectangle is copied by the
 * 2D engine into the staging buffer after GRAPH_SERIALIZE, so every draw
 * queued before has landed, in bands; the CPU makes RGBA bytes of it as
 * glReadPixels does and the rows go into the level as an upload's do (the
 * storage of any base format: table 3.15). Pixels outside the drawable
 * leave their texels as they were (their values are undefined, 4.3.2).
 * Into a level of S3TC blocks (docs/history/plans/s3tc-plan.md WP3) the rectangle
 * goes by the read-back path in bands of whole rows of blocks, encoded
 * (copy_blocks): every block it touches is written whole, its pixels
 * outside the drawable as (0, 0, 0, 0). A copy into the base level of a
 * texture with GL 1.4's GL_GENERATE_MIPMAP on generates the levels below
 * it (genmip.c, from the level as the copy left it).
 *
 * GL 1.4's depth textures (3.8.2; docs/history/plans/gl14-plan.md WP7): a copy
 * into a depth level (glCopyTexImage1D/2D of a depth internal format,
 * glCopyTexSubImage1D/2D into a depth level; GL_INVALID_OPERATION while
 * the pixel format has no depth buffer) takes the depth buffer as
 * glCopyPixels(GL_DEPTH) would read it: GL_DEPTH_SCALE and _BIAS, then
 * clamped to [0, 1]. Two paths: the 2D engine's copy of the Z32_S8_X24
 * buffer (kind 0x60, tile mode 0) taken as RG32_FLOAT into the level as
 * R32_FLOAT, the rows reversed as the colour blit's (H5: the depth floats
 * bit for bit, docs/hw/2d.md "Formats and conversions"), for a
 * single-sampled drawable under the identity transfer (the depths the
 * buffer holds lie in [0, 1]: the clamp changes nothing); else the
 * read-back: the rows by M2MF as glReadPixels reads them (fb.c
 * gl_fb_read_zs: under forced FSAA or a pixel format's samples the mean of
 * a pixel's samples), scaled, biased, clamped and uploaded.
 *
 * glGetTexImage (6.1.4; of a depth level GL_ARB_depth_texture's 6.1.4, the
 * plan's D9 as changed after the WP7 review: GL_DEPTH_COMPONENT reads a
 * depth level's floats, packed by the pixel core's depth pack under the
 * pack state without transfer; GL_DEPTH_COMPONENT of a colour level and a
 * colour format of a depth level are GL_INVALID_OPERATION; colour and
 * stencil indices stay GL_INVALID_ENUM. 1.4's own 6.1.4 calls
 * GL_DEPTH_COMPONENT an error, 1.3's sentence carried over unamended when
 * the extension was promoted; Mesa, texgetimage.c, and the later versions
 * follow the extension): the level copied raw by the 2D engine from its
 * chain into the staging buffer in bands (tex.c gl_tex_get_rows; a 3D
 * level slice by slice, each the source at its offset: a source layer
 * other than 0 is a DATA_ERROR on the card, pushbuf/g3d_tex.h), its
 * texels made RGBA by table 6.1 and packed by the pixel core under the
 * pack state (a 3D level's slices as the images of 4.3.2: the image height
 * and skip images; no pixel transfer: 6.1.4; a luminance is the group's R,
 * as Mesa reads 6.1.4: texgetimage.c; glReadPixels' L = R + G + B is
 * 4.3.2's for the framebuffer). A level of S3TC blocks is read as rows of
 * blocks and decoded by the card's rule (dxtc.c; docs/history/plans/s3tc-plan.md
 * D6): what is returned is what the card samples.
 *
 * glGetTexLevelParameter (6.1.3, table 6.18): the width, height and (GL
 * 1.2) depth with the border (a 1D or 2D level's depth 1, 0 when not
 * defined), the internal format as given (1 for a level not defined),
 * the border, and the component sizes of the storage gl/ keeps the base
 * format in (8 bits for every component it has; 4 for an S3TC level, as
 * Mesa answers for its S3TC formats; GL 1.4's GL_TEXTURE_DEPTH_SIZE 32 for
 * a depth level, D7, else 0, and a depth level's colour sizes 0); GL 1.3's
 * GL_TEXTURE_COMPRESSED (true
 * for a level of S3TC blocks, texcomp.c) and GL_TEXTURE_COMPRESSED_IMAGE_SIZE
 * (its blocks' bytes; GL_INVALID_OPERATION on a proxy and on an
 * uncompressed level).
 */
#include "tex_int.h"
#include "dxtc.h"
#include "pb_nv50.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "nv50_classes.h"
#include "hw/nv50_2d.h"

#define S3D NV50_SUBCH_3D

u32 gl_tex_copy_path;                   /* tex_int.h: 0 either path, 1 the read-back only (host tests) */

static u32 pitch_of(u32 w, u32 bpp) { return (w * bpp + 63u) & ~63u; }

/* ------------------------------------------------------------ 1D images */

void gli_TexImage1D(struct gl_context *c, GLenum target, GLint level, GLint components, GLsizei width,
                    GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
    GL_OUTSIDE(c);
    gl_tex_image(c, 1, target, level, components, width, 1, 1, border, format, type, pixels);
}

void gli_TexSubImage1D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLsizei width,
                       GLenum format, GLenum type, const GLvoid *pixels)
{
    GL_OUTSIDE(c);
    gl_tex_subimage(c, 1, target, level, xoffset, 0, 0, width, 1, 1, format, type, pixels);
}

/* ------------------------------------------------------------ copies from the colour buffer */

/* 8-bit value of a framebuffer component of `bits` bits (4.3.2: to
 * [0, 1], then to the unsigned byte, rounding) */
static u8 expand(u32 q, u32 bits)
{
    u32 max = (1u << bits) - 1u;
    return (u8)((q * 255u * 2u + max) / (2u * max));
}

/* a staging row of the colour buffer as RGBA bytes (BGRA8: B, G, R, A;
 * B5G6R5: alpha 1) */
static void fb_row_rgba(u32 bpp, const u8 *src, u8 *o, u32 w)
{
    u32 i;
    for (i = 0; i < w; i++, o += 4) {
        if (bpp == 4) {
            o[0] = src[2]; o[1] = src[1]; o[2] = src[0]; o[3] = src[3];
            src += 4;
        } else {
            u32 v = (u32)src[0] | (u32)src[1] << 8;
            o[0] = expand(v >> 11, 5);
            o[1] = expand((v >> 5) & 63u, 6);
            o[2] = expand(v & 31u, 5);
            o[3] = 255;
            src += 2;
        }
    }
}

/* the rows of one band of the staging copy, bottom row first */
struct fb_rows {
    const struct gl_context *c;
    struct gl_pixelstore ps;        /* GL's initial store: one row of RGBA bytes */
    const u8 *staging;              /* the band, drawable rows top-down */
    u32 spitch, n, w, bpp, th, xfer;
    u8 *line, *rgba;                /* a staging row copied out, the RGBA row */
};

static void fb_row(void *ctx, u32 r, u8 *dst)
{
    struct fb_rows *k = (struct fb_rows *)ctx;
    /* texel row r of the band is GL row g0 + r: drawable row top + n - 1 - r */
    memcpy(k->line, k->staging + (u64)(k->n - 1 - r) * k->spitch, k->w * k->bpp);   /* one pass (BAR1 without a read-back buffer) */
    fb_row_rgba(k->bpp, k->line, k->rgba, k->w);
    /* the transfer operations, as glCopyPixels takes them (3.8.2) */
    if (k->xfer) gl_px_unpack_rgba8(k->c, &k->ps, GL_RGBA, GL_UNSIGNED_BYTE, k->rgba, 0, k->w, k->rgba, GL_PX_XFER);
    gl_tex_rgba_to_stored(k->th, k->rgba, dst, k->w);
}

/* the read-back path: window rows [g0, g1) x columns [x0, x0 + w) of the
 * colour buffer to texels (tx, ty) .. of slice tz of level l of face fc */
static void copy_readback(struct gl_context *c, struct gl_drawable *dr, struct gl_texobj *t, u32 fc, u32 l, u32 tx,
                          u32 ty, u32 tz, u32 x0, u32 g0, u32 g1, u32 w)
{
    struct pb *p = gl_scr.pb;
    struct fb_rows k;
    u32 band, g;
    k.c = c;
    gl_px_store_default(&k.ps);
    k.xfer = !gl_px_color_identity(c);
    k.spitch = pitch_of(w, dr->bpp);
    k.w = w;
    k.bpp = dr->bpp;
    k.th = gl_tex_image_of(t, fc, l)->hw;
    k.line = (u8 *)gl_alloc(w * 8u);
    if (!k.line) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    k.rgba = k.line + w * 4u;
    band = GL_STAGING_SIZE / k.spitch;
    for (g = g0; g < g1; g += k.n) {
        u32 top;
        k.n = g1 - g < band ? g1 - g : band;
        top = dr->d.height - g - k.n;   /* GL rows [g, g + n) are drawable rows [H - g - n, H - g) */
        pb_space(p, 2 + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS);
        pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);
        pb_nv50_2d_surface(p, 0, gl_scr.staging.gpu, k.spitch, w, k.n, dr->format);
        pb_nv50_2d_surface_tiled(p, 1, dr->color.gpu, 0, dr->d.width, dr->d.height, dr->format);
        pb_nv50_2d_blit(p, 0, 0, w, k.n, x0, top);
        if (!(k.staging = gl_staging_fetch(k.n * k.spitch))) break;
        if (gl_tex_put_rows(t, fc, l, tz, tx, ty + (g - g0), w, k.n, fb_row, &k)) break;
    }
    gl_free(k.line);
}

/* the rows of one band of a copy into an S3TC level: every row of the
 * rectangle the band covers, the drawable's pixels made RGBA (and
 * transferred) as fb_row does, those outside the drawable 0 */
struct blk_rows {
    const struct gl_context *c;
    struct gl_pixelstore ps;        /* GL's initial store: one row of RGBA bytes */
    const u8 *staging;              /* the band's drawable rows inside the rectangle, top-down */
    u32 spitch, bpp, xfer, w;
    u32 cx0, cn;                    /* the rectangle's columns inside the drawable: cn from cx0 */
    s64 gr0;                        /* the GL row of the band's first texel row */
    s64 ga, gb;                     /* the GL rows read into the staging copy: [ga, gb) */
    u8 *line;
};

static void blk_row(void *ctx, u32 r, u8 *dst)
{
    struct blk_rows *k = (struct blk_rows *)ctx;
    s64 g = k->gr0 + (s64)r;
    memset(dst, 0, k->w * 4u);
    if (g < k->ga || g >= k->gb || !k->cn) return;
    memcpy(k->line, k->staging + (u64)(k->gb - 1 - g) * k->spitch, k->cn * k->bpp);   /* one pass (BAR1 without a read-back buffer) */
    fb_row_rgba(k->bpp, k->line, dst + k->cx0 * 4u, k->cn);
    if (k->xfer)
        gl_px_unpack_rgba8(k->c, &k->ps, GL_RGBA, GL_UNSIGNED_BYTE, dst + k->cx0 * 4u, 0, k->cn, dst + k->cx0 * 4u,
                           GL_PX_XFER);
}

/* A copy into a level of S3TC blocks (docs/history/plans/s3tc-plan.md WP3): the
 * window rectangle (x, y) w x h to the level's texels from (tx, ty) (a
 * block's corner, gl_tc_sub_ok; inside the level), as copy_readback reads
 * it (the 2D engine's copy into the staging buffer after GRAPH_SERIALIZE,
 * the CPU's RGBA and transfer; never the blit path) in bands of whole rows
 * of blocks, each band encoded and uploaded (texcomp.c gl_tc_put_rgba).
 * Every block the rectangle touches is written whole: a pixel outside the
 * drawable, whose value is undefined (4.3.2), is taken as (0, 0, 0, 0)
 * (an uncompressed level keeps its texel instead: copy_rect) */
static void copy_blocks(struct gl_context *c, struct gl_drawable *dr, struct gl_texobj *t, u32 fc, u32 l, u32 tx,
                        u32 ty, GLint x, GLint y, u32 w, u32 h)
{
    struct pb *p = gl_scr.pb;
    struct blk_rows k;
    s64 cx0 = x < 0 ? -(s64)x : 0, cx1 = (s64)x + w > (s64)dr->d.width ? (s64)dr->d.width - x : (s64)w;
    u32 band, r0, n;
    k.c = c;
    gl_px_store_default(&k.ps);
    k.xfer = !gl_px_color_identity(c);
    k.bpp = dr->bpp;
    k.w = w;
    k.cx0 = cx1 > cx0 ? (u32)cx0 : 0;
    k.cn = cx1 > cx0 ? (u32)(cx1 - cx0) : 0;
    k.spitch = pitch_of(k.cn ? k.cn : 1u, dr->bpp);
    k.staging = NULL;
    k.line = (u8 *)gl_alloc(k.cn * 4u + 4u);
    if (!k.line) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    band = (GL_STAGING_SIZE / k.spitch) & ~3u;     /* whole rows of blocks */
    for (r0 = 0; r0 < h; r0 += n) {
        n = h - r0 < band ? h - r0 : band;
        k.gr0 = (s64)y + r0;
        k.ga = k.gr0 < 0 ? 0 : k.gr0;
        k.gb = k.gr0 + n > (s64)dr->d.height ? (s64)dr->d.height : k.gr0 + n;
        if (k.cn && k.ga < k.gb) {
            u32 rows = (u32)(k.gb - k.ga), top = dr->d.height - (u32)k.gb;   /* GL row gb - 1 is drawable row top */
            pb_space(p, 2 + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS);
            pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);
            pb_nv50_2d_surface(p, 0, gl_scr.staging.gpu, k.spitch, k.cn, rows, dr->format);
            pb_nv50_2d_surface_tiled(p, 1, dr->color.gpu, 0, dr->d.width, dr->d.height, dr->format);
            pb_nv50_2d_blit(p, 0, 0, k.cn, rows, (u32)((s64)x + k.cx0), top);
            if (!(k.staging = gl_staging_fetch(rows * k.spitch))) break;
        }
        if (gl_tc_put_rgba(c, t, fc, l, tx, ty + r0, w, n, blk_row, &k)) break;
    }
    gl_free(k.line);
}

/* The blit path (docs/hw/3d.md, M6): for RGB and RGBA storage without a
 * pixel transfer from a BGRA8 colour buffer, one 2D-engine blit into the
 * level, converted to RGBA8 (RGBX8) by the engine and the rows reversed
 * (DV_DY -1 from the rectangle's top row, Mesa's flipped nv50_blit_eng2d
 * with ORIGIN_CENTER): no read-back, no CPU, in order on the channel; the
 * same texels as copy_readback (copytex/paths, card B, 2026-11-21). From
 * B5G6R5 the engine expands a component by bit replication, which is not
 * 4.3.2's rounding for 26 of the 96 five- and six-bit values
 * (copytex/expand): 16-bpp drawables take the read-back */
static void copy_blit(struct gl_drawable *dr, struct gl_texobj *t, u32 fc, u32 l, u32 tx, u32 ty, u32 x0, u32 g0,
                      u32 g1, u32 w)
{
    const struct gl_tex_image *im = gl_tex_image_of(t, fc, l);
    struct g3d_tex_level lv;
    struct pb *p = gl_scr.pb;
    u32 off = gl_tex_level_of(t, fc, l, &lv);
    u32 fmt = im->hw == GL_TH_RGBA8 ? NV_G80_SURFACE_FORMAT_RGBA8_UNORM : NV_G80_SURFACE_FORMAT_RGBX8_UNORM;
    u32 top = dr->d.height - g1;        /* the drawable row of GL row g1 - 1, the texture's last */
    gl_tex_genmip_wrote(t, fc, l);      /* as gl_tex_put_rows (genmip.c) */
    pb_space(p, 2 + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_CTL_WORDS);
    pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);    /* the draws before have written it, queued ones read the old */
    pb_nv50_2d_surface_tiled(p, 0, t->bo.gpu + off, lv.tile_mode, lv.bx, lv.by, fmt);
    pb_nv50_2d_surface_tiled(p, 1, dr->color.gpu, 0, dr->d.width, dr->d.height, dr->format);
    pb_nv50_2d_blit_ctl(p, NV50_2D_BLIT_CONTROL_FILTER_POINT_SAMPLE | NV50_2D_BLIT_CONTROL_ORIGIN_CENTER, tx, ty, w,
                        g1 - g0, 1, 0, 0xffffffffu, 0, (s32)x0, 0, (s32)(top + (g1 - g0) - 1), 0);
    t->batch = gl_scr.batch;
    gl_scr.tex_flush = 1;
}

/* ------------------------------------------------------------ copies from the depth buffer (GL 1.4) */

/* a band of depths read back (fb.c gl_fb_read_zs: n rows of w, the lowest
 * first) as the level's floats, after GL_DEPTH_SCALE and _BIAS and the
 * clamp to [0, 1] (3.8.2: glCopyPixels' transfer, then 3.8.1's clamp; a
 * NaN 0) */
struct z_rows {
    const GLfloat *z;
    u32 w, xfer;
    GLfloat scale, bias;
};

static void z_row(void *ctx, u32 r, u8 *dst)
{
    const struct z_rows *k = (const struct z_rows *)ctx;
    const GLfloat *s = k->z + (u64)r * k->w;
    GLfloat *o = (GLfloat *)(void *)dst;
    u32 i;
    for (i = 0; i < k->w; i++) {
        GLfloat v = s[i];
        if (k->xfer) v = v * k->scale + k->bias;
        o[i] = v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f;
    }
}

#define Z_BAND_BYTES (256u << 10)           /* depths a read-back band carries */

/* the read-back path: window rows [g0, g1) x columns [x0, x0 + w) of the
 * depth buffer to texels (tx, ty) .. of level l of face fc */
static void zcopy_readback(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 l, u32 tx, u32 ty, u32 x0, u32 g0,
                           u32 g1, u32 w)
{
    struct z_rows k;
    u32 band = Z_BAND_BYTES / (w * 4u), g, n;
    GLfloat *buf;
    if (!band) band = 1;
    if (band > g1 - g0) band = g1 - g0;
    if (!(buf = (GLfloat *)gl_alloc(w * band * 4u))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    k.z = buf;
    k.w = w;
    k.scale = c->st.xfer.depth_scale;
    k.bias = c->st.xfer.depth_bias;
    k.xfer = k.scale != 1.0f || k.bias != 0.0f;
    for (g = g0; g < g1; g += n) {
        n = g1 - g < band ? g1 - g : band;
        if (gl_fb_read_zs(c, (GLint)x0, (GLint)g, w, n, buf, NULL)) break;     /* lost */
        if (gl_tex_put_rows(t, fc, l, 0, tx, ty + (g - g0), w, n, z_row, &k)) break;
    }
    gl_free(buf);
}

/* The 2D engine's path (H5, docs/hw/2d.md "Formats and conversions"): the
 * Z32_S8_X24_FLOAT buffer (kind 0x60, tile mode 0) as an RG32_FLOAT
 * source, the depth level as an R32_FLOAT destination: the R of each
 * element, the depth float, bit for bit; the rows reversed as copy_blit
 * reverses them (DV_DY -1 from the rectangle's top row, ORIGIN_CENTER),
 * in order on the channel after GRAPH_SERIALIZE, no wait */
static void zcopy_blit(struct gl_drawable *dr, struct gl_texobj *t, u32 fc, u32 l, u32 tx, u32 ty, u32 x0, u32 g0,
                       u32 g1, u32 w)
{
    struct g3d_tex_level lv;
    struct pb *p = gl_scr.pb;
    u32 off = gl_tex_level_of(t, fc, l, &lv), top = dr->d.height - g1;
    gl_tex_genmip_wrote(t, fc, l);      /* as gl_tex_put_rows (genmip.c) */
    pb_space(p, 2 + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_CTL_WORDS);
    pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);    /* the draws before have written the depths */
    pb_nv50_2d_surface_tiled(p, 0, t->bo.gpu + off, lv.tile_mode, lv.bx, lv.by, NV_G80_SURFACE_FORMAT_R32_FLOAT);
    pb_nv50_2d_surface_tiled(p, 1, dr->zeta.gpu, 0, dr->d.width, dr->d.height, NV_G80_SURFACE_FORMAT_RG32_FLOAT);
    pb_nv50_2d_blit_ctl(p, NV50_2D_BLIT_CONTROL_FILTER_POINT_SAMPLE | NV50_2D_BLIT_CONTROL_ORIGIN_CENTER, tx, ty, w,
                        g1 - g0, 1, 0, 0xffffffffu, 0, (s32)x0, 0, (s32)(top + (g1 - g0) - 1), 0);
    t->batch = gl_scr.batch;
    gl_scr.tex_flush = 1;
}

/* the 2D engine takes a depth copy: one sample a pixel (forced FSAA and a
 * pixel format's samples read the samples' mean, as glReadPixels), the
 * identity transfer */
static int zblit_ok(const struct gl_context *c)
{
    return gl_tex_copy_path != 1 && c->dr->ms <= 1 && c->st.xfer.depth_scale == 1.0f && c->st.xfer.depth_bias == 0.0f;
}

/* GL 1.4 3.8.2: a copy into a depth level needs a depth buffer, as the
 * pixel format says (the buffer underneath always has one, fb.c) */
static int zbuffer_ok(struct gl_context *c)
{
    if (!c->dr || c->dr->d.depth_bits) return 1;
    gl_error_why(c, GL_INVALID_OPERATION, "a copy into a depth texture without a depth buffer");
    return 0;
}

/* the blit path takes the copy: RGB or RGBA storage of a 1D or 2D level,
 * no pixel transfer (a 3D slice takes the read-back path: the plan's
 * choice, no second measurement) */
static int blit_ok(const struct gl_context *c, const struct gl_texobj *t, const struct gl_tex_image *im)
{
    if (gl_tex_copy_path == 1 || !gl_px_color_identity(c) || c->dr->bpp != 4 || t->target == GL_TEXTURE_3D) return 0;
    return im->hw == GL_TH_RGBA8 || im->hw == GL_TH_RGBX8;
}

/* CopyTexSubImage's work (3.8.2): the window rectangle (x, y, w, h) into
 * the level's texels from (tx, ty) of slice tz (interior coordinates: a
 * border texel, at -1 or at the interior's size, is dropped by E4 and X2),
 * both clipped */
static void copy_rect(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 l, GLint tx, GLint ty, GLint tz, GLint x,
                      GLint y, GLsizei w, GLsizei h)
{
    struct gl_tex_image *im = gl_tex_image_of(t, fc, l);
    struct gl_drawable *dr;
    s64 x0 = x, y0 = y, x1 = (s64)x + w, y1 = (s64)y + h, d;
    if (gl_scr.lost || !c->dr || !w || !h) return;
    if (t->target == GL_TEXTURE_3D && (tz < 0 || (u32)tz >= im->d)) return;     /* X2: a border slice */
    if (!im->in_bo) {
        if (!(t->logged & 4)) {
            t->logged |= 4;
            gl_log("texture %u: a copy into level %u, which has no place in the chain: not stored", t->name, l);
        }
        return;
    }
    if (gl_scr.fb != c->dr && !gl_validate(c)) return;     /* the targets bound, the queued draws before */
    dr = c->dr;
    if (gl_th_block(im->hw) != 1) {     /* into an S3TC level: every block it touches, encoded */
        if (tx < 0 || ty < 0 || (s64)tx + w > (s64)im->w || (s64)ty + h > (s64)im->h) return;  /* no border */
        gl_fb_resolve(dr);
        t->version++;
        copy_blocks(c, dr, t, fc, l, (u32)tx, (u32)ty, x, y, (u32)w, (u32)h);
        gl_tex_genmip_rect(c, t, fc, l, (u32)tx, (u32)ty, 0, (u32)w, (u32)h, 1);   /* GL 1.4 3.8.8 (genmip.c) */
        return;
    }
    /* the texels inside the interior */
    if (tx < 0) { x0 -= tx; tx = 0; }
    if (ty < 0) { y0 -= ty; ty = 0; }
    if ((d = (s64)tx + (x1 - x0) - (s64)im->w) > 0) x1 -= d;
    if ((d = (s64)ty + (y1 - y0) - (s64)im->h) > 0) y1 -= d;
    /* the pixels inside the drawable */
    if (x0 < 0) { tx += (GLint)-x0; x0 = 0; }
    if (y0 < 0) { ty += (GLint)-y0; y0 = 0; }
    if (x1 > (s64)dr->d.width) x1 = dr->d.width;
    if (y1 > (s64)dr->d.height) y1 = dr->d.height;
    if (x1 <= x0 || y1 <= y0) return;
    t->version++;
    if (im->hw == GL_TH_Z32F) {         /* GL 1.4: from the depth buffer (above) */
        if (zblit_ok(c)) zcopy_blit(dr, t, fc, l, (u32)tx, (u32)ty, (u32)x0, (u32)y0, (u32)y1, (u32)(x1 - x0));
        else zcopy_readback(c, t, fc, l, (u32)tx, (u32)ty, (u32)x0, (u32)y0, (u32)y1, (u32)(x1 - x0));
        gl_tex_genmip_rect(c, t, fc, l, (u32)tx, (u32)ty, 0, (u32)(x1 - x0), (u32)(y1 - y0), 1);  /* GL 1.4 3.8.8 */
        return;
    }
    gl_fb_resolve(dr);                  /* forced FSAA: the samples into the picture read, once */
    if (blit_ok(c, t, im)) copy_blit(dr, t, fc, l, (u32)tx, (u32)ty, (u32)x0, (u32)y0, (u32)y1, (u32)(x1 - x0));
    else copy_readback(c, dr, t, fc, l, (u32)tx, (u32)ty, (u32)tz, (u32)x0, (u32)y0, (u32)y1, (u32)(x1 - x0));
    /* GL 1.4 3.8.8: the base level changed over the rectangle (genmip.c) */
    gl_tex_genmip_rect(c, t, fc, l, (u32)tx, (u32)ty, t->target == GL_TEXTURE_3D ? (u32)tz : 0u, (u32)(x1 - x0),
                       (u32)(y1 - y0), 1);
}

/* 3.8.2: the internal formats of glTexImage but 1, 2, 3 and 4 */
static int copy_internal_ok(struct gl_context *c, GLint internal)
{
    /* GL_EXT_paletted_texture: an index format is illegal as 1 to 4 are (G11) */
    if ((internal >= 1 && internal <= 4) || !gl_tex_base_of(internal) || gl_tex_base_of(internal) == GL_BASE_INDEX) {
        gl_error(c, GL_INVALID_VALUE);
        return 0;
    }
    return 1;
}

static void copy_image(struct gl_context *c, u32 dims, GLenum target, GLint level, GLenum internal, GLint x, GLint y,
                       GLsizei w, GLsizei h, GLint border)
{
    struct gl_tex_target tt;
    int depth;
    GL_OUTSIDE(c);
    if (!gl_tex_target_of(c, target, dims == 1 ? GL_TT_1D : GL_TT_2D, 0, &tt)) return;
    if (!copy_internal_ok(c, (GLint)internal)) return;
    /* GL 1.4 3.8.2: a depth format takes the depth buffer (which must be
     * there), as depth data (3.8.1's pairing and targets: gl_tex_image) */
    depth = gl_tex_base_of((GLint)internal) == GL_BASE_DEPTH;
    if (depth && !zbuffer_ok(c)) return;
    /* the level defined as glTexImage defines it, then its texels copied */
    if (!gl_tex_image(c, dims, target, level, (GLint)internal, w, h, 1, border, depth ? GL_DEPTH_COMPONENT : GL_RGBA,
                      depth ? GL_FLOAT : GL_UNSIGNED_BYTE, NULL))
        return;
    if (border) {                       /* E4: the interior is (x + 1, y + 1) on; a 1D image has no border in t */
        x += 1;
        w -= 2;
        if (dims == 2) {
            y += 1;
            h -= 2;
        }
    }
    copy_rect(c, tt.obj, tt.face, (u32)level, 0, 0, 0, x, y, w, h);
}

static void copy_subimage(struct gl_context *c, u32 dims, GLenum target, GLint level, GLint xoff, GLint yoff,
                          GLint zoff, GLint x, GLint y, GLsizei w, GLsizei h)
{
    struct gl_tex_target tt;
    struct gl_tex_image *im;
    s64 b, bh, bd, id;
    GL_OUTSIDE(c);
    if (!gl_tex_target_of(c, target, 1u << (dims - 1), 0, &tt)) return;
    if (!gl_tex_level_ok(&tt, level)) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    im = gl_tex_image_of(tt.obj, tt.face, (u32)level);
    if (!im->w) {                       /* 3.8.2: the image must exist */
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if (im->base == GL_BASE_DEPTH && !zbuffer_ok(c)) return;     /* GL 1.4 3.8.2 */
    if (im->base == GL_BASE_INDEX) {    /* GL_EXT_paletted_texture (G11) */
        gl_error_why(c, GL_INVALID_OPERATION, "glCopyTexSubImage into a colour index level");
        return;
    }
    b = im->border;
    bh = dims == 1 ? 0 : b;
    bd = dims == 3 ? b : 0;
    id = dims == 3 ? (s64)im->d : 1;
    /* 1.2.1 3.8.2: zoffset within [-b, d - b) of the depth d with the border */
    if (w < 0 || h < 0 || xoff < -b || yoff < -bh || zoff < -bd || (s64)xoff + w > (s64)im->w + b ||
        (s64)yoff + h > (s64)im->h + bh || (s64)zoff + 1 > id + bd) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (!gl_tc_sub_ok(c, im, xoff, yoff, w, h)) return;  /* an S3TC level: the extension's block rule */
    copy_rect(c, tt.obj, tt.face, (u32)level, xoff, yoff, zoff, x, y, w, h);
}

void gli_CopyTexImage1D(struct gl_context *c, GLenum target, GLint level, GLenum internalFormat, GLint x, GLint y,
                        GLsizei width, GLint border)
{
    copy_image(c, 1, target, level, internalFormat, x, y, width, 1, border);
}

void gli_CopyTexImage2D(struct gl_context *c, GLenum target, GLint level, GLenum internalFormat, GLint x, GLint y,
                        GLsizei width, GLsizei height, GLint border)
{
    copy_image(c, 2, target, level, internalFormat, x, y, width, height, border);
}

void gli_CopyTexSubImage1D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint x, GLint y,
                           GLsizei width)
{
    copy_subimage(c, 1, target, level, xoffset, 0, 0, x, y, width, 1);
}

void gli_CopyTexSubImage2D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x,
                           GLint y, GLsizei width, GLsizei height)
{
    copy_subimage(c, 2, target, level, xoffset, yoffset, 0, x, y, width, height);
}

/* ------------------------------------------------------------ glGetTexImage */

/* the components of a colour format (4.3.2), 0: not one glGetTexImage takes */
static u32 get_ncomp(GLenum format)
{
    switch (format) {
    case GL_RED: case GL_GREEN: case GL_BLUE: case GL_ALPHA: case GL_LUMINANCE: return 1;
    case GL_LUMINANCE_ALPHA: return 2;
    case GL_RGB: return 3;
    case GL_RGBA: return 4;
    case GL_BGR_EXT: return gl_has_bgra() ? 3 : 0;
    case GL_BGRA_EXT: return gl_has_bgra() ? 4 : 0;
    }
    return 0;
}

/* the elements of a type glGetTexImage takes (GL_BITMAP not) */
static u32 get_esize(GLenum type)
{
    return type == GL_BITMAP ? 0u : gl_px_esize(type);
}

/* glGetTexImage's rows: each row of the staging copy (texels, or a row of
 * blocks decoded into its up to four rows of texels) made RGBA by table
 * 6.1 and packed into the client's image */
struct get_rows {
    struct gl_context *c;
    const struct gl_tex_image *im;
    GLenum format, type;
    GLvoid *pixels;
    u32 three, z, lum, bytes;
    u32 depth;                          /* GL_DEPTH_COMPONENT of a depth level: its floats as they are */
    u8 *line, *rgba;                    /* a staging row copied out; RGBA texel rows (four for blocks) */
};

/* texel row y of slice z, RGBA, into the client's image */
static void get_pack(struct get_rows *k, u32 y, u8 *rgba)
{
    const struct gl_tex_image *im = k->im;
    u32 i, bit;
    u8 *dst = k->three ? (u8 *)gl_px_row3(&k->c->pack, im->w, im->h, k->format, k->type, k->pixels, k->z, y, &bit)
                       : (u8 *)gl_px_row(&k->c->pack, im->w, im->h, k->format, k->type, k->pixels, y, &bit);
    /* a luminance is the group's R (above): the pack's L = R + G + B with G = B = 0 */
    if (k->lum)
        for (i = 0; i < im->w; i++) rgba[i * 4 + 1] = rgba[i * 4 + 2] = 0;
    gl_px_pack_rgba8(k->c, &k->c->pack, k->format, k->type, rgba, im->w, dst, 0);   /* no transfer (6.1.4) */
}

static void get_row(void *ctx, u32 r, const u8 *src)
{
    struct get_rows *k = (struct get_rows *)ctx;
    const struct gl_tex_image *im = k->im;
    u32 j, n;
    memcpy(k->line, src, k->bytes);     /* one pass (BAR1 without a read-back buffer) */
    if (k->depth) {                     /* GL_ARB_depth_texture's 6.1.4: each depth, no transfer */
        u32 bit;
        u8 *dst = (u8 *)gl_px_row(&k->c->pack, im->w, im->h, GL_DEPTH_COMPONENT, k->type, k->pixels, r, &bit);
        gl_px_pack_depth(k->c, &k->c->pack, k->type, (const GLfloat *)(const void *)k->line, im->w, dst, 0);
        return;
    }
    if (gl_th_block(im->hw) == 1) {
        gl_tex_stored_to_rgba(im->hw, im->base, k->line, k->rgba, im->w);
        get_pack(k, r, k->rgba);
        return;
    }
    /* a row of blocks: texel rows 4 r .. 4 r + 3 as the card decodes them
     * (D6; RGB DXT1's alpha one, table 6.1's for RGB) */
    n = im->h - 4u * r < 4u ? im->h - 4u * r : 4u;
    gl_dxt_decode_row(im->hw, k->line, im->w, n, k->rgba, im->w * 4u);
    for (j = 0; j < n; j++) get_pack(k, 4u * r + j, k->rgba + j * im->w * 4u);
}

void gli_GetTexImage(struct gl_context *c, GLenum target, GLint level, GLenum format, GLenum type, GLvoid *pixels)
{
    struct gl_tex_target tt;
    struct gl_texobj *t;
    struct gl_tex_image *im;
    struct get_rows k;
    u32 nc, e, z, nz, bw, depth;
    GL_OUTSIDE(c);
    if (!gl_tex_target_of(c, target, GL_TT_ANY, 0, &tt)) return;
    if (!gl_tex_level_ok(&tt, level)) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    nc = get_ncomp(format);
    e = get_esize(type);
    depth = format == GL_DEPTH_COMPONENT && gl_has_depth_tex();     /* GL_ARB_depth_texture's 6.1.4 (D9) */
    /* GL_EXT_paletted_texture: GL_COLOR_INDEX of an index level (G7) */
    if (format == GL_COLOR_INDEX && gl_has_paltex()) nc = 1;
    if ((!nc && !depth) || !e) {        /* GL_COLOR_INDEX, stencil, depth before 1.4 and GL_BITMAP among them */
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (!gl_px_type_ok(c, format, type)) return;   /* GL 1.2's packed types (6.1.4, 3.6.4 table 3.8) */
    t = tt.obj;
    im = gl_tex_image_of(t, tt.face, (u32)level);
    /* GL_COLOR_INDEX of any other level is GL_INVALID_ENUM (P, chapter 6) */
    if (format == GL_COLOR_INDEX && (!im->w || im->base != GL_BASE_INDEX)) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (!im->w) return;                 /* no image: nothing is written */
    if (im->base == GL_BASE_INDEX) {    /* the indices, or through the table in force (pal.c, G7) */
        if (pixels && !gl_scr.lost) gl_pal_get_rows(c, t, im, format, type, pixels, tt.dims == 3);
        return;
    }
    /* GL_ARB_depth_texture's 6.1.4 (D9): depth from a depth level alone, a
     * colour format from a colour level alone */
    if ((im->base == GL_BASE_DEPTH) != (depth != 0)) {
        gl_error_why(c, GL_INVALID_OPERATION, "glGetTexImage in format %x of a %s level", format,
                     im->base == GL_BASE_DEPTH ? "depth" : "colour");
        return;
    }
    if (!pixels || gl_scr.lost || !gl_scr.pb) return;
    if (!im->in_bo) {
        if (!(t->logged & 8)) {
            t->logged |= 8;
            gl_log("texture %u: glGetTexImage of level %d, which has no place in the chain: nothing returned",
                   t->name, level);
        }
        return;
    }
    bw = gl_th_block(im->hw);
    k.c = c;
    k.im = im;
    k.format = format;
    k.type = type;
    k.pixels = pixels;
    k.three = tt.dims == 3;
    k.depth = depth;
    k.lum = format == GL_LUMINANCE || format == GL_LUMINANCE_ALPHA;
    k.bytes = (im->w + bw - 1u) / bw * gl_tex_fmt(im->hw)->bpb;
    nz = tt.dims == 3 ? im->d : 1;
    /* a staging row (at most 4 w + 12 bytes), then RGBA rows (one, or four of blocks) */
    if (!(k.line = (u8 *)gl_alloc(im->w * 4u + 16u + im->w * 4u * bw))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    k.rgba = k.line + im->w * 4u + 16u;
    /* rows in increasing t, the first texel row first (6.1.4); a 3D
     * level's slices in increasing r, each an image of 4.3.2 */
    for (z = 0; z < nz; z++) {
        k.z = z;
        if (gl_tex_get_rows(t, tt.face, (u32)level, z, get_row, &k)) break;
    }
    gl_free(k.line);
}

/* ------------------------------------------------------------ glGetTexLevelParameter */

/* the bits of component pname that storage th keeps of base format
 * `base`: 8 a component, and 4 for the S3TC storages (Mesa's approximate
 * answer for its S3TC formats, format_info.py get_channel_bits; 6.1.3 asks
 * for the actual resolution, which a block format has none of) */
static GLint comp_size(u32 th, u32 base, GLenum pname)
{
    int r = 0, g = 0, b = 0, al = 0, l = 0, i = 0, n = gl_th_block(th) == 4 ? 4 : 8;
    switch (base) {
    case GL_BASE_ALPHA: al = 1; break;
    case GL_BASE_LUMINANCE: l = 1; break;
    case GL_BASE_LUMINANCE_ALPHA: l = al = 1; break;
    case GL_BASE_INTENSITY: i = 1; break;
    case GL_BASE_RGB: r = g = b = 1; break;
    case GL_BASE_RGBA: r = g = b = al = 1; break;
    }
    switch (pname) {
    case GL_TEXTURE_RED_SIZE: return r ? n : 0;
    case GL_TEXTURE_GREEN_SIZE: return g ? n : 0;
    case GL_TEXTURE_BLUE_SIZE: return b ? n : 0;
    case GL_TEXTURE_ALPHA_SIZE: return al ? n : 0;
    case GL_TEXTURE_LUMINANCE_SIZE: return l ? n : 0;
    default: return i ? n : 0;          /* GL_TEXTURE_INTENSITY_SIZE */
    }
}

/* 1 and *v set, or 0 with the error */
static int level_param(struct gl_context *c, GLenum target, GLint level, GLenum pname, GLint *v)
{
    struct gl_tex_target tt;
    const struct gl_tex_image *im;
    u32 one_d;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    if (!gl_tex_target_of(c, target, GL_TT_ANY, 1, &tt)) return 0;
    if (!gl_tex_level_ok(&tt, level)) {
        gl_error(c, GL_INVALID_VALUE);
        return 0;
    }
    one_d = tt.dims == 1;
    im = tt.obj ? gl_tex_image_of(tt.obj, tt.face, (u32)level) : &tt.proxy[level];
    switch (pname) {
    case GL_TEXTURE_WIDTH: *v = im->w ? (GLint)(im->w + 2u * im->border) : 0; return 1;
    case GL_TEXTURE_HEIGHT: *v = im->w ? (GLint)(one_d ? 1u : im->h + 2u * im->border) : 0; return 1;
    case GL_TEXTURE_DEPTH:              /* GL 1.2 (table 6.18): a 1D or 2D level's is 1 */
        if (!gl_has_tex3d()) break;
        *v = im->w ? (GLint)(tt.dims == 3 ? im->d + 2u * im->border : 1u) : 0;
        return 1;
    case GL_TEXTURE_COMPONENTS: *v = im->w ? im->internal : 1; return 1;    /* = GL_TEXTURE_INTERNAL_FORMAT */
    case GL_TEXTURE_BORDER: *v = im->w ? im->border : 0; return 1;
    case GL_TEXTURE_RED_SIZE: case GL_TEXTURE_GREEN_SIZE: case GL_TEXTURE_BLUE_SIZE: case GL_TEXTURE_ALPHA_SIZE:
    case GL_TEXTURE_LUMINANCE_SIZE: case GL_TEXTURE_INTENSITY_SIZE:
        *v = im->w ? comp_size(im->hw, im->base, pname) : 0;
        return 1;
    case GL_TEXTURE_INDEX_SIZE_EXT:     /* GL_EXT_paletted_texture: 8 bits for every index format (G2, G8) */
        if (!gl_has_paltex()) break;
        *v = im->w && im->base == GL_BASE_INDEX ? 8 : 0;
        return 1;
    case GL_TEXTURE_DEPTH_SIZE:         /* GL 1.4 (table 6.16): the depth's resolution, 32 bits (D7) */
        if (!gl_has_depth_tex()) break;
        *v = im->w && im->base == GL_BASE_DEPTH ? 32 : 0;
        return 1;
    case GL_TEXTURE_COMPRESSED:         /* GL 1.3 (table 6.19; texcomp.c: a level of S3TC blocks) */
        if (!gl_caps_core(13)) break;
        *v = gl_tc_level_compressed(im) ? GL_TRUE : GL_FALSE;
        return 1;
    case GL_TEXTURE_COMPRESSED_IMAGE_SIZE:  /* 6.1.3: not on a proxy, nor on a level stored uncompressed */
        if (!gl_caps_core(13)) break;
        if (!tt.obj || !gl_tc_level_compressed(im)) {
            gl_error(c, GL_INVALID_OPERATION);
            return 0;
        }
        *v = (GLint)gl_tc_level_size(im);
        return 1;
    }
    gl_error(c, GL_INVALID_ENUM);
    return 0;
}

void gli_GetTexLevelParameterfv(struct gl_context *c, GLenum target, GLint level, GLenum pname, GLfloat *params)
{
    GLint v;
    if (level_param(c, target, level, pname, &v) && params) *params = (GLfloat)v;
}

void gli_GetTexLevelParameteriv(struct gl_context *c, GLenum target, GLint level, GLenum pname, GLint *params)
{
    GLint v;
    if (level_param(c, target, level, pname, &v) && params) *params = v;
}

/* ------------------------------------------------------------ GL 1.2's 3D images */

/* glTexImage3D, glTexSubImage3D, glCopyTexSubImage3D (1.2.1 3.8.1,
 * 3.8.2): tex.c's image calls of dimensionality 3 and the copy into slice
 * zoffset. glext.in hands them out (and the first two's EXT names) only
 * while GL 1.2 or GL_EXT_texture3D is in force; their targets
 * (GL_TEXTURE_3D, GL_PROXY_TEXTURE_3D) likewise (gl_has_tex3d) */
void gli_TexImage3D(struct gl_context *c, GLenum target, GLint level, GLint internalformat, GLsizei width,
                    GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
    GL_OUTSIDE(c);
    gl_tex_image(c, 3, target, level, internalformat, width, height, depth, border, format, type, pixels);
}

void gli_TexSubImage3D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                       GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const GLvoid *pixels)
{
    GL_OUTSIDE(c);
    gl_tex_subimage(c, 3, target, level, xoffset, yoffset, zoffset, width, height, depth, format, type, pixels);
}

void gli_CopyTexSubImage3D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset,
                           GLint zoffset, GLint x, GLint y, GLsizei width, GLsizei height)
{
    copy_subimage(c, 3, target, level, xoffset, yoffset, zoffset, x, y, width, height);
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

int gl_teximage_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    if (pname == GL_TEXTURE_BINDING_1D) {
        gl_set1(r, GL_K_ENUM, c->bound_1d[c->active_unit]->name);
        return 1;
    }
    if (pname == GL_TEXTURE_BINDING_3D && gl_has_tex3d()) {
        gl_set1(r, GL_K_ENUM, c->bound_3d[c->active_unit]->name);
        return 1;
    }
    return 0;
}
