/* SPDX-License-Identifier: MIT */
/*
 * scenes_core12.c - the scenes of the rest of GL 1.2 and its version
 * (docs/plans/gl13-plan.md WP5, section 5; GL 1.2 2.8, table 6.28, appendix F
 * of 1.2.1): `core12` (get-all at 1.2, range-max, ranges, version). Written
 * against the GL API and judged against GL's rules (scenes_int.h); a scene
 * asks gls_core for its version first and prints "not offered" without a
 * check when it is not in force. The table is empty until WP5 fills it.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_core12[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_core12(struct gls *e)
{
    (void)e;
}
