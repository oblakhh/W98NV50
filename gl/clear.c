/* SPDX-License-Identifier: MIT */
/*
 * clear.c - glClear (GL 1.1 4.2.3), moved from fb.c
 * (docs/plans/gl11-plan.md WP0); WP5: the stencil clear under a partial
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
 * under the write mask: a quad over the drawable with the stencil test
 * GL_ALWAYS, reference the clear value, GL_REPLACE, the program's write
 * mask, no colour or depth written and nothing that changes coverage
 * (culling, polygon modes, stipple, smoothing, clip planes) or kills
 * fragments (alpha test); then every state as it was. The window-coordinate
 * setup of WP3's meta.c done here until that file is in (gl_meta_rect). */
static void stencil_quad(struct gl_context *c)
{
    struct gl_state *keep = (struct gl_state *)gl_alloc(sizeof *keep);
    struct gl_mat mv, proj;
    struct gl_mat *pm = &c->proj[c->proj_n - 1], *mm = &c->mv[c->mv_n - 1];
    GLfloat w = (GLfloat)c->dr->d.width, h = (GLfloat)c->dr->d.height;
    u32 u;
    if (!keep) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    *keep = c->st;
    mv = *mm;
    proj = *pm;
    gl_mat_identity(mm);
    gl_mat_identity(pm);
    pm->m[0] = 2.0f / w;
    pm->m[5] = 2.0f / h;
    pm->m[12] = -1.0f;
    pm->m[13] = -1.0f;
    c->st.en &= (1ull << GLC_SCISSOR_TEST) | (1ull << GLC_DITHER);
    c->st.en |= 1ull << GLC_STENCIL_TEST;
    for (u = 0; u < GL_TEX_UNITS; u++) c->st.unit_en[u] = 0;
    c->st.eval_en = 0;
    c->st.vp_x = c->st.vp_y = 0;
    c->st.vp_w = (GLint)w;
    c->st.vp_h = (GLint)h;
    c->st.depth_near = 0.0f;
    c->st.depth_far = 1.0f;
    c->st.poly_front = c->st.poly_back = GL_FILL;
    c->st.color_mask[0] = c->st.color_mask[1] = c->st.color_mask[2] = c->st.color_mask[3] = GL_FALSE;
    c->st.stencil_func = GL_ALWAYS;
    c->st.stencil_ref = c->st.clear_stencil & 0xff;     /* 4.2.3: masked to the buffer's 8 bits */
    c->st.stencil_vmask = ~0u;
    c->st.stencil_fail = c->st.stencil_zfail = c->st.stencil_zpass = GL_REPLACE;
    c->dirty = GL_D_ALL;
    gli_Begin(c, GL_QUADS);
    gli_Vertex2f(c, 0.0f, 0.0f);
    gli_Vertex2f(c, w, 0.0f);
    gli_Vertex2f(c, w, h);
    gli_Vertex2f(c, 0.0f, h);
    gli_End(c);
    c->st = *keep;
    *mm = mv;
    *pm = proj;
    c->dirty = GL_D_ALL;
    gl_free(keep);
}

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
    int squad = 0;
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
    if ((mask & GL_STENCIL_BUFFER_BIT) && dr->d.stencil_bits && (s->stencil_wmask & 0xff)) {
        if ((s->stencil_wmask & 0xff) == 0xff) mode |= NV50_3D_CLEAR_BUFFERS_S;
        else squad = c->render_mode == GL_RENDER;  /* 4.2.3: the write mask applies (the quad) */
    }
    if (squad) stencil_quad(c);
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
    if (mode & NV50_3D_CLEAR_BUFFERS_S) pb_method1(p, S3D, NV50_3D_CLEAR_STENCIL, (u32)s->clear_stencil & 0xff);
    pb_method1(p, S3D, NV50_3D_CLEAR_BUFFERS, mode);
    pb_method1(p, S3D, NV50_3D_RT_ARRAY_MODE, 0);
    dr->ms_dirty = 1;
    pb_begin(p, S3D, NV50_3D_SCREEN_SCISSOR_HORIZ, 2);
    pb_push(p, dr->d.width << 16);
    pb_push(p, dr->d.height << 16);
}
