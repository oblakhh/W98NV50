/* SPDX-License-Identifier: MIT */
/*
 * test_ff_nv50.c - the fixed-function programs end to end through the NV50
 * backend:
 *
 *   D3D state -> ff_build_keys -> sh_build_ffvs/ffps -> IR --+-> interpreter
 *                                                            +-> sh_nv50_compile -> ISA simulator
 *
 * It includes test_ff.c (as test_nv50_fixtures.c includes test_fixtures.c)
 * and runs all of it - the Windows results recorded in Wine's d3d9 / ddraw
 * tests, the comparisons with the independent D3D reference, the random
 * states - with two hooks:
 *
 *   - every vertex and pixel program run is repeated on the simulator
 *     (sh_nv50_compile, constants uploaded per backend/nv50/design.md
 *     section 1 through nv50_sim_run_program / sh_nv50_build_user_cb and
 *     _aux_cb) in the HAL configuration (ISA_FLAGS.MUL_ZERO_WINS, README
 *     section 2) with the simulator's bit-exact envytools FP/SFU models;
 *     its outputs then replace the interpreter's, so the reference and
 *     Windows comparisons judge the backend's output;
 *   - every reference comparison (compare()) also runs the real linkage:
 *     the VP on the simulator writes o[], sh_nv50_link's VP_RESULT_MAP and
 *     FP_INTERPOLANT_CTRL route it into the FP's v[] (perspective inputs
 *     as value / w, as the hardware stores them), and the FP's colour must
 *     match the per-stage chain.
 *
 * Tolerance (backend/nv50/design.md section 5): max(the test's tolerance,
 * 2^-14). A mismatch with the interpreter is accepted only if switching
 * exactly ONE documented hardware behaviour to the interpreter's
 * (nv50_modes.h: zero-wins multiply, G92 saturate keeping NaN, SFU
 * approximation, mad product truncation, min/max zero sign; the same search
 * test_nv50.c uses) makes the outputs match; the interpreter's outputs then go
 * downstream (the difference is the documented one, not an FF error).
 * During the Windows-data cases no such difference is accepted: there it
 * would mean the HAL configuration changes a recorded Windows result.
 *
 * Random states: 1000 by default (a few seconds); FF_RANDOM=n for more.
 */
#define FF_NO_MAIN
#include "test_ff.c"

#include "nv50_modes.h"

#define NV50_TOL (1.0f / 16384.0f)
#define ALLOWED (NV50_MODE_IEEE | NV50_MODE_FNZ | NV50_MODE_LIBM | NV50_MODE_MADRN | NV50_MODE_ZSIGN)

static u32 nv_vp, nv_fp, nv_chain, nv_chain_skip;
static u32 nv_explained[6];          /* per flag bit: stage runs / chains explained by that behaviour */
static const char *const mode_name[6] = {
    "zero-wins multiply", "G92 saturate keeps NaN", "SFU approximation", "range clamp NaN",
    "mad product truncation", "min/max zero sign"
};

static int mode_bit(int r)
{
    int b = 0;
    while (b < 5 && !(r & (1 << b))) b++;
    return b;
}

/* a mismatch: accept exactly one documented behaviour, never in Windows data */
static int judge(const char *what, int r)
{
    if (r == 0) return 0;
    if (r > 0 && nv50_mode_bits(r) == 1 && !ff_windows_data) {
        nv_explained[mode_bit(r)]++;
        if (getenv("FF_VERBOSE")) printf("  %s: documented hardware difference: %s\n", what, mode_name[mode_bit(r)]);
        return 1;
    }
    if (r > 0 && nv50_mode_bits(r) == 1)
        CHECK(0, "%s: in a WINDOWS-DATA case the simulator differs from the interpreter by '%s': "
              "the HAL configuration changes a recorded Windows result", what, mode_name[mode_bit(r)]);
    else if (r > 0)
        CHECK(0, "%s: simulator differs from the interpreter by more than one documented behaviour (mode 0x%x)",
              what, (unsigned)r);
    else
        CHECK(0, "%s: simulator differs from the interpreter, not explained by a documented behaviour", what);
    return -1;
}

/* ------------------------------------------------- per-stage simulator run */

struct stage_ctx {
    const struct sh_ir_module *m;
    const struct sh_program *p;
    const struct sh_interp_io *io;
    float hal[IR_MAX_IO][4];         /* outputs in the HAL configuration */
    int err;
    int discarded;                   /* both discarded the pixel (no outputs) */
};

static int stage_try(void *vc, int mode)
{
    struct stage_ctx *c = (struct stage_ctx *)vc;
    const struct sh_ir_module *m = c->m;
    struct nv50_sim_io sio;
    char err[256];
    u32 k, ch;
    memset(&sio, 0, sizeof sio);
    memcpy(sio.inputs, c->io->inputs, sizeof sio.inputs);
    sio.consts = c->io->fconst;
    sio.nconst = c->io->nfconst;
    memcpy(sio.bumpenv, c->io->bumpenv, sizeof sio.bumpenv);
    for (k = 0; k < 16; k++) sio.tex[k] = c->io->tex[k];
    nv50_modes_io(&sio, mode);
    if (nv50_sim_run_program(c->p, &sio, err, sizeof err)) {
        if (!c->err) CHECK(0, "simulator (%s program): %s", m->stage ? "pixel" : "vertex", err);
        c->err = 1;
        return -1;
    }
    if (mode == 0) memcpy(c->hal, sio.outputs, sizeof c->hal);
    /* a discarded pixel (the colour key's KIL) writes nothing: both must
     * discard, and there are no outputs to compare */
    if (sio.discarded || c->io->discarded) {
        if (mode == 0) checks++;
        if (sio.discarded != c->io->discarded) {
            if (mode == 0 && getenv("FF_VERBOSE"))
                printf("    pixel program: simulator %s, interpreter %s\n", sio.discarded ? "discards" : "keeps",
                       c->io->discarded ? "discards" : "keeps");
            return -1;
        }
        if (mode == 0) c->discarded = 1;
        return 0;
    }
    for (k = 0; k < m->noutput; k++) {
        u32 want = m->outputs[k].mask;
        if (m->outputs[k].flags & IR_IOF_SCALAR) want &= 1u;
        for (ch = 0; ch < 4; ch++) {
            if (!(want & (1u << ch))) continue;
            if (mode == 0) checks++;
            if (!(sio.written[k] & (1u << ch))) {
                if (mode == 0) CHECK(0, "output %s%u.%c not written by the NV50 program",
                                     ir_semantic_name(m->outputs[k].usage), m->outputs[k].usage_index, "xyzw"[ch]);
                return -1;
            }
            if (!sh_float_close(sio.outputs[k][ch], c->io->outputs[k][ch], NV50_TOL)) {
                if (mode == 0 && getenv("FF_VERBOSE"))
                    printf("    %s program output %s%u.%c: simulator %.9g, interpreter %.9g\n", m->stage ? "pixel" : "vertex",
                           ir_semantic_name(m->outputs[k].usage), m->outputs[k].usage_index, "xyzw"[ch],
                           (double)sio.outputs[k][ch], (double)c->io->outputs[k][ch]);
                return -1;
            }
        }
    }
    return 0;
}

static int sim_stage(const struct sh_ir_module *m, struct sh_interp_io *io)
{
    struct stage_ctx c;
    struct sh_program p;
    struct sh_diag d;
    u32 k;
    int r;

    r = sh_nv50_compile(m, &p, &d);
    CHECK(r == SH_OK, "nv50 compile (%s program): %s", m->stage ? "pixel" : "vertex", d.msg);
    if (r) return -1;
    if (m->stage) nv_fp++; else nv_vp++;
    memset(&c, 0, sizeof c);
    c.m = m; c.p = &p; c.io = io;
    r = nv50_explain(stage_try, &c, ALLOWED);
    sh_program_free(&p);
    if (c.err) return -1;
    r = judge(m->stage ? "pixel program" : "vertex program", r);
    if (r < 0) return -1;
    /* downstream checks (reference, Windows results) judge the backend's
     * output; a documented difference keeps the interpreter's */
    if (r == 0 && !c.discarded) for (k = 0; k < m->noutput; k++) memcpy(io->outputs[k], c.hal[k], 16);
    return 0;
}

/* ------------------------------------- VP -> o[] -> VP_RESULT_MAP -> v[] -> FP */

struct chain_ctx {
    const char *what;
    const struct scene *sc;
    const struct sh_program *vp, *fp;
    const struct sh_nv50_linkage *lk;
    const struct sh_interp_io *vin;
    const float *colour;
    float tol;
    int err, skipped;
};

/* the two programs as the 3D class connects them */
static int chain_try(void *vc, int mode)
{
    static float ucb[4096][4], fcb[4096][4], acb[16][4];
    struct chain_ctx *cx = (struct chain_ctx *)vc;
    const struct sh_program *vp = cx->vp, *fp = cx->fp;
    struct nv50_sim *s = (struct nv50_sim *)calloc(1, sizeof *s), *f = (struct nv50_sim *)calloc(1, sizeof *f);
    u8 map[68];
    float hpos_w, got[4];
    u32 k, c, word = 0, attr, off, cnt, j;
    int r = -1;

    if (!s || !f) goto out;
    nv50_sim_init(s, NV50_SIM_VP);
    nv50_modes_sim(s, mode);                    /* mode 0: the HAL's ISA_FLAGS.MUL_ZERO_WINS etc. */
    s->gpr_limit = vp->nv50.gpr_count;
    for (attr = 0; attr < 16; attr++) {
        u32 en = (vp->nv50.vp_attr_en[attr / 8] >> ((attr % 8) * 4)) & 15u;
        for (c = 0; c < 4; c++) if (en & (1u << c)) {
            float v = 0.0f;
            for (k = 0; k < vp->nv50.ninput; k++) if (vp->nv50.in[k].hw == attr) v = cx->vin->inputs[vp->nv50.in[k].ir_slot][c];
            memcpy(&s->attr[word++], &v, 4);
        }
    }
    sh_nv50_build_user_cb(vp, (const float (*)[4])VSC, FFVS_CONST_COUNT, ucb, vp->nv50.user_cb_vec4);
    s->cb[vp->nv50.cb_user] = &ucb[0][0];
    s->cb_bytes[vp->nv50.cb_user] = vp->nv50.user_cb_vec4 * 16;
    if (nv50_sim_exec(s, vp->code, vp->code_words)) {
        if (!cx->err) CHECK(0, "%s: chain: VP simulation: %s", cx->what, s->err);
        cx->err = 1;
        goto out;
    }
    for (k = 0; k < cx->lk->result_map_words; k++) for (c = 0; c < 4; c++) map[4 * k + c] = (u8)(cx->lk->result_map[k] >> (8 * c));
    memcpy(&hpos_w, &s->out[map[3]], 4);
    if (!(fabsf(hpos_w) > 1e-3f) || !isfinite(hpos_w)) { cx->skipped = 1; r = 0; goto out; }  /* no pixel for w ~ 0 */

    nv50_sim_init(f, NV50_SIM_FP);
    nv50_modes_sim(f, mode);
    f->gpr_limit = fp->nv50.gpr_count;
    off = (cx->lk->fp_interp >> 8) & 0xff;
    cnt = cx->lk->fp_interp & 0xff;
    f->vary[0] = 1.0f / hpos_w;                 /* UMASK = w: interpolant 0 is 1/w */
    for (j = 0; j < cnt; j++) {
        u32 e8 = map[off + j];
        float v;
        if (e8 == 0x40) v = 0.0f;
        else if (e8 == 0x41) v = 1.0f;
        else memcpy(&v, &s->out[e8], 4);
        f->vary[1 + j] = v / hpos_w;            /* perspective inputs carry value / w */
    }
    sh_nv50_build_user_cb(fp, (const float (*)[4])PSC, FFPS_CONST_COUNT, fcb, fp->nv50.user_cb_vec4);
    f->cb[fp->nv50.cb_user] = &fcb[0][0];
    f->cb_bytes[fp->nv50.cb_user] = (fp->nv50.user_cb_vec4 ? fp->nv50.user_cb_vec4 : 1) * 16;
    sh_nv50_build_aux_cb(fp, (const float (*)[4])BUMPENV, acb, 16);
    f->cb[fp->nv50.cb_aux] = &acb[0][0];
    f->cb_bytes[fp->nv50.cb_aux] = 16 * 16;
    for (k = 0; k < 8; k++) f->tex[k] = &cx->sc->texture[k];
    if (nv50_sim_exec(f, fp->code, fp->code_words)) {
        if (!cx->err) CHECK(0, "%s: chain: FP simulation: %s", cx->what, f->err);
        cx->err = 1;
        goto out;
    }
    for (c = 0; c < 4; c++) memcpy(&got[c], &f->r[c], 4);
    if (close4(got, cx->colour, cx->tol > NV50_TOL ? cx->tol : NV50_TOL)) r = 0;
    else if (mode == 0 && getenv("FF_VERBOSE"))
        printf("    %s: linked VP -> FP colour " V4 ", per-stage runs " V4 "\n", cx->what, A4(got), A4(cx->colour));
out:
    free(s);
    free(f);
    return r;
}

static void chain(const char *what, const struct scene *sc, const struct progs *pr,
                  const struct sh_interp_io *vin, const float colour[4], float tol)
{
    struct sh_program vp, fp;
    struct sh_nv50_linkage lk;
    struct sh_diag d;
    struct chain_ctx cx;
    char name[160];
    int r;

    if (sh_nv50_compile(&pr->vs, &vp, &d)) { CHECK(0, "%s: chain: vp compile: %s", what, d.msg); return; }
    if (sh_nv50_compile(&pr->ps, &fp, &d)) { CHECK(0, "%s: chain: fp compile: %s", what, d.msg); sh_program_free(&vp); return; }
    r = sh_nv50_link(&vp, &fp, &lk, &d);
    CHECK(r == 0, "%s: sh_nv50_link: %s", what, d.msg);
    if (r) goto out;
    /* the constant-space size the HAL is told to bind covers the FF layout */
    CHECK(vp.nv50.user_cb_vec4 >= pr->vs.const_count && fp.nv50.user_cb_vec4 >= pr->ps.const_count,
          "%s: user c-space smaller than the constants read", what);
    if (pr->vk.blend_indexed)
        CHECK(vp.nv50.const_rel && vp.nv50.user_cb_vec4 == FFVS_CONST_COUNT,
              "%s: indexed blending binds %u vec4, palette needs %u", what, (unsigned)vp.nv50.user_cb_vec4, FFVS_CONST_COUNT);
    memset(&cx, 0, sizeof cx);
    cx.what = what; cx.sc = sc; cx.vp = &vp; cx.fp = &fp; cx.lk = &lk; cx.vin = vin; cx.colour = colour; cx.tol = tol;
    r = nv50_explain(chain_try, &cx, ALLOWED);
    if (cx.err) goto out;
    if (cx.skipped) { nv_chain_skip++; goto out; }
    snprintf(name, sizeof name, "%s: linked chain", what);
    if (judge(name, r) >= 0) nv_chain++;
out:
    sh_program_free(&vp);
    sh_program_free(&fp);
}

int main(void)
{
    int r, b;
    ff_vs_hook = sim_stage;
    ff_ps_hook = sim_stage;
    ff_chain_hook = chain;
    ff_random_n = 1000;
    r = ff_run_all("test_ff_nv50");
    printf("  NV50 (HAL configuration, bit-exact FP/SFU): %u vertex and %u pixel program runs, %u linked VP -> FP chains"
           " (%u skipped: w ~ 0)\n", nv_vp, nv_fp, nv_chain, nv_chain_skip);
    printf("  documented hardware differences from the interpreter (stage runs + chains):");
    for (b = 0; b < 6; b++) if (b != 3) printf(" %u %s%s", nv_explained[b], mode_name[b], b < 5 ? "," : "");
    printf("\n");
    return r;
}
