/* SPDX-License-Identifier: MIT */
/*
 * scenes_light.c - the scenes of the generators' two-sided lighting and
 * position w (docs/history/plans/gl11-plan.md 5, WP5b): `light/two-side`,
 * `light/two-side-material`, `light/two-side-cull`, `light/two-side-flat`,
 * `light/two-side-lines`, `light/specular-overflow`, `xform/vertex-w`, `texgen/normalize`. Written
 * against the GL API and judged against scenes.c's model (scenes_int.h).
 *
 * The lit scenes draw under gls_lit_ortho: eye x, y in pixels from the
 * drawable's middle, the modelview the identity. A vertex is a point of
 * that space with its normal and colour; with a w it is sent as (x w, y w,
 * z w, w), the same point (2.10), lit at the point (2.13.1) and
 * interpolated with its clip w, which under the orthographic projection is
 * that w (3.5.1).
 */
#include "scenes_int.h"

/* ------------------------------------------------------------ the two-sided model (2.13.1, 2.13.3) */

struct mtwo {
    struct mlit f;                      /* the lights, the light model, the front material */
    double bamb[4], bdif[4], bspc[4], bemi[4];
    int bshin;
    int two;                            /* GL_LIGHT_MODEL_TWO_SIDE */
    GLenum cm_face;                     /* f.cm: GL_COLOR_MATERIAL on this face (f.cm_mode) */
};

struct tv {
    double p[3];                        /* the point: eye x, y from the middle, z */
    double w;
    double n[3];
    GLubyte col[4];
};

static void set4(double *d, double a, double b, double c, double e)
{
    d[0] = a;
    d[1] = b;
    d[2] = c;
    d[3] = e;
}

static void two_init(struct mtwo *s)
{
    gls_mlit_init(&s->f);
    set4(s->bamb, 0.2, 0.2, 0.2, 1);
    set4(s->bdif, 0.8, 0.8, 0.8, 1);
    set4(s->bspc, 0, 0, 0, 1);
    set4(s->bemi, 0, 0, 0, 1);
    s->bshin = 0;
    s->two = 1;
    s->cm_face = GL_FRONT_AND_BACK;
}

static void two_apply(struct gls *e, const struct mtwo *s)
{
    const struct gls_gl *g = &e->gl;
    struct mlit f = s->f;
    GLfloat v[4];
    int k;
    f.cm = 0;
    gls_mlit_apply(e, &f);              /* both faces the front material, no colour material */
    for (k = 0; k < 4; k++) v[k] = (GLfloat)s->bamb[k];
    g->Materialfv(GL_BACK, GL_AMBIENT, v);
    for (k = 0; k < 4; k++) v[k] = (GLfloat)s->bdif[k];
    g->Materialfv(GL_BACK, GL_DIFFUSE, v);
    for (k = 0; k < 4; k++) v[k] = (GLfloat)s->bspc[k];
    g->Materialfv(GL_BACK, GL_SPECULAR, v);
    for (k = 0; k < 4; k++) v[k] = (GLfloat)s->bemi[k];
    g->Materialfv(GL_BACK, GL_EMISSION, v);
    g->Materialf(GL_BACK, GL_SHININESS, (GLfloat)s->bshin);
    g->LightModeli(GL_LIGHT_MODEL_TWO_SIDE, s->two);
    if (s->f.cm) {
        g->ColorMaterial(s->cm_face, s->f.cm_mode);
        g->Enable(GL_COLOR_MATERIAL);
    }
}

/* the colour of vertex v on the front or the back face: the back with the
 * back material and the reversed normal, the colour material where it is
 * the face's */
static void face_colour(const struct mtwo *s, const struct tv *v, int back, double *o)
{
    struct mlit m = s->f;
    double n[3], c[4];
    int k;
    for (k = 0; k < 4; k++) c[k] = v->col[k] / 255.0;
    for (k = 0; k < 3; k++) n[k] = back ? -v->n[k] : v->n[k];
    if (back) {
        for (k = 0; k < 4; k++) {
            m.mamb[k] = s->bamb[k];
            m.mdif[k] = s->bdif[k];
            m.mspc[k] = s->bspc[k];
            m.memi[k] = s->bemi[k];
        }
        m.shin = s->bshin;
    }
    m.cm = s->f.cm && s->cm_face != (back ? GL_FRONT : GL_BACK);
    gls_m_lit(&m, v->p, n, c, o);
}

static void window_of(const struct gls *e, const struct tv *v, struct mv *o)
{
    o->x = v->p[0] + e->w * 0.5;
    o->y = v->p[1] + e->h * 0.5;
    o->z = 0;
    o->w = v->w;
}

static void send(struct gls *e, const struct tv *v)
{
    const struct gls_gl *g = &e->gl;
    g->Color4ub(v->col[0], v->col[1], v->col[2], v->col[3]);
    g->Normal3f((GLfloat)v->n[0], (GLfloat)v->n[1], (GLfloat)v->n[2]);
    if (v->w == 1.0) g->Vertex3f((GLfloat)v->p[0], (GLfloat)v->p[1], (GLfloat)v->p[2]);
    else g->Vertex4f((GLfloat)(v->p[0] * v->w), (GLfloat)(v->p[1] * v->w), (GLfloat)(v->p[2] * v->w), (GLfloat)v->w);
}

/* The model of primitive `prim` of n lit vertices: each triangle's facing
 * by its window area and glFrontFace (2.13.1, 3.5.1), its vertices' front
 * or back colours (the front ones on both faces without two-sided
 * lighting), a culled face nothing (`cull`: 0, GL_FRONT, GL_BACK); flat:
 * the provoking vertex's colour of that face (2.13.7) */
#define TV_MAX 32
static void model_prim(struct gls *e, const struct mtwo *s, GLenum prim, const struct tv *v, unsigned n, GLenum front,
                       GLenum cull, int flat)
{
    static unsigned tri[TV_MAX][3], prov[TV_MAX];
    unsigned nt = gls_decompose(prim, n, tri, prov), t;
    for (t = 0; t < nt; t++) {
        struct mv m[3];
        double area, fc[4];
        int back, q, k;
        for (q = 0; q < 3; q++) window_of(e, &v[tri[t][q]], &m[q]);
        area = (m[1].x - m[0].x) * (m[2].y - m[0].y) - (m[2].x - m[0].x) * (m[1].y - m[0].y);
        back = (area > 0) != (front == GL_CCW);
        if (cull == (GLenum)(back ? GL_BACK : GL_FRONT)) continue;
        for (q = 0; q < 3; q++) {
            double c[4];
            face_colour(s, &v[tri[t][q]], back && s->two, c);
            for (k = 0; k < 4; k++) m[q].c[k] = c[k];
        }
        if (flat) face_colour(s, &v[prov[t]], back && s->two, fc);
        gls_m_tri(e, &m[0], &m[1], &m[2], flat ? fc : NULL);
    }
}

static void draw_prim(struct gls *e, const struct mtwo *s, GLenum prim, const struct tv *v, unsigned n, GLenum front,
                      GLenum cull, int flat)
{
    unsigned i;
    e->gl.Begin(prim);
    for (i = 0; i < n; i++) send(e, &v[i]);
    e->gl.End();
    model_prim(e, s, prim, v, n, front, cull, flat);
}

/* cell k of an nx x ny grid over the drawable (a pixel between the cells)
 * as two triangles of one normal, counter-clockwise or clockwise in the
 * window; the corners' colours from the palette when `colours` */
static unsigned cell(const struct gls *e, int k, int nx, int ny, const double *nrm, int cw, int colours, struct tv *v)
{
    static const int ccw[6] = { 0, 1, 2, 0, 2, 3 }, cwo[6] = { 0, 2, 1, 0, 3, 2 };
    int cwd = (e->w - 2) / nx, chd = (e->h - 2) / ny, q, i;
    double x0 = 1 + (k % nx) * cwd - e->w * 0.5, y0 = 1 + (k / nx) * chd - e->h * 0.5;
    for (q = 0; q < 6; q++) {
        int c = cw ? cwo[q] : ccw[q];
        struct tv *t = &v[q];
        t->p[0] = x0 + ((c == 1 || c == 2) ? cwd - 1 : 0);
        t->p[1] = y0 + (c >= 2 ? chd - 1 : 0);
        t->p[2] = -20.0;
        t->w = 1.0;
        for (i = 0; i < 3; i++) t->n[i] = nrm[i];
        t->col[0] = t->col[1] = t->col[2] = t->col[3] = 255;
        if (colours) {
            double d[4];
            gls_colour_of(1 + (k + c) % 6, d, t->col);
            t->col[3] = (GLubyte)(64 + 48 * c);
        }
    }
    return 6;
}

static const double two_nrm[12][3] = { { 0, 0, 1 }, { 0.6, 0, 0.8 }, { 0, 0.6, -0.8 }, { -0.6, 0, 0.8 },
                                       { 0, -0.6, -0.8 }, { 0.48, 0.6, 0.64 }, { 1, 0, 0 }, { 0, 0, -1 },
                                       { 0.36, 0.48, -0.8 }, { -0.36, -0.48, 0.8 }, { 0.8, -0.6, 0 }, { 0, 0.28, -0.96 } };

/* two directional lights, one from the viewer's side and one from behind
 * the surface, and a point light with attenuation; materials that tell
 * the faces apart */
static void two_lights(struct gls *e, struct mtwo *s)
{
    two_init(s);
    s->f.l[0].on = 1;
    set4(s->f.l[0].pos, 0.3, 0.4, 1.0, 0.0);
    set4(s->f.l[0].dif, 0.9, 0.7, 0.5, 1);
    set4(s->f.l[0].amb, 0.1, 0.05, 0.15, 1);
    s->f.l[3].on = 1;
    set4(s->f.l[3].pos, -0.2, 0.1, -1.0, 0.0);
    set4(s->f.l[3].dif, 0.4, 0.8, 0.9, 1);
    s->f.l[5].on = 1;
    set4(s->f.l[5].pos, e->w * 0.2, -e->h * 0.1, 10.0, 1.0);
    set4(s->f.l[5].dif, 0.5, 0.3, 0.6, 1);
    s->f.l[5].att[0] = 0.6; s->f.l[5].att[1] = 0.01; s->f.l[5].att[2] = 0.0002;
    set4(s->f.mdif, 0.3, 0.9, 0.4, 0.75);
    set4(s->f.mamb, 0.5, 0.6, 0.2, 1);
    set4(s->f.memi, 0.0, 0.05, 0.1, 1);
    set4(s->bdif, 0.9, 0.3, 0.5, 0.25);
    set4(s->bamb, 0.7, 0.1, 0.4, 1);
    set4(s->bemi, 0.1, 0.0, 0.0, 1);
}

/* GL_LIGHT_MODEL_TWO_SIDE: twelve cells, half of them wound clockwise,
 * normals towards and away from each light: a back-facing cell has the
 * back material lit along the reversed normal. Then glFrontFace(GL_CW):
 * the faces exchange. Then one-sided again: every cell the front material
 * with its normal as given */
static void s_two_side(struct gls *e)
{
    struct mtwo s;
    struct tv v[6];
    int pass, k;
    for (pass = 0; pass < 3; pass++) {
        GLenum front = pass == 1 ? GL_CW : GL_CCW;
        gls_lit_ortho(e);
        two_lights(e, &s);
        s.two = pass != 2;
        gls_clear_to(e, 0, 0, 0, 255);
        two_apply(e, &s);
        e->gl.FrontFace(front);
        for (k = 0; k < 12; k++) {
            unsigned n = cell(e, k, 4, 3, two_nrm[k], (k + k / 4) & 1, 0, v);
            draw_prim(e, &s, GL_TRIANGLES, v, n, front, 0, 0);
        }
        e->gl.FrontFace(GL_CCW);
        gls_lit_off(e);
        gls_check(e, pass == 0 ? "two-sided: back faces the back material and the reversed normal"
                     : pass == 1 ? "two-sided under glFrontFace(GL_CW)" : "one-sided again: the front material on both faces");
    }
    e->gl.LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 0);
}

/* the materials by face: the colour material on the front, the back or
 * both faces and its modes with a colour at every vertex (2.13.3), a
 * specular term on the back face alone and on both with their own
 * shininess, the local viewer; the back face's alpha is its diffuse
 * material's or the colour's */
static void s_two_side_material(struct gls *e)
{
    static const struct { GLenum face, mode; int fspec, bspec, local; const char *what; } c[6] = {
        { GL_BACK, GL_DIFFUSE, 0, 0, 0, "colour material GL_BACK GL_DIFFUSE" },
        { GL_FRONT, GL_AMBIENT_AND_DIFFUSE, 0, 1, 0, "colour material GL_FRONT, a specular term on the back alone" },
        { GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE, 1, 1, 1, "colour material on both faces, both specular, local viewer" },
        { GL_BACK, GL_EMISSION, 1, 0, 0, "colour material GL_BACK GL_EMISSION, a specular term on the front alone" },
        { GL_BACK, GL_SPECULAR, 0, 1, 1, "colour material GL_BACK GL_SPECULAR, local viewer" },
        { GL_FRONT_AND_BACK, GL_AMBIENT, 0, 0, 0, "colour material on both faces GL_AMBIENT" },
    };
    struct mtwo s;
    struct tv v[6];
    int i, k;
    for (i = 0; i < 6; i++) {
        gls_lit_ortho(e);
        two_lights(e, &s);
        set4(s.f.l[0].spc, 0.9, 0.8, 1.0, 1);
        set4(s.f.l[3].spc, 1.0, 0.7, 0.6, 1);
        if (c[i].fspec) {
            set4(s.f.mspc, 0.7, 0.8, 0.5, 1);
            s.f.shin = 6;
        }
        if (c[i].bspec) {
            set4(s.bspc, 0.6, 0.5, 0.9, 1);
            s.bshin = 3;
        }
        s.f.local = c[i].local;
        s.f.cm = 1;
        s.f.cm_mode = c[i].mode;
        s.cm_face = c[i].face;
        gls_clear_to(e, 0, 0, 0, 255);
        two_apply(e, &s);
        for (k = 0; k < 12; k++) {
            unsigned n = cell(e, k, 4, 3, two_nrm[(k + i) % 12], (k + k / 4 + i) & 1, 1, v);
            draw_prim(e, &s, GL_TRIANGLES, v, n, GL_CCW, 0, 0);
        }
        e->gl.Disable(GL_COLOR_MATERIAL);
        gls_lit_off(e);
        gls_check(e, c[i].what);
    }
    e->gl.LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 0);
}

/* culling beside it: with GL_BACK culled only front faces are left, with
 * their front colours; with GL_FRONT culled only back faces, with the back
 * colours (the faces by the same rule, 3.5.1); under glFrontFace(GL_CW) too */
static void s_two_side_cull(struct gls *e)
{
    static const struct { GLenum cull, front; const char *what; } c[4] = {
        { GL_BACK, GL_CCW, "two-sided, GL_BACK culled" },
        { GL_FRONT, GL_CCW, "two-sided, GL_FRONT culled: the back colours alone" },
        { GL_FRONT, GL_CW, "two-sided, GL_FRONT culled under GL_CW" },
        { GL_BACK, GL_CW, "two-sided, GL_BACK culled under GL_CW" },
    };
    struct mtwo s;
    struct tv v[6];
    int i, k;
    for (i = 0; i < 4; i++) {
        gls_lit_ortho(e);
        two_lights(e, &s);
        gls_clear_to(e, 0, 0, 0, 255);
        two_apply(e, &s);
        e->gl.FrontFace(c[i].front);
        e->gl.CullFace(c[i].cull);
        e->gl.Enable(GL_CULL_FACE);
        for (k = 0; k < 12; k++) {
            unsigned n = cell(e, k, 4, 3, two_nrm[(k + 2 * i) % 12], (k + k / 4) & 1, 0, v);
            draw_prim(e, &s, GL_TRIANGLES, v, n, c[i].front, c[i].cull, 0);
        }
        e->gl.Disable(GL_CULL_FACE);
        e->gl.CullFace(GL_BACK);
        e->gl.FrontFace(GL_CCW);
        gls_lit_off(e);
        gls_check(e, c[i].what);
    }
    e->gl.LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 0);
}

/* GL_FLAT beside it (2.13.7): a primitive's colour is its provoking
 * vertex's, of the face the polygon shows: strips, fans, quads and a
 * polygon, wound either way, normals and colours differing by vertex */
static void s_two_side_flat(struct gls *e)
{
    static const GLenum prims[4] = { GL_TRIANGLE_STRIP, GL_TRIANGLE_FAN, GL_QUAD_STRIP, GL_POLYGON };
    struct mtwo s;
    int pass, p;
    for (pass = 0; pass < 2; pass++) {
        gls_lit_ortho(e);
        two_lights(e, &s);
        s.f.cm = 1;
        s.f.cm_mode = GL_AMBIENT_AND_DIFFUSE;
        s.cm_face = pass ? GL_BACK : GL_FRONT_AND_BACK;
        gls_clear_to(e, 0, 0, 0, 255);
        two_apply(e, &s);
        e->gl.ShadeModel(GL_FLAT);
        for (p = 0; p < 8; p++) {
            GLenum prim = prims[p % 4];
            struct tv v[6];
            int mirror = p >= 4, q, i;
            double cx = (p % 4) * (e->w / 4) + e->w / 8 - e->w * 0.5, cy = (p / 4) * (e->h / 2) + e->h / 4 - e->h * 0.5;
            double hx = e->w / 8 - 1.5, hy = e->h / 4 - 1.5;
            /* six points: a strip's zigzag, a fan about its first, a hexagon */
            for (q = 0; q < 6; q++) {
                double x, y, d[4];
                if (prim == GL_TRIANGLE_STRIP || prim == GL_QUAD_STRIP) {
                    x = -hx + hx * (q / 2);
                    y = (q & 1) ? hy : -hy;
                } else if (prim == GL_TRIANGLE_FAN) {
                    static const double fx[6] = { 0, 1, 0.6, 0, -0.6, -1 }, fy[6] = { -1, -0.2, 0.7, 1, 0.7, -0.2 };
                    x = hx * fx[q];
                    y = hy * fy[q];
                } else {
                    static const double px[6] = { -0.5, 0.5, 1, 0.5, -0.5, -1 }, py[6] = { -1, -1, 0, 1, 1, 0 };
                    x = hx * px[q];
                    y = hy * py[q];
                }
                v[q].p[0] = cx + (mirror ? -x : x);
                v[q].p[1] = cy + y;
                v[q].p[2] = -20.0;
                v[q].w = 1.0;
                for (i = 0; i < 3; i++) v[q].n[i] = two_nrm[(p + 2 * q) % 12][i];
                gls_colour_of(1 + (p + q) % 6, d, v[q].col);
            }
            draw_prim(e, &s, prim, v, 6, GL_CCW, 0, 1);
        }
        e->gl.ShadeModel(GL_SMOOTH);
        e->gl.Disable(GL_COLOR_MATERIAL);
        gls_lit_off(e);
        /* a lit colour is a computed one: within a step, as an interpolated one is judged */
        for (p = 0; p < e->w * e->h; p++)
            if (gls_care[p] == 1) gls_care[p] = 2;
        gls_check(e, pass ? "two-sided GL_FLAT, the colour material on the back face"
                          : "two-sided GL_FLAT: the provoking vertex's colour of the face shown");
    }
    e->gl.LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 0);
}

/* the pixels of row y from x0 to x1 that are colour c (rgb within a 5-bit step) */
static int row_count(const struct gls *e, int y, int x0, int x1, const double *c)
{
    int x, k, n = 0;
    for (x = x0; x <= x1; x++) {
        const GLubyte *px = &gls_got[(y * e->w + x) * 4];
        int ok = 1;
        for (k = 0; k < 3; k++) {
            int d = (int)px[k] - (int)(c[k] * 255.0 + 0.5);
            if (d < -10 || d > 10) ok = 0;
        }
        n += ok;
    }
    return n;
}

/* What is no filled polygon (2.13.1: the back colour belongs to
 * back-facing polygons): GL_LINES under two-sided lighting have the front
 * colour; a polygon drawn in GL_LINE mode has its face's, a clockwise
 * one's outline the back colour. Directional lights and one normal, so a
 * face has one colour; judged on the long edges' inner pixels, which a
 * line through the pixel centres covers whole in every configuration */
static void s_two_side_lines(struct gls *e)
{
    static const int qx[4] = { 4, 40, 40, 4 }, qy[4] = { 0, 0, 8, 8 };
    const struct gls_gl *g = &e->gl;
    struct mtwo s;
    struct tv v[4];
    double cf[4], cb[4];
    int q, k, n;
    gls_lit_ortho(e);
    two_lights(e, &s);
    s.f.l[5].on = 0;
    for (q = 0; q < 4; q++) {
        v[q].p[2] = -20.0;
        v[q].w = 1.0;
        v[q].n[0] = 0; v[q].n[1] = 0; v[q].n[2] = 1;
        for (k = 0; k < 4; k++) v[q].col[k] = 255;
    }
    v[0].p[0] = v[0].p[1] = 0;
    face_colour(&s, &v[0], 0, cf);
    face_colour(&s, &v[0], 1, cb);
    gls_clear_to(e, 0, 0, 0, 255);
    two_apply(e, &s);
    /* two segments along rows 4 and 8 */
    g->Begin(GL_LINES);
    for (q = 0; q < 4; q++) {
        v[q].p[0] = ((q & 1) ? 40.5 : 4.5) - e->w * 0.5;
        v[q].p[1] = (q < 2 ? 4.5 : 8.5) - e->h * 0.5;
        send(e, &v[q]);
    }
    g->End();
    /* a clockwise quadrilateral's outline over rows 14 and 22, a counter-clockwise one's over rows 30 and 38 */
    g->PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    for (k = 0; k < 2; k++) {
        g->Begin(GL_QUADS);
        for (q = 0; q < 4; q++) {
            int c = k ? q : 3 - q;
            v[q].p[0] = qx[c] + 0.5 - e->w * 0.5;
            v[q].p[1] = (k ? 30 : 14) + qy[c] + 0.5 - e->h * 0.5;
            send(e, &v[q]);
        }
        g->End();
    }
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    gls_lit_off(e);
    g->LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 0);
    gls_read_all(e);
    n = row_count(e, 4, 6, 38, cf) + row_count(e, 8, 6, 38, cf);
    gls_say(e, n == 66, "GL_LINES under two-sided lighting: the front colour", "%d of 66 pixels (the back colour: %d)", n,
            row_count(e, 4, 6, 38, cb) + row_count(e, 8, 6, 38, cb));
    n = row_count(e, 14, 6, 38, cb) + row_count(e, 22, 6, 38, cb);
    gls_say(e, n == 66, "a clockwise polygon in GL_LINE mode: the back colour", "%d of 66 pixels (the front colour: %d)", n,
            row_count(e, 14, 6, 38, cf) + row_count(e, 22, 6, 38, cf));
    n = row_count(e, 30, 6, 38, cf) + row_count(e, 38, 6, 38, cf);
    gls_say(e, n == 66, "a counter-clockwise polygon in GL_LINE mode: the front colour", "%d of 66 pixels (the back colour: %d)",
            n, row_count(e, 30, 6, 38, cb) + row_count(e, 38, 6, 38, cb));
}

/* A specular power beyond a float (2.13.1): normals sixteen times too long
 * without GL_NORMALIZE, shininess 128, the light from (0, 0.8, -0.6) (h =
 * normalize((0, 0.8, 0.4))). Turned from the light with n.h = 2.5: the
 * term is f = 0 times the power, the colour the ambient and emission terms
 * alone. Facing the light: every channel saturates. Beside them unit
 * normals, and the same on the back face under two-sided lighting */
static void s_specular_overflow(struct gls *e)
{
    static const double nrm[4][3] = { { 0, 16 * -0.3, 16 * 0.954 }, { 0, 16 * 0.6, 16 * 0.8 }, { 0, -0.3, 0.954 },
                                      { 0, 0.6, 0.8 } };
    struct mtwo s;
    struct tv v[6];
    int pass, k, i;
    for (pass = 0; pass < 2; pass++) {
        gls_lit_ortho(e);
        two_init(&s);
        s.two = pass;
        s.f.l[0].on = 1;
        set4(s.f.l[0].pos, 0.0, 0.8, -0.6, 0.0);
        set4(s.f.l[0].dif, 0.02, 0.03, 0.01, 1);
        set4(s.f.l[0].spc, 1.0, 0.9, 0.8, 1);
        set4(s.f.l[0].amb, 0.5, 0.25, 0.75, 1);
        set4(s.f.lm_amb, 0, 0, 0, 1);
        set4(s.f.mamb, 0.5, 1.0, 0.25, 1);
        set4(s.f.mdif, 0.5, 0.5, 0.5, 1);
        set4(s.f.mspc, 0.5, 0.25, 0.75, 1);
        set4(s.f.memi, 0.0, 0.0, 0.125, 1);
        s.f.shin = 128;
        for (k = 0; k < 4; k++) {
            s.bamb[k] = s.f.mamb[k];
            s.bdif[k] = s.f.mdif[k];
            s.bspc[k] = s.f.mspc[k];
            s.bemi[k] = s.f.memi[k];
        }
        s.bshin = 128;
        gls_clear_to(e, 0, 0, 0, 255);
        two_apply(e, &s);
        for (k = 0; k < 4; k++) {
            double n[3];
            /* the second pass shows the back faces: wound clockwise, the normals reversed */
            for (i = 0; i < 3; i++) n[i] = pass ? -nrm[k][i] : nrm[k][i];
            draw_prim(e, &s, GL_TRIANGLES, v, cell(e, k, 2, 2, n, pass, 0, v), GL_CCW, 0, 0);
        }
        gls_lit_off(e);
        gls_check(e, pass ? "a specular power that overflows, on the back face"
                          : "a specular power that overflows: 0 on a face turned from the light");
    }
    e->gl.LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 0);
}

/* ------------------------------------------------------------ the position's w (2.10) */

/* glVertex4 and a vertex array of four with w other than 1: the same
 * points, the colours interpolated by the clip w's (3.5.1); then lit by a
 * point light, which sees the point x / w (2.13.1), with the local viewer's
 * specular term */
static void s_vertex_w(struct gls *e)
{
    static const double ws[4] = { 1.0, 2.0, 4.0, 0.5 };
    static GLfloat pos[24][4];
    static GLubyte col[24][4];
    const struct gls_gl *g = &e->gl;
    struct mtwo s;
    struct tv v[6];
    int pass, k, q;
    unsigned n;
    /* unlit: immediate, then arrays */
    for (pass = 0; pass < 2; pass++) {
        gls_lit_ortho(e);
        two_init(&s);
        gls_clear_to(e, 0, 0, 0, 255);
        for (k = 0; k < 4; k++) {
            double up[3] = { 0, 0, 1 };
            n = cell(e, k, 2, 2, up, 0, 1, v);
            for (q = 0; q < 6; q++) {
                int corner = (int)(v[q].p[0] > v[0].p[0]) + 2 * (int)(v[q].p[1] > v[0].p[1]);
                v[q].w = ws[(corner + k) % 4];
                v[q].col[3] = 255;
            }
            if (!pass) {
                g->Begin(GL_TRIANGLES);
                for (q = 0; q < 6; q++) send(e, &v[q]);
                g->End();
            } else {
                for (q = 0; q < 6; q++) {
                    int i;
                    for (i = 0; i < 3; i++) pos[k * 6 + q][i] = (GLfloat)(v[q].p[i] * v[q].w);
                    pos[k * 6 + q][3] = (GLfloat)v[q].w;
                    for (i = 0; i < 4; i++) col[k * 6 + q][i] = v[q].col[i];
                }
            }
            for (q = 0; q < 6; q += 3) {
                struct mv m[3];
                int j, i;
                for (j = 0; j < 3; j++) {
                    window_of(e, &v[q + j], &m[j]);
                    for (i = 0; i < 4; i++) m[j].c[i] = v[q + j].col[i] / 255.0;
                }
                gls_m_tri(e, &m[0], &m[1], &m[2], NULL);
            }
        }
        if (pass) {
            g->VertexPointer(4, GL_FLOAT, 0, pos);
            g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, col);
            g->EnableClientState(GL_VERTEX_ARRAY);
            g->EnableClientState(GL_COLOR_ARRAY);
            g->DrawArrays(GL_TRIANGLES, 0, 24);
            g->DisableClientState(GL_VERTEX_ARRAY);
            g->DisableClientState(GL_COLOR_ARRAY);
        }
        gls_lit_off(e);
        gls_check(e, pass ? "a vertex array of four components with w: perspective by w"
                          : "glVertex4 with w: the same points, the colours' perspective by w");
    }
    /* lit by a point light near the plane and a spot light: the vectors from the point x / w */
    gls_lit_ortho(e);
    two_init(&s);
    s.two = 0;
    s.f.l[1].on = 1;
    set4(s.f.l[1].pos, -e->w * 0.5, e->h * 0.25, -16.0, 2.0);  /* (-w / 4, h / 8, -8) */
    set4(s.f.l[1].dif, 1.0, 0.8, 0.3, 1);
    set4(s.f.l[1].spc, 0.6, 0.6, 0.9, 1);
    s.f.l[1].att[0] = 0.4; s.f.l[1].att[1] = 0.03; s.f.l[1].att[2] = 0.0006;
    s.f.l[2].on = 1;
    set4(s.f.l[2].pos, e->w * 0.2, -e->h * 0.1, 15.0, 1.0);
    s.f.l[2].dir[0] = 0.1; s.f.l[2].dir[1] = 0.05; s.f.l[2].dir[2] = -1;
    s.f.l[2].cutoff = 80; s.f.l[2].cos_cutoff = 0.17364817766693036;
    s.f.l[2].exponent = 2;
    set4(s.f.l[2].dif, 0.2, 0.5, 0.9, 1);
    set4(s.f.mspc, 0.5, 0.5, 0.5, 1);
    s.f.shin = 4;
    s.f.local = 1;
    set4(s.f.lm_amb, 0.1, 0.1, 0.1, 1);
    gls_clear_to(e, 0, 0, 0, 255);
    two_apply(e, &s);
    for (k = 0; k < 12; k++) {
        double nn[3] = { 0, 0, 1 };
        nn[0] = 0.1 * (k % 4) - 0.15;
        nn[1] = 0.12 * (k / 4) - 0.12;
        n = cell(e, k, 4, 3, nn, 0, 0, v);
        for (q = 0; q < 6; q++) {
            int corner = (int)(v[q].p[0] > v[0].p[0]) + 2 * (int)(v[q].p[1] > v[0].p[1]);
            v[q].w = (k & 1) ? ws[(corner + k / 2) % 4] : ws[(k / 2) % 4];
        }
        draw_prim(e, &s, GL_TRIANGLES, v, n, GL_CCW, 0, 0);
    }
    gls_lit_off(e);
    gls_check(e, "glVertex4 with w lit by a point and a spot light, local viewer: at the point x / w");
}

/* ------------------------------------------------------------ GL_NORMALIZE without lighting (2.10.3) */

/* GL_SPHERE_MAP with GL_NORMALIZE and no lighting: the normal is
 * normalised whatever reads it. The eye looks along -z at vertices far
 * down the axis (u = (0, 0, -1) within 4e-4), so a unit normal (a, b, c)
 * gives (s, t) = (a, b) / 2 + 0.5 (2.10.4), a texel centre of an 8 x 8
 * GL_NEAREST texture for each cell; the normals are given three times and
 * a quarter as long. Then the same with unit normals and GL_NORMALIZE off */
static void s_texgen_normalize(struct gls *e)
{
    static const int tx[12][2] = { { 3, 4 }, { 1, 3 }, { 6, 2 }, { 4, 6 }, { 2, 5 }, { 5, 5 },
                                   { 3, 1 }, { 6, 4 }, { 1, 4 }, { 4, 2 }, { 2, 2 }, { 5, 3 } };
    static struct mt t;
    const struct gls_gl *g = &e->gl;
    int pass, k, cwd = (e->w - 2) / 4, chd = (e->h - 2) / 3;
    gls_mt_init(&t, 8, 8, MB_RGBA);
    gls_mt_pattern(&t, 8, 8, 5);
    t.minf = t.magf = GL_NEAREST;
    for (pass = 0; pass < 2; pass++) {
        gls_clear_to(e, 0, 0, 0, 255);
        g->MatrixMode(GL_PROJECTION);
        g->LoadIdentity();
        g->Ortho(-e->w * 0.5, e->w * 0.5, -e->h * 0.5, e->h * 0.5, 0.0, 200000.0);
        g->MatrixMode(GL_MODELVIEW);
        g->LoadIdentity();
        gls_tex_upload(e, &t, 0, GL_RGBA, GL_RGBA);
        gls_tex_params(e, &t);
        g->Enable(GL_TEXTURE_2D);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        g->TexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_SPHERE_MAP);
        g->TexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_SPHERE_MAP);
        g->Enable(GL_TEXTURE_GEN_S);
        g->Enable(GL_TEXTURE_GEN_T);
        if (!pass) g->Enable(GL_NORMALIZE);
        for (k = 0; k < 12; k++) {
            double a = (2 * tx[k][0] + 1) / 8.0 - 1, b = (2 * tx[k][1] + 1) / 8.0 - 1, c2 = 1 - a * a - b * b, c, lo, hi, m;
            double f = pass ? 1.0 : (k & 1) ? 3.0 : 0.25, col[4];
            double x0 = 1 + (k % 4) * cwd, y0 = 1 + (k / 4) * chd;
            /* c = sqrt(1 - a^2 - b^2) by bisection (no libm) */
            lo = 0;
            hi = 1;
            for (m = 0; m < 60; m++) {
                c = (lo + hi) * 0.5;
                if (c * c < c2) lo = c;
                else hi = c;
            }
            c = (lo + hi) * 0.5;
            g->Normal3f((GLfloat)(a * f), (GLfloat)(b * f), (GLfloat)(c * f));
            g->Begin(GL_QUADS);
            g->Vertex3f((GLfloat)(x0 - e->w * 0.5), (GLfloat)(y0 - e->h * 0.5), -100000.0f);
            g->Vertex3f((GLfloat)(x0 + cwd - 1 - e->w * 0.5), (GLfloat)(y0 - e->h * 0.5), -100000.0f);
            g->Vertex3f((GLfloat)(x0 + cwd - 1 - e->w * 0.5), (GLfloat)(y0 + chd - 1 - e->h * 0.5), -100000.0f);
            g->Vertex3f((GLfloat)(x0 - e->w * 0.5), (GLfloat)(y0 + chd - 1 - e->h * 0.5), -100000.0f);
            g->End();
            gls_mt_texel(&t, 0, tx[k][0], tx[k][1], col);
            gls_m_rect(e, x0, y0, x0 + cwd - 1, y0 + chd - 1, col);
        }
        g->Disable(GL_NORMALIZE);
        g->Disable(GL_TEXTURE_GEN_S);
        g->Disable(GL_TEXTURE_GEN_T);
        g->Disable(GL_TEXTURE_2D);
        g->Normal3f(0.0f, 0.0f, 1.0f);
        gls_check(e, pass ? "GL_SPHERE_MAP of unit normals" : "GL_SPHERE_MAP with GL_NORMALIZE, lighting off: scaled normals");
    }
}

const struct gls_scene gls_scenes_light[] = {
    { "light", "two-side", s_two_side },
    { "light", "two-side-material", s_two_side_material },
    { "light", "two-side-cull", s_two_side_cull },
    { "light", "two-side-flat", s_two_side_flat },
    { "light", "two-side-lines", s_two_side_lines },
    { "light", "specular-overflow", s_specular_overflow },
    { "xform", "vertex-w", s_vertex_w },
    { "texgen", "normalize", s_texgen_normalize },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_light(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    g->LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 0);
    g->Disable(GL_COLOR_MATERIAL);
    g->ColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
    g->Disable(GL_NORMALIZE);
    g->Disable(GL_TEXTURE_GEN_S);
    g->Disable(GL_TEXTURE_GEN_T);
    g->Normal3f(0.0f, 0.0f, 1.0f);
}
