/* SPDX-License-Identifier: MIT */
/*
 * lir.c - construction helpers and use/def queries for the scalar LIR
 * (nv50.h).
 */
#include "backend/nv50/nv50.h"
#include "backend/nv50/isa.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int nv50_lir_init(struct nv50_lir *L, u32 stage)
{
    memset(L, 0, sizeof *L);
    L->stage = stage;
    return 0;
}

void nv50_lir_fini(struct nv50_lir *L)
{
    free(L->insts);
    free(L->vregs);
    free(L->groups);
    memset(L, 0, sizeof *L);
}

s32 nv50_vreg_new(struct nv50_lir *L)
{
    struct nv50_vreg *v;
    if (L->nvreg >= NV50_MAX_VREGS) { L->oom = 1; return 0; }
    if (L->nvreg == L->vcap) {
        u32 nc = L->vcap ? L->vcap * 2 : 256;
        struct nv50_vreg *n = (struct nv50_vreg *)realloc(L->vregs, nc * sizeof *n);
        if (!n) { L->oom = 1; return 0; }
        L->vregs = n;
        L->vcap = nc;
    }
    v = &L->vregs[L->nvreg];
    memset(v, 0, sizeof *v);
    v->group = -1;
    v->phys = -1;
    v->defi = -1;
    return (s32)L->nvreg++;
}

s32 nv50_group_new(struct nv50_lir *L, u32 width, int fixed_base)
{
    struct nv50_group *g;
    u32 k;
    if (width > NV50_GROUP_MAX) return -1;          /* caller reports SH_ERR_LIMIT */
    if (L->ngroup == L->gcap) {
        u32 nc = L->gcap ? L->gcap * 2 : 16;
        struct nv50_group *n = (struct nv50_group *)realloc(L->groups, nc * sizeof *n);
        if (!n) { L->oom = 1; return 0; }
        L->groups = n;
        L->gcap = nc;
    }
    g = &L->groups[L->ngroup];
    memset(g, 0, sizeof *g);
    g->width = (u8)width;
    g->fixed = fixed_base >= 0 ? 1 : 0;
    g->base = fixed_base;
    for (k = 0; k < width; k++) {
        s32 v = nv50_vreg_new(L);
        if (L->oom) return 0;
        L->vregs[v].group = (s32)L->ngroup;
        L->vregs[v].gidx = (u8)k;
        g->member[k] = v;
    }
    return (s32)L->ngroup++;
}

struct nv50_inst *nv50_inst_add(struct nv50_lir *L, u32 op)
{
    struct nv50_inst *in;
    u32 k;
    if (L->ninst == L->cap) {
        u32 nc = L->cap ? L->cap * 2 : 256;
        struct nv50_inst *n = (struct nv50_inst *)realloc(L->insts, nc * sizeof *n);
        if (!n) { L->oom = 1; return NULL; }
        L->insts = n;
        L->cap = nc;
    }
    in = &L->insts[L->ninst++];
    memset(in, 0, sizeof *in);
    in->op = (u8)op;
    in->dst = -1;
    in->group = -1;
    in->cc = NV50_CC_ALWAYS;
    for (k = 0; k < 4; k++) in->src[k].v = -1;
    return in;
}

u32 nv50_inst_uses(const struct nv50_lir *L, const struct nv50_inst *in, s32 *out, u32 max)
{
    u32 n = 0, k;
    if (in->op == LOP_NOP) return 0;
    if (in->op == LOP_TEX) {
        const struct nv50_group *g = &L->groups[in->group];
        for (k = 0; k < in->imm && n < max; k++) out[n++] = g->member[k];
        return n;
    }
    for (k = 0; k < in->nsrc && n < max; k++)
        if (in->src[k].v >= 0) out[n++] = in->src[k].v;
    return n;
}

u32 nv50_inst_defs(const struct nv50_lir *L, const struct nv50_inst *in, s32 *out, u32 max)
{
    u32 n = 0, k;
    if (in->op == LOP_NOP) return 0;
    if (in->op == LOP_TEX) {
        const struct nv50_group *g = &L->groups[in->group];
        for (k = 0; k < 4 && n < max; k++) out[n++] = g->member[k];
        return n;
    }
    if (in->dst >= 0 && max) out[n++] = in->dst;
    return n;
}

int nv50_inst_has_side_effect(const struct nv50_inst *in)
{
    return in->op == LOP_STO || in->op == LOP_KILL || in->op == LOP_ARL;
}

void nv50_count_uses(struct nv50_lir *L)
{
    u32 i, k, n;
    s32 tmp[8];
    for (i = 0; i < L->nvreg; i++) { L->vregs[i].ndef = 0; L->vregs[i].nuse = 0; L->vregs[i].defi = -1; }
    for (i = 0; i < L->ninst; i++) {
        const struct nv50_inst *in = &L->insts[i];
        n = nv50_inst_uses(L, in, tmp, 8);
        for (k = 0; k < n; k++) L->vregs[tmp[k]].nuse++;
        n = nv50_inst_defs(L, in, tmp, 8);
        for (k = 0; k < n; k++) { L->vregs[tmp[k]].ndef++; L->vregs[tmp[k]].defi = (s32)i; }
    }
}

static const char *const lop_names[LOP_COUNT] = {
    "nop", "mov", "movi", "ldc", "lda", "interp", "sto", "add", "mul", "mad", "min", "max",
    "set", "and", "or", "shr", "cvt", "rcp", "rsq", "lg2", "ex2", "sin", "cos", "preex2",
    "presin", "sel", "kill", "arl", "tex", "quadop"
};

u32 nv50_lir_print_inst(const struct nv50_lir *L, const struct nv50_inst *in, char *buf, u32 size)
{
    int n;
    u32 k, len;
    if (!size) return 0;
    n = snprintf(buf, size, "%s", in->op < LOP_COUNT ? lop_names[in->op] : "?");
    len = n > 0 ? (u32)n : 0;
    if (in->dst >= 0 && len < size) {
        n = snprintf(buf + len, size - len, " v%d", (int)in->dst);
        if (n > 0) len += (u32)n;
    }
    if (in->op == LOP_TEX && len < size) {
        n = snprintf(buf + len, size - len, " g%d", (int)in->group);
        if (n > 0) len += (u32)n;
    }
    for (k = 0; k < in->nsrc && len < size; k++) {
        n = snprintf(buf + len, size - len, "%s %s%sv%d%s", k || in->dst >= 0 ? "," : "",
                     in->src[k].neg ? "-" : "", in->src[k].abs ? "|" : "",
                     (int)in->src[k].v, in->src[k].abs ? "|" : "");
        if (n > 0) len += (u32)n;
    }
    if (len < size) {
        n = snprintf(buf + len, size - len, " imm=0x%x aux=0x%x cc=%u sub=%u%s",
                     (unsigned)in->imm, (unsigned)in->aux, (unsigned)in->cc, (unsigned)in->sub,
                     in->sat ? " sat" : "");
        if (n > 0) len += (u32)n;
    }
    (void)L;
    if (len >= size) len = size - 1;
    return len;
}
