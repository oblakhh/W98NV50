/* SPDX-License-Identifier: MIT */
/*
 * dblend.h - which blended draws carry the dither through the blend
 * (shader/frontend/dither.c, hal32/design.md section 24). Header only, free of
 * Windows types: hal32/tests/test_dblend.c pins the table.
 *
 * In such a draw the pixel program multiplies its colour by the source
 * factor, and the card gets another factor in its place. A program of one
 * form with the factor of the other draws a wrong picture. So prepare()
 * asks dblend_form() once a draw, before it picks the programs, and keeps the
 * answer in ff.rt_dblend: the key, the ps 1.x epilogue and emit_rs()'s
 * dblend_src() all take it from there, and a new answer marks the render
 * states dirty.
 */
#ifndef NV50HAL_DBLEND_H
#define NV50HAL_DBLEND_H

#include "nv50core/types.h"
#include "frontend/keys.h"

/* D3DBLEND_*, D3DBLENDOP_ADD */
#define DBL_ONE         2u
#define DBL_SRCALPHA    5u
#define DBL_INVSRCALPHA 6u
#define DBL_OP_ADD      1u

/* enum ffps_dblend for ALPHABLENDENABLE, BLENDOP (0, never set, is ADD) and
 * the factors with the BOTH forms resolved; dither: ff_dither_mode() */
static __inline u32 dblend_form(u32 dither, u32 blend, u32 op, u32 src, u32 dst)
{
    if (dither == FFPS_DITHER_NONE || !blend || op > DBL_OP_ADD) return FFPS_DBLEND_NONE;
    if (src == DBL_SRCALPHA && dst == DBL_INVSRCALPHA) return FFPS_DBLEND_SRCALPHA;
    return FFPS_DBLEND_NONE;
}

/* the colour's source factor to send with a program of this form */
static __inline u32 dblend_src(u32 form, u32 src)
{
    return form == FFPS_DBLEND_SRCALPHA ? DBL_ONE : src;
}

#endif
