/* SPDX-License-Identifier: MIT */
/*
 * scenes_teximage.c - the scenes of texture images
 * (docs/history/plans/gl11-plan.md 5, WP4): `tex1d`, `copytex`, `getteximage`,
 * `texlevel`, `proxy`, `texborder` (E4), `texindex`, `deftex` (the
 * default texture object as Quake 2's cinematics use it). Written against the
 * GL API and judged against scenes.c's model (scenes_int.h).
 *
 * The copies are judged against the colour buffer itself: the scene draws
 * a pattern of cells in the palette's colours, reads the drawable back
 * with glReadPixels, and a texel copied from window pixel (x, y) must be
 * that pixel's RGBA as read (3.8.2: the rectangle as glCopyPixels reads
 * it, its lowest row texel row 0), seen through glGetTexImage and drawn
 * 1:1 with GL_NEAREST.
 */
#include "scenes_int.h"
#include <string.h>                     /* memcpy, memset, memcmp: hal32/crt.c in gltest */

/* ------------------------------------------------------------ helpers */

static GLubyte src[GLS_MAX_W * GLS_MAX_H * 4];          /* the drawable as read after pattern() */
static GLubyte buf[64 * 64 * 16 + 256];                 /* glGetTexImage's answers */
static struct mt mtx;

static const double white[4] = { 1, 1, 1, 1 };

/* the GL error now, cleared */
static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

/* cells of 3 x 2 pixels in the palette's colours, each its own alpha (at
 * 16 bpp every alpha reads 1); then the drawable read back into src */
static void pattern(struct gls *e)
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
    g->ReadPixels(0, 0, e->w, e->h, GL_RGBA, GL_UNSIGNED_BYTE, src);
}

/* window pixel (x, y) as src holds it */
static const GLubyte *spx(const struct gls *e, int x, int y)
{
    return src + (y * e->w + x) * 4;
}

/* the model: every pixel as src holds it (what pattern() left), judged exactly */
static void m_src(struct gls *e)
{
    int x, y, k;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double c[4];
            for (k = 0; k < 4; k++) c[k] = spx(e, x, y)[k] / 255.0;
            gls_m_set(e, x, y, c, 1);
        }
}

/* table 3.15 then table 6.1: what glGetTexImage gives as RGBA for an RGBA
 * pixel kept in a texture of base `base` */
static void base_rgba(int base, const GLubyte *p, GLubyte *o)
{
    o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; o[3] = p[3];
    switch (base) {
    case MB_A: o[0] = o[1] = o[2] = 0; break;
    case MB_L: case MB_I: o[1] = o[2] = 0; o[3] = 255; break;
    case MB_LA: o[1] = o[2] = 0; break;
    case MB_RGB: o[3] = 255; break;
    }
}

/* the same texel as the model's texture of base `base` keeps it (scenes.c's keep: L and I in R) */
static void base_keep(int base, const GLubyte *p, unsigned char *o)
{
    o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; o[3] = p[3];
    if (base == MB_A) o[0] = o[1] = o[2] = 0;
    if (base == MB_L || base == MB_I) { o[1] = o[2] = 0; o[3] = base == MB_I ? p[0] : 255; }
    if (base == MB_LA) o[1] = o[2] = 0;
    if (base == MB_RGB) o[3] = 255;
}

/* a textured quad drawn 1:1 at (x0, y0), w x h pixels for a w x h level:
 * texel (i, j) at pixel (x0 + i, y0 + j) */
static void quad11(struct gls *e, int x0, int y0, int w, int h)
{
    gls_tquad(e, x0, y0, x0 + w, y0 + h, 0, 0, 1, 1);
}

/* glGetTexImage(target, level) as RGBA bytes against want (w x h), the
 * wrong components counted */
static int get_rgba(struct gls *e, GLenum target, int level, const GLubyte *want, int w, int h)
{
    int i, bad = 0;
    for (i = 0; i < w * h * 4; i++) buf[i] = 0xcd;
    e->gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    e->gl.GetTexImage(target, level, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    for (i = 0; i < w * h * 4; i++)
        if (buf[i] != want[i]) bad++;
    return bad;
}

static void tex_nearest(struct gls *e, GLenum target)
{
    e->gl.TexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    e->gl.TexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}

static void del(struct gls *e, GLuint first, GLuint n)
{
    GLuint i;
    for (i = 0; i < n; i++) {
        GLuint t = first + i;
        e->gl.DeleteTextures(1, &t);
    }
}

/* ------------------------------------------------------------ tex1d */

/* A 1D texture of 16 texels: GL_NEAREST drawn 1:1 and 2:1 with t going
 * over the quad (a 1D texture has no t), GL_LINEAR magnified, a luminance
 * one under GL_REPLACE, and GL_TEXTURE_BINDING_1D */
static void s_tex1d_basic(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte img[16 * 4];
    static const double f[4] = { 96 / 255.0, 160 / 255.0, 224 / 255.0, 192 / 255.0 };
    GLint b = -1;
    int i, k;
    gls_clear_to(e, 0, 0, 0, 255);
    gls_mt_init(&mtx, 16, 1, MB_RGBA);
    mtx.minf = mtx.magf = GL_NEAREST;
    for (i = 0; i < 16; i++)
        for (k = 0; k < 4; k++) img[i * 4 + k] = mtx.tx[0][i * 4 + k] = (unsigned char)((i * 37 + k * 71 + 16) & 255);
    g->BindTexture(GL_TEXTURE_1D, 1001);
    tex_nearest(e, GL_TEXTURE_1D);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_RGBA, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    g->GetIntegerv(GL_TEXTURE_BINDING_1D, &b);
    gls_expect_error(e, GL_NO_ERROR, "glTexImage1D");
    gls_say(e, b == 1001, "binding", "GL_TEXTURE_BINDING_1D %d (1001)", b);
    g->Enable(GL_TEXTURE_1D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    gls_tquad(e, 2, 2, 18, 6, 0, 0, 1, 1);
    gls_m_tquad(e, &mtx, 2, 2, 18, 6, 0, 0, 1, 1, -1, GL_REPLACE, f, white, NULL, 1);
    gls_tquad(e, 20, 2, 52, 10, 0, -3, 1, 5);              /* 2:1, t from -3 to 5 */
    gls_m_tquad(e, &mtx, 20, 2, 52, 10, 0, 0, 1, 0, -1, GL_REPLACE, f, white, NULL, 1);
    /* magnified GL_LINEAR, s repeating, t constant */
    g->TexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    mtx.magf = GL_LINEAR;
    gls_tquad(e, 2, 12, 50, 16, 0.0, 0.5, 1.0, 0.5);
    gls_m_tquad(e, &mtx, 2, 12, 50, 16, 0.0, 0.5, 1.0, 0.5, -1, GL_REPLACE, f, white, NULL, 2);
    /* a luminance texture under GL_REPLACE: (L, L, L) with the fragment's alpha */
    gls_mt_init(&mtx, 8, 1, MB_L);
    mtx.minf = mtx.magf = GL_NEAREST;
    for (i = 0; i < 8; i++) {
        img[i] = (GLubyte)(i * 32 + 16);
        mtx.tx[0][i * 4] = img[i];
        mtx.tx[0][i * 4 + 1] = mtx.tx[0][i * 4 + 2] = 0;
        mtx.tx[0][i * 4 + 3] = 255;
    }
    g->BindTexture(GL_TEXTURE_1D, 1002);
    tex_nearest(e, GL_TEXTURE_1D);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_LUMINANCE, 8, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, img);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    g->Color4f((GLfloat)f[0], (GLfloat)f[1], (GLfloat)f[2], (GLfloat)f[3]);
    gls_tquad(e, 2, 20, 34, 24, 0, 0, 1, 1);
    gls_m_tquad(e, &mtx, 2, 20, 34, 24, 0, 0, 1, 1, -1, GL_REPLACE, f, white, NULL, 1);
    g->Color4ub(255, 255, 255, 255);
    g->Disable(GL_TEXTURE_1D);
    gls_check(e, "16 RGBA texels 1:1 and 2:1 (t across the quad), magnified GL_LINEAR, 8 luminance texels");
    del(e, 1001, 2);
}

/* A 1D chain of 32 texels to 1, each level one colour, under
 * GL_NEAREST_MIPMAP_NEAREST: a quad w pixels wide over the whole texture
 * has lambda log2(32 / w); t constant (the hardware's level of detail on
 * a 1D texture is a 2D one's: a t that varies would count) */
static void s_tex1d_mipmap(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte img[32 * 4];
    int l, i, x;
    gls_clear_to(e, 0, 0, 0, 255);
    gls_mt_init(&mtx, 32, 1, MB_RGBA);
    mtx.nlvl = 6;
    mtx.minf = GL_NEAREST_MIPMAP_NEAREST;
    mtx.magf = GL_NEAREST;
    g->BindTexture(GL_TEXTURE_1D, 1010);
    g->TexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    g->TexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    for (l = 0; l < 6; l++) {
        double c[4];
        GLubyte b[4];
        gls_colour_of(l + 2, c, b);
        for (i = 0; i < (32 >> l); i++) {
            int k;
            for (k = 0; k < 4; k++) img[i * 4 + k] = mtx.tx[l][i * 4 + k] = b[k];
        }
        g->TexImage1D(GL_TEXTURE_1D, l, GL_RGB, 32 >> l, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    }
    gls_expect_error(e, GL_NO_ERROR, "glTexImage1D of six levels");
    g->Enable(GL_TEXTURE_1D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    for (l = 0, x = 1; l < 4; l++) {
        int w = 32 >> l;
        if (x + w > e->w) break;
        gls_tquad(e, x, 4, x + w, 12, 0, 0.5, 1, 0.5);
        gls_m_tquad(e, &mtx, x, 4, x + w, 12, 0, 0.5, 1, 0.5, (double)l, GL_REPLACE, white, white, NULL, 1);
        x += w + 1;
    }
    g->Disable(GL_TEXTURE_1D);
    gls_check(e, "levels 0..3 of a 32-texel chain under GL_NEAREST_MIPMAP_NEAREST");
    del(e, 1010, 1);
}

/* a 1 x 1 texture of one colour on target `target` */
static void solid(struct gls *e, GLenum target, GLuint name, int r, int gg, int b)
{
    GLubyte px[4];
    px[0] = (GLubyte)r; px[1] = (GLubyte)gg; px[2] = (GLubyte)b; px[3] = 255;
    e->gl.BindTexture(target, name);
    tex_nearest(e, target);
    if (target == GL_TEXTURE_1D) e->gl.TexImage1D(target, 0, GL_RGB, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    else e->gl.TexImage2D(target, 0, GL_RGB, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
}

/* 3.8.10: GL_TEXTURE_2D wins over GL_TEXTURE_1D; both off: no texture */
static void s_tex1d_enable(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int on1[5] = { 1, 1, 0, 1, 0 }, on2[5] = { 0, 1, 1, 0, 0 };
    int i;
    GLboolean q;
    gls_clear_to(e, 0, 0, 0, 255);
    solid(e, GL_TEXTURE_1D, 1020, 255, 0, 0);
    solid(e, GL_TEXTURE_2D, 1021, 0, 255, 0);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Color4ub(0, 0, 255, 255);
    for (i = 0; i < 5; i++) {
        double c[4] = { 0, 0, 0, 1 };
        if (on1[i]) g->Enable(GL_TEXTURE_1D); else g->Disable(GL_TEXTURE_1D);
        if (on2[i]) g->Enable(GL_TEXTURE_2D); else g->Disable(GL_TEXTURE_2D);
        q = g->IsEnabled(GL_TEXTURE_1D);
        if (q != (on1[i] ? GL_TRUE : GL_FALSE)) gls_say(e, 0, "IsEnabled", "glIsEnabled(GL_TEXTURE_1D) %d", q);
        gls_tquad(e, 2 + i * 8, 4, 8 + i * 8, 10, 0, 0, 1, 1);
        if (on2[i]) c[1] = 1;
        else if (on1[i]) c[0] = 1;
        else c[2] = 1;
        gls_m_rect(e, 2 + i * 8, 4, 8 + i * 8, 10, c);
    }
    g->Disable(GL_TEXTURE_1D);
    g->Disable(GL_TEXTURE_2D);
    g->Color4ub(255, 255, 255, 255);
    gls_check(e, "1D alone, 1D and 2D (2D), 2D alone, 1D alone, neither");
    del(e, 1020, 2);
}

/* glTexSubImage1D into a 16-texel texture: 5 texels at 3, one at 15;
 * GL_UNPACK_ALIGNMENT does not matter for one row */
static void s_tex1d_subimage(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte img[16 * 4];
    int i, k;
    gls_clear_to(e, 0, 0, 0, 255);
    gls_mt_init(&mtx, 16, 1, MB_RGBA);
    mtx.minf = mtx.magf = GL_NEAREST;
    for (i = 0; i < 16; i++)
        for (k = 0; k < 4; k++) img[i * 4 + k] = mtx.tx[0][i * 4 + k] = (unsigned char)(k == 3 ? 255 : i * 15 + k * 40);
    g->BindTexture(GL_TEXTURE_1D, 1030);
    tex_nearest(e, GL_TEXTURE_1D);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_RGBA8, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    for (i = 0; i < 5; i++) {
        unsigned char *m = &mtx.tx[0][(3 + i) * 4];
        img[i * 3] = m[0] = (unsigned char)(250 - i * 50);
        img[i * 3 + 1] = m[1] = 200;
        img[i * 3 + 2] = m[2] = (unsigned char)(i * 60);
    }
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->TexSubImage1D(GL_TEXTURE_1D, 0, 3, 5, GL_RGB, GL_UNSIGNED_BYTE, img);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    img[0] = 1; img[1] = 2; img[2] = 3; img[3] = 4;
    memcpy(&mtx.tx[0][15 * 4], img, 4);
    g->TexSubImage1D(GL_TEXTURE_1D, 0, 15, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_expect_error(e, GL_NO_ERROR, "glTexSubImage1D");
    g->Enable(GL_TEXTURE_1D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    gls_tquad(e, 4, 4, 36, 10, 0, 0, 1, 1);
    gls_m_tquad(e, &mtx, 4, 4, 36, 10, 0, 0, 1, 1, -1, GL_REPLACE, white, white, NULL, 1);
    g->Disable(GL_TEXTURE_1D);
    gls_check(e, "5 RGB texels at 3 (alignment 1), one RGBA texel at 15");
    del(e, 1030, 1);
}

/* the errors GL 1.1 and Mesa agree on */
static void s_tex1d_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte img[64];
    memset(img, 128, sizeof img);
    g->BindTexture(GL_TEXTURE_1D, 1040);
    g->TexImage1D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_expect_error(e, GL_INVALID_ENUM, "glTexImage1D(GL_TEXTURE_2D)");
    g->TexImage2D(GL_TEXTURE_1D, 0, GL_RGBA, 4, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_expect_error(e, GL_INVALID_ENUM, "glTexImage2D(GL_TEXTURE_1D)");
    g->TexImage1D(GL_TEXTURE_1D, -1, GL_RGBA, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_expect_error(e, GL_INVALID_VALUE, "level -1");
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_RGBA, 4, 2, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_expect_error(e, GL_INVALID_VALUE, "border 2");
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_RGBA, -4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_expect_error(e, GL_INVALID_VALUE, "width -4");
    g->TexSubImage1D(GL_TEXTURE_1D, 0, 0, 2, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_expect_error(e, GL_INVALID_OPERATION, "glTexSubImage1D of an undefined level");
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_RGBA, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    g->TexSubImage1D(GL_TEXTURE_1D, 0, 3, 2, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_expect_error(e, GL_INVALID_VALUE, "glTexSubImage1D past the end");
    g->TexSubImage1D(GL_TEXTURE_1D, 0, -1, 2, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_expect_error(e, GL_INVALID_VALUE, "glTexSubImage1D before the start");
    g->BindTexture(GL_TEXTURE_2D, 1040);                   /* a 1D texture's name */
    gls_expect_error(e, GL_INVALID_OPERATION, "glBindTexture(GL_TEXTURE_2D) of a 1D texture");
    del(e, 1040, 1);
}

/* ------------------------------------------------------------ copytex */

/* glCopyTexImage2D of a 16 x 16 rectangle into level 0 and of smaller
 * ones into levels 1 .. 4: glGetTexImage of each level and the texture
 * drawn (level 0 1:1, then each level by GL_NEAREST_MIPMAP_NEAREST at
 * lambda = level) */
static void s_copytex_image(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte want[16 * 16 * 4];
    static const int sx[5] = { 5, 30, 41, 50, 60 }, sy[5] = { 3, 7, 30, 1, 40 };
    int l, i, j, k, bad[5], x;
    pattern(e);
    g->BindTexture(GL_TEXTURE_2D, 1100);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gls_mt_init(&mtx, 16, 16, MB_RGBA);
    mtx.nlvl = 5;
    mtx.minf = GL_NEAREST_MIPMAP_NEAREST;
    mtx.magf = GL_NEAREST;
    for (l = 0; l < 5; l++) {
        int n = 16 >> l;
        g->CopyTexImage2D(GL_TEXTURE_2D, l, GL_RGBA, sx[l], sy[l], n, n, 0);
        for (j = 0; j < n; j++)
            for (i = 0; i < n; i++)
                for (k = 0; k < 4; k++)
                    mtx.tx[l][(j * n + i) * 4 + k] = want[(j * n + i) * 4 + k] = spx(e, sx[l] + i, sy[l] + j)[k];
        bad[l] = get_rgba(e, GL_TEXTURE_2D, l, want, n, n);
    }
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage2D, glGetTexImage");
    gls_say(e, !(bad[0] | bad[1] | bad[2] | bad[3] | bad[4]), "glGetTexImage",
            "levels 0..4 copied from the pattern: %d, %d, %d, %d, %d components wrong", bad[0], bad[1], bad[2], bad[3],
            bad[4]);
    m_src(e);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    for (l = 0, x = 1; l < 5; l++) {
        int n = 16 >> l;
        gls_tquad(e, x, 26, x + n, 26 + n, 0, 0, 1, 1);
        gls_m_tquad(e, &mtx, x, 26, x + n, 26 + n, 0, 0, 1, 1, (double)l, GL_REPLACE, white, white, NULL, 1);
        x += n + 1;
    }
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "the five levels drawn, each at its own level of detail");
    del(e, 1100, 1);
}

/* glCopyTexSubImage2D into a texture given by glTexImage2D: a 7 x 5
 * rectangle at (4, 2), one reaching past the drawable's right edge (only
 * its part inside is judged), one from below the drawable's lowest row;
 * glCopyTexImage1D and glCopyTexSubImage1D of one row */
static void s_copytex_sub(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte img[16 * 16 * 4], want[16 * 16 * 4];
    static unsigned char judge[16 * 16];
    int i, j, k, bad = 0, xr = e->w - 3;
    pattern(e);
    for (i = 0; i < 16 * 16; i++) {
        for (k = 0; k < 4; k++) img[i * 4 + k] = want[i * 4 + k] = (GLubyte)(k == 3 ? 255 : (i * 13 + k * 77) & 255);
        judge[i] = 1;
    }
    g->BindTexture(GL_TEXTURE_2D, 1110);
    tex_nearest(e, GL_TEXTURE_2D);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 4, 2, 10, 20, 7, 5);
    for (j = 0; j < 5; j++)
        for (i = 0; i < 7; i++) memcpy(&want[((2 + j) * 16 + 4 + i) * 4], spx(e, 10 + i, 20 + j), 4);
    /* columns xr .. xr + 5 at row 30..32 into (9, 10): the three past the edge are undefined */
    g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 9, 10, xr, 30, 6, 3);
    for (j = 0; j < 3; j++)
        for (i = 0; i < 6; i++) {
            if (xr + i < e->w) memcpy(&want[((10 + j) * 16 + 9 + i) * 4], spx(e, xr + i, 30 + j), 4);
            else judge[(10 + j) * 16 + 9 + i] = 0;
        }
    /* rows -2 .. 1 at column 33 into (0, 12): the two below the drawable are undefined */
    g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 12, 33, -2, 3, 4);
    for (j = 0; j < 4; j++)
        for (i = 0; i < 3; i++) {
            if (j >= 2) memcpy(&want[((12 + j) * 16 + i) * 4], spx(e, 33 + i, j - 2), 4);
            else judge[(12 + j) * 16 + i] = 0;
        }
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexSubImage2D");
    e->gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->GetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    for (i = 0; i < 16 * 16; i++)
        if (judge[i] && memcmp(&buf[i * 4], &want[i * 4], 4)) bad++;
    gls_say(e, !bad, "2D", "three sub-rectangles copied into a 16 x 16 texture: %d texels wrong", bad);
    /* 1D: a row of 16 at (2, 7), then 5 pixels at (40, 31) into texel 3 */
    g->BindTexture(GL_TEXTURE_1D, 1111);
    tex_nearest(e, GL_TEXTURE_1D);
    g->CopyTexImage1D(GL_TEXTURE_1D, 0, GL_RGBA8, 2, 7, 16, 0);
    for (i = 0; i < 16; i++) memcpy(&want[i * 4], spx(e, 2 + i, 7), 4);
    g->CopyTexSubImage1D(GL_TEXTURE_1D, 0, 3, 40, 31, 5);
    for (i = 0; i < 5; i++) memcpy(&want[(3 + i) * 4], spx(e, 40 + i, 31), 4);
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage1D, glCopyTexSubImage1D");
    bad = get_rgba(e, GL_TEXTURE_1D, 0, want, 16, 1);
    gls_say(e, !bad, "1D", "16 texels from row 7, 5 of them from row 31: %d components wrong", bad);
    /* drawn: the 1D texture 1:1 over the pattern */
    m_src(e);
    g->Enable(GL_TEXTURE_1D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    gls_mt_init(&mtx, 16, 1, MB_RGBA);
    mtx.minf = mtx.magf = GL_NEAREST;
    memcpy(mtx.tx[0], want, 16 * 4);
    quad11(e, 20, 40, 16, 4);
    gls_m_tquad(e, &mtx, 20, 40, 36, 44, 0, 0, 1, 1, -1, GL_REPLACE, white, white, NULL, 1);
    g->Disable(GL_TEXTURE_1D);
    gls_check(e, "the copied 1D texture drawn 1:1");
    /* errors */
    g->BindTexture(GL_TEXTURE_2D, 1112);
    g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 2, 2);
    gls_expect_error(e, GL_INVALID_OPERATION, "glCopyTexSubImage2D of an undefined level");
    g->BindTexture(GL_TEXTURE_2D, 1110);
    g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 12, 0, 0, 0, 5, 2);
    gls_expect_error(e, GL_INVALID_VALUE, "glCopyTexSubImage2D past the right edge");
    g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, -1, 0, 0, 2, 2);
    gls_expect_error(e, GL_INVALID_VALUE, "glCopyTexSubImage2D below the lowest row");
    g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, -2, 2);
    gls_expect_error(e, GL_INVALID_VALUE, "glCopyTexSubImage2D of width -2");
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 4, 4, 2);
    gls_expect_error(e, GL_INVALID_VALUE, "glCopyTexImage2D of border 2");
    g->CopyTexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, 0, 0, 4, 4, 0);
    gls_expect_error(e, GL_INVALID_ENUM, "glCopyTexImage2D(GL_PROXY_TEXTURE_2D)");
    g->CopyTexImage1D(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 4, 0);
    gls_expect_error(e, GL_INVALID_ENUM, "glCopyTexImage1D(GL_TEXTURE_2D)");
    del(e, 1110, 3);
}

/* glCopyTexImage2D into every base internal format: glGetTexImage gives
 * table 3.15 through table 6.1; drawn under GL_REPLACE (table 3.11) with
 * the fragment's colour where the format has none */
static void s_copytex_formats(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { GLint internal; int base; } f[] = {
        { GL_RGBA, MB_RGBA }, { GL_RGB, MB_RGB }, { GL_LUMINANCE, MB_L }, { GL_ALPHA, MB_A },
        { GL_LUMINANCE_ALPHA, MB_LA }, { GL_INTENSITY, MB_I }, { GL_RGBA8, MB_RGBA }, { GL_RGB8, MB_RGB },
        { GL_LUMINANCE8, MB_L }, { GL_ALPHA8, MB_A }, { GL_LUMINANCE8_ALPHA8, MB_LA }, { GL_INTENSITY8, MB_I },
    };
    static const double frag[4] = { 96 / 255.0, 160 / 255.0, 224 / 255.0, 192 / 255.0 };
    static GLubyte want[8 * 8 * 4];
    unsigned n;
    int i, j, bad = 0, first = -1;
    pattern(e);
    m_src(e);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    for (n = 0; n < sizeof f / sizeof f[0]; n++) {
        int sx = 3 + (int)n * 4, sy = 2 + (int)n, x = 1 + (int)(n % 6) * 10, y = 24 + (int)(n / 6) * 10, b;
        g->BindTexture(GL_TEXTURE_2D, 1120 + n);
        tex_nearest(e, GL_TEXTURE_2D);
        g->CopyTexImage2D(GL_TEXTURE_2D, 0, (GLenum)f[n].internal, sx, sy, 8, 8, 0);
        gls_mt_init(&mtx, 8, 8, f[n].base);
        mtx.minf = mtx.magf = GL_NEAREST;
        for (j = 0; j < 8; j++)
            for (i = 0; i < 8; i++) {
                base_rgba(f[n].base, spx(e, sx + i, sy + j), &want[(j * 8 + i) * 4]);
                base_keep(f[n].base, spx(e, sx + i, sy + j), &mtx.tx[0][(j * 8 + i) * 4]);
            }
        b = get_rgba(e, GL_TEXTURE_2D, 0, want, 8, 8);
        if (b && first < 0) first = (int)n;
        bad += b;
        if (x + 8 > e->w || y + 8 > e->h) continue;
        g->Enable(GL_TEXTURE_2D);
        g->Color4f((GLfloat)frag[0], (GLfloat)frag[1], (GLfloat)frag[2], (GLfloat)frag[3]);
        quad11(e, x, y, 8, 8);
        g->Disable(GL_TEXTURE_2D);
        gls_m_tquad(e, &mtx, x, y, x + 8, y + 8, 0, 0, 1, 1, -1, GL_REPLACE, frag, white, NULL, 1);
    }
    g->Color4ub(255, 255, 255, 255);
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage2D of the twelve formats");
    gls_say(e, !bad, "glGetTexImage", "12 internal formats: %d components wrong (first in format %d)", bad, first);
    gls_check(e, "the twelve copies drawn under GL_REPLACE");
    del(e, 1120, sizeof f / sizeof f[0]);
}

/* The two paths of a copy into RGB or RGBA storage: the 2D engine's
 * blit (no pixel transfer) and the read-back through the CPU (a transfer
 * that is not the identity: an alpha bias of 1/1024, which changes no
 * byte) must give the same texels */
static void s_copytex_paths(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte a[32 * 32 * 4], want[32 * 32 * 4];
    int i, j, bad, pass;
    pattern(e);
    for (j = 0; j < 32; j++)
        for (i = 0; i < 32; i++) memcpy(&want[(j * 32 + i) * 4], spx(e, 9 + i, 5 + j), 4);
    for (pass = 0; pass < 2; pass++) {
        GLint internal = pass ? GL_RGB : GL_RGBA;
        if (pass) for (i = 0; i < 32 * 32; i++) want[i * 4 + 3] = 255;
        g->BindTexture(GL_TEXTURE_2D, 1130);
        tex_nearest(e, GL_TEXTURE_2D);
        g->CopyTexImage2D(GL_TEXTURE_2D, 0, (GLenum)internal, 9, 5, 32, 32, 0);
        bad = get_rgba(e, GL_TEXTURE_2D, 0, want, 32, 32);
        gls_say(e, !bad, pass ? "blit RGB" : "blit RGBA", "32 x 32 at (9, 5): %d components wrong", bad);
        g->PixelTransferf(GL_ALPHA_BIAS, 1.0f / 1024.0f);
        if (g->GetError() != GL_NO_ERROR) {
            gls_note(e, "glPixelTransferf not implemented: the read-back path not compared");
            g->PixelTransferf(GL_ALPHA_BIAS, 0.0f);
            (void)err(e);
            continue;
        }
        g->CopyTexImage2D(GL_TEXTURE_2D, 0, (GLenum)internal, 9, 5, 32, 32, 0);
        g->PixelTransferf(GL_ALPHA_BIAS, 0.0f);
        memcpy(a, want, sizeof a);
        bad = get_rgba(e, GL_TEXTURE_2D, 0, a, 32, 32);
        gls_say(e, !bad, pass ? "read-back RGB" : "read-back RGBA", "the same under an alpha bias of 1/1024: %d components wrong",
                bad);
    }
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage2D");
    del(e, 1130, 1);
}

/* A copy of a drawn triangle's edges (under forced FSAA the resolved
 * colours): the texels are the colour buffer as glReadPixels reads it */
static void s_copytex_fsaa(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte want[32 * 16 * 4];
    int i, j, bad;
    gls_clear_to(e, 32, 64, 96, 255);
    g->Begin(GL_TRIANGLES);
    g->Color4ub(255, 0, 0, 255); gls_vtx(e, 2.3, 1.7);
    g->Color4ub(0, 255, 0, 255); gls_vtx(e, 31.6, 4.2);
    g->Color4ub(0, 0, 255, 255); gls_vtx(e, 12.1, 15.4);
    g->End();
    g->Color4ub(255, 255, 255, 255);
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->ReadPixels(0, 0, e->w, e->h, GL_RGBA, GL_UNSIGNED_BYTE, src);
    for (j = 0; j < 16; j++)
        for (i = 0; i < 32; i++) memcpy(&want[(j * 32 + i) * 4], spx(e, i, j), 4);
    g->BindTexture(GL_TEXTURE_2D, 1140);
    tex_nearest(e, GL_TEXTURE_2D);
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 32, 16, 0);
    bad = get_rgba(e, GL_TEXTURE_2D, 0, want, 32, 16);
    gls_say(e, !bad, "glGetTexImage", "a triangle's edges copied: %d components wrong", bad);
    m_src(e);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    gls_mt_init(&mtx, 32, 16, MB_RGBA);
    mtx.minf = mtx.magf = GL_NEAREST;
    memcpy(mtx.tx[0], want, sizeof want);
    quad11(e, 0, 24, 32, 16);
    gls_m_tquad(e, &mtx, 0, 24, 32, 40, 0, 0, 1, 1, -1, GL_REPLACE, white, white, NULL, 1);
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "the copy drawn 1:1 above the triangle");
    del(e, 1140, 1);
}

/* Every value of a 5- and 6-bit component (B5G6R5) and 64 of an 8-bit
 * one copied into an RGBA texture: the texels must be what glReadPixels
 * reads (4.3.2's conversion of the stored value); the rule the texels
 * follow is printed (M6: the 2D engine's own conversion) */
static void s_copytex_expand(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte want[64 * 4];
    int i, k, bad, rep = 0, rnd = 0;
    for (i = 0; i < 64; i++) {           /* column i: R = i / 2 of 31, G = i of 63, B = 31 - i / 2 */
        g->Color4f((GLfloat)((i / 2) / 31.0), (GLfloat)(i / 63.0), (GLfloat)((31 - i / 2) / 31.0), 1.0f);
        g->Begin(GL_QUADS);
        gls_vtx(e, i, 0); gls_vtx(e, i + 1, 0); gls_vtx(e, i + 1, 2); gls_vtx(e, i, 2);
        g->End();
    }
    g->Color4ub(255, 255, 255, 255);
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->ReadPixels(0, 0, 64, 1, GL_RGBA, GL_UNSIGNED_BYTE, want);
    g->BindTexture(GL_TEXTURE_2D, 1150);
    tex_nearest(e, GL_TEXTURE_2D);
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 64, 1, 0);
    bad = get_rgba(e, GL_TEXTURE_2D, 0, want, 64, 1);
    for (i = 0; i < 64; i++)
        for (k = 0; k < 3; k++) {
            int bits = gls_bits_of(e, k), q, v = buf[i * 4 + k];
            if (bits >= 8) continue;
            q = (want[i * 4 + k] * ((1 << bits) - 1) + 127) / 255;
            if (v == ((q << (8 - bits)) | (q >> (2 * bits - 8)))) rep++;
            if (v == (q * 510 + (1 << bits) - 1) / (2 * ((1 << bits) - 1))) rnd++;
        }
    gls_say(e, !bad, "", "64 columns of every stored value: %d components wrong", bad);
    if (gls_bits_of(e, 0) < 8) gls_note(e, "of 192 components: %d as bit replication, %d as 4.3.2's rounding", rep, rnd);
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage2D");
    del(e, 1150, 1);
}

/* ------------------------------------------------------------ getteximage */

/* glGetTexImage of each base format in each GL 1.1 colour format, bytes
 * under alignments 1 and 4 and floats: table 6.1, then the components
 * the format names (a luminance asked of an RGB image is its R: Mesa's
 * reading, the specification packs "as ReadPixels" but from table 6.1's
 * groups) */
static void s_getteximage_formats(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { GLint internal; GLenum fmt; int base; } t[] = {
        { GL_RGBA, GL_RGBA, MB_RGBA }, { GL_RGB, GL_RGB, MB_RGB }, { GL_LUMINANCE, GL_LUMINANCE, MB_L },
        { GL_ALPHA, GL_ALPHA, MB_A }, { GL_LUMINANCE_ALPHA, GL_LUMINANCE_ALPHA, MB_LA },
        { GL_INTENSITY, GL_LUMINANCE, MB_I },
    };
    static const GLenum fmts[8] = { GL_RGBA, GL_RGB, GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA, GL_LUMINANCE,
                                    GL_LUMINANCE_ALPHA };
    static GLubyte img[5 * 3 * 4], rgba[5 * 3 * 4];
    static GLfloat fl[5 * 3 * 4];
    unsigned n, fi;
    int i, k, bad = 0, badf = 0, a;
    for (n = 0; n < sizeof t / sizeof t[0]; n++) {
        unsigned nc = t[n].fmt == GL_RGBA ? 4 : t[n].fmt == GL_RGB ? 3 : t[n].fmt == GL_LUMINANCE_ALPHA ? 2 : 1;
        GLubyte px[4];
        for (i = 0; i < 4 * 2; i++) {
            for (k = 0; k < 4; k++) px[k] = (GLubyte)((i * 29 + k * 67 + n * 11 + 5) & 255);
            /* the client bytes of format fmt, and what the texture keeps of them as RGBA */
            if (t[n].fmt == GL_ALPHA) img[i] = px[3];
            else for (k = 0; k < (int)nc; k++) img[i * nc + k] = px[k];
            if (t[n].fmt == GL_LUMINANCE) { px[1] = px[2] = px[0]; px[3] = 255; }
            if (t[n].fmt == GL_LUMINANCE_ALPHA) { px[3] = px[1]; px[1] = px[2] = px[0]; }
            if (t[n].fmt == GL_RGB) px[3] = 255;
            base_rgba(t[n].base, px, &rgba[i * 4]);
        }
        g->BindTexture(GL_TEXTURE_2D, 1200 + n);
        g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        g->TexImage2D(GL_TEXTURE_2D, 0, t[n].internal, 4, 2, 0, t[n].fmt, GL_UNSIGNED_BYTE, img);
        g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
        for (fi = 0; fi < 8; fi++)
            for (a = 1; a <= 4; a *= 4) {
                unsigned fc = fmts[fi] == GL_RGBA ? 4 : fmts[fi] == GL_RGB ? 3 : fmts[fi] == GL_LUMINANCE_ALPHA ? 2 : 1;
                int stride = (int)((4 * fc + (unsigned)a - 1) / (unsigned)a * (unsigned)a), y, x;
                memset(buf, 0xcd, 256);
                g->PixelStorei(GL_PACK_ALIGNMENT, a);
                g->GetTexImage(GL_TEXTURE_2D, 0, fmts[fi], GL_UNSIGNED_BYTE, buf);
                for (y = 0; y < 2; y++)
                    for (x = 0; x < 4; x++) {
                        const GLubyte *p = &rgba[(y * 4 + x) * 4];
                        GLubyte w[4];
                        unsigned c;
                        switch (fmts[fi]) {
                        case GL_RED: case GL_LUMINANCE: w[0] = p[0]; break;
                        case GL_GREEN: w[0] = p[1]; break;
                        case GL_BLUE: w[0] = p[2]; break;
                        case GL_ALPHA: w[0] = p[3]; break;
                        case GL_LUMINANCE_ALPHA: w[0] = p[0]; w[1] = p[3]; break;
                        default: memcpy(w, p, 4); break;
                        }
                        for (c = 0; c < fc; c++)
                            if (buf[y * stride + x * (int)fc + (int)c] != w[c]) bad++;
                    }
            }
        g->PixelStorei(GL_PACK_ALIGNMENT, 4);
        g->GetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, fl);
        for (i = 0; i < 8 * 4; i++) {
            GLfloat d = fl[i] - rgba[i] / 255.0f;
            if (d < -1e-6f || d > 1e-6f) badf++;
        }
    }
    gls_expect_error(e, GL_NO_ERROR, "glGetTexImage");
    gls_say(e, !bad, "bytes", "6 base formats x 8 formats x alignments 1, 4: %d components wrong", bad);
    gls_say(e, !badf, "floats", "6 base formats as GL_RGBA floats: %d components wrong", badf);
    /* errors */
    g->GetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_BITMAP, buf);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_BITMAP");
    g->GetTexImage(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_PROXY_TEXTURE_2D");
    g->GetTexImage(GL_TEXTURE_2D, -1, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    gls_expect_error(e, GL_INVALID_VALUE, "level -1");
    del(e, 1200, sizeof t / sizeof t[0]);
}

/* the other types of 4.3.2 (table 2.6 inverted): one RGBA texel of 0,
 * 255 and two between as unsigned and signed shorts and ints and bytes */
static void s_getteximage_types(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte px[8] = { 0, 255, 64, 191, 128, 1, 254, 32 };
    static const GLenum types[6] = { GL_UNSIGNED_BYTE, GL_BYTE, GL_UNSIGNED_SHORT, GL_SHORT, GL_UNSIGNED_INT, GL_INT };
    int ti, i, bad = 0, first = -1;
    g->BindTexture(GL_TEXTURE_2D, 1210);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    for (ti = 0; ti < 6; ti++) {
        memset(buf, 0xcd, 64);
        g->GetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, types[ti], buf);
        for (i = 0; i < 8; i++) {
            double c = px[i] / 255.0, want, got;
            switch (types[ti]) {
            case GL_UNSIGNED_BYTE: want = c * 255; got = buf[i]; break;
            case GL_BYTE: want = (c * 255 - 1) / 2; got = ((GLbyte *)buf)[i]; break;
            case GL_UNSIGNED_SHORT: want = c * 65535; got = ((GLushort *)buf)[i]; break;
            case GL_SHORT: want = (c * 65535 - 1) / 2; got = ((GLshort *)buf)[i]; break;
            case GL_UNSIGNED_INT: want = c * 4294967295.0; got = ((GLuint *)buf)[i]; break;
            default: want = (c * 4294967295.0 - 1) / 2; got = ((GLint *)buf)[i]; break;
            }
            /* within one step of the type (GL rounds; Mesa's conversions truncate some) */
            if (got < want - 1.0 - want * 1e-6 || got > want + 1.0 + want * 1e-6) {
                bad++;
                if (first < 0) first = ti;
            }
        }
    }
    gls_expect_error(e, GL_NO_ERROR, "glGetTexImage");
    gls_say(e, !bad, "", "6 types: %d components off by more than one step (first in type %d)", bad, first);
    del(e, 1210, 1);
}

/* the levels of a chain, a 1D texture and a cube map's face */
static void s_getteximage_levels(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte img[16 * 16 * 4];
    int l, i, bad = 0;
    g->BindTexture(GL_TEXTURE_2D, 1220);
    for (l = 0; l < 5; l++) {
        int n = 16 >> l;
        for (i = 0; i < n * n * 4; i++) img[i] = (GLubyte)((i * 7 + l * 50) & 255);
        g->TexImage2D(GL_TEXTURE_2D, l, GL_RGBA, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    }
    for (l = 0; l < 5; l++) {
        int n = 16 >> l;
        for (i = 0; i < n * n * 4; i++) img[i] = (GLubyte)((i * 7 + l * 50) & 255);
        bad += get_rgba(e, GL_TEXTURE_2D, l, img, n, n);
    }
    gls_say(e, !bad, "2D", "levels 0..4 of a 16 x 16 chain: %d components wrong", bad);
    g->BindTexture(GL_TEXTURE_1D, 1221);
    for (i = 0; i < 64 * 4; i++) img[i] = (GLubyte)(i * 3);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_RGBA, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    g->TexImage1D(GL_TEXTURE_1D, 1, GL_RGBA, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, img + 8);
    bad = get_rgba(e, GL_TEXTURE_1D, 0, img, 64, 1) + get_rgba(e, GL_TEXTURE_1D, 1, img + 8, 32, 1);
    gls_say(e, !bad, "1D", "levels 0 and 1 of a 64-texel texture: %d components wrong", bad);
    /* an undefined level writes nothing */
    memset(buf, 0xcd, 16);
    g->GetTexImage(GL_TEXTURE_2D, 6, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    gls_say(e, buf[0] == 0xcd && buf[15] == 0xcd, "undefined", "level 6 (not defined): nothing written (%d)", buf[0]);
    gls_expect_error(e, GL_NO_ERROR, "glGetTexImage");
    del(e, 1220, 2);
}

/* ------------------------------------------------------------ texlevel */

static GLint lvp(struct gls *e, GLenum target, int level, GLenum pname)
{
    GLint v = -7;
    e->gl.GetTexLevelParameteriv(target, level, pname, &v);
    return v;
}

/* 6.1.3, table 6.18: sizes, internal format, border and component sizes
 * of 2D and 1D levels; an undefined level; the float form; errors */
static void s_texlevel(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte img[32 * 16 * 4];
    static const struct { GLint internal; int r, gg, b, a, l, i; } f[] = {
        { GL_RGBA8, 8, 8, 8, 8, 0, 0 }, { GL_RGB8, 8, 8, 8, 0, 0, 0 }, { GL_ALPHA8, 0, 0, 0, 8, 0, 0 },
        { GL_LUMINANCE8, 0, 0, 0, 0, 8, 0 }, { GL_LUMINANCE8_ALPHA8, 0, 0, 0, 8, 8, 0 }, { GL_INTENSITY8, 0, 0, 0, 0, 0, 8 },
    };
    unsigned n;
    GLfloat fv = -1;
    memset(img, 100, sizeof img);
    g->BindTexture(GL_TEXTURE_2D, 1300);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 32, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    g->TexImage2D(GL_TEXTURE_2D, 2, GL_RGB, 8, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_say(e, lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) == 32 && lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT) == 16 &&
            lvp(e, GL_TEXTURE_2D, 2, GL_TEXTURE_WIDTH) == 8 && lvp(e, GL_TEXTURE_2D, 2, GL_TEXTURE_HEIGHT) == 4,
            "sizes", "level 0 %d x %d (32 x 16), level 2 %d x %d (8 x 4)", lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH),
            lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT), lvp(e, GL_TEXTURE_2D, 2, GL_TEXTURE_WIDTH),
            lvp(e, GL_TEXTURE_2D, 2, GL_TEXTURE_HEIGHT));
    gls_say(e, lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGB &&
            lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_BORDER) == 0, "format", "internal format 0x%x (GL_RGB), border %d",
            lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT), lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_BORDER));
    g->GetTexLevelParameterfv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &fv);
    gls_say(e, fv == 32.0f, "float", "glGetTexLevelParameterfv width %d", (int)fv);
    gls_say(e, lvp(e, GL_TEXTURE_2D, 1, GL_TEXTURE_WIDTH) == 0 && lvp(e, GL_TEXTURE_2D, 1, GL_TEXTURE_HEIGHT) == 0 &&
            lvp(e, GL_TEXTURE_2D, 1, GL_TEXTURE_RED_SIZE) == 0, "undefined", "level 1 (not defined): %d x %d, red %d",
            lvp(e, GL_TEXTURE_2D, 1, GL_TEXTURE_WIDTH), lvp(e, GL_TEXTURE_2D, 1, GL_TEXTURE_HEIGHT),
            lvp(e, GL_TEXTURE_2D, 1, GL_TEXTURE_RED_SIZE));
    gls_note(e, "level 1's internal format 0x%x (GL 1.1: 1; GL 4: GL_RGBA)", lvp(e, GL_TEXTURE_2D, 1, GL_TEXTURE_INTERNAL_FORMAT));
    for (n = 0; n < sizeof f / sizeof f[0]; n++) {
        GLint r, gg, b, a, l, i;
        g->TexImage2D(GL_TEXTURE_2D, 0, f[n].internal, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        r = lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_RED_SIZE);
        gg = lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_GREEN_SIZE);
        b = lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_BLUE_SIZE);
        a = lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_ALPHA_SIZE);
        l = lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_LUMINANCE_SIZE);
        i = lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_INTENSITY_SIZE);
        gls_say(e, r == f[n].r && gg == f[n].gg && b == f[n].b && a == f[n].a && l == f[n].l && i == f[n].i, "sizes",
                "internal 0x%x: R G B A L I %d %d %d %d %d %d", f[n].internal, r, gg, b, a, l, i);
    }
    /* 1D */
    g->BindTexture(GL_TEXTURE_1D, 1301);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_LUMINANCE_ALPHA, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_say(e, lvp(e, GL_TEXTURE_1D, 0, GL_TEXTURE_WIDTH) == 64 && lvp(e, GL_TEXTURE_1D, 0, GL_TEXTURE_HEIGHT) == 1 &&
            lvp(e, GL_TEXTURE_1D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_LUMINANCE_ALPHA, "1D",
            "64 x %d (64 x 1), internal 0x%x (GL_LUMINANCE_ALPHA)", lvp(e, GL_TEXTURE_1D, 0, GL_TEXTURE_HEIGHT),
            lvp(e, GL_TEXTURE_1D, 0, GL_TEXTURE_INTERNAL_FORMAT));
    gls_expect_error(e, GL_NO_ERROR, "glGetTexLevelParameter");
    /* errors */
    lvp(e, GL_TEXTURE_2D, -1, GL_TEXTURE_WIDTH);
    gls_expect_error(e, GL_INVALID_VALUE, "level -1");
    lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_MIN_FILTER);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_TEXTURE_MIN_FILTER");
    lvp(e, GL_TEXTURE_ENV, 0, GL_TEXTURE_WIDTH);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_TEXTURE_ENV");
    del(e, 1300, 2);
}

/* ------------------------------------------------------------ proxy */

/* 3.8.1: a proxy level is recorded when the texture could hold it, and
 * zeroed (no error) when not; it does not touch the bound textures */
static void s_proxy(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte img[16];
    GLint max = 0, big;
    memset(img, 9, sizeof img);
    g->GetIntegerv(GL_MAX_TEXTURE_SIZE, &max);
    big = max * 2;
    g->BindTexture(GL_TEXTURE_2D, 1400);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_RGB8, 64, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gls_expect_error(e, GL_NO_ERROR, "glTexImage2D(GL_PROXY_TEXTURE_2D)");
    gls_say(e, lvp(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) == 64 && lvp(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT) == 32 &&
            lvp(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGB8 &&
            lvp(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_RED_SIZE) == 8, "fits", "64 x 32 GL_RGB8: %d x %d, 0x%x, red %d",
            lvp(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH), lvp(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT),
            lvp(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT), lvp(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_RED_SIZE));
    gls_say(e, lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) == 2, "bound", "the bound texture stays 2 wide (%d)",
            lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH));
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, big, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gls_expect_error(e, GL_NO_ERROR, "a proxy twice GL_MAX_TEXTURE_SIZE wide");
    gls_say(e, lvp(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) == 0 && lvp(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT) == 0,
            "too large", "%d x 1: zeroed (%d x %d)", big, lvp(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH),
            lvp(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT));
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 3, GL_RGBA, max, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gls_say(e, lvp(e, GL_PROXY_TEXTURE_2D, 3, GL_TEXTURE_WIDTH) == 0, "level", "level 3 of GL_MAX_TEXTURE_SIZE: zeroed (%d)",
            lvp(e, GL_PROXY_TEXTURE_2D, 3, GL_TEXTURE_WIDTH));
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 3, GL_RGBA, max >> 3, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gls_say(e, lvp(e, GL_PROXY_TEXTURE_2D, 3, GL_TEXTURE_WIDTH) == (max >> 3), "level",
            "level 3 of GL_MAX_TEXTURE_SIZE / 8: %d (%d)", lvp(e, GL_PROXY_TEXTURE_2D, 3, GL_TEXTURE_WIDTH), max >> 3);
    /* 1D */
    g->TexImage1D(GL_PROXY_TEXTURE_1D, 0, GL_ALPHA, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gls_say(e, lvp(e, GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_WIDTH) == 128 && lvp(e, GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_ALPHA_SIZE) == 8 &&
            lvp(e, GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_RED_SIZE) == 0, "1D", "128 GL_ALPHA: %d, alpha %d, red %d",
            lvp(e, GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_WIDTH), lvp(e, GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_ALPHA_SIZE),
            lvp(e, GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_RED_SIZE));
    g->TexImage1D(GL_PROXY_TEXTURE_1D, 0, GL_ALPHA, big, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gls_say(e, lvp(e, GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_WIDTH) == 0, "1D too large", "zeroed (%d)",
            lvp(e, GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_WIDTH));
    gls_expect_error(e, GL_NO_ERROR, "proxies");
    /* the errors are a texture image's */
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, 4, 4, 2, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gls_expect_error(e, GL_INVALID_VALUE, "border 2");
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_DOUBLE, NULL);
    gls_expect_error(e, GL_INVALID_ENUM, "type GL_DOUBLE");
    g->TexImage1D(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gls_expect_error(e, GL_INVALID_ENUM, "glTexImage1D(GL_PROXY_TEXTURE_2D)");
    g->TexSubImage2D(GL_PROXY_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_expect_error(e, GL_INVALID_ENUM, "glTexSubImage2D(GL_PROXY_TEXTURE_2D)");
    del(e, 1400, 1);
}

/* ------------------------------------------------------------ texborder (E4) */

/* A texture with a border: 18 x 18 given, the 16 x 16 interior drawn 1:1
 * by GL_NEAREST (the border texels lie outside [0, 1] and are dropped,
 * E4: no picture here reaches them); its sizes count the border; a
 * sub-image over the border keeps its interior part; a copy with a
 * border takes the interior from (x + 1, y + 1); a 1D one */
static void s_texborder(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte img[18 * 18 * 4], want[16 * 16 * 4];
    int i, j, k, bad;
    for (j = 0; j < 18; j++)
        for (i = 0; i < 18; i++)
            for (k = 0; k < 4; k++)
                img[(j * 18 + i) * 4 + k] = (GLubyte)(k == 3 ? 255 : (i == 0 || j == 0 || i == 17 || j == 17) ? 7
                                                        : (i * 23 + j * 9 + k * 50) & 255);
    gls_clear_to(e, 0, 0, 0, 255);
    g->BindTexture(GL_TEXTURE_2D, 1500);
    tex_nearest(e, GL_TEXTURE_2D);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 18, 18, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_expect_error(e, GL_NO_ERROR, "glTexImage2D with a border");
    gls_say(e, lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) == 18 && lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT) == 18 &&
            lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_BORDER) == 1, "sizes", "%d x %d, border %d (18 x 18, 1)",
            lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH), lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT),
            lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_BORDER));
    /* a sub-image from (-1, 3), 4 x 2: its first column is border */
    for (i = 0; i < 8; i++) {
        unsigned char *p = &img[18 * 18 * 4 - 64 + i * 4];
        p[0] = (unsigned char)(200 + i); p[1] = 10; p[2] = (unsigned char)(i * 30); p[3] = 255;
    }
    g->TexSubImage2D(GL_TEXTURE_2D, 0, -1, 3, 4, 2, GL_RGBA, GL_UNSIGNED_BYTE, &img[18 * 18 * 4 - 64]);
    gls_expect_error(e, GL_NO_ERROR, "glTexSubImage2D over the border");
    gls_mt_init(&mtx, 16, 16, MB_RGBA);
    mtx.minf = mtx.magf = GL_NEAREST;
    for (j = 0; j < 16; j++)
        for (i = 0; i < 16; i++)
            for (k = 0; k < 4; k++) mtx.tx[0][(j * 16 + i) * 4 + k] = img[((j + 1) * 18 + i + 1) * 4 + k];
    for (j = 0; j < 2; j++)
        for (i = 0; i < 3; i++) memcpy(&mtx.tx[0][((3 + j) * 16 + i) * 4], &img[18 * 18 * 4 - 64 + (j * 4 + i + 1) * 4], 4);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    quad11(e, 4, 4, 16, 16);
    gls_m_tquad(e, &mtx, 4, 4, 20, 20, 0, 0, 1, 1, -1, GL_REPLACE, white, white, NULL, 1);
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "the interior of an 18 x 18 image with a border, a sub-image over the border");
    /* glCopyTexImage2D with a border: the interior from (x + 1, y + 1) */
    pattern(e);
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 10, 6, 10, 10, 1);
    for (j = 0; j < 8; j++)
        for (i = 0; i < 8; i++) memcpy(&want[(j * 8 + i) * 4], spx(e, 11 + i, 7 + j), 4);
    bad = get_rgba(e, GL_TEXTURE_2D, 0, want, 8, 8);
    gls_say(e, !bad && lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) == 10, "copy",
            "glCopyTexImage2D 10 x 10 with a border: width %d, the interior %d components wrong",
            lvp(e, GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH), bad);
    /* 1D with a border: 34 texels, the interior 32 */
    g->BindTexture(GL_TEXTURE_1D, 1501);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_RGBA, 34, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    bad = get_rgba(e, GL_TEXTURE_1D, 0, img + 4, 32, 1);
    gls_say(e, !bad && lvp(e, GL_TEXTURE_1D, 0, GL_TEXTURE_WIDTH) == 34 && lvp(e, GL_TEXTURE_1D, 0, GL_TEXTURE_HEIGHT) == 1,
            "1D", "34 texels with a border: %d wide, %d high, the interior %d components wrong",
            lvp(e, GL_TEXTURE_1D, 0, GL_TEXTURE_WIDTH), lvp(e, GL_TEXTURE_1D, 0, GL_TEXTURE_HEIGHT), bad);
    del(e, 1500, 2);
}

/* ------------------------------------------------------------ texindex */

/* GL_COLOR_INDEX images (3.6.3): the indices shifted and offset, then
 * through the I_TO_R/G/B/A maps; bytes and GL_BITMAP (MSB first) */
static void s_texindex(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat mr[8] = { 0, 1, 0.5f, 0.25f, 1, 0, 0.75f, 0.125f }, mg[8] = { 1, 0, 0.25f, 0.5f, 0, 1, 0.5f, 0.875f },
                         mb[8] = { 0.5f, 0.5f, 1, 0, 0.25f, 0.75f, 0, 1 }, ma[8] = { 1, 1, 1, 1, 1, 1, 1, 1 }, z[1] = { 0 };
    static const GLubyte idx[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 7, 6, 5, 4, 3, 2, 1, 0 };
    static const GLubyte bits[4] = { 0xa5, 0x5a, 0xf0, 0x0f };   /* four rows of 8 */
    int i, j, k;
    gls_clear_to(e, 0, 0, 0, 255);
    g->PixelMapfv(GL_PIXEL_MAP_I_TO_R, 8, mr);
    g->PixelMapfv(GL_PIXEL_MAP_I_TO_G, 8, mg);
    g->PixelMapfv(GL_PIXEL_MAP_I_TO_B, 8, mb);
    g->PixelMapfv(GL_PIXEL_MAP_I_TO_A, 8, ma);
    if (g->GetError() != GL_NO_ERROR) {
        gls_note(e, "glPixelMapfv not implemented: GL_COLOR_INDEX images not judged");
        return;
    }
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    /* bytes, 4 x 4, index offset 1 (the map wraps at its size) */
    g->PixelTransferi(GL_INDEX_OFFSET, 1);
    g->BindTexture(GL_TEXTURE_2D, 1600);
    tex_nearest(e, GL_TEXTURE_2D);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 4, 4, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, idx);
    g->PixelTransferi(GL_INDEX_OFFSET, 0);
    gls_mt_init(&mtx, 4, 4, MB_RGB);
    mtx.minf = mtx.magf = GL_NEAREST;
    for (i = 0; i < 16; i++) {
        int m = (idx[i] + 1) & 7;
        mtx.tx[0][i * 4] = (unsigned char)(mr[m] * 255 + 0.5);
        mtx.tx[0][i * 4 + 1] = (unsigned char)(mg[m] * 255 + 0.5);
        mtx.tx[0][i * 4 + 2] = (unsigned char)(mb[m] * 255 + 0.5);
        mtx.tx[0][i * 4 + 3] = 255;
    }
    gls_tquad(e, 2, 2, 18, 18, 0, 0, 1, 1);
    gls_m_tquad(e, &mtx, 2, 2, 18, 18, 0, 0, 1, 1, -1, GL_REPLACE, white, white, NULL, 1);
    /* GL_BITMAP, 8 x 4, index shift 2: a set bit is index 4 */
    g->PixelTransferi(GL_INDEX_SHIFT, 2);
    g->BindTexture(GL_TEXTURE_2D, 1601);
    tex_nearest(e, GL_TEXTURE_2D);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 8, 4, 0, GL_COLOR_INDEX, GL_BITMAP, bits);
    g->PixelTransferi(GL_INDEX_SHIFT, 0);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_mt_init(&mtx, 8, 4, MB_RGB);
    mtx.minf = mtx.magf = GL_NEAREST;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 8; i++) {
            int m = (bits[j] >> (7 - i)) & 1 ? 4 : 0;
            unsigned char *p = &mtx.tx[0][(j * 8 + i) * 4];
            p[0] = (unsigned char)(mr[m] * 255 + 0.5);
            p[1] = (unsigned char)(mg[m] * 255 + 0.5);
            p[2] = (unsigned char)(mb[m] * 255 + 0.5);
            p[3] = 255;
        }
    gls_tquad(e, 24, 2, 56, 18, 0, 0, 1, 1);
    gls_m_tquad(e, &mtx, 24, 2, 56, 18, 0, 0, 1, 1, -1, GL_REPLACE, white, white, NULL, 1);
    g->Disable(GL_TEXTURE_2D);
    for (k = 0; k < 4; k++) g->PixelMapfv(GL_PIXEL_MAP_I_TO_R + (GLenum)k, 1, z);
    gls_expect_error(e, GL_NO_ERROR, "glTexImage2D of GL_COLOR_INDEX");
    gls_check(e, "4 x 4 index bytes (offset 1) and 8 x 4 index bits (shift 2) through the I_TO_x maps");
    del(e, 1600, 2);
}

/* ------------------------------------------------------------ deftex */

static GLubyte cin_img[256 * 256 * 4];

/* a 256 x 256 RGBA image: texels [0, 16) x [0, 12) colour `in`, the rest `out` */
static void cin_frame(const GLubyte *in, const GLubyte *out)
{
    int x, y, k;
    for (y = 0; y < 256; y++)
        for (x = 0; x < 256; x++)
            for (k = 0; k < 4; k++) cin_img[(y * 256 + x) * 4 + k] = x < 16 && y < 12 ? in[k] : out[k];
}

/* Quake 2's cinematic (ref_gl Draw_StretchRaw, docs/software.md "Quake
 * 2"): on the default object of GL_TEXTURE_2D, its minification filter a
 * mipmap filter as GL_SetDefaultState leaves it, each frame a new
 * 256 x 256 image of internal format 3, then the filters GL_LINEAR, then
 * a quad under GL_REPLACE with the alpha test GL_GREATER 0.666 and flat
 * shading. The quad magnifies the image's corner [0, 16) x [0, 12) 4:1
 * over the drawable; the pixels one texel's reach from its edges (the
 * linear filter reads the neighbours there) are not judged. Step 0 draws
 * before the filters change: level 0 alone under a mipmap filter is
 * incomplete, the unit off (3.8.10), the quad the current colour. Steps
 * 1 to 3 are the game's frames, step 4 a glTexSubImage2D of the corner,
 * step 5 an image of format 4 (the same layout, another storage) */
static void s_deftex_cinematic(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte cols[6][4] = { { 255, 0, 128, 255 }, { 255, 0, 128, 255 }, { 0, 255, 32, 255 },
                                        { 64, 96, 255, 255 }, { 128, 255, 0, 255 }, { 96, 32, 255, 255 } };
    static const GLubyte out[4] = { 32, 32, 32, 255 };
    static const char *const whats[6] = {
        "an image of format 3 on object 0 under GL_LINEAR_MIPMAP_NEAREST: incomplete, the colour",
        "frame 1: the filters GL_LINEAR", "frame 2: a new image", "frame 3: a new image",
        "glTexSubImage2D of the corner", "an image of format 4" };
    int f;
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLfloat)GL_LINEAR_MIPMAP_NEAREST);
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLfloat)GL_LINEAR);
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLfloat)GL_REPEAT);
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLfloat)GL_REPEAT);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    g->Enable(GL_ALPHA_TEST);
    g->AlphaFunc(GL_GREATER, 0.666f);
    g->ShadeModel(GL_FLAT);
    g->Color4f(1.0f, 1.0f, 1.0f, 1.0f);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    for (f = 0; f < 6; f++) {
        double c[4];
        int k, x, y;
        gls_clear_to(e, 0, 0, 0, 0);
        cin_frame(cols[f], out);
        if (f == 4) {
            g->PixelStorei(GL_UNPACK_ROW_LENGTH, 256);
            g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 16, 12, GL_RGBA, GL_UNSIGNED_BYTE, cin_img);
            g->PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        } else
            g->TexImage2D(GL_TEXTURE_2D, 0, f == 5 ? 4 : 3, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, cin_img);
        if (f) {
            g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLfloat)GL_LINEAR);
            g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLfloat)GL_LINEAR);
        }
        gls_tquad(e, 0, 0, e->w, e->h, 0, 0, 16.0 / 256, 12.0 / 256);
        for (k = 0; k < 4; k++) c[k] = f ? cols[f][k] / 255.0 : 1.0;
        for (y = 0; y < e->h; y++)
            for (x = 0; x < e->w; x++)
                if (x < 3 || y < 3 || x >= e->w - 3 || y >= e->h - 3) gls_m_dc(e, x, y);
        gls_m_rect(e, 3, 3, e->w - 3, e->h - 3, c);
        gls_expect_error(e, GL_NO_ERROR, "the step's calls");
        gls_check(e, whats[f]);
    }
    /* object 0 back to GL's initial state: no image, the initial filters */
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_LINEAR);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    g->Disable(GL_TEXTURE_2D);
    g->Disable(GL_ALPHA_TEST);
    g->ShadeModel(GL_SMOOTH);
}

const struct gls_scene gls_scenes_teximage[] = {
    { "tex1d", "basic", s_tex1d_basic },
    { "tex1d", "mipmap", s_tex1d_mipmap },
    { "tex1d", "enable", s_tex1d_enable },
    { "tex1d", "subimage", s_tex1d_subimage },
    { "tex1d", "errors", s_tex1d_errors },
    { "copytex", "image", s_copytex_image },
    { "copytex", "sub", s_copytex_sub },
    { "copytex", "formats", s_copytex_formats },
    { "copytex", "paths", s_copytex_paths },
    { "copytex", "fsaa", s_copytex_fsaa },
    { "copytex", "expand", s_copytex_expand },
    { "getteximage", "formats", s_getteximage_formats },
    { "getteximage", "types", s_getteximage_types },
    { "getteximage", "levels", s_getteximage_levels },
    { "texlevel", "params", s_texlevel },
    { "proxy", "levels", s_proxy },
    { "texborder", "e4", s_texborder },
    { "texindex", "maps", s_texindex },
    { "deftex", "cinematic", s_deftex_cinematic },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_teximage(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    if (e->ext.ActiveTextureARB) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        g->Disable(GL_TEXTURE_1D);
        g->BindTexture(GL_TEXTURE_1D, 0);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    }
    g->Disable(GL_TEXTURE_1D);
    g->BindTexture(GL_TEXTURE_1D, 0);
}
