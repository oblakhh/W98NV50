/* SPDX-License-Identifier: MIT */
/*
 * z24_gpu.h - the card probe of docs/history/plans/z24.md step 1 (`build/shader-gpu
 * z24`): a 24-bit integer Z buffer on the type-0x01 kinds (0x10 + ms,
 * 0x20 + ms) with the depth range scaled by s = 65535 g / (2^24 - 1), so
 * that g of its steps make one step of a 16-bit Z buffer. Its parts:
 *
 *   reg     0x100250 and the registers nouveau's rblock reads (P9)
 *   kinds   which (kind, ZETA_FORMAT) pairs draw at 1x, 2x, 4x, 8x without
 *           a trap, and where Z sits in the word (P1, P2)
 *   store   the float to Z24 rule of draws and CLEAR_DEPTH, raw and with
 *           the scale for g = 1, 4, 16 (P3)
 *   interp  sloped planes near z = 0 and z = 1 against the exact plane (P4)
 *   offset  POLYGON_OFFSET_UNITS and FACTOR on the scaled buffer (P5)
 *   lean    a test-only second pass 1 ulp behind under LESSEQUAL with
 *           VIEWPORT_TRANSLATE_Z lowered by u g / (2^24 - 1) (P6)
 *   range   DEPTH_RANGE and the depth clamp bits on the scaled range (P7)
 *   fill    the depth fill rate, Z24 against Z32_FLOAT with and without a
 *           depth written by the pixel program (P8)
 *
 * Every line that judges starts "z24: PASS" or "z24: FAIL"; "z24: info"
 * lines are measurements.
 */
#ifndef NV50_Z24_GPU_H
#define NV50_Z24_GPU_H

#include "gpu3d.h"

/* argv: any of the parts above (default all, in that order), kind=0x..
 * and fmt=0x.. (the pair parts store to fill use, default the first pair
 * `kinds` passes, else kind 0x20 with Z24_X8_UNORM), full (every v at
 * g = 4 and 16 in `store`), mismatch (`kinds` also tries the formats of
 * the other family, which trap and can leave PGRAPH busy until the next
 * run's core open resets it). 0 when every judged line passed. */
int gpu_z24(struct gpu3d *g, int argc, char **argv);

#endif
