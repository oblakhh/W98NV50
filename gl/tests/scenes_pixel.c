/* SPDX-License-Identifier: MIT */
/*
 * scenes_pixel.c - the scenes of pixels (docs/plans/gl11-plan.md 5, WP3):
 * `pixstore`, `rpos`, `bitmap`, `drawpix`, `copypix`, `zsrect` (D2) and
 * the `read` additions. Written against the GL API and judged against
 * scenes.c's model (scenes_int.h); none yet.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_pixel[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_pixel(struct gls *e)
{
    (void)e;
}
