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
 * H1, surfaces: offscreen surfaces in video memory are buffer objects of
 * nv50core.vxd (BO_ALLOC: VRAM, pitch-linear, mapped for the CPU through
 * BAR1), allocated by CreateSurface and freed by DestroySurface; the
 * primary stays DirectDraw's (vmiData.fpPrimary). Lock lets DirectDraw
 * compute the pointer (fpVidMem); for the primary it first waits for the
 * GDI channel's GPU work. GetDriverInfo answers the miscellaneous
 * callbacks so that GetAvailableVidMem counts our buffer objects.
 *
 * The DLL's data is shared by every process (below), so per-process state,
 * the VxD handle, sits in a table keyed by process id. DirectDraw
 * serialises HAL calls (its own cross-process lock), so the tables need no
 * lock of their own.
 *
 * The DLL is linked at an image base in the shared arena with every
 * section shared (w9xfix.py shared): DirectDraw keeps our callback
 * addresses in one driver object for all processes.
 *
 * Logging goes to port 0xE9 (QEMU debugcon), like nv50.drv's.
 */
#include <windows.h>
#include <initguid.h>               /* GetDriverInfo GUIDs: defined in this file */
#include <stdarg.h>
#include <stddef.h>
#include "dx9ddi.h"
#include "nv50core/api.h"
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

/* A surface we allocated; DDRAWI_DDRAWSURFACE_GBL.dwReserved1 = index + 1. */
typedef struct {
    DWORD handle;           /* BO handle, 0 = free slot */
    DWORD cpu;              /* fpVidMem */
    u64   gpu;              /* GPU virtual address (H2) */
    DWORD size;
    DWORD pitch;
} SURFREC;

#define MAX_SURFACES  4096
#define MAX_PROCESSES 64
static SURFREC surfs[MAX_SURFACES];
static DWORD   vid_used;    /* bytes in surfs[] */
static struct { DWORD pid; HANDLE h; } procs[MAX_PROCESSES];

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
static DWORD primary_locks;     /* logged while small */

static void wait_gdi(void)
{
    volatile const DWORD *ref;
    DWORD want, t0;
    if (!blk || !blk->gdiCtrlFlat) return;
    ref = (volatile const DWORD *)(blk->gdiCtrlFlat + 0x48);
    want = blk->gdiLastSeq;
    if (++primary_locks <= 16)
        hal_log("Lock primary #%lu: GDI REF %lx, last fence %lx%s", primary_locks, *ref, want,
                (LONG)(*ref - want) < 0 ? ", waiting" : "");
    if ((LONG)(*ref - want) >= 0) return;
    t0 = GetTickCount();
    while ((LONG)(*ref - want) < 0) {
        if (GetTickCount() - t0 > 2000) {
            hal_log("GDI channel did not reach fence %lx (REF %lx) in 2 s", want, *ref);
            return;
        }
    }
}

/* -------------------------------------------------------- nv50core.vxd */

/* This process's handle on nv50core.vxd, opened on first use. */
static HANDLE vxd(void)
{
    DWORD pid = GetCurrentProcessId(), got;
    struct nv50_info info;
    HANDLE h;
    int i, slot = -1;
    for (i = 0; i < MAX_PROCESSES; i++) {
        if (procs[i].pid == pid) return procs[i].h;
        if (!procs[i].pid && slot < 0) slot = i;
    }
    if (slot < 0) {
        hal_log("more than %d processes use DirectDraw", MAX_PROCESSES);
        return NULL;
    }
    h = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        hal_log("cannot open %s (error %lu)", NV50CORE_DEVICE_NAME, GetLastError());
        return NULL;
    }
    ZeroMemory(&info, sizeof info);
    if (!DeviceIoControl(h, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &got, NULL) ||
        info.api_version != NV50CORE_API_VERSION) {
        hal_log("nv50core.vxd: GET_INFO failed or API %lu, want %u", (DWORD)info.api_version, NV50CORE_API_VERSION);
        CloseHandle(h);
        return NULL;
    }
    procs[slot].pid = pid;
    procs[slot].h = h;
    return h;
}

static void vxd_close(void)
{
    DWORD pid = GetCurrentProcessId();
    int i;
    for (i = 0; i < MAX_PROCESSES; i++)
        if (procs[i].pid == pid) {
            CloseHandle(procs[i].h);
            procs[i].pid = 0;
            procs[i].h = NULL;
        }
}

/* 0 or a Win32 error. */
static DWORD vxd_call(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
    HANDLE h = vxd();
    DWORD got;
    if (!h) return ERROR_DEV_NOT_EXIST;
    if (!DeviceIoControl(h, code, in, in_size, out, out_size, &got, NULL)) return GetLastError();
    return 0;
}

/* --------------------------------------------------------------- memory */

/* What DirectDraw may count as video memory: the Windows-facing VRAM total
 * (capped, DESIGN.md) less the window the primary lives in. */
static DWORD vid_total(void)
{
    return blk->vramSize > blk->fbWindow ? blk->vramSize - blk->fbWindow : 0;
}

static SURFREC *surf_of(LPDDRAWI_DDRAWSURFACE_GBL g)
{
    DWORD i = (DWORD)g->dwReserved1;
    if (!i || i > MAX_SURFACES) return NULL;
    if (!surfs[i - 1].handle || surfs[i - 1].cpu != (DWORD)g->fpVidMem) return NULL;
    return &surfs[i - 1];
}

/* Bits per pixel of a surface we can place: RGB 8 (palettised), 16, 32. */
static DWORD format_bpp(const DDPIXELFORMAT *pf)
{
    if (pf->dwFlags & DDPF_FOURCC) return 0;
    if (!(pf->dwFlags & DDPF_RGB)) return 0;
    switch (pf->dwRGBBitCount) {
    case 8:  return (pf->dwFlags & DDPF_PALETTEINDEXED8) ? 8 : 0;
    case 16: return 16;
    case 32: return 32;
    }
    return 0;
}

static DWORD surface_bpp(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    if (s->dwFlags & DDRAWISURF_HASPIXELFORMAT) return format_bpp(&s->lpGbl->ddpfSurface);
    return blk->cur.bpp;
}

static void surf_free(SURFREC *r)
{
    struct nv50_bo_free_in in;
    DWORD e;
    ZeroMemory(&in, sizeof in);
    in.handle = r->handle;
    if ((e = vxd_call(NV50_IOCTL_BO_FREE, &in, sizeof in, NULL, 0)) != 0)
        hal_log("BO_FREE %lu: error %lu", r->handle, e);
    vid_used -= r->size;
    ZeroMemory(r, sizeof *r);
}

/* A VRAM buffer object for one surface; 0 or a DDERR. */
static HRESULT surf_alloc(LPDDRAWI_DDRAWSURFACE_LCL s, DWORD bpp)
{
    LPDDRAWI_DDRAWSURFACE_GBL g = s->lpGbl;
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    DWORD i, pitch, e;
    for (i = 0; i < MAX_SURFACES && surfs[i].handle; i++)
        ;
    if (i == MAX_SURFACES) return DDERR_OUTOFVIDEOMEMORY;
    pitch = ((DWORD)g->wWidth * (bpp / 8) + 63) & ~63ul;     /* the 2D engine wants pitch % 64 == 0 */
    ZeroMemory(&in, sizeof in);
    in.size = (u64)pitch * g->wHeight;
    in.align = 4096;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.layout = NV50_BO_LAYOUT_PITCH;
    in.flags = NV50_BO_FLAG_CPU_MAP;
    if (!in.size || vid_used + in.size > vid_total()) return DDERR_OUTOFVIDEOMEMORY;
    ZeroMemory(&out, sizeof out);
    if ((e = vxd_call(NV50_IOCTL_BO_ALLOC, &in, sizeof in, &out, sizeof out)) != 0 || !out.cpu_lin) {
        hal_log("BO_ALLOC %lux%lu, %lu bpp: error %lu", (DWORD)g->wWidth, (DWORD)g->wHeight, bpp, e);
        if (!e && out.handle) {
            struct nv50_bo_free_in f;
            ZeroMemory(&f, sizeof f);
            f.handle = out.handle;
            vxd_call(NV50_IOCTL_BO_FREE, &f, sizeof f, NULL, 0);
        }
        return DDERR_OUTOFVIDEOMEMORY;
    }
    surfs[i].handle = out.handle;
    surfs[i].cpu = out.cpu_lin;
    surfs[i].gpu = out.gpu;
    surfs[i].size = (DWORD)out.size;
    surfs[i].pitch = pitch;
    vid_used += surfs[i].size;
    g->fpVidMem = out.cpu_lin;
    g->lPitch = (LONG)pitch;
    g->dwReserved1 = i + 1;
    s->ddsCaps.dwCaps &= ~(DWORD)(DDSCAPS_SYSTEMMEMORY | DDSCAPS_NONLOCALVIDMEM);
    s->ddsCaps.dwCaps |= DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
    return DD_OK;
}

/* ----------------------------------------------------------- callbacks */

static DWORD WINAPI CanCreateSurface32(LPDDHAL_CANCREATESURFACEDATA d)
{
    d->ddRVal = DD_OK;
    if (d->bIsDifferentPixelFormat && !format_bpp(&d->lpDDSurfaceDesc->ddpfPixelFormat))
        d->ddRVal = DDERR_INVALIDPIXELFORMAT;
    return DDHAL_DRIVER_HANDLED;
}

/* Surface kinds H1 places itself: offscreen plain, nothing that the 3D
 * engine, the overlay or the flip chain (H3) will want in another layout. */
#define NOT_YET (DDSCAPS_PRIMARYSURFACE | DDSCAPS_FRONTBUFFER | DDSCAPS_BACKBUFFER | DDSCAPS_FLIP | \
                 DDSCAPS_OVERLAY | DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER | DDSCAPS_3DDEVICE | DDSCAPS_EXECUTEBUFFER | \
                 DDSCAPS_MIPMAP | DDSCAPS_SYSTEMMEMORY | DDSCAPS_NONLOCALVIDMEM | DDSCAPS_MODEX)

static DWORD WINAPI CreateSurface32(LPDDHAL_CREATESURFACEDATA d)
{
    DWORD i, n = d->dwSCnt;
    HRESULT hr = DD_OK;
    for (i = 0; i < n; i++)
        if (d->lplpSList[i]->ddsCaps.dwCaps & NOT_YET) {
            hal_log("CreateSurface: %lu surface(s), caps %08lx: DirectDraw's", n, d->lplpSList[i]->ddsCaps.dwCaps);
            return DDHAL_DRIVER_NOTHANDLED;
        }
    for (i = 0; i < n && hr == DD_OK; i++) {
        LPDDRAWI_DDRAWSURFACE_LCL s = d->lplpSList[i];
        DWORD bpp = surface_bpp(s);
        hr = bpp ? surf_alloc(s, bpp) : DDERR_INVALIDPIXELFORMAT;
        hal_log("CreateSurface %lux%lu, %lu bpp, caps %08lx: %s %08lx, pitch %ld, %lu KB in use", (DWORD)s->lpGbl->wWidth,
                (DWORD)s->lpGbl->wHeight, bpp, s->ddsCaps.dwCaps, hr == DD_OK ? "at" : "error",
                hr == DD_OK ? (DWORD)s->lpGbl->fpVidMem : (DWORD)hr, s->lpGbl->lPitch, vid_used >> 10);
    }
    if (hr != DD_OK)
        while (i-- > 1) {                /* undo the ones before the failure */
            SURFREC *r = surf_of(d->lplpSList[i - 1]->lpGbl);
            if (r) surf_free(r);
            d->lplpSList[i - 1]->lpGbl->fpVidMem = 0;
            d->lplpSList[i - 1]->lpGbl->dwReserved1 = 0;
        }
    d->ddRVal = hr;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD WINAPI DestroySurface32(LPDDHAL_DESTROYSURFACEDATA d)
{
    LPDDRAWI_DDRAWSURFACE_GBL g = d->lpDDSurface->lpGbl;
    SURFREC *r = surf_of(g);
    if (!r) return DDHAL_DRIVER_NOTHANDLED;
    surf_free(r);
    g->fpVidMem = 0;
    g->dwReserved1 = 0;
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD WINAPI Lock32(LPDDHAL_LOCKDATA d)
{
    /* the primary: GDI's GPU work first. Our surfaces: no GPU use yet (H2). */
    if (!surf_of(d->lpDDSurface->lpGbl)) wait_gdi();
    return DDHAL_DRIVER_NOTHANDLED;     /* DirectDraw computes the pointer from fpVidMem */
}

static DWORD WINAPI GetAvailDriverMemory32(LPDDHAL_GETAVAILDRIVERMEMORYDATA d)
{
    d->dwTotal = vid_total();
    d->dwFree = d->dwTotal > vid_used ? d->dwTotal - vid_used : 0;
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD WINAPI GetDriverInfo32(LPDDHAL_GETDRIVERINFODATA d)
{
    if (IsEqualGUID(&d->guidInfo, &GUID_MiscellaneousCallbacks)) {
        DDHAL_DDMISCELLANEOUSCALLBACKS m;
        ZeroMemory(&m, sizeof m);
        m.dwSize = sizeof m;
        m.dwFlags = DDHAL_MISCCB32_GETAVAILDRIVERMEMORY;
        m.GetAvailDriverMemory = GetAvailDriverMemory32;
        CopyMemory(d->lpvData, &m, d->dwExpectedSize < sizeof m ? d->dwExpectedSize : sizeof m);
        d->dwActualSize = sizeof m;
        d->ddRVal = DD_OK;
        return DDHAL_DRIVER_HANDLED;
    }
    hal_log("GetDriverInfo %08lx-%04x: not handled (expected size %lu)", d->guidInfo.Data1, d->guidInfo.Data2,
            d->dwExpectedSize);
    return DDHAL_DRIVER_NOTHANDLED;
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
    a->cb.dwFlags = DDHAL_CB32_CREATESURFACE | DDHAL_CB32_CANCREATESURFACE;
    a->cb.CreateSurface = CreateSurface32;
    a->cb.CanCreateSurface = CanCreateSurface32;
    a->scb.dwSize = sizeof a->scb;
    a->scb.dwFlags = DDHAL_SURFCB32_DESTROYSURFACE | DDHAL_SURFCB32_LOCK;
    a->scb.DestroySurface = DestroySurface32;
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
    hi->vmiData.dwNumHeaps = 0;         /* surfaces are ours (BO_ALLOC), no runtime heaps */
    hi->ddCaps.dwSize = sizeof hi->ddCaps;
    hi->ddCaps.dwCaps = DDCAPS_GDI;     /* the hardware is shared with GDI */
    hi->ddCaps.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    hi->ddCaps.dwCaps2 = DDCAPS2_WIDESURFACES;         /* the 2D engine takes up to 8192 wide */
    hi->ddCaps.dwVidMemTotal = vid_total();
    hi->ddCaps.dwVidMemFree = vid_total() - vid_used;
    hi->GetDriverInfo = GetDriverInfo32;
    hi->dwMonitorFrequency = 60;
    hi->dwModeIndex = blk->curIndex;
    hi->dwNumModes = blk->numModes;
    hi->lpModeInfo = (LPDDHALMODEINFO)far16(a->modes);
    hi->dwFlags = DDHALINFO_ISPRIMARYDISPLAY | DDHALINFO_GETDRIVERINFOSET;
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
    } else if (reason == DLL_PROCESS_DETACH) {
        vxd_close();
    }
    return TRUE;
}
