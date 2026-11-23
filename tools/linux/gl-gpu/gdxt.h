/* SPDX-License-Identifier: MIT */
/* gdxt.h - gl-gpu gdxt: the S3TC storage probe (gdxt.c) */
#ifndef NV50_GDXT_H
#define NV50_GDXT_H

#include "nv50core/core.h"

/* runs the probe on an initialised core (no GL open); argv: fmt=<name>,
 * path=<name>, size=<index> narrow the chains, `tables` runs the decode
 * tables only, dump=<dir> writes their sampled texels. Adds to *checks
 * and *fails. */
int gdxt_run(struct nv50_core *c, int argc, char **argv, unsigned *checks, unsigned *fails);

#endif
