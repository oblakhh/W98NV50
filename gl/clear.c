/* SPDX-License-Identifier: MIT */
/*
 * clear.c - glClear (GL 1.1 4.2.3), moved from fb.c
 * (docs/plans/gl11-plan.md WP0); WP5: the stencil clear under the stencil
 * write mask.
 */
#include "gl_int.h"
#include "pb_nv50.h"
#include "hw/nv50_3d.h"
#include "nv50_classes.h"

#define S3D NV50_SUBCH_3D

/* nv50_clear with a scissor state (surface.c:457-562, pushbuf/g3d.c
 * g3d_clear) with the channels of the colour mask: CLEAR_BUFFERS takes R,
 * G, B and A separately. GL's clear obeys the scissor box and the write
 * masks, not the viewport (4.2.3); VIEWPORT_HORIZ(0), which bounds clears
 * (CLEAR_RECT_VIEWPORT), stays the whole drawable (g3d_targets). */
void gli_Clear(struct gl_context *c, GLbitfield mask)
{
    struct gl_drawable *dr;
    struct pb *p;
    const struct gl_state *s = &c->st;
    u32 x0, y0, x1, y1, mode = 0, i;
    GL_OUTSIDE(c);
    if (mask & ~(GLbitfield)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_ACCUM_BUFFER_BIT)) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (gl_scr.lost || !(dr = c->dr)) return;
    if (gl_scr.owner != c || gl_scr.fb != dr) {
        if (!gl_validate(c)) return;    /* binds the targets, emits the state */
    } else if (c->dirty & GL_D_SCISSOR) {
        gl_hw_emit(c, GL_D_SCISSOR);
        c->dirty &= ~GL_D_SCISSOR;
    }
    if (gl_on(c, GLC_SCISSOR_TEST)) {
        gl_box_to_rows(dr, s->sc_x, s->sc_y, s->sc_w, s->sc_h, &x0, &y0, &x1, &y1);
    } else {
        x0 = y0 = 0;
        x1 = dr->d.width;
        y1 = dr->d.height;
    }
    if (x1 <= x0 || y1 <= y0) return;
    if ((mask & GL_COLOR_BUFFER_BIT) && s->draw_buffer != GL_NONE) {
        if (s->color_mask[0]) mode |= NV50_3D_CLEAR_BUFFERS_R;
        if (s->color_mask[1]) mode |= NV50_3D_CLEAR_BUFFERS_G;
        if (s->color_mask[2]) mode |= NV50_3D_CLEAR_BUFFERS_B;
        if (s->color_mask[3]) mode |= NV50_3D_CLEAR_BUFFERS_A;
    }
    if ((mask & GL_DEPTH_BUFFER_BIT) && s->depth_mask && dr->d.depth_bits) mode |= NV50_3D_CLEAR_BUFFERS_Z;
    if ((mask & GL_STENCIL_BUFFER_BIT) && dr->d.stencil_bits && (s->stencil_wmask & 0xff))
        mode |= NV50_3D_CLEAR_BUFFERS_S;
    if (!mode) return;
    p = gl_scr.pb;
    pb_space(p, 24);
    pb_begin(p, S3D, NV50_3D_SCREEN_SCISSOR_HORIZ, 2);
    pb_push(p, x0 | (x1 - x0) << 16);
    pb_push(p, y0 | (y1 - y0) << 16);
    pb_method1(p, S3D, NV50_3D_RT_ARRAY_MODE, 512);
    if (mode & (NV50_3D_CLEAR_BUFFERS_R | NV50_3D_CLEAR_BUFFERS_G | NV50_3D_CLEAR_BUFFERS_B | NV50_3D_CLEAR_BUFFERS_A)) {
        pb_begin(p, S3D, NV50_3D_CLEAR_COLOR(0), 4);
        for (i = 0; i < 4; i++) pb_push(p, gl_fui(s->clear_color[i]));
    }
    if (mode & NV50_3D_CLEAR_BUFFERS_Z) pb_method1(p, S3D, NV50_3D_CLEAR_DEPTH, gl_fui(s->clear_depth));
    if (mode & NV50_3D_CLEAR_BUFFERS_S) {
        /* 4.2.3: the stencil write mask applies. CLEAR_BUFFERS writes the
         * stencil bits STENCIL_FRONT_MASK lets through, whether the test is
         * on or not (measured: docs/plans/gl11-plan.md M7); it is the value
         * hwstate.c zsa sends while the test is on, and nothing reads it
         * while the test is off */
        pb_method1(p, S3D, NV50_3D_STENCIL_FRONT_MASK, s->stencil_wmask & 0xff);
        pb_method1(p, S3D, NV50_3D_CLEAR_STENCIL, (u32)s->clear_stencil & 0xff);
    }
    pb_method1(p, S3D, NV50_3D_CLEAR_BUFFERS, mode);
    pb_method1(p, S3D, NV50_3D_RT_ARRAY_MODE, 0);
    dr->ms_dirty = 1;
    pb_begin(p, S3D, NV50_3D_SCREEN_SCISSOR_HORIZ, 2);
    pb_push(p, dr->d.width << 16);
    pb_push(p, dr->d.height << 16);
}
