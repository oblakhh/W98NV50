/* SPDX-License-Identifier: MIT */
/*
 * scenes_eval.c - the scenes of evaluators (docs/history/plans/gl11-plan.md 5,
 * WP6): `eval` (map1, map2, mesh1, mesh2, normals, texcoords, getmap,
 * order-max). Written against the GL API and judged against scenes.c's
 * model (scenes_int.h).
 *
 * The model evaluates a map by de Casteljau's construction in double (GL
 * 1.1 5.1 defines the Bernstein form; the construction is the same
 * polynomial, computed another way than gl/eval.c's Horner scheme). So
 * that points and lines can be judged exactly, the positional maps are
 * built to pass through pixel centres at the parameters the scenes
 * evaluate: the control points come from interpolating chosen centres
 * (the Bernstein matrix solved in double), or from degree elevation of a
 * straight map; what varies along them (colour, normal, height, texture
 * coordinates) is a free polynomial. Points are one pixel at a centre (a
 * point off a centre is not judged, nor are its neighbours under forced
 * FSAA); filled meshes are judged per convex quadrilateral (both of a
 * quad's triangulations cover the same pixels: the specification's
 * GL_QUAD_STRIP and Mesa's triangle strips alike) and, where colour is
 * interpolated, with colours affine over the patch (any triangulation
 * interpolates them alike).
 */
#include "scenes_int.h"
#include "msaa.h"                       /* NV50_MS_MAX */

#define EDGE 0.05                       /* as scenes.c: pixels this close to an edge are not judged */
#define MAXO 30                         /* GL_MAX_EVAL_ORDER as gl/ builds it (gl_int.h GL_EVAL_ORDER) */

/* ------------------------------------------------------------ maths (no libm) */

static double e_abs(double v) { return v < 0 ? -v : v; }

static double e_sqrt(double v)
{
    double s = v > 1 ? v : 1;
    int n;
    if (v <= 0) return 0;
    for (n = 0; n < 80; n++) s = 0.5 * (s + v / s);
    return s;
}

static int e_floor(double v)
{
    int i = (int)v;
    return (double)i > v ? i - 1 : i;
}

static void unit3(double *v)
{
    double l = e_sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0) { v[0] /= l; v[1] /= l; v[2] /= l; }
}

/* de Casteljau of `order` points of n values (stride n) at t: the point and
 * (d not NULL) the derivative by t, (order - 1) (b - a) of the last level */
static void dc1(const double *p, int order, int n, double t, double *out, double *d)
{
    double w[MAXO * 4];
    int r, i, k;
    for (i = 0; i < order * n; i++) w[i] = p[i];
    for (r = 1; r < order; r++) {
        if (r == order - 1 && d)
            for (k = 0; k < n; k++) d[k] = (order - 1) * (w[n + k] - w[k]);
        for (i = 0; i < order - r; i++)
            for (k = 0; k < n; k++) w[i * n + k] = (1 - t) * w[i * n + k] + t * w[(i + 1) * n + k];
    }
    if (order == 1 && d)
        for (k = 0; k < n; k++) d[k] = 0;
    for (k = 0; k < n; k++) out[k] = w[k];
}

/* a patch of uo x vo points (u fastest) at (tu, tv), with the derivatives
 * by tu and tv when du is not NULL */
static void dc2(const double *p, int uo, int vo, int n, double tu, double tv, double *out, double *du, double *dv)
{
    double rows[MAXO * 4], rowsd[MAXO * 4], tmp[4], tmpd[4];
    int j, k;
    for (j = 0; j < vo; j++) {
        dc1(p + j * uo * n, uo, n, tu, tmp, tmpd);
        for (k = 0; k < n; k++) {
            rows[j * n + k] = tmp[k];
            rowsd[j * n + k] = tmpd[k];
        }
    }
    dc1(rows, vo, n, tv, out, du ? dv : NULL);
    if (du) dc1(rowsd, vo, n, tv, du, NULL);
}

/* B_k^d(t) */
static double bern(int d, int k, double t)
{
    double c = 1, v;
    int i;
    for (i = 1; i <= k; i++) c = c * (d - i + 1) / i;
    v = c;
    for (i = 0; i < k; i++) v *= t;
    for (i = 0; i < d - k; i++) v *= 1 - t;
    return v;
}

/* the control points (stride n, component q of each) of the curve of
 * order m through samples s[i * sstride] at t = i / (m - 1): the Bernstein
 * matrix solved by Gaussian elimination with partial pivoting */
static void interp(int m, const double *s, int sstride, double *ctrl, int cstride)
{
    double a[MAXO][MAXO + 1];
    int i, j, r, piv;
    for (i = 0; i < m; i++) {
        double t = m > 1 ? (double)i / (m - 1) : 0;
        for (j = 0; j < m; j++) a[i][j] = bern(m - 1, j, t);
        a[i][m] = s[i * sstride];
    }
    for (j = 0; j < m; j++) {
        piv = j;
        for (r = j + 1; r < m; r++)
            if (e_abs(a[r][j]) > e_abs(a[piv][j])) piv = r;
        if (piv != j)
            for (r = 0; r <= m; r++) {
                double x = a[j][r];
                a[j][r] = a[piv][r];
                a[piv][r] = x;
            }
        for (r = 0; r < m; r++) {
            double f;
            if (r == j) continue;
            f = a[r][j] / a[j][j];
            for (i = j; i <= m; i++) a[r][i] -= f * a[j][i];
        }
    }
    for (j = 0; j < m; j++) ctrl[j * cstride] = a[j][m] / a[j][j];
}

/* the net (u fastest, n values) of the patch of orders mu x mv through the
 * samples (the same layout) at (i / (mu - 1), j / (mv - 1)) */
static void interp2(int mu, int mv, int n, const double *s, double *net)
{
    static double tmp[MAXO * MAXO * 4];
    int i, j, q;
    for (j = 0; j < mv; j++)
        for (q = 0; q < n; q++) interp(mu, s + j * mu * n + q, n, tmp + j * mu * n + q, n);
    for (i = 0; i < mu; i++)
        for (q = 0; q < n; q++) interp(mv, tmp + i * n + q, mu * n, net + i * n + q, mu * n);
}

/* a curve's points of order `order` raised to order `to` (the same curve) */
static void elevate(double *p, int order, int to, int n)
{
    double q[MAXO * 4];
    int m, i, k;
    for (m = order; m < to; m++) {      /* degree d = m - 1 to d + 1: Q_i = i/m P_{i-1} + (1 - i/m) P_i */
        for (i = 0; i <= m; i++)
            for (k = 0; k < n; k++) {
                double a = i > 0 ? p[(i - 1) * n + k] : 0, b = i < m ? p[i * n + k] : 0;
                q[i * n + k] = (double)i / m * a + (1 - (double)i / m) * b;
            }
        for (i = 0; i < (m + 1) * n; i++) p[i] = q[i];
    }
}

/* floats for glMap*f from n values a point, `pts` points, at stride `stride` */
static GLfloat fbuf[MAXO * MAXO * 8];
static GLdouble dbuf[MAXO * MAXO * 8];
static const GLfloat *to_f(const double *p, int pts, int n, int stride)
{
    int i, k;
    for (i = 0; i < pts; i++)
        for (k = 0; k < n; k++) fbuf[i * stride + k] = (GLfloat)p[i * n + k];
    return fbuf;
}

static const GLdouble *to_d(const double *p, int pts, int n, int stride)
{
    int i, k;
    for (i = 0; i < pts; i++)
        for (k = 0; k < n; k++) dbuf[i * stride + k] = (GLfloat)p[i * n + k];   /* the floats' values */
    return dbuf;
}

/* a net (u fastest) as the program's array with v fastest: point (i, j) at
 * i * ustride + j * vstride */
static const GLfloat *to_f_vmajor(const double *p, int uo, int vo, int n, int ustride, int vstride)
{
    int i, j, k;
    for (j = 0; j < vo; j++)
        for (i = 0; i < uo; i++)
            for (k = 0; k < n; k++) fbuf[i * ustride + j * vstride + k] = (GLfloat)p[(j * uo + i) * n + k];
    return fbuf;
}

/* ------------------------------------------------------------ the model */

/* a one-pixel point at window (x, y) in colour c: the pixel it lies in; off
 * the pixel's middle by more than the edge margin, or under forced FSAA off
 * its centre, not judged (with its neighbours) */
static void m_point(struct gls *e, double x, double y, const double *c, int how)
{
    int px = e_floor(x), py = e_floor(y), i, j;
    double fx = x - px, fy = y - py;
    if (gls_ms_n() > 1 ? (e_abs(fx - 0.5) <= 0.02 && e_abs(fy - 0.5) <= 0.02)
                       : (fx > EDGE && fx < 1 - EDGE && fy > EDGE && fy < 1 - EDGE)) {
        gls_m_set(e, px, py, c, how);
        return;
    }
    for (j = -1; j <= 1; j++)
        for (i = -1; i <= 1; i++) gls_m_dc(e, px + i, py + j);
}

/* a convex polygon of n window vertices (either orientation) in colour c:
 * the pixels (or under forced FSAA the samples) inside */
static void m_convex(struct gls *e, const double (*p)[2], int n, const double *c)
{
    double area = 0, len[8];
    int x, y, k, s;
    for (k = 0; k < n; k++) {
        const double *a = p[k], *b = p[(k + 1) % n];
        area += a[0] * b[1] - b[0] * a[1];
        len[k] = e_sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]));
    }
    if (area == 0) return;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double ds[NV50_MS_MAX];
            int ns = gls_ms_n() > 1 ? gls_ms_n() : 1;
            for (s = 0; s < ns; s++) {
                double qx = ns > 1 ? x + gls_ms_off[s][0] : x + 0.5, qy = ns > 1 ? y + gls_ms_off[s][1] : y + 0.5;
                double d = 1e9;
                for (k = 0; k < n; k++) {
                    const double *a = p[k], *b = p[(k + 1) % n];
                    double v = ((b[0] - a[0]) * (qy - a[1]) - (b[1] - a[1]) * (qx - a[0])) / len[k];
                    if (area < 0) v = -v;
                    if (v < d) d = v;
                }
                ds[s] = d;
            }
            if (ns > 1) {
                gls_m_cover(e, x, y, ds, c, 1);
                continue;
            }
            if (ds[0] > EDGE) gls_m_set(e, x, y, c, 1);
            else if (ds[0] > -EDGE) gls_m_dc(e, x, y);
        }
}

static void colour(int i, double c[4])
{
    GLubyte b[4];
    gls_colour_of(i, c, b);
}

static void set_colour(struct gls *e, int i)
{
    double c[4];
    GLubyte b[4];
    gls_colour_of(i, c, b);
    e->gl.Color4ub(b[0], b[1], b[2], b[3]);
}

/* ------------------------------------------------------------ curves and patches through centres */

/* the curve of order 9 through nine centres at t = s / 8 (smooth heights,
 * so that the control points stay near the picture) shifted by (dx, dy):
 * ctrl gets 9 points of 3 values (z 0) */
static void curve9(double dx, double dy, double *ctrl, double (*at)[2])
{
    static const double ys[9] = { 6.5, 15.5, 22.5, 27.5, 29.5, 28.5, 24.5, 17.5, 8.5 };
    double s[9 * 3];
    int i;
    for (i = 0; i < 9; i++) {
        s[i * 3] = 4.5 + 6 * i + dx;
        s[i * 3 + 1] = ys[i] + dy;
        s[i * 3 + 2] = 0;
        if (at) { at[i][0] = s[i * 3]; at[i][1] = s[i * 3 + 1]; }
    }
    for (i = 0; i < 3; i++) interp(9, s + i, 3, ctrl + i, 3);
}

/* the 5 x 4 patch through centres at (i / 4, j / 3): a slightly bent grid */
static void patch54(double *net, double (*at)[2])
{
    double s[5 * 4 * 3];
    int i, j;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 5; i++) {
            double *v = s + (j * 5 + i) * 3;
            v[0] = 6.5 + 11 * i + 2 * j + ((i + j) % 3 == 0 ? 1 : 0);
            v[1] = 5.5 + 12 * j + i - (i * j) % 2;
            v[2] = 0;
            if (at) { at[j * 5 + i][0] = v[0]; at[j * 5 + i][1] = v[1]; }
        }
    interp2(5, 4, 3, s, net);
}

/* ------------------------------------------------------------ eval/map1 */

static void s_map1(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double cols[3 * 4] = { 1, 0, 0, 1, 0.1, 0.9, 0.3, 1, 0.2, 0.3, 1, 1 };
    double ctrl[9 * 4], at[9][2], c[4], cur[4];
    GLfloat f[4];
    int i;
    /* VERTEX_3 through nine centres on [2, 6] (Map1d), COLOR_4 of order 3;
     * the four glEvalCoord1 forms in turn, a plain vertex after them with
     * the current colour; glEvalCoord outside glBegin/glEnd draws nothing */
    gls_clear_to(e, 0, 0, 0, 255);
    curve9(0, 0, ctrl, at);
    g->Map1d(GL_MAP1_VERTEX_3, 2.0, 6.0, 3, 9, to_d(ctrl, 9, 3, 3));
    g->Map1f(GL_MAP1_COLOR_4, 2.0f, 6.0f, 4, 3, to_f(cols, 3, 4, 4));
    g->Enable(GL_MAP1_VERTEX_3);
    g->Enable(GL_MAP1_COLOR_4);
    set_colour(e, 4);
    colour(4, cur);
    g->EvalCoord1f(4.0f);
    g->Begin(GL_POINTS);
    for (i = 0; i < 9; i++) {
        GLfloat uf = (GLfloat)(2.0 + 0.5 * i);
        GLdouble ud = uf;
        switch (i & 3) {
        case 0: g->EvalCoord1f(uf); break;
        case 1: g->EvalCoord1fv(&uf); break;
        case 2: g->EvalCoord1d(ud); break;
        default: g->EvalCoord1dv(&ud); break;
        }
        dc1(cols, 3, 4, i / 8.0, c, NULL);
        m_point(e, at[i][0], at[i][1], c, 2);
    }
    g->Vertex2f(60.5f, 44.5f);
    g->End();
    m_point(e, 60.5, 44.5, cur, 1);
    gls_check(e, "VERTEX_3 and COLOR_4 at nine points");
    g->GetFloatv(GL_CURRENT_COLOR, f);
    gls_say(e, f[0] == (GLfloat)cur[0] && f[1] == (GLfloat)cur[1] && f[2] == (GLfloat)cur[2], "the current colour stays",
            "%d %d %d", (int)(f[0] * 255 + 0.5), (int)(f[1] * 255 + 0.5), (int)(f[2] * 255 + 0.5));
    /* VERTEX_4 over VERTEX_3: a rational curve (w = 1 + t) through the
     * centres shifted up, while VERTEX_3 stays on (its points would show);
     * no colour map: the current colour */
    gls_clear_to(e, 0, 0, 0, 255);
    g->Disable(GL_MAP1_COLOR_4);
    {
        double s[9 * 4], h[9 * 4];
        int k;
        curve9(0, 8, ctrl, at);
        for (i = 0; i < 9; i++) {
            double w = 1 + i / 8.0;
            s[i * 4] = at[i][0] * w;
            s[i * 4 + 1] = at[i][1] * w;
            s[i * 4 + 2] = 0;
            s[i * 4 + 3] = w;
        }
        for (k = 0; k < 4; k++) interp(9, s + k, 4, h + k, 4);
        g->Map1f(GL_MAP1_VERTEX_4, 2.0f, 6.0f, 5, 9, to_f(h, 9, 4, 5));
    }
    g->Enable(GL_MAP1_VERTEX_4);
    set_colour(e, 2);
    colour(2, cur);
    g->Begin(GL_POINTS);
    for (i = 0; i < 9; i++) {
        g->EvalCoord1f((GLfloat)(2.0 + 0.5 * i));
        m_point(e, at[i][0], at[i][1], cur, 1);
    }
    g->End();
    gls_check(e, "VERTEX_4 over VERTEX_3, rational, the current colour");
    /* no vertex map: nothing is issued */
    g->Disable(GL_MAP1_VERTEX_4);
    g->Disable(GL_MAP1_VERTEX_3);
    g->Enable(GL_MAP1_COLOR_4);
    g->Begin(GL_POINTS);
    for (i = 0; i < 9; i++) g->EvalCoord1f((GLfloat)(2.0 + 0.5 * i));
    g->End();
    gls_check(e, "no vertex map: no vertex");
    gls_expect_error(e, GL_NO_ERROR, "the calls");
}

/* ------------------------------------------------------------ eval/map2 */

static void s_map2(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    /* a 2 x 3 colour net (u fastest) */
    static const double cols[6 * 4] = { 1, 0, 0, 1, 0, 0, 1, 1, 0.2, 0.9, 0.1, 1,
                                        0.9, 0.8, 0.1, 1, 0.1, 0.2, 0.3, 1, 0.6, 0.1, 0.9, 1 };
    static double net[5 * 4 * 4];
    double at[20][2], c[4], cur[4];
    int i, j;
    /* VERTEX_3 through 5 x 4 centres on u [-1, 1], v [3, 0] (reversed),
     * given v fastest (Map2f, ustride 3 * 4 + 1, vstride 3); COLOR_4 of
     * orders 2 x 3 given u fastest through Map2d; the glEvalCoord2 forms */
    gls_clear_to(e, 0, 0, 0, 255);
    patch54(net, at);
    g->Map2f(GL_MAP2_VERTEX_3, -1.0f, 1.0f, 13, 5, 3.0f, 0.0f, 3, 4, to_f_vmajor(net, 5, 4, 3, 13, 3));
    g->Map2d(GL_MAP2_COLOR_4, -1.0, 1.0, 4, 2, 3.0, 0.0, 8, 3, to_d(cols, 6, 4, 4));
    g->Enable(GL_MAP2_VERTEX_3);
    g->Enable(GL_MAP2_COLOR_4);
    g->Begin(GL_POINTS);
    for (j = 0; j < 4; j++)
        for (i = 0; i < 5; i++) {
            GLfloat uv[2];
            GLdouble uvd[2];
            uv[0] = (GLfloat)(-1.0 + 0.5 * i);
            uv[1] = (GLfloat)(3.0 - j);
            uvd[0] = uv[0];
            uvd[1] = uv[1];
            switch ((i + j) & 3) {
            case 0: g->EvalCoord2f(uv[0], uv[1]); break;
            case 1: g->EvalCoord2fv(uv); break;
            case 2: g->EvalCoord2d(uvd[0], uvd[1]); break;
            default: g->EvalCoord2dv(uvd); break;
            }
            dc2(cols, 2, 3, 4, i / 4.0, j / 3.0, c, NULL, NULL);
            m_point(e, at[j * 5 + i][0], at[j * 5 + i][1], c, 2);
        }
    g->End();
    gls_check(e, "VERTEX_3 and COLOR_4 at 5 x 4 points");
    /* VERTEX_4 over VERTEX_3: w = 1 + t_u / 2 + t_v / 4, the patch moved
     * by (1, 1); the current colour */
    gls_clear_to(e, 0, 0, 0, 255);
    g->Disable(GL_MAP2_COLOR_4);
    {
        static double s[20 * 4], h[20 * 4];
        for (j = 0; j < 4; j++)
            for (i = 0; i < 5; i++) {
                double w = 1 + i / 8.0 + j / 12.0, *v = s + (j * 5 + i) * 4;
                v[0] = (at[j * 5 + i][0] + 1) * w;
                v[1] = (at[j * 5 + i][1] + 1) * w;
                v[2] = 0;
                v[3] = w;
            }
        interp2(5, 4, 4, s, h);
        g->Map2f(GL_MAP2_VERTEX_4, -1.0f, 1.0f, 4, 5, 3.0f, 0.0f, 20, 4, to_f(h, 20, 4, 4));
    }
    g->Enable(GL_MAP2_VERTEX_4);
    set_colour(e, 5);
    colour(5, cur);
    g->Begin(GL_POINTS);
    for (j = 0; j < 4; j++)
        for (i = 0; i < 5; i++) {
            g->EvalCoord2f((GLfloat)(-1.0 + 0.5 * i), (GLfloat)(3.0 - j));
            m_point(e, at[j * 5 + i][0] + 1, at[j * 5 + i][1] + 1, cur, 1);
        }
    g->End();
    gls_check(e, "VERTEX_4 over VERTEX_3, rational, the current colour");
    gls_expect_error(e, GL_NO_ERROR, "the calls");
}

/* ------------------------------------------------------------ eval/mesh1 */

static void s_mesh1(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double cols[2 * 4] = { 0.1, 0.2, 1, 1, 1, 0.9, 0.1, 1 };
    double ctrl[9 * 3], at[9][2], c[4];
    int i;
    curve9(0, 0, ctrl, at);
    g->Map1f(GL_MAP1_VERTEX_3, 2.0f, 6.0f, 3, 9, to_f(ctrl, 9, 3, 3));
    g->Map1f(GL_MAP1_COLOR_4, 2.0f, 6.0f, 4, 2, to_f(cols, 2, 4, 4));
    g->Enable(GL_MAP1_VERTEX_3);
    g->Enable(GL_MAP1_COLOR_4);
    /* GL_POINT over the grid 8 of [2, 6] */
    gls_clear_to(e, 0, 0, 0, 255);
    g->MapGrid1f(8, 2.0f, 6.0f);
    g->EvalMesh1(GL_POINT, 0, 8);
    for (i = 0; i < 9; i++) {
        dc1(cols, 2, 4, i / 8.0, c, NULL);
        m_point(e, at[i][0], at[i][1], c, 2);
    }
    gls_check(e, "GL_POINT");
    /* GL_LINE: one line strip (the current colour) of i 1..7, the grid
     * through glMapGrid1d; GL_FILL is no mode of glEvalMesh1 */
    gls_clear_to(e, 0, 0, 0, 255);
    g->Disable(GL_MAP1_COLOR_4);
    set_colour(e, 3);
    colour(3, c);
    g->MapGrid1d(8, 2.0, 6.0);
    g->EvalMesh1(GL_LINE, 1, 7);
    for (i = 1; i < 7; i++) gls_m_line(e, at[i][0], at[i][1], at[i + 1][0], at[i + 1][1], c);
    g->EvalMesh1(GL_FILL, 0, 8);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_FILL");
    gls_check(e, "GL_LINE of 1..7");
    /* glEvalPoint1 inside glBegin/glEnd is glEvalCoord1 at the grid point;
     * a grid of 4 over [6, 2] (reversed): the even points backwards */
    gls_clear_to(e, 0, 0, 0, 255);
    g->MapGrid1f(4, 6.0f, 2.0f);
    g->Begin(GL_POINTS);
    for (i = 0; i <= 4; i++) {
        g->EvalPoint1(i);
        m_point(e, at[8 - 2 * i][0], at[8 - 2 * i][1], c, 1);
    }
    g->End();
    gls_check(e, "glEvalPoint1, a reversed grid");
    gls_expect_error(e, GL_NO_ERROR, "the calls");
}

/* ------------------------------------------------------------ eval/mesh2 */

static void s_mesh2(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static double net[4 * 4 * 3], pts[7 * 5][3];   /* dc2 writes n = 3 values */
    double c[4], c2[4];
    int i, j, k;
    /* GL_FILL over a bent 4 x 4 net (the interior points moved), the grid
     * 6 x 4 of [0, 1]^2, the current colour; then GL_FILL of i 1..4, j 1..3
     * over it in another colour. Each quad is convex: judged as one */
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++) {
            double *v = net + (j * 4 + i) * 3;
            v[0] = 8 + 16 * i + (i == 1 || i == 2 ? (j == 1 ? 3 : j == 2 ? -2 : 0) : 0);
            v[1] = 6 + 12 * j + (j == 1 || j == 2 ? (i == 1 ? -3 : i == 2 ? 2 : 0) : 0);
            v[2] = 0;
        }
    for (j = 0; j <= 4; j++)
        for (i = 0; i <= 6; i++) dc2(net, 4, 4, 3, i / 6.0, j / 4.0, pts[j * 7 + i], NULL, NULL);
    gls_clear_to(e, 0, 0, 0, 255);
    g->Map2f(GL_MAP2_VERTEX_3, 0.0f, 1.0f, 3, 4, 0.0f, 1.0f, 12, 4, to_f(net, 16, 3, 3));
    g->Enable(GL_MAP2_VERTEX_3);
    g->MapGrid2f(6, 0.0f, 1.0f, 4, 0.0f, 1.0f);
    set_colour(e, 1);
    colour(1, c);
    g->EvalMesh2(GL_FILL, 0, 6, 0, 4);
    set_colour(e, 2);
    colour(2, c2);
    g->EvalMesh2(GL_FILL, 1, 4, 1, 3);
    for (k = 0; k < 2; k++)
        for (j = k ? 1 : 0; j < (k ? 3 : 4); j++)
            for (i = k ? 1 : 0; i < (k ? 4 : 6); i++) {
                double q[4][2];
                int a = j * 7 + i;
                q[0][0] = pts[a][0]; q[0][1] = pts[a][1];
                q[1][0] = pts[a + 1][0]; q[1][1] = pts[a + 1][1];
                q[2][0] = pts[a + 8][0]; q[2][1] = pts[a + 8][1];
                q[3][0] = pts[a + 7][0]; q[3][1] = pts[a + 7][1];
                m_convex(e, (const double (*)[2])q, 4, k ? c2 : c);
            }
    gls_check(e, "GL_FILL, a bent patch and a part of it");
    /* GL_FILL with an affine position and an affine colour (orders 2 x 2,
     * c11 = c10 + c01 - c00): the colour interpolated across each quad */
    {
        static const double pos[4 * 3] = { 6, 5, 0, 56, 9, 0, 10, 43, 0, 60, 47, 0 };
        static const double col[4 * 4] = { 0.2, 0.1, 0.9, 1, 0.9, 0.2, 0.5, 1, 0.1, 0.8, 0.6, 1, 0.8, 0.9, 0.2, 1 };
        gls_clear_to(e, 0, 0, 0, 255);
        g->Map2f(GL_MAP2_VERTEX_3, 0.0f, 1.0f, 3, 2, 0.0f, 1.0f, 6, 2, to_f(pos, 4, 3, 3));
        g->Map2f(GL_MAP2_COLOR_4, 0.0f, 1.0f, 4, 2, 0.0f, 1.0f, 8, 2, to_f(col, 4, 4, 4));
        g->Enable(GL_MAP2_COLOR_4);
        g->MapGrid2f(4, 0.0f, 1.0f, 3, 0.0f, 1.0f);
        g->EvalMesh2(GL_FILL, 0, 4, 0, 3);
        g->Disable(GL_MAP2_COLOR_4);
        for (j = 0; j < 3; j++)
            for (i = 0; i < 4; i++) {
                struct mv m[4];
                int q, kk;
                for (q = 0; q < 4; q++) {
                    int di = q == 1 || q == 2, dj = q >= 2;
                    double p[3], cc[4];
                    dc2(pos, 2, 2, 3, (i + di) / 4.0, (j + dj) / 3.0, p, NULL, NULL);
                    dc2(col, 2, 2, 4, (i + di) / 4.0, (j + dj) / 3.0, cc, NULL, NULL);
                    m[q] = gls_wv(p[0], p[1], NULL);
                    for (kk = 0; kk < 4; kk++) m[q].c[kk] = cc[kk];
                }
                gls_m_tri(e, &m[0], &m[1], &m[2], NULL);
                gls_m_tri(e, &m[0], &m[2], &m[3], NULL);
            }
        gls_check(e, "GL_FILL, the colour map interpolated");
    }
    /* GL_LINE over a plane on pixel centres, 8 x 6 cells of 6 pixels: the
     * rows' strips, then the columns'; then of i 2..5, j 1..3 in another
     * colour on a clear buffer */
    {
        static const double pos[4 * 3] = { 4.5, 4.5, 0, 52.5, 4.5, 0, 4.5, 40.5, 0, 52.5, 40.5, 0 };
        int r;
        g->Map2f(GL_MAP2_VERTEX_3, 0.0f, 1.0f, 3, 2, 0.0f, 1.0f, 6, 2, to_f(pos, 4, 3, 3));
        g->MapGrid2f(8, 0.0f, 1.0f, 6, 0.0f, 1.0f);
        for (r = 0; r < 2; r++) {
            int i0 = r ? 2 : 0, i1 = r ? 5 : 8, j0 = r ? 1 : 0, j1 = r ? 3 : 6;
            gls_clear_to(e, 0, 0, 0, 255);
            set_colour(e, r ? 4 : 3);
            colour(r ? 4 : 3, c);
            g->EvalMesh2(GL_LINE, i0, i1, j0, j1);
            for (j = j0; j <= j1; j++)
                for (i = i0; i < i1; i++) gls_m_line(e, 4.5 + 6 * i, 4.5 + 6 * j, 10.5 + 6 * i, 4.5 + 6 * j, c);
            for (i = i0; i <= i1; i++)
                for (j = j0; j < j1; j++) gls_m_line(e, 4.5 + 6 * i, 4.5 + 6 * j, 4.5 + 6 * i, 10.5 + 6 * j, c);
            gls_check(e, r ? "GL_LINE of i 2..5, j 1..3" : "GL_LINE");
        }
    }
    /* GL_POINT of i 1..3, j 0..2 over the 5 x 4 patch through centres;
     * glEvalPoint2 for the corners; an invalid mode draws nothing */
    {
        static double n54[5 * 4 * 3];
        double at[20][2];
        patch54(n54, at);
        gls_clear_to(e, 0, 0, 0, 255);
        g->Map2f(GL_MAP2_VERTEX_3, 0.0f, 1.0f, 3, 5, 0.0f, 1.0f, 15, 4, to_f(n54, 20, 3, 3));
        g->MapGrid2f(4, 0.0f, 1.0f, 3, 0.0f, 1.0f);
        set_colour(e, 5);
        colour(5, c);
        g->EvalMesh2(GL_POINT, 1, 3, 0, 2);
        for (j = 0; j <= 2; j++)
            for (i = 1; i <= 3; i++) m_point(e, at[j * 5 + i][0], at[j * 5 + i][1], c, 1);
        g->Begin(GL_POINTS);
        g->EvalPoint2(0, 0);
        g->EvalPoint2(4, 3);
        g->End();
        m_point(e, at[0][0], at[0][1], c, 1);
        m_point(e, at[19][0], at[19][1], c, 1);
        g->EvalMesh2(GL_POINTS, 0, 4, 0, 3);
        gls_expect_error(e, GL_INVALID_ENUM, "mode GL_POINTS");
        gls_check(e, "GL_POINT of i 1..3, j 0..2, glEvalPoint2");
    }
    gls_expect_error(e, GL_NO_ERROR, "the calls");
}

/* ------------------------------------------------------------ eval/normals */

/* the 10 x 7 points (window x 4.5 + 6 i, y 4.5 + 6 j) of a height field
 * drawn by EvalMesh2(GL_POINT) under lighting: x and y affine in u and v,
 * z a bicubic; the lit colour of each point from its normal */
#define NU 9
#define NV 6
static double hnet[4 * 4 * 3];

static void height_net(struct gls *e)
{
    static const double z[4][4] = { { 0, 4, -3, 2 }, { -5, 12, 9, -2 }, { 6, -8, 14, 3 }, { 1, -4, 5, -6 } };
    int i, j;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++) {
            double *v = hnet + (j * 4 + i) * 3;
            v[0] = 4.5 + 54.0 * i / 3 - e->w * 0.5;         /* lit_ortho's eye coordinates */
            v[1] = 4.5 + 36.0 * j / 3 - e->h * 0.5;
            v[2] = z[j][i] - 20;
        }
}

/* how the normal is got: 0 the current one, 1 GL_AUTO_NORMAL's, 2 the
 * normal map (corner normals, bilinear; GL_NORMALIZE on) */
static const double nmap[4 * 3] = { 0.3, 0.2, 1, -0.4, 0.1, 1, 0.2, -0.5, 1, -0.1, -0.3, 0.6 };

static void model_points(struct gls *e, const struct mlit *s, int how, double vsign, const double *cur)
{
    int i, j, k;
    for (j = 0; j <= NV; j++)
        for (i = 0; i <= NU; i++) {
            double tu = (double)i / NU, tv = (double)j / NV, p[3], du[3], dv[3], n[3], col[4] = { 1, 1, 1, 1 }, o[4];
            struct mv w;
            if (vsign < 0) tv = 1 - tv;     /* the domain [1, 0]: the grid's v runs the net backwards */
            dc2(hnet, 4, 4, 3, tu, tv, p, du, dv);
            if (how == 1) {
                for (k = 0; k < 3; k++) dv[k] *= vsign;   /* dp/dv by the map's own v */
                n[0] = du[1] * dv[2] - du[2] * dv[1];
                n[1] = du[2] * dv[0] - du[0] * dv[2];
                n[2] = du[0] * dv[1] - du[1] * dv[0];
                unit3(n);
            } else if (how == 2) {
                dc2(nmap, 2, 2, 3, tu, tv, n, NULL, NULL);
            } else {
                for (k = 0; k < 3; k++) n[k] = cur[k];
            }
            gls_m_lit(s, p, n, col, o);
            gls_lit_window(e, s, p, &w);
            m_point(e, w.x, w.y, o, 2);
        }
}

static void s_normals(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    /* lit apart from the field's normals near (0, 0, 1) and from (1, 1, 1) */
    static const double cur[3] = { -0.6, 0, 0.8 };
    struct mlit s;
    GLfloat f[3];
    int r;
    gls_lit_ortho(e);
    gls_mlit_init(&s);
    s.l[0].on = 1;
    s.l[0].pos[0] = 0.3; s.l[0].pos[1] = 0.4; s.l[0].pos[2] = 1; s.l[0].pos[3] = 0;
    s.l[0].dif[0] = 0.9; s.l[0].dif[1] = 0.8; s.l[0].dif[2] = 0.6;
    s.l[0].amb[0] = 0.05; s.l[0].amb[1] = 0.1; s.l[0].amb[2] = 0.05;
    s.mdif[0] = 1; s.mdif[1] = 1; s.mdif[2] = 1;
    s.normalize = 1;
    height_net(e);
    gls_mlit_apply(e, &s);
    g->Map2f(GL_MAP2_VERTEX_3, 0.0f, 1.0f, 3, 4, 0.0f, 1.0f, 12, 4, to_f(hnet, 16, 3, 3));
    g->Map2f(GL_MAP2_NORMAL, 0.0f, 1.0f, 3, 2, 0.0f, 1.0f, 6, 2, to_f(nmap, 4, 3, 3));
    g->Enable(GL_MAP2_VERTEX_3);
    g->MapGrid2f(NU, 0.0f, 1.0f, NV, 0.0f, 1.0f);
    for (r = 0; r < 6; r++) {
        static const char *what[6] = { "GL_AUTO_NORMAL", "GL_AUTO_NORMAL over the normal map", "the normal map",
                                       "neither: the current normal", "GL_AUTO_NORMAL, v reversed: facing away",
                                       "GL_AUTO_NORMAL of VERTEX_4" };
        static const int how[6] = { 1, 1, 2, 0, 1, 1 };
        gls_clear_to(e, 0, 0, 0, 255);
        g->Normal3f((GLfloat)cur[0], (GLfloat)cur[1], (GLfloat)cur[2]);    /* each case on its own; the last's stays */
        if (how[r] == 1) g->Enable(GL_AUTO_NORMAL);
        else g->Disable(GL_AUTO_NORMAL);
        if (r == 1 || r == 2) g->Enable(GL_MAP2_NORMAL);
        else g->Disable(GL_MAP2_NORMAL);
        if (r == 4) g->Map2f(GL_MAP2_VERTEX_3, 0.0f, 1.0f, 3, 4, 1.0f, 0.0f, 12, 4, to_f(hnet, 16, 3, 3));
        if (r == 5) {
            /* the same surface as homogeneous points (x w, y w, z w, w), w =
             * 1 + t_u / 2 + t_v / 3: degree 4 at most in each, so the 5 x 5
             * interpolation of its samples is it; x/w, y/w, z/w are the
             * height field's (the normal is the same) */
            static double sm[5 * 5 * 4], h[5 * 5 * 4];
            int i, j, k;
            for (j = 0; j < 5; j++)
                for (i = 0; i < 5; i++) {
                    double p[3], w = 1 + i / 8.0 + j / 12.0;
                    dc2(hnet, 4, 4, 3, i / 4.0, j / 4.0, p, NULL, NULL);
                    for (k = 0; k < 3; k++) sm[(j * 5 + i) * 4 + k] = p[k] * w;
                    sm[(j * 5 + i) * 4 + 3] = w;
                }
            interp2(5, 5, 4, sm, h);
            g->Map2f(GL_MAP2_VERTEX_4, 0.0f, 1.0f, 4, 5, 0.0f, 1.0f, 20, 5, to_f(h, 25, 4, 4));
            g->Enable(GL_MAP2_VERTEX_4);
        }
        g->EvalMesh2(GL_POINT, 0, NU, 0, NV);
        model_points(e, &s, how[r], r == 4 ? -1 : 1, cur);
        gls_check(e, what[r]);
        if (r == 4) g->Map2f(GL_MAP2_VERTEX_3, 0.0f, 1.0f, 3, 4, 0.0f, 1.0f, 12, 4, to_f(hnet, 16, 3, 3));
    }
    g->Disable(GL_MAP2_VERTEX_4);
    g->Disable(GL_AUTO_NORMAL);
    gls_lit_off(e);
    g->GetFloatv(GL_CURRENT_NORMAL, f);
    gls_say(e, f[0] == (GLfloat)cur[0] && f[1] == (GLfloat)cur[1] && f[2] == (GLfloat)cur[2], "the current normal stays",
            "%d %d %d (x1000)", (int)(f[0] * 1000), (int)(f[1] * 1000), (int)(f[2] * 1000));
    gls_expect_error(e, GL_NO_ERROR, "the calls");
}

/* ------------------------------------------------------------ eval/texcoords */

/* an 8 x 8 texture, GL_NEAREST, GL_REPLACE; 8 x 6 points on centres (x
 * 4.5 + 7 i, y 4.5 + 7 j) whose texture coordinates are maps; texel (i, j)
 * is what point (i, j) shows when the map gives s = (i + 0.5) / 8, t = (j +
 * 0.5) / 8 */
static void s_texcoords(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double pos[4 * 3] = { 4.5, 4.5, 0, 53.5, 4.5, 0, 4.5, 39.5, 0, 53.5, 39.5, 0 };
    static struct mt t;
    int r, i, j;
    gls_mt_init(&t, 8, 8, MB_RGBA);
    gls_mt_pattern(&t, 8, 8, 3);
    t.minf = t.magf = GL_NEAREST;
    gls_tex_upload(e, &t, 0, GL_RGBA, GL_RGBA);
    gls_tex_params(e, &t);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Map2f(GL_MAP2_VERTEX_3, 0.0f, 1.0f, 3, 2, 0.0f, 1.0f, 6, 2, to_f(pos, 4, 3, 3));
    g->Enable(GL_MAP2_VERTEX_3);
    g->MapGrid2f(7, 0.0f, 1.0f, 5, 0.0f, 1.0f);
    g->TexCoord2f(0.9f, 0.9f);      /* the current coordinates: texel (7, 7), if a map's were not used */
    for (r = 0; r < 5; r++) {
        static const char *what[5] = { "TEXTURE_COORD_2", "TEXTURE_COORD_2 over 1", "TEXTURE_COORD_1: t is 0",
                                       "TEXTURE_COORD_4 over 2 and 3: projected", "TEXTURE_COORD_3" };
        /* s = (0.5 + 7 t_u) / 8, t = (0.5 + 5 t_v) / 8 (the corners of an
         * affine map); the TC1 map's s the same; the TC4 map is that times
         * q = 2, the TC3 one has r = 0.7; a TC2 map mirrored in s while TC4
         * is on would show */
        double tc[4][4];
        GLfloat buf[4 * 4];
        int k;
        gls_clear_to(e, 0, 0, 0, 255);
        for (k = 0; k < 4; k++) {
            int iu = k & 1, jv = k >> 1;
            tc[k][0] = (0.5 + 7 * iu) / 8;
            tc[k][1] = (0.5 + 5 * jv) / 8;
            tc[k][2] = 0.7;
            tc[k][3] = 1;
        }
        for (k = 0; k < 4; k++) {
            int q;
            for (q = 0; q < 4; q++) buf[k * 4 + q] = (GLfloat)tc[k][q];
            if (r == 3) {
                for (q = 0; q < 4; q++) buf[k * 4 + q] = (GLfloat)(tc[k][q] * 2);
                buf[k * 4 + 2] = 0;
            }
        }
        if (r == 0 || r == 1) g->Map2f(GL_MAP2_TEXTURE_COORD_2, 0.0f, 1.0f, 4, 2, 0.0f, 1.0f, 8, 2, buf);
        if (r == 1 || r == 2) g->Map2f(GL_MAP2_TEXTURE_COORD_1, 0.0f, 1.0f, 4, 2, 0.0f, 1.0f, 8, 2, buf);
        if (r == 3) {
            GLfloat mir[4 * 2];
            for (k = 0; k < 4; k++) {
                mir[k * 2] = (GLfloat)(1 - tc[k][0]);
                mir[k * 2 + 1] = (GLfloat)tc[k][1];
            }
            g->Map2f(GL_MAP2_TEXTURE_COORD_4, 0.0f, 1.0f, 4, 2, 0.0f, 1.0f, 8, 2, buf);
            g->Map2f(GL_MAP2_TEXTURE_COORD_2, 0.0f, 1.0f, 2, 2, 0.0f, 1.0f, 4, 2, mir);
            g->Map2f(GL_MAP2_TEXTURE_COORD_3, 0.0f, 1.0f, 2, 2, 0.0f, 1.0f, 4, 2, mir);   /* stride 2 < 3: an error */
            gls_expect_error(e, GL_INVALID_VALUE, "a stride below the size");
            g->Enable(GL_MAP2_TEXTURE_COORD_3);
            g->Enable(GL_MAP2_TEXTURE_COORD_4);
        }
        if (r == 4) g->Map2f(GL_MAP2_TEXTURE_COORD_3, 0.0f, 1.0f, 4, 2, 0.0f, 1.0f, 8, 2, buf);
        if (r <= 3) g->Enable(GL_MAP2_TEXTURE_COORD_2);
        if (r == 1 || r == 2) g->Enable(GL_MAP2_TEXTURE_COORD_1);
        if (r == 2) g->Disable(GL_MAP2_TEXTURE_COORD_2);
        if (r == 4) {
            g->Disable(GL_MAP2_TEXTURE_COORD_4);
            g->Disable(GL_MAP2_TEXTURE_COORD_2);
            g->Enable(GL_MAP2_TEXTURE_COORD_3);
        }
        g->EvalMesh2(GL_POINT, 0, 7, 0, 5);
        for (j = 0; j <= 5; j++)
            for (i = 0; i <= 7; i++) {
                double c[4];
                gls_mt_texel(&t, 0, i, r == 2 ? 0 : j, c);
                m_point(e, 4.5 + 7 * i, 4.5 + 7 * j, c, 1);
            }
        gls_check(e, what[r]);
        for (k = 0; k < 4; k++) g->Disable(GL_MAP2_TEXTURE_COORD_1 + (GLenum)k);
    }
    /* one dimension: MAP1_TEXTURE_COORD_2 along a row, glEvalMesh1 */
    {
        static const double l[2 * 3] = { 4.5, 25.5, 0, 53.5, 25.5, 0 };
        static const GLfloat tc1[2 * 2] = { 0.5f / 8, 7.5f / 8, 7.5f / 8, 0.5f / 8 };
        gls_clear_to(e, 0, 0, 0, 255);
        g->Map1f(GL_MAP1_VERTEX_3, 0.0f, 7.0f, 3, 2, to_f(l, 2, 3, 3));
        g->Map1f(GL_MAP1_TEXTURE_COORD_2, 0.0f, 7.0f, 2, 2, tc1);
        g->Enable(GL_MAP1_VERTEX_3);
        g->Enable(GL_MAP1_TEXTURE_COORD_2);
        g->MapGrid1f(7, 0.0f, 7.0f);
        g->EvalMesh1(GL_POINT, 0, 7);
        for (i = 0; i <= 7; i++) {
            double c[4];
            gls_mt_texel(&t, 0, i, 7 - i, c);
            m_point(e, 4.5 + 7 * i, 25.5, c, 1);
        }
        gls_check(e, "MAP1_TEXTURE_COORD_2");
    }
    g->Disable(GL_TEXTURE_2D);
    gls_expect_error(e, GL_NO_ERROR, "the calls");
}

/* ------------------------------------------------------------ eval/getmap */

static const int comps[9] = { 4, 1, 3, 1, 2, 3, 4, 3, 4 };

static void s_getmap(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat init[9][4] = { { 1, 1, 1, 1 }, { 1 }, { 0, 0, 1 }, { 0 }, { 0, 0 }, { 0, 0, 0 },
                                        { 0, 0, 0, 1 }, { 0, 0, 0 }, { 0, 0, 0, 1 } };
    GLfloat f[64];
    GLdouble d[8];
    GLint iv[8];
    GLboolean b[2];
    int t, k, q, ok = 1;
    /* each target as the reset left it (GL's initial map: order 1 on [0, 1], the initial value) */
    for (t = 0; t < 2; t++)
        for (k = 0; k < 9; k++) {
            GLenum target = (t ? GL_MAP2_COLOR_4 : GL_MAP1_COLOR_4) + (GLenum)k;
            for (q = 0; q < 8; q++) f[q] = -5;
            g->GetMapfv(target, GL_ORDER, f);
            ok &= f[0] == 1 && (!t || f[1] == 1) && f[t ? 2 : 1] == -5;
            g->GetMapfv(target, GL_DOMAIN, f);
            ok &= f[0] == 0 && f[1] == 1 && (!t || (f[2] == 0 && f[3] == 1));
            for (q = 0; q < 8; q++) f[q] = -5;
            g->GetMapfv(target, GL_COEFF, f);
            for (q = 0; q < comps[k]; q++) ok &= f[q] == init[k][q];
            ok &= f[comps[k]] == -5;
            ok &= g->IsEnabled(target) == GL_FALSE;
        }
    gls_say(e, ok, "the initial maps", "order 1, domain [0, 1], the initial values, off");
    /* a map back: order, domain, its points in each type (integers rounded) */
    {
        static const GLfloat p[3 * 4] = { 1.25f, -2.75f, 3.5f, 0, 0, 0, 7, 8, 9, 0, 0, 0 };
        g->Map1f(GL_MAP1_NORMAL, -1.5f, 2.25f, 6, 2, p);
        g->GetMapiv(GL_MAP1_NORMAL, GL_ORDER, iv);
        g->GetMapdv(GL_MAP1_NORMAL, GL_DOMAIN, d);
        ok = iv[0] == 2 && d[0] == -1.5 && d[1] == 2.25;
        g->GetMapfv(GL_MAP1_NORMAL, GL_COEFF, f);
        ok &= f[0] == 1.25f && f[1] == -2.75f && f[2] == 3.5f && f[3] == 7 && f[4] == 8 && f[5] == 9;
        g->GetMapiv(GL_MAP1_NORMAL, GL_COEFF, iv);
        ok &= iv[0] == 1 && iv[1] == -3 && iv[2] >= 3 && iv[2] <= 4 && iv[3] == 7;   /* 3.5: either way of nearest */
        g->GetMapiv(GL_MAP1_NORMAL, GL_DOMAIN, iv);
        ok &= (iv[0] == -1 || iv[0] == -2) && iv[1] == 2;
        g->GetMapdv(GL_MAP1_NORMAL, GL_COEFF, d);
        ok &= d[0] == 1.25 && d[5] == 9;
        gls_say(e, ok, "glGetMap of a 1D map", "fv, dv, iv");
    }
    /* a 2D map's order and domain */
    {
        static const GLdouble p[2 * 3 * 2] = { 0 };
        g->Map2d(GL_MAP2_TEXTURE_COORD_2, 3, 5, 2, 2, -1, -4, 4, 3, p);
        g->GetMapiv(GL_MAP2_TEXTURE_COORD_2, GL_ORDER, iv);
        g->GetMapfv(GL_MAP2_TEXTURE_COORD_2, GL_DOMAIN, f);
        gls_say(e, iv[0] == 2 && iv[1] == 3 && f[0] == 3 && f[1] == 5 && f[2] == -1 && f[3] == -4,
                "glGetMap of a 2D map", "order %d x %d", iv[0], iv[1]);
    }
    /* the grids and the enables through glGet */
    g->MapGrid1f(7, -2.5f, 4.25f);
    g->MapGrid2d(3, 1.5, 2.5, 9, -1.0, -3.0);
    g->GetFloatv(GL_MAP1_GRID_DOMAIN, f);
    g->GetIntegerv(GL_MAP1_GRID_SEGMENTS, iv);
    ok = f[0] == -2.5f && f[1] == 4.25f && iv[0] == 7;
    g->GetDoublev(GL_MAP2_GRID_DOMAIN, d);
    g->GetIntegerv(GL_MAP2_GRID_SEGMENTS, iv);
    ok &= d[0] == 1.5 && d[1] == 2.5 && d[2] == -1.0 && d[3] == -3.0 && iv[0] == 3 && iv[1] == 9;
    gls_say(e, ok, "the grids", "GL_MAP1_GRID_*, GL_MAP2_GRID_*");
    g->Enable(GL_MAP2_VERTEX_4);
    g->Enable(GL_AUTO_NORMAL);
    g->GetBooleanv(GL_MAP2_VERTEX_4, &b[0]);
    g->GetBooleanv(GL_AUTO_NORMAL, &b[1]);
    ok = b[0] == GL_TRUE && b[1] == GL_TRUE && g->IsEnabled(GL_MAP2_VERTEX_4) && !g->IsEnabled(GL_MAP2_VERTEX_3);
    g->Disable(GL_MAP2_VERTEX_4);
    g->Disable(GL_AUTO_NORMAL);
    ok &= !g->IsEnabled(GL_MAP2_VERTEX_4) && !g->IsEnabled(GL_AUTO_NORMAL);
    gls_say(e, ok, "the enables", "GL_MAP2_VERTEX_4, GL_AUTO_NORMAL");
    gls_expect_error(e, GL_NO_ERROR, "the queries");
    /* the errors (5.1, 6.1.3) */
    {
        static const GLfloat p[MAXO * 4] = { 0 };
        g->Map1f(GL_MAP2_VERTEX_3, 0, 1, 3, 2, p);
        gls_expect_error(e, GL_INVALID_ENUM, "glMap1 of a 2D target");
        g->Map2f(GL_MAP1_VERTEX_3, 0, 1, 3, 2, 0, 1, 6, 2, p);
        gls_expect_error(e, GL_INVALID_ENUM, "glMap2 of a 1D target");
        g->Map1f(GL_MAP1_VERTEX_3, 1, 1, 3, 2, p);
        gls_expect_error(e, GL_INVALID_VALUE, "u1 = u2");
        g->Map2f(GL_MAP2_VERTEX_3, 0, 1, 3, 2, 2, 2, 6, 2, p);
        gls_expect_error(e, GL_INVALID_VALUE, "v1 = v2");
        g->Map1f(GL_MAP1_VERTEX_4, 0, 1, 3, 2, p);
        gls_expect_error(e, GL_INVALID_VALUE, "a stride below the size");
        g->Map2f(GL_MAP2_COLOR_4, 0, 1, 4, 2, 0, 1, 3, 2, p);
        gls_expect_error(e, GL_INVALID_VALUE, "a v stride below the size");
        g->Map1f(GL_MAP1_VERTEX_3, 0, 1, 3, 0, p);
        gls_expect_error(e, GL_INVALID_VALUE, "order 0");
        g->Map2f(GL_MAP2_VERTEX_3, 0, 1, 3, 2, 0, 1, 6, 0, p);
        gls_expect_error(e, GL_INVALID_VALUE, "v order 0");
        g->MapGrid1f(0, 0, 1);
        gls_expect_error(e, GL_INVALID_VALUE, "a grid of 0");
        g->MapGrid2f(2, 0, 1, -1, 0, 1);
        gls_expect_error(e, GL_INVALID_VALUE, "a v grid of -1");
        g->EvalMesh1(GL_FILL, 0, 1);
        gls_expect_error(e, GL_INVALID_ENUM, "glEvalMesh1(GL_FILL)");
        g->GetMapfv(GL_MAP1_VERTEX_3, GL_MAP1_VERTEX_3, f);
        gls_expect_error(e, GL_INVALID_ENUM, "glGetMap of no query");
        g->GetMapfv(GL_AUTO_NORMAL, GL_ORDER, f);
        gls_expect_error(e, GL_INVALID_ENUM, "glGetMap of no map");
        g->GetMapfv(GL_MAP1_VERTEX_3, GL_ORDER, f);
        gls_say(e, f[0] == 1, "the errors left the map", "order %d", (int)f[0]);
        g->Begin(GL_POINTS);
        g->EvalCoord1f(0.5f);
        g->EvalPoint2(0, 0);
        g->End();
        gls_expect_error(e, GL_NO_ERROR, "glEvalCoord, glEvalPoint inside glBegin/glEnd");
        g->Begin(GL_POINTS);
        g->Map1f(GL_MAP1_VERTEX_3, 0, 1, 3, 2, p);
        g->End();
        gls_expect_error(e, GL_INVALID_OPERATION, "glMap1 inside glBegin/glEnd");
        g->Begin(GL_POINTS);
        g->MapGrid2f(2, 0, 1, 2, 0, 1);
        g->End();
        gls_expect_error(e, GL_INVALID_OPERATION, "glMapGrid2 inside glBegin/glEnd");
        g->Begin(GL_POINTS);
        g->EvalMesh2(GL_FILL, 0, 1, 0, 1);
        g->End();
        gls_expect_error(e, GL_INVALID_OPERATION, "glEvalMesh2 inside glBegin/glEnd");
        g->Begin(GL_POINTS);
        g->GetMapiv(GL_MAP1_VERTEX_3, GL_ORDER, iv);
        g->End();
        gls_expect_error(e, GL_INVALID_OPERATION, "glGetMap inside glBegin/glEnd");
        if (e->ext.ActiveTextureARB) {      /* GL 1.2.1 F.2.13 (ARB_multitexture) */
            e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
            g->Map1f(GL_MAP1_TEXTURE_COORD_2, 0, 1, 2, 2, p);
            e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
            gls_expect_error(e, GL_INVALID_OPERATION, "glMap1 with unit 1 active");
        }
    }
}

/* a 2D map's control points come back with the u index fastest (glGetMap's
 * reference page: "incrementing the uorder index quickly and the vorder
 * index after each row"), whatever order the program gave them in */
static void s_getmap_order(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat p[2 * 3 * 3], f[18];
    int i, j, q, ok = 1;
    for (q = 0; q < 18; q++) p[q] = (GLfloat)q;
    g->Map2f(GL_MAP2_NORMAL, 0, 1, 9, 2, 0, 1, 3, 3, p);    /* uorder 2, vorder 3, given v fastest */
    g->GetMapfv(GL_MAP2_NORMAL, GL_COEFF, f);
    for (j = 0; j < 3; j++)
        for (i = 0; i < 2; i++)
            for (q = 0; q < 3; q++) ok &= f[(j * 2 + i) * 3 + q] == p[i * 9 + j * 3 + q];
    gls_say(e, ok, "GL_COEFF of a 2 x 3 map", "the u index fastest: %d %d %d %d", (int)f[0], (int)f[3], (int)f[6],
            (int)f[9]);
    gls_expect_error(e, GL_NO_ERROR, "the calls");
}

/* ------------------------------------------------------------ eval/order-max */

/* GL_MAX_EVAL_ORDER: the curve of map1 raised to that order (the same
 * curve, so the same nine centres) and a colour map of that order with
 * free control points; one order more is GL_INVALID_VALUE and leaves the
 * map; a 2D map of that order in u */
static void s_order_max(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static double ctrl[MAXO * 4], col[MAXO * 4];
    double at[9][2], c[4];
    GLint n = 0;
    int i, k, order;
    g->GetIntegerv(GL_MAX_EVAL_ORDER, &n);
    if (g->GetError() != GL_NO_ERROR) {
        gls_note(e, "GL_MAX_EVAL_ORDER not reported yet (caps.c pending): order 30 drawn");
        n = MAXO;
    } else {
        gls_say(e, n >= 8, "GL_MAX_EVAL_ORDER", "%d (GL 1.1: at least 8)", n);
    }
    order = n > MAXO ? MAXO : n;
    curve9(0, 0, ctrl, at);
    elevate(ctrl, 9, order, 3);
    for (i = 0; i < order; i++)
        for (k = 0; k < 4; k++) col[i * 4 + k] = k == 3 ? 1 : (double)((i * 7 + k * 5) % 11) / 10;
    gls_clear_to(e, 0, 0, 0, 255);
    g->Map1f(GL_MAP1_VERTEX_3, 0.0f, 1.0f, 3, order, to_f(ctrl, order, 3, 3));
    g->Map1f(GL_MAP1_COLOR_4, 0.0f, 1.0f, 4, order, to_f(col, order, 4, 4));
    g->Enable(GL_MAP1_VERTEX_3);
    g->Enable(GL_MAP1_COLOR_4);
    g->Map1f(GL_MAP1_VERTEX_3, 0.0f, 1.0f, 3, order + 1, fbuf);
    gls_expect_error(e, GL_INVALID_VALUE, "one order more");
    g->MapGrid1f(8, 0.0f, 1.0f);
    g->EvalMesh1(GL_POINT, 0, 8);
    for (i = 0; i < 9; i++) {
        dc1(col, order, 4, i / 8.0, c, NULL);
        m_point(e, at[i][0], at[i][1], c, 2);
    }
    gls_check(e, "order GL_MAX_EVAL_ORDER");
    /* 2D: the 5 x 4 patch through centres raised to that order in u */
    {
        static double n54[5 * 4 * 3], net[MAXO * 4 * 3];
        double at2[20][2], row[MAXO * 3];
        int j;
        patch54(n54, at2);
        for (j = 0; j < 4; j++) {
            for (i = 0; i < 5 * 3; i++) row[i] = n54[j * 15 + i];
            elevate(row, 5, order, 3);
            for (i = 0; i < order * 3; i++) net[j * order * 3 + i] = row[i];
        }
        g->Disable(GL_MAP1_VERTEX_3);
        g->Disable(GL_MAP1_COLOR_4);
        gls_clear_to(e, 0, 0, 0, 255);
        g->Map2f(GL_MAP2_VERTEX_3, 0.0f, 1.0f, 3, order, 0.0f, 1.0f, 3 * order, 4, to_f(net, order * 4, 3, 3));
        g->Enable(GL_MAP2_VERTEX_3);
        g->MapGrid2f(4, 0.0f, 1.0f, 3, 0.0f, 1.0f);
        set_colour(e, 3);
        colour(3, c);
        g->EvalMesh2(GL_POINT, 0, 4, 0, 3);
        for (i = 0; i < 20; i++) m_point(e, at2[i][0], at2[i][1], c, 1);
        gls_check(e, "a 2D map of order GL_MAX_EVAL_ORDER x 4");
    }
    gls_expect_error(e, GL_NO_ERROR, "the calls");
}

const struct gls_scene gls_scenes_eval[] = {
    { "eval", "map1", s_map1 },
    { "eval", "map2", s_map2 },
    { "eval", "mesh1", s_mesh1 },
    { "eval", "mesh2", s_mesh2 },
    { "eval", "normals", s_normals },
    { "eval", "texcoords", s_texcoords },
    { "eval", "getmap", s_getmap },
    { "eval", "getmap-order", s_getmap_order },
    { "eval", "order-max", s_order_max },
    { NULL, NULL, NULL },
};

/* before every scene: every map back to GL's initial one (order 1 on [0,
 * 1], the target's initial value: what a program can see of it), the
 * enables off, the grids at 1 over [0, 1] */
void gls_reset_eval(struct gls *e)
{
    static const GLfloat init[9][4] = { { 1, 1, 1, 1 }, { 1, 0, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 },
                                        { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 } };
    const struct gls_gl *g = &e->gl;
    int k;
    for (k = 0; k < 9; k++) {
        g->Map1f(GL_MAP1_COLOR_4 + (GLenum)k, 0.0f, 1.0f, comps[k], 1, init[k]);
        g->Map2f(GL_MAP2_COLOR_4 + (GLenum)k, 0.0f, 1.0f, comps[k], 1, 0.0f, 1.0f, comps[k], 1, init[k]);
        g->Disable(GL_MAP1_COLOR_4 + (GLenum)k);
        g->Disable(GL_MAP2_COLOR_4 + (GLenum)k);
    }
    g->Disable(GL_AUTO_NORMAL);
    g->MapGrid1f(1, 0.0f, 1.0f);
    g->MapGrid2f(1, 0.0f, 1.0f, 1, 0.0f, 1.0f);
}
