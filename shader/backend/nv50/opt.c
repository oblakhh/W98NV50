/*
 * opt.c - the only optimisations the design asks for (DESIGN.md "Shader
 * pipeline", stage 4): copy propagation and dead-code removal, plus
 * coalescing of copies into register blocks (texture operands, FP result
 * registers) so that the value is computed in place instead of moved.
 *
 * Straight-line code only: one backward liveness pass is exact.
 */
#include "backend/nv50/nv50.h"
#include <stdlib.h>
#include <string.h>

static int plain_mov(const struct nv50_inst *in)
{
    return in->op == LOP_MOV && !in->src[0].neg && !in->src[0].abs && !in->sat;
}

static s32 resolve(s32 *repl, s32 v)
{
    s32 r = v;
    while (repl[r] >= 0) r = repl[r];
    while (repl[v] >= 0) { s32 n = repl[v]; repl[v] = r; v = n; }
    return r;
}

static void copy_propagate(struct nv50_lir *L, s32 *repl)
{
    u32 i, k;
    for (i = 0; i < L->nvreg; i++) repl[i] = -1;
    for (i = 0; i < L->ninst; i++) {
        struct nv50_inst *in = &L->insts[i];
        for (k = 0; k < in->nsrc; k++)
            if (in->src[k].v >= 0) in->src[k].v = resolve(repl, in->src[k].v);
        if (plain_mov(in) && L->vregs[in->dst].group < 0) {
            s32 s = in->src[0].v;
            /* a block member may be copied out once its block is final
             * (after the texture instruction that defines it) */
            if (L->vregs[s].group >= 0 && !(L->vregs[s].defi >= 0 && (u32)L->vregs[s].defi < i))
                continue;
            repl[in->dst] = s;
            in->op = LOP_NOP;
        }
    }
}

static void dce(struct nv50_lir *L, u8 *live)
{
    s32 i;
    u32 k, n, g;
    s32 tmp[8];
    memset(live, 0, L->nvreg);
    for (g = 0; g < L->ngroup; g++)
        if (L->groups[g].fixed)
            for (k = 0; k < L->groups[g].width; k++) live[L->groups[g].member[k]] = 1;
    for (i = (s32)L->ninst - 1; i >= 0; i--) {
        struct nv50_inst *in = &L->insts[i];
        int need = nv50_inst_has_side_effect(in);
        if (in->op == LOP_NOP) continue;
        n = nv50_inst_defs(L, in, tmp, 8);
        for (k = 0; k < n; k++) if (live[tmp[k]]) need = 1;
        if (!need) { in->op = LOP_NOP; continue; }
        for (k = 0; k < n; k++) live[tmp[k]] = 0;
        n = nv50_inst_uses(L, in, tmp, 8);
        for (k = 0; k < n; k++) live[tmp[k]] = 1;
    }
}

/* mov member, s  with s used once and defined by a plain instruction:
 * define the member directly */
static void coalesce(struct nv50_lir *L)
{
    u32 i;
    nv50_count_uses(L);
    for (i = 0; i < L->ninst; i++) {
        struct nv50_inst *in = &L->insts[i], *def;
        s32 s, di;
        if (!plain_mov(in) || L->vregs[in->dst].group < 0) continue;
        s = in->src[0].v;
        if (L->vregs[s].group >= 0 || L->vregs[s].nuse != 1 || L->vregs[s].ndef != 1) continue;
        di = L->vregs[s].defi;
        if (di < 0 || (u32)di >= i) continue;
        def = &L->insts[di];
        if (def->op == LOP_TEX || def->dst != s) continue;
        def->dst = in->dst;
        in->op = LOP_NOP;
        L->vregs[in->dst].defi = di;
    }
}

static void compact(struct nv50_lir *L)
{
    u32 i, n = 0;
    for (i = 0; i < L->ninst; i++)
        if (L->insts[i].op != LOP_NOP) L->insts[n++] = L->insts[i];
    L->ninst = n;
}

void nv50_opt(struct nv50_lir *L)
{
    s32 *repl;
    u8 *live;
    if (!L->nvreg) return;
    repl = (s32 *)malloc(L->nvreg * sizeof *repl);
    live = (u8 *)malloc(L->nvreg);
    if (!repl || !live) { free(repl); free(live); return; }  /* optimisation is optional */
    nv50_count_uses(L);
    copy_propagate(L, repl);
    dce(L, live);
    compact(L);
    coalesce(L);
    dce(L, live);
    compact(L);
    nv50_count_uses(L);
    free(repl);
    free(live);
}
