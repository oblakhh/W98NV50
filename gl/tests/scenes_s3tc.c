/* SPDX-License-Identifier: MIT */
/*
 * scenes_s3tc.c - the scenes of S3TC (docs/history/plans/s3tc-plan.md section 5;
 * GL 1.3 3.8.1, 3.8.3, 6.1.3, 6.1.4, GL_EXT_texture_compression_s3tc,
 * GL_S3_s3tc, GL_ARB_texture_compression): the group `s3tc` (WP2's raw
 * scenes formats, rgb-rgba, levels, nonsquare, subimage, getcompressed,
 * getteximage, texlevel, cube, proxy, errors, filter, border, list, mixed,
 * big, arb-names; WP3's encoding scenes encode, encode-levels, encode-sub,
 * copytex, generic, s3-names, replaced). Written against the GL API and judged
 * against GL's rules (scenes_int.h).
 *
 * Each scene runs while its row is given: the format scenes while
 * GL_EXT_texture_compression_s3tc's formats are taken (a 4x4 RGB DXT1
 * image through glCompressedTexImage2D: reported, or pending under
 * GL_OPT_EXT_TEST in gl-gpu and test_gl_scenes), s3tc/arb-names while the
 * seven ARB entries are given (gls_gl's CompressedTex*ARB). Refused while
 * the name is in GL_EXTENSIONS: a FAIL; refused otherwise: "not offered"
 * and no check, as a later version's scene (gls_core).
 *
 * The images are blocks made here (four-colour and three-colour blocks,
 * index 3 among them, blocks of one colour, DXT3's alpha steps, DXT5's
 * eight- and six-value modes, random bytes), and the model of what is
 * sampled decodes them with gl/tests/dxtref.h: the card's decode while
 * gls.dxt_card is 1 (gl-gpu, gltest, test_gl_scenes; judged exactly), the
 * extension's appendix while it is 0 (gl-ref: Mesa's decoder truncates
 * its thirds, so a tolerance of 2 at 8 bits, gls_care's 2). The texture
 * model of scenes.c (gls_mt_*, gls_m_tquad) then samples the decoded
 * texels with GL's filters and wraps and the card's weights.
 */
#include "scenes_int.h"
#include "dxtref.h"
#include <string.h>                     /* memcpy, memset, memcmp: hal32/crt.c in gltest */

/* ------------------------------------------------------------ what is offered */

static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

/* is `name` a word of GL_EXTENSIONS (no strlen in gltest) */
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

/* GL_EXT_texture_compression_s3tc's formats taken: a 4x4 RGB DXT1 image */
static int s3_given(struct gls *e)
{
    static const unsigned char blk[8] = { 0x00, 0xf8, 0x1f, 0x00, 0xe4, 0xe4, 0xe4, 0xe4 };
    GLuint t = 1599;
    GLenum r;
    if (!gls_core(e, 13)) return 0;
    if (!e->gl.CompressedTexImage2D) {
        gls_say(e, 0, "glCompressedTexImage2D", "no entry at GL 1.3");
        return 0;
    }
    e->gl.BindTexture(GL_TEXTURE_2D, t);
    e->gl.CompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 4, 4, 0, 8, blk);
    r = err(e);
    e->gl.BindTexture(GL_TEXTURE_2D, 0);
    e->gl.DeleteTextures(1, &t);
    if (r == GL_NO_ERROR) return 1;
    if (ext_named(e, "GL_EXT_texture_compression_s3tc")) {
        gls_say(e, 0, "glCompressedTexImage2D(GL_COMPRESSED_RGB_S3TC_DXT1_EXT)",
                "refused (%x) while GL_EXT_texture_compression_s3tc is reported", r);
        return 0;
    }
    gls_note(e, "not offered: GL_EXT_texture_compression_s3tc");
    return 0;
}

/* ------------------------------------------------------------ images and the model */

/* the four formats: GL's value, dxtref's, a block's bytes, the model's base */
static const struct { GLenum gl; int ref; int bytes; int base; const char *name; } s3f[4] = {
    { GL_COMPRESSED_RGB_S3TC_DXT1_EXT, DXTREF_DXT1_RGB, 8, MB_RGB, "RGB DXT1" },
    { GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, DXTREF_DXT1, 8, MB_RGBA, "RGBA DXT1" },
    { GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, DXTREF_DXT3, 16, MB_RGBA, "DXT3" },
    { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, DXTREF_DXT5, 16, MB_RGBA, "DXT5" },
};

static unsigned s3_rnd(unsigned *s)
{
    *s = *s * 1103515245u + 12345u;
    return *s >> 16;
}

static int s3_bytes(int f, int w, int h)
{
    return (int)dxtref_image_bytes(s3f[f].ref, w, h);
}

/* block k's colour part (8 bytes at c) of kind k % 5: four colours (c0 >
 * c1), three colours with index 3 among the indices (c0 < c1), one colour
 * (c0 == c1, every index 0), c0 == c1 with any index (three-colour mode:
 * index 3 black), random bytes */
static void s3_colour(unsigned char *c, unsigned k, unsigned *s)
{
    unsigned c0 = s3_rnd(s) & 0xffff, c1 = s3_rnd(s) & 0xffff, bits = s3_rnd(s) | s3_rnd(s) << 16, i;
    switch (k % 5) {
    case 0: if (c0 <= c1) { unsigned x = c0; c0 = c1 + 1; c1 = x; if (c0 > 0xffff) c0 = 0xffff, c1 = 0xfffe; } break;
    case 1: if (c0 > c1) { unsigned x = c0; c0 = c1; c1 = x; } bits |= 3u << 2 * (k % 16); break;
    case 2: c1 = c0; bits = 0; break;
    case 3: c1 = c0; break;
    default: break;
    }
    c[0] = (unsigned char)c0; c[1] = (unsigned char)(c0 >> 8);
    c[2] = (unsigned char)c1; c[3] = (unsigned char)(c1 >> 8);
    for (i = 0; i < 4; i++) c[4 + i] = (unsigned char)(bits >> 8 * i);
}

/* a w x h image of format f: the colour kinds above, DXT3's 16 alpha
 * steps, DXT5's eight-value (a0 > a1) and six-value blocks (indices 6
 * and 7 among them) in turn */
static void s3_image(int f, int w, int h, unsigned seed, unsigned char *img)
{
    unsigned n = (unsigned)s3_bytes(f, w, h) / (unsigned)s3f[f].bytes, k, i, s = seed * 2654435761u + 1u;
    for (k = 0; k < n; k++) {
        unsigned char *b = img + k * (unsigned)s3f[f].bytes;
        if (s3f[f].bytes == 8) {
            s3_colour(b, k + seed, &s);
            continue;
        }
        s3_colour(b + 8, k + seed, &s);
        if (f == 2) {
            for (i = 0; i < 8; i++) b[i] = (unsigned char)(((2 * i + k) & 15u) | ((2 * i + 1 + k + seed) & 15u) << 4);
        } else {
            unsigned a0 = s3_rnd(&s) & 255, a1 = s3_rnd(&s) & 255;
            if ((k & 1) ? a0 > a1 : a0 <= a1) { unsigned x = a0; a0 = a1; a1 = x; }
            if (!(k & 1) && a0 == a1) a0 = a0 ? a0 - 1 : 0, a1 = a0 + 1;
            b[0] = (unsigned char)a0;
            b[1] = (unsigned char)a1;
            for (i = 2; i < 8; i++) b[i] = (unsigned char)s3_rnd(&s);
            b[2] = (unsigned char)((b[2] & ~0x3fu) | 6u | 7u << 3);    /* texels 0, 1: indices 6, 7 */
        }
    }
}

/* the model's level l from an image of format f */
static void s3_model(const struct gls *e, struct mt *t, int l, int f, const unsigned char *img, int w, int h)
{
    int x, y;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            dxtref_texel(s3f[f].ref, e->dxt_card ? DXTREF_CARD : DXTREF_SPEC, img, w, x, y, &t->tx[l][(y * w + x) * 4]);
}

/* gls_care's tolerance of a decoded texel: exact on the card's decode */
static int s3_how(const struct gls *e)
{
    return e->dxt_card ? 1 : 2;
}

static void s3_upload(struct gls *e, GLenum target, int l, int f, int w, int h, const unsigned char *img)
{
    e->gl.CompressedTexImage2D(target, l, s3f[f].gl, w, h, 0, s3_bytes(f, w, h), img);
}

static const double white[4] = { 1, 1, 1, 1 }, zero[4] = { 0, 0, 0, 0 };
static const int bg[4] = { 64, 128, 32, 64 };

/* a quad over [x0, x1) x [y0, y1) with (s, t) from (s0, t0) to (s1, t1)
 * under GL_REPLACE, blended over bg when `blend` (judged within the
 * blend's rounding: gls_care 2), and its model */
static void s3_quad(struct gls *e, const struct mt *t, int x0, int y0, int x1, int y1, double s0, double t0, double s1,
                    double t1, double lambda, int blend, int how)
{
    if (blend && how < 2) how = 2;
    if (blend) e->gl.Enable(GL_BLEND);
    gls_tquad(e, x0, y0, x1, y1, s0, t0, s1, t1);
    e->gl.Disable(GL_BLEND);
    gls_m_tquad(e, t, x0, y0, x1, y1, s0, t0, s1, t1, lambda, GL_REPLACE, white, zero, blend ? bg : NULL, how);
}

/* the scene's state: GL_REPLACE, the blend for the blended draws, the background */
static void s3_begin(struct gls *e)
{
    gls_clear_to(e, bg[0], bg[1], bg[2], bg[3]);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    e->gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    e->gl.Color4f(1.0f, 1.0f, 1.0f, 1.0f);
    e->gl.Enable(GL_TEXTURE_2D);
}

static void s3_end(struct gls *e)
{
    e->gl.Disable(GL_TEXTURE_2D);
    e->gl.Disable(GL_BLEND);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

static unsigned char img_a[64 * 64], img_b[64 * 64], img_c[8 * 64 * 4];
static struct mt mt_a, mt_b;

/* ------------------------------------------------------------ s3tc/formats */

/* each format from hand-made blocks (four- and three-colour, one colour,
 * alpha steps, both DXT5 modes, random bytes): 16 x 8 texels point-sampled
 * 1:1 under GL_REPLACE, then again blended over the background (alpha
 * shows on a drawable without alpha bits too) */
static void s_formats(struct gls *e)
{
    int f;
    if (!s3_given(e)) return;
    s3_begin(e);
    for (f = 0; f < 4; f++) {
        s3_image(f, 16, 8, (unsigned)f + 1, img_a);
        e->gl.BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
        s3_upload(e, GL_TEXTURE_2D, 0, f, 16, 8, img_a);
        gls_mt_init(&mt_a, 16, 8, s3f[f].base);
        mt_a.minf = mt_a.magf = GL_NEAREST;
        s3_model(e, &mt_a, 0, f, img_a, 16, 8);
        gls_tex_params(e, &mt_a);
        s3_quad(e, &mt_a, f * 16, 2, f * 16 + 16, 10, 0, 0, 1, 1, -1, 0, s3_how(e));
        s3_quad(e, &mt_a, f * 16, 14, f * 16 + 16, 22, 0, 0, 1, 1, -1, 1, s3_how(e));
    }
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the four formats drawn");
    gls_check(e, "RGB DXT1, RGBA DXT1, DXT3, DXT5: 16x8 texels point-sampled, replaced and blended");
}

/* ------------------------------------------------------------ s3tc/rgb-rgba */

/* index 3 of a three-colour block: opaque black in RGB DXT1, transparent
 * black in RGBA DXT1 (the extension's appendix); blended over the
 * background the first shows black, the second the background; the
 * same blocks as both formats, and a block in four-colour mode where
 * index 3 is a colour in both */
static void s_rgb_rgba(struct gls *e)
{
    static const unsigned char blk[4][8] = {
        { 0x00, 0x00, 0xff, 0xff, 0xe4, 0xe4, 0xe4, 0xe4 },     /* black < white: 0 1 2 3 a row */
        { 0x1f, 0x00, 0x00, 0xf8, 0xff, 0x00, 0xff, 0x00 },     /* blue < red: rows of 3s and 0s */
        { 0xe0, 0x07, 0xe0, 0x07, 0xc0, 0x30, 0x0c, 0x03 },     /* green == green: one 3 a row */
        { 0x00, 0xf8, 0x1f, 0x00, 0xe4, 0xe4, 0xe4, 0xe4 },     /* red > blue: four colours */
    };
    int f, k;
    if (!s3_given(e)) return;
    s3_begin(e);
    for (k = 0; k < 4; k++) memcpy(img_a + 8 * k, blk[k], 8);
    for (f = 0; f < 2; f++) {
        e->gl.BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
        s3_upload(e, GL_TEXTURE_2D, 0, f, 16, 4, img_a);
        gls_mt_init(&mt_a, 16, 4, s3f[f].base);
        mt_a.minf = mt_a.magf = GL_NEAREST;
        s3_model(e, &mt_a, 0, f, img_a, 16, 4);
        gls_tex_params(e, &mt_a);
        /* 2:1 texel for 2 x 2 pixels, centres on texel centres */
        s3_quad(e, &mt_a, 2, 2 + 20 * f, 34, 10 + 20 * f, 0, 0, 1, 1, -1, 0, s3_how(e));
        s3_quad(e, &mt_a, 2, 11 + 20 * f, 34, 19 + 20 * f, 0, 0, 1, 1, -1, 1, s3_how(e));
    }
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the blocks drawn");
    gls_check(e, "index 3 of three-colour blocks: RGB DXT1 opaque black, RGBA DXT1 transparent (blended over the background)");
}

/* ------------------------------------------------------------ s3tc/levels */

/* a chain 16x16 to 1x1 of each format, each level of its own blocks
 * (the 2x2 and 1x1 levels partial blocks, their other texels
 * irrelevant), the level chosen by the quad's size under
 * GL_NEAREST_MIPMAP_NEAREST: level l drawn as 16 >> l pixels a side */
static void s_levels(struct gls *e)
{
    int f, l;
    if (!s3_given(e)) return;
    s3_begin(e);
    for (f = 0; f < 4; f++) {
        int x = (f & 1) * 33, y = (f >> 1) * 20 + 2;
        e->gl.BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
        gls_mt_init(&mt_a, 16, 16, s3f[f].base);
        mt_a.nlvl = 5;
        mt_a.minf = GL_NEAREST_MIPMAP_NEAREST;
        mt_a.magf = GL_NEAREST;
        for (l = 0; l < 5; l++) {
            s3_image(f, 16 >> l, 16 >> l, (unsigned)(f * 8 + l + 3), img_a);
            s3_upload(e, GL_TEXTURE_2D, l, f, 16 >> l, 16 >> l, img_a);
            s3_model(e, &mt_a, l, f, img_a, 16 >> l, 16 >> l);
        }
        gls_tex_params(e, &mt_a);
        for (l = 0; l < 5; l++) {
            int n = 16 >> l;
            s3_quad(e, &mt_a, x, y, x + n, y + n, 0, 0, 1, 1, (double)l, 0, s3_how(e));
            x += n;
        }
    }
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the chains drawn");
    gls_check(e, "chains 16x16 to 1x1 of the four formats, each level drawn at its size (NEAREST_MIPMAP_NEAREST)");
}

/* ------------------------------------------------------------ s3tc/nonsquare */

/* a 64x16 RGB DXT1 chain and a 4x64 DXT5 chain: level 0 drawn 1:1 (the
 * tall one in two halves), level 2 (16x4, 1x16) by its size */
static void s_nonsquare(struct gls *e)
{
    int l;
    if (!s3_given(e)) return;
    s3_begin(e);
    e->gl.BindTexture(GL_TEXTURE_2D, 1500);
    gls_mt_init(&mt_a, 64, 16, MB_RGB);
    mt_a.nlvl = 7;
    mt_a.minf = GL_NEAREST_MIPMAP_NEAREST;
    mt_a.magf = GL_NEAREST;
    for (l = 0; l < 7; l++) {
        int w = 64 >> l, h = 16 >> l > 0 ? 16 >> l : 1;
        s3_image(0, w, h, (unsigned)(l + 40), img_a);
        s3_upload(e, GL_TEXTURE_2D, l, 0, w, h, img_a);
        s3_model(e, &mt_a, l, 0, img_a, w, h);
    }
    gls_tex_params(e, &mt_a);
    s3_quad(e, &mt_a, 0, 0, 64, 16, 0, 0, 1, 1, 0, 0, s3_how(e));
    s3_quad(e, &mt_a, 20, 20, 36, 24, 0, 0, 1, 1, 2, 0, s3_how(e));
    e->gl.BindTexture(GL_TEXTURE_2D, 1501);
    gls_mt_init(&mt_b, 4, 64, MB_RGBA);
    mt_b.nlvl = 7;
    mt_b.minf = GL_NEAREST_MIPMAP_NEAREST;
    mt_b.magf = GL_NEAREST;
    for (l = 0; l < 7; l++) {
        int w = 4 >> l > 0 ? 4 >> l : 1, h = 64 >> l;
        s3_image(3, w, h, (unsigned)(l + 50), img_a);
        s3_upload(e, GL_TEXTURE_2D, l, 3, w, h, img_a);
        s3_model(e, &mt_b, l, 3, img_a, w, h);
    }
    gls_tex_params(e, &mt_b);
    s3_quad(e, &mt_b, 0, 16, 4, 48, 0, 0, 1, 0.5, 0, 0, s3_how(e));
    s3_quad(e, &mt_b, 8, 16, 12, 48, 0, 0.5, 1, 1, 0, 0, s3_how(e));
    s3_quad(e, &mt_b, 40, 20, 41, 36, 0, 0, 1, 1, 2, 1, s3_how(e));
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the chains drawn");
    gls_check(e, "64x16 RGB DXT1 and 4x64 DXT5 chains: level 0 1:1, level 2 by its size");
}

/* ------------------------------------------------------------ s3tc/subimage */

/* glCompressedTexSubImage2D: blocks replaced at block offsets of a 16x16
 * DXT5 level (one block, two blocks, the right column), the others kept;
 * the 2x2 level of an 8x8 RGB DXT1 chain replaced whole by a sub-image of
 * its width (the extension's edge rule); the errors of the block rule,
 * the format and the size, which leave the level as it was */
static void s_subimage(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { int x, y, w, h; } r[3] = { { 4, 4, 4, 4 }, { 8, 12, 8, 4 }, { 12, 0, 4, 12 } };
    int k, x, y, l;
    if (!s3_given(e)) return;
    s3_begin(e);
    g->BindTexture(GL_TEXTURE_2D, 1500);
    s3_image(3, 16, 16, 61, img_a);
    s3_upload(e, GL_TEXTURE_2D, 0, 3, 16, 16, img_a);
    for (k = 0; k < 3; k++) {
        int nbx = r[k].w / 4, nby = r[k].h / 4;
        s3_image(3, r[k].w, r[k].h, (unsigned)(62 + k), img_b);
        g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, r[k].x, r[k].y, r[k].w, r[k].h, s3f[3].gl, s3_bytes(3, r[k].w, r[k].h),
                                   img_b);
        gls_expect_error(e, GL_NO_ERROR, "glCompressedTexSubImage2D at a block offset");
        for (y = 0; y < nby; y++)
            for (x = 0; x < nbx; x++)
                memcpy(img_a + (((r[k].y / 4 + y) * 4) + r[k].x / 4 + x) * 16, img_b + (y * nbx + x) * 16, 16);
    }
    /* the errors: nothing changes */
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 2, 0, 4, 4, s3f[3].gl, 16, img_b);
    gls_expect_error(e, GL_INVALID_OPERATION, "an xoffset that is no multiple of 4");
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 4, 2, 4, s3f[3].gl, 16, img_b);
    gls_expect_error(e, GL_INVALID_OPERATION, "a width of 2 short of the level's edge");
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 6, 4, 4, s3f[3].gl, 16, img_b);
    gls_expect_error(e, GL_INVALID_OPERATION, "a yoffset of 6");
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, s3f[2].gl, 16, img_b);
    gls_expect_error(e, GL_INVALID_OPERATION, "DXT3 into a DXT5 level");
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, s3f[3].gl, 32, img_b);
    gls_expect_error(e, GL_INVALID_VALUE, "an imageSize of two blocks for one");
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 12, 12, 8, 4, s3f[3].gl, 32, img_b);
    gls_expect_error(e, GL_INVALID_VALUE, "beyond the level");
    gls_mt_init(&mt_a, 16, 16, MB_RGBA);
    mt_a.minf = mt_a.magf = GL_NEAREST;
    s3_model(e, &mt_a, 0, 3, img_a, 16, 16);
    gls_tex_params(e, &mt_a);
    s3_quad(e, &mt_a, 2, 2, 18, 18, 0, 0, 1, 1, -1, 0, s3_how(e));
    s3_quad(e, &mt_a, 2, 22, 18, 38, 0, 0, 1, 1, -1, 1, s3_how(e));
    /* the 2x2 level replaced whole: a sub-image of its width and height */
    g->BindTexture(GL_TEXTURE_2D, 1501);
    gls_mt_init(&mt_b, 8, 8, MB_RGB);
    mt_b.nlvl = 4;
    mt_b.minf = GL_NEAREST_MIPMAP_NEAREST;
    mt_b.magf = GL_NEAREST;
    for (l = 0; l < 4; l++) {
        s3_image(0, 8 >> l, 8 >> l, (unsigned)(70 + l), img_b);
        s3_upload(e, GL_TEXTURE_2D, l, 0, 8 >> l, 8 >> l, img_b);
        s3_model(e, &mt_b, l, 0, img_b, 8 >> l, 8 >> l);
    }
    s3_image(0, 2, 2, 75, img_b);
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 2, 0, 0, 2, 2, s3f[0].gl, 8, img_b);
    gls_expect_error(e, GL_NO_ERROR, "the 2x2 level by a 2x2 sub-image (its edge)");
    s3_model(e, &mt_b, 2, 0, img_b, 2, 2);
    gls_tex_params(e, &mt_b);
    s3_quad(e, &mt_b, 24, 2, 26, 4, 0, 0, 1, 1, 2, 0, s3_how(e));
    s3_quad(e, &mt_b, 24, 8, 32, 16, 0, 0, 1, 1, 0, 0, s3_how(e));
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the levels drawn");
    gls_check(e, "sub-images at block offsets of a 16x16 DXT5 level, the 2x2 level of an RGB DXT1 chain");
}

/* ------------------------------------------------------------ s3tc/getcompressed */

/* glGetCompressedTexImage gives the bytes given (each format, level 0 and
 * the 2x2 level), GL_TEXTURE_COMPRESSED_IMAGE_SIZE of them; the bytes into
 * a second texture with the level's parameters (3.8.3's guarantee)
 * sample as the first */
static void s_getcompressed(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int f, l, ok, n;
    if (!s3_given(e)) return;
    s3_begin(e);
    for (f = 0; f < 4; f++) {
        GLint size = -7, ifmt = -7, w = -7, h = -7;
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
        for (l = 0; l < 4; l++) {
            s3_image(f, 16 >> l, 8 >> l > 0 ? 8 >> l : 1, (unsigned)(80 + f * 4 + l), l ? img_b : img_a);
            s3_upload(e, GL_TEXTURE_2D, l, f, 16 >> l, 8 >> l > 0 ? 8 >> l : 1, l ? img_b : img_a);
        }
        for (l = 0; l < 4; l += 3) {
            int lw = 16 >> l, lh = 8 >> l > 0 ? 8 >> l : 1;
            n = s3_bytes(f, lw, lh);
            memset(img_c, 0x5a, sizeof img_c);
            g->GetCompressedTexImage(GL_TEXTURE_2D, l, img_c);
            g->GetTexLevelParameteriv(GL_TEXTURE_2D, l, GL_TEXTURE_COMPRESSED_IMAGE_SIZE, &size);
            ok = err(e) == GL_NO_ERROR && size == n && !memcmp(img_c, l ? img_b : img_a, (size_t)n) && img_c[n] == 0x5a;
            gls_say(e, ok, s3f[f].name, "level %d: the %d bytes given back, GL_TEXTURE_COMPRESSED_IMAGE_SIZE %d", l, n, size);
        }
        /* level 0's bytes into a second texture, with the first's parameters */
        g->GetCompressedTexImage(GL_TEXTURE_2D, 0, img_c);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE, &size);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1510 + f));
        g->CompressedTexImage2D(GL_TEXTURE_2D, 0, (GLenum)ifmt, w, h, 0, size, img_c);
        gls_expect_error(e, GL_NO_ERROR, "glCompressedTexImage2D of glGetCompressedTexImage's bytes");
        gls_mt_init(&mt_a, 16, 8, s3f[f].base);
        mt_a.minf = mt_a.magf = GL_NEAREST;
        s3_model(e, &mt_a, 0, f, img_a, 16, 8);
        gls_tex_params(e, &mt_a);
        s3_quad(e, &mt_a, f * 16, 2, f * 16 + 16, 10, 0, 0, 1, 1, -1, 1, s3_how(e));
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
        gls_tex_params(e, &mt_a);
        s3_quad(e, &mt_a, f * 16, 14, f * 16 + 16, 22, 0, 0, 1, 1, -1, 1, s3_how(e));
    }
    s3_end(e);
    gls_check(e, "each format's level 0 and its copy through glGetCompressedTexImage sampled alike");
}

/* ------------------------------------------------------------ s3tc/getteximage */

/* glGetTexImage of an S3TC level: decoded (the card's decode in gl/, D6:
 * what is sampled), made RGBA by table 6.1 (RGB DXT1's alpha one) and
 * packed under the pack state: GL_RGBA bytes with a row length and skips,
 * GL_RGB at an alignment of 1, GL_LUMINANCE (the group's R) */
static void s_getteximage(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char out[24 * 12 * 4 + 64];
    int f, x, y, k, bad, tol = e->dxt_card ? 0 : 2, pass;
    if (!s3_given(e)) return;
    for (f = 0; f < 4; f++) {
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
        s3_image(f, 16, 8, (unsigned)(90 + f), img_a);
        s3_upload(e, GL_TEXTURE_2D, 0, f, 16, 8, img_a);
        for (pass = 0; pass < 3; pass++) {
            GLenum fmt = pass == 0 ? GL_RGBA : pass == 1 ? GL_RGB : GL_LUMINANCE;
            int nc = pass == 0 ? 4 : pass == 1 ? 3 : 1, rl = pass == 0 ? 20 : 16, sx = pass == 0 ? 2 : 0, sy = pass == 0 ? 1 : 0;
            memset(out, 0x5a, sizeof out);
            g->PixelStorei(GL_PACK_ALIGNMENT, pass == 1 ? 1 : 4);
            g->PixelStorei(GL_PACK_ROW_LENGTH, pass == 0 ? rl : 0);
            g->PixelStorei(GL_PACK_SKIP_PIXELS, sx);
            g->PixelStorei(GL_PACK_SKIP_ROWS, sy);
            g->GetTexImage(GL_TEXTURE_2D, 0, fmt, GL_UNSIGNED_BYTE, out);
            for (y = 0, bad = 0; y < 8; y++)
                for (x = 0; x < 16; x++) {
                    unsigned char t[4];
                    const unsigned char *p = out + ((y + sy) * rl + x + sx) * nc;
                    dxtref_texel(s3f[f].ref, e->dxt_card ? DXTREF_CARD : DXTREF_SPEC, img_a, 16, x, y, t);
                    if (s3f[f].base == MB_RGB) t[3] = 255;
                    for (k = 0; k < nc; k++) {
                        int d = (int)p[k] - (int)t[k];
                        if (d < -tol || d > tol) bad++;
                    }
                }
            /* nothing written before the first group or after the last */
            bad += out[0] != 0x5a && pass == 0;
            bad += out[((7 + sy) * rl + 16 + sx) * nc] != 0x5a;
            gls_say(e, err(e) == GL_NO_ERROR && !bad, s3f[f].name, "glGetTexImage as %s: %d components wrong",
                    pass == 0 ? "GL_RGBA (row length 20, skips 2 and 1)" : pass == 1 ? "GL_RGB (alignment 1)" : "GL_LUMINANCE",
                    bad);
        }
    }
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->PixelStorei(GL_PACK_ROW_LENGTH, 0);
    g->PixelStorei(GL_PACK_SKIP_PIXELS, 0);
    g->PixelStorei(GL_PACK_SKIP_ROWS, 0);
}

/* ------------------------------------------------------------ s3tc/texlevel */

/* glGetTexLevelParameter of S3TC levels (6.1.3): GL_TEXTURE_COMPRESSED,
 * the image size, the internal format as given, the sizes, component
 * resolutions for the base format's components only; an uncompressed
 * level beside them */
static void s_texlevel(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int f, l;
    if (!s3_given(e)) return;
    for (f = 0; f < 4; f++) {
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
        for (l = 0; l < 4; l++) {
            int w = 16 >> l, h = 8 >> l > 0 ? 8 >> l : 1;
            GLint c = -7, sz = -7, ifmt = -7, gw = -7, gh = -7, r = -7, a = -7, lum = -7, b = -7;
            s3_image(f, w, h, (unsigned)l, img_a);
            s3_upload(e, GL_TEXTURE_2D, l, f, w, h, img_a);
            g->GetTexLevelParameteriv(GL_TEXTURE_2D, l, GL_TEXTURE_COMPRESSED, &c);
            g->GetTexLevelParameteriv(GL_TEXTURE_2D, l, GL_TEXTURE_COMPRESSED_IMAGE_SIZE, &sz);
            g->GetTexLevelParameteriv(GL_TEXTURE_2D, l, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
            g->GetTexLevelParameteriv(GL_TEXTURE_2D, l, GL_TEXTURE_WIDTH, &gw);
            g->GetTexLevelParameteriv(GL_TEXTURE_2D, l, GL_TEXTURE_HEIGHT, &gh);
            g->GetTexLevelParameteriv(GL_TEXTURE_2D, l, GL_TEXTURE_RED_SIZE, &r);
            g->GetTexLevelParameteriv(GL_TEXTURE_2D, l, GL_TEXTURE_ALPHA_SIZE, &a);
            g->GetTexLevelParameteriv(GL_TEXTURE_2D, l, GL_TEXTURE_LUMINANCE_SIZE, &lum);
            g->GetTexLevelParameteriv(GL_TEXTURE_2D, l, GL_TEXTURE_BORDER, &b);
            gls_say(e, err(e) == GL_NO_ERROR && c == GL_TRUE && sz == s3_bytes(f, w, h) && ifmt == (GLint)s3f[f].gl &&
                           gw == w && gh == h && r > 0 && (s3f[f].base == MB_RGB ? a == 0 : a > 0) && lum == 0 && b == 0,
                    s3f[f].name, "level %d (%dx%d): compressed %d, %d bytes, format 0x%x, %dx%d, red %d alpha %d "
                    "luminance %d bits, border %d", l, w, h, c, sz, ifmt, gw, gh, r, a, lum, b);
        }
    }
    {
        GLint c = -7, sz = -7;
        g->BindTexture(GL_TEXTURE_2D, 1504);
        g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED, &c);
        gls_say(e, err(e) == GL_NO_ERROR && c == GL_FALSE, "GL_RGBA", "GL_TEXTURE_COMPRESSED %d", c);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE, &sz);
        gls_say(e, err(e) == GL_INVALID_OPERATION && sz == -7, "GL_RGBA",
                "GL_TEXTURE_COMPRESSED_IMAGE_SIZE: GL_INVALID_OPERATION (6.1.3)");
    }
}

/* ------------------------------------------------------------ s3tc/cube */

/* a cube map of 8x8 DXT5 faces, each of blocks of one colour and alpha
 * of its own: a direction to each face's middle samples its colour; one
 * face of another size makes the cube map incomplete (the unit off: the
 * fragment's colour) */
static void s_cube(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const float dir[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    int k, l, b;
    if (!s3_given(e)) return;
    gls_clear_to(e, bg[0], bg[1], bg[2], bg[3]);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    g->BindTexture(GL_TEXTURE_CUBE_MAP_ARB, 1520);
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    for (k = 0; k < 6; k++)
        for (l = 0; l < 4; l++) {
            int n = s3_bytes(3, 8 >> l, 8 >> l) / 16;
            for (b = 0; b < n; b++) {
                unsigned char *p = img_a + b * 16;
                unsigned c = (unsigned)(0x1234 * (k + 1) + 0x0841 * l) & 0xffff;
                memset(p, 0, 16);
                p[0] = p[1] = (unsigned char)(40 * k + 20 + l);     /* alpha a0 == a1: every index that value */
                p[8] = p[10] = (unsigned char)c;
                p[9] = p[11] = (unsigned char)(c >> 8);
            }
            s3_upload(e, GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + (GLenum)k, l, 3, 8 >> l, 8 >> l, img_a);
        }
    g->Enable(GL_TEXTURE_CUBE_MAP_ARB);
    g->Enable(GL_BLEND);
    for (k = 0; k < 6; k++) {
        int x0 = 2 + 10 * k, y0 = 2, x, y;
        unsigned c = (unsigned)(0x1234 * (k + 1)) & 0xffff;
        unsigned char blk[16], t[64];
        double col[4], o[4];
        memset(blk, 0, sizeof blk);     /* level 0's blocks as uploaded above, decoded as the GL judged does */
        blk[0] = blk[1] = (unsigned char)(40 * k + 20);
        blk[8] = blk[10] = (unsigned char)c;
        blk[9] = blk[11] = (unsigned char)(c >> 8);
        dxtref_block(DXTREF_DXT5, e->dxt_card ? DXTREF_CARD : DXTREF_SPEC, blk, t);
        for (x = 0; x < 4; x++) col[x] = t[x] / 255.0;
        g->Begin(GL_QUADS);
        g->TexCoord3f(dir[k][0], dir[k][1], dir[k][2]);
        gls_vtx(e, x0, y0); gls_vtx(e, x0 + 8, y0); gls_vtx(e, x0 + 8, y0 + 8); gls_vtx(e, x0, y0 + 8);
        g->End();
        gls_m_over(e, col, bg, o);
        for (y = y0; y < y0 + 8; y++)
            for (x = x0; x < x0 + 8; x++) gls_m_set(e, x, y, o, 2);   /* blended: within the blend's rounding */
    }
    /* incomplete: face -Z's level 0 of another size; the fragment's white */
    s3_upload(e, GL_TEXTURE_CUBE_MAP_NEGATIVE_Z_ARB, 0, 3, 4, 4, img_a);
    g->Disable(GL_BLEND);
    g->Begin(GL_QUADS);
    g->TexCoord3f(0, 0, -1);
    gls_vtx(e, 2, 20); gls_vtx(e, 10, 20); gls_vtx(e, 10, 28); gls_vtx(e, 2, 28);
    g->End();
    gls_m_rect(e, 2, 20, 10, 28, white);
    g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    gls_expect_error(e, GL_NO_ERROR, "the cube map drawn");
    gls_check(e, "a DXT5 cube map: each face sampled through its direction; incomplete with one face of another size");
}

/* ------------------------------------------------------------ s3tc/proxy */

/* the 2D and cube-map proxies take the S3TC formats: a level recorded
 * compressed with its format, one too large zeroed without an error, the
 * image size not asked of a proxy (6.1.3) */
static void s_proxy(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint w = -7, c = -7, ifmt = -7, sz = -7;
    if (!s3_given(e)) return;
    g->CompressedTexImage2D(GL_PROXY_TEXTURE_2D, 0, s3f[2].gl, 64, 32, 0, s3_bytes(2, 64, 32), NULL);
    g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
    g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED, &c);
    g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
    gls_say(e, err(e) == GL_NO_ERROR && w == 64 && c == GL_TRUE && ifmt == (GLint)s3f[2].gl, "GL_PROXY_TEXTURE_2D, DXT3 64x32",
            "width %d, compressed %d, format 0x%x", w, c, ifmt);
    g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE, &sz);
    gls_say(e, err(e) == GL_INVALID_OPERATION && sz == -7, "GL_TEXTURE_COMPRESSED_IMAGE_SIZE of a proxy",
            "GL_INVALID_OPERATION");
    w = -7;
    g->CompressedTexImage2D(GL_PROXY_TEXTURE_2D, 0, s3f[0].gl, 65536, 4, 0, s3_bytes(0, 65536, 4), NULL);
    g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
    gls_say(e, err(e) == GL_NO_ERROR && w == 0, "GL_PROXY_TEXTURE_2D, RGB DXT1 65536x4", "zeroed: width %d", w);
    w = -7;
    g->CompressedTexImage2D(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, s3f[3].gl, 16, 16, 0, s3_bytes(3, 16, 16), NULL);
    g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, GL_TEXTURE_WIDTH, &w);
    g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, GL_TEXTURE_COMPRESSED, &c);
    gls_say(e, err(e) == GL_NO_ERROR && w == 16 && c == GL_TRUE, "GL_PROXY_TEXTURE_CUBE_MAP, DXT5 16x16",
            "width %d, compressed %d", w, c);
}

/* ------------------------------------------------------------ s3tc/errors */

/* the extension's errors and 3.8.3's: S3TC in the 1D and 3D commands
 * (GL_INVALID_ENUM), a border (GL_INVALID_OPERATION), an imageSize not the
 * blocks' (GL_INVALID_VALUE: Unreal Tournament's w * h / 2 for a 2x2 DXT1
 * level), sub-images off the block grid or of another format or of no
 * level (GL_INVALID_OPERATION), a generic format (GL_INVALID_ENUM), the
 * compressed read-back of an uncompressed level (GL_INVALID_OPERATION) */
static void s_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLenum r;
    if (!s3_given(e)) return;
    s3_image(3, 16, 16, 7, img_a);
    g->BindTexture(GL_TEXTURE_2D, 1500);
    s3_upload(e, GL_TEXTURE_2D, 0, 3, 16, 16, img_a);
    gls_expect_error(e, GL_NO_ERROR, "a 16x16 DXT5 level");
    g->CompressedTexImage1D(GL_TEXTURE_1D, 0, s3f[0].gl, 16, 0, 32, img_a);
    gls_expect_error(e, GL_INVALID_ENUM, "glCompressedTexImage1D of RGB DXT1");
    if (g->CompressedTexImage3D) {
        g->CompressedTexImage3D(GL_TEXTURE_3D, 0, s3f[3].gl, 4, 4, 4, 0, 64, img_a);
        gls_expect_error(e, GL_INVALID_ENUM, "glCompressedTexImage3D of DXT5");
    }
    g->CompressedTexSubImage1D(GL_TEXTURE_1D, 0, 0, 4, s3f[0].gl, 8, img_a);
    r = err(e);
    gls_say(e, r == GL_INVALID_ENUM || r == GL_INVALID_OPERATION, "glCompressedTexSubImage1D of RGB DXT1",
            "glGetError %x (GL_INVALID_ENUM, or no level: GL_INVALID_OPERATION)", r);
    g->CompressedTexImage2D(GL_TEXTURE_2D, 0, s3f[3].gl, 16, 16, 1, s3_bytes(3, 16, 16), img_a);
    gls_expect_error(e, GL_INVALID_OPERATION, "a border of 1");
    g->CompressedTexImage2D(GL_TEXTURE_2D, 0, s3f[3].gl, 16, 16, 0, s3_bytes(3, 16, 16) - 1, img_a);
    gls_expect_error(e, GL_INVALID_VALUE, "an imageSize one short");
    g->CompressedTexImage2D(GL_TEXTURE_2D, 1, s3f[0].gl, 2, 2, 0, 2, img_a);
    gls_expect_error(e, GL_INVALID_VALUE, "a 2x2 RGB DXT1 level with an imageSize of w * h / 2 (one block is 8 bytes)");
    g->CompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA, 16, 16, 0, 256, img_a);
    gls_expect_error(e, GL_INVALID_ENUM, "the generic GL_COMPRESSED_RGBA (3.8.3)");
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 4, 2, 4, 4, s3f[3].gl, 16, img_a);
    gls_expect_error(e, GL_INVALID_OPERATION, "a sub-image at y 2");
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 4, 4, 8, 3, s3f[3].gl, 32, img_a);
    gls_expect_error(e, GL_INVALID_OPERATION, "a sub-image 3 high short of the edge");
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, s3f[1].gl, 8, img_a);
    gls_expect_error(e, GL_INVALID_OPERATION, "RGBA DXT1 into a DXT5 level");
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 3, 0, 0, 2, 2, s3f[3].gl, 16, img_a);
    gls_expect_error(e, GL_INVALID_OPERATION, "a sub-image of a level not defined");
    g->BindTexture(GL_TEXTURE_2D, 1501);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, s3f[3].gl, 16, img_a);
    gls_expect_error(e, GL_INVALID_OPERATION, "DXT5 into a GL_RGBA level");
    memset(img_c, 0x5a, 32);
    g->GetCompressedTexImage(GL_TEXTURE_2D, 0, img_c);
    gls_say(e, err(e) == GL_INVALID_OPERATION && img_c[0] == 0x5a, "glGetCompressedTexImage of GL_RGBA",
            "GL_INVALID_OPERATION, nothing written");
    /* the DXT5 level as it was */
    memset(img_c, 0, 32);
    g->BindTexture(GL_TEXTURE_2D, 1500);
    g->GetCompressedTexImage(GL_TEXTURE_2D, 0, img_b);
    gls_say(e, err(e) == GL_NO_ERROR && !memcmp(img_a, img_b, (size_t)s3_bytes(3, 16, 16)), "the DXT5 level",
            "unchanged by the errors");
}

/* ------------------------------------------------------------ s3tc/filter */

/* linear filtering across block edges with the card's weights (scenes.c's
 * model): a 16x16 RGB DXT1 level magnified 2:1 half a texel off, and a
 * DXT5 chain under GL_LINEAR_MIPMAP_NEAREST at level of detail 1, a
 * quarter texel off */
static void s_filter(struct gls *e)
{
    int l;
    if (!s3_given(e)) return;
    s3_begin(e);
    e->gl.BindTexture(GL_TEXTURE_2D, 1500);
    s3_image(0, 16, 16, 31, img_a);
    s3_upload(e, GL_TEXTURE_2D, 0, 0, 16, 16, img_a);
    gls_mt_init(&mt_a, 16, 16, MB_RGB);
    mt_a.minf = GL_LINEAR;
    mt_a.magf = GL_LINEAR;
    s3_model(e, &mt_a, 0, 0, img_a, 16, 16);
    gls_tex_params(e, &mt_a);
    s3_quad(e, &mt_a, 1, 1, 33, 33, 0.5 / 16, 0.5 / 16, 16.5 / 16, 16.5 / 16, -1, 0, 2);
    e->gl.BindTexture(GL_TEXTURE_2D, 1501);
    gls_mt_init(&mt_b, 16, 16, MB_RGBA);
    mt_b.nlvl = 5;
    mt_b.minf = GL_LINEAR_MIPMAP_NEAREST;
    mt_b.magf = GL_LINEAR;
    for (l = 0; l < 5; l++) {
        s3_image(3, 16 >> l, 16 >> l, (unsigned)(32 + l), img_a);
        s3_upload(e, GL_TEXTURE_2D, l, 3, 16 >> l, 16 >> l, img_a);
        s3_model(e, &mt_b, l, 3, img_a, 16 >> l, 16 >> l);
    }
    gls_tex_params(e, &mt_b);
    s3_quad(e, &mt_b, 40, 2, 48, 10, 0.25 / 8, 0.25 / 8, 8.25 / 8, 8.25 / 8, 1, 0, 2);
    s3_quad(e, &mt_b, 40, 14, 48, 22, 0.25 / 8, 0.25 / 8, 8.25 / 8, 8.25 / 8, 1, 1, 2);
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the filtered quads drawn");
    gls_check(e, "GL_LINEAR across block edges: RGB DXT1 magnified, a DXT5 chain at level of detail 1");
}

/* ------------------------------------------------------------ s3tc/border */

/* GL_CLAMP_TO_BORDER on S3TC textures (GL 1.3 3.8.7: the border colour as
 * the base format makes it, RGB DXT1's alpha one), and GL_CLAMP under
 * GL_LINEAR (the edge's texels; the border blended in under GlClampSpec,
 * gls.clamp_spec) */
static void s_border(struct gls *e)
{
    static const GLfloat bc[4] = { 0.25f, 0.625f, 0.875f, 0.375f };
    int f, k, pass;
    if (!s3_given(e)) return;
    s3_begin(e);
    for (f = 0; f < 4; f++)
        for (pass = 0; pass < 2; pass++) {
            int x = 2 + f * 16, y = 2 + pass * 20;
            double c0 = pass ? -0.45 : -0.5;
            e->gl.BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
            s3_image(f, 4, 4, (unsigned)(20 + f), img_a);
            s3_upload(e, GL_TEXTURE_2D, 0, f, 4, 4, img_a);
            gls_mt_init(&mt_a, 4, 4, s3f[f].base);
            mt_a.minf = mt_a.magf = pass ? GL_LINEAR : GL_NEAREST;
            mt_a.ws = mt_a.wt = pass ? GL_CLAMP : GL_CLAMP_TO_BORDER;
            for (k = 0; k < 4; k++) mt_a.border[k] = bc[k];
            if (s3f[f].base == MB_RGB) mt_a.border[3] = 1.0;
            s3_model(e, &mt_a, 0, f, img_a, 4, 4);
            gls_tex_params(e, &mt_a);
            s3_quad(e, &mt_a, x, y, x + 8, y + 8, c0, c0, c0 + 2, c0 + 2, -1, 0, pass ? 2 : s3_how(e));
            s3_quad(e, &mt_a, x, y + 10, x + 8, y + 18, c0, c0, c0 + 2, c0 + 2, -1, 1, pass ? 2 : s3_how(e));
        }
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the clamped quads drawn");
    gls_check(e, "GL_CLAMP_TO_BORDER (NEAREST) and GL_CLAMP (LINEAR) on the four formats");
}

/* ------------------------------------------------------------ s3tc/list */

/* glCompressedTexImage2D and glCompressedTexSubImage2D compiled into a
 * list (their data copied at compile time, 5.4) define and change the
 * level only when the list runs */
static void s_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint wd = -7;
    if (!s3_given(e)) return;
    s3_begin(e);
    g->BindTexture(GL_TEXTURE_2D, 1500);
    s3_image(3, 8, 8, 44, img_a);
    s3_image(3, 4, 4, 45, img_b);
    g->NewList(1500, GL_COMPILE);
    s3_upload(e, GL_TEXTURE_2D, 0, 3, 8, 8, img_a);
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 4, 0, 4, 4, s3f[3].gl, 16, img_b);
    g->EndList();
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &wd);
    gls_say(e, err(e) == GL_NO_ERROR && wd == 0, "compiled", "the level not defined before the list runs (width %d)", wd);
    memcpy(img_c, img_b, 16);
    memset(img_b, 0, 16);                /* the list keeps its own copy */
    g->CallList(1500);
    g->DeleteLists(1500, 1);
    memcpy(img_a + 16, img_c, 16);      /* block (1, 0) */
    gls_mt_init(&mt_a, 8, 8, MB_RGBA);
    mt_a.minf = mt_a.magf = GL_NEAREST;
    s3_model(e, &mt_a, 0, 3, img_a, 8, 8);
    gls_tex_params(e, &mt_a);
    s3_quad(e, &mt_a, 2, 2, 18, 18, 0, 0, 1, 1, -1, 1, s3_how(e));
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the list run");
    gls_check(e, "a DXT5 image and a sub-image from a list");
}

/* ------------------------------------------------------------ s3tc/mixed */

/* a DXT1 level 0 with GL_RGBA levels 1 and 2: not one storage, so not
 * complete under a mipmapping filter (3.8.10: the levels' internal formats
 * differ): the unit off, the fragment's colour; complete again under
 * GL_NEAREST (level 0 alone) */
static void s_mixed(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double grey[4] = { 160 / 255.0, 96 / 255.0, 64 / 255.0, 1 };
    if (!s3_given(e)) return;
    s3_begin(e);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Color4ub(160, 96, 64, 255);
    g->BindTexture(GL_TEXTURE_2D, 1500);
    s3_image(1, 4, 4, 9, img_a);
    s3_upload(e, GL_TEXTURE_2D, 0, 1, 4, 4, img_a);
    memset(img_b, 255, 16);
    g->TexImage2D(GL_TEXTURE_2D, 1, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_b);
    g->TexImage2D(GL_TEXTURE_2D, 2, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_b);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gls_tquad(e, 2, 2, 10, 10, 0, 0, 1, 1);
    gls_m_rect(e, 2, 2, 10, 10, grey);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Color4f(1, 1, 1, 1);
    gls_mt_init(&mt_a, 4, 4, MB_RGBA);
    mt_a.minf = mt_a.magf = GL_NEAREST;
    s3_model(e, &mt_a, 0, 1, img_a, 4, 4);
    s3_quad(e, &mt_a, 14, 2, 22, 10, 0, 0, 1, 1, -1, 1, s3_how(e));
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the mixed chain drawn");
    gls_check(e, "an RGBA DXT1 level 0 with GL_RGBA levels: incomplete when mipmapped, level 0 alone under GL_NEAREST");
}

/* ------------------------------------------------------------ s3tc/big */

/* a 4096x4096 RGB DXT1 texture (8 MiB) made without data, its corners
 * and middle written by sub-images, each sampled texel for pixel */
static void s_big(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int at[5][2] = { { 0, 0 }, { 4088, 0 }, { 0, 4088 }, { 4088, 4088 }, { 2048, 2048 } };
    GLint max = 0;
    int k;
    if (!s3_given(e)) return;
    g->GetIntegerv(GL_MAX_TEXTURE_SIZE, &max);
    if (max < 4096) {
        gls_note(e, "not offered: GL_MAX_TEXTURE_SIZE %d", max);
        return;
    }
    s3_begin(e);
    g->BindTexture(GL_TEXTURE_2D, 1500);
    g->CompressedTexImage2D(GL_TEXTURE_2D, 0, s3f[0].gl, 4096, 4096, 0, s3_bytes(0, 4096, 4096), NULL);
    gls_expect_error(e, GL_NO_ERROR, "glCompressedTexImage2D of 4096x4096 RGB DXT1 without data");
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    for (k = 0; k < 5; k++) {
        int x = 2 + 10 * k;
        s3_image(0, 8, 8, (unsigned)(100 + k), img_a);
        g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, at[k][0], at[k][1], 8, 8, s3f[0].gl, 32, img_a);
        gls_mt_init(&mt_a, 8, 8, MB_RGB);
        mt_a.minf = mt_a.magf = GL_NEAREST;
        s3_model(e, &mt_a, 0, 0, img_a, 8, 8);
        gls_tquad(e, x, 2, x + 8, 10, at[k][0] / 4096.0, at[k][1] / 4096.0, (at[k][0] + 8) / 4096.0, (at[k][1] + 8) / 4096.0);
        gls_m_tquad(e, &mt_a, x, 2, x + 8, 10, 0, 0, 1, 1, -1, GL_REPLACE, white, zero, NULL, s3_how(e));
    }
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the corners drawn");
    gls_check(e, "4096x4096 RGB DXT1: corners and middle sampled texel for pixel");
    {
        GLuint t = 1500;
        g->DeleteTextures(1, &t);
    }
}

/* ------------------------------------------------------------ s3tc/arb-names */

/* GL_ARB_texture_compression's seven entries do what the core ones do: an
 * image, a sub-image and the read-back through the ARB names, drawn; S3TC
 * in the 1D and 3D ones GL_INVALID_ENUM */
static void s_arb_names(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int ok;
    if (!g->CompressedTexImage2DARB || !g->CompressedTexSubImage2DARB || !g->GetCompressedTexImageARB ||
        !g->CompressedTexImage1DARB || !g->CompressedTexImage3DARB || !g->CompressedTexSubImage1DARB ||
        !g->CompressedTexSubImage3DARB) {
        if (ext_named(e, "GL_ARB_texture_compression"))
            gls_say(e, 0, "GL_ARB_texture_compression", "reported, yet an entry is not given");
        else
            gls_note(e, "not offered: GL_ARB_texture_compression");
        return;
    }
    if (!s3_given(e)) return;
    s3_begin(e);
    g->BindTexture(GL_TEXTURE_2D, 1500);
    s3_image(2, 8, 8, 12, img_a);
    s3_image(2, 4, 4, 13, img_b);
    g->CompressedTexImage2DARB(GL_TEXTURE_2D, 0, s3f[2].gl, 8, 8, 0, s3_bytes(2, 8, 8), img_a);
    g->CompressedTexSubImage2DARB(GL_TEXTURE_2D, 0, 4, 4, 4, 4, s3f[2].gl, 16, img_b);
    gls_expect_error(e, GL_NO_ERROR, "glCompressedTexImage2DARB, glCompressedTexSubImage2DARB");
    memcpy(img_a + 3 * 16, img_b, 16);  /* block (1, 1) */
    memset(img_c, 0x5a, 80);
    g->GetCompressedTexImageARB(GL_TEXTURE_2D, 0, img_c);
    ok = err(e) == GL_NO_ERROR && !memcmp(img_c, img_a, 64) && img_c[64] == 0x5a;
    gls_say(e, ok, "glGetCompressedTexImageARB", "the level's 64 bytes");
    g->CompressedTexImage1DARB(GL_TEXTURE_1D, 0, s3f[2].gl, 4, 0, 16, img_a);
    gls_expect_error(e, GL_INVALID_ENUM, "glCompressedTexImage1DARB of DXT3");
    g->CompressedTexSubImage3DARB(GL_TEXTURE_3D, 0, 0, 0, 0, 4, 4, 1, s3f[2].gl, 16, img_a);
    {
        GLenum r = err(e);
        gls_say(e, r == GL_INVALID_ENUM || r == GL_INVALID_OPERATION, "glCompressedTexSubImage3DARB of DXT3",
                "glGetError %x (GL_INVALID_ENUM, or no level: GL_INVALID_OPERATION)", r);
    }
    gls_mt_init(&mt_a, 8, 8, MB_RGBA);
    mt_a.minf = mt_a.magf = GL_NEAREST;
    s3_model(e, &mt_a, 0, 2, img_a, 8, 8);
    gls_tex_params(e, &mt_a);
    s3_quad(e, &mt_a, 2, 2, 18, 18, 0, 0, 1, 1, -1, 1, s3_how(e));
    s3_end(e);
    gls_check(e, "a DXT3 image through the ARB names");
}

/* ------------------------------------------------------------ WP3: images the GL encodes */

/* The encoding scenes judge an encoded level two ways: its blocks
 * (glGetCompressedTexImage) decoded by the model's decoder against the
 * image GL was given, by the bounds every encoder of the time meets (the
 * plan's section 5: a block of one colour, or of two, whose channels are
 * 5- and 6-bit values exactly; any other block of one colour within
 * enc_tol_solid; the rest by its mean squared error; RGBA DXT1's alpha by
 * the 0.5 threshold, DXT3's within a step, DXT5's within the block's range
 * a seventh or a thirteenth); and the texture drawn, against those decoded
 * blocks. gl-ref runs Mesa's encoder (libtxc_dxtn: DXT3's alpha truncated,
 * its DXT5 alpha and colour search coarser), so its bounds are wider; gl/
 * meets the narrow ones (gls.dxt_card) */

static unsigned char enc_src[16 * 16 * 4], enc_cl[16 * 16 * 4], enc_eff[16 * 16 * 4], enc_blk[16 * 16 * 2],
    enc_dec[16 * 16 * 4];

static int enc_x5(int v) { int q = v >> 3; return ((q << 3) | (q >> 2)) == v; }
static int enc_x6(int v) { int q = v >> 2; return ((q << 2) | (q >> 4)) == v; }
static int enc_exact(const unsigned char *p) { return enc_x5(p[0]) && enc_x6(p[1]) && enc_x5(p[2]); }

/* the 16 x 16 RGBA test image: block row 0 one colour a block (exact 5/6/5
 * values in blocks 0, 1, 3; block 2 not), row 1 two exact colours a block
 * in a checkerboard of 2 x 2 texels, both opaque; row 2 a ramp across in
 * each channel, alpha 17 x, 17 steps of DXT3's; row 3 a diagonal blend,
 * alpha from 0 to 255 down and across (some below 128) */
static void enc_image(unsigned seed)
{
    static const unsigned char solid[4][3] = { { 255, 255, 255 }, { 165, 40, 24 }, { 100, 150, 200 }, { 74, 203, 247 } };
    static const unsigned char two[4][2][3] = {
        { { 0, 0, 0 }, { 255, 255, 255 } }, { { 255, 0, 0 }, { 0, 130, 255 } },
        { { 66, 186, 156 }, { 222, 20, 8 } }, { { 33, 255, 132 }, { 0, 0, 255 } },
    };
    int x, y;
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            unsigned char *p = enc_src + (y * 16 + x) * 4;
            int b = x >> 2, k;
            switch (y >> 2) {
            case 0: for (k = 0; k < 3; k++) p[k] = solid[(b + (int)seed) & 3][k]; p[3] = 255; break;
            case 1: for (k = 0; k < 3; k++) p[k] = two[(b + (int)seed) & 3][((x >> 1) + (y >> 1)) & 1][k]; p[3] = 255; break;
            case 2:
                p[0] = (unsigned char)(x * 17);
                p[1] = (unsigned char)(255 - x * 13 - (int)seed);
                p[2] = (unsigned char)(40 + x * 9 + y);
                p[3] = (unsigned char)(x * 17);
                break;
            default:
                p[0] = (unsigned char)(x * 8 + y * 7 + (int)seed * 3);
                p[1] = (unsigned char)(200 - x * 5 - y * 6);
                p[2] = (unsigned char)(30 + (x + y) * 6);
                p[3] = (unsigned char)((x * 13 + (y - 12) * 40) & 255);
                break;
            }
        }
}

/* the client images: their format, type and name, made from enc_src into
 * enc_cl; enc_eff the RGBA the GL takes from them (3.6.4, 3.8.1: luminance
 * into R, G and B, alpha one where it is missing; the packed fields widened
 * by c / (2^N - 1)) */
static const struct { GLenum fmt, type; int core; const char *name; } enc_cls[7] = {
    { GL_RGBA, GL_UNSIGNED_BYTE, 11, "RGBA bytes" },
    { GL_BGRA_EXT, GL_UNSIGNED_BYTE, 12, "BGRA bytes" },
    { GL_RGB, GL_UNSIGNED_BYTE, 11, "RGB bytes" },
    { GL_LUMINANCE, GL_UNSIGNED_BYTE, 11, "LUMINANCE bytes" },
    { GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, 11, "LUMINANCE_ALPHA bytes" },
    { GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, 12, "RGBA 4_4_4_4" },
    { GL_RGB, GL_UNSIGNED_SHORT_5_6_5, 12, "RGB 5_6_5" },
};

static void enc_client(int c)
{
    int i;
    for (i = 0; i < 256; i++) {
        const unsigned char *s = enc_src + i * 4;
        unsigned char *o = enc_eff + i * 4;
        unsigned v;
        switch (c) {
        case 0: memcpy(enc_cl + i * 4, s, 4); memcpy(o, s, 4); break;
        case 1:
            enc_cl[i * 4] = s[2]; enc_cl[i * 4 + 1] = s[1]; enc_cl[i * 4 + 2] = s[0]; enc_cl[i * 4 + 3] = s[3];
            memcpy(o, s, 4);
            break;
        case 2: memcpy(enc_cl + i * 3, s, 3); memcpy(o, s, 3); o[3] = 255; break;
        case 3: enc_cl[i] = s[0]; o[0] = o[1] = o[2] = s[0]; o[3] = 255; break;
        case 4: enc_cl[i * 2] = s[0]; enc_cl[i * 2 + 1] = s[3]; o[0] = o[1] = o[2] = s[0]; o[3] = s[3]; break;
        case 5:
            v = (unsigned)(s[0] >> 4) << 12 | (unsigned)(s[1] >> 4) << 8 | (unsigned)(s[2] >> 4) << 4 | (unsigned)(s[3] >> 4);
            enc_cl[i * 2] = (unsigned char)v;       /* the host's order: little-endian on every runner */
            enc_cl[i * 2 + 1] = (unsigned char)(v >> 8);
            o[0] = (unsigned char)((s[0] >> 4) * 17); o[1] = (unsigned char)((s[1] >> 4) * 17);
            o[2] = (unsigned char)((s[2] >> 4) * 17); o[3] = (unsigned char)((s[3] >> 4) * 17);
            break;
        default:
            v = (unsigned)(s[0] >> 3) << 11 | (unsigned)(s[1] >> 2) << 5 | (unsigned)(s[2] >> 3);
            enc_cl[i * 2] = (unsigned char)v;
            enc_cl[i * 2 + 1] = (unsigned char)(v >> 8);
            o[0] = (unsigned char)(((s[0] >> 3) * 510 + 31) / 62);
            o[1] = (unsigned char)(((s[1] >> 2) * 510 + 63) / 126);
            o[2] = (unsigned char)(((s[2] >> 3) * 510 + 31) / 62);
            o[3] = 255;
            break;
        }
    }
}

static int enc_abs(int v) { return v < 0 ? -v : v; }

/* The w x h level just encoded from enc_eff (rows of 16 texels) in format
 * f: its blocks read back into enc_blk and decoded into enc_dec, each
 * judged by the bounds above; one gls_say. `fuzz` widens the exact checks
 * by the client's own rounding (the packed fields: Mesa widens 5 and 6
 * bits by replicating them, gl-ref's known packed/ differences) */
static void enc_judge(struct gls *e, int f, int w, int h, int fuzz, const char *what)
{
    const struct gls_gl *g = &e->gl;
    int card = e->dxt_card, tol_x = (card ? 0 : 1) + fuzz, tol_s = card ? 4 : 8, n = s3_bytes(f, w, h);
    int bx, by, x, y, k, bad_x = 0, bad_s = 0, bad_a = 0, cnt = 0;
    double sum = 0, mse, bound = card ? 30.0 : 60.0;
    GLint size = -7;
    memset(enc_blk, 0x5a, sizeof enc_blk);
    g->GetCompressedTexImage(GL_TEXTURE_2D, 0, enc_blk);
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE, &size);
    if (err(e) != GL_NO_ERROR || size != n) {
        gls_say(e, 0, s3f[f].name, "%s: glGetCompressedTexImage: an error or %d bytes for %d", what, size, n);
        return;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            dxtref_texel(s3f[f].ref, card ? DXTREF_CARD : DXTREF_SPEC, enc_blk, w, x, y, enc_dec + (y * 16 + x) * 4);
    for (by = 0; by < h; by += 4)
        for (bx = 0; bx < w; bx += 4) {
            /* the block's colours, its opaque texels' only in RGBA DXT1; one, two or more */
            int nc = 0, ex = 1, amin = 255, amax = 0, bw = w - bx < 4 ? w - bx : 4, bh = h - by < 4 ? h - by : 4;
            const unsigned char *col[2] = { NULL, NULL };
            for (y = by; y < by + bh; y++)
                for (x = bx; x < bx + bw; x++) {
                    const unsigned char *s = enc_eff + (y * 16 + x) * 4;
                    if (s[3] < amin) amin = s[3];
                    if (s[3] > amax) amax = s[3];
                    if ((f == 1 && s[3] < 128) || nc > 2) continue;
                    for (k = 0; k < nc && memcmp(col[k], s, 3); k++) {
                    }
                    if (k == nc) {
                        if (nc < 2) col[nc] = s;
                        nc++;
                    }
                }
            for (k = 0; k < nc && k < 2; k++) ex &= enc_exact(col[k]);
            for (y = by; y < by + bh; y++)
                for (x = bx; x < bx + bw; x++) {
                    const unsigned char *s = enc_eff + (y * 16 + x) * 4, *d = enc_dec + (y * 16 + x) * 4;
                    int da = enc_abs((int)d[3] - (int)s[3]);
                    /* alpha */
                    if (s3f[f].base == MB_RGB) bad_a += d[3] != 255;
                    else if (f == 1) bad_a += d[3] != (s[3] < 128 ? 0 : 255);
                    else if (f == 2) bad_a += da > (card ? 8 : 15);
                    else bad_a += da > (amax - amin) / (card ? 13 : 7) + (card ? 1 : 2);
                    if (f == 1 && s[3] < 128) {
                        bad_a += d[0] || d[1] || d[2];      /* transparent black */
                        continue;
                    }
                    for (k = 0; k < 3; k++) {
                        int dk = enc_abs((int)d[k] - (int)s[k]);
                        if (nc <= 2 && ex) bad_x += dk > tol_x;
                        else if (nc == 1) bad_s += dk > tol_s;
                        else {
                            sum += (double)dk * dk;
                            cnt++;
                        }
                    }
                }
        }
    mse = cnt ? sum / cnt : 0;
    gls_say(e, !bad_x && !bad_s && !bad_a && mse <= bound, s3f[f].name,
            "%s %dx%d: %d components off in exact blocks, %d in one-colour blocks, %d alphas off, the rest's mean "
            "squared error %d/100 (bound %d)", what, w, h, bad_x, bad_s, bad_a, (int)(mse * 100), (int)bound);
}

/* ------------------------------------------------------------ s3tc/encode */

/* glTexImage2D of uncompressed images into each S3TC format (D1): the
 * client's RGBA, BGRA, RGB, luminance, luminance-alpha bytes and two packed
 * types, each judged by enc_judge; the RGBA images drawn 1:1 against their
 * decoded blocks, replaced and blended */
static void s_encode(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int f, c;
    if (!s3_given(e)) return;
    s3_begin(e);
    for (f = 0; f < 4; f++) {
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
        for (c = 6; c >= 0; c--) {
            if (enc_cls[c].core > e->core) continue;
            enc_image((unsigned)(f + c));
            enc_client(c);
            g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
            g->TexImage2D(GL_TEXTURE_2D, 0, (GLint)s3f[f].gl, 16, 16, 0, enc_cls[c].fmt, enc_cls[c].type, enc_cl);
            g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
            gls_expect_error(e, GL_NO_ERROR, enc_cls[c].name);
            enc_judge(e, f, 16, 16, c >= 5 ? 1 : 0, enc_cls[c].name);
        }
        /* the last: RGBA bytes, drawn */
        gls_mt_init(&mt_a, 16, 16, s3f[f].base);
        mt_a.minf = mt_a.magf = GL_NEAREST;
        s3_model(e, &mt_a, 0, f, enc_blk, 16, 16);
        gls_tex_params(e, &mt_a);
        s3_quad(e, &mt_a, f * 16, 2, f * 16 + 16, 18, 0, 0, 1, 1, -1, 0, s3_how(e));
        s3_quad(e, &mt_a, f * 16, 22, f * 16 + 16, 38, 0, 0, 1, 1, -1, 1, s3_how(e));
    }
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the encoded textures drawn");
    gls_check(e, "the four formats encoded from RGBA bytes, drawn 1:1 replaced and blended");
}

/* ------------------------------------------------------------ s3tc/encode-levels */

/* chains 16 x 16 to 1 x 1 given level by level by glTexImage2D (as the
 * Quake III-engine games give theirs; the 2 x 2 and 1 x 1 levels partial
 * blocks), each level one exact colour of its own: every texel exact; drawn
 * at each level's size (GL_NEAREST_MIPMAP_NEAREST), then the 2 x 2 and
 * 1 x 1 levels under GL_LINEAR_MIPMAP_NEAREST (filtering within the last
 * levels' partial blocks, the plan's T7) */
static void s_encode_levels(struct gls *e)
{
    static const unsigned char col[5][4] = {
        { 255, 0, 0, 255 }, { 0, 130, 255, 64 }, { 165, 255, 24, 255 }, { 74, 40, 247, 0 }, { 255, 255, 255, 200 },
    };
    const struct gls_gl *g = &e->gl;
    int f, l, i, bad;
    if (!s3_given(e)) return;
    s3_begin(e);
    for (f = 0; f < 4; f++) {
        int x = (f & 1) * 32, y = (f >> 1) * 22 + 2, x0 = x;
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
        gls_mt_init(&mt_a, 16, 16, s3f[f].base);
        mt_a.nlvl = 5;
        mt_a.minf = GL_NEAREST_MIPMAP_NEAREST;
        mt_a.magf = GL_NEAREST;
        for (l = 0, bad = 0; l < 5; l++) {
            int n = 16 >> l;
            unsigned char a = (unsigned char)(f == 1 ? 255 : col[l][3]);     /* RGBA DXT1: opaque */
            for (i = 0; i < n * n; i++) {
                memcpy(enc_cl + i * 4, col[l], 3);
                enc_cl[i * 4 + 3] = a;
            }
            g->TexImage2D(GL_TEXTURE_2D, l, (GLint)s3f[f].gl, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
            memset(enc_blk, 0, sizeof enc_blk);
            g->GetCompressedTexImage(GL_TEXTURE_2D, l, enc_blk);
            s3_model(e, &mt_a, l, f, enc_blk, n, n);
            for (i = 0; i < n * n; i++) {
                const unsigned char *d = &mt_a.tx[l][i * 4];
                int k, tol = e->dxt_card ? 0 : 1;
                for (k = 0; k < 4; k++) {
                    int want = k < 3 ? col[l][k] : s3f[f].base == MB_RGB ? 255 : f == 2 ? (a + 8) / 17 * 17 : a;
                    if (k == 3 && f == 2 && !e->dxt_card) want = a >> 4 << 4 | a >> 4;     /* libtxc_dxtn truncates */
                    bad += enc_abs((int)d[k] - want) > tol;
                }
            }
        }
        gls_say(e, err(e) == GL_NO_ERROR && !bad, s3f[f].name, "a chain to 1x1 encoded level by level: %d components "
                "off the levels' colours", bad);
        gls_tex_params(e, &mt_a);
        for (l = 0; l < 5; l++) {
            int n = 16 >> l;
            s3_quad(e, &mt_a, x, y, x + n, y + n, 0, 0, 1, 1, (double)l, 1, s3_how(e));
            x += n;
        }
        /* the last two levels filtered: lambda 3 and 4 */
        mt_a.minf = GL_LINEAR_MIPMAP_NEAREST;
        mt_a.magf = GL_LINEAR;
        gls_tex_params(e, &mt_a);
        s3_quad(e, &mt_a, x0, y + 17, x0 + 2, y + 19, 0, 0, 1, 1, 3, 1, 2);
        s3_quad(e, &mt_a, x0 + 4, y + 17, x0 + 5, y + 18, 0, 0, 1, 1, 4, 1, 2);
    }
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the chains drawn");
    gls_check(e, "chains of the four formats encoded to 1x1, drawn at each level's size and filtered at the last two");
}

/* ------------------------------------------------------------ s3tc/encode-sub */

/* glTexSubImage2D into an encoded 16 x 16 level (the extension's amendment
 * of 3.8.2): whole blocks at block offsets, the right column of blocks;
 * every block outside the rectangles kept byte for byte, those inside the
 * blocks the rectangle's image has as a level of its own (judged by
 * enc_judge); the block rule's errors (an offset of 1, sizes short of
 * the edge away from (0, 0)) change nothing; at (0, 0) any size is taken
 * (only an offset not 0 makes a size short of the edge an error) */
static void s_encode_sub(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char before[16 * 16];
    static const struct { int x, y, w, h; } r[3] = { { 4, 4, 4, 4 }, { 8, 12, 8, 4 }, { 12, 0, 4, 16 } };
    int f, k, bx, by, kept, n;
    if (!s3_given(e)) return;
    s3_begin(e);
    for (f = 0; f < 4; f++) {
        int bb = s3f[f].bytes;
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
        enc_image((unsigned)f);
        enc_client(0);
        g->TexImage2D(GL_TEXTURE_2D, 0, (GLint)s3f[f].gl, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
        g->GetCompressedTexImage(GL_TEXTURE_2D, 0, before);
        /* the errors first: the level as it was */
        g->TexSubImage2D(GL_TEXTURE_2D, 0, 1, 1, 3, 3, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
        gls_expect_error(e, GL_INVALID_OPERATION, "glTexSubImage2D at (1, 1)");
        g->TexSubImage2D(GL_TEXTURE_2D, 0, 4, 0, 3, 4, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
        gls_expect_error(e, GL_INVALID_OPERATION, "a width of 3 short of the edge at (4, 0)");
        g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 4, 4, 6, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
        gls_expect_error(e, GL_INVALID_OPERATION, "a height of 6 short of the edge at (0, 4)");
        g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 2, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
        gls_expect_error(e, GL_INVALID_OPERATION, "a yoffset of 2");
        g->TexSubImage2D(GL_TEXTURE_2D, 0, 12, 12, 8, 4, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
        gls_expect_error(e, GL_INVALID_VALUE, "beyond the level");
        g->GetCompressedTexImage(GL_TEXTURE_2D, 0, enc_blk);
        gls_say(e, err(e) == GL_NO_ERROR && !memcmp(before, enc_blk, (size_t)(16 * bb)), s3f[f].name,
                "unchanged by the errors");
        /* the rectangles: each from its own image, the blocks outside kept */
        for (k = 0; k < 3; k++) {
            int y;
            enc_image((unsigned)(f + 5 + k));
            enc_client(0);
            for (y = 0; y < r[k].h; y++)        /* the rectangle's texels from (0, 0) of the image, rows of w */
                memmove(enc_cl + y * r[k].w * 4, enc_eff + (y * 16) * 4, (size_t)(r[k].w * 4));
            g->TexSubImage2D(GL_TEXTURE_2D, 0, r[k].x, r[k].y, r[k].w, r[k].h, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
            gls_expect_error(e, GL_NO_ERROR, "glTexSubImage2D at block offsets");
            g->GetCompressedTexImage(GL_TEXTURE_2D, 0, enc_blk);
            for (by = 0, kept = 1, n = 0; by < 4; by++)
                for (bx = 0; bx < 4; bx++) {
                    int in = bx * 4 >= r[k].x && bx * 4 < r[k].x + r[k].w && by * 4 >= r[k].y && by * 4 < r[k].y + r[k].h;
                    int o = (by * 4 + bx) * bb;
                    if (!in) kept &= !memcmp(before + o, enc_blk + o, (size_t)bb);
                    else n++;
                }
            gls_say(e, kept, s3f[f].name, "(%d, %d) %dx%d: the %d blocks outside kept", r[k].x, r[k].y, r[k].w, r[k].h,
                    16 - n);
            memcpy(before, enc_blk, (size_t)(16 * bb));
            for (by = 0; by < r[k].h / 4; by++)     /* the rectangle's blocks */
                for (bx = 0; bx < r[k].w / 4; bx++) {
                    int o = ((r[k].y / 4 + by) * 4 + r[k].x / 4 + bx) * bb;
                    memcpy(img_b + (by * (r[k].w / 4) + bx) * bb, enc_blk + o, (size_t)bb);
                }
            /* the rectangle's image as a level of its own, judged by the bounds; under the card's
             * decode (gl/: one encoder for images and sub-images) its blocks are the sub-image's,
             * which GL does not ask (Mesa's differ: its sub-image path is another) */
            g->BindTexture(GL_TEXTURE_2D, 1510);
            g->TexImage2D(GL_TEXTURE_2D, 0, (GLint)s3f[f].gl, r[k].w, r[k].h, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
            enc_judge(e, f, r[k].w, r[k].h, 0, "the rectangle's image");
            if (e->dxt_card)
                gls_say(e, !memcmp(img_b, enc_blk, (size_t)(r[k].w * r[k].h / 16 * bb)), s3f[f].name,
                        "(%d, %d) %dx%d: the blocks of the rectangle's image as a level", r[k].x, r[k].y, r[k].w,
                        r[k].h);
            g->BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
        }
        /* at (0, 0): a 3 x 5 rectangle is no error (the extension's rule), the other blocks kept */
        g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 3, 5, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
        gls_expect_error(e, GL_NO_ERROR, "glTexSubImage2D 3x5 at (0, 0)");
        g->GetCompressedTexImage(GL_TEXTURE_2D, 0, enc_blk);
        for (by = 0, kept = 1; by < 4; by++)
            for (bx = 0; bx < 4; bx++)
                if (bx || by > 1) kept &= !memcmp(before + (by * 4 + bx) * bb, enc_blk + (by * 4 + bx) * bb, (size_t)bb);
        gls_say(e, kept, s3f[f].name, "(0, 0) 3x5: the 14 blocks it does not touch kept");
        /* drawn: the model the level's blocks */
        gls_mt_init(&mt_a, 16, 16, s3f[f].base);
        mt_a.minf = mt_a.magf = GL_NEAREST;
        s3_model(e, &mt_a, 0, f, enc_blk, 16, 16);
        gls_tex_params(e, &mt_a);
        s3_quad(e, &mt_a, f * 16, 2, f * 16 + 16, 18, 0, 0, 1, 1, -1, 1, s3_how(e));
    }
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the levels drawn");
    gls_check(e, "sub-images encoded into the four formats, drawn");
}

/* ------------------------------------------------------------ s3tc/copytex */

/* glCopyTexImage2D with each S3TC format and glCopyTexSubImage2D into such
 * a level (3.8.2, the extension): the colour buffer's 16 x 16 rectangle of
 * cleared rectangles (blocks of one colour, of two, and four colours)
 * copied, its blocks judged against what glReadPixels reads there; a
 * sub-rectangle at a block offset, the blocks outside it kept; the block
 * rule's error; the texture drawn beside */
static void s_copytex(struct gls *e)
{
    static const unsigned char pal[6][3] = {
        { 255, 0, 0 }, { 0, 255, 255 }, { 255, 255, 255 }, { 0, 0, 255 }, { 255, 255, 0 }, { 0, 0, 0 },
    };
    const struct gls_gl *g = &e->gl;
    static unsigned char before[16 * 16];
    int f, k, x, y, bx, by, kept;
    if (!s3_given(e)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_SCISSOR_TEST);
    for (k = 0; k < 24; k++) {          /* 4 x 4 blocks of 4 x 4 at (4, 4): mostly one colour, some halves */
        int px = 4 + (k % 4) * 4, py = 4 + (k / 4 % 4) * 4, w = k >= 16 ? 2 : 4, h = k >= 20 ? 2 : 4;
        const unsigned char *p = pal[(k * 5 + 1) % 6];
        if (k >= 16) px = 4 + ((k - 16) % 4) * 4, py = 4 + ((k - 16) / 2) * 4;
        g->Scissor(px, py, w, h);
        g->ClearColor(p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, 1.0f);
        g->Clear(GL_COLOR_BUFFER_BIT);
    }
    g->Disable(GL_SCISSOR_TEST);
    g->ClearColor(0, 0, 0, 0);
    /* what is there: the image the copies take (alpha one where the drawable has no alpha) */
    g->PixelStorei(GL_PACK_ALIGNMENT, 1);
    g->ReadPixels(4, 4, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, enc_src);
    if (!e->abits)
        for (k = 0; k < 256; k++) enc_src[k * 4 + 3] = 255;
    for (f = 0; f < 4; f++) {
        int bb = s3f[f].bytes;
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + f));
        g->CopyTexImage2D(GL_TEXTURE_2D, 0, s3f[f].gl, 4, 4, 16, 16, 0);
        gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage2D");
        memcpy(enc_eff, enc_src, sizeof enc_eff);
        enc_judge(e, f, 16, 16, 0, "glCopyTexImage2D");
        memcpy(before, enc_blk, (size_t)(16 * bb));
        /* (8, 4) 8 x 8 from (8, 8): blocks (2, 1) .. (3, 2) */
        g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 8, 4, 8, 8, 8, 8);
        gls_expect_error(e, GL_NO_ERROR, "glCopyTexSubImage2D at (8, 4)");
        g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 2, 0, 4, 4, 4, 4);
        gls_expect_error(e, GL_INVALID_OPERATION, "glCopyTexSubImage2D at (2, 0)");
        g->GetCompressedTexImage(GL_TEXTURE_2D, 0, enc_blk);
        for (by = 0, kept = 1; by < 4; by++)
            for (bx = 0; bx < 4; bx++)
                if (bx < 2 || by < 1 || by > 2) kept &= !memcmp(before + (by * 4 + bx) * bb, enc_blk + (by * 4 + bx) * bb, (size_t)bb);
        gls_say(e, err(e) == GL_NO_ERROR && kept, s3f[f].name, "glCopyTexSubImage2D: the 12 blocks outside kept");
        /* the copied part: the pattern's texels (4, 4) .. (11, 11) */
        g->ReadPixels(8, 8, 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, enc_dec);
        for (y = 0; y < 16; y++)
            for (x = 0; x < 16; x++) {
                unsigned char *o = enc_eff + (y * 16 + x) * 4;
                if (x >= 8 && y >= 4 && y < 12) memcpy(o, enc_dec + ((y - 4) * 8 + x - 8) * 4, 4);
                else memcpy(o, enc_src + (y * 16 + x) * 4, 4);
                if (!e->abits) o[3] = 255;
            }
        enc_judge(e, f, 16, 16, 0, "glCopyTexSubImage2D");
        /* drawn at (24, 2), (44, 2), (24, 22), (44, 22): clear of the pattern */
        gls_mt_init(&mt_a, 16, 16, s3f[f].base);
        mt_a.minf = mt_a.magf = GL_NEAREST;
        s3_model(e, &mt_a, 0, f, enc_blk, 16, 16);
        gls_tex_params(e, &mt_a);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        g->Enable(GL_TEXTURE_2D);
        x = 24 + (f & 1) * 20;
        y = 2 + (f >> 1) * 20;
        gls_tquad(e, x, y, x + 16, y + 16, 0, 0, 1, 1);
        g->Disable(GL_TEXTURE_2D);
        gls_m_tquad(e, &mt_a, x, y, x + 16, y + 16, 0, 0, 1, 1, -1, GL_REPLACE, white, zero, NULL, s3_how(e));
    }
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    /* the pattern stays as cleared: its model is what was read */
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            const unsigned char *s = enc_src + (y * 16 + x) * 4;
            double cc[4];
            cc[0] = s[0] / 255.0; cc[1] = s[1] / 255.0; cc[2] = s[2] / 255.0; cc[3] = e->abits ? s[3] / 255.0 : 1.0;
            gls_m_set(e, 4 + x, 4 + y, cc, 1);
        }
    gls_expect_error(e, GL_NO_ERROR, "the copies drawn");
    gls_check(e, "the four formats copied into by glCopyTexImage2D and glCopyTexSubImage2D, drawn");
}

/* ------------------------------------------------------------ s3tc/generic */

/* the generic formats (3.8.1, the plan's D2): GL_COMPRESSED_RGB and
 * GL_COMPRESSED_RGBA stored compressed as RGB DXT1 and DXT5 (the internal
 * format answered, the image size, glGetCompressedTexImage, drawn against
 * the blocks), the other four uncompressed as their base formats; RGB DXT1,
 * DXT3 and DXT5 in GL_COMPRESSED_TEXTURE_FORMATS, RGBA DXT1 not */
static void s_generic(struct gls *e)
{
    static const struct { GLint gen; GLenum spec; int f; } gr[2] = {
        { GL_COMPRESSED_RGB, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 0 },
        { GL_COMPRESSED_RGBA, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 3 },
    };
    static const struct { GLint gen; GLenum base; } go[4] = {
        { GL_COMPRESSED_ALPHA, GL_ALPHA }, { GL_COMPRESSED_LUMINANCE, GL_LUMINANCE },
        { GL_COMPRESSED_LUMINANCE_ALPHA, GL_LUMINANCE_ALPHA }, { GL_COMPRESSED_INTENSITY, GL_INTENSITY },
    };
    const struct gls_gl *g = &e->gl;
    static GLint list[260];
    GLint n = -7, k, has[4] = { 0, 0, 0, 0 };
    int i;
    if (!s3_given(e)) return;
    for (k = 0; k < 260; k++) list[k] = -7;
    g->GetIntegerv(GL_NUM_COMPRESSED_TEXTURE_FORMATS, &n);
    if (n > 0 && n <= 256) g->GetIntegerv(GL_COMPRESSED_TEXTURE_FORMATS, list);
    for (k = 0; k < n && k < 256; k++)
        for (i = 0; i < 4; i++) has[i] += list[k] == (GLint)s3f[i].gl;
    gls_say(e, err(e) == GL_NO_ERROR && has[0] == 1 && has[1] == 0 && has[2] == 1 && has[3] == 1, "GL_COMPRESSED_TEXTURE_FORMATS",
            "%d formats: RGB DXT1 %d, RGBA DXT1 %d, DXT3 %d, DXT5 %d times", n, has[0], has[1], has[2], has[3]);
    s3_begin(e);
    for (i = 0; i < 2; i++) {
        GLint c = -7, ifmt = -7, size = -7;
        int f = gr[i].f;
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + i));
        enc_image((unsigned)i + 2);
        enc_client(0);
        g->TexImage2D(GL_TEXTURE_2D, 0, gr[i].gen, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED, &c);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE, &size);
        gls_say(e, err(e) == GL_NO_ERROR && c == GL_TRUE && ifmt == (GLint)gr[i].spec && size == s3_bytes(f, 16, 16),
                i ? "GL_COMPRESSED_RGBA" : "GL_COMPRESSED_RGB", "compressed %d as 0x%x, %d bytes", c, ifmt, size);
        enc_judge(e, f, 16, 16, 0, i ? "GL_COMPRESSED_RGBA" : "GL_COMPRESSED_RGB");
        gls_mt_init(&mt_a, 16, 16, s3f[f].base);
        mt_a.minf = mt_a.magf = GL_NEAREST;
        s3_model(e, &mt_a, 0, f, enc_blk, 16, 16);
        gls_tex_params(e, &mt_a);
        s3_quad(e, &mt_a, 2 + i * 20, 2, 18 + i * 20, 18, 0, 0, 1, 1, -1, 1, s3_how(e));
    }
    s3_end(e);
    for (i = 0; i < 4; i++) {
        GLint c = -7, ifmt = -7;
        g->BindTexture(GL_TEXTURE_2D, 1502);
        g->TexImage2D(GL_TEXTURE_2D, 0, go[i].gen, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED, &c);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
        gls_say(e, err(e) == GL_NO_ERROR && c == GL_FALSE && ifmt == (GLint)go[i].base, "the generic formats",
                "0x%x: compressed %d, internal format 0x%x (the base format 0x%x)", go[i].gen, c, ifmt, go[i].base);
    }
    gls_expect_error(e, GL_NO_ERROR, "the generic formats drawn");
    gls_check(e, "the generic RGB and RGBA formats stored compressed, drawn");
}

/* ------------------------------------------------------------ s3tc/s3-names */

/* GL_S3_s3tc's four names (the plan's D3): GL_RGB_S3TC and GL_RGB4_S3TC
 * store RGB DXT1, GL_RGBA_S3TC and GL_RGBA4_S3TC DXT3, by glTexImage2D
 * (encoded, judged and drawn) and glCompressedTexImage2D (the blocks given
 * back); GL_TEXTURE_INTERNAL_FORMAT the name given. Runs while the names are
 * taken (GL_S3_s3tc reported, or pending under GL_OPT_EXT_TEST) */
static void s_s3_names(struct gls *e)
{
    static const struct { GLenum name; int f; const char *what; } nm[4] = {
        { GL_RGB_S3TC, 0, "GL_RGB_S3TC" }, { GL_RGB4_S3TC, 0, "GL_RGB4_S3TC" },
        { GL_RGBA_S3TC, 2, "GL_RGBA_S3TC" }, { GL_RGBA4_S3TC, 2, "GL_RGBA4_S3TC" },
    };
    const struct gls_gl *g = &e->gl;
    int i;
    GLenum r;
    if (!s3_given(e)) return;
    g->BindTexture(GL_TEXTURE_2D, 1500);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB4_S3TC, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_c);
    r = err(e);
    if (r != GL_NO_ERROR) {
        if (ext_named(e, "GL_S3_s3tc")) gls_say(e, 0, "glTexImage2D(GL_RGB4_S3TC)", "refused (%x) while GL_S3_s3tc is reported", r);
        else gls_note(e, "not offered: GL_S3_s3tc");
        return;
    }
    s3_begin(e);
    for (i = 0; i < 4; i++) {
        int f = nm[i].f, ok;
        GLint ifmt = -7, size = -7;
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1500 + i));
        enc_image((unsigned)i + 7);
        enc_client(0);
        g->TexImage2D(GL_TEXTURE_2D, 0, (GLint)nm[i].name, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_cl);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE, &size);
        gls_say(e, err(e) == GL_NO_ERROR && ifmt == (GLint)nm[i].name && size == s3_bytes(f, 16, 16), nm[i].what,
                "glTexImage2D: internal format 0x%x, %d bytes (%s)", ifmt, size, s3f[f].name);
        enc_judge(e, f, 16, 16, 0, nm[i].what);
        gls_mt_init(&mt_a, 16, 16, s3f[f].base);
        mt_a.minf = mt_a.magf = GL_NEAREST;
        s3_model(e, &mt_a, 0, f, enc_blk, 16, 16);
        gls_tex_params(e, &mt_a);
        s3_quad(e, &mt_a, i * 16, 2, i * 16 + 16, 18, 0, 0, 1, 1, -1, 1, s3_how(e));
        /* glCompressedTexImage2D of the name: the blocks given come back */
        s3_image(f, 8, 8, (unsigned)i + 30, img_a);
        g->BindTexture(GL_TEXTURE_2D, (GLuint)(1504 + i));
        g->CompressedTexImage2D(GL_TEXTURE_2D, 0, nm[i].name, 8, 8, 0, s3_bytes(f, 8, 8), img_a);
        memset(img_c, 0x5a, 80);
        g->GetCompressedTexImage(GL_TEXTURE_2D, 0, img_c);
        ifmt = -7;
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
        ok = err(e) == GL_NO_ERROR && !memcmp(img_c, img_a, (size_t)s3_bytes(f, 8, 8)) && img_c[s3_bytes(f, 8, 8)] == 0x5a;
        gls_say(e, ok && ifmt == (GLint)nm[i].name, nm[i].what, "glCompressedTexImage2D: the %d bytes back, internal "
                "format 0x%x", s3_bytes(f, 8, 8), ifmt);
        gls_mt_init(&mt_b, 8, 8, s3f[f].base);
        mt_b.minf = mt_b.magf = GL_NEAREST;
        s3_model(e, &mt_b, 0, f, img_a, 8, 8);
        gls_tex_params(e, &mt_b);
        s3_quad(e, &mt_b, i * 16, 22, i * 16 + 8, 30, 0, 0, 1, 1, -1, 1, s3_how(e));
    }
    s3_end(e);
    gls_expect_error(e, GL_NO_ERROR, "the S3 names drawn");
    gls_check(e, "GL_S3_s3tc's four names by glTexImage2D and glCompressedTexImage2D, drawn");
}

/* ------------------------------------------------------------ s3tc/replaced */

/* 3.8.1 and the plan's D7: an S3TC internal format where S3TC cannot be
 * (glTexImage1D, glTexImage3D, a border of 1, glCopyTexImage1D) is replaced
 * by its base format: no error, GL_TEXTURE_COMPRESSED false,
 * GL_TEXTURE_INTERNAL_FORMAT the base format, the texels exact */
static void s_replaced(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint c = -7, ifmt = -7;
    GLenum r;
    int i, bad;
    if (!s3_given(e)) return;
    for (i = 0; i < 64; i++) {
        img_a[i * 4] = (unsigned char)(i * 4); img_a[i * 4 + 1] = (unsigned char)(255 - i * 3);
        img_a[i * 4 + 2] = (unsigned char)(i * 7); img_a[i * 4 + 3] = (unsigned char)(i * 5 + 3);
    }
    /* 1D, RGBA DXT1 -> GL_RGBA */
    g->BindTexture(GL_TEXTURE_1D, 1500);
    g->TexImage1D(GL_TEXTURE_1D, 0, (GLint)s3f[1].gl, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    r = err(e);
    g->GetTexLevelParameteriv(GL_TEXTURE_1D, 0, GL_TEXTURE_COMPRESSED, &c);
    g->GetTexLevelParameteriv(GL_TEXTURE_1D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
    memset(img_c, 0x5a, 64);
    g->GetTexImage(GL_TEXTURE_1D, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_c);
    gls_say(e, r == GL_NO_ERROR && err(e) == GL_NO_ERROR && c == GL_FALSE && ifmt == GL_RGBA && !memcmp(img_c, img_a, 32),
            "glTexImage1D(RGBA DXT1)", "glGetError %x; compressed %d, internal format 0x%x, the texels as given", r, c,
            ifmt);
    /* 2D with a border, DXT5 -> GL_RGBA: the interior's texels */
    g->BindTexture(GL_TEXTURE_2D, 1501);
    g->TexImage2D(GL_TEXTURE_2D, 0, (GLint)s3f[3].gl, 6, 6, 1, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    r = err(e);
    c = ifmt = -7;
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED, &c);
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
    gls_say(e, r == GL_NO_ERROR && err(e) == GL_NO_ERROR && c == GL_FALSE && ifmt == GL_RGBA,
            "glTexImage2D(DXT5) with a border", "glGetError %x; compressed %d, internal format 0x%x", r, c, ifmt);
    /* 3D (GL 1.2), RGB DXT1 -> GL_RGB */
    if (e->core >= 12 && g->TexImage3D) {
        g->BindTexture(GL_TEXTURE_3D, 1502);
        g->TexImage3D(GL_TEXTURE_3D, 0, (GLint)s3f[0].gl, 4, 4, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
        r = err(e);
        c = ifmt = -7;
        g->GetTexLevelParameteriv(GL_TEXTURE_3D, 0, GL_TEXTURE_COMPRESSED, &c);
        g->GetTexLevelParameteriv(GL_TEXTURE_3D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
        memset(img_c, 0x5a, 160);
        g->GetTexImage(GL_TEXTURE_3D, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_c);
        for (i = 0, bad = 0; i < 32; i++)
            bad += memcmp(img_c + i * 4, img_a + i * 4, 3) || img_c[i * 4 + 3] != 255;
        gls_say(e, r == GL_NO_ERROR && err(e) == GL_NO_ERROR && c == GL_FALSE && ifmt == GL_RGB && !bad,
                "glTexImage3D(RGB DXT1)", "glGetError %x; compressed %d, internal format 0x%x, %d texels off", r, c,
                ifmt, bad);
        g->BindTexture(GL_TEXTURE_3D, 0);
    }
    /* glCopyTexImage1D, DXT3 -> GL_RGBA */
    gls_clear_to(e, 40, 80, 120, 200);
    g->BindTexture(GL_TEXTURE_1D, 1503);
    g->CopyTexImage1D(GL_TEXTURE_1D, 0, s3f[2].gl, 0, 0, 8, 0);
    r = err(e);
    c = ifmt = -7;
    g->GetTexLevelParameteriv(GL_TEXTURE_1D, 0, GL_TEXTURE_COMPRESSED, &c);
    g->GetTexLevelParameteriv(GL_TEXTURE_1D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
    gls_say(e, r == GL_NO_ERROR && err(e) == GL_NO_ERROR && c == GL_FALSE && ifmt == GL_RGBA, "glCopyTexImage1D(DXT3)",
            "glGetError %x; compressed %d, internal format 0x%x", r, c, ifmt);
    g->BindTexture(GL_TEXTURE_1D, 0);
}

const struct gls_scene gls_scenes_s3tc[] = {
    { "s3tc", "formats", s_formats },
    { "s3tc", "rgb-rgba", s_rgb_rgba },
    { "s3tc", "levels", s_levels },
    { "s3tc", "nonsquare", s_nonsquare },
    { "s3tc", "subimage", s_subimage },
    { "s3tc", "getcompressed", s_getcompressed },
    { "s3tc", "getteximage", s_getteximage },
    { "s3tc", "texlevel", s_texlevel },
    { "s3tc", "cube", s_cube },
    { "s3tc", "proxy", s_proxy },
    { "s3tc", "errors", s_errors },
    { "s3tc", "filter", s_filter },
    { "s3tc", "border", s_border },
    { "s3tc", "list", s_list },
    { "s3tc", "mixed", s_mixed },
    { "s3tc", "big", s_big },
    { "s3tc", "arb-names", s_arb_names },
    { "s3tc", "encode", s_encode },
    { "s3tc", "encode-levels", s_encode_levels },
    { "s3tc", "encode-sub", s_encode_sub },
    { "s3tc", "copytex", s_copytex },
    { "s3tc", "generic", s_generic },
    { "s3tc", "s3-names", s_s3_names },
    { "s3tc", "replaced", s_replaced },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial
 * values (scenes.c's reset has the 2D binding, the enables and the
 * environment) and their textures deleted */
void gls_reset_s3tc(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint t[32];
    int k;
    for (k = 0; k < 32; k++) t[k] = (GLuint)(1500 + k);
    g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
    g->BindTexture(GL_TEXTURE_CUBE_MAP_ARB, 0);
    g->PixelStorei(GL_PACK_ROW_LENGTH, 0);
    g->PixelStorei(GL_PACK_SKIP_PIXELS, 0);
    g->PixelStorei(GL_PACK_SKIP_ROWS, 0);
    g->DeleteTextures(32, t);
}
