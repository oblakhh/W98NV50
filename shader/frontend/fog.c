/* SPDX-License-Identifier: MIT */
/*
 * fog.c - the fixed-function fog stage as IR: the fog factor f from the
 * fog mode and its blend into the colour, rgb = f * rgb + (1 - f) * fog
 * colour (alpha untouched). Shared by the fixed-function pixel generator
 * (ffps.c) and the epilogue the D3D front end appends behind a ps 1.x
 * shader (d3dsm.c, sh_parse_opts.ps_fog): D3D runs the fog stage after a
 * pixel shader below 3.0 (Wine wined3d glsl_shader.c
 * shader_glsl_generate_ps_epilogue "SM < 3 does not replace the fog
 * stage"; the Windows results in Wine's d3d8 visual.c
 * fog_with_shader_test). Formulas: design.md section 5.
 *
 * The depth of table fog comes either from FOG0 (the fixed-function
 * vertex program writes |z| or |w| there) or, behind an application
 * vertex shader, from the fragment position input: d = |(pos.z * A + B) /
 * pos.w| with (A, B) = sel.xy chosen by the HAL (ir.h IR_AUX_FOGSEL),
 * which gives z_clip = z_ndc * w for an affine projection and w otherwise.
 * OpenGL's fog distance (keys.h ff_fog_distance) comes through FOG0 too:
 * the signed eye z, of which depth_abs takes the absolute value here, per
 * fragment, or the radial distance.
 *
 * Portable C99 subset (CLAUDE.md rule 2).
 */
#include "shader.h"
#include "frontend/ffgen.h"

#define LOG2E 1.44269504f

void ffg_fog(struct ffg *g, u32 mode, const struct ffg_fog *c, s32 rgb)
{
    s32 f;
    if (mode == SH_PS_FOG_NONE) return;
    f = ffg_temp(g);
    if (mode == SH_PS_FOG_SPECALPHA) {
        /* a vertex shader without oFog: the specular alpha it writes */
        ffg_sat(g, ffg_dt(f, IR_MASK_X), ffg_rep(ffg_i(ffg_in(g, IR_SEM_COLOR, 1)), FFG_W));
    } else if (mode == SH_PS_FOG_FACTOR) {
        /* the vertex fog factor (fixed-function vertex fog, or oFog);
         * unwritten by the vertex shader it reads 0: fully fogged, as
         * Windows (fog_with_shader_test, vs without oFog) */
        s32 fs = ffg_in(g, IR_SEM_FOG, 0);
        g->m->inputs[fs].flags |= IR_IOF_SCALAR;
        ffg_sat(g, ffg_dt(f, IR_MASK_X), ffg_rep(ffg_i(fs), FFG_X));
    } else {
        struct ir_src d;
        if (c->depth_pos) {
            s32 ps = ffg_in(g, IR_SEM_POSITION, 0), t = ffg_temp(g);
            ffg_op(g, IR_OP_MAD, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_i(ps), FFG_Z), ffg_rep(c->sel, FFG_X), ffg_rep(c->sel, FFG_Y));
            ffg_op1(g, IR_OP_RCP, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_i(ps), FFG_W));
            ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_rep(ffg_t(t), FFG_Y));
            d = ffg_abs(ffg_rep(ffg_t(t), FFG_X));
        } else {
            s32 fs = ffg_in(g, IR_SEM_FOG, 0);
            g->m->inputs[fs].flags |= IR_IOF_SCALAR;
            d = ffg_rep(ffg_i(fs), FFG_X);
            if (c->depth_abs) d = ffg_abs(d);     /* OpenGL's signed eye z, per fragment */
        }
        if (mode == SH_PS_FOG_LINEAR) {           /* (end - d) * scale */
            ffg_op2(g, IR_OP_ADD, ffg_dt(f, IR_MASK_X), ffg_rep(c->param, FFG_X), ffg_neg(d));
            ffg_op2(g, IR_OP_MUL, ffg_dt(f, IR_MASK_X), ffg_t(f), ffg_rep(c->param, FFG_Y))->dst.sat = 1;
        } else {                                  /* e^-(d*density) or e^-(d*density)^2 */
            ffg_op2(g, IR_OP_MUL, ffg_dt(f, IR_MASK_X), d, ffg_rep(c->param, FFG_Z));
            if (mode == SH_PS_FOG_EXP2) ffg_op2(g, IR_OP_MUL, ffg_dt(f, IR_MASK_X), ffg_t(f), ffg_t(f));
            ffg_op2(g, IR_OP_MUL, ffg_dt(f, IR_MASK_X), ffg_t(f), ffg_l1(-LOG2E));
            ffg_op1(g, IR_OP_EX2, ffg_dt(f, IR_MASK_X), ffg_t(f))->dst.sat = 1;
        }
    }
    /* rgb = f * rgb + (1 - f) * fog colour */
    ffg_op(g, IR_OP_LRP, ffg_dt(rgb, IR_MASK_XYZ), ffg_rep(ffg_t(f), FFG_X), ffg_t(rgb), c->color);
}
