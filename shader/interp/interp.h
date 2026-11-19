/* SPDX-License-Identifier: MIT */
/*
 * interp.h - CPU interpreter for the vec4 IR: the test oracle (docs/design.md
 * "Testing hook", implementation direction 14). Linux harness only; uses
 * libm. The semantics it implements are the IR contract in
 * shader/ir/design.md; where D3D leaves float behaviour implementation
 * defined (rcp(0), log(0), NaN, frc rounding, ...) design.md says what
 * this interpreter does.
 */
#ifndef NV50_SH_INTERP_H
#define NV50_SH_INTERP_H

#include "nv50core/types.h"
#include "ir/ir.h"

struct sh_diag;

enum sh_tex_filter { SH_FILTER_POINT = 0, SH_FILTER_LINEAR = 1 };
enum sh_tex_address { SH_ADDR_WRAP = 0, SH_ADDR_CLAMP = 1, SH_ADDR_MIRROR = 2, SH_ADDR_BORDER = 3 };

/*
 * A small float texture, single mip level. texels are RGBA floats, x
 * fastest, then y, then z (3D) or face (cube: +X, -X, +Y, -Y, +Z, -Z, each
 * width x height). For 2D and cube, depth is ignored.
 */
struct sh_texture {
    u32 target;                /* IR_TEX_2D, IR_TEX_CUBE or IR_TEX_3D (IR_TEX_1D = 2D of height 1) */
    u32 width, height, depth;
    const float *texels;
    u32 filter;                /* enum sh_tex_filter (min = mag, no mips) */
    u32 address[3];            /* enum sh_tex_address for u, v, w */
    float border[4];
    u32 weight_bits;           /* linear filter weights: 0 = exact (the D3D reference), n = rounded
                                * half up to 1/2^n (the G92 texture unit: 8, measured; sampler.c) */
};

struct sh_interp_io {
    /* inputs */
    float inputs[IR_MAX_IO][4];        /* by IR input slot */
    const float (*fconst)[4];          /* application float constants c# */
    u32 nfconst;
    s32 iconst[16][4];                 /* i# */
    u32 bconst[16];                    /* b# */
    const struct sh_texture *tex[IR_MAX_SAMPLERS];
    float bumpenv[IR_MAX_AUX][4];      /* IR_FILE_BUMPENV layout (bump-env, fog, clip planes) */
    u32 max_steps;                     /* 0 = default (1 << 22) */

    /* outputs (initialised by the caller; unwritten components keep their value) */
    float outputs[IR_MAX_IO][4];
    int discarded;                     /* KIL fired */
    u32 steps;                         /* instructions executed */
};

/* Zero everything; outputs (0,0,0,0). */
void sh_interp_io_init(struct sh_interp_io *io);

/* Execute the module once (one vertex or one pixel). Returns SH_OK or an
 * error (runaway loop, call depth, invalid module) with diag filled. */
int sh_interp_run(const struct sh_ir_module *m, struct sh_interp_io *io, struct sh_diag *diag);

/* The software sampler on its own. coord has 3 components (u, v, w or a
 * cube direction); out is RGBA. A NULL texture returns (0, 0, 0, 1). */
void sh_tex_sample(const struct sh_texture *t, const float coord[3], float out[4]);

/* Float comparison used by the tests: equal within abs/rel tolerance,
 * NaN == NaN, and +-inf equal to +-FLT_MAX of the same sign (README:
 * D3D's reference behaviour uses FLT_MAX where IEEE gives infinity). */
int sh_float_close(float a, float b, float tol);

#endif /* NV50_SH_INTERP_H */
