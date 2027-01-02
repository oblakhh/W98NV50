/* SPDX-License-Identifier: MIT */
/*
 * ffgen.h - small IR emission helpers shared by the fixed-function
 * generators (ffvs.c, ffps.c). Internal to shader/frontend.
 *
 * Allocation failures are sticky: g->err is set, emission continues into
 * a scratch instruction, and the generator returns SH_ERR_NOMEM at the end.
 */
#ifndef NV50_SH_FFGEN_H
#define NV50_SH_FFGEN_H

#include "ir/ir.h"
#include <string.h>

struct ffg {
    struct sh_ir_module *m;
    int err;
    struct ir_inst scratch;
};

#define FFG_X IR_SWZ_X
#define FFG_Y IR_SWZ_Y
#define FFG_Z IR_SWZ_Z
#define FFG_W IR_SWZ_W

static __inline struct ir_src ffg_none(void) { return ir_src_reg(IR_FILE_NONE, 0); }

static __inline struct ir_inst *ffg_op(struct ffg *g, u32 op, struct ir_dst d,
                                       struct ir_src a, struct ir_src b, struct ir_src c)
{
    struct ir_inst *in = ir_emit(g->m, (u16)op);
    u32 n;
    if (!in) {
        g->err = 1;
        memset(&g->scratch, 0, sizeof g->scratch);
        return &g->scratch;
    }
    n = in->nsrc;
    if (ir_op_info(op)->has_dst) in->dst = d;
    if (n > 0) in->src[0] = a;
    if (n > 1) in->src[1] = b;
    if (n > 2) in->src[2] = c;
    return in;
}

static __inline struct ir_inst *ffg_op1(struct ffg *g, u32 op, struct ir_dst d, struct ir_src a)
{
    return ffg_op(g, op, d, a, ffg_none(), ffg_none());
}

static __inline struct ir_inst *ffg_op2(struct ffg *g, u32 op, struct ir_dst d, struct ir_src a, struct ir_src b)
{
    return ffg_op(g, op, d, a, b, ffg_none());
}

static __inline s32 ffg_temp(struct ffg *g)
{
    s32 t = ir_new_temp(g->m);
    if (t < 0) { g->err = 2; return 0; }
    return t;
}

static __inline s32 ffg_in(struct ffg *g, u32 usage, u32 index)
{
    s32 s = ir_input_slot(g->m, usage, index);
    if (s < 0) { g->err = 2; return 0; }
    return s;
}

static __inline s32 ffg_out(struct ffg *g, u32 usage, u32 index)
{
    s32 s = ir_output_slot(g->m, usage, index);
    if (s < 0) { g->err = 2; return 0; }
    return s;
}

/* operands */
static __inline struct ir_src ffg_t(s32 i) { return ir_src_reg(IR_FILE_TEMP, i); }
static __inline struct ir_src ffg_c(s32 i) { return ir_src_reg(IR_FILE_CONST, i); }
static __inline struct ir_src ffg_i(s32 slot) { return ir_src_reg(IR_FILE_INPUT, slot); }
static __inline struct ir_src ffg_l(float x, float y, float z, float w) { return ir_src_imm(x, y, z, w); }
static __inline struct ir_src ffg_l1(float x) { return ir_src_imm(x, x, x, x); }
static __inline struct ir_src ffg_rep(struct ir_src s, u32 c) { return ir_src_swz(s, c, c, c, c); }
static __inline struct ir_src ffg_swz(struct ir_src s, u32 x, u32 y, u32 z, u32 w) { return ir_src_swz(s, x, y, z, w); }
static __inline struct ir_src ffg_neg(struct ir_src s) { return ir_src_neg(s); }
static __inline struct ir_src ffg_abs(struct ir_src s) { s.abs = 1; return s; }
static __inline struct ir_src ffg_comp(struct ir_src s) { s.mod = IR_SMOD_COMP; return s; }
static __inline struct ir_dst ffg_dt(s32 i, u32 mask) { return ir_dst_reg(IR_FILE_TEMP, i, mask); }
static __inline struct ir_dst ffg_do(s32 slot, u32 mask) { return ir_dst_reg(IR_FILE_OUTPUT, slot, mask); }

/* frequently used shapes */
static __inline void ffg_mov(struct ffg *g, struct ir_dst d, struct ir_src a) { ffg_op1(g, IR_OP_MOV, d, a); }
static __inline void ffg_sat(struct ffg *g, struct ir_dst d, struct ir_src a) { ffg_op1(g, IR_OP_MOV, d, a)->dst.sat = 1; }

/*
 * fog.c: the fog stage (design.md section 5) on temp rgb.xyz: mode is enum
 * sh_ps_fog (= enum ffps_fog); color / param / sel are the constant
 * operands (FOGCOLOR; (end, 1/(end-start), density); (A, B) of the depth
 * from the position input), depth_pos selects the fragment position
 * input as the table-fog depth instead of FOG0.
 */
struct ffg_fog {
    struct ir_src color, param, sel;
    int depth_pos;
    int depth_abs;                  /* FOG0's depth is OpenGL's signed eye z: |FOG0.x| */
};
void ffg_fog(struct ffg *g, u32 mode, const struct ffg_fog *c, s32 rgb);

/* dither.c: D3DRS_DITHERENABLE into a 16-bpp target on temp rgb.xyz
 * (saturated); mode is enum sh_ps_dither (= enum ffps_dither), NONE
 * emits nothing. form is enum sh_ps_dblend (= enum ffps_dblend): with a
 * form the rgb leaves multiplied by the blend's source factor, from
 * rgb.w, which stays */
void ffg_dither(struct ffg *g, u32 mode, u32 form, s32 rgb);

/* a2c.c: transparency antialiasing's sharpened alpha on temp cur.w:
 * width SH_PS_A2C_NONE emits nothing, 1..254 is the constant k,
 * SH_PS_A2C_DERIV takes k from the derivatives; pass8 is the smallest
 * 8-bit alpha the alpha test passes */
void ffg_a2c(struct ffg *g, u32 width, u32 pass8, s32 cur);

#endif /* NV50_SH_FFGEN_H */
