/*
 * fixtures_gpu.c - every shader fixture on the card (README.md S1..S3):
 * the fixture harness (test_fixtures.c, which also runs the interpreter)
 * with a hook that runs the compiled program on the 3D engine.
 *
 * Pixel programs (S1): a generated vs_3_0 outputs each input of the
 * program under test from a vertex constant, so the value is the same at
 * all three vertices and interpolation (w = 1) keeps it; the triangle
 * covers an 8x8 RGBA32F target per colour output, cleared to a marker so a
 * discarded pixel shows. Every covered pixel must read the same.
 *
 * Vertex programs (S2): one point of size 2; the result map takes HPOS
 * from the constant entries (0x41 0x41 0x40 0x41: x = y = 1, z = 0,
 * w = 1), so the point covers pixels (0,0)-(1,1) whatever the program
 * computes, and points the flat input of a pass-through pixel program
 * (one input to one RGBA32F target: the backend has one colour output
 * so far) at the program's o[] words, 4 per draw, so every written output
 * word, position included, is read back.
 *
 * Results are compared with the interpreter (the exit criterion, same
 * tolerance as test_nv50_fixtures) and, bit for bit, with the ISA
 * simulator in the HAL's mode (MUL_ZERO_WINS, G92 saturate, w = 1). A
 * difference from the interpreter that the simulator reproduces exactly
 * is a hardware behaviour the simulator already models (HWDIFF); anything
 * else is a failure. Cases the runner cannot run yet (vertex programs,
 * textures, depth output) are counted as skipped with the reason.
 */
#define FIXTURE_BACKEND_HOOK    gpu_fixture_check
#define FIXTURE_BACKEND_SUMMARY gpu_fixture_summary
#define main fixtures_main
int fixtures_main(int argc, char **argv);
#include "test_fixtures.c"
#undef main

#include "gpu3d.h"
#include "fixtures_gpu.h"
#include "backend/nv50/sim/sim.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"

#define GPU_TOL   (1.0f / 16384.0f)    /* test_nv50_fixtures.c NV50_TOL */
#define RT_W      8
#define RT_H      8
#define MARKER    (-12345.0f)

static struct gpu3d *gpu;
static u32 g_cases, g_pass, g_hwdiff, g_fail, g_skip, g_simexact, g_nonuniform;
static const char *skip_why[8];
static u32 skip_n[8], nskipwhy;

static u32 fbits(float f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

static void skip(const char *why)
{
    u32 i;
    g_skip++;
    for (i = 0; i < nskipwhy; i++)
        if (!strcmp(skip_why[i], why)) break;
    if (i == nskipwhy && nskipwhy < 8) skip_why[nskipwhy++] = why;
    if (i < 8) skip_n[i]++;
}

/* The generated vertex program, built as IR (no front end, so colour
 * outputs are not saturated as vs_1_x / vs_2_x colours would be): o =
 * position input 0 (window pixels), then one output per fragment input i
 * with its semantic, = c(i). */
static int make_vp(const struct sh_program *fp, struct sh_program *vp, char *why, size_t whylen)
{
    struct sh_ir_module vm;
    struct sh_diag d;
    struct ir_inst *in;
    s32 ip, op;
    u32 i;
    int r;
    if (ir_module_init(&vm, SH_STAGE_VERTEX)) { snprintf(why, whylen, "out of memory"); return 1; }
    ip = ir_input_slot(&vm, IR_SEM_POSITION, 0);
    op = ir_output_slot(&vm, IR_SEM_POSITION, 0);
    in = ir_emit(&vm, IR_OP_MOV);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, op, 0xf);
    in->src[0] = ir_src_reg(IR_FILE_INPUT, ip);
    for (i = 0; i < fp->nv50.ninput; i++) {
        u32 sem = fp->nv50.in[i].sem, mask = 0xf;
        if (sem == IR_SEM_VPOS || sem == IR_SEM_VFACE || sem == IR_SEM_POSITION) {
            snprintf(why, whylen, "fragment input %s", ir_semantic_name(sem));
            ir_module_fini(&vm);
            return 1;
        }
        op = ir_output_slot(&vm, sem, fp->nv50.in[i].sem_index);
        if (sem == IR_SEM_FOG || sem == IR_SEM_PSIZE) {
            vm.outputs[op].flags |= IR_IOF_SCALAR;
            mask = IR_MASK_X;
        }
        in = ir_emit(&vm, IR_OP_MOV);
        in->dst = ir_dst_reg(IR_FILE_OUTPUT, op, mask);
        in->src[0] = ir_src_reg(IR_FILE_CONST, (s32)i);
    }
    ir_compute_usage(&vm);
    r = ir_validate(&vm, &d);
    if (!r) r = sh_nv50_compile(&vm, vp, &d);
    if (r) snprintf(why, whylen, "generated vertex program: %s", d.msg);
    ir_module_fini(&vm);
    return r ? 1 : 0;
}

static void report(const char *what, const struct tcase *t, const char *msg)
{
    printf("%s gpu %s:%d [%s]: %s\n", what, t->file, t->line, t->name, msg);
}

static void run_pixel(struct tcase *t, const struct sh_ir_module *m, const struct sh_interp_io *iio)
{
    static float vcb[64][4], fcb[4096][4], acb[16][4];
    struct sh_program fp, vp;
    struct sh_nv50_linkage lk;
    struct sh_diag d;
    struct gpu3d_vertex v[3];
    struct nv50_sim_io sio;
    char why[512], err[256];
    float gout[IR_MAX_IO][4];
    u32 k, c, i, nrt = 0, x, y, sim_same = 1;
    int bad = 0, interp_ok = 1, gpu_discard = 0;
    float tol = t->tol > GPU_TOL ? t->tol : GPU_TOL;
    static const float marker[4] = { MARKER, MARKER, MARKER, MARKER };

    int depth = 0;
    for (k = 0; k < m->noutput; k++)
        if (m->outputs[k].usage == IR_SEM_DEPTH) depth = 1;
    if (sh_nv50_compile(m, &fp, &d)) { skip("the backend does not translate it"); return; }
    /* a sampler the program uses without a fixture texture: the
     * interpreter's missing texture, (0, 0, 0, 1) (sampler.c sh_tex_sample) */
    for (k = 0; k < MAX_TEX && k < 16; k++)
        if ((fp.nv50.sampler_mask & (1u << k)) && !t->texels[k]) {
            static const float none[6][4] = { { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 },
                                             { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 } };
            struct sh_texture nt;
            memset(&nt, 0, sizeof nt);
            nt.target = fp.nv50.sampler_target[k] == IR_TEX_CUBE ? IR_TEX_CUBE : IR_TEX_2D;
            nt.width = nt.height = nt.depth = 1;
            nt.texels = &none[0][0];
            nt.address[0] = nt.address[1] = nt.address[2] = SH_ADDR_CLAMP;
            if (gpu3d_texture(gpu, k, &nt, why, sizeof why)) {
                skip("texture not supported by the runner");
                sh_program_free(&fp);
                return;
            }
        }
    for (k = 0; k < MAX_TEX; k++)
        if (t->texels[k] && (fp.nv50.sampler_mask & (1u << k)) && gpu3d_texture(gpu, k, &t->tex[k], why, sizeof why)) {
            skip(t->tex[k].target == IR_TEX_3D ? "volume textures" : "texture not supported by the runner");
            sh_program_free(&fp);
            return;
        }
    if (make_vp(&fp, &vp, why, sizeof why)) {
        report("FAIL", t, why);
        g_fail++;
        sh_program_free(&fp);
        return;
    }
    if (sh_nv50_link(&vp, &fp, &lk, &d)) {
        snprintf(why, sizeof why, "link: %s", d.msg);
        report("FAIL", t, why);
        g_fail++;
        goto out;
    }
    for (k = 0; k < m->noutput; k++)
        if (m->outputs[k].usage == IR_SEM_COLOR && m->outputs[k].usage_index + 1u > nrt) nrt = m->outputs[k].usage_index + 1u;
    if (nrt == 0) nrt = 1;
    if (nrt > GPU3D_MAX_RT) { skip("more than 4 colour outputs"); goto out; }

    /* vertex constants: the fragment inputs; fragment c0 / c1 per contract */
    memset(vcb, 0, sizeof vcb);
    for (i = 0; i < fp.nv50.ninput && i < 64; i++) memcpy(vcb[i], iio->inputs[fp.nv50.in[i].ir_slot], 16);
    memset(fcb, 0, sizeof fcb);
    sh_nv50_build_user_cb(&fp, (const float (*)[4])t->consts, 256, fcb, 4096);
    gpu3d_targets(gpu, nrt, RT_W, RT_H, NV_G80_SURFACE_FORMAT_RGBA32_FLOAT, 16, depth ? GPU3D_ZETA : 0);
    gpu3d_clear(gpu, marker);
    gpu3d_clear_depth(gpu, 0.1234567f);
    if (gpu3d_programs(gpu, &vp, &fp, &lk)) { report("FAIL", t, "program upload"); g_fail++; goto out; }
    gpu3d_constants(gpu, 0, SH_NV50_CB_USER, (const float (*)[4])vcb, vp.nv50.user_cb_vec4 > fp.nv50.ninput ?
                    vp.nv50.user_cb_vec4 : fp.nv50.ninput);
    gpu3d_constants(gpu, 1, SH_NV50_CB_USER, (const float (*)[4])fcb, fp.nv50.user_cb_vec4 ? fp.nv50.user_cb_vec4 : 1);
    if (fp.nv50.bumpenv_mask) {
        memset(acb, 0, sizeof acb);
        sh_nv50_build_aux_cb(&fp, (const float (*)[4])t->bumpenv, acb, 16);
        gpu3d_constants(gpu, 1, SH_NV50_CB_AUX, (const float (*)[4])acb, 16);
    }
    memset(v, 0, sizeof v);
    v[0].a[0][0] = 0;  v[0].a[0][1] = 0;
    v[1].a[0][0] = 16; v[1].a[0][1] = 0;
    v[2].a[0][0] = 0;  v[2].a[0][1] = 16;
    for (i = 0; i < 3; i++) v[i].a[0][3] = 1;
    gpu3d_draw(gpu, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, v, 3, 1);
    if (gpu3d_finish(gpu, 2000)) { report("FAIL", t, "no fence after the draw (see the core's hang log)"); g_fail++; goto out; }

    /* every covered pixel alike; pixel (0,0) is the result */
    for (i = 0; i < nrt; i++)
        for (y = 0; y < RT_H; y++)
            for (x = 0; x < RT_W; x++)
                if (memcmp(gpu3d_pixel(gpu, i, x, y), gpu3d_pixel(gpu, i, 0, 0), 16)) {
                    if (!bad++) {
                        const float *a = gpu3d_pixel(gpu, i, x, y), *b = gpu3d_pixel(gpu, i, 0, 0);
                        snprintf(why, sizeof why, "RT %u pixel (%u,%u) = %.9g %.9g %.9g %.9g, (0,0) = %.9g %.9g %.9g %.9g",
                                 i, x, y, a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
                        report("NOTE", t, why);
                    }
                }
    if (depth)
        for (y = 0; y < RT_H; y++)
            for (x = 0; x < RT_W; x++)
                if (fbits(gpu3d_depth(gpu, x, y)) != fbits(gpu3d_depth(gpu, 0, 0)) && !bad++)
                    report("NOTE", t, "depth differs between pixels");
    if (bad) g_nonuniform++;
    gpu_discard = !memcmp(gpu3d_pixel(gpu, 0, 0, 0), marker, 16);
    memset(gout, 0, sizeof gout);
    for (k = 0; k < m->noutput; k++) {
        if (m->outputs[k].usage == IR_SEM_COLOR) memcpy(gout[k], gpu3d_pixel(gpu, m->outputs[k].usage_index, 0, 0), 16);
        if (m->outputs[k].usage == IR_SEM_DEPTH) gout[k][0] = gpu3d_depth(gpu, 0, 0);
    }

    /* the simulator in the HAL's mode, with the card's w */
    memset(&sio, 0, sizeof sio);
    for (k = 0; k < IR_MAX_IO && k < 32; k++) memcpy(sio.inputs[k], iio->inputs[k], 16);
    sio.consts = (const float (*)[4])t->consts;
    sio.nconst = 256;
    memcpy(sio.bumpenv, t->bumpenv, sizeof sio.bumpenv);
    for (k = 0; k < MAX_TEX && k < 16; k++)
        if (t->texels[k]) sio.tex[k] = &t->tex[k];
    sio.w = 1.0f;
    sio.zero_wins = 1;
    if (nv50_sim_run_program(&fp, &sio, err, sizeof err)) sim_same = 0;
    else if (sio.discarded != gpu_discard) sim_same = 0;

    if (gpu_discard != iio->discarded) {
        interp_ok = 0;
        snprintf(why, sizeof why, "discard %s on the card, %s in the interpreter", gpu_discard ? "fired" : "not fired",
                 iio->discarded ? "fired" : "not fired");
    }
    if (!gpu_discard)
        for (k = 0; k < m->noutput; k++) {
            if (m->outputs[k].usage != IR_SEM_COLOR && m->outputs[k].usage != IR_SEM_DEPTH) continue;
            for (c = 0; c < 4; c++) {
                if (!(m->outputs[k].mask & (1u << c))) continue;
                if (m->outputs[k].usage == IR_SEM_DEPTH && c) continue;
                if (sim_same && memcmp(&gout[k][c], &sio.outputs[k][c], 4)) sim_same = 0;
                if (interp_ok && !sh_float_close(gout[k][c], iio->outputs[k][c], tol)) {
                    interp_ok = 0;
                    snprintf(why, sizeof why, "%s%u.%c: card %.9g (%08x), interpreter %.9g, simulator %.9g",
                             m->outputs[k].usage == IR_SEM_DEPTH ? "oDepth" : "oC",
                             (unsigned)m->outputs[k].usage_index, "xyzw"[c], (double)gout[k][c],
                             (unsigned)fbits(gout[k][c]), (double)iio->outputs[k][c], (double)sio.outputs[k][c]);
                }
            }
        }
    if (sim_same) g_simexact++;
    if (interp_ok) {
        g_pass++;
        if (!sim_same && verbose) report("NOTE", t, "matches the interpreter but not the simulator bit for bit");
    } else if (sim_same) {
        g_hwdiff++;
        report("HWDIFF", t, why);
    } else {
        g_fail++;
        report("FAIL", t, why);
    }
out:
    sh_program_free(&vp);
    sh_program_free(&fp);
}

/* pass-through pixel program: flat TEXCOORD0 -> COLOR0 */
static struct sh_program passthru;
static int passthru_ok;

static int make_passthru(void)
{
    struct sh_ir_module fm;
    struct sh_diag d;
    struct ir_inst *in;
    u32 i;
    int r;
    if (passthru_ok) return 0;
    if (ir_module_init(&fm, SH_STAGE_PIXEL)) return 1;
    for (i = 0; i < 1; i++) {
        s32 ii = ir_input_slot(&fm, IR_SEM_TEXCOORD, i), oo = ir_output_slot(&fm, IR_SEM_COLOR, i);
        fm.inputs[ii].flags |= IR_IOF_FLAT;
        in = ir_emit(&fm, IR_OP_MOV);
        in->dst = ir_dst_reg(IR_FILE_OUTPUT, oo, 0xf);
        in->src[0] = ir_src_reg(IR_FILE_INPUT, ii);
    }
    ir_compute_usage(&fm);
    r = ir_validate(&fm, &d);
    if (!r) r = sh_nv50_compile(&fm, &passthru, &d);
    ir_module_fini(&fm);
    if (r) {
        printf("gpu: pass-through pixel program: %s\n", d.msg);
        return 1;
    }
    passthru_ok = 1;
    return 0;
}

static void run_vertex(struct tcase *t, const struct sh_ir_module *m, const struct sh_interp_io *iio)
{
    static float vcb[4096][4], zero[1][4];
    struct sh_program vp;
    struct sh_nv50_linkage lk;
    struct sh_diag d;
    struct gpu3d_vertex v;
    struct nv50_sim_io sio;
    char why[512], err[256];
    static const float marker[4] = { MARKER, MARKER, MARKER, MARKER };
    struct { u32 word, slot, comp; } w[128];
    u32 nw = 0, j, c, i, b, nattr = 1, x, y, sim_same = 1, bad = 0;
    int interp_ok = 1, sim_ok;
    float tol = t->tol > GPU_TOL ? t->tol : GPU_TOL;

    if (make_passthru()) { report("FAIL", t, "no pass-through program"); g_fail++; return; }
    if (sh_nv50_compile(m, &vp, &d)) { skip("the backend does not translate it"); return; }
    for (j = 0; j < vp.nv50.noutput; j++) {
        u32 slot = vp.nv50.out[j].ir_slot, want = m->outputs[slot].mask & vp.nv50.out[j].mask;
        if (m->outputs[slot].flags & IR_IOF_SCALAR) want &= 1u;
        for (c = 0; c < 4; c++)
            if ((want & (1u << c)) && nw < 128) {
                w[nw].word = vp.nv50.out[j].slot[c];
                w[nw].slot = slot;
                w[nw].comp = c;
                nw++;
            }
    }
    /* the simulator in the HAL's mode */
    memset(&sio, 0, sizeof sio);
    for (j = 0; j < IR_MAX_IO && j < 32; j++) memcpy(sio.inputs[j], iio->inputs[j], 16);
    sio.consts = (const float (*)[4])t->consts;
    sio.nconst = 256;
    sio.zero_wins = 1;
    sim_ok = nv50_sim_run_program(&vp, &sio, err, sizeof err) == 0;
    if (!sim_ok) sim_same = 0;

    memset(vcb, 0, sizeof vcb);
    sh_nv50_build_user_cb(&vp, (const float (*)[4])t->consts, 256, vcb, 4096);
    memset(&v, 0, sizeof v);
    for (i = 0; i < vp.nv50.ninput; i++) {
        u32 hw = vp.nv50.in[i].hw;
        if (hw >= GPU3D_MAX_ATTR) continue;
        memcpy(v.a[hw], iio->inputs[vp.nv50.in[i].ir_slot], 16);
        if (hw + 1 > nattr) nattr = hw + 1;
    }
    if (sh_nv50_link(&vp, &passthru, &lk, &d)) {
        snprintf(why, sizeof why, "link: %s", d.msg);
        report("FAIL", t, why);
        g_fail++;
        sh_program_free(&vp);
        return;
    }
    for (b = 0; b < nw && interp_ok; b += 4) {
        u8 map[8];
        float got[4];
        memset(map, 0x40, sizeof map);
        map[0] = 0x41;               /* HPOS x = 1 */
        map[1] = 0x41;               /* y = 1 */
        map[3] = 0x41;               /* z = 0, w = 1 */
        for (i = 0; i < 4 && b + i < nw; i++) map[4 + i] = (u8)w[b + i].word;
        lk.result_map_size = 8;
        lk.result_map_words = 2;
        for (i = 0; i < 2; i++)
            lk.result_map[i] = (u32)map[4 * i] | (u32)map[4 * i + 1] << 8 | (u32)map[4 * i + 2] << 16 |
                               (u32)map[4 * i + 3] << 24;
        lk.semantic_ptsz = 0;        /* the program's point size does not move the point */
        gpu3d_targets(gpu, 1, RT_W, RT_H, NV_G80_SURFACE_FORMAT_RGBA32_FLOAT, 16, 0);
        gpu3d_clear(gpu, marker);
        if (gpu3d_programs(gpu, &vp, &passthru, &lk)) { report("FAIL", t, "program upload"); g_fail++; goto out; }
        gpu3d_constants(gpu, 0, SH_NV50_CB_USER, (const float (*)[4])vcb, vp.nv50.user_cb_vec4 ? vp.nv50.user_cb_vec4 : 1);
        gpu3d_constants(gpu, 1, SH_NV50_CB_USER, (const float (*)[4])zero, 1);
        gpu3d_point_size(gpu, 2.0f);
        gpu3d_draw(gpu, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_POINTS, &v, 1, nattr);
        if (gpu3d_finish(gpu, 2000)) { report("FAIL", t, "no fence after the draw (see the core's hang log)"); g_fail++; goto out; }
        for (y = 0; y < 2; y++)
            for (x = 0; x < 2; x++)
                if (memcmp(gpu3d_pixel(gpu, 0, x, y), gpu3d_pixel(gpu, 0, 0, 0), 16)) bad++;
        if (!memcmp(gpu3d_pixel(gpu, 0, 0, 0), marker, 16)) {
            report("FAIL", t, "the point drew nothing");
            g_fail++;
            goto out;
        }
        for (i = 0; i < 4; i++) got[i] = ((const float *)gpu3d_pixel(gpu, 0, 0, 0))[i];
        for (i = 0; i < 4 && b + i < nw; i++) {
            float gv = got[i], iv = iio->outputs[w[b + i].slot][w[b + i].comp];
            if (sim_same && memcmp(&gv, &sio.outputs[w[b + i].slot][w[b + i].comp], 4)) sim_same = 0;
            if (interp_ok && !sh_float_close(gv, iv, tol)) {
                interp_ok = 0;
                snprintf(why, sizeof why, "%s%u.%c (o[%u]): card %.9g (%08x), interpreter %.9g, simulator %.9g",
                         ir_semantic_name(m->outputs[w[b + i].slot].usage),
                         (unsigned)m->outputs[w[b + i].slot].usage_index, "xyzw"[w[b + i].comp],
                         (unsigned)w[b + i].word, (double)gv, (unsigned)fbits(gv), (double)iv,
                         (double)sio.outputs[w[b + i].slot][w[b + i].comp]);
            }
        }
    }
    if (bad) {
        g_nonuniform++;
        report("NOTE", t, "the four pixels of the point differ");
    }
    if (sim_same) g_simexact++;
    if (interp_ok) g_pass++;
    else if (sim_same) { g_hwdiff++; report("HWDIFF", t, why); }
    else { g_fail++; report("FAIL", t, why); }
out:
    sh_program_free(&vp);
}

static void gpu_fixture_check(struct tcase *t, const struct sh_ir_module *m, const struct sh_interp_io *iio)
{
    g_cases++;
    if (m->stage == SH_STAGE_VERTEX) { run_vertex(t, m, iio); return; }
    run_pixel(t, m, iio);
}

static void gpu_fixture_summary(void)
{
    u32 i;
    printf("gpu: %u fixture programs: %u match the interpreter, %u differ as the simulator predicts (HWDIFF), "
           "%u fail, %u skipped; %u bit for bit as the simulator; %u with pixels that differ\n",
           (unsigned)g_cases, (unsigned)g_pass, (unsigned)g_hwdiff, (unsigned)g_fail, (unsigned)g_skip,
           (unsigned)g_simexact, (unsigned)g_nonuniform);
    for (i = 0; i < nskipwhy; i++) printf("gpu:   skipped %u: %s\n", (unsigned)skip_n[i], skip_why[i]);
}

int gpu_fixtures(struct gpu3d *g, int argc, char **argv)
{
    char *args[3];
    gpu = g;
    args[0] = argv[0];
    args[1] = argc > 1 ? argv[1] : NULL;
    args[2] = NULL;
    fixtures_main(argc > 1 ? 2 : 1, args);
    return g_fail || n_fail ? 1 : 0;
}
