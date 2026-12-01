/* SPDX-License-Identifier: MIT */
/* msprobe.h - gl-gpu msprobe: the multisample probe (msprobe.c) */
#ifndef NV50_MSPROBE_H
#define NV50_MSPROBE_H

#include "nv50core/types.h"

/* runs the probe on the open GL (gl_drv_open done, GL_OPT_EXT_TEST):
 * argv narrows it to levels ("2", "4", "8") and parts ("a2c", "a2one",
 * "mask", "batch", "smooth", "points", "time", "taa", "taatime"); none:
 * every part but taatime at every level. *forced is gl-gpu's forced FSAA level (gl_os.fsaa's answer), set
 * for the time comparison. Adds to *checks and *fails. */
int msprobe_run(int argc, char **argv, unsigned *checks, unsigned *fails, u32 *forced);

#endif
