/* SPDX-License-Identifier: MIT */
/*
 * scenes_frag14.c - the scenes of GL 1.4's blending, stencil wrap, window
 * position and multiple draws (docs/plans/gl14-plan.md WP1, section 5; GL
 * 1.4 4.1.7, 4.1.5, 2.12, 2.8, appendix G.2, G.3, G.6, G.9, G.10, G.14):
 * `blend14` (GL_EXT_blend_color, GL_EXT_blend_minmax, GL_EXT_blend_subtract,
 * GL_EXT_blend_func_separate, GL_NV_blend_square), `swrap`
 * (GL_EXT_stencil_wrap), `wpos` (GL_ARB_window_pos), `mdraw`
 * (GL_EXT_multi_draw_arrays).
 * Written against the GL API and judged against GL's rules (scenes_int.h);
 * a scene runs while version 14 is in force or its extension row is named
 * (gls_core, gls_has_ext) and prints "not offered" without a check
 * otherwise. The tables are empty until WP1 fills them.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_blend14[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_blend14(struct gls *e)
{
    (void)e;
}

const struct gls_scene gls_scenes_swrap[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_swrap(struct gls *e)
{
    (void)e;
}

const struct gls_scene gls_scenes_wpos[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_wpos(struct gls *e)
{
    (void)e;
}

const struct gls_scene gls_scenes_mdraw[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_mdraw(struct gls *e)
{
    (void)e;
}
