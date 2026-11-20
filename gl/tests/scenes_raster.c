/* SPDX-License-Identifier: MIT */
/*
 * scenes_raster.c - the scenes of rasterisation (docs/plans/gl11-plan.md
 * 5, WP5): `stipple`, `logicop`, `edgeflag`, `wide`, `stencil/clear-mask`.
 * Written against the GL API and judged against scenes.c's model
 * (scenes_int.h); none yet.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_raster[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_raster(struct gls *e)
{
    (void)e;
}
