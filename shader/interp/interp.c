/* SPDX-License-Identifier: MIT */
/*
 * interp.c - CPU interpreter for the vec4 IR: the test oracle (docs/design.md,
 * "Testing hook"; implementation direction 14). Executes one invocation
 * with the semantics written down in shader/ir/design.md. Every decision
 * on implementation-defined float behaviour is listed there under
 * "Interpreter numerics".
 */
#include "shader.h"
#include "interp/interp.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define LIT_MAXPOWER 127.9961f    /* lit exponent clamp, DX SDK lit pseudo-code */

void sh_interp_io_init(struct sh_interp_io *io)
{
    memset(io, 0, sizeof *io);
}

int sh_float_close(float a, float b, float tol)
{
    float d, mag;
    if (isnan(a) || isnan(b)) return isnan(a) && isnan(b);
    if (isinf(a) || isinf(b) || fabsf(a) >= FLT_MAX || fabsf(b) >= FLT_MAX)
        return (a > 0) == (b > 0) && fabsf(a) >= FLT_MAX * 0.5f && fabsf(b) >= FLT_MAX * 0.5f;
    d = fabsf(a - b);
    mag = fabsf(a) > fabsf(b) ? fabsf(a) : fabsf(b);
    return d <= tol || d <= tol * mag;
}

struct ctx {
    const struct sh_ir_module *m;
    struct sh_interp_io *io;
    struct sh_diag *diag;
    float (*r)[4];
    s32 a0[4];
    s32 aL;
    u8 p0[4];
};

static void fetch_const(const struct ctx *c, s32 idx, float v[4])
{
    const struct sh_ir_module *m = c->m;
    u32 k;
    for (k = 0; k < m->nfdef; k++) {
        if ((s32)m->fdefs[k].index == idx) { memcpy(v, m->fdefs[k].v, 16); goto clamp; }
    }
    if (idx >= 0 && (u32)idx < c->io->nfconst && c->io->fconst) memcpy(v, c->io->fconst[idx], 16);
    else v[0] = v[1] = v[2] = v[3] = 0.0f;           /* out of range reads 0 */
clamp:
    if (m->const_clamp > 0.0f) {
        for (k = 0; k < 4; k++) {
            if (v[k] > m->const_clamp) v[k] = m->const_clamp;
            else if (v[k] < -m->const_clamp) v[k] = -m->const_clamp;
        }
    }
}

static s32 rel_offset(const struct ctx *c, const struct ir_rel *rel)
{
    if (rel->file == IR_FILE_ADDR) return c->a0[rel->comp & 3];
    if (rel->file == IR_FILE_LOOP) return c->aL;
    return 0;
}

/* raw register read (before swizzle) */
/* index + relative offset without overflow; out-of-range indices become -1 */
static s32 index_of(const struct ctx *c, s32 index, const struct ir_rel *rel)
{
    s64 i = (s64)index + (s64)rel_offset(c, rel);
    return (i < 0 || i > 0x7FFFFFFF) ? -1 : (s32)i;
}

static void fetch(const struct ctx *c, const struct ir_src *s, float v[4])
{
    s32 idx = index_of(c, s->index, &s->rel);
    u32 k;
    switch (s->file) {
    case IR_FILE_TEMP:
        if (idx >= 0 && (u32)idx < c->m->ntemp) memcpy(v, c->r[idx], 16);
        else v[0] = v[1] = v[2] = v[3] = 0.0f;
        break;
    case IR_FILE_INPUT:
        if (idx >= 0 && idx < IR_MAX_IO) memcpy(v, c->io->inputs[idx], 16);
        else v[0] = v[1] = v[2] = v[3] = 0.0f;
        break;
    case IR_FILE_CONST:
        fetch_const(c, idx, v);
        break;
    case IR_FILE_CONST_INT: {
        const s32 *iv = (idx >= 0 && idx < 16) ? c->io->iconst[idx] : NULL;
        for (k = 0; k < c->m->nidef; k++) if ((s32)c->m->idefs[k].index == idx) iv = c->m->idefs[k].v;
        for (k = 0; k < 4; k++) v[k] = iv ? (float)iv[k] : 0.0f;
        break;
    }
    case IR_FILE_CONST_BOOL: {
        u32 b = (idx >= 0 && idx < 16) ? c->io->bconst[idx] : 0;
        for (k = 0; k < c->m->nbdef; k++) if ((s32)c->m->bdefs[k].index == idx) b = c->m->bdefs[k].v;
        v[0] = v[1] = v[2] = v[3] = b ? 1.0f : 0.0f;
        break;
    }
    case IR_FILE_IMM:
        memcpy(v, s->imm, 16);
        break;
    case IR_FILE_ADDR:
        for (k = 0; k < 4; k++) v[k] = (float)c->a0[k];
        break;
    case IR_FILE_LOOP:
        v[0] = v[1] = v[2] = v[3] = (float)c->aL;
        break;
    case IR_FILE_PRED:
        for (k = 0; k < 4; k++) v[k] = c->p0[k] ? 1.0f : 0.0f;
        break;
    case IR_FILE_BUMPENV:
        if (idx >= 0 && idx < IR_MAX_AUX) memcpy(v, c->io->bumpenv[idx], 16);
        else v[0] = v[1] = v[2] = v[3] = 0.0f;
        break;
    default:
        v[0] = v[1] = v[2] = v[3] = 0.0f;
        break;
    }
}

static void eval(const struct ctx *c, const struct ir_src *s, float out[4])
{
    float raw[4];
    u32 k;
    fetch(c, s, raw);
    for (k = 0; k < 4; k++) {
        float x = raw[s->swz[k] & 3];
        if (s->file == IR_FILE_CONST_BOOL || s->file == IR_FILE_PRED) {
            if (s->neg) x = x != 0.0f ? 0.0f : 1.0f;      /* logical not */
            out[k] = x;
            continue;
        }
        if (s->abs) x = fabsf(x);
        switch (s->mod) {
        case IR_SMOD_BIAS: x = x - 0.5f; break;
        case IR_SMOD_BX2:  x = 2.0f * (x - 0.5f); break;
        case IR_SMOD_COMP: x = 1.0f - x; break;
        case IR_SMOD_X2:   x = 2.0f * x; break;
        default: break;
        }
        if (s->neg) x = -x;
        out[k] = x;
    }
}

static int cmp_eval(u32 cmp, float a, float b)
{
    switch (cmp) {
    case IR_CMP_GT: return a > b;
    case IR_CMP_EQ: return a == b;
    case IR_CMP_GE: return a >= b;
    case IR_CMP_LT: return a < b;
    case IR_CMP_NE: return a != b;
    case IR_CMP_LE: return a <= b;
    default: return 0;
    }
}

static int pred_on(const struct ctx *c, const struct ir_inst *in, u32 comp)
{
    if (in->pred.file != IR_FILE_PRED) return 1;
    return (c->p0[in->pred.swz[comp] & 3] != 0) != (in->pred.neg != 0);
}

static void write_result(struct ctx *c, const struct ir_inst *in, const float res[4])
{
    const struct ir_dst *d = &in->dst;
    s32 idx = index_of(c, d->index, &d->rel);
    u32 k;
    for (k = 0; k < 4; k++) {
        float x = res[k];
        if (!(d->mask & (1u << k)) || !pred_on(c, in, k)) continue;
        if (in->op == IR_OP_MOVA || in->op == IR_OP_SETP) {
            if (in->op == IR_OP_MOVA) {
                double r = in->round == IR_ROUND_FLOOR ? floor((double)x) : floor((double)x + 0.5);
                if (!(r == r)) r = 0.0;
                if (r > 2147483647.0) r = 2147483647.0;
                if (r < -2147483648.0) r = -2147483648.0;
                c->a0[k] = (s32)r;
            } else {
                c->p0[k] = x != 0.0f;
            }
            continue;
        }
        if (d->shift > 0) x *= (float)(1 << d->shift);
        else if (d->shift < 0) x /= (float)(1 << -d->shift);
        if (d->sat) x = x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f;          /* NaN -> 0 */
        if (d->range > 0.0f) {
            if (x != x) x = 0.0f;                                          /* fixed point has no NaN */
            else if (x > d->range) x = d->range;
            else if (x < -d->range) x = -d->range;
        }
        if (d->file == IR_FILE_TEMP) {
            if (idx >= 0 && (u32)idx < c->m->ntemp) c->r[idx][k] = x;
        } else if (d->file == IR_FILE_OUTPUT) {
            if (idx >= 0 && idx < IR_MAX_IO) c->io->outputs[idx][k] = x;
        }
    }
}

static void do_tex(const struct ctx *c, const struct ir_inst *in, const float s0[4], float res[4])
{
    float coord[3];
    const struct sh_texture *t = in->sampler < IR_MAX_SAMPLERS ? c->io->tex[in->sampler] : NULL;
    coord[0] = s0[0]; coord[1] = s0[1]; coord[2] = s0[2];
    if (in->tex_target == IR_TEX_1D) coord[1] = 0.0f;
    if (in->tex_target == IR_TEX_2D || in->tex_target == IR_TEX_1D) coord[2] = 0.0f;
    if (in->op == IR_OP_TEX && (in->flags & IR_INSTF_TEX_PROJ)) {
        coord[0] /= s0[3]; coord[1] /= s0[3]; coord[2] /= s0[3];
        if (in->tex_target == IR_TEX_1D) coord[1] = 0.0f;
        if (in->tex_target == IR_TEX_2D || in->tex_target == IR_TEX_1D) coord[2] = 0.0f;
    }
    /* single mip level: LOD bias / explicit LOD / gradients do not change the result */
    if (in->op == IR_OP_TEX && (in->flags & IR_INSTF_TEX_SHADOW)) {
        float ref = s0[2];              /* the reference of the depth compare (ir/design.md 6) */
        sh_tex_sample_ref(t, coord, &ref, res);
        return;
    }
    sh_tex_sample(t, coord, res);
}

static void exec_alu(struct ctx *c, const struct ir_inst *in)
{
    float s[IR_MAX_SRC][4], res[4];
    u32 k, n = in->nsrc;
    for (k = 0; k < n && k < IR_MAX_SRC; k++) eval(c, &in->src[k], s[k]);
    res[0] = res[1] = res[2] = res[3] = 0.0f;
    switch (in->op) {
    case IR_OP_MOV: case IR_OP_MOVA: for (k = 0; k < 4; k++) res[k] = s[0][k]; break;
    case IR_OP_ADD: for (k = 0; k < 4; k++) res[k] = s[0][k] + s[1][k]; break;
    case IR_OP_MUL: for (k = 0; k < 4; k++) res[k] = s[0][k] * s[1][k]; break;
    case IR_OP_MAD: for (k = 0; k < 4; k++) { float p = s[0][k] * s[1][k]; res[k] = p + s[2][k]; } break;
    case IR_OP_MIN: for (k = 0; k < 4; k++) res[k] = fminf(s[0][k], s[1][k]); break;
    case IR_OP_MAX: for (k = 0; k < 4; k++) res[k] = fmaxf(s[0][k], s[1][k]); break;
    case IR_OP_SLT: for (k = 0; k < 4; k++) res[k] = s[0][k] < s[1][k] ? 1.0f : 0.0f; break;
    case IR_OP_SGE: for (k = 0; k < 4; k++) res[k] = s[0][k] >= s[1][k] ? 1.0f : 0.0f; break;
    case IR_OP_FRC: for (k = 0; k < 4; k++) res[k] = s[0][k] - floorf(s[0][k]); break;
    case IR_OP_FLR: for (k = 0; k < 4; k++) res[k] = floorf(s[0][k]); break;
    case IR_OP_CMP: for (k = 0; k < 4; k++) res[k] = s[0][k] >= 0.0f ? s[1][k] : s[2][k]; break;
    case IR_OP_CND: for (k = 0; k < 4; k++) res[k] = s[0][k] > 0.5f ? s[1][k] : s[2][k]; break;
    case IR_OP_LRP: for (k = 0; k < 4; k++) { float d = s[1][k] - s[2][k]; float p = s[0][k] * d; res[k] = p + s[2][k]; } break;
    case IR_OP_SGN: for (k = 0; k < 4; k++) res[k] = s[0][k] < 0.0f ? -1.0f : s[0][k] > 0.0f ? 1.0f : 0.0f; break;
    case IR_OP_DSX: case IR_OP_DSY: break;      /* one invocation: no neighbours, derivative 0 */
    case IR_OP_DP2ADD: {
        float p0 = s[0][0] * s[1][0], p1 = s[0][1] * s[1][1];
        float v = (p0 + p1) + s[2][0];
        res[0] = res[1] = res[2] = res[3] = v;
        break;
    }
    case IR_OP_DP3: case IR_OP_DP4: {
        float p0 = s[0][0] * s[1][0], p1 = s[0][1] * s[1][1], p2 = s[0][2] * s[1][2];
        float v = (p0 + p1) + p2;
        if (in->op == IR_OP_DP4) { float p3 = s[0][3] * s[1][3]; v = v + p3; }
        res[0] = res[1] = res[2] = res[3] = v;
        break;
    }
    case IR_OP_RCP: res[0] = 1.0f / s[0][0]; goto rep;
    case IR_OP_RSQ: res[0] = 1.0f / sqrtf(fabsf(s[0][0])); goto rep;
    case IR_OP_EX2: res[0] = exp2f(s[0][0]); goto rep;
    case IR_OP_LG2: res[0] = log2f(fabsf(s[0][0])); goto rep;
    case IR_OP_POW: res[0] = powf(fabsf(s[0][0]), s[1][0]); goto rep;
    rep:
        res[1] = res[2] = res[3] = res[0];
        break;
    case IR_OP_EXPP: {
        float x = s[0][0], fl = floorf(x);
        res[0] = exp2f(fl); res[1] = x - fl; res[2] = exp2f(x); res[3] = 1.0f;
        break;
    }
    case IR_OP_LOGP: {
        float v = fabsf(s[0][0]);
        if (v == 0.0f) { res[0] = -INFINITY; res[1] = 1.0f; res[2] = -INFINITY; }
        else if (isinf(v)) { res[0] = INFINITY; res[1] = 1.0f; res[2] = INFINITY; }
        else if (isnan(v)) { res[0] = res[1] = res[2] = v; }
        else {
            int e;
            float mant = frexpf(v, &e);           /* v = mant * 2^e, mant in [0.5, 1) */
            res[0] = (float)(e - 1);
            res[1] = mant * 2.0f;                  /* [1, 2) */
            res[2] = log2f(v);
        }
        res[3] = 1.0f;
        break;
    }
    case IR_OP_LIT: {
        float x = s[0][0], y = s[0][1], w = s[0][3];
        if (w < -LIT_MAXPOWER) w = -LIT_MAXPOWER;
        else if (w > LIT_MAXPOWER) w = LIT_MAXPOWER;
        res[0] = 1.0f; res[1] = 0.0f; res[2] = 0.0f; res[3] = 1.0f;
        if (x > 0.0f) {
            res[1] = x;
            if (y > 0.0f) res[2] = powf(y, w);
        }
        break;
    }
    case IR_OP_DST:
        res[0] = 1.0f; res[1] = s[0][1] * s[1][1]; res[2] = s[0][2]; res[3] = s[1][3];
        break;
    case IR_OP_NRM: {
        float d = (s[0][0] * s[0][0] + s[0][1] * s[0][1]) + s[0][2] * s[0][2];
        float f = 1.0f / sqrtf(d);
        for (k = 0; k < 4; k++) res[k] = s[0][k] * f;
        break;
    }
    case IR_OP_SINCOS: res[0] = cosf(s[0][0]); res[1] = sinf(s[0][0]); break;
    case IR_OP_CRS:
        res[0] = s[0][1] * s[1][2] - s[0][2] * s[1][1];
        res[1] = s[0][2] * s[1][0] - s[0][0] * s[1][2];
        res[2] = s[0][0] * s[1][1] - s[0][1] * s[1][0];
        break;
    case IR_OP_SETP: for (k = 0; k < 4; k++) res[k] = cmp_eval(in->cmp, s[0][k], s[1][k]) ? 1.0f : 0.0f; break;
    case IR_OP_TEX: case IR_OP_TXL: case IR_OP_TXD: do_tex(c, in, s[0], res); break;
    default: return;
    }
    write_result(c, in, res);
}

struct loopent { u32 start, end, remaining; s32 step, saved_aL; u8 is_loop; };

/* integer constants are stored as floats in fetch(); convert back safely */
static s32 f2i(float x)
{
    if (!(x == x)) return 0;
    if (x >= 2147483647.0f) return 2147483647;
    if (x <= -2147483648.0f) return (s32)-2147483647 - 1;
    return (s32)x;
}

int sh_interp_run(const struct sh_ir_module *m, struct sh_interp_io *io, struct sh_diag *diag)
{
    struct ctx c;
    u32 *match = NULL, pc, steps = 0, max_steps = io->max_steps ? io->max_steps : (1u << 22);
    u32 stack[64], depth = 0, nloop = 0, ncall = 0;
    struct loopent loops[64];
    struct { u32 ret; u32 nloop; } calls[32];
    int r = SH_OK;

    memset(&c, 0, sizeof c);
    c.m = m; c.io = io; c.diag = diag;
    io->discarded = 0;
    io->steps = 0;
    r = ir_validate(m, diag);
    if (r) return r;
    c.r = (float (*)[4])calloc(m->ntemp ? m->ntemp : 1, sizeof *c.r);
    match = (u32 *)calloc(m->ninst ? m->ninst : 1, sizeof *match);
    if (!c.r || !match) { r = sh_diag_set(diag, SH_ERR_NOMEM, ~0u, "interp: out of memory"); goto out; }

    /* block structure (validated balanced by ir_validate) */
    for (pc = 0; pc < m->ninst; pc++) {
        u32 op = m->insts[pc].op;
        if (op == IR_OP_IF || op == IR_OP_IFC || op == IR_OP_REP || op == IR_OP_LOOP) stack[depth++] = pc;
        else if (op == IR_OP_ELSE) { match[stack[depth - 1]] = pc; stack[depth - 1] = pc; }
        else if (op == IR_OP_ENDIF || op == IR_OP_ENDREP || op == IR_OP_ENDLOOP) {
            u32 open = stack[--depth];
            match[open] = pc;
            match[pc] = open;
        }
    }

    pc = 0;
    while (pc < m->ninst) {
        const struct ir_inst *in = &m->insts[pc];
        float a[4], b[4];
        if (++steps > max_steps) { r = sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "interp: more than %u steps (runaway loop?)", max_steps); goto out; }
        switch (in->op) {
        case IR_OP_NOP:
            break;
        case IR_OP_KIL:
            eval(&c, &in->src[0], a);
            if (a[0] < 0.0f || a[1] < 0.0f || a[2] < 0.0f || a[3] < 0.0f) io->discarded = 1;
            break;
        case IR_OP_IF: case IR_OP_IFC: {
            int cond;
            eval(&c, &in->src[0], a);
            if (in->op == IR_OP_IF) cond = a[0] != 0.0f;
            else { eval(&c, &in->src[1], b); cond = cmp_eval(in->cmp, a[0], b[0]); }
            if (!cond) {
                u32 t = match[pc];
                pc = t;                  /* ELSE: continue after it; ENDIF: after it */
            }
            break;
        }
        case IR_OP_ELSE:
            pc = match[pc];              /* true branch done: jump to ENDIF */
            break;
        case IR_OP_ENDIF:
            break;
        case IR_OP_REP: case IR_OP_LOOP: {
            s32 count, start = 0, step = 0;
            eval(&c, &in->src[0], a);
            count = f2i(a[0]);
            if (in->op == IR_OP_LOOP) { start = f2i(a[1]); step = f2i(a[2]); }
            if (count > 255) count = 255;     /* D3D iteration count limit */
            if (count <= 0) { pc = match[pc]; break; }
            if (nloop >= NV_ARRAY_SIZE(loops)) { r = sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "interp: loops nested too deep"); goto out; }
            loops[nloop].start = pc; loops[nloop].end = match[pc]; loops[nloop].remaining = (u32)count;
            loops[nloop].step = step; loops[nloop].saved_aL = c.aL; loops[nloop].is_loop = in->op == IR_OP_LOOP;
            nloop++;
            if (in->op == IR_OP_LOOP) c.aL = start;
            break;
        }
        case IR_OP_ENDREP: case IR_OP_ENDLOOP: {
            struct loopent *l = &loops[nloop - 1];
            if (l->is_loop) c.aL = (s32)((u32)c.aL + (u32)l->step);
            if (--l->remaining) pc = l->start;
            else { if (l->is_loop) c.aL = l->saved_aL; nloop--; }
            break;
        }
        case IR_OP_BREAK: case IR_OP_BREAKC: {
            int cond = 1;
            if (in->op == IR_OP_BREAKC) {
                eval(&c, &in->src[0], a); eval(&c, &in->src[1], b);
                cond = cmp_eval(in->cmp, a[0], b[0]);
            }
            if (in->pred.file == IR_FILE_PRED) cond = cond && pred_on(&c, in, 0);
            if (cond && nloop) {
                struct loopent *l = &loops[--nloop];
                if (l->is_loop) c.aL = l->saved_aL;
                pc = l->end;
            }
            break;
        }
        case IR_OP_CALL: case IR_OP_CALLNZ: {
            u32 k, target = ~0u;
            if (in->op == IR_OP_CALLNZ) {
                eval(&c, &in->src[0], a);
                if (a[0] == 0.0f) break;
            }
            for (k = 0; k < m->ninst; k++)
                if (m->insts[k].op == IR_OP_LABEL && m->insts[k].label == in->label) { target = k; break; }
            if (target == ~0u || ncall >= NV_ARRAY_SIZE(calls)) { r = sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "interp: bad call or call depth"); goto out; }
            calls[ncall].ret = pc + 1; calls[ncall].nloop = nloop; ncall++;
            pc = target + 1;
            continue;
        }
        case IR_OP_RET:
            if (!ncall) goto done;
            ncall--;
            nloop = calls[ncall].nloop;
            pc = calls[ncall].ret;
            continue;
        case IR_OP_LABEL:
            goto done;                   /* fell into a subroutine: main program ended */
        default:
            exec_alu(&c, in);
            break;
        }
        pc++;
    }
done:
    io->steps = steps;
out:
    free(c.r);
    free(match);
    return r;
}
