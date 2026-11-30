/* SPDX-License-Identifier: MIT */
/* test_gl_read.c - glReadPixels and the copy out on the host: the fake
 * channel carries out the 3D clears, the 2D blits and M2MF's copies
 * (fake.h), so a picture made of scissored clears comes back through the
 * block-linear buffer, the staging copy, the read-back buffer, the y flip
 * and the pack conversion of every colour format and both types under
 * every alignment; depths and stencil indices (G9) through the
 * Z32_S8_X24 buffer in every type; gl_drv_present copies rectangles to a
 * pitch-linear surface. Run with the read-back buffer in system memory
 * and again without one (the staging buffer read as before). */
#include "gltest.h"

static const GLubyte pal[6] = { 0, 32, 64, 96, 128, 255 };

/* the expected RGBA of window pixel (x, y): clears of 1 x 1 boxes */
static void colour(int x, int y, GLubyte *c)
{
    c[0] = pal[(x + y) % 6];
    c[1] = pal[(x * 3 + y * 5) % 6];
    c[2] = pal[(x / 2 + y * 7) % 6];
    c[3] = pal[(x * 5 + y) % 6];
}

/* what a component stored in `bits` bits reads as (4.3.2) */
static int stored(int v, int bits)
{
    int max = (1 << bits) - 1, q = (v * max + 127) / 255;   /* the fake clears round c (2^b - 1) */
    if (!bits) return 255;
    if (bits == 8) return v;
    return (q * 255 * 2 + max) / (2 * max);
}

/* the read-back buffer: in system memory with GL_BO_SYSMEM, or none when
 * the shell gives none (gl_rb_gpu then the VRAM staging buffer) */
static void rback_ok(void)
{
    u32 kind = 0, fl = 0;
    u64 sz = 0;
    if (setup_fail_flags & GL_BO_SYSMEM) {
        CHECK(!gl_scr.rback.handle && gl_rb_gpu() == gl_scr.staging.gpu);
        CHECK(F.rback_lines == 1);       /* the open says it reads through BAR1 */
    } else {
        CHECK(gl_scr.rback.handle && gl_rb_gpu() == gl_scr.rback.gpu && gl_rb_cpu() == (u8 *)gl_scr.rback.cpu);
        CHECK(fake_bo_info(gl_scr.rback.gpu, &kind, &fl, &sz) == 0 && (fl & GL_BO_SYSMEM) && (fl & GL_BO_CPU) && !kind &&
              sz == GL_STAGING_SIZE);
    }
}

static void paint(int w, int h)
{
    int x, y;
    G(Enable)(GL_SCISSOR_TEST);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            GLubyte c[4];
            colour(x, y, c);
            G(Scissor)(x, y, 1, 1);
            G(ClearColor)(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, c[3] / 255.0f);
            G(Clear)(GL_COLOR_BUFFER_BIT);
        }
    G(Disable)(GL_SCISSOR_TEST);
}

static void run(u32 color)
{
    /* with GL_EXT_bgra's two (pending: the run is under GL_OPT_EXT_TEST) */
    static const GLenum fmts[10] = { GL_RGBA, GL_RGB, GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA, GL_LUMINANCE, GL_LUMINANCE_ALPHA,
                                     GL_BGR_EXT, GL_BGRA_EXT };
    static const u32 nc[10] = { 4, 3, 1, 1, 1, 1, 1, 2, 3, 4 };
    static unsigned char buf[64 * 64 * 16 + 256];
    int w = 37, h = 23, bits[4], x, y;
    u32 f, t, a;
    CHECK(setup((u32)w, (u32)h, color, 24, 8) == 0);
    /* GL_EXT_bgra's formats only while it is reported */
    G(ReadPixels)(0, 0, 1, 1, GL_BGRA_EXT, GL_UNSIGNED_BYTE, buf);
    CHECK(G(GetError)() == (gl_caps_has_ext("GL_EXT_bgra") ? GL_NO_ERROR : GL_INVALID_ENUM));
    teardown();
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup((u32)w, (u32)h, color, 24, 8) == 0);
    setup_opts = 0;
    rback_ok();
    bits[0] = bits[2] = color == GL_DRV_COLOR_B5G6R5 ? 5 : 8;
    bits[1] = color == GL_DRV_COLOR_B5G6R5 ? 6 : 8;
    bits[3] = color == GL_DRV_COLOR_B5G6R5 ? 0 : 8;
    paint(w, h);
    /* the whole picture as RGBA bytes: row 0 the lowest */
    memset(buf, 0xcd, sizeof buf);
    G(ReadPixels)(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    {
        int bad = 0;
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                GLubyte c[4];
                int k;
                colour(x, y, c);
                for (k = 0; k < 4; k++) if (buf[(y * w + x) * 4 + k] != stored(c[k], bits[k])) bad++;
            }
        CHECKF(bad == 0, "format %u: %d components wrong", color, bad);
    }
    /* sub-rectangles, every format, both types, every alignment */
    for (f = 0; f < 10; f++)
        for (t = 0; t < 2; t++)
            for (a = 1; a <= 8; a *= 2) {
                int rx = 3, ry = 5, rw = 13, rh = 7, bad = 0;
                u32 es = t ? 4 : 1, row = (u32)rw * nc[f] * es;
                u32 stride = es >= a ? row : (row + a - 1) / a * a, i;
                memset(buf, 0xcd, sizeof buf);
                G(PixelStorei)(GL_PACK_ALIGNMENT, (GLint)a);
                G(ReadPixels)(rx, ry, rw, rh, fmts[f], t ? GL_FLOAT : GL_UNSIGNED_BYTE, buf);
                CHECK(G(GetError)() == GL_NO_ERROR);
                for (y = 0; y < rh; y++) {
                    for (x = 0; x < rw; x++) {
                        GLubyte c[4];
                        double v[4], l;
                        u32 k;
                        colour(rx + x, ry + y, c);
                        for (k = 0; k < 4; k++) v[k] = stored(c[k], bits[k]) / 255.0;
                        l = v[0] + v[1] + v[2];
                        if (l > 1) l = 1;
                        {
                            double o[4];
                            switch (fmts[f]) {
                            case GL_RGBA: o[0] = v[0]; o[1] = v[1]; o[2] = v[2]; o[3] = v[3]; break;
                            case GL_RGB: o[0] = v[0]; o[1] = v[1]; o[2] = v[2]; break;
                            case GL_RED: o[0] = v[0]; break;
                            case GL_GREEN: o[0] = v[1]; break;
                            case GL_BLUE: o[0] = v[2]; break;
                            case GL_ALPHA: o[0] = v[3]; break;
                            case GL_LUMINANCE: o[0] = l; break;
                            case GL_BGR_EXT: o[0] = v[2]; o[1] = v[1]; o[2] = v[0]; break;
                            case GL_BGRA_EXT: o[0] = v[2]; o[1] = v[1]; o[2] = v[0]; o[3] = v[3]; break;
                            default: o[0] = l; o[1] = v[3]; break;
                            }
                            for (k = 0; k < nc[f]; k++) {
                                const unsigned char *p = buf + y * stride + (x * nc[f] + k) * es;
                                if (t) {
                                    float fv;
                                    memcpy(&fv, p, 4);
                                    if (fv < o[k] - 1e-6 || fv > o[k] + 1e-6) bad++;
                                } else {
                                    int want = (int)(o[k] * 255 + 0.5);
                                    if (*p < want - 1 || *p > want + 1) bad++;
                                }
                            }
                        }
                    }
                    for (i = row; i < stride; i++) if (buf[y * stride + i] != 0xcd) bad++;
                }
                for (i = stride * (u32)rh; i < stride * (u32)rh + 32; i++) if (buf[i] != 0xcd) bad++;
                CHECKF(bad == 0, "format %x type %u align %u: %d wrong", fmts[f], t, a, bad);
            }
    G(PixelStorei)(GL_PACK_ALIGNMENT, 4);
    /* partly outside: the inside read, the outside left alone */
    {
        int bad = 0, kept = 1;
        memset(buf, 0xcd, sizeof buf);
        G(ReadPixels)(-3, h - 4, 10, 8, GL_RGBA, GL_UNSIGNED_BYTE, buf);
        for (y = 0; y < 8; y++)
            for (x = 0; x < 10; x++) {
                int wx = x - 3, wy = h - 4 + y, k;
                const unsigned char *p = buf + (y * 10 + x) * 4;
                if (wx >= 0 && wy < h) {
                    GLubyte c[4];
                    colour(wx, wy, c);
                    for (k = 0; k < 4; k++) if (p[k] != stored(c[k], bits[k])) bad++;
                } else {
                    for (k = 0; k < 4; k++) if (p[k] != 0xcd) kept = 0;
                }
            }
        CHECK(bad == 0 && kept);
    }
    /* errors and the formats left to later steps */
    G(ReadPixels)(0, 0, -1, 1, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(ReadPixels)(0, 0, 1, 1, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, buf);
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(ReadPixels)(0, 0, 1, 1, GL_RGBA, GL_SHORT, buf);  /* every type is read (test_gl_pixel) */
    CHECK(G(GetError)() == GL_NO_ERROR);
    G(ReadPixels)(0, 0, 1, 1, 0x1234, GL_UNSIGNED_BYTE, buf);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    /* the copy out: rectangles of the stored (top-down) picture to a
     * pitch-linear surface at an offset, clipped to both */
    {
        struct gl_bo dst;
        struct gl_present pr;
        struct gl_rect r[3];
        u32 seq = 0, bpp = color == GL_DRV_COLOR_B5G6R5 ? 2 : 4, pitch = 128;
        int bad = 0;
        CHECK(F.os.bo_alloc(F.os.ctx, (u64)pitch * 32, 0, GL_BO_CPU, &dst) == 0);
        memset(dst.cpu, 0xee, (size_t)pitch * 32);
        r[0].x0 = 0; r[0].y0 = 0; r[0].x1 = 5; r[0].y1 = 4;          /* the top left of the drawable */
        r[1].x0 = 30; r[1].y0 = 18; r[1].x1 = 50; r[1].y1 = 30;      /* past the drawable's corner */
        r[2].x0 = -5; r[2].y0 = 10; r[2].x1 = 3; r[2].y1 = 12;       /* left of it */
        pr.dst = dst.gpu;
        pr.pitch = pitch;
        pr.width = 30;                  /* 30 x 32 pixels: clips rectangle 1 at the right */
        pr.height = 32;
        pr.color = color;
        pr.dx = 2;
        pr.dy = 3;
        pr.nrect = 3;
        pr.rect = r;
        CHECK(gl_drv_present(D, &pr, &seq) == 0 && seq != 0);
        for (y = 0; y < 32; y++)
            for (x = 0; x < 30; x++) {
                int sx = x - 2, sy = y - 3;   /* drawable pixel, top-down row sy */
                int in = (sx >= 0 && sx < 5 && sy >= 0 && sy < 4) || (sx >= 30 && sx < 37 && sy >= 18 && sy < 23) ||
                         (sx >= 0 && sx < 3 && sy >= 10 && sy < 12);
                const unsigned char *p = (const unsigned char *)dst.cpu + y * pitch + x * bpp;
                if (sx + 2 >= 30) in = 0;
                if (in) {
                    GLubyte c[4];
                    colour(sx, h - 1 - sy, c);
                    if (bpp == 4) {
                        if (p[2] != stored(c[0], 8) || p[1] != stored(c[1], 8) || p[0] != stored(c[2], 8)) bad++;
                    } else {
                        u32 v = (u32)p[0] | (u32)p[1] << 8;
                        if (stored(c[0], 5) != (int)(((v >> 11) * 255 * 2 + 31) / 62)) bad++;
                    }
                } else {
                    u32 k;
                    for (k = 0; k < bpp; k++) if (p[k] != 0xee) bad++;
                }
            }
        CHECKF(bad == 0, "present: %d pixels wrong", bad);
        pr.color = color == GL_DRV_COLOR_B5G6R5 ? GL_DRV_COLOR_BGRA8 : GL_DRV_COLOR_B5G6R5;
        CHECK(gl_drv_present(D, &pr, &seq) != 0);      /* the formats must agree */
        F.os.bo_free(F.os.ctx, &dst);
    }
    CHECK(F.bad_headers == 0);
    teardown();
}

/* ------------------------------------------------------------ depth and stencil (G9) */

/* the depth and stencil of window pixel (x, y): scissored clears; the
 * depths include values whose conversions round (1/3), the ends and a
 * value just below 1 */
static float zval(int x, int y)
{
    static const float z[7] = { 0.0f, 1.0f, 0.25f, 0.5f, 1.0f / 3.0f, 0.75f, 0.99999994f };
    return z[(x * 3 + y * 2) % 7];
}

static int sval(int x, int y)
{
    static const int s[6] = { 0, 1, 0x7f, 0x80, 0xc3, 0xff };
    return s[(x + y * 5) % 6];
}

static void paint_zs(int w, int h)
{
    int x, y;
    G(Enable)(GL_SCISSOR_TEST);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            G(Scissor)(x, y, 1, 1);
            G(ClearDepth)(zval(x, y));
            G(ClearStencil)(sval(x, y));
            G(Clear)(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        }
    G(Disable)(GL_SCISSOR_TEST);
}

/* what a depth z reads as in `type` (4.3.2, table 4.7, rounded to the
 * nearest), as a double to compare */
static double want_depth(GLenum type, double c)
{
    switch (type) {
    case GL_UNSIGNED_BYTE: return (double)(unsigned)(c * 255.0 + 0.5);
    case GL_BYTE: return (double)(int)(c * 127.5);
    case GL_UNSIGNED_SHORT: return (double)(unsigned)(c * 65535.0 + 0.5);
    case GL_SHORT: return (double)(int)(c * 32767.5);
    case GL_UNSIGNED_INT: return (double)(unsigned long long)(c * 4294967295.0 + 0.5);
    case GL_INT: return (double)(long long)(c * 2147483647.5);
    }
    return (double)(float)c;
}

static double want_stencil(GLenum type, int s)
{
    return type == GL_BYTE ? (double)(s & 0x7f) : (double)s;
}

/* the element at p as `type`, as a double */
static double elem(GLenum type, const unsigned char *p)
{
    unsigned short us;
    short ss;
    unsigned ui;
    int si;
    float f;
    switch (type) {
    case GL_UNSIGNED_BYTE: return *p;
    case GL_BYTE: return (signed char)*p;
    case GL_UNSIGNED_SHORT: memcpy(&us, p, 2); return us;
    case GL_SHORT: memcpy(&ss, p, 2); return ss;
    case GL_UNSIGNED_INT: memcpy(&ui, p, 4); return ui;
    case GL_INT: memcpy(&si, p, 4); return si;
    }
    memcpy(&f, p, 4);
    return f;
}

static void run_zs(u32 color)
{
    static const GLenum types[7] = { GL_UNSIGNED_BYTE, GL_BYTE, GL_UNSIGNED_SHORT, GL_SHORT, GL_UNSIGNED_INT, GL_INT,
                                     GL_FLOAT };
    static const u32 tsize[7] = { 1, 1, 2, 2, 4, 4, 4 };
    static unsigned char buf[64 * 64 * 16 + 256];
    int w = 37, h = 23, x, y;
    u32 t, a, fmt, m2mf;
    CHECK(setup((u32)w, (u32)h, color, 24, 8) == 0);
    rback_ok();
    paint_zs(w, h);
    /* Quake III's two: one depth as a float (flares), every stencil index as
     * bytes (r_measureOverdraw) */
    for (y = 0; y < h; y += 5)
        for (x = 0; x < w; x += 4) {
            float z = -1.0f;
            G(ReadPixels)(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
            CHECKF(G(GetError)() == GL_NO_ERROR && z == zval(x, y), "depth at %d,%d: %g, want %g", x, y, z, zval(x, y));
        }
    memset(buf, 0xcd, sizeof buf);
    m2mf = F.m2mf;
    G(PixelStorei)(GL_PACK_ALIGNMENT, 4);
    G(ReadPixels)(0, 0, w, h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, buf);
    CHECK(G(GetError)() == GL_NO_ERROR && F.m2mf == m2mf + 1);
    {
        int bad = 0;
        for (y = 0; y < h; y++) {
            for (x = 0; x < w; x++) if (buf[y * 40 + x] != sval(x, y)) bad++;
            for (x = w; x < 40; x++) if (buf[y * 40 + x] != 0xcd) bad++;   /* 37 bytes a row, aligned to 40 */
        }
        CHECKF(bad == 0, "stencil, all of it: %d wrong", bad);
    }
    /* a sub-rectangle in every type under every alignment */
    for (fmt = 0; fmt < 2; fmt++)
        for (t = 0; t < 7; t++)
            for (a = 1; a <= 8; a *= 2) {
                int rx = 5, ry = 3, rw = 11, rh = 9, bad = 0;
                u32 es = tsize[t], row = (u32)rw * es, stride = es >= a ? row : (row + a - 1) / a * a, i;
                memset(buf, 0xcd, sizeof buf);
                G(PixelStorei)(GL_PACK_ALIGNMENT, (GLint)a);
                G(ReadPixels)(rx, ry, rw, rh, fmt ? GL_STENCIL_INDEX : GL_DEPTH_COMPONENT, types[t], buf);
                CHECK(G(GetError)() == GL_NO_ERROR);
                for (y = 0; y < rh; y++) {
                    for (x = 0; x < rw; x++) {
                        double got = elem(types[t], buf + y * stride + x * es);
                        double want = fmt ? want_stencil(types[t], sval(rx + x, ry + y))
                                          : want_depth(types[t], zval(rx + x, ry + y));
                        if (got != want) {
                            if (!bad) fprintf(stderr, "  %s type %x at %d,%d: %.9g, want %.9g\n", fmt ? "stencil" : "depth",
                                              types[t], rx + x, ry + y, got, want);
                            bad++;
                        }
                    }
                    for (i = row; i < stride; i++) if (buf[y * stride + i] != 0xcd) bad++;
                }
                for (i = stride * (u32)rh; i < stride * (u32)rh + 32; i++) if (buf[i] != 0xcd) bad++;
                CHECKF(bad == 0, "%s type %x align %u: %d wrong", fmt ? "stencil" : "depth", types[t], a, bad);
            }
    G(PixelStorei)(GL_PACK_ALIGNMENT, 4);
    /* the conversions at their edges, against hand-made values: 1/3 and
     * 0.99999994 */
    {
        unsigned ui = 0;
        int si = 0;
        unsigned short us = 0;
        signed char sb = 0;
        float z = 0;
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
                if (zval(x, y) == 1.0f / 3.0f) goto third;
        third:
        G(ReadPixels)(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, &ui);
        G(ReadPixels)(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_INT, &si);
        G(ReadPixels)(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, &us);
        G(ReadPixels)(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_BYTE, &sb);
        G(ReadPixels)(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
        /* 1/3 as a float is 0.33333334327: x 4294967295 = 1431655807.67,
         * x 2147483647.5 = 715827903.83, x 65535 = 21845.0007, x 127.5 = 42.5 */
        CHECKF(ui == 1431655808u && si == 715827903 && us == 21845 && sb == 42 && z == 1.0f / 3.0f,
               "1/3: %u %d %u %d %.9g", ui, si, us, sb, z);
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
                if (zval(x, y) == 0.99999994f) goto below;
        below:
        G(ReadPixels)(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, &ui);
        G(ReadPixels)(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, &us);
        /* 1 - 2^-24: x 4294967295 = 4294967039.0, x 65535 = 65534.996 */
        CHECKF(ui == 4294967039u && us == 65535, "0.99999994: %u %u", ui, us);
        CHECK(G(GetError)() == GL_NO_ERROR);
    }
    /* partly outside: the inside read, the outside left alone (4.3.2) */
    {
        int bad = 0, kept = 1;
        memset(buf, 0xcd, sizeof buf);
        G(ReadPixels)(w - 4, -2, 9, 6, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, buf);
        for (y = 0; y < 6; y++)
            for (x = 0; x < 9; x++) {
                int wx = w - 4 + x, wy = y - 2;
                unsigned char v = buf[y * 12 + x];
                if (wx < w && wy >= 0) {
                    if (v != sval(wx, wy)) bad++;
                } else if (v != 0xcd) {
                    kept = 0;
                }
            }
        CHECK(bad == 0 && kept);
    }
    /* errors: GL_BITMAP is no depth type (GL_INVALID_ENUM); stencil indices
     * are read as a bitmap, without a log line (test_gl_pixel has the bits) */
    G(ReadPixels)(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_BITMAP, buf);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    F.lines = 0;
    G(ReadPixels)(0, 0, 8, 1, GL_STENCIL_INDEX, GL_BITMAP, buf);
    CHECK(G(GetError)() == GL_NO_ERROR && F.lines == 0);
    G(ReadPixels)(0, 0, 1, 1, GL_DEPTH_COMPONENT, 0x1234, buf);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(ReadPixels)(0, 0, 1, -1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, buf);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Begin)(GL_POINTS);
    G(ReadPixels)(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, buf);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    CHECK(F.bad_headers == 0 && F.bad_blits == 0);
    teardown();
    /* a pixel format without stencil (format 2, 3) or depth: GL_INVALID_OPERATION */
    CHECK(setup(16, 8, color, 16, 0) == 0);
    G(ReadPixels)(0, 0, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, buf);
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(ClearDepth)(0.5);
    G(Clear)(GL_DEPTH_BUFFER_BIT);
    {
        float z = 0;
        G(ReadPixels)(15, 7, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
        CHECK(G(GetError)() == GL_NO_ERROR && z == 0.5f);
    }
    teardown();
    CHECK(setup(16, 8, color, 0, 0) == 0);
    G(ReadPixels)(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, buf);
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    teardown();
}

/* G10: a drawable's new buffers read back as colour 0, depth 1, stencil
 * 0 before anything was cleared or drawn, whatever their memory held
 * (fb.c fb_init: Return to Castle Wolfenstein's letterbox bars, drawn at
 * window depth 0 under GL_LEQUAL on a depth buffer it never clears); one
 * clear of every buffer at the first bind, none at the next, again after
 * a resize */
static void poison(void)
{
    memset(fake_cpu(&F, D->color.gpu), 0xff, (size_t)D->color.size);
    memset(fake_cpu(&F, D->zeta.gpu), 0xff, (size_t)D->zeta.size);          /* NaN depths, stencil 255 */
}

static int fresh_ok(int w, int h)
{
    static float z[64 * 64];
    static GLubyte b[64 * 64 * 4];
    int i, bad = 0;
    for (i = 0; i < w * h; i++) z[i] = -1.0f;
    memset(b, 0xcd, sizeof b);
    G(PixelStorei)(GL_PACK_ALIGNMENT, 1);
    G(ReadPixels)(0, 0, w, h, GL_DEPTH_COMPONENT, GL_FLOAT, z);
    for (i = 0; i < w * h; i++) if (z[i] != 1.0f) bad++;
    G(ReadPixels)(0, 0, w, h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, b);
    for (i = 0; i < w * h; i++) if (b[i] != 0) bad++;
    G(ReadPixels)(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, b);
    for (i = 0; i < w * h * 4; i++) if (b[i] != (i % 4 == 3 && D->bpp == 2 ? 255 : 0)) bad++;   /* B5G6R5: alpha reads 1 */
    CHECKF(G(GetError)() == GL_NO_ERROR && bad == 0, "new buffers: %d values not colour 0, depth 1, stencil 0", bad);
    return bad;
}

static void run_fresh(u32 color)
{
    u32 all = NV50_3D_CLEAR_BUFFERS_R | NV50_3D_CLEAR_BUFFERS_G | NV50_3D_CLEAR_BUFFERS_B | NV50_3D_CLEAR_BUFFERS_A |
              NV50_3D_CLEAR_BUFFERS_Z | NV50_3D_CLEAR_BUFFERS_S;
    CHECK(setup(29, 17, color, 24, 8) == 0);
    poison();
    fake_log_reset(&F);
    fresh_ok(29, 17);
    CHECKF(fake_count(&F, NV50_SUBCH_3D, NV50_3D_CLEAR_BUFFERS) == 1 &&
           fake_nth(&F, NV50_SUBCH_3D, NV50_3D_CLEAR_BUFFERS, 0) == all,
           "one clear of every buffer at the first bind: %u, mode %x", fake_count(&F, NV50_SUBCH_3D, NV50_3D_CLEAR_BUFFERS),
           fake_nth(&F, NV50_SUBCH_3D, NV50_3D_CLEAR_BUFFERS, 0));
    CHECK(fake_nth(&F, NV50_SUBCH_3D, NV50_3D_CLEAR_DEPTH, 0) == 0x3f800000u);
    /* the context's own clear values and state are untouched */
    {
        GLfloat cc[4], cd = 0;
        GLint cs = -1;
        G(GetFloatv)(GL_COLOR_CLEAR_VALUE, cc);
        G(GetFloatv)(GL_DEPTH_CLEAR_VALUE, &cd);
        G(GetIntegerv)(GL_STENCIL_CLEAR_VALUE, &cs);
        CHECK(cc[0] == 0 && cc[3] == 0 && cd == 1.0f && cs == 0);
    }
    fake_log_reset(&F);
    G(ClearColor)(0.25f, 0.5f, 0.75f, 1.0f);
    G(Clear)(GL_COLOR_BUFFER_BIT);
    G(Finish)();
    CHECKF(fake_count(&F, NV50_SUBCH_3D, NV50_3D_CLEAR_BUFFERS) == 1, "the next bind clears nothing more: %u clears",
           fake_count(&F, NV50_SUBCH_3D, NV50_3D_CLEAR_BUFFERS));
    /* a resize makes new buffers: cleared again at their first use */
    CHECK(gl_drv_drawable_resize(D, 31, 19) == 0);
    poison();
    fresh_ok(31, 19);
    teardown();
}

int main(void)
{
    run(GL_DRV_COLOR_BGRA8);
    run(GL_DRV_COLOR_B5G6R5);
    run_zs(GL_DRV_COLOR_BGRA8);
    run_zs(GL_DRV_COLOR_B5G6R5);
    run_fresh(GL_DRV_COLOR_BGRA8);
    run_fresh(GL_DRV_COLOR_B5G6R5);
    setup_fail_flags = GL_BO_SYSMEM;    /* no read-back buffer: the staging buffer read as before */
    run(GL_DRV_COLOR_BGRA8);
    run(GL_DRV_COLOR_B5G6R5);
    run_zs(GL_DRV_COLOR_BGRA8);
    run_zs(GL_DRV_COLOR_B5G6R5);
    setup_fail_flags = 0;
    return done("test_gl_read");
}
