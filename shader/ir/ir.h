/* SPDX-License-Identifier: MIT */
/*
 * ir.h - the vec4 intermediate form shared by every front end (D3D
 * bytecode, fixed-function generators), the CPU interpreter and the NV50
 * backend (docs/design.md, "Shader pipeline", stage 2).
 *
 * The full contract - register files, evaluation order of modifiers, the
 * exact semantics of every opcode, and what the front end has already
 * lowered - is in shader/ir/design.md. This header is the reference for
 * the layout; design.md is the reference for the meaning. The CPU
 * interpreter (shader/interp/) is the executable definition: if the
 * README and the interpreter disagree, that is a bug in one of them.
 *
 * Stability: IR_VERSION changes on any incompatible change. Enumerations
 * only ever grow at the end. Portable C99 subset (CLAUDE.md rule 2).
 */
#ifndef NV50_SH_IR_H
#define NV50_SH_IR_H

#include "nv50core/types.h"

#define IR_VERSION        1

#define IR_MAX_SRC        3     /* sources per instruction */
#define IR_MAX_IO         32    /* input / output slots */
#define IR_MAX_SAMPLERS   16
#define IR_MAX_STAGES     8     /* texture stages with bump-env state */
#define IR_MAX_DEFS       256   /* def / defi / defb entries */
#define IR_MAX_TEMPS      4096
#define IR_ORIGIN_NONE    0xFFFFFFFFu

/* ------------------------------------------------------------------ files */

enum ir_file {
    IR_FILE_NONE = 0,      /* no operand (instruction without dst, unused src) */
    IR_FILE_TEMP,          /* float vec4 temporaries, index 0 .. ntemp-1 */
    IR_FILE_INPUT,         /* float vec4, index = slot in m->inputs[] (read only) */
    IR_FILE_OUTPUT,        /* float vec4, index = slot in m->outputs[] (write only) */
    IR_FILE_CONST,         /* float constant vec4 c#; m->fdefs override; may be relatively addressed */
    IR_FILE_CONST_INT,     /* integer constant vec4 i# (sm2+: loop/rep counters) */
    IR_FILE_CONST_BOOL,    /* boolean constant b# (sm2+), scalar, read as .x */
    IR_FILE_IMM,           /* literal float vec4 in ir_src.imm (front-end generated values) */
    IR_FILE_ADDR,          /* address register a0: integer vec4 (sm1 uses .x only) */
    IR_FILE_LOOP,          /* loop counter aL: integer scalar (sm3), set by LOOP */
    IR_FILE_PRED,          /* predicate p0: boolean vec4 (sm2x/sm3), written by SETP */
    IR_FILE_BUMPENV,       /* driver-side constants (the aux c-space, never clamped), read only,
                            * index < IR_MAX_AUX. Pixel programs:
                            *   index 2*s+0 = (BUMPENVMAT00, BUMPENVMAT01, BUMPENVMAT10, BUMPENVMAT11)
                            *   index 2*s+1 = (BUMPENVLSCALE, BUMPENVLOFFSET, 0, 0)
                            * for texture stage s (D3DTSS_* of that stage), then the fog of the
                            * epilogue behind an application pixel shader (IR_AUX_FOG*).
                            * Vertex programs: IR_AUX_CLIPPLANE + k = user clip plane k (clip space),
                            * IR_AUX_PSIZE = the point size clamp. */
    IR_FILE_COUNT
};

/* IR_FILE_BUMPENV layout beyond the bump-env values (shader.h sh_parse_opts) */
#define IR_AUX_FOGCOLOR   16   /* pixel: D3DRS_FOGCOLOR as RGBA floats */
#define IR_AUX_FOG        17   /* pixel: (end, 1 / (end - start), density, 0); start == end: (0, 0, density, 0) */
#define IR_AUX_FOGSEL     18   /* pixel: (A, B, 0, 0): table-fog depth = |(pos.z * A + B) / pos.w| of the
                                * fragment position input (A = zsel / (zmax - zmin), B = wsel - zsel *
                                * zmin / (zmax - zmin); zsel = 1 for an affine projection, else wsel = 1) */
#define IR_AUX_CLIPPLANE  0    /* vertex: planes 0..7 as the application set them (clip space) */
#define IR_AUX_PSIZE      8    /* vertex: (min, max, 0, 0) an oPts is clamped to (sh_parse_opts.vs_psize_clamp) */
#define IR_MAX_AUX        24

/* swizzle selectors */
#define IR_SWZ_X 0
#define IR_SWZ_Y 1
#define IR_SWZ_Z 2
#define IR_SWZ_W 3

/* write mask bits */
#define IR_MASK_X    1u
#define IR_MASK_Y    2u
#define IR_MASK_Z    4u
#define IR_MASK_W    8u
#define IR_MASK_XYZ  7u
#define IR_MASK_XYZW 15u

/* Source modifier function, applied after swizzle and abs, before neg. */
enum ir_srcmod {
    IR_SMOD_NONE = 0,
    IR_SMOD_BIAS,          /* x - 0.5          (D3D _bias)          */
    IR_SMOD_BX2,           /* 2x - 1           (D3D _bx2, "signed") */
    IR_SMOD_COMP,          /* 1 - x            (D3D 1-x complement) */
    IR_SMOD_X2,            /* 2x               (D3D ps_1_4 _x2)     */
    IR_SMOD_COUNT
};

/* Relative addressing of a register index: index + reg[rel.index].comp */
struct ir_rel {
    u8 file;               /* IR_FILE_NONE, IR_FILE_ADDR or IR_FILE_LOOP */
    u8 index;              /* register number of the address register (0 = a0) */
    u8 comp;               /* component of the address register, IR_SWZ_* */
    u8 pad;
};

/*
 * A source operand. Evaluation (README "Source operands"):
 *   v = fetch(file, index [+ rel])      -- vec4; c# clamped if m->const_clamp
 *   v = (v[swz[0]], v[swz[1]], v[swz[2]], v[swz[3]])
 *   if abs: v = |v|
 *   v = mod(v)                          -- IR_SMOD_*
 *   if neg: v = -v
 * For IR_FILE_IMM, fetch() returns imm[0..3]. For boolean/predicate
 * sources (CONST_BOOL, PRED) only swz and neg are meaningful and neg
 * means logical NOT.
 */
struct ir_src {
    u8 file;               /* enum ir_file */
    u8 swz[4];             /* IR_SWZ_* per position */
    u8 mod;                /* enum ir_srcmod */
    u8 neg;                /* 0/1 */
    u8 abs;                /* 0/1 */
    struct ir_rel rel;
    s32 index;
    float imm[4];
};

/*
 * The destination. Result processing per written component c
 * (README "Destination and result modifiers"):
 *   r = op result
 *   r = r * 2^shift                     -- shift in -3..3
 *   if sat:   r = clamp(r, 0, 1)        -- NaN becomes 0
 *   if range: r = clamp(r, -range, range)
 *   if pred and !predicate(c): component not written
 *   write component c iff mask has bit c
 */
struct ir_dst {
    u8 file;               /* enum ir_file; NONE for instructions without a result */
    u8 mask;               /* IR_MASK_* bits */
    u8 sat;
    s8 shift;              /* ps1 result scale: +1 _x2, +2 _x4, +3 _x8, -1 _d2, -2 _d4, -3 _d8 */
    u8 pp;                 /* partial precision hint; NV50 is fp32, may be ignored */
    u8 pad[3];
    float range;           /* ps1.x fixed-point range clamp magnitude, 0 = none */
    struct ir_rel rel;     /* sm3 output relative addressing; NONE otherwise */
    s32 index;
};

/* Predication: component c is written only if p0[swz[c]] != neg. */
struct ir_pred {
    u8 file;               /* IR_FILE_NONE (not predicated) or IR_FILE_PRED */
    u8 neg;
    u8 swz[4];
    u8 pad[2];
};

/* ---------------------------------------------------------------- opcodes */

/*
 * One line each; design.md has the full semantics table, which component
 * of which source is read, and what is replicated.
 * s0..s2 are the evaluated sources; ".x" means position 0 after swizzle.
 */
enum ir_op {
    IR_OP_NOP = 0,
    /* component-wise: dst.c = f(s0.c, s1.c, s2.c) */
    IR_OP_MOV,             /* s0 */
    IR_OP_ADD,             /* s0 + s1 */
    IR_OP_MUL,             /* s0 * s1 */
    IR_OP_MAD,             /* s0 * s1 + s2 (not fused) */
    IR_OP_MIN,             /* min(s0, s1), NaN-avoiding */
    IR_OP_MAX,             /* max(s0, s1), NaN-avoiding */
    IR_OP_SLT,             /* s0 < s1 ? 1 : 0 */
    IR_OP_SGE,             /* s0 >= s1 ? 1 : 0 */
    IR_OP_FRC,             /* s0 - floor(s0) */
    IR_OP_FLR,             /* floor(s0) */
    IR_OP_CMP,             /* s0 >= 0 ? s1 : s2 */
    IR_OP_CND,             /* s0 > 0.5 ? s1 : s2 */
    IR_OP_LRP,             /* s2 + s0 * (s1 - s2) */
    IR_OP_SGN,             /* s0 < 0 ? -1 : s0 > 0 ? 1 : 0 */
    /* dot products: result replicated to every written component */
    IR_OP_DP2ADD,          /* s0.x*s1.x + s0.y*s1.y + s2.x */
    IR_OP_DP3,             /* s0.x*s1.x + s0.y*s1.y + s0.z*s1.z */
    IR_OP_DP4,             /* ... + s0.w*s1.w */
    /* scalar: read position x of each source, result replicated */
    IR_OP_RCP,             /* 1 / s0.x */
    IR_OP_RSQ,             /* 1 / sqrt(|s0.x|) */
    IR_OP_EX2,             /* 2 ^ s0.x */
    IR_OP_LG2,             /* log2(|s0.x|) */
    IR_OP_POW,             /* |s0.x| ^ s1.x */
    /* macros with a fixed vec4 result layout (backend expands) */
    IR_OP_EXPP,            /* (2^floor(s0.x), s0.x - floor(s0.x), 2^s0.x, 1)   sm1 partial precision */
    IR_OP_LOGP,            /* (exponent(|s0.x|), mantissa(|s0.x|), log2|s0.x|, 1) sm1 partial precision */
    IR_OP_LIT,             /* (1, max(s0.x,0), s0.x>0 && s0.y>0 ? s0.y^clamp(s0.w) : 0, 1) */
    IR_OP_DST,             /* (1, s0.y*s1.y, s0.z, s1.w) */
    IR_OP_NRM,             /* s0.xyz * rsq(dot3(s0, s0)), w = same factor * s0.w */
    IR_OP_SINCOS,          /* x = cos(s0.x), y = sin(s0.x); mask must be within .xy */
    IR_OP_CRS,             /* cross(s0.xyz, s1.xyz); w undefined (mask within .xyz) */
    /* address register load */
    IR_OP_MOVA,            /* dst(ADDR).c = round(s0.c), rounding per inst.round */
    /* texture: sampler = inst.sampler, target = inst.tex_target, coordinates = s0 */
    IR_OP_TEX,             /* sample; IR_INSTF_TEX_PROJ divides by s0.w, IR_INSTF_TEX_BIAS biases LOD by s0.w,
                            * IR_INSTF_TEX_SHADOW compares with the reference s0.z */
    IR_OP_TXL,             /* sample at explicit LOD s0.w */
    IR_OP_TXD,             /* sample with gradients s1 (d/dx) and s2 (d/dy) */
    IR_OP_KIL,             /* discard the pixel if any component of s0 < 0 */
    IR_OP_DSX,             /* d(s0)/dx (pixel stage only) */
    IR_OP_DSY,             /* d(s0)/dy */
    /* structured control flow, see README "Control flow" */
    IR_OP_IF,              /* if (s0.x)            s0: CONST_BOOL or PRED */
    IR_OP_IFC,             /* if (s0.x <cmp> s1.x) */
    IR_OP_ELSE,
    IR_OP_ENDIF,
    IR_OP_REP,             /* repeat s0.x times     s0: CONST_INT */
    IR_OP_ENDREP,
    IR_OP_LOOP,            /* aL = s0.y; repeat s0.x times; aL += s0.z    s0: CONST_INT */
    IR_OP_ENDLOOP,
    IR_OP_BREAK,           /* leave innermost REP/LOOP (honours inst.pred, component swz[0]) */
    IR_OP_BREAKC,          /* break if (s0.x <cmp> s1.x) */
    IR_OP_CALL,            /* call subroutine inst.label */
    IR_OP_CALLNZ,          /* call inst.label if s0.x (CONST_BOOL or PRED) */
    IR_OP_RET,             /* return from subroutine; at top level: end of main program */
    IR_OP_LABEL,           /* start of subroutine inst.label (after the main program's RET) */
    IR_OP_SETP,            /* dst(PRED).c = s0.c <cmp> s1.c */
    IR_OP_COUNT
};

/* comparisons for IFC / BREAKC / SETP (inst.cmp) */
enum ir_cmp {
    IR_CMP_NONE = 0,
    IR_CMP_GT, IR_CMP_EQ, IR_CMP_GE, IR_CMP_LT, IR_CMP_NE, IR_CMP_LE,
    IR_CMP_COUNT
};

/* texture targets (inst.tex_target, m->sampler_target[]) */
enum ir_tex_target {
    IR_TEX_NONE = 0,
    IR_TEX_1D,             /* reads s0.x; sampled as a 2D texture at v = 0 */
    IR_TEX_2D,             /* reads s0.xy */
    IR_TEX_CUBE,           /* reads s0.xyz as a direction */
    IR_TEX_3D,             /* reads s0.xyz */
    IR_TEX_COUNT
};

/* rounding for MOVA (inst.round) */
enum ir_round {
    IR_ROUND_FLOOR = 0,    /* vs_1_x "mov a0.x": round toward -infinity */
    IR_ROUND_NEAREST       /* vs_2_0+ "mova": floor(x + 0.5) */
};

/* inst.flags */
#define IR_INSTF_TEX_PROJ   0x0001u  /* TEX: coordinates used are s0 / s0.w */
#define IR_INSTF_TEX_BIAS   0x0002u  /* TEX: LOD bias in s0.w */
#define IR_INSTF_COISSUE    0x0004u  /* informational: second half of a ps1 co-issued pair.
                                      * Already sequentialised by the front end; no backend action. */
#define IR_INSTF_GENERATED  0x0008u  /* informational: helper instruction made by lowering */
#define IR_INSTF_TEX_SHADOW 0x0010u  /* TEX on a 1D or 2D target: s0.z is the reference of a depth
                                      * compare (OpenGL 1.4's ARB_shadow, 3.8.14). The function is the
                                      * sampler's (the TSC's; sh_texture.compare): each depth texel is
                                      * replaced by 1 or 0 before the filter weights. Not with PROJ or
                                      * BIAS (the front end divides and clamps the reference itself);
                                      * a sampler without a compare ignores the reference (design.md 6) */

struct ir_inst {
    u16 op;                /* enum ir_op */
    u16 flags;             /* IR_INSTF_* */
    u8  nsrc;              /* number of used src[] entries (== ir_op_info(op)->nsrc) */
    u8  cmp;               /* enum ir_cmp for IFC / BREAKC / SETP */
    u8  sampler;           /* texture ops: sampler / texture stage index */
    u8  tex_target;        /* texture ops: enum ir_tex_target */
    u8  round;             /* MOVA: enum ir_round */
    u8  pad[3];
    struct ir_pred pred;
    struct ir_dst dst;
    struct ir_src src[IR_MAX_SRC];
    u32 label;             /* CALL / CALLNZ / LABEL */
    u32 origin;            /* token offset of the originating D3D instruction, or IR_ORIGIN_NONE */
};

/* ------------------------------------------------------- module and I/O */

/* I/O semantics. Values 0..13 equal D3DDECLUSAGE_* (d3d9types.h). */
enum ir_semantic {
    IR_SEM_POSITION = 0,   /* vertex input / output: object / clip position. Pixel INPUT: the
                              fragment position as gl_FragCoord: .xy window pixel coordinates,
                              .z window depth (after the viewport depth range, 0..1), .w = 1 / clip w */
    IR_SEM_BLENDWEIGHT = 1,
    IR_SEM_BLENDINDICES = 2,
    IR_SEM_NORMAL = 3,
    IR_SEM_PSIZE = 4,
    IR_SEM_TEXCOORD = 5,
    IR_SEM_TANGENT = 6,
    IR_SEM_BINORMAL = 7,
    IR_SEM_TESSFACTOR = 8,
    IR_SEM_POSITIONT = 9,
    IR_SEM_COLOR = 10,
    IR_SEM_FOG = 11,
    IR_SEM_DEPTH = 12,
    IR_SEM_SAMPLE = 13,
    IR_SEM_GENERIC = 32,   /* vertex input without a dcl (DX8 vs_1_1): usage_index = v# */
    IR_SEM_VPOS = 33,      /* ps_3_0 vPos */
    IR_SEM_VFACE = 34,     /* ps_3_0 vFace */
    IR_SEM_CLIPDIST = 35,  /* vertex output: a user clip distance, scalar (.x); usage_index = plane 0..7;
                              the primitive keeps where it is >= 0 */
    IR_SEM_BCOLOR = 36,    /* vertex output: the back colour usage_index (0, 1) of two-sided lighting:
                              what a back-facing polygon's pixel program reads as COLOR usage_index
                              (the backend's linkage; no pixel input has this semantic) */
    IR_SEM_COUNT
};

/* ir_io.flags */
#define IR_IOF_CENTROID   0x01u    /* interpolate at centroid */
#define IR_IOF_FLAT       0x02u    /* not interpolated (follows D3DRS_SHADEMODE for COLOR) */
#define IR_IOF_SCALAR     0x04u    /* only .x is meaningful (fog, point size, depth) */

/* where an I/O slot came from in the D3D shader, for diagnostics and tests */
enum ir_d3dreg {
    IR_D3D_NONE = 0,
    IR_D3D_V,              /* v# (vs input, ps1 colour input) */
    IR_D3D_T,              /* t# (ps1 texture coordinate input) */
    IR_D3D_OPOS, IR_D3D_OFOG, IR_D3D_OPTS, IR_D3D_OD, IR_D3D_OT,
    IR_D3D_OC,             /* ps colour output (ps1: r0 at the end) */
    IR_D3D_ODEPTH,         /* ps depth output (ps1: texdepth/texm3x2depth) */
    IR_D3D_O               /* vs_3_0 o# */
};

struct ir_io {
    u8  usage;             /* enum ir_semantic */
    u8  usage_index;
    u8  flags;             /* IR_IOF_* */
    u8  mask;              /* components read (inputs) / written (outputs) by the program */
    u8  d3d_reg;           /* enum ir_d3dreg */
    u8  pad;
    u16 d3d_index;         /* register number within d3d_reg */
};

struct ir_fdef { u32 index; float v[4]; };     /* def  c#: overrides the application constant */
struct ir_idef { u32 index; s32 v[4]; };       /* defi i# */
struct ir_bdef { u32 index; u32 v; };          /* defb b# */

/* m->flags */
#define IR_MODF_KILL        0x0001u   /* contains KIL */
#define IR_MODF_DEPTH_OUT   0x0002u   /* writes an IR_SEM_DEPTH output */
#define IR_MODF_CONST_REL   0x0004u   /* reads c# with relative addressing */
#define IR_MODF_FLOW        0x0008u   /* contains control flow */
#define IR_MODF_DERIV       0x0010u   /* contains DSX/DSY */

enum ir_source_kind {
    IR_SRC_D3D = 0,        /* D3D shader bytecode (frontend/d3dsm.c) */
    IR_SRC_FFVS,           /* fixed-function vertex generator */
    IR_SRC_FFPS,           /* fixed-function pixel generator */
    IR_SRC_INTERNAL        /* the HAL's own programs (frontend/internal.c) */
};

struct sh_ir_module {
    u32 ir_version;        /* IR_VERSION */
    u8  stage;             /* enum sh_stage (shader.h): 0 vertex, 1 pixel */
    u8  source;            /* enum ir_source_kind */
    u8  version_major;     /* D3D shader version; 0.0 for fixed function */
    u8  version_minor;

    struct ir_inst *insts;
    u32 ninst, cap;
    u32 ntemp;             /* temp indices used are < ntemp */

    u32 ninput, noutput;
    struct ir_io inputs[IR_MAX_IO];
    struct ir_io outputs[IR_MAX_IO];

    u8  sampler_target[IR_MAX_SAMPLERS];   /* enum ir_tex_target; NONE = unused */
    u32 sampler_mask;      /* bit s set if any texture op uses sampler s */
    u32 bumpenv_mask;      /* bit s set if IR_FILE_BUMPENV of stage s is read */
    u32 aux_count;         /* highest IR_FILE_BUMPENV index read + 1 (0: the aux c-space is not read) */

    u32 const_count;       /* highest c# read with absolute addressing + 1 */
    float const_clamp;     /* > 0: every read of IR_FILE_CONST is clamped to
                            * [-const_clamp, const_clamp] (ps1.x: 1.0). The HAL
                            * clamps on upload; fdefs are already clamped. */
    u32 flags;             /* IR_MODF_* */

    u32 nfdef, nidef, nbdef;
    struct ir_fdef fdefs[IR_MAX_DEFS];
    struct ir_idef idefs[16];
    struct ir_bdef bdefs[16];

    /* Appended (IR v1 compatible; 0 keeps the old meaning). Set by the front
     * end, not by ir_compute_usage: relative c# reads stay below this index.
     * 0 = 256, D3D's constant file. The fixed-function vertex generator sets
     * it for its indexed-blending palette (FFVS_CONST_COUNT). */
    u32 const_rel_range;
};

/* ------------------------------------------------------------- op info */

enum ir_op_kind {
    IR_OPK_COMPONENT = 0,  /* dst.c depends on position c of each source */
    IR_OPK_DOT,            /* fixed source positions, result replicated */
    IR_OPK_SCALAR,         /* source position x only, result replicated */
    IR_OPK_MACRO,          /* fixed vec4 result layout, fixed source positions */
    IR_OPK_TEX,            /* texture sample / kill / derivatives */
    IR_OPK_FLOW            /* control flow */
};

struct ir_op_info {
    const char *name;      /* printer mnemonic */
    u8 nsrc;
    u8 kind;               /* enum ir_op_kind */
    u8 has_dst;            /* 1 if dst must be set, 0 if dst.file must be NONE */
    u8 pad;
};

const struct ir_op_info *ir_op_info(u32 op);   /* NULL for op >= IR_OP_COUNT */
const char *ir_file_name(u32 file);
const char *ir_semantic_name(u32 usage);
const char *ir_cmp_name(u32 cmp);

/* ------------------------------------------------------------- building */

int  ir_module_init(struct sh_ir_module *m, u32 stage);
void ir_module_fini(struct sh_ir_module *m);
/* Appends a zeroed instruction (no pred, no dst, src files NONE, identity
 * swizzles, origin NONE) with nsrc from the op table. NULL on OOM. The
 * pointer is valid until the next ir_emit. */
struct ir_inst *ir_emit(struct sh_ir_module *m, u16 op);
/* Same, but inserted before instruction pos (pos == ninst appends).
 * Pointers into m->insts are invalidated. */
struct ir_inst *ir_insert(struct sh_ir_module *m, u32 pos, u16 op);

/* Operand constructors (identity swizzle, no modifiers / full mask). */
struct ir_src ir_src_reg(u32 file, s32 index);
struct ir_src ir_src_imm(float x, float y, float z, float w);
struct ir_src ir_src_swz(struct ir_src s, u32 x, u32 y, u32 z, u32 w);  /* composes with existing swizzle */
struct ir_src ir_src_neg(struct ir_src s);
struct ir_dst ir_dst_reg(u32 file, s32 index, u32 mask);

/* New temp index (m->ntemp++); -1 when IR_MAX_TEMPS is reached. */
s32  ir_new_temp(struct sh_ir_module *m);
/* Find or add an I/O slot by semantic. Returns slot or -1 when full. */
s32  ir_input_slot(struct sh_ir_module *m, u32 usage, u32 usage_index);
s32  ir_output_slot(struct sh_ir_module *m, u32 usage, u32 usage_index);
s32  ir_find_input(const struct sh_ir_module *m, u32 usage, u32 usage_index);
s32  ir_find_output(const struct sh_ir_module *m, u32 usage, u32 usage_index);

/* --------------------------------------------------------- analysis help */

/* Recompute the derived module fields from the instructions: inputs[].mask
 * (components read), outputs[].mask (components written), bumpenv_mask,
 * const_count and the IR_MODF_* flags. sampler_mask/sampler_target are set
 * by the front end (they carry the target). Front ends call this last. */
void ir_compute_usage(struct sh_ir_module *m);

/* Source positions (0..3, bitmask) of src[s] that inst reads, given its
 * dst mask and op (README "Which components are read"). */
u32 ir_src_positions(const struct ir_inst *in, u32 s);
/* Register components (bitmask) of src[s] that inst reads: positions
 * mapped through the swizzle. */
u32 ir_src_reg_mask(const struct ir_inst *in, u32 s);
/* Number of coordinate components a target uses (1, 2 or 3). */
u32 ir_tex_coord_count(u32 target);

/* ------------------------------------------------------------- checking */

struct sh_diag;            /* shader.h */
/* Structural validation of the whole module: op/file/index ranges, masks,
 * swizzles, operand files allowed per position, balanced control flow,
 * I/O table references. Returns 0 or SH_ERR_IR with a message in diag. */
int ir_validate(const struct sh_ir_module *m, struct sh_diag *diag);

/* ------------------------------------------------------------- printing */

/* Stable textual dump (README "Printed form"). out() receives one line at
 * a time without the newline. */
void ir_print(const struct sh_ir_module *m, void (*out)(const char *line, void *ctx), void *ctx);
/* One instruction into buf (always NUL terminated). Returns length. */
u32  ir_print_inst(const struct sh_ir_module *m, const struct ir_inst *in, char *buf, u32 size);

#endif /* NV50_SH_IR_H */
