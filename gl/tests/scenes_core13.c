/* SPDX-License-Identifier: MIT */
/*
 * scenes_core13.c - the scenes of GL 1.3's entries without new hardware and
 * its version (docs/plans/gl13-plan.md WP6, WP8, section 5; GL 1.3 2.7,
 * 2.10.2, 3.8.1, 3.8.3, 4.1.3, 6.1.4, appendix G): `core13` (names,
 * transpose, multisample-state, compressed, cube-proxy; WP8: get-all at 1.3,
 * version). Written against the GL API and judged against GL's rules
 * (scenes_int.h); a scene asks gls_core for its version first and prints "not
 * offered" without a check when it is not in force. The table is empty until
 * WP6 and WP8 fill it.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_core13[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_core13(struct gls *e)
{
    (void)e;
}
