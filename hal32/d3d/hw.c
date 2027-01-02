/* SPDX-License-Identifier: MIT */
/*
 * hw.c - the 3D engine for Direct3D (hal32/design.md section 12).
 *
 * The 3D object runs on the DirectDraw channel (every channel has it
 * bound, core/gr.c): rendering, the shadow copies and DirectDraw's blits
 * stay in one order without fences between channels (README D1
 * decisions). The context's fixed buffers (code, local memory, stack,
 * TIC/TSC tables, constants) are allocated on first use and freed when the
 * last process detaches; the method sequences are pushbuf/g3d.c's, which
 * phase 4 verified on the card.
 */
#include "d3d/d3d.h"
#include "d3d/zbias.h"
#include "d3d/zconv24.h"
#include "g3d.h"
#include "msaa.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"

#define NBUF 6                          /* code, tls, stack, txc, cb, vertex ring */
#define RING_SIZE (16u << 20)            /* 4 segments of 4 MB: whole vertex buffers per call (D4) */
#define RING_SEGS 4

static struct {
    BOOL  ready, failed;
    DWORD epoch;                        /* counts the inits: the code buffer's contents are new (zpass.c) */
    DWORD h[NBUF];
    DWORD bytes[NBUF];                  /* counted in vid_gpu_used (surface.c) */
    u64   gpu[NBUF];
    DWORD cpu[NBUF];
    DWORD ring_pos, ring_seq[RING_SEGS];
    DWORD ring_used;                    /* segments written since the last ring fence (bit per segment) */
    DWORD ring_gen;                     /* counts segments taken for writing (draw.c's copies of a call) */
    /* the framebuffer last emitted */
    SURFREC *rt, *z;
    DWORD rt_w, rt_h;
    u64   zaddr;                        /* the Z surface bound: the buffer or its companion (T10) */
} hw;

static BOOL alloc(DWORD i, DWORD size, BOOL map)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    DWORD e;
    if (!vid_gpu_room(size)) {
        hal_log("3D buffer %lu (%lu KB): does not fit the GPU budget (%lu of %lu MB in use)", i, size >> 10,
                vid_gpu_used >> 20, vid_gpu_total() >> 20);
        return FALSE;
    }
    ZeroMemory(&in, sizeof in);
    in.size = size;
    in.align = 4096;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.flags = map ? NV50_BO_FLAG_CPU_MAP : 0;
    ZeroMemory(&out, sizeof out);
    if ((e = vxd_call(NV50_IOCTL_BO_ALLOC, &in, sizeof in, &out, sizeof out)) != 0 || !out.handle) {
        hal_log("3D buffer %lu (%lu KB): BO_ALLOC error %lu", i, size >> 10, e);
        return FALSE;
    }
    hw.h[i] = out.handle;
    hw.bytes[i] = (DWORD)out.size;
    vid_gpu_used += hw.bytes[i];
    hw.gpu[i] = out.gpu;
    hw.cpu[i] = out.cpu_lin;
    return TRUE;
}

BOOL d3dhw_ready(void)
{
    struct g3d_bufs b;
    DWORD seq;
    if (hw.ready) return TRUE;
    if (hw.failed || !chan_ready()) return FALSE;
    if (!alloc(0, G3D_CODE_SIZE, TRUE) || !alloc(1, G3D_TLS_SIZE, FALSE) || !alloc(2, G3D_STACK_SIZE, FALSE) ||
        !alloc(3, G3D_TXC_SIZE, TRUE) || !alloc(4, 4 * G3D_CB_MAX, FALSE) || !alloc(5, RING_SIZE, TRUE)) {
        hw.failed = TRUE;
        d3dhw_fini();
        return FALSE;
    }
    b.code = hw.gpu[0];
    b.tls = hw.gpu[1];
    b.stack = hw.gpu[2];
    b.txc = hw.gpu[3];
    b.cb = hw.gpu[4];                   /* the four constant buffers, defined and bound once (g3d.h) */
    g3d_init(chan_pb(), &b);
    d3ddraw_cb_reset();
    if (!(seq = chan_submit())) { hw.failed = TRUE; return FALSE; }
    chan_wait(seq, PW_INIT);
    hw.ready = chan_ready();
    if (!++hw.epoch) hw.epoch = 1;
    hw.rt = hw.z = NULL;
    hw.zaddr = 0;
    hw.ring_pos = 0;
    ZeroMemory(hw.ring_seq, sizeof hw.ring_seq);
    hw.ring_used = 0;
    d3dhw_fb_changed = TRUE;
    d3dtex_reset();                     /* new tables */
    hal_log("3D: context buffers at code %08lx, tables %08lx: %s", (DWORD)hw.gpu[0], (DWORD)hw.gpu[3],
            hw.ready ? "ready" : "FAILED");
    return hw.ready;
}

void d3dhw_fini(void)
{
    DWORD i;
    if (hw.ready) {
        d3dtex_reset();                 /* the textures' copies go with the tables */
        chan_wait(blk->halLastSeq, PW_INIT);
    }
    for (i = 0; i < NBUF; i++)
        if (hw.h[i]) {
            struct nv50_bo_free_in in;
            ZeroMemory(&in, sizeof in);
            in.handle = hw.h[i];
            vxd_call(NV50_IOCTL_BO_FREE, &in, sizeof in, NULL, 0);
            hw.h[i] = 0;
            vid_gpu_used -= hw.bytes[i];
            hw.bytes[i] = 0;
        }
    hw.ready = FALSE;
}

BOOL d3dhw_fb_changed;

void d3dhw_state_lost(void)
{
    hw.rt = hw.z = NULL;                /* targets, viewport, scissor, depth: emitted again */
    d3dhw_fb_changed = TRUE;            /* and every context's state (draw.c prepare) */
    d3dtex_unbind();
    d3dtex_gpu_written();               /* a dropped TIC/TSC flush */
}

DWORD d3dhw_code_cpu(void) { return hw.cpu[0]; }
DWORD d3dhw_epoch(void) { return hw.ready ? hw.epoch : 0; }
DWORD d3dhw_txc_cpu(void) { return hw.cpu[3]; }
u64 d3dhw_txc_gpu(void) { return hw.gpu[3]; }
u64   d3dhw_cb_gpu(void) { return hw.gpu[4]; }

/* A segment about to be written from its start: wait for the fence of
 * its last use. If that use is in the batch not yet fenced (one
 * DrawPrimitives2 call's DX8 draws can go round the whole ring, each
 * copying its own range), submit and fence the batch first, or the CPU
 * overwrites vertices the GPU has not fetched (2026-11-07 review). */
static void seg_take(DWORD seg)
{
    if (!++hw.ring_gen) hw.ring_gen = 1;    /* what the segment held goes: draw.c reuses no copy across this */
    if (hw.ring_used & (1u << seg)) {
        DWORD seq = chan_submit();
        if (seq) d3dhw_ring_fence(seq);
    }
    chan_wait(hw.ring_seq[seg], PW_RING);
}

/* n bytes of the vertex ring for the CPU to fill; *gpu gets their GPU
 * address. Segments are reused once the fence of their last use passed. */
BYTE *d3dhw_ring(DWORD n, u64 *gpu)
{
    DWORD seg_size = RING_SIZE / RING_SEGS, pos = (hw.ring_pos + 15) & ~15ul, seg, nseg;
    if (n > seg_size) return NULL;
    seg = pos / seg_size;
    if (pos + n > RING_SIZE || (pos + n - 1) / seg_size != seg) {
        nseg = (seg + 1) % RING_SEGS;   /* the next segment, from its start */
        pos = nseg * seg_size;
        seg = nseg;
        seg_take(seg);
    } else if (pos % seg_size == 0) {
        seg_take(seg);
    }
    hw.ring_pos = pos + n;
    hw.ring_used |= 1u << seg;
    *gpu = hw.gpu[5] + pos;
    return (BYTE *)hw.cpu[5] + pos;
}

DWORD d3dhw_ring_gen(void) { return hw.ring_gen; }

/* A draw reads an earlier copy at gpu again (draw.c): its segment is in
 * the batch the next ring fence covers, so it is not taken before the
 * GPU has read it. */
void d3dhw_ring_touch(u64 gpu)
{
    DWORD seg;
    if (gpu < hw.gpu[5] || gpu >= hw.gpu[5] + RING_SIZE) return;
    seg = (DWORD)(gpu - hw.gpu[5]) / (RING_SIZE / RING_SEGS);
    hw.ring_used |= 1u << seg;
}

/* the fence that ends the ring's current use: for every segment written
 * since the last one (a batch can start in one segment and go on in the
 * next; only the last one used to get the fence) */
void d3dhw_ring_fence(DWORD seq)
{
    DWORD seg;
    for (seg = 0; seg < RING_SEGS; seg++)
        if (hw.ring_used & (1u << seg)) hw.ring_seq[seg] = seq;
    hw.ring_used = 0;
}

/* forget a surface the hardware state names (it is going away) */
void d3dhw_forget(SURFREC *r)
{
    d3dtex_forget(r);
    if (hw.rt == r) hw.rt = NULL;
    if (hw.z == r) { hw.z = NULL; hw.zaddr = 0; }
}

SURFREC *d3dhw_bound_z(void) { return hw.z; }
DWORD    d3dhw_bound_ms(void) { return hw.rt && hw.rt->ms ? hw.rt->ms : 1; }
BOOL     d3dhw_bound_ms_app(void) { return hw.rt && hw.rt->ms > 1 && !hw.rt->ms_forced; }

static SURFREC *rec_of(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    return s ? surf_of(s->lpGbl) : NULL;
}

/* A depth buffer (or companion) bound for the first time and never
 * written: its whole area cleared to depth 1.0 and stencil 0, as a Clear
 * would. Its VRAM and compression tags hold what earlier surfaces left,
 * and as float depth that can be below 0 or NaN, which fails every depth
 * test: a fixed-point depth buffer of the time holds 0..1 whatever its
 * memory held. Max Payne 2 draws its videos with the depth test on and
 * never clears its Z buffer (hal32/design.md 14, "A new Z buffer"). The
 * CPU's depth (zeta_upload) defines it too. */
static void z_define(D3DCTX *c, SURFREC *rt, SURFREC *z, u64 zaddr)
{
    struct pb *p = chan_pb();
    static const float none[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    static DWORD n_log;
    if (rt->ms > 1) {                   /* every sample, as d3dhw_clear */
        g3d_ms_enable(p, 1);
        g3d_sample_mask(p, 0xFFFF);
        c->dirty |= D3DDIRTY_RS;
    }
    pb_space(p, 6);
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_VIEWPORT_HORIZ(0), 2);
    pb_push(p, rt->width << 16);
    pb_push(p, rt->height << 16);
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_STENCIL_FRONT_MASK, 1);    /* the clear writes what the mask lets through */
    pb_push(p, 0xFF);
    c->dirty |= D3DDIRTY_RS;
    d3ddraw_vp_cleared();
    g3d_clear(p, G3D_CLEAR_DEPTH | G3D_CLEAR_STENCIL, none, 1.0f, 0, 0, 0, rt->width, rt->height, rt->width, rt->height);
    if (zaddr == z->zms_gpu) z->zms_undef = FALSE;
    else z->z_undef = FALSE;
    if (n_log++ < 8)
        hal_log("Z buffer %lux%lu%s: depth 1.0 and stencil 0 at its first use (never written before)", z->width,
                z->height, zaddr == z->zms_gpu ? " (its companion)" : "");
}

/* The context's targets as the 3D engine's framebuffer: the render
 * target's shadow (made and brought up to date here) and the Z buffer
 * (or, for a multisampled shadow, the Z buffer's companion at that level,
 * docs/history/plans/fsaa-plan.md 2.2: RT and ZETA sizes in elements, scissors
 * and viewport in pixels, MULTISAMPLE_MODE with them).
 * Returns the render target, or NULL if there is nothing to draw into. */
SURFREC *d3dhw_bind(D3DCTX *c)
{
    SURFREC *rt = rec_of(c->rt), *z = rec_of(c->z);
    struct g3d_rt t;
    u64 zaddr = 0;
    if (!d3dhw_ready() || !rt || rt->zeta) return NULL;
    if (!shadow_attach(rt)) return NULL;
    if (z && (!z->zeta || z->width < rt->width || z->height < rt->height)) z = NULL;
    if (z) zeta_z24(z, c);              /* the first bind chooses the buffer's format (shadow.c) */
    if (z && !(zaddr = shadow_zeta(z, rt->ms, rt->width, rt->height))) z = NULL;
    shadow_upload(rt);
    if (z) zeta_upload(z);              /* the CPU's depth (a Lock, a depth fill) into the buffer */
    if (hw.rt == rt && hw.z == z && hw.rt_w == rt->width && hw.rt_h == rt->height && hw.zaddr == zaddr) return rt;
    t.addr = rt->sh_gpu;
    t.format = rt->sh_fmt;
    t.tiled = 1;
    t.pitch = 0;
    g3d_targets(chan_pb(), 1, &t, rt->width, rt->height, rt->ms_x, rt->ms_y);
    g3d_zeta(chan_pb(), zaddr, z ? z->zfmt : 0, rt->width, rt->height, rt->ms_x, rt->ms_y);
    g3d_ms_mode(chan_pb(), nv50_ms_mode(rt->ms));
    d3dhw_fb_changed = TRUE;            /* viewport, scissor and depth state were reset */
    hw.rt = rt;
    hw.z = z;
    hw.rt_w = rt->width;
    hw.rt_h = rt->height;
    hw.zaddr = zaddr;
    if (z && (zaddr == z->zms_gpu ? z->zms_undef : z->z_undef)) z_define(c, rt, z, zaddr);
    return rt;
}

/* Clear2 / DP2 CLEAR: D3DCLEAR_TARGET, ZBUFFER, STENCIL are G3D_CLEAR_*
 * bit for bit; colour is a D3DCOLOR (A8R8G8B8) */
void d3dhw_clear(D3DCTX *c, DWORD flags, DWORD color, float z, DWORD stencil, const RECT *rects, DWORD n)
{
    SURFREC *rt;
    float rgba[4];
    DWORD i, buffers = flags & (G3D_CLEAR_COLOR | G3D_CLEAR_DEPTH | G3D_CLEAR_STENCIL), seq;
    PROF_PUSH(PC_CLEAR);
    if (!(rt = d3dhw_bind(c))) {
        PROF_POP(PC_CLEAR);
        return;
    }
    if (!hw.z) buffers &= G3D_CLEAR_COLOR;
    /* so that a draw at the cleared depth compares equal to it: on a
     * scaled 24-bit buffer (hal32/design.md 14, "The 24-bit buffer") the
     * integer a draw at z stores, round(65535 g z), as the float the card
     * converts back to it */
    if (hw.z && hw.z->zg) z = z24_clear(z, hw.z->zg, Z24_NEAREST);
    if (rt->ms > 1) {
        /* every sample: the clear runs with multisample rasterization on
         * whatever the last draw's state was (D3D's first Clear precedes
         * every draw; review 2026-11-10); emit_rs puts the render state's
         * value back before the next draw */
        g3d_ms_enable(chan_pb(), 1);
        /* and every sample whatever D3DRS_MULTISAMPLEMASK says (the
         * mask is the draws'; d3d8test's mask scenes clear between masks) */
        g3d_sample_mask(chan_pb(), 0xFFFF);
        c->dirty |= D3DDIRTY_RS;
    }
    {
        /* the clear rectangle is also bounded by VIEWPORT_HORIZ(0)
         * (CLEAR_RECT_VIEWPORT, g3d.h), which holds the viewport the last
         * draw emitted: this context's viewport now instead, as draw.c
         * emit_viewport computes it. A Clear in one viewport after draws in
         * another (the DX8.1 SDK's Cull: left half, right half) otherwise
         * clears nothing (hal32/design.md 16, "Clears") */
        struct pb *p = chan_pb();
        DWORD x = c->vx, y = c->vy, w = c->vw ? c->vw : rt->width, h = c->vh ? c->vh : rt->height;
        if (x + w > rt->width) w = rt->width > x ? rt->width - x : 0;
        if (y + h > rt->height) h = rt->height > y ? rt->height - y : 0;
        pb_space(p, 4);
        pb_begin(p, NV50_SUBCH_3D, NV50_3D_VIEWPORT_HORIZ(0), 2);
        pb_push(p, x | w << 16);
        pb_push(p, y | h << 16);
        d3ddraw_vp_cleared();
    }
    rgba[0] = (float)((color >> 16) & 0xFF) / 255.0f;
    rgba[1] = (float)((color >> 8) & 0xFF) / 255.0f;
    rgba[2] = (float)(color & 0xFF) / 255.0f;
    rgba[3] = (float)(color >> 24) / 255.0f;
    for (i = 0; i < n; i++) {
        LONG x0 = rects[i].left < 0 ? 0 : rects[i].left, y0 = rects[i].top < 0 ? 0 : rects[i].top;
        if (rects[i].right <= x0 || rects[i].bottom <= y0) continue;
        g3d_clear(chan_pb(), buffers, rgba, z, stencil, (u32)x0, (u32)y0, (u32)rects[i].right, (u32)rects[i].bottom,
                  rt->width, rt->height);
    }
    if (buffers & G3D_CLEAR_COLOR) rt->sh_gpu_newer = TRUE;
    if ((seq = chan_submit()) != 0) {
        rt->last_seq = seq;
        if (hw.z) hw.z->last_seq = seq;
    }
    PROF_POP(PC_CLEAR);
}
