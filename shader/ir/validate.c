/* SPDX-License-Identifier: MIT */
/* validate.c - structural IR checks (ir_validate), used after every front end. */
#include "shader.h"
#include "ir/ir.h"
#include <string.h>

#define FAIL(...) return sh_diag_set(diag, SH_ERR_IR, ~0u, __VA_ARGS__)

static int float_file(u32 f)
{
    return f == IR_FILE_TEMP || f == IR_FILE_INPUT || f == IR_FILE_CONST ||
           f == IR_FILE_IMM || f == IR_FILE_BUMPENV;
}

static int check_src(const struct sh_ir_module *m, const struct ir_inst *in, u32 s, u32 i,
                     struct sh_diag *diag)
{
    const struct ir_src *src = &in->src[s];
    const char *name = ir_op_info(in->op)->name;
    u32 c;
    for (c = 0; c < 4; c++)
        if (src->swz[c] > 3) FAIL("ir %u (%s): src%u swizzle out of range", i, name, s);
    if (src->mod >= IR_SMOD_COUNT) FAIL("ir %u (%s): src%u modifier %u invalid", i, name, s, src->mod);
    if (src->neg > 1 || src->abs > 1) FAIL("ir %u (%s): src%u neg/abs not 0/1", i, name, s);
    if (src->rel.file != IR_FILE_NONE) {
        if (src->rel.file != IR_FILE_ADDR && src->rel.file != IR_FILE_LOOP)
            FAIL("ir %u (%s): src%u relative through %s", i, name, s, ir_file_name(src->rel.file));
        if (src->rel.index != 0 || src->rel.comp > 3)
            FAIL("ir %u (%s): src%u bad relative register", i, name, s);
        if (src->file != IR_FILE_CONST && src->file != IR_FILE_INPUT)
            FAIL("ir %u (%s): src%u relative addressing of %s", i, name, s, ir_file_name(src->file));
    }
    switch (src->file) {
    case IR_FILE_TEMP:
        if (src->index < 0 || (u32)src->index >= m->ntemp)
            FAIL("ir %u (%s): src%u r%d >= ntemp %u", i, name, s, (int)src->index, m->ntemp);
        break;
    case IR_FILE_INPUT:
        if (src->rel.file == IR_FILE_NONE && (src->index < 0 || (u32)src->index >= m->ninput))
            FAIL("ir %u (%s): src%u in%d >= ninput %u", i, name, s, (int)src->index, m->ninput);
        break;
    case IR_FILE_CONST:
        if (src->rel.file == IR_FILE_NONE && src->index < 0)
            FAIL("ir %u (%s): src%u negative constant index", i, name, s);
        break;
    case IR_FILE_CONST_INT: case IR_FILE_CONST_BOOL:
        if (src->index < 0 || src->index > 15) FAIL("ir %u (%s): src%u %s%d out of range", i, name, s, ir_file_name(src->file), (int)src->index);
        break;
    case IR_FILE_IMM:
        break;
    case IR_FILE_ADDR: case IR_FILE_LOOP: case IR_FILE_PRED:
        if (src->index != 0) FAIL("ir %u (%s): src%u %s%d out of range", i, name, s, ir_file_name(src->file), (int)src->index);
        break;
    case IR_FILE_BUMPENV:
        if (src->index < 0 || src->index >= IR_MAX_AUX) FAIL("ir %u (%s): src%u be%d out of range", i, name, s, (int)src->index);
        break;
    default:
        FAIL("ir %u (%s): src%u has file %s", i, name, s, ir_file_name(src->file));
    }

    /* operand kinds per op */
    switch (in->op) {
    case IR_OP_IF: case IR_OP_CALLNZ:
        if (src->file != IR_FILE_CONST_BOOL && src->file != IR_FILE_PRED)
            FAIL("ir %u (%s): condition must be b# or p0", i, name);
        break;
    case IR_OP_REP: case IR_OP_LOOP:
        if (src->file != IR_FILE_CONST_INT) FAIL("ir %u (%s): count must be i#", i, name);
        break;
    default:
        if (!float_file(src->file)) FAIL("ir %u (%s): src%u cannot read %s", i, name, s, ir_file_name(src->file));
        break;
    }
    return SH_OK;
}

int ir_validate(const struct sh_ir_module *m, struct sh_diag *diag)
{
    u32 i, s, depth = 0, in_sub = 0, main_ended = 0;
    u8 stack[64];
    u32 labels_def[64], nlabels = 0;

    if (m->ir_version != IR_VERSION) return sh_diag_set(diag, SH_ERR_IR, ~0u, "ir version %u != %u", m->ir_version, IR_VERSION);
    if (m->stage > 1) return sh_diag_set(diag, SH_ERR_IR, ~0u, "bad stage %u", m->stage);
    if (m->ntemp > IR_MAX_TEMPS || m->ninput > IR_MAX_IO || m->noutput > IR_MAX_IO ||
        m->nfdef > IR_MAX_DEFS || m->nidef > 16 || m->nbdef > 16 || m->ninst > m->cap)
        return sh_diag_set(diag, SH_ERR_IR, ~0u, "module counts out of range");
    for (i = 0; i < m->ninput; i++)
        if (m->inputs[i].usage >= IR_SEM_COUNT) return sh_diag_set(diag, SH_ERR_IR, ~0u, "input %u: bad usage", i);
    for (i = 0; i < m->noutput; i++)
        if (m->outputs[i].usage >= IR_SEM_COUNT) return sh_diag_set(diag, SH_ERR_IR, ~0u, "output %u: bad usage", i);
    for (i = 0; i < IR_MAX_SAMPLERS; i++)
        if (m->sampler_target[i] >= IR_TEX_COUNT) return sh_diag_set(diag, SH_ERR_IR, ~0u, "sampler %u: bad target", i);

    for (i = 0; i < m->ninst; i++) {
        const struct ir_inst *in = &m->insts[i];
        const struct ir_op_info *info = ir_op_info(in->op);
        if (!info) FAIL("ir %u: opcode %u out of range", i, in->op);
        if (in->nsrc != info->nsrc) FAIL("ir %u (%s): nsrc %u, expected %u", i, info->name, in->nsrc, info->nsrc);
        if (in_sub == 0 && main_ended && in->op != IR_OP_LABEL)
            FAIL("ir %u (%s): code after the main program's ret outside a subroutine", i, info->name);

        /* destination */
        if (info->has_dst) {
            const struct ir_dst *d = &in->dst;
            if (d->mask == 0 || d->mask > 15) FAIL("ir %u (%s): write mask %u invalid", i, info->name, d->mask);
            if (d->shift < -3 || d->shift > 3) FAIL("ir %u (%s): shift %d invalid", i, info->name, d->shift);
            if (d->sat > 1 || !(d->range >= 0.0f)) FAIL("ir %u (%s): bad sat/range", i, info->name);
            if (d->rel.file != IR_FILE_NONE && (d->file != IR_FILE_OUTPUT ||
                (d->rel.file != IR_FILE_ADDR && d->rel.file != IR_FILE_LOOP) || d->rel.comp > 3))
                FAIL("ir %u (%s): bad relative destination", i, info->name);
            switch (d->file) {
            case IR_FILE_TEMP:
                if (d->index < 0 || (u32)d->index >= m->ntemp) FAIL("ir %u (%s): dst r%d >= ntemp %u", i, info->name, (int)d->index, m->ntemp);
                break;
            case IR_FILE_OUTPUT:
                if (d->rel.file == IR_FILE_NONE && (d->index < 0 || (u32)d->index >= m->noutput))
                    FAIL("ir %u (%s): dst out%d >= noutput %u", i, info->name, (int)d->index, m->noutput);
                break;
            case IR_FILE_ADDR: case IR_FILE_PRED:
                if (d->index != 0) FAIL("ir %u (%s): dst %s%d", i, info->name, ir_file_name(d->file), (int)d->index);
                break;
            default:
                FAIL("ir %u (%s): cannot write %s", i, info->name, ir_file_name(d->file));
            }
            if ((d->file == IR_FILE_ADDR) != (in->op == IR_OP_MOVA))
                FAIL("ir %u (%s): a0 is written by mova only, mova writes a0 only", i, info->name);
            if ((d->file == IR_FILE_PRED) != (in->op == IR_OP_SETP))
                FAIL("ir %u (%s): p0 is written by setp only, setp writes p0 only", i, info->name);
            if (in->op == IR_OP_SINCOS && (d->mask & ~3u)) FAIL("ir %u (sincos): mask beyond .xy", i);
            if (in->op == IR_OP_CRS && (d->mask & ~7u)) FAIL("ir %u (crs): mask beyond .xyz", i);
        } else if (in->dst.file != IR_FILE_NONE) {
            FAIL("ir %u (%s): has a destination", i, info->name);
        }

        /* sources */
        for (s = 0; s < IR_MAX_SRC; s++) {
            if (s < in->nsrc) {
                int r = check_src(m, in, s, i, diag);
                if (r) return r;
            } else if (in->src[s].file != IR_FILE_NONE) {
                FAIL("ir %u (%s): unused src%u is set", i, info->name, s);
            }
        }

        /* predicate */
        if (in->pred.file != IR_FILE_NONE) {
            if (in->pred.file != IR_FILE_PRED || in->pred.neg > 1 ||
                in->pred.swz[0] > 3 || in->pred.swz[1] > 3 || in->pred.swz[2] > 3 || in->pred.swz[3] > 3)
                FAIL("ir %u (%s): bad predicate", i, info->name);
        }

        /* per-op fields */
        if (in->op == IR_OP_IFC || in->op == IR_OP_BREAKC || in->op == IR_OP_SETP) {
            if (in->cmp == IR_CMP_NONE || in->cmp >= IR_CMP_COUNT) FAIL("ir %u (%s): bad comparison", i, info->name);
        } else if (in->cmp != IR_CMP_NONE) {
            FAIL("ir %u (%s): comparison set", i, info->name);
        }
        if (in->op == IR_OP_TEX || in->op == IR_OP_TXL || in->op == IR_OP_TXD) {
            if (in->sampler >= IR_MAX_SAMPLERS || in->tex_target == IR_TEX_NONE || in->tex_target >= IR_TEX_COUNT)
                FAIL("ir %u (%s): bad sampler/target", i, info->name);
            if (!(m->sampler_mask & (1u << in->sampler)) || m->sampler_target[in->sampler] != in->tex_target)
                FAIL("ir %u (%s): sampler %u not declared with this target", i, info->name, in->sampler);
            if (in->op != IR_OP_TEX && (in->flags & (IR_INSTF_TEX_PROJ | IR_INSTF_TEX_BIAS | IR_INSTF_TEX_SHADOW)))
                FAIL("ir %u (%s): proj/bias/shadow only on tex", i, info->name);
            if (in->flags & IR_INSTF_TEX_SHADOW) {
                /* the reference is s0.z of a 1D or 2D lookup; the front end
                 * divides and clamps it itself (design.md 6) */
                if (in->tex_target != IR_TEX_1D && in->tex_target != IR_TEX_2D)
                    FAIL("ir %u (tex): shadow compare on a %s target", i, in->tex_target == IR_TEX_CUBE ? "cube" : "3d");
                if (in->flags & (IR_INSTF_TEX_PROJ | IR_INSTF_TEX_BIAS))
                    FAIL("ir %u (tex): shadow compare with proj or bias", i);
            }
        } else if (in->flags & (IR_INSTF_TEX_PROJ | IR_INSTF_TEX_BIAS | IR_INSTF_TEX_SHADOW)) {
            FAIL("ir %u (%s): texture flags on a non-texture op", i, info->name);
        }
        if (in->op == IR_OP_MOVA && in->round > IR_ROUND_NEAREST) FAIL("ir %u (mova): bad rounding", i);
        if (in->op == IR_OP_KIL || in->op == IR_OP_DSX || in->op == IR_OP_DSY) {
            if (m->stage != 1) FAIL("ir %u (%s): pixel stage only", i, info->name);
        }

        /* control flow structure */
        switch (in->op) {
        case IR_OP_IF: case IR_OP_IFC: case IR_OP_REP: case IR_OP_LOOP:
            if (depth >= sizeof stack) FAIL("ir %u: control flow nested too deep", i);
            stack[depth++] = (u8)in->op;
            break;
        case IR_OP_ELSE:
            if (!depth || (stack[depth - 1] != IR_OP_IF && stack[depth - 1] != IR_OP_IFC))
                FAIL("ir %u: else without if", i);
            stack[depth - 1] = IR_OP_ELSE;
            break;
        case IR_OP_ENDIF:
            if (!depth || (stack[depth - 1] != IR_OP_IF && stack[depth - 1] != IR_OP_IFC && stack[depth - 1] != IR_OP_ELSE))
                FAIL("ir %u: endif without if", i);
            depth--;
            break;
        case IR_OP_ENDREP:
            if (!depth || stack[depth - 1] != IR_OP_REP) FAIL("ir %u: endrep without rep", i);
            depth--;
            break;
        case IR_OP_ENDLOOP:
            if (!depth || stack[depth - 1] != IR_OP_LOOP) FAIL("ir %u: endloop without loop", i);
            depth--;
            break;
        case IR_OP_BREAK: case IR_OP_BREAKC: {
            u32 k, ok = 0;
            for (k = 0; k < depth; k++) if (stack[k] == IR_OP_REP || stack[k] == IR_OP_LOOP) ok = 1;
            if (!ok) FAIL("ir %u: break outside rep/loop", i);
            break;
        }
        case IR_OP_LABEL:
            if (depth) FAIL("ir %u: label inside a block", i);
            if (!main_ended) FAIL("ir %u: label before the main program's ret", i);
            if (nlabels < NV_ARRAY_SIZE(labels_def)) labels_def[nlabels++] = in->label;
            in_sub = 1;
            break;
        case IR_OP_RET:
            if (depth == 0) {
                if (!in_sub) main_ended = 1;
                in_sub = 0;
            }
            break;
        default:
            break;
        }
    }
    if (depth) return sh_diag_set(diag, SH_ERR_IR, ~0u, "unterminated control flow block");
    for (i = 0; i < m->ninst; i++) {
        const struct ir_inst *in = &m->insts[i];
        if (in->op == IR_OP_CALL || in->op == IR_OP_CALLNZ) {
            u32 k, found = 0;
            for (k = 0; k < nlabels; k++) if (labels_def[k] == in->label) found = 1;
            if (!found) FAIL("ir %u (call): label %u not defined", i, in->label);
        }
    }
    return SH_OK;
}
