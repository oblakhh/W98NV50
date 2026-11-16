/*
 * fb.c - a drawable's buffers, glClear, glReadPixels and the copy out
 * (docs/plans/opengl-plan.md 4.3, 4.5, 4.6).
 *
 * Buffers: the colour buffer block-linear, tile mode 0, kind 0x70, in the
 * desktop's format (BGRA8_UNORM or B5G6R5_UNORM); the depth buffer
 * Z32_FLOAT with 8 bits of stencil (kind 0x60, Z32_S8_X24_FLOAT: depth is
 * always float, the owner's rule; a depth buffer needs a block-linear
 * colour target, docs/hw/3d.md "Depth and stencil"). Sizes as gpu3d.c /
 * core/msaa.c: rows of 64-byte multiples, heights rounded to the 4-row GOB.
 *
 * New buffers are cleared once before their first use (colour 0, depth
 * 1, stencil 0, GL's default clear values; gl_fb_bind): GL leaves their
 * contents undefined, but a Z32_FLOAT buffer holds whatever VRAM held,
 * negative depths and NaNs among it, which fail even a fragment at window
 * depth 0 under GL_LEQUAL; with the integer depth buffers of the drivers
 * the games ran on, every stored depth lies in [0, 1] and such a fragment
 * always passes. Return to Castle Wolfenstein draws its cinematics'
 * letterbox bars that way on a depth buffer it has never cleared
 * (docs/compat.md, G10).
 *
 * Copies out (glReadPixels, gl_drv_present) are 2D-engine blits from the
 * block-linear colour buffer to a pitch-linear surface (pushbuf/pb_nv50.c;
 * shader-gpu rtcopy, docs/hw/2d.md, 2026-11-03), after
 * GRAPH_SERIALIZE so the frame's 3D writes have landed (hal32/d3d/zpass.c
 * does the same before its copies out). Depth and stencil (G9) come out of
 * the depth/stencil buffer by M2MF, raw, after the same serialisation.
 *
 * The front buffer (4.5): there is none; glDrawBuffer(GL_FRONT) draws into
 * the back buffer and glFlush/glFinish hand the drawable to the shell
 * (gl_os.front), which copies it to the window as a swap does, without the
 * swap's waits. WGL_EXT_swap_control's interval is kept per drawable for
 * the shell's swap rule.
 */
#include "gl_int.h"
#include "pb_nv50.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "nv50_classes.h"

#define S3D NV50_SUBCH_3D
#define KIND_COLOR NV_G80_STORAGE_TYPE_BLOCKLINEAR          /* 0x70, 1x: core/msaa.c nv50_ms_kind */
#define KIND_ZETA  NV_G80_STORAGE_TYPE_Z32_S8_X24_MS1       /* 0x60 */

static u32 pitch_of(u32 w, u32 bpp) { return (w * bpp + 63u) & ~63u; }
static u32 rows_of(u32 h) { return (h + 3u) & ~3u; }

int gl_fb_alloc(struct gl_drawable *dr, u32 w, u32 h)
{
    struct gl_bo col, z;
    u32 bpp = dr->d.color == GL_DRV_COLOR_B5G6R5 ? 2 : 4;
    if (w == 0 || h == 0 || w > GL_MAX_DIM || h > GL_MAX_DIM) {
        gl_log("drawable %ux%u: out of range", w, h);
        return 1;
    }
    memset(&col, 0, sizeof col);
    memset(&z, 0, sizeof z);
    if (gl_scr.os.bo_alloc(gl_scr.os.ctx, (u64)pitch_of(w, bpp) * rows_of(h), KIND_COLOR, 0, &col)) {
        gl_log("drawable %ux%u: no colour buffer", w, h);
        return 1;
    }
    if (gl_scr.os.bo_alloc(gl_scr.os.ctx, (u64)pitch_of(w, 8) * rows_of(h), KIND_ZETA, 0, &z)) {
        gl_log("drawable %ux%u: no depth buffer", w, h);
        gl_scr.os.bo_free(gl_scr.os.ctx, &col);
        return 1;
    }
    if (dr->color.handle) {             /* a resize: the old buffers go once the GPU is done with them */
        if (gl_scr.fb == dr) gl_kick(); /* its draws not yet kicked (gl_kick sets last_seq) */
        gl_wait(dr->last_seq);
        gl_fb_free(dr);
    }
    dr->color = col;
    dr->zeta = z;
    dr->d.width = w;
    dr->d.height = h;
    dr->bpp = bpp;
    dr->format = bpp == 2 ? NV_G80_SURFACE_FORMAT_B5G6R5_UNORM : NV_G80_SURFACE_FORMAT_BGRA8_UNORM;
    dr->fresh = 1;
    return 0;
}

void gl_fb_free(struct gl_drawable *dr)
{
    if (dr->color.handle) gl_scr.os.bo_free(gl_scr.os.ctx, &dr->color);
    if (dr->zeta.handle) gl_scr.os.bo_free(gl_scr.os.ctx, &dr->zeta);
    memset(&dr->color, 0, sizeof dr->color);
    memset(&dr->zeta, 0, sizeof dr->zeta);
}

/* new buffers' first contents (above): every channel, depth and stencil
 * cleared over the whole drawable. Right after g3d_targets and g3d_zeta:
 * the screen scissor, the viewport and the scissor are the whole target,
 * depth writes are on; the stencil write mask is set to all bits here
 * (gl_validate emits the context's state again after a bind) */
static void fb_init(struct gl_drawable *dr)
{
    struct pb *p = gl_scr.pb;
    u32 i;
    pb_space(p, 17);
    pb_method1(p, S3D, NV50_3D_STENCIL_FRONT_MASK, 0xff);
    pb_method1(p, S3D, NV50_3D_RT_ARRAY_MODE, 512);
    pb_begin(p, S3D, NV50_3D_CLEAR_COLOR(0), 4);
    for (i = 0; i < 4; i++) pb_push(p, 0);
    pb_method1(p, S3D, NV50_3D_CLEAR_DEPTH, gl_fui(1.0f));
    pb_method1(p, S3D, NV50_3D_CLEAR_STENCIL, 0);
    pb_method1(p, S3D, NV50_3D_CLEAR_BUFFERS, NV50_3D_CLEAR_BUFFERS_R | NV50_3D_CLEAR_BUFFERS_G | NV50_3D_CLEAR_BUFFERS_B |
               NV50_3D_CLEAR_BUFFERS_A | NV50_3D_CLEAR_BUFFERS_Z | NV50_3D_CLEAR_BUFFERS_S);
    pb_method1(p, S3D, NV50_3D_RT_ARRAY_MODE, 0);
    dr->fresh = 0;
}

/* nv50_validate_fb (state_validate.c:20-147) through g3d.c: one target,
 * the zeta buffer; g3d_zeta turns the depth test on (ALWAYS, writes), so
 * the caller marks the context's depth state dirty. A drawable's new
 * buffers are cleared here, once (fb_init) */
void gl_fb_bind(struct gl_drawable *dr)
{
    struct g3d_rt rt;
    /* the batch not yet kicked draws into the drawable bound so far: kick
     * it, so that drawable's last_seq covers it (freeing waits for that) */
    if (gl_scr.fb && gl_scr.fb != dr) gl_kick();
    rt.addr = dr->color.gpu;
    rt.format = dr->format;
    rt.tiled = 1;
    rt.pitch = pitch_of(dr->d.width, dr->bpp);
    g3d_targets(gl_scr.pb, 1, &rt, dr->d.width, dr->d.height, 0, 0);
    g3d_zeta(gl_scr.pb, dr->zeta.gpu, NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT, dr->d.width, dr->d.height, 0, 0);
    if (dr->fresh) fb_init(dr);
    gl_scr.fb = dr;
}

/* ------------------------------------------------------------ glClear */

/* nv50_clear with a scissor state (surface.c:457-562, pushbuf/g3d.c
 * g3d_clear) with the channels of the colour mask: CLEAR_BUFFERS takes R,
 * G, B and A separately. GL's clear obeys the scissor box and the write
 * masks, not the viewport (4.2.3); VIEWPORT_HORIZ(0), which bounds clears
 * (CLEAR_RECT_VIEWPORT), stays the whole drawable (g3d_targets). */
void gli_Clear(struct gl_context *c, GLbitfield mask)
{
    struct gl_drawable *dr;
    struct pb *p;
    const struct gl_state *s = &c->st;
    u32 x0, y0, x1, y1, mode = 0, i;
    GL_OUTSIDE(c);
    if (mask & ~(GLbitfield)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_ACCUM_BUFFER_BIT)) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (gl_scr.lost || !(dr = c->dr)) return;
    if (gl_scr.owner != c || gl_scr.fb != dr) {
        if (!gl_validate(c)) return;    /* binds the targets, emits the state */
    } else if (c->dirty & GL_D_SCISSOR) {
        gl_hw_emit(c, GL_D_SCISSOR);
        c->dirty &= ~GL_D_SCISSOR;
    }
    if (gl_on(c, GLC_SCISSOR_TEST)) {
        gl_box_to_rows(dr, s->sc_x, s->sc_y, s->sc_w, s->sc_h, &x0, &y0, &x1, &y1);
    } else {
        x0 = y0 = 0;
        x1 = dr->d.width;
        y1 = dr->d.height;
    }
    if (x1 <= x0 || y1 <= y0) return;
    if ((mask & GL_COLOR_BUFFER_BIT) && s->draw_buffer != GL_NONE) {
        if (s->color_mask[0]) mode |= NV50_3D_CLEAR_BUFFERS_R;
        if (s->color_mask[1]) mode |= NV50_3D_CLEAR_BUFFERS_G;
        if (s->color_mask[2]) mode |= NV50_3D_CLEAR_BUFFERS_B;
        if (s->color_mask[3]) mode |= NV50_3D_CLEAR_BUFFERS_A;
    }
    if ((mask & GL_DEPTH_BUFFER_BIT) && s->depth_mask && dr->d.depth_bits) mode |= NV50_3D_CLEAR_BUFFERS_Z;
    if ((mask & GL_STENCIL_BUFFER_BIT) && dr->d.stencil_bits && (s->stencil_wmask & 0xff)) {
        if ((s->stencil_wmask & 0xff) != 0xff && !(c->logged & GL_LOG_CLEARMASK)) {
            c->logged |= GL_LOG_CLEARMASK;
            gl_log("glClear with stencil mask 0x%x: every stencil bit cleared (not implemented)", s->stencil_wmask);
        }
        mode |= NV50_3D_CLEAR_BUFFERS_S;
    }
    if (!mode) return;
    p = gl_scr.pb;
    pb_space(p, 24);
    pb_begin(p, S3D, NV50_3D_SCREEN_SCISSOR_HORIZ, 2);
    pb_push(p, x0 | (x1 - x0) << 16);
    pb_push(p, y0 | (y1 - y0) << 16);
    pb_method1(p, S3D, NV50_3D_RT_ARRAY_MODE, 512);
    if (mode & (NV50_3D_CLEAR_BUFFERS_R | NV50_3D_CLEAR_BUFFERS_G | NV50_3D_CLEAR_BUFFERS_B | NV50_3D_CLEAR_BUFFERS_A)) {
        pb_begin(p, S3D, NV50_3D_CLEAR_COLOR(0), 4);
        for (i = 0; i < 4; i++) pb_push(p, gl_fui(s->clear_color[i]));
    }
    if (mode & NV50_3D_CLEAR_BUFFERS_Z) pb_method1(p, S3D, NV50_3D_CLEAR_DEPTH, gl_fui(s->clear_depth));
    if (mode & NV50_3D_CLEAR_BUFFERS_S) pb_method1(p, S3D, NV50_3D_CLEAR_STENCIL, (u32)s->clear_stencil & 0xff);
    pb_method1(p, S3D, NV50_3D_CLEAR_BUFFERS, mode);
    pb_method1(p, S3D, NV50_3D_RT_ARRAY_MODE, 0);
    pb_begin(p, S3D, NV50_3D_SCREEN_SCISSOR_HORIZ, 2);
    pb_push(p, dr->d.width << 16);
    pb_push(p, dr->d.height << 16);
}

/* ------------------------------------------------------------ copies out */

/* rows [y0, y0 + rows) x columns [x0, x0 + w) of the colour buffer to
 * (dx, dy) of a pitch-linear surface */
static void copy_out(struct gl_drawable *dr, gpu_addr dst, u32 dpitch, u32 dw, u32 dh, u32 dx, u32 dy,
                     u32 x0, u32 y0, u32 w, u32 rows)
{
    struct pb *p = gl_scr.pb;
    pb_space(p, 4 + PB_NV50_2D_SURFACE_WORDS * 2 + PB_NV50_2D_BLIT_WORDS);
    pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);
    pb_nv50_2d_surface(p, 0, dst, dpitch, dw, dh, dr->format);
    pb_nv50_2d_surface_tiled(p, 1, dr->color.gpu, 0, dr->d.width, dr->d.height, dr->format);
    pb_nv50_2d_blit(p, dx, dy, w, rows, x0, y0);
}

/* the targets bound and every draw before this queued: what a copy out
 * of the drawable needs */
static int ready(struct gl_context *c)
{
    if (gl_scr.lost || !c->dr) return 0;
    if (gl_scr.fb != c->dr && !gl_validate(c)) return 0;
    return 1;
}

/* 8-bit value of a framebuffer component of `bits` bits (the conversion
 * of 4.3.2: to [0, 1], then to the unsigned byte, rounding) */
static GLubyte expand(u32 q, u32 bits)
{
    u32 max = (1u << bits) - 1u;
    return (GLubyte)((q * 255u * 2u + max) / (2u * max));
}

/* one pixel of the staging copy as RGBA bytes */
static void fetch(const struct gl_drawable *dr, const u8 *src, GLubyte out[4])
{
    if (dr->bpp == 4) {                 /* BGRA8_UNORM: bytes B, G, R, A */
        out[0] = src[2];
        out[1] = src[1];
        out[2] = src[0];
        out[3] = src[3];
    } else {                            /* B5G6R5_UNORM: no alpha (reads 1, 4.3.2) */
        u32 v = (u32)src[0] | (u32)src[1] << 8;
        out[0] = expand(v >> 11, 5);
        out[1] = expand((v >> 5) & 63u, 6);
        out[2] = expand(v & 31u, 5);
        out[3] = 255;
    }
}

static u32 ncomp(GLenum format)
{
    switch (format) {
    case GL_RED: case GL_GREEN: case GL_BLUE: case GL_ALPHA: case GL_LUMINANCE: return 1;
    case GL_LUMINANCE_ALPHA: return 2;
    case GL_RGB: return 3;
    case GL_RGBA: return 4;
    case GL_BGR_EXT: return gl_caps_has_ext("GL_EXT_bgra") ? 3 : 0;      /* B, G, R */
    case GL_BGRA_EXT: return gl_caps_has_ext("GL_EXT_bgra") ? 4 : 0;
    }
    return 0;
}

/* the components of `format` from an RGBA pixel, as floats in [0, 1] */
static void pack_px(GLenum format, const GLubyte px[4], GLfloat out[4])
{
    GLfloat r = GL_NUB(px[0]), g = GL_NUB(px[1]), b = GL_NUB(px[2]), a = GL_NUB(px[3]), l;
    switch (format) {
    case GL_RED: out[0] = r; break;
    case GL_GREEN: out[0] = g; break;
    case GL_BLUE: out[0] = b; break;
    case GL_ALPHA: out[0] = a; break;
    case GL_LUMINANCE: l = r + g + b; out[0] = l > 1.0f ? 1.0f : l; break;   /* 4.3.2: L = R + G + B, clamped */
    case GL_LUMINANCE_ALPHA: l = r + g + b; out[0] = l > 1.0f ? 1.0f : l; out[1] = a; break;
    case GL_RGB: out[0] = r; out[1] = g; out[2] = b; break;
    case GL_BGR_EXT: out[0] = b; out[1] = g; out[2] = r; break;
    case GL_BGRA_EXT: out[0] = b; out[1] = g; out[2] = r; out[3] = a; break;
    default: out[0] = r; out[1] = g; out[2] = b; out[3] = a; break;
    }
}

/* ------------------------------------------------------------ depth and stencil read-back (G9) */

/* An element of the depth/stencil buffer (Z32_S8_X24_FLOAT, kind 0x60) as
 * M2MF copies it out of the block-linear buffer: 8 bytes, the depth a
 * float in the first four, the stencil index in the fifth (docs/hw/3d.md
 * "Depth and stencil", measured by gl-gpu read/depth and read/stencil). */
#define ZS_BYTES 8u
#define ZS_Z     0u
#define ZS_S     4u

/* bytes of an element of `type` for depth and stencil data (4.3.2; GL_BITMAP
 * is no element type here) */
static u32 zs_esize(GLenum type)
{
    switch (type) {
    case GL_UNSIGNED_BYTE: case GL_BYTE: return 1;
    case GL_UNSIGNED_SHORT: case GL_SHORT: return 2;
    case GL_UNSIGNED_INT: case GL_INT: case GL_FLOAT: return 4;
    }
    return 0;
}

/* a non-negative double below 2^32 to the nearest u32 below it (no
 * unsigned conversion: gl/ has no C runtime for one) */
static u32 trunc_u32(double v)
{
    if (v >= 4294967295.0) return 0xffffffffu;
    if (v >= 2147483648.0) return (u32)(s32)(v - 2147483648.0) + 0x80000000u;
    return (u32)(s32)v;
}

/* a depth value as `type` (4.3.2 "Final Conversion"): clamped to [0, 1]
 * (a NaN reads 0), then table 4.7: c (2^n - 1) for the unsigned types and
 * ((2^n - 1) c - 1) / 2 for the signed ones, rounded to the nearest */
static void put_depth(u8 *dst, GLenum type, GLfloat z)
{
    double c = z > 0.0f ? (z < 1.0f ? (double)z : 1.0) : 0.0;
    GLfloat f;
    u8 b;
    s8 sb;
    u16 us;
    s16 ss;
    u32 ui;
    s32 si;
    switch (type) {
    case GL_FLOAT: f = (GLfloat)c; memcpy(dst, &f, 4); return;
    case GL_UNSIGNED_BYTE: b = (u8)trunc_u32(c * 255.0 + 0.5); *dst = b; return;
    case GL_BYTE: sb = (s8)trunc_u32(c * 127.5); memcpy(dst, &sb, 1); return;     /* ((255 c - 1) / 2) + 1/2 */
    case GL_UNSIGNED_SHORT: us = (u16)trunc_u32(c * 65535.0 + 0.5); memcpy(dst, &us, 2); return;
    case GL_SHORT: ss = (s16)trunc_u32(c * 32767.5); memcpy(dst, &ss, 2); return;
    case GL_UNSIGNED_INT: ui = trunc_u32(c * 4294967295.0 + 0.5); memcpy(dst, &ui, 4); return;
    case GL_INT: si = (s32)trunc_u32(c * 2147483647.5); memcpy(dst, &si, 4); return;
    }
}

/* a stencil index as `type` (4.3.2): masked to the type's bits (table
 * 4.6), or converted to a float. Index shift, offset and the stencil map
 * (glPixelTransfer, glPixelMap) are at their initial values: both are
 * stubs. */
static void put_stencil(u8 *dst, GLenum type, u32 s)
{
    GLfloat f;
    u16 us;
    u32 ui;
    switch (type) {
    case GL_FLOAT: f = (GLfloat)s; memcpy(dst, &f, 4); return;
    case GL_UNSIGNED_BYTE: *dst = (u8)s; return;
    case GL_BYTE: *dst = (u8)(s & 0x7fu); return;
    case GL_UNSIGNED_SHORT: case GL_SHORT: us = (u16)s; memcpy(dst, &us, 2); return;
    case GL_UNSIGNED_INT: case GL_INT: ui = s; memcpy(dst, &ui, 4); return;
    }
}

/* glReadPixels of GL_DEPTH_COMPONENT or GL_STENCIL_INDEX: the rows are
 * copied out of the depth/stencil buffer by M2MF (the 2D engine has no
 * format for it; Mesa reads zeta buffers with M2MF too) into the staging
 * buffer, the CPU converts. Quake III reads one depth at a time for its
 * flares and the whole stencil buffer under r_measureOverdraw. */
static void read_zs(struct gl_context *c, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type,
                    GLvoid *pixels)
{
    struct gl_drawable *dr = c->dr;
    struct pb *p;
    u32 esize = zs_esize(type), rowbytes, stride, align, x0, x1, g0, g1, spitch, band;
    if (!esize) {
        if (type == GL_BITMAP && format == GL_STENCIL_INDEX) {     /* GL 1.1 has it; nothing asks for it */
            gl_error(c, GL_INVALID_OPERATION);
            if (!(c->logged & GL_LOG_READBITMAP)) {
                c->logged |= GL_LOG_READBITMAP;
                gl_log("glReadPixels GL_STENCIL_INDEX as GL_BITMAP not implemented");
            }
        } else {
            gl_error(c, GL_INVALID_ENUM);
        }
        return;
    }
    /* 4.3.2: no depth (stencil) buffer, GL_INVALID_OPERATION; the buffer
     * underneath always has both, the pixel format says what there is */
    if (dr && (format == GL_DEPTH_COMPONENT ? !dr->d.depth_bits : !dr->d.stencil_bits)) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if (!pixels || !w || !h || !ready(c)) return;
    dr = c->dr;
    align = (u32)c->st.pack_align;
    rowbytes = (u32)w * esize;
    stride = esize >= align ? rowbytes : (rowbytes + align - 1) / align * align;
    x0 = x < 0 ? 0 : (u32)x;
    x1 = (s64)x + w > (s64)dr->d.width ? dr->d.width : (u32)(x + w);
    g0 = y < 0 ? 0 : (u32)y;
    g1 = (s64)y + h > (s64)dr->d.height ? dr->d.height : (u32)(y + h);
    if (x1 <= x0 || g1 <= g0) return;
    spitch = pitch_of(x1 - x0, ZS_BYTES);
    band = GL_STAGING_SIZE / spitch;
    if (band > 2047) band = 2047;       /* one M2MF line count */
    p = gl_scr.pb;
    while (g0 < g1) {
        u32 n = g1 - g0 < band ? g1 - g0 : band, r, k;
        u32 top = dr->d.height - g0 - n;
        pb_space(p, 2 + PB_NV50_M2MF_OUT_WORDS);
        pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);   /* the depth and stencil writes have landed */
        pb_nv50_m2mf_out(p, gl_scr.staging.gpu, spitch, dr->zeta.gpu, 0, dr->d.width, dr->d.height, x0, top, x1 - x0, n,
                         ZS_BYTES);
        if (gl_idle()) return;
        for (r = 0; r < n; r++) {
            u32 g = g0 + r;             /* GL row; drawable row top + n - 1 - r */
            const u8 *src = (const u8 *)gl_scr.staging.cpu + (u64)(n - 1 - r) * spitch;
            u8 *dst = (u8 *)pixels + (u64)(g - (u32)y) * stride + (u64)(x0 - (u32)x) * esize;
            for (k = 0; k < x1 - x0; k++, src += ZS_BYTES, dst += esize) {
                if (format == GL_DEPTH_COMPONENT) {
                    GLfloat z;
                    memcpy(&z, src + ZS_Z, 4);
                    put_depth(dst, type, z);
                } else {
                    put_stencil(dst, type, src[ZS_S]);
                }
            }
        }
        g0 += n;
    }
}

/* 4.3.2 with the pack state of table 4.5 (alignment only; row length and
 * skips are G19, state.c): GL_UNSIGNED_BYTE and GL_FLOAT colour data, and
 * depth and stencil data of every type but GL_BITMAP (read_zs). The first
 * row in memory is window row y, the lowest. Pixels outside the drawable
 * are not written (their values are undefined, 4.3.2). */
void gli_ReadPixels(struct gl_context *c, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type,
                    GLvoid *pixels)
{
    struct gl_drawable *dr;
    u32 nc = ncomp(format), esize, rowbytes, stride, align, x0, x1, g0, g1, spitch, band;
    GL_OUTSIDE(c);
    if (w < 0 || h < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (format == GL_COLOR_INDEX) {     /* RGBA mode only (every pixel format) */
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if (format == GL_DEPTH_COMPONENT || format == GL_STENCIL_INDEX) {
        read_zs(c, x, y, w, h, format, type, pixels);
        return;
    }
    if (!nc) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (type != GL_UNSIGNED_BYTE && type != GL_FLOAT) {
        if (type == GL_BYTE || type == GL_SHORT || type == GL_UNSIGNED_SHORT || type == GL_INT ||
            type == GL_UNSIGNED_INT) {
            gl_error(c, GL_INVALID_OPERATION);
            if (!(c->logged & 0x400u)) {
                c->logged |= 0x400u;
                gl_log("glReadPixels type 0x%x not implemented", type);
            }
        } else {
            gl_error(c, GL_INVALID_ENUM);
        }
        return;
    }
    if (!pixels || !w || !h || !ready(c)) return;
    dr = c->dr;
    esize = type == GL_FLOAT ? 4 : 1;
    align = (u32)c->st.pack_align;
    rowbytes = (u32)w * nc * esize;
    stride = esize >= align ? rowbytes : (rowbytes + align - 1) / align * align;
    /* the part inside the drawable, in GL rows [g0, g1) */
    x0 = x < 0 ? 0 : (u32)x;
    x1 = (s64)x + w > (s64)dr->d.width ? dr->d.width : (u32)(x + w);
    g0 = y < 0 ? 0 : (u32)y;
    g1 = (s64)y + h > (s64)dr->d.height ? dr->d.height : (u32)(y + h);
    if (x1 <= x0 || g1 <= g0) return;
    spitch = pitch_of(x1 - x0, dr->bpp);
    band = GL_STAGING_SIZE / spitch;
    while (g0 < g1) {
        /* GL rows [g0, g0 + n) are drawable rows [H - g0 - n, H - g0) */
        u32 n = g1 - g0 < band ? g1 - g0 : band, r, k;
        u32 top = dr->d.height - g0 - n;
        copy_out(dr, gl_scr.staging.gpu, spitch, x1 - x0, n, 0, 0, x0, top, x1 - x0, n);
        if (gl_idle()) return;
        for (r = 0; r < n; r++) {
            u32 g = g0 + r;             /* GL row; drawable row top + n - 1 - r */
            const u8 *src = (const u8 *)gl_scr.staging.cpu + (u64)(n - 1 - r) * spitch;
            u8 *dst = (u8 *)pixels + (u64)(g - (u32)y) * stride + (u64)(x0 - (u32)x) * nc * esize;
            for (k = 0; k < x1 - x0; k++) {
                GLubyte px[4];
                fetch(dr, src + k * dr->bpp, px);
                if (type == GL_UNSIGNED_BYTE && (format == GL_RGBA || format == GL_RGB)) {
                    memcpy(dst + k * nc, px, nc);
                } else {
                    GLfloat f[4];
                    u32 e;
                    pack_px(format, px, f);
                    for (e = 0; e < nc; e++) {
                        if (type == GL_FLOAT) memcpy(dst + (k * nc + e) * 4, &f[e], 4);
                        else dst[k * nc + e] = gl_ubyte(f[e]);
                    }
                }
            }
        }
        g0 += n;
    }
}

int gl_drv_present(struct gl_drawable *dr, const struct gl_present *pr, u32 *seq)
{
    u32 i, s;
    if (seq) *seq = 0;
    if (!dr || !pr || gl_scr.lost) return 1;
    if (pr->color != dr->d.color) {
        gl_log("present: the drawable's format %u is not the destination's %u", dr->d.color, pr->color);
        return 1;
    }
    for (i = 0; i < pr->nrect; i++) {
        s64 x0 = pr->rect[i].x0, y0 = pr->rect[i].y0, x1 = pr->rect[i].x1, y1 = pr->rect[i].y1;
        /* the drawable, then the destination */
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > (s64)dr->d.width) x1 = dr->d.width;
        if (y1 > (s64)dr->d.height) y1 = dr->d.height;
        if (x0 < -(s64)pr->dx) x0 = -(s64)pr->dx;
        if (y0 < -(s64)pr->dy) y0 = -(s64)pr->dy;
        if (x1 > (s64)pr->width - pr->dx) x1 = (s64)pr->width - pr->dx;
        if (y1 > (s64)pr->height - pr->dy) y1 = (s64)pr->height - pr->dy;
        if (x1 <= x0 || y1 <= y0) continue;
        copy_out(dr, pr->dst, pr->pitch, pr->width, pr->height, (u32)(x0 + pr->dx), (u32)(y0 + pr->dy), (u32)x0,
                 (u32)y0, (u32)(x1 - x0), (u32)(y1 - y0));
    }
    s = gl_kick();
    if (seq) *seq = s;
    dr->last_seq = s ? s : dr->last_seq;
    return s ? 0 : 1;
}

int gl_drv_finish(void)
{
    if (!gl_scr.open || gl_scr.lost) return 1;
    return gl_idle();
}

/* ------------------------------------------------------------ the front buffer */

static int draws_front(GLenum b)
{
    return b == GL_FRONT || b == GL_FRONT_LEFT || b == GL_LEFT || b == GL_FRONT_AND_BACK;
}

/* "Something was sent" is the pushbuffer's write position against the one
 * the last front present left: a program that calls glFlush twice in a
 * row, or glFinish every frame, causes one copy for each picture. A
 * read-back or a state change counts as something too (a copy too many,
 * never one too few). */
int gl_fb_front(struct gl_context *c)
{
    struct gl_drawable *dr = c->dr;
    u32 batch;
    if (!dr || gl_scr.lost || !gl_scr.os.front || !draws_front(c->st.draw_buffer)) return 0;
    if (dr->front_batch == gl_scr.batch && dr->front_cur == gl_scr.pb->cur) return 1;  /* nothing new: nothing to kick */
    batch = gl_scr.batch;
    gl_scr.os.front(gl_scr.os.ctx, dr);     /* gl_drv_present: the copy, kicked */
    if (gl_scr.batch == batch) gl_kick();   /* the shell showed nothing (a dropped frame): the drawing goes out all the same */
    dr->front_batch = gl_scr.batch;
    dr->front_cur = gl_scr.pb->cur;
    return 1;
}

/* ------------------------------------------------------------ WGL_EXT_swap_control */

u32 gl_drv_swap_interval(const struct gl_drawable *dr)
{
    return dr ? dr->swap_interval : 1;
}

void gl_drv_set_swap_interval(struct gl_drawable *dr, u32 interval)
{
    if (dr) dr->swap_interval = interval;
}

/* BOOL wglSwapIntervalEXT(int): the least number of display refreshes
 * between two swaps of the current context's window; 0: swaps do not wait
 * for the display. A negative interval fails (the extension's
 * ERROR_INVALID_DATA; gl/ has no SetLastError), and so does a call without
 * a current context. */
int GLAPIENTRY gl_wglSwapIntervalEXT(int interval)
{
    struct gl_context *c = gl_cur;
    if (!c || !c->dr || interval < 0) return 0;
    c->dr->swap_interval = (u32)interval;
    return 1;
}

int GLAPIENTRY gl_wglGetSwapIntervalEXT(void)
{
    struct gl_context *c = gl_cur;
    return c && c->dr ? (int)c->dr->swap_interval : 0;
}
