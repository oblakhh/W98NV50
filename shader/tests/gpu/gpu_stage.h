/* SPDX-License-Identifier: MIT */
/*
 * gpu_stage.h - one vertex or pixel program run on the card, as the
 * interpreter ran it (README.md "Commands"). Used by the fixture harness
 * (fixtures_gpu.c) and the fixed-function suite (ff_gpu.c).
 */
#ifndef NV50_GPU_STAGE_H
#define NV50_GPU_STAGE_H

#include "gpu3d.h"

enum gpu_verdict {
    GPU_PASS = 0,       /* the card's outputs match the interpreter's within tol */
    GPU_SIMDIFF,        /* they differ, and the simulator (HAL mode) gives the card's bits exactly */
    GPU_FAIL,           /* they differ otherwise, or the run failed */
    GPU_SKIP            /* the runner cannot run it (why says what) */
};

struct gpu_stage_result {
    int verdict;
    int sim_exact;                      /* card == simulator bit for bit (outputs and discard) */
    int nonuniform;                     /* covered pixels of one draw differ */
    int discarded;                      /* pixel programs: discard fired on the card */
    float out[IR_MAX_IO][4];            /* the card's outputs by IR output slot (compared components) */
    u8 got[IR_MAX_IO];                  /* components present in out[] */
    float sim_out[IR_MAX_IO][4];        /* the simulator's outputs, when sim_ran */
    int sim_ran;                        /* the simulator ran the program to its end */
    char sim_err[256];                  /* else why not */
    char why[512];
};

/* Micro-tests (assume_gpu.c): patch edits the compiled program under test
 * (code may be reallocated with malloc) before the card and the simulator
 * run it; pre_constants runs before a pixel program's user constants are
 * bound, so data it binds there stays beyond the smaller bound;
 * gpu_stage_zero_wins sets MUL_ZERO_WINS on the card and in the simulator
 * (default on, as the HAL runs). */
extern void (*gpu_stage_patch)(struct sh_program *p);
extern void (*gpu_stage_pre_constants)(struct gpu3d *g);
void gpu_stage_zero_wins(int on);

void gpu_stage_init(struct gpu3d *g);
/* m with the inputs, constants (fconst / nfconst), bump-env values and
 * textures of iio, compared with iio's outputs and discard. */
void gpu_run_stage(const struct sh_ir_module *m, const struct sh_interp_io *iio, float tol,
                   struct gpu_stage_result *r);

#endif
