/* SPDX-License-Identifier: MIT */
/*
 * scenes_msaa.c - the scenes of the multisample pixel formats
 * (docs/history/plans/msaa-plan.md section 5; GL 1.3 3.2.1, 3.3-3.5's multisample
 * rasterization, 4.1.3, 4.2.3, 4.3, ARB_multisample): the group `msaa`,
 * walked after s3tc.
 *
 * The scenes run on every drawable and judge by what GL says for it:
 * sample buffers GL sees (gls.app_ms: gl-ref's multisample objects,
 * gl-gpu's msaa configurations, gltest's msaa windows) with gls.ms
 * samples at gls.pos (scenes_int.h's gls_ms_off), the tab's forced FSAA
 * below GL (gls.ms alone: GL_MULTISAMPLE and the sample operations have no
 * effect, the primitives are rasterized by samples all the same), or one
 * sample. A primitive is rasterized by samples when the drawable has more
 * than one and, with sample buffers GL sees, GL_MULTISAMPLE is on (3.2.1);
 * then its model covers each sample (gls_m_cover), else whole pixels by
 * their centres (every sample alike, gls_m_set). 4.1.3's operations
 * (alpha to coverage, alpha to one, the coverage mask) apply only with
 * sample buffers and GL_MULTISAMPLE on.
 *
 *   buffers          GL_SAMPLE_BUFFERS and GL_SAMPLES as the drawable has them
 *   enable           a triangle with GL_MULTISAMPLE on (edges by samples) and off (by centres)
 *   toggle           on, off and on again between the draws of one frame
 *   coverage         glSampleCoverage(k/N and between) on interior pixels: floor(v N) of N samples (P-D8)
 *   coverage-invert  ... inverted: the others
 *   coverage-off     GL_SAMPLE_COVERAGE with GL_MULTISAMPLE off: no effect
 *   alpha-coverage   an alpha ramp under GL_SAMPLE_ALPHA_TO_COVERAGE: none at 0, all at 1, monotone,
 *                    each region's mean within 1/N of alpha
 *   alpha-one        GL_SAMPLE_ALPHA_TO_ONE: the alpha written is 1 (destination alpha), the colour kept
 *   alpha-off        both with GL_MULTISAMPLE off: no effect
 *   smooth           smoothing ignored while rasterizing by samples, taken otherwise
 *   points           sizes 1 to 4 by samples (the point's square) and by centres (GL's aliased square)
 *   lines            width 1: the samples inside the segment's rectangle, and the diamond-exit pixels
 *   clear            the coverage mask and alpha to coverage do not reach glClear (4.2.3), a masked stencil clear
 *                    included
 *   read             colour, depth and stencil read after a draw by samples and one by centres
 *   copypix          glCopyPixels copies the resolved pixels into every sample
 *   copytex          glCopyTexImage2D takes the resolved pixels
 *   drawpix          glDrawPixels writes every sample; under the coverage mask its share (4.1.3)
 *   attrib           GL_MULTISAMPLE_BIT and GL_ENABLE_BIT bring the multisample state back
 *   list             glSampleCoverage (and glSampleCoverageARB) compiled into a list
 *   wins             the edges show the drawable's own samples (a 2x format under the tab's 8x: 2)
 *
 * Known: glDrawPixels under a fractional zoom gives every sample of a pixel
 * the group at its centre (P-D11), not the group whose zoomed rectangle
 * holds the sample (3.6.6); this file zooms by integers only, and gl-ref
 * knows drawpix/zoom's difference. Points rasterized by samples cover the
 * samples inside the point's square (the D3D rule, docs/hw/3d.md "In
 * OpenGL"), where GL 1.3 3.3.2 says a circle; Mesa's llvmpipe draws the
 * square as well.
 */
#include "scenes_int.h"

#define EDGE 0.05                       /* as scenes.c: closer to an edge is not judged */
#define NMAX 8

/* ------------------------------------------------------------ the rules */

/* the drawable has sample buffers GL sees */
static int has_sb(const struct gls *e)
{
    return e->app_ms && gls_ms_n() > 1;
}

/* a primitive drawn with GL_MULTISAMPLE `on` is rasterized by samples */
static int by_samples(const struct gls *e, int on)
{
    return gls_ms_n() > 1 && (!e->app_ms || on);
}

/* 4.1.3 applies */
static int ops(const struct gls *e, int on)
{
    return has_sb(e) && on;
}

/* P-D8 (Mesa st_atom_msaa.c): the lowest floor(v N) samples, the others inverted */
static unsigned cov_mask(int n, double v, int inv)
{
    unsigned k = (unsigned)(v * n), m = (1u << k) - 1u;
    return (inv ? ~m : m) & ((1u << n) - 1u);
}

static double absd(double v) { return v < 0 ? -v : v; }

static double sqr_root(double v)
{
    double s = v > 1 ? v : 1;
    int n;
    if (v <= 0) return 0;
    for (n = 0; n < 60; n++) s = 0.5 * (s + v / s);
    return s;
}

/* ------------------------------------------------------------ shapes: signed distance, positive inside */

struct shape {
    int kind;                           /* 0 triangle, 1 rectangle, 2 segment of width w, 3 square of side w */
    double v[3][2];
    double w;
};

static double dist_of(const struct shape *p, double x, double y)
{
    double d = 1e9;
    int k;
    switch (p->kind) {
    case 0: {
        double area = (p->v[1][0] - p->v[0][0]) * (p->v[2][1] - p->v[0][1]) -
                      (p->v[2][0] - p->v[0][0]) * (p->v[1][1] - p->v[0][1]);
        for (k = 0; k < 3; k++) {
            const double *a = p->v[k], *b = p->v[(k + 1) % 3];
            double ex = b[0] - a[0], ey = b[1] - a[1], l = sqr_root(ex * ex + ey * ey);
            double s = (ex * (y - a[1]) - ey * (x - a[0])) / l;
            if (area < 0) s = -s;
            if (s < d) d = s;
        }
        return d;
    }
    case 1:
        d = x - p->v[0][0];
        if (p->v[1][0] - x < d) d = p->v[1][0] - x;
        if (y - p->v[0][1] < d) d = y - p->v[0][1];
        if (p->v[1][1] - y < d) d = p->v[1][1] - y;
        return d;
    case 2: {
        double dx = p->v[1][0] - p->v[0][0], dy = p->v[1][1] - p->v[0][1], len = sqr_root(dx * dx + dy * dy);
        double qx = x - p->v[0][0], qy = y - p->v[0][1], along = (qx * dx + qy * dy) / len;
        double across = absd(qx * -dy + qy * dx) / len;
        d = along;
        if (len - along < d) d = len - along;
        if (p->w * 0.5 - across < d) d = p->w * 0.5 - across;
        return d;
    }
    default:
        d = p->w * 0.5 - absd(x - p->v[0][0]);
        if (p->w * 0.5 - absd(y - p->v[0][1]) < d) d = p->w * 0.5 - absd(y - p->v[0][1]);
        return d;
    }
}

/* the model of shape p drawn in colour c: by samples (each sample at
 * gls_ms_off, those outside `mask` left as they are) or by the pixels'
 * centres (every sample alike); pixels with a sample (a centre) within
 * EDGE of an edge are not judged */
static void m_shape(struct gls *e, const struct shape *p, const double c[4], int samples, unsigned mask)
{
    int x, y, s, n = gls_ms_n();
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            if (samples && n > 1) {
                double ds[NMAX];
                for (s = 0; s < n; s++) {
                    ds[s] = dist_of(p, x + gls_ms_off[s][0], y + gls_ms_off[s][1]);
                    if (!((mask >> s) & 1u) && ds[s] > -EDGE) ds[s] = -1.0;
                }
                gls_m_cover(e, x, y, ds, c, 1);
            } else {
                double d = dist_of(p, x + 0.5, y + 0.5);
                if (d > EDGE) gls_m_set(e, x, y, c, 1);
                else if (d > -EDGE) gls_m_dc(e, x, y);
            }
        }
}

/* k of the pixel's samples (whichever) in c over the model's b: the
 * pixel's want when the samples' identity does not matter (a uniform
 * pixel's colour, an interior pixel under a mask) */
static void m_share(struct gls *e, int x, int y, const double c[4], unsigned mask)
{
    double ds[NMAX];
    int s, n = gls_ms_n();
    if (n <= 1) {
        if (mask & 1u) gls_m_set(e, x, y, c, 1);
        return;
    }
    for (s = 0; s < n; s++) ds[s] = (mask >> s) & 1u ? 1.0 : -1.0;
    gls_m_cover(e, x, y, ds, c, 1);
}

static void colour(int i, double c[4], GLubyte b[4])
{
    gls_colour_of(i, c, b);
}

static void tri(struct gls *e, const struct shape *p)
{
    int k;
    e->gl.Begin(GL_TRIANGLES);
    for (k = 0; k < 3; k++) gls_vtx(e, p->v[k][0], p->v[k][1]);
    e->gl.End();
}

static struct shape mk_tri(double ax, double ay, double bx, double by, double cx, double cy)
{
    struct shape p;
    p.kind = 0;
    p.v[0][0] = ax; p.v[0][1] = ay;
    p.v[1][0] = bx; p.v[1][1] = by;
    p.v[2][0] = cx; p.v[2][1] = cy;
    p.w = 0;
    return p;
}

static struct shape mk_rect(double x0, double y0, double x1, double y1)
{
    struct shape p;
    p.kind = 1;
    p.v[0][0] = x0; p.v[0][1] = y0;
    p.v[1][0] = x1; p.v[1][1] = y1;
    p.v[2][0] = p.v[2][1] = 0;
    p.w = 0;
    return p;
}

static int need13(struct gls *e)
{
    if (!gls_core(e, 13)) return 0;
    if (!e->gl.SampleCoverage) {
        gls_say(e, 0, "glSampleCoverage", "no entry at GL 1.3");
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------ msaa/buffers */

static void s_buffers(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint sb = -1, sn = -1, sb2 = -1, sn2 = -1;
    GLboolean b = 2;
    GLfloat f = -1.0f;
    int want_sb = has_sb(e), want_n = want_sb ? gls_ms_n() : 0;
    if (!gls_core(e, 13)) return;
    g->GetIntegerv(GL_SAMPLE_BUFFERS, &sb);
    g->GetIntegerv(GL_SAMPLES, &sn);
    gls_say(e, sb == want_sb && sn == want_n, "GL_SAMPLE_BUFFERS, GL_SAMPLES", "%d, %d (want %d, %d; %d samples a pixel%s)",
            sb, sn, want_sb, want_n, gls_ms_n(), e->app_ms ? ", the pixel format's" : gls_ms_n() > 1 ? ", forced" : "");
    g->GetBooleanv(GL_SAMPLE_BUFFERS, &b);
    g->GetFloatv(GL_SAMPLES, &f);
    g->Disable(GL_MULTISAMPLE);
    g->GetIntegerv(GL_SAMPLE_BUFFERS, &sb2);
    g->GetIntegerv(GL_SAMPLES, &sn2);
    g->Enable(GL_MULTISAMPLE);
    gls_say(e, b == (want_sb ? GL_TRUE : GL_FALSE) && f == (GLfloat)want_n && sb2 == sb && sn2 == sn,
            "as boolean and float, and with GL_MULTISAMPLE off", "%d, %d/10; %d, %d", b, (int)(f * 10), sb2, sn2);
}

/* ------------------------------------------------------------ msaa/enable, toggle, wins */

/* the scene's triangles: edges at slopes that see every count of samples */
static struct shape tri_a(void) { return mk_tri(2.0625, 2.5, 30.5625, 2.5, 2.0625, 23.5); }
static struct shape tri_b(void) { return mk_tri(33.3125, 3.75, 61.4375, 2.25, 47.0625, 44.6875); }

static void s_enable(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct shape a = tri_a(), b = tri_b();
    double c[4];
    GLubyte cb[4];
    int on;
    if (!gls_core(e, 13)) return;
    for (on = 1; on >= 0; on--) {
        gls_clear_to(e, 32, 64, 96, 255);
        colour(on ? 2 : 4, c, cb);
        if (!on) g->Disable(GL_MULTISAMPLE);
        gls_col(e, cb);
        tri(e, &a);
        tri(e, &b);
        g->Enable(GL_MULTISAMPLE);
        m_shape(e, &a, c, by_samples(e, on), ~0u);
        m_shape(e, &b, c, by_samples(e, on), ~0u);
        gls_check(e, on ? "GL_MULTISAMPLE on: by samples" : (e->app_ms ? "GL_MULTISAMPLE off: by centres"
                                                                       : "GL_MULTISAMPLE off: no change without sample buffers"));
    }
}

static void s_toggle(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct shape a = tri_a(), b = tri_b(), r = mk_rect(3.3, 27.4, 29.6, 45.2);
    double c[4];
    GLubyte cb[4];
    if (!gls_core(e, 13)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    colour(1, c, cb);
    gls_col(e, cb);
    tri(e, &a);                         /* on */
    g->Disable(GL_MULTISAMPLE);
    colour(3, c, cb);
    gls_col(e, cb);
    tri(e, &b);                         /* off */
    g->Enable(GL_MULTISAMPLE);
    colour(5, c, cb);
    gls_col(e, cb);
    g->Rectf(3.3f, 27.4f, 29.6f, 45.2f);  /* on again */
    colour(1, c, cb);
    m_shape(e, &a, c, by_samples(e, 1), ~0u);
    colour(3, c, cb);
    m_shape(e, &b, c, by_samples(e, 0), ~0u);
    colour(5, c, cb);
    m_shape(e, &r, c, by_samples(e, 1), ~0u);
    gls_check(e, "on, off, on between the draws of one frame");
}

/* the edge pixels show the drawable's own sample count: every pixel a mix
 * of k of n samples, n the GL_SAMPLES of a format's drawable (gls.ms) */
static void s_wins(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct shape a = tri_a();
    int x, y, n = gls_ms_n(), bad = 0, mixes = 0, seen[NMAX + 1];
    GLint sn = 0;
    if (!gls_core(e, 13)) return;
    for (x = 0; x <= NMAX; x++) seen[x] = 0;
    g->GetIntegerv(GL_SAMPLES, &sn);
    gls_clear_to(e, 0, 0, 0, 255);
    g->Color4ub(255, 255, 255, 255);
    tri(e, &a);
    gls_read_all(e);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            int v = gls_got[(y * e->w + x) * 4 + 1], k, best = 0, bd = 999;   /* green: 6 bits at 16 bpp */
            for (k = 0; k <= n; k++) {
                int want = (gls_qdraw(1.0, gls_bits_of(e, 1)) * k + n / 2) / n, d = v - want;
                if (d < 0) d = -d;
                if (d < bd) { bd = d; best = k; }
            }
            if (bd > (gls_bits_of(e, 1) < 8 ? 6 : 3)) bad++;
            else seen[best] = 1;
        }
    for (x = 1; x < n; x++) mixes += seen[x];
    gls_say(e, bad == 0 && (n == 1 || mixes > 0) && (!e->app_ms || sn == n), "the edges show the drawable's samples",
            "%d pixels between the %d levels of %d samples, %d mixes seen; GL_SAMPLES %d", bad, n + 1, n, mixes, sn);
}

/* ------------------------------------------------------------ msaa/coverage, coverage-invert, coverage-off */

static void coverage_scene(struct gls *e, int inv, int on)
{
    const struct gls_gl *g = &e->gl;
    double c[4] = { 1, 1, 1, 1 };
    int k, n = gls_ms_n(), steps = 2 * (n > 1 ? n : 1), x, y;
    if (!need13(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    g->Color4ub(255, 255, 255, 255);
    g->Enable(GL_SAMPLE_COVERAGE);
    if (!on) g->Disable(GL_MULTISAMPLE);
    for (k = 0; k <= steps; k++) {      /* 0, 1/2N, 1/N, ... 1 on rectangles on pixel edges */
        double v = (double)k / steps;
        int x0 = 2 + (k % 6) * 10, y0 = 2 + (k / 6) * 10;
        unsigned m = ops(e, on) ? cov_mask(n, v, inv) : ~0u;
        g->SampleCoverage((GLclampf)v, (GLboolean)inv);
        g->Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)(x0 + 8), (GLfloat)(y0 + 8));
        for (y = y0; y < y0 + 8; y++)
            for (x = x0; x < x0 + 8; x++) m_share(e, x, y, c, m);
    }
    g->Disable(GL_SAMPLE_COVERAGE);
    g->Enable(GL_MULTISAMPLE);
    g->SampleCoverage(1.0f, GL_FALSE);
    gls_check(e, !on ? "GL_MULTISAMPLE off: no coverage" : !has_sb(e) ? "no sample buffers: no coverage"
                : inv ? "inverted: the samples above floor(v N)" : "floor(v N) of N samples");
}

static void s_coverage(struct gls *e) { coverage_scene(e, 0, 1); }
static void s_coverage_invert(struct gls *e) { coverage_scene(e, 1, 1); }
static void s_coverage_off(struct gls *e) { coverage_scene(e, 0, 0); }

/* ------------------------------------------------------------ msaa/alpha-coverage, alpha-one, alpha-off */

/* 17 regions of 6x4 pixels, alpha i/16: what a region covers on average,
 * read from red (white over black, no blending) */
static void s_alpha_coverage(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int i, x, y, n = gls_ms_n(), ends = 1, mono = 1, near = 1, full = 1, effect = ops(e, 1), first = -1, first_m = 0;
    double prev = -1, worst = 0;
    if (!gls_core(e, 13)) return;
    gls_clear_to(e, 0, 0, 0, 0);
    g->Enable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    for (i = 0; i <= 16; i++) {
        int x0 = 2 + (i % 8) * 7, y0 = 2 + (i / 8) * 6;
        g->Color4f(1.0f, 1.0f, 1.0f, (GLfloat)i / 16.0f);
        g->Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)(x0 + 6), (GLfloat)(y0 + 4));
    }
    g->Disable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    gls_read_all(e);
    for (i = 0; i <= 16; i++) {
        int x0 = 2 + (i % 8) * 7, y0 = 2 + (i / 8) * 6;
        double sum = 0, mean, a = i / 16.0, tol = 1.0 / (n > 1 ? n : 1) + 2.0 / 255.0;
        for (y = y0; y < y0 + 4; y++)
            for (x = x0; x < x0 + 6; x++) {
                int v = gls_got[(y * e->w + x) * 4];
                sum += v / 255.0;
                if (!effect && v < 250) full = 0;
            }
        mean = sum / 24.0;
        if (effect) {
            if ((i == 0 && mean > 1.0 / 255.0) || (i == 16 && mean < 1.0 - 2.0 / 255.0)) ends = 0;
            if (mean + 1e-9 < prev) mono = 0;
            if (absd(mean - a) > tol) {
                if (near) {
                    first = i;
                    first_m = (int)(mean * 1000 + 0.5);
                }
                near = 0;
            }
            if (absd(mean - a) > worst) worst = absd(mean - a);
        }
        prev = mean;
    }
    if (effect) {
        gls_say(e, ends, "none at alpha 0, all at alpha 1", "");
        gls_say(e, mono, "monotone in alpha", "");
        gls_say(e, near, "each region's mean within 1/N of alpha", "%d samples; worst %d/1000; first off: alpha %d/16 "
                "(%d/1000)", n, (int)(worst * 1000 + 0.5), first, first_m);
    } else {
        gls_say(e, full, "no effect without sample buffers", "every region full");
    }
}

static void alpha_one_scene(struct gls *e, int on)
{
    const struct gls_gl *g = &e->gl;
    int x, y, bad = 0, effect = ops(e, on), want_a;
    if (!gls_core(e, 13)) return;
    gls_clear_to(e, 0, 0, 0, 0);
    if (!on) {
        g->Disable(GL_MULTISAMPLE);
        g->Enable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    }
    g->Enable(GL_SAMPLE_ALPHA_TO_ONE);
    g->Color4ub(192, 128, 64, 64);      /* alpha 1/4 */
    g->Rectf(4.0f, 4.0f, 36.0f, 28.0f);
    g->Disable(GL_SAMPLE_ALPHA_TO_ONE);
    g->Disable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    g->Enable(GL_MULTISAMPLE);
    want_a = e->abits ? (effect ? 255 : 64) : 255;
    gls_read_all(e);
    for (y = 4; y < 28; y++)
        for (x = 4; x < 36; x++) {
            const GLubyte *p = &gls_got[(y * e->w + x) * 4];
            if (p[0] != (GLubyte)gls_qdraw(192 / 255.0, e->rbits) || p[1] != (GLubyte)gls_qdraw(128 / 255.0, e->gbits) ||
                p[2] != (GLubyte)gls_qdraw(64 / 255.0, e->bbits) || p[3] != want_a)
                bad++;
        }
    gls_say(e, bad == 0, effect ? "the alpha written is 1, the colour kept" : "no effect: alpha 1/4 written",
            "%d of %d pixels off (first: %d %d %d %d, alpha bits %d)", bad, 32 * 24, gls_got[(4 * e->w + 4) * 4],
            gls_got[(4 * e->w + 4) * 4 + 1], gls_got[(4 * e->w + 4) * 4 + 2], gls_got[(4 * e->w + 4) * 4 + 3], e->abits);
}

static void s_alpha_one(struct gls *e) { alpha_one_scene(e, 1); }
static void s_alpha_off(struct gls *e) { alpha_one_scene(e, 0); }

/* ------------------------------------------------------------ msaa/smooth */

/* the same primitive with its smoothing enable on and off: equal pictures
 * while rasterizing by samples (3.3.2, 3.4.4, 3.5.6), smoothed pixels
 * otherwise; drawn white with GL_SRC_ALPHA, GL_ONE over black */
static void s_smooth(struct gls *e)
{
    static GLubyte pic[2][GLS_MAX_W * GLS_MAX_H * 4];
    static const char *const nm[3] = { "line", "point", "polygon" };
    static const GLenum cap[3] = { GL_LINE_SMOOTH, GL_POINT_SMOOTH, GL_POLYGON_SMOOTH };
    const struct gls_gl *g = &e->gl;
    int k, on, sm, i, n = e->w * e->h * 4;
    if (!gls_core(e, 13)) return;
    for (k = 0; k < 3; k++)
        for (on = 1; on >= 0; on--) {
            int differ = 0, partial = 0, smoothing = !by_samples(e, on);
            for (sm = 0; sm < 2; sm++) {
                gls_clear_to(e, 0, 0, 0, 0);
                if (!on) g->Disable(GL_MULTISAMPLE);
                g->Enable(GL_BLEND);
                g->BlendFunc(GL_SRC_ALPHA, GL_ONE);
                g->Color4ub(255, 255, 255, 255);
                if (sm) g->Enable(cap[k]);
                if (k == 0) {
                    g->LineWidth(3.0f);
                    g->Begin(GL_LINES);
                    gls_vtx(e, 4.3, 5.1);
                    gls_vtx(e, 57.6, 38.7);
                    g->End();
                } else if (k == 1) {
                    g->PointSize(9.0f);
                    g->Begin(GL_POINTS);
                    gls_vtx(e, 20.3, 15.6);
                    gls_vtx(e, 43.7, 30.2);
                    g->End();
                } else {
                    g->Begin(GL_TRIANGLES);
                    gls_vtx(e, 6.3, 5.7);
                    gls_vtx(e, 54.6, 12.2);
                    gls_vtx(e, 21.1, 41.8);
                    g->End();
                }
                g->Disable(cap[k]);
                g->LineWidth(1.0f);
                g->PointSize(1.0f);
                g->Disable(GL_BLEND);
                g->BlendFunc(GL_ONE, GL_ZERO);
                g->Enable(GL_MULTISAMPLE);
                gls_read_all(e);
                for (i = 0; i < n; i++) pic[sm][i] = gls_got[i];
            }
            for (i = 0; i < n; i += 4) {
                int d = (int)pic[1][i] - (int)pic[0][i];
                if (d > 1 || d < -1) differ++;
                if (pic[1][i] > 8 && pic[1][i] < 247) partial++;
            }
            if (smoothing)
                gls_say(e, differ > 0 && partial > 0, nm[k], "%s: smoothed (%d pixels differ from the aliased one, %d in part)",
                        on ? "GL_MULTISAMPLE on, no sample buffers" : "GL_MULTISAMPLE off", differ, partial);
            else
                gls_say(e, differ == 0, nm[k], "%s: the smoothing enable ignored (%d pixels differ)",
                        on ? "by samples" : "GL_MULTISAMPLE off, forced FSAA", differ);
        }
}

/* ------------------------------------------------------------ msaa/points, lines */

static void s_points(struct gls *e)
{
    static const double pts[6][3] = { { 4.5, 4.5, 1 }, { 10.25, 4.5, 1 }, { 16.5, 4.75, 2 }, { 24.2, 6.3, 3 },
                                      { 36.3, 10.6, 4 }, { 50.5, 20.5, 3 } };
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte cb[4];
    int on, i;
    if (!gls_core(e, 13)) return;
    for (on = 1; on >= 0; on--) {
        gls_clear_to(e, 0, 0, 0, 255);
        colour(2, c, cb);
        gls_col(e, cb);
        if (!on) g->Disable(GL_MULTISAMPLE);
        for (i = 0; i < 6; i++) {
            struct shape p;
            g->PointSize((GLfloat)pts[i][2]);
            g->Begin(GL_POINTS);
            gls_vtx(e, pts[i][0], pts[i][1]);
            g->End();
            if (by_samples(e, on)) {
                p.kind = 3;
                p.v[0][0] = pts[i][0];
                p.v[0][1] = pts[i][1];
                p.w = pts[i][2];
                m_shape(e, &p, c, 1, ~0u);
            } else {                    /* GL 1.1 3.3: the aliased square of whole pixels */
                int w = (int)pts[i][2], x0, y0, x, y;
                if (w & 1) {
                    x0 = (int)pts[i][0] - (w - 1) / 2;
                    y0 = (int)pts[i][1] - (w - 1) / 2;
                } else {
                    x0 = (int)(pts[i][0] + 0.5) - w / 2;
                    y0 = (int)(pts[i][1] + 0.5) - w / 2;
                }
                for (y = y0; y < y0 + w; y++)
                    for (x = x0; x < x0 + w; x++) gls_m_set(e, x, y, c, 1);
            }
        }
        g->PointSize(1.0f);
        g->Enable(GL_MULTISAMPLE);
        gls_check(e, by_samples(e, on) ? "by samples: the point's square" : "by centres: GL's aliased squares");
    }
}

static void s_lines(struct gls *e)
{
    static const double ln[4][4] = { { 3.0, 10.3, 40.0, 10.3 }, { 44.3, 3.0, 44.3, 40.0 }, { 3.0, 20.6, 38.0, 31.4 },
                                     { 50.0, 42.2, 60.0, 42.2 } };
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte cb[4];
    int on, i;
    if (!gls_core(e, 13)) return;
    for (on = 1; on >= 0; on--) {
        gls_clear_to(e, 0, 0, 0, 255);
        colour(3, c, cb);
        gls_col(e, cb);
        if (!on) g->Disable(GL_MULTISAMPLE);
        g->Begin(GL_LINES);
        for (i = 0; i < 4; i++) {
            gls_vtx(e, ln[i][0], ln[i][1]);
            gls_vtx(e, ln[i][2], ln[i][3]);
        }
        g->End();
        g->Enable(GL_MULTISAMPLE);
        for (i = 0; i < 4; i++) {
            if (by_samples(e, on)) {    /* 3.4.4: the samples inside the rectangle of width 1, square ends */
                struct shape p;
                p.kind = 2;
                p.v[0][0] = ln[i][0]; p.v[0][1] = ln[i][1];
                p.v[1][0] = ln[i][2]; p.v[1][1] = ln[i][3];
                p.w = 1.0;
                m_shape(e, &p, c, 1, ~0u);
            } else if (i == 2) {        /* the sloped one: its pixels not judged (basic/lines judges them) */
                int x, y;
                for (y = 18; y < 34; y++)
                    for (x = 2; x < 40; x++) gls_m_dc(e, x, y);
            } else {                    /* 3.4.1 for these: the pixels whose centres lie between the end points */
                int x, y;
                if (ln[i][1] == ln[i][3]) {
                    for (x = (int)ln[i][0]; x < (int)ln[i][2]; x++) gls_m_set(e, x, (int)ln[i][1], c, 1);
                } else {
                    for (y = (int)ln[i][1]; y < (int)ln[i][3]; y++) gls_m_set(e, (int)ln[i][0], y, c, 1);
                }
            }
        }
        gls_check(e, by_samples(e, on) ? "by samples: the segments' rectangles" : "by centres: the diamond-exit pixels");
    }
}

/* ------------------------------------------------------------ msaa/clear */

static void s_clear(struct gls *e)
{
    static GLfloat zb[GLS_MAX_W * GLS_MAX_H];
    static GLubyte sb[GLS_MAX_W * GLS_MAX_H];
    const struct gls_gl *g = &e->gl;
    int i, n = e->w * e->h, zbad = 0, sbad = 0;
    if (!need13(e)) return;
    g->Enable(GL_SAMPLE_COVERAGE);
    g->SampleCoverage(0.5f, GL_TRUE);
    g->Enable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    gls_clear_to(e, 64, 128, 32, 0);    /* alpha 0: alpha to coverage would cover nothing */
    g->ClearDepth(0.375);
    g->ClearStencil(0x5a);
    g->Clear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    g->StencilMask(0x0f);
    g->ClearStencil(0xa5);
    g->Clear(GL_STENCIL_BUFFER_BIT);    /* the masked clear: a quad (clear.c) */
    g->StencilMask(~0u);
    g->Disable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    gls_check(e, "the colour clear in every sample under the coverage mask and alpha to coverage");
    g->Disable(GL_SAMPLE_COVERAGE);
    g->SampleCoverage(1.0f, GL_FALSE);
    if (e->dbits) {
        for (i = 0; i < n; i++) zb[i] = -7.0f;
        g->ReadPixels(0, 0, e->w, e->h, GL_DEPTH_COMPONENT, GL_FLOAT, zb);
        for (i = 0; i < n; i++)
            if (absd(zb[i] - 0.375) > 1e-6) zbad++;
        gls_say(e, zbad == 0, "the depth clear in every sample", "%d of %d depths off the mean 0.375", zbad, n);
    }
    if (e->sbits) {
        for (i = 0; i < n; i++) sb[i] = 0xcd;
        g->PixelStorei(GL_PACK_ALIGNMENT, 1);
        g->ReadPixels(0, 0, e->w, e->h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sb);
        g->PixelStorei(GL_PACK_ALIGNMENT, 4);
        for (i = 0; i < n; i++)
            if (sb[i] != 0x55) sbad++;
        gls_say(e, sbad == 0, "the stencil clear and the masked one", "%d of %d indices not 0x55", sbad, n);
        /* every sample has 0x55: a draw where the stencil is 0x55 covers every sample */
        gls_clear_to(e, 0, 0, 0, 255);
        g->Enable(GL_STENCIL_TEST);
        g->StencilFunc(GL_EQUAL, 0x55, 0xff);
        g->Color4ub(255, 255, 255, 255);
        g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
        g->Disable(GL_STENCIL_TEST);
        {
            double c[4] = { 1, 1, 1, 1 };
            gls_m_fill(e, c);
        }
        gls_check(e, "the stencil 0x55 in every sample (GL_EQUAL passes everywhere)");
    }
}

/* ------------------------------------------------------------ msaa/read */

static void s_read(struct gls *e)
{
    static GLfloat zb[GLS_MAX_W * GLS_MAX_H];
    static GLubyte sb[GLS_MAX_W * GLS_MAX_H];
    const struct gls_gl *g = &e->gl;
    const double ex = 20.0 + 9.0 / 32.0, z0 = 0.25;
    int on, x, y, s, n = gls_ms_n(), k = 0, zbad, sbad, bx = 0, by = 0;
    if (!gls_core(e, 13)) return;
    for (s = 0; s < n; s++) if ((n > 1 ? gls_ms_off[s][0] : 0.5) < 9.0 / 32.0) k++;
    for (on = 1; on >= 0; on--) {
        int bys = by_samples(e, on), kk = bys ? k : (0.5 < 9.0 / 32.0 ? n : 0), centre;
        double best = 9.0;
        struct shape r = mk_rect(0.0, 0.0, ex, (double)e->h);
        double c[4] = { 1, 1, 1, 1 };
        /* the centremost sample (fb.c: stencil reads it) */
        for (centre = 0, s = 0; s < n; s++) {
            double ox = n > 1 ? gls_ms_off[s][0] : 0.5, oy = n > 1 ? gls_ms_off[s][1] : 0.5;
            double d = (ox - 0.5) * (ox - 0.5) + (oy - 0.5) * (oy - 0.5);
            if (d < best - 1e-9) { best = d; centre = s; }
        }
        gls_clear_to(e, 0, 0, 0, 255);
        g->ClearDepth(1.0);
        g->ClearStencil(0);
        g->Clear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        gls_zs_projection(e);
        g->Enable(GL_DEPTH_TEST);
        g->DepthFunc(GL_ALWAYS);
        g->Enable(GL_STENCIL_TEST);
        g->StencilFunc(GL_ALWAYS, 1, 0xff);
        g->StencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        if (!on) g->Disable(GL_MULTISAMPLE);
        g->Color4ub(255, 255, 255, 255);
        g->Begin(GL_QUADS);
        g->Vertex3f(0.0f, 0.0f, (GLfloat)(2.0 * z0 - 1.0));
        g->Vertex3f((GLfloat)ex, 0.0f, (GLfloat)(2.0 * z0 - 1.0));
        g->Vertex3f((GLfloat)ex, (GLfloat)e->h, (GLfloat)(2.0 * z0 - 1.0));
        g->Vertex3f(0.0f, (GLfloat)e->h, (GLfloat)(2.0 * z0 - 1.0));
        g->End();
        g->Enable(GL_MULTISAMPLE);
        g->Disable(GL_DEPTH_TEST);
        g->Disable(GL_STENCIL_TEST);
        m_shape(e, &r, c, bys, ~0u);
        gls_check(e, bys ? "colour: drawn by samples" : "colour: drawn by centres");
        zbad = sbad = 0;
        if (e->dbits) {
            for (s = 0; s < e->w * e->h; s++) zb[s] = -7.0f;
            g->ReadPixels(0, 0, e->w, e->h, GL_DEPTH_COMPONENT, GL_FLOAT, zb);
            for (y = 0; y < e->h; y++)
                for (x = 0; x < e->w; x++) {
                    double want = x < 20 ? z0 : x == 20 ? (kk * z0 + (n - kk) * 1.0) / n : 1.0;
                    if (absd(zb[y * e->w + x] - want) > 1e-5) {
                        if (!zbad) { bx = x; by = y; }
                        zbad++;
                    }
                }
            gls_say(e, zbad == 0, bys ? "depth: drawn by samples, the mean read" : "depth: drawn by centres",
                    "%d depths off (%d of %d samples left of the edge; first %d,%d)", zbad, kk, n, bx, by);
        }
        if (e->sbits) {
            int want20 = bys ? (n > 1 ? gls_ms_off[centre][0] : 0.5) < 9.0 / 32.0 : 0;
            for (s = 0; s < e->w * e->h; s++) sb[s] = 0xcd;
            g->PixelStorei(GL_PACK_ALIGNMENT, 1);
            g->ReadPixels(0, 0, e->w, e->h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sb);
            g->PixelStorei(GL_PACK_ALIGNMENT, 4);
            for (y = 0; y < e->h; y++)
                for (x = 0; x < e->w; x++)
                    if (sb[y * e->w + x] != (x < 20 ? 1 : x == 20 ? want20 : 0)) sbad++;
            gls_say(e, sbad == 0, bys ? "stencil: drawn by samples, the centremost read" : "stencil: drawn by centres",
                    "%d indices off", sbad);
        }
    }
}

/* ------------------------------------------------------------ msaa/copypix, copytex */

/* the resolved pixels of a region with edges, as read */
static void edge_picture(struct gls *e)
{
    struct shape a = tri_a();
    gls_clear_to(e, 32, 64, 96, 255);
    e->gl.Color4ub(224, 160, 32, 255);
    tri(e, &a);
}

static void s_copypix(struct gls *e)
{
    static GLubyte src[GLS_MAX_W * GLS_MAX_H * 4];
    const struct gls_gl *g = &e->gl;
    int x, y, k, bad = 0, w = 28, h = 22;
    if (!gls_core(e, 13)) return;
    edge_picture(e);
    gls_read_all(e);
    for (k = 0; k < e->w * e->h * 4; k++) src[k] = gls_got[k];
    g->RasterPos2i(33, 2);
    g->CopyPixels(2, 2, w, h, GL_COLOR);
    gls_read_all(e);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            for (k = 0; k < 4; k++)
                if (gls_got[((2 + y) * e->w + 33 + x) * 4 + k] != src[((2 + y) * e->w + 2 + x) * 4 + k]) {
                    bad++;
                    k = 4;
                }
    gls_say(e, bad == 0, "the copy is the resolved source in every sample", "%d of %d pixels differ", bad, w * h);
}

static void s_copytex(struct gls *e)
{
    static GLubyte src[GLS_MAX_W * GLS_MAX_H * 4];
    const struct gls_gl *g = &e->gl;
    GLuint t = 0;
    int x, y, k, bad = 0;
    if (!gls_core(e, 13)) return;
    edge_picture(e);
    gls_read_all(e);
    for (k = 0; k < e->w * e->h * 4; k++) src[k] = gls_got[k];
    g->GenTextures(1, &t);
    g->BindTexture(GL_TEXTURE_2D, t);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 16, 16, 0);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    g->Begin(GL_QUADS);                 /* on pixel edges: every sample its pixel's texel */
    g->TexCoord2f(0.0f, 0.0f); g->Vertex2f(40.0f, 20.0f);
    g->TexCoord2f(1.0f, 0.0f); g->Vertex2f(56.0f, 20.0f);
    g->TexCoord2f(1.0f, 1.0f); g->Vertex2f(56.0f, 36.0f);
    g->TexCoord2f(0.0f, 1.0f); g->Vertex2f(40.0f, 36.0f);
    g->End();
    g->Disable(GL_TEXTURE_2D);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &t);
    gls_read_all(e);
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++)
            for (k = 0; k < 3; k++)
                if (gls_got[((20 + y) * e->w + 40 + x) * 4 + k] != src[((2 + y) * e->w + 2 + x) * 4 + k]) {
                    bad++;
                    k = 3;
                }
    gls_say(e, bad == 0, "the texture holds the resolved pixels", "%d of 256 texels differ", bad);
}

/* ------------------------------------------------------------ msaa/drawpix */

static void s_drawpix(struct gls *e)
{
    static GLubyte img[16 * 8 * 4];
    const struct gls_gl *g = &e->gl;
    int x, y, k, n = gls_ms_n(), pass;
    if (!need13(e)) return;
    for (y = 0; y < 8; y++)
        for (x = 0; x < 16; x++) {
            GLubyte *p = &img[(y * 16 + x) * 4];
            p[0] = gls_pal[(x + y) % 6];
            p[1] = gls_pal[(x * 3 + y) % 6];
            p[2] = gls_pal[(x + 5 * y) % 6];
            p[3] = 255;
        }
    for (pass = 0; pass < 2; pass++) {  /* every sample; then under the coverage mask (4.1.3) */
        unsigned m = pass && has_sb(e) ? cov_mask(n, 0.5, 0) : ~0u;
        gls_clear_to(e, 0, 0, 0, 255);
        if (pass) {
            g->Enable(GL_SAMPLE_COVERAGE);
            g->SampleCoverage(0.5f, GL_FALSE);
        }
        g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        g->RasterPos2i(3, 4);
        g->DrawPixels(16, 8, GL_RGBA, GL_UNSIGNED_BYTE, img);
        g->PixelZoom(2.0f, 3.0f);
        g->RasterPos2i(24, 14);
        g->DrawPixels(16, 8, GL_RGBA, GL_UNSIGNED_BYTE, img);
        g->PixelZoom(1.0f, 1.0f);
        g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
        g->Disable(GL_SAMPLE_COVERAGE);
        g->SampleCoverage(1.0f, GL_FALSE);
        for (y = 0; y < 8; y++)
            for (x = 0; x < 16; x++) {
                double c[4];
                int zx, zy;
                for (k = 0; k < 4; k++) c[k] = img[(y * 16 + x) * 4 + k] / 255.0;
                m_share(e, 3 + x, 4 + y, c, m);
                for (zy = 0; zy < 3; zy++)
                    for (zx = 0; zx < 2; zx++) m_share(e, 24 + 2 * x + zx, 14 + 3 * y + zy, c, m);
            }
        gls_check(e, pass ? "under glSampleCoverage(0.5): its share of the samples" : "every sample, zoom 1 and 2 x 3");
    }
}

/* ------------------------------------------------------------ msaa/attrib, list */

/* a rectangle on pixel edges in white over black: k of N samples */
static void cov_rect(struct gls *e, int x0, int y0, unsigned m)
{
    double c[4] = { 1, 1, 1, 1 };
    int x, y;
    e->gl.Color4ub(255, 255, 255, 255);
    e->gl.Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)(x0 + 8), (GLfloat)(y0 + 8));
    for (y = y0; y < y0 + 8; y++)
        for (x = x0; x < x0 + 8; x++) m_share(e, x, y, c, m);
}

static void s_attrib(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int n = gls_ms_n();
    unsigned half = has_sb(e) ? cov_mask(n, 0.5, 0) : ~0u;
    if (!need13(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_SAMPLE_COVERAGE);
    g->SampleCoverage(0.5f, GL_FALSE);
    cov_rect(e, 2, 2, half);
    g->PushAttrib(GL_MULTISAMPLE_BIT);
    g->SampleCoverage(0.0f, GL_TRUE);
    g->Disable(GL_SAMPLE_COVERAGE);
    g->Disable(GL_MULTISAMPLE);
    cov_rect(e, 12, 2, ~0u);
    g->PopAttrib();
    cov_rect(e, 22, 2, half);           /* the coverage back from GL_MULTISAMPLE_BIT */
    g->PushAttrib(GL_ENABLE_BIT);
    g->Disable(GL_SAMPLE_COVERAGE);
    cov_rect(e, 32, 2, ~0u);
    g->PopAttrib();
    cov_rect(e, 42, 2, half);           /* ... and from GL_ENABLE_BIT */
    g->Disable(GL_SAMPLE_COVERAGE);
    g->SampleCoverage(1.0f, GL_FALSE);
    gls_check(e, "GL_MULTISAMPLE_BIT and GL_ENABLE_BIT popped: the coverage drawn again");
}

static void s_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int n = gls_ms_n(), arb;
    GLuint l;
    if (!need13(e)) return;
    for (arb = 0; arb < 2; arb++) {
        gl_pfn_SampleCoverage sc = arb ? (gl_pfn_SampleCoverage)g->SampleCoverageARB : g->SampleCoverage;
        if (!sc) {
            gls_note(e, "glSampleCoverageARB not given (GL_ARB_multisample's row)");
            continue;
        }
        gls_clear_to(e, 0, 0, 0, 255);
        g->Enable(GL_SAMPLE_COVERAGE);
        l = g->GenLists(1);
        g->NewList(l, GL_COMPILE);
        sc(0.25f, GL_TRUE);
        g->EndList();
        cov_rect(e, 2, 2, ~0u);         /* compiled, not run: coverage 1 */
        g->CallList(l);
        cov_rect(e, 12, 2, has_sb(e) ? cov_mask(n, 0.25, 1) : ~0u);
        g->DeleteLists(l, 1);
        g->Disable(GL_SAMPLE_COVERAGE);
        g->SampleCoverage(1.0f, GL_FALSE);
        gls_check(e, arb ? "glSampleCoverageARB compiled, then run" : "glSampleCoverage compiled, then run");
    }
}

const struct gls_scene gls_scenes_msaa[] = {
    { "msaa", "buffers", s_buffers },
    { "msaa", "enable", s_enable },
    { "msaa", "toggle", s_toggle },
    { "msaa", "coverage", s_coverage },
    { "msaa", "coverage-invert", s_coverage_invert },
    { "msaa", "coverage-off", s_coverage_off },
    { "msaa", "alpha-coverage", s_alpha_coverage },
    { "msaa", "alpha-one", s_alpha_one },
    { "msaa", "alpha-off", s_alpha_off },
    { "msaa", "smooth", s_smooth },
    { "msaa", "points", s_points },
    { "msaa", "lines", s_lines },
    { "msaa", "clear", s_clear },
    { "msaa", "read", s_read },
    { "msaa", "copypix", s_copypix },
    { "msaa", "copytex", s_copytex },
    { "msaa", "drawpix", s_drawpix },
    { "msaa", "attrib", s_attrib },
    { "msaa", "list", s_list },
    { "msaa", "wins", s_wins },
    { NULL, NULL, NULL },
};

/* what the msaa scenes change beyond scenes.c's reset and core13's (the
 * multisample enables and glSampleCoverage there): the zoom, the raster
 * position's use, the smoothing enables and sizes */
void gls_reset_msaa(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    g->Disable(GL_LINE_SMOOTH);
    g->Disable(GL_POINT_SMOOTH);
    g->Disable(GL_POLYGON_SMOOTH);
    g->LineWidth(1.0f);
    g->PointSize(1.0f);
    g->PixelZoom(1.0f, 1.0f);
}
