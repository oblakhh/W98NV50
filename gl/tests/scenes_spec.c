/* SPDX-License-Identifier: MIT */
/*
 * scenes_spec.c - the scenes of the separate specular colour
 * (docs/plans/gl13-plan.md WP4, section 5; GL 1.2 2.13.1, 3.9): `spec`
 * (separate, single, two-side, fog, flat, color-material, state). Written
 * against the GL API and judged against GL's rules (scenes_int.h); a scene
 * asks gls_core for its version first and prints "not offered" without a
 * check when it is not in force. The table is empty until WP4 fills it.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_spec[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_spec(struct gls *e)
{
    (void)e;
}
