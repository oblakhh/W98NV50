/*
 * surface.c - nv50hal.dll's video memory: CreateSurface, DestroySurface,
 * Lock, GetAvailDriverMemory (hal32/README.md H1).
 *
 * Each offscreen surface is a VRAM buffer object of nv50core.vxd
 * (BO_ALLOC: pitch-linear, mapped for the CPU through BAR1), its fpVidMem
 * the BAR1 address. DDRAWI_DDRAWSURFACE_GBL.dwReserved1 = index + 1 into
 * surfs[], which also keeps the GPU address and the last fence of the
 * DirectDraw channel that used the surface. The primary stays DirectDraw's
 * (vmiData.fpPrimary).
 */
#include "hal.h"

#define MAX_SURFACES 4096
static SURFREC surfs[MAX_SURFACES];
DWORD vid_used;                         /* bytes in surfs[] */

/* What DirectDraw may count as video memory: the Windows-facing VRAM total
 * (capped, DESIGN.md) less the window the primary lives in. */
DWORD vid_total(void)
{
    return blk->vramSize > blk->fbWindow ? blk->vramSize - blk->fbWindow : 0;
}

SURFREC *surf_of(LPDDRAWI_DDRAWSURFACE_GBL g)
{
    DWORD i = (DWORD)g->dwReserved1;
    if (!i || i > MAX_SURFACES) return NULL;
    if (!surfs[i - 1].handle || surfs[i - 1].cpu != (DWORD)g->fpVidMem) return NULL;
    return &surfs[i - 1];
}

/* Bits per pixel of a format we can place: RGB 8 (palettised), 16, 32. */
DWORD format_bpp(const DDPIXELFORMAT *pf)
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
    chan_wait(r->last_seq);             /* the GPU is done with it */
    ZeroMemory(&in, sizeof in);
    in.handle = r->handle;
    if ((e = vxd_call(NV50_IOCTL_BO_FREE, &in, sizeof in, NULL, 0)) != 0)
        hal_log("BO_FREE %lu: error %lu", r->handle, e);
    vid_used -= r->size;
    ZeroMemory(r, sizeof *r);
}

/* A VRAM buffer object for one surface; DD_OK or a DDERR. */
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
    ZeroMemory(&surfs[i], sizeof surfs[i]);
    surfs[i].handle = out.handle;
    surfs[i].cpu = out.cpu_lin;
    surfs[i].gpu = out.gpu;
    surfs[i].size = (DWORD)out.size;
    surfs[i].pitch = pitch;
    surfs[i].width = g->wWidth;
    surfs[i].height = g->wHeight;
    surfs[i].bpp = bpp;
    surfs[i].alpha = (s->dwFlags & DDRAWISURF_HASPIXELFORMAT) && (g->ddpfSurface.dwFlags & DDPF_ALPHAPIXELS);
    vid_used += surfs[i].size;
    g->fpVidMem = out.cpu_lin;
    g->lPitch = (LONG)pitch;
    g->dwReserved1 = i + 1;
    s->ddsCaps.dwCaps &= ~(DWORD)(DDSCAPS_SYSTEMMEMORY | DDSCAPS_NONLOCALVIDMEM);
    s->ddsCaps.dwCaps |= DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
    return DD_OK;
}

DWORD WINAPI CanCreateSurface32(LPDDHAL_CANCREATESURFACEDATA d)
{
    d->ddRVal = DD_OK;
    if (d->bIsDifferentPixelFormat && !format_bpp(&d->lpDDSurfaceDesc->ddpfPixelFormat))
        d->ddRVal = DDERR_INVALIDPIXELFORMAT;
    return DDHAL_DRIVER_HANDLED;
}

/* Surface kinds we place ourselves: offscreen plain, nothing that the 3D
 * engine, the overlay or the flip chain (H3) will want in another layout. */
#define NOT_YET (DDSCAPS_PRIMARYSURFACE | DDSCAPS_FRONTBUFFER | DDSCAPS_BACKBUFFER | DDSCAPS_FLIP | \
                 DDSCAPS_OVERLAY | DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER | DDSCAPS_3DDEVICE | DDSCAPS_EXECUTEBUFFER | \
                 DDSCAPS_MIPMAP | DDSCAPS_SYSTEMMEMORY | DDSCAPS_NONLOCALVIDMEM | DDSCAPS_MODEX)

DWORD WINAPI CreateSurface32(LPDDHAL_CREATESURFACEDATA d)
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
        if (hr != DD_OK)
            hal_log("CreateSurface %lux%lu, %lu bpp, caps %08lx: error %08lx, %lu KB in use",
                    (DWORD)s->lpGbl->wWidth, (DWORD)s->lpGbl->wHeight, bpp, s->ddsCaps.dwCaps, (DWORD)hr,
                    vid_used >> 10);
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

DWORD WINAPI DestroySurface32(LPDDHAL_DESTROYSURFACEDATA d)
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

/* The CPU gets a surface once the GPU is done with it: our surfaces wait
 * for their last fence on the DirectDraw channel, the primary for the GDI
 * channel (blits to the primary already finish before Blt returns, blt.c).
 * DirectDraw then computes the pointer from fpVidMem. */
DWORD WINAPI Lock32(LPDDHAL_LOCKDATA d)
{
    SURFREC *r = surf_of(d->lpDDSurface->lpGbl);
    if (r) chan_wait(r->last_seq);
    else wait_gdi();
    return DDHAL_DRIVER_NOTHANDLED;
}

DWORD WINAPI GetAvailDriverMemory32(LPDDHAL_GETAVAILDRIVERMEMORYDATA d)
{
    d->dwTotal = vid_total();
    d->dwFree = d->dwTotal > vid_used ? d->dwTotal - vid_used : 0;
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}
