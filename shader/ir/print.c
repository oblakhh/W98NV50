/* SPDX-License-Identifier: MIT */
/* print.c - stable textual form of the IR (design.md "Printed form"). */
#include "shader.h"
#include "ir/ir.h"
#include <stdio.h>
#include <string.h>

struct pbuf { char *p; u32 len, size; };

static void put(struct pbuf *b, const char *s)
{
    while (*s) {
        if (b->len + 1 < b->size) b->p[b->len] = *s;
        b->len++;
        s++;
    }
    if (b->size) b->p[b->len < b->size ? b->len : b->size - 1] = 0;
}

static void putf(struct pbuf *b, const char *fmt, double v)
{
    char t[48];
    snprintf(t, sizeof t, fmt, v);
    put(b, t);
}

static void puti(struct pbuf *b, const char *fmt, long v)
{
    char t[32];
    snprintf(t, sizeof t, fmt, v);
    put(b, t);
}

static const char comp[4] = { 'x', 'y', 'z', 'w' };

static void put_rel(struct pbuf *b, const struct ir_rel *rel, s32 index, u32 file)
{
    put(b, ir_file_name(file));
    if (rel->file == IR_FILE_NONE) {
        puti(b, "%ld", (long)index);
        return;
    }
    put(b, "[");
    put(b, rel->file == IR_FILE_LOOP ? "aL" : "a0");
    if (rel->file == IR_FILE_ADDR) {
        char t[3];
        t[0] = '.'; t[1] = comp[rel->comp & 3]; t[2] = 0;
        put(b, t);
    }
    if (index) puti(b, "%+ld", (long)index);
    put(b, "]");
}

static void put_src(struct pbuf *b, const struct ir_src *s)
{
    if (s->neg) put(b, (s->file == IR_FILE_CONST_BOOL || s->file == IR_FILE_PRED) ? "!" : "-");
    if (s->abs) put(b, "|");
    if (s->file == IR_FILE_IMM) {
        put(b, "l(");
        putf(b, "%.9g", s->imm[0]); put(b, ", ");
        putf(b, "%.9g", s->imm[1]); put(b, ", ");
        putf(b, "%.9g", s->imm[2]); put(b, ", ");
        putf(b, "%.9g", s->imm[3]); put(b, ")");
    } else if (s->file == IR_FILE_ADDR || s->file == IR_FILE_LOOP || s->file == IR_FILE_PRED) {
        put(b, ir_file_name(s->file));
        if (s->file != IR_FILE_LOOP) puti(b, "%ld", (long)s->index);
    } else {
        put_rel(b, &s->rel, s->index, s->file);
    }
    if (s->abs) put(b, "|");
    switch (s->mod) {
    case IR_SMOD_BIAS: put(b, "_bias"); break;
    case IR_SMOD_BX2:  put(b, "_bx2"); break;
    case IR_SMOD_COMP: put(b, "_comp"); break;
    case IR_SMOD_X2:   put(b, "_x2"); break;
    default: break;
    }
    if (!(s->swz[0] == 0 && s->swz[1] == 1 && s->swz[2] == 2 && s->swz[3] == 3)) {
        char t[6];
        t[0] = '.';
        t[1] = comp[s->swz[0] & 3]; t[2] = comp[s->swz[1] & 3];
        t[3] = comp[s->swz[2] & 3]; t[4] = comp[s->swz[3] & 3];
        t[5] = 0;
        put(b, t);
    }
}

static void put_mask(struct pbuf *b, u32 mask)
{
    char t[6];
    u32 c, n = 1;
    if (mask == 15) return;
    t[0] = '.';
    for (c = 0; c < 4; c++) if (mask & (1u << c)) t[n++] = comp[c];
    t[n] = 0;
    put(b, t);
}

static void put_dst(struct pbuf *b, const struct ir_dst *d)
{
    if (d->file == IR_FILE_ADDR || d->file == IR_FILE_PRED) {
        put(b, ir_file_name(d->file));
        puti(b, "%ld", (long)d->index);
    } else {
        put_rel(b, &d->rel, d->index, d->file);
    }
    put_mask(b, d->mask);
}

static const char *const target_names[IR_TEX_COUNT] = { "none", "1d", "2d", "cube", "3d" };

u32 ir_print_inst(const struct sh_ir_module *m, const struct ir_inst *in, char *buf, u32 size)
{
    struct pbuf b;
    const struct ir_op_info *info = ir_op_info(in->op);
    u32 s;
    (void)m;
    b.p = buf; b.len = 0; b.size = size;
    if (size) buf[0] = 0;
    if (!info) { put(&b, "<bad op>"); return b.len; }

    if (in->flags & IR_INSTF_COISSUE) put(&b, "+");
    if (in->pred.file == IR_FILE_PRED) {
        char t[6];
        put(&b, in->pred.neg ? "(!p0" : "(p0");
        if (!(in->pred.swz[0] == 0 && in->pred.swz[1] == 1 && in->pred.swz[2] == 2 && in->pred.swz[3] == 3)) {
            t[0] = '.';
            t[1] = comp[in->pred.swz[0] & 3]; t[2] = comp[in->pred.swz[1] & 3];
            t[3] = comp[in->pred.swz[2] & 3]; t[4] = comp[in->pred.swz[3] & 3];
            t[5] = 0;
            put(&b, t);
        }
        put(&b, ") ");
    }

    put(&b, info->name);
    if (in->cmp) { put(&b, "_"); put(&b, ir_cmp_name(in->cmp)); }
    if (in->op == IR_OP_MOVA) put(&b, in->round == IR_ROUND_FLOOR ? "_floor" : "_nearest");
    if (info->has_dst) {
        static const char *const shifts[7] = { "_d8", "_d4", "_d2", "", "_x2", "_x4", "_x8" };
        if (in->dst.shift >= -3 && in->dst.shift <= 3) put(&b, shifts[in->dst.shift + 3]);
        if (in->dst.sat) put(&b, "_sat");
        if (in->dst.range > 0.0f) putf(&b, "_clamp%g", in->dst.range);
        if (in->dst.pp) put(&b, "_pp");
    }

    if (in->op == IR_OP_CALL || in->op == IR_OP_CALLNZ || in->op == IR_OP_LABEL) {
        puti(&b, " L%lu", (long)in->label);
    }
    if (info->has_dst) {
        put(&b, " ");
        put_dst(&b, &in->dst);
    }
    for (s = 0; s < in->nsrc; s++) {
        put(&b, (s == 0 && !info->has_dst && in->op != IR_OP_CALLNZ) ? " " : ", ");
        put_src(&b, &in->src[s]);
    }
    if (info->kind == IR_OPK_TEX && in->op != IR_OP_KIL) {
        puti(&b, ", s%lu ", (long)in->sampler);
        put(&b, in->tex_target < IR_TEX_COUNT ? target_names[in->tex_target] : "?");
        if (in->flags & IR_INSTF_TEX_PROJ) put(&b, " proj");
        if (in->flags & IR_INSTF_TEX_BIAS) put(&b, " bias");
        if (in->flags & IR_INSTF_TEX_SHADOW) put(&b, " shadow");
    }
    if (in->origin != IR_ORIGIN_NONE) puti(&b, "  ; @%lu", (long)in->origin);
    return b.len;
}

static const char *const stage_names[2] = { "vs", "ps" };

static void mask_str(u32 mask, char *out)
{
    u32 c, n = 0;
    for (c = 0; c < 4; c++) if (mask & (1u << c)) out[n++] = comp[c];
    if (!n) out[n++] = '-';
    out[n] = 0;
}

static void d3d_reg_str(const struct ir_io *io, char *out)
{
    static const char *const names[] = { "", "v", "t", "oPos", "oFog", "oPts", "oD", "oT", "oC", "oDepth", "o" };
    const char *n = io->d3d_reg < NV_ARRAY_SIZE(names) ? names[io->d3d_reg] : "?";
    if (!io->d3d_reg) { out[0] = 0; return; }
    if (io->d3d_reg == IR_D3D_OPOS || io->d3d_reg == IR_D3D_OFOG || io->d3d_reg == IR_D3D_OPTS || io->d3d_reg == IR_D3D_ODEPTH)
        snprintf(out, 16, " (%s)", n);
    else
        snprintf(out, 16, " (%s%u)", n, (unsigned)io->d3d_index);
}

void ir_print(const struct sh_ir_module *m, void (*out)(const char *line, void *ctx), void *ctx)
{
    char line[512], ib[400];
    u32 i, indent = 0;
    static const char *const src_names[4] = { "d3d", "ffvs", "ffps", "internal" };

    snprintf(line, sizeof line, "; ir v%u %s_%u_%u (%s) ntemp %u",
             (unsigned)m->ir_version, stage_names[m->stage & 1], (unsigned)m->version_major,
             (unsigned)m->version_minor, m->source < 4 ? src_names[m->source] : "?", (unsigned)m->ntemp);
    out(line, ctx);
    for (i = 0; i < m->ninput; i++) {
        const struct ir_io *io = &m->inputs[i];
        char mk[8], dr[16];
        mask_str(io->mask, mk);
        d3d_reg_str(io, dr);
        snprintf(line, sizeof line, "; in%u %s%u .%s%s%s%s%s", i, ir_semantic_name(io->usage), io->usage_index, mk,
                 io->flags & IR_IOF_CENTROID ? " centroid" : "", io->flags & IR_IOF_FLAT ? " flat" : "",
                 io->flags & IR_IOF_SCALAR ? " scalar" : "", dr);
        out(line, ctx);
    }
    for (i = 0; i < m->noutput; i++) {
        const struct ir_io *io = &m->outputs[i];
        char mk[8], dr[16];
        mask_str(io->mask, mk);
        d3d_reg_str(io, dr);
        snprintf(line, sizeof line, "; out%u %s%u .%s%s%s", i, ir_semantic_name(io->usage), io->usage_index, mk,
                 io->flags & IR_IOF_SCALAR ? " scalar" : "", dr);
        out(line, ctx);
    }
    for (i = 0; i < IR_MAX_SAMPLERS; i++) {
        if (!(m->sampler_mask & (1u << i))) continue;
        snprintf(line, sizeof line, "; s%u %s", i, m->sampler_target[i] < IR_TEX_COUNT ? target_names[m->sampler_target[i]] : "?");
        out(line, ctx);
    }
    if (m->const_clamp > 0.0f) {
        snprintf(line, sizeof line, "; const_clamp %g", (double)m->const_clamp);
        out(line, ctx);
    }
    if (m->const_rel_range) {
        snprintf(line, sizeof line, "; const_rel_range %u", (unsigned)m->const_rel_range);
        out(line, ctx);
    }
    for (i = 0; i < m->nfdef; i++) {
        snprintf(line, sizeof line, "; def c%u = (%.9g, %.9g, %.9g, %.9g)", (unsigned)m->fdefs[i].index,
                 (double)m->fdefs[i].v[0], (double)m->fdefs[i].v[1], (double)m->fdefs[i].v[2], (double)m->fdefs[i].v[3]);
        out(line, ctx);
    }
    for (i = 0; i < m->nidef; i++) {
        snprintf(line, sizeof line, "; defi i%u = (%ld, %ld, %ld, %ld)", (unsigned)m->idefs[i].index,
                 (long)m->idefs[i].v[0], (long)m->idefs[i].v[1], (long)m->idefs[i].v[2], (long)m->idefs[i].v[3]);
        out(line, ctx);
    }
    for (i = 0; i < m->nbdef; i++) {
        snprintf(line, sizeof line, "; defb b%u = %s", (unsigned)m->bdefs[i].index, m->bdefs[i].v ? "true" : "false");
        out(line, ctx);
    }
    for (i = 0; i < m->ninst; i++) {
        const struct ir_inst *in = &m->insts[i];
        u32 op = in->op;
        if (op == IR_OP_ELSE || op == IR_OP_ENDIF || op == IR_OP_ENDREP || op == IR_OP_ENDLOOP)
            if (indent) indent--;
        ir_print_inst(m, in, ib, sizeof ib);
        snprintf(line, sizeof line, "%4u  %*s%s", i, (int)(indent * 2), "", ib);
        out(line, ctx);
        if (op == IR_OP_IF || op == IR_OP_IFC || op == IR_OP_ELSE || op == IR_OP_REP || op == IR_OP_LOOP)
            indent++;
    }
}
