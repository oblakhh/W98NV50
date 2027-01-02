/* SPDX-License-Identifier: MIT */
/*
 * accel.c - nv50.drv's GDI channel (drv16/design.md section 3).
 *
 * The driver opens one channel through nv50core.vxd (CHAN_CREATE, which
 * also brings up the engines on first use), gives each of its memory
 * regions a selector (pushbuffer 64 KB, IB ring, control page, fence page)
 * and writes methods with pushbuf/pb.c and pb_nv50.c itself, as docs/architecture.md
 * wants: no VxD call per operation. Kicks write IB_PUT in the control page
 * (pb.c's default); waits read the fence page.
 *
 * Synchronisation with the DIB engine: accel_busy is set when work is
 * submitted; the PDevice's deBeginAccess (enable.c) calls accel_sync()
 * before the CPU touches pixels.
 *
 * D3: accel_bitblt() takes GDI's BitBlt on the screen for every ROP3
 * whose source is the screen or absent; the rest goes to the DIB engine.
 *
 * GPU work runs asynchronously: an operation is kicked and the driver
 * returns. Something waits for the GPU only before the CPU touches the
 * screen: the DIB engine's deBeginAccess (enable.c), the software cursor
 * (MoveCursor, SetCursor and CheckCursor, which USER may call from the
 * mouse interrupt: accel_cursor_*), mode sets, the DOS box and Disable.
 * The cursor lives in the framebuffer, so each operation still brackets
 * itself with DIB_BeginAccess/EndAccess CURSOREXCLUDE (while that is open
 * the DIB engine does not draw the cursor into the rectangle), and waits
 * before EndAccess only if the cursor's rectangle, as last reported by
 * MoveCursor/SetCursor, intersects the operation, because EndAccess then
 * draws the cursor back over it. With the hardware cursor (hwcur.c, M8:
 * hwcur_active) none of this runs: the DIB engine has no cursor, the
 * brackets are skipped and the cursor entry points do not wait.
 *
 * Waits (CLAUDE.md rule 7): spin on the fence page for a while (an
 * operation normally ends within microseconds), then hand the wait to the
 * core through FENCE_WAIT. The core keeps time itself (RDTSC), decodes
 * PGRAPH traps while it waits (no IRQ yet) and on timeout logs PGRAPH and
 * PFIFO state to COM1. If that wait fails too, acceleration is switched off
 * for good, the last operation goes to the debug port, and the driver
 * carries on in software. (The first version timed its own wait on the
 * BIOS tick counter at 0040:006C; that left the hang unexplained, see
 * docs/history/hardware-2026-12-13.md.)
 */
#include <string.h>     /* _fmemset */
#include "nv50drv.h"
#include "pb.h"
#include "pb_nv50.h"
#include "nv50_classes.h"
#include "hw/nv50_defs.h"
#include <i86.h>

#define GDI_PB_SIZE     0x10000ul       /* one 64 KB selector (PB_FAR) */
#define GDI_IB_ENTRIES  512u
#define SPIN_POLLS      5000u           /* REF reads before the long wait */

BOOL accel_busy = FALSE;

/* The software cursor as USER last set it (DDK98 CURSORSHAPE). */
typedef struct {
    short xHotSpot, yHotSpot;
    short cx, cy;
    short cbWidth;
    BYTE  Planes;
    BYTE  BitsPixel;
} NV_CURSORSHAPE;
static BOOL cur_known, cur_visible;
static int cur_x, cur_y, cur_hx, cur_hy, cur_w, cur_h;
static BOOL enabled = TRUE;             /* NV50_ESC_ACCEL (control.c) */

static struct pb gdi;
static struct nv50_chan_create_out chan;
static gpu_addr fb_gpu;
static DWORD fb_gpu_size;               /* VRAM [0, fb_gpu_size) is mapped at fb_gpu; the screen starts at dwFbOffset in it */

/* Rows of the 2D surface over the scanout window from the framebuffer's
 * base: the visible screen plus the off-screen rows below it
 * (SaveScreenBitmap), at most 8192. */
static WORD surf_rows(void)
{
    DWORD r = wScreenPitchBytes && fb_gpu_size > dwFbOffset ? (fb_gpu_size - dwFbOffset) / wScreenPitchBytes : 0;
    if (r > 8192) r = 8192;
    if (r < wScreenY) r = wScreenY;
    return (WORD)r;
}
static BOOL ready, broken;
/* This mode is drawn in software: its self-test failed, or the 2D engine
 * cannot take its pitch. Unlike `broken` (a GPU hang or channel error,
 * for good), the next mode set clears it. */
static BOOL mode_bad;
static u32 last_seq;
static DWORD n_slow;                    /* waits that needed the core */
static void log_counts(void);
static DWORD n_irq_late;
static u32 st_op, st_rop;               /* 2D OPERATION/ROP as last emitted */
static DWORD st_surf_key[2];            /* 2D destination/source surface as last emitted (set_surface) */
static WORD st_pat_bpp;                 /* depth the 2D pattern state was last set for */

/* The last operation handed to the GPU, for the hang report. */
static char last_kind = '-';
static WORD last_a, last_b, last_c, last_d, last_e, last_f;

static void give_up(const char *why)
{
    broken = TRUE;
    ready = FALSE;
    accel_busy = FALSE;
    dbg_printf("accel: %s; GPU acceleration off (fence page %lx, last fence %lx, last op %c %u,%u %u,%u %u,%u)\n",
               why, gdi.fence ? PB_RD32(gdi.fence) : 0ul, last_seq, last_kind, last_a, last_b, last_c, last_d,
               last_e, last_f);
}

/* Has the GPU passed the last fence? One 32-bit read of the channel's
 * REF counter (pb_ref) and of last_seq each: either may be read at
 * interrupt time (pb.h PB_RD32). */
static BOOL ref_passed(void)
{
    return (long)(PB_RD32(gdi.ctrl + PB_CHAN_REF) - PB_RD32(&last_seq)) >= 0;
}

/* The long wait (CLAUDE.md rule 7): up to about 2 s of REF reads (about
 * 1.3 us each), then the core logs PGRAPH/PFIFO state through a short
 * FENCE_WAIT that cannot succeed (the fence page is not used by pb_ref
 * fences, so its value + 1 never arrives), and acceleration goes off. */
#define LONG_POLLS 1500000ul
static BOOL long_wait(const char *what)
{
    struct nv50_fence_wait_in in;
    struct nv50_fence_wait_out out;
    DWORD n, e;
    n_slow++;
    for (n = 0; n < LONG_POLLS; n++)
        if (ref_passed()) return TRUE;
    in.chan = chan.chan;
    in.seq = PB_RD32(gdi.fence) + 1;
    in.timeout_ms = 50;
    out.status = 0xFFFFFFFFul;
    out.current_seq = 0;
    e = nvvxd_call(NV50_IOCTL_FENCE_WAIT, &in, &out);
    dbg_printf("accel: %s: REF %lx, want %lx after 2 s; core FENCE_WAIT %lu status %lx (hang state on COM1)\n",
               what, PB_RD32(gdi.ctrl + PB_CHAN_REF), PB_RD32(&last_seq), e, out.status);
    give_up("GPU did not finish");
    return FALSE;
}

/* pb.c asks this while it waits for ring or IB space. */
static int ring_wait(struct pb *p, u32 polls, void *ctx)
{
    (void)p; (void)ctx;
    if (polls % SPIN_POLLS != SPIN_POLLS - 1) return 0;
    if (polls / SPIN_POLLS >= 3) {
        give_up("no pushbuffer/IB space with the GPU idle");
        return 1;
    }
    return long_wait("ring space") ? 0 : 1;
}

/* The DirectDraw block's copy of last_seq (dd.c): nv50hal.dll waits for
 * it before the CPU touches the primary. */
static DWORD FAR *seq_mirror;

void accel_set_seq_mirror(DWORD FAR *p)
{
    seq_mirror = p;
    if (p) PB_WR32(p, PB_RD32(&last_seq));
}

DWORD accel_ctrl_flat(void)
{
    return ready ? chan.ctrl_lin : 0;
}

static BOOL kick(void)
{
    u32 seq = pb_ref(&gdi);
    if (!seq || pb_kick(&gdi)) {
        if (!broken) give_up("fence/kick refused");
        return FALSE;
    }
    PB_WR32(&last_seq, seq);            /* one store: the cursor reads it at interrupt time */
    if (seq_mirror) PB_WR32(seq_mirror, seq);   /* and other processes (nv50hal.dll) */
    accel_busy = TRUE;
    return TRUE;
}

void accel_sync(void)
{
    u32 n;
    if (!accel_busy) return;
    for (n = 0; n < SPIN_POLLS; n++) {
        if (ref_passed()) {
            accel_busy = FALSE;
            return;
        }
    }
    if (long_wait("sync"))
        accel_busy = FALSE;
}

/* The same for the cursor entry points, which USER calls at interrupt
 * time: no call into the VxD from there, only a bounded spin (about
 * 50 ms). A queue that takes longer is not a hang yet: the cursor is then
 * drawn without waiting (at worst a cursor-sized glitch the next repaint
 * fixes) and the next wait in normal context decides. */
#define IRQ_SPIN_POLLS 40000u
static void accel_sync_irq(void)
{
    u32 n;
    if (!accel_busy) return;
    for (n = 0; n < IRQ_SPIN_POLLS; n++) {
        if (ref_passed()) {
            accel_busy = FALSE;
            return;
        }
    }
    n_irq_late++;
}

static u32 surface_format(void)
{
    switch (wBpp) {
    case 8:  return NV_G80_SURFACE_FORMAT_R8_UNORM;
    case 16: return NV_G80_SURFACE_FORMAT_B5G6R5_UNORM;
    default: return NV_G80_SURFACE_FORMAT_BGRA8_UNORM;
    }
}

BOOL accel_init(void)
{
    struct nv50_chan_create_in in;
    WORD s_pb, s_ib, s_ctrl, s_fence;
    DWORD e;

    if (ready) return TRUE;
    if (broken) return FALSE;
    in.client_type = NV50_CLIENT_GDI;
    in.pb_size = GDI_PB_SIZE;
    in.ib_entries = GDI_IB_ENTRIES;
    e = nvvxd_call(NV50_IOCTL_CHAN_CREATE, &in, &chan);
    if (e) {
        dbg_printf("accel: CHAN_CREATE failed (%lu), software only\n", e);
        broken = TRUE;
        return FALSE;
    }
    e = nvvxd_call(NV50_IOCTL_GET_INFO, NULL, &nvinfo);
    fb_gpu = nvinfo.fb_gpu;
    fb_gpu_size = nvinfo.fb_gpu_size;
    if (e || !fb_gpu || chan.pb_size > GDI_PB_SIZE) {
        dbg_printf("accel: GET_INFO %lu, fb_gpu %lx, pb %lu bytes: software only\n", e, (DWORD)fb_gpu, chan.pb_size);
        broken = TRUE;
        return FALSE;
    }
    s_pb = dpmi_selector(chan.pb_lin, chan.pb_size);
    s_ib = dpmi_selector(chan.ib_lin, chan.ib_entries * 8ul);
    s_ctrl = dpmi_selector(chan.ctrl_lin, 0x2000);
    s_fence = dpmi_selector(chan.fence_lin, 0x1000);
    if (!s_pb || !s_ib || !s_ctrl || !s_fence) {
        dbg_printf("accel: selectors failed, software only\n");
        broken = TRUE;
        return FALSE;
    }
    pb_init_ptrs(&gdi, (volatile u32 PB_FAR *)MK_FP(s_pb, 0), chan.pb_gpu, chan.pb_size,
                 (volatile u32 PB_FAR *)MK_FP(s_ib, 0), chan.ib_gpu, chan.ib_entries,
                 (volatile u8 PB_FAR *)MK_FP(s_ctrl, 0), (volatile u32 PB_FAR *)MK_FP(s_fence, 0),
                 chan.fence_gpu, chan.chan);
    gdi.wait = ring_wait;
    gdi.submit = NULL;                  /* direct: IB_PUT in the control page */
    if (pb_nv50_hwctx(&gdi) || !kick()) return FALSE;
    st_op = NV50_2D_OPERATION_SRCCOPY;  /* as hwctx leaves it */
    st_rop = 0x100;                     /* not set yet */
    st_surf_key[0] = st_surf_key[1] = 0;
    st_pat_bpp = 0;
    accel_sync();
    if (broken) return FALSE;
    ready = TRUE;
    dbg_printf("accel: GDI channel %lu, pb %lx (%lu KB), fence %lu, scanout window at GPU %lx%08lx, screen at +%lx\n",
               chan.chan, chan.pb_lin, chan.pb_size >> 10, PB_RD32(gdi.fence), (DWORD)(fb_gpu >> 32), (DWORD)fb_gpu,
               dwFbOffset);
    return TRUE;
}

static BOOL depth_ok(void)
{
    if (mode_bad) return FALSE;
    if (wScreenPitchBytes % 64) {           /* see modes.c SetDisplayMode */
        dbg_printf("accel: pitch %u is not a multiple of 64: %ux%ux%u in software\n", wScreenPitchBytes,
                   wScreenX, wScreenY, wBpp);
        mode_bad = TRUE;
        return FALSE;
    }
    return wBpp == 8 || wBpp == 16 || wBpp == 32;
}

void accel_mode_changing(void)
{
    mode_bad = FALSE;
}

/* The 2D object's destination (0) and source (1) surface as last
 * emitted: the screen with this pitch, format and height. Re-sent only
 * when one of them changes (a mode set), not with every operation; the
 * caller has reserved PB_NV50_2D_SURFACE_WORDS for each. */
static void set_surface(int src, u32 fmt)
{
    WORD rows = surf_rows();
    DWORD key = (DWORD)wScreenPitchBytes << 16 ^ (DWORD)rows << 4 ^ fmt ^ (DWORD)wScreenX << 20 ^ dwFbOffset >> 8;
    if (st_surf_key[src] == key) return;
    /* the screen in the window at the framebuffer's base (API 5, modes.c) */
    pb_nv50_2d_surface(&gdi, src, fb_gpu + dwFbOffset, wScreenPitchBytes, wScreenX, rows, fmt);
    st_surf_key[src] = key;
}

/* Emits OPERATION/ROP when they differ from what the 2D object has; the
 * caller has reserved PB_NV50_2D_OPERATION_WORDS. */
static void set_op(u32 op, u32 rop)
{
    if (op == st_op && (op != NV50_2D_OPERATION_ROP || rop == st_rop)) return;
    pb_nv50_2d_operation(&gdi, op, rop);
    st_op = op;
    st_rop = op == NV50_2D_OPERATION_ROP ? rop : 0x100;
}

/* A brush as the 2D engine's pattern. */
struct pat {
    BYTE kind;                          /* PAT_NONE, PAT_MONO, PAT_COLOR */
    BOOL solid;                         /* one colour: color */
    DWORD color, c0, c1, lo, hi;        /* mono: colours for 0 and 1 bits, the 64 bits */
    const u32 FAR *cells;               /* colour: the 8x8 cells in the mode's format */
};
#define PAT_NONE  0
#define PAT_MONO  1
#define PAT_COLOR 2

static u32 pattern_color_format(void)
{
    switch (wBpp) {
    case 8:  return NV50_2D_PATTERN_COLOR_FORMAT_X16A8Y8;
    case 16: return NV50_2D_PATTERN_COLOR_FORMAT_A16R5G6B5;
    default: return NV50_2D_PATTERN_COLOR_FORMAT_A8R8G8B8;
    }
}

static u32 pattern_words(const struct pat FAR *pt)
{
    return pt->kind == PAT_COLOR ? PB_NV50_2D_PATTERN_COLOR_WORDS : PB_NV50_2D_PATTERN_MONO_WORDS;
}

/* The pattern for a ROP operation. One that does not use the pattern still
 * needs pattern state that fits the destination: after a switch from 32 to
 * 8 bpp, DSTINVERT on the screen raised PGRAPH DATA_ERROR 0x38 (not in
 * envytools; next to its 2D format errors 0x33/0x34) on the coordinates,
 * with a 32 bpp pattern left from before (gdibench matrix, 2026-11-02). So
 * in a new depth such an operation first loads a neutral mono pattern in
 * the current format. */
static void emit_pattern(const struct pat FAR *pt)
{
    if (pt->kind == PAT_MONO) {
        u32 a = wBpp == 32 ? 0xFF000000ul : 0;
        pb_nv50_2d_pattern_mono(&gdi, 0, 0, pattern_color_format(), pt->c0 | a, pt->c1 | a, pt->lo, pt->hi);
        st_pat_bpp = wBpp;
    } else if (pt->kind == PAT_COLOR) {
        pb_nv50_2d_pattern_color(&gdi, 0, 0, wBpp, pt->cells);
        st_pat_bpp = wBpp;
    } else if (st_pat_bpp != wBpp) {
        pb_nv50_2d_pattern_mono(&gdi, 0, 0, pattern_color_format(), 0, 0, 0, 0);
        st_pat_bpp = wBpp;
    }
}

/* [x0, x1) x [y0, y1) with a raster operation that has no source operand. */
static BOOL accel_rop_fill(WORD x0, WORD y0, WORD x1, WORD y1, BYTE rop, const struct pat FAR *pt)
{
    u32 fmt = surface_format();
    if (!pb_space(&gdi, PB_NV50_2D_OPERATION_WORDS + pattern_words(pt) + PB_NV50_2D_SURFACE_WORDS +
                        PB_NV50_2D_FILL_WORDS)) {
        give_up("no ring space for a ROP fill");
        return FALSE;
    }
    set_op(NV50_2D_OPERATION_ROP, rop);
    emit_pattern(pt);
    set_surface(0, fmt);
    pb_nv50_2d_fill(&gdi, fmt, 0, x0, y0, x1, y1);
    last_kind = 'R'; last_a = x0; last_b = y0; last_c = x1; last_d = y1; last_e = rop; last_f = pt->kind;
    return kick();
}

/* Screen to screen with a raster operation (source, pattern, destination). */
static BOOL accel_rop_copy(WORD dx, WORD dy, WORD sx, WORD sy, WORD w, WORD h, BYTE rop, const struct pat FAR *pt)
{
    u32 fmt = surface_format();
    if (!pb_space(&gdi, PB_NV50_2D_OPERATION_WORDS + pattern_words(pt) + 2 * PB_NV50_2D_SURFACE_WORDS +
                        PB_NV50_2D_BLIT_WORDS)) {
        give_up("no ring space for a ROP copy");
        return FALSE;
    }
    set_op(NV50_2D_OPERATION_ROP, rop);
    emit_pattern(pt);
    set_surface(0, fmt);
    set_surface(1, fmt);
    pb_nv50_2d_blit(&gdi, dx, dy, w, h, sx, sy);
    last_kind = 'X'; last_a = dx; last_b = dy; last_c = w; last_d = h; last_e = rop; last_f = pt->kind;
    return kick();
}

/* Solid fill of [x0, x1) x [y0, y1) on the visible screen; color in the
 * mode's pixel format (the DIB engine's physical colour). */
BOOL accel_fill(WORD x0, WORD y0, WORD x1, WORD y1, DWORD color)
{
    u32 fmt;
    if (!ready || !depth_ok() || x0 >= x1 || y0 >= y1) return FALSE;
    fmt = surface_format();
    if (!pb_space(&gdi, PB_NV50_2D_OPERATION_WORDS + PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_FILL_WORDS)) {
        give_up("no ring space for a fill");
        return FALSE;
    }
    set_op(NV50_2D_OPERATION_SRCCOPY, 0);
    set_surface(0, fmt);
    pb_nv50_2d_fill(&gdi, fmt, color, x0, y0, x1, y1);
    last_kind = 'F'; last_a = x0; last_b = y0; last_c = x1; last_d = y1;
    last_e = (WORD)(color >> 16); last_f = (WORD)color;
    return kick();
}

/* Copy w x h from (sx, sy) to (dx, dy) on the visible screen; the regions
 * may overlap (hwctx sets SET_PIXELS_FROM_MEMORY_SAFE_OVERLAP). */
BOOL accel_copy(WORD dx, WORD dy, WORD sx, WORD sy, WORD w, WORD h)
{
    u32 fmt;
    if (!ready || !depth_ok() || !w || !h) return FALSE;
    fmt = surface_format();
    if (!pb_space(&gdi, PB_NV50_2D_OPERATION_WORDS + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS)) {
        give_up("no ring space for a copy");
        return FALSE;
    }
    set_op(NV50_2D_OPERATION_SRCCOPY, 0);
    set_surface(0, fmt);
    set_surface(1, fmt);
    pb_nv50_2d_blit(&gdi, dx, dy, w, h, sx, sy);
    last_kind = 'C'; last_a = dx; last_b = dy; last_c = w; last_d = h; last_e = sx; last_f = sy;
    return kick();
}

/* ------------------------------------------------------------- self-test */

/* Pixel (x, y) of the screen through the framebuffer selector; only for
 * offsets below 64 KB (the self-test's rows 0..5, x < 256: pitches up to
 * 10900 bytes). */
static DWORD read_px(WORD x, WORD y)
{
    DWORD off = (DWORD)y * wScreenPitchBytes + (DWORD)x * (wBpp >> 3);
    const BYTE FAR *p = (const BYTE FAR *)MK_FP(ScreenSelector, (WORD)off);
    if (off + 4 > 0x10000ul) return 0xFFFFFFFFul;
    if (wBpp == 8) return *p;
    if (wBpp == 16) return *(const WORD FAR *)p;
    return *(const DWORD FAR *)p & 0x00FFFFFFul;
}

static DWORD pix(DWORD rgb)
{
    if (wBpp == 8) return rgb & 0xFF;
    if (wBpp == 16) return rgb & 0xFFFF;
    return rgb & 0x00FFFFFFul;
}

#define TEST_W 256u
#define TEST_H 6u
#define TEST_A 0x00A5C3E1ul
#define TEST_B 0x003C5A78ul
#define TEST_C 0x0012F00Ful

/* Black over the self-test's pixels, by the CPU: it does not depend on
 * what was tested. Index 0 at 8 bpp, as clear_picture (modes.c) leaves the
 * rest of the picture, so that no palette shows the strip. */
static void clear_strip(void)
{
    WORD y, n = TEST_W * (wBpp >> 3);
    for (y = 0; y < TEST_H; y++) {
        DWORD off = (DWORD)y * wScreenPitchBytes;
        if (off + n > 0x10000ul) return;
        _fmemset(MK_FP(ScreenSelector, (WORD)off), 0, n);
    }
}

/* Checks fill and overlapping copies on the card, top left of the screen.
 * Copies to the right and downwards are the cases a naive front-to-back
 * copy gets wrong. On a wrong pixel acceleration is switched off.
 * The display already shows these rows, and a full-screen game may leave
 * them as they are for some frames: the pattern goes again before anything
 * is judged or logged, on every way out. */
BOOL accel_selftest(void)
{
    static const struct { const char *what; WORD x, y; DWORD want; } px[] = {
        { "fill", 200, 5, TEST_C },       { "fill", 10, 0, TEST_A },
        { "copy right", 40, 0, TEST_A },  { "copy right", 100, 0, TEST_B },
        { "copy right", 159, 0, TEST_B }, { "copy right", 160, 0, TEST_C },
        { "copy down", 5, 2, TEST_A },    { "copy down", 5, 3, TEST_A },
        { "copy down", 5, 4, TEST_B },    { "copy down", 5, 5, TEST_C },
    };
#define TEST_PX (sizeof px / sizeof px[0])
    DWORD got[TEST_PX];
    WORD i;
    BOOL ok;
    if (!ready || !depth_ok()) return FALSE;
    /* Rows 0 to 5 only: read_px reaches the first 64 KB of the screen,
     * which at 1600x1200x32 (pitch 6400) ends in row 10 (a layout down to
     * row 13 failed there, 2026-11-02). Background C, then row 0:
     * [0,64) A, [64,128) B; rows 2 = A, 3 = B, 16 wide. Then the row copied
     * 32 to the right, the two rows one down. */
    ok = accel_fill(0, 0, TEST_W, TEST_H, pix(TEST_C)) &&
         accel_fill(0, 0, 64, 1, pix(TEST_A)) && accel_fill(64, 0, 128, 1, pix(TEST_B)) &&
         accel_fill(0, 2, 16, 3, pix(TEST_A)) && accel_fill(0, 3, 16, 4, pix(TEST_B)) &&
         accel_copy(32, 0, 0, 0, 128, 1) && accel_copy(0, 3, 0, 2, 16, 2);
    accel_sync();
    if (broken) ok = FALSE;
    for (i = 0; ok && i < TEST_PX; i++)
        got[i] = read_px(px[i].x, px[i].y);
    clear_strip();
    if (!ok) return FALSE;
    for (i = 0; i < TEST_PX; i++) {
        if (got[i] == pix(px[i].want)) continue;
        dbg_printf("accel: self-test %s: pixel %u,%u = %lx, want %lx\n", px[i].what, px[i].x, px[i].y, got[i],
                   pix(px[i].want));
        ok = FALSE;
    }
    dbg_printf("accel: self-test %ux%ux%u: %s\n", wScreenX, wScreenY, wBpp, ok ? "ok" : "FAILED, this mode in software");
    if (!ok) mode_bad = TRUE;
    return ok;
}

/* ---------------------------------------------------------------- BitBlt */

static DWORD n_fill, n_copy, n_soft;   /* counts for the debug log */
static DWORD n_cursor_sync;             /* operations that waited because of the cursor */

/* Why a BitBlt went to the DIB engine, for choosing what to accelerate
 * next (drv16/design.md section 3); logged with the GPU counts. */
enum { WHY_OFF, WHY_DST_MEM, WHY_BOUNDS, WHY_BRUSH, WHY_SRC_MEM, WHY_GPU, WHY_SMALL, WHY_N };

/* Pure fills (no destination or source read) smaller than this go to the
 * DIB engine: with BAR1 write-combining the CPU fills at about
 * 2.4 us + n / 680 us for n pixels, the GPU path costs about 15.6 us +
 * n / 1800 us when operations come back to back (gdibench 2026-11-02:
 * 64x64 8 vs 18 us, 512x512 362 vs 161 us), crossing near 14000 pixels;
 * a single fill on an idle GPU costs about 10 us, crossing lower. Anything
 * that reads the screen stays on the GPU at any size: CPU reads of VRAM
 * run at about 3 MB/s. */
#define SMALL_FILL_PIXELS 12288ul
static DWORD why[WHY_N];
#define ROP_SLOTS 6
static BYTE  rop_id[ROP_SLOTS];
static DWORD rop_n[ROP_SLOTS], rop_other;
static DWORD src_same, src_mono, src_other;    /* WHY_SRC_MEM by source depth */
static DWORD n_s2m, px_s2m;                     /* screen -> memory BitBlts and their pixels */
static DWORD n_text, n_text_opaque;            /* ExtTextOut on the screen (dibcall.c) */

static void note_rop(BYTE rop)
{
    int i;
    for (i = 0; i < ROP_SLOTS; i++) {
        if (rop_n[i] && rop_id[i] == rop) { rop_n[i]++; return; }
        if (!rop_n[i]) { rop_id[i] = rop; rop_n[i] = 1; return; }
    }
    rop_other++;
}

/* Switch GPU drawing off (0) or on (1), or only ask (0xFFFF); returns the
 * previous setting. For measuring (tools/win98/gdibench). */
BOOL accel_enable(WORD on)
{
    BOOL was = enabled;
    if (on != 0xFFFF) {
        accel_sync();
        enabled = on != 0;
        dbg_printf("accel: GPU drawing %s by escape\n", enabled ? "on" : "off");
    }
    return was;
}

/* MoveCursor (dibcall.c), possibly at interrupt time: the DIB engine is
 * about to draw the cursor (not with the hardware cursor: nothing waits). */
void accel_cursor_move(int x, int y)
{
    cur_x = x;
    cur_y = y;
    if (!hwcur_active) accel_sync_irq();
}

void accel_cursor_check(void)
{
    if (!hwcur_active) accel_sync_irq();
}

/* SetCursor: the DIB engine is about to erase its cursor (if it has one)
 * and draw the new one (if the hardware does not take it): the wait is
 * for the erase, so only when the software cursor was in use. */
void accel_cursor_shape(LPVOID shape)
{
    const NV_CURSORSHAPE FAR *cs = (const NV_CURSORSHAPE FAR *)shape;
    if (!hwcur_active) accel_sync_irq();
    if (cs) {
        cur_hx = cs->xHotSpot;
        cur_hy = cs->yHotSpot;
        cur_w = cs->cx;
        cur_h = cs->cy;
    }
    cur_visible = cs != NULL;
    cur_known = TRUE;
}

/* Does the cursor (1 pixel of margin) meet the inclusive rectangle? */
static BOOL cursor_hits(int l, int t, int r, int b)
{
    int cl, ct;
    if (hwcur_active) return FALSE;     /* the display engine draws it: nothing in the framebuffer */
    if (!cur_known) return TRUE;
    if (!cur_visible) return FALSE;
    cl = cur_x - cur_hx - 1;
    ct = cur_y - cur_hy - 1;
    return !(r < cl || l > cl + cur_w + 1 || b < ct || t > ct + cur_h + 1);
}

/* SaveScreenBitmap (DDI ordinal 92, dibcall.c) for menus, tooltips and
 * other CS_SAVEBITS windows: USER saves the screen under such a window
 * and restores it when the window goes. Without this, USER copies the
 * screen into a memory bitmap, i.e. the CPU reads VRAM (about 3 MB/s).
 * Here the GPU copies the rectangle to the same x, y + screen height in
 * the off-screen rows of the scanout window and back. One saved bitmap
 * at a time, as the DDI has it (USER keeps no handle); a second save,
 * a rectangle that does not fit, or a restore of another rectangle fail
 * (return 0), and USER falls back to its own way. Mode sets and the DOS
 * box discard it (the VBIOS may have written there). */
static BOOL ssb_held;
static WORD ssb_l, ssb_t, ssb_w, ssb_h;
static DWORD n_ssb[4];                  /* save, restore, discard, failed */

void accel_ssb_discard(void)
{
    ssb_held = FALSE;
}

/* Screen-to-screen copy with the cursor excluded from the source and the
 * destination (the saved bits must not contain the cursor). */
static BOOL ssb_copy(WORD dx, WORD dy, WORD sx, WORD sy, WORD w, WORD h)
{
    BOOL ok, excl = !hwcur_active;
    if (excl) DIB_BeginAccess((LPPDEVICE)lpDriverPDevice, ssb_l, ssb_t, ssb_l + w - 1, ssb_t + h - 1, CURSOREXCLUDE);
    ok = accel_copy(dx, dy, sx, sy, w, h);
    if (cursor_hits(ssb_l, ssb_t, ssb_l + w - 1, ssb_t + h - 1)) accel_sync();
    if (excl) DIB_EndAccess((LPPDEVICE)lpDriverPDevice, CURSOREXCLUDE);
    return ok && !broken;
}

WORD accel_save_screen(LPRECT rc, WORD cmd)
{
    WORD l, t, w, h;
    BOOL ok = FALSE;
    static int logged;

    if (cmd == 2) {                     /* SSB_DISCARD */
        ssb_held = FALSE;
        n_ssb[2]++;
        return 1;
    }
    if (!ready || !enabled || !depth_ok() || !rc || cmd > 1 ||
        rc->left < 0 || rc->top < 0 || rc->right > (int)wScreenX || rc->bottom > (int)wScreenY ||
        rc->left >= rc->right || rc->top >= rc->bottom)
        goto fail;
    l = rc->left; t = rc->top; w = rc->right - rc->left; h = rc->bottom - rc->top;
    if ((DWORD)wScreenY + t + h > surf_rows()) goto fail;
    if (dd_window_taken()) {            /* a DirectDraw flip chain lives there now: GDI repaints */
        ssb_held = FALSE;
        goto fail;
    }
    if (cmd == 0) {                     /* SSB_SAVE */
        if (ssb_held) goto fail;
        ssb_l = l; ssb_t = t; ssb_w = w; ssb_h = h;
        ok = ssb_copy(l, wScreenY + t, l, t, w, h);
        ssb_held = ok;
    } else {                            /* SSB_RESTORE */
        if (!ssb_held || l != ssb_l || t != ssb_t || w != ssb_w || h != ssb_h) goto fail;
        ok = ssb_copy(l, t, l, wScreenY + t, w, h);
        ssb_held = FALSE;
    }
    if (!ok) goto fail;
    n_ssb[cmd]++;
    if (logged < 8) {
        logged++;
        dbg_printf("accel: SaveScreenBitmap %s %u,%u %ux%u\n", cmd ? "restore" : "save", l, t, w, h);
    }
    return 1;
fail:
    n_ssb[3]++;
    if (logged < 8) {
        logged++;
        dbg_printf("accel: SaveScreenBitmap %u (%d,%d)-(%d,%d) refused (held %u)\n", cmd,
                   rc ? rc->left : -1, rc ? rc->top : -1, rc ? rc->right : -1, rc ? rc->bottom : -1, ssb_held);
    }
    return 0;
}

/* Debug (escape NV50_ESC_TRAP): make PGRAPH trap on purpose with an
 * invalid 2D OPERATION value (the enum ends at 6), then wait for the
 * fence after it. With the VxD's IRQ the core decodes and acknowledges
 * the trap at once and the wait ends; without it the wait runs into its
 * 2 s and acceleration goes off. TRUE if acceleration is still on. */
BOOL accel_trap_test(void)
{
    if (!ready) return FALSE;
    accel_sync();
    if (!pb_space(&gdi, 2)) return FALSE;
    pb_method1(&gdi, NV50_SUBCH_2D, NV50_2D_OPERATION, 7);
    st_op = 0x100;                      /* the next operation sets OPERATION again */
    dbg_printf("accel: trap test: 2D OPERATION 7 sent\n");
    if (!kick()) return FALSE;
    accel_sync();
    dbg_printf("accel: trap test: %s\n", broken ? "the wait failed, acceleration off" : "fence passed");
    return !broken;
}

void accel_log(void)
{
    log_counts();
}

DWORD accel_count(void)
{
    return n_fill + n_copy;
}

/* BitBlt and ExtTextOut onto the screen, however they are drawn (dibcall.c):
 * for the HAL's flip chain shadows (dd.c dd_screen_drawn) */
void accel_note_draw(LPDIBENGINE dst)
{
    if (dst && dst->deBitsSelector == ScreenSelector && (dst->deFlags & VRAM)) dd_screen_drawn();
}

void accel_note_text(LPDIBENGINE dst, BOOL opaque)
{
    if (dst && dst->deBitsSelector == ScreenSelector && (dst->deFlags & VRAM)) {
        n_text++;
        if (opaque) n_text_opaque++;
    }
}

static void log_counts(void)
{
    dbg_printf("accel: BitBlt by GPU: %lu fills, %lu copies (%lu waited for the cursor); %lu to the DIB engine; "
               "%lu slow waits, %lu cursor waits cut short\n", n_fill, n_copy, n_cursor_sync, n_soft, n_slow, n_irq_late);
    dbg_printf("accel:   DIB engine because: off %lu, small fill %lu, dst not screen %lu, bounds %lu, brush %lu, "
               "src in memory %lu (same depth %lu, 1 bpp %lu, other %lu), GPU failed %lu\n",
               why[WHY_OFF], why[WHY_SMALL], why[WHY_DST_MEM], why[WHY_BOUNDS], why[WHY_BRUSH], why[WHY_SRC_MEM],
               src_same, src_mono, src_other, why[WHY_GPU]);
    dbg_printf("accel:   SaveScreenBitmap: %lu saved, %lu restored, %lu discarded, %lu refused; "
               "screen->memory %lu (%lu pixels)\n", n_ssb[0], n_ssb[1], n_ssb[2], n_ssb[3], n_s2m, px_s2m);
    dbg_printf("accel:   memory-source rops: %02x:%lu %02x:%lu %02x:%lu %02x:%lu %02x:%lu %02x:%lu other %lu; "
               "ExtTextOut on screen %lu (opaque %lu)\n",
               rop_id[0], rop_n[0], rop_id[1], rop_n[1], rop_id[2], rop_n[2], rop_id[3], rop_n[3],
               rop_id[4], rop_n[4], rop_id[5], rop_n[5], rop_other, n_text, n_text_opaque);
}

static BOOL on_screen(LPDIBENGINE d)
{
    return d && (d->deFlags & VRAM) && !(d->deFlags & BUSY) &&
           d->deBitsSelector == ScreenSelector && d->deBitsOffset == 0;
}

/* The brush as a pattern, from what DIB_RealizeObject left (dibeng16.h):
 * - solid (BS_SOLID, COLORSOLID): one colour, the first cell of the colour
 *   pattern;
 * - from a 1 bpp bitmap (PATTERNMONO): the mono bits, coloured at draw time
 *   from the DC: 0 bits in the text colour, 1 bits in the background
 *   colour (Windows' rule for mono to colour);
 * - anything else (hatched with an opaque background, dithered, colour
 *   bitmaps): the colour pattern.
 * Hatched brushes on a transparent background leave pixels alone, which a
 * pattern cannot express: FALSE, the DIB engine draws it. Rows top-down,
 * the brush origin already applied by the realisation (checked by
 * tools/win98/gdibench check). */
static BOOL brush_pattern(LPBRUSH b, LPDRAWMODE dm, struct pat FAR *pt)
{
    const DIB_Brush8 FAR *h = (const DIB_Brush8 FAR *)b;
    const BYTE FAR *bits;
    int y;
    static int logged;
    /* dp*BrushBpp is a format code ("Brush Bits per pixel format", DDK
     * dibeng.h): 8 and 32 in those modes, but 20 (0x14) in the 5-6-5 16 bpp
     * mode (seen 2026-11-02, flags then 0x81: COLORSOLID plus 0x80, which
     * the DDK does not name). */
    BOOL fmt_ok = h && (h->dp8BrushBpp == wBpp || (wBpp == 16 && h->dp8BrushBpp == 20));
    if (h && !fmt_ok && logged < 6) {
        logged++;
        dbg_printf("accel: brush not used: flags %x format %u style %u (mode %u bpp)\n", h->dp8BrushFlags,
                   h->dp8BrushBpp, h->dp8BrushStyle, wBpp);
    }
    if (!fmt_ok) return FALSE;
    if (h->dp8BrushStyle == BS_NULL) return FALSE;
    switch (wBpp) {
    case 8:  bits = ((const DIB_Brush8 FAR *)b)->dp8BrushBits; break;
    case 16: bits = ((const DIB_Brush16 FAR *)b)->dp16BrushBits; break;
    default: bits = ((const DIB_Brush32 FAR *)b)->dp32BrushBits; break;
    }
    pt->solid = FALSE;
    if (h->dp8BrushStyle == BS_SOLID && (h->dp8BrushFlags & COLORSOLID)) {
        pt->color = wBpp == 8 ? bits[0] : wBpp == 16 ? *(const WORD FAR *)bits : *(const DWORD FAR *)bits;
        pt->kind = PAT_MONO;
        pt->solid = TRUE;
        pt->c0 = pt->c1 = pix(pt->color);
        pt->lo = pt->hi = 0;
        return TRUE;
    }
    if (h->dp8BrushFlags & PATTERNMONO) {
        if (!dm) return FALSE;
        pt->kind = PAT_MONO;
        pt->c0 = pix(dm->TextColor);
        pt->c1 = pix(dm->bkColor);
        pt->lo = pt->hi = 0;
        for (y = 0; y < 4; y++) {
            pt->lo |= (DWORD)h->dp8BrushMono[y * 4] << (8 * y);
            pt->hi |= (DWORD)h->dp8BrushMono[(y + 4) * 4] << (8 * y);
        }
        return TRUE;
    }
    if (h->dp8BrushStyle == BS_HATCHED && (!dm || dm->bkMode == TRANSPARENT)) return FALSE;
    pt->kind = PAT_COLOR;
    pt->cells = (const u32 FAR *)bits;
    return TRUE;
}

BOOL accel_bitblt(LPDIBENGINE dst, WORD dx, WORD dy, LPDIBENGINE src, WORD sx, WORD sy,
                  WORD w, WORD h, DWORD rop3, LPBRUSH brush, LPDRAWMODE dm)
{
    BYTE rop = (BYTE)(rop3 >> 16);
    BOOL use_p = ((rop >> 4) ^ rop) & 0x0F;     /* result depends on the pattern */
    BOOL use_s = ((rop >> 2) ^ rop) & 0x33;     /* ... on the source */
    struct pat pt;
    WORD l, t, r, b;
    BOOL ok, excl;

    if (!ready || !enabled || !depth_ok()) { why[WHY_OFF]++; goto soft; }
    if (!on_screen(dst)) {
        why[WHY_DST_MEM]++;
        if (use_s && on_screen(src)) {          /* screen -> memory: the CPU reads VRAM */
            n_s2m++;
            px_s2m += (DWORD)w * h;
        }
        goto soft;
    }
    if (!w || !h || (DWORD)dx + w > wScreenX || (DWORD)dy + h > wScreenY) { why[WHY_BOUNDS]++; goto soft; }
    if (use_s) {
        if (!on_screen(src)) {
            why[WHY_SRC_MEM]++;
            note_rop(rop);
            if (!src) src_other++;
            else if (src->deBitsPixel == wBpp) src_same++;
            else if (src->deBitsPixel == 1) src_mono++;
            else src_other++;
            goto soft;
        }
        if ((DWORD)sx + w > wScreenX || (DWORD)sy + h > wScreenY) { why[WHY_BOUNDS]++; goto soft; }
    }
    if (!use_s && !(((rop >> 1) ^ rop) & 0x55) && (DWORD)w * h < SMALL_FILL_PIXELS) {
        why[WHY_SMALL]++;                       /* the CPU is faster here */
        goto soft;
    }
    pt.kind = PAT_NONE;
    pt.solid = FALSE;
    if (use_p && !brush_pattern(brush, dm, &pt)) { why[WHY_BRUSH]++; goto soft; }

    l = dx; t = dy; r = dx + w - 1; b = dy + h - 1;  /* inclusive, as BeginAccess wants */
    if (use_s) {
        if (sx < l) l = sx;
        if (sy < t) t = sy;
        if (sx + w - 1 > r) r = sx + w - 1;
        if (sy + h - 1 > b) b = sy + h - 1;
    }
    /* the software cursor's exclusion (the DIB engine erases it from the
     * rectangle and redraws it at EndAccess); nothing with the hardware
     * cursor (hwcur.c): no bracket, no wait */
    excl = !hwcur_active;
    if (excl) DIB_BeginAccess((LPPDEVICE)dst, l, t, r, b, CURSOREXCLUDE);
    if (rop == 0xCC) {                                  /* SRCCOPY */
        ok = accel_copy(dx, dy, sx, sy, w, h);
        n_copy++;
    } else if (rop == 0x00 || rop == 0xFF || (rop == 0xF0 && pt.solid)) {
        /* BLACKNESS, WHITENESS, PATCOPY with one colour: a plain fill */
        ok = accel_fill(dx, dy, dx + w, dy + h,
                        rop == 0x00 ? 0 : rop == 0xFF ? pix(0xFFFFFFFFul) : pix(pt.color));
        n_fill++;
    } else if (use_s) {
        ok = accel_rop_copy(dx, dy, sx, sy, w, h, rop, &pt);
        n_copy++;
    } else {
        ok = accel_rop_fill(dx, dy, dx + w, dy + h, rop, &pt);
        n_fill++;
    }
    if (cursor_hits(l, t, r, b)) {      /* EndAccess draws the cursor back over it */
        accel_sync();
        n_cursor_sync++;
    }
    if (excl) DIB_EndAccess((LPPDEVICE)dst, CURSOREXCLUDE);
    if (ok && !broken) {
        DWORD total = n_fill + n_copy;
        if (!(total & (total - 1)) || !(total & 0xFFFul))   /* 1, 2, 4, ... then every 4096 */
            log_counts();
        return TRUE;
    }
    /* The GPU failed (logged by give_up); the DIB engine draws it. */
    why[WHY_GPU]++;
soft:
    n_soft++;
    return FALSE;
}
