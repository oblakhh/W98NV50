/* SPDX-License-Identifier: MIT */
/*
 * g3d.c - see g3d.h. Moved from shader/tests/gpu/gpu3d.c (phase 4), which
 * verified each sequence on the GTS 250.
 */
#include "g3d.h"
#include "nv50_classes.h"
#include "hw/nv50_defs.h"

#define S3D NV50_SUBCH_3D

static u32 fui(float f)
{
    union { float f; u32 u; } x;
    x.f = f;
    return x.u;
}

static void m1(struct pb *p, u32 mthd, u32 v)
{
    pb_method1(p, S3D, mthd, v);
}

static void addr2(struct pb *p, u32 mthd, gpu_addr a, u32 n_more)
{
    pb_begin(p, S3D, mthd, 2 + n_more);
    pb_push64(p, a);
}

/* screen.c:464-469: 1 whenever the kernel can compress (drm >= 1.1.1),
 * for every target, compressed or not; what the methods do is not
 * documented (docs/history/plans/fsaa-compression-plan.md section 1, C2
 * measures it) */
static void comp_enable(struct pb *p, u32 on)
{
    u32 i;
    m1(p, NV50_3D_ZETA_COMP_ENABLE, on ? 1 : 0);
    pb_begin(p, S3D, NV50_3D_RT_COMP_ENABLE(0), 8);
    for (i = 0; i < 8; i++) pb_push(p, on ? 1 : 0);
}

void g3d_comp_enable(struct pb *p, u32 on)
{
    pb_space(p, G3D_COMP_ENABLE_WORDS);
    comp_enable(p, on);
}

void g3d_init(struct pb *p, const struct g3d_bufs *b)
{
    u32 i;
    pb_space(p, 160);
    m1(p, NV50_3D_UNK1400_LANES, 0xf);
    m1(p, NV50_3D_WATCHDOG_TIMER, 0x18);             /* a stuck program is killed (rule 7) */
    comp_enable(p, 1);
    m1(p, NV50_3D_RT_CONTROL, 1);
    m1(p, NV50_3D_CSAA_ENABLE, 0);
    m1(p, NV50_3D_MULTISAMPLE_ENABLE, 0);
    m1(p, NV50_3D_MULTISAMPLE_MODE, NV50_3D_MULTISAMPLE_MODE_1X1);
    m1(p, NV50_3D_MULTISAMPLE_CTRL, 0);
    m1(p, NV50_3D_BLEND_SEPARATE_ALPHA, 1);
    m1(p, NV50_3D_SCREEN_Y_CONTROL, 0);              /* window row 0 = first row in memory */
    pb_begin(p, S3D, NV50_3D_WINDOW_OFFSET_X, 2);
    pb_push(p, 0);
    pb_push(p, 0);
    m1(p, NV50_3D_ZCULL_REGION, 0x3f);               /* none */
    addr2(p, NV50_3D_VP_ADDRESS_HIGH, b->code + G3D_VP_SEG, 0);
    addr2(p, NV50_3D_FP_ADDRESS_HIGH, b->code + G3D_FP_SEG, 0);
    addr2(p, NV50_3D_LOCAL_ADDRESS_HIGH, b->tls, 1);
    pb_push(p, G3D_TLS_LOG);
    addr2(p, NV50_3D_STACK_ADDRESS_HIGH, b->stack, 1);
    pb_push(p, G3D_STACK_LOG);
    for (i = 0; i < 3; i++) m1(p, NV50_3D_TEX_LIMITS(i), 0x54);
    addr2(p, NV50_3D_TIC_ADDRESS_HIGH, b->txc, 1);
    pb_push(p, 2047);
    addr2(p, NV50_3D_TSC_ADDRESS_HIGH, b->txc + G3D_TSC_OFF, 1);
    pb_push(p, 2047);
    m1(p, NV50_3D_LINKED_TSC, 0);
    m1(p, NV50_3D_CLIP_RECTS_EN, 0);
    m1(p, NV50_3D_CLIP_RECTS_MODE, NV50_3D_CLIP_RECTS_MODE_INSIDE_ANY);
    pb_begin(p, S3D, NV50_3D_CLIP_RECT_HORIZ(0), 16);
    for (i = 0; i < 16; i++) pb_push(p, 0);
    m1(p, NV50_3D_CLIPID_ENABLE, 0);
    pb_begin(p, S3D, NV50_3D_DEPTH_RANGE_NEAR(0), 2);
    pb_push(p, fui(0.0f));
    pb_push(p, fui(1.0f));
    m1(p, NV50_3D_CLEAR_FLAGS, NV50_3D_CLEAR_FLAGS_CLEAR_RECT_VIEWPORT);
    m1(p, NV50_3D_SCISSOR_ENABLE(0), 1);             /* scissors do the x/y clipping (screen.c:617) */
    m1(p, NV50_3D_RASTERIZE_ENABLE, 1);
    m1(p, NV50_3D_POINT_RASTER_RULES, 0);            /* OGL */
    m1(p, NV50_3D_EDGEFLAG, 1);
    m1(p, NV50_3D_VB_ELEMENT_BASE, 0);
    m1(p, NV50_3D_VERTEX_ID_BASE, 0);
    m1(p, NV50_3D_UNK0FDC, 1);
    m1(p, NV50_3D_UNK19C0, 1);
    m1(p, NV50_3D_STRMOUT_ENABLE, 0);
    m1(p, NV50_3D_STRMOUT_PRIMITIVE_LIMIT, 0);
    m1(p, NV50_3D_STRMOUT_PARAMS_LATCH, 1);
    m1(p, NV50_3D_CLIP_DISTANCE_ENABLE, 0);
    m1(p, NV50_3D_CLIP_DISTANCE_MODE, 0);
    pb_begin(p, S3D, NV50_3D_MSAA_MASK(0), 4);
    for (i = 0; i < 4; i++) pb_push(p, 0xffff);

    /* a plain draw (state.c:117-435, the blitter srf.c:1174-1228) */
    pb_space(p, 120);
    m1(p, NV50_3D_BLEND_ENABLE_COMMON, 1);
    m1(p, NV50_3D_COLOR_MASK_COMMON, 1);
    m1(p, NV50_3D_BLEND_ENABLE(0), 0);
    m1(p, NV50_3D_LOGIC_OP_ENABLE, 0);
    m1(p, NV50_3D_COLOR_MASK(0), 0x1111);
    m1(p, NV50_3D_SHADE_MODEL, NV50_3D_SHADE_MODEL_SMOOTH);
    m1(p, NV50_3D_PROVOKING_VERTEX_LAST, 0);         /* D3D: flat takes the first vertex */
    m1(p, NV50_3D_VERTEX_TWO_SIDE_ENABLE, 0);
    m1(p, NV50_3D_FRAG_COLOR_CLAMP_EN, 0);           /* float outputs unclamped */
    m1(p, NV50_3D_LINE_WIDTH, fui(1.0f));
    m1(p, NV50_3D_LINE_SMOOTH_ENABLE, 0);
    m1(p, NV50_3D_LINE_STIPPLE_ENABLE, 0);
    m1(p, NV50_3D_POINT_SIZE, fui(1.0f));
    m1(p, NV50_3D_POINT_SPRITE_ENABLE, 0);
    m1(p, NV50_3D_POINT_SMOOTH_ENABLE, 0);
    for (i = 0; i < 8; i++) m1(p, NV50_3D_POINT_COORD_REPLACE_MAP(i), 0);
    pb_begin(p, S3D, NV50_3D_POLYGON_MODE_FRONT, 3);
    pb_push(p, NV50_3D_POLYGON_MODE_FRONT_FILL);
    pb_push(p, NV50_3D_POLYGON_MODE_BACK_FILL);
    pb_push(p, 0);
    pb_begin(p, S3D, NV50_3D_CULL_FACE_ENABLE, 3);
    pb_push(p, 0);
    pb_push(p, NV50_3D_FRONT_FACE_CCW);
    pb_push(p, NV50_3D_CULL_FACE_BACK);
    m1(p, NV50_3D_POLYGON_STIPPLE_ENABLE, 0);
    pb_begin(p, S3D, NV50_3D_POLYGON_OFFSET_POINT_ENABLE, 3);
    pb_push(p, 0);
    pb_push(p, 0);
    pb_push(p, 0);
    m1(p, NV50_3D_DEPTH_CLIP_NEGATIVE_Z, 1);         /* D3D: z clipped to [0, 1] */
    m1(p, NV50_3D_PIXEL_CENTER_INTEGER, 0);
    m1(p, NV50_3D_DEPTH_WRITE_ENABLE, 0);
    m1(p, NV50_3D_DEPTH_TEST_ENABLE, 0);
    m1(p, NV50_3D_DEPTH_BOUNDS_EN, 0);
    m1(p, NV50_3D_STENCIL_ENABLE, 0);
    m1(p, NV50_3D_STENCIL_TWO_SIDE_ENABLE, 0);
    m1(p, NV50_3D_ALPHA_TEST_ENABLE, 0);
    m1(p, NV50_3D_ISA_FLAGS, NV50_3D_ISA_FLAGS_MUL_ZERO_WINS);   /* shader/backend/nv50/design.md section 2 */

    /* positions in window pixels: the blitter's way (srf.c:1424-1429) */
    m1(p, NV50_3D_VIEWPORT_TRANSFORM_EN, 0);
    m1(p, NV50_3D_VIEW_VOLUME_CLIP_CTRL, 0x1);

    /* immediate-mode attributes only: every attribute "constant", i.e. the
     * latest VTX_ATTR value, no fetch (vbo.c:138-142, 325-359) */
    pb_space(p, 60);
    pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_ATTRIB(0), 16);
    for (i = 0; i < 16; i++) pb_push(p, 0x7e080010);  /* FLOAT, 32_32_32_32, CONST */
    for (i = 0; i < 16; i++) m1(p, NV50_3D_VERTEX_ARRAY_FETCH(i), 0);
    pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_PER_INSTANCE(0), 16);
    for (i = 0; i < 16; i++) pb_push(p, 0);

    /* program-independent linkage methods (shader_state.c:556-596) */
    m1(p, NV50_3D_VP_GP_BUILTIN_ATTR_EN, 0);
    m1(p, NV50_3D_SEMANTIC_PRIM_ID, 0);
    m1(p, NV50_3D_SEMANTIC_VIEWPORT, 0);
    m1(p, NV50_3D_LAYER, 0);
    m1(p, NV50_3D_GP_ENABLE, 0);

    /* the HAL's constant buffers, defined and bound once (g3d.h
     * G3D_CB_VS_USER; screen.c:522-545) */
    if (b->cb) {
        g3d_cb_bind(p, G3D_CB_VS_USER, b->cb + (gpu_addr)G3D_CB_VS_USER * G3D_CB_MAX, G3D_CB_VS_USER_SIZE, 0,
                    SH_NV50_CB_USER);
        g3d_cb_bind(p, G3D_CB_FS_USER, b->cb + (gpu_addr)G3D_CB_FS_USER * G3D_CB_MAX, G3D_CB_FS_USER_SIZE, 1,
                    SH_NV50_CB_USER);
        g3d_cb_bind(p, G3D_CB_FS_AUX, b->cb + (gpu_addr)G3D_CB_FS_AUX * G3D_CB_MAX, G3D_CB_AUX_SIZE, 1,
                    SH_NV50_CB_AUX);
        g3d_cb_bind(p, G3D_CB_VS_AUX, b->cb + (gpu_addr)G3D_CB_VS_AUX * G3D_CB_MAX, G3D_CB_AUX_SIZE, 0,
                    SH_NV50_CB_AUX);
    }
}

void g3d_targets(struct pb *p, u32 n, const struct g3d_rt *rt, u32 w, u32 h, u32 ms_x, u32 ms_y)
{
    u32 i;
    pb_space(p, 20 + 10 * n);
    m1(p, NV50_3D_RT_CONTROL, 0x0fac6880u | n);       /* (076543210 << 4) | n: RT i -> output i */
    pb_begin(p, S3D, NV50_3D_SCREEN_SCISSOR_HORIZ, 2);
    pb_push(p, w << 16);
    pb_push(p, h << 16);
    for (i = 0; i < n; i++) {
        addr2(p, NV50_3D_RT_ADDRESS_HIGH(i), rt[i].addr, 3);
        pb_push(p, rt[i].format);
        pb_push(p, 0);                               /* RT_BLOCK_DIMENSIONS: tile mode 0 (or pitch) */
        pb_push(p, 0);                               /* RT_LAYER_STRIDE */
        pb_begin(p, S3D, NV50_3D_RT_HORIZ(i), 2);
        pb_push(p, rt[i].tiled ? w << ms_x : NV50_3D_RT_HORIZ_LAYOUT_PITCH | rt[i].pitch);
        pb_push(p, h << ms_y);
    }
    m1(p, NV50_3D_RT_ARRAY_MODE, 0);
    pb_begin(p, S3D, NV50_3D_VIEWPORT_HORIZ(0), 2);  /* the clear rectangle (CLEAR_RECT_VIEWPORT) */
    pb_push(p, w << 16);
    pb_push(p, h << 16);
    pb_begin(p, S3D, NV50_3D_SCISSOR_HORIZ(0), 2);   /* draws: the whole target */
    pb_push(p, w << 16);
    pb_push(p, h << 16);
}

void g3d_zeta(struct pb *p, gpu_addr addr, u32 format, u32 w, u32 h, u32 ms_x, u32 ms_y)
{
    pb_space(p, 24);
    if (!addr) {
        m1(p, NV50_3D_ZETA_ENABLE, 0);
        m1(p, NV50_3D_DEPTH_TEST_ENABLE, 0);
        m1(p, NV50_3D_DEPTH_WRITE_ENABLE, 0);
        return;
    }
    addr2(p, NV50_3D_ZETA_ADDRESS_HIGH, addr, 3);
    pb_push(p, format);
    pb_push(p, 0);                                   /* ZETA_BLOCK_DIMENSIONS: tile mode 0 */
    pb_push(p, 0);                                   /* ZETA_LAYER_STRIDE */
    m1(p, NV50_3D_ZETA_ENABLE, 1);
    pb_begin(p, S3D, NV50_3D_ZETA_HORIZ, 3);
    pb_push(p, w << ms_x);
    pb_push(p, h << ms_y);
    pb_push(p, 1u << 16 | 1);                        /* ZETA_ARRAY_MODE: one layer (state_validate.c:111) */
    m1(p, NV50_3D_DEPTH_TEST_ENABLE, 1);
    m1(p, NV50_3D_DEPTH_TEST_FUNC, NV50_3D_DEPTH_TEST_FUNC_ALWAYS);
    m1(p, NV50_3D_DEPTH_WRITE_ENABLE, 1);
}

void g3d_ms_mode(struct pb *p, u32 mode)
{
    pb_space(p, 2);
    m1(p, NV50_3D_MULTISAMPLE_MODE, mode);
}

void g3d_ms_enable(struct pb *p, u32 enable)
{
    pb_space(p, 2);
    m1(p, NV50_3D_MULTISAMPLE_ENABLE, enable ? 1 : 0);
}

void g3d_ms_ctrl(struct pb *p, u32 alpha_to_coverage, u32 alpha_to_one)
{
    pb_space(p, 2);
    m1(p, NV50_3D_MULTISAMPLE_CTRL, (alpha_to_coverage ? NV50_3D_MULTISAMPLE_CTRL_ALPHA_TO_COVERAGE : 0u) |
                                    (alpha_to_one ? NV50_3D_MULTISAMPLE_CTRL_ALPHA_TO_ONE : 0u));
}

void g3d_sample_mask(struct pb *p, u32 mask)
{
    u32 i;
    pb_space(p, 5);
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_MSAA_MASK(0), 4);
    for (i = 0; i < 4; i++) pb_push(p, mask & 0xffff);
}

void g3d_clear_color(struct pb *p, u32 n, const float rgba[4])
{
    u32 i;
    pb_space(p, 16 + 2 * n);
    m1(p, NV50_3D_RT_ARRAY_MODE, 512);
    pb_begin(p, S3D, NV50_3D_CLEAR_COLOR(0), 4);
    for (i = 0; i < 4; i++) pb_push(p, fui(rgba[i]));
    for (i = 0; i < n; i++) m1(p, NV50_3D_CLEAR_BUFFERS, 0x3cu | i << 6);
    m1(p, NV50_3D_RT_ARRAY_MODE, 0);
}

void g3d_clear_depth(struct pb *p, float z)
{
    pb_space(p, 8);
    m1(p, NV50_3D_RT_ARRAY_MODE, 512);
    m1(p, NV50_3D_CLEAR_DEPTH, fui(z));
    m1(p, NV50_3D_CLEAR_BUFFERS, NV50_3D_CLEAR_BUFFERS_Z);
    m1(p, NV50_3D_RT_ARRAY_MODE, 0);
}

void g3d_clear(struct pb *p, u32 buffers, const float rgba[4], float z, u32 stencil, u32 x0, u32 y0, u32 x1, u32 y1,
               u32 w, u32 h)
{
    u32 mode = 0, i;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    if (x1 <= x0 || y1 <= y0) return;
    pb_space(p, 24);
    pb_begin(p, S3D, NV50_3D_SCREEN_SCISSOR_HORIZ, 2);
    pb_push(p, x0 | (x1 - x0) << 16);
    pb_push(p, y0 | (y1 - y0) << 16);
    m1(p, NV50_3D_RT_ARRAY_MODE, 512);
    if (buffers & G3D_CLEAR_COLOR) {
        pb_begin(p, S3D, NV50_3D_CLEAR_COLOR(0), 4);
        for (i = 0; i < 4; i++) pb_push(p, fui(rgba[i]));
        mode |= NV50_3D_CLEAR_BUFFERS_R | NV50_3D_CLEAR_BUFFERS_G | NV50_3D_CLEAR_BUFFERS_B | NV50_3D_CLEAR_BUFFERS_A;
    }
    if (buffers & G3D_CLEAR_DEPTH) {
        m1(p, NV50_3D_CLEAR_DEPTH, fui(z));
        mode |= NV50_3D_CLEAR_BUFFERS_Z;
    }
    if (buffers & G3D_CLEAR_STENCIL) {
        m1(p, NV50_3D_CLEAR_STENCIL, stencil & 0xff);
        mode |= NV50_3D_CLEAR_BUFFERS_S;
    }
    if (mode) m1(p, NV50_3D_CLEAR_BUFFERS, mode);
    m1(p, NV50_3D_RT_ARRAY_MODE, 0);
    pb_begin(p, S3D, NV50_3D_SCREEN_SCISSOR_HORIZ, 2);
    pb_push(p, w << 16);
    pb_push(p, h << 16);
}

void g3d_programs(struct pb *p, const struct sh_nv50_info *vi, u32 vp_off, const struct sh_nv50_info *fi,
                  u32 fp_off, const struct sh_nv50_linkage *lk)
{
    u32 i;
    pb_space(p, 80);
    m1(p, NV50_3D_CODE_CB_FLUSH, 0);
    pb_begin(p, S3D, NV50_3D_VP_ATTR_EN(0), 2);
    pb_push(p, vi->vp_attr_en[0]);
    pb_push(p, vi->vp_attr_en[1]);
    m1(p, NV50_3D_VP_REG_ALLOC_RESULT, vi->vp_result_count);
    m1(p, NV50_3D_VP_REG_ALLOC_TEMP, vi->gpr_count);
    m1(p, NV50_3D_VP_START_ID, vp_off);
    m1(p, NV50_3D_FP_REG_ALLOC_TEMP, fi->gpr_count);
    m1(p, NV50_3D_FP_RESULT_COUNT, fi->fp_result_count);
    m1(p, NV50_3D_FP_CONTROL, fi->fp_control);
    m1(p, NV50_3D_FP_CTRL_UNK196C, fi->fp_ctrl_196c);
    m1(p, NV50_3D_FP_START_ID, fp_off);
    m1(p, NV50_3D_VP_RESULT_MAP_SIZE, lk->result_map_size);
    pb_begin(p, S3D, NV50_3D_VP_RESULT_MAP(0), lk->result_map_words);
    for (i = 0; i < lk->result_map_words; i++) pb_push(p, lk->result_map[i]);
    pb_begin(p, S3D, NV50_3D_GP_VIEWPORT_ID_ENABLE, 5);
    pb_push(p, 0);                                   /* GP_VIEWPORT_ID_ENABLE */
    pb_push(p, lk->semantic_color);                  /* SEMANTIC_COLOR */
    pb_push(p, lk->semantic_clip);                   /* SEMANTIC_CLIP: (clip distances << 8) | 4 */
    pb_push(p, 0);                                   /* SEMANTIC_LAYER */
    pb_push(p, lk->semantic_ptsz);                   /* SEMANTIC_PTSZ */
    m1(p, NV50_3D_FP_INTERPOLANT_CTRL, lk->fp_interp);
    m1(p, NV50_3D_CLIP_DISTANCE_ENABLE, lk->clip_enable);   /* nv50_validate_clip */
    m1(p, NV50_3D_CLIP_DISTANCE_MODE, 0);                   /* all clip, none cull */
    pb_begin(p, S3D, NV50_3D_NOPERSPECTIVE_BITMAP(0), 4);
    for (i = 0; i < 4; i++) pb_push(p, lk->noperspective[i]);
}

void g3d_cb_bind(struct pb *p, u32 buf, gpu_addr addr, u32 size, int fragment, u32 space)
{
    pb_space(p, 8);
    addr2(p, NV50_3D_CB_DEF_ADDRESS_HIGH, addr, 1);
    pb_push(p, buf << 16 | (size & 0xffff));
    m1(p, NV50_3D_SET_PROGRAM_CB, buf << 12 | space << 8 | (fragment ? 0x30u : 0x00u) | 1);
}

void g3d_cb_data(struct pb *p, u32 buf, u32 first, const u32 *data, u32 words, u32 fill)
{
    u32 total = fill > words ? fill : words, w, chunk;
    for (w = 0; w < total; w += chunk) {
        u32 k;
        chunk = total - w > 1024 ? 1024 : total - w;
        pb_space(p, chunk + 4);
        m1(p, NV50_3D_CB_ADDR, (first + w) << 8 | buf);
        pb_begin_ni(p, S3D, NV50_3D_CB_DATA(0), chunk);
        for (k = 0; k < chunk; k++) pb_push(p, w + k < words ? data[w + k] : 0);
    }
}

u32 g3d_cb_update(struct pb *p, u32 buf, u32 *shadow, const u32 *data, u32 words, u32 fill)
{
    u32 total = fill > words ? fill : words, i = 0, sent = 0;
    while (i < total) {
        u32 a, b, gap = 0, k;
        while (i < total && (i < words ? data[i] : 0u) == shadow[i]) i++;
        if (i == total) break;
        a = i++;
        b = i;
        /* the run goes on over gaps of G3D_CB_GAP equal words or fewer:
         * a new run would cost as much in methods (CB_ADDR, a header) */
        while (i < total) {
            if ((i < words ? data[i] : 0u) != shadow[i]) {
                b = i + 1;
                gap = 0;
            } else if (++gap > G3D_CB_GAP) {
                break;
            }
            i++;
        }
        g3d_cb_data(p, buf, a, a < words ? data + a : data, a < words ? (b < words ? b : words) - a : 0, b - a);
        for (k = a; k < b; k++) shadow[k] = k < words ? data[k] : 0u;
        sent += b - a;
        i = b;
    }
    return sent;
}

void g3d_tex_flush(struct pb *p)
{
    pb_space(p, 8);
    m1(p, NV50_3D_TIC_FLUSH, 0);
    m1(p, NV50_3D_TSC_FLUSH, 0);
    m1(p, NV50_3D_GRAPH_SERIALIZE, 0);
    m1(p, NV50_3D_TEX_CACHE_CTL, 0x20);
}

void g3d_tex_bind(struct pb *p, u32 stage, u32 unit, u32 tic, u32 tsc)
{
    pb_space(p, 4);
    m1(p, NV50_3D_BIND_TIC(stage), tic << 9 | unit << 1 | 1);
    m1(p, NV50_3D_BIND_TSC(stage), tsc << 12 | unit << 4 | 1);
}
