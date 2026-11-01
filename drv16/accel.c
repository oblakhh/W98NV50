/*
 * accel.c - nv50.drv's GDI channel (drv16/README.md D2/D3).
 *
 * The driver opens one channel through nv50core.vxd (CHAN_CREATE, which
 * also brings up the engines on first use), gives each of its memory
 * regions a selector (pushbuffer 64 KB, IB ring, control page, fence page)
 * and writes methods with pushbuf/pb.c and pb_nv50.c itself, as DESIGN.md
 * wants: no VxD call per operation. Kicks write IB_PUT in the control page
 * (pb.c's default); waits read the fence page.
 *
 * Synchronisation with the DIB engine: accel_busy is set when work is
 * submitted; the PDevice's deBeginAccess (enable.c) calls accel_sync()
 * before the CPU touches pixels.
 *
 * Every wait has a timeout (CLAUDE.md rule 7): on expiry acceleration is
 * switched off for good, the reason goes to the debug port, and the
 * driver carries on in software. Time comes from the BIOS tick counter at
 * 0040:006C (18.2 Hz): USER's GetTickCount would make the driver import
 * USER, which loads it.
 */
#include "nv50drv.h"
#include "pb.h"
#include "pb_nv50.h"
#include "nv50_classes.h"
#include "hw/nv50_defs.h"
#include <i86.h>

#define GDI_PB_SIZE     0x10000ul       /* one 64 KB selector (PB_FAR) */
#define GDI_IB_ENTRIES  512u
#define WAIT_TICKS      37u             /* 2 s at 18.2 Hz */

BOOL accel_busy = FALSE;

static struct pb gdi;
static struct nv50_chan_create_out chan;
static gpu_addr fb_gpu;
static BOOL ready, broken;
static u32 last_seq;
static WORD bios_sel;

static DWORD ticks(void)
{
    if (!bios_sel) {
        static WORD seg_arg, sel_ret;
        seg_arg = 0x0040;
        sel_ret = 0;
        _asm {
            push    bx
            mov     bx, seg_arg
            mov     ax, 0002h           ; DPMI: selector for a real-mode segment
            int     31h
            jc      failed
            mov     sel_ret, ax
        failed:
            pop     bx
        }
        bios_sel = sel_ret;
        if (!bios_sel) return 0;
    }
    return *(volatile DWORD FAR *)MK_FP(bios_sel, 0x6C);
}

static void give_up(const char *why)
{
    broken = TRUE;
    ready = FALSE;
    accel_busy = FALSE;
    dbg_printf("accel: %s; GPU acceleration off (fence page %lx, last fence %lx)\n", why,
               gdi.fence ? *gdi.fence : 0ul, last_seq);
}

static DWORD wait_start;

/* pb.c asks this while it waits for ring or IB space. */
static int ring_wait(struct pb *p, u32 polls, void *ctx)
{
    (void)p; (void)ctx;
    if (polls == 0) wait_start = ticks();
    if (ticks() - wait_start > WAIT_TICKS) {
        give_up("no pushbuffer/IB space after 2 s");
        return 1;
    }
    return 0;
}

static BOOL kick(void)
{
    u32 seq = pb_fence(&gdi);
    if (!seq || pb_kick(&gdi)) {
        give_up("fence/kick refused");
        return FALSE;
    }
    last_seq = seq;
    accel_busy = TRUE;
    return TRUE;
}

void accel_sync(void)
{
    DWORD t0;
    if (!accel_busy) return;
    t0 = ticks();
    while ((long)(*gdi.fence - last_seq) < 0) {
        if (ticks() - t0 > WAIT_TICKS) {
            give_up("fence wait timed out after 2 s");
            return;
        }
    }
    accel_busy = FALSE;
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
    accel_sync();
    if (broken) return FALSE;
    ready = TRUE;
    dbg_printf("accel: GDI channel %lu, pb %lx (%lu KB), fence %lu, scanout at GPU %lx%08lx\n", chan.chan,
               chan.pb_lin, chan.pb_size >> 10, *gdi.fence, (DWORD)(fb_gpu >> 32), (DWORD)fb_gpu);
    return TRUE;
}

/* Solid fill of [x0, x1) x [y0, y1) on the visible screen; color in the
 * mode's pixel format (the DIB engine's physical colour). */
BOOL accel_fill(WORD x0, WORD y0, WORD x1, WORD y1, DWORD color)
{
    u32 fmt;
    if (!ready || x0 >= x1 || y0 >= y1) return FALSE;
    fmt = surface_format();
    if (!pb_space(&gdi, PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_FILL_WORDS)) {
        give_up("no ring space for a fill");
        return FALSE;
    }
    pb_nv50_2d_surface(&gdi, 0, fb_gpu, wScreenPitchBytes, wScreenX, wScreenY, fmt);
    pb_nv50_2d_fill(&gdi, fmt, color, x0, y0, x1, y1);
    return kick();
}
