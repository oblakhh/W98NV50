/* SPDX-License-Identifier: MIT */
/*
 * bw_gpu.h - docs/history/plans/fsaa-compression-plan.md step C0: the bus
 * baseline on the card (`build/shader-gpu bw`). The clocks, then what the 2D
 * engine and the 3D engine move per second through the memory controller at
 * those clocks: 2D fills and copies (pitch-linear and block-linear), and
 * full-screen quads at 1x (linear and block-linear), 2x, 4x and 8x on
 * today's (uncompressed) kinds, without and with alpha blending. The
 * reference numbers for every later compression step.
 */
#ifndef NV50_BW_GPU_H
#define NV50_BW_GPU_H

#include "gpu3d.h"

/* 0 when every measurement ran (numbers are printed, nothing is judged) */
int gpu_bw(struct gpu3d *g, int argc, char **argv);

#endif
