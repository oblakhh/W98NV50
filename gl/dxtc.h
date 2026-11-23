/* SPDX-License-Identifier: MIT */
/*
 * dxtc.h - the S3TC codec of gl/ (docs/history/plans/s3tc-plan.md WP1, D1, D6):
 * blocks of the four storages GL_TH_DXT1_RGB, GL_TH_DXT1, GL_TH_DXT3 and
 * GL_TH_DXT5 (gl_int.h enum gl_th; GL_EXT_texture_compression_s3tc's
 * COMPRESSED_RGB_S3TC_DXT1, COMPRESSED_RGBA_S3TC_DXT1, _DXT3, _DXT5) from
 * and to RGBA bytes.
 *
 * Texels are RGBA bytes (R, G, B, A), a block's 16 in row-major order:
 * texel (x, y) of a block at byte 4 (4 y + x). A block is 8 bytes (DXT1)
 * or 16 (DXT3, DXT5), laid out as the extension's appendix says
 * (gl_th_bytes gives the size).
 *
 * The decoder is the card's (D6, docs/hw/3d.md "Formats"): what
 * glGetTexImage returns is what the G92 samples. The encoder measures its
 * error through that decoder. Both are integer code whose only C library
 * call is memcpy: the same input gives the same bytes on every compiler
 * and build. A th that is not a DXT storage does nothing.
 */
#ifndef NV50_GL_DXTC_H
#define NV50_GL_DXTC_H

#include "gl_int.h"

/* The encoder's tables (the best endpoint pair of each 8-bit value for
 * each channel and mode, the nearest 5- and 6-bit values), made once a
 * process in some 40000 steps. gl_dxt_encode calls it when it has not
 * run; gl/ encodes on one GL thread at a time (design.md 7), so a call
 * before the first encoding (gl_drv_open) only moves that time out of
 * the first image. */
void gl_dxt_init(void);

/* One block of storage th (a GL_TH_DXT* value) into its 16 texels:
 * - DXT1 (both): c0 > c1 four colours, else three and index 3 black; RGB
 *   DXT1 reads alpha 255 everywhere (index 3 opaque black, the plan's T1),
 *   RGBA DXT1 alpha 0 at index 3 of a three-colour block, 255 elsewhere;
 * - DXT3: alpha a * 17 of each 4-bit a; DXT5: the alpha block's eight- or
 *   six-value mode; their colour block always in four-colour mode (the
 *   extension's rule; on the card whatever c0 and c1, the plan's T3);
 * - colours: the endpoints by bit replication, the interpolations by
 *   NVIDIA's formulas (docs/hw/3d.md "Formats"); DXT5's interpolated alpha
 *   k units from the nearer endpoint p towards the other q, (512 p + k (w e
 *   + floor(e / 4)) + 256) / 512 with e = q - p, w 72 in eight-value mode
 *   (indices 2, 3, 5: k 1, 2, 4 from a0; 7, 6, 4 from a1) and 96 in
 *   six-value mode (2, 3 from a0; 5, 4 from a1; k 1, 2): the card's, every
 *   case measured (the plan's T2). */
void gl_dxt_decode(u32 th, const u8 *block, u8 rgba[64]);

/* 16 texels into one block of storage th:
 * - DXT1 RGBA: a texel with alpha below 128 is transparent (index 3 of a
 *   three-colour block: black, alpha 0), the others opaque (the
 *   extension's 0.5 rule); a block with a transparent texel is a
 *   three-colour block (c0 <= c1), one without a four-colour block
 *   (c0 > c1) or a three-colour block without index 3, whichever has the
 *   lower error;
 * - DXT1 RGB: alpha is ignored; a four-colour block, or a three-colour
 *   block (its mid point, and black at index 3) when that has the lower
 *   error;
 * - DXT1, both: c0 == c1 with every index 0 when one colour serves best;
 * - DXT3: each alpha the nearest 4-bit value (a * 17); DXT5: the alpha
 *   endpoints and indices of the least squared error the encoder finds
 *   (eight- or six-value mode), no texel further from its alpha than
 *   (max - min) / 13 + 1 of the block's alphas, exact for a block of one
 *   or two alphas or of 0, 255 and one more;
 * - DXT3, DXT5: the colour block always c0 > c1, or c0 == c1 with every
 *   index 0 (their decode never depends on the order, the plan's T3);
 * - colours: the endpoints and indices of the least squared RGB error
 *   (red, green, blue weighted 3:4:2, dxtc.c) the encoder finds under the
 *   card's decode: exact for a block of one colour whose channels are 5-
 *   and 6-bit values and for a block of two such colours; for any other
 *   single colour each channel's best endpoint pair from a table (four
 *   colours, and for DXT1 three: no block of one index whose other
 *   channels are exact decodes nearer, test_gl_dxtc); else the principal
 *   axis and up to two least-squares refits. */
void gl_dxt_encode(u32 th, const u8 rgba[64], u8 *block);

/* A row of blocks from h (1..4) rows of w (>= 1) texels, `stride` bytes
 * apart: blocks of ceil(w / 4), written one after the other. A block the
 * rows do not fill (w or h not a multiple of 4: a level of 1 or 2 texels,
 * the last column or row of a level) is filled with the texels it has,
 * repeated (texel (x mod w', y mod h') of its w' x h' part): each texel
 * of a level 1 or 2 wide weighs the same, and no byte outside the w x h
 * texels is read. */
void gl_dxt_encode_row(u32 th, const u8 *rows, u32 stride, u32 w, u32 h, u8 *blocks);

/* The texels of h (1..4) rows of w texels from a row of ceil(w / 4)
 * blocks, into rows `stride` bytes apart; texels of the blocks beyond w or
 * h are not written. */
void gl_dxt_decode_row(u32 th, const u8 *blocks, u32 w, u32 h, u8 *rows, u32 stride);

#endif /* NV50_GL_DXTC_H */
