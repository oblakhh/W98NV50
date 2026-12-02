/* SPDX-License-Identifier: MIT */
/*
 * nv50.h - internals of the NV50 backend: the scalar low-level IR (LIR)
 * that sits between the vec4 IR and machine code, and the pass entry
 * points. Pipeline (backend.c, sh_nv50_compile):
 *
 *   nv50_assign_io   I/O slot layout (link.c)        -> struct sh_nv50_info
 *   nv50_lower       vec4 IR -> scalar LIR (lower.c): macros expanded,
 *                    swizzles resolved, modifiers / shift / sat / range
 *                    explicit, SSA-like virtual registers
 *   nv50_opt         copy propagation, coalescing into fixed register
 *                    blocks, dead-code removal (opt.c)
 *   nv50_ra          first-fit interval allocation (ra.c)
 *   nv50_emit        LIR -> 64-bit NV50 instructions (emit.c, isa.h)
 *
 * The LIR is straight-line: control flow (sm2/sm3) is not translated
 * (design.md "7. What the backend does not translate"). Portable C subset (CLAUDE.md rule 2).
 */
#ifndef NV50_SH_BACKEND_NV50_H
#define NV50_SH_BACKEND_NV50_H

#include "nv50core/types.h"
#include "shader.h"
#include "ir/ir.h"

#define NV50_MAX_GPR      128     /* $r0..$r127, [isa] "Registers" */
#define NV50_MAX_VREGS    65536
#define NV50_GROUP_MAX    8       /* registers in one block (texture: 4, FP results: <= 8 for now) */

/* scalar operations */
enum nv50_lop {
    LOP_NOP = 0,
    LOP_MOV,        /* dst = src0                      (src mods -> cvt f32 at emission) */
    LOP_MOVI,       /* dst = imm (raw 32-bit pattern) */
    LOP_LDC,        /* dst = c<sub>[$a<arel> + aux bytes] */
    LOP_LDA,        /* VP: dst = a[aux bytes] */
    LOP_INTERP,     /* FP: dst = v[aux bytes]; sub = NV50_INTERP_*; perspective: * src0 */
    LOP_STO,        /* VP: o[aux bytes] = src0 */
    LOP_ADD,        /* dst = src0 + src1 */
    LOP_MUL,        /* dst = src0 * src1 */
    LOP_MAD,        /* dst = src0 * src1 + src2 */
    LOP_MIN,
    LOP_MAX,
    LOP_SET,        /* dst = (src0 <cc> src1) ? 0xffffffff : 0 */
    LOP_AND,        /* b32 */
    LOP_OR,         /* b32 */
    LOP_SHR,        /* u32 dst = src0 >> imm */
    LOP_CVT,        /* sub = NV50_CVTK_* */
    LOP_RCP,
    LOP_RSQ,
    LOP_LG2,
    LOP_EX2,        /* src0 must come from LOP_PREEX2 */
    LOP_SIN,        /* src0 from LOP_PRESIN */
    LOP_COS,
    LOP_PREEX2,
    LOP_PRESIN,
    LOP_SEL,        /* dst = (src0 <cc> src1) ? src2 : src3; emitted as set $c0 + 2 predicated movs */
    LOP_KILL,       /* discard if (src0 <cc> src1); emitted as set $c0 + predicated discard */
    LOP_ARL,        /* $a<aux> = src0 << imm  (src0 is an s32) */
    LOP_TEX,        /* group: coordinates in members 0..imm-1, results in members 0..3 */
    LOP_QUADOP,     /* FP: dst = op<lane>(src0 of the quad's lane `sub`, src0); sub = NV50_QUAD_DX / _DY,
                     * imm = the four lanes' operations (isa.h NV50_QUADOP_DFDX / _DFDY): derivatives */
    LOP_COUNT
};

enum nv50_cvtk {
    NV50_CVTK_F2F = 0,      /* f32 <- f32 (abs / neg / sat only) */
    NV50_CVTK_FLOOR,        /* f32 <- f32, rmi */
    NV50_CVTK_F2I_FLOOR,    /* s32 <- f32, rmi (saturating) */
    NV50_CVTK_U2F,          /* f32 <- u32 */
    NV50_CVTK_S2F           /* f32 <- s32 */
};

enum nv50_interp_mode { NV50_INTERP_LINEAR = 0, NV50_INTERP_PERSP, NV50_INTERP_FLAT };

/* LOP_TEX sub */
#define NV50_TEXK_AUTO   0
#define NV50_TEXK_BIAS   1
#define NV50_TEXK_LOD    2
#define NV50_TEXF_CUBE   0x10

struct nv50_src {
    s32 v;          /* vreg */
    u8  neg, abs;
    u8  pad[2];
};

struct nv50_inst {
    u8  op;         /* enum nv50_lop */
    u8  nsrc;
    u8  cc;         /* enum nv50_cc for SET / SEL / KILL; LOP_TEX: result mask (opt.c tex_masks) */
    u8  sub;        /* LDC: c-space; INTERP: mode; CVT: kind; TEX: kind | flags */
    u8  sat;
    u8  arel;       /* LDC: address register 1..4, 0 = none */
    u8  pad[2];
    s32 dst;        /* vreg, -1 = none */
    s32 group;      /* LOP_TEX: register block */
    struct nv50_src src[4];
    u32 imm;        /* MOVI bits; SHR / ARL shift; TEX argument count */
    u32 aux;        /* byte offset (LDC LDA INTERP STO); TEX unit; ARL $a index */
};

struct nv50_vreg {
    s32 group;      /* -1 or index into groups */
    u8  gidx;       /* member index in the group */
    u8  pad[3];
    s32 phys;       /* assigned register, -1 before RA */
    s32 ndef, nuse; /* filled by nv50_count_uses */
    s32 defi;       /* defining instruction (SSA vregs), -1 */
};

struct nv50_group {
    u8  width;      /* consecutive registers */
    s8  fixed;      /* 1: base is fixed (FP result registers) */
    u8  pad[2];
    s32 base;       /* physical base register (fixed or assigned) */
    s32 member[NV50_GROUP_MAX];  /* vreg of each member */
    s32 last_pos;   /* fixed groups: live until the end of the program */
};

struct nv50_lir {
    struct nv50_inst *insts;
    u32 ninst, cap;
    struct nv50_vreg *vregs;
    u32 nvreg, vcap;
    struct nv50_group *groups;
    u32 ngroup, gcap;
    u32 stage;
    int oom;
    u32 debug;      /* SH_DEBUG_TEX_* (shader.h): bisecting aids, 0 normally */
};

/* I/O layout computed before lowering (link.c) */
struct nv50_io_layout {
    u16 in_addr[IR_MAX_IO][4];   /* VP a[] / FP v[] byte address per component; 0xffff unused */
    u16 out_addr[IR_MAX_IO][4];  /* VP o[] byte address / FP result register per component */
    u16 posw_addr;               /* FP: v[] address of position.w (for 1/w) */
};

/* lir.c helpers */
int  nv50_lir_init(struct nv50_lir *L, u32 stage);
void nv50_lir_fini(struct nv50_lir *L);
s32  nv50_vreg_new(struct nv50_lir *L);
/* -1 if width > NV50_GROUP_MAX; check L->oom for allocation failure */
s32  nv50_group_new(struct nv50_lir *L, u32 width, int fixed_base);
struct nv50_inst *nv50_inst_add(struct nv50_lir *L, u32 op);
/* list the vregs an instruction reads / writes (TEX expands its group) */
u32  nv50_inst_uses(const struct nv50_lir *L, const struct nv50_inst *in, s32 *out, u32 max);
u32  nv50_inst_defs(const struct nv50_lir *L, const struct nv50_inst *in, s32 *out, u32 max);
void nv50_count_uses(struct nv50_lir *L);
int  nv50_inst_has_side_effect(const struct nv50_inst *in);
/* LIR dump for debugging and tests (one instruction per call) */
u32  nv50_lir_print_inst(const struct nv50_lir *L, const struct nv50_inst *in, char *buf, u32 size);

/* passes */
int  nv50_assign_io(const struct sh_ir_module *m, struct sh_nv50_info *info,
                    struct nv50_io_layout *lay, struct sh_diag *diag);
int  nv50_lower(const struct sh_ir_module *m, const struct sh_nv50_info *info,
                const struct nv50_io_layout *lay, struct nv50_lir *L, struct sh_diag *diag);
void nv50_opt(struct nv50_lir *L);
int  nv50_ra(struct nv50_lir *L, u32 *gpr_count, struct sh_diag *diag);
int  nv50_emit(const struct nv50_lir *L, u32 **code, u32 *nwords, struct sh_diag *diag);

#endif /* NV50_SH_BACKEND_NV50_H */
