/* SPDX-License-Identifier: MIT */
/*
 * hal.h - nv50hal.dll internals shared by its source files (hal32/README.md).
 *
 * The DLL's data is shared by every process (all sections shared,
 * w9xfix.py shared): globals here exist once for the whole system, and
 * per-process state (the VxD handle) sits in tables keyed by process id.
 * Every entry point runs between hal_enter and hal_leave, which take and
 * give back the HAL lock (vxd.c, lock.h; docs/history/plans/hal-lock-plan.md):
 * one thread at a time is inside, whatever the runtime's own locks do
 * (in the runs on record they serialise the callbacks too, the Win16
 * lock and another that DriverInit and DllMain lie outside of;
 * docs/ddi/runtime.md section 5). What a thread does without the lock:
 * hal_log, vxd()'s handle table (interlocked), hal_process_alive.
 *
 * Every entry point is a HAL_ENTRY (below; guard.c, seh.h,
 * docs/history/plans/seh-plan.md): the callback the runtime calls hands its
 * data to hal_call, which runs hal_enter, the body and hal_leave inside a
 * structured-exception frame at fs:[0]. A fault inside is logged first
 * (FAULT in <entry> ...: code, EIP as nv50hal+offset, registers, stack),
 * the entry's fault answer is written (an error in the result field and
 * HANDLED), what the entry held is given back (hal_leave_fault: unkicked
 * words dropped, state emitted again, the lock back), the frames below are
 * unwound, and the runtime gets the answer as if the callback had returned
 * it. A Direct3D context that faults 16 times is dead (its entries answer
 * D3DHAL_CONTEXT_BAD without running). SehOff = 1: no frame.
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
/* a DWORD of HKLM\Software\W98NV50\nv50, 0 when absent or not a DWORD */
DWORD hal_reg_dword(const char *name);
DWORD hal_reg_dword_or(const char *name, DWORD def);   /* absent or not a DWORD: def */

/* vxd.c: nv50core.vxd through this process's handle */
DWORD vxd_call(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size);   /* 0 or a Win32 error */
/* LOG_WRITE of n bytes at s (n 0: only the answer, into out if not NULL) */
DWORD vxd_log_write(const char *s, DWORD n, struct nv50_log_write_out *out);
/* Every entry point: DWORD save[HAL_SAVE]; hal_enter("Name", save); ...;
 * hal_leave(save). hal_enter takes the HAL lock (it waits for it, loudly
 * after 3 s, and takes it over from a dead owner or after 10 s), and
 * counts the entry for the profile; at the outermost entry it polls a
 * pending flip (not with HAL_E_NOPOLL: Flip writes the newer target
 * itself, DriverInit is not a call of the running application). With
 * LockOff it takes no lock and logs another process's entry while one is
 * inside, as before the lock. */
#define HAL_SAVE 4
#define SV_LOCKED 1u                    /* save[0]: this call went through the lock */
#define SV_OUTER  2u                    /* save[0]: the outermost entry of this thread */
#define SV_NOLOCK 4u                    /* save[0]: hal_enter ran with LockOff (no lock; in_pid kept in save[2..3]) */
#define HAL_E_NOPOLL 1u
void hal_enter_flags(const char *what, DWORD *save, DWORD flags);
#define hal_enter(what, save) hal_enter_flags(what, save, 0)
void hal_leave(const DWORD *save);
/* the fault handler's leave stage (guard.c, docs/history/plans/seh-plan.md
 * 5.4): what the faulting entry left is reset (hal_recover) and the lock given
 * back at once (outermost) or one level (nested); returns HLF_* */
enum { HLF_NONE, HLF_GIVEN, HLF_NESTED, HLF_LOCKOFF, HLF_TAKEN };
DWORD hal_leave_fault(const DWORD *save);
DWORD hal_lock_depth(void);             /* the lock's depth when this thread owns it, else 0 */

/* guard.c: the structured-exception frame around every entry point
 * (seh.h; docs/history/plans/seh-plan.md). Each entry is HAL_ENTRY: the
 * callback the runtime calls is fn32, which hands its data to hal_call;
 * hal_call runs fn32_in (hal_enter, the body, hal_leave) inside the frame. A
 * fault inside is logged, answered with the entry's fault answer (FAULT_BODY,
 * with `d` the callback's data: the result field set, the return value
 * returned), what the entry held is given back (hal_leave_fault) and the
 * runtime gets the answer as if the callback had returned it. With SehOff
 * hal_call calls fn32_in directly. `no` is the plan's section 4 number
 * (SehTest). */
struct hal_entry {
    const char *name;                   /* "Blt" */
    DWORD (*fn)(void *d, DWORD *save);  /* hal_enter ... the body ... hal_leave */
    DWORD (*fault)(void *d);            /* the fault answer */
    DWORD no;
};
DWORD hal_call(const struct hal_entry *e, void *d);
extern DWORD hal_seh_off;               /* SehOff: no frame */
extern DWORD hal_fault_hr;              /* the result the last fault answer wrote (its second log line) */
extern DWORD hal_faults, hal_fault_last_pid, hal_fault_last_eip;   /* faults caught in all, the last one's */
extern const char *hal_fault_last_what;
void hal_seh_settings(void);            /* SehOff, SehTest...: read with the lock's (hal_lock_settings) */
extern volatile LONG hal_seh_test_armed;    /* SehTest: hal_enter calls hal_seh_test */
void hal_seh_test(const char *what, DWORD *save);
void hal_log_fault(void);               /* nv50hal.c: this thread's log slots freed (a fault inside the log path) */
#define HAL_ENTRY(sc, fn32, T, name, no, FAULT_BODY)                                                       \
    static DWORD fn32##_in(T d, DWORD *save);                                                             \
    static DWORD fn32##_inp(void *p, DWORD *save) { return fn32##_in((T)p, save); }                       \
    static DWORD fn32##_fault(void *p)                                                                    \
    {                                                                                                     \
        T d = (T)p;                                                                                       \
        (void)d;                                                                                          \
        FAULT_BODY                                                                                        \
    }                                                                                                     \
    sc DWORD WINAPI fn32(T d)                                                                             \
    {                                                                                                     \
        static const struct hal_entry e = { name, fn32##_inp, fn32##_fault, no };                         \
        return hal_call(&e, (void *)d);                                                                   \
    }
/* the usual fault answers: an error in the result field, HANDLED (never
 * NOTHANDLED: that sends a Blt or a Lock to the runtime's emulation) */
#define HAL_FAULT_RV(field, hr)                                                                           \
    {                                                                                                     \
        d->field = (hr);                                                                                  \
        hal_fault_hr = (DWORD)(hr);                                                                       \
        return DDHAL_DRIVER_HANDLED;                                                                      \
    }
#define HAL_FAULT_DD  HAL_FAULT_RV(ddRVal, DDERR_GENERIC)
#define HAL_FAULT_D3D HAL_FAULT_RV(ddrval, DDERR_GENERIC)
#define HAL_FAULT_GETDRIVERINFO { d->dwActualSize = 0; HAL_FAULT_RV(ddRVal, DDERR_GENERIC) }
#define HAL_FAULT_DP2 { d->dwErrorOffset = 0; HAL_FAULT_RV(ddrval, DDERR_GENERIC) }
BOOL hal_inside(void);                  /* this thread owns the lock, or LockOff */
void hal_lock_report(const char *when); /* the lock's statistics, one line */
/* DllMain: the lock alone; process_gone: DLL_PROCESS_DETACH at process
 * termination (an owner of this process is taken over at once) */
void hal_lock_dllmain(const char *what, DWORD *save, BOOL process_gone);
void hal_unlock_dllmain(const DWORD *save);
/* the lock's registry switches (LockOff, LockHoldMs, LockCensus; plan section 5.7): DriverInit, ContextCreate */
void hal_lock_settings(void);
extern DWORD hal_lock_off, hal_lock_hold_ms;
/* LockTest bit 0: TRUE once, for the CreateSurfaceEx that is to return
 * without hal_leave (the abandon rule's and the 10 s takeover's test) */
BOOL hal_lock_test_abandon(void);
void hal_hold(const DWORD *save);       /* the outermost CreateSurfaceEx: stay inside LockHoldMs ms */
void hal_census(const char *what);      /* LockCensus: DriverInit and DllMain, which have no hal_enter */
void  vxd_close(void);
/* BO_OWN (api.h): the BO is this process's, so the VxD frees it if
 * Windows destroys the process without DirectDraw's cleanup. Only for a
 * BO nothing but this process uses: a surface's memory, its shadows and
 * Z companions, a texture's copy; never the shared ones (channel, 3D
 * buffers). A refusal leaves it unowned (logged a few times). */
void  vxd_bo_own(DWORD handle);
BOOL  hal_process_alive(DWORD pid);     /* OpenProcess works and the process has no exit code */
/* this process instance's key (its VxD slot's cookie; Windows 98 reuses
 * pids): per-process tallies such as the fault log's budget */
DWORD hal_process_key(void);
/* The census (hal32/design.md section 1, "The census"): what the HAL holds
 * of one process instance, counted by its key. hal_gone_poll (hal_enter,
 * the outermost entry, inside the lock) looks for processes gone and logs
 * a census line for each at once and again HAL_GONE_LATER_MS later. */
struct hal_recs {
    DWORD surfs, kb;                    /* SURFRECs it made and their bytes in vid_used (KB) */
    DWORD window;                       /* of them, flip chain buffers (the scanout window, no BO) */
    DWORD shadows, textures;            /* of them, with a render-target shadow, with a texture slot */
    DWORD ctxs, decls, shaders, sbs;    /* its contexts, and their declarations, shaders and state blocks */
    DWORD handles;                      /* surface handles of its CreateSurfaceEx calls */
};
#define HAL_GONE_LATER_MS 5000
void  hal_gone_poll(void);
void  surf_recs(DWORD key, struct hal_recs *r);     /* surface.c: the SURFRECs of key, added to r */
void  d3d_recs(DWORD key, struct hal_recs *r);      /* d3d/context.c: contexts and handles of key, added to r */
/* The sweep (hal32/design.md section 1): what an ended process still holds
 * HAL_GONE_LATER_MS after its end is freed as the fault answers free it;
 * a swept surface's global is remembered so that a late DestroySurface
 * of it finds nothing. Each adds what it freed to r. */
void  surf_sweep(DWORD key, struct hal_recs *r);
void  d3d_sweep(DWORD key, struct hal_recs *r);
extern u64   fb_gpu;                   /* GPU address of VRAM 0 (the primary), from GET_INFO */
/* The driver's settings (api.h API 8) as the VxD keeps them: read now when
 * `now` (a flip chain, a Direct3D context), else at most every
 * HAL_SETTINGS_MS; the defaults when the VxD does not answer. With the
 * calling game's own values over them (vxd.c own_settings). Inside an
 * entry only, and good until it ends. Never NULL. */
#define HAL_SETTINGS_MS 250
const struct nv50_settings *hal_settings(BOOL now);
/* TRUE while the display has a gamma ramp (a native mode: GAMMA_GET's
 * NV50_GAMMAF_NATIVE); the gamma caps follow it */
BOOL hal_gamma(void);

/* surface.c: video memory */
/* surface.c: the records of the surfaces the HAL made (each texture's
 * too, d3d/texture.c). Each level of a texture is a surface. Slave Zero's
 * Direct3D renderer makes more than 4096 at its start */
#define HAL_MAX_SURFACES 16384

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
    DWORD sh_gdi;           /* GDI's screen (a flip chain's buffer at offset 0): nv50dd.h gdiScreenDraws when
                             * the shadow and the memory last agreed (d3d/shadow.c gdi_check) */
    /* T10 (docs/history/plans/fsaa-plan.md, core/msaa.h): the samples a pixel
     * the 3D engine renders into the shadow (a Z buffer: into the buffer
     * itself): 1, 2, 4 or 8, 0 for a colour surface without a shadow yet; the
     * block shifts; where the level came from */
    DWORD ms, ms_x, ms_y;
    DWORD ms_app;           /* the application's D3DMULTISAMPLE type (DDSCAPS3_MULTISAMPLE_MASK of
                             * dwCaps3 at CreateSurface), 0 = none */
    BOOL  ms_forced;        /* ms came from the fsaa setting (a flip chain member) */
    DWORD sh_bytes;         /* the shadow's bytes (and the 8x intermediate's) counted in vid_gpu_used */
    DWORD sh_tmp_handle;    /* 8x: the 2w x h intermediate of the two-pass resolve, 0 = none */
    u64   sh_tmp_gpu;
    /* a Z buffer: block-linear Z32_FLOAT (or with S8, or the scaled 24-bit
     * buffer below), no CPU access to that; a 16-bit one has a linear R16
     * twin, its fpVidMem, filled on Lock by the card's conversion into an
     * R16 target (d3d/zpass.c) and an M2MF copy, or from a raw M2MF copy
     * of the depth into a staging buffer that the CPU converts, and
     * written back before the next draw if the CPU wrote it (d3d/shadow.c
     * zeta_resolve/upload, 2026-11-12: Motorhead reads Z back for its lens
     * flares) */
    BOOL  zeta;
    DWORD zfmt;             /* NV_G80_ZETA_FORMAT_* */
    /* a 16-bit Z buffer a pre-DX7 context bound first becomes a scaled
     * 24-bit buffer (d3d/shadow.c zeta_z24, design.md 14 "The 24-bit
     * buffer"): kind Z24_S8 with ZETA_FORMAT Z24_X8, the depth in bits
     * 0-23, g of its integers one 16-bit step (d3d/zconv24.h). Everything
     * that reads or writes its depth reads zg */
    DWORD zg;               /* g, 0 = not such a buffer */
    DWORD zlean;            /* its lean in eighths of a 16-bit step (d3d/zbias.h zbias_lean24) */
    DWORD zbound;           /* the interface + 1 of the context whose bind chose its format, which then
                             * stays; 0 = not bound yet */
    DWORD zl_handle;        /* the twin's BO, 0 = none (the CPU cannot lock the buffer) */
    DWORD zl_cpu;
    u64   zl_gpu;
    DWORD zl_pitch;
    BOOL  zl_newer;         /* the twin was written (a writable Lock, a Blt) since the last upload */
    DWORD zl_res_seq;       /* last_seq when the twin was last made equal to the depth */
    DWORD zs_handle;        /* the linear R32 staging buffer the raw copies use (system memory when the
                             * core maps one, else VRAM), 0 = none */
    DWORD zs_cpu;
    u64   zs_gpu;
    DWORD zs_pitch;
    DWORD zs_seq;           /* the staging buffer's last use by the engine */
    BOOL  zl_snap;          /* each staging row's first half holds the 16-bit values the last resolve gave the twin
                             * (the upload copies back only the bands that differ, while last_seq is zl_res_seq) */
    BOOL  zl_sys;           /* the twin is in system memory (else VRAM, which the CPU reads through BAR1) */
    DWORD zv_handle;        /* the R16 the card converts the depth into on a Lock (d3d/zpass.c): block-linear
                             * VRAM, GPU budget, made at the first such Lock; 0 = none */
    u64   zv_gpu;
    DWORD zv_bytes;
    /* a Z buffer's companion at another sample count (d3d/hw.c): bound in
     * place of the buffer when the render target's level differs from
     * the buffer's own; the two never share contents */
    DWORD zc_handle;        /* a 4x/8x Z buffer the application asked for: its compressed GPU-only BO
                             * (`gpu` is its address; `handle` the 4 KiB CPU_MAP stand-in that
                             * gives the surface its fpVidMem); 0 = none */
    DWORD zms_handle;       /* 0 = none */
    u64   zms_gpu;
    DWORD zms_ms, zms_w, zms_h, zms_bytes;
    BOOL  zms_warned;       /* the undefined-contents note was logged for this buffer */
    /* the depth never written yet, the buffer's own (z_undef) and its
     * companion's (zms_undef): the first bind clears it to 1.0, stencil 0
     * (d3d/hw.c d3dhw_bind), as the float depth of stale VRAM can fail
     * every depth test (Max Payne 2's videos, which never clear Z) */
    BOOL  z_undef, zms_undef;
    /* written by the CPU (a writable Lock) or a Blt since a texture
     * upload last read it (d3d/texture.c clears it) */
    BOOL  cpu_written;
    /* a render target the CPU locks (d3d/shadow.c shadow_lock): a copy of
     * the linear surface in system memory that the lock hands out, so
     * that the CPU reads cached memory and not VRAM through BAR1
     * (uncached, about 3 MB/s, docs/hw/2d.md) */
    DWORD st_handle;        /* its BO, 0 = none yet */
    DWORD st_cpu;
    u64   st_gpu;
    DWORD st_locks;         /* locks open on it */
    DWORD st_y0, st_y1;     /* the rows the open locks cover */
    BOOL  st_write;         /* a lock without READONLY: the rows go back at the last Unlock */
    BOOL  st_direct;        /* the open locks' rows come from and go to the shadow, not the memory */
    DWORD tex_slot;         /* a level of texture slot - 1 (d3d/texture.c), 0 = none */
    /* a P8 texture (hal32/design.md 18, "Paletted textures"): its indices
     * in system memory, which the CPU reads at its own speed for the
     * conversion (VRAM through BAR1 is uncached); not in vid_used. The top
     * level keeps the palette SETPALETTE named for it (d3d/pal.c): the
     * DirectDraw local and the handle, and the palette table's entry + 1
     * found for them last */
    BOOL  sys;
    DWORD pal_dd, pal_h, pal_i;
    DWORD depth, slice;     /* a level of a volume texture: its slices and the bytes of one; 0 = not one */
    DWORD fourcc;           /* DXT1-5: rows of 4x4 blocks, pitch = one row of blocks; 0 = RGB */
    DWORD owner, opid;      /* the process instance that made it (hal_process_key) and its pid: the census */
    const void *gbl;        /* the DirectDraw global it was made for: compared, never read (the sweep) */
} SURFREC;

#define WINDOW_HANDLE 0xFFFFFFFFul
SURFREC *surf_of(LPDDRAWI_DDRAWSURFACE_GBL g);
BOOL is_dxt(DWORD fourcc);              /* a DXT1-5 FOURCC (block-compressed); DX8's Q8W8V8U8 / V16U16 are not */
DWORD surf_index_at(DWORD cpu);         /* D7: a record by its CPU address, 1-based, 0: none */
DWORD    vid_total(void);
/* the GPU-only copies' budget (surface.c): vid_gpu_used against it */
struct nv50_info;
void     vid_budget_init(const struct nv50_info *info);
DWORD    vid_gpu_total(void);
void     vid_budget_cap(void);              /* GpuBudgetMB read again (ContextCreate) */
BOOL     vid_gpu_room(DWORD bytes);         /* vid_gpu_used + bytes fits, after dropping textures' copies if short */
DWORD    format_bpp(const DDPIXELFORMAT *pf);
DWORD WINAPI CanCreateSurface32(LPDDHAL_CANCREATESURFACEDATA d);
DWORD WINAPI CreateSurface32(LPDDHAL_CREATESURFACEDATA d);
DWORD WINAPI DestroySurface32(LPDDHAL_DESTROYSURFACEDATA d);
DWORD WINAPI Lock32(LPDDHAL_LOCKDATA d);
DWORD WINAPI Unlock32(LPDDHAL_UNLOCKDATA d);
DWORD WINAPI GetAvailDriverMemory32(LPDDHAL_GETAVAILDRIVERMEMORYDATA d);
extern DWORD vid_used;                   /* the application's surfaces, against vid_total() */
/* item 12: the fault answers of CreateSurfaceEx (the local and what is
 * attached to it) and CreateSurface (the call's list): what the HAL holds
 * of them freed, as the runtime does not destroy a failed creation */
void surf_free_tree_after_fault(LPDDRAWI_DDRAWSURFACE_LCL top);
void surf_free_list_after_fault(LPDDRAWI_DDRAWSURFACE_LCL *l, DWORD n);
void surf_free_one_after_fault(LPDDRAWI_DDRAWSURFACE_LCL s);   /* DestroySurface's */
extern DWORD vid_gpu_used;               /* the HAL's GPU-only copies, against vid_gpu_total() */

/* blt.c: the DirectDraw channel and the 2D engine */
void  chan_init(void);                  /* DriverInit: create or take over the channel */
BOOL  chan_ready(void);
BOOL  chan_unkicked(void);              /* methods written and not handed to the GPU */
DWORD chan_pending_words(void);         /* how many words of them (the lock's loud line; read without the lock) */
/* Forget them (pb_drop_unkicked): their writer, pid, died inside the HAL
 * (End Task), and they may name its memory, which the VxD frees at its
 * Destroy_Process. The cached 2D and 3D state is emitted again. */
void  chan_drop_dead(DWORD pid);
DWORD chan_drop_unkicked(void);         /* the same, quiet; the words dropped (hal_recover, chan_init) */
/* vxd.c, LockOff only (the detector of before the lock): at every entry,
 * if the process that entered last left methods unkicked and is gone,
 * chan_drop_dead */
void  hal_drop_dead_batch(void);
DWORD vol_depth(LPDDRAWI_DDRAWSURFACE_LCL s);   /* surface.c: a volume level's slices, 0 = not a volume */
/* d3d/dp2.c: a DrawPrimitives2's per-call state, forgotten (hal_recover) */
void  d3d_call_forget(void);
struct pb *chan_pb(void);               /* its pushbuffer (also for the 3D engine, d3d/) */
DWORD chan_submit(void);                /* kick with a fence; its sequence, 0 = channel given up */
/* 2D-engine copy of w x h pixels between two surfaces, each pitch-linear
 * (pitch) or block-linear (pitch 0, tile mode tm: Mesa's level tile_mode);
 * same format both sides */
void  blt_copy(u64 dst, DWORD dst_pitch, DWORD dst_tm, u64 src, DWORD src_pitch, DWORD src_tm, DWORD w, DWORD h,
               DWORD fmt);
/* one slice of a block-linear 3D level (tile mode and depth the level's,
 * dst the slice's address, g3d_tex_zslice) from pitch-linear rows */
void  blt_copy_slice(u64 dst, DWORD dst_tm, DWORD depth, u64 src, DWORD src_pitch, DWORD w, DWORD h, DWORD fmt);
/* 2D-engine fill of a pitch-linear w x h surface with 0 (black, index 0
 * at 8 bpp); emits, no kick */
void  blt_black(u64 dst, DWORD pitch, DWORD w, DWORD h, DWORD bpp);
void  blt_fill_tiled(u64 dst, DWORD w, DWORD h, DWORD fmt, DWORD color, const RECT *rects, DWORD n);   /* tile mode 0 */
/* M2MF copy of h rows of w * cpp bytes (pb_nv50_m2mf_rect): the engine
 * for system memory; each side pitch-linear (pitch) or block-linear
 * (pitch 0, tile mode tm) */
void  blt_m2mf(u64 dst, DWORD dst_pitch, DWORD dst_tm, u64 src, DWORD src_pitch, DWORD src_tm, DWORD w, DWORD h, DWORD cpp);
/* rows y0 .. y0 + n - 1 of the same (pb_nv50_m2mf_rows) */
void  blt_m2mf_rows(u64 dst, DWORD dst_pitch, DWORD dst_tm, u64 src, DWORD src_pitch, DWORD src_tm, DWORD w, DWORD h,
                    DWORD y0, DWORD n, DWORD cpp);
/* rows y .. y + h - 1 of a block-linear w x dst_h surface from a
 * pitch-linear w x h source (a texture level in bands) */
void  blt_copy_rows(u64 dst, DWORD dst_tm, DWORD w, DWORD dst_h, DWORD y, u64 src, DWORD src_pitch, DWORD h, DWORD fmt);
/* A scaled 2D-engine blit with its control word (core/msaa.h
 * nv50_ms_blit: the multisample resolve and the replication upload),
 * from (0, 0) of the source to (0, 0) of the destination, each
 * pitch-linear (pitch) or block-linear tile mode 0 (pitch 0); same format
 * both sides (the raw bytes) */
struct nv50_ms_blit;
void  blt_ms(u64 dst, DWORD dst_pitch, u64 src, DWORD src_pitch, DWORD fmt, const struct nv50_ms_blit *b);
BOOL  chan_passed(DWORD seq);           /* has the channel passed fence seq (0 = always) */
void  chan_wait(DWORD seq, int site);   /* wait for it (rule 7: logs and gives up after ~2 s); site: PW_* (prof.h) */
void  wait_gdi(void);                   /* the GDI channel's last fence (nv50.drv's drawing) */
DWORD WINAPI Blt32(LPDDHAL_BLTDATA d);
DWORD WINAPI GetBltStatus32(LPDDHAL_GETBLTSTATUSDATA d);

/* d3d/shadow.c: render target shadows (no-ops for surfaces without one) */
BOOL  shadow_attach(SURFREC *r);        /* give a render target its shadow (at the forced or asked level, T10) */
void  shadow_upload(SURFREC *r);        /* linear -> shadow if the linear side is newer (emits, no kick) */
void  shadow_resolve(SURFREC *r);       /* shadow -> linear if the GPU side is newer (emits, kicks) */
BOOL  shadow_fill(SURFREC *r, const RECT *rects, DWORD n, DWORD color);   /* a colour fill into a back buffer's 1x shadow */
void  zeta_resolve(SURFREC *z);         /* depth -> its linear twin if the depth is newer (emits, kicks) */
void  zeta_upload(SURFREC *z);          /* twin -> depth if the twin is newer (emits, kicks) */
BOOL  shadow_lock(SURFREC *r, LPDDHAL_LOCKDATA d);  /* a render target's Lock through its system-memory copy */
BOOL  shadow_lock_direct(const SURFREC *r, DWORD caps); /* a Lock of it goes to the shadow, past the memory */
BOOL  shadow_unlock(SURFREC *r);        /* its Unlock: written rows back; FALSE: not a lock of shadow_lock's */
void  shadow_free(SURFREC *r);          /* the shadow, the 8x intermediate, a Z buffer's companion and R16 target */
/* a Z buffer's surface at `samples` for a target of w x h: itself or its
 * companion (allocated here); 0 when none can be had (logged) */
u64   shadow_zeta(SURFREC *z, DWORD samples, DWORD w, DWORD h);
/* d3d/hw.c: a surface is going away; the 3D state must not name it */
void  d3dhw_forget(SURFREC *r);
void  d3dhw_fini(void);                 /* the last process detaches: free the 3D buffers */
void  d3dhw_state_lost(void);           /* methods were dropped (chan_drop_dead): emit everything again */
/* d3d/texture.c: the GPU wrote a surface; the next texture bind flushes the texture cache */
void  d3dtex_gpu_written(void);

/* flip.c: flips and vertical blank; vsync and the frame limit (T3) */
#define FW_BLT  0                       /* flip_wait_for's callers, for the flip log's counts */
#define FW_FILL 1
#define FW_LOCK 2
#define FW_SHLOCK 3                     /* a Lock that leaves the memory alone (shadow_lock_direct): not counted */
void  flip_wait_for(DWORD cpu, DWORD what);     /* memory leaving the screen: wait until it has (not with vsync off) */
BOOL  flip_blt_shows(DWORD cpu);        /* vsync "on", and this memory is on show: a frame's Blt onto it waits (below) */
void  flip_blt_wait(void);              /* the GPU's work so far done, the frame limit's time over, the raster in the blank */
void  flip_blt_done(void);              /* that Blt's copy is finished: statistics */
void  flip_poll(void);                  /* hal_enter: a start waiting for the take point (vsync off) */
void  flip_reset(void);                 /* GDI's screen back on display */
void  flip_new_chain(void);             /* log the next chain's first flips */
DWORD WINAPI Flip32(LPDDHAL_FLIPDATA d);
DWORD WINAPI GetFlipStatus32(LPDDHAL_GETFLIPSTATUSDATA d);
DWORD WINAPI WaitForVerticalBlank32(LPDDHAL_WAITFORVERTICALBLANKDATA d);
DWORD WINAPI GetScanLine32(LPDDHAL_GETSCANLINEDATA d);

#endif
