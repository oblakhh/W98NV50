/* test_gl_read.c - glReadPixels and the copy out on the host: the fake
 * channel carries out the 3D clears and the 2D blits (fake.h), so a
 * picture made of scissored clears comes back through the block-linear
 * buffer, the staging copy, the y flip and the pack conversion of every
 * colour format and both types under every alignment; gl_drv_present
 * copies rectangles to a pitch-linear surface. */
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
    G(ReadPixels)(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, buf);    /* G9 */
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(ReadPixels)(0, 0, 1, 1, GL_RGBA, GL_SHORT, buf);
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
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

int main(void)
{
    run(GL_DRV_COLOR_BGRA8);
    run(GL_DRV_COLOR_B5G6R5);
    return done("test_gl_read");
}
