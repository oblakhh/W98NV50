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
 *   edge    rectangles over the drawable's top row and left column (and
 *           across every edge): every sample of the pixels inside
 *           written, for a pixel format's samples and forced FSAA's
 *   time    A7: the resolve and the swap's copy at 1024x768 for a pixel
 *           format's samples and for forced FSAA's, 200 of each
 *   taa     docs/history/plans/transparency-aa-plan.md TQ1-TQ4, TQ7-TQ9: alpha to
 *           coverage's masks for every a/255 (the table, its period, its
 *           anchor in the stored rows, the order the samples are taken,
 *           nested, the mean), a float alpha against the 8-bit masks, the
 *           alpha test beside it, depth and stencil under it, a texture's
 *           alpha, a B5G6R5 drawable, the alpha written; against
 *           nv50_ms_a2c_mask (core/msaa.h)
 *   taatime TQ10: the cost of the alpha test alone, of alpha to coverage
 *           instead of it, and of the driver's default (alpha to
 *           coverage of the alpha sharpened by its derivatives) at
 *           1024x768 (info lines; not in make hw-test)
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

static int open_ms_fmt(u32 samples, u32 w, u32 h, u32 color)
{
    struct gl_drawable_desc d;
    d.width = w;
    d.height = h;
    d.color = color;
    d.depth_bits = color == GL_DRV_COLOR_B5G6R5 ? 16 : 24;
    d.stencil_bits = color == GL_DRV_COLOR_B5G6R5 ? 0 : 8;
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

static int open_ms(u32 samples, u32 w, u32 h)
{
    return open_ms_fmt(samples, w, h, GL_DRV_COLOR_BGRA8);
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

static u32 dump_pitch, dump_cpp;

/* the multisampled colour buffer raw into the staging buffer */
static void dump(void)
{
    struct gl_drawable *dr = dw;
    u32 W = dr->d.width << dr->ms_x, H = dr->d.height << dr->ms_y;
    dump_cpp = dr->d.color == GL_DRV_COLOR_B5G6R5 ? 2 : 4;
    dump_pitch = (W * dump_cpp + 63) & ~63u;
    gl_validate(cx);                    /* the queued draws (a bound drawable) */
    pb_space(gl_scr.pb, 4 + PB_NV50_M2MF_OUT_WORDS);
    pb_method1(gl_scr.pb, NV50_SUBCH_3D, NV50_3D_GRAPH_SERIALIZE, 0);
    pb_nv50_m2mf_out(gl_scr.pb, gl_scr.staging.gpu, dump_pitch, dr->msc.gpu, 0, W, H, 0, 0, W, H, dump_cpp);
    gl_idle();
}

/* sample s of GL pixel (x, y) (y up) as stored: B, G, R, A (BGRA8), the
 * 16-bit word's bytes (B5G6R5) */
static const u8 *smp(u32 x, u32 y, u32 s)
{
    u32 ex = 0, ey = 0, row = dw->d.height - 1 - y;
    nv50_ms_sample_pos(dw->ms, s, NULL, NULL, &ex, &ey);
    return (const u8 *)gl_scr.staging.cpu + ((u64)(row << dw->ms_y) + ey) * dump_pitch +
           (((x << dw->ms_x) + ex) * dump_cpp);
}

/* the samples of pixel (x, y) whose red is above half */
static u32 cov(u32 x, u32 y)
{
    u32 s, m = 0;
    for (s = 0; s < dw->ms; s++) {
        const u8 *e = smp(x, y, s);
        if (dump_cpp == 2 ? (e[1] >> 3) > 15 : e[2] > 127) m |= 1u << s;
    }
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

/* ------------------------------------------------------------ transparency antialiasing (TQ1-TQ4, TQ7-TQ10) */

/* docs/history/plans/transparency-aa-plan.md 2.3: what alpha to coverage
 * (GL_SAMPLE_ALPHA_TO_COVERAGE on a pixel format's samples, MULTISAMPLE_CTRL
 * bit 0) covers, as a table the scenes can model. The masks are keyed by
 * the pixel's place in the stored picture, the card's window coordinates:
 * x, and the row counted from the top (gl/ stores top-down: row = height
 * - 1 - GL's y), each modulo 8. */
static u8 a2c_tab[3][256][64];          /* [2x, 4x, 8x][alpha a/255][(row & 7) * 8 + (x & 7)] */

static u32 li_of(u32 n) { return n == 2 ? 0u : n == 4 ? 1u : 2u; }
static u32 pos_of(u32 x, u32 y) { return ((dw->d.height - 1 - y) & 7u) * 8u + (x & 7u); }
static u32 tab_mask(u32 a, u32 x, u32 y) { return a2c_tab[li_of(dw->ms)][a][pos_of(x, y)]; }

/* TQ1 and TQ9: 8 x 8 pixels of every alpha a/255 (Color4ub), white over
 * a black clear, blending off: the table, then its properties */
static void taa_table(void)
{
    u32 n = dw->ms, li = li_of(n), q, i, x, y, a, p, s, full = (1u << n) - 1u;
    u32 bad_a = 0, bad_bg = 0, ends = 1, nested = 1, near = 1, per2 = 1, per4 = 1, first2 = 0;
    double worst = 0.0;
    char line[400];
    for (q = 0; q < 8; q++) {
        clear_black();
        G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
        for (i = 0; i < 32; i++) {
            G_(Color4ub)(255, 255, 255, (GLubyte)(32 * q + i));
            rect(8.0 * (i % 8), 8.0 * (i / 8), 8.0 * (i % 8) + 8.0, 8.0 * (i / 8) + 8.0);
        }
        G_(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
        dump();
        for (i = 0; i < 32; i++) {
            a = 32 * q + i;
            for (y = 8 * (i / 8); y < 8 * (i / 8) + 8; y++)
                for (x = 8 * (i % 8); x < 8 * (i % 8) + 8; x++) {
                    u32 m = cov(x, y);
                    a2c_tab[li][a][pos_of(x, y)] = (u8)m;
                    for (s = 0; s < n; s++) {
                        const u8 *e = smp(x, y, s);
                        if ((m >> s) & 1u) {
                            if (e[3] != a || e[0] != 255 || e[1] != 255 || e[2] != 255) bad_a++;
                        } else if (e[0] || e[1] || e[2] || e[3]) {
                            bad_bg++;
                        }
                    }
                }
        }
    }
    for (a = 0; a < 256; a++) {
        double mean = 0.0, want = n * (double)a / 255.0;
        for (p = 0; p < 64; p++) {
            u32 m = a2c_tab[li][a][p];
            mean += popc(m);
            if ((a == 0 && m) || (a == 255 && m != full)) ends = 0;
            if (a && (a2c_tab[li][a - 1][p] & ~m)) nested = 0;
            if (m != a2c_tab[li][a][(p / 8 % 2) * 8 + p % 2]) {
                if (per2) first2 = a;
                per2 = 0;
            }
            if (m != a2c_tab[li][a][(p / 8 % 4) * 8 + p % 4]) per4 = 0;
        }
        mean /= 64.0;
        if (mean - want > worst) worst = mean - want;
        if (want - mean > worst) worst = want - mean;
        if (mean > want + 1.0 + 1e-9 || mean < want - 1.0 - 1e-9) near = 0;
    }
    say(ends, "taa table: alpha 0 covers no sample, alpha 255/255 every sample");
    say(nested, "taa table: nested masks: at every pixel a larger alpha covers the samples of a smaller one and more");
    say(near, "taa table: the mean of 8 x 8 pixels within one sample of alpha x %u at every a/255 (worst %.3f)", n, worst);
    say(bad_a == 0, "taa table: TQ9: covered samples written with the fragment's colour and its alpha a (%u samples off)",
        bad_a);
    say(bad_bg == 0, "taa table: uncovered samples keep the clear (%u samples off)", bad_bg);
    if (per2) info("taa table: the masks repeat every 2 x 2 pixels at every alpha");
    else info("taa table: the masks do not repeat every 2 x 2 pixels (first alpha %u); %s", first2,
              per4 ? "they repeat every 4 x 4" : "nor every 4 x 4");
    /* the order in which each place of the 2 x 2 period gains its samples */
    for (p = 0; p < 4; p++) {
        u32 at = (p / 2) * 8 + p % 2, prev = 0, o = 0;
        o += (unsigned)snprintf(line + o, sizeof line - o, "taa order at x %% 2 = %u, row %% 2 = %u:", p % 2, p / 2);
        for (a = 0; a < 256; a++) {
            u32 m = a2c_tab[li][a][at], add = m & ~prev;
            if (add && o < sizeof line - 40) {
                o += (unsigned)snprintf(line + o, sizeof line - o, " %u:+", a);
                for (s = 0; s < n; s++)
                    if ((add >> s) & 1u) o += (unsigned)snprintf(line + o, sizeof line - o, "%u", s);
            }
            prev = m;
        }
        info("%s", line);
    }
    /* each alpha where a mask of the 2 x 2 places changes: the four masks */
    for (a = 1; a < 256; a++) {
        static const u32 at[4] = { 0, 1, 8, 9 };
        u32 ch = 0;
        for (p = 0; p < 4; p++)
            if (a2c_tab[li][a][at[p]] != a2c_tab[li][a - 1][at[p]]) ch = 1;
        if (ch)
            info("taa step alpha %3u: (0,0) %02x (1,0) %02x (0,1) %02x (1,1) %02x", a, a2c_tab[li][a][0],
                 a2c_tab[li][a][1], a2c_tab[li][a][8], a2c_tab[li][a][9]);
    }
    {
        u32 bad = 0, ba = 0, bp = 0;
        for (a = 0; a < 256; a++)
            for (p = 0; p < 64; p++)
                if (a2c_tab[li][a][p] != nv50_ms_a2c_mask(n, a, p % 8, p / 8)) {
                    if (!bad) { ba = a; bp = p; }
                    bad++;
                }
        say(bad == 0, "taa table: nv50_ms_a2c_mask gives every mask (%u off; first alpha %u at x %u row %u: %02x, model "
            "%02x)", bad, ba, bp % 8, bp / 8, a2c_tab[li][ba][bp], nv50_ms_a2c_mask(n, ba, bp % 8, bp / 8));
    }
}

/* the masks of GL pixels [x0, x1) x [y0, y1) against the table at alpha a:
 * the pixels off, the first one in *first */
static u32 vs_tab(u32 x0, u32 y0, u32 x1, u32 y1, u32 a, u32 *fx, u32 *fy, u32 *got)
{
    u32 x, y, bad = 0;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++)
            if (cov(x, y) != tab_mask(a, x, y)) {
                if (!bad && fx) { *fx = x; *fy = y; *got = cov(x, y); }
                bad++;
            }
    return bad;
}

/* TQ1's anchor on the table's drawable: 7 x 7 rectangles starting one pixel
 * into each 8 x 8 cell (another place modulo the period) */
static void taa_anchor(void)
{
    u32 i, bad = 0, fx = 0, fy = 0, got = 0;
    clear_black();
    G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    for (i = 0; i < 32; i++) {
        G_(Color4ub)(255, 255, 255, (GLubyte)(8 * i + 5));
        rect(8.0 * (i % 8) + 1.0, 8.0 * (i / 8) + 1.0, 8.0 * (i % 8) + 8.0, 8.0 * (i / 8) + 8.0);
    }
    G_(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    dump();
    for (i = 0; i < 32; i++)
        bad += vs_tab(8 * (i % 8) + 1, 8 * (i / 8) + 1, 8 * (i % 8) + 8, 8 * (i / 8) + 8, 8 * i + 5, bad ? NULL : &fx,
                      &fy, &got);
    say(bad == 0, "taa anchor: rectangles moved by a pixel keep the masks of their pixels' places (%u pixels off; first "
        "%u,%u: %02x)", bad, fx, fy, got);
}

/* TQ1's anchor on a drawable of odd height (opened by the caller): the
 * table by the stored row (top-down) or by GL's y (bottom-up) */
static void taa_anchor_odd(void)
{
    u32 i, x, y, by_row = 0, by_gl = 0, li = li_of(dw->ms), h = dw->d.height;
    clear_black();
    G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    for (i = 0; i < 32; i++) {
        G_(Color4ub)(255, 255, 255, (GLubyte)(8 * i + 3));
        rect(8.0 * (i % 8), 8.0 * (i / 8), 8.0 * (i % 8) + 8.0, 8.0 * (i / 8) + 8.0);
    }
    G_(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    dump();
    for (i = 0; i < 32; i++)
        for (y = 8 * (i / 8); y < 8 * (i / 8) + 8; y++)
            for (x = 8 * (i % 8); x < 8 * (i % 8) + 8; x++) {
                u32 m = cov(x, y), a = 8 * i + 3;
                if (m != a2c_tab[li][a][((h - 1 - y) & 7u) * 8u + (x & 7u)]) by_row++;
                if (m != a2c_tab[li][a][((31u - y) & 7u) * 8u + (x & 7u)]) by_gl++;
            }
    say(by_row == 0, "taa anchor: on a drawable %u rows high the masks follow the stored rows (top-down) (%u pixels off; "
        "%u off when counted from GL's bottom row)", h, by_row, by_gl);
}

/* TQ2: alpha k/4096 (Color4f) in 2 x 2 blocks; is the mask that of an
 * 8-bit alpha, rounded or cut? The thresholds at the 2 x 2 places */
static void taa_precision(void)
{
    u32 n = dw->ms, li = li_of(n), k0, k, i, x, y, bad_r = 0, bad_t = 0, p;
    static u8 mk[4097][4];
    char line[600];
    for (k0 = 0; k0 <= 4096; k0 += 512) {
        clear_black();
        G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
        for (k = k0; k < k0 + 512 && k <= 4096; k++) {
            i = k - k0;
            G_(Color4f)(1.0f, 1.0f, 1.0f, (GLfloat)k / 4096.0f);
            rect(2.0 * (i % 32), 2.0 * (i / 32), 2.0 * (i % 32) + 2.0, 2.0 * (i / 32) + 2.0);
        }
        G_(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
        dump();
        for (k = k0; k < k0 + 512 && k <= 4096; k++) {
            u32 r8 = (k * 255 + 2048) / 4096, t8 = k * 255 / 4096;
            i = k - k0;
            for (y = 2 * (i / 32); y < 2 * (i / 32) + 2; y++)
                for (x = 2 * (i % 32); x < 2 * (i % 32) + 2; x++) {
                    u32 m = cov(x, y), pp = pos_of(x, y);
                    if (m != a2c_tab[li][r8][pp]) bad_r++;
                    if (m != a2c_tab[li][t8][pp]) bad_t++;
                    mk[k][(pp / 8 % 2) * 2 + pp % 2] = (u8)m;
                }
        }
    }
    info("taa precision: alpha k/4096 against the table's 8-bit masks: %u of %u pixels differ from round(k x 255 / 4096), "
         "%u from floor", bad_r, 4097u * 4u, bad_t);
    for (p = 0; p < 4; p++) {
        u32 o = 0;
        o += (unsigned)snprintf(line + o, sizeof line - o, "taa precision: thresholds at place %u (k/4096, x 255):", p);
        for (k = 1; k <= 4096 && o < sizeof line - 24; k++)
            if (mk[k][p] != mk[k - 1][p]) o += (unsigned)snprintf(line + o, sizeof line - o, " %u (%.2f)", k, k * 255.0 / 4096.0);
        info("%s", line);
    }
    say(bad_r == 0 || bad_t == 0, "taa precision: a float alpha covers what its 8-bit value covers (%s)",
        bad_r == 0 ? "rounded to nearest" : bad_t == 0 ? "cut" : "neither: finer than 8 bits or another rounding");
}

/* TQ3: the alpha test beside alpha to coverage; MULTISAMPLE_CTRL changed
 * between two draws of one batch */
static void taa_alphatest(void)
{
    static const GLenum fn[8] = { GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL, GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS };
    static const u32 al[2] = { 77, 153 };          /* 0.302 and 0.6 against a reference of 0.5 */
    u32 f, j, bad_ge = 0, bad_other = 0, bad_b = 0, x, y, full = (1u << dw->ms) - 1u;
    clear_black();
    G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    G_(Enable)(GL_ALPHA_TEST);
    for (f = 0; f < 8; f++) {
        G_(AlphaFunc)(fn[f], 0.5f);
        for (j = 0; j < 2; j++) {
            G_(Color4ub)(255, 255, 255, (GLubyte)al[j]);
            rect(8.0 * f, 8.0 * j, 8.0 * f + 8.0, 8.0 * j + 8.0);
        }
    }
    G_(Disable)(GL_ALPHA_TEST);
    G_(AlphaFunc)(GL_ALWAYS, 0.0f);
    /* one batch: alpha to coverage on, off, on (alpha 1/2) */
    G_(Color4ub)(255, 255, 255, 128);
    rect(0, 16, 8, 24);
    G_(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    rect(8, 16, 16, 24);
    G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    rect(16, 16, 24, 24);
    G_(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    dump();
    for (f = 0; f < 8; f++)
        for (j = 0; j < 2; j++) {
            double av = al[j] / 255.0;
            int pass = fn[f] == GL_ALWAYS || (fn[f] == GL_LESS && av < 0.5) || (fn[f] == GL_LEQUAL && av <= 0.5) ||
                       (fn[f] == GL_GREATER && av > 0.5) || (fn[f] == GL_GEQUAL && av >= 0.5) ||
                       (fn[f] == GL_NOTEQUAL && av != 0.5) || (fn[f] == GL_EQUAL && av == 0.5);
            for (y = 8 * j; y < 8 * j + 8; y++)
                for (x = 8 * f; x < 8 * f + 8; x++) {
                    u32 want = pass ? tab_mask(al[j], x, y) : 0;
                    if (cov(x, y) != want) {
                        if (fn[f] == GL_GEQUAL) bad_ge++;
                        else bad_other++;
                    }
                }
        }
    for (y = 16; y < 24; y++)
        for (x = 0; x < 24; x++)
            if (cov(x, y) != (x >= 8 && x < 16 ? full : tab_mask(128, x, y))) bad_b++;
    say(bad_ge == 0, "taa test: under GL_GEQUAL 0.5 alpha 77/255 covers nothing, 153/255 its alpha-to-coverage mask (%u "
        "pixels off)", bad_ge);
    say(bad_other == 0, "taa test: the other seven functions: the alpha's mask where the test passes, nothing where it "
        "fails (%u pixels off)", bad_other);
    say(bad_b == 0, "taa test: alpha to coverage on, off, on within one batch: mask, every sample, mask (%u pixels off)",
        bad_b);
}

/* TQ4: depth and stencil written only to the covered samples: a second
 * pass with depth GL_EQUAL (the Serious Engine's later layers), and one
 * with the stencil test EQUAL 1, change exactly those samples */
static void taa_depth(void)
{
    u32 i, x, y, s, bad_z = 0, bad_s = 0;
    G_(ClearColor)(0.0f, 0.0f, 0.0f, 0.0f);
    G_(ClearDepth)(1.0);
    G_(ClearStencil)(0);
    G_(Clear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    G_(Enable)(GL_DEPTH_TEST);
    G_(DepthFunc)(GL_LESS);
    G_(Enable)(GL_STENCIL_TEST);
    G_(StencilFunc)(GL_ALWAYS, 1, 0xff);
    G_(StencilOp)(GL_KEEP, GL_KEEP, GL_REPLACE);
    G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    for (i = 0; i < 8; i++) {
        G_(Color4ub)(255, 255, 255, (GLubyte)(32 * i + 16));
        rect(8.0 * i, 0, 8.0 * i + 8.0, 16);
    }
    G_(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    G_(Disable)(GL_STENCIL_TEST);
    G_(DepthFunc)(GL_EQUAL);
    G_(DepthMask)(GL_FALSE);
    G_(Color4ub)(0, 255, 0, 255);
    rect(0, 0, 64, 8);
    G_(Disable)(GL_DEPTH_TEST);
    G_(Enable)(GL_STENCIL_TEST);
    G_(StencilFunc)(GL_EQUAL, 1, 0xff);
    G_(StencilOp)(GL_KEEP, GL_KEEP, GL_KEEP);
    G_(Color4ub)(0, 0, 255, 255);
    rect(0, 8, 64, 16);
    G_(Disable)(GL_STENCIL_TEST);
    G_(StencilFunc)(GL_ALWAYS, 0, 0xff);
    G_(DepthFunc)(GL_LESS);
    G_(DepthMask)(GL_TRUE);
    dump();
    for (y = 0; y < 16; y++)
        for (x = 0; x < 64; x++) {
            u32 m = tab_mask(32 * (x / 8) + 16, x, y);
            for (s = 0; s < dw->ms; s++) {
                const u8 *e = smp(x, y, s);
                int in = (m >> s) & 1u, hit = y < 8 ? e[1] > 127 && e[0] < 128 : e[0] > 127 && e[1] < 128;
                if (hit != in || e[2] > 127) {
                    if (y < 8) bad_z++;
                    else bad_s++;
                }
            }
        }
    say(bad_z == 0, "taa depth: a second pass with depth GL_EQUAL changes exactly the samples alpha to coverage covered "
        "(%u samples off)", bad_z);
    say(bad_s == 0, "taa depth: the stencil value written only to the covered samples (a pass with stencil EQUAL 1: %u "
        "samples off)", bad_s);
}

/* TQ7: a texture's alpha (RGBA8, point-sampled, one texel a pixel) covers
 * what the same alpha as a flat colour covers */
static void taa_texel(void)
{
    static u8 tex[32][64][4];
    GLuint t = 0;
    u32 x, y, bad = 0, fx = 0, fy = 0, got = 0;
    for (y = 0; y < 32; y++)
        for (x = 0; x < 64; x++) {
            tex[y][x][0] = tex[y][x][1] = tex[y][x][2] = 255;
            tex[y][x][3] = (u8)((x + 64 * y) * 7);
        }
    G_(GenTextures)(1, &t);
    G_(BindTexture)(GL_TEXTURE_2D, t);
    G_(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G_(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    G_(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, 64, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex);
    G_(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    G_(Enable)(GL_TEXTURE_2D);
    clear_black();
    G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    G_(Begin)(GL_QUADS);
    G_(TexCoord2f)(0.0f, 0.0f); G_(Vertex2f)(0.0f, 0.0f);
    G_(TexCoord2f)(1.0f, 0.0f); G_(Vertex2f)(64.0f, 0.0f);
    G_(TexCoord2f)(1.0f, 1.0f); G_(Vertex2f)(64.0f, 32.0f);
    G_(TexCoord2f)(0.0f, 1.0f); G_(Vertex2f)(0.0f, 32.0f);
    G_(End)();
    G_(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    G_(Disable)(GL_TEXTURE_2D);
    G_(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    G_(BindTexture)(GL_TEXTURE_2D, 0);
    G_(DeleteTextures)(1, &t);
    dump();
    for (y = 0; y < 32; y++)
        for (x = 0; x < 64; x++)
            if (cov(x, y) != tab_mask(tex[y][x][3], x, y)) {
                if (!bad) { fx = x; fy = y; got = cov(x, y); }
                bad++;
            }
    say(bad == 0, "taa texel: a point-sampled texture's alpha covers what the flat alpha does (%u of 2048 pixels off; "
        "first %u,%u: %02x, alpha %u)", bad, fx, fy, got, bad ? tex[fy][fx][3] : 0u);
}

/* TQ8: a B5G6R5 drawable (opened by the caller): the same masks */
static void taa_565(void)
{
    u32 q, i, x, y, bad = 0, fa = 0;
    for (q = 0; q < 8; q++) {
        clear_black();
        G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
        for (i = 0; i < 32; i++) {
            G_(Color4ub)(255, 255, 255, (GLubyte)(32 * q + i));
            rect(8.0 * (i % 8), 8.0 * (i / 8), 8.0 * (i % 8) + 8.0, 8.0 * (i / 8) + 8.0);
        }
        G_(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
        dump();
        for (i = 0; i < 32; i++)
            for (y = 8 * (i / 8); y < 8 * (i / 8) + 8; y++)
                for (x = 8 * (i % 8); x < 8 * (i % 8) + 8; x++)
                    if (cov(x, y) != tab_mask(32 * q + i, x, y)) {
                        if (!bad) fa = 32 * q + i;
                        bad++;
                    }
    }
    say(bad == 0, "taa b5g6r5: the masks of every a/255 on a B5G6R5 drawable are the BGRA8 table's (%u pixels off; first "
        "alpha %u)", bad, fa);
}

/* TQ10: what it costs: a clear and 16 full-screen quads of a bilinear
 * cutout texture (alpha 0 or 1 a texel, 256 x 256 repeated, magnified
 * about 2x) on a 1024x768 drawable of the level's samples (compressed
 * colour), the alpha test alone (GL_GEQUAL 0.5), alpha to coverage alone
 * (GL's own, the plain alpha), and the driver's transparency
 * antialiasing with its default variant (gl_os.taa answering 1: alpha to
 * coverage of the alpha the pixel program sharpens by its derivatives).
 * Each mode on a drawable of its own and for about half a second of GPU
 * time: two runs of about 2 s each on one drawable fault its render
 * target in the second (docs/hw/3d.md "Not understood") */
static u32 taa_on(void *ctx)
{
    (void)ctx;
    return 1;
}

static int taa_time_one(u32 md, u32 frames, double *ms)
{
    u32 (*was)(void *) = gl_scr.os.taa, variant = gl_scr.os.taa_variant;
    static u8 tex[256][256][4];
    GLuint t = 0;
    u32 x, y, q, seed = 12345;
    u64 t0, t1;
    if (open_ms(lv, 1024, 768) || dw->ms != lv) {
        close_ms();
        return 1;
    }
    for (y = 0; y < 256; y++)
        for (x = 0; x < 256; x++) {
            seed = seed * 1103515245u + 12345u;
            tex[y][x][0] = tex[y][x][1] = tex[y][x][2] = (u8)(seed >> 24);
            tex[y][x][3] = (seed >> 16) & 1u ? 255 : 0;
        }
    G_(GenTextures)(1, &t);
    G_(BindTexture)(GL_TEXTURE_2D, t);
    G_(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    G_(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    G_(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex);
    G_(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    G_(Enable)(GL_TEXTURE_2D);
    G_(AlphaFunc)(GL_GEQUAL, 0.5f);
    if (md != 1) G_(Enable)(GL_ALPHA_TEST);
    if (md == 1) G_(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    if (md == 2) {
        gl_scr.os.taa = taa_on;
        gl_scr.os.taa_variant = NV50_TAA_VARIANT_DEFAULT;
        gl_scr.taa_batch = 0;           /* asked at the next draw */
    }
    G_(Clear)(GL_COLOR_BUFFER_BIT);
    gl_validate(cx);
    gl_idle();
    t0 = os_time_us();
    for (q = 0; q < frames * 16; q++) {
        GLfloat o = (GLfloat)(q % 16) / 16.0f;
        if (!(q % 16)) G_(Clear)(GL_COLOR_BUFFER_BIT);
        G_(Begin)(GL_QUADS);
        G_(TexCoord2f)(o, o); G_(Vertex2f)(0.0f, 0.0f);
        G_(TexCoord2f)(o + 2.0f, o); G_(Vertex2f)(1024.0f, 0.0f);
        G_(TexCoord2f)(o + 2.0f, o + 1.5f); G_(Vertex2f)(1024.0f, 768.0f);
        G_(TexCoord2f)(o, o + 1.5f); G_(Vertex2f)(0.0f, 768.0f);
        G_(End)();
    }
    gl_validate(cx);
    gl_idle();
    t1 = os_time_us();
    *ms = per_us(t0, t1, frames) / 1000.0;
    if (md == 2 && !(gl_hw_taa(cx) & NV50_TAA_SHARPEN)) *ms = -1.0;    /* the decision did not take the draws */
    G_(DeleteTextures)(1, &t);
    close_ms();
    gl_scr.os.taa = was;
    gl_scr.os.taa_variant = variant;
    gl_scr.taa_batch = 0;
    gl_scr.taa_on = 0;
    return gl_drv_lost();
}

static void taa_time(void)
{
    static const char *const mode[3] = { "the alpha test alone", "alpha to coverage instead of it",
                                         "the driver's default (alpha to coverage of the sharpened alpha)" };
    u32 md, frames = lv >= 8 ? 50 : 100;
    double ms[3];
    for (md = 0; md < 3; md++)
        if (taa_time_one(md, frames, &ms[md])) {
            say(0, "taa time: a 1024x768 drawable of %u samples, %s", lv, mode[md]);
            return;
        }
    if (ms[2] < 0.0) say(0, "taa time: the driver's decision took the draws (gl_os.taa answering 1)");
    for (md = 0; md < 3; md++)
        info("taa time: 1024x768x32 at %ux, a clear and 16 full-screen quads of a bilinear cutout texture, %s: %.3f ms a "
             "frame (%u frames)", lv, mode[md], ms[md], frames);
}

/* ------------------------------------------------------------ the drawable's edges */

/* Rectangles over the drawable's edges, white on black, through
 * glRectf under glOrtho(0, PW, 0, PH) (GL's y up: GL's rows PH - 8 to
 * PH - 1 are the stored top rows): one on the top-left corner, one from 8
 * beyond the left and top edges, one 8 beyond every edge, one from 1e4
 * pixels left of the drawable; every sample of the pixels each covers is
 * written, none outside (the Direct3D HAL lost the first row's and
 * column's samples there, hal32/design.md 15; gl/'s viewport edges are
 * pixel edges, docs/hw/3d.md "Rasterisation and interpolation"). For a
 * pixel format's samples and for forced FSAA's. */
static void edge_one(const char *kind)
{
    static const double r[4][4] = { { 0, PH - 8, 16, PH }, { -8, PH - 16, 24, PH + 8 }, { -8, -8, PW + 8, PH + 8 },
                                    { -1e4, 0, 16, 8 } };
    static const char *const rn[4] = { "on the top-left corner", "across the left and top edges",
                                       "across every edge", "from 1e4 pixels left" };
    u32 i, x, y, full = (1u << dw->ms) - 1u;
    for (i = 0; i < 4; i++) {
        u32 lost = 0, extra = 0, row = 0, col = 0;
        char first[80] = "";
        clear_black();
        G_(Color4f)(1.0f, 1.0f, 1.0f, 1.0f);
        rect(r[i][0], r[i][1], r[i][2], r[i][3]);
        dump();
        for (y = 0; y < PH; y++)
            for (x = 0; x < PW; x++) {
                int in = (double)x >= r[i][0] && (double)x < r[i][2] && (double)y >= r[i][1] && (double)y < r[i][3];
                u32 m = cov(x, y), want = in ? full : 0u;
                if (m == want) continue;
                if (!lost && !extra) snprintf(first, sizeof first, "; first %u,%u: %02x", x, y, m);
                if (in) lost += popc(full & ~m);
                else extra += popc(m);
                if (y == PH - 1) row++;
                if (x == 0) col++;
            }
        say(lost == 0 && extra == 0, "edge: %s, a rectangle %s: %u samples lost (%u pixels in the top row, %u in the "
            "left column), %u written outside%s", kind, rn[i], lost, row, col, extra, first);
    }
}

static void part_edge(u32 *forced)
{
    if (open_ms(lv, PW, PH) || dw->ms != lv || !dw->app_ms) say(0, "edge: a %ux drawable of a pixel format", lv);
    else edge_one("a pixel format's samples");
    close_ms();
    *forced = lv;
    if (open_ms(0, PW, PH) || dw->ms != lv || dw->app_ms) say(0, "edge: a drawable at a forced %ux", lv);
    else edge_one("forced FSAA");
    *forced = 0;
    close_ms();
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

/* named explicitly (a part a run without parts leaves out) */
static int asked(int argc, char **argv, const char *what)
{
    int i;
    for (i = 0; i < argc; i++)
        if (!strcmp(argv[i], what)) return 1;
    return 0;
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
        if (named(argc, argv, "edge")) part_edge(forced);
        if (named(argc, argv, "time")) part_time(forced);
        if (named(argc, argv, "taa")) {
            if (open_ms(lv, PW, PH) || dw->ms != lv || !dw->app_ms) {
                say(0, "taa: a %ux drawable of a pixel format", lv);
                close_ms();
                continue;
            }
            taa_table();
            taa_anchor();
            taa_precision();
            taa_alphatest();
            taa_depth();
            taa_texel();
            close_ms();
            if (open_ms(lv, PW, PH + 1) || dw->ms != lv) say(0, "taa: a %ux drawable %ux%u", lv, PW, PH + 1);
            else taa_anchor_odd();
            close_ms();
            if (open_ms_fmt(lv, PW, PH, GL_DRV_COLOR_B5G6R5) || dw->ms != lv) say(0, "taa: a %ux B5G6R5 drawable", lv);
            else taa_565();
            {
                GLenum e = G_(GetError)();
                say(e == GL_NO_ERROR, "taa: no GL error (%x)", e);
            }
            close_ms();
        }
        if (asked(argc, argv, "taatime")) taa_time();
    }
    return 0;
}
