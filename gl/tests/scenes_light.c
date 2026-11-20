/* SPDX-License-Identifier: MIT */
/*
 * scenes_light.c - the scenes of the generators' two-sided lighting and
 * position w (docs/plans/gl11-plan.md 5, WP5b): `light/two-side`,
 * `light/two-side-material`, `xform/vertex-w`. Written against the GL API
 * and judged against scenes.c's model (scenes_int.h); none yet.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_light[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_light(struct gls *e)
{
    (void)e;
}
