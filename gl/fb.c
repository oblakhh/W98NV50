/* SPDX-License-Identifier: MIT */
/*
 * fb.c - a drawable's buffers, glClear, glReadPixels and the copy out
 * (docs/history/plans/opengl-plan.md 4.3, 4.5, 4.6).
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
 * (docs/compat.md "Return to Castle Wolfenstein 1.0 in the VM").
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
    if (w == 0 || h == 0 || w > GL_MAX_DIM || h > GL_MAX_DIM) {
        gl_log("drawable %ux%u: out of range", w, h);
        return 1;
    }
    if (gl_scr.os.fsaa) want = nv50_ms_level(gl_scr.os.fsaa(gl_scr.os.ctx));
    if (want > 1 && gl_scr.os.vram_free) {
        avail = gl_scr.os.vram_free(gl_scr.os.ctx);
        if (avail != ~0ull) avail += dr->bytes;     /* a resize: the old buffers go */
    }
    for (ms = want;; ms >>= 1) {
        if (ms > 1) {
            u64 need = set_bytes(w, h, bpp, ms);
            if ((w << nv50_ms_shift_x(ms)) > ELEM_MAX || (h << nv50_ms_shift_y(ms)) > ELEM_MAX) {
                gl_log("fsaa %ux for drawable %ux%u: %ux%u elements, more than the engines' %u: %ux", ms, w, h,
                       w << nv50_ms_shift_x(ms), h << nv50_ms_shift_y(ms), ELEM_MAX, ms >> 1);
                continue;
            }
            if (avail != ~0ull && need + GL_FSAA_RESERVE > avail) {
                gl_log("fsaa %ux for drawable %ux%ux%u does not fit: %u MB with %u MB kept for textures, %u MB free: %ux",
                       ms, w, h, bpp * 8, (u32)(need >> 20), (u32)(GL_FSAA_RESERVE >> 20), (u32)(avail >> 20), ms >> 1);
                continue;
            }
        }
        if (!set_alloc(&s, w, h, bpp, ms)) break;
        if (ms == 1) return 1;          /* logged */
        gl_log("fsaa %ux for drawable %ux%u: the buffers were refused: %ux", ms, w, h, ms >> 1);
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
    dr->bytes = s.bytes;
    dr->d.width = w;
    dr->d.height = h;
    dr->bpp = bpp;
    dr->format = bpp == 2 ? NV_G80_SURFACE_FORMAT_B5G6R5_UNORM : NV_G80_SURFACE_FORMAT_BGRA8_UNORM;
    dr->fresh = 1;
    dr->ms_dirty = 1;
    if (ms > 1)
        gl_log("drawable %ux%ux%u: fsaa %ux forced by the driver's setting (%ux asked): colour kind %x, depth kind %x%s, "
               "%u KB in all", w, h, bpp * 8, ms, want, nv50_ms_kind(KIND_COLOR, bpp * 8, ms), nv50_ms_kind(KIND_ZETA, 64, ms),
               ms >= 4 ? (bpp == 4 ? ", both compressed" : ", depth compressed") : "", (u32)(s.bytes >> 10));
    else if (want > 1)
        gl_log("drawable %ux%ux%u: fsaa %ux asked by the driver's setting, no level fits: single-sampled", w, h, bpp * 8,
               want);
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
 * buffers are cleared here, once (fb_init). Forced FSAA: the multisampled
 * colour buffer is the target, RT and ZETA sizes in elements, the
 * scissors and the viewport in pixels (g3d_targets), MULTISAMPLE_MODE
 * after them as nv50_validate_fb has it, multisample rasterization on
 * (the HAL's D3DRS_MULTISAMPLEANTIALIAS default; GL 1.1 has no switch for
 * it); the sample mask stays g3d_init's every sample, for draws and
 * clears alike */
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
    g3d_ms_enable(gl_scr.pb, dr->ms > 1);
    /* points on a multisampled target: GL 1.3's multisample rule, the
     * samples inside a square of the point's size centred on it, is the
     * D3D raster rule; the OGL rule (Mesa's, kept at 1x) covers an uneven
     * cross of samples over the pixel and its four neighbours there
     * (docs/hw/3d.md "Multisampling") */
    pb_space(gl_scr.pb, 2);
    pb_method1(gl_scr.pb, S3D, NV50_3D_POINT_RASTER_RULES,
               dr->ms > 1 ? NV50_3D_POINT_RASTER_RULES_D3D : NV50_3D_POINT_RASTER_RULES_OGL);
    if (dr->fresh) fb_init(dr);
    gl_scr.fb = dr;
}

/* ------------------------------------------------------------ the resolve (forced FSAA) */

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
    dr->ms_dirty = 1;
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

/* glReadPixels of GL_DEPTH_COMPONENT or GL_STENCIL_INDEX: the rows are
 * copied out of the depth/stencil buffer by M2MF (the 2D engine has no
 * format for it; Mesa reads zeta buffers with M2MF too) into the staging
 * buffer, the CPU converts. Quake III reads one depth at a time for its
 * flares and the whole stencil buffer under r_measureOverdraw. Under
 * forced FSAA the pixels' whole blocks come out (rows of (w << ms_x)
 * elements, 1 << ms_y of them a pixel row): the depth is the mean of the
 * block's samples, the stencil index the centremost sample's (above). */
static void read_zs(struct gl_context *c, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type,
                    GLvoid *pixels)
{
    struct gl_drawable *dr = c->dr;
    struct pb *p;
    u32 esize = zs_esize(type), rowbytes, stride, align, x0, x1, g0, g1, spitch, band, sx, sy, cx, cy;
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
    align = (u32)c->pack.alignment;
    rowbytes = (u32)w * esize;
    stride = esize >= align ? rowbytes : (rowbytes + align - 1) / align * align;
    x0 = x < 0 ? 0 : (u32)x;
    x1 = (s64)x + w > (s64)dr->d.width ? dr->d.width : (u32)(x + w);
    g0 = y < 0 ? 0 : (u32)y;
    g1 = (s64)y + h > (s64)dr->d.height ? dr->d.height : (u32)(y + h);
    if (x1 <= x0 || g1 <= g0) return;
    sx = dr->ms_x;
    sy = dr->ms_y;
    centre_sample(dr->ms, &cx, &cy);
    spitch = pitch_of((x1 - x0) << sx, ZS_BYTES);
    band = GL_STAGING_SIZE / (spitch << sy);
    if (band > (2047u >> sy)) band = 2047u >> sy;   /* one M2MF line count */
    p = gl_scr.pb;
    while (g0 < g1) {
        u32 n = g1 - g0 < band ? g1 - g0 : band, r, k;
        u32 top = dr->d.height - g0 - n;
        pb_space(p, 2 + PB_NV50_M2MF_OUT_WORDS);
        pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);   /* the depth and stencil writes have landed */
        pb_nv50_m2mf_out(p, gl_scr.staging.gpu, spitch, dr->zeta.gpu, 0, dr->d.width << sx, dr->d.height << sy, x0 << sx,
                         top << sy, (x1 - x0) << sx, n << sy, ZS_BYTES);
        if (gl_idle()) return;
        for (r = 0; r < n; r++) {
            u32 g = g0 + r;             /* GL row; drawable row top + n - 1 - r */
            const u8 *row = (const u8 *)gl_scr.staging.cpu + ((u64)(n - 1 - r) << sy) * spitch;
            u8 *dst = (u8 *)pixels + (u64)(g - (u32)y) * stride + (u64)(x0 - (u32)x) * esize;
            for (k = 0; k < x1 - x0; k++, dst += esize) {
                const u8 *blk = row + ((u64)k << sx) * ZS_BYTES;   /* the pixel's element (0, 0) */
                if (format == GL_DEPTH_COMPONENT) {
                    GLfloat z;
                    if (dr->ms > 1) {   /* the mean of the samples */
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
                    put_depth(dst, type, z);
                } else {
                    put_stencil(dst, type, blk[(u64)cy * spitch + cx * ZS_BYTES + ZS_S]);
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
            if (!(c->logged & GL_LOG_READ)) {
                c->logged |= GL_LOG_READ;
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
    align = (u32)c->pack.alignment;
    rowbytes = (u32)w * nc * esize;
    stride = esize >= align ? rowbytes : (rowbytes + align - 1) / align * align;
    /* the part inside the drawable, in GL rows [g0, g1) */
    x0 = x < 0 ? 0 : (u32)x;
    x1 = (s64)x + w > (s64)dr->d.width ? dr->d.width : (u32)(x + w);
    g0 = y < 0 ? 0 : (u32)y;
    g1 = (s64)y + h > (s64)dr->d.height ? dr->d.height : (u32)(y + h);
    if (x1 <= x0 || g1 <= g0) return;
    gl_fb_resolve(dr);                  /* forced FSAA: the samples into the picture read, once */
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
