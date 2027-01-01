/* SPDX-License-Identifier: MIT */
/*
 * context.c - Direct3D contexts and DrawPrimitives2 surface handles
 * (hal32/design.md section 10).
 *
 * ContextCreate gets the interface version in dwhContext (5 DX9, 4 DX8,
 * 3 DX7, 2 DX6, 1 DX5, 0 DX3; ref/vmhal9x d3dhal.c, read for the sequence)
 * and returns our context id there. From DX7 on the targets are surface
 * locals whose lpSurfMore->dwSurfaceHandle is the handle DrawPrimitives2
 * names them by; CreateSurfaceEx tells us those handles (fpVidMem 0:
 * the handle goes away). Handles belong to a DirectDraw local object
 * (one per process and DirectDraw object), so the table is keyed by both.
 */
#include "d3d/d3d.h"
#include "d3d/hidx.h"
#include "d3d/hown.h"
#include "slots.h"
#include "shader.h"
#include "msaa.h"
#include "seh.h"                        /* seh_ctx_fault (no hooks: the dispatcher is not used here) */

#define MAX_CTX 32
static D3DCTX ctxs[MAX_CTX];
static DWORD next_id = 1;

/* 3DMark2000's texture tests hold more than 4096 surface handles at once
 * (mip levels count; 2026-11-06: the old 4096 filled up with the leaks
 * fixed). Lookups go through a hash index (hidx.h, since 2026-11-09:
 * the linear scan of before compared 473k entries per frame in
 * 3DMark2001's Car Chase); texture.c also caches them per stage
 * until the table changes (d3d_handle_gen). */
#define MAX_HANDLES 32768               /* a managed texture's level has two: in system memory and in ours */
/* D7: the DX8 runtime describes its system-memory surfaces (vertex and
 * index buffers, the system copies of managed textures, its command
 * buffers) with locals that live only as long as the CreateSurfaceEx
 * call: afterwards the memory holds other things (2026-11-07, a vertex
 * buffer read back with fpVidMem 4 faulted inside d3d8test's draw and
 * hung Windows), and so do its video-memory ones (textures). DX7's locals
 * live as long as the surface. So every surface but a flip chain's is
 * kept as a copy of its local, global and more structures, its attach
 * list rebuilt from the copies of its levels and faces; the memory they
 * describe stays the runtime's (system memory) or ours (video memory,
 * named in the copy's dwReserved1 as surf_of expects). */
#define MAX_ATTACH 8
typedef struct {
    DDRAWI_DDRAWSURFACE_LCL lcl;
    DDRAWI_DDRAWSURFACE_GBL gbl;
    DDRAWI_DDRAWSURFACE_MORE more;
    ATTACHLIST att[MAX_ATTACH];
    DWORD pid;                          /* the process whose heap holds it */
} SURFCOPY;

static struct {
    LPDDRAWI_DIRECTDRAW_LCL ddlcl;
    DWORD handle;
    LPDDRAWI_DDRAWSURFACE_LCL lcl;      /* what lookups get: the runtime's local or our copy */
    LPDDRAWI_DDRAWSURFACE_LCL orig;     /* the runtime's local as CreateSurfaceEx gave it */
    SURFCOPY *copy;
    BOOL flip;                          /* a flip chain member: its handle moves (d3d_surface) */
    DWORD root;                         /* the top surface's handle that brought it in (forget) */
    DWORD pid;                          /* the process whose heap holds `copy` (0: no copy) */
    DWORD rec, mem;                     /* our record of its video memory (1-based, 0: none) and that memory's
                                         * address: what DestroySurface finds it by (hown.h) */
    DWORD key;                          /* the process instance whose CreateSurfaceEx made it: the census */
} handles[MAX_HANDLES];
static struct slots live;               /* handles[] in use: handle not 0 */
static DWORD n_table_full;
/* (ddlcl, handle) -> entry: an entry is linked while its handle is not 0
 * (remember links it, clear_entry unlinks it) */
static struct hidx hix;
static DWORD n_hidx_bad;
SASSERT(MAX_HANDLES == HIDX_SLOTS, hidx_slots);

DWORD d3d_log_budget = 700;

/*
 * PsDebug (d3d.h, hal32/design.md section 28): read at every ContextCreate, so
 * a new value takes effect with the next Direct3D context (programs compiled
 * with another value are other cache entries); hal_reg_dword (nv50hal.c).
 */
DWORD d3d_ps_debug;

void d3d_read_ps_debug(void)
{
    DWORD v = hal_reg_dword("PsDebug");
    if (v != d3d_ps_debug)
        hal_log("PsDebug %lx (was %lx): ps 1.4 output %lu%s%s%s%s%s%s", v, d3d_ps_debug, v & SH_DEBUG_OUT_MASK,
                (v & SH_DEBUG_TEX_UNALIGNED) ? ", texture blocks unaligned" : "",
                (v & SH_DEBUG_TEX_WAIT) ? ", wait after every fetch" : "", (v & SH_DEBUG_TEX_LOD0) ? ", texlod 0" : "",
                (v & D3D_PSDBG_POINT) ? ", point sampling" : "", (v & D3D_PSDBG_CLAMP) ? ", clamp" : "",
                (v & D3D_PSDBG_PTRULES) ? ", D3D point raster rules" : "");
    d3d_ps_debug = v;
}

/*
 * BlendDither 4 (hal32/README.md "Registry switches"): this context's
 * blended draws into a 16-bit target dither as before 0.14.2, the colour
 * alone and not the blend (d3d/dblend.h)
 */
static void read_blend_dither(D3DCTX *c)
{
    c->plain_dither = hal_reg_dword("BlendDither") == 4;
    if (c->plain_dither) hal_log("BlendDither 4: context %lu dithers the colour of a blended draw, not the blend", c->id);
}

DWORD d3d_taa_variant;

void d3d_read_taa_variant(void)
{
    DWORD v = hal_reg_dword("TaaVariant"), w = nv50_taa_sharp_width(v);
    if (v != d3d_taa_variant) {
        if (NV50_TAA_VARIANT_IS_REPLACE(v))
            hal_log("TaaVariant %lx (was %lx): transparency antialiasing replaces the alpha test, the alpha plain", v,
                    d3d_taa_variant);
        else
            hal_log("TaaVariant %lx (was %lx): transparency antialiasing replaces the alpha test, the alpha sharpened, "
                    "width %lu%s%s", v, d3d_taa_variant, w, w == NV50_TAA_SHARP_DERIV ? " (from its derivatives)" : "",
                    NV50_TAA_VARIANT_KIND(v) == NV50_TAA_VARIANT_SHARPEN ? "" : " (the default)");
    }
    d3d_taa_variant = v;
}

D3DCTX *ctx_of_any(ULONG_PTR id)
{
    DWORD i;
    for (i = 0; i < MAX_CTX; i++)
        if (ctxs[i].id && ctxs[i].id == (DWORD)id) return &ctxs[i];
    return NULL;
}

D3DCTX *ctx_of(ULONG_PTR id)
{
    D3DCTX *c = ctx_of_any(id);
    return c && !c->dead ? c : NULL;
}

/* Item 12 (docs/history/plans/seh-plan.md 5.5): the fault handler's leave
 * stage, with the lock still held, for SetRenderTarget, Clear, Clear2,
 * ValidateTextureStageState and DrawPrimitives2 (entries 21-25, whose
 * data begins with dwhContext). A context that faults SEH_CTX_MAX times is
 * dead: otherwise one that faults on every draw costs a dispatch and a log
 * decision per call for as long as the application runs. */
void d3d_ctx_fault(ULONG_PTR id, DWORD entry)
{
    D3DCTX *c = ctx_of(id);
    if (!c) return;
    if (entry == 25) d3d_sb_fault(c);
    if (seh_ctx_fault((u32 *)&c->faults)) {
        c->dead = 1;
        hal_log("FAULT: context %lu (pid %lx) is dead after %lu faults: its entries answer D3DHAL_CONTEXT_BAD without "
                "running until ContextDestroy",
                c->id, c->pid, c->faults);
    }
}

/* ContextDestroy's fault answer (docs/history/plans/seh-plan.md section 4):
 * the slot freed if it is still there, DD_OK (the runtime forgets the context
 * whatever the driver answers; a slot left would be a leak for good) */
static void ctx_free_after_fault(ULONG_PTR id)
{
    D3DCTX *c = ctx_of_any(id);
    if (!c) return;
    d3d_decl_forget(c->id);
    ZeroMemory(c, sizeof *c);
}
#define HAL_FAULT_CTXDESTROY { ctx_free_after_fault(d->dwhContext); HAL_FAULT_RV(ddrval, DD_OK) }

/* ContextDestroyAll's (the same reason: DDHELP calls it once for a process
 * that left DirectDraw without releasing its devices, and never again; a
 * faulted call left the process's slots until a later process got its pid,
 * 2026-11-17): every slot of the pid freed, DD_OK */
static void ctx_free_pid_after_fault(DWORD pid)
{
    DWORD i, n = 0;
    for (i = 0; i < MAX_CTX; i++)
        if (ctxs[i].id && ctxs[i].pid == pid) {
            ctx_free_after_fault(ctxs[i].id);
            n++;
        }
    hal_log("FAULT: ContextDestroyAll's answer: pid %lx, %lu contexts freed", pid, n);
}
#define HAL_FAULT_CTXDESTROYALL { ctx_free_pid_after_fault(d->dwPID); HAL_FAULT_RV(ddrval, DD_OK) }

static void log_surface(const char *what, LPDDRAWI_DDRAWSURFACE_LCL s)
{
    LPDDRAWI_DDRAWSURFACE_GBL g;
    if (!s) { D3D_LOG("  %s: none", what); return; }
    g = s->lpGbl;
    D3D_LOG("  %s: handle %lu, caps %08lx/%08lx, %lux%lu, fpVidMem %08lx, pitch %ld, pf flags %08lx bits %lu", what,
            s->lpSurfMore ? s->lpSurfMore->dwSurfaceHandle : 0, s->ddsCaps.dwCaps,
            s->lpSurfMore ? s->lpSurfMore->ddsCapsEx.dwCaps2 : 0, (DWORD)g->wWidth, (DWORD)g->wHeight,
            (DWORD)g->fpVidMem, g->lPitch, (s->dwFlags & DDRAWISURF_HASPIXELFORMAT) ? g->ddpfSurface.dwFlags : 0,
            (s->dwFlags & DDRAWISURF_HASPIXELFORMAT) ? g->ddpfSurface.dwRGBBitCount : 0);
}

static DWORD ContextCreate32_body(LPD3DHAL_CONTEXTCREATEDATA d);
HAL_ENTRY(, ContextCreate32, LPD3DHAL_CONTEXTCREATEDATA, "ContextCreate", 18, HAL_FAULT_D3D)
static DWORD ContextCreate32_in(LPD3DHAL_CONTEXTCREATEDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("ContextCreate", save);
    r = ContextCreate32_body(d);
    hal_leave(save);
    return r;
}

static DWORD ContextCreate32_body(LPD3DHAL_CONTEXTCREATEDATA d)
{
    DWORD i, dxif = (DWORD)d->dwhContext;
    LPDDRAWI_DDRAWSURFACE_LCL rt, z;
    if (d3d_log_budget < 300) d3d_log_budget = 300;    /* each context gets its first calls logged */
    /* logged before anything is dereferenced: a DX5/6 application's
     * pointers (interface 1/2) are interface objects, DX7+ locals */
    hal_log("ContextCreate: enter: interface %lu, dd %08lx, target %08lx, z %08lx, pid %lx", dxif, (DWORD)d->lpDDLcl,
            (DWORD)d->lpDDS, (DWORD)d->lpDDSZ, GetCurrentProcessId());
    for (i = 0; i < MAX_CTX && ctxs[i].id; i++)
        ;
    if (i == MAX_CTX) {
        hal_log("ContextCreate: out of contexts");
        d->ddrval = D3DHAL_OUTOFCONTEXTS;
        return DDHAL_DRIVER_HANDLED;
    }
    /* The runtime fills the DX7 form of the structure (the DirectDraw local,
     * surface locals) for a DrawPrimitives2 driver whatever the
     * application's interface: dwhContext is the application's version,
     * not the structure's. Motorhead (interface 1, DX5) got its target read
     * as an interface object here until 2026-11-10: the local's lpGbl taken
     * for lpLcl, the global's reference count (3) for lpSurfMore, and the
     * game died in the dereference with DirectDraw's lock held, which froze
     * the desktop (docs/history/hardware-2026-12-13.md 2026-11-10). */
    rt = d->lpDDSLcl;
    z = d->lpDDSZLcl;
    ZeroMemory(&ctxs[i], sizeof ctxs[i]);
    ctxs[i].id = next_id++;
    if (!next_id) next_id = 1;
    ctxs[i].pid = GetCurrentProcessId();
    ctxs[i].key = hal_process_key();
    ctxs[i].dxif = dxif;
    ctxs[i].ddlcl = d->lpDDLcl;
    ctxs[i].rt_handle = rt && rt->lpSurfMore ? rt->lpSurfMore->dwSurfaceHandle : 0;
    ctxs[i].z_handle = z && z->lpSurfMore ? z->lpSurfMore->dwSurfaceHandle : 0;
    /* the DX8 runtime's locals may not outlive the call: the handle
     * table's copy where there is one (2026-11-07 review) */
    ctxs[i].rt = ctxs[i].rt_handle && ctxs[i].ddlcl && d3d_surface(ctxs[i].ddlcl, ctxs[i].rt_handle)
                     ? d3d_surface(ctxs[i].ddlcl, ctxs[i].rt_handle) : rt;
    ctxs[i].z = ctxs[i].z_handle && ctxs[i].ddlcl && d3d_surface(ctxs[i].ddlcl, ctxs[i].z_handle)
                    ? d3d_surface(ctxs[i].ddlcl, ctxs[i].z_handle) : z;
    d3d_ctx_init(&ctxs[i]);
    hal_settings(TRUE);                 /* the driver's settings as they are now (logged when new) */
    read_blend_dither(&ctxs[i]);
    d3d_read_ps_debug();
    d3d_read_taa_variant();
    hal_lock_settings();                /* LockHoldMs and the other lock switches (vxd.c) */
    prof_enable(hal_reg_dword("Profile"));  /* the HAL's profile (prof.h), read like PsDebug */
    vid_budget_cap();                   /* GpuBudgetMB, a test switch (surface.c) */
    prof_context(ctxs[i].id, TRUE);
    hal_log("ContextCreate: context %lu, interface %lu, pid %lx, dd local %08lx", ctxs[i].id, dxif, ctxs[i].pid,
            (DWORD)ctxs[i].ddlcl);
    if (dxif < 3)                       /* hal32/design.md "Pre-DX7 contexts" */
        hal_log("ContextCreate: interface %lu is pre-DX7: TEXTUREHANDLE, TEXTUREMAPBLEND and the DX5 filter, address, "
                "border, LOD bias and anisotropy states go to stage 0 (legacy.c)", dxif);
    log_surface("target", rt);
    log_surface("z", z);
    d->dwhContext = ctxs[i].id;
    d->ddrval = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD ContextDestroy32_body(LPD3DHAL_CONTEXTDESTROYDATA d);
HAL_ENTRY(, ContextDestroy32, LPD3DHAL_CONTEXTDESTROYDATA, "ContextDestroy", 19, HAL_FAULT_CTXDESTROY)
static DWORD ContextDestroy32_in(LPD3DHAL_CONTEXTDESTROYDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("ContextDestroy", save);
    r = ContextDestroy32_body(d);
    hal_leave(save);
    return r;
}

static DWORD ContextDestroy32_body(LPD3DHAL_CONTEXTDESTROYDATA d)
{
    D3DCTX *c = ctx_of_any(d->dwhContext);  /* a dead one too */
    if (!c) {
        d->ddrval = D3DHAL_CONTEXT_BAD;
        return DDHAL_DRIVER_HANDLED;
    }
    hal_log("ContextDestroy: context %lu after %lu DrawPrimitives2 calls, %lu draw tokens, %lu draws with fog%s", c->id,
            c->dp2_calls, c->draws, c->fog_draws, c->dead ? " (dead after its faults)" : "");
    {
        DWORD i, used = 0, roots = 0, hmax = 0;
        for (i = 0; i < live.top; i++)
            if (handles[i].handle) {
                used++;
                if (handles[i].root) roots++;
                if (handles[i].handle > hmax) hmax = handles[i].handle;
            }
        hal_log("  handle table: %lu of %u used (%lu attached), highest handle %lu", used, MAX_HANDLES, roots, hmax);
    }
    {
        DWORD i;
        for (i = 0; i < 128; i++)
            if (c->tokens[i]) hal_log("  token %lu: %lu", i, c->tokens[i]);
    }
    d3dpal_report(c);                   /* its P8 textures' conversions */
    prof_context(c->id, FALSE);         /* the profile's summary of the context */
    hal_lock_report("ContextDestroy");
    d3d_decl_forget(c->id);
    ZeroMemory(c, sizeof *c);
    d->ddrval = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD ContextDestroyAll32_body(LPD3DHAL_CONTEXTDESTROYALLDATA d);
HAL_ENTRY(, ContextDestroyAll32, LPD3DHAL_CONTEXTDESTROYALLDATA, "ContextDestroyAll", 20, HAL_FAULT_CTXDESTROYALL)
static DWORD ContextDestroyAll32_in(LPD3DHAL_CONTEXTDESTROYALLDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("ContextDestroyAll", save);
    r = ContextDestroyAll32_body(d);
    hal_leave(save);
    return r;
}

static DWORD ContextDestroyAll32_body(LPD3DHAL_CONTEXTDESTROYALLDATA d)
{
    DWORD i, n = 0;
    for (i = 0; i < MAX_CTX; i++)
        if (ctxs[i].id && ctxs[i].pid == d->dwPID) {
            d3d_decl_forget(ctxs[i].id);
            ZeroMemory(&ctxs[i], sizeof ctxs[i]);
            n++;
        }
    hal_log("ContextDestroyAll: pid %lx, %lu contexts", d->dwPID, n);
    d->ddrval = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

/* The census (hal.h): the contexts of key with their declarations,
 * shaders and state blocks, and the surface handles its CreateSurfaceEx
 * calls made, added to r */
void d3d_recs(DWORD key, struct hal_recs *r)
{
    DWORD i;
    for (i = 0; i < MAX_CTX; i++)
        if (ctxs[i].id && ctxs[i].key == key) {
            r->ctxs++;
            d3d_decl_count(ctxs[i].id, &r->decls, &r->sbs);
            r->shaders += d3dsh_count(ctxs[i].id);
        }
    for (i = 0; i < live.top; i++)
        if (handles[i].handle && handles[i].key == key) r->handles++;
}

/* ----------------------------------------------------- surface handles */

DWORD d3d_handle_gen = 1;
static void clear_entry(DWORD i);

/* The sweep (hal.h): the contexts of key go as ContextDestroyAll's go,
 * and the surface handles of its CreateSurfaceEx calls as
 * DestroyDDLocal's (their copies went with the process's heap: only
 * pointers are dropped, clear_entry frees a copy only in its own
 * process). r gets what was freed. */
void d3d_sweep(DWORD key, struct hal_recs *r)
{
    DWORD i, n = 0;
    for (i = 0; i < MAX_CTX; i++)
        if (ctxs[i].id && ctxs[i].key == key) {
            r->ctxs++;
            d3d_decl_count(ctxs[i].id, &r->decls, &r->sbs);
            r->shaders += d3dsh_count(ctxs[i].id);
            d3d_decl_forget(ctxs[i].id);
            ZeroMemory(&ctxs[i], sizeof ctxs[i]);
        }
    for (i = 0; i < live.top; i++)
        if (handles[i].handle && handles[i].key == key) {
            clear_entry(i);
            n++;
        }
    r->handles += n;
    if (n && !++d3d_handle_gen) d3d_handle_gen = 1;
    d3dpal_forget(NULL, key);           /* its palettes (pal.c) */
}

/* The copy lives in the heap of the process that made it, at an address
 * that means nothing in any other process: this table is in the DLL's
 * shared section, but DDHELP (cleaning up after an application that
 * exited) and other processes call in too. Only the owning process may
 * read or free a copy; everyone else compares the pointer at most.
 * (2026-11-09: DDHELP faulted in clear_entry reading c->pid of
 * 3DMark2000's copy after the benchmark.) */
static BOOL copy_here(DWORD i)
{
    return handles[i].copy && handles[i].pid == GetCurrentProcessId();
}

/* an entry goes: no context may keep its copy, and the copy goes too if
 * this process's heap holds it (another process's heap is not ours to
 * free; Windows frees it with the process) */
static void clear_entry(DWORD i)
{
    SURFCOPY *c = handles[i].copy;
    BOOL own = copy_here(i);
    DWORD j, k;
    if (c && own && handles[i].root) {
        /* a level, face or attached surface: its parent's copy must not
         * link to it any more (texture.c walks those lists; 2026-11-07
         * review). The parent is one of the same family. */
        for (j = 0; j < live.top; j++) {
            SURFCOPY *p = copy_here(j) ? handles[j].copy : NULL;
            if (!p || j == i || handles[j].ddlcl != handles[i].ddlcl ||
                (handles[j].handle != handles[i].root && handles[j].root != handles[i].root))
                continue;
            for (k = 0; k < MAX_ATTACH; k++)
                if (p->att[k].lpAttached == &c->lcl) p->att[k].lpAttached = NULL;
        }
    }
    if (c) {
        /* only the contexts of the copy's process can hold it: another
         * process's copy may have the same address in its own heap
         * (hown.h) */
        for (j = 0; j < MAX_CTX; j++) {
            if (!ctxs[j].id || !hown_local_here(TRUE, handles[i].pid, ctxs[j].pid)) continue;
            if (ctxs[j].rt == &c->lcl) ctxs[j].rt = NULL;
            if (ctxs[j].z == &c->lcl) ctxs[j].z = NULL;
            for (k = 0; k < FF_MAX_STAGES; k++)
                if (ctxs[j].tex_lcl[k] == &c->lcl) ctxs[j].tex_lcl[k] = NULL;
        }
        if (own) HeapFree(GetProcessHeap(), 0, c);
    }
    if (handles[i].handle && !hidx_remove(&hix, i, (DWORD)handles[i].ddlcl, handles[i].handle) && n_hidx_bad++ < 8)
        hal_log("handle %lu (entry %lu): not in the hash index", handles[i].handle, i);
    ZeroMemory(&handles[i], sizeof handles[i]);
    slots_freed(&live, i);
    while (live.top && !handles[live.top - 1].handle) live.top--;
}

/* The table entry for a handle, or MAX_HANDLES; reads no surface local:
 * an entry can name a local that is gone (a release announces the top
 * surface only, and a handle may come back for a new surface before its
 * CreateSurfaceEx). */
static DWORD entry(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD handle)
{
    DWORD i, steps = 0;
    for (i = hidx_first(&hix, (DWORD)ddlcl, handle); i != HIDX_END; i = hidx_next(&hix, i)) {
        steps++;
        if (handles[i].handle == handle && handles[i].ddlcl == ddlcl) break;
    }
    if (i == HIDX_END) i = MAX_HANDLES;
    PROF_COUNT(PK_LOOKUP, 1);
    PROF_COUNT(PK_LOOKSTEP, steps);
    return i;
}

/* The surface local that holds `handle` now. Flip moves the handles of a
 * chain's surfaces along with their memory (traced 2026-11-03: after each
 * flip the back buffer's local carried the other handle), so a chain
 * member's handle may sit in another member's local by now, reached
 * through the attach lists. Only flip chain members are looked into, and
 * only from the registered member on: reading a local that is gone
 * faulted inside the runtime's locks and stopped d3dtest (2026-11-03). */
static LPDDRAWI_DDRAWSURFACE_LCL d3d_surface_(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD handle, BOOL *ours);
LPDDRAWI_DDRAWSURFACE_LCL d3d_surface(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD handle)
{
    LPDDRAWI_DDRAWSURFACE_LCL s;
    BOOL ours;
    PROF_PUSH(PC_LOOKUP);
    s = d3d_surface_(ddlcl, handle, &ours);
    PROF_POP(PC_LOOKUP);
    return s;
}

/* the same; *ours: the local is this process's copy (SURFCOPY), which
 * lives as long as its entry, so the caller need not probe it */
LPDDRAWI_DDRAWSURFACE_LCL d3d_surface_ours(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD handle, BOOL *ours)
{
    LPDDRAWI_DDRAWSURFACE_LCL s;
    PROF_PUSH(PC_LOOKUP);
    s = d3d_surface_(ddlcl, handle, ours);
    PROF_POP(PC_LOOKUP);
    return s;
}

/* the runtime's own local of a handle as CreateSurfaceEx gave it (not
 * our copy): only for pre-DX8 contexts, whose locals live as long as the
 * surface (above); DirectDraw keeps what changes later in it, such as a
 * colour key set by SetColorKey (texture.c d3dtex_ckey). NULL: no entry. */
LPDDRAWI_DDRAWSURFACE_LCL d3d_surface_orig(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD handle)
{
    DWORD i = entry(ddlcl, handle);
    return i == MAX_HANDLES ? NULL : handles[i].orig;
}

static LPDDRAWI_DDRAWSURFACE_LCL d3d_surface_(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD handle, BOOL *ours)
{
    LPDDRAWI_DDRAWSURFACE_LCL seen[16], s;
    LPATTACHLIST a;
    DWORD i, n = 0, next = 0;
    *ours = FALSE;
    if ((i = entry(ddlcl, handle)) == MAX_HANDLES) return NULL;
    /* a copy in another process's heap: the entry of a process that went
     * without DestroyDDLocal, under a DirectDraw local whose address this
     * process's got; nothing of it can be read here */
    if (!hown_local_here(handles[i].copy != NULL, handles[i].pid, GetCurrentProcessId())) return NULL;
    s = handles[i].lcl;
    if (s && copy_here(i) && s == &handles[i].copy->lcl)
        *ours = TRUE;
    if (!handles[i].flip || !s || !s->lpSurfMore || s->lpSurfMore->dwSurfaceHandle == handle) return s;
    *ours = FALSE;
    seen[n++] = s;
    while (next < n) {
        for (a = seen[next++]->lpAttachList; a; a = a->lpLink) {
            LPDDRAWI_DDRAWSURFACE_LCL t = a->lpAttached;
            if (!t) continue;
            for (i = 0; i < n && seen[i] != t; i++)
                ;
            if (i < n) continue;
            if (t->lpSurfMore && t->lpSurfMore->dwSurfaceHandle == handle) return t;
            if (n == sizeof seen / sizeof seen[0]) return s;
            seen[n++] = t;
        }
    }
    return s;
}

/* A release names the top surface only, so the handles of its mip levels,
 * faces and back buffers go with it (their root). Video-memory surfaces
 * get no release at all: d3d_surface_destroyed. Until 2026-11-06 neither
 * was done and 3DMark2000's textures filled the table halfway through
 * the benchmark ("handle table full" 698 times). */
static void forget(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD handle)
{
    DWORD i;
    for (i = 0; i < live.top; i++)
        if ((handles[i].handle == handle || handles[i].root == handle) && handles[i].ddlcl == ddlcl)
            clear_entry(i);
    if (!++d3d_handle_gen) d3d_handle_gen = 1;
}

/* DestroySurface of one of our surfaces: video-memory surfaces get no
 * releasing CreateSurfaceEx (only system-memory ones do, 2026-11-06:
 * 3DMark2000's textures still filled the table after `forget` took the
 * attached handles along), so their entries go here, with whatever they
 * brought in: found by our record of the memory and its address, which
 * the entry keeps itself (any process may be the one that destroys,
 * DDHELP too); only an entry without a copy (a flip chain member) by its
 * local. Never a copied entry by its local: the DX8 runtime's
 * CreateSurfaceEx locals are gone after the call and their addresses come
 * back as other surfaces' locals, in other processes too (hown.h,
 * 2026-11-14). */
void d3d_surface_destroyed(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    DWORD i, j, k, rec = surf_of(s->lpGbl) ? (DWORD)s->lpGbl->dwReserved1 : 0;
    for (i = 0; i < live.top; i++) {
        if (!handles[i].handle) continue;
        if (!hown_destroyed(handles[i].copy != NULL, (DWORD)handles[i].orig, handles[i].rec, handles[i].mem, (DWORD)s, rec,
                            (DWORD)s->lpGbl->fpVidMem))
            continue;
        {
            /* a flip chain goes as a whole (surface.c chain_free) whichever
             * member DestroySurface names: drop the family from its top */
            DWORD h = handles[i].flip && handles[i].root ? handles[i].root : handles[i].handle;
            LPDDRAWI_DIRECTDRAW_LCL dl = handles[i].ddlcl;
            clear_entry(i);
            for (j = 0; j < live.top; j++)
                if ((handles[j].root == h || handles[j].handle == h) && handles[j].ddlcl == dl)
                    clear_entry(j);
        }
    }
    /* contexts must not keep the local: a later draw would read freed memory */
    for (i = 0; i < MAX_CTX; i++) {
        if (ctxs[i].rt == s) ctxs[i].rt = NULL;
        if (ctxs[i].z == s) ctxs[i].z = NULL;
        for (k = 0; k < FF_MAX_STAGES; k++)
            if (ctxs[i].tex_lcl[k] == s) ctxs[i].tex_lcl[k] = NULL;
    }
    if (!++d3d_handle_gen) d3d_handle_gen = 1;
}

/* the entry for s (and what hangs off it); returns what lookups of its
 * handle get, for the parent's copy to link to */
static LPDDRAWI_DDRAWSURFACE_LCL remember(LPDDRAWI_DIRECTDRAW_LCL ddlcl, LPDDRAWI_DDRAWSURFACE_LCL s, DWORD root,
                                          DWORD depth)
{
    DWORD i, h = s->lpSurfMore ? s->lpSurfMore->dwSurfaceHandle : 0, freei, n = 0, vid = 0;
    LPATTACHLIST a;
    SURFCOPY *c = NULL;
    if (!h || depth > 16) return NULL;
    if ((freei = entry(ddlcl, h)) == MAX_HANDLES) {
        for (freei = live.low; freei < live.top && handles[freei].handle; freei++)
            ;
        live.low = freei;
    }
    if (freei == MAX_HANDLES) {
        if (!n_table_full++ || !(n_table_full & 1023)) {
            DWORD used = 0, roots = 0, flips = 0, hmax = 0;
            for (i = 0; i < live.top; i++) {
                if (!handles[i].handle) continue;
                used++;
                if (handles[i].root) roots++;
                if (handles[i].flip) flips++;
                if (handles[i].handle > hmax) hmax = handles[i].handle;
            }
            hal_log("CreateSurfaceEx: handle table full (%lu times): %lu used, %lu attached, %lu flip, highest handle %lu, now %lu",
                    n_table_full, used, roots, flips, hmax, h);
        }
        return NULL;
    }
    if (!depth) root = h;
    if (handles[freei].handle == h && handles[freei].orig == s && !handles[freei].copy) {   /* the same again */
        if (!depth) handles[freei].root = 0;                            /* a top surface of its own now */
        return handles[freei].lcl;
    }
    if (handles[freei].handle) clear_entry(freei);
    /* every surface but a flip chain's is kept as a copy (above): video
     * memory names our record in it, found by address if the global is
     * not one CreateSurface saw (2026-11-07: d3d8test's managed texture
     * read through the runtime's local after the call was "not a surface
     * of ours" and drew white). Flip chains move their memory and handles
     * between real locals (d3d_surface). */
    if (!(s->ddsCaps.dwCaps & DDSCAPS_SYSTEMMEMORY))
        vid = surf_of(s->lpGbl) ? (DWORD)s->lpGbl->dwReserved1 : surf_index_at((DWORD)s->lpGbl->fpVidMem);
    if (!(s->ddsCaps.dwCaps & DDSCAPS_FLIP) &&
        (c = (SURFCOPY *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *c)) != NULL) {
        /* field by field, only what the HAL reads: the DX8 runtime's
         * structures are shorter than DirectDraw's own, and copying them
         * whole read past their end; where that was a page end in the
         * shared arena, Windows hung in a page-fault loop (2026-11-07,
         * CR2 0x90cb5000 during 3DMark2001's fill-rate test) */
        c->lcl.ddsCaps = s->ddsCaps;
        c->lcl.dwFlags = s->dwFlags;
        c->lcl.ddckCKSrcBlt = s->ddckCKSrcBlt;     /* as it was then; pre-DX8 keys are read live (d3d_surface_orig) */
        c->gbl.fpVidMem = s->lpGbl->fpVidMem;
        c->gbl.lPitch = s->lpGbl->lPitch;         /* dwLinearSize for buffers: the same DWORD */
        if (vol_depth(s)) c->gbl.lSlicePitch = s->lpGbl->lSlicePitch;     /* a union: only then it is one */
        c->gbl.wWidth = s->lpGbl->wWidth;
        c->gbl.wHeight = s->lpGbl->wHeight;
        if (s->dwFlags & DDRAWISURF_HASPIXELFORMAT) c->gbl.ddpfSurface = s->lpGbl->ddpfSurface;
        if (s->lpSurfMore) {
            c->more.dwSize = sizeof c->more;
            c->more.dwMipMapCount = s->lpSurfMore->dwMipMapCount;
            c->more.ddsCapsEx = s->lpSurfMore->ddsCapsEx;
            c->more.dwSurfaceHandle = s->lpSurfMore->dwSurfaceHandle;
        }
        c->lcl.lpGbl = &c->gbl;
        c->lcl.lpSurfMore = s->lpSurfMore ? &c->more : NULL;
        if (vid) c->gbl.dwReserved1 = vid;
        c->pid = GetCurrentProcessId();
    }
    handles[freei].ddlcl = ddlcl;
    handles[freei].handle = h;
    hidx_insert(&hix, freei, (DWORD)ddlcl, h);  /* the entry was free or cleared (unlinked) above */
    slots_took(&live, freei);
    handles[freei].orig = s;
    handles[freei].copy = c;
    handles[freei].pid = c ? GetCurrentProcessId() : 0;
    handles[freei].key = hal_process_key();
    handles[freei].rec = vid;
    handles[freei].mem = vid ? (DWORD)s->lpGbl->fpVidMem : 0;
    handles[freei].lcl = c ? &c->lcl : s;
    handles[freei].flip = (s->ddsCaps.dwCaps & DDSCAPS_FLIP) != 0;
    handles[freei].root = depth ? root : 0;
    if (!++d3d_handle_gen) d3d_handle_gen = 1;
    log_surface(depth ? "  attached" : "CreateSurfaceEx", s);
    /* mip levels, cube faces and a flip chain's back buffers hang off
     * the top surface, each with its own handle; the runtime calls
     * CreateSurfaceEx for the top only. (Until 2026-11-03 only mip levels
     * and faces were walked: a full-screen back buffer had no handle here,
     * and EnvCube's SETRENDERTARGET back to it went nowhere.) A flip
     * chain's list leads back to the front: the check above ends it. */
    for (a = s->lpAttachList; a; a = a->lpLink)
        if (a->lpAttached && a->lpAttached != s) {
            LPDDRAWI_DDRAWSURFACE_LCL t = remember(ddlcl, a->lpAttached, root, depth + 1);
            if (c && t && n < MAX_ATTACH) {
                c->att[n].dwFlags = a->dwFlags;
                c->att[n].lpAttached = t;
                if (n) c->att[n - 1].lpLink = &c->att[n];
                n++;
            }
        }
    if (c && n) c->lcl.lpAttachList = &c->att[0];
    /* contexts drawing into this handle follow the new copy (clear_entry
     * took them off the old one; only SETRENDERTARGET sets them again) */
    for (i = 0; i < MAX_CTX; i++) {
        if (!ctxs[i].id || ctxs[i].ddlcl != ddlcl) continue;
        if (ctxs[i].rt_handle == h && (!ctxs[i].rt || ctxs[i].rt == s)) ctxs[i].rt = handles[freei].lcl;
        if (ctxs[i].z_handle == h && (!ctxs[i].z || ctxs[i].z == s)) ctxs[i].z = handles[freei].lcl;
    }
    return handles[freei].lcl;
}

static DWORD CreateSurfaceEx32_body(LPDDHAL_CREATESURFACEEXDATA d);
HAL_ENTRY(, CreateSurfaceEx32, LPDDHAL_CREATESURFACEEXDATA, "CreateSurfaceEx", 15,
          { d->ddRVal = DDERR_GENERIC; hal_fault_hr = DDERR_GENERIC; surf_free_tree_after_fault(d->lpDDSLcl);
            return DDHAL_DRIVER_HANDLED; })
static DWORD CreateSurfaceEx32_in(LPDDHAL_CREATESURFACEEXDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("CreateSurfaceEx", save);
    hal_hold(save);                     /* LockHoldMs (the lock's tests) */
    r = CreateSurfaceEx32_body(d);
    if (hal_lock_test_abandon()) return r;      /* LockTest: leaves as a fault the runtime caught would */
    hal_leave(save);
    return r;
}

static DWORD CreateSurfaceEx32_body(LPDDHAL_CREATESURFACEEXDATA d)
{
    LPDDRAWI_DDRAWSURFACE_LCL s = d->lpDDSLcl;
    if (!s) {
        d->ddRVal = DD_OK;
        return DDHAL_DRIVER_HANDLED;
    }
    if (!s->lpGbl->fpVidMem) {          /* the handle goes away */
        D3D_LOG("CreateSurfaceEx: handle %lu released", s->lpSurfMore ? s->lpSurfMore->dwSurfaceHandle : 0);
        if (s->lpSurfMore && s->lpSurfMore->dwSurfaceHandle)        /* 0 would match every top entry */
            forget(d->lpDDLcl, s->lpSurfMore->dwSurfaceHandle);
    } else {
        if (s->lpSurfMore && entry(d->lpDDLcl, s->lpSurfMore->dwSurfaceHandle) == MAX_HANDLES)
            D3D_LOG("CreateSurfaceEx: handle %lu for dd local %08lx", s->lpSurfMore->dwSurfaceHandle, (DWORD)d->lpDDLcl);
        remember(d->lpDDLcl, s, 0, 0);
    }
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD GetDriverState32_body(LPDDHAL_GETDRIVERSTATEDATA d);
HAL_ENTRY(, GetDriverState32, LPDDHAL_GETDRIVERSTATEDATA, "GetDriverState", 16, HAL_FAULT_DD)
static DWORD GetDriverState32_in(LPDDHAL_GETDRIVERSTATEDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("GetDriverState", save);
    r = GetDriverState32_body(d);
    hal_leave(save);
    return r;
}

static DWORD GetDriverState32_body(LPDDHAL_GETDRIVERSTATEDATA d)
{
    D3D_LOG("GetDriverState: flags %08lx, context %lu, %lu bytes", d->dwFlags, (DWORD)d->dwhContext, d->dwLength);
    d->ddRVal = DDERR_UNSUPPORTED;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD DestroyDDLocal32_body(LPDDHAL_DESTROYDDLOCALDATA d);
HAL_ENTRY(, DestroyDDLocal32, LPDDHAL_DESTROYDDLOCALDATA, "DestroyDDLocal", 17, HAL_FAULT_DD)
static DWORD DestroyDDLocal32_in(LPDDHAL_DESTROYDDLOCALDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("DestroyDDLocal", save);
    r = DestroyDDLocal32_body(d);
    hal_leave(save);
    return r;
}

static DWORD DestroyDDLocal32_body(LPDDHAL_DESTROYDDLOCALDATA d)
{
    DWORD i, n = 0;
    for (i = 0; i < live.top; i++)
        if (handles[i].handle && handles[i].ddlcl == d->pDDLcl) {
            clear_entry(i);
            n++;
        }
    if (!++d3d_handle_gen) d3d_handle_gen = 1;
    hal_log("DestroyDDLocal: dd local %08lx, %lu handles", (DWORD)d->pDDLcl, n);
    d3dpal_forget(d->pDDLcl, 0);        /* its palettes (pal.c) */
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}
