/* SPDX-License-Identifier: MIT */
/*
 * scenes_point14.c - the scenes of GL 1.4's point parameters
 * (docs/plans/gl14-plan.md WP4, section 5; GL 1.4 3.3, appendix G.7):
 * `point14` (GL_ARB_point_parameters, GL_EXT_point_parameters).
 * Written against the GL API and judged against GL's rules (scenes_int.h);
 * a scene runs while version 14 is in force or its extension row is named
 * (gls_core, gls_has_ext) and prints "not offered" without a check
 * otherwise. The table is empty until WP4 fills it.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_point14[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_point14(struct gls *e)
{
    (void)e;
}
