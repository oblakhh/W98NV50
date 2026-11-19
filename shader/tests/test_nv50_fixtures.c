/* SPDX-License-Identifier: MIT */
/*
 * test_nv50_fixtures.c - every shader fixture through the NV50 backend:
 *
 *   assemble -> sh_parse_tokens -> sh_interp_run          (test_fixtures.c)
 *                              \-> sh_nv50_compile -> NV50 ISA simulator
 *
 * and the simulator's outputs must match the interpreter's (and the
 * fixture's hand-derived expectations) within the backend tolerance. The
 * simulator decodes with envytools' g80.c field definitions, independently
 * of the backend's encoder, and computes with envytools' bit-exact models
 * of the G80-family FP ALU and SFU (sim/nvhw), in the configuration the HAL
 * uses (ISA_FLAGS.MUL_ZERO_WINS set, G92 saturate). A mismatch that the
 * IEEE multiply or a NaN-flushing saturate (the interpreter's semantics)
 * explains is reported as HWDIFF, a documented hardware difference
 * (backend/nv50/design.md section 5), not as a failure.
 *
 *   build/shader/tests/test_nv50_fixtures [name-substring]
 *   NV50_DUMP_DIR=dir ...   also writes every program for make shader-hw-check
 *   SHADER_TEST_VERBOSE=1   prints LIR-level failures in detail
 *
 * Tolerance (backend/nv50/design.md section 5): |sim - interp| <= tol or <=
 * tol * |x| with tol = max(fixture tol, 2^-14). It covers the difference
 * between the hardware's SFU approximations (measured on the nvhw model: rcp
 * 2^-23.28 relative, rsqrt 2^-22.94, ex2 2^-22.71, sin/cos 2^-21.49 absolute,
 * lg2 about 2^-22 absolute) and the interpreter's libm, amplified by the
 * longest chains in the fixtures: lit's pow (w * lg2(y), |w| <= 128, up to
 * 2^7 * 2^-22 * ln 2 = 2^-15.5 relative) and projections through rcp.
 */
#define FIXTURE_BACKEND_HOOK    nv50_fixture_check
#define FIXTURE_BACKEND_SUMMARY nv50_fixture_summary
#include "test_fixtures.c"

#include "backend/nv50/sim/sim.h"
#include <sys/stat.h>

#define NV50_TOL (1.0f / 16384.0f)

static u32 nb_cases, nb_pass, nb_fail, nb_hwdiff;
static FILE *dump_index;
static u32 dump_seq;

static void dump_program(const struct tcase *t, const struct sh_program *p)
{
    const char *dir = getenv("NV50_DUMP_DIR");
    char path[512];
    FILE *f;
    u32 k;
    if (!dir) return;
    if (!dump_index) {
        snprintf(path, sizeof path, "%s/index.txt", dir);
        dump_index = fopen(path, "a");
        if (!dump_index) return;
    }
    snprintf(path, sizeof path, "%s/fx%04u.words", dir, (unsigned)dump_seq);
    f = fopen(path, "w");
    if (!f) return;
    for (k = 0; k < p->code_words; k++) fprintf(f, "0x%08x%s", (unsigned)p->code[k], (k & 1) ? "\n" : " ");
    fclose(f);
    fprintf(dump_index, "fx%04u %s %s:%d %s\n", (unsigned)dump_seq, p->stage == SH_STAGE_VERTEX ? "vp" : "fp",
            t->file, t->line, t->name);
    fflush(dump_index);
    dump_seq++;
}

static void nfail(struct tcase *t, const char *fmt, const char *a, const char *b)
{
    printf("FAIL nv50 %s:%d [%s]: ", t->file, t->line, t->name);
    printf(fmt, a ? a : "", b ? b : "");
    printf("\n");
    n_fail++;
}

/* run p in the given hardware mode; 0 = outputs (and discard) match the
 * interpreter, 1 = mismatch (described in why), -1 = simulator error */
static int run_mode(struct tcase *t, const struct sh_ir_module *m, const struct sh_interp_io *iio,
                    const struct sh_program *p, int ieee_mul, int sat_fnz, float tol,
                    struct nv50_sim_io *sio, char *why, size_t whylen)
{
    char err[200];
    u32 k, c;
    memset(sio, 0, sizeof *sio);
    for (k = 0; k < IR_MAX_IO; k++) memcpy(sio->inputs[k], iio->inputs[k], 16);
    sio->consts = (const float (*)[4])t->consts;
    sio->nconst = 256;
    memcpy(sio->bumpenv, t->bumpenv, sizeof sio->bumpenv);
    for (k = 0; k < MAX_TEX; k++) if (t->texels[k]) sio->tex[k] = &t->tex[k];
    sio->zero_wins = !ieee_mul;                  /* the HAL's ISA_FLAGS.MUL_ZERO_WINS */
    sio->sat_fnz = sat_fnz;
    if (nv50_sim_run_program(p, sio, err, sizeof err)) { snprintf(why, whylen, "simulator: %s", err); return -1; }
    if (sio->discarded != iio->discarded) {
        snprintf(why, whylen, "discard %s in the simulator, %s in the interpreter",
                 sio->discarded ? "fired" : "not fired", iio->discarded ? "fired" : "not fired");
        return 1;
    }
    if (sio->discarded) return 0;
    for (k = 0; k < m->noutput; k++) {
        u32 want = m->outputs[k].mask;
        if (m->outputs[k].flags & IR_IOF_SCALAR) want &= 1u;
        for (c = 0; c < 4; c++) {
            if (!(want & (1u << c))) continue;
            if (!(sio->written[k] & (1u << c))) {
                snprintf(why, whylen, "output %s%u.%c not written by the program",
                         ir_semantic_name(m->outputs[k].usage), (unsigned)m->outputs[k].usage_index, "xyzw"[c]);
                return -1;
            }
            if (!sh_float_close(sio->outputs[k][c], iio->outputs[k][c], tol)) {
                snprintf(why, whylen, "%s%u.%c: simulator %.9g, interpreter %.9g",
                         ir_semantic_name(m->outputs[k].usage), (unsigned)m->outputs[k].usage_index, "xyzw"[c],
                         (double)sio->outputs[k][c], (double)iio->outputs[k][c]);
                return 1;
            }
        }
    }
    return 0;
}

static void nv50_fixture_check(struct tcase *t, const struct sh_ir_module *m, const struct sh_interp_io *iio)
{
    struct sh_program p;
    struct sh_diag diag;
    struct nv50_sim_io sio;
    char why[256], why2[256];
    u32 k, c;
    int r, bad = 0;
    float tol = t->tol > NV50_TOL ? t->tol : NV50_TOL;

    nb_cases++;
    r = sh_nv50_compile(m, &p, &diag);
    if (r) { nfail(t, "backend: %s%s", diag.msg, NULL); nb_fail++; return; }
    dump_program(t, &p);
    /* the HAL's configuration: MUL_ZERO_WINS set, G92 saturate */
    r = run_mode(t, m, iio, &p, 0, 0, tol, &sio, why, sizeof why);
    if (r > 0) {
        /* explained by a documented hardware difference
         * (backend/nv50/design.md section 5)? IEEE multiplication (0 * inf =
         * NaN, as the interpreter), or a NaN-flushing saturate (the
         * interpreter's sat; G92 keeps NaN) */
        static const int modes[3][2] = { { 1, 0 }, { 0, 1 }, { 1, 1 } };
        static const char *const names[3] = { "zero-wins multiply", "G92 saturate keeps NaN",
                                              "zero-wins multiply and G92 saturate" };
        struct nv50_sim_io alt;
        int i;
        for (i = 0; i < 3; i++) {
            if (run_mode(t, m, iio, &p, modes[i][0], modes[i][1], tol, &alt, why2, sizeof why2) == 0) {
                printf("HWDIFF nv50 %s:%d [%s]: %s (documented: %s)\n", t->file, t->line, t->name, why, names[i]);
                nb_hwdiff++;
                sh_program_free(&p);
                return;
            }
        }
    }
    if (r) { nfail(t, "%s%s", why, NULL); bad = 1; }
    /* the hand-derived expectations too (the interpreter could be wrong in
     * the same way as the backend only if both are) */
    for (k = 0; k < t->nex && !bad && !sio.discarded; k++) {
        const struct expect *e = &t->ex[k];
        s32 s = out_slot(m, e->name);
        if (s < 0) continue;
        for (c = 0; c < 4; c++) {
            char a[64], b[96];
            if (!(e->mask & (1u << c)) || !(sio.written[s] & (1u << c))) continue;
            if (!sh_float_close(sio.outputs[s][c], e->v[c], tol)) {
                snprintf(a, sizeof a, "%s.%c", e->name, "xyzw"[c]);
                snprintf(b, sizeof b, "simulator %.9g, expected %.9g", (double)sio.outputs[s][c], (double)e->v[c]);
                nfail(t, "%s = %s", a, b);
                bad = 1;
                break;
            }
        }
    }
    if (bad) nb_fail++;
    else nb_pass++;
    sh_program_free(&p);
}

static void nv50_fixture_summary(void)
{
    printf("nv50: %u fixture programs compiled and simulated, %u match the interpreter, %u differ in a"
           " documented hardware behaviour, %u fail\n",
           (unsigned)nb_cases, (unsigned)nb_pass, (unsigned)nb_hwdiff, (unsigned)nb_fail);
    if (dump_index) fclose(dump_index);
}
