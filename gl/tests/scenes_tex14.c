/* SPDX-License-Identifier: MIT */
/*
 * scenes_tex14.c - the scenes of GL 1.4's texture state
 * (docs/plans/gl14-plan.md WP2, section 5; GL 1.4 3.8.7, 3.8.8, 3.8.13,
 * appendix G.11-G.13): `tex14` (mirror: GL_ARB_texture_mirrored_repeat and
 * GL_IBM_texture_mirrored_repeat; crossbar: GL_ARB_texture_env_crossbar;
 * lodbias-object: version 14 only).
 * Written against the GL API and judged against GL's rules (scenes_int.h);
 * a scene runs while version 14 is in force or its extension row is named
 * (gls_core, gls_has_ext) and prints "not offered" without a check
 * otherwise. The table is empty until WP2 fills it.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_tex14[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_tex14(struct gls *e)
{
    (void)e;
}
