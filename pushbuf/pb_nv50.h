/* SPDX-License-Identifier: MIT */
/*
 * pb_nv50.h - NV50 command sequences every client of a channel emits:
 * the per-channel object setup and the 2D operations of the desktop.
 *
 * Shared by nv50tool (tools/linux), the Win98 test clients and, later,
 * nv50.drv and nv50hal.dll, so they all emit the same methods. Plain C89
 * like pb.h; needs core/ on the include path for the method headers.
 *
 * The caller reserves ring space (pb_space) for each call with the word
 * counts below; pb_nv50_hwctx reserves its own.
 */
#ifndef NV50_PB_NV50_H
#define NV50_PB_NV50_H

#include "pb.h"

/* Mesa nv50_screen_init_hwctx, the part we use: bind M2MF, 2D and 3D to
 * NV50_SUBCH_* with the core's object handles, point their DMA slots at
 * the notify and VRAM objects, 2D defaults (SRCCOPY, no clip, no colour
 * key, safe overlap). Returns 0, or 1 if the ring has no room. */
int  pb_nv50_hwctx(struct pb *p);

/* 2D surface, pitch-linear: src != 0 sets the source, else the
 * destination. 9 words. */
#define PB_NV50_2D_SURFACE_WORDS 11
void pb_nv50_2d_surface(struct pb *p, int src, gpu_addr addr, u32 pitch, u32 width, u32 height, u32 format);
/* a block-linear surface (one layer; tile_mode as Mesa's level tile_mode,
 * 0 = one GOB high) */
void pb_nv50_2d_surface_tiled(struct pb *p, int src, gpu_addr addr, u32 tile_mode, u32 width, u32 height, u32 format);
/* A level of a block-linear 3D texture (g3d_tex.h g3d_tex_level3d:
 * tile_mode the level's with its depth bits, depth the level's slices,
 * width x height its blocks) as a surface: Mesa's nv50_2d_texture_set /
 * nv50_2d_transfer_rect, DST_DEPTH and DST_LAYER or the SRC pair. A slice
 * z is addressed in one of two ways:
 *   - addr = the level's start + g3d_tex_zslice(level, z), layer 0: for a
 *     source and a destination alike;
 *   - addr = the level's start, layer z: a destination only. The card
 *     answers a source layer other than 0 with DATA_ERROR INVALID_VALUE
 *     (gl-gpu g3d3d, 2026-11-22; Mesa never sends one).
 * The function above is its depth 1, layer 0 case.
 * PB_NV50_2D_SURFACE_WORDS words. */
void pb_nv50_2d_surface_tiled3d(struct pb *p, int src, gpu_addr addr, u32 tile_mode, u32 depth, u32 layer, u32 width,
                                u32 height, u32 format);

/* M2MF copy of h rows of w * cpp bytes between two surfaces, each
 * pitch-linear (pitch != 0) or block-linear (pitch 0, tile mode tm: the
 * surface's full w x h pixels describe its tiling), from (0, 0) to
 * (0, 0); Mesa nv50_transfer.c nv50_m2mf_transfer_rect, the engine
 * Mesa moves CPU-visible (system memory) data with (the 2D engine
 * writing system memory ran at 60 MB/s, 2026-11-12). Up to
 * PB_NV50_M2MF_RECT_WORDS words for h <= 2047. */
#define PB_NV50_M2MF_RECT_WORDS 40
void pb_nv50_m2mf_rect(struct pb *p, gpu_addr dst, u32 dst_pitch, u32 dst_tm, gpu_addr src, u32 src_pitch, u32 src_tm,
                       u32 w, u32 h, u32 cpp);
/* rows y0 .. y0 + rows - 1 of the same w x h surfaces, to the same rows
 * (a band of a copy, so the CPU can work on one band while the next is
 * copied: d3d/shadow.c zeta_resolve); the same words for rows <= 2047 */
void pb_nv50_m2mf_rows(struct pb *p, gpu_addr dst, u32 dst_pitch, u32 dst_tm, gpu_addr src, u32 src_pitch, u32 src_tm,
                       u32 w, u32 h, u32 y0, u32 rows, u32 cpp);
/* the rectangle at (x, y), w x rows elements of cpp bytes, of a block-linear
 * src_w x src_h surface (tile mode src_tm) to the start of a pitch-linear
 * one (Mesa nv50_m2mf_transfer_rect: TILING_POSITION_IN takes x in bytes):
 * a read-back of part of a render target or a depth buffer (gl/fb.c).
 * src_w * cpp at most 65536 (Mesa: M2MF breaks past it on tiled surfaces).
 * PB_NV50_M2MF_OUT_WORDS for rows <= 2047, 13 more for each further 2047. */
#define PB_NV50_M2MF_OUT_WORDS 24
void pb_nv50_m2mf_out(struct pb *p, gpu_addr dst, u32 dst_pitch, gpu_addr src, u32 src_tm, u32 src_w, u32 src_h, u32 x,
                      u32 y, u32 w, u32 rows, u32 cpp);

/* Solid rectangle [x0, x1) x [y0, y1) in the destination surface. 9 words. */
#define PB_NV50_2D_FILL_WORDS 9
void pb_nv50_2d_fill(struct pb *p, u32 format, u32 color, u32 x0, u32 y0, u32 x1, u32 y1);

/* Unscaled point-sampled copy of w x h from (sx, sy) in the source surface
 * to (dx, dy) in the destination. 17 words. */
#define PB_NV50_2D_BLIT_WORDS 17
void pb_nv50_2d_blit(struct pb *p, u32 dx, u32 dy, u32 w, u32 h, u32 sx, u32 sy);

/* Scaled point-sampled copy to the dw x dh rectangle at (dx, dy): the
 * source position of destination pixel (dx + i, dy + j) steps by du per
 * pixel from (sx, sy), all in 32.32 fixed point given as integer part and
 * fraction (BLIT_DU_DX / DV_DY / SRC_X / SRC_Y). Where inside a pixel the
 * engine samples is a property of the hardware the caller has to match
 * (docs/history/hardware-2026-12-13.md). 17 words. */
#define PB_NV50_2D_BLIT_SCALED_WORDS 17
void pb_nv50_2d_blit_scaled(struct pb *p, u32 dx, u32 dy, u32 dw, u32 dh, u32 du_int, u32 du_frac, u32 dv_int,
                            u32 dv_frac, u32 sx_int, u32 sx_frac, u32 sy_int, u32 sy_frac);

/* The same with the BLIT_CONTROL word given: NV50_2D_BLIT_CONTROL_FILTER_*
 * (point sampled, or bilinear: the multisample resolve of
 * core/msaa.h) | NV50_2D_BLIT_CONTROL_ORIGIN_* (where the engine takes
 * SRC + i * DU to be: ORIGIN_CENTER is the measured point-sampling rule,
 * CORNER what Mesa's resolve uses). The integer parts of SRC_X / SRC_Y are
 * signed (rnndb: "int"); a replication upload starts before the first
 * element. 17 words. */
#define PB_NV50_2D_BLIT_CTL_WORDS 17
void pb_nv50_2d_blit_ctl(struct pb *p, u32 control, u32 dx, u32 dy, u32 dw, u32 dh, u32 du_int, u32 du_frac,
                         u32 dv_int, u32 dv_frac, s32 sx_int, u32 sx_frac, s32 sy_int, u32 sy_frac);

/* Colour key for the blits that follow: COLOR_KEY_FORMAT, COLOR_KEY,
 * COLOR_KEY_ENABLE (format NV50_2D_COLOR_KEY_FORMAT_*). 4 words. */
#define PB_NV50_2D_COLOR_KEY_WORDS 4
void pb_nv50_2d_color_key(struct pb *p, u32 enable, u32 format, u32 key);

/* Raster operation for the fills and blits that follow: rop3 in Windows'
 * encoding (pattern 0xF0, source 0xCC, destination 0xAA), the ROP register
 * the 2D engine applies with OPERATION_ROP (nouveau's X driver writes the
 * same codes, envytools graph/2d/intro.rst). operation is
 * NV50_2D_OPERATION_SRCCOPY (rop3 ignored) or _ROP. For a fill, the
 * source is the fill colour. 4 words. */
#define PB_NV50_2D_OPERATION_WORDS 4
void pb_nv50_2d_operation(struct pb *p, u32 operation, u32 rop3);

/* 8x8 two-colour pattern: bits in Windows' order (one byte per row, row 0
 * in the low byte of bits_lo, the most significant bit of each byte is
 * the leftmost pixel: PATTERN_BITMAP_FORMAT CGA6), c0 for 0 bits, c1 for 1
 * bits, in color_format (NV50_2D_PATTERN_COLOR_FORMAT_*). The pattern
 * pixel for destination (x, y) is ((y + off_y) & 7, (x + off_x) & 7)
 * (PATTERN_OFFSET, envytools graph/2d/pattern.rst). 11 words. */
#define PB_NV50_2D_PATTERN_MONO_WORDS 11
void pb_nv50_2d_pattern_mono(struct pb *p, u32 off_x, u32 off_y, u32 color_format,
                             u32 c0, u32 c1, u32 bits_lo, u32 bits_hi);

/* 8x8 colour pattern in the destination's own pixel format, raster order
 * (cell y * 8 + x), packed into words as the surface stores it: 64 words
 * at 32 bpp (X8R8G8B8), 32 at 16 bpp (R5G6B5, the first pixel in the low
 * half), 16 at 8 bpp (Y8). The DIB engine's realised brush bits have this
 * layout. Up to PB_NV50_2D_PATTERN_COLOR_WORDS words. */
#define PB_NV50_2D_PATTERN_COLOR_WORDS 68
void pb_nv50_2d_pattern_color(struct pb *p, u32 off_x, u32 off_y, u32 bpp, const u32 PB_FAR *cells);

#endif
