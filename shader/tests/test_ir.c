/* SPDX-License-Identifier: MIT */
/*
 * test_ir.c - IR construction helpers, ir_validate() rules, operand
 * analysis (ir_src_positions / ir_src_reg_mask), ir_compute_usage() and
 * the printed form.
 */
#include "shader.h"
#include "ir/ir.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static struct ir_inst *I(struct sh_ir_module *m, u32 op, struct ir_dst d, struct ir_src a, struct ir_src b, struct ir_src c)
{
    struct ir_inst *in = ir_emit(m, (u16)op);
    u32 n = ir_op_info(op)->nsrc;
    in->dst = d;
    if (n > 0) in->src[0] = a;
    if (n > 1) in->src[1] = b;
    if (n > 2) in->src[2] = c;
    return in;
}

static struct ir_dst NOD(void) { return ir_dst_reg(IR_FILE_NONE, 0, 0); }
static struct ir_src NOS(void) { return ir_src_reg(IR_FILE_NONE, 0); }
static struct ir_src R(s32 i) { return ir_src_reg(IR_FILE_TEMP, i); }
static struct ir_dst DR(s32 i, u32 mask) { return ir_dst_reg(IR_FILE_TEMP, i, mask); }

/* module with 4 temps, 1 input, 1 output, sampler 0 (2D) */
static void base(struct sh_ir_module *m, u32 stage)
{
    ir_module_init(m, stage);
    m->ntemp = 4;
    ir_input_slot(m, IR_SEM_TEXCOORD, 0);
    ir_output_slot(m, IR_SEM_COLOR, 0);
    m->sampler_mask = 1;
    m->sampler_target[0] = IR_TEX_2D;
}

static int validates(struct sh_ir_module *m, const char *expect_sub)
{
    struct sh_diag d;
    int r = ir_validate(m, &d);
    if (!expect_sub) {
        if (r) printf("  (unexpected: %s)\n", d.msg);
        return r == 0;
    }
    if (r == 0) return 0;
    if (!strstr(d.msg, expect_sub)) { printf("  (message was: %s)\n", d.msg); return 0; }
    return r == SH_ERR_IR;
}

static void test_growth(void)
{
    struct sh_ir_module m;
    u32 i;
    ir_module_init(&m, 0);
    for (i = 0; i < 300; i++) {
        struct ir_inst *in = ir_emit(&m, IR_OP_MOV);
        CHECK(in != NULL, "emit %u", i);
        in->dst = DR((s32)(i % 4), 15);
    }
    CHECK(m.ninst == 300 && m.insts[299].dst.index == 3 && m.insts[0].op == IR_OP_MOV, "growth");
    CHECK(m.insts[17].nsrc == 1 && m.insts[17].origin == IR_ORIGIN_NONE, "defaults");
    CHECK(m.insts[17].src[0].swz[0] == 0 && m.insts[17].src[0].swz[3] == 3, "identity swizzle");
    CHECK(ir_emit(&m, IR_OP_COUNT) == NULL, "bad op refused");
    {
        struct ir_inst *in = ir_insert(&m, 5, IR_OP_KIL);
        CHECK(in && m.ninst == 301 && m.insts[5].op == IR_OP_KIL && m.insts[6].op == IR_OP_MOV &&
              m.insts[6].dst.index == 1 && m.insts[300].dst.index == 3, "insert shifts the tail");
        CHECK(ir_insert(&m, 302, IR_OP_NOP) == NULL && ir_insert(&m, 301, IR_OP_NOP) == &m.insts[301], "insert bounds");
    }
    ir_module_fini(&m);
}

static void test_helpers(void)
{
    struct ir_src s = ir_src_swz(R(1), 3, 2, 1, 0);
    struct ir_src t = ir_src_swz(s, 0, 0, 1, 1);
    struct sh_ir_module m;
    CHECK(t.swz[0] == 3 && t.swz[1] == 3 && t.swz[2] == 2 && t.swz[3] == 2, "swizzle composes");
    CHECK(ir_src_neg(ir_src_neg(s)).neg == 0, "double negation");
    ir_module_init(&m, 1);
    CHECK(ir_input_slot(&m, IR_SEM_COLOR, 1) == 0 && ir_input_slot(&m, IR_SEM_TEXCOORD, 3) == 1, "slots");
    CHECK(ir_input_slot(&m, IR_SEM_COLOR, 1) == 0 && m.ninput == 2, "slot reuse");
    CHECK(ir_find_input(&m, IR_SEM_TEXCOORD, 3) == 1 && ir_find_input(&m, IR_SEM_TEXCOORD, 4) == -1, "find");
    CHECK(ir_new_temp(&m) == 0 && ir_new_temp(&m) == 1 && m.ntemp == 2, "temps");
    CHECK(strcmp(ir_op_info(IR_OP_TXD)->name, "txd") == 0 && ir_op_info(IR_OP_COUNT) == NULL, "op table");
    CHECK(ir_tex_coord_count(IR_TEX_CUBE) == 3 && ir_tex_coord_count(IR_TEX_1D) == 1, "coord count");
    ir_module_fini(&m);
}

static void test_positions(void)
{
    struct sh_ir_module m;
    struct ir_inst *in;
    base(&m, 1);
    in = I(&m, IR_OP_ADD, DR(0, IR_MASK_X | IR_MASK_Z), R(1), ir_src_swz(R(2), 3, 3, 1, 1), NOS());
    CHECK(ir_src_positions(in, 0) == 5 && ir_src_reg_mask(in, 1) == 0xA, "component-wise: positions = mask, through swizzle");
    in = I(&m, IR_OP_DP3, DR(0, IR_MASK_W), R(1), R(2), NOS());
    CHECK(ir_src_positions(in, 0) == 7, "dp3 reads xyz whatever the mask");
    in = I(&m, IR_OP_RCP, DR(0, 15), ir_src_swz(R(1), 3, 3, 3, 3), NOS(), NOS());
    CHECK(ir_src_positions(in, 0) == 1 && ir_src_reg_mask(in, 0) == 8, "scalar reads position x");
    in = I(&m, IR_OP_LIT, DR(0, IR_MASK_Y), R(1), NOS(), NOS());
    CHECK(ir_src_positions(in, 0) == 1, "lit .y needs x only");
    in = I(&m, IR_OP_LIT, DR(0, IR_MASK_Z), R(1), NOS(), NOS());
    CHECK(ir_src_positions(in, 0) == 0xB, "lit .z needs x, y, w");
    in = I(&m, IR_OP_DST, DR(0, IR_MASK_Y | IR_MASK_W), R(1), R(2), NOS());
    CHECK(ir_src_positions(in, 0) == 2 && ir_src_positions(in, 1) == 0xA, "dst positions");
    in = I(&m, IR_OP_TEX, DR(0, 15), R(1), NOS(), NOS());
    in->sampler = 0; in->tex_target = IR_TEX_2D;
    CHECK(ir_src_positions(in, 0) == 3, "2D tex reads xy");
    in->flags = IR_INSTF_TEX_PROJ;
    CHECK(ir_src_positions(in, 0) == 0xB, "projected 2D tex reads xyw");
    in->flags = IR_INSTF_TEX_SHADOW;
    CHECK(ir_src_positions(in, 0) == 7, "2D shadow tex reads xy and the reference z");
    in->tex_target = IR_TEX_1D;
    CHECK(ir_src_positions(in, 0) == 5, "1D shadow tex reads x and the reference z");
    in = I(&m, IR_OP_KIL, NOD(), R(1), NOS(), NOS());
    CHECK(ir_src_positions(in, 0) == 15, "kil reads all");
    in = I(&m, IR_OP_DP2ADD, DR(0, 1), R(1), R(2), R(3));
    CHECK(ir_src_positions(in, 1) == 3 && ir_src_positions(in, 2) == 1, "dp2add");
    ir_module_fini(&m);
}

static void test_validate(void)
{
    struct sh_ir_module m;
    struct ir_inst *in;

    base(&m, 1);
    I(&m, IR_OP_MAD, DR(0, 15), R(1), ir_src_reg(IR_FILE_INPUT, 0), ir_src_imm(1, 2, 3, 4));
    I(&m, IR_OP_MOV, ir_dst_reg(IR_FILE_OUTPUT, 0, 15), R(0), NOS(), NOS());
    CHECK(validates(&m, NULL), "valid module");
    ir_module_fini(&m);

#define BAD(setup, sub) do { base(&m, 1); setup; CHECK(validates(&m, sub), "expected '%s'", sub); ir_module_fini(&m); } while (0)
    BAD(I(&m, IR_OP_MOV, DR(0, 0), R(1), NOS(), NOS()), "write mask");
    BAD(I(&m, IR_OP_MOV, DR(9, 15), R(1), NOS(), NOS()), "ntemp");
    BAD(I(&m, IR_OP_MOV, DR(0, 15), R(9), NOS(), NOS()), "ntemp");
    BAD(I(&m, IR_OP_MOV, DR(0, 15), ir_src_reg(IR_FILE_INPUT, 3), NOS(), NOS()), "ninput");
    BAD(I(&m, IR_OP_MOV, ir_dst_reg(IR_FILE_OUTPUT, 2, 15), R(1), NOS(), NOS()), "noutput");
    BAD(I(&m, IR_OP_MOV, ir_dst_reg(IR_FILE_CONST, 0, 15), R(1), NOS(), NOS()), "cannot write");
    BAD(I(&m, IR_OP_MOV, ir_dst_reg(IR_FILE_ADDR, 0, 1), R(1), NOS(), NOS()), "mova");
    BAD(I(&m, IR_OP_MOVA, DR(0, 1), R(1), NOS(), NOS()), "mova");
    BAD(I(&m, IR_OP_MOV, DR(0, 15), ir_src_reg(IR_FILE_OUTPUT, 0), NOS(), NOS()), "has file");
    BAD(I(&m, IR_OP_MOV, DR(0, 15), ir_src_reg(IR_FILE_CONST_BOOL, 0), NOS(), NOS()), "cannot read");
    BAD(I(&m, IR_OP_MOV, DR(0, 15), NOS(), NOS(), NOS()), "has file none");
    BAD((in = I(&m, IR_OP_MOV, DR(0, 15), R(1), NOS(), NOS()), in->src[1] = R(1)), "unused src1");
    BAD((in = I(&m, IR_OP_MOV, DR(0, 15), R(1), NOS(), NOS()), in->nsrc = 2), "nsrc");
    BAD((in = I(&m, IR_OP_MOV, DR(0, 15), R(1), NOS(), NOS()), in->dst.shift = 4), "shift");
    BAD((in = I(&m, IR_OP_MOV, DR(0, 15), R(1), NOS(), NOS()), in->src[0].swz[2] = 4), "swizzle");
    BAD((in = I(&m, IR_OP_MOV, DR(0, 15), R(1), NOS(), NOS()), in->src[0].mod = 9), "modifier");
    BAD((in = I(&m, IR_OP_MOV, DR(0, 15), R(1), NOS(), NOS()), in->src[0].rel.file = IR_FILE_ADDR), "relative addressing of r");
    BAD((in = I(&m, IR_OP_MOV, DR(0, 15), R(1), NOS(), NOS()), in->pred.file = IR_FILE_TEMP), "predicate");
    BAD((in = I(&m, IR_OP_MOV, DR(0, 15), R(1), NOS(), NOS()), in->cmp = IR_CMP_GT), "comparison set");
    BAD((in = I(&m, IR_OP_MOV, DR(0, 15), R(1), NOS(), NOS()), in->flags = IR_INSTF_TEX_PROJ), "texture flags");
    BAD(I(&m, IR_OP_KIL, DR(0, 15), R(1), NOS(), NOS()), "has a destination");
    BAD(I(&m, IR_OP_SINCOS, DR(0, 7), R(1), NOS(), NOS()), "beyond .xy");
    BAD(I(&m, IR_OP_CRS, DR(0, 15), R(1), R(2), NOS()), "beyond .xyz");
    BAD(I(&m, IR_OP_SETP, DR(0, 15), R(1), R(2), NOS()), "setp");
    BAD((in = I(&m, IR_OP_SETP, ir_dst_reg(IR_FILE_PRED, 0, 15), R(1), R(2), NOS())), "bad comparison");
    BAD((in = I(&m, IR_OP_TEX, DR(0, 15), R(1), NOS(), NOS()), in->sampler = 1, in->tex_target = IR_TEX_2D), "not declared");
    BAD((in = I(&m, IR_OP_TEX, DR(0, 15), R(1), NOS(), NOS()), in->sampler = 0, in->tex_target = IR_TEX_CUBE), "not declared");
    BAD((in = I(&m, IR_OP_TEX, DR(0, 15), R(1), NOS(), NOS()), in->tex_target = IR_TEX_NONE), "sampler/target");
    BAD((in = I(&m, IR_OP_MOV, DR(0, 15), R(1), NOS(), NOS()), in->flags = IR_INSTF_TEX_SHADOW), "texture flags");
    BAD((in = I(&m, IR_OP_TEX, DR(0, 15), R(1), NOS(), NOS()), in->tex_target = IR_TEX_2D,
         in->flags = IR_INSTF_TEX_SHADOW | IR_INSTF_TEX_PROJ), "shadow compare with proj");
    BAD((in = I(&m, IR_OP_TEX, DR(0, 15), R(1), NOS(), NOS()), in->tex_target = IR_TEX_2D,
         in->flags = IR_INSTF_TEX_SHADOW | IR_INSTF_TEX_BIAS), "shadow compare with proj or bias");
    BAD((m.sampler_target[0] = IR_TEX_CUBE, in = I(&m, IR_OP_TEX, DR(0, 15), R(1), NOS(), NOS()),
         in->tex_target = IR_TEX_CUBE, in->flags = IR_INSTF_TEX_SHADOW), "shadow compare on a cube target");
    BAD((m.sampler_target[0] = IR_TEX_3D, in = I(&m, IR_OP_TEX, DR(0, 15), R(1), NOS(), NOS()),
         in->tex_target = IR_TEX_3D, in->flags = IR_INSTF_TEX_SHADOW), "shadow compare on a 3d target");
    BAD((in = I(&m, IR_OP_TXL, DR(0, 15), R(1), NOS(), NOS()), in->tex_target = IR_TEX_2D,
         in->flags = IR_INSTF_TEX_SHADOW), "shadow only on tex");
    {
        base(&m, 1);
        m.sampler_mask = 3;
        m.sampler_target[1] = IR_TEX_1D;
        in = I(&m, IR_OP_TEX, DR(0, 15), R(1), NOS(), NOS());
        in->tex_target = IR_TEX_2D; in->flags = IR_INSTF_TEX_SHADOW;
        in = I(&m, IR_OP_TEX, DR(1, 15), R(1), NOS(), NOS());
        in->sampler = 1; in->tex_target = IR_TEX_1D; in->flags = IR_INSTF_TEX_SHADOW;
        CHECK(validates(&m, NULL), "shadow lookups on 2D and 1D targets");
        ir_module_fini(&m);
    }
    BAD(I(&m, IR_OP_IF, NOD(), R(1), NOS(), NOS()), "condition must be");
    BAD(I(&m, IR_OP_IF, NOD(), ir_src_reg(IR_FILE_CONST_BOOL, 0), NOS(), NOS()), "unterminated");
    BAD(I(&m, IR_OP_ENDIF, NOD(), NOS(), NOS(), NOS()), "endif without if");
    BAD(I(&m, IR_OP_ELSE, NOD(), NOS(), NOS(), NOS()), "else without if");
    BAD(I(&m, IR_OP_BREAK, NOD(), NOS(), NOS(), NOS()), "break outside");
    BAD((I(&m, IR_OP_REP, NOD(), ir_src_reg(IR_FILE_CONST_INT, 0), NOS(), NOS()), I(&m, IR_OP_ENDLOOP, NOD(), NOS(), NOS(), NOS())), "endloop without loop");
    BAD(I(&m, IR_OP_REP, NOD(), R(0), NOS(), NOS()), "count must be i#");
    BAD((in = I(&m, IR_OP_CALL, NOD(), NOS(), NOS(), NOS()), in->label = 7), "label 7 not defined");
    BAD((in = I(&m, IR_OP_LABEL, NOD(), NOS(), NOS(), NOS()), in->label = 7), "before the main");
    BAD((I(&m, IR_OP_RET, NOD(), NOS(), NOS(), NOS()), I(&m, IR_OP_MOV, DR(0, 15), R(1), NOS(), NOS())), "after the main");
    {
        base(&m, 0);
        I(&m, IR_OP_KIL, NOD(), R(1), NOS(), NOS());
        CHECK(validates(&m, "pixel stage only"), "kil in a vertex shader");
        ir_module_fini(&m);
    }
    {
        /* a well-formed program with a subroutine and loops */
        base(&m, 0);
        I(&m, IR_OP_LOOP, NOD(), ir_src_reg(IR_FILE_CONST_INT, 0), NOS(), NOS());
        I(&m, IR_OP_IFC, NOD(), R(0), R(1), NOS())->cmp = IR_CMP_LT;
        I(&m, IR_OP_BREAK, NOD(), NOS(), NOS(), NOS());
        I(&m, IR_OP_ELSE, NOD(), NOS(), NOS(), NOS());
        I(&m, IR_OP_CALL, NOD(), NOS(), NOS(), NOS())->label = 3;
        I(&m, IR_OP_ENDIF, NOD(), NOS(), NOS(), NOS());
        I(&m, IR_OP_ENDLOOP, NOD(), NOS(), NOS(), NOS());
        I(&m, IR_OP_RET, NOD(), NOS(), NOS(), NOS());
        I(&m, IR_OP_LABEL, NOD(), NOS(), NOS(), NOS())->label = 3;
        I(&m, IR_OP_ADD, DR(0, 15), R(0), ir_src_imm(1, 1, 1, 1), NOS());
        I(&m, IR_OP_RET, NOD(), NOS(), NOS(), NOS());
        CHECK(validates(&m, NULL), "structured program");
        ir_module_fini(&m);
    }
#undef BAD
}

static void test_usage(void)
{
    struct sh_ir_module m;
    struct ir_inst *in;
    base(&m, 1);
    ir_input_slot(&m, IR_SEM_COLOR, 0);
    ir_output_slot(&m, IR_SEM_DEPTH, 0);
    in = I(&m, IR_OP_MUL, DR(0, IR_MASK_X | IR_MASK_Y), ir_src_reg(IR_FILE_INPUT, 1), ir_src_reg(IR_FILE_CONST, 6), NOS());
    in = I(&m, IR_OP_ADD, DR(1, 15), ir_src_reg(IR_FILE_CONST, 2), ir_src_reg(IR_FILE_BUMPENV, 5), NOS());
    in = I(&m, IR_OP_MOV, DR(2, 15), ir_src_reg(IR_FILE_CONST, 40), NOS(), NOS());
    in->src[0].rel.file = IR_FILE_ADDR;
    I(&m, IR_OP_KIL, NOD(), R(0), NOS(), NOS());
    I(&m, IR_OP_MOV, ir_dst_reg(IR_FILE_OUTPUT, 1, IR_MASK_X), R(0), NOS(), NOS());
    I(&m, IR_OP_MOV, ir_dst_reg(IR_FILE_OUTPUT, 0, IR_MASK_XYZ), R(1), NOS(), NOS());
    m.nfdef = 1; m.fdefs[0].index = 9;
    ir_compute_usage(&m);
    CHECK(m.inputs[1].mask == 3 && m.inputs[0].mask == 0, "input masks %u %u", m.inputs[1].mask, m.inputs[0].mask);
    CHECK(m.outputs[0].mask == 7 && m.outputs[1].mask == 1, "output masks");
    CHECK(m.const_count == 10, "const_count includes defs: %u", m.const_count);
    CHECK(m.bumpenv_mask == 4, "bumpenv stage 2");
    CHECK((m.flags & (IR_MODF_KILL | IR_MODF_DEPTH_OUT | IR_MODF_CONST_REL)) == (IR_MODF_KILL | IR_MODF_DEPTH_OUT | IR_MODF_CONST_REL), "flags");
    ir_module_fini(&m);
}

struct sbuf { char b[4096]; u32 n; };
static void cat(const char *line, void *ctx)
{
    struct sbuf *s = (struct sbuf *)ctx;
    size_t l = strlen(line);
    if (s->n + l + 2 < sizeof s->b) { memcpy(s->b + s->n, line, l); s->n += (u32)l; s->b[s->n++] = '\n'; s->b[s->n] = 0; }
}

static void test_print(void)
{
    struct sh_ir_module m;
    struct ir_inst *in;
    struct sbuf s;
    static const char expect[] =
        "; ir v1 ps_1_4 (d3d) ntemp 4\n"
        "; in0 TEXCOORD0 .xy\n"
        "; out0 COLOR0 .xyzw\n"
        "; s0 2d\n"
        "; const_clamp 1\n"
        "; def c3 = (1, 0.5, -2, 0)\n"
        "   0  mad_x2_sat_clamp8 r0.xyz, -r1_bx2.wwww, |c[a0.x+3]|, l(1, 0.5, 0, 0)  ; @7\n"
        "   1  tex r1, in0, s0 2d proj\n"
        "   2  +mov_d4 r0.w, r2_comp\n"
        "   3  (!p0.xxyy) mov out0, r0\n"
        "   4  setp_ge p0, r0, r1_bias\n"
        "   5  mova_nearest a0.x, r0_x2.yyyy\n"
        "   6  rep i1\n"
        "   7    breakc_ne r0.xxxx, r1.yyyy\n"
        "   8  endrep\n"
        "   9  callnz L4, !b2\n"
        "  10  ret\n"
        "  11  label L4\n"
        "  12  ret\n";
    base(&m, 1);
    m.version_major = 1; m.version_minor = 4;
    m.const_clamp = 1.0f;
    m.nfdef = 1; m.fdefs[0].index = 3; m.fdefs[0].v[0] = 1; m.fdefs[0].v[1] = 0.5f; m.fdefs[0].v[2] = -2;
    in = I(&m, IR_OP_MAD, DR(0, 7), ir_src_swz(R(1), 3, 3, 3, 3), ir_src_reg(IR_FILE_CONST, 3), ir_src_imm(1, 0.5f, 0, 0));
    in->src[0].neg = 1; in->src[0].mod = IR_SMOD_BX2; in->src[1].abs = 1; in->src[1].rel.file = IR_FILE_ADDR;
    in->dst.shift = 1; in->dst.sat = 1; in->dst.range = 8; in->origin = 7;
    in = I(&m, IR_OP_TEX, DR(1, 15), ir_src_reg(IR_FILE_INPUT, 0), NOS(), NOS());
    in->tex_target = IR_TEX_2D; in->flags = IR_INSTF_TEX_PROJ;
    in = I(&m, IR_OP_MOV, DR(0, 8), R(2), NOS(), NOS());
    in->src[0].mod = IR_SMOD_COMP; in->dst.shift = -2; in->flags = IR_INSTF_COISSUE;
    in = I(&m, IR_OP_MOV, ir_dst_reg(IR_FILE_OUTPUT, 0, 15), R(0), NOS(), NOS());
    in->pred.file = IR_FILE_PRED; in->pred.neg = 1; in->pred.swz[0] = 0; in->pred.swz[1] = 0; in->pred.swz[2] = 1; in->pred.swz[3] = 1;
    in = I(&m, IR_OP_SETP, ir_dst_reg(IR_FILE_PRED, 0, 15), R(0), R(1), NOS());
    in->cmp = IR_CMP_GE; in->src[1].mod = IR_SMOD_BIAS;
    in = I(&m, IR_OP_MOVA, ir_dst_reg(IR_FILE_ADDR, 0, 1), ir_src_swz(R(0), 1, 1, 1, 1), NOS(), NOS());
    in->round = IR_ROUND_NEAREST; in->src[0].mod = IR_SMOD_X2;
    I(&m, IR_OP_REP, NOD(), ir_src_reg(IR_FILE_CONST_INT, 1), NOS(), NOS());
    in = I(&m, IR_OP_BREAKC, NOD(), ir_src_swz(R(0), 0, 0, 0, 0), ir_src_swz(R(1), 1, 1, 1, 1), NOS());
    in->cmp = IR_CMP_NE;
    I(&m, IR_OP_ENDREP, NOD(), NOS(), NOS(), NOS());
    in = I(&m, IR_OP_CALLNZ, NOD(), ir_src_reg(IR_FILE_CONST_BOOL, 2), NOS(), NOS());
    in->label = 4; in->src[0].neg = 1;
    I(&m, IR_OP_RET, NOD(), NOS(), NOS(), NOS());
    I(&m, IR_OP_LABEL, NOD(), NOS(), NOS(), NOS())->label = 4;
    I(&m, IR_OP_RET, NOD(), NOS(), NOS(), NOS());
    ir_compute_usage(&m);
    m.inputs[0].mask = 3;
    CHECK(validates(&m, NULL), "print module valid");
    s.n = 0; s.b[0] = 0;
    ir_print(&m, cat, &s);
    CHECK(strcmp(s.b, expect) == 0, "printed form differs:\n--- got\n%s--- expected\n%s", s.b, expect);
    ir_module_fini(&m);

    /* the depth compare's lookup */
    {
        char line[200];
        base(&m, 1);
        in = I(&m, IR_OP_TEX, DR(1, 15), ir_src_reg(IR_FILE_INPUT, 0), NOS(), NOS());
        in->tex_target = IR_TEX_2D; in->flags = IR_INSTF_TEX_SHADOW;
        ir_print_inst(&m, in, line, sizeof line);
        CHECK(strcmp(line, "tex r1, in0, s0 2d shadow") == 0, "shadow tex printed as '%s'", line);
        ir_module_fini(&m);
    }
}

int main(void)
{
    test_growth();
    test_helpers();
    test_positions();
    test_validate();
    test_usage();
    test_print();
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
