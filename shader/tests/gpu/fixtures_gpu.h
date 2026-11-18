/* SPDX-License-Identifier: MIT */
/* fixtures_gpu.h - the fixture harness on the card (fixtures_gpu.c) */
#ifndef NV50_FIXTURES_GPU_H
#define NV50_FIXTURES_GPU_H

#include "gpu3d.h"

int fixtures_main(int argc, char **argv);              /* test_fixtures.c's main, renamed */
int gpu_fixtures(struct gpu3d *g, int argc, char **argv);   /* argv[1]: optional name substring */

#endif
