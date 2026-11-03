/*
 * gpu3d.c - see gpu3d.h. Mesa references are to
 * ref/mesa/src/gallium/drivers/nouveau/nv50/nv50_<file>.c ("screen.c:456"),
 * method names to core/hw/nv50_3d.h (rnndb g80_3d.xml).
 */
#include "gpu3d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S3D NV50_SUBCH_3D

/* Buffers as Mesa sizes them (screen.c:835-894): code segments per stage at
 * stage << 19 plus a 4 KiB pad (the GP prefetches past the end); TLS for 4
 * temporaries per thread (64 B) and the stack for 8 TPs x 2 MPs (0x1540 =
 * 0xf30f00ff on this card), 32 warps of 32 threads. */
#define GPU3D_CODE_SIZE   ((3u << 19) + 0x1000u)
#define GPU3D_VP_SEG      (0u << 19)
#define GPU3D_FP_SEG      (2u << 19)
#define GPU3D_TLS_SIZE    (64u * 8u * 2u * 32u * 32u)        /* 1 MiB */
#define GPU3D_TLS_LOG     3u                                 /* log2(64 / 8) */
#define GPU3D_STACK_SIZE  (8u * 2u * 32u * 64u * 8u)         /* 256 KiB */
#define GPU3D_STACK_LOG   4u
/* constant buffers: 64 KiB each, buffer index = slot */
#define GPU3D_CB_VP_USER  0u
#define GPU3D_CB_FP_USER  1u
#define GPU3D_CB_FP_AUX   2u
#define GPU3D_CB_SLOTS    3u
#define GPU3D_CB_SLOT     0x10000u
/* TIC and TSC tables, 2048 entries of 32 bytes each (screen.c:573-581) */
#define GPU3D_TXC_SIZE    0x20000u
#define GPU3D_TSC_OFF     0x10000u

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

static void addr2(struct gpu3d *g, u32 mthd, gpu_addr a, u32 n_more)
{
    pb_begin(&g->bc.pb, S3D, mthd, 2 + n_more);
    pb_push64(&g->bc.pb, a);
}

/* screen.c:456-646 after the part pb_nv50_hwctx already does (:414-455),
 * plus the always-off units of shader_state.c:675-683 and
 * state_validate.c:374-428. */
static void init_state(struct gpu3d *g)
{
    struct pb *p = &g->bc.pb;
    u32 i;
    pb_space(p, 160);
    m1(g, NV50_3D_UNK1400_LANES, 0xf);
    m1(g, NV50_3D_WATCHDOG_TIMER, 0x18);             /* a stuck program is killed (rule 7) */
    m1(g, NV50_3D_ZETA_COMP_ENABLE, 0);              /* memtype 0: no compression */
    pb_begin(p, S3D, NV50_3D_RT_COMP_ENABLE(0), 8);
    for (i = 0; i < 8; i++) pb_push(p, 0);
    m1(g, NV50_3D_RT_CONTROL, 1);
    m1(g, NV50_3D_CSAA_ENABLE, 0);
    m1(g, NV50_3D_MULTISAMPLE_ENABLE, 0);
    m1(g, NV50_3D_MULTISAMPLE_MODE, NV50_3D_MULTISAMPLE_MODE_1X1);
    m1(g, NV50_3D_MULTISAMPLE_CTRL, 0);
    m1(g, NV50_3D_BLEND_SEPARATE_ALPHA, 1);
    m1(g, NV50_3D_SCREEN_Y_CONTROL, 0);              /* window row 0 = first row in memory */
    pb_begin(p, S3D, NV50_3D_WINDOW_OFFSET_X, 2);
    pb_push(p, 0);
    pb_push(p, 0);
    m1(g, NV50_3D_ZCULL_REGION, 0x3f);               /* none */
    addr2(g, NV50_3D_VP_ADDRESS_HIGH, g->code->gpu + GPU3D_VP_SEG, 0);
    addr2(g, NV50_3D_FP_ADDRESS_HIGH, g->code->gpu + GPU3D_FP_SEG, 0);
    addr2(g, NV50_3D_LOCAL_ADDRESS_HIGH, g->tls->gpu, 1);
    pb_push(p, GPU3D_TLS_LOG);
    addr2(g, NV50_3D_STACK_ADDRESS_HIGH, g->stack->gpu, 1);
    pb_push(p, GPU3D_STACK_LOG);
    for (i = 0; i < 3; i++) m1(g, NV50_3D_TEX_LIMITS(i), 0x54);
    addr2(g, NV50_3D_TIC_ADDRESS_HIGH, g->txc->gpu, 1);
    pb_push(p, 2047);
    addr2(g, NV50_3D_TSC_ADDRESS_HIGH, g->txc->gpu + GPU3D_TSC_OFF, 1);
    pb_push(p, 2047);
    m1(g, NV50_3D_LINKED_TSC, 0);
    m1(g, NV50_3D_CLIP_RECTS_EN, 0);
    m1(g, NV50_3D_CLIP_RECTS_MODE, NV50_3D_CLIP_RECTS_MODE_INSIDE_ANY);
    pb_begin(p, S3D, NV50_3D_CLIP_RECT_HORIZ(0), 16);
    for (i = 0; i < 16; i++) pb_push(p, 0);
    m1(g, NV50_3D_CLIPID_ENABLE, 0);
    pb_begin(p, S3D, NV50_3D_DEPTH_RANGE_NEAR(0), 2);
    pb_push(p, fui(0.0f));
    pb_push(p, fui(1.0f));
    m1(g, NV50_3D_CLEAR_FLAGS, NV50_3D_CLEAR_FLAGS_CLEAR_RECT_VIEWPORT);
    m1(g, NV50_3D_SCISSOR_ENABLE(0), 1);             /* scissors do the x/y clipping (screen.c:617) */
    m1(g, NV50_3D_RASTERIZE_ENABLE, 1);
    m1(g, NV50_3D_POINT_RASTER_RULES, 0);            /* OGL */
    m1(g, NV50_3D_EDGEFLAG, 1);
    m1(g, NV50_3D_VB_ELEMENT_BASE, 0);
    m1(g, NV50_3D_VERTEX_ID_BASE, 0);
    m1(g, NV50_3D_UNK0FDC, 1);
    m1(g, NV50_3D_UNK19C0, 1);
    m1(g, NV50_3D_STRMOUT_ENABLE, 0);
    m1(g, NV50_3D_STRMOUT_PRIMITIVE_LIMIT, 0);
    m1(g, NV50_3D_STRMOUT_PARAMS_LATCH, 1);
    m1(g, NV50_3D_CLIP_DISTANCE_ENABLE, 0);
    m1(g, NV50_3D_CLIP_DISTANCE_MODE, 0);
    pb_begin(p, S3D, NV50_3D_MSAA_MASK(0), 4);
    for (i = 0; i < 4; i++) pb_push(p, 0xffff);

    /* a plain draw (state.c:117-435, the blitter srf.c:1174-1228) */
    pb_space(p, 120);
    m1(g, NV50_3D_BLEND_ENABLE_COMMON, 1);
    m1(g, NV50_3D_COLOR_MASK_COMMON, 1);
    m1(g, NV50_3D_BLEND_ENABLE(0), 0);
    m1(g, NV50_3D_LOGIC_OP_ENABLE, 0);
    m1(g, NV50_3D_COLOR_MASK(0), 0x1111);
    m1(g, NV50_3D_SHADE_MODEL, NV50_3D_SHADE_MODEL_SMOOTH);
    m1(g, NV50_3D_PROVOKING_VERTEX_LAST, 0);         /* D3D: flat takes the first vertex */
    m1(g, NV50_3D_VERTEX_TWO_SIDE_ENABLE, 0);
    m1(g, NV50_3D_FRAG_COLOR_CLAMP_EN, 0);           /* float outputs unclamped */
    m1(g, NV50_3D_LINE_WIDTH, fui(1.0f));
    m1(g, NV50_3D_LINE_SMOOTH_ENABLE, 0);
    m1(g, NV50_3D_LINE_STIPPLE_ENABLE, 0);
    m1(g, NV50_3D_POINT_SIZE, fui(1.0f));
    m1(g, NV50_3D_POINT_SPRITE_ENABLE, 0);
    m1(g, NV50_3D_POINT_SMOOTH_ENABLE, 0);
    for (i = 0; i < 8; i++) m1(g, NV50_3D_POINT_COORD_REPLACE_MAP(i), 0);
    pb_begin(p, S3D, NV50_3D_POLYGON_MODE_FRONT, 3);
    pb_push(p, NV50_3D_POLYGON_MODE_FRONT_FILL);
    pb_push(p, NV50_3D_POLYGON_MODE_BACK_FILL);
    pb_push(p, 0);
    pb_begin(p, S3D, NV50_3D_CULL_FACE_ENABLE, 3);
    pb_push(p, 0);
    pb_push(p, NV50_3D_FRONT_FACE_CCW);
    pb_push(p, NV50_3D_CULL_FACE_BACK);
    m1(g, NV50_3D_POLYGON_STIPPLE_ENABLE, 0);
    pb_begin(p, S3D, NV50_3D_POLYGON_OFFSET_POINT_ENABLE, 3);
    pb_push(p, 0);
    pb_push(p, 0);
    pb_push(p, 0);
    m1(g, NV50_3D_DEPTH_CLIP_NEGATIVE_Z, 1);         /* D3D: z clipped to [0, 1] */
    m1(g, NV50_3D_PIXEL_CENTER_INTEGER, 0);
    m1(g, NV50_3D_DEPTH_WRITE_ENABLE, 0);
    m1(g, NV50_3D_DEPTH_TEST_ENABLE, 0);
    m1(g, NV50_3D_DEPTH_BOUNDS_EN, 0);
    m1(g, NV50_3D_STENCIL_ENABLE, 0);
    m1(g, NV50_3D_STENCIL_TWO_SIDE_ENABLE, 0);
    m1(g, NV50_3D_ALPHA_TEST_ENABLE, 0);
    m1(g, NV50_3D_ISA_FLAGS, NV50_3D_ISA_FLAGS_MUL_ZERO_WINS);   /* backend README section 2 */

    /* positions in window pixels: the blitter's way (srf.c:1424-1429) */
    m1(g, NV50_3D_VIEWPORT_TRANSFORM_EN, 0);
    m1(g, NV50_3D_VIEW_VOLUME_CLIP_CTRL, 0x1);

    /* immediate-mode attributes only: every attribute "constant", i.e. the
     * latest VTX_ATTR value, no fetch (vbo.c:138-142, 325-359) */
    pb_space(p, 60);
    pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_ATTRIB(0), 16);
    for (i = 0; i < 16; i++) pb_push(p, 0x7e080010);  /* FLOAT, 32_32_32_32, CONST */
    for (i = 0; i < 16; i++) m1(g, NV50_3D_VERTEX_ARRAY_FETCH(i), 0);
    pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_PER_INSTANCE(0), 16);
    for (i = 0; i < 16; i++) pb_push(p, 0);

    /* program-independent linkage methods (shader_state.c:556-596) */
    m1(g, NV50_3D_VP_GP_BUILTIN_ATTR_EN, 0);
    m1(g, NV50_3D_SEMANTIC_PRIM_ID, 0);
    m1(g, NV50_3D_SEMANTIC_VIEWPORT, 0);
    m1(g, NV50_3D_LAYER, 0);
    m1(g, NV50_3D_GP_ENABLE, 0);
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
 * carries it too, so the CPU sees the bytes where the GPU does). */
static struct nv50_bo *bo_kind(struct nv50_core *c, u64 size, u32 memtype, const char *what)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    struct nv50_bo *b;
    memset(&in, 0, sizeof in);
    in.size = size;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.memtype = memtype;
    in.layout = memtype ? NV50_BO_LAYOUT_BLOCK : 0;
    in.flags = NV50_BO_FLAG_CPU_MAP;
    if (nv50_bo_alloc(c, &in, 0, &out) != NV50_OK || !(b = nv50_bo_lookup(c, out.handle)) || !b->cpu) {
        printf("gpu3d: %s (%llu bytes, kind %02x): allocation FAILED\n", what, (unsigned long long)size, memtype);
        return NULL;
    }
    memset(b->cpu, 0, (size_t)size);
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
    struct pb *p = &g->bc.pb;
    u32 i, rows = 8, zpitch;
    if (n == 0 || n > GPU3D_MAX_RT) return 1;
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
    while (rows < h) rows <<= 1;
    g->nrt = n;
    g->w = w;
    g->h = h;
    g->format = format;
    g->bpp = bpp;
    g->pitch = (w * bpp + 63) & ~63u;
    for (i = 0; i < n; i++) {
        g->rt[i] = g->tiled ? bo_kind(g->core, (u64)g->pitch * ((h + 3) & ~3u), bpp == 16 ? 0x74 : 0x70, "render target")
                            : bo(g->core, (u64)g->pitch * rows, "render target");
        if (!g->rt[i]) return 1;
    }
    zpitch = (w * 4 + 63) & ~63u;
    if ((flags & GPU3D_ZETA) && !(g->zeta = bo_kind(g->core, (u64)zpitch * ((h + 3) & ~3u), 0x40, "zeta"))) return 1;
    nv50_bar_flush(g->core);

    pb_space(p, 20 + 10 * n);
    m1(g, NV50_3D_RT_CONTROL, 0x0fac6880u | n);       /* (076543210 << 4) | n: RT i -> output i */
    pb_begin(p, S3D, NV50_3D_SCREEN_SCISSOR_HORIZ, 2);
    pb_push(p, w << 16);
    pb_push(p, h << 16);
    for (i = 0; i < n; i++) {
        addr2(g, NV50_3D_RT_ADDRESS_HIGH(i), g->rt[i]->gpu, 3);
        pb_push(p, format);
        pb_push(p, 0);                               /* RT_BLOCK_DIMENSIONS: tile mode 0 (or pitch) */
        pb_push(p, 0);                               /* RT_LAYER_STRIDE */
        pb_begin(p, S3D, NV50_3D_RT_HORIZ(i), 2);
        pb_push(p, g->tiled ? w : NV50_3D_RT_HORIZ_LAYOUT_PITCH | g->pitch);
        pb_push(p, h);
    }
    m1(g, NV50_3D_RT_ARRAY_MODE, 0);
    if (g->zeta) {
        pb_space(p, 24);
        addr2(g, NV50_3D_ZETA_ADDRESS_HIGH, g->zeta->gpu, 3);
        pb_push(p, NV_G80_ZETA_FORMAT_Z32_FLOAT);
        pb_push(p, 0);                               /* ZETA_BLOCK_DIMENSIONS: tile mode 0 */
        pb_push(p, 0);                               /* ZETA_LAYER_STRIDE */
        m1(g, NV50_3D_ZETA_ENABLE, 1);
        pb_begin(p, S3D, NV50_3D_ZETA_HORIZ, 3);
        pb_push(p, w);
        pb_push(p, h);
        pb_push(p, 1u << 16 | 1);                    /* ZETA_ARRAY_MODE: one layer (state_validate.c:111) */
        m1(g, NV50_3D_DEPTH_TEST_ENABLE, 1);
        m1(g, NV50_3D_DEPTH_TEST_FUNC, NV50_3D_DEPTH_TEST_FUNC_ALWAYS);
        m1(g, NV50_3D_DEPTH_WRITE_ENABLE, 1);
    } else {
        m1(g, NV50_3D_ZETA_ENABLE, 0);
        m1(g, NV50_3D_DEPTH_TEST_ENABLE, 0);
        m1(g, NV50_3D_DEPTH_WRITE_ENABLE, 0);
    }
    pb_begin(p, S3D, NV50_3D_VIEWPORT_HORIZ(0), 2);  /* the clear rectangle (CLEAR_RECT_VIEWPORT) */
    pb_push(p, w << 16);
    pb_push(p, h << 16);
    pb_begin(p, S3D, NV50_3D_SCISSOR_HORIZ(0), 2);   /* draws: the whole target */
    pb_push(p, w << 16);
    pb_push(p, h << 16);
    return 0;
}

/* nv50_clear (surface.c:457-562): all layers, all four components */
void gpu3d_clear(struct gpu3d *g, const float rgba[4])
{
    struct pb *p = &g->bc.pb;
    u32 i;
    pb_space(p, 16 + 2 * g->nrt);
    m1(g, NV50_3D_RT_ARRAY_MODE, 512);
    pb_begin(p, S3D, NV50_3D_CLEAR_COLOR(0), 4);
    for (i = 0; i < 4; i++) pb_push(p, fui(rgba[i]));
    for (i = 0; i < g->nrt; i++) m1(g, NV50_3D_CLEAR_BUFFERS, 0x3cu | i << 6);
    m1(g, NV50_3D_RT_ARRAY_MODE, 0);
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
    u32 i, vp_off, fp_off;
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

    pb_space(p, 60);
    m1(g, NV50_3D_CODE_CB_FLUSH, 0);
    pb_begin(p, S3D, NV50_3D_VP_ATTR_EN(0), 2);
    pb_push(p, vi->vp_attr_en[0]);
    pb_push(p, vi->vp_attr_en[1]);
    m1(g, NV50_3D_VP_REG_ALLOC_RESULT, vi->vp_result_count);
    m1(g, NV50_3D_VP_REG_ALLOC_TEMP, vi->gpr_count);
    m1(g, NV50_3D_VP_START_ID, vp_off);
    m1(g, NV50_3D_FP_REG_ALLOC_TEMP, fi->gpr_count);
    m1(g, NV50_3D_FP_RESULT_COUNT, fi->fp_result_count);
    m1(g, NV50_3D_FP_CONTROL, fi->fp_control);
    m1(g, NV50_3D_FP_CTRL_UNK196C, fi->fp_ctrl_196c);
    m1(g, NV50_3D_FP_START_ID, fp_off);
    m1(g, NV50_3D_VP_RESULT_MAP_SIZE, lk->result_map_size);
    pb_begin(p, S3D, NV50_3D_VP_RESULT_MAP(0), lk->result_map_words);
    for (i = 0; i < lk->result_map_words; i++) pb_push(p, lk->result_map[i]);
    pb_begin(p, S3D, NV50_3D_GP_VIEWPORT_ID_ENABLE, 5);
    pb_push(p, 0);                                   /* GP_VIEWPORT_ID_ENABLE */
    pb_push(p, lk->semantic_color);                  /* SEMANTIC_COLOR */
    pb_push(p, 4);                                   /* SEMANTIC_CLIP: (0 << 8) | 4 */
    pb_push(p, 0);                                   /* SEMANTIC_LAYER */
    pb_push(p, lk->semantic_ptsz);                   /* SEMANTIC_PTSZ */
    m1(g, NV50_3D_FP_INTERPOLANT_CTRL, lk->fp_interp);
    pb_begin(p, S3D, NV50_3D_NOPERSPECTIVE_BITMAP(0), 4);
    for (i = 0; i < 4; i++) pb_push(p, lk->noperspective[i]);
    return 0;
}

/* CB_DEF_ADDRESS / SET_PROGRAM_CB (shader_state.c:44-106, screen.c:522-540),
 * data in-band with CB_ADDR and a non-incrementing CB_DATA(0) packet
 * (transfer.c nv50_cb_bo_push). */
void gpu3d_constants(struct gpu3d *g, int fragment, u32 space, const float (*v)[4], u32 nvec4)
{
    struct pb *p = &g->bc.pb;
    u32 buf = !fragment ? GPU3D_CB_VP_USER : space == SH_NV50_CB_AUX ? GPU3D_CB_FP_AUX : GPU3D_CB_FP_USER;
    u32 size = (nvec4 * 16 + 255) & ~255u, words, w, chunk;
    const u32 *src = (const u32 *)v;
    if (size == 0) size = 256;
    if (size > GPU3D_CB_SLOT) size = GPU3D_CB_SLOT;
    words = size / 4;
    pb_space(p, 8);
    addr2(g, NV50_3D_CB_DEF_ADDRESS_HIGH, g->cb->gpu + (u64)buf * GPU3D_CB_SLOT, 1);
    pb_push(p, buf << 16 | (size & 0xffff));
    m1(g, NV50_3D_SET_PROGRAM_CB, buf << 12 | space << 8 | (fragment ? 0x30u : 0x00u) | 1);
    for (w = 0; w < words; w += chunk) {
        u32 k;
        chunk = words - w > 1024 ? 1024 : words - w;
        pb_space(p, chunk + 4);
        m1(g, NV50_3D_CB_ADDR, w << 8 | buf);
        pb_begin_ni(p, S3D, NV50_3D_CB_DATA(0), chunk);
        for (k = 0; k < chunk; k++) pb_push(p, w + k < nvec4 * 4 ? src[w + k] : 0);
    }
}

/* word `word` of the constant buffer as memory holds it (after a fence) */
float gpu3d_cb_word(const struct gpu3d *g, int fragment, u32 space, u32 word)
{
    u32 buf = !fragment ? GPU3D_CB_VP_USER : space == SH_NV50_CB_AUX ? GPU3D_CB_FP_AUX : GPU3D_CB_FP_USER;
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
    } else {
        pitch = (t->width * 16 + 63) & ~63u;
        size = pitch * t->height;
    }
    if (g->tex[unit]) nv50_bo_free(g->core, g->tex[unit]->handle, 0, 0);   /* keeping them changed nothing (2026-11-03) */
    /* block-linear needs a tiled kind: on memtype 0 the texture unit traps
     * TRAP_TEXTURE LINEAR_MISMATCH (seen 2026-11-03); Mesa's kind for
     * 128-bit colour is 0x74 (miptree.c nv50_mt_choose_storage_type) */
    if (!(g->tex[unit] = bo_kind(g->core, size < 4096 ? 4096 : size, t->target != IR_TEX_2D ? 0x74 : 0, "texture"))) {
        snprintf(why, whylen, "texture allocation");
        return 1;
    }
    dst = (u8 *)g->tex[unit]->cpu;
    for (f = 0; f < faces; f++)
        for (y = 0; y < t->height; y++)
            for (x = 0; x < t->width; x++)
                memcpy(dst + f * 256 + y * pitch + x * 16, t->texels + 4u * ((f * t->height + y) * t->width + x), 16);

    tic[0] = (NV_TIC_0_COMPONENTS_SIZES_R32_G32_B32_A32 << NV_TIC_0_COMPONENTS_SIZES__SHIFT) |
             (NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_R_DATA_TYPE__SHIFT) | (NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_G_DATA_TYPE__SHIFT) |
             (NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_B_DATA_TYPE__SHIFT) | (NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_A_DATA_TYPE__SHIFT) |
             (NV_G80_TIC_SOURCE_R << NV_TIC_0_X_SOURCE__SHIFT) | (NV_G80_TIC_SOURCE_G << NV_TIC_0_Y_SOURCE__SHIFT) |
             (NV_G80_TIC_SOURCE_B << NV_TIC_0_Z_SOURCE__SHIFT) | (NV_G80_TIC_SOURCE_A << NV_TIC_0_W_SOURCE__SHIFT);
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
    memcpy((u8 *)g->txc->cpu + 32 * unit, tic, 32);
    memcpy((u8 *)g->txc->cpu + GPU3D_TSC_OFF + 32 * unit, tsc, 32);
    land(dst, size);
    land((u8 *)g->txc->cpu + 32 * unit, 32);
    land((u8 *)g->txc->cpu + GPU3D_TSC_OFF + 32 * unit, 32);
    nv50_bar_flush(g->core);

    pb_space(p, 14);
    m1(g, NV50_3D_TIC_FLUSH, 0);
    m1(g, NV50_3D_TSC_FLUSH, 0);
    m1(g, NV50_3D_GRAPH_SERIALIZE, 0);                                /* nv50_texture_barrier (context.c:53-56) */
    m1(g, NV50_3D_TEX_CACHE_CTL, 0x20);
    m1(g, NV50_3D_BIND_TIC(2), unit << 9 | unit << 1 | 1);           /* fragment stage */
    m1(g, NV50_3D_BIND_TSC(2), unit << 12 | unit << 4 | 1);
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
    struct pb *p = &g->bc.pb;
    if (!g->zeta) return;
    pb_space(p, 8);
    m1(g, NV50_3D_RT_ARRAY_MODE, 512);
    m1(g, NV50_3D_CLEAR_DEPTH, fui(z));
    m1(g, NV50_3D_CLEAR_BUFFERS, NV50_3D_CLEAR_BUFFERS_Z);
    m1(g, NV50_3D_RT_ARRAY_MODE, 0);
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

const void *gpu3d_pixel(const struct gpu3d *g, u32 rt, u32 x, u32 y)
{
    return (const u8 *)g->rt[rt]->cpu + surf_off(g->tiled, g->pitch, g->bpp, x, y);
}

float gpu3d_depth(const struct gpu3d *g, u32 x, u32 y)
{
    float z;
    if (!g->zeta) return 0.0f;
    memcpy(&z, (const u8 *)g->zeta->cpu + surf_off(1, (g->w * 4 + 63) & ~63u, 4, x, y), 4);
    return z;
}
