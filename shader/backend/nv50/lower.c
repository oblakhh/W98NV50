/* SPDX-License-Identifier: MIT */
/*
 * lower.c - vec4 IR -> scalar LIR.
 *
 * Every IR instruction becomes scalar operations per written component,
 * with the semantics of shader/ir/design.md made explicit:
 *
 *   - swizzles are resolved at the source (one scalar value per position);
 *   - source abs / neg use the hardware modifiers where the instruction has
 *     them (min, max, set, rcp, rsqrt, lg2, pre-ops, cvt: abs and neg;
 *     add, mul, mad: neg only), otherwise a "cvt f32 f32" applies them;
 *   - source mod (bias / bx2 / comp / x2) costs one add or mad;
 *   - result shift is a mul by 2^shift, sat the hardware saturate of add /
 *     mad (folded into the producing add / mad, else an add.sat of -0.0),
 *     the ps 1.x range clamp a max + min pair;
 *   - macro ops are expanded exactly as ir/design.md section 6 defines them.
 *
 * Virtual registers are single-assignment except for register blocks
 * (texture operands/results, FP result registers), which opt.c and ra.c
 * treat as units. Inputs, constants and immediates are loaded at their
 * first use; the program is straight-line, so the first use dominates
 * every later one. (Control flow will need these loads in the entry block
 * or per-block memoisation; see design.md section 7.)
 */
#include "backend/nv50/nv50.h"
#include "backend/nv50/isa.h"
#include <stdlib.h>
#include <string.h>

struct val { s32 v; u8 neg, abs; };

#define MAX_IMM 256

struct lw {
    const struct sh_ir_module *m;
    const struct sh_nv50_info *info;
    const struct nv50_io_layout *lay;
    struct nv50_lir *L;
    struct sh_diag *diag;
    int err;
    s32 *temp;                         /* ntemp * 4 */
    s32 out[IR_MAX_IO][4];
    s32 in[IR_MAX_IO][4];
    s32 *cmemo;                        /* user c-space, index * 4 + comp */
    u32 ncmemo;
    s32 bememo[IR_MAX_AUX * 4];
    u32 immbits[MAX_IMM];
    s32 immv[MAX_IMM];
    u32 nimm;
    s32 wreg;                          /* FP: w = rcp(interp(position.w)) */
    u32 addr_written;                  /* $a1..$a4 written (a0.xyzw) */
    /* per IR instruction */
    u32 first;                         /* LIR index where this IR instruction starts */
    struct val memo[IR_MAX_SRC][4];
    u8 memo_ok[IR_MAX_SRC][4];
    s32 fin_raw[8], fin_out[8];
    u32 nfin;
};

static int fail(struct lw *w, int code, const char *what)
{
    if (!w->err) w->err = sh_diag_set(w->diag, code, ~0u, "nv50: %s", what);
    return w->err;
}

static struct val V(s32 v) { struct val x; x.v = v; x.neg = 0; x.abs = 0; return x; }
static struct val VN(struct val x) { x.neg = (u8)!x.neg; return x; }

/* which source modifiers an op encodes natively (see isa.h) */
static void mod_caps(u32 op, u32 s, int *can_neg, int *can_abs)
{
    *can_neg = 0; *can_abs = 0;
    switch (op) {
    case LOP_ADD: case LOP_MUL: case LOP_MAD:
        *can_neg = 1; break;
    case LOP_MIN: case LOP_MAX: case LOP_SET: case LOP_RCP: case LOP_RSQ: case LOP_LG2:
    case LOP_PREEX2: case LOP_PRESIN: case LOP_CVT: case LOP_KILL:
        *can_neg = 1; *can_abs = 1; break;
    case LOP_SEL:
        if (s < 2) { *can_neg = 1; *can_abs = 1; }
        break;
    default:
        break;
    }
}

static struct nv50_inst *add(struct lw *w, u32 op)
{
    struct nv50_inst *in = nv50_inst_add(w->L, op);
    if (!in) fail(w, SH_ERR_NOMEM, "out of memory");
    return in;
}

static s32 newv(struct lw *w)
{
    s32 v = nv50_vreg_new(w->L);
    if (w->L->oom) { fail(w, SH_ERR_NOMEM, "out of memory"); return 0; }
    return v;
}

static void set_def(struct lw *w, s32 v)
{
    w->L->vregs[v].defi = (s32)w->L->ninst - 1;
}

/* cvt f32 f32 with the pending modifiers */
static struct val materialise(struct lw *w, struct val x)
{
    struct nv50_inst *in;
    s32 d;
    if (!x.neg && !x.abs) return x;
    d = newv(w);
    in = add(w, LOP_CVT);
    if (!in) return V(0);
    in->sub = NV50_CVTK_F2F;
    in->dst = d;
    in->nsrc = 1;
    in->src[0].v = x.v; in->src[0].neg = x.neg; in->src[0].abs = x.abs;
    set_def(w, d);
    return V(d);
}

static struct val legal(struct lw *w, u32 op, u32 s, struct val x)
{
    int cn, ca;
    mod_caps(op, s, &cn, &ca);
    if ((x.neg && !cn) || (x.abs && !ca)) return materialise(w, x);
    return x;
}

/* generic builder: dst = op(srcs) */
static s32 build(struct lw *w, u32 op, u32 nsrc, const struct val *s, u32 cc, u32 sub)
{
    struct val f[4];
    struct nv50_inst *in;
    s32 d;
    u32 k;
    if (w->err) return 0;
    for (k = 0; k < nsrc; k++) f[k] = legal(w, op, k, s[k]);
    d = newv(w);
    in = add(w, op);
    if (!in) return 0;
    in->dst = d;
    in->nsrc = (u8)nsrc;
    in->cc = (u8)cc;
    in->sub = (u8)sub;
    for (k = 0; k < nsrc; k++) { in->src[k].v = f[k].v; in->src[k].neg = f[k].neg; in->src[k].abs = f[k].abs; }
    set_def(w, d);
    return d;
}

static s32 op1(struct lw *w, u32 op, struct val a) { return build(w, op, 1, &a, NV50_CC_ALWAYS, 0); }
static s32 op2(struct lw *w, u32 op, struct val a, struct val b)
{
    struct val s[2]; s[0] = a; s[1] = b;
    return build(w, op, 2, s, NV50_CC_ALWAYS, 0);
}
static s32 op3(struct lw *w, u32 op, struct val a, struct val b, struct val c)
{
    struct val s[3]; s[0] = a; s[1] = b; s[2] = c;
    return build(w, op, 3, s, NV50_CC_ALWAYS, 0);
}
static s32 cvt(struct lw *w, u32 kind, struct val a) { return build(w, LOP_CVT, 1, &a, NV50_CC_ALWAYS, kind); }
static s32 set(struct lw *w, u32 cc, struct val a, struct val b)
{
    struct val s[2]; s[0] = a; s[1] = b;
    return build(w, LOP_SET, 2, s, cc, 0);
}
static s32 sel(struct lw *w, u32 cc, struct val a, struct val b, struct val t, struct val f)
{
    struct val s[4]; s[0] = a; s[1] = b; s[2] = t; s[3] = f;
    return build(w, LOP_SEL, 4, s, cc, 0);
}

static s32 immbits(struct lw *w, u32 bits)
{
    struct nv50_inst *in;
    u32 k;
    s32 d;
    for (k = 0; k < w->nimm; k++) if (w->immbits[k] == bits) return w->immv[k];
    d = newv(w);
    in = add(w, LOP_MOVI);
    if (!in) return 0;
    in->dst = d;
    in->imm = bits;
    set_def(w, d);
    if (w->nimm < MAX_IMM) { w->immbits[w->nimm] = bits; w->immv[w->nimm] = d; w->nimm++; }
    return d;
}

static u32 fbits(float f)
{
    u32 b;
    memcpy(&b, &f, 4);
    return b;
}

static struct val imm(struct lw *w, float f) { return V(immbits(w, fbits(f))); }

/* sfu helpers */
static s32 ex2(struct lw *w, struct val x) { return op1(w, LOP_EX2, V(op1(w, LOP_PREEX2, x))); }

/* ------------------------------------------------------------- operands */

static s32 ldc(struct lw *w, u32 space, u32 byteoff, u32 arel)
{
    struct nv50_inst *in;
    s32 d;
    if (byteoff / 4 > NV50_LDC_OFF_MAX) { fail(w, SH_ERR_LIMIT, "constant offset beyond the c-space"); return 0; }
    d = newv(w);
    in = add(w, LOP_LDC);
    if (!in) return 0;
    in->dst = d;
    in->sub = (u8)space;
    in->aux = byteoff;
    in->arel = (u8)arel;
    set_def(w, d);
    return d;
}

static s32 load_input(struct lw *w, u32 k, u32 c)
{
    const struct sh_ir_module *m = w->m;
    struct nv50_inst *in;
    u32 addr;
    s32 d;
    if (k >= IR_MAX_IO) { fail(w, SH_ERR_IR, "input slot out of range"); return 0; }
    if (w->in[k][c] >= 0) return w->in[k][c];
    addr = w->lay->in_addr[k][c];
    if (addr == 0xffffu) { fail(w, SH_ERR_IR, "input component read but not in the input mask"); return 0; }
    if (m->stage == SH_STAGE_VERTEX) {
        if (addr / 4 > NV50_LDA_OFF_MAX) { fail(w, SH_ERR_LIMIT, "vertex attribute address"); return 0; }
        d = newv(w);
        in = add(w, LOP_LDA);
        if (!in) return 0;
        in->dst = d;
        in->aux = addr;
        set_def(w, d);
    } else {
        u32 flat = (m->inputs[k].flags & IR_IOF_FLAT) != 0;
        /* the fragment position (window x y z, 1 / w) is interpolated
         * linearly without the perspective multiply (Mesa
         * nv50_ir_lowering_nv50.cpp handleRDSV SV_POSITION: mkInterp(
         * NV50_IR_INTERP_LINEAR)) */
        u32 linear = m->inputs[k].usage == IR_SEM_POSITION;
        if (addr / 4 > NV50_INTERP_OFF_MAX) { fail(w, SH_ERR_LIMIT, "interpolant address"); return 0; }
        if (!flat && !linear && w->wreg < 0) {
            /* w for perspective correction: Mesa (Converter::run, fragment
             * programs) interpolates position.w linearly and takes rcp. */
            s32 t = newv(w);
            in = add(w, LOP_INTERP);
            if (!in) return 0;
            in->dst = t;
            in->sub = NV50_INTERP_LINEAR;
            in->aux = w->lay->posw_addr;
            set_def(w, t);
            w->wreg = op1(w, LOP_RCP, V(t));
        }
        d = newv(w);
        in = add(w, LOP_INTERP);
        if (!in) return 0;
        in->dst = d;
        in->aux = addr;
        in->sub = (u8)(flat ? NV50_INTERP_FLAT : linear ? NV50_INTERP_LINEAR : NV50_INTERP_PERSP);
        if (!flat && !linear) { in->nsrc = 1; in->src[0].v = w->wreg; }
        if (!flat && !linear && (m->inputs[k].flags & IR_IOF_CENTROID)) in->sub |= 0x80;   /* centroid */
        set_def(w, d);
    }
    w->in[k][c] = d;
    return d;
}

static s32 fetch_comp(struct lw *w, const struct ir_src *s, u32 comp)
{
    s32 v;
    switch (s->file) {
    case IR_FILE_TEMP:
        if (s->rel.file != IR_FILE_NONE) { fail(w, SH_ERR_UNSUPPORTED, "relative temp access"); return 0; }
        if (s->index < 0 || (u32)s->index >= w->m->ntemp) { fail(w, SH_ERR_IR, "temp index"); return 0; }
        v = w->temp[s->index * 4 + (s32)comp];
        if (v < 0) {
            /* ir/design.md section 7: sm1 temps are written before they are
             * read; other front ends get zero-initialised temps */
            v = immbits(w, 0);
            w->temp[s->index * 4 + (s32)comp] = v;
        }
        return v;
    case IR_FILE_INPUT:
        if (s->rel.file != IR_FILE_NONE) { fail(w, SH_ERR_UNSUPPORTED, "relative input access"); return 0; }
        return load_input(w, (u32)s->index, comp);
    case IR_FILE_IMM:
        return immbits(w, fbits(s->imm[comp]));
    case IR_FILE_CONST:
        if (s->rel.file == IR_FILE_ADDR) {
            if (s->index < 0) { fail(w, SH_ERR_UNSUPPORTED, "negative base of a relative constant read"); return 0; }
            if (!(w->addr_written & (1u << (s->rel.comp & 3)))) { fail(w, SH_ERR_IR, "a0 read before mova"); return 0; }
            return ldc(w, SH_NV50_CB_USER, (u32)s->index * 16 + comp * 4, (s->rel.comp & 3u) + 1);
        }
        if (s->rel.file != IR_FILE_NONE) { fail(w, SH_ERR_UNSUPPORTED, "constant relative to aL"); return 0; }
        if (s->index < 0) { fail(w, SH_ERR_IR, "constant index"); return 0; }
        if ((u32)s->index * 4 + comp < w->ncmemo) {
            s32 *slot = &w->cmemo[s->index * 4 + (s32)comp];
            if (*slot < 0) *slot = ldc(w, SH_NV50_CB_USER, (u32)s->index * 16 + comp * 4, 0);
            return *slot;
        }
        return ldc(w, SH_NV50_CB_USER, (u32)s->index * 16 + comp * 4, 0);
    case IR_FILE_BUMPENV:
        if (s->index < 0 || s->index >= IR_MAX_AUX) { fail(w, SH_ERR_IR, "aux constant index"); return 0; }
        v = w->bememo[s->index * 4 + (s32)comp];
        if (v < 0) {
            v = ldc(w, SH_NV50_CB_AUX, (u32)s->index * 16 + comp * 4, 0);
            w->bememo[s->index * 4 + (s32)comp] = v;
        }
        return v;
    default:
        fail(w, SH_ERR_UNSUPPORTED, "source register file");
        return 0;
    }
}

/* source s of the current instruction at swizzle position pos, with the
 * ir/design.md section 4 evaluation order: swizzle, abs, mod, neg */
static struct val src(struct lw *w, const struct ir_inst *in, u32 s, u32 pos)
{
    const struct ir_src *o = &in->src[s];
    struct val x, r;
    if (w->memo_ok[s][pos]) return w->memo[s][pos];
    x.v = fetch_comp(w, o, o->swz[pos] & 3u);
    x.neg = 0;
    x.abs = o->abs;
    switch (o->mod) {
    case IR_SMOD_NONE: r = x; break;
    case IR_SMOD_BIAS: r = V(op2(w, LOP_ADD, x, imm(w, -0.5f))); break;
    case IR_SMOD_BX2:  r = V(op3(w, LOP_MAD, x, imm(w, 2.0f), imm(w, -1.0f))); break;
    case IR_SMOD_COMP: r = V(op2(w, LOP_ADD, VN(x), imm(w, 1.0f))); break;
    case IR_SMOD_X2:   x = materialise(w, x); r = V(op2(w, LOP_ADD, x, x)); break;
    default: fail(w, SH_ERR_IR, "source modifier"); r = x; break;
    }
    if (o->neg) r.neg = (u8)!r.neg;
    w->memo[s][pos] = r;
    w->memo_ok[s][pos] = 1;
    return r;
}

/* ---------------------------------------------------------- destination */

static int used_after(const struct lw *w, u32 from, s32 v)
{
    u32 i, k, n;
    s32 tmp[8];
    for (i = from; i < w->L->ninst; i++) {
        n = nv50_inst_uses(w->L, &w->L->insts[i], tmp, 8);
        for (k = 0; k < n; k++) if (tmp[k] == v) return 1;
    }
    return 0;
}

/* apply shift / sat / range to a result (ir/design.md section 5) */
static s32 finish(struct lw *w, const struct ir_dst *d, s32 r)
{
    u32 k;
    s32 raw = r;
    for (k = 0; k < w->nfin; k++) if (w->fin_raw[k] == r) return w->fin_out[k];
    if (d->shift) {
        float f = d->shift > 0 ? (float)(1 << d->shift) : 1.0f / (float)(1 << -d->shift);
        r = op2(w, LOP_MUL, V(r), imm(w, f));
    }
    if (d->sat) {
        /* Saturate on add / mad only: PTX defines .sat as "NaN results are
         * flushed to +0.0f" (ir/design.md section 5 wants NaN -> 0), while
         * g80.c says "cvt.sat to f32 doesn't convert NaNs to 0". A value that
         * cannot take the flag is saturated by add.sat x + (-0.0), which is
         * x exactly. */
        s32 di = w->L->vregs[r].defi;
        struct nv50_inst *def = di >= 0 ? &w->L->insts[di] : NULL;
        int fold = def && (u32)di >= w->first && def->dst == r && !def->sat &&
                   (def->op == LOP_ADD || def->op == LOP_MAD) && !used_after(w, (u32)di + 1, r);
        if (fold) def->sat = 1;
        else {
            s32 o = op2(w, LOP_ADD, V(r), V(immbits(w, 0x80000000u)));
            w->L->insts[w->L->ninst - 1].sat = 1;
            r = o;
        }
    } else if (d->range > 0.0f) {
        r = op2(w, LOP_MAX, V(r), imm(w, -d->range));
        r = op2(w, LOP_MIN, V(r), imm(w, d->range));
    }
    if (w->nfin < 8) { w->fin_raw[w->nfin] = raw; w->fin_out[w->nfin] = r; w->nfin++; }
    return r;
}

static void put(struct lw *w, const struct ir_inst *in, u32 c, s32 r)
{
    const struct ir_dst *d = &in->dst;
    if (w->err) return;
    r = finish(w, d, r);
    if (d->rel.file != IR_FILE_NONE) { fail(w, SH_ERR_UNSUPPORTED, "relative destination"); return; }
    switch (d->file) {
    case IR_FILE_TEMP:
        if (d->index < 0 || (u32)d->index >= w->m->ntemp) { fail(w, SH_ERR_IR, "temp index"); return; }
        w->temp[d->index * 4 + (s32)c] = r;
        break;
    case IR_FILE_OUTPUT:
        if (d->index < 0 || d->index >= IR_MAX_IO) { fail(w, SH_ERR_IR, "output index"); return; }
        w->out[d->index][c] = r;
        break;
    default:
        fail(w, SH_ERR_UNSUPPORTED, "destination register file");
        break;
    }
}

/* ---------------------------------------------------------- operations */

static s32 one_bits(struct lw *w) { return immbits(w, 0x3f800000u); }   /* 1.0f */

static s32 comp_op(struct lw *w, const struct ir_inst *in, u32 c)
{
    struct val a, b, e;
    s32 t;
    a = src(w, in, 0, c);
    switch (in->op) {
    case IR_OP_MOV:
        return materialise(w, a).v;
    case IR_OP_ADD: return op2(w, LOP_ADD, a, src(w, in, 1, c));
    case IR_OP_MUL: return op2(w, LOP_MUL, a, src(w, in, 1, c));
    case IR_OP_MAD: b = src(w, in, 1, c); return op3(w, LOP_MAD, a, b, src(w, in, 2, c));
    case IR_OP_MIN: return op2(w, LOP_MIN, a, src(w, in, 1, c));
    case IR_OP_MAX: return op2(w, LOP_MAX, a, src(w, in, 1, c));
    case IR_OP_SLT:
    case IR_OP_SGE:
        /* set gives 0xffffffff / 0; and with the bits of 1.0f gives 1.0 / 0.0.
         * Ordered conditions: false for NaN (ir/design.md section 9). */
        t = set(w, in->op == IR_OP_SLT ? NV50_CC_L : NV50_CC_GE, a, src(w, in, 1, c));
        return op2(w, LOP_AND, V(t), V(one_bits(w)));
    case IR_OP_FRC:
        a = legal(w, LOP_ADD, 0, a);                       /* add takes neg, not abs */
        t = cvt(w, NV50_CVTK_FLOOR, a);
        return op2(w, LOP_ADD, a, VN(V(t)));
    case IR_OP_FLR:
        return cvt(w, NV50_CVTK_FLOOR, a);
    case IR_OP_CMP:
        b = src(w, in, 1, c);
        e = src(w, in, 2, c);
        return sel(w, NV50_CC_GE, a, imm(w, 0.0f), b, e);
    case IR_OP_CND:
        b = src(w, in, 1, c);
        e = src(w, in, 2, c);
        return sel(w, NV50_CC_G, a, imm(w, 0.5f), b, e);
    case IR_OP_LRP: {
        /* s2 + s0 * (s1 - s2): d = s1 - s2 (rounded), then mad (not fused) */
        struct val s2 = src(w, in, 2, c);
        b = src(w, in, 1, c);
        t = op2(w, LOP_ADD, b, VN(s2));
        return op3(w, LOP_MAD, a, V(t), s2);
    }
    case IR_OP_SGN: {
        s32 g = op2(w, LOP_AND, V(set(w, NV50_CC_G, a, imm(w, 0.0f))), V(one_bits(w)));
        s32 l = op2(w, LOP_AND, V(set(w, NV50_CC_L, a, imm(w, 0.0f))), V(one_bits(w)));
        return op2(w, LOP_ADD, V(g), VN(V(l)));
    }
    default:
        fail(w, SH_ERR_UNSUPPORTED, "component-wise opcode");
        return 0;
    }
}

/* ((x0*y0 + x1*y1) + x2*y2) [+ x3*y3]: products rounded before the add, as
 * ir/design.md section 6 and the interpreter (mad is not fused) */
static s32 dot(struct lw *w, const struct ir_inst *in, u32 s0, u32 s1, u32 n)
{
    u32 k;
    s32 p = op2(w, LOP_MUL, src(w, in, s0, 0), src(w, in, s1, 0));
    for (k = 1; k < n; k++) p = op3(w, LOP_MAD, src(w, in, s0, k), src(w, in, s1, k), V(p));
    return p;
}

/* |x| ^ y = ex2(y * lg2|x|) */
static s32 power(struct lw *w, struct val x, struct val y)
{
    s32 l;
    x.abs = 1; x.neg = 0;
    l = op1(w, LOP_LG2, x);
    return ex2(w, V(op2(w, LOP_MUL, V(l), y)));
}

/* DSX / DSY: per component one quadop of the quad's values (isa.h,
 * Mesa's OP_DFDX / OP_DFDY): this pixel's neighbour across x (y) minus
 * the one before it, the same for both pixels of the pair. The source's
 * modifiers are applied first (quadop has none). */
static void lower_deriv(struct lw *w, const struct ir_inst *in)
{
    s32 res[4];
    u32 c;
    for (c = 0; c < 4 && !w->err; c++)
        if (in->dst.mask & (1u << c)) {
            struct val a = src(w, in, 0, c);
            res[c] = build(w, LOP_QUADOP, 1, &a, NV50_CC_ALWAYS, in->op == IR_OP_DSX ? NV50_QUAD_DX : NV50_QUAD_DY);
            if (!w->err) w->L->insts[w->L->ninst - 1].imm = in->op == IR_OP_DSX ? NV50_QUADOP_DFDX : NV50_QUADOP_DFDY;
        }
    for (c = 0; c < 4 && !w->err; c++)
        if (in->dst.mask & (1u << c)) put(w, in, c, res[c]);
}

static void lower_macro(struct lw *w, const struct ir_inst *in)
{
    u32 mask = in->dst.mask, c;
    struct val x;
    s32 r[4];
    for (c = 0; c < 4; c++) r[c] = -1;
    switch (in->op) {
    case IR_OP_EXPP: {
        /* (2^floor(x), x - floor(x), 2^x, 1) */
        s32 f = -1;
        x = legal(w, LOP_ADD, 0, src(w, in, 0, 0));
        if (mask & 3) f = cvt(w, NV50_CVTK_FLOOR, x);
        if (mask & 1) r[0] = ex2(w, V(f));
        if (mask & 2) r[1] = op2(w, LOP_ADD, x, VN(V(f)));
        if (mask & 4) r[2] = ex2(w, x);
        if (mask & 8) r[3] = immbits(w, 0x3f800000u);
        break;
    }
    case IR_OP_LOGP: {
        /* v = |x|: (exponent(v), mantissa(v) in [1,2), log2(v), 1); v == 0:
         * (-inf, 1, -inf, 1). Exponent and mantissa from the bits of v. */
        s32 v;
        x = src(w, in, 0, 0);
        x.abs = 1; x.neg = 0;
        v = materialise(w, x).v;
        if (mask & 1) {
            s32 e = op1(w, LOP_SHR, V(v));
            struct nv50_inst *sh = &w->L->insts[w->L->ninst - 1];
            s32 ef;
            sh->imm = 23;
            ef = cvt(w, NV50_CVTK_U2F, V(e));
            ef = op2(w, LOP_ADD, V(ef), imm(w, -127.0f));
            /* zero and infinity have no exponent */
            ef = sel(w, NV50_CC_E, V(v), imm(w, 0.0f), V(immbits(w, 0xff800000u)), V(ef));   /* -inf */
            r[0] = sel(w, NV50_CC_E, V(v), V(immbits(w, 0x7f800000u)), V(immbits(w, 0x7f800000u)), V(ef));
        }
        if (mask & 2) {
            s32 t = op2(w, LOP_AND, V(v), V(immbits(w, 0x007fffffu)));
            r[1] = op2(w, LOP_OR, V(t), V(one_bits(w)));
        }
        if (mask & 4) r[2] = op1(w, LOP_LG2, V(v));
        if (mask & 8) r[3] = immbits(w, 0x3f800000u);
        break;
    }
    case IR_OP_LIT: {
        /* (1, max(x, 0), x > 0 && y > 0 ? y^clamp(w, +-127.9961) : 0, 1) */
        struct val sx;
        if (mask & 6) sx = src(w, in, 0, 0);     /* positions read: ir_src_positions */
        if (mask & 1) r[0] = immbits(w, 0x3f800000u);
        if (mask & 2) r[1] = op2(w, LOP_MAX, sx, imm(w, 0.0f));
        if (mask & 4) {
            struct val sy = src(w, in, 0, 1), sw = src(w, in, 0, 3);
            s32 cw, p, t;
            cw = op2(w, LOP_MAX, sw, imm(w, -127.9961f));
            cw = op2(w, LOP_MIN, V(cw), imm(w, 127.9961f));
            p = power(w, sy, V(cw));
            t = sel(w, NV50_CC_G, sy, imm(w, 0.0f), V(p), imm(w, 0.0f));
            r[2] = sel(w, NV50_CC_G, sx, imm(w, 0.0f), V(t), imm(w, 0.0f));
        }
        if (mask & 8) r[3] = immbits(w, 0x3f800000u);
        break;
    }
    case IR_OP_DST:
        if (mask & 1) r[0] = immbits(w, 0x3f800000u);
        if (mask & 2) r[1] = op2(w, LOP_MUL, src(w, in, 0, 1), src(w, in, 1, 1));
        if (mask & 4) r[2] = materialise(w, src(w, in, 0, 2)).v;
        if (mask & 8) r[3] = materialise(w, src(w, in, 1, 3)).v;
        break;
    case IR_OP_NRM: {
        s32 f = op1(w, LOP_RSQ, V(dot(w, in, 0, 0, 3)));
        for (c = 0; c < 4; c++)
            if (mask & (1u << c)) r[c] = op2(w, LOP_MUL, src(w, in, 0, c), V(f));
        break;
    }
    case IR_OP_SINCOS: {
        s32 p = op1(w, LOP_PRESIN, src(w, in, 0, 0));
        if (mask & 1) r[0] = op1(w, LOP_COS, V(p));
        if (mask & 2) r[1] = op1(w, LOP_SIN, V(p));
        break;
    }
    case IR_OP_CRS: {
        static const u8 i1[3] = { 1, 2, 0 }, i2[3] = { 2, 0, 1 };
        for (c = 0; c < 3; c++) {
            s32 p;
            if (!(mask & (1u << c))) continue;
            p = op2(w, LOP_MUL, src(w, in, 0, i1[c]), src(w, in, 1, i2[c]));
            r[c] = op3(w, LOP_MAD, VN(src(w, in, 0, i2[c])), src(w, in, 1, i1[c]), V(p));
        }
        break;
    }
    default:
        fail(w, SH_ERR_UNSUPPORTED, "macro opcode");
        return;
    }
    for (c = 0; c < 4; c++) {
        if (!(mask & (1u << c))) continue;
        if (r[c] < 0) { fail(w, SH_ERR_IR, "macro writes a component it does not define"); return; }
        put(w, in, c, r[c]);
    }
}

static void lower_tex(struct lw *w, const struct ir_inst *in)
{
    u32 target = in->tex_target, n, k, argc, kind = NV50_TEXK_AUTO;
    struct val co[4];
    s32 g;
    struct nv50_inst *t;
    if (w->m->stage != SH_STAGE_PIXEL) { fail(w, SH_ERR_UNSUPPORTED, "vertex texture fetch"); return; }
    if (in->op == IR_OP_TXD) { fail(w, SH_ERR_UNSUPPORTED, "texture with gradients"); return; }
    if (in->sampler >= 16) { fail(w, SH_ERR_IR, "sampler index"); return; }
    n = (target == IR_TEX_CUBE || target == IR_TEX_3D) ? 3 : 2;
    for (k = 0; k < n; k++) co[k] = (target == IR_TEX_1D && k == 1) ? imm(w, 0.0f) : src(w, in, 0, k);
    /* 1D = 2D at v = 0 (ir/design.md section 6) */
    if (in->op == IR_OP_TEX && (in->flags & IR_INSTF_TEX_PROJ)) {
        s32 q = op1(w, LOP_RCP, src(w, in, 0, 3));
        for (k = 0; k < n; k++) {
            if (target == IR_TEX_1D && k == 1) continue;
            co[k] = V(op2(w, LOP_MUL, co[k], V(q)));
        }
    }
    if (target == IR_TEX_CUBE) {
        /* Mesa NV50LoweringPreSSA::handleTEX: cube coordinates are divided
         * by max(|x|, |y|, |z|) before texauto cube */
        struct val ax = co[0], ay = co[1], az = co[2];
        s32 mx;
        ax.abs = 1; ax.neg = 0; ay.abs = 1; ay.neg = 0; az.abs = 1; az.neg = 0;
        mx = op2(w, LOP_MAX, ax, ay);
        mx = op2(w, LOP_MAX, az, V(mx));
        mx = op1(w, LOP_RCP, V(mx));
        for (k = 0; k < 3; k++) co[k] = V(op2(w, LOP_MUL, co[k], V(mx)));
    }
    argc = n;
    /* the depth compare's reference: one more argument after the
     * coordinates (a 1D lookup's (s, 0, ref)), before a bias or LOD (Mesa
     * NV50LoweringPreSSA::handleTEX "dref comes before bias/lod", emitTEX
     * argc + 1); the function is the TSC's (docs/hw/3d.md "Depth compare") */
    if (in->op == IR_OP_TEX && (in->flags & IR_INSTF_TEX_SHADOW)) co[argc++] = src(w, in, 0, 2);
    if (in->op == IR_OP_TXL) { co[argc++] = src(w, in, 0, 3); kind = NV50_TEXK_LOD; }
    else if (in->flags & IR_INSTF_TEX_BIAS) { co[argc++] = src(w, in, 0, 3); kind = NV50_TEXK_BIAS; }
    else if (w->L->debug & SH_DEBUG_TEX_LOD0) {
        /* bisecting aid: LOD 0 from a 0 of its own next to the fetch (a
         * shared immediate would live across the program and move every
         * block, i.e. change more than the LOD) */
        s32 z = newv(w);
        struct nv50_inst *mi = add(w, LOP_MOVI);
        if (!mi) return;
        mi->dst = z;
        mi->imm = 0;
        set_def(w, z);
        co[argc++] = V(z);
        kind = NV50_TEXK_LOD;
    }
    g = nv50_group_new(w->L, 4, -1);
    if (w->L->oom) { fail(w, SH_ERR_NOMEM, "out of memory"); return; }
    if (g < 0) { fail(w, SH_ERR_LIMIT, "register block too wide"); return; }
    for (k = 0; k < argc; k++) {
        struct val v = materialise(w, co[k]);
        struct nv50_inst *mv = add(w, LOP_MOV);
        if (!mv) return;
        mv->dst = w->L->groups[g].member[k];
        mv->nsrc = 1;
        mv->src[0].v = v.v;
    }
    t = add(w, LOP_TEX);
    if (!t) return;
    t->group = g;
    t->imm = argc;
    t->aux = in->sampler;
    t->sub = (u8)(kind | (target == IR_TEX_CUBE ? NV50_TEXF_CUBE : 0));
    for (k = 0; k < 4; k++) w->L->vregs[w->L->groups[g].member[k]].defi = (s32)w->L->ninst - 1;
    for (k = 0; k < 4; k++)
        if (in->dst.mask & (1u << k)) put(w, in, k, w->L->groups[g].member[k]);
}

static void lower_kil(struct lw *w, const struct ir_inst *in)
{
    /* discard if any component < 0. min() returns the non-NaN operand
     * ([g80]/isa docs fmin), so min of the four is < 0 exactly when one of
     * them is (NaN components never kill, as the interpreter). */
    struct val v[4], mn;
    u32 n = 0, k, j;
    struct nv50_inst *ki;
    for (k = 0; k < 4; k++) {
        struct val x = src(w, in, 0, k);
        for (j = 0; j < n; j++) if (v[j].v == x.v && v[j].neg == x.neg && v[j].abs == x.abs) break;
        if (j == n) v[n++] = x;
    }
    mn = v[0];
    for (k = 1; k < n; k++) mn = V(op2(w, LOP_MIN, mn, v[k]));
    {
        struct val s[2];
        s[0] = legal(w, LOP_KILL, 0, mn);
        s[1] = imm(w, 0.0f);
        ki = add(w, LOP_KILL);
        if (!ki) return;
        ki->nsrc = 2;
        ki->cc = NV50_CC_L;
        ki->src[0].v = s[0].v; ki->src[0].neg = s[0].neg; ki->src[0].abs = s[0].abs;
        ki->src[1].v = s[1].v;
    }
}

static void lower_mova(struct lw *w, const struct ir_inst *in)
{
    u32 c;
    if (in->dst.file != IR_FILE_ADDR || in->dst.index != 0) { fail(w, SH_ERR_UNSUPPORTED, "mova destination"); return; }
    for (c = 0; c < 4; c++) {
        struct val x;
        s32 i;
        struct nv50_inst *a;
        if (!(in->dst.mask & (1u << c))) continue;
        x = src(w, in, 0, c);
        if (in->round == IR_ROUND_NEAREST) x = V(op2(w, LOP_ADD, x, imm(w, 0.5f)));
        /* a0.c = floor(x) as s32 (cvt saturates to the s32 range), then
         * $a = a0.c * 16 bytes per vec4 ([mesa] emitARL "shl $aX $r 4") */
        i = cvt(w, NV50_CVTK_F2I_FLOOR, x);
        a = add(w, LOP_ARL);
        if (!a) return;
        a->nsrc = 1;
        a->src[0].v = i;
        a->imm = 4;
        a->aux = c + 1;
        w->addr_written |= 1u << c;
    }
}

static void lower_inst(struct lw *w, const struct ir_inst *in)
{
    const struct ir_op_info *oi = ir_op_info(in->op);
    u32 c;
    s32 r;
    memset(w->memo_ok, 0, sizeof w->memo_ok);
    w->nfin = 0;
    w->first = w->L->ninst;
    if (!oi) { fail(w, SH_ERR_IR, "opcode"); return; }
    if (in->pred.file != IR_FILE_NONE) { fail(w, SH_ERR_UNSUPPORTED, "predicated instruction"); return; }
    switch (in->op) {
    case IR_OP_NOP: return;
    case IR_OP_MOVA: lower_mova(w, in); return;
    case IR_OP_KIL:
        if (w->m->stage != SH_STAGE_PIXEL) { fail(w, SH_ERR_IR, "texkill in a vertex program"); return; }
        lower_kil(w, in);
        return;
    case IR_OP_TEX: case IR_OP_TXL: case IR_OP_TXD:
        lower_tex(w, in);
        return;
    case IR_OP_DSX: case IR_OP_DSY:
        if (w->m->stage != SH_STAGE_PIXEL) { fail(w, SH_ERR_IR, "derivative in a vertex program"); return; }
        lower_deriv(w, in);
        return;
    case IR_OP_SETP:
        fail(w, SH_ERR_UNSUPPORTED, "predicates not translated yet");
        return;
    default:
        break;
    }
    switch (oi->kind) {
    case IR_OPK_COMPONENT: {
        /* all sources are read before the destination is written (README
         * section 5): compute every component, then write */
        s32 res[4];
        for (c = 0; c < 4 && !w->err; c++)
            if (in->dst.mask & (1u << c)) res[c] = comp_op(w, in, c);
        for (c = 0; c < 4 && !w->err; c++)
            if (in->dst.mask & (1u << c)) put(w, in, c, res[c]);
        return;
    }
    case IR_OPK_DOT:
        if (in->op == IR_OP_DP2ADD) r = op2(w, LOP_ADD, V(dot(w, in, 0, 1, 2)), src(w, in, 2, 0));
        else r = dot(w, in, 0, 1, in->op == IR_OP_DP3 ? 3 : 4);
        for (c = 0; c < 4; c++) if (in->dst.mask & (1u << c)) put(w, in, c, r);
        return;
    case IR_OPK_SCALAR: {
        struct val x = src(w, in, 0, 0);
        switch (in->op) {
        case IR_OP_RCP: r = op1(w, LOP_RCP, x); break;
        case IR_OP_RSQ: x.abs = 1; x.neg = 0; r = op1(w, LOP_RSQ, x); break;     /* 1/sqrt(|x|) */
        case IR_OP_EX2: r = ex2(w, x); break;
        case IR_OP_LG2: x.abs = 1; x.neg = 0; r = op1(w, LOP_LG2, x); break;     /* log2(|x|) */
        case IR_OP_POW: {
            /* ex2(y * lg2|x|) is NaN for y = 0 with |x| = 0 or inf, and for
             * |x| = 1 with y = +-inf or NaN; powf (the interpreter) gives 1 */
            struct val y = src(w, in, 1, 0), ax = x;
            ax.abs = 1; ax.neg = 0;
            r = power(w, x, y);
            r = sel(w, NV50_CC_E, y, imm(w, 0.0f), imm(w, 1.0f), V(r));
            r = sel(w, NV50_CC_E, ax, imm(w, 1.0f), imm(w, 1.0f), V(r));
            break;
        }
        default: fail(w, SH_ERR_UNSUPPORTED, "scalar opcode"); return;
        }
        for (c = 0; c < 4; c++) if (in->dst.mask & (1u << c)) put(w, in, c, r);
        return;
    }
    case IR_OPK_MACRO:
        lower_macro(w, in);
        return;
    case IR_OPK_FLOW:
        fail(w, SH_ERR_UNSUPPORTED, "control flow not translated yet");
        return;
    default:
        fail(w, SH_ERR_UNSUPPORTED, "opcode");
        return;
    }
}

static void lower_exports(struct lw *w)
{
    const struct sh_ir_module *m = w->m;
    u32 k, c;
    if (m->stage == SH_STAGE_VERTEX) {
        for (k = 0; k < m->noutput && !w->err; k++) {
            for (c = 0; c < 4; c++) {
                u32 addr = w->lay->out_addr[k][c];
                s32 v = w->out[k][c];
                struct nv50_inst *st;
                if (addr == 0xffffu) continue;
                if (v < 0) v = immbits(w, 0);          /* unwritten position component */
                st = add(w, LOP_STO);
                if (!st) return;
                st->nsrc = 1;
                st->src[0].v = v;
                st->aux = addr;
            }
        }
    } else {
        /* result registers $r0.. are a fixed block live until exit
         * (nv50_fragprog_assign_slots, NV50LoweringPreSSA::handleEXPORT) */
        u32 nres = w->info->fp_result_count;
        s32 g;
        if (nres > NV50_GROUP_MAX) { fail(w, SH_ERR_UNSUPPORTED, "more than one colour output"); return; }
        g = nv50_group_new(w->L, nres, 0);
        if (w->L->oom) { fail(w, SH_ERR_NOMEM, "out of memory"); return; }
        if (g < 0) { fail(w, SH_ERR_LIMIT, "too many result registers"); return; }
        for (k = 0; k < m->noutput && !w->err; k++) {
            for (c = 0; c < 4; c++) {
                u32 reg = w->lay->out_addr[k][c];
                s32 v = w->out[k][c];
                struct nv50_inst *mv;
                if (reg == 0xffffu || v < 0) continue;
                mv = add(w, LOP_MOV);
                if (!mv) return;
                mv->dst = w->L->groups[g].member[reg];
                mv->nsrc = 1;
                mv->src[0].v = v;
            }
        }
    }
}

int nv50_lower(const struct sh_ir_module *m, const struct sh_nv50_info *info,
               const struct nv50_io_layout *lay, struct nv50_lir *L, struct sh_diag *diag)
{
    struct lw *w;
    u32 i;
    int r;
    w = (struct lw *)calloc(1, sizeof *w);
    if (!w) return sh_diag_set(diag, SH_ERR_NOMEM, ~0u, "nv50: out of memory");
    w->m = m; w->info = info; w->lay = lay; w->L = L; w->diag = diag;
    w->wreg = -1;
    w->temp = (s32 *)malloc((m->ntemp ? m->ntemp : 1) * 4 * sizeof(s32));
    w->ncmemo = info->user_cb_vec4 * 4;
    w->cmemo = (s32 *)malloc((w->ncmemo ? w->ncmemo : 1) * sizeof(s32));
    if (!w->temp || !w->cmemo) { free(w->temp); free(w->cmemo); free(w); return sh_diag_set(diag, SH_ERR_NOMEM, ~0u, "nv50: out of memory"); }
    memset(w->temp, 0xff, (m->ntemp ? m->ntemp : 1) * 4 * sizeof(s32));
    memset(w->cmemo, 0xff, (w->ncmemo ? w->ncmemo : 1) * sizeof(s32));
    memset(w->out, 0xff, sizeof w->out);
    memset(w->in, 0xff, sizeof w->in);
    memset(w->bememo, 0xff, sizeof w->bememo);
    for (i = 0; i < m->ninst && !w->err; i++) {
        lower_inst(w, &m->insts[i]);
        if (w->err && w->diag && w->diag->token == ~0u && m->insts[i].origin != IR_ORIGIN_NONE)
            w->diag->token = m->insts[i].origin;
    }
    if (!w->err) lower_exports(w);
    if (!w->err && L->oom) fail(w, SH_ERR_NOMEM, "out of memory");
    r = w->err;
    free(w->temp);
    free(w->cmemo);
    free(w);
    return r;
}
