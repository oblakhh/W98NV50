/* SPDX-License-Identifier: MIT */
/*
 * scenes_list.c - the scenes of display lists (docs/plans/gl11-plan.md 5,
 * WP1): `lists` (compile, compile-execute, nested, nesting, calllists,
 * state, texture, arrays, redefine, delete, in-begin, errors; share is
 * gltest's). Written against the GL API and judged against scenes.c's
 * model (scenes_int.h); none yet.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_list[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_list(struct gls *e)
{
    (void)e;
}
