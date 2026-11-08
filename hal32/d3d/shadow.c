/*
 * shadow.c - render target shadows (hal32/README.md D1).
 *
 * The 3D engine draws into a block-linear copy of each render target (the
 * G92 refuses a linear colour target together with a Z buffer, STATUS.md
 * 2026-11-03), while DirectDraw, GDI and the display use the surface's
 * linear memory. Whichever side was written last is the newer one; the
 * 2D engine copies between them on the DirectDraw channel (blt_copy), so
 * the copies are in order with the 3D work and the blits around them:
 *
 *   - before drawing (d3dhw_bind): linear -> shadow if the linear side is newer
 *   - Blt from or onto the surface, Flip to it, Lock of it: shadow -> linear
 *     if the GPU side is newer; Blt onto it and a writable Lock then make
 *     the linear side the newer one
 */
#include "d3d/d3d.h"
#include "hw/nv50_defs.h"

static DWORD shadow_format(const SURFREC *r)
{
    if (r->bpp == 16) return NV_G80_SURFACE_FORMAT_B5G6R5_UNORM;
    return r->alpha ? NV_G80_SURFACE_FORMAT_BGRA8_UNORM : NV_G80_SURFACE_FORMAT_BGRX8_UNORM;
}

/* the format both sides of a copy use: the raw bytes */
static DWORD copy_format(const SURFREC *r)
{
    return r->bpp == 16 ? NV_G80_SURFACE_FORMAT_B5G6R5_UNORM : NV_G80_SURFACE_FORMAT_BGRA8_UNORM;
}

BOOL shadow_attach(SURFREC *r)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    DWORD e, pitch;
    if (r->sh_handle) return TRUE;
    if (r->bpp != 16 && r->bpp != 32) return FALSE;
    pitch = (r->width * (r->bpp / 8) + 63) & ~63ul;
    ZeroMemory(&in, sizeof in);
    in.size = (u64)pitch * ((r->height + 3) & ~3ul);   /* tile mode 0: GOBs of 64 bytes x 4 rows */
    in.align = 4096;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.layout = NV50_BO_LAYOUT_BLOCK;
    in.memtype = 0x70;                  /* Mesa's kind for colour of 32 bits and less */
    ZeroMemory(&out, sizeof out);
    if ((e = vxd_call(NV50_IOCTL_BO_ALLOC, &in, sizeof in, &out, sizeof out)) != 0 || !out.handle) {
        hal_log("shadow %lux%lu: BO_ALLOC error %lu", r->width, r->height, e);
        return FALSE;
    }
    r->sh_handle = out.handle;
    r->sh_gpu = out.gpu;
    r->sh_fmt = shadow_format(r);
    r->sh_gpu_newer = FALSE;
    r->sh_lin_newer = TRUE;             /* whatever the surface holds comes first */
    hal_log("shadow for %lux%lux%lu at %08lx: GPU %08lx%08lx", r->width, r->height, r->bpp, r->cpu,
            (DWORD)(r->sh_gpu >> 32), (DWORD)r->sh_gpu);
    return TRUE;
}

void shadow_upload(SURFREC *r)
{
    if (!r->sh_handle || !r->sh_lin_newer) return;
    PROF_PUSH(PC_SHADOW);
    PROF_COUNT(PK_SHUP, 1);
    PROF_BYTES(PB_GPUCOPY, r->width * r->height * (r->bpp / 8));
    if (r->window && r->win_off < blk->cur.pitch * blk->cur.height) wait_gdi();   /* GDI's screen */
    blt_copy(r->sh_gpu, 0, 0, r->gpu, r->pitch, 0, r->width, r->height, copy_format(r));
    r->sh_lin_newer = FALSE;
    PROF_POP(PC_SHADOW);
}

void shadow_resolve(SURFREC *r)
{
    DWORD seq;
    if (!r->sh_handle || !r->sh_gpu_newer) return;
    PROF_PUSH(PC_SHADOW);
    PROF_COUNT(PK_RESOLVE, 1);
    PROF_BYTES(PB_GPUCOPY, r->width * r->height * (r->bpp / 8));
    blt_copy(r->gpu, r->pitch, 0, r->sh_gpu, 0, 0, r->width, r->height, copy_format(r));
    r->sh_gpu_newer = FALSE;
    if ((seq = chan_submit()) != 0) r->last_seq = seq;
    PROF_POP(PC_SHADOW);
}

void shadow_free(SURFREC *r)
{
    struct nv50_bo_free_in in;
    if (!r->sh_handle) return;
    chan_wait(r->last_seq, PW_FREE);
    ZeroMemory(&in, sizeof in);
    in.handle = r->sh_handle;
    vxd_call(NV50_IOCTL_BO_FREE, &in, sizeof in, NULL, 0);
    r->sh_handle = 0;
    r->sh_gpu = 0;
}
