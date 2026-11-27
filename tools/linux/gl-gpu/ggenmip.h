/* SPDX-License-Identifier: MIT */
/* ggenmip.h - gl-gpu ggenmip: the 2D engine's 2:1 bilinear reduction probe (ggenmip.c) */
#ifndef NV50_GGENMIP_H
#define NV50_GGENMIP_H

#include "nv50core/core.h"

/* runs the probe on an initialised core (no GL open); argv: fmt=<name>
 * (rgba8, rgbx8, r8, rg8, r32f, bgra8), mode=<name> (corner, center),
 * `time` (the timing part only). Adds to *checks and *fails. */
int ggenmip_run(struct nv50_core *c, int argc, char **argv, unsigned *checks, unsigned *fails);

#endif
