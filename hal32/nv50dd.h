/* SPDX-License-Identifier: MIT */
/*
 * nv50dd.h - the block nv50.drv shares with nv50hal.dll for the DirectDraw
 * hand-off (hal32/design.md section 2).
 *
 * nv50.drv allocates it once (DPMI memory in the shared arena, with an LDT
 * selector over it) and hands its flat address to DirectDraw as the
 * DD32BITDRIVERDATA context. The sequence (hal32/ddi/ddhandoff9x.h):
 *
 *   DDNEWCALLBACKFNS      nv50.drv keeps DDRAW16's SetInfo
 *   DDGET32BITDRIVERNAME  nv50.drv: "NV50HAL.DLL", "DriverInit", the block
 *   DriverInit(block)     nv50hal.dll builds DDHALINFO and the callback
 *                         tables in the block's HAL area, with 16:16
 *                         pointers (sel16:offset) where DDRAW16 reads them,
 *                         and records where the mode-dependent fields are
 *   DDCREATEDRIVEROBJECT  nv50.drv writes the current mode into those fields
 *                         and calls SetInfo(sel16:halinfo_off, reset); a
 *                         mode change repeats only this step
 *
 * Shared by drv16 (Open Watcom, 16-bit) and hal32 (MinGW, 32-bit): DWORD and
 * char members only, so the layout is the same at any packing >= 2. DWORD
 * must be the 32-bit unsigned type on both sides (<windows.h>).
 */
#ifndef NV50DD_H
#define NV50DD_H

#define NV50DD_MAGIC        0x44443550ul    /* 'P5DD' little endian */
#define NV50DD_VERSION      5ul         /* 2: the DirectDraw channel (H2); 3: flip chains (H3); 4: fbOffset (API 5);
                                         * 5: gdiScreenDraws */
#define NV50DD_BLOCK_SIZE   0x4000ul        /* 16 KB, under one 64 KB selector */
#define NV50DD_MAX_MODES    48
#define NV50DD_HAL_NAME     "NV50HAL.DLL"
#define NV50DD_HAL_ENTRY    "DriverInit"

/* One display mode nv50.drv can set (its VBE list, 8 bpp and up). */
typedef struct {
    DWORD width, height, bpp, pitch;
} NV50DD_MODE;

/* The leading part of DDPIXELFORMAT and VIDMEMINFO (ddrawi9x.h), the fields
 * nv50.drv refreshes on every DDCREATEDRIVEROBJECT. The HAL asserts these
 * match its full declarations. */
typedef struct {
    DWORD dwSize, dwFlags, dwFourCC, dwRGBBitCount;
    DWORD dwRBitMask, dwGBitMask, dwBBitMask, dwRGBAlphaBitMask;
} NV50DD_PIXELFORMAT;

typedef struct {
    DWORD fpPrimary, dwFlags, dwDisplayWidth, dwDisplayHeight, lDisplayPitch;
    NV50DD_PIXELFORMAT ddpfDisplay;
} NV50DD_VMIHEAD;

typedef struct {
    DWORD magic, version, size;
    DWORD sel16;            /* selector over the block: 16:16 = sel16:offset */
    DWORD flat;             /* the block's flat address */

    /* --- written by nv50.drv ------------------------------------------ */
    DWORD lpPDevice;        /* 16:16 address of nv50.drv's PDEVICE */
    DWORD fbFlat;           /* flat address of the primary through BAR1 (BAR1 + fbOffset) */
    DWORD fbWindow;         /* bytes from fbFlat the CPU may use (the rest of the BAR1 identity window;
                             * at most its first 16 MB on the VBE path, drv16/dd.c dd_fb_changed) */
    DWORD fbOffset;         /* VRAM offset of the primary (API 5: 0 VBE, 1 MiB native): the GPU
                             * sees it at fb_gpu + fbOffset, SCANOUT_BASE takes fbOffset + chain
                             * offset. Rewritten by nv50.drv at every mode set: read it, do not
                             * copy it. */
    DWORD vramSize;         /* VRAM bytes Windows may count (capped, docs/architecture.md) */
    NV50DD_MODE cur;        /* the mode being shown */
    DWORD curIndex;         /* its index in modes[] */
    DWORD numModes;
    NV50DD_MODE modes[NV50DD_MAX_MODES];
    DWORD gdiCtrlFlat;      /* GDI channel control area (REF at +0x48), 0 = none */
    DWORD gdiLastSeq;       /* the GDI channel's last fence; the screen is up to
                             * date for the CPU once REF has reached it */
    DWORD runtimeVersion;   /* DDVERSIONINFO as the runtime sent it (log) */

    /* --- written by nv50hal.dll (DriverInit) -------------------------- */
    DWORD halReady;         /* nonzero once DriverInit has built the HAL area */
    DWORD halInfoOff;       /* offset of DDHALINFO in the block */
    DWORD halVmiOff;        /* offset of DDHALINFO.vmiData (NV50DD_VMIHEAD) */
    DWORD halModeIndexOff;  /* offset of DDHALINFO.dwModeIndex */
    DWORD halInits;         /* DriverInit calls (one per process using DirectDraw) */
    DWORD halInstance;      /* nv50hal.dll's module handle: DDHALINFO.hInstance,
                             * and DDCREATEDRIVEROBJECT's output (as vmdisp9x) */

    /* --- the DirectDraw channel (nv50hal.dll, H2) ------------------------
     * Created once by the first process that loads the HAL and kept here,
     * not in the DLL: the DLL unloads whenever no process uses DirectDraw,
     * the block stays as long as nv50.drv. */
    DWORD halChan;          /* channel id, 0 = none yet */
    DWORD halCtrlFlat;      /* its control page (REF at +0x48) */
    DWORD halLastSeq;       /* last fence the HAL submitted */
    DWORD halBroken;        /* the HAL gave up on its channel: blits in software */
    DWORD halPb[64];        /* the channel's struct pb (pushbuf/pb.h), HAL only */
    DWORD halFlipChain;     /* nonzero while a flip chain's buffers fill the VBE
                             * window below the screen: nv50.drv keeps its
                             * SaveScreenBitmap copies out of there (H3) */
    DWORD gdiScreenDraws;   /* nv50.drv: its BitBlt and ExtTextOut calls onto the screen
                             * while halFlipChain is set (any change: GDI drew into the
                             * memory at the chain's offset 0, GDI's screen; the HAL's
                             * render target shadow of that buffer must not copy older
                             * draws over it: d3d/shadow.c shadow_gdi_check) */
    DWORD reserved[15];

    /* followed by the HAL area: DDHALINFO, callback tables, mode list */
} NV50DD_BLOCK;

#define NV50DD_HAL_AREA_OFF ((DWORD)sizeof(NV50DD_BLOCK))

#endif
