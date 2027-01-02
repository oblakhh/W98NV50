/* SPDX-License-Identifier: MIT */
/*
 * d3dsm.c - D3D shader bytecode front end: tokens -> vec4 IR.
 *
 * Structure:
 *   1. decode(): generic D3D9 token walker for every version (1.x fixed
 *      parameter counts, 2.0+ instruction length field, comments, END,
 *      parameter-token bit 31). Produces an array of decoded instructions
 *      or a precise error. sm2/sm3 stop after this step (UNSUPPORTED).
 *   2. translate(): vs_1_0/1_1 and ps_1_0..1_4 to IR. Every D3D modifier,
 *      the ps1 range clamp, co-issue, the ps1 texture-addressing ops and
 *      the matrix macros are made explicit here (see shader/ir/design.md,
 *      "What the D3D front end lowers").
 *
 * Token encodings: frontend/d3dtok.h (mirrored from MinGW d3d9types.h and
 * checked against it by shader/tests/test_d3dtok.c). Per-version opcode
 * availability and parameter counts were cross-read against Wine
 * dlls/wined3d/shader_sm1.c (vs_opcode_table, ps_opcode_table) and the
 * DirectX 8/9 SDK instruction lists; register limits against Wine
 * dlls/wined3d/shader.c (shader_set_limits). Nothing is copied from Wine.
 */
#include "shader.h"
#include "ir/ir.h"
#include "frontend/d3dtok.h"
#include "frontend/ffgen.h"
#include <stdlib.h>
#include <string.h>

#define MAX_D3D_INSTS   4096
#define V(maj, min)     (((u32)(maj) << 8) | (u32)(min))

/* IR temp layout for D3D registers */
#define VS_NTEMP_D3D    12      /* r0..r11 -> IR temps 0..11 */
#define PS_T_BASE       8       /* ps1 t0..t7 -> IR temps 8..15; r0..r5 -> 0..5 */
#define PS_NTEMP_D3D    16

void sh_parse_opts_init(struct sh_parse_opts *o)
{
    memset(o, 0, sizeof *o);
    o->level = SH_LEVEL_SM1;
}

/* ================================================================ opcode table */

enum dkind {
    K_ARITH,       /* ordinary arithmetic */
    K_TEX,         /* ps1 texture-address instruction */
    K_DEF, K_DCL, K_PHASE, K_NOP
};

struct dop {
    u16 op;
    const char *name;
    u8  np;        /* parameter tokens in 1.x, dst included */
    u8  kind;
    u16 vs_min, vs_max;   /* 0 = not in vs_1_x */
    u16 ps_min, ps_max;   /* 0 = not in ps_1_x */
};

/* sm1 availability (DX8/DX9 SDK instruction lists; Wine shader_sm1.c tables agree
 * except that Wine is more permissive for vs/ps arithmetic ops). */
static const struct dop dops[] = {
    { SM_SIO_NOP,       "nop",        0, K_NOP,   V(1,0), V(1,1), V(1,0), V(1,4) },
    { SM_SIO_MOV,       "mov",        2, K_ARITH, V(1,0), V(1,1), V(1,0), V(1,4) },
    { SM_SIO_ADD,       "add",        3, K_ARITH, V(1,0), V(1,1), V(1,0), V(1,4) },
    { SM_SIO_SUB,       "sub",        3, K_ARITH, V(1,0), V(1,1), V(1,0), V(1,4) },
    { SM_SIO_MAD,       "mad",        4, K_ARITH, V(1,0), V(1,1), V(1,0), V(1,4) },
    { SM_SIO_MUL,       "mul",        3, K_ARITH, V(1,0), V(1,1), V(1,0), V(1,4) },
    { SM_SIO_RCP,       "rcp",        2, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_RSQ,       "rsq",        2, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_DP3,       "dp3",        3, K_ARITH, V(1,0), V(1,1), V(1,0), V(1,4) },
    { SM_SIO_DP4,       "dp4",        3, K_ARITH, V(1,0), V(1,1), V(1,2), V(1,4) },
    { SM_SIO_MIN,       "min",        3, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_MAX,       "max",        3, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_SLT,       "slt",        3, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_SGE,       "sge",        3, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_EXP,       "exp",        2, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_LOG,       "log",        2, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_LIT,       "lit",        2, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_DST,       "dst",        3, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_LRP,       "lrp",        4, K_ARITH, 0, 0,           V(1,0), V(1,4) },
    { SM_SIO_FRC,       "frc",        2, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_M4x4,      "m4x4",       3, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_M4x3,      "m4x3",       3, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_M3x4,      "m3x4",       3, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_M3x3,      "m3x3",       3, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_M3x2,      "m3x2",       3, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_DCL,       "dcl",        2, K_DCL,   V(1,0), V(1,1), 0, 0 },
    { SM_SIO_EXPP,      "expp",       2, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_LOGP,      "logp",       2, K_ARITH, V(1,0), V(1,1), 0, 0 },
    { SM_SIO_CND,       "cnd",        4, K_ARITH, 0, 0,           V(1,0), V(1,4) },
    { SM_SIO_DEF,       "def",        5, K_DEF,   V(1,0), V(1,1), V(1,0), V(1,4) },
    { SM_SIO_CMP,       "cmp",        4, K_ARITH, 0, 0,           V(1,2), V(1,4) },
    { SM_SIO_BEM,       "bem",        3, K_ARITH, 0, 0,           V(1,4), V(1,4) },
    { SM_SIO_TEXCOORD,  "texcoord",   1, K_TEX,   0, 0,           V(1,0), V(1,4) },  /* texcrd: 2 in 1.4 */
    { SM_SIO_TEXKILL,   "texkill",    1, K_TEX,   0, 0,           V(1,0), V(1,4) },
    { SM_SIO_TEX,       "tex",        1, K_TEX,   0, 0,           V(1,0), V(1,4) },  /* texld: 2 in 1.4 */
    { SM_SIO_TEXBEM,    "texbem",     2, K_TEX,   0, 0,           V(1,0), V(1,3) },
    { SM_SIO_TEXBEML,   "texbeml",    2, K_TEX,   0, 0,           V(1,0), V(1,3) },
    { SM_SIO_TEXREG2AR, "texreg2ar",  2, K_TEX,   0, 0,           V(1,0), V(1,3) },
    { SM_SIO_TEXREG2GB, "texreg2gb",  2, K_TEX,   0, 0,           V(1,0), V(1,3) },
    { SM_SIO_TEXM3x2PAD,"texm3x2pad", 2, K_TEX,   0, 0,           V(1,0), V(1,3) },
    { SM_SIO_TEXM3x2TEX,"texm3x2tex", 2, K_TEX,   0, 0,           V(1,0), V(1,3) },
    { SM_SIO_TEXM3x3PAD,"texm3x3pad", 2, K_TEX,   0, 0,           V(1,0), V(1,3) },
    { SM_SIO_TEXM3x3TEX,"texm3x3tex", 2, K_TEX,   0, 0,           V(1,0), V(1,3) },
    { SM_SIO_TEXM3x3SPEC,"texm3x3spec",3, K_TEX,  0, 0,           V(1,0), V(1,3) },
    { SM_SIO_TEXM3x3VSPEC,"texm3x3vspec",2,K_TEX, 0, 0,           V(1,0), V(1,3) },
    { SM_SIO_TEXREG2RGB,"texreg2rgb", 2, K_TEX,   0, 0,           V(1,2), V(1,3) },
    { SM_SIO_TEXDP3TEX, "texdp3tex",  2, K_TEX,   0, 0,           V(1,2), V(1,3) },
    { SM_SIO_TEXM3x2DEPTH,"texm3x2depth",2,K_TEX, 0, 0,           V(1,3), V(1,3) },
    { SM_SIO_TEXDP3,    "texdp3",     2, K_TEX,   0, 0,           V(1,2), V(1,3) },
    { SM_SIO_TEXM3x3,   "texm3x3",    2, K_TEX,   0, 0,           V(1,2), V(1,3) },
    { SM_SIO_TEXDEPTH,  "texdepth",   1, K_TEX,   0, 0,           V(1,4), V(1,4) },
    { SM_SIO_PHASE,     "phase",      0, K_PHASE, 0, 0,           V(1,4), V(1,4) }
};

/* Opcodes that exist only from shader model 2 (for a precise error). */
static int is_sm2_opcode(u32 op)
{
    return (op >= SM_SIO_CALL && op <= SM_SIO_LABEL) || (op >= SM_SIO_POW && op <= SM_SIO_DEFI) ||
           (op >= SM_SIO_DP2ADD && op <= SM_SIO_BREAKP);
}

static const struct dop *find_dop(u32 op)
{
    u32 i;
    for (i = 0; i < NV_ARRAY_SIZE(dops); i++)
        if (dops[i].op == op) return &dops[i];
    return NULL;
}

/* ================================================================ decoding */

struct dparam { u32 tok; };

struct dinst {
    u32 op;            /* opcode */
    u32 tok;           /* instruction token */
    u32 at;            /* token offset of the instruction token */
    u32 np;            /* parameter tokens (1.x: excludes def literals and dcl usage) */
    struct dparam p[4];
    u32 lit[4];        /* def literals */
    u32 usage;         /* dcl usage token */
    const struct dop *info;
};

struct fe {
    const u32 *tok;
    u32 count;
    const struct sh_parse_opts *o;
    struct sh_ir_module *m;
    struct sh_diag *diag;
    u32 stage;         /* SH_STAGE_* */
    u32 ver;           /* V(major, minor) */
    u32 major, minor;

    struct dinst *di;
    u32 ndi, capdi;
    int has_phase;

    /* translation state */
    u32 at;            /* token offset of the instruction being translated */
    int oom;
    float range;       /* ps1 register range */
    u32 max_r, max_t, max_c, max_v;
    u8  t_written[8];  /* ps1.0-1.3: t# holds a value written by an instruction */
    int phase2;        /* ps1.4: past the phase marker (or no marker at all) */
    int arith_seen;    /* ps1: arithmetic seen in the current phase */
    int has_dcl;
    u8  vdcl_usage[16], vdcl_index[16], vdcl_set[16];
    int opos_written;
    s32 pos_tmp;       /* vs with the clip-plane epilogue: oPos writes land here, -1 otherwise */
    s32 psz_tmp;       /* vs with the point size clamp: oPts writes land here once there is one, -1 before */
    int code_seen;     /* an arithmetic or texture instruction was translated */
    /* texm3x2 / texm3x3 sequences */
    u32 mat_rows;      /* pads seen so far in the current sequence */
    u32 mat_first;     /* t register of the first pad */
    u32 mat_size;      /* 2 or 3 */
    s32 mat_tmp;       /* IR temp holding the row dot products */
    /* co-issue: registers of the second instruction read from copies */
    u32 novr;
    struct { u32 type, num; s32 temp; } ovr[4];
    /* sh_parse_opts.debug output selector: the snapshot it shows (-1 none
     * yet) and the instruction the "before the last" snapshot precedes */
    s32 dbg_snap;
    u32 dbg_last;
};

#define ERR(code, ...) sh_diag_set(f->diag, (code), f->at, __VA_ARGS__)

static const char *stage_prefix(const struct fe *f) { return f->stage == SH_STAGE_VERTEX ? "vs" : "ps"; }

static int push_di(struct fe *f, const struct dinst *d)
{
    if (f->ndi == f->capdi) {
        u32 ncap = f->capdi ? f->capdi * 2 : 64;
        struct dinst *n;
        if (ncap > MAX_D3D_INSTS) ncap = MAX_D3D_INSTS;
        if (f->ndi >= ncap) return ERR(SH_ERR_LIMIT, "more than %u instructions", (unsigned)MAX_D3D_INSTS);
        n = (struct dinst *)realloc(f->di, ncap * sizeof *n);
        if (!n) return ERR(SH_ERR_NOMEM, "out of memory");
        f->di = n;
        f->capdi = ncap;
    }
    f->di[f->ndi++] = *d;
    return SH_OK;
}

static u32 param_count_1x(const struct fe *f, const struct dop *op)
{
    if (f->ver == V(1,4) && (op->op == SM_SIO_TEX || op->op == SM_SIO_TEXCOORD)) return 2;
    return op->np;
}

/* Walk the whole stream; validate structure; fill f->di (1.x only). */
static int decode(struct fe *f)
{
    u32 pos = 1;
    for (;;) {
        u32 t, op;
        struct dinst d;
        f->at = pos;
        if (pos >= f->count) return ERR(SH_ERR_TRUNCATED, "token %u: stream ends without END token", pos);
        t = f->tok[pos];
        op = t & SM_SI_OPCODE_MASK;
        if (op == SM_SIO_COMMENT) {
            u32 size = (t & SM_SI_COMMENTSIZE_MASK) >> SM_SI_COMMENTSIZE_SHIFT;
            if (t & SM_PARAM_TOKEN_BIT) return ERR(SH_ERR_PARAM, "token %u: comment token with bit 31 set", pos);
            if (size >= f->count - pos) return ERR(SH_ERR_TRUNCATED, "token %u: comment of %u tokens runs past the end", pos, size);
            pos += 1 + size;
            continue;
        }
        if (t == SM_END_TOKEN) return SH_OK;
        if (t & SM_PARAM_TOKEN_BIT)
            return ERR(SH_ERR_PARAM, "token %u: 0x%08lx is a parameter token where an instruction was expected", pos, (unsigned long)t);

        memset(&d, 0, sizeof d);
        d.op = op;
        d.tok = t;
        d.at = pos;

        if (f->major >= 2) {
            /* generic sm2/sm3 structure: length field counts the following tokens */
            u32 len = (t & SM_SI_INSTLENGTH_MASK) >> SM_SI_INSTLENGTH_SHIFT, k;
            if (op > SM_SIO_BREAKP && op != SM_SIO_PHASE)
                return ERR(SH_ERR_OPCODE, "token %u: unknown opcode 0x%04lx", pos, (unsigned long)op);
            if (len >= f->count - pos) return ERR(SH_ERR_TRUNCATED, "token %u: instruction length %u runs past the end", pos, len);
            for (k = 1; k <= len; k++) {
                int literal = (op == SM_SIO_DEF || op == SM_SIO_DEFI) ? k >= 2 : (op == SM_SIO_DEFB && k == 2);
                if (!literal && !(f->tok[pos + k] & SM_PARAM_TOKEN_BIT))
                    return ERR(SH_ERR_PARAM, "token %u: parameter token %u of %u lacks bit 31", pos + k, k, len);
            }
            if ((op == SM_SIO_DEF || op == SM_SIO_DEFI) && len != 5) return ERR(SH_ERR_PARAM, "token %u: def needs 5 parameter tokens, has %u", pos, len);
            if (op == SM_SIO_DEFB && len != 2) return ERR(SH_ERR_PARAM, "token %u: defb needs 2 parameter tokens, has %u", pos, len);
            if (op == SM_SIO_DCL && len != 2) return ERR(SH_ERR_PARAM, "token %u: dcl needs 2 parameter tokens, has %u", pos, len);
            pos += 1 + len;
            continue;
        }

        /* shader model 1: fixed parameter counts */
        {
            const struct dop *info = find_dop(op);
            u32 np, k, need;
            int avail;
            if (!info) {
                if (is_sm2_opcode(op))
                    return ERR(SH_ERR_OPCODE, "token %u: opcode %lu needs shader model 2 or later (%s_%lu_%lu)",
                               pos, (unsigned long)op, stage_prefix(f), (unsigned long)f->major, (unsigned long)f->minor);
                return ERR(SH_ERR_OPCODE, "token %u: unknown opcode 0x%04lx", pos, (unsigned long)op);
            }
            avail = f->stage == SH_STAGE_VERTEX ? (info->vs_min && f->ver >= info->vs_min && f->ver <= info->vs_max)
                                                : (info->ps_min && f->ver >= info->ps_min && f->ver <= info->ps_max);
            if (!avail)
                return ERR(SH_ERR_OPCODE, "token %u: %s is not available in %s_%lu_%lu", pos, info->name,
                           stage_prefix(f), (unsigned long)f->major, (unsigned long)f->minor);
            if (t & SM_SHADER_INSTRUCTION_PREDICATED)
                return ERR(SH_ERR_RULE, "token %u: predication needs shader model 2", pos);
            if ((t & SM_SI_COISSUE) && f->stage == SH_STAGE_VERTEX)
                return ERR(SH_ERR_RULE, "token %u: co-issue is pixel shader 1.x only", pos);
            if (t & SM_SP_OPCODESPECIFICCONTROL_MASK)
                return ERR(SH_ERR_PARAM, "token %u: opcode-specific control bits 0x%02lx set in a 1.x shader", pos,
                           (unsigned long)((t & SM_SP_OPCODESPECIFICCONTROL_MASK) >> SM_SP_OPCODESPECIFICCONTROL_SHIFT));
            /* The 1.x length field is reserved; it is ignored (some assemblers fill it). */
            np = param_count_1x(f, info);
            need = info->kind == K_DEF ? 5 : info->kind == K_DCL ? 2 : np;
            if (need >= f->count - pos) return ERR(SH_ERR_TRUNCATED, "token %u: %s runs past the end of the stream", pos, info->name);
            d.info = info;
            if (info->kind == K_DEF) {
                d.np = 1;
                d.p[0].tok = f->tok[pos + 1];
                for (k = 0; k < 4; k++) d.lit[k] = f->tok[pos + 2 + k];
            } else if (info->kind == K_DCL) {
                d.np = 1;
                d.usage = f->tok[pos + 1];
                d.p[0].tok = f->tok[pos + 2];
                if (!(d.usage & SM_PARAM_TOKEN_BIT))
                    return ERR(SH_ERR_PARAM, "token %u: dcl usage token lacks bit 31", pos + 1);
            } else {
                d.np = np;
                for (k = 0; k < np; k++) d.p[k].tok = f->tok[pos + 1 + k];
            }
            for (k = 0; k < d.np; k++)
                if (!(d.p[k].tok & SM_PARAM_TOKEN_BIT))
                    return ERR(SH_ERR_PARAM, "token %u: parameter %u of %s lacks bit 31 (0x%08lx)",
                               pos + 1 + k + (info->kind == K_DCL), k, info->name, (unsigned long)d.p[k].tok);
            if (op == SM_SIO_PHASE) {
                if (f->has_phase) return ERR(SH_ERR_RULE, "token %u: second phase instruction", pos);
                f->has_phase = 1;
            }
            {
                int r = push_di(f, &d);
                if (r) return r;
            }
            pos += 1 + need;
        }
    }
}

/* ================================================================ IR helpers */

static struct ir_inst *E(struct fe *f, u32 op)
{
    struct ir_inst *in = ir_emit(f->m, (u16)op);
    if (!in) { f->oom = 1; return NULL; }
    in->origin = f->at;
    return in;
}

static struct ir_inst *Eg(struct fe *f, u32 op)
{
    struct ir_inst *in = E(f, op);
    if (in) in->flags |= IR_INSTF_GENERATED;
    return in;
}

static s32 tmp(struct fe *f)
{
    s32 t = ir_new_temp(f->m);
    if (t < 0) f->oom = 2;
    return t < 0 ? 0 : t;
}

static struct ir_src S(u32 file, s32 index) { return ir_src_reg(file, index); }
static struct ir_src SX(struct ir_src s, u32 x, u32 y, u32 z, u32 w) { return ir_src_swz(s, x, y, z, w); }
static struct ir_src Srep(struct ir_src s, u32 c) { return ir_src_swz(s, c, c, c, c); }
static struct ir_dst D(u32 file, s32 index, u32 mask) { return ir_dst_reg(file, index, mask); }

static void op1(struct fe *f, u32 op, struct ir_dst d, struct ir_src a)
{
    struct ir_inst *in = Eg(f, op);
    if (!in) return;
    in->dst = d; in->src[0] = a;
}
static void op2(struct fe *f, u32 op, struct ir_dst d, struct ir_src a, struct ir_src b)
{
    struct ir_inst *in = Eg(f, op);
    if (!in) return;
    in->dst = d; in->src[0] = a; in->src[1] = b;
}
static void op3(struct fe *f, u32 op, struct ir_dst d, struct ir_src a, struct ir_src b, struct ir_src c)
{
    struct ir_inst *in = Eg(f, op);
    if (!in) return;
    in->dst = d; in->src[0] = a; in->src[1] = b; in->src[2] = c;
}

static u32 tex_target(const struct fe *f, u32 stage)
{
    u32 t = stage < 8 ? f->o->ps1_tex_target[stage] : 0;
    return (t == IR_TEX_NONE || t >= IR_TEX_COUNT) ? IR_TEX_2D : t;
}

static int use_sampler(struct fe *f, u32 s, u32 target)
{
    if (s >= IR_MAX_SAMPLERS) return ERR(SH_ERR_REGISTER, "sampler %u out of range", s);
    if ((f->m->sampler_mask & (1u << s)) && f->m->sampler_target[s] != target)
        return ERR(SH_ERR_RULE, "sampler %u used with two different texture types", s);
    f->m->sampler_mask |= 1u << s;
    f->m->sampler_target[s] = (u8)target;
    return SH_OK;
}

static void emit_tex(struct fe *f, struct ir_dst d, struct ir_src coord, u32 stage, u32 flags)
{
    struct ir_inst *in;
    u32 target = tex_target(f, stage);
    if (use_sampler(f, stage, target)) { f->oom = 3; return; }  /* cannot happen in ps1: one target per stage */
    in = E(f, IR_OP_TEX);
    if (!in) return;
    in->dst = d;
    in->dst.range = 0.0f;   /* sampled values are what the texture format holds; not range clamped */
    in->src[0] = coord;
    in->sampler = (u8)stage;
    in->tex_target = (u8)target;
    in->flags |= (u16)flags;
}

static s32 slot_in(struct fe *f, u32 usage, u32 idx, u32 d3dreg, u32 d3dnum)
{
    s32 s = ir_input_slot(f->m, usage, idx);
    if (s < 0) { f->oom = 2; return 0; }
    f->m->inputs[s].d3d_reg = (u8)d3dreg;
    f->m->inputs[s].d3d_index = (u16)d3dnum;
    return s;
}

static s32 slot_out(struct fe *f, u32 usage, u32 idx, u32 d3dreg, u32 d3dnum)
{
    s32 s = ir_output_slot(f->m, usage, idx);
    if (s < 0) { f->oom = 2; return 0; }
    f->m->outputs[s].d3d_reg = (u8)d3dreg;
    f->m->outputs[s].d3d_index = (u16)d3dnum;
    if (usage == IR_SEM_FOG || usage == IR_SEM_PSIZE || usage == IR_SEM_DEPTH)
        f->m->outputs[s].flags |= IR_IOF_SCALAR;
    return s;
}

/* ps1 texture coordinate input N */
static struct ir_src texcoord_in(struct fe *f, u32 n)
{
    return S(IR_FILE_INPUT, slot_in(f, IR_SEM_TEXCOORD, n, IR_D3D_T, n));
}

/* Current value of ps1.0-1.3 texture register tN: the written temp, or
 * the texture coordinate set N if no instruction has written it yet. */
static struct ir_src tcur(struct fe *f, u32 n)
{
    if (n < 8 && f->t_written[n]) return S(IR_FILE_TEMP, PS_T_BASE + (s32)n);
    return texcoord_in(f, n);
}

/* ================================================================ parameters */

static void decode_swz(u32 tok, u8 swz[4])
{
    u32 s = (tok & SM_SP_SWIZZLE_MASK) >> SM_SP_SWIZZLE_SHIFT;
    swz[0] = (u8)(s & 3); swz[1] = (u8)((s >> 2) & 3); swz[2] = (u8)((s >> 4) & 3); swz[3] = (u8)((s >> 6) & 3);
}

static const char *regtype_name(u32 type, u32 stage)
{
    switch (type) {
    case SM_SPR_TEMP: return "r";
    case SM_SPR_INPUT: return "v";
    case SM_SPR_CONST: return "c";
    case SM_SPR_ADDR: return stage == SH_STAGE_VERTEX ? "a" : "t";
    case SM_SPR_RASTOUT: return "rastout";
    case SM_SPR_ATTROUT: return "oD";
    case SM_SPR_TEXCRDOUT: return "oT";
    default: return "?";
    }
}

/* source roles */
#define ROLE_ARITH    0   /* normal arithmetic operand */
#define ROLE_TEXSRC   1   /* ps1.0-1.3 texture-op source register tN */
#define ROLE_TEX14    2   /* ps1.4 texld/texcrd coordinate source: t# or (phase 2) r#, _dz/_dw allowed */
#define ROLE_KILL14   3   /* ps1.4 texkill operand (dst-format token): t# or r# */

#define PROJ_NONE 0
#define PROJ_DZ   1
#define PROJ_DW   2

/* Convert a D3D source parameter to an IR source. *proj receives a ps1.4
 * _dz/_dw request (only legal for ROLE_TEX14). */
static int src_param(struct fe *f, u32 tok, u32 role, struct ir_src *out, u32 *proj)
{
    u32 type = SM_REGTYPE(tok), num = tok & SM_SP_REGNUM_MASK;
    u32 mod = (tok & SM_SP_SRCMOD_MASK);
    u32 k;
    int rel = (tok & SM_VS_ADDRESSMODE_MASK) != 0;
    struct ir_src s;
    if (proj) *proj = PROJ_NONE;

    /* co-issue override: read a copy made before the first half */
    for (k = 0; k < f->novr; k++) {
        if (f->ovr[k].type == type && f->ovr[k].num == num && role == ROLE_ARITH) {
            s = S(IR_FILE_TEMP, f->ovr[k].temp);
            goto have_reg;
        }
    }

    if (f->stage == SH_STAGE_VERTEX) {
        switch (type) {
        case SM_SPR_TEMP:
            if (num >= f->max_r) return ERR(SH_ERR_REGISTER, "token %u: r%u out of range (r0-r%u)", f->at, num, f->max_r - 1);
            s = S(IR_FILE_TEMP, (s32)num);
            break;
        case SM_SPR_INPUT:
            if (num >= f->max_v) return ERR(SH_ERR_REGISTER, "token %u: v%u out of range (v0-v%u)", f->at, num, f->max_v - 1);
            if (f->has_dcl && !f->vdcl_set[num]) return ERR(SH_ERR_RULE, "token %u: v%u read but not declared with dcl", f->at, num);
            if (f->vdcl_set[num]) s = S(IR_FILE_INPUT, slot_in(f, f->vdcl_usage[num], f->vdcl_index[num], IR_D3D_V, num));
            else s = S(IR_FILE_INPUT, slot_in(f, IR_SEM_GENERIC, num, IR_D3D_V, num));
            break;
        case SM_SPR_CONST:
            if (!rel && num >= f->max_c) return ERR(SH_ERR_REGISTER, "token %u: c%u out of range (c0-c%u)", f->at, num, f->max_c - 1);
            s = S(IR_FILE_CONST, (s32)num);
            break;
        default:
            return ERR(SH_ERR_REGISTER, "token %u: register type %u (%s) cannot be a vs_1_x source", f->at, type, regtype_name(type, f->stage));
        }
        if (rel) {
            if (type != SM_SPR_CONST) return ERR(SH_ERR_REGISTER, "token %u: relative addressing of %s%u (only c# in vs_1_x)", f->at, regtype_name(type, f->stage), num);
            s.rel.file = IR_FILE_ADDR;
            s.rel.index = 0;
            s.rel.comp = IR_SWZ_X;    /* vs_1_x: implied a0.x, no address token */
        }
    } else {
        if (rel) return ERR(SH_ERR_REGISTER, "token %u: relative addressing in a pixel shader 1.x", f->at);
        switch (type) {
        case SM_SPR_TEMP:
            if (num >= f->max_r) return ERR(SH_ERR_REGISTER, "token %u: r%u out of range (r0-r%u)", f->at, num, f->max_r - 1);
            if (role == ROLE_TEX14 && !f->phase2) return ERR(SH_ERR_RULE, "token %u: r%u as texture coordinate source in phase 1", f->at, num);
            if (role == ROLE_TEXSRC) return ERR(SH_ERR_REGISTER, "token %u: texture instruction source must be t#", f->at);
            s = S(IR_FILE_TEMP, (s32)num);
            break;
        case SM_SPR_INPUT:
            if (num >= f->max_v) return ERR(SH_ERR_REGISTER, "token %u: v%u out of range (v0-v1)", f->at, num);
            if (role != ROLE_ARITH) return ERR(SH_ERR_REGISTER, "token %u: v%u cannot be a texture instruction operand", f->at, num);
            if (f->ver == V(1,4) && !f->phase2) return ERR(SH_ERR_RULE, "token %u: v%u is not available in phase 1 of ps_1_4", f->at, num);
            s = S(IR_FILE_INPUT, slot_in(f, IR_SEM_COLOR, num, IR_D3D_V, num));
            break;
        case SM_SPR_CONST:
            if (num >= f->max_c) return ERR(SH_ERR_REGISTER, "token %u: c%u out of range (c0-c%u)", f->at, num, f->max_c - 1);
            if (role != ROLE_ARITH) return ERR(SH_ERR_REGISTER, "token %u: c%u cannot be a texture instruction source", f->at, num);
            s = S(IR_FILE_CONST, (s32)num);
            break;
        case SM_SPR_TEXTURE:
            if (num >= f->max_t) return ERR(SH_ERR_REGISTER, "token %u: t%u out of range (t0-t%u)", f->at, num, f->max_t - 1);
            if (f->ver == V(1,4)) {
                if (role == ROLE_ARITH) return ERR(SH_ERR_REGISTER, "token %u: t%u can only be read by texld/texcrd/texkill in ps_1_4", f->at, num);
                s = texcoord_in(f, num);
            } else {
                s = tcur(f, num);
            }
            break;
        default:
            return ERR(SH_ERR_REGISTER, "token %u: register type %u cannot be a ps_1_x source", f->at, type);
        }
    }
have_reg:
    if (role == ROLE_KILL14) {
        /* texkill takes a destination-format token: no swizzle, no modifiers */
        *out = s;
        return SH_OK;
    }
    decode_swz(tok, s.swz);

    switch (mod) {
    case SM_SPSM_NONE: break;
    case SM_SPSM_NEG: s.neg = 1; break;
    case SM_SPSM_BIAS: case SM_SPSM_BIASNEG: case SM_SPSM_SIGN: case SM_SPSM_SIGNNEG: case SM_SPSM_COMP:
        if (f->stage == SH_STAGE_VERTEX) return ERR(SH_ERR_MODIFIER, "token %u: source modifier %lu not allowed in vs_1_x", f->at, (unsigned long)(mod >> 24));
        s.mod = (u8)(mod == SM_SPSM_COMP ? IR_SMOD_COMP : (mod == SM_SPSM_BIAS || mod == SM_SPSM_BIASNEG) ? IR_SMOD_BIAS : IR_SMOD_BX2);
        s.neg = (u8)(mod == SM_SPSM_BIASNEG || mod == SM_SPSM_SIGNNEG);
        break;
    case SM_SPSM_X2: case SM_SPSM_X2NEG:
        if (f->ver != V(1,4)) return ERR(SH_ERR_MODIFIER, "token %u: _x2 source modifier needs ps_1_4", f->at);
        s.mod = IR_SMOD_X2;
        s.neg = (u8)(mod == SM_SPSM_X2NEG);
        break;
    case SM_SPSM_DZ: case SM_SPSM_DW:
        if (role != ROLE_TEX14) return ERR(SH_ERR_MODIFIER, "token %u: _dz/_dw only on texld/texcrd sources in ps_1_4", f->at);
        *proj = mod == SM_SPSM_DZ ? PROJ_DZ : PROJ_DW;
        break;
    case SM_SPSM_ABS: case SM_SPSM_ABSNEG: case SM_SPSM_NOT:
        return ERR(SH_ERR_MODIFIER, "token %u: source modifier %lu needs shader model 2/3", f->at, (unsigned long)(mod >> 24));
    default:
        return ERR(SH_ERR_MODIFIER, "token %u: invalid source modifier %lu", f->at, (unsigned long)(mod >> 24));
    }
    if (role == ROLE_TEXSRC && s.mod == IR_SMOD_X2) return ERR(SH_ERR_MODIFIER, "token %u: modifier not allowed here", f->at);
    *out = s;
    return SH_OK;
}

/* destination kinds after conversion */
#define DK_TEMP   0
#define DK_TREG   1   /* ps1.0-1.3 t# */
#define DK_ADDR   2
#define DK_OUT    3

struct dstinfo { u32 kind; u32 num; };

static int shift_of(struct fe *f, u32 tok, s8 *shift)
{
    u32 n = (tok & SM_SP_DSTSHIFT_MASK) >> SM_SP_DSTSHIFT_SHIFT;
    s32 v = n >= 8 ? (s32)n - 16 : (s32)n;
    *shift = 0;
    if (v == 0) return SH_OK;
    if (f->stage == SH_STAGE_VERTEX) return ERR(SH_ERR_MODIFIER, "token %u: result shift in a vertex shader", f->at);
    if (v < -3 || v > 3) return ERR(SH_ERR_MODIFIER, "token %u: invalid result shift %ld", f->at, (long)v);
    if (f->ver != V(1,4) && (v == 3 || v < -1)) return ERR(SH_ERR_MODIFIER, "token %u: _x8/_d4/_d8 need ps_1_4", f->at);
    *shift = (s8)v;
    return SH_OK;
}

/* Convert a D3D destination parameter. allow_mods: shift/sat allowed. */
static int dst_param(struct fe *f, u32 tok, int allow_mods, struct ir_dst *out, struct dstinfo *di)
{
    u32 type = SM_REGTYPE(tok), num = tok & SM_SP_REGNUM_MASK;
    u32 mask = (tok & SM_SP_WRITEMASK_ALL) >> 16;
    u32 dmod = tok & SM_SP_DSTMOD_MASK;
    struct ir_dst d;
    s8 shift;
    int r;

    if (tok & SM_VS_ADDRESSMODE_MASK) return ERR(SH_ERR_REGISTER, "token %u: relative destination needs shader model 3", f->at);
    if (!mask) return ERR(SH_ERR_PARAM, "token %u: empty write mask", f->at);
    r = shift_of(f, tok, &shift);
    if (r) return r;
    if (dmod & ~(u32)SM_SPDM_SATURATE) return ERR(SH_ERR_MODIFIER, "token %u: destination modifier 0x%lx needs shader model 2", f->at, (unsigned long)(dmod >> 20));
    if (dmod && f->stage == SH_STAGE_VERTEX) return ERR(SH_ERR_MODIFIER, "token %u: _sat is not available in vs_1_x", f->at);
    if (!allow_mods && (dmod || shift)) return ERR(SH_ERR_MODIFIER, "token %u: modifiers not allowed on this instruction", f->at);

    memset(&d, 0, sizeof d);
    d.mask = (u8)mask;
    d.sat = (u8)(dmod != 0);
    d.shift = shift;
    di->num = num;

    if (f->stage == SH_STAGE_VERTEX) {
        switch (type) {
        case SM_SPR_TEMP:
            if (num >= f->max_r) return ERR(SH_ERR_REGISTER, "token %u: r%u out of range (r0-r%u)", f->at, num, f->max_r - 1);
            d.file = IR_FILE_TEMP; d.index = (s32)num; di->kind = DK_TEMP;
            break;
        case SM_SPR_ADDR:
            if (num != 0) return ERR(SH_ERR_REGISTER, "token %u: a%u does not exist (a0 only)", f->at, num);
            if (mask != IR_MASK_X) return ERR(SH_ERR_RULE, "token %u: vs_1_x writes a0.x only", f->at);
            d.file = IR_FILE_ADDR; d.index = 0; di->kind = DK_ADDR;
            break;
        case SM_SPR_RASTOUT:
            if (num > SM_SRO_POINT_SIZE) return ERR(SH_ERR_REGISTER, "token %u: rasterizer output %u out of range", f->at, num);
            d.file = IR_FILE_OUTPUT; di->kind = DK_OUT;
            if (num == SM_SRO_POSITION) {
                f->opos_written = 1;
                if (f->pos_tmp >= 0) { d.file = IR_FILE_TEMP; d.index = f->pos_tmp; }   /* copied to oPos by epilogue_clip */
                else d.index = slot_out(f, IR_SEM_POSITION, 0, IR_D3D_OPOS, 0);
            }
            else if (num == SM_SRO_FOG) d.index = slot_out(f, IR_SEM_FOG, 0, IR_D3D_OFOG, 0);
            else if (f->o->vs_psize_clamp) {    /* clamped into oPts by epilogue_psize */
                if (f->psz_tmp < 0) f->psz_tmp = tmp(f);
                d.file = IR_FILE_TEMP; d.index = f->psz_tmp;
            }
            else d.index = slot_out(f, IR_SEM_PSIZE, 0, IR_D3D_OPTS, 0);
            break;
        case SM_SPR_ATTROUT:
            if (num > 1) return ERR(SH_ERR_REGISTER, "token %u: oD%u out of range (oD0-oD1)", f->at, num);
            d.file = IR_FILE_OUTPUT; di->kind = DK_OUT;
            d.index = slot_out(f, IR_SEM_COLOR, num, IR_D3D_OD, num);
            d.sat = 1;    /* vs colour outputs are clamped to [0,1] */
            break;
        case SM_SPR_TEXCRDOUT:
            if (num > 7) return ERR(SH_ERR_REGISTER, "token %u: oT%u out of range (oT0-oT7)", f->at, num);
            d.file = IR_FILE_OUTPUT; di->kind = DK_OUT;
            d.index = slot_out(f, IR_SEM_TEXCOORD, num, IR_D3D_OT, num);
            break;
        default:
            return ERR(SH_ERR_REGISTER, "token %u: register type %u cannot be a vs_1_x destination", f->at, type);
        }
    } else {
        switch (type) {
        case SM_SPR_TEMP:
            if (num >= f->max_r) return ERR(SH_ERR_REGISTER, "token %u: r%u out of range (r0-r%u)", f->at, num, f->max_r - 1);
            d.file = IR_FILE_TEMP; d.index = (s32)num; di->kind = DK_TEMP;
            break;
        case SM_SPR_TEXTURE:
            if (num >= f->max_t) return ERR(SH_ERR_REGISTER, "token %u: t%u out of range (t0-t%u)", f->at, num, f->max_t - 1);
            if (f->ver == V(1,4)) return ERR(SH_ERR_REGISTER, "token %u: t%u is read-only in ps_1_4", f->at, num);
            d.file = IR_FILE_TEMP; d.index = PS_T_BASE + (s32)num; di->kind = DK_TREG;
            break;
        default:
            return ERR(SH_ERR_REGISTER, "token %u: register type %u cannot be a ps_1_x destination", f->at, type);
        }
        d.range = f->range;
    }
    *out = d;
    return SH_OK;
}

/* Called right before the instruction writing ps1 t# is emitted: the first
 * partial write fills the other components from the texture coordinate so
 * that later reads see "the register" (texcoord until overwritten). */
static void t_write(struct fe *f, const struct dstinfo *di, u32 mask)
{
    if (di->kind != DK_TREG || di->num >= 8 || f->t_written[di->num]) return;
    if (mask != IR_MASK_XYZW)
        op1(f, IR_OP_MOV, D(IR_FILE_TEMP, PS_T_BASE + (s32)di->num, IR_MASK_XYZW & ~mask), texcoord_in(f, di->num));
    f->t_written[di->num] = 1;
}

/* ================================================================ vertex / arithmetic */

static int tr_def(struct fe *f, const struct dinst *d)
{
    u32 type = SM_REGTYPE(d->p[0].tok), num = d->p[0].tok & SM_SP_REGNUM_MASK, k;
    struct sh_ir_module *m = f->m;
    float v[4];
    if (type != SM_SPR_CONST) return ERR(SH_ERR_REGISTER, "token %u: def destination must be c#", f->at);
    if (num >= f->max_c) return ERR(SH_ERR_REGISTER, "token %u: def c%u out of range (c0-c%u)", f->at, num, f->max_c - 1);
    if (d->p[0].tok & (SM_SP_DSTMOD_MASK | SM_SP_DSTSHIFT_MASK | SM_VS_ADDRESSMODE_MASK))
        return ERR(SH_ERR_MODIFIER, "token %u: def destination has modifiers", f->at);
    for (k = 0; k < 4; k++) {
        memcpy(&v[k], &d->lit[k], 4);
        if (m->const_clamp > 0.0f) {   /* ps1.x: constants live in [-1, 1] */
            if (v[k] > m->const_clamp) v[k] = m->const_clamp;
            if (v[k] < -m->const_clamp) v[k] = -m->const_clamp;
        }
    }
    for (k = 0; k < m->nfdef; k++) if (m->fdefs[k].index == num) break;
    if (k == m->nfdef) {
        if (m->nfdef >= IR_MAX_DEFS) return ERR(SH_ERR_LIMIT, "too many def instructions");
        m->nfdef++;
    }
    m->fdefs[k].index = num;
    memcpy(m->fdefs[k].v, v, sizeof v);
    return SH_OK;
}

static int tr_dcl(struct fe *f, const struct dinst *d)
{
    u32 type = SM_REGTYPE(d->p[0].tok), num = d->p[0].tok & SM_SP_REGNUM_MASK;
    u32 usage = (d->usage & SM_SP_DCL_USAGE_MASK) >> SM_SP_DCL_USAGE_SHIFT;
    u32 uidx = (d->usage & SM_SP_DCL_USAGEINDEX_MASK) >> SM_SP_DCL_USAGEINDEX_SHIFT;
    u32 k;
    if (type != SM_SPR_INPUT) return ERR(SH_ERR_REGISTER, "token %u: vs_1_x dcl declares v# only", f->at);
    if (f->code_seen) return ERR(SH_ERR_RULE, "token %u: dcl after the first instruction", f->at);
    if (num >= f->max_v) return ERR(SH_ERR_REGISTER, "token %u: dcl v%u out of range", f->at, num);
    if (usage > SM_DECLUSAGE_SAMPLE) return ERR(SH_ERR_PARAM, "token %u: dcl usage %u invalid", f->at, usage);
    if (f->vdcl_set[num]) return ERR(SH_ERR_RULE, "token %u: v%u declared twice", f->at, num);
    for (k = 0; k < 16; k++)
        if (f->vdcl_set[k] && f->vdcl_usage[k] == usage && f->vdcl_index[k] == uidx)
            return ERR(SH_ERR_RULE, "token %u: usage %s%u declared twice", f->at, ir_semantic_name(usage), uidx);
    f->vdcl_set[num] = 1;
    f->vdcl_usage[num] = (u8)usage;
    f->vdcl_index[num] = (u8)uidx;
    f->has_dcl = 1;
    return SH_OK;
}

/* Is the D3D register (type, num) the same storage as IR dst? */
static int same_reg(const struct ir_src *s, const struct ir_dst *d)
{
    return s->file == d->file && s->index == d->index && s->rel.file == IR_FILE_NONE;
}

/* m4x4 / m4x3 / m3x4 / m3x3 / m3x2: one DP per row, rows are consecutive registers. */
static int tr_matrix(struct fe *f, const struct dinst *d, u32 rows, u32 dpop)
{
    struct ir_dst dst, w;
    struct dstinfo di;
    struct ir_src a, rowsrc[4];
    u32 k, mask;
    int r, alias = 0;
    s32 t = 0;
    r = dst_param(f, d->p[0].tok, 1, &dst, &di); if (r) return r;
    r = src_param(f, d->p[1].tok, ROLE_ARITH, &a, NULL); if (r) return r;
    for (k = 0; k < rows; k++) {
        u32 tok = d->p[2].tok, num = tok & SM_SP_REGNUM_MASK;
        if (num + k > SM_SP_REGNUM_MASK) return ERR(SH_ERR_REGISTER, "token %u: matrix rows out of range", f->at);
        tok = (tok & ~(u32)SM_SP_REGNUM_MASK) | (num + k);
        r = src_param(f, tok, ROLE_ARITH, &rowsrc[k], NULL); if (r) return r;
        if (same_reg(&rowsrc[k], &dst)) alias = 1;
    }
    if (same_reg(&a, &dst)) alias = 1;
    mask = dst.mask & ((1u << rows) - 1u);
    if (!mask) return ERR(SH_ERR_RULE, "token %u: write mask selects no matrix row", f->at);
    if (alias) t = tmp(f);
    for (k = 0; k < rows; k++) {
        struct ir_inst *in;
        if (!(mask & (1u << k))) continue;
        in = E(f, dpop);
        if (!in) return SH_OK;
        if (alias) { in->dst = D(IR_FILE_TEMP, t, 1u << k); in->flags |= IR_INSTF_GENERATED; }
        else { in->dst = dst; in->dst.mask = (u8)(1u << k); }
        in->src[0] = a;
        in->src[1] = rowsrc[k];
    }
    if (alias) {
        w = dst; w.mask = (u8)mask;
        op1(f, IR_OP_MOV, w, S(IR_FILE_TEMP, t));
    }
    return SH_OK;
}

static int tr_arith(struct fe *f, const struct dinst *d)
{
    struct ir_dst dst;
    struct dstinfo di;
    struct ir_src s[3];
    struct ir_inst *in;
    u32 k, nsrc = d->np - 1, op = 0;
    int r;

    switch (d->op) {
    case SM_SIO_M4x4: return tr_matrix(f, d, 4, IR_OP_DP4);
    case SM_SIO_M4x3: return tr_matrix(f, d, 3, IR_OP_DP4);
    case SM_SIO_M3x4: return tr_matrix(f, d, 4, IR_OP_DP3);
    case SM_SIO_M3x3: return tr_matrix(f, d, 3, IR_OP_DP3);
    case SM_SIO_M3x2: return tr_matrix(f, d, 2, IR_OP_DP3);
    default: break;
    }

    for (k = 0; k < nsrc; k++) {
        r = src_param(f, d->p[1 + k].tok, ROLE_ARITH, &s[k], NULL);
        if (r) return r;
    }
    r = dst_param(f, d->p[0].tok, 1, &dst, &di);
    if (r) return r;

    switch (d->op) {
    case SM_SIO_MOV: op = di.kind == DK_ADDR ? IR_OP_MOVA : IR_OP_MOV; break;
    case SM_SIO_ADD: op = IR_OP_ADD; break;
    case SM_SIO_SUB: op = IR_OP_ADD; s[1].neg = (u8)!s[1].neg; break;
    case SM_SIO_MAD: op = IR_OP_MAD; break;
    case SM_SIO_MUL: op = IR_OP_MUL; break;
    case SM_SIO_DP3: op = IR_OP_DP3; break;
    case SM_SIO_DP4: op = IR_OP_DP4; break;
    case SM_SIO_MIN: op = IR_OP_MIN; break;
    case SM_SIO_MAX: op = IR_OP_MAX; break;
    case SM_SIO_SLT: op = IR_OP_SLT; break;
    case SM_SIO_SGE: op = IR_OP_SGE; break;
    case SM_SIO_FRC: op = IR_OP_FRC; break;
    case SM_SIO_LIT: op = IR_OP_LIT; break;
    case SM_SIO_DST: op = IR_OP_DST; break;
    case SM_SIO_LRP: op = IR_OP_LRP; break;
    case SM_SIO_CMP: op = IR_OP_CMP; break;
    case SM_SIO_CND:
        op = IR_OP_CND;
        /* ps 1.0-1.3: the selector is one scalar (r0.a); replicate the
         * component the token names, as Wine does (shader_glsl_cnd uses
         * component 0 of the swizzled src0). ps 1.4 compares per component. */
        if (f->ver < V(1,4)) s[0] = Srep(s[0], 0);
        break;
    case SM_SIO_RCP: case SM_SIO_RSQ: case SM_SIO_EXP: case SM_SIO_LOG: case SM_SIO_EXPP: case SM_SIO_LOGP:
        /* scalar ops read the component in the last swizzle position
         * (Wine shader_glsl_scalar_op / shader_glsl_expp use WRITEMASK_3
         * for sm < 4); the IR scalar ops read position x, so replicate. */
        s[0] = Srep(s[0], 3);
        op = d->op == SM_SIO_RCP ? IR_OP_RCP : d->op == SM_SIO_RSQ ? IR_OP_RSQ :
             d->op == SM_SIO_EXP ? IR_OP_EX2 : d->op == SM_SIO_LOG ? IR_OP_LG2 :
             d->op == SM_SIO_EXPP ? IR_OP_EXPP : IR_OP_LOGP;
        break;
    case SM_SIO_BEM: {
        /* bem dst.rg, src0, src1 (ps_1_4 phase 1): stage = dst register number
         *   dst.r = src0.r + M00*src1.r + M10*src1.g
         *   dst.g = src0.g + M01*src1.r + M11*src1.g */
        s32 q;
        struct ir_src mat;
        if (di.kind != DK_TEMP || dst.mask != (IR_MASK_X | IR_MASK_Y))
            return ERR(SH_ERR_RULE, "token %u: bem writes r#.rg only", f->at);
        if (f->phase2) return ERR(SH_ERR_RULE, "token %u: bem is only allowed in phase 1 (before the phase instruction)", f->at);
        if (di.num >= IR_MAX_STAGES) return ERR(SH_ERR_REGISTER, "token %u: bem stage out of range", f->at);
        mat = S(IR_FILE_BUMPENV, (s32)(2 * di.num));
        q = tmp(f);
        op3(f, IR_OP_MAD, D(IR_FILE_TEMP, q, 3), Srep(s[1], 0), SX(mat, 0, 1, 0, 1), s[0]);
        in = E(f, IR_OP_MAD);
        if (!in) return SH_OK;
        in->dst = dst;
        in->src[0] = Srep(s[1], 1);
        in->src[1] = SX(mat, 2, 3, 2, 3);
        in->src[2] = S(IR_FILE_TEMP, q);
        return SH_OK;
    }
    default:
        return ERR(SH_ERR_OPCODE, "token %u: opcode %lu not handled", f->at, (unsigned long)d->op);
    }

    if (op == IR_OP_MOVA) {
        in = E(f, IR_OP_MOVA);
        if (!in) return SH_OK;
        in->dst = dst;
        in->src[0] = s[0];
        in->round = IR_ROUND_FLOOR;   /* vs_1_x mov a0.x floors (Wine shader_glsl_mov) */
        return SH_OK;
    }
    t_write(f, &di, dst.mask);
    in = E(f, op);
    if (!in) return SH_OK;
    in->dst = dst;
    for (k = 0; k < nsrc && k < IR_MAX_SRC; k++) in->src[k] = s[k];
    return SH_OK;
}

/* ================================================================ ps 1.x texture ops */

static int tex_rule(struct fe *f)
{
    if (f->arith_seen) {
        if (f->ver == V(1,4)) return ERR(SH_ERR_RULE, "token %u: texture instruction after arithmetic in the same phase", f->at);
        return ERR(SH_ERR_RULE, "token %u: texture instruction after an arithmetic instruction", f->at);
    }
    return SH_OK;
}

/* dst register tN of a 1.0-1.3 texture op */
static int tex_dst(struct fe *f, const struct dinst *d, struct ir_dst *dst, struct dstinfo *di)
{
    u32 type = SM_REGTYPE(d->p[0].tok);
    int r;
    if (type != SM_SPR_TEXTURE) return ERR(SH_ERR_REGISTER, "token %u: %s destination must be t#", f->at, d->info->name);
    r = dst_param(f, d->p[0].tok, 0, dst, di);
    if (r) return r;
    if (dst->mask != IR_MASK_XYZW) return ERR(SH_ERR_RULE, "token %u: %s writes all components", f->at, d->info->name);
    return SH_OK;
}

static int tex_src(struct fe *f, const struct dinst *d, u32 p, u32 dstnum, struct ir_src *s)
{
    u32 type = SM_REGTYPE(d->p[p].tok), num = d->p[p].tok & SM_SP_REGNUM_MASK;
    if (type != SM_SPR_TEXTURE) return ERR(SH_ERR_REGISTER, "token %u: %s source must be t#", f->at, d->info->name);
    if (num >= dstnum) return ERR(SH_ERR_RULE, "token %u: %s source t%u must be lower than destination t%u", f->at, d->info->name, num, dstnum);
    return src_param(f, d->p[p].tok, ROLE_TEXSRC, s, NULL);
}

/* reflection R = 2 * N * (N.E) / (N.N) - E, sample stage */
static void emit_reflect_tex(struct fe *f, struct ir_dst dst, s32 n, struct ir_src e, u32 stage)
{
    s32 a = tmp(f), rr = tmp(f);
    struct ir_src ns = S(IR_FILE_TEMP, n);
    op2(f, IR_OP_DP3, D(IR_FILE_TEMP, a, IR_MASK_X), ns, e);
    op2(f, IR_OP_DP3, D(IR_FILE_TEMP, a, IR_MASK_Y), ns, ns);
    op1(f, IR_OP_RCP, D(IR_FILE_TEMP, a, IR_MASK_Y), Srep(S(IR_FILE_TEMP, a), 1));
    op2(f, IR_OP_MUL, D(IR_FILE_TEMP, a, IR_MASK_X), S(IR_FILE_TEMP, a), Srep(S(IR_FILE_TEMP, a), 1));
    op2(f, IR_OP_ADD, D(IR_FILE_TEMP, a, IR_MASK_X), S(IR_FILE_TEMP, a), S(IR_FILE_TEMP, a));
    op3(f, IR_OP_MAD, D(IR_FILE_TEMP, rr, IR_MASK_XYZ), ns, Srep(S(IR_FILE_TEMP, a), 0), ir_src_neg(e));
    emit_tex(f, dst, S(IR_FILE_TEMP, rr), stage, 0);
}

/* depth = (w == 0) ? 1 : z / w, saturated, to the depth output (and dst) */
static void emit_depth(struct fe *f, struct ir_src z, struct ir_src w, int ps14, struct ir_dst *also)
{
    s32 q = tmp(f);
    s32 o = slot_out(f, IR_SEM_DEPTH, 0, IR_D3D_ODEPTH, 0);
    struct ir_src qs = S(IR_FILE_TEMP, q), wa = w;
    if (ps14) {
        /* texdepth: Wine's tests (glsl_shader.c shader_glsl_texdepth comment)
         * show r5.g is clamped to 1.0 before the divide. */
        op2(f, IR_OP_MIN, D(IR_FILE_TEMP, q, IR_MASK_Y), w, ir_src_imm(1, 1, 1, 1));
        w = Srep(qs, 1);
    }
    op1(f, IR_OP_RCP, D(IR_FILE_TEMP, q, IR_MASK_Z), w);
    op2(f, IR_OP_MUL, D(IR_FILE_TEMP, q, IR_MASK_X), z, Srep(qs, 2));
    wa.abs = 1; wa.neg = 1; wa.mod = IR_SMOD_NONE;   /* -|w| >= 0 iff w == 0 */
    op3(f, IR_OP_CMP, D(IR_FILE_TEMP, q, IR_MASK_X), wa, ir_src_imm(1, 1, 1, 1), Srep(qs, 0));
    {
        struct ir_dst od = D(IR_FILE_OUTPUT, o, IR_MASK_X);
        od.sat = 1;
        op1(f, IR_OP_MOV, od, Srep(qs, 0));
    }
    if (also) op1(f, IR_OP_MOV, *also, Srep(qs, 0));
}

static int mat_check(struct fe *f, const struct dinst *d, u32 size, u32 dstnum, int is_pad)
{
    if (is_pad) {
        if (f->mat_rows && (f->mat_size != size || dstnum != f->mat_first + f->mat_rows))
            return ERR(SH_ERR_RULE, "token %u: %s does not continue the texm3x%u sequence", f->at, d->info->name, f->mat_size);
        if (f->mat_rows >= size - 1) return ERR(SH_ERR_RULE, "token %u: too many texm3x%upad instructions", f->at, size);
        if (!f->mat_rows) { f->mat_first = dstnum; f->mat_size = size; f->mat_tmp = tmp(f); }
        f->mat_rows++;
        return SH_OK;
    }
    if (f->mat_size != size || f->mat_rows != size - 1 || dstnum != f->mat_first + f->mat_rows)
        return ERR(SH_ERR_RULE, "token %u: %s without the matching texm3x%upad instructions before it", f->at, d->info->name, size);
    return SH_OK;
}

static int tr_tex13(struct fe *f, const struct dinst *d)
{
    struct ir_dst dst;
    struct dstinfo di;
    struct ir_src s, base;
    u32 n;
    int r;

    r = tex_rule(f); if (r) return r;
    n = d->p[0].tok & SM_SP_REGNUM_MASK;

    /* pads must be followed by the rest of their sequence */
    if (f->mat_rows && d->op != SM_SIO_TEXM3x2PAD && d->op != SM_SIO_TEXM3x2TEX && d->op != SM_SIO_TEXM3x2DEPTH &&
        d->op != SM_SIO_TEXM3x3PAD && d->op != SM_SIO_TEXM3x3TEX && d->op != SM_SIO_TEXM3x3SPEC &&
        d->op != SM_SIO_TEXM3x3VSPEC && d->op != SM_SIO_TEXM3x3)
        return ERR(SH_ERR_RULE, "token %u: %s inside an unfinished texm3x%u sequence", f->at, d->info->name, f->mat_size);

    if (d->op == SM_SIO_TEXKILL) {
        /* texkill tN: kill if any of x, y, z of texture coordinate set N is
         * negative (SDK: "operates on the texture coordinate data"; x, y, z
         * only per Wine shader_glsl_texkill). */
        u32 type = SM_REGTYPE(d->p[0].tok);
        struct ir_inst *in;
        if (type != SM_SPR_TEXTURE) return ERR(SH_ERR_REGISTER, "token %u: texkill operand must be t#", f->at);
        if (n >= f->max_t) return ERR(SH_ERR_REGISTER, "token %u: t%u out of range", f->at, n);
        if (d->p[0].tok & (SM_SP_DSTMOD_MASK | SM_SP_DSTSHIFT_MASK)) return ERR(SH_ERR_MODIFIER, "token %u: texkill takes no modifiers", f->at);
        in = E(f, IR_OP_KIL);
        if (in) in->src[0] = SX(texcoord_in(f, n), 0, 1, 2, 2);
        return SH_OK;
    }

    r = tex_dst(f, d, &dst, &di);
    if (r) return r;
    if (n >= IR_MAX_STAGES) return ERR(SH_ERR_REGISTER, "token %u: stage out of range", f->at);
    /* every 1.0-1.3 texture op uses the texture coordinate data of its own
     * stage ("TextureCoordinates(stage m)" in the SDK formulas) */
    if (d->op != SM_SIO_TEXREG2AR && d->op != SM_SIO_TEXREG2GB && d->op != SM_SIO_TEXREG2RGB)
        base = texcoord_in(f, n);      /* texreg2* do not read their own coordinates */
    else
        base = ir_src_imm(0, 0, 0, 0);

    switch (d->op) {
    case SM_SIO_TEX: {
        u32 flags = 0;
        if ((f->o->ps1_projected & (1u << n)) && tex_target(f, n) != IR_TEX_CUBE) flags = IR_INSTF_TEX_PROJ;
        t_write(f, &di, IR_MASK_XYZW);
        emit_tex(f, dst, base, n, flags);
        return SH_OK;
    }
    case SM_SIO_TEXCOORD:
        /* tN = saturate(texcoord N).xyz, w = 1 ("UVW1", DX8 SDK); Wine
         * clamps the interpolated w instead. */
        t_write(f, &di, IR_MASK_XYZW);
        {
            struct ir_dst a = dst, b = dst;
            struct ir_inst *in = E(f, IR_OP_MOV);
            if (!in) return SH_OK;
            a.mask = IR_MASK_XYZ; a.sat = 1;
            in->dst = a; in->src[0] = base;
            b.mask = IR_MASK_W;
            op1(f, IR_OP_MOV, b, ir_src_imm(1, 1, 1, 1));
        }
        return SH_OK;
    default:
        break;
    }

    r = tex_src(f, d, 1, n, &s);
    if (r) return r;

    switch (d->op) {
    case SM_SIO_TEXBEM: case SM_SIO_TEXBEML: {
        /* u' = u + M00*s.r + M10*s.g ; v' = v + M01*s.r + M11*s.g  (texture
         * coordinates of stage n; Wine shader_glsl_texbem). With a projected
         * stage only the coordinate is divided (Wine, same function). */
        s32 c = tmp(f);
        struct ir_src cs = S(IR_FILE_TEMP, c), mat = S(IR_FILE_BUMPENV, (s32)(2 * n));
        if (f->o->ps1_projected & (1u << n)) {
            s32 q = tmp(f);
            op1(f, IR_OP_RCP, D(IR_FILE_TEMP, q, IR_MASK_X), Srep(base, 3));
            op2(f, IR_OP_MUL, D(IR_FILE_TEMP, c, IR_MASK_XYZW), base, Srep(S(IR_FILE_TEMP, q), 0));
        } else {
            op1(f, IR_OP_MOV, D(IR_FILE_TEMP, c, IR_MASK_XYZW), base);
        }
        op3(f, IR_OP_MAD, D(IR_FILE_TEMP, c, IR_MASK_X | IR_MASK_Y), Srep(s, 0), SX(mat, 0, 1, 0, 1), cs);
        op3(f, IR_OP_MAD, D(IR_FILE_TEMP, c, IR_MASK_X | IR_MASK_Y), Srep(s, 1), SX(mat, 2, 3, 2, 3), cs);
        t_write(f, &di, IR_MASK_XYZW);
        if (d->op == SM_SIO_TEXBEM) {
            emit_tex(f, dst, cs, n, 0);
        } else {
            /* texbeml: result *= sat(s.b * LSCALE + LOFFSET), all four
             * components (Wine shader_glsl_texbem). The factor is clamped to
             * [0,1] like the fixed-function bump-luminance unit it shares:
             * Wine d3d9 visual.c fixed_function_bumpmap_test, Windows results
             * for LSCALE=10/LOFFSET=10 and LSCALE=1000/LOFFSET=-1. */
            s32 t = tmp(f), l = tmp(f);
            struct ir_src lum = S(IR_FILE_BUMPENV, (s32)(2 * n + 1));
            struct ir_inst *in;
            emit_tex(f, D(IR_FILE_TEMP, t, IR_MASK_XYZW), cs, n, 0);
            op3(f, IR_OP_MAD, D(IR_FILE_TEMP, l, IR_MASK_X), Srep(s, 2), Srep(lum, 0), Srep(lum, 1));
            if (!f->oom) f->m->insts[f->m->ninst - 1].dst.sat = 1;
            in = E(f, IR_OP_MUL);
            if (!in) return SH_OK;
            in->dst = dst;
            in->src[0] = S(IR_FILE_TEMP, t);
            in->src[1] = Srep(S(IR_FILE_TEMP, l), 0);
        }
        return SH_OK;
    }
    case SM_SIO_TEXREG2AR:
        t_write(f, &di, IR_MASK_XYZW);
        emit_tex(f, dst, SX(s, 3, 0, 0, 0), n, 0);      /* (u, v) = (s.a, s.r) */
        return SH_OK;
    case SM_SIO_TEXREG2GB:
        t_write(f, &di, IR_MASK_XYZW);
        emit_tex(f, dst, SX(s, 1, 2, 2, 2), n, 0);      /* (u, v) = (s.g, s.b) */
        return SH_OK;
    case SM_SIO_TEXREG2RGB:
        t_write(f, &di, IR_MASK_XYZW);
        emit_tex(f, dst, SX(s, 0, 1, 2, 2), n, 0);      /* (u, v, w) = (s.r, s.g, s.b) */
        return SH_OK;
    case SM_SIO_TEXDP3TEX: {
        s32 c = tmp(f);
        op2(f, IR_OP_DP3, D(IR_FILE_TEMP, c, IR_MASK_X), base, s);
        op1(f, IR_OP_MOV, D(IR_FILE_TEMP, c, IR_MASK_Y | IR_MASK_Z | IR_MASK_W), ir_src_imm(0, 0, 0, 0));
        t_write(f, &di, IR_MASK_XYZW);
        emit_tex(f, dst, S(IR_FILE_TEMP, c), n, 0);     /* 1D lookup at (dot, 0) */
        return SH_OK;
    }
    case SM_SIO_TEXDP3: {
        struct ir_inst *in;
        t_write(f, &di, IR_MASK_XYZW);
        in = E(f, IR_OP_DP3);
        if (!in) return SH_OK;
        in->dst = dst; in->src[0] = base; in->src[1] = s;
        return SH_OK;
    }
    case SM_SIO_TEXM3x2PAD: case SM_SIO_TEXM3x3PAD: {
        u32 size = d->op == SM_SIO_TEXM3x2PAD ? 2 : 3;
        r = mat_check(f, d, size, n, 1); if (r) return r;
        op2(f, IR_OP_DP3, D(IR_FILE_TEMP, f->mat_tmp, 1u << (f->mat_rows - 1)), base, s);
        /* the pad destination register is not written (its contents are undefined in D3D) */
        return SH_OK;
    }
    case SM_SIO_TEXM3x2TEX: case SM_SIO_TEXM3x2DEPTH:
    case SM_SIO_TEXM3x3TEX: case SM_SIO_TEXM3x3SPEC: case SM_SIO_TEXM3x3VSPEC: case SM_SIO_TEXM3x3: {
        u32 size = (d->op == SM_SIO_TEXM3x2TEX || d->op == SM_SIO_TEXM3x2DEPTH) ? 2 : 3;
        s32 h;
        struct ir_src hs;
        r = mat_check(f, d, size, n, 0); if (r) return r;
        h = f->mat_tmp;
        hs = S(IR_FILE_TEMP, h);
        op2(f, IR_OP_DP3, D(IR_FILE_TEMP, h, 1u << (size - 1)), base, s);
        f->mat_rows = 0;
        t_write(f, &di, IR_MASK_XYZW);
        switch (d->op) {
        case SM_SIO_TEXM3x2TEX:
            op1(f, IR_OP_MOV, D(IR_FILE_TEMP, h, IR_MASK_Z | IR_MASK_W), ir_src_imm(0, 0, 0, 0));
            emit_tex(f, dst, hs, n, 0);
            break;
        case SM_SIO_TEXM3x2DEPTH:
            /* depth = (w == 0) ? 1 : z / w with z = row 0, w = row 1 (Wine shader_glsl_texm3x2depth) */
            emit_depth(f, Srep(hs, 0), Srep(hs, 1), 0, &dst);
            break;
        case SM_SIO_TEXM3x3TEX:
            emit_tex(f, dst, hs, n, 0);       /* reads .xyz (cube/3D) or .xy (2D) only */
            break;
        case SM_SIO_TEXM3x3: {
            struct ir_dst a = dst, b = dst;
            a.mask = IR_MASK_XYZ;
            op1(f, IR_OP_MOV, a, hs);
            b.mask = IR_MASK_W;
            op1(f, IR_OP_MOV, b, ir_src_imm(1, 1, 1, 1));   /* (u, v, w, 1) */
            break;
        }
        case SM_SIO_TEXM3x3SPEC: {
            u32 et = SM_REGTYPE(d->p[2].tok);
            struct ir_src e;
            if (et != SM_SPR_CONST) return ERR(SH_ERR_REGISTER, "token %u: texm3x3spec eye vector must be c#", f->at);
            r = src_param(f, d->p[2].tok, ROLE_ARITH, &e, NULL); if (r) return r;
            emit_reflect_tex(f, dst, h, e, n);
            break;
        }
        case SM_SIO_TEXM3x3VSPEC: {
            /* eye vector from the w of the three rows' texture coordinates */
            s32 e = tmp(f);
            op1(f, IR_OP_MOV, D(IR_FILE_TEMP, e, IR_MASK_X), Srep(texcoord_in(f, f->mat_first), 3));
            op1(f, IR_OP_MOV, D(IR_FILE_TEMP, e, IR_MASK_Y), Srep(texcoord_in(f, f->mat_first + 1), 3));
            op1(f, IR_OP_MOV, D(IR_FILE_TEMP, e, IR_MASK_Z), Srep(texcoord_in(f, f->mat_first + 2), 3));
            op1(f, IR_OP_MOV, D(IR_FILE_TEMP, e, IR_MASK_W), ir_src_imm(0, 0, 0, 0));
            emit_reflect_tex(f, dst, h, S(IR_FILE_TEMP, e), n);
            break;
        }
        default:
            break;
        }
        return SH_OK;
    }
    default:
        return ERR(SH_ERR_OPCODE, "token %u: texture opcode %lu not handled", f->at, (unsigned long)d->op);
    }
}

/* ps 1.4 texld / texcrd / texkill / texdepth */
static int tr_tex14(struct fe *f, const struct dinst *d)
{
    struct ir_dst dst;
    struct dstinfo di;
    struct ir_src s;
    u32 proj, n;
    int r;

    r = tex_rule(f); if (r) return r;
    n = d->p[0].tok & SM_SP_REGNUM_MASK;

    if (d->op == SM_SIO_TEXKILL) {
        struct ir_inst *in;
        u32 type = SM_REGTYPE(d->p[0].tok);
        if (type != SM_SPR_TEMP && type != SM_SPR_TEXTURE) return ERR(SH_ERR_REGISTER, "token %u: texkill operand must be r# or t#", f->at);
        if (d->p[0].tok & (SM_SP_DSTMOD_MASK | SM_SP_DSTSHIFT_MASK)) return ERR(SH_ERR_MODIFIER, "token %u: texkill takes no modifiers", f->at);
        r = src_param(f, d->p[0].tok, ROLE_KILL14, &s, NULL); if (r) return r;
        if (type == SM_SPR_TEMP && !f->phase2) return ERR(SH_ERR_RULE, "token %u: texkill r# in phase 1", f->at);
        in = E(f, IR_OP_KIL);
        if (in) in->src[0] = SX(s, 0, 1, 2, 2);   /* 1.x: x, y, z only */
        return SH_OK;
    }
    if (SM_REGTYPE(d->p[0].tok) != SM_SPR_TEMP) return ERR(SH_ERR_REGISTER, "token %u: %s destination must be r#", f->at, d->op == SM_SIO_TEX ? "texld" : d->op == SM_SIO_TEXCOORD ? "texcrd" : "texdepth");
    r = dst_param(f, d->p[0].tok, 0, &dst, &di); if (r) return r;

    if (d->op == SM_SIO_TEXDEPTH) {
        if (n != 5) return ERR(SH_ERR_REGISTER, "token %u: texdepth operates on r5 only", f->at);
        if (!f->phase2) return ERR(SH_ERR_RULE, "token %u: texdepth is only allowed in phase 2", f->at);
        emit_depth(f, Srep(S(IR_FILE_TEMP, 5), 0), Srep(S(IR_FILE_TEMP, 5), 1), 1, NULL);
        return SH_OK;
    }

    r = src_param(f, d->p[1].tok, ROLE_TEX14, &s, &proj); if (r) return r;

    if (d->op == SM_SIO_TEX) {
        /* texld rN, src: sampler N; _dz/_dw project by z or w (Wine shader_glsl_tex) */
        u32 flags = 0;
        if (dst.mask != IR_MASK_XYZW) return ERR(SH_ERR_RULE, "token %u: texld writes all components", f->at);
        if (n >= IR_MAX_STAGES) return ERR(SH_ERR_REGISTER, "token %u: stage out of range", f->at);
        if (proj == PROJ_DZ) { s = SX(s, 0, 1, 2, 2); flags = IR_INSTF_TEX_PROJ; }
        else if (proj == PROJ_DW) flags = IR_INSTF_TEX_PROJ;
        emit_tex(f, dst, s, n, flags);
        return SH_OK;
    }

    /* texcrd rN.mask, tM[_dz|_dw]: copy (and optionally project) the
     * coordinate; not clamped (Wine shader_glsl_texcoord, 1.4 branch). */
    /* D3D restricts texcrd write masks; any mask is accepted, the value is well defined. */
    dst.range = 0.0f;
    if (proj == PROJ_NONE) {
        struct ir_inst *in = E(f, IR_OP_MOV);
        if (!in) return SH_OK;
        in->dst = dst; in->src[0] = s;
    } else {
        s32 q = tmp(f);
        struct ir_inst *in;
        op1(f, IR_OP_RCP, D(IR_FILE_TEMP, q, IR_MASK_X), Srep(s, proj == PROJ_DZ ? 2 : 3));
        in = E(f, IR_OP_MUL);
        if (!in) return SH_OK;
        in->dst = dst; in->src[0] = s; in->src[1] = Srep(S(IR_FILE_TEMP, q), 0);
    }
    return SH_OK;
}

/* ================================================================ driver */

static int is_arith(const struct dinst *d)
{
    return d->info && (d->info->kind == K_ARITH);
}

static u32 dst_mask_of(const struct dinst *d) { return (d->p[0].tok & SM_SP_WRITEMASK_ALL) >> 16; }

/* Co-issue: the pair (a, b) executes in parallel, so b reads the values
 * from before a. Copy every register b reads that a writes. This also
 * explains Wine's d3d8 cnd_test coissue results (see README). */
static int prepare_coissue(struct fe *f, const struct dinst *a, const struct dinst *b)
{
    u32 ma = dst_mask_of(a), mb = dst_mask_of(b), k;
    u32 atype = SM_REGTYPE(a->p[0].tok), anum = a->p[0].tok & SM_SP_REGNUM_MASK;
    if (!is_arith(a) || !is_arith(b)) return ERR(SH_ERR_RULE, "token %u: co-issue needs two arithmetic instructions", b->at);
    if (!(ma == IR_MASK_W && !(mb & IR_MASK_W)) && !(mb == IR_MASK_W && !(ma & IR_MASK_W)))
        return ERR(SH_ERR_RULE, "token %u: co-issue pairs one .a and one colour instruction (masks overlap or both colour)", b->at);
    f->novr = 0;
    for (k = 1; k < b->np; k++) {
        u32 type = SM_REGTYPE(b->p[k].tok), num = b->p[k].tok & SM_SP_REGNUM_MASK, j;
        u32 swz = (b->p[k].tok & SM_SP_SWIZZLE_MASK) >> SM_SP_SWIZZLE_SHIFT, comps = 0;
        int dup = 0;
        struct ir_src cur;
        s32 t;
        if (type != atype || num != anum) continue;
        for (j = 0; j < 4; j++) comps |= 1u << ((swz >> (2 * j)) & 3);
        if (!(comps & ma)) continue;
        for (j = 0; j < f->novr; j++) if (f->ovr[j].type == type && f->ovr[j].num == num) dup = 1;
        if (dup) continue;
        {
            int r = src_param(f, (b->p[k].tok & ~(u32)(SM_SP_SWIZZLE_MASK | SM_SP_SRCMOD_MASK)) | SM_SP_NOSWIZZLE, ROLE_ARITH, &cur, NULL);
            if (r) return r;
        }
        t = tmp(f);
        op1(f, IR_OP_MOV, D(IR_FILE_TEMP, t, IR_MASK_XYZW), cur);
        f->ovr[f->novr].type = type;
        f->ovr[f->novr].num = num;
        f->ovr[f->novr].temp = t;
        f->novr++;
    }
    return SH_OK;
}

/* Straight-line code: temps / a0 components read before any write read 0.
 * Insert explicit zero-initialisation at the start so the IR is fully
 * defined (D3D's validator rejects such shaders; this is defensive). */
static int zero_init(struct fe *f)
{
    struct sh_ir_module *m = f->m;
    u8 *wr, *need;
    u32 i, s, n = m->ntemp, ninit = 0, a_need = 0, a_wr = 0;
    wr = (u8 *)calloc(n + 1, 2);
    if (!wr) return ERR(SH_ERR_NOMEM, "out of memory");
    need = wr + n + 1;
    for (i = 0; i < m->ninst; i++) {
        const struct ir_inst *in = &m->insts[i];
        for (s = 0; s < in->nsrc; s++) {
            const struct ir_src *src = &in->src[s];
            u32 rm = ir_src_reg_mask(in, s);
            if (src->file == IR_FILE_TEMP && (u32)src->index < n) need[src->index] |= (u8)(rm & ~wr[src->index]);
            if (src->rel.file == IR_FILE_ADDR) a_need |= (1u << src->rel.comp) & ~a_wr;
        }
        if (in->dst.file == IR_FILE_TEMP && (u32)in->dst.index < n) wr[in->dst.index] |= in->dst.mask;
        if (in->dst.file == IR_FILE_ADDR) a_wr |= in->dst.mask;
    }
    for (i = 0; i < n; i++) {
        struct ir_inst *in;
        if (!need[i]) continue;
        in = ir_insert(m, ninit++, IR_OP_MOV);
        if (!in) { free(wr); return ERR(SH_ERR_NOMEM, "out of memory"); }
        in->flags = IR_INSTF_GENERATED;
        in->dst = D(IR_FILE_TEMP, (s32)i, need[i]);
        in->src[0] = ir_src_imm(0, 0, 0, 0);
    }
    if (a_need) {
        struct ir_inst *in = ir_insert(m, ninit++, IR_OP_MOVA);
        if (!in) { free(wr); return ERR(SH_ERR_NOMEM, "out of memory"); }
        in->flags = IR_INSTF_GENERATED;
        in->dst = D(IR_FILE_ADDR, 0, a_need);
        in->src[0] = ir_src_imm(0, 0, 0, 0);
        in->round = IR_ROUND_FLOOR;
    }
    free(wr);
    return SH_OK;
}

static int oom_err(struct fe *f);

/* ================================================================ epilogues */

/* Instructions a fixed-function helper (ffgen.h) appended: generated,
 * no originating token. */
static void mark_generated(struct fe *f, u32 first)
{
    u32 i;
    for (i = first; i < f->m->ninst; i++) {
        f->m->insts[i].flags |= IR_INSTF_GENERATED;
        f->m->insts[i].origin = IR_ORIGIN_NONE;
    }
}

/* The fog stage after a ps 1.x shader (sh_parse_opts.ps_fog) on r0.rgb,
 * before r0 becomes the colour output: D3D applies fixed-function fog
 * behind pixel shaders below 3.0 (fog.c). Constants from the aux c-space
 * (IR_AUX_FOG*), the depth of table modes from the fragment position. */
static int epilogue_fog(struct fe *f)
{
    struct ffg g;
    struct ffg_fog c;
    u32 first = f->m->ninst;
    s32 s;
    if (f->o->ps_fog > SH_PS_FOG_EXP2) return ERR(SH_ERR_ARG, "ps_fog option %lu out of range", (unsigned long)f->o->ps_fog);
    memset(&g, 0, sizeof g);
    g.m = f->m;
    c.color = S(IR_FILE_BUMPENV, IR_AUX_FOGCOLOR);
    c.param = S(IR_FILE_BUMPENV, IR_AUX_FOG);
    c.sel = S(IR_FILE_BUMPENV, IR_AUX_FOGSEL);
    c.depth_pos = 1;
    c.depth_abs = 0;
    ffg_fog(&g, f->o->ps_fog, &c, 0);
    if (g.err) { f->oom = g.err == 1 ? 1 : 2; return oom_err(f); }
    mark_generated(f, first);
    /* the inputs it added, named for the tests: v1 if the shader did not read it */
    s = ir_find_input(f->m, IR_SEM_COLOR, 1);
    if (s >= 0 && f->m->inputs[s].d3d_reg == IR_D3D_NONE) { f->m->inputs[s].d3d_reg = IR_D3D_V; f->m->inputs[s].d3d_index = 1; }
    return SH_OK;
}

/* D3DRS_DITHERENABLE into a 16-bpp target behind a ps 1.x shader
 * (sh_parse_opts.ps_dither): the fixed-function program's last step
 * (dither.c) on r0.rgb, after the fog stage, from the fragment position.
 * In a blended draw's form (ps_dblend) it multiplies by r0.a */
static int epilogue_dither(struct fe *f)
{
    struct ffg g;
    u32 first = f->m->ninst;
    if (f->o->ps_dither > SH_PS_DITHER_444)
        return ERR(SH_ERR_ARG, "ps_dither option %lu out of range", (unsigned long)f->o->ps_dither);
    if (f->o->ps_dblend > SH_PS_DBLEND_SRCALPHA)
        return ERR(SH_ERR_ARG, "ps_dblend option %lu out of range", (unsigned long)f->o->ps_dblend);
    memset(&g, 0, sizeof g);
    g.m = f->m;
    ffg_dither(&g, f->o->ps_dither, f->o->ps_dblend, 0);
    if (g.err) { f->oom = g.err == 1 ? 1 : 2; return oom_err(f); }
    mark_generated(f, first);
    return SH_OK;
}

/* Transparency antialiasing's sharpened alpha behind a ps 1.x shader
 * (sh_parse_opts.ps_a2c, a2c.c): r0.a remapped around the alpha test's
 * reference, after the fog stage and the dither */
static int epilogue_a2c(struct fe *f)
{
    struct ffg g;
    u32 first = f->m->ninst;
    if (f->o->ps_a2c_ref > 255)
        return ERR(SH_ERR_ARG, "ps_a2c reference %lu out of range", (unsigned long)f->o->ps_a2c_ref);
    memset(&g, 0, sizeof g);
    g.m = f->m;
    ffg_a2c(&g, f->o->ps_a2c > SH_PS_A2C_DERIV ? SH_PS_A2C_DERIV : f->o->ps_a2c, f->o->ps_a2c_ref, 0);
    if (g.err) { f->oom = g.err == 1 ? 1 : 2; return oom_err(f); }
    mark_generated(f, first);
    return SH_OK;
}

/* User clip planes behind a vs 1.x shader (sh_parse_opts.vs_clip_mask):
 * oPos was accumulated in pos_tmp; store it and write CLIPDIST k =
 * dp4(oPos, plane k) for every enabled plane. The planes are in clip
 * space, as the application set them (D3D8/9 SetClipPlane with a vertex
 * shader; Wine glsl_shader.c dot(gl_Position, clip_planes[k])), from
 * the aux c-space (IR_AUX_CLIPPLANE + k). */
static int epilogue_clip(struct fe *f)
{
    u32 k;
    s32 o = slot_out(f, IR_SEM_POSITION, 0, IR_D3D_OPOS, 0);
    op1(f, IR_OP_MOV, D(IR_FILE_OUTPUT, o, IR_MASK_XYZW), S(IR_FILE_TEMP, f->pos_tmp));
    for (k = 0; k < 8; k++) {
        s32 oc;
        if (!(f->o->vs_clip_mask & (1u << k))) continue;
        oc = slot_out(f, IR_SEM_CLIPDIST, k, IR_D3D_NONE, k);
        if (f->oom) return oom_err(f);
        f->m->outputs[oc].flags |= IR_IOF_SCALAR;
        op2(f, IR_OP_DP4, D(IR_FILE_OUTPUT, oc, IR_MASK_X), S(IR_FILE_TEMP, f->pos_tmp),
            S(IR_FILE_BUMPENV, IR_AUX_CLIPPLANE + (s32)k));
    }
    return f->oom ? oom_err(f) : SH_OK;
}

/* The point size clamp behind a vs 1.x shader (sh_parse_opts.
 * vs_psize_clamp): oPts was written into psz_tmp; oPts = min(max(.x,
 * aux.x), aux.y) with aux[IR_AUX_PSIZE] = (POINTSIZE_MIN, the smaller of
 * POINTSIZE_MAX and MaxPointSize). D3D clamps the size a vertex shader
 * writes like the fixed-function one (D3D9 SDK "Point Sprites"; refrast
 * clamps in point setup, whatever the vertex processing). */
static int epilogue_psize(struct fe *f)
{
    s32 o = slot_out(f, IR_SEM_PSIZE, 0, IR_D3D_OPTS, 0);
    if (f->oom) return oom_err(f);
    op2(f, IR_OP_MAX, D(IR_FILE_TEMP, f->psz_tmp, IR_MASK_X), Srep(S(IR_FILE_TEMP, f->psz_tmp), IR_SWZ_X),
        Srep(S(IR_FILE_BUMPENV, IR_AUX_PSIZE), IR_SWZ_X));
    op2(f, IR_OP_MIN, D(IR_FILE_OUTPUT, o, IR_MASK_X), Srep(S(IR_FILE_TEMP, f->psz_tmp), IR_SWZ_X),
        Srep(S(IR_FILE_BUMPENV, IR_AUX_PSIZE), IR_SWZ_Y));
    return f->oom ? oom_err(f) : SH_OK;
}

/* sh_parse_opts.debug output selector (ps 1.x): the mode, 0 = off */
static u32 dbg_mode(const struct fe *f)
{
    u32 mode = f->o->debug & SH_DEBUG_OUT_MASK;
    return f->stage == SH_STAGE_PIXEL && mode <= SH_DEBUG_OUT_C0 ? mode : 0;
}

/* the value a mode shows, copied where the mode takes it (once) */
static void dbg_snapshot(struct fe *f, s32 reg, u32 mask)
{
    if (f->dbg_snap >= 0) return;
    f->dbg_snap = tmp(f);
    op1(f, IR_OP_MOV, D(IR_FILE_TEMP, f->dbg_snap, mask), S(IR_FILE_TEMP, reg));
}

/* A bisecting aid (shader.h SH_DEBUG_OUT_*): the colour output becomes an
 * intermediate (r, g, b, 1). The shader's own r0 is still computed and
 * added times 0 (+0 under the HAL's MUL_ZERO_WINS, also for inf / NaN), so
 * the program keeps every fetch and its instruction order up to there:
 * a value read too early is shown as it was used, not as it ended. */
static void epilogue_debug(struct fe *f, s32 o, u32 mode)
{
    static const u8 end_reg[9] = { 0, 1, 2, 3, 0, 0, 0, 4, 0 };
    s32 d = tmp(f);
    switch (mode) {
    case SH_DEBUG_OUT_R1: case SH_DEBUG_OUT_R2: case SH_DEBUG_OUT_R3: case SH_DEBUG_OUT_R4:
        op1(f, IR_OP_MOV, D(IR_FILE_TEMP, d, IR_MASK_XYZW & ~IR_MASK_W), S(IR_FILE_TEMP, end_reg[mode]));
        break;
    case SH_DEBUG_OUT_R1_PHASE:         /* no phase marker: the end */
        dbg_snapshot(f, 1, IR_MASK_X | IR_MASK_Y);
        op1(f, IR_OP_MOV, D(IR_FILE_TEMP, d, IR_MASK_X | IR_MASK_Y), S(IR_FILE_TEMP, f->dbg_snap));
        op1(f, IR_OP_MOV, D(IR_FILE_TEMP, d, IR_MASK_Z), ir_src_imm(0, 0, 0, 0));
        break;
    case SH_DEBUG_OUT_R0_PHASE:
        dbg_snapshot(f, 0, IR_MASK_X | IR_MASK_Y);
        op3(f, IR_OP_MAD, D(IR_FILE_TEMP, d, IR_MASK_X | IR_MASK_Y), S(IR_FILE_TEMP, f->dbg_snap),
            ir_src_imm(0.5f, 0.5f, 0.5f, 0.5f), ir_src_imm(0.5f, 0.5f, 0.5f, 0.5f));
        op1(f, IR_OP_MOV, D(IR_FILE_TEMP, d, IR_MASK_Z), ir_src_imm(0.5f, 0.5f, 0.5f, 0.5f));
        break;
    case SH_DEBUG_OUT_R0_BEFORE_LAST:   /* a shader without code: r0 as it ends */
        dbg_snapshot(f, 0, IR_MASK_X | IR_MASK_Y | IR_MASK_Z);
        op1(f, IR_OP_MOV, D(IR_FILE_TEMP, d, IR_MASK_X | IR_MASK_Y | IR_MASK_Z), S(IR_FILE_TEMP, f->dbg_snap));
        break;
    default:                            /* SH_DEBUG_OUT_C0 */
        op1(f, IR_OP_MOV, D(IR_FILE_TEMP, d, IR_MASK_X | IR_MASK_Y | IR_MASK_Z), S(IR_FILE_CONST, 0));
        break;
    }
    op1(f, IR_OP_MOV, D(IR_FILE_TEMP, d, IR_MASK_W), ir_src_imm(1, 1, 1, 1));
    op3(f, IR_OP_MAD, D(IR_FILE_OUTPUT, o, IR_MASK_XYZW), S(IR_FILE_TEMP, 0), ir_src_imm(0, 0, 0, 0), S(IR_FILE_TEMP, d));
}

static int oom_err(struct fe *f)
{
    if (f->oom == 2) return ERR(SH_ERR_LIMIT, "too many temporaries or I/O slots");
    if (f->oom == 3) return ERR(SH_ERR_RULE, "sampler used with two different texture types");
    return ERR(SH_ERR_NOMEM, "out of memory");
}

static int translate(struct fe *f)
{
    u32 i;
    int r;
    struct sh_ir_module *m = f->m;

    f->phase2 = !f->has_phase;
    f->dbg_snap = -1;
    f->dbg_last = ~0u;
    if (dbg_mode(f) == SH_DEBUG_OUT_R0_BEFORE_LAST)
        for (i = 0; i < f->ndi; i++)    /* the last instruction (a co-issued pair: its first half) */
            if (f->di[i].info->kind != K_NOP && f->di[i].info->kind != K_DEF && f->di[i].info->kind != K_DCL &&
                f->di[i].info->kind != K_PHASE && !(f->di[i].tok & SM_SI_COISSUE))
                f->dbg_last = i;
    for (i = 0; i < f->ndi; i++) {
        const struct dinst *d = &f->di[i];
        const struct dinst *next = i + 1 < f->ndi ? &f->di[i + 1] : NULL;
        u32 first_ir = m->ninst, novr = 0;
        f->at = d->at;
        f->novr = 0;

        if (i == f->dbg_last) dbg_snapshot(f, 0, IR_MASK_X | IR_MASK_Y | IR_MASK_Z);
        if (d->tok & SM_SI_COISSUE) {
            /* handled together with the previous instruction */
            return ERR(SH_ERR_RULE, "token %u: co-issued instruction without a partner before it", d->at);
        }
        if (next && (next->tok & SM_SI_COISSUE)) {
            r = prepare_coissue(f, d, next);
            if (r) return r;
            novr = f->novr;     /* overrides apply to the second half only */
            f->novr = 0;
        }

        switch (d->info->kind) {
        case K_NOP: r = SH_OK; break;
        case K_DEF: r = tr_def(f, d); break;
        case K_DCL: r = tr_dcl(f, d); break;
        case K_PHASE:
            if (f->mat_rows) return ERR(SH_ERR_RULE, "token %u: phase inside a texm sequence", f->at);
            f->phase2 = 1;
            f->arith_seen = 0;
            if (dbg_mode(f) == SH_DEBUG_OUT_R1_PHASE) dbg_snapshot(f, 1, IR_MASK_X | IR_MASK_Y);
            if (dbg_mode(f) == SH_DEBUG_OUT_R0_PHASE) dbg_snapshot(f, 0, IR_MASK_X | IR_MASK_Y);
            r = SH_OK;
            break;
        case K_TEX:
            f->code_seen = 1;
            r = f->ver == V(1,4) ? tr_tex14(f, d) : tr_tex13(f, d);
            break;
        default:
            f->code_seen = 1;
            if (f->mat_rows) return ERR(SH_ERR_RULE, "token %u: %s inside an unfinished texm3x%u sequence", f->at, d->info->name, f->mat_size);
            f->arith_seen = 1;
            r = tr_arith(f, d);
            break;
        }
        if (r) return r;
        if (f->oom) return oom_err(f);

        if (next && (next->tok & SM_SI_COISSUE)) {
            /* second half, reading the copies made by prepare_coissue */
            u32 j;
            f->at = next->at;
            f->arith_seen = 1;
            f->novr = novr;
            r = tr_arith(f, next);
            if (r) return r;
            if (f->oom) return oom_err(f);
            for (j = first_ir; j < m->ninst; j++) if (m->insts[j].origin == next->at) m->insts[j].flags |= IR_INSTF_COISSUE;
            f->novr = 0;
            i++;
        }
    }
    f->at = ~0u;
    if (f->mat_rows) return ERR(SH_ERR_RULE, "shader ends inside a texm3x%u sequence", f->mat_size);

    if (f->stage == SH_STAGE_PIXEL) {
        /* ps 1.x: r0 is the colour output, after the fog stage if any */
        s32 o;
        if (f->o->ps_fog != SH_PS_FOG_NONE) {
            r = epilogue_fog(f);
            if (r) return r;
        }
        if (f->o->ps_dither != SH_PS_DITHER_NONE) {
            r = epilogue_dither(f);
            if (r) return r;
        }
        if (f->o->ps_a2c != SH_PS_A2C_NONE) {
            r = epilogue_a2c(f);
            if (r) return r;
        }
        /* D3DRS_SHADEMODE FLAT (sh_parse_opts.ps_flat): v0 and v1 (and the
         * fog stage's COLOR1) as flat inputs */
        if (f->o->ps_flat) {
            u32 q;
            for (q = 0; q < m->ninput; q++)
                if (m->inputs[q].usage == IR_SEM_COLOR && m->inputs[q].usage_index < 2) m->inputs[q].flags |= IR_IOF_FLAT;
        }
        o = slot_out(f, IR_SEM_COLOR, 0, IR_D3D_OC, 0);
        if (dbg_mode(f)) epilogue_debug(f, o, dbg_mode(f));
        else op1(f, IR_OP_MOV, D(IR_FILE_OUTPUT, o, IR_MASK_XYZW), S(IR_FILE_TEMP, 0));
    } else if (!f->opos_written) {
        return ERR(SH_ERR_RULE, "vertex shader does not write oPos");
    } else {
        if (f->pos_tmp >= 0) {
            r = epilogue_clip(f);
            if (r) return r;
        }
        if (f->psz_tmp >= 0) {
            r = epilogue_psize(f);
            if (r) return r;
        }
    }
    if (f->oom) return oom_err(f);
    return zero_init(f);
}

int sh_parse_tokens(const u32 *tokens, u32 count, const struct sh_parse_opts *opts,
                    struct sh_ir_module *m, struct sh_diag *diag)
{
    struct fe fs, *f = &fs;
    struct sh_parse_opts defopts;
    u32 v;
    int r;

    if (diag) { diag->code = SH_OK; diag->token = ~0u; diag->msg[0] = 0; }
    if (!m) return sh_diag_set(diag, SH_ERR_ARG, ~0u, "no module");
    memset(m, 0, sizeof *m);
    if (!tokens || count == 0) return sh_diag_set(diag, SH_ERR_ARG, ~0u, "empty token stream");
    if (!opts) { sh_parse_opts_init(&defopts); opts = &defopts; }

    memset(f, 0, sizeof *f);
    f->tok = tokens;
    f->count = count;
    f->o = opts;
    f->diag = diag;
    f->m = m;
    f->at = 0;
    f->pos_tmp = -1;
    f->psz_tmp = -1;

    v = tokens[0];
    if ((v & 0xFFFF0000u) == 0xFFFE0000u) f->stage = SH_STAGE_VERTEX;
    else if ((v & 0xFFFF0000u) == 0xFFFF0000u) f->stage = SH_STAGE_PIXEL;
    else return ERR(SH_ERR_VERSION, "token 0: 0x%08lx is not a vs/ps version token", (unsigned long)v);
    f->major = SM_VERSION_MAJOR(v);
    f->minor = SM_VERSION_MINOR(v);
    f->ver = V(f->major, f->minor);
    if (f->stage == SH_STAGE_VERTEX) {
        if (!(f->ver == V(1,0) || f->ver == V(1,1) || f->ver == V(2,0) || f->ver == V(2,1) || f->ver == V(3,0)))
            return ERR(SH_ERR_VERSION, "token 0: unknown vertex shader version %lu.%lu", (unsigned long)f->major, (unsigned long)f->minor);
    } else {
        if (!((f->major == 1 && f->minor <= 4) || f->ver == V(2,0) || f->ver == V(2,1) || f->ver == V(3,0)))
            return ERR(SH_ERR_VERSION, "token 0: unknown pixel shader version %lu.%lu", (unsigned long)f->major, (unsigned long)f->minor);
    }
    if (f->major > opts->level)
        return ERR(SH_ERR_LEVEL, "token 0: %s_%lu_%lu is above the enabled shader level %lu", stage_prefix(f),
                   (unsigned long)f->major, (unsigned long)f->minor, (unsigned long)opts->level);

    r = decode(f);
    if (!r && f->major >= 2)
        r = ERR(SH_ERR_UNSUPPORTED, "%s_%lu_%lu: shader model %lu is not supported",
                stage_prefix(f), (unsigned long)f->major, (unsigned long)f->minor, (unsigned long)f->major);
    if (r) { free(f->di); return r; }

    if (ir_module_init(m, f->stage)) { free(f->di); return ERR(SH_ERR_NOMEM, "out of memory"); }
    m->source = IR_SRC_D3D;
    m->version_major = (u8)f->major;
    m->version_minor = (u8)f->minor;
    if (f->stage == SH_STAGE_VERTEX) {
        f->max_r = 12; f->max_v = 16;
        f->max_c = opts->vs_max_const ? opts->vs_max_const : 256;
        if (f->max_c > 8192) f->max_c = 8192;
        m->ntemp = VS_NTEMP_D3D;
        if (opts->vs_clip_mask & 0xffu) f->pos_tmp = tmp(f);    /* oPos is needed by the clip epilogue */
    } else {
        f->max_v = 2; f->max_c = 8;
        f->max_r = f->ver == V(1,4) ? 6 : 2;
        f->max_t = f->ver == V(1,4) ? 6 : 4;
        f->range = opts->ps1_max_value > 0.0f ? opts->ps1_max_value : (f->ver == V(1,4) ? 8.0f : 1.0f);
        m->const_clamp = 1.0f;
        m->ntemp = PS_NTEMP_D3D;
    }

    r = translate(f);
    free(f->di);
    if (!r) {
        ir_compute_usage(m);
        r = ir_validate(m, diag);
    }
    if (r) ir_module_fini(m);
    return r;
}
