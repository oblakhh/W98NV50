/* SPDX-License-Identifier: MIT */
/*
 * msprobe.c - gl-gpu msprobe: what the card does with a pixel format's
 * samples (docs/history/plans/msaa-plan.md WP2, section 8, A1-A7), kept as a test.
 * gl/ draws through its GL entries into a drawable of 2, 4 or 8 samples
 * (desc.samples, 64x32 BGRA8 d24s8); then the multisampled colour buffer
 * is copied raw by M2MF into the staging buffer and judged per sample
 * (the 2026-11-16 probe of docs/hw/3d.md "In OpenGL" made a test). The
 * models are GL 1.3's (3.2.1, 3.3.2, 3.4.4, 3.5.6, 4.1.3, 4.1.10); what
 * the specification leaves open is printed as info lines.
 *
 *   a2c     A1: MULTISAMPLE_CTRL's alpha to coverage: the samples each
 *           alpha from 0 to 1 in 32nds covers in 4x4 pixels (the counts,
 *           the masks, whether they vary across pixels); none at 0, all
 *           at 1, monotone, the mean within one sample of alpha x N; ANDed
 *           with MSAA_MASK
 *   a2one   A2: alpha to one: the alpha written is 1, the colour kept, the
 *           coverage still from the fragment's alpha; what blending and
 *           the alpha test see (4.1.3 runs before both)
 *   mask    A3: glSampleCoverage's masks (P-D8) on interior pixels, every
 *           k/N and inverted, and with alpha to coverage
 *   batch   A4: GL_MULTISAMPLE and the coverage changed between draws of
 *           one batch take effect at the next draw
 *   smooth  A5: point, line and polygon smoothing with GL_MULTISAMPLE off
 *           (MULTISAMPLE_ENABLE 0): every sample of a pixel alike, the
 *           smoothed coverage there; and what POINT_SMOOTH_ENABLE does to
 *           a point rasterized by samples (info)
 *   points  A6: points by the OGL rule with MULTISAMPLE_ENABLE 0: whole
 *           pixels, GL's aliased squares
 *   time    A7: the resolve and the swap's copy at 1024x768 for a pixel
 *           format's samples and for forced FSAA's, 200 of each
 */
#include "msprobe.h"
#include "gl_int.h"
#include "msaa.h"
#include "pb_nv50.h"
#include "hw/nv50_3d.h"
#include "nv50_classes.h"
#include "os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define G_(n) ((gl_pfn_##n)gl_entry_table[GL_E_##n])
#define PW 64
#define PH 32

static unsigned *n_checks, *n_fails;
static u32 lv;                          /* the level of the part that runs */
static gl_pfn_SampleCoverage sample_coverage;

static void say(int ok, const char *fmt, ...)
{
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    (*n_checks)++;
    if (!ok) (*n_fails)++;
    printf("gl-gpu: %s msprobe %ux %s\n", ok ? "ok  " : "FAIL", lv, line);
    fflush(stdout);
}

static void info(const char *fmt, ...)
{
    char line[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    printf("gl-gpu: info msprobe %ux %s\n", lv, line);
    fflush(stdout);
}

/* ------------------------------------------------------------ the drawable and the dump */

static struct gl_context *cx;
static struct gl_drawable *dw;

static int open_ms(u32 samples, u32 w, u32 h)
{
    struct gl_drawable_desc d;
    d.width = w;
    d.height = h;
    d.color = GL_DRV_COLOR_BGRA8;
    d.depth_bits = 24;
    d.stencil_bits = 8;
    d.samples = samples;
    if (!(cx = gl_drv_context_create()) || !(dw = gl_drv_drawable_create(&d)) || gl_drv_make_current(cx, dw)) return 1;
    G_(MatrixMode)(GL_PROJECTION);
    G_(LoadIdentity)();
    G_(Ortho)(0.0, (GLdouble)w, 0.0, (GLdouble)h, -1.0, 1.0);
    G_(MatrixMode)(GL_MODELVIEW);
    G_(LoadIdentity)();
    G_(Disable)(GL_DITHER);
    return 0;
}

static void close_ms(void)
{
    gl_drv_make_current(NULL, NULL);
    if (dw) gl_drv_drawable_destroy(dw);
    if (cx) gl_drv_context_destroy(cx);
    dw = NULL;
    cx = NULL;
}

static void clear_black(void)
{
    G_(ClearColor)(0.0f, 0.0f, 0.0f, 0.0f);
    G_(Clear)(GL_COLOR_BUFFER_BIT);
}

static u32 dump_pitch;

/* the multisampled colour buffer raw into the staging buffer */
static void dump(void)
{
    struct gl_drawable *dr = dw;
    u32 W = dr->d.width << dr->ms_x, H = dr->d.height << dr->ms_y;
    dump_pitch = (W * 4 + 63) & ~63u;
    gl_validate(cx);                    /* the queued draws (a bound drawable) */
    pb_space(gl_scr.pb, 4 + PB_NV50_M2MF_OUT_WORDS);
    pb_method1(gl_scr.pb, NV50_SUBCH_3D, NV50_3D_GRAPH_SERIALIZE, 0);
    pb_nv50_m2mf_out(gl_scr.pb, gl_scr.staging.gpu, dump_pitch, dr->msc.gpu, 0, W, H, 0, 0, W, H, 4);
    gl_idle();
}

/* sample s of GL pixel (x, y) (y up) as stored: B, G, R, A */
static const u8 *smp(u32 x, u32 y, u32 s)
{
    u32 ex = 0, ey = 0, row = dw->d.height - 1 - y;
    nv50_ms_sample_pos(dw->ms, s, NULL, NULL, &ex, &ey);
    return (const u8 *)gl_scr.staging.cpu + ((u64)(row << dw->ms_y) + ey) * dump_pitch + (((x << dw->ms_x) + ex) * 4);
}

/* the samples of pixel (x, y) whose red is above half */
static u32 cov(u32 x, u32 y)
{
    u32 s, m = 0;
    for (s = 0; s < dw->ms; s++)
        if (smp(x, y, s)[2] > 127) m |= 1u << s;
    return m;
}

static u32 popc(u32 v)
{
    u32 n = 0;
    while (v) { n += v & 1u; v >>= 1; }
    return n;
}

/* do the samples of pixel (x, y) differ (any channel by more than 1) */
static int split(u32 x, u32 y)
{
    u32 s, k;
    for (s = 1; s < dw->ms; s++)
        for (k = 0; k < 4; k++) {
            int d = (int)smp(x, y, s)[k] - (int)smp(x, y, 0)[k];
            if (d > 1 || d < -1) return 1;
        }
    return 0;
}

static void rect(double x0, double y0, double x1, double y1)
{
    G_(Rectf)((GLfloat)x0, (GLfloat)y0, (GLfloat)x1, (GLfloat)y1);
}

static u32 mask_of(u32 n, double v, int inv)
{
    u32 k = (u32)(v * n), m = (1u << k) - 1u;
    return (inv ? ~m : m) & ((1u << n) - 1u);
}

/* ------------------------------------------------------------ A1: alpha to coverage */

static void part_a2c(void)
{
    u32 i, n = dw->ms, x, y;
    double prev = -1.0;
    int mono = 1, ends = 1, near = 1, varies = 0;
    char line[400];
    clear_black();
    G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    for (i = 0; i <= 32; i++) {         /* block i: 4x4 pixels at (4 (i % 16), 4 (i / 16)), alpha i/32 */
        G_(Color4f)(1.0f, 1.0f, 1.0f, (GLfloat)i / 32.0f);
        rect(4.0 * (i % 16), 4.0 * (i / 16), 4.0 * (i % 16) + 4.0, 4.0 * (i / 16) + 4.0);
    }
    G_(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    dump();
    for (i = 0; i <= 32; i++) {
        u32 bx = 4 * (i % 16), by = 4 * (i / 16), sum = 0, lo = 99, hi = 0, masks[16], nm = 0, k;
        unsigned o = 0;
        double mean, want = n * (double)i / 32.0;
        for (y = by; y < by + 4; y++)
            for (x = bx; x < bx + 4; x++) {
                u32 m = cov(x, y), c = popc(m);
                sum += c;
                if (c < lo) lo = c;
                if (c > hi) hi = c;
                for (k = 0; k < nm && masks[k] != m; k++) ;
                if (k == nm) masks[nm++] = m;
            }
        mean = sum / 16.0;
        if (mean + 1e-9 < prev) mono = 0;
        prev = mean;
        if ((i == 0 && sum != 0) || (i == 32 && sum != 16 * n)) ends = 0;
        if (mean > want + 1.0 + 1e-9 || mean < want - 1.0 - 1e-9) near = 0;
        if (nm > 1) varies = 1;
        o += (unsigned)snprintf(line + o, sizeof line - o, "alpha %2u/32: mean %.2f of %u samples (%u..%u), masks", i, mean,
                                n, lo, hi);
        for (k = 0; k < nm && o < sizeof line - 8; k++) o += (unsigned)snprintf(line + o, sizeof line - o, " %02x", masks[k]);
        info("a2c %s", line);
    }
    say(ends, "a2c: alpha 0 covers no sample, alpha 1 every sample");
    say(mono, "a2c: the samples covered grow with alpha (the mean of 4x4 pixels)");
    say(near, "a2c: the mean within one sample of alpha x %u", n);
    info("a2c: the masks %s across the 4x4 pixels of one alpha", varies ? "vary (a dither)" : "are the same");
    /* ANDed with the sample mask (4.1.3: the coverage, then the coverage mask) */
    {
        int inv, bad = 0;
        u32 got = 0, want = 0;
        clear_black();
        G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
        G_(Enable)(GL_SAMPLE_COVERAGE);
        for (inv = 0; inv < 2; inv++) {
            sample_coverage(0.5f, (GLboolean)inv);
            G_(Color4f)(1.0f, 1.0f, 1.0f, 1.0f);
            rect(0.0 + 8 * inv, 16.0, 4.0 + 8 * inv, 20.0);
            G_(Color4f)(1.0f, 1.0f, 1.0f, 0.5f);
            rect(0.0 + 8 * inv, 24.0, 4.0 + 8 * inv, 28.0);
        }
        G_(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
        G_(Disable)(GL_SAMPLE_COVERAGE);
        dump();
        for (inv = 0; inv < 2; inv++)
            for (y = 16; y < 20; y++)
                for (x = 8 * (u32)inv; x < 8 * (u32)inv + 4; x++) {
                    u32 m = cov(x, y), w = mask_of(n, 0.5, inv), m2 = cov(x, y + 8);
                    if (m != w || (m2 & ~w)) {
                        if (!bad) { got = m << 8 | m2; want = w; }
                        bad++;
                    }
                }
        say(bad == 0, "a2c: ANDed with MSAA_MASK: alpha 1 covers exactly the mask, alpha 1/2 inside it (%d pixels off; "
            "first %04x, mask %02x)", bad, got, want);
    }
}

/* ------------------------------------------------------------ A2: alpha to one */

static void part_a2one(void)
{
    u32 n = dw->ms, x, y, s;
    int bad = 0, cnt = 0;
    clear_black();
    G_(Enable)(GL_SAMPLE_ALPHA_TO_ONE);
    G_(Color4ub)(200, 100, 50, 64);     /* alpha 1/4 */
    rect(0, 0, 8, 8);
    /* coverage still from the fragment's alpha (both on) */
    G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    G_(Color4ub)(200, 100, 50, 128);
    rect(8, 0, 16, 8);
    G_(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    /* blending over grey: 4.1.3 comes before blending (GL: alpha 1, the colour itself) */
    G_(Color4ub)(128, 128, 128, 255);
    G_(Disable)(GL_SAMPLE_ALPHA_TO_ONE);
    rect(16, 0, 24, 8);
    G_(Enable)(GL_SAMPLE_ALPHA_TO_ONE);
    G_(Enable)(GL_BLEND);
    G_(BlendFunc)(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    G_(Color4ub)(255, 255, 255, 64);
    rect(16, 0, 24, 8);
    G_(Disable)(GL_BLEND);
    G_(BlendFunc)(GL_ONE, GL_ZERO);
    /* the alpha test after 4.1.3 (GL: alpha 1 passes GL_GREATER 0.5) */
    G_(Enable)(GL_ALPHA_TEST);
    G_(AlphaFunc)(GL_GREATER, 0.5f);
    G_(Color4ub)(255, 255, 255, 64);
    rect(24, 0, 32, 8);
    G_(Disable)(GL_ALPHA_TEST);
    G_(AlphaFunc)(GL_ALWAYS, 0.0f);
    G_(Disable)(GL_SAMPLE_ALPHA_TO_ONE);
    dump();
    for (y = 1; y < 7; y++)
        for (x = 1; x < 7; x++)
            for (s = 0; s < n; s++) {
                const u8 *p = smp(x, y, s);
                if (p[3] != 255 || p[2] != 200 || p[1] != 100 || p[0] != 50) bad++;
            }
    say(bad == 0, "a2one: every sample of an alpha-1/4 rectangle written with alpha 255 and its colour (%d samples off; "
        "sample 0 of (4,4): %u %u %u %u)", bad, smp(4, 4, 0)[2], smp(4, 4, 0)[1], smp(4, 4, 0)[0], smp(4, 4, 0)[3]);
    for (bad = 0, y = 1; y < 7; y++)
        for (x = 9; x < 15; x++) {
            u32 m = cov(x, y);
            cnt += (int)popc(m);
            for (s = 0; s < n; s++)
                if ((m >> s) & 1u) {
                    if (smp(x, y, s)[3] != 255) bad++;
                } else if (smp(x, y, s)[3] != 0) {
                    bad++;
                }
        }
    say(bad == 0 && cnt > 0 && cnt < 36 * (int)n, "a2one with alpha to coverage: alpha 1/2 covers %d of %d samples, each "
        "written with alpha 255 (%d off)", cnt, 36 * (int)n, bad);
    info("a2one: alpha-1/4 white blended SRC_ALPHA over grey 128: %u %u %u (GL: 255 255 255; 159 if blending took the "
         "fragment's alpha)", smp(20, 4, 0)[2], smp(20, 4, 0)[1], smp(20, 4, 0)[0]);
    info("a2one: alpha-1/4 white under GL_GREATER 0.5: %s (GL: drawn, 4.1.3 before the alpha test)",
         smp(28, 4, 0)[2] > 127 ? "drawn" : "not drawn");
}

/* ------------------------------------------------------------ A3: the sample mask */

static void part_mask(void)
{
    u32 n = dw->ms, k, x, y;
    int inv, bad = 0;
    char first[80] = "";
    G_(Enable)(GL_SAMPLE_COVERAGE);
    for (inv = 0; inv < 2; inv++) {
        clear_black();
        for (k = 0; k <= n; k++) {
            sample_coverage((GLfloat)k / (GLfloat)n, (GLboolean)inv);
            G_(Color4f)(1.0f, 1.0f, 1.0f, 1.0f);
            rect(4.0 * k, 0, 4.0 * k + 4, 4);
        }
        dump();
        for (k = 0; k <= n; k++)
            for (y = 0; y < 4; y++)
                for (x = 4 * k; x < 4 * k + 4; x++)
                    if (cov(x, y) != mask_of(n, (double)k / n, inv)) {
                        if (!bad) snprintf(first, sizeof first, "%u/%u%s: %02x, want %02x", k, n, inv ? " inverted" : "", cov(x, y),
                                           mask_of(n, (double)k / n, inv));
                        bad++;
                    }
    }
    G_(Disable)(GL_SAMPLE_COVERAGE);
    sample_coverage(1.0f, GL_FALSE);
    say(bad == 0, "mask: glSampleCoverage(k/%u) covers the lowest k samples of every interior pixel, inverted the others "
        "(%d pixels off%s%s)", n, bad, bad ? "; first " : "", first);
}

/* ------------------------------------------------------------ A4: changes inside a batch */

static void part_batch(void)
{
    u32 n = dw->ms, x, y, part = 0, whole = 1, bad = 0;
    u32 kicks = gl_scr.st_kicks;
    clear_black();
    G_(Color4f)(1.0f, 1.0f, 1.0f, 1.0f);
    G_(Begin)(GL_TRIANGLES);            /* GL_MULTISAMPLE on: edges by samples */
    G_(Vertex2f)(1.5f, 1.4f); G_(Vertex2f)(19.3f, 1.4f); G_(Vertex2f)(1.5f, 14.7f);   /* legs between samples */
    G_(End)();
    G_(Disable)(GL_MULTISAMPLE);
    G_(Begin)(GL_TRIANGLES);            /* off: whole pixels */
    G_(Vertex2f)(22.5f, 1.4f); G_(Vertex2f)(40.3f, 1.4f); G_(Vertex2f)(22.5f, 14.7f);
    G_(End)();
    G_(Enable)(GL_MULTISAMPLE);
    G_(Enable)(GL_SAMPLE_COVERAGE);
    sample_coverage(0.5f, GL_TRUE);
    rect(44, 2, 52, 10);                /* the mask from the next draw on */
    G_(Disable)(GL_SAMPLE_COVERAGE);
    sample_coverage(1.0f, GL_FALSE);
    rect(54, 2, 62, 10);
    say(gl_scr.st_kicks == kicks, "batch: the four draws and three changes in one batch (%u kicks)", gl_scr.st_kicks - kicks);
    dump();
    for (y = 0; y < 16; y++)
        for (x = 0; x < 21; x++) {
            u32 c = popc(cov(x, y));
            if (c > 0 && c < n) part++;
        }
    for (y = 0; y < 16; y++)
        for (x = 21; x < 42; x++) {
            u32 c = cov(x, y);
            if (c != 0 && c != (1u << n) - 1u) whole = 0;
        }
    for (y = 3; y < 9; y++)
        for (x = 45; x < 51; x++)
            if (cov(x, y) != mask_of(n, 0.5, 1) || cov(x + 10, y) != (1u << n) - 1u) bad++;
    say(part > 0 && whole, "batch: GL_MULTISAMPLE off between two triangles: the first's edges by samples (%u pixels in "
        "part), the second's whole pixels (%s)", part, whole ? "yes" : "no");
    say(bad == 0, "batch: the coverage changed between two rectangles: the first under the inverted half, the second every "
        "sample (%u pixels off)", bad);
}

/* ------------------------------------------------------------ A5: smoothing with GL_MULTISAMPLE off */

static void smooth_one(int what)
{
    static const char *const nm[3] = { "line (width 3)", "point (size 7)", "polygon" };
    u32 x, y, sp = 0, partial = 0, lit = 0;
    clear_black();
    G_(Enable)(GL_BLEND);
    G_(BlendFunc)(GL_SRC_ALPHA, GL_ONE);
    G_(Color4f)(1.0f, 1.0f, 1.0f, 1.0f);
    if (what == 0) {
        G_(Enable)(GL_LINE_SMOOTH);
        G_(LineWidth)(3.0f);
        G_(Begin)(GL_LINES);
        G_(Vertex2f)(3.3f, 4.1f); G_(Vertex2f)(58.6f, 25.7f);
        G_(End)();
    } else if (what == 1) {
        G_(Enable)(GL_POINT_SMOOTH);
        G_(PointSize)(7.0f);
        G_(Begin)(GL_POINTS);
        G_(Vertex2f)(20.3f, 15.6f);
        G_(End)();
    } else {
        G_(Enable)(GL_POLYGON_SMOOTH);
        G_(Begin)(GL_TRIANGLES);
        G_(Vertex2f)(6.3f, 5.7f); G_(Vertex2f)(54.6f, 12.2f); G_(Vertex2f)(21.1f, 28.8f);
        G_(End)();
    }
    G_(Disable)(GL_LINE_SMOOTH);
    G_(Disable)(GL_POINT_SMOOTH);
    G_(Disable)(GL_POLYGON_SMOOTH);
    G_(LineWidth)(1.0f);
    G_(PointSize)(1.0f);
    G_(Disable)(GL_BLEND);
    G_(BlendFunc)(GL_ONE, GL_ZERO);
    dump();
    for (y = 0; y < PH; y++)
        for (x = 0; x < PW; x++) {
            u32 v = smp(x, y, 0)[2];
            if (split(x, y)) sp++;
            if (v > 8 && v < 247) partial++;
            if (v) lit++;
        }
    say(sp == 0 && partial > 0, "smooth %s with GL_MULTISAMPLE off: every sample of a pixel alike (%u pixels split), "
        "smoothed (%u of %u lit pixels in part)", nm[what], sp, partial, lit);
}

/* POINT_SMOOTH_ENABLE and LINE_SMOOTH_ENABLE sent by hand on a target
 * rasterized by samples (gl/ sends neither then): what the samples get
 * (GL 1.3 3.3.2: the samples inside the point's circle, whatever
 * POINT_SMOOTH says) */
static void smooth_ms(u32 rule)
{
    u32 x, y, s, n = dw->ms, cnt = 0, sq = 0, ci = 0, partial = 0, sp = 0;
    double px = 20.3, py = 15.6, size = 9.0;
    clear_black();
    G_(PointSize)((GLfloat)size);
    G_(Color4f)(1.0f, 1.0f, 1.0f, 1.0f);
    gl_validate(cx);
    pb_space(gl_scr.pb, 4);
    pb_method1(gl_scr.pb, NV50_SUBCH_3D, NV50_3D_POINT_SMOOTH_ENABLE, 1);
    pb_method1(gl_scr.pb, NV50_SUBCH_3D, NV50_3D_POINT_RASTER_RULES, rule);
    G_(Begin)(GL_POINTS);
    G_(Vertex2f)((GLfloat)px, (GLfloat)py);
    G_(End)();
    G_(PointSize)(1.0f);                /* GL_D_RAST again: the next draw sends gl/'s values */
    cx->dirty |= GL_D_MS;
    dump();
    for (y = 0; y < PH; y++)
        for (x = 0; x < PW; x++) {
            u32 v = smp(x, y, 0)[2];
            if (split(x, y)) sp++;
            for (s = 0; s < n; s++) {
                u32 x16 = 8, y16 = 8;
                double sx, sy, dx, dy;
                nv50_ms_sample_pos(n, s, &x16, &y16, NULL, NULL);
                sx = x + x16 / 16.0;
                sy = y + 1.0 - y16 / 16.0;
                dx = sx - px;
                dy = sy - py;
                if (smp(x, y, s)[2] > 127) cnt++;
                if (dx >= -size / 2 && dx < size / 2 && dy >= -size / 2 && dy < size / 2) sq++;
                if (dx * dx + dy * dy < size * size / 4) ci++;
                if (smp(x, y, s)[2] > 8 && smp(x, y, s)[2] < 247) partial++;
            }
            (void)v;
        }
    info("smooth: POINT_SMOOTH_ENABLE 1, POINT_RASTER_RULES %s, multisample on, size 9: %u samples lit (the square's %u, "
         "the circle's %u), %u samples in part, %u pixels split", rule ? "D3D" : "OGL", cnt, sq, ci, partial, sp);
}

static void part_smooth(void)
{
    int k;
    G_(Disable)(GL_MULTISAMPLE);
    for (k = 0; k < 3; k++) smooth_one(k);
    G_(Enable)(GL_MULTISAMPLE);
    smooth_ms(NV50_3D_POINT_RASTER_RULES_D3D);
    smooth_ms(NV50_3D_POINT_RASTER_RULES_OGL);
}

/* ------------------------------------------------------------ A6: points with GL_MULTISAMPLE off */

static void part_points(void)
{
    static const double pts[6][3] = { { 2.5, 2.5, 1 }, { 10.25, 2.5, 1 }, { 14.5, 2.75, 1 }, { 18.0, 2.0, 1 },
                                      { 30.5, 10.5, 3 }, { 44.0, 10.0, 4 } };
    u32 x, y, i, notwhole = 0, wrong = 0;
    char first[80] = "";
    G_(Disable)(GL_MULTISAMPLE);
    clear_black();
    G_(Color4f)(1.0f, 1.0f, 1.0f, 1.0f);
    for (i = 0; i < 6; i++) {
        G_(PointSize)((GLfloat)pts[i][2]);
        G_(Begin)(GL_POINTS);
        G_(Vertex2f)((GLfloat)pts[i][0], (GLfloat)pts[i][1]);
        G_(End)();
    }
    G_(PointSize)(1.0f);
    G_(Enable)(GL_MULTISAMPLE);
    dump();
    for (y = 0; y < PH; y++)
        for (x = 0; x < PW; x++) {
            u32 m = cov(x, y);
            int want = 0;
            if (m != 0 && m != (1u << dw->ms) - 1u) notwhole++;
            for (i = 0; i < 6; i++) {   /* GL 1.1 3.3: the aliased square */
                int w = (int)pts[i][2], x0, y0;
                if (w & 1) {
                    x0 = (int)pts[i][0] - (w - 1) / 2;
                    y0 = (int)pts[i][1] - (w - 1) / 2;
                } else {
                    x0 = (int)(pts[i][0] + 0.5) - w / 2;
                    y0 = (int)(pts[i][1] + 0.5) - w / 2;
                }
                if ((int)x >= x0 && (int)x < x0 + w && (int)y >= y0 && (int)y < y0 + w) want = 1;
            }
            if ((m != 0) != want) {
                if (!wrong) snprintf(first, sizeof first, "first %u,%u: %02x", x, y, m);
                wrong++;
            }
        }
    say(notwhole == 0 && wrong == 0, "points: OGL rule with GL_MULTISAMPLE off: whole pixels (%u split), GL's aliased "
        "squares (%u pixels off%s%s)", notwhole, wrong, wrong ? "; " : "", first);
}

/* ------------------------------------------------------------ A7: what the resolve and the swap cost */

static double per_us(u64 t0, u64 t1, u32 n)
{
    return (double)(t1 - t0) / n;
}

/* the resolve alone and the swap (resolve and copy) of a 1024x768 drawable,
 * 200 times each; *res, *swp in microseconds */
static int time_one(u32 samples, u32 forced_level, u32 *forced, double *res, double *swp, u32 *got)
{
    struct gl_bo dst;
    struct gl_present pr;
    struct gl_rect rc;
    u32 k, seq = 0;
    u64 t0, t1;
    *forced = forced_level;
    if (open_ms(samples, 1024, 768)) {
        *forced = 0;
        close_ms();
        return 1;
    }
    *forced = 0;
    *got = dw->ms;
    memset(&dst, 0, sizeof dst);
    if (gl_scr.os.bo_alloc(gl_scr.os.ctx, 4096ull * 768, 0, 0, &dst)) {
        close_ms();
        return 1;
    }
    G_(ClearColor)(0.2f, 0.4f, 0.6f, 1.0f);
    G_(Clear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl_validate(cx);
    gl_idle();
    t0 = os_time_us();
    for (k = 0; k < 200; k++) {
        dw->ms_dirty = 1;
        gl_fb_resolve(dw);
    }
    gl_idle();
    t1 = os_time_us();
    *res = per_us(t0, t1, 200);
    rc.x0 = 0; rc.y0 = 0; rc.x1 = 1024; rc.y1 = 768;
    pr.dst = dst.gpu; pr.pitch = 4096; pr.width = 1024; pr.height = 768; pr.color = GL_DRV_COLOR_BGRA8;
    pr.dx = 0; pr.dy = 0; pr.nrect = 1; pr.rect = &rc;
    t0 = os_time_us();
    for (k = 0; k < 200; k++) {
        dw->ms_dirty = 1;
        if (gl_drv_present(dw, &pr, &seq)) break;
    }
    gl_idle();
    t1 = os_time_us();
    *swp = per_us(t0, t1, 200);
    gl_scr.os.bo_free(gl_scr.os.ctx, &dst);
    close_ms();
    return k < 200;
}

static void part_time(u32 *forced)
{
    double r1 = 0, s1 = 0, ra = 0, sa = 0, rf = 0, sf = 0;
    u32 g1 = 0, ga = 0, gf = 0;
    if (time_one(0, 0, forced, &r1, &s1, &g1) || time_one(lv, 0, forced, &ra, &sa, &ga) ||
        time_one(0, lv, forced, &rf, &sf, &gf)) {
        say(0, "time: the 1024x768 drawables");
        return;
    }
    info("time: 1024x768x32, 200 each: the pixel format's %ux (got %ux): resolve %.3f ms, swap %.3f ms; forced %ux (got "
         "%ux): resolve %.3f ms, swap %.3f ms; one sample: swap %.3f ms", lv, ga, ra / 1000.0, sa / 1000.0, lv, gf,
         rf / 1000.0, sf / 1000.0, s1 / 1000.0);
    say(ga == lv && gf == lv && ra < rf * 1.15 + 20.0 && sa < sf * 1.15 + 20.0,
        "time: the pixel format's resolve and swap cost what forced FSAA's do (%.3f/%.3f ms, %.3f/%.3f ms)", ra / 1000.0,
        rf / 1000.0, sa / 1000.0, sf / 1000.0);
}

/* ------------------------------------------------------------ the run */

static int named(int argc, char **argv, const char *what)
{
    int i, any = 0;
    for (i = 0; i < argc; i++) {
        if (argv[i][0] >= '0' && argv[i][0] <= '9') continue;
        any = 1;
        if (!strcmp(argv[i], what)) return 1;
    }
    return !any;
}

static int level_named(int argc, char **argv, u32 l)
{
    int i, any = 0;
    for (i = 0; i < argc; i++)
        if (argv[i][0] >= '0' && argv[i][0] <= '9') {
            any = 1;
            if ((u32)atoi(argv[i]) == l) return 1;
        }
    return !any;
}

int msprobe_run(int argc, char **argv, unsigned *checks, unsigned *fails, u32 *forced)
{
    static const u32 levels[3] = { 2, 4, 8 };
    u32 i;
    n_checks = checks;
    n_fails = fails;
    sample_coverage = (gl_pfn_SampleCoverage)gl_drv_get_proc("glSampleCoverage");
    for (i = 0; i < 3 && !gl_drv_lost(); i++) {
        lv = levels[i];
        if (!level_named(argc, argv, lv)) continue;
        if (named(argc, argv, "a2c") || named(argc, argv, "a2one") || named(argc, argv, "mask") ||
            named(argc, argv, "batch") || named(argc, argv, "smooth") || named(argc, argv, "points")) {
            if (open_ms(lv, PW, PH) || dw->ms != lv || !dw->app_ms || !sample_coverage) {
                say(0, "a %ux drawable of a pixel format (%u samples, glSampleCoverage %s)", lv, dw ? dw->ms : 0,
                    sample_coverage ? "given" : "missing");
                close_ms();
                continue;
            }
            if (named(argc, argv, "a2c")) part_a2c();
            if (named(argc, argv, "a2one")) part_a2one();
            if (named(argc, argv, "mask")) part_mask();
            if (named(argc, argv, "batch")) part_batch();
            if (named(argc, argv, "smooth")) part_smooth();
            if (named(argc, argv, "points")) part_points();
            {
                GLenum e = G_(GetError)();
                say(e == GL_NO_ERROR, "no GL error (%x)", e);
            }
            close_ms();
        }
        if (named(argc, argv, "time")) part_time(forced);
    }
    return 0;
}
