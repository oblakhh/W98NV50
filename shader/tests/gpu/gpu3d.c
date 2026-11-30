/* SPDX-License-Identifier: MIT */
/*
 * gpu3d.c - see gpu3d.h. Mesa references are to
 * ref/mesa/src/gallium/drivers/nouveau/nv50/nv50_<file>.c ("screen.c:456"),
 * method names to core/hw/nv50_3d.h (rnndb g80_3d.xml).
 */
#include "gpu3d.h"
#include "g3d.h"
#include "msaa.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S3D NV50_SUBCH_3D

/* the context's fixed buffers: pushbuf/g3d.h */
#define GPU3D_CODE_SIZE   G3D_CODE_SIZE
#define GPU3D_VP_SEG      G3D_VP_SEG
#define GPU3D_FP_SEG      G3D_FP_SEG
#define GPU3D_TLS_SIZE    G3D_TLS_SIZE
#define GPU3D_STACK_SIZE  G3D_STACK_SIZE
#define GPU3D_TXC_SIZE    G3D_TXC_SIZE
#define GPU3D_TSC_OFF     G3D_TSC_OFF
/* constant buffers: 64 KiB each, buffer index = slot (the HAL's layout,
 * hal32/d3d/draw.c upload_cb / upload_aux) */
#define GPU3D_CB_VP_USER  0u
#define GPU3D_CB_FP_USER  1u
#define GPU3D_CB_FP_AUX   2u
#define GPU3D_CB_VP_AUX   3u
#define GPU3D_CB_SLOTS    4u
#define GPU3D_CB_SLOT     G3D_CB_MAX

static u32 cb_slot(int fragment, u32 space)
{
    if (space == SH_NV50_CB_AUX) return fragment ? GPU3D_CB_FP_AUX : GPU3D_CB_VP_AUX;
    return fragment ? GPU3D_CB_FP_USER : GPU3D_CB_VP_USER;
}

static u32 fui(float f)
{
    union { float f; u32 u; } x;
    x.f = f;
    return x.u;
}

/* Posted CPU writes through BAR1: a read back through the same mapping
 * makes them land before anything that follows (PCIe ordering: a read
 * does not pass earlier posted writes). */
static void land(const void *p, size_t n)
{
    volatile const u32 *q = (volatile const u32 *)p;
    size_t i;
    for (i = 0; i < n / 4; i += 16) (void)q[i];
    if (n >= 4) (void)q[n / 4 - 1];
}

static void m1(struct gpu3d *g, u32 mthd, u32 v)
{
    pb_method1(&g->bc.pb, S3D, mthd, v);
}

/* pushbuf/g3d.c: the method sequences, shared with the HAL */
static void init_state(struct gpu3d *g)
{
    struct g3d_bufs b;
    b.code = g->code->gpu;
    b.tls = g->tls->gpu;
    b.stack = g->stack->gpu;
    b.txc = g->txc->gpu;
    b.cb = 0;                           /* the runner binds a slot per program (gpu3d_constants) */
    g3d_init(&g->bc.pb, &b);
}

static struct nv50_bo *bo(struct nv50_core *c, u64 size, const char *what)
{
    struct nv50_bo *b = nv50_bo_new_kernel(c, size, 0);
    if (!b || !b->cpu) {
        printf("gpu3d: %s (%llu bytes): allocation FAILED\n", what, (unsigned long long)size);
        return NULL;
    }
    memset(b->cpu, 0, (size_t)size);
    return b;
}

/* A CPU-mapped VRAM buffer with PTE kind `memtype` (the BAR1 mapping
 * carries it too, so the CPU sees the bytes where the GPU does). With
 * NV50_BO_FLAG_COMPRESS in `extra`: compressed PTEs and no CPU mapping
 * (docs/history/plans/fsaa-compression-plan.md C1), contents undefined. */
static struct nv50_bo *bo_kind(struct nv50_core *c, u64 size, u32 memtype, u32 extra, const char *what)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    struct nv50_bo *b;
    nv_bool cpu = (extra & NV50_BO_FLAG_COMPRESS) == 0;
    memset(&in, 0, sizeof in);
    in.size = size;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.memtype = memtype;
    in.layout = memtype ? NV50_BO_LAYOUT_BLOCK : 0;
    in.flags = (cpu ? NV50_BO_FLAG_CPU_MAP : 0) | extra;
    if (nv50_bo_alloc(c, &in, 0, &out) != NV50_OK || !(b = nv50_bo_lookup(c, out.handle)) || (cpu && !b->cpu)) {
        printf("gpu3d: %s (%llu bytes, kind %02x, flags %x): allocation FAILED\n", what, (unsigned long long)size,
               memtype, in.flags);
        return NULL;
    }
    if (cpu) memset(b->cpu, 0, (size_t)size);
    return b;
}

int gpu3d_open(struct gpu3d *g, struct nv50_core *c)
{
    memset(g, 0, sizeof *g);
    g->core = c;
    if (bringup_chan_open(c, &g->bc)) return 1;
    if (!(g->code = bo(c, GPU3D_CODE_SIZE, "code")) || !(g->cb = bo(c, GPU3D_CB_SLOTS * GPU3D_CB_SLOT, "constants")) ||
        !(g->tls = bo(c, GPU3D_TLS_SIZE, "local memory")) || !(g->stack = bo(c, GPU3D_STACK_SIZE, "stack")) ||
        !(g->txc = bo(c, GPU3D_TXC_SIZE, "TIC/TSC tables"))) {
        gpu3d_close(g);
        return 1;
    }
    nv50_bar_flush(c);
    init_state(g);
    if (bringup_kick_wait(c, &g->bc, 2000)) {
        printf("gpu3d: 3D init: no fence\n");
        gpu3d_close(g);
        return 1;
    }
    return 0;
}

void gpu3d_close(struct gpu3d *g)
{
    struct nv50_core *c = g->core;
    u32 i;
    if (!c) return;
    for (i = 0; i < GPU3D_MAX_RT; i++)
        if (g->rt[i]) nv50_bo_free(c, g->rt[i]->handle, 0, 0);
    if (g->code) nv50_bo_free(c, g->code->handle, 0, 0);
    if (g->cb) nv50_bo_free(c, g->cb->handle, 0, 0);
    if (g->tls) nv50_bo_free(c, g->tls->handle, 0, 0);
    if (g->stack) nv50_bo_free(c, g->stack->handle, 0, 0);
    if (g->txc) nv50_bo_free(c, g->txc->handle, 0, 0);
    if (g->zeta) nv50_bo_free(c, g->zeta->handle, 0, 0);
    for (i = 0; i < GPU3D_MAX_TEX; i++)
        if (g->tex[i]) nv50_bo_free(c, g->tex[i]->handle, 0, 0);
    bringup_chan_close(c, &g->bc);
    memset(g, 0, sizeof *g);
}

/* nv50_validate_fb (state_validate.c:20-147) for linear miptrees
 * (miptree.c:237-251, 371: pitch aligned to 64, rows rounded up to a power
 * of two, at least 8, for the ROP's prefetch, PTE kind 0) or block-linear
 * ones with tile mode 0 (one 64 B x 4-row GOB per block; Mesa's kinds:
 * 0x74 for 128-bit colour, 0x70 below, 0x40 for Z32_FLOAT,
 * miptree.c nv50_mt_choose_storage_type). */
int gpu3d_targets(struct gpu3d *g, u32 n, u32 w, u32 h, u32 format, u32 bpp, u32 flags)
{
    return gpu3d_targets_ms(g, n, w, h, format, bpp, 1, flags);
}

int gpu3d_targets_ms(struct gpu3d *g, u32 n, u32 w, u32 h, u32 format, u32 bpp, u32 samples, u32 flags)
{
    struct pb *p = &g->bc.pb;
    u32 i, rows = 8, zpitch, ew, eh;
    if (n == 0 || n > GPU3D_MAX_RT) return 1;
    /* a run that stopped between its clear and its draw (a skipped
     * fixture) left the clear queued: done before its targets go, or it
     * writes freed pages (gr TRAP_PROP RT_FAULT, fb PAGE_NOT_PRESENT) */
    if ((g->rt[0] || g->zeta) && gpu3d_finish(g, 2000)) return 1;
    samples = nv50_ms_level(samples);
    if (samples > 1) flags |= GPU3D_TILED;      /* a multisampled pitch target raises RT_PITCH_WITH_MSAA */
    for (i = 0; i < GPU3D_MAX_RT; i++)
        if (g->rt[i]) {
            nv50_bo_free(g->core, g->rt[i]->handle, 0, 0);
            g->rt[i] = NULL;
        }
    if (g->zeta) {
        nv50_bo_free(g->core, g->zeta->handle, 0, 0);
        g->zeta = NULL;
    }
    if (flags & GPU3D_ZETA) flags |= GPU3D_TILED;
    g->tiled = (flags & GPU3D_TILED) != 0;
    g->ms = samples;
    g->ms_x = nv50_ms_shift_x(samples);
    g->ms_y = nv50_ms_shift_y(samples);
    ew = w << g->ms_x;                          /* the surfaces in elements (core/msaa.h) */
    eh = h << g->ms_y;
    while (rows < eh) rows <<= 1;
    g->nrt = n;
    g->w = w;
    g->h = h;
    g->format = format;
    g->bpp = bpp;
    g->pitch = (ew * bpp + 63) & ~63u;
    for (i = 0; i < n; i++) {
        g->rt[i] = g->tiled ? bo_kind(g->core, (u64)g->pitch * ((eh + 3) & ~3u),
                                      bpp == 16 ? 0x74 : g->rt_kind ? g->rt_kind : nv50_ms_kind(0x70, bpp * 8, samples), g->rt_flags,
                                      "render target")
                            : bo(g->core, (u64)g->pitch * rows, "render target");
        if (!g->rt[i]) return 1;
    }
    {
        u32 s8 = g->z_format == NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT;
        g->z_bpp = s8 ? 8 : 4;
        zpitch = (ew * g->z_bpp + 63) & ~63u;
        if ((flags & GPU3D_ZETA) &&
            !(g->zeta = bo_kind(g->core, (u64)zpitch * ((eh + 3) & ~3u),
                                nv50_ms_kind(s8 ? NV_G80_STORAGE_TYPE_Z32_S8_X24_MS1 : NV_G80_STORAGE_TYPE_Z32_MS1,
                                             s8 ? 64 : 32, samples), g->z_flags, "zeta"))) return 1;
    }
    nv50_bar_flush(g->core);

    {
        struct g3d_rt rt[GPU3D_MAX_RT];
        for (i = 0; i < n; i++) {
            rt[i].addr = g->rt[i]->gpu;
            rt[i].format = format;
            rt[i].tiled = g->tiled;
            rt[i].pitch = g->pitch;
        }
        g3d_targets(p, n, rt, w, h, g->ms_x, g->ms_y);
        g3d_zeta(p, g->zeta ? g->zeta->gpu : 0, g->z_bpp == 8 ? NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT
                                                             : NV_G80_ZETA_FORMAT_Z32_FLOAT, w, h, g->ms_x, g->ms_y);
        g3d_ms_mode(p, nv50_ms_mode(samples));
    }
    return 0;
}

void gpu3d_multisample(struct gpu3d *g, u32 enable)
{
    g3d_ms_enable(&g->bc.pb, enable);
}

/* nv50_clear (surface.c:457-562): all layers, all four components */
void gpu3d_clear(struct gpu3d *g, const float rgba[4])
{
    g3d_clear_color(&g->bc.pb, g->nrt, rgba);
}

/* nv50_program_upload (program.c:519-526) with the CPU writing the code
 * through BAR1 (BAR flush, then CODE_CB_FLUSH before the draw). Each
 * program goes to the next free place of its segment, as Mesa's code heap
 * places it (program.c:464), not over the previous one: rewriting the
 * same offset let a program run with stale instructions (the fixed-function
 * suite: a result changed between two identical draws, 2026-11-03).
 * nv50_vertprog_validate / nv50_fragprog_validate (shader_state.c:159-250)
 * and nv50_fp_linkage_validate (:556-596). The caller has waited for the
 * previous draw (gpu3d_finish) before replacing code. */
int gpu3d_programs(struct gpu3d *g, const struct sh_program *vp, const struct sh_program *fp,
                   const struct sh_nv50_linkage *lk)
{
    struct pb *p = &g->bc.pb;
    const struct sh_nv50_info *vi = &vp->nv50, *fi = &fp->nv50;
    u32 vp_off, fp_off;
    if (vp->code_words * 4 + 0x1000 > (GPU3D_FP_SEG - GPU3D_VP_SEG) || fp->code_words * 4 + 0x1000 > (1u << 19)) {
        printf("gpu3d: program too large\n");
        return 1;
    }
    {
        u32 vsz = (vp->code_words * 4 + 0xff) & ~0xffu, fsz = (fp->code_words * 4 + 0xff) & ~0xffu;
        u32 ring = 1u << 19;
        const char *e = getenv("GPU3D_CODE_RING");      /* bytes, to test reuse of code addresses */
        const char *st = getenv("GPU3D_CODE_START");    /* "vp,fp": the first programs' offsets */
        if (st && !g->draws && !g->vp_next && !g->fp_next) {
            char *end;
            g->vp_next = (u32)strtoul(st, &end, 0) & ~0xffu;
            if (*end == ',') g->fp_next = (u32)strtoul(end + 1, NULL, 0) & ~0xffu;
        }
        if (e && strtoul(e, NULL, 0) >= 0x2000 && strtoul(e, NULL, 0) <= ring) ring = (u32)strtoul(e, NULL, 0);
        if (g->vp_next + vsz + 0x1000 > ring) g->vp_next = 0;
        if (g->fp_next + fsz + 0x1000 > ring) g->fp_next = 0;
        vp_off = g->vp_next;
        fp_off = g->fp_next;
        if (getenv("GPU3D_TRACE"))
            printf("gpu3d: vp at 0x%05x (%u words, %u gprs), fp at 0x%05x (%u words, %u gprs)\n", (unsigned)vp_off,
                   (unsigned)vp->code_words, (unsigned)vp->nv50.gpr_count, (unsigned)fp_off, (unsigned)fp->code_words,
                   (unsigned)fp->nv50.gpr_count);
        g->vp_next += vsz;
        g->fp_next += fsz;
    }
    memcpy((u8 *)g->code->cpu + GPU3D_VP_SEG + vp_off, vp->code, vp->code_words * 4);
    memcpy((u8 *)g->code->cpu + GPU3D_FP_SEG + fp_off, fp->code, fp->code_words * 4);
    land((u8 *)g->code->cpu + GPU3D_VP_SEG + vp_off, vp->code_words * 4);
    land((u8 *)g->code->cpu + GPU3D_FP_SEG + fp_off, fp->code_words * 4);
    nv50_bar_flush(g->core);

    g3d_programs(p, vi, vp_off, fi, fp_off, lk);
    return 0;
}

/* CB_DEF_ADDRESS / SET_PROGRAM_CB (shader_state.c:44-106, screen.c:522-540),
 * data in-band with CB_ADDR and a non-incrementing CB_DATA(0) packet
 * (transfer.c nv50_cb_bo_push). */
void gpu3d_constants(struct gpu3d *g, int fragment, u32 space, const float (*v)[4], u32 nvec4)
{
    struct pb *p = &g->bc.pb;
    u32 buf = cb_slot(fragment, space);
    u32 size = (nvec4 * 16 + 255) & ~255u, words;
    const u32 *src = (const u32 *)v;
    if (size == 0) size = 256;
    if (size > GPU3D_CB_SLOT) size = GPU3D_CB_SLOT;
    words = size / 4;
    g3d_cb_bind(p, buf, g->cb->gpu + (u64)buf * GPU3D_CB_SLOT, size, fragment, space);
    g3d_cb_data(p, buf, 0, src, nvec4 * 4 < words ? nvec4 * 4 : words, words);
}

/* word `word` of the constant buffer as memory holds it (after a fence) */
float gpu3d_cb_word(const struct gpu3d *g, int fragment, u32 space, u32 word)
{
    u32 buf = cb_slot(fragment, space);
    float f;
    memcpy(&f, (const u8 *)g->cb->cpu + (u64)buf * GPU3D_CB_SLOT + (word & 0x3fffu) * 4u, 4);
    return f;
}

/* nv50_create_texture_view (tex.c:96-215) and nv50_sampler_state_create
 * (state.c:492-585) for RGBA32F; CPU writes, then TIC_FLUSH / TSC_FLUSH and
 * TEX_CACHE_CTL (tex.c:299-302, 364, 444; INFERRED for CPU writes). */
int gpu3d_texture(struct gpu3d *g, u32 unit, const struct sh_texture *t, char *why, size_t whylen)
{
    static const u32 wrap[4] = { NV_G80_TSC_WRAP_WRAP, NV_G80_TSC_WRAP_CLAMP_TO_EDGE, NV_G80_TSC_WRAP_MIRROR,
                                 NV_G80_TSC_WRAP_BORDER };       /* SH_ADDR_WRAP, CLAMP, MIRROR, BORDER */
    struct pb *p = &g->bc.pb;
    u32 tic[8], tsc[8], x, y, f, pitch, faces = 1, size, i;
    u8 *dst;
    if (unit >= GPU3D_MAX_TEX) { snprintf(why, whylen, "texture unit %u", unit); return 1; }
    if (t->depth_mode && t->target != IR_TEX_2D && t->target != IR_TEX_1D) {
        snprintf(why, whylen, "a depth cube map or volume");
        return 1;
    }
    if (t->target == IR_TEX_CUBE || t->target == IR_TEX_3D) {
        if (t->width > 4 || t->height > 4) { snprintf(why, whylen, "cube faces / volume slices above 4x4"); return 1; }
        if (t->target == IR_TEX_3D && (t->depth < 1 || t->depth > 4)) { snprintf(why, whylen, "volume depth above 4"); return 1; }
        /* one 64 B x 4-row GOB per face or slice: cube tile mode 0 (faces
         * 256 B apart), volume tile mode 0x200 (miptree.c
         * nv50_tex_choose_tile_dims: 4 GOBs deep, the slices 256 B apart
         * inside one block) */
        faces = t->target == IR_TEX_CUBE ? 6 : t->depth;
        pitch = 64;
        size = t->target == IR_TEX_CUBE ? 6 * 256 : 4 * 256;
    } else if (t->depth_mode) {
        /* a depth texture: its depths (texel x) as R32_FLOAT, which the TSC's
         * compare takes (gl-gpu gdepth, docs/hw/3d.md "Depth compare") */
        pitch = (t->width * 4 + 63) & ~63u;
        size = pitch * t->height;
    } else {
        pitch = (t->width * 16 + 63) & ~63u;
        size = pitch * t->height;
    }
    if (g->tex[unit]) nv50_bo_free(g->core, g->tex[unit]->handle, 0, 0);   /* keeping them changed nothing (2026-11-03) */
    /* block-linear needs a tiled kind: on memtype 0 the texture unit traps
     * TRAP_TEXTURE LINEAR_MISMATCH (seen 2026-11-03); Mesa's kind for
     * 128-bit colour is 0x74 (miptree.c nv50_mt_choose_storage_type) */
    if (!(g->tex[unit] = bo_kind(g->core, size < 4096 ? 4096 : size,
                                 t->target == IR_TEX_CUBE || t->target == IR_TEX_3D ? 0x74 : 0, 0, "texture"))) {
        snprintf(why, whylen, "texture allocation");
        return 1;
    }
    dst = (u8 *)g->tex[unit]->cpu;
    for (f = 0; f < faces; f++)
        for (y = 0; y < t->height; y++)
            for (x = 0; x < t->width; x++) {
                const float *s = t->texels + 4u * ((f * t->height + y) * t->width + x);
                if (t->depth_mode) memcpy(dst + y * pitch + x * 4, s, 4);
                else memcpy(dst + f * 256 + y * pitch + x * 16, s, 16);
            }

    tic[0] = (NV_TIC_0_COMPONENTS_SIZES_R32_G32_B32_A32 << NV_TIC_0_COMPONENTS_SIZES__SHIFT) |
             (NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_R_DATA_TYPE__SHIFT) | (NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_G_DATA_TYPE__SHIFT) |
             (NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_B_DATA_TYPE__SHIFT) | (NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_A_DATA_TYPE__SHIFT) |
             (NV_G80_TIC_SOURCE_R << NV_TIC_0_X_SOURCE__SHIFT) | (NV_G80_TIC_SOURCE_G << NV_TIC_0_Y_SOURCE__SHIFT) |
             (NV_G80_TIC_SOURCE_B << NV_TIC_0_Z_SOURCE__SHIFT) | (NV_G80_TIC_SOURCE_A << NV_TIC_0_W_SOURCE__SHIFT);
    if (t->depth_mode) {
        /* Mesa's L32_FLOAT, I32_FLOAT, A32_FLOAT rows: the depth modes */
        u32 r = NV_G80_TIC_SOURCE_R, z = NV_G80_TIC_SOURCE_ZERO, a = t->depth_mode == SH_DEPTH_ALPHA;
        u32 w = t->depth_mode == SH_DEPTH_LUMINANCE ? NV_G80_TIC_SOURCE_ONE_FLOAT : r;
        tic[0] = (NV_TIC_0_COMPONENTS_SIZES_R32 << NV_TIC_0_COMPONENTS_SIZES__SHIFT) |
                 (NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_R_DATA_TYPE__SHIFT) | (NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_G_DATA_TYPE__SHIFT) |
                 (NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_B_DATA_TYPE__SHIFT) | (NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_A_DATA_TYPE__SHIFT) |
                 ((a ? z : r) << NV_TIC_0_X_SOURCE__SHIFT) | ((a ? z : r) << NV_TIC_0_Y_SOURCE__SHIFT) |
                 ((a ? z : r) << NV_TIC_0_Z_SOURCE__SHIFT) | (w << NV_TIC_0_W_SOURCE__SHIFT);
    }
    tic[1] = (u32)g->tex[unit]->gpu;
    tic[2] = 0x00001000u | NV_TIC_2_BORDER_SOURCE_COLOR | NV_TIC_2_NORMALIZED_COORDS | (u32)(g->tex[unit]->gpu >> 32);
    if (t->target == IR_TEX_CUBE) {
        tic[2] |= NV_TIC_2_TEXTURE_TYPE_CUBEMAP | NV_TIC_2_LAYOUT_BLOCKLINEAR;   /* GOBs per block 1 x 1 x 1 */
        tic[3] = 0x00300000;
        tic[4] = 0x80000000u | t->width;
        tic[5] = t->height | 1u << 16;                                    /* depth = layers / 6 */
        tic[6] = 0x03000000;
        tic[7] = 0;
    } else if (t->target == IR_TEX_3D) {
        tic[2] |= NV_TIC_2_TEXTURE_TYPE_THREE_D | NV_TIC_2_LAYOUT_BLOCKLINEAR | NV_TIC_2_GOBS_PER_BLOCK_DEPTH_FOUR;
        tic[3] = 0x00300000;
        tic[4] = 0x80000000u | t->width;
        tic[5] = t->height | t->depth << 16;
        tic[6] = 0x03000000;
        tic[7] = 0;
    } else {
        tic[2] |= NV_TIC_2_LAYOUT_PITCH | NV_TIC_2_TEXTURE_TYPE_TWO_D_NO_MIPMAP;
        tic[3] = pitch;
        tic[4] = t->width;
        tic[5] = 1u << 16 | t->height;
        tic[6] = tic[7] = 0;
    }
    if (t->target == IR_TEX_CUBE)
        /* D3D9 cube maps filter within a face, clamped (no seamless
         * filtering; sampler.c sample_cube): the address modes do not apply */
        tsc[0] = 0x00026000u | NV_G80_TSC_WRAP_CLAMP_TO_EDGE << NV_TSC_0_ADDRESS_U__SHIFT |
                 NV_G80_TSC_WRAP_CLAMP_TO_EDGE << NV_TSC_0_ADDRESS_V__SHIFT |
                 NV_G80_TSC_WRAP_CLAMP_TO_EDGE << NV_TSC_0_ADDRESS_P__SHIFT;
    else
        tsc[0] = 0x00026000u | wrap[t->address[0] & 3] << NV_TSC_0_ADDRESS_U__SHIFT |
                 wrap[t->address[1] & 3] << NV_TSC_0_ADDRESS_V__SHIFT | wrap[t->address[2] & 3] << NV_TSC_0_ADDRESS_P__SHIFT;
    tsc[1] = (t->filter == SH_FILTER_LINEAR ? NV_TSC_1_MAG_FILTER_LINEAR | NV_TSC_1_MIN_FILTER_LINEAR
                                            : NV_TSC_1_MAG_FILTER_NEAREST | NV_TSC_1_MIN_FILTER_NEAREST) |
             NV_TSC_1_MIP_FILTER_NONE;
    tsc[2] = tsc[3] = 0;
    for (i = 0; i < 4; i++) tsc[4 + i] = fui(t->border[i]);
    if (t->depth_mode) {
        /* the compare (enum ir_cmp as the TSC's function, GL's number & 7:
         * NEVER 0, LESS 1, EQUAL 2, LEQUAL 3, GREATER 4, NOTEQUAL 5, GEQUAL
         * 6); the border depth in every component, since the swizzle picks
         * the border's component by its output channel */
        static const u32 func[IR_CMP_COUNT] = { 0, 4, 2, 6, 1, 5, 3 };    /* NONE GT EQ GE LT NE LE */
        if (t->compare != IR_CMP_NONE && t->compare < IR_CMP_COUNT)
            tsc[0] |= NV_TSC_0_DEPTH_COMPARE | func[t->compare] << NV_TSC_0_DEPTH_COMPARE_FUNC__SHIFT;
        for (i = 0; i < 4; i++) tsc[4 + i] = fui(t->border[0]);
    }
    memcpy((u8 *)g->txc->cpu + 32 * unit, tic, 32);
    memcpy((u8 *)g->txc->cpu + GPU3D_TSC_OFF + 32 * unit, tsc, 32);
    land(dst, size);
    land((u8 *)g->txc->cpu + 32 * unit, 32);
    land((u8 *)g->txc->cpu + GPU3D_TSC_OFF + 32 * unit, 32);
    nv50_bar_flush(g->core);

    g3d_tex_flush(p);
    g3d_tex_bind(p, 2, unit, unit, unit);                             /* fragment stage */
    return 0;
}

void gpu3d_isa_flags(struct gpu3d *g, u32 flags)
{
    pb_space(&g->bc.pb, 2);
    m1(g, NV50_3D_ISA_FLAGS, flags);
}

void gpu3d_point_size(struct gpu3d *g, float size)
{
    pb_space(&g->bc.pb, 2);
    m1(g, NV50_3D_POINT_SIZE, fui(size));
}

void gpu3d_clear_depth(struct gpu3d *g, float z)
{
    if (g->zeta) g3d_clear_depth(&g->bc.pb, z);
}

/* The blitter's immediate mode (surface.c:1457-1481): per vertex every
 * other attribute first, attribute 0 last (INFERRED: the write that
 * completes attribute 0 emits the vertex, as glVertex). */
void gpu3d_draw(struct gpu3d *g, u32 prim, const struct gpu3d_vertex *v, u32 nv, u32 nattr)
{
    struct pb *p = &g->bc.pb;
    u32 i, a, c;
    if (nattr == 0) nattr = 1;
    pb_space(p, 4);
    m1(g, NV50_3D_VERTEX_BEGIN_GL, prim);
    for (i = 0; i < nv; i++) {
        pb_space(p, 4 * nattr + 4);
        if (nattr > 1) {
            pb_begin(p, S3D, NV50_3D_VTX_ATTR_4F_X(1), 4 * (nattr - 1));
            for (a = 1; a < nattr; a++)
                for (c = 0; c < 4; c++) pb_push(p, fui(v[i].a[a][c]));
        }
        pb_begin(p, S3D, NV50_3D_VTX_ATTR_4F_X(0), 4);
        for (c = 0; c < 4; c++) pb_push(p, fui(v[i].a[0][c]));
    }
    pb_space(p, 2);
    m1(g, NV50_3D_VERTEX_END_GL, 0);
    g->draws++;
}

/* The push buffer's fence is Mesa's (screen.c:384-392): QUERY_GET from the
 * colour ROP, so it lands after the draws before it have been written.
 * INFERRED: the render targets can then be read through BAR1 (Mesa copies
 * them out with M2MF instead, transfer.c:419-465). */
int gpu3d_finish(struct gpu3d *g, u32 timeout_ms)
{
    return bringup_kick_wait(g->core, &g->bc, timeout_ms);
}

/* byte offset of (x, y) in a surface: pitch-linear, or block-linear with
 * tile mode 0 (64 B x 4-row GOBs, row-major, linear inside a GOB:
 * resource.h NV50_TILE_SIZE_*, INFERRED inside the GOB for Tesla) */
static size_t surf_off(u32 tiled, u32 pitch, u32 bpp, u32 x, u32 y)
{
    if (!tiled) return (size_t)y * pitch + (size_t)x * bpp;
    return ((size_t)(y / 4) * (pitch / 64) + (x * bpp) / 64) * 256 + (y % 4) * 64 + (x * bpp) % 64;
}

size_t gpu3d_tiled_off(u32 pitch, u32 bpp, u32 x, u32 y)
{
    return surf_off(1, pitch, bpp, x, y);
}

const void *gpu3d_pixel(const struct gpu3d *g, u32 rt, u32 x, u32 y)
{
    return (const u8 *)g->rt[rt]->cpu + surf_off(g->tiled, g->pitch, g->bpp, x, y);
}

float gpu3d_depth(const struct gpu3d *g, u32 x, u32 y)
{
    float z;
    if (!g->zeta || !g->zeta->cpu) return 0.0f;
    memcpy(&z, (const u8 *)g->zeta->cpu + surf_off(1, ((g->w << g->ms_x) * g->z_bpp + 63) & ~63u, g->z_bpp, x, y), 4);
    return z;
}
