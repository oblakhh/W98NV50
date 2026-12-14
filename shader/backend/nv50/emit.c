/* SPDX-License-Identifier: MIT */
/*
 * emit.c - scalar LIR -> NV50 machine code, long (64-bit) forms only.
 * Encodings and their sources: isa.h. Every non-control instruction gets
 * the "always" predicate (Mesa emitFlagsRd: 0x0780) unless it is one of
 * the predicated movs of a select.
 *
 * Pseudo-ops:
 *   SEL d = (a cc b) ? t : f  ->  set $c0 # cc f32 a b ; mov d, t (lg $c0) ; mov d, f (e $c0)
 *   KILL (a cc b)             ->  set $c0 # cc f32 a b ; discard (lg $c0)
 * The condition convention (set writes 0xffffffff for true and $c from its
 * result; "lg" = true, "e" = false) is Mesa's: NV50LoweringPreSSA::handleSLCT
 * (mov ... setPredicate(CC_NE / CC_EQ, pred) after a set to flags) and
 * emitCondCode (CC_NE -> 0x5, CC_EQ -> 0x2). Both sequences are correct for
 * any register aliasing: the set reads a and b first and only writes $c0,
 * and the two movs write disjoint lanes.
 *
 * The program ends with the exit flag on its last long normal
 * instruction (Mesa replaceExitWithModifier) or, if that one cannot carry
 * it (immediate form, control instruction, predicated, a quadop, whose
 * exit flag nothing has tried), an "exit nop".
 */
#include "backend/nv50/nv50.h"
#include "backend/nv50/isa.h"
#include <stdlib.h>
#include <string.h>

struct em {
    const struct nv50_lir *L;
    u32 *w;
    u32 n, cap;
    int oom;
    u32 npend;                  /* texture fetches not waited for: registers first..last */
    struct { u32 first, last; } pend[16];
};

static void out2(struct em *e, u32 w0, u32 w1)
{
    if (e->n + 2 > e->cap) {
        u32 nc = e->cap ? e->cap * 2 : 128;
        u32 *p = (u32 *)realloc(e->w, nc * sizeof *p);
        if (!p) { e->oom = 1; return; }
        e->w = p;
        e->cap = nc;
    }
    e->w[e->n++] = w0;
    e->w[e->n++] = w1;
}

static u32 R(const struct em *e, s32 v) { return (u32)e->L->vregs[v].phys; }

/* modifiers of the first / second source in the lfm1 / lfm2 layout
 * (min, max, set, sfu, pre-ops): neg bits 26 / 27, abs bits 20 / 19 */
static u32 mods12(const struct nv50_inst *in)
{
    u32 w1 = 0;
    if (in->src[0].neg) w1 |= NV50_W1_NEG1;
    if (in->src[0].abs) w1 |= NV50_W1_ABS1;
    if (in->nsrc > 1 && in->src[1].neg) w1 |= NV50_W1_NEG2;
    if (in->nsrc > 1 && in->src[1].abs) w1 |= NV50_W1_ABS2;
    return w1;
}

static void emit_cvt(struct em *e, u32 kind, u32 d, u32 s, u32 neg, u32 abs, u32 sat)
{
    u32 w1;
    switch (kind) {
    case NV50_CVTK_FLOOR:     w1 = NV50_CVT_F32_F32_INT | NV50_CVT_RM; break;
    case NV50_CVTK_F2I_FLOOR: w1 = NV50_CVT_S32_F32 | NV50_CVT_RM; break;
    case NV50_CVTK_U2F:       w1 = NV50_CVT_F32_U32; break;
    case NV50_CVTK_S2F:       w1 = NV50_CVT_F32_S32; break;
    default:                  w1 = NV50_CVT_F32_F32; break;
    }
    if (neg) w1 |= NV50_W1_CVT_NEG;
    if (abs) w1 |= NV50_W1_CVT_ABS;
    if (sat) w1 |= NV50_W1_CVT_SAT;
    out2(e, NV50_CVT_W0 | NV50_DST(d) | NV50_SRC1(s), w1 | NV50_W1_PRED_ALWAYS);
}

static void emit_set_c0(struct em *e, const struct nv50_inst *in)
{
    out2(e, NV50_FSET_W0 | NV50_W0_DST_BUCKET | NV50_SRC1(R(e, in->src[0].v)) | NV50_SRC2(R(e, in->src[1].v)),
         NV50_FSET_W1 | NV50_FSET_W1_CC(in->cc) | mods12(in) | NV50_W1_CDST(0) | NV50_W1_DST_TYPE |
         NV50_W1_PRED_ALWAYS);
}

static void emit_inst(struct em *e, const struct nv50_inst *in)
{
    u32 d = in->dst >= 0 ? R(e, in->dst) : 0;
    u32 a = in->nsrc > 0 && in->src[0].v >= 0 ? R(e, in->src[0].v) : 0;
    u32 b = in->nsrc > 1 && in->src[1].v >= 0 ? R(e, in->src[1].v) : 0;
    u32 c = in->nsrc > 2 && in->src[2].v >= 0 ? R(e, in->src[2].v) : 0;
    u32 al = NV50_W1_PRED_ALWAYS;
    switch (in->op) {
    case LOP_NOP:
        break;
    case LOP_MOV:
        if (in->src[0].neg || in->src[0].abs || in->sat) {
            emit_cvt(e, NV50_CVTK_F2F, d, a, in->src[0].neg, in->src[0].abs, in->sat);
            break;
        }
        if (d == a) break;
        out2(e, NV50_MOV_W0 | NV50_DST(d) | NV50_SRC1(a), NV50_MOV_W1 | al);
        break;
    case LOP_MOVI:
        out2(e, NV50_MOVI_W0 | NV50_DST(d) | ((in->imm & 0x3fu) << 16), NV50_W1_IMM | ((in->imm >> 6) << 2));
        break;
    case LOP_LDC:
        out2(e, NV50_LDC_W0 | NV50_DST(d) | ((in->aux >> 2) << 9) | NV50_W0_AREG(in->arel),
             NV50_LDC_W1 | NV50_LDC_W1_CB(in->sub) | NV50_W1_AREG(in->arel) | al);
        break;
    case LOP_LDA:
        out2(e, NV50_LDA_W0 | NV50_DST(d) | ((in->aux >> 2) << 9), NV50_LDA_W1 | al);
        break;
    case LOP_INTERP: {
        u32 mode = in->sub & 0x7f, w0 = NV50_INTERP_W0 | NV50_DST(d) | ((in->aux >> 2) << 16), w1;
        w1 = mode == NV50_INTERP_PERSP ? NV50_INTERP_W1_PERSP :
             mode == NV50_INTERP_FLAT ? NV50_INTERP_W1_FLAT : NV50_INTERP_W1_LINEAR;
        if (mode == NV50_INTERP_PERSP) w0 |= NV50_SRC1(a);
        if (in->sub & 0x80) w1 |= 0x00010000u;      /* [g80] interp "cent": word 1 bit 16 */
        out2(e, w0, w1 | al);
        break;
    }
    case LOP_STO:
        out2(e, NV50_STO_W0 | ((in->aux >> 2) << 9), NV50_STO_W1 | NV50_W1_SRC3(a) | al);
        break;
    case LOP_ADD:
        out2(e, NV50_FADD_W0 | NV50_DST(d) | NV50_SRC1(a),
             NV50_FADD_W1 | NV50_W1_SRC3(b) | (in->src[0].neg ? NV50_W1_NEG1 : 0) |
             (in->src[1].neg ? NV50_W1_NEG2 : 0) | (in->sat ? NV50_W1_SAT_ADD : 0) | al);
        break;
    case LOP_MUL:
        out2(e, NV50_FMUL_W0 | NV50_DST(d) | NV50_SRC1(a) | NV50_SRC2(b),
             NV50_FMUL_W1 | ((in->src[0].neg ^ in->src[1].neg) ? NV50_W1_NEG2 : 0) | al);
        break;
    case LOP_MAD:
        out2(e, NV50_FMAD_W0 | NV50_DST(d) | NV50_SRC1(a) | NV50_SRC2(b),
             NV50_FMAD_W1 | NV50_W1_SRC3(c) | ((in->src[0].neg ^ in->src[1].neg) ? NV50_W1_NEG1 : 0) |
             (in->src[2].neg ? NV50_W1_NEG2 : 0) | (in->sat ? NV50_W1_SAT_ADD : 0) | al);
        break;
    case LOP_MIN: case LOP_MAX:
        out2(e, NV50_FMAX_W0 | NV50_DST(d) | NV50_SRC1(a) | NV50_SRC2(b),
             (in->op == LOP_MIN ? NV50_FMIN_W1 : NV50_FMAX_W1) | mods12(in) | al);
        break;
    case LOP_SET:
        out2(e, NV50_FSET_W0 | NV50_DST(d) | NV50_SRC1(a) | NV50_SRC2(b),
             NV50_FSET_W1 | NV50_FSET_W1_CC(in->cc) | mods12(in) | al);
        break;
    case LOP_AND: case LOP_OR:
        out2(e, NV50_LOGOP_W0 | NV50_DST(d) | NV50_SRC1(a) | NV50_SRC2(b),
             NV50_LOGOP_W1 | ((in->op == LOP_OR ? NV50_LOGOP_OR : NV50_LOGOP_AND) << 14) | al);
        break;
    case LOP_SHR:
        out2(e, NV50_SHR_W0 | NV50_DST(d) | NV50_SRC1(a) | ((in->imm & 0x7fu) << 16), NV50_SHR_W1 | al);
        break;
    case LOP_CVT:
        emit_cvt(e, in->sub, d, a, in->src[0].neg, in->src[0].abs, in->sat);
        break;
    case LOP_RCP: case LOP_RSQ: case LOP_LG2: {
        u32 w1 = in->op == LOP_RCP ? NV50_RCP_W1 : in->op == LOP_RSQ ? NV50_RSQ_W1 : NV50_LG2_W1;
        out2(e, NV50_SFU_W0 | NV50_DST(d) | NV50_SRC1(a), w1 | mods12(in) | al);
        break;
    }
    case LOP_EX2: case LOP_SIN: case LOP_COS: {
        u32 w1 = in->op == LOP_EX2 ? NV50_EX2_W1 : in->op == LOP_SIN ? NV50_SIN_W1 : NV50_COS_W1;
        if (in->op == LOP_EX2 && in->sat) w1 |= NV50_W1_SAT_EX2;
        out2(e, NV50_SFU_W0 | NV50_DST(d) | NV50_SRC1(a), w1 | al);
        break;
    }
    case LOP_PREEX2: case LOP_PRESIN:
        out2(e, NV50_PRE_W0 | NV50_DST(d) | NV50_SRC1(a),
             (in->op == LOP_PREEX2 ? NV50_PREEX2_W1 : NV50_PRESIN_W1) | mods12(in) | al);
        break;
    case LOP_SEL: {
        u32 t = R(e, in->src[2].v), f = R(e, in->src[3].v);
        emit_set_c0(e, in);
        if (t != d) out2(e, NV50_MOV_W0 | NV50_DST(d) | NV50_SRC1(t), NV50_MOV_W1 | NV50_W1_PRED(NV50_CC_LG, 0));
        if (f != d) out2(e, NV50_MOV_W0 | NV50_DST(d) | NV50_SRC1(f), NV50_MOV_W1 | NV50_W1_PRED(NV50_CC_E, 0));
        break;
    }
    case LOP_KILL:
        emit_set_c0(e, in);
        out2(e, NV50_DISCARD_W0, NV50_W1_PRED(NV50_CC_LG, 0));
        break;
    case LOP_ARL:
        out2(e, NV50_ARL_W0 | ((in->aux & 7u) << 2) | NV50_SRC1(a) | ((in->imm & 0xfu) << 16), NV50_ARL_W1 | al);
        break;
    case LOP_TEX: {
        const struct nv50_group *g = &e->L->groups[in->group];
        u32 kind = in->sub & 0xf, unit = in->aux & 0x1f;
        u32 mask = in->cc ? in->cc : 0xfu;                             /* opt.c tex_masks */
        u32 w0 = NV50_TEX_W0 | NV50_DST((u32)g->base) | (unit << 9) | (unit << 17) |
                 (((in->imm - 1) & 3u) << 22) | ((mask & 3u) << 25);    /* mask .xy */
        u32 w1 = ((mask & 0xcu) << 12) | al;                            /* mask .zw */
        if (in->sub & NV50_TEXF_CUBE) w0 |= NV50_TEX_W0_CUBE;
        w1 |= kind == NV50_TEXK_BIAS ? NV50_TEX_W1_BIAS : kind == NV50_TEXK_LOD ? NV50_TEX_W1_LOD : NV50_TEX_W1_AUTO;
        out2(e, w0, w1);
        break;
    }
    case LOP_QUADOP:
        out2(e, NV50_QUADOP_W0 | NV50_DST(d) | NV50_SRC1(a) | ((u32)(in->sub & 7u) << 16) | NV50_QUADOP_W0_OPS(in->imm),
             NV50_QUADOP_W1 | NV50_QUADOP_W1_OPS(in->imm) | NV50_W1_SRC3(a) | al);
        break;
    default:
        break;
    }
}

/* A read waits for a texture fetch only if it reads the fetch's first
 * destination register (then all its results are there); a read of
 * another of its registers before that gets the old value, and a write may
 * be overwritten by the fetch later (GTS 250, docs/history/hardware-2026-12-13.md
 * 2026-11-03: shader-gpu nv50 random 2217 read .w as the value its
 * previous run had left). So before the first instruction that reads or
 * writes a register of a fetch not waited for, without reading its first
 * register, comes "mov b32 # $rfirst" (bit bucket destination: [mesa]
 * setDst), which waits. sim.c reports a stale read. */
static void tex_wait(struct em *e, const struct nv50_inst *in)
{
    s32 u[8], d[8];
    u32 nu = nv50_inst_uses(e->L, in, u, 8), nd = nv50_inst_defs(e->L, in, d, 8), k = 0, j;
    while (k < e->npend) {
        u32 first = e->pend[k].first, last = e->pend[k].last;
        int reads_first = 0, touches = 0;
        for (j = 0; j < nu; j++) {
            u32 r = R(e, u[j]);
            if (r == first && in->op != LOP_TEX) reads_first = 1;   /* an ALU operand read; a fetch's own read is not known to wait */
            if (r >= first && r <= last) touches = 1;
        }
        for (j = 0; j < nd; j++) {
            u32 r = R(e, d[j]);
            if (r >= first && r <= last) touches = 1;
        }
        if (!reads_first && !touches) { k++; continue; }
        if (!reads_first)
            out2(e, NV50_MOV_W0 | NV50_W0_DST_BUCKET | NV50_SRC1(first),
                 NV50_MOV_W1 | NV50_W1_DST_TYPE | NV50_W1_PRED_ALWAYS);
        e->pend[k] = e->pend[--e->npend];
    }
    if (in->op == LOP_TEX && e->npend < 16) {
        u32 mask = in->cc ? in->cc : 0xfu, n = 0;
        for (j = 0; j < 4; j++) n += (mask >> j) & 1u;
        e->pend[e->npend].first = (u32)e->L->groups[in->group].base;
        e->pend[e->npend].last = e->pend[e->npend].first + n - 1u;
        e->npend++;
    }
}

int nv50_emit(const struct nv50_lir *L, u32 **code, u32 *nwords, struct sh_diag *diag)
{
    struct em e;
    u32 i;
    memset(&e, 0, sizeof e);
    e.L = L;
    for (i = 0; i < L->ninst; i++) {
        tex_wait(&e, &L->insts[i]);
        emit_inst(&e, &L->insts[i]);
        if (L->insts[i].op == LOP_TEX && (L->debug & SH_DEBUG_TEX_WAIT)) {
            /* bisecting aid: nothing runs while a fetch is in flight */
            u32 first = (u32)L->groups[L->insts[i].group].base;
            out2(&e, NV50_MOV_W0 | NV50_W0_DST_BUCKET | NV50_SRC1(first), NV50_MOV_W1 | NV50_W1_DST_TYPE | NV50_W1_PRED_ALWAYS);
            if (e.npend && e.pend[e.npend - 1].first == first) e.npend--;   /* tex_wait recorded it last */
        }
    }
    /* exit */
    if (e.n >= 2) {
        u32 w0 = e.w[e.n - 2], w1 = e.w[e.n - 1];
        int quad = (w0 & 0xf0000003u) == NV50_QUADOP_W0 && (w1 & 0xe0000000u) == NV50_QUADOP_W1;
        if ((w0 & 3u) == 1u && (w1 & 3u) == 0u && ((w1 >> 7) & 0x1fu) == NV50_CC_ALWAYS && !quad)
            e.w[e.n - 1] |= NV50_W1_EXIT;
        else
            out2(&e, NV50_NOP_W0, NV50_NOP_W1 | NV50_W1_PRED_ALWAYS | NV50_W1_EXIT);
    } else {
        out2(&e, NV50_NOP_W0, NV50_NOP_W1 | NV50_W1_PRED_ALWAYS | NV50_W1_EXIT);
    }
    if (e.oom) { free(e.w); return sh_diag_set(diag, SH_ERR_NOMEM, ~0u, "nv50: out of memory"); }
    *code = e.w;
    *nwords = e.n;
    return SH_OK;
}
