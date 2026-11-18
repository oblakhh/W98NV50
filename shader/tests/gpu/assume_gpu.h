/* SPDX-License-Identifier: MIT */
/*
 * assume_gpu.h - card micro-tests for the simulator's ASSUMPTIONs
 * (assume_gpu.c); which = exit, cbound, cube, zerowins or NULL for all.
 */
#ifndef NV50_ASSUME_GPU_H
#define NV50_ASSUME_GPU_H

#include "gpu3d.h"

int gpu_assume(struct gpu3d *g, const char *which);

#endif
