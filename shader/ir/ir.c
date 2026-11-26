/* SPDX-License-Identifier: MIT */
/* ir.c - IR module construction, op table and analysis helpers (see design.md). */
#include "ir/ir.h"
#include <stdlib.h>
#include <string.h>

/* Order must match enum ir_op. */
static const struct ir_op_info op_table[IR_OP_COUNT] = {
    /* name       nsrc kind              dst */
    { "nop",      0, IR_OPK_COMPONENT,   0, 0 },
    { "mov",      1, IR_OPK_COMPONENT,   1, 0 },
    { "add",      2, IR_OPK_COMPONENT,   1, 0 },
    { "mul",      2, IR_OPK_COMPONENT,   1, 0 },
    { "mad",      3, IR_OPK_COMPONENT,   1, 0 },
    { "min",      2, IR_OPK_COMPONENT,   1, 0 },
    { "max",      2, IR_OPK_COMPONENT,   1, 0 },
    { "slt",      2, IR_OPK_COMPONENT,   1, 0 },
    { "sge",      2, IR_OPK_COMPONENT,   1, 0 },
    { "frc",      1, IR_OPK_COMPONENT,   1, 0 },
    { "flr",      1, IR_OPK_COMPONENT,   1, 0 },
    { "cmp",      3, IR_OPK_COMPONENT,   1, 0 },
    { "cnd",      3, IR_OPK_COMPONENT,   1, 0 },
    { "lrp",      3, IR_OPK_COMPONENT,   1, 0 },
    { "sgn",      1, IR_OPK_COMPONENT,   1, 0 },
    { "dp2add",   3, IR_OPK_DOT,         1, 0 },
    { "dp3",      2, IR_OPK_DOT,         1, 0 },
    { "dp4",      2, IR_OPK_DOT,         1, 0 },
    { "rcp",      1, IR_OPK_SCALAR,      1, 0 },
    { "rsq",      1, IR_OPK_SCALAR,      1, 0 },
    { "ex2",      1, IR_OPK_SCALAR,      1, 0 },
    { "lg2",      1, IR_OPK_SCALAR,      1, 0 },
    { "pow",      2, IR_OPK_SCALAR,      1, 0 },
    { "expp",     1, IR_OPK_MACRO,       1, 0 },
    { "logp",     1, IR_OPK_MACRO,       1, 0 },
    { "lit",      1, IR_OPK_MACRO,       1, 0 },
    { "dst",      2, IR_OPK_MACRO,       1, 0 },
    { "nrm",      1, IR_OPK_MACRO,       1, 0 },
    { "sincos",   1, IR_OPK_MACRO,       1, 0 },
    { "crs",      2, IR_OPK_MACRO,       1, 0 },
    { "mova",     1, IR_OPK_COMPONENT,   1, 0 },
    { "tex",      1, IR_OPK_TEX,         1, 0 },
    { "txl",      1, IR_OPK_TEX,         1, 0 },
    { "txd",      3, IR_OPK_TEX,         1, 0 },
    { "kil",      1, IR_OPK_TEX,         0, 0 },
    { "dsx",      1, IR_OPK_COMPONENT,   1, 0 },
    { "dsy",      1, IR_OPK_COMPONENT,   1, 0 },
    { "if",       1, IR_OPK_FLOW,        0, 0 },
    { "ifc",      2, IR_OPK_FLOW,        0, 0 },
    { "else",     0, IR_OPK_FLOW,        0, 0 },
    { "endif",    0, IR_OPK_FLOW,        0, 0 },
    { "rep",      1, IR_OPK_FLOW,        0, 0 },
    { "endrep",   0, IR_OPK_FLOW,        0, 0 },
    { "loop",     1, IR_OPK_FLOW,        0, 0 },
    { "endloop",  0, IR_OPK_FLOW,        0, 0 },
    { "break",    0, IR_OPK_FLOW,        0, 0 },
    { "breakc",   2, IR_OPK_FLOW,        0, 0 },
    { "call",     0, IR_OPK_FLOW,        0, 0 },
    { "callnz",   1, IR_OPK_FLOW,        0, 0 },
    { "ret",      0, IR_OPK_FLOW,        0, 0 },
    { "label",    0, IR_OPK_FLOW,        0, 0 },
    { "setp",     2, IR_OPK_COMPONENT,   1, 0 }
};

const struct ir_op_info *ir_op_info(u32 op)
{
    return op < IR_OP_COUNT ? &op_table[op] : NULL;
}

const char *ir_file_name(u32 file)
{
    static const char *const names[IR_FILE_COUNT] = {
        "none", "r", "in", "out", "c", "i", "b", "l", "a", "aL", "p", "be"
    };
    return file < IR_FILE_COUNT ? names[file] : "?";
}

const char *ir_semantic_name(u32 usage)
{
    static const char *const names[14] = {
        "POSITION", "BLENDWEIGHT", "BLENDINDICES", "NORMAL", "PSIZE", "TEXCOORD",
        "TANGENT", "BINORMAL", "TESSFACTOR", "POSITIONT", "COLOR", "FOG", "DEPTH", "SAMPLE"
    };
    if (usage < 14) return names[usage];
    if (usage == IR_SEM_GENERIC) return "GENERIC";
    if (usage == IR_SEM_VPOS) return "VPOS";
    if (usage == IR_SEM_VFACE) return "VFACE";
    if (usage == IR_SEM_CLIPDIST) return "CLIPDIST";
    if (usage == IR_SEM_BCOLOR) return "BCOLOR";
    return "?";
}

const char *ir_cmp_name(u32 cmp)
{
    static const char *const names[IR_CMP_COUNT] = { "", "gt", "eq", "ge", "lt", "ne", "le" };
    return cmp < IR_CMP_COUNT ? names[cmp] : "?";
}

int ir_module_init(struct sh_ir_module *m, u32 stage)
{
    memset(m, 0, sizeof *m);
    m->ir_version = IR_VERSION;
    m->stage = (u8)stage;
    m->cap = 64;
    m->insts = (struct ir_inst *)calloc(m->cap, sizeof *m->insts);
    return m->insts ? 0 : -1;
}

void ir_module_fini(struct sh_ir_module *m)
{
    free(m->insts);
    memset(m, 0, sizeof *m);
}

static void src_init(struct ir_src *s)
{
    memset(s, 0, sizeof *s);
    s->swz[0] = 0; s->swz[1] = 1; s->swz[2] = 2; s->swz[3] = 3;
}

struct ir_inst *ir_emit(struct sh_ir_module *m, u16 op)
{
    struct ir_inst *i;
    u32 k;
    if (op >= IR_OP_COUNT) return NULL;
    if (m->ninst == m->cap) {
        u32 ncap = m->cap ? m->cap * 2 : 64;
        struct ir_inst *n = (struct ir_inst *)realloc(m->insts, ncap * sizeof *n);
        if (!n) return NULL;
        memset(n + m->cap, 0, (ncap - m->cap) * sizeof *n);
        m->insts = n;
        m->cap = ncap;
    }
    i = &m->insts[m->ninst++];
    memset(i, 0, sizeof *i);
    i->op = op;
    i->nsrc = op_table[op].nsrc;
    i->origin = IR_ORIGIN_NONE;
    for (k = 0; k < IR_MAX_SRC; k++) src_init(&i->src[k]);
    i->pred.swz[0] = 0; i->pred.swz[1] = 1; i->pred.swz[2] = 2; i->pred.swz[3] = 3;
    return i;
}

struct ir_inst *ir_insert(struct sh_ir_module *m, u32 pos, u16 op)
{
    struct ir_inst tmp, *in;
    u32 n = m->ninst;
    if (pos > n) return NULL;
    in = ir_emit(m, op);              /* grows the array and initialises */
    if (!in) return NULL;
    if (pos == n) return in;
    tmp = *in;
    memmove(m->insts + pos + 1, m->insts + pos, (n - pos) * sizeof *m->insts);
    m->insts[pos] = tmp;
    return &m->insts[pos];
}

struct ir_src ir_src_reg(u32 file, s32 index)
{
    struct ir_src s;
    src_init(&s);
    s.file = (u8)file;
    s.index = index;
    return s;
}

struct ir_src ir_src_imm(float x, float y, float z, float w)
{
    struct ir_src s;
    src_init(&s);
    s.file = IR_FILE_IMM;
    s.imm[0] = x; s.imm[1] = y; s.imm[2] = z; s.imm[3] = w;
    return s;
}

struct ir_src ir_src_swz(struct ir_src s, u32 x, u32 y, u32 z, u32 w)
{
    u8 old[4];
    memcpy(old, s.swz, 4);
    s.swz[0] = old[x & 3]; s.swz[1] = old[y & 3]; s.swz[2] = old[z & 3]; s.swz[3] = old[w & 3];
    return s;
}

struct ir_src ir_src_neg(struct ir_src s)
{
    s.neg = (u8)!s.neg;
    return s;
}

struct ir_dst ir_dst_reg(u32 file, s32 index, u32 mask)
{
    struct ir_dst d;
    memset(&d, 0, sizeof d);
    d.file = (u8)file;
    d.index = index;
    d.mask = (u8)(mask & 15u);
    return d;
}

s32 ir_new_temp(struct sh_ir_module *m)
{
    if (m->ntemp >= IR_MAX_TEMPS) return -1;
    return (s32)m->ntemp++;
}

static s32 find_io(const struct ir_io *t, u32 n, u32 usage, u32 idx)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (t[i].usage == usage && t[i].usage_index == idx) return (s32)i;
    return -1;
}

s32 ir_find_input(const struct sh_ir_module *m, u32 usage, u32 usage_index)
{
    return find_io(m->inputs, m->ninput, usage, usage_index);
}

s32 ir_find_output(const struct sh_ir_module *m, u32 usage, u32 usage_index)
{
    return find_io(m->outputs, m->noutput, usage, usage_index);
}

s32 ir_input_slot(struct sh_ir_module *m, u32 usage, u32 usage_index)
{
    s32 s = find_io(m->inputs, m->ninput, usage, usage_index);
    if (s >= 0) return s;
    if (m->ninput >= IR_MAX_IO) return -1;
    memset(&m->inputs[m->ninput], 0, sizeof m->inputs[0]);
    m->inputs[m->ninput].usage = (u8)usage;
    m->inputs[m->ninput].usage_index = (u8)usage_index;
    return (s32)m->ninput++;
}

s32 ir_output_slot(struct sh_ir_module *m, u32 usage, u32 usage_index)
{
    s32 s = find_io(m->outputs, m->noutput, usage, usage_index);
    if (s >= 0) return s;
    if (m->noutput >= IR_MAX_IO) return -1;
    memset(&m->outputs[m->noutput], 0, sizeof m->outputs[0]);
    m->outputs[m->noutput].usage = (u8)usage;
    m->outputs[m->noutput].usage_index = (u8)usage_index;
    return (s32)m->noutput++;
}

u32 ir_tex_coord_count(u32 target)
{
    switch (target) {
    case IR_TEX_1D: return 1;
    case IR_TEX_CUBE: case IR_TEX_3D: return 3;
    default: return 2;
    }
}

u32 ir_src_positions(const struct ir_inst *in, u32 s)
{
    u32 dm = in->dst.mask;
    if (s >= in->nsrc) return 0;
    switch (in->op) {
    case IR_OP_DP2ADD: return s == 2 ? 1u : 3u;
    case IR_OP_DP3:    return 7u;
    case IR_OP_DP4:    return 15u;
    case IR_OP_RCP: case IR_OP_RSQ: case IR_OP_EX2: case IR_OP_LG2: case IR_OP_POW:
    case IR_OP_EXPP: case IR_OP_LOGP: case IR_OP_SINCOS:
        return 1u;
    case IR_OP_LIT:
        /* x feeds y and z; y and w feed z only */
        return (dm & (IR_MASK_Y | IR_MASK_Z) ? 1u : 0u) | (dm & IR_MASK_Z ? 0xAu : 0u);
    case IR_OP_DST:
        if (s == 0) return (dm & IR_MASK_Y ? 2u : 0u) | (dm & IR_MASK_Z ? 4u : 0u);
        return (dm & IR_MASK_Y ? 2u : 0u) | (dm & IR_MASK_W ? 8u : 0u);
    case IR_OP_NRM:
        return 7u | (dm & IR_MASK_W ? 8u : 0u);
    case IR_OP_CRS:
        return 7u;
    case IR_OP_TEX: case IR_OP_TXL: case IR_OP_TXD: {
        u32 n = ir_tex_coord_count(in->tex_target);
        u32 m = (1u << n) - 1u;
        if (in->op == IR_OP_TXD && s > 0) return m;
        if (in->op == IR_OP_TXL || (in->flags & (IR_INSTF_TEX_PROJ | IR_INSTF_TEX_BIAS))) m |= 8u;
        if (in->op == IR_OP_TEX && (in->flags & IR_INSTF_TEX_SHADOW)) m |= 4u;     /* the reference */
        return m;
    }
    case IR_OP_KIL:
        return 15u;
    case IR_OP_IF: case IR_OP_IFC: case IR_OP_BREAKC: case IR_OP_CALLNZ: case IR_OP_REP:
        return 1u;
    case IR_OP_LOOP:
        return 7u;
    default:
        return dm;   /* component-wise */
    }
}

u32 ir_src_reg_mask(const struct ir_inst *in, u32 s)
{
    u32 pos = ir_src_positions(in, s), r = 0, c;
    for (c = 0; c < 4; c++)
        if (pos & (1u << c)) r |= 1u << (in->src[s].swz[c] & 3u);
    return r;
}

void ir_compute_usage(struct sh_ir_module *m)
{
    u32 i, s;
    for (i = 0; i < m->ninput; i++) m->inputs[i].mask = 0;
    for (i = 0; i < m->noutput; i++) m->outputs[i].mask = 0;
    m->bumpenv_mask = 0;
    m->aux_count = 0;
    m->const_count = 0;
    m->flags = 0;
    for (i = 0; i < m->nfdef; i++)
        if (m->fdefs[i].index + 1 > m->const_count) m->const_count = m->fdefs[i].index + 1;
    for (i = 0; i < m->ninst; i++) {
        const struct ir_inst *in = &m->insts[i];
        const struct ir_op_info *info = ir_op_info(in->op);
        if (!info) continue;
        if (in->op == IR_OP_KIL) m->flags |= IR_MODF_KILL;
        if (in->op == IR_OP_DSX || in->op == IR_OP_DSY) m->flags |= IR_MODF_DERIV;
        if (info->kind == IR_OPK_FLOW) m->flags |= IR_MODF_FLOW;
        for (s = 0; s < in->nsrc && s < IR_MAX_SRC; s++) {
            const struct ir_src *src = &in->src[s];
            switch (src->file) {
            case IR_FILE_INPUT:
                if (src->rel.file != IR_FILE_NONE) {
                    u32 k;
                    for (k = 0; k < m->ninput; k++) m->inputs[k].mask |= (u8)ir_src_reg_mask(in, s);
                } else if ((u32)src->index < m->ninput) {
                    m->inputs[src->index].mask |= (u8)ir_src_reg_mask(in, s);
                }
                break;
            case IR_FILE_CONST:
                if (src->rel.file != IR_FILE_NONE) m->flags |= IR_MODF_CONST_REL;
                else if (src->index >= 0 && (u32)src->index + 1 > m->const_count) m->const_count = (u32)src->index + 1;
                break;
            case IR_FILE_BUMPENV:
                if (src->index >= 0 && src->index < 2 * IR_MAX_STAGES) m->bumpenv_mask |= 1u << (src->index / 2);
                if (src->index >= 0 && src->index < IR_MAX_AUX && (u32)src->index + 1 > m->aux_count)
                    m->aux_count = (u32)src->index + 1;
                break;
            default:
                break;
            }
        }
        if (in->dst.file == IR_FILE_OUTPUT) {
            if (in->dst.rel.file != IR_FILE_NONE) {
                u32 k;
                for (k = 0; k < m->noutput; k++) m->outputs[k].mask |= in->dst.mask;
            } else if ((u32)in->dst.index < m->noutput) {
                m->outputs[in->dst.index].mask |= in->dst.mask;
                if (m->outputs[in->dst.index].usage == IR_SEM_DEPTH) m->flags |= IR_MODF_DEPTH_OUT;
            }
        }
    }
}
