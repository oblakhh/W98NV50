/* SPDX-License-Identifier: MIT */
/*
 * drawpix.c - bitmaps and pixel rectangles (GL 1.1 3.6.4, 3.6.5, 3.7,
 * 4.3.3; docs/history/plans/gl11-plan.md WP3): glBitmap, glDrawPixels,
 * glCopyPixels, glPixelZoom.
 *
 * All three draw at the current raster position (rpos.c) and draw
 * nothing while it is invalid; their fragments take its depth, its eye
 * distance (fog) and, where they have no colour of their own, its colour
 * and texture coordinates. They are drawn as quads through meta.c, so
 * fog, the scissor, alpha, stencil and depth tests, blending, the logic
 * operation, dithering and the masks are the pipeline's own.
 *
 * glBitmap (3.7): no texture. The bitmap is unpacked under the unpack
 * state (no transfer operations), its lower left corner is at
 * (floor(x_rp - x_orig), floor(y_rp - y_orig)), and each run of set bits
 * of a row is one quad of the raster colour (and, GL 1.4, the raster
 * secondary colour, which the colour sum adds as for any fragment),
 * textured by the program's units at the constant raster texture
 * coordinates. Then the position moves by (xmove, ymove). Pixel
 * rectangles have no secondary colour (3.6.4: the group's colour); both
 * take the raster distance as their fog coordinate (meta.c).
 *
 * glDrawPixels of colours and colour indices (3.6.4): the rows are
 * unpacked and transferred by the CPU (pixel.c) into the context's
 * scratch texture (RGBA bytes; a power of two a side that holds the
 * image, grown on demand, an image beyond SCRATCH_MAX a side in tiles),
 * and a quad draws it with GL_REPLACE and GL_NEAREST as texture unit 0.
 * Group (n, m) belongs to the fragments whose centres lie in
 * [x_rp + zx n, x_rp + zx (n + 1)) x [y_rp + zy m, y_rp + zy (m + 1))
 * (glPixelZoom; negative factors mirror): the quad's corners are the
 * integer window positions around those centres and its texture
 * coordinates the image positions there, so every sample of a pixel takes
 * the pixel's group under forced FSAA too. Deviation D1: the fragments
 * are not textured by the program's units (GL: at the raster position's
 * coordinates), logged once when one is on.
 *
 * glCopyPixels of GL_COLOR (4.3.3): the source rectangle's part inside
 * the drawable is read as glReadPixels reads it (fb.c, after the resolve
 * under forced FSAA; pixels outside are undefined and make no fragments),
 * the transfer operations applied, and drawn as above.
 *
 * Depths and stencil indices (glDrawPixels and glCopyPixels of
 * GL_DEPTH_COMPONENT / GL_DEPTH and GL_STENCIL_INDEX / GL_STENCIL):
 * deviation D2, written by the CPU into the depth/stencil buffer
 * (fb.c gl_fb_write_zs) with the same zoom rule.
 *
 * In selection and feedback mode nothing is drawn: select.c gets the
 * command's token and the raster position (gl_select_pixels).
 */
#include "gl_int.h"
#include "pb_nv50.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "nv50_classes.h"

#define S3D NV50_SUBCH_3D
#define SCRATCH_MIN    64u
#define SCRATCH_MAX  2048u              /* a side of the scratch texture: 16 MiB at most */
#define BAND    (1u << 20)              /* texel bytes a ring allocation carries (tex.c) */
#define QUADS       1024u               /* the quads of one draw of a bitmap */

/* ------------------------------------------------------------ helpers */

static s32 ifloor(double v)
{
    s32 i;
    if (!(v == v)) return 0;
    if (v >= 2.0e9) return 2000000000;
    if (v <= -2.0e9) return -2000000000;
    i = (s32)v;
    return (double)i > v ? i - 1 : i;
}

static s32 iceil(double v)
{
    s32 i = ifloor(v);
    return (double)i < v ? i + 1 : i;
}

/* The window columns (or rows) whose centres the groups [i0, i1) of an
 * image at raster coordinate rp under zoom factor z cover: [*lo, *hi).
 * 0: none */
static int zoom_span(GLfloat rp, GLfloat z, u32 i0, u32 i1, s32 *lo, s32 *hi)
{
    double a = (double)rp + (double)z * (double)i0, b = (double)rp + (double)z * (double)i1;
    if (a > b) {
        double t = a;
        a = b;
        b = t;
    }
    *lo = iceil(a - 0.5);
    *hi = iceil(b - 0.5);
    return *hi > *lo;
}

/* the group whose region the centre of window column (row) p lies in */
static s32 zoom_group(GLfloat rp, GLfloat z, s32 p)
{
    return ifloor(((double)p + 0.5 - (double)rp) / (double)z);
}

/* ------------------------------------------------------------ the scratch texture */

static void scratch_drop(struct gl_texobj *t)
{
    if (t->tic >= 0) {                  /* the entry describes nothing from now on; its fence still guards it */
        gl_scr.tic[t->tic].obj = NULL;
        t->tic = -1;
    }
    gl_tex_defer_free(&t->bo, t->batch);
}

/* The context's scratch texture with room for w x h texels: an object of
 * its own outside the texture names, one level of RGBA bytes, sampled
 * GL_NEAREST and clamped to the edge. NULL: no memory (GL_OUT_OF_MEMORY) */
static struct gl_texobj *scratch(struct gl_context *c, u32 w, u32 h)
{
    const struct g3d_tex_fmt *f = gl_tex_fmt(GL_TH_RGBA8);
    struct gl_texobj *t = c->px_tex;
    struct gl_bo bo;
    u32 tw = SCRATCH_MIN, th = SCRATCH_MIN;
    u64 size;
    if (t && t->bo.handle && t->w0 >= w && t->h0 >= h) return t;
    if (!t) {
        if (!(t = (struct gl_texobj *)gl_alloc(sizeof *t))) {
            gl_error(c, GL_OUT_OF_MEMORY);
            return NULL;
        }
        t->refs = 1;
        t->target = GL_TEXTURE_2D;
        t->min_filter = t->mag_filter = GL_NEAREST;
        t->wrap_s = t->wrap_t = t->wrap_r = GL_CLAMP_TO_EDGE;
        t->priority = 1.0f;
        t->max_aniso = 1.0f;
        t->max_level = 1000;
        t->min_lod = -1000.0f;
        t->max_lod = 1000.0f;
        t->tic = -1;
        t->version = 1;
        c->px_tex = t;
    }
    if (t->bo.handle) {                 /* grown: never smaller than it was */
        tw = t->w0;
        th = t->h0;
        scratch_drop(t);
    }
    while (tw < w) tw *= 2;
    while (th < h) th *= 2;
    memset(&t->img[0], 0, sizeof t->img[0]);
    t->w0 = t->h0 = t->nlvl = 0;
    t->version++;
    size = ((u64)g3d_tex_size(f, tw, th, 1, 1) + 4095u) & ~(u64)4095u;
    memset(&bo, 0, sizeof bo);
    if (gl_scr.os.bo_alloc(gl_scr.os.ctx, size, G3D_TEX_KIND, 0, &bo)) {
        /* what waits to be freed may be in the way: once more after the GPU is idle (tex.c chain_alloc) */
        gl_idle();
        gl_tex_reap();
        if (gl_scr.os.bo_alloc(gl_scr.os.ctx, size, G3D_TEX_KIND, 0, &bo)) {
            gl_log("pixel rectangle: no memory for a %ux%u scratch texture (%u KiB)", tw, th, (u32)(size >> 10));
            gl_error(c, GL_OUT_OF_MEMORY);
            return NULL;
        }
    }
    t->bo = bo;
    t->w0 = tw;
    t->h0 = th;
    t->nlvl = 1;
    t->chain_hw = GL_TH_RGBA8;
    t->img[0].w = tw;
    t->img[0].h = th;
    t->img[0].internal = GL_RGBA8;
    t->img[0].base = GL_BASE_RGBA;
    t->img[0].hw = GL_TH_RGBA8;
    t->img[0].in_bo = 1;
    return t;
}

void gl_pixel_context_fini(struct gl_context *c)
{
    if (!c->px_tex) return;
    scratch_drop(c->px_tex);
    gl_free(c->px_tex);
    c->px_tex = NULL;
}

/* an image's rows as RGBA bytes: columns [i, i + n) of row j into dst */
typedef void px_rows(void *ctx, u32 j, u32 i, u32 n, GLubyte *dst);

/* rows [j0, j0 + h) x columns [i0, i0 + w) of an image into the scratch
 * texture's texels from (0, 0), as tex.c's upload does: converted rows in
 * the vertex ring, copied raw by the 2D engine after GRAPH_SERIALIZE (a
 * queued draw reads the old texels first). 0, or non-zero (lost) */
static int scratch_fill(struct gl_texobj *t, u32 i0, u32 j0, u32 w, u32 h, px_rows *rows, void *ctx)
{
    const struct g3d_tex_fmt *f = gl_tex_fmt(GL_TH_RGBA8);
    struct pb *p = gl_scr.pb;
    struct g3d_tex_level lv;
    u32 spitch = (w * f->bpb + 63u) & ~63u, band = BAND / spitch, y0, n, r;
    g3d_tex_level(f, t->w0, t->h0, 0, &lv);
    if (!band) band = 1;
    pb_space(p, 2);
    pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);
    for (y0 = 0; y0 < h; y0 += n) {
        gpu_addr src;
        u8 *dst;
        n = h - y0 < band ? h - y0 : band;
        if (!(dst = (u8 *)gl_ring_bytes(spitch * n, &src))) return 1;
        for (r = 0; r < n; r++) rows(ctx, j0 + y0 + r, i0, w, dst + r * spitch);
        (void)*(volatile u8 *)(dst + (n - 1) * spitch);   /* the rows land before the kick's write */
        pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS);
        pb_nv50_2d_surface_tiled(p, 0, t->bo.gpu, lv.tile_mode, lv.bx, lv.by, f->copy);
        pb_nv50_2d_surface(p, 1, src, spitch, w, n, f->copy);
        pb_nv50_2d_blit(p, 0, y0, w, n, 0, 0);
    }
    t->batch = gl_scr.batch;
    gl_scr.tex_flush = 1;
    return 0;
}

/* ------------------------------------------------------------ colour rectangles */

/* Groups [i0, i0 + w) x [j0, j0 + h) of an image whose group (0, 0) is at
 * the raster position, drawn under the zoom: tile by tile through the
 * scratch texture and a quad (the file's head) */
static void draw_image(struct gl_context *c, u32 i0, u32 j0, u32 w, u32 h, px_rows *rows, void *ctx)
{
    static const GLubyte white[4] = { 255, 255, 255, 255 };
    const struct gl_rpos *rp = &c->rpos;
    GLfloat zx = c->st.zoom_x, zy = c->st.zoom_y;
    u32 ti, tj, u;
    if (!c->dr || gl_scr.lost || zx == 0.0f || zy == 0.0f || !(zx == zx) || !(zy == zy)) return;
    for (u = 0; u < GL_TEX_UNITS; u++)
        if ((c->st.unit_en[u] & ((1ull << GLC_TEXTURE_2D) | (1ull << GLC_TEXTURE_1D) | (1ull << GLC_TEXTURE_CUBE_MAP) |
                                 (1ull << GLC_TEXTURE_3D))) &&
            !(c->logged & GL_LOG_DRAWPIX_TEX)) {
            c->logged |= GL_LOG_DRAWPIX_TEX;
            gl_log("glDrawPixels/glCopyPixels with a texture unit on: the image is not textured (each context logs this once)");
        }
    for (tj = 0; tj < h; tj += SCRATCH_MAX)
        for (ti = 0; ti < w; ti += SCRATCH_MAX) {
            u32 tw = w - ti < SCRATCH_MAX ? w - ti : SCRATCH_MAX, th = h - tj < SCRATCH_MAX ? h - tj : SCRATCH_MAX, k;
            u32 a = i0 + ti, b = j0 + tj;
            s32 x0, x1, y0, y1;
            struct gl_texobj *t;
            struct gl_meta m;
            struct gl_vtxw v[4];
            GLfloat tc[GL_TEX_UNITS][4], px[4], py[4];
            if (!zoom_span(rp->win[0], zx, a, a + tw, &x0, &x1) || !zoom_span(rp->win[1], zy, b, b + th, &y0, &y1)) continue;
            if (x1 <= 0 || y1 <= 0 || x0 >= (s32)c->dr->d.width || y0 >= (s32)c->dr->d.height) continue;
            if (!(t = scratch(c, tw, th)) || scratch_fill(t, a, b, tw, th, rows, ctx)) return;
            px[0] = px[3] = (GLfloat)x0;
            px[1] = px[2] = (GLfloat)x1;
            py[0] = py[1] = (GLfloat)y0;
            py[2] = py[3] = (GLfloat)y1;
            memset(tc, 0, sizeof tc);
            for (k = 0; k < GL_TEX_UNITS; k++) tc[k][3] = 1.0f;
            gl_meta_begin(c, &m, GL_META_TEX, t, rp->win[2], rp->dist);
            for (k = 0; k < 4; k++) {
                /* the image position at the corner, in the tile's texels */
                tc[0][0] = (GLfloat)((((double)px[k] - (double)rp->win[0]) / (double)zx - (double)a) / (double)t->w0);
                tc[0][1] = (GLfloat)((((double)py[k] - (double)rp->win[1]) / (double)zy - (double)b) / (double)t->h0);
                gl_meta_vertex(&m, &v[k], px[k], py[k], white, (const GLfloat (*)[4])tc);
            }
            gl_meta_quads(c, v, 4, 0);
            gl_meta_end(c, &m);
        }
}

struct unpack_ctx {
    struct gl_context *c;
    u32 w, h;
    GLenum format, type;
    const GLvoid *pixels;
};

static void unpack_rows(void *ctx, u32 j, u32 i, u32 n, GLubyte *dst)
{
    const struct unpack_ctx *s = (const struct unpack_ctx *)ctx;
    u32 bit;
    const u8 *row = gl_px_row(&s->c->unpack, s->w, s->h, s->format, s->type, s->pixels, j, &bit);
    if (s->type == GL_BITMAP) bit += i;
    else row += (size_t)i * gl_px_gsize(s->format, s->type);
    gl_px_unpack_rgba8(s->c, &s->c->unpack, s->format, s->type, row, bit, n, dst, GL_PX_XFER);
}

struct copy_ctx {
    struct gl_context *c;
    const GLubyte *rgba;                /* w x h groups from (i0, j0) */
    u32 i0, j0, w;
};

static void copy_rows(void *ctx, u32 j, u32 i, u32 n, GLubyte *dst)
{
    const struct copy_ctx *s = (const struct copy_ctx *)ctx;
    struct gl_pixelstore d;
    gl_px_store_default(&d);
    gl_px_unpack_rgba8(s->c, &d, GL_RGBA, GL_UNSIGNED_BYTE, s->rgba + ((size_t)(j - s->j0) * s->w + (i - s->i0)) * 4, 0, n,
                       dst, GL_PX_XFER);
}

/* ------------------------------------------------------------ depth and stencil rectangles (D2) */

struct zs_ctx {
    struct gl_context *c;
    int depth;
    u32 i0, j0, w, h;                   /* the groups there are values for */
    /* glDrawPixels: the client's image, a row unpacked at a time */
    u32 iw, ih;
    GLenum format, type;
    const GLvoid *pixels;
    s32 have_row;
    GLfloat *zrow;
    GLuint *srow;
    /* glCopyPixels: what was read, w x h from (i0, j0) */
    const GLfloat *z;
    const GLubyte *s;
};

static void zs_row(void *ctx, GLint gy, GLint x0, u32 n, GLfloat *z, GLubyte *s, GLubyte *have)
{
    struct zs_ctx *q = (struct zs_ctx *)ctx;
    const struct gl_context *c = q->c;
    const struct gl_pixelxfer *xf = &c->st.xfer;
    s32 j = zoom_group(c->rpos.win[1], c->st.zoom_y, gy), i;
    u32 k;
    if (j < (s32)q->j0 || j >= (s32)(q->j0 + q->h)) return;
    if (q->pixels && q->have_row != j) {
        u32 bit;
        const u8 *row = gl_px_row(&c->unpack, q->iw, q->ih, q->format, q->type, q->pixels, (u32)j, &bit);
        if (q->depth) gl_px_unpack_depth(c, &c->unpack, q->type, row, q->iw, q->zrow, GL_PX_XFER);
        else gl_px_unpack_index(c, &c->unpack, q->type, row, bit, q->iw, q->srow, GL_PX_XFER | GL_PX_STENCIL);
        q->have_row = j;
    }
    for (k = 0; k < n; k++) {
        i = zoom_group(c->rpos.win[0], c->st.zoom_x, x0 + (GLint)k);
        if (i < (s32)q->i0 || i >= (s32)(q->i0 + q->w)) continue;
        have[k] = 1;
        if (q->pixels) {
            if (q->depth) z[k] = q->zrow[i];
            else s[k] = (GLubyte)q->srow[i];
        } else if (q->depth) {          /* 4.3.3: a copied depth takes the depth scale and bias */
            GLfloat v = q->z[(size_t)((u32)j - q->j0) * q->w + ((u32)i - q->i0)] * xf->depth_scale + xf->depth_bias;
            z[k] = v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f;
        } else {                        /* ... a stencil index the shift, the offset and the stencil map */
            GLuint v = q->s[(size_t)((u32)j - q->j0) * q->w + ((u32)i - q->i0)];
            struct gl_pixelstore d;
            GLuint o;
            gl_px_store_default(&d);
            gl_px_unpack_index(c, &d, GL_UNSIGNED_INT, (const u8 *)&v, 0, 1, &o, GL_PX_XFER | GL_PX_STENCIL);
            s[k] = (GLubyte)o;
        }
    }
}

static void draw_zs(struct gl_context *c, struct zs_ctx *q)
{
    s32 x0, x1, y0, y1;
    GLfloat zx = c->st.zoom_x, zy = c->st.zoom_y;
    if (zx == 0.0f || zy == 0.0f || !(zx == zx) || !(zy == zy)) return;
    if (!zoom_span(c->rpos.win[0], zx, q->i0, q->i0 + q->w, &x0, &x1) ||
        !zoom_span(c->rpos.win[1], zy, q->j0, q->j0 + q->h, &y0, &y1))
        return;
    q->c = c;
    q->have_row = -1;
    gl_fb_write_zs(c, x0, y0, x1, y1, q->depth, zs_row, q);
}

/* ------------------------------------------------------------ entries */

/* the buffer a depth or stencil rectangle needs (3.6.4, 4.3.3:
 * GL_INVALID_OPERATION without it); 1: there */
static int zs_buffer(struct gl_context *c, int depth)
{
    if (c->dr && (depth ? !c->dr->d.depth_bits : !c->dr->d.stencil_bits)) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    return 1;
}

void gli_DrawPixels(struct gl_context *c, GLsizei width, GLsizei height, GLenum format, GLenum type,
                    const GLvoid *pixels)
{
    int zs = format == GL_DEPTH_COMPONENT || format == GL_STENCIL_INDEX;
    GL_OUTSIDE(c);
    if (width < 0 || height < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (!gl_px_ncomp(format) || ((format == GL_BGR_EXT || format == GL_BGRA_EXT) && !gl_has_bgra()) ||
        (!gl_px_esize(type) && type != GL_BITMAP) ||
        (type == GL_BITMAP && format != GL_COLOR_INDEX && format != GL_STENCIL_INDEX)) {
        gl_error_enum(c, format, type);
        return;
    }
    if (!gl_px_type_ok(c, format, type)) return;   /* GL 1.2's packed types (3.6.4, table 3.8) */
    if (zs && !zs_buffer(c, format == GL_DEPTH_COMPONENT)) return;
    if (!c->rpos.valid) return;
    if (c->render_mode != GL_RENDER) {
        gl_select_pixels(c, GL_DRAW_PIXEL_TOKEN);
        return;
    }
    if (!pixels || !width || !height || !c->dr) return;
    if (zs) {
        struct zs_ctx q;
        memset(&q, 0, sizeof q);
        q.depth = format == GL_DEPTH_COMPONENT;
        q.w = q.iw = (u32)width;
        q.h = q.ih = (u32)height;
        q.format = format;
        q.type = type;
        q.pixels = pixels;
        q.zrow = (GLfloat *)gl_alloc((u32)width * sizeof(GLfloat));     /* either kind: both four bytes */
        q.srow = (GLuint *)q.zrow;
        if (!q.zrow) {
            gl_error(c, GL_OUT_OF_MEMORY);
            return;
        }
        draw_zs(c, &q);
        gl_free(q.zrow);
    } else {
        struct unpack_ctx s;
        s.c = c;
        s.w = (u32)width;
        s.h = (u32)height;
        s.format = format;
        s.type = type;
        s.pixels = pixels;
        draw_image(c, 0, 0, (u32)width, (u32)height, unpack_rows, &s);
    }
}

void gli_CopyPixels(struct gl_context *c, GLint x, GLint y, GLsizei width, GLsizei height, GLenum type)
{
    s64 a, b, lo, hi;
    u32 w, h, i0, j0;
    GL_OUTSIDE(c);
    if (type != GL_COLOR && type != GL_DEPTH && type != GL_STENCIL) {
        gl_error_enum(c, type, 0);
        return;
    }
    if (width < 0 || height < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (type != GL_COLOR && !zs_buffer(c, type == GL_DEPTH)) return;
    if (!c->rpos.valid) return;
    if (c->render_mode != GL_RENDER) {
        gl_select_pixels(c, GL_COPY_PIXEL_TOKEN);
        return;
    }
    if (!width || !height || !c->dr) return;
    /* the source's part inside the drawable: the rest is undefined (4.3.3) and makes no fragments */
    a = x;
    b = (s64)x + width;
    lo = y;
    hi = (s64)y + height;
    if (a < 0) a = 0;
    if (lo < 0) lo = 0;
    if (b > (s64)c->dr->d.width) b = c->dr->d.width;
    if (hi > (s64)c->dr->d.height) hi = c->dr->d.height;
    if (b <= a || hi <= lo) return;
    w = (u32)(b - a);
    h = (u32)(hi - lo);
    i0 = (u32)(a - x);
    j0 = (u32)(lo - y);
    if (type == GL_COLOR) {
        struct copy_ctx s;
        GLubyte *rgba = (GLubyte *)gl_alloc(w * h * 4);
        if (!rgba) {
            gl_error(c, GL_OUT_OF_MEMORY);
            return;
        }
        s.c = c;
        s.rgba = rgba;
        s.i0 = i0;
        s.j0 = j0;
        s.w = w;
        if (!gl_fb_read_rgba(c, (GLint)a, (GLint)lo, w, h, rgba)) draw_image(c, i0, j0, w, h, copy_rows, &s);
        gl_free(rgba);
    } else {
        struct zs_ctx q;
        GLfloat *z = type == GL_DEPTH ? (GLfloat *)gl_alloc(w * h * sizeof(GLfloat)) : NULL;
        GLubyte *s = type == GL_STENCIL ? (GLubyte *)gl_alloc(w * h) : NULL;
        if (!z && !s) {
            gl_error(c, GL_OUT_OF_MEMORY);
            return;
        }
        memset(&q, 0, sizeof q);
        q.depth = type == GL_DEPTH;
        q.i0 = i0;
        q.j0 = j0;
        q.w = w;
        q.h = h;
        q.z = z;
        q.s = s;
        if (!gl_fb_read_zs(c, (GLint)a, (GLint)lo, w, h, z, s)) draw_zs(c, &q);
        gl_free(z);
        gl_free(s);
    }
}

void gli_Bitmap(struct gl_context *c, GLsizei width, GLsizei height, GLfloat xorig, GLfloat yorig, GLfloat xmove,
                GLfloat ymove, const GLubyte *bitmap)
{
    struct gl_rpos *rp = &c->rpos;
    GL_OUTSIDE(c);
    if (width < 0 || height < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (!rp->valid) return;             /* 3.7: the command is ignored */
    if (c->render_mode != GL_RENDER) {
        gl_select_pixels(c, GL_BITMAP_TOKEN);
    } else if (bitmap && width && height && c->dr && !gl_scr.lost) {
        /* a position a rounding step below a whole number is that number
         * (Mesa's 0.0001, which its conformance runs need) */
        s32 x0 = ifloor((double)rp->win[0] + 0.0001 - (double)xorig), y0 = ifloor((double)rp->win[1] + 0.0001 - (double)yorig);
        s32 W = (s32)c->dr->d.width, H = (s32)c->dr->d.height, j, i;
        GLfloat tc[GL_TEX_UNITS][4];
        GLubyte col[4];
        struct gl_meta m;
        struct gl_vtxw *v;
        u32 nv = 0, qmask = 0, u, k;
        for (k = 0; k < 4; k++) col[k] = gl_ubyte(rp->color[k]);
        for (u = 0; u < GL_TEX_UNITS; u++) {
            memcpy(tc[u], rp->tc[u], sizeof tc[u]);
            if (tc[u][3] != 1.0f) qmask |= 1u << u;
        }
        c->nv = 0;
        c->imm_wide = GL_LAYOUT_WIDE4;  /* whole wide vertices (gl_meta_quads takes the layout's part) */
        if (gl_vbuf_reserve(c, QUADS * 4)) return;
        v = (struct gl_vtxw *)c->vbuf;
        gl_meta_begin(c, &m, 0, NULL, rp->win[2], rp->dist);
        /* GL 1.4 3.7: the fragments have the raster position's data, its
         * secondary colour too (gl_meta_begin: under lighting the colour
         * sum adds it); before 1.4 the raster position has none */
        if (gl_has_scolor())
            for (k = 0; k < 4; k++) m.scol[k] = gl_ubyte(rp->scolor[k]);
        for (j = y0 < 0 ? -y0 : 0; j < height && y0 + j < H; j++) {
            u32 bit;
            const u8 *row = gl_px_row(&c->unpack, (u32)width, (u32)height, GL_COLOR_INDEX, GL_BITMAP, bitmap, (u32)j, &bit);
            int lsb = c->unpack.lsb_first;
            for (i = x0 < 0 ? -x0 : 0; i < width && x0 + i < W;) {
                s32 e;
                u32 b = bit + (u32)i;
                if (!((row[b >> 3] >> (lsb ? (b & 7u) : 7u - (b & 7u))) & 1u)) {
                    i++;
                    continue;
                }
                for (e = i + 1; e < width && x0 + e < W; e++) {
                    b = bit + (u32)e;
                    if (!((row[b >> 3] >> (lsb ? (b & 7u) : 7u - (b & 7u))) & 1u)) break;
                }
                gl_meta_vertex(&m, &v[nv++], (GLfloat)(x0 + i), (GLfloat)(y0 + j), col, (const GLfloat (*)[4])tc);
                gl_meta_vertex(&m, &v[nv++], (GLfloat)(x0 + e), (GLfloat)(y0 + j), col, (const GLfloat (*)[4])tc);
                gl_meta_vertex(&m, &v[nv++], (GLfloat)(x0 + e), (GLfloat)(y0 + j + 1), col, (const GLfloat (*)[4])tc);
                gl_meta_vertex(&m, &v[nv++], (GLfloat)(x0 + i), (GLfloat)(y0 + j + 1), col, (const GLfloat (*)[4])tc);
                if (nv == QUADS * 4) {
                    gl_meta_quads(c, v, nv, qmask);
                    nv = 0;
                }
                i = e;
            }
        }
        gl_meta_quads(c, v, nv, qmask);
        gl_meta_end(c, &m);
    }
    rp->win[0] += xmove;
    rp->win[1] += ymove;
}

void gli_PixelZoom(struct gl_context *c, GLfloat xfactor, GLfloat yfactor)
{
    GL_OUTSIDE(c);
    c->st.zoom_x = xfactor;
    c->st.zoom_y = yfactor;
}
