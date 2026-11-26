/* SPDX-License-Identifier: MIT */
/* gdepth.h - gl-gpu gdepth: the depth texture and shadow compare probe (gdepth.c) */
#ifndef NV50_GDEPTH_H
#define NV50_GDEPTH_H

#include "nv50core/core.h"

/* runs the probe on an initialised core (no GL open); argv: part=<name>
 * runs one part (coords, nearest, swizzle, funcs, linear, border, clamp,
 * off, 1d, storage, copy). Adds to *checks and *fails. */
int gdepth_run(struct nv50_core *c, int argc, char **argv, unsigned *checks, unsigned *fails);

#endif
