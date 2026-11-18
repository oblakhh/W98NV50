/* SPDX-License-Identifier: MIT */
/*
 * test_interp.c - interpreter semantics not reachable from sm1 bytecode
 * (structured control flow, predication, sm2/sm3 macro ops), the
 * documented implementation-defined float cases (README "Interpreter
 * numerics"), and the software sampler.
 */
#include "shader.h"
#include "ir/ir.h"
#include "interp/interp.h"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static struct sh_ir_module M;
static struct sh_interp_io IO;
static float consts[64][4];

static struct ir_dst NOD(void) { return ir_dst_reg(IR_FILE_NONE, 0, 0); }
static struct ir_src NOS(void) { return ir_src_reg(IR_FILE_NONE, 0); }
static struct ir_src R(s32 i) { return ir_src_reg(IR_FILE_TEMP, i); }
static struct ir_src RX(s32 i, u32 c) { return ir_src_swz(ir_src_reg(IR_FILE_TEMP, i), c, c, c, c); }
static struct ir_src L(float x, float y, float z, float w) { return ir_src_imm(x, y, z, w); }
static struct ir_src L1(float x) { return ir_src_imm(x, x, x, x); }
static struct ir_src C(s32 i) { return ir_src_reg(IR_FILE_CONST, i); }
static struct ir_src B(s32 i) { return ir_src_reg(IR_FILE_CONST_BOOL, i); }
static struct ir_src IC(s32 i) { return ir_src_reg(IR_FILE_CONST_INT, i); }
static struct ir_dst DR(s32 i, u32 mask) { return ir_dst_reg(IR_FILE_TEMP, i, mask); }
static struct ir_dst OUT(u32 mask) { return ir_dst_reg(IR_FILE_OUTPUT, 0, mask); }

static struct ir_inst *I(u32 op, struct ir_dst d, struct ir_src a, struct ir_src b, struct ir_src c)
{
    struct ir_inst *in = ir_emit(&M, (u16)op);
    u32 n = ir_op_info(op)->nsrc;
    in->dst = d;
    if (n > 0) in->src[0] = a;
    if (n > 1) in->src[1] = b;
    if (n > 2) in->src[2] = c;
    return in;
}
static struct ir_inst *F(u32 op) { return I(op, NOD(), NOS(), NOS(), NOS()); }

static void begin(u32 stage)
{
    ir_module_fini(&M);
    ir_module_init(&M, stage);
    M.ntemp = 8;
    ir_output_slot(&M, IR_SEM_POSITION, 0);
    ir_input_slot(&M, IR_SEM_TEXCOORD, 0);
    sh_interp_io_init(&IO);
    IO.fconst = (const float (*)[4])consts;
    IO.nfconst = 64;
}

static int run(void)
{
    struct sh_diag d;
    int r = sh_interp_run(&M, &IO, &d);
    if (r) printf("  interp: %s\n", d.msg);
    return r;
}

static int out_is(float x, float y, float z, float w)
{
    const float *o = IO.outputs[0];
    int ok = sh_float_close(o[0], x, 1e-6f) && sh_float_close(o[1], y, 1e-6f) &&
             sh_float_close(o[2], z, 1e-6f) && sh_float_close(o[3], w, 1e-6f);
    if (!ok) printf("  got (%.9g, %.9g, %.9g, %.9g)\n", (double)o[0], (double)o[1], (double)o[2], (double)o[3]);
    return ok;
}

static void test_flow(void)
{
    struct ir_inst *in;
    u32 k;

    /* if b0 / else */
    for (k = 0; k < 2; k++) {
        begin(0);
        IO.bconst[0] = k;
        I(IR_OP_IF, NOD(), B(0), NOS(), NOS());
        I(IR_OP_MOV, OUT(15), L1(1), NOS(), NOS());
        F(IR_OP_ELSE);
        I(IR_OP_MOV, OUT(15), L1(2), NOS(), NOS());
        F(IR_OP_ENDIF);
        CHECK(run() == 0 && out_is(k ? 1 : 2, k ? 1 : 2, k ? 1 : 2, k ? 1 : 2), "if b0 = %u", k);
    }
    /* negated bool, defb override */
    begin(0);
    M.nbdef = 1; M.bdefs[0].index = 3; M.bdefs[0].v = 1;
    in = I(IR_OP_IF, NOD(), B(3), NOS(), NOS());
    in->src[0].neg = 1;
    I(IR_OP_MOV, OUT(15), L1(5), NOS(), NOS());
    F(IR_OP_ENDIF);
    CHECK(run() == 0 && out_is(0, 0, 0, 0), "if !b3 with defb b3 = true skips");

    /* ifc */
    begin(0);
    I(IR_OP_MOV, DR(1, 15), L(1, 2, 3, 4), NOS(), NOS());
    in = I(IR_OP_IFC, NOD(), RX(1, 0), RX(1, 1), NOS());
    in->cmp = IR_CMP_LT;
    I(IR_OP_MOV, OUT(1), L1(7), NOS(), NOS());
    F(IR_OP_ENDIF);
    in = I(IR_OP_IFC, NOD(), RX(1, 2), RX(1, 1), NOS());
    in->cmp = IR_CMP_LE;
    I(IR_OP_MOV, OUT(2), L1(7), NOS(), NOS());
    F(IR_OP_ENDIF);
    CHECK(run() == 0 && out_is(7, 0, 0, 0), "ifc lt taken, le not taken");

    /* rep with counts 3, 0 and 300 (clamped to 255) */
    {
        static const s32 counts[3] = { 3, 0, 300 };
        static const float expect[3] = { 3, 0, 255 };
        for (k = 0; k < 3; k++) {
            begin(0);
            IO.iconst[0][0] = counts[k];
            I(IR_OP_MOV, DR(0, 15), L1(0), NOS(), NOS());
            I(IR_OP_REP, NOD(), IC(0), NOS(), NOS());
            I(IR_OP_ADD, DR(0, 15), R(0), L1(1), NOS());
            F(IR_OP_ENDREP);
            I(IR_OP_MOV, OUT(15), R(0), NOS(), NOS());
            CHECK(run() == 0 && out_is(expect[k], expect[k], expect[k], expect[k]), "rep %ld", (long)counts[k]);
        }
    }
    /* loop aL with relative constant reads; defi override; aL restored */
    begin(0);
    for (k = 0; k < 64; k++) consts[k][0] = consts[k][1] = consts[k][2] = consts[k][3] = (float)k;
    M.nidef = 1; M.idefs[0].index = 1; M.idefs[0].v[0] = 4; M.idefs[0].v[1] = 2; M.idefs[0].v[2] = 3;
    I(IR_OP_MOV, DR(0, 15), L1(0), NOS(), NOS());
    I(IR_OP_LOOP, NOD(), IC(1), NOS(), NOS());
    in = I(IR_OP_ADD, DR(0, 15), R(0), C(0), NOS());
    in->src[1].rel.file = IR_FILE_LOOP;
    F(IR_OP_ENDLOOP);
    I(IR_OP_MOV, OUT(15), R(0), NOS(), NOS());
    CHECK(run() == 0 && out_is(26, 26, 26, 26), "loop aL = 2, 5, 8, 11");

    /* nested loops with breakc */
    begin(0);
    IO.iconst[0][0] = 3; IO.iconst[1][0] = 5;
    I(IR_OP_MOV, DR(0, 15), L1(0), NOS(), NOS());
    I(IR_OP_MOV, DR(1, 15), L1(0), NOS(), NOS());
    I(IR_OP_REP, NOD(), IC(0), NOS(), NOS());
    I(IR_OP_MOV, DR(1, 15), L1(0), NOS(), NOS());
    I(IR_OP_REP, NOD(), IC(1), NOS(), NOS());
    I(IR_OP_ADD, DR(1, 15), R(1), L1(1), NOS());
    I(IR_OP_ADD, DR(0, 15), R(0), L1(1), NOS());
    in = I(IR_OP_BREAKC, NOD(), RX(1, 0), L1(2), NOS());
    in->cmp = IR_CMP_GE;
    F(IR_OP_ENDREP);
    F(IR_OP_ENDREP);
    I(IR_OP_MOV, OUT(15), R(0), NOS(), NOS());
    CHECK(run() == 0 && out_is(6, 6, 6, 6), "breakc leaves only the inner loop: 3 x 2");

    /* setp + per-component predication, predicated break */
    begin(0);
    IO.iconst[0][0] = 10;
    I(IR_OP_MOV, DR(1, 15), L(1, -1, 2, -2), NOS(), NOS());
    in = I(IR_OP_SETP, ir_dst_reg(IR_FILE_PRED, 0, 15), R(1), L1(0), NOS());
    in->cmp = IR_CMP_GT;
    in = I(IR_OP_MOV, OUT(15), L1(9), NOS(), NOS());
    in->pred.file = IR_FILE_PRED;
    in = I(IR_OP_MOV, OUT(15), L1(-9), NOS(), NOS());
    in->pred.file = IR_FILE_PRED; in->pred.neg = 1;
    CHECK(run() == 0 && out_is(9, -9, 9, -9), "predicated writes per component");

    begin(0);
    IO.iconst[0][0] = 10;
    I(IR_OP_MOV, DR(0, 15), L1(0), NOS(), NOS());
    in = I(IR_OP_SETP, ir_dst_reg(IR_FILE_PRED, 0, 15), L(0, 1, 0, 0), L1(0.5f), NOS());
    in->cmp = IR_CMP_GT;
    I(IR_OP_REP, NOD(), IC(0), NOS(), NOS());
    I(IR_OP_ADD, DR(0, 15), R(0), L1(1), NOS());
    in = F(IR_OP_BREAK);
    in->pred.file = IR_FILE_PRED; in->pred.swz[0] = 1;     /* p0.y is true */
    F(IR_OP_ENDREP);
    I(IR_OP_MOV, OUT(15), R(0), NOS(), NOS());
    CHECK(run() == 0 && out_is(1, 1, 1, 1), "predicated break on p0.y");

    /* call / callnz / ret / label */
    begin(0);
    IO.bconst[1] = 0;
    I(IR_OP_MOV, DR(0, 15), L1(1), NOS(), NOS());
    F(IR_OP_CALL)->label = 2;
    F(IR_OP_CALL)->label = 2;
    in = I(IR_OP_CALLNZ, NOD(), B(1), NOS(), NOS());
    in->label = 2;
    I(IR_OP_MOV, OUT(15), R(0), NOS(), NOS());
    F(IR_OP_RET);
    F(IR_OP_LABEL)->label = 2;
    I(IR_OP_MUL, DR(0, 15), R(0), L1(3), NOS());
    F(IR_OP_RET);
    CHECK(run() == 0 && out_is(9, 9, 9, 9), "two calls, callnz with false skipped");

    /* runaway loop hits the step limit */
    begin(0);
    IO.iconst[0][0] = 255;
    IO.max_steps = 1000;
    I(IR_OP_REP, NOD(), IC(0), NOS(), NOS());
    I(IR_OP_REP, NOD(), IC(0), NOS(), NOS());
    F(IR_OP_NOP);
    F(IR_OP_ENDREP);
    F(IR_OP_ENDREP);
    {
        struct sh_diag d;
        CHECK(sh_interp_run(&M, &IO, &d) == SH_ERR_LIMIT && strstr(d.msg, "steps"), "step limit");
    }
}

/* out.c = c[a0.c + 10]; consts[k] = k */
static void read_a0(void)
{
    u32 c;
    for (c = 0; c < 4; c++) {
        struct ir_inst *in = I(IR_OP_MOV, OUT(1u << c), C(10), NOS(), NOS());
        in->src[0].rel.file = IR_FILE_ADDR;
        in->src[0].rel.comp = (u8)c;
    }
}

static void test_macros(void)
{
    u32 k;
    for (k = 0; k < 64; k++) consts[k][0] = consts[k][1] = consts[k][2] = consts[k][3] = (float)k;
    struct ir_inst *in;
    begin(0);
    I(IR_OP_NRM, OUT(15), L(3, 0, 4, 5), NOS(), NOS());
    CHECK(run() == 0 && out_is(0.6f, 0, 0.8f, 1), "nrm scales w by the same factor");

    begin(0);
    I(IR_OP_MOV, OUT(15), L1(7), NOS(), NOS());
    I(IR_OP_SINCOS, OUT(3), L1(0), NOS(), NOS());
    CHECK(run() == 0 && out_is(1, 0, 7, 7), "sincos(0) = (cos, sin), zw untouched");

    begin(0);
    I(IR_OP_CRS, OUT(7), L(1, 0, 0, 0), L(0, 1, 0, 0), NOS());
    CHECK(run() == 0 && out_is(0, 0, 1, 0), "cross product");

    begin(0);
    I(IR_OP_POW, OUT(15), L1(-2), L1(3), NOS());
    CHECK(run() == 0 && out_is(8, 8, 8, 8), "pow uses |src0|");

    begin(0);
    I(IR_OP_SGN, OUT(15), L(-3, 0, 2, -0.0f), NOS(), NOS());
    CHECK(run() == 0 && out_is(-1, 0, 1, 0), "sgn");

    begin(0);
    I(IR_OP_DP2ADD, OUT(15), L(1, 2, 9, 9), L(3, 4, 9, 9), L(0.5f, 9, 9, 9));
    CHECK(run() == 0 && out_is(11.5f, 11.5f, 11.5f, 11.5f), "dp2add");

    begin(0);
    I(IR_OP_FLR, OUT(15), L(1.5f, -1.5f, 2, -0.25f), NOS(), NOS());
    CHECK(run() == 0 && out_is(1, -2, 2, -1), "flr");

    begin(0);
    in = I(IR_OP_MOVA, ir_dst_reg(IR_FILE_ADDR, 0, 15), L(1.5f, -1.5f, 2.49f, -2.5f), NOS(), NOS());
    in->round = IR_ROUND_NEAREST;
    read_a0();
    CHECK(run() == 0 && out_is(12, 9, 12, 8), "mova nearest = floor(x + 0.5): a0 = (2, -1, 2, -2), read as c[a0.c + 10]");

    begin(0);
    in = I(IR_OP_MOVA, ir_dst_reg(IR_FILE_ADDR, 0, 15), L(1.5f, -1.5f, 2.49f, -2.5f), NOS(), NOS());
    in->round = IR_ROUND_FLOOR;
    read_a0();
    CHECK(run() == 0 && out_is(11, 8, 12, 7), "mova floor: a0 = (1, -2, 2, -3)");
}

static void test_kil(void)
{
    /* KIL tests all four components at IR level (sm2 texkill relies on .w;
     * ps 1.x puts .xyzz in the swizzle instead) */
    begin(1);
    I(IR_OP_KIL, NOD(), L(1, 1, 1, -0.5f), NOS(), NOS());
    CHECK(run() == 0 && IO.discarded == 1, "kil on the w component discards");
    begin(1);
    I(IR_OP_KIL, NOD(), L(1, 1, 1, 0.5f), NOS(), NOS());
    CHECK(run() == 0 && IO.discarded == 0, "kil with all components >= 0 keeps the pixel");
    begin(1);
    I(IR_OP_KIL, NOD(), L(NAN, 1, 1, 0), NOS(), NOS());
    CHECK(run() == 0 && IO.discarded == 0, "kil with NaN does not discard (NaN < 0 is false)");
}

static void test_numerics(void)
{
    struct ir_inst *in;
    float nanf_ = NAN;

    begin(0);
    I(IR_OP_RCP, DR(0, 1), L1(0), NOS(), NOS());
    I(IR_OP_RCP, DR(0, 2), L1(-0.0f), NOS(), NOS());
    I(IR_OP_RSQ, DR(0, 4), L1(0), NOS(), NOS());
    I(IR_OP_LG2, DR(0, 8), L1(0), NOS(), NOS());
    I(IR_OP_MOV, OUT(15), R(0), NOS(), NOS());
    CHECK(run() == 0 && isinf(IO.outputs[0][0]) && IO.outputs[0][0] > 0 && isinf(IO.outputs[0][1]) && IO.outputs[0][1] < 0 &&
          isinf(IO.outputs[0][2]) && IO.outputs[0][2] > 0 && isinf(IO.outputs[0][3]) && IO.outputs[0][3] < 0,
          "rcp(0) = +inf, rcp(-0) = -inf, rsq(0) = +inf, lg2(0) = -inf");
    CHECK(sh_float_close(IO.outputs[0][0], FLT_MAX, 0) && sh_float_close(IO.outputs[0][3], -FLT_MAX, 0),
          "tests treat +-inf and +-FLT_MAX as equal (D3D reference uses FLT_MAX)");

    begin(0);
    I(IR_OP_LOGP, OUT(15), L1(0), NOS(), NOS());
    CHECK(run() == 0 && isinf(IO.outputs[0][0]) && IO.outputs[0][1] == 1 && isinf(IO.outputs[0][2]) && IO.outputs[0][3] == 1,
          "logp(0) = (-inf, 1, -inf, 1)");

    begin(0);
    in = I(IR_OP_MOV, OUT(15), L(nanf_, 2, -1, 0.5f), NOS(), NOS());
    in->dst.sat = 1;
    CHECK(run() == 0 && out_is(0, 1, 0, 0.5f), "sat(NaN) = 0");

    begin(0);
    in = I(IR_OP_MOV, OUT(15), L(nanf_, 2, -9, 0.5f), NOS(), NOS());
    in->dst.range = 1;
    CHECK(run() == 0 && out_is(0, 1, -1, 0.5f), "ps1 range clamp maps NaN to 0");

    begin(0);
    I(IR_OP_MIN, DR(0, 3), L(nanf_, 1, 0, 0), L(1, nanf_, 0, 0), NOS());
    I(IR_OP_MAX, DR(0, 12), L(0, 0, nanf_, 1), L(0, 0, 1, nanf_), NOS());
    I(IR_OP_MOV, OUT(15), R(0), NOS(), NOS());
    CHECK(run() == 0 && out_is(1, 1, 1, 1), "min/max return the non-NaN operand");

    begin(0);
    I(IR_OP_CMP, DR(0, 1), L1(nanf_), L1(1), L1(2));
    I(IR_OP_CND, DR(0, 2), L1(nanf_), L1(1), L1(2));
    I(IR_OP_SLT, DR(0, 4), L1(nanf_), L1(1), NOS());
    I(IR_OP_SGE, DR(0, 8), L1(nanf_), L1(1), NOS());
    I(IR_OP_MOV, OUT(15), R(0), NOS(), NOS());
    CHECK(run() == 0 && out_is(2, 2, 0, 0), "NaN compares false: cmp/cnd pick src2, slt/sge give 0");

    begin(0);
    I(IR_OP_FRC, OUT(15), L(-1e-9f, -0.0f, 1e9f, -2.5f), NOS(), NOS());
    CHECK(run() == 0 && out_is(1, 0, 0, 0.5f), "frc(-1e-9) rounds to 1.0 in fp32 (documented)");

    begin(0);
    I(IR_OP_DP3, OUT(15), L(INFINITY, 1, 1, 0), L(0, 1, 1, 0), NOS());
    CHECK(run() == 0 && isnan(IO.outputs[0][0]), "inf * 0 in a dot product is NaN");

    begin(0);
    I(IR_OP_LIT, OUT(15), L(1, 0, 0, 0), NOS(), NOS());
    CHECK(run() == 0 && out_is(1, 1, 0, 1), "lit with y = 0: no specular (no 0^0)");

    begin(0);
    I(IR_OP_EXPP, OUT(15), L1(-0.0f), NOS(), NOS());
    CHECK(run() == 0 && out_is(1, 0, 1, 1), "expp(-0)");
}

static void test_sampler(void)
{
    static const float row4[4 * 4] = { 0, 0, 0, 1, 1, 1, 1, 1, 2, 2, 2, 1, 3, 3, 3, 1 };
    static const float two[2 * 4] = { 0, 0, 0, 0, 1, 1, 1, 1 };
    static float vol[2 * 2 * 2 * 4];
    static const float faces2[6 * 4 * 4] = {
        /* each face 2x2: value = face*10 + texel index */
        0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
        10, 10, 10, 10, 11, 11, 11, 11, 12, 12, 12, 12, 13, 13, 13, 13,
        20, 20, 20, 20, 21, 21, 21, 21, 22, 22, 22, 22, 23, 23, 23, 23,
        30, 30, 30, 30, 31, 31, 31, 31, 32, 32, 32, 32, 33, 33, 33, 33,
        40, 40, 40, 40, 41, 41, 41, 41, 42, 42, 42, 42, 43, 43, 43, 43,
        50, 50, 50, 50, 51, 51, 51, 51, 52, 52, 52, 52, 53, 53, 53, 53 };
    struct sh_texture t;
    float c[3], o[4];
    u32 k;

    memset(&t, 0, sizeof t);
    t.target = IR_TEX_2D; t.width = 4; t.height = 1; t.texels = row4;
#define S2(u, want) do { c[0] = (u); c[1] = 0.5f; c[2] = 0; sh_tex_sample(&t, c, o); CHECK(o[0] == (want), "u=%g mode %u got %g want %g", (double)(u), t.address[0], (double)o[0], (double)(want)); } while (0)
    t.address[0] = SH_ADDR_WRAP;   S2(1.25f, 1); S2(-0.25f, 3); S2(0.999f, 3); S2(0.0f, 0);
    t.address[0] = SH_ADDR_CLAMP;  S2(1.25f, 3); S2(-0.25f, 0);
    t.address[0] = SH_ADDR_MIRROR; S2(1.25f, 2); S2(-0.25f, 0); S2(-0.3f, 1);
    t.address[0] = SH_ADDR_BORDER; t.border[0] = 9; S2(1.25f, 9); S2(-0.01f, 9); S2(0.6f, 2);
#undef S2
    /* linear */
    t.width = 2; t.texels = two; t.filter = SH_FILTER_LINEAR; t.address[0] = SH_ADDR_CLAMP;
    c[1] = 0.5f; c[2] = 0;
    c[0] = 0.5f;  sh_tex_sample(&t, c, o); CHECK(o[0] == 0.5f, "linear midpoint");
    c[0] = 0.25f; sh_tex_sample(&t, c, o); CHECK(o[0] == 0.0f, "linear at texel centre 0");
    c[0] = 0.75f; sh_tex_sample(&t, c, o); CHECK(o[0] == 1.0f, "linear at texel centre 1");
    c[0] = 0.0f;  sh_tex_sample(&t, c, o); CHECK(o[0] == 0.0f, "linear clamp at the edge");
    t.address[0] = SH_ADDR_WRAP;
    c[0] = 0.0f;  sh_tex_sample(&t, c, o); CHECK(o[0] == 0.5f, "linear wrap blends with the other edge");
    /* 1D */
    t.target = IR_TEX_1D; t.filter = SH_FILTER_POINT;
    c[0] = 0.75f; c[1] = 123.0f; sh_tex_sample(&t, c, o); CHECK(o[0] == 1.0f, "1D ignores v");
    /* 3D */
    for (k = 0; k < 8; k++) vol[4 * k] = vol[4 * k + 1] = vol[4 * k + 2] = vol[4 * k + 3] = (float)k;
    memset(&t, 0, sizeof t);
    t.target = IR_TEX_3D; t.width = 2; t.height = 2; t.depth = 2; t.texels = vol; t.address[0] = t.address[1] = t.address[2] = SH_ADDR_CLAMP;
    c[0] = 0.75f; c[1] = 0.25f; c[2] = 0.75f; sh_tex_sample(&t, c, o); CHECK(o[0] == 5.0f, "3D point (1,0,1) = 5");
    t.filter = SH_FILTER_LINEAR;
    c[0] = 0.5f; c[1] = 0.5f; c[2] = 0.5f; sh_tex_sample(&t, c, o); CHECK(o[0] == 3.5f, "3D linear centre = mean 3.5");
    /* cube: face selection and the assumed GL orientation */
    memset(&t, 0, sizeof t);
    t.target = IR_TEX_CUBE; t.width = 2; t.height = 2; t.texels = faces2;
    {
        static const float dirs[6][3] = { { 1, 0.1f, 0.2f }, { -1, 0.1f, 0.2f }, { 0.1f, 1, 0.2f },
                                          { 0.1f, -1, 0.2f }, { 0.1f, 0.2f, 1 }, { 0.1f, 0.2f, -1 } };
        for (k = 0; k < 6; k++) {
            sh_tex_sample(&t, dirs[k], o);
            CHECK(o[0] >= (float)(10 * k) && o[0] < (float)(10 * k + 10), "cube face %u got %g", k, (double)o[0]);
        }
        c[0] = -0.5f; c[1] = -0.5f; c[2] = 1;
        sh_tex_sample(&t, c, o);
        CHECK(o[0] == 42.0f, "+Z face: (-0.5,-0.5,1) -> s = 0.25, t = 0.75 -> texel (0,1) (GL table 3.21) got %g", (double)o[0]);
        /* ties and the zero direction as the G92 resolves them (sampler.c) */
        c[0] = 0; c[1] = 0; c[2] = 0;
        sh_tex_sample(&t, c, o);
        CHECK(o[0] == 43.0f, "zero direction: +Z face centre, texel (1,1) got %g", (double)o[0]);
        c[0] = 1; c[1] = 1; c[2] = 1;
        sh_tex_sample(&t, c, o);
        CHECK(o[0] == 41.0f, "tie (1,1,1): +Z face (z before y before x), s = 1, t = -1 -> texel (1,0) got %g", (double)o[0]);
        c[0] = 1; c[1] = 1; c[2] = 0;
        sh_tex_sample(&t, c, o);
        CHECK(o[0] >= 20.0f && o[0] < 30.0f, "tie (1,1,0): +Y face (y before x) got %g", (double)o[0]);
    }
    sh_tex_sample(NULL, c, o);
    CHECK(o[0] == 0 && o[1] == 0 && o[2] == 0 && o[3] == 1, "no texture gives (0,0,0,1)");

    /* TEX through the interpreter: projection, 1D target, missing texture */
    begin(1);
    memset(&t, 0, sizeof t);
    t.target = IR_TEX_2D; t.width = 4; t.height = 1; t.texels = row4;
    M.sampler_mask = 3; M.sampler_target[0] = IR_TEX_2D; M.sampler_target[1] = IR_TEX_2D;
    IO.tex[0] = &t;
    {
        struct ir_inst *in = I(IR_OP_TEX, DR(0, 15), L(1.5f, 0.5f, 0, 2), NOS(), NOS());
        in->sampler = 0; in->tex_target = IR_TEX_2D; in->flags = IR_INSTF_TEX_PROJ;
        in = I(IR_OP_TEX, DR(1, 15), L(0.3f, 0, 0, 0), NOS(), NOS());
        in->sampler = 1; in->tex_target = IR_TEX_2D;
        I(IR_OP_MOV, OUT(1), RX(0, 0), NOS(), NOS());
        I(IR_OP_MOV, OUT(14), R(1), NOS(), NOS());
        CHECK(run() == 0 && out_is(3, 0, 0, 1), "projected (0.75, 0.25) -> texel 3; unbound sampler 1 -> (0,0,0,1)");
    }
    /* IR_TEX_1D on a texture with two rows: the instruction samples at v = 0
     * whatever s0.y holds (texdp3tex and sm2 1D lookups rely on it) */
    {
        static const float grid[2 * 2 * 4] = { 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4 };
        struct ir_inst *in;
        begin(1);
        memset(&t, 0, sizeof t);
        t.target = IR_TEX_2D; t.width = 2; t.height = 2; t.texels = grid;
        t.address[0] = t.address[1] = SH_ADDR_CLAMP;
        M.sampler_mask = 1; M.sampler_target[0] = IR_TEX_1D;
        IO.tex[0] = &t;
        in = I(IR_OP_TEX, OUT(15), L(0.75f, 0.9f, 0.9f, 1), NOS(), NOS());
        in->sampler = 0; in->tex_target = IR_TEX_1D;
        CHECK(run() == 0 && out_is(2, 2, 2, 2), "1D target ignores y: texel (1,0) = 2, not row 1 (4)");
    }
}

int main(void)
{
    ir_module_init(&M, 0);
    test_flow();
    test_macros();
    test_numerics();
    test_kil();
    test_sampler();
    ir_module_fini(&M);
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
