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
 * rgb += ((M + 0.5) / 16 - 0.5) / (2^bits - 1) per channel, saturated, the
 * alpha untouched. With round-to-nearest conversion to UNORM this is the
 * classic ordered dither: a value v = n + f (n whole, in steps of the
 * channel) comes out as n + 1 at the ~16 f positions with the largest M,
 * so the 4x4 average is v within 1/32 step, and a value the target holds
 * exactly (f = 0) is never changed (|offset| <= 15/32 step < 1/2).
 * The divisor is 2^bits - 1 (UNORM steps), not 2^bits.
 *
 * The position input is gl_FragCoord-like (ir.h IR_SEM_POSITION): pixel
 * centres at x + 0.5 on NV50. The floors are taken of x + 1/4, x/2 + 1/8,
 * x/4 + 1/16: each argument lies 1/16 or more inside its step whether
 * the centres are at x + 0.5 or at x, so either convention gives the
 * pixel's own X and Y.
 *
 * Cost: 11 IR instructions; 41 NV50 instructions more for the default
 * stage-0 program (16 -> 57, test_ffkeys prints it), of which 2 are the
 * position's x and y interpolants and 11 immediate loads. Only in programs
 * whose key or option asks for it; NONE emits nothing.
 *
 * Portable C99 subset (CLAUDE.md rule 2).
 */
#include "shader.h"
#include "frontend/ffgen.h"

void ffg_dither(struct ffg *g, u32 mode, s32 rgb)
{
    s32 ps, f, b;
    float sr, sg, sb;
    if (mode == SH_PS_DITHER_NONE || mode > SH_PS_DITHER_444) return;
    if (mode == SH_PS_DITHER_565) { sr = sb = 1.0f / 31.0f; sg = 1.0f / 63.0f; }
    else if (mode == SH_PS_DITHER_555) { sr = sg = sb = 1.0f / 31.0f; }
    else { sr = sg = sb = 1.0f / 15.0f; }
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
    /* f.xy = (x0 y0, x1 y1); f.z = M / 16 - 15/32 */
    ffg_op2(g, IR_OP_MUL, ffg_dt(f, IR_MASK_X | IR_MASK_Y), ffg_swz(ffg_t(b), FFG_X, FFG_Z, FFG_X, FFG_Z),
            ffg_swz(ffg_t(b), FFG_Y, FFG_W, FFG_Y, FFG_W));
    ffg_op2(g, IR_OP_DP4, ffg_dt(f, IR_MASK_Z), ffg_t(b), ffg_l(0.5f, 0.75f, 0.125f, 0.1875f));
    ffg_op2(g, IR_OP_ADD, ffg_dt(f, IR_MASK_Z), ffg_t(f), ffg_neg(ffg_rep(ffg_t(f), FFG_X)));
    ffg_op(g, IR_OP_MAD, ffg_dt(f, IR_MASK_Z), ffg_rep(ffg_t(f), FFG_Y), ffg_l1(-0.25f), ffg_t(f));
    ffg_op2(g, IR_OP_ADD, ffg_dt(f, IR_MASK_Z), ffg_t(f), ffg_l1(-15.0f / 32.0f));
    ffg_op(g, IR_OP_MAD, ffg_dt(rgb, IR_MASK_XYZ), ffg_rep(ffg_t(f), FFG_Z), ffg_l(sr, sg, sb, 0.0f),
           ffg_t(rgb))->dst.sat = 1;
}
