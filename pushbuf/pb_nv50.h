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
#define PB_NV50_2D_SURFACE_WORDS 9
void pb_nv50_2d_surface(struct pb *p, int src, gpu_addr addr, u32 pitch, u32 width, u32 height, u32 format);

/* Solid rectangle [x0, x1) x [y0, y1) in the destination surface. 9 words. */
#define PB_NV50_2D_FILL_WORDS 9
void pb_nv50_2d_fill(struct pb *p, u32 format, u32 color, u32 x0, u32 y0, u32 x1, u32 y1);

/* Unscaled point-sampled copy of w x h from (sx, sy) in the source surface
 * to (dx, dy) in the destination. 17 words. */
#define PB_NV50_2D_BLIT_WORDS 17
void pb_nv50_2d_blit(struct pb *p, u32 dx, u32 dy, u32 w, u32 h, u32 sx, u32 sy);

#endif
