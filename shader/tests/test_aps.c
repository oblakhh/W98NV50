/* SPDX-License-Identifier: MIT */
/*
 * test_aps.c - 3DMark2001 SE's Advanced Pixel Shader water (ps_1_4, the
 * 48 tokens nv50hal logged in the VM on 2026-11-08) through the NV50
 * backend: where its five texture fetches land, and the PsDebug bisecting
 * aids (sh_parse_opts.debug, hal32/design.md "PsDebug").
 *
 *  1. every fetch's register block starts on a multiple of 4 (ra.c: one
 *     aligned group of four per fetch, never shared by two fetches in
 *     flight; docs/history/hardware-2026-12-13.md 2026-11-08), and SH_DEBUG_TEX_UNALIGNED
 *     gives back exactly the placement the water ran with when its blocks
 *     were recorded ($r1 $r11 $r7 $r15 $r19);
 *  2. the output modes keep the five fetches where the plain program has
 *     them (mode 5 excepted, it keeps r0.xy alive longer) and show what
 *     they say: the interpreter run of the debug module equals the run of
 *     a shader that outputs the same value by itself;
 *  3. every variant the simulator can run (aligned blocks: it rejects
 *     anything else) against the interpreter, with the HAL's
 *     MUL_ZERO_WINS; SH_DEBUG_TEX_WAIT puts a wait right after each fetch,
 *     SH_DEBUG_TEX_LOD0 turns them into texlod.
 *
 *   build/shader/tests/test_aps [-v]
 *   NV50_DUMP_DIR=dir   also writes every program for make shader-hw-check
 */
#include "shader.h"
#include "ir/ir.h"
#include "interp/interp.h"
#include "backend/nv50/sim/sim.h"
#include "backend/nv50/isa.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TOL (1.0f / 16384.0f)

static u32 n_fail, n_check;
static int verbose;
static FILE *dump_index;
static u32 dump_seq;

#define CHECK(c, ...) do { n_check++; if (!(c)) { n_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* for make shader-hw-check (shader/tests/nv50_hw_check.py: envydis must
 * decode every instruction, envyas must give the same words back) */
static void dump_program(u32 debug, const struct sh_program *p)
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
    snprintf(path, sizeof path, "%s/aps%04u.words", dir, (unsigned)dump_seq);
    f = fopen(path, "w");
    if (!f) return;
    for (k = 0; k < p->code_words; k++) fprintf(f, "0x%08x%s", (unsigned)p->code[k], (k & 1) ? "\n" : " ");
    fclose(f);
    fprintf(dump_index, "aps%04u fp APS water, debug %x\n", (unsigned)dump_seq, (unsigned)debug);
    fflush(dump_index);
    dump_seq++;
}

/* the debugcon log of the aps run of 2026-11-08 (not in the repository),
 * "pixel shader 1, 192 bytes, version ffff0104" */
static const u32 aps[48] = {
    0xffff0104,
    0x00000042, 0x800f0000, 0xb0e40000,             /*  1 texld r0, t0 (Q8W8V8U8 bump map) */
    0x00000040, 0x80030001, 0xbaf40001,             /*  4 texcrd r1.xy, t1_dw.xyw */
    0x00000040, 0x80070002, 0xb0e40002,             /*  7 texcrd r2.xyz, t2 */
    0x00000059, 0x80030001, 0x80e40001, 0x80e40000, /* 10 bem r1.xy, r1, r0 */
    0x00000001, 0x80040001, 0x80aa0002,             /* 14 mov r1.z, r2.z */
    0x00000002, 0x80070002, 0x80e40001, 0x80e40002, /* 17 add r2.xyz, r1, r2 */
    0x0000fffd,                                     /* 21 phase */
    0x00000042, 0x800f0001, 0x80e40001,             /* 22 texld r1, r1 (reflection) */
    0x00000042, 0x800f0002, 0x80e40002,             /* 25 texld r2, r2 (refraction) */
    0x00000042, 0x800f0003, 0xb0e40003,             /* 28 texld r3, t3 */
    0x00000042, 0x800f0004, 0xb0e40004,             /* 31 texld r4, t4 */
    0x00000005, 0x800f0003, 0x80e40003, 0x80e40004, /* 34 mul r3, r3, r4 */
    0x00000012, 0x800f0000, 0x80e40003, 0x80e40002, 0x80e40001, /* 38 lrp r0, r3, r2, r1 */
    0x00000005, 0x800f0000, 0x80e40000, 0xa0e40000, /* 43 mul r0, r0, c0 */
    0x0000ffff
};
#define AT_PHASE 21     /* token index of phase */
#define AT_LRP   38
#define AT_LAST  43     /* the last instruction (mul r0, r0, c0) */

static const u32 old_bases[5] = { 1, 11, 7, 15, 19 };   /* the placement before 2026-11-08 */

static void opts_for(struct sh_parse_opts *o, u32 debug)
{
    u32 k;
    sh_parse_opts_init(o);
    o->level = SH_LEVEL_SM1;
    for (k = 0; k < 8; k++) o->ps1_tex_target[k] = IR_TEX_2D;
    o->ps1_max_value = 8.0f;          /* what the HAL passes (ps 1.4 advertised) */
    o->debug = debug;
}

/* the texture fetches in a program: their block bases and kinds; returns
 * the count. after[k]: the instruction right after fetch k (two words). */
static u32 fetches(const struct sh_program *p, u32 *base, u32 *kind, u32 (*after)[2], u32 max)
{
    u32 i, n = 0;
    for (i = 0; i + 1 < p->code_words; i += 2) {
        u32 w0 = p->code[i], w1 = p->code[i + 1];
        if ((w0 & 0xf0000003u) != NV50_TEX_W0 || (w1 >> 29) > 2u) continue;   /* not texauto / texbias / texlod */
        if (n < max) {
            base[n] = (w0 >> 2) & 0x7fu;
            kind[n] = w1 >> 29;
            after[n][0] = i + 3 < p->code_words ? p->code[i + 2] : 0;
            after[n][1] = i + 3 < p->code_words ? p->code[i + 3] : 0;
        }
        n++;
    }
    return n;
}

/* ---------------------------------------------------------- the inputs */

static float texels[5][16][4];
static struct sh_texture tex[5];
static float consts[8][4];
static float bumpenv[IR_MAX_AUX][4];

static float rnd(u32 *s)
{
    *s = *s * 1103515245u + 12345u;
    return (float)((*s >> 8) & 0xffffu) / 65535.0f;
}

/* five 4x4 textures, linear and wrapping: the bump map (stage 0) signed
 * as Q8W8V8U8 is, the others colours */
static void make_textures(u32 seed)
{
    u32 t, i, c;
    for (t = 0; t < 5; t++) {
        for (i = 0; i < 16; i++)
            for (c = 0; c < 4; c++) texels[t][i][c] = t == 0 ? 2.0f * rnd(&seed) - 1.0f : rnd(&seed);
        memset(&tex[t], 0, sizeof tex[t]);
        tex[t].target = IR_TEX_2D;
        tex[t].width = tex[t].height = 4;
        tex[t].depth = 1;
        tex[t].texels = &texels[t][0][0];
        tex[t].filter = SH_FILTER_LINEAR;
        tex[t].address[0] = tex[t].address[1] = tex[t].address[2] = SH_ADDR_WRAP;
    }
    for (i = 0; i < 8; i++)
        for (c = 0; c < 4; c++) consts[i][c] = rnd(&seed);
    memset(bumpenv, 0, sizeof bumpenv);
    bumpenv[2][0] = 0.05f; bumpenv[2][1] = -0.02f; bumpenv[2][2] = 0.03f; bumpenv[2][3] = 0.06f;   /* stage 1's BUMPENVMAT */
}

/* t0..t4 at one pixel, by IR input slot (the slots are looked up by
 * semantic: the water reads TEXCOORD0..4) */
static void set_inputs(const struct sh_ir_module *m, float (*in)[4], u32 seed)
{
    u32 k, c;
    for (k = 0; k < m->ninput; k++) {
        u32 tc = m->inputs[k].usage_index;
        for (c = 0; c < 4; c++) in[k][c] = rnd(&seed);
        if (tc == 1) in[k][3] = 1.0f + 2.0f * rnd(&seed);       /* t1.w: the projection's w */
        if (tc == 3) in[k][1] = in[k][0];                       /* t3 = view vector .yyyy */
    }
}

static int interp_run(const struct sh_ir_module *m, const float (*in)[4], float out[4])
{
    struct sh_interp_io io;
    struct sh_diag d;
    u32 k;
    s32 o = ir_find_output(m, IR_SEM_COLOR, 0);
    sh_interp_io_init(&io);
    for (k = 0; k < m->ninput; k++) memcpy(io.inputs[k], in[k], sizeof io.inputs[k]);
    io.fconst = (const float (*)[4])consts;
    io.nfconst = 8;
    for (k = 0; k < 5; k++) io.tex[k] = &tex[k];
    memcpy(io.bumpenv, bumpenv, sizeof io.bumpenv);
    if (o < 0 || sh_interp_run(m, &io, &d)) {
        printf("interpreter: %s\n", o < 0 ? "no colour output" : d.msg);
        return -1;
    }
    memcpy(out, io.outputs[o], 4 * sizeof(float));
    return 0;
}

static int sim_run(const struct sh_ir_module *m, const struct sh_program *p, const float (*in)[4], float out[4])
{
    static struct nv50_sim_io io;
    char err[256];
    u32 k;
    s32 o = ir_find_output(m, IR_SEM_COLOR, 0);
    memset(&io, 0, sizeof io);
    for (k = 0; k < m->ninput; k++) memcpy(io.inputs[k], in[k], sizeof io.inputs[k]);
    io.consts = (const float (*)[4])consts;
    io.nconst = 8;
    memcpy(io.bumpenv, bumpenv, sizeof io.bumpenv);
    for (k = 0; k < 5; k++) io.tex[k] = &tex[k];
    io.w = 2.0f;
    io.zero_wins = 1;                                           /* the HAL's ISA_FLAGS */
    if (o < 0 || nv50_sim_run_program(p, &io, err, sizeof err)) {
        printf("simulator: %s\n", o < 0 ? "no colour output" : err);
        return -1;
    }
    memcpy(out, io.outputs[o], 4 * sizeof(float));
    return 0;
}

static int close4(const float *a, const float *b, u32 ncomp)
{
    u32 c;
    for (c = 0; c < ncomp; c++)
        if (!sh_float_close(a[c], b[c], TOL)) return 0;
    return 1;
}

/* ------------------------------------------------- 1. block placement */

static void test_placement(void)
{
    struct sh_parse_opts o;
    struct sh_program p;
    struct sh_diag d;
    u32 base[8], kind[8], after[8][2], n, k, same = 1;
    opts_for(&o, 0);
    CHECK(sh_compile_tokens_opts(aps, 48, &o, &p, &d) == SH_OK, "water: %s", d.msg);
    n = fetches(&p, base, kind, after, 8);
    CHECK(n == 5, "water: %u fetches, want 5", (unsigned)n);
    for (k = 0; k < n && k < 8; k++) CHECK(base[k] % 4 == 0, "water: fetch %u at $r%u, not on a multiple of 4", (unsigned)k, (unsigned)base[k]);
    for (k = 0; k < n && k < 8; k++) {
        u32 j;
        for (j = 0; j < k; j++) CHECK(base[j] / 4 != base[k] / 4, "water: fetches %u and %u share the group of $r%u", (unsigned)j, (unsigned)k, (unsigned)base[k]);
    }
    if (verbose) printf("water: blocks at $r%u $r%u $r%u $r%u $r%u, %u registers\n", (unsigned)base[0], (unsigned)base[1],
                        (unsigned)base[2], (unsigned)base[3], (unsigned)base[4], (unsigned)p.gpr_count);
    sh_program_free(&p);

    opts_for(&o, SH_DEBUG_TEX_UNALIGNED);
    CHECK(sh_compile_tokens_opts(aps, 48, &o, &p, &d) == SH_OK, "water, unaligned: %s", d.msg);
    n = fetches(&p, base, kind, after, 8);
    for (k = 0; k < 5; k++) same &= n == 5 && base[k] == old_bases[k];
    CHECK(same, "SH_DEBUG_TEX_UNALIGNED: fetches at $r%u $r%u $r%u $r%u $r%u, want the recorded $r1 $r11 $r7 $r15 $r19",
          (unsigned)base[0], (unsigned)base[1], (unsigned)base[2], (unsigned)base[3], (unsigned)base[4]);
    CHECK(p.gpr_count == 23, "SH_DEBUG_TEX_UNALIGNED: %u registers, want 23", (unsigned)p.gpr_count);
    CHECK(p.code_words == 174, "SH_DEBUG_TEX_UNALIGNED: %u words, want the 174 of the recorded program", (unsigned)p.code_words);
    dump_program(SH_DEBUG_TEX_UNALIGNED, &p);
    sh_program_free(&p);

    /* the wait and texlod experiments against the old placement keep it
     * (the simulator does not run unaligned code: decode checks only) */
    for (k = 0; k < 2; k++) {
        u32 dbg = SH_DEBUG_TEX_UNALIGNED | (k ? SH_DEBUG_TEX_LOD0 : SH_DEBUG_TEX_WAIT), j;
        opts_for(&o, dbg);
        if (sh_compile_tokens_opts(aps, 48, &o, &p, &d) != SH_OK) { CHECK(0, "debug %x: %s", (unsigned)dbg, d.msg); continue; }
        n = fetches(&p, base, kind, after, 8);
        same = n == 5;
        for (j = 0; j < 5 && j < n; j++) same &= base[j] == old_bases[j];
        CHECK(same, "debug %x: fetches at $r%u $r%u $r%u $r%u $r%u, want the recorded placement", (unsigned)dbg,
              (unsigned)base[0], (unsigned)base[1], (unsigned)base[2], (unsigned)base[3], (unsigned)base[4]);
        dump_program(dbg, &p);
        sh_program_free(&p);
    }
}

/* ------------------------------------- 2. output modes: what they show */

/* aps[0..cut) + extra + END */
static u32 variant(u32 *out, u32 cut, const u32 *extra, u32 nextra)
{
    u32 n = 0, k;
    for (k = 0; k < cut; k++) out[n++] = aps[k];
    for (k = 0; k < nextra; k++) out[n++] = extra[k];
    out[n++] = 0x0000ffffu;
    return n;
}

static void test_modes(void)
{
    static const u32 dbgs[2] = { 0, SH_DEBUG_TEX_UNALIGNED };
    u32 mode, pass, s, k;
    for (pass = 0; pass < 2; pass++) {
        struct sh_parse_opts o;
        struct sh_program p0;
        struct sh_diag d;
        u32 base0[8], kind[8], after[8][2], n0;
        opts_for(&o, dbgs[pass]);
        if (sh_compile_tokens_opts(aps, 48, &o, &p0, &d) != SH_OK) { CHECK(0, "water: %s", d.msg); return; }
        n0 = fetches(&p0, base0, kind, after, 8);
        sh_program_free(&p0);
        for (mode = 1; mode <= SH_DEBUG_OUT_C0; mode++) {
            struct sh_program p;
            u32 base[8], n, same = 1;
            opts_for(&o, dbgs[pass] | mode);
            if (sh_compile_tokens_opts(aps, 48, &o, &p, &d) != SH_OK) { CHECK(0, "mode %u: %s", (unsigned)mode, d.msg); continue; }
            n = fetches(&p, base, kind, after, 8);
            CHECK(n == 5, "mode %u: %u fetches, want all 5 of the program", (unsigned)mode, (unsigned)n);
            for (k = 0; k < 5 && k < n && k < n0; k++) same &= base[k] == base0[k];
            if (mode != SH_DEBUG_OUT_R0_PHASE)
                CHECK(same, "mode %u%s: the fetches moved ($r%u $r%u $r%u $r%u $r%u)", (unsigned)mode,
                      pass ? " unaligned" : "", (unsigned)base[0], (unsigned)base[1], (unsigned)base[2],
                      (unsigned)base[3], (unsigned)base[4]);
            sh_program_free(&p);
        }
    }

    /* the values, through the interpreter */
    make_textures(7);
    for (mode = 1; mode <= SH_DEBUG_OUT_C0; mode++) {
        struct sh_parse_opts o;
        struct sh_ir_module mdbg, mref;
        struct sh_diag d;
        u32 vt[64], nv = 0, ncomp = 3;
        int have_ref = 1;
        static const u32 mov_r0[2] = { 0x00000001u, 0x800f0000u };
        u32 extra[3];
        extra[0] = mov_r0[0]; extra[1] = mov_r0[1];
        switch (mode) {
        case SH_DEBUG_OUT_R1: case SH_DEBUG_OUT_R2: case SH_DEBUG_OUT_R3: case SH_DEBUG_OUT_R4:
            extra[2] = 0x80e40000u | (mode == SH_DEBUG_OUT_R4 ? 4u : mode);   /* mov r0, rN instead of lrp and mul */
            nv = variant(vt, AT_LRP, extra, 3);
            break;
        case SH_DEBUG_OUT_R1_PHASE:
            extra[2] = 0x80e40001u;                 /* phase; mov r0, r1 */
            nv = variant(vt, AT_PHASE + 1, extra, 3);
            ncomp = 2;
            break;
        case SH_DEBUG_OUT_R0_PHASE:
            extra[2] = 0x80e40000u;                 /* phase; mov r0, r0 */
            nv = variant(vt, AT_PHASE + 1, extra, 3);
            ncomp = 2;
            break;
        case SH_DEBUG_OUT_R0_BEFORE_LAST:
            nv = variant(vt, AT_LAST, extra, 0);    /* without the mul by c0 */
            break;
        default:
            have_ref = 0;                           /* c0: by hand */
            break;
        }
        opts_for(&o, mode);
        if (sh_parse_tokens(aps, 48, &o, &mdbg, &d) != SH_OK) { CHECK(0, "mode %u: %s", (unsigned)mode, d.msg); continue; }
        opts_for(&o, 0);
        if (have_ref && sh_parse_tokens(vt, nv, &o, &mref, &d) != SH_OK) {
            CHECK(0, "mode %u reference shader: %s", (unsigned)mode, d.msg);
            ir_module_fini(&mdbg);
            continue;
        }
        for (s = 0; s < 16; s++) {
            static float in[IR_MAX_IO][4], inr[IR_MAX_IO][4];
            float got[4], want[4];
            u32 c;
            set_inputs(&mdbg, in, 100 + s);
            if (interp_run(&mdbg, (const float (*)[4])in, got)) { CHECK(0, "mode %u: interpreter", (unsigned)mode); break; }
            if (have_ref) {
                /* the same pixel for the reference: inputs by semantic */
                u32 a, b;
                for (a = 0; a < mref.ninput; a++)
                    for (b = 0; b < mdbg.ninput; b++)
                        if (mref.inputs[a].usage == mdbg.inputs[b].usage && mref.inputs[a].usage_index == mdbg.inputs[b].usage_index)
                            memcpy(inr[a], in[b], sizeof inr[a]);
                if (interp_run(&mref, (const float (*)[4])inr, want)) { CHECK(0, "mode %u: reference", (unsigned)mode); break; }
                if (mode == SH_DEBUG_OUT_R0_PHASE)
                    for (c = 0; c < 2; c++) want[c] = 0.5f + 0.5f * want[c];
            } else {
                for (c = 0; c < 3; c++) want[c] = consts[0][c] > 1.0f ? 1.0f : consts[0][c] < -1.0f ? -1.0f : consts[0][c];
            }
            CHECK(close4(got, want, ncomp), "mode %u pixel %u: (%g %g %g) want (%g %g %g)", (unsigned)mode, (unsigned)s,
                  (double)got[0], (double)got[1], (double)got[2], (double)want[0], (double)want[1], (double)want[2]);
            if (mode == SH_DEBUG_OUT_R1_PHASE) CHECK(got[2] == 0.0f, "mode 4: b %g, want 0", (double)got[2]);
            if (mode == SH_DEBUG_OUT_R0_PHASE) CHECK(got[2] == 0.5f, "mode 5: b %g, want 0.5", (double)got[2]);
            CHECK(got[3] == 1.0f, "mode %u: alpha %g, want 1", (unsigned)mode, (double)got[3]);
        }
        ir_module_fini(&mdbg);
        if (have_ref) ir_module_fini(&mref);
    }
}

/* ------------------------------- 3. backend + simulator vs interpreter */

static void test_simulated(void)
{
    static const u32 dbgs[] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, SH_DEBUG_TEX_WAIT, SH_DEBUG_TEX_LOD0, SH_DEBUG_TEX_WAIT | SH_DEBUG_TEX_LOD0,
        SH_DEBUG_TEX_WAIT | 3, SH_DEBUG_TEX_LOD0 | 6
    };
    u32 i, s, k;
    make_textures(11);
    for (i = 0; i < sizeof dbgs / sizeof dbgs[0]; i++) {
        struct sh_parse_opts o;
        struct sh_ir_module m;
        struct sh_program p;
        struct sh_diag d;
        u32 base[8], kind[8], after[8][2], n, ok = 0;
        opts_for(&o, dbgs[i]);
        if (sh_parse_tokens(aps, 48, &o, &m, &d) != SH_OK) { CHECK(0, "debug %x: %s", (unsigned)dbgs[i], d.msg); continue; }
        if (sh_nv50_compile_dbg(&m, dbgs[i], &p, &d) != SH_OK) {
            CHECK(0, "debug %x: %s", (unsigned)dbgs[i], d.msg);
            ir_module_fini(&m);
            continue;
        }
        dump_program(dbgs[i], &p);
        n = fetches(&p, base, kind, after, 8);
        CHECK(n == 5, "debug %x: %u fetches", (unsigned)dbgs[i], (unsigned)n);
        for (k = 0; k < n && k < 8; k++) {
            if (dbgs[i] & SH_DEBUG_TEX_WAIT)
                CHECK(after[k][0] == (NV50_MOV_W0 | NV50_W0_DST_BUCKET | NV50_SRC1(base[k])) &&
                      after[k][1] == (NV50_MOV_W1 | NV50_W1_DST_TYPE | NV50_W1_PRED_ALWAYS),
                      "debug %x: fetch %u is not followed by mov b32 # $r%u", (unsigned)dbgs[i], (unsigned)k, (unsigned)base[k]);
            CHECK(kind[k] == ((dbgs[i] & SH_DEBUG_TEX_LOD0) ? 2u : 0u), "debug %x: fetch %u kind %u", (unsigned)dbgs[i],
                  (unsigned)k, (unsigned)kind[k]);
        }
        for (s = 0; s < 32; s++) {
            static float in[IR_MAX_IO][4];
            float a[4], b[4];
            set_inputs(&m, in, 500 + s);
            if (interp_run(&m, (const float (*)[4])in, a) || sim_run(&m, &p, (const float (*)[4])in, b)) {
                CHECK(0, "debug %x pixel %u: run failed", (unsigned)dbgs[i], (unsigned)s);
                break;
            }
            CHECK(close4(a, b, 4), "debug %x pixel %u: simulator (%g %g %g %g), interpreter (%g %g %g %g)", (unsigned)dbgs[i],
                  (unsigned)s, (double)b[0], (double)b[1], (double)b[2], (double)b[3], (double)a[0], (double)a[1],
                  (double)a[2], (double)a[3]);
            ok++;
        }
        if (verbose) printf("debug %x: %u instructions, %u registers, %u pixels match\n", (unsigned)dbgs[i],
                            (unsigned)p.nv50.instructions, (unsigned)p.gpr_count, (unsigned)ok);
        sh_program_free(&p);
        ir_module_fini(&m);
    }
}

int main(int argc, char **argv)
{
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    test_placement();
    test_modes();
    test_simulated();
    printf("%u checks, %u failures\n", (unsigned)n_check, (unsigned)n_fail);
    return n_fail ? 1 : 0;
}
