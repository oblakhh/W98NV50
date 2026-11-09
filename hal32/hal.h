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
#include "prof.h"

#define SASSERT(c, n) typedef char nv50hal_assert_##n[(c) ? 1 : -1]

/* nv50hal.c */
extern HINSTANCE hal_instance;
extern NV50DD_BLOCK *blk;               /* nv50.drv's shared block (DriverInit) */
void hal_log(const char *fmt, ...);
/* a DWORD of HKLM\Software\nvlegacy\nv50, 0 when absent or not a DWORD */
DWORD hal_reg_dword(const char *name);

/* PerfOff (hal32/README.md "PerfOff"): HKLM\Software\nvlegacy\nv50
 * PerfOff (DWORD, absent = 0), read at every ContextCreate and flip chain
 * like Profile. Each bit set puts one of the CPU-time changes of
 * 2026-11-09 back to the behaviour before it, so a regression can be
 * bisected in one VM run. */
#define PERF_OFF_LOOKUP    0x01u        /* surface handles: linear search, IsBadReadPtr on every buffer lookup */
#define PERF_OFF_LOG       0x02u        /* port 0xE9 one OUT per character */
#define PERF_OFF_INDEX     0x04u        /* index range scans and inline indices: the plain C loops */
#define PERF_OFF_CONSTDIFF 0x08u        /* constants: whole sets pushed, not only the words that changed */
#define PERF_OFF_CONSTDIRTY 0x10u       /* constants: every render or stage state change rebuilds them all */
#define PERF_OFF_VERTEX    0x20u        /* vertices: every DX8 draw copies its own, streams bound again */
#define PERF_OFF_FLIP      0x40u        /* Flip waits for the new picture's GPU work before it returns */
#define PERF_OFF_LEAD      0x80u        /* latest wins: a Flip the rule lets through returns without any GPU wait
                                         * (the CPU runs as far ahead as the pushbuffer lets it; flip.c flip_lead) */
extern DWORD hal_perf_off;
#define PERF_OLD(bit)      ((hal_perf_off & (bit)) != 0)
void hal_read_perf_off(void);           /* the registry value, logged when it changes */

/* vxd.c: nv50core.vxd through this process's handle */
DWORD vxd_call(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size);   /* 0 or a Win32 error */
/* HAL entry tracing: another process's call while one is inside is logged */
void hal_enter(const char *what, DWORD *save);
void hal_leave(const DWORD *save);
void  vxd_close(void);
extern u64   fb_gpu;                    /* GPU address of VRAM 0 (the primary), from GET_INFO */
/* The driver's settings (api.h API 8) as the VxD keeps them: read now when
 * `now` (a flip chain, a Direct3D context), else at most every
 * HAL_SETTINGS_MS; the defaults when the VxD does not answer. Never NULL. */
#define HAL_SETTINGS_MS 250
const struct nv50_settings *hal_settings(BOOL now);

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
    /* Direct3D (phase 5): a render target's block-linear shadow, which the
     * 3D engine draws into (a linear colour target with a Z buffer is
     * refused by the G92); the linear surface is what DirectDraw, GDI and
     * the display see. Each side may be the newer one (d3d/shadow.c). */
    DWORD sh_handle;        /* shadow BO, 0 = none */
    u64   sh_gpu;
    DWORD sh_fmt;           /* NV_G80_SURFACE_FORMAT_* the 3D engine renders */
    BOOL  sh_gpu_newer;     /* drawn into since the last copy to the linear surface */
    BOOL  sh_lin_newer;     /* the linear surface written since the last copy to the shadow */
    /* a Z buffer: block-linear Z32_FLOAT (or with S8), no CPU access */
    BOOL  zeta;
    DWORD zfmt;             /* NV_G80_ZETA_FORMAT_* */
    /* written by the CPU (a writable Lock) or a Blt since a texture
     * upload last read it (d3d/texture.c clears it) */
    BOOL  cpu_written;
    DWORD tex_slot;         /* a level of texture slot - 1 (d3d/texture.c), 0 = none */
    DWORD fourcc;           /* DXT1-5: rows of 4x4 blocks, pitch = one row of blocks; 0 = RGB */
} SURFREC;

#define WINDOW_HANDLE 0xFFFFFFFFul
SURFREC *surf_of(LPDDRAWI_DDRAWSURFACE_GBL g);
BOOL is_dxt(DWORD fourcc);              /* a DXT1-5 FOURCC (block-compressed); DX8's Q8W8V8U8 / V16U16 are not */
DWORD surf_index_at(DWORD cpu);         /* D7: a record by its CPU address, 1-based, 0: none */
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
struct pb *chan_pb(void);               /* its pushbuffer (also for the 3D engine, d3d/) */
DWORD chan_submit(void);                /* kick with a fence; its sequence, 0 = channel given up */
/* 2D-engine copy of w x h pixels between two surfaces, each pitch-linear
 * (pitch) or block-linear (pitch 0, tile mode tm: Mesa's level tile_mode);
 * same format both sides */
void  blt_copy(u64 dst, DWORD dst_pitch, DWORD dst_tm, u64 src, DWORD src_pitch, DWORD src_tm, DWORD w, DWORD h,
               DWORD fmt);
BOOL  chan_passed(DWORD seq);           /* has the channel passed fence seq (0 = always) */
void  chan_wait(DWORD seq, int site);   /* wait for it (rule 7: logs and gives up after ~2 s); site: PW_* (prof.h) */
void  wait_gdi(void);                   /* the GDI channel's last fence (nv50.drv's drawing) */
DWORD WINAPI Blt32(LPDDHAL_BLTDATA d);
DWORD WINAPI GetBltStatus32(LPDDHAL_GETBLTSTATUSDATA d);

/* d3d/shadow.c: render target shadows (no-ops for surfaces without one) */
BOOL  shadow_attach(SURFREC *r);        /* give a render target its shadow */
void  shadow_upload(SURFREC *r);        /* linear -> shadow if the linear side is newer (emits, no kick) */
void  shadow_resolve(SURFREC *r);       /* shadow -> linear if the GPU side is newer (emits, kicks) */
void  shadow_free(SURFREC *r);
/* d3d/hw.c: a surface is going away; the 3D state must not name it */
void  d3dhw_forget(SURFREC *r);
void  d3dhw_fini(void);                 /* the last process detaches: free the 3D buffers */
/* d3d/texture.c: the GPU wrote a surface; the next texture bind flushes the texture cache */
void  d3dtex_gpu_written(void);

/* flip.c: flips and vertical blank; vsync and the frame limit (T3) */
void  flip_wait_for(DWORD cpu);         /* memory leaving the screen: wait until it has (not with vsync off) */
void  flip_poll(void);                  /* hal_enter: a start waiting for the take point (vsync off) */
void  flip_reset(void);                 /* GDI's screen back on display */
void  flip_new_chain(void);             /* log the next chain's first flips */
DWORD WINAPI Flip32(LPDDHAL_FLIPDATA d);
DWORD WINAPI GetFlipStatus32(LPDDHAL_GETFLIPSTATUSDATA d);
DWORD WINAPI WaitForVerticalBlank32(LPDDHAL_WAITFORVERTICALBLANKDATA d);
DWORD WINAPI GetScanLine32(LPDDHAL_GETSCANLINEDATA d);

#endif
