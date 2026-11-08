/*
 * flip.c - nv50hal.dll's flips and vertical blank (hal32/README.md H3).
 *
 * In the VBE modes the head shows the picture that starts at the VGA
 * CRTC's start address; nv50core.vxd moves it (SCANOUT_BASE) and reports
 * where the head is in its frame (SCANOUT_STATUS). The display takes a
 * new start when the line counter (0 = vertical sync) reaches take_line,
 * the picture's height: 33 lines before the blank in both 640x480 and
 * 1024x768, since it fetches a frame ahead of showing it (measured with
 * webcam video, docs/hw/STATUS.md 2026-11-02). A flip counts as done once
 * the counter has passed take_line after the write: in the same frame if
 * it was written before, else in the next. The first version took line 0
 * for the take point; flips written in the last 33 visible lines or the
 * blank then counted done a frame early, and Donuts, which flips at any
 * line, drew 63 frames a second at 60 Hz, dropping some.
 *
 * Flip chains live in the VBE window (surface.c): the front buffer at
 * offset 0, where GDI's screen is, the back buffers after it. No
 * FlipToGDISurface callback: with it the runtime skips Flip for the first
 * flip away from GDI's surface (docs/ddi/handoff.md); without it, it
 * gets back to GDI's surface with an ordinary Flip, and destroying the
 * chain puts offset 0 back on screen (flip_reset).
 */
#include "hal.h"

static DWORD flip_pending;      /* a start was written, the display has not taken it yet */
static DWORD flip_line;         /* line counter when it was written (or last seen) */
static DWORD flip_wraps;        /* counter wraps seen since the write */
static DWORD flip_tick;
static DWORD flip_wline, flip_total, flip_frame_us, flip_take;   /* at the write */
static LARGE_INTEGER flip_qpc, qpf;
static DWORD flip_old_cpu;      /* memory shown before the flip: not to be drawn on yet */
static DWORD scan_base;         /* the start we set last (VRAM offset) */
static DWORD n_flips;

/* Statistics per chain, logged every 600 flips for the first reports:
 * how flips end (H5: Donuts showed 64 frames a second at 60 Hz). */
static struct {
    DWORD writes, still, by_line, timed, limit, nostatus, reports, late_max, crossed;
    LARGE_INTEGER t0;
} fs;

static BOOL scan_status(struct nv50_scanout_status_out *st)
{
    return vxd_call(NV50_IOCTL_SCANOUT_STATUS, NULL, 0, st, sizeof *st) == 0 && st->total;
}

static BOOL in_vblank(const struct nv50_scanout_status_out *st)
{
    return st->line < st->active_first || st->line >= st->active_end;
}

/* `off` is a chain offset in the window; the VxD takes VRAM offsets, and
 * the window starts at the framebuffer's base (API 5: blk->fbOffset, 1 MiB
 * native, 0 VBE; nv50.drv rewrites it at every mode set). */
static BOOL set_base(DWORD off)
{
    struct nv50_scanout_base_in in;
    DWORD e;
    in.vram_offset = blk->fbOffset + off;
    in.wait_vblank = 0;
    if ((e = vxd_call(NV50_IOCTL_SCANOUT_BASE, &in, sizeof in, NULL, 0)) != 0) {
        hal_log("SCANOUT_BASE %lx (framebuffer at %lx + %lx): error %lu", in.vram_offset, blk->fbOffset, off, e);
        return FALSE;
    }
    scan_base = off;
    return TRUE;
}

/* Lines from the write to the take point. */
static DWORD lines_to_take(void)
{
    return flip_wline < flip_take ? flip_take - flip_wline : flip_total - flip_wline + flip_take;
}

/* Has the display taken the last flip? Seen on the counter: it passed
 * take_line after the write (a wrap counts as passing it when the write
 * came before take_line). The counter is the display's own clock and
 * decides whenever the caller polls at least once a frame (DDFLIP_WAIT,
 * flip_wait_for). A caller that polls less often can miss both the wrap
 * and the take, so time decides too, but only with a frame to spare:
 * the guest's clocks are not the display's. Under Donuts' load the
 * guest's QueryPerformanceCounter ran 4 % slow against the host and, by
 * the flips it let through, ahead of the display at times (lost timer
 * ticks replayed in a VM): with the time limit at exactly the take,
 * 2 % of Donuts' flips counted done before it (61.2 a second by the
 * host's clock at 59.96 Hz, docs/hw/STATUS.md 2026-11-02). GetTickCount
 * is too coarse for this on Win98 (78 "flips" a second with it). */
BOOL flip_done(void)
{
    struct nv50_scanout_status_out st;
    LARGE_INTEGER now;
    if (!flip_pending) return TRUE;
    if (!scan_status(&st)) {
        fs.nostatus++;
        flip_pending = 0;
        return TRUE;
    }
    if (st.line < flip_line) flip_wraps++;
    flip_line = st.line;
    if (flip_wline < flip_take ? (flip_wraps || st.line >= flip_take)
                               : (flip_wraps >= 2 || (flip_wraps && st.line >= flip_take))) {
        fs.by_line++;
        flip_pending = 0;
        return TRUE;
    }
    QueryPerformanceCounter(&now);
    if (qpf.QuadPart && flip_total) {
        __int64 us = (now.QuadPart - flip_qpc.QuadPart) * 1000000 / qpf.QuadPart;
        __int64 left = flip_frame_us ? (__int64)lines_to_take() * flip_frame_us / flip_total + flip_frame_us : 50000;
        if (us >= left || us > 100000) {
            if (us >= left) fs.timed++;
            else fs.limit++;
            flip_pending = 0;
            return TRUE;
        }
    } else if (GetTickCount() - flip_tick > 50) {
        fs.limit++;
        flip_pending = 0;
        return TRUE;
    }
    return FALSE;
}

/* Before the CPU or the GPU draws on memory that may still be on screen. */
void flip_wait_for(DWORD cpu)
{
    DWORD t0 = GetTickCount();
    if (!flip_pending || cpu != flip_old_cpu) return;
    while (!flip_done() && GetTickCount() - t0 < 100)
        ;
}

/* GDI's screen back on display (the chain destroyed). */
void flip_reset(void)
{
    if (scan_base) set_base(0);
    flip_pending = 0;
}

static DWORD n_calls;            /* callbacks logged for the current chain */

void flip_new_chain(void)
{
    n_flips = 0;
    n_calls = 0;
    ZeroMemory(&fs, sizeof fs);
}

static void flip_stats(void)
{
    LARGE_INTEGER now;
    __int64 us;
    if (!qpf.QuadPart) return;
    QueryPerformanceCounter(&now);
    if (fs.writes == 1) fs.t0 = now;
    if (fs.writes % 600 != 1 || fs.writes == 1 || fs.reports >= 6) return;
    us = (now.QuadPart - fs.t0.QuadPart) * 1000000 / qpf.QuadPart;
    fs.reports++;
    hal_log("flips: 600 in %lu ms (%lu.%lu a second); WASSTILLDRAWING %lu; seen taken on the counter %lu, by time "
            "%lu, by the 100 ms limit %lu, status failed %lu; a write took up to %lu lines, %lu may have crossed the "
            "take point",
            (DWORD)(us / 1000), (DWORD)(600000000 / us), (DWORD)(600000000 % us * 10 / us), fs.still, fs.by_line,
            fs.timed, fs.limit, fs.nostatus, fs.late_max, fs.crossed);
    fs.t0 = now;
    fs.still = fs.by_line = fs.timed = fs.limit = fs.nostatus = fs.late_max = fs.crossed = 0;
}

static DWORD Flip32_body(LPDDHAL_FLIPDATA d);
DWORD WINAPI Flip32(LPDDHAL_FLIPDATA d)
{
    DWORD save[2], r;
    hal_enter("Flip", save);
    r = Flip32_body(d);
    hal_leave(save);
    return r;
}

static DWORD Flip32_body(LPDDHAL_FLIPDATA d)
{
    struct nv50_scanout_status_out st;
    SURFREC *targ = surf_of(d->lpSurfTarg->lpGbl), *curr = surf_of(d->lpSurfCurr->lpGbl);
    DWORD t0;
    if (++n_calls <= 2)
        hal_log("Flip call %lu of this chain: flags %08lx, to %lx, from %lx, a flip pending: %lu", n_calls, d->dwFlags,
                targ ? targ->win_off : 0xFFFFFFFF, curr ? curr->win_off : 0xFFFFFFFF, flip_pending);
    if (!targ || !targ->window) {
        hal_log("Flip to a surface outside the VBE window (%08lx)", (DWORD)d->lpSurfTarg->lpGbl->fpVidMem);
        d->ddRVal = DDERR_GENERIC;
        return DDHAL_DRIVER_HANDLED;
    }
    if (!flip_done()) {
        fs.still++;
        d->ddRVal = DDERR_WASSTILLDRAWING;      /* DirectDraw tries again with DDFLIP_WAIT */
        return DDHAL_DRIVER_HANDLED;
    }
    shadow_resolve(targ);                       /* Direct3D: what was drawn into the shadow */
    chan_wait(targ->last_seq);                  /* the new picture is finished */
    ZeroMemory(&st, sizeof st);
    t0 = GetTickCount();
    /* Not in the 8 lines before the take point: CR35 and CR0C/CR0D are two
     * writes, and the bookkeeping needs to know which side of the take
     * point the write lands. A write took up to 7 lines in Donuts (an
     * interrupt or a task switch in the VxD call); one that may have
     * crossed the take point counts as landed after it (below). */
    while (scan_status(&st) && st.take_line && st.line + 8 >= st.take_line && st.line <= st.take_line &&
           GetTickCount() - t0 < 5)
        ;
    if (!set_base(targ->win_off)) {
        d->ddRVal = DDERR_GENERIC;
        return DDHAL_DRIVER_HANDLED;
    }
    flip_total = st.total;
    flip_frame_us = st.frame_us;
    flip_take = st.take_line ? st.take_line : st.active_end;
    {
        struct nv50_scanout_status_out rb;
        DWORD late;
        BOOL wrapped;
        if (!scan_status(&rb)) rb = st;
        if (rb.base != blk->fbOffset + targ->win_off)
            hal_log("Flip #%lu to %lx (from %lx, %lu buffers, framebuffer at %lx) at line %lu: the start reads %lx", ++n_flips,
                    targ->win_off, curr ? curr->win_off : 0xFFFFFFFF, blk->halFlipChain, blk->fbOffset, st.line, rb.base);
        wrapped = rb.line < st.line;
        late = wrapped ? rb.line + st.total - st.line : rb.line - st.line;
        if (late > fs.late_max) fs.late_max = late;
        /* The write landed between the two reads. If the take point lies
         * between them too, count from the second read: at worst the flip
         * then waits a frame more than it needs, never a frame too little. */
        if (st.line < flip_take && (wrapped || rb.line >= flip_take)) {
            flip_wline = rb.line;
            flip_wraps = 0;
            fs.crossed++;
        } else {
            flip_wline = st.line;
            flip_wraps = wrapped ? 1 : 0;
        }
        flip_line = rb.line;
    }
    flip_pending = 1;
    flip_tick = GetTickCount();
    if (!qpf.QuadPart) QueryPerformanceFrequency(&qpf);
    QueryPerformanceCounter(&flip_qpc);
    flip_old_cpu = curr ? curr->cpu : 0;
    fs.writes++;
    flip_stats();
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD GetFlipStatus32_body(LPDDHAL_GETFLIPSTATUSDATA d);
DWORD WINAPI GetFlipStatus32(LPDDHAL_GETFLIPSTATUSDATA d)
{
    DWORD save[2], r;
    hal_enter("GetFlipStatus", save);
    r = GetFlipStatus32_body(d);
    hal_leave(save);
    return r;
}

static DWORD GetFlipStatus32_body(LPDDHAL_GETFLIPSTATUSDATA d)
{
    d->ddRVal = flip_done() ? DD_OK : DDERR_WASSTILLDRAWING;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD WaitForVerticalBlank32_body(LPDDHAL_WAITFORVERTICALBLANKDATA d);
DWORD WINAPI WaitForVerticalBlank32(LPDDHAL_WAITFORVERTICALBLANKDATA d)
{
    DWORD save[2], r;
    hal_enter("WaitForVerticalBlank", save);
    r = WaitForVerticalBlank32_body(d);
    hal_leave(save);
    return r;
}

static DWORD WaitForVerticalBlank32_body(LPDDHAL_WAITFORVERTICALBLANKDATA d)
{
    struct nv50_scanout_status_out st;
    DWORD t0 = GetTickCount();
    if (!scan_status(&st)) return DDHAL_DRIVER_NOTHANDLED;
    switch (d->dwFlags) {
    case DDWAITVB_I_TESTVB:
        d->bIsInVB = in_vblank(&st);
        break;
    case DDWAITVB_BLOCKBEGIN:                   /* the start of the next vertical blank */
        while (in_vblank(&st) && GetTickCount() - t0 < 100 && scan_status(&st))
            ;
        while (!in_vblank(&st) && GetTickCount() - t0 < 100 && scan_status(&st))
            ;
        break;
    case DDWAITVB_BLOCKEND:                     /* the end of the next (or current) one */
        while (!in_vblank(&st) && GetTickCount() - t0 < 100 && scan_status(&st))
            ;
        while (in_vblank(&st) && GetTickCount() - t0 < 100 && scan_status(&st))
            ;
        break;
    default:
        return DDHAL_DRIVER_NOTHANDLED;
    }
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD GetScanLine32_body(LPDDHAL_GETSCANLINEDATA d);
DWORD WINAPI GetScanLine32(LPDDHAL_GETSCANLINEDATA d)
{
    DWORD save[2], r;
    hal_enter("GetScanLine", save);
    r = GetScanLine32_body(d);
    hal_leave(save);
    return r;
}

/* In a native mode the raster is the sink's (1125 lines at 1080p) and the
 * desktop is scaled onto pic_lines of it from pic_first (API 4): the line
 * reported is the desktop's, so a 1024x768 application never sees a line
 * above 767. The VBE path reports pic = active = the mode's lines. */
static DWORD GetScanLine32_body(LPDDHAL_GETSCANLINEDATA d)
{
    struct nv50_scanout_status_out st;
    if (!scan_status(&st)) return DDHAL_DRIVER_NOTHANDLED;
    if (in_vblank(&st)) {
        d->ddRVal = DDERR_VERTICALBLANKINPROGRESS;
    } else {
        DWORD line = st.line - st.active_first;
        if (st.pic_lines && st.src_lines) {
            line = st.line < st.pic_first ? 0 : (st.line - st.pic_first) * st.src_lines / st.pic_lines;
            if (line >= st.src_lines) line = st.src_lines - 1;
        }
        d->dwScanLine = line;
        d->ddRVal = DD_OK;
    }
    return DDHAL_DRIVER_HANDLED;
}

