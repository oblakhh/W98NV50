/*
 * test_ff_nv50.c - the fixed-function programs end to end through the NV50
 * backend:
 *
 *   D3D state -> ff_build_keys -> sh_build_ffvs/ffps -> IR --+-> interpreter
 *                                                            +-> sh_nv50_compile -> ISA simulator
 *
 * It includes test_ff.c (as test_nv50_fixtures.c includes test_fixtures.c)
 * and runs all of it - the Windows results recorded in Wine's d3d9 tests,
 * the comparisons with the independent D3D reference, the random states -
 * with two hooks:
 *
 *   - every vertex and pixel program run is repeated on the simulator
 *     (sh_nv50_compile, constants uploaded per backend/nv50/README.md
 *     section 1 through nv50_sim_run_program / sh_nv50_build_user_cb and
 *     _aux_cb), three times with the SFU error models of sim.h, and must
 *     match the interpreter within the backend tolerance; the simulator's
 *     results (correctly rounded SFU) then replace the interpreter's, so
 *     the reference and Windows comparisons judge the backend's output;
 *   - every reference comparison (compare()) also runs the real linkage:
 *     the VP on the simulator writes o[], sh_nv50_link's VP_RESULT_MAP and
 *     FP_INTERPOLANT_CTRL route it into the FP's v[] (perspective inputs
 *     as value / w, as the hardware stores them), and the FP's colour must
 *     match the semantic-linked interpreter chain.
 *
 * Tolerance (backend README section 5): max(the test's tolerance, 2^-14).
 * Under the pushed SFU error models a mismatch is counted as precision-
 * sensitive (a discontinuity such as a range test, spot cone edge,
 * N.L > 0 or a texel/cube-face choice moved by the SFU error), not as a
 * failure; with correctly rounded SFU results every mismatch fails.
 *
 * Random states: 1000 by default (about a second); FF_RANDOM=n for more.
 */
#define FF_NO_MAIN
#include "test_ff.c"

#include "backend/nv50/sim/sim.h"

#define NV50_TOL (1.0f / 16384.0f)

static u32 nv_vp, nv_fp, nv_chain, nv_chain_skip, nv_sensitive;

static int sim_stage(const struct sh_ir_module *m, struct sh_interp_io *io)
{
    static const int modes[3] = { 0, 1, -1 };
    static float first[IR_MAX_IO][4];
    struct sh_program p;
    struct sh_diag d;
    struct nv50_sim_io sio;
    char err[256];
    u32 k, c;
    int mode, r;

    r = sh_nv50_compile(m, &p, &d);
    CHECK(r == SH_OK, "nv50 compile (%s program): %s", m->stage ? "pixel" : "vertex", d.msg);
    if (r) return -1;
    if (m->stage) nv_fp++; else nv_vp++;
    for (mode = 0; mode < 3; mode++) {
        int sensitive = 0;
        memset(&sio, 0, sizeof sio);
        memcpy(sio.inputs, io->inputs, sizeof sio.inputs);
        sio.consts = io->fconst;
        sio.nconst = io->nfconst;
        memcpy(sio.bumpenv, io->bumpenv, sizeof sio.bumpenv);
        for (k = 0; k < 16; k++) sio.tex[k] = io->tex[k];
        sio.sfu_err = modes[mode];
        r = nv50_sim_run_program(&p, &sio, err, sizeof err);
        CHECK(r == 0, "simulator (%s program): %s", m->stage ? "pixel" : "vertex", err);
        if (r) { sh_program_free(&p); return -1; }
        for (k = 0; k < m->noutput && !sensitive; k++) {
            u32 want = m->outputs[k].mask;
            if (m->outputs[k].flags & IR_IOF_SCALAR) want &= 1u;
            for (c = 0; c < 4; c++) {
                if (!(want & (1u << c))) continue;
                CHECK(sio.written[k] & (1u << c), "output %s%u.%c not written by the NV50 program",
                      ir_semantic_name(m->outputs[k].usage), m->outputs[k].usage_index, "xyzw"[c]);
                if (sh_float_close(sio.outputs[k][c], io->outputs[k][c], NV50_TOL)) continue;
                if (mode) { nv_sensitive++; sensitive = 1; break; }
                CHECK(0, "%s program output %s%u.%c: simulator %.9g, interpreter %.9g",
                      m->stage ? "pixel" : "vertex", ir_semantic_name(m->outputs[k].usage),
                      m->outputs[k].usage_index, "xyzw"[c], (double)sio.outputs[k][c], (double)io->outputs[k][c]);
            }
        }
        if (mode == 0) memcpy(first, sio.outputs, sizeof first);
    }
    /* downstream checks (reference, Windows results) judge the backend's output */
    for (k = 0; k < m->noutput; k++) memcpy(io->outputs[k], first[k], 16);
    sh_program_free(&p);
    return 0;
}

/* VP -> o[] -> VP_RESULT_MAP -> v[] -> FP, as the 3D class connects them */
static void chain(const char *what, const struct scene *sc, const struct progs *pr,
                  const struct sh_interp_io *vin, const float colour[4], float tol)
{
    static float ucb[4096][4], fcb[4096][4], acb[16][4];
    struct sh_program vp, fp;
    struct sh_nv50_linkage lk;
    struct sh_diag d;
    struct nv50_sim *s = NULL, *f = NULL;
    u8 map[68];
    float hpos_w, got[4];
    u32 k, c, word = 0, attr, off, cnt, j;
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

    s = (struct nv50_sim *)calloc(1, sizeof *s);
    f = (struct nv50_sim *)calloc(1, sizeof *f);
    if (!s || !f) goto out;
    nv50_sim_init(s, NV50_SIM_VP);
    s->gpr_limit = vp.nv50.gpr_count;
    for (attr = 0; attr < 16; attr++) {
        u32 en = (vp.nv50.vp_attr_en[attr / 8] >> ((attr % 8) * 4)) & 15u;
        for (c = 0; c < 4; c++) if (en & (1u << c)) {
            float v = 0.0f;
            for (k = 0; k < vp.nv50.ninput; k++) if (vp.nv50.in[k].hw == attr) v = vin->inputs[vp.nv50.in[k].ir_slot][c];
            memcpy(&s->attr[word++], &v, 4);
        }
    }
    sh_nv50_build_user_cb(&vp, (const float (*)[4])VSC, FFVS_CONST_COUNT, ucb, vp.nv50.user_cb_vec4);
    s->cb[vp.nv50.cb_user] = &ucb[0][0];
    s->cb_bytes[vp.nv50.cb_user] = vp.nv50.user_cb_vec4 * 16;
    r = nv50_sim_exec(s, vp.code, vp.code_words);
    CHECK(r == 0, "%s: chain: VP simulation: %s", what, s->err);
    if (r) goto out;
    for (k = 0; k < lk.result_map_words; k++) for (c = 0; c < 4; c++) map[4 * k + c] = (u8)(lk.result_map[k] >> (8 * c));
    memcpy(&hpos_w, &s->out[map[3]], 4);
    if (!(fabsf(hpos_w) > 1e-3f) || !isfinite(hpos_w)) { nv_chain_skip++; goto out; }  /* no pixel for w ~ 0 */

    nv50_sim_init(f, NV50_SIM_FP);
    f->gpr_limit = fp.nv50.gpr_count;
    off = (lk.fp_interp >> 8) & 0xff;
    cnt = lk.fp_interp & 0xff;
    f->vary[0] = 1.0f / hpos_w;                 /* UMASK = w: interpolant 0 is 1/w */
    for (j = 0; j < cnt; j++) {
        u32 e8 = map[off + j];
        float v;
        if (e8 == 0x40) v = 0.0f;
        else if (e8 == 0x41) v = 1.0f;
        else memcpy(&v, &s->out[e8], 4);
        f->vary[1 + j] = v / hpos_w;            /* perspective inputs carry value / w */
    }
    sh_nv50_build_user_cb(&fp, (const float (*)[4])PSC, FFPS_CONST_COUNT, fcb, fp.nv50.user_cb_vec4);
    f->cb[fp.nv50.cb_user] = &fcb[0][0];
    f->cb_bytes[fp.nv50.cb_user] = (fp.nv50.user_cb_vec4 ? fp.nv50.user_cb_vec4 : 1) * 16;
    sh_nv50_build_aux_cb(&fp, (const float (*)[4])BUMPENV, acb, 16);
    f->cb[fp.nv50.cb_aux] = &acb[0][0];
    f->cb_bytes[fp.nv50.cb_aux] = 16 * 16;
    for (k = 0; k < 8; k++) f->tex[k] = &sc->texture[k];
    r = nv50_sim_exec(f, fp.code, fp.code_words);
    CHECK(r == 0, "%s: chain: FP simulation: %s", what, f->err);
    if (r) goto out;
    for (c = 0; c < 4; c++) memcpy(&got[c], &f->r[c], 4);
    CHECK(close4(got, colour, tol > NV50_TOL ? tol : NV50_TOL),
          "%s: linked VP -> FP colour " V4 ", per-stage runs " V4, what, A4(got), A4(colour));
    nv_chain++;
out:
    free(s);
    free(f);
    sh_program_free(&vp);
    sh_program_free(&fp);
}

int main(void)
{
    int r;
    ff_vs_hook = sim_stage;
    ff_ps_hook = sim_stage;
    ff_chain_hook = chain;
    ff_random_n = 1000;
    r = ff_run_all("test_ff_nv50");
    printf("  NV50: %u vertex and %u pixel program runs on the simulator, %u linked VP -> FP chains"
           " (%u skipped: w ~ 0), %u precision-sensitive under the SFU error models\n",
           nv_vp, nv_fp, nv_chain, nv_chain_skip, nv_sensitive);
    return r;
}
