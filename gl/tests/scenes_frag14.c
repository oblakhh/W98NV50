/* SPDX-License-Identifier: MIT */
/*
 * scenes_frag14.c - the scenes of GL 1.4's blending, stencil wrap, window
 * position and multiple draws (docs/history/plans/gl14-plan.md WP1, section 5; GL
 * 1.4 4.1.7, 4.1.5, 2.12, 2.8, appendix G.2, G.3, G.6, G.9, G.10, G.14):
 * `blend14` (GL_EXT_blend_color, GL_EXT_blend_minmax, GL_EXT_blend_subtract,
 * GL_EXT_blend_func_separate, GL_NV_blend_square), `swrap`
 * (GL_EXT_stencil_wrap), `wpos` (GL_ARB_window_pos), `mdraw`
 * (GL_EXT_multi_draw_arrays).
 * Written against the GL API and judged against GL's rules (scenes_int.h).
 * A scene runs while its feature is given: the core entry while version 14
 * is in force, else the extension's (gls_bind_ext gives it while the row is
 * reported, or pending under GL_OPT_EXT_TEST in gl-gpu and test_gl_scenes);
 * the features without an entry (the squaring factors, the wrapping
 * operations, the equations of either equation row) are probed by a call.
 * Refused while the name is in GL_EXTENSIONS or 1.4 is in force: a FAIL;
 * refused otherwise: "not offered" and no check.
 *
 * - blend14/color: the four constant factors as source and destination
 *   with ZERO and ONE and in pairs, for two constant colours (the second
 *   given out of [0, 1]: clamped, 4.1.7).
 * - blend14/minmax: GL_MIN and GL_MAX under six factor pairs: the
 *   factors play no part (4.1.7; the plan's H1).
 * - blend14/subtract, revsubtract: Cs S - Cd D and Cd D - Cs S under
 *   several pairs, clamped at 0.
 * - blend14/separate: colour and alpha pairs apart, GL_SRC_ALPHA_SATURATE
 *   as the alpha source (factor 1).
 * - blend14/square: GL_SRC_COLOR and its complement as a source,
 *   GL_DST_COLOR and its complement as a destination (G.2).
 * - blend14/state, attrib, list, errors: the six names' initial values and
 *   what the commands leave (GL_BLEND_SRC, _DST the colour pair, glBlendFunc
 *   both pairs), GL_COLOR_BUFFER_BIT, the commands compiled, the refusals.
 * - swrap/incr, decr: GL_INCR_WRAP across 255 and GL_DECR_WRAP across 0,
 *   in passes over a stencil that starts near the end, each value shown by
 *   its own colour; swrap/masks: the wrap of the whole value under write
 *   masks; swrap/volume: a volume counted in two passes (front faces
 *   GL_INCR_WRAP, back faces GL_DECR_WRAP) over a stencil cleared to 255,
 *   so that both wrap; swrap/state: the operations read back, compiled,
 *   pushed and popped.
 * - wpos/xyz: the 16 forms (window x, y; z by the depth range, clamped; the
 *   2-forms z 0), valid after an invalid position, the matrices ignored,
 *   bitmaps at their depth against a drawn depth; wpos/colors: the current
 *   colour clamped, lighting ignored; wpos/texcoords: the current
 *   coordinates of both units, no generation, no texture matrix (a
 *   textured bitmap); wpos/distance: fog of a bitmap from the raster
 *   distance (0 under GL_FRAGMENT_DEPTH; the fog coordinate where its
 *   source is given); wpos/bitmap: a position off the window stays valid
 *   (no clipping), the moves; wpos/drawpixels; wpos/select: hits at the
 *   window z, feedback's bitmap token; wpos/list.
 * - mdraw/arrays, elements (each type): separate strips and quads, no
 *   primitive joined to the next; zero-counts; locked
 *   (GL_EXT_compiled_vertex_array); list (compiled as the draws, the arrays
 *   read at compile time); errors.
 *
 * No C runtime (gltest links none): the loops are the scene's own.
 */
#include "scenes_int.h"

static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

static double absd(double v) { return v < 0 ? -v : v; }
static double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* `have`: the feature is given; refused while 1.4 or `row` is in force: a
 * FAIL, else "not offered" */
static int offered(struct gls *e, int have, const char *row, const char *what)
{
    if (have) return 1;
    if (e->core >= 14 || gls_has_ext(e, row)) {
        gls_say(e, 0, what, "refused while %s is in force", e->core >= 14 ? "GL 1.4" : row);
        return 0;
    }
    gls_note(e, "not offered: %s", row);
    return 0;
}

/* ------------------------------------------------------------ blend14 */

/* the entries: the core names at 1.4, else the extensions' */
static gl_pfn_BlendColor b_color(const struct gls *e)
{
    return e->gl.BlendColor ? e->gl.BlendColor : e->gl.BlendColorEXT;
}

static gl_pfn_BlendEquation b_eq(const struct gls *e)
{
    return e->gl.BlendEquation ? e->gl.BlendEquation : e->gl.BlendEquationEXT;
}

static gl_pfn_BlendFuncSeparate b_sep(const struct gls *e)
{
    return e->gl.BlendFuncSeparate ? e->gl.BlendFuncSeparate : e->gl.BlendFuncSeparateEXT;
}

/* is equation `mode` taken (GL_MIN for the minmax row, GL_FUNC_SUBTRACT for
 * the subtract row); the equation back to GL_FUNC_ADD */
static int eq_taken(struct gls *e, GLenum mode)
{
    gl_pfn_BlendEquation f = b_eq(e);
    GLenum r;
    if (!f) return 0;
    err(e);
    f(mode);
    r = err(e);
    f(GL_FUNC_ADD);
    err(e);
    return r == GL_NO_ERROR;
}

static int square_taken(struct gls *e)
{
    GLenum r;
    err(e);
    e->gl.BlendFunc(GL_SRC_COLOR, GL_DST_COLOR);
    r = err(e);
    e->gl.BlendFunc(GL_ONE, GL_ZERO);
    return r == GL_NO_ERROR;
}

/* a factor of table 4.1 for channel k (3: the alpha column) */
static double bfac(GLenum f, const double *s, const double *d, const double *cc, int k)
{
    switch (f) {
    case GL_ZERO: return 0;
    case GL_ONE: return 1;
    case GL_SRC_COLOR: return s[k];
    case GL_ONE_MINUS_SRC_COLOR: return 1 - s[k];
    case GL_DST_COLOR: return d[k];
    case GL_ONE_MINUS_DST_COLOR: return 1 - d[k];
    case GL_SRC_ALPHA: return s[3];
    case GL_ONE_MINUS_SRC_ALPHA: return 1 - s[3];
    case GL_DST_ALPHA: return d[3];
    case GL_ONE_MINUS_DST_ALPHA: return 1 - d[3];
    case GL_CONSTANT_COLOR: return cc[k];
    case GL_ONE_MINUS_CONSTANT_COLOR: return 1 - cc[k];
    case GL_CONSTANT_ALPHA: return cc[3];
    case GL_ONE_MINUS_CONSTANT_ALPHA: return 1 - cc[3];
    case GL_SRC_ALPHA_SATURATE: return k == 3 ? 1 : (s[3] < 1 - d[3] ? s[3] : 1 - d[3]);
    }
    return 1;
}

/* one cell: the equation (0: leave it), the colour pair, the alpha pair
 * (sa 0: glBlendFunc's, both pairs) */
struct bcell { GLenum eq, sr, dr, sa, da; };

/* the destination and the source of every cell (the palette: exact at 5
 * and 6 bits; alphas 96 and 64) */
static const int b_dst[4] = { 128, 64, 255, 96 };
static const int b_src[4] = { 255, 96, 32, 64 };

/* cells of 6 x 6 pixels, 9 a row, from (1, 1) on the destination b_dst,
 * each blended with b_src under its state and the constant colour cc
 * (as GL keeps it); the model: 4.1.7's equations on the stored
 * destination (no alpha bits: 1), clamped */
static void b_cells(struct gls *e, const struct bcell *cs, unsigned n, const double *cc)
{
    const struct gls_gl *g = &e->gl;
    gl_pfn_BlendEquation eq = b_eq(e);
    gl_pfn_BlendFuncSeparate sep = b_sep(e);
    unsigned i;
    int k;
    for (i = 0; i < n; i++) {
        const struct bcell *q = &cs[i];
        GLenum mode = q->eq ? q->eq : GL_FUNC_ADD;
        int x0 = 1 + (int)(i % 9) * 7, y0 = 1 + (int)(i / 9) * 7, x, y;
        double s[4], d[4], r[4];
        if (x0 + 6 > e->w || y0 + 6 > e->h) continue;
        if (q->eq && eq) eq(q->eq);
        if (q->sa && sep) sep(q->sr, q->dr, q->sa, q->da);
        else g->BlendFunc(q->sr, q->dr);
        g->Color4ub((GLubyte)b_src[0], (GLubyte)b_src[1], (GLubyte)b_src[2], (GLubyte)b_src[3]);
        g->Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)(x0 + 6), (GLfloat)(y0 + 6));
        if (q->eq && eq) eq(GL_FUNC_ADD);
        for (k = 0; k < 4; k++) {
            int b = gls_bits_of(e, k);
            d[k] = b ? gls_qdraw(b_dst[k] / 255.0, b) / 255.0 : 1.0;
            s[k] = b_src[k] / 255.0;
        }
        for (k = 0; k < 4; k++) {
            GLenum fs = k < 3 || !q->sa ? q->sr : q->sa, fd = k < 3 || !q->sa ? q->dr : q->da;
            double S = bfac(fs, s, d, cc, k), D = bfac(fd, s, d, cc, k);
            switch (mode) {
            case GL_FUNC_SUBTRACT: r[k] = s[k] * S - d[k] * D; break;
            case GL_FUNC_REVERSE_SUBTRACT: r[k] = d[k] * D - s[k] * S; break;
            case GL_MIN: r[k] = s[k] < d[k] ? s[k] : d[k]; break;
            case GL_MAX: r[k] = s[k] > d[k] ? s[k] : d[k]; break;
            default: r[k] = s[k] * S + d[k] * D; break;
            }
            r[k] = clamp01(r[k]);
        }
        for (y = y0; y < y0 + 6; y++)
            for (x = x0; x < x0 + 6; x++) gls_m_set(e, x, y, r, 2);
    }
}

static void b_begin(struct gls *e)
{
    gls_clear_to(e, b_dst[0], b_dst[1], b_dst[2], b_dst[3]);
    e->gl.Enable(GL_BLEND);
    e->gl.ShadeModel(GL_FLAT);
}

static void b_end(struct gls *e, const char *what)
{
    e->gl.Disable(GL_BLEND);
    e->gl.BlendFunc(GL_ONE, GL_ZERO);
    gls_expect_error(e, GL_NO_ERROR, "the blend commands");
    gls_check(e, what);
}

static void s_b_color(struct gls *e)
{
    static const GLenum cf[4] = { GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR, GL_CONSTANT_ALPHA,
                                  GL_ONE_MINUS_CONSTANT_ALPHA };
    static const struct bcell pairs[6] = {
        { 0, GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR, 0, 0 },
        { 0, GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA, 0, 0 },
        { 0, GL_SRC_ALPHA, GL_CONSTANT_COLOR, 0, 0 },
        { 0, GL_ONE_MINUS_CONSTANT_ALPHA, GL_SRC_ALPHA, 0, 0 },
        { 0, GL_DST_ALPHA, GL_ONE_MINUS_CONSTANT_COLOR, 0, 0 },
        { 0, GL_CONSTANT_ALPHA, GL_CONSTANT_ALPHA, 0, 0 } };
    struct bcell cs[22];
    unsigned n = 0, i, pass;
    gl_pfn_BlendColor bc = b_color(e);
    if (!offered(e, bc != NULL, "GL_EXT_blend_color", "glBlendColor")) return;
    for (i = 0; i < 4; i++) {
        cs[n].eq = 0; cs[n].sr = cf[i]; cs[n].dr = GL_ZERO; cs[n].sa = cs[n].da = 0; n++;
        cs[n].eq = 0; cs[n].sr = cf[i]; cs[n].dr = GL_ONE; cs[n].sa = cs[n].da = 0; n++;
        cs[n].eq = 0; cs[n].sr = GL_ZERO; cs[n].dr = cf[i]; cs[n].sa = cs[n].da = 0; n++;
        cs[n].eq = 0; cs[n].sr = GL_ONE; cs[n].dr = cf[i]; cs[n].sa = cs[n].da = 0; n++;
    }
    for (i = 0; i < 6; i++) cs[n++] = pairs[i];
    for (pass = 0; pass < 2; pass++) {
        /* (64, 128, 192, 96) / 255; then (1.5, -0.5, 32 / 255, 2) kept as (1, 0, 32 / 255, 1) */
        double cc[4];
        if (pass == 0) {
            cc[0] = 64 / 255.0; cc[1] = 128 / 255.0; cc[2] = 192 / 255.0; cc[3] = 96 / 255.0;
            bc((GLfloat)cc[0], (GLfloat)cc[1], (GLfloat)cc[2], (GLfloat)cc[3]);
        } else {
            cc[0] = 1; cc[1] = 0; cc[2] = 32 / 255.0; cc[3] = 1;
            bc(1.5f, -0.5f, (GLfloat)(32 / 255.0), 2.0f);
        }
        b_begin(e);
        b_cells(e, cs, n, cc);
        b_end(e, pass == 0 ? "each constant factor on both sides, in pairs" :
                             "each constant factor, a constant colour given outside [0, 1]");
    }
    bc(0.0f, 0.0f, 0.0f, 0.0f);
}

/* six factor pairs, with the constant colour where it is given */
static unsigned mm_pairs(struct gls *e, GLenum mode, struct bcell *cs)
{
    static const GLenum p[7][2] = { { GL_ONE, GL_ONE }, { GL_ZERO, GL_ZERO }, { GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA },
                                    { GL_ZERO, GL_ONE }, { GL_ONE, GL_ZERO }, { GL_DST_ALPHA, GL_SRC_ALPHA },
                                    { GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_ALPHA } };
    unsigned i, n = b_color(e) ? 7 : 6;
    for (i = 0; i < n; i++) {
        cs[i].eq = mode;
        cs[i].sr = p[i][0];
        cs[i].dr = p[i][1];
        cs[i].sa = cs[i].da = 0;
    }
    return n;
}

static const double cc_mm[4] = { 32 / 255.0, 160 / 255.0, 96 / 255.0, 192 / 255.0 };

static void b_set_cc(struct gls *e, const double *cc)
{
    gl_pfn_BlendColor bc = b_color(e);
    if (bc) bc((GLfloat)cc[0], (GLfloat)cc[1], (GLfloat)cc[2], (GLfloat)cc[3]);
}

static void s_b_minmax(struct gls *e)
{
    struct bcell cs[14];
    unsigned n;
    if (!offered(e, eq_taken(e, GL_MIN) && eq_taken(e, GL_MAX), "GL_EXT_blend_minmax", "glBlendEquation(GL_MIN, GL_MAX)"))
        return;
    b_set_cc(e, cc_mm);
    b_begin(e);
    n = mm_pairs(e, GL_MIN, cs);
    n += mm_pairs(e, GL_MAX, cs + n);
    /* rows of 7: MIN's, then MAX's */
    b_cells(e, cs, n, cc_mm);
    b_end(e, "GL_MIN and GL_MAX under every factor pair: the factors play no part");
}

static void sub_cells(struct gls *e, GLenum mode, const char *what)
{
    static const GLenum p[8][2] = { { GL_ONE, GL_ONE }, { GL_ONE, GL_ONE_MINUS_SRC_ALPHA }, { GL_SRC_ALPHA, GL_DST_ALPHA },
                                    { GL_ONE, GL_ZERO }, { GL_ZERO, GL_ONE }, { GL_ONE_MINUS_DST_ALPHA, GL_SRC_ALPHA },
                                    { GL_DST_COLOR, GL_ONE }, { GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_COLOR } };
    struct bcell cs[8];
    unsigned i, n = b_color(e) ? 8 : 7;
    if (!offered(e, eq_taken(e, GL_FUNC_SUBTRACT) && eq_taken(e, GL_FUNC_REVERSE_SUBTRACT), "GL_EXT_blend_subtract",
                 "glBlendEquation(GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT)"))
        return;
    for (i = 0; i < n; i++) {
        cs[i].eq = mode;
        cs[i].sr = p[i][0];
        cs[i].dr = p[i][1];
        cs[i].sa = cs[i].da = 0;
    }
    b_set_cc(e, cc_mm);
    b_begin(e);
    b_cells(e, cs, n, cc_mm);
    b_end(e, what);
}

static void s_b_subtract(struct gls *e)
{
    sub_cells(e, GL_FUNC_SUBTRACT, "Cs S - Cd D under eight pairs, clamped at 0");
}

static void s_b_revsubtract(struct gls *e)
{
    sub_cells(e, GL_FUNC_REVERSE_SUBTRACT, "Cd D - Cs S under eight pairs, clamped at 0");
}

static void s_b_separate(struct gls *e)
{
    static const struct bcell cs[10] = {
        { 0, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO },
        { 0, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE },
        { 0, GL_ONE, GL_ONE, GL_ZERO, GL_ZERO },
        { 0, GL_ZERO, GL_ONE, GL_ONE, GL_ONE },
        { 0, GL_DST_ALPHA, GL_ZERO, GL_ONE_MINUS_DST_ALPHA, GL_SRC_ALPHA },
        { 0, GL_SRC_ALPHA_SATURATE, GL_ONE, GL_SRC_ALPHA_SATURATE, GL_ZERO },
        { 0, GL_SRC_ALPHA_SATURATE, GL_ZERO, GL_SRC_ALPHA_SATURATE, GL_ONE },
        { 0, GL_ONE, GL_ZERO, GL_ZERO, GL_ONE },
        { 0, GL_ZERO, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA },
        { 0, GL_ONE_MINUS_DST_ALPHA, GL_ONE, GL_ONE, GL_ONE_MINUS_SRC_ALPHA } };
    if (!offered(e, b_sep(e) != NULL, "GL_EXT_blend_func_separate", "glBlendFuncSeparate")) return;
    b_begin(e);
    b_cells(e, cs, 10, cc_mm);
    b_end(e, "colour and alpha pairs apart, GL_SRC_ALPHA_SATURATE as the alpha source");
}

static void s_b_square(struct gls *e)
{
    static const struct bcell cs[10] = {
        { 0, GL_SRC_COLOR, GL_ZERO, 0, 0 },
        { 0, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, 0, 0 },
        { 0, GL_ZERO, GL_DST_COLOR, 0, 0 },
        { 0, GL_ZERO, GL_ONE_MINUS_DST_COLOR, 0, 0 },
        { 0, GL_SRC_COLOR, GL_DST_COLOR, 0, 0 },
        { 0, GL_SRC_COLOR, GL_ONE, 0, 0 },
        { 0, GL_ONE, GL_DST_COLOR, 0, 0 },
        { 0, GL_ONE_MINUS_SRC_COLOR, GL_ONE_MINUS_DST_COLOR, 0, 0 },
        { 0, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, 0, 0 },
        { 0, GL_DST_COLOR, GL_DST_COLOR, 0, 0 } };
    if (!offered(e, square_taken(e), "GL_NV_blend_square", "glBlendFunc(GL_SRC_COLOR, GL_DST_COLOR)")) return;
    b_begin(e);
    b_cells(e, cs, 10, cc_mm);
    b_end(e, "the colour factors on their own side");
}

/* GL_BLEND_* read back: the names given by what is offered */
static int b_query(struct gls *e, const GLenum *names, const GLint *want, unsigned n, const char *what)
{
    GLint v;
    unsigned i, bad = 0;
    for (i = 0; i < n; i++) {
        v = -1;
        e->gl.GetIntegerv(names[i], &v);
        if (v != want[i]) {
            if (!bad) gls_say(e, 0, what, "0x%x is 0x%x, wanted 0x%x", names[i], v, want[i]);
            bad++;
        }
    }
    if (err(e) != GL_NO_ERROR && !bad) {
        gls_say(e, 0, what, "an error");
        bad++;
    }
    if (!bad) gls_say(e, 1, what, "%u names", n);
    return !bad;
}

static const GLenum b_names[6] = { GL_BLEND_SRC, GL_BLEND_DST, GL_BLEND_SRC_RGB, GL_BLEND_DST_RGB, GL_BLEND_SRC_ALPHA,
                                   GL_BLEND_DST_ALPHA };

/* the factor names that are given: the GL 1.1 pair, the four of the
 * separate functions */
static unsigned b_fnames(struct gls *e)
{
    return b_sep(e) ? 6u : 2u;
}

static void s_b_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    gl_pfn_BlendColor bc = b_color(e);
    gl_pfn_BlendEquation eq = b_eq(e);
    gl_pfn_BlendFuncSeparate sep = b_sep(e);
    GLint want[6];
    GLfloat f[4];
    if (!offered(e, bc || eq || sep, "GL_EXT_blend_color", "the GL 1.4 blend entries")) return;
    err(e);
    want[0] = want[2] = want[4] = GL_ONE;
    want[1] = want[3] = want[5] = GL_ZERO;
    b_query(e, b_names, want, b_fnames(e), "the factors' initial values");
    if (bc) {
        f[0] = f[1] = f[2] = f[3] = -1;
        g->GetFloatv(GL_BLEND_COLOR, f);
        gls_say(e, err(e) == GL_NO_ERROR && f[0] == 0 && f[1] == 0 && f[2] == 0 && f[3] == 0, "GL_BLEND_COLOR",
                "initially %d/1000 %d/1000 %d/1000 %d/1000", (int)(f[0] * 1000), (int)(f[1] * 1000),
                (int)(f[2] * 1000), (int)(f[3] * 1000));
        bc(-0.5f, 0.25f, 0.75f, 3.0f);
        g->GetFloatv(GL_BLEND_COLOR, f);
        gls_say(e, err(e) == GL_NO_ERROR && f[0] == 0 && f[1] == 0.25f && f[2] == 0.75f && f[3] == 1, "glBlendColor",
                "(-0.5, 0.25, 0.75, 3) kept as %d/1000 %d/1000 %d/1000 %d/1000", (int)(f[0] * 1000),
                (int)(f[1] * 1000), (int)(f[2] * 1000), (int)(f[3] * 1000));
        bc(0.0f, 0.0f, 0.0f, 0.0f);
    }
    if (eq) {
        static const GLenum modes[5] = { GL_MIN, GL_MAX, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_FUNC_ADD };
        GLint v = -1;
        unsigned k, bad = 0, n = 0;
        g->GetIntegerv(GL_BLEND_EQUATION, &v);
        gls_say(e, err(e) == GL_NO_ERROR && v == GL_FUNC_ADD, "GL_BLEND_EQUATION", "initially 0x%x", v);
        for (k = 0; k < 5; k++) {
            if (!eq_taken(e, modes[k])) continue;
            eq(modes[k]);
            v = -1;
            g->GetIntegerv(GL_BLEND_EQUATION, &v);
            if (err(e) != GL_NO_ERROR || v != (GLint)modes[k]) bad++;
            n++;
        }
        eq(GL_FUNC_ADD);
        gls_say(e, !bad, "glBlendEquation", "each equation given (%u) read back", n);
    }
    if (sep) {
        sep(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA);
        want[0] = want[2] = GL_SRC_ALPHA;
        want[1] = want[3] = GL_ONE_MINUS_SRC_ALPHA;
        want[4] = GL_DST_ALPHA;
        want[5] = GL_ONE_MINUS_DST_ALPHA;
        b_query(e, b_names, want, 6, "glBlendFuncSeparate: GL_BLEND_SRC and _DST the colour pair");
        g->BlendFunc(GL_ONE_MINUS_DST_ALPHA, GL_SRC_ALPHA);
        want[0] = want[2] = want[4] = GL_ONE_MINUS_DST_ALPHA;
        want[1] = want[3] = want[5] = GL_SRC_ALPHA;
        b_query(e, b_names, want, 6, "glBlendFunc sets both pairs");
        g->BlendFunc(GL_ONE, GL_ZERO);
    }
}

/* GL_COLOR_BUFFER_BIT keeps the constant colour, the equation and both
 * pairs (1.4 table 6.18: color-buffer); GL_ENABLE_BIT does not */
static void s_b_attrib(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    gl_pfn_BlendColor bc = b_color(e);
    gl_pfn_BlendEquation eq = b_eq(e);
    gl_pfn_BlendFuncSeparate sep = b_sep(e);
    GLint want[6], v;
    GLfloat f[4];
    int mm = eq_taken(e, GL_MAX);
    if (!offered(e, bc || eq || sep, "GL_EXT_blend_color", "the GL 1.4 blend entries")) return;
    if (bc) bc(0.25f, 0.5f, 0.75f, 1.0f);
    if (mm) eq(GL_MAX);
    if (sep) sep(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_DST_ALPHA);
    else g->BlendFunc(GL_SRC_ALPHA, GL_ONE);
    g->PushAttrib(GL_COLOR_BUFFER_BIT);
    if (bc) bc(1.0f, 1.0f, 1.0f, 1.0f);
    if (eq) eq(GL_FUNC_ADD);
    g->BlendFunc(GL_ONE, GL_ZERO);
    g->PopAttrib();
    want[0] = want[2] = GL_SRC_ALPHA;
    want[1] = want[3] = GL_ONE;
    want[4] = sep ? GL_ZERO : GL_SRC_ALPHA;
    want[5] = sep ? GL_DST_ALPHA : GL_ONE;
    b_query(e, b_names, want, b_fnames(e), "GL_COLOR_BUFFER_BIT: the factors back");
    if (bc) {
        f[0] = f[1] = f[2] = f[3] = 0;
        g->GetFloatv(GL_BLEND_COLOR, f);
        gls_say(e, err(e) == GL_NO_ERROR && f[0] == 0.25f && f[1] == 0.5f && f[2] == 0.75f && f[3] == 1.0f,
                "GL_COLOR_BUFFER_BIT: GL_BLEND_COLOR back", "%d/1000 %d/1000 %d/1000 %d/1000", (int)(f[0] * 1000),
                (int)(f[1] * 1000), (int)(f[2] * 1000), (int)(f[3] * 1000));
    }
    if (mm) {
        v = 0;
        g->GetIntegerv(GL_BLEND_EQUATION, &v);
        gls_say(e, err(e) == GL_NO_ERROR && v == GL_MAX, "GL_COLOR_BUFFER_BIT: GL_BLEND_EQUATION back", "0x%x", v);
    }
    /* the picture after the pop is drawn by the popped state */
    if (mm) {
        b_begin(e);
        g->PushAttrib(GL_COLOR_BUFFER_BIT);
        eq(GL_FUNC_ADD);
        g->PopAttrib();
        g->Color4ub((GLubyte)b_src[0], (GLubyte)b_src[1], (GLubyte)b_src[2], (GLubyte)b_src[3]);
        g->Rectf(1.0f, 1.0f, 7.0f, 7.0f);
        {
            int x, y, k;
            double s[4], d[4], r[4];
            for (k = 0; k < 4; k++) {
                int b = gls_bits_of(e, k);
                d[k] = b ? gls_qdraw(b_dst[k] / 255.0, b) / 255.0 : 1.0;
                s[k] = b_src[k] / 255.0;
                r[k] = s[k] > d[k] ? s[k] : d[k];
            }
            for (y = 1; y < 7; y++)
                for (x = 1; x < 7; x++) gls_m_set(e, x, y, r, 2);
        }
        g->Disable(GL_BLEND);
        gls_check(e, "drawn under the popped GL_MAX");
        g->Enable(GL_BLEND);
    }
    /* GL_ENABLE_BIT: the enable alone */
    g->Enable(GL_BLEND);
    g->PushAttrib(GL_ENABLE_BIT);
    g->Disable(GL_BLEND);
    g->BlendFunc(GL_ZERO, GL_SRC_ALPHA);
    g->PopAttrib();
    v = 0;
    g->GetIntegerv(GL_BLEND_DST, &v);
    gls_say(e, err(e) == GL_NO_ERROR && g->IsEnabled(GL_BLEND) && v == GL_SRC_ALPHA, "GL_ENABLE_BIT",
            "GL_BLEND back, GL_BLEND_DST left 0x%x", v);
    g->Disable(GL_BLEND);
    g->BlendFunc(GL_ONE, GL_ZERO);
    if (eq) eq(GL_FUNC_ADD);
    if (bc) bc(0.0f, 0.0f, 0.0f, 0.0f);
}

/* the three commands compiled (GL_COMPILE leaves the state), called: the
 * state and a picture as the direct commands' */
static void s_b_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    gl_pfn_BlendColor bc = b_color(e);
    gl_pfn_BlendEquation eq = b_eq(e);
    gl_pfn_BlendFuncSeparate sep = b_sep(e);
    GLuint l = 1401;
    GLint want[6];
    GLfloat f[4];
    int sub = eq_taken(e, GL_FUNC_REVERSE_SUBTRACT);
    double cc[4];
    if (!offered(e, bc && sep, "GL_EXT_blend_color", "glBlendColor and glBlendFuncSeparate")) return;
    cc[0] = 64 / 255.0; cc[1] = 1; cc[2] = 0; cc[3] = 128 / 255.0;
    g->NewList(l, GL_COMPILE);
    bc((GLfloat)cc[0], (GLfloat)cc[1], (GLfloat)cc[2], (GLfloat)cc[3]);
    if (sub) eq(GL_FUNC_REVERSE_SUBTRACT);
    sep(GL_CONSTANT_COLOR, GL_ONE, GL_ONE_MINUS_CONSTANT_ALPHA, GL_ZERO);
    g->EndList();
    want[0] = want[2] = want[4] = GL_ONE;
    want[1] = want[3] = want[5] = GL_ZERO;
    b_query(e, b_names, want, 6, "GL_COMPILE: the factors unchanged");
    f[0] = 1;
    g->GetFloatv(GL_BLEND_COLOR, f);
    gls_say(e, err(e) == GL_NO_ERROR && f[0] == 0, "GL_COMPILE: GL_BLEND_COLOR unchanged", "%d/1000", (int)(f[0] * 1000));
    b_begin(e);
    g->CallList(l);
    want[0] = want[2] = GL_CONSTANT_COLOR;
    want[1] = want[3] = GL_ONE;
    want[4] = GL_ONE_MINUS_CONSTANT_ALPHA;
    want[5] = GL_ZERO;
    b_query(e, b_names, want, 6, "the list called: the factors");
    {
        /* drawn under the list's state (b_cells would set its own) */
        static const GLenum fsrc[2] = { GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_ALPHA }, fdst[2] = { GL_ONE, GL_ZERO };
        g->Color4ub((GLubyte)b_src[0], (GLubyte)b_src[1], (GLubyte)b_src[2], (GLubyte)b_src[3]);
        g->Rectf(1.0f, 1.0f, 7.0f, 7.0f);
        {
            int x, y, k;
            double s[4], d[4], r[4];
            for (k = 0; k < 4; k++) {
                int b = gls_bits_of(e, k);
                GLenum fs = fsrc[k == 3], fd = fdst[k == 3];
                double S, D;
                d[k] = b ? gls_qdraw(b_dst[k] / 255.0, b) / 255.0 : 1.0;
                s[k] = b_src[k] / 255.0;
                S = bfac(fs, s, d, cc, k);
                D = bfac(fd, s, d, cc, k);
                r[k] = clamp01(sub ? d[k] * D - s[k] * S : s[k] * S + d[k] * D);
            }
            for (y = 1; y < 7; y++)
                for (x = 1; x < 7; x++) gls_m_set(e, x, y, r, 2);
        }
    }
    if (sub) eq(GL_FUNC_ADD);
    bc(0.0f, 0.0f, 0.0f, 0.0f);
    g->DeleteLists(l, 1);
    b_end(e, sub ? "drawn by the list's constant colour, reverse subtraction and pairs" :
                   "drawn by the list's constant colour and pairs");
}

static void s_b_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    gl_pfn_BlendColor bc = b_color(e);
    gl_pfn_BlendEquation eq = b_eq(e);
    gl_pfn_BlendFuncSeparate sep = b_sep(e);
    GLint want[6];
    if (!offered(e, bc || eq || sep, "GL_EXT_blend_color", "the GL 1.4 blend entries")) return;
    err(e);
    /* table 4.1: a source factor only (GL 3.3 and later take it as a
     * destination too: Mesa does, gl-ref's known) */
    g->BlendFunc(GL_ONE, GL_SRC_ALPHA_SATURATE);
    gls_expect_error(e, GL_INVALID_ENUM, "glBlendFunc: GL_SRC_ALPHA_SATURATE as a destination");
    if (sep) {
        sep(GL_ONE, GL_ZERO, GL_ONE, GL_SRC_ALPHA_SATURATE);
        gls_expect_error(e, GL_INVALID_ENUM, "glBlendFuncSeparate: GL_SRC_ALPHA_SATURATE as the alpha destination");
        sep(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
    }
    g->BlendFunc(GL_ONE, GL_ZERO);
    err(e);
    g->BlendFunc(0x1234, GL_ZERO);
    gls_expect_error(e, GL_INVALID_ENUM, "glBlendFunc: no factor");
    if (sep) {
        sep(GL_ONE, GL_ZERO, 0x1234, GL_ZERO);
        gls_expect_error(e, GL_INVALID_ENUM, "glBlendFuncSeparate: no alpha source");
        sep(GL_ONE, GL_BLEND, GL_ONE, GL_ZERO);
        gls_expect_error(e, GL_INVALID_ENUM, "glBlendFuncSeparate: no colour destination");
        g->Begin(GL_POINTS);
        sep(GL_ZERO, GL_ONE, GL_ZERO, GL_ONE);
        g->End();
        gls_expect_error(e, GL_INVALID_OPERATION, "glBlendFuncSeparate between glBegin and glEnd");
    }
    if (eq) {
        eq(GL_ONE);
        gls_expect_error(e, GL_INVALID_ENUM, "glBlendEquation(GL_ONE)");
        eq(0x8006 + 3);                 /* between MAX and FUNC_SUBTRACT: GL_BLEND_EQUATION's own number */
        gls_expect_error(e, GL_INVALID_ENUM, "glBlendEquation(GL_BLEND_EQUATION)");
        g->Begin(GL_POINTS);
        eq(GL_FUNC_ADD);
        g->End();
        gls_expect_error(e, GL_INVALID_OPERATION, "glBlendEquation between glBegin and glEnd");
    }
    if (bc) {
        g->Begin(GL_POINTS);
        bc(1.0f, 1.0f, 1.0f, 1.0f);
        g->End();
        gls_expect_error(e, GL_INVALID_OPERATION, "glBlendColor between glBegin and glEnd");
    }
    want[0] = want[2] = want[4] = GL_ONE;
    want[1] = want[3] = want[5] = GL_ZERO;
    b_query(e, b_names, want, b_fnames(e), "the refused calls changed nothing");
    if (bc) {
        GLfloat f[4];
        f[0] = f[1] = f[2] = f[3] = 1;
        g->GetFloatv(GL_BLEND_COLOR, f);
        gls_say(e, err(e) == GL_NO_ERROR && f[0] == 0 && f[3] == 0, "the refused glBlendColor changed nothing",
                "%d/1000", (int)(f[3] * 1000));
    }
    if (eq) {
        GLint v = 0;
        g->GetIntegerv(GL_BLEND_EQUATION, &v);
        gls_say(e, err(e) == GL_NO_ERROR && v == GL_FUNC_ADD, "the refused glBlendEquation changed nothing", "0x%x", v);
    }
}

const struct gls_scene gls_scenes_blend14[] = {
    { "blend14", "color", s_b_color },
    { "blend14", "minmax", s_b_minmax },
    { "blend14", "subtract", s_b_subtract },
    { "blend14", "revsubtract", s_b_revsubtract },
    { "blend14", "separate", s_b_separate },
    { "blend14", "square", s_b_square },
    { "blend14", "state", s_b_state },
    { "blend14", "attrib", s_b_attrib },
    { "blend14", "list", s_b_list },
    { "blend14", "errors", s_b_errors },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_blend14(struct gls *e)
{
    gl_pfn_BlendColor bc = b_color(e);
    gl_pfn_BlendEquation eq = b_eq(e);
    gl_pfn_BlendFuncSeparate sep = b_sep(e);
    if (bc) bc(0.0f, 0.0f, 0.0f, 0.0f);
    if (eq) eq(GL_FUNC_ADD);
    if (sep) sep(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
    e->gl.BlendFunc(GL_ONE, GL_ZERO);
}

/* ------------------------------------------------------------ swrap */

static int wrap_taken(struct gls *e)
{
    GLenum r;
    err(e);
    e->gl.StencilOp(GL_INCR_WRAP, GL_DECR_WRAP, GL_KEEP);
    r = err(e);
    e->gl.StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    return r == GL_NO_ERROR;
}

static int sw_offered(struct gls *e)
{
    return offered(e, wrap_taken(e), "GL_EXT_stencil_wrap", "glStencilOp(GL_INCR_WRAP, GL_DECR_WRAP)");
}

/* 4.1.5: the operations on an 8-bit value v, the write mask after */
static int sw_op(GLenum op, int v, int ref, int wmask)
{
    int r;
    switch (op) {
    case GL_ZERO: r = 0; break;
    case GL_REPLACE: r = ref; break;
    case GL_INCR: r = v < 255 ? v + 1 : 255; break;
    case GL_DECR: r = v > 0 ? v - 1 : 0; break;
    case GL_INVERT: r = ~v & 255; break;
    case GL_INCR_WRAP: r = (v + 1) & 255; break;
    case GL_DECR_WRAP: r = (v + 255) & 255; break;
    default: r = v; break;
    }
    return (v & ~wmask & 255) | (r & wmask & 255);
}

static int sw_v[GLS_MAX_W * GLS_MAX_H];

static void sw_clear(struct gls *e, int v)
{
    int i;
    for (i = 0; i < e->w * e->h; i++) sw_v[i] = v;
    e->gl.StencilMask(~0u);
    e->gl.ClearStencil(v);
    e->gl.Clear(GL_STENCIL_BUFFER_BIT);
    gls_clear_to(e, 0, 0, 0, 255);
}

/* a pass over [x0, x1) x [y0, y1) with the zpass operation `op` (the test
 * always passes) under write mask wmask; drawn and modelled */
static void sw_pass(struct gls *e, int x0, int y0, int x1, int y1, GLenum op, int wmask)
{
    int x, y;
    e->gl.StencilMask((GLuint)wmask);
    e->gl.StencilOp(GL_KEEP, GL_KEEP, op);
    e->gl.Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)x1, (GLfloat)y1);
    for (y = y0; y < y1 && y < e->h; y++)
        for (x = x0; x < x1 && x < e->w; x++) sw_v[y * e->w + x] = sw_op(op, sw_v[y * e->w + x], 0, wmask);
}

/* every value that occurs drawn in its own colour where the stencil
 * equals it, then the comparison with the model */
static void sw_reveal(struct gls *e, const char *what)
{
    const struct gls_gl *g = &e->gl;
    int v, i, n = e->w * e->h;
    g->StencilMask(~0u);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    for (v = 0; v < 256; v++) {
        int any = 0;
        double c[4];
        GLubyte b[4];
        for (i = 0; i < n && !any; i++) any = sw_v[i] == v;
        if (!any) continue;
        gls_colour_of(v % 13 + 1, c, b);
        gls_col(e, b);
        g->StencilFunc(GL_EQUAL, v, 255);
        g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
        for (i = 0; i < n; i++)
            if (sw_v[i] == v) gls_m_set(e, i % e->w, i / e->w, c, 1);
    }
    g->Disable(GL_STENCIL_TEST);
    g->StencilFunc(GL_ALWAYS, 0, ~0u);
    gls_expect_error(e, GL_NO_ERROR, "the stencil commands");
    gls_check(e, what);
}

/* no stencil buffer: the operations are taken, nothing is stored and the
 * test passes (4.1.5) */
static int sw_none(struct gls *e)
{
    double c[4];
    if (e->sbits) return 0;
    gls_clear_to(e, 0, 0, 0, 255);
    e->gl.Enable(GL_STENCIL_TEST);
    e->gl.StencilOp(GL_INCR_WRAP, GL_DECR_WRAP, GL_INCR_WRAP);
    e->gl.StencilFunc(GL_NEVER, 0, 255);
    e->gl.Color4ub(255, 0, 0, 255);
    e->gl.Rectf(2, 2, 20, 20);
    e->gl.Disable(GL_STENCIL_TEST);
    e->gl.StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    e->gl.StencilFunc(GL_ALWAYS, 0, ~0u);
    c[0] = 1; c[1] = 0; c[2] = 0; c[3] = 1;
    gls_m_rect(e, 2, 2, 20, 20, c);
    gls_expect_error(e, GL_NO_ERROR, "the stencil commands");
    gls_check(e, "no stencil buffer: the wrapping operations taken, the test passes");
    return 1;
}

/* passes of one operation over nested rectangles from value `start` */
static void sw_steps(struct gls *e, int start, GLenum op, const char *what)
{
    int k;
    if (!sw_offered(e) || sw_none(e)) return;
    sw_clear(e, start);
    e->gl.Enable(GL_STENCIL_TEST);
    e->gl.StencilFunc(GL_ALWAYS, 0, 255);
    e->gl.ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    for (k = 0; k < 6; k++) sw_pass(e, 2 + 4 * k, 2 + 3 * k, 60 - 4 * k, 46 - 3 * k, op, 255);
    sw_reveal(e, what);
}

static void s_sw_incr(struct gls *e)
{
    sw_steps(e, 252, GL_INCR_WRAP, "GL_INCR_WRAP from 252 in six passes: 253 .. 255, 0, 1, 2");
}

static void s_sw_decr(struct gls *e)
{
    sw_steps(e, 3, GL_DECR_WRAP, "GL_DECR_WRAP from 3 in six passes: 2, 1, 0, 255, 254, 253");
}

static void s_sw_masks(struct gls *e)
{
    /* the wrap is of the whole value, the mask chooses the bits written:
     * 0xff + 1 under 0x0f leaves 0xf0; 0x30 - 1 under 0x0f is 0x3f; under
     * 0xf0 0x30 - 1 is 0x20 */
    static const struct { int x0, y0, x1, y1; GLenum op; int wmask; } ps[] = {
        { 2, 2, 30, 22, GL_INCR_WRAP, 0x0f },
        { 16, 12, 46, 40, GL_DECR_WRAP, 0x0f },
        { 34, 4, 62, 30, GL_DECR_WRAP, 0xf0 },
        { 6, 26, 40, 44, GL_INCR_WRAP, 0xf3 },
        { 24, 16, 52, 34, GL_INCR_WRAP, 0x01 },
    };
    unsigned k;
    int x, y;
    if (!sw_offered(e) || sw_none(e)) return;
    sw_clear(e, 0xff);
    /* a second start in the left half: 0x30 */
    e->gl.Enable(GL_STENCIL_TEST);
    e->gl.StencilFunc(GL_ALWAYS, 0x30, 255);
    e->gl.ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    e->gl.StencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    e->gl.Rectf(0.0f, 0.0f, 32.0f, (GLfloat)e->h);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < 32 && x < e->w; x++) sw_v[y * e->w + x] = 0x30;
    for (k = 0; k < sizeof ps / sizeof ps[0]; k++)
        sw_pass(e, ps[k].x0, ps[k].y0, ps[k].x1, ps[k].y1, ps[k].op, ps[k].wmask);
    sw_reveal(e, "GL_INCR_WRAP, GL_DECR_WRAP under write masks 0x0f, 0xf0, 0xf3, 0x01");
}

/* a quad facing front (counter-clockwise) or back over [x0, x1) x [y0, y1) */
static void sw_quad(struct gls *e, int x0, int y0, int x1, int y1, int front)
{
    const struct gls_gl *g = &e->gl;
    g->Begin(GL_QUADS);
    if (front) {
        gls_vtx(e, x0, y0); gls_vtx(e, x1, y0); gls_vtx(e, x1, y1); gls_vtx(e, x0, y1);
    } else {
        gls_vtx(e, x0, y0); gls_vtx(e, x0, y1); gls_vtx(e, x1, y1); gls_vtx(e, x1, y0);
    }
    g->End();
}

static void s_sw_volume(struct gls *e)
{
    /* the volume's faces as they would cover the window: two front faces,
     * two back faces, overlapping */
    static const struct { int x0, y0, x1, y1, front; } fs[4] = {
        { 4, 4, 40, 30, 1 }, { 20, 14, 60, 44, 1 }, { 10, 8, 30, 40, 0 }, { 34, 2, 54, 24, 0 } };
    unsigned k, pass;
    int x, y;
    if (!sw_offered(e) || sw_none(e)) return;
    sw_clear(e, 255);
    e->gl.Enable(GL_STENCIL_TEST);
    e->gl.StencilFunc(GL_ALWAYS, 0, 255);
    e->gl.ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    e->gl.Enable(GL_CULL_FACE);
    for (pass = 0; pass < 2; pass++) {
        /* front faces GL_INCR_WRAP with the back ones culled, then the back
         * faces GL_DECR_WRAP with the front ones culled */
        e->gl.CullFace(pass == 0 ? GL_BACK : GL_FRONT);
        e->gl.StencilOp(GL_KEEP, GL_KEEP, pass == 0 ? GL_INCR_WRAP : GL_DECR_WRAP);
        for (k = 0; k < 4; k++) {
            sw_quad(e, fs[k].x0, fs[k].y0, fs[k].x1, fs[k].y1, fs[k].front);
            if (fs[k].front != (pass == 0)) continue;
            for (y = fs[k].y0; y < fs[k].y1 && y < e->h; y++)
                for (x = fs[k].x0; x < fs[k].x1 && x < e->w; x++)
                    sw_v[y * e->w + x] = sw_op(pass == 0 ? GL_INCR_WRAP : GL_DECR_WRAP, sw_v[y * e->w + x], 0, 255);
        }
    }
    e->gl.Disable(GL_CULL_FACE);
    e->gl.CullFace(GL_BACK);
    sw_reveal(e, "a volume counted in two passes over 255: front faces wrap to 0, back faces to 255");
}

static void s_sw_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint v[3];
    GLuint l = 1402;
    if (!sw_offered(e)) return;
    g->StencilOp(GL_INCR_WRAP, GL_DECR_WRAP, GL_INCR_WRAP);
    v[0] = v[1] = v[2] = 0;
    g->GetIntegerv(GL_STENCIL_FAIL, v);
    g->GetIntegerv(GL_STENCIL_PASS_DEPTH_FAIL, v + 1);
    g->GetIntegerv(GL_STENCIL_PASS_DEPTH_PASS, v + 2);
    gls_say(e, err(e) == GL_NO_ERROR && v[0] == GL_INCR_WRAP && v[1] == GL_DECR_WRAP && v[2] == GL_INCR_WRAP,
            "glStencilOp", "read back 0x%x 0x%x 0x%x", v[0], v[1], v[2]);
    g->PushAttrib(GL_STENCIL_BUFFER_BIT);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    g->PopAttrib();
    v[0] = v[1] = v[2] = 0;
    g->GetIntegerv(GL_STENCIL_FAIL, v);
    g->GetIntegerv(GL_STENCIL_PASS_DEPTH_FAIL, v + 1);
    g->GetIntegerv(GL_STENCIL_PASS_DEPTH_PASS, v + 2);
    gls_say(e, err(e) == GL_NO_ERROR && v[0] == GL_INCR_WRAP && v[1] == GL_DECR_WRAP && v[2] == GL_INCR_WRAP,
            "GL_STENCIL_BUFFER_BIT", "back 0x%x 0x%x 0x%x", v[0], v[1], v[2]);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    g->NewList(l, GL_COMPILE);
    g->StencilOp(GL_DECR_WRAP, GL_INCR_WRAP, GL_DECR_WRAP);
    g->EndList();
    g->GetIntegerv(GL_STENCIL_FAIL, v);
    gls_say(e, err(e) == GL_NO_ERROR && v[0] == GL_KEEP, "GL_COMPILE", "the operations unchanged: 0x%x", v[0]);
    g->CallList(l);
    g->GetIntegerv(GL_STENCIL_FAIL, v);
    g->GetIntegerv(GL_STENCIL_PASS_DEPTH_FAIL, v + 1);
    g->GetIntegerv(GL_STENCIL_PASS_DEPTH_PASS, v + 2);
    gls_say(e, err(e) == GL_NO_ERROR && v[0] == GL_DECR_WRAP && v[1] == GL_INCR_WRAP && v[2] == GL_DECR_WRAP,
            "the list called", "0x%x 0x%x 0x%x", v[0], v[1], v[2]);
    g->DeleteLists(l, 1);
    g->StencilOp(GL_INCR_WRAP + 2, GL_KEEP, GL_KEEP);
    gls_expect_error(e, GL_INVALID_ENUM, "glStencilOp(0x8509)");
    g->GetIntegerv(GL_STENCIL_FAIL, v);
    gls_say(e, err(e) == GL_NO_ERROR && v[0] == GL_DECR_WRAP, "the refused glStencilOp", "changed nothing: 0x%x", v[0]);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
}

const struct gls_scene gls_scenes_swrap[] = {
    { "swrap", "incr", s_sw_incr },
    { "swrap", "decr", s_sw_decr },
    { "swrap", "masks", s_sw_masks },
    { "swrap", "volume", s_sw_volume },
    { "swrap", "state", s_sw_state },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_swrap(struct gls *e)
{
    e->gl.StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    e->gl.StencilMask(~0u);
    e->gl.ClearStencil(0);
}

/* ------------------------------------------------------------ wpos */

/* the form k of glWindowPos (glext.in's order: 2d 2dv 2f 2fv 2i 2iv 2s 2sv,
 * then 3), core or ARB; 0: no such entry */
static int wp_form(struct gls *e, unsigned k, int arb, double x, double y, double z)
{
    const struct gls_gl *g = &e->gl;
    GLdouble d[3];
    GLfloat f[3];
    GLint i[3];
    GLshort s[3];
    d[0] = x; d[1] = y; d[2] = z;
    f[0] = (GLfloat)x; f[1] = (GLfloat)y; f[2] = (GLfloat)z;
    i[0] = (GLint)x; i[1] = (GLint)y; i[2] = (GLint)z;
    s[0] = (GLshort)x; s[1] = (GLshort)y; s[2] = (GLshort)z;
#define WPF(n) (arb ? g->n##ARB : g->n)
    switch (k) {
    case 0: if (!WPF(WindowPos2d)) return 0; WPF(WindowPos2d)(d[0], d[1]); break;
    case 1: if (!WPF(WindowPos2dv)) return 0; WPF(WindowPos2dv)(d); break;
    case 2: if (!WPF(WindowPos2f)) return 0; WPF(WindowPos2f)(f[0], f[1]); break;
    case 3: if (!WPF(WindowPos2fv)) return 0; WPF(WindowPos2fv)(f); break;
    case 4: if (!WPF(WindowPos2i)) return 0; WPF(WindowPos2i)(i[0], i[1]); break;
    case 5: if (!WPF(WindowPos2iv)) return 0; WPF(WindowPos2iv)(i); break;
    case 6: if (!WPF(WindowPos2s)) return 0; WPF(WindowPos2s)(s[0], s[1]); break;
    case 7: if (!WPF(WindowPos2sv)) return 0; WPF(WindowPos2sv)(s); break;
    case 8: if (!WPF(WindowPos3d)) return 0; WPF(WindowPos3d)(d[0], d[1], d[2]); break;
    case 9: if (!WPF(WindowPos3dv)) return 0; WPF(WindowPos3dv)(d); break;
    case 10: if (!WPF(WindowPos3f)) return 0; WPF(WindowPos3f)(f[0], f[1], f[2]); break;
    case 11: if (!WPF(WindowPos3fv)) return 0; WPF(WindowPos3fv)(f); break;
    case 12: if (!WPF(WindowPos3i)) return 0; WPF(WindowPos3i)(i[0], i[1], i[2]); break;
    case 13: if (!WPF(WindowPos3iv)) return 0; WPF(WindowPos3iv)(i); break;
    case 14: if (!WPF(WindowPos3s)) return 0; WPF(WindowPos3s)(s[0], s[1], s[2]); break;
    default: if (!WPF(WindowPos3sv)) return 0; WPF(WindowPos3sv)(s); break;
    }
#undef WPF
    return 1;
}

/* the ARB names while the core ones are not given */
static int wp_arb(const struct gls *e)
{
    return !e->gl.WindowPos3f;
}

static int wp_offered(struct gls *e)
{
    return offered(e, e->gl.WindowPos3f || e->gl.WindowPos3fARB, "GL_ARB_window_pos", "glWindowPos3f");
}

static void wp3(struct gls *e, double x, double y, double z)
{
    wp_form(e, 10, wp_arb(e), x, y, z);
}

/* the raster position read back against (x, y, z, 1) and valid */
static int wp_is(struct gls *e, double x, double y, double z, GLfloat *got)
{
    GLfloat p[4];
    GLint v = 0;
    p[0] = p[1] = p[2] = p[3] = -999;
    e->gl.GetFloatv(GL_CURRENT_RASTER_POSITION, p);
    e->gl.GetIntegerv(GL_CURRENT_RASTER_POSITION_VALID, &v);
    if (got) {
        got[0] = p[0]; got[1] = p[1]; got[2] = p[2]; got[3] = p[3];
    }
    return err(e) == GL_NO_ERROR && v == 1 && absd(p[0] - x) < 1e-4 && absd(p[1] - y) < 1e-4 &&
           absd(p[2] - z) < 1e-6 && p[3] == 1.0f;
}

static const GLubyte wp_ones[8] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
static const GLubyte wp_glyph[8] = { 0x18, 0x3c, 0x66, 0xc3, 0xff, 0x81, 0x81, 0x81 };

/* the model of an 8 x 8 bitmap bits[] (row 0 the lowest, bit 7 the
 * leftmost) at window (x0, y0) */
static void wp_m_bits(struct gls *e, int x0, int y0, const GLubyte *bits, const double *c, int how)
{
    int i, j;
    for (j = 0; j < 8; j++)
        for (i = 0; i < 8; i++)
            if (bits[j] & (0x80 >> i)) gls_m_set(e, x0 + i, y0 + j, c, how);
}

static void s_wp_xyz(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    unsigned k, bad = 0, missing = 0;
    int arb = wp_arb(e);
    GLfloat p[4];
    if (!wp_offered(e)) return;
    g->DepthRange(0.25, 0.75);
    for (k = 0; k < 16; k++) {
        /* x, y whole (every type holds them); z: 0.5 where the type has
         * fractions, 1 for the integer forms, none for the 2-forms */
        int three = k >= 8, ints = (k % 8) >= 4;
        double x = 3 + k, y = 5 + 2 * k, z = three ? (ints ? 1.0 : 0.5) : 0.0;
        if (!wp_form(e, k, arb, x, y, z)) {
            missing++;
            continue;
        }
        if (!wp_is(e, x, y, 0.25 + z * 0.5, p)) {
            if (!bad) gls_say(e, 0, "glWindowPos", "form %u: (%d/16, %d/16, %d/1000, %d/1000)", k, (int)(p[0] * 16),
                              (int)(p[1] * 16), (int)(p[2] * 1000), (int)(p[3] * 1000));
            bad++;
        }
    }
    gls_say(e, !missing, arb ? "the 16 glWindowPos*ARB forms" : "the 16 glWindowPos forms", "%u missing", missing);
    if (!bad) gls_say(e, 1, "glWindowPos", "16 forms: x, y as given, z by the depth range [0.25, 0.75], w 1, valid");
    /* z clamped to [0, 1] before the depth range */
    wp3(e, 1.0, 2.0, -3.0);
    gls_say(e, wp_is(e, 1, 2, 0.25, p), "glWindowPos3f(1, 2, -3)", "z %d/1000 (the near value)", (int)(p[2] * 1000));
    wp3(e, 1.0, 2.0, 7.0);
    gls_say(e, wp_is(e, 1, 2, 0.75, p), "glWindowPos3f(1, 2, 7)", "z %d/1000 (the far value)", (int)(p[2] * 1000));
    g->DepthRange(0.75, 0.25);         /* reversed: n + z (f - n) */
    wp3(e, 1.0, 2.0, 0.25);
    gls_say(e, wp_is(e, 1, 2, 0.625, p), "glWindowPos3f under glDepthRange(0.75, 0.25)", "z %d/1000",
            (int)(p[2] * 1000));
    g->DepthRange(0.0, 1.0);
    /* no transformation, no clipping: under odd matrices and after a
     * position outside the view volume (invalid) */
    g->RasterPos2i(-50, -50);
    {
        GLint v = 1;
        g->GetIntegerv(GL_CURRENT_RASTER_POSITION_VALID, &v);
        gls_say(e, err(e) == GL_NO_ERROR && v == 0, "glRasterPos2i(-50, -50)", "invalid (outside the view volume)");
    }
    g->MatrixMode(GL_PROJECTION);
    g->PushMatrix();
    g->LoadIdentity();
    g->Frustum(-1.0, 1.0, -1.0, 1.0, 1.0, 9.0);
    g->MatrixMode(GL_MODELVIEW);
    g->PushMatrix();
    g->Translatef(100.0f, -40.0f, 3.0f);
    g->Scalef(2.0f, 3.0f, 4.0f);
    wp3(e, -20.5, 300.25, 0.5);
    gls_say(e, wp_is(e, -20.5, 300.25, 0.5, p), "glWindowPos3f under a frustum and a modelview",
            "(-20.5, 300.25, 0.5): no transformation, no clipping, valid");
    g->PopMatrix();
    g->MatrixMode(GL_PROJECTION);
    g->PopMatrix();
    g->MatrixMode(GL_MODELVIEW);
    /* bitmaps at their window z against a depth drawn at 0.5 */
    if (e->dbits) {
        static const double zs[4] = { 0.25, 0.75, -5.0, 5.0 };   /* kept 0.25, 0.75, 0, 1 */
        double c[4], bg[4];
        GLubyte b[4];
        gls_clear_to(e, 0, 0, 0, 255);
        g->Clear(GL_DEPTH_BUFFER_BIT);
        g->Enable(GL_DEPTH_TEST);
        g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gls_colour_of(1, bg, b);
        gls_col(e, b);
        g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);   /* z 0 in the scenes' ortho: window 0.5 */
        gls_m_rect(e, 0, 0, e->w, e->h, bg);
        for (k = 0; k < 4; k++) {
            double z = zs[k] < 0 ? 0 : zs[k] > 1 ? 1 : zs[k];
            gls_colour_of(2 + (int)k, c, b);
            gls_col(e, b);
            wp3(e, 4.0 + 14.0 * k, 10.0, zs[k]);
            g->Bitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, wp_ones);
            if (z < 0.5) wp_m_bits(e, 4 + 14 * (int)k, 10, wp_ones, c, 1);
        }
        g->Disable(GL_DEPTH_TEST);
        g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
        gls_expect_error(e, GL_NO_ERROR, "glWindowPos3f, glBitmap");
        gls_check(e, "bitmaps at window z 0.25, 0.75, 0 (clamped), 1 (clamped) against 0.5");
    }
}

static void s_wp_colors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat amb[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
    GLfloat f[4];
    double c[4];
    if (!wp_offered(e)) return;
    gls_clear_to(e, 0, 0, 64, 255);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    /* lighting on: glRasterPos would light; glWindowPos takes the current
     * colour clamped */
    g->Enable(GL_LIGHTING);
    g->LightModelfv(GL_LIGHT_MODEL_AMBIENT, amb);
    g->Color4f(1.5f, -0.25f, 0.5f, 2.0f);
    wp3(e, 6.0, 8.0, 0.0);
    f[0] = f[1] = f[2] = f[3] = -1;
    g->GetFloatv(GL_CURRENT_RASTER_COLOR, f);
    gls_say(e, err(e) == GL_NO_ERROR && f[0] == 1 && f[1] == 0 && f[2] == 0.5f && f[3] == 1, "GL_CURRENT_RASTER_COLOR",
            "the current (1.5, -0.25, 0.5, 2) clamped: %d/1000 %d/1000 %d/1000 %d/1000", (int)(f[0] * 1000),
            (int)(f[1] * 1000), (int)(f[2] * 1000), (int)(f[3] * 1000));
    g->Bitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, wp_glyph);
    c[0] = 1; c[1] = 0; c[2] = 128 / 255.0; c[3] = 1;
    wp_m_bits(e, 6, 8, wp_glyph, c, 2);
    g->Color4ub(32, 255, 96, 255);
    wp3(e, 30.0, 20.0, 0.0);
    g->Color4ub(255, 255, 255, 255);    /* the raster colour is the one at glWindowPos */
    g->Bitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, wp_glyph);
    c[0] = 32 / 255.0; c[1] = 1; c[2] = 96 / 255.0; c[3] = 1;
    wp_m_bits(e, 30, 20, wp_glyph, c, 1);
    g->Disable(GL_LIGHTING);
    {
        static const GLfloat def[4] = { 0.2f, 0.2f, 0.2f, 1.0f };
        g->LightModelfv(GL_LIGHT_MODEL_AMBIENT, def);
    }
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glWindowPos3f, glBitmap");
    gls_check(e, "bitmaps in the current colour clamped, lighting on");
}

static void s_wp_texcoords(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte tex[2 * 2 * 4] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255 };
    GLfloat f[4];
    GLuint t = 1403;
    double c[4];
    if (!wp_offered(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->TexCoord4f(0.25f, 0.5f, 0.75f, 2.0f);
    if (e->ext.MultiTexCoord2fARB) e->ext.MultiTexCoord2fARB(GL_TEXTURE1_ARB, 0.125f, 0.375f);
    /* coordinate generation and the texture matrix, which glRasterPos would apply */
    g->TexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    g->Enable(GL_TEXTURE_GEN_S);
    g->MatrixMode(GL_TEXTURE);
    g->Translatef(0.5f, 0.0f, 0.0f);
    g->MatrixMode(GL_MODELVIEW);
    wp3(e, 1.0, 1.0, 0.0);
    f[0] = f[1] = f[2] = f[3] = -1;
    g->GetFloatv(GL_CURRENT_RASTER_TEXTURE_COORDS, f);
    gls_say(e, err(e) == GL_NO_ERROR && f[0] == 0.25f && f[1] == 0.5f && f[2] == 0.75f && f[3] == 2.0f,
            "GL_CURRENT_RASTER_TEXTURE_COORDS", "unit 0: %d/1000 %d/1000 %d/1000 %d/1000 (the current ones)",
            (int)(f[0] * 1000), (int)(f[1] * 1000), (int)(f[2] * 1000), (int)(f[3] * 1000));
    if (e->ext.ActiveTextureARB && e->ext.MultiTexCoord2fARB) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        f[0] = f[1] = f[2] = f[3] = -1;
        g->GetFloatv(GL_CURRENT_RASTER_TEXTURE_COORDS, f);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        gls_say(e, err(e) == GL_NO_ERROR && f[0] == 0.125f && f[1] == 0.375f && f[2] == 0 && f[3] == 1,
                "GL_CURRENT_RASTER_TEXTURE_COORDS", "unit 1: %d/1000 %d/1000 %d/1000 %d/1000", (int)(f[0] * 1000),
                (int)(f[1] * 1000), (int)(f[2] * 1000), (int)(f[3] * 1000));
    }
    /* a textured bitmap: (0.75, 0.25) samples texel (1, 0); the texture
     * matrix's 0.5 would move it to texel (0, 0) */
    g->GenTextures(1, &t);
    g->BindTexture(GL_TEXTURE_2D, t);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    g->TexCoord2f(0.75f, 0.25f);
    wp3(e, 12.0, 14.0, 0.0);
    /* the raster coordinates are taken: generation and the matrix off
     * before the bitmap (Mesa's llvmpipe sends a bitmap's quad through the
     * fixed-function vertex stage, which would apply them to the raster
     * coordinates once more: measured, either alone moved its texel) */
    g->Disable(GL_TEXTURE_GEN_S);
    g->MatrixMode(GL_TEXTURE);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    g->Bitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, wp_glyph);
    c[0] = 0; c[1] = 1; c[2] = 0; c[3] = 1;
    wp_m_bits(e, 12, 14, wp_glyph, c, 1);
    gls_expect_error(e, GL_NO_ERROR, "glWindowPos3f, a textured glBitmap");
    /* read back before the texture goes (Mesa's llvmpipe draws its bitmap
     * cache late and faulted on a deleted texture) */
    gls_check(e, "a bitmap textured at the current coordinates, no generation, no texture matrix");
    g->Disable(GL_TEXTURE_2D);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &t);
    g->TexCoord4f(0.0f, 0.0f, 0.0f, 1.0f);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

static void s_wp_distance(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat fogc[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    GLfloat d = -1;
    double c[4];
    if (!wp_offered(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    /* a raster distance glRasterPos gives (the eye distance 0.5), then
     * glWindowPos's: 0 under GL_FRAGMENT_DEPTH */
    g->RasterPos3f(4.0f, 4.0f, -0.5f);
    wp3(e, 10.0, 12.0, 0.0);
    g->GetFloatv(GL_CURRENT_RASTER_DISTANCE, &d);
    gls_say(e, err(e) == GL_NO_ERROR && d == 0, "GL_CURRENT_RASTER_DISTANCE", "%d/1000 (0 under GL_FRAGMENT_DEPTH)",
            (int)(d * 1000));
    /* linear fog from -1 to 1 at distance 0: half of the colour */
    g->Enable(GL_FOG);
    g->Fogi(GL_FOG_MODE, GL_LINEAR);
    g->Fogf(GL_FOG_START, -1.0f);
    g->Fogf(GL_FOG_END, 1.0f);
    g->Fogfv(GL_FOG_COLOR, fogc);
    g->Color4f(1.0f, 1.0f, 0.0f, 1.0f);
    wp3(e, 10.0, 12.0, 0.0);
    g->Bitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, wp_ones);
    c[0] = 0.5; c[1] = 0.5; c[2] = 0.5; c[3] = 1;
    wp_m_bits(e, 10, 12, wp_ones, c, 2);
    /* the fog coordinate as the source (GL 1.4 3.10, where it is offered):
     * the raster distance is the current coordinate (the picture of a
     * bitmap fogged by it is fogcoord/bitmap's) */
    err(e);
    g->Fogi(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
    if (err(e) == GL_NO_ERROR && (g->FogCoordf || g->FogCoordfEXT)) {
        if (g->FogCoordf) g->FogCoordf(0.5f);
        else g->FogCoordfEXT(0.5f);
        wp3(e, 30.0, 12.0, 0.0);
        d = -1;
        g->GetFloatv(GL_CURRENT_RASTER_DISTANCE, &d);
        gls_say(e, err(e) == GL_NO_ERROR && d == 0.5f, "GL_CURRENT_RASTER_DISTANCE under GL_FOG_COORDINATE",
                "%d/1000 (the current fog coordinate 0.5)", (int)(d * 1000));
        g->Fogi(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);
        if (g->FogCoordf) g->FogCoordf(0.0f);
        else g->FogCoordfEXT(0.0f);
    } else {
        gls_note(e, "GL_FOG_COORDINATE_SOURCE not given: the raster distance by the fog coordinate not judged");
    }
    g->Disable(GL_FOG);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glWindowPos3f, fogged bitmaps");
    gls_check(e, "a bitmap fogged at the raster distance glWindowPos sets");
}

static void s_wp_bitmap(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte b[4];
    GLint v = 0;
    if (!wp_offered(e)) return;
    gls_clear_to(e, 32, 0, 64, 255);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    /* glRasterPos off the window: invalid, nothing drawn */
    gls_colour_of(1, c, b);
    gls_col(e, b);
    g->RasterPos2i(-3, 30);
    g->Bitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, wp_ones);
    /* glWindowPos off the window: valid, the bitmap clipped */
    wp_form(e, 4, wp_arb(e), -3, 30, 0);
    g->GetIntegerv(GL_CURRENT_RASTER_POSITION_VALID, &v);
    gls_say(e, err(e) == GL_NO_ERROR && v == 1, "glWindowPos2i(-3, 30)", "valid off the window");
    g->Bitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, wp_ones);
    wp_m_bits(e, -3, 30, wp_ones, c, 1);
    /* the moves, and a bitmap whose origin is inside it */
    gls_colour_of(2, c, b);
    gls_col(e, b);
    wp_form(e, 2, wp_arb(e), 10.0, 4.0, 0);
    g->Bitmap(8, 8, 0.0f, 0.0f, 12.0f, 2.0f, wp_glyph);
    wp_m_bits(e, 10, 4, wp_glyph, c, 1);
    g->Bitmap(8, 8, 0.0f, 0.0f, 12.0f, 2.0f, wp_glyph);
    wp_m_bits(e, 22, 6, wp_glyph, c, 1);
    g->Bitmap(8, 8, 3.0f, 2.0f, 0.0f, 0.0f, wp_glyph);
    wp_m_bits(e, 31, 6, wp_glyph, c, 1);
    {
        GLfloat p[4];
        int ok = wp_is(e, 34, 8, 0, p);
        gls_say(e, ok, "glBitmap's moves", "the position (%d, %d) after two moves", (int)p[0], (int)p[1]);
    }
    /* off the top right: what lies inside is drawn */
    gls_colour_of(3, c, b);
    gls_col(e, b);
    wp_form(e, 2, wp_arb(e), (double)e->w - 4, (double)e->h - 3, 0);
    g->Bitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, wp_ones);
    wp_m_bits(e, e->w - 4, e->h - 3, wp_ones, c, 1);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glWindowPos, glBitmap");
    gls_check(e, "bitmaps at window positions, off the window clipped, moved");
}

static void s_wp_drawpixels(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte img[4 * 3 * 4];
    int i, j, k;
    if (!wp_offered(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    for (k = 0; k < 12; k++) {
        double c[4];
        GLubyte b[4];
        gls_colour_of(k + 1, c, b);
        for (i = 0; i < 4; i++) img[k * 4 + i] = b[i];
    }
    wp_form(e, 4, wp_arb(e), 5, 6, 0);
    g->DrawPixels(4, 3, GL_RGBA, GL_UNSIGNED_BYTE, img);
    wp_form(e, 4, wp_arb(e), -2, 30, 0);
    g->DrawPixels(4, 3, GL_RGBA, GL_UNSIGNED_BYTE, img);
    wp_form(e, 10, wp_arb(e), 40.0, 20.0, 0.5);
    g->DrawPixels(4, 3, GL_RGBA, GL_UNSIGNED_BYTE, img);
    for (j = 0; j < 3; j++)
        for (i = 0; i < 4; i++) {
            double c[4];
            GLubyte b[4];
            gls_colour_of(j * 4 + i + 1, c, b);
            gls_m_set(e, 5 + i, 6 + j, c, 1);
            gls_m_set(e, -2 + i, 30 + j, c, 1);
            gls_m_set(e, 40 + i, 20 + j, c, 1);
        }
    gls_expect_error(e, GL_NO_ERROR, "glWindowPos, glDrawPixels");
    gls_check(e, "images at window positions, one off the left edge");
}

/* hits at the window z (5.2), the near and far values of the record
 * within a float's rounding of 2^32 - 1; feedback: nothing for
 * glWindowPos, glBitmap's token at the position (5.3) */
static void s_wp_select(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLuint buf[32];
    static GLfloat fb[32];
    GLint hits, n;
    unsigned k;
    int ok;
    double scale = 4294967295.0;
    if (!wp_offered(e)) return;
    for (k = 0; k < 32; k++) buf[k] = 0xdeadbeefu;
    g->SelectBuffer(32, buf);
    g->RenderMode(GL_SELECT);
    g->InitNames();
    g->PushName(7);
    wp3(e, 1.0, 1.0, 0.5);
    wp3(e, -100.0, 5000.0, 0.25);       /* no clipping: a hit too */
    g->LoadName(8);
    wp3(e, 2.0, 2.0, 0.75);
    g->LoadName(9);                     /* no hit under 9 */
    hits = g->RenderMode(GL_RENDER);
    ok = err(e) == GL_NO_ERROR && hits == 2 && buf[0] == 1 && buf[3] == 7 && buf[4] == 1 && buf[7] == 8 &&
         buf[8] == 0xdeadbeefu;
    ok = ok && absd(buf[1] - 0.25 * scale) < 2048 && absd(buf[2] - 0.5 * scale) < 2048 &&
         absd(buf[5] - 0.75 * scale) < 2048 && absd(buf[6] - 0.75 * scale) < 2048;
    gls_say(e, ok, "GL_SELECT", "%d hits: (%u, %u/2^32 .. %u/2^32, %u), (%u, .., %u)", hits, buf[0],
            (unsigned)(buf[1] >> 20), (unsigned)(buf[2] >> 20), buf[3], buf[4], buf[7]);
    for (k = 0; k < 32; k++) fb[k] = -7.0f;
    g->FeedbackBuffer(32, GL_3D_COLOR, fb);
    g->RenderMode(GL_FEEDBACK);
    g->Color4f(0.0f, 1.0f, 0.5f, 1.0f);
    wp3(e, 9.0, 11.0, 0.5);
    g->Bitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, wp_ones);
    n = g->RenderMode(GL_RENDER);
    ok = err(e) == GL_NO_ERROR && n == 8 && fb[0] == (GLfloat)GL_BITMAP_TOKEN && fb[1] == 9.0f && fb[2] == 11.0f &&
         absd(fb[3] - 0.5) < 1e-6 && fb[4] == 0 && fb[5] == 1 && fb[6] == 0.5f && fb[7] == 1 && fb[8] == -7.0f;
    gls_say(e, ok, "GL_FEEDBACK", "%d values: glWindowPos none, glBitmap's token at (%d, %d)", n, (int)fb[1], (int)fb[2]);
    g->Color4ub(255, 255, 255, 255);
}

static void s_wp_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint l = 1404;
    GLfloat p[4];
    double c[4];
    GLubyte b[4];
    if (!wp_offered(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    wp3(e, 3.0, 4.0, 0.25);
    g->NewList(l, GL_COMPILE);
    wp_form(e, 4, wp_arb(e), 20, 10, 0);
    g->Bitmap(8, 8, 0.0f, 0.0f, 9.0f, 0.0f, wp_glyph);
    wp_form(e, 11, wp_arb(e), 40.5, 30.0, 0.75);
    g->EndList();
    gls_say(e, wp_is(e, 3, 4, 0.25, p), "GL_COMPILE", "the raster position unchanged");
    gls_colour_of(4, c, b);
    gls_col(e, b);
    g->CallList(l);
    gls_say(e, wp_is(e, 40.5, 30, 0.75, p), "the list called", "the raster position its last glWindowPos's");
    wp_m_bits(e, 20, 10, wp_glyph, c, 1);
    g->Bitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, wp_glyph);
    wp_m_bits(e, 40, 30, wp_glyph, c, 1);
    g->NewList(l, GL_COMPILE_AND_EXECUTE);
    wp_form(e, 13, wp_arb(e), 6, 30, 1);
    g->EndList();
    gls_say(e, wp_is(e, 6, 30, 1, p), "GL_COMPILE_AND_EXECUTE", "the raster position set");
    g->Bitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, wp_ones);
    wp_m_bits(e, 6, 30, wp_ones, c, 1);
    g->DeleteLists(l, 1);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glWindowPos in lists");
    gls_check(e, "bitmaps at the compiled window positions");
}

const struct gls_scene gls_scenes_wpos[] = {
    { "wpos", "xyz", s_wp_xyz },
    { "wpos", "colors", s_wp_colors },
    { "wpos", "texcoords", s_wp_texcoords },
    { "wpos", "distance", s_wp_distance },
    { "wpos", "bitmap", s_wp_bitmap },
    { "wpos", "drawpixels", s_wp_drawpixels },
    { "wpos", "select", s_wp_select },
    { "wpos", "list", s_wp_list },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_wpos(struct gls *e)
{
    static const GLfloat def[4] = { 0.2f, 0.2f, 0.2f, 1.0f };
    e->gl.LightModelfv(GL_LIGHT_MODEL_AMBIENT, def);
    e->gl.Disable(GL_TEXTURE_GEN_S);
    e->gl.TexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    e->gl.MatrixMode(GL_TEXTURE);
    e->gl.LoadIdentity();
    e->gl.MatrixMode(GL_MODELVIEW);
    e->gl.Fogi(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);  /* an error where the fog coordinate is not offered:
                                                                * cleared */
}

/* ------------------------------------------------------------ mdraw */

static gl_pfn_MultiDrawArrays md_arrays(const struct gls *e)
{
    return e->gl.MultiDrawArrays ? e->gl.MultiDrawArrays : e->gl.MultiDrawArraysEXT;
}

static gl_pfn_MultiDrawElements md_elements(const struct gls *e)
{
    return e->gl.MultiDrawElements ? e->gl.MultiDrawElements : e->gl.MultiDrawElementsEXT;
}

static int md_offered(struct gls *e)
{
    return offered(e, md_arrays(e) && md_elements(e), "GL_EXT_multi_draw_arrays", "glMultiDrawArrays, glMultiDrawElements");
}

/* 12 cells (4 across, 3 up) of 10 x 10 pixels, each a strip of 4
 * vertices (x0, y0), (x1, y0), (x0, y1), (x1, y1) at vertex 4 i; the
 * colours of the palette, one a cell */
static GLfloat md_v[48][2];
static GLubyte md_c[48][4];

static void md_cell(int i, int *x0, int *y0)
{
    *x0 = 2 + (i % 4) * 15;
    *y0 = 2 + (i / 4) * 15;
}

static void md_setup(struct gls *e, int seed)
{
    const struct gls_gl *g = &e->gl;
    int i, k;
    for (i = 0; i < 12; i++) {
        int x0, y0;
        double c[4];
        GLubyte b[4];
        md_cell(i, &x0, &y0);
        md_v[4 * i][0] = (GLfloat)x0; md_v[4 * i][1] = (GLfloat)y0;
        md_v[4 * i + 1][0] = (GLfloat)(x0 + 10); md_v[4 * i + 1][1] = (GLfloat)y0;
        md_v[4 * i + 2][0] = (GLfloat)x0; md_v[4 * i + 2][1] = (GLfloat)(y0 + 10);
        md_v[4 * i + 3][0] = (GLfloat)(x0 + 10); md_v[4 * i + 3][1] = (GLfloat)(y0 + 10);
        gls_colour_of(i + seed, c, b);
        for (k = 0; k < 4; k++) {
            md_c[4 * i][k] = md_c[4 * i + 1][k] = md_c[4 * i + 2][k] = md_c[4 * i + 3][k] = b[k];
        }
    }
    g->VertexPointer(2, GL_FLOAT, 0, md_v);
    g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, md_c);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_COLOR_ARRAY);
    gls_clear_to(e, 0, 0, 0, 255);
}

/* cell i drawn in colour palette i + seed */
static void md_m_cell(struct gls *e, int i, int seed)
{
    int x0, y0;
    double c[4];
    GLubyte b[4];
    md_cell(i, &x0, &y0);
    gls_colour_of(i + seed, c, b);
    gls_m_rect(e, x0, y0, x0 + 10, y0 + 10, c);
}

static void md_done(struct gls *e, const char *what)
{
    e->gl.DisableClientState(GL_VERTEX_ARRAY);
    e->gl.DisableClientState(GL_COLOR_ARRAY);
    gls_expect_error(e, GL_NO_ERROR, "the multiple draws");
    gls_check(e, what);
}

static void s_md_arrays(struct gls *e)
{
    static const GLint first[4] = { 0, 8, 12, 4 };
    static const GLsizei count[4] = { 4, 4, 4, 4 };
    /* quads: the cells 4 .. 7 as quads of vertices 0, 1, 3, 2 */
    static GLfloat q[16][2];
    static const GLint qfirst[2] = { 0, 8 };
    static const GLsizei qcount[2] = { 8, 8 };
    int i;
    if (!md_offered(e)) return;
    md_setup(e, 1);
    /* strips: cells 0, 2, 3, 1 in one call; a joined strip would cover the gaps */
    md_arrays(e)(GL_TRIANGLE_STRIP, first, count, 4);
    for (i = 0; i < 4; i++) md_m_cell(e, i, 1);
    /* cells 8 .. 11 as triangle fans of 0, 1, 3, 2 through their own array */
    for (i = 0; i < 4; i++) {
        int x0, y0;
        md_cell(8 + i, &x0, &y0);
        q[4 * i][0] = (GLfloat)x0; q[4 * i][1] = (GLfloat)y0;
        q[4 * i + 1][0] = (GLfloat)(x0 + 10); q[4 * i + 1][1] = (GLfloat)y0;
        q[4 * i + 2][0] = (GLfloat)(x0 + 10); q[4 * i + 2][1] = (GLfloat)(y0 + 10);
        q[4 * i + 3][0] = (GLfloat)x0; q[4 * i + 3][1] = (GLfloat)(y0 + 10);
    }
    e->gl.VertexPointer(2, GL_FLOAT, 0, q);
    e->gl.ColorPointer(4, GL_UNSIGNED_BYTE, 0, md_c[32]);
    md_arrays(e)(GL_QUADS, qfirst, qcount, 2);
    for (i = 0; i < 4; i++) md_m_cell(e, 8 + i, 1);
    md_done(e, "four strips in one call, none joined; two ranges of two quads");
}

static void s_md_elements(struct gls *e)
{
    static const GLubyte ub[2][4] = { { 0, 1, 2, 3 }, { 8, 9, 10, 11 } };
    static const GLushort us[2][4] = { { 16, 17, 18, 19 }, { 28, 29, 30, 31 } };
    static const GLuint ui[3][4] = { { 32, 33, 34, 35 }, { 44, 45, 46, 47 }, { 4, 5, 6, 7 } };
    static const GLsizei count[3] = { 4, 4, 4 };
    const GLvoid *pu[2], *ps[2], *pi[3];
    if (!md_offered(e)) return;
    md_setup(e, 2);
    pu[0] = ub[0]; pu[1] = ub[1];
    ps[0] = us[0]; ps[1] = us[1];
    pi[0] = ui[0]; pi[1] = ui[1]; pi[2] = ui[2];
    md_elements(e)(GL_TRIANGLE_STRIP, count, GL_UNSIGNED_BYTE, pu, 2);
    md_elements(e)(GL_TRIANGLE_STRIP, count, GL_UNSIGNED_SHORT, ps, 2);
    md_elements(e)(GL_TRIANGLE_STRIP, count, GL_UNSIGNED_INT, pi, 3);
    md_m_cell(e, 0, 2); md_m_cell(e, 2, 2);
    md_m_cell(e, 4, 2); md_m_cell(e, 7, 2);
    md_m_cell(e, 8, 2); md_m_cell(e, 11, 2); md_m_cell(e, 1, 2);
    md_done(e, "strips of unsigned byte, short and int indices, none joined");
}

/* counts of 0 among the ranges (after one drawn, then first: Mesa's
 * llvmpipe draws nothing of a call whose first count is 0, gl-ref's
 * known), primcount 0 */
static void s_md_zero(struct gls *e)
{
    static const GLint first[4] = { 0, 4, 8, 12 };
    static const GLsizei count[4] = { 4, 0, 0, 4 }, count0[4] = { 0, 4, 0, 4 };
    static const GLubyte idx[2][4] = { { 20, 21, 22, 23 }, { 36, 37, 38, 39 } };
    static const GLsizei ecount[3] = { 4, 0, 0 }, ecount0[3] = { 0, 4, 0 };
    const GLvoid *pi[3];
    if (!md_offered(e)) return;
    md_setup(e, 3);
    md_arrays(e)(GL_TRIANGLE_STRIP, first, count, 4);
    md_arrays(e)(GL_TRIANGLE_STRIP, first + 1, count + 1, 0);
    pi[0] = idx[0]; pi[1] = idx[1]; pi[2] = idx[1];
    md_elements(e)(GL_TRIANGLE_STRIP, ecount, GL_UNSIGNED_BYTE, pi, 3);
    md_elements(e)(GL_TRIANGLE_STRIP, ecount, GL_UNSIGNED_BYTE, pi, 0);
    md_m_cell(e, 0, 3); md_m_cell(e, 3, 3); md_m_cell(e, 5, 3);
    gls_expect_error(e, GL_NO_ERROR, "the multiple draws");
    gls_check(e, "counts of 0 after a drawn range draw nothing, primcount 0 nothing, no error");
    gls_clear_to(e, 0, 0, 0, 255);
    md_arrays(e)(GL_TRIANGLE_STRIP, first, count0, 4);
    pi[0] = idx[0]; pi[1] = idx[1];
    md_elements(e)(GL_TRIANGLE_STRIP, ecount0, GL_UNSIGNED_BYTE, pi, 3);
    md_m_cell(e, 1, 3); md_m_cell(e, 3, 3); md_m_cell(e, 9, 3);
    md_done(e, "a first count of 0: the other ranges drawn");
}

static void s_md_locked(struct gls *e)
{
    static const GLint first[3] = { 4, 20, 40 };
    static const GLsizei count[3] = { 4, 4, 4 };
    static const GLushort idx[2][4] = { { 12, 13, 14, 15 }, { 36, 37, 38, 39 } };
    static const GLsizei ecount[2] = { 4, 4 };
    const GLvoid *pi[2];
    if (!md_offered(e)) return;
    if (!e->ext.LockArraysEXT || !e->ext.UnlockArraysEXT) {
        gls_note(e, "not offered: GL_EXT_compiled_vertex_array");
        return;
    }
    md_setup(e, 4);
    pi[0] = idx[0]; pi[1] = idx[1];
    e->ext.LockArraysEXT(0, 48);
    md_arrays(e)(GL_TRIANGLE_STRIP, first, count, 3);
    md_elements(e)(GL_TRIANGLE_STRIP, ecount, GL_UNSIGNED_SHORT, pi, 2);
    md_arrays(e)(GL_TRIANGLE_STRIP, first, count, 1);    /* again from the lock's copy */
    e->ext.UnlockArraysEXT();
    md_m_cell(e, 1, 4); md_m_cell(e, 5, 4); md_m_cell(e, 10, 4);
    md_m_cell(e, 3, 4); md_m_cell(e, 9, 4);
    md_done(e, "multiple draws of locked arrays");
}

static void s_md_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLint first[2] = { 0, 12 };
    static const GLsizei count[2] = { 4, 4 };
    static const GLubyte idx[2][4] = { { 24, 25, 26, 27 }, { 40, 41, 42, 43 } };
    static const GLsizei ecount[2] = { 4, 4 };
    const GLvoid *pi[2];
    GLuint l = 1405;
    int k;
    if (!md_offered(e)) return;
    md_setup(e, 5);
    pi[0] = idx[0]; pi[1] = idx[1];
    g->NewList(l, GL_COMPILE);
    md_arrays(e)(GL_TRIANGLE_STRIP, first, count, 2);
    md_elements(e)(GL_TRIANGLE_STRIP, ecount, GL_UNSIGNED_BYTE, pi, 2);
    g->EndList();
    gls_check(e, "GL_COMPILE draws nothing");
    /* the arrays changed after the compile: the list has their old values */
    for (k = 0; k < 48 * 4; k++) md_c[k / 4][k % 4] = (GLubyte)(255 - md_c[k / 4][k % 4]);
    g->CallList(l);
    md_m_cell(e, 0, 5); md_m_cell(e, 3, 5); md_m_cell(e, 6, 5); md_m_cell(e, 10, 5);
    g->DisableClientState(GL_VERTEX_ARRAY);
    g->CallList(l);                     /* drawn without the arrays enabled */
    g->DeleteLists(l, 1);
    md_done(e, "the list draws the arrays' values of its compile");
}

static void s_md_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLint first[1] = { 0 };
    static const GLsizei count[1] = { 4 };
    static const GLubyte idx[4] = { 0, 1, 2, 3 };
    const GLvoid *pi[1];
    if (!md_offered(e)) return;
    md_setup(e, 6);
    pi[0] = idx;
    md_arrays(e)(GL_TRIANGLE_STRIP, first, count, -1);
    gls_expect_error(e, GL_INVALID_VALUE, "glMultiDrawArrays: primcount -1");
    md_elements(e)(GL_TRIANGLE_STRIP, count, GL_UNSIGNED_BYTE, pi, -1);
    gls_expect_error(e, GL_INVALID_VALUE, "glMultiDrawElements: primcount -1");
    md_arrays(e)(0x1234, first, count, 1);         /* (GL_POLYGON + 1 is a later version's mode) */
    gls_expect_error(e, GL_INVALID_ENUM, "glMultiDrawArrays: no mode");
    md_elements(e)(0x1234, count, GL_UNSIGNED_BYTE, pi, 1);
    gls_expect_error(e, GL_INVALID_ENUM, "glMultiDrawElements: no mode");
    md_elements(e)(GL_TRIANGLE_STRIP, count, GL_FLOAT, pi, 1);
    gls_expect_error(e, GL_INVALID_ENUM, "glMultiDrawElements: GL_FLOAT indices");
    g->Begin(GL_POINTS);
    md_arrays(e)(GL_TRIANGLE_STRIP, first, count, 1);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glMultiDrawArrays between glBegin and glEnd");
    g->Begin(GL_POINTS);
    md_elements(e)(GL_TRIANGLE_STRIP, count, GL_UNSIGNED_BYTE, pi, 1);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glMultiDrawElements between glBegin and glEnd");
    md_done(e, "the refused calls drew nothing");
}

const struct gls_scene gls_scenes_mdraw[] = {
    { "mdraw", "arrays", s_md_arrays },
    { "mdraw", "elements", s_md_elements },
    { "mdraw", "zero-counts", s_md_zero },
    { "mdraw", "locked", s_md_locked },
    { "mdraw", "list", s_md_list },
    { "mdraw", "errors", s_md_errors },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_mdraw(struct gls *e)
{
    e->gl.DisableClientState(GL_VERTEX_ARRAY);
    e->gl.DisableClientState(GL_COLOR_ARRAY);
}
