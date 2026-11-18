/* SPDX-License-Identifier: MIT */
/*
 * nv50_gpu.h - test_nv50's direct-IR and random programs on the card
 * (nv50_gpu.c). argv: [-v] [first count] (a random range, without the
 * direct-IR programs).
 */
#ifndef NV50_NV50_GPU_H
#define NV50_NV50_GPU_H

#include "gpu3d.h"

int gpu_nv50(struct gpu3d *g, int argc, char **argv);

#endif
