/* SPDX-License-Identifier: MIT */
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
 This file: logging, DriverInit (DDHALINFO, caps, callback tables, mode
 * list) and GetDriverInfo. Video memory is surface.c (H1), the DirectDraw
 * channel and Blt blt.c (H2), the VxD handle per process vxd.c; hal.h
 * says what the DLL's shared data means for all of them.
 *
 * The DLL is linked at an image base in the shared arena with every
 * section shared (w9xfix.py shared): DirectDraw keeps our callback
 * addresses in one driver object for all processes.
 *
 * Logging goes to port 0xE9 (QEMU debugcon), like nv50.drv's, or where
 * nv50core.vxd says (its log ring on a PC; api.h "log", log_route below).
 */
#include <initguid.h>               /* GetDriverInfo GUIDs: defined in this file */
#include "hal.h"
#include "d3d/d3d.h"
#include "nv50core/version.h"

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
    DWORD                    fourcc[5];          /* DXT1-5 textures (phase 5 D3) */
} HALAREA;
SASSERT(NV50DD_HAL_AREA_OFF + sizeof(HALAREA) <= NV50DD_BLOCK_SIZE, fits);

HINSTANCE hal_instance;
NV50DD_BLOCK *blk;

/* ------------------------------------------------------------------ log */

/* Every OUT to port 0xE9 is a VM exit to QEMU's debugcon; a string OUT
 * (REP OUTSB) is one exit for the whole line, which KVM collects in its
 * PIO page and QEMU hands to debugcon byte by byte (2026-11-09: the log
 * cost 4.5 ms a frame while 3DMark2001 loaded a test, and 8-10 us a frame
 * steady, one exit per character). On real hardware port 0xE9 takes the
 * bytes the same way. */
static void e9(const char *s, DWORD n)
{
    if (n) __asm__ volatile("rep outsb" : "+S"(s), "+c"(n) : "d"(0xE9) : "memory");
}

/* Where the lines go (api.h "log"): what nv50core.vxd answers to an empty
 * LOG_WRITE (it decided at load from LogTo and its port 0xE9 test), asked
 * before the first line, once for every process (shared data). Until the
 * VxD can be reached (retried at most once a second) the HAL decides the
 * same way itself: LogTo (a DWORD), else port 0xE9 when it reads back 0xE9
 * (QEMU's debugcon: the VM logs exactly as before), else (a PC, where the
 * port reads 0xFF) the ring. A VxD without LOG_WRITE: port 0xE9 for good.
 * In the ring each line costs one DeviceIoControl; nothing on the way
 * takes a lock, so a DP2 path may log as before. The ring path opens the
 * VxD handle, which may itself log: such a line from the same thread goes
 * to the port only (counted, and said with the next one that reaches the
 * ring). The threads inside the ring path hold a slot of log_in each
 * (claimed with a locked compare-exchange): any number of threads and
 * processes may log at once, and each one's recursion is seen. */
#define LOG_SLOTS 32
static volatile DWORD log_targets;      /* NV50_LOGT_PORT | NV50_LOGT_RING */
static volatile BOOL log_known;
static volatile DWORD log_asked;
static volatile LONG log_lost;
static volatile LONG log_in[LOG_SLOTS]; /* thread ids inside the ring path, 0 free */

static DWORD log_local(void)
{
    DWORD logto = hal_reg_dword("LogTo");
    BYTE port;
    __asm__ volatile("inb %w1, %b0" : "=a"(port) : "Nd"((WORD)0xE9));
    if (logto) return logto & (NV50_LOGTO_PORT | NV50_LOGTO_RING);  /* the same bits as NV50_LOGT_* */
    return port == 0xE9 ? NV50_LOGT_PORT : NV50_LOGT_RING;
}

static DWORD log_route(void)
{
    struct nv50_log_write_out o;
    DWORD e, t = GetTickCount();
    if (log_known) return log_targets;
    if (!log_asked || t - log_asked >= 1000) {
        log_asked = t | 1;
        ZeroMemory(&o, sizeof o);
        e = vxd_log_write(NULL, 0, &o);
        if (e == 0) {
            log_targets = o.targets & (NV50_LOGT_PORT | NV50_LOGT_RING);
            log_known = TRUE;
            return log_targets;
        }
        if (e == ERROR_NOT_SUPPORTED || e == ERROR_INVALID_FUNCTION) {  /* an older VxD */
            log_targets = NV50_LOGT_PORT;
            log_known = TRUE;
            return log_targets;
        }
    }
    return log_local();                 /* the VxD not reachable (yet) */
}

static void log_out(const char *s, DWORD n)
{
    LONG me = (LONG)GetCurrentThreadId();
    DWORD t, e;
    int i, slot = -1;
    for (i = 0; i < LOG_SLOTS; i++)
        if (log_in[i] == me) {          /* from inside the ring path: the port only */
            e9(s, n);
            __sync_fetch_and_add(&log_lost, 1);
            return;
        }
    for (i = 0; i < LOG_SLOTS && slot < 0; i++)
        if (__sync_bool_compare_and_swap(&log_in[i], 0, me)) slot = i;
    if (slot < 0) {                     /* more threads logging at once than slots */
        e9(s, n);
        __sync_fetch_and_add(&log_lost, 1);
        return;
    }
    t = log_route();
    if (t & NV50_LOGT_PORT) e9(s, n);
    if (t & NV50_LOGT_RING) {
        LONG lost = __sync_lock_test_and_set(&log_lost, 0);
        if (lost) {
            char note[80];
            int k = wsprintfA(note, "nv50hal: (%ld earlier line(s) did not reach the ring)\r\n", lost);
            vxd_log_write(note, (DWORD)k, NULL);
        }
        e = vxd_log_write(s, n, NULL);
        if (e == ERROR_NOT_SUPPORTED || e == ERROR_INVALID_FUNCTION) {
            log_targets = NV50_LOGT_PORT;           /* an older VxD: as before */
            log_known = TRUE;
            e9(s, n);
        } else if (e) {
            __sync_fetch_and_add(&log_lost, 1);
        }
    }
    log_in[slot] = 0;
}

/* the fault handler (guard.c): a fault inside the ring path left this
 * thread's slot taken, and its later lines would go to the port only */
void hal_log_fault(void)
{
    LONG me = (LONG)GetCurrentThreadId();
    int i;
    for (i = 0; i < LOG_SLOTS; i++)
        if (log_in[i] == me) log_in[i] = 0;
}

void hal_log(const char *fmt, ...)
{
    /* wvsprintf writes up to 1024 characters and takes no size: a 256-byte
     * buffer let a long log line overwrite the stack (2026-11-07: a vertex
     * dump of 280 characters hung Windows in 3DMark2001's fill-rate test).
     * The prefix, the text and the line end leave as one string. */
    static const char prefix[] = "nv50hal: ";
    char buf[sizeof prefix - 1 + 1025 + 2];
    va_list ap;
    int n;
    BOOL prof = prof_on && hal_inside();  /* a thread waiting for the lock must not touch the profile's stack */
    if (prof) prof_push_(PC_LOG);
    CopyMemory(buf, prefix, sizeof prefix - 1);
    va_start(ap, fmt);
    n = wvsprintfA(buf + sizeof prefix - 1, fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    if (n > 1024) n = 1024;
    n += sizeof prefix - 1;
    buf[n++] = '\r';
    buf[n++] = '\n';
    log_out(buf, (DWORD)n);
    if (prof) prof_pop_(PC_LOG);
}

/* ------------------------------------------------------------ registry */

/* ADVAPI32's registry calls are VxDCalls into VMM's registry on Win98
 * (RegOpenKeyExA pushes VMM service 0x10011 and calls KERNEL32 ordinal
 * 2): no 16-bit thunk, no Win16 lock. ADVAPI32 sits in the shared arena
 * (image base 0xBFE80000, the VM's copy) like KERNEL32 and USER32, so the
 * DLL's one import table holds for every process (Makefile --only-dlls). */
DWORD hal_reg_dword_or(const char *name, DWORD def)
{
    HKEY k;
    DWORD v = def, type = 0, n = sizeof v;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\W98NV50\\nv50", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExA(k, name, NULL, &type, (BYTE *)&v, &n) != ERROR_SUCCESS || type != REG_DWORD ||
            n != sizeof v)
            v = def;
        RegCloseKey(k);
    }
    return v;
}

DWORD hal_reg_dword(const char *name)
{
    return hal_reg_dword_or(name, 0);
}

/* 16:16 address of something inside the block, for DDRAW16. */
static DWORD far16(const void *p)
{
    return (blk->sel16 << 16) | (DWORD)((const BYTE *)p - (const BYTE *)blk);
}

/* ------------------------------------------------------------ GetDriverInfo */

static DWORD GetDriverInfo32_body(LPDDHAL_GETDRIVERINFODATA d);
HAL_ENTRY(static, GetDriverInfo32, LPDDHAL_GETDRIVERINFODATA, "GetDriverInfo", 3, HAL_FAULT_GETDRIVERINFO)
static DWORD GetDriverInfo32_in(LPDDHAL_GETDRIVERINFODATA d, DWORD *save)
{
    DWORD r;
    hal_enter("GetDriverInfo", save);
    r = GetDriverInfo32_body(d);
    hal_leave(save);
    return r;
}

static DWORD GetDriverInfo32_body(LPDDHAL_GETDRIVERINFODATA d)
{
    if (d3d_get_driver_info(d)) return DDHAL_DRIVER_HANDLED;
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

static DWORD DriverInit_body(DWORD context);
/* the fault answer: 0, the runtime goes on without the HAL */
HAL_ENTRY(, DriverInit, DWORD, "DriverInit", 1, { hal_fault_hr = 0; return 0; })
static DWORD DriverInit_in(DWORD context, DWORD *save)
{
    DWORD r;
    hal_lock_settings();                /* the lock's switches (vxd.c), read here and at ContextCreate */
    hal_enter_flags("DriverInit", save, HAL_E_NOPOLL);  /* the census counts it there */
    r = DriverInit_body(context);
    hal_leave(save);
    return r;
}

static DWORD DriverInit_body(DWORD context)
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
    chan_init();

    a->cb.dwSize = sizeof a->cb;
    /* No FlipToGDISurface: with it, DirectDraw stops calling Flip for the
     * first flip away from GDI's surface and reports FlipToGDISurface(0)
     * instead (seen 2026-11-02, docs/ddi/runtime.md section 2); without it, it flips
     * back to GDI's surface with an ordinary Flip, as with vmhal9x. */
    a->cb.dwFlags = DDHAL_CB32_CREATESURFACE | DDHAL_CB32_CANCREATESURFACE | DDHAL_CB32_WAITFORVERTICALBLANK |
                    DDHAL_CB32_GETSCANLINE;
    a->cb.CreateSurface = CreateSurface32;
    a->cb.CanCreateSurface = CanCreateSurface32;
    a->cb.WaitForVerticalBlank = WaitForVerticalBlank32;
    a->cb.GetScanLine = GetScanLine32;
    a->scb.dwSize = sizeof a->scb;
    a->scb.dwFlags = DDHAL_SURFCB32_DESTROYSURFACE | DDHAL_SURFCB32_LOCK | DDHAL_SURFCB32_UNLOCK | DDHAL_SURFCB32_BLT |
                     DDHAL_SURFCB32_GETBLTSTATUS | DDHAL_SURFCB32_FLIP | DDHAL_SURFCB32_GETFLIPSTATUS;
    a->scb.Flip = Flip32;
    a->scb.GetFlipStatus = GetFlipStatus32;

    a->scb.DestroySurface = DestroySurface32;
    a->scb.Lock = Lock32;
    a->scb.Unlock = Unlock32;
    a->scb.Blt = Blt32;
    a->scb.GetBltStatus = GetBltStatus32;
    a->pcb.dwSize = sizeof a->pcb;
    d3dpal_read_switch();               /* PalTextures: the format lists below and P8 surfaces (d3d/pal.c) */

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
    /* Caps follow passing tests (CLAUDE.md rule 1 in spirit): every bit
     * here is exercised by ddtest's ddcheck against DirectDraw's own
     * emulation (tools/win98/ddtest). */
    hi->ddCaps.dwCaps = DDCAPS_GDI;     /* the hardware is shared with GDI */
    if (chan_ready()) {
        hi->ddCaps.dwCaps |= DDCAPS_BLT | DDCAPS_BLTCOLORFILL | DDCAPS_COLORKEY | DDCAPS_BLTSTRETCH;
        hi->ddCaps.dwCKeyCaps = DDCKEYCAPS_SRCBLT;
        hi->ddCaps.dwFXCaps = DDFXCAPS_BLTSTRETCHX | DDFXCAPS_BLTSTRETCHXN | DDFXCAPS_BLTSTRETCHY |
                              DDFXCAPS_BLTSTRETCHYN | DDFXCAPS_BLTSHRINKX | DDFXCAPS_BLTSHRINKXN |
                              DDFXCAPS_BLTSHRINKY | DDFXCAPS_BLTSHRINKYN;
        hi->ddCaps.dwRops[(SRCCOPY >> 16) / 32] |= 1ul << ((SRCCOPY >> 16) % 32);
        /* system memory -> video memory: plain copies onto textures (managed
         * textures, phase 5 D3); the rest goes back to the emulation */
        hi->ddCaps.dwCaps |= DDCAPS_CANBLTSYSMEM;
        hi->ddCaps.dwSVBCaps = DDCAPS_BLT;
        hi->ddCaps.dwSVBRops[(SRCCOPY >> 16) / 32] |= 1ul << ((SRCCOPY >> 16) % 32);
    }
    hi->ddCaps.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_FLIP;
    hi->ddCaps.dwCaps |= DDCAPS_READSCANLINE;
    /* Palettes: none of the HAL's palette callbacks (CreatePalette,
     * SetPalette, SetEntries), with or without DDCAPS_PALETTE and
     * DDSCAPS_PALETTE, was ever called for the primary's palette (ddtest
     * 2026-11-02): DDRAW16 hands it to nv50.drv's SetPalette, which is
     * where the DAC is made fast (drv16/palette.c). */
    hi->ddCaps.dwCaps2 = DDCAPS2_WIDESURFACES;         /* the 2D engine takes up to 8192 wide */
    /* DDFLIP_NOVSYNC and DDFLIP_INTERVAL2..4 (flip.c,
     * docs/history/plans/drivertab-plan.md T3): the flip rate under each flag
     * and vsync setting is what `ddtest vsync` measures */
    hi->ddCaps.dwCaps2 |= DDCAPS2_FLIPNOVSYNC | DDCAPS2_FLIPINTERVAL;
    /* the primary's gamma ramp (hal32/design.md "9. Gamma"): the runtime takes
     * it to GDI, nv50.drv's DDIGammaRamp, the VxD's GAMMA_SET; what
     * `gammatest ddraw` checks */
    if (hal_gamma()) hi->ddCaps.dwCaps2 |= DDCAPS2_PRIMARYGAMMA;
    hi->ddCaps.dwVidMemTotal = vid_total();
    hi->ddCaps.dwVidMemFree = vid_total() > vid_used ? vid_total() - vid_used : 0;
    if (chan_ready()) {                 /* Direct3D (phase 5, d3d/) */
        d3d_fill_halinfo(hi);
        a->fourcc[0] = MAKEFOURCC('D', 'X', 'T', '1');
        a->fourcc[1] = MAKEFOURCC('D', 'X', 'T', '2');
        a->fourcc[2] = MAKEFOURCC('D', 'X', 'T', '3');
        a->fourcc[3] = MAKEFOURCC('D', 'X', 'T', '4');
        a->fourcc[4] = MAKEFOURCC('D', 'X', 'T', '5');
        hi->ddCaps.dwNumFourCCCodes = 5;
        hi->lpdwFourCC = (LPDWORD)far16(a->fourcc);
    }
    hi->GetDriverInfo = GetDriverInfo32;
    hi->dwMonitorFrequency = 60;
    hi->dwModeIndex = blk->curIndex;
    hi->dwNumModes = blk->numModes;
    hi->lpModeInfo = (LPDDHALMODEINFO)far16(a->modes);
    hi->dwFlags = DDHALINFO_ISPRIMARYDISPLAY | DDHALINFO_GETDRIVERINFOSET | DDHALINFO_GETDRIVERINFO2;   /* D7: DX8 caps */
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

/* The processes that have the DLL loaded (shared data). On Win98 that is
 * DDHELP.EXE alone (VM, 2026-11-15: one attach a boot, none of an
 * application; docs/ddi/runtime.md section 2), so the table holds DDHELP
 * and the 3D buffers stay for the session; it is kept for a runtime that
 * loads the DLL into applications. A process that
 * is killed gets no DLL_PROCESS_DETACH, so a count stayed above zero for
 * good and the 3D buffers (the 16 MB vertex ring among them) leaked when
 * the DLL went (hal32/design.md section 1, "Attach and detach"). Each detach
 * drops its own pid and those of processes that are gone (hal_process_alive,
 * as vxd.c gives back VxD handles); the 3D buffers go when none is left. A
 * live process is never taken for gone (OpenProcess opens any live pid on
 * Win9x); a dead one whose pid a new process took keeps the buffers (a leak,
 * as before). A process the table cannot hold counts in `untracked`, which
 * keeps them too. The table and the 3D buffers' teardown are the HAL lock's
 * (DllMain takes it, hal_lock_dllmain). */
#define MAX_ATTACHED 64
static DWORD attached[MAX_ATTACHED];
static LONG untracked;

static void attach_note(DWORD pid)
{
    int i, free_ = -1;
    for (i = 0; i < MAX_ATTACHED; i++) {
        if (attached[i] == pid) return;
        if (!attached[i] && free_ < 0) free_ = i;
    }
    if (free_ < 0)                      /* full: give back the slots of processes that are gone */
        for (i = 0; i < MAX_ATTACHED; i++)
            if (!hal_process_alive(attached[i])) {
                attached[i] = 0;
                if (free_ < 0) free_ = i;
            }
    if (free_ >= 0) attached[free_] = pid;
    else untracked++;
}

/* the last process leaves: no other live one has the DLL */
static BOOL detach_last(DWORD pid)
{
    int i, left = 0;
    BOOL found = FALSE;
    for (i = 0; i < MAX_ATTACHED; i++)
        if (attached[i] == pid) {
            attached[i] = 0;
            found = TRUE;
        }
    if (!found && untracked > 0) untracked--;
    for (i = 0; i < MAX_ATTACHED; i++) {
        if (!attached[i]) continue;
        if (!hal_process_alive(attached[i])) {
            hal_log("DLL detach (pid %lx): pid %lx left without a detach", pid, attached[i]);
            attached[i] = 0;
        } else
            left++;
    }
    /* one line per process that leaves: whether a killed one was seen
     * gone and when the 3D buffers go (open-points, 2026-11-15) */
    hal_log("DLL detach (pid %lx): %d other process(es) attached, %ld untracked%s", pid, left, (long)untracked,
            !left && untracked <= 0 ? ": the last one, the 3D buffers go" : "");
    return !left && untracked <= 0;
}

/* The HAL is built for SSE2 (Pentium 4 / Athlon 64 and later, every CPU
 * on a PCIe board; docs/toolchain.md "SSE2"). On an older CPU the DLL
 * refuses to load (DirectDraw then runs without our HAL) instead of
 * faulting on the first SSE2 instruction. These two functions are built
 * without SSE so the check itself runs everywhere. */
__attribute__((target("no-sse,fpmath=387"))) static BOOL cpu_has_sse2(void)
{
    DWORD a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    (void)a; (void)b; (void)c;
    return (d & (1u << 26)) != 0;
}

/* DllMain inside the frame (guard.c): its three arguments as the data;
 * the fault answer: an attach fails (the DLL is not loaded), a detach
 * goes on. The SSE2 check stays in front: nothing else may run on a CPU
 * without SSE2. */
struct dllmain_args { HINSTANCE inst; DWORD reason; LPVOID reserved; };
static DWORD dllmain_fault(void *p)
{
    hal_fault_hr = 0;
    return ((const struct dllmain_args *)p)->reason == DLL_PROCESS_ATTACH ? FALSE : TRUE;
}
static DWORD dllmain_in(void *p, DWORD *save);
static const struct hal_entry dllmain_entry = { "DllMain", dllmain_in, dllmain_fault, 2 };

__attribute__((target("no-sse,fpmath=387"))) BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    struct dllmain_args a;
    if (reason == DLL_PROCESS_ATTACH && !cpu_has_sse2()) {
        static const char msg[] = "nv50hal: this CPU has no SSE2: nv50hal.dll needs a Pentium 4 / Athlon 64 or later; not loaded\r\n";
        const char *m;
        for (m = msg; *m; m++) __asm__ volatile("outb %b0, $0xe9" : : "a"(*m));
        return FALSE;
    }
    if (reason == DLL_PROCESS_ATTACH) hal_instance = inst;     /* before the frame: its log line reads the image size */
    a.inst = inst;
    a.reason = reason;
    a.reserved = reserved;
    return (BOOL)hal_call(&dllmain_entry, &a);
}

static DWORD dllmain_in(void *p, DWORD *save)
{
    const struct dllmain_args *a = (const struct dllmain_args *)p;
    HINSTANCE inst = a->inst;
    DWORD reason = a->reason;
    LPVOID reserved = a->reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        hal_lock_dllmain("DllMain attach", save, FALSE);
        hal_census("DllMain attach");
        attach_note(GetCurrentProcessId());
        {
            char exe[MAX_PATH];
            if (!GetModuleFileNameA(NULL, exe, sizeof exe)) lstrcpyA(exe, "?");
            hal_log("DLL attach (nv50hal.dll " W98NV50_VERSION_STR ", pid %lx, %s)", GetCurrentProcessId(), exe);
        }
        hal_unlock_dllmain(save);
    } else if (reason == DLL_PROCESS_DETACH) {
        const char *what = reserved ? "DllMain detach (process exit)" : "DllMain detach (FreeLibrary)";
        /* at process exit every other thread of the process is gone: an
         * owner of this process is taken over at once */
        hal_lock_dllmain(what, save, reserved != NULL);
        hal_census(what);
        if (detach_last(GetCurrentProcessId()) && blk) {
            if (!(save[0] & SV_LOCKED)) hal_drop_dead_batch();  /* LockOff; else a dead owner's words went with the takeover */
            d3dhw_fini();               /* the DLL goes: the 3D buffers with it */
            hal_lock_report("last detach");
        }
        vxd_close();
        hal_unlock_dllmain(save);
    }
    return TRUE;
}
