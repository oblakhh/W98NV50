/* SPDX-License-Identifier: MIT */
/*
 * zconv_gpu.h - the 16-bit Z buffer lock's conversion on the card
 * (`build/shader-gpu zconv`, hal32/d3d/shadow.c zeta_resolve): a
 * Z32_FLOAT depth (kind 0x40, block-linear) sampled as a texture by the
 * HAL's internal program (shader.h SH_INT_ZCONV16_FP) into a 16-bit
 * target, compared bit for bit with hal32/d3d/zconv.h's CPU conversion
 * over every whole step, every rounding edge and its neighbours, the
 * specials and random bit patterns; and the time of each way the result
 * can reach system memory.
 */
#ifndef NV50_ZCONV_GPU_H
#define NV50_ZCONV_GPU_H

#include "gpu3d.h"

/* 0 when every check passed (the timings are printed, not judged) */
int gpu_zconv(struct gpu3d *g, int argc, char **argv);

#endif
