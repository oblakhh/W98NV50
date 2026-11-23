/* SPDX-License-Identifier: MIT */
/*
 * clear.c - glClear (GL 1.1 4.2.3), moved from fb.c
 * (docs/history/plans/gl11-plan.md WP0); WP5: the stencil clear under a partial
 * stencil write mask, drawn as a quad because CLEAR_BUFFERS writes every
 * stencil bit whatever STENCIL_FRONT_MASK and STENCIL_ENABLE say
 * (stencil/clear-mask, card B, 2026-11-21: 0xa5 cleared over 0x5a under
 * mask 0x0f read back 0xa5 at every pixel, 1x and forced 2x/4x/8x). Mesa's
 * state tracker does the same (st_cb_clear.c: a masked stencil is cleared
 * with a quad).
 */
#include "gl_int.h"
#include "pb_nv50.h"
#include "hw/nv50_3d.h"
#include "nv50_classes.h"

#define S3D NV50_SUBCH_3D

/* The stencil buffer inside the scissor box (GL's) set to the clear value
 * under the write mask: a quad over the drawable through meta.c (window
 * coordinates; culling, polygon modes, stipple, smoothing, clip planes
 * off) with the stencil test GL_ALWAYS, reference the clear value,
 * GL_REPLACE, the program's write mask and scissor, no colour, no depth
 * test, no alpha test, blending, logic operation, fog or texture, and no
 * alpha to coverage or sample coverage (the quad covers every sample of
 * every pixel, rasterized by samples or not: 4.2.3); then every state as
 * it was (gl_meta_end). The gl_meta block is large (struct gl_state): it
 * is allocated */
static void stencil_quad(struct gl_context *c)
{
    static const GLubyte col[4] = { 0, 0, 0, 0 };
    struct gl_meta *m = (struct gl_meta *)gl_alloc(sizeof *m);
    struct gl_state *s = &c->st;
    u32 u;
    if (!m) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    gl_meta_begin(c, m, 0, NULL, 0.0f, 0.0f);
    s->color_mask[0] = s->color_mask[1] = s->color_mask[2] = s->color_mask[3] = GL_FALSE;
    s->en &= ~((1ull << GLC_DEPTH_TEST) | (1ull << GLC_ALPHA_TEST) | (1ull << GLC_BLEND) | (1ull << GLC_FOG) |
               (1ull << GLC_COLOR_LOGIC_OP) | (1ull << GLC_SAMPLE_ALPHA_TO_COVERAGE) | (1ull << GLC_SAMPLE_COVERAGE));
    s->en |= 1ull << GLC_STENCIL_TEST;
    for (u = 0; u < GL_TEX_UNITS; u++) s->unit_en[u] &= ~GLC_UNIT_CAPS;
    s->stencil_func = GL_ALWAYS;
    s->stencil_ref = s->clear_stencil & 0xff;  /* 4.2.3: masked to the buffer's 8 bits */
    s->stencil_vmask = ~0u;
    s->stencil_fail = s->stencil_zfail = s->stencil_zpass = GL_REPLACE;
    c->dirty |= GL_D_ZSA | GL_D_BLEND | GL_D_PROG | GL_D_PSCONST | GL_D_TEX;
    gl_meta_rect(c, m, 0.0f, 0.0f, (GLfloat)c->dr->d.width, (GLfloat)c->dr->d.height, col);
    gl_meta_end(c, m);
    gl_free(m);
}

/* nv50_clear with a scissor state (surface.c:457-562, pushbuf/g3d.c
 * g3d_clear) with the channels of the colour mask: CLEAR_BUFFERS takes R,
 * G, B and A separately. GL's clear obeys the scissor box and the write
 * masks, not the viewport (4.2.3); VIEWPORT_HORIZ(0), which bounds clears
 * (CLEAR_RECT_VIEWPORT), stays the whole drawable (g3d_targets). On a
 * pixel format's sample buffers the clear reaches every sample (GL 1.3
 * 4.2.3: only the pixel ownership and scissor tests, dithering and the
 * write masks apply; "Clearing the Multisample Buffer"): the sample mask
 * glSampleCoverage makes (hwstate.c, gl_hw_sample_mask) is every sample
 * around the clear, as the Direct3D HAL clears its targets
 * (docs/history/plans/msaa-plan.md WP2). */
void gli_Clear(struct gl_context *c, GLbitfield mask)
{
    struct gl_drawable *dr;
    struct pb *p;
    const struct gl_state *s = &c->st;
    u32 x0, y0, x1, y1, mode = 0, i;
    int squad = 0;
    u32 smask;
    GL_OUTSIDE(c);
    if (mask & ~(GLbitfield)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_ACCUM_BUFFER_BIT)) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    /* selection and feedback render no fragments (5.2, 5.3): a clear
     * there changes no buffer, as in Mesa (clear.c: only in GL_RENDER) */
    if (c->render_mode != GL_RENDER) return;
    if (gl_scr.lost || !(dr = c->dr)) return;
    if (gl_scr.owner != c || gl_scr.fb != dr) {
        if (!gl_validate(c)) return;    /* binds the targets, emits the state */
    } else if (c->dirty & (GL_D_SCISSOR | GL_D_MS)) {
        gl_hw_emit(c, c->dirty & (GL_D_SCISSOR | GL_D_MS));   /* the sample mask as it is now (below) */
        c->dirty &= ~(GL_D_SCISSOR | GL_D_MS);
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
    if ((mask & GL_STENCIL_BUFFER_BIT) && dr->d.stencil_bits && (s->stencil_wmask & 0xff)) {
        if ((s->stencil_wmask & 0xff) == 0xff) mode |= NV50_3D_CLEAR_BUFFERS_S;
        else squad = 1;                 /* 4.2.3: the write mask applies (the quad) */
    }
    if (squad) stencil_quad(c);
    if (!mode) return;
    p = gl_scr.pb;
    smask = gl_hw_sample_mask(c);
    if (smask != 0xffffu) g3d_sample_mask(p, 0xffffu);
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
    if (mode & NV50_3D_CLEAR_BUFFERS_S) pb_method1(p, S3D, NV50_3D_CLEAR_STENCIL, (u32)s->clear_stencil & 0xff);
    pb_method1(p, S3D, NV50_3D_CLEAR_BUFFERS, mode);
    pb_method1(p, S3D, NV50_3D_RT_ARRAY_MODE, 0);
    dr->ms_dirty = 1;
    pb_begin(p, S3D, NV50_3D_SCREEN_SCISSOR_HORIZ, 2);
    pb_push(p, dr->d.width << 16);
    pb_push(p, dr->d.height << 16);
    if (smask != 0xffffu) g3d_sample_mask(p, smask);
}
