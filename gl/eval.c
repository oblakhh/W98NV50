/* SPDX-License-Identifier: MIT */
/*
 * eval.c - evaluators (GL 1.1 5.1; docs/history/plans/gl11-plan.md WP6): glMap1,
 * glMap2, glMapGrid, glEvalCoord (the d and v forms derive from the f
 * ones, tools/gen/gldispatch.py), glEvalPoint, glEvalMesh, glGetMap, and
 * glGet's grid values. The map enables are gl_state.eval_en (state.c
 * keeps them), GL_AUTO_NORMAL is an ordinary enable.
 *
 * Everything runs on the CPU. A map is a Bezier curve or tensor-product
 * patch over its control points (5.1: the Bernstein polynomials of degree
 * order - 1 in u' = (u - u1) / (u2 - u1)), evaluated by Horner's scheme in
 * the Bernstein form; extrapolation outside [u1, u2] is the same
 * polynomial. glEvalCoord evaluates every enabled map of its dimension and
 * issues what it gives through imm.c's gli_ setters, the vertex last, as
 * if the program had called glColor, glNormal, glTexCoord and glVertex;
 * the current colour, normal and texture coordinates are put back after
 * it (5.1: "use of evaluators has no effect on the current color, normal,
 * or texture coordinates"), so only the vertex sees the evaluated values.
 * Without an enabled vertex map nothing is issued. glEvalMesh is
 * glBegin/glEnd around glEvalCoord at the grid's points, so selection,
 * feedback and lists see ordinary immediate-mode primitives.
 *
 * Which map is used: of the texture-coordinate maps the one with the most
 * coordinates, of the vertex maps VERTEX_4 over VERTEX_3. In two
 * dimensions with GL_AUTO_NORMAL on and a vertex map enabled the normal is
 * dp/du x dp/dv, normalised (for VERTEX_4 of p = (x/w, y/w, z/w)), and the
 * normal map is not used; otherwise an enabled normal map gives it, else
 * the current normal stays. The colour-index maps are kept and answered
 * but evaluate to nothing: the contexts are RGBA (exception E1). The
 * evaluated texture coordinates are unit 0's, and glMap with another
 * active texture unit is GL_INVALID_OPERATION (GL 1.2.1 F.2.13,
 * ARB_multitexture; as Mesa's eval.c).
 *
 * Storage: a map's control points are copied tightly (k floats a point,
 * k = table 5.1's size); a 2D map's u index runs fastest, as glGetMap's
 * GL_COEFF returns them. pts NULL is the initial map: order 1 with the
 * target's initial value (5.1, table 6.18).
 */
#include "gl_int.h"

/* the target's values a point (table 5.1), map k = GL_MAP1_COLOR_4 + k */
#define K_COLOR 0
#define K_INDEX 1
#define K_NORMAL 2
#define K_TC1 3
#define K_TC4 6
#define K_V3 7
#define K_V4 8
static const u8 comps[GL_MAPS] = { 4, 1, 3, 1, 2, 3, 4, 3, 4 };
/* the initial control point of each target: the initial current values */
static const GLfloat initial[GL_MAPS][4] = {
    { 1, 1, 1, 1 }, { 1, 0, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 },
    { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 },
};
#define EV1(k) (1u << (k))                      /* gl_state.eval_en: GLC_EVAL_BIT(GLC_MAP1_COLOR_4 + k) */
#define EV2(k) (1u << (GL_MAPS + (k)))          /* ... GLC_MAP2_COLOR_4 + k */

static int map_k(GLenum target, GLenum first)
{
    return target >= first && target < first + GL_MAPS ? (int)(target - first) : -1;
}

/* ------------------------------------------------------------ evaluation */

/* Horner's scheme on the Bernstein form: out[0..n) = sum over i of
 * C(d, i) t^i (1 - t)^(d - i) P_i, d = m - 1, of the m points P_i =
 * p[i * stride ..] or, with diff, of the m differences P_i = p_{i+1} -
 * p_i (the derivative's control points but for the factor). The running
 * sum after step i is sum_{j <= i} C(d, j) t^j s^(i - j) P_j. */
static void bez(const GLfloat *p, u32 stride, u32 m, u32 n, int diff, GLdouble t, GLdouble *out)
{
    GLdouble s = 1.0 - t, coef = 1.0, tp = 1.0;
    u32 i, k, d = m - 1;
    for (k = 0; k < n; k++) out[k] = diff ? (GLdouble)p[stride + k] - p[k] : p[k];
    for (i = 1; i <= d; i++) {
        const GLfloat *q = p + i * stride;
        coef = coef * (GLdouble)(d - i + 1) / (GLdouble)i;
        tp *= t;
        for (k = 0; k < n; k++) out[k] = out[k] * s + coef * tp * (diff ? (GLdouble)q[stride + k] - q[k] : q[k]);
    }
}

/* the derivative of the curve of `order` points in t: (order - 1) times
 * the curve of their differences (one degree less); 0 for order 1 */
static void bez_d(const GLfloat *p, u32 stride, u32 order, u32 n, GLdouble t, GLdouble *out)
{
    u32 k;
    if (order < 2) {
        for (k = 0; k < n; k++) out[k] = 0.0;
        return;
    }
    bez(p, stride, order - 1, n, 1, t, out);
    for (k = 0; k < n; k++) out[k] *= (GLdouble)(order - 1);
}

/* map1 k at u: its n values (the initial map: its single point) */
static void eval_map1(const struct gl_context *c, int k, GLfloat u, GLdouble *out)
{
    const struct gl_map1 *m = &c->map1[k];
    u32 n = comps[k], i;
    if (!m->pts) {
        for (i = 0; i < n; i++) out[i] = initial[k][i];
        return;
    }
    bez(m->pts, n, (u32)m->order, n, 0, ((GLdouble)u - m->u1) / ((GLdouble)m->u2 - m->u1), out);
}

/* map2 k at (u, v): its n values, and with du, dv not NULL the partial
 * derivatives by u and v (by the map's own parameters, 5.1: the domain's
 * scale and direction included) */
static void eval_map2(const struct gl_context *c, int k, GLfloat u, GLfloat v, GLdouble *out, GLdouble *du,
                      GLdouble *dv)
{
    const struct gl_map2 *m = &c->map2[k];
    u32 n = comps[k], uo, vo, j, i;
    GLdouble su, sv, tu, tv, r[4], rd[4];
    /* the patch's rows at u and their u derivatives (initialised: GCC cannot see vo rows are written) */
    GLfloat row[GL_EVAL_ORDER * 4] = { 0 }, rowd[GL_EVAL_ORDER * 4] = { 0 };
    if (!m->pts) {
        for (i = 0; i < n; i++) {
            out[i] = initial[k][i];
            if (du) du[i] = dv[i] = 0.0;
        }
        return;
    }
    uo = (u32)m->uorder;
    vo = (u32)m->vorder;
    su = (GLdouble)m->u2 - m->u1;
    sv = (GLdouble)m->v2 - m->v1;
    tu = ((GLdouble)u - m->u1) / su;
    tv = ((GLdouble)v - m->v1) / sv;
    /* each row j of the control net (u fastest) at u, then the curve of the rows at v */
    for (j = 0; j < vo; j++) {
        bez(m->pts + j * uo * n, n, uo, n, 0, tu, r);
        for (i = 0; i < n; i++) row[j * n + i] = (GLfloat)r[i];
        if (du) {
            bez_d(m->pts + j * uo * n, n, uo, n, tu, rd);
            for (i = 0; i < n; i++) rowd[j * n + i] = (GLfloat)(rd[i] / su);
        }
    }
    bez(row, n, vo, n, 0, tv, out);
    if (!du) return;
    bez(rowd, n, vo, n, 0, tv, du);
    bez_d(row, n, vo, n, tv, dv);
    for (i = 0; i < n; i++) dv[i] /= sv;
}

/* The values glEvalCoord issues and the current ones they replace: the
 * current colour, normal and unit 0's coordinates are put back after the
 * vertex (5.1) */
struct cur {
    GLfloat color[4];
    GLubyte color_ub[4];
    GLfloat tc[4], tcv[2];
    u8 tc_qmask;
    GLfloat normal[3];
};

static void save(const struct gl_context *c, struct cur *s)
{
    memcpy(s->color, c->color, sizeof s->color);
    memcpy(s->color_ub, c->color_ub, sizeof s->color_ub);
    memcpy(s->tc, c->tc[0], sizeof s->tc);
    memcpy(s->tcv, c->tcv[0], sizeof s->tcv);
    s->tc_qmask = c->tc_qmask;
    memcpy(s->normal, c->normal, sizeof s->normal);
}

static void restore(struct gl_context *c, const struct cur *s)
{
    memcpy(c->color, s->color, sizeof s->color);
    memcpy(c->color_ub, s->color_ub, sizeof s->color_ub);
    memcpy(c->tc[0], s->tc, sizeof s->tc);
    memcpy(c->tcv[0], s->tcv, sizeof s->tcv);
    c->tc_qmask = s->tc_qmask;
    memcpy(c->normal, s->normal, sizeof s->normal);
}

/* the highest enabled texture-coordinate map of the word's dimension
 * (ev(K_TC1) .. ev(K_TC4)), or -1 */
static int tc_map(u32 en, u32 shift)
{
    int k;
    for (k = K_TC4; k >= K_TC1; k--)
        if ((en >> (shift + (u32)k)) & 1) return k;
    return -1;
}

/* glTexCoord of a map's n values, the missing ones as glTexCoord1/2/3 sets them (2.7: t, r 0, q 1) */
static void put_tc(struct gl_context *c, const GLdouble *t, u32 n)
{
    gli_TexCoord4f(c, (GLfloat)t[0], n > 1 ? (GLfloat)t[1] : 0.0f, n > 2 ? (GLfloat)t[2] : 0.0f,
                   n > 3 ? (GLfloat)t[3] : 1.0f);
}

static void put_vertex(struct gl_context *c, const GLdouble *p, int v4)
{
    if (v4) gli_Vertex4f(c, (GLfloat)p[0], (GLfloat)p[1], (GLfloat)p[2], (GLfloat)p[3]);
    else gli_Vertex3f(c, (GLfloat)p[0], (GLfloat)p[1], (GLfloat)p[2]);
}

static void eval1(struct gl_context *c, GLfloat u)
{
    u32 en = c->st.eval_en;
    int vk = (en & EV1(K_V4)) ? K_V4 : (en & EV1(K_V3)) ? K_V3 : -1, tk;
    GLdouble val[4];
    struct cur s;
    if (vk < 0) return;                 /* no vertex map: nothing is issued (5.1) */
    save(c, &s);
    if (en & EV1(K_COLOR)) {
        eval_map1(c, K_COLOR, u, val);
        gli_Color4f(c, (GLfloat)val[0], (GLfloat)val[1], (GLfloat)val[2], (GLfloat)val[3]);
    }
    if (en & EV1(K_NORMAL)) {
        eval_map1(c, K_NORMAL, u, val);
        gli_Normal3f(c, (GLfloat)val[0], (GLfloat)val[1], (GLfloat)val[2]);
    }
    if ((tk = tc_map(en, 0)) >= 0) {
        eval_map1(c, tk, u, val);
        put_tc(c, val, comps[tk]);
    }
    eval_map1(c, vk, u, val);
    put_vertex(c, val, vk == K_V4);
    restore(c, &s);
}

static void eval2(struct gl_context *c, GLfloat u, GLfloat v)
{
    u32 en = c->st.eval_en;
    int vk = (en & EV2(K_V4)) ? K_V4 : (en & EV2(K_V3)) ? K_V3 : -1, tk;
    int autonormal = gl_on(c, GLC_AUTO_NORMAL);
    GLdouble val[4], p[4], du[4], dv[4];
    struct cur s;
    if (vk < 0) return;
    save(c, &s);
    if (en & EV2(K_COLOR)) {
        eval_map2(c, K_COLOR, u, v, val, NULL, NULL);
        gli_Color4f(c, (GLfloat)val[0], (GLfloat)val[1], (GLfloat)val[2], (GLfloat)val[3]);
    }
    if ((tk = tc_map(en, GL_MAPS)) >= 0) {
        eval_map2(c, tk, u, v, val, NULL, NULL);
        put_tc(c, val, comps[tk]);
    }
    eval_map2(c, vk, u, v, p, autonormal ? du : NULL, dv);
    if (autonormal) {
        GLdouble m[3], l;
        if (vk == K_V4) {               /* d(x/w) = (dx w - x dw) / w^2; w^2 > 0 drops with the normalisation */
            u32 i;
            for (i = 0; i < 3; i++) {
                du[i] = du[i] * p[3] - du[3] * p[i];
                dv[i] = dv[i] * p[3] - dv[3] * p[i];
            }
        }
        m[0] = du[1] * dv[2] - du[2] * dv[1];
        m[1] = du[2] * dv[0] - du[0] * dv[2];
        m[2] = du[0] * dv[1] - du[1] * dv[0];
        {                               /* scale to the largest component first: tiny or huge
                                         * patches stay inside float for the square root */
            GLdouble a = 0.0, b;
            u32 i;
            for (i = 0; i < 3; i++) {
                b = m[i] < 0.0 ? -m[i] : m[i];
                if (b > a)
                    a = b;
            }
            if (a > 0.0)
                for (i = 0; i < 3; i++)
                    m[i] /= a;
        }
        l = m[0] * m[0] + m[1] * m[1] + m[2] * m[2];
        if (l > 0.0) {                  /* a degenerate point keeps (0, 0, 0): GL leaves it open */
            l = 1.0 / gl_sqrtf((GLfloat)l);
            m[0] *= l;
            m[1] *= l;
            m[2] *= l;
        }
        gli_Normal3f(c, (GLfloat)m[0], (GLfloat)m[1], (GLfloat)m[2]);
    } else if (en & EV2(K_NORMAL)) {
        eval_map2(c, K_NORMAL, u, v, val, NULL, NULL);
        gli_Normal3f(c, (GLfloat)val[0], (GLfloat)val[1], (GLfloat)val[2]);
    }
    put_vertex(c, p, vk == K_V4);
    restore(c, &s);
}

/* the grid's point i of n over [a, b] (5.1: i du + a, with du = (b - a) /
 * n, and exactly a at 0 and b at n, so that meshes meet) */
static GLfloat grid(GLint i, GLint n, GLfloat a, GLfloat b)
{
    if (i == 0) return a;
    if (i == n) return b;
    return (GLfloat)i * ((b - a) / (GLfloat)n) + a;
}

/* ------------------------------------------------------------ glMap */

/* control points from the program's array (floats or doubles) into a
 * tight copy, u fastest; NULL without memory */
static GLfloat *copy_points(const GLfloat *pf, const GLdouble *pd, u32 n, u32 ustride, u32 uorder, u32 vstride,
                            u32 vorder)
{
    GLfloat *pts = (GLfloat *)gl_alloc(uorder * vorder * n * (u32)sizeof(GLfloat)), *o;
    u32 i, j, k;
    if (!pts) return NULL;
    o = pts;
    for (j = 0; j < vorder; j++)
        for (i = 0; i < uorder; i++)
            for (k = 0; k < n; k++) {
                u32 at = j * vstride + i * ustride + k;
                *o++ = pf ? pf[at] : (GLfloat)pd[at];
            }
    return pts;
}

/* the checks of glMap1 and glMap2 (5.1) after the target's: GL 1.2.1
 * F.2.13 (ARB_multitexture) forbids a map while another unit is active */
static int map_allowed(struct gl_context *c, int ok, const void *points)
{
    if (!ok || !points) {               /* a NULL array: Mesa's GL_INVALID_VALUE, rather than a fault */
        gl_error(c, GL_INVALID_VALUE);
        return 0;
    }
    if (c->active_unit != 0) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    return 1;
}

static void map1(struct gl_context *c, GLenum target, GLfloat u1, GLfloat u2, GLint stride, GLint order,
                 const GLfloat *pf, const GLdouble *pd)
{
    int k = map_k(target, GL_MAP1_COLOR_4);
    struct gl_map1 *m;
    GLfloat *pts;
    GL_OUTSIDE(c);
    if (k < 0) {
        gl_error_enum(c, target, 0);
        return;
    }
    if (!map_allowed(c, u1 != u2 && order >= 1 && order <= GL_EVAL_ORDER && stride >= (GLint)comps[k],
                     pf ? (const void *)pf : (const void *)pd))
        return;
    if (!(pts = copy_points(pf, pd, comps[k], (u32)stride, (u32)order, 0, 1))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    m = &c->map1[k];
    gl_free(m->pts);
    m->pts = pts;
    m->order = order;
    m->u1 = u1;
    m->u2 = u2;
}

static void map2(struct gl_context *c, GLenum target, GLfloat u1, GLfloat u2, GLint ustride, GLint uorder, GLfloat v1,
                 GLfloat v2, GLint vstride, GLint vorder, const GLfloat *pf, const GLdouble *pd)
{
    int k = map_k(target, GL_MAP2_COLOR_4);
    struct gl_map2 *m;
    GLfloat *pts;
    GL_OUTSIDE(c);
    if (k < 0) {
        gl_error_enum(c, target, 0);
        return;
    }
    if (!map_allowed(c, u1 != u2 && v1 != v2 && uorder >= 1 && uorder <= GL_EVAL_ORDER && vorder >= 1 &&
                            vorder <= GL_EVAL_ORDER && ustride >= (GLint)comps[k] && vstride >= (GLint)comps[k],
                     pf ? (const void *)pf : (const void *)pd))
        return;
    if (!(pts = copy_points(pf, pd, comps[k], (u32)ustride, (u32)uorder, (u32)vstride, (u32)vorder))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    m = &c->map2[k];
    gl_free(m->pts);
    m->pts = pts;
    m->uorder = uorder;
    m->vorder = vorder;
    m->u1 = u1;
    m->u2 = u2;
    m->v1 = v1;
    m->v2 = v2;
}

void gli_Map1d(struct gl_context *c, GLenum target, GLdouble u1, GLdouble u2, GLint stride, GLint order,
               const GLdouble *points)
{
    map1(c, target, (GLfloat)u1, (GLfloat)u2, stride, order, NULL, points);
}

void gli_Map1f(struct gl_context *c, GLenum target, GLfloat u1, GLfloat u2, GLint stride, GLint order,
               const GLfloat *points)
{
    map1(c, target, u1, u2, stride, order, points, NULL);
}

void gli_Map2d(struct gl_context *c, GLenum target, GLdouble u1, GLdouble u2, GLint ustride, GLint uorder,
               GLdouble v1, GLdouble v2, GLint vstride, GLint vorder, const GLdouble *points)
{
    map2(c, target, (GLfloat)u1, (GLfloat)u2, ustride, uorder, (GLfloat)v1, (GLfloat)v2, vstride, vorder, NULL,
         points);
}

void gli_Map2f(struct gl_context *c, GLenum target, GLfloat u1, GLfloat u2, GLint ustride, GLint uorder,
               GLfloat v1, GLfloat v2, GLint vstride, GLint vorder, const GLfloat *points)
{
    map2(c, target, u1, u2, ustride, uorder, v1, v2, vstride, vorder, points, NULL);
}

/* ------------------------------------------------------------ grids, coordinates, meshes */

void gli_MapGrid1f(struct gl_context *c, GLint un, GLfloat u1, GLfloat u2)
{
    GL_OUTSIDE(c);
    if (un < 1) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    c->st.grid1_n = un;
    c->st.grid1_u[0] = u1;
    c->st.grid1_u[1] = u2;
}

void gli_MapGrid2f(struct gl_context *c, GLint un, GLfloat u1, GLfloat u2, GLint vn, GLfloat v1, GLfloat v2)
{
    GL_OUTSIDE(c);
    if (un < 1 || vn < 1) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    c->st.grid2_n[0] = un;
    c->st.grid2_n[1] = vn;
    c->st.grid2_u[0] = u1;
    c->st.grid2_u[1] = u2;
    c->st.grid2_v[0] = v1;
    c->st.grid2_v[1] = v2;
}

/* glEvalCoord and glEvalPoint are allowed inside glBegin/glEnd and
 * outside: there the vertex is what glVertex outside is (imm.c ignores
 * it), and the current values stay as they were either way */
void gli_EvalCoord1f(struct gl_context *c, GLfloat u)
{
    eval1(c, u);
}

void gli_EvalCoord2f(struct gl_context *c, GLfloat u, GLfloat v)
{
    eval2(c, u, v);
}

static GLfloat grid1(const struct gl_context *c, GLint i)
{
    return grid(i, c->st.grid1_n, c->st.grid1_u[0], c->st.grid1_u[1]);
}

static GLfloat grid2u(const struct gl_context *c, GLint i)
{
    return grid(i, c->st.grid2_n[0], c->st.grid2_u[0], c->st.grid2_u[1]);
}

static GLfloat grid2v(const struct gl_context *c, GLint j)
{
    return grid(j, c->st.grid2_n[1], c->st.grid2_v[0], c->st.grid2_v[1]);
}

void gli_EvalPoint1(struct gl_context *c, GLint i)
{
    eval1(c, grid1(c, i));
}

void gli_EvalPoint2(struct gl_context *c, GLint i, GLint j)
{
    eval2(c, grid2u(c, i), grid2v(c, j));
}

/* 5.1: GL_POINT is one GL_POINTS primitive, GL_LINE one GL_LINE_STRIP */
void gli_EvalMesh1(struct gl_context *c, GLenum mode, GLint i1, GLint i2)
{
    GLint i;
    GL_OUTSIDE(c);
    if (mode != GL_POINT && mode != GL_LINE) {
        gl_error_enum(c, mode, mode);
        return;
    }
    gli_Begin(c, mode == GL_POINT ? GL_POINTS : GL_LINE_STRIP);
    for (i = i1; i <= i2; i++) eval1(c, grid1(c, i));
    gli_End(c);
}

/* 5.1, with i the u index (i1..i2) and j the v index (j1..j2): GL_FILL is
 * a GL_QUAD_STRIP for each row j..j+1 (the spec's primitive; Mesa draws
 * triangle strips), GL_LINE the line strips of every row and then of every
 * column, GL_POINT one GL_POINTS of all, rows in turn */
void gli_EvalMesh2(struct gl_context *c, GLenum mode, GLint i1, GLint i2, GLint j1, GLint j2)
{
    GLint i, j;
    GL_OUTSIDE(c);
    switch (mode) {
    case GL_FILL:
        for (j = j1; j < j2; j++) {
            GLfloat v0 = grid2v(c, j), v1 = grid2v(c, j + 1);
            gli_Begin(c, GL_QUAD_STRIP);
            for (i = i1; i <= i2; i++) {
                GLfloat u = grid2u(c, i);
                eval2(c, u, v0);
                eval2(c, u, v1);
            }
            gli_End(c);
        }
        return;
    case GL_LINE:
        for (j = j1; j <= j2; j++) {
            GLfloat v = grid2v(c, j);
            gli_Begin(c, GL_LINE_STRIP);
            for (i = i1; i <= i2; i++) eval2(c, grid2u(c, i), v);
            gli_End(c);
        }
        for (i = i1; i <= i2; i++) {
            GLfloat u = grid2u(c, i);
            gli_Begin(c, GL_LINE_STRIP);
            for (j = j1; j <= j2; j++) eval2(c, u, grid2v(c, j));
            gli_End(c);
        }
        return;
    case GL_POINT:
        gli_Begin(c, GL_POINTS);
        for (j = j1; j <= j2; j++) {
            GLfloat v = grid2v(c, j);
            for (i = i1; i <= i2; i++) eval2(c, grid2u(c, i), v);
        }
        gli_End(c);
        return;
    }
    gl_error_enum(c, mode, mode);
}

/* ------------------------------------------------------------ glGetMap (6.1.3) */

/* query's values for target: their count, the control points in *src
 * (GL_COEFF: the copy, or the initial point) or the order and domain in
 * small (*src NULL); -1 after an error */
static int get_map(struct gl_context *c, GLenum target, GLenum query, const GLfloat **src, GLdouble *small)
{
    int k1 = map_k(target, GL_MAP1_COLOR_4), k2 = map_k(target, GL_MAP2_COLOR_4), k = k1 >= 0 ? k1 : k2;
    *src = NULL;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return -1;
    }
    if (k < 0) {
        gl_error_enum(c, target, query);
        return -1;
    }
    switch (query) {
    case GL_COEFF:
        if (k1 >= 0) {
            *src = c->map1[k].pts ? c->map1[k].pts : initial[k];
            return c->map1[k].order * comps[k];
        }
        *src = c->map2[k].pts ? c->map2[k].pts : initial[k];
        return c->map2[k].uorder * c->map2[k].vorder * comps[k];
    case GL_ORDER:
        if (k1 >= 0) {
            small[0] = c->map1[k].order;
            return 1;
        }
        small[0] = c->map2[k].uorder;
        small[1] = c->map2[k].vorder;
        return 2;
    case GL_DOMAIN:
        if (k1 >= 0) {
            small[0] = c->map1[k].u1;
            small[1] = c->map1[k].u2;
            return 2;
        }
        small[0] = c->map2[k].u1;
        small[1] = c->map2[k].u2;
        small[2] = c->map2[k].v1;
        small[3] = c->map2[k].v2;
        return 4;
    }
    gl_error_enum(c, target, query);
    return -1;
}

void gli_GetMapdv(struct gl_context *c, GLenum target, GLenum query, GLdouble *v)
{
    const GLfloat *src;
    GLdouble small[4];
    int n = get_map(c, target, query, &src, small), i;
    if (!v) return;
    for (i = 0; i < n; i++) v[i] = src ? (GLdouble)src[i] : small[i];
}

void gli_GetMapfv(struct gl_context *c, GLenum target, GLenum query, GLfloat *v)
{
    const GLfloat *src;
    GLdouble small[4];
    int n = get_map(c, target, query, &src, small), i;
    if (!v) return;
    for (i = 0; i < n; i++) v[i] = src ? src[i] : (GLfloat)small[i];
}

/* integers: rounded to the nearest (6.1.2) */
void gli_GetMapiv(struct gl_context *c, GLenum target, GLenum query, GLint *v)
{
    const GLfloat *src;
    GLdouble small[4];
    int n = get_map(c, target, query, &src, small), i;
    if (!v) return;
    for (i = 0; i < n; i++) {
        GLdouble x = src ? (GLdouble)src[i] : small[i];
        x = x < 0 ? x - 0.5 : x + 0.5;
        v[i] = x >= 2147483647.0 ? 2147483647 : x <= -2147483648.0 ? (GLint)0x80000000u : (GLint)x;
    }
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

void gl_eval_context_fini(struct gl_context *c)
{
    int k;
    for (k = 0; k < GL_MAPS; k++) {
        gl_free(c->map1[k].pts);
        gl_free(c->map2[k].pts);
        c->map1[k].pts = NULL;
        c->map2[k].pts = NULL;
    }
}

/* table 6.18's grids (the maps themselves are glGetMap's) */
int gl_eval_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    switch (pname) {
    case GL_MAP1_GRID_DOMAIN:
        gl_set4(r, GL_K_INT, c->st.grid1_u[0], c->st.grid1_u[1], 0, 0);
        r->n = 2;
        return 1;
    case GL_MAP1_GRID_SEGMENTS:
        gl_set1(r, GL_K_INT, c->st.grid1_n);
        return 1;
    case GL_MAP2_GRID_DOMAIN:
        gl_set4(r, GL_K_INT, c->st.grid2_u[0], c->st.grid2_u[1], c->st.grid2_v[0], c->st.grid2_v[1]);
        return 1;
    case GL_MAP2_GRID_SEGMENTS:
        gl_set4(r, GL_K_INT, c->st.grid2_n[0], c->st.grid2_n[1], 0, 0);
        r->n = 2;
        return 1;
    }
    return 0;
}
