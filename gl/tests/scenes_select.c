/* SPDX-License-Identifier: MIT */
/*
 * scenes_select.c - the scenes of selection and feedback
 * (docs/plans/gl11-plan.md 5, WP7): `select`, `feedback`. Written against
 * the GL API and judged against scenes.c's model (scenes_int.h); none yet.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_select[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_select(struct gls *e)
{
    (void)e;
}
