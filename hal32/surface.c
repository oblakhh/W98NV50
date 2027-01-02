/* SPDX-License-Identifier: MIT */
/*
 * surface.c - nv50hal.dll's video memory: CreateSurface, DestroySurface,
 * Lock, GetAvailDriverMemory (hal32/design.md section 5).
 *
 * Each offscreen surface is a VRAM buffer object of nv50core.vxd
 * (BO_ALLOC: pitch-linear, mapped for the CPU through BAR1), its fpVidMem
 * the BAR1 address. DDRAWI_DDRAWSURFACE_GBL.dwReserved1 = index + 1 into
 * surfs[], which also keeps the GPU address and the last fence of the
 * DirectDraw channel that used the surface. The primary stays DirectDraw's
 * (vmiData.fpPrimary).
 */
#include "hal.h"
#include "d3d/d3d.h"
#include "d3d/volume.h"
#include "msaa.h"
#include "slots.h"
#include "d3d/hidx.h"
#include "hw/nv50_defs.h"

#define MAX_SURFACES HAL_MAX_SURFACES
static SURFREC surfs[MAX_SURFACES];
static struct slots live;               /* surfs[] in use: handle not 0 */
static struct hidx by_cpu;              /* surfs[] by cpu (owner 0): linked while the record is in use */
SASSERT(MAX_SURFACES <= HIDX_SLOTS, surfs_hidx);

/* the slot for a new record, MAX_SURFACES: none */
static DWORD rec_find(void)
{
    DWORD i;
    for (i = live.low; i < live.top && surfs[i].handle; i++)
        ;
    live.low = i;
    return i;
}

/* record i is in use (its handle set), its memory is at cpu */
static void rec_took(DWORD i, DWORD cpu)
{
    surfs[i].cpu = cpu;
    hidx_insert(&by_cpu, i, 0, cpu);
    slots_took(&live, i);
}

static void rec_clear(SURFREC *r)
{
    DWORD i = (DWORD)(r - surfs);
    hidx_remove(&by_cpu, i, 0, r->cpu);
    ZeroMemory(r, sizeof *r);
    slots_freed(&live, i);
    while (live.top && !surfs[live.top - 1].handle) live.top--;
}

/* Two budgets (2026-11-10, hal32/design.md section 5, "Two budgets";
 * docs/architecture.md: Windows sees at most the capped total, the GPU's own
 * copies use the VRAM beyond it):
 *
 *   vid_used / vid_total()          what the application asked for: its
 *       surfaces (a compressed Z buffer's GPU-only BO and its 4 KiB
 *       stand-in, the surface's own size, as before). GetAvailDriverMemory
 *       and DDCAPS report vid_total() less vid_used; CreateSurface refuses
 *       what does not fit, in the line CreateSurface32 logs.
 *   vid_gpu_used / vid_gpu_total()  the HAL's GPU-only copies: textures'
 *       block-linear copies (d3d/texture.c), render-target shadows at
 *       every level with the 8x intermediates and the Z companions
 *       (d3d/shadow.c), the 3D context's buffers (d3d/hw.c); checked with
 *       vid_gpu_room() against the core's VRAM heap beyond the window and
 *       the Windows-facing budget (vid_budget_init). Each refusal is one
 *       log line where it happens. */
DWORD vid_used;
DWORD vid_gpu_used;
static DWORD gpu_budget, gpu_heap;      /* the budget, and what it is without GpuBudgetMB */

/* What DirectDraw may count as video memory: the Windows-facing VRAM total
 * (capped, docs/architecture.md) less the window the primary lives in. */
DWORD vid_total(void)
{
    return blk->vramSize > blk->fbWindow ? blk->vramSize - blk->fbWindow : 0;
}

/* The core's VRAM heap (core/bo.c nv50_vram_init): the usable VRAM (less
 * the VBIOS's head and tail) from the end of the BAR1 identity window,
 * less the instance-memory carve-out (core/instmem.c: VRAM / 16 within
 * 8..16 MB, NV50_INSTMEM_MAX: BAR3's upper half is the VBE alias of VRAM 0
 * since 2026-11-15) and a margin for the core's and nv50.drv's own buffers
 * (channels, pushbuffers, the GDI channel's surfaces); of that, what
 * the Windows-facing budget does not hold is the GPU copies' budget. On
 * the 1 GB GTS 250 about 700 MB. From GET_INFO at chan_init. */
#define GPU_MARGIN (32ul << 20)
void vid_budget_init(const struct nv50_info *info)
{
    u64 heap = info->vram_usable, ident = info->fb_gpu_size ? info->fb_gpu_size : (16ul << 20);
    u64 im = info->vram_size / 16, take;
    if (im < (8ul << 20)) im = 8ul << 20;
    if (im > (16ul << 20)) im = 16ul << 20;
    take = ident + im + GPU_MARGIN + vid_total();
    heap = heap > take ? heap - take : 0;
    if (heap > 0xFFFFFFFFull) heap = 0xFFFFFFFFull;
    if ((DWORD)heap != gpu_heap)
        hal_log("VRAM budgets: %lu MB for Windows' surfaces, %lu MB for the GPU's own copies (heap of %lu MB usable, "
                "window %lu MB, instance memory %lu MB, margin %lu MB)", vid_total() >> 20, (DWORD)(heap >> 20),
                (DWORD)(info->vram_usable >> 20), (DWORD)(ident >> 20), (DWORD)(im >> 20), GPU_MARGIN >> 20);
    gpu_heap = (DWORD)heap;
    vid_budget_cap();
}

/* GpuBudgetMB (HKLM\Software\W98NV50\nv50, DWORD, absent = 0 = no cap),
 * a test switch read here and at every ContextCreate: the GPU copies'
 * budget at most that many MB, so that the textures' copies run short
 * (d3d8test textures) */
void vid_budget_cap(void)
{
    DWORD cap = hal_reg_dword("GpuBudgetMB"), b = gpu_heap;
    if (cap && cap < 4096 && (cap << 20) < b) b = cap << 20;
    if (b != gpu_budget && gpu_budget && b != gpu_heap)
        hal_log("VRAM budgets: the GPU's own copies capped at %lu MB (GpuBudgetMB)", b >> 20);
    else if (b != gpu_budget && gpu_budget)
        hal_log("VRAM budgets: the GPU's own copies back at %lu MB", b >> 20);
    gpu_budget = b;
}

DWORD vid_gpu_total(void)
{
    return gpu_budget;
}

BOOL vid_gpu_room(DWORD bytes)
{
    if ((u64)vid_gpu_used + bytes <= gpu_budget) return TRUE;
    d3dtex_evict(bytes);                /* textures' copies are a cache: made again at their next draw */
    return (u64)vid_gpu_used + bytes <= gpu_budget;
}

SURFREC *surf_of(LPDDRAWI_DDRAWSURFACE_GBL g)
{
    DWORD i = (DWORD)g->dwReserved1;
    if (i && i <= MAX_SURFACES && surfs[i - 1].handle && surfs[i - 1].cpu == (DWORD)g->fpVidMem)
        return &surfs[i - 1];
    /* flip chain buffers: DirectDraw moves the memory between the chain's
     * surfaces on Flip, so look them up by address */
    if (blk && blk->halFlipChain && (i = surf_index_at((DWORD)g->fpVidMem)) != 0) {
        SURFREC *r = &surfs[i - 1];
        if (r->handle == WINDOW_HANDLE && r->bpp == blk->cur.bpp && r->pitch == blk->cur.pitch) {
            g->dwReserved1 = i;
            return r;
        }
    }
    return NULL;
}

/* The census (hal.h): the records key made, added to r */
void surf_recs(DWORD key, struct hal_recs *r)
{
    DWORD i;
    for (i = 0; i < live.top; i++) {
        const SURFREC *s = &surfs[i];
        if (!s->handle || s->owner != key) continue;
        r->surfs++;
        if (s->window) r->window++;    /* the scanout window's, not in vid_used */
        else r->kb += (s->size + 1023) >> 10;
        if (s->sh_handle) r->shadows++;
        if (s->tex_slot) r->textures++;
    }
}

/* D7: the record (1-based index, 0: none) of the video memory at cpu, for
 * the DX8 runtime's CreateSurfaceEx locals, whose global is not the one
 * CreateSurface saw (d3d/context.c remember) */
DWORD surf_index_at(DWORD cpu)
{
    DWORD i;
    if (!cpu) return 0;
    for (i = hidx_first(&by_cpu, 0, cpu); i != HIDX_END; i = hidx_next(&by_cpu, i))
        if (surfs[i].cpu == cpu) return i + 1;
    return 0;
}

/* Bits per pixel of a format we can place: RGB 8 (palettised), 16, 32;
 * Z buffers of 16 or 24/32 bits; DXT1 (4 bits a texel) and DXT2-5 (8). */
DWORD format_bpp(const DDPIXELFORMAT *pf)
{
    if (pf->dwFlags & DDPF_FOURCC) {
        switch (pf->dwFourCC) {
        case MAKEFOURCC('D', 'X', 'T', '1'): return 4;
        case MAKEFOURCC('D', 'X', 'T', '2'):
        case MAKEFOURCC('D', 'X', 'T', '3'):
        case MAKEFOURCC('D', 'X', 'T', '4'):
        case MAKEFOURCC('D', 'X', 'T', '5'): return 8;
        case D3DFMT_Q8W8V8U8:           /* DX8 formats with no DDPIXELFORMAT: the D3DFORMAT as the FOURCC */
        case D3DFMT_V16U16: return 32;
        case D3DFMT_L6V5U5: return 16;  /* if the runtime ever sends it so (it has a DDPIXELFORMAT, DDPF_BUMPDUDV) */
        }
        return 0;
    }
    if (pf->dwFlags & DDPF_ZBUFFER) return pf->dwZBufferBitDepth <= 16 ? 16 : 32;
    if (pf->dwFlags & DDPF_BUMPDUDV)    /* bump maps: V8U8, L6V5U5, X8L8V8U8 */
        return pf->dwBumpBitCount == 16 || pf->dwBumpBitCount == 32 ? pf->dwBumpBitCount : 0;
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

static void chain_free(const char *why);

/* The sweep's marks (hal.h surf_sweep): the globals of swept surfaces.
 * DestroySurface answers DD_OK for one of them without looking further
 * (its record's slot may hold another surface by then, at the same
 * address), once; a new surface made for the same global drops the mark.
 * Pointers only: the global may be freed memory. */
#define SWEPT_MAX 256
static const void *swept[SWEPT_MAX];
static DWORD swept_next, sweeping, sweep_bo_errors;

static void swept_note(const void *g)
{
    if (!g) return;
    swept[swept_next++ % SWEPT_MAX] = g;
}

static void swept_forget(const void *g)
{
    DWORD i;
    if (!g || !swept_next) return;
    for (i = 0; i < SWEPT_MAX; i++)
        if (swept[i] == g) swept[i] = NULL;
}

static BOOL swept_take(const void *g)
{
    DWORD i;
    if (!g || !swept_next) return FALSE;
    for (i = 0; i < SWEPT_MAX; i++)
        if (swept[i] == g) {
            swept[i] = NULL;
            return TRUE;
        }
    return FALSE;
}

/* a BO_FREE's error: logged, but in a sweep counted (the VxD reclaimed
 * the dead process's BOs before: error 87 is the rule then) */
static void free_error(const char *what, DWORD handle, DWORD e)
{
    if (sweeping) sweep_bo_errors++;
    else hal_log("BO_FREE %lu%s: error %lu", handle, what, e);
}

static void surf_free(SURFREC *r)
{
    struct nv50_bo_free_in in;
    DWORD e;
    chan_wait(r->last_seq, PW_FREE);    /* the GPU is done with it */
    d3dhw_forget(r);
    shadow_free(r);
    if (r->window) {                    /* flip chain buffer: the chain goes as a whole */
        chain_free("destroyed");
        return;
    }
    ZeroMemory(&in, sizeof in);
    in.handle = r->handle;
    if ((e = vxd_call(NV50_IOCTL_BO_FREE, &in, sizeof in, NULL, 0)) != 0) free_error("", r->handle, e);
    if (r->zc_handle) {
        in.handle = r->zc_handle;
        if ((e = vxd_call(NV50_IOCTL_BO_FREE, &in, sizeof in, NULL, 0)) != 0)
            free_error(" (compressed Z)", r->zc_handle, e);
    }
    if (r->zl_handle) {
        in.handle = r->zl_handle;
        if ((e = vxd_call(NV50_IOCTL_BO_FREE, &in, sizeof in, NULL, 0)) != 0) free_error(" (Z twin)", r->zl_handle, e);
    }
    if (r->zs_handle) {
        in.handle = r->zs_handle;
        if ((e = vxd_call(NV50_IOCTL_BO_FREE, &in, sizeof in, NULL, 0)) != 0)
            free_error(" (Z staging)", r->zs_handle, e);
        vid_gpu_used -= r->zs_pitch * r->height;
    }
    if (!r->sys) vid_used -= r->size;
    rec_clear(r);
}

/* The sweep (hal.h): the records key made, freed as the fault answers
 * free them (surf_free: the channel's fence first, the shadows, the BOs,
 * vid_used), each global marked; a flip chain of key goes as a whole
 * (chain_free: GDI's screen back on display). r gets what was freed. */
void surf_sweep(DWORD key, struct hal_recs *r)
{
    DWORD i, chain = 0;
    sweeping = 1;
    sweep_bo_errors = 0;
    for (i = 0; i < live.top; i++) {
        SURFREC *s = &surfs[i];
        if (!s->handle || s->owner != key) continue;
        r->surfs++;
        if (s->window) {
            chain++;
            r->window++;
            continue;
        }
        r->kb += (s->size + 1023) >> 10;
        if (s->sh_handle) r->shadows++;
        if (s->tex_slot) r->textures++;
        swept_note(s->gbl);
        surf_free(s);
    }
    if (chain) {
        for (i = 0; i < live.top; i++)
            if (surfs[i].handle == WINDOW_HANDLE) swept_note(surfs[i].gbl);
        chain_free("swept: its process ended without DirectDraw's cleanup of it");
    }
    sweeping = 0;
    if (sweep_bo_errors)
        hal_log("census: the sweep's BO_FREE found %lu buffer(s) gone already (the VxD's reclaim)", sweep_bo_errors);
}

/* Item 12 (guard.c): the fault answer of a creation. Neither runtime
 * destroys a surface whose CreateSurface or CreateSurfaceEx failed: after
 * a faulted CreateSurfaceEx (a DX7 mipmapped texture, a D3D8 device's
 * surfaces) the levels' BOs went only with the process and their records
 * and vid_used stayed for good (haltest fault 15, 2026-11-14). So what the
 * HAL holds of the call's surfaces is freed here, and their globals
 * forget it (dwReserved1 and fpVidMem 0): a DestroySurface that comes
 * after all finds nothing of ours. A flip chain member is left alone (the
 * chain goes with its own rules). */
static DWORD free_after_fault(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    LPDDRAWI_DDRAWSURFACE_GBL g = s ? s->lpGbl : NULL;
    SURFREC *r;
    if (!g || !g->dwReserved1 || (s->ddsCaps.dwCaps & DDSCAPS_FLIP) || !(r = surf_of(g)) || r->window) return 0;
    d3d_surface_destroyed(s);
    surf_free(r);
    g->fpVidMem = 0;
    g->dwReserved1 = 0;
    return 1;
}

/* DestroySurface's: the runtime counts the surface released whatever the
 * answer and does not call again (haltest fault 8, 2026-11-14: its BO went
 * with the process, the record and 16 KB of vid_used stayed). A flip chain
 * member goes as the body has it: surf_free of a window record frees the
 * whole chain; else the chain's records and blk->halFlipChain stayed until
 * the next chain, and surf_of's address lookup could take the dead chain's
 * front for a primary in the same mode meanwhile. Only with DDSCAPS_FLIP,
 * as in the body (a primary DirectDraw made itself is not the chain's). */
void surf_free_one_after_fault(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    LPDDRAWI_DDRAWSURFACE_GBL g = s ? s->lpGbl : NULL;
    SURFREC *r;
    if (g && (s->ddsCaps.dwCaps & DDSCAPS_FLIP) && blk && blk->halFlipChain && (r = surf_of(g)) != NULL && r->window) {
        d3d_surface_destroyed(s);
        surf_free(r);                   /* chain_free("destroyed") */
        g->fpVidMem = 0;
        g->dwReserved1 = 0;
        hal_log("FAULT: DestroySurface: a flip chain member: the chain freed");
        return;
    }
    hal_log("FAULT: DestroySurface: the surface %s", free_after_fault(s) ? "freed" : "was not ours, or is gone already");
}

/* CreateSurfaceEx's: the local and what is attached to it (levels, faces),
 * each once, at most 64 */
void surf_free_tree_after_fault(LPDDRAWI_DDRAWSURFACE_LCL top)
{
    LPDDRAWI_DDRAWSURFACE_LCL seen[64];
    DWORD n = 0, done = 0, i, freed = 0;
    if (!top) return;
    seen[n++] = top;
    while (done < n) {
        LPDDRAWI_DDRAWSURFACE_LCL s = seen[done++];
        LPATTACHLIST a;
        for (a = s->lpAttachList; a && n < 64; a = a->lpLink) {
            for (i = 0; i < n && seen[i] != a->lpAttached; i++)
                ;
            if (a->lpAttached && i == n) seen[n++] = a->lpAttached;
        }
    }
    for (i = 0; i < n; i++) freed += free_after_fault(seen[i]);
    hal_log("FAULT: CreateSurfaceEx: %lu of the %lu surface(s) of the call freed (the runtime does not destroy them)",
            freed, n);
}

/* CreateSurface's: the call's list */
void surf_free_list_after_fault(LPDDRAWI_DDRAWSURFACE_LCL *l, DWORD n)
{
    DWORD i, freed = 0;
    for (i = 0; l && i < n && i < 1024; i++) freed += free_after_fault(l[i]);
    hal_log("FAULT: CreateSurface: %lu of the %lu surface(s) of the call freed (the runtime does not destroy them)", freed,
            n);
}

/* A VRAM buffer object for one surface; DD_OK or a DDERR.
 *
 * Z buffers (phase 5 D1) are block-linear for the 3D engine and never
 * touched by the CPU: Z32_FLOAT, or Z32_FLOAT with an 8-bit stencil
 * when the format asks for stencil. Mesa's kinds for Z16 (0x6c) and Z24S8
 * (0x28) are bank-swizzled, which the core does not give out yet; the
 * float depth buffer is at least as precise as 24-bit fixed point over
 * [0, 1] (hal32/design.md section 14). */
BOOL is_dxt(DWORD fourcc)
{
    return fourcc >= MAKEFOURCC('D', 'X', 'T', '1') && fourcc <= MAKEFOURCC('D', 'X', 'T', '5') &&
           (fourcc & 0x00FFFFFF) == (MAKEFOURCC('D', 'X', 'T', '1') & 0x00FFFFFF);
}

/* the application's multisample type on a surface (DX8: the runtime puts
 * D3DMULTISAMPLE_n_SAMPLES into dwCaps3; never set unless the format list
 * advertised the type, docs/history/plans/fsaa-plan.md) */
static DWORD ms_app_of(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    return s->lpSurfMore ? s->lpSurfMore->ddsCapsEx.dwCaps3 & DDSCAPS3_MULTISAMPLE_MASK : 0;
}

/* a volume texture's level: DDSCAPS2_VOLUME, the slices in dwCaps4's low
 * word (dwVolumeDepth) */
DWORD vol_depth(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    DWORD d;
    if (!s->lpSurfMore || !(s->lpSurfMore->ddsCapsEx.dwCaps2 & DDSCAPS2_VOLUME)) return 0;
    d = s->lpSurfMore->ddsCapsEx.dwCaps4 & 0xFFFF;
    return d ? d : 1;
}

static HRESULT surf_alloc(LPDDRAWI_DDRAWSURFACE_LCL s, DWORD bpp)
{
    LPDDRAWI_DDRAWSURFACE_GBL g = s->lpGbl;
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out, zout;
    DWORD i, pitch, e, rows = g->wHeight, ms_app = ms_app_of(s), ms = 1, zc, zin_kind = 0, depth = vol_depth(s);
    BOOL zeta = (s->ddsCaps.dwCaps & DDSCAPS_ZBUFFER) != 0, stencil = FALSE, sys = FALSE;
    if ((i = rec_find()) == MAX_SURFACES) return DDERR_OUTOFVIDEOMEMORY;
    pitch = ((DWORD)g->wWidth * (bpp / 8) + 63) & ~63ul;     /* the 2D engine wants pitch % 64 == 0 */
    if ((s->dwFlags & DDRAWISURF_HASPIXELFORMAT) && (g->ddpfSurface.dwFlags & DDPF_FOURCC) && is_dxt(g->ddpfSurface.dwFourCC)) {
        /* DXTn: rows of 4x4 blocks packed one after the other, as
         * applications copy them (vmhal9x ddraw.c SurfaceDataSize) */
        pitch = (((DWORD)g->wWidth + 3) / 4) * (bpp == 4 ? 8u : 16u);
        rows = ((DWORD)g->wHeight + 3) / 4;
    }
    ZeroMemory(&in, sizeof in);
    in.align = 4096;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.layout = NV50_BO_LAYOUT_PITCH;
    in.flags = NV50_BO_FLAG_CPU_MAP;
    if (zeta) {
        /* T10: a Z buffer the application asked multisampled (part (a)) is
         * one of the multisampled kinds at its element size; the forced
         * level reaches Z buffers through their companions (d3d/shadow.c) */
        stencil = (s->dwFlags & DDRAWISURF_HASPIXELFORMAT) && (g->ddpfSurface.dwFlags & DDPF_STENCILBUFFER);
        ms = ms_app ? nv50_ms_level(ms_app) : 1;
        pitch = nv50_ms_pitch(g->wWidth, stencil ? 64 : 32, ms);
        rows = nv50_ms_rows(g->wHeight, ms);    /* tile mode 0: GOBs of 64 bytes x 4 rows */
        in.layout = NV50_BO_LAYOUT_BLOCK;
        in.memtype = nv50_ms_kind(stencil ? NV_G80_STORAGE_TYPE_Z32_S8_X24_MS1 : NV_G80_STORAGE_TYPE_Z32_MS1,
                                  stencil ? 64 : 32, ms);
    }
    in.size = (u64)pitch * rows * (depth ? depth : 1);
    if (hal_pal_on && !zeta && bpp == 8 && (s->ddsCaps.dwCaps & DDSCAPS_TEXTURE) &&
        (s->dwFlags & DDRAWISURF_HASPIXELFORMAT) && (g->ddpfSurface.dwFlags & DDPF_PALETTEINDEXED8)) {
        /* a P8 texture's indices: system memory, which the CPU reads
         * cached when it converts them (hal32/design.md 18); VRAM if the
         * core has none to give (its conversion then reads through BAR1) */
        struct nv50_bo_alloc_in sin = in;
        sin.domain = NV50_BO_DOMAIN_SYSMEM;
        sin.flags = NV50_BO_FLAG_CPU_MAP | NV50_BO_FLAG_CONTIG;
        ZeroMemory(&out, sizeof out);
        if (vxd_call(NV50_IOCTL_BO_ALLOC, &sin, sizeof sin, &out, sizeof out) == 0 && out.handle && out.cpu_lin) {
            sys = TRUE;
        } else {
            static DWORD n_p8vram;
            if (out.handle) {
                struct nv50_bo_free_in f;
                ZeroMemory(&f, sizeof f);
                f.handle = out.handle;
                vxd_call(NV50_IOCTL_BO_FREE, &f, sizeof f, NULL, 0);
            }
            if (n_p8vram++ < 4)
                hal_log("CreateSurface %lux%lu P8 texture: no system memory for its indices (%lu KB): in VRAM, read "
                        "through BAR1 when converted", (DWORD)g->wWidth, (DWORD)g->wHeight, (DWORD)(in.size >> 10));
        }
    }
    if (!in.size || (!sys && vid_used + in.size > vid_total())) return DDERR_OUTOFVIDEOMEMORY;
    zc = 0;
    if (zeta && ms >= 4) {
        /* docs/history/plans/fsaa-compression-plan.md C4: a 4x/8x Z buffer is
         * compressed (kinds 42/43/62/63 SINGLE, 1.9-3.7x the depth rate on the
         * card). A compressed BO cannot be CPU-mapped, and no Z buffer is ever
         * locked (Lock32_body refuses them; D3D8 has no lockable
         * multisampled Z): the depth lives in a GPU-only BO, and the CPU_MAP
         * allocation below becomes a 4 KiB stand-in that gives the surface
         * its fpVidMem. Refused: the full-size CPU_MAP BO as before. */
        struct nv50_bo_alloc_in zin = in;
        zin_kind = in.memtype;
        ZeroMemory(&zout, sizeof zout);
        zin.flags = NV50_BO_FLAG_COMPRESS;
        if (vxd_call(NV50_IOCTL_BO_ALLOC, &zin, sizeof zin, &zout, sizeof zout) == 0 && zout.handle) {
            zc = zout.handle;
            in.size = 4096;
            in.layout = NV50_BO_LAYOUT_PITCH;
            in.memtype = 0;
        } else {
            hal_log("CreateSurface %lux%lu: %lux Z buffer: compressed allocation refused, uncompressed", (DWORD)g->wWidth,
                    (DWORD)g->wHeight, ms);
        }
    }
    if (!sys) ZeroMemory(&out, sizeof out);
    if (!sys && ((e = vxd_call(NV50_IOCTL_BO_ALLOC, &in, sizeof in, &out, sizeof out)) != 0 || !out.cpu_lin)) {
        hal_log("BO_ALLOC %lux%lu, %lu bpp: error %lu", (DWORD)g->wWidth, (DWORD)g->wHeight, bpp, e);
        if (!e && out.handle) {
            struct nv50_bo_free_in f;
            ZeroMemory(&f, sizeof f);
            f.handle = out.handle;
            vxd_call(NV50_IOCTL_BO_FREE, &f, sizeof f, NULL, 0);
        }
        if (zc) {
            struct nv50_bo_free_in f;
            ZeroMemory(&f, sizeof f);
            f.handle = zc;
            vxd_call(NV50_IOCTL_BO_FREE, &f, sizeof f, NULL, 0);
        }
        return DDERR_OUTOFVIDEOMEMORY;
    }
    /* this process's: the VxD frees them if it dies without DirectDraw's
     * cleanup (vxd/design.md "Processes and reclaim") */
    vxd_bo_own(out.handle);
    vxd_bo_own(zc);
    ZeroMemory(&surfs[i], sizeof surfs[i]);
    surfs[i].owner = hal_process_key();
    surfs[i].opid = GetCurrentProcessId();
    surfs[i].gbl = g;
    swept_forget(g);                    /* the global lives again: no longer a swept one's */
    surfs[i].handle = out.handle;
    rec_took(i, out.cpu_lin);
    surfs[i].gpu = out.gpu;
    surfs[i].size = (DWORD)out.size;
    if (zc) {
        surfs[i].zc_handle = zc;
        surfs[i].gpu = zout.gpu;
        surfs[i].size += (DWORD)zout.size;
        hal_log("CreateSurface %lux%lu: %lux Z buffer compressed (kind %02lx, %lu KB, GPU only)", (DWORD)g->wWidth,
                (DWORD)g->wHeight, ms, (DWORD)zin_kind, (DWORD)(zout.size >> 10));
    }
    surfs[i].pitch = pitch;
    surfs[i].width = g->wWidth;
    surfs[i].height = g->wHeight;
    if (depth) {                        /* the slices one after the other; the runtime hands lSlicePitch on */
        surfs[i].depth = depth;
        surfs[i].slice = pitch * rows;
        g->lSlicePitch = (LONG)(pitch * rows);
        D3D_LOG("CreateSurface: volume level %lux%lux%lu, %lu bpp, slice %lu", (DWORD)g->wWidth, (DWORD)g->wHeight, depth, bpp,
                pitch * rows);
    }
    surfs[i].bpp = bpp;
    surfs[i].alpha = (s->dwFlags & DDRAWISURF_HASPIXELFORMAT) && (g->ddpfSurface.dwFlags & DDPF_ALPHAPIXELS);
    surfs[i].zeta = zeta;
    surfs[i].z_undef = zeta;            /* defined at its first bind (d3d/hw.c z_define) */
    surfs[i].zfmt = stencil ? NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT : NV_G80_ZETA_FORMAT_Z32_FLOAT;
    surfs[i].ms_app = ms_app;
    surfs[i].ms = zeta ? ms : 0;        /* a colour surface's level is its shadow's (shadow_attach) */
    surfs[i].ms_x = nv50_ms_shift_x(surfs[i].ms ? surfs[i].ms : 1);
    surfs[i].ms_y = nv50_ms_shift_y(surfs[i].ms ? surfs[i].ms : 1);
    if (ms_app) hal_log("CreateSurface %lux%lu: multisample type %lu asked%s", (DWORD)g->wWidth, (DWORD)g->wHeight, ms_app,
                        zeta ? " (Z buffer allocated at that level)" : "");
    surfs[i].fourcc = (s->dwFlags & DDRAWISURF_HASPIXELFORMAT) && (g->ddpfSurface.dwFlags & DDPF_FOURCC)
                          ? g->ddpfSurface.dwFourCC : 0;
    surfs[i].sys = sys;
    if (!sys) vid_used += surfs[i].size;
    g->fpVidMem = out.cpu_lin;
    g->lPitch = (LONG)(zeta ? ((DWORD)g->wWidth * (bpp / 8) + 63) & ~63ul : pitch);
    if (zeta && ms == 1 && !stencil && bpp == 16) {
        /* the linear R16 twin the CPU locks (hal.h; zeta_resolve/upload):
         * the surface's fpVidMem, in DirectDraw's budget like the surface */
        struct nv50_bo_alloc_in tin;
        struct nv50_bo_alloc_out tout;
        ZeroMemory(&tin, sizeof tin);
        tin.size = (u64)(DWORD)g->lPitch * g->wHeight;
        tin.align = 4096;
        tin.domain = NV50_BO_DOMAIN_SYSMEM;     /* cached for the CPU's conversion (VRAM through BAR1 is
                                                 * uncached: 1.5 MB of 16-bit writes a frame took the race
                                                 * below 10 fps, 2026-11-12); else VRAM */
        tin.layout = NV50_BO_LAYOUT_PITCH;
        tin.flags = NV50_BO_FLAG_CPU_MAP | NV50_BO_FLAG_CONTIG;
        ZeroMemory(&tout, sizeof tout);
        if (vxd_call(NV50_IOCTL_BO_ALLOC, &tin, sizeof tin, &tout, sizeof tout) != 0 || !tout.cpu_lin) {
            tin.domain = NV50_BO_DOMAIN_VRAM;
            tin.flags = NV50_BO_FLAG_CPU_MAP;
            ZeroMemory(&tout, sizeof tout);
            if (vid_used + tin.size > vid_total() ||
                vxd_call(NV50_IOCTL_BO_ALLOC, &tin, sizeof tin, &tout, sizeof tout) != 0 || !tout.cpu_lin)
                tout.handle = 0;
        }
        if (tout.handle) {
            DWORD twin_domain = tin.domain;
            vxd_bo_own(tout.handle);
            surfs[i].zl_handle = tout.handle;
            surfs[i].zl_cpu = tout.cpu_lin;
            surfs[i].zl_gpu = tout.gpu;
            surfs[i].zl_pitch = (DWORD)g->lPitch;
            surfs[i].zl_sys = twin_domain == NV50_BO_DOMAIN_SYSMEM;
            if (twin_domain == NV50_BO_DOMAIN_VRAM) {
                surfs[i].size += (DWORD)tout.size;
                vid_used += (DWORD)tout.size;
            }
            g->fpVidMem = tout.cpu_lin;
            hidx_remove(&by_cpu, i, 0, surfs[i].cpu);
            rec_took(i, tout.cpu_lin);      /* surf_of matches cpu against fpVidMem; the depth's mapping is unused */
            /* the R32 staging buffer of the raw copies (zeta_resolve /
             * zeta_upload): system memory when the core maps one (cached
             * reads for the conversion), else VRAM; GPU budget */
            ZeroMemory(&tin, sizeof tin);
            tin.size = (u64)(((DWORD)g->wWidth * 4 + 63) & ~63ul) * g->wHeight;
            tin.align = 4096;
            tin.domain = NV50_BO_DOMAIN_SYSMEM;
            tin.layout = NV50_BO_LAYOUT_PITCH;
            tin.flags = NV50_BO_FLAG_CPU_MAP | NV50_BO_FLAG_CONTIG;
            ZeroMemory(&tout, sizeof tout);
            if (vxd_call(NV50_IOCTL_BO_ALLOC, &tin, sizeof tin, &tout, sizeof tout) != 0 || !tout.cpu_lin) {
                tin.domain = NV50_BO_DOMAIN_VRAM;
                tin.flags = NV50_BO_FLAG_CPU_MAP;
                ZeroMemory(&tout, sizeof tout);
                if (vxd_call(NV50_IOCTL_BO_ALLOC, &tin, sizeof tin, &tout, sizeof tout) != 0 || !tout.cpu_lin) tout.handle = 0;
            }
            if (tout.handle) {
                vxd_bo_own(tout.handle);
                surfs[i].zs_handle = tout.handle;
                surfs[i].zs_cpu = tout.cpu_lin;
                surfs[i].zs_gpu = tout.gpu;
                surfs[i].zs_pitch = ((DWORD)g->wWidth * 4 + 63) & ~63ul;
                vid_gpu_used += (DWORD)tout.size;
                hal_log("CreateSurface %lux%lu Z buffer: linear 16-bit twin in %s (%lu KB) and R32 staging in %s (%lu KB)",
                        (DWORD)g->wWidth, (DWORD)g->wHeight, twin_domain == NV50_BO_DOMAIN_SYSMEM ? "system memory" : "VRAM",
                        (DWORD)((DWORD)g->lPitch * g->wHeight >> 10),
                        tin.domain == NV50_BO_DOMAIN_SYSMEM ? "system memory" : "VRAM", (DWORD)(tout.size >> 10));
            } else {
                hal_log("CreateSurface %lux%lu Z buffer: no staging buffer for its twin: the CPU cannot lock it",
                        (DWORD)g->wWidth, (DWORD)g->wHeight);
            }
        } else {
            hal_log("CreateSurface %lux%lu Z buffer: no linear twin (%lu KB): the CPU cannot lock it", (DWORD)g->wWidth,
                    (DWORD)g->wHeight, (DWORD)(tin.size >> 10));
        }
    }
    /* compressed: DirectDraw reports lPitch as dwLinearSize, the whole
     * surface (Windows' behaviour as Wine's ddraw tests have it) */
    if (is_dxt(surfs[i].fourcc)) g->lPitch = (LONG)(pitch * rows);
    g->dwReserved1 = i + 1;
    s->ddsCaps.dwCaps &= ~(DWORD)(DDSCAPS_SYSTEMMEMORY | DDSCAPS_NONLOCALVIDMEM);
    s->ddsCaps.dwCaps |= DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
    return DD_OK;
}

/* The flip chain's buffers, all of them: DirectDraw destroys a complex
 * chain as a unit, but need not call DestroySurface for every member
 * (seen 2026-11-02), and a new chain means the old one is dead. GDI's
 * screen goes back on display and the window back to nv50.drv. */
static void chain_free(const char *why)
{
    DWORD i, n = 0;
    for (i = 0; i < live.top; i++)
        if (surfs[i].handle == WINDOW_HANDLE) {
            chan_wait(surfs[i].last_seq, PW_FREE);
            d3dhw_forget(&surfs[i]);
            shadow_free(&surfs[i]);
            rec_clear(&surfs[i]);
            n++;
        }
    flip_reset();
    blk->halFlipChain = 0;
    hal_log("flip chain %s: %lu buffers freed", why, n);
}

/* A flip chain (primary + back buffers) in the VBE window: the front at
 * offset 0, where GDI's screen and the VBE scanout are, the back buffers
 * one frame apart after it (64 KB steps). One chain at a time; while it
 * exists nv50.drv keeps its SaveScreenBitmap copies out of the window
 * (nv50dd.h halFlipChain). */
static HRESULT chain_alloc(LPDDHAL_CREATESURFACEDATA d)
{
    DWORD n = d->dwSCnt, pitch = blk->cur.pitch, frame, i, k, slot = 1, off;
    frame = (pitch * blk->cur.height + 0xFFFF) & ~0xFFFFul;
    if (blk->halFlipChain) chain_free("left over");
    if (!fb_gpu || pitch % 64) return DDERR_OUTOFVIDEOMEMORY;
    if (frame * n > blk->fbWindow) return DDERR_OUTOFVIDEOMEMORY;
    for (i = 0; i < n; i++) {
        LPDDRAWI_DDRAWSURFACE_LCL s = d->lplpSList[i];
        LPDDRAWI_DDRAWSURFACE_GBL g = s->lpGbl;
        if ((k = rec_find()) == MAX_SURFACES) return DDERR_OUTOFVIDEOMEMORY;
        off = (s->ddsCaps.dwCaps & (DDSCAPS_PRIMARYSURFACE | DDSCAPS_FRONTBUFFER)) ? 0 : frame * slot++;
        ZeroMemory(&surfs[k], sizeof surfs[k]);
        surfs[k].owner = hal_process_key();
        surfs[k].opid = GetCurrentProcessId();
        surfs[k].gbl = g;
        swept_forget(g);
        surfs[k].handle = WINDOW_HANDLE;
        rec_took(k, blk->fbFlat + off);
        surfs[k].window = TRUE;
        surfs[k].win_off = off;
        surfs[k].gpu = fb_gpu + blk->fbOffset + off;   /* the window from the framebuffer's base (API 5) */
        surfs[k].size = frame;
        surfs[k].pitch = pitch;
        surfs[k].width = g->wWidth;
        surfs[k].height = g->wHeight;
        surfs[k].bpp = blk->cur.bpp;
        surfs[k].ms_app = ms_app_of(s);
        g->fpVidMem = surfs[k].cpu;
        g->lPitch = (LONG)pitch;
        g->dwReserved1 = k + 1;
        s->ddsCaps.dwCaps |= DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
        hal_log("flip chain surface %lu: caps %08lx, offset %lx", i, s->ddsCaps.dwCaps, off);
    }
    blk->halFlipChain = n;
    /* black before the application's first draw: the window holds an
     * earlier chain's frames and nv50.drv's SaveScreenBitmap copies, and
     * the native mode set leaves the front's memory as it was. The front
     * is GDI's screen: after GDI's drawing, and done before GDI draws on */
    if (chan_ready()) {
        DWORD seq;
        wait_gdi();
        for (i = 0; i < live.top; i++)
            if (surfs[i].handle == WINDOW_HANDLE)
                blt_black(surfs[i].gpu, pitch, surfs[i].width, surfs[i].height, surfs[i].bpp);
        if ((seq = chan_submit()) != 0) {
            for (i = 0; i < live.top; i++)
                if (surfs[i].handle == WINDOW_HANDLE) surfs[i].last_seq = seq;
            chan_wait(seq, PW_BLT);
        }
    }
    flip_new_chain();
    hal_log("flip chain: %lu buffers of %lu KB in the VBE window, pitch %lu", n, frame >> 10, pitch);
    return DD_OK;
}

static DWORD CanCreateSurface32_body(LPDDHAL_CANCREATESURFACEDATA d);
HAL_ENTRY(, CanCreateSurface32, LPDDHAL_CANCREATESURFACEDATA, "CanCreateSurface", 4, HAL_FAULT_DD)
static DWORD CanCreateSurface32_in(LPDDHAL_CANCREATESURFACEDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("CanCreateSurface", save);
    r = CanCreateSurface32_body(d);
    hal_leave(save);
    return r;
}

static DWORD CanCreateSurface32_body(LPDDHAL_CANCREATESURFACEDATA d)
{
    d->ddRVal = DD_OK;
    if (d->bIsDifferentPixelFormat && !format_bpp(&d->lpDDSurfaceDesc->ddpfPixelFormat))
        d->ddRVal = DDERR_INVALIDPIXELFORMAT;
    return DDHAL_DRIVER_HANDLED;
}

/* Surface kinds we place ourselves: offscreen plain, and since phase 5
 * D0 textures (with their mip levels), Z buffers and offscreen 3D targets,
 * all pitch-linear for now (D1/D3 give the 3D engine's surfaces
 * block-linear storage). Not ours: system memory, overlays, execute and
 * vertex buffers, and flip chains outside the path above. */
#define NOT_YET (DDSCAPS_PRIMARYSURFACE | DDSCAPS_FRONTBUFFER | DDSCAPS_BACKBUFFER | DDSCAPS_FLIP | \
                 DDSCAPS_OVERLAY | DDSCAPS_EXECUTEBUFFER | DDSCAPS_SYSTEMMEMORY | DDSCAPS_NONLOCALVIDMEM | \
                 DDSCAPS_MODEX)

static DWORD CreateSurface32_body(LPDDHAL_CREATESURFACEDATA d);
HAL_ENTRY(, CreateSurface32, LPDDHAL_CREATESURFACEDATA, "CreateSurface", 5,
          { d->ddRVal = DDERR_GENERIC; hal_fault_hr = DDERR_GENERIC; surf_free_list_after_fault(d->lplpSList, d->dwSCnt);
            return DDHAL_DRIVER_HANDLED; })
static DWORD CreateSurface32_in(LPDDHAL_CREATESURFACEDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("CreateSurface", save);
    r = CreateSurface32_body(d);
    hal_leave(save);
    return r;
}

static DWORD CreateSurface32_body(LPDDHAL_CREATESURFACEDATA d)
{
    DWORD i, n = d->dwSCnt;
    HRESULT hr = DD_OK;
    LPDDRAWI_DDRAWSURFACE_LCL s0 = d->lplpSList[0];
    /* flip chains, also those Direct3D renders into (D0: linear in the
     * VBE window; D1 renders into block-linear shadows) */
    if ((s0->ddsCaps.dwCaps & (DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP)) == (DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP) &&
        !(s0->ddsCaps.dwCaps & (DDSCAPS_OVERLAY | DDSCAPS_SYSTEMMEMORY))) {
        d->ddRVal = chain_alloc(d);
        return DDHAL_DRIVER_HANDLED;
    }
    for (i = 0; i < n; i++)
        if (d->lplpSList[i]->ddsCaps.dwCaps & NOT_YET) {
            hal_log("CreateSurface: %lu surface(s), caps %08lx: DirectDraw's", n, d->lplpSList[i]->ddsCaps.dwCaps);
            return DDHAL_DRIVER_NOTHANDLED;
        }
    for (i = 0; i < n && hr == DD_OK; i++) {
        LPDDRAWI_DDRAWSURFACE_LCL s = d->lplpSList[i];
        DWORD bpp = surface_bpp(s);
        hr = bpp ? surf_alloc(s, bpp) : DDERR_INVALIDPIXELFORMAT;
        if (hr != DD_OK)
            hal_log("CreateSurface %lux%lu, %lu bpp, caps %08lx: error %08lx, %lu of %lu KB in use",
                    (DWORD)s->lpGbl->wWidth, (DWORD)s->lpGbl->wHeight, bpp, s->ddsCaps.dwCaps, (DWORD)hr,
                    vid_used >> 10, vid_total() >> 10);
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

static DWORD DestroySurface32_body(LPDDHAL_DESTROYSURFACEDATA d);
HAL_ENTRY(, DestroySurface32, LPDDHAL_DESTROYSURFACEDATA, "DestroySurface", 8,
          { d->ddRVal = DDERR_GENERIC; hal_fault_hr = DDERR_GENERIC; surf_free_one_after_fault(d->lpDDSurface);
            return DDHAL_DRIVER_HANDLED; })
static DWORD DestroySurface32_in(LPDDHAL_DESTROYSURFACEDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("DestroySurface", save);
    r = DestroySurface32_body(d);
    hal_leave(save);
    return r;
}

static DWORD DestroySurface32_body(LPDDHAL_DESTROYSURFACEDATA d)
{
    LPDDRAWI_DDRAWSURFACE_GBL g = d->lpDDSurface->lpGbl;
    SURFREC *r;
    DWORD caps = d->lpDDSurface->ddsCaps.dwCaps;
    d3d_surface_destroyed(d->lpDDSurface);
    if (swept_take(g)) {                /* the sweep freed it: nothing of ours is left (its slot may be another's) */
        hal_log("DestroySurface: a swept surface (global %08lx): nothing left to free", (DWORD)g);
        g->fpVidMem = 0;
        g->dwReserved1 = 0;
        d->ddRVal = DD_OK;
        return DDHAL_DRIVER_HANDLED;
    }
    /* not one of ours: surf_of's address match would take a primary
     * DirectDraw made itself (another process's windowed one) for the live
     * flip chain's front and free the chain (review 2026-11-06); so ask
     * surf_of only for our surfaces and flip chain members */
    if (!g->dwReserved1 && !(caps & DDSCAPS_FLIP)) return DDHAL_DRIVER_NOTHANDLED;
    r = surf_of(g);
    if (caps & DDSCAPS_FLIP)
        hal_log("DestroySurface: flip chain member at %lx, caps %08lx, %s", (DWORD)g->fpVidMem, caps,
                r ? "ours" : "already freed with its chain");
    if (!r) {
        /* a chain member whose chain went with an earlier member: the
         * memory was the VBE window's, nothing is left to free; saying
         * NOTHANDLED would leave DirectDraw to free it from its heaps */
        if ((caps & DDSCAPS_FLIP) && (DWORD)g->fpVidMem - blk->fbFlat < blk->fbWindow) {
            g->dwReserved1 = 0;
            d->ddRVal = DD_OK;
            return DDHAL_DRIVER_HANDLED;
        }
        return DDHAL_DRIVER_NOTHANDLED;
    }
    surf_free(r);
    g->fpVidMem = 0;
    g->dwReserved1 = 0;
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

/* The CPU gets a surface once the GPU is done with it: our surfaces wait
 * for their last fence on the DirectDraw channel, the primary for the GDI
 * channel (blits to the primary already finish before Blt returns, blt.c).
 * DirectDraw then computes the pointer from fpVidMem. */
static DWORD Lock32_body(LPDDHAL_LOCKDATA d);
HAL_ENTRY(, Lock32, LPDDHAL_LOCKDATA, "Lock", 9, HAL_FAULT_DD)
static DWORD Lock32_in(LPDDHAL_LOCKDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("Lock", save);
    PROF_ENTRY(PE_LOCK);
    r = Lock32_body(d);
    hal_leave(save);
    return r;
}

static DWORD Lock32_body(LPDDHAL_LOCKDATA d)
{
    SURFREC *r = surf_of(d->lpDDSurface->lpGbl);
    if (r && r->zeta) {
        /* a 16-bit Z buffer: its linear twin, brought up to date from the
         * depth (Motorhead locks every frame to read the depth at its
         * lights, 2026-11-12); others: block-linear float depth the CPU
         * cannot use */
        static DWORD refused, locked;
        if (!r->zl_handle || !r->zs_handle) {
            if (++refused <= 8) hal_log("Lock of a Z buffer (%lux%lu): refused%s", r->width, r->height,
                                        refused == 8 ? " (further refusals are not logged)" : "");
            d->ddRVal = DDERR_CANTLOCKSURFACE;
            return DDHAL_DRIVER_HANDLED;
        }
        zeta_resolve(r);
        chan_wait(r->last_seq, PW_LOCK);
        if (!(d->dwFlags & DDLOCK_READONLY)) r->zl_newer = TRUE;
        if (locked++ < 4)
            hal_log("Lock of a %lux%lu Z buffer (flags %08lx): its linear twin%s", r->width, r->height, d->dwFlags,
                    (d->dwFlags & DDLOCK_READONLY) ? "" : ", its changes copied back at the next draw");
        return DDHAL_DRIVER_NOTHANDLED;
    }
    flip_wait_for((DWORD)d->lpDDSurface->lpGbl->fpVidMem,      /* not while it is still on screen */
                  r && shadow_lock_direct(r, d->lpDDSurface->ddsCaps.dwCaps) ? FW_SHLOCK : FW_LOCK);
    if (r && shadow_lock(r, d)) return DDHAL_DRIVER_HANDLED;   /* a render target: through system memory */
    if (r) {
        shadow_resolve(r);              /* Direct3D: what was drawn, into the linear surface */
        chan_wait(r->last_seq, PW_LOCK);
        if (!(d->dwFlags & DDLOCK_READONLY)) {
            r->cpu_written = TRUE;
            if (r->sh_handle) r->sh_lin_newer = TRUE;
        }
    }
    if (!r || (r->window && r->win_off < blk->cur.pitch * blk->cur.height)) wait_gdi();
    if (r && r->depth && d->bHasRect) {
        struct vol_level v;             /* a box packed into the rectangle, without a flag that says so: its
                                         * address from here (d3d8test volume with dynamic textures) */
        DWORD off;
        v.w = r->width;
        v.h = r->height;
        v.d = r->depth;
        v.side = r->fourcc ? 4 : 1;     /* DXT: blocks of 4x4 texels */
        v.bpb = r->bpp * v.side * v.side / 8;
        v.pitch = r->pitch;
        v.slice = r->slice;
        off = vol_lock_offset(&v, (DWORD)d->rArea.left, (DWORD)d->rArea.top, (DWORD)d->rArea.right, (DWORD)d->rArea.bottom);
        if (off == ~0ul) {
            d->ddRVal = DDERR_INVALIDRECT;
            return DDHAL_DRIVER_HANDLED;
        }
        d->lpSurfData = (LPVOID)(d->lpDDSurface->lpGbl->fpVidMem + off);
        d->ddRVal = DD_OK;
        return DDHAL_DRIVER_HANDLED;
    }
    return DDHAL_DRIVER_NOTHANDLED;
}

/* Unlock: only a render target's lock through its system-memory copy
 * has something to do (d3d/shadow.c shadow_unlock) */
static DWORD Unlock32_body(LPDDHAL_UNLOCKDATA d);
HAL_ENTRY(, Unlock32, LPDDHAL_UNLOCKDATA, "Unlock", 26, HAL_FAULT_DD)
static DWORD Unlock32_in(LPDDHAL_UNLOCKDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("Unlock", save);
    r = Unlock32_body(d);
    hal_leave(save);
    return r;
}

static DWORD Unlock32_body(LPDDHAL_UNLOCKDATA d)
{
    SURFREC *r = surf_of(d->lpDDSurface->lpGbl);
    if (!r || !shadow_unlock(r)) return DDHAL_DRIVER_NOTHANDLED;
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD GetAvailDriverMemory32_body(LPDDHAL_GETAVAILDRIVERMEMORYDATA d);
HAL_ENTRY(, GetAvailDriverMemory32, LPDDHAL_GETAVAILDRIVERMEMORYDATA, "GetAvailDriverMemory", 14, HAL_FAULT_DD)
static DWORD GetAvailDriverMemory32_in(LPDDHAL_GETAVAILDRIVERMEMORYDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("GetAvailDriverMemory", save);
    r = GetAvailDriverMemory32_body(d);
    hal_leave(save);
    return r;
}

static DWORD GetAvailDriverMemory32_body(LPDDHAL_GETAVAILDRIVERMEMORYDATA d)
{
    d->dwTotal = vid_total();
    d->dwFree = d->dwTotal > vid_used ? d->dwTotal - vid_used : 0;
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}
