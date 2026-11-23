/* SPDX-License-Identifier: MIT */
/*
 * scenes_tex13.c - the scenes of GL 1.3's texture features with hardware
 * (docs/history/plans/gl13-plan.md WP7, section 5; GL 1.3 3.8.4, 3.8.5, 3.8.7,
 * 3.8.12): `tex13` (dot3-rgb, dot3-rgba, dot3-scale, dot3-unit1,
 * dot3-errors; border-2d, border-colours, border-mip, border-3d,
 * border-1d, border-cube, border-clampspec, border-state). Written against the GL API
 * and judged against GL's rules (scenes_int.h).
 *
 * Each runs where its feature is taken: GL 1.3 or its ARB row
 * (GL_ARB_texture_env_dot3, GL_ARB_texture_border_clamp: the same code,
 * gl-gpu takes the pending rows under GL_OPT_EXT_TEST). A feature refused
 * while GL 1.3 is in force or its name is in GL_EXTENSIONS is a FAIL;
 * refused otherwise, "not offered" and no check.
 *
 * The models: GL 1.3's combine functions (3.8.12, tables 3.24-3.26) with
 * the dot3 ones, the texture source colours of table 3.21, and for the
 * border clamp the 2D model of scenes.c (gls_mt_*: GL_CLAMP_TO_BORDER
 * takes the border colour outside, 3.8.5, 3.8.7) and a 3D one here with
 * its weights (8-bit fractions on each axis, as the 2D model and
 * scenes_tex3d.c). The border colour is the model's RGBA: a texture keeps
 * the components its base format has of it (3.8.7: "interpreted to match
 * the texture's internal format in a manner consistent with table 3.15").
 */
#include "scenes_int.h"
#include <string.h>                     /* memcpy, memset, memcmp: hal32/crt.c in gltest */

/* ------------------------------------------------------------ what is offered */

static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

/* is `name` a word of GL_EXTENSIONS (compared as it is walked: gltest
 * has no strlen) */
static int ext_named(struct gls *e, const char *name)
{
    const char *s = (const char *)e->gl.GetString(GL_EXTENSIONS);
    unsigned i;
    if (!s) return 0;
    while (*s) {
        while (*s == ' ') s++;
        for (i = 0; s[i] && s[i] != ' ' && s[i] == name[i]; i++) {
        }
        if ((!s[i] || s[i] == ' ') && !name[i]) return 1;
        while (*s && *s != ' ') s++;
    }
    return 0;
}

/* a feature GL 1.3 and its ARB row reach: taken; refused where GL 1.3 is
 * in force or the row is reported, FAIL; refused else, not offered */
static int offered(struct gls *e, int taken, const char *ext)
{
    if (taken) return 1;
    if (e->core >= 13 || ext_named(e, ext)) {
        gls_say(e, 0, ext, "refused while GL %d.%d is in force (or the name reported)", e->core / 10, e->core % 10);
        return 0;
    }
    gls_note(e, "not offered: neither GL 1.3 nor %s", ext);
    return 0;
}

static int dot3_given(struct gls *e)
{
    GLenum r;
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DOT3_RGB);
    r = err(e);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
    err(e);
    return offered(e, r == GL_NO_ERROR, "GL_ARB_texture_env_dot3");
}

static int border_given(struct gls *e)
{
    GLuint t = 1399;
    GLenum r;
    e->gl.BindTexture(GL_TEXTURE_2D, t);
    e->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    r = err(e);
    e->gl.BindTexture(GL_TEXTURE_2D, 0);
    e->gl.DeleteTextures(1, &t);
    return offered(e, r == GL_NO_ERROR, "GL_ARB_texture_border_clamp");
}

static int mtex_given(struct gls *e)
{
    if (e->ext.ActiveTextureARB && e->ext.MultiTexCoord2fARB) return 1;
    gls_say(e, 0, "glActiveTextureARB, glMultiTexCoord2fARB", "not given: GL_ARB_multitexture is reported");
    return 0;
}

/* ------------------------------------------------------------ the combine model (3.8.12) */

/* a unit's combine environment: [0] the RGB function, [1] the alpha one */
struct c13 {
    GLenum func[2], src[2][3], op[2][3];
    int scale[2];
};

/* the initial sources and operands (3.8.12's last paragraph) under the two functions */
static void c13_init(struct c13 *c, GLenum rgb, GLenum alpha)
{
    int al;
    c->func[0] = rgb;
    c->func[1] = alpha;
    for (al = 0; al < 2; al++) {
        c->src[al][0] = GL_TEXTURE;
        c->src[al][1] = GL_PREVIOUS;
        c->src[al][2] = GL_CONSTANT;
        c->op[al][0] = c->op[al][1] = al ? GL_SRC_ALPHA : GL_SRC_COLOR;
        c->op[al][2] = GL_SRC_ALPHA;
        c->scale[al] = 1;
    }
}

/* on the active unit */
static void c13_set(struct gls *e, const struct c13 *c)
{
    const struct gls_gl *g = &e->gl;
    int al, n;
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    for (al = 0; al < 2; al++) {
        g->TexEnvi(GL_TEXTURE_ENV, al ? GL_COMBINE_ALPHA : GL_COMBINE_RGB, (GLint)c->func[al]);
        g->TexEnvf(GL_TEXTURE_ENV, al ? GL_ALPHA_SCALE : GL_RGB_SCALE, (GLfloat)c->scale[al]);
        for (n = 0; n < 3; n++) {
            g->TexEnvi(GL_TEXTURE_ENV, (GLenum)((al ? GL_SOURCE0_ALPHA : GL_SOURCE0_RGB) + n), (GLint)c->src[al][n]);
            g->TexEnvi(GL_TEXTURE_ENV, (GLenum)((al ? GL_OPERAND0_ALPHA : GL_OPERAND0_RGB) + n), (GLint)c->op[al][n]);
        }
    }
}

/* table 3.21: the texture source colour (Cs, As) of a sample of base
 * `base` from the 2D model's components (L and I in [0], A in [3]) */
static void src_colour(int base, const double *t, double *o)
{
    if (base == MB_A) { o[0] = o[1] = o[2] = 0; o[3] = t[3]; }
    else if (base == MB_L) { o[0] = o[1] = o[2] = t[0]; o[3] = 1; }
    else if (base == MB_LA) { o[0] = o[1] = o[2] = t[0]; o[3] = t[3]; }
    else if (base == MB_I) { o[0] = o[1] = o[2] = o[3] = t[0]; }
    else { o[0] = t[0]; o[1] = t[1]; o[2] = t[2]; o[3] = base == MB_RGB ? 1 : t[3]; }
}

static double clamp01(double v)
{
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

static int is_dot3(GLenum f)
{
    return f == GL_DOT3_RGB || f == GL_DOT3_RGBA;
}

/* The unit's result by 3.8.12: Arg n from SOURCEn and OPERANDn (tables
 * 3.25, 3.26), the function of table 3.24 (the dot3 ones: 4 ((Arg0r -
 * 0.5)(Arg1r - 0.5) + (Arg0g - 0.5)(Arg1g - 0.5) + (Arg0b - 0.5)(Arg1b -
 * 0.5)) into each of R, G, B, and A for DOT3_RGBA, whose alpha function is
 * ignored), the RGB and the alpha result times RGB_SCALE and ALPHA_SCALE
 * ("respectively"), clamped to [0, 1]. tex: the unit's source colour, cc
 * its constant, prim the primary colour, prev the previous unit's result */
static void m_c13(const struct c13 *c, const double *tex, const double *cc, const double *prim, const double *prev,
                  double *o)
{
    double a[2][3][4], v;
    int al, n, k;
    for (al = 0; al < 2; al++)
        for (n = 0; n < 3; n++) {
            GLenum s = c->src[al][n], op = c->op[al][n];
            const double *col = s == GL_TEXTURE ? tex : s == GL_CONSTANT ? cc : s == GL_PRIMARY_COLOR ? prim : prev;
            for (k = 0; k < 4; k++) {
                v = op == GL_SRC_COLOR || op == GL_ONE_MINUS_SRC_COLOR ? col[k] : col[3];
                a[al][n][k] = op == GL_ONE_MINUS_SRC_COLOR || op == GL_ONE_MINUS_SRC_ALPHA ? 1 - v : v;
            }
        }
    for (k = 0; k < 4; k++) {
        GLenum f;
        al = k == 3;
        f = c->func[al];
        if (is_dot3(c->func[0]) && (k < 3 || c->func[0] == GL_DOT3_RGBA)) {
            v = 4 * ((a[0][0][0] - 0.5) * (a[0][1][0] - 0.5) + (a[0][0][1] - 0.5) * (a[0][1][1] - 0.5) +
                     (a[0][0][2] - 0.5) * (a[0][1][2] - 0.5));
        } else {
            const double *x = a[al][0], *y = a[al][1], *z = a[al][2];
            switch (f) {
            case GL_REPLACE: v = x[k]; break;
            case GL_MODULATE: v = x[k] * y[k]; break;
            case GL_ADD: v = x[k] + y[k]; break;
            case GL_ADD_SIGNED: v = x[k] + y[k] - 0.5; break;
            case GL_SUBTRACT: v = x[k] - y[k]; break;
            default: v = x[k] * z[k] + y[k] * (1 - z[k]); break;    /* GL_INTERPOLATE */
            }
        }
        o[k] = clamp01(v * c->scale[al]);
    }
}

static void set_cc(struct gls *e, const double *cc)
{
    GLfloat f[4];
    int k;
    for (k = 0; k < 4; k++) f[k] = (GLfloat)cc[k];
    e->gl.TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, f);
}

static const double prim13[4] = { 191 / 255.0, 64 / 255.0, 128 / 255.0, 102 / 255.0 };
static const double zero4[4] = { 0, 0, 0, 0 };
static const int bg13[4] = { 64, 128, 32, 64 };

/* the units' textures: 2 x 2, nearest, sampled across a cell */
static struct mt tx0, tx1;

/* bytes (R, G, B, A) of a 2 x 2 texture into model t and texture `name` of
 * internal format `internal` (an RGBA image: table 3.15 keeps the base's
 * components; the model keeps them as scenes.c's: L and I in [0], A in [3]) */
static void tex2(struct gls *e, struct mt *t, GLuint name, int base, GLint internal, const unsigned char (*b)[4])
{
    int j, k;
    gls_mt_init(t, 2, 2, base);
    t->minf = t->magf = GL_NEAREST;
    for (j = 0; j < 4; j++)
        for (k = 0; k < 4; k++) t->tx[0][j * 4 + k] = b[j][k];
    e->gl.BindTexture(GL_TEXTURE_2D, name);
    gls_tex_params(e, t);
    gls_tex_upload(e, t, 0, internal, GL_RGBA);
}

/* "normal map" texels (around 0.5 a component and away from it) */
static const unsigned char nrm[4][4] = { { 255, 128, 128, 200 }, { 128, 224, 96, 64 }, { 64, 128, 240, 255 },
                                         { 180, 90, 200, 128 } };
/* close to 0.5: a dot product small enough that the scales show */
static const unsigned char nrm_small[4][4] = { { 160, 100, 150, 60 }, { 110, 150, 140, 90 }, { 145, 120, 100, 40 },
                                               { 100, 110, 160, 120 } };
static const double light13[6][4] = {
    { 191 / 255.0, 128 / 255.0, 64 / 255.0, 153 / 255.0 }, { 128 / 255.0, 128 / 255.0, 255 / 255.0, 77 / 255.0 },
    { 255 / 255.0, 0 / 255.0, 128 / 255.0, 230 / 255.0 }, { 51 / 255.0, 204 / 255.0, 153 / 255.0, 26 / 255.0 },
    { 166 / 255.0, 102 / 255.0, 153 / 255.0, 128 / 255.0 }, { 100 / 255.0, 150 / 255.0, 140 / 255.0, 180 / 255.0 } };

/* where cell k of a 5-pixel grid lies; 0 when it does not fit */
static int cell_at(const struct gls *e, unsigned k, int *x, int *y)
{
    unsigned per = (unsigned)((e->w - 1) / 5);
    *x = 1 + (int)(k % per) * 5;
    *y = 1 + (int)(k / per) * 5;
    return *y + 4 <= e->h;
}

/* One cell of 4 x 4 pixels at (x, y): unit 0 samples tx0 across it under
 * u0 (NULL: GL 1.1's GL_MODULATE) with constant cc0, unit 1 (u1 not NULL;
 * enabled by the caller) tx1 at the same coordinates under u1 with cc1;
 * the primary colour prim13. Drawn and modelled; bg not NULL: blended by
 * its alpha over that stored colour. */
static void cell(struct gls *e, int x, int y, const struct c13 *u0, const double *cc0, const struct c13 *u1,
                 const double *cc1, const int *bg)
{
    const struct gls_gl *g = &e->gl;
    int xx, yy, k;
    if (u0) c13_set(e, u0);
    else g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    set_cc(e, cc0);
    if (u1) {
        gl_pfn_MultiTexCoord2fARB mt2 = e->ext.MultiTexCoord2fARB;
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        c13_set(e, u1);
        set_cc(e, cc1);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        g->Begin(GL_QUADS);
        mt2(GL_TEXTURE0_ARB, 0, 0); mt2(GL_TEXTURE1_ARB, 0, 0); g->Vertex2f((GLfloat)x, (GLfloat)y);
        mt2(GL_TEXTURE0_ARB, 1, 0); mt2(GL_TEXTURE1_ARB, 1, 0); g->Vertex2f((GLfloat)(x + 4), (GLfloat)y);
        mt2(GL_TEXTURE0_ARB, 1, 1); mt2(GL_TEXTURE1_ARB, 1, 1); g->Vertex2f((GLfloat)(x + 4), (GLfloat)(y + 4));
        mt2(GL_TEXTURE0_ARB, 0, 1); mt2(GL_TEXTURE1_ARB, 0, 1); g->Vertex2f((GLfloat)x, (GLfloat)(y + 4));
        g->End();
    } else {
        gls_tquad(e, x, y, x + 4, y + 4, 0, 0, 1, 1);
    }
    for (yy = y; yy < y + 4; yy++)
        for (xx = x; xx < x + 4; xx++) {
            double fx = (xx + 0.5 - x) / 4, fy = (yy + 0.5 - y) / 4, t[4], s0[4], s1[4], c0[4], c1[4], o[4];
            gls_mt_sample(e, &tx0, fx, fy, -1, t);
            src_colour(tx0.base, t, s0);
            if (u0) {
                m_c13(u0, s0, cc0, prim13, prim13, c0);
            } else {
                for (k = 0; k < 4; k++) c0[k] = prim13[k] * s0[k];
            }
            if (u1) {
                gls_mt_sample(e, &tx1, fx, fy, -1, t);
                src_colour(tx1.base, t, s1);
                m_c13(u1, s1, cc1, prim13, c0, c1);
            } else {
                memcpy(c1, c0, sizeof c1);
            }
            if (bg) gls_m_over(e, c1, bg, o);
            else memcpy(o, c1, sizeof o);
            gls_m_set(e, xx, yy, o, 2);
        }
}

static void pass_begin(struct gls *e, int pass)
{
    gls_clear_to(e, bg13[0], bg13[1], bg13[2], bg13[3]);
    e->gl.Color4f((GLfloat)prim13[0], (GLfloat)prim13[1], (GLfloat)prim13[2], (GLfloat)prim13[3]);
    if (pass) {
        e->gl.Enable(GL_BLEND);
        e->gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
}

static void units_off(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    if (e->ext.ActiveTextureARB) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        g->Disable(GL_TEXTURE_2D);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    }
    g->Disable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Disable(GL_BLEND);
}

/* the RGB arguments a dot3 cell takes: the normal map against a constant
 * "light", against the primary colour, through the operands, and the
 * previous colour against the texture's complement */
static void dot3_args(struct c13 *c, unsigned v)
{
    static const GLenum s[4][2] = { { GL_TEXTURE, GL_CONSTANT }, { GL_TEXTURE, GL_PRIMARY_COLOR },
                                    { GL_CONSTANT, GL_TEXTURE }, { GL_PREVIOUS, GL_TEXTURE } };
    static const GLenum o[4][2] = { { GL_SRC_COLOR, GL_SRC_COLOR }, { GL_SRC_COLOR, GL_SRC_COLOR },
                                    { GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA }, { GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR } };
    c->src[0][0] = s[v][0]; c->op[0][0] = o[v][0];
    c->src[0][1] = s[v][1]; c->op[0][1] = o[v][1];
}

static const GLenum alpha_fn[6] = { GL_REPLACE, GL_MODULATE, GL_ADD, GL_ADD_SIGNED, GL_INTERPOLATE, GL_SUBTRACT };

/* GL_DOT3_RGB (3.8.12, table 3.24): the dot product into R, G and B, the
 * alpha by GL_COMBINE_ALPHA's function as set; four pairs of arguments
 * under six alpha functions and four constants, drawn plain and blended by
 * its alpha */
static void s_dot3_rgb(struct gls *e)
{
    unsigned v, f, l, k;
    int pass;
    if (!dot3_given(e)) return;
    for (pass = 0; pass < 2; pass++) {
        pass_begin(e, pass);
        tex2(e, &tx0, 1300, MB_RGBA, GL_RGBA, nrm);
        e->gl.Enable(GL_TEXTURE_2D);
        k = 0;
        for (v = 0; v < 4; v++)
            for (f = 0; f < 6; f++)
                for (l = 0; l < 4; l++) {
                    struct c13 c;
                    int x, y;
                    if (!cell_at(e, k++, &x, &y)) continue;
                    c13_init(&c, GL_DOT3_RGB, alpha_fn[f]);
                    dot3_args(&c, v);
                    c.src[1][1] = l & 1 ? GL_PRIMARY_COLOR : GL_PREVIOUS;
                    cell(e, x, y, &c, light13[(l + v) % 6], NULL, NULL, pass ? bg13 : NULL);
                }
        units_off(e);
        gls_check(e, pass ? "GL_DOT3_RGB: 4 argument pairs, 6 alpha functions, 4 constants, blended by its alpha"
                          : "GL_DOT3_RGB: 4 argument pairs, 6 alpha functions, 4 constants");
    }
    {
        GLuint t = 1300;
        e->gl.DeleteTextures(1, &t);
    }
}

/* GL_DOT3_RGBA: the dot product into all four components, GL_COMBINE_ALPHA's
 * function ignored ("The result generated from COMBINE_ALPHA is ignored
 * for DOT3_RGBA", table 3.24) whatever it is */
static void s_dot3_rgba(struct gls *e)
{
    unsigned v, f, l, k;
    int pass;
    if (!dot3_given(e)) return;
    for (pass = 0; pass < 2; pass++) {
        pass_begin(e, pass);
        tex2(e, &tx0, 1301, MB_RGBA, GL_RGBA, nrm);
        e->gl.Enable(GL_TEXTURE_2D);
        k = 0;
        for (v = 0; v < 4; v++)
            for (f = 0; f < 6; f++)
                for (l = 0; l < 2; l++) {
                    struct c13 c;
                    int x, y;
                    if (!cell_at(e, k++, &x, &y)) continue;
                    c13_init(&c, GL_DOT3_RGBA, alpha_fn[f]);
                    dot3_args(&c, v);
                    c.src[1][0] = l ? GL_CONSTANT : GL_TEXTURE;
                    cell(e, x, y, &c, light13[(2 * l + v + f) % 6], NULL, NULL, pass ? bg13 : NULL);
                }
        units_off(e);
        gls_check(e, pass ? "GL_DOT3_RGBA: 4 argument pairs, the alpha function ignored, blended by its alpha"
                          : "GL_DOT3_RGBA: 4 argument pairs, the alpha function ignored");
    }
    {
        GLuint t = 1301;
        e->gl.DeleteTextures(1, &t);
    }
}

/* the scales (3.8.12: "The RGB and ALPHA results of the texture function
 * are then multiplied by the values of RGB_SCALE and ALPHA_SCALE,
 * respectively"): both functions at every pair of RGB_SCALE and
 * ALPHA_SCALE over texels and constants close to 0.5, where the products
 * stay below 1; GL_DOT3_RGBA's alpha (the dot product) at ALPHA_SCALE, as
 * Mesa's ff_fragment_shader.c has it (only GL_EXT_texture_env_dot3, not
 * offered, drops the scales) */
static void s_dot3_scale(struct gls *e)
{
    unsigned f, rs, as, l, k;
    int pass;
    if (!dot3_given(e)) return;
    for (pass = 0; pass < 2; pass++) {
        pass_begin(e, pass);
        tex2(e, &tx0, 1302, MB_RGBA, GL_RGBA, nrm_small);
        e->gl.Enable(GL_TEXTURE_2D);
        k = 0;
        for (f = 0; f < 2; f++)
            for (rs = 0; rs < 3; rs++)
                for (as = 0; as < 3; as++)
                    for (l = 0; l < 3; l++) {
                        struct c13 c;
                        int x, y;
                        if (!cell_at(e, k++, &x, &y)) continue;
                        c13_init(&c, f ? GL_DOT3_RGBA : GL_DOT3_RGB, GL_MODULATE);
                        c.src[0][1] = l == 2 ? GL_PRIMARY_COLOR : GL_CONSTANT;
                        c.src[1][1] = GL_CONSTANT;
                        c.scale[0] = 1 << rs;
                        c.scale[1] = 1 << as;
                        cell(e, x, y, &c, light13[3 + l], NULL, NULL, pass ? bg13 : NULL);
                    }
        units_off(e);
        gls_check(e, pass ? "GL_DOT3_RGB and GL_DOT3_RGBA at RGB_SCALE and ALPHA_SCALE 1, 2, 4, blended by its alpha"
                          : "GL_DOT3_RGB and GL_DOT3_RGBA at RGB_SCALE and ALPHA_SCALE 1, 2, 4");
    }
    {
        GLuint t = 1302;
        e->gl.DeleteTextures(1, &t);
    }
}

/* dot3 on the second unit and before it: unit 1's DOT3_RGB of the
 * previous result and its texture over unit 0's GL_MODULATE; unit 1's
 * DOT3_RGBA of its texture and its constant over a combine on unit 0;
 * unit 0's DOT3_RGBA under unit 1's modulation; both units dot3 */
static void s_dot3_unit1(struct gls *e)
{
    unsigned v, l, k;
    int pass;
    if (!dot3_given(e) || !mtex_given(e)) return;
    for (pass = 0; pass < 2; pass++) {
        pass_begin(e, pass);
        tex2(e, &tx0, 1303, MB_RGBA, GL_RGBA, nrm);
        e->gl.Enable(GL_TEXTURE_2D);
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        tex2(e, &tx1, 1304, MB_RGB, GL_RGB, nrm_small);
        e->gl.Enable(GL_TEXTURE_2D);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        k = 0;
        for (v = 0; v < 4; v++)
            for (l = 0; l < 6; l++) {
                struct c13 c0, c1;
                const struct c13 *u0 = &c0;
                int x, y;
                if (!cell_at(e, k++, &x, &y)) continue;
                c13_init(&c0, GL_REPLACE, GL_REPLACE);
                c13_init(&c1, GL_MODULATE, GL_MODULATE);
                if (v == 0) {                   /* unit 0 GL 1.1's GL_MODULATE */
                    u0 = NULL;
                    c13_init(&c1, GL_DOT3_RGB, GL_REPLACE);
                    c1.src[0][0] = GL_PREVIOUS;
                    c1.src[0][1] = GL_TEXTURE;
                    c1.src[1][0] = GL_PREVIOUS;
                } else if (v == 1) {
                    c13_init(&c1, GL_DOT3_RGBA, GL_REPLACE);
                    c1.src[0][1] = GL_CONSTANT;
                    c1.scale[0] = 2;
                } else if (v == 2) {
                    c13_init(&c0, GL_DOT3_RGBA, GL_ADD);
                    c0.src[0][1] = GL_CONSTANT;
                    c1.src[0][1] = GL_PREVIOUS;
                    c1.src[1][1] = GL_PREVIOUS;
                } else {
                    c13_init(&c0, GL_DOT3_RGB, GL_MODULATE);
                    c0.src[0][1] = GL_PRIMARY_COLOR;
                    c13_init(&c1, GL_DOT3_RGBA, GL_SUBTRACT);
                    c1.src[0][0] = GL_PREVIOUS;
                    c1.src[0][1] = GL_CONSTANT;
                }
                cell(e, x, y, u0, light13[l], &c1, light13[(l + 3) % 6], pass ? bg13 : NULL);
            }
        units_off(e);
        gls_check(e, pass ? "dot3 on unit 1 and on unit 0 before another unit, blended by its alpha"
                          : "dot3 on unit 1 and on unit 0 before another unit");
    }
    {
        GLuint t[2] = { 1303, 1304 };
        e->gl.DeleteTextures(2, t);
    }
}

static GLint env_i(struct gls *e, GLenum pname)
{
    GLint v = -1;
    e->gl.GetTexEnviv(GL_TEXTURE_ENV, pname, &v);
    return v;
}

/* the state: both functions as GL_COMBINE_RGB's in each form of
 * glTexEnv, read back; as GL_COMBINE_ALPHA's GL_INVALID_ENUM with the
 * state kept (table 3.24 lists them for RGB only); each unit its own;
 * GL_TEXTURE_BIT pushes and pops it; a display list sets it when called
 * and raises the alpha's error then */
static void s_dot3_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint list;
    GLint iv;
    GLfloat fv;
    if (!dot3_given(e)) return;
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DOT3_RGB);
    gls_say(e, err(e) == GL_NO_ERROR && env_i(e, GL_COMBINE_RGB) == GL_DOT3_RGB, "glTexEnvi GL_DOT3_RGB",
            "GL_COMBINE_RGB %x", (unsigned)env_i(e, GL_COMBINE_RGB));
    g->TexEnvf(GL_TEXTURE_ENV, GL_COMBINE_RGB, (GLfloat)GL_DOT3_RGBA);
    fv = 0;
    g->GetTexEnvfv(GL_TEXTURE_ENV, GL_COMBINE_RGB, &fv);
    gls_say(e, err(e) == GL_NO_ERROR && fv == (GLfloat)GL_DOT3_RGBA, "glTexEnvf GL_DOT3_RGBA", "GL_COMBINE_RGB %x",
            (unsigned)fv);
    iv = GL_DOT3_RGB;
    g->TexEnviv(GL_TEXTURE_ENV, GL_COMBINE_RGB, &iv);
    gls_say(e, err(e) == GL_NO_ERROR && env_i(e, GL_COMBINE_RGB) == GL_DOT3_RGB, "glTexEnviv GL_DOT3_RGB",
            "GL_COMBINE_RGB %x", (unsigned)env_i(e, GL_COMBINE_RGB));
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_SUBTRACT);
    err(e);
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_DOT3_RGB);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_DOT3_RGB as GL_COMBINE_ALPHA");
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_DOT3_RGBA);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_DOT3_RGBA as GL_COMBINE_ALPHA");
    gls_say(e, env_i(e, GL_COMBINE_ALPHA) == GL_SUBTRACT, "GL_COMBINE_ALPHA after the errors", "%x",
            (unsigned)env_i(e, GL_COMBINE_ALPHA));
    /* push and pop */
    g->PushAttrib(GL_TEXTURE_BIT);
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DOT3_RGBA);
    g->PopAttrib();
    gls_say(e, err(e) == GL_NO_ERROR && env_i(e, GL_COMBINE_RGB) == GL_DOT3_RGB, "GL_TEXTURE_BIT pushed and popped",
            "GL_COMBINE_RGB %x", (unsigned)env_i(e, GL_COMBINE_RGB));
    /* a list: the state when called, the error then */
    list = g->GenLists(1);
    g->NewList(list, GL_COMPILE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DOT3_RGBA);
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_DOT3_RGBA);
    g->EndList();
    gls_say(e, err(e) == GL_NO_ERROR && env_i(e, GL_COMBINE_RGB) == GL_DOT3_RGB, "compiled into a list",
            "no error, GL_COMBINE_RGB %x", (unsigned)env_i(e, GL_COMBINE_RGB));
    g->CallList(list);
    gls_expect_error(e, GL_INVALID_ENUM, "the list called: GL_DOT3_RGBA as GL_COMBINE_ALPHA");
    gls_say(e, env_i(e, GL_COMBINE_RGB) == GL_DOT3_RGBA && env_i(e, GL_COMBINE_ALPHA) == GL_SUBTRACT,
            "the list called", "GL_COMBINE_RGB %x, GL_COMBINE_ALPHA %x", (unsigned)env_i(e, GL_COMBINE_RGB),
            (unsigned)env_i(e, GL_COMBINE_ALPHA));
    g->DeleteLists(list, 1);
    /* each unit its own */
    if (e->ext.ActiveTextureARB) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        gls_say(e, env_i(e, GL_COMBINE_RGB) == GL_MODULATE, "unit 1 kept its own", "GL_COMBINE_RGB %x",
                (unsigned)env_i(e, GL_COMBINE_RGB));
        g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DOT3_RGB);
        gls_say(e, err(e) == GL_NO_ERROR && env_i(e, GL_COMBINE_RGB) == GL_DOT3_RGB, "unit 1 takes GL_DOT3_RGB",
                "GL_COMBINE_RGB %x", (unsigned)env_i(e, GL_COMBINE_RGB));
        g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        gls_say(e, env_i(e, GL_COMBINE_RGB) == GL_DOT3_RGBA, "unit 0 kept its own", "GL_COMBINE_RGB %x",
                (unsigned)env_i(e, GL_COMBINE_RGB));
    }
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    gls_expect_error(e, GL_NO_ERROR, "the state put back");
}

/* ------------------------------------------------------------ the border clamp (3.8.5, 3.8.7) */

static const struct { GLint internal; int base; const char *name; } fmt13[6] = {
    { GL_ALPHA, MB_A, "ALPHA" }, { GL_LUMINANCE, MB_L, "LUMINANCE" }, { GL_LUMINANCE_ALPHA, MB_LA, "LUMINANCE_ALPHA" },
    { GL_INTENSITY, MB_I, "INTENSITY" }, { GL_RGB, MB_RGB, "RGB" }, { GL_RGBA, MB_RGBA, "RGBA" } };

/* a border colour of four different components */
static const double bc13[4] = { 64 / 255.0, 160 / 255.0, 224 / 255.0, 96 / 255.0 };
static const double frag13[4] = { 96 / 255.0, 32 / 255.0, 192 / 255.0, 176 / 255.0 };

/* what a texture of base `base` keeps of RGBA bytes px (table 3.15), as the model holds it */
static void keep13(int base, unsigned char *px)
{
    if (base == MB_A) px[0] = px[1] = px[2] = 0;
    if (base == MB_L || base == MB_I) { px[1] = px[2] = 0; px[3] = base == MB_I ? px[0] : 255; }
    if (base == MB_LA) px[1] = px[2] = 0;
    if (base == MB_RGB) px[3] = 255;
}

/* a w x h level l of distinct bytes (seeded) into model t */
static void pattern13(struct mt *t, int l, int w, int h, int seed)
{
    static const unsigned char v[13] = { 0, 255, 32, 224, 64, 192, 96, 160, 128, 16, 240, 48, 208 };
    int j, k;
    for (j = 0; j < w * h; j++)
        for (k = 0; k < 4; k++) t->tx[l][j * 4 + k] = v[(j * 5 + k * 3 + seed + j / 3) % 13];
}

/* model t's level l (bytes as RGBA) into the bound GL_TEXTURE_2D, then
 * the model keeps what the base format keeps */
static void upload13(struct gls *e, struct mt *t, int l, GLint internal)
{
    int w = t->w >> l, h = t->h >> l, j;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    gls_tex_upload(e, t, l, internal, GL_RGBA);
    for (j = 0; j < w * h; j++) keep13(t->base, &t->tx[l][j * 4]);
}

/* The model of a quad over [x0, x1) x [y0, y1) with coordinates (s0, t0)
 * to (s1, t1) of texture t at level of detail lambda: the texel, then
 * GL_REPLACE by base (table 3.22) on fragment frag13, or (cmb) combine's
 * REPLACE of the texture in both functions, which is the texture source
 * colour of table 3.21 itself; bg not NULL: blended by its alpha */
static void m_quad13(struct gls *e, const struct mt *t, int x0, int y0, int x1, int y1, double s0, double t0,
                     double s1, double t1, double lambda, int cmb, const int *bg)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            double s = s0 + (x + 0.5 - x0) / (x1 - x0) * (s1 - s0), tt = t0 + (y + 0.5 - y0) / (y1 - y0) * (t1 - t0);
            double tx[4], c[4], o[4];
            gls_mt_sample(e, t, s, tt, lambda, tx);
            if (cmb) src_colour(t->base, tx, c);
            else gls_m_env(GL_REPLACE, t->base, frag13, tx, zero4, c);
            if (bg) gls_m_over(e, c, bg, o);
            else memcpy(o, c, sizeof o);
            gls_m_set(e, x, y, o, 2);
        }
}

/* the environment of a border pass: GL_REPLACE (0, 1) or combine's
 * REPLACE of the texture (2, 3); odd passes blended by the alpha */
static int env13(struct gls *e, int pass)
{
    const struct gls_gl *g = &e->gl;
    gls_clear_to(e, bg13[0], bg13[1], bg13[2], bg13[3]);
    g->Color4f((GLfloat)frag13[0], (GLfloat)frag13[1], (GLfloat)frag13[2], (GLfloat)frag13[3]);
    if (pass & 1) {
        g->Enable(GL_BLEND);
        g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
    if (pass < 2) {
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        return 0;
    }
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_REPLACE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_TEXTURE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
    g->TexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
    return 1;
}

static const char *const pass_name[4] = { "GL_REPLACE", "GL_REPLACE, blended by its alpha",
                                          "combine's REPLACE of the texture",
                                          "combine's REPLACE of the texture, blended by its alpha" };

/* the passes a border scene can make: combine's two only where combine is
 * taken (GL 1.3, or its rows, reported since GL 1.1) */
static int npasses(struct gls *e)
{
    GLenum r;
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    r = err(e);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    return r == GL_NO_ERROR ? 4 : 2;
}

/* The six base formats' 4 x 4 textures (columns) with a border colour of
 * four different components under the wrap modes of each row: GL_NEAREST
 * with s and t clamped to the border, GL_LINEAR so, GL_LINEAR with s to
 * the border and t repeating, GL_NEAREST with t to the border and s
 * repeating; s and t over 8 pixels from -0.5 to 1.5 (GL_NEAREST: half a
 * texel from every boundary) or from -0.45 to 1.55 (GL_LINEAR: the edge
 * texels weighed 0.8 against the border's 0.2). Each format shows
 * the components of the border colour it keeps (3.8.7, table 3.15) as
 * its texels' (table 3.21). The combine pass prints what each format's
 * border reads back as (docs/history/plans/gl13-plan.md M5: the TIC's swizzle of
 * the one- and two-byte storages and the TSC's border colour) */
static void s_border_2d(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum w[4][3] = { { GL_CLAMP_TO_BORDER, GL_CLAMP_TO_BORDER, GL_NEAREST },
                                    { GL_CLAMP_TO_BORDER, GL_CLAMP_TO_BORDER, GL_LINEAR },
                                    { GL_CLAMP_TO_BORDER, GL_REPEAT, GL_LINEAR },
                                    { GL_REPEAT, GL_CLAMP_TO_BORDER, GL_NEAREST } };
    static struct mt t13;
    struct mt *t = &t13;
    int pass, n, f, r;
    if (!border_given(e)) return;
    n = npasses(e);
    for (pass = 0; pass < n; pass++) {
        int cmb = env13(e, pass);
        g->Enable(GL_TEXTURE_2D);
        for (f = 0; f < 6; f++) {
            int k;
            gls_mt_init(t, 4, 4, fmt13[f].base);
            pattern13(t, 0, 4, 4, f * 7);
            for (k = 0; k < 4; k++) t->border[k] = bc13[k];
            g->BindTexture(GL_TEXTURE_2D, (GLuint)(1310 + f));
            upload13(e, t, 0, fmt13[f].internal);
            for (r = 0; r < 4; r++) {
                int x = 1 + f * 10, y = 1 + r * 11;
                double c0 = w[r][2] == GL_LINEAR ? -0.45 : -0.5;
                if (x + 8 > e->w || y + 8 > e->h) continue;
                t->ws = w[r][0];
                t->wt = w[r][1];
                t->minf = t->magf = w[r][2];
                gls_tex_params(e, t);
                gls_tquad(e, x, y, x + 8, y + 8, c0, c0, c0 + 2, c0 + 2);
                m_quad13(e, t, x, y, x + 8, y + 8, c0, c0, c0 + 2, c0 + 2, -1, cmb, pass & 1 ? bg13 : NULL);
            }
        }
        g->Disable(GL_TEXTURE_2D);
        g->Disable(GL_BLEND);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        {
            char what[120];
            int i;
            const char *p = "GL_CLAMP_TO_BORDER on s, t, both; NEAREST, LINEAR; 6 base formats: ";
            for (i = 0; p[i]; i++) what[i] = p[i];
            for (r = 0; pass_name[pass][r] && i + 1 < (int)sizeof what; r++) what[i++] = pass_name[pass][r];
            what[i] = 0;
            gls_check(e, what);
        }
        if (pass == 2) {                /* the border pixel of each format, as read back */
            const GLubyte *p[6];
            for (f = 0; f < 6; f++) p[f] = gls_got + 4 * (1 * e->w + 1 + f * 10);
            gls_note(e, "the border (%d %d %d %d) as sampled: ALPHA %d %d %d %d, LUMINANCE %d %d %d %d, "
                        "LUMINANCE_ALPHA %d %d %d %d, INTENSITY %d %d %d %d, RGB %d %d %d %d, RGBA %d %d %d %d",
                     64, 160, 224, 96, p[0][0], p[0][1], p[0][2], p[0][3], p[1][0], p[1][1], p[1][2], p[1][3], p[2][0],
                     p[2][1], p[2][2], p[2][3], p[3][0], p[3][1], p[3][2], p[3][3], p[4][0], p[4][1], p[4][2],
                     p[4][3], p[5][0], p[5][1], p[5][2], p[5][3]);
        }
    }
    {
        GLuint t[6] = { 1310, 1311, 1312, 1313, 1314, 1315 };
        g->DeleteTextures(6, t);
    }
}

/* Four border colours on the six base formats (docs/history/plans/gl13-plan.md
 * M5): each format's 4 x 4 texture drawn at s and t from 2 to 3 (all
 * border) under GL_NEAREST, through combine's REPLACE of the texture (the
 * texture source colour itself; GL_REPLACE where combine is not taken),
 * plain and blended by its alpha; what each pixel read back as is printed
 * for the plain pass */
static void s_border_colours(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const unsigned char bcs[4][4] = { { 64, 160, 224, 96 }, { 200, 30, 100, 250 }, { 10, 240, 128, 0 },
                                             { 255, 0, 255, 128 } };
    static struct mt t13;
    int pass, n, f, b, k;
    if (!border_given(e)) return;
    n = npasses(e);
    for (pass = n - 2; pass < n; pass++) {
        int cmb = env13(e, pass);
        g->Enable(GL_TEXTURE_2D);
        for (f = 0; f < 6; f++) {
            gls_mt_init(&t13, 4, 4, fmt13[f].base);
            pattern13(&t13, 0, 4, 4, f);
            g->BindTexture(GL_TEXTURE_2D, (GLuint)(1370 + f));
            upload13(e, &t13, 0, fmt13[f].internal);
            t13.ws = t13.wt = GL_CLAMP_TO_BORDER;
            t13.minf = t13.magf = GL_NEAREST;
            for (b = 0; b < 4; b++) {
                int x = 1 + f * 10, y = 1 + b * 6;
                for (k = 0; k < 4; k++) t13.border[k] = bcs[b][k] / 255.0;
                gls_tex_params(e, &t13);
                gls_tquad(e, x, y, x + 4, y + 4, 2, 2, 3, 3);
                m_quad13(e, &t13, x, y, x + 4, y + 4, 2, 2, 3, 3, -1, cmb, pass & 1 ? bg13 : NULL);
            }
        }
        g->Disable(GL_TEXTURE_2D);
        g->Disable(GL_BLEND);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        gls_check(e, pass & 1 ? "4 border colours on 6 base formats, blended by its alpha" : "4 border colours on 6 base formats");
        if (pass & 1) continue;
        for (b = 0; b < 4; b++) {
            const GLubyte *p[6];
            for (f = 0; f < 6; f++) p[f] = gls_got + 4 * ((1 + b * 6) * e->w + 1 + f * 10);
            gls_note(e, "the border (%d %d %d %d) read back: ALPHA %d %d %d %d, LUMINANCE %d %d %d %d, "
                        "LUMINANCE_ALPHA %d %d %d %d, INTENSITY %d %d %d %d, RGB %d %d %d %d, RGBA %d %d %d %d",
                     bcs[b][0], bcs[b][1], bcs[b][2], bcs[b][3], p[0][0], p[0][1], p[0][2], p[0][3], p[1][0], p[1][1],
                     p[1][2], p[1][3], p[2][0], p[2][1], p[2][2], p[2][3], p[3][0], p[3][1], p[3][2], p[3][3], p[4][0],
                     p[4][1], p[4][2], p[4][3], p[5][0], p[5][1], p[5][2], p[5][3]);
        }
    }
    {
        GLuint tn[6] = { 1370, 1371, 1372, 1373, 1374, 1375 };
        g->DeleteTextures(6, tn);
    }
}

/* The border at each level of a mipmap (docs/history/plans/gl13-plan.md M6): an
 * 8 x 8 texture whose levels 0 to 3 are one colour each, GL_LINEAR_MIPMAP_NEAREST,
 * GL_CLAMP_TO_BORDER, drawn at levels of detail 0, 1 and 2 (12, 6 and 3
 * pixels for s and t from -0.3 to 1.2): the border is blended in at each
 * level's edge by that level's size (3.8.5's [-1/2N, 1 + 1/2N]); a second
 * row with t clamped to the edge */
static void s_border_mip(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const unsigned char lv[4][4] = { { 255, 64, 32, 255 }, { 32, 224, 64, 160 }, { 96, 32, 240, 64 },
                                            { 224, 224, 32, 192 } };
    static struct mt t;
    int pass, l, r, k;
    if (!border_given(e)) return;
    for (pass = 0; pass < 2; pass++) {
        env13(e, pass);
        g->Enable(GL_TEXTURE_2D);
        gls_mt_init(&t, 8, 8, MB_RGBA);
        t.nlvl = 4;
        for (l = 0; l < 4; l++)
            for (k = 0; k < (8 >> l) * (8 >> l) * 4; k++) t.tx[l][k] = lv[l][k & 3];
        for (k = 0; k < 4; k++) t.border[k] = bc13[k];
        t.minf = GL_LINEAR_MIPMAP_NEAREST;
        t.magf = GL_LINEAR;
        g->BindTexture(GL_TEXTURE_2D, 1320);
        for (l = 0; l < 4; l++) upload13(e, &t, l, GL_RGBA);
        for (r = 0; r < 2; r++) {
            int x = 1, y = 1 + r * 14;
            t.ws = GL_CLAMP_TO_BORDER;
            t.wt = r ? GL_CLAMP_TO_EDGE : GL_CLAMP_TO_BORDER;
            gls_tex_params(e, &t);
            for (l = 0; l < 3; l++) {
                int n = 12 >> l;
                gls_tquad(e, x, y, x + n, y + n, -0.3, -0.3, 1.2, 1.2);
                m_quad13(e, &t, x, y, x + n, y + n, -0.3, -0.3, 1.2, 1.2, l, 0, pass ? bg13 : NULL);
                x += n + 2;
            }
        }
        g->Disable(GL_TEXTURE_2D);
        g->Disable(GL_BLEND);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        gls_check(e, pass ? "GL_LINEAR at the border of levels 0, 1, 2; t to the border, to the edge; blended by its alpha"
                          : "GL_LINEAR at the border of levels 0, 1, 2; t to the border, to the edge");
    }
    {
        GLuint tn = 1320;
        g->DeleteTextures(1, &tn);
    }
}

/* ------------------------------------------------------------ 3D (GL 1.2's target) */

/* a 4 x 4 x 4 RGBA texture and its border colour */
static unsigned char vol[4 * 4 * 4 * 4];

static void vol_texel(int i, int j, int k, int ws, double o[4])
{
    int n;
    if (ws) i &= 3;                     /* s repeating */
    j &= 3;                             /* t repeats */
    if (i < 0 || i > 3 || k < 0 || k > 3) {
        for (n = 0; n < 4; n++) o[n] = bc13[n];
        return;
    }
    for (n = 0; n < 4; n++) o[n] = vol[((k * 4 + j) * 4 + i) * 4 + n] / 255.0;
}

static double ffl13(double v)
{
    double f = (double)(long)v;
    return f > v ? f - 1 : f;
}

/* (s, t, r) of the texture: t repeating, s repeating (ws) or to the
 * border, r to the border; nearest or linear with 8-bit fractions on
 * each axis (the 2D model's rule, then between the two slices) */
static void vol_sample(double s, double tt, double r, int lin, int ws, double o[4])
{
    int n;
    if (!lin) {
        int i = (int)ffl13(s * 4), j = (int)ffl13(tt * 4), k = (int)ffl13(r * 4);
        vol_texel(i, j, k, ws, o);
        return;
    }
    {
        double u = s * 4 - 0.5, v = tt * 4 - 0.5, w = r * 4 - 0.5, c[8][4], sl[2][4];
        int i0 = (int)ffl13(u), j0 = (int)ffl13(v), k0 = (int)ffl13(w), z;
        int A = (int)((u - i0) * 256.0 + 0.5), B = (int)((v - j0) * 256.0 + 0.5), C = (int)((w - k0) * 256.0 + 0.5);
        int w11 = (A * B + 128) / 256, w10 = A - w11, w01 = B - w11, w00 = 256 - A - B + w11;
        for (z = 0; z < 2; z++) {
            vol_texel(i0, j0, k0 + z, ws, c[z * 4]);
            vol_texel(i0 + 1, j0, k0 + z, ws, c[z * 4 + 1]);
            vol_texel(i0, j0 + 1, k0 + z, ws, c[z * 4 + 2]);
            vol_texel(i0 + 1, j0 + 1, k0 + z, ws, c[z * 4 + 3]);
            for (n = 0; n < 4; n++)
                sl[z][n] = (w00 * c[z * 4][n] + w10 * c[z * 4 + 1][n] + w01 * c[z * 4 + 2][n] + w11 * c[z * 4 + 3][n]) / 256.0;
        }
        for (n = 0; n < 4; n++) o[n] = (sl[0][n] * (256 - C) + sl[1][n] * C) / 256.0;
    }
}

static int tex3d_given(struct gls *e)
{
    if (e->gl.TexImage3D) return 1;
    if (e->core < 12 && e->ext.TexImage3DEXT) return 1;
    if (!gls_core(e, 12)) return 0;
    gls_say(e, 0, "glTexImage3D", "GL %d.%d is in force, the entry is not given", e->core / 10, e->core % 10);
    return 0;
}

/* GL_CLAMP_TO_BORDER on a 3D texture's r (and s): 4 x 4 x 4 slices drawn
 * texel for pixel in s and t at nine r from -0.3 to 1.3 (GL_NEAREST: the
 * border beyond the first and the last slice; GL_LINEAR: blended with
 * them by r's weight, docs/history/plans/gl13-plan.md M6), then s to the border
 * from -0.45 to 1.55 over 8 pixels at a slice's centre */
static void s_border_3d(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double rr[9] = { -0.3, -0.05, 0.05, 0.2, 0.45, 0.8, 0.95, 1.05, 1.3 };
    GLfloat b[4];
    int pass, f, q, k, x, y;
    if (!border_given(e) || !tex3d_given(e)) return;
    for (k = 0; k < 4 * 4 * 4; k++) {
        vol[k * 4] = (unsigned char)(40 + (k & 3) * 60);
        vol[k * 4 + 1] = (unsigned char)(20 + ((k >> 2) & 3) * 70);
        vol[k * 4 + 2] = (unsigned char)(250 - (k >> 4) * 70);
        vol[k * 4 + 3] = (unsigned char)(80 + (k >> 4) * 50);
    }
    for (k = 0; k < 4; k++) b[k] = (GLfloat)bc13[k];
    for (pass = 0; pass < 2; pass++) {
        env13(e, pass);
        g->BindTexture(GL_TEXTURE_3D, 1330);
        if (e->gl.TexImage3D) e->gl.TexImage3D(GL_TEXTURE_3D, 0, GL_RGBA, 4, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, vol);
        else e->ext.TexImage3DEXT(GL_TEXTURE_3D, 0, GL_RGBA, 4, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, vol);
        g->TexParameterfv(GL_TEXTURE_3D, GL_TEXTURE_BORDER_COLOR, b);
        g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_BORDER);
        g->Enable(GL_TEXTURE_3D);
        for (f = 0; f < 2; f++) {
            GLint flt = f ? GL_LINEAR : GL_NEAREST;
            g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, flt);
            g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, flt);
            g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            for (q = 0; q < 9; q++) {
                int x0 = 1 + q * 6, y0 = 1 + f * 6;
                if (x0 + 4 > e->w) continue;
                g->Begin(GL_QUADS);
                g->TexCoord3f(0, 0, (GLfloat)rr[q]); g->Vertex2f((GLfloat)x0, (GLfloat)y0);
                g->TexCoord3f(1, 0, (GLfloat)rr[q]); g->Vertex2f((GLfloat)(x0 + 4), (GLfloat)y0);
                g->TexCoord3f(1, 1, (GLfloat)rr[q]); g->Vertex2f((GLfloat)(x0 + 4), (GLfloat)(y0 + 4));
                g->TexCoord3f(0, 1, (GLfloat)rr[q]); g->Vertex2f((GLfloat)x0, (GLfloat)(y0 + 4));
                g->End();
                for (y = y0; y < y0 + 4; y++)
                    for (x = x0; x < x0 + 4; x++) {
                        double tx[4], o[4], c[4];
                        vol_sample((x + 0.5 - x0) / 4, (y + 0.5 - y0) / 4, rr[q], f, 1, tx);
                        gls_m_env(GL_REPLACE, MB_RGBA, frag13, tx, zero4, c);
                        if (pass & 1) gls_m_over(e, c, bg13, o);
                        else memcpy(o, c, sizeof o);
                        gls_m_set(e, x, y, o, 2);
                    }
            }
            /* s to the border from -0.45 to 1.55, r at slice 1's centre */
            g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
            {
                int x0 = 1 + f * 10, y0 = 14;
                g->Begin(GL_QUADS);
                g->TexCoord3f(-0.45f, 0, 0.375f); g->Vertex2f((GLfloat)x0, (GLfloat)y0);
                g->TexCoord3f(1.55f, 0, 0.375f); g->Vertex2f((GLfloat)(x0 + 8), (GLfloat)y0);
                g->TexCoord3f(1.55f, 1, 0.375f); g->Vertex2f((GLfloat)(x0 + 8), (GLfloat)(y0 + 4));
                g->TexCoord3f(-0.45f, 1, 0.375f); g->Vertex2f((GLfloat)x0, (GLfloat)(y0 + 4));
                g->End();
                for (y = y0; y < y0 + 4; y++)
                    for (x = x0; x < x0 + 8; x++) {
                        double tx[4], o[4], c[4];
                        vol_sample(-0.45 + (x + 0.5 - x0) / 4, (y + 0.5 - y0) / 4, 0.375, f, 0, tx);
                        gls_m_env(GL_REPLACE, MB_RGBA, frag13, tx, zero4, c);
                        if (pass & 1) gls_m_over(e, c, bg13, o);
                        else memcpy(o, c, sizeof o);
                        gls_m_set(e, x, y, o, 2);
                    }
            }
        }
        g->Disable(GL_TEXTURE_3D);
        g->Disable(GL_BLEND);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        gls_check(e, pass ? "GL_CLAMP_TO_BORDER on r at 9 r, NEAREST and LINEAR, and on s; blended by its alpha"
                          : "GL_CLAMP_TO_BORDER on r at 9 r, NEAREST and LINEAR, and on s");
    }
    {
        GLuint t = 1330;
        g->DeleteTextures(1, &t);
    }
}

/* ------------------------------------------------------------ 1D */

/* GL_CLAMP_TO_BORDER on a 1D texture of 8 texels: RGBA, luminance-alpha
 * and alpha, GL_NEAREST and GL_LINEAR, s from -0.45 to 1.55 over 16
 * pixels */
static void s_border_1d(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int fi[3] = { 5, 2, 0 };
    static struct mt t;
    static unsigned char img[8 * 4];
    GLfloat b[4];
    int pass, f, flt, k;
    if (!border_given(e)) return;
    for (k = 0; k < 4; k++) b[k] = (GLfloat)bc13[k];
    for (pass = 0; pass < 2; pass++) {
        env13(e, pass);
        g->Enable(GL_TEXTURE_1D);
        for (f = 0; f < 3; f++) {
            const int base = fmt13[fi[f]].base;
            gls_mt_init(&t, 8, 1, base);
            pattern13(&t, 0, 8, 1, f * 5 + 1);
            memcpy(img, t.tx[0], sizeof img);
            for (k = 0; k < 8; k++) keep13(base, &t.tx[0][k * 4]);
            for (k = 0; k < 4; k++) t.border[k] = bc13[k];
            t.ws = GL_CLAMP_TO_BORDER;
            t.wt = GL_REPEAT;
            g->BindTexture(GL_TEXTURE_1D, (GLuint)(1340 + f));
            g->TexImage1D(GL_TEXTURE_1D, 0, fmt13[fi[f]].internal, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
            g->TexParameterfv(GL_TEXTURE_1D, GL_TEXTURE_BORDER_COLOR, b);
            g->TexParameteri(GL_TEXTURE_1D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
            for (flt = 0; flt < 2; flt++) {
                int x = 1 + flt * 20, y = 1 + f * 8;
                t.minf = t.magf = flt ? GL_LINEAR : GL_NEAREST;
                g->TexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, (GLint)t.minf);
                g->TexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MAG_FILTER, (GLint)t.magf);
                gls_tquad(e, x, y, x + 16, y + 6, -0.45, 0.5, 1.55, 0.5);
                m_quad13(e, &t, x, y, x + 16, y + 6, -0.45, 0.5, 1.55, 0.5, -1, 0, pass ? bg13 : NULL);
            }
        }
        g->Disable(GL_TEXTURE_1D);
        g->Disable(GL_BLEND);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        gls_check(e, pass ? "GL_CLAMP_TO_BORDER on 1D RGBA, LUMINANCE_ALPHA, ALPHA; NEAREST, LINEAR; blended by its alpha"
                          : "GL_CLAMP_TO_BORDER on 1D RGBA, LUMINANCE_ALPHA, ALPHA; NEAREST, LINEAR");
    }
    {
        GLuint tn[3] = { 1340, 1341, 1342 };
        g->DeleteTextures(3, tn);
    }
}

/* ------------------------------------------------------------ cube maps */

/* the direction whose face is f (table 3.20's order) at (s, t) in it: the
 * table inverted with the major axis at 1 */
static void cube_dir(int f, double s, double t, GLfloat *r)
{
    double sc = 2 * s - 1, tc = 2 * t - 1;
    switch (f) {
    case 0: r[0] = 1; r[1] = (GLfloat)-tc; r[2] = (GLfloat)-sc; break;
    case 1: r[0] = -1; r[1] = (GLfloat)-tc; r[2] = (GLfloat)sc; break;
    case 2: r[0] = (GLfloat)sc; r[1] = 1; r[2] = (GLfloat)tc; break;
    case 3: r[0] = (GLfloat)sc; r[1] = -1; r[2] = (GLfloat)-tc; break;
    case 4: r[0] = (GLfloat)sc; r[1] = (GLfloat)-tc; r[2] = 1; break;
    default: r[0] = (GLfloat)-sc; r[1] = (GLfloat)-tc; r[2] = -1; break;
    }
}

/* GL_CLAMP_TO_BORDER on a cube map (3.8.6: the face's s and t go through
 * 3.8.7 and its wrap modes; 3.8.5: GL_CLAMP_TO_BORDER's range reaches half
 * a texel beyond the face): six 4 x 4 RGBA faces of their own texels, a
 * border colour, at seven places of each face (inside, a tenth of a texel
 * cell, 0.05, from each edge and two corners), one constant direction a
 * 3 x 3 quad, under GL_NEAREST (the face's texels only: s and t stay in
 * [0, 1]) and GL_LINEAR (at 0.05 the border weighs 0.3 against the edge
 * texel's 0.7, at a corner as both axes say), with s and t to the border,
 * both to the edge, and s to the border with t to the edge */
static void s_border_cube(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static struct mt cf[6];
    static const double pos[7][2] = { { 0.4, 0.6 }, { 0.05, 0.6 }, { 0.95, 0.4 }, { 0.4, 0.05 },
                                      { 0.6, 0.95 }, { 0.05, 0.05 }, { 0.95, 0.95 } };
    static const GLenum ws[3][2] = { { GL_CLAMP_TO_BORDER, GL_CLAMP_TO_BORDER }, { GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE },
                                     { GL_CLAMP_TO_BORDER, GL_CLAMP_TO_EDGE } };
    static const char *const wn[3] = { "s and t to the border", "s and t to the edge",
                                       "s to the border, t to the edge" };
    GLfloat b[4];
    GLint bound = -1;
    GLuint tn = 1350;
    int w, f, p, q, k, x, y;
    char what[96];
    if (!border_given(e)) return;
    g->GetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &bound);
    if (err(e) != GL_NO_ERROR) {
        (void)offered(e, 0, "GL_ARB_texture_cube_map");
        return;
    }
    for (k = 0; k < 4; k++) b[k] = (GLfloat)bc13[k];
    g->BindTexture(GL_TEXTURE_CUBE_MAP, tn);
    for (f = 0; f < 6; f++) {
        gls_mt_init(&cf[f], 4, 4, MB_RGBA);
        pattern13(&cf[f], 0, 4, 4, 3 * f + 1);
        for (k = 0; k < 4; k++) cf[f].border[k] = bc13[k];
        g->TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + (GLenum)f, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                      cf[f].tx[0]);
    }
    g->TexParameterfv(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_BORDER_COLOR, b);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_CUBE_MAP);
    for (w = 0; w < 3; w++) {
        gls_clear_to(e, bg13[0], bg13[1], bg13[2], bg13[3]);
        g->TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, (GLint)ws[w][0]);
        g->TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, (GLint)ws[w][1]);
        g->TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, (GLint)ws[w][0]);
        for (q = 0; q < 2; q++) {
            GLint flt = q ? GL_LINEAR : GL_NEAREST;
            g->TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, flt);
            g->TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, flt);
            for (f = 0; f < 6; f++) {
                cf[f].ws = ws[w][0];
                cf[f].wt = ws[w][1];
                cf[f].minf = cf[f].magf = (GLenum)flt;
                for (p = 0; p < 7; p++) {
                    int x0 = 1 + q * 30 + p * 4, y0 = 1 + f * 4;
                    GLfloat r[3];
                    double tx[4];
                    if (x0 + 3 > e->w || y0 + 3 > e->h) continue;
                    cube_dir(f, pos[p][0], pos[p][1], r);
                    g->TexCoord3f(r[0], r[1], r[2]);
                    g->Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)(x0 + 3), (GLfloat)(y0 + 3));
                    gls_mt_sample(e, &cf[f], pos[p][0], pos[p][1], 0, tx);
                    for (y = y0; y < y0 + 3; y++)
                        for (x = x0; x < x0 + 3; x++) gls_m_set(e, x, y, tx, 2);
                }
            }
        }
        for (k = 0; wn[w][k]; k++) what[k] = wn[w][k];
        what[k] = 0;
        gls_check(e, what);
    }
    g->Disable(GL_TEXTURE_CUBE_MAP);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_CUBE_MAP, 0);
    g->DeleteTextures(1, &tn);
    (void)bound;
}

/* ------------------------------------------------------------ GL_CLAMP (GlClampSpec) */

/* GL_CLAMP with GL_LINEAR at the edges of the six base formats with a
 * border colour: under GlClampSpec (gls.clamp_spec, GL 1.1's letter) the
 * border blended in, each format's components of it (the same per-format
 * colour in the TSC entry as GL_CLAMP_TO_BORDER's); else clamp-to-edge,
 * no border (the plan's D3). s and t from -0.25 to 1.25 over 8 pixels;
 * NEAREST as well, which never shows the border */
static void s_border_clampspec(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static struct mt t13;
    struct mt *t = &t13;
    int pass, n, f, r;
    n = npasses(e);
    for (pass = 0; pass < n; pass++) {
        int cmb = env13(e, pass);
        g->Enable(GL_TEXTURE_2D);
        for (f = 0; f < 6; f++) {
            int k;
            gls_mt_init(t, 4, 4, fmt13[f].base);
            pattern13(t, 0, 4, 4, f * 3 + 2);
            for (k = 0; k < 4; k++) t->border[k] = bc13[k];
            g->BindTexture(GL_TEXTURE_2D, (GLuint)(1350 + f));
            upload13(e, t, 0, fmt13[f].internal);
            for (r = 0; r < 3; r++) {
                int x = 1 + f * 10, y = 1 + r * 11;
                if (x + 8 > e->w || y + 8 > e->h) continue;
                t->ws = GL_CLAMP;
                t->wt = r == 1 ? GL_REPEAT : GL_CLAMP;
                t->minf = t->magf = r == 2 ? GL_NEAREST : GL_LINEAR;
                gls_tex_params(e, t);
                gls_tquad(e, x, y, x + 8, y + 8, -0.25, -0.25, 1.25, 1.25);
                m_quad13(e, t, x, y, x + 8, y + 8, -0.25, -0.25, 1.25, 1.25, -1, cmb, pass & 1 ? bg13 : NULL);
            }
        }
        g->Disable(GL_TEXTURE_2D);
        g->Disable(GL_BLEND);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        {
            char what[140];
            int i;
            const char *p = e->clamp_spec ? "GL_CLAMP to the letter (the border blended in), 6 base formats: "
                                          : "GL_CLAMP as clamp-to-edge (D3: no border), 6 base formats: ";
            for (i = 0; p[i]; i++) what[i] = p[i];
            for (r = 0; pass_name[pass][r] && i + 1 < (int)sizeof what; r++) what[i++] = pass_name[pass][r];
            what[i] = 0;
            gls_check(e, what);
        }
    }
    {
        GLuint t[6] = { 1350, 1351, 1352, 1353, 1354, 1355 };
        g->DeleteTextures(6, t);
    }
}

/* ------------------------------------------------------------ the state */

static GLint tp_i(struct gls *e, GLenum target, GLenum pname)
{
    GLint v = -1;
    e->gl.GetTexParameteriv(target, pname, &v);
    return v;
}

/* GL_CLAMP_TO_BORDER as each wrap of each target (3.8.4, table 3.19):
 * taken and read back for s and t of 1D and 2D textures, s, t and r of a
 * cube map and (GL 1.2) of a 3D texture, through glTexParameterf; pushed
 * and popped with GL_TEXTURE_BIT (the bound textures' wrap modes and
 * border colour, 6.1); set by a list when it is called */
static void s_border_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum tg[4] = { GL_TEXTURE_1D, GL_TEXTURE_2D, GL_TEXTURE_CUBE_MAP, GL_TEXTURE_3D };
    static const char *const tn[4] = { "GL_TEXTURE_1D", "GL_TEXTURE_2D", "GL_TEXTURE_CUBE_MAP", "GL_TEXTURE_3D" };
    static const GLenum wn[3] = { GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R };
    GLuint list;
    GLfloat bc[4], got[4];
    int i, k;
    if (!border_given(e)) return;
    for (i = 0; i < 4; i++) {
        char what[80];
        int nw = i >= 2 ? 3 : 2, ok = 1;
        if (i == 3 && (e->core < 12 || !e->gl.TexImage3D)) continue;      /* GL 1.2's target */
        g->BindTexture(tg[i], (GLuint)(1360 + i));
        for (k = 0; k < nw; k++) {
            if (k & 1) g->TexParameterf(tg[i], wn[k], (GLfloat)GL_CLAMP_TO_BORDER);
            else g->TexParameteri(tg[i], wn[k], GL_CLAMP_TO_BORDER);
            if (err(e) != GL_NO_ERROR || tp_i(e, tg[i], wn[k]) != GL_CLAMP_TO_BORDER) ok = 0;
        }
        for (k = 0; tn[i][k]; k++) what[k] = tn[i][k];
        what[k] = 0;
        gls_say(e, ok, what, nw == 3 ? "GL_TEXTURE_WRAP_S, _T and _R take GL_CLAMP_TO_BORDER"
                                     : "GL_TEXTURE_WRAP_S and _T take GL_CLAMP_TO_BORDER");
        g->BindTexture(tg[i], 0);
    }
    /* push and pop: the wraps and the border colour of the bound 2D texture */
    g->BindTexture(GL_TEXTURE_2D, 1361);
    bc[0] = 0.25f; bc[1] = 0.5f; bc[2] = 0.75f; bc[3] = 1.0f;
    g->TexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, bc);
    g->PushAttrib(GL_TEXTURE_BIT);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    bc[0] = 1.0f;
    g->TexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, bc);
    g->PopAttrib();
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, got);
    gls_say(e, err(e) == GL_NO_ERROR && tp_i(e, GL_TEXTURE_2D, GL_TEXTURE_WRAP_S) == GL_CLAMP_TO_BORDER &&
                   tp_i(e, GL_TEXTURE_2D, GL_TEXTURE_WRAP_T) == GL_CLAMP_TO_BORDER && got[0] == 0.25f && got[3] == 1.0f,
            "GL_TEXTURE_BIT pushed and popped", "GL_TEXTURE_WRAP_S %x, _T %x, border red %d/100",
            (unsigned)tp_i(e, GL_TEXTURE_2D, GL_TEXTURE_WRAP_S), (unsigned)tp_i(e, GL_TEXTURE_2D, GL_TEXTURE_WRAP_T),
            (int)(got[0] * 100));
    /* a list */
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    list = g->GenLists(1);
    g->NewList(list, GL_COMPILE);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    g->EndList();
    k = tp_i(e, GL_TEXTURE_2D, GL_TEXTURE_WRAP_S);
    g->CallList(list);
    gls_say(e, err(e) == GL_NO_ERROR && k == GL_REPEAT && tp_i(e, GL_TEXTURE_2D, GL_TEXTURE_WRAP_S) == GL_CLAMP_TO_BORDER,
            "compiled into a list", "GL_TEXTURE_WRAP_S %x before the call, %x after", (unsigned)k,
            (unsigned)tp_i(e, GL_TEXTURE_2D, GL_TEXTURE_WRAP_S));
    g->DeleteLists(list, 1);
    g->BindTexture(GL_TEXTURE_2D, 0);
    {
        GLuint t[4] = { 1360, 1361, 1362, 1363 };
        g->DeleteTextures(4, t);
    }
    gls_expect_error(e, GL_NO_ERROR, "the border clamp's state");
}

const struct gls_scene gls_scenes_tex13[] = {
    { "tex13", "dot3-rgb", s_dot3_rgb },
    { "tex13", "dot3-rgba", s_dot3_rgba },
    { "tex13", "dot3-scale", s_dot3_scale },
    { "tex13", "dot3-unit1", s_dot3_unit1 },
    { "tex13", "dot3-errors", s_dot3_errors },
    { "tex13", "border-2d", s_border_2d },
    { "tex13", "border-colours", s_border_colours },
    { "tex13", "border-mip", s_border_mip },
    { "tex13", "border-3d", s_border_3d },
    { "tex13", "border-1d", s_border_1d },
    { "tex13", "border-cube", s_border_cube },
    { "tex13", "border-clampspec", s_border_clampspec },
    { "tex13", "border-state", s_border_state },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial
 * values (scenes.c's reset puts the 2D targets, both units' environments
 * and their combine state back; errors raised here are cleared after it) */
void gls_reset_tex13(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    g->Disable(GL_TEXTURE_1D);
    g->BindTexture(GL_TEXTURE_1D, 0);
    g->Disable(GL_TEXTURE_3D);          /* GL 1.2's: an error before it */
    g->BindTexture(GL_TEXTURE_3D, 0);
    g->BindTexture(GL_TEXTURE_CUBE_MAP, 0);
    set_cc(e, zero4);
    if (e->ext.ActiveTextureARB) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        set_cc(e, zero4);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    }
}
