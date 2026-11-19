/* SPDX-License-Identifier: MIT */
/*
 * ff_gpu.c - the fixed-function suite on the card (README.md `ff`): test_ff.c
 * (the Windows results recorded in Wine's d3d9 / ddraw tests, the
 * comparisons with the independent D3D reference, the random states) with
 * every vertex and pixel program run on the 3D engine (gpu_stage.c), as
 * test_ff_nv50.c runs them on the simulator. A run that matches the
 * interpreter hands the card's outputs downstream, so the reference and
 * Windows comparisons judge what the card produced. A difference the
 * simulator reproduces bit for bit is a documented hardware behaviour
 * that test_ff_nv50 already judged (it keeps the interpreter's values,
 * as test_ff_nv50 does); anything else fails.
 *
 * The linked VP -> FP chains (test_ff_nv50's chain hook) run on the card
 * too: the two programs linked by sh_nv50_link, drawn as one point whose
 * position the result map takes from its constant entries (as the vertex
 * runner does, so the transform cannot move it off the target; w = 1),
 * the other outputs routed to the FP's interpolants as the link says. The
 * colour must match the per-stage chain's within its tolerance, or the
 * simulator's run of the same linked chain in the card's mode (zero-wins,
 * 1/256 filter weights) bit for bit... within 1/16384.
 */
#define FF_NO_MAIN
#include "test_ff.c"

#include "gpu_stage.h"
#include "ff_gpu.h"
#include "backend/nv50/sim/sim.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"

#define GPU_TOL (1.0f / 16384.0f)

static u32 f_runs[2], f_pass, f_simdiff, f_fail, f_skip, f_exact, f_nonuni;

static void print_ir_line(const char *line, void *ctx)
{
    (void)ctx;
    printf("      %s\n", line);
}

static int ff_gpu_stage(const struct sh_ir_module *m, struct sh_interp_io *io)
{
    struct gpu_stage_result r;
    const char *what = m->stage ? "pixel" : "vertex";
    u32 k, c;
    gpu_run_stage(m, io, GPU_TOL, &r);
    f_runs[m->stage ? 1 : 0]++;
    if (r.verdict != GPU_SKIP && r.sim_exact) f_exact++;
    if (r.nonuniform) f_nonuni++;
    switch (r.verdict) {
    case GPU_PASS:
        f_pass++;
        /* the card's values downstream, unless a linearly filtered texture
         * was sampled: its 8-bit weights (a documented hardware behaviour)
         * stay within the stage tolerance but not within the reference
         * comparisons' (test_ff_nv50 likewise keeps the interpreter's
         * values for documented differences) */
        for (k = 0; k < 16; k++)
            if ((m->sampler_mask & (1u << k)) && io->tex[k] && io->tex[k]->filter == SH_FILTER_LINEAR) return 0;
        for (k = 0; k < IR_MAX_IO; k++)
            for (c = 0; c < 4; c++)
                if (r.got[k] & (1u << c)) io->outputs[k][c] = r.out[k][c];
        return 0;
    case GPU_SIMDIFF:
        f_simdiff++;
        if (getenv("FF_VERBOSE")) printf("    HWDIFF on the card (%s program): %s\n", what, r.why);
        return 0;
    case GPU_SKIP:
        f_skip++;
        printf("    SKIP on the card (%s program): %s\n", what, r.why);
        return 0;
    default:
        f_fail++;
        CHECK(0, "card (%s program): %s", what, r.why);
        if (getenv("FF_GPU_DUMP") && f_fail <= (u32)atoi(getenv("FF_GPU_DUMP"))) {
            for (k = 0; k < m->ninput; k++)
                printf("    in %s%u = %.9g %.9g %.9g %.9g\n", ir_semantic_name(m->inputs[k].usage), m->inputs[k].usage_index,
                       io->inputs[k][0], io->inputs[k][1], io->inputs[k][2], io->inputs[k][3]);
            for (k = 0; k < 16; k++)
                if (io->tex[k])
                    printf("    tex %u: target %u %ux%ux%u filter %u address %u %u %u, sampler target %u\n", k,
                           io->tex[k]->target, io->tex[k]->width, io->tex[k]->height, io->tex[k]->depth, io->tex[k]->filter,
                           io->tex[k]->address[0], io->tex[k]->address[1], io->tex[k]->address[2], m->sampler_target[k]);
            ir_print(m, print_ir_line, NULL);
            {
                /* the compiled code, for envydis -m g80 -V g84 -O fp -n -w */
                struct sh_program pp;
                struct sh_diag dd;
                char path[64];
                FILE *f;
                u32 w;
                snprintf(path, sizeof path, "build/ff-gpu-fail-%u.words", (unsigned)f_fail);
                if (!sh_nv50_compile(m, &pp, &dd) && (f = fopen(path, "w"))) {
                    for (w = 0; w < pp.code_words; w++) fprintf(f, "0x%08x%s", (unsigned)pp.code[w], (w & 1) ? "\n" : " ");
                    fclose(f);
                    printf("    code: %u words in %s (gpr_count %u)\n", (unsigned)pp.code_words, path, (unsigned)pp.nv50.gpr_count);
                    sh_program_free(&pp);
                }
            }
            {
                struct gpu_stage_result r2;
                int rep;
                for (rep = 0; rep < 3; rep++) {
                    gpu_run_stage(m, io, GPU_TOL, &r2);
                    printf("    again %d: verdict %d: %s\n", rep + 1, r2.verdict, r2.why);
                }
            }
        }
        return -1;
    }
}

/* ------------------------------------------------- linked chains */

static struct gpu3d *ffg;
static u32 ch_runs, ch_pass, ch_simdiff, ch_fail, ch_skip;

/* the linked chain on the simulator as the card runs it: HPOS from the
 * map's constants (w = 1), zero-wins, 1/256 filter weights (cf.
 * test_ff_nv50.c chain_try) */
static int sim_chain(const struct scene *sc, const struct sh_program *vp, const struct sh_program *fp, const u8 *map,
                     const struct sh_nv50_linkage *lk, const struct sh_interp_io *vin, float got[4], char *err, size_t errlen)
{
    static float ucb[4096][4], fcb[4096][4], acb[IR_MAX_AUX][4];
    struct nv50_sim *s = (struct nv50_sim *)calloc(1, sizeof *s), *f = (struct nv50_sim *)calloc(1, sizeof *f);
    u32 k, c, word = 0, attr, off, cnt, j;
    int r = -1;
    if (!s || !f) goto out;
    nv50_sim_init(s, NV50_SIM_VP);
    s->zero_wins = 1;
    s->gpr_limit = vp->nv50.gpr_count;
    for (attr = 0; attr < 16; attr++) {
        u32 en = (vp->nv50.vp_attr_en[attr / 8] >> ((attr % 8) * 4)) & 15u;
        for (c = 0; c < 4; c++) if (en & (1u << c)) {
            float v = 0.0f;
            for (k = 0; k < vp->nv50.ninput; k++) if (vp->nv50.in[k].hw == attr) v = vin->inputs[vp->nv50.in[k].ir_slot][c];
            memcpy(&s->attr[word++], &v, 4);
        }
    }
    sh_nv50_build_user_cb(vp, (const float (*)[4])VSC, FFVS_CONST_COUNT, ucb, vp->nv50.user_cb_vec4);
    s->cb[vp->nv50.cb_user] = &ucb[0][0];
    s->cb_bytes[vp->nv50.cb_user] = vp->nv50.user_cb_vec4 * 16;
    if (nv50_sim_exec(s, vp->code, vp->code_words)) { snprintf(err, errlen, "VP: %.200s", s->err); goto out; }
    nv50_sim_init(f, NV50_SIM_FP);
    f->zero_wins = 1;
    f->tex_weight_bits = 8;
    f->gpr_limit = fp->nv50.gpr_count;
    off = (lk->fp_interp >> 8) & 0xff;
    cnt = lk->fp_interp & 0xff;
    f->vary[0] = 1.0f;                          /* 1 / w, w = 1 from the map */
    for (j = 0; j < cnt; j++) {
        u32 e8 = map[off + j];
        float v;
        if (e8 == 0x40) v = 0.0f;
        else if (e8 == 0x41) v = 1.0f;
        else memcpy(&v, &s->out[e8], 4);
        f->vary[1 + j] = v;
    }
    sh_nv50_build_user_cb(fp, (const float (*)[4])PSC, FFPS_CONST_COUNT, fcb, fp->nv50.user_cb_vec4);
    f->cb[fp->nv50.cb_user] = &fcb[0][0];
    f->cb_bytes[fp->nv50.cb_user] = (fp->nv50.user_cb_vec4 ? fp->nv50.user_cb_vec4 : 1) * 16;
    sh_nv50_build_aux_cb(fp, (const float (*)[4])BUMPENV, acb, IR_MAX_AUX);
    f->cb[fp->nv50.cb_aux] = &acb[0][0];
    f->cb_bytes[fp->nv50.cb_aux] = IR_MAX_AUX * 16;
    for (k = 0; k < 8; k++) f->tex[k] = &sc->texture[k];
    if (nv50_sim_exec(f, fp->code, fp->code_words)) { snprintf(err, errlen, "FP: %.200s", f->err); goto out; }
    for (c = 0; c < 4; c++) memcpy(&got[c], &f->r[c], 4);
    r = 0;
out:
    free(s);
    free(f);
    return r;
}

static void card_chain(const char *what, const struct scene *sc, const struct progs *pr, const struct sh_interp_io *vin,
                       const float colour[4], float tol)
{
    static const float marker[4] = { -12345.0f, -12345.0f, -12345.0f, -12345.0f };
    static float ucb[4096][4], fcb[4096][4], acb[IR_MAX_AUX][4];
    struct sh_program vp, fp;
    struct sh_nv50_linkage lk;
    struct sh_diag d;
    struct gpu3d_vertex v;
    u8 map[68];
    float got[4], sim[4];
    char why[256], err[256];
    u32 k, c, nattr = 1, x, y, other = 0;
    int sim_ok;
    if (tol < GPU_TOL) tol = GPU_TOL;
    memset(&vp, 0, sizeof vp);
    memset(&fp, 0, sizeof fp);
    if (sh_nv50_compile(&pr->vs, &vp, &d) || sh_nv50_compile(&pr->ps, &fp, &d) || sh_nv50_link(&vp, &fp, &lk, &d)) {
        CHECK(0, "%s: card chain: compile / link: %s", what, d.msg);
        ch_fail++;
        goto out;
    }
    for (k = 0; k < 16; k++)
        if (fp.nv50.sampler_mask & (1u << k)) {
            if (k >= 8 || gpu3d_texture(ffg, k, &sc->texture[k], why, sizeof why)) {
                ch_skip++;
                goto out;
            }
        }
    for (k = 0; k < lk.result_map_words; k++) for (c = 0; c < 4; c++) map[4 * k + c] = (u8)(lk.result_map[k] >> (8 * c));
    map[0] = 0x41; map[1] = 0x41; map[2] = 0x40; map[3] = 0x41;          /* HPOS (1, 1, 0, 1) */
    for (k = 0; k < lk.result_map_words; k++)
        lk.result_map[k] = (u32)map[4 * k] | (u32)map[4 * k + 1] << 8 | (u32)map[4 * k + 2] << 16 | (u32)map[4 * k + 3] << 24;
    lk.semantic_ptsz = 0;
    /* the point sits at a fixed HPOS while its clip distances come from the
     * random scene: the card would clip it by them (35 of 1103 chains drew
     * nothing, hw-test 2026-11-08). This test is about the colour through
     * the linkage; the clip distances keep their map entries, unused. */
    lk.clip_enable = 0;
    sh_nv50_build_user_cb(&vp, (const float (*)[4])VSC, FFVS_CONST_COUNT, ucb, 4096);
    sh_nv50_build_user_cb(&fp, (const float (*)[4])PSC, FFPS_CONST_COUNT, fcb, 4096);
    memset(&v, 0, sizeof v);
    for (k = 0; k < vp.nv50.ninput; k++) {
        u32 hw = vp.nv50.in[k].hw;
        if (hw >= GPU3D_MAX_ATTR) continue;
        memcpy(v.a[hw], vin->inputs[vp.nv50.in[k].ir_slot], 16);
        if (hw + 1 > nattr) nattr = hw + 1;
    }
    gpu3d_targets(ffg, 1, 8, 8, NV_G80_SURFACE_FORMAT_RGBA32_FLOAT, 16, 0);
    gpu3d_clear(ffg, marker);
    if (gpu3d_programs(ffg, &vp, &fp, &lk)) { CHECK(0, "%s: card chain: upload", what); ch_fail++; goto out; }
    gpu3d_constants(ffg, 0, SH_NV50_CB_USER, (const float (*)[4])ucb, vp.nv50.user_cb_vec4 ? vp.nv50.user_cb_vec4 : 1);
    gpu3d_constants(ffg, 1, SH_NV50_CB_USER, (const float (*)[4])fcb, fp.nv50.user_cb_vec4 ? fp.nv50.user_cb_vec4 : 1);
    if (fp.nv50.aux_count) {
        sh_nv50_build_aux_cb(&fp, (const float (*)[4])BUMPENV, acb, IR_MAX_AUX);
        gpu3d_constants(ffg, 1, SH_NV50_CB_AUX, (const float (*)[4])acb, IR_MAX_AUX);
    }
    gpu3d_point_size(ffg, 2.0f);
    gpu3d_draw(ffg, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_POINTS, &v, 1, nattr);
    if (gpu3d_finish(ffg, 2000)) { CHECK(0, "%s: card chain: no fence", what); ch_fail++; goto out; }
    memcpy(got, gpu3d_pixel(ffg, 0, 0, 0), 16);
    for (y = 0; y < 2; y++)
        for (x = 0; x < 2; x++)
            if (memcmp(gpu3d_pixel(ffg, 0, x, y), got, 16)) other++;
    ch_runs++;
    sim_ok = !sim_chain(sc, &vp, &fp, map, &lk, vin, sim, err, sizeof err);
    if (!other && close4(got, colour, tol)) ch_pass++;
    else if (!other && sim_ok && close4(got, sim, GPU_TOL)) ch_simdiff++;
    else {
        ch_fail++;
        CHECK(0, "%s: card chain: colour " V4 ", per-stage " V4 ", simulator chain %s" V4 "%s", what, A4(got), A4(colour),
              sim_ok ? "" : err, A4(sim), other ? " (point pixels differ)" : "");
    }
out:
    sh_program_free(&vp);
    sh_program_free(&fp);
}

int gpu_ff(struct gpu3d *g)
{
    int r;
    gpu_stage_init(g);
    ffg = g;
    ff_vs_hook = ff_gpu_stage;
    ff_ps_hook = ff_gpu_stage;
    ff_chain_hook = card_chain;
    ff_random_n = 200;
    r = ff_run_all("ff-gpu");
    printf("  card: %u vertex and %u pixel program runs: %u match the interpreter, %u differ as the simulator "
           "predicts, %u fail, %u skipped; %u bit for bit as the simulator; %u with pixels that differ\n",
           (unsigned)f_runs[0], (unsigned)f_runs[1], (unsigned)f_pass, (unsigned)f_simdiff, (unsigned)f_fail,
           (unsigned)f_skip, (unsigned)f_exact, (unsigned)f_nonuni);
    printf("  card: %u linked VP -> FP chains: %u match the per-stage chain, %u the simulator's chain in the card's mode, "
           "%u fail, %u skipped\n", (unsigned)ch_runs, (unsigned)ch_pass, (unsigned)ch_simdiff, (unsigned)ch_fail,
           (unsigned)ch_skip);
    return r || f_fail || ch_fail ? 1 : 0;
}
