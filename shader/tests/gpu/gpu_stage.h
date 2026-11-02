/*
 * gpu_stage.h - one vertex or pixel program run on the card, as the
 * interpreter ran it (README.md S1..S4). Used by the fixture harness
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
    char why[512];
};

void gpu_stage_init(struct gpu3d *g);
/* m with the inputs, constants (fconst / nfconst), bump-env values and
 * textures of iio, compared with iio's outputs and discard. */
void gpu_run_stage(const struct sh_ir_module *m, const struct sh_interp_io *iio, float tol,
                   struct gpu_stage_result *r);

#endif
