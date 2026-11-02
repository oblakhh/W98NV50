/*
 * hal.h - nv50hal.dll internals shared by its source files (hal32/README.md).
 *
 * The DLL's data is shared by every process (all sections shared,
 * w9xfix.py shared): globals here exist once for the whole system, and
 * per-process state (the VxD handle) sits in tables keyed by process id.
 * DirectDraw serialises calls into the HAL with its own cross-process
 * lock, so the tables need no lock of their own.
 */
#ifndef NV50HAL_H
#define NV50HAL_H

#include <windows.h>
#include <stdarg.h>
#include <stddef.h>
#include "dx9ddi.h"
#include "nv50core/api.h"
#include "nv50dd.h"
#include "pb.h"

#define SASSERT(c, n) typedef char nv50hal_assert_##n[(c) ? 1 : -1]

/* nv50hal.c */
extern HINSTANCE hal_instance;
extern NV50DD_BLOCK *blk;               /* nv50.drv's shared block (DriverInit) */
void hal_log(const char *fmt, ...);

/* vxd.c: nv50core.vxd through this process's handle */
DWORD vxd_call(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size);   /* 0 or a Win32 error */
void  vxd_close(void);
extern u64   fb_gpu;                    /* GPU address of VRAM 0 (the primary), from GET_INFO */

/* surface.c: video memory */
typedef struct {
    DWORD handle;           /* BO handle, 0 = free slot */
    DWORD cpu;              /* fpVidMem */
    u64   gpu;              /* GPU virtual address */
    DWORD size;
    DWORD pitch;
    DWORD width, height, bpp;
    BOOL  alpha;            /* the format has an alpha channel (DDPF_ALPHAPIXELS) */
    BOOL  window;           /* flip chain buffer in the VBE window (no BO; handle WINDOW_HANDLE) */
    DWORD win_off;          /* its VRAM offset */
    DWORD last_seq;         /* last DirectDraw-channel fence that used it (0 = none) */
} SURFREC;

#define WINDOW_HANDLE 0xFFFFFFFFul
SURFREC *surf_of(LPDDRAWI_DDRAWSURFACE_GBL g);
DWORD    vid_total(void);
DWORD    format_bpp(const DDPIXELFORMAT *pf);
DWORD WINAPI CanCreateSurface32(LPDDHAL_CANCREATESURFACEDATA d);
DWORD WINAPI CreateSurface32(LPDDHAL_CREATESURFACEDATA d);
DWORD WINAPI DestroySurface32(LPDDHAL_DESTROYSURFACEDATA d);
DWORD WINAPI Lock32(LPDDHAL_LOCKDATA d);
DWORD WINAPI GetAvailDriverMemory32(LPDDHAL_GETAVAILDRIVERMEMORYDATA d);
extern DWORD vid_used;

/* blt.c: the DirectDraw channel and the 2D engine */
void  chan_init(void);                  /* DriverInit: create or take over the channel */
BOOL  chan_ready(void);
BOOL  chan_passed(DWORD seq);           /* has the channel passed fence seq (0 = always) */
void  chan_wait(DWORD seq);             /* wait for it (rule 7: logs and gives up after ~2 s) */
void  wait_gdi(void);                   /* the GDI channel's last fence (nv50.drv's drawing) */
DWORD WINAPI Blt32(LPDDHAL_BLTDATA d);
DWORD WINAPI GetBltStatus32(LPDDHAL_GETBLTSTATUSDATA d);

/* flip.c: flips and vertical blank */
BOOL  flip_done(void);
void  flip_wait_for(DWORD cpu);         /* memory leaving the screen: wait until it has */
void  flip_reset(void);                 /* GDI's screen back on display */
void  flip_new_chain(void);             /* log the next chain's first flips */
DWORD WINAPI Flip32(LPDDHAL_FLIPDATA d);
DWORD WINAPI GetFlipStatus32(LPDDHAL_GETFLIPSTATUSDATA d);
DWORD WINAPI WaitForVerticalBlank32(LPDDHAL_WAITFORVERTICALBLANKDATA d);
DWORD WINAPI GetScanLine32(LPDDHAL_GETSCANLINEDATA d);

#endif
