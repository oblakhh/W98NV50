/* SPDX-License-Identifier: MIT */
/*
 * scenes_eval.c - the scenes of evaluators (docs/plans/gl11-plan.md 5,
 * WP6): `eval` (map1, map2, mesh1, mesh2, normals, texcoords, getmap,
 * order-max). Written against the GL API and judged against scenes.c's
 * model (scenes_int.h); none yet.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_eval[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_eval(struct gls *e)
{
    (void)e;
}
