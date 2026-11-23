/* SPDX-License-Identifier: MIT */
/*
 * dxtref.h - S3TC blocks decoded for the tests (docs/history/plans/s3tc-plan.md
 * 3.8): the reference the codec's host test (test_gl_dxtc), the fake's
 * sampling of the DXT storages (fake.c) and the s3tc scenes' models judge
 * against. Written from the extension's appendix
 * (GL_EXT_texture_compression_s3tc, "S3TC Compressed Texture Image
 * Formats") and docs/hw/3d.md "Formats", independently of gl/dxtc.c, which
 * it must not include or share code with.
 *
 * Two decodes:
 * - DXTREF_SPEC, the appendix's arithmetic: the endpoints unpacked as
 *   UNSIGNED_SHORT_5_6_5 (c / 31, c / 63), the interpolations in exact
 *   fractions, each result rounded to the nearest byte (255 v); DXT3 and
 *   DXT5 colour blocks always in four-colour mode. gl-ref judges Mesa
 *   with it and a tolerance of 1 (Mesa truncates its thirds);
 * - DXTREF_CARD, the G92's decode as measured: the endpoints by bit
 *   replication (as the 16-bit formats, docs/hw/3d.md), DXT1 by NVIDIA's
 *   interpolation (red and blue (2a + b) * 22 / 8 and (a + b) * 33 / 8 from
 *   the 5-bit values, green from the 8-bit expansions by the d formula,
 *   C division; d3dtest, 2026-11-03), DXT3's alpha a * 17; DXT5's
 *   interpolated alpha 1, 2 or 4 units from the endpoint nearer the index,
 *   a unit (72 + 1/4) / 512 of the endpoints' difference in eight-value
 *   mode and (96 + 1/4) / 512 in six-value mode (dxtref.c card_alpha);
 *   DXT3/5 colour blocks in four-colour mode whatever c0 and c1; index 3 of
 *   a three-colour RGB DXT1 block opaque black. Every endpoint pair and
 *   index of the four formats sampled on the card is this decode exactly
 *   (gl-gpu gdxt's tables, the plan's T1-T3, 2026-11-23).
 *
 * Texels come out as RGBA bytes, 16 a block in row-major order (texel
 * (x, y) of the block at 4 (4 y + x)). Plain C without the C runtime (gltest
 * links none).
 */
#ifndef NV50_GL_DXTREF_H
#define NV50_GL_DXTREF_H

/* the four formats, as GL names them */
#define DXTREF_DXT1_RGB  0      /* GL_COMPRESSED_RGB_S3TC_DXT1_EXT: alpha one */
#define DXTREF_DXT1      1      /* GL_COMPRESSED_RGBA_S3TC_DXT1_EXT: index 3 of a three-colour block transparent */
#define DXTREF_DXT3      2      /* GL_COMPRESSED_RGBA_S3TC_DXT3_EXT */
#define DXTREF_DXT5      3      /* GL_COMPRESSED_RGBA_S3TC_DXT5_EXT */

/* the decodes */
#define DXTREF_SPEC      0
#define DXTREF_CARD      1

/* the bytes of a block of format fmt: 8 or 16 */
unsigned dxtref_block_bytes(int fmt);
/* the bytes of a w x h image of format fmt (the appendix: ceil(w / 4) ceil(h / 4) blocks) */
unsigned dxtref_image_bytes(int fmt, int w, int h);
/* the 16 texels of one block */
void dxtref_block(int fmt, int card, const unsigned char *block, unsigned char rgba[64]);
/* texel (x, y) of a w-texel-wide image of blocks (the appendix's addressing) */
void dxtref_texel(int fmt, int card, const unsigned char *image, int w, int x, int y, unsigned char rgba[4]);

#endif /* NV50_GL_DXTREF_H */
