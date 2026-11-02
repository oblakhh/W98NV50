/*
 * flip.c - nv50hal.dll's flips and vertical blank (hal32/README.md H3).
 *
 * In the VBE modes the head shows the picture that starts at the VGA
 * CRTC's start address; nv50core.vxd moves it (SCANOUT_BASE) and reports
 * where the head is in its frame (SCANOUT_STATUS). The display takes a
 * new start at the beginning of the next frame (line 0 of the counter,
 * where vertical sync starts, as VGA does), so a flip is written outside
 * the sync lines and counts as done once the line counter has wrapped
 * after the write. Measured: docs/hw/STATUS.md 2026-11-02.
 *
 * Flip chains live in the VBE window (surface.c): the front buffer at
 * offset 0, where GDI's screen is, the back buffers after it. No
 * FlipToGDISurface callback: with it the runtime skips Flip for the first
 * flip away from GDI's surface (docs/ddi/handoff.md); without it, it
 * gets back to GDI's surface with an ordinary Flip, and destroying the
 * chain puts offset 0 back on screen (flip_reset).
 */
#include "hal.h"

static DWORD flip_pending;      /* a start was written, the frame has not begun yet */
static DWORD flip_line;         /* line counter when it was written (or last seen) */
static DWORD flip_tick;
static DWORD flip_wline, flip_total, flip_frame_us;   /* at the write */
static LARGE_INTEGER flip_qpc, qpf;
static DWORD flip_old_cpu;      /* memory shown before the flip: not to be drawn on yet */
static DWORD scan_base;         /* the start we set last (VRAM offset) */
static DWORD n_flips;

static BOOL scan_status(struct nv50_scanout_status_out *st)
{
    return vxd_call(NV50_IOCTL_SCANOUT_STATUS, NULL, 0, st, sizeof *st) == 0 && st->total;
}

static BOOL in_vblank(const struct nv50_scanout_status_out *st)
{
    return st->line < st->active_first || st->line >= st->active_end;
}

static BOOL set_base(DWORD off)
{
    struct nv50_scanout_base_in in;
    DWORD e;
    in.vram_offset = off;
    in.wait_vblank = 0;
    if ((e = vxd_call(NV50_IOCTL_SCANOUT_BASE, &in, sizeof in, NULL, 0)) != 0) {
        hal_log("SCANOUT_BASE %lx: error %lu", off, e);
        return FALSE;
    }
    scan_base = off;
    return TRUE;
}

/* Has the display taken the last flip? The line counter wraps when the
 * next frame begins. A caller may poll less than once a frame and miss
 * the wrap, so the time since the write counts too: the frame in which
 * the start was written ends (total - write line) lines later. Timed with
 * QueryPerformanceCounter: GetTickCount moves in steps of several ms on
 * Win98, and a 20 ms limit on it let flips count as done after ~15 ms,
 * inside a 16.7 ms frame (ddtest: 78 "flips" a second at 60 Hz). */
BOOL flip_done(void)
{
    struct nv50_scanout_status_out st;
    LARGE_INTEGER now;
    if (!flip_pending) return TRUE;
    if (!scan_status(&st) || st.line < flip_line) {
        flip_pending = 0;
        return TRUE;
    }
    QueryPerformanceCounter(&now);
    if (qpf.QuadPart && flip_total) {
        __int64 us = (now.QuadPart - flip_qpc.QuadPart) * 1000000 / qpf.QuadPart;
        __int64 left = (flip_frame_us ? (__int64)(flip_total - flip_wline) * flip_frame_us / flip_total : 50000) + 300;
        if (us >= left || us > 100000) {
            flip_pending = 0;
            return TRUE;
        }
    } else if (GetTickCount() - flip_tick > 50) {
        flip_pending = 0;
        return TRUE;
    }
    flip_line = st.line;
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
}

DWORD WINAPI Flip32(LPDDHAL_FLIPDATA d)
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
        d->ddRVal = DDERR_WASSTILLDRAWING;      /* DirectDraw tries again with DDFLIP_WAIT */
        return DDHAL_DRIVER_HANDLED;
    }
    chan_wait(targ->last_seq);                  /* the new picture is finished */
    ZeroMemory(&st, sizeof st);
    t0 = GetTickCount();
    while (scan_status(&st) && st.line < st.sync_end && GetTickCount() - t0 < 5)
        ;                                       /* not while the display takes the start */
    if (!set_base(targ->win_off)) {
        d->ddRVal = DDERR_GENERIC;
        return DDHAL_DRIVER_HANDLED;
    }
    {
        struct nv50_scanout_status_out rb;
        scan_status(&rb);
        if (rb.base != targ->win_off)
            hal_log("Flip #%lu to %lx (from %lx, %lu buffers) at line %lu: the start reads %lx", ++n_flips,
                    targ->win_off, curr ? curr->win_off : 0xFFFFFFFF, blk->halFlipChain, st.line, rb.base);
    }
    flip_pending = 1;
    flip_line = st.line;
    flip_wline = st.line;
    flip_total = st.total;
    flip_frame_us = st.frame_us;
    flip_tick = GetTickCount();
    if (!qpf.QuadPart) QueryPerformanceFrequency(&qpf);
    QueryPerformanceCounter(&flip_qpc);
    flip_old_cpu = curr ? curr->cpu : 0;
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

DWORD WINAPI GetFlipStatus32(LPDDHAL_GETFLIPSTATUSDATA d)
{
    d->ddRVal = flip_done() ? DD_OK : DDERR_WASSTILLDRAWING;
    return DDHAL_DRIVER_HANDLED;
}

DWORD WINAPI WaitForVerticalBlank32(LPDDHAL_WAITFORVERTICALBLANKDATA d)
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

DWORD WINAPI GetScanLine32(LPDDHAL_GETSCANLINEDATA d)
{
    struct nv50_scanout_status_out st;
    if (!scan_status(&st)) return DDHAL_DRIVER_NOTHANDLED;
    if (in_vblank(&st)) {
        d->ddRVal = DDERR_VERTICALBLANKINPROGRESS;
    } else {
        d->dwScanLine = st.line - st.active_first;
        d->ddRVal = DD_OK;
    }
    return DDHAL_DRIVER_HANDLED;
}

