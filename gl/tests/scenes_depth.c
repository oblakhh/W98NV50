/* SPDX-License-Identifier: MIT */
/*
 * scenes_depth.c - the scenes of GL 1.4's depth textures and shadows
 * (docs/plans/gl14-plan.md WP7, section 5; GL 1.4 3.8.1, 3.8.2, 3.8.5,
 * 3.8.14, 6.1.4, appendix G.4): `depthtex` (GL_ARB_depth_texture), `shadow`
 * (GL_ARB_shadow; sgix: GL_SGIX_depth_texture and GL_SGIX_shadow, "not
 * offered" on gl-ref, whose Mesa has no SGIX names).
 * Written against the GL API and judged against GL's rules (scenes_int.h);
 * a scene runs while version 14 is in force or its extension row is named
 * (gls_core, gls_has_ext) and prints "not offered" without a check
 * otherwise. The tables are empty until WP7 fills them.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_depthtex[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_depthtex(struct gls *e)
{
    (void)e;
}

const struct gls_scene gls_scenes_shadow[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_shadow(struct gls *e)
{
    (void)e;
}
