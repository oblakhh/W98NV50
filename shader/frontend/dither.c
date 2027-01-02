/* SPDX-License-Identifier: MIT */
/*
 * dither.c - D3DRS_DITHERENABLE: an ordered dither of the colour before
 * the ROP converts it to a 16-bpp target. The NV50 3D class has no dither
 * switch (none in rnndb's nv50_3d.xml, none in Mesa's nv50 driver, which
 * ignores pipe_blend_state.dither), so the pixel program does it: shared
 * by the fixed-function pixel generator (ffps.c, key `dither`) and the
 * epilogue behind a ps 1.x shader (d3dsm.c, sh_parse_opts.ps_dither).
 *
 * The 4x4 Bayer matrix by window pixel (X, Y) = (x mod 4, y mod 4), rows
 * Y = 0..3:
 *
 *      0  8  2 10
 *     12  4 14  6        M = 4 * B2(x0, y0) + B2(x1, y1) with the bits
 *      3 11  1  9        X = 2 x1 + x0, Y = 2 y1 + y0 and
 *     15  7 13  5        B2(a, b) = 2 (a xor b) + b = 2a + 3b - 4ab,
 *
 * so M = 8 x0 + 12 y0 + 2 x1 + 3 y1 - 16 x0 y0 - 4 x1 y1 (no integer ops
 * needed: the bits come from floors, x0 = floor(x) - 2 floor(x / 2) and
 * x1 = floor(x / 2) - 2 floor(x / 4)).
 *
 * The target holds q / n (n = 2^bits - 1); the ideal ordered dither
 * writes q = floor(v n + (M + 0.5) / 16): a value the target holds is
 * never changed, any other one v n = q0 + f comes out as q0 + 1 at the
 * ~16 f positions with the largest M, so the 4x4 average is v within
 * 1/32 step.
 *
 * What the G92's ROP does with a float into a 16-bpp target (measured
 * 2026-11-10, docs/history/hardware-2026-12-13.md): it makes an 8-bit value and keeps its
 * top bits, q = r8 >> (8 - bits); r8 is round(255 c) for an 8-bit input
 * (960 of 7680 undithered channel values off round(c n), exactly the
 * ones that rule predicts), but not exactly at the half-way points: a
 * value up to 0.017 above k + 0.5 still gives k (30 of 2560 dithered
 * pixels of the second VM run; truncating c to 12 bits before rounding
 * reproduces exactly those). So the program computes q itself and
 * writes the middle of q's 8-bit bucket, which any such rounding maps
 * back to q (a margin of (s - 1) / 2 >= 1.5 eighths-of-a-step either
 * side), with s = 2^(8 - bits):
 *
 *     q = floor(v n + (M + 0.5) / 16),   c' = sat((s q + (s - 1) / 2) / 255)
 *
 * per channel (saturating c' also clamps a v outside [0, 1] behind a
 * pixel shader). The floor in fp32 is exact for 8-bit inputs: v n + (M +
 * 0.5) / 16 is a multiple of 1/8160 and never closer than that to a
 * whole number unless it is one. The alpha is untouched.
 *
 * The position input is gl_FragCoord-like (ir.h IR_SEM_POSITION): pixel
 * centres at x + 0.5 on NV50. The floors are taken of x + 1/4, x/2 + 1/8,
 * x/4 + 1/16: each argument lies 1/16 or more inside its step whether
 * the centres are at x + 0.5 or at x, so either convention gives the
 * pixel's own X and Y.
 *
 * The blend form (SH_PS_DBLEND_SRCALPHA: SRCALPHA, INVSRCALPHA). A card
 * that blends a dithered colour multiplies the dither by the layer's
 * alpha, and what is left of it crosses no step. So the program
 * multiplies by the source factor itself and adds the dither to the
 * product, and the HAL sends ONE in its place. With c = sat(rgb), a =
 * sat(alpha), D = (M + 0.5) / 16:
 *
 *     t    = min(1, 255 a / 8)
 *     k    = s D - 0.5 + 0.02 - 255 c (1 - s n / 255)
 *     rgb' = sat(c a + t k / 255)
 *
 * t takes the dither away where the layer fades out: alpha 0 writes 0 and
 * changes no pixel. The last term of k moves the steps the card cuts at
 * (every s) to where the levels are (every 255 / n), with the layer's
 * own colour as the estimate of the result. Alpha 1 is the plain form's
 * dither. The saturates are what the card does before it multiplies. The
 * alpha leaves as it came: the card still takes INVSRCALPHA from it. The
 * numbers that are the card's stand in dither.h.
 *
 * Cost: 14 IR instructions, 17 in the blend form; test_ffkeys prints the NV50 instructions
 * added for the default stage-0 program (2 of them the position's x and
 * y interpolants, many of the rest immediate loads).
 * Only in programs whose key or option asks for it; NONE emits nothing.
 *
 * Portable C99 subset (CLAUDE.md rule 2).
 */
#include "shader.h"
#include "frontend/ffgen.h"
#include "frontend/dither.h"

static float steps(u32 bits) { return (float)((1u << bits) - 1u); }

void ffg_dither(struct ffg *g, u32 mode, u32 form, s32 rgb)
{
    s32 ps, f, b;
    u32 bits[3], c;
    float nn[3], sc[3], mid[3], cut[3];
    if (mode == SH_PS_DITHER_NONE || mode > SH_PS_DITHER_444) return;
    bits[0] = bits[2] = mode == SH_PS_DITHER_444 ? 4u : 5u;
    bits[1] = mode == SH_PS_DITHER_565 ? 6u : bits[0];
    for (c = 0; c < 3; c++) {
        float s = (float)(1u << (8u - bits[c]));
        nn[c] = steps(bits[c]);
        sc[c] = s / 255.0f;
        mid[c] = (s - 1.0f) * 0.5f / 255.0f;
        cut[c] = -DBLEND_CUT(s, nn[c]);
    }
    ps = ffg_in(g, IR_SEM_POSITION, 0);
    f = ffg_temp(g);
    b = ffg_temp(g);
    /* f = floor(x / 2, y / 2, x / 4, y / 4), b.xy = floor(x, y) */
    ffg_op(g, IR_OP_MAD, ffg_dt(f, IR_MASK_XYZW), ffg_swz(ffg_i(ps), FFG_X, FFG_Y, FFG_X, FFG_Y),
           ffg_l(0.5f, 0.5f, 0.25f, 0.25f), ffg_l(0.125f, 0.125f, 0.0625f, 0.0625f));
    ffg_op1(g, IR_OP_FLR, ffg_dt(f, IR_MASK_XYZW), ffg_t(f));
    ffg_op2(g, IR_OP_ADD, ffg_dt(b, IR_MASK_X | IR_MASK_Y), ffg_i(ps), ffg_l1(0.25f));
    ffg_op1(g, IR_OP_FLR, ffg_dt(b, IR_MASK_X | IR_MASK_Y), ffg_t(b));
    /* b = (x0, y0, x1, y1) */
    ffg_op(g, IR_OP_MAD, ffg_dt(b, IR_MASK_X | IR_MASK_Y), ffg_t(f), ffg_l1(-2.0f), ffg_t(b));
    ffg_op(g, IR_OP_MAD, ffg_dt(b, IR_MASK_Z | IR_MASK_W), ffg_t(f), ffg_l1(-2.0f),
           ffg_swz(ffg_t(f), FFG_X, FFG_Y, FFG_X, FFG_Y));
    /* f.xy = (x0 y0, x1 y1); f.z = M / 16 */
    ffg_op2(g, IR_OP_MUL, ffg_dt(f, IR_MASK_X | IR_MASK_Y), ffg_swz(ffg_t(b), FFG_X, FFG_Z, FFG_X, FFG_Z),
            ffg_swz(ffg_t(b), FFG_Y, FFG_W, FFG_Y, FFG_W));
    ffg_op2(g, IR_OP_DP4, ffg_dt(f, IR_MASK_Z), ffg_t(b), ffg_l(0.5f, 0.75f, 0.125f, 0.1875f));
    ffg_op2(g, IR_OP_ADD, ffg_dt(f, IR_MASK_Z), ffg_t(f), ffg_neg(ffg_rep(ffg_t(f), FFG_X)));
    ffg_op(g, IR_OP_MAD, ffg_dt(f, IR_MASK_Z), ffg_rep(ffg_t(f), FFG_Y), ffg_l1(-0.25f), ffg_t(f));
    ffg_op2(g, IR_OP_ADD, ffg_dt(f, IR_MASK_Z), ffg_t(f), ffg_l1(1.0f / 32.0f));
    if (form == SH_PS_DBLEND_SRCALPHA) {
        /* b = (c, a) saturated, f.w = t, f.xyz = k / 255; rgb = sat(c a + t k / 255) */
        ffg_sat(g, ffg_dt(b, IR_MASK_XYZW), ffg_t(rgb));
        ffg_op2(g, IR_OP_MUL, ffg_dt(f, IR_MASK_W), ffg_t(b), ffg_l1(255.0f / DBLEND_WHOLE))->dst.sat = 1;
        ffg_op(g, IR_OP_MAD, ffg_dt(f, IR_MASK_XYZ), ffg_rep(ffg_t(f), FFG_Z), ffg_l(sc[0], sc[1], sc[2], 0.0f),
               ffg_l1((DBLEND_TIE - DBLEND_ROUND) / 255.0f));
        ffg_op(g, IR_OP_MAD, ffg_dt(f, IR_MASK_XYZ), ffg_t(b), ffg_l(cut[0], cut[1], cut[2], 0.0f), ffg_t(f));
        ffg_op2(g, IR_OP_MUL, ffg_dt(f, IR_MASK_XYZ), ffg_t(f), ffg_rep(ffg_t(f), FFG_W));
        ffg_op(g, IR_OP_MAD, ffg_dt(rgb, IR_MASK_XYZ), ffg_t(b), ffg_rep(ffg_t(b), FFG_W), ffg_t(f))->dst.sat = 1;
        return;
    }
    /* b.xyz = q = floor(rgb n + (M + 0.5) / 16); rgb = sat((s q + (s - 1) / 2) / 255) */
    ffg_op(g, IR_OP_MAD, ffg_dt(b, IR_MASK_XYZ), ffg_t(rgb), ffg_l(nn[0], nn[1], nn[2], 1.0f), ffg_rep(ffg_t(f), FFG_Z));
    ffg_op1(g, IR_OP_FLR, ffg_dt(b, IR_MASK_XYZ), ffg_t(b));
    ffg_op(g, IR_OP_MAD, ffg_dt(rgb, IR_MASK_XYZ), ffg_t(b), ffg_l(sc[0], sc[1], sc[2], 0.0f),
           ffg_l(mid[0], mid[1], mid[2], 0.0f))->dst.sat = 1;
}
