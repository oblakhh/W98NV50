/* SPDX-License-Identifier: MIT */
/*
 * fixtures_gpu.c - every shader fixture on the card (README.md `fixtures`):
 * the fixture harness (test_fixtures.c, which also runs the interpreter)
 * with a hook that runs the compiled program on the 3D engine
 * (gpu_stage.c) and compares it with the interpreter (same tolerance as
 * test_nv50_fixtures) and, bit for bit, with the ISA simulator in the
 * HAL's mode. A difference from the interpreter that the simulator
 * reproduces exactly is a hardware behaviour the simulator already models
 * (HWDIFF); anything else is a failure.
 */
#define FIXTURE_BACKEND_HOOK    gpu_fixture_check
#define FIXTURE_BACKEND_SUMMARY gpu_fixture_summary
#define main fixtures_main
int fixtures_main(int argc, char **argv);
#include "test_fixtures.c"
#undef main

#include "gpu_stage.h"
#include "fixtures_gpu.h"

#define GPU_TOL   (1.0f / 16384.0f)    /* test_nv50_fixtures.c NV50_TOL */

static u32 g_cases, g_pass, g_hwdiff, g_fail, g_skip, g_simexact, g_nonuniform;

static void report(const char *what, const struct tcase *t, const char *msg)
{
    printf("%s gpu %s:%d [%s]: %s\n", what, t->file, t->line, t->name, msg);
}

static void gpu_fixture_check(struct tcase *t, const struct sh_ir_module *m, const struct sh_interp_io *iio)
{
    struct gpu_stage_result r;
    gpu_run_stage(m, iio, t->tol > GPU_TOL ? t->tol : GPU_TOL, &r);
    g_cases++;
    if (r.verdict != GPU_SKIP && r.sim_exact) g_simexact++;
    if (r.nonuniform) {
        g_nonuniform++;
        report("NOTE", t, "covered pixels differ");
    }
    switch (r.verdict) {
    case GPU_PASS:
        g_pass++;
        if (!r.sim_exact && verbose) report("NOTE", t, "matches the interpreter but not the simulator bit for bit");
        break;
    case GPU_SIMDIFF: g_hwdiff++; report("HWDIFF", t, r.why); break;
    case GPU_SKIP: g_skip++; report("SKIP", t, r.why); break;
    default: g_fail++; report("FAIL", t, r.why); break;
    }
}

static void gpu_fixture_summary(void)
{
    printf("gpu: %u fixture programs: %u match the interpreter, %u differ as the simulator predicts (HWDIFF), "
           "%u fail, %u skipped; %u bit for bit as the simulator; %u with pixels that differ\n",
           (unsigned)g_cases, (unsigned)g_pass, (unsigned)g_hwdiff, (unsigned)g_fail, (unsigned)g_skip,
           (unsigned)g_simexact, (unsigned)g_nonuniform);
}

int gpu_fixtures(struct gpu3d *g, int argc, char **argv)
{
    char *args[3];
    gpu_stage_init(g);
    args[0] = argv[0];
    args[1] = argc > 1 ? argv[1] : NULL;
    args[2] = NULL;
    fixtures_main(argc > 1 ? 2 : 1, args);
    return g_fail || n_fail ? 1 : 0;
}
