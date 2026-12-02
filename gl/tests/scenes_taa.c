/* SPDX-License-Identifier: MIT */
/*
 * scenes_taa.c - transparency antialiasing (docs/plans/transparency-aa-plan.md
 * TA3; gl/hwstate.c gl_hw_taa): the group "taa". While the driver's switch
 * is on (gls.taa) and the drawable is rasterized by samples (forced FSAA,
 * or a pixel format's samples with GL_MULTISAMPLE), an alpha-tested draw
 * with GL_GREATER or GL_GEQUAL, a reference in 0.25..0.75 and blending off
 * gets alpha to coverage at 4x and 8x: it covers the samples core/msaa.h
 * nv50_ms_a2c_mask gives for its alpha and the pixel's place (the card's
 * masks, docs/hw/3d.md "In OpenGL"), with the alpha test replaced, or kept
 * as gls.taa_variant says, or replaced with the alpha sharpened first
 * (TaaVariant 3, core/msaa.h nv50_taa_sharp_alpha8: a constant width, or
 * the derivatives' width from the quad's alphas; where the sharpened
 * alpha lies at half-way between two 8-bit values the pixel is not
 * judged). Otherwise, at 1x, at 2x and with the switch off, each scene is
 * the plain alpha test. The models cover each sample:
 *   ladder  16 rectangles of flat alpha k x 17 under GL_GEQUAL 0.5;
 *   texel   a GL_ALPHA8 texture point-sampled one texel a pixel, every
 *           alpha 0..255 (where the plain test decides, 127 and 128 are
 *           not judged: a texel of 127 passes GL_GEQUAL 0.5 on the card);
 *   cutout  a 2 x 2 alpha texture (0 and 1) magnified with bilinear
 *           filtering: the coverage of pairs of columns (the 2 x 2
 *           dither's period) monotone, half reached at the pair of alpha
 *           0.5, nothing outside (read back, not modelled: the filter's
 *           8-bit fractions);
 *   layers  the Serious Engine's way: the keyed pass with depth writes,
 *           then depth GL_EQUAL, the test off, another colour: the same
 *           samples change;
 *   off     the plain test where the decision leaves the draw alone:
 *           blending SRC_ALPHA, GL_LESS, GL_GREATER 0, GL_GEQUAL 1, and
 *           on a pixel format's samples GL_MULTISAMPLE off and the
 *           application's own alpha to coverage;
 *   leak    after a draw it took, a draw without the test at alpha 1/2
 *           covers every sample;
 *   meta    glBitmap and glDrawPixels under the alpha test cover every
 *           sample of their pixels (gl/'s meta quads are left alone).
 */
#include "scenes_int.h"
#include "msaa.h"

static const GLubyte FGB[3] = { 255, 128, 64 };

static void fg(int a, double c[4])
{
    c[0] = FGB[0] / 255.0;
    c[1] = FGB[1] / 255.0;
    c[2] = FGB[2] / 255.0;
    c[3] = a / 255.0;
}

/* the decision takes an alpha-tested draw (GL_GEQUAL 0.5, blending off, no
 * multisample operation of the application's) now: the switch on, 4x or
 * 8x (not 2x, the owner 2026-12-02) */
static int takes(const struct gls *e)
{
    return e->taa && gls_ms_n() >= (int)NV50_TAA_MIN_SAMPLES;
}

u32 gls_taa_cover(const struct gls *e, int a, int pass8, int x, int y, int fw8, int taa, u32 *alt)
{
    int n = gls_ms_n();
    u32 full = (1u << n) - 1u, v = (u32)e->taa_variant & NV50_TAA_VARIANT_MASK, row = (u32)(e->h - 1 - y), m, lo, hi;
    if (!taa || n < 2) m = a >= pass8 ? full : 0u;
    else if (v == NV50_TAA_VARIANT_KEEP && a < pass8) m = 0;
    else if (v == NV50_TAA_VARIANT_SHARPEN) {
        lo = nv50_taa_sharp_alpha8((u32)a, (u32)pass8, nv50_taa_sharp_width((u32)e->taa_variant), (u32)fw8, &hi);
        m = nv50_ms_a2c_mask((u32)n, lo, (u32)x, row);
        if (alt) *alt = nv50_ms_a2c_mask((u32)n, hi, (u32)x, row);
        return m;
    } else m = nv50_ms_a2c_mask((u32)n, (u32)a, (u32)x, row);
    if (alt) *alt = m;
    return m;
}

double gls_taa_alpha(const struct gls *e, int a, int pass8, int fw8, int taa)
{
    double c, k, v;
    u32 w;
    if (!taa || gls_ms_n() < (int)NV50_TAA_MIN_SAMPLES ||
        ((u32)e->taa_variant & NV50_TAA_VARIANT_MASK) != NV50_TAA_VARIANT_SHARPEN)
        return a / 255.0;
    w = nv50_taa_sharp_width((u32)e->taa_variant);
    c = (4.0 * pass8 - 1.0) / 1020.0;
    k = w != NV50_TAA_SHARP_DERIV ? (double)w : fw8 ? 255.0 / fw8 : (double)NV50_TAA_SHARP_EPS;
    v = (a / 255.0 - c) * k + 128.0 / 255.0;
    return v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v;
}

int gls_taa_deriv(const struct gls *e)
{
    return e->taa && ((u32)e->taa_variant & NV50_TAA_VARIANT_MASK) == NV50_TAA_VARIANT_SHARPEN &&
           nv50_taa_sharp_width((u32)e->taa_variant) == NV50_TAA_SHARP_DERIV;
}

/* the samples a draw of alpha a/255 under GL_GEQUAL 0.5 covers at window
 * pixel (x, y) (GL's coordinates), its alpha flat over the pixel's quad:
 * by alpha to coverage when `taa` (the decision took it), else by the
 * plain test; *alt the other candidate of a sharpened alpha at half-way */
static u32 cover2(const struct gls *e, int a, int x, int y, int taa, u32 *alt)
{
    return gls_taa_cover(e, a, 128, x, y, 0, taa, alt);
}

static u32 cover(const struct gls *e, int a, int x, int y, int taa)
{
    return gls_taa_cover(e, a, 128, x, y, 0, taa, NULL);
}

/* pixel (x, y)'s samples in `mask` take c */
static void m_mask(struct gls *e, int x, int y, u32 mask, const double c[4])
{
    double d[NV50_MS_MAX];
    int s;
    for (s = 0; s < (int)NV50_MS_MAX; s++) d[s] = (mask >> s) & 1u ? 1.0 : -1.0;
    gls_m_cover(e, x, y, d, c, 1);
}

/* the same, not judged where the two candidates differ */
static void m_mask2(struct gls *e, int x, int y, u32 mask, u32 alt, const double c[4])
{
    if (mask != alt) gls_m_dc(e, x, y);
    else m_mask(e, x, y, mask, c);
}

/* the ladder at rows [y0, y1): 16 rectangles 4 pixels wide of alpha k x 17 */
static void ladder(struct gls *e, int y0, int y1)
{
    const struct gls_gl *g = &e->gl;
    int k;
    for (k = 0; k < 16; k++) {
        g->Color4ub(FGB[0], FGB[1], FGB[2], (GLubyte)(k * 17));
        g->Rectf((GLfloat)(k * 4), (GLfloat)y0, (GLfloat)(k * 4 + 4), (GLfloat)y1);
    }
}

/* its model: covered by `taa`'s rule (or every sample of the plain test's
 * survivors), each sample the colour of the rectangle */
static void m_ladder(struct gls *e, int y0, int y1, int taa)
{
    int x, y;
    double c[4];
    for (y = y0; y < y1; y++)
        for (x = 0; x < 64; x++) {
            int a = (x / 4) * 17;
            u32 m, alt;
            fg(a, c);
            c[3] = gls_taa_alpha(e, a, 128, 0, taa);   /* the alpha written: sharpened (TaaVariant 3) */
            m = cover2(e, a, x, y, taa, &alt);
            m_mask2(e, x, y, m, alt, c);
        }
}

static void test_on(struct gls *e)
{
    e->gl.Enable(GL_ALPHA_TEST);
    e->gl.AlphaFunc(GL_GEQUAL, 0.5f);
}

static void test_off(struct gls *e)
{
    e->gl.Disable(GL_ALPHA_TEST);
    e->gl.AlphaFunc(GL_ALWAYS, 0.0f);
}

static void s_ladder(struct gls *e)
{
    gls_clear_to(e, 0, 0, 0, 255);
    test_on(e);
    ladder(e, 2, 18);
    test_off(e);
    m_ladder(e, 2, 18, takes(e));
    gls_check(e, takes(e) ? "alpha k x 17 under GL_GEQUAL 0.5: alpha to coverage" : "alpha k x 17 under GL_GEQUAL 0.5");
}

static void s_texel(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte tex[16 * 16];
    GLuint t = 0;
    int i, j, taa = takes(e);
    double c[4];
    for (j = 0; j < 16; j++)
        for (i = 0; i < 16; i++) tex[j * 16 + i] = (GLubyte)(i + 16 * j);
    gls_clear_to(e, 0, 0, 0, 255);
    g->GenTextures(1, &t);
    g->BindTexture(GL_TEXTURE_2D, t);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA8, 16, 16, 0, GL_ALPHA, GL_UNSIGNED_BYTE, tex);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);  /* GL_ALPHA: the fragment's colour, the texel's alpha */
    g->Enable(GL_TEXTURE_2D);
    test_on(e);
    g->Color4ub(FGB[0], FGB[1], FGB[2], 255);
    gls_tquad(e, 2, 22, 18, 38, 0, 0, 1, 1);
    test_off(e);
    g->Disable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &t);
    for (j = 0; j < 16; j++)
        for (i = 0; i < 16; i++) {
            int a = i + 16 * j, x = 2 + i, y = 22 + j, fw = 0;
            u32 m, alt;
            fg(a, c);
            if ((a == 127 || a == 128) && (!taa || (e->taa_variant & 15) == 1)) {
                gls_m_dc(e, x, y);
                continue;
            }
            if (taa && gls_taa_deriv(e)) {
                /* fwidth from the pixel's quad (the card's rows: row = h - 1 - y, the
                 * quad at the even x and row): 1 across x, 16 across y; a quad that
                 * leaves the texture (its helper pixels sample beyond it) not judged */
                int x0 = x & ~1, r0 = (e->h - 1 - y) & ~1, ya = e->h - 1 - r0, yb = ya - 1;
                if (x0 < 2 || x0 + 1 > 17 || yb < 22 || ya > 37) {
                    gls_m_dc(e, x, y);
                    continue;
                }
                fw = 1 + 16;
            }
            m = gls_taa_cover(e, a, 128, x, y, fw, taa, &alt);
            c[3] = gls_taa_alpha(e, a, 128, fw, taa);
            m_mask2(e, x, y, m, alt, c);
        }
    gls_check(e, taa ? "a point-sampled alpha texture's every alpha: alpha to coverage" : "a point-sampled alpha texture");
}

/* the red channel's share of pixel (x, y) between the clear (0) and FGB (1) */
static double share(const struct gls *e, int x, int y)
{
    return gls_got[(y * e->w + x) * 4] / 255.0;
}

static void s_cutout(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte tex[4] = { 0, 255, 0, 255 };   /* left texels 0, right ones 1 */
    GLuint t = 0;
    int x, y, half = -1, mono = 1, outside = 0;
    double prev = -1.0, tol = 1.0 / ((1 << e->rbits) - 1) + 1.0 / 255.0;
    gls_clear_to(e, 0, 0, 0, 255);
    g->GenTextures(1, &t);
    g->BindTexture(GL_TEXTURE_2D, t);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA8, 2, 2, 0, GL_ALPHA, GL_UNSIGNED_BYTE, tex);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    test_on(e);
    g->Color4ub(FGB[0], FGB[1], FGB[2], 255);
    /* s from texel 0's centre to texel 1's over 32 pixels: alpha (x + 0.5 - 20) / 32 */
    gls_tquad(e, 20, 30, 52, 36, 0.25, 0.25, 0.75, 0.75);
    test_off(e);
    g->Disable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &t);
    gls_read_all(e);
    for (x = 16; x < 56; x += 2) {
        double sum = 0.0;
        for (y = 30; y < 36; y++) sum += share(e, x, y) + share(e, x + 1, y);
        sum /= 12.0;
        if (x < 20 || x >= 52) {
            if (sum > 0.0) outside++;
            continue;
        }
        if (sum + tol < prev) mono = 0;
        prev = sum;
        if (half < 0 && sum >= 0.5 - tol) half = x;
    }
    gls_say(e, outside == 0 && mono && half >= 34 && half <= 36, "bilinear cutout", "%s: nothing outside (%d pairs "
            "off), the coverage of pairs of columns %s across the ramp, half covered from the pair at %d (alpha 1/2 at "
            "35.5)",
            takes(e) ? "alpha to coverage" : "the plain test", outside, mono ? "monotone" : "NOT monotone", half);
}

static void s_layers(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double c2[4] = { 64 / 255.0, 1.0, 128 / 255.0, 1.0 };
    int x, y, taa = takes(e);
    if (!e->dbits) {
        gls_note(e, "no depth buffer: not run");
        return;
    }
    gls_clear_to(e, 0, 0, 0, 255);
    g->ClearDepth(1.0);
    g->Clear(GL_DEPTH_BUFFER_BIT);
    g->Enable(GL_DEPTH_TEST);
    g->DepthFunc(GL_LESS);
    test_on(e);
    ladder(e, 2, 18);
    test_off(e);
    g->DepthFunc(GL_EQUAL);
    g->DepthMask(GL_FALSE);
    g->Color4ub(64, 255, 128, 255);
    g->Rectf(0.0f, 2.0f, 64.0f, 18.0f);
    g->DepthMask(GL_TRUE);
    g->DepthFunc(GL_LESS);
    g->Disable(GL_DEPTH_TEST);
    for (y = 2; y < 18; y++)
        for (x = 0; x < 64; x++) m_mask(e, x, y, cover(e, (x / 4) * 17, x, y, taa), c2);
    gls_check(e, taa ? "the keyed pass, then depth GL_EQUAL with the test off: the same samples"
                     : "the keyed pass, then depth GL_EQUAL with the test off");
}

static void s_off(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int bg[4] = { 0, 0, 0, 255 };
    int row, x, y, n = gls_ms_n(), rows = e->app_ms ? 6 : 4;
    u32 full = (1u << n) - 1u;
    double c[4], o[4];
    gls_clear_to(e, 0, 0, 0, 255);
    for (row = 0; row < rows; row++) {
        int y0 = 2 + row * 7;
        g->Enable(GL_ALPHA_TEST);
        switch (row) {
        case 0: g->AlphaFunc(GL_GEQUAL, 0.5f); g->Enable(GL_BLEND); g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
        case 1: g->AlphaFunc(GL_LESS, 0.5f); break;
        case 2: g->AlphaFunc(GL_GREATER, 0.0f); break;
        case 3: g->AlphaFunc(GL_GEQUAL, 1.0f); break;
        case 4: g->AlphaFunc(GL_GEQUAL, 0.5f); g->Disable(GL_MULTISAMPLE); break;
        default: g->AlphaFunc(GL_GEQUAL, 0.5f); g->Enable(GL_SAMPLE_ALPHA_TO_COVERAGE); break;
        }
        ladder(e, y0, y0 + 6);
        g->Disable(GL_BLEND);
        g->BlendFunc(GL_ONE, GL_ZERO);
        g->Enable(GL_MULTISAMPLE);
        g->Disable(GL_SAMPLE_ALPHA_TO_COVERAGE);
        test_off(e);
        for (y = y0; y < y0 + 6; y++)
            for (x = 0; x < 64; x++) {
                int a = (x / 4) * 17, pass = row == 1 ? a < 128 : row == 2 ? a > 0 : row == 3 ? a == 255 : a >= 128;
                u32 m = pass ? full : 0u;
                fg(a, c);
                if (row == 0) {
                    gls_m_over(e, c, bg, o);
                    m_mask(e, x, y, m, o);
                    continue;
                }
                /* the application's alpha to coverage beside its test: the card's masks of the survivors */
                if (row == 5 && pass && n > 1) m = nv50_ms_a2c_mask((u32)n, (u32)a, (u32)x, (u32)(e->h - 1 - y));
                m_mask(e, x, y, m, c);
            }
    }
    gls_check(e, e->app_ms ? "blending, GL_LESS, references 0 and 1, GL_MULTISAMPLE off, the application's alpha to "
                             "coverage: the plain test"
                           : "blending, GL_LESS, references 0 and 1: the plain test");
}

static void s_leak(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int x, y, n = gls_ms_n();
    double c[4];
    gls_clear_to(e, 0, 0, 0, 255);
    test_on(e);
    ladder(e, 2, 10);
    test_off(e);
    g->Color4ub(FGB[0], FGB[1], FGB[2], 128);
    g->Rectf(0.0f, 12.0f, 64.0f, 20.0f);
    m_ladder(e, 2, 10, takes(e));
    fg(128, c);
    for (y = 12; y < 20; y++)
        for (x = 0; x < 64; x++) m_mask(e, x, y, (1u << n) - 1u, c);
    gls_check(e, "after a draw under the test, a draw without it covers every sample");
}

static void s_meta(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte bits[8] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
    static GLubyte img[8 * 8 * 4];
    int i, x, y, n = gls_ms_n();
    double c[4];
    gls_clear_to(e, 0, 0, 0, 255);
    test_on(e);
    g->Color4ub(FGB[0], FGB[1], FGB[2], 128);
    g->RasterPos2i(2, 2);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->Bitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, bits);
    for (i = 0; i < 64; i++) {
        img[i * 4 + 0] = FGB[0];
        img[i * 4 + 1] = FGB[1];
        img[i * 4 + 2] = FGB[2];
        img[i * 4 + 3] = (GLubyte)(i < 32 ? 128 : 100);  /* the lower half passes GL_GEQUAL 0.5, the upper not */
    }
    g->RasterPos2i(20, 2);
    g->DrawPixels(8, 8, GL_RGBA, GL_UNSIGNED_BYTE, img);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    test_off(e);
    fg(128, c);
    for (y = 2; y < 10; y++)
        for (x = 2; x < 10; x++) m_mask(e, x, y, (1u << n) - 1u, c);
    for (y = 2; y < 6; y++)
        for (x = 20; x < 28; x++) m_mask(e, x, y, (1u << n) - 1u, c);
    gls_check(e, "glBitmap and glDrawPixels under the alpha test: every sample of the pixels that pass");
}

const struct gls_scene gls_scenes_taa[] = {
    { "taa", "ladder", s_ladder },
    { "taa", "texel", s_texel },
    { "taa", "cutout", s_cutout },
    { "taa", "layers", s_layers },
    { "taa", "off", s_off },
    { "taa", "leak", s_leak },
    { "taa", "meta", s_meta },
    { NULL, NULL, NULL },
};

/* what the taa scenes change beyond scenes.c's reset: nothing they leave
 * changed (each puts back the test, blending, depth and texturing) */
void gls_reset_taa(struct gls *e)
{
    (void)e;
}
