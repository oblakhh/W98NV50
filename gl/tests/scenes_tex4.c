/* SPDX-License-Identifier: MIT */
/*
 * scenes_tex4.c - the scenes of four texture units (docs/history/plans/gl14-plan.md
 * WP9, the owner's decision of 2026-11-25; GL 1.4 2.7, 2.8, 2.10.2,
 * 2.10.4, 2.12, 3.8.10, 3.8.13, 5.3, 6.1.14): `tex4`. caps.c's pending
 * row of GL_MAX_TEXTURE_UNITS 4 names tex4/units. Written against the GL
 * API and judged against GL's rules (scenes_int.h). A scene that draws
 * on units 2 and 3 runs while GL_MAX_TEXTURE_UNITS is 4 or more (gl-gpu
 * under GL_OPT_EXT_TEST, gltest once the row is reported, gl-ref);
 * with fewer (the reported row's 2 before V14, gl-gpu's GlTexUnits 2
 * configuration) it says "not offered" and checks nothing; tex4/units
 * judges the refusals at whatever the count is. Each unit has a 2 x 2
 * texture under GL_NEAREST over quads of 8 x 8 pixels, unit u's
 * coordinates running its own way (s mirrored for odd units, t for units
 * 2 and 3), so every unit shows in every quarter of a quad.
 *
 * - tex4/units: GL_MAX_TEXTURE_UNITS, glActiveTexture and
 *   glClientActiveTexture of each unit read back, GL_TEXTURE0 + the count
 *   refused by both.
 * - tex4/env: GL 1.1's environments and GL_ADD on three and on four units
 *   (3.8.10 four times), every unit's own texture and environment colour,
 *   a unit that is off between the others passing the colour on, two sets
 *   of base formats.
 * - tex4/combine: GL_COMBINE on units 2 and 3 (sources TEXTURE, CONSTANT,
 *   PRIMARY_COLOR, PREVIOUS through every operand, the functions, the
 *   scales); with the crossbar given (3.8.13, GL 1.4 or
 *   GL_ARB_texture_env_crossbar) GL_TEXTURE0 .. GL_TEXTURE3 as sources on
 *   units 0 and 3, a unit that samples only for another one.
 * - tex4/texgen: OBJECT_LINEAR on units 0 and 2, EYE_LINEAR on units 1 and
 *   3 under a translated modelview (2.10.4), a generated q of 2 on unit 3.
 * - tex4/texmat: each unit's texture matrix (a mirror, a swap of s and t,
 *   a projective one), unit 2's stack pushed and popped (2.10.2).
 * - tex4/arrays: a coordinate array a unit (glClientActiveTexture) of 2,
 *   3 and 4 components (q 2 on unit 3), glDrawArrays, glDrawElements,
 *   glArrayElement, the locked arrays, glInterleavedArrays on unit 3, an
 *   array that is off giving the current coordinates (2.8).
 * - tex4/immediate: four units with lighting (the wide layout's normal),
 *   a q of 2 on unit 1 from the third vertex on, the units' numbers as
 *   glMultiTexCoord targets (as unit 0 and 1's, imm.c), glRect with
 *   units 2 and 3's current coordinates, GL 1.4's secondary colour and
 *   fog coordinate beside four units (while 1.4 is given).
 * - tex4/targets: a 1D texture on unit 2, a cube map on unit 3, a 3D
 *   texture on unit 2 beside a cube map on unit 1.
 * - tex4/attrib: GL_TEXTURE_BIT, GL_ENABLE_BIT and GL_CURRENT_BIT over
 *   units 2 and 3 (6.1.14: every unit's), the active unit, and
 *   GL_CLIENT_VERTEX_ARRAY_BIT with unit 3's array and the client unit.
 * - tex4/list: a list that binds, sets and draws on units 2 and 3, called
 *   twice; glArrayElement of unit 3's array compiled with its values.
 * - tex4/state: each unit's binding, environment, current and raster
 *   coordinates, generation, matrix and depth, enables, array state.
 * - tex4/feedback: only unit 0's coordinates come back (5.3).
 *
 * No C runtime (gltest links none): the loops are the scene's own.
 */
#include "scenes_int.h"
#include <string.h>                     /* memcpy, memset: hal32/crt.c in gltest */

#define NU 4                            /* the units the scenes draw on */

static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

static int units_of(struct gls *e)
{
    GLint n = 0;
    e->gl.GetIntegerv(GL_MAX_TEXTURE_UNITS, &n);
    err(e);
    return n;
}

static int entries(struct gls *e)
{
    return e->gl.ActiveTexture && e->gl.ClientActiveTexture && e->gl.MultiTexCoord2f && e->gl.MultiTexCoord3f &&
           e->gl.MultiTexCoord4f;
}

/* may the scene draw on `want` units: the GL 1.3 entries and that many units */
static int given(struct gls *e, int want)
{
    int n;
    if (!entries(e)) {
        gls_note(e, "the GL 1.3 multitexture entries are not given: not offered");
        return 0;
    }
    n = units_of(e);
    if (n < want) {
        gls_note(e, "GL_MAX_TEXTURE_UNITS %d: %d units not offered", n, want);
        return 0;
    }
    return 1;
}

static void act(struct gls *e, int u) { e->gl.ActiveTexture(GL_TEXTURE0 + (GLenum)u); }
static void cact(struct gls *e, int u) { e->gl.ClientActiveTexture(GL_TEXTURE0 + (GLenum)u); }

static double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* ------------------------------------------------------------ textures and the model */

static struct mt tx[NU];                /* unit u's texture */
static const double fragc[4] = { 224 / 255.0, 192 / 255.0, 160 / 255.0, 224 / 255.0 };
static const double envc[NU][4] = { { 1, 0.25, 0.5, 0.5 }, { 0.125, 0.75, 1, 0.25 }, { 0.5, 1, 0.25, 0.75 },
                                    { 0.75, 0.5, 0, 1 } };
static const unsigned char tbytes[NU][4][4] = {
    { { 255, 64, 32, 255 }, { 32, 224, 96, 128 }, { 128, 128, 255, 192 }, { 224, 224, 32, 64 } },
    { { 64, 255, 160, 224 }, { 255, 128, 0, 96 }, { 0, 96, 224, 255 }, { 160, 32, 128, 160 } },
    { { 192, 0, 255, 128 }, { 96, 255, 64, 255 }, { 255, 192, 128, 32 }, { 32, 64, 96, 224 } },
    { { 128, 224, 192, 96 }, { 224, 32, 64, 192 }, { 64, 160, 255, 128 }, { 255, 255, 128, 255 } },
};

/* what a texture of base `base` keeps of an RGBA texel (table 3.15) */
static void keep(int base, unsigned char *px)
{
    if (base == MB_A) px[0] = px[1] = px[2] = 0;
    if (base == MB_L || base == MB_I) { px[1] = px[2] = 0; px[3] = base == MB_I ? px[0] : 255; }
    if (base == MB_LA) px[1] = px[2] = 0;
    if (base == MB_RGB) px[3] = 255;
}

static GLint internal_of(int base)
{
    switch (base) {
    case MB_A: return GL_ALPHA;
    case MB_L: return GL_LUMINANCE;
    case MB_LA: return GL_LUMINANCE_ALPHA;
    case MB_I: return GL_INTENSITY;
    case MB_RGB: return GL_RGB;
    }
    return GL_RGBA;
}

/* unit u's 2 x 2 texture of base `base` under `name`, bound on unit u (the active unit after) */
static void tex_make(struct gls *e, int u, GLuint name, int base)
{
    int j, k;
    gls_mt_init(&tx[u], 2, 2, base);
    tx[u].minf = tx[u].magf = GL_NEAREST;
    for (j = 0; j < 4; j++) {
        for (k = 0; k < 4; k++) tx[u].tx[0][j * 4 + k] = tbytes[u][j][k];
        keep(base, &tx[u].tx[0][j * 4]);
    }
    act(e, u);
    e->gl.BindTexture(GL_TEXTURE_2D, name);
    gls_tex_params(e, &tx[u]);
    gls_tex_upload(e, &tx[u], 0, internal_of(base), GL_RGBA);
}

static void env_colours(struct gls *e, int n)
{
    int u, k;
    for (u = 0; u < n; u++) {
        GLfloat c[4];
        for (k = 0; k < 4; k++) c[k] = (GLfloat)envc[u][k];
        act(e, u);
        e->gl.TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, c);
    }
    act(e, 0);
}

static void frag(struct gls *e)
{
    e->gl.Color4f((GLfloat)fragc[0], (GLfloat)fragc[1], (GLfloat)fragc[2], (GLfloat)fragc[3]);
}

/* unit u's (s, t) at fraction (fx, fy) of a quad: s mirrored on odd units, t on units 2 and 3 */
static void unit_st(int u, double fx, double fy, double *s, double *t)
{
    *s = (u & 1) ? 1 - fx : fx;
    *t = (u & 2) ? 1 - fy : fy;
}

/* GL_EXT_texture_env_add's GL_ADD (as scenes.c's envadd) */
static void m_add(int base, const double *f, const double *t, double *o)
{
    int k;
    for (k = 0; k < 4; k++) o[k] = f[k];
    if (base != MB_A)
        for (k = 0; k < 3; k++) o[k] = f[k] + t[base == MB_RGB || base == MB_RGBA ? k : 0];
    if (base == MB_I) o[3] = f[3] + t[0];
    else if (base == MB_A || base == MB_LA || base == MB_RGBA) o[3] = f[3] * t[3];
    for (k = 0; k < 4; k++) o[k] = clamp01(o[k]);
}

/* a combine function of GL_COMBINE (3.8.12, table 3.20): rgb or alpha */
struct cfn { GLenum fn, src[3], op[3]; int scale; };
struct cmb { struct cfn rgb, alpha; };

/* a unit as a scene sets it: off, a GL 1.1 mode or GL_ADD (mode), or
 * GL_COMBINE (c); its coordinates `cst` (a constant (s, t) when cs is set) */
struct um {
    int on;
    GLenum mode;
    const struct cmb *c;
    int cs;
    double cst[2];
};

static double arg_of(GLenum src, GLenum op, int k, const double *self, const double (*tex)[4], const double *prev,
                     const double *cc)
{
    const double *v = src == GL_TEXTURE ? self : src == GL_CONSTANT ? cc : src == GL_PRIMARY_COLOR ? fragc
                    : src == GL_PREVIOUS ? prev : tex[src - GL_TEXTURE0];
    double x = (op == GL_SRC_ALPHA || op == GL_ONE_MINUS_SRC_ALPHA) ? v[3] : v[k];
    return (op == GL_ONE_MINUS_SRC_COLOR || op == GL_ONE_MINUS_SRC_ALPHA) ? 1 - x : x;
}

static double fn_of(const struct cfn *f, int k, const double *self, const double (*tex)[4], const double *prev,
                    const double *cc)
{
    double a0 = arg_of(f->src[0], f->op[0], k, self, tex, prev, cc), a1 = 0, a2 = 0, r;
    if (f->fn != GL_REPLACE) a1 = arg_of(f->src[1], f->op[1], k, self, tex, prev, cc);
    if (f->fn == GL_INTERPOLATE) a2 = arg_of(f->src[2], f->op[2], k, self, tex, prev, cc);
    switch (f->fn) {
    case GL_REPLACE: r = a0; break;
    case GL_MODULATE: r = a0 * a1; break;
    case GL_ADD: r = a0 + a1; break;
    case GL_ADD_SIGNED: r = a0 + a1 - 0.5; break;
    case GL_INTERPOLATE: r = a0 * a2 + a1 * (1 - a2); break;
    default: r = a0 - a1; break;   /* GL_SUBTRACT */
    }
    return clamp01(r * (f->scale ? f->scale : 1));
}

/* the colour of a fragment at fraction (fx, fy) of a quad through units
 * u[0 .. n) (3.8.10: each unit on the previous one's result) */
static void m_frag(const struct gls *e, const struct um *u, int n, double fx, double fy, const double *f, double *out)
{
    double tex[NU][4], cur[4], o[4];
    int i, k;
    for (i = 0; i < NU; i++) {
        double s, t;
        tex[i][0] = tex[i][1] = tex[i][2] = 0;
        tex[i][3] = 1;
        if (i >= n || !u[i].on) continue;
        if (u[i].cs) {
            s = u[i].cst[0];
            t = u[i].cst[1];
        } else {
            unit_st(i, fx, fy, &s, &t);
        }
        gls_mt_sample(e, &tx[i], s, t, -1, tex[i]);
    }
    for (k = 0; k < 4; k++) cur[k] = f[k];
    for (i = 0; i < n; i++) {
        if (!u[i].on) continue;
        if (u[i].c) {
            for (k = 0; k < 3; k++) o[k] = fn_of(&u[i].c->rgb, k, tex[i], (const double (*)[4])tex, cur, envc[i]);
            o[3] = fn_of(&u[i].c->alpha, 3, tex[i], (const double (*)[4])tex, cur, envc[i]);
        } else if (u[i].mode == GL_ADD) {
            m_add(tx[i].base, cur, tex[i], o);
        } else {
            gls_m_env(u[i].mode, tx[i].base, cur, tex[i], envc[i], o);
        }
        for (k = 0; k < 4; k++) cur[k] = o[k];
    }
    for (k = 0; k < 4; k++) out[k] = cur[k];
}

static void m_quad(struct gls *e, int x0, int y0, int x1, int y1, const struct um *u, int n, const double *f)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            double c[4];
            m_frag(e, u, n, (x + 0.5 - x0) / (x1 - x0), (y + 0.5 - y0) / (y1 - y0), f, c);
            gls_m_set(e, x, y, c, 2);
        }
}

/* the units' state for a quad: their enables, modes, combine settings */
static void cmb_fn(struct gls *e, const struct cfn *f, int alpha)
{
    static const GLenum srcn[2][3] = { { GL_SOURCE0_RGB, GL_SOURCE1_RGB, GL_SOURCE2_RGB },
                                       { GL_SOURCE0_ALPHA, GL_SOURCE1_ALPHA, GL_SOURCE2_ALPHA } };
    static const GLenum opn[2][3] = { { GL_OPERAND0_RGB, GL_OPERAND1_RGB, GL_OPERAND2_RGB },
                                      { GL_OPERAND0_ALPHA, GL_OPERAND1_ALPHA, GL_OPERAND2_ALPHA } };
    int k;
    e->gl.TexEnvi(GL_TEXTURE_ENV, alpha ? GL_COMBINE_ALPHA : GL_COMBINE_RGB, (GLint)f->fn);
    for (k = 0; k < 3; k++) {
        e->gl.TexEnvi(GL_TEXTURE_ENV, srcn[alpha][k], (GLint)(f->src[k] ? f->src[k] : k == 0 ? GL_TEXTURE
                                                                       : k == 1 ? GL_PREVIOUS : GL_CONSTANT));
        e->gl.TexEnvi(GL_TEXTURE_ENV, opn[alpha][k],
                      (GLint)(f->op[k] ? f->op[k] : alpha || k == 2 ? GL_SRC_ALPHA : GL_SRC_COLOR));
    }
    e->gl.TexEnvf(GL_TEXTURE_ENV, alpha ? GL_ALPHA_SCALE : GL_RGB_SCALE, (GLfloat)(f->scale ? f->scale : 1));
}

static void units_set(struct gls *e, const struct um *u, int n)
{
    int i;
    for (i = 0; i < NU; i++) {
        act(e, i);
        if (i >= n || !u[i].on) {
            e->gl.Disable(GL_TEXTURE_2D);
            continue;
        }
        e->gl.Enable(GL_TEXTURE_2D);
        if (u[i].c) {
            e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
            cmb_fn(e, &u[i].c->rgb, 0);
            cmb_fn(e, &u[i].c->alpha, 1);
        } else {
            e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)u[i].mode);
        }
    }
    act(e, 0);
}

/* a quad over [x0, x1) x [y0, y1), the coordinates of units [0, n) at its
 * corners (unit_st, or the unit's constant) */
static void quad(struct gls *e, int x0, int y0, int x1, int y1, const struct um *u, int n)
{
    static const int cx[4] = { 0, 1, 1, 0 }, cy[4] = { 0, 0, 1, 1 };
    int k, i;
    e->gl.Begin(GL_QUADS);
    for (k = 0; k < 4; k++) {
        for (i = 0; i < n; i++) {
            double s, t;
            if (u && u[i].cs) {
                s = u[i].cst[0];
                t = u[i].cst[1];
            } else {
                unit_st(i, cx[k], cy[k], &s, &t);
            }
            e->gl.MultiTexCoord2f(GL_TEXTURE0 + (GLenum)i, (GLfloat)s, (GLfloat)t);
        }
        e->gl.Vertex2f((GLfloat)(cx[k] ? x1 : x0), (GLfloat)(cy[k] ? y1 : y0));
    }
    e->gl.End();
}

/* cell k of the scene's grid (8 x 8 a cell, a pixel apart); 0: it does not fit */
static int cell(const struct gls *e, int k, int *x, int *y)
{
    int cols = (e->w - 1) / 9;
    *x = 1 + (k % cols) * 9;
    *y = 1 + (k / cols) * 9;
    return *x + 8 <= e->w && *y + 8 <= e->h;
}

static void all_off(struct gls *e)
{
    int i, n = units_of(e);
    for (i = 0; i < NU && i < n; i++) {
        act(e, i);
        e->gl.Disable(GL_TEXTURE_2D);
        e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    }
    if (n > 0) act(e, 0);
    err(e);
}

static void delete_names(struct gls *e, GLuint first, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        GLuint t = first + (GLuint)i;
        e->gl.DeleteTextures(1, &t);
    }
}

/* ------------------------------------------------------------ units */

static void s_units(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint n, v, c;
    int i, bad = 0;
    if (!entries(e)) {
        gls_note(e, "the GL 1.3 multitexture entries are not given: not offered");
        return;
    }
    n = units_of(e);
    g->GetIntegerv(GL_MAX_TEXTURE_UNITS_ARB, &v);
    gls_say(e, n >= 2 && v == n, "GL_MAX_TEXTURE_UNITS", "%d (GL's minimum 2; the ARB name %d)", n, v);
    if (n < 2) return;
    for (i = 0; i < n && i < 32; i++) {
        act(e, i);
        cact(e, i);
        v = c = -1;
        g->GetIntegerv(GL_ACTIVE_TEXTURE, &v);
        g->GetIntegerv(GL_CLIENT_ACTIVE_TEXTURE, &c);
        if (err(e) != GL_NO_ERROR || v != (GLint)(GL_TEXTURE0 + i) || c != (GLint)(GL_TEXTURE0 + i)) bad++;
    }
    gls_say(e, !bad, "glActiveTexture, glClientActiveTexture", "GL_TEXTURE0 .. GL_TEXTURE%d taken and read back: %d wrong",
            (n < 32 ? n : 32) - 1, bad);
    if (n < 32) {
        act(e, n - 1);
        e->gl.ActiveTexture(GL_TEXTURE0 + (GLenum)n);
        gls_expect_error(e, GL_INVALID_ENUM, "glActiveTexture(GL_TEXTURE0 + GL_MAX_TEXTURE_UNITS)");
        g->GetIntegerv(GL_ACTIVE_TEXTURE, &v);
        gls_say(e, v == (GLint)(GL_TEXTURE0 + n - 1), "GL_ACTIVE_TEXTURE", "kept after the error: %x", v);
        cact(e, n - 1);
        e->gl.ClientActiveTexture(GL_TEXTURE0 + (GLenum)n);
        gls_expect_error(e, GL_INVALID_ENUM, "glClientActiveTexture(GL_TEXTURE0 + GL_MAX_TEXTURE_UNITS)");
        g->GetIntegerv(GL_CLIENT_ACTIVE_TEXTURE, &v);
        gls_say(e, v == (GLint)(GL_TEXTURE0 + n - 1), "GL_CLIENT_ACTIVE_TEXTURE", "kept after the error: %x", v);
    }
    act(e, 0);
    cact(e, 0);
    if (n < NU) gls_note(e, "%d units: the scenes of units %d to %d are not offered", n, n, NU - 1);
}

/* ------------------------------------------------------------ env */

static void s_env(struct gls *e)
{
    static const GLenum modes[5] = { GL_MODULATE, GL_REPLACE, GL_BLEND, GL_DECAL, GL_ADD };
    static const int bases[2][NU] = { { MB_RGBA, MB_L, MB_RGBA, MB_RGB }, { MB_LA, MB_RGBA, MB_RGB, MB_I } };
    int pass, k, x, y, i;
    if (!given(e, 3)) return;
    for (pass = 0; pass < 2; pass++) {
        int full = units_of(e) >= NU;
        gls_clear_to(e, 0, 0, 0, 255);
        for (i = 0; i < NU && (i < 3 || full); i++) tex_make(e, i, (GLuint)(1600 + pass * 8 + i), bases[pass][i]);
        env_colours(e, full ? NU : 3);
        frag(e);
        for (k = 0; k < 30; k++) {
            struct um u[NU];
            int n = (k & 1) && full ? 4 : 3, off = k % 6 == 2 ? 1 : k % 6 == 4 ? 2 : k % 9 == 7 ? 0 : -1;
            if (!cell(e, k, &x, &y)) break;
            memset(u, 0, sizeof u);
            for (i = 0; i < n; i++) {
                int b = tx[i].base;
                u[i].on = i != off;
                u[i].mode = modes[(k * 7 + i * 3 + k / 5) % 5];
                if (u[i].mode == GL_DECAL && b != MB_RGB && b != MB_RGBA) u[i].mode = GL_MODULATE;   /* undefined */
                if (u[i].mode == GL_BLEND && b == MB_A) u[i].mode = GL_REPLACE;
            }
            units_set(e, u, n);
            quad(e, x, y, x + 8, y + 8, u, n);
            m_quad(e, x, y, x + 8, y + 8, u, n, fragc);
        }
        all_off(e);
        gls_check(e, pass ? "three and four units, every environment, a unit off between (LA, RGBA, RGB, I)"
                          : "three and four units, every environment, a unit off between (RGBA, L, RGBA, RGB)");
        delete_names(e, (GLuint)(1600 + pass * 8), NU);
    }
}

/* ------------------------------------------------------------ combine */

/* the crossbar is given: GL_TEXTURE1 taken as a source (or a FAIL while 1.4 or its row is in force) */
static int crossbar_given(struct gls *e)
{
    GLenum r;
    err(e);
    act(e, 2);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE1);
    r = err(e);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    act(e, 0);
    err(e);
    if (r == GL_NO_ERROR) return 1;
    if (e->core >= 14 || gls_has_ext(e, "GL_ARB_texture_env_crossbar"))
        gls_say(e, 0, "GL_TEXTURE1 as GL_SOURCE0_RGB", "refused while %s is in force",
                e->core >= 14 ? "GL 1.4" : "GL_ARB_texture_env_crossbar");
    else
        gls_note(e, "the crossbar is not given: its cells not offered");
    return 0;
}

#define CF(fn, s0, o0, s1, o1, s2, o2, sc) { fn, { s0, s1, s2 }, { o0, o1, o2 }, sc }
#define SC GL_SRC_COLOR
#define OMSC GL_ONE_MINUS_SRC_COLOR
#define SA GL_SRC_ALPHA
#define OMSA GL_ONE_MINUS_SRC_ALPHA

static const struct cmb cb_plain[6] = {
    /* 0: unit 2 interpolates its texture and the previous colour by its constant's alpha, alpha its texture's */
    { CF(GL_INTERPOLATE, GL_TEXTURE, SC, GL_PREVIOUS, SC, GL_CONSTANT, SA, 1), CF(GL_REPLACE, GL_TEXTURE, SA, 0, 0, 0, 0, 1) },
    /* 1: unit 3 the previous times its texture, twice; alpha the previous times the primary */
    { CF(GL_MODULATE, GL_PREVIOUS, SC, GL_TEXTURE, SC, 0, 0, 2), CF(GL_MODULATE, GL_PREVIOUS, SA, GL_PRIMARY_COLOR, SA, 0, 0, 1) },
    /* 2: unit 2 add signed of the previous and one minus its texture; alpha the previous plus the constant */
    { CF(GL_ADD_SIGNED, GL_PREVIOUS, SC, GL_TEXTURE, OMSC, 0, 0, 1), CF(GL_ADD, GL_PREVIOUS, SA, GL_CONSTANT, SA, 0, 0, 1) },
    /* 3: unit 3 its texture less the previous alpha, four times; alpha its texture less the primary */
    { CF(GL_SUBTRACT, GL_TEXTURE, SC, GL_PREVIOUS, SA, 0, 0, 4), CF(GL_SUBTRACT, GL_TEXTURE, SA, GL_PRIMARY_COLOR, SA, 0, 0, 1) },
    /* 4: unit 2 the primary times its texture's alpha; alpha its constant's */
    { CF(GL_MODULATE, GL_PRIMARY_COLOR, SC, GL_TEXTURE, SA, 0, 0, 1), CF(GL_REPLACE, GL_CONSTANT, SA, 0, 0, 0, 0, 1) },
    /* 5: unit 3 one minus the previous colour; alpha one minus its texture's, twice */
    { CF(GL_REPLACE, GL_PREVIOUS, OMSC, 0, 0, 0, 0, 1), CF(GL_REPLACE, GL_TEXTURE, OMSA, 0, 0, 0, 0, 2) },
};

static const struct cmb cb_cross[6] = {
    /* 0: unit 0 takes unit 3's texture */
    { CF(GL_REPLACE, GL_TEXTURE3, SC, 0, 0, 0, 0, 1), CF(GL_REPLACE, GL_TEXTURE3, SA, 0, 0, 0, 0, 1) },
    /* 1: unit 3 unit 0's texture times the previous colour */
    { CF(GL_MODULATE, GL_TEXTURE0, SC, GL_PREVIOUS, SC, 0, 0, 1), CF(GL_MODULATE, GL_TEXTURE0, SA, GL_PREVIOUS, SA, 0, 0, 1) },
    /* 2: a unit that passes the previous colour on and samples for another */
    { CF(GL_REPLACE, GL_PREVIOUS, SC, 0, 0, 0, 0, 1), CF(GL_REPLACE, GL_PREVIOUS, SA, 0, 0, 0, 0, 1) },
    /* 3: unit 3 interpolates units 1 and 2's textures by the previous alpha; alpha unit 1's */
    { CF(GL_INTERPOLATE, GL_TEXTURE1, SC, GL_TEXTURE2, SC, GL_PREVIOUS, SA, 1), CF(GL_REPLACE, GL_TEXTURE1, SA, 0, 0, 0, 0, 1) },
    /* 4: unit 0 adds unit 2's texture and unit 3's alpha; alpha their product */
    { CF(GL_ADD, GL_TEXTURE2, SC, GL_TEXTURE3, SA, 0, 0, 1), CF(GL_MODULATE, GL_TEXTURE2, SA, GL_TEXTURE3, SA, 0, 0, 1) },
    /* 5: unit 2 the previous times one minus unit 0's texture and its own (GL_TEXTURE2) */
    { CF(GL_MODULATE, GL_PREVIOUS, SC, GL_TEXTURE0, OMSC, 0, 0, 1), CF(GL_MODULATE, GL_TEXTURE2, SA, GL_PREVIOUS, SA, 0, 0, 1) },
};

static void s_combine(struct gls *e)
{
    int i, x, y, k, cross;
    if (!given(e, NU)) return;
    for (i = 0; i < NU; i++) tex_make(e, i, (GLuint)(1620 + i), MB_RGBA);
    env_colours(e, NU);
    cross = crossbar_given(e);
    for (k = 0; k < 2; k++) {
        static const int plain[3][NU][2] = {
            /* per cell and unit: on, the combine of cb_plain (-1: GL_MODULATE) */
            { { 1, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 } },
            { { 1, -1 }, { 0, -1 }, { 1, 2 }, { 1, 3 } },
            { { 0, -1 }, { 0, -1 }, { 1, 4 }, { 1, 5 } } };
        static const int crossed[4][NU][2] = {
            { { 1, 0 }, { 0, -1 }, { 0, -1 }, { 1, 1 } },     /* T3 T0 */
            { { 1, -1 }, { 1, 2 }, { 1, 2 }, { 1, 3 } },      /* units 1 and 2 sample for unit 3 */
            { { 1, 4 }, { 0, -1 }, { 1, 5 }, { 1, 2 } },      /* unit 3 samples for unit 0 */
            { { 1, 2 }, { 1, -1 }, { 1, 2 }, { 1, 1 } } };
        int ncell = k ? 4 : 3, c;
        if (k && !cross) break;
        gls_clear_to(e, 0, 0, 0, 255);
        frag(e);
        for (c = 0; c < ncell; c++) {
            struct um u[NU];
            if (!cell(e, c * 2, &x, &y)) break;
            memset(u, 0, sizeof u);
            for (i = 0; i < NU; i++) {
                const int *p = k ? crossed[c][i] : plain[c][i];
                u[i].on = p[0];
                u[i].mode = GL_MODULATE;
                u[i].c = p[1] < 0 ? NULL : k ? &cb_cross[p[1]] : &cb_plain[p[1]];
            }
            units_set(e, u, NU);
            quad(e, x, y, x + 8, y + 8, u, NU);
            m_quad(e, x, y, x + 8, y + 8, u, NU, fragc);
        }
        all_off(e);
        gls_check(e, k ? "the crossbar: GL_TEXTURE0 .. GL_TEXTURE3 as sources on units 0, 2 and 3"
                       : "GL_COMBINE on units 2 and 3: every source and operand, the functions and scales");
    }
    for (i = 0; i < NU; i++) {          /* GL_COMBINE's defaults again (table 6.17) */
        static const struct cmb def = { CF(GL_MODULATE, GL_TEXTURE, SC, GL_PREVIOUS, SC, GL_CONSTANT, SA, 1),
                                        CF(GL_MODULATE, GL_TEXTURE, SA, GL_PREVIOUS, SA, GL_CONSTANT, SA, 1) };
        act(e, i);
        cmb_fn(e, &def.rgb, 0);
        cmb_fn(e, &def.alpha, 1);
    }
    act(e, 0);
    err(e);
    delete_names(e, 1620, NU);
}

/* ------------------------------------------------------------ texgen */

static void s_texgen(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct um u[NU];
    int i, c, x, y;
    if (!given(e, NU)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    for (i = 0; i < NU; i++) {
        tex_make(e, i, (GLuint)(1630 + i), i == 1 ? MB_RGB : MB_RGBA);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        g->Enable(GL_TEXTURE_2D);
    }
    frag(e);
    memset(u, 0, sizeof u);
    for (i = 0; i < NU; i++) {
        u[i].on = 1;
        u[i].mode = GL_MODULATE;
    }
    for (c = 0; c < 3; c++) {
        /* the object quad (2, 3) .. (10, 11) at window (x, y) .. (x + 8, y + 8):
         * object planes in the object's, eye planes (given under the
         * identity) in the window's coordinates; s = fx or 1 - fx as
         * unit_st has it, t likewise; cell 1: unit 3's q 2 and s, t
         * twice (the same picture, divided per fragment); cell 2: units
         * 2 and 3 only generate, units 0 and 1 take their coordinates */
        if (!cell(e, c, &x, &y)) break;
        g->MatrixMode(GL_MODELVIEW);
        g->LoadIdentity();
        for (i = 0; i < NU; i++) {
            int eye = i & 1, ms = i & 1, mt = (i & 2) != 0;
            double q = c == 1 && i == 3 ? 2 : 1, ox = eye ? x : 2, oy = eye ? y : 3;
            GLfloat ps[4], pt[4], pq[4];
            ps[0] = (GLfloat)((ms ? -q : q) / 8);
            ps[1] = ps[2] = 0;
            ps[3] = (GLfloat)(ms ? q * (1 + ox / 8) : -q * ox / 8);
            pt[0] = pt[2] = 0;
            pt[1] = (GLfloat)((mt ? -q : q) / 8);
            pt[3] = (GLfloat)(mt ? q * (1 + oy / 8) : -q * oy / 8);
            pq[0] = pq[1] = pq[2] = 0;
            pq[3] = (GLfloat)q;
            act(e, i);
            g->TexGeni(GL_S, GL_TEXTURE_GEN_MODE, eye ? GL_EYE_LINEAR : GL_OBJECT_LINEAR);
            g->TexGeni(GL_T, GL_TEXTURE_GEN_MODE, eye ? GL_EYE_LINEAR : GL_OBJECT_LINEAR);
            g->TexGeni(GL_Q, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
            g->TexGenfv(GL_S, eye ? GL_EYE_PLANE : GL_OBJECT_PLANE, ps);
            g->TexGenfv(GL_T, eye ? GL_EYE_PLANE : GL_OBJECT_PLANE, pt);
            g->TexGenfv(GL_Q, GL_OBJECT_PLANE, pq);
            if (c == 2 && i < 2) {
                g->Disable(GL_TEXTURE_GEN_S);
                g->Disable(GL_TEXTURE_GEN_T);
            } else {
                g->Enable(GL_TEXTURE_GEN_S);
                g->Enable(GL_TEXTURE_GEN_T);
            }
            if (q != 1) g->Enable(GL_TEXTURE_GEN_Q);
            else g->Disable(GL_TEXTURE_GEN_Q);
        }
        act(e, 0);
        g->Translatef((GLfloat)(x - 2), (GLfloat)(y - 3), 0.0f);
        if (c == 2) {
            u[0].cs = u[1].cs = 1;
            u[0].cst[0] = 0.25;
            u[0].cst[1] = 0.75;
            u[1].cst[0] = 0.75;
            u[1].cst[1] = 0.25;
            g->Begin(GL_QUADS);
            g->MultiTexCoord2f(GL_TEXTURE0, 0.25f, 0.75f);
            g->MultiTexCoord2f(GL_TEXTURE1, 0.75f, 0.25f);
            g->Vertex2f(2, 3);
            g->Vertex2f(10, 3);
            g->Vertex2f(10, 11);
            g->Vertex2f(2, 11);
            g->End();
        } else {
            g->Rectf(2, 3, 10, 11);
        }
        m_quad(e, x, y, x + 8, y + 8, u, NU, fragc);
    }
    g->LoadIdentity();
    for (i = 0; i < NU; i++) {
        act(e, i);
        g->Disable(GL_TEXTURE_GEN_S);
        g->Disable(GL_TEXTURE_GEN_T);
        g->Disable(GL_TEXTURE_GEN_Q);
        g->TexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
        g->TexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
        g->TexGeni(GL_Q, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    }
    all_off(e);
    gls_check(e, "OBJECT_LINEAR on units 0 and 2, EYE_LINEAR on units 1 and 3, unit 3's q generated");
    delete_names(e, 1630, NU);
}

/* ------------------------------------------------------------ texmat */

/* the coordinates (s, t, 0, 1) through column-major m, divided by q */
static void through(const double *m, double s, double t, double *os, double *ot)
{
    double x = m[0] * s + m[4] * t + m[12], y = m[1] * s + m[5] * t + m[13], q = m[3] * s + m[7] * t + m[15];
    *os = x / q;
    *ot = y / q;
}

static void s_texmat(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double mirror[16] = { -1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 0, 0, 1 };
    static const double swap[16] = { 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    static const double proj[16] = { 2, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 2, 0, 1 };  /* (2s, 2, r, t + 1) */
    static const double flipt[16] = { 1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1, 0, 0, 1, 0, 1 };
    /* per cell: unit 2's and unit 3's matrix; cell 2 pushes unit 2's
     * stack (flipt below), cell 3 pops it (flipt again) */
    static const double *const mats[3][2] = { { mirror, swap }, { flipt, proj }, { swap, mirror } };
    int c, i, x, y, xx, yy;
    GLint depth = 0;
    if (!given(e, NU)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    for (i = 0; i < NU; i++) {
        tex_make(e, i, (GLuint)(1640 + i), MB_RGBA);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, i == 0 ? GL_REPLACE : GL_MODULATE);
        g->Enable(GL_TEXTURE_2D);
    }
    for (c = 0; c < 4; c++) {
        const double *m2 = c < 3 ? mats[c][0] : mirror, *m3 = c < 3 ? mats[c][1] : swap;
        GLfloat f[16];
        if (!cell(e, c, &x, &y)) break;
        g->MatrixMode(GL_TEXTURE);
        act(e, 2);
        if (c == 2) {
            g->PushMatrix();            /* the mirror stays below */
            g->GetIntegerv(GL_TEXTURE_STACK_DEPTH, &depth);
            gls_say(e, depth == 2, "GL_TEXTURE_STACK_DEPTH", "unit 2 pushed: %d", depth);
        }
        if (c == 3) {
            g->PopMatrix();             /* cell 1's flipt, pushed under cell 2's swap */
        } else {
            for (i = 0; i < 16; i++) f[i] = (GLfloat)m2[i];
            g->LoadMatrixf(f);
        }
        act(e, 3);
        for (i = 0; i < 16; i++) f[i] = (GLfloat)m3[i];
        g->LoadMatrixf(f);
        act(e, 0);
        g->MatrixMode(GL_MODELVIEW);
        /* every unit's coordinates (fx, fy) at the corners (the matrices make the ways) */
        g->Begin(GL_QUADS);
        for (i = 0; i < 4; i++) {
            int cx = i == 1 || i == 2, cy = i >= 2, u;
            for (u = 0; u < NU; u++) g->MultiTexCoord2f(GL_TEXTURE0 + (GLenum)u, (GLfloat)cx, (GLfloat)cy);
            g->Vertex2f((GLfloat)(x + 8 * cx), (GLfloat)(y + 8 * cy));
        }
        g->End();
        if (c == 3) m2 = flipt;
        for (yy = y; yy < y + 8; yy++)
            for (xx = x; xx < x + 8; xx++) {
                double fx = (xx + 0.5 - x) / 8, fy = (yy + 0.5 - y) / 8, t[4], cur[4], o[4], s2, t2;
                int k;
                gls_mt_sample(e, &tx[0], fx, fy, -1, cur);
                gls_mt_sample(e, &tx[1], fx, fy, -1, t);
                gls_m_env(GL_MODULATE, MB_RGBA, cur, t, envc[1], o);
                through(m2, fx, fy, &s2, &t2);
                gls_mt_sample(e, &tx[2], s2, t2, -1, t);
                gls_m_env(GL_MODULATE, MB_RGBA, o, t, envc[2], cur);
                through(m3, fx, fy, &s2, &t2);
                gls_mt_sample(e, &tx[3], s2, t2, -1, t);
                gls_m_env(GL_MODULATE, MB_RGBA, cur, t, envc[3], o);
                for (k = 0; k < 4; k++) cur[k] = o[k];
                gls_m_set(e, xx, yy, cur, 2);
            }
    }
    act(e, 2);
    g->GetIntegerv(GL_TEXTURE_STACK_DEPTH, &depth);
    gls_say(e, depth == 1, "GL_TEXTURE_STACK_DEPTH", "unit 2 popped: %d", depth);
    g->MatrixMode(GL_TEXTURE);
    for (i = 0; i < NU; i++) {
        act(e, i);
        g->LoadIdentity();
    }
    g->MatrixMode(GL_MODELVIEW);
    all_off(e);
    gls_check(e, "units 2 and 3's texture matrices: a mirror, s and t swapped, a projective one, unit 2's stack");
    delete_names(e, 1640, NU);
}

/* ------------------------------------------------------------ arrays */

static void s_arrays(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat v[8], t0[8], t1[8], t2[12], t3[16], il[20];
    static const GLubyte idx[4] = { 2, 3, 0, 1 };
    struct um u[NU];
    int i, k, c, x, y;
    if (!given(e, NU)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    for (i = 0; i < NU; i++) {
        tex_make(e, i, (GLuint)(1650 + i), i == 2 ? MB_RGB : MB_RGBA);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, i == 3 ? GL_DECAL : GL_MODULATE);
        g->Enable(GL_TEXTURE_2D);
    }
    frag(e);
    memset(u, 0, sizeof u);
    for (i = 0; i < NU; i++) {
        u[i].on = 1;
        u[i].mode = i == 3 ? GL_DECAL : GL_MODULATE;
    }
    /* the corners (0, 0), (8, 0), (8, 8), (0, 8); unit 2 three components,
     * unit 3 four with q 2 (s and t twice: divided per fragment) */
    for (k = 0; k < 4; k++) {
        int cx = k == 1 || k == 2, cy = k >= 2;
        double s, t;
        v[2 * k] = (GLfloat)(8 * cx);
        v[2 * k + 1] = (GLfloat)(8 * cy);
        unit_st(0, cx, cy, &s, &t); t0[2 * k] = (GLfloat)s; t0[2 * k + 1] = (GLfloat)t;
        unit_st(1, cx, cy, &s, &t); t1[2 * k] = (GLfloat)s; t1[2 * k + 1] = (GLfloat)t;
        unit_st(2, cx, cy, &s, &t); t2[3 * k] = (GLfloat)s; t2[3 * k + 1] = (GLfloat)t; t2[3 * k + 2] = 0.5f;
        unit_st(3, cx, cy, &s, &t);
        t3[4 * k] = (GLfloat)(2 * s); t3[4 * k + 1] = (GLfloat)(2 * t); t3[4 * k + 2] = 0; t3[4 * k + 3] = 2;
        il[5 * k] = (GLfloat)s; il[5 * k + 1] = (GLfloat)t;           /* GL_T2F_V3F: unit 3's s, t and the position */
        il[5 * k + 2] = v[2 * k]; il[5 * k + 3] = v[2 * k + 1]; il[5 * k + 4] = 0;
    }
    g->VertexPointer(2, GL_FLOAT, 0, v);
    g->EnableClientState(GL_VERTEX_ARRAY);
    cact(e, 0); g->TexCoordPointer(2, GL_FLOAT, 0, t0); g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    cact(e, 1); g->TexCoordPointer(2, GL_FLOAT, 0, t1); g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    cact(e, 2); g->TexCoordPointer(3, GL_FLOAT, 0, t2); g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    cact(e, 3); g->TexCoordPointer(4, GL_FLOAT, 0, t3); g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    cact(e, 0);
    for (c = 0; c < 6; c++) {
        if (!cell(e, c, &x, &y)) break;
        g->LoadIdentity();
        g->Translatef((GLfloat)x, (GLfloat)y, 0.0f);
        switch (c) {
        case 0: g->DrawArrays(GL_QUADS, 0, 4); break;
        case 1: g->DrawElements(GL_QUADS, 4, GL_UNSIGNED_BYTE, idx); break;
        case 2:
            g->Begin(GL_QUADS);
            for (k = 0; k < 4; k++) g->ArrayElement(k);
            g->End();
            break;
        case 3:
            if (e->ext.LockArraysEXT) {     /* GL_EXT_compiled_vertex_array: twice from the lock */
                e->ext.LockArraysEXT(0, 4);
                g->DrawArrays(GL_QUADS, 0, 4);
                g->DrawElements(GL_QUADS, 4, GL_UNSIGNED_BYTE, idx);
                e->ext.UnlockArraysEXT();
            } else {
                g->DrawArrays(GL_QUADS, 0, 4);
            }
            break;
        case 4:
            /* unit 2's array off: its current coordinates for every vertex */
            cact(e, 2);
            g->DisableClientState(GL_TEXTURE_COORD_ARRAY);
            cact(e, 0);
            g->MultiTexCoord2f(GL_TEXTURE2, 0.75f, 0.25f);
            u[2].cs = 1;
            u[2].cst[0] = 0.75;
            u[2].cst[1] = 0.25;
            g->DrawArrays(GL_QUADS, 0, 4);
            break;
        case 5:
            /* glInterleavedArrays on client unit 3: its coordinates and the
             * positions (2.8: the client unit's coordinate array; units 0
             * and 1 keep theirs); unit 2 at its current coordinates */
            cact(e, 3);
            g->InterleavedArrays(GL_T2F_V3F, 0, il);
            cact(e, 0);
            u[2].cst[0] = 0.25;
            u[2].cst[1] = 0.75;
            g->MultiTexCoord2f(GL_TEXTURE2, 0.25f, 0.75f);
            g->DrawArrays(GL_QUADS, 0, 4);
            break;
        }
        m_quad(e, x, y, x + 8, y + 8, u, NU, fragc);
    }
    g->LoadIdentity();
    for (i = 0; i < NU; i++) {
        cact(e, i);
        g->DisableClientState(GL_TEXTURE_COORD_ARRAY);
    }
    cact(e, 0);
    g->DisableClientState(GL_VERTEX_ARRAY);
    all_off(e);
    gls_check(e, "a coordinate array each (2, 3 and 4 components), drawn, indexed, element by element, locked, "
                 "an array off, interleaved on unit 3");
    delete_names(e, 1650, NU);
}

/* ------------------------------------------------------------ immediate */

static void s_immediate(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int cx[4] = { 0, 1, 1, 0 }, cy[4] = { 0, 0, 1, 1 };
    struct um u[NU];
    double lit[4];
    int i, k, x, y;
    if (!given(e, NU)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    for (i = 0; i < NU; i++) {
        tex_make(e, i, (GLuint)(1660 + i), MB_RGBA);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, i == 2 ? GL_ADD : GL_MODULATE);
        g->Enable(GL_TEXTURE_2D);
    }
    frag(e);
    memset(u, 0, sizeof u);
    for (i = 0; i < NU; i++) {
        u[i].on = 1;
        u[i].mode = i == 2 ? GL_ADD : GL_MODULATE;
    }
    /* cell 0: lighting, no light: the scene's ambient times the material's
     * ambient (1) plus nothing, alpha the material's diffuse alpha (2.13.1) */
    if (cell(e, 0, &x, &y)) {
        GLfloat amb[4], one[4] = { 1, 1, 1, 1 }, dif[4] = { 0, 0, 0, 0 }, zero[4] = { 0, 0, 0, 1 };
        for (k = 0; k < 4; k++) amb[k] = (GLfloat)fragc[k];
        dif[3] = (GLfloat)fragc[3];
        g->LightModelfv(GL_LIGHT_MODEL_AMBIENT, amb);
        g->Materialfv(GL_FRONT_AND_BACK, GL_AMBIENT, one);
        g->Materialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, dif);
        g->Materialfv(GL_FRONT_AND_BACK, GL_EMISSION, zero);
        g->Enable(GL_LIGHTING);
        g->Normal3f(0, 0, 1);
        quad(e, x, y, x + 8, y + 8, u, NU);
        g->Disable(GL_LIGHTING);
        for (k = 0; k < 4; k++) lit[k] = k < 3 ? (double)amb[k] : (double)dif[3];
        m_quad(e, x, y, x + 8, y + 8, u, NU, lit);
        amb[0] = amb[1] = amb[2] = 0.2f;
        amb[3] = 1;
        g->LightModelfv(GL_LIGHT_MODEL_AMBIENT, amb);
        one[0] = one[1] = one[2] = 0.2f;
        g->Materialfv(GL_FRONT_AND_BACK, GL_AMBIENT, one);
        dif[0] = dif[1] = dif[2] = 0.8f;
        dif[3] = 1;
        g->Materialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, dif);
    }
    /* cell 1: unit 1's q 2 from the third vertex on (imm.c widens the
     * primitive there), its s / q and t / q (0.75, 0.25) at every vertex:
     * the division per fragment of (s q, t q, q) interpolated gives them
     * everywhere (with s and t varying a q that varies across the
     * primitive bends the picture, 2.10.2) */
    if (cell(e, 1, &x, &y)) {
        u[1].cs = 1;
        u[1].cst[0] = 0.75;
        u[1].cst[1] = 0.25;
        g->Begin(GL_QUADS);
        for (k = 0; k < 4; k++) {
            for (i = 0; i < NU; i++) {
                double s, t, q = i == 1 && k >= 2 ? 2 : 1;
                if (i == 1) {
                    s = 0.75;
                    t = 0.25;
                } else {
                    unit_st(i, cx[k], cy[k], &s, &t);
                }
                g->MultiTexCoord4f(GL_TEXTURE0 + (GLenum)i, (GLfloat)(s * q), (GLfloat)(t * q), 0.0f, (GLfloat)q);
            }
            g->Vertex2f((GLfloat)(x + 8 * cx[k]), (GLfloat)(y + 8 * cy[k]));
        }
        g->End();
        m_quad(e, x, y, x + 8, y + 8, u, NU, fragc);
        u[1].cs = 0;
    }
    /* cell 2: the units' numbers as targets (Quake III's way for units 0
     * and 1; imm.c and Mesa take them for every unit) */
    if (cell(e, 2, &x, &y)) {
        g->Begin(GL_QUADS);
        for (k = 0; k < 4; k++) {
            for (i = 0; i < NU; i++) {
                double s, t;
                unit_st(i, cx[k], cy[k], &s, &t);
                g->MultiTexCoord2f((GLenum)i, (GLfloat)s, (GLfloat)t);
            }
            g->Vertex2f((GLfloat)(x + 8 * cx[k]), (GLfloat)(y + 8 * cy[k]));
        }
        g->End();
        gls_expect_error(e, GL_NO_ERROR, "glMultiTexCoord2f with the units' numbers 0 .. 3 as targets");
        m_quad(e, x, y, x + 8, y + 8, u, NU, fragc);
    }
    /* cell 3: glRect, units 2 and 3 at their current coordinates */
    if (cell(e, 3, &x, &y)) {
        for (i = 0; i < NU; i++) {
            u[i].cs = 1;
            u[i].cst[0] = i & 1 ? 0.25 : 0.75;
            u[i].cst[1] = i & 2 ? 0.25 : 0.75;
            g->MultiTexCoord2f(GL_TEXTURE0 + (GLenum)i, (GLfloat)u[i].cst[0], (GLfloat)u[i].cst[1]);
        }
        g->Rectf((GLfloat)x, (GLfloat)y, (GLfloat)(x + 8), (GLfloat)(y + 8));
        m_quad(e, x, y, x + 8, y + 8, u, NU, fragc);
        for (i = 0; i < NU; i++) u[i].cs = 0;
    }
    /* cell 4: GL 1.4's colour sum (3.9: after the units, before fog) and
     * fog by the coordinate (3.10: linear 0 .. 1 at 0.5: half the fog's
     * colour), per vertex beside the four units; unit 2 modulates, so the
     * sum stays below 1 (the clamp is scolor's, and Mesa's fog takes the
     * sum unclamped: gl-ref's spec/fog difference) */
    if (e->core >= 14 && e->gl.SecondaryColor3f && e->gl.FogCoordf && cell(e, 4, &x, &y)) {
        static const GLfloat fogc[4] = { 0.25f, 0.5f, 1.0f, 1.0f };
        int xx, yy;
        u[2].mode = GL_MODULATE;
        act(e, 2);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        act(e, 0);
        g->Enable(GL_COLOR_SUM);
        g->Enable(GL_FOG);
        g->Fogi(GL_FOG_MODE, GL_LINEAR);
        g->Fogf(GL_FOG_START, 0.0f);
        g->Fogf(GL_FOG_END, 1.0f);
        g->Fogfv(GL_FOG_COLOR, fogc);
        g->Fogi(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
        g->Begin(GL_QUADS);
        for (k = 0; k < 4; k++) {
            for (i = 0; i < NU; i++) {
                double s, t;
                unit_st(i, cx[k], cy[k], &s, &t);
                g->MultiTexCoord2f(GL_TEXTURE0 + (GLenum)i, (GLfloat)s, (GLfloat)t);
            }
            e->gl.SecondaryColor3f(0.0625f, 0.125f, 0.0f);
            e->gl.FogCoordf(0.5f);
            g->Vertex2f((GLfloat)(x + 8 * cx[k]), (GLfloat)(y + 8 * cy[k]));
        }
        g->End();
        g->Disable(GL_COLOR_SUM);
        g->Disable(GL_FOG);
        g->Fogi(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);
        g->Fogi(GL_FOG_MODE, GL_EXP);
        e->gl.SecondaryColor3f(0, 0, 0);
        e->gl.FogCoordf(0);
        for (yy = y; yy < y + 8; yy++)
            for (xx = x; xx < x + 8; xx++) {
                double c[4], sc[3] = { 0.0625, 0.125, 0 };
                m_frag(e, u, NU, (xx + 0.5 - x) / 8, (yy + 0.5 - y) / 8, fragc, c);
                for (k = 0; k < 3; k++) c[k] = 0.5 * clamp01(c[k] + sc[k]) + 0.5 * fogc[k];
                gls_m_set(e, xx, yy, c, 2);
            }
    }
    all_off(e);
    gls_check(e, "four units with lighting, a q of 2 on unit 1 from a vertex on, unit numbers as targets, glRect, "
                 "the colour sum and fog coordinate");
    delete_names(e, 1660, NU);
}

/* ------------------------------------------------------------ targets */

static void s_targets(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte faces[6][4] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 },
                                         { 255, 255, 0, 255 }, { 0, 255, 255, 255 }, { 255, 0, 255, 255 } };
    static const GLubyte row[2][4] = { { 255, 128, 64, 255 }, { 32, 96, 224, 255 } };
    static const GLubyte slices[2][4] = { { 192, 255, 32, 255 }, { 64, 32, 255, 255 } };
    int i, x, y, xx, yy, k;
    double c[4];
    if (!given(e, NU) || !g->TexImage3D) {
        if (!g->TexImage3D) gls_note(e, "glTexImage3D not given: not offered");
        return;
    }
    gls_clear_to(e, 0, 0, 0, 255);
    /* unit 0 its 2D texture; unit 2 a 1D texture of two texels along s;
     * unit 3 a cube map whose faces are one colour each, its direction
     * constant (+x, then -y) */
    tex_make(e, 0, 1670, MB_RGBA);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    act(e, 2);
    g->BindTexture(GL_TEXTURE_1D, 1671);
    g->TexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_RGBA, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, row);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_1D);
    act(e, 3);
    g->BindTexture(GL_TEXTURE_CUBE_MAP, 1672);
    g->TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    for (k = 0; k < 6; k++)
        g->TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + (GLenum)k, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, faces[k]);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_CUBE_MAP);
    act(e, 0);
    for (k = 0; k < 2; k++) {
        if (!cell(e, k, &x, &y)) break;
        g->Begin(GL_QUADS);
        for (i = 0; i < 4; i++) {
            int qx = i == 1 || i == 2, qy = i >= 2;
            g->MultiTexCoord2f(GL_TEXTURE0, (GLfloat)qx, (GLfloat)qy);
            g->MultiTexCoord1f(GL_TEXTURE2, (GLfloat)(1 - qx));
            if (k == 0) g->MultiTexCoord3f(GL_TEXTURE3, 1.0f, 0.25f, -0.125f);
            else g->MultiTexCoord3f(GL_TEXTURE3, 0.125f, -1.0f, 0.25f);
            g->Vertex2f((GLfloat)(x + 8 * qx), (GLfloat)(y + 8 * qy));
        }
        g->End();
        for (yy = y; yy < y + 8; yy++)
            for (xx = x; xx < x + 8; xx++) {
                double fx = (xx + 0.5 - x) / 8, fy = (yy + 0.5 - y) / 8;
                const GLubyte *r = row[1 - fx < 0.5 ? 0 : 1], *f = faces[k == 0 ? 0 : 3];
                gls_mt_sample(e, &tx[0], fx, fy, -1, c);
                for (i = 0; i < 4; i++) c[i] = c[i] * r[i] / 255.0 * f[i] / 255.0;
                gls_m_set(e, xx, yy, c, 2);
            }
    }
    /* unit 2 a 3D texture of two slices along r (r constant a cell),
     * beside unit 1's cube map (its own direction); unit 3 off */
    act(e, 3);
    g->Disable(GL_TEXTURE_CUBE_MAP);
    act(e, 2);
    g->Disable(GL_TEXTURE_1D);
    g->BindTexture(GL_TEXTURE_3D, 1673);
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexImage3D(GL_TEXTURE_3D, 0, GL_RGBA, 1, 1, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, slices);
    g->Enable(GL_TEXTURE_3D);
    act(e, 1);
    g->BindTexture(GL_TEXTURE_CUBE_MAP, 1672);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_CUBE_MAP);
    act(e, 0);
    for (k = 0; k < 2; k++) {
        if (!cell(e, 2 + k, &x, &y)) break;
        g->Begin(GL_QUADS);
        for (i = 0; i < 4; i++) {
            int qx = i == 1 || i == 2, qy = i >= 2;
            g->MultiTexCoord2f(GL_TEXTURE0, (GLfloat)qx, (GLfloat)qy);
            g->MultiTexCoord3f(GL_TEXTURE1, -0.25f, 0.125f, k ? -1.0f : 1.0f);   /* +z, then -z */
            g->MultiTexCoord3f(GL_TEXTURE2, 0.5f, 0.5f, k ? 0.75f : 0.25f);
            g->Vertex2f((GLfloat)(x + 8 * qx), (GLfloat)(y + 8 * qy));
        }
        g->End();
        for (yy = y; yy < y + 8; yy++)
            for (xx = x; xx < x + 8; xx++) {
                const GLubyte *f = faces[k ? 5 : 4], *s = slices[k];
                gls_mt_sample(e, &tx[0], (xx + 0.5 - x) / 8, (yy + 0.5 - y) / 8, -1, c);
                for (i = 0; i < 4; i++) c[i] = c[i] * f[i] / 255.0 * s[i] / 255.0;
                gls_m_set(e, xx, yy, c, 2);
            }
    }
    act(e, 1);
    g->Disable(GL_TEXTURE_CUBE_MAP);
    g->BindTexture(GL_TEXTURE_CUBE_MAP, 0);
    act(e, 2);
    g->Disable(GL_TEXTURE_3D);
    g->BindTexture(GL_TEXTURE_3D, 0);
    g->BindTexture(GL_TEXTURE_1D, 0);
    act(e, 3);
    g->BindTexture(GL_TEXTURE_CUBE_MAP, 0);
    all_off(e);
    gls_check(e, "a 1D texture on unit 2, a cube map on unit 3; a 3D texture on unit 2 beside a cube map on unit 1");
    delete_names(e, 1670, 4);
}

/* ------------------------------------------------------------ attrib */

static void s_attrib(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct um u[NU];
    GLint v = 0, b2 = 0, b3 = 0;
    GLfloat ec[4] = { 0, 0, 0, 0 };
    static GLfloat arr[8];
    GLvoid *p = NULL;
    int i, x, y;
    if (!given(e, NU)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    for (i = 0; i < NU; i++) {
        tex_make(e, i, (GLuint)(1680 + i), MB_RGBA);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, i == 3 ? GL_BLEND : GL_MODULATE);
        g->Enable(GL_TEXTURE_2D);
    }
    env_colours(e, NU);
    frag(e);
    memset(u, 0, sizeof u);
    for (i = 0; i < NU; i++) {
        u[i].on = 1;
        u[i].mode = i == 3 ? GL_BLEND : GL_MODULATE;
    }
    u[2].cs = 1;                        /* unit 2 at its current coordinates (GL_CURRENT_BIT) */
    u[2].cst[0] = 0.75;
    u[2].cst[1] = 0.25;
    g->MultiTexCoord2f(GL_TEXTURE2, 0.75f, 0.25f);
    act(e, 3);
    g->PushAttrib(GL_TEXTURE_BIT | GL_ENABLE_BIT | GL_CURRENT_BIT);
    /* everything of units 2 and 3 changed */
    g->BindTexture(GL_TEXTURE_2D, 1680);                /* unit 0's texture */
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, ec);
    act(e, 2);
    g->Disable(GL_TEXTURE_2D);
    g->MultiTexCoord2f(GL_TEXTURE2, 0.25f, 0.75f);
    act(e, 1);
    if (cell(e, 0, &x, &y)) {           /* drawn changed: unit 2 off, unit 3 replaces by unit 0's texture */
        struct um w[NU];
        int xx, yy, k;
        memcpy(w, u, sizeof w);
        w[2].on = 0;
        g->Begin(GL_QUADS);
        for (k = 0; k < 4; k++) {
            int cx = k == 1 || k == 2, cy = k >= 2, j;
            for (j = 0; j < NU; j++)
                if (j != 2) {
                    double s, t;
                    unit_st(j, cx, cy, &s, &t);
                    g->MultiTexCoord2f(GL_TEXTURE0 + (GLenum)j, (GLfloat)s, (GLfloat)t);
                }
            g->Vertex2f((GLfloat)(x + 8 * cx), (GLfloat)(y + 8 * cy));
        }
        g->End();
        for (yy = y; yy < y + 8; yy++)
            for (xx = x; xx < x + 8; xx++) {
                double fx = (xx + 0.5 - x) / 8, fy = (yy + 0.5 - y) / 8, c[4], s, t;
                w[3].on = 0;
                m_frag(e, w, NU, fx, fy, fragc, c);
                unit_st(3, fx, fy, &s, &t);
                gls_mt_sample(e, &tx[0], s, t, -1, c);   /* GL_REPLACE of unit 0's texture at unit 3's coordinates */
                gls_m_set(e, xx, yy, c, 2);
                w[3].on = 1;
            }
    }
    g->PopAttrib();
    g->GetIntegerv(GL_ACTIVE_TEXTURE, &v);
    act(e, 2);
    g->GetIntegerv(GL_TEXTURE_BINDING_2D, &b2);
    act(e, 3);
    g->GetIntegerv(GL_TEXTURE_BINDING_2D, &b3);
    gls_say(e, err(e) == GL_NO_ERROR && v == GL_TEXTURE3 && b2 == 1682 && b3 == 1683, "glPopAttrib",
            "the active unit %x (GL_TEXTURE3), units 2 and 3's bindings %d %d", v, b2, b3);
    act(e, 0);
    if (cell(e, 1, &x, &y)) {           /* drawn as before the push */
        u[2].cs = 1;
        g->Begin(GL_QUADS);
        {
            int k;
            for (k = 0; k < 4; k++) {
                int cx = k == 1 || k == 2, cy = k >= 2, j;
                for (j = 0; j < NU; j++)
                    if (j != 2) {
                        double s, t;
                        unit_st(j, cx, cy, &s, &t);
                        g->MultiTexCoord2f(GL_TEXTURE0 + (GLenum)j, (GLfloat)s, (GLfloat)t);
                    }
                g->Vertex2f((GLfloat)(x + 8 * cx), (GLfloat)(y + 8 * cy));
            }
        }
        g->End();
        m_quad(e, x, y, x + 8, y + 8, u, NU, fragc);
    }
    /* the client state: unit 3's array and the client unit */
    cact(e, 3);
    {
        GLint size0 = 0;
        GLvoid *p0 = NULL;
        GLboolean on0 = g->IsEnabled(GL_TEXTURE_COORD_ARRAY);
        g->GetIntegerv(GL_TEXTURE_COORD_ARRAY_SIZE, &size0);
        g->GetPointerv(GL_TEXTURE_COORD_ARRAY_POINTER, &p0);
    g->PushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
    g->TexCoordPointer(3, GL_FLOAT, 12, arr);
    g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    cact(e, 1);
    g->PopClientAttrib();
    g->GetIntegerv(GL_CLIENT_ACTIVE_TEXTURE, &v);
    g->GetIntegerv(GL_TEXTURE_COORD_ARRAY_SIZE, &b3);
    g->GetPointerv(GL_TEXTURE_COORD_ARRAY_POINTER, &p);
    gls_say(e, err(e) == GL_NO_ERROR && v == GL_TEXTURE3 && g->IsEnabled(GL_TEXTURE_COORD_ARRAY) == on0 && b3 == size0 &&
            p == p0 && b3 != 3 && p != (GLvoid *)arr, "glPopClientAttrib",
            "the client unit %x (GL_TEXTURE3), unit 3's array as pushed (size %d, was %d)", v, b3, size0);
    }
    cact(e, 0);
    all_off(e);
    gls_check(e, "GL_TEXTURE_BIT, GL_ENABLE_BIT and GL_CURRENT_BIT over units 2 and 3");
    delete_names(e, 1680, NU);
}

/* ------------------------------------------------------------ list */

static void s_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat v[8], t3[8];
    struct um u[NU];
    GLuint l;
    int i, k, x, y;
    if (!given(e, NU)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    for (i = 0; i < NU; i++) tex_make(e, i, (GLuint)(1690 + i), i == 2 ? MB_RGB : MB_RGBA);
    act(e, 0);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    frag(e);
    memset(u, 0, sizeof u);
    for (i = 0; i < NU; i++) {
        u[i].on = i != 1;
        u[i].mode = i == 3 ? GL_DECAL : GL_MODULATE;
    }
    l = g->GenLists(2);
    /* a list that sets units 2 and 3 and draws (units 2 and 3's coordinates in it) */
    g->NewList(l, GL_COMPILE);
    g->ActiveTexture(GL_TEXTURE2);
    g->BindTexture(GL_TEXTURE_2D, 1692);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    g->ActiveTexture(GL_TEXTURE3);
    g->BindTexture(GL_TEXTURE_2D, 1693);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_DECAL);
    g->Enable(GL_TEXTURE_2D);
    g->ActiveTexture(GL_TEXTURE0);
    quad(e, 0, 0, 8, 8, u, NU);
    g->EndList();
    gls_expect_error(e, GL_NO_ERROR, "the list compiled");
    act(e, 3);
    g->BindTexture(GL_TEXTURE_2D, 0);   /* the list binds them again */
    act(e, 0);
    for (k = 0; k < 2; k++) {
        if (!cell(e, k, &x, &y)) break;
        g->LoadIdentity();
        g->Translatef((GLfloat)x, (GLfloat)y, 0.0f);
        g->CallList(l);
        m_quad(e, x, y, x + 8, y + 8, u, NU, fragc);
    }
    /* glArrayElement of unit 3's array in a list: compiled with the values
     * the array has at the compile (5.4) */
    for (k = 0; k < 4; k++) {
        int cx = k == 1 || k == 2, cy = k >= 2;
        double s, t;
        v[2 * k] = (GLfloat)(8 * cx);
        v[2 * k + 1] = (GLfloat)(8 * cy);
        unit_st(3, cx, cy, &s, &t);
        t3[2 * k] = (GLfloat)s;
        t3[2 * k + 1] = (GLfloat)t;
    }
    g->VertexPointer(2, GL_FLOAT, 0, v);
    g->EnableClientState(GL_VERTEX_ARRAY);
    cact(e, 3);
    g->TexCoordPointer(2, GL_FLOAT, 0, t3);
    g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    cact(e, 0);
    for (i = 0; i < 3; i++) {           /* units 0 to 2 at constants */
        u[i].cs = 1;
        u[i].cst[0] = 0.25 + 0.5 * (i & 1);
        u[i].cst[1] = 0.25;
        g->MultiTexCoord2f(GL_TEXTURE0 + (GLenum)i, (GLfloat)u[i].cst[0], (GLfloat)u[i].cst[1]);
    }
    g->NewList(l + 1, GL_COMPILE);
    g->Begin(GL_QUADS);
    for (k = 0; k < 4; k++) g->ArrayElement(k);
    g->End();
    g->EndList();
    for (k = 0; k < 8; k++) t3[k] = 0.0f;   /* the array changed after the compile */
    if (cell(e, 2, &x, &y)) {
        g->LoadIdentity();
        g->Translatef((GLfloat)x, (GLfloat)y, 0.0f);
        g->CallList(l + 1);
        m_quad(e, x, y, x + 8, y + 8, u, NU, fragc);
    }
    g->LoadIdentity();
    g->DeleteLists(l, 2);
    cact(e, 3);
    g->DisableClientState(GL_TEXTURE_COORD_ARRAY);
    cact(e, 0);
    g->DisableClientState(GL_VERTEX_ARRAY);
    all_off(e);
    gls_check(e, "a list binding, setting and drawing on units 2 and 3, called twice; glArrayElement of unit 3's array");
    delete_names(e, 1690, NU);
}

/* ------------------------------------------------------------ state */

static void s_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum modes[NU] = { GL_MODULATE, GL_BLEND, GL_ADD, GL_REPLACE };
    static GLfloat arr[NU][16];
    GLint iv[4];
    GLfloat f[16];
    GLvoid *p;
    int i, bad = 0, badc = 0, badr = 0, badg = 0, bada = 0;
    if (!given(e, NU)) return;
    for (i = 0; i < NU; i++) {
        GLfloat ec[4], pl[4];
        act(e, i);
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1700 + i));
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)modes[i]);
        ec[0] = 0.25f * (GLfloat)i; ec[1] = 1; ec[2] = 0.5f; ec[3] = 0;
        g->TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, ec);
        if (i & 1) g->Enable(GL_TEXTURE_2D);
        g->MultiTexCoord4f(GL_TEXTURE0 + (GLenum)i, (GLfloat)i, (GLfloat)(i + 1), 0.5f, 1.0f);
        g->TexGeni(GL_T, GL_TEXTURE_GEN_MODE, i == 2 ? GL_SPHERE_MAP : GL_OBJECT_LINEAR);
        pl[0] = (GLfloat)i; pl[1] = 2; pl[2] = 3; pl[3] = 4;
        g->TexGenfv(GL_T, GL_OBJECT_PLANE, pl);
        if (i == 2) g->Enable(GL_TEXTURE_GEN_T);
        g->MatrixMode(GL_TEXTURE);
        g->LoadIdentity();
        g->Translatef(0.0f, 0.0f, (GLfloat)i);
        if (i == 3) g->PushMatrix();
        g->MatrixMode(GL_MODELVIEW);
        cact(e, i);
        g->TexCoordPointer(i + 1, i == 2 ? GL_SHORT : GL_FLOAT, 4 * i, arr[i]);
        if (i >= 2) g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    }
    for (i = 0; i < NU; i++) {
        act(e, i);
        cact(e, i);
        g->GetIntegerv(GL_TEXTURE_BINDING_2D, iv);
        if (iv[0] != (GLint)(1700 + i)) bad++;
        g->GetTexEnviv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, iv);
        if (iv[0] != (GLint)modes[i]) bad++;
        g->GetTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, f);
        if (f[0] != 0.25f * (GLfloat)i || f[1] != 1 || f[2] != 0.5f || f[3] != 0) bad++;
        if (g->IsEnabled(GL_TEXTURE_2D) != ((i & 1) ? GL_TRUE : GL_FALSE)) bad++;
        g->GetFloatv(GL_CURRENT_TEXTURE_COORDS, f);
        if (f[0] != (GLfloat)i || f[1] != (GLfloat)(i + 1) || f[2] != 0.5f || f[3] != 1) badc++;
        g->GetTexGeniv(GL_T, GL_TEXTURE_GEN_MODE, iv);
        if (iv[0] != (GLint)(i == 2 ? GL_SPHERE_MAP : GL_OBJECT_LINEAR)) badg++;
        g->GetTexGenfv(GL_T, GL_OBJECT_PLANE, f);
        if (f[0] != (GLfloat)i || f[1] != 2 || f[2] != 3 || f[3] != 4) badg++;
        if (g->IsEnabled(GL_TEXTURE_GEN_T) != (i == 2 ? GL_TRUE : GL_FALSE)) badg++;
        g->GetFloatv(GL_TEXTURE_MATRIX, f);
        if (f[14] != (GLfloat)i) badg++;
        g->GetIntegerv(GL_TEXTURE_STACK_DEPTH, iv);
        if (iv[0] != (i == 3 ? 2 : 1)) badg++;
        g->GetIntegerv(GL_TEXTURE_COORD_ARRAY_SIZE, iv);
        if (iv[0] != i + 1) bada++;
        g->GetIntegerv(GL_TEXTURE_COORD_ARRAY_TYPE, iv);
        if (iv[0] != (GLint)(i == 2 ? GL_SHORT : GL_FLOAT)) bada++;
        g->GetIntegerv(GL_TEXTURE_COORD_ARRAY_STRIDE, iv);
        if (iv[0] != 4 * i) bada++;
        p = NULL;
        g->GetPointerv(GL_TEXTURE_COORD_ARRAY_POINTER, &p);
        if (p != (GLvoid *)arr[i]) bada++;
        if (g->IsEnabled(GL_TEXTURE_COORD_ARRAY) != (i >= 2 ? GL_TRUE : GL_FALSE)) bada++;
    }
    gls_say(e, !bad && err(e) == GL_NO_ERROR, "the units' bindings, environments and enables", "%d wrong", bad);
    gls_say(e, !badc, "GL_CURRENT_TEXTURE_COORDS", "each unit's: %d wrong", badc);
    gls_say(e, !badg, "the units' generation, texture matrices and stack depths", "%d wrong", badg);
    gls_say(e, !bada, "the units' coordinate arrays", "%d wrong", bada);
    /* the raster position: each unit's coordinates through its matrix (r + i),
     * unit 2's sphere map off */
    act(e, 2);
    g->Disable(GL_TEXTURE_GEN_T);
    g->RasterPos2f(1.0f, 1.0f);
    for (i = 0; i < NU; i++) {
        act(e, i);
        g->GetFloatv(GL_CURRENT_RASTER_TEXTURE_COORDS, f);
        if (f[0] != (GLfloat)i || f[1] != (GLfloat)(i + 1) || f[2] != 0.5f + (GLfloat)i || f[3] != 1) badr++;
    }
    gls_say(e, !badr && err(e) == GL_NO_ERROR, "GL_CURRENT_RASTER_TEXTURE_COORDS",
            "each unit's coordinates through its texture matrix: %d wrong", badr);
    for (i = 0; i < NU; i++) {
        GLfloat pl[4] = { 0, 1, 0, 0 };
        act(e, i);
        cact(e, i);
        g->DisableClientState(GL_TEXTURE_COORD_ARRAY);
        g->TexCoordPointer(4, GL_FLOAT, 0, NULL);
        g->Disable(GL_TEXTURE_GEN_T);
        g->TexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
        g->TexGenfv(GL_T, GL_OBJECT_PLANE, pl);
        g->MatrixMode(GL_TEXTURE);
        if (i == 3) g->PopMatrix();
        g->LoadIdentity();
        g->MatrixMode(GL_MODELVIEW);
        g->MultiTexCoord4f(GL_TEXTURE0 + (GLenum)i, 0, 0, 0, 1);
        g->BindTexture(GL_TEXTURE_2D, 0);
        pl[0] = pl[1] = pl[2] = pl[3] = 0;
        g->TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, pl);
    }
    cact(e, 0);
    all_off(e);
}

/* ------------------------------------------------------------ feedback */

static void s_feedback(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat buf[64];
    GLint n;
    int i, ok;
    if (!given(e, NU)) return;
    for (i = 0; i < NU; i++) {
        tex_make(e, i, (GLuint)(1710 + i), MB_RGBA);
        g->Enable(GL_TEXTURE_2D);
        g->MultiTexCoord4f(GL_TEXTURE0 + (GLenum)i, 0.125f + (GLfloat)i, 0.25f, 0.5f * (GLfloat)i, 1.0f);
    }
    act(e, 0);
    g->FeedbackBuffer(64, GL_3D_COLOR_TEXTURE, buf);
    g->RenderMode(GL_FEEDBACK);
    g->Begin(GL_POINTS);
    g->Vertex2f(10.5f, 12.5f);
    g->End();
    n = g->RenderMode(GL_RENDER);
    /* GL_POINT_TOKEN, x, y, z, r, g, b, a, s, t, r, q: unit 0's */
    ok = n == 12 && (GLint)buf[0] == GL_POINT_TOKEN && buf[1] > 10.49f && buf[1] < 10.51f && buf[2] > 12.49f &&
         buf[2] < 12.51f && buf[8] == 0.125f && buf[9] == 0.25f && buf[10] == 0.0f && buf[11] == 1.0f;
    gls_say(e, ok && err(e) == GL_NO_ERROR, "GL_3D_COLOR_TEXTURE", "%d values, the coordinates in 1024ths (%d %d %d %d): "
            "unit 0's (128 256 0 1024) with four units on", n, n >= 12 ? (int)(buf[8] * 1024) : 0,
            n >= 12 ? (int)(buf[9] * 1024) : 0, n >= 12 ? (int)(buf[10] * 1024) : 0, n >= 12 ? (int)(buf[11] * 1024) : 0);
    for (i = 0; i < NU; i++) g->MultiTexCoord4f(GL_TEXTURE0 + (GLenum)i, 0, 0, 0, 1);
    all_off(e);
    delete_names(e, 1710, NU);
}

const struct gls_scene gls_scenes_tex4[] = {
    { "tex4", "units", s_units },
    { "tex4", "env", s_env },
    { "tex4", "combine", s_combine },
    { "tex4", "texgen", s_texgen },
    { "tex4", "texmat", s_texmat },
    { "tex4", "arrays", s_arrays },
    { "tex4", "immediate", s_immediate },
    { "tex4", "targets", s_targets },
    { "tex4", "attrib", s_attrib },
    { "tex4", "list", s_list },
    { "tex4", "state", s_state },
    { "tex4", "feedback", s_feedback },
    { NULL, NULL, NULL },
};

/* every unit the scenes reach back at its initial state (tables 6.5,
 * 6.14, 6.15-6.17, 6.6): scenes.c's reset has units 0 and 1's enables,
 * bindings and modes; here the rest of units 0 to 3 */
void gls_reset_tex4(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat zero[4] = { 0, 0, 0, 0 };
    int i, n;
    if (!entries(e)) return;
    n = units_of(e);
    for (i = 0; i < NU && i < n; i++) {
        act(e, i);
        g->Disable(GL_TEXTURE_2D);
        g->Disable(GL_TEXTURE_1D);
        g->Disable(GL_TEXTURE_3D);
        g->Disable(GL_TEXTURE_CUBE_MAP);
        g->Disable(GL_TEXTURE_GEN_S);
        g->Disable(GL_TEXTURE_GEN_T);
        g->Disable(GL_TEXTURE_GEN_R);
        g->Disable(GL_TEXTURE_GEN_Q);
        g->BindTexture(GL_TEXTURE_2D, 0);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        g->TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, zero);
        g->MatrixMode(GL_TEXTURE);
        g->LoadIdentity();
        g->MatrixMode(GL_MODELVIEW);
        g->MultiTexCoord4f(GL_TEXTURE0 + (GLenum)i, 0, 0, 0, 1);
        cact(e, i);
        g->DisableClientState(GL_TEXTURE_COORD_ARRAY);
    }
    if (n > 0) {
        act(e, 0);
        cact(e, 0);
    }
}
