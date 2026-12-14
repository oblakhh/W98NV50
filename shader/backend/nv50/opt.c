/* SPDX-License-Identifier: MIT */
/*
 * opt.c - the only optimisations the design asks for (docs/architecture.md "Shader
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

/* reads of `from` after instruction i read `to` instead */
static void rename_after(struct nv50_lir *L, u32 i, s32 from, s32 to)
{
    u32 j, q;
    for (j = i + 1; j < L->ninst; j++) {
        struct nv50_inst *u = &L->insts[j];
        if (u->op == LOP_NOP || u->op == LOP_TEX) continue;   /* a TEX reads its own group (MOVs fill it) */
        for (q = 0; q < u->nsrc && q < 4; q++)
            if (u->src[q].v == from) u->src[q].v = to;
    }
}

/* Texture results arrive asynchronously: a read waits for its register,
 * but a fetch's write to a register nothing reads can land after an ALU
 * has reused that register (the GTS 250 gave a different value on each
 * run of such a program, 2026-11-03; sim.c reports the reuse). So a fetch
 * writes only the components read after it, packed from the group base as
 * the mask packs them (envydis atomvec: enabled components take
 * consecutive registers): component k's reads move to the member of its
 * packed position. The mask goes into cc (unused for LOP_TEX). */
static void tex_masks(struct nv50_lir *L)
{
    u32 i, j, k, t, n, q;
    s32 tmp[8];
    for (i = 0; i < L->ninst; i++) {
        struct nv50_inst *in = &L->insts[i];
        const struct nv50_group *g;
        u32 live = 0;
        if (in->op != LOP_TEX) continue;
        g = &L->groups[in->group];
        for (k = 0; k < 4; k++)
            for (j = i + 1; j < L->ninst && !(live & (1u << k)); j++) {
                n = nv50_inst_uses(L, &L->insts[j], tmp, 8);
                for (q = 0; q < n; q++)
                    if (tmp[q] == g->member[k]) {
                        live |= 1u << k;
                        break;
                    }
            }
        if (!live) live = 1;     /* dce keeps a fetch only for a result that is read */
        for (k = 0, t = 0; k < 4; k++) {
            if (!(live & (1u << k))) continue;
            if (k != t) rename_after(L, i, g->member[k], g->member[t]);
            t++;
        }
        in->cc = (u8)live;
    }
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
    tex_masks(L);
    nv50_count_uses(L);
    free(repl);
    free(live);
}
