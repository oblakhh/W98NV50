/* SPDX-License-Identifier: MIT */
/*
 * pb_nv50.c - see pb_nv50.h. The sequences were proven on the card by
 * nv50tool's fill-test and the 1 h stress run (docs/history/hardware-2026-12-13.md), where
 * they lived in tools/linux/bringup.c and stress.c.
 */
#include "pb_nv50.h"
#include "nv50_classes.h"
#include "nv50core/api.h"

int pb_nv50_hwctx(struct pb *p)
{
    u32 i;
    if (!pb_space(p, 64)) return 1;
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_SUBCHAN_OBJECT, NV50_HANDLE_M2MF);
    pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_DMA_NOTIFY, 3);
    pb_push(p, NV50_HANDLE_NOTIFY);
    pb_push(p, NV50_HANDLE_DMA_VRAM);
    pb_push(p, NV50_HANDLE_DMA_VRAM);

    pb_method1(p, NV50_SUBCH_2D, NV50_2D_SUBCHAN_OBJECT, NV50_HANDLE_2D);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_DMA_NOTIFY, 4);
    pb_push(p, NV50_HANDLE_NOTIFY);
    pb_push(p, NV50_HANDLE_DMA_VRAM);
    pb_push(p, NV50_HANDLE_DMA_VRAM);
    pb_push(p, NV50_HANDLE_DMA_VRAM);
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_OPERATION, NV50_2D_OPERATION_SRCCOPY);
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_CLIP_ENABLE, 0);
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_COLOR_KEY_ENABLE, 0);
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_SET_PIXELS_FROM_MEMORY_SAFE_OVERLAP, 1);
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_COND_MODE, NV50_2D_COND_MODE_ALWAYS);

    pb_method1(p, NV50_SUBCH_3D, NV50_3D_SUBCHAN_OBJECT, NV50_HANDLE_3D);
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_COND_MODE, NV50_3D_COND_MODE_ALWAYS);
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_DMA_NOTIFY, NV50_HANDLE_NOTIFY);
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_DMA_ZETA, 11);   /* ZETA .. CLIPID, includes DMA_QUERY */
    for (i = 0; i < 11; i++)
        pb_push(p, NV50_HANDLE_DMA_VRAM);
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_DMA_COLOR(0), NV50_3D_DMA_COLOR__LEN);
    for (i = 0; i < NV50_3D_DMA_COLOR__LEN; i++)
        pb_push(p, NV50_HANDLE_DMA_VRAM);
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_REG_MODE, NV50_3D_REG_MODE_STRIPED);
    return 0;
}

void pb_nv50_2d_surface(struct pb *p, int src, gpu_addr addr, u32 pitch, u32 width, u32 height, u32 format)
{
    /* nv50_2d_texture_set, linear: FORMAT, LINEAR, then PITCH..ADDRESS_LOW */
    pb_begin(p, NV50_SUBCH_2D, src ? NV50_2D_SRC_FORMAT : NV50_2D_DST_FORMAT, 2);
    pb_push(p, format);
    pb_push(p, 1);
    pb_begin(p, NV50_SUBCH_2D, src ? NV50_2D_SRC_PITCH : NV50_2D_DST_PITCH, 5);
    pb_push(p, pitch);
    pb_push(p, width);
    pb_push(p, height);
    pb_push64(p, addr);
}

void pb_nv50_2d_surface_tiled(struct pb *p, int src, gpu_addr addr, u32 tile_mode, u32 width, u32 height, u32 format)
{
    pb_nv50_2d_surface_tiled3d(p, src, addr, tile_mode, 1, 0, width, height, format);
}

void pb_nv50_2d_surface_tiled3d(struct pb *p, int src, gpu_addr addr, u32 tile_mode, u32 depth, u32 layer, u32 width,
                                u32 height, u32 format)
{
    /* nv50_2d_texture_set, block-linear: FORMAT, LINEAR = 0, TILE_MODE,
     * DEPTH, LAYER, then WIDTH..ADDRESS_LOW (surface.c:128-139) */
    pb_begin(p, NV50_SUBCH_2D, src ? NV50_2D_SRC_FORMAT : NV50_2D_DST_FORMAT, 5);
    pb_push(p, format);
    pb_push(p, 0);
    pb_push(p, tile_mode);
    pb_push(p, depth);
    pb_push(p, layer);
    pb_begin(p, NV50_SUBCH_2D, src ? NV50_2D_SRC_WIDTH : NV50_2D_DST_WIDTH, 4);
    pb_push(p, width);
    pb_push(p, height);
    pb_push64(p, addr);
}

void pb_nv50_m2mf_rect(struct pb *p, gpu_addr dst, u32 dst_pitch, u32 dst_tm, gpu_addr src, u32 src_pitch, u32 src_tm,
                       u32 w, u32 h, u32 cpp)
{
    pb_nv50_m2mf_rows(p, dst, dst_pitch, dst_tm, src, src_pitch, src_tm, w, h, 0, h, cpp);
}

void pb_nv50_m2mf_rows(struct pb *p, gpu_addr dst, u32 dst_pitch, u32 dst_tm, gpu_addr src, u32 src_pitch, u32 src_tm,
                       u32 w, u32 h, u32 y0, u32 rows, u32 cpp)
{
    u32 y = y0, end = y0 + rows;
    if (src_pitch) {
        pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, 1);
        pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_PITCH_IN, src_pitch);
    } else {
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, 6);   /* LAYOUT, tile mode, pitch, height, depth, z */
        pb_push(p, 0);
        pb_push(p, src_tm);
        pb_push(p, w * cpp);
        pb_push(p, h);
        pb_push(p, 1);
        pb_push(p, 0);
    }
    if (dst_pitch) {
        pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, 1);
        pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_PITCH_OUT, dst_pitch);
    } else {
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, 6);
        pb_push(p, 0);
        pb_push(p, dst_tm);
        pb_push(p, w * cpp);
        pb_push(p, h);
        pb_push(p, 1);
        pb_push(p, 0);
    }
    while (y < end) {
        u32 n = end - y > 2047 ? 2047 : end - y;
        gpu_addr s = src + (src_pitch ? (gpu_addr)y * src_pitch : 0), d = dst + (dst_pitch ? (gpu_addr)y * dst_pitch : 0);
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
        pb_push(p, (u32)(s >> 32));
        pb_push(p, (u32)(d >> 32));
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 2);
        pb_push(p, (u32)s);
        pb_push(p, (u32)d);
        if (!src_pitch) pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_IN, y << 16);
        if (!dst_pitch) pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_OUT, y << 16);
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, 4);   /* LINE_LENGTH_IN, LINE_COUNT, FORMAT, BUFFER_NOTIFY */
        pb_push(p, w * cpp);
        pb_push(p, n);
        pb_push(p, (1u << 8) | 1u);
        pb_push(p, 0);
        y += n;
    }
}

void pb_nv50_m2mf_out(struct pb *p, gpu_addr dst, u32 dst_pitch, gpu_addr src, u32 src_tm, u32 src_w, u32 src_h, u32 x,
                      u32 y, u32 w, u32 rows, u32 cpp)
{
    u32 done = 0;
    pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, 6);   /* LAYOUT, tile mode, pitch, height, depth, z */
    pb_push(p, 0);
    pb_push(p, src_tm);
    pb_push(p, src_w * cpp);
    pb_push(p, src_h);
    pb_push(p, 1);
    pb_push(p, 0);
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, 1);
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_PITCH_OUT, dst_pitch);
    while (done < rows) {
        u32 n = rows - done > 2047 ? 2047 : rows - done;
        gpu_addr d = dst + (gpu_addr)done * dst_pitch;
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
        pb_push(p, (u32)(src >> 32));
        pb_push(p, (u32)(d >> 32));
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 2);
        pb_push(p, (u32)src);
        pb_push(p, (u32)d);
        pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_IN, (y + done) << 16 | (x * cpp));
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, 4);   /* LINE_LENGTH_IN, LINE_COUNT, FORMAT, BUFFER_NOTIFY */
        pb_push(p, w * cpp);
        pb_push(p, n);
        pb_push(p, (1u << 8) | 1u);
        pb_push(p, 0);
        done += n;
    }
}

void pb_nv50_2d_fill(struct pb *p, u32 format, u32 color, u32 x0, u32 y0, u32 x1, u32 y1)
{
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_DRAW_SHAPE, 3);
    pb_push(p, NV50_2D_DRAW_SHAPE_RECTANGLES);
    pb_push(p, format);
    pb_push(p, color);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_DRAW_POINT32_X(0), 4);
    pb_push(p, x0);
    pb_push(p, y0);
    pb_push(p, x1);
    pb_push(p, y1);
}

void pb_nv50_2d_blit(struct pb *p, u32 dx, u32 dy, u32 w, u32 h, u32 sx, u32 sy)
{
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_BLIT_CONTROL, NV50_2D_BLIT_CONTROL_FILTER_POINT_SAMPLE);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_BLIT_DST_X, 4);
    pb_push(p, dx);
    pb_push(p, dy);
    pb_push(p, w);
    pb_push(p, h);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_BLIT_DU_DX_FRACT, 4);
    pb_push(p, 0);
    pb_push(p, 1);
    pb_push(p, 0);
    pb_push(p, 1);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_BLIT_SRC_X_FRACT, 4);   /* SRC_Y_INT last: starts the blit */
    pb_push(p, 0);
    pb_push(p, sx);
    pb_push(p, 0);
    pb_push(p, sy);
}

void pb_nv50_2d_blit_scaled(struct pb *p, u32 dx, u32 dy, u32 dw, u32 dh, u32 du_int, u32 du_frac, u32 dv_int,
                            u32 dv_frac, u32 sx_int, u32 sx_frac, u32 sy_int, u32 sy_frac)
{
    pb_nv50_2d_blit_ctl(p, NV50_2D_BLIT_CONTROL_FILTER_POINT_SAMPLE | NV50_2D_BLIT_CONTROL_ORIGIN_CENTER, dx, dy, dw, dh,
                        du_int, du_frac, dv_int, dv_frac, (s32)sx_int, sx_frac, (s32)sy_int, sy_frac);
}

void pb_nv50_2d_blit_ctl(struct pb *p, u32 control, u32 dx, u32 dy, u32 dw, u32 dh, u32 du_int, u32 du_frac,
                         u32 dv_int, u32 dv_frac, s32 sx_int, u32 sx_frac, s32 sy_int, u32 sy_frac)
{
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_BLIT_CONTROL, control);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_BLIT_DST_X, 4);
    pb_push(p, dx);
    pb_push(p, dy);
    pb_push(p, dw);
    pb_push(p, dh);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_BLIT_DU_DX_FRACT, 4);
    pb_push(p, du_frac);
    pb_push(p, du_int);
    pb_push(p, dv_frac);
    pb_push(p, dv_int);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_BLIT_SRC_X_FRACT, 4);   /* SRC_Y_INT last: starts the blit */
    pb_push(p, sx_frac);
    pb_push(p, (u32)sx_int);
    pb_push(p, sy_frac);
    pb_push(p, (u32)sy_int);
}

void pb_nv50_2d_color_key(struct pb *p, u32 enable, u32 format, u32 key)
{
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_COLOR_KEY_FORMAT, 3);
    pb_push(p, format);
    pb_push(p, key);
    pb_push(p, enable);
}

void pb_nv50_2d_operation(struct pb *p, u32 operation, u32 rop3)
{
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_ROP, rop3 & 0xff);
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_OPERATION, operation);
}

static void pattern_offset_select(struct pb *p, u32 off_x, u32 off_y, u32 select)
{
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_PATTERN_OFFSET, 2);      /* OFFSET, SELECT */
    pb_push(p, ((off_x << NV50_2D_PATTERN_OFFSET_X__SHIFT) & NV50_2D_PATTERN_OFFSET_X__MASK) |
               ((off_y << NV50_2D_PATTERN_OFFSET_Y__SHIFT) & NV50_2D_PATTERN_OFFSET_Y__MASK));
    pb_push(p, select);
}

void pb_nv50_2d_pattern_mono(struct pb *p, u32 off_x, u32 off_y, u32 color_format,
                             u32 c0, u32 c1, u32 bits_lo, u32 bits_hi)
{
    pattern_offset_select(p, off_x, off_y, NV50_2D_PATTERN_SELECT_BITMAP_8X8);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_PATTERN_COLOR_FORMAT, 2);  /* COLOR_FORMAT, BITMAP_FORMAT */
    pb_push(p, color_format);
    pb_push(p, NV50_2D_PATTERN_BITMAP_FORMAT_CGA6);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_PATTERN_BITMAP_COLOR(0), 4);  /* COLOR[0..1], BITMAP[0..1] */
    pb_push(p, c0);
    pb_push(p, c1);
    pb_push(p, bits_lo);
    pb_push(p, bits_hi);
}

void pb_nv50_2d_pattern_color(struct pb *p, u32 off_x, u32 off_y, u32 bpp, const u32 PB_FAR *cells)
{
    u32 mthd, n, i;
    switch (bpp) {
    case 8:  mthd = NV50_2D_PATTERN_Y8(0);       n = NV50_2D_PATTERN_Y8__LEN; break;
    case 16: mthd = NV50_2D_PATTERN_R5G6B5(0);   n = NV50_2D_PATTERN_R5G6B5__LEN; break;
    default: mthd = NV50_2D_PATTERN_X8R8G8B8(0); n = NV50_2D_PATTERN_X8R8G8B8__LEN; break;
    }
    pattern_offset_select(p, off_x, off_y, NV50_2D_PATTERN_SELECT_COLOR);
    pb_begin(p, NV50_SUBCH_2D, mthd, n);
    for (i = 0; i < n; i++)
        pb_push(p, cells[i]);
}
