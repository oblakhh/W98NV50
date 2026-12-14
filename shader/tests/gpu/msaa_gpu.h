/* SPDX-License-Identifier: MIT */
/*
 * msaa_gpu.h - docs/history/plans/fsaa-plan.md step F1: multisampled rendering
 * and the 2D engine's resolve on the card (`build/shader-gpu msaa [2|4|8]`).
 * Every formula of core/msaa.h against the hardware: the sample pattern
 * (inferred from edge cuts and compared with the table), the clear, the
 * Z elements, MULTISAMPLE_ENABLE off, the bilinear resolve's phase and
 * error at 32 and 16 bpp, 8x in two passes, the replication upload; and
 * alpha to coverage where no API reaches it (docs/history/plans/transparency-aa-plan.md
 * TQ5, TQ6; TQ11's COVERAGE_LUT with `lut`). Arguments: a level (2, 4,
 * 8), `a2c` (the alpha-to-coverage part alone), `lut`.
 */
#ifndef NV50_MSAA_GPU_H
#define NV50_MSAA_GPU_H

#include "gpu3d.h"

/* 0 when every check passed; prints one line per finding for docs/history/hardware-2026-12-13.md */
int gpu_msaa(struct gpu3d *g, int argc, char **argv);

#endif
