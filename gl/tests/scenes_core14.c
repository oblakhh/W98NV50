/* SPDX-License-Identifier: MIT */
/*
 * scenes_core14.c - the scenes of the rest of GL 1.4 and its version
 * (docs/plans/gl14-plan.md WP8, section 5; GL 1.4 6.2, appendix G):
 * `core14` (get-all at 1.4; version: the string's form, every 1.4 feature
 * usable with no extension name consulted). Every 1.4 glGet name is walked
 * by basic/get-all while its version or its row is in force (scenes_get.c,
 * gettab.h).
 * Written against the GL API and judged against GL's rules (scenes_int.h);
 * a scene runs while version 14 is in force or its extension row is named
 * (gls_core, gls_has_ext) and prints "not offered" without a check
 * otherwise. The table is empty until WP8 fills it.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_core14[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_core14(struct gls *e)
{
    (void)e;
}
