/* SPDX-License-Identifier: MIT */
/*
 * scenes_get.c - the scenes of queries and the exceptions
 * (docs/plans/gl11-plan.md 5, WP9): `basic/get-all`, `index` (E1), `accum`
 * (E2). Written against the GL API and judged against scenes.c's model
 * (scenes_int.h); none yet.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_get[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_get(struct gls *e)
{
    (void)e;
}
