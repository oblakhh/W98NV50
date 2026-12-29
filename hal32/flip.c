/* SPDX-License-Identifier: MIT */
/*
 * flip.c - nv50hal.dll's flips and vertical blank (hal32/design.md section 7).
 *
 * In the VBE modes the head shows the picture that starts at the VGA
 * CRTC's start address; nv50core.vxd moves it (SCANOUT_BASE) and reports
 * where the head is in its frame (SCANOUT_STATUS). The display takes a
 * new start when the line counter (0 = vertical sync) reaches take_line,
 * the picture's height: 33 lines before the blank in both 640x480 and
 * 1024x768, since it fetches a frame ahead of showing it (measured with
 * webcam video, docs/history/hardware-2026-12-13.md 2026-11-02). A flip counts as done once
 * the counter has passed take_line after the write: in the same frame if
 * it was written before, else in the next. The first version took line 0
 * for the take point; flips written in the last 33 visible lines or the
 * blank then counted done a frame early, and Donuts, which flips at any
 * line, drew 63 frames a second at 60 Hz, dropping some.
 *
 * Two screens (the display policy, API 9): with the second screen on,
 * the VxD writes each start to both display heads in one UPDATE
 * (SCANOUT_BASE); SCANOUT_STATUS and with it every take point, vsync,
 * GetScanLine and the frame limit here follow head 0, the primary screen.
 * Such an UPDATE completes after the later of the two heads' vertical
 * blanks (docs/history/hardware-2026-12-13.md 2026-11-08, the display policy): nothing here
 * waits on it, the secondary shows each start at its own next blank.
 *
 * Flip chains live in the VBE window (surface.c): the front buffer at
 * offset 0, where GDI's screen is, the back buffers after it. No
 * FlipToGDISurface callback: with it the runtime skips Flip for the first
 * flip away from GDI's surface (docs/ddi/runtime.md section 2); without it, it
 * gets back to GDI's surface with an ordinary Flip, and destroying the
 * chain puts offset 0 back on screen (flip_reset).
 *
 * Vsync and the frame limit (docs/history/plans/drivertab-plan.md T3). The
 * display takes a start only at its take point, so a flip cannot tear; what
 * the settings (api.h struct nv50_settings, read from the VxD: hal_settings)
 * and the application's flags change is how often a start is written and
 * whether the application is held for it. core/settings.c nv50_flip_rule turns
 * them into a rule per Flip:
 *   takes   the take points between two starts written: a Flip is
 *           answered DDERR_WASSTILLDRAWING until the last start has been
 *           taken that often (DirectDraw's DDFLIP_WAIT loop tries again),
 *           so the chain runs at refresh / takes; 1 is the flip as before
 *           T3, more is DDFLIP_INTERVALn or a frame limit that is a whole
 *           number of refreshes while flips wait for the display (30 fps
 *           at 60 Hz: every 2nd, paced on the display, no jitter)
 *   latest  vsync off: a Flip is not held for the display. If the
 *           display has not taken the last start yet, the new target
 *           waits in flip_queued and replaces any older one there (it is
 *           never shown: "skipped"); it is written once that start has
 *           been taken, by the next Flip or the first HAL call after the
 *           take (hal_enter -> flip_poll). One start per frame reaches the
 *           display, so neither the VBE path's two-register CRTC write
 *           nor the native core channel's UPDATE is repeated within a
 *           frame.
 *   nowait  vsync off: Lock and Blt on the buffer still on screen do not
 *           wait for it to leave (they draw into it: the tearing vsync off
 *           has always meant), GetFlipStatus(ISFLIPDONE) answers done.
 *   min_us  the frame limit (settings fps_max, 15..200 fps; 2026-11-10)
 *           kept by time: a Flip sooner than 1e6 / fps_max us after the
 *           last one let through is held (WASSTILLDRAWING, counted with
 *           the frame limit's in `limited`), GetFlipStatus(CANFLIP)
 *           answers WASSTILLDRAWING until then. With vsync off (latest
 *           wins stays for the take) and with a wait whose refreshes the
 *           limit does not divide (45 at 60 Hz). Counted from the Flips
 *           let through, not from the starts written: under latest wins
 *           at most one start a refresh is written anyway, so a cap above
 *           the refresh (120 at 60 Hz: what a simple game renders, not
 *           what is shown) can only be kept on the Flips; with a wait the
 *           two are the same. QueryPerformanceCounter, the guest's clock:
 *           under load it ran a few per cent off the display's (below),
 *           the cap is as exact as that.
 * The take points are counted on the line counter for as long as up to
 * NV50_FLIP_TAKES_MAX of them matter (flip_takes); a caller that polls less
 * than once a frame is covered by the time since the write, with a frame
 * to spare. Only one start is ever pending: a third buffer does not queue
 * a second flip (no true triple buffering).
 *
 * Running ahead (since 2026-11-09). A start is written by the CPU, so
 * it must wait for the new picture's GPU work, and until then Flip
 * waited for it: the whole frame, CPU idle. Now, under the latest-wins
 * rule only, a Direct3D frame (a target with a render target shadow,
 * whose picture the resolve just queued) whose rule lets it be written
 * but whose GPU work is not done waits in flip_queued with flip_ready
 * set. The first HAL entry that finds the work done writes it
 * (flip_poll; the runtimes batch a frame's draws, so that is often the
 * next frame's first DrawPrimitives2), at the latest the next Flip,
 * which first waits for it (flip_settle) and only then looks at its own
 * target: the CPU is one frame ahead at most, and no frame is dropped
 * for the GPU's sake. Until it is written the flip counts as not done
 * (GetFlipStatus, and a Lock or Blt of the memory still on screen
 * writes it first; with run-ahead limited to vsync off neither changes
 * an answer today, they keep the state machine whole if the limit
 * goes). Not under vsync or a limit counted in refreshes: the frame is held for the
 * display there anyway, those rules never left a start to a later call,
 * and a resolve from the back buffer (Blt or TEXBLT source, no
 * flip_wait_for) would land on screen for as long as the held start
 * waits. Not for DirectDraw-only flips (no shadow; ddtest flips and
 * sleeps for the camera). A program that flips and then stops calling
 * the HAL shows its last frame only at its next call, as the
 * latest-wins queue already did.
 *
 * Running ahead, bounded (since 2026-11-09 evening; 2026-11-10: the
 * stutter gone, 3DMark2001 unchanged). Without the bound, under latest
 * wins a Flip returns without touching the GPU whenever the display has
 * not taken the last start yet (the target waits in flip_queued) or the
 * target is the start on screen (its picture lands there in place,
 * "same"): with two buffers that is every Flip between two take points,
 * and nothing holds the CPU to the GPU. In a GPU-bound scene
 * (3DMark2001's fill-rate tests: a few draws a frame, the GPU 10 ms
 * behind each) the CPU submits as many frames inside one refresh as the
 * pushbuffer takes (256 KB, tens to hundreds of frames; the vertex
 * ring's 4 MB segments hold thousands), each queued target superseded
 * before its work is done. The first Flip after the take then waits for
 * the GPU to get through the whole burst (flip_write's chan_wait,
 * hundreds of ms), and on screen the animation freezes (every frame of
 * the burst carries nearly the same clock) and jumps: the 4-8 starts a
 * second of OPENPOINTS, and alike with Flip waiting for its own work as
 * before the run-ahead (the wait moves into the same Flip). So every
 * Direct3D Flip under latest wins waits for the GPU work of the Flip
 * FLIP_LEAD flips before it (flip_lead, nv50_flip_lead): the CPU is at
 * most FLIP_LEAD frames ahead, the GPU always has a frame queued, every
 * wait is at most that long, and the queued target's work is done by
 * the time the display has taken the start before it, so one start a
 * take point reaches the display. The profile shows the waits as
 * `flip_lead`; the flip log counts them.
 *
 * Frames shown by Blt (flip_blt_wait). A full-screen program may copy
 * each frame onto the memory on show instead of flipping (Half-Life's
 * Direct3D renderer). With vsync "on" blt.c finds these Blts
 * (shows_frame), and their copy is kicked with the raster outside the
 * picture, `takes` refreshes after the last one's blank, or not before
 * min_us have passed: the rule of a Flip without flags. nv50gl.dll's swap
 * does the same (gl32/icd.c win_blank, gl/design.md section 6).
 */
#define FLIP_LEAD 2
#include "hal.h"
#include "settings.h"

#define FLIP_TAKES_MAX      NV50_FLIP_TAKES_MAX /* take points counted after a write */
#define FLIP_INTERVAL_MASK  (DDFLIP_INTERVAL2 | DDFLIP_INTERVAL3 | DDFLIP_INTERVAL4)   /* bits 24-26: n */

static DWORD flip_pending;      /* a start was written and its take points are still counted */
static DWORD flip_taken;        /* take points seen since it was written (up to FLIP_TAKES_MAX) */
static DWORD flip_line;         /* line counter when it was written (or last seen) */
static DWORD flip_wraps;        /* counter wraps seen since the write */
static DWORD flip_tick;
static DWORD flip_wline, flip_total, flip_frame_us, flip_take;   /* at the write */
static LARGE_INTEGER flip_qpc, qpf;
static DWORD flip_refresh_us;   /* the display's frame time (SCANOUT_STATUS), 0 unknown: for the frame limit's rule */
static LARGE_INTEGER flip_ok_qpc;   /* the frame limit by time: when the last Flip under it was let through */
static DWORD flip_old_cpu;      /* memory shown before the flip: not to be drawn on yet */
static DWORD scan_base;         /* the start we set last (offset in the window) */
static DWORD n_flips;
static struct nv50_flip_rule flip_rule_now;    /* the last Flip's rule (the chain's default before one) */
static u32 flip_vsync, flip_fps;               /* the settings it came from, for the log: DDHELP may end a chain */
static SURFREC *flip_queued;    /* latest wins: the target to write once the pending start is taken */
static BOOL flip_ready;         /* flip_queued's rule let it be written: only its GPU work holds it (run ahead) */
static u32 flip_lead_hist[FLIP_LEAD], flip_lead_pos;    /* the fences of the last FLIP_LEAD Direct3D flips (flip_lead) */

/* Statistics per chain, logged every 600 flips for the first reports and
 * once when the chain goes: how flips end (H5: Donuts showed 64 frames a
 * second at 60 Hz) and what the vsync / frame-limit rule did (T3). */
static struct {
    DWORD flips, writes, still, limited, queued, skipped, same, by_line, timed, limit, nostatus, reports, late_max, crossed;
    DWORD ahead;                /* run ahead: written after Flip returned, once the GPU was done */
    DWORD lead;                 /* Flips that waited for the GPU work of FLIP_LEAD flips back (flip_lead) */
    DWORD shown[3];             /* nowait: Blts, fills and Locks onto memory on screen or about to be (FW_*) */
    LARGE_INTEGER t0;
} fs;
static struct {
    DWORD flips, writes, still, limited, skipped;
    DWORD shown[3];
    LARGE_INTEGER first, last;
} ft;                           /* the whole chain */

static BOOL scan_status(struct nv50_scanout_status_out *st)
{
    return vxd_call(NV50_IOCTL_SCANOUT_STATUS, NULL, 0, st, sizeof *st) == 0 && st->total;
}

static BOOL in_vblank(const struct nv50_scanout_status_out *st)
{
    return st->line < st->active_first || st->line >= st->active_end;
}

static const char *vsync_name(DWORD v)
{
    return v == NV50_VSYNC_ON ? "on" : v == NV50_VSYNC_OFF ? "off" : "application";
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

/* How often has the display taken a start since the last write: on the
 * counter, it passed take_line after the write (a wrap counts as passing
 * it when the write came before take_line; core/settings.c
 * nv50_flip_takes_line). The counter is the display's own clock and
 * decides whenever the caller polls at least once a frame (DDFLIP_WAIT,
 * flip_wait_for). A caller that polls less often can miss both the wrap
 * and the take, so time decides too, but only with a frame to spare:
 * the guest's clocks are not the display's. Under Donuts' load the
 * guest's QueryPerformanceCounter ran 4 % slow against the host and, by
 * the flips it let through, ahead of the display at times (lost timer
 * ticks replayed in a VM): with the time limit at exactly the take,
 * 2 % of Donuts' flips counted done before it (61.2 a second by the
 * host's clock at 59.96 Hz, docs/history/hardware-2026-12-13.md 2026-11-02). GetTickCount
 * is too coarse for this on Win98 (78 "flips" a second with it). Whatever
 * the frame time says, 100 ms count as a take. Counted up to
 * FLIP_TAKES_MAX, after that the start is no longer followed. */
static DWORD flip_takes(void)
{
    struct nv50_scanout_status_out st;
    LARGE_INTEGER now;
    DWORD by_line, by_time = 0, by_limit, t;
    if (!flip_pending) return FLIP_TAKES_MAX;
    if (!scan_status(&st)) {
        fs.nostatus++;
        flip_pending = 0;
        flip_taken = FLIP_TAKES_MAX;
        return FLIP_TAKES_MAX;
    }
    if (st.line < flip_line) flip_wraps++;
    flip_line = st.line;
    by_line = nv50_flip_takes_line(flip_wline, flip_take, flip_wraps, st.line);
    if (qpf.QuadPart && flip_total) {
        __int64 us;
        QueryPerformanceCounter(&now);
        us = (now.QuadPart - flip_qpc.QuadPart) * 1000000 / qpf.QuadPart;
        if (us < 0) us = 0;
        if (us > 10000000) us = 10000000;
        by_time = nv50_flip_takes_time((u32)us, lines_to_take(), flip_total, flip_frame_us);
        by_limit = (DWORD)(us / 100000);
    } else {
        by_limit = (GetTickCount() - flip_tick) / 50;
    }
    t = by_line > by_time ? by_line : by_time;
    if (by_limit > t) t = by_limit;
    if (!flip_taken && t) {             /* the first take: how it was seen */
        if (by_line) fs.by_line++;
        else if (by_time) fs.timed++;
        else fs.limit++;
    }
    if (t > flip_taken) flip_taken = t;
    if (flip_taken >= FLIP_TAKES_MAX) {
        flip_taken = FLIP_TAKES_MAX;
        flip_pending = 0;
    }
    return flip_taken;
}

/* Write the start of `targ` (its GPU work finished first), not in the 8
 * lines before the take point, and follow it from there. */
static BOOL flip_write(SURFREC *targ)
{
    struct nv50_scanout_status_out st;
    DWORD t0, from = scan_base;
    BOOL line_wait = FALSE;
    chan_wait(targ->last_seq, PW_FLIP_GPU);     /* the new picture is finished */
    ZeroMemory(&st, sizeof st);
    t0 = GetTickCount();
    /* Not in the 8 lines before the take point: CR35 and CR0C/CR0D are two
     * writes, and the bookkeeping needs to know which side of the take
     * point the write lands. A write took up to 7 lines in Donuts (an
     * interrupt or a task switch in the VxD call); one that may have
     * crossed the take point counts as landed after it (below). */
    while (scan_status(&st) && st.take_line && st.line + 8 >= st.take_line && st.line <= st.take_line &&
           GetTickCount() - t0 < 5)
        if (!line_wait) {
            line_wait = TRUE;
            PROF_WAIT_BEGIN(PW_FLIP_LINE);
        }
    if (line_wait) PROF_WAIT_END(PW_FLIP_LINE);
    else PROF_WAIT_CHECK(PW_FLIP_LINE);
    if (!set_base(targ->win_off)) return FALSE;
    flip_total = st.total;
    flip_frame_us = st.frame_us;
    if (st.frame_us) flip_refresh_us = st.frame_us;
    flip_take = st.take_line ? st.take_line : st.active_end;
    {
        struct nv50_scanout_status_out rb;
        DWORD late;
        BOOL wrapped;
        if (!scan_status(&rb)) rb = st;
        if (rb.base != blk->fbOffset + targ->win_off)
            hal_log("Flip #%lu to %lx (from %lx, %lu buffers, framebuffer at %lx) at line %lu: the start reads %lx", ++n_flips,
                    targ->win_off, from, blk->halFlipChain, blk->fbOffset, st.line, rb.base);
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
    flip_taken = 0;
    flip_tick = GetTickCount();
    if (!qpf.QuadPart) QueryPerformanceFrequency(&qpf);
    QueryPerformanceCounter(&flip_qpc);
    flip_old_cpu = blk->fbFlat + from;          /* what was on screen until this start is taken */
    fs.writes++;
    ft.writes++;
    return TRUE;
}

/* a target whose picture is still being drawn may wait for it after
 * Flip returned (run ahead, above): a Direct3D frame under the
 * latest-wins rule (vsync off; a frame limit by time too), the rule whose queue
 * already leaves a start to a later HAL call; under vsync or a frame
 * limit in refreshes Flip waits as before */
static BOOL run_ahead(const SURFREC *t)
{
    return flip_rule_now.latest && t->sh_handle && !chan_passed(t->last_seq);
}

/* The bound on running ahead (above): a Direct3D Flip under latest wins
 * waits for the GPU work of the Flip FLIP_LEAD flips before it, whatever
 * the rule then does with its own target. `seq` is this target's fence
 * (its resolve just queued). Without it the CPU ran as far ahead as the
 * pushbuffer let it (until 2026-11-09 evening). */
static void flip_lead(const SURFREC *t)
{
    DWORD seq;
    if (!flip_rule_now.latest || !t->sh_handle) return;
    seq = nv50_flip_lead(flip_lead_hist, FLIP_LEAD, &flip_lead_pos, t->last_seq);
    if (!seq || chan_passed(seq)) {
        PROF_WAIT_CHECK(PW_FLIP_LEAD);
        return;
    }
    fs.lead++;
    chan_wait(seq, PW_FLIP_LEAD);
}

/* the target run ahead left: written now, its GPU work waited for first
 * (flip_write) */
static void flip_settle(void)
{
    SURFREC *q = flip_queued;
    flip_queued = NULL;
    flip_ready = FALSE;
    if (!q || !q->window || q->win_off == scan_base) return;   /* the chain went, or it is the start written */
    if (flip_write(q)) fs.ahead++;
}

/* Latest wins: the queued target, once the display has taken the start
 * before it. hal_enter calls this at every outermost HAL entry (but
 * Flip's, HAL_E_NOPOLL, which writes the newer target itself), so the last flip of a burst reaches
 * the screen at the first HAL call after the take point. Run ahead: a
 * target only its GPU work holds, once that is done (no waiting here). */
void flip_poll(void)
{
    SURFREC *q = flip_queued;
    if (!q) return;
    if (flip_ready) {
        if (q->window && !chan_passed(q->last_seq)) return;
        flip_settle();
        return;
    }
    if (flip_takes() < 1) return;
    if (q->window && run_ahead(q)) {            /* taken: now only its picture holds it */
        flip_ready = TRUE;
        return;
    }
    flip_queued = NULL;
    if (!q->window) return;                     /* the chain went meanwhile */
    if (q->win_off == scan_base) return;        /* it is the start written already */
    flip_write(q);
}

static DWORD n_shown;           /* flip_wait_for's on-screen writes logged for the current chain */

/* Before the CPU or the GPU draws on memory that may still be on screen. */
void flip_wait_for(DWORD cpu, DWORD what)
{
    DWORD t0 = GetTickCount();
    if (flip_rule_now.nowait) {                 /* vsync off: it tears, as it always did */
        /* counted for the flip log: the start written last (on screen, or
         * shown at the take point), or the memory it replaces before the
         * take. Under latest wins either may be the application's back
         * buffer, and what it draws there shows half done. */
        if (blk->halFlipChain && what <= FW_LOCK &&
            (cpu == blk->fbFlat + scan_base || (flip_pending && cpu == flip_old_cpu && flip_takes() < 1))) {
            struct nv50_scanout_status_out st;
            fs.shown[what]++;
            ft.shown[what]++;
            if (n_shown++ < 8)
                hal_log("%s onto the memory on screen at %lx (no wait), line %lu: %s", what == FW_FILL ? "fill" :
                        what == FW_LOCK ? "Lock" : "Blt", cpu - blk->fbFlat, scan_status(&st) ? st.line : 0,
                        cpu == blk->fbFlat + scan_base ? (flip_pending && flip_taken < 1 ? "the start written, not taken yet"
                                                                                         : "the start on screen")
                                                       : "the start before it, until the take point");
        }
        return;
    }
    /* run ahead: the memory on screen is about to be replaced by a start
     * not written yet; write it (after its GPU work), then wait for its take */
    if (flip_queued && flip_ready && cpu == blk->fbFlat + scan_base) flip_settle();
    if (!flip_pending || flip_taken || cpu != flip_old_cpu) return;
    PROF_WAIT_BEGIN(PW_ONSCREEN);
    while (flip_takes() < 1 && GetTickCount() - t0 < 100)
        ;
    PROF_WAIT_END(PW_ONSCREEN);
}

/* The frame limit by time (min_us, above): has the time since the last
 * Flip let through under it not run out yet? *now gets the counter (0
 * when there is no limit by time or no counter). */
static BOOL flip_early(DWORD min_us, LARGE_INTEGER *now)
{
    __int64 us;
    now->QuadPart = 0;
    if (!min_us || !qpf.QuadPart) return FALSE;
    QueryPerformanceCounter(now);
    if (!flip_ok_qpc.QuadPart) return FALSE;
    us = (now->QuadPart - flip_ok_qpc.QuadPart) * 1000000 / qpf.QuadPart;
    return us >= 0 && us < (__int64)min_us;
}

/* ", at least 8333 us apart" for a rule with the frame limit by time */
static const char *rule_time_text(const struct nv50_flip_rule *r, char *t)
{
    t[0] = 0;
    if (r->min_us) wsprintfA(t, ", at least %lu us apart", (DWORD)r->min_us);
    return t;
}

/* ------------------------------------------------- frames shown by Blt */

#define BLANK_MARGIN 2                  /* lines of the blank that must be left for the kick to reach the engine */

static LARGE_INTEGER blank_qpc;         /* when the blank began that the last such Blt went out in, 0 none */
static struct {
    DWORD frames, slow, unseen, late, worst;
    LARGE_INTEGER t0;
} bs;

BOOL flip_blt_shows(DWORD cpu)
{
    return cpu == blk->fbFlat + scan_base && hal_settings(FALSE)->vsync == NV50_VSYNC_ON;
}

static __int64 qpc_us(const LARGE_INTEGER *from, const LARGE_INTEGER *to)
{
    return (to->QuadPart - from->QuadPart) * 1000000 / qpf.QuadPart;
}

static DWORD blank_since(const struct nv50_scanout_status_out *st, u32 *left)
{
    return nv50_blank_since(st->line, st->total, st->active_end, st->take_line, st->pic_first, st->pic_lines, left);
}

/* Called with the copy's words written and not kicked. The frame's own work
 * (its draws, a multisampled target's resolve) is waited for first, so
 * what goes out in the blank is the copy alone.
 *
 * The blanks are counted by time from the last one's start, which is taken
 * again from the line counter at every copy, so nothing adds up. An eighth
 * of a frame is allowed for the guest's clock. A poll that loses the
 * processor over the blank waits for the next one: the picture is a refresh
 * late then, but whole. The wait is inside the entry, like flip_wait_for's
 * and WaitForVerticalBlank's, and does not answer DDERR_WASSTILLDRAWING: a
 * Flip is taken at any time after the take point, this copy only in the
 * blank (about 0.5 ms), which a program that asks again now and then would
 * keep missing. It ends after the refreshes the rule asks for and two more,
 * or with the frame limit's time (at most 67 ms) before them. */
void flip_blt_wait(void)
{
    struct nv50_scanout_status_out st;
    struct nv50_flip_rule r;
    LARGE_INTEGER now, t0;
    DWORD since, tick = GetTickCount(), limit;
    __int64 due;
    u32 left;
    chan_wait(blk->halLastSeq, PW_BLT);
    if (!qpf.QuadPart) QueryPerformanceFrequency(&qpf);
    if (!qpf.QuadPart || !scan_status(&st) || !st.frame_us) {
        bs.unseen++;
        return;
    }
    flip_refresh_us = st.frame_us;
    nv50_flip_rule(hal_settings(FALSE), 0, 0, flip_refresh_us, &r);
    PROF_WAIT_BEGIN(PW_VBLANK);
    while (flip_early(r.min_us, &now) && GetTickCount() - tick < 100)
        ;
    if (r.min_us) flip_ok_qpc = now;
    QueryPerformanceCounter(&t0);
    limit = (r.takes + 2) * st.frame_us;
    due = (__int64)r.takes * st.frame_us - st.frame_us / 8;
    for (;;) {
        QueryPerformanceCounter(&now);
        if (!blank_qpc.QuadPart || qpc_us(&blank_qpc, &now) >= due || now.QuadPart < blank_qpc.QuadPart) {
            if (!scan_status(&st) || !st.total) {
                bs.unseen++;
                blank_qpc.QuadPart = 0;
                break;
            }
            since = blank_since(&st, &left);
            if (since != NV50_IN_PICTURE && left > BLANK_MARGIN) {
                QueryPerformanceCounter(&now);
                now.QuadPart -= (__int64)since * st.frame_us / st.total * qpf.QuadPart / 1000000;
                if (blank_qpc.QuadPart && qpc_us(&blank_qpc, &now) > due + st.frame_us / 2) bs.slow++;
                blank_qpc = now;
                break;
            }
        }
        if (qpc_us(&t0, &now) > (__int64)limit) {   /* rule 7: said below, the frame is shown all the same */
            if (!bs.unseen++)
                hal_log("Blt that shows a frame: no blank seen in %lu us (line %lu of %lu, picture %lu+%lu, take %lu): copied "
                        "without it", limit, (DWORD)st.line, (DWORD)st.total, (DWORD)st.pic_first, (DWORD)st.pic_lines,
                        (DWORD)st.take_line);
            blank_qpc.QuadPart = 0;
            break;
        }
    }
    PROF_WAIT_END(PW_VBLANK);
}

static void flip_blt_report(void)
{
    LARGE_INTEGER now;
    __int64 us;
    if (!bs.frames || !qpf.QuadPart) return;
    QueryPerformanceCounter(&now);
    us = qpc_us(&bs.t0, &now);
    if (us <= 0) us = 1;
    hal_log("frames shown by Blt, vsync on, frame limit %lu fps (0 none): %lu in %lu ms (%lu.%lu a second), %lu a refresh or more "
            "after the one they were due for, %lu without a blank seen, %lu whose copy ended inside the picture (at most %lu lines)",
            (DWORD)hal_settings(FALSE)->fps_max, bs.frames, (DWORD)(us / 1000), (DWORD)((__int64)bs.frames * 1000000 / us),
            (DWORD)((__int64)bs.frames * 10000000 / us % 10), bs.slow, bs.unseen, bs.late, bs.worst);
    ZeroMemory(&bs, sizeof bs);
}

/* The copy began in the blank and is many times faster than the raster:
 * one that ended a few lines into the picture did not tear, one that ended
 * far inside lost the processor before its kick, or was read late. */
void flip_blt_done(void)
{
    static DWORD n_log;
    struct nv50_scanout_status_out st;
    u32 left;
    if (!bs.frames++) QueryPerformanceCounter(&bs.t0);
    if (!scan_status(&st)) return;
    if (blank_since(&st, &left) == NV50_IN_PICTURE) {
        DWORD in = st.take_line && st.take_line < st.active_end ? st.line : st.line - st.pic_first;
        bs.late++;
        if (in > bs.worst) bs.worst = in;
    }
    if (n_log++ < 8)
        hal_log("Blt that shows a frame, vsync on: its copy ended with the raster on line %lu of %lu (picture %lu+%lu, take %lu)",
                (DWORD)st.line, (DWORD)st.total, (DWORD)st.pic_first, (DWORD)st.pic_lines, (DWORD)st.take_line);
    if (bs.frames >= 600) flip_blt_report();
}

static void flip_summary(void)
{
    __int64 us = 0;
    char m[48];
    if (!ft.flips) return;
    if (qpf.QuadPart) us = (ft.last.QuadPart - ft.first.QuadPart) * 1000000 / qpf.QuadPart;
    if (us <= 0) us = 1;
    hal_log("flips: chain done after %lu flips in %lu ms (%lu.%lu a second), %lu starts written; WASSTILLDRAWING %lu "
            "(%lu held by the frame limit), %lu never shown (latest wins); vsync %s, frame limit %lu fps (0 none), the "
            "last rule %lu take(s)%s%s%s; onto memory on screen (no wait): %lu Blts, %lu fills, %lu Locks",
            ft.flips, (DWORD)(us / 1000), (DWORD)((__int64)(ft.flips - 1) * 1000000 / us),
            (DWORD)((__int64)(ft.flips - 1) * 10000000 / us % 10), ft.writes, ft.still, ft.limited, ft.skipped,
            vsync_name(flip_vsync), (DWORD)flip_fps, flip_rule_now.takes,
            flip_rule_now.nowait ? ", no wait" : "", flip_rule_now.latest ? ", latest wins" : "",
            rule_time_text(&flip_rule_now, m), ft.shown[FW_BLT], ft.shown[FW_FILL], ft.shown[FW_LOCK]);
}

/* GDI's screen back on display (the chain destroyed). */
void flip_reset(void)
{
    flip_summary();
    flip_blt_report();
    ZeroMemory(&ft, sizeof ft);
    flip_queued = NULL;
    flip_ready = FALSE;
    if (scan_base) set_base(0);
    flip_pending = 0;
    flip_taken = 0;
}

static DWORD n_calls;            /* callbacks logged for the current chain */

/* A new chain: the settings as they are now, its first flips logged. */
void flip_new_chain(void)
{
    const struct nv50_settings *s = hal_settings(TRUE);
    struct nv50_scanout_status_out st;
    char m[48];
    n_flips = 0;
    n_calls = 0;
    n_shown = 0;
    ZeroMemory(&bs, sizeof bs);
    blank_qpc.QuadPart = 0;             /* the mode may have changed */
    flip_queued = NULL;
    flip_ready = FALSE;
    ZeroMemory(&fs, sizeof fs);
    ZeroMemory(&ft, sizeof ft);
    ZeroMemory(flip_lead_hist, sizeof flip_lead_hist);
    flip_lead_pos = 0;
    if (!qpf.QuadPart) QueryPerformanceFrequency(&qpf);
    flip_ok_qpc.QuadPart = 0;
    if (scan_status(&st) && st.frame_us) flip_refresh_us = st.frame_us;   /* the mode may have changed */
    nv50_flip_rule(s, 0, 0, flip_refresh_us, &flip_rule_now);
    flip_vsync = s->vsync;
    flip_fps = s->fps_max;
    hal_log("flip chain: vsync %s, frame limit %lu fps (0 none; settings gen %lu), frame %lu us; the rule without "
            "flags %lu take(s)%s", vsync_name(s->vsync), (DWORD)s->fps_max, (DWORD)s->gen, flip_refresh_us,
            flip_rule_now.takes, rule_time_text(&flip_rule_now, m));
}

/* One accepted flip (DD_OK): statistics. */
static void flip_stats(void)
{
    LARGE_INTEGER now;
    __int64 us;
    char m[48];
    PROF_COUNT(PK_FRAMES, 1);
    if (prof_on) prof_flip_still_(FALSE);
    fs.flips++;
    ft.flips++;
    if (!qpf.QuadPart) return;
    QueryPerformanceCounter(&now);
    if (ft.flips == 1) ft.first = now;
    ft.last = now;
    if (fs.flips == 1) fs.t0 = now;
    if (fs.flips % 600 != 1 || fs.flips == 1 || fs.reports >= 6) return;
    us = (now.QuadPart - fs.t0.QuadPart) * 1000000 / qpf.QuadPart;
    if (us <= 0) us = 1;
    fs.reports++;
    hal_log("flips: 600 in %lu ms (%lu.%lu a second), %lu starts written; vsync %s, %lu take(s) a flip%s%s; "
            "WASSTILLDRAWING %lu (%lu held by the frame limit), latest wins: %lu queued, %lu never shown, %lu to "
            "the start written already; seen taken on the counter %lu, by time %lu, by the 100 ms limit %lu, status "
            "failed %lu; a write took up to %lu lines, %lu may have crossed the take point; %lu written after Flip "
            "returned (run ahead), %lu held to %lu frames ahead of the GPU; onto memory on screen (no wait): %lu "
            "Blts, %lu fills, %lu Locks",
            (DWORD)(us / 1000), (DWORD)(600000000 / us), (DWORD)(600000000 % us * 10 / us), fs.writes,
            vsync_name(flip_vsync), flip_rule_now.takes, flip_rule_now.nowait ? ", no wait" : "",
            rule_time_text(&flip_rule_now, m), fs.still, fs.limited, fs.queued, fs.skipped, fs.same, fs.by_line, fs.timed, fs.limit, fs.nostatus,
            fs.late_max, fs.crossed, fs.ahead, fs.lead, (DWORD)FLIP_LEAD, fs.shown[FW_BLT], fs.shown[FW_FILL],
            fs.shown[FW_LOCK]);
    fs.t0 = now;
    fs.ahead = fs.lead = 0;
    ZeroMemory(fs.shown, sizeof fs.shown);
    fs.writes = fs.still = fs.limited = fs.queued = fs.skipped = fs.same = 0;
    fs.by_line = fs.timed = fs.limit = fs.nostatus = fs.late_max = fs.crossed = 0;
}

static DWORD Flip32_body(LPDDHAL_FLIPDATA d);
HAL_ENTRY(, Flip32, LPDDHAL_FLIPDATA, "Flip", 12, HAL_FAULT_DD)
static DWORD Flip32_in(LPDDHAL_FLIPDATA d, DWORD *save)
{
    DWORD r;
    hal_enter_flags("Flip", save, HAL_E_NOPOLL);       /* Flip decides what to write itself */
    PROF_ENTRY(PE_FLIP);
    r = Flip32_body(d);
    hal_leave(save);
    return r;
}

static DWORD Flip32_body(LPDDHAL_FLIPDATA d)
{
    SURFREC *targ = surf_of(d->lpSurfTarg->lpGbl), *curr = surf_of(d->lpSurfCurr->lpGbl);
    const struct nv50_settings *s = hal_settings(FALSE);
    struct nv50_flip_rule r;
    LARGE_INTEGER now;
    DWORD takes;
    char m[48];
    nv50_flip_rule(s, (d->dwFlags & DDFLIP_NOVSYNC) != 0, (d->dwFlags & FLIP_INTERVAL_MASK) >> 24,
                   flip_refresh_us, &r);
    if (++n_calls <= 2)
        hal_log("Flip call %lu of this chain: flags %08lx, to %lx, from %lx, a flip pending: %lu; rule: %lu take(s)%s%s%s",
                n_calls, d->dwFlags, targ ? targ->win_off : 0xFFFFFFFF, curr ? curr->win_off : 0xFFFFFFFF,
                flip_pending && !flip_taken, r.takes, r.nowait ? ", no wait" : "", r.latest ? ", latest wins" : "",
                rule_time_text(&r, m));
    if (!targ || !targ->window) {
        hal_log("Flip to a surface outside the VBE window (%08lx)", (DWORD)d->lpSurfTarg->lpGbl->fpVidMem);
        d->ddRVal = DDERR_GENERIC;
        return DDHAL_DRIVER_HANDLED;
    }
    flip_rule_now = r;
    flip_vsync = s->vsync;
    flip_fps = s->fps_max;
    /* run ahead: the last Flip's target, held only by its GPU work, is
     * written first (waiting for that work): one frame ahead at most */
    if (flip_queued && flip_ready) flip_settle();
    takes = flip_takes();
    if (!r.latest && takes < r.takes) {
        fs.still++;
        ft.still++;
        if (takes >= 1) {                       /* the old start is off screen: only the limit holds it */
            fs.limited++;
            ft.limited++;
        }
        PROF_COUNT(PK_FLIPSTILL, 1);
        if (prof_on) prof_flip_still_(TRUE);
        d->ddRVal = DDERR_WASSTILLDRAWING;      /* DirectDraw tries again with DDFLIP_WAIT */
        return DDHAL_DRIVER_HANDLED;
    }
    if (flip_early(r.min_us, &now)) {           /* the frame limit by time (above) */
        fs.still++;
        ft.still++;
        fs.limited++;
        ft.limited++;
        PROF_COUNT(PK_FLIPSTILL, 1);
        if (prof_on) prof_flip_still_(TRUE);
        d->ddRVal = DDERR_WASSTILLDRAWING;
        return DDHAL_DRIVER_HANDLED;
    }
    if (r.min_us) flip_ok_qpc = now;            /* let through: counted from here, before this Flip's own work */
    shadow_resolve(targ);                       /* Direct3D: what was drawn into the shadow */
    flip_lead(targ);                            /* at most FLIP_LEAD frames ahead of the GPU (above) */
    if (r.latest && targ->win_off == scan_base) {
        /* vsync off, to the start written last (two buffers flipped faster
         * than the display: A, B, A, ... queued in turn): nothing to write.
         * Writing it again would restart the count and hold the next,
         * newer target a frame (2026-11-08 review). An older one waiting
         * is superseded. */
        if (flip_queued && flip_queued != targ) {
            fs.skipped++;
            ft.skipped++;
        }
        flip_queued = NULL;
        flip_ready = FALSE;
        fs.same++;
        flip_stats();
        d->ddRVal = DD_OK;
        return DDHAL_DRIVER_HANDLED;
    }
    if (r.latest && takes < 1) {
        /* vsync off: the display has not taken the last start yet; this
         * target waits for it in place of any older one (flip_poll) */
        if (flip_queued && flip_queued != targ) {
            fs.skipped++;
            ft.skipped++;
        }
        flip_queued = targ;
        flip_ready = FALSE;
        fs.queued++;
        flip_stats();
        d->ddRVal = DD_OK;
        return DDHAL_DRIVER_HANDLED;
    }
    if (flip_queued) {                          /* never written: this one is newer */
        if (flip_queued != targ) {
            fs.skipped++;
            ft.skipped++;
        }
        flip_queued = NULL;
        flip_ready = FALSE;
    }
    if (run_ahead(targ)) {
        /* the rule lets it be written; its picture is not finished: it
         * waits for that after Flip returns (above) */
        flip_queued = targ;
        flip_ready = TRUE;
        flip_stats();
        d->ddRVal = DD_OK;
        return DDHAL_DRIVER_HANDLED;
    }
    if (!flip_write(targ)) {
        d->ddRVal = DDERR_GENERIC;
        return DDHAL_DRIVER_HANDLED;
    }
    flip_stats();
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD GetFlipStatus32_body(LPDDHAL_GETFLIPSTATUSDATA d);
HAL_ENTRY(, GetFlipStatus32, LPDDHAL_GETFLIPSTATUSDATA, "GetFlipStatus", 13, HAL_FAULT_DD)
static DWORD GetFlipStatus32_in(LPDDHAL_GETFLIPSTATUSDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("GetFlipStatus", save);
    r = GetFlipStatus32_body(d);
    hal_leave(save);
    return r;
}

/* ISFLIPDONE: the last flip is on screen (vsync off: always, as the
 * application asked not to wait); CANFLIP: a Flip under the last rule
 * would be taken now (its takes and the frame limit's time). */
static DWORD GetFlipStatus32_body(LPDDHAL_GETFLIPSTATUSDATA d)
{
    DWORD takes = flip_takes();
    LARGE_INTEGER now;
    BOOL done, held = flip_queued && flip_ready;    /* run ahead: the last flip's start is not written yet */
    if (d->dwFlags & DDGFS_ISFLIPDONE) done = flip_rule_now.nowait || (!held && takes >= 1);
    else done = (flip_rule_now.latest || (!held && takes >= flip_rule_now.takes)) &&
                !flip_early(flip_rule_now.min_us, &now);    /* the frame limit by time */
    d->ddRVal = done ? DD_OK : DDERR_WASSTILLDRAWING;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD WaitForVerticalBlank32_body(LPDDHAL_WAITFORVERTICALBLANKDATA d);
HAL_ENTRY(, WaitForVerticalBlank32, LPDDHAL_WAITFORVERTICALBLANKDATA, "WaitForVerticalBlank", 6, HAL_FAULT_DD)
static DWORD WaitForVerticalBlank32_in(LPDDHAL_WAITFORVERTICALBLANKDATA d, DWORD *save)
{
    DWORD r;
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
    if (d->dwFlags == DDWAITVB_BLOCKBEGIN || d->dwFlags == DDWAITVB_BLOCKEND) PROF_WAIT_BEGIN(PW_VBLANK);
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
    PROF_WAIT_END(PW_VBLANK);                   /* nothing when nothing was pushed */
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD GetScanLine32_body(LPDDHAL_GETSCANLINEDATA d);
HAL_ENTRY(, GetScanLine32, LPDDHAL_GETSCANLINEDATA, "GetScanLine", 7, HAL_FAULT_DD)
static DWORD GetScanLine32_in(LPDDHAL_GETSCANLINEDATA d, DWORD *save)
{
    DWORD r;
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
