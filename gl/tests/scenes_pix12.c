/* SPDX-License-Identifier: MIT */
/*
 * scenes_pix12.c - the scenes of the pixels of GL 1.2
 * (docs/plans/gl13-plan.md WP1, section 5; GL 1.2 3.6.4, 4.3.2, tables
 * 3.8-3.11 and 4.7): `packed` (the twelve packed types through every image
 * command: teximage, drawpix, read, getteximage, swap, pairing, list) and
 * `pixstore/images` (GL_UNPACK/PACK_SKIP_IMAGES and _IMAGE_HEIGHT, with WP3's
 * 3D scenes). Written against the GL API and judged against GL's rules
 * (scenes_int.h); a scene asks gls_core for its version first and prints "not
 * offered" without a check when it is not in force. The table is empty until
 * WP1 fills it.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_pix12[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_pix12(struct gls *e)
{
    (void)e;
}
