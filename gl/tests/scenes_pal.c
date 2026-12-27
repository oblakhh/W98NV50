/* SPDX-License-Identifier: MIT */
/*
 * scenes_pal.c - the scenes of 8-bit paletted textures
 * (docs/history/plans/paletted.md S7, S8 and the points G1-G12 of its results):
 * `paltex` (GL_EXT_paletted_texture) and `shpal`
 * (GL_EXT_shared_texture_palette). Written against the GL API and judged
 * against the specifications (scenes_int.h). A scene runs while its row
 * is given: its entries bound (gls_bind_ext's optional names) and, for
 * the shared table, its enable taken; refused while the name is in
 * GL_EXTENSIONS: a FAIL; refused otherwise: "not offered" and no check.
 *
 * The model: an index texture samples as the RGBA texture whose texel is
 * the table's entry at index & (width - 1) (G3), made a texel of the
 * table's base format by table 3.15, under the environment of the table's
 * base (G6). scenes.c's texture model does the sampling.
 *
 * - paltex/basic: a 16 x 16 image of random indices, a 256-entry RGBA
 *   table, GL_REPLACE, GL_NEAREST.
 * - paltex/bases: tables of the six base formats under GL_REPLACE and
 *   GL_MODULATE.
 * - paltex/change: a new table and a part of one (glColorSubTableEXT)
 *   between draws of one texture, a second texture whose table stays, a
 *   table of another base for the same texture.
 * - paltex/subimage: glTexSubImage2D of indices, with the chain current
 *   and with it stale after a table change.
 * - paltex/mip: the application's own levels of indices under
 *   GL_NEAREST_MIPMAP_NEAREST at levels of detail 0, 1 and 2.
 * - paltex/filter: GL_LINEAR across a magnified image.
 * - paltex/widths: tables of 1, 2, 16 and 128 entries read by indices up
 *   to 255 (index & (width - 1)).
 * - paltex/formats: GL_COLOR_INDEX1..16_EXT, the six integer types, the
 *   index shift and offset and the I_TO_I map under GL_MAP_COLOR (G5).
 * - paltex/1d, paltex/3d, paltex/cube: the other targets (G1), each a
 *   table of its own; the cube map's faces each one index.
 * - paltex/get: glGetColorTableEXT in several formats, the parameters,
 *   glGetTexImage of indices and through the table (G7, G8),
 *   GL_TEXTURE_INDEX_SIZE_EXT.
 * - paltex/errors: what the specifications refuse (G2, G4, G11), proxies.
 * - paltex/lists: the tables compiled with their data, a proxy's table
 *   executed at once, the queries at once (G9).
 * - shpal/basic: the shared table over a texture's own one while the
 *   enable is on, the texture's again after it.
 * - shpal/many: textures without tables of their own, all changed by one
 *   change of the shared table.
 * - shpal/state: the enable in GL_TEXTURE_BIT and GL_ENABLE_BIT, in a
 *   list, the tables in no attribute group (G10).
 * - shpal/quake: Quake II's way: one shared GL_RGB table of 256 entries,
 *   GL_COLOR_INDEX8_EXT images with their own levels, GL_MODULATE.
 *
 * No C runtime (gltest links none): the loops are the scene's own.
 */
#include "scenes_int.h"
#include <string.h>                     /* memcpy, memset: hal32/crt.c in gltest */

#define TEXN 3600                       /* the scenes' texture names: TEXN .. TEXN + 15 */

static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

static const double white4[4] = { 1, 1, 1, 1 };
static const double zero4[4] = { 0, 0, 0, 0 };

/* ------------------------------------------------------------ the rows */

/* the entries bound and an index format taken (a proxy's image: a GL
 * whose lookup gives a stub for every name, as Mesa's, refuses it) */
static int pal_given(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLenum r;
    err(e);
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 4, 4, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, NULL);
    r = err(e);
    if (r == GL_NO_ERROR && g->ColorTableEXT && g->ColorSubTableEXT && g->GetColorTableEXT &&
        g->GetColorTableParameterivEXT && g->GetColorTableParameterfvEXT)
        return 1;
    if (gls_has_ext(e, "GL_EXT_paletted_texture")) {
        gls_say(e, 0, "glColorTableEXT, GL_COLOR_INDEX8_EXT", "not given (%x) while GL_EXT_paletted_texture is reported",
                r);
        return 0;
    }
    gls_note(e, "not offered: GL_EXT_paletted_texture");
    return 0;
}

static int shpal_given(struct gls *e)
{
    GLenum r;
    if (!pal_given(e)) return 0;
    err(e);
    e->gl.Enable(GL_SHARED_TEXTURE_PALETTE_EXT);
    r = err(e);
    e->gl.Disable(GL_SHARED_TEXTURE_PALETTE_EXT);
    err(e);
    if (r == GL_NO_ERROR) return 1;
    if (gls_has_ext(e, "GL_EXT_shared_texture_palette")) {
        gls_say(e, 0, "glEnable GL_SHARED_TEXTURE_PALETTE_EXT", "refused while GL_EXT_shared_texture_palette is reported");
        return 0;
    }
    gls_note(e, "not offered: GL_EXT_shared_texture_palette");
    return 0;
}

/* ------------------------------------------------------------ the data */

static u32 seed;

static GLubyte rnd(void)
{
    seed = seed * 1103515245u + 12345u;
    return (GLubyte)(seed >> 16);
}

static GLubyte tab[256 * 4], tab2[256 * 4];     /* tables as R, G, B, A entries */
static GLubyte ix[64 * 64];                     /* indices */

static void fill(GLubyte *p, int n, u32 s)
{
    int i;
    seed = s;
    for (i = 0; i < n; i++) p[i] = rnd();
}

static const GLenum base_fmt[7] = { 0, GL_ALPHA, GL_LUMINANCE, GL_LUMINANCE_ALPHA, GL_INTENSITY, GL_RGB, GL_RGBA };

/* entry t of a table of base `base` as the model's texel: the components
 * the base has (L and I in [0], A in [3]; the others as table 3.15) */
static void texel_of(const GLubyte *t, int base, unsigned char *o)
{
    switch (base) {
    case MB_A: o[0] = o[1] = o[2] = 0; o[3] = t[3]; break;
    case MB_L: o[0] = o[1] = o[2] = t[0]; o[3] = 255; break;
    case MB_LA: o[0] = o[1] = o[2] = t[0]; o[3] = t[3]; break;
    case MB_I: o[0] = o[1] = o[2] = o[3] = t[0]; break;
    case MB_RGB: o[0] = t[0]; o[1] = t[1]; o[2] = t[2]; o[3] = 255; break;
    default: o[0] = t[0]; o[1] = t[1]; o[2] = t[2]; o[3] = t[3]; break;
    }
}

/* level l of model m: the w x h indices p through a table of `width`
 * entries and base `base` */
static void model_level(struct mt *m, int l, const GLubyte *p, int w, int h, const GLubyte *table, int width, int base)
{
    int i;
    for (i = 0; i < w * h; i++) texel_of(table + (p[i] & (width - 1)) * 4, base, &m->tx[l][i * 4]);
    m->base = base;
}

static void model(struct mt *m, const GLubyte *p, int w, int h, const GLubyte *table, int width, int base)
{
    gls_mt_init(m, w, h, base);
    m->minf = m->magf = GL_NEAREST;
    model_level(m, 0, p, w, h, table, width, base);
}

/* the table of target from `width` R, G, B, A entries, as base's format */
static void table(struct gls *e, GLenum target, int base, int width, const GLubyte *t)
{
    e->gl.ColorTableEXT(target, base_fmt[base], width, GL_RGBA, GL_UNSIGNED_BYTE, t);
}

/* level l of the 2D texture bound: w x h unsigned byte indices */
static void put(struct gls *e, int l, GLint internal, int w, int h, const GLubyte *p)
{
    e->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    e->gl.TexImage2D(GL_TEXTURE_2D, l, internal, w, h, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, p);
    e->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

static void params(struct gls *e, GLenum target, const struct mt *m)
{
    e->gl.TexParameteri(target, GL_TEXTURE_MIN_FILTER, (GLint)m->minf);
    e->gl.TexParameteri(target, GL_TEXTURE_MAG_FILTER, (GLint)m->magf);
    e->gl.TexParameteri(target, GL_TEXTURE_WRAP_S, (GLint)m->ws);
    e->gl.TexParameteri(target, GL_TEXTURE_WRAP_T, (GLint)m->wt);
}

/* a quad of the texture bound at (x, y), size sx x sy pixels, coordinates
 * 0 to 1, colour f, and its model at level of detail lambda */
static void quad(struct gls *e, const struct mt *m, int x, int y, int sx, int sy, double lambda, GLenum mode,
                 const double *f, int how)
{
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)mode);
    e->gl.Color4f((GLfloat)f[0], (GLfloat)f[1], (GLfloat)f[2], (GLfloat)f[3]);
    gls_tquad(e, x, y, x + sx, y + sy, 0, 0, 1, 1);
    gls_m_tquad(e, m, x, y, x + sx, y + sy, 0, 0, 1, 1, lambda, mode, f, zero4, NULL, how);
}

static void del(struct gls *e, int n)
{
    GLuint t[16];
    int i;
    for (i = 0; i < n; i++) t[i] = (GLuint)(TEXN + i);
    e->gl.DeleteTextures(n, t);
}

static struct mt tm;

/* ------------------------------------------------------------ paltex */

static void s_basic(struct gls *e)
{
    if (!pal_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 1);
    fill(ix, 16 * 16, 2);
    e->gl.BindTexture(GL_TEXTURE_2D, TEXN);
    table(e, GL_TEXTURE_2D, MB_RGBA, 256, tab);
    put(e, 0, GL_COLOR_INDEX8_EXT, 16, 16, ix);
    model(&tm, ix, 16, 16, tab, 256, MB_RGBA);
    params(e, GL_TEXTURE_2D, &tm);
    e->gl.Enable(GL_TEXTURE_2D);
    gls_expect_error(e, GL_NO_ERROR, "the table and the image");
    quad(e, &tm, 4, 4, 16, 16, 0, GL_REPLACE, white4, 1);
    /* the same texture a second time: nothing converted anew */
    quad(e, &tm, 28, 4, 16, 16, 0, GL_REPLACE, white4, 1);
    gls_check(e, "16 x 16 indices through a 256-entry RGBA table");
    e->gl.Disable(GL_TEXTURE_2D);
    del(e, 1);
}

static void s_bases(struct gls *e)
{
    static const double frag[4] = { 128 / 255.0, 1.0, 64 / 255.0, 1.0 };
    int b;
    if (!pal_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 3);
    fill(ix, 8 * 8, 4);
    e->gl.Enable(GL_TEXTURE_2D);
    for (b = MB_A; b <= MB_RGBA; b++) {
        e->gl.BindTexture(GL_TEXTURE_2D, (GLuint)(TEXN + b));
        table(e, GL_TEXTURE_2D, b, 256, tab);
        put(e, 0, GL_COLOR_INDEX8_EXT, 8, 8, ix);
        model(&tm, ix, 8, 8, tab, 256, b);
        params(e, GL_TEXTURE_2D, &tm);
        if (b != MB_A) quad(e, &tm, 2 + 10 * (b - 1), 4, 8, 8, 0, GL_REPLACE, white4, 1);
        quad(e, &tm, 2 + 10 * (b - 1), 20, 8, 8, 0, GL_MODULATE, frag, 2);
    }
    gls_expect_error(e, GL_NO_ERROR, "the six tables");
    gls_check(e, "tables of the six base formats, GL_REPLACE and GL_MODULATE");
    e->gl.Disable(GL_TEXTURE_2D);
    del(e, 7);
}

static void s_change(struct gls *e)
{
    int i;
    if (!pal_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 5);
    fill(tab2, 256 * 4, 6);
    fill(ix, 16 * 16, 7);
    e->gl.Enable(GL_TEXTURE_2D);
    /* texture B: its own table, drawn after A's changes */
    e->gl.BindTexture(GL_TEXTURE_2D, TEXN + 1);
    table(e, GL_TEXTURE_2D, MB_RGB, 256, tab2);
    put(e, 0, GL_COLOR_INDEX8_EXT, 16, 16, ix);
    params(e, GL_TEXTURE_2D, &tm);
    /* texture A */
    e->gl.BindTexture(GL_TEXTURE_2D, TEXN);
    table(e, GL_TEXTURE_2D, MB_RGBA, 256, tab);
    put(e, 0, GL_COLOR_INDEX8_EXT, 16, 16, ix);
    model(&tm, ix, 16, 16, tab, 256, MB_RGBA);
    params(e, GL_TEXTURE_2D, &tm);
    quad(e, &tm, 2, 2, 16, 16, 0, GL_REPLACE, white4, 1);
    /* a new table */
    table(e, GL_TEXTURE_2D, MB_RGBA, 256, tab2);
    model(&tm, ix, 16, 16, tab2, 256, MB_RGBA);
    quad(e, &tm, 22, 2, 16, 16, 0, GL_REPLACE, white4, 1);
    /* entries 16 .. 47 anew */
    e->gl.ColorSubTableEXT(GL_TEXTURE_2D, 16, 32, GL_RGBA, GL_UNSIGNED_BYTE, tab + 16 * 4);
    for (i = 16 * 4; i < 48 * 4; i++) tab2[i] = tab[i];
    model(&tm, ix, 16, 16, tab2, 256, MB_RGBA);
    quad(e, &tm, 42, 2, 16, 16, 0, GL_REPLACE, white4, 1);
    /* B's table stays */
    fill(tab2, 256 * 4, 6);
    e->gl.BindTexture(GL_TEXTURE_2D, TEXN + 1);
    model(&tm, ix, 16, 16, tab2, 256, MB_RGB);
    quad(e, &tm, 2, 22, 16, 16, 0, GL_REPLACE, white4, 1);
    /* A's table of another base: luminance (G6) */
    e->gl.BindTexture(GL_TEXTURE_2D, TEXN);
    table(e, GL_TEXTURE_2D, MB_L, 64, tab);
    model(&tm, ix, 16, 16, tab, 64, MB_L);
    quad(e, &tm, 22, 22, 16, 16, 0, GL_REPLACE, white4, 1);
    gls_expect_error(e, GL_NO_ERROR, "the tables");
    gls_check(e, "a table changed between draws, a part of one, another base");
    e->gl.Disable(GL_TEXTURE_2D);
    del(e, 2);
}

static void s_subimage(struct gls *e)
{
    static GLubyte sub[7 * 6];
    int i, j;
    if (!pal_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 8);
    fill(tab2, 256 * 4, 9);
    fill(ix, 16 * 16, 10);
    fill(sub, 7 * 6, 11);
    e->gl.Enable(GL_TEXTURE_2D);
    e->gl.BindTexture(GL_TEXTURE_2D, TEXN);
    table(e, GL_TEXTURE_2D, MB_RGBA, 256, tab);
    put(e, 0, GL_COLOR_INDEX8_EXT, 16, 16, ix);
    model(&tm, ix, 16, 16, tab, 256, MB_RGBA);
    params(e, GL_TEXTURE_2D, &tm);
    quad(e, &tm, 2, 2, 16, 16, 0, GL_REPLACE, white4, 1);
    /* a rectangle at (3, 5) while the chain is current */
    e->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    e->gl.TexSubImage2D(GL_TEXTURE_2D, 0, 3, 5, 7, 6, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, sub);
    for (j = 0; j < 6; j++)
        for (i = 0; i < 7; i++) ix[(5 + j) * 16 + 3 + i] = sub[j * 7 + i];
    model(&tm, ix, 16, 16, tab, 256, MB_RGBA);
    quad(e, &tm, 22, 2, 16, 16, 0, GL_REPLACE, white4, 1);
    /* a new table, then a rectangle at (9, 0) before the next draw */
    table(e, GL_TEXTURE_2D, MB_RGBA, 256, tab2);
    e->gl.TexSubImage2D(GL_TEXTURE_2D, 0, 9, 0, 7, 6, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, sub);
    e->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    for (j = 0; j < 6; j++)
        for (i = 0; i < 7; i++) ix[j * 16 + 9 + i] = sub[j * 7 + i];
    model(&tm, ix, 16, 16, tab2, 256, MB_RGBA);
    quad(e, &tm, 42, 2, 16, 16, 0, GL_REPLACE, white4, 1);
    gls_expect_error(e, GL_NO_ERROR, "the sub-images");
    gls_check(e, "glTexSubImage2D of indices, the chain current and stale");
    e->gl.Disable(GL_TEXTURE_2D);
    del(e, 1);
}

static void s_mip(struct gls *e)
{
    static GLubyte lv[5][16 * 16];
    int l;
    if (!pal_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 12);
    e->gl.Enable(GL_TEXTURE_2D);
    e->gl.BindTexture(GL_TEXTURE_2D, TEXN);
    table(e, GL_TEXTURE_2D, MB_RGB, 256, tab);
    gls_mt_init(&tm, 16, 16, MB_RGB);
    tm.minf = GL_NEAREST_MIPMAP_NEAREST;
    tm.magf = GL_NEAREST;
    tm.nlvl = 5;
    for (l = 0; l < 5; l++) {
        fill(lv[l], (16 >> l) * (16 >> l), 13 + (u32)l);
        put(e, l, GL_COLOR_INDEX8_EXT, 16 >> l, 16 >> l, lv[l]);
        model_level(&tm, l, lv[l], 16 >> l, 16 >> l, tab, 256, MB_RGB);
    }
    params(e, GL_TEXTURE_2D, &tm);
    quad(e, &tm, 2, 2, 16, 16, 0, GL_REPLACE, white4, 1);
    quad(e, &tm, 22, 2, 8, 8, 1, GL_REPLACE, white4, 1);
    quad(e, &tm, 34, 2, 4, 4, 2, GL_REPLACE, white4, 1);
    /* a new table reaches every level */
    fill(tab, 256 * 4, 20);
    table(e, GL_TEXTURE_2D, MB_RGB, 256, tab);
    for (l = 0; l < 5; l++) model_level(&tm, l, lv[l], 16 >> l, 16 >> l, tab, 256, MB_RGB);
    quad(e, &tm, 2, 22, 16, 16, 0, GL_REPLACE, white4, 1);
    quad(e, &tm, 22, 22, 8, 8, 1, GL_REPLACE, white4, 1);
    quad(e, &tm, 34, 22, 4, 4, 2, GL_REPLACE, white4, 1);
    gls_expect_error(e, GL_NO_ERROR, "the levels");
    gls_check(e, "own levels of indices, GL_NEAREST_MIPMAP_NEAREST at lambda 0, 1, 2");
    e->gl.Disable(GL_TEXTURE_2D);
    del(e, 1);
}

static void s_filter(struct gls *e)
{
    if (!pal_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 21);
    fill(ix, 8 * 8, 22);
    e->gl.Enable(GL_TEXTURE_2D);
    e->gl.BindTexture(GL_TEXTURE_2D, TEXN);
    table(e, GL_TEXTURE_2D, MB_RGBA, 256, tab);
    put(e, 0, GL_COLOR_INDEX8_EXT, 8, 8, ix);
    model(&tm, ix, 8, 8, tab, 256, MB_RGBA);
    tm.minf = tm.magf = GL_LINEAR;
    params(e, GL_TEXTURE_2D, &tm);
    quad(e, &tm, 4, 4, 32, 32, 0, GL_REPLACE, white4, 2);
    gls_expect_error(e, GL_NO_ERROR, "the image");
    gls_check(e, "GL_LINEAR across an image magnified four times");
    e->gl.Disable(GL_TEXTURE_2D);
    del(e, 1);
}

static void s_widths(struct gls *e)
{
    static const int widths[5] = { 1, 2, 16, 128, 256 };
    int k, i;
    if (!pal_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 23);
    for (i = 0; i < 64; i++) ix[i] = (GLubyte)(i * 4 + 3);      /* 3 .. 255 */
    e->gl.Enable(GL_TEXTURE_2D);
    for (k = 0; k < 5; k++) {
        e->gl.BindTexture(GL_TEXTURE_2D, (GLuint)(TEXN + k));
        table(e, GL_TEXTURE_2D, MB_RGBA, widths[k], tab);
        put(e, 0, GL_COLOR_INDEX8_EXT, 8, 8, ix);
        model(&tm, ix, 8, 8, tab, widths[k], MB_RGBA);
        params(e, GL_TEXTURE_2D, &tm);
        quad(e, &tm, 2 + 12 * k, 4, 8, 8, 0, GL_REPLACE, white4, 1);
    }
    gls_expect_error(e, GL_NO_ERROR, "the tables");
    gls_check(e, "tables of 1 to 256 entries read by indices up to 255");
    e->gl.Disable(GL_TEXTURE_2D);
    del(e, 5);
}

static void s_formats(struct gls *e)
{
    static const GLint fmts[6] = { GL_COLOR_INDEX1_EXT, GL_COLOR_INDEX2_EXT, GL_COLOR_INDEX4_EXT, GL_COLOR_INDEX8_EXT,
                                   GL_COLOR_INDEX12_EXT, GL_COLOR_INDEX16_EXT };
    static const GLenum types[6] = { GL_UNSIGNED_BYTE, GL_BYTE, GL_UNSIGNED_SHORT, GL_SHORT, GL_UNSIGNED_INT, GL_INT };
    static GLuint data[8 * 8];
    static GLubyte want[8 * 8];
    static GLuint map[256];
    int k, i;
    if (!pal_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 24);
    fill(ix, 8 * 8, 25);
    e->gl.Enable(GL_TEXTURE_2D);
    e->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (k = 0; k < 6; k++) {
        GLubyte *b = (GLubyte *)data;
        for (i = 0; i < 64; i++) {
            u32 v = ix[i] & 127u;       /* within every type's range */
            if (types[k] == GL_UNSIGNED_BYTE || types[k] == GL_BYTE) b[i] = (GLubyte)v;
            else if (types[k] == GL_UNSIGNED_SHORT || types[k] == GL_SHORT) ((GLushort *)data)[i] = (GLushort)v;
            else data[i] = v;
            want[i] = (GLubyte)v;
        }
        e->gl.BindTexture(GL_TEXTURE_2D, (GLuint)(TEXN + k));
        table(e, GL_TEXTURE_2D, MB_RGBA, 256, tab);
        e->gl.TexImage2D(GL_TEXTURE_2D, 0, fmts[k], 8, 8, 0, GL_COLOR_INDEX, types[k], data);
        model(&tm, want, 8, 8, tab, 256, MB_RGBA);
        params(e, GL_TEXTURE_2D, &tm);
        quad(e, &tm, 2 + 10 * k, 2, 8, 8, 0, GL_REPLACE, white4, 1);
    }
    /* shift 1 and offset 3 (an index's low 8 bits kept), then the I_TO_I map 255 - i */
    for (i = 0; i < 64; i++) want[i] = (GLubyte)(ix[i] * 2 + 3);
    e->gl.PixelTransferi(GL_INDEX_SHIFT, 1);
    e->gl.PixelTransferi(GL_INDEX_OFFSET, 3);
    e->gl.BindTexture(GL_TEXTURE_2D, TEXN + 6);
    table(e, GL_TEXTURE_2D, MB_RGBA, 256, tab);
    e->gl.TexImage2D(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 8, 8, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    model(&tm, want, 8, 8, tab, 256, MB_RGBA);
    params(e, GL_TEXTURE_2D, &tm);
    quad(e, &tm, 2, 14, 8, 8, 0, GL_REPLACE, white4, 1);
    e->gl.PixelTransferi(GL_INDEX_SHIFT, 0);
    e->gl.PixelTransferi(GL_INDEX_OFFSET, 0);
    /* the table before GL_MAP_COLOR: a table's entries go through the colour maps too (P) */
    e->gl.BindTexture(GL_TEXTURE_2D, TEXN + 7);
    table(e, GL_TEXTURE_2D, MB_RGBA, 256, tab);
    for (i = 0; i < 256; i++) map[i] = (GLuint)(255 - i);
    e->gl.PixelMapuiv(GL_PIXEL_MAP_I_TO_I, 256, map);
    e->gl.PixelTransferi(GL_MAP_COLOR, GL_TRUE);
    for (i = 0; i < 64; i++) want[i] = (GLubyte)(255 - ix[i]);
    e->gl.TexImage2D(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 8, 8, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    model(&tm, want, 8, 8, tab, 256, MB_RGBA);
    params(e, GL_TEXTURE_2D, &tm);
    quad(e, &tm, 12, 14, 8, 8, 0, GL_REPLACE, white4, 1);
    e->gl.PixelTransferi(GL_MAP_COLOR, GL_FALSE);
    map[0] = 0;
    e->gl.PixelMapuiv(GL_PIXEL_MAP_I_TO_I, 1, map);
    e->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "the images");
    gls_check(e, "the six index formats, the six integer types, shift, offset, I_TO_I");
    e->gl.Disable(GL_TEXTURE_2D);
    del(e, 8);
}

static void s_1d(struct gls *e)
{
    if (!pal_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 26);
    fill(ix, 16, 27);
    e->gl.BindTexture(GL_TEXTURE_1D, TEXN);
    table(e, GL_TEXTURE_1D, MB_RGBA, 256, tab);
    e->gl.TexImage1D(GL_TEXTURE_1D, 0, GL_COLOR_INDEX8_EXT, 16, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    model(&tm, ix, 16, 1, tab, 256, MB_RGBA);
    params(e, GL_TEXTURE_1D, &tm);
    e->gl.Enable(GL_TEXTURE_1D);
    quad(e, &tm, 4, 4, 16, 8, 0, GL_REPLACE, white4, 1);
    gls_expect_error(e, GL_NO_ERROR, "the 1D table and image");
    gls_check(e, "a 1D image of indices");
    e->gl.Disable(GL_TEXTURE_1D);
    e->gl.BindTexture(GL_TEXTURE_1D, 0);
    {
        GLuint t = TEXN;
        e->gl.DeleteTextures(1, &t);
    }
}

static void s_3d(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    gl_pfn_TexImage3D t3 = g->TexImage3D ? g->TexImage3D : (gl_pfn_TexImage3D)e->ext.TexImage3DEXT;
    int z;
    if (!pal_given(e)) return;
    if (!t3) {
        gls_note(e, "not offered: 3D textures");
        return;
    }
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 28);
    fill(ix, 8 * 8 * 2, 29);
    g->BindTexture(GL_TEXTURE_3D, TEXN);
    table(e, GL_TEXTURE_3D, MB_RGBA, 256, tab);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    t3(GL_TEXTURE_3D, 0, GL_COLOR_INDEX8_EXT, 8, 8, 2, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->Enable(GL_TEXTURE_3D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    for (z = 0; z < 2; z++) {
        GLfloat r = z ? 0.75f : 0.25f;
        int x0 = 4 + 20 * z, y0 = 4;
        g->Begin(GL_QUADS);
        g->TexCoord3f(0, 0, r); g->Vertex2f((GLfloat)x0, (GLfloat)y0);
        g->TexCoord3f(1, 0, r); g->Vertex2f((GLfloat)(x0 + 16), (GLfloat)y0);
        g->TexCoord3f(1, 1, r); g->Vertex2f((GLfloat)(x0 + 16), (GLfloat)(y0 + 16));
        g->TexCoord3f(0, 1, r); g->Vertex2f((GLfloat)x0, (GLfloat)(y0 + 16));
        g->End();
        model(&tm, ix + 64 * z, 8, 8, tab, 256, MB_RGBA);
        gls_m_tquad(e, &tm, x0, y0, x0 + 16, y0 + 16, 0, 0, 1, 1, 0, GL_REPLACE, white4, zero4, NULL, 1);
    }
    gls_expect_error(e, GL_NO_ERROR, "the 3D table and image");
    gls_check(e, "a 3D image of indices, both slices");
    g->Disable(GL_TEXTURE_3D);
    g->BindTexture(GL_TEXTURE_3D, 0);
    {
        GLuint t = TEXN;
        g->DeleteTextures(1, &t);
    }
}

static void s_cube(struct gls *e)
{
    /* each face's direction from the centre */
    static const GLfloat dir[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    const struct gls_gl *g = &e->gl;
    double c[4];
    int f, k;
    GLenum r;
    if (!pal_given(e)) return;
    err(e);
    g->BindTexture(GL_TEXTURE_CUBE_MAP_ARB, TEXN);
    r = err(e);
    if (r != GL_NO_ERROR) {
        g->BindTexture(GL_TEXTURE_CUBE_MAP_ARB, 0);
        err(e);
        gls_note(e, "not offered: cube maps");
        return;
    }
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 64 * 4, 30);
    table(e, GL_TEXTURE_CUBE_MAP_ARB, MB_RGBA, 64, tab);
    for (f = 0; f < 6; f++) {
        for (k = 0; k < 16; k++) ix[k] = (GLubyte)(7 * f + 5 + 64 * (f & 1));  /* beyond 64 too: & 63 */
        g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        g->TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + (GLenum)f, 0, GL_COLOR_INDEX8_EXT, 4, 4, 0, GL_COLOR_INDEX,
                      GL_UNSIGNED_BYTE, ix);
        g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    }
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->Enable(GL_TEXTURE_CUBE_MAP_ARB);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    for (f = 0; f < 6; f++) {
        int x0 = 2 + 10 * f, y0 = 4;
        const GLubyte *t = tab + ((7 * f + 5) & 63) * 4;
        g->TexCoord3f(dir[f][0], dir[f][1], dir[f][2]);
        g->Begin(GL_QUADS);
        g->Vertex2f((GLfloat)x0, (GLfloat)y0);
        g->Vertex2f((GLfloat)(x0 + 8), (GLfloat)y0);
        g->Vertex2f((GLfloat)(x0 + 8), (GLfloat)(y0 + 8));
        g->Vertex2f((GLfloat)x0, (GLfloat)(y0 + 8));
        g->End();
        for (k = 0; k < 4; k++) c[k] = t[k] / 255.0;
        gls_m_rect(e, x0, y0, x0 + 8, y0 + 8, c);
    }
    gls_expect_error(e, GL_NO_ERROR, "the cube map's table and faces");
    gls_check(e, "a cube map of index faces under one table");
    g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
    g->BindTexture(GL_TEXTURE_CUBE_MAP_ARB, 0);
    {
        GLuint t = TEXN;
        g->DeleteTextures(1, &t);
    }
}

static GLint tparam(struct gls *e, GLenum target, GLenum pname)
{
    GLint v = -7;
    e->gl.GetColorTableParameterivEXT(target, pname, &v);
    return v;
}

static void s_get(struct gls *e)
{
    static GLubyte got[256 * 4], idx_got[16 * 16];
    const struct gls_gl *g = &e->gl;
    int i, bad;
    GLint v = -1;
    GLfloat fv = -1;
    if (!pal_given(e)) return;
    fill(tab, 256 * 4, 31);
    fill(ix, 16 * 16, 32);
    g->BindTexture(GL_TEXTURE_2D, TEXN);
    /* the initial table (G6): one white RGBA entry */
    gls_say(e, tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_WIDTH) == 1 &&
                   tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_FORMAT) == GL_RGBA &&
                   tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_RED_SIZE) == 8,
            "the initial table", "width %d, format %x", tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_WIDTH),
            tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_FORMAT));
    memset(got, 0, 8);
    g->GetColorTableEXT(GL_TEXTURE_2D, GL_RGBA, GL_UNSIGNED_BYTE, got);
    gls_say(e, got[0] == 255 && got[1] == 255 && got[2] == 255 && got[3] == 255 && got[4] == 0, "the initial entry",
            "%x %x %x %x", got[0], got[1], got[2], got[3]);
    /* a 256-entry RGB table: RGBA back with alpha 1 */
    table(e, GL_TEXTURE_2D, MB_RGB, 256, tab);
    memset(got, 0, sizeof got);
    g->GetColorTableEXT(GL_TEXTURE_2D, GL_RGBA, GL_UNSIGNED_BYTE, got);
    for (i = 0, bad = 0; i < 256; i++)
        if (got[i * 4] != tab[i * 4] || got[i * 4 + 1] != tab[i * 4 + 1] || got[i * 4 + 2] != tab[i * 4 + 2] ||
            got[i * 4 + 3] != 255)
            bad++;
    gls_say(e, !bad, "glGetColorTableEXT GL_RGBA of an RGB table", "%d entries wrong", bad);
    gls_say(e, tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_WIDTH) == 256 &&
                   tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_FORMAT) == GL_RGB &&
                   tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_RED_SIZE) == 8 &&
                   tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_GREEN_SIZE) == 8 &&
                   tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_BLUE_SIZE) == 8 &&
                   tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_ALPHA_SIZE) == 0 &&
                   tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_LUMINANCE_SIZE) == 0 &&
                   tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_INTENSITY_SIZE) == 0,
            "the RGB table's parameters", "width %d", tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_WIDTH));
    g->GetColorTableParameterfvEXT(GL_TEXTURE_2D, GL_COLOR_TABLE_WIDTH, &fv);
    gls_say(e, fv == 256.0f, "glGetColorTableParameterfvEXT GL_COLOR_TABLE_WIDTH", "%d", (int)fv);
    /* a luminance-alpha table of 16 read as GL_LUMINANCE_ALPHA and as GL_RGBA */
    table(e, GL_TEXTURE_2D, MB_LA, 16, tab);
    memset(got, 0, sizeof got);
    g->PixelStorei(GL_PACK_ALIGNMENT, 1);
    g->GetColorTableEXT(GL_TEXTURE_2D, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, got);
    for (i = 0, bad = 0; i < 16; i++)
        if (got[i * 2] != tab[i * 4] || got[i * 2 + 1] != tab[i * 4 + 3]) bad++;
    gls_say(e, !bad && got[32] == 0, "glGetColorTableEXT GL_LUMINANCE_ALPHA", "%d entries wrong", bad);
    g->GetColorTableEXT(GL_TEXTURE_2D, GL_RGBA, GL_UNSIGNED_BYTE, got);
    for (i = 0, bad = 0; i < 16; i++)
        if (got[i * 4] != tab[i * 4] || got[i * 4 + 1] != 0 || got[i * 4 + 2] != 0 || got[i * 4 + 3] != tab[i * 4 + 3])
            bad++;
    gls_say(e, !bad, "glGetColorTableEXT GL_RGBA of a luminance-alpha table (table 6.1)", "%d entries wrong", bad);
    gls_say(e, tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_LUMINANCE_SIZE) == 8 &&
                   tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_ALPHA_SIZE) == 8 &&
                   tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_RED_SIZE) == 0,
            "the luminance-alpha table's sizes", "L %d", tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_LUMINANCE_SIZE));
    /* the image: its indices back, and its colours through the table */
    put(e, 0, GL_COLOR_INDEX4_EXT, 16, 16, ix);
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INDEX_SIZE_EXT, &v);
    gls_say(e, v == 8, "GL_TEXTURE_INDEX_SIZE_EXT", "%d", v);
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &v);
    gls_say(e, v == GL_COLOR_INDEX4_EXT, "GL_TEXTURE_INTERNAL_FORMAT of an index image", "%x", v);
    memset(idx_got, 0, sizeof idx_got);
    g->GetTexImage(GL_TEXTURE_2D, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, idx_got);
    for (i = 0, bad = 0; i < 256; i++)
        if (idx_got[i] != ix[i]) bad++;
    gls_say(e, !bad, "glGetTexImage GL_COLOR_INDEX", "%d indices wrong", bad);
    table(e, GL_TEXTURE_2D, MB_RGBA, 32, tab);
    memset(got, 0, sizeof got);
    g->GetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, got);   /* 16 x 16 texels: 1024 bytes */
    for (i = 0, bad = 0; i < 256; i++)
        if (memcmp(got + i * 4, tab + (ix[i] & 31) * 4, 4)) bad++;
    gls_say(e, !bad, "glGetTexImage GL_RGBA through the table", "%d texels wrong", bad);
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 1, GL_TEXTURE_INDEX_SIZE_EXT, &v);
    gls_say(e, v == 0, "GL_TEXTURE_INDEX_SIZE_EXT of an undefined level", "%d", v);
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "the queries");
    g->BindTexture(GL_TEXTURE_2D, 0);
    del(e, 1);
}

static void s_errors(struct gls *e)
{
    static GLubyte d[1024 * 4];
    const struct gls_gl *g = &e->gl;
    if (!pal_given(e)) return;
    g->BindTexture(GL_TEXTURE_2D, TEXN);
    g->ColorTableEXT(GL_TEXTURE_2D, GL_RGBA, 3, GL_RGBA, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_VALUE, "a width of 3");
    g->ColorTableEXT(GL_TEXTURE_2D, GL_RGBA, 0, GL_RGBA, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_VALUE, "a width of 0");
    g->ColorTableEXT(GL_TEXTURE_2D, GL_RGBA, 512, GL_RGBA, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_VALUE, "a width of 512");
    gls_say(e, tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_WIDTH) == 1, "the table after the refusals", "width %d",
            tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_WIDTH));
    g->ColorTableEXT(GL_TEXTURE_ENV, GL_RGBA, 4, GL_RGBA, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_ENUM, "the target GL_TEXTURE_ENV");
    g->ColorTableEXT(GL_TEXTURE_2D, GL_COLOR_INDEX8_EXT, 4, GL_RGBA, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_ENUM, "an index internal format for a table");
    g->ColorTableEXT(GL_TEXTURE_2D, GL_RGBA, 4, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_COLOR_INDEX data for a table");
    g->ColorTableEXT(GL_TEXTURE_2D, GL_RGBA, 4, GL_RGBA, GL_BITMAP, d);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_BITMAP data for a table");
    /* proxies: 512 cannot be, 256 can, nothing read */
    g->ColorTableEXT(GL_PROXY_TEXTURE_2D, GL_RGB, 512, GL_RGB, GL_UNSIGNED_BYTE, NULL);
    gls_expect_error(e, GL_NO_ERROR, "a proxy of 512");
    gls_say(e, tparam(e, GL_PROXY_TEXTURE_2D, GL_COLOR_TABLE_WIDTH) == 0 &&
                   tparam(e, GL_PROXY_TEXTURE_2D, GL_COLOR_TABLE_RED_SIZE) == 0,
            "a proxy of 512: width and sizes 0", "width %d", tparam(e, GL_PROXY_TEXTURE_2D, GL_COLOR_TABLE_WIDTH));
    g->ColorTableEXT(GL_PROXY_TEXTURE_2D, GL_RGB, 256, GL_RGB, GL_UNSIGNED_BYTE, NULL);
    gls_say(e, tparam(e, GL_PROXY_TEXTURE_2D, GL_COLOR_TABLE_WIDTH) == 256 &&
                   tparam(e, GL_PROXY_TEXTURE_2D, GL_COLOR_TABLE_FORMAT) == GL_RGB &&
                   tparam(e, GL_PROXY_TEXTURE_2D, GL_COLOR_TABLE_RED_SIZE) == 8,
            "a proxy of 256", "width %d", tparam(e, GL_PROXY_TEXTURE_2D, GL_COLOR_TABLE_WIDTH));
    g->GetColorTableEXT(GL_PROXY_TEXTURE_2D, GL_RGBA, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_ENUM, "glGetColorTableEXT of a proxy");
    g->ColorSubTableEXT(GL_PROXY_TEXTURE_2D, 0, 1, GL_RGBA, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_ENUM, "glColorSubTableEXT of a proxy");
    g->GetColorTableParameterivEXT(GL_TEXTURE_2D, GL_TEXTURE_WIDTH, (GLint *)d);
    gls_expect_error(e, GL_INVALID_ENUM, "the parameter GL_TEXTURE_WIDTH");
    /* the part of a table */
    g->ColorTableEXT(GL_TEXTURE_2D, GL_RGBA, 16, GL_RGBA, GL_UNSIGNED_BYTE, d);
    g->ColorSubTableEXT(GL_TEXTURE_2D, 17, 1, GL_RGBA, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_VALUE, "a part beyond the table");
    g->ColorSubTableEXT(GL_TEXTURE_2D, 12, 8, GL_RGBA, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_NO_ERROR, "a part beyond the table's end (clamped)");
    g->ColorSubTableEXT(GL_TEXTURE_2D, -1, 1, GL_RGBA, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_VALUE, "a negative start");
    /* the images (G4) */
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_OPERATION, "an index image of GL_RGBA data");
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 4, 4, 0, GL_COLOR_INDEX, GL_FLOAT, d);
    gls_expect_error(e, GL_INVALID_ENUM, "an index image of GL_FLOAT data");
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 4, 4, 0, GL_COLOR_INDEX, GL_BITMAP, d);
    gls_expect_error(e, GL_INVALID_ENUM, "an index image of GL_BITMAP data");
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_COLOR_INDEX, 4, 4, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_VALUE, "the internal format GL_COLOR_INDEX");
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_COLOR_INDEX, 4, 4, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, NULL);
    {
        GLint v = 0;
        g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &v);
        gls_say(e, err(e) == GL_NO_ERROR && v == GL_COLOR_INDEX8_EXT, "GL_COLOR_INDEX of a proxy",
                "internal format %x", v);
    }
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_NO_ERROR, "GL_COLOR_INDEX data for an RGBA image (GL 1.1)");
    g->GetTexImage(GL_TEXTURE_2D, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_ENUM, "glGetTexImage GL_COLOR_INDEX of an RGBA image");
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 4, 4, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, d);
    g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, d);
    gls_expect_error(e, GL_INVALID_OPERATION, "glTexSubImage2D GL_RGBA into an index image");
    g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 2, 2);
    gls_expect_error(e, GL_INVALID_OPERATION, "glCopyTexSubImage2D into an index image");
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 0, 0, 4, 4, 0);
    gls_expect_error(e, GL_INVALID_VALUE, "glCopyTexImage2D of an index format");
    g->Begin(GL_POINTS);
    g->ColorTableEXT(GL_TEXTURE_2D, GL_RGBA, 4, GL_RGBA, GL_UNSIGNED_BYTE, d);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glColorTableEXT between glBegin and glEnd");
    g->BindTexture(GL_TEXTURE_2D, 0);
    del(e, 1);
}

static void s_lists(struct gls *e)
{
    static GLubyte d[16 * 4];
    const struct gls_gl *g = &e->gl;
    GLuint list;
    int i, bad;
    if (!pal_given(e)) return;
    fill(tab, 16 * 4, 33);
    memcpy(d, tab, sizeof d);
    g->BindTexture(GL_TEXTURE_2D, TEXN);
    list = g->GenLists(1);
    g->NewList(list, GL_COMPILE);
    g->ColorTableEXT(GL_TEXTURE_2D, GL_RGBA, 16, GL_RGBA, GL_UNSIGNED_BYTE, d);
    g->ColorSubTableEXT(GL_TEXTURE_2D, 4, 2, GL_RGBA, GL_UNSIGNED_BYTE, d + 8 * 4);
    g->ColorTableEXT(GL_PROXY_TEXTURE_2D, GL_LUMINANCE, 64, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gls_say(e, tparam(e, GL_PROXY_TEXTURE_2D, GL_COLOR_TABLE_WIDTH) == 64 &&
                   tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_WIDTH) == 1,
            "while compiling: the proxy's at once, the table's later", "proxy %d, table %d",
            tparam(e, GL_PROXY_TEXTURE_2D, GL_COLOR_TABLE_WIDTH), tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_WIDTH));
    g->EndList();
    memset(d, 0, sizeof d);             /* the list holds its own copy */
    gls_expect_error(e, GL_NO_ERROR, "the list");
    g->CallList(list);
    memset(d, 0, sizeof d);
    g->GetColorTableEXT(GL_TEXTURE_2D, GL_RGBA, GL_UNSIGNED_BYTE, d);
    for (i = 0, bad = 0; i < 16 * 4; i++)
        if (d[i] != (i >= 16 && i < 24 ? tab[i + 16] : tab[i])) bad++;
    gls_say(e, !bad && tparam(e, GL_TEXTURE_2D, GL_COLOR_TABLE_WIDTH) == 16, "the table after glCallList",
            "%d bytes wrong", bad);
    g->DeleteLists(list, 1);
    gls_expect_error(e, GL_NO_ERROR, "the call");
    g->BindTexture(GL_TEXTURE_2D, 0);
    del(e, 1);
}

/* ------------------------------------------------------------ shpal */

static void s_shbasic(struct gls *e)
{
    if (!shpal_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 40);
    fill(tab2, 256 * 4, 41);
    fill(ix, 16 * 16, 42);
    e->gl.Enable(GL_TEXTURE_2D);
    e->gl.BindTexture(GL_TEXTURE_2D, TEXN);
    table(e, GL_TEXTURE_2D, MB_RGBA, 256, tab);
    table(e, GL_SHARED_TEXTURE_PALETTE_EXT, MB_RGB, 256, tab2);
    put(e, 0, GL_COLOR_INDEX8_EXT, 16, 16, ix);
    model(&tm, ix, 16, 16, tab, 256, MB_RGBA);
    params(e, GL_TEXTURE_2D, &tm);
    quad(e, &tm, 2, 2, 16, 16, 0, GL_REPLACE, white4, 1);
    e->gl.Enable(GL_SHARED_TEXTURE_PALETTE_EXT);
    model(&tm, ix, 16, 16, tab2, 256, MB_RGB);
    quad(e, &tm, 22, 2, 16, 16, 0, GL_REPLACE, white4, 1);
    e->gl.Disable(GL_SHARED_TEXTURE_PALETTE_EXT);
    model(&tm, ix, 16, 16, tab, 256, MB_RGBA);
    quad(e, &tm, 42, 2, 16, 16, 0, GL_REPLACE, white4, 1);
    gls_expect_error(e, GL_NO_ERROR, "the tables");
    gls_check(e, "the shared table over the texture's own while enabled");
    e->gl.Disable(GL_TEXTURE_2D);
    del(e, 1);
}

static void s_many(struct gls *e)
{
    static GLubyte ixs[4][8 * 8];
    int k, i;
    if (!shpal_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 43);
    e->gl.Enable(GL_TEXTURE_2D);
    e->gl.Enable(GL_SHARED_TEXTURE_PALETTE_EXT);
    table(e, GL_SHARED_TEXTURE_PALETTE_EXT, MB_RGBA, 256, tab);
    for (k = 0; k < 4; k++) {
        fill(ixs[k], 64, 44 + (u32)k);
        e->gl.BindTexture(GL_TEXTURE_2D, (GLuint)(TEXN + k));
        if (k == 3) table(e, GL_TEXTURE_2D, MB_L, 2, tab);     /* its own, not in force */
        put(e, 0, GL_COLOR_INDEX8_EXT, 8, 8, ixs[k]);
        model(&tm, ixs[k], 8, 8, tab, 256, MB_RGBA);
        params(e, GL_TEXTURE_2D, &tm);
        quad(e, &tm, 2 + 12 * k, 2, 8, 8, 0, GL_REPLACE, white4, 1);
    }
    /* one change reaches them all */
    fill(tab2, 256 * 4, 50);
    e->gl.ColorSubTableEXT(GL_SHARED_TEXTURE_PALETTE_EXT, 0, 256, GL_RGBA, GL_UNSIGNED_BYTE, tab2);
    for (k = 0; k < 4; k++) {
        e->gl.BindTexture(GL_TEXTURE_2D, (GLuint)(TEXN + k));
        model(&tm, ixs[k], 8, 8, tab2, 256, MB_RGBA);
        quad(e, &tm, 2 + 12 * k, 14, 8, 8, 0, GL_REPLACE, white4, 1);
    }
    /* the shared table off: the initial table (one white entry) for those without one */
    e->gl.Disable(GL_SHARED_TEXTURE_PALETTE_EXT);
    for (i = 0; i < 4; i++) tab2[i] = 255;
    for (k = 0; k < 4; k++) {
        e->gl.BindTexture(GL_TEXTURE_2D, (GLuint)(TEXN + k));
        if (k == 3) model(&tm, ixs[k], 8, 8, tab, 2, MB_L);
        else model(&tm, ixs[k], 8, 8, tab2, 1, MB_RGBA);
        quad(e, &tm, 2 + 12 * k, 26, 8, 8, 0, GL_REPLACE, white4, 1);
    }
    gls_expect_error(e, GL_NO_ERROR, "the tables");
    gls_check(e, "four textures under one shared table, changed once");
    e->gl.Disable(GL_TEXTURE_2D);
    del(e, 4);
}

static void s_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLboolean b = GL_TRUE;
    GLuint list;
    if (!shpal_given(e)) return;
    gls_say(e, !g->IsEnabled(GL_SHARED_TEXTURE_PALETTE_EXT), "the enable's initial value", "on");
    g->Enable(GL_SHARED_TEXTURE_PALETTE_EXT);
    g->GetBooleanv(GL_SHARED_TEXTURE_PALETTE_EXT, &b);
    gls_say(e, b == GL_TRUE && g->IsEnabled(GL_SHARED_TEXTURE_PALETTE_EXT), "glGetBooleanv of the enable", "%d", b);
    g->PushAttrib(GL_TEXTURE_BIT);
    g->Disable(GL_SHARED_TEXTURE_PALETTE_EXT);
    g->PopAttrib();
    gls_say(e, g->IsEnabled(GL_SHARED_TEXTURE_PALETTE_EXT), "the enable in GL_TEXTURE_BIT", "not restored");
    g->PushAttrib(GL_ENABLE_BIT);
    g->Disable(GL_SHARED_TEXTURE_PALETTE_EXT);
    g->PopAttrib();
    gls_say(e, g->IsEnabled(GL_SHARED_TEXTURE_PALETTE_EXT), "the enable in GL_ENABLE_BIT", "not restored");
    g->PushAttrib(GL_LIGHTING_BIT);
    g->Disable(GL_SHARED_TEXTURE_PALETTE_EXT);
    g->PopAttrib();
    gls_say(e, !g->IsEnabled(GL_SHARED_TEXTURE_PALETTE_EXT), "the enable not in GL_LIGHTING_BIT", "restored");
    /* the tables in no group */
    fill(tab, 8 * 4, 51);
    g->PushAttrib(GL_ALL_ATTRIB_BITS);
    table(e, GL_SHARED_TEXTURE_PALETTE_EXT, MB_RGBA, 8, tab);
    g->PopAttrib();
    gls_say(e, tparam(e, GL_SHARED_TEXTURE_PALETTE_EXT, GL_COLOR_TABLE_WIDTH) == 8, "the shared table after glPopAttrib",
            "width %d", tparam(e, GL_SHARED_TEXTURE_PALETTE_EXT, GL_COLOR_TABLE_WIDTH));
    /* the enable in a list */
    list = g->GenLists(1);
    g->NewList(list, GL_COMPILE);
    g->Enable(GL_SHARED_TEXTURE_PALETTE_EXT);
    g->EndList();
    gls_say(e, !g->IsEnabled(GL_SHARED_TEXTURE_PALETTE_EXT), "the enable compiled, not executed", "on");
    g->CallList(list);
    gls_say(e, g->IsEnabled(GL_SHARED_TEXTURE_PALETTE_EXT), "the enable from the list", "off");
    g->DeleteLists(list, 1);
    g->Disable(GL_SHARED_TEXTURE_PALETTE_EXT);
    gls_expect_error(e, GL_NO_ERROR, "the state");
}

static void s_quake(struct gls *e)
{
    static const double light[4] = { 192 / 255.0, 128 / 255.0, 1.0, 1.0 };
    static GLubyte rgb[256 * 3], lv[5][16 * 16];
    int i, l;
    if (!shpal_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    fill(tab, 256 * 4, 60);
    for (i = 0; i < 256; i++) {
        rgb[i * 3] = tab[i * 4];
        rgb[i * 3 + 1] = tab[i * 4 + 1];
        rgb[i * 3 + 2] = tab[i * 4 + 2];
    }
    e->gl.ColorTableEXT(GL_SHARED_TEXTURE_PALETTE_EXT, GL_RGB, 256, GL_RGB, GL_UNSIGNED_BYTE, rgb);
    e->gl.Enable(GL_SHARED_TEXTURE_PALETTE_EXT);
    e->gl.Enable(GL_TEXTURE_2D);
    e->gl.BindTexture(GL_TEXTURE_2D, TEXN);
    gls_mt_init(&tm, 16, 16, MB_RGB);
    tm.minf = GL_LINEAR_MIPMAP_NEAREST;
    tm.magf = GL_LINEAR;
    tm.nlvl = 5;
    for (l = 0; l < 5; l++) {
        fill(lv[l], (16 >> l) * (16 >> l), 61 + (u32)l);
        put(e, l, GL_COLOR_INDEX8_EXT, 16 >> l, 16 >> l, lv[l]);
        model_level(&tm, l, lv[l], 16 >> l, 16 >> l, tab, 256, MB_RGB);
    }
    params(e, GL_TEXTURE_2D, &tm);
    quad(e, &tm, 2, 2, 16, 16, 0, GL_MODULATE, light, 2);
    quad(e, &tm, 22, 2, 8, 8, 1, GL_MODULATE, light, 2);
    quad(e, &tm, 34, 2, 16, 16, 0, GL_REPLACE, white4, 2);
    gls_expect_error(e, GL_NO_ERROR, "the table and the levels");
    gls_check(e, "Quake II's shared GL_RGB table and own levels");
    e->gl.Disable(GL_SHARED_TEXTURE_PALETTE_EXT);
    e->gl.Disable(GL_TEXTURE_2D);
    del(e, 1);
}

const struct gls_scene gls_scenes_pal[] = {
    { "paltex", "basic", s_basic },
    { "paltex", "bases", s_bases },
    { "paltex", "change", s_change },
    { "paltex", "subimage", s_subimage },
    { "paltex", "mip", s_mip },
    { "paltex", "filter", s_filter },
    { "paltex", "widths", s_widths },
    { "paltex", "formats", s_formats },
    { "paltex", "1d", s_1d },
    { "paltex", "3d", s_3d },
    { "paltex", "cube", s_cube },
    { "paltex", "get", s_get },
    { "paltex", "errors", s_errors },
    { "paltex", "lists", s_lists },
    { "shpal", "basic", s_shbasic },
    { "shpal", "many", s_many },
    { "shpal", "state", s_state },
    { "shpal", "quake", s_quake },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial
 * values (an enum not in force raises an error, cleared after) */
void gls_reset_pal(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    g->Disable(GL_SHARED_TEXTURE_PALETTE_EXT);
    g->Disable(GL_TEXTURE_1D);
    g->BindTexture(GL_TEXTURE_1D, 0);
    g->Disable(GL_TEXTURE_3D);
    g->BindTexture(GL_TEXTURE_3D, 0);
    g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
    g->BindTexture(GL_TEXTURE_CUBE_MAP_ARB, 0);
    g->PixelTransferi(GL_INDEX_SHIFT, 0);
    g->PixelTransferi(GL_INDEX_OFFSET, 0);
    g->PixelTransferi(GL_MAP_COLOR, GL_FALSE);
}
