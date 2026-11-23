/* SPDX-License-Identifier: MIT */
/*
 * scenes_spec.c - the scenes of the separate specular colour
 * (docs/history/plans/gl13-plan.md WP4, section 5; GL 1.2.1 2.13.1, 2.13.7, 3.9,
 * 3.10, 5.3, table 6.11): `spec` (separate, single, two-side, fog, flat,
 * color-material, state). Written against the GL API and judged against
 * GL's rules (scenes_int.h).
 *
 * A scene runs where GL 1.2 is in force or GL_EXTENSIONS names
 * GL_EXT_separate_specular_color, or, before either, where
 * GL_LIGHT_MODEL_COLOR_CONTROL is accepted (the pending row under
 * GL_OPT_EXT_TEST: gl-gpu and the host tests); elsewhere it prints "not
 * offered" and judges nothing.
 *
 * The model is scenes.c's lighting model (gls_m_lit, GL 1.1 2.13.1) split
 * by 1.2's colour control: the primary colour is the lit colour of the
 * material without its specular colour, the secondary one the lit colour
 * of the specular colour alone (no ambient, diffuse or emissive term),
 * each clamped (2.13.6). A lit surface is drawn as cells of one normal
 * under directional lights and the infinite viewer, so a cell's colours
 * are constant; its texture is a 4 x 4 RGB texture magnified 3 times by
 * GL_NEAREST (no pixel centre on a texel boundary). A fragment is the
 * texture environment on the primary colour, plus the secondary colour's
 * RGB, clamped (3.9), then fog (3.10).
 */
#include "scenes_int.h"
#include <string.h>                     /* memcpy: hal32/crt.c in gltest */

#define CELL 12                         /* a cell's side in pixels: 4 texels of 3 */
#define TEXN 4

/* ------------------------------------------------------------ offered */

static int has_name(const char *list, const char *word)
{
    const char *p = list;
    unsigned n = 0;
    while (word[n]) n++;
    while (p && *p) {
        unsigned k = 0, i = 0;
        while (p[k] && p[k] != ' ') k++;
        if (k == n) {
            while (i < n && p[i] == word[i]) i++;
            if (i == n) return 1;
        }
        p += k;
        while (*p == ' ') p++;
    }
    return 0;
}

/* GL 1.2, the extension's name, or the name accepted (a pending row) */
static int offered(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    if (e->core >= 12 || has_name((const char *)g->GetString(GL_EXTENSIONS), "GL_EXT_separate_specular_color"))
        return 1;
    while (g->GetError() != GL_NO_ERROR) { }
    g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    if (g->GetError() == GL_NO_ERROR) return 1;
    gls_note(e, "not offered: neither GL 1.2 nor GL_EXT_separate_specular_color");
    return 0;
}

/* ------------------------------------------------------------ the model */

static void set4(double *d, double a, double b, double c, double w)
{
    d[0] = a;
    d[1] = b;
    d[2] = c;
    d[3] = w;
}

/* c_pri and c_sec of eye point p with normal n and vertex colour col
 * under s (2.13.1): GL_SINGLE_COLOR the lit colour and 0; else the lit
 * colour without the specular material, and the specular term alone
 * (alpha 0). A colour material tracking the specular colour feeds c_sec
 * only, any other c_pri only */
static void m_two(const struct mlit *s, int sep, const double *p, const double *n, const double *col, double *pri,
                  double *sec)
{
    struct mlit a = *s, b = *s;
    int k, i;
    set4(sec, 0, 0, 0, 0);
    if (!sep) {
        gls_m_lit(s, p, n, col, pri);
        return;
    }
    for (k = 0; k < 3; k++) a.mspc[k] = 0;
    if (a.cm && a.cm_mode == GL_SPECULAR) a.cm = 0;
    gls_m_lit(&a, p, n, col, pri);
    for (k = 0; k < 3; k++) {
        b.mamb[k] = b.mdif[k] = b.memi[k] = b.lm_amb[k] = 0;
        for (i = 0; i < 8; i++) b.l[i].amb[k] = b.l[i].dif[k] = 0;
    }
    if (b.cm && b.cm_mode != GL_SPECULAR) b.cm = 0;
    gls_m_lit(&b, p, n, col, sec);
    sec[3] = 0;
}

/* the back face's colours: the back material, the normal reversed (2.13.1) */
struct mback {
    double amb[4], dif[4], spc[4], emi[4];
    int shin;
};

static void m_two_back(const struct mlit *s, const struct mback *bm, int sep, const double *p, const double *n,
                       const double *col, double *pri, double *sec)
{
    struct mlit m = *s;
    double nb[3];
    int k;
    for (k = 0; k < 4; k++) {
        m.mamb[k] = bm->amb[k];
        m.mdif[k] = bm->dif[k];
        m.mspc[k] = bm->spc[k];
        m.memi[k] = bm->emi[k];
    }
    m.shin = bm->shin;
    for (k = 0; k < 3; k++) nb[k] = -n[k];
    m_two(&m, sep, p, nb, col, pri, sec);
}

/* the fragment: the texture environment on c_pri, the colour sum (3.9),
 * fog with factor f to colour fc (3.10; fc NULL: no fog) */
static void m_frag(const double *pri, const double *sec, const double *tx, int base, double f, const double *fc,
                   double *o)
{
    int k;
    if (tx) gls_m_env(GL_MODULATE, base, pri, tx, pri, o);
    else for (k = 0; k < 4; k++) o[k] = pri[k];
    for (k = 0; k < 3; k++) {
        o[k] += sec[k];
        if (o[k] > 1) o[k] = 1;
        if (fc) o[k] = f * o[k] + (1 - f) * fc[k];
    }
}

/* cell k of 4 x 3: its lower left window pixel */
static void cell_at(int k, int *x0, int *y0)
{
    *x0 = 2 + 15 * (k % 4);
    *y0 = 2 + 15 * (k / 4);
}

/* the cell's quad under gls_lit_ortho (eye x, y from the middle) at eye z,
 * one normal, texture coordinates 0..1, counter-clockwise or clockwise in
 * the window */
static void draw_cell(struct gls *e, int k, double z, const double *n, int cw)
{
    const struct gls_gl *g = &e->gl;
    static const int ccw[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    static const int cwo[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
    int x0, y0, q;
    cell_at(k, &x0, &y0);
    g->Normal3f((GLfloat)n[0], (GLfloat)n[1], (GLfloat)n[2]);
    g->Begin(GL_QUADS);
    for (q = 0; q < 4; q++) {
        const int *c = cw ? cwo[q] : ccw[q];
        g->TexCoord2f((GLfloat)c[0], (GLfloat)c[1]);
        g->Vertex3f((GLfloat)(x0 + c[0] * CELL - e->w * 0.5), (GLfloat)(y0 + c[1] * CELL - e->h * 0.5), (GLfloat)z);
    }
    g->End();
}

/* the cell's pixels: each centre's texel (t NULL: untextured), then m_frag */
static void m_cell(struct gls *e, const struct mt *t, int k, const double *pri, const double *sec, double f,
                   const double *fc)
{
    int x0, y0, x, y;
    cell_at(k, &x0, &y0);
    for (y = y0; y < y0 + CELL; y++)
        for (x = x0; x < x0 + CELL; x++) {
            double tx[4], o[4];
            if (t) gls_mt_sample(e, t, (x + 0.5 - x0) / CELL, (y + 0.5 - y0) / CELL, -1.5, tx);
            m_frag(pri, sec, t ? tx : NULL, t ? t->base : MB_RGBA, f, fc, o);
            gls_m_set(e, x, y, o, 2);
        }
}

/* the cells' texture: tex/'s pattern (bytes 0 .. 255, black and white
 * among them), nearest, bound to unit 0 with GL_MODULATE */
static struct mt tex;
static GLuint tex_name;

static void tex_on(struct gls *e, int seed)
{
    const struct gls_gl *g = &e->gl;
    gls_mt_init(&tex, TEXN, TEXN, MB_RGB);
    gls_mt_pattern(&tex, TEXN, TEXN, seed);
    tex.minf = tex.magf = GL_NEAREST;
    g->GenTextures(1, &tex_name);
    g->BindTexture(GL_TEXTURE_2D, tex_name);
    gls_tex_upload(e, &tex, 0, GL_RGB, GL_RGB);
    gls_tex_params(e, &tex);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
}

static void tex_off(struct gls *e)
{
    e->gl.Disable(GL_TEXTURE_2D);
    e->gl.BindTexture(GL_TEXTURE_2D, 0);
    e->gl.DeleteTextures(1, &tex_name);
}

/* twelve normals towards the viewer, from straight on to grazing, one of
 * them the half vector of light 0 (the brightest highlight) */
static const double nrm12[12][3] = {
    { 0, 0, 1 }, { 0.1, 0.15, 0.983 }, { 0.2, 0.3, 0.933 }, { -0.3, 0.1, 0.949 }, { 0.5, 0, 0.866 }, { 0, -0.5, 0.866 },
    { 0.36, 0.48, 0.8 }, { -0.6, -0.3, 0.742 }, { 0.8, 0.2, 0.566 }, { 0.15, 0.7, 0.698 }, { -0.2, 0.9, 0.387 },
    { 0.05, 0.08, 0.995 },
};

static void unit(double *v)
{
    double l = v[0] * v[0] + v[1] * v[1] + v[2] * v[2], r = 1, x;
    int i;
    if (l <= 0) return;
    for (i = 0, x = l; i < 40; i++) x = 0.5 * (x + l / x);   /* sqrt, no libm */
    r = 1 / x;
    v[0] *= r;
    v[1] *= r;
    v[2] *= r;
}

/* a directional light from the viewer's side with a white specular
 * colour, a material that tells the terms apart */
static void spec_light(struct mlit *s)
{
    gls_mlit_init(s);
    s->l[0].on = 1;
    set4(s->l[0].pos, 0.2, 0.3, 1.0, 0.0);
    set4(s->l[0].dif, 0.6, 0.5, 0.4, 1);
    set4(s->l[0].amb, 0.1, 0.1, 0.1, 1);
    set4(s->l[0].spc, 1.0, 1.0, 1.0, 1);
    set4(s->mdif, 0.7, 0.7, 0.7, 1);
    set4(s->mamb, 0.3, 0.2, 0.2, 1);
    set4(s->mspc, 0.9, 0.8, 0.7, 1);
    set4(s->memi, 0.0, 0.05, 0.0, 1);
    s->shin = 4;
}

static void colour_control(struct gls *e, int sep)
{
    e->gl.LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, sep ? GL_SEPARATE_SPECULAR_COLOR : GL_SINGLE_COLOR);
}

/* the twelve textured, lit cells under colour control `sep` (-1: left at
 * its initial value, GL_SINGLE_COLOR); the normal of cell 11 the half
 * vector, so its highlight saturates */
static void lit_cells(struct gls *e, struct mlit *s, int sep, int seed)
{
    double n[12][3], h[3], p[3] = { 0, 0, -20 }, c1[4] = { 1, 1, 1, 1 };
    int k;
    for (k = 0; k < 12; k++) {
        memcpy(n[k], nrm12[k], sizeof n[k]);
        unit(n[k]);
    }
    memcpy(h, s->l[0].pos, sizeof h);
    unit(h);
    h[2] += 1;
    unit(h);
    memcpy(n[11], h, sizeof h);
    gls_lit_ortho(e);
    gls_clear_to(e, 0, 0, 0, 255);
    tex_on(e, seed);
    gls_mlit_apply(e, s);
    if (sep >= 0) colour_control(e, sep);
    for (k = 0; k < 12; k++) {
        double pri[4], sec[4];
        draw_cell(e, k, -20.0, n[k], 0);
        m_two(s, sep > 0, p, n[k], c1, pri, sec);
        m_cell(e, &tex, k, pri, sec, 1, NULL);
    }
    gls_lit_off(e);
    tex_off(e);
}

/* ------------------------------------------------------------ the scenes */

/* GL_SEPARATE_SPECULAR_COLOR on a lit, textured surface: the texture
 * modulates the primary colour alone and the highlight is added after it
 * (2.13.1, 3.9), bright on dark texels too */
static void s_separate(struct gls *e)
{
    struct mlit s;
    if (!offered(e)) return;
    spec_light(&s);
    lit_cells(e, &s, 1, 3);
    gls_check(e, "the highlight added after the texture: twelve normals, a texture with black and white texels");
    colour_control(e, 0);
}

/* GL_SINGLE_COLOR: the specular term in the one colour, modulated by the
 * texture: at first (the initial value) and set again; and without
 * lighting no secondary colour under GL_SEPARATE_SPECULAR_COLOR (the
 * current colour, 2.13.1) */
static void s_single(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte cur[4] = { 160, 96, 224, 255 };
    struct mlit s;
    double pri[4], sec[4];
    int k;
    if (!offered(e)) return;
    spec_light(&s);
    lit_cells(e, &s, -1, 5);
    gls_check(e, "GL_SINGLE_COLOR at first: the highlight modulated by the texture");
    colour_control(e, 1);
    colour_control(e, 0);
    lit_cells(e, &s, 0, 5);
    gls_check(e, "GL_SINGLE_COLOR set again");
    /* no lighting: the current colour, no secondary colour */
    colour_control(e, 1);
    gls_lit_ortho(e);
    gls_clear_to(e, 0, 0, 0, 255);
    tex_on(e, 7);
    g->Color4ub(cur[0], cur[1], cur[2], cur[3]);
    for (k = 0; k < 4; k++) pri[k] = cur[k] / 255.0;
    set4(sec, 0, 0, 0, 0);
    for (k = 0; k < 12; k++) {
        draw_cell(e, k, -20.0, nrm12[0], 0);
        m_cell(e, &tex, k, pri, sec, 1, NULL);
    }
    tex_off(e);
    g->Color4ub(255, 255, 255, 255);
    colour_control(e, 0);
    gls_check(e, "GL_SEPARATE_SPECULAR_COLOR without lighting: no secondary colour");
}

/* GL_LIGHT_MODEL_TWO_SIDE: a back-facing cell has the back material's
 * colours along the reversed normal, its own secondary colour too; a
 * second light from behind the surface lights the back faces. Then the
 * front material without a specular colour: the back face's term alone
 * (the colour sum for the back colours only); then GL_SINGLE_COLOR */
static void s_two_side(struct gls *e)
{
    static const double nrm[12][3] = { { 0, 0, 1 }, { 0.3, 0.2, 0.932 }, { 0, 0.6, -0.8 }, { -0.6, 0, 0.8 },
                                       { 0, -0.6, -0.8 }, { 0.48, 0.6, 0.64 }, { 0.2, 0.1, -0.975 }, { 0, 0, -1 },
                                       { 0.36, 0.48, -0.8 }, { -0.36, -0.48, 0.8 }, { -0.1, 0.25, -0.963 },
                                       { 0, 0.28, 0.96 } };
    const struct gls_gl *g = &e->gl;
    struct mlit s;
    struct mback bm;
    int pass, k;
    if (!offered(e)) return;
    for (pass = 0; pass < 3; pass++) {
        double p[3] = { 0, 0, -20 }, c1[4] = { 1, 1, 1, 1 };
        int sep = pass < 2;
        GLfloat v[4];
        spec_light(&s);
        s.l[3].on = 1;
        set4(s.l[3].pos, -0.3, 0.1, -1.0, 0.0);
        set4(s.l[3].dif, 0.3, 0.5, 0.6, 1);
        set4(s.l[3].spc, 0.6, 0.7, 1.0, 1);
        if (pass == 1) set4(s.mspc, 0, 0, 0, 1);
        set4(bm.amb, 0.5, 0.1, 0.3, 1);
        set4(bm.dif, 0.8, 0.3, 0.4, 0.5);
        set4(bm.spc, 0.5, 0.8, 0.9, 1);
        set4(bm.emi, 0.05, 0, 0, 1);
        bm.shin = 3;
        gls_lit_ortho(e);
        gls_clear_to(e, 0, 0, 0, 255);
        tex_on(e, 9 + pass);
        gls_mlit_apply(e, &s);
        for (k = 0; k < 4; k++) v[k] = (GLfloat)bm.amb[k];
        g->Materialfv(GL_BACK, GL_AMBIENT, v);
        for (k = 0; k < 4; k++) v[k] = (GLfloat)bm.dif[k];
        g->Materialfv(GL_BACK, GL_DIFFUSE, v);
        for (k = 0; k < 4; k++) v[k] = (GLfloat)bm.spc[k];
        g->Materialfv(GL_BACK, GL_SPECULAR, v);
        for (k = 0; k < 4; k++) v[k] = (GLfloat)bm.emi[k];
        g->Materialfv(GL_BACK, GL_EMISSION, v);
        g->Materialf(GL_BACK, GL_SHININESS, (GLfloat)bm.shin);
        g->LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 1);
        colour_control(e, sep);
        for (k = 0; k < 12; k++) {
            int cw = (k + k / 4) & 1;
            double n[3], pri[4], sec[4];
            memcpy(n, nrm[k], sizeof n);
            unit(n);
            draw_cell(e, k, -20.0, n, cw);
            if (cw) m_two_back(&s, &bm, sep, p, n, c1, pri, sec);
            else m_two(&s, sep, p, n, c1, pri, sec);
            m_cell(e, &tex, k, pri, sec, 1, NULL);
        }
        g->LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 0);
        colour_control(e, 0);
        gls_lit_off(e);
        tex_off(e);
        gls_check(e, pass == 0 ? "two-sided: each face its own secondary colour"
                     : pass == 1 ? "two-sided: a specular term on the back face alone"
                                 : "two-sided under GL_SINGLE_COLOR");
    }
}

/* fog after the colour sum (3.9, 3.10): the cells at depths from 10 to
 * 76, linear fog from 0 to 100 towards a blue: the highlight is fogged
 * with the rest. First with sums below 1 (the order alone), then every
 * cell the brightest highlight: the sum clamped to 1 before fog */
static void s_fog(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat fogc[4] = { 0.1f, 0.2f, 0.7f, 1.0f };
    double fc[4], p[3] = { 0, 0, -20 }, c1[4] = { 1, 1, 1, 1 }, h[3];
    struct mlit s;
    int k, pass;
    if (!offered(e)) return;
    for (k = 0; k < 4; k++) fc[k] = fogc[k];
    for (pass = 0; pass < 2; pass++) {
        spec_light(&s);
        if (!pass) {                    /* t c_pri + c_sec below 1 everywhere */
            set4(s.l[0].dif, 0.4, 0.35, 0.3, 1);
            set4(s.mspc, 0.5, 0.45, 0.4, 1);
        }
        memcpy(h, s.l[0].pos, sizeof h);
        unit(h);
        h[2] += 1;
        unit(h);
        gls_lit_ortho(e);
        gls_clear_to(e, 0, 0, 0, 255);
        tex_on(e, 11);
        gls_mlit_apply(e, &s);
        colour_control(e, 1);
        g->Fogi(GL_FOG_MODE, GL_LINEAR);
        g->Fogf(GL_FOG_START, 0.0f);
        g->Fogf(GL_FOG_END, 100.0f);
        g->Fogfv(GL_FOG_COLOR, fogc);
        g->Enable(GL_FOG);
        for (k = 0; k < 12; k++) {
            double n[3], pri[4], sec[4], z = -10.0 - 6.0 * k, f = (100.0 + z) / 100.0;
            if (pass) memcpy(n, h, sizeof n);       /* every cell the brightest highlight */
            else memcpy(n, nrm12[k], sizeof n);
            unit(n);
            draw_cell(e, k, z, n, 0);
            m_two(&s, 1, p, n, c1, pri, sec);
            m_cell(e, &tex, k, pri, sec, f, fc);
        }
        g->Disable(GL_FOG);
        colour_control(e, 0);
        gls_lit_off(e);
        tex_off(e);
        gls_check(e, pass ? "fog after the colour sum: the highlight at every depth, the sum clamped first"
                          : "fog after the colour sum");
    }
}

/* GL_FLAT (2.13.7): a primitive's colours, both of them, are the
 * provoking vertex's. Triangles whose vertices have their own normals
 * under a 1 x 1 texture (the same texel everywhere): the fragment is
 * t c_pri + c_sec of the last vertex of each triangle; GL_SMOOTH beside
 * it interpolates both (the sums kept below 1, so the sum of the
 * interpolated colours is the interpolated sum) */
static void s_flat(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte texel[4] = { 128, 64, 192, 255 };
    static const double nv[6][3] = { { 0.2, 0.3, 0.933 }, { -0.5, 0.2, 0.843 }, { 0.6, -0.4, 0.693 },
                                     { 0.1, 0.8, 0.592 }, { 0.25, 0.35, 0.902 }, { -0.2, -0.7, 0.686 } };
    struct mlit s;
    double t[4];
    int pass, k;
    if (!offered(e)) return;
    for (k = 0; k < 4; k++) t[k] = texel[k] / 255.0;
    for (pass = 0; pass < 3; pass++) {
        int flat = pass != 1, sep = pass < 2;
        double p[3] = { 0, 0, -20 }, c1[4] = { 1, 1, 1, 1 };
        spec_light(&s);
        set4(s.l[0].dif, 0.4, 0.35, 0.3, 1);
        set4(s.l[0].spc, 0.25, 0.2, 0.15, 1);
        set4(s.mamb, 0.1, 0.1, 0.1, 1);
        set4(s.mspc, 0.9, 0.8, 1.0, 1);
        s.shin = 2;
        gls_lit_ortho(e);
        gls_clear_to(e, 0, 0, 0, 255);
        g->GenTextures(1, &tex_name);
        g->BindTexture(GL_TEXTURE_2D, tex_name);
        g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel);
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        g->Enable(GL_TEXTURE_2D);
        gls_mlit_apply(e, &s);
        colour_control(e, sep);
        g->ShadeModel(flat ? GL_FLAT : GL_SMOOTH);
        /* four triangles, each over a quarter of the drawable */
        g->Begin(GL_TRIANGLES);
        for (k = 0; k < 4; k++) {
            struct mv m[3];
            double fcol[4];
            int q, i;
            for (q = 0; q < 3; q++) {
                static const double corner[3][2] = { { 0.1, 0.1 }, { 0.9, 0.15 }, { 0.45, 0.9 } };
                double n[3], pri[4], sec[4], wx, wy;
                const double *src = nv[(k + q) % 6];
                wx = ((k % 2) + corner[q][0]) * e->w * 0.5;
                wy = ((k / 2) + corner[q][1]) * e->h * 0.5;
                memcpy(n, src, sizeof n);
                unit(n);
                g->Normal3f((GLfloat)n[0], (GLfloat)n[1], (GLfloat)n[2]);
                g->Vertex3f((GLfloat)(wx - e->w * 0.5), (GLfloat)(wy - e->h * 0.5), -20.0f);
                m_two(&s, sep, p, n, c1, pri, sec);
                m[q] = gls_wv(wx, wy, NULL);
                m_frag(pri, sec, t, MB_RGB, 1, NULL, m[q].c);
                if (q == 2) for (i = 0; i < 4; i++) fcol[i] = m[q].c[i];
            }
            gls_m_tri(e, &m[0], &m[1], &m[2], flat ? fcol : NULL);
        }
        g->End();
        g->ShadeModel(GL_SMOOTH);
        colour_control(e, 0);
        gls_lit_off(e);
        tex_off(e);
        gls_check(e, pass == 0 ? "GL_FLAT: the provoking vertex's primary and secondary colours"
                     : pass == 1 ? "GL_SMOOTH: both colours interpolated" : "GL_FLAT under GL_SINGLE_COLOR");
    }
}

/* GL_COLOR_MATERIAL (2.13.3) with the colour control: tracking the
 * specular colour, the vertex colour makes the secondary colour; tracking
 * ambient and diffuse or the emission, the primary one, the material's
 * specular colour the secondary one */
static void s_color_material(struct gls *e)
{
    static const GLenum modes[3] = { GL_SPECULAR, GL_AMBIENT_AND_DIFFUSE, GL_EMISSION };
    const struct gls_gl *g = &e->gl;
    struct mlit s;
    int pass, k;
    if (!offered(e)) return;
    for (pass = 0; pass < 3; pass++) {
        double p[3] = { 0, 0, -20 };
        spec_light(&s);
        s.cm = 1;
        s.cm_mode = modes[pass];
        gls_lit_ortho(e);
        gls_clear_to(e, 0, 0, 0, 255);
        tex_on(e, 13 + pass);
        gls_mlit_apply(e, &s);
        colour_control(e, 1);
        for (k = 0; k < 12; k++) {
            double c[4], n[3], pri[4], sec[4];
            GLubyte b[4];
            gls_colour_of(1 + k % 6, c, b);
            if (pass == 2) {            /* an emission not to saturate everything */
                int i;
                for (i = 0; i < 3; i++) b[i] = (GLubyte)(b[i] / 4);
                for (i = 0; i < 3; i++) c[i] = b[i] / 255.0;
            }
            gls_col(e, b);
            memcpy(n, nrm12[k], sizeof n);
            unit(n);
            draw_cell(e, k, -20.0, n, 0);
            m_two(&s, 1, p, n, c, pri, sec);
            m_cell(e, &tex, k, pri, sec, 1, NULL);
        }
        g->Disable(GL_COLOR_MATERIAL);
        g->Color4ub(255, 255, 255, 255);
        colour_control(e, 0);
        gls_lit_off(e);
        tex_off(e);
        gls_check(e, pass == 0 ? "colour material GL_SPECULAR: the vertex colour in the secondary colour"
                     : pass == 1 ? "colour material GL_AMBIENT_AND_DIFFUSE" : "colour material GL_EMISSION");
    }
}

static int near1(double a, double b)
{
    return a > b - 0.002 && a < b + 0.002;
}

static int near4(const GLfloat *c, double r, double g, double b, double a)
{
    return near1(c[0], r) && near1(c[1], g) && near1(c[2], b) && near1(c[3], a);
}

/* the state (1.2.1 table 6.11): GL_SINGLE_COLOR at first, the four
 * forms, glGet in each type, other values GL_INVALID_ENUM, nothing inside
 * glBegin, GL_LIGHTING_BIT, a list; the raster position's colour and
 * feedback's are the primary colour (2.12, 5.3) */
static void s_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat zero[4] = { 0, 0, 0, 1 }, dif[4] = { 0.25f, 0.25f, 0, 0.5f };
    static const GLfloat spc[4] = { 0.5f, 0.25f, 0.125f, 1 };
    GLint iv[1];
    GLfloat f[4];
    GLboolean b[1];
    GLdouble d[1];
    GLuint list;
    int pass;
    if (!offered(e)) return;
    gls_expect_error(e, GL_NO_ERROR, "before");
    iv[0] = 99;
    g->GetIntegerv(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
    gls_say(e, iv[0] == GL_SINGLE_COLOR, "initial", "0x%x", (unsigned)iv[0]);
    gls_expect_error(e, GL_NO_ERROR, "glGetIntegerv");
    g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
    g->GetIntegerv(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
    gls_say(e, iv[0] == GL_SEPARATE_SPECULAR_COLOR, "glLightModeli", "0x%x", (unsigned)iv[0]);
    g->LightModelf(GL_LIGHT_MODEL_COLOR_CONTROL, (GLfloat)GL_SINGLE_COLOR);
    g->GetIntegerv(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
    gls_say(e, iv[0] == GL_SINGLE_COLOR, "glLightModelf", "0x%x", (unsigned)iv[0]);
    f[0] = (GLfloat)GL_SEPARATE_SPECULAR_COLOR;
    f[1] = f[2] = f[3] = 0;
    g->LightModelfv(GL_LIGHT_MODEL_COLOR_CONTROL, f);
    g->GetIntegerv(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
    gls_say(e, iv[0] == GL_SEPARATE_SPECULAR_COLOR, "glLightModelfv", "0x%x", (unsigned)iv[0]);
    g->GetFloatv(GL_LIGHT_MODEL_COLOR_CONTROL, f);
    g->GetDoublev(GL_LIGHT_MODEL_COLOR_CONTROL, d);
    b[0] = GL_FALSE;
    g->GetBooleanv(GL_LIGHT_MODEL_COLOR_CONTROL, b);
    gls_say(e, f[0] == (GLfloat)GL_SEPARATE_SPECULAR_COLOR && d[0] == (GLdouble)GL_SEPARATE_SPECULAR_COLOR &&
            b[0] == GL_TRUE, "glGetFloatv, glGetDoublev, glGetBooleanv", "%d %d %d", (int)f[0], (int)d[0], (int)b[0]);
    iv[0] = GL_SINGLE_COLOR;
    g->LightModeliv(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
    iv[0] = 99;
    g->GetIntegerv(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
    gls_say(e, iv[0] == GL_SINGLE_COLOR, "glLightModeliv", "0x%x", (unsigned)iv[0]);
    gls_expect_error(e, GL_NO_ERROR, "the four forms");
    /* other values: GL_INVALID_ENUM, the state kept */
    g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, 0);
    gls_expect_error(e, GL_INVALID_ENUM, "the value 0");
    g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SPECULAR);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_SPECULAR");
    g->Begin(GL_POINTS);
    g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "inside glBegin");
    g->GetIntegerv(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
    gls_say(e, iv[0] == GL_SINGLE_COLOR, "kept after the errors", "0x%x", (unsigned)iv[0]);
    /* GL_LIGHTING_BIT */
    g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
    g->PushAttrib(GL_LIGHTING_BIT);
    g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    g->PopAttrib();
    g->GetIntegerv(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
    gls_say(e, iv[0] == GL_SEPARATE_SPECULAR_COLOR, "GL_LIGHTING_BIT", "0x%x", (unsigned)iv[0]);
    /* a list */
    list = g->GenLists(1);
    g->NewList(list, GL_COMPILE);
    g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    g->EndList();
    g->GetIntegerv(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
    gls_say(e, iv[0] == GL_SEPARATE_SPECULAR_COLOR, "compiled, not executed", "0x%x", (unsigned)iv[0]);
    g->CallList(list);
    g->GetIntegerv(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
    gls_say(e, iv[0] == GL_SINGLE_COLOR, "glCallList", "0x%x", (unsigned)iv[0]);
    g->DeleteLists(list, 1);
    gls_expect_error(e, GL_NO_ERROR, "attributes and lists");
    /* the raster colour and feedback's colours: the primary colour; a
     * directional light along the normal, shininess 0: the specular term
     * is the specular material */
    g->LightModelfv(GL_LIGHT_MODEL_AMBIENT, zero);
    g->Materialfv(GL_FRONT_AND_BACK, GL_AMBIENT, zero);
    g->Materialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, dif);
    g->Materialfv(GL_FRONT_AND_BACK, GL_SPECULAR, spc);
    g->Normal3f(0, 0, 1);
    g->Enable(GL_LIGHT0);
    g->Enable(GL_LIGHTING);
    for (pass = 0; pass < 2; pass++) {
        static GLfloat fb[64];
        double r = pass ? 0.25 : 0.75, gg = pass ? 0.25 : 0.5, bb = pass ? 0.0 : 0.125;
        GLint n;
        int i, ok;
        colour_control(e, pass);
        g->RasterPos2f(10.0f, 10.0f);
        g->GetFloatv(GL_CURRENT_RASTER_COLOR, f);
        gls_say(e, near4(f, r, gg, bb, 0.5),
                pass ? "the raster colour, separate: the primary colour" : "the raster colour, single",
                "%d %d %d (1/1000)", (int)(f[0] * 1000), (int)(f[1] * 1000), (int)(f[2] * 1000));
        for (i = 0; i < 64; i++) fb[i] = -777.0f;
        g->FeedbackBuffer(64, GL_3D_COLOR, fb);
        g->RenderMode(GL_FEEDBACK);
        g->Begin(GL_TRIANGLES);
        g->Vertex2f(10.0f, 10.0f);
        g->Vertex2f(30.0f, 10.0f);
        g->Vertex2f(20.0f, 30.0f);
        g->End();
        n = g->RenderMode(GL_RENDER);
        ok = n == 23 && fb[0] == (GLfloat)GL_POLYGON_TOKEN && fb[1] == 3.0f;
        for (i = 0; ok && i < 3; i++) ok = near4(fb + 2 + 7 * i + 3, r, gg, bb, 0.5);
        gls_say(e, ok, pass ? "feedback, separate: the primary colours" : "feedback, single", "%d values", (int)n);
    }
    g->Disable(GL_LIGHTING);
    g->Disable(GL_LIGHT0);
    g->Materialfv(GL_FRONT_AND_BACK, GL_SPECULAR, zero);
    colour_control(e, 0);
    gls_expect_error(e, GL_NO_ERROR, "the raster position and feedback");
}

const struct gls_scene gls_scenes_spec[] = {
    { "spec", "separate", s_separate },
    { "spec", "single", s_single },
    { "spec", "two-side", s_two_side },
    { "spec", "fog", s_fog },
    { "spec", "flat", s_flat },
    { "spec", "color-material", s_color_material },
    { "spec", "state", s_state },
    { NULL, NULL, NULL },
};

/* before every scene: the colour control back to GL_SINGLE_COLOR (an
 * error where it is not offered, cleared after the reset) */
void gls_reset_spec(struct gls *e)
{
    e->gl.LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
}
