/* SPDX-License-Identifier: MIT */
/*
 * scenes_tex13.c - the scenes of GL 1.3's texture features with hardware
 * (docs/plans/gl13-plan.md WP7, section 5; GL 1.3 3.8.4, 3.8.12): `tex13`
 * (dot3-rgb, dot3-rgba, dot3-scale, dot3-unit1, dot3-errors, border-2d,
 * border-3d, border-1d, border-clampspec). Written against the GL API and
 * judged against GL's rules (scenes_int.h); a scene asks gls_core for its
 * version first and prints "not offered" without a check when it is not in
 * force. The table is empty until WP7 fills it.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_tex13[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_tex13(struct gls *e)
{
    (void)e;
}
