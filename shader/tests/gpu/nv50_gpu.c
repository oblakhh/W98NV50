/* SPDX-License-Identifier: MIT */
/*
 * nv50_gpu.c - test_nv50's programs on the card (README.md `nv50`): the
 * operations the sm1 front end never produces (pow, nrm, sincos, crs, ...,
 * cube / 3D / 1D / bias / txl fetches, flat inputs) and the random IR
 * differential. test_nv50.c runs each through the interpreter and the
 * simulator as in make test; the hook runs it on the card (gpu_stage.c)
 * and compares with both, like fixtures_gpu.c.
 */
#include "gpu_stage.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"

struct env;
static void card_check(const char *what, const struct sh_ir_module *m, const struct env *e);
#define NV50_CARD_HOOK card_check
#define main test_nv50_main
int test_nv50_main(int argc, char **argv);
#include "test_nv50.c"
#undef main

#include "nv50_gpu.h"

static u32 fbits(float f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

static u32 c_runs, c_pass, c_simdiff, c_fail, c_skip, c_simexact, c_nonuniform;
static int c_verbose;

/* NV50_GPU_POISON=v: before each pixel program, a program that leaves
 * every register $r0..$r15 at the float v (does a result depend on what
 * an earlier program left?) */
static u32 poison_bits;

static u32 poison_gprs = 16;

static void patch_poison(struct sh_program *p)
{
    u32 w[300], n = 0, k;
    const char *only = getenv("NV50_GPU_POISON_REG");     /* poison only $r<n>, -8 in the others */
    for (k = 0; k < poison_gprs; k++) {
        u32 b = poison_bits;
        if (only && (u32)atoi(only) != k) b = 0xc1000000u;
        w[n++] = 0x10008001u | k << 2 | (b & 0x3fu) << 16;               /* mov b32 $rk imm */
        w[n++] = (b >> 6) << 2 | 3u;
    }
    w[n++] = 0xf0000001u; w[n++] = 0xe0000781u;                          /* exit nop */
    free(p->code);
    p->code = (u32 *)malloc(n * 4u);
    if (!p->code) { p->code_words = 0; return; }
    memcpy(p->code, w, n * 4u);
    p->code_words = n;
    p->nv50.instructions = n / 2;
    p->nv50.gpr_count = p->gpr_count = poison_gprs;
}

/* NV50_GPU_TEXDUMP=1 (debugging): the first texauto's four result
 * registers are copied right after it to four spare registers, which
 * become the colour output; discards become nops */
static void patch_texdump(struct sh_program *p)
{
    u32 n = p->code_words / 2, k, t = n, g, base, spare = p->nv50.gpr_count, *c, j = 0;
    for (k = 0; k < n; k++) {
        u32 w0 = p->code[2 * k], w1 = p->code[2 * k + 1];
        if ((w0 >> 28) == 0xfu && (w1 >> 29) == 0u && t == n) t = k;
        if (w0 == 0x00000003u) { p->code[2 * k] = 0xf0000001u; p->code[2 * k + 1] = 0xe0000780u | (w1 & 3u); }  /* discard -> nop */
    }
    if (t == n) return;
    base = (p->code[2 * t] >> 2) & 0x7fu;
    c = (u32 *)malloc((p->code_words + 16) * 4u);
    if (!c) return;
    for (k = 0; k < n; k++) {
        u32 w1 = p->code[2 * k + 1];
        if (k == n - 1) w1 &= ~1u;                                          /* the exit moves to the end */
        c[j++] = p->code[2 * k];
        c[j++] = w1;
        if (k == t)
            for (g = 0; g < 4; g++) { c[j++] = 0x10000001u | (spare + g) << 2 | (base + g) << 9; c[j++] = 0x0403c780u; }
    }
    for (g = 0; g < 4; g++) { c[j++] = 0x10000001u | g << 2 | (spare + g) << 9; c[j++] = 0x0403c780u | (g == 3 ? 1u : 0u); }
    free(p->code);
    p->code = c;
    p->code_words = j;
    p->nv50.instructions = j / 2;
    p->nv50.gpr_count = p->gpr_count = spare + 4;
}

/* NV50_GPU_KILLDUMP=1 (debugging): the first discard becomes a mov of
 * 1.0 to a spare flag register under the same predicate; the value its
 * set compared (both sources, copied just before the set) and the flag
 * become the colour output (flag, src1, src2, 1) */
static void patch_killdump(struct sh_program *p)
{
    u32 n = p->code_words / 2, k, kd = n, sp = p->nv50.gpr_count, *c, j = 0, s1, s2;
    for (k = 1; k < n; k++)
        if (p->code[2 * k] == 0x00000003u) { kd = k; break; }
    if (kd == n) return;
    s1 = (p->code[2 * (kd - 1)] >> 9) & 0x7fu;
    s2 = (p->code[2 * (kd - 1)] >> 16) & 0x7fu;
    c = (u32 *)malloc((p->code_words + 24) * 4u);
    if (!c) return;
    for (k = 0; k < n; k++) {
        u32 w0 = p->code[2 * k], w1 = p->code[2 * k + 1];
        if (k == kd - 1) {
            c[j++] = 0x10000001u | (sp + 1) << 2 | s1 << 9; c[j++] = 0x0403c780u;   /* mov $rsp+1 src1 */
            c[j++] = 0x10000001u | (sp + 2) << 2 | s2 << 9; c[j++] = 0x0403c780u;   /* mov $rsp+2 src2 */
            c[j++] = 0x10008001u | sp << 2; c[j++] = 0x00000003u;                   /* mov $rsp 0 */
            c[j++] = 0x10008001u | (sp + 3) << 2; c[j++] = 0x03f80003u;             /* mov $rsp+3 1.0 */
        }
        if (k == kd) {
            c[j++] = 0x10000001u | sp << 2 | (sp + 3) << 9;                          /* (pred) mov $rsp $rsp+3 */
            c[j++] = (0x0403c780u & ~0x3f80u) | (w1 & 0x3f80u);
            continue;
        }
        if (k == n - 1) w1 &= ~1u;
        c[j++] = w0;
        c[j++] = w1;
        if ((w0 >> 28) == 0xfu && (w1 >> 29) == 0u && getenv("NV50_GPU_INSERT")) {
            /* NV50_GPU_INSERT="w0:w1,w0:w1": instructions after every texauto */
            const char *q = getenv("NV50_GPU_INSERT");
            char *e;
            while (*q && j + 2 < p->code_words + 24) {
                u32 a = (u32)strtoul(q, &e, 16), b;
                if (*e != ':') break;
                b = (u32)strtoul(e + 1, &e, 16);
                c[j++] = a;
                c[j++] = b;
                if (*e != ',') break;
                q = e + 1;
            }
        }
    }
    c[j++] = 0x10000001u | 0u << 2 | sp << 9; c[j++] = 0x0403c780u;
    c[j++] = 0x10000001u | 1u << 2 | (sp + 1) << 9; c[j++] = 0x0403c780u;
    c[j++] = 0x10000001u | 2u << 2 | (sp + 2) << 9; c[j++] = 0x0403c780u;
    c[j++] = 0x10000001u | 3u << 2 | (sp + 3) << 9; c[j++] = 0x0403c781u;            /* exit */
    free(p->code);
    p->code = c;
    p->code_words = j;
    p->nv50.instructions = j / 2;
    p->nv50.gpr_count = p->gpr_count = sp + 4;
}

static void card_check(const char *what, const struct sh_ir_module *m, const struct env *e)
{
    struct sh_interp_io io;
    struct sh_diag d;
    struct gpu_stage_result r;
    u32 k;
    sh_interp_io_init(&io);
    io.fconst = (const float (*)[4])e->consts;
    io.nfconst = 256;
    memcpy(io.inputs, e->inputs, sizeof io.inputs);
    memcpy(io.bumpenv, e->bumpenv, sizeof io.bumpenv);
    for (k = 0; k < ENV_NTEX; k++) io.tex[k] = &e->tex[k];
    if (sh_interp_run(m, &io, &d)) return;          /* test_nv50 reports it */
    if (getenv("NV50_GPU_POISON") && m->stage == SH_STAGE_PIXEL) {
        float pv = (float)atof(getenv("NV50_GPU_POISON"));
        struct sh_program cp;
        memcpy(&poison_bits, &pv, 4);
        poison_gprs = 16;                    /* the program's own register count, so the registers line up */
        if (!sh_nv50_compile(m, &cp, &d)) {
            poison_gprs = cp.nv50.gpr_count;
            sh_program_free(&cp);
        }
        gpu_stage_patch = patch_poison;
        gpu_run_stage(m, &io, TOL, &r);
        gpu_stage_patch = NULL;
    }
    if (getenv("NV50_GPU_TEXDUMP") || getenv("NV50_GPU_KILLDUMP")) {
        gpu_stage_patch = getenv("NV50_GPU_KILLDUMP") ? patch_killdump : patch_texdump;
        gpu_run_stage(m, &io, TOL, &r);
        gpu_stage_patch = NULL;
        for (k = 0; k < m->noutput; k++)
            if (m->outputs[k].usage == IR_SEM_COLOR)
                printf("texdump %s: card %.9g %.9g %.9g %.9g, simulator %.9g %.9g %.9g %.9g%s\n", what,
                       (double)r.out[k][0], (double)r.out[k][1], (double)r.out[k][2], (double)r.out[k][3],
                       (double)r.sim_out[k][0], (double)r.sim_out[k][1], (double)r.sim_out[k][2],
                       (double)r.sim_out[k][3], r.nonuniform ? " (pixels differ)" : "");
        return;
    }
    gpu_run_stage(m, &io, TOL, &r);
    c_runs++;
    if (r.verdict != GPU_SKIP && r.sim_exact) c_simexact++;
    if (r.nonuniform) {
        c_nonuniform++;
        printf("NOTE card %s: covered pixels differ\n", what);
    }
    switch (r.verdict) {
    case GPU_PASS:
        c_pass++;
        if (!r.sim_exact && c_verbose) printf("NOTE card %s: matches the interpreter, not the simulator bit for bit\n", what);
        break;
    case GPU_SIMDIFF:
        c_simdiff++;
        if (c_verbose) printf("SIMDIFF card %s: %s\n", what, r.why);
        break;
    case GPU_SKIP:
        c_skip++;
        printf("SKIP card %s: %s\n", what, r.why);
        break;
    default:
        c_fail++;
        printf("FAIL card %s: %s\n", what, r.why);
        if (c_verbose) {
            u32 c;
            for (k = 0; k < m->noutput; k++)
                for (c = 0; c < 4; c++)
                    if (r.got[k] & (1u << c))
                        printf("    %s%u.%c: card %.9g (%08x), interpreter %.9g, simulator %.9g (%08x)%s\n",
                               ir_semantic_name(m->outputs[k].usage), (unsigned)m->outputs[k].usage_index, "xyzw"[c],
                               (double)r.out[k][c], (unsigned)fbits(r.out[k][c]), (double)io.outputs[k][c],
                               (double)r.sim_out[k][c], (unsigned)fbits(r.sim_out[k][c]), r.sim_ran ? "" : r.sim_err);
            ir_print(m, print_line, NULL);
            {
                struct sh_program p;
                FILE *f;
                if (!sh_nv50_compile(m, &p, &d) && (f = fopen("build/nv50-gpu-fail.words", "w"))) {
                    for (k = 0; k < p.code_words; k++) fprintf(f, "0x%08x%s", (unsigned)p.code[k], (k & 1) ? "\n" : " ");
                    fclose(f);
                    printf("    code: build/nv50-gpu-fail.words (envydis -m g80 -V g84 -O fp -w)\n");
                    sh_program_free(&p);
                }
            }
        }
        break;
    }
}

/* test_nv50's linkage pair on the card: the vs_1_1 program computes the
 * position (m4x4 with c0..c3 chosen so that w = W and x / w, y / w cover
 * the 8x8 target; an x / y without the division covers it too), routes
 * colour and texcoords through the result map (oT1.xyw, oT0 swizzled,
 * oPts last), and the ps_1_4 program reads them (t1_dw projection). The
 * colour and texcoord inputs are the same at the three vertices, so the
 * interpolated inputs are constant: the interpreter's vs -> ps chain gives
 * the colour. W = 1, 2, 0.5: perspective interpolation divides by w and
 * multiplies back. */
static u32 l_runs, l_fail;

static void card_linkage(struct gpu3d *g)
{
    static const char *vs =
        "vs_1_1\n dcl_position v0\n dcl_color v1\n dcl_texcoord v2\n"
        " m4x4 oPos, v0, c0\n mov oD0, v1\n mov oT1.xyw, v2\n mov oT0, v2.yxwz\n mov oPts, c4.x\n";
    static const char *ps = "ps_1_4\n texcrd r0.rgb, t1_dw.xyw\n texcrd r1.rgb, t0\n mad r0, r0, r1, v0\n";
    static const float marker[4] = { -12345.0f, -12345.0f, -12345.0f, -12345.0f };
    static const float ws[3] = { 1.0f, 2.0f, 0.5f };
    static float vcb[256][4], fcb[256][4];
    struct env *e = (struct env *)malloc(sizeof *e);
    struct sh_parse_opts o;
    u32 it, seed;
    if (!e) return;
    sh_parse_opts_init(&o);
    for (it = 0; it < 3; it++)
        for (seed = 0; seed < 8; seed++) {
            struct sh_program vp, fp;
            struct sh_nv50_linkage lk;
            struct sh_ir_module vm, pm;
            struct sh_interp_io vio, pio;
            struct sh_diag d;
            struct gpu3d_vertex v[3];
            u32 toks[1024], n, k, c, x, y, nattr = 1, ok = 1, other = 0;
            char err[128];
            float W = ws[it], got[4];
            env_init(e, 77 + seed);
            memset(e->consts, 0, 5 * sizeof e->consts[0]);
            e->consts[0][0] = W; e->consts[1][1] = W; e->consts[2][3] = 0.5f * W; e->consts[3][3] = W;   /* oPos = (Wx, Wy, W/2, W) */
            e->consts[4][0] = 1.0f;
            memset(&vp, 0, sizeof vp);
            memset(&fp, 0, sizeof fp);
            if (compile_asm(vs, &o, &vp, &d) || compile_asm(ps, &o, &fp, &d) || sh_nv50_link(&vp, &fp, &lk, &d)) {
                printf("FAIL card linkage: compile / link: %s\n", d.msg);
                l_fail++;
                sh_program_free(&vp);
                sh_program_free(&fp);
                continue;
            }
            /* interpreter: vs at vertex 0, ps on its outputs by semantic */
            if (d3dasm(vs, toks, 1024, &n, err, sizeof err) || sh_parse_tokens(toks, n, &o, &vm, &d)) break;
            if (d3dasm(ps, toks, 1024, &n, err, sizeof err) || sh_parse_tokens(toks, n, &o, &pm, &d)) { ir_module_fini(&vm); break; }
            sh_interp_io_init(&vio);
            vio.fconst = (const float (*)[4])e->consts;
            vio.nfconst = 256;
            memcpy(vio.inputs, e->inputs, sizeof vio.inputs);
            for (k = 0; k < vm.ninput; k++)
                if (vm.inputs[k].usage == IR_SEM_POSITION) {
                    vio.inputs[k][0] = 0; vio.inputs[k][1] = 0; vio.inputs[k][2] = 0; vio.inputs[k][3] = 1;
                }
            sh_interp_run(&vm, &vio, &d);
            sh_interp_io_init(&pio);
            pio.fconst = (const float (*)[4])e->consts;
            pio.nfconst = 256;
            for (k = 0; k < pm.ninput; k++) {
                s32 vo = ir_find_output(&vm, pm.inputs[k].usage, pm.inputs[k].usage_index);
                for (c = 0; c < 4; c++) pio.inputs[k][c] = vo >= 0 ? vio.outputs[vo][c] : (c == 3 ? 1.0f : 0.0f);
            }
            sh_interp_run(&pm, &pio, &d);

            /* the card */
            memset(v, 0, sizeof v);
            for (k = 0; k < vp.nv50.ninput; k++) {
                u32 hw = vp.nv50.in[k].hw, slot = vp.nv50.in[k].ir_slot, i;
                if (hw >= GPU3D_MAX_ATTR) continue;
                for (i = 0; i < 3; i++) memcpy(v[i].a[hw], e->inputs[slot], 16);
                if (vm.inputs[slot].usage == IR_SEM_POSITION)
                    for (i = 0; i < 3; i++) {
                        v[i].a[hw][0] = i == 1 ? 16.0f : 0.0f;
                        v[i].a[hw][1] = i == 2 ? 16.0f : 0.0f;
                        v[i].a[hw][2] = 0.0f;
                        v[i].a[hw][3] = 1.0f;
                    }
                if (hw + 1 > nattr) nattr = hw + 1;
            }
            memset(vcb, 0, sizeof vcb);
            memset(fcb, 0, sizeof fcb);
            sh_nv50_build_user_cb(&vp, (const float (*)[4])e->consts, 256, vcb, 256);
            sh_nv50_build_user_cb(&fp, (const float (*)[4])e->consts, 256, fcb, 256);
            gpu3d_targets(g, 1, 8, 8, NV_G80_SURFACE_FORMAT_RGBA32_FLOAT, 16, 0);
            gpu3d_clear(g, marker);
            if (gpu3d_programs(g, &vp, &fp, &lk)) ok = 0;
            gpu3d_constants(g, 0, SH_NV50_CB_USER, (const float (*)[4])vcb, vp.nv50.user_cb_vec4 ? vp.nv50.user_cb_vec4 : 1);
            gpu3d_constants(g, 1, SH_NV50_CB_USER, (const float (*)[4])fcb, fp.nv50.user_cb_vec4 ? fp.nv50.user_cb_vec4 : 1);
            gpu3d_draw(g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, v, 3, nattr);
            if (gpu3d_finish(g, 2000)) ok = 0;
            memcpy(got, gpu3d_pixel(g, 0, 0, 0), 16);
            for (y = 0; y < 8; y++)
                for (x = 0; x < 8; x++) {
                    const float *q = (const float *)gpu3d_pixel(g, 0, x, y);
                    if (memcmp(q, marker, 16) && memcmp(q, got, 16)) other++;
                }
            for (c = 0; c < 4; c++)
                if (!sh_float_close(got[c], pio.outputs[0][c], TOL)) ok = 0;
            l_runs++;
            if (!ok || other) {
                l_fail++;
                printf("FAIL card linkage W %g seed %u: card %.9g %.9g %.9g %.9g, interpreter %.9g %.9g %.9g %.9g; %u covered "
                       "pixels differ\n", (double)W, (unsigned)seed, (double)got[0], (double)got[1], (double)got[2],
                       (double)got[3], (double)pio.outputs[0][0], (double)pio.outputs[0][1], (double)pio.outputs[0][2],
                       (double)pio.outputs[0][3], (unsigned)other);
            }
            ir_module_fini(&pm);
            ir_module_fini(&vm);
            sh_program_free(&vp);
            sh_program_free(&fp);
        }
    printf("nv50-gpu linkage: %u linked vs_1_1 -> ps_1_4 draws (w = 1, 2, 0.5), %u fail\n", (unsigned)l_runs,
           (unsigned)l_fail);
    free(e);
}

int gpu_nv50(struct gpu3d *g, int argc, char **argv)
{
    u32 first = 1, count = 3000;
    gpu_stage_init(g);
    if (argc > 1 && !strcmp(argv[1], "-v")) { c_verbose = 1; argc--; argv++; }
    if (argc > 1 && !strcmp(argv[1], "link")) {
        card_linkage(g);
        return l_fail ? 1 : 0;
    }
    if (argc > 2) { first = (u32)atoi(argv[1]); count = (u32)atoi(argv[2]); }
    else test_ops();
    test_random(first, count);
    if (argc <= 2) card_linkage(g);
    printf("nv50-gpu: %u program runs: %u match the interpreter, %u differ as the simulator predicts, %u fail, "
           "%u skipped; %u bit for bit as the simulator; %u with pixels that differ\n", (unsigned)c_runs,
           (unsigned)c_pass, (unsigned)c_simdiff, (unsigned)c_fail, (unsigned)c_skip, (unsigned)c_simexact,
           (unsigned)c_nonuniform);
    (void)test_nv50_main;
    return c_fail || n_fail || l_fail ? 1 : 0;
}
