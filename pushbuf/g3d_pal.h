/* SPDX-License-Identifier: MIT */
/*
 * g3d_pal.h - 8-bit paletted textures (docs/history/plans/paletted.md 3.1): the
 * card samples no indexed format, so a client keeps a texture's indices
 * and gives the card a copy whose texels are the palette's entries. This
 * is the conversion both drivers share: a table of 256 words in the
 * copy's byte order, built once a palette change, and rows of indices
 * looked up in it. The copies are G3D_TF_BGRA8 (Direct3D's A8R8G8B8, the
 * HAL) or G3D_TF_RGBA8 (OpenGL's RGBA bytes, gl/pal.c). Every client is
 * little-endian (x86): a word's first byte in memory is its low byte.
 *
 * Only arithmetic lives here: where the indices and the copy live, when a
 * copy is made again and the uploads are the client's. 32-bit clients
 * only, like g3d_tex.h; needs -Icore.
 */
#ifndef NV50_G3D_PAL_H
#define NV50_G3D_PAL_H

#include "nv50core/types.h"

#define G3D_PAL_N 256           /* the entries of a table: every 8-bit index */

/* the word of one entry (components 0..255) in the byte order of copy
 * format tf: G3D_TF_BGRA8 (B, G, R, A in memory) or G3D_TF_RGBA8 (R, G,
 * B, A); any other tf is taken as G3D_TF_BGRA8 */
u32 g3d_pal_word(u32 tf, u32 r, u32 g, u32 b, u32 a);

/* a table from `width` entries of R, G, B, A bytes (a power of two, 1 to
 * 256): entry i of the table is entry i & (width - 1), so an index at or
 * above the width reads its low bits only (GL_EXT_paletted_texture,
 * "Palette Specification Commands") and g3d_pal_row needs no mask */
void g3d_pal_table(u32 *table, u32 tf, const u8 *rgba, u32 width);

/* entries start .. start + n - 1 of a G3D_TF_BGRA8 table from DirectDraw
 * PALETTEENTRYs (peRed, peGreen, peBlue, peFlags in memory): alpha is
 * peFlags for a palette made with DDPCAPS_ALPHA (`alpha` set), else 0xff.
 * Entries beyond 256 are dropped */
void g3d_pal_table_dd(u32 *table, u32 start, const u8 *pe, u32 n, int alpha);

/* n indices into n texels of the copy: dst[i] = table[idx[i]] */
void g3d_pal_row(u32 *dst, const u8 *idx, u32 n, const u32 *table);

#endif /* NV50_G3D_PAL_H */
