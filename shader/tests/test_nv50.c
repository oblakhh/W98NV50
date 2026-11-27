/* SPDX-License-Identifier: MIT */
/*
 * test_nv50.c - NV50 backend tests (no hardware, no ref/ needed):
 *
 *  1. key programs: D3D shaders compiled with sh_compile_tokens_opts; the
 *     emitted words must equal the committed, reviewed envydis listings in
 *     shader/tests/nv50/<name>.lst (make shader-hw-check regenerates and
 *     checks the text with envydis itself);
 *  2. operations the sm1 front end never produces (pow, nrm, sincos, crs,
 *     flr, sgn, dp2add, txl, texture bias, cube / 3D / 1D targets, flat
 *     inputs): IR built directly, interpreter vs simulator;
 *  3. random differential testing: random IR programs (all sm1-reachable
 *     ops, swizzles, modifiers, shift / sat / range, mova + relative
 *     constants, textures, kill) through interpreter and backend+simulator;
 *  4. linkage: a vertex and a pixel program linked with sh_nv50_link, the
 *     VP's o[] routed through the result map into the FP's interpolants,
 *     against interpreter(vs) -> interpreter(ps);
 *  5. API: diagnostics, unsupported constructs, metadata, constant upload.
 *
 *   build/shader/tests/test_nv50 [-v]
 *   NV50_DUMP_DIR=dir   also writes every program for make shader-hw-check
 */
#include "shader.h"
#include "ir/ir.h"
#include "interp/interp.h"
#include "backend/nv50/sim/sim.h"
#include "nv50_modes.h"
#include "d3dasm.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TOL (1.0f / 16384.0f)

/* shader/tests/gpu/nv50_gpu.c builds this file with a hook that also runs
 * each direct-IR and random program on the card */
#ifndef NV50_CARD_HOOK
#define NV50_CARD_HOOK(what, m, e) ((void)0)
#endif

static u32 n_fail, n_check;
static int verbose;
static FILE *dump_index;
static u32 dump_seq;

#define CHECK(c, ...) do { n_check++; if (!(c)) { n_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void dump_program(const char *name, const struct sh_program *p)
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
    snprintf(path, sizeof path, "%s/t%04u.words", dir, (unsigned)dump_seq);
    f = fopen(path, "w");
    if (!f) return;
    for (k = 0; k < p->code_words; k++) fprintf(f, "0x%08x%s", (unsigned)p->code[k], (k & 1) ? "\n" : " ");
    fclose(f);
    fprintf(dump_index, "t%04u %s %s\n", (unsigned)dump_seq, p->stage == SH_STAGE_VERTEX ? "vp" : "fp", name);
    fflush(dump_index);
    dump_seq++;
}

/* ------------------------------------------------------- 1. key programs */

struct key {
    const char *name;
    const char *what;
    const char *text;
    int textype3_cube;     /* ps 1.x: stage 3 holds a cube map */
    int projected0;
};

static const struct key keys[] = {
    { "vs_passthrough", "position and colour copied, o[] stores, exit",
      "vs_1_1\n dcl_position v0\n dcl_color v1\n mov oPos, v0\n mov oD0, v1\n", 0, 0 },
    { "vs_transform", "m4x4 from c0..c3: ld c[], mul, mad; partial texcoord output",
      "vs_1_1\n dcl_position v0\n dcl_texcoord v1\n m4x4 oPos, v0, c0\n mov oT0.xy, v1\n", 0, 0 },
    { "vs_relative", "mov a0.x: cvt rmi s32, shl $a1, ld c[$a1 + off]",
      "vs_1_1\n dcl_position v0\n dcl_blendindices v1\n mov a0.x, v1.x\n dp4 oPos.x, v0, c[a0.x + 4]\n mov oPos.yzw, v0\n", 0, 0 },
    { "vs_lit_expp_logp", "lit (pow via lg2/preex2/ex2, set+predicated movs), expp, logp (shr, and/or, cvt u32), rsq",
      "vs_1_1\n dcl_position v0\n dcl_normal v1\n lit oT0, v1\n expp oT1, v1.x\n logp oT2, v1.y\n rsq oT3.x, v1.z\n mov oPos, v0\n", 0, 0 },
    { "vs_sat_fog", "oD0 saturate on mad, scalar fog output, slt/sge (set + and)",
      "vs_1_1\n dcl_position v0\n mov oPos, v0\n mad oD0, v0, c0, c1\n slt oT0, v0, c2\n sge oT1, v0, c2\n mov oFog, v0.w\n", 0, 0 },
    { "ps_tex_modulate", "ps_1_1: interp (perspective, 1/w), texauto, range clamp min/max, result registers",
      "ps_1_1\n tex t0\n mul r0, t0, v0\n", 0, 0 },
    { "ps_modifiers", "ps_1_4: bx2 / bias / comp / x2 / sat, cmp and cnd",
      "ps_1_4\n texcrd r1.rgb, t0\n mad_x2_sat r0, r1_bx2, c0, 1-v0\n cmp r2, r1, c1, -c2_bias\n cnd r0.a, r2, r0, c3\n", 0, 0 },
    { "ps_texkill", "texkill: min over the tested components, set $c0, predicated discard",
      "ps_1_1\n texkill t0\n mov r0, v0\n", 0, 0 },
    { "ps_projected_cube", "ps_1_1 projected 2D (rcp, mul) and cube texture (max abs, rcp, texauto cube)",
      "ps_1_1\n tex t0\n tex t3\n add r0, t0, t3\n", 1, 1 },
    { "ps_bem_depth", "ps_1_4 bem (bump-env from the aux c-space) and texdepth (depth result register)",
      "ps_1_4\n texld r0, t0\n texcrd r5.rgb, t1\n bem r1.rg, r0, c0\n phase\n texdepth r5\n texld r1, r1\n mov r0, r1\n", 0, 0 },
};

static int compile_asm(const char *text, const struct sh_parse_opts *o, struct sh_program *p, struct sh_diag *diag)
{
    u32 toks[4096], n;
    char err[256];
    if (d3dasm(text, toks, 4096, &n, err, sizeof err)) {
        printf("assembler: %s\n", err);
        return -100;
    }
    return sh_compile_tokens_opts(toks, n, o, p, diag);
}

static int read_listing(const char *name, u32 *words, u32 max, u32 *n)
{
    char path[256], line[512];
    FILE *f;
    snprintf(path, sizeof path, "shader/tests/nv50/%s.lst", name);
    f = fopen(path, "r");
    if (!f) return -1;
    *n = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned a, w0, w1;
        if (line[0] == '#') continue;
        if (sscanf(line, "%x: %x %x", &a, &w0, &w1) != 3) continue;
        if (*n + 2 > max) break;
        words[(*n)++] = w0;
        words[(*n)++] = w1;
    }
    fclose(f);
    return 0;
}

/* compare p's words with the reviewed listing shader/tests/nv50/<name>.lst */
static void check_listing(const char *key, const char *what, const struct sh_program *p)
{
    u32 want[2048], nwant = 0, i;
    char name[160];
    snprintf(name, sizeof name, "key:%s %s", key, what);
    dump_program(name, p);
    if (read_listing(key, want, 2048, &nwant)) {
        CHECK(0, "key %s: no listing shader/tests/nv50/%s.lst (make shader-hw-check UPDATE=1, then review)", key, key);
        return;
    } else {
        int same = nwant == p->code_words;
        for (i = 0; same && i < nwant; i++) if (want[i] != p->code[i]) same = 0;
        CHECK(same, "key %s: emitted code differs from the reviewed listing", key);
        if (!same && verbose)
            for (i = 0; i < p->code_words; i += 2)
                printf("  %08x: %08x %08x%s\n", (unsigned)(i * 4), (unsigned)p->code[i], (unsigned)p->code[i + 1],
                       i < nwant && want[i] == p->code[i] && want[i + 1] == p->code[i + 1] ? "" : "   <-- differs");
    }
}

static void test_keys(void)
{
    u32 k;
    for (k = 0; k < sizeof keys / sizeof keys[0]; k++) {
        struct sh_parse_opts o;
        struct sh_program p;
        struct sh_diag d;
        int r;
        sh_parse_opts_init(&o);
        if (keys[k].textype3_cube) o.ps1_tex_target[3] = IR_TEX_CUBE;
        if (keys[k].projected0) o.ps1_projected = 1;
        r = compile_asm(keys[k].text, &o, &p, &d);
        CHECK(r == 0, "key %s: compile failed: %s", keys[k].name, d.msg);
        if (r) continue;
        check_listing(keys[k].name, keys[k].what, &p);
        sh_program_free(&p);
    }
}

/* --------------------------------------------- shared run-and-compare */

struct env {
    float consts[256][4];
    float inputs[IR_MAX_IO][4];
    float bumpenv[IR_MAX_AUX][4];
#define ENV_NTEX 7
    struct sh_texture tex[ENV_NTEX];
    float texels[ENV_NTEX][6 * 4 * 4 * 4];
};

static void env_textures(struct env *e, u32 *seed);

static u32 lcg(u32 *s) { *s = *s * 1103515245u + 12345u; return (*s >> 8) & 0xffffff; }
static float frand(u32 *s, float lo, float hi) { return lo + (hi - lo) * (float)lcg(s) / 16777216.0f; }

static void env_init(struct env *e, u32 seed)
{
    u32 k, c;
    static const float special[8] = { 0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 2.0f, 0.25f, -0.0f };
    memset(e, 0, sizeof *e);
    for (k = 0; k < 256; k++)
        for (c = 0; c < 4; c++) e->consts[k][c] = (lcg(&seed) & 7) == 0 ? special[lcg(&seed) & 7] : frand(&seed, -2.0f, 2.0f);
    for (k = 0; k < IR_MAX_IO; k++)
        for (c = 0; c < 4; c++) e->inputs[k][c] = (lcg(&seed) & 7) == 0 ? special[lcg(&seed) & 7] : frand(&seed, -2.0f, 2.0f);
    for (k = 0; k < 16; k++)
        for (c = 0; c < 4; c++) e->bumpenv[k][c] = frand(&seed, -1.0f, 1.0f);
    env_textures(e, &seed);
}

/* s0: 2D 4x4 wrap, s1: cube 2x2 clamp, s2: 3D 2x2x2 wrap, s3: 1D = 2D
 * 4x1 clamp; all bilinear, so that the backend's rcp-and-multiply
 * projection (1 ulp from the interpreter's division) cannot jump a texel
 * (point sampling is covered by the fixtures). The depth textures of the
 * shadow lookups (IR_INSTF_TEX_SHADOW): s4 2D 4x4 luminance with GL_LEQUAL,
 * bilinear; s5 1D = 2D 4x1 alpha with GL_GEQUAL, point; s6 2D 4x4
 * intensity with no compare (the reference ignored), point; all clamped */
static void env_textures(struct env *e, u32 *seed)
{
    u32 k, n;
    static const u32 tgt[ENV_NTEX] = { IR_TEX_2D, IR_TEX_CUBE, IR_TEX_3D, IR_TEX_2D, IR_TEX_2D, IR_TEX_2D, IR_TEX_2D };
    static const u32 dims[ENV_NTEX][3] = { { 4, 4, 1 }, { 2, 2, 1 }, { 2, 2, 2 }, { 4, 1, 1 }, { 4, 4, 1 }, { 4, 1, 1 },
                                           { 4, 4, 1 } };
    static const u32 mode[ENV_NTEX] = { 0, 0, 0, 0, SH_DEPTH_LUMINANCE, SH_DEPTH_ALPHA, SH_DEPTH_INTENSITY };
    static const u32 cmp[ENV_NTEX] = { 0, 0, 0, 0, IR_CMP_LE, IR_CMP_GE, IR_CMP_NONE };
    for (k = 0; k < ENV_NTEX; k++) {
        struct sh_texture *t = &e->tex[k];
        t->target = tgt[k];
        t->width = dims[k][0]; t->height = dims[k][1]; t->depth = dims[k][2];
        t->filter = k == 5 || k == 6 ? SH_FILTER_POINT : SH_FILTER_LINEAR;
        t->address[0] = t->address[1] = t->address[2] = (k == 0 || k == 2) ? SH_ADDR_WRAP : SH_ADDR_CLAMP;
        t->depth_mode = mode[k];
        t->compare = cmp[k];
        n = t->width * t->height * t->depth * (k == 1 ? 6 : 1) * 4;
        while (n--) e->texels[k][n] = frand(seed, 0.0f, 1.0f);
        t->texels = e->texels[k];
    }
}

/* Run m on the interpreter and p on the simulator and compare every
 * written output. The simulator is bit-exact (envytools nvhw models) in
 * the HAL's configuration unless mode asks otherwise:
 *   MODE_IEEE   IEEE multiply instead of ISA_FLAGS.MUL_ZERO_WINS
 *   MODE_FNZ    NaN-flushing saturate (GT200; G92 keeps NaN)
 *   MODE_LIBM   correctly rounded SFU results instead of the hardware's
 *   MODE_MADRN  mad product rounded to nearest (hardware truncates it)
 *   MODE_ZSIGN  min/max of two zeros return the first (glibc), not the
 *               hardware's sign rule
 * Returns 0 if equal, -1 otherwise (printed unless quiet). */
#define MODE_IEEE  NV50_MODE_IEEE      /* shared definitions: nv50_modes.h */
#define MODE_FNZ   NV50_MODE_FNZ
#define MODE_LIBM  NV50_MODE_LIBM
#define MODE_RANGE NV50_MODE_RANGE     /* classify(): interpreter on the min/max range-clamp rewrite */
#define MODE_MADRN NV50_MODE_MADRN
#define MODE_ZSIGN NV50_MODE_ZSIGN
static int quiet;

static int compare_run(const char *what, const struct sh_ir_module *m, const struct sh_program *p, const struct env *e,
                       int mode)
{
    struct sh_interp_io io;
    struct sh_diag d;
    struct nv50_sim_io sio;
    char err[256];
    u32 k, c;
    sh_interp_io_init(&io);
    io.fconst = (const float (*)[4])e->consts;
    io.nfconst = 256;
    memcpy(io.inputs, e->inputs, sizeof io.inputs);
    memcpy(io.bumpenv, e->bumpenv, sizeof io.bumpenv);
    for (k = 0; k < ENV_NTEX; k++) io.tex[k] = &e->tex[k];
    if (sh_interp_run(m, &io, &d)) { if (!quiet) printf("FAIL %s: interpreter: %s\n", what, d.msg); return -1; }
    memset(&sio, 0, sizeof sio);
    memcpy(sio.inputs, e->inputs, sizeof sio.inputs);
    sio.consts = (const float (*)[4])e->consts;
    sio.nconst = 256;
    memcpy(sio.bumpenv, e->bumpenv, sizeof sio.bumpenv);
    for (k = 0; k < ENV_NTEX; k++) sio.tex[k] = &e->tex[k];
    nv50_modes_io(&sio, mode);                    /* mode 0 = the HAL's ISA_FLAGS.MUL_ZERO_WINS etc. */
    if (nv50_sim_run_program(p, &sio, err, sizeof err)) { if (!quiet) printf("FAIL %s: simulator: %s\n", what, err); return -1; }
    if (sio.discarded != io.discarded) {
        if (!quiet) printf("FAIL %s: discard %d vs interpreter %d\n", what, sio.discarded, io.discarded);
        return -1;
    }
    if (sio.discarded) return 0;
    for (k = 0; k < m->noutput; k++) {
        u32 want = m->outputs[k].mask;
        if (m->outputs[k].flags & IR_IOF_SCALAR) want &= 1u;
        for (c = 0; c < 4; c++) {
            if (!(want & (1u << c))) continue;
            if (!(sio.written[k] & (1u << c))) { if (!quiet) printf("FAIL %s: output %u.%c not written\n", what, (unsigned)k, "xyzw"[c]); return -1; }
            if (!sh_float_close(sio.outputs[k][c], io.outputs[k][c], TOL)) {
                if (!quiet) printf("FAIL %s: output %s%u.%c: simulator %.9g, interpreter %.9g\n", what,
                       ir_semantic_name(m->outputs[k].usage), (unsigned)m->outputs[k].usage_index, "xyzw"[c],
                       (double)sio.outputs[k][c], (double)io.outputs[k][c]);
                return -1;
            }
        }
    }
    return 0;
}

static int clone_hw_range(const struct sh_ir_module *m, struct sh_ir_module *o);

/* 0: matches in the HAL configuration. > 0: matches only with the
 * smallest set of MODE_* flags within allowed, i.e. the mismatch is that
 * documented hardware difference (backend/nv50/design.md section 5). -1:
 * unexplained (printed). */
struct classify_ctx {
    const char *what;
    const struct sh_ir_module *m, *hw;
    const struct sh_program *p;
    const struct env *e;
};

static int classify_try(void *vc, int mode)
{
    const struct classify_ctx *c = (const struct classify_ctx *)vc;
    if (mode & MODE_RANGE) return c->hw ? compare_run(c->what, c->hw, c->p, c->e, mode & ~MODE_RANGE) : -1;
    return compare_run(c->what, c->m, c->p, c->e, mode);
}

static int classify(const char *what, const struct sh_ir_module *m, const struct sh_program *p, const struct env *e,
                    int allowed)
{
    struct sh_ir_module hw;
    struct classify_ctx c;
    int have_hw = 0, r, outer = quiet;
    quiet = 1;
    if (allowed & MODE_RANGE) have_hw = !clone_hw_range(m, &hw);
    c.what = what; c.m = m; c.hw = have_hw ? &hw : NULL; c.p = p; c.e = e;
    r = nv50_explain(classify_try, &c, allowed);   /* smallest explanation first */
    if (have_hw) free(hw.insts);
    quiet = outer;
    if (r < 0) compare_run(what, m, p, e, 0);     /* print the HAL-mode failure */
    return r;
}

static void print_line(const char *line, void *ctx) { (void)ctx; printf("    %s\n", line); }

/* ------------------------------------------------- 2. direct IR programs */

static struct ir_src S(u32 file, s32 idx) { return ir_src_reg(file, idx); }
static struct ir_src SW(struct ir_src s, u32 x, u32 y, u32 z, u32 w) { return ir_src_swz(s, x, y, z, w); }

static void finish_and_check(const char *name, struct sh_ir_module *m, u32 seed)
{
    struct sh_program p;
    struct sh_diag d;
    struct env *e = (struct env *)malloc(sizeof *e);
    int r;
    ir_compute_usage(m);
    r = ir_validate(m, &d);
    CHECK(r == 0, "%s: IR invalid: %s", name, d.msg);
    if (!r) {
        r = sh_nv50_compile(m, &p, &d);
        CHECK(r == 0, "%s: compile: %s", name, d.msg);
        if (!r) {
            char nm[128];
            env_init(e, seed);
            snprintf(nm, sizeof nm, "op:%s", name);
            dump_program(nm, &p);
            r = classify(name, m, &p, e, MODE_IEEE | MODE_FNZ);
            NV50_CARD_HOOK(name, m, e);
            n_check++;
            if (r > 0) printf("  %s: documented hardware difference (mode 0x%x)\n", name, (unsigned)r);
            if (r < 0) { n_fail++; ir_print(m, print_line, NULL); }
            sh_program_free(&p);
        }
    }
    free(e);
    ir_module_fini(m);
}

static void op_program(const char *name, u32 stage, u32 op, u32 mask, u32 nsrc_files, u32 seed)
{
    struct sh_ir_module m;
    struct ir_inst *in;
    s32 t, o, i0, i1, i2;
    u32 k;
    ir_module_init(&m, stage);
    t = ir_new_temp(&m);
    i0 = ir_input_slot(&m, IR_SEM_TEXCOORD, 0);
    i1 = ir_input_slot(&m, IR_SEM_TEXCOORD, 1);
    i2 = ir_input_slot(&m, IR_SEM_TEXCOORD, 2);
    o = ir_output_slot(&m, stage == SH_STAGE_VERTEX ? IR_SEM_TEXCOORD : IR_SEM_COLOR, 0);
    in = ir_emit(&m, IR_OP_MOV);
    in->dst = ir_dst_reg(IR_FILE_TEMP, t, 15);
    in->src[0] = ir_src_imm(0.0f, 0.0f, 0.0f, 0.0f);
    in = ir_emit(&m, (u16)op);
    in->dst = ir_dst_reg(IR_FILE_TEMP, t, mask);
    for (k = 0; k < in->nsrc; k++) {
        in->src[k] = S(IR_FILE_INPUT, k == 0 ? i0 : k == 1 ? i1 : i2);
        if (nsrc_files & (1u << k)) in->src[k] = S(IR_FILE_CONST, (s32)k + 3);
    }
    in->src[0] = SW(in->src[0], 1, 0, 3, 2);
    in = ir_emit(&m, IR_OP_MOV);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 15);
    in->src[0] = S(IR_FILE_TEMP, t);
    if (stage == SH_STAGE_VERTEX) {
        s32 pos = ir_output_slot(&m, IR_SEM_POSITION, 0);
        in = ir_emit(&m, IR_OP_MOV);
        in->dst = ir_dst_reg(IR_FILE_OUTPUT, pos, 15);
        in->src[0] = S(IR_FILE_INPUT, i0);
    }
    finish_and_check(name, &m, seed);
}

static void tex_program(const char *name, u32 sampler, u32 target, u32 op, u32 flags, u32 seed)
{
    struct sh_ir_module m;
    struct ir_inst *in;
    s32 t, o, i0;
    ir_module_init(&m, SH_STAGE_PIXEL);
    m.sampler_target[sampler] = (u8)target;
    m.sampler_mask = 1u << sampler;
    t = ir_new_temp(&m);
    i0 = ir_input_slot(&m, IR_SEM_TEXCOORD, 0);
    o = ir_output_slot(&m, IR_SEM_COLOR, 0);
    in = ir_emit(&m, (u16)op);
    in->dst = ir_dst_reg(IR_FILE_TEMP, t, 15);
    in->src[0] = S(IR_FILE_INPUT, i0);
    in->sampler = (u8)sampler;
    in->tex_target = (u8)target;
    in->flags = (u16)flags;
    in = ir_emit(&m, IR_OP_MOV);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 15);
    in->src[0] = S(IR_FILE_TEMP, t);
    finish_and_check(name, &m, seed);
}

/* A depth compare's lookup (IR_INSTF_TEX_SHADOW) on sampler s4, s5 or s6
 * (env_textures): the input mapped into [0.2, 0.8] for the coordinates and
 * the reference, so that the comparisons go both ways; the reference in
 * s0.z (a 1D lookup's s0.x and s0.z); `sat` saturates it first (OpenGL's
 * clamp of r, docs/history/plans/gl14-plan.md D11) */
static struct sh_ir_module *shadow_module(struct sh_ir_module *m, u32 sampler, u32 target, int sat)
{
    struct ir_inst *in;
    s32 t, c, o, i0;
    ir_module_init(m, SH_STAGE_PIXEL);
    m->sampler_target[sampler] = (u8)target;
    m->sampler_mask = 1u << sampler;
    t = ir_new_temp(m);
    c = ir_new_temp(m);
    i0 = ir_input_slot(m, IR_SEM_TEXCOORD, 0);
    o = ir_output_slot(m, IR_SEM_COLOR, 0);
    in = ir_emit(m, IR_OP_MAD);
    in->dst = ir_dst_reg(IR_FILE_TEMP, c, 15);
    in->src[0] = S(IR_FILE_INPUT, i0);
    in->src[1] = ir_src_imm(0.15f, 0.15f, sat ? 0.4f : 0.15f, 0.0f);
    in->src[2] = ir_src_imm(0.5f, 0.5f, 0.5f, 0.0f);
    if (sat) in->dst.sat = 1;
    in = ir_emit(m, IR_OP_TEX);
    in->dst = ir_dst_reg(IR_FILE_TEMP, t, 15);
    in->src[0] = S(IR_FILE_TEMP, c);
    in->sampler = (u8)sampler;
    in->tex_target = (u8)target;
    in->flags = IR_INSTF_TEX_SHADOW;
    in = ir_emit(m, IR_OP_MOV);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 15);
    in->src[0] = S(IR_FILE_TEMP, t);
    return m;
}

static void shadow_program(const char *name, u32 sampler, u32 target, int sat, u32 seed)
{
    struct sh_ir_module m;
    finish_and_check(name, shadow_module(&m, sampler, target, sat), seed);
}

static void flat_program(u32 seed)
{
    struct sh_ir_module m;
    struct ir_inst *in;
    s32 o, i0, i1;
    ir_module_init(&m, SH_STAGE_PIXEL);
    i0 = ir_input_slot(&m, IR_SEM_COLOR, 0);
    i1 = ir_input_slot(&m, IR_SEM_TEXCOORD, 0);
    m.inputs[i0].flags |= IR_IOF_FLAT;
    o = ir_output_slot(&m, IR_SEM_COLOR, 0);
    in = ir_emit(&m, IR_OP_ADD);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 15);
    in->src[0] = S(IR_FILE_INPUT, i0);
    in->src[1] = SW(S(IR_FILE_INPUT, i1), 3, 2, 1, 0);
    finish_and_check("flat colour input placed after the smooth ones", &m, seed);
}

static void test_ops(void)
{
    u32 s = 11;
    op_program("pow", SH_STAGE_VERTEX, IR_OP_POW, 15, 0, s++);
    op_program("nrm", SH_STAGE_VERTEX, IR_OP_NRM, 15, 0, s++);
    op_program("sincos", SH_STAGE_VERTEX, IR_OP_SINCOS, 3, 0, s++);
    op_program("sincos .y", SH_STAGE_PIXEL, IR_OP_SINCOS, 2, 0, s++);
    op_program("crs", SH_STAGE_VERTEX, IR_OP_CRS, 7, 0, s++);
    op_program("crs const", SH_STAGE_PIXEL, IR_OP_CRS, 5, 3, s++);
    op_program("flr", SH_STAGE_PIXEL, IR_OP_FLR, 15, 0, s++);
    op_program("sgn", SH_STAGE_VERTEX, IR_OP_SGN, 15, 0, s++);
    op_program("dp2add", SH_STAGE_PIXEL, IR_OP_DP2ADD, 15, 4, s++);
    op_program("frc", SH_STAGE_PIXEL, IR_OP_FRC, 15, 0, s++);
    op_program("lrp", SH_STAGE_PIXEL, IR_OP_LRP, 15, 2, s++);
    op_program("expp", SH_STAGE_VERTEX, IR_OP_EXPP, 15, 0, s++);
    op_program("logp", SH_STAGE_VERTEX, IR_OP_LOGP, 15, 1, s++);
    op_program("lit", SH_STAGE_PIXEL, IR_OP_LIT, 15, 0, s++);
    op_program("dst", SH_STAGE_VERTEX, IR_OP_DST, 15, 0, s++);
    op_program("lg2", SH_STAGE_PIXEL, IR_OP_LG2, 15, 1, s++);
    tex_program("tex 2d", 0, IR_TEX_2D, IR_OP_TEX, 0, s++);
    tex_program("tex 2d projected", 0, IR_TEX_2D, IR_OP_TEX, IR_INSTF_TEX_PROJ, s++);
    tex_program("tex 2d bias", 0, IR_TEX_2D, IR_OP_TEX, IR_INSTF_TEX_BIAS, s++);
    tex_program("txl 2d", 0, IR_TEX_2D, IR_OP_TXL, 0, s++);
    tex_program("tex cube", 1, IR_TEX_CUBE, IR_OP_TEX, 0, s++);
    tex_program("tex cube projected", 1, IR_TEX_CUBE, IR_OP_TEX, IR_INSTF_TEX_PROJ, s++);
    tex_program("txl cube", 1, IR_TEX_CUBE, IR_OP_TXL, 0, s++);
    tex_program("tex 3d", 2, IR_TEX_3D, IR_OP_TEX, 0, s++);
    tex_program("tex 1d", 3, IR_TEX_1D, IR_OP_TEX, 0, s++);
    tex_program("tex 1d projected", 3, IR_TEX_1D, IR_OP_TEX, IR_INSTF_TEX_PROJ, s++);
    {
        u32 k;
        char nm[64];
        for (k = 0; k < 8; k++) {
            snprintf(nm, sizeof nm, "tex 2d shadow lequal linear #%u", k);
            shadow_program(nm, 4, IR_TEX_2D, (int)(k & 1), s++);
            snprintf(nm, sizeof nm, "tex 1d shadow gequal alpha #%u", k);
            shadow_program(nm, 5, IR_TEX_1D, (int)(k & 1), s++);
            snprintf(nm, sizeof nm, "tex 2d shadow, no compare #%u", k);
            shadow_program(nm, 6, IR_TEX_2D, 0, s++);
        }
    }
    flat_program(s++);
}

/* -------------------------------------------- 3. random differential */

static struct ir_src rnd_src(struct sh_ir_module *m, u32 *sd, u32 ntemp_used, int fp, int have_a0)
{
    struct ir_src s;
    u32 f = lcg(sd) % 100;
    if (f < 55) s = S(IR_FILE_TEMP, (s32)(lcg(sd) % ntemp_used));
    else if (f < 72) s = S(IR_FILE_INPUT, (s32)(lcg(sd) % (fp ? m->ninput : m->ninput - 1)));   /* vp: last input feeds mova only */
    else if (f < 90) {
        s = S(IR_FILE_CONST, (s32)(lcg(sd) % 12));
        if (have_a0 && (lcg(sd) & 3) == 0) { s.rel.file = IR_FILE_ADDR; s.rel.comp = 0; }
    } else if (f < 95 || !fp) {
        s = ir_src_imm(frand(sd, -2, 2), (float)(lcg(sd) % 5) * 0.5f - 1.0f, frand(sd, -1, 1), 0.5f);
    } else {
        s = S(IR_FILE_BUMPENV, (s32)(lcg(sd) % 4));
    }
    s = SW(s, lcg(sd) & 3, lcg(sd) & 3, lcg(sd) & 3, lcg(sd) & 3);
    if (lcg(sd) % 10 == 0) s.abs = 1;
    if (lcg(sd) % 4 == 0) s.neg = 1;
    if (lcg(sd) % 8 == 0) s.mod = (u8)(1 + lcg(sd) % 4);
    return s;
}

static void build_random(struct sh_ir_module *m, u32 stage, u32 seed)
{
    static const u16 ops[] = {
        IR_OP_MOV, IR_OP_ADD, IR_OP_MUL, IR_OP_MAD, IR_OP_MIN, IR_OP_MAX, IR_OP_SLT, IR_OP_SGE, IR_OP_FRC,
        IR_OP_FLR, IR_OP_CMP, IR_OP_CND, IR_OP_LRP, IR_OP_SGN, IR_OP_DP2ADD, IR_OP_DP3, IR_OP_DP4, IR_OP_RCP,
        IR_OP_RSQ, IR_OP_EX2, IR_OP_LG2, IR_OP_POW, IR_OP_EXPP, IR_OP_LOGP, IR_OP_LIT, IR_OP_DST, IR_OP_NRM,
        IR_OP_SINCOS, IR_OP_CRS, IR_OP_MOV, IR_OP_MAD, IR_OP_ADD, IR_OP_MUL, IR_OP_DP3
    };
    u32 sd = seed * 2654435761u + 1, k, n, ntemp = 6, a0 = 0;
    int fp = stage == SH_STAGE_PIXEL;
    s32 a0src = -1;
    struct ir_inst *in;
    ir_module_init(m, stage);
    for (k = 0; k < ntemp; k++) ir_new_temp(m);
    if (fp) {
        ir_input_slot(m, IR_SEM_COLOR, 0);
        ir_input_slot(m, IR_SEM_COLOR, 1);
        ir_input_slot(m, IR_SEM_TEXCOORD, 0);
        ir_input_slot(m, IR_SEM_TEXCOORD, 1);
        m->sampler_target[0] = IR_TEX_2D; m->sampler_target[1] = IR_TEX_CUBE;
        m->sampler_target[2] = IR_TEX_3D; m->sampler_target[3] = IR_TEX_1D;
        m->sampler_mask = 15;
    } else {
        ir_input_slot(m, IR_SEM_POSITION, 0);
        ir_input_slot(m, IR_SEM_NORMAL, 0);
        ir_input_slot(m, IR_SEM_TEXCOORD, 0);
        a0src = ir_input_slot(m, IR_SEM_BLENDINDICES, 0);   /* values chosen in [-3, 12] by the caller */
    }
    for (k = 0; k < ntemp; k++) {
        in = ir_emit(m, IR_OP_MOV);
        in->dst = ir_dst_reg(IR_FILE_TEMP, (s32)k, 15);
        in->src[0] = rnd_src(m, &sd, 1, fp, 0);
        if (in->src[0].file == IR_FILE_TEMP) in->src[0] = S(IR_FILE_INPUT, (s32)(k % m->ninput));
    }
    n = 4 + lcg(&sd) % 22;
    for (k = 0; k < n; k++) {
        u32 r = lcg(&sd) % 100, s;
        if (!fp && r < 6) {
            in = ir_emit(m, IR_OP_MOVA);
            in->dst = ir_dst_reg(IR_FILE_ADDR, 0, 1);
            in->src[0] = SW(S(IR_FILE_INPUT, a0src), lcg(&sd) & 3, 0, 0, 0);
            in->round = (u8)(lcg(&sd) & 1);
            a0 = 1;
            continue;
        }
        if (fp && r < 12) {
            u32 smp = lcg(&sd) & 3;
            in = ir_emit(m, (lcg(&sd) % 5) ? IR_OP_TEX : IR_OP_TXL);
            in->dst = ir_dst_reg(IR_FILE_TEMP, (s32)(lcg(&sd) % ntemp), 1 + lcg(&sd) % 15);
            in->src[0] = rnd_src(m, &sd, ntemp, fp, 0);
            in->sampler = (u8)smp;
            in->tex_target = m->sampler_target[smp];
            if (smp == 1) {
                /* a zero or infinite cube direction (possible in a temp) is
                 * undefined; backend/nv50/design.md "Precision" */
                in->src[0] = SW(S(IR_FILE_INPUT, (s32)(lcg(&sd) % 4)), lcg(&sd) & 3, lcg(&sd) & 3, lcg(&sd) & 3, lcg(&sd) & 3);
                if (lcg(&sd) & 1) in->src[0].neg = 1;
            }
            if (in->op == IR_OP_TEX && (lcg(&sd) & 3) == 0 && smp != 1) in->flags = IR_INSTF_TEX_PROJ;
            else if (in->op == IR_OP_TEX && (lcg(&sd) & 7) == 0) in->flags = IR_INSTF_TEX_BIAS;
            continue;
        }
        if (fp && r < 15) {
            in = ir_emit(m, IR_OP_KIL);
            in->src[0] = rnd_src(m, &sd, ntemp, fp, 0);
            continue;
        }
        in = ir_emit(m, ops[lcg(&sd) % (sizeof ops / sizeof ops[0])]);
        in->dst = ir_dst_reg(IR_FILE_TEMP, (s32)(lcg(&sd) % ntemp), 1 + lcg(&sd) % 15);
        if (in->op == IR_OP_SINCOS) {
            /* D3D requires the sincos argument in [-pi, pi]; temps can hold
             * anything, inputs and constants are in [-2, 2] */
            in->dst.mask = (u8)(1 + lcg(&sd) % 3);
            in->src[0] = SW(S((lcg(&sd) & 1) ? IR_FILE_INPUT : IR_FILE_CONST, (s32)(lcg(&sd) % 4)), lcg(&sd) & 3, 0, 0, 0);
            if (lcg(&sd) & 1) in->src[0].neg = 1;
            goto mods;
        }
        if (in->op == IR_OP_CRS) in->dst.mask = (u8)(1 + lcg(&sd) % 7);
        for (s = 0; s < in->nsrc; s++) in->src[s] = rnd_src(m, &sd, ntemp, fp, (int)a0);
    mods:
        if (lcg(&sd) % 6 == 0) in->dst.sat = 1;
        if (fp && lcg(&sd) % 6 == 0) in->dst.shift = (s8)((s32)(lcg(&sd) % 7) - 3);
        if (fp && lcg(&sd) % 3 == 0) in->dst.range = (lcg(&sd) & 1) ? 1.0f : 8.0f;
    }
    if (fp) {
        s32 o = ir_output_slot(m, IR_SEM_COLOR, 0);
        in = ir_emit(m, IR_OP_MOV);
        in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 15);
        in->src[0] = S(IR_FILE_TEMP, 0);
        if (lcg(&sd) % 4 == 0) {
            o = ir_output_slot(m, IR_SEM_DEPTH, 0);
            m->outputs[o].flags |= IR_IOF_SCALAR;
            in = ir_emit(m, IR_OP_MOV);
            in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 1);
            in->dst.sat = 1;
            in->src[0] = SW(S(IR_FILE_TEMP, 1), 2, 2, 2, 2);
        }
    } else {
        static const u8 sem[4] = { IR_SEM_POSITION, IR_SEM_TEXCOORD, IR_SEM_COLOR, IR_SEM_FOG };
        for (k = 0; k < 4; k++) {
            s32 o = ir_output_slot(m, sem[k], 0);
            in = ir_emit(m, IR_OP_MOV);
            in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, k == 3 ? 1u : k == 1 ? 1 + (lcg(&sd) % 15) : 15u);
            if (sem[k] == IR_SEM_FOG) m->outputs[o].flags |= IR_IOF_SCALAR;
            if (sem[k] == IR_SEM_COLOR) in->dst.sat = 1;
            in->src[0] = S(IR_FILE_TEMP, (s32)k);
        }
    }
    ir_compute_usage(m);
}

/* The ps 1.x range clamp is a max + min pair in the backend: NaN becomes
 * -range there, 0 in the interpreter (backend/nv50/design.md section 5,
 * documented difference). This rewrites every range-clamped result as  op ->
 * t; max t, -R; min d, R so that the interpreter's NaN-avoiding min/max (the
 * hardware's semantics) decide; used only to classify a mismatch. */
static int clone_hw_range(const struct sh_ir_module *m, struct sh_ir_module *o)
{
    u32 i;
    *o = *m;
    o->insts = NULL;
    o->ninst = o->cap = 0;
    for (i = 0; i < m->ninst; i++) {
        const struct ir_inst *src = &m->insts[i];
        struct ir_inst *in = ir_emit(o, src->op);
        float r = src->dst.range;
        s32 t;
        struct ir_dst d = src->dst;
        if (!in) return -1;
        *in = *src;
        if (!(r > 0.0f) || src->dst.sat) continue;
        t = ir_new_temp(o);
        if (t < 0) return -1;
        in->dst.file = IR_FILE_TEMP;
        in->dst.index = t;
        in->dst.range = 0.0f;
        in = ir_emit(o, IR_OP_MAX);
        in->dst = ir_dst_reg(IR_FILE_TEMP, t, d.mask);
        in->src[0] = S(IR_FILE_TEMP, t);
        in->src[1] = ir_src_imm(-r, -r, -r, -r);
        in = ir_emit(o, IR_OP_MIN);
        d.range = 0.0f; d.shift = 0; d.sat = 0;
        in->dst = d;
        in->src[0] = S(IR_FILE_TEMP, t);
        in->src[1] = ir_src_imm(r, r, r, r);
    }
    return 0;
}

static void test_random(u32 first, u32 count)
{
    u32 seed, pass = 0, fail = 0, nanrange = 0, n_ieee = 0, n_fnz = 0, n_libm = 0, n_madrn = 0, n_zsign = 0;
    struct env *e = (struct env *)malloc(sizeof *e);
    for (seed = first; seed < first + count; seed++) {
        struct sh_ir_module m;
        struct sh_program p;
        struct sh_diag d;
        u32 stage = seed & 1;
        char name[64];
        int r;
        build_random(&m, stage, seed);
        r = ir_validate(&m, &d);
        if (r) { printf("FAIL random %u: generator made invalid IR: %s\n", (unsigned)seed, d.msg); fail++; ir_module_fini(&m); continue; }
        r = sh_nv50_compile(&m, &p, &d);
        if (r) { printf("FAIL random %u: compile: %s\n", (unsigned)seed, d.msg); fail++; ir_module_fini(&m); continue; }
        env_init(e, seed);
        if (stage == SH_STAGE_VERTEX) {
            s32 bi = ir_find_input(&m, IR_SEM_BLENDINDICES, 0);
            u32 c, s2 = seed;
            if (bi >= 0) for (c = 0; c < 4; c++) e->inputs[bi][c] = frand(&s2, -3.0f, 12.0f);
        }
        if (seed <= 40) { snprintf(name, sizeof name, "random:%u", (unsigned)seed); dump_program(name, &p); }
        snprintf(name, sizeof name, "random %u (%s)", (unsigned)seed, stage ? "fp" : "vp");
        /* documented hardware differences: zero-wins vs IEEE multiply, G92
         * saturate keeping NaN, the range clamp's NaN rule, and the SFU
         * approximation flipping a discontinuous function (comparison,
         * floor, texel choice, kill) relative to the interpreter's libm */
        r = classify(name, &m, &p, e, MODE_IEEE | MODE_FNZ | MODE_LIBM | MODE_RANGE | MODE_MADRN | MODE_ZSIGN);
        NV50_CARD_HOOK(name, &m, e);
        if (r < 0) { fail++; if (verbose) ir_print(&m, print_line, NULL); }
        else if (r == 0) pass++;
        else {
            if (r & MODE_IEEE) n_ieee++;
            if (r & MODE_FNZ) n_fnz++;
            if (r & MODE_LIBM) n_libm++;
            if (r & MODE_RANGE) nanrange++;
            if (r & MODE_MADRN) n_madrn++;
            if (r & MODE_ZSIGN) n_zsign++;
            if (verbose) printf("  %s: documented difference, mode 0x%x\n", name, (unsigned)r);
        }
        sh_program_free(&p);
        ir_module_fini(&m);
    }
    free(e);
    printf("random differential: %u programs, %u match; documented differences: %u zero-wins multiply,"
           " %u saturate keeps NaN, %u range clamp NaN, %u SFU precision, %u mad product truncation,"
           " %u min/max zero sign; %u fail\n",
           (unsigned)count, (unsigned)pass, (unsigned)n_ieee, (unsigned)n_fnz, (unsigned)nanrange,
           (unsigned)n_libm, (unsigned)n_madrn, (unsigned)n_zsign, (unsigned)fail);
    n_check += count;
    n_fail += fail;
}

/* ------------------------------------------------------------ 4. linkage */

static void test_linkage(void)
{
    static const char *vs =
        "vs_1_1\n dcl_position v0\n dcl_color v1\n dcl_texcoord v2\n"
        " m4x4 oPos, v0, c0\n mov oD0, v1\n mov oT1.xyw, v2\n mov oT0, v2.yxwz\n mov oPts, c4.x\n";
    static const char *ps = "ps_1_4\n texcrd r0.rgb, t1_dw.xyw\n texcrd r1.rgb, t0\n mad r0, r0, r1, v0\n";
    struct sh_parse_opts o;
    struct sh_program vp, fp;
    struct sh_diag d;
    struct sh_nv50_linkage lk;
    struct sh_ir_module vm, pm;
    u32 toks[1024], n, k, c;
    char err[128];
    int r;
    struct env *e = (struct env *)malloc(sizeof *e);

    sh_parse_opts_init(&o);
    r = compile_asm(vs, &o, &vp, &d);
    CHECK(r == 0, "linkage vs: %s", d.msg);
    r |= compile_asm(ps, &o, &fp, &d);
    CHECK(r == 0, "linkage ps: %s", d.msg);
    if (r) { free(e); return; }
    dump_program("link:vs", &vp);
    dump_program("link:ps", &fp);
    r = sh_nv50_link(&vp, &fp, &lk, &d);
    CHECK(r == 0, "sh_nv50_link: %s", d.msg);
    CHECK(vp.nv50.out[0].sem == IR_SEM_POSITION && vp.nv50.out[0].slot[0] == 0, "position is VP output 0 at o[0]");
    CHECK(lk.semantic_ptsz == ((lk.result_map_size - 1) << 4 | 1), "point size mapped last (SEMANTIC_PTSZ 0x%x)", (unsigned)lk.semantic_ptsz);
    CHECK((lk.fp_interp >> 8 & 0xff) == 4, "FP_INTERPOLANT_CTRL OFFSET = 4 (after HPOS)");
    CHECK((lk.fp_interp & 0x08000000u) != 0, "UMASK_W set");
    {
        /* POINT_COORD_REPLACE_MAP: every component of each texture
         * coordinate input (t0, t1) gets c + 1, its colour (v0) 0; the
         * entries follow the fragment inputs from the OFFSET on */
        u32 m = (lk.fp_interp >> 8) & 0xff, i, ntc = 0, nset = 0, bad = 0;
        for (i = 0; i < fp.nv50.ninput; i++) {
            const struct sh_nv50_varying *in = &fp.nv50.in[i];
            if (in->sem == IR_SEM_POSITION) continue;
            for (c = 0; c < 4; c++) {
                u32 nib;
                if (!(in->mask & (1u << c))) continue;
                nib = (lk.point_coord_map[m / 8] >> ((m % 8) * 4)) & 15u;
                if (nib != (in->sem == IR_SEM_TEXCOORD ? c + 1 : 0u)) bad++;
                if (in->sem == IR_SEM_TEXCOORD) ntc++;
                m++;
            }
        }
        for (i = 0; i < 64; i++) if ((lk.point_coord_map[i / 8] >> ((i % 8) * 4)) & 15u) nset++;
        CHECK(!bad && nset == ntc && ntc >= 4, "point coordinate map: %u texcoord components, %u entries set, %u wrong "
              "(%08x %08x)", (unsigned)ntc, (unsigned)nset, (unsigned)bad, (unsigned)lk.point_coord_map[0],
              (unsigned)lk.point_coord_map[1]);
    }

    /* end to end: interpreter vs -> interpreter ps by semantic, against
     * simulator vp -> o[] -> VP_RESULT_MAP -> v[] -> simulator fp */
    env_init(e, 77);
    if (!d3dasm(vs, toks, 1024, &n, err, sizeof err) && !sh_parse_tokens(toks, n, &o, &vm, &d)) {
        if (!d3dasm(ps, toks, 1024, &n, err, sizeof err) && !sh_parse_tokens(toks, n, &o, &pm, &d)) {
            struct sh_interp_io vio, pio;
            struct nv50_sim *s = (struct nv50_sim *)calloc(1, sizeof *s);
            struct nv50_sim_io sio;
            static float ucb[256][4];
            u8 map[68];
            float hpos_w;
            sh_interp_io_init(&vio);
            vio.fconst = (const float (*)[4])e->consts; vio.nfconst = 256;
            memcpy(vio.inputs, e->inputs, sizeof vio.inputs);
            sh_interp_run(&vm, &vio, &d);
            sh_interp_io_init(&pio);
            pio.fconst = (const float (*)[4])e->consts; pio.nfconst = 256;
            for (k = 0; k < pm.ninput; k++) {
                s32 vo = ir_find_output(&vm, pm.inputs[k].usage, pm.inputs[k].usage_index);
                for (c = 0; c < 4; c++) pio.inputs[k][c] = vo >= 0 ? vio.outputs[vo][c] : (c == 3 ? 1.0f : 0.0f);
            }
            sh_interp_run(&pm, &pio, &d);

            /* VP on the simulator */
            memset(&sio, 0, sizeof sio);
            memcpy(sio.inputs, e->inputs, sizeof sio.inputs);
            sio.consts = (const float (*)[4])e->consts; sio.nconst = 256;
            nv50_sim_init(s, NV50_SIM_VP);
            s->zero_wins = 1;                     /* the HAL's ISA_FLAGS.MUL_ZERO_WINS */
            s->gpr_limit = vp.nv50.gpr_count;
            {
                u32 word = 0, attr;
                for (attr = 0; attr < 16; attr++) {
                    u32 en = (vp.nv50.vp_attr_en[attr / 8] >> ((attr % 8) * 4)) & 15u;
                    for (c = 0; c < 4; c++) if (en & (1u << c)) {
                        float v = 0.0f;
                        for (k = 0; k < vp.nv50.ninput; k++) if (vp.nv50.in[k].hw == attr) v = e->inputs[vp.nv50.in[k].ir_slot][c];
                        memcpy(&s->attr[word++], &v, 4);
                    }
                }
            }
            sh_nv50_build_user_cb(&vp, (const float (*)[4])e->consts, 256, ucb, 256);
            s->cb[0] = &ucb[0][0]; s->cb_bytes[0] = vp.nv50.user_cb_vec4 * 16;
            r = nv50_sim_exec(s, vp.code, vp.code_words);
            CHECK(r == 0, "linkage: VP simulation: %s", s->err);
            /* result map -> FP interpolants: interpolant j (j >= OFFSET) takes
             * o[map[j]]; 0x40 = 0, 0x41 = 1; HPOS w (map[3]) feeds 1/w */
            for (k = 0; k < lk.result_map_words; k++) for (c = 0; c < 4; c++) map[4 * k + c] = (u8)(lk.result_map[k] >> (8 * c));
            memcpy(&hpos_w, &s->out[map[3]], 4);
            {
                u32 off = (lk.fp_interp >> 8) & 0xff, cnt = lk.fp_interp & 0xff, j;
                struct nv50_sim *f = (struct nv50_sim *)calloc(1, sizeof *f);
                static float fcb[256][4];
                nv50_sim_init(f, NV50_SIM_FP);
                f->zero_wins = 1;
                f->gpr_limit = fp.nv50.gpr_count;
                f->vary[0] = 1.0f / hpos_w;            /* UMASK = w only */
                for (j = 0; j < cnt; j++) {
                    u32 e8 = map[off + j];
                    float v;
                    if (e8 == 0x40) v = 0.0f;
                    else if (e8 == 0x41) v = 1.0f;
                    else memcpy(&v, &s->out[e8], 4);
                    f->vary[1 + j] = v / hpos_w;           /* perspective inputs carry value / w */
                }
                sh_nv50_build_user_cb(&fp, (const float (*)[4])e->consts, 256, fcb, 256);
                f->cb[0] = &fcb[0][0]; f->cb_bytes[0] = (fp.nv50.user_cb_vec4 ? fp.nv50.user_cb_vec4 : 1) * 16;
                r = nv50_sim_exec(f, fp.code, fp.code_words);
                CHECK(r == 0, "linkage: FP simulation: %s", f->err);
                for (c = 0; c < 4 && !r; c++) {
                    float got;
                    memcpy(&got, &f->r[c], 4);
                    CHECK(sh_float_close(got, pio.outputs[0][c], TOL), "linkage: oC0.%c simulator %.9g interpreter %.9g",
                          "xyzw"[c], (double)got, (double)pio.outputs[0][c]);
                }
                free(f);
            }
            free(s);
            ir_module_fini(&pm);
        }
        ir_module_fini(&vm);
    }
    sh_program_free(&vp);
    sh_program_free(&fp);
    free(e);
}

/* ---------------------------------------------------------------- 5. API */

static void test_api(void)
{
    struct sh_parse_opts o;
    struct sh_program p;
    struct sh_diag d;
    int r;
    u32 toks[256], n;
    char err[128];
    float app[8][4], cb[8][4];
    u32 k;

    sh_parse_opts_init(&o);
    /* ps_1_1 def + constant clamp metadata, and the upload contract */
    r = compile_asm("ps_1_1\n def c2, 2, -0.5, 0.25, 1\n mul r0, v0, c2\n add r0, r0, c1\n", &o, &p, &d);
    CHECK(r == 0, "def program: %s", d.msg);
    if (!r) {
        CHECK(p.nv50.ndef == 1 && p.nv50.defs[0].index == 2, "defs exported");
        CHECK(p.nv50.const_clamp == 1.0f, "ps 1.x constant clamp in metadata");
        CHECK(p.nv50.user_cb_vec4 == 3, "user c-space size %u", (unsigned)p.nv50.user_cb_vec4);
        CHECK(p.nv50.fp_result_count == 4 && p.gpr_count >= 4, "FP result count / gpr count");
        CHECK(p.stage == SH_STAGE_PIXEL && p.code_words >= 2 && (p.code_words & 1) == 0, "code present");
        CHECK((p.code[p.code_words - 1] & 3u) == 1u, "last instruction carries exit");
        for (k = 0; k < 8; k++) { app[k][0] = 3.0f; app[k][1] = -3.0f; app[k][2] = 0.5f; app[k][3] = (float)k; }
        sh_nv50_build_user_cb(&p, (const float (*)[4])app, 8, cb, 8);
        CHECK(cb[1][0] == 1.0f && cb[1][1] == -1.0f && cb[1][2] == 0.5f, "app constants clamped to [-1, 1]");
        CHECK(cb[2][0] == 1.0f && cb[2][1] == -0.5f && cb[2][3] == 1.0f, "def replaces c2 (already clamped at parse)");
        sh_program_free(&p);
        CHECK(p.code == NULL && p.nv50.defs == NULL, "sh_program_free clears");
    }
    /* texkill flags */
    r = compile_asm("ps_1_1\n texkill t0\n mov r0, v0\n", &o, &p, &d);
    CHECK(r == 0 && (p.nv50.fp_control & 0x00100000u) && (p.flags & SH_PROGF_DISCARD), "USES_KIL");
    sh_program_free(&p);
    /* depth export */
    r = compile_asm("ps_1_4\n texcrd r5.rgb, t0\n phase\n texdepth r5\n mov r0, c0\n", &o, &p, &d);
    CHECK(r == 0 && (p.nv50.fp_control & 0x100u) && p.nv50.fp_ctrl_196c == 0x11 && p.nv50.fp_depth_reg == 4 &&
          p.nv50.fp_result_count == 5, "EXPORTS_Z, depth in $r4, 5 results");
    sh_program_free(&p);
    /* vertex attributes and outputs */
    r = compile_asm("vs_1_1\n dcl_position v0\n dcl_normal v3\n mov oPos, v0\n mov oT2.xz, v3.zyxw\n", &o, &p, &d);
    CHECK(r == 0, "vs: %s", d.msg);
    if (!r) {
        CHECK(p.nv50.vp_result_count == 6, "4 position + 2 texcoord words (%u)", (unsigned)p.nv50.vp_result_count);
        CHECK(p.nv50.out[1].sem == IR_SEM_TEXCOORD && p.nv50.out[1].mask == 5 && p.nv50.out[1].slot[0] == 4 &&
              p.nv50.out[1].slot[2] == 5, "partial texcoord packed");
        CHECK(p.nv50.vp_attr_en[0] != 0, "attributes enabled");
        sh_program_free(&p);
    }
    /* sh_compile_tokens default path */
    if (!d3dasm("vs_1_1\n mov oPos, v0\n", toks, 256, &n, err, sizeof err)) {
        r = sh_compile_tokens(toks, n, SH_LEVEL_SM1, &p, &d);
        CHECK(r == 0 && p.code_words, "sh_compile_tokens: %s", d.msg);
        sh_program_free(&p);
        r = sh_compile_tokens(toks, n, SH_LEVEL_SM1, NULL, &d);
        CHECK(r == SH_ERR_ARG, "NULL program");
    }
    /* sm2 / sm3 programs: flow control fails cleanly; straight-line ones
     * must match the interpreter once the sm2 front end accepts them (it
     * reports SH_ERR_UNSUPPORTED for now, which is accepted here) */
    {
        static const struct { const char *text; int expect; } sm23[] = {
            { "ps_2_0\n dcl t0\n dcl_2d s0\n def c0, 1, 2, 3, 4\n texld r0, t0, s0\n mul oC0, r0, c0\n", 0 },
            { "ps_2_0\n dcl t0.xy\n dcl v0\n dcl_cube s1\n texld r1, t0, s1\n texldp r2, t0, s1\n add r0, r1, r2\n"
              " cmp r0, -v0, r0, c3\n mov oC0, r0\n", 0 },
            { "vs_2_0\n dcl_position v0\n dcl_texcoord v1\n mova a0.y, v1.x\n mov r0, c[a0.y + 5]\n"
              " sincos r1.xy, v1.y, c10, c11\n nrm r2.xyz, v0\n pow r3.x, v1.x, v1.y\n mov oPos, v0\n"
              " mov oT0, r0\n mov oT1, r1\n mov oT2.xyz, r2\n mov oT3.x, r3.x\n", 0 },
            { "ps_2_0\n defb b0, true\n defi i0, 1, 1, 1, 1\n rep i0\n if b0\n add r0, r0, v0\n endif\n endrep\n mov oC0, r0\n", SH_ERR_UNSUPPORTED },
            { "vs_3_0\n dcl_position v0\n dcl_position o0\n defi i0, 3, 0, 1, 0\n loop aL, i0\n add r0, r0, c[aL + 4]\n endloop\n mov o0, v0\n", SH_ERR_UNSUPPORTED },
        };
        struct sh_parse_opts o3;
        sh_parse_opts_init(&o3);
        o3.level = SH_LEVEL_SM3;
        for (k = 0; k < sizeof sm23 / sizeof sm23[0]; k++) {
            r = compile_asm(sm23[k].text, &o3, &p, &d);
            CHECK(r == sm23[k].expect || r == SH_ERR_UNSUPPORTED, "sm2/3 program %u: %d (%s), expected %d", (unsigned)k, r, d.msg, sm23[k].expect);
            if (!r) {
                struct sh_ir_module m;
                struct env *e = (struct env *)malloc(sizeof *e);
                char nm[64];
                snprintf(nm, sizeof nm, "sm23:%u", (unsigned)k);
                dump_program(nm, &p);
                if (!d3dasm(sm23[k].text, toks, 256, &n, err, sizeof err) && !sh_parse_tokens(toks, n, &o3, &m, &d)) {
                    env_init(e, 900 + k);
                    CHECK(classify(nm, &m, &p, e, MODE_IEEE | MODE_FNZ) >= 0, "sm2/3 program %u: simulator vs interpreter", (unsigned)k);
                    ir_module_fini(&m);
                }
                free(e);
                sh_program_free(&p);
            }
        }
    }
    /* control flow: valid IR the backend does not translate */
    {
        struct sh_ir_module m;
        struct ir_inst *in;
        s32 o2;
        ir_module_init(&m, SH_STAGE_VERTEX);
        o2 = ir_output_slot(&m, IR_SEM_POSITION, 0);
        in = ir_emit(&m, IR_OP_REP);
        in->src[0] = S(IR_FILE_CONST_INT, 0);
        in = ir_emit(&m, IR_OP_MOV);
        in->dst = ir_dst_reg(IR_FILE_OUTPUT, o2, 15);
        in->src[0] = ir_src_imm(1, 2, 3, 4);
        ir_emit(&m, IR_OP_ENDREP);
        ir_compute_usage(&m);
        r = sh_nv50_compile(&m, &p, &d);
        CHECK(r == SH_ERR_UNSUPPORTED && strstr(d.msg, "control flow"), "flow -> SH_ERR_UNSUPPORTED (%d: %s)", r, d.msg);
        CHECK(p.code == NULL, "no code on failure");
        ir_module_fini(&m);
    }
    /* 17 vertex inputs do not fit */
    {
        struct sh_ir_module m;
        struct ir_inst *in;
        s32 o2;
        ir_module_init(&m, SH_STAGE_VERTEX);
        o2 = ir_output_slot(&m, IR_SEM_POSITION, 0);
        for (k = 0; k < 17; k++) {
            s32 i = ir_input_slot(&m, IR_SEM_GENERIC, (u32)k);
            in = ir_emit(&m, IR_OP_ADD);
            in->dst = ir_dst_reg(IR_FILE_OUTPUT, o2, 15);
            in->src[0] = S(IR_FILE_INPUT, i);
            in->src[1] = S(IR_FILE_INPUT, i);
        }
        ir_compute_usage(&m);
        r = sh_nv50_compile(&m, &p, &d);
        CHECK(r == SH_ERR_LIMIT, "17 attributes -> SH_ERR_LIMIT (%d)", r);
        ir_module_fini(&m);
    }
}

/* A program whose last instruction cannot carry the exit flag (here the
 * predicated movs of a select writing the colour) ends in "exit nop" with
 * the always predicate (emit.c); envytools' hardware tests end their
 * kernels the same way: 0xf0000001 0xe0000781 (hwtest/g80_fp.cc
 * fp_prep_code, hwtest/g80_sfu.cc sfu_prep_code). */
static void test_exit_nop(void)
{
    struct sh_ir_module m;
    struct ir_inst *in;
    struct sh_program p;
    struct sh_diag d;
    struct env *e = (struct env *)malloc(sizeof *e);
    s32 o, i0;
    u32 seed;
    int r;
    ir_module_init(&m, SH_STAGE_PIXEL);
    i0 = ir_input_slot(&m, IR_SEM_TEXCOORD, 0);
    o = ir_output_slot(&m, IR_SEM_COLOR, 0);
    in = ir_emit(&m, IR_OP_CMP);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 15);
    in->src[0] = S(IR_FILE_INPUT, i0);
    in->src[1] = S(IR_FILE_CONST, 0);
    in->src[2] = S(IR_FILE_CONST, 1);
    ir_compute_usage(&m);
    r = sh_nv50_compile(&m, &p, &d);
    CHECK(r == 0, "exit nop program: %s", d.msg);
    if (!r) {
        CHECK(p.code_words >= 2 && p.code[p.code_words - 2] == 0xf0000001u && p.code[p.code_words - 1] == 0xe0000781u,
              "program ends in exit nop (always)");
        CHECK(p.code_words >= 4 && ((p.code[p.code_words - 3] >> 7) & 0x1fu) != 0xfu,
              "the instruction before it is predicated");
        check_listing("fp_cmp_exit_nop", "cmp to the colour output: predicated movs, then exit nop", &p);
        for (seed = 1; seed <= 64; seed++) {
            env_init(e, 500 + seed);
            if (seed & 1) e->inputs[i0][seed >> 1 & 3] = (seed & 2) ? -0.0f : 0.0f;
            CHECK(classify("exit nop program", &m, &p, e, 0) == 0, "exit nop program, input set %u", (unsigned)seed);
        }
        sh_program_free(&p);
    }
    free(e);
    ir_module_fini(&m);
}

/* The depth compare's TEX (lower.c lower_tex): the reference one more
 * argument after the coordinates, argc - 1 = 2 in word 0 bits 22-23 (Mesa
 * emitTEX "if (i->tex.target.isShadow()) argc += 1"), a 1D lookup's
 * arguments (s, 0, ref); the words against the reviewed listing, and the
 * program on the simulator against the interpreter */
static void test_tex_shadow(void)
{
    struct sh_ir_module m;
    struct sh_program p;
    struct sh_diag d;
    u32 k, ntex = 0, seed;
    int r;
    shadow_module(&m, 4, IR_TEX_2D, 1);
    ir_compute_usage(&m);
    r = ir_validate(&m, &d) || sh_nv50_compile(&m, &p, &d);
    CHECK(r == 0, "shadow lookup: %s", d.msg);
    if (!r) {
        for (k = 0; k + 1 < p.code_words; k += 2)
            if ((p.code[k] & 0xf0000003u) == 0xf0000001u && (p.code[k + 1] & 0xe0000000u) == 0 && (p.code[k] & 0x08000000u) == 0) {
                ntex++;
                CHECK(((p.code[k] >> 22) & 3u) == 2, "shadow tex %08x %08x: %u arguments, not 3", (unsigned)p.code[k],
                      (unsigned)p.code[k + 1], (unsigned)(((p.code[k] >> 22) & 3u) + 1));
                CHECK(((p.code[k] >> 9) & 0xffu) == 4 && ((p.code[k] >> 17) & 0x1fu) == 4, "shadow tex: TIC and TSC 4");
            }
        CHECK(ntex == 1, "one texture fetch, %u found", (unsigned)ntex);
        check_listing("fp_tex_shadow", "a depth compare's lookup: the saturated reference as a third tex argument", &p);
        for (seed = 1; seed <= 32; seed++) {
            struct env *e = (struct env *)malloc(sizeof *e);
            env_init(e, 900 + seed);
            CHECK(classify("shadow lookup", &m, &p, e, 0) == 0, "shadow lookup, input set %u", (unsigned)seed);
            free(e);
        }
        sh_program_free(&p);
    }
    ir_module_fini(&m);
    shadow_module(&m, 5, IR_TEX_1D, 0);
    ir_compute_usage(&m);
    r = ir_validate(&m, &d) || sh_nv50_compile(&m, &p, &d);
    CHECK(r == 0, "1D shadow lookup: %s", d.msg);
    if (!r) {
        for (k = 0, ntex = 0; k + 1 < p.code_words; k += 2)
            if ((p.code[k] & 0xf0000003u) == 0xf0000001u && (p.code[k + 1] & 0xe0000000u) == 0) {
                ntex++;
                CHECK(((p.code[k] >> 22) & 3u) == 2, "1D shadow tex: %u arguments, not 3 (s, 0, ref)",
                      (unsigned)(((p.code[k] >> 22) & 3u) + 1));
            }
        CHECK(ntex == 1, "1D: one texture fetch, %u found", (unsigned)ntex);
        sh_program_free(&p);
    }
    ir_module_fini(&m);
}

int main(int argc, char **argv)
{
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    if (argc > 3 && !strcmp(argv[1], "-r")) {        /* random range: -r first count */
        test_random((u32)atoi(argv[2]), (u32)atoi(argv[3]));
        return n_fail ? 1 : 0;
    }
    if (argc > 2 && !strcmp(argv[1], "-s")) {        /* one random seed, verbose */
        verbose = 1;
        test_random((u32)atoi(argv[2]), 1);
        return n_fail ? 1 : 0;
    }
    test_keys();
    test_exit_nop();
    test_tex_shadow();
    test_ops();
    test_random(1, 3000);
    test_linkage();
    test_api();
    if (dump_index) fclose(dump_index);
    printf("%u checks, %u failures\n", (unsigned)n_check, (unsigned)n_fail);
    if (n_fail) return 1;
    printf("ok\n");
    return 0;
}
