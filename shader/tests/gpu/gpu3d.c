/*
 * gpu3d.c - see gpu3d.h. Mesa references are to
 * ref/mesa/src/gallium/drivers/nouveau/nv50/nv50_<file>.c ("screen.c:456"),
 * method names to core/hw/nv50_3d.h (rnndb g80_3d.xml).
 */
#include "gpu3d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include <stdio.h>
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

static u32 fui(float f)
{
    union { float f; u32 u; } x;
    x.f = f;
    return x.u;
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

int gpu3d_open(struct gpu3d *g, struct nv50_core *c)
{
    memset(g, 0, sizeof *g);
    g->core = c;
    if (bringup_chan_open(c, &g->bc)) return 1;
    if (!(g->code = bo(c, GPU3D_CODE_SIZE, "code")) || !(g->cb = bo(c, GPU3D_CB_SLOTS * GPU3D_CB_SLOT, "constants")) ||
        !(g->tls = bo(c, GPU3D_TLS_SIZE, "local memory")) || !(g->stack = bo(c, GPU3D_STACK_SIZE, "stack"))) {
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
    bringup_chan_close(c, &g->bc);
    memset(g, 0, sizeof *g);
}

/* nv50_validate_fb for linear miptrees (state_validate.c:20-147,
 * miptree.c:237-251, 371): pitch aligned to 64, rows rounded up to a power
 * of two (at least 8) for the ROP's prefetch, PTE memtype 0. */
int gpu3d_targets(struct gpu3d *g, u32 n, u32 w, u32 h, u32 format, u32 bpp)
{
    struct pb *p = &g->bc.pb;
    u32 i, rows = 8;
    if (n == 0 || n > GPU3D_MAX_RT) return 1;
    for (i = 0; i < GPU3D_MAX_RT; i++)
        if (g->rt[i]) {
            nv50_bo_free(g->core, g->rt[i]->handle, 0, 0);
            g->rt[i] = NULL;
        }
    while (rows < h) rows <<= 1;
    g->nrt = n;
    g->w = w;
    g->h = h;
    g->format = format;
    g->bpp = bpp;
    g->pitch = (w * bpp + 63) & ~63u;
    for (i = 0; i < n; i++)
        if (!(g->rt[i] = bo(g->core, (u64)g->pitch * rows, "render target"))) return 1;
    nv50_bar_flush(g->core);

    pb_space(p, 20 + 10 * n);
    m1(g, NV50_3D_RT_CONTROL, 0x0fac6880u | n);       /* (076543210 << 4) | n: RT i -> output i */
    pb_begin(p, S3D, NV50_3D_SCREEN_SCISSOR_HORIZ, 2);
    pb_push(p, w << 16);
    pb_push(p, h << 16);
    for (i = 0; i < n; i++) {
        addr2(g, NV50_3D_RT_ADDRESS_HIGH(i), g->rt[i]->gpu, 3);
        pb_push(p, format);
        pb_push(p, 0);                               /* RT_BLOCK_DIMENSIONS: pitch layout */
        pb_push(p, 0);                               /* RT_LAYER_STRIDE */
        pb_begin(p, S3D, NV50_3D_RT_HORIZ(i), 2);
        pb_push(p, NV50_3D_RT_HORIZ_LAYOUT_PITCH | g->pitch);
        pb_push(p, h);
    }
    m1(g, NV50_3D_RT_ARRAY_MODE, 0);
    m1(g, NV50_3D_ZETA_ENABLE, 0);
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
 * through BAR1 (INFERRED: BAR flush, then CODE_CB_FLUSH before the draw),
 * nv50_vertprog_validate / nv50_fragprog_validate (shader_state.c:159-250)
 * and nv50_fp_linkage_validate (:556-596). The caller has waited for the
 * previous draw (gpu3d_finish) before replacing code. */
int gpu3d_programs(struct gpu3d *g, const struct sh_program *vp, const struct sh_program *fp,
                   const struct sh_nv50_linkage *lk)
{
    struct pb *p = &g->bc.pb;
    const struct sh_nv50_info *vi = &vp->nv50, *fi = &fp->nv50;
    u32 i;
    if (vp->code_words * 4 + 0x1000 > (GPU3D_FP_SEG - GPU3D_VP_SEG) || fp->code_words * 4 + 0x1000 > (1u << 19)) {
        printf("gpu3d: program too large\n");
        return 1;
    }
    memcpy((u8 *)g->code->cpu + GPU3D_VP_SEG, vp->code, vp->code_words * 4);
    memcpy((u8 *)g->code->cpu + GPU3D_FP_SEG, fp->code, fp->code_words * 4);
    nv50_bar_flush(g->core);

    pb_space(p, 60);
    m1(g, NV50_3D_CODE_CB_FLUSH, 0);
    pb_begin(p, S3D, NV50_3D_VP_ATTR_EN(0), 2);
    pb_push(p, vi->vp_attr_en[0]);
    pb_push(p, vi->vp_attr_en[1]);
    m1(g, NV50_3D_VP_REG_ALLOC_RESULT, vi->vp_result_count);
    m1(g, NV50_3D_VP_REG_ALLOC_TEMP, vi->gpr_count);
    m1(g, NV50_3D_VP_START_ID, 0);
    m1(g, NV50_3D_FP_REG_ALLOC_TEMP, fi->gpr_count);
    m1(g, NV50_3D_FP_RESULT_COUNT, fi->fp_result_count);
    m1(g, NV50_3D_FP_CONTROL, fi->fp_control);
    m1(g, NV50_3D_FP_CTRL_UNK196C, fi->fp_ctrl_196c);
    m1(g, NV50_3D_FP_START_ID, 0);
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

void gpu3d_point_size(struct gpu3d *g, float size)
{
    pb_space(&g->bc.pb, 2);
    m1(g, NV50_3D_POINT_SIZE, fui(size));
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

const void *gpu3d_pixel(const struct gpu3d *g, u32 rt, u32 x, u32 y)
{
    return (const u8 *)g->rt[rt]->cpu + (size_t)y * g->pitch + (size_t)x * g->bpp;
}
