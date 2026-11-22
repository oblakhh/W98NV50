/* SPDX-License-Identifier: MIT */
/* g3d3d.h - gl-gpu g3d3d: the 3D texture storage probe (g3d3d.c) */
#ifndef NV50_G3D3D_H
#define NV50_G3D3D_H

#include "nv50core/core.h"

/* runs the probe on an initialised core (no GL open); argv: fmt=<name>,
 * path=<name>, size=<index> narrow it, `deep` adds 256 x 256 x 256,
 * `srclayer` the read through SRC_LAYER. Adds to *checks and *fails. */
int g3d3d_run(struct nv50_core *c, int argc, char **argv, unsigned *checks, unsigned *fails);

#endif
