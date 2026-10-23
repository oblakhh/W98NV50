/*
 * ir.h - vec4 intermediate form shared by every front end and the NV50
 * backend. Modeled on D3D shader semantics so the sm1..sm3 front ends
 * are mostly 1:1, with every modifier made explicit (DESIGN.md, Shader
 * pipeline, stage 2).
 */
#ifndef NV50_SH_IR_H
#define NV50_SH_IR_H

#include "nv50core/types.h"

enum ir_file {
    IR_FILE_TEMP = 0,      /* r# */
    IR_FILE_INPUT,         /* v# / t# (ps1) / texcoords */
    IR_FILE_CONST,         /* c# float constants */
    IR_FILE_CONST_INT,     /* i# */
    IR_FILE_CONST_BOOL,    /* b# */
    IR_FILE_OUTPUT,        /* oPos, oD#, oT#, oC#, oDepth, o# */
    IR_FILE_ADDR,          /* a0 */
    IR_FILE_LOOP,          /* aL */
    IR_FILE_PRED,          /* p0 */
    IR_FILE_SAMPLER,       /* s# */
    IR_FILE_IMM            /* literal, value in ir_src.imm */
};

enum ir_op {
    IR_OP_NOP = 0,
    /* arithmetic */
    IR_OP_MOV, IR_OP_ADD, IR_OP_SUB, IR_OP_MUL, IR_OP_MAD, IR_OP_DP3, IR_OP_DP4,
    IR_OP_MIN, IR_OP_MAX, IR_OP_SLT, IR_OP_SGE, IR_OP_RCP, IR_OP_RSQ, IR_OP_EXP,
    IR_OP_LOG, IR_OP_FRC, IR_OP_LRP, IR_OP_CMP, IR_OP_CND, IR_OP_ABS, IR_OP_NRM,
    IR_OP_SINCOS, IR_OP_POW, IR_OP_CRS, IR_OP_DP2ADD, IR_OP_DSX, IR_OP_DSY,
    IR_OP_MOVA,
    /* texture */
    IR_OP_TEX, IR_OP_TEXLD_PROJ, IR_OP_TEXLD_BIAS, IR_OP_TEXLDL, IR_OP_TEXLDD,
    IR_OP_TEXKILL,
    /* control flow (structured; lowered to NV50 branches in backend) */
    IR_OP_IF, IR_OP_IFC, IR_OP_ELSE, IR_OP_ENDIF, IR_OP_LOOP, IR_OP_ENDLOOP,
    IR_OP_REP, IR_OP_ENDREP, IR_OP_BREAK, IR_OP_BREAKC, IR_OP_CALL, IR_OP_CALLNZ,
    IR_OP_RET, IR_OP_LABEL, IR_OP_SETP,
    IR_OP_COUNT
};

struct ir_src {
    u8 file;               /* enum ir_file */
    u8 swizzle[4];         /* 0..3 = x,y,z,w */
    u8 neg;                /* bitmask per component */
    u8 abs;
    u8 rel;                /* relative addressing through a0/aL */
    u8 mod;                /* IR_SRCMOD_* (ps1 modifiers made explicit) */
    s16 index;
    float imm[4];
};

#define IR_SRCMOD_BIAS      1   /* -0.5 */
#define IR_SRCMOD_BX2       2   /* *2-1 */
#define IR_SRCMOD_COMP      3   /* 1-x */
#define IR_SRCMOD_X2        4
#define IR_SRCMOD_DZ        5   /* ps1.4 _dz */
#define IR_SRCMOD_DW        6

struct ir_dst {
    u8 file;
    u8 mask;               /* write mask bits x=1 y=2 z=4 w=8 */
    u8 sat;                /* _sat */
    u8 shift;              /* ps1 result shift: 0, +1 (x2), +2 (x4), -1 (d2) ... as signed */
    u8 pp;                 /* partial precision requested (ignored by NV50) */
    u8 rel;
    s16 index;
};

struct ir_inst {
    u16 op;                /* enum ir_op */
    u8  nsrc;
    u8  pred_enable, pred_neg, pred_swz;   /* sm3 predication */
    u8  cmp;               /* comparison for IFC/BREAKC/SETP: D3DSPC_* */
    u8  tex_target;        /* 2D, CUBE, VOLUME for texture ops */
    struct ir_dst dst;
    struct ir_src src[4];
    u32 label;             /* for LABEL/CALL */
};

struct sh_ir_module {
    u32 stage;             /* enum sh_stage */
    u32 version_major, version_minor;
    struct ir_inst *insts;
    u32 ninst, cap;
    u32 ntemp;             /* highest temp index + 1 */
    u32 clamp_range;       /* ps1.x: 1 = [-1,1] (ps1.1-1.3), 8 = [-8,8] (ps1.4); 0 = none */
    u32 input_decl[32];    /* sm3 dcl_* semantics per input */
    u32 output_decl[32];
    u32 sampler_decl[16];  /* dcl_2d/_cube/_volume */
};

int  ir_module_init(struct sh_ir_module *m, u32 stage);
void ir_module_fini(struct sh_ir_module *m);
struct ir_inst *ir_emit(struct sh_ir_module *m, u16 op);

/* lowering passes (ir/lower.c): scalarise is the backend's job; these run on vec4 */
int  ir_lower_macros(struct sh_ir_module *m);     /* m4x4, lit, dst, sincos, nrm, ps1 tex ops → basic ops */
int  ir_lower_modifiers(struct sh_ir_module *m);  /* explicit bias/bx2/shift/sat/clamp */
int  ir_optimize(struct sh_ir_module *m);         /* copy propagation, dead code */

/* ir/print.c: textual dump for tests and envydis cross-checks */
void ir_print(const struct sh_ir_module *m, void (*out)(const char *line, void *ctx), void *ctx);

#endif /* NV50_SH_IR_H */
