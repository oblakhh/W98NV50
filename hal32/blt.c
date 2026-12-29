/* SPDX-License-Identifier: MIT */
/*
 * blt.c - nv50hal.dll's DirectDraw channel and Blt on the 2D engine
 * (hal32/design.md section 6).
 *
 * One channel for all processes, created by the first DriverInit and kept
 * in nv50.drv's shared block together with its struct pb (the DLL unloads
 * whenever no process uses DirectDraw; the block lives as long as
 * nv50.drv). The HAL writes the pushbuffer and kicks IB_PUT itself, like
 * nv50.drv's GDI channel (docs/architecture.md section 6); every kick ends
 * with a REF fence (pb_ref), and each surface remembers the last fence
 * that used it, for Lock, GetBltStatus and DestroySurface.
 *
 * Ordering with GDI, which draws on the primary through its own channel
 * and the CPU: a blit that touches the primary first waits for the GDI
 * channel's last fence (wait_gdi), and then for its own fence before Blt
 * returns, so nothing GDI does afterwards can be overtaken by it. Blits
 * between offscreen surfaces stay asynchronous. (hal32/design.md
 * section 6.)
 */
#include "hal.h"
#include "msaa.h"
#include "pb_nv50.h"
#include "nv50_classes.h"
#include "hw/nv50_defs.h"

#define HAL_PB_SIZE (256u * 1024u)
#define PB() ((struct pb *)(void *)blk->halPb)
SASSERT(sizeof(struct pb) <= sizeof(((NV50DD_BLOCK *)0)->halPb), pb_fits);

/* The 2D object's state as last emitted on the channel. Lost when the DLL
 * is reloaded (the GPU keeps it): zero means "unknown", so the next blit
 * sends everything again. */
typedef struct {
    u64 gpu;
    DWORD pitch, w, h, bpp, fmt;
    BOOL primary;
    SURFREC *rec;
} TARGET;
static BOOL  st_valid;
static TARGET st_surf[2];
static DWORD st_ckey_on, st_ckey_fmt, st_ckey, st_op;


static DWORD n_blt, n_fill, n_soft;     /* counts for the log */
static DWORD submit(void);

static void give_up(const char *why)
{
    blk->halBroken = 1;
    hal_log("%s: DirectDraw channel %lu off, blits in software from now on", why, blk->halChan);
}

BOOL chan_ready(void)
{
    return blk && blk->halChan && !blk->halBroken;
}

static DWORD ref_now(void)
{
    PROF_COUNT(PK_FREADS, 1);           /* an uncached read of the control page (about 1.3 us under VFIO) */
    return *(volatile const DWORD *)(blk->halCtrlFlat + PB_CHAN_REF);
}

BOOL chan_passed(DWORD seq)
{
    if (!seq || !blk || !blk->halChan) return TRUE;
    return (LONG)(ref_now() - seq) >= 0;
}

/* Rule 7: about 2 s, then the core logs PGRAPH/PFIFO through a FENCE_WAIT
 * that cannot succeed (pb_ref fences do not touch the fence page), and the
 * channel is given up. */
void chan_wait(DWORD seq, int site)
{
    DWORD t0;
    struct nv50_fence_wait_in in;
    struct nv50_fence_wait_out out;
    if (chan_passed(seq) || blk->halBroken) {
        PROF_WAIT_CHECK(site);
        return;
    }
    PROF_WAIT_BEGIN(site);
    t0 = GetTickCount();
    while (!chan_passed(seq))
        if (GetTickCount() - t0 > 2000) {
            ZeroMemory(&in, sizeof in);
            in.chan = blk->halChan;
            in.seq = *PB()->fence + 1;
            in.timeout_ms = 50;
            ZeroMemory(&out, sizeof out);
            vxd_call(NV50_IOCTL_FENCE_WAIT, &in, sizeof in, &out, sizeof out);
            hal_log("fence %lx not reached in 2 s (REF %lx); hang state on COM1", seq, ref_now());
            give_up("GPU did not finish");
            break;
        }
    PROF_WAIT_END(site);
}

/* The GDI channel's last fence: nv50.drv's drawing on the primary is done
 * before the HAL or the CPU touches it. */
static DWORD primary_locks;             /* logged while small */

void wait_gdi(void)
{
    volatile const DWORD *ref;
    DWORD want, t0;
    if (!blk || !blk->gdiCtrlFlat) return;
    ref = (volatile const DWORD *)(blk->gdiCtrlFlat + PB_CHAN_REF);
    want = blk->gdiLastSeq;
    if (++primary_locks <= 4)
        hal_log("GDI wait #%lu: REF %lx, last fence %lx", primary_locks, *ref, want);
    PROF_COUNT(PK_FREADS, 1);
    if ((LONG)(*ref - want) >= 0) {
        PROF_WAIT_CHECK(PW_GDI);
        return;
    }
    PROF_WAIT_BEGIN(PW_GDI);
    t0 = GetTickCount();
    while ((LONG)(*ref - want) < 0)
        if (GetTickCount() - t0 > 2000) {
            hal_log("GDI channel did not reach fence %lx (REF %lx) in 2 s", want, *ref);
            break;
        }
    PROF_WAIT_END(PW_GDI);
}

/* pb.c asks this while it waits for ring or IB space. */
static DWORD ring_t0;
static int ring_wait(struct pb *p, u32 polls, void *ctx)
{
    (void)p; (void)ctx;
    if (prof_on) prof_ring_wait_(polls);
    if (polls % 4096 != 4095) return 0;
    if (polls == 4095) ring_t0 = GetTickCount();
    else if (GetTickCount() - ring_t0 > 2000) {
        give_up("no pushbuffer/IB space for 2 s");
        return 1;
    }
    return 0;
}

BOOL chan_unkicked(void)
{
    return chan_ready() && (PB()->cur != PB()->seg_start || PB()->ib_put != PB()->ib_kicked);
}

DWORD chan_pending_words(void)
{
    struct pb *p;
    if (!chan_ready()) return 0;
    p = PB();
    return p->cur >= p->seg_start ? p->cur - p->seg_start : p->size_words - p->seg_start + p->cur;
}

DWORD chan_drop_unkicked(void)
{
    u32 n;
    if (!chan_ready()) return 0;
    n = pb_drop_unkicked(PB());
    st_valid = FALSE;                   /* the 2D state those methods set is not on the GPU */
    d3dhw_state_lost();
    return (DWORD)n;
}

void chan_drop_dead(DWORD pid)
{
    DWORD n;
    if (!chan_ready()) return;
    n = chan_drop_unkicked();
    hal_log("pid %lx died inside the HAL: %lu words it wrote and did not kick dropped", pid, n);
}

struct pb *chan_pb(void)
{
    return PB();
}

DWORD chan_submit(void)
{
    return submit();
}

static DWORD prof_cur;                  /* PB()->cur at the last submit: the pushbuffer bytes between kicks */
static DWORD submit(void)
{
    DWORD seq;
    PROF_PUSH(PC_SUBMIT);
    seq = pb_ref(PB());
    if (prof_on) {
        DWORD cur = PB()->cur;
        prof_k[PK_KICKS]++;
        prof_b[PB_PUSH] += 4ull * (cur >= prof_cur ? cur - prof_cur : PB()->size_words - prof_cur + cur);
        prof_cur = cur;
    }
    if (!seq || pb_kick(PB())) {
        PROF_POP(PC_SUBMIT);
        give_up("fence/kick refused");
        return 0;
    }
    blk->halLastSeq = seq;
    PROF_POP(PC_SUBMIT);
    return seq;
}

void chan_init(void)
{
    struct nv50_chan_create_in in;
    struct nv50_chan_create_out out;
    struct nv50_info info;
    DWORD e, seq;

    st_valid = FALSE;
    ZeroMemory(&info, sizeof info);
    if (vxd_call(NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info) == 0) {
        fb_gpu = info.fb_gpu;
        vid_budget_init(&info);
    }
    if (blk->halBroken) return;
    if (blk->halChan) {                 /* made by an earlier load of the DLL: its callbacks are ours now */
        DWORD n;
        PB()->wait = ring_wait;
        PB()->submit = NULL;
        /* the lock is new with this load, the channel is not: words an
         * owner of the earlier load wrote and never kicked (it died inside)
         * must not go out with ours */
        if ((n = chan_drop_unkicked()) != 0)
            hal_log("DriverInit: %lu words an earlier load of the DLL wrote and did not kick dropped", n);
        return;
    }
    if (!fb_gpu) {
        hal_log("no GPU address for the framebuffer: blits in software");
        blk->halBroken = 1;
        return;
    }
    ZeroMemory(&in, sizeof in);
    in.client_type = NV50_CLIENT_DDRAW;
    in.pb_size = HAL_PB_SIZE;
    ZeroMemory(&out, sizeof out);
    if ((e = vxd_call(NV50_IOCTL_CHAN_CREATE, &in, sizeof in, &out, sizeof out)) != 0 || !out.ctrl_lin) {
        hal_log("CHAN_CREATE failed (%lu): blits in software", e);
        blk->halBroken = 1;
        return;
    }
    ZeroMemory(blk->halPb, sizeof blk->halPb);
    pb_init(PB(), &out);
    PB()->wait = ring_wait;
    PB()->submit = NULL;                /* direct: IB_PUT in the control page */
    blk->halCtrlFlat = out.ctrl_lin;
    blk->halChan = out.chan;
    if (pb_nv50_hwctx(PB())) {
        give_up("hwctx");
        return;
    }
    seq = submit();
    chan_wait(seq, PW_INIT);
    if (chan_ready())
        hal_log("DirectDraw channel %lu: pb %08lx (%lu KB), control %08lx, framebuffer at GPU %08lx%08lx", out.chan,
                out.pb_lin, out.pb_size >> 10, out.ctrl_lin, (DWORD)(fb_gpu >> 32), (DWORD)fb_gpu);
}

/* ------------------------------------------------------------- the 2D engine */

static u32 fmt_of(DWORD bpp)
{
    switch (bpp) {
    case 8:  return NV_G80_SURFACE_FORMAT_R8_UNORM;
    case 16: return NV_G80_SURFACE_FORMAT_B5G6R5_UNORM;
    default: return NV_G80_SURFACE_FORMAT_BGRA8_UNORM;
    }
}

/* Where a surface is for the 2D engine: ours (surfs[]) or the primary (in
 * the VBE window, mapped at fb_gpu). FALSE: not reachable by the GPU. */
static BOOL target_of(LPDDRAWI_DDRAWSURFACE_LCL s, TARGET *t)
{
    LPDDRAWI_DDRAWSURFACE_GBL g;
    SURFREC *r;
    if (!s) return FALSE;
    g = s->lpGbl;
    ZeroMemory(t, sizeof *t);
    if ((r = surf_of(g)) != NULL) {
        if (is_dxt(r->fourcc)) return FALSE;    /* compressed: not pixels the 2D engine knows */
        t->gpu = r->gpu;
        t->pitch = r->pitch;
        t->w = r->width;
        t->h = r->height;
        t->bpp = r->bpp;
        t->rec = r;
        /* a flip chain buffer over GDI's screen orders with GDI like the primary */
        t->primary = r->window && r->win_off < blk->cur.pitch * blk->cur.height;
    } else if ((DWORD)g->fpVidMem >= blk->fbFlat && (DWORD)g->fpVidMem - blk->fbFlat < blk->fbWindow) {
        t->gpu = fb_gpu + blk->fbOffset + ((DWORD)g->fpVidMem - blk->fbFlat);   /* the primary at the framebuffer's base */
        t->pitch = (DWORD)g->lPitch;
        t->w = g->wWidth;
        t->h = g->wHeight;
        t->bpp = blk->cur.bpp;
        t->primary = TRUE;
    } else {
        return FALSE;
    }
    t->fmt = fmt_of(t->bpp);
    return t->pitch % 64 == 0 && t->w && t->h && t->w <= 8192 && t->h <= 8192 &&
           (t->bpp == 8 || t->bpp == 16 || t->bpp == 32);
}

static void set_surface(int src, const TARGET *t)
{
    TARGET *c = &st_surf[src];
    if (st_valid && c->gpu == t->gpu && c->pitch == t->pitch && c->w == t->w && c->h == t->h && c->fmt == t->fmt)
        return;
    pb_nv50_2d_surface(PB(), src, t->gpu, t->pitch, t->w, t->h, t->fmt);
    *c = *t;
}

void blt_copy(u64 dst, DWORD dst_pitch, DWORD dst_tm, u64 src, DWORD src_pitch, DWORD src_tm, DWORD w, DWORD h,
              DWORD fmt)
{
    if (!pb_space(PB(), PB_NV50_2D_OPERATION_WORDS + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_COLOR_KEY_WORDS +
                          PB_NV50_2D_BLIT_WORDS)) {
        give_up("no ring space");
        return;
    }
    pb_nv50_2d_operation(PB(), NV50_2D_OPERATION_SRCCOPY, 0);
    pb_nv50_2d_color_key(PB(), 0, 0, 0);
    if (dst_pitch) pb_nv50_2d_surface(PB(), 0, dst, dst_pitch, w, h, fmt);
    else pb_nv50_2d_surface_tiled(PB(), 0, dst, dst_tm, w, h, fmt);
    if (src_pitch) pb_nv50_2d_surface(PB(), 1, src, src_pitch, w, h, fmt);
    else pb_nv50_2d_surface_tiled(PB(), 1, src, src_tm, w, h, fmt);
    pb_nv50_2d_blit(PB(), 0, 0, w, h, 0, 0);
    st_valid = FALSE;                   /* Blt32's cached 2D state is gone */
}

void blt_copy_slice(u64 dst, DWORD dst_tm, DWORD depth, u64 src, DWORD src_pitch, DWORD w, DWORD h, DWORD fmt)
{
    if (!pb_space(PB(), PB_NV50_2D_OPERATION_WORDS + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_COLOR_KEY_WORDS +
                          PB_NV50_2D_BLIT_WORDS)) {
        give_up("no ring space");
        return;
    }
    pb_nv50_2d_operation(PB(), NV50_2D_OPERATION_SRCCOPY, 0);
    pb_nv50_2d_color_key(PB(), 0, 0, 0);
    pb_nv50_2d_surface_tiled3d(PB(), 0, dst, dst_tm, depth, 0, w, h, fmt);
    pb_nv50_2d_surface(PB(), 1, src, src_pitch, w, h, fmt);
    pb_nv50_2d_blit(PB(), 0, 0, w, h, 0, 0);
    st_valid = FALSE;                   /* Blt32's cached 2D state is gone */
}

void blt_black(u64 dst, DWORD pitch, DWORD w, DWORD h, DWORD bpp)
{
    if (!pb_space(PB(), PB_NV50_2D_OPERATION_WORDS + PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_FILL_WORDS)) {
        give_up("no ring space");
        return;
    }
    pb_nv50_2d_operation(PB(), NV50_2D_OPERATION_SRCCOPY, 0);
    pb_nv50_2d_surface(PB(), 0, dst, pitch, w, h, fmt_of(bpp));
    pb_nv50_2d_fill(PB(), fmt_of(bpp), 0, 0, 0, w, h);
    st_valid = FALSE;                   /* Blt32's cached 2D state is gone */
}

/* colour fills of `rects` (clipped to w x h) on a block-linear surface of
 * tile mode 0: a render target's shadow (d3d/shadow.c shadow_fill) */
void blt_fill_tiled(u64 dst, DWORD w, DWORD h, DWORD fmt, DWORD color, const RECT *rects, DWORD n)
{
    DWORD i;
    if (!pb_space(PB(), PB_NV50_2D_OPERATION_WORDS + PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_COLOR_KEY_WORDS)) {
        give_up("no ring space");
        return;
    }
    pb_nv50_2d_operation(PB(), NV50_2D_OPERATION_SRCCOPY, 0);
    pb_nv50_2d_color_key(PB(), 0, 0, 0);
    pb_nv50_2d_surface_tiled(PB(), 0, dst, 0, w, h, fmt);
    st_valid = FALSE;                   /* Blt32's cached 2D state is gone */
    for (i = 0; i < n; i++) {
        LONG l = rects[i].left, t = rects[i].top, r = rects[i].right, b = rects[i].bottom;
        if (l < 0) l = 0;
        if (t < 0) t = 0;
        if (r > (LONG)w) r = w;
        if (b > (LONG)h) b = h;
        if (l >= r || t >= b) continue;
        if (!pb_space(PB(), PB_NV50_2D_FILL_WORDS)) {
            give_up("no ring space");
            return;
        }
        pb_nv50_2d_fill(PB(), fmt, color, l, t, r, b);
    }
}

void blt_m2mf(u64 dst, DWORD dst_pitch, DWORD dst_tm, u64 src, DWORD src_pitch, DWORD src_tm, DWORD w, DWORD h, DWORD cpp)
{
    if (!pb_space(PB(), PB_NV50_M2MF_RECT_WORDS * (h / 2047 + 1))) {
        give_up("no ring space");
        return;
    }
    pb_nv50_m2mf_rect(PB(), dst, dst_pitch, dst_tm, src, src_pitch, src_tm, w, h, cpp);
}

void blt_m2mf_rows(u64 dst, DWORD dst_pitch, DWORD dst_tm, u64 src, DWORD src_pitch, DWORD src_tm, DWORD w, DWORD h,
                   DWORD y0, DWORD n, DWORD cpp)
{
    if (!pb_space(PB(), PB_NV50_M2MF_RECT_WORDS * (n / 2047 + 1))) {
        give_up("no ring space");
        return;
    }
    pb_nv50_m2mf_rows(PB(), dst, dst_pitch, dst_tm, src, src_pitch, src_tm, w, h, y0, n, cpp);
}

/* rows y .. y + h - 1 of a block-linear w x dst_h surface (tile mode
 * dst_tm) from a pitch-linear w x h source: a texture level copied in
 * bands (d3d/texture.c upload_conv) */
void blt_copy_rows(u64 dst, DWORD dst_tm, DWORD w, DWORD dst_h, DWORD y, u64 src, DWORD src_pitch, DWORD h, DWORD fmt)
{
    if (!pb_space(PB(), PB_NV50_2D_OPERATION_WORDS + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_COLOR_KEY_WORDS +
                          PB_NV50_2D_BLIT_WORDS)) {
        give_up("no ring space");
        return;
    }
    pb_nv50_2d_operation(PB(), NV50_2D_OPERATION_SRCCOPY, 0);
    pb_nv50_2d_color_key(PB(), 0, 0, 0);
    pb_nv50_2d_surface_tiled(PB(), 0, dst, dst_tm, w, dst_h, fmt);
    pb_nv50_2d_surface(PB(), 1, src, src_pitch, w, h, fmt);
    pb_nv50_2d_blit(PB(), 0, y, w, h, 0, 0);
    st_valid = FALSE;                   /* Blt32's cached 2D state is gone */
}

void blt_ms(u64 dst, DWORD dst_pitch, u64 src, DWORD src_pitch, DWORD fmt, const struct nv50_ms_blit *b)
{
    if (!pb_space(PB(), PB_NV50_2D_OPERATION_WORDS + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_COLOR_KEY_WORDS +
                          PB_NV50_2D_BLIT_CTL_WORDS)) {
        give_up("no ring space");
        return;
    }
    pb_nv50_2d_operation(PB(), NV50_2D_OPERATION_SRCCOPY, 0);
    pb_nv50_2d_color_key(PB(), 0, 0, 0);
    if (dst_pitch) pb_nv50_2d_surface(PB(), 0, dst, dst_pitch, b->tw, b->th, fmt);
    else pb_nv50_2d_surface_tiled(PB(), 0, dst, 0, b->tw, b->th, fmt);
    if (src_pitch) pb_nv50_2d_surface(PB(), 1, src, src_pitch, b->sw, b->sh, fmt);
    else pb_nv50_2d_surface_tiled(PB(), 1, src, 0, b->sw, b->sh, fmt);
    pb_nv50_2d_blit_ctl(PB(), b->control, 0, 0, b->dw, b->dh, b->du_int, b->du_frac, b->dv_int, b->dv_frac, b->sx_int,
                        b->sx_frac, b->sy_int, b->sy_frac);
    st_valid = FALSE;                   /* Blt32's cached 2D state is gone */
}

/* Blt flags this step does on the GPU; anything else stays with DirectDraw. */
#define BLT_SOFT (DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE | DDBLT_DDFX | \
                  DDBLT_ALPHADEST | DDBLT_ALPHASRC | DDBLT_ALPHADESTNEG | DDBLT_ALPHASRCNEG | \
                  DDBLT_ALPHADESTCONSTOVERRIDE | DDBLT_ALPHADESTSURFACEOVERRIDE | DDBLT_ALPHAEDGEBLEND | \
                  DDBLT_ALPHASRCCONSTOVERRIDE | DDBLT_ALPHASRCSURFACEOVERRIDE | DDBLT_ZBUFFER | \
                  DDBLT_ZBUFFERDESTCONSTOVERRIDE | DDBLT_ZBUFFERDESTOVERRIDE | DDBLT_ZBUFFERSRCCONSTOVERRIDE | \
                  DDBLT_ZBUFFERSRCOVERRIDE | DDBLT_DEPTHFILL | DDBLT_ROTATIONANGLE | DDBLT_DDROPS)

/* Colour keys (measured against the emulation, docs/history/hardware-2026-12-13.md
 * 2026-11-02): the engine applies the key only with the _AND operations,
 * and a match works by making the pixel's alpha 0, which SRCCOPY_AND
 * drops; so a 32-bpp source must be read as BGRX8 (else source pixels
 * whose top byte happens to be 0 vanish too), and the key compares 24
 * bits as the emulation does. The X byte of the pixels written then
 * becomes 0xFF: fine for X8R8G8B8, so keyed blits from surfaces with real
 * alpha stay with the emulation. */
static u32 key_format(DWORD bpp)
{
    if (bpp == 8) return NV50_2D_COLOR_KEY_FORMAT_8BPP;
    if (bpp == 16) return NV50_2D_COLOR_KEY_FORMAT_16BPP;
    return NV50_2D_COLOR_KEY_FORMAT_24BPP;
}

static void set_key(DWORD on, DWORD fmt, DWORD key)
{
    if (st_valid && st_ckey_on == on && (!on || (st_ckey_fmt == fmt && st_ckey == key))) return;
    pb_nv50_2d_color_key(PB(), on, fmt, key);
    st_ckey_on = on;
    st_ckey_fmt = fmt;
    st_ckey = key;
}

/* Stretching, one axis: s source pixels from s0 onto d destination
 * pixels; destination pixel k (from the destination rectangle's edge)
 * starts the run. DirectDraw's emulation takes source pixel
 * floor((i*s + e0) / d) for destination pixel i, with e0 = s - d/2 when
 * shrinking and s/2 when enlarging (measured, docs/history/hardware-2026-12-13.md
 * 2026-11-02). The 2D engine samples floor(SRC + i*DU + 1/2); with DU and
 * SRC rounded up the error stays below 1/d for any i < 8192, so the floor
 * is the same. */
static void stretch_axis(LONG s0, LONG s, LONG d, LONG k, u64 *du, s64 *src)
{
    u64 e0 = s > d ? (u64)(s - d / 2) : (u64)(s / 2);
    u64 num = (u64)k * (u64)s + e0;
    *du = (((u64)s << 32) + (u64)d - 1) / (u64)d;
    *src = (s64)(((num << 32) + (u64)d - 1) / (u64)d) - ((s64)1 << 31) + ((s64)s0 << 32);
}

static DWORD soft(LPDDHAL_BLTDATA d, const char *why)
{
    if (++n_soft <= 32)
        hal_log("Blt flags %08lx rop %08lx (%ld,%ld)-(%ld,%ld): software, %s", d->dwFlags, d->bltFX.dwROP,
                d->rDest.left, d->rDest.top, d->rDest.right, d->rDest.bottom, why);
    return DDHAL_DRIVER_NOTHANDLED;
}

/* System memory onto video memory, a plain copy of the same format, done
 * by the CPU. The HAL offers these blits (DDCAPS_CANBLTSYSMEM, SRCCOPY in
 * dwSVBRops) because DirectDraw's emulation cannot load a managed bump
 * map (the draw then failed with E_NOTIMPL, 2026-11-03); with the cap
 * set, the runtime brings every system-to-video SRCCOPY here, and one the
 * HAL declines comes back to the application as DDERR_UNSUPPORTED
 * (3DMark2000's full-screen image between its tests, 2026-11-03). So
 * every destination is taken: our surfaces (textures incl. DXT, offscreen
 * surfaces, flip chain buffers, render targets with a Direct3D shadow)
 * and GDI's screen, through the clip list when there is one. TRUE: done. */
static BOOL copy_rows(BYTE *dbase, DWORD dpitch, const BYTE *sbase, DWORD spitch, LONG dx, LONG dy, LONG sx, LONG sy,
                      LONG w, LONG h, DWORD bw, DWORD bpb)
{
    DWORD y, row, rows;
    const BYTE *sp;
    BYTE *dp;
    if (w <= 0 || h <= 0) return TRUE;
    if ((dx | dy | sx | sy) & (LONG)(bw - 1)) return FALSE;
    row = ((DWORD)w + bw - 1) / bw * bpb;
    rows = ((DWORD)h + bw - 1) / bw;
    sp = sbase + (DWORD)sy / bw * spitch + (DWORD)sx / bw * bpb;
    dp = dbase + (DWORD)dy / bw * dpitch + (DWORD)dx / bw * bpb;
    PROF_BYTES(PB_CPUCOPY, row * rows);
    for (y = 0; y < rows; y++) CopyMemory(dp + y * dpitch, sp + y * spitch, row);
    return TRUE;
}

static BOOL sysmem_copy(LPDDHAL_BLTDATA d)
{
    LPDDRAWI_DDRAWSURFACE_LCL ds = d->lpDDDestSurface, ss = d->lpDDSrcSurface;
    LPDDRAWI_DDRAWSURFACE_GBL dg;
    SURFREC *r;
    const DDPIXELFORMAT *pf;
    DWORD bpp, dbpp, fourcc, bw, bpb, spitch, dpitch, dw, dh, i;
    LONG ox, oy;
    const RECT *db;
    BYTE *dbase;
    BOOL screen;
    if (!ds || !ss || !(ss->ddsCaps.dwCaps & DDSCAPS_SYSTEMMEMORY) || surf_of(ss->lpGbl)) return FALSE;
    if ((d->dwFlags & ~(DDBLT_ROP | DDBLT_WAIT | DDBLT_ASYNC)) || !(d->dwFlags & DDBLT_ROP) ||
        d->bltFX.dwROP != SRCCOPY)
        return FALSE;
    dg = ds->lpGbl;
    if ((r = surf_of(dg)) != NULL) {
        if (r->zeta) return FALSE;
        dbpp = r->bpp;
        fourcc = r->fourcc;
        dpitch = r->pitch;
        dw = r->width;
        dh = r->height;
        dbase = (BYTE *)r->cpu;
        screen = r->window && r->win_off < blk->cur.pitch * blk->cur.height;
    } else if ((DWORD)dg->fpVidMem >= blk->fbFlat && (DWORD)dg->fpVidMem - blk->fbFlat < blk->fbWindow) {
        dbpp = blk->cur.bpp;               /* GDI's screen */
        fourcc = 0;
        dpitch = (DWORD)dg->lPitch;
        dw = dg->wWidth;
        dh = dg->wHeight;
        dbase = (BYTE *)dg->fpVidMem;
        screen = TRUE;
    } else {
        return FALSE;
    }
    if (d->IsClipped) {
        if (d->rOrigDest.right - d->rOrigDest.left != d->rOrigSrc.right - d->rOrigSrc.left ||
            d->rOrigDest.bottom - d->rOrigDest.top != d->rOrigSrc.bottom - d->rOrigSrc.top)
            return FALSE;                       /* a stretch */
    } else if (d->rDest.right - d->rDest.left != d->rSrc.right - d->rSrc.left ||
               d->rDest.bottom - d->rDest.top != d->rSrc.bottom - d->rSrc.top || d->rSrc.left < 0 ||
               d->rSrc.top < 0 || d->rDest.left < 0 || d->rDest.top < 0 || (DWORD)d->rDest.right > dw ||
               (DWORD)d->rDest.bottom > dh || (DWORD)d->rSrc.right > ss->lpGbl->wWidth ||
               (DWORD)d->rSrc.bottom > ss->lpGbl->wHeight) {
        return FALSE;
    }
    pf = (ss->dwFlags & DDRAWISURF_HASPIXELFORMAT) ? &ss->lpGbl->ddpfSurface : NULL;
    bpp = pf ? format_bpp(pf) : blk->cur.bpp;
    if (bpp != dbpp || (pf && (pf->dwFlags & DDPF_FOURCC) ? pf->dwFourCC : 0) != fourcc) return FALSE;
    /* DX8's Q8W8V8U8 and V16U16 come as FOURCCs too: pixels, not blocks */
    if (!is_dxt(fourcc)) fourcc = 0;
    bw = fourcc ? 4 : 1;
    bpb = fourcc ? (bpp == 4 ? 8 : 16) : bpp / 8;
    if (!bpb) return FALSE;
    /* system-memory DXT rows are packed like ours; RGB rows have lPitch */
    spitch = fourcc ? ((ss->lpGbl->wWidth + 3) / 4) * bpb : (DWORD)ss->lpGbl->lPitch;
    if (fourcc && d->IsClipped) return FALSE;
    /* the destination's memory free of everything in flight */
    flip_wait_for((DWORD)dg->fpVidMem, FW_BLT); /* not while it is still on screen */
    if (r) {
        shadow_resolve(r);                      /* Direct3D's picture into the linear memory first */
        chan_wait(r->last_seq, PW_SYSBLT);
    } else {
        chan_wait(blk->halLastSeq, PW_SYSBLT);
    }
    if (screen) wait_gdi();
    PROF_PUSH(PC_CPUCOPY);
    if (d->IsClipped) {
        /* prDestRects are in destination coordinates; the source follows
         * the unclipped rectangles' offset */
        ox = d->rOrigSrc.left - d->rOrigDest.left;
        oy = d->rOrigSrc.top - d->rOrigDest.top;
        for (i = 0; i < d->dwRectCnt; i++) {
            /* each piece within both surfaces */
            LONG l, t, rr, bb;
            db = &d->prDestRects[i];
            l = max(max(db->left, 0), -ox);
            t = max(max(db->top, 0), -oy);
            rr = min(min(db->right, (LONG)dw), (LONG)ss->lpGbl->wWidth - ox);
            bb = min(min(db->bottom, (LONG)dh), (LONG)ss->lpGbl->wHeight - oy);
            copy_rows(dbase, dpitch, (const BYTE *)ss->lpGbl->fpVidMem, spitch, l, t, l + ox, t + oy, rr - l, bb - t,
                      bw, bpb);
        }
    } else if (!copy_rows(dbase, dpitch, (const BYTE *)ss->lpGbl->fpVidMem, spitch, d->rDest.left, d->rDest.top,
                          d->rSrc.left, d->rSrc.top, d->rDest.right - d->rDest.left, d->rDest.bottom - d->rDest.top,
                          bw, bpb)) {
        PROF_POP(PC_CPUCOPY);
        return FALSE;
    }
    PROF_POP(PC_CPUCOPY);
    if (r) {
        r->cpu_written = TRUE;
        if (r->sh_handle) r->sh_lin_newer = TRUE;
    }
    d->ddRVal = DD_OK;
    return TRUE;
}

/* Is this Blt how a full-screen program shows its frame? A copy without a
 * colour key from other video memory onto the memory on show, over more
 * than half of the screen, by the process in exclusive mode, under vsync
 * "on". Small Blts, fills, windowed programs and GDI (which does not come
 * here) are not, and are never held (hal32/design.md section 7, "A Blt
 * that shows a frame"). */
static BOOL shows_frame(LPDDHAL_BLTDATA d, const TARGET *dst, const TARGET *src, const RECT *rects, DWORD n)
{
    LPDDRAWI_DIRECTDRAW_LCL owner = d->lpDD->lpExclusiveOwner;
    DWORD i, area = 0;
    if (!dst->primary && !(dst->rec && dst->rec->window)) return FALSE;
    if (src->gpu == dst->gpu || !owner || owner->dwProcessId != GetCurrentProcessId()) return FALSE;
    for (i = 0; i < n; i++) {
        LONG l = max(rects[i].left, 0), t = max(rects[i].top, 0);
        LONG r = min(rects[i].right, (LONG)dst->w), b = min(rects[i].bottom, (LONG)dst->h);
        if (l < r && t < b) area += (DWORD)(r - l) * (DWORD)(b - t);
    }
    return area > dst->w * dst->h / 2 && flip_blt_shows((DWORD)d->lpDDDestSurface->lpGbl->fpVidMem);
}

static DWORD Blt32_body(LPDDHAL_BLTDATA d);
HAL_ENTRY(, Blt32, LPDDHAL_BLTDATA, "Blt", 10, HAL_FAULT_DD)
static DWORD Blt32_in(LPDDHAL_BLTDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("Blt", save);
    PROF_ENTRY(PE_BLT);
    r = Blt32_body(d);
    d3dtex_gpu_written();               /* the destination may be a texture */
    hal_leave(save);
    return r;
}

static DWORD Blt32_body(LPDDHAL_BLTDATA d)
{
    TARGET dst, src;
    BOOL fill, primary, stretch = FALSE, keyed, shows;
    const RECTL *db, *sb;
    const RECT *rects;
    DWORD n, i, seq, color = 0, key = 0;
    LONG sw = 0, sh = 0, dw = 0, dh = 0;

    if (!chan_ready()) return soft(d, "no channel");
    if (sysmem_copy(d)) return DDHAL_DRIVER_HANDLED;
    {
        /* a Z buffer (DDBLT_DEPTHFILL, or any Blt onto one): DirectDraw's
         * emulation writes its linear twin, which is then the newer side
         * (zeta_upload before the next draw copies back the bands that
         * changed); the engine must be done with the twin first (a
         * resolve or upload in flight). Onto part of it: the twin is
         * brought up to date first, or the bands the Blt touches would
         * take its stale rest back into the depth. */
        SURFREC *zr = d->lpDDDestSurface ? surf_of(d->lpDDDestSurface->lpGbl) : NULL;
        if (zr && zr->zeta) {
            static DWORD n_zblt;
            if (!zr->zl_handle) return soft(d, "Z buffer without a linear twin");
            if (d->rDest.left > 0 || d->rDest.top > 0 || d->rDest.right < (LONG)zr->width || d->rDest.bottom < (LONG)zr->height)
                zeta_resolve(zr);
            chan_wait(zr->last_seq, PW_LOCK);
            zr->zl_newer = TRUE;
            if (n_zblt++ < 4) hal_log("Blt flags %08lx onto a %lux%lu Z buffer: DirectDraw writes its linear twin", d->dwFlags,
                                     zr->width, zr->height);
            return DDHAL_DRIVER_NOTHANDLED;
        }
    }
    if (d->dwFlags & BLT_SOFT) return soft(d, "flags");
    if (!target_of(d->lpDDDestSurface, &dst)) return soft(d, "destination not on the GPU");
    fill = (d->dwFlags & DDBLT_COLORFILL) != 0;
    if (fill) {
        color = d->bltFX.dwFillColor;
        if (dst.bpp == 8) color &= 0xFF;
        else if (dst.bpp == 16) color &= 0xFFFF;
    } else {
        if (!(d->dwFlags & DDBLT_ROP) || d->bltFX.dwROP != SRCCOPY) return soft(d, "ROP");
        if (!target_of(d->lpDDSrcSurface, &src)) return soft(d, "source not on the GPU");
        if (src.bpp != dst.bpp) return soft(d, "formats differ");
    }
    if (d->IsClipped) {
        db = &d->rOrigDest;
        sb = &d->rOrigSrc;
        n = d->dwRectCnt;
        rects = d->prDestRects;
    } else {
        db = &d->rDest;
        sb = &d->rSrc;
        n = 1;
        rects = (const RECT *)&d->rDest;
    }
    keyed = !fill && (d->dwFlags & (DDBLT_KEYSRC | DDBLT_KEYSRCOVERRIDE)) != 0;
    if (keyed) {
        const DDCOLORKEY *ck = (d->dwFlags & DDBLT_KEYSRCOVERRIDE) ? &d->bltFX.ddckSrcColorkey
                                                                   : &d->lpDDSrcSurface->ddckCKSrcBlt;
        if (ck->dwColorSpaceLowValue != ck->dwColorSpaceHighValue) return soft(d, "key range");
        key = ck->dwColorSpaceLowValue;
        if (src.bpp == 8) key &= 0xFF;
        else if (src.bpp == 16) key &= 0xFFFF;
        else key &= 0xFFFFFF;
        if (src.bpp == 32) {
            if (src.rec ? src.rec->alpha : FALSE) return soft(d, "key on a surface with alpha");
            src.fmt = NV_G80_SURFACE_FORMAT_BGRX8_UNORM;
        }
    }
    if (!fill && (db->right - db->left != sb->right - sb->left || db->bottom - db->top != sb->bottom - sb->top)) {
        dw = db->right - db->left;
        dh = db->bottom - db->top;
        sw = sb->right - sb->left;
        sh = sb->bottom - sb->top;
        if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return soft(d, "mirrored or empty stretch");
        if (dw > 8192 || dh > 8192 || sw > 8192 || sh > 8192) return soft(d, "stretch too large");
        stretch = TRUE;
    }

    /* A colour fill onto the back buffer of a chain that Direct3D draws
     * into goes into the buffer's shadow, where the frame is drawn, and
     * reaches the memory with the frame at the Flip's resolve. Under
     * latest wins (vsync off) the back buffer may still be on screen
     * until the take point, or be the start written and not taken yet:
     * a fill there showed as a black band until the frame's resolve (the
     * Driver demo clears its back buffer so every frame). */
    if (fill && dst.rec && (d->lpDDDestSurface->ddsCaps.dwCaps & DDSCAPS_BACKBUFFER) &&
        shadow_fill(dst.rec, rects, n, color)) {
        if (!(seq = submit())) return DDHAL_DRIVER_NOTHANDLED;
        dst.rec->last_seq = seq;
        n_fill++;
        d->ddRVal = DD_OK;
        return DDHAL_DRIVER_HANDLED;
    }
    primary = dst.primary || (!fill && src.primary);
    shows = !fill && !keyed && shows_frame(d, &dst, &src, rects, n);
    flip_wait_for((DWORD)d->lpDDDestSurface->lpGbl->fpVidMem, fill ? FW_FILL : FW_BLT);  /* not on what is still on screen */
    /* Direct3D render targets: the linear surfaces must hold what was drawn */
    if (!fill && src.rec) shadow_resolve(src.rec);
    if (dst.rec) shadow_resolve(dst.rec);
    if (primary) wait_gdi();
    if (!pb_space(PB(), PB_NV50_2D_OPERATION_WORDS + 2 * PB_NV50_2D_SURFACE_WORDS)) {
        give_up("no ring space");
        return DDHAL_DRIVER_NOTHANDLED;
    }
    if (!pb_space(PB(), PB_NV50_2D_COLOR_KEY_WORDS)) {
        give_up("no ring space");
        return DDHAL_DRIVER_NOTHANDLED;
    }
    /* The colour key is one of the per-pixel conditions only the _AND
     * operations apply (as in NVIDIA's earlier 2D classes). */
    {
        DWORD op = keyed ? NV50_2D_OPERATION_SRCCOPY_AND : NV50_2D_OPERATION_SRCCOPY;
        if (!st_valid || st_op != op) pb_nv50_2d_operation(PB(), op, 0);
        st_op = op;
    }
    set_surface(0, &dst);
    if (!fill) set_surface(1, &src);
    /* a fill sets no source: after anything that left the 2D state
     * unknown (blt_copy and the other copies set the source for their own
     * work) the cached source no longer says what the engine has, and the
     * next copy from a surface at the same address (a surface released and
     * made again lands there) skipped SURFACE_SRC and read the engine's
     * stale source: a render target's block-linear shadow, after a Direct3D
     * Lock's resolve (haltest mix, 2026-11-14) */
    else if (!st_valid) ZeroMemory(&st_surf[1], sizeof st_surf[1]);
    set_key(keyed, keyed ? key_format(src.bpp) : 0, key);
    st_valid = TRUE;
    for (i = 0; i < n; i++) {
        LONG l = rects[i].left, t = rects[i].top, r = rects[i].right, b = rects[i].bottom;
        if (l < 0) l = 0;
        if (t < 0) t = 0;
        if (r > (LONG)dst.w) r = dst.w;
        if (b > (LONG)dst.h) b = dst.h;
        if (l >= r || t >= b) continue;
        if (!pb_space(PB(), fill ? PB_NV50_2D_FILL_WORDS : PB_NV50_2D_BLIT_WORDS)) {
            give_up("no ring space");
            return DDHAL_DRIVER_NOTHANDLED;
        }
        if (fill) {
            pb_nv50_2d_fill(PB(), fmt_of(dst.bpp), color, l, t, r, b);
        } else if (stretch) {
            u64 du, dv;
            s64 ox, oy;
            stretch_axis(sb->left, sw, dw, l - db->left, &du, &ox);
            stretch_axis(sb->top, sh, dh, t - db->top, &dv, &oy);
            pb_nv50_2d_blit_scaled(PB(), l, t, r - l, b - t, (u32)(du >> 32), (u32)du, (u32)(dv >> 32), (u32)dv,
                                   (u32)((u64)ox >> 32), (u32)ox, (u32)((u64)oy >> 32), (u32)oy);
        } else {
            LONG sx = sb->left + (l - db->left), sy = sb->top + (t - db->top);
            if (sx < 0 || sy < 0 || sx + (r - l) > (LONG)src.w || sy + (b - t) > (LONG)src.h) continue;
            pb_nv50_2d_blit(PB(), l, t, r - l, b - t, sx, sy);
        }
    }
    if (shows) flip_blt_wait();         /* the copy alone is left to kick */
    if (!(seq = submit())) return DDHAL_DRIVER_NOTHANDLED;
    if (dst.rec) {
        dst.rec->last_seq = seq;
        dst.rec->cpu_written = TRUE;
        if (dst.rec->sh_handle) dst.rec->sh_lin_newer = TRUE;
    }
    if (!fill && src.rec) src.rec->last_seq = seq;
    if (fill) n_fill++;
    else n_blt++;
    if (primary || shows) chan_wait(seq, PW_BLT);
    if (shows) flip_blt_done();
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD GetBltStatus32_body(LPDDHAL_GETBLTSTATUSDATA d);
HAL_ENTRY(, GetBltStatus32, LPDDHAL_GETBLTSTATUSDATA, "GetBltStatus", 11, HAL_FAULT_DD)
static DWORD GetBltStatus32_in(LPDDHAL_GETBLTSTATUSDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("GetBltStatus", save);
    r = GetBltStatus32_body(d);
    hal_leave(save);
    return r;
}

static DWORD GetBltStatus32_body(LPDDHAL_GETBLTSTATUSDATA d)
{
    SURFREC *r = surf_of(d->lpDDSurface->lpGbl);
    if (d->dwFlags & DDGBS_CANBLT) d->ddRVal = DD_OK;  /* the ring takes more work at any time */
    else d->ddRVal = !r || chan_passed(r->last_seq) ? DD_OK : DDERR_WASSTILLDRAWING;
    if (d->ddRVal != DD_OK) PROF_COUNT(PK_BLTSTILL, 1);
    return DDHAL_DRIVER_HANDLED;
}
