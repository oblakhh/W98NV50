/* SPDX-License-Identifier: MIT */
/*
 * fb.c - a drawable's buffers, glReadPixels and the copy out
 * (docs/history/plans/opengl-plan.md 4.3, 4.5, 4.6; glClear is clear.c's).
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
 * (docs/software.md "Return to Castle Wolfenstein 1.0 in the VM").
 *
 * Copies out (glReadPixels, gl_drv_present) are 2D-engine blits from the
 * block-linear colour buffer to a pitch-linear surface (pushbuf/pb_nv50.c;
 * shader-gpu rtcopy, docs/hw/2d.md, 2026-11-03), after
 * GRAPH_SERIALIZE so the frame's 3D writes have landed (hal32/d3d/zpass.c
 * does the same before its copies out). Depth and stencil (G9) come out of
 * the depth/stencil buffer by M2MF, raw, after the same serialisation.
 *
 * Forced FSAA (G11; the driver tab's `fsaa`, gl_os.fsaa, asked when the
 * buffers are made): the drawable is drawn multisampled and resolved, as
 * the Direct3D HAL forces it on its flip chains (hal32/d3d/shadow.c), with
 * core/msaa.h's model for both: a colour buffer of 2, 4 or 8 samples a
 * pixel (an ordinary block-linear surface of (w << ms_x) x (h << ms_y)
 * elements of the multisampled kind, 4x/8x 32-bpp compressed) and the
 * depth/stencil buffer at the same level (kind 0x61..0x63, 4x/8x
 * compressed) are the targets, MULTISAMPLE_MODE and MULTISAMPLE_ENABLE
 * on, the sample mask every sample, points by the D3D raster rule (GL's
 * multisample square; gl_fb_bind); the single-sampled colour buffer stays
 * as the picture the copies out read, and the 2D engine's bilinear resolve
 * (nv50_ms_resolve_blit: one pass at 2x and 4x, two through a 2w x h
 * intermediate at 8x, the HAL's filter, origin and phase) writes it
 * before the swap, a front present and glReadPixels of colour, when
 * something was drawn since the last one. The application sees no change:
 * no pixel format, no extension, one sample a pixel everywhere it looks.
 * glReadPixels of depth reads the mean of the pixel's samples (on a plane
 * the depth at the pixel's centre, the 1x answer, since the sample
 * pattern's centroid is the centre), of stencil the centremost sample
 * (the lowest-numbered of the nearest: sample 0 at 2x and 4x, 3 at 8x);
 * GL 1.3's ARB_multisample lets either be any function of the samples and
 * recommends the centremost. The level is the setting's when the buffers
 * are made, lowered (logged) while the buffers would leave less than
 * GL_FSAA_RESERVE of the VRAM gl_os.vram_free reports, exceed the engines'
 * 8192 elements, or BO_ALLOC refuses them; a changed setting applies to
 * the next drawable or size.
 *
 * A pixel format's samples (docs/history/plans/msaa-plan.md WP2; desc.samples 2,
 * 4, 8): the same buffers at the format's level, made by the same code
 * and falling back the same way, one level at a time, logged (P-D10, P1);
 * the tab's level is not asked (P-D3: the application's format wins).
 * GL sees them (dr->app_ms: GL_SAMPLE_BUFFERS 1, GL_SAMPLES the level the
 * buffers got; a fall back to one sample is a single-sampled drawable,
 * GL_SAMPLE_BUFFERS 0) and decides multisample rasterization and the
 * multisample fragment operations with GL_MULTISAMPLE and the sample
 * enables (hwstate.c's GL_D_MS group). Resolves, reads and pixel writes
 * are forced FSAA's (P-D11).
 *
 * The front buffer (4.5): there is none; glDrawBuffer(GL_FRONT) draws into
 * the back buffer and glFlush/glFinish hand the drawable to the shell
 * (gl_os.front), which copies it to the window as a swap does, without the
 * swap's waits. WGL_EXT_swap_control's interval is kept per drawable for
 * the shell's swap rule.
 */
#include "gl_int.h"
#include "pb_nv50.h"
#include "msaa.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "nv50_classes.h"
#include "hw/nv50_m2mf.h"

#define S3D NV50_SUBCH_3D
#define KIND_COLOR NV_G80_STORAGE_TYPE_BLOCKLINEAR          /* 0x70, 1x: core/msaa.c nv50_ms_kind */
#define KIND_ZETA  NV_G80_STORAGE_TYPE_Z32_S8_X24_MS1       /* 0x60 */
#define ELEM_MAX   8192u        /* RT_HORIZ/VERT and the 2D engine's surfaces, in elements (GL_MAX_DIM) */

static u32 pitch_of(u32 w, u32 bpp) { return (w * bpp + 63u) & ~63u; }

/* ------------------------------------------------------------ the buffers */

/* a drawable's buffers at one level (forced FSAA above) */
struct fb_set {
    struct gl_bo col, msc, tmp, z;
    u32 ms;
    u64 bytes;
};

static void set_free(struct fb_set *s)
{
    if (s->col.handle) gl_scr.os.bo_free(gl_scr.os.ctx, &s->col);
    if (s->msc.handle) gl_scr.os.bo_free(gl_scr.os.ctx, &s->msc);
    if (s->tmp.handle) gl_scr.os.bo_free(gl_scr.os.ctx, &s->tmp);
    if (s->z.handle) gl_scr.os.bo_free(gl_scr.os.ctx, &s->z);
    memset(s, 0, sizeof *s);
}

/* the bytes of the buffers at `ms` samples: the single-sampled colour
 * buffer, the multisampled one and the 8x intermediate, the Z32_S8_X24
 * buffer at the level (core/msaa.c's sizes: 64-byte rows, 4-row GOBs) */
static u64 set_bytes(u32 w, u32 h, u32 bpp, u32 ms)
{
    u64 n = nv50_ms_surface_bytes(w, h, bpp * 8, 1) + (u64)nv50_ms_surface_bytes(w, h, 64, ms);
    if (ms > 1) n += (u64)nv50_ms_surface_bytes(w, h, bpp * 8, ms) + nv50_ms_temp_bytes(w, h, bpp * 8, ms);
    return n;
}

/* compression is asked for only from this size up: a smaller buffer object
 * takes 4 KiB pages, which carry no tags (core/bo.c refuses it with an
 * error line) */
#define COMP_MIN 0x10000u

/* one buffer; a compressed one that the VxD refuses is asked for again
 * without compression (the HAL's rule, shadow.c). 0, or non-zero (logged) */
static int bo_get(struct gl_bo *b, u64 size, u32 kind, u32 flags, const char *what, u32 w, u32 h, u32 ms)
{
    if (size < COMP_MIN) flags &= ~GL_BO_COMPRESS;
    if (!gl_scr.os.bo_alloc(gl_scr.os.ctx, size, kind, flags, b)) return 0;
    if ((flags & GL_BO_COMPRESS) && !gl_scr.os.bo_alloc(gl_scr.os.ctx, size, kind, flags & ~GL_BO_COMPRESS, b)) return 0;
    gl_log("drawable %ux%u: no %s at %ux (%u KB, kind %x)", w, h, what, ms, (u32)(size >> 10), kind);
    return 1;
}

/* every buffer at `ms` samples, or none (non-zero) */
static int set_alloc(struct fb_set *s, u32 w, u32 h, u32 bpp, u32 ms)
{
    u32 bits = bpp * 8;
    memset(s, 0, sizeof *s);
    s->ms = ms;
    if (bo_get(&s->col, nv50_ms_surface_bytes(w, h, bits, 1), KIND_COLOR, 0, "colour buffer", w, h, 1)) goto fail;
    if (ms > 1) {
        /* 4x/8x 32-bpp colour compressed (kinds 0x78/0x79 with tags:
         * 3.5x/5x the fill rate, docs/hw/3d.md "Compression"), as the HAL's
         * forced shadows, from 64 KiB up (bo_get); 16-bpp colour keeps kind
         * 0x70 */
        if (bo_get(&s->msc, nv50_ms_surface_bytes(w, h, bits, ms), nv50_ms_kind(KIND_COLOR, bits, ms),
                   ms >= 4 && bpp == 4 ? GL_BO_COMPRESS : 0, "multisampled colour buffer", w, h, ms))
            goto fail;
        if (nv50_ms_temp_bytes(w, h, bits, ms) &&
            bo_get(&s->tmp, nv50_ms_temp_bytes(w, h, bits, ms), KIND_COLOR, 0, "8x intermediate", w, h, ms))
            goto fail;
    }
    /* Z32_S8_X24 at the level, 4x/8x compressed (kinds 0x62/0x63 SINGLE,
     * the HAL's Z companions; 1.9-3.7x the depth fill rate) */
    if (bo_get(&s->z, nv50_ms_surface_bytes(w, h, 64, ms), nv50_ms_kind(KIND_ZETA, 64, ms), ms >= 4 ? GL_BO_COMPRESS : 0,
               "depth buffer", w, h, ms))
        goto fail;
    s->bytes = set_bytes(w, h, bpp, ms);
    return 0;
fail:
    set_free(s);
    return 1;
}

int gl_fb_alloc(struct gl_drawable *dr, u32 w, u32 h)
{
    struct fb_set s;
    u32 bpp = dr->d.color == GL_DRV_COLOR_B5G6R5 ? 2 : 4, want = 1, ms;
    u64 avail = ~0ull;
    /* a pixel format's samples (P-D3), or the tab's forced level */
    int app = dr->d.samples > 1;
    const char *who = app ? "msaa" : "fsaa";
    if (w == 0 || h == 0 || w > GL_MAX_DIM || h > GL_MAX_DIM) {
        gl_log("drawable %ux%u: out of range", w, h);
        return 1;
    }
    if (app) want = nv50_ms_level(dr->d.samples);
    else if (gl_scr.os.fsaa) want = nv50_ms_level(gl_scr.os.fsaa(gl_scr.os.ctx));
    if (want > 1 && gl_scr.os.vram_free) {
        avail = gl_scr.os.vram_free(gl_scr.os.ctx);
        if (avail != ~0ull) avail += dr->bytes;     /* a resize: the old buffers go */
    }
    for (ms = want;; ms >>= 1) {
        if (ms > 1) {
            u64 need = set_bytes(w, h, bpp, ms);
            if ((w << nv50_ms_shift_x(ms)) > ELEM_MAX || (h << nv50_ms_shift_y(ms)) > ELEM_MAX) {
                gl_log("%s %ux for drawable %ux%u: %ux%u elements, more than the engines' %u: %ux", who, ms, w, h,
                       w << nv50_ms_shift_x(ms), h << nv50_ms_shift_y(ms), ELEM_MAX, ms >> 1);
                continue;
            }
            if (avail != ~0ull && need + GL_FSAA_RESERVE > avail) {
                gl_log("%s %ux for drawable %ux%ux%u does not fit: %u MB with %u MB kept for textures, %u MB free: %ux",
                       who, ms, w, h, bpp * 8, (u32)(need >> 20), (u32)(GL_FSAA_RESERVE >> 20), (u32)(avail >> 20),
                       ms >> 1);
                continue;
            }
        }
        if (!set_alloc(&s, w, h, bpp, ms)) break;
        if (ms == 1) return 1;          /* logged */
        gl_log("%s %ux for drawable %ux%u: the buffers were refused: %ux", who, ms, w, h, ms >> 1);
    }
    if (dr->color.handle) {             /* a resize: the old buffers go once the GPU is done with them */
        if (gl_scr.fb == dr) gl_kick(); /* its draws not yet kicked (gl_kick sets last_seq) */
        gl_wait(dr->last_seq);
        gl_fb_free(dr);
    }
    dr->color = s.col;
    dr->msc = s.msc;
    dr->tmp = s.tmp;
    dr->zeta = s.z;
    dr->ms = ms;
    dr->ms_x = nv50_ms_shift_x(ms);
    dr->ms_y = nv50_ms_shift_y(ms);
    dr->app_ms = app && ms > 1;
    dr->bytes = s.bytes;
    dr->d.width = w;
    dr->d.height = h;
    dr->bpp = bpp;
    dr->format = bpp == 2 ? NV_G80_SURFACE_FORMAT_B5G6R5_UNORM : NV_G80_SURFACE_FORMAT_BGRA8_UNORM;
    dr->fresh = 1;
    dr->ms_dirty = 1;
    if (ms > 1 && app)
        gl_log("drawable %ux%ux%u: msaa %ux of its pixel format (%ux asked%s): colour kind %x, depth kind %x%s, "
               "%u KB in all", w, h, bpp * 8, ms, want, ms < want ? ", fewer fit" : "",
               nv50_ms_kind(KIND_COLOR, bpp * 8, ms), nv50_ms_kind(KIND_ZETA, 64, ms),
               ms >= 4 ? (bpp == 4 ? ", both compressed" : ", depth compressed") : "", (u32)(s.bytes >> 10));
    else if (ms > 1)
        gl_log("drawable %ux%ux%u: fsaa %ux forced by the driver's setting (%ux asked): colour kind %x, depth kind %x%s, "
               "%u KB in all", w, h, bpp * 8, ms, want, nv50_ms_kind(KIND_COLOR, bpp * 8, ms), nv50_ms_kind(KIND_ZETA, 64, ms),
               ms >= 4 ? (bpp == 4 ? ", both compressed" : ", depth compressed") : "", (u32)(s.bytes >> 10));
    else if (want > 1)
        gl_log("drawable %ux%ux%u: %s %ux asked by %s, no level fits: single-sampled", w, h, bpp * 8, who, want,
               app ? "its pixel format" : "the driver's setting");
    return 0;
}

void gl_fb_free(struct gl_drawable *dr)
{
    struct fb_set s;
    s.col = dr->color;
    s.msc = dr->msc;
    s.tmp = dr->tmp;
    s.z = dr->zeta;
    set_free(&s);
    memset(&dr->color, 0, sizeof dr->color);
    memset(&dr->msc, 0, sizeof dr->msc);
    memset(&dr->tmp, 0, sizeof dr->tmp);
    memset(&dr->zeta, 0, sizeof dr->zeta);
    dr->bytes = 0;
}

u32 gl_drv_drawable_samples(const struct gl_drawable *dr)
{
    return dr && dr->ms ? dr->ms : 1;
}

int gl_drv_drawable_app_ms(const struct gl_drawable *dr)
{
    return dr && dr->app_ms;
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
    dr->ms_dirty = 1;
}

/* nv50_validate_fb (state_validate.c:20-147) through g3d.c: one target,
 * the zeta buffer; g3d_zeta turns the depth test on (ALWAYS, writes), so
 * the caller marks the context's depth state dirty. A drawable's new
 * buffers are cleared here, once (fb_init). Multisampled buffers (forced
 * FSAA, a pixel format's samples): the multisampled colour buffer is the
 * target, RT and ZETA sizes in elements, the scissors and the viewport in
 * pixels (g3d_targets), MULTISAMPLE_MODE after them as nv50_validate_fb
 * has it. Multisample rasterization, MULTISAMPLE_CTRL, the sample mask
 * and the point rule are the context's (hwstate.c's GL_D_MS group, which
 * gl_validate sends after a bind: under forced FSAA always on, the HAL's
 * D3DRS_MULTISAMPLEANTIALIAS default); the sample mask is every sample
 * here, for fb_init's clear (the mask the last drawable's context left
 * must not reach it) */
void gl_fb_bind(struct gl_drawable *dr)
{
    struct g3d_rt rt;
    /* the batch not yet kicked draws into the drawable bound so far: kick
     * it, so that drawable's last_seq covers it (freeing waits for that) */
    if (gl_scr.fb && gl_scr.fb != dr) gl_kick();
    rt.addr = dr->ms > 1 ? dr->msc.gpu : dr->color.gpu;
    rt.format = dr->format;
    rt.tiled = 1;
    rt.pitch = pitch_of(dr->d.width, dr->bpp);
    g3d_targets(gl_scr.pb, 1, &rt, dr->d.width, dr->d.height, dr->ms_x, dr->ms_y);
    g3d_zeta(gl_scr.pb, dr->zeta.gpu, NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT, dr->d.width, dr->d.height, dr->ms_x, dr->ms_y);
    g3d_ms_mode(gl_scr.pb, nv50_ms_mode(dr->ms));
    g3d_sample_mask(gl_scr.pb, 0xffffu);
    if (dr->fresh) fb_init(dr);
    gl_scr.fb = dr;
}

/* ------------------------------------------------------------ the resolve (multisampled buffers) */

static void ms_blit(struct pb *p, gpu_addr dst, gpu_addr src, u32 format, const struct nv50_ms_blit *b)
{
    pb_nv50_2d_surface_tiled(p, 0, dst, 0, b->dw, b->dh, format);
    pb_nv50_2d_surface_tiled(p, 1, src, 0, b->sw, b->sh, format);
    pb_nv50_2d_blit_ctl(p, b->control, 0, 0, b->dw, b->dh, b->du_int, b->du_frac, b->dv_int, b->dv_frac, b->sx_int,
                        b->sx_frac, b->sy_int, b->sy_frac);
}

/* The HAL's shadow_resolve (hal32/d3d/shadow.c): the 2D engine's bilinear
 * blit over the multisampled surface, the source origin at the centre of
 * each pixel's block, a box mean of its samples (core/msaa.c
 * nv50_ms_resolve_blit at NV50_MS_RESOLVE_PHASE16; 8x through the 2w x h
 * intermediate), into the single-sampled colour buffer, after the 3D
 * writes have landed (GRAPH_SERIALIZE, as before every copy out). The
 * 2D engine's state is the channel's own: SRCCOPY, no colour key
 * (pb_nv50_hwctx), as the copies out take it */
void gl_fb_resolve(struct gl_drawable *dr)
{
    struct pb *p = gl_scr.pb;
    struct nv50_ms_blit b;
    u32 pass, n;
    if (!dr || dr->ms < 2 || !dr->ms_dirty || gl_scr.lost || !p) return;
    n = nv50_ms_resolve_passes(dr->ms);
    pb_space(p, 2 + n * (2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_CTL_WORDS));
    pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);
    for (pass = 0; pass < n; pass++) {
        nv50_ms_resolve_blit(dr->d.width, dr->d.height, dr->ms, pass, NV50_MS_RESOLVE_PHASE16, &b);
        if (n == 2) ms_blit(p, pass ? dr->color.gpu : dr->tmp.gpu, pass ? dr->tmp.gpu : dr->msc.gpu, dr->format, &b);
        else ms_blit(p, dr->color.gpu, dr->msc.gpu, dr->format, &b);
    }
    dr->ms_dirty = 0;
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

/* ------------------------------------------------------------ rows out of the buffers */

/* An element of the depth/stencil buffer (Z32_S8_X24_FLOAT, kind 0x60) as
 * M2MF copies it out of the block-linear buffer: 8 bytes, the depth a
 * float in the first four, the stencil index in the fifth (docs/hw/3d.md
 * "Depth and stencil", measured by gl-gpu read/depth and read/stencil). */
#define ZS_BYTES 8u
#define ZS_Z     0u
#define ZS_S     4u

#define ROW_STACK 256u                  /* pixels of a row kept on the stack */

/* the element (ex, ey) of a pixel's block whose sample is the centremost
 * (nearest (8, 8) in 1/16 pixel; the lowest-numbered of the nearest): the
 * stencil index glReadPixels gives under forced FSAA (above) */
static void centre_sample(u32 ms, u32 *ex, u32 *ey)
{
    u32 i, best = ~0u, x16, y16, x, y;
    *ex = *ey = 0;
    for (i = 0; nv50_ms_sample_pos(ms, i, &x16, &y16, &x, &y); i++) {
        u32 d = (x16 - 8) * (x16 - 8) + (y16 - 8) * (y16 - 8);
        if (d < best) {
            best = d;
            *ex = x;
            *ey = y;
        }
    }
}

/* Columns [x0, x1) of GL rows [g0, g1) of the colour buffer, inside the
 * drawable, as RGBA bytes a row at a time from the lowest: the 2D engine
 * copies bands into the staging buffer (after the resolve under forced
 * FSAA), M2MF into the read-back buffer, the CPU converts. 0, or non-zero
 * (lost, no memory) */
static int color_rows(struct gl_context *c, u32 x0, u32 x1, u32 g0, u32 g1,
                      void (*fn)(void *ctx, u32 g, const GLubyte *rgba), void *ctx)
{
    struct gl_drawable *dr = c->dr;
    GLubyte small[ROW_STACK * 4], *px = small;
    u32 spitch, band, w = x1 - x0;
    if (w > ROW_STACK && !(px = (GLubyte *)gl_alloc(w * 4))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return 1;
    }
    gl_fb_resolve(dr);                  /* forced FSAA: the samples into the picture read, once */
    spitch = pitch_of(w, dr->bpp);
    band = GL_STAGING_SIZE / spitch;
    while (g0 < g1) {
        /* GL rows [g0, g0 + n) are drawable rows [H - g0 - n, H - g0) */
        u32 n = g1 - g0 < band ? g1 - g0 : band, r, k;
        u32 top = dr->d.height - g0 - n;
        const u8 *base;
        copy_out(dr, gl_scr.staging.gpu, spitch, w, n, 0, 0, x0, top, w, n);
        if (!(base = gl_staging_fetch(n * spitch))) break;
        for (r = 0; r < n; r++) {       /* GL row g0 + r is drawable row top + n - 1 - r */
            const u8 *src = base + (u64)(n - 1 - r) * spitch;
            for (k = 0; k < w; k++) fetch(dr, src + k * dr->bpp, px + k * 4);
            fn(ctx, g0 + r, px);
        }
        g0 += n;
    }
    if (px != small) gl_free(px);
    return g0 < g1;
}

/* a band of the depth/stencil buffer out into the read-back buffer
 * (gl_rb_gpu): GL rows [g0, g0 + n) of columns [x0, x1), every sample's
 * element (rows of (w << ms_x) elements, 1 << ms_y of them a pixel row),
 * after the 3D writes have landed */
static void zs_out(struct gl_drawable *dr, u32 x0, u32 x1, u32 g0, u32 n, u32 spitch)
{
    struct pb *p = gl_scr.pb;
    u32 sx = dr->ms_x, sy = dr->ms_y, top = dr->d.height - g0 - n;
    pb_space(p, 2 + PB_NV50_M2MF_OUT_WORDS);
    pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);
    pb_nv50_m2mf_out(p, gl_rb_gpu(), spitch, dr->zeta.gpu, 0, dr->d.width << sx, dr->d.height << sy, x0 << sx,
                     top << sy, (x1 - x0) << sx, n << sy, ZS_BYTES);
}

/* the rows a band of the depth/stencil buffer may have: the read-back
 * buffer's, and one M2MF line count */
static u32 zs_band(const struct gl_drawable *dr, u32 spitch)
{
    u32 band = GL_STAGING_SIZE / (spitch << dr->ms_y);
    if (band > (2047u >> dr->ms_y)) band = 2047u >> dr->ms_y;
    return band ? band : 1;
}

/* Columns [x0, x1) of GL rows [g0, g1) of the depth/stencil buffer, a row
 * at a time: the rows are copied out by M2MF (the 2D engine has no format
 * for the buffer; Mesa reads zeta buffers with M2MF too) into the
 * read-back buffer. Quake III reads one depth at a time for its flares
 * and the whole stencil buffer under r_measureOverdraw; Paul's Projects'
 * shadow-map demo 256 x 256 depths a frame on its 8-bit path. Under forced FSAA the
 * depth is the mean of the block's samples, the stencil index the
 * centremost sample's (above). 0, or non-zero (lost, no memory) */
static int zs_rows(struct gl_context *c, u32 x0, u32 x1, u32 g0, u32 g1,
                   void (*fn)(void *ctx, u32 g, const GLfloat *z, const GLubyte *s), void *ctx)
{
    struct gl_drawable *dr = c->dr;
    GLfloat zsmall[ROW_STACK], *zr = zsmall;
    GLubyte ssmall[ROW_STACK], *sr = ssmall;
    u32 w = x1 - x0, sx = dr->ms_x, sy = dr->ms_y, spitch = pitch_of(w << sx, ZS_BYTES), band = zs_band(dr, spitch), cx, cy;
    if (w > ROW_STACK) {
        zr = (GLfloat *)gl_alloc(w * sizeof zr[0]);
        sr = (GLubyte *)gl_alloc(w);
        if (!zr || !sr) {
            gl_free(zr);
            gl_free(sr);
            gl_error(c, GL_OUT_OF_MEMORY);
            return 1;
        }
    }
    centre_sample(dr->ms, &cx, &cy);
    while (g0 < g1) {
        u32 n = g1 - g0 < band ? g1 - g0 : band, r, k;
        const u8 *base;
        zs_out(dr, x0, x1, g0, n, spitch);
        if (!(base = gl_rb_wait((n << sy) * spitch))) break;
        for (r = 0; r < n; r++) {
            const u8 *row = base + ((u64)(n - 1 - r) << sy) * spitch;
            for (k = 0; k < w; k++) {
                const u8 *blk = row + ((u64)k << sx) * ZS_BYTES;   /* the pixel's element (0, 0) */
                GLfloat z;
                if (dr->ms > 1) {       /* the mean of the samples */
                    double sum = 0.0;
                    u32 ex, ey;
                    for (ey = 0; ey < (1u << sy); ey++)
                        for (ex = 0; ex < (1u << sx); ex++) {
                            memcpy(&z, blk + (u64)ey * spitch + ex * ZS_BYTES + ZS_Z, 4);
                            sum += z;
                        }
                    z = (GLfloat)(sum / (double)dr->ms);
                } else {
                    memcpy(&z, blk + ZS_Z, 4);
                }
                zr[k] = z;
                sr[k] = blk[(u64)cy * spitch + cx * ZS_BYTES + ZS_S];
            }
            fn(ctx, g0 + r, zr, sr);
        }
        g0 += n;
    }
    if (zr != zsmall) {
        gl_free(zr);
        gl_free(sr);
    }
    return g0 < g1;
}

/* the part of window box (x, y, w, h) inside the drawable: columns
 * [*x0, *x1), GL rows [*g0, *g1); 0: none */
static int inside(const struct gl_drawable *dr, GLint x, GLint y, u32 w, u32 h, u32 *x0, u32 *x1, u32 *g0, u32 *g1)
{
    s64 a = x, b = (s64)x + w, lo = y, hi = (s64)y + h;
    if (a < 0) a = 0;
    if (b > (s64)dr->d.width) b = dr->d.width;
    if (lo < 0) lo = 0;
    if (hi > (s64)dr->d.height) hi = dr->d.height;
    if (b <= a || hi <= lo) return 0;
    *x0 = (u32)a;
    *x1 = (u32)b;
    *g0 = (u32)lo;
    *g1 = (u32)hi;
    return 1;
}

/* ------------------------------------------------------------ glReadPixels */

struct read_ctx {
    struct gl_context *c;
    GLenum format, type;
    GLint x, y;
    u32 w, h;
    GLvoid *pixels;
    u32 x0, n;                          /* the columns inside the drawable: x0 .. x0 + n - 1 */
};

/* where the groups of GL row g from column x0 on go (4.3.2 "Placement in
 * client memory" under the pack state); *bit: the first one's bit for
 * GL_BITMAP */
static u8 *read_dst(const struct read_ctx *r, u32 g, u32 *bit)
{
    const struct gl_pixelstore *ps = &r->c->pack;
    u32 skip = (u32)((s64)r->x0 - r->x);
    u8 *row = (u8 *)gl_px_row(ps, r->w, r->h, r->format, r->type, r->pixels, (u32)((s64)g - r->y), bit);
    if (r->type == GL_BITMAP) {
        *bit += skip;
        return row;
    }
    return row + (size_t)skip * gl_px_gsize(r->format, r->type);
}

static void read_color_row(void *ctx, u32 g, const GLubyte *rgba)
{
    const struct read_ctx *r = (const struct read_ctx *)ctx;
    u32 bit;
    gl_px_pack_rgba8(r->c, &r->c->pack, r->format, r->type, rgba, r->n, read_dst(r, g, &bit), GL_PX_XFER);
}

static void read_zs_row(void *ctx, u32 g, const GLfloat *z, const GLubyte *s)
{
    const struct read_ctx *r = (const struct read_ctx *)ctx;
    u32 bit, done, n, i, es = gl_px_esize(r->type);
    u8 *dst = read_dst(r, g, &bit);
    if (r->format == GL_DEPTH_COMPONENT) {
        gl_px_pack_depth(r->c, &r->c->pack, r->type, z, r->n, dst, GL_PX_XFER);
        return;
    }
    for (done = 0; done < r->n; done += n) {
        GLuint idx[64];
        n = r->n - done < 64u ? r->n - done : 64u;
        for (i = 0; i < n; i++) idx[i] = s[done + i];
        gl_px_pack_index(r->c, &r->c->pack, r->type, idx, n, dst + done * es, r->type == GL_BITMAP ? bit + done : 0,
                         GL_PX_XFER | GL_PX_STENCIL);
    }
}

/* 4.3.2: the pixels of a window rectangle into client memory under the
 * pack state of table 4.5 (pixel.c: row length, skips, alignment, swap
 * bytes, LSB first) after the pixel transfer operations; colour in every
 * colour format and type, depths in every type, stencil indices in every
 * type and as GL_BITMAP. The first row in memory is window row y, the
 * lowest. Pixels outside the drawable are not written (their values are
 * undefined, 4.3.2). */
void gli_ReadPixels(struct gl_context *c, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type,
                    GLvoid *pixels)
{
    struct read_ctx r;
    u32 x1, g0, g1;
    int zs = format == GL_DEPTH_COMPONENT || format == GL_STENCIL_INDEX;
    GL_OUTSIDE(c);
    if (w < 0 || h < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (!gl_px_ncomp(format) || ((format == GL_BGR_EXT || format == GL_BGRA_EXT) && !gl_has_bgra()) ||
        (!gl_px_esize(type) && type != GL_BITMAP)) {
        gl_error_enum(c, format, type);
        return;
    }
    if (!gl_px_type_ok(c, format, type)) return;   /* GL 1.2's packed types (4.3.2, 3.6.4 table 3.8) */
    /* GL_BITMAP is for indices (GL_INVALID_ENUM with another format);
     * colour indices are not read in RGBA mode (every pixel format) */
    if (type == GL_BITMAP && format != GL_STENCIL_INDEX && format != GL_COLOR_INDEX) {
        gl_error_enum(c, format, type);
        return;
    }
    if (format == GL_COLOR_INDEX) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    /* 4.3.2: no depth (stencil) buffer, GL_INVALID_OPERATION; the buffer
     * underneath always has both, the pixel format says what there is */
    if (zs && c->dr && (format == GL_DEPTH_COMPONENT ? !c->dr->d.depth_bits : !c->dr->d.stencil_bits)) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if (!pixels || !w || !h || !ready(c)) return;
    r.c = c;
    r.format = format;
    r.type = type;
    r.x = x;
    r.y = y;
    r.w = (u32)w;
    r.h = (u32)h;
    r.pixels = pixels;
    if (!inside(c->dr, x, y, (u32)w, (u32)h, &r.x0, &x1, &g0, &g1)) return;
    r.n = x1 - r.x0;
    if (zs) zs_rows(c, r.x0, x1, g0, g1, read_zs_row, &r);
    else color_rows(c, r.x0, x1, g0, g1, read_color_row, &r);
}

/* ------------------------------------------------------------ rectangles for drawpix.c */

struct rect_ctx {
    GLint x, y;
    u32 w, x0, n;
    GLubyte *rgba;
    GLfloat *z;
    GLubyte *s;
};

static size_t rect_at(const struct rect_ctx *r, u32 g)
{
    return (size_t)(u32)((s64)g - r->y) * r->w + (u32)((s64)r->x0 - r->x);
}

static void rect_color_row(void *ctx, u32 g, const GLubyte *rgba)
{
    const struct rect_ctx *r = (const struct rect_ctx *)ctx;
    memcpy(r->rgba + rect_at(r, g) * 4, rgba, r->n * 4);
}

static void rect_zs_row(void *ctx, u32 g, const GLfloat *z, const GLubyte *s)
{
    const struct rect_ctx *r = (const struct rect_ctx *)ctx;
    if (r->z) memcpy(r->z + rect_at(r, g), z, r->n * sizeof z[0]);
    if (r->s) memcpy(r->s + rect_at(r, g), s, r->n);
}

int gl_fb_read_rgba(struct gl_context *c, GLint x, GLint y, u32 w, u32 h, GLubyte *rgba)
{
    struct rect_ctx r;
    u32 x1, g0, g1;
    memset(rgba, 0, (size_t)w * h * 4);
    if (!ready(c)) return 1;
    if (!inside(c->dr, x, y, w, h, &r.x0, &x1, &g0, &g1)) return 0;
    r.x = x;
    r.y = y;
    r.w = w;
    r.n = x1 - r.x0;
    r.rgba = rgba;
    return color_rows(c, r.x0, x1, g0, g1, rect_color_row, &r);
}

int gl_fb_read_zs(struct gl_context *c, GLint x, GLint y, u32 w, u32 h, GLfloat *z, GLubyte *s)
{
    struct rect_ctx r;
    u32 x1, g0, g1;
    if (z) memset(z, 0, (size_t)w * h * sizeof z[0]);
    if (s) memset(s, 0, (size_t)w * h);
    if (!ready(c)) return 1;
    if (!inside(c->dr, x, y, w, h, &r.x0, &x1, &g0, &g1)) return 0;
    r.x = x;
    r.y = y;
    r.w = w;
    r.n = x1 - r.x0;
    r.z = z;
    r.s = s;
    return zs_rows(c, r.x0, x1, g0, g1, rect_zs_row, &r);
}

/* a band of the read-back buffer into the depth/stencil buffer at columns
 * [x0, x1), GL rows [g0, g0 + n): zs_out's copy the other way (Mesa
 * nv50_transfer.c nv50_m2mf_transfer_rect with a block-linear
 * destination: TILING_POSITION_OUT takes x in bytes) */
static void zs_in(struct gl_drawable *dr, u32 x0, u32 x1, u32 g0, u32 n, u32 spitch)
{
    struct pb *p = gl_scr.pb;
    u32 sx = dr->ms_x, sy = dr->ms_y, top = (dr->d.height - g0 - n) << sy, rows = n << sy, done = 0;
    pb_space(p, 11 + 13 * (rows / 2047u + 1u));
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, 1);
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_PITCH_IN, spitch);
    pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, 6);  /* LAYOUT, tile mode, pitch, height, depth, z */
    pb_push(p, 0);
    pb_push(p, 0);
    pb_push(p, (dr->d.width << sx) * ZS_BYTES);
    pb_push(p, dr->d.height << sy);
    pb_push(p, 1);
    pb_push(p, 0);
    while (done < rows) {
        u32 k = rows - done > 2047u ? 2047u : rows - done;
        gpu_addr s = gl_rb_gpu() + (gpu_addr)done * spitch;
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
        pb_push(p, (u32)(s >> 32));
        pb_push(p, (u32)(dr->zeta.gpu >> 32));
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 2);
        pb_push(p, (u32)s);
        pb_push(p, (u32)dr->zeta.gpu);
        pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_OUT, (top + done) << 16 | ((x0 << sx) * ZS_BYTES));
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, 4);   /* LINE_LENGTH_IN, LINE_COUNT, FORMAT, BUFFER_NOTIFY */
        pb_push(p, ((x1 - x0) << sx) * ZS_BYTES);
        pb_push(p, k);
        pb_push(p, (1u << 8) | 1u);
        pb_push(p, 0);
        done += k;
    }
}

/* 4.1.6's comparison of an incoming depth with the stored one */
static int z_pass(GLenum func, GLfloat in, GLfloat old)
{
    switch (func) {
    case GL_NEVER: return 0;
    case GL_LESS: return in < old;
    case GL_EQUAL: return in == old;
    case GL_LEQUAL: return in <= old;
    case GL_GREATER: return in > old;
    case GL_NOTEQUAL: return in != old;
    case GL_GEQUAL: return in >= old;
    }
    return 1;
}

/* Depths or stencil indices written into window box [x0, x1) x [y0, y1)
 * (glDrawPixels and glCopyPixels of GL_DEPTH_COMPONENT and
 * GL_STENCIL_INDEX; the plan's D2): the generated pixel programs have no
 * depth output and no stencil one exists, so the buffer's elements are
 * read (M2MF, as glReadPixels does), merged by the CPU and written back
 * (M2MF the other way), a band at a time, every sample of a pixel under
 * forced FSAA. `row` gives the values of one GL row's columns (have[k]
 * 0: none for that pixel). Of the per-fragment operations: the scissor
 * test; for depths the depth test with its function and the depth mask
 * (4.1.6: without the test nothing is written); for stencil indices the
 * stencil write mask (3.6.4: exactly what GL applies to them). No colour
 * fragment is made of a depth (D2). */
void gl_fb_write_zs(struct gl_context *c, GLint bx0, GLint by0, GLint bx1, GLint by1, int depth, gl_fb_zs_row *row,
                    void *ctx)
{
    const struct gl_state *st = &c->st;
    struct gl_drawable *dr;
    s64 ax0 = bx0, ay0 = by0, ax1 = bx1, ay1 = by1;
    u32 x0, x1, g0, g1, w, sx, sy, spitch, band;
    GLfloat *zr;
    GLubyte *sr, *have, wm = (GLubyte)(st->stencil_wmask & 0xffu);
    if (!ready(c)) return;
    dr = c->dr;
    if (depth ? (!dr->d.depth_bits || !gl_on(c, GLC_DEPTH_TEST) || !st->depth_mask) : (!dr->d.stencil_bits || !wm)) return;
    if (gl_on(c, GLC_SCISSOR_TEST)) {
        if (ax0 < st->sc_x) ax0 = st->sc_x;
        if (ay0 < st->sc_y) ay0 = st->sc_y;
        if (ax1 > (s64)st->sc_x + st->sc_w) ax1 = (s64)st->sc_x + st->sc_w;
        if (ay1 > (s64)st->sc_y + st->sc_h) ay1 = (s64)st->sc_y + st->sc_h;
    }
    if (ax0 < 0) ax0 = 0;
    if (ay0 < 0) ay0 = 0;
    if (ax1 > (s64)dr->d.width) ax1 = dr->d.width;
    if (ay1 > (s64)dr->d.height) ay1 = dr->d.height;
    if (ax1 <= ax0 || ay1 <= ay0) return;
    x0 = (u32)ax0;
    x1 = (u32)ax1;
    g0 = (u32)ay0;
    g1 = (u32)ay1;
    w = x1 - x0;
    zr = (GLfloat *)gl_alloc(w * sizeof zr[0]);
    sr = (GLubyte *)gl_alloc(w);
    have = (GLubyte *)gl_alloc(w);
    if (!zr || !sr || !have) {
        gl_error(c, GL_OUT_OF_MEMORY);
        goto out;
    }
    sx = dr->ms_x;
    sy = dr->ms_y;
    spitch = pitch_of(w << sx, ZS_BYTES);
    band = zs_band(dr, spitch);
    while (g0 < g1) {
        u32 n = g1 - g0 < band ? g1 - g0 : band, r, k, ex, ey;
        u8 *base;
        zs_out(dr, x0, x1, g0, n, spitch);
        if (!(base = gl_rb_wait((n << sy) * spitch))) break;
        for (r = 0; r < n; r++) {
            u8 *rp = base + ((u64)(n - 1 - r) << sy) * spitch;
            memset(have, 0, w);
            row(ctx, (GLint)(g0 + r), (GLint)x0, w, zr, sr, have);
            for (k = 0; k < w; k++) {
                if (!have[k]) continue;
                for (ey = 0; ey < (1u << sy); ey++)
                    for (ex = 0; ex < (1u << sx); ex++) {
                        u8 *e = rp + (u64)ey * spitch + (((u64)k << sx) + ex) * ZS_BYTES;
                        if (depth) {
                            GLfloat old;
                            memcpy(&old, e + ZS_Z, 4);
                            if (z_pass(st->depth_func, zr[k], old)) memcpy(e + ZS_Z, &zr[k], 4);
                        } else {
                            e[ZS_S] = (u8)((e[ZS_S] & ~wm) | (sr[k] & wm));
                        }
                    }
            }
        }
        (void)*(volatile u8 *)(base + ((u64)n << sy) * spitch - 1);     /* through BAR1 (no read-back buffer): the write-combined rows land before the kick's write */
        zs_in(dr, x0, x1, g0, n, spitch);
        if (gl_idle()) break;           /* the read-back buffer is free for the next band */
        g0 += n;
    }
out:
    gl_free(zr);
    gl_free(sr);
    gl_free(have);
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
    gl_fb_resolve(dr);                  /* forced FSAA: the frame's samples into the picture copied */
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
