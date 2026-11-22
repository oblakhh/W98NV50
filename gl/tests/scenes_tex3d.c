/* SPDX-License-Identifier: MIT */
/*
 * scenes_tex3d.c - the scenes of 3D textures (docs/plans/gl13-plan.md WP3,
 * section 5; GL 1.2 3.8.1, 3.8.2, 3.8.8-3.8.10, 6.1.3, 6.1.4): `tex3d`
 * (slices, linear-r, mipmap, wrap-r, subimage, copysub, getteximage,
 * texlevel, proxy, incomplete, enable-order, texgen-r, texmatrix, projected,
 * unit1, formats, border, attrib, list, errors, max-size, ext). Written
 * against the GL API and judged against GL's rules (scenes_int.h); a scene
 * asks gls_core for its version first and prints "not offered" without a
 * check when it is not in force. The table is empty until WP3 fills it.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_tex3d[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_tex3d(struct gls *e)
{
    (void)e;
}
