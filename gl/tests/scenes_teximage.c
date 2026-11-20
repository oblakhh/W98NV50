/* SPDX-License-Identifier: MIT */
/*
 * scenes_teximage.c - the scenes of texture images
 * (docs/plans/gl11-plan.md 5, WP4): `tex1d`, `copytex`, `getteximage`,
 * `texlevel`, `proxy`, `texborder` (E4), `texindex`. Written against the
 * GL API and judged against scenes.c's model (scenes_int.h); none yet.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_teximage[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_teximage(struct gls *e)
{
    (void)e;
}
