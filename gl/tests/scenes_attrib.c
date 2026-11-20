/* SPDX-License-Identifier: MIT */
/*
 * scenes_attrib.c - the scenes of attribute stacks
 * (docs/plans/gl11-plan.md 5, WP2): `attrib` (a scene a bit, all, depth,
 * client). Written against the GL API and judged against scenes.c's model
 * (scenes_int.h); none yet.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_attrib[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_attrib(struct gls *e)
{
    (void)e;
}
