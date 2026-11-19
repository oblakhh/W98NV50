/* SPDX-License-Identifier: MIT */
/*
 * dd.c - nv50.drv's half of the DirectDraw hand-off (hal32/design.md section
 * 2).
 *
 * DirectDraw talks to the display driver through Control(DCICOMMAND) with a
 * DCICMD (hal32/ddi/ddhandoff9x.h). nv50.drv keeps DDRAW16's SetInfo, names
 * the 32-bit HAL (nv50hal.dll) and gives it the shared block
 * (hal32/nv50dd.h), in which the HAL builds DDHALINFO and its callback
 * tables. On DDCREATEDRIVEROBJECT nv50.drv writes the current mode into the
 * fields the HAL pointed out and hands DDHALINFO to SetInfo.
 *
 * Written for nvlegacy; vmdisp9x's dddrv.c/control.c showed the sequence
 * (nothing copied, docs/history.md#2026-11-01-headers-written-fresh).
 */
#include "nv50drv.h"
#include "ddhandoff9x.h"
#include "nv50dd.h"
#include "pb.h"
#include <string.h>
#include <i86.h>

typedef BOOL (FAR PASCAL *SETINFO_FN)(void FAR *halinfo, BOOL reset);

/* DDHALDDRAWFNS as DDRAW16 passes it with DDNEWCALLBACKFNS: its dwParam1
 * is a 16:16 pointer (vmdisp9x uses it as one) to these, all 16:16. */
typedef struct {
    DWORD      dwSize;
    SETINFO_FN lpSetInfo;
    DWORD      lpVidMemAlloc;
    DWORD      lpVidMemFree;
} DDRAWFNS16;

static NV50DD_BLOCK FAR *blk;
static WORD  blk_sel;
static DWORD blk_flat;
static SETINFO_FN lpSetInfo;

/* DPMI 0501h: a memory block in the shared arena, BX:CX = linear address. */
static DWORD dpmi_alloc(DWORD bytes)
{
    static WORD sz_hi, sz_lo, lin_hi, lin_lo, ok;
    sz_hi = (WORD)(bytes >> 16);
    sz_lo = (WORD)bytes;
    ok = 0;
    _asm {
        push    si
        push    di
        push    bx
        push    cx
        mov     ax, 0501h
        mov     bx, sz_hi
        mov     cx, sz_lo
        int     31h
        jc      nomem
        mov     lin_hi, bx
        mov     lin_lo, cx
        mov     ok, 1
    nomem:
        pop     cx
        pop     bx
        pop     di
        pop     si
    }
    return ok ? ((DWORD)lin_hi << 16) | lin_lo : 0;
}

static void pixel_format(DWORD bpp, NV50DD_PIXELFORMAT FAR *pf)
{
    _fmemset(pf, 0, sizeof *pf);
    pf->dwSize = 32;                    /* sizeof(DDPIXELFORMAT) */
    pf->dwRGBBitCount = bpp;
    if (bpp == 8) {
        pf->dwFlags = 0x00000040ul | 0x00000020ul;      /* DDPF_RGB | DDPF_PALETTEINDEXED8 */
    } else if (bpp == 16) {
        pf->dwFlags = 0x00000040ul;                     /* DDPF_RGB, 5:6:5 (FIVE6FIVE) */
        pf->dwRBitMask = 0xF800ul;
        pf->dwGBitMask = 0x07E0ul;
        pf->dwBBitMask = 0x001Ful;
    } else {
        pf->dwFlags = 0x00000040ul;                     /* DDPF_RGB, X8R8G8B8 */
        pf->dwRBitMask = 0x00FF0000ul;
        pf->dwGBitMask = 0x0000FF00ul;
        pf->dwBBitMask = 0x000000FFul;
    }
}

/* The mode list and the current mode, as nv50.drv knows them now. */
static void dd_refresh(void)
{
    WORD i, n = 0;
    for (i = 0; i < modelist->count && n < NV50DD_MAX_MODES; i++) {
        const struct vbe_mode *m = &modelist->modes[i];
        if (m->bpp != 8 && m->bpp != 16 && m->bpp != 32) continue;
        blk->modes[n].width = m->width;
        blk->modes[n].height = m->height;
        blk->modes[n].bpp = m->bpp;
        blk->modes[n].pitch = m->pitch;
        n++;
    }
    blk->numModes = n;
    blk->cur.width = wScreenX;
    blk->cur.height = wScreenY;
    blk->cur.bpp = wBpp;
    blk->cur.pitch = wScreenPitchBytes;
    blk->curIndex = 0xFFFFFFFFul;
    for (i = 0; i < n; i++)
        if (blk->modes[i].width == wScreenX && blk->modes[i].height == wScreenY && blk->modes[i].bpp == wBpp)
            blk->curIndex = i;
    blk->lpPDevice = (DWORD)(void FAR *)lpDriverPDevice;
    dd_fb_changed();
    blk->vramSize = nvinfo.vram_size > 0x10000000ul ? 0x10000000ul : (DWORD)nvinfo.vram_size;
    blk->gdiCtrlFlat = accel_ctrl_flat();
}

/* The framebuffer's base (API 5, dwFbOffset): the primary's flat address
 * and the window from there; the HAL adds fbOffset to fb_gpu for the
 * GPU's view and to a flip chain's offsets for SCANOUT_BASE. Written at
 * every mode set (the native->VBE fallback moves it back to 0 without an
 * Enable), so the HAL reads the block, not a copy.
 *
 * On the VBE path (the screen at VRAM 0) the HAL gets at most the first
 * 16 MB of the window: there a flip moves the VGA CRTC start (CR35, CR0C,
 * CR0D in 4-byte units, core/mode_vbe.c), which nothing has driven past
 * 0x400000 units (16 MB); the native path's HEAD_SET_OFFSET takes the
 * whole window (32 MB, core.h NV50_BAR1_IDENT_DEFAULT). The 2D surface
 * and SaveScreenBitmap (accel.c) keep the whole window on both paths. */
#define VBE_CHAIN_WINDOW 0x1000000ul
void dd_fb_changed(void)
{
    DWORD window = nvinfo.fb_gpu_size ? nvinfo.fb_gpu_size : (DWORD)wScreenPitchBytes * wScreenY + dwFbOffset;
    BOOL vbe = !native_active || !dwFbOffset;
    if (!blk) return;
    if (vbe && window > VBE_CHAIN_WINDOW) window = VBE_CHAIN_WINDOW;
    blk->fbOffset = dwFbOffset;
    blk->fbFlat = nvinfo.bar1_lin + dwFbOffset;
    blk->fbWindow = window > dwFbOffset ? window - dwFbOffset : 0;
    dbg_printf("dd: framebuffer at VRAM %lx: primary %lx, window %lu KB%s\n", dwFbOffset, blk->fbFlat, blk->fbWindow >> 10,
               vbe ? " (VBE path)" : "");
}

static BOOL dd_block(void)
{
    if (blk) return TRUE;
    blk_flat = dpmi_alloc(NV50DD_BLOCK_SIZE);
    blk_sel = blk_flat ? dpmi_selector(blk_flat, NV50DD_BLOCK_SIZE) : 0;
    if (!blk_sel) {
        dbg_printf("dd: no shared block (DPMI memory %lx)\n", blk_flat);
        return FALSE;
    }
    blk = (NV50DD_BLOCK FAR *)MK_FP(blk_sel, 0);
    _fmemset(blk, 0, (size_t)NV50DD_BLOCK_SIZE);
    blk->magic = NV50DD_MAGIC;
    blk->version = NV50DD_VERSION;
    blk->size = NV50DD_BLOCK_SIZE;
    blk->sel16 = blk_sel;
    blk->flat = blk_flat;
    dd_refresh();
    accel_set_seq_mirror(&blk->gdiLastSeq);
    dbg_printf("dd: shared block %x:0 = %lx, %u modes, mode %u, primary %lx\n", blk_sel, blk_flat,
               (WORD)blk->numModes, (WORD)blk->curIndex, blk->fbFlat);
    return TRUE;
}

/* DDCREATEDRIVEROBJECT, and Enable after a mode change (reset): the
 * current mode into DDHALINFO, then SetInfo. */
static BOOL dd_create_driver_object(BOOL reset)
{
    NV50DD_VMIHEAD FAR *vmi;
    BOOL ok;
    if (!blk || !blk->halReady || !lpSetInfo) {
        dbg_printf("dd: DDCREATEDRIVEROBJECT before %s\n", !blk ? "the block" : !blk->halReady ? "DriverInit" : "DDNEWCALLBACKFNS");
        return FALSE;
    }
    dd_refresh();
    vmi = (NV50DD_VMIHEAD FAR *)MK_FP(blk_sel, (WORD)blk->halVmiOff);
    vmi->fpPrimary = blk->fbFlat;
    vmi->dwDisplayWidth = wScreenX;
    vmi->dwDisplayHeight = wScreenY;
    vmi->lDisplayPitch = wScreenPitchBytes;
    pixel_format(wBpp, &vmi->ddpfDisplay);
    *(DWORD FAR *)MK_FP(blk_sel, (WORD)blk->halModeIndexOff) = blk->curIndex;
    ok = lpSetInfo(MK_FP(blk_sel, (WORD)blk->halInfoOff), reset);
    dbg_printf("dd: SetInfo(%x:%x, reset %u) for %ux%ux%u (mode %u): %s\n", blk_sel, (WORD)blk->halInfoOff, reset,
               wScreenX, wScreenY, wBpp, (WORD)blk->curIndex, ok ? "ok" : "refused");
    return ok;
}

/* Does a DirectDraw flip chain use the VBE window below the screen? */
BOOL dd_window_taken(void)
{
    return blk && PB_RD32(&blk->halFlipChain) != 0;
}

/* GDI is drawing onto the screen (accel.c: BitBlt, ExtTextOut). While a
 * flip chain exists the screen's memory is its buffer at offset 0, which
 * Direct3D may have drawn into a shadow of that has not reached the memory
 * yet; the count tells the HAL that GDI's picture is newer (nv50dd.h
 * gdiScreenDraws). Only GDI's own thread changes it; the HAL only compares. */
void dd_screen_drawn(void)
{
    if (blk && PB_RD32(&blk->halFlipChain) != 0)
        PB_WR32(&blk->gdiScreenDraws, PB_RD32(&blk->gdiScreenDraws) + 1);
}

/* Enable has set a mode: DirectDraw, once it has our HAL, hears of it
 * only through SetInfo with reset (vmdisp9x does the same). */
void dd_mode_changed(void)
{
    if (blk && blk->halReady && lpSetInfo) dd_create_driver_object(TRUE);
}

/* Control(DCICOMMAND); -1 = not ours. */
LONG dd_command(LPVOID lpInput, LPVOID lpOutput)
{
    const DCICMD FAR *cmd = (const DCICMD FAR *)lpInput;
    if (!cmd) return -1;
    if (cmd->dwVersion != DD_VERSION) {
        dbg_printf("dd: DCI command %lu, version %lx: not supported\n", cmd->dwCommand, cmd->dwVersion);
        return -1;
    }
    switch ((WORD)cmd->dwCommand) {
    case DDVERSIONINFO: {
        DDVERSIONDATA FAR *v = (DDVERSIONDATA FAR *)lpOutput;
        if (dd_block()) blk->runtimeVersion = cmd->dwParam1;
        dbg_printf("dd: DDVERSIONINFO, runtime %lx\n", cmd->dwParam1);
        if (v) {
            _fmemset(v, 0, sizeof *v);
            v->dwHALVersion = DD_RUNTIME_VERSION;
        }
        return 1;
    }
    case DDNEWCALLBACKFNS: {
        const DDRAWFNS16 FAR *f = (const DDRAWFNS16 FAR *)cmd->dwParam1;
        dbg_printf("dd: DDNEWCALLBACKFNS %lx: size %lu, SetInfo %lx\n", cmd->dwParam1, f ? f->dwSize : 0,
                   f ? (DWORD)f->lpSetInfo : 0);
        if (!f) return 0;
        lpSetInfo = f->lpSetInfo;
        return 1;
    }
    case DDGET32BITDRIVERNAME: {
        DD32BITDRIVERDATA FAR *d = (DD32BITDRIVERDATA FAR *)lpOutput;
        if (!d || !dd_block()) return 0;
        _fmemset(d, 0, sizeof *d);
        _fstrcpy(d->szName, NV50DD_HAL_NAME);
        _fstrcpy(d->szEntryPoint, NV50DD_HAL_ENTRY);
        d->dwContext = blk_flat;
        dbg_printf("dd: DDGET32BITDRIVERNAME -> %Ws!%Ws, context %lx\n", (LPSTR)d->szName, (LPSTR)d->szEntryPoint,
                   d->dwContext);
        return 1;
    }
    case DDCREATEDRIVEROBJECT:
        if (!dd_create_driver_object(FALSE)) return 0;
        if (lpOutput) *(DWORD FAR *)lpOutput = blk->halInstance;
        return 1;
    }
    dbg_printf("dd: DirectDraw command %lu not known\n", cmd->dwCommand);
    return -1;
}
