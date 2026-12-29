/* SPDX-License-Identifier: MIT */
/*
 * vbepace.c - what a DOS game's timing and page flips meet, measured from
 * inside the DOS program: for a full-screen DOS box under Windows 98 (and
 * plain DOS for comparison) on the W98NV50 driver's card.
 *
 *   VBEPACE [seconds] [phases] [mode]
 *
 *   seconds   each phase's length (default 10, 2-120)
 *   phases    letters, run in the order given, default "htvwnfp" (the mode
 *             is set at the first of v, w, n, f, p: "vhtwnfp" runs the loops
 *             in the graphics mode, full screen under Windows):
 *               h  holes: a loop that reads the time-stamp counter; every
 *                  gap between two reads is a stretch in which the program
 *                  did not run (another VM's time slice, interrupts held
 *                  off, an SMI)
 *               t  the same loop under a 120 Hz timer interrupt (the PIT
 *                  reprogrammed and INT 8 hooked, as Build-engine games do):
 *                  the intervals between the ticks as they arrive, and the
 *                  ticks counted against the time that passed
 *               v  the VBE mode set, then the vertical retrace as port 3DAh
 *                  shows it (bit 3): its period
 *               w  page flips with 4F07h BL=80h (the BIOS waits for the
 *                  retrace), through a ring of pages, the 120 Hz timer
 *                  running: each call's length, the flips' intervals
 *               n  flips with 4F07h BL=00h after the program's own wait for
 *                  the retrace on 3DAh
 *               f  flips with 4F07h BL=00h as fast as they go, no wait
 *               p  flips through VBE 2.0's protected-mode interface (4F0Ah),
 *                  BL=80h, when the BIOS has one without a memory list
 *               m  the linear framebuffer's speed: a page filled one byte
 *                  at a time, in columns and in rows (ns a byte: uncached
 *                  against write-combined video memory)
 *               r  the linear framebuffer read back: a pattern written in
 *                  rows and in columns and compared, then the time of
 *                  reads (a byte in rows and in columns, four bytes in
 *                  rows) and of a page mirrored in place, row by row
 *                  through a buffer, as Build-engine games draw a mirror;
 *                  each in ordinary memory too, for comparison
 *               d  a bar drawn into the page on show once a retrace, no flip
 *               g  the same with 2560 bytes a line (4F06h), G with 5120
 *               x  pages drawn whole in columns, one colour a frame, and
 *                  shown: through 4F07h after a wait for the retrace, then
 *                  through the protected-mode interface without one
 *               2  the linear framebuffer mapped again, whole and in part
 *                  (DPMI 0800h): the addresses, and whether a write
 *                  through one mapping is read through the others
 *               a  every page filled with a pattern, then up to 90 s for a
 *                  switch to the desktop and back, then every page
 *                  compared. With the driver's DosTrace on, also which of
 *                  the driver's calls came before Windows saved the
 *                  video memory
 *               b  INT 10h AH=0Fh as an INT in protected mode and through
 *                  DPMI 0300h (for DosTrace: does the driver see both),
 *                  then text the BIOS draws into the page on show, read
 *                  and drawn over through the linear framebuffer
 *               k  the bank set by 4F05h and by the protected-mode
 *                  interface, and memory written through one view and read
 *                  through the other; between them the mode set again
 *                  with the memory kept
 *               s  the driver's own measurements (DosTrace: page tables,
 *                  the second view of the memory, costs, time-outs)
 *               c  the VGA's start registers CR0C and CR0D written through
 *                  the ports with no CR35, once a retrace (the picture moves
 *                  eight lines up and down): for the driver's trap of the
 *                  display start
 *   mode      a VBE mode number in hex; default: the 800x600 8 bpp mode with
 *             a linear framebuffer
 *
 * The pages: each one a colour of its own with its number as blocks in the
 * top left corner and a white band over its last tenth (a "status bar").
 * A flip whose three start registers the display took half-written shows
 * the band away from the bottom for one frame: tools/capture/capwatch.py
 * on the capture card counts those (--box over the band).
 *
 * Everything goes to the screen at the end and to C:\VBEPACE.LOG; each
 * step to port 0xE9 first. It writes video memory and that file only, and
 * puts the PIT and INT 8 back.
 *
 * 32-bit DOS, Open Watcom, DOS/32A bound in (build.sh), as LFBTEST.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <conio.h>
#include <dos.h>
#include <i86.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;
typedef unsigned __int64 u64;

static char rep[24000];
static int rep_n, rep_logged;

static void mark(const char *s)
{
    outp(0xE9, 'v'); outp(0xE9, 'p'); outp(0xE9, ':'); outp(0xE9, ' ');
    while (*s) outp(0xE9, *s++);
    outp(0xE9, '\n');
}

static void note_s(const char *fmt, const char *str)
{
    if (rep_n < (int)sizeof rep - 300)
        rep_n += sprintf(rep + rep_n, fmt, str);
}

static void note(const char *fmt, u32 a, u32 b, u32 c, u32 d)
{
    if (rep_n < (int)sizeof rep - 300)
        rep_n += sprintf(rep + rep_n, fmt, a, b, c, d);
}

u64 rdtsc(void);
#pragma aux rdtsc = 0x0f 0x31 value [edx eax] modify exact [edx eax];

/* ---------------------------------------------------------------- DPMI, VBE (as lfbtest.c) */

#pragma pack(push, 1)
struct rmregs {
    u32 edi, esi, ebp, rsvd, ebx, edx, ecx, eax;
    u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
};
struct vbe_info {
    char sig[4];
    u16 version;
    u32 oem;
    u32 caps;
    u32 modes;
    u16 total_64k;
    u8 rest[492];
};
struct vbe_mode {
    u16 attr;
    u8 win_a, win_b;
    u16 gran_kb, size_kb, seg_a, seg_b;
    u32 win_func;
    u16 pitch, xres, yres;
    u8 xchar, ychar, planes, bpp, banks, model, bank_kb, pages, rsvd0;
    u8 r_size, r_pos, g_size, g_pos, b_size, b_pos, x_size, x_pos, dc_info;
    u32 phys;
    u32 offscreen;
    u16 offscreen_kb;
    u16 lin_pitch;
    u8 rest[204];
};
#pragma pack(pop)

static u32 ds_base;
static u16 dos_seg, dos_sel;
static struct vbe_info vi;
static struct vbe_mode vm;

static void *lin_ptr(u32 lin)
{
    return (void *)(lin - ds_base);
}

static int rm_int(u8 n, struct rmregs *rm)
{
    union REGS r;
    struct SREGS s;
    segread(&s);
    s.es = s.ds;
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0300;
    r.h.bl = n;
    r.x.edi = (unsigned)rm;
    rm->ss = rm->sp = 0;
    rm->flags = 0x0202;
    int386x(0x31, &r, &r, &s);
    return r.x.cflag ? -1 : 0;
}

static struct rmregs last_rm;

static u16 vbe(u16 ax, u16 bx, u16 cx, u16 dx, u16 di)
{
    struct rmregs rm;
    memset(&rm, 0, sizeof rm);
    rm.eax = ax;
    rm.ebx = bx;
    rm.ecx = cx;
    rm.edx = dx;
    rm.es = dos_seg;
    rm.edi = di;
    if (rm_int(0x10, &rm)) return 0xFFFF;
    last_rm = rm;
    return (u16)rm.eax;
}

static u16 get_mode_info(u16 mode)
{
    u16 ax;
    memset(lin_ptr((u32)dos_seg * 16 + 512), 0, 256);
    ax = vbe(0x4F01, 0, mode, 0, 512);
    memcpy(&vm, lin_ptr((u32)dos_seg * 16 + 512), sizeof vm);
    return ax;
}

/* ---------------------------------------------------------------- time */

static u64 tsc_hz;
static u32 tsc_per_us;

static u32 bios_ticks(void)
{
    return *(volatile u32 *)lin_ptr(0x46C);
}

/* the counter's rate against the BIOS tick (18.2065 a second) over 18
 * ticks; under Windows the ticks are virtual and may arrive late, so the
 * result is only as good as their start and end (the report says what it
 * came to: compare with the CPU's rate) */
static void calibrate(void)
{
    u32 t0 = bios_ticks(), t;
    u64 a, b;
    while ((t = bios_ticks()) == t0) ;
    a = rdtsc();
    t0 = t;
    while (bios_ticks() - t0 < 18) ;
    b = rdtsc();
    tsc_hz = (b - a) * 182065u / (18u * 10000u);
    tsc_per_us = (u32)(tsc_hz / 1000000u);
    if (!tsc_per_us) tsc_per_us = 1;
}

static u32 us_of(u64 dt)
{
    u64 us = dt / tsc_per_us;
    return us > 0xFFFFFFFFu ? 0xFFFFFFFFu : (u32)us;
}

/* ---------------------------------------------------------------- histograms */

#define NB 13
static const u32 edge_us[NB - 1] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000 };
static const char *const edge_name[NB] = {
    "<20us", "<50us", "<100us", "<200us", "<500us", "<1ms", "<2ms", "<5ms", "<10ms", "<20ms", "<50ms", "<100ms", ">=100ms"
};

struct hist {
    u32 n[NB];
    u32 count, max_us;
    u64 sum_us;
};

static void hist_add(struct hist *h, u32 us)
{
    u32 k = 0;
    while (k < NB - 1 && us >= edge_us[k]) k++;
    h->n[k]++;
    h->count++;
    h->sum_us += us;
    if (us > h->max_us) h->max_us = us;
}

static void hist_note(const char *what, const struct hist *h)
{
    u32 k;
    note("%s: %lu, mean %lu us, longest %lu us\n   ", (u32)what, h->count, h->count ? (u32)(h->sum_us / h->count) : 0, h->max_us);
    for (k = 0; k < NB; k++)
        if (h->n[k]) note(" %s: %lu", (u32)edge_name[k], h->n[k], 0, 0);
    note("\n", 0, 0, 0, 0);
}

/* the longest stretches with when they came (ms into the phase) */
#define NTOP 12
struct top {
    u32 us[NTOP], at_ms[NTOP];
};

static void top_add(struct top *t, u32 us, u32 at_ms)
{
    u32 k, m = 0;
    for (k = 1; k < NTOP; k++) if (t->us[k] < t->us[m]) m = k;
    if (us > t->us[m]) { t->us[m] = us; t->at_ms[m] = at_ms; }
}

static void top_note(const char *what, struct top *t)
{
    u32 k, j;
    note("%s (us at ms):", (u32)what, 0, 0, 0);
    for (j = 0; j < NTOP; j++) {            /* by time */
        u32 m = 0xFFFFFFFFu;
        for (k = 0; k < NTOP; k++)
            if (t->us[k] && (m == 0xFFFFFFFFu || t->at_ms[k] < t->at_ms[m])) m = k;
        if (m == 0xFFFFFFFFu) break;
        note(" %lu@%lu", t->us[m], t->at_ms[m], 0, 0);
        t->us[m] = 0;
    }
    note("\n", 0, 0, 0, 0);
}

/* ---------------------------------------------------------------- the 120 Hz timer */

#define TIMER_HZ    120u
#define PIT_HZ      1193182u
#define PIT_DIV     (PIT_HZ / TIMER_HZ)     /* 9943 */
#define MAX_TICKS   (TIMER_HZ * 125u)

static void (__interrupt __far *old_int8)(void);
static volatile u32 tick_n, tick_acc;
static u64 tick_tsc[MAX_TICKS];
static int timer_on;

static void __interrupt __far timer_isr(void)
{
    if (tick_n < MAX_TICKS) tick_tsc[tick_n] = rdtsc();
    tick_n++;
    tick_acc += PIT_DIV;
    if (tick_acc >= 65536u) {
        tick_acc -= 65536u;
        _chain_intr(old_int8);              /* the BIOS's 18.2 Hz, with its EOI */
    }
    outp(0x20, 0x20);
}

static void timer_start(void)
{
    memset(tick_tsc, 0, sizeof tick_tsc);   /* touched before the first interrupt */
    tick_n = tick_acc = 0;
    old_int8 = _dos_getvect(8);
    _disable();
    _dos_setvect(8, timer_isr);
    outp(0x43, 0x36);
    outp(0x40, PIT_DIV & 0xFF);
    outp(0x40, PIT_DIV >> 8);
    _enable();
    timer_on = 1;
}

static void timer_stop(void)
{
    if (!timer_on) return;
    _disable();
    outp(0x43, 0x36);
    outp(0x40, 0);
    outp(0x40, 0);
    _dos_setvect(8, old_int8);
    _enable();
    timer_on = 0;
}

/* the ticks of a phase that ran from t0 to t1 */
static void timer_note(u64 t0, u64 t1)
{
    static struct hist h;
    static struct top top;
    u32 n = tick_n, k, want, late = 0, burst = 0;
    memset(&h, 0, sizeof h);
    memset(&top, 0, sizeof top);
    if (n > MAX_TICKS) n = MAX_TICKS;
    for (k = 1; k < n; k++) {
        u32 us = us_of(tick_tsc[k] - tick_tsc[k - 1]);
        hist_add(&h, us);
        top_add(&top, us, us_of(tick_tsc[k] - t0) / 1000u);
        if (us > 12500u) late++;            /* more than 1.5 periods */
        if (us < 4166u) burst++;            /* less than half a period: a tick made up */
    }
    want = (u32)((t1 - t0) * TIMER_HZ / tsc_hz);
    note("timer: %lu ticks of %lu Hz arrived, %lu expected in the time that passed (%ld)\n", tick_n, TIMER_HZ, want,
         (u32)((long)tick_n - (long)want));
    note("timer: %lu interval(s) over 12.5 ms (a tick late by half a period or more), %lu under 4.2 ms (ticks made up)\n",
         late, burst, 0, 0);
    hist_note("timer: intervals between ticks (8333 us nominal)", &h);
    top_note("timer: the longest intervals", &top);
}

/* ---------------------------------------------------------------- holes */

#define HOLE_US 20u

static struct hist hole_h;
static struct top hole_top;
static u64 hole_last;
static u32 hole_total_us;

static void holes_begin(void)
{
    memset(&hole_h, 0, sizeof hole_h);
    memset(&hole_top, 0, sizeof hole_top);
    hole_total_us = 0;
    hole_last = rdtsc();
}

/* one read; a gap since the last one is a hole */
static u64 holes_poll(u64 t0)
{
    u64 t = rdtsc();
    u32 us = us_of(t - hole_last);
    if (us >= HOLE_US) {
        hist_add(&hole_h, us);
        top_add(&hole_top, us, us_of(t - t0) / 1000u);
        hole_total_us += us;
    }
    hole_last = t;
    return t;
}

static void holes_note(const char *phase, u64 t0, u64 t1)
{
    u32 ms = us_of(t1 - t0) / 1000u;
    note("%s: %lu ms; the program did not run for %lu ms of them (%lu per mille) in stretches of 20 us or more\n",
         (u32)phase, ms, hole_total_us / 1000u, ms ? hole_total_us / ms : 0);
    hist_note("holes", &hole_h);
    top_note("holes: the longest", &hole_top);
}

static void phase_holes(u32 secs, int with_timer)
{
    u64 t0, t, end;
    mark(with_timer ? "phase t" : "phase h");
    if (with_timer) timer_start();
    t0 = rdtsc();
    end = t0 + tsc_hz * secs;
    holes_begin();
    do t = holes_poll(t0); while (t < end);
    if (with_timer) timer_stop();
    note(with_timer ? "\n[t] the loop under the 120 Hz timer\n" : "\n[h] the loop alone\n", 0, 0, 0, 0);
    holes_note("loop", t0, t);
    if (with_timer) timer_note(t0, t);
}

/* ---------------------------------------------------------------- the pages */

static u32 pitch, xres, yres, pages, page_bytes;
static volatile u8 *fb;

static void draw_pages(void)
{
    u32 p, x, y;
    for (p = 0; p < pages; p++) {
        volatile u8 *base = fb + p * page_bytes;
        u8 c = (u8)(1 + p % 6);             /* blue, green, cyan, red, magenta, brown */
        for (y = 0; y < yres; y++) {
            volatile u8 *row = base + y * pitch;
            u8 v = y >= yres - yres / 10 ? 15 : c;
            for (x = 0; x < xres; x++) row[x] = v;
        }
        for (y = 16; y < 48; y++)           /* the page's number: p + 1 yellow blocks */
            for (x = 0; x < (p + 1) * 40 && x + 16 < xres; x++)
                if (x % 40 < 28) base[y * pitch + 16 + x] = 14;
    }
}

/* ---------------------------------------------------------------- flips */

static void wait_retrace(void)
{
    u32 guard = 0;
    while ((inp(0x3DA) & 8) && ++guard < 4000000u) ;
    guard = 0;
    while (!(inp(0x3DA) & 8) && ++guard < 4000000u) ;
}

void pmi_call(void *fn, u32 eax, u32 ebx, u32 ecx, u32 edx);
#pragma aux pmi_call = "push ebp" "call esi" "pop ebp" parm [esi] [eax] [ebx] [ecx] [edx] modify [eax ebx ecx edx esi edi];

static void *pmi_window;                    /* the protected-mode Set Window */
static void *pmi_start;                     /* the protected-mode Set Display Start */

static void pmi_find(void)
{
    u16 ax = vbe(0x4F0A, 0, 0, 0, 0), *tab;
    u32 lin;
    pmi_start = pmi_window = NULL;
    if (ax != 0x004F) {
        note("4F0Ah: AX %04lx: no protected-mode interface\n", ax, 0, 0, 0);
        return;
    }
    lin = (u32)last_rm.es * 16 + (last_rm.edi & 0xFFFF);
    tab = (u16 *)lin_ptr(lin);
    note("4F0Ah: table at %04lx:%04lx, %lu bytes", last_rm.es, last_rm.edi & 0xFFFF, last_rm.ecx & 0xFFFF, 0);
    note("; SetWindow +%lx, SetDisplayStart +%lx, SetPalette +%lx, port/memory list +%lx\n", tab[0], tab[1], tab[2], tab[3]);
    if (tab[3]) {
        u16 *l = (u16 *)((u8 *)tab + tab[3]);
        u32 n = 0;
        note("4F0Ah: ports:", 0, 0, 0, 0);
        while (*l != 0xFFFF && n < 24) { note(" %lx", *l, 0, 0, 0); l++; n++; }
        l++;
        if (*l != 0xFFFF) {
            note("; a memory list too: not called\n", 0, 0, 0, 0);
            return;
        }
        note("; no memory\n", 0, 0, 0, 0);
    }
    pmi_start = (u8 *)tab + tab[1];
    pmi_window = (u8 *)tab + tab[0];
}

#define FLIP_WAIT   0       /* 4F07h BL=80h */
#define FLIP_OWN    1       /* own wait on 3DAh, 4F07h BL=00h */
#define FLIP_FREE   2       /* 4F07h BL=00h, no wait */
#define FLIP_PMI    3       /* the protected-mode interface, BL=80h */

static void phase_flips(u32 secs, int how)
{
    static struct hist call_h, gap_h;
    static struct top call_top;
    static const char *const name[4] = {
        "\n[w] flips: 4F07h BL=80h\n", "\n[n] flips: own wait on 3DAh, then 4F07h BL=00h\n",
        "\n[f] flips: 4F07h BL=00h, no wait\n", "\n[p] flips: the protected-mode interface, BL=80h\n"
    };
    u64 t0, t, end, a, b, last = 0;
    u32 p = 0, flips = 0, bad = 0;
    mark(name[how] + 1);
    memset(&call_h, 0, sizeof call_h);
    memset(&gap_h, 0, sizeof gap_h);
    memset(&call_top, 0, sizeof call_top);
    note(name[how], 0, 0, 0, 0);
    if (how == FLIP_PMI && !pmi_start) {
        note("skipped\n", 0, 0, 0, 0);
        return;
    }
    timer_start();
    t0 = rdtsc();
    end = t0 + tsc_hz * secs;
    holes_begin();
    do {
        p = (p + 1) % pages;
        if (how == FLIP_OWN) wait_retrace();
        a = rdtsc();
        if (how == FLIP_PMI) {
            u32 start = p * page_bytes / 4u;        /* 8 bpp: the CRTC's units of four bytes */
            pmi_call(pmi_start, 0x4F07, 0x0080, start & 0xFFFF, start >> 16);
        } else if (vbe(0x4F07, how == FLIP_WAIT ? 0x0080 : 0x0000, 0, (u16)(p * yres), 0) != 0x004F) {
            bad++;
        }
        b = rdtsc();
        hist_add(&call_h, us_of(b - a));
        top_add(&call_top, us_of(b - a), us_of(b - t0) / 1000u);
        if (last) hist_add(&gap_h, us_of(b - last));
        last = b;
        flips++;
        hole_last = b;                      /* the call is not a hole */
        t = holes_poll(t0);
    } while (t < end);
    timer_stop();
    note("flips: %lu in %lu ms (%lu a second), %lu refused\n", flips, us_of(t - t0) / 1000u,
         (u32)((u64)flips * tsc_hz / (t - t0)), bad);
    hist_note("flips: the call's length", &call_h);
    top_note("flips: the longest calls", &call_top);
    hist_note("flips: from one flip's end to the next", &gap_h);
    timer_note(t0, t);
    vbe(0x4F07, 0x0080, 0, 0, 0);           /* page 0 again */
}

/* The VGA's own two start registers, CR0C and CR0D, written through the
 * ports with no CR35 (a program that scrolls a VBE mode the VGA way): the
 * start goes between line 0 and line 8 of page 0 once a retrace. For the
 * driver's trap, which holds those two until CR35 comes. */
static void phase_crtc(u32 secs)
{
    u64 t0, t, end;
    u32 n = 0, start;
    mark("[c] CR0C/CR0D alone, once a retrace");
    note("\n[c] CR0C/CR0D alone, once a retrace\n", 0, 0, 0, 0);
    t0 = rdtsc();
    end = t0 + tsc_hz * secs;
    do {
        wait_retrace();
        start = (n & 1) ? pitch * 8u / 4u : 0;
        outp(0x3D4, 0x0C); outp(0x3D5, (start >> 8) & 0xFF);
        outp(0x3D4, 0x0D); outp(0x3D5, start & 0xFF);
        n++;
        t = rdtsc();
    } while (t < end);
    outp(0x3D4, 0x0C); outp(0x3D5, 0);
    outp(0x3D4, 0x0D); outp(0x3D5, 0);
    outp(0x3D4, 0x0C);
    note("crtc: %lu starts in %lu ms; CR0C reads %02lx at the end\n", n, us_of(t - t0) / 1000u, (u32)inp(0x3D5), 0);
    vbe(0x4F07, 0x0080, 0, 0, 0);           /* page 0 again, CR35 too */
}

/* A program that draws into the page on show and never flips: a white bar
 * moves over the picture, once a retrace. wide: with a line of so many
 * bytes (4F06h), of which the screen shows the first 800. At the end the bar
 * stands still, 200 pixels from the left, for two seconds. */
static void bar(u32 x, u8 c, u32 line)
{
    u32 i, y;
    for (i = 0; i < 40; i++) for (y = 0; y < yres; y++) fb[y * line + x + i] = c;
}

static void phase_visible(u32 secs, u32 wide)
{
    u64 t0, t, end;
    u32 n = 0, x = 0, line = pitch, y;
    struct rmregs rm;
    mark(wide ? "[g] the page on show, a long line" : "[d] the page on show");
    note_s("\n[%s] a bar drawn into the page on show, no flip\n", wide ? "g" : "d");
    vbe(0x4F07, 0x0080, 0, 0, 0);
    if (wide) {
        memset(&rm, 0, sizeof rm);
        rm.eax = 0x4F06;
        rm.ecx = wide;
        if (rm_int(0x10, &rm) || (rm.eax & 0xFFFF) != 0x004F) { note("bar: 4F06h was refused\n", 0, 0, 0, 0); return; }
        line = rm.ebx & 0xFFFF;
    }
    for (y = 0; y < yres; y++) memset((void *)(fb + y * line), 1, xres);
    t0 = rdtsc();
    end = t0 + tsc_hz * secs;
    do {
        wait_retrace();
        bar(x, 1, line);
        x = (x + 8) % (xres - 40);
        bar(x, 15, line);
        n++;
        t = rdtsc();
    } while (t < end);
    bar(x, 1, line);
    bar(200, 15, line);
    mark("bar: stands");
    end = rdtsc() + tsc_hz * 2u;
    while (rdtsc() < end) ;
    note("bar: %lu steps in %lu ms (%lu a second), %lu bytes a line\n", n, us_of(t - t0) / 1000u, (u32)((u64)n * tsc_hz / (t - t0)),
         line);
    if (wide) {
        memset(&rm, 0, sizeof rm);
        rm.eax = 0x4F06;
        rm.ecx = xres;
        rm_int(0x10, &rm);
    }
    draw_pages();
}

/* A game's frame: a page drawn whole, in columns, then shown. Each frame has
 * one colour, so any picture with two colours shows old content. Half the
 * phase waits for the retrace and calls 4F07h, half goes through the
 * protected-mode interface without waiting. */
static void phase_draw(u32 secs)
{
    u64 t0, t, half = tsc_hz * secs / 2u, a, draw;
    u32 how, n, p = 0, x, y, start;
    mark("[x] pages drawn in columns and shown");
    note("\n[x] pages drawn in columns, one colour a frame, and shown\n", 0, 0, 0, 0);
    for (how = 0; how < 2; how++) {
        if (how && !pmi_start) break;
        mark(how ? "x: interface" : "x: 4F07h");
        n = 0; draw = 0; t0 = rdtsc();
        do {
            volatile u8 *base;
            u8 c = (u8)(1 + n % 6);
            p = (p + 1) % pages;
            base = fb + p * page_bytes;
            a = rdtsc();
            for (x = 0; x < xres; x++) for (y = 0; y < yres; y++) base[y * pitch + x] = c;
            draw += rdtsc() - a;
            if (how) {
                start = p * page_bytes / 4u;
                pmi_call(pmi_start, 0x4F07, 0x0080, start & 0xFFFF, start >> 16);
            } else {
                wait_retrace();
                vbe(0x4F07, 0x0000, 0, (u16)(p * yres), 0);
            }
            n++;
            t = rdtsc();
        } while (t - t0 < half);
        note(how ? "draw: the interface: " : "draw: own wait, 4F07h: ", 0, 0, 0, 0);
        note("%lu frames in %lu ms (%lu a second), %lu us to draw one\n", n, us_of(t - t0) / 1000u,
             (u32)((u64)n * tsc_hz / (t - t0)), us_of(draw) / n);
    }
    vbe(0x4F07, 0x0080, 0, 0, 0);
    draw_pages();
}

/* How fast the linear framebuffer takes the program's writes: the last
 * page filled one byte at a time in columns (as a game draws walls) and
 * in rows, for half the phase each. Uncached video memory takes some tens
 * of nanoseconds a write, write-combined memory a few. */
static void phase_mem(u32 secs)
{
    volatile u8 *base = fb + (pages - 1) * page_bytes;
    u64 t0, t, half = tsc_hz * secs / 2u;
    u32 x, y, n, us;
    mark("[m] the framebuffer's speed");
    note("\n[m] the linear framebuffer's speed (a %lux%lu page, one byte a write)\n", xres, yres, 0, 0);
    n = 0; t0 = rdtsc();
    do {
        for (x = 0; x < xres; x++) for (y = 0; y < yres; y++) base[y * pitch + x] = (u8)(n + 1);
        n++; t = rdtsc();
    } while (t - t0 < half);
    us = us_of(t - t0);
    note("mem: columns: %lu pages in %lu ms: %lu us a page, %lu ns a byte\n", n, us / 1000u, us / n,
         (u32)((u64)us * 1000u / ((u64)n * xres * yres)));
    n = 0; t0 = rdtsc();
    do {
        for (y = 0; y < yres; y++) for (x = 0; x < xres; x++) base[y * pitch + x] = (u8)(n + 2);
        n++; t = rdtsc();
    } while (t - t0 < half);
    us = us_of(t - t0);
    note("mem: rows: %lu pages in %lu ms: %lu us a page, %lu ns a byte\n", n, us / 1000u, us / n,
         (u32)((u64)us * 1000u / ((u64)n * xres * yres)));
    draw_pages();
}

/* the pattern of phase r at x, y: neighbours in a row and a column differ */
#define PAT(x, y, k) ((u8)((x) * 7u + (y) * 13u + (k)))

static u32 pat_wrong(volatile u8 *base, u32 k)
{
    u32 x, y, bad = 0;
    for (y = 0; y < yres; y++) for (x = 0; x < xres; x++) if (base[y * pitch + x] != PAT(x, y, k)) bad++;
    return bad;
}

static volatile u32 read_sink;

/* one page read (how 0 to 2) or mirrored in place (3) */
static void read_page(volatile u8 *base, int how, u8 *row)
{
    u32 x, y, sum = 0;
    switch (how) {
    case 0:
        for (y = 0; y < yres; y++) for (x = 0; x < xres; x++) sum += base[y * pitch + x];
        break;
    case 1:
        for (x = 0; x < xres; x++) for (y = 0; y < yres; y++) sum += base[y * pitch + x];
        break;
    case 2:
        for (y = 0; y < yres; y++) {
            volatile u32 *d = (volatile u32 *)(base + y * pitch);
            for (x = 0; x < xres / 4; x++) sum += d[x];
        }
        break;
    default:
        for (y = 0; y < yres; y++) {
            volatile u8 *b = base + y * pitch;
            memcpy(row, (const void *)b, xres);
            for (x = 0; x < xres; x++) b[x] = row[xres - 1 - x];
        }
        break;
    }
    read_sink = sum;
}

/* What reading the linear framebuffer costs, and whether it gives back
 * what was written. A quarter of the phase for each of the four, the card
 * and ordinary memory taking half of it each. */
static void phase_read(u32 secs)
{
    static const char *const name[4] = {
        "bytes in rows", "bytes in columns", "four bytes in rows", "mirrored in place"
    };
    volatile u8 *base = fb + (pages - 1) * page_bytes;
    u8 *mem = (u8 *)malloc(page_bytes), *row = (u8 *)malloc(xres);
    u64 t0, t, part = tsc_hz * secs / 8u;
    u32 x, y, n, us, i, where, bad;
    mark("[r] the framebuffer read back");
    note("\n[r] the linear framebuffer read back (a %lux%lu page)\n", xres, yres, 0, 0);
    if (!mem || !row) {
        note("read: no memory\n", 0, 0, 0, 0);
        free(mem); free(row);
        return;
    }
    for (y = 0; y < yres; y++) for (x = 0; x < xres; x++) base[y * pitch + x] = PAT(x, y, 1);
    bad = pat_wrong(base, 1);
    note("read: written in rows: %lu of %lu bytes read back wrong%s\n", bad, xres * yres, (u32)(bad ? ": FAIL" : ": ok"), 0);
    for (x = 0; x < xres; x++) for (y = 0; y < yres; y++) base[y * pitch + x] = PAT(x, y, 2);
    bad = pat_wrong(base, 2);
    note("read: written in columns: %lu of %lu bytes read back wrong%s\n", bad, xres * yres, (u32)(bad ? ": FAIL" : ": ok"), 0);
    memset(mem, 0, page_bytes);
    for (i = 0; i < 4; i++) {
        for (where = 0; where < 2; where++) {
            n = 0; t0 = rdtsc();
            do {
                read_page(where ? mem : base, (int)i, row);
                n++; t = rdtsc();
            } while (t - t0 < part);
            us = us_of(t - t0);
            note("read: %s, %s: ", (u32)name[i], (u32)(where ? "ordinary memory" : "the framebuffer"), 0, 0);
            note("%lu pages in %lu ms: %lu us a page, %lu ns a byte\n", n, us / 1000u, us / n,
                 (u32)((u64)us * 1000u / ((u64)n * xres * yres)));
        }
    }
    free(mem); free(row);
    draw_pages();
}

/* ---------------------------------------------------------------- what the shadow framebuffer needs to know */

static u32 total_bytes;

static volatile u8 *map_phys(u32 phys, u32 size, u32 *lin)
{
    union REGS r;
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0800;
    r.w.bx = (u16)(phys >> 16);
    r.w.cx = (u16)phys;
    r.w.si = (u16)(size >> 16);
    r.w.di = (u16)size;
    int386(0x31, &r, &r);
    if (r.x.cflag) return NULL;
    *lin = (u32)r.w.bx << 16 | r.w.cx;
    return (volatile u8 *)lin_ptr(*lin);
}

/* a command to the driver's DosTrace (vxd/dostrace.c): its answer, or -1
 * when nobody took it */
static int drv(u32 cmd, u32 arg)
{
    struct rmregs rm;
    memset(&rm, 0, sizeof rm);
    rm.eax = 0x4F03;
    rm.ecx = 0x5330;
    rm.edx = cmd;
    rm.esi = arg;
    if (rm_int(0x10, &rm) || rm.edi >> 16 != 0x5330) return -1;
    return (int)(rm.edi & 0xFFFF);
}

static void phase_second(void)
{
    u32 l1 = 0, l2 = 0, l3 = 0, size = pages * page_bytes, bad = 0, i;
    volatile u8 *a = map_phys(vm.phys, size, &l1), *b = map_phys(vm.phys, size, &l2), *c = map_phys(vm.phys + 0x100000, 0x20000, &l3);
    mark("phase 2");
    note("\n[2] the framebuffer mapped again: first %08lx, whole again %08lx %08lx, 128 KB at 1 MB %08lx\n", (u32)fb + ds_base, l1,
         l2, l3);
    if (!a || !b || !c) { note("second: a mapping was refused\n", 0, 0, 0, 0); return; }
    for (i = 0; i < 0x20000; i++) a[0x100000 + i] = PAT(i, i >> 8, 5);
    for (i = 0; i < 0x20000; i++) if (b[0x100000 + i] != PAT(i, i >> 8, 5) || c[i] != PAT(i, i >> 8, 5)) bad++;
    for (i = 0; i < 0x20000; i++) c[i] = PAT(i, i >> 8, 6);
    for (i = 0; i < 0x20000; i++) if (fb[0x100000 + i] != PAT(i, i >> 8, 6)) bad++;
    note("second: %lu of 262144 bytes wrong through the other mappings%s\n", bad, (u32)(bad ? ": FAIL" : ": ok"), 0, 0);
    draw_pages();
}

#define SLOTS   240                         /* dostrace.c: EV_MAX, slot_at */
static void phase_away(void)
{
    static const u32 at[4] = { 0x60000, 0x100000, 0x200000, 0x300000 };
    static u32 slot[4][SLOTS + 1];
    u64 t0, t, last;
    u32 p, x, y, i, k, bad = 0, gone = 0, traced;
    mark("phase a: switch away and back now");
    for (p = 0; p < pages; p++) {
        volatile u8 *base = fb + p * page_bytes;
        for (y = 0; y < yres; y++) for (x = 0; x < xres; x++) base[y * pitch + x] = PAT(x, y, p);
    }
    traced = drv(4, 0) == 0;
    t0 = last = rdtsc();
    do {
        t = rdtsc();
        if (t - last > tsc_hz * 2u) { gone = us_of(t - last) / 1000u; break; }
        last = t;
    } while (t - t0 < tsc_hz * 90u);
    for (i = 0; i < 4; i++) for (k = 0; k <= SLOTS; k++) slot[i][k] = *(volatile u32 *)(fb + at[i] + k * 4);
    if (traced) drv(11, 0);
    mark(gone ? "phase a: back" : "phase a: no switch came");
    note("\n[a] away from the display: %lu ms\n", gone, 0, 0, 0);
    for (p = 0; p < pages; p++) for (y = 0; y < yres; y++) for (x = 0; x < xres; x++) {
        u32 o = p * page_bytes + y * pitch + x, s = 0;
        if (fb[o] == PAT(x, y, p)) continue;
        for (i = 0; i < 4; i++) if (o >= at[i] && o < at[i] + (SLOTS + 1) * 4) s = 1;
        if (!s || !traced) bad++;
    }
    note("away: %lu of %lu bytes wrong afterwards%s\n", bad, pages * page_bytes, (u32)(bad ? ": FAIL" : ": ok"), 0);
    if (traced) for (i = 0; i < 4; i++) {
        note("away: the driver's events on the card at %06lx when it was saved:", at[i], 0, 0, 0);
        for (k = 0; k < SLOTS; k++) if (slot[i][k] == (0x5E000000 | k)) note(" %lu", k, 0, 0, 0);
        note("; last tick %lu us\n", slot[i][SLOTS], 0, 0, 0);
    }
    draw_pages();
}

/* until the driver, where it keeps the framebuffer in memory, has had a
 * few frames to take the pages just touched */
static void settle(void)
{
    u64 end = rdtsc() + tsc_hz / 4u;
    while (rdtsc() < end) ;
}

/* The BIOS draws two characters at the top left of the page on show: they
 * must be in what the program reads, nothing else may have changed, and
 * what the program draws over them must stay. */
#define CELLS_X 80u
#define CELLS_Y 64u
static void text_check(u32 fn, const char *name)
{
    static u8 seen[CELLS_X * CELLS_Y];
    struct rmregs rm;
    u32 x, y, drawn = 0, out = 0, bad = 0, right = 0, low = 0;
    for (y = 0; y < CELLS_Y; y++) for (x = 0; x < CELLS_X; x++) fb[y * pitch + x] = PAT(x, y, 5);
    settle();
    memset(&rm, 0, sizeof rm);
    rm.eax = 0x0200;                        /* the cursor to 0, 0 */
    rm_int(0x10, &rm);
    if (fn == 0x13) {
        memcpy(lin_ptr((u32)dos_seg * 16), "WM", 2);
        memset(&rm, 0, sizeof rm);
        rm.eax = 0x1300;
        rm.ebx = 0x000F;
        rm.ecx = 2;
        rm.es = dos_seg;
        rm_int(0x10, &rm);
    } else for (x = 0; x < 2; x++) {
        memset(&rm, 0, sizeof rm);
        rm.eax = 0x0E00 | (x ? 'M' : 'W');
        rm.ebx = 0x000F;
        rm_int(0x10, &rm);
    }
    for (y = 0; y < CELLS_Y; y++) for (x = 0; x < CELLS_X; x++) seen[y * CELLS_X + x] = fb[y * pitch + x];
    for (y = 0; y < CELLS_Y; y++) for (x = 0; x < CELLS_X; x++) {
        if (seen[y * CELLS_X + x] == PAT(x, y, 5)) continue;
        if (x < 32 && y < 32) {
            drawn++;
            if (x > right) right = x;
            if (y > low) low = y;
        } else out++;
    }
    for (y = 0; y < CELLS_Y; y++) for (x = 0; x < CELLS_X; x++) fb[y * pitch + x] = PAT(x, y, 6);
    settle();
    for (y = 0; y < CELLS_Y; y++) for (x = 0; x < CELLS_X; x++) if (fb[y * pitch + x] != PAT(x, y, 6)) bad++;
    note_s("bios: text by %s:", name);
    note(" %lu bytes drawn (to %lu, %lu), %lu outside the characters", drawn, right, low, out);
    note(", %lu wrong after drawing over them%s\n", bad, (u32)(drawn && !out && !bad ? ": ok" : ": FAIL"), 0, 0);
}

static void phase_bios(void)
{
    union REGS r;
    int a;
    mark("phase b");
    a = drv(11, 0);
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0F00;
    r.w.bx = 0x1111;
    int386(0x10, &r, &r);
    note("\n[b] INT 10h AH=0Fh, an INT in protected mode: AX %04lx", r.w.ax, 0, 0, 0);
    note("; DPMI 0300h (AX=0F01h): AX %04lx; DosTrace %s\n", vbe(0x0F01, 0x2222, 0, 0, 0), (u32)(a < 0 ? "off" : "on"), 0, 0);
    drv(11, 0);
    text_check(0x0E, "AH=0Eh");
    text_check(0x13, "AH=13h");
}

static u32 mode_number(void);

static void phase_bank(void)
{
    volatile u8 *win = (volatile u8 *)lin_ptr(0xA0000);
    u32 how, i, bad = 0;
    mark("phase k");
    note("\n[k] the bank window: granularity %lu KB, size %lu KB\n", vm.gran_kb, vm.size_kb, 0, 0);
    for (how = 0; how < 2; how++) {
        u32 bank = 0x100000 / (vm.gran_kb * 1024u);
        if (how && !pmi_window) { note("bank: no protected-mode interface\n", 0, 0, 0, 0); break; }
        /* the mode set again with bit 15, the memory kept: the driver's
         * shadow, held off by the first way, is on again for the second */
        if (how) {
            for (i = 0; i < 4096; i++) fb[0x180000 + i] = PAT(i, 9, 1);
            settle();
            vbe(0x4F02, (u16)(0xC000 | mode_number()), 0, 0, 0);
            for (i = 0; i < 4096; i++) if (fb[0x180000 + i] != PAT(i, 9, 1)) bad++;
            note("bank: the mode set again with the memory kept: %lu bytes wrong so far\n", bad, 0, 0, 0);
        }
        for (i = 0; i < 4096; i++) fb[0x100000 + i] = PAT(i, 3, how);
        settle();
        drv(9, 0);
        if (how) pmi_call(pmi_window, 0x4F05, 0, 0, bank);
        else vbe(0x4F05, 0, 0, (u16)bank, 0);
        drv(10, 0);
        for (i = 0; i < 4096; i++) if (win[i] != PAT(i, 3, how)) bad++;
        for (i = 0; i < 4096; i++) win[i] = PAT(i, 4, how);
        for (i = 0; i < 4096; i++) if (fb[0x100000 + i] != PAT(i, 4, how)) bad++;
        note("bank: %s to bank %lu: %lu bytes wrong so far\n", (u32)(how ? "the protected-mode interface" : "4F05h"), bank, bad, 0);
        vbe(0x4F05, 0, 0, 0, 0);
    }
    if (pmi_window) {
        note("bank: the interface's code:", 0, 0, 0, 0);
        for (i = 0; i < 96; i++) note(" %02lx", ((u8 *)pmi_window)[i], 0, 0, 0);
        note("\n", 0, 0, 0, 0);
    }
    draw_pages();
}

static void phase_driver(u32 secs)
{
    u32 at[5], lin, i, k, bad;
    volatile u8 *all = map_phys(vm.phys, total_bytes, &lin);
    int a = drv(1, 0);
    mark("phase s");
    note("\n[s] the driver's measurements (its log has them): DosTrace %s\n", (u32)(a < 0 ? "is off" : "took the call"), 0, 0, 0);
    if (a < 0 || !all) return;
    at[0] = 0; at[1] = 0x100000; at[2] = 0x800000; at[3] = (total_bytes - 1) & ~0xFFFul; at[4] = 0x2A0000;
    for (i = 0; i < 5; i++) {
        volatile u32 *d = (volatile u32 *)(all + at[i]);
        for (k = 0; k < 1024; k++) d[k] = 0x51000000 | i << 16 | k;
        a = drv(2, at[i]);
        note("view: %08lx: the program's writes, seen by the driver: %ld of 1024 dwords differ\n", at[i], (u32)a, 0, 0);
        if (!at[i]) continue;
        a = drv(3, at[i]);
        for (k = bad = 0; k < 1024; k++) if (d[k] != (0xCA000000 | at[i] >> 4 | k)) bad++;
        note("view: %08lx: the driver's writes (%ld), seen by the program: %lu of 1024 dwords differ\n", at[i], (u32)a, bad, 0);
    }
    drv(5, 0x100000);
    drv(8, 0);
    draw_pages();
    for (i = 0; i < 4; i++) {
        drv(6, i == 3 ? 5 : 1);
        if (i < 2) phase_holes(secs, (int)i);
        else phase_flips(secs, FLIP_FREE);
        drv(7, 0);
    }
    drv(1, 0);
}

static void phase_vsync(u32 secs)
{
    static struct hist h, hi;
    u64 t0 = rdtsc(), end = t0 + tsc_hz * (secs > 5 ? 5 : secs), t, last = 0, a, up = 0;
    u32 k, n = 0;
    int was = inp(0x3DA) & 8, now;
    mark("phase v");
    memset(&h, 0, sizeof h);
    memset(&hi, 0, sizeof hi);
    a = rdtsc();
    for (k = 0; k < 2000; k++) (void)inp(0x3DA);
    t = rdtsc();
    note("\n[v] port 3DAh: one read takes %lu ns", (u32)((t - a) * 1000u / tsc_per_us / 2000u), 0, 0, 0);
    a = rdtsc();
    for (k = 0; k < 2000; k++) { outp(0x3D4, 0x0C); (void)inp(0x3D5); }
    t = rdtsc();
    note("; a 3D4h write and 3D5h read %lu ns\n", (u32)((t - a) * 1000u / tsc_per_us / 2000u), 0, 0, 0);
    do {
        now = inp(0x3DA) & 8;
        t = rdtsc();
        if (now && !was) {
            if (last) hist_add(&h, us_of(t - last));
            last = t;
            up = t;
            n++;
        } else if (!now && was && up) {
            hist_add(&hi, us_of(t - up));
        }
        was = now;
    } while (t < end);
    note("vsync: %lu retraces in %lu ms\n", n, us_of(t - t0) / 1000u, 0, 0);
    hist_note("vsync: from one retrace's start to the next", &h);
    hist_note("vsync: the retrace bit's length", &hi);
}

/* ---------------------------------------------------------------- main */

static void log_flush(void)
{
    FILE *f = fopen("C:\\VBEPACE.LOG", "a");
    if (f) {
        fputs(rep + rep_logged, f);
        fclose(f);
        rep_logged = rep_n;
    }
}

static int mode_is_set(void);

/* The video BIOS's image, summed at the start. In a VM Windows' blank fill
 * of the text pages can overwrite it when a full-screen DOS box ends
 * (docs/environment.md 5.7), and text printed before the host has put it
 * back runs through INT 10h into blanks: exception 0D. On a PC the image is
 * read-only and the wait ends at once. */
static u32 rom_start;

static u32 rom_sum(void)
{
    static u32 size;                        /* from the intact image */
    const u8 *p = (const u8 *)lin_ptr(0xC0000);
    u32 k, sum = 0;
    if (!size) {
        if (p[0] != 0x55 || p[1] != 0xAA) return 0;
        size = p[2] * 512u;
    }
    for (k = 0; k < size; k++) sum += p[k];
    return sum;
}

/* until the image is the start's again, 20 s at most: 0 = it is not */
static int rom_wait(void)
{
    u64 end = rdtsc() + tsc_hz * 20u;
    int waited = 0;
    while (rom_sum() != rom_start) {
        struct rmregs rm;
        if (!waited++) mark("the video BIOS's image is overwritten, waiting");
        if (rdtsc() > end) return 0;
        memset(&rm, 0, sizeof rm);
        rm.eax = 0x1680;                    /* the time slice to the others */
        rm_int(0x2F, &rm);
    }
    return 1;
}

static void finish(int code)
{
    timer_stop();
    if (mode_is_set()) {
        struct rmregs rm;
        mark("back: AX=0003h");
        memset(&rm, 0, sizeof rm);
        rm.eax = 0x0003;
        rm_int(0x10, &rm);
    }
    note("vbepace: exit %lu\n\n", (u32)code, 0, 0, 0);
    log_flush();
    if (rom_wait()) fputs(rep, stdout);
    else mark("the image stays overwritten: nothing printed");
    mark("done");
    exit(code);
}

static u32 secs;
static int mode = -1, mode_set;

static int mode_is_set(void) { return mode_set; }
static u32 mode_number(void) { return (u32)mode; }

/* the VBE mode, its pages drawn, at the first phase that needs it */
static void ensure_mode(void)
{
    union REGS r;
    u32 nmodes = 0, i, lin, total;
    u16 ax, *list;
    if (mode_set) return;
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0100;
    r.w.bx = 1024 / 16;
    int386(0x31, &r, &r);
    if (r.x.cflag) {
        note("DPMI 0100h failed: AX %04lx\n", r.w.ax, 0, 0, 0);
        finish(2);
    }
    dos_seg = r.w.ax;
    dos_sel = r.w.dx;
    memset(lin_ptr((u32)dos_seg * 16), 0, 1024);
    memcpy(lin_ptr((u32)dos_seg * 16), "VBE2", 4);
    mark("4F00h");
    ax = vbe(0x4F00, 0, 0, 0, 0);
    memcpy(&vi, lin_ptr((u32)dos_seg * 16), sizeof vi);
    total = (u32)vi.total_64k * 65536u;
    note("\n4F00h: AX %04lx, VBE %lx.%lx, %lu KB of video memory\n", ax, vi.version >> 8, vi.version & 0xFF, total >> 10);
    if (ax != 0x004F || memcmp(vi.sig, "VESA", 4)) finish(3);
    if (mode < 0) {
        list = (u16 *)lin_ptr((vi.modes >> 16) * 16 + (vi.modes & 0xFFFF));
        while (nmodes < 256 && list[nmodes] != 0xFFFF) nmodes++;
        for (i = 0; i < nmodes && mode < 0; i++) {
            u16 m = list[i];
            if (get_mode_info(m) == 0x004F && (vm.attr & 0x0091) == 0x0091 && vm.xres == 800 && vm.yres == 600 && vm.bpp == 8)
                mode = m;
        }
    }
    if (mode < 0 || get_mode_info((u16)mode) != 0x004F || (vm.attr & 0x0091) != 0x0091 || vm.bpp != 8) {
        note("no 8 bpp mode with a linear framebuffer (asked: %lx)\n", (u32)mode, 0, 0, 0);
        finish(4);
    }
    xres = vm.xres;
    yres = vm.yres;
    pitch = vi.version >= 0x0300 && vm.lin_pitch ? vm.lin_pitch : vm.pitch;
    page_bytes = pitch * yres;
    total_bytes = total;
    pages = total / page_bytes;
    if (pages > 7) pages = 7;               /* a ring like the game's */
    note("mode %03lx: %lux%lux8, %lu bytes a line", (u32)mode, xres, yres, pitch);
    note(", PhysBasePtr %08lx, ImagePages %lu, %lu page(s) used\n", vm.phys, vm.pages, pages, 0);
    if (pages < 2) finish(4);

    mark("4F02h");
    ax = vbe(0x4F02, (u16)(0x4000 | mode), 0, 0, 0);
    if (ax != 0x004F) {
        note("4F02h %04lx: AX %04lx\n", 0x4000u | (u32)mode, ax, 0, 0);
        finish(5);
    }
    mode_set = 1;
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0800;
    r.w.bx = (u16)(vm.phys >> 16);
    r.w.cx = (u16)vm.phys;
    r.w.si = (u16)((pages * page_bytes) >> 16);
    r.w.di = (u16)(pages * page_bytes);
    int386(0x31, &r, &r);
    if (r.x.cflag) {
        note("DPMI 0800h failed: AX %04lx\n", r.w.ax, 0, 0, 0);
        finish(6);
    }
    lin = (u32)r.w.bx << 16 | r.w.cx;
    fb = (volatile u8 *)lin_ptr(lin);
    mark("drawing");
    draw_pages();
    pmi_find();
    log_flush();
}

int main(int argc, char **argv)
{
    union REGS r;
    struct SREGS s;
    struct rmregs rm;
    const char *phases = argc > 2 ? argv[2] : "htvwnfp", *ph;

    secs = argc > 1 ? (u32)atoi(argv[1]) : 10;
    if (secs < 2 || secs > 120) secs = 10;
    if (argc > 3) mode = (int)strtoul(argv[3], NULL, 16);

    mark("start");
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0400;
    int386(0x31, &r, &r);
    note("vbepace: %lu s a phase; DPMI %lu.%02lu", secs, r.h.ah, r.h.al, 0);
    segread(&s);
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0006;
    r.w.bx = s.ds;
    int386(0x31, &r, &r);
    ds_base = r.x.cflag ? 0 : ((u32)r.w.cx << 16 | r.w.dx);
    rom_start = rom_sum();
    memset(&rm, 0, sizeof rm);
    rm.eax = 0x1600;
    rm_int(0x2F, &rm);
    if ((rm.eax & 0x7F) == 0) note(", no Windows", 0, 0, 0, 0);
    else note(", Windows %lu.%02lu", rm.eax & 0xFF, (rm.eax >> 8) & 0xFF, 0, 0);
    calibrate();
    note(", time-stamp counter %lu MHz (against the BIOS tick)\n", (u32)(tsc_hz / 1000000u), 0, 0, 0);
    note_s("phases \"%s\"\n", phases);

    for (ph = phases; *ph; ph++) {
        switch (*ph) {
        case 'h': phase_holes(secs, 0); break;
        case 't': phase_holes(secs, 1); break;
        case 'v': ensure_mode(); phase_vsync(secs); break;
        case 'w': ensure_mode(); phase_flips(secs, FLIP_WAIT); break;
        case 'n': ensure_mode(); phase_flips(secs, FLIP_OWN); break;
        case 'f': ensure_mode(); phase_flips(secs, FLIP_FREE); break;
        case 'p': ensure_mode(); phase_flips(secs, FLIP_PMI); break;
        case 'c': ensure_mode(); phase_crtc(secs); break;
        case 'm': ensure_mode(); phase_mem(secs); break;
        case 'r': ensure_mode(); phase_read(secs); break;
        case 'd': ensure_mode(); phase_visible(secs, 0); break;
        case 'g': ensure_mode(); phase_visible(secs, 2560); break;
        case 'G': ensure_mode(); phase_visible(secs, 5120); break;
        case 'x': ensure_mode(); phase_draw(secs); break;
        case '2': ensure_mode(); phase_second(); break;
        case 'a': ensure_mode(); phase_away(); break;
        case 'b': ensure_mode(); phase_bios(); break;
        case 'k': ensure_mode(); phase_bank(); break;
        case 's': ensure_mode(); phase_driver(secs); break;
        default: note_s("unknown phase in \"%s\"\n", ph); break;
        }
        log_flush();
    }
    finish(0);
    return 0;
}
