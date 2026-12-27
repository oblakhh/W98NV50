/* SPDX-License-Identifier: MIT */
/*
 * shadow.c - render target shadows (hal32/design.md section 13; multisampled
 * shadows docs/history/plans/fsaa-plan.md T10).
 *
 * The 3D engine draws into a block-linear copy of each render target (the
 * G92 refuses a linear colour target together with a Z buffer, docs/history/hardware-2026-12-13.md
 * 2026-11-03), while DirectDraw, GDI and the display use the surface's
 * linear memory. Whichever side was written last is the newer one; the
 * 2D engine copies between them on the DirectDraw channel (blt_copy), so
 * the copies are in order with the 3D work and the blits around them:
 *
 *   - before drawing (d3dhw_bind): linear -> shadow if the linear side is newer
 *   - Blt from or onto the surface, Flip to it, Lock of it: shadow -> linear
 *     if the GPU side is newer; Blt onto it and a writable Lock then make
 *     the linear side the newer one
 *
 * T10: the shadow may hold 2, 4 or 8 samples a pixel (core/msaa.h: a
 * bigger block-linear surface of a multisampled kind), when the
 * application asked for a multisample type on the surface (ms_app, DX8)
 * or, for a flip chain's members, when the fsaa setting forces one. The
 * copy to the linear surface is then the 2D engine's bilinear resolve
 * (one pass for 2x/4x, two through a 2w x h intermediate for 8x) and the
 * copy from it a point-sampled replication of every pixel into its
 * block; everything above (who copies when) stays as it is. The level is
 * fixed for the shadow's life: a changed setting applies to the next
 * chain. Shadows (every level), intermediates and Z companions are the
 * GPU's own copies: counted in vid_gpu_used against vid_gpu_total()
 * (surface.c; since 2026-11-10, before MS ones against DirectDraw's
 * budget and 1x ones not at all). A level that does not fit falls back
 * one level, logged; a 1x shadow that does not fit is refused, logged.
 */
#include "d3d/d3d.h"
#include "msaa.h"
#include "hw/nv50_defs.h"
#include "d3d/zconv.h"
#include "d3d/zconv24.h"
#include "d3d/zbias.h"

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

static DWORD bo_alloc(DWORD size, DWORD memtype, DWORD flags, u64 *gpu, const char *what, DWORD w, DWORD h)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    DWORD e;
    ZeroMemory(&in, sizeof in);
    in.size = size;
    in.align = 4096;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.layout = NV50_BO_LAYOUT_BLOCK;
    in.memtype = memtype;
    in.flags = flags;
    ZeroMemory(&out, sizeof out);
    if ((e = vxd_call(NV50_IOCTL_BO_ALLOC, &in, sizeof in, &out, sizeof out)) != 0 || !out.handle) {
        hal_log("%s %lux%lu (kind %02lx%s, %lu KB): BO_ALLOC error %lu", what, w, h, memtype,
                flags & NV50_BO_FLAG_COMPRESS ? " compressed" : "", size >> 10, e);
        return 0;
    }
    *gpu = out.gpu;
    vxd_bo_own(out.handle);             /* the surface's process's (hal.h) */
    return out.handle;
}

static void bo_free(DWORD handle)
{
    struct nv50_bo_free_in in;
    ZeroMemory(&in, sizeof in);
    in.handle = handle;
    vxd_call(NV50_IOCTL_BO_FREE, &in, sizeof in, NULL, 0);
}

/* The level a surface's shadow gets: the application's type if the
 * surface carries one, else the setting's for a flip chain member (the
 * only surfaces forcing applies to, docs/history/plans/fsaa-plan.md open
 * question 2), else 1. */
static DWORD wanted_level(const SURFREC *r, BOOL *forced)
{
    *forced = FALSE;
    if (r->ms_app) return nv50_ms_level(r->ms_app);
    if (r->window) {
        DWORD l = nv50_ms_level(hal_settings(FALSE)->fsaa);
        *forced = l > 1;
        return l;
    }
    return 1;
}

BOOL shadow_attach(SURFREC *r)
{
    DWORD samples, bytes, tmp_bytes, kind, comp = 0;
    BOOL forced;
    if (r->sh_handle) return TRUE;
    if (r->bpp != 16 && r->bpp != 32) return FALSE;
    samples = wanted_level(r, &forced);
    for (;;) {
        bytes = nv50_ms_surface_bytes(r->width, r->height, r->bpp, samples);
        tmp_bytes = nv50_ms_temp_bytes(r->width, r->height, r->bpp, samples);
        kind = nv50_ms_kind(NV_G80_STORAGE_TYPE_BLOCKLINEAR, r->bpp, samples);
        if (samples > 1) {
            /* the budget: this shadow, its intermediate and the Z companion
             * the target will want (8 bytes a sample, the larger case) */
            DWORD need = bytes + tmp_bytes + nv50_ms_surface_bytes(r->width, r->height, 64, samples);
            if (!vid_gpu_room(need)) {
                hal_log("fsaa %lux for %lux%lux%lu does not fit the GPU budget (%lu MB with %lu of %lu MB in use): %lux",
                        samples, r->width, r->height, r->bpp, need >> 20, vid_gpu_used >> 20, vid_gpu_total() >> 20,
                        samples >> 1);
                samples >>= 1;
                continue;
            }
        } else if (!vid_gpu_room(bytes)) {
            hal_log("shadow for %lux%lux%lu (%lu KB) does not fit the GPU budget (%lu of %lu MB in use)", r->width,
                    r->height, r->bpp, bytes >> 10, vid_gpu_used >> 20, vid_gpu_total() >> 20);
            return FALSE;
        }
        /* compression (docs/history/plans/fsaa-compression-plan.md C3/C5): the
         * 4x/8x colour kinds 78/79 carry tags, 3.5x / 5x the fill rate on the
         * card at the boot memory clock; 1x/2x gain nothing (kind 70 has no
         * compressed form, 78 at MS1/MS2 measured no faster), 16 bpp keeps
         * kind 70. A shadow is never CPU-mapped (the core's condition); the
         * first use uploads the whole surface (shadow_upload) before any
         * draw. Out of tag cells the VxD maps it uncompressed and logs it. */
        comp = samples >= 4 && r->bpp == 32 ? NV50_BO_FLAG_COMPRESS : 0;
        r->sh_handle = bo_alloc(bytes, kind, comp, &r->sh_gpu, "shadow", r->width, r->height);
        if (!r->sh_handle && comp) {
            comp = 0;
            r->sh_handle = bo_alloc(bytes, kind, 0, &r->sh_gpu, "shadow", r->width, r->height);
        }
        if (!r->sh_handle) {
            if (samples == 1) return FALSE;
            samples >>= 1;              /* the VxD's heap said no: one level down */
            continue;
        }
        r->sh_tmp_handle = 0;
        if (tmp_bytes &&
            !(r->sh_tmp_handle = bo_alloc(tmp_bytes, NV_G80_STORAGE_TYPE_BLOCKLINEAR, 0, &r->sh_tmp_gpu, "8x intermediate",
                                          r->width * 2, r->height))) {
            bo_free(r->sh_handle);
            r->sh_handle = 0;
            samples >>= 1;
            continue;
        }
        break;
    }
    r->ms = samples;
    r->ms_x = nv50_ms_shift_x(samples);
    r->ms_y = nv50_ms_shift_y(samples);
    r->ms_forced = forced && samples > 1;
    r->sh_bytes = bytes + tmp_bytes;
    vid_gpu_used += r->sh_bytes;
    r->sh_fmt = shadow_format(r);
    r->sh_gpu_newer = FALSE;
    r->sh_lin_newer = TRUE;             /* whatever the surface holds comes first */
    r->sh_gdi = blk->gdiScreenDraws;
    if (samples > 1)
        hal_log("shadow for %lux%lux%lu at %08lx: %lux (%s; kind %02lx%s, %lu KB%s), GPU %08lx%08lx", r->width,
                r->height, r->bpp, r->cpu, samples, r->ms_app ? "the application's type" : "forced by the fsaa setting",
                kind, comp ? " compressed" : "", bytes >> 10, tmp_bytes ? ", with the 8x intermediate" : "", (DWORD)(r->sh_gpu >> 32), (DWORD)r->sh_gpu);
    else
        hal_log("shadow for %lux%lux%lu at %08lx: GPU %08lx%08lx", r->width, r->height, r->bpp, r->cpu,
                (DWORD)(r->sh_gpu >> 32), (DWORD)r->sh_gpu);
    return TRUE;
}

/* GDI's screen under a flip chain (2026-11-18, the UT2003 demo's exit;
 * docs/open-points.md). The chain's buffer at offset 0 is GDI's screen
 * memory, and GDI may draw into it while the chain lives: the UT2003 demo
 * destroys its window before it releases the device, Windows repaints the
 * desktop into that buffer (then the back buffer), and the runtime's last
 * Flip goes back to it before the chain is destroyed. Direct3D's draws
 * into the buffer wait in the shadow until a Flip, Lock or Blt copies
 * them over, so that Flip copied the demo's last, never presented draws
 * (two of a frame's three DrawPrimitives2 calls) over the repainted
 * desktop, and nothing repainted it again. On a card that draws into the
 * buffer itself those draws were in the memory before GDI drew. So when
 * nv50.drv counted a draw onto the screen since the shadow and the memory
 * last agreed (nv50dd.h gdiScreenDraws: its BitBlt and ExtTextOut, which
 * a repaint consists of), GDI's picture is the newer one: the shadow's
 * draws since then are dropped, and the memory comes into the shadow
 * before the next draw. Dropping is exact for a repaint of the whole
 * buffer, the case it is for; a GDI window over a running full-screen
 * game (rare: the game's window covers the screen) costs that buffer's
 * draws of one frame. */
static DWORD n_gdi_drop;

static void gdi_check(SURFREC *r)
{
    DWORD now;
    if (!r->window || r->win_off >= blk->cur.pitch * blk->cur.height) return;
    now = blk->gdiScreenDraws;
    if (now == r->sh_gdi) return;
    if (r->sh_gpu_newer && n_gdi_drop++ < 8)
        hal_log("shadow at %08lx: GDI drew on the screen since the last copy (%lu calls): its picture stays, the "
                "shadow's draws since are dropped", r->cpu, now - r->sh_gdi);
    r->sh_gpu_newer = FALSE;
    r->sh_lin_newer = TRUE;
    r->sh_gdi = now;                    /* read before the upload that follows: a later draw is seen next time */
}

void shadow_upload(SURFREC *r)
{
    if (!r->sh_handle) return;
    gdi_check(r);
    if (!r->sh_lin_newer) return;
    PROF_PUSH(PC_SHADOW);
    PROF_COUNT(PK_SHUP, 1);
    PROF_BYTES(PB_GPUCOPY, (r->width << r->ms_x) * (r->height << r->ms_y) * (r->bpp / 8));
    if (r->window && r->win_off < blk->cur.pitch * blk->cur.height) wait_gdi();   /* GDI's screen */
    if (r->ms > 1) {
        struct nv50_ms_blit b;
        nv50_ms_upload_blit(r->width, r->height, r->ms, NV50_MS_UPLOAD_RULE, &b);
        blt_ms(r->sh_gpu, 0, r->gpu, r->pitch, copy_format(r), &b);
    } else {
        blt_copy(r->sh_gpu, 0, 0, r->gpu, r->pitch, 0, r->width, r->height, copy_format(r));
    }
    r->sh_lin_newer = FALSE;
    PROF_POP(PC_SHADOW);
}

/* The first column and row of a forced level, from the samples inside
 * the picture of an application that draws from (0, 0) (core/msaa.h
 * nv50_ms_edge_blit). An application that asked for its samples keeps
 * them all. */
static void resolve_edges(const SURFREC *r, u64 dst, DWORD dst_pitch)
{
    struct nv50_ms_blit b;
    DWORD i;
    if (!r->ms_forced) return;
    for (i = 0; i < NV50_MS_EDGE_BLITS; i++) {
        nv50_ms_edge_blit(r->width, r->height, r->ms, i, &b);
        blt_ms(dst, dst_pitch, r->sh_gpu, 0, copy_format(r), &b);
    }
}

void shadow_resolve(SURFREC *r)
{
    DWORD seq;
    if (!r->sh_handle) return;
    gdi_check(r);                       /* GDI drew over it since: GDI's picture stays */
    if (!r->sh_gpu_newer) return;
    PROF_PUSH(PC_SHADOW);
    PROF_COUNT(PK_RESOLVE, 1);
    PROF_BYTES(PB_GPUCOPY, (r->width << r->ms_x) * (r->height << r->ms_y) * (r->bpp / 8));
    if (r->ms > 1) {
        struct nv50_ms_blit b;
        if (nv50_ms_resolve_passes(r->ms) == 2) {       /* 8x: through the 2w x h intermediate */
            nv50_ms_resolve_blit(r->width, r->height, r->ms, 0, NV50_MS_RESOLVE_PHASE16, &b);
            blt_ms(r->sh_tmp_gpu, 0, r->sh_gpu, 0, copy_format(r), &b);
            resolve_edges(r, r->sh_tmp_gpu, 0);
            nv50_ms_resolve_blit(r->width, r->height, r->ms, 1, NV50_MS_RESOLVE_PHASE16, &b);
            blt_ms(r->gpu, r->pitch, r->sh_tmp_gpu, 0, copy_format(r), &b);
        } else {
            nv50_ms_resolve_blit(r->width, r->height, r->ms, 0, NV50_MS_RESOLVE_PHASE16, &b);
            blt_ms(r->gpu, r->pitch, r->sh_gpu, 0, copy_format(r), &b);
            resolve_edges(r, r->gpu, r->pitch);
        }
    } else {
        blt_copy(r->gpu, r->pitch, 0, r->sh_gpu, 0, 0, r->width, r->height, copy_format(r));
    }
    r->sh_gpu_newer = FALSE;
    if ((seq = chan_submit()) != 0) r->last_seq = seq;
    PROF_POP(PC_SHADOW);
}

/* A colour fill onto a flip chain's back buffer (blt.c Blt32): into its
 * 1x shadow, which is then the newer side. A fill of part of it brings
 * the linear side's changes into the shadow first. Not for a multisampled
 * shadow (every sample would need the colour) or memory outside a chain:
 * FALSE, and the fill goes to the linear surface as before. */
static DWORD n_shfill;

BOOL shadow_fill(SURFREC *r, const RECT *rects, DWORD n, DWORD color)
{
    DWORD i;
    BOOL whole = FALSE;
    if (!r->sh_handle || r->ms != 1 || !r->window) return FALSE;
    for (i = 0; i < n; i++)
        if (rects[i].left <= 0 && rects[i].top <= 0 && rects[i].right >= (LONG)r->width &&
            rects[i].bottom >= (LONG)r->height)
            whole = TRUE;
    PROF_PUSH(PC_SHADOW);
    if (whole) {
        gdi_check(r);
        r->sh_lin_newer = FALSE;        /* the fill replaces whatever either side holds */
    } else {
        shadow_upload(r);
    }
    blt_fill_tiled(r->sh_gpu, r->width, r->height, copy_format(r), color, rects, n);
    r->sh_gpu_newer = TRUE;
    PROF_POP(PC_SHADOW);
    if (n_shfill++ < 2)
        hal_log("colour fill %08lx onto the %lux%lu back buffer at %08lx%s: into its shadow", color, r->width, r->height,
                r->cpu, whole ? "" : " (part of it)");
    return TRUE;
}

/* A 16-bit Z buffer's linear twin (hal.h zl_*): the depth (block-linear
 * Z32_FLOAT) converted to D3D's 16-bit Z (round(z * 65535), zconv.h's
 * rule) by the card into an R16 target (d3d/zpass.c, since 2026-11-13
 * afternoon) and copied by M2MF into the twin; or, the fallback, copied
 * raw by M2MF into a linear R32 staging buffer in system memory and
 * converted by the CPU into the twin's R16; back by the CPU and M2MF. The 2D engine refuses a
 * converting blit from R32_FLOAT (DATA_ERROR at the blit, 2026-11-12;
 * Mesa copies Z32_FLOAT raw and never through the 2D engine's
 * conversion) and writes system memory at 60 MB/s (49 ms for 1024x768;
 * M2MF is the engine Mesa's transfers use). The twin
 * is newer after a writable Lock or a Blt onto the buffer (zl_newer); the
 * depth is newer when the buffer was drawn into since the last resolve
 * (last_seq moved past zl_res_seq). Only the buffer's own 1x depth: a
 * multisampled companion (shadow_zeta) is not resolved or uploaded.
 *
 * Both directions go in bands of rows (zband_rows), each copy kicked with
 * its own fence, so the CPU converts one band while M2MF copies the next
 * (2026-11-13: at 1600x1200 the copy of 7.5 MB took 3.8 ms and the
 * conversion 3.6 ms one after the other). The resolve also leaves the
 * 16-bit values it gave the twin in the first half of each staging row
 * (zl_snap, zconv.h in place): the upload compares the twin with them
 * and copies back only the bands the CPU changed. Motorhead locks its Z
 * buffer writable every frame to read it and never writes it; the
 * write-back of every frame (CPU conversion 1.8 ms, M2MF 7.5 MB) went.
 * On the card's path the CPU's part of the resolve is the snapshot: a
 * copy of each band from the twin into the staging rows while M2MF copies
 * the next (Motorhead at 1600x1200: the lock 4.83 -> 4.07 ms). */
#define ZBAND_BYTES (512u << 10)        /* of the R32 staging buffer per band */
#define ZBANDS_MAX  64

static DWORD zband_rows(const SURFREC *z)
{
    DWORD rows = ZBAND_BYTES / z->zs_pitch;
    if (rows < 16) rows = 16;
    if ((z->height + rows - 1) / rows > ZBANDS_MAX) rows = (z->height + ZBANDS_MAX - 1) / ZBANDS_MAX;
    return rows;
}

static DWORD us_since(const LARGE_INTEGER *t0)
{
    LARGE_INTEGER t, hz;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&hz);
    return (DWORD)((t.QuadPart - t0->QuadPart) * 1000000 / hz.QuadPart);
}

/* The card's conversion (d3d/zpass.c) into the buffer's R16 target, made
 * here at the first lock that needs it; FALSE (logged): the CPU converts */
static BOOL zeta_gpu(SURFREC *z)
{
    static DWORD n_log;
    const char *why = NULL;
    if (!d3dhw_epoch()) why = "no 3D context";
    else if (!z->zv_handle) {
        DWORD bytes = nv50_ms_surface_bytes(z->width, z->height, 16, 1);
        if (!vid_gpu_room(bytes)) {
            why = "its R16 target does not fit the GPU budget";
        } else if (!(z->zv_handle = bo_alloc(bytes, NV_G80_STORAGE_TYPE_BLOCKLINEAR, 0, &z->zv_gpu, "Z lock's R16 target",
                                             z->width, z->height))) {
            why = "no R16 target";
        } else {
            z->zv_bytes = bytes;
            vid_gpu_used += bytes;
            hal_log("Z buffer %lux%lu: R16 target for its locks, %lu KB, GPU %08lx%08lx", z->width, z->height, bytes >> 10,
                    (DWORD)(z->zv_gpu >> 32), (DWORD)z->zv_gpu);
        }
    }
    if (!why && !zpass_convert(z, z->zv_gpu)) why = "the pass cannot run";
    if (why) {
        if (n_log++ < 4) hal_log("Z resolve %lux%lu: the CPU converts (%s)", z->width, z->height, why);
        return FALSE;
    }
    return TRUE;
}

void zeta_resolve(SURFREC *z)
{
    static DWORD n_timed;
    LARGE_INTEGER t0;
    DWORD rows, y, n, b, nb, seq, seqs[ZBANDS_MAX], first_us = 0;
    BOOL timed;
    if (!z->zl_handle || !z->zs_handle || z->zl_newer || z->last_seq == z->zl_res_seq) return;
    PROF_PUSH(PC_SHADOW);
    PROF_COUNT(PK_RESOLVE, 1);
    if ((timed = n_timed < 4) != 0) QueryPerformanceCounter(&t0);
    rows = zband_rows(z);
    if (!z->zg && zeta_gpu(z)) {        /* the card's pass reads Z32_FLOAT only: a 24-bit buffer's is the CPU's */
        /* the card's 16-bit values copied out in bands; the snapshot the
         * upload compares with is a CPU copy of each band as it arrives
         * (a twin in VRAM: a second M2MF copy, the CPU reads VRAM only
         * through BAR1) */
        PROF_BYTES(PB_GPUCOPY, z->width * z->height * (z->zl_sys ? 2 : 4));
        nb = (z->height + rows - 1) / rows;
        for (b = 0, y = 0; b < nb; b++, y += rows) {
            n = z->height - y < rows ? z->height - y : rows;
            blt_m2mf_rows(z->zl_gpu, z->zl_pitch, 0, z->zv_gpu, 0, 0, z->width, z->height, y, n, 2);
            if (!z->zl_sys) blt_m2mf_rows(z->zs_gpu, z->zs_pitch, 0, z->zv_gpu, 0, 0, z->width, z->height, y, n, 2);
            if ((seq = chan_submit()) != 0) z->last_seq = seq;
            seqs[b] = z->last_seq;
        }
        if (!z->zl_sys) z->zs_seq = z->last_seq;
        for (b = 0, y = 0; b < nb; b++, y += rows) {
            DWORD k;
            n = z->height - y < rows ? z->height - y : rows;
            chan_wait(seqs[b], PW_LOCK);
            if (timed && !b) first_us = us_since(&t0);
            if (z->zl_sys)
                for (k = y; k < y + n; k++)
                    CopyMemory((BYTE *)(z->zs_cpu + k * z->zs_pitch), (const BYTE *)(z->zl_cpu + k * z->zl_pitch),
                               z->width * 2);
        }
        z->zl_res_seq = z->last_seq;
        z->zl_snap = TRUE;
        if (timed) {
            n_timed++;
            hal_log("Z resolve %lux%lu on the card, copied in %lu bands of %lu rows: %lu us, the first band after %lu us",
                    z->width, z->height, nb, rows, us_since(&t0), first_us);
        }
        PROF_POP(PC_SHADOW);
        return;
    }
    PROF_BYTES(PB_GPUCOPY, z->width * z->height * 4);
    nb = (z->height + rows - 1) / rows;
    for (b = 0, y = 0; b < nb; b++, y += rows) {
        n = z->height - y < rows ? z->height - y : rows;
        blt_m2mf_rows(z->zs_gpu, z->zs_pitch, 0, z->gpu, 0, 0, z->width, z->height, y, n, 4);
        if ((seq = chan_submit()) != 0) z->last_seq = seq;
        seqs[b] = z->last_seq;
    }
    z->zs_seq = z->last_seq;
    for (b = 0, y = 0; b < nb; b++, y += rows) {
        DWORD k;
        n = z->height - y < rows ? z->height - y : rows;
        chan_wait(seqs[b], PW_LOCK);
        if (timed && !b) first_us = us_since(&t0);
        for (k = y; k < y + n; k++) {
            float *s = (float *)(z->zs_cpu + k * z->zs_pitch);
            if (z->zg) zconv24_to16((const u32 *)s, (u16 *)(z->zl_cpu + k * z->zl_pitch), (u16 *)s, z->width, z->zg, 0);
            else zconv_to16(s, (u16 *)(z->zl_cpu + k * z->zl_pitch), (u16 *)s, z->width);
        }
    }
    z->zl_res_seq = z->last_seq;
    z->zl_snap = TRUE;
    if (timed) {    /* 1600x1200 (2026-11-13): the first band 2.2 ms after the call (the frame's draws), all 4.8 ms */
        n_timed++;
        hal_log("Z resolve %lux%lu in %lu bands of %lu rows: %lu us, the first band after %lu us", z->width, z->height, nb,
                rows, us_since(&t0), first_us);
    }
    PROF_POP(PC_SHADOW);
}

void zeta_upload(SURFREC *z)
{
    static DWORD n_logged;
    LARGE_INTEGER t0;
    DWORD rows, y, n, k, seq, bands = 0, nb = 0;
    BOOL snap;
    if (!z->zl_handle || !z->zs_handle || !z->zl_newer) return;
    PROF_PUSH(PC_SHADOW);
    if (n_logged < 4) QueryPerformanceCounter(&t0);
    chan_wait(z->zs_seq, PW_LOCK);      /* the engine may still use the staging buffer (an upload before) */
    rows = zband_rows(z);
    /* the snapshot holds while the depth was not drawn into since the
     * resolve (a Blt onto the whole buffer does not resolve first). The
     * first upload copies every band: the twin's 16-bit depth is 0..1
     * whatever it holds, so it defines the buffer (hw.c z_define) */
    snap = z->zl_snap && z->last_seq == z->zl_res_seq && !z->z_undef;
    for (y = 0; y < z->height; y += rows, nb++) {
        BOOL same = snap;               /* the band as the last resolve left it: nothing to copy back */
        n = z->height - y < rows ? z->height - y : rows;
        for (k = y; k < y + n && same; k++)
            same = zconv_same((const u16 *)(z->zl_cpu + k * z->zl_pitch), (const u16 *)(z->zs_cpu + k * z->zs_pitch),
                              z->width);
        if (same) continue;
        for (k = y; k < y + n; k++)
            if (z->zg) zconv24_from16((const u16 *)(z->zl_cpu + k * z->zl_pitch), (u32 *)(z->zs_cpu + k * z->zs_pitch),
                                      z->width, z->zg, 0);
            else zconv_to32((const u16 *)(z->zl_cpu + k * z->zl_pitch), (float *)(z->zs_cpu + k * z->zs_pitch), z->width);
        blt_m2mf_rows(z->gpu, 0, 0, z->zs_gpu, z->zs_pitch, 0, z->width, z->height, y, n, 4);
        if ((seq = chan_submit()) != 0) z->last_seq = seq;
        bands++;
        PROF_BYTES(PB_GPUCOPY, n * z->width * 4);
    }
    z->zl_newer = FALSE;
    z->z_undef = FALSE;
    if (bands) {
        PROF_COUNT(PK_SHUP, 1);
        z->zs_seq = z->last_seq;
        z->zl_res_seq = z->last_seq;
        z->zl_snap = FALSE;             /* those staging rows hold depth words now */
    }
    if (n_logged < 4) {     /* 1600x1200 (2026-11-13): Motorhead changes none, the comparison 0.7 ms */
        n_logged++;
        hal_log("Z upload %lux%lu: %lu of %lu bands changed by the CPU, copied back (%lu us)", z->width, z->height, bands,
                nb, us_since(&t0));
    }
    PROF_POP(PC_SHADOW);
}

u64 shadow_zeta(SURFREC *z, DWORD samples, DWORD w, DWORD h)
{
    DWORD bytes, kind, base, comp;
    if (!z->zeta) return 0;
    if (z->ms == samples) return z->gpu;
    if (z->zms_handle && z->zms_ms == samples && z->zms_w >= w && z->zms_h >= h) return z->zms_gpu;
    if (z->zms_handle) {                /* another level: the old companion goes */
        chan_wait(z->last_seq, PW_FREE);
        bo_free(z->zms_handle);
        vid_gpu_used -= z->zms_bytes;
        z->zms_handle = 0;
        z->zms_bytes = 0;
    }
    /* a 24-bit buffer's companion is 24-bit too (kind 0x20 + ms, drawn
     * at 2x to 8x by the probe, docs/hw/3d.md "The scaled 24-bit Z
     * buffer"), uncompressed: the core has no compression mode for it */
    base = z->zfmt == NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT ? NV_G80_STORAGE_TYPE_Z32_S8_X24_MS1
           : z->zg ? NV_G80_STORAGE_TYPE_Z24_S8_MS1 : NV_G80_STORAGE_TYPE_Z32_MS1;
    kind = nv50_ms_kind(base, base == NV_G80_STORAGE_TYPE_Z32_S8_X24_MS1 ? 64 : 32, samples);
    bytes = nv50_ms_surface_bytes(z->width, z->height, base == NV_G80_STORAGE_TYPE_Z32_S8_X24_MS1 ? 64 : 32, samples);
    if (!vid_gpu_room(bytes)) {
        hal_log("Z companion %lux%lu at %lux: %lu KB does not fit the GPU budget (%lu of %lu MB in use): drawing without "
                "depth", z->width, z->height, samples, bytes >> 10, vid_gpu_used >> 20, vid_gpu_total() >> 20);
        return 0;
    }
    /* compression (docs/history/plans/fsaa-compression-plan.md C4): Z32 /
     * Z32_S8_X24 at 4x/8x (kinds 42/43, 62/63) SINGLE, on the card 1.9-3.7x
     * the depth fill rate with the colour compressed too; the core's table
     * gives the mode. Never CPU-mapped (a companion only the 3D engine sees);
     * stale cells before the application's first Clear decode as undefined
     * depth without a fault (C4), as an uncompressed companion's VRAM would.
     * Out of tag cells the VxD maps it uncompressed and logs it; a refusal
     * retries uncompressed. */
    comp = samples >= 4 && !z->zg ? NV50_BO_FLAG_COMPRESS : 0;
    z->zms_handle = bo_alloc(bytes, kind, comp, &z->zms_gpu, "Z companion", z->width, z->height);
    if (!z->zms_handle && comp) {
        comp = 0;
        z->zms_handle = bo_alloc(bytes, kind, 0, &z->zms_gpu, "Z companion", z->width, z->height);
    }
    if (!z->zms_handle) return 0;
    z->zms_ms = samples;
    z->zms_w = z->width;
    z->zms_h = z->height;
    z->zms_bytes = bytes;
    z->zms_undef = TRUE;                /* defined at its first bind (hw.c z_define) */
    vid_gpu_used += bytes;
    hal_log("Z companion for %lux%lu (%s) at %lux: kind %02lx%s, %lu KB, GPU %08lx%08lx", z->width, z->height,
            base == NV_G80_STORAGE_TYPE_Z32_MS1 ? "Z32" : z->zg ? "Z24" : "Z32_S8", samples, kind, comp ? " compressed" : "", bytes >> 10,
            (DWORD)(z->zms_gpu >> 32), (DWORD)z->zms_gpu);
    if (!z->zms_warned) {
        z->zms_warned = TRUE;
        hal_log("Z companion: depth does not carry between the buffer's %lux and its %lux companion (a render target at "
                "another level with this Z buffer and no clear sees undefined depth; docs/history/plans/fsaa-plan.md question 3)",
                z->ms, samples);
    }
    return z->zms_gpu;
}

/* A Lock of a render target (it has a shadow), other than WRITEONLY: the
 * CPU gets a copy of the locked rows in system memory, made by M2MF after
 * the shadow's resolve, since its reads of VRAM through BAR1 are uncached
 * (about 3 MB/s: Grand Theft Auto III's "Trails" reads its 1024x768 back
 * buffer every frame, docs/software.md). A lock without READONLY may
 * write: its rows go back to the linear surface at the last Unlock, the
 * linear side newer from then on. The rows of later locks while one is
 * open are copied only where no open lock covers them. FALSE: the plain
 * Lock (no system memory for the copy, a DXT surface).
 *
 * A flip chain's back buffer with a 1x shadow (shadow_lock_direct) goes
 * past the memory: the rows come from the shadow and go back into it, and
 * the memory gets the frame whole at the Flip's resolve, as with
 * shadow_fill. With vsync off that memory may still be on screen, and the
 * Driver demo's intro, a fill and a Lock a frame, showed the fill as black
 * bands between the Lock's resolve and the Unlock. */
BOOL shadow_lock_direct(const SURFREC *r, DWORD caps)
{
    return r->sh_handle && !r->zeta && !r->fourcc && r->ms == 1 && r->window && (r->bpp == 16 || r->bpp == 32) &&
           (caps & DDSCAPS_BACKBUFFER);
}

static DWORD st_rows_copy(SURFREC *r, DWORD y0, DWORD y1, BOOL in)
{
    u64 side = r->st_direct ? r->sh_gpu : r->gpu;
    DWORD seq = 0, pitch = r->st_direct ? 0 : r->pitch;         /* pitch 0: block-linear, tile mode 0 */
    if (y0 >= y1) return 0;
    PROF_BYTES(PB_GPUCOPY, (y1 - y0) * r->width * (r->bpp / 8));
    if (in) blt_m2mf_rows(r->st_gpu, r->pitch, 0, side, pitch, 0, r->width, r->height, y0, y1 - y0, r->bpp / 8);
    else blt_m2mf_rows(side, pitch, 0, r->st_gpu, r->pitch, 0, r->width, r->height, y0, y1 - y0, r->bpp / 8);
    if ((seq = chan_submit()) != 0) r->last_seq = seq;
    return seq;
}

BOOL shadow_lock(SURFREC *r, LPDDHAL_LOCKDATA d)
{
    static DWORD n_log, n_direct;
    DWORD y0 = 0, y1 = r->height, x0 = 0, bpp = r->bpp / 8, seq = 0;
    BOOL direct = r->st_locks ? r->st_direct : shadow_lock_direct(r, d->lpDDSurface->ddsCaps.dwCaps);
    if (!r->sh_handle || r->zeta || r->fourcc || (bpp != 2 && bpp != 4)) return FALSE;
    if ((d->dwFlags & DDLOCK_WRITEONLY) && !direct) return FALSE;
    if (d->bHasRect) {
        if (d->rArea.top < 0 || d->rArea.left < 0 || d->rArea.bottom > (LONG)r->height || d->rArea.top >= d->rArea.bottom ||
            d->rArea.right > (LONG)r->width || d->rArea.left >= d->rArea.right)
            return FALSE;
        y0 = (DWORD)d->rArea.top;
        y1 = (DWORD)d->rArea.bottom;
        x0 = (DWORD)d->rArea.left;
    }
    if (!r->st_handle) {
        struct nv50_bo_alloc_in in;
        struct nv50_bo_alloc_out out;
        ZeroMemory(&in, sizeof in);
        in.size = (u64)r->pitch * r->height;
        in.align = 4096;
        in.domain = NV50_BO_DOMAIN_SYSMEM;
        in.layout = NV50_BO_LAYOUT_PITCH;
        in.flags = NV50_BO_FLAG_CPU_MAP | NV50_BO_FLAG_CONTIG;
        ZeroMemory(&out, sizeof out);
        if (vxd_call(NV50_IOCTL_BO_ALLOC, &in, sizeof in, &out, sizeof out) != 0 || !out.handle || !out.cpu_lin) {
            if (n_log++ < 16) hal_log("Lock of a %lux%lu render target: no system memory for its copy (%lu KB): VRAM "
                                     "through BAR1", r->width, r->height, (DWORD)(in.size >> 10));
            if (out.handle) bo_free(out.handle);
            return FALSE;
        }
        vxd_bo_own(out.handle);
        r->st_handle = out.handle;
        r->st_cpu = out.cpu_lin;
        r->st_gpu = out.gpu;
        if (n_log++ < 16)
            hal_log("Lock of a %lux%lu render target (flags %08lx, pid %08lx): through a copy in system memory (%lu KB)",
                    r->width, r->height, d->dwFlags, GetCurrentProcessId(), (DWORD)(out.size >> 10));
    }
    PROF_PUSH(PC_SHADOW);
    if (direct) {
        if (!r->st_locks && n_direct++ < 2)
            hal_log("Lock of the %lux%lu back buffer at %08lx (flags %08lx): from and into its shadow", r->width, r->height,
                    r->cpu, d->dwFlags);
        if (!r->st_locks) shadow_upload(r);     /* the memory's picture, if it is the newer one */
        r->st_direct = TRUE;
    } else {
        r->st_direct = FALSE;
        shadow_resolve(r);              /* what was drawn, into the linear surface */
        chan_wait(r->last_seq, PW_LOCK);        /* the resolve has landed before M2MF reads it */
        if (r->window) wait_gdi();      /* GDI's drawing on the flip chain's memory too */
    }
    if (!r->st_locks) seq = st_rows_copy(r, y0, y1, TRUE);
    else {                              /* only rows the open locks do not hold (they may have written) */
        if (y0 < r->st_y0) seq = st_rows_copy(r, y0, y1 < r->st_y0 ? y1 : r->st_y0, TRUE);
        if (y1 > r->st_y1) seq = st_rows_copy(r, y0 > r->st_y1 ? y0 : r->st_y1, y1, TRUE);
    }
    if (seq) chan_wait(seq, PW_LOCK);
    if (!r->st_locks || y0 < r->st_y0) r->st_y0 = y0;
    if (!r->st_locks || y1 > r->st_y1) r->st_y1 = y1;
    r->st_locks++;
    if (!(d->dwFlags & DDLOCK_READONLY)) r->st_write = TRUE;
    PROF_POP(PC_SHADOW);
    d->lpSurfData = (LPVOID)(r->st_cpu + y0 * r->pitch + x0 * bpp);
    d->ddRVal = DD_OK;
    return TRUE;
}

BOOL shadow_unlock(SURFREC *r)
{
    if (!r->st_locks) return FALSE;
    if (--r->st_locks) return TRUE;
    if (r->st_write) {                  /* the rows back; the next draw takes them into the shadow */
        st_rows_copy(r, r->st_y0, r->st_y1, FALSE);
        r->st_write = FALSE;
        r->cpu_written = TRUE;
        if (r->st_direct) r->sh_gpu_newer = TRUE;       /* they are in it: the Flip's resolve shows them */
        else r->sh_lin_newer = TRUE;
    }
    return TRUE;
}

/* The first 3D bind of a Z buffer chooses its format for good
 * (hal32/design.md 14, "The 24-bit buffer"): a 16-bit one that a
 * pre-DX7 context binds first becomes a scaled 24-bit buffer (kind
 * Z24_S8, ZETA_FORMAT Z24_X8, depth in bits 0-23; docs/hw/3d.md "The
 * scaled 24-bit Z buffer"). Only a 1x buffer without stencil and with
 * its lock twin, as a pre-DX7 game's 16-bit buffer is. Its BO takes the place of
 * the Z32_FLOAT one, which no 3D bind has used yet, and the twin is
 * written into it before the first draw (zeta_upload): it holds what a
 * Lock or a depth fill before the bind left. Every other buffer stays as
 * CreateSurface made it. A bind by a context of another family is logged
 * once. */
void zeta_z24(SURFREC *z, const D3DCTX *c)
{
    static DWORD n_log, n_other, n_fail;
    DWORD bytes, h, kind;
    u64 gpu;
    if (z->zbound) {
        if (z->bpp == 16 && (z->zbound > ZBIAS_SLOPE_IF) != (c->dxif >= ZBIAS_SLOPE_IF) && !n_other++)
            hal_log("Z buffer %lux%lu, %s by an interface %lu context, bound by an interface %lu one: %s", z->width,
                    z->height, z->zg ? "made 24-bit" : "kept Z32_FLOAT", z->zbound - 1, c->dxif,
                    z->zg ? "its depth scale, ZBIAS steps, lean, clears and lock stay the buffer's"
                          : "it stays Z32_FLOAT");
        return;
    }
    z->zbound = c->dxif + 1;
    if (z->bpp != 16 || c->dxif >= ZBIAS_SLOPE_IF) return;
    if (z->ms != 1 || z->zfmt != NV_G80_ZETA_FORMAT_Z32_FLOAT || z->zc_handle || !z->zl_handle || !z->zs_handle) {
        if (n_fail++ < 4) hal_log("Z buffer %lux%lu: stays Z32_FLOAT (%lux, format %02lx, %s lock twin)", z->width,
                                  z->height, z->ms, z->zfmt, z->zl_handle && z->zs_handle ? "a" : "no");
        return;
    }
    bytes = nv50_ms_surface_bytes(z->width, z->height, 32, 1);
    kind = nv50_ms_kind(NV_G80_STORAGE_TYPE_Z24_S8_MS1, 32, 1);
    if (!(h = bo_alloc(bytes, kind, 0, &gpu, "24-bit Z buffer", z->width, z->height))) {
        if (n_fail++ < 4) hal_log("Z buffer %lux%lu: stays Z32_FLOAT (no 24-bit BO)", z->width, z->height);
        return;
    }
    chan_wait(z->last_seq, PW_FREE);    /* a resolve before the bind may still read the old one */
    bo_free(z->handle);
    z->handle = h;
    z->gpu = gpu;
    z->zfmt = NV_G80_ZETA_FORMAT_Z24_X8_UNORM;
    z->zg = D3D_Z24_G;
    z->zlean = D3D_Z24_LEAN;
    z->zl_newer = TRUE;                 /* the twin into the new depth before the first draw */
    z->zl_snap = FALSE;
    if (n_log++ < 8)
        hal_log("Z buffer %lux%lu: scaled 24-bit for an interface %lu context's 16-bit request: kind %02lx, Z24_X8, "
                "g %lu, lean %lu/8 of a step, %lu KB, GPU %08lx%08lx", z->width, z->height, c->dxif, kind, z->zg,
                z->zlean, bytes >> 10, (DWORD)(gpu >> 32), (DWORD)gpu);
}

void shadow_free(SURFREC *r)
{
    if (r->st_handle) {
        chan_wait(r->last_seq, PW_FREE);
        bo_free(r->st_handle);
        r->st_handle = r->st_cpu = 0;
        r->st_gpu = 0;
        r->st_locks = 0;
        r->st_write = FALSE;
    }
    if (!r->sh_handle && !r->zms_handle && !r->zv_handle) return;
    chan_wait(r->last_seq, PW_FREE);
    if (r->sh_handle) {
        bo_free(r->sh_handle);
        r->sh_handle = 0;
        r->sh_gpu = 0;
    }
    if (r->sh_tmp_handle) {
        bo_free(r->sh_tmp_handle);
        r->sh_tmp_handle = 0;
        r->sh_tmp_gpu = 0;
    }
    if (r->zms_handle) {
        bo_free(r->zms_handle);
        r->zms_handle = 0;
        r->zms_gpu = 0;
    }
    if (r->zv_handle) {
        bo_free(r->zv_handle);
        r->zv_handle = 0;
        r->zv_gpu = 0;
    }
    vid_gpu_used -= r->sh_bytes + r->zms_bytes + r->zv_bytes;
    r->sh_bytes = 0;
    r->zms_bytes = 0;
    r->zv_bytes = 0;
    r->ms = r->zeta ? r->ms : 0;
}
