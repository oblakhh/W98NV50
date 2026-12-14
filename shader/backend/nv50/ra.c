/* SPDX-License-Identifier: MIT */
/*
 * ra.c - register allocation over the scalar LIR.
 *
 * Linear scan in the plain sense: live intervals (straight-line code, so
 * an interval is [first definition, last use]) sorted by start, each given
 * the lowest free register range that does not overlap any already placed
 * interval it is live with. Register blocks (texture operands/results,
 * FP result registers) are intervals of width > 1; the FP result block is
 * pre-placed at $r0 and live until the end.
 *
 * Texture blocks (width 4) start on a multiple of 4, so each is exactly
 * one aligned group of four registers and two fetches in flight never
 * share a group. Mesa's allocator does the same for every vector it
 * places (nv50_ir_util.cpp BitSet::findFreeRange aligns a range of 3-4
 * registers to 4, of 2 to 2: a texture result never crosses an aligned
 * group). Our blocks used to start anywhere ($r1, $r7, $r11, ...): in
 * 3DMark2001's Advanced Pixel Shader water four fetches were in flight in
 * $r11-$r14, $r7-$r10, $r15-$r18 and $r19-$r22, each crossing into the
 * group the next one starts in, and half-warps (exactly 4 quads, never
 * more) came out with a wrong colour now and then; on the G92 a read
 * waits for a fetch only through the group of its first register
 * (shader-gpu: an aligned block read at once was never stale, an
 * unaligned one was; docs/history/hardware-2026-12-13.md 2026-11-08). SH_DEBUG_TEX_UNALIGNED
 * restores the old placement for the comparison in the VM.
 *
 * Positions: instruction i reads its sources at 2i and writes its result
 * at 2i + 1, so a result may reuse a register whose value dies in the same
 * instruction (the hardware reads all sources before writing; the
 * multi-instruction pseudo-ops SEL and KILL are safe under any aliasing,
 * see emit.c).
 *
 * The register count reported is the highest register used + 1, at least
 * 4 (Mesa nv50_program_translate: max_gpr = MAX2(4, ...)); it goes to
 * VP_REG_ALLOC_TEMP / FP_REG_ALLOC_TEMP.
 */
#include "backend/nv50/nv50.h"
#include <stdlib.h>
#include <string.h>

#define POS_END 0x7fffffff

struct item {
    s32 start, end;
    s32 width;
    s32 vreg;         /* >= 0: single vreg; -1: group */
    s32 group;
    s32 base;
};

static int cmp_item(const void *a, const void *b)
{
    const struct item *x = (const struct item *)a, *y = (const struct item *)b;
    if (x->start != y->start) return x->start < y->start ? -1 : 1;
    return x->width > y->width ? -1 : x->width < y->width;
}

int nv50_ra(struct nv50_lir *L, u32 *gpr_count, struct sh_diag *diag)
{
    s32 *vs, *ve;
    struct item *it;
    u32 i, k, n, nit = 0, j;
    s32 tmp[8], maxreg = -1;
    int r = SH_OK;

    vs = (s32 *)malloc((L->nvreg ? L->nvreg : 1) * sizeof(s32));
    ve = (s32 *)malloc((L->nvreg ? L->nvreg : 1) * sizeof(s32));
    it = (struct item *)malloc((L->nvreg + L->ngroup + 1) * sizeof *it);
    if (!vs || !ve || !it) { r = sh_diag_set(diag, SH_ERR_NOMEM, ~0u, "nv50: out of memory"); goto out; }
    for (i = 0; i < L->nvreg; i++) { vs[i] = -1; ve[i] = -1; L->vregs[i].phys = -1; }
    for (i = 0; i < L->ninst; i++) {
        const struct nv50_inst *in = &L->insts[i];
        n = nv50_inst_uses(L, in, tmp, 8);
        for (k = 0; k < n; k++) {
            s32 v = tmp[k], p = (s32)(2 * i);
            if (vs[v] < 0 && L->vregs[v].group < 0) {
                r = sh_diag_set(diag, SH_ERR_IR, ~0u, "nv50: internal error: v%d used before definition", (int)v);
                goto out;
            }
            if (vs[v] < 0) vs[v] = p;
            if (p > ve[v]) ve[v] = p;
        }
        n = nv50_inst_defs(L, in, tmp, 8);
        for (k = 0; k < n; k++) {
            s32 v = tmp[k], p = (s32)(2 * i + 1);
            if (vs[v] < 0 || p < vs[v]) vs[v] = p;
            if (p > ve[v]) ve[v] = p;
        }
    }
    for (i = 0; i < L->nvreg; i++) {
        if (L->vregs[i].group >= 0 || vs[i] < 0) continue;
        it[nit].start = vs[i]; it[nit].end = ve[i]; it[nit].width = 1;
        it[nit].vreg = (s32)i; it[nit].group = -1; it[nit].base = -1;
        nit++;
    }
    for (i = 0; i < L->ngroup; i++) {
        const struct nv50_group *g = &L->groups[i];
        s32 st = POS_END, en = -1;
        for (k = 0; k < g->width; k++) {
            s32 v = g->member[k];
            if (vs[v] < 0) continue;
            if (vs[v] < st) st = vs[v];
            if (ve[v] > en) en = ve[v];
        }
        if (en < 0) continue;                       /* block never used */
        if (g->fixed) en = POS_END;
        it[nit].start = st; it[nit].end = en; it[nit].width = g->width;
        it[nit].vreg = -1; it[nit].group = (s32)i; it[nit].base = g->fixed ? g->base : -1;
        nit++;
    }
    qsort(it, nit, sizeof *it, cmp_item);

    for (i = 0; i < nit; i++) {
        s32 base, step = 1;
        if (it[i].base >= 0) continue;              /* fixed */
        if (it[i].group >= 0 && !(L->debug & SH_DEBUG_TEX_UNALIGNED)) step = 4;   /* texture block: one aligned group */
        for (base = 0; base + it[i].width <= NV50_MAX_GPR; base += step) {
            int ok = 1;
            for (j = 0; j < nit && ok; j++) {
                if (j == i || it[j].base < 0) continue;
                if (it[j].end < it[i].start || it[i].end < it[j].start) continue;   /* not live together */
                if (it[j].base + it[j].width <= base || base + it[i].width <= it[j].base) continue;
                ok = 0;
            }
            if (ok) break;
        }
        if (base + it[i].width > NV50_MAX_GPR) {
            r = sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "nv50: program needs more than %d registers", NV50_MAX_GPR);
            goto out;
        }
        it[i].base = base;
    }
    for (i = 0; i < nit; i++) {
        if (it[i].vreg >= 0) L->vregs[it[i].vreg].phys = it[i].base;
        else {
            struct nv50_group *g = &L->groups[it[i].group];
            g->base = it[i].base;
            for (k = 0; k < g->width; k++) L->vregs[g->member[k]].phys = it[i].base + (s32)k;
        }
        if (it[i].base + it[i].width - 1 > maxreg) maxreg = it[i].base + it[i].width - 1;
    }
    *gpr_count = (u32)(maxreg + 1 < 4 ? 4 : maxreg + 1);
out:
    free(vs);
    free(ve);
    free(it);
    return r;
}
