/* SPDX-License-Identifier: MIT */
/*
 * scenes_genmip.c - the scenes of GL 1.4's automatic mipmap generation
 * (docs/plans/gl14-plan.md WP6, section 5; GL 1.4 3.8.8, 5.6, appendix
 * G.1): `genmip` (GL_SGIS_generate_mipmap).
 * Written against the GL API and judged against GL's rules (scenes_int.h);
 * a scene runs while version 14 is in force or its extension row is named
 * (gls_core, gls_has_ext) and prints "not offered" without a check
 * otherwise. The table is empty until WP6 fills it.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_genmip[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_genmip(struct gls *e)
{
    (void)e;
}
