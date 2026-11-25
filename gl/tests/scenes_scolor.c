/* SPDX-License-Identifier: MIT */
/*
 * scenes_scolor.c - the scenes of GL 1.4's secondary colour and fog
 * coordinate (docs/plans/gl14-plan.md WP5, section 5; GL 1.4 2.7, 2.8,
 * 2.12, 3.9, 3.10, appendix G.5, G.8): `scolor` (GL_EXT_secondary_color),
 * `fogcoord` (GL_EXT_fog_coord).
 * Written against the GL API and judged against GL's rules (scenes_int.h);
 * a scene runs while version 14 is in force or its extension row is named
 * (gls_core, gls_has_ext) and prints "not offered" without a check
 * otherwise. The tables are empty until WP5 fills them.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_scolor[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_scolor(struct gls *e)
{
    (void)e;
}

const struct gls_scene gls_scenes_fogcoord[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_fogcoord(struct gls *e)
{
    (void)e;
}
