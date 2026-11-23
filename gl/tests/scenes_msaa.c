/* SPDX-License-Identifier: MIT */
/*
 * scenes_msaa.c - the scenes of the multisample pixel formats
 * (docs/plans/msaa-plan.md section 5; GL 1.3 3.2.1, 3.3-3.5's multisample
 * rasterization, 4.1.3, 4.2.3, 4.3, ARB_multisample): the group `msaa`,
 * walked after s3tc. Empty until the plan's WP2 fills it (buffers, enable,
 * toggle, coverage, coverage-invert, coverage-off, alpha-coverage,
 * alpha-one, alpha-off, smooth, points, lines, clear, read, copypix,
 * copytex, drawpix, attrib, list, wins).
 *
 * The scenes run on every drawable; the ones about sample buffers judge
 * by gls.app_ms (the drawable has them: gl-ref's multisample objects,
 * WP2's msaa configurations of gl-gpu and gltest's msaa windows) and
 * gls.ms with gls.pos (the samples a pixel and their positions), as the
 * per-sample models of scenes.c do (scenes_int.h).
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_msaa[] = {
    { NULL, NULL, NULL },
};

/* what the msaa scenes change beyond scenes.c's reset (nothing yet) */
void gls_reset_msaa(struct gls *e)
{
    (void)e;
}
