/* SPDX-License-Identifier: MIT */
/*
 * a2c.c - transparency antialiasing's sharpened alpha (core/msaa.h
 * nv50_taa_sharp_*; docs/history/plans/transparency-aa-plan.md TA5b). Alpha to
 * coverage turns a fragment's alpha into a sample mask the G92 dithers
 * over 2 x 2 pixels (docs/hw/3d.md "In OpenGL"), and the 3D class has no
 * switch for the dither (docs/hw/3d.md, 2026-12-02). A cutout texel
 * whose alpha lies inside (0, 1) would become a see-through stipple, so
 * the pixel program remaps the alpha steeply around the alpha test's
 * reference before the coverage takes it:
 *
 *     alpha' = sat((alpha - c) k + 128/255),   c = (4 P - 1) / 1020
 *
 * 128/255 covers half of a quad's samples, P is the smallest 8-bit alpha
 * the alpha test passes (core/msaa.h nv50_taa_pass8), c a quarter of an
 * 8-bit step below it. The width k is a constant (1..254: one mad) or, for
 * SH_PS_A2C_DERIV, 1 / max(|d alpha/dx| + |d alpha/dy|, 1/1024) from the
 * quad's derivatives (DSX, DSY: the backend's quadop), so that the band
 * of partial coverage is about a pixel wide whatever the magnification.
 * Shared by the fixed-function pixel generator (ffps.c, key a2c) and the
 * epilogue behind a ps 1.x shader (d3dsm.c, sh_parse_opts.ps_a2c); it
 * changes the alpha only, after the fog stage and the dither.
 *
 * Portable C99 subset (CLAUDE.md rule 2).
 */
#include "shader.h"
#include "frontend/ffgen.h"

void ffg_a2c(struct ffg *g, u32 width, u32 pass8, s32 cur)
{
    double c, k;
    s32 t;
    if (width == SH_PS_A2C_NONE) return;
    if (pass8 > 256) pass8 = 256;
    c = (4.0 * (double)pass8 - 1.0) / 1020.0;
    if (width != SH_PS_A2C_DERIV) {
        /* alpha' = sat(alpha k + (128/255 - c k)) */
        k = (double)width;
        ffg_op(g, IR_OP_MAD, ffg_dt(cur, IR_MASK_W), ffg_rep(ffg_t(cur), FFG_W), ffg_l1((float)k),
               ffg_l1((float)(128.0 / 255.0 - c * k)))->dst.sat = 1;
        return;
    }
    /* t.x = 1 / max(|dx| + |dy|, 1/1024); t.y = alpha - c */
    t = ffg_temp(g);
    ffg_op1(g, IR_OP_DSX, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_t(cur), FFG_W));
    ffg_op1(g, IR_OP_DSY, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_t(cur), FFG_W));
    ffg_op2(g, IR_OP_ADD, ffg_dt(t, IR_MASK_X), ffg_abs(ffg_rep(ffg_t(t), FFG_X)), ffg_abs(ffg_rep(ffg_t(t), FFG_Y)));
    ffg_op2(g, IR_OP_MAX, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_t(t), FFG_X), ffg_l1(1.0f / 1024.0f));
    ffg_op1(g, IR_OP_RCP, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_t(t), FFG_X));
    ffg_op2(g, IR_OP_ADD, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_t(cur), FFG_W), ffg_l1((float)-c));
    ffg_op(g, IR_OP_MAD, ffg_dt(cur, IR_MASK_W), ffg_rep(ffg_t(t), FFG_Y), ffg_rep(ffg_t(t), FFG_X),
           ffg_l1((float)(128.0 / 255.0)))->dst.sat = 1;
}
