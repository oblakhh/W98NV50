/* SPDX-License-Identifier: MIT */
/*
 * scenes_point14.c - the scenes of GL 1.4's point parameters
 * (docs/history/plans/gl14-plan.md WP4, section 5; GL 1.4 3.3, appendix G.7):
 * `point14` (GL_ARB_point_parameters, GL_EXT_point_parameters).
 * Written against the GL API and judged against GL's rules (scenes_int.h).
 * A scene runs while its entries are given: the core ones while version 14
 * is in force, else the ARB or the EXT names (gls_bind_ext gives them while
 * a row is reported, or pending under GL_OPT_EXT_TEST in gl-gpu and
 * test_gl_scenes); refused while a name is in GL_EXTENSIONS or 1.4 is in
 * force: a FAIL; refused otherwise: "not offered" and no check.
 *
 * The model (3.3): derived size = clamp(size * sqrt(1 / (a + b d + c d^2)))
 * to [GL_POINT_SIZE_MIN, GL_POINT_SIZE_MAX] and then to the point range
 * (1..64, both kinds), in doubles, d the eye-coordinate distance of the
 * vertex; one sample: 3.3.1's aliased square of the derived size rounded
 * to the nearest integer (a size within 0.02 of x.5 may draw either way:
 * the pixels of only one of the two squares are not judged), smooth points
 * by their coverage against the disc; by samples (forced FSAA, a format's
 * samples with GL_MULTISAMPLE on): the samples inside the square of the
 * derived size (docs/hw/3d.md "In OpenGL"). Each point is drawn at a
 * window position of its own and an eye distance of its own by a narrow
 * frustum (glFrustum with |l|, |r|, |b|, |t| 0.01 of the near distance): its eye
 * coordinates lie along the direction of that window position, scaled to
 * the distance, so that the eye z is the distance within a factor of
 * 1.0001 (Mesa takes |z_eye|: gl-ref then agrees except where a scene asks
 * for the difference).
 *
 * - point14/atten: the linear, the quadratic, a mixed and Quake 2's
 *   attenuation (size 40, min 2, max 40, (0.01, 0, 0.01): tmp/gl14/wp0's
 *   reading) at eight distances each, from immediate mode, glDrawArrays
 *   and glDrawElements; the distance off the axis (a wide frustum: the
 *   eye distance, not |z_eye|) and of a vertex with w 2 (the eye point x /
 *   w); gl-ref's known: Mesa takes |z_eye| undivided.
 * - point14/rounding (the plan's H6): per-vertex sizes from 1 to 5 in
 *   eighths (attenuation (1, 0, 1e-20): the factor 1) against the same
 *   sizes through glPointSize alone: equal widths, 3.3.1's nearest integer
 *   away from x.5; the widths at x.5 noted.
 * - point14/clamp: GL_POINT_SIZE_MIN and _MAX on attenuated sizes, the
 *   range's 64 above a larger max, a min above 64, a max below 1.
 * - point14/default: attenuation (1, 0, 0) with min and max (the CPU's
 *   clamp, the POINT_SIZE method).
 * - point14/smooth: GL_POINT_SMOOTH on attenuated sizes, by coverage
 *   (gl-ref's known: llvmpipe's smooth points are aliased).
 * - point14/polygon-mode: triangles with GL_POINT on the front, on the
 *   back, a filled face beside an attenuating draw.
 * - point14/msaa: by samples and (with sample buffers) by centres with
 *   GL_MULTISAMPLE off; GL_POINT_FADE_THRESHOLD_SIZE above every derived
 *   size changes neither the width nor the alpha (the plan's D2).
 * - point14/state, attrib, list, errors: the four names' initial values,
 *   the f, fv, i, iv, ARB and EXT forms, GL_POINT_BIT, compiled commands,
 *   the refusals.
 *
 * No C runtime (gltest links none): the loops and the square root are the
 * scene's own.
 */
#include "scenes_int.h"

#define EDGE 0.05                       /* as scenes.c: closer to an edge is not judged */
#define ROWS "GL_ARB_point_parameters|GL_EXT_point_parameters"
#define NEAR 0.125                      /* the frustum's near plane: below the scenes' smallest distance, 1 */

static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

static double absd(double v) { return v < 0 ? -v : v; }

static double flo(double v)
{
    double t = (double)(long)v;
    return t > v ? t - 1.0 : t;
}

static double sqr_root(double v)
{
    double s = v > 1 ? v : 1;
    int n;
    if (v <= 0) return 0;
    for (n = 0; n < 60; n++) s = 0.5 * (s + v / s);
    return s;
}

/* 3.3.1: a width rounded to the nearest integer, at least 1 */
static int round_w(double w)
{
    int r = (int)(w + 0.5);
    return r < 1 ? 1 : r;
}

/* ------------------------------------------------------------ the entries */

static gl_pfn_PointParameterf p_f(const struct gls *e)
{
    return e->gl.PointParameterf ? e->gl.PointParameterf
         : e->gl.PointParameterfARB ? e->gl.PointParameterfARB : e->gl.PointParameterfEXT;
}

static gl_pfn_PointParameterfv p_fv(const struct gls *e)
{
    return e->gl.PointParameterfv ? e->gl.PointParameterfv
         : e->gl.PointParameterfvARB ? e->gl.PointParameterfvARB : e->gl.PointParameterfvEXT;
}

/* the entries are given; refused while 1.4 or a row is in force: a FAIL, else "not offered" */
static int offered(struct gls *e, const char *what)
{
    if (p_f(e) && p_fv(e)) return 1;
    if (e->core >= 14 || gls_has_ext(e, ROWS)) {
        gls_say(e, 0, what, "refused while %s is in force", e->core >= 14 ? "GL 1.4" : ROWS);
        return 0;
    }
    gls_note(e, "not offered: %s", ROWS);
    return 0;
}

/* the attenuation (a, b, c) and the size bounds */
static void p_set(struct gls *e, double a, double b, double c, double mn, double mx)
{
    GLfloat v[3];
    v[0] = (GLfloat)a;
    v[1] = (GLfloat)b;
    v[2] = (GLfloat)c;
    p_fv(e)(GL_POINT_DISTANCE_ATTENUATION, v);
    p_f(e)(GL_POINT_SIZE_MIN, (GLfloat)mn);
    p_f(e)(GL_POINT_SIZE_MAX, (GLfloat)mx);
}

/* GL_POINT_SIZE_MAX's initial value: the larger of the two ranges' tops
 * (1.4 table 6.12; gl/: 64, Mesa's: its own) */
static double p_top(struct gls *e)
{
    GLfloat r[2] = { 1, 1 }, a[2] = { 1, 1 };
    e->gl.GetFloatv(GL_POINT_SIZE_RANGE, r);
    if (e->core >= 12) e->gl.GetFloatv(GL_ALIASED_POINT_SIZE_RANGE, a);
    return r[1] > a[1] ? r[1] : a[1];
}

static void p_initial(struct gls *e)
{
    if (!p_f(e) || !p_fv(e)) return;
    p_set(e, 1, 0, 0, 0, p_top(e));
    p_f(e)(GL_POINT_FADE_THRESHOLD_SIZE, 1.0f);
}

/* ------------------------------------------------------------ the model */

/* 3.3's derived size (lo, hi: min and max; then the range 1..64) */
struct patt { double size, a, b, c, lo, hi; };

static double derived(const struct patt *p, double d)
{
    double q = p->a + p->b * d + p->c * d * d, s = q > 0 ? p->size * sqr_root(1.0 / q) : 1e30;
    double lo = p->lo < 1 ? 1 : p->lo > 64 ? 64 : p->lo, hi = p->hi < 1 ? 1 : p->hi > 64 ? 64 : p->hi;
    if (s < lo) s = lo;
    if (s > hi) s = hi;
    return s;
}

/* the lower left pixel of 3.3.1's square of width w at (x, y) */
static void corner(int w, double x, double y, int *x0, int *y0)
{
    *x0 = (w & 1) ? (int)flo(x) - (w - 1) / 2 : (int)flo(x + 0.5) - w / 2;
    *y0 = (w & 1) ? (int)flo(y) - (w - 1) / 2 : (int)flo(y + 0.5) - w / 2;
}

/* a point of derived size `size` at window (x, y), colour c */
static void m_pt(struct gls *e, double x, double y, double size, const double *c)
{
    int ms = gls_ms_n(), i, j, k;
    if (ms > 1) {                       /* by samples: the samples inside the square of the size */
        double hs = size * 0.5;
        for (j = (int)flo(y - hs) - 1; j <= (int)flo(y + hs) + 1; j++)
            for (i = (int)flo(x - hs) - 1; i <= (int)flo(x + hs) + 1; i++) {
                double ds[16];
                for (k = 0; k < ms; k++) {
                    double dx = hs - absd(i + gls_ms_off[k][0] - x), dy = hs - absd(j + gls_ms_off[k][1] - y);
                    ds[k] = dx < dy ? dx : dy;
                }
                gls_m_cover(e, i, j, ds, c, 1);
            }
        return;
    }
    {
        double f = size - flo(size);
        int wa = round_w(size), wb = wa, xa, ya, xb, yb;
        if (f > 0.48 && f < 0.52) {     /* either rounding: only both squares' pixels judged */
            wa = (int)flo(size);
            if (wa < 1) wa = 1;
            wb = wa + 1;
        }
        corner(wa, x, y, &xa, &ya);
        corner(wb, x, y, &xb, &yb);
        for (j = (ya < yb ? ya : yb); j < (ya + wa > yb + wb ? ya + wa : yb + wb); j++)
            for (i = (xa < xb ? xa : xb); i < (xa + wa > xb + wb ? xa + wa : xb + wb); i++) {
                int ina = i >= xa && i < xa + wa && j >= ya && j < ya + wa;
                int inb = i >= xb && i < xb + wb && j >= yb && j < yb + wb;
                if (ina && inb) gls_m_set(e, i, j, c, 1);
                else if (ina || inb) gls_m_dc(e, i, j);
            }
    }
}

/* ------------------------------------------------------------ placing points */

/* The frustum (l, r, b, t of k at a distance of 1: k NEAR at the near
 * plane, far 4000) and the eye point at window (x, y) and eye distance d;
 * k: 0.01 the narrow frustum, 1 the wide one; w: the vertex's w (the eye
 * coordinates times w) */
static void frustum(struct gls *e, double k)
{
    e->gl.MatrixMode(GL_PROJECTION);
    e->gl.LoadIdentity();
    e->gl.Frustum(-k * NEAR, k * NEAR, -k * NEAR, k * NEAR, NEAR, 4000.0);
    e->gl.MatrixMode(GL_MODELVIEW);
    e->gl.LoadIdentity();
}

static void eye_of(const struct gls *e, double k, double x, double y, double d, double w, GLfloat *o)
{
    double u = -k + 2.0 * k * x / e->w, v = -k + 2.0 * k * y / e->h, s = d / sqr_root(1.0 + u * u + v * v);
    o[0] = (GLfloat)(u * s * w);
    o[1] = (GLfloat)(v * s * w);
    o[2] = (GLfloat)(-s * w);
    o[3] = (GLfloat)w;
}

/* |z_eye| of that point (Mesa's distance) */
static double z_of(const struct gls *e, double k, double x, double y, double d)
{
    double u = -k + 2.0 * k * x / e->w, v = -k + 2.0 * k * y / e->h;
    return d / sqr_root(1.0 + u * u + v * v);
}

/* the scenes' orthographic projection back */
static void ortho(struct gls *e)
{
    e->gl.MatrixMode(GL_PROJECTION);
    e->gl.LoadIdentity();
    e->gl.Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
    e->gl.MatrixMode(GL_MODELVIEW);
    e->gl.LoadIdentity();
}

/* one point at window (x, y), distance d, with the vertex's w; in the
 * picture if it fits (pt: the attenuation of the draw) */
static void a_point(struct gls *e, const struct patt *pt, double k, double x, double y, double d, double w,
                    double md, const double *c)
{
    GLfloat v[4];
    eye_of(e, k, x, y, d, w, v);
    e->gl.Begin(GL_POINTS);
    e->gl.Vertex4f(v[0], v[1], v[2], v[3]);
    e->gl.End();
    m_pt(e, x, y, derived(pt, md), c);
}

static void p_begin(struct gls *e, const struct patt *pt)
{
    gls_clear_to(e, 0, 0, 0, 255);
    e->gl.PointSize((GLfloat)pt->size);
    p_set(e, pt->a, pt->b, pt->c, pt->lo, pt->hi);
}

static void p_end(struct gls *e, const char *what)
{
    gls_expect_error(e, GL_NO_ERROR, "the point commands");
    gls_check(e, what);
    p_initial(e);
    e->gl.PointSize(1.0f);
    ortho(e);
}

/* eight cells of 16 x 24: centres at x 8, 24, 40, 56 and y 12, 36, off the
 * pixel centres by a quarter */
static double cell_x(int i) { return 8.25 + 16.0 * (i % 4); }
static double cell_y(int i) { return 12.75 + 24.0 * (i / 4); }

/* ------------------------------------------------------------ point14/atten */

struct acase { const char *name; struct patt p; double d[8]; };

static const struct acase acases[4] = {
    /* 24 / sqrt(d): 12, 10.73, 8, 6, 4.38, 3, 2, 1.2 */
    { "linear (0, 0.25, 0), size 12", { 12, 0, 0.25, 0, 0, 64 }, { 4, 5, 9, 16, 30, 64, 144, 400 } },
    /* 14 / sqrt(1 + d^2 / 100): 14, 13.41, 12, 9.9, 7.77, 6.26, 4.43, 2.75 */
    { "quadratic (1, 0, 0.01), size 14", { 14, 1, 0, 0.01, 0, 64 }, { 1, 3, 6, 10, 15, 20, 30, 50 } },
    /* 10 / sqrt(0.5 + 0.1 d + 0.02 d^2): 12.7, 11.32, 9.05, 6.23, 4.67, 3.09, 1.66, 1 (min 1) */
    { "mixed (0.5, 0.1, 0.02), size 10", { 10, 0.5, 0.1, 0.02, 0, 64 }, { 1, 2, 4, 8, 12, 20, 40, 80 } },
    /* Quake 2's particles: 400 / sqrt(1 + d^2), within [2, 40]: 13.3, 10, 8, 6.67, 4, 2.86, 2, 2 */
    { "Quake 2's (0.01, 0, 0.01), size 40, min 2, max 40", { 40, 0.01, 0, 0.01, 2, 40 },
      { 30, 40, 50, 60, 100, 140, 200, 300 } },
};

static void s_atten(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte cb[4];
    int k, i;
    if (!offered(e, "glPointParameterf, glPointParameterfv")) return;
    for (k = 0; k < 4; k++) {
        const struct acase *a = &acases[k];
        p_begin(e, &a->p);
        frustum(e, 0.01);
        for (i = 0; i < 8; i++) {
            gls_colour_of(i + 1, c, cb);
            gls_col(e, cb);
            a_point(e, &a->p, 0.01, cell_x(i), cell_y(i), a->d[i], 1.0, a->d[i], c);
        }
        p_end(e, a->name);
    }
    /* the arrays: the quadratic case's points in one glDrawArrays and the
     * mixed case's in one glDrawElements (a colour array beside) */
    for (k = 1; k < 3; k++) {
        const struct acase *a = &acases[k];
        static GLfloat v[8][4];
        static GLubyte col[8][4];
        static const GLubyte idx[8] = { 7, 0, 6, 1, 5, 2, 4, 3 };
        p_begin(e, &a->p);
        frustum(e, 0.01);
        for (i = 0; i < 8; i++) {
            eye_of(e, 0.01, cell_x(i), cell_y(i), a->d[i], 1.0, v[i]);
            gls_colour_of(i + 1, c, cb);
            col[i][0] = cb[0]; col[i][1] = cb[1]; col[i][2] = cb[2]; col[i][3] = cb[3];
            m_pt(e, cell_x(i), cell_y(i), derived(&a->p, a->d[i]), c);
        }
        g->VertexPointer(4, GL_FLOAT, 0, v);
        g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, col);
        g->EnableClientState(GL_VERTEX_ARRAY);
        g->EnableClientState(GL_COLOR_ARRAY);
        if (k == 1) g->DrawArrays(GL_POINTS, 0, 8);
        else g->DrawElements(GL_POINTS, 8, GL_UNSIGNED_BYTE, idx);
        g->DisableClientState(GL_VERTEX_ARRAY);
        g->DisableClientState(GL_COLOR_ARRAY);
        p_end(e, k == 1 ? "glDrawArrays: the quadratic case" : "glDrawElements: the mixed case");
    }
    /* off the axis: a frustum of 90 degrees, the eye distance against
     * |z_eye| up to a factor of 1.7 at the corners (3.3: the distance) */
    {
        struct patt p = { 12, 0, 0, 1.0 / 400, 0, 64 };     /* 240 / d */
        static const double dd[8] = { 24, 30, 36, 48, 24, 30, 36, 48 };
        int differ = 0;
        p_begin(e, &p);
        frustum(e, 1.0);
        for (i = 0; i < 8; i++) {
            gls_colour_of(i + 1, c, cb);
            gls_col(e, cb);
            a_point(e, &p, 1.0, cell_x(i), cell_y(i), dd[i], 1.0, dd[i], c);
            if (round_w(derived(&p, dd[i])) != round_w(derived(&p, z_of(e, 1.0, cell_x(i), cell_y(i), dd[i]))))
                differ++;
        }
        gls_note(e, "off the axis: %d of 8 points would differ by |z_eye|", differ);
        p_end(e, "off the axis: the eye distance");
    }
    /* w 2: the eye point (x / w, y / w, z / w), whose distance is d */
    {
        const struct acase *a = &acases[1];
        p_begin(e, &a->p);
        frustum(e, 0.01);
        for (i = 0; i < 8; i++) {
            gls_colour_of(i + 1, c, cb);
            gls_col(e, cb);
            a_point(e, &a->p, 0.01, cell_x(i), cell_y(i), a->d[i], 2.0, a->d[i], c);
        }
        p_end(e, "w 2: the distance of the eye point");
    }
}

/* ------------------------------------------------------------ point14/rounding (H6) */

/* the width of the point drawn at window (x, y): lit pixels along its row */
static int width_at(struct gls *e, double x, double y)
{
    int j = (int)y, i, n = 0;
    for (i = (int)x - 8; i <= (int)x + 8; i++)
        if (i >= 0 && i < e->w && gls_got[(j * e->w + i) * 4 + 1] > 128) n++;
    return n;
}

static void s_rounding(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double white[4] = { 1, 1, 1, 1 };
    struct patt one = { 1, 1, 0, 1e-20, 0, 64 };
    char t[2][200];
    int wid[2][33], pass, i, bad = 0, half = 0;
    unsigned n[2];
    if (!offered(e, "glPointParameterf, glPointParameterfv")) return;
    if (gls_ms_n() > 1) {
        gls_note(e, "rasterized by samples: the aliased widths are not drawn here");
        return;
    }
    /* sizes 1, 1.125, ... 5, eight a frame (cells of 16 x 24) */
    for (pass = 0; pass < 2; pass++) {
        int f;
        n[pass] = 0;
        for (f = 0; f < 33; f += 8) {
            gls_clear_to(e, 0, 0, 0, 255);
            g->Color4ub(255, 255, 255, 255);
            if (pass) {
                p_set(e, one.a, one.b, one.c, 0, 64);
                frustum(e, 0.01);
            }
            for (i = f; i < f + 8 && i < 33; i++) {
                double s = 1.0 + 0.125 * i, x = cell_x(i - f), y = cell_y(i - f);
                g->PointSize((GLfloat)s);
                if (pass) {
                    one.size = s;
                    a_point(e, &one, 0.01, x, y, 1.0, 1.0, 1.0, white);
                } else {
                    g->Begin(GL_POINTS);
                    gls_vtx(e, x, y);
                    g->End();
                    m_pt(e, x, y, s, white);
                }
            }
            gls_read_all(e);
            for (i = f; i < f + 8 && i < 33; i++) wid[pass][i] = width_at(e, cell_x(i - f), cell_y(i - f));
            if (pass) {
                p_initial(e);
                ortho(e);
            }
        }
        g->PointSize(1.0f);
        for (i = 0; i < 33; i++) {
            double s = 1.0 + 0.125 * i;
            if (i % 8 == 4 && n[pass] + 12 < sizeof t[pass]) {     /* the sizes x.5 */
                unsigned v = (unsigned)(s * 10 + 0.5);
                t[pass][n[pass]++] = ' ';
                t[pass][n[pass]++] = (char)('0' + v / 10);
                t[pass][n[pass]++] = '.';
                t[pass][n[pass]++] = (char)('0' + v % 10);
                t[pass][n[pass]++] = ':';
                t[pass][n[pass]++] = (char)('0' + wid[pass][i] % 10);
            }
        }
        t[pass][n[pass]] = 0;
    }
    gls_note(e, "widths at x.5 through glPointSize:%s; per vertex:%s", t[0], t[1]);
    for (i = 0; i < 33; i++) {
        double s = 1.0 + 0.125 * i;
        if (i % 8 == 4) {
            if (wid[1][i] != wid[0][i]) half++;
            continue;
        }
        if (wid[1][i] != round_w(s) || wid[0][i] != round_w(s)) {
            if (bad < 4)
                gls_note(e, "size %d/8: width %d through glPointSize, %d per vertex, GL's %d", 8 + i, wid[0][i],
                         wid[1][i], round_w(s));
            bad++;
        }
    }
    gls_say(e, !bad, "per-vertex sizes 1 to 5 in eighths",
            "the nearest integer away from x.5 (%d of 29 off); at x.5 %d of 4 differ from glPointSize's", bad, half);
}

/* ------------------------------------------------------------ point14/clamp */

static void s_clamp(struct gls *e)
{
    double c[4];
    GLubyte cb[4];
    int i;
    if (!offered(e, "glPointParameterf, glPointParameterfv")) return;
    {   /* the linear case within [5, 9] */
        struct patt p = acases[0].p;
        p.lo = 5;
        p.hi = 9;
        p_begin(e, &p);
        frustum(e, 0.01);
        for (i = 0; i < 8; i++) {
            gls_colour_of(i + 1, c, cb);
            gls_col(e, cb);
            a_point(e, &p, 0.01, cell_x(i), cell_y(i), acases[0].d[i], 1.0, acases[0].d[i], c);
        }
        p_end(e, "GL_POINT_SIZE_MIN 5, GL_POINT_SIZE_MAX 9");
    }
    {   /* max 100: the range's 64 (a point over the drawable) */
        struct patt p = { 100, 1, 0, 1e-6, 0, 100 };
        p_begin(e, &p);
        frustum(e, 0.01);
        gls_colour_of(2, c, cb);
        gls_col(e, cb);
        a_point(e, &p, 0.01, 32.25, 24.25, 1.0, 1.0, 1.0, c);
        p_end(e, "size 100, max 100: the range's 64");
    }
    {   /* min 80 (above the range): 64; max 0.5 (below it): 1 */
        struct patt p = { 3, 1, 0, 1e-6, 80, 100 };
        p_begin(e, &p);
        frustum(e, 0.01);
        gls_colour_of(3, c, cb);
        gls_col(e, cb);
        a_point(e, &p, 0.01, 32.25, 24.25, 1.0, 1.0, 1.0, c);
        p_end(e, "size 3, min 80: the range's 64");
        p.lo = 0;
        p.hi = 0.5;
        p.size = 12;
        p_begin(e, &p);
        frustum(e, 0.01);
        for (i = 0; i < 8; i++) {
            gls_colour_of(i + 1, c, cb);
            gls_col(e, cb);
            a_point(e, &p, 0.01, cell_x(i), cell_y(i), 1.0 + i, 1.0, 1.0 + i, c);
        }
        p_end(e, "size 12, max 0.5: the range's 1");
    }
}

/* ------------------------------------------------------------ point14/default */

/* attenuation (1, 0, 0): the size clamped to [min, max] (3.3), drawn the
 * scenes' orthographic way */
static void s_default(struct gls *e)
{
    static const double sz[8] = { 2, 6, 9, 12, 3.25, 7.75, 1, 20 };
    double c[4];
    GLubyte cb[4];
    int i, m;
    if (!offered(e, "glPointParameterf, glPointParameterfv")) return;
    for (m = 0; m < 2; m++) {
        struct patt p = { 1, 1, 0, 0, m ? 2.5 : 4, m ? 7 : 64 };
        p_begin(e, &p);
        for (i = 0; i < 8; i++) {
            gls_colour_of(i + 1, c, cb);
            gls_col(e, cb);
            e->gl.PointSize((GLfloat)sz[i]);
            e->gl.Begin(GL_POINTS);
            gls_vtx(e, cell_x(i), cell_y(i));
            e->gl.End();
            p.size = sz[i];
            m_pt(e, cell_x(i), cell_y(i), derived(&p, 0), c);
        }
        p_end(e, m ? "attenuation (1, 0, 0) within [2.5, 7]" : "attenuation (1, 0, 0), min 4");
    }
}

/* ------------------------------------------------------------ point14/smooth */

static void s_smooth(struct gls *e)
{
    static const double pos[4][2] = { { 12.3, 12.6 }, { 40.5, 12.5 }, { 14.2, 34.7 }, { 44.4, 33.1 } };
    static const double dd[4] = { 5, 9, 16, 64 };   /* the linear case: 10.73, 8, 6, 3 */
    const struct patt *p = &acases[0].p;
    int i, ms = gls_ms_n() > 1;
    if (!offered(e, "glPointParameterf, glPointParameterfv")) return;
    e->gl.Enable(GL_POINT_SMOOTH);
    e->gl.Enable(GL_BLEND);
    e->gl.BlendFunc(GL_SRC_ALPHA, GL_ONE);
    for (i = 0; i < 4; i++) {
        double s = derived(p, dd[i]), r = s * 0.5, area = ms ? s * s : 3.14159265358979 * r * r, sum = 0, rad;
        int x, y, part = 0, stray = 0, full = 0, inner = 0;
        GLfloat v[4];
        gls_clear_to(e, 0, 0, 0, 255);
        e->gl.Color4ub(255, 255, 255, 255);
        e->gl.PointSize((GLfloat)p->size);
        p_set(e, p->a, p->b, p->c, p->lo, p->hi);
        frustum(e, 0.01);
        eye_of(e, 0.01, pos[i][0], pos[i][1], dd[i], 1.0, v);
        e->gl.Begin(GL_POINTS);
        e->gl.Vertex4f(v[0], v[1], v[2], v[3]);
        e->gl.End();
        gls_read_all(e);
        rad = ms ? r * 1.4143 : r;
        for (y = 0; y < e->h; y++)
            for (x = 0; x < e->w; x++) {
                int c = gls_got[(y * e->w + x) * 4];
                double px = x + 0.5 - pos[i][0], py = y + 0.5 - pos[i][1], d = sqr_root(px * px + py * py);
                sum += c / 255.0;
                if (c > 8 && c < 247) part++;
                if (c && d > rad + 1.5) stray++;
                if (d < r - 1.5) {
                    inner++;
                    if (c >= 230) full++;
                }
            }
        gls_say(e, sum > area * 0.88 - 2 && sum < area * 1.12 + 2 && (ms || part > 0) && !stray && full == inner,
                "a smooth point", "derived size %d/100: coverage %d/100 of an area of %d/100, %d pixels in part, %d stray, "
                "%d of %d inside full", (int)(s * 100 + 0.5), (int)(sum * 100 + 0.5), (int)(area * 100 + 0.5), part,
                stray, full, inner);
        p_initial(e);
        ortho(e);
    }
    e->gl.Disable(GL_BLEND);
    e->gl.BlendFunc(GL_ONE, GL_ZERO);
    e->gl.Disable(GL_POINT_SMOOTH);
    e->gl.PointSize(1.0f);
    gls_expect_error(e, GL_NO_ERROR, "the point commands");
}

/* ------------------------------------------------------------ point14/polygon-mode */

/* triangles whose vertices lie at three distances, in polygon mode
 * GL_POINT (3.5.4: the vertices as points, of the derived sizes) */
static void s_polymode(struct gls *e)
{
    static const double tri[2][3][3] = { { { 8.25, 8.75, 4 }, { 40.25, 10.75, 16 }, { 20.25, 38.75, 64 } },
                                         { { 52.75, 36.25, 5 }, { 36.75, 30.25, 30 }, { 56.25, 8.25, 144 } } };
    const struct patt *p = &acases[0].p;
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte cb[4];
    int face, t, k;
    if (!offered(e, "glPointParameterf, glPointParameterfv")) return;
    for (face = 0; face < 2; face++) {
        p_begin(e, p);
        frustum(e, 0.01);
        gls_colour_of(face + 2, c, cb);
        gls_col(e, cb);
        g->PolygonMode(face ? GL_BACK : GL_FRONT, GL_POINT);
        g->Begin(GL_TRIANGLES);
        for (t = 0; t < 2; t++)
            for (k = 0; k < 3; k++) {
                int kk = face ? 2 - k : k;  /* the back face: the vertices clockwise */
                GLfloat v[4];
                eye_of(e, 0.01, tri[t][kk][0], tri[t][kk][1], tri[t][kk][2], 1.0, v);
                g->Vertex4f(v[0], v[1], v[2], v[3]);
                m_pt(e, tri[t][kk][0], tri[t][kk][1], derived(p, tri[t][kk][2]), c);
            }
        g->End();
        g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        p_end(e, face ? "GL_BACK in GL_POINT: the back faces' vertices" : "GL_FRONT in GL_POINT: the vertices");
    }
    /* a filled triangle between attenuated points: the fill as without them */
    {
        struct mv a, b, d;
        double c2[4];
        GLubyte cb2[4];
        p_begin(e, p);
        gls_colour_of(4, c, cb);
        gls_colour_of(5, c2, cb2);
        g->PolygonMode(GL_BACK, GL_POINT);
        g->Begin(GL_TRIANGLES);
        gls_col(e, cb);
        gls_vtx(e, 4.3, 4.6);
        gls_vtx(e, 44.7, 8.2);
        gls_vtx(e, 12.4, 40.1);
        g->End();
        a = gls_wv(4.3, 4.6, c);
        b = gls_wv(44.7, 8.2, c);
        d = gls_wv(12.4, 40.1, c);
        gls_m_tri(e, &a, &b, &d, c);
        frustum(e, 0.01);
        gls_col(e, cb2);
        a_point(e, p, 0.01, 56.25, 36.75, 9, 1.0, 9, c2);
        ortho(e);
        g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        p_end(e, "a front face filled under GL_BACK's GL_POINT, then a point");
    }
}

/* ------------------------------------------------------------ point14/msaa */

static void s_msaa(struct gls *e)
{
    const struct patt *p = &acases[2].p;
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte cb[4];
    int on, fade, i;
    if (!offered(e, "glPointParameterf, glPointParameterfv")) return;
    if (gls_ms_n() <= 1) gls_note(e, "one sample: the aliased points");
    for (on = 1; on >= 0; on--)
        for (fade = 0; fade < 2; fade++) {
            int samples = gls_ms_n() > 1 && (!e->app_ms || on);
            if (!on && !e->app_ms) continue;    /* GL_MULTISAMPLE has no effect without sample buffers GL sees */
            p_begin(e, p);
            if (fade) p_f(e)(GL_POINT_FADE_THRESHOLD_SIZE, 20.0f);
            if (!on) g->Disable(GL_MULTISAMPLE);
            frustum(e, 0.01);
            for (i = 0; i < 8; i++) {
                GLfloat v[4];
                gls_colour_of(i + 1, c, cb);
                gls_col(e, cb);
                eye_of(e, 0.01, cell_x(i), cell_y(i), acases[2].d[i], 1.0, v);
                g->Begin(GL_POINTS);
                g->Vertex4f(v[0], v[1], v[2], v[3]);
                g->End();
                if (samples) {
                    m_pt(e, cell_x(i), cell_y(i), derived(p, acases[2].d[i]), c);
                } else {                /* by centres: 3.3.1's square, whole pixels (every sample alike) */
                    int w = round_w(derived(p, acases[2].d[i])), x0, y0, x, y;
                    corner(w, cell_x(i), cell_y(i), &x0, &y0);
                    for (y = y0; y < y0 + w; y++)
                        for (x = x0; x < x0 + w; x++) gls_m_set(e, x, y, c, 1);
                }
            }
            g->Enable(GL_MULTISAMPLE);
            p_end(e, fade ? (samples ? "by samples, fade threshold 20: the derived sizes, no fade" :
                                       "by centres, fade threshold 20: no change") :
                            (samples ? "by samples: the squares of the derived sizes" : "by centres: GL's aliased squares"));
        }
}

/* ------------------------------------------------------------ point14/state */

/* the six values (min, max, fade, a, b, c) as glGetFloatv answers them */
static void p_query(struct gls *e, GLfloat *v)
{
    int k;
    for (k = 0; k < 6; k++) v[k] = -7;
    e->gl.GetFloatv(GL_POINT_SIZE_MIN, v);
    e->gl.GetFloatv(GL_POINT_SIZE_MAX, v + 1);
    e->gl.GetFloatv(GL_POINT_FADE_THRESHOLD_SIZE, v + 2);
    e->gl.GetFloatv(GL_POINT_DISTANCE_ATTENUATION, v + 3);
}

static int p_is(struct gls *e, const char *what, double mn, double mx, double fd, double a, double b, double c)
{
    GLfloat v[6];
    int ok;
    p_query(e, v);
    ok = err(e) == GL_NO_ERROR && v[0] == (GLfloat)mn && v[1] == (GLfloat)mx && v[2] == (GLfloat)fd &&
         v[3] == (GLfloat)a && v[4] == (GLfloat)b && v[5] == (GLfloat)c;
    gls_say(e, ok, what, "min %d/100, max %d/100, fade %d/100, attenuation %d/100 %d/100 %d/100", (int)(v[0] * 100),
            (int)(v[1] * 100), (int)(v[2] * 100), (int)(v[3] * 100), (int)(v[4] * 100), (int)(v[5] * 100));
    return ok;
}

static void s_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat f[3];
    GLint iv[3], i4[4];
    GLboolean bv[3];
    GLdouble dv[3];
    if (!offered(e, "glPointParameterf, glPointParameterfv")) return;
    err(e);
    /* 1.4 table 6.12: min 0, max the larger range's top (gl/: 64), fade 1, (1, 0, 0) */
    p_is(e, "the initial values", 0, p_top(e), 1, 1, 0, 0);
    g->GetIntegerv(GL_POINT_DISTANCE_ATTENUATION, iv);
    g->GetBooleanv(GL_POINT_DISTANCE_ATTENUATION, bv);
    g->GetDoublev(GL_POINT_SIZE_MAX, dv);
    gls_say(e, err(e) == GL_NO_ERROR && iv[0] == 1 && iv[1] == 0 && iv[2] == 0 && bv[0] == GL_TRUE && bv[1] == GL_FALSE &&
            dv[0] == p_top(e), "glGetIntegerv, glGetBooleanv, glGetDoublev", "attenuation %d %d %d, %d %d, max %d", iv[0], iv[1],
            iv[2], bv[0], bv[1], (int)dv[0]);
    p_f(e)(GL_POINT_SIZE_MIN, 2.5f);
    p_f(e)(GL_POINT_SIZE_MAX, 30.25f);
    p_f(e)(GL_POINT_FADE_THRESHOLD_SIZE, 0.0f);
    f[0] = 0.5f; f[1] = 0.25f; f[2] = 2.0f;
    p_fv(e)(GL_POINT_DISTANCE_ATTENUATION, f);
    p_is(e, "glPointParameterf, glPointParameterfv", 2.5, 30.25, 0, 0.5, 0.25, 2);
    f[0] = 7.5f;
    p_fv(e)(GL_POINT_SIZE_MIN, f);
    p_fv(e)(GL_POINT_FADE_THRESHOLD_SIZE, f);
    p_is(e, "glPointParameterfv of one value", 7.5, 30.25, 7.5, 0.5, 0.25, 2);
    if (g->PointParameteri && g->PointParameteriv) {
        g->PointParameteri(GL_POINT_SIZE_MAX, 40);
        g->PointParameteri(GL_POINT_FADE_THRESHOLD_SIZE, 3);
        i4[0] = 2; i4[1] = 0; i4[2] = 1; i4[3] = 99;
        g->PointParameteriv(GL_POINT_DISTANCE_ATTENUATION, i4);
        i4[0] = 4;
        g->PointParameteriv(GL_POINT_SIZE_MIN, i4);
        p_is(e, "glPointParameteri, glPointParameteriv (1.4)", 4, 40, 3, 2, 0, 1);
    }
    /* the ARB and EXT names of the same values where their rows give them */
    if (e->gl.PointParameterfARB && e->gl.PointParameterfvARB) {
        e->gl.PointParameterfARB(GL_POINT_SIZE_MIN_ARB, 1.5f);
        f[0] = 1; f[1] = 2; f[2] = 3;
        e->gl.PointParameterfvARB(GL_POINT_DISTANCE_ATTENUATION_ARB, f);
        e->gl.PointParameterfvARB(GL_POINT_SIZE_MAX_ARB, f + 2);
        e->gl.PointParameterfARB(GL_POINT_FADE_THRESHOLD_SIZE_ARB, 6.0f);
        p_is(e, "glPointParameterfARB, glPointParameterfvARB", 1.5, 3, 6, 1, 2, 3);
    }
    if (e->gl.PointParameterfEXT && e->gl.PointParameterfvEXT) {
        e->gl.PointParameterfEXT(GL_POINT_SIZE_MAX_EXT, 9.0f);
        f[0] = 0.01f; f[1] = 0; f[2] = 0.01f;
        e->gl.PointParameterfvEXT(GL_DISTANCE_ATTENUATION_EXT, f);
        e->gl.PointParameterfEXT(GL_POINT_SIZE_MIN_EXT, 2.0f);
        e->gl.PointParameterfEXT(GL_POINT_FADE_THRESHOLD_SIZE_EXT, 1.0f);
        p_is(e, "glPointParameterfEXT, glPointParameterfvEXT", 2, 9, 1, 0.01, 0, 0.01);
    }
    p_initial(e);
    p_is(e, "back to the initial values", 0, p_top(e), 1, 1, 0, 0);
}

/* ------------------------------------------------------------ point14/attrib */

/* GL_POINT_BIT keeps the four (1.4 table 6.12: point); GL_ENABLE_BIT does not */
static void s_attrib(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    const struct patt *p = &acases[1].p;
    double c[4];
    GLubyte cb[4];
    int i;
    if (!offered(e, "glPointParameterf, glPointParameterfv")) return;
    p_set(e, p->a, p->b, p->c, 3, 11);
    p_f(e)(GL_POINT_FADE_THRESHOLD_SIZE, 5.0f);
    g->PushAttrib(GL_POINT_BIT);
    p_set(e, 1, 0, 0, 0, p_top(e));
    p_f(e)(GL_POINT_FADE_THRESHOLD_SIZE, 1.0f);
    g->PopAttrib();
    p_is(e, "GL_POINT_BIT: the four back", 3, 11, 5, 1, 0, 0.01);
    g->PushAttrib(GL_ENABLE_BIT);
    p_set(e, 0.5, 0.5, 0.5, 1, 2);
    g->PopAttrib();
    p_is(e, "GL_ENABLE_BIT: left as set", 1, 2, 5, 0.5, 0.5, 0.5);
    /* the picture after a pop is drawn by the popped attenuation */
    {
        struct patt q = *p;
        q.lo = 3;
        q.hi = 11;
        p_set(e, q.a, q.b, q.c, q.lo, q.hi);
        g->PushAttrib(GL_POINT_BIT);
        p_set(e, 1, 0, 0, 0, p_top(e));
        g->PointSize(2.0f);
        gls_clear_to(e, 0, 0, 0, 255);
        frustum(e, 0.01);
        g->PopAttrib();
        g->PointSize((GLfloat)q.size);
        for (i = 0; i < 8; i++) {
            gls_colour_of(i + 1, c, cb);
            gls_col(e, cb);
            a_point(e, &q, 0.01, cell_x(i), cell_y(i), acases[1].d[i], 1.0, acases[1].d[i], c);
        }
        p_end(e, "drawn after the pop of GL_POINT_BIT: the quadratic case within [3, 11]");
    }
    /* popped between an attenuating draw and the next: the program's constants follow */
    {
        struct patt q = *p;
        GLfloat v[4];
        p_begin(e, &q);
        frustum(e, 0.01);
        gls_colour_of(1, c, cb);
        gls_col(e, cb);
        a_point(e, &q, 0.01, cell_x(0), cell_y(0), acases[1].d[0], 1.0, acases[1].d[0], c);
        g->PushAttrib(GL_POINT_BIT);
        {
            GLfloat a2[3];
            a2[0] = 0; a2[1] = 0; a2[2] = 1;
            p_fv(e)(GL_POINT_DISTANCE_ATTENUATION, a2);
        }
        eye_of(e, 0.01, cell_x(1), cell_y(1), 2.0, 1.0, v);
        gls_colour_of(2, c, cb);
        gls_col(e, cb);
        g->Begin(GL_POINTS);
        g->Vertex4f(v[0], v[1], v[2], v[3]);
        g->End();
        {
            struct patt r = q;
            r.a = 0; r.b = 0; r.c = 1;
            m_pt(e, cell_x(1), cell_y(1), derived(&r, 2.0), c);
        }
        g->PopAttrib();
        gls_colour_of(3, c, cb);
        gls_col(e, cb);
        a_point(e, &q, 0.01, cell_x(2), cell_y(2), acases[1].d[2], 1.0, acases[1].d[2], c);
        p_end(e, "an attenuation pushed over and popped between draws");
    }
}

/* ------------------------------------------------------------ point14/list */

static void s_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    const struct patt *p = &acases[0].p;
    GLuint l = 1404;
    GLfloat f[3];
    double c[4];
    GLubyte cb[4];
    int i;
    if (!offered(e, "glPointParameterf, glPointParameterfv")) return;
    err(e);
    g->NewList(l, GL_COMPILE);
    f[0] = (GLfloat)p->a; f[1] = (GLfloat)p->b; f[2] = (GLfloat)p->c;
    p_fv(e)(GL_POINT_DISTANCE_ATTENUATION, f);
    p_f(e)(GL_POINT_SIZE_MIN, 5.0f);
    f[0] = 9.0f;
    p_fv(e)(GL_POINT_SIZE_MAX, f);
    p_f(e)(GL_POINT_FADE_THRESHOLD_SIZE, 2.0f);
    g->EndList();
    p_is(e, "GL_COMPILE: the state unchanged", 0, p_top(e), 1, 1, 0, 0);
    f[0] = f[1] = f[2] = 0;             /* the list keeps its own copy */
    g->CallList(l);
    p_is(e, "the list called", 5, 9, 2, p->a, p->b, p->c);
    {
        struct patt q = *p;
        q.lo = 5;
        q.hi = 9;
        p_initial(e);
        gls_clear_to(e, 0, 0, 0, 255);
        g->PointSize((GLfloat)q.size);
        g->CallList(l);
        frustum(e, 0.01);
        for (i = 0; i < 8; i++) {
            gls_colour_of(i + 1, c, cb);
            gls_col(e, cb);
            a_point(e, &q, 0.01, cell_x(i), cell_y(i), acases[0].d[i], 1.0, acases[0].d[i], c);
        }
        p_end(e, "drawn by the list's attenuation within [5, 9]");
    }
    /* GL_COMPILE_AND_EXECUTE */
    g->NewList(l, GL_COMPILE_AND_EXECUTE);
    p_f(e)(GL_POINT_SIZE_MAX, 12.0f);
    g->EndList();
    p_is(e, "GL_COMPILE_AND_EXECUTE", 0, 12, 1, 1, 0, 0);
    g->DeleteLists(l, 1);
    p_initial(e);
}

/* ------------------------------------------------------------ point14/errors */

static void s_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat f[3];
    if (!offered(e, "glPointParameterf, glPointParameterfv")) return;
    err(e);
    p_f(e)(GL_POINT_SIZE_MIN, -1.0f);
    gls_expect_error(e, GL_INVALID_VALUE, "GL_POINT_SIZE_MIN below 0");
    p_f(e)(GL_POINT_SIZE_MAX, -0.5f);
    gls_expect_error(e, GL_INVALID_VALUE, "GL_POINT_SIZE_MAX below 0");
    f[0] = -2.0f;
    p_fv(e)(GL_POINT_FADE_THRESHOLD_SIZE, f);
    gls_expect_error(e, GL_INVALID_VALUE, "GL_POINT_FADE_THRESHOLD_SIZE below 0");
    p_f(e)(GL_POINT_SIZE, 2.0f);
    gls_expect_error(e, GL_INVALID_ENUM, "glPointParameterf(GL_POINT_SIZE)");
    p_fv(e)(GL_POINT_SIZE_MIN - 1, f);
    gls_expect_error(e, GL_INVALID_ENUM, "glPointParameterfv of no name");
    g->Begin(GL_POINTS);
    p_f(e)(GL_POINT_SIZE_MIN, 3.0f);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glPointParameterf between glBegin and glEnd");
    g->Begin(GL_POINTS);
    f[0] = 2; f[1] = 2; f[2] = 2;
    p_fv(e)(GL_POINT_DISTANCE_ATTENUATION, f);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glPointParameterfv between glBegin and glEnd");
    /* 0 is allowed */
    p_f(e)(GL_POINT_SIZE_MAX, 0.0f);
    gls_expect_error(e, GL_NO_ERROR, "GL_POINT_SIZE_MAX 0");
    p_f(e)(GL_POINT_SIZE_MAX, (GLfloat)p_top(e));
    p_is(e, "the refused calls changed nothing", 0, p_top(e), 1, 1, 0, 0);
    /* 3.3: the coefficients through params only, the v forms (Mesa takes
     * the scalar form as (param, 0, 0): gl-ref's known) */
    p_f(e)(GL_POINT_DISTANCE_ATTENUATION, 2.0f);
    gls_expect_error(e, GL_INVALID_ENUM, "glPointParameterf(GL_POINT_DISTANCE_ATTENUATION)");
    p_is(e, "glPointParameterf(GL_POINT_DISTANCE_ATTENUATION) left the attenuation", 0, p_top(e), 1, 1, 0, 0);
    p_initial(e);
}

const struct gls_scene gls_scenes_point14[] = {
    { "point14", "atten", s_atten },
    { "point14", "rounding", s_rounding },
    { "point14", "clamp", s_clamp },
    { "point14", "default", s_default },
    { "point14", "smooth", s_smooth },
    { "point14", "polygon-mode", s_polymode },
    { "point14", "msaa", s_msaa },
    { "point14", "state", s_state },
    { "point14", "attrib", s_attrib },
    { "point14", "list", s_list },
    { "point14", "errors", s_errors },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_point14(struct gls *e)
{
    p_initial(e);
    e->gl.PointSize(1.0f);
    e->gl.Disable(GL_POINT_SMOOTH);
    e->gl.Enable(GL_MULTISAMPLE);       /* GL 1.3's initial value (an error before 1.3: cleared after) */
}
