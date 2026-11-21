/* SPDX-License-Identifier: MIT */
/*
 * test_gl_eval.c - evaluators (GL 1.1 5.1; docs/history/plans/gl11-plan.md WP6)
 * against a reference written from the specification: every map is a
 * Bezier curve or tensor-product patch, evaluated here by de Casteljau's
 * construction in double (independent of eval.c's Horner scheme), its
 * derivatives from the construction's last level. Random maps of every
 * target, order 1..30, stride and domain (reversed ones too) are drawn
 * through glEvalCoord into immediate mode and the vertices glBegin
 * collected are compared with the reference; then the precedences (vertex
 * 4 over 3, the texture map with the most coordinates, GL_AUTO_NORMAL over
 * the normal map), the current values left alone, the meshes' primitives
 * and grid points (exact ends) in the ring, glGetMap, glGet of the grids,
 * and the errors.
 */
#include "gltest.h"

#define X(name) ((gl_pfn_##name)gl_ext_table[GL_X_##name])
#define MAXO 30

static u32 rng = 12345u;
static double rnd(double lo, double hi)
{
    rng = rng * 1103515245u + 12345u;
    return lo + (hi - lo) * (double)((rng >> 8) & 0xffffff) / 16777216.0;
}
static int rndi(int lo, int hi) { return lo + (int)rnd(0, hi - lo + 1 - 1e-9); }

static double dabs(double v) { return v < 0 ? -v : v; }
static double dsqrt(double v)
{
    double s = v > 1 ? v : 1;
    int n;
    if (v <= 0) return 0;
    for (n = 0; n < 80; n++) s = 0.5 * (s + v / s);
    return s;
}

/* de Casteljau of `order` points of n values (stride n) at t: the point
 * and the derivative by t ((order - 1) (b - a) of the last level) */
static void dc(const double *p, int order, int n, double t, double *out, double *d)
{
    double w[MAXO * 4], a[4], b[4];
    int r, i, k;
    for (i = 0; i < order * n; i++) w[i] = p[i];
    if (order == 1) {
        for (k = 0; k < n; k++) {
            out[k] = w[k];
            if (d) d[k] = 0;
        }
        return;
    }
    for (r = 1; r < order - 1; r++)
        for (i = 0; i < order - r; i++)
            for (k = 0; k < n; k++) w[i * n + k] = (1 - t) * w[i * n + k] + t * w[(i + 1) * n + k];
    for (k = 0; k < n; k++) {
        a[k] = w[k];
        b[k] = w[n + k];
        out[k] = (1 - t) * a[k] + t * b[k];
        if (d) d[k] = (order - 1) * (b[k] - a[k]);
    }
}

/* a patch (u fastest, uo x vo points of n values) at (tu, tv): the point and
 * the derivatives by tu and tv */
static void dc2(const double *p, int uo, int vo, int n, double tu, double tv, double *out, double *du, double *dv)
{
    double rows[MAXO * 4], rowsd[MAXO * 4], tmp[4];
    int j, k;
    for (j = 0; j < vo; j++) {
        dc(p + j * uo * n, uo, n, tu, tmp, rowsd + j * n);
        for (k = 0; k < n; k++) rows[j * n + k] = tmp[k];
    }
    dc(rows, vo, n, tv, out, dv);
    dc(rowsd, vo, n, tv, du, NULL);
}

static const int comps[9] = { 4, 1, 3, 1, 2, 3, 4, 3, 4 };

/* the last vertex glBegin collected: position, colour (bytes), normal and
 * unit 0's coordinates (the wide layout has all; the compact s, t) */
struct got { double pos[4]; int col[4]; double nrm[3], tc[4]; };
static void last_vertex(struct got *o)
{
    int k;
    if (C->imm_wide) {
        const struct gl_vtxw *v = (const struct gl_vtxw *)C->vbuf + C->nv - 1;
        for (k = 0; k < 4; k++) { o->pos[k] = v->pos[k]; o->col[k] = v->col[k]; o->tc[k] = v->tc[0][k]; }
        for (k = 0; k < 3; k++) o->nrm[k] = v->nrm[k];
    } else {
        const struct gl_vtx *v = (const struct gl_vtx *)C->vbuf + C->nv - 1;
        for (k = 0; k < 4; k++) { o->pos[k] = v->pos[k]; o->col[k] = v->col[k]; }
        o->tc[0] = v->tc0[0];
        o->tc[1] = v->tc0[1];
        o->tc[2] = 0;
        o->tc[3] = 1;
        o->nrm[0] = o->nrm[1] = o->nrm[2] = -99;
    }
}

/* lighting with a light: immediate mode takes the wide layout (ffmap.c gl_ffmap_needs) */
static void wide(int on)
{
    if (on) {
        G(Enable)(GL_LIGHTING);
        G(Enable)(GL_LIGHT0);
    } else {
        G(Disable)(GL_LIGHTING);
        G(Disable)(GL_LIGHT0);
    }
}

static int near(double got, double want, double scale)
{
    return dabs(got - want) <= 2e-5 * (scale > 1 ? scale : 1);
}

static int ubyte_of(double c)
{
    c = c < 0 ? 0 : c > 1 ? 1 : c;
    return (int)(c * 255.0 + 0.5);
}

/* random control points of target k into a strided array of floats and
 * doubles, the tight reference copy (u fastest), and their magnitude */
static GLfloat pf[MAXO * MAXO * 8];
static GLdouble pd[MAXO * MAXO * 8];
static double ref[MAXO * MAXO * 4];
static double fill_points(int k, int uo, int vo, int ustride, int vstride, double lo, double hi)
{
    int i, j, q, n = comps[k];
    double big = 0;
    for (i = 0; i < MAXO * MAXO * 8; i++) { pf[i] = -777.0f; pd[i] = -777.0; }
    for (j = 0; j < vo; j++)
        for (i = 0; i < uo; i++)
            for (q = 0; q < n; q++) {
                double v = rnd(lo, hi);
                if (k == 8 && q == 3) v = rnd(0.5, 2.0);          /* w of VERTEX_4 kept positive */
                pf[j * vstride + i * ustride + q] = (GLfloat)v;
                pd[j * vstride + i * ustride + q] = (GLfloat)v;   /* the same value both ways */
                ref[(j * uo + i) * n + q] = (GLfloat)v;
                if (dabs(v) > big) big = dabs(v);
            }
    return big;
}

/* ------------------------------------------------------------ one-dimensional maps */

static void test_map1_random(void)
{
    int trial;
    wide(1);             /* the wide layout: the normal and r, q reach the vertex */
    for (trial = 0; trial < 300; trial++) {
        int k = trial % 9, order = trial < 9 ? 1 : trial < 18 ? MAXO : rndi(1, MAXO), n = comps[k];
        int stride = n + rndi(0, 3), dbl = trial & 1, i;
        double u1 = rnd(-3, 3), u2 = u1 + (rnd(0, 1) < 0.5 ? -1 : 1) * rnd(0.25, 4), big, sc, want[4], vpos[4];
        GLdouble cur;
        if (k == 1) continue;           /* the index map draws nothing (E1); getmap below */
        big = fill_points(k, order, 1, stride, 0, k == 0 ? 0.0 : -20.0, k == 0 ? 1.0 : 20.0);
        if (dbl) G(Map1d)(GL_MAP1_COLOR_4 + (GLenum)k, u1, u2, stride, order, pd);
        else G(Map1f)(GL_MAP1_COLOR_4 + (GLenum)k, (GLfloat)u1, (GLfloat)u2, stride, order, pf);
        CHECKF(G(GetError)() == GL_NO_ERROR, "trial %d", trial);
        /* the vertex map: VERTEX_3 itself, or a fixed straight one under the others */
        if (k != 7 && k != 8) {
            static const GLfloat line[6] = { 0, 0, 0, 10, 20, 30 };
            G(Map1f)(GL_MAP1_VERTEX_3, (GLfloat)u1, (GLfloat)u2, 3, 2, line);
            G(Enable)(GL_MAP1_VERTEX_3);
        }
        G(Enable)(GL_MAP1_COLOR_4 + (GLenum)k);
        for (i = 0; i < 6; i++) {
            double u = i == 0 ? u1 : i == 1 ? u2 : rnd(u1 - 0.5, u2 + 0.5), t;
            struct got o;
            t = ((double)(GLfloat)u - (double)(GLfloat)u1) / ((double)(GLfloat)u2 - (double)(GLfloat)u1);
            G(Begin)(GL_POINTS);
            cur = (GLfloat)u;
            if (i & 1) G(EvalCoord1f)((GLfloat)u);
            else ((gl_pfn_EvalCoord1dv)gl_entry_table[GL_E_EvalCoord1dv])(&cur);
            CHECKF(C->nv == 1, "trial %d: a vertex", trial);
            if (C->nv != 1) { G(End)(); continue; }
            last_vertex(&o);
            G(End)();
            /* the scale of the rounding: the control points' magnitude times the
             * sum of the basis' absolute values, (|t| + |1 - t|)^(order - 1) */
            {
                double f = dabs(t) + dabs(1 - t);
                int q;
                sc = big;
                for (q = 1; q < order; q++) sc *= f;
                if (k == 8) sc *= 4;
            }
            dc(ref, order, n, t, want, NULL);
            vpos[0] = 10 * t; vpos[1] = 20 * t; vpos[2] = 30 * t;
            if (k == 7 || k == 8) {
                int q;
                for (q = 0; q < 3; q++) vpos[q] = want[q];        /* VERTEX_4: with its w */
            }
            CHECKF(near(o.pos[0], vpos[0], sc) && near(o.pos[1], vpos[1], sc) && near(o.pos[2], vpos[2], sc) &&
                   (k == 8 ? near(o.pos[3], want[3], sc) : o.pos[3] == 1.0), "trial %d k %d order %d: pos %g %g %g want %g %g %g", trial, k, order, o.pos[0],
                   o.pos[1], o.pos[2], vpos[0], vpos[1], vpos[2]);
            if (k == 0) {
                int q, okc = 1;
                for (q = 0; q < 4; q++) okc &= dabs(o.col[q] - ubyte_of(want[q])) <= 1;
                CHECKF(okc, "trial %d: colour %d %d %d %d", trial, o.col[0], o.col[1], o.col[2], o.col[3]);
            } else {
                CHECKF(o.col[0] == 10 && o.col[1] == 20 && o.col[2] == 30 && o.col[3] == 40, "trial %d: the current colour",
                       trial);
            }
            if (k == 2)
                CHECKF(near(o.nrm[0], want[0], sc) && near(o.nrm[1], want[1], sc) && near(o.nrm[2], want[2], sc),
                       "trial %d: normal %g %g %g want %g %g %g", trial, o.nrm[0], o.nrm[1], o.nrm[2], want[0], want[1],
                       want[2]);
            else
                CHECK(o.nrm[0] == 0.25 && o.nrm[1] == 0.5 && o.nrm[2] == -1);
            if (k >= 3 && k <= 6) {
                double tw[4];
                int q;
                tw[0] = want[0];
                tw[1] = n > 1 ? want[1] : 0;
                tw[2] = n > 2 ? want[2] : 0;
                tw[3] = n > 3 ? want[3] : 1;
                for (q = 0; q < 4; q++)
                    CHECKF(near(o.tc[q], tw[q], sc), "trial %d: tc[%d] %g want %g", trial, q, o.tc[q], tw[q]);
            } else {
                CHECK(o.tc[0] == 0.5f && o.tc[1] == 0.75f && o.tc[2] == 0.0f && o.tc[3] == 1.0f);
            }
        }
        G(Disable)(GL_MAP1_COLOR_4 + (GLenum)k);
        G(Disable)(GL_MAP1_VERTEX_3);
    }
    wide(0);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ two-dimensional maps */

static void test_map2_random(void)
{
    int trial;
    wide(1);
    for (trial = 0; trial < 300; trial++) {
        int k = trial % 9, n = comps[k], uo, vo, us, vs, i, dbl = trial & 1;
        double u1 = rnd(-2, 2), u2 = u1 + (rnd(0, 1) < 0.5 ? -1 : 1) * rnd(0.25, 3);
        double v1 = rnd(-2, 2), v2 = v1 + (rnd(0, 1) < 0.5 ? -1 : 1) * rnd(0.25, 3), big;
        if (k == 1) continue;
        uo = trial < 9 ? 1 : trial < 18 ? MAXO : rndi(1, 12);
        vo = trial < 9 ? 1 : trial < 18 ? MAXO : rndi(1, 12);
        if (trial % 3 == 0) {           /* the program's array u fastest (the Red Book's), or v fastest */
            us = n + rndi(0, 2);
            vs = us * uo + rndi(0, 2);
        } else {
            vs = n + rndi(0, 2);
            us = vs * vo + rndi(0, 2);
        }
        big = fill_points(k, uo, vo, us, vs, k == 0 ? 0.0 : -20.0, k == 0 ? 1.0 : 20.0);
        if (dbl) G(Map2d)(GL_MAP2_COLOR_4 + (GLenum)k, u1, u2, us, uo, v1, v2, vs, vo, pd);
        else G(Map2f)(GL_MAP2_COLOR_4 + (GLenum)k, (GLfloat)u1, (GLfloat)u2, us, uo, (GLfloat)v1, (GLfloat)v2, vs, vo, pf);
        CHECKF(G(GetError)() == GL_NO_ERROR, "trial %d", trial);
        if (k != 7 && k != 8) {
            static const GLfloat plane[12] = { 0, 0, 0, 10, 0, 0, 0, 20, 0, 10, 20, 0 };
            G(Map2f)(GL_MAP2_VERTEX_3, (GLfloat)u1, (GLfloat)u2, 3, 2, (GLfloat)v1, (GLfloat)v2, 6, 2, plane);
            G(Enable)(GL_MAP2_VERTEX_3);
        }
        G(Enable)(GL_MAP2_COLOR_4 + (GLenum)k);
        for (i = 0; i < 5; i++) {
            double u = i == 0 ? u1 : rnd(u1, u2), v = i == 0 ? v1 : rnd(v1, v2), tu, tv, want[4], du[4], dv[4];
            double vpos[3], sc;
            struct got o;
            tu = ((double)(GLfloat)u - (double)(GLfloat)u1) / ((double)(GLfloat)u2 - (double)(GLfloat)u1);
            tv = ((double)(GLfloat)v - (double)(GLfloat)v1) / ((double)(GLfloat)v2 - (double)(GLfloat)v1);
            G(Begin)(GL_POINTS);
            if (i & 1) G(EvalCoord2f)((GLfloat)u, (GLfloat)v);
            else {
                GLdouble uv[2];
                uv[0] = (GLfloat)u;
                uv[1] = (GLfloat)v;
                ((gl_pfn_EvalCoord2dv)gl_entry_table[GL_E_EvalCoord2dv])(uv);
            }
            CHECKF(C->nv == 1, "trial %d: a vertex", trial);
            if (C->nv != 1) { G(End)(); continue; }
            last_vertex(&o);
            G(End)();
            dc2(ref, uo, vo, n, tu, tv, want, du, dv);
            sc = k == 8 ? big * 4 : big;
            vpos[0] = 10 * tu; vpos[1] = 20 * tv; vpos[2] = 0;
            if (k == 7 || k == 8) {
                int q;
                for (q = 0; q < 3; q++) vpos[q] = want[q];        /* VERTEX_4: with its w */
            }
            CHECKF(near(o.pos[0], vpos[0], sc) && near(o.pos[1], vpos[1], sc) && near(o.pos[2], vpos[2], sc),
                   "trial %d k %d order %dx%d: pos %g %g %g want %g %g %g", trial, k, uo, vo, o.pos[0], o.pos[1],
                   o.pos[2], vpos[0], vpos[1], vpos[2]);
            if (k == 0) {
                int q, okc = 1;
                for (q = 0; q < 4; q++) okc &= dabs(o.col[q] - ubyte_of(want[q])) <= 1;
                CHECKF(okc, "trial %d: colour", trial);
            }
            if (k == 2)
                CHECKF(near(o.nrm[0], want[0], sc) && near(o.nrm[1], want[1], sc) && near(o.nrm[2], want[2], sc),
                       "trial %d: normal", trial);
            if (k >= 3 && k <= 6) {
                int q;
                for (q = 0; q < n; q++) CHECKF(near(o.tc[q], want[q], sc), "trial %d: tc[%d]", trial, q);
                CHECK(n > 1 || o.tc[1] == 0.0);
                CHECK(n > 3 || o.tc[3] == 1.0);
            }
        }
        G(Disable)(GL_MAP2_COLOR_4 + (GLenum)k);
        G(Disable)(GL_MAP2_VERTEX_3);
    }
    wide(0);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* GL_AUTO_NORMAL: dp/du x dp/dv by the map's own parameters, normalised;
 * for VERTEX_4 of (x/w, y/w, z/w) */
static void test_autonormal(void)
{
    int trial;
    wide(1);
    G(Enable)(GL_AUTO_NORMAL);
    for (trial = 0; trial < 200; trial++) {
        int k = trial & 1 ? 8 : 7, n = comps[k], uo = rndi(2, 8), vo = rndi(2, 8), i;
        double u1 = rnd(-2, 2), u2 = u1 + (trial & 2 ? -1 : 1) * rnd(0.5, 3);
        double v1 = rnd(-2, 2), v2 = v1 + (trial & 4 ? -1 : 1) * rnd(0.5, 3);
        fill_points(k, uo, vo, n, n * uo, -10.0, 10.0);
        G(Map2f)(GL_MAP2_COLOR_4 + (GLenum)k, (GLfloat)u1, (GLfloat)u2, n, uo, (GLfloat)v1, (GLfloat)v2, n * uo, vo, pf);
        G(Enable)(GL_MAP2_COLOR_4 + (GLenum)k);
        if (trial & 8) G(Enable)(GL_MAP2_NORMAL);   /* the normal map is not used under GL_AUTO_NORMAL */
        for (i = 0; i < 4; i++) {
            double u = rnd(u1, u2), v = rnd(v1, v2), tu, tv, p[4], du[4], dv[4], m[3], l;
            struct got o;
            int q;
            tu = ((double)(GLfloat)u - (double)(GLfloat)u1) / ((double)(GLfloat)u2 - (double)(GLfloat)u1);
            tv = ((double)(GLfloat)v - (double)(GLfloat)v1) / ((double)(GLfloat)v2 - (double)(GLfloat)v1);
            G(Begin)(GL_POINTS);
            G(EvalCoord2f)((GLfloat)u, (GLfloat)v);
            last_vertex(&o);
            G(End)();
            dc2(ref, uo, vo, n, tu, tv, p, du, dv);
            for (q = 0; q < 4; q++) {           /* by u and v rather than tu and tv */
                du[q] /= (double)(GLfloat)u2 - (double)(GLfloat)u1;
                dv[q] /= (double)(GLfloat)v2 - (double)(GLfloat)v1;
            }
            if (k == 8)                         /* the quotient rule, times w^2 */
                for (q = 0; q < 3; q++) {
                    du[q] = du[q] * p[3] - p[q] * du[3];
                    dv[q] = dv[q] * p[3] - p[q] * dv[3];
                }
            m[0] = du[1] * dv[2] - du[2] * dv[1];
            m[1] = du[2] * dv[0] - du[0] * dv[2];
            m[2] = du[0] * dv[1] - du[1] * dv[0];
            l = dsqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
            if (l < 1e-3) continue;             /* near a degenerate point the direction is unstable */
            for (q = 0; q < 3; q++) m[q] /= l;
            CHECKF(dabs(o.nrm[0] - m[0]) < 2e-3 && dabs(o.nrm[1] - m[1]) < 2e-3 && dabs(o.nrm[2] - m[2]) < 2e-3,
                   "trial %d k %d: normal %g %g %g want %g %g %g", trial, k, o.nrm[0], o.nrm[1], o.nrm[2], m[0], m[1],
                   m[2]);
        }
        G(Disable)(GL_MAP2_COLOR_4 + (GLenum)k);
        G(Disable)(GL_MAP2_NORMAL);
    }
    {   /* a bilinear patch far below or above float's square range still gives (0, 0, 1)
         * (|du x dv| = s^2: 1e-24 and 1e22 left float's range before the scaling) */
        static const GLfloat sz[2] = { 1e-12f, 1e11f };
        int t;
        for (t = 0; t < 2; t++) {
            GLfloat s = sz[t], pt[12];
            struct got o;
            int q;
            for (q = 0; q < 12; q++) pt[q] = 0.0f;
            pt[3] = s; pt[7] = s; pt[9] = s; pt[10] = s;    /* (0,0,0) (s,0,0) (0,s,0) (s,s,0) */
            G(Map2f)(GL_MAP2_VERTEX_3, 0.0f, 1.0f, 3, 2, 0.0f, 1.0f, 6, 2, pt);
            G(Enable)(GL_MAP2_VERTEX_3);
            G(Begin)(GL_POINTS);
            G(EvalCoord2f)(0.5f, 0.5f);
            last_vertex(&o);
            G(End)();
            CHECKF(dabs(o.nrm[0]) < 1e-6 && dabs(o.nrm[1]) < 1e-6 && dabs(o.nrm[2] - 1.0) < 1e-6,
                   "patch size %g: normal %g %g %g want 0 0 1", (double)s, o.nrm[0], o.nrm[1], o.nrm[2]);
            G(Disable)(GL_MAP2_VERTEX_3);
        }
    }
    G(Disable)(GL_AUTO_NORMAL);
    wide(0);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ precedence and the current values */

/* one glEvalCoord in a GL_POINTS primitive: the vertices it gave (0 or 1), the last in *o */
static u32 one1(GLfloat u, struct got *o)
{
    u32 n;
    G(Begin)(GL_POINTS);
    G(EvalCoord1f)(u);
    n = C->nv;
    if (n) last_vertex(o);
    G(End)();
    return n;
}

static u32 one2(GLfloat u, GLfloat v, struct got *o)
{
    u32 n;
    G(Begin)(GL_POINTS);
    G(EvalCoord2f)(u, v);
    n = C->nv;
    if (n) last_vertex(o);
    G(End)();
    return n;
}

static void test_precedence(void)
{
    static const GLfloat v3[6] = { 1, 2, 3, 1, 2, 3 }, v4[8] = { 4, 6, 8, 2, 4, 6, 8, 2 };
    static const GLfloat t1[2] = { 0.25f, 0.25f }, t2[4] = { 0.5f, 0.125f, 0.5f, 0.125f };
    static const GLfloat t4[8] = { 1, 2, 3, 4, 1, 2, 3, 4 }, nm[6] = { 0, 1, 0, 0, 1, 0 };
    struct got o;
    GLfloat f[4];
    u32 k;
    wide(1);
    G(Map1f)(GL_MAP1_VERTEX_3, 0, 1, 3, 2, v3);
    G(Map1f)(GL_MAP1_VERTEX_4, 0, 1, 4, 2, v4);
    G(Map1f)(GL_MAP1_TEXTURE_COORD_1, 0, 1, 1, 2, t1);
    G(Map1f)(GL_MAP1_TEXTURE_COORD_2, 0, 1, 2, 2, t2);
    G(Map1f)(GL_MAP1_TEXTURE_COORD_4, 0, 1, 4, 2, t4);
    G(Map1f)(GL_MAP1_NORMAL, 0, 1, 3, 2, nm);
    /* no vertex map: nothing is issued, whatever else is on */
    G(Enable)(GL_MAP1_TEXTURE_COORD_2);
    CHECK(one1(0.5f, &o) == 0);
    /* VERTEX_3 */
    G(Enable)(GL_MAP1_VERTEX_3);
    CHECK(one1(0.5f, &o) == 1);
    CHECK(o.pos[0] == 1 && o.pos[1] == 2 && o.pos[2] == 3 && o.pos[3] == 1);
    CHECK(o.tc[0] == 0.5f && o.tc[1] == 0.125f && o.tc[2] == 0 && o.tc[3] == 1);
    /* VERTEX_4 over VERTEX_3 (with its w), TEXTURE_COORD_4 over 2, the normal map */
    G(Enable)(GL_MAP1_VERTEX_4);
    G(Enable)(GL_MAP1_TEXTURE_COORD_4);
    G(Enable)(GL_MAP1_NORMAL);
    CHECK(one1(0.5f, &o) == 1);
    CHECK(o.pos[0] == 4 && o.pos[1] == 6 && o.pos[2] == 8 && o.pos[3] == 2);
    CHECK(o.tc[0] == 1 && o.tc[1] == 2 && o.tc[2] == 3 && o.tc[3] == 4);
    CHECK(o.nrm[0] == 0 && o.nrm[1] == 1 && o.nrm[2] == 0);
    /* TEXTURE_COORD_1 alone: (s, 0, 0, 1), the current t not used */
    G(Disable)(GL_MAP1_TEXTURE_COORD_4);
    G(Disable)(GL_MAP1_TEXTURE_COORD_2);
    G(Enable)(GL_MAP1_TEXTURE_COORD_1);
    CHECK(one1(0.5f, &o) == 1);
    CHECK(o.tc[0] == 0.25f && o.tc[1] == 0 && o.tc[2] == 0 && o.tc[3] == 1);
    /* the current values stay */
    CHECK(C->color[0] == 10 / 255.0f && C->color_ub[0] == 10 && C->color_ub[3] == 40);
    CHECK(C->normal[0] == 0.25f && C->normal[1] == 0.5f && C->normal[2] == -1.0f);
    CHECK(C->tc[0][0] == 0.5f && C->tc[0][1] == 0.75f && C->tc[0][2] == 0 && C->tc[0][3] == 1 && C->tc_qmask == 0);
    /* a plain vertex after an evaluated one in the same primitive takes the current values */
    G(Begin)(GL_POINTS);
    G(EvalCoord1f)(0.5f);
    G(Vertex3f)(7, 8, 9);
    CHECK(C->nv == 2);
    last_vertex(&o);
    CHECK(o.nrm[0] == 0.25f && o.tc[0] == 0.5f && o.tc[1] == 0.75f && o.col[0] == 10 && o.pos[0] == 7);
    G(End)();
    G(GetFloatv)(GL_CURRENT_NORMAL, f);
    CHECK(f[0] == 0.25f && f[1] == 0.5f && f[2] == -1.0f);
    G(GetFloatv)(GL_CURRENT_TEXTURE_COORDS, f);
    CHECK(f[0] == 0.5f && f[1] == 0.75f && f[2] == 0 && f[3] == 1);
    /* outside glBegin/glEnd: no vertex, no error, nothing changes */
    G(EvalCoord1f)(0.5f);
    G(EvalPoint1)(1);
    CHECK(G(GetError)() == GL_NO_ERROR && C->tc[0][0] == 0.5f && C->normal[0] == 0.25f && C->nv == 0);
    for (k = 0; k < 9; k++) G(Disable)(GL_MAP1_COLOR_4 + k);
    /* 2D: GL_AUTO_NORMAL without a vertex map draws nothing; the normal map without GL_AUTO_NORMAL */
    {
        static const GLfloat q3[12] = { 0, 0, 0, 2, 0, 0, 0, 2, 0, 2, 2, 0 }, n2[12] = { 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0 };
        G(Map2f)(GL_MAP2_VERTEX_3, 0, 1, 3, 2, 0, 1, 6, 2, q3);
        G(Map2f)(GL_MAP2_NORMAL, 0, 1, 3, 2, 0, 1, 6, 2, n2);
        G(Enable)(GL_MAP2_NORMAL);
        G(Enable)(GL_AUTO_NORMAL);
        CHECK(one2(0.5f, 0.5f, &o) == 0);
        G(Enable)(GL_MAP2_VERTEX_3);
        CHECK(one2(0.5f, 0.5f, &o) == 1);
        CHECK(o.pos[0] == 1 && o.pos[1] == 1 && o.nrm[0] == 0 && o.nrm[1] == 0 && dabs(o.nrm[2] - 1) < 1e-6);   /* x by u, y by v: +z */
        G(Disable)(GL_AUTO_NORMAL);
        CHECK(one2(0.5f, 0.5f, &o) == 1);
        CHECK(o.nrm[0] == 1 && o.nrm[1] == 0 && o.nrm[2] == 0);
        G(Disable)(GL_MAP2_NORMAL);
        CHECK(one2(0.5f, 0.5f, &o) == 1);
        CHECK(o.nrm[0] == 0.25f && o.nrm[1] == 0.5f && o.nrm[2] == -1.0f);
        /* a reversed v domain turns the automatic normal over */
        G(Map2f)(GL_MAP2_VERTEX_3, 0, 1, 3, 2, 1, 0, 6, 2, q3);
        G(Enable)(GL_AUTO_NORMAL);
        CHECK(one2(0.5f, 0.5f, &o) == 1);
        CHECK(dabs(o.nrm[2] + 1) < 1e-6);
        G(Disable)(GL_AUTO_NORMAL);
        G(Disable)(GL_MAP2_VERTEX_3);
    }
    wide(0);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ meshes: the primitives in the ring */

#define S3 NV50_SUBCH_3D

static const struct gl_vtx *ring_vtx(u32 draw, u32 i)
{
    return (const struct gl_vtx *)((u8 *)gl_scr.ring.cpu +
                                   (u64)(fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_FIRST, draw) + i) * GL_VTX_BYTES);
}

static void test_meshes(void)
{
    /* a plane: x = u, y = v (z 0) over [2, 7] x [-1, 3], the grid 0..5 x 0..4 */
    static const GLfloat q[12] = { 2, -1, 0, 7, -1, 0, 2, 3, 0, 7, 3, 0 };
    static const GLfloat l1[6] = { 0, 0, 0, 30, 15, 0 }, unit[12] = { 0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0 };
    u32 d, i, j, ok;
    G(Map2f)(GL_MAP2_VERTEX_3, 2, 7, 3, 2, -1, 3, 6, 2, q);
    G(Enable)(GL_MAP2_VERTEX_3);
    G(MapGrid2f)(5, 2.0f, 7.0f, 4, -1.0f, 3.0f);
    G(Flush)();
    fake_log_reset(&F);
    G(EvalMesh2)(GL_FILL, 0, 5, 0, 4);
    G(Flush)();
    CHECKF(fake_count(&F, S3, NV50_3D_VERTEX_BEGIN_GL) == 4, "%u begins, count0 %u", fake_count(&F, S3, NV50_3D_VERTEX_BEGIN_GL), fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 0));
    for (d = 0, ok = 1; d < 4; d++) {
        ok &= fake_nth(&F, S3, NV50_3D_VERTEX_BEGIN_GL, d) == GL_QUAD_STRIP;
        ok &= fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, d) == 12;
        for (i = 0; i < 6; i++) {
            const struct gl_vtx *a = ring_vtx(d, 2 * i), *b = ring_vtx(d, 2 * i + 1);
            ok &= a->pos[0] == 2.0f + (GLfloat)i && a->pos[1] == -1.0f + (GLfloat)d;
            ok &= b->pos[0] == 2.0f + (GLfloat)i && b->pos[1] == -1.0f + (GLfloat)(d + 1);
        }
    }
    CHECK(ok);
    G(Flush)();
    fake_log_reset(&F);
    G(EvalMesh2)(GL_LINE, 1, 3, 2, 4);  /* rows 2..4 of i 1..3, then columns 1..3 of j 2..4 */
    G(Flush)();
    CHECK(fake_count(&F, S3, NV50_3D_VERTEX_BEGIN_GL) == 6);
    for (d = 0, ok = 1; d < 6; d++) {
        ok &= fake_nth(&F, S3, NV50_3D_VERTEX_BEGIN_GL, d) == GL_LINE_STRIP;
        ok &= fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, d) == 3;
        for (i = 0; i < 3; i++) {
            const struct gl_vtx *a = ring_vtx(d, i);
            if (d < 3) ok &= a->pos[0] == 3.0f + (GLfloat)i && a->pos[1] == 1.0f + (GLfloat)d;
            else ok &= a->pos[0] == 3.0f + (GLfloat)(d - 3) && a->pos[1] == 1.0f + (GLfloat)i;
        }
    }
    CHECK(ok);
    G(Flush)();
    fake_log_reset(&F);
    G(EvalMesh2)(GL_POINT, 4, 5, 0, 1);
    G(Flush)();
    CHECK(fake_count(&F, S3, NV50_3D_VERTEX_BEGIN_GL) == 1 && fake_nth(&F, S3, NV50_3D_VERTEX_BEGIN_GL, 0) == GL_POINTS &&
          fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 0) == 4);
    CHECK(ring_vtx(0, 0)->pos[0] == 6 && ring_vtx(0, 0)->pos[1] == -1 && ring_vtx(0, 1)->pos[0] == 7 &&
          ring_vtx(0, 2)->pos[0] == 6 && ring_vtx(0, 2)->pos[1] == 0 && ring_vtx(0, 3)->pos[1] == 0);
    /* the grid's ends are exact (5.1) also where i du + u1 rounds otherwise: 0.1 .. 0.7 in 3 */
    G(MapGrid2f)(3, 0.1f, 0.7f, 7, 0.3f, 0.9f);
    G(Map2f)(GL_MAP2_VERTEX_3, 0, 1, 3, 2, 0, 1, 6, 2, unit);
    G(Begin)(GL_POINTS);
    G(EvalPoint2)(3, 7);
    {
        struct got o;
        last_vertex(&o);
        CHECK(o.pos[0] == 0.7f && o.pos[1] == 0.9f);
    }
    G(EvalPoint2)(0, 0);
    {
        struct got o;
        last_vertex(&o);
        CHECK(o.pos[0] == 0.1f && o.pos[1] == 0.3f);
    }
    G(End)();
    G(Disable)(GL_MAP2_VERTEX_3);
    /* 1D: GL_LINE is a line strip, GL_POINT points; an empty range draws nothing */
    G(Map1f)(GL_MAP1_VERTEX_3, 0, 3, 3, 2, l1);
    G(Enable)(GL_MAP1_VERTEX_3);
    G(MapGrid1f)(6, 0.0f, 3.0f);
    G(Flush)();
    fake_log_reset(&F);
    G(EvalMesh1)(GL_LINE, 0, 6);
    G(EvalMesh1)(GL_POINT, 2, 4);
    G(EvalMesh1)(GL_LINE, 4, 3);
    G(Flush)();
    CHECK(fake_count(&F, S3, NV50_3D_VERTEX_BEGIN_GL) == 2);
    CHECK(fake_nth(&F, S3, NV50_3D_VERTEX_BEGIN_GL, 0) == GL_LINE_STRIP && fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 0) == 7);
    CHECK(fake_nth(&F, S3, NV50_3D_VERTEX_BEGIN_GL, 1) == GL_POINTS && fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 1) == 3);
    for (j = 0, ok = 1; j < 7; j++) ok &= ring_vtx(0, j)->pos[0] == 5.0f * (GLfloat)j && ring_vtx(0, j)->pos[1] == 2.5f * (GLfloat)j;
    CHECK(ok && ring_vtx(1, 0)->pos[0] == 10 && ring_vtx(1, 2)->pos[0] == 20);
    /* glEvalPoint1 is glEvalCoord1 at the grid point */
    G(Begin)(GL_POINTS);
    G(EvalPoint1)(6);
    {
        struct got o;
        last_vertex(&o);
        CHECK(o.pos[0] == 30 && o.pos[1] == 15);
    }
    G(End)();
    G(Disable)(GL_MAP1_VERTEX_3);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ glGetMap, glGet, errors */

static void test_getmap(void)
{
    static const GLfloat init[9][4] = { { 1, 1, 1, 1 }, { 1 }, { 0, 0, 1 }, { 0 }, { 0, 0 }, { 0, 0, 0 }, { 0, 0, 0, 1 },
                                        { 0, 0, 0 }, { 0, 0, 0, 1 } };
    GLfloat f[64];
    GLdouble dd[8];
    GLint iv[8];
    u32 t, k, ok = 1;
    /* the initial maps (a fresh context): order 1 on [0, 1], the initial value */
    for (t = 0; t < 2; t++)
        for (k = 0; k < 9; k++) {
            GLenum target = (t ? GL_MAP2_COLOR_4 : GL_MAP1_COLOR_4) + k;
            u32 q;
            for (q = 0; q < 8; q++) f[q] = -5;
            G(GetMapfv)(target, GL_ORDER, f);
            ok &= f[0] == 1 && (!t || f[1] == 1) && f[t ? 2 : 1] == -5;
            G(GetMapfv)(target, GL_DOMAIN, f);
            ok &= f[0] == 0 && f[1] == 1 && (!t || (f[2] == 0 && f[3] == 1));
            for (q = 0; q < 8; q++) f[q] = -5;
            G(GetMapfv)(target, GL_COEFF, f);
            for (q = 0; q < (u32)comps[k]; q++) ok &= f[q] == init[k][q];
            ok &= f[comps[k]] == -5;
        }
    CHECK(ok && G(GetError)() == GL_NO_ERROR);
    /* a 2D map comes back u fastest (glGetMap's man page: "incrementing the uorder index quickly") */
    {
        GLfloat p[2 * 3 * 3];           /* uorder 2, vorder 3, given v fastest (ustride 9, vstride 3) */
        u32 i, j, q;
        for (q = 0; q < 18; q++) p[q] = (GLfloat)q;
        G(Map2f)(GL_MAP2_NORMAL, -1, 2, 9, 2, 3, 5, 3, 3, p);
        G(GetMapfv)(GL_MAP2_NORMAL, GL_COEFF, f);
        for (j = 0, ok = 1; j < 3; j++)
            for (i = 0; i < 2; i++)
                for (q = 0; q < 3; q++) ok &= f[(j * 2 + i) * 3 + q] == p[i * 9 + j * 3 + q];
        CHECK(ok);
        G(GetMapiv)(GL_MAP2_NORMAL, GL_ORDER, iv);
        CHECK(iv[0] == 2 && iv[1] == 3);
        G(GetMapdv)(GL_MAP2_NORMAL, GL_DOMAIN, dd);
        CHECK(dd[0] == -1 && dd[1] == 2 && dd[2] == 3 && dd[3] == 5);
    }
    /* integers rounded to the nearest */
    {
        static const GLdouble p[4] = { 1.4, -1.6, 2.5, 7.0 };
        G(Map1d)(GL_MAP1_TEXTURE_COORD_2, -0.6, 2.4, 2, 2, p);
        G(GetMapiv)(GL_MAP1_TEXTURE_COORD_2, GL_COEFF, iv);
        CHECK(iv[0] == 1 && iv[1] == -2 && iv[2] == 3 && iv[3] == 7);
        G(GetMapiv)(GL_MAP1_TEXTURE_COORD_2, GL_DOMAIN, iv);
        CHECK(iv[0] == -1 && iv[1] == 2);
        G(GetMapdv)(GL_MAP1_TEXTURE_COORD_2, GL_COEFF, dd);
        CHECK(dd[0] == (GLfloat)1.4 && dd[3] == 7.0);
    }
    /* the grids through glGet */
    G(GetFloatv)(GL_MAP1_GRID_DOMAIN, f);
    G(GetIntegerv)(GL_MAP1_GRID_SEGMENTS, iv);
    CHECK(f[0] == 0 && f[1] == 1 && iv[0] == 1);
    G(MapGrid1f)(7, -2.5f, 4.25f);
    G(MapGrid2f)(3, 1.5f, 2.5f, 9, -1.0f, -3.0f);
    G(GetFloatv)(GL_MAP1_GRID_DOMAIN, f);
    G(GetIntegerv)(GL_MAP1_GRID_SEGMENTS, iv);
    CHECK(f[0] == -2.5f && f[1] == 4.25f && iv[0] == 7);
    G(GetFloatv)(GL_MAP2_GRID_DOMAIN, f);
    G(GetIntegerv)(GL_MAP2_GRID_SEGMENTS, iv);
    CHECK(f[0] == 1.5f && f[1] == 2.5f && f[2] == -1.0f && f[3] == -3.0f && iv[0] == 3 && iv[1] == 9);
    ((gl_pfn_MapGrid1d)gl_entry_table[GL_E_MapGrid1d])(2, 0.5, 1.5);
    G(GetDoublev)(GL_MAP1_GRID_DOMAIN, dd);
    CHECK(dd[0] == 0.5 && dd[1] == 1.5);
    G(GetIntegerv)(GL_AUTO_NORMAL, iv);
    CHECK(iv[0] == 0 && G(GetError)() == GL_NO_ERROR);
    /* GL_MAX_EVAL_ORDER is reported (caps.c limits[], eval/order-max) */
    iv[0] = 0;
    G(GetIntegerv)(GL_MAX_EVAL_ORDER, iv);
    CHECK(iv[0] == GL_EVAL_ORDER && G(GetError)() == GL_NO_ERROR);
}

static void test_errors(void)
{
    static const GLfloat p[GL_EVAL_ORDER * 4] = { 0 };
    static const GLdouble zd[12] = { 0 };
    GLfloat f[4];
    GLdouble dd[4];
    GLint iv[4];
    G(Map1f)(GL_MAP2_VERTEX_3, 0, 1, 3, 2, p);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(Map1f)(GL_MAP1_COLOR_4 - 1, 0, 1, 4, 2, p);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(Map2f)(GL_MAP1_VERTEX_3, 0, 1, 3, 2, 0, 1, 6, 2, p);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(Map2f)(GL_MAP2_VERTEX_4 + 1, 0, 1, 3, 2, 0, 1, 6, 2, p);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(Map1f)(GL_MAP1_VERTEX_3, 1, 1, 3, 2, p);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Map1f)(GL_MAP1_VERTEX_3, 0, 1, 2, 2, p);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Map1f)(GL_MAP1_VERTEX_3, 0, 1, 3, 0, p);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Map1f)(GL_MAP1_VERTEX_3, 0, 1, 3, GL_EVAL_ORDER + 1, p);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Map1f)(GL_MAP1_VERTEX_3, 0, 1, 3, GL_EVAL_ORDER, p);
    CHECK(G(GetError)() == GL_NO_ERROR);
    G(Map2f)(GL_MAP2_COLOR_4, 0, 1, 4, 2, 2, 2, 8, 2, p);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Map2f)(GL_MAP2_COLOR_4, 0, 1, 3, 2, 0, 1, 8, 2, p);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Map2f)(GL_MAP2_COLOR_4, 0, 1, 4, 2, 0, 1, 3, 2, p);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Map2f)(GL_MAP2_COLOR_4, 0, 1, 4, 0, 0, 1, 8, 2, p);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Map2f)(GL_MAP2_COLOR_4, 0, 1, 4, 2, 0, 1, 8, GL_EVAL_ORDER + 1, p);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    /* the failed calls left the map as it was: order 30 above */
    G(GetMapfv)(GL_MAP1_VERTEX_3, GL_ORDER, f);
    CHECK(f[0] == GL_EVAL_ORDER);
    G(MapGrid1f)(0, 0, 1);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(MapGrid2f)(1, 0, 1, 0, 0, 1);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(MapGrid2f)(-1, 0, 1, 1, 0, 1);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(EvalMesh1)(GL_FILL, 0, 1);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(EvalMesh2)(GL_POINTS, 0, 1, 0, 1);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(GetMapfv)(GL_MAP1_VERTEX_3, GL_MAP1_VERTEX_3, f);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(GetMapfv)(GL_AUTO_NORMAL, GL_ORDER, f);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    /* inside glBegin/glEnd: GL_INVALID_OPERATION, except glEvalCoord and glEvalPoint
     * (glGetError itself is not allowed there: asked after glEnd) */
    G(Begin)(GL_POINTS);
    G(EvalCoord1f)(0.5f);
    G(EvalCoord2f)(0.5f, 0.5f);
    G(EvalPoint1)(0);
    G(EvalPoint2)(0, 0);
    G(End)();
    CHECK(G(GetError)() == GL_NO_ERROR);
#define IN_BEGIN(call) do { G(Begin)(GL_POINTS); call; G(End)(); CHECKF(G(GetError)() == GL_INVALID_OPERATION, #call); } while (0)
    IN_BEGIN(G(Map1f)(GL_MAP1_VERTEX_3, 0, 1, 3, 2, p));
    IN_BEGIN(G(Map1d)(GL_MAP1_VERTEX_3, 0, 1, 3, 2, zd));
    IN_BEGIN(G(Map2f)(GL_MAP2_VERTEX_3, 0, 1, 3, 2, 0, 1, 6, 2, p));
    IN_BEGIN(G(Map2d)(GL_MAP2_VERTEX_3, 0, 1, 3, 2, 0, 1, 6, 2, zd));
    IN_BEGIN(G(MapGrid1f)(2, 0, 1));
    IN_BEGIN(G(MapGrid2f)(2, 0, 1, 2, 0, 1));
    IN_BEGIN(G(EvalMesh1)(GL_LINE, 0, 1));
    IN_BEGIN(G(EvalMesh2)(GL_FILL, 0, 1, 0, 1));
    IN_BEGIN(G(GetMapfv)(GL_MAP1_VERTEX_3, GL_ORDER, f));
    IN_BEGIN(G(GetMapdv)(GL_MAP1_VERTEX_3, GL_ORDER, dd));
    IN_BEGIN(G(GetMapiv)(GL_MAP1_VERTEX_3, GL_ORDER, iv));
#undef IN_BEGIN
    /* glMap with another active texture unit (GL 1.2.1 F.2.13) */
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(Map1f)(GL_MAP1_VERTEX_3, 0, 1, 3, 2, p);
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(Map2f)(GL_MAP2_TEXTURE_COORD_2, 0, 1, 2, 2, 0, 1, 4, 2, p);
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(GetMapfv)(GL_MAP1_VERTEX_3, GL_ORDER, f);
    CHECK(G(GetError)() == GL_NO_ERROR && f[0] == GL_EVAL_ORDER);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    /* the map enables and GL_AUTO_NORMAL are drawn: no "not implemented" line */
    {
        u32 lines = F.lines;
        G(Enable)(GL_AUTO_NORMAL);
        G(Enable)(GL_MAP2_VERTEX_4);
        G(Enable)(GL_MAP1_INDEX);
        CHECK(F.lines == lines && G(IsEnabled)(GL_MAP1_INDEX) && G(IsEnabled)(GL_AUTO_NORMAL));
        G(Disable)(GL_AUTO_NORMAL);
        G(Disable)(GL_MAP2_VERTEX_4);
        G(Disable)(GL_MAP1_INDEX);
    }
    /* no entry of the family is a stub any more */
    {
        u32 lines = F.lines;
        G(Map1f)(GL_MAP1_VERTEX_3, 0, 1, 3, 2, p);
        G(Map2d)(GL_MAP2_VERTEX_3, 0, 1, 3, 2, 0, 1, 6, 2, zd);
        G(EvalMesh2)(GL_LINE, 0, 1, 0, 1);
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == lines);
    }
}

/* memory: maps replaced many times, a context with maps destroyed */
static void test_memory(void)
{
    static GLfloat p[MAXO * MAXO * 4];
    int r;
    for (r = 0; r < 200; r++) {
        G(Map2f)(GL_MAP2_COLOR_4 + (GLenum)(r % 9), 0, 1, 4, MAXO, 0, 1, 4 * MAXO, MAXO, p);
        G(Map1f)(GL_MAP1_COLOR_4 + (GLenum)(r % 9), 0, 1, 4, MAXO, p);
    }
    CHECK(G(GetError)() == GL_NO_ERROR);
}

int main(void)
{
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    test_getmap();                      /* first: the fresh context's initial maps */
    G(Color4ub)(10, 20, 30, 40);
    G(Normal3f)(0.25f, 0.5f, -1.0f);
    G(TexCoord2f)(0.5f, 0.75f);
    test_map1_random();
    test_map2_random();
    test_autonormal();
    test_precedence();
    test_meshes();
    test_errors();
    test_memory();
    teardown();
    return done("test_gl_eval");
}
