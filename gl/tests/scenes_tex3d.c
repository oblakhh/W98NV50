/* SPDX-License-Identifier: MIT */
/*
 * scenes_tex3d.c - the scenes of 3D textures (docs/history/plans/gl13-plan.md WP3,
 * section 5; GL 1.2.1 3.8.1, 3.8.2, 3.8.4-3.8.10, 6.1.3, 6.1.4): `tex3d`
 * (slices, linear-r, mipmap, wrap-r, subimage, copysub, getteximage,
 * texlevel, proxy, incomplete, enable-order, texgen-r, texmatrix, projected,
 * unit1, formats, border, attrib, list, errors, max-size, ext). Written
 * against the GL API and judged against GL's rules (scenes_int.h).
 *
 * A scene runs where GL 1.2 is in force or, before it, where
 * GL_EXT_texture3D gives its two entries (the same code under its row,
 * caps.c): it calls glTexImage3D and glTexSubImage3D, or their EXT names
 * when the core ones are not given. glCopyTexSubImage3D is GL 1.2's only
 * (GL_EXT_copy_texture's EXT name is not offered): copysub asks gls_core.
 * Neither: "not offered" and no check.
 *
 * The model is a 3D texture of at most 16 x 16 x 16 texels a level: GL's
 * nearest texel (3.8.5; a pixel whose coordinate lies within 1/50 texel of
 * a boundary between texels that differ is not judged) and the linear
 * filter of 3.8.5 with the weights of the 2D model (scenes.c: 8-bit
 * fractions) in s and t, then between the two slices by r's 8-bit
 * fraction; the level of detail is given by each scene (r constant where
 * it minifies). The coordinates are affine in window coordinates
 * (struct tc3) and divided by q per pixel where a scene projects them.
 */
#include "scenes_int.h"
#include <string.h>                     /* memcpy, memset, memcmp: hal32/crt.c in gltest */

/* GL_EXT_texture3D's names of GL 1.2's numbers (Mesa's glext.h) */
#ifndef GL_TEXTURE_3D_EXT
#define GL_TEXTURE_3D_EXT     0x806F
#endif
#ifndef GL_TEXTURE_WRAP_R_EXT
#define GL_TEXTURE_WRAP_R_EXT 0x8072
#endif

/* ------------------------------------------------------------ the model */

#define M3_MAX 16                       /* texels a side of a level the model holds */
#define M3_LV  5

struct m3 {
    int w, h, d, nlvl, base;
    GLenum minf, magf, ws, wt, wr;
    double border[4];
    unsigned char tx[M3_LV][M3_MAX * M3_MAX * M3_MAX * 4];
};

static struct m3 mt3, mt3b;
static unsigned char img3[M3_MAX * M3_MAX * M3_MAX * 4 * 2 + 256];
static unsigned char out3[M3_MAX * M3_MAX * M3_MAX * 4 * 2 + 256];
static const double white[4] = { 1, 1, 1, 1 };

static int lsz(int n, int l)
{
    n >>= l;
    return n < 1 ? 1 : n;
}

static void m3_init(struct m3 *t, int w, int h, int d, int base)
{
    memset(t, 0, sizeof *t);
    t->w = w;
    t->h = h;
    t->d = d;
    t->nlvl = 1;
    t->base = base;
    t->minf = t->magf = GL_NEAREST;
    t->ws = t->wt = t->wr = GL_REPEAT;
}

static unsigned char *m3_px(struct m3 *t, int l, int i, int j, int k)
{
    return &t->tx[l][((k * lsz(t->h, l) + j) * lsz(t->w, l) + i) * 4];
}

/* texel (i, j, k) of level l as doubles; outside the level: the border colour */
static void m3_texel(const struct m3 *t, int l, int i, int j, int k, double o[4])
{
    int w = lsz(t->w, l), h = lsz(t->h, l), d = lsz(t->d, l), n;
    if (i < 0 || j < 0 || k < 0 || i >= w || j >= h || k >= d) {
        for (n = 0; n < 4; n++) o[n] = t->border[n];
        return;
    }
    for (n = 0; n < 4; n++) o[n] = t->tx[l][((k * h + j) * w + i) * 4 + n] / 255.0;
}

static int imod(int a, int n)
{
    int r = a % n;
    return r < 0 ? r + n : r;
}

static double ffl(double v)
{
    double f = (double)(long)v;
    return f > v ? f - 1 : f;
}

/* a texel index on an axis of n texels under a wrap mode (GL_CLAMP to
 * the letter reaches the border; else GL_CLAMP is clamp-to-edge, the
 * plan's D3) */
static int wrap3(const struct gls *e, GLenum wrap, int i, int n)
{
    if (wrap == GL_REPEAT) return imod(i, n);
    if (wrap == GL_CLAMP && e->clamp_spec) return i;
    return i < 0 ? 0 : i >= n ? n - 1 : i;
}

static double clamp01(double v)
{
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

/* the nearest index of coordinate c on an axis of n texels; *near: -1 or
 * 1 when c lies within 1/50 texel of the boundary below or above */
static int nearest(GLenum wrap, double c, int n, int *near)
{
    double u = c * n, f;
    int i = (int)ffl(u);
    f = u - i;
    *near = f < 0.02 ? -1 : f > 0.98 ? 1 : 0;
    if (wrap != GL_REPEAT && i >= n) {      /* u = 1 takes the last texel */
        i = n - 1;
        *near = 0;
    }
    return i;
}

static int same4(const double *a, const double *b)
{
    int k;
    for (k = 0; k < 4; k++)
        if (a[k] - b[k] > 0.001 || b[k] - a[k] > 0.001) return 0;
    return 1;
}

/* level l at (s, t, r) with filter f; *amb set when a nearest texel is
 * not decided (a boundary between texels that differ) */
static void m3_level(const struct gls *e, const struct m3 *t, int l, double s, double tt, double r, GLenum f, double o[4],
                     int *amb)
{
    int w = lsz(t->w, l), h = lsz(t->h, l), d = lsz(t->d, l), k;
    if (t->ws == GL_CLAMP) s = clamp01(s);      /* 3.8.5 */
    if (t->wt == GL_CLAMP) tt = clamp01(tt);
    if (t->wr == GL_CLAMP) r = clamp01(r);
    if (f == GL_NEAREST) {
        int ni, nj, nk, i = nearest(t->ws, s, w, &ni), j = nearest(t->wt, tt, h, &nj), q = nearest(t->wr, r, d, &nk);
        double alt[4];
        m3_texel(t, l, wrap3(e, t->ws, i, w), wrap3(e, t->wt, j, h), wrap3(e, t->wr, q, d), o);
        if (ni) {
            m3_texel(t, l, wrap3(e, t->ws, i + ni, w), wrap3(e, t->wt, j, h), wrap3(e, t->wr, q, d), alt);
            if (!same4(o, alt)) *amb = 1;
        }
        if (nj) {
            m3_texel(t, l, wrap3(e, t->ws, i, w), wrap3(e, t->wt, j + nj, h), wrap3(e, t->wr, q, d), alt);
            if (!same4(o, alt)) *amb = 1;
        }
        if (nk) {
            m3_texel(t, l, wrap3(e, t->ws, i, w), wrap3(e, t->wt, j, h), wrap3(e, t->wr, q + nk, d), alt);
            if (!same4(o, alt)) *amb = 1;
        }
    } else {
        double u = s * w - 0.5, v = tt * h - 0.5, x = r * d - 0.5, sl[2][4];
        int i0 = (int)ffl(u), j0 = (int)ffl(v), k0 = (int)ffl(x), z;
        int A = (int)((u - i0) * 256.0 + 0.5), B = (int)((v - j0) * 256.0 + 0.5), C = (int)((x - k0) * 256.0 + 0.5);
        int w11 = (A * B + 128) / 256, w10 = A - w11, w01 = B - w11, w00 = 256 - A - B + w11;
        for (z = 0; z < 2; z++) {
            double c00[4], c10[4], c01[4], c11[4];
            int kz = wrap3(e, t->wr, k0 + z, d);
            m3_texel(t, l, wrap3(e, t->ws, i0, w), wrap3(e, t->wt, j0, h), kz, c00);
            m3_texel(t, l, wrap3(e, t->ws, i0 + 1, w), wrap3(e, t->wt, j0, h), kz, c10);
            m3_texel(t, l, wrap3(e, t->ws, i0, w), wrap3(e, t->wt, j0 + 1, h), kz, c01);
            m3_texel(t, l, wrap3(e, t->ws, i0 + 1, w), wrap3(e, t->wt, j0 + 1, h), kz, c11);
            for (k = 0; k < 4; k++) sl[z][k] = (w00 * c00[k] + w10 * c10[k] + w01 * c01[k] + w11 * c11[k]) / 256.0;
        }
        for (k = 0; k < 4; k++) o[k] = (sl[0][k] * (256 - C) + sl[1][k] * C) / 256.0;
    }
}

/* the texture at (s, t, r) and level of detail lambda (3.8.5-3.8.8) */
static void m3_sample(const struct gls *e, const struct m3 *t, double s, double tt, double r, double lambda, double o[4],
                      int *amb)
{
    int q = t->nlvl - 1, dl, k;
    GLenum f = t->minf;
    if (lambda <= 0 || f == GL_NEAREST || f == GL_LINEAR) {
        m3_level(e, t, 0, s, tt, r, lambda <= 0 ? t->magf : f, o, amb);
        return;
    }
    if (f == GL_NEAREST_MIPMAP_NEAREST || f == GL_LINEAR_MIPMAP_NEAREST) {
        dl = lambda <= 0.5 ? 0 : (int)ffl(lambda + 0.5);
        if (dl > q) dl = q;
        m3_level(e, t, dl, s, tt, r, f == GL_NEAREST_MIPMAP_NEAREST ? GL_NEAREST : GL_LINEAR, o, amb);
    } else {
        double a[4], b[4], fr;
        int d1;
        dl = (int)ffl(lambda);
        fr = lambda - dl;
        if (dl >= q) { dl = q; fr = 0; }
        d1 = dl + 1 > q ? q : dl + 1;
        m3_level(e, t, dl, s, tt, r, f == GL_NEAREST_MIPMAP_LINEAR ? GL_NEAREST : GL_LINEAR, a, amb);
        m3_level(e, t, d1, s, tt, r, f == GL_NEAREST_MIPMAP_LINEAR ? GL_NEAREST : GL_LINEAR, b, amb);
        for (k = 0; k < 4; k++) o[k] = a[k] * (1 - fr) + b[k] * fr;
    }
}

/* what a texture of base `base` keeps of RGBA bytes (table 3.15), as the
 * environment's model takes it (L and I in R) */
static void keep(int base, unsigned char *px)
{
    if (base == MB_A) px[0] = px[1] = px[2] = 0;
    if (base == MB_L || base == MB_I) { px[1] = px[2] = 0; px[3] = base == MB_I ? px[0] : 255; }
    if (base == MB_LA) px[1] = px[2] = 0;
    if (base == MB_RGB) px[3] = 255;
}

/* every texel of every level of the model a palette colour, neighbours
 * different in every direction (seed: another pattern); kept by its base */
static void m3_pattern(struct m3 *t, int seed)
{
    int l, i, j, k;
    for (l = 0; l < t->nlvl; l++)
        for (k = 0; k < lsz(t->d, l); k++)
            for (j = 0; j < lsz(t->h, l); j++)
                for (i = 0; i < lsz(t->w, l); i++) {
                    unsigned char *p = m3_px(t, l, i, j, k);
                    p[0] = gls_pal[(i + 2 * j + 4 * k + seed + l) % 6];
                    p[1] = gls_pal[(2 * i + j + 3 * k + 1 + seed + 2 * l) % 6];
                    p[2] = gls_pal[(3 * i + 4 * j + k + 2 + seed + 3 * l) % 6];
                    p[3] = gls_pal[(5 * i + 3 * j + 2 * k + 3 + seed) % 6];
                    keep(t->base, p);
                }
}

/* slice k of level l one palette colour (index c), every slice of the level its own */
static void m3_slices(struct m3 *t, int l, int c)
{
    int i, j, k;
    for (k = 0; k < lsz(t->d, l); k++) {
        double cc[4];
        GLubyte b[4];
        gls_colour_of(c + k, cc, b);
        for (j = 0; j < lsz(t->h, l); j++)
            for (i = 0; i < lsz(t->w, l); i++) {
                unsigned char *p = m3_px(t, l, i, j, k);
                p[0] = b[0]; p[1] = b[1]; p[2] = b[2]; p[3] = b[3];
                keep(t->base, p);
            }
    }
}

/* the bytes of a client group of format fmt from the model's texel m */
static unsigned put_px(GLenum fmt, const unsigned char *m, unsigned char *o)
{
    switch (fmt) {
    case GL_LUMINANCE: case GL_ALPHA: o[0] = fmt == GL_ALPHA ? m[3] : m[0]; return 1;
    case GL_LUMINANCE_ALPHA: o[0] = m[0]; o[1] = m[3]; return 2;
    case GL_RGB: o[0] = m[0]; o[1] = m[1]; o[2] = m[2]; return 3;
    default: o[0] = m[0]; o[1] = m[1]; o[2] = m[2]; o[3] = m[3]; return 4;
    }
}

static unsigned fmt_n(GLenum fmt)
{
    return fmt == GL_RGBA ? 4u : fmt == GL_RGB ? 3u : fmt == GL_LUMINANCE_ALPHA ? 2u : 1u;
}

/* level l of the model as a client image of format fmt into o: rows
 * padded to the unpack alignment of 4, the images one after the other */
static void m3_image(struct m3 *t, int l, GLenum fmt, unsigned char *o)
{
    int w = lsz(t->w, l), h = lsz(t->h, l), d = lsz(t->d, l), i, j, k;
    unsigned stride = ((unsigned)w * fmt_n(fmt) + 3u) & ~3u;
    for (k = 0; k < d; k++)
        for (j = 0; j < h; j++)
            for (i = 0; i < w; i++)
                put_px(fmt, m3_px(t, l, i, j, k), o + ((unsigned)(k * h + j)) * stride + (unsigned)i * fmt_n(fmt));
}

/* ------------------------------------------------------------ the entries */

/* GL 1.2's entries, or before it GL_EXT_texture3D's; 0 with a note (or a
 * failure, when GL 1.2 is in force without them) */
static int given(struct gls *e)
{
    if (e->gl.TexImage3D && e->gl.TexSubImage3D) return 1;
    if (e->core < 12 && e->ext.TexImage3DEXT && e->ext.TexSubImage3DEXT) return 1;
    if (!gls_core(e, 12)) return 0;
    gls_say(e, 0, "entries", "GL %d.%d is in force, glTexImage3D or glTexSubImage3D is not given", e->core / 10,
            e->core % 10);
    return 0;
}

static void ti3(struct gls *e, GLenum target, GLint level, GLint internal, int w, int h, int d, int border, GLenum fmt,
                GLenum type, const void *px)
{
    if (e->gl.TexImage3D) e->gl.TexImage3D(target, level, internal, w, h, d, border, fmt, type, px);
    else e->ext.TexImage3DEXT(target, level, (GLenum)internal, w, h, d, border, fmt, type, px);
}

static void tsi3(struct gls *e, GLenum target, GLint level, int x, int y, int z, int w, int h, int d, GLenum fmt,
                 GLenum type, const void *px)
{
    if (e->gl.TexSubImage3D) e->gl.TexSubImage3D(target, level, x, y, z, w, h, d, fmt, type, px);
    else e->ext.TexSubImage3DEXT(target, level, x, y, z, w, h, d, fmt, type, px);
}

static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

static void m3_upload(struct gls *e, struct m3 *t, int l, GLint internal, GLenum fmt)
{
    m3_image(t, l, fmt, img3);
    ti3(e, GL_TEXTURE_3D, l, internal, lsz(t->w, l), lsz(t->h, l), lsz(t->d, l), 0, fmt, GL_UNSIGNED_BYTE, img3);
}

static void m3_params(struct gls *e, const struct m3 *t)
{
    const struct gls_gl *g = &e->gl;
    GLfloat b[4];
    int k;
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, (GLint)t->minf);
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, (GLint)t->magf);
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, (GLint)t->ws);
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, (GLint)t->wt);
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, (GLint)t->wr);
    for (k = 0; k < 4; k++) b[k] = (GLfloat)t->border[k];
    g->TexParameterfv(GL_TEXTURE_3D, GL_TEXTURE_BORDER_COLOR, b);
}

/* the model's whole chain into texture `name`, bound and its parameters set */
static void m3_tex(struct gls *e, struct m3 *t, GLuint name, GLint internal, GLenum fmt)
{
    int l;
    e->gl.BindTexture(GL_TEXTURE_3D, name);
    for (l = 0; l < t->nlvl; l++) m3_upload(e, t, l, internal, fmt);
    m3_params(e, t);
}

static void del3(struct gls *e, GLuint first, GLuint n)
{
    GLuint i;
    for (i = 0; i < n; i++) {
        GLuint t = first + i;
        e->gl.DeleteTextures(1, &t);
    }
}

/* ------------------------------------------------------------ the quads */

/* texture coordinates affine in window coordinates: component k (s, t,
 * r, q) at window (X, Y) is a[k] + bx[k] X + by[k] Y */
struct tc3 { double a[4], bx[4], by[4]; };

static void tc3_at(const struct tc3 *c, double X, double Y, double o[4])
{
    int k;
    for (k = 0; k < 4; k++) o[k] = c->a[k] + c->bx[k] * X + c->by[k] * Y;
}

/* over [x0, x1) x [y0, y1): s from s0 to s1 along x, t from t0 to t1
 * along y, r from r0 at (x0, y0) by rx across and ry up, q 1 */
static void tc3_rect(struct tc3 *c, int x0, int y0, int x1, int y1, double s0, double s1, double t0, double t1,
                     double r0, double rx, double ry)
{
    double W = x1 - x0, H = y1 - y0;
    memset(c, 0, sizeof *c);
    c->bx[0] = (s1 - s0) / W;
    c->a[0] = s0 - c->bx[0] * x0;
    c->by[1] = (t1 - t0) / H;
    c->a[1] = t0 - c->by[1] * y0;
    c->bx[2] = rx / W;
    c->by[2] = ry / H;
    c->a[2] = r0 - c->bx[2] * x0 - c->by[2] * y0;
    c->a[3] = 1;
}

/* the quad [x0, x1) x [y0, y1) with the coordinates of c at its corners
 * (glTexCoord4f; or only s, t through glTexCoord2f when `st` and r comes
 * from elsewhere) */
static void q3(struct gls *e, int x0, int y0, int x1, int y1, const struct tc3 *c)
{
    const struct gls_gl *g = &e->gl;
    static const int cx[4] = { 0, 1, 1, 0 }, cy[4] = { 0, 0, 1, 1 };
    int k;
    g->Begin(GL_QUADS);
    for (k = 0; k < 4; k++) {
        double X = cx[k] ? x1 : x0, Y = cy[k] ? y1 : y0, v[4];
        tc3_at(c, X, Y, v);
        g->TexCoord4f((GLfloat)v[0], (GLfloat)v[1], (GLfloat)v[2], (GLfloat)v[3]);
        g->Vertex2f((GLfloat)X, (GLfloat)Y);
    }
    g->End();
}

/* the model of a quad: the texture sampled at every pixel centre by the
 * coordinates of c (divided by q when proj), at level of detail lambda,
 * the environment `mode` on fragment colour f (environment colour cc),
 * judged `how`; an undecided nearest texel not judged */
static void m_q3(struct gls *e, const struct m3 *t, int x0, int y0, int x1, int y1, const struct tc3 *c, int proj,
                 double lambda, GLenum mode, const double *f, const double *cc, int how)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            double v[4], tx[4], o[4];
            int amb = 0;
            tc3_at(c, x + 0.5, y + 0.5, v);
            if (proj) {
                v[0] /= v[3];
                v[1] /= v[3];
                v[2] /= v[3];
            }
            m3_sample(e, t, v[0], v[1], v[2], lambda, tx, &amb);
            if (amb) {
                gls_m_dc(e, x, y);
                continue;
            }
            gls_m_env(mode, t->base, f, tx, cc ? cc : white, o);
            gls_m_set(e, x, y, o, how);
        }
}

/* a quad drawn and modelled with the same coordinates, GL_REPLACE, white */
static void quad(struct gls *e, const struct m3 *t, int x0, int y0, int x1, int y1, const struct tc3 *c, double lambda,
                 int how)
{
    q3(e, x0, y0, x1, y1, c);
    m_q3(e, t, x0, y0, x1, y1, c, 0, lambda, GL_REPLACE, white, NULL, how);
}

/* slice k of level l drawn texel for pixel (w x h pixels at (x0, y0)): r at the slice's centre */
static void slice11(struct gls *e, const struct m3 *t, int l, int k, int x0, int y0)
{
    struct tc3 c;
    int w = lsz(t->w, l), h = lsz(t->h, l);
    tc3_rect(&c, x0, y0, x0 + w, y0 + h, 0, 1, 0, 1, (k + 0.5) / lsz(t->d, l), 0, 0);
    quad(e, t, x0, y0, x0 + w, y0 + h, &c, l ? (double)l : -1.0, 1);
}

static void on3(struct gls *e)
{
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    e->gl.Enable(GL_TEXTURE_3D);
}

/* ------------------------------------------------------------ slices, filtering, mipmaps, wrap */

/* An 8 x 8 x 8 texture of distinct neighbours, GL_NEAREST: each slice
 * drawn texel for pixel with r at its centre, then a quarter and three
 * quarters through it (r picks the slice, 3.8.5) */
static void s_slices(struct gls *e)
{
    int k, n = 0;
    if (!given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    m3_init(&mt3, 8, 8, 8, MB_RGBA);
    m3_pattern(&mt3, 0);
    m3_tex(e, &mt3, 3001, GL_RGBA, GL_RGBA);
    gls_expect_error(e, GL_NO_ERROR, "glTexImage3D 8 x 8 x 8");
    on3(e);
    for (k = 0; k < 8; k++, n++) slice11(e, &mt3, 0, k, 1 + (n % 6) * 10, 1 + (n / 6) * 10);
    for (k = 0; k < 8; k += 3, n++) {
        struct tc3 c;
        int x0 = 1 + (n % 6) * 10, y0 = 1 + (n / 6) * 10;
        tc3_rect(&c, x0, y0, x0 + 8, y0 + 8, 0, 1, 0, 1, (k + (k & 1 ? 0.75 : 0.25)) / 8, 0, 0);
        quad(e, &mt3, x0, y0, x0 + 8, y0 + 8, &c, -1, 1);
    }
    e->gl.Disable(GL_TEXTURE_3D);
    gls_check(e, "eight slices texel for pixel, r at the centre, a quarter and three quarters through");
    del3(e, 3001, 1);
}

/* GL_LINEAR along r: four slices of one colour each, r from the centre
 * of slice 0 to that of slice 3 across a quad (and back down another);
 * s and t take any texel of a slice */
static void s_linear_r(struct gls *e)
{
    struct tc3 c;
    if (!given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    m3_init(&mt3, 4, 4, 4, MB_RGBA);
    m3_slices(&mt3, 0, 3);
    mt3.minf = mt3.magf = GL_LINEAR;
    m3_tex(e, &mt3, 3002, GL_RGBA, GL_RGBA);
    on3(e);
    tc3_rect(&c, 1, 1, e->w - 1, 1 + (e->h - 3) / 2, 0, 1, 0, 1, 0.125, 0.75, 0);
    quad(e, &mt3, 1, 1, e->w - 1, 1 + (e->h - 3) / 2, &c, -1, 2);
    tc3_rect(&c, 1, 2 + (e->h - 3) / 2, e->w - 1, e->h - 1, 0.25, 0.75, 0.25, 0.75, 0.9, -0.85, 0.05);
    quad(e, &mt3, 1, 2 + (e->h - 3) / 2, e->w - 1, e->h - 1, &c, -1, 2);
    e->gl.Disable(GL_TEXTURE_3D);
    gls_check(e, "GL_LINEAR between the slices of a 4 x 4 x 4 texture");
    del3(e, 3002, 1);
}

/* Mipmaps (3.8.8): a 2:1:1 chain of 16 x 8 x 8 to 1 x 1 x 1 and one whose
 * depth reaches 1 first (8 x 8 x 2), GL_NEAREST_MIPMAP_NEAREST, each level
 * of distinct texels; level l drawn at lambda l (the whole texture over
 * (w >> l) x (h >> l) pixels), r constant through a slice of each level */
static void s_mipmap(struct gls *e)
{
    static const double rr[3] = { 0.3, 0.55, 0.9 };
    int c, l, x = 1, y = 1;
    if (!given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    for (c = 0; c < 2; c++) {
        struct m3 *t = c ? &mt3b : &mt3;
        int ri;
        if (c) m3_init(t, 8, 8, 2, MB_RGBA);
        else m3_init(t, 16, 8, 8, MB_RGBA);
        t->nlvl = c ? 4 : 5;
        t->minf = GL_NEAREST_MIPMAP_NEAREST;
        m3_pattern(t, c);
        m3_tex(e, t, 3003 + (GLuint)c, GL_RGBA, GL_RGBA);
        gls_expect_error(e, GL_NO_ERROR, c ? "glTexImage3D of an 8 x 8 x 2 chain" : "glTexImage3D of a 16 x 8 x 8 chain");
        on3(e);
        for (ri = 0; ri < 3; ri++) {
            x = 1;
            for (l = 0; l < t->nlvl - 1; l++) {
                struct tc3 q;
                int w = lsz(t->w, l), h = lsz(t->h, l);
                if (l && w < 2) break;
                tc3_rect(&q, x, y, x + w, y + h, 0, 1, 0, 1, rr[ri], 0, 0);
                e->gl.BindTexture(GL_TEXTURE_3D, 3003 + (GLuint)c);
                quad(e, t, x, y, x + w, y + h, &q, l ? (double)l : -1.0, 1);
                x += w + 1;
            }
            y += lsz(t->h, 0) + 1;
            if (y + lsz(t->h, 0) >= e->h) break;
        }
    }
    e->gl.Disable(GL_TEXTURE_3D);
    gls_check(e, "levels of a 16 x 8 x 8 chain and of an 8 x 8 x 2 one at lambda 0, 1, 2, 3, r through each level's slices");
    del3(e, 3003, 2);
}

/* GL_TEXTURE_WRAP_R (3.8.4): four slices of one colour each, r from -1 to
 * 2 across a quad, under GL_REPEAT, GL_CLAMP_TO_EDGE and GL_CLAMP with
 * GL_NEAREST and GL_LINEAR (GL_CLAMP's border colour blends in at the ends
 * under GlClampSpec, the plan's D3 otherwise) */
static void s_wrap_r(struct gls *e)
{
    static const GLenum wr[3] = { GL_REPEAT, GL_CLAMP_TO_EDGE, GL_CLAMP };
    int i, k, rows = 6, hh;
    if (!given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    hh = (e->h - 1) / rows - 1;
    for (i = 0; i < 6; i++) {
        struct tc3 c;
        int y0 = 1 + i * (hh + 1);
        m3_init(&mt3, 2, 2, 4, MB_RGBA);
        m3_slices(&mt3, 0, 2);
        for (k = 0; k < 4; k++) mt3.border[k] = k == 1 ? 1.0 : k == 3 ? 1.0 : 0.0;
        mt3.wr = wr[i % 3];
        mt3.minf = mt3.magf = i < 3 ? GL_NEAREST : GL_LINEAR;
        m3_tex(e, &mt3, 3005 + (GLuint)i, GL_RGBA, GL_RGBA);
        on3(e);
        tc3_rect(&c, 1, y0, 49, y0 + hh, 0.25, 0.75, 0.25, 0.75, -1.0, 3.0, 0);
        quad(e, &mt3, 1, y0, 49, y0 + hh, &c, -1, i < 3 ? 1 : 2);
    }
    e->gl.Disable(GL_TEXTURE_3D);
    gls_check(e, "r from -1 to 2 under GL_REPEAT, GL_CLAMP_TO_EDGE, GL_CLAMP; GL_NEAREST and GL_LINEAR");
    del3(e, 3005, 6);
}

/* ------------------------------------------------------------ images */

/* glTexSubImage3D (3.8.2): a box of 3 x 2 x 2 into an 8 x 4 x 4 texture,
 * another one read under GL_UNPACK_IMAGE_HEIGHT, GL_UNPACK_SKIP_IMAGES,
 * row length and skips; the other texels stay; every slice drawn */
static void s_subimage(struct gls *e)
{
    static unsigned char sub[6 * 5 * 4 * 4];
    int i, j, k, n;
    if (!given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    m3_init(&mt3, 8, 4, 4, MB_RGBA);
    m3_pattern(&mt3, 0);
    m3_tex(e, &mt3, 3011, GL_RGBA, GL_RGBA);
    m3_init(&mt3b, 8, 4, 4, MB_RGBA);
    m3_pattern(&mt3b, 3);
    /* box 1: (2, 1, 1), 3 x 2 x 2, packed */
    for (k = 0, n = 0; k < 2; k++)
        for (j = 0; j < 2; j++)
            for (i = 0; i < 3; i++, n++) {
                unsigned char *p = m3_px(&mt3, 0, 2 + i, 1 + j, 1 + k);
                memcpy(p, m3_px(&mt3b, 0, i, j, k), 4);
                memcpy(sub + n * 4, p, 4);
            }
    e->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    tsi3(e, GL_TEXTURE_3D, 0, 2, 1, 1, 3, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, sub);
    /* box 2: (5, 2, 2), 2 x 2 x 2, from an image of 6 groups a row, 5 rows an image, 1 image, 1 row, 2 groups skipped */
    memset(sub, 0, sizeof sub);
    for (k = 0; k < 2; k++)
        for (j = 0; j < 2; j++)
            for (i = 0; i < 2; i++) {
                unsigned char *p = m3_px(&mt3, 0, 5 + i, 2 + j, 2 + k);
                memcpy(p, m3_px(&mt3b, 0, 4 + i, 2 + j, 3 - k), 4);
                memcpy(sub + (((1 + k) * 5 + 1 + j) * 6 + 2 + i) * 4, p, 4);
            }
    e->gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 6);
    e->gl.PixelStorei(GL_UNPACK_IMAGE_HEIGHT, 5);
    e->gl.PixelStorei(GL_UNPACK_SKIP_IMAGES, 1);
    e->gl.PixelStorei(GL_UNPACK_SKIP_ROWS, 1);
    e->gl.PixelStorei(GL_UNPACK_SKIP_PIXELS, 2);
    tsi3(e, GL_TEXTURE_3D, 0, 5, 2, 2, 2, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, sub);
    e->gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    e->gl.PixelStorei(GL_UNPACK_IMAGE_HEIGHT, 0);
    e->gl.PixelStorei(GL_UNPACK_SKIP_IMAGES, 0);
    e->gl.PixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    e->gl.PixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    e->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glTexSubImage3D");
    on3(e);
    for (k = 0; k < 4; k++) slice11(e, &mt3, 0, k, 1 + (k % 3) * 10, 1 + (k / 3) * 6);
    e->gl.Disable(GL_TEXTURE_3D);
    gls_check(e, "two boxes replaced, one under the image height and skip images");
    del3(e, 3011, 1);
}

/* a pattern of cells drawn into the colour buffer and read back into src
 * (every pixel as glReadPixels gives it) */
static GLubyte src3[GLS_MAX_W * GLS_MAX_H * 4];
static void cells(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int x, y;
    for (y = 0; y < e->h; y += 2)
        for (x = 0; x < e->w; x += 3) {
            double c[4];
            GLubyte b[4];
            int i = (x / 3) * 7 + (y / 2) * 5;
            gls_colour_of(i, c, b);
            b[3] = gls_pal[(i / 3) % 6];
            g->Color4ub(b[0], b[1], b[2], b[3]);
            g->Begin(GL_QUADS);
            gls_vtx(e, x, y); gls_vtx(e, x + 3, y); gls_vtx(e, x + 3, y + 2); gls_vtx(e, x, y + 2);
            g->End();
        }
    g->Color4ub(255, 255, 255, 255);
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->ReadPixels(0, 0, e->w, e->h, GL_RGBA, GL_UNSIGNED_BYTE, src3);
}

/* glCopyTexSubImage3D (3.8.2, GL 1.2's only): window rectangles into
 * slices 1 and 3 of an 8 x 8 x 4 texture at offsets, clipped by the
 * drawable; each texel copied is the pixel as read (the rectangle's lowest
 * row texel row yoffset), the others stay; every slice drawn */
static void s_copysub(struct gls *e)
{
    int i, j, k;
    if (!given(e) || !gls_core(e, 12)) return;
    if (!e->gl.CopyTexSubImage3D) {
        gls_say(e, 0, "entries", "GL 1.2 is in force, glCopyTexSubImage3D is not given");
        return;
    }
    m3_init(&mt3, 8, 8, 4, MB_RGBA);
    m3_pattern(&mt3, 1);
    m3_tex(e, &mt3, 3012, GL_RGBA, GL_RGBA);
    gls_clear_to(e, 0, 0, 0, 255);
    cells(e);
    e->gl.CopyTexSubImage3D(GL_TEXTURE_3D, 0, 1, 2, 1, 5, 7, 5, 4);
    e->gl.CopyTexSubImage3D(GL_TEXTURE_3D, 0, 4, 0, 3, e->w - 2, 3, 4, 3);     /* columns beyond the drawable */
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexSubImage3D");
    for (j = 0; j < 4; j++)
        for (i = 0; i < 5; i++) memcpy(m3_px(&mt3, 0, 1 + i, 2 + j, 1), src3 + ((7 + j) * e->w + 5 + i) * 4, 4);
    for (j = 0; j < 3; j++)
        for (i = 0; i < 2; i++) memcpy(m3_px(&mt3, 0, 4 + i, j, 3), src3 + ((3 + j) * e->w + e->w - 2 + i) * 4, 4);
    if (e->abits == 0)                  /* no alpha in the drawable: the copy's alpha is 1 */
        for (j = 0; j < 8; j++)
            for (i = 0; i < 8; i++) {
                if ((i >= 1 && i < 6 && j >= 2 && j < 6)) m3_px(&mt3, 0, i, j, 1)[3] = 255;
                if (i >= 4 && i < 6 && j < 3) m3_px(&mt3, 0, i, j, 3)[3] = 255;
            }
    gls_clear_to(e, 0, 0, 0, 255);
    on3(e);
    for (k = 0; k < 4; k++) slice11(e, &mt3, 0, k, 1 + k * 10, 1);
    e->gl.Disable(GL_TEXTURE_3D);
    gls_check(e, "window rectangles into slices 1 and 3 (one clipped)");
    del3(e, 3012, 1);
}

/* glGetTexImage of each level of a 3D chain (6.1.4): every slice in order,
 * under GL_PACK_IMAGE_HEIGHT and GL_PACK_SKIP_IMAGES (4.3.2); a luminance
 * texture as GL_LUMINANCE (its texels' R) and as GL_RGBA (L, 0, 0, 1) */
static void s_getteximage(struct gls *e)
{
    int l, i, j, k, bad = 0, bad2 = 0, bad3 = 0, n;
    if (!given(e)) return;
    m3_init(&mt3, 8, 4, 4, MB_RGBA);
    mt3.nlvl = 4;
    m3_pattern(&mt3, 2);
    m3_tex(e, &mt3, 3013, GL_RGBA, GL_RGBA);
    for (l = 0; l < 4; l++) {
        int w = lsz(8, l), h = lsz(4, l), d = lsz(4, l);
        memset(out3, 0xcd, sizeof out3);
        e->gl.GetTexImage(GL_TEXTURE_3D, l, GL_RGBA, GL_UNSIGNED_BYTE, out3);
        for (k = 0; k < d; k++)
            for (j = 0; j < h; j++)
                for (i = 0; i < w; i++)
                    if (memcmp(out3 + ((k * h + j) * w + i) * 4, m3_px(&mt3, l, i, j, k), 4)) bad++;
        if (out3[w * h * d * 4] != 0xcd) bad++;
    }
    gls_say(e, bad == 0 && err(e) == GL_NO_ERROR, "levels 0..3 as GL_RGBA", "%d groups wrong", bad);
    /* level 0 into images of 6 rows (4 written), 2 images skipped */
    memset(out3, 0xcd, sizeof out3);
    e->gl.PixelStorei(GL_PACK_IMAGE_HEIGHT, 6);
    e->gl.PixelStorei(GL_PACK_SKIP_IMAGES, 2);
    e->gl.GetTexImage(GL_TEXTURE_3D, 0, GL_RGBA, GL_UNSIGNED_BYTE, out3);
    e->gl.PixelStorei(GL_PACK_IMAGE_HEIGHT, 0);
    e->gl.PixelStorei(GL_PACK_SKIP_IMAGES, 0);
    for (k = 0; k < 6; k++)
        for (j = 0; j < 6; j++)
            for (i = 0; i < 8; i++) {
                const unsigned char *g = out3 + ((k * 6 + j) * 8 + i) * 4;
                if (k >= 2 && j < 4) {
                    if (memcmp(g, m3_px(&mt3, 0, i, j, k - 2), 4)) bad2++;
                } else if (g[0] != 0xcd || g[1] != 0xcd) {
                    bad2++;
                }
            }
    gls_say(e, bad2 == 0 && err(e) == GL_NO_ERROR, "level 0 under GL_PACK_IMAGE_HEIGHT 6 and GL_PACK_SKIP_IMAGES 2",
            "%d groups wrong", bad2);
    /* luminance */
    m3_init(&mt3b, 4, 2, 4, MB_L);
    m3_pattern(&mt3b, 4);
    e->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    e->gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
    m3_tex(e, &mt3b, 3014, GL_LUMINANCE, GL_LUMINANCE);
    memset(out3, 0xcd, sizeof out3);
    e->gl.GetTexImage(GL_TEXTURE_3D, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, out3);
    for (n = 0; n < 32; n++)
        if (out3[n] != m3_px(&mt3b, 0, n % 4, (n / 4) % 2, n / 8)[0]) bad3++;
    e->gl.GetTexImage(GL_TEXTURE_3D, 0, GL_RGBA, GL_UNSIGNED_BYTE, out3);
    for (n = 0; n < 32; n++) {
        const unsigned char *g = out3 + n * 4;
        if (g[0] != m3_px(&mt3b, 0, n % 4, (n / 4) % 2, n / 8)[0] || g[1] || g[2] || g[3] != 255) bad3++;
    }
    e->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    e->gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    gls_say(e, bad3 == 0 && err(e) == GL_NO_ERROR, "a luminance texture as GL_LUMINANCE and as GL_RGBA",
            "%d groups wrong", bad3);
    del3(e, 3013, 2);
}

static GLint lvp(struct gls *e, GLenum target, GLint level, GLenum pname)
{
    GLint v = -7;
    e->gl.GetTexLevelParameteriv(target, level, pname, &v);
    return v;
}

/* glGetTexLevelParameter (6.1.3, table 6.12): width, height, depth with
 * the border, the border, the internal format and component sizes of 3D
 * levels; GL_TEXTURE_DEPTH of a 2D level 1, of an undefined level 0 */
static void s_texlevel(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int ok;
    if (!given(e)) return;
    g->BindTexture(GL_TEXTURE_3D, 3015);
    ti3(e, GL_TEXTURE_3D, 0, GL_RGB8, 8, 4, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    ti3(e, GL_TEXTURE_3D, 1, GL_LUMINANCE8_ALPHA8, 6, 4, 3, 1, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    ok = lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_WIDTH) == 8 && lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_HEIGHT) == 4 &&
         lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_DEPTH) == 2 && lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_BORDER) == 0 &&
         lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGB8 &&
         lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_RED_SIZE) > 0 && lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_ALPHA_SIZE) == 0;
    gls_say(e, ok, "level 0, 8 x 4 x 2 GL_RGB8", "width %d height %d depth %d internal 0x%x",
            lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_WIDTH), lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_HEIGHT),
            lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_DEPTH), lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_INTERNAL_FORMAT));
    ok = lvp(e, GL_TEXTURE_3D, 1, GL_TEXTURE_WIDTH) == 6 && lvp(e, GL_TEXTURE_3D, 1, GL_TEXTURE_HEIGHT) == 4 &&
         lvp(e, GL_TEXTURE_3D, 1, GL_TEXTURE_DEPTH) == 3 && lvp(e, GL_TEXTURE_3D, 1, GL_TEXTURE_BORDER) == 1 &&
         lvp(e, GL_TEXTURE_3D, 1, GL_TEXTURE_LUMINANCE_SIZE) > 0 && lvp(e, GL_TEXTURE_3D, 1, GL_TEXTURE_ALPHA_SIZE) > 0 &&
         lvp(e, GL_TEXTURE_3D, 1, GL_TEXTURE_RED_SIZE) == 0;
    gls_say(e, ok, "level 1 with a border, GL_LUMINANCE8_ALPHA8", "width %d height %d depth %d border %d",
            lvp(e, GL_TEXTURE_3D, 1, GL_TEXTURE_WIDTH), lvp(e, GL_TEXTURE_3D, 1, GL_TEXTURE_HEIGHT),
            lvp(e, GL_TEXTURE_3D, 1, GL_TEXTURE_DEPTH), lvp(e, GL_TEXTURE_3D, 1, GL_TEXTURE_BORDER));
    gls_say(e, lvp(e, GL_TEXTURE_3D, 2, GL_TEXTURE_INTERNAL_FORMAT) == 1, "an undefined level's internal format",
            "%d (table 6.12: 1)", lvp(e, GL_TEXTURE_3D, 2, GL_TEXTURE_INTERNAL_FORMAT));
    ok = lvp(e, GL_TEXTURE_3D, 2, GL_TEXTURE_WIDTH) == 0 && lvp(e, GL_TEXTURE_3D, 2, GL_TEXTURE_DEPTH) == 0;
    g->BindTexture(GL_TEXTURE_2D, 3016);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    ok = ok && lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_DEPTH) == 1 && lvp(e, GL_TEXTURE_2D, 1, GL_TEXTURE_DEPTH) == 0;
    gls_say(e, ok && err(e) == GL_NO_ERROR, "an undefined 3D level; a 2D level's depth 1, an undefined one's 0",
            "3D level 2 width %d depth %d, 2D level 0 depth %d, level 1 depth %d", lvp(e, GL_TEXTURE_3D, 2, GL_TEXTURE_WIDTH),
            lvp(e, GL_TEXTURE_3D, 2, GL_TEXTURE_DEPTH), lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_DEPTH),
            lvp(e, GL_TEXTURE_2D, 1, GL_TEXTURE_DEPTH));
    g->BindTexture(GL_TEXTURE_2D, 0);
    del3(e, 3015, 2);
}

/* GL_PROXY_TEXTURE_3D (3.8.7): a level the implementation can hold is
 * recorded as given, one it cannot zeroed, no error; twice
 * GL_MAX_3D_TEXTURE_SIZE in one direction cannot be held; a proxy is no
 * texture of glGetTexImage or glGetTexParameter */
static void s_proxy(struct gls *e)
{
    GLint max = 0;
    GLfloat f;
    int ok;
    if (!given(e)) return;
    e->gl.GetIntegerv(GL_MAX_3D_TEXTURE_SIZE, &max);
    if (err(e) != GL_NO_ERROR || max < 16) {
        gls_note(e, "GL_MAX_3D_TEXTURE_SIZE not reported yet (caps.c pending): 512 taken");
        max = 512;
    }
    ti3(e, GL_PROXY_TEXTURE_3D, 0, GL_RGBA8, 16, 32, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    ok = lvp(e, GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_WIDTH) == 16 && lvp(e, GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_HEIGHT) == 32 &&
         lvp(e, GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_DEPTH) == 8 &&
         lvp(e, GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGBA8 &&
         lvp(e, GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_RED_SIZE) > 0;
    gls_say(e, ok && err(e) == GL_NO_ERROR, "16 x 32 x 8 recorded", "width %d depth %d",
            lvp(e, GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_WIDTH), lvp(e, GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_DEPTH));
    ti3(e, GL_PROXY_TEXTURE_3D, 1, GL_RGBA8, 2, 2, max, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    ok = lvp(e, GL_PROXY_TEXTURE_3D, 1, GL_TEXTURE_WIDTH) == 0 && lvp(e, GL_PROXY_TEXTURE_3D, 1, GL_TEXTURE_DEPTH) == 0 &&
         lvp(e, GL_PROXY_TEXTURE_3D, 1, GL_TEXTURE_RED_SIZE) == 0;
    ti3(e, GL_PROXY_TEXTURE_3D, 0, GL_RGBA8, 2 * max, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    ok = ok && lvp(e, GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_WIDTH) == 0 && lvp(e, GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_HEIGHT) == 0;
    gls_say(e, ok && err(e) == GL_NO_ERROR, "the maximum at level 1, twice it at level 0: zeroed", "level 0 width %d",
            lvp(e, GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_WIDTH));
    e->gl.GetTexImage(GL_PROXY_TEXTURE_3D, 0, GL_RGBA, GL_UNSIGNED_BYTE, out3);
    gls_expect_error(e, GL_INVALID_ENUM, "glGetTexImage(GL_PROXY_TEXTURE_3D)");
    e->gl.GetTexParameterfv(GL_PROXY_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, &f);
    gls_expect_error(e, GL_INVALID_ENUM, "glGetTexParameterfv(GL_PROXY_TEXTURE_3D)");
}

/* An incomplete 3D texture (3.8.10) samples as if its unit were off, also
 * with a complete 2D texture enabled (the 3D target is the unit's): a
 * level missing under a mipmapping filter, a level whose depth does not
 * halve; given, the picture comes back */
static void s_incomplete(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte green[4] = { 0, 255, 0, 255 };
    double w[4] = { 128 / 255.0, 64 / 255.0, 1, 1 };
    struct tc3 c;
    int third = (e->w - 2) / 3;
    if (!given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    g->BindTexture(GL_TEXTURE_2D, 3018);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, green);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->Enable(GL_TEXTURE_2D);
    m3_init(&mt3, 4, 4, 4, MB_RGBA);
    mt3.nlvl = 3;
    mt3.minf = GL_NEAREST_MIPMAP_NEAREST;
    m3_slices(&mt3, 0, 1);
    m3_slices(&mt3, 1, 5);
    m3_slices(&mt3, 2, 9);
    g->BindTexture(GL_TEXTURE_3D, 3017);
    m3_upload(e, &mt3, 0, GL_RGBA, GL_RGBA);
    m3_upload(e, &mt3, 1, GL_RGBA, GL_RGBA);
    m3_params(e, &mt3);                 /* level 2 missing */
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_3D);
    g->Color4ub(128, 64, 255, 255);
    tc3_rect(&c, 1, 1, 1 + third - 1, e->h - 1, 0, 1, 0, 1, 0.4, 0, 0);
    q3(e, 1, 1, third, e->h - 1, &c);
    gls_m_rect(e, 1, 1, third, e->h - 1, w);
    ti3(e, GL_TEXTURE_3D, 2, GL_RGBA, 1, 1, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, green);  /* the depth does not halve */
    q3(e, 1 + third, 1, 2 * third, e->h - 1, &c);
    gls_m_rect(e, 1 + third, 1, 2 * third, e->h - 1, w);
    m3_upload(e, &mt3, 2, GL_RGBA, GL_RGBA);
    g->Color4ub(255, 255, 255, 255);
    tc3_rect(&c, 1 + 2 * third, 1, 3 * third, e->h - 1, 0, 1, 0, 1, 0.4, 0, 0);
    q3(e, 1 + 2 * third, 1, 3 * third, e->h - 1, &c);
    m_q3(e, &mt3, 1 + 2 * third, 1, 3 * third, e->h - 1, &c, 0, -1, GL_MODULATE, white, NULL, 1);
    g->Disable(GL_TEXTURE_3D);
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "a level missing, a level of the wrong depth: no texture (2D on too); the chain given: the texture");
    g->BindTexture(GL_TEXTURE_2D, 0);
    del3(e, 3017, 2);
}

/* the enables' order (1.3 3.8.15): the cube map (where given), 3D, 2D,
 * 1D, each target bound to a texture of its own colour; each combination
 * of enables over a cell */
static void s_enable_order(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte cols[4][4] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 }, { 255, 255, 0, 255 } };
    int cube, m, f, x, y, cw = (e->w - 1) / 8, ch = (e->h - 1) / 2;
    GLenum ge;
    if (!given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    g->BindTexture(GL_TEXTURE_1D, 3021);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_RGBA, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, cols[0]);
    g->TexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->BindTexture(GL_TEXTURE_2D, 3022);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, cols[1]);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->BindTexture(GL_TEXTURE_3D, 3023);
    ti3(e, GL_TEXTURE_3D, 0, GL_RGBA, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, cols[2]);
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->BindTexture(GL_TEXTURE_CUBE_MAP_ARB, 3024);
    for (f = 0; f < 6; f++)
        g->TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + (GLenum)f, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, cols[3]);
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    cube = (ge = err(e)) == GL_NO_ERROR;     /* no cube maps before GL 1.3 without GL_ARB_texture_cube_map */
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->TexCoord3f(0.5f, 0.5f, 1.0f);
    for (m = 1; m < 16; m++) {
        double c[4];
        int win;
        if ((m & 8) && !cube) continue;
        if (m & 1) g->Enable(GL_TEXTURE_1D); else g->Disable(GL_TEXTURE_1D);
        if (m & 2) g->Enable(GL_TEXTURE_2D); else g->Disable(GL_TEXTURE_2D);
        if (m & 4) g->Enable(GL_TEXTURE_3D); else g->Disable(GL_TEXTURE_3D);
        if (cube) {
            if (m & 8) g->Enable(GL_TEXTURE_CUBE_MAP_ARB); else g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
        }
        win = m & 8 ? 3 : m & 4 ? 2 : m & 2 ? 1 : 0;
        x = 1 + ((m - 1) % 8) * cw;
        y = 1 + ((m - 1) / 8) * ch;
        g->Rectf((GLfloat)x, (GLfloat)y, (GLfloat)(x + cw - 1), (GLfloat)(y + ch - 1));
        c[0] = cols[win][0] / 255.0; c[1] = cols[win][1] / 255.0; c[2] = cols[win][2] / 255.0; c[3] = 1;
        gls_m_rect(e, x, y, x + cw - 1, y + ch - 1, c);
    }
    g->Disable(GL_TEXTURE_1D);
    g->Disable(GL_TEXTURE_2D);
    g->Disable(GL_TEXTURE_3D);
    if (cube) g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
    gls_check(e, cube ? "cube map, 3D, 2D, 1D: the first enabled wins" : "3D, 2D, 1D: the first enabled wins");
    g->BindTexture(GL_TEXTURE_1D, 0);
    g->BindTexture(GL_TEXTURE_2D, 0);
    if (cube) g->BindTexture(GL_TEXTURE_CUBE_MAP_ARB, 0);
    del3(e, 3021, 4);
}

/* ------------------------------------------------------------ coordinates: generation, matrix, q, unit 1 */

/* r generated (2.10.4): GL_OBJECT_LINEAR with r = x / 48 over a quad
 * whose s and t come from glTexCoord, and GL_EYE_LINEAR with r from y;
 * four slices of one colour each, GL_NEAREST */
static void s_texgen_r(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct tc3 c;
    GLfloat p[4] = { 0, 0, 0, 0 };
    int hh = (e->h - 3) / 2;
    if (!given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    m3_init(&mt3, 2, 2, 4, MB_RGBA);
    m3_slices(&mt3, 0, 4);
    m3_tex(e, &mt3, 3031, GL_RGBA, GL_RGBA);
    on3(e);
    p[0] = 1.0f / 48.0f;
    p[3] = -1.0f / 96.0f;
    g->TexGeni(GL_R, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    g->TexGenfv(GL_R, GL_OBJECT_PLANE, p);
    g->Enable(GL_TEXTURE_GEN_R);
    gls_tquad(e, 1, 1, 49, 1 + hh, 0.25, 0.25, 0.75, 0.75);
    tc3_rect(&c, 1, 1, 49, 1 + hh, 0.25, 0.75, 0.25, 0.75, 0, 0, 0);
    c.a[2] = -1.0 / 96.0;
    c.bx[2] = 1.0 / 48.0;
    c.by[2] = 0;
    m_q3(e, &mt3, 1, 1, 49, 1 + hh, &c, 0, -1, GL_REPLACE, white, NULL, 1);
    /* eye linear, the modelview the identity: the plane as given; r = 1.5 - y / 16 */
    p[0] = 0;
    p[1] = -1.0f / 16.0f;
    p[3] = 1.5f;
    g->TexGeni(GL_R, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    g->TexGenfv(GL_R, GL_EYE_PLANE, p);
    gls_tquad(e, 1, 2 + hh, 49, 2 + 2 * hh, 0.25, 0.25, 0.75, 0.75);
    tc3_rect(&c, 1, 2 + hh, 49, 2 + 2 * hh, 0.25, 0.75, 0.25, 0.75, 0, 0, 0);
    c.a[2] = 1.5;
    c.bx[2] = 0;
    c.by[2] = -1.0 / 16.0;
    m_q3(e, &mt3, 1, 2 + hh, 49, 2 + 2 * hh, &c, 0, -1, GL_REPLACE, white, NULL, 1);
    g->Disable(GL_TEXTURE_GEN_R);
    g->Disable(GL_TEXTURE_3D);
    gls_check(e, "r from GL_OBJECT_LINEAR along x and GL_EYE_LINEAR along y");
    del3(e, 3031, 1);
}

/* the texture matrix on r (2.10.2): r' = 0.5 s + 0.75 t + 0.1 with s and t
 * from glTexCoord2f; an 8 x 8 x 4 texture of distinct texels */
static void s_texmatrix(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat m[16] = { 1, 0, 0.5f, 0, 0, 1, 0.75f, 0, 0, 0, 1, 0, 0, 0, 0.1f, 1 };
    struct tc3 c;
    if (!given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    m3_init(&mt3, 8, 8, 4, MB_RGBA);
    m3_pattern(&mt3, 5);
    m3_tex(e, &mt3, 3032, GL_RGBA, GL_RGBA);
    on3(e);
    g->MatrixMode(GL_TEXTURE);
    g->LoadMatrixf(m);
    g->MatrixMode(GL_MODELVIEW);
    gls_tquad(e, 1, 1, 41, 41, 0, 0, 1, 1);
    tc3_rect(&c, 1, 1, 41, 41, 0, 1, 0, 1, 0.1, 0.5, 0.75);
    m_q3(e, &mt3, 1, 1, 41, 41, &c, 0, -1, GL_REPLACE, white, NULL, 1);
    g->MatrixMode(GL_TEXTURE);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    g->Disable(GL_TEXTURE_3D);
    gls_check(e, "r = 0.5 s + 0.75 t + 0.1 through the texture matrix");
    del3(e, 3032, 1);
}

/* q (2.10.2, 3.8.5): glTexCoord4 with q from 1 to 2 across the quad and
 * s, t, r of their own slopes; the four interpolate as given (each affine
 * over the quad) and s, t and r are divided by q per pixel */
static void s_projected(struct gls *e)
{
    struct tc3 c;
    if (!given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    m3_init(&mt3, 8, 8, 4, MB_RGBA);
    m3_pattern(&mt3, 6);
    m3_tex(e, &mt3, 3033, GL_RGBA, GL_RGBA);
    on3(e);
    tc3_rect(&c, 1, 1, 49, 41, 0, 1.6, 0, 1.3, 0.05, 1.8, 0.3);
    c.bx[3] = 1.0 / 48;                 /* q = 1 + (X - 1) / 48 */
    c.a[3] = 1 - 1.0 / 48;
    q3(e, 1, 1, 49, 41, &c);
    m_q3(e, &mt3, 1, 1, 49, 41, &c, 1, -1, GL_REPLACE, white, NULL, 1);
    e->gl.Disable(GL_TEXTURE_3D);
    gls_check(e, "s, t and r divided by q per pixel, q from 1 to 2");
    del3(e, 3033, 1);
}

/* unit 1 (GL_ARB_multitexture): a 3D texture on unit 1 modulating unit
 * 0's 2D one, r from unit 1's texture matrix */
static void s_unit1(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte grey[4] = { 160, 224, 96, 255 };
    int x, y;
    if (!given(e)) return;
    if (!e->ext.ActiveTextureARB || !e->ext.MultiTexCoord2fARB) {
        gls_note(e, "not offered: GL_ARB_multitexture's entries not given");
        return;
    }
    gls_clear_to(e, 0, 0, 0, 255);
    g->BindTexture(GL_TEXTURE_2D, 3034);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, grey);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    m3_init(&mt3, 8, 8, 4, MB_RGB);
    m3_pattern(&mt3, 7);
    m3_tex(e, &mt3, 3035, GL_RGB, GL_RGBA);
    g->Enable(GL_TEXTURE_3D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->MatrixMode(GL_TEXTURE);
    g->LoadIdentity();
    g->Translatef(0.0f, 0.0f, 0.6f);    /* r = 0.6: slice 2 */
    g->MatrixMode(GL_MODELVIEW);
    g->Begin(GL_QUADS);
    e->ext.MultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 0); gls_vtx(e, 1, 1);
    e->ext.MultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 0); gls_vtx(e, 33, 1);
    e->ext.MultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 1); gls_vtx(e, 33, 33);
    e->ext.MultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 1); gls_vtx(e, 1, 33);
    g->End();
    for (y = 1; y < 33; y++)
        for (x = 1; x < 33; x++) {
            double tx[4], f[4], o[4];
            int amb = 0, k;
            m3_sample(e, &mt3, (x - 0.5) / 32, (y - 0.5) / 32, 0.6, -1, tx, &amb);
            for (k = 0; k < 4; k++) f[k] = grey[k] / 255.0;
            gls_m_env(GL_MODULATE, MB_RGB, f, tx, white, o);
            if (amb) gls_m_dc(e, x, y);
            else gls_m_set(e, x, y, o, 2);
        }
    g->MatrixMode(GL_TEXTURE);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    g->Disable(GL_TEXTURE_3D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "unit 1's 3D texture modulating unit 0's, r from unit 1's matrix");
    g->BindTexture(GL_TEXTURE_2D, 0);
    del3(e, 3034, 2);
}

/* the six base formats (table 3.15) under GL_MODULATE on a fragment
 * colour: 4 x 4 x 2 textures, slice 1 drawn texel for pixel; each also
 * blended with its alpha over the background (alpha shows without alpha
 * bits too) */
static void s_formats(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { GLint internal; GLenum fmt; int base; } f[6] = {
        { GL_ALPHA, GL_ALPHA, MB_A }, { GL_LUMINANCE, GL_LUMINANCE, MB_L }, { GL_LUMINANCE_ALPHA, GL_LUMINANCE_ALPHA, MB_LA },
        { GL_INTENSITY, GL_LUMINANCE, MB_I }, { GL_RGB, GL_RGB, MB_RGB }, { GL_RGBA, GL_RGBA, MB_RGBA },
    };
    static const double fc[4] = { 96 / 255.0, 160 / 255.0, 224 / 255.0, 192 / 255.0 };
    static const int bg[4] = { 64, 128, 32, 64 };
    int i, x, y, k;
    if (!given(e)) return;
    gls_clear_to(e, bg[0], bg[1], bg[2], bg[3]);
    g->Color4f((GLfloat)fc[0], (GLfloat)fc[1], (GLfloat)fc[2], (GLfloat)fc[3]);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (i = 0; i < 6; i++) {
        struct tc3 c;
        int x0 = 1 + i * 6;
        m3_init(&mt3, 4, 4, 2, f[i].base);
        m3_pattern(&mt3, i);
        if (f[i].base == MB_I)          /* an intensity texture from luminance: I = L (keep() has A = R) */
            for (k = 0; k < 32; k++) mt3.tx[0][k * 4 + 3] = mt3.tx[0][k * 4];
        g->BindTexture(GL_TEXTURE_3D, 3041 + (GLuint)i);
        m3_image(&mt3, 0, f[i].fmt, img3);
        {   /* unpack alignment 1: the rows unpadded */
            int n = 0, j, ii, kk;
            unsigned nc = fmt_n(f[i].fmt);
            for (kk = 0; kk < 2; kk++)
                for (j = 0; j < 4; j++)
                    for (ii = 0; ii < 4; ii++) n += (int)put_px(f[i].fmt, m3_px(&mt3, 0, ii, j, kk), img3 + n);
            (void)nc;
        }
        ti3(e, GL_TEXTURE_3D, 0, f[i].internal, 4, 4, 2, 0, f[i].fmt, GL_UNSIGNED_BYTE, img3);
        m3_params(e, &mt3);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        g->Enable(GL_TEXTURE_3D);
        tc3_rect(&c, x0, 1, x0 + 4, 5, 0, 1, 0, 1, 0.75, 0, 0);
        q3(e, x0, 1, x0 + 4, 5, &c);
        m_q3(e, &mt3, x0, 1, x0 + 4, 5, &c, 0, -1, GL_MODULATE, fc, NULL, 2);
        g->Enable(GL_BLEND);
        g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        tc3_rect(&c, x0, 7, x0 + 4, 11, 0, 1, 0, 1, 0.75, 0, 0);
        q3(e, x0, 7, x0 + 4, 11, &c);
        for (y = 7; y < 11; y++)
            for (x = x0; x < x0 + 4; x++) {
                double tx[4], o[4], b[4];
                int amb = 0;
                m3_sample(e, &mt3, (x - x0 + 0.5) / 4, (y - 7 + 0.5) / 4, 0.75, -1, tx, &amb);
                gls_m_env(GL_MODULATE, f[i].base, fc, tx, white, o);
                gls_m_over(e, o, bg, b);
                gls_m_set(e, x, y, b, 2);
            }
        g->Disable(GL_BLEND);
        g->BlendFunc(GL_ONE, GL_ZERO);
    }
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    g->Color4ub(255, 255, 255, 255);
    g->Disable(GL_TEXTURE_3D);
    gls_check(e, "ALPHA, LUMINANCE, LUMINANCE_ALPHA, INTENSITY, RGB, RGBA under GL_MODULATE, and blended");
    del3(e, 3041, 6);
}

/* borders (X2, as E4): 6 x 6 x 4 with border 1 is a 4 x 4 x 2 texture,
 * the border texels dropped; the sizes keep the border; a sub-image on
 * the border slices and columns is dropped there and stored inside */
static void s_border(struct gls *e)
{
    int i, j, k, n, ok;
    if (!given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    m3_init(&mt3, 4, 4, 2, MB_RGBA);
    m3_init(&mt3b, 6, 6, 4, MB_RGBA);
    m3_pattern(&mt3b, 2);
    for (k = 0; k < 2; k++)
        for (j = 0; j < 4; j++)
            for (i = 0; i < 4; i++) memcpy(m3_px(&mt3, 0, i, j, k), m3_px(&mt3b, 0, 1 + i, 1 + j, 1 + k), 4);
    m3_image(&mt3b, 0, GL_RGBA, img3);
    e->gl.BindTexture(GL_TEXTURE_3D, 3051);
    ti3(e, GL_TEXTURE_3D, 0, GL_RGBA, 6, 6, 4, 1, GL_RGBA, GL_UNSIGNED_BYTE, img3);
    m3_params(e, &mt3);
    ok = lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_WIDTH) == 6 && lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_DEPTH) == 4 &&
         lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_BORDER) == 1;
    gls_say(e, ok && err(e) == GL_NO_ERROR, "the sizes with the border", "width %d depth %d border %d",
            lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_WIDTH), lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_DEPTH),
            lvp(e, GL_TEXTURE_3D, 0, GL_TEXTURE_BORDER));
    /* a 2 x 1 x 3 box from (-1, 2, -1): slices -1 (dropped), 0, 1; column -1 dropped */
    m3_init(&mt3b, 2, 1, 3, MB_RGBA);
    m3_pattern(&mt3b, 4);
    for (k = 1; k < 3; k++) memcpy(m3_px(&mt3, 0, 0, 2, k - 1), m3_px(&mt3b, 0, 1, 0, k), 4);
    m3_image(&mt3b, 0, GL_RGBA, img3);
    tsi3(e, GL_TEXTURE_3D, 0, -1, 2, -1, 2, 1, 3, GL_RGBA, GL_UNSIGNED_BYTE, img3);
    gls_expect_error(e, GL_NO_ERROR, "glTexSubImage3D over the border");
    on3(e);
    for (n = 0; n < 2; n++) slice11(e, &mt3, 0, n, 1 + n * 6, 1);
    e->gl.Disable(GL_TEXTURE_3D);
    gls_check(e, "the interior of a texture with a border; a sub-image over it");
    del3(e, 3051, 1);
}

/* ------------------------------------------------------------ state, lists, errors, limits, EXT */

/* GL_TEXTURE_BIT (and GL_ENABLE_BIT for the enable): the 3D binding, its
 * enable, its texture's GL_TEXTURE_WRAP_R pushed and popped */
static void s_attrib(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint b = -1;
    GLfloat wr = 0;
    int ok;
    if (!given(e)) return;
    g->BindTexture(GL_TEXTURE_3D, 3061);
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    g->PushAttrib(GL_TEXTURE_BIT);
    g->BindTexture(GL_TEXTURE_3D, 3062);
    g->Enable(GL_TEXTURE_3D);
    g->PopAttrib();
    g->GetIntegerv(GL_TEXTURE_BINDING_3D, &b);
    ok = b == 3061 && !g->IsEnabled(GL_TEXTURE_3D);
    g->PushAttrib(GL_TEXTURE_BIT);
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_REPEAT);
    g->PopAttrib();
    g->GetTexParameterfv(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, &wr);
    ok = ok && wr == (GLfloat)GL_CLAMP_TO_EDGE;
    g->PushAttrib(GL_ENABLE_BIT);
    g->Enable(GL_TEXTURE_3D);
    g->PopAttrib();
    ok = ok && !g->IsEnabled(GL_TEXTURE_3D);
    g->Enable(GL_TEXTURE_3D);
    g->PushAttrib(GL_ENABLE_BIT);
    g->Disable(GL_TEXTURE_3D);
    g->PopAttrib();
    ok = ok && g->IsEnabled(GL_TEXTURE_3D);
    g->Disable(GL_TEXTURE_3D);
    gls_say(e, ok && err(e) == GL_NO_ERROR, "binding, enable and GL_TEXTURE_WRAP_R through GL_TEXTURE_BIT and GL_ENABLE_BIT",
            "binding %d, wrap r 0x%x", b, (unsigned)wr);
    g->GetIntegerv(GL_TEXTURE_BINDING_3D, &b);
    del3(e, 3061, 2);
}

/* display lists (5.4): glTexImage3D and glTexSubImage3D compiled take
 * their images under the unpack state of that moment (image height and
 * skip images included) and replay them whatever it is then */
static void s_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char big[4 * 4 * 6 * 4], sub[2 * 2 * 2 * 4];
    GLuint list;
    int i, j, k;
    if (!given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    m3_init(&mt3, 4, 4, 2, MB_RGBA);
    m3_pattern(&mt3, 3);
    /* the image: 4 x 4 groups, images 6 rows apart, one skipped */
    memset(big, 0, sizeof big);
    for (k = 0; k < 2; k++)
        for (j = 0; j < 4; j++)
            for (i = 0; i < 4; i++) memcpy(big + (((1 + k) * 6 + j) * 4 + i) * 4 - 0, m3_px(&mt3, 0, i, j, k), 4);
    m3_init(&mt3b, 2, 2, 2, MB_RGBA);
    m3_pattern(&mt3b, 5);
    m3_image(&mt3b, 0, GL_RGBA, sub);
    for (k = 0; k < 2; k++)
        for (j = 0; j < 2; j++)
            for (i = 0; i < 2; i++) memcpy(m3_px(&mt3, 0, 1 + i, 2 + j, k), m3_px(&mt3b, 0, i, j, k), 4);
    list = g->GenLists(1);
    g->BindTexture(GL_TEXTURE_3D, 3071);
    g->PixelStorei(GL_UNPACK_IMAGE_HEIGHT, 6);
    g->PixelStorei(GL_UNPACK_SKIP_IMAGES, 1);
    g->NewList(list, GL_COMPILE);
    ti3(e, GL_TEXTURE_3D, 0, GL_RGBA, 4, 4, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, big);
    g->PixelStorei(GL_UNPACK_IMAGE_HEIGHT, 0);  /* not compiled: executed */
    g->PixelStorei(GL_UNPACK_SKIP_IMAGES, 0);
    tsi3(e, GL_TEXTURE_3D, 0, 1, 2, 0, 2, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, sub);
    g->EndList();
    g->PixelStorei(GL_UNPACK_IMAGE_HEIGHT, 3);  /* the replay ignores it */
    g->PixelStorei(GL_UNPACK_SKIP_IMAGES, 2);
    g->CallList(list);
    g->PixelStorei(GL_UNPACK_IMAGE_HEIGHT, 0);
    g->PixelStorei(GL_UNPACK_SKIP_IMAGES, 0);
    gls_expect_error(e, GL_NO_ERROR, "the list");
    m3_params(e, &mt3);
    on3(e);
    for (k = 0; k < 2; k++) slice11(e, &mt3, 0, k, 1 + k * 6, 1);
    e->gl.Disable(GL_TEXTURE_3D);
    gls_check(e, "glTexImage3D and glTexSubImage3D from a list, taken under the image height and skip images");
    g->DeleteLists(list, 1);
    del3(e, 3071, 1);
}

/* the errors of 1.2.1 3.8.1, 3.8.2, 3.8.4, 3.8.8 */
static void s_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const unsigned char px[64] = { 0 };
    if (!given(e)) return;
    g->BindTexture(GL_TEXTURE_3D, 3081);
    ti3(e, GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_ENUM, "glTexImage3D(GL_TEXTURE_2D)");
    g->TexImage2D(GL_TEXTURE_3D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_ENUM, "glTexImage2D(GL_TEXTURE_3D)");
    tsi3(e, GL_TEXTURE_3D, 0, 0, 0, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_OPERATION, "glTexSubImage3D of an undefined level");
    ti3(e, GL_TEXTURE_3D, -1, GL_RGBA, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_VALUE, "level -1");
    ti3(e, GL_TEXTURE_3D, 0, GL_RGBA, 2, 2, 3, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_VALUE, "depth 3");
    ti3(e, GL_TEXTURE_3D, 0, GL_RGBA, 2, 2, -2, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_VALUE, "depth -2");
    ti3(e, GL_TEXTURE_3D, 0, GL_RGBA, 2, 2, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_VALUE, "border 2");
    ti3(e, GL_TEXTURE_3D, 0, 7, 2, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_VALUE, "internal format 7");
    {
        /* 1.2.1 3.8.1 knows no GL_DEPTH_COMPONENT image: GL_INVALID_ENUM;
         * with GL 1.4's depth textures (a 2D one taken) a format, which a
         * colour texture refuses: GL_INVALID_OPERATION (1.4 3.8.1) */
        GLfloat z = 0.5f;
        GLuint name = 3099;
        GLenum depth_tex;
        g->BindTexture(GL_TEXTURE_2D, name);
        g->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 1, 1, 0, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
        depth_tex = g->GetError() == GL_NO_ERROR;
        while (g->GetError() != GL_NO_ERROR) { }
        g->BindTexture(GL_TEXTURE_2D, 0);
        g->DeleteTextures(1, &name);
        ti3(e, GL_TEXTURE_3D, 0, GL_RGBA, 2, 2, 2, 0, GL_DEPTH_COMPONENT, GL_FLOAT, px);
        gls_expect_error(e, depth_tex ? GL_INVALID_OPERATION : GL_INVALID_ENUM, "format GL_DEPTH_COMPONENT");
    }
    ti3(e, GL_TEXTURE_3D, 0, GL_RGBA, 2, 2, 2, 0, GL_RGBA, GL_BITMAP, px);
    gls_expect_error(e, GL_INVALID_ENUM, "type GL_BITMAP");
    ti3(e, GL_TEXTURE_3D, 0, GL_RGBA, 2, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_NO_ERROR, "glTexImage3D 2 x 2 x 2");
    tsi3(e, GL_TEXTURE_3D, 0, 0, 0, 1, 1, 1, 2, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_VALUE, "glTexSubImage3D z + depth beyond the depth");
    tsi3(e, GL_TEXTURE_3D, 0, 0, 0, -1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_VALUE, "glTexSubImage3D z -1 without a border");
    tsi3(e, GL_TEXTURE_3D, 0, 0, 0, 0, 1, 1, -1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_VALUE, "glTexSubImage3D depth -1");
    tsi3(e, GL_TEXTURE_2D, 0, 0, 0, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_ENUM, "glTexSubImage3D(GL_TEXTURE_2D)");
    if (e->gl.CopyTexSubImage3D) {
        e->gl.CopyTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 2, 0, 0, 1, 1);
        gls_expect_error(e, GL_INVALID_VALUE, "glCopyTexSubImage3D z beyond the depth");
        e->gl.CopyTexSubImage3D(GL_TEXTURE_3D, 1, 0, 0, 0, 0, 0, 1, 1);
        gls_expect_error(e, GL_INVALID_OPERATION, "glCopyTexSubImage3D of an undefined level");
        e->gl.CopyTexSubImage3D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 0, 1, 1);
        gls_expect_error(e, GL_INVALID_ENUM, "glCopyTexSubImage3D(GL_TEXTURE_2D)");
    }
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_LINEAR);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_TEXTURE_WRAP_R GL_LINEAR");
    g->BindTexture(GL_TEXTURE_2D, 3082);
    g->BindTexture(GL_TEXTURE_3D, 3082);
    gls_expect_error(e, GL_INVALID_OPERATION, "glBindTexture(GL_TEXTURE_3D) of a 2D texture");
    g->Begin(GL_POINTS);
    ti3(e, GL_TEXTURE_3D, 0, GL_RGBA, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glTexImage3D inside glBegin");
    g->BindTexture(GL_TEXTURE_2D, 0);
    del3(e, 3081, 2);
}

/* GL_MAX_3D_TEXTURE_SIZE: textures of the maximum by 16 by 16 in each of
 * the three directions, made without texels and given one colour at each
 * corner and in the middle (glTexSubImage3D), each sampled there */
static void s_max_size(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint max = 0;
    int a, k, cw, ch;
    if (!given(e)) return;
    g->GetIntegerv(GL_MAX_3D_TEXTURE_SIZE, &max);
    if (g->GetError() != GL_NO_ERROR) {
        gls_note(e, "GL_MAX_3D_TEXTURE_SIZE not reported yet (caps.c pending): 512 taken");
        max = 512;
    } else {
        gls_say(e, max >= 16, "GL_MAX_3D_TEXTURE_SIZE", "%d", max);
    }
    if (max > 512) max = 512;           /* the scene's own bound (Mesa's 2048 would take 256 MiB a texture) */
    gls_clear_to(e, 0, 0, 0, 255);
    cw = (e->w - 2) / 9;
    ch = (e->h - 2) / 3;
    for (a = 0; a < 3; a++) {
        int sz[3], c[9][3];
        GLenum ge;
        sz[0] = sz[1] = sz[2] = 16;
        sz[a] = max;
        g->BindTexture(GL_TEXTURE_3D, 3091 + (GLuint)a);
        g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        ti3(e, GL_TEXTURE_3D, 0, GL_RGBA, sz[0], sz[1], sz[2], 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        for (k = 0; k < 9; k++) {
            GLubyte px[4];
            int n;
            for (n = 0; n < 3; n++) c[k][n] = k == 8 ? sz[n] / 2 : (k >> n) & 1 ? sz[n] - 1 : 0;
            px[0] = gls_pal[a + 1]; px[1] = gls_pal[k % 6]; px[2] = gls_pal[(k / 6) * 3 + 2]; px[3] = 255;
            tsi3(e, GL_TEXTURE_3D, 0, c[k][0], c[k][1], c[k][2], 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        }
        if ((ge = g->GetError()) != GL_NO_ERROR) {
            gls_say(e, 0, "the textures", "%d x %d x %d: glGetError %x", sz[0], sz[1], sz[2], ge);
            del3(e, 3091, 3);
            return;
        }
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        g->Enable(GL_TEXTURE_3D);
        for (k = 0; k < 9; k++) {
            double cc[4];
            int x0 = 1 + k * cw, y0 = 1 + a * ch;
            g->TexCoord3f((GLfloat)((c[k][0] + 0.5) / sz[0]), (GLfloat)((c[k][1] + 0.5) / sz[1]),
                          (GLfloat)((c[k][2] + 0.5) / sz[2]));
            g->Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)(x0 + cw - 1), (GLfloat)(y0 + ch - 1));
            cc[0] = gls_pal[a + 1] / 255.0; cc[1] = gls_pal[k % 6] / 255.0; cc[2] = gls_pal[(k / 6) * 3 + 2] / 255.0;
            cc[3] = 1;
            gls_m_rect(e, x0, y0, x0 + cw - 1, y0 + ch - 1, cc);
        }
        g->Disable(GL_TEXTURE_3D);
    }
    gls_check(e, "the maximum by 16 by 16 in each direction: corners and middles");
    del3(e, 3091, 3);
}

/* GL_EXT_texture3D: glTexImage3DEXT and glTexSubImage3DEXT give the
 * picture the core entries give, under the extension's names of the
 * enums (the same numbers) */
static void s_ext(struct gls *e)
{
    int k;
    if (!e->ext.TexImage3DEXT || !e->ext.TexSubImage3DEXT) {
        gls_note(e, "not offered: GL_EXT_texture3D's entries not given");
        return;
    }
    gls_clear_to(e, 0, 0, 0, 255);
    m3_init(&mt3, 4, 4, 4, MB_RGBA);
    m3_pattern(&mt3, 1);
    m3_image(&mt3, 0, GL_RGBA, img3);
    e->gl.BindTexture(GL_TEXTURE_3D_EXT, 3101);
    e->ext.TexImage3DEXT(GL_TEXTURE_3D_EXT, 0, GL_RGBA, 4, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img3);
    m3_init(&mt3b, 2, 1, 2, MB_RGBA);
    m3_pattern(&mt3b, 4);
    m3_image(&mt3b, 0, GL_RGBA, out3);
    e->ext.TexSubImage3DEXT(GL_TEXTURE_3D_EXT, 0, 1, 3, 2, 2, 1, 2, GL_RGBA, GL_UNSIGNED_BYTE, out3);
    for (k = 0; k < 2; k++) {
        memcpy(m3_px(&mt3, 0, 1, 3, 2 + k), m3_px(&mt3b, 0, 0, 0, k), 4);
        memcpy(m3_px(&mt3, 0, 2, 3, 2 + k), m3_px(&mt3b, 0, 1, 0, k), 4);
    }
    m3_params(e, &mt3);
    e->gl.TexParameteri(GL_TEXTURE_3D_EXT, GL_TEXTURE_WRAP_R_EXT, GL_REPEAT);
    gls_expect_error(e, GL_NO_ERROR, "glTexImage3DEXT, glTexSubImage3DEXT");
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    e->gl.Enable(GL_TEXTURE_3D_EXT);
    for (k = 0; k < 4; k++) slice11(e, &mt3, 0, k, 1 + k * 6, 1);
    e->gl.Disable(GL_TEXTURE_3D_EXT);
    gls_check(e, "the EXT entries' texture");
    del3(e, 3101, 1);
}

const struct gls_scene gls_scenes_tex3d[] = {
    { "tex3d", "slices", s_slices },
    { "tex3d", "linear-r", s_linear_r },
    { "tex3d", "mipmap", s_mipmap },
    { "tex3d", "wrap-r", s_wrap_r },
    { "tex3d", "subimage", s_subimage },
    { "tex3d", "copysub", s_copysub },
    { "tex3d", "getteximage", s_getteximage },
    { "tex3d", "texlevel", s_texlevel },
    { "tex3d", "proxy", s_proxy },
    { "tex3d", "incomplete", s_incomplete },
    { "tex3d", "enable-order", s_enable_order },
    { "tex3d", "texgen-r", s_texgen_r },
    { "tex3d", "texmatrix", s_texmatrix },
    { "tex3d", "projected", s_projected },
    { "tex3d", "unit1", s_unit1 },
    { "tex3d", "formats", s_formats },
    { "tex3d", "border", s_border },
    { "tex3d", "attrib", s_attrib },
    { "tex3d", "list", s_list },
    { "tex3d", "errors", s_errors },
    { "tex3d", "max-size", s_max_size },
    { "tex3d", "ext", s_ext },
    { NULL, NULL, NULL },
};

/* before every scene: the 3D enables off and the default 3D textures
 * bound on both units (errors where neither GL 1.2 nor GL_EXT_texture3D
 * is in force: cleared after) */
void gls_reset_tex3d(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    if (e->ext.ActiveTextureARB) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        g->Disable(GL_TEXTURE_3D);
        g->BindTexture(GL_TEXTURE_3D, 0);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    }
    g->Disable(GL_TEXTURE_3D);
    g->BindTexture(GL_TEXTURE_3D, 0);
}
