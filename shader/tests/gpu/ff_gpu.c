/*
 * ff_gpu.c - the fixed-function suite on the card (README.md S4): test_ff.c
 * (the Windows results recorded in Wine's d3d9 / ddraw tests, the
 * comparisons with the independent D3D reference, the random states) with
 * every vertex and pixel program run on the 3D engine (gpu_stage.c), as
 * test_ff_nv50.c runs them on the simulator. A run that matches the
 * interpreter hands the card's outputs downstream, so the reference and
 * Windows comparisons judge what the card produced. A difference the
 * simulator reproduces bit for bit is a documented hardware behaviour
 * that test_ff_nv50 already judged (it keeps the interpreter's values,
 * as test_ff_nv50 does); anything else fails. The linked VP -> FP chains
 * of test_ff_nv50 are not run on the card (each program is).
 */
#define FF_NO_MAIN
#include "test_ff.c"

#include "gpu_stage.h"
#include "ff_gpu.h"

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

int gpu_ff(struct gpu3d *g)
{
    int r;
    gpu_stage_init(g);
    ff_vs_hook = ff_gpu_stage;
    ff_ps_hook = ff_gpu_stage;
    ff_chain_hook = NULL;
    ff_random_n = 200;
    r = ff_run_all("ff-gpu");
    printf("  card: %u vertex and %u pixel program runs: %u match the interpreter, %u differ as the simulator "
           "predicts, %u fail, %u skipped; %u bit for bit as the simulator; %u with pixels that differ\n",
           (unsigned)f_runs[0], (unsigned)f_runs[1], (unsigned)f_pass, (unsigned)f_simdiff, (unsigned)f_fail,
           (unsigned)f_skip, (unsigned)f_exact, (unsigned)f_nonuni);
    return r || f_fail ? 1 : 0;
}
