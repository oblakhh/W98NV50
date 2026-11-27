/* SPDX-License-Identifier: MIT */
/*
 * scenes_tex14.c - the scenes of GL 1.4's texture state
 * (docs/history/plans/gl14-plan.md WP2, section 5; GL 1.4 3.8.7, 3.8.8, 3.8.13,
 * appendix G.11-G.13): `tex14` (mirror: GL_ARB_texture_mirrored_repeat and
 * GL_IBM_texture_mirrored_repeat; crossbar: GL_ARB_texture_env_crossbar;
 * lodbias-object: version 14 only; errors).
 * Written against the GL API and judged against GL's rules (scenes_int.h).
 * A scene runs while its feature is given: version 14, or its row named
 * in GL_EXTENSIONS or pending under GL_OPT_EXT_TEST (gl-gpu,
 * test_gl_scenes), which a call probes; refused while 1.4 is in force or
 * the name is in GL_EXTENSIONS: a FAIL; refused otherwise: "not offered"
 * and no check. The object's LOD bias has no extension: version 14 only.
 *
 * - tex14/mirror: GL_MIRRORED_REPEAT (3.8.7: mirror(f), then clamped as
 *   GL_CLAMP_TO_EDGE) on s, t and both, beside GL_REPEAT, GL_CLAMP_TO_EDGE
 *   and GL_CLAMP, under GL_NEAREST across five periods (-2 to 3) and
 *   GL_LINEAR across the seams, on a 1D texture's s and on a 3D texture's
 *   r, against scenes.c's texture model (the index mirrored in every
 *   second period: the same texels and weights as GL's formula). gl-gpu
 *   runs it once more under GlClampSpec (GL_CLAMP to GL 1.1's letter, the
 *   border blended in beside the mirrored axis).
 * - tex14/crossbar (3.8.13): GL_TEXTUREn as GL_COMBINE's sources: unit 0
 *   reading unit 1's texture, unit 1 reading unit 0's, both at once, as
 *   colour and as alpha sources and through the operands, a unit that
 *   samples only for the other, GL 1.1's GL_MODULATE on the unit read;
 *   each unit's texture at its own coordinates (unit 1's run the other
 *   way); drawn plain and blended by its alpha. A unit that is off as a
 *   source is undefined (3.8.13): gl/ reads (0, 0, 0, 1) (the plan's
 *   D14), judged as such in a check of its own.
 * - tex14/lodbias-object (3.8.8): the object's GL_TEXTURE_LOD_BIAS plus
 *   the unit's (GL_TEXTURE_FILTER_CONTROL), the sum clamped to
 *   GL_MAX_TEXTURE_LOD_BIAS at both ends, one texture on both units with
 *   their own biases (unit 0's level in red, unit 1's in green and blue),
 *   levels of one colour each under GL_NEAREST_MIPMAP_NEAREST at levels
 *   of detail that are powers of two; GL_TEXTURE_BIT and lists.
 * - tex14/errors: the wraps and the bias on every target, read back; what
 *   is refused.
 *
 * No C runtime (gltest links none): the loops are the scene's own.
 */
#include "scenes_int.h"
#include <string.h>                     /* memcpy, memset: hal32/crt.c in gltest */

static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

/* `have`: the feature is given; refused while 1.4 or a row in force: a
 * FAIL, else "not offered" */
static int offered(struct gls *e, int have, const char *row, const char *row2, const char *what)
{
    if (have) return 1;
    if (e->core >= 14 || gls_has_ext(e, row) || (row2 && gls_has_ext(e, row2))) {
        gls_say(e, 0, what, "refused while %s is in force", e->core >= 14 ? "GL 1.4" : row);
        return 0;
    }
    gls_note(e, "not offered: %s", row);
    return 0;
}

static int mirror_given(struct gls *e)
{
    GLuint t = 1499;
    GLenum r;
    err(e);
    e->gl.BindTexture(GL_TEXTURE_2D, t);
    e->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
    r = err(e);
    e->gl.BindTexture(GL_TEXTURE_2D, 0);
    e->gl.DeleteTextures(1, &t);
    return offered(e, r == GL_NO_ERROR, "GL_ARB_texture_mirrored_repeat", "GL_IBM_texture_mirrored_repeat",
                   "GL_MIRRORED_REPEAT");
}

static int mtex_given(struct gls *e)
{
    if (e->ext.ActiveTextureARB && e->ext.MultiTexCoord2fARB) return 1;
    gls_say(e, 0, "glActiveTextureARB, glMultiTexCoord2fARB", "not given: GL_ARB_multitexture is reported");
    return 0;
}

static int crossbar_given(struct gls *e)
{
    GLenum r;
    if (!mtex_given(e)) return 0;
    err(e);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE1);
    r = err(e);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    err(e);
    return offered(e, r == GL_NO_ERROR, "GL_ARB_texture_env_crossbar", NULL, "GL_TEXTURE1 as GL_SOURCE0_RGB");
}

static int units_of(struct gls *e)
{
    GLint n = 0;
    e->gl.GetIntegerv(GL_MAX_TEXTURE_UNITS, &n);
    err(e);
    return n;
}

static double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* ------------------------------------------------------------ mirror */

static struct mt tm;

/* a 1D image (or one of the 3D texture's slices) as the model's row */
static void upload_row(struct gls *e, GLenum target, const struct mt *t)
{
    static unsigned char img[MT_MAX * 4];
    memcpy(img, t->tx[0], (size_t)t->w * 4);
    e->gl.TexImage1D(target, 0, GL_RGBA, t->w, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
}

static void params(struct gls *e, GLenum target, const struct mt *t)
{
    GLfloat b[4];
    int k;
    e->gl.TexParameteri(target, GL_TEXTURE_MIN_FILTER, (GLint)t->minf);
    e->gl.TexParameteri(target, GL_TEXTURE_MAG_FILTER, (GLint)t->magf);
    e->gl.TexParameteri(target, GL_TEXTURE_WRAP_S, (GLint)t->ws);
    e->gl.TexParameteri(target, GL_TEXTURE_WRAP_T, (GLint)t->wt);
    for (k = 0; k < 4; k++) b[k] = (GLfloat)t->border[k];
    e->gl.TexParameterfv(target, GL_TEXTURE_BORDER_COLOR, b);
}

static const double white4[4] = { 1, 1, 1, 1 };

/* a 3D quad over [x0, x1) x [y0, y1) whose r runs from r0 to r1 along x, s
 * and t at the middle */
static void rquad(struct gls *e, int x0, int y0, int x1, int y1, double r0, double r1)
{
    const struct gls_gl *g = &e->gl;
    g->Begin(GL_QUADS);
    g->TexCoord3f(0.5f, 0.5f, (GLfloat)r0); g->Vertex2f((GLfloat)x0, (GLfloat)y0);
    g->TexCoord3f(0.5f, 0.5f, (GLfloat)r1); g->Vertex2f((GLfloat)x1, (GLfloat)y0);
    g->TexCoord3f(0.5f, 0.5f, (GLfloat)r1); g->Vertex2f((GLfloat)x1, (GLfloat)y1);
    g->TexCoord3f(0.5f, 0.5f, (GLfloat)r0); g->Vertex2f((GLfloat)x0, (GLfloat)y1);
    g->End();
}

static void s_mirror(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum w[4][2] = { { GL_MIRRORED_REPEAT, GL_MIRRORED_REPEAT }, { GL_MIRRORED_REPEAT, GL_REPEAT },
                                    { GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT }, { GL_MIRRORED_REPEAT, GL_CLAMP } };
    GLuint names[3] = { 1400, 1401, 1402 };
    unsigned i;
    int pass;
    if (!mirror_given(e)) return;
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    /* 2D, NEAREST: 4 x 4 texels, s and t from -2 to 3 on 20 pixels (a
     * texel a pixel, the pixel centres at the texels' centres) */
    gls_clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_TEXTURE_2D);
    g->BindTexture(GL_TEXTURE_2D, names[0]);
    gls_mt_init(&tm, 4, 4, MB_RGB);
    gls_mt_pattern(&tm, 4, 4, 11);
    tm.minf = tm.magf = GL_NEAREST;
    tm.border[0] = 1;
    tm.border[2] = 1;
    tm.border[3] = 1;
    gls_tex_upload(e, &tm, 0, GL_RGB, GL_RGB);
    for (i = 0; i < 4; i++) {
        int x = 1 + (int)(i % 2) * 22, y = 2 + (int)(i / 2) * 22;
        tm.ws = w[i][0];
        tm.wt = w[i][1];
        gls_tex_params(e, &tm);
        gls_tquad(e, x, y, x + 20, y + 20, -2, -2, 3, 3);
        gls_m_tquad(e, &tm, x, y, x + 20, y + 20, -2, -2, 3, 3, -1, GL_REPLACE, white4, white4, NULL, 2);
    }
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "NEAREST: MIRRORED_REPEAT on s and t, with REPEAT, CLAMP_TO_EDGE and CLAMP, s and t from -2 to 3");
    /* 2D, LINEAR across the seams: s and t from -1.25 to 2.25 on 28
     * pixels (two a texel, the weights a quarter); beside GL_CLAMP with a
     * border colour (blended in under GlClampSpec) */
    gls_clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_TEXTURE_2D);
    tm.minf = tm.magf = GL_LINEAR;
    for (i = 0; i < 2; i++) {
        int x = 1 + (int)i * 30;
        tm.ws = GL_MIRRORED_REPEAT;
        tm.wt = i ? GL_CLAMP : GL_MIRRORED_REPEAT;
        gls_tex_params(e, &tm);
        gls_tquad(e, x, 4, x + 28, 32, -1.25, -1.25, 2.25, 2.25);
        gls_m_tquad(e, &tm, x, 4, x + 28, 32, -1.25, -1.25, 2.25, 2.25, -1, GL_REPLACE, white4, white4, NULL, 2);
    }
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, e->clamp_spec ? "LINEAR across the seams: MIRRORED_REPEAT on both, and on s with GL_CLAMP to the "
                                 "letter"
                               : "LINEAR across the seams: MIRRORED_REPEAT on both, and on s with GL_CLAMP (D3)");
    /* 1D: 8 texels, NEAREST from -1.5 to 2.5 (a texel a pixel) and LINEAR
     * from -0.75 to 1.25 (two pixels a texel) on 32 pixels */
    for (pass = 0; pass < 2; pass++) {
        gls_clear_to(e, 0, 0, 0, 255);
        g->Enable(GL_TEXTURE_1D);
        g->BindTexture(GL_TEXTURE_1D, names[1]);
        gls_mt_init(&tm, 8, 1, MB_RGBA);
        gls_mt_pattern(&tm, 8, 1, 23);
        for (i = 0; i < 8; i++) tm.tx[0][i * 4 + 3] = (unsigned char)(255 - i * 20);
        tm.minf = tm.magf = pass ? GL_LINEAR : GL_NEAREST;
        tm.ws = GL_MIRRORED_REPEAT;
        tm.wt = GL_CLAMP_TO_EDGE;
        params(e, GL_TEXTURE_1D, &tm);
        upload_row(e, GL_TEXTURE_1D, &tm);
        if (pass) {
            gls_tquad(e, 2, 4, 34, 12, -0.75, 0.25, 1.25, 0.75);
            gls_m_tquad(e, &tm, 2, 4, 34, 12, -0.75, 0.25, 1.25, 0.75, -1, GL_REPLACE, white4, white4, NULL, 2);
        } else {
            gls_tquad(e, 2, 4, 34, 12, -1.5, 0.25, 2.5, 0.75);
            gls_m_tquad(e, &tm, 2, 4, 34, 12, -1.5, 0.25, 2.5, 0.75, -1, GL_REPLACE, white4, white4, NULL, 2);
        }
        /* the other way along s */
        gls_tquad(e, 2, 20, 34, 28, 1.25, 0.25, -0.75, 0.75);
        gls_m_tquad(e, &tm, 2, 20, 34, 28, 1.25, 0.25, -0.75, 0.75, -1, GL_REPLACE, white4, white4, NULL, 2);
        g->Disable(GL_TEXTURE_1D);
        gls_check(e, pass ? "1D: LINEAR, s from -0.75 to 1.25 and back"
                          : "1D: NEAREST, s from -1.5 to 2.5, and 1.25 to -0.75");
    }
    /* 3D: r of a 2 x 2 x 8 texture whose slices are one colour each, s and
     * t at the edge; NEAREST from -1.5 to 2.5 and LINEAR from -0.75 to
     * 1.25 on 32 pixels (the model: the slices as a row) */
    if (g->TexImage3D || e->ext.TexImage3DEXT) {
        static unsigned char img[2 * 2 * 8 * 4];
        gl_pfn_TexImage3D ti3 = g->TexImage3D ? g->TexImage3D : (gl_pfn_TexImage3D)e->ext.TexImage3DEXT;
        int z, k;
        gls_mt_init(&tm, 8, 1, MB_RGBA);
        gls_mt_pattern(&tm, 8, 1, 37);
        for (z = 0; z < 8; z++) {
            tm.tx[0][z * 4 + 3] = (unsigned char)(80 + z * 20);
            for (k = 0; k < 16; k++) img[z * 16 + k] = tm.tx[0][z * 4 + (k & 3)];
        }
        for (pass = 0; pass < 2; pass++) {
            gls_clear_to(e, 0, 0, 0, 255);
            g->Enable(GL_TEXTURE_3D);
            g->BindTexture(GL_TEXTURE_3D, names[2]);
            tm.minf = tm.magf = pass ? GL_LINEAR : GL_NEAREST;
            tm.ws = GL_MIRRORED_REPEAT;     /* the model's s is the texture's r */
            tm.wt = GL_CLAMP_TO_EDGE;
            g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, (GLint)tm.minf);
            g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, (GLint)tm.magf);
            g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_MIRRORED_REPEAT);
            ti3(GL_TEXTURE_3D, 0, GL_RGBA, 2, 2, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
            if (pass) {
                rquad(e, 2, 4, 34, 12, -0.75, 1.25);
                gls_m_tquad(e, &tm, 2, 4, 34, 12, -0.75, 0.5, 1.25, 0.5, -1, GL_REPLACE, white4, white4, NULL, 2);
            } else {
                rquad(e, 2, 4, 34, 12, -1.5, 2.5);
                gls_m_tquad(e, &tm, 2, 4, 34, 12, -1.5, 0.5, 2.5, 0.5, -1, GL_REPLACE, white4, white4, NULL, 2);
            }
            g->Disable(GL_TEXTURE_3D);
            gls_check(e, pass ? "3D: LINEAR along r from -0.75 to 1.25" : "3D: NEAREST along r from -1.5 to 2.5");
        }
    } else {
        gls_note(e, "3D textures not given: r not judged");
    }
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->DeleteTextures(3, names);
}

/* ------------------------------------------------------------ crossbar */

/* a unit's environment: GL 1.1's GL_MODULATE (comb 0) or GL_COMBINE with
 * [0] the RGB function, [1] the alpha one */
struct cx {
    int comb;
    GLenum func[2], src[2][3], op[2][3];
    int scale[2];
};

static void cx_init(struct cx *c, GLenum rgb, GLenum alpha)
{
    int al;
    c->comb = 1;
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

static void cx_set(struct gls *e, const struct cx *c)
{
    const struct gls_gl *g = &e->gl;
    int al, n;
    if (!c->comb) {
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        return;
    }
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

/* the unit's result by 3.8.13 (tables 3.24-3.26): tex[n] the source
 * colour of unit n (GL_TEXTURE is unit `self`'s), cc the unit's constant,
 * prim the primary colour, prev the previous unit's result */
static void m_cx(const struct cx *c, int self, const double (*tex)[4], const double *cc, const double *prim,
                 const double *prev, double *o)
{
    double a[2][3][4], v;
    int al, n, k;
    if (!c->comb) {                     /* GL_MODULATE of an RGBA texture */
        for (k = 0; k < 4; k++) o[k] = prev[k] * tex[self][k];
        return;
    }
    for (al = 0; al < 2; al++)
        for (n = 0; n < 3; n++) {
            GLenum s = c->src[al][n], op = c->op[al][n];
            const double *col = s == GL_TEXTURE ? tex[self] : s == GL_CONSTANT ? cc : s == GL_PRIMARY_COLOR ? prim
                              : s == GL_PREVIOUS ? prev : tex[s - GL_TEXTURE0];
            for (k = 0; k < 4; k++) {
                v = op == GL_SRC_COLOR || op == GL_ONE_MINUS_SRC_COLOR ? col[k] : col[3];
                a[al][n][k] = op == GL_ONE_MINUS_SRC_COLOR || op == GL_ONE_MINUS_SRC_ALPHA ? 1 - v : v;
            }
        }
    for (k = 0; k < 4; k++) {
        const double *x, *y, *z;
        al = k == 3;
        x = a[al][0];
        y = a[al][1];
        z = a[al][2];
        switch (c->func[al]) {
        case GL_REPLACE: v = x[k]; break;
        case GL_MODULATE: v = x[k] * y[k]; break;
        case GL_ADD: v = x[k] + y[k]; break;
        case GL_ADD_SIGNED: v = x[k] + y[k] - 0.5; break;
        case GL_SUBTRACT: v = x[k] - y[k]; break;
        default: v = x[k] * z[k] + y[k] * (1 - z[k]); break;    /* GL_INTERPOLATE */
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

static const double primx[4] = { 191 / 255.0, 64 / 255.0, 128 / 255.0, 153 / 255.0 };
static const int bgx[4] = { 64, 128, 32, 64 };
static const double ccx[4][4] = { { 64 / 255.0, 192 / 255.0, 128 / 255.0, 96 / 255.0 },
                                  { 1, 32 / 255.0, 160 / 255.0, 200 / 255.0 },
                                  { 128 / 255.0, 128 / 255.0, 0, 1 },
                                  { 0, 96 / 255.0, 224 / 255.0, 32 / 255.0 } };
static const unsigned char t0x[4][4] = { { 255, 32, 96, 200 }, { 64, 224, 128, 64 }, { 160, 96, 240, 255 },
                                         { 32, 160, 64, 128 } };
static const unsigned char t1x[4][4] = { { 128, 192, 32, 96 }, { 240, 64, 200, 224 }, { 96, 128, 160, 32 },
                                         { 200, 240, 96, 160 } };
static struct mt tx0, tx1;

static void tex2(struct gls *e, struct mt *t, GLuint name, const unsigned char (*b)[4])
{
    int j, k;
    gls_mt_init(t, 2, 2, MB_RGBA);
    t->minf = t->magf = GL_NEAREST;
    for (j = 0; j < 4; j++)
        for (k = 0; k < 4; k++) t->tx[0][j * 4 + k] = b[j][k];
    e->gl.BindTexture(GL_TEXTURE_2D, name);
    gls_tex_params(e, t);
    gls_tex_upload(e, t, 0, GL_RGBA, GL_RGBA);
}

/* where cell k of a 5-pixel grid lies; 0 when it does not fit */
static int cell_at(const struct gls *e, unsigned k, int *x, int *y)
{
    unsigned per = (unsigned)((e->w - 1) / 5);
    *x = 1 + (int)(k % per) * 5;
    *y = 1 + (int)(k / per) * 5;
    return *y + 4 <= e->h;
}

/* One cell of 4 x 4 pixels at (x, y): unit 0 (on0) samples tx0 across it,
 * unit 1 (on1) tx1 at coordinates the other way round, under u0 and u1
 * with constants cc0 and cc1; the primary colour primx. A unit that is off
 * reads as (0, 0, 0, 1) where another names it (D14) and passes the
 * colour on. Drawn and modelled; bg not NULL: blended by its alpha over
 * that stored colour. */
static void cell(struct gls *e, int x, int y, int on0, const struct cx *u0, const double *cc0, int on1,
                 const struct cx *u1, const double *cc1, const int *bg)
{
    const struct gls_gl *g = &e->gl;
    gl_pfn_MultiTexCoord2fARB mt2 = e->ext.MultiTexCoord2fARB;
    int xx, yy, k;
    if (on0) g->Enable(GL_TEXTURE_2D);
    else g->Disable(GL_TEXTURE_2D);
    cx_set(e, u0);
    set_cc(e, cc0);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    if (on1) g->Enable(GL_TEXTURE_2D);
    else g->Disable(GL_TEXTURE_2D);
    cx_set(e, u1);
    set_cc(e, cc1);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Begin(GL_QUADS);
    mt2(GL_TEXTURE0_ARB, 0, 0); mt2(GL_TEXTURE1_ARB, 1, 1); g->Vertex2f((GLfloat)x, (GLfloat)y);
    mt2(GL_TEXTURE0_ARB, 1, 0); mt2(GL_TEXTURE1_ARB, 0, 1); g->Vertex2f((GLfloat)(x + 4), (GLfloat)y);
    mt2(GL_TEXTURE0_ARB, 1, 1); mt2(GL_TEXTURE1_ARB, 0, 0); g->Vertex2f((GLfloat)(x + 4), (GLfloat)(y + 4));
    mt2(GL_TEXTURE0_ARB, 0, 1); mt2(GL_TEXTURE1_ARB, 1, 0); g->Vertex2f((GLfloat)x, (GLfloat)(y + 4));
    g->End();
    for (yy = y; yy < y + 4; yy++)
        for (xx = x; xx < x + 4; xx++) {
            double fx = (xx + 0.5 - x) / 4, fy = (yy + 0.5 - y) / 4, tex[2][4], c0[4], c1[4], o[4];
            if (on0) gls_mt_sample(e, &tx0, fx, fy, -1, tex[0]);
            else { tex[0][0] = tex[0][1] = tex[0][2] = 0; tex[0][3] = 1; }
            if (on1) gls_mt_sample(e, &tx1, 1 - fx, 1 - fy, -1, tex[1]);
            else { tex[1][0] = tex[1][1] = tex[1][2] = 0; tex[1][3] = 1; }
            if (on0) m_cx(u0, 0, (const double (*)[4])tex, cc0, primx, primx, c0);
            else memcpy(c0, primx, sizeof c0);
            if (on1) m_cx(u1, 1, (const double (*)[4])tex, cc1, primx, c0, c1);
            else memcpy(c1, c0, sizeof c1);
            if (bg) gls_m_over(e, c1, bg, o);
            else for (k = 0; k < 4; k++) o[k] = c1[k];
            gls_m_set(e, xx, yy, o, 2);
        }
}

/* the environments of the crossbar cells: [v][0] unit 0's, [v][1] unit 1's */
static void cx_case(unsigned v, struct cx *u)
{
    cx_init(&u[0], GL_REPLACE, GL_REPLACE);
    cx_init(&u[1], GL_MODULATE, GL_MODULATE);
    switch (v) {
    case 0:                             /* unit 0 shows unit 1's texture; unit 1 modulates by its own again */
        u[0].src[0][0] = GL_TEXTURE1;
        u[0].src[1][0] = GL_TEXTURE1;
        break;
    case 1:                             /* unit 1 reads unit 0's texture, its own in alpha */
        cx_init(&u[0], GL_MODULATE, GL_MODULATE);
        u[0].src[0][1] = GL_PRIMARY_COLOR;
        u[0].src[1][1] = GL_PRIMARY_COLOR;
        cx_init(&u[1], GL_REPLACE, GL_MODULATE);
        u[1].src[0][0] = GL_TEXTURE0;
        break;
    case 2:                             /* both at once: each reads the other's */
        cx_init(&u[0], GL_INTERPOLATE, GL_REPLACE);
        u[0].src[0][0] = GL_TEXTURE1;
        u[0].src[0][1] = GL_TEXTURE0;
        u[0].src[0][2] = GL_CONSTANT;
        u[0].src[1][0] = GL_TEXTURE1;
        cx_init(&u[1], GL_ADD, GL_SUBTRACT);
        u[1].src[0][0] = GL_TEXTURE0;
        u[1].op[0][0] = GL_ONE_MINUS_SRC_COLOR;
        u[1].src[0][1] = GL_PREVIOUS;
        u[1].src[1][0] = GL_TEXTURE;
        u[1].src[1][1] = GL_TEXTURE0;
        break;
    case 3:                             /* alpha sources and operands */
        cx_init(&u[0], GL_MODULATE, GL_REPLACE);
        u[0].src[0][0] = GL_TEXTURE1;
        u[0].op[0][0] = GL_SRC_ALPHA;
        u[0].src[0][1] = GL_TEXTURE;
        u[0].src[1][0] = GL_TEXTURE1;
        u[0].op[1][0] = GL_ONE_MINUS_SRC_ALPHA;
        cx_init(&u[1], GL_INTERPOLATE, GL_MODULATE);
        u[1].src[0][0] = GL_PREVIOUS;
        u[1].src[0][1] = GL_TEXTURE0;
        u[1].src[0][2] = GL_TEXTURE1;   /* its own by name */
        u[1].op[0][2] = GL_ONE_MINUS_SRC_ALPHA;
        u[1].src[1][0] = GL_TEXTURE0;
        u[1].op[1][0] = GL_ONE_MINUS_SRC_ALPHA;
        u[1].src[1][1] = GL_PREVIOUS;
        break;
    case 4:                             /* unit 0 samples only for unit 1 */
        cx_init(&u[0], GL_ADD, GL_REPLACE);
        u[0].src[0][0] = GL_PRIMARY_COLOR;
        u[0].src[0][1] = GL_CONSTANT;
        u[0].src[1][0] = GL_PRIMARY_COLOR;
        cx_init(&u[1], GL_MODULATE, GL_MODULATE);
        u[1].src[0][0] = GL_TEXTURE0;
        u[1].src[1][0] = GL_TEXTURE0;
        u[1].src[1][1] = GL_TEXTURE;
        break;
    case 5:                             /* GL 1.1's GL_MODULATE on unit 0, read by unit 1 by name */
        u[0].comb = 0;
        cx_init(&u[1], GL_SUBTRACT, GL_ADD);
        u[1].src[0][0] = GL_TEXTURE1;
        u[1].src[0][1] = GL_TEXTURE0;
        u[1].src[1][0] = GL_TEXTURE0;
        u[1].op[1][0] = GL_ONE_MINUS_SRC_ALPHA;
        u[1].src[1][1] = GL_PREVIOUS;
        break;
    default:                            /* unit 1 at twice its scale, unit 0's texture as its constant's partner */
        cx_init(&u[1], GL_MODULATE, GL_ADD_SIGNED);
        u[1].src[0][0] = GL_TEXTURE0;
        u[1].src[0][1] = GL_CONSTANT;
        u[1].src[1][0] = GL_TEXTURE0;
        u[1].src[1][1] = GL_PREVIOUS;
        u[1].scale[0] = 2;
        u[1].scale[1] = 2;
        u[0].src[0][0] = GL_PREVIOUS;
        break;
    }
}

static void pass_begin(struct gls *e, int pass)
{
    gls_clear_to(e, bgx[0], bgx[1], bgx[2], bgx[3]);
    e->gl.Color4f((GLfloat)primx[0], (GLfloat)primx[1], (GLfloat)primx[2], (GLfloat)primx[3]);
    if (pass) {
        e->gl.Enable(GL_BLEND);
        e->gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
}

static void units_off(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    g->Disable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Disable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Disable(GL_BLEND);
    g->Color4f(1, 1, 1, 1);
}

static void textures(struct gls *e)
{
    tex2(e, &tx0, 1410, t0x);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    tex2(e, &tx1, 1411, t1x);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
}

static void s_crossbar(struct gls *e)
{
    unsigned v, l, k;
    int pass;
    if (!crossbar_given(e)) return;
    for (pass = 0; pass < 2; pass++) {
        pass_begin(e, pass);
        textures(e);
        k = 0;
        for (v = 0; v < 7; v++)
            for (l = 0; l < 4; l++) {
                struct cx u[2];
                int x, y;
                if (!cell_at(e, k++, &x, &y)) continue;
                cx_case(v, u);
                cell(e, x, y, 1, &u[0], ccx[l], 1, &u[1], ccx[(l + 1) & 3], pass ? bgx : NULL);
            }
        units_off(e);
        gls_check(e, pass ? "GL_TEXTURE0 and GL_TEXTURE1 as GL_COMBINE's sources: each unit the other's, both, "
                            "alpha, a unit sampling for the other, blended by its alpha"
                          : "GL_TEXTURE0 and GL_TEXTURE1 as GL_COMBINE's sources: each unit the other's, both, "
                            "alpha, a unit sampling for the other");
    }
    /* a unit that is off as the source (undefined, 3.8.13): gl/ reads
     * (0, 0, 0, 1) (D14). Unit 0 names unit 1 while unit 1 is off; unit 1
     * names unit 0 while unit 0 is off */
    for (pass = 0; pass < 2; pass++) {
        pass_begin(e, pass);
        textures(e);
        k = 0;
        for (v = 0; v < 2; v++)
            for (l = 0; l < 4; l++) {
                struct cx u[2];
                int x, y;
                if (!cell_at(e, k++, &x, &y)) continue;
                cx_init(&u[0], GL_ADD, GL_REPLACE);
                cx_init(&u[1], GL_ADD, GL_MODULATE);
                if (v == 0) {
                    u[0].src[0][0] = GL_TEXTURE1;
                    u[0].src[0][1] = l & 1 ? GL_CONSTANT : GL_TEXTURE;
                    u[0].src[1][0] = GL_TEXTURE1;
                } else {
                    u[1].src[0][0] = GL_TEXTURE0;
                    u[1].src[1][0] = GL_TEXTURE0;
                    u[1].src[1][1] = l & 1 ? GL_PREVIOUS : GL_TEXTURE;
                }
                cell(e, x, y, v == 0, &u[0], ccx[l], v == 1, &u[1], ccx[(l + 2) & 3], pass ? bgx : NULL);
            }
        units_off(e);
        gls_check(e, pass ? "a unit that is off as the source: (0, 0, 0, 1) (D14), blended by its alpha"
                          : "a unit that is off as the source: (0, 0, 0, 1) (D14)");
    }
    {
        GLuint t[2] = { 1410, 1411 };
        e->gl.DeleteTextures(2, t);
    }
}

/* ------------------------------------------------------------ the object's LOD bias */

/* level l's one colour (distinct at 5 and 6 bits) */
static unsigned char lv_byte(int l) { return (unsigned char)(40 * l + 10); }

/* the level GL_NEAREST_MIPMAP_NEAREST takes at lambda (3.8.8, c = 0 under
 * a GL_NEAREST magnification), q the last */
static int level_of(double lambda, int q)
{
    int d = 0;
    if (lambda > 0.5) {
        double v = lambda + 0.5;
        d = (int)v;
        if ((double)d < v) d++;         /* ceil */
        d--;
    }
    return d > q ? q : d;
}

static double clampb(double v, double m) { return v < -m ? -m : v > m ? m : v; }

/* GL_TEXTURE_LOD_BIAS of the bound 2D texture */
static GLfloat obj_bias(struct gls *e)
{
    GLfloat f = -999.0f;
    e->gl.GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, &f);
    return f;
}

static void s_lodbias_object(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    /* the level of detail before the biases (2^lb texels a pixel on each
     * axis), the object's bias, the two units' */
    static const struct { int lb; double obj, u0, u1; } c[10] = {
        { 0, 0, 0, 0 }, { 0, 2, 0, 1 }, { 0, -1, 4, 2 }, { 2, -2, 0, 3 }, { 3, 1.5, -0.5, 1.5 },
        { -10, 10, 10, 3 }, { 16, -10, -7, -4 }, { -10, 100, 0, -95 }, { 0, 0, 2, 5 }, { 1, 0.5, 0.5, -2.5 } };
    static unsigned char img[64 * 64 * 4];
    gl_pfn_MultiTexCoord2fARB mt2;
    GLfloat maxb = 0, f;
    GLuint name = 1420, list;
    double s1;
    int i, l, x, y, k;
    if (!gls_core(e, 14) || !mtex_given(e)) return;
    mt2 = e->ext.MultiTexCoord2fARB;
    g->GetFloatv(GL_MAX_TEXTURE_LOD_BIAS, &maxb);
    gls_say(e, err(e) == GL_NO_ERROR && maxb >= 2, "GL_MAX_TEXTURE_LOD_BIAS", "%d (at least 2, table 6.27)", (int)maxb);
    gls_clear_to(e, 0, 0, 0, 255);
    g->BindTexture(GL_TEXTURE_2D, name);
    for (l = 0; l < 7; l++) {
        int n = 64 >> l;
        for (k = 0; k < n * n * 4; k++) img[k] = (k & 3) == 3 ? 255 : lv_byte(l);
        g->TexImage2D(GL_TEXTURE_2D, l, GL_RGBA, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    }
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    /* unit 1: the same texture; red from unit 0 (PREVIOUS), green and blue its own */
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    g->BindTexture(GL_TEXTURE_2D, name);
    g->Enable(GL_TEXTURE_2D);
    {
        static const GLfloat sel[4] = { 1, 0, 0, 0 };
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_INTERPOLATE);
        g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_PREVIOUS);
        g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_TEXTURE);
        g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE2_RGB, GL_CONSTANT);
        g->TexEnvi(GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_SRC_COLOR);
        g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
        g->TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, sel);
    }
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    for (i = 0; i < 10; i++) {
        double lam0, lam1, o[4];
        int d0, d1, xx, yy;
        x = 1 + (i % 6) * 10;
        y = 2 + (i / 6) * 10;
        if (y + 8 > e->h) continue;
        g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, (GLfloat)c[i].obj);
        g->TexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, (GLfloat)c[i].u0);
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        g->TexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, (GLfloat)c[i].u1);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        /* 8 pixels over 8 * 2^lb texels of level 0 */
        s1 = 1.0 / 8;
        for (k = 0; k < c[i].lb; k++) s1 *= 2;
        for (k = 0; k > c[i].lb; k--) s1 /= 2;
        g->Begin(GL_QUADS);
        mt2(GL_TEXTURE0_ARB, 0, 0); mt2(GL_TEXTURE1_ARB, 0, 0); g->Vertex2f((GLfloat)x, (GLfloat)y);
        mt2(GL_TEXTURE0_ARB, (GLfloat)s1, 0); mt2(GL_TEXTURE1_ARB, (GLfloat)s1, 0);
        g->Vertex2f((GLfloat)(x + 8), (GLfloat)y);
        mt2(GL_TEXTURE0_ARB, (GLfloat)s1, (GLfloat)s1); mt2(GL_TEXTURE1_ARB, (GLfloat)s1, (GLfloat)s1);
        g->Vertex2f((GLfloat)(x + 8), (GLfloat)(y + 8));
        mt2(GL_TEXTURE0_ARB, 0, (GLfloat)s1); mt2(GL_TEXTURE1_ARB, 0, (GLfloat)s1);
        g->Vertex2f((GLfloat)x, (GLfloat)(y + 8));
        g->End();
        lam0 = c[i].lb + clampb(c[i].obj + c[i].u0, maxb);
        lam1 = c[i].lb + clampb(c[i].obj + c[i].u1, maxb);
        d0 = level_of(lam0, 6);
        d1 = level_of(lam1, 6);
        o[0] = lv_byte(d0) / 255.0;
        o[1] = o[2] = lv_byte(d1) / 255.0;
        o[3] = 1;
        for (yy = y; yy < y + 8; yy++)
            for (xx = x; xx < x + 8; xx++) gls_m_set(e, xx, yy, o, 1);
    }
    gls_check(e, "the level by the object's bias plus each unit's, clamped to GL_MAX_TEXTURE_LOD_BIAS (red: unit 0, "
                 "green and blue: unit 1, one texture)");
    /* kept as given (not clamped), per object */
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 100.0f);
    f = obj_bias(e);
    gls_say(e, err(e) == GL_NO_ERROR && f == 100.0f, "GL_TEXTURE_LOD_BIAS", "100 kept as given: %d", (int)f);
    /* GL_TEXTURE_BIT: the bound object's bias pushed and popped */
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 1.5f);
    g->PushAttrib(GL_TEXTURE_BIT);
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, -4.0f);
    g->PopAttrib();
    f = obj_bias(e);
    gls_say(e, err(e) == GL_NO_ERROR && f == 1.5f, "GL_TEXTURE_BIT", "the object's bias after a pop: %d/2 (want 3/2)",
            (int)(f * 2));
    /* a list: compiled and executed when called */
    list = g->GenLists(1);
    g->NewList(list, GL_COMPILE);
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, -2.25f);
    g->EndList();
    f = obj_bias(e);
    g->CallList(list);
    gls_say(e, err(e) == GL_NO_ERROR && f == 1.5f && obj_bias(e) == -2.25f, "glNewList",
            "compiled, not executed (%d/4), then called (%d/4)", (int)(f * 4), (int)(obj_bias(e) * 4));
    g->DeleteLists(list, 1);
    /* the drawing after them: one cell at the popped bias (unit 0: level 2 at lb 0 with 0.5) */
    gls_clear_to(e, 0, 0, 0, 255);
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 1.5f);
    g->TexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, 0.5f);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    g->TexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, -1.5f);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Begin(GL_QUADS);
    mt2(GL_TEXTURE0_ARB, 0, 0); mt2(GL_TEXTURE1_ARB, 0, 0); g->Vertex2f(4, 4);
    mt2(GL_TEXTURE0_ARB, 0.125f, 0); mt2(GL_TEXTURE1_ARB, 0.125f, 0); g->Vertex2f(12, 4);
    mt2(GL_TEXTURE0_ARB, 0.125f, 0.125f); mt2(GL_TEXTURE1_ARB, 0.125f, 0.125f); g->Vertex2f(12, 12);
    mt2(GL_TEXTURE0_ARB, 0, 0.125f); mt2(GL_TEXTURE1_ARB, 0, 0.125f); g->Vertex2f(4, 12);
    g->End();
    {
        double o[4];
        int xx, yy;
        o[0] = lv_byte(2) / 255.0;
        o[1] = o[2] = lv_byte(0) / 255.0;
        o[3] = 1;
        for (yy = 4; yy < 12; yy++)
            for (xx = 4; xx < 12; xx++) gls_m_set(e, xx, yy, o, 1);
    }
    gls_check(e, "the object's bias 1.5 with the units' 0.5 and -1.5: levels 2 and 0");
    /* back */
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 0.0f);
    g->TexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, 0.0f);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Disable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    g->TexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, 0.0f);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    {
        static const GLfloat zero[4] = { 0, 0, 0, 0 };
        g->TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, zero);
    }
    g->Disable(GL_TEXTURE_2D);
    g->BindTexture(GL_TEXTURE_2D, 0);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ errors and state */

static GLint tparam(struct gls *e, GLenum target, GLenum pname)
{
    GLint v = -1;
    e->gl.GetTexParameteriv(target, pname, &v);
    return v;
}

static void s_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum targets[4] = { GL_TEXTURE_1D, GL_TEXTURE_2D, GL_TEXTURE_3D, GL_TEXTURE_CUBE_MAP };
    static const GLenum wraps[3] = { GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R };
    GLuint names[4] = { 1430, 1431, 1432, 1433 };
    unsigned i, j, bad = 0;
    int mirror, cross, units;
    GLint v;
    GLfloat f;
    err(e);
    mirror = mirror_given(e);
    /* the wrap on every target and axis, read back; refused as a filter
     * and the enum after it as a wrap, the wrap kept */
    if (mirror) {
        for (i = 0; i < 4; i++) {
            g->BindTexture(targets[i], names[i]);
            for (j = 0; j < 3; j++) {
                g->TexParameteri(targets[i], wraps[j], GL_MIRRORED_REPEAT);
                if (err(e) != GL_NO_ERROR || tparam(e, targets[i], wraps[j]) != GL_MIRRORED_REPEAT) bad++;
            }
        }
        gls_say(e, !bad, "GL_MIRRORED_REPEAT", "on s, t and r of the 1D, 2D, 3D and cube map targets: %u wrong", bad);
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_MIRRORED_REPEAT);
        gls_expect_error(e, GL_INVALID_ENUM, "GL_MIRRORED_REPEAT as GL_TEXTURE_MIN_FILTER");
        g->BindTexture(GL_TEXTURE_2D, names[1]);
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT + 1);
        gls_expect_error(e, GL_INVALID_ENUM, "GL_MIRRORED_REPEAT + 1 as a wrap");
        gls_say(e, tparam(e, GL_TEXTURE_2D, GL_TEXTURE_WRAP_S) == GL_MIRRORED_REPEAT, "GL_TEXTURE_WRAP_S",
                "kept after the error");
        /* pushed and popped with the bound object's parameters */
        g->PushAttrib(GL_TEXTURE_BIT);
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        g->PopAttrib();
        gls_say(e, err(e) == GL_NO_ERROR && tparam(e, GL_TEXTURE_2D, GL_TEXTURE_WRAP_S) == GL_MIRRORED_REPEAT,
                "GL_TEXTURE_BIT", "GL_MIRRORED_REPEAT restored");
    }
    /* the crossbar's sources: a unit beyond GL_MAX_TEXTURE_UNITS refused, the source kept */
    cross = crossbar_given(e);
    if (cross) {
        units = units_of(e);
        bad = 0;
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PREVIOUS);
        for (i = 0; i < (unsigned)units; i++) {
            g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE2_ALPHA, (GLint)(GL_TEXTURE0 + i));
            g->GetTexEnviv(GL_TEXTURE_ENV, GL_SOURCE2_ALPHA, &v);
            if (err(e) != GL_NO_ERROR || v != (GLint)(GL_TEXTURE0 + i)) bad++;
        }
        gls_say(e, !bad, "GL_SOURCE2_ALPHA", "GL_TEXTURE0 .. GL_TEXTURE%d taken and read back: %u wrong", units - 1,
                bad);
        g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, (GLint)(GL_TEXTURE0 + (GLenum)units));
        gls_expect_error(e, GL_INVALID_ENUM, "GL_TEXTURE0 + GL_MAX_TEXTURE_UNITS as a source");
        g->GetTexEnviv(GL_TEXTURE_ENV, GL_SOURCE1_RGB, &v);
        gls_say(e, v == GL_PREVIOUS, "GL_SOURCE1_RGB", "kept after the error: %x", v);
        g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE2_ALPHA, GL_CONSTANT);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        err(e);
    }
    /* the object's bias: initially 0 on every target, any value kept, the
     * integer query rounded; not a name of GL_TEXTURE_ENV; refused below 1.4 */
    if (e->core >= 14) {
        bad = 0;
        for (i = 0; i < 4; i++) {
            g->BindTexture(targets[i], names[i]);
            f = -1;
            g->GetTexParameterfv(targets[i], GL_TEXTURE_LOD_BIAS, &f);
            if (err(e) != GL_NO_ERROR || f != 0) bad++;
            g->TexParameterf(targets[i], GL_TEXTURE_LOD_BIAS, -1000.0f);
            g->GetTexParameterfv(targets[i], GL_TEXTURE_LOD_BIAS, &f);
            if (err(e) != GL_NO_ERROR || f != -1000.0f) bad++;
            g->TexParameterf(targets[i], GL_TEXTURE_LOD_BIAS, 2.75f);
            if (tparam(e, targets[i], GL_TEXTURE_LOD_BIAS) != 3) bad++;
            g->TexParameteri(targets[i], GL_TEXTURE_LOD_BIAS, -2);
            g->GetTexParameterfv(targets[i], GL_TEXTURE_LOD_BIAS, &f);
            if (err(e) != GL_NO_ERROR || f != -2.0f) bad++;
        }
        gls_say(e, !bad, "GL_TEXTURE_LOD_BIAS", "initially 0, -1000 kept, 2.75 read as the integer 3, -2 by "
                "glTexParameteri, on the 1D, 2D, 3D and cube map targets: %u wrong", bad);
        g->TexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_LOD_BIAS, 1.0f);
        gls_expect_error(e, GL_INVALID_ENUM, "GL_TEXTURE_LOD_BIAS of GL_TEXTURE_ENV");
        g->Begin(GL_POINTS);
        g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 1.0f);
        g->End();
        gls_expect_error(e, GL_INVALID_OPERATION, "glTexParameterf(GL_TEXTURE_LOD_BIAS) inside glBegin");
    } else {
        g->BindTexture(GL_TEXTURE_2D, names[1]);
        g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 1.0f);
        gls_expect_error(e, GL_INVALID_ENUM, "the object's GL_TEXTURE_LOD_BIAS below GL 1.4");
        g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, &f);
        gls_expect_error(e, GL_INVALID_ENUM, "glGetTexParameterfv(GL_TEXTURE_LOD_BIAS) below GL 1.4");
    }
    for (i = 0; i < 4; i++) g->BindTexture(targets[i], 0);
    g->DeleteTextures(4, names);
    err(e);
}

const struct gls_scene gls_scenes_tex14[] = {
    { "tex14", "mirror", s_mirror },
    { "tex14", "crossbar", s_crossbar },
    { "tex14", "lodbias-object", s_lodbias_object },
    { "tex14", "errors", s_errors },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_tex14(struct gls *e)
{
    (void)e;
}
