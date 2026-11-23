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
 *
 * glGetTexImage (6.1.4): the level copied raw by the 2D engine from its
 * chain into the staging buffer in bands (a 3D level slice by slice, each
 * the source at its offset: a source layer other than 0 is a DATA_ERROR on
 * the card, pushbuf/g3d_tex.h), its texels made RGBA by table 6.1 and
 * packed by the pixel core under the pack state (a 3D level's slices as
 * the images of 4.3.2: the image height and skip images; no pixel
 * transfer: 6.1.4; a luminance is the group's R, as Mesa reads 6.1.4:
 * texgetimage.c; glReadPixels' L = R + G + B is 4.3.2's for the
 * framebuffer).
 *
 * glGetTexLevelParameter (6.1.3, table 6.18): the width, height and (GL
 * 1.2) depth with the border (a 1D or 2D level's depth 1, 0 when not
 * defined), the internal format as given (1 for a level not defined),
 * the border, and the component sizes of the storage gl/ keeps the base
 * format in (8 bits for every component it has); GL 1.3's
 * GL_TEXTURE_COMPRESSED (false: no level is compressed, texcomp.c) and
 * GL_TEXTURE_COMPRESSED_IMAGE_SIZE (GL_INVALID_OPERATION therefore).
 */
#include "tex_int.h"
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
    memcpy(k->line, k->staging + (u64)(k->n - 1 - r) * k->spitch, k->w * k->bpp);   /* one pass over BAR1 */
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
    k.staging = (const u8 *)gl_scr.staging.cpu;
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
        if (gl_idle()) break;
        if (gl_tex_put_rows(t, fc, l, tz, tx, ty + (g - g0), w, k.n, fb_row, &k)) break;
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
    pb_space(p, 2 + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_CTL_WORDS);
    pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);    /* the draws before have written it, queued ones read the old */
    pb_nv50_2d_surface_tiled(p, 0, t->bo.gpu + off, lv.tile_mode, lv.bx, lv.by, fmt);
    pb_nv50_2d_surface_tiled(p, 1, dr->color.gpu, 0, dr->d.width, dr->d.height, dr->format);
    pb_nv50_2d_blit_ctl(p, NV50_2D_BLIT_CONTROL_FILTER_POINT_SAMPLE | NV50_2D_BLIT_CONTROL_ORIGIN_CENTER, tx, ty, w,
                        g1 - g0, 1, 0, 0xffffffffu, 0, (s32)x0, 0, (s32)(top + (g1 - g0) - 1), 0);
    t->batch = gl_scr.batch;
    gl_scr.tex_flush = 1;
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
    gl_fb_resolve(dr);                  /* forced FSAA: the samples into the picture read, once */
    t->version++;
    if (blit_ok(c, t, im)) copy_blit(dr, t, fc, l, (u32)tx, (u32)ty, (u32)x0, (u32)y0, (u32)y1, (u32)(x1 - x0));
    else copy_readback(c, dr, t, fc, l, (u32)tx, (u32)ty, (u32)tz, (u32)x0, (u32)y0, (u32)y1, (u32)(x1 - x0));
}

/* 3.8.2: the internal formats of glTexImage but 1, 2, 3 and 4 */
static int copy_internal_ok(struct gl_context *c, GLint internal)
{
    if ((internal >= 1 && internal <= 4) || !gl_tex_base_of(internal)) {
        gl_error(c, GL_INVALID_VALUE);
        return 0;
    }
    return 1;
}

static void copy_image(struct gl_context *c, u32 dims, GLenum target, GLint level, GLenum internal, GLint x, GLint y,
                       GLsizei w, GLsizei h, GLint border)
{
    struct gl_tex_target tt;
    GL_OUTSIDE(c);
    if (!gl_tex_target_of(c, target, dims == 1 ? GL_TT_1D : GL_TT_2D, 0, &tt)) return;
    if (!copy_internal_ok(c, (GLint)internal)) return;
    /* the level defined as glTexImage defines it, then its texels copied */
    if (!gl_tex_image(c, dims, target, level, (GLint)internal, w, h, 1, border, GL_RGBA, GL_UNSIGNED_BYTE, NULL))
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

void gli_GetTexImage(struct gl_context *c, GLenum target, GLint level, GLenum format, GLenum type, GLvoid *pixels)
{
    struct gl_tex_target tt;
    struct gl_texobj *t;
    struct gl_tex_image *im;
    const struct g3d_tex_fmt *f;
    struct g3d_tex_level lv;
    struct pb *p = gl_scr.pb;
    u32 nc, e, spitch, band, y0, n, r, off, lum, z, nz, stop;
    u8 *line;
    GL_OUTSIDE(c);
    if (!gl_tex_target_of(c, target, GL_TT_ANY, 0, &tt)) return;
    if (!gl_tex_level_ok(&tt, level)) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    nc = get_ncomp(format);
    e = get_esize(type);
    if (!nc || !e) {                    /* GL_COLOR_INDEX, depth, stencil and GL_BITMAP among them */
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (!gl_px_type_ok(c, format, type)) return;   /* GL 1.2's packed types (6.1.4, 3.6.4 table 3.8) */
    t = tt.obj;
    im = gl_tex_image_of(t, tt.face, (u32)level);
    if (!im->w || !pixels || gl_scr.lost || !p) return;    /* no image: nothing is written */
    if (!im->in_bo) {
        if (!(t->logged & 8)) {
            t->logged |= 8;
            gl_log("texture %u: glGetTexImage of level %d, which has no place in the chain: nothing returned",
                   t->name, level);
        }
        return;
    }
    f = gl_tex_fmt(im->hw);
    off = gl_tex_level_of(t, tt.face, (u32)level, &lv);
    nz = tt.dims == 3 ? im->d : 1;
    lum = format == GL_LUMINANCE || format == GL_LUMINANCE_ALPHA;
    spitch = pitch_of(im->w, f->bpb);
    band = GL_STAGING_SIZE / spitch;
    if (!(line = (u8 *)gl_alloc(im->w * 8u))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    /* rows in increasing t, the first texel row first (6.1.4); a 3D
     * level's slices in increasing r, each an image of 4.3.2. A slice is
     * the 2D engine's source at its offset (layer 0) */
    for (z = 0, stop = 0; z < nz && !stop; z++)
    for (y0 = 0; y0 < im->h; y0 += n) {
        n = im->h - y0 < band ? im->h - y0 : band;
        pb_space(p, 2 + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS);
        pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);    /* the uploads and copies queued before have landed */
        pb_nv50_2d_surface(p, 0, gl_scr.staging.gpu, spitch, im->w, n, f->copy);
        pb_nv50_2d_surface_tiled3d(p, 1, t->bo.gpu + off + g3d_tex_zslice(&lv, z), lv.tile_mode, lv.depth, 0, lv.bx,
                                   lv.by, f->copy);
        pb_nv50_2d_blit(p, 0, 0, im->w, n, 0, y0);
        if (gl_idle()) {
            stop = 1;
            break;
        }
        for (r = 0; r < n; r++) {
            u8 *rgba = line + im->w * 4u;
            memcpy(line, (const u8 *)gl_scr.staging.cpu + (u64)r * spitch, im->w * f->bpb);
            u32 i, bit;
            u8 *dst = tt.dims == 3 ? (u8 *)gl_px_row3(&c->pack, im->w, im->h, format, type, pixels, z, y0 + r, &bit)
                                   : (u8 *)gl_px_row(&c->pack, im->w, im->h, format, type, pixels, y0 + r, &bit);
            gl_tex_stored_to_rgba(im->hw, im->base, line, rgba, im->w);
            /* a luminance is the group's R (above): the pack's L = R + G + B with G = B = 0 */
            if (lum)
                for (i = 0; i < im->w; i++) rgba[i * 4 + 1] = rgba[i * 4 + 2] = 0;
            gl_px_pack_rgba8(c, &c->pack, format, type, rgba, im->w, dst, 0);   /* no transfer (6.1.4) */
        }
    }
    gl_free(line);
}

/* ------------------------------------------------------------ glGetTexLevelParameter */

/* the bits of component pname that storage th keeps of base format `base` */
static GLint comp_size(u32 th, u32 base, GLenum pname)
{
    int r = 0, g = 0, b = 0, al = 0, l = 0, i = 0;
    (void)th;                           /* every storage keeps 8 bits a component */
    switch (base) {
    case GL_BASE_ALPHA: al = 1; break;
    case GL_BASE_LUMINANCE: l = 1; break;
    case GL_BASE_LUMINANCE_ALPHA: l = al = 1; break;
    case GL_BASE_INTENSITY: i = 1; break;
    case GL_BASE_RGB: r = g = b = 1; break;
    case GL_BASE_RGBA: r = g = b = al = 1; break;
    }
    switch (pname) {
    case GL_TEXTURE_RED_SIZE: return r ? 8 : 0;
    case GL_TEXTURE_GREEN_SIZE: return g ? 8 : 0;
    case GL_TEXTURE_BLUE_SIZE: return b ? 8 : 0;
    case GL_TEXTURE_ALPHA_SIZE: return al ? 8 : 0;
    case GL_TEXTURE_LUMINANCE_SIZE: return l ? 8 : 0;
    default: return i ? 8 : 0;          /* GL_TEXTURE_INTENSITY_SIZE */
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
    case GL_TEXTURE_COMPRESSED:         /* GL 1.3 (table 6.19; texcomp.c, X3: never) */
        if (!gl_caps_core(13)) break;
        *v = gl_tc_level_compressed(im) ? GL_TRUE : GL_FALSE;
        return 1;
    case GL_TEXTURE_COMPRESSED_IMAGE_SIZE:  /* 6.1.3: not on a proxy, nor on a level stored uncompressed */
        if (!gl_caps_core(13)) break;
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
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
