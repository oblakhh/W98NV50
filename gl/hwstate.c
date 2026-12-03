/* SPDX-License-Identifier: MIT */
/*
 * hwstate.c - GL state to the 3D class (docs/history/plans/opengl-plan.md
 * 4.5), each sequence checked against Mesa's nv50 driver (rule 5): the
 * rasterizer, zsa and blend CSOs of ref/mesa/src/gallium/drivers/nouveau/
 * nv50/nv50_state.c ("state.c:NNN" below), the viewport and scissor of
 * nv50_state_validate.c, and the GL state tracker's window-system
 * conventions of ref/mesa/src/mesa/state_tracker/st_atom_*.c. Comparison
 * functions, blend factors and stencil operations are GL's own numbers
 * (nouveau_gldefs.h; core/hw/nv50_3d.h's enums carry the same values).
 *
 * The y flip: gl/'s buffers are stored top-down like the screen, GL's
 * window origin is the lower left. As Mesa does for a window-system
 * framebuffer (st_atom_viewport.c: Y_0_TOP inverts scale[1] and puts
 * translate[1] at fb_height - translate[1]; st_atom_scissor.c flips the
 * scissor rows), the viewport maps GL's y up onto rows down. Mesa keeps
 * the front-face sense for such a framebuffer (st_atom_rasterizer.c flips
 * front_ccw only for Y_0_BOTTOM ones): the hardware's winding is the one
 * seen on the stored picture, which is what the screen shows, and a
 * triangle that is counter-clockwise in GL's window coordinates is
 * counter-clockwise there too. The card checks this (scenes basic/cull*,
 * U9, docs/hw/3d.md).
 */
#include "gl_int.h"
#include "msaa.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "nv50_classes.h"

#define S3D NV50_SUBCH_3D

static void m1(struct pb *p, u32 mthd, u32 v)
{
    pb_method1(p, S3D, mthd, v);
}

void gl_box_to_rows(const struct gl_drawable *dr, GLint x, GLint y, GLint w, GLint h,
                    u32 *x0, u32 *y0, u32 *x1, u32 *y1)
{
    s64 W = dr->d.width, H = dr->d.height;
    s64 a = x, b = (s64)x + w, top = H - ((s64)y + h), bot = H - y;
    if (a < 0) a = 0;
    if (b > W) b = W;
    if (top < 0) top = 0;
    if (bot > H) bot = H;
    if (b < a) b = a;
    if (bot < top) bot = top;
    *x0 = (u32)a;
    *x1 = (u32)b;
    *y0 = (u32)top;
    *y1 = (u32)bot;
}

/* GL's conventions over g3d_init's Direct3D ones (pushbuf/g3d.h): the
 * viewport transform on (screen.c:596-607), clip z in [-w, w]
 * (state.c:331 DEPTH_CLIP_NEGATIVE_Z = clip_halfz, false for GL), flat
 * shading from the last vertex (state.c:246 PROVOKING_VERTEX_LAST =
 * !flatshade_first, GL_LAST_VERTEX_CONVENTION), pixel centres at half
 * integers (state.c:338, half_pixel_center), x and y clipped at the
 * viewport's edges, which are pixel edges here (g3d.h G3D_CLIP_FRUSTUM,
 * Mesa's setting without NV50_SCISSORS_CLIPPING, state.c:327-331; the
 * Direct3D HAL, whose edges are pixel centres, takes G3D_CLIP_SCISSOR) so
 * GL's scissor is GL's alone and a point whose centre lies outside the
 * viewport is dropped (2.11) */
static void init(struct pb *p)
{
    pb_space(p, 20);
    m1(p, NV50_3D_VIEWPORT_TRANSFORM_EN, 1);
    m1(p, NV50_3D_VIEW_VOLUME_CLIP_CTRL, G3D_CLIP_FRUSTUM);
    m1(p, NV50_3D_DEPTH_CLIP_NEGATIVE_Z, 0);
    m1(p, NV50_3D_PROVOKING_VERTEX_LAST, 1);
    m1(p, NV50_3D_PIXEL_CENTER_INTEGER, 0);
    m1(p, NV50_3D_POINT_SPRITE_ENABLE, 0);
    m1(p, NV50_3D_LOGIC_OP_ENABLE, 0);
}

/* nv50_validate_viewport (state_validate.c:248) with GL's transform
 * (main/viewport.c _mesa_get_viewport_xform: scale (w/2, h/2, (f-n)/2),
 * translate (x + w/2, y + h/2, (n+f)/2)) and the window-system y flip;
 * DEPTH_RANGE as util_viewport_zmin_zmax for clip_halfz false */
static void viewport(struct pb *p, const struct gl_context *c)
{
    const struct gl_state *s = &c->st;
    GLfloat H = (GLfloat)c->dr->d.height, w = (GLfloat)s->vp_w, h = (GLfloat)s->vp_h;
    GLfloat n = s->depth_near, f = s->depth_far;
    pb_space(p, 12);
    pb_begin(p, S3D, NV50_3D_VIEWPORT_SCALE_X(0), 3);
    pb_push(p, gl_fui(w * 0.5f));
    pb_push(p, gl_fui(-h * 0.5f));
    pb_push(p, gl_fui((f - n) * 0.5f));
    pb_begin(p, S3D, NV50_3D_VIEWPORT_TRANSLATE_X(0), 3);
    pb_push(p, gl_fui((GLfloat)s->vp_x + w * 0.5f));
    pb_push(p, gl_fui(H - ((GLfloat)s->vp_y + h * 0.5f)));
    pb_push(p, gl_fui((n + f) * 0.5f));
    pb_begin(p, S3D, NV50_3D_DEPTH_RANGE_NEAR(0), 2);
    pb_push(p, gl_fui(n < f ? n : f));
    pb_push(p, gl_fui(n < f ? f : n));
}

/* GL's scissor box in drawable rows (st_atom_scissor.c), the whole
 * drawable when the test is off; SCISSOR_ENABLE(0) stays 1 (g3d_init) */
static void scissor(struct pb *p, const struct gl_context *c)
{
    const struct gl_state *s = &c->st;
    u32 x0, y0, x1, y1;
    if (gl_on(c, GLC_SCISSOR_TEST)) {
        gl_box_to_rows(c->dr, s->sc_x, s->sc_y, s->sc_w, s->sc_h, &x0, &y0, &x1, &y1);
    } else {
        x0 = y0 = 0;
        x1 = c->dr->d.width;
        y1 = c->dr->d.height;
    }
    pb_space(p, 3);
    pb_begin(p, S3D, NV50_3D_SCISSOR_HORIZ(0), 2);
    pb_push(p, x1 << 16 | x0);
    pb_push(p, y1 << 16 | y0);
}

/* the widths and sizes caps.c reports, and no more (2.13.2: clamped to the
 * range) */
static GLfloat clamp_limit(GLenum range, GLfloat v)
{
    const struct gl_limit *l = gl_caps_limit(range);
    if (!l) return 1.0f;
    return v < l->v[0] ? l->v[0] : v > l->v[1] ? l->v[1] : v;
}

/* Multisample rasterization on the targets: the tab's forced FSAA always
 * (below GL), a pixel format's samples while GL_MULTISAMPLE is on (GL 1.3
 * 3.2.1; Mesa's _mesa_is_multisample_enabled) */
static int ms_raster(const struct gl_context *c)
{
    const struct gl_drawable *dr = c->dr;
    return dr->ms > 1 && (!dr->app_ms || gl_on(c, GLC_MULTISAMPLE));
}

/* GL 1.3 4.1.3's multisample fragment operations take effect: a pixel
 * format's samples and GL_MULTISAMPLE on; never under forced FSAA (P4) */
static int ms_ops(const struct gl_context *c)
{
    return c->dr && c->dr->ms > 1 && c->dr->app_ms && gl_on(c, GLC_MULTISAMPLE);
}

u32 gl_ms_coverage_mask(u32 samples, GLfloat value, GLboolean invert)
{
    u32 all = samples >= 16 ? 0xffffu : (1u << samples) - 1u, k;
    if (!(value > 0.0f)) value = 0.0f;
    if (value > 1.0f) value = 1.0f;
    k = (u32)(value * (GLfloat)samples);    /* st_atom_msaa.c: nr_bits = (unsigned)(coverage * samples) */
    if (k > samples) k = samples;
    k = k >= 16 ? 0xffffu : (1u << k) - 1u;
    return (invert ? ~k : k) & all;
}

u32 gl_hw_sample_mask(const struct gl_context *c)
{
    if (!ms_ops(c) || !gl_on(c, GLC_SAMPLE_COVERAGE)) return 0xffffu;
    return gl_ms_coverage_mask(c->dr->ms, c->st.sample_coverage, c->st.sample_invert);
}

/* Transparency antialiasing (docs/history/plans/transparency-aa-plan.md 4.3;
 * core/msaa.h nv50_taa, the rule the Direct3D HAL takes too): while the
 * driver's switch is on (gl_os.taa), an alpha-tested draw of the
 * application's (not a meta quad) into a drawable rasterized by samples
 * (ms_raster: forced FSAA, or a pixel format's samples with
 * GL_MULTISAMPLE) with GL_GREATER or GL_GEQUAL, a reference in
 * 0.25..0.75, blending off or GL_ONE, GL_ZERO with GL_FUNC_ADD on both
 * colour and alpha, and none of GL 1.3 4.1.3's own operations, gets
 * alpha to coverage instead of the alpha test, the pixel program
 * sharpening the alpha first (gl_hw_taa_sharp; TaaVariant 2: the plain
 * alpha). zsa() takes the alpha test's enable from it and ms() the alpha to
 * coverage, so the two are written from one decision (gl_hw_emit adds
 * either group to the other while the switch is on). What GL reports
 * (glIsEnabled, glGet) stays the application's state. */
static int reads_src_alpha(GLenum f)
{
    return f == GL_SRC_ALPHA || f == GL_ONE_MINUS_SRC_ALPHA || f == GL_SRC_ALPHA_SATURATE;
}

/* blending that reads the source alpha (for the log's census) */
static int blend_reads_src_alpha(const struct gl_state *s)
{
    return reads_src_alpha(s->blend_src) || reads_src_alpha(s->blend_dst) || reads_src_alpha(s->blend_src_a) ||
           reads_src_alpha(s->blend_dst_a);
}

static void taa_in(const struct gl_context *c, struct nv50_taa_in *t)
{
    const struct gl_state *s = &c->st;
    GLfloat ref = s->alpha_ref < 0.0f ? 0.0f : s->alpha_ref > 1.0f ? 1.0f : s->alpha_ref;
    int blend = gl_on(c, GLC_BLEND);
    t->on = gl_scr.taa_on;
    t->variant = gl_scr.os.taa_variant;
    t->samples = c->dr ? c->dr->ms : 1u;
    t->ms_enable = c->dr ? (u32)ms_raster(c) : 0u;
    t->alpha_test = (u32)gl_on(c, GLC_ALPHA_TEST);
    t->func = s->alpha_func;
    t->ref16 = (u32)(ref * 65535.0f + 0.5f);
    t->blend_plain = !blend || (s->blend_eq == GL_FUNC_ADD && s->blend_src == GL_ONE && s->blend_dst == GL_ZERO &&
                                s->blend_src_a == GL_ONE && s->blend_dst_a == GL_ZERO);
    t->app_ms_ops = c->dr && ms_ops(c) &&
                    (gl_on(c, GLC_SAMPLE_ALPHA_TO_COVERAGE) || gl_on(c, GLC_SAMPLE_ALPHA_TO_ONE));
    t->driver_pass = c->meta;
}

u32 gl_hw_taa(const struct gl_context *c)
{
    struct nv50_taa_in t;
    taa_in(c, &t);
    return nv50_taa(&t);
}

u32 gl_hw_taa_sharp(const struct gl_context *c)
{
    struct nv50_taa_in t;
    if (!gl_scr.taa_on || !gl_on(c, GLC_ALPHA_TEST)) return 0;
    taa_in(c, &t);
    if (!(nv50_taa(&t) & NV50_TAA_SHARPEN)) return 0;
    return nv50_taa_sharp_width(t.variant) | nv50_taa_pass8(t.func, t.ref16) << 8;
}

/* TD10: each context logs its first decision and each new combination of
 * function, reference, blending and samples, at most 16 lines; with the
 * switch off one line */
static void taa_log(struct gl_context *c)
{
    struct nv50_taa_in t;
    u32 key, i, b, ref8;
    taa_in(c, &t);
    if (!t.alpha_test || t.driver_pass) return;
    ref8 = (t.ref16 * 255u + 32767u) / 65535u;
    b = t.blend_plain ? (gl_on(c, GLC_BLEND) ? 1u : 0u) : blend_reads_src_alpha(&c->st) ? 3u : 2u;
    key = t.on ? 1u | (t.func & 7u) << 1 | ref8 << 4 | b << 12 | t.samples << 14 | t.ms_enable << 18 |
                     (t.app_ms_ops ? 1u : 0u) << 19
               : 0x80000000u;
    for (i = 0; i < c->taa_nseen && c->taa_seen[i] != key; i++) ;
    if (i < c->taa_nseen || c->taa_nseen >= 16) return;
    c->taa_seen[c->taa_nseen++] = key;
    {
        static const char *const bn[4] = { "blend off", "blend ONE, ZERO", "blend on", "blend on, reading the source alpha" };
        gl_log("taa: alpha test %s %f, %s, %ux%s: %s", nv50_taa_func_name(t.func), (double)t.ref16 / 65535.0, bn[b],
               t.samples, t.ms_enable ? "" : " (multisampling off)", nv50_taa_why(&t));
    }
}

void gl_hw_taa_poll(struct gl_context *c)
{
    u32 on;
    if (!gl_scr.os.taa || gl_scr.taa_batch == gl_scr.batch) return;
    gl_scr.taa_batch = gl_scr.batch;
    on = gl_scr.os.taa(gl_scr.os.ctx) ? 1u : 0u;
    if (on == gl_scr.taa_on) return;
    gl_log("transparency antialiasing %s by the driver's settings (variant %x)", on ? "on" : "off", gl_scr.os.taa_variant);
    gl_scr.taa_on = on;
    c->dirty |= GL_D_ZSA | GL_D_MS;     /* the other contexts emit everything when they draw next (gl_validate) */
}

/* The GL_D_MS group (docs/history/plans/msaa-plan.md WP2): Mesa's
 * nv50_rasterizer_state_create MULTISAMPLE_ENABLE (state.c:259),
 * nv50_blend_state_create MULTISAMPLE_CTRL (state.c:196-201) and
 * nv50_validate_sample_mask (state_validate.c:412) with
 * st_atom_msaa.c's coverage:
 *   - MULTISAMPLE_ENABLE while the targets are rasterized by samples
 *     (ms_raster); 0 draws whole pixels by the centre rule, every sample
 *     of a pixel alike (docs/hw/3d.md "Multisampling");
 *   - MULTISAMPLE_CTRL's alpha to coverage and alpha to one while the
 *     multisample operations are in effect (ms_ops) and enabled, else 0
 *     (msprobe, card B, 2026-11-23: alpha to coverage covers nested
 *     masks dithered over 2x2 pixels, none at 0, all at 1, ANDed with
 *     MSAA_MASK; alpha to one writes alpha 1, and blending and the alpha
 *     test see 1: GL 1.3 4.1.3's order);
 *   - MSAA_MASK glSampleCoverage's mask (gl_hw_sample_mask), every sample
 *     otherwise (the mask applies also with MULTISAMPLE_ENABLE 0, so it
 *     is 0xffff whenever 4.1.3 makes no change);
 *   - POINT_RASTER_RULES D3D while rasterizing by samples (the samples
 *     inside the point's square, measured; GL 1.3 3.3.2 says a circle,
 *     which neither rule gives, POINT_SMOOTH_ENABLE or not: msprobe),
 *     OGL otherwise (Mesa's, the centre rule; with MULTISAMPLE_ENABLE 0
 *     whole pixels, GL's aligned squares);
 *   - MULTISAMPLE_CTRL's alpha to coverage also where transparency
 *     antialiasing takes the draw (gl_hw_taa) */
static void ms(struct pb *p, const struct gl_context *c)
{
    int on = ms_ops(c), r = ms_raster(c);
    u32 taa = gl_hw_taa(c) & NV50_TAA_A2C;
    g3d_ms_enable(p, (u32)r);
    g3d_ms_ctrl(p, (u32)((on && gl_on(c, GLC_SAMPLE_ALPHA_TO_COVERAGE)) || taa), (u32)(on && gl_on(c, GLC_SAMPLE_ALPHA_TO_ONE)));
    g3d_sample_mask(p, gl_hw_sample_mask(c));
    pb_space(p, 2);
    m1(p, NV50_3D_POINT_RASTER_RULES, r ? NV50_3D_POINT_RASTER_RULES_D3D : NV50_3D_POINT_RASTER_RULES_OGL);
}

/* nv50_rasterizer_state_create (state.c:225-345). The smoothing enables
 * (points, lines, polygons: wide/smooth-*, card B, 2026-11-21)
 * as Mesa's state tracker sends them (st_atom_rasterizer.c: no point,
 * line and polygon smoothing while multisampling is in effect, where GL
 * 1.3 3.3.2, 3.4.4 and 3.5.6 rasterize by samples whatever the smoothing
 * enables say; under the tab's forced FSAA, which the application does
 * not see, never). With GL_MULTISAMPLE off on a pixel format's samples
 * the smoothing is GL's single-sample one (MULTISAMPLE_ENABLE 0). The
 * line stipple as nv50_state.c:262 (LINE_STIPPLE = pattern << 8 | factor
 * - 1, the state tracker's factor - 1; off for an all-ones pattern, which
 * stipples nothing). */
static void raster(struct pb *p, const struct gl_context *c)
{
    const struct gl_state *s = &c->st;
    int ofs_p = gl_on(c, GLC_POLYGON_OFFSET_POINT), ofs_l = gl_on(c, GLC_POLYGON_OFFSET_LINE);
    int ofs_f = gl_on(c, GLC_POLYGON_OFFSET_FILL), ss = !ms_raster(c);
    int stip = gl_on(c, GLC_LINE_STIPPLE) && s->line_stipple != 0xffff;
    pb_space(p, 48);
    m1(p, NV50_3D_SHADE_MODEL, s->shade_model == GL_FLAT ? NV50_3D_SHADE_MODEL_FLAT : NV50_3D_SHADE_MODEL_SMOOTH);
    m1(p, NV50_3D_LINE_WIDTH, gl_fui(clamp_limit(GL_LINE_WIDTH_RANGE, s->line_width)));
    m1(p, NV50_3D_LINE_SMOOTH_ENABLE, ss && gl_on(c, GLC_LINE_SMOOTH));
    m1(p, NV50_3D_LINE_STIPPLE_ENABLE, stip);
    if (stip) m1(p, NV50_3D_LINE_STIPPLE, (u32)s->line_stipple << 8 | (u32)(s->line_repeat - 1));
    m1(p, NV50_3D_POINT_SIZE, gl_fui(gl_point_derived(c)));   /* GL 1.4 3.3: [min, max], then the range */
    m1(p, NV50_3D_POINT_SMOOTH_ENABLE, ss && gl_on(c, GLC_POINT_SMOOTH));
    m1(p, NV50_3D_POLYGON_STIPPLE_ENABLE, gl_on(c, GLC_POLYGON_STIPPLE));
    pb_begin(p, S3D, NV50_3D_POLYGON_MODE_FRONT, 3);
    pb_push(p, s->poly_front);           /* GL_POINT/LINE/FILL = NV50_3D_POLYGON_MODE_* */
    pb_push(p, s->poly_back);
    pb_push(p, ss && gl_on(c, GLC_POLYGON_SMOOTH));   /* POLYGON_SMOOTH_ENABLE: coverage into alpha */
    pb_begin(p, S3D, NV50_3D_CULL_FACE_ENABLE, 3);
    pb_push(p, gl_on(c, GLC_CULL_FACE));
    pb_push(p, s->front_face == GL_CW ? NV50_3D_FRONT_FACE_CW : NV50_3D_FRONT_FACE_CCW);
    pb_push(p, s->cull_mode);            /* GL_FRONT/BACK/FRONT_AND_BACK = NV50_3D_CULL_FACE_* */
    pb_begin(p, S3D, NV50_3D_POLYGON_OFFSET_POINT_ENABLE, 3);
    pb_push(p, ofs_p);
    pb_push(p, ofs_l);
    pb_push(p, ofs_f);
    if (ofs_p || ofs_l || ofs_f) {
        /* the units are GL's on a Z32_FLOAT buffer: Mesa's `units * 2`
         * measured twice the offset (docs/hw/3d.md "Polygon offset units
         * are GL's", 2026-11-13) */
        m1(p, NV50_3D_POLYGON_OFFSET_FACTOR, gl_fui(s->offset_factor));
        m1(p, NV50_3D_POLYGON_OFFSET_UNITS, gl_fui(s->offset_units));
        m1(p, NV50_3D_POLYGON_OFFSET_CLAMP, gl_fui(0.0f));
    }
}

/* nv50_validate_stipple (state_validate.c:173): the 32 rows, each word
 * byte-swapped (util_bswap32 of Mesa's pattern, whose bit 31 is a row's
 * leftmost pixel: the hardware takes the bytes in memory order, the
 * leftmost pixel in bit 7 of the lowest), and rows as the state tracker
 * sends them for a framebuffer stored top-down (st_atom_stipple.c
 * invert_stipple): hardware row i, which counts from the top of the
 * stored picture, is GL's row (height - 1 - i) mod 32, so that the pattern
 * stays anchored to GL's window origin at the lower left (3.5.2) */
static void stipple(struct pb *p, const struct gl_context *c)
{
    u32 h = c->dr->d.height, i;
    pb_space(p, 34);
    pb_begin(p, S3D, NV50_3D_POLYGON_STIPPLE_PATTERN(0), 32);
    for (i = 0; i < 32; i++) {
        u32 w = c->st.poly_stipple[(h + 31u * 32u - 1u - i) & 31u];
        pb_push(p, (w >> 24) | (w >> 8 & 0xff00u) | (w << 8 & 0xff0000u) | (w << 24));
    }
}

/* nv50_zsa_state_create (state.c:357-433), with GL's rules for buffers a
 * pixel format does not have (4.1.5, 4.1.6: no depth buffer, no depth
 * test; no stencil buffer, the stencil test passes and nothing is
 * written) and for the depth mask (4.1.6: no test, no write) */
static void zsa(struct pb *p, const struct gl_context *c)
{
    const struct gl_state *s = &c->st;
    int z = c->dr->d.depth_bits && gl_on(c, GLC_DEPTH_TEST);
    int st = c->dr->d.stencil_bits && gl_on(c, GLC_STENCIL_TEST);
    pb_space(p, 24);
    m1(p, NV50_3D_DEPTH_TEST_ENABLE, z);
    m1(p, NV50_3D_DEPTH_WRITE_ENABLE, z && s->depth_mask);
    m1(p, NV50_3D_DEPTH_TEST_FUNC, s->depth_func);
    if (st) {
        GLint ref = s->stencil_ref < 0 ? 0 : s->stencil_ref > 255 ? 255 : s->stencil_ref;   /* 4.1.4: clamped */
        pb_begin(p, S3D, NV50_3D_STENCIL_ENABLE, 8);
        pb_push(p, 1);
        pb_push(p, s->stencil_fail);     /* GL_KEEP... = NV50_3D_STENCIL_FRONT_OP_* */
        pb_push(p, s->stencil_zfail);
        pb_push(p, s->stencil_zpass);
        pb_push(p, s->stencil_func);
        pb_push(p, (u32)ref);            /* STENCIL_FRONT_FUNC_REF */
        pb_push(p, s->stencil_wmask & 0xff);   /* STENCIL_FRONT_MASK */
        pb_push(p, s->stencil_vmask & 0xff);   /* STENCIL_FRONT_FUNC_MASK */
    } else {
        m1(p, NV50_3D_STENCIL_ENABLE, 0);
    }
    m1(p, NV50_3D_STENCIL_TWO_SIDE_ENABLE, 0);
    m1(p, NV50_3D_ALPHA_TEST_ENABLE, (gl_hw_taa(c) & NV50_TAA_TEST) != 0);   /* the alpha test, or transparency
                                                                             * antialiasing's decision */
    pb_begin(p, S3D, NV50_3D_ALPHA_TEST_REF, 2);
    pb_push(p, gl_fui(s->alpha_ref));
    pb_push(p, s->alpha_func);
}

/* nv50_blend_state_create (state.c:91-200) for one target, with GL 1.4's
 * blending (4.1.7): one equation for colour and alpha (GL's numbers,
 * nvgl_blend_eqn: FUNC_ADD 0x8006, MIN, MAX, FUNC_SUBTRACT,
 * FUNC_REVERSE_SUBTRACT), the colour and the alpha factor pairs apart
 * (G80_BLEND_FACTOR = 0x4000 | GL's factor, nv50_blend_fac, also for the
 * constant ones and GL_SRC_ALPHA_SATURATE) into BLEND_EQUATION_RGB ..
 * BLEND_FUNC_DST_ALPHA (BLEND_SEPARATE_ALPHA 1 since g3d_init, as
 * nv50_screen.c sets it), and the constant colour into BLEND_COLOR(0..3)
 * (nv50_validate_blend_colour: the four floats). Under GL_MIN and GL_MAX
 * the factors play no part (4.1.7); the state tracker sends ONE, ONE
 * there (st_atom_blend.c "Min/max are special") and so does this, though
 * the card ignores them itself (docs/history/plans/gl14-plan.md H1: gl-gpu
 * blend14/minmax with the factors sent as given, ZERO/ZERO among them, 0
 * failures at 32 and 16 bpp, forced FSAA 4x, a format's 4x and 8x; card
 * B, 2026-11-25). The colour mask a nibble a channel. The logic operation
 * (state.c:177: LOGIC_OP_ENABLE, then GL's operation) takes blending's
 * place while GL_COLOR_LOGIC_OP is on (4.1.9) */
static void blend(struct pb *p, const struct gl_context *c)
{
    const struct gl_state *s = &c->st;
    int mm = s->blend_eq == GL_MIN || s->blend_eq == GL_MAX;
    u32 src = 0x4000u | (mm ? GL_ONE : s->blend_src), dst = 0x4000u | (mm ? GL_ONE : s->blend_dst);
    u32 src_a = 0x4000u | (mm ? GL_ONE : s->blend_src_a), dst_a = 0x4000u | (mm ? GL_ONE : s->blend_dst_a), mask = 0;
    int lop = gl_on(c, GLC_COLOR_LOGIC_OP);
    if (s->draw_buffer != GL_NONE) {
        mask = (s->color_mask[0] ? 0x0001u : 0) | (s->color_mask[1] ? 0x0010u : 0) |
               (s->color_mask[2] ? 0x0100u : 0) | (s->color_mask[3] ? 0x1000u : 0);
    }
    pb_space(p, 26);
    m1(p, NV50_3D_BLEND_ENABLE(0), gl_on(c, GLC_BLEND) && !lop);
    if (lop) {
        pb_begin(p, S3D, NV50_3D_LOGIC_OP_ENABLE, 2);
        pb_push(p, 1);
        pb_push(p, s->logic_op);         /* GL_CLEAR .. GL_SET = NV50_3D_LOGIC_OP_* */
    } else {
        m1(p, NV50_3D_LOGIC_OP_ENABLE, 0);
    }
    pb_begin(p, S3D, NV50_3D_BLEND_EQUATION_RGB, 5);
    pb_push(p, s->blend_eq);             /* GL_FUNC_ADD .. = NV50_3D_BLEND_EQUATION_RGB_* */
    pb_push(p, src);
    pb_push(p, dst);
    pb_push(p, s->blend_eq);             /* BLEND_EQUATION_ALPHA */
    pb_push(p, src_a);                   /* BLEND_FUNC_SRC_ALPHA */
    m1(p, NV50_3D_BLEND_FUNC_DST_ALPHA, dst_a);
    pb_begin(p, S3D, NV50_3D_BLEND_COLOR(0), 4);
    pb_push(p, gl_fui(s->blend_color[0]));
    pb_push(p, gl_fui(s->blend_color[1]));
    pb_push(p, gl_fui(s->blend_color[2]));
    pb_push(p, gl_fui(s->blend_color[3]));
    m1(p, NV50_3D_COLOR_MASK(0), mask);
}

void gl_hw_emit(struct gl_context *c, u32 dirty)
{
    struct pb *p = gl_scr.pb;
    if (!c) {
        init(p);
        return;
    }
    if (!c->dr) return;
    /* transparency antialiasing: the alpha test and MULTISAMPLE_CTRL from
     * one decision, whose inputs are in these groups */
    if (gl_scr.taa_on && (dirty & (GL_D_ZSA | GL_D_BLEND | GL_D_FB | GL_D_MS))) dirty |= GL_D_ZSA | GL_D_MS;
    if (dirty & (GL_D_ZSA | GL_D_MS)) taa_log(c);
    if (dirty & GL_D_VIEWPORT) viewport(p, c);
    if (dirty & GL_D_SCISSOR) scissor(p, c);
    if (dirty & GL_D_RAST) raster(p, c);
    if (dirty & GL_D_STIPPLE) stipple(p, c);
    if (dirty & GL_D_ZSA) zsa(p, c);
    if (dirty & GL_D_BLEND) blend(p, c);
    if (dirty & GL_D_MS) ms(p, c);
}
