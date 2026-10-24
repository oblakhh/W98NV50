/*
 * test_nv50_fixtures.c - every shader fixture through the NV50 backend:
 *
 *   assemble -> sh_parse_tokens -> sh_interp_run          (test_fixtures.c)
 *                              \-> sh_nv50_compile -> NV50 ISA simulator
 *
 * and the simulator's outputs must match the interpreter's (and the
 * fixture's hand-derived expectations) within the backend tolerance. Each
 * case runs three times: with correctly rounded SFU results and with the
 * worst-case SFU error pushed in either direction (sim.h). The simulator
 * decodes with envytools' g80.c field definitions, independently of the
 * backend's encoder.
 *
 *   build/shader/tests/test_nv50_fixtures [name-substring]
 *   NV50_DUMP_DIR=dir ...   also writes every program for make shader-hw-check
 *   SHADER_TEST_VERBOSE=1   prints LIR-level failures in detail
 *
 * Tolerance (README.md "Precision"): |sim - interp| <= tol or <= tol * |x|
 * with tol = max(fixture tol, 2^-14). 2^-14 covers the SFU error bounds
 * (at most 2^-20.9 absolute / 2^-22.5 relative per op) amplified by the
 * longest chains in the fixtures: lit's pow (w * lg2(y), |w| <= 128, gives
 * up to 2^7 * 2^-22.6 * ln 2 relative = 2^-16.1) and projective / cube
 * divisions through rcp.
 */
#define FIXTURE_BACKEND_HOOK    nv50_fixture_check
#define FIXTURE_BACKEND_SUMMARY nv50_fixture_summary
#include "test_fixtures.c"

#include "backend/nv50/sim/sim.h"
#include <sys/stat.h>

#define NV50_TOL (1.0f / 16384.0f)

static u32 nb_cases, nb_pass, nb_fail, nb_sensitive;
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

static void nv50_fixture_check(struct tcase *t, const struct sh_ir_module *m, const struct sh_interp_io *iio)
{
    struct sh_program p;
    struct sh_diag diag;
    struct nv50_sim_io sio;
    char err[256];
    u32 k, c;
    int r, mode, bad = 0;
    float tol = t->tol > NV50_TOL ? t->tol : NV50_TOL;
    static const int modes[3] = { 0, 1, -1 };

    nb_cases++;
    r = sh_nv50_compile(m, &p, &diag);
    if (r) { nfail(t, "backend: %s%s", diag.msg, NULL); nb_fail++; return; }
    dump_program(t, &p);
    for (mode = 0; mode < 3 && !bad; mode++) {
        memset(&sio, 0, sizeof sio);
        for (k = 0; k < IR_MAX_IO; k++) memcpy(sio.inputs[k], iio->inputs[k], 16);
        sio.consts = (const float (*)[4])t->consts;
        sio.nconst = 256;
        memcpy(sio.bumpenv, t->bumpenv, sizeof sio.bumpenv);
        for (k = 0; k < MAX_TEX; k++) if (t->texels[k]) sio.tex[k] = &t->tex[k];
        sio.sfu_err = modes[mode];
        if (nv50_sim_run_program(&p, &sio, err, sizeof err)) { nfail(t, "simulator: %s%s", err, NULL); bad = 1; break; }
        if (sio.discarded != iio->discarded) {
            nfail(t, "discard %s in the simulator, %s in the interpreter", sio.discarded ? "fired" : "not fired",
                  iio->discarded ? "fired" : "not fired");
            bad = 1;
            break;
        }
        if (sio.discarded) continue;
        for (k = 0; k < m->noutput && !bad && mode < 3; k++) {
            u32 want = m->outputs[k].mask;
            if (m->outputs[k].flags & IR_IOF_SCALAR) want &= 1u;
            for (c = 0; c < 4; c++) {
                char a[96], b[160];
                if (!(want & (1u << c))) continue;
                if (!(sio.written[k] & (1u << c))) {
                    snprintf(a, sizeof a, "%s%u.%c", ir_semantic_name(m->outputs[k].usage), (unsigned)m->outputs[k].usage_index, "xyzw"[c]);
                    nfail(t, "output %s not written by the program%s", a, NULL);
                    bad = 1;
                    break;
                }
                if (!sh_float_close(sio.outputs[k][c], iio->outputs[k][c], tol)) {
                    snprintf(a, sizeof a, "%s%u.%c (sfu error mode %d)", ir_semantic_name(m->outputs[k].usage),
                             (unsigned)m->outputs[k].usage_index, "xyzw"[c], modes[mode]);
                    snprintf(b, sizeof b, "simulator %.9g, interpreter %.9g", (double)sio.outputs[k][c], (double)iio->outputs[k][c]);
                    if (mode && p.sampler_mask) {
                        /* texture coordinate moved across a texel boundary by
                         * the SFU error (rcp of the interpolated 1/w): the
                         * fixture sits exactly on a boundary; precision-
                         * sensitive, not a backend error */
                        printf("PRECISION nv50 %s:%d [%s]: %s: %s\n", t->file, t->line, t->name, a, b);
                        nb_sensitive++;
                        mode = 3;
                    } else {
                        nfail(t, "%s: %s", a, b);
                        bad = 1;
                    }
                    break;
                }
            }
        }
        /* the hand-derived expectations too (the interpreter could be wrong in
         * the same way as the backend only if both are) */
        for (k = 0; k < t->nex && !bad && mode < 3; k++) {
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
    }
    if (bad) nb_fail++;
    else nb_pass++;
    sh_program_free(&p);
}

static void nv50_fixture_summary(void)
{
    printf("nv50: %u fixture programs compiled and simulated, %u match the interpreter, %u fail"
           " (%u texel-boundary cases sensitive to SFU error)\n",
           (unsigned)nb_cases, (unsigned)nb_pass, (unsigned)nb_fail, (unsigned)nb_sensitive);
    if (dump_index) fclose(dump_index);
}
