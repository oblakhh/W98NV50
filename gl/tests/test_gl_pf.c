/* SPDX-License-Identifier: MIT */
/* test_gl_pf.c - the pixel formats' descriptors, their WGL attributes and
 * wglChoosePixelFormatARB's matching (gl/pf.c; docs/history/plans/msaa-plan.md WP1):
 * every attribute of every format at both colour formats, with the formats
 * with samples (the build's rows: reported, or pending and counted under
 * GL_OPT_EXT_TEST) and without them (GlMsFormats = 0, or a build that
 * keeps them pending); every criterion of the matching, the
 * order, empty and NULL lists, the errors; the request shapes of the
 * programs read in the plan's WP0 (NeHe lesson 46, Soldier of Fortune II,
 * the Serious Engine's T-buffer path). */
#include "gltest.h"
#include "pf.h"
#include "wgl.h"

static const struct { u32 depth, stencil; } plain[3] = { { 24, 8 }, { 24, 0 }, { 16, 0 } };

/* format i's samples as the plan's table has them (2: the formats with samples counted) */
static u32 samples_of(int i)
{
    return i <= 3 ? 0 : i <= 6 ? 2 : i <= 9 ? 4 : 8;
}

/* what format i (1..12) answers, written out apart from pf.c; 0, or -1: an unknown attribute */
static int want_attr(int i, u32 color, int a, int *v)
{
    int c32 = color == GL_DRV_COLOR_BGRA8, k = (i - 1) % 3;
    switch (a) {
    case WGL_DRAW_TO_WINDOW_ARB: *v = 1; return 0;
    case WGL_DRAW_TO_BITMAP_ARB: *v = 0; return 0;
    case WGL_ACCELERATION_ARB: *v = WGL_FULL_ACCELERATION_ARB; return 0;
    case WGL_NEED_PALETTE_ARB: case WGL_NEED_SYSTEM_PALETTE_ARB: case WGL_SWAP_LAYER_BUFFERS_ARB: *v = 0; return 0;
    case WGL_SWAP_METHOD_ARB: *v = WGL_SWAP_UNDEFINED_ARB; return 0;
    case WGL_NUMBER_OVERLAYS_ARB: case WGL_NUMBER_UNDERLAYS_ARB: *v = 0; return 0;
    case WGL_TRANSPARENT_ARB: case WGL_TRANSPARENT_RED_VALUE_ARB: case WGL_TRANSPARENT_GREEN_VALUE_ARB:
    case WGL_TRANSPARENT_BLUE_VALUE_ARB: case WGL_TRANSPARENT_ALPHA_VALUE_ARB: case WGL_TRANSPARENT_INDEX_VALUE_ARB:
        *v = 0;
        return 0;
    case WGL_SHARE_DEPTH_ARB: case WGL_SHARE_STENCIL_ARB: case WGL_SHARE_ACCUM_ARB: *v = 1; return 0;
    case WGL_SUPPORT_GDI_ARB: *v = 0; return 0;
    case WGL_SUPPORT_OPENGL_ARB: case WGL_DOUBLE_BUFFER_ARB: *v = 1; return 0;
    case WGL_STEREO_ARB: *v = 0; return 0;
    case WGL_PIXEL_TYPE_ARB: *v = WGL_TYPE_RGBA_ARB; return 0;
    case WGL_COLOR_BITS_ARB: *v = c32 ? 32 : 16; return 0;
    case WGL_RED_BITS_ARB: *v = c32 ? 8 : 5; return 0;
    case WGL_RED_SHIFT_ARB: *v = c32 ? 16 : 11; return 0;
    case WGL_GREEN_BITS_ARB: *v = c32 ? 8 : 6; return 0;
    case WGL_GREEN_SHIFT_ARB: *v = c32 ? 8 : 5; return 0;
    case WGL_BLUE_BITS_ARB: *v = c32 ? 8 : 5; return 0;
    case WGL_BLUE_SHIFT_ARB: *v = 0; return 0;
    case WGL_ALPHA_BITS_ARB: *v = c32 ? 8 : 0; return 0;
    case WGL_ALPHA_SHIFT_ARB: *v = c32 ? 24 : 0; return 0;
    case WGL_ACCUM_BITS_ARB: case WGL_ACCUM_RED_BITS_ARB: case WGL_ACCUM_GREEN_BITS_ARB: case WGL_ACCUM_BLUE_BITS_ARB:
    case WGL_ACCUM_ALPHA_BITS_ARB: case WGL_AUX_BUFFERS_ARB:
        *v = 0;
        return 0;
    case WGL_DEPTH_BITS_ARB: *v = (int)plain[k].depth; return 0;
    case WGL_STENCIL_BITS_ARB: *v = (int)plain[k].stencil; return 0;
    case WGL_SAMPLE_BUFFERS_ARB: *v = samples_of(i) > 0; return 0;
    case WGL_SAMPLES_ARB: *v = (int)samples_of(i); return 0;
    }
    return -1;
}

/* the attributes whose text says the layer plane is ignored */
static int any_plane(int a)
{
    return a == WGL_DRAW_TO_WINDOW_ARB || a == WGL_DRAW_TO_BITMAP_ARB || a == WGL_NEED_PALETTE_ARB ||
           a == WGL_NEED_SYSTEM_PALETTE_ARB || a == WGL_SWAP_LAYER_BUFFERS_ARB || a == WGL_SWAP_METHOD_ARB ||
           a == WGL_NUMBER_OVERLAYS_ARB || a == WGL_NUMBER_UNDERLAYS_ARB;
}

static void formats_and_attribs(u32 color, int ms, u32 want_n)
{
    static const int unknown[] = { 0x2060, 0x2061, 0x200B, 0x2025, 0x2043, 0x20A0, 0, -1, 0x1F03 };
    struct gl_pf_desc d;
    int i, a, v, w, r;
    CHECKF(gl_pf_count(color, ms) == want_n, "colour %u ms %d: %u formats, want %u", color, ms, gl_pf_count(color, ms), want_n);
    CHECK(gl_pf_describe(0, color, ms, &d) != 0 && gl_pf_describe(-1, color, ms, &d) != 0);
    CHECK(gl_pf_describe((int)want_n + 1, color, ms, &d) != 0);
    for (i = 1; i <= (int)want_n; i++) {
        int k = (i - 1) % 3, c32 = color == GL_DRV_COLOR_BGRA8;
        CHECKF(gl_pf_describe(i, color, ms, &d) == 0, "format %d", i);
        CHECKF(d.flags == (GL_PF_DRAW_TO_WINDOW | GL_PF_SUPPORT_OPENGL | GL_PF_DOUBLEBUFFER) &&
               d.color_bits == (c32 ? 32u : 16u) && d.red_bits == (c32 ? 8u : 5u) && d.red_shift == (c32 ? 16u : 11u) &&
               d.green_bits == (c32 ? 8u : 6u) && d.green_shift == (c32 ? 8u : 5u) && d.blue_bits == (c32 ? 8u : 5u) &&
               d.blue_shift == 0 && d.alpha_bits == (c32 ? 8u : 0u) && d.alpha_shift == (c32 ? 24u : 0u) &&
               d.depth_bits == plain[k].depth && d.stencil_bits == plain[k].stencil && d.samples == samples_of(i),
               "colour %u format %d's descriptor", color, i);
        /* every attribute, at layer 0 and at the planes that do not exist */
        for (a = WGL_DRAW_TO_WINDOW_ARB; a <= WGL_SAMPLES_ARB; a++) {
            if (want_attr(i, color, a, &w)) {
                CHECKF(gl_pf_attrib(i, color, ms, 0, a, &v) == GL_PF_E_ATTRIB, "attribute %x unknown", a);
                continue;
            }
            v = -7;
            r = gl_pf_attrib(i, color, ms, 0, a, &v);
            CHECKF(r == GL_PF_OK && v == w, "colour %u format %d attribute %x: %d (r %d), want %d", color, i, a, v, r, w);
            v = -7;
            r = gl_pf_attrib(i, color, ms, 1, a, &v);
            CHECKF(any_plane(a) ? (r == GL_PF_OK && v == w) : r == GL_PF_E_LAYER, "format %d attribute %x on plane 1: r %d",
                   i, a, r);
            r = gl_pf_attrib(i, color, ms, -1, a, &v);
            CHECKF(any_plane(a) ? r == GL_PF_OK : r == GL_PF_E_LAYER, "format %d attribute %x on plane -1: r %d", i, a, r);
        }
        for (a = 0; a < (int)(sizeof unknown / sizeof unknown[0]); a++)
            CHECKF(gl_pf_attrib(i, color, ms, 0, unknown[a], &v) == GL_PF_E_ATTRIB, "attribute %x", unknown[a]);
        CHECK(gl_pf_attrib(i, color, ms, 0, WGL_DEPTH_BITS_ARB, NULL) == GL_PF_E_PARAM);
    }
    /* the count, whatever the format number and the plane (the Serious Engine asks with format 0) */
    for (i = -1; i <= (int)want_n + 2; i++) {
        v = -7;
        CHECKF(gl_pf_attrib(i, color, ms, 0, WGL_NUMBER_PIXEL_FORMATS_ARB, &v) == GL_PF_OK && v == (int)want_n,
               "the count with format %d: %d", i, v);
        CHECK(gl_pf_attrib(i, color, ms, 3, WGL_NUMBER_PIXEL_FORMATS_ARB, &v) == GL_PF_OK && v == (int)want_n);
    }
    /* a format beyond the count: ERROR_INVALID_PIXEL_FORMAT; an unknown attribute before it */
    CHECK(gl_pf_attrib(0, color, ms, 0, WGL_DEPTH_BITS_ARB, &v) == GL_PF_E_FORMAT);
    CHECK(gl_pf_attrib(-3, color, ms, 0, WGL_DRAW_TO_WINDOW_ARB, &v) == GL_PF_E_FORMAT);
    CHECK(gl_pf_attrib((int)want_n + 1, color, ms, 0, WGL_DEPTH_BITS_ARB, &v) == GL_PF_E_FORMAT);
    CHECK(gl_pf_attrib((int)want_n + 1, color, ms, 1, WGL_DRAW_TO_WINDOW_ARB, &v) == GL_PF_E_FORMAT);
    CHECK(gl_pf_attrib(0, color, ms, 0, 0x2060, &v) == GL_PF_E_ATTRIB);
}

/* ------------------------------------------------------------ the choice */

/* a choice against the formats expected, in order (n of them) */
static void want_choice(const char *what, u32 color, int ms, const int *il, const float *fl, u32 max, const int *want, u32 n)
{
    int got[16];
    u32 k, num = 99;
    int r, same;
    memset(got, 0, sizeof got);
    r = gl_pf_choose(color, ms, il, fl, max, got, &num);
    same = r == GL_PF_OK && num == n;
    for (k = 0; same && k < n; k++) same = got[k] == want[k];
    CHECKF(same, "%s (colour %u, ms %d, max %u): r %d, %u formats: %d %d %d %d %d %d ..., want %u: %d %d %d %d", what, color, ms,
           max, r, num, got[0], got[1], got[2], got[3], got[4], got[5], n, n > 0 ? want[0] : 0, n > 1 ? want[1] : 0,
           n > 2 ? want[2] : 0, n > 3 ? want[3] : 0);
}

#define WANT(what, color, ms, il, fl, max, ...) do { static const int w_[] = { 0, __VA_ARGS__ }; \
    want_choice(what, color, ms, il, fl, max, w_ + 1, sizeof w_ / sizeof w_[0] - 1); } while (0)
#define NONE(what, color, ms, il, fl, max) want_choice(what, color, ms, il, fl, max, NULL, 0)

/* the plain formats only (the guest's build; with samples: GlMsFormats = 0) */
static void choose_plain(u32 color, int ms)
{
    int c = color == GL_DRV_COLOR_BGRA8 ? 32 : 16;
    int game[] = { WGL_DRAW_TO_WINDOW_ARB, 1, WGL_SUPPORT_OPENGL_ARB, 1, WGL_DOUBLE_BUFFER_ARB, 1,
                   WGL_PIXEL_TYPE_ARB, WGL_TYPE_RGBA_ARB, WGL_COLOR_BITS_ARB, c, WGL_DEPTH_BITS_ARB, 24,
                   WGL_STENCIL_BITS_ARB, 8, 0, 0 };
    int d24[] = { WGL_DEPTH_BITS_ARB, 24, 0 };
    int d24s0[] = { WGL_DEPTH_BITS_ARB, 24, WGL_STENCIL_BITS_ARB, 0, 0 };
    int d16[] = { WGL_DEPTH_BITS_ARB, 16, 0 };
    int d32[] = { WGL_DEPTH_BITS_ARB, 32, 0 };
    int c24[] = { WGL_COLOR_BITS_ARB, c == 32 ? 24 : 16, 0 };      /* below the desktop's: a cost, the same for all */
    int c64[] = { WGL_COLOR_BITS_ARB, 64, 0 };
    int a8[] = { WGL_ALPHA_BITS_ARB, 8, 0 };
    int s1[] = { WGL_STENCIL_BITS_ARB, 1, 0 };
    int empty[] = { 0 };
    float fempty[] = { 0.0f, 0.0f };
    float fd24s0[] = { (float)WGL_DEPTH_BITS_ARB, 24.0f, (float)WGL_STENCIL_BITS_ARB, 0.0f, 0.0f };
    float fd23[] = { (float)WGL_DEPTH_BITS_ARB, 23.6f, 0.0f };          /* the nearest integer: 24 */
    float fd16[] = { (float)WGL_DEPTH_BITS_ARB, 16.4f, 0.0f };          /* 16 */
    float fs0[] = { (float)WGL_STENCIL_BITS_ARB, 0.0f, 0.0f };
    /* exact criteria none of the formats meet */
    static const int never[][2] = {
        { WGL_DRAW_TO_WINDOW_ARB, 0 }, { WGL_DRAW_TO_BITMAP_ARB, 1 }, { WGL_ACCELERATION_ARB, WGL_NO_ACCELERATION_ARB },
        { WGL_ACCELERATION_ARB, WGL_GENERIC_ACCELERATION_ARB }, { WGL_NEED_PALETTE_ARB, 1 },
        { WGL_NEED_SYSTEM_PALETTE_ARB, 1 }, { WGL_SWAP_LAYER_BUFFERS_ARB, 1 }, { WGL_SWAP_METHOD_ARB, WGL_SWAP_COPY_ARB },
        { WGL_SWAP_METHOD_ARB, WGL_SWAP_EXCHANGE_ARB }, { WGL_NUMBER_OVERLAYS_ARB, 1 }, { WGL_NUMBER_UNDERLAYS_ARB, 1 },
        { WGL_SUPPORT_GDI_ARB, 1 }, { WGL_SUPPORT_OPENGL_ARB, 0 }, { WGL_DOUBLE_BUFFER_ARB, 0 }, { WGL_STEREO_ARB, 1 },
        { WGL_PIXEL_TYPE_ARB, WGL_TYPE_COLORINDEX_ARB }, { WGL_RED_BITS_ARB, 9 }, { WGL_GREEN_BITS_ARB, 9 },
        { WGL_BLUE_BITS_ARB, 9 }, { WGL_ACCUM_BITS_ARB, 1 }, { WGL_ACCUM_RED_BITS_ARB, 1 }, { WGL_ACCUM_GREEN_BITS_ARB, 1 },
        { WGL_ACCUM_BLUE_BITS_ARB, 1 }, { WGL_ACCUM_ALPHA_BITS_ARB, 1 }, { WGL_AUX_BUFFERS_ARB, 1 },
        { WGL_SAMPLE_BUFFERS_ARB, 1 }, { WGL_SAMPLES_ARB, 1 }, { WGL_DEPTH_BITS_ARB, 25 }, { WGL_STENCIL_BITS_ARB, 9 },
    };
    /* the attributes the extension ignores, and unknown ones: as if not given */
    static const int ignored[][2] = {
        { WGL_NUMBER_PIXEL_FORMATS_ARB, 99 }, { WGL_RED_SHIFT_ARB, 99 }, { WGL_GREEN_SHIFT_ARB, 99 },
        { WGL_BLUE_SHIFT_ARB, 99 }, { WGL_ALPHA_SHIFT_ARB, 99 }, { WGL_TRANSPARENT_ARB, 1 },
        { WGL_TRANSPARENT_RED_VALUE_ARB, 5 }, { WGL_TRANSPARENT_GREEN_VALUE_ARB, 5 }, { WGL_TRANSPARENT_BLUE_VALUE_ARB, 5 },
        { WGL_TRANSPARENT_ALPHA_VALUE_ARB, 5 }, { WGL_TRANSPARENT_INDEX_VALUE_ARB, 5 }, { WGL_SHARE_DEPTH_ARB, 0 },
        { WGL_SHARE_STENCIL_ARB, 0 }, { WGL_SHARE_ACCUM_ARB, 0 }, { 0x2060, 1 }, { 0x2061, 4 }, { 0x200B, 1 },
        { 0x20A0, 1 }, { -5, 3 },
    };
    u32 k, n;
    int got[4];
    WANT("NULL lists", color, ms, NULL, NULL, 16, 1, 2, 3);
    WANT("empty lists", color, ms, empty, fempty, 16, 1, 2, 3);
    WANT("a game's request", color, ms, game, NULL, 16, 1);
    WANT("depth 24", color, ms, d24, NULL, 16, 1, 2);
    WANT("depth 24, stencil 0: the one without stencil first", color, ms, d24s0, NULL, 16, 2, 1);
    WANT("depth 16: the closest first, a tie by number", color, ms, d16, NULL, 16, 3, 1, 2);
    NONE("depth 32", color, ms, d32, NULL, 16);
    WANT("colour 24 (16 at 16 bpp)", color, ms, c24, NULL, 16, 1, 2, 3);
    NONE("colour 64", color, ms, c64, NULL, 16);
    if (c == 32) WANT("alpha 8", color, ms, a8, NULL, 16, 1, 2, 3);
    else NONE("alpha 8 at 16 bpp", color, ms, a8, NULL, 16);
    WANT("stencil 1", color, ms, s1, NULL, 16, 1);
    WANT("the float list as the integer one", color, ms, NULL, fd24s0, 16, 2, 1);
    WANT("a float value to the nearest integer (23.6)", color, ms, NULL, fd23, 16, 1, 2);
    WANT("a float value to the nearest integer (16.4)", color, ms, NULL, fd16, 16, 3, 1, 2);
    WANT("both lists together", color, ms, d24, fs0, 16, 2, 1);
    WANT("at most 1", color, ms, d16, NULL, 1, 3);
    WANT("at most 2", color, ms, NULL, NULL, 2, 1, 2);
    for (k = 0; k < sizeof never / sizeof never[0]; k++) {
        int il[3];
        float fl[3];
        il[0] = never[k][0], il[1] = never[k][1], il[2] = 0;
        fl[0] = (float)never[k][0], fl[1] = (float)never[k][1], fl[2] = 0.0f;
        n = 99;
        CHECKF(gl_pf_choose(color, ms, il, NULL, 4, got, &n) == GL_PF_OK && n == 0, "attribute %x = %d: %u formats",
               never[k][0], never[k][1], n);
        n = 99;
        CHECKF(gl_pf_choose(color, ms, NULL, fl, 4, got, &n) == GL_PF_OK && n == 0, "float attribute %x = %d: %u formats",
               never[k][0], never[k][1], n);
    }
    for (k = 0; k < sizeof ignored / sizeof ignored[0]; k++) {
        int il[5];
        il[0] = ignored[k][0], il[1] = ignored[k][1], il[2] = WGL_DEPTH_BITS_ARB, il[3] = 16, il[4] = 0;
        WANT("an ignored or unknown attribute", color, ms, il, NULL, 16, 3, 1, 2);
    }
    {   /* a boolean is any non-zero value */
        int b2[] = { WGL_DOUBLE_BUFFER_ARB, 2, WGL_SUPPORT_OPENGL_ARB, -1, 0 };
        WANT("booleans 2 and -1", color, ms, b2, NULL, 16, 1, 2, 3);
    }
    /* the pairs end at the first attribute 0, whatever follows */
    {
        int stop[] = { WGL_DEPTH_BITS_ARB, 16, 0, 0, WGL_DEPTH_BITS_ARB, 32, 0 };
        WANT("the list ends at attribute 0", color, ms, stop, NULL, 16, 3, 1, 2);
    }
    /* nMaxFormats 0, and the places for the answer */
    n = 99;
    CHECK(gl_pf_choose(color, ms, NULL, NULL, 0, NULL, &n) == GL_PF_OK && n == 0);
    n = 99;
    CHECK(gl_pf_choose(color, ms, NULL, NULL, 1, NULL, &n) == GL_PF_E_PARAM && n == 0);
    CHECK(gl_pf_choose(color, ms, NULL, NULL, 1, got, NULL) == GL_PF_E_PARAM);
}

/* WP0's reading, section 6 (a): each program's list as it passes it */
static void nehe(u32 color, int ms, int samples, int *got, u32 *n)
{
    int il[] = { WGL_DRAW_TO_WINDOW_ARB, 1, WGL_SUPPORT_OPENGL_ARB, 1, WGL_ACCELERATION_ARB, WGL_FULL_ACCELERATION_ARB,
                 WGL_COLOR_BITS_ARB, 24, WGL_ALPHA_BITS_ARB, 8, WGL_DEPTH_BITS_ARB, 16, WGL_STENCIL_BITS_ARB, 0,
                 WGL_DOUBLE_BUFFER_ARB, 1, WGL_SAMPLE_BUFFERS_ARB, 1, WGL_SAMPLES_ARB, 4, 0, 0 };
    float fl[] = { 0.0f, 0.0f };
    il[19] = samples;
    *n = 99;
    CHECK(gl_pf_choose(color, ms, il, fl, 1, got, n) == GL_PF_OK);
}

static void sof2(u32 color, int ms, int samples, u32 depth, u32 stencil, int *got, u32 *n)
{
    int c32 = color == GL_DRV_COLOR_BGRA8;
    int il[] = { WGL_COLOR_BITS_ARB, c32 ? 24 : 16, WGL_ALPHA_BITS_ARB, c32 ? 8 : 0, WGL_DEPTH_BITS_ARB, (int)depth,
                 WGL_STENCIL_BITS_ARB, (int)stencil, WGL_SAMPLES_ARB, samples, WGL_DRAW_TO_WINDOW_ARB, 1,
                 WGL_ACCELERATION_ARB, WGL_FULL_ACCELERATION_ARB, WGL_DOUBLE_BUFFER_ARB, 1, WGL_SAMPLE_BUFFERS_ARB, 1, 0, 0 };
    float fl[] = { 0.0f, 0.0f };
    *n = 99;
    CHECK(gl_pf_choose(color, ms, il, fl, 2, got, n) == GL_PF_OK);
}

/* the T-buffer path: the count with format 0, then the list with the 3dfx
 * attributes, no float list, as many as the count */
static void serious(u32 color, int ms, int *got, u32 *n)
{
    int c32 = color == GL_DRV_COLOR_BGRA8, count = -1;
    int il[] = { WGL_DRAW_TO_WINDOW_ARB, 1, WGL_SUPPORT_OPENGL_ARB, 1, WGL_DOUBLE_BUFFER_ARB, 1,
                 WGL_PIXEL_TYPE_ARB, WGL_TYPE_RGBA_ARB, WGL_COLOR_BITS_ARB, c32 ? 32 : 16, WGL_DEPTH_BITS_ARB, 0,
                 0x2060, 1, 0x2061, 2, 0, 0 };
    CHECK(gl_pf_attrib(0, color, ms, 0, WGL_NUMBER_PIXEL_FORMATS_ARB, &count) == GL_PF_OK && count == (int)gl_pf_count(color, ms));
    *n = 99;
    CHECK(gl_pf_choose(color, ms, il, NULL, (u32)count, got, n) == GL_PF_OK);
}

static void programs(u32 color, int ms, int with_samples)
{
    int got[16], c32 = color == GL_DRV_COLOR_BGRA8;
    u32 n;
    /* NeHe lesson 46: 4 samples, then 2; colour >= 24 and alpha 8: none at 16 bpp */
    nehe(color, ms, 4, got, &n);
    if (with_samples && c32) CHECKF(n == 1 && got[0] == 9, "NeHe 46 4x: %u formats, the first %d (want 9: depth 16, 4x)", n, got[0]);
    else CHECKF(n == 0, "NeHe 46 4x: %u formats", n);
    nehe(color, ms, 2, got, &n);
    if (with_samples && c32) CHECKF(n == 1 && got[0] == 6, "NeHe 46 2x: %u formats, the first %d (want 6)", n, got[0]);
    else CHECKF(n == 0, "NeHe 46 2x: %u formats", n);
    /* Soldier of Fortune II at its installed settings (32: depth 24, stencil 8), nMaxFormats 2 */
    if (c32) {
        static const struct { int samples; u32 n; int first, second; } sof[] = {
            { 1, 2, 4, 7 }, { 2, 2, 4, 7 }, { 3, 2, 7, 10 }, { 4, 2, 7, 10 }, { 8, 1, 10, 0 }, { 16, 0, 0, 0 },
        };
        u32 k;
        for (k = 0; k < sizeof sof / sizeof sof[0]; k++) {
            sof2(color, ms, sof[k].samples, 24, 8, got, &n);
            if (with_samples)
                CHECKF(n == sof[k].n && (n < 1 || got[0] == sof[k].first) && (n < 2 || got[1] == sof[k].second),
                       "SoF2 r_ext_multisample %d: %u formats: %d %d, want %u: %d %d", sof[k].samples, n, got[0], got[1],
                       sof[k].n, sof[k].first, sof[k].second);
            else
                CHECKF(n == 0, "SoF2 r_ext_multisample %d: %u formats", sof[k].samples, n);
        }
    } else {
        /* at 16 bpp (its depth and stencil there not read: 16 and 0) */
        sof2(color, ms, 4, 16, 0, got, &n);
        if (with_samples) CHECKF(n == 2 && got[0] == 9 && got[1] == 8, "SoF2 16 bpp 4x: %u formats: %d %d", n, got[0], got[1]);
        else CHECKF(n == 0, "SoF2 16 bpp 4x: %u formats", n);
    }
    /* the Serious Engine: a plain format first (depth 0 asked: the depth-16 one, the closest) */
    serious(color, ms, got, &n);
    CHECKF(n == gl_pf_count(color, ms) && got[0] == 3, "Serious Engine: %u formats, the first %d", n, got[0]);
    if (with_samples) {
        static const int order[12] = { 3, 6, 9, 12, 1, 2, 4, 5, 7, 8, 10, 11 };
        CHECKF(n == 12 && !memcmp(got, order, sizeof order), "Serious Engine: the order %d %d %d %d %d %d ...", got[0], got[1],
               got[2], got[3], got[4], got[5]);
    }
}

/* the formats with samples counted (GL_OPT_EXT_TEST, GlMsFormats on) */
static void choose_samples(u32 color)
{
    int game[] = { WGL_DRAW_TO_WINDOW_ARB, 1, WGL_SUPPORT_OPENGL_ARB, 1, WGL_DOUBLE_BUFFER_ARB, 1,
                   WGL_DEPTH_BITS_ARB, 24, WGL_STENCIL_BITS_ARB, 8, 0 };
    int s0[] = { WGL_SAMPLES_ARB, 0, 0 };
    int sb0[] = { WGL_SAMPLE_BUFFERS_ARB, 0, 0 };
    int sb1[] = { WGL_SAMPLE_BUFFERS_ARB, 1, 0 };
    int s2[] = { WGL_SAMPLES_ARB, 2, 0 };
    int s5[] = { WGL_SAMPLES_ARB, 5, 0 };
    int s9[] = { WGL_SAMPLES_ARB, 9, 0 };
    int sb2[] = { WGL_SAMPLE_BUFFERS_ARB, 2, 0 };
    int sb1s8d16[] = { WGL_SAMPLE_BUFFERS_ARB, 1, WGL_SAMPLES_ARB, 8, WGL_DEPTH_BITS_ARB, 16, WGL_STENCIL_BITS_ARB, 0, 0 };
    float fs4[] = { (float)WGL_SAMPLE_BUFFERS_ARB, 1.0f, (float)WGL_SAMPLES_ARB, 4.0f, 0.0f };
    WANT("NULL lists", color, 1, NULL, NULL, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12);
    WANT("a game's request: the plain format first", color, 1, game, NULL, 16, 1, 4, 7, 10);
    WANT("samples 0: the plain formats first, then the fewest", color, 1, s0, NULL, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12);
    WANT("sample buffers 0", color, 1, sb0, NULL, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12);
    WANT("sample buffers 1", color, 1, sb1, NULL, 16, 4, 5, 6, 7, 8, 9, 10, 11, 12);
    WANT("samples 2: the fewest at least 2 first", color, 1, s2, NULL, 16, 4, 5, 6, 7, 8, 9, 10, 11, 12);
    WANT("samples 5", color, 1, s5, NULL, 16, 10, 11, 12);
    NONE("samples 9", color, 1, s9, NULL, 16);
    NONE("sample buffers 2", color, 1, sb2, NULL, 16);
    WANT("8x, depth 16, no stencil", color, 1, sb1s8d16, NULL, 16, 12, 11, 10);
    WANT("the float list: 4x", color, 1, NULL, fs4, 16, 7, 8, 9, 10, 11, 12);
}

int main(void)
{
    static const u32 colors[2] = { GL_DRV_COLOR_BGRA8, GL_DRV_COLOR_B5G6R5 };
    int got[4];
    u32 k, n, n0;
    /* the guest's build: the formats gl/caps.c reports (three while the
     * nine with samples are pending, twelve once they are reported), the
     * plain three with GlMsFormats = 0 */
    gl_scr.options = 0;
    n0 = gl_caps_pf_count();
    CHECKF(n0 == 3 || n0 == 12, "the guest's build: %u formats", n0);
    for (k = 0; k < 2; k++) {
        formats_and_attribs(colors[k], 1, n0);
        formats_and_attribs(colors[k], 0, 3);
        if (n0 == 12) choose_samples(colors[k]);
        else choose_plain(colors[k], 1);
        choose_plain(colors[k], 0);
        programs(colors[k], 1, n0 == 12);
    }
    /* a NaN or out-of-range float attribute or value is taken as 0 or
     * clamped (no float-to-int undefined behaviour): a NaN id ends nothing
     * and matches nothing, so every format comes back (at most 4) */
    {
        float fl[5];
        volatile float zero = 0.0f;
        fl[0] = zero / zero, fl[1] = 1.0f, fl[2] = (float)0x2022 /* WGL_DEPTH_BITS_ARB */, fl[3] = 1e30f, fl[4] = 0.0f;
        n = 99;
        CHECKF(gl_pf_choose(colors[0], 1, NULL, fl, 4, got, &n) == GL_PF_OK && n == 0,
               "a NaN id and a depth of 1e30: %u formats (none has 2^31 depth bits)", n);
        fl[0] = 1.0f, fl[1] = zero / zero, fl[2] = 0.0f;
        n = 99;
        CHECKF(gl_pf_choose(colors[0], 1, NULL, fl, 4, got, &n) == GL_PF_OK && n == (n0 < 4 ? n0 : 4),
               "an unknown id with a NaN value: %u formats", n);
    }
    /* the formats with samples (pending ones count under GL_OPT_EXT_TEST) */
    gl_scr.options = GL_OPT_EXT_TEST;
    CHECK(gl_caps_pf_count() == 12);
    for (k = 0; k < 2; k++) {
        formats_and_attribs(colors[k], 1, 12);
        choose_samples(colors[k]);
        programs(colors[k], 1, 1);
        /* GlMsFormats = 0: the plain three */
        formats_and_attribs(colors[k], 0, 3);
        choose_plain(colors[k], 0);
        programs(colors[k], 0, 0);
    }
    /* no formats on this desktop (8 bpp, GlOff: the shell's colour 0), or a colour gl/ does not know */
    for (k = 0; k < 2; k++) {
        u32 color = k ? 7u : 0u;
        int v = -1;
        struct gl_pf_desc d;
        CHECK(gl_pf_count(color, 1) == 0 && gl_pf_describe(1, color, 1, &d) != 0);
        CHECK(gl_pf_attrib(0, color, 1, 0, WGL_NUMBER_PIXEL_FORMATS_ARB, &v) == GL_PF_OK && v == 0);
        CHECK(gl_pf_attrib(1, color, 1, 0, WGL_DEPTH_BITS_ARB, &v) == GL_PF_E_FORMAT);
        n = 99;
        CHECK(gl_pf_choose(color, 1, NULL, NULL, 4, got, &n) == GL_PF_OK && n == 0);
    }
    /* the rows DrvGetProcAddress asks for: in force under GL_OPT_EXT_TEST,
     * pending or reported */
    gl_scr.options = 0;
    CHECK(gl_drv_has_ext("WGL_EXT_swap_control") && gl_drv_has_ext("GL_ARB_multitexture"));
    CHECK(!gl_drv_has_ext(NULL) && !gl_drv_has_ext("WGL_no_such_extension") && !gl_drv_has_ext(""));
    gl_scr.options = GL_OPT_EXT_TEST;
    CHECK(gl_drv_has_ext("WGL_ARB_extensions_string") && gl_drv_has_ext("WGL_EXT_extensions_string") &&
          gl_drv_has_ext("WGL_ARB_pixel_format") && gl_drv_has_ext("WGL_ARB_multisample"));
    gl_scr.options = GL_OPT_EXT_TEST | GL_OPT_CORE_ONLY;
    CHECK(!gl_drv_has_ext("WGL_ARB_pixel_format") && !gl_drv_has_ext("WGL_EXT_swap_control"));
    gl_scr.options = 0;
    printf("test_gl_pf: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
