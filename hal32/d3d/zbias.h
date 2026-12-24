/* SPDX-License-Identifier: MIT */
/*
 * zbias.h - D3DRS_ZBIAS (DX5-DX8) as the 3D class's polygon offset
 * (d3d/draw.c emit_rs, hal32/design.md section 14). Header only, free
 * of Windows types: hal32/tests/test_zbias.c pins the values.
 *
 * ZBIAS n (0..16, larger is nearer) is n steps of the Z format the
 * application asked for, toward the viewer. DX7 and DX8 contexts
 * (ContextCreate interface 3 and 4) add a slope factor of -n, Wine's
 * legacy depth bias (ffp_gl.c WINED3D_LEGACY_DEPTH_BIAS): the DX7 and
 * DX8 games and 3DMark2001 SE ran with it from 2026-11-13 on, their
 * decals included. Pre-DX7 contexts (interface 0 to 2) get no slope
 * term: on a surface seen at a grazing angle it is many times the
 * units, and Motorhead's shadow on the road, ZBIAS 16 through
 * IDirect3DDevice2, came 34 times as far forward as its 16 steps and
 * lay over the car (docs/software.md "Motorhead"). The decision and its
 * reasons: docs/history.md 2026-12-13.
 *
 * The units (zbias_offset): on Z32_FLOAT, whose GL unit is
 * 2^(e - 23) for the primitive's largest depth in [2^e, 2^(e+1)):
 * 2^-24 over [0.5, 1), where a perspective scene's depths mostly lie,
 * i.e. a 24-bit buffer's unit. A 16-bit buffer's unit is 256 of those.
 * The method takes GL's units on a Z32_FLOAT buffer: Mesa's
 * nv50_state.c sends `offset_units * 2.0f`, which measured twice the
 * offset (d3d8test's `ZBIAS` sweeps, 2026-11-13: 2 steps a unit at 0.5
 * and 0.9, D16 and D24S8, docs/hw/3d.md "Depth and stencil").
 */
#ifndef NV50HAL_ZBIAS_H
#define NV50HAL_ZBIAS_H

#include "nv50core/types.h"

#define ZBIAS_MAX 16u
#define ZBIAS_SLOPE_IF 3u       /* the first interface with the slope factor: DX7 */

/* The polygon offset of ZBIAS `bias` on a Z buffer the application made
 * with `zbpp` bits (16, or 24/32), in a context of interface `dxif`
 * (ContextCreate's: 0 to 2 before DX7, 3 DX7, 4 DX8). Returns 0 when
 * there is no offset (the POLYGON_OFFSET_*_ENABLE value), else 1 with
 * the FACTOR and UNITS values. */
static __inline int zbias_offset(u32 bias, u32 zbpp, u32 dxif, float *factor, float *units)
{
    if (bias > ZBIAS_MAX) bias = ZBIAS_MAX;
    *factor = dxif >= ZBIAS_SLOPE_IF ? -(float)bias : 0.0f;
    *units = -(float)bias * (zbpp == 16 ? 256.0f : 1.0f);
    return bias != 0;
}

/* A 24-bit Z buffer that serves a 16-bit request (zconv24.h, docs/hw/3d.md
 * "The scaled 24-bit Z buffer"): g stored integers make one 16-bit step,
 * at every depth. Only pre-DX7 contexts bind one, so there is no slope
 * factor.
 * ZBIAS n is n whole steps, n g stored integers, toward the viewer: on a
 * card that adds the offset before it rounds, the stored value moves by
 * exactly n g. `upi` is the polygon-offset units one stored integer
 * takes: 1 when a unit is one stored integer, 2 when it is half of one
 * (the probe decides). Returns as zbias_offset. */
static __inline int zbias_offset24(u32 bias, u32 g, u32 upi, float *factor, float *units)
{
    if (bias > ZBIAS_MAX) bias = ZBIAS_MAX;
    *factor = 0.0f;
    *units = -(float)(bias * g * upi);
    return bias != 0;
}

/* The lean of a pass that only tests and only modulates, on such a
 * buffer: e eighths of a 16-bit step (u = e/8: 1, 2 or 4 for 1/8, 1/4,
 * 1/2) toward the side that passes, as an offset of window depth for
 * zconv24.h z24_viewport's translate: -u g / (2^24 - 1) under
 * LESSEQUAL, +u g / (2^24 - 1) under GREATEREQUAL, 0 under any other
 * test. Such a pass then passes over a surface at most u behind the one
 * it lies on, and never over one 1/g + u or more behind (at g = 1: one
 * step plus u). ZBIAS adds to it. `zfunc` is D3DCMPFUNC's value. */
#define ZBIAS_CMP_LESSEQUAL    4u
#define ZBIAS_CMP_GREATEREQUAL 7u

static __inline double zbias_lean24(u32 eighths, u32 g, u32 zfunc)
{
    double l = (double)eighths * (double)g / 8.0 / 16777215.0;
    return zfunc == ZBIAS_CMP_LESSEQUAL ? -l : zfunc == ZBIAS_CMP_GREATEREQUAL ? l : 0.0;
}

#endif
