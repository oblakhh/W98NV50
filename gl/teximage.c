/* SPDX-License-Identifier: MIT */
/*
 * teximage.c - the texture image commands beyond glTexImage2D and
 * glTexSubImage2D (GL 1.1 3.8.1-3.8.3, 6.1.3, 6.1.4;
 * docs/plans/gl11-plan.md WP4): 1D textures, glCopyTexImage1D/2D,
 * glCopyTexSubImage1D/2D, glGetTexImage, glGetTexLevelParameter, and
 * glGet's GL_TEXTURE_BINDING_1D. The image specification itself is
 * tex.c's (tex_int.h).
 *
 * 1D images are 2D images of height 1 (tex.c), so glTexImage1D and
 * glTexSubImage1D are the 2D calls with one row and no border in t.
 *
 * glCopyTex* (3.8.2): the rectangle of the colour buffer as glCopyPixels
 * would read it, its rows from the lowest up as the texture's rows from
 * t = 0. After gl_fb_resolve (forced FSAA) the rectangle is copied by the
 * 2D engine into the staging buffer after GRAPH_SERIALIZE, so every draw
 * queued before has landed, in bands; the CPU makes RGBA bytes of it as
 * glReadPixels does and the rows go into the level as an upload's do (the
 * storage of any base format: table 3.15). Pixels outside the drawable
 * leave their texels as they were (their values are undefined, 4.3.2).
 *
 * glGetTexImage (6.1.4): the level copied raw by the 2D engine from its
 * chain into the staging buffer in bands, its texels made RGBA by table
 * 6.1 and packed as glReadPixels packs (no pixel transfer: 6.1.4; a
 * luminance is the group's R).
 *
 * glGetTexLevelParameter (6.1.3, table 6.18): the width and height with
 * the border, the internal format as given (1 for a level not defined),
 * the border, and the component sizes of the storage gl/ keeps the base
 * format in (8 bits for every component it has).
 */
#include "tex_int.h"
#include "pb_nv50.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "nv50_classes.h"

#define S3D NV50_SUBCH_3D

static u32 pitch_of(u32 w, u32 bpp) { return (w * bpp + 63u) & ~63u; }

/* ------------------------------------------------------------ 1D images */

void gli_TexImage1D(struct gl_context *c, GLenum target, GLint level, GLint components, GLsizei width,
                    GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
    GL_OUTSIDE(c);
    gl_tex_image(c, 1, target, level, components, width, 1, border, format, type, pixels);
}

void gli_TexSubImage1D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLsizei width,
                       GLenum format, GLenum type, const GLvoid *pixels)
{
    GL_OUTSIDE(c);
    gl_tex_subimage(c, 1, target, level, xoffset, 0, width, 1, format, type, pixels);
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
    const u8 *staging;              /* the band, drawable rows top-down */
    u32 spitch, n, w, bpp, th;
    u8 *line, *rgba;                /* a staging row copied out, the RGBA row */
};

static void fb_row(void *ctx, u32 r, u8 *dst)
{
    struct fb_rows *k = (struct fb_rows *)ctx;
    /* texel row r of the band is GL row g0 + r: drawable row top + n - 1 - r */
    memcpy(k->line, k->staging + (u64)(k->n - 1 - r) * k->spitch, k->w * k->bpp);   /* one pass over BAR1 */
    fb_row_rgba(k->bpp, k->line, k->rgba, k->w);
    gl_tex_rgba_to_stored(k->th, k->rgba, dst, k->w);
}

/* the read-back path: window rows [g0, g1) x columns [x0, x0 + w) of the
 * colour buffer to texels (tx, ty) .. of level l of face fc */
static void copy_readback(struct gl_context *c, struct gl_drawable *dr, struct gl_texobj *t, u32 fc, u32 l, u32 tx, u32 ty, u32 x0,
                          u32 g0, u32 g1, u32 w)
{
    struct pb *p = gl_scr.pb;
    struct fb_rows k;
    u32 band, g;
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
        if (gl_tex_put_rows(t, fc, l, tx, ty + (g - g0), w, k.n, fb_row, &k)) break;
    }
    gl_free(k.line);
}

/* CopyTexSubImage's work (3.8.2): the window rectangle (x, y, w, h) into
 * the level's texels from (tx, ty) (interior coordinates: a border texel,
 * at -1 or at the interior's size, is dropped by E4), both clipped */
static void copy_rect(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 l, GLint tx, GLint ty, GLint x, GLint y,
                      GLsizei w, GLsizei h)
{
    struct gl_tex_image *im = gl_tex_image_of(t, fc, l);
    struct gl_drawable *dr;
    s64 x0 = x, y0 = y, x1 = (s64)x + w, y1 = (s64)y + h, d;
    if (gl_scr.lost || !c->dr || !w || !h) return;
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
    copy_readback(c, dr, t, fc, l, (u32)tx, (u32)ty, (u32)x0, (u32)y0, (u32)y1, (u32)(x1 - x0));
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
    if (!gl_tex_target_of(c, target, dims, 0, &tt)) return;
    if (!copy_internal_ok(c, (GLint)internal)) return;
    /* the level defined as glTexImage defines it, then its texels copied */
    if (!gl_tex_image(c, dims, target, level, (GLint)internal, w, h, border, GL_RGBA, GL_UNSIGNED_BYTE, NULL)) return;
    if (border) {                       /* E4: the interior is (x + 1, y + 1) on; a 1D image has no border in t */
        x += 1;
        w -= 2;
        if (dims == 2) {
            y += 1;
            h -= 2;
        }
    }
    copy_rect(c, tt.obj, tt.face, (u32)level, 0, 0, x, y, w, h);
}

static void copy_subimage(struct gl_context *c, u32 dims, GLenum target, GLint level, GLint xoff, GLint yoff, GLint x,
                          GLint y, GLsizei w, GLsizei h)
{
    struct gl_tex_target tt;
    struct gl_tex_image *im;
    s64 b, bh;
    GL_OUTSIDE(c);
    if (!gl_tex_target_of(c, target, dims, 0, &tt)) return;
    if (level < 0 || level >= GL_TEX_LEVELS) {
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
    if (w < 0 || h < 0 || xoff < -b || yoff < -bh || (s64)xoff + w > (s64)im->w + b ||
        (s64)yoff + h > (s64)im->h + bh) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    copy_rect(c, tt.obj, tt.face, (u32)level, xoff, yoff, x, y, w, h);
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
    copy_subimage(c, 1, target, level, xoffset, 0, x, y, width, 1);
}

void gli_CopyTexSubImage2D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x,
                           GLint y, GLsizei width, GLsizei height)
{
    copy_subimage(c, 2, target, level, xoffset, yoffset, x, y, width, height);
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
    case GL_BGR_EXT: return gl_caps_has_ext("GL_EXT_bgra") ? 3 : 0;
    case GL_BGRA_EXT: return gl_caps_has_ext("GL_EXT_bgra") ? 4 : 0;
    }
    return 0;
}

static u32 get_esize(GLenum type)
{
    switch (type) {
    case GL_UNSIGNED_BYTE: case GL_BYTE: return 1;
    case GL_UNSIGNED_SHORT: case GL_SHORT: return 2;
    case GL_UNSIGNED_INT: case GL_INT: case GL_FLOAT: return 4;
    }
    return 0;
}

/* 4.3.2's final conversion of a component in [0, 1] to `type` (table 2.6
 * inverted: unsigned c (2^b - 1), signed ((2^b - 1) c - 1) / 2, rounded
 * to the nearest) */
static void put_comp(u8 *dst, GLenum type, GLdouble v)
{
    GLfloat f = (GLfloat)v;
    switch (type) {
    case GL_UNSIGNED_BYTE: *dst = (u8)(v * 255.0 + 0.5); break;
    case GL_BYTE: *(GLbyte *)dst = (GLbyte)((v * 255.0 - 1.0) / 2.0 + 0.5); break;
    case GL_UNSIGNED_SHORT: { GLushort s = (GLushort)(v * 65535.0 + 0.5); memcpy(dst, &s, 2); break; }
    case GL_SHORT: { GLshort s = (GLshort)((v * 65535.0 - 1.0) / 2.0 + 0.5); memcpy(dst, &s, 2); break; }
    case GL_UNSIGNED_INT: {
        GLdouble d = v * 4294967295.0 + 0.5;
        GLuint u = d >= 4294967295.0 ? 4294967295u : (GLuint)d;
        memcpy(dst, &u, 4);
        break;
    }
    case GL_INT: {
        GLdouble d = (v * 4294967295.0 - 1.0) / 2.0 + 0.5;
        GLint i = d >= 2147483647.0 ? 2147483647 : (GLint)d;
        memcpy(dst, &i, 4);
        break;
    }
    default: memcpy(dst, &f, 4); break;  /* GL_FLOAT */
    }
}

/* one RGBA texel as the components of `format`. A luminance is the
 * group's R: table 6.1 puts a luminance texture's L there with G = B = 0,
 * and of an RGB image GL_LUMINANCE gives R, as Mesa reads 6.1.4
 * (texgetimage.c; glReadPixels' L = R + G + B is 4.3.2's for the
 * framebuffer) */
static u32 rgba_comps(GLenum format, const u8 *px, GLdouble *out)
{
    GLdouble r = px[0] / 255.0, g = px[1] / 255.0, b = px[2] / 255.0, a = px[3] / 255.0, l = r;
    switch (format) {
    case GL_RED: out[0] = r; return 1;
    case GL_GREEN: out[0] = g; return 1;
    case GL_BLUE: out[0] = b; return 1;
    case GL_ALPHA: out[0] = a; return 1;
    case GL_LUMINANCE: out[0] = l; return 1;
    case GL_LUMINANCE_ALPHA: out[0] = l; out[1] = a; return 2;
    case GL_RGB: out[0] = r; out[1] = g; out[2] = b; return 3;
    case GL_BGR_EXT: out[0] = b; out[1] = g; out[2] = r; return 3;
    case GL_BGRA_EXT: out[0] = b; out[1] = g; out[2] = r; out[3] = a; return 4;
    default: out[0] = r; out[1] = g; out[2] = b; out[3] = a; return 4;
    }
}

/* a row of RGBA texels into client memory as format and type */
static void pack_row(GLenum format, GLenum type, const u8 *rgba, u8 *dst, u32 w)
{
    u32 i, k, e = get_esize(type);
    if (type == GL_UNSIGNED_BYTE && format == GL_RGBA) {
        memcpy(dst, rgba, w * 4u);
        return;
    }
    for (i = 0; i < w; i++, rgba += 4) {
        GLdouble f[4];
        u32 n = rgba_comps(format, rgba, f);
        for (k = 0; k < n; k++, dst += e) put_comp(dst, type, f[k]);
    }
}

void gli_GetTexImage(struct gl_context *c, GLenum target, GLint level, GLenum format, GLenum type, GLvoid *pixels)
{
    struct gl_tex_target tt;
    struct gl_texobj *t;
    struct gl_tex_image *im;
    const struct g3d_tex_fmt *f;
    struct g3d_tex_level lv;
    struct pb *p = gl_scr.pb;
    u32 nc, e, stride, row, spitch, band, y0, n, r, off, a;
    u8 *line;
    GL_OUTSIDE(c);
    if (!gl_tex_target_of(c, target, 3, 0, &tt)) return;
    if (level < 0 || level >= GL_TEX_LEVELS) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    nc = get_ncomp(format);
    e = get_esize(type);
    if (!nc || !e) {                    /* GL_COLOR_INDEX, depth, stencil and GL_BITMAP among them */
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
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
    off = g3d_tex_level(f, t->w0, t->h0, (u32)level, &lv) + tt.face * t->face_stride;
    a = (u32)c->pack.alignment;
    row = im->w * nc * e;
    stride = e >= a ? row : (row + a - 1) / a * a;
    spitch = pitch_of(im->w, f->bpb);
    band = GL_STAGING_SIZE / spitch;
    if (!(line = (u8 *)gl_alloc(im->w * 8u))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    /* rows in increasing t, the first texel row first (6.1.4) */
    for (y0 = 0; y0 < im->h; y0 += n) {
        n = im->h - y0 < band ? im->h - y0 : band;
        pb_space(p, 2 + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS);
        pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);    /* the uploads and copies queued before have landed */
        pb_nv50_2d_surface(p, 0, gl_scr.staging.gpu, spitch, im->w, n, f->copy);
        pb_nv50_2d_surface_tiled(p, 1, t->bo.gpu + off, lv.tile_mode, lv.bx, lv.by, f->copy);
        pb_nv50_2d_blit(p, 0, 0, im->w, n, 0, y0);
        if (gl_idle()) break;
        for (r = 0; r < n; r++) {
            u8 *rgba = line + im->w * 4u;
            memcpy(line, (const u8 *)gl_scr.staging.cpu + (u64)r * spitch, im->w * f->bpb);
            gl_tex_stored_to_rgba(im->hw, im->base, line, rgba, im->w);
            pack_row(format, type, rgba, (u8 *)pixels + (u64)(y0 + r) * stride, im->w);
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
    if (!gl_tex_target_of(c, target, 3, 1, &tt)) return 0;
    if (level < 0 || level >= GL_TEX_LEVELS) {
        gl_error(c, GL_INVALID_VALUE);
        return 0;
    }
    one_d = target == GL_TEXTURE_1D || target == GL_PROXY_TEXTURE_1D;
    im = tt.obj ? gl_tex_image_of(tt.obj, tt.face, (u32)level) : &tt.proxy[level];
    switch (pname) {
    case GL_TEXTURE_WIDTH: *v = im->w ? (GLint)(im->w + 2u * im->border) : 0; return 1;
    case GL_TEXTURE_HEIGHT: *v = im->w ? (GLint)(one_d ? 1u : im->h + 2u * im->border) : 0; return 1;
    case GL_TEXTURE_COMPONENTS: *v = im->w ? im->internal : 1; return 1;    /* = GL_TEXTURE_INTERNAL_FORMAT */
    case GL_TEXTURE_BORDER: *v = im->w ? im->border : 0; return 1;
    case GL_TEXTURE_RED_SIZE: case GL_TEXTURE_GREEN_SIZE: case GL_TEXTURE_BLUE_SIZE: case GL_TEXTURE_ALPHA_SIZE:
    case GL_TEXTURE_LUMINANCE_SIZE: case GL_TEXTURE_INTENSITY_SIZE:
        *v = im->w ? comp_size(im->hw, im->base, pname) : 0;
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

/* ------------------------------------------------------------ hooks (gl_int.h) */

int gl_teximage_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    if (pname == GL_TEXTURE_BINDING_1D) {
        gl_set1(r, GL_K_ENUM, c->bound_1d[c->active_unit]->name);
        return 1;
    }
    return 0;
}
