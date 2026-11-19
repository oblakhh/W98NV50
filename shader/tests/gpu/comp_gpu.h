/* SPDX-License-Identifier: MIT */
/*
 * comp_gpu.h - docs/history/plans/fsaa-compression-plan.md step C2: compressed
 * multisampled colour targets on the card (`build/shader-gpu comp`).
 * Renders the same scene into an uncompressed and a compressed target of
 * kind 0x78 (4x) / 0x79 (8x) and reads both back only through the GPU
 * (2D copy and M2MF into linear buffers, the 2D resolve), with
 * COMP_ENABLE 1 and 0; shows through an uncompressed alias whether blocks
 * really are stored compressed; the 2D engine writing into a compressed
 * target; tag exhaustion and its fallback; stale tags after a free.
 */
#ifndef NV50_COMP_GPU_H
#define NV50_COMP_GPU_H

#include "gpu3d.h"

/* argv: any of 4, 8 (levels, default both) and render, write2d, exhaust,
 * stale (checks, default all, in that order), zeta (C4: compressed Z, only
 * when named; with single / double and z32 / z32s8, default all). 0 when
 * every check passed. */
int gpu_comp(struct gpu3d *g, int argc, char **argv);

#endif
