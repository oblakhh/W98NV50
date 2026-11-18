/* SPDX-License-Identifier: MIT */
/*
 * test_robust.c - the front end must never crash on garbage and must
 * always explain a rejection: targeted malformed streams, then a
 * deterministic mutation fuzzer (fixed seed) over a corpus of valid
 * shaders. Every accepted stream must also validate, print and run in the
 * interpreter. Run under -fsanitize=address,undefined for best effect:
 *   make clean && make CFLAGS="-O1 -g -fsanitize=address,undefined" test
 *
 *   build/shader/tests/test_robust [iterations] [seed]
 */
#include "shader.h"
#include "ir/ir.h"
#include "interp/interp.h"
#include "d3dasm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u32 rng_state;
static u32 rnd(void)
{
    u32 x = rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    rng_state = x;
    return x;
}

static const char *const corpus_src[] = {
    "vs_1_1\n dcl_position v0\n dcl_normal v3\n m4x4 oPos, v0, c0\n m3x3 r0.xyz, v3, c4\n dp3 r0.w, r0, r0\n"
    " rsq r0.w, r0.w\n mul r0.xyz, r0, r0.w\n lit r1, r0\n mad oD0, r1.y, c7, c8\n mov a0.x, c9.x\n"
    " mov oT0, c[a0.x + 10]\n expp r2, c1.y\n logp r3, c2.w\n frc r4, c3\n dst r5, r2, r3\n mov oFog, r5.y\n"
    " min r6, r4, r5\n max r7, r6, c1\n slt r8, r7, c2\n sge r9, r8, c3\n exp oT1, r9.x\n log oT2, r9.y\n rcp oPts, r9.z\n",
    "vs.1.0\n def c95, 1, 2, 3, 4\n mov oPos, v0\n m4x3 r0.xyz, v1, c[a0.x + 2]\n m3x2 oT3.xy, v2, c4\n m3x4 oT4, v3, c5\n",
    "ps_1_1\n def c0, 1, 0.5, 0, 1\n tex t0\n texbem t1, t0\n texcoord t2\n texkill t3\n mul r0, t1, v0\n"
    " mad_x2 r1.rgb, t2_bx2, c1, -v1_bias\n +add_sat r1.a, 1-t0, c2.b\n cnd r0, r0.a, r1, c3\n lrp_d2 r0.rgb, c4, r0, r1\n",
    "ps_1_1\n tex t0\n texm3x3pad t1, t0_bx2\n texm3x3pad t2, t0_bx2\n texm3x3vspec t3, t0_bx2\n mul r0, t3, v1\n",
    "ps_1_2\n tex t0\n texm3x3pad t1, t0\n texm3x3pad t2, t0\n texm3x3 t3, t0\n texdp3tex t1, t0\n dp4 r0, t3, c0\n cmp r1, r0, t1, c1\n",
    "ps_1_3\n tex t0\n texm3x2pad t1, t0\n texm3x2depth t2, t0\n texreg2ar t3, t0\n texbeml t1, t0\n add r0, t3, t2\n",
    "ps_1_3\n tex t0\n texreg2gb t1, t0\n texm3x2pad t2, t0\n texm3x2tex t3, t0\n mov r0, t1\n",
    "ps_1_4\n texld r0, t0\n texcrd r1.rgb, t1_dw.xyw\n texld r2, t2_dz.xyz\n bem r1.rg, r1, r0\n add_x8 r3, r0, r2\n"
    " phase\n texld r4, r1\n texcrd r5.rgb, t3\n texkill r5\n texdepth r5\n mul_sat r0.rgb, r4, v0\n +mov r0.a, c0_x2\n cnd r1, r3, r0, c1\n",
    "ps_2_0\n dcl t0\n dcl_2d s0\n def c0, 1, 2, 3, 4\n texld r0, t0, s0\n mul oC0, r0, c0\n",
    "vs_3_0\n dcl_position v0\n dcl_position o0\n defi i0, 3, 0, 1, 0\n loop aL, i0\n add r0, r0, c[aL + 4]\n endloop\n mov o0, v0\n"
};
#define NCORPUS (sizeof corpus_src / sizeof corpus_src[0])

static u32 corpus[NCORPUS][512];
static u32 corpus_len[NCORPUS];
static u32 accepted, rejected, fails;

static const float texels[2 * 2 * 6 * 4] = {
    1, 0, 0, 1,  0, 1, 0, 1,  0, 0, 1, 1,  1, 1, 1, 0.5f,
    0.5f, 0, 0, 1, 0, 0.5f, 0, 1, 0, 0, 0.5f, 1, 0.25f, 0.25f, 0.25f, 1,
    1, 0, 0, 1,  0, 1, 0, 1,  0, 0, 1, 1,  1, 1, 1, 0.5f,
    0.5f, 0, 0, 1, 0, 0.5f, 0, 1, 0, 0, 0.5f, 1, 0.25f, 0.25f, 0.25f, 1,
    1, 0, 0, 1,  0, 1, 0, 1,  0, 0, 1, 1,  1, 1, 1, 0.5f,
    0.5f, 0, 0, 1, 0, 0.5f, 0, 1, 0, 0, 0.5f, 1, 0.25f, 0.25f, 0.25f, 1
};

static void sink(const char *line, void *ctx) { (void)line; (void)ctx; }

static void check(const u32 *toks, u32 n, const struct sh_parse_opts *o, const char *what)
{
    struct sh_ir_module m;
    struct sh_diag d;
    u32 *copy = (u32 *)malloc((n ? n : 1) * sizeof(u32));   /* exact size: overreads trip ASan */
    int r;
    memcpy(copy, toks, n * sizeof(u32));
    memset(&d, 0x5a, sizeof d);
    r = sh_parse_tokens(copy, n, o, &m, &d);
    if (r != SH_OK) {
        rejected++;
        if (r != d.code || r > 0 || r < SH_ERR_IR || !d.msg[0] || strlen(d.msg) >= sizeof d.msg) {
            printf("FAIL %s: error %d without a proper diagnostic (code %d, msg '%.60s')\n", what, r, d.code, d.msg);
            fails++;
        }
        ir_module_fini(&m);   /* must be safe after a failure */
    } else {
        struct sh_interp_io io;
        struct sh_texture tex2d, cube, vol;
        u32 k, c;
        accepted++;
        if (ir_validate(&m, &d)) { printf("FAIL %s: accepted module does not validate: %s\n", what, d.msg); fails++; }
        ir_print(&m, sink, NULL);
        sh_interp_io_init(&io);
        memset(&tex2d, 0, sizeof tex2d);
        tex2d.target = IR_TEX_2D; tex2d.width = 2; tex2d.height = 2; tex2d.depth = 1; tex2d.texels = texels;
        tex2d.filter = rnd() & 1;
        cube = tex2d; cube.target = IR_TEX_CUBE;
        vol = tex2d; vol.target = IR_TEX_3D; vol.depth = 2;
        for (k = 0; k < IR_MAX_SAMPLERS; k++)
            io.tex[k] = m.sampler_target[k] == IR_TEX_CUBE ? &cube : m.sampler_target[k] == IR_TEX_3D ? &vol : &tex2d;
        for (k = 0; k < IR_MAX_IO; k++) for (c = 0; c < 4; c++) io.inputs[k][c] = (float)((int)(rnd() % 2001) - 1000) / 500.0f;
        for (k = 0; k < 2 * IR_MAX_STAGES; k++) for (c = 0; c < 4; c++) io.bumpenv[k][c] = (float)((int)(rnd() % 201) - 100) / 100.0f;
        io.max_steps = 100000;
        if (sh_interp_run(&m, &io, &d)) { printf("FAIL %s: interpreter rejected an accepted module: %s\n", what, d.msg); fails++; }
        ir_module_fini(&m);
    }
    free(copy);
}

static void targeted(void)
{
    static const u32 ps11 = 0xFFFF0101u, vs11 = 0xFFFE0101u;
    struct sh_parse_opts o;
    struct sh_diag d;
    struct sh_ir_module m;
    u32 t[16];
    sh_parse_opts_init(&o);

    if (sh_parse_tokens(NULL, 4, &o, &m, &d) != SH_ERR_ARG) { printf("FAIL: NULL tokens\n"); fails++; }
    t[0] = ps11;
    if (sh_parse_tokens(t, 0, &o, &m, &d) != SH_ERR_ARG) { printf("FAIL: zero count\n"); fails++; }
    if (sh_parse_tokens(t, 1, &o, NULL, &d) != SH_ERR_ARG) { printf("FAIL: NULL module\n"); fails++; }
    if (sh_parse_tokens(t, 1, NULL, &m, NULL) != SH_ERR_TRUNCATED) { printf("FAIL: version only, NULL diag\n"); fails++; }
    ir_module_fini(&m);

    /* each of these must be rejected with a message */
    t[0] = ps11; t[1] = 0xFFFFFFFFu; check(t, 2, &o, "all-ones token");
    t[0] = ps11; t[1] = 0x7FFFFFFEu; check(t, 2, &o, "comment size 0x7fff");
    t[0] = ps11; t[1] = 0x0000FFFEu; t[2] = 0x0000FFFFu; check(t, 3, &o, "empty comment then END");
    t[0] = vs11; t[1] = 0x00000001u; check(t, 2, &o, "opcode at the last token");
    t[0] = 0x00000000u; check(t, 1, &o, "zero version");
    t[0] = 0xFFFF0000u; t[1] = 0x0000FFFFu; check(t, 2, &o, "ps_0_0");
    t[0] = 0xFFFE01FFu; t[1] = 0x0000FFFFu; check(t, 2, &o, "vs_1_255");
    t[0] = ps11; t[1] = 0x0000FFFDu; t[2] = 0x0000FFFFu; check(t, 3, &o, "phase in ps_1_1");
    t[0] = 0xFFFF0104u; t[1] = 0x0000FFFDu; t[2] = 0x0000FFFFu; check(t, 3, &o, "phase only in ps_1_4");
    t[0] = vs11; t[1] = 0x0000FFFFu; check(t, 2, &o, "empty vs");
    t[0] = ps11; t[1] = 0x0000FFFFu; check(t, 2, &o, "empty ps (accepted, black)");
    t[0] = ps11; t[1] = 0x00000051u; t[2] = 0xA00F07FFu; t[3] = 0; t[4] = 0; t[5] = 0; t[6] = 0; t[7] = 0x0000FFFFu;
    check(t, 8, &o, "def c2047");
    o.level = SH_LEVEL_SM3;
    t[0] = 0xFFFF0300u; t[1] = 0x0F000001u; check(t, 2, &o, "sm3 length 15 at the end");
    t[0] = 0xFFFF0300u; t[1] = 0x00000063u; t[2] = 0x0000FFFFu; check(t, 3, &o, "sm3 unknown opcode");
}

static void mutate(u32 *t, u32 *n, u32 cap)
{
    u32 kind = rnd() % 10, i;
    if (*n < 2) return;
    i = 1 + rnd() % (*n - 1);
    switch (kind) {
    case 0: t[i] ^= 1u << (rnd() % 32); break;
    case 1: t[i] = rnd(); break;
    case 2: {
        static const u32 interesting[] = { 0, 0xFFFFFFFFu, 0x0000FFFFu, 0x0000FFFEu, 0x0000FFFDu, 0x80000000u,
                                            0x7FFFFFFFu, 0x40000000u, 0x10000000u, 0x0F000000u, 0x00FF0000u,
                                            0xB00F0000u, 0x800F0000u, 0x90E40000u, 0xA0E42000u, 0x0001FFFEu };
        t[i] = interesting[rnd() % (sizeof interesting / sizeof interesting[0])];
        break;
    }
    case 3: *n = 1 + rnd() % *n; break;                                          /* truncate */
    case 4: if (*n < cap) { memmove(t + i + 1, t + i, (*n - i) * 4); t[i] = rnd(); (*n)++; } break;
    case 5: memmove(t + i, t + i + 1, (*n - i - 1) * 4); (*n)--; break;            /* delete */
    case 6: t[i] ^= 0x80000000u; break;                                           /* param/instruction confusion */
    case 7: t[i] = (t[i] & ~0x0000FFFFu) | (rnd() % 100); break;                   /* opcode or register number */
    case 8: t[i] = (t[i] & ~0x0F000000u) | ((rnd() % 16) << 24); break;            /* length / srcmod / shift */
    default: t[i] = (t[i] & ~0x70001800u) | ((rnd() % 8) << 28) | ((rnd() % 4) << 11); break;  /* register type */
    }
}

int main(int argc, char **argv)
{
    u32 iters = argc > 1 ? (u32)strtoul(argv[1], NULL, 0) : 200000u;
    u32 i, k;
    struct sh_parse_opts o;
    rng_state = argc > 2 ? (u32)strtoul(argv[2], NULL, 0) : 0x9E3779B9u;
    if (!rng_state) rng_state = 1;

    for (k = 0; k < NCORPUS; k++) {
        char err[256];
        if (d3dasm(corpus_src[k], corpus[k], 512, &corpus_len[k], err, sizeof err)) {
            printf("FAIL: corpus %u does not assemble: %s\n", k, err);
            return 1;
        }
    }
    /* the sm1 corpus must be accepted as is */
    sh_parse_opts_init(&o);
    for (k = 0; k < NCORPUS; k++) {
        struct sh_ir_module m;
        struct sh_diag d;
        int r = sh_parse_tokens(corpus[k], corpus_len[k], &o, &m, &d);
        if (k < NCORPUS - 2 && r) { printf("FAIL: corpus %u rejected: %s\n", k, d.msg); fails++; }
        if (k >= NCORPUS - 2 && r != SH_ERR_LEVEL) { printf("FAIL: corpus %u (sm2/3) not refused by level: %d %s\n", k, r, d.msg); fails++; }
        if (!r) ir_module_fini(&m);
    }

    targeted();

    for (i = 0; i < iters; i++) {
        u32 t[600], n, c = rnd() % NCORPUS, m, nm;
        char what[64];
        n = corpus_len[c];
        memcpy(t, corpus[c], n * 4);
        nm = 1 + rnd() % 4;
        for (m = 0; m < nm; m++) mutate(t, &n, 600);
        sh_parse_opts_init(&o);
        o.level = 1 + rnd() % 3;
        o.ps1_projected = rnd() & 0xFF;
        if (rnd() & 1) o.ps1_tex_target[rnd() % 8] = (u8)(rnd() % 5);
        snprintf(what, sizeof what, "iteration %u (corpus %u)", i, c);
        check(t, n, &o, what);
        if (fails > 20) break;
    }
    /* pure noise after a valid version token */
    for (i = 0; i < iters / 10; i++) {
        u32 t[64], n = 2 + rnd() % 62, k2;
        static const u32 versions[] = { 0xFFFE0100u, 0xFFFE0101u, 0xFFFF0100u, 0xFFFF0101u, 0xFFFF0102u,
                                        0xFFFF0103u, 0xFFFF0104u, 0xFFFF0200u, 0xFFFE0300u };
        t[0] = versions[rnd() % (sizeof versions / sizeof versions[0])];
        for (k2 = 1; k2 < n; k2++) t[k2] = (rnd() & 1) ? rnd() : (rnd() & 0x8F0F1FFFu) | 0x80000000u;
        if (rnd() & 1) t[n - 1] = 0x0000FFFFu;
        sh_parse_opts_init(&o);
        o.level = 3;
        check(t, n, &o, "noise");
        if (fails > 20) break;
    }
    printf("%u accepted, %u rejected\n", accepted, rejected);
    if (fails) { printf("%u failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
