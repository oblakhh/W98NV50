/*
 * nv50hal.c - nv50hal.dll, the 32-bit DirectDraw HAL (hal32/README.md).
 *
 * H0, the hand-off: DirectDraw loads this DLL by the name nv50.drv gave it
 * (DDGET32BITDRIVERNAME) and calls DriverInit with the flat address of the
 * block nv50.drv shares with us (hal32/nv50dd.h). DriverInit builds
 * DDHALINFO, the callback tables and the mode list in the block's HAL area;
 * DDRAW16 reads them through 16:16 pointers, which are the block's
 * selector plus the offset. nv50.drv then fills in the current mode and
 * hands DDHALINFO to DDRAW16 (DDCREATEDRIVEROBJECT).
 *
 * Nothing is accelerated yet. The one callback, Lock, makes the CPU wait
 * for the GDI channel's GPU work before DirectDraw hands out a pointer
 * into the primary, then lets DirectDraw compute that pointer itself.
 *
 * The DLL is linked at an image base in the shared arena with every
 * section shared (w9xfix.py shared): DirectDraw keeps our callback
 * addresses in one driver object for all processes.
 *
 * Logging goes to port 0xE9 (QEMU debugcon), like nv50.drv's.
 */
#include <windows.h>
#include <stdarg.h>
#include <stddef.h>
#include "dx9ddi.h"
#include "nv50dd.h"

#define SASSERT(c, n) typedef char nv50hal_assert_##n[(c) ? 1 : -1]
/* nv50.drv writes the mode-dependent fields through nv50dd.h's views. */
SASSERT(sizeof(NV50DD_PIXELFORMAT) == sizeof(DDPIXELFORMAT), pixfmt);
SASSERT(offsetof(VIDMEMINFO, fpPrimary) == offsetof(NV50DD_VMIHEAD, fpPrimary), primary);
SASSERT(offsetof(VIDMEMINFO, dwDisplayWidth) == offsetof(NV50DD_VMIHEAD, dwDisplayWidth), width);
SASSERT(offsetof(VIDMEMINFO, dwDisplayHeight) == offsetof(NV50DD_VMIHEAD, dwDisplayHeight), height);
SASSERT(offsetof(VIDMEMINFO, lDisplayPitch) == offsetof(NV50DD_VMIHEAD, lDisplayPitch), pitch);
SASSERT(offsetof(VIDMEMINFO, ddpfDisplay) == offsetof(NV50DD_VMIHEAD, ddpfDisplay), ddpf);

/* The HAL area, right after the block header. */
typedef struct {
    DDHALINFO                info;
    DDHAL_DDCALLBACKS        cb;
    DDHAL_DDSURFACECALLBACKS scb;
    DDHAL_DDPALETTECALLBACKS pcb;
    DDHAL_DDEXEBUFCALLBACKS  ecb;
    DDHALMODEINFO            modes[NV50DD_MAX_MODES];
} HALAREA;
SASSERT(NV50DD_HAL_AREA_OFF + sizeof(HALAREA) <= NV50DD_BLOCK_SIZE, fits);

static HINSTANCE hal_instance;
static NV50DD_BLOCK *blk;

/* ------------------------------------------------------------------ log */

static void e9(const char *s)
{
    while (*s) {
        __asm__ volatile("outb %b0, $0xe9" : : "a"(*s));
        s++;
    }
}

static void hal_log(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    e9("nv50hal: ");
    e9(buf);
    e9("\r\n");
}

/* ------------------------------------------------------------- helpers */

/* 16:16 address of something inside the block, for DDRAW16. */
static DWORD far16(const void *p)
{
    return (blk->sel16 << 16) | (DWORD)((const BYTE *)p - (const BYTE *)blk);
}

/* The CPU may touch the primary once the GDI channel's REF counter (its
 * control area + 0x48, pushbuf/pb.h PB_CHAN_REF) has reached the last
 * fence nv50.drv gave it. About 2 s at most, then log and go on. */
static void wait_gdi(void)
{
    volatile const DWORD *ref;
    DWORD want, t0;
    if (!blk || !blk->gdiCtrlFlat) return;
    ref = (volatile const DWORD *)(blk->gdiCtrlFlat + 0x48);
    want = blk->gdiLastSeq;
    if ((LONG)(*ref - want) >= 0) return;
    t0 = GetTickCount();
    while ((LONG)(*ref - want) < 0) {
        if (GetTickCount() - t0 > 2000) {
            hal_log("GDI channel did not reach fence %lx (REF %lx) in 2 s", want, *ref);
            return;
        }
    }
}

/* ----------------------------------------------------------- callbacks */

static DWORD WINAPI Lock32(LPDDHAL_LOCKDATA d)
{
    (void)d;
    wait_gdi();
    return DDHAL_DRIVER_NOTHANDLED;     /* DirectDraw computes the pointer itself */
}

/* ----------------------------------------------------------- DriverInit */

static void fill_modes(HALAREA *a)
{
    DWORD i;
    for (i = 0; i < blk->numModes && i < NV50DD_MAX_MODES; i++) {
        const NV50DD_MODE *m = &blk->modes[i];
        DDHALMODEINFO *h = &a->modes[i];
        ZeroMemory(h, sizeof *h);
        h->dwWidth = m->width;
        h->dwHeight = m->height;
        h->lPitch = (LONG)m->pitch;
        h->dwBPP = m->bpp;
        if (m->bpp == 8) {
            h->wFlags = DDMODEINFO_PALETTIZED;
        } else if (m->bpp == 16) {
            h->dwRBitMask = 0xF800;
            h->dwGBitMask = 0x07E0;
            h->dwBBitMask = 0x001F;
        } else {
            h->dwRBitMask = 0x00FF0000;
            h->dwGBitMask = 0x0000FF00;
            h->dwBBitMask = 0x000000FF;
        }
    }
}

DWORD WINAPI DriverInit(DWORD context)
{
    HALAREA *a;
    DDHALINFO *hi;

    blk = (NV50DD_BLOCK *)context;
    if (!blk || blk->magic != NV50DD_MAGIC || blk->version != NV50DD_VERSION || blk->size < NV50DD_BLOCK_SIZE) {
        hal_log("DriverInit(%lx): not nv50.drv's block", context);
        blk = NULL;
        return 0;
    }
    a = (HALAREA *)((BYTE *)blk + NV50DD_HAL_AREA_OFF);
    hi = &a->info;
    ZeroMemory(a, sizeof *a);

    a->cb.dwSize = sizeof a->cb;
    a->scb.dwSize = sizeof a->scb;
    a->scb.dwFlags = DDHAL_SURFCB32_LOCK;
    a->scb.Lock = Lock32;
    a->pcb.dwSize = sizeof a->pcb;
    a->ecb.dwSize = sizeof a->ecb;
    fill_modes(a);

    hi->dwSize = sizeof *hi;
    hi->lpDDCallbacks = (LPDDHAL_DDCALLBACKS)far16(&a->cb);
    hi->lpDDSurfaceCallbacks = (LPDDHAL_DDSURFACECALLBACKS)far16(&a->scb);
    hi->lpDDPaletteCallbacks = (LPDDHAL_DDPALETTECALLBACKS)far16(&a->pcb);
    hi->lpDDExeBufCallbacks = (LPDDHAL_DDEXEBUFCALLBACKS)far16(&a->ecb);
    /* the mode fields nv50.drv refreshes on DDCREATEDRIVEROBJECT, filled
     * here too so the first SetInfo is right whatever happens */
    hi->vmiData.fpPrimary = blk->fbFlat;
    hi->vmiData.dwDisplayWidth = blk->cur.width;
    hi->vmiData.dwDisplayHeight = blk->cur.height;
    hi->vmiData.lDisplayPitch = (LONG)blk->cur.pitch;
    hi->vmiData.ddpfDisplay.dwSize = sizeof(DDPIXELFORMAT);
    hi->vmiData.dwOffscreenAlign = 64;
    hi->vmiData.dwOverlayAlign = 64;
    hi->vmiData.dwTextureAlign = 64;
    hi->vmiData.dwZBufferAlign = 64;
    hi->vmiData.dwAlphaAlign = 64;
    hi->vmiData.dwNumHeaps = 0;         /* H1: driver-allocated surfaces */
    hi->ddCaps.dwSize = sizeof hi->ddCaps;
    hi->ddCaps.dwCaps = DDCAPS_GDI;     /* the hardware is shared with GDI */
    hi->dwMonitorFrequency = 60;
    hi->dwModeIndex = blk->curIndex;
    hi->dwNumModes = blk->numModes;
    hi->lpModeInfo = (LPDDHALMODEINFO)far16(a->modes);
    hi->dwFlags = DDHALINFO_ISPRIMARYDISPLAY;
    hi->lpPDevice = (LPVOID)blk->lpPDevice;
    hi->hInstance = (DWORD)hal_instance;

    blk->halInfoOff = (DWORD)((BYTE *)hi - (BYTE *)blk);
    blk->halVmiOff = (DWORD)((BYTE *)&hi->vmiData - (BYTE *)blk);
    blk->halModeIndexOff = (DWORD)((BYTE *)&hi->dwModeIndex - (BYTE *)blk);
    blk->halInstance = (DWORD)hal_instance;
    blk->halInits++;
    blk->halReady = 1;
    hal_log("DriverInit(%lx): %lu modes, mode %lu (%lux%lux%lu), DDHALINFO at %04lx:%04lx, call %lu", context,
            blk->numModes, blk->curIndex, blk->cur.width, blk->cur.height, blk->cur.bpp, blk->sel16,
            blk->halInfoOff, blk->halInits);
    return 1;                           /* nonzero: success (vmhal9x returns 1 too) */
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        hal_instance = inst;
        DisableThreadLibraryCalls(inst);
    }
    return TRUE;
}
