/* SPDX-License-Identifier: MIT */
/*
 * scenes_pixel.c - the scenes of pixels (docs/history/plans/gl11-plan.md 5, WP3):
 * `pixstore`, `rpos`, `bitmap`, `drawpix`, `copypix`, `zsrect` (D2) and
 * the `read` additions. Written against the GL API and judged against
 * scenes.c's model (scenes_int.h).
 *
 * The images are made of the palette's bytes (exact at 5 and 6 bits); a
 * component of a signed type or one a transfer operation computed is
 * judged with the tolerance of an interpolated colour. The model of a
 * pixel rectangle is GL 1.1 3.6.4's: group (n, m) of an image at raster
 * position (x, y) under zoom (zx, zy) belongs to the pixels whose centres
 * lie in [x + zx n, x + zx (n + 1)) x [y + zy m, y + zy (m + 1)); the
 * scenes use positions and factors that put no centre on such an edge.
 * A bitmap's lower left pixel is (floor(x - xorig), floor(y - yorig)).
 *
 * Deviations the scenes are written around: D1 (pixel rectangles are not
 * textured: no scene draws one with a texture unit on) and D2 (a depth
 * rectangle makes no colour fragment: the zsrect scenes draw theirs with
 * the colour mask off, where GL and gl/ agree).
 */
#include "scenes_int.h"

#define IMAX 32                         /* the largest image a side */

static unsigned char client[IMAX * IMAX * 16 + 4096];
static double icol[IMAX * IMAX][4];
static float zbuf[GLS_MAX_W * GLS_MAX_H];
static double zmod[GLS_MAX_W * GLS_MAX_H];
static unsigned char sbuf[GLS_MAX_W * GLS_MAX_H + 4 * GLS_MAX_H];
static int smod[GLS_MAX_W * GLS_MAX_H];

static int ifl(double v)
{
    int i = (int)v;
    return (double)i > v ? i - 1 : i;
}

static double clamp01(double v) { return v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v; }

/* group (i, j) of pattern `seed`: palette bytes */
static void pat(int i, int j, int seed, unsigned char *px)
{
    int k;
    for (k = 0; k < 4; k++) px[k] = gls_pal[(i * 3 + j * 5 + k * 7 + seed + i / 3 + (j / 2) * k) % 6];
}

/* ------------------------------------------------------------ client images */

struct pstore { int row_length, skip_rows, skip_pixels, alignment, swap; };
static const struct pstore store0 = { 0, 0, 0, 4, 0 };

static unsigned esize(GLenum t)
{
    return t == GL_UNSIGNED_BYTE || t == GL_BYTE ? 1 : t == GL_UNSIGNED_SHORT || t == GL_SHORT ? 2 : 4;
}

static unsigned ncomp(GLenum f)
{
    return f == GL_LUMINANCE_ALPHA ? 2 : f == GL_RGB || f == GL_BGR_EXT ? 3 : f == GL_RGBA || f == GL_BGRA_EXT ? 4 : 1;
}

static int is_signed(GLenum t) { return t == GL_BYTE || t == GL_SHORT || t == GL_INT; }

/* byte v as an element of `type` at o, and the component GL makes of it
 * (table 3.4): the unsigned types and the float give v / 255 exactly, the
 * signed ones the nearest below (0 gives a negative one: clamped) */
static unsigned enc(GLenum type, int v, int swap, unsigned char *o, double *c)
{
    unsigned long u = 0;
    unsigned n = esize(type), k;
    switch (type) {
    case GL_UNSIGNED_BYTE: u = (unsigned long)v; *c = v / 255.0; break;
    case GL_BYTE: { int b = v ? (v - 1) / 2 : -1; u = (unsigned long)b & 0xfful; *c = (2.0 * b + 1.0) / 255.0; break; }
    case GL_UNSIGNED_SHORT: u = (unsigned long)v * 257ul; *c = (double)u / 65535.0; break;
    case GL_SHORT: { long b = v ? (v * 257L - 1) / 2 : -1; u = (unsigned long)b & 0xfffful; *c = (2.0 * b + 1.0) / 65535.0; break; }
    case GL_UNSIGNED_INT: u = (unsigned long)v * 0x01010101ul; *c = (double)u / 4294967295.0; break;
    case GL_INT: {
        double b = v ? (double)((unsigned long)v * 0x01010101ul / 2ul) - (v & 1 ? 0.0 : 1.0) : -1.0;
        u = v ? (unsigned long)b : 0xfffffffful;
        *c = (2.0 * b + 1.0) / 4294967295.0;
        break;
    }
    default: {
        float f = (float)v / 255.0f;
        const unsigned char *q = (const unsigned char *)&f;
        u = (unsigned long)q[0] | (unsigned long)q[1] << 8 | (unsigned long)q[2] << 16 | (unsigned long)q[3] << 24;
        *c = f;
        break;
    }
    }
    for (k = 0; k < n; k++) o[swap ? n - 1 - k : k] = (unsigned char)(u >> (8 * k));
    return n;
}

/* RGBA bytes px as a group of `format`; c: the colour GL takes (3.6.3) */
static unsigned put_group(GLenum format, GLenum type, int swap, const unsigned char *px, unsigned char *o, double *c)
{
    unsigned n = 0;
    double d;
    c[0] = c[1] = c[2] = 0.0;
    c[3] = 1.0;
    switch (format) {
    case GL_RED: n += enc(type, px[0], swap, o, &c[0]); break;
    case GL_GREEN: n += enc(type, px[1], swap, o, &c[1]); break;
    case GL_BLUE: n += enc(type, px[2], swap, o, &c[2]); break;
    case GL_ALPHA: n += enc(type, px[3], swap, o, &c[3]); break;
    case GL_LUMINANCE: n += enc(type, px[0], swap, o, &d); c[0] = c[1] = c[2] = d; break;
    case GL_LUMINANCE_ALPHA:
        n += enc(type, px[0], swap, o, &d);
        c[0] = c[1] = c[2] = d;
        n += enc(type, px[3], swap, o + n, &c[3]);
        break;
    case GL_RGB: case GL_RGBA:
        n += enc(type, px[0], swap, o, &c[0]);
        n += enc(type, px[1], swap, o + n, &c[1]);
        n += enc(type, px[2], swap, o + n, &c[2]);
        if (format == GL_RGBA) n += enc(type, px[3], swap, o + n, &c[3]);
        break;
    default:                            /* GL_BGR_EXT, GL_BGRA_EXT */
        n += enc(type, px[2], swap, o, &c[2]);
        n += enc(type, px[1], swap, o + n, &c[1]);
        n += enc(type, px[0], swap, o + n, &c[0]);
        if (format == GL_BGRA_EXT) n += enc(type, px[3], swap, o + n, &c[3]);
        break;
    }
    return n;
}

static unsigned stride_of(const struct pstore *ps, int w, GLenum format, GLenum type)
{
    unsigned l = (unsigned)(ps->row_length > 0 ? ps->row_length : w), s = esize(type), row = l * ncomp(format) * s;
    unsigned a = (unsigned)ps->alignment;
    return s >= a ? row : (row + a - 1) / a * a;
}

/* pattern `seed` as a w x h image of format and type in `client` under
 * store ps (table 3.1), the bytes around it 0xee; icol: its colours */
static void put_image(GLenum format, GLenum type, const struct pstore *ps, int w, int h, int seed)
{
    unsigned stride = stride_of(ps, w, format, type), gs = ncomp(format) * esize(type), k;
    int i, j;
    for (k = 0; k < sizeof client; k++) client[k] = 0xee;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            unsigned char px[4];
            pat(i, j, seed, px);
            put_group(format, type, ps->swap, px, client + (unsigned)(ps->skip_rows + j) * stride +
                      (unsigned)(ps->skip_pixels + i) * gs, icol[j * w + i]);
        }
}

static void set_store(struct gls *e, int unpack, const struct pstore *ps)
{
    const struct gls_gl *g = &e->gl;
    g->PixelStorei(unpack ? GL_UNPACK_ROW_LENGTH : GL_PACK_ROW_LENGTH, ps->row_length);
    g->PixelStorei(unpack ? GL_UNPACK_SKIP_ROWS : GL_PACK_SKIP_ROWS, ps->skip_rows);
    g->PixelStorei(unpack ? GL_UNPACK_SKIP_PIXELS : GL_PACK_SKIP_PIXELS, ps->skip_pixels);
    g->PixelStorei(unpack ? GL_UNPACK_ALIGNMENT : GL_PACK_ALIGNMENT, ps->alignment);
    g->PixelStorei(unpack ? GL_UNPACK_SWAP_BYTES : GL_PACK_SWAP_BYTES, ps->swap);
}

/* the model of a w x h image with colours col at raster position (xr, yr)
 * under zoom (zx, zy), judged `how` */
static void m_image(struct gls *e, double xr, double yr, double zx, double zy, int w, int h, double (*col)[4], int how)
{
    int x, y;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            int i = ifl((x + 0.5 - xr) / zx), j = ifl((y + 0.5 - yr) / zy);
            if (i < 0 || j < 0 || i >= w || j >= h) continue;
            gls_m_set(e, x, y, col[j * w + i], how);
        }
}

/* glDrawPixels of pattern `seed` at (x, y) with its model */
static void draw_pat(struct gls *e, int x, int y, int w, int h, GLenum format, GLenum type, int seed)
{
    put_image(format, type, &store0, w, h, seed);
    e->gl.RasterPos2i(x, y);
    e->gl.DrawPixels(w, h, format, type, client);
    m_image(e, x, y, 1, 1, w, h, icol, is_signed(type) ? 2 : 1);
}

static int has_ext(struct gls *e, const char *name)
{
    const char *s = (const char *)e->gl.GetString(GL_EXTENSIONS), *n;
    if (!s) return 0;
    for (; *s; s++) {
        const char *p = s;
        for (n = name; *n && *p == *n; n++, p++) { }
        if (!*n && (*p == ' ' || !*p)) return 1;
        while (*s && *s != ' ') s++;
        if (!*s) break;
    }
    return 0;
}

/* Mesa 26 prints without end on GL_STENCIL_INDEX data of type GL_BITMAP
 * (gl-ref): those parts are not run there */
static int is_mesa(struct gls *e)
{
    const char *s = (const char *)e->gl.GetString(GL_VERSION);
    for (; s && *s; s++)
        if (s[0] == 'M' && s[1] == 'e' && s[2] == 's' && s[3] == 'a') return 1;
    return 0;
}

static int nearf(double a, double b, double tol)
{
    double d = a - b;
    return d <= tol && d >= -tol;
}

/* ------------------------------------------------------------ depth and stencil read-backs */

static void z_read(struct gls *e)
{
    int i;
    for (i = 0; i < e->w * e->h; i++) zbuf[i] = -7.0f;
    e->gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    e->gl.ReadPixels(0, 0, e->w, e->h, GL_DEPTH_COMPONENT, GL_FLOAT, zbuf);
}

static void z_check(struct gls *e, const char *what, double tol)
{
    int i, wrong = 0, first = -1;
    z_read(e);
    for (i = 0; i < e->w * e->h; i++)
        if (!nearf(zbuf[i], zmod[i], tol)) {
            if (first < 0) first = i;
            wrong++;
        }
    gls_say(e, !wrong, what, "%d of %d depths wrong, first at %d,%d: %d/65536, want %d/65536", wrong, e->w * e->h,
            first < 0 ? -1 : first % e->w, first < 0 ? -1 : first / e->w, first < 0 ? 0 : (int)(zbuf[first] * 65536.0),
            first < 0 ? 0 : (int)(zmod[first] * 65536.0));
}

static void z_fill(struct gls *e, double z)
{
    int i;
    e->gl.ClearDepth(z);
    e->gl.Clear(GL_DEPTH_BUFFER_BIT);
    for (i = 0; i < e->w * e->h; i++) zmod[i] = z;
}

static void s_check(struct gls *e, const char *what)
{
    unsigned stride = ((unsigned)e->w + 3) & ~3u;
    int x, y, wrong = 0, first = -1;
    e->gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    e->gl.ReadPixels(0, 0, e->w, e->h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sbuf);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++)
            if (sbuf[(unsigned)y * stride + (unsigned)x] != smod[y * e->w + x]) {
                if (first < 0) first = y * e->w + x;
                wrong++;
            }
    gls_say(e, !wrong, what, "%d of %d indices wrong, first at %d,%d: %u, want %d", wrong, e->w * e->h,
            first < 0 ? -1 : first % e->w, first < 0 ? -1 : first / e->w,
            first < 0 ? 0u : (unsigned)sbuf[(unsigned)(first / e->w) * stride + (unsigned)(first % e->w)],
            first < 0 ? 0 : smod[first]);
}

static void s_fill(struct gls *e, int v)
{
    int i;
    e->gl.ClearStencil(v);
    e->gl.Clear(GL_STENCIL_BUFFER_BIT);
    for (i = 0; i < e->w * e->h; i++) smod[i] = v;
}

/* ------------------------------------------------------------ pixstore */

/* 3.6.1, table 3.1: glDrawPixels under row lengths, skips, every
 * alignment and swapped bytes */
static void s_pixstore_unpack(struct gls *e)
{
    static const struct { struct pstore ps; GLenum format, type; } cs[] = {
        { { 0, 0, 0, 1, 0 }, GL_RGB, GL_UNSIGNED_BYTE },
        { { 0, 0, 0, 2, 0 }, GL_RGB, GL_UNSIGNED_BYTE },
        { { 0, 0, 0, 8, 0 }, GL_RGB, GL_UNSIGNED_BYTE },
        { { 11, 0, 0, 4, 0 }, GL_RGBA, GL_UNSIGNED_BYTE },
        { { 0, 3, 0, 4, 0 }, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE },
        { { 0, 0, 5, 4, 0 }, GL_RGB, GL_UNSIGNED_BYTE },
        { { 13, 2, 3, 8, 0 }, GL_RGB, GL_UNSIGNED_SHORT },
        { { 0, 0, 0, 4, 1 }, GL_RGBA, GL_FLOAT },
        { { 0, 0, 0, 2, 1 }, GL_RGB, GL_SHORT },
        { { 0, 0, 0, 4, 1 }, GL_RGBA, GL_UNSIGNED_BYTE },      /* bytes are not swapped */
    };
    unsigned k;
    gls_clear_to(e, 0, 0, 64, 255);
    for (k = 0; k < sizeof cs / sizeof cs[0]; k++) {
        int x = 2 + (int)(k % 5) * 12, y = 3 + (int)(k / 5) * 12;
        put_image(cs[k].format, cs[k].type, &cs[k].ps, 7, 5, (int)k);
        set_store(e, 1, &cs[k].ps);
        e->gl.RasterPos2i(x, y);
        e->gl.DrawPixels(7, 5, cs[k].format, cs[k].type, client);
        m_image(e, x, y, 1, 1, 7, 5, icol, is_signed(cs[k].type) ? 2 : 1);
    }
    set_store(e, 1, &store0);
    gls_expect_error(e, GL_NO_ERROR, "glPixelStore");
    gls_check(e, "images under row lengths, skips, alignments and swapped bytes");
}

/* swapped bytes together with a row length and skips */
static void s_pixstore_swap(struct gls *e)
{
    static const struct pstore ps = { 9, 1, 2, 2, 1 }, pu = { 11, 2, 1, 8, 1 };
    gls_clear_to(e, 0, 0, 64, 255);
    put_image(GL_RGB, GL_SHORT, &ps, 7, 5, 8);
    set_store(e, 1, &ps);
    e->gl.RasterPos2i(4, 4);
    e->gl.DrawPixels(7, 5, GL_RGB, GL_SHORT, client);
    m_image(e, 4, 4, 1, 1, 7, 5, icol, 2);
    put_image(GL_RGBA, GL_UNSIGNED_INT, &pu, 7, 5, 9);
    set_store(e, 1, &pu);
    e->gl.RasterPos2i(20, 4);
    e->gl.DrawPixels(7, 5, GL_RGBA, GL_UNSIGNED_INT, client);
    m_image(e, 20, 4, 1, 1, 7, 5, icol, 1);
    set_store(e, 1, &store0);
    gls_check(e, "swapped shorts and ints under a row length and skips");
}

/* 4.3.2, table 4.5: glReadPixels under the pack state: the groups at
 * their places, the bytes between untouched */
static void s_pixstore_pack(struct gls *e)
{
    static const struct { struct pstore ps; GLenum format, type; } cs[] = {
        { { 0, 0, 0, 1, 0 }, GL_RGB, GL_UNSIGNED_BYTE },
        { { 0, 0, 0, 8, 0 }, GL_RGB, GL_UNSIGNED_BYTE },
        { { 17, 0, 0, 4, 0 }, GL_RGBA, GL_UNSIGNED_BYTE },
        { { 0, 2, 3, 2, 0 }, GL_LUMINANCE, GL_UNSIGNED_BYTE },
        { { 15, 1, 2, 8, 0 }, GL_RGB, GL_UNSIGNED_SHORT },
        { { 0, 0, 1, 4, 1 }, GL_RGBA, GL_FLOAT },
        { { 0, 1, 0, 2, 1 }, GL_RGB, GL_SHORT },
    };
    const int rx = 5, ry = 7, rw = 13, rh = 6;
    unsigned k, c;
    int i, j, wrong = 0, cases = 0;
    gls_clear_to(e, 0, 0, 0, 255);
    draw_pat(e, 2, 3, 24, 16, GL_RGBA, GL_UNSIGNED_BYTE, 11);
    if (!gls_check(e, "the picture")) return;
    for (k = 0; k < sizeof cs / sizeof cs[0]; k++) {
        const struct pstore *ps = &cs[k].ps;
        GLenum f = cs[k].format, t = cs[k].type;
        unsigned stride = stride_of(ps, rw, f, t), gs = ncomp(f) * esize(t), n, used;
        static unsigned char want[sizeof client];
        for (n = 0; n < sizeof client; n++) client[n] = want[n] = 0xee;
        set_store(e, 0, ps);
        e->gl.ReadPixels(rx, ry, rw, rh, f, t, client);
        used = (unsigned)(ps->skip_rows + rh) * stride;
        for (j = 0; j < rh; j++)
            for (i = 0; i < rw; i++) {
                const GLubyte *p = &gls_got[((ry + j) * e->w + rx + i) * 4];
                unsigned char *o = want + (unsigned)(ps->skip_rows + j) * stride + (unsigned)(ps->skip_pixels + i) * gs;
                unsigned char px[4];
                double d[4];
                px[0] = p[0]; px[1] = p[1]; px[2] = p[2]; px[3] = p[3];
                if (f == GL_LUMINANCE) {                /* 4.3.2: R + G + B, clamped */
                    int l = p[0] + p[1] + p[2];
                    px[0] = (unsigned char)(l > 255 ? 255 : l);
                }
                if (t == GL_SHORT) {                    /* table 4.7: ((2^16 - 1) c - 1) / 2 */
                    for (c = 0; c < 3; c++) {
                        int v = (int)((65535.0 * px[c] / 255.0 - 1.0) / 2.0 + 0.5);
                        o[c * 2 + (ps->swap ? 1 : 0)] = (unsigned char)v;
                        o[c * 2 + (ps->swap ? 0 : 1)] = (unsigned char)(v >> 8);
                    }
                } else {
                    put_group(f, t, ps->swap, px, o, d);
                }
            }
        for (n = 0; n < used + 64; n++)
            if (client[n] != want[n]) {
                /* a float read back may differ in its last bits */
                if (t == GL_FLOAT && want[n] != 0xee && client[n] != 0xee) continue;
                wrong++;
            }
        cases++;
    }
    set_store(e, 0, &store0);
    gls_say(e, !wrong, "row lengths, skips, alignments, swapped bytes", "%d bytes wrong in %d reads", wrong, cases);
    gls_expect_error(e, GL_NO_ERROR, "glPixelStore");
}

/* a 13 x 5 bitmap of pattern `seed` under store ps (LSB first: lsb) in
 * `client`; bits[j * 13 + i]: is bit (i, j) set */
static void put_bitmap(const struct pstore *ps, int lsb, int w, int h, int seed, unsigned char *bits)
{
    unsigned l = (unsigned)(ps->row_length > 0 ? ps->row_length : w), a = (unsigned)ps->alignment, k;
    unsigned stride = a * ((l + 8 * a - 1) / (8 * a));
    int i, j;
    for (k = 0; k < sizeof client; k++) client[k] = (unsigned char)(lsb ? 0x35 : 0xca);     /* stray bits around */
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            unsigned b = (unsigned)(ps->skip_pixels + i), on = (unsigned)((i * 7 + j * 3 + seed + i * j) % 5 < 2);
            unsigned char *p = client + (unsigned)(ps->skip_rows + j) * stride + b / 8;
            unsigned char m = (unsigned char)(lsb ? 1u << (b % 8) : 0x80u >> (b % 8));
            if (on) *p |= m;
            else *p &= (unsigned char)~m;
            bits[j * w + i] = (unsigned char)on;
        }
}

static void m_bitmap(struct gls *e, int x0, int y0, int w, int h, const unsigned char *bits, const double *c, int how)
{
    int i, j;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++)
            if (bits[j * w + i]) gls_m_set(e, x0 + i, y0 + j, c, how);
}

/* 3.6.3 "Unpacking" of GL_BITMAP data: the bit order, the row length in
 * bits, skip pixels as a bit offset, the alignments */
static void s_pixstore_bitmap(struct gls *e)
{
    static const struct { struct pstore ps; int lsb; } cs[] = {
        { { 0, 0, 0, 1, 0 }, 0 }, { { 0, 0, 0, 1, 0 }, 1 }, { { 0, 0, 0, 4, 0 }, 1 }, { { 0, 0, 3, 1, 0 }, 0 },
        { { 0, 0, 11, 2, 0 }, 1 }, { { 29, 2, 0, 1, 0 }, 0 }, { { 37, 1, 6, 8, 1 }, 1 }, { { 0, 0, 0, 8, 0 }, 0 },
    };
    static unsigned char bits[13 * 5];
    double c[4];
    GLubyte b[4];
    unsigned k;
    gls_clear_to(e, 0, 0, 0, 255);
    for (k = 0; k < sizeof cs / sizeof cs[0]; k++) {
        int x = 1 + (int)(k % 4) * 15, y = 2 + (int)(k / 4) * 8;
        gls_colour_of((int)k + 1, c, b);
        put_bitmap(&cs[k].ps, cs[k].lsb, 13, 5, (int)k, bits);
        set_store(e, 1, &cs[k].ps);
        e->gl.PixelStorei(GL_UNPACK_LSB_FIRST, cs[k].lsb);
        gls_col(e, b);
        e->gl.RasterPos2i(x, y);
        e->gl.Bitmap(13, 5, 0, 0, 0, 0, client);
        m_bitmap(e, x, y, 13, 5, bits, c, 1);
    }
    set_store(e, 1, &store0);
    e->gl.PixelStorei(GL_UNPACK_LSB_FIRST, 0);
    gls_check(e, "bitmaps in both bit orders under row lengths, skips and alignments");
}

/* ------------------------------------------------------------ rpos */

static void get_rpos(struct gls *e, GLfloat *p)
{
    p[0] = p[1] = p[2] = p[3] = -777.0f;
    e->gl.GetFloatv(GL_CURRENT_RASTER_POSITION, p);
}

static int rpos_valid(struct gls *e)
{
    GLboolean b = 2;
    e->gl.GetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &b);
    return b;
}

/* 2.12: the position through the modelview, the projection, the viewport
 * and the depth range; the colour and texture coordinates current at the
 * call; the distance; every form of the call */
static void s_rpos_transform(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat mvf[16] = { 0.5f, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1, 0, 1, -1, -4, 1 };
    double mv[16], pr[16], mvp[16], vp[4], v[4] = { 1.5, 0.25, -1.0, 1.0 };
    struct mv o;
    GLfloat p[4], c[4], t[4], d = -1;
    GLint iv[2] = { 9, 5 };
    GLshort sv[3] = { 12, 7, 0 };
    GLdouble dv[4] = { 6.0, 4.0, 0.0, 2.0 };
    int k, ok = 1;
    for (k = 0; k < 16; k++) mv[k] = mvf[k];
    /* glFrustum(-1, 1, -1, 1, 2, 10) */
    for (k = 0; k < 16; k++) pr[k] = 0;
    pr[0] = 2.0;
    pr[5] = 2.0;
    pr[10] = -12.0 / 8.0;
    pr[11] = -1.0;
    pr[14] = -40.0 / 8.0;
    gls_mat_mul(mvp, pr, mv);
    vp[0] = 5; vp[1] = 3; vp[2] = 40; vp[3] = 30;
    g->Viewport(5, 3, 40, 30);
    g->DepthRange(0.25, 0.75);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Frustum(-1, 1, -1, 1, 2, 10);
    g->MatrixMode(GL_MODELVIEW);
    g->LoadMatrixf(mvf);
    g->Color4f(0.25f, 0.5f, 0.75f, 1.0f);
    g->TexCoord4f(0.125f, 0.5f, 2.0f, 4.0f);
    g->RasterPos3f((GLfloat)v[0], (GLfloat)v[1], (GLfloat)v[2]);
    g->Color4f(1, 1, 1, 1);             /* not the raster colour's business any more */
    g->TexCoord4f(0, 0, 0, 1);
    gls_project(mvp, vp, v, &o);
    get_rpos(e, p);
    gls_say(e, rpos_valid(e) == 1 && nearf(p[0], o.x, 0.01) && nearf(p[1], o.y, 0.01) &&
            nearf(p[2], 0.25 + (o.z + 1.0) * 0.25, 1e-4) && nearf(p[3], o.w, 1e-3),
            "position", "window %d, %d (x 1000), want %d, %d", (int)(p[0] * 1000), (int)(p[1] * 1000), (int)(o.x * 1000),
            (int)(o.y * 1000));
    g->GetFloatv(GL_CURRENT_RASTER_COLOR, c);
    g->GetFloatv(GL_CURRENT_RASTER_TEXTURE_COORDS, t);
    gls_say(e, nearf(c[0], 0.25, 1e-3) && nearf(c[1], 0.5, 1e-3) && nearf(c[2], 0.75, 1e-3) && nearf(c[3], 1, 1e-3) &&
            t[0] == 0.125f && t[1] == 0.5f && t[2] == 2.0f && t[3] == 4.0f,
            "colour and texture coordinates", "those current at glRasterPos");
    /* the distance: a point on the eye's z axis, 6.5 away */
    g->LoadIdentity();
    g->RasterPos3f(0.0f, 0.0f, -6.5f);
    g->GetFloatv(GL_CURRENT_RASTER_DISTANCE, &d);
    gls_say(e, nearf(d, 6.5, 1e-3), "distance", "%d / 1000", (int)(d * 1000));
    /* the forms, in window coordinates */
    g->Viewport(0, 0, e->w, e->h);
    g->DepthRange(0, 1);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
    g->MatrixMode(GL_MODELVIEW);
    g->RasterPos2iv(iv);
    get_rpos(e, p);
    ok &= nearf(p[0], 9, 0.01) && nearf(p[1], 5, 0.01) && nearf(p[2], 0.5, 1e-4) && nearf(p[3], 1, 1e-4);
    g->RasterPos3sv(sv);
    get_rpos(e, p);
    ok &= nearf(p[0], 12, 0.01) && nearf(p[1], 7, 0.01);
    g->RasterPos4dv(dv);                /* w = 2: (3, 2) */
    get_rpos(e, p);
    ok &= nearf(p[0], 3, 0.01) && nearf(p[1], 2, 0.01) && nearf(p[3], 2, 1e-4);
    g->RasterPos2d(20.5, 10.25);
    get_rpos(e, p);
    ok &= nearf(p[0], 20.5, 0.01) && nearf(p[1], 10.25, 0.01);
    g->RasterPos3f(4.0f, 6.0f, -0.5f);  /* window z (0.5 + 1) / 2 */
    get_rpos(e, p);
    ok &= nearf(p[0], 4, 0.01) && nearf(p[2], 0.75, 1e-4);
    g->RasterPos4f(8.0f, 8.0f, 0.0f, 1.0f);
    get_rpos(e, p);
    ok &= nearf(p[0], 8, 0.01) && nearf(p[1], 8, 0.01) && rpos_valid(e) == 1;
    gls_say(e, ok, "forms", "2iv, 3sv, 4dv, 2d, 3f, 4f");
    gls_expect_error(e, GL_NO_ERROR, "glRasterPos");
}

/* 2.12, 2.11: a position outside the view volume or a clip plane is
 * invalid; one on its boundary is valid */
static void s_rpos_clip(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLdouble plane[4] = { 1.0, 0.0, 0.0, -10.0 };      /* keeps x >= 10 */
    static const GLfloat out[6][3] = { { -1, 5, 0 }, { 5, -1, 0 }, { 5, 5, 1.5f }, { 5, 5, -1.5f }, { 1000, 5, 0 },
                                       { 5, 1000, 0 } };
    int k, bad = 0;
    for (k = 0; k < 6; k++) {
        g->RasterPos2i(3, 3);
        if (rpos_valid(e) != 1) bad++;
        g->RasterPos3f(out[k][0], out[k][1], out[k][2]);
        if (rpos_valid(e) != 0) bad++;
    }
    gls_say(e, !bad, "view volume", "%d of 12 wrong", bad);
    g->RasterPos3f(0.0f, 0.0f, 1.0f);   /* the corner of the volume */
    gls_say(e, rpos_valid(e) == 1, "boundary", "valid on the view volume's corner");
    g->ClipPlane(GL_CLIP_PLANE0, plane);
    g->Enable(GL_CLIP_PLANE0);
    g->RasterPos2i(5, 5);
    bad = rpos_valid(e) != 0;
    g->RasterPos2i(15, 5);
    bad += rpos_valid(e) != 1;
    g->Disable(GL_CLIP_PLANE0);
    g->RasterPos2i(5, 5);
    bad += rpos_valid(e) != 1;
    gls_say(e, !bad, "clip plane", "%d of 3 wrong", bad);
    gls_expect_error(e, GL_NO_ERROR, "glRasterPos");
}

/* 2.12 with 2.13: the raster colour of a lit position is the lit colour */
static void s_rpos_lit(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double nrm[3][3] = { { 0, 0, 1 }, { 0.6, 0, 0.8 }, { 0, -0.6, 0.8 } };
    struct mlit s;
    GLfloat c[4];
    double p[3] = { 3, -2, -20 }, col[4] = { 1, 1, 1, 1 }, o[4];
    int k, i, bad = 0;
    gls_lit_ortho(e);
    gls_mlit_init(&s);
    s.l[0].on = 1;
    s.l[0].pos[0] = 0.3; s.l[0].pos[1] = 0.4; s.l[0].pos[2] = 1.0; s.l[0].pos[3] = 0.0;
    s.l[0].dif[0] = 0.9; s.l[0].dif[1] = 0.7; s.l[0].dif[2] = 0.5;
    s.l[0].amb[0] = 0.1; s.l[0].amb[1] = 0.05; s.l[0].amb[2] = 0.15;
    s.mdif[0] = 0.8; s.mdif[1] = 0.9; s.mdif[2] = 0.6;
    s.memi[0] = 0.05; s.memi[1] = 0.1;
    gls_mlit_apply(e, &s);
    for (k = 0; k < 3; k++) {
        g->Normal3f((GLfloat)nrm[k][0], (GLfloat)nrm[k][1], (GLfloat)nrm[k][2]);
        g->RasterPos3f((GLfloat)p[0], (GLfloat)p[1], (GLfloat)p[2]);
        g->GetFloatv(GL_CURRENT_RASTER_COLOR, c);
        gls_m_lit(&s, p, nrm[k], col, o);
        for (i = 0; i < 4; i++)
            if (!nearf(c[i], clamp01(o[i]), 0.01)) bad++;
    }
    gls_lit_off(e);
    g->Normal3f(0, 0, 1);
    gls_say(e, !bad, "lit colour", "%d of 12 components off", bad);
}

/* 2.12 with 2.10.4: the raster texture coordinates are generated and go
 * through the texture matrix */
static void s_rpos_texgen(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat ps[4] = { 0.5f, 0, 0, 0.25f }, pt[4] = { 0, 0.125f, 0, 1 };
    static const GLfloat tm[16] = { 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.5f, 0, 0, 1 };
    GLfloat t[4];
    g->TexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    g->TexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    g->TexGenfv(GL_S, GL_OBJECT_PLANE, ps);
    g->TexGenfv(GL_T, GL_OBJECT_PLANE, pt);
    g->Enable(GL_TEXTURE_GEN_S);
    g->Enable(GL_TEXTURE_GEN_T);
    g->MatrixMode(GL_TEXTURE);
    g->LoadMatrixf(tm);
    g->MatrixMode(GL_MODELVIEW);
    g->TexCoord4f(9, 9, 3, 1);
    g->RasterPos2i(8, 16);              /* s = 4.25, t = 3 generated; the matrix: 2 s + 0.5 */
    g->GetFloatv(GL_CURRENT_RASTER_TEXTURE_COORDS, t);
    g->Disable(GL_TEXTURE_GEN_S);
    g->Disable(GL_TEXTURE_GEN_T);
    g->MatrixMode(GL_TEXTURE);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    g->TexCoord4f(0, 0, 0, 1);
    gls_say(e, nearf(t[0], 9.0, 1e-3) && nearf(t[1], 3.0, 1e-3) && nearf(t[2], 3.0, 1e-3) && nearf(t[3], 1.0, 1e-3),
            "generated coordinates", "%d, %d, %d, %d (x 1000), want 9000, 3000, 3000, 1000", (int)(t[0] * 1000),
            (int)(t[1] * 1000), (int)(t[2] * 1000), (int)(t[3] * 1000));
}

/* ------------------------------------------------------------ bitmap */

/* an 8 x 8 "F": row 0 the lowest */
static const GLubyte glyph_f[8] = { 0xc0, 0xc0, 0xc0, 0xf8, 0xf8, 0xc0, 0xfe, 0xfe };

static void m_glyph(struct gls *e, int x0, int y0, const double *c, int how)
{
    int i, j;
    for (j = 0; j < 8; j++)
        for (i = 0; i < 8; i++)
            if (glyph_f[j] & (0x80 >> i)) gls_m_set(e, x0 + i, y0 + j, c, how);
}

/* 3.7: the set bits of a bitmap in the raster colour at
 * (floor(x - xorig), floor(y - yorig)); a clear bit draws nothing */
static void s_bitmap_glyph(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char bits[13 * 5];
    static const struct pstore ps1 = { 0, 0, 0, 1, 0 };
    double c[4];
    GLubyte b[4];
    gls_clear_to(e, 32, 0, 64, 255);
    gls_colour_of(1, c, b);
    gls_col(e, b);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->RasterPos2i(3, 4);
    g->Color4ub(0, 255, 0, 255);        /* the raster colour is the one at glRasterPos */
    g->Bitmap(8, 8, 0, 0, 0, 0, glyph_f);
    m_glyph(e, 3, 4, c, 1);
    gls_colour_of(2, c, b);
    gls_col(e, b);
    g->RasterPos2i(20, 10);             /* the origin inside the glyph */
    g->Bitmap(8, 8, 3.0f, 5.0f, 0, 0, glyph_f);
    m_glyph(e, 17, 5, c, 1);
    gls_colour_of(3, c, b);
    gls_col(e, b);
    g->RasterPos2f(30.7f, 20.3f);       /* floor(30.7 - 0.5), floor(20.3 - 0.5) */
    g->Bitmap(8, 8, 0.5f, 0.5f, 0, 0, glyph_f);
    m_glyph(e, 30, 19, c, 1);
    gls_colour_of(4, c, b);
    gls_col(e, b);
    put_bitmap(&ps1, 0, 13, 5, 3, bits);
    g->RasterPos2i(44, 30);
    g->Bitmap(13, 5, 0, 0, 0, 0, client);
    m_bitmap(e, 44, 30, 13, 5, bits, c, 1);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glBitmap");
    g->Bitmap(-1, 8, 0, 0, 0, 0, glyph_f);
    gls_expect_error(e, GL_INVALID_VALUE, "negative width");
    gls_check(e, "glyphs at their origins in the raster colour");
}

/* 3.7: the raster position moves by (xmove, ymove) after each bitmap,
 * also a bitmap without bits; a position moved off the window stays
 * valid and its bitmap is clipped */
static void s_bitmap_move(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte b[4];
    GLfloat p[4];
    int k;
    gls_clear_to(e, 0, 0, 0, 255);
    gls_colour_of(5, c, b);
    gls_col(e, b);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->RasterPos2i(4, 4);
    for (k = 0; k < 3; k++) {
        g->Bitmap(8, 8, 0, 0, 10.0f, 2.0f, glyph_f);
        m_glyph(e, 4 + 10 * k, 4 + 2 * k, c, 1);
    }
    get_rpos(e, p);
    gls_say(e, nearf(p[0], 34, 0.01) && nearf(p[1], 10, 0.01) && rpos_valid(e) == 1, "moved", "to %d, %d", (int)p[0],
            (int)p[1]);
    g->Bitmap(0, 0, 0, 0, -30.0f, 20.5f, NULL);         /* only the move: (4, 30.5) */
    g->Bitmap(8, 8, 0, 0, -9.0f, 0, glyph_f);
    m_glyph(e, 4, 30, c, 1);
    g->Bitmap(8, 8, 0, 0, (GLfloat)e->w - 1.0f, 4.0f, glyph_f);    /* at (-5, 30.5): the left columns cut */
    m_glyph(e, -5, 30, c, 1);
    g->Bitmap(8, 8, 0, 0, 0, 0, glyph_f);               /* at (w - 6, 34.5): the right ones */
    m_glyph(e, e->w - 6, 34, c, 1);
    get_rpos(e, p);
    gls_say(e, nearf(p[0], e->w - 6, 0.01) && nearf(p[1], 34.5, 0.01) && rpos_valid(e) == 1, "moved off and on",
            "to %d, %d", (int)p[0], (int)p[1]);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glBitmap");
    gls_check(e, "a row of glyphs, a move alone, glyphs across the window's edges");
}

/* 2.12, 3.7, 3.6.4, 4.3.3: with an invalid raster position glBitmap,
 * glDrawPixels and glCopyPixels draw nothing and nothing moves */
static void s_bitmap_invalid(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    gls_clear_to(e, 0, 64, 0, 255);
    put_image(GL_RGBA, GL_UNSIGNED_BYTE, &store0, 8, 8, 1);
    g->RasterPos2i(-5, 4);
    gls_say(e, rpos_valid(e) == 0, "invalid", "a position left of the window");
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->Bitmap(8, 8, 0, 0, 20.0f, 0, glyph_f);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    g->DrawPixels(8, 8, GL_RGBA, GL_UNSIGNED_BYTE, client);
    g->CopyPixels(0, 0, 8, 8, GL_COLOR);
    gls_say(e, rpos_valid(e) == 0, "still invalid", "after a bitmap with a move");
    gls_expect_error(e, GL_NO_ERROR, "no error");
    gls_check(e, "nothing drawn");
}

/* 3.7: a bitmap's fragments go through the per-fragment operations: the
 * scissor, the depth test at the raster position's depth, blending with
 * the raster colour's alpha */
static void s_bitmap_scissor(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4], o[4];
    GLubyte b[4];
    static const int bg[4] = { 64, 32, 96, 255 };
    int i, j;
    gls_clear_to(e, bg[0], bg[1], bg[2], bg[3]);
    gls_colour_of(2, c, b);
    gls_col(e, b);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->Enable(GL_SCISSOR_TEST);
    g->Scissor(6, 7, 4, 3);
    g->RasterPos2i(4, 4);
    g->Bitmap(8, 8, 0, 0, 0, 0, glyph_f);
    g->Disable(GL_SCISSOR_TEST);
    for (j = 7; j < 10; j++)
        for (i = 6; i < 10; i++)
            if (glyph_f[j - 4] & (0x80 >> (i - 4))) gls_m_set(e, i, j, c, 1);
    if (e->dbits) {                     /* depth 0.25 left of x = 24, 1 right of it; the bitmap at 0.5 */
        gls_zs_clear(e, 0, 0, e->w, e->h, 1.0, 0, GL_DEPTH_BUFFER_BIT);
        gls_zs_clear(e, 0, 0, 24, e->h, 0.25, 0, GL_DEPTH_BUFFER_BIT);
        g->Enable(GL_DEPTH_TEST);
        g->RasterPos2i(20, 12);
        g->Bitmap(8, 8, 0, 0, 0, 0, glyph_f);
        g->ReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, client);
        g->Disable(GL_DEPTH_TEST);
        for (j = 0; j < 8; j++)
            for (i = 4; i < 8; i++)
                if (glyph_f[j] & (0x80 >> i)) gls_m_set(e, 20 + i, 12 + j, c, 1);
    }
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    c[0] = 1.0; c[1] = 0.5; c[2] = 0.0; c[3] = 0.25;
    g->Color4f(1.0f, 0.5f, 0.0f, 0.25f);
    g->RasterPos2i(36, 20);
    g->Bitmap(8, 8, 0, 0, 0, 0, glyph_f);
    g->Disable(GL_BLEND);
    gls_m_over(e, c, bg, o);
    m_glyph(e, 36, 20, o, 2);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_check(e, "a glyph under the scissor, the depth test, blending");
}

/* 3.7: a bitmap's fragments are textured at the raster position's
 * texture coordinates */
static void s_bitmap_textured(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte tex[2 * 2 * 4] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 128, 255 };
    double c[4];
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gls_clear_to(e, 0, 0, 0, 255);
    g->BindTexture(GL_TEXTURE_2D, 4401);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    g->Color4f(1.0f, 1.0f, 0.5f, 1.0f);
    g->TexCoord2f(0.75f, 0.25f);        /* texel (1, 0): green */
    g->RasterPos2i(5, 5);
    g->Bitmap(8, 8, 0, 0, 0, 0, glyph_f);
    g->ReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, client);     /* (Mesa keeps bitmaps back: drawn now) */
    c[0] = 0; c[1] = 1; c[2] = 0; c[3] = 1;
    m_glyph(e, 5, 5, c, 1);
    g->TexCoord4f(0.5f, 1.5f, 0.0f, 2.0f);      /* (0.25, 0.75) after the division: texel (0, 1), blue */
    g->RasterPos2i(20, 5);
    g->Bitmap(8, 8, 0, 0, 0, 0, glyph_f);
    c[0] = 0; c[1] = 0; c[2] = 0.5; c[3] = 1;
    m_glyph(e, 20, 5, c, 2);
    g->ReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, client);
    g->Disable(GL_TEXTURE_2D);
    g->BindTexture(GL_TEXTURE_2D, 0);
    {
        GLuint t = 4401;
        g->DeleteTextures(1, &t);
    }
    g->TexCoord4f(0, 0, 0, 1);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_check(e, "glyphs textured at the raster coordinates");
}

/* 3.7, 3.10: a bitmap's fragments are fogged at the raster distance */
static void s_bitmap_fog(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat fogc[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    double c[4];
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gls_clear_to(e, 0, 0, 0, 255);
    /* linear fog from 0 to 2 at distance 0.5: three quarters of the colour */
    g->Enable(GL_FOG);
    g->Fogi(GL_FOG_MODE, GL_LINEAR);
    g->Fogf(GL_FOG_START, 0.0f);
    g->Fogf(GL_FOG_END, 2.0f);
    g->Fogfv(GL_FOG_COLOR, fogc);
    g->Color4f(1.0f, 1.0f, 0.0f, 1.0f);
    g->RasterPos3f(36.0f, 20.0f, -0.5f);
    g->Bitmap(8, 8, 0, 0, 0, 0, glyph_f);
    g->Disable(GL_FOG);
    c[0] = 0.75; c[1] = 0.75; c[2] = 0.25; c[3] = 1;
    m_glyph(e, 36, 20, c, 2);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_check(e, "a glyph fogged at the raster distance");
}

/* ------------------------------------------------------------ drawpix */

static const GLenum all_types[7] = { GL_UNSIGNED_BYTE, GL_BYTE, GL_UNSIGNED_SHORT, GL_SHORT, GL_UNSIGNED_INT, GL_INT,
                                     GL_FLOAT };

/* 3.6.4: every colour format in every type */
static void s_drawpix_formats(struct gls *e)
{
    static const GLenum fmts[10] = { GL_RGBA, GL_RGB, GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA, GL_LUMINANCE,
                                     GL_LUMINANCE_ALPHA, GL_BGR_EXT, GL_BGRA_EXT };
    int nf = has_ext(e, "GL_EXT_bgra") ? 10 : 8, f, t;
    gls_clear_to(e, 0, 0, 64, 255);
    for (f = 0; f < nf; f++)
        for (t = 0; t < 7; t++) draw_pat(e, 1 + f * 6, 1 + t * 6, 5, 5, fmts[f], all_types[t], f * 7 + t);
    gls_expect_error(e, GL_NO_ERROR, "glDrawPixels");
    gls_check(e, nf == 10 ? "ten formats in seven types" : "eight formats in seven types");
    put_image(GL_RGBA, GL_UNSIGNED_BYTE, &store0, 4, 4, 0);
    e->gl.RasterPos2i(2, 2);
    e->gl.DrawPixels(4, 4, GL_RGBA, GL_BITMAP, client);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_BITMAP colours");
    e->gl.DrawPixels(4, 4, 0x1234, GL_UNSIGNED_BYTE, client);
    gls_expect_error(e, GL_INVALID_ENUM, "no format");
    e->gl.DrawPixels(4, 4, GL_RGBA, GL_DOUBLE, client);
    gls_expect_error(e, GL_INVALID_ENUM, "no type");
    e->gl.DrawPixels(-1, 4, GL_RGBA, GL_UNSIGNED_BYTE, client);
    gls_expect_error(e, GL_INVALID_VALUE, "negative width");
}

/* 3.6.5 glPixelZoom: whole factors, mirrored ones, fractions */
static void s_drawpix_zoom(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { int x, y, w, h; double zx, zy; } cs[] = {
        { 2, 2, 6, 4, 2.0, 2.0 }, { 16, 2, 4, 5, 3.0, 1.0 }, { 40, 2, 7, 5, -1.0, 1.0 }, { 44, 22, 6, 5, 1.0, -2.0 },
        { 2, 14, 10, 12, 1.6, 0.6 }, { 22, 14, 3, 3, 4.0, 3.0 }, { 60, 44, 5, 4, -2.0, -3.0 },
    };
    GLfloat z[2] = { 0, 0 };
    unsigned k;
    gls_clear_to(e, 0, 0, 0, 255);
    for (k = 0; k < sizeof cs / sizeof cs[0]; k++) {
        put_image(GL_RGBA, GL_UNSIGNED_BYTE, &store0, cs[k].w, cs[k].h, (int)k);
        g->PixelZoom((GLfloat)cs[k].zx, (GLfloat)cs[k].zy);
        g->RasterPos2i(cs[k].x, cs[k].y);
        g->DrawPixels(cs[k].w, cs[k].h, GL_RGBA, GL_UNSIGNED_BYTE, client);
        m_image(e, cs[k].x, cs[k].y, (GLfloat)cs[k].zx, (GLfloat)cs[k].zy, cs[k].w, cs[k].h, icol, 1);
    }
    g->GetFloatv(GL_ZOOM_X, &z[0]);
    g->GetFloatv(GL_ZOOM_Y, &z[1]);
    g->PixelZoom(1.0f, 1.0f);
    gls_say(e, z[0] == -2.0f && z[1] == -3.0f, "GL_ZOOM_X, GL_ZOOM_Y", "kept");
    gls_check(e, "zoomed and mirrored images");
}

static void xfer_reset(struct gls *e)
{
    static const GLenum one[5] = { GL_RED_SCALE, GL_GREEN_SCALE, GL_BLUE_SCALE, GL_ALPHA_SCALE, GL_DEPTH_SCALE };
    static const GLenum zero[9] = { GL_RED_BIAS, GL_GREEN_BIAS, GL_BLUE_BIAS, GL_ALPHA_BIAS, GL_DEPTH_BIAS, GL_MAP_COLOR,
                                    GL_MAP_STENCIL, GL_INDEX_SHIFT, GL_INDEX_OFFSET };
    int i;
    for (i = 0; i < 5; i++) e->gl.PixelTransferf(one[i], 1.0f);
    for (i = 0; i < 9; i++) e->gl.PixelTransferf(zero[i], 0.0f);
}

/* 3.6.3: scale and bias of each component, clamped */
static void s_drawpix_transfer(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double sc[4] = { 0.5, 1.0, -1.0, 2.0 }, bi[4] = { 0.0, 0.25, 1.0, -0.25 };
    static const int bg[4] = { 0, 0, 0, 255 };
    GLfloat v = 0;
    int i, k;
    gls_clear_to(e, bg[0], bg[1], bg[2], bg[3]);
    put_image(GL_RGBA, GL_UNSIGNED_BYTE, &store0, 12, 8, 3);
    g->PixelTransferf(GL_RED_SCALE, 0.5f);
    g->PixelTransferf(GL_GREEN_BIAS, 0.25f);
    g->PixelTransferf(GL_BLUE_SCALE, -1.0f);
    g->PixelTransferf(GL_BLUE_BIAS, 1.0f);
    g->PixelTransferf(GL_ALPHA_SCALE, 2.0f);
    g->PixelTransferf(GL_ALPHA_BIAS, -0.25f);
    g->GetFloatv(GL_ALPHA_BIAS, &v);
    g->Enable(GL_BLEND);                /* so the alpha shows without alpha bits */
    g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    g->RasterPos2i(4, 6);
    g->DrawPixels(12, 8, GL_RGBA, GL_UNSIGNED_BYTE, client);
    g->Disable(GL_BLEND);
    xfer_reset(e);
    for (i = 0; i < 12 * 8; i++) {
        double c[4];
        for (k = 0; k < 4; k++) c[k] = clamp01(icol[i][k] * sc[k] + bi[k]);
        gls_m_over(e, c, bg, icol[i]);
    }
    m_image(e, 4, 6, 1, 1, 12, 8, icol, 2);
    gls_say(e, v == -0.25f, "GL_ALPHA_BIAS", "kept");
    gls_check(e, "scales and biases");
}

/* 3.6.3: GL_MAP_COLOR through the four x_TO_x maps, one of them of the
 * table's whole size (GL_MAX_PIXEL_MAP_TABLE: caps.c's limit names this
 * scene); the alpha map of two entries */
static void s_drawpix_maps(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat r[256], gm[256], bq[256], am[256], back[256];
    GLint max = 0, n = 0;
    int i, ok;
    g->GetIntegerv(GL_MAX_PIXEL_MAP_TABLE, &max);
    gls_say(e, max >= 32, "GL_MAX_PIXEL_MAP_TABLE", "%d", max);
    if (max < 32) return;
    if (max > 256) max = 256;
    for (i = 0; i < max; i++) {
        r[i] = (GLfloat)(max - 1 - i) / (GLfloat)(max - 1);     /* inverts */
        bq[i] = (GLfloat)(i * 4 / max) / 4.0f;                  /* four steps */
        gm[i] = i * 2 < max ? 0.25f : 0.75f;                    /* two */
        am[i] = 1.0f;
    }
    gls_clear_to(e, 0, 0, 0, 255);
    g->PixelMapfv(GL_PIXEL_MAP_R_TO_R, max, r);
    g->PixelMapfv(GL_PIXEL_MAP_G_TO_G, max, gm);
    g->PixelMapfv(GL_PIXEL_MAP_B_TO_B, max, bq);
    g->PixelMapfv(GL_PIXEL_MAP_A_TO_A, 2, am);
    g->GetIntegerv(GL_PIXEL_MAP_R_TO_R_SIZE, &n);
    g->GetPixelMapfv(GL_PIXEL_MAP_R_TO_R, back);
    ok = n == max;
    for (i = 0; i < max; i++) ok &= back[i] == r[i];
    gls_say(e, ok, "glGetPixelMap", "a map of %d entries read back", max);
    g->PixelMapfv(GL_PIXEL_MAP_R_TO_R, max + 1, r);
    gls_expect_error(e, GL_INVALID_VALUE, "a map beyond the limit");
    if (is_mesa(e)) {                   /* Mesa 26 maps wrongly with maps of several sizes and corrupts its heap
                                         * with more than two large ones (gl-ref) */
        gls_note(e, "Mesa: the image through the maps is not drawn");
        return;
    }
    put_image(GL_RGBA, GL_UNSIGNED_BYTE, &store0, 12, 8, 5);
    g->PixelTransferi(GL_MAP_COLOR, 1);
    g->RasterPos2i(6, 5);
    g->DrawPixels(12, 8, GL_RGBA, GL_UNSIGNED_BYTE, client);
    g->PixelTransferi(GL_MAP_COLOR, 0);
    for (i = 0; i < 12 * 8; i++) {
        double *c = icol[i];
        c[0] = r[(int)(c[0] * (max - 1) + 0.5)];
        c[1] = gm[(int)(c[1] * (max - 1) + 0.5)];
        c[2] = bq[(int)(c[2] * (max - 1) + 0.5)];
        c[3] = 1.0;
    }
    m_image(e, 6, 5, 1, 1, 12, 8, icol, 2);
    g->PixelMapfv(GL_PIXEL_MAP_R_TO_R, 1, am + 0);
    {
        static const GLfloat z = 0.0f;
        for (i = 0; i < 10; i++) g->PixelMapfv(GL_PIXEL_MAP_I_TO_I + (GLenum)i, 1, &z);
    }
    gls_check(e, "an image through the RGBA maps");
}

/* 3.6.3, 3.6.4: colour indices become colours through the I_TO_x maps,
 * after the index shift and offset; as bytes, shorts, floats and bitmaps */
static void drawpix_index(struct gls *e, int first, int last)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat mr[16], mg[16], mb[16], ma[16];
    static unsigned char idx[12 * 8];
    static unsigned short idx16[12 * 8];
    static float idxf[12 * 8];
    static unsigned char bits[13 * 5];
    static const struct pstore ps1 = { 0, 0, 0, 1, 0 };
    int i, k;
    for (i = 0; i < 16; i++) {
        mr[i] = gls_pal[i % 6] / 255.0f;
        mg[i] = gls_pal[(i * 5 + 2) % 6] / 255.0f;
        mb[i] = gls_pal[(i / 2 + 4) % 6] / 255.0f;
        ma[i] = 1.0f;
    }
    gls_clear_to(e, 0, 0, 0, 255);
    g->PixelMapfv(GL_PIXEL_MAP_I_TO_R, 16, mr);
    g->PixelMapfv(GL_PIXEL_MAP_I_TO_G, 16, mg);
    g->PixelMapfv(GL_PIXEL_MAP_I_TO_B, 16, mb);
    g->PixelMapfv(GL_PIXEL_MAP_I_TO_A, 16, ma);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (i = 0; i < 12 * 8; i++) {
        idx[i] = (unsigned char)((i * 7 + i / 12) % 23);        /* beyond the map: masked */
        idx16[i] = idx[i];
        idxf[i] = (float)idx[i] + 0.25f;
    }
    for (k = first; k < last; k++) {
        int shift = k == 3 ? 1 : 0, off = k == 3 ? 3 : 0, x = 2 + (k % 2) * 16, y = 2 + (k / 2) * 12;
        g->PixelTransferi(GL_INDEX_SHIFT, shift);
        g->PixelTransferi(GL_INDEX_OFFSET, off);
        g->RasterPos2i(x, y);
        if (k == 1) g->DrawPixels(12, 8, GL_COLOR_INDEX, GL_UNSIGNED_SHORT, idx16);
        else if (k == 2) g->DrawPixels(12, 8, GL_COLOR_INDEX, GL_FLOAT, idxf);
        else g->DrawPixels(12, 8, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, idx);
        for (i = 0; i < 12 * 8; i++) {
            int v = ((idx[i] << shift) + off) & 15;
            icol[i][0] = mr[v]; icol[i][1] = mg[v]; icol[i][2] = mb[v]; icol[i][3] = 1.0;
        }
        m_image(e, x, y, 1, 1, 12, 8, icol, 1);
    }
    g->PixelTransferi(GL_INDEX_SHIFT, 0);
    g->PixelTransferi(GL_INDEX_OFFSET, 0);
    if (last == 4) {                    /* a bitmap of indices: 0 and 1 through the maps, both drawn */
        put_bitmap(&ps1, 0, 13, 5, 2, bits);
        g->RasterPos2i(40, 4);
        g->DrawPixels(13, 5, GL_COLOR_INDEX, GL_BITMAP, client);
        for (i = 0; i < 13 * 5; i++) {
            int v = bits[i];
            icol[i][0] = mr[v]; icol[i][1] = mg[v]; icol[i][2] = mb[v]; icol[i][3] = 1.0;
        }
        m_image(e, 40, 4, 1, 1, 13, 5, icol, 1);
    }
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    {
        static const GLfloat z = 0.0f;
        for (i = 0; i < 10; i++) g->PixelMapfv(GL_PIXEL_MAP_I_TO_I + (GLenum)i, 1, &z);
    }
    gls_expect_error(e, GL_NO_ERROR, "glDrawPixels of GL_COLOR_INDEX");
    gls_check(e, last == 4 ? "indices shifted and offset, and a bitmap of them" : "indices of three types");
}

static void s_drawpix_index(struct gls *e) { drawpix_index(e, 0, 3); }
static void s_drawpix_index_transfer(struct gls *e) { drawpix_index(e, 3, 4); }

/* 3.6.4: the fragments of an image are blended and alpha-tested */
static void s_drawpix_blend(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int bg[4] = { 96, 32, 64, 255 };
    int i;
    gls_clear_to(e, bg[0], bg[1], bg[2], bg[3]);
    put_image(GL_RGBA, GL_UNSIGNED_BYTE, &store0, 12, 8, 9);
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    g->RasterPos2i(3, 3);
    g->DrawPixels(12, 8, GL_RGBA, GL_UNSIGNED_BYTE, client);
    g->Disable(GL_BLEND);
    for (i = 0; i < 12 * 8; i++) {
        double c[4];
        int k;
        for (k = 0; k < 4; k++) c[k] = icol[i][k];
        gls_m_over(e, c, bg, icol[i]);
    }
    m_image(e, 3, 3, 1, 1, 12, 8, icol, 2);
    /* the alpha test: only the groups with alpha above 0.45 (the palette's 128 and 255) */
    put_image(GL_RGBA, GL_UNSIGNED_BYTE, &store0, 12, 8, 9);
    g->Enable(GL_ALPHA_TEST);
    g->AlphaFunc(GL_GREATER, 0.45f);
    g->RasterPos2i(24, 14);
    g->DrawPixels(12, 8, GL_RGBA, GL_UNSIGNED_BYTE, client);
    g->Disable(GL_ALPHA_TEST);
    for (i = 0; i < 12 * 8; i++)
        if (icol[i][3] > 0.45) gls_m_set(e, 24 + i % 12, 14 + i / 12, icol[i], 1);
    gls_check(e, "an image blended by its alpha, another under the alpha test");
}

/* 3.6.4: the fragments have the raster position's depth: the depth test
 * decides, the depth and stencil buffers are written */
static void s_drawpix_depth(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int i, x, y;
    if (!e->dbits) {
        gls_note(e, "no depth buffer: not run");
        return;
    }
    gls_clear_to(e, 0, 0, 0, 255);
    z_fill(e, 1.0);
    gls_zs_clear(e, 0, 0, 12, e->h, 0.25, 0, GL_DEPTH_BUFFER_BIT);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < 12 && x < e->w; x++) zmod[y * e->w + x] = 0.25;
    if (e->sbits) s_fill(e, 0);
    put_image(GL_RGBA, GL_UNSIGNED_BYTE, &store0, 16, 8, 2);
    g->Enable(GL_DEPTH_TEST);
    g->Enable(GL_STENCIL_TEST);
    g->StencilFunc(GL_ALWAYS, 0x5a, 255);
    g->StencilOp(GL_KEEP, GL_INCR, GL_REPLACE);
    g->RasterPos3f(4.0f, 6.0f, 0.5f);   /* window z 0.25 + ... : object z 0.5 under glOrtho(-1, 1) is 0.25 */
    g->RasterPos3f(4.0f, 6.0f, 0.0f);   /* window z 0.5: behind 0.25, in front of 1 */
    g->DrawPixels(16, 8, GL_RGBA, GL_UNSIGNED_BYTE, client);
    g->Disable(GL_DEPTH_TEST);
    g->Disable(GL_STENCIL_TEST);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    for (i = 0; i < 16 * 8; i++) {
        x = 4 + i % 16;
        y = 6 + i / 16;
        if (x >= 12) {
            gls_m_set(e, x, y, icol[i], 1);
            zmod[y * e->w + x] = 0.5;
            smod[y * e->w + x] = 0x5a;
        } else {
            smod[y * e->w + x] = 1;
        }
    }
    gls_check(e, "an image behind and in front of the depth buffer");
    z_check(e, "the image's depth written", gls_zstep(e));
    if (e->sbits) s_check(e, "the stencil operations of its fragments");
}

/* an image across the window's edges: the raster position is moved off
 * the window (it stays valid, 3.7) and the image is clipped */
static void s_drawpix_clip(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    gls_clear_to(e, 0, 0, 0, 255);
    put_image(GL_RGBA, GL_UNSIGNED_BYTE, &store0, 12, 8, 4);
    g->RasterPos2i(0, 0);
    g->Bitmap(0, 0, 0, 0, -5.0f, -3.0f, NULL);
    g->DrawPixels(12, 8, GL_RGBA, GL_UNSIGNED_BYTE, client);
    m_image(e, -5, -3, 1, 1, 12, 8, icol, 1);
    g->RasterPos2i(e->w - 4, e->h - 5);
    g->DrawPixels(12, 8, GL_RGBA, GL_UNSIGNED_BYTE, client);
    m_image(e, e->w - 4, e->h - 5, 1, 1, 12, 8, icol, 1);
    g->PixelZoom(3.0f, 3.0f);
    g->RasterPos2i(20, 0);
    g->Bitmap(0, 0, 0, 0, 0.0f, -10.0f, NULL);
    g->DrawPixels(12, 8, GL_RGBA, GL_UNSIGNED_BYTE, client);
    g->PixelZoom(1.0f, 1.0f);
    m_image(e, 20, -10, 3, 3, 12, 8, icol, 1);
    gls_check(e, "images across the window's corners, one zoomed");
}

/* ------------------------------------------------------------ copypix */

/* the model of glCopyPixels(sx, sy, w, h, GL_COLOR) to (xr, yr) under a
 * zoom: the source's stored colours (a source pixel outside the window is
 * undefined: its pixels are not judged); xf: scale and bias, or NULL */
static void m_copy(struct gls *e, int sx, int sy, int w, int h, double xr, double yr, double zx, double zy,
                   const double *xf)
{
    static unsigned char src[IMAX * IMAX * 4], how[IMAX * IMAX];
    int x, y, i, j, k;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            int in = sx + i >= 0 && sy + j >= 0 && sx + i < e->w && sy + j < e->h, at = (sy + j) * e->w + sx + i;
            for (k = 0; k < 4; k++) src[(j * w + i) * 4 + k] = in ? gls_want[at * 4 + k] : 0;
            how[j * w + i] = (unsigned char)(in ? gls_care[at] : 0);
        }
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double c[4];
            i = ifl((x + 0.5 - xr) / zx);
            j = ifl((y + 0.5 - yr) / zy);
            if (i < 0 || j < 0 || i >= w || j >= h) continue;
            if (!how[j * w + i]) {
                gls_m_dc(e, x, y);
                continue;
            }
            for (k = 0; k < 4; k++) {
                c[k] = src[(j * w + i) * 4 + k] / 255.0;
                if (k == 3 && !gls_bits_of(e, 3)) c[k] = 1.0;
                if (xf) c[k] = clamp01(c[k] * xf[k] + xf[4 + k]);
            }
            gls_m_set(e, x, y, c, xf ? 2 : how[j * w + i]);
        }
}

/* 4.3.3: a rectangle of the colour buffer copied to the raster position,
 * also zoomed, mirrored and onto itself */
static void s_copypix_color(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    gls_clear_to(e, 0, 0, 0, 255);
    draw_pat(e, 3, 3, 12, 8, GL_RGBA, GL_UNSIGNED_BYTE, 6);
    g->RasterPos2i(22, 4);
    g->CopyPixels(3, 3, 12, 8, GL_COLOR);
    m_copy(e, 3, 3, 12, 8, 22, 4, 1, 1, NULL);
    g->PixelZoom(2.0f, 3.0f);
    g->RasterPos2i(40, 2);
    g->CopyPixels(5, 4, 6, 4, GL_COLOR);
    m_copy(e, 5, 4, 6, 4, 40, 2, 2, 3, NULL);
    g->PixelZoom(-1.0f, -1.0f);
    g->RasterPos2i(16, 30);
    g->CopyPixels(3, 3, 12, 8, GL_COLOR);
    m_copy(e, 3, 3, 12, 8, 16, 30, -1, -1, NULL);
    g->PixelZoom(1.0f, 1.0f);
    g->RasterPos2i(25, 6);              /* over a part of its own source */
    g->CopyPixels(22, 4, 12, 8, GL_COLOR);
    m_copy(e, 22, 4, 12, 8, 25, 6, 1, 1, NULL);
    gls_expect_error(e, GL_NO_ERROR, "glCopyPixels");
    g->CopyPixels(0, 0, 4, 4, GL_RGBA);
    gls_expect_error(e, GL_INVALID_ENUM, "no type");
    g->CopyPixels(0, 0, -4, 4, GL_COLOR);
    gls_expect_error(e, GL_INVALID_VALUE, "negative width");
    gls_check(e, "copies: plain, zoomed, mirrored, overlapping");
}

/* 4.3.3: the copy's colours take the transfer operations */
static void s_copypix_transfer(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double xf[8] = { 0.5, 1.0, -1.0, 1.0, 0.0, 0.25, 1.0, 0.0 };
    gls_clear_to(e, 0, 0, 0, 255);
    draw_pat(e, 3, 3, 12, 8, GL_RGB, GL_UNSIGNED_BYTE, 8);
    g->PixelTransferf(GL_RED_SCALE, 0.5f);
    g->PixelTransferf(GL_GREEN_BIAS, 0.25f);
    g->PixelTransferf(GL_BLUE_SCALE, -1.0f);
    g->PixelTransferf(GL_BLUE_BIAS, 1.0f);
    g->RasterPos2i(20, 14);
    g->CopyPixels(3, 3, 12, 8, GL_COLOR);
    xfer_reset(e);
    m_copy(e, 3, 3, 12, 8, 20, 14, 1, 1, xf);
    gls_check(e, "a copy under scales and biases");
}

/* 4.3.3: a source rectangle across the window's edge: the part inside is
 * copied (the rest is undefined and not judged) */
static void s_copypix_clip(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    gls_clear_to(e, 0, 0, 0, 255);
    draw_pat(e, 0, 0, 10, 8, GL_RGBA, GL_UNSIGNED_BYTE, 3);
    g->RasterPos2i(20, 10);
    g->CopyPixels(-4, -3, 12, 9, GL_COLOR);
    m_copy(e, -4, -3, 12, 9, 20, 10, 1, 1, NULL);
    g->RasterPos2i(e->w - 5, 20);       /* and a destination across the edge */
    g->CopyPixels(0, 0, 10, 8, GL_COLOR);
    m_copy(e, 0, 0, 10, 8, e->w - 5, 20, 1, 1, NULL);
    gls_expect_error(e, GL_NO_ERROR, "glCopyPixels");
    gls_check(e, "a source and a destination across the window's edges");
}

/* ------------------------------------------------------------ zsrect (D2) */

static void m_zrect(struct gls *e, double xr, double yr, double zx, double zy, int w, int h, const double *v,
                    GLenum func, int sx0, int sy0, int sx1, int sy1)
{
    int x, y;
    for (y = sy0; y < sy1 && y < e->h; y++)
        for (x = sx0; x < sx1 && x < e->w; x++) {
            int i = ifl((x + 0.5 - xr) / zx), j = ifl((y + 0.5 - yr) / zy);
            double *d = &zmod[y * e->w + x], in;
            if (i < 0 || j < 0 || i >= w || j >= h) continue;
            in = clamp01(v[j * w + i]);
            if (func == GL_ALWAYS || (func == GL_LESS && in < *d) || (func == GL_GREATER && in > *d)) *d = in;
        }
}

/* 3.6.4 with D2: glDrawPixels of GL_DEPTH_COMPONENT writes depths under
 * the depth test, the depth mask and the scissor; nothing without the
 * test. Drawn with the colour mask off: GL would also draw the raster
 * colour there, gl/ makes no colour fragment (D2) */
static void s_zsrect_depth(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static float zf[12 * 8];
    static unsigned short zs16[12 * 8];
    static double zv[12 * 8];
    int i;
    if (!e->dbits) {
        g->RasterPos2i(1, 1);
        g->DrawPixels(1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, zf);
        gls_expect_error(e, GL_INVALID_OPERATION, "no depth buffer");
        return;
    }
    for (i = 0; i < 12 * 8; i++) {
        zv[i] = ((i * 37) % 97) / 96.0;
        zf[i] = (float)zv[i];
        zs16[i] = (unsigned short)(zv[i] * 65535.0 + 0.5);
    }
    gls_clear_to(e, 32, 64, 96, 255);
    z_fill(e, 0.5);
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    g->RasterPos2i(2, 2);               /* no depth test: nothing is written (4.1.6) */
    g->DrawPixels(12, 8, GL_DEPTH_COMPONENT, GL_FLOAT, zf);
    g->Enable(GL_DEPTH_TEST);
    g->DepthFunc(GL_ALWAYS);
    g->RasterPos2i(2, 12);
    g->DrawPixels(12, 8, GL_DEPTH_COMPONENT, GL_FLOAT, zf);
    m_zrect(e, 2, 12, 1, 1, 12, 8, zv, GL_ALWAYS, 0, 0, e->w, e->h);
    g->DepthFunc(GL_LESS);
    g->RasterPos2i(18, 2);
    g->DrawPixels(12, 8, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, zs16);
    m_zrect(e, 18, 2, 1, 1, 12, 8, zv, GL_LESS, 0, 0, e->w, e->h);
    g->DepthFunc(GL_GREATER);
    g->Enable(GL_SCISSOR_TEST);
    g->Scissor(20, 14, 7, 5);
    g->RasterPos2i(18, 12);
    g->DrawPixels(12, 8, GL_DEPTH_COMPONENT, GL_FLOAT, zf);
    g->Disable(GL_SCISSOR_TEST);
    m_zrect(e, 18, 12, 1, 1, 12, 8, zv, GL_GREATER, 20, 14, 27, 19);
    g->DepthFunc(GL_ALWAYS);
    g->PixelZoom(2.0f, -1.0f);
    g->RasterPos2i(36, 20);
    g->DrawPixels(12, 8, GL_DEPTH_COMPONENT, GL_FLOAT, zf);
    g->PixelZoom(1.0f, 1.0f);
    m_zrect(e, 36, 20, 2, -1, 12, 8, zv, GL_ALWAYS, 0, 0, e->w, e->h);
    g->DepthMask(GL_FALSE);             /* masked: nothing */
    g->RasterPos2i(2, 24);
    g->DrawPixels(12, 8, GL_DEPTH_COMPONENT, GL_FLOAT, zf);
    g->DepthMask(GL_TRUE);
    g->Disable(GL_DEPTH_TEST);
    g->DepthFunc(GL_LESS);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gls_expect_error(e, GL_NO_ERROR, "glDrawPixels of GL_DEPTH_COMPONENT");
    z_check(e, "depth rectangles: no test, ALWAYS, LESS, GREATER under the scissor, zoomed, masked", 1e-4);
    gls_check(e, "the colour buffer as it was");
}

static void m_srect(struct gls *e, double xr, double yr, double zx, double zy, int w, int h, const int *v, int mask,
                    int sx0, int sy0, int sx1, int sy1)
{
    int x, y;
    for (y = sy0; y < sy1 && y < e->h; y++)
        for (x = sx0; x < sx1 && x < e->w; x++) {
            int i = ifl((x + 0.5 - xr) / zx), j = ifl((y + 0.5 - yr) / zy), *d = &smod[y * e->w + x];
            if (i < 0 || j < 0 || i >= w || j >= h) continue;
            *d = (*d & ~mask) | (v[j * w + i] & mask & 255);
        }
}

/* 3.6.4: glDrawPixels of GL_STENCIL_INDEX writes indices under the
 * stencil write mask and the scissor, whatever the tests are; bytes,
 * bitmaps, the index shift and offset, GL_MAP_STENCIL */
static void s_zsrect_stencil(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char sv8[12 * 8], bits[13 * 5];
    static int sv[12 * 8], sb[13 * 5];
    static const struct pstore ps1 = { 0, 0, 0, 1, 0 };
    int i;
    if (!e->sbits) {
        g->RasterPos2i(1, 1);
        g->DrawPixels(1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sv8);
        gls_expect_error(e, GL_INVALID_OPERATION, "no stencil buffer");
        return;
    }
    for (i = 0; i < 12 * 8; i++) {
        sv8[i] = (unsigned char)(i * 13 + 7);
        sv[i] = sv8[i];
    }
    gls_clear_to(e, 32, 64, 96, 255);
    s_fill(e, 0x33);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->RasterPos2i(2, 2);
    g->DrawPixels(12, 8, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sv8);
    m_srect(e, 2, 2, 1, 1, 12, 8, sv, 255, 0, 0, e->w, e->h);
    g->StencilMask(0x0f);
    g->RasterPos2i(18, 2);
    g->DrawPixels(12, 8, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sv8);
    m_srect(e, 18, 2, 1, 1, 12, 8, sv, 0x0f, 0, 0, e->w, e->h);
    g->StencilMask(~0u);
    g->Enable(GL_SCISSOR_TEST);
    g->Scissor(4, 14, 6, 4);
    g->PixelZoom(2.0f, 2.0f);
    g->RasterPos2i(2, 12);
    g->DrawPixels(12, 8, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sv8);
    g->PixelZoom(1.0f, 1.0f);
    g->Disable(GL_SCISSOR_TEST);
    m_srect(e, 2, 12, 2, 2, 12, 8, sv, 255, 4, 14, 10, 18);
    if (!is_mesa(e)) {
        put_bitmap(&ps1, 0, 13, 5, 1, bits);
        for (i = 0; i < 13 * 5; i++) sb[i] = bits[i];
        g->RasterPos2i(30, 14);
        g->DrawPixels(13, 5, GL_STENCIL_INDEX, GL_BITMAP, client);
        m_srect(e, 30, 14, 1, 1, 13, 5, sb, 255, 0, 0, e->w, e->h);
    }
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glDrawPixels of GL_STENCIL_INDEX");
    s_check(e, "stencil rectangles: bytes, masked, zoomed under the scissor, a bitmap");
    gls_check(e, "the colour buffer as it was");
}

/* 3.6.3 on depth and stencil rectangles: the depth scale and bias, the
 * index shift and offset and GL_MAP_STENCIL */
static void s_zsrect_transfer(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static float zf[12 * 8];
    static double zv[12 * 8];
    static unsigned char sv8[12 * 8];
    static int sv[12 * 8], st[12 * 8];
    static GLfloat map[16];
    int i;
    for (i = 0; i < 12 * 8; i++) {
        zv[i] = ((i * 37) % 97) / 96.0;
        zf[i] = (float)zv[i];
        sv8[i] = (unsigned char)(i * 13 + 7);
        sv[i] = sv8[i];
    }
    for (i = 0; i < 16; i++) map[i] = (GLfloat)(200 - i * 9);
    gls_clear_to(e, 32, 64, 96, 255);
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (e->dbits) {
        z_fill(e, 0.5);
        g->Enable(GL_DEPTH_TEST);
        g->DepthFunc(GL_ALWAYS);
        g->PixelTransferf(GL_DEPTH_SCALE, 0.5f);    /* 3.6.3: scale and bias */
        g->PixelTransferf(GL_DEPTH_BIAS, 0.25f);
        g->RasterPos2i(2, 24);
        g->DrawPixels(12, 8, GL_DEPTH_COMPONENT, GL_FLOAT, zf);
        xfer_reset(e);
        for (i = 0; i < 12 * 8; i++) zv[i] = zv[i] * 0.5 + 0.25;
        m_zrect(e, 2, 24, 1, 1, 12, 8, zv, GL_ALWAYS, 0, 0, e->w, e->h);
        g->Disable(GL_DEPTH_TEST);
        g->DepthFunc(GL_LESS);
        z_check(e, "a depth rectangle scaled and biased", 1e-4);
    }
    if (e->sbits) {
        s_fill(e, 0x33);
        g->PixelTransferi(GL_INDEX_SHIFT, -2);
        g->PixelTransferi(GL_INDEX_OFFSET, 5);
        g->PixelTransferi(GL_MAP_STENCIL, 1);
        g->PixelMapfv(GL_PIXEL_MAP_S_TO_S, 16, map);
        g->RasterPos2i(34, 24);
        g->DrawPixels(12, 8, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sv8);
        xfer_reset(e);
        {
            static const GLfloat z = 0.0f;
            g->PixelMapfv(GL_PIXEL_MAP_S_TO_S, 1, &z);
        }
        for (i = 0; i < 12 * 8; i++) st[i] = (int)map[((sv[i] >> 2) + 5) & 15];
        m_srect(e, 34, 24, 1, 1, 12, 8, st, 255, 0, 0, e->w, e->h);
        s_check(e, "a stencil rectangle shifted, offset and mapped");
    }
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gls_expect_error(e, GL_NO_ERROR, "glDrawPixels");
}

/* 4.3.3 with D2: glCopyPixels of GL_DEPTH and GL_STENCIL */
static void s_zsrect_copy(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static double zv[12 * 8];
    static int sv[12 * 8];
    int i, j;
    gls_clear_to(e, 32, 64, 96, 255);
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    if (e->dbits) {
        z_fill(e, 1.0);
        for (i = 0; i < 4; i++) {
            gls_zs_clear(e, 2 + i * 3, 2, 5 + i * 3, 10, 0.125 + i * 0.125, 0, GL_DEPTH_BUFFER_BIT);
            for (j = 2; j < 10; j++) {
                int x;
                for (x = 2 + i * 3; x < 5 + i * 3; x++) zmod[j * e->w + x] = 0.125 + i * 0.125;
            }
        }
        for (i = 0; i < 12 * 8; i++) zv[i] = zmod[(2 + i / 12) * e->w + 2 + i % 12];
        g->Enable(GL_DEPTH_TEST);
        g->DepthFunc(GL_ALWAYS);
        g->RasterPos2i(20, 4);
        g->CopyPixels(2, 2, 12, 8, GL_DEPTH);
        m_zrect(e, 20, 4, 1, 1, 12, 8, zv, GL_ALWAYS, 0, 0, e->w, e->h);
        g->PixelZoom(2.0f, 2.0f);
        g->RasterPos2i(36, 20);
        g->CopyPixels(2, 2, 12, 8, GL_DEPTH);
        g->PixelZoom(1.0f, 1.0f);
        m_zrect(e, 36, 20, 2, 2, 12, 8, zv, GL_ALWAYS, 0, 0, e->w, e->h);
        g->Disable(GL_DEPTH_TEST);
        g->DepthFunc(GL_LESS);
        gls_expect_error(e, GL_NO_ERROR, "glCopyPixels of GL_DEPTH");
        z_check(e, "depths copied, also zoomed", 1e-4);
    } else {
        g->RasterPos2i(1, 1);
        g->CopyPixels(0, 0, 1, 1, GL_DEPTH);
        gls_expect_error(e, GL_INVALID_OPERATION, "no depth buffer");
    }
    if (e->sbits) {
        s_fill(e, 0);
        for (i = 0; i < 4; i++) {
            gls_zs_clear(e, 2, 2 + i * 2, 14, 4 + i * 2, 1.0, 0x21 + i * 0x35, GL_STENCIL_BUFFER_BIT);
            for (j = 2 + i * 2; j < 4 + i * 2; j++) {
                int x;
                for (x = 2; x < 14; x++) smod[j * e->w + x] = 0x21 + i * 0x35;
            }
        }
        for (i = 0; i < 12 * 8; i++) sv[i] = smod[(2 + i / 12) * e->w + 2 + i % 12];
        g->RasterPos2i(20, 4);
        g->CopyPixels(2, 2, 12, 8, GL_STENCIL);
        m_srect(e, 20, 4, 1, 1, 12, 8, sv, 255, 0, 0, e->w, e->h);
        g->StencilMask(0xf0);
        g->PixelZoom(-1.0f, 2.0f);
        g->RasterPos2i(40, 20);
        g->CopyPixels(2, 2, 12, 8, GL_STENCIL);
        g->PixelZoom(1.0f, 1.0f);
        g->StencilMask(~0u);
        m_srect(e, 40, 20, -1, 2, 12, 8, sv, 0xf0, 0, 0, e->w, e->h);
        gls_expect_error(e, GL_NO_ERROR, "glCopyPixels of GL_STENCIL");
        s_check(e, "stencil indices copied, also mirrored and masked");
    } else {
        g->RasterPos2i(1, 1);
        g->CopyPixels(0, 0, 1, 1, GL_STENCIL);
        gls_expect_error(e, GL_INVALID_OPERATION, "no stencil buffer");
    }
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

/* ------------------------------------------------------------ read additions */

/* an element of `type` at p as a double (little-endian) */
static double elem(GLenum type, const unsigned char *p)
{
    unsigned long u = (unsigned long)p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 |
                      (unsigned long)p[3] << 24;
    float f;
    unsigned char *q = (unsigned char *)&f;
    int k;
    switch (type) {
    case GL_UNSIGNED_BYTE: return p[0];
    case GL_BYTE: return (signed char)p[0];
    case GL_UNSIGNED_SHORT: return (double)(p[0] | p[1] << 8);
    case GL_SHORT: return (double)(short)(p[0] | p[1] << 8);
    case GL_UNSIGNED_INT: return (double)u;
    case GL_INT: return u >= 0x80000000ul ? (double)u - 4294967296.0 : (double)u;
    }
    for (k = 0; k < 4; k++) q[k] = p[k];
    return f;
}

/* table 4.7: component c in [0, 1] as an element of `type` */
static double conv(GLenum type, double c)
{
    switch (type) {
    case GL_UNSIGNED_BYTE: return c * 255.0;
    case GL_BYTE: return (255.0 * c - 1.0) / 2.0;
    case GL_UNSIGNED_SHORT: return c * 65535.0;
    case GL_SHORT: return (65535.0 * c - 1.0) / 2.0;
    case GL_UNSIGNED_INT: return c * 4294967295.0;
    case GL_INT: return (4294967295.0 * c - 1.0) / 2.0;
    }
    return c;
}

/* 4.3.2: colours read in every type (table 4.7) */
static void s_read_types(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum fmts[3] = { GL_RGBA, GL_LUMINANCE_ALPHA, GL_BLUE };
    const int rx = 4, ry = 5, rw = 11, rh = 6;
    int t, f, i, j, k, wrong = 0;
    gls_clear_to(e, 0, 0, 0, 255);
    draw_pat(e, 2, 3, 24, 16, GL_RGBA, GL_UNSIGNED_BYTE, 13);
    if (!gls_check(e, "the picture")) return;
    g->PixelStorei(GL_PACK_ALIGNMENT, 1);
    for (f = 0; f < 3; f++)
        for (t = 0; t < 7; t++) {
            GLenum ty = all_types[t];
            unsigned es = esize(ty), nc = ncomp(fmts[f]);
            if (f == 1 && (ty == GL_INT || ty == GL_UNSIGNED_INT) && is_mesa(e)) continue;  /* (Mesa 26 reads 0) */
            g->ReadPixels(rx, ry, rw, rh, fmts[f], ty, client);
            for (j = 0; j < rh; j++)
                for (i = 0; i < rw; i++) {
                    const GLubyte *p = &gls_got[((ry + j) * e->w + rx + i) * 4];
                    double c[4], l = (p[0] + p[1] + p[2]) / 255.0;
                    c[0] = f == 0 ? p[0] / 255.0 : f == 1 ? clamp01(l) : p[2] / 255.0;
                    c[1] = f == 0 ? p[1] / 255.0 : p[3] / 255.0;
                    c[2] = p[2] / 255.0;
                    c[3] = p[3] / 255.0;
                    for (k = 0; k < (int)nc; k++) {
                        double got = elem(ty, client + ((unsigned)(j * rw + i) * nc + (unsigned)k) * es);
                        double want = conv(ty, c[k]), tol = ty == GL_FLOAT ? 1e-6 : es == 4 ? 2000.0 : 0.51;
                        if (!nearf(got, want, tol)) {
                            if (!wrong) gls_note(e, "format %d type %d component %d: %d, want %d", f, t, k, (int)got, (int)want);
                            wrong++;
                        }
                    }
                }
        }
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glReadPixels");
    gls_say(e, !wrong, "three formats in seven types", "%d components wrong", wrong);
}

/* 4.3.2: the transfer operations on what is read: colour scale, bias and
 * maps, depth scale and bias, the stencil shift, offset and map */
static void s_read_transfer(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat map[4] = { 0.0f, 1.0f, 0.5f, 0.25f }, smap[16];
    const int rx = 4, ry = 5, rw = 11, rh = 6;
    int i, j, k, wrong = 0;
    for (i = 0; i < 16; i++) smap[i] = (GLfloat)(i * 11 + 3);
    gls_clear_to(e, 0, 0, 0, 255);
    draw_pat(e, 2, 3, 24, 16, GL_RGBA, GL_UNSIGNED_BYTE, 17);
    if (!gls_check(e, "the picture")) return;
    g->PixelStorei(GL_PACK_ALIGNMENT, 1);
    g->PixelTransferf(GL_RED_SCALE, 0.5f);
    g->PixelTransferf(GL_GREEN_BIAS, 0.25f);
    g->PixelTransferf(GL_BLUE_SCALE, -1.0f);
    g->PixelTransferf(GL_BLUE_BIAS, 1.0f);
    g->ReadPixels(rx, ry, rw, rh, GL_RGB, GL_UNSIGNED_BYTE, client);
    for (j = 0; j < rh; j++)
        for (i = 0; i < rw; i++) {
            const GLubyte *p = &gls_got[((ry + j) * e->w + rx + i) * 4];
            double c[3];
            c[0] = p[0] / 255.0 * 0.5;
            c[1] = clamp01(p[1] / 255.0 + 0.25);
            c[2] = 1.0 - p[2] / 255.0;
            for (k = 0; k < 3; k++)
                if (!nearf(client[(j * rw + i) * 3 + k], c[k] * 255.0, 1.01)) wrong++;
        }
    xfer_reset(e);
    gls_say(e, !wrong, "colour scale and bias", "%d components wrong", wrong);
    wrong = 0;
    g->PixelMapfv(GL_PIXEL_MAP_G_TO_G, 4, map);
    g->PixelTransferi(GL_MAP_COLOR, 1);         /* the other maps: one entry of 0 */
    g->ReadPixels(rx, ry, rw, rh, GL_RGB, GL_UNSIGNED_BYTE, client);
    g->PixelTransferi(GL_MAP_COLOR, 0);
    for (j = 0; j < rh; j++)
        for (i = 0; i < rw; i++) {
            const GLubyte *p = &gls_got[((ry + j) * e->w + rx + i) * 4];
            double want = map[(int)(p[1] / 255.0 * 3.0 + 0.5)] * 255.0;
            const unsigned char *q = client + (j * rw + i) * 3;
            if (q[0] != 0 || q[2] != 0 || !nearf(q[1], want, 1.01)) wrong++;
        }
    {
        static const GLfloat z = 0.0f;
        g->PixelMapfv(GL_PIXEL_MAP_G_TO_G, 1, &z);
    }
    gls_say(e, !wrong, "GL_MAP_COLOR", "%d groups wrong", wrong);
    if (e->dbits) {
        static float zr[8];
        gls_zs_clear(e, 0, 0, e->w, e->h, 0.5, 0, GL_DEPTH_BUFFER_BIT);
        g->PixelTransferf(GL_DEPTH_SCALE, 0.5f);
        g->PixelTransferf(GL_DEPTH_BIAS, 0.125f);
        g->ReadPixels(3, 3, 2, 2, GL_DEPTH_COMPONENT, GL_FLOAT, zr);
        g->PixelTransferf(GL_DEPTH_SCALE, 4.0f);        /* clamped */
        g->ReadPixels(3, 3, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, zr + 4);
        xfer_reset(e);
        gls_say(e, nearf(zr[0], 0.375, 1e-5) && nearf(zr[3], 0.375, 1e-5) && zr[4] == 1.0f, "depth scale and bias",
                "0.5 read as %d / 1000, clamped at 1", (int)(zr[0] * 1000));
    }
    if (e->sbits) {
        static unsigned short sr[4];
        gls_zs_clear(e, 0, 0, e->w, e->h, 1.0, 0x5a, GL_STENCIL_BUFFER_BIT);
        g->PixelTransferi(GL_INDEX_SHIFT, 1);
        g->PixelTransferi(GL_INDEX_OFFSET, 1);
        g->ReadPixels(3, 3, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_SHORT, sr);
        g->PixelTransferi(GL_INDEX_SHIFT, -4);
        g->PixelTransferi(GL_INDEX_OFFSET, 0);
        g->PixelMapfv(GL_PIXEL_MAP_S_TO_S, 16, smap);
        g->PixelTransferi(GL_MAP_STENCIL, 1);
        g->ReadPixels(3, 3, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_SHORT, sr + 1);
        xfer_reset(e);
        {
            static const GLfloat z = 0.0f;
            g->PixelMapfv(GL_PIXEL_MAP_S_TO_S, 1, &z);
        }
        gls_say(e, sr[0] == (0x5a << 1) + 1 && sr[1] == 5 * 11 + 3, "stencil shift, offset and map", "%u and %u",
                (unsigned)sr[0], (unsigned)sr[1]);
    }
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glReadPixels");
}

/* 4.3.2: stencil indices read as GL_BITMAP: the lowest bit of each, in
 * both bit orders, from a bit offset */
static void s_read_stencil_bitmap(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    const int rx = 3, ry = 2, rw = 21, rh = 7;
    int i, j, lsb, wrong = 0;
    if (!e->sbits) {
        g->ReadPixels(0, 0, 1, 1, GL_STENCIL_INDEX, GL_BITMAP, client);
        gls_expect_error(e, GL_INVALID_OPERATION, "no stencil buffer");
        return;
    }
    if (is_mesa(e)) {
        gls_note(e, "Mesa: not run");
        return;
    }
    s_fill(e, 0);
    for (i = 0; i < 6; i++) {
        int x0 = 2 + i * 4, y0 = 1 + i, v = 0x10 + i * 3;      /* odd and even indices */
        gls_zs_clear(e, x0, y0, x0 + 3, y0 + 4, 1.0, v, GL_STENCIL_BUFFER_BIT);
        for (j = y0; j < y0 + 4; j++) {
            int x;
            for (x = x0; x < x0 + 3; x++) smod[j * e->w + x] = v;
        }
    }
    g->PixelStorei(GL_PACK_ALIGNMENT, 2);
    for (lsb = 0; lsb < 2; lsb++) {
        unsigned skip = lsb ? 5 : 0, stride = 2 * ((skip + (unsigned)rw + 15) / 16), k;
        for (k = 0; k < 256; k++) client[k] = 0xaa;
        g->PixelStorei(GL_PACK_LSB_FIRST, lsb);
        g->PixelStorei(GL_PACK_SKIP_PIXELS, (GLint)skip);
        g->PixelStorei(GL_PACK_ROW_LENGTH, (GLint)(skip + (unsigned)rw));
        g->ReadPixels(rx, ry, rw, rh, GL_STENCIL_INDEX, GL_BITMAP, client);
        (void)stride;
        stride = 2 * ((skip + (unsigned)rw + 15) / 16);
        for (j = 0; j < rh; j++)
            for (i = 0; i < rw; i++) {
                unsigned b = skip + (unsigned)i;
                unsigned bit = lsb ? (client[(unsigned)j * stride + b / 8] >> (b % 8)) & 1u
                                   : (client[(unsigned)j * stride + b / 8] >> (7 - b % 8)) & 1u;
                if (bit != (unsigned)(smod[(ry + j) * e->w + rx + i] & 1)) wrong++;
            }
    }
    g->PixelStorei(GL_PACK_LSB_FIRST, 0);
    g->PixelStorei(GL_PACK_SKIP_PIXELS, 0);
    g->PixelStorei(GL_PACK_ROW_LENGTH, 0);
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glReadPixels");
    gls_say(e, !wrong, "stencil indices as a bitmap", "%d bits wrong of %d", wrong, 2 * rw * rh);
    g->ReadPixels(rx, ry, 1, 1, GL_RGBA, GL_BITMAP, client);
    gls_expect_error(e, GL_INVALID_ENUM, "GL_BITMAP colours");
}

/* ------------------------------------------------------------ the table */

const struct gls_scene gls_scenes_pixel[] = {
    { "pixstore", "unpack", s_pixstore_unpack },
    { "pixstore", "swap", s_pixstore_swap },
    { "pixstore", "pack", s_pixstore_pack },
    { "pixstore", "bitmap", s_pixstore_bitmap },
    { "rpos", "transform", s_rpos_transform },
    { "rpos", "clip", s_rpos_clip },
    { "rpos", "lit", s_rpos_lit },
    { "rpos", "texgen", s_rpos_texgen },
    { "bitmap", "glyph", s_bitmap_glyph },
    { "bitmap", "move", s_bitmap_move },
    { "bitmap", "invalid", s_bitmap_invalid },
    { "bitmap", "scissor", s_bitmap_scissor },
    { "bitmap", "textured", s_bitmap_textured },
    { "bitmap", "fog", s_bitmap_fog },
    { "drawpix", "formats", s_drawpix_formats },
    { "drawpix", "zoom", s_drawpix_zoom },
    { "drawpix", "transfer", s_drawpix_transfer },
    { "drawpix", "maps", s_drawpix_maps },
    { "drawpix", "index", s_drawpix_index },
    { "drawpix", "index-transfer", s_drawpix_index_transfer },
    { "drawpix", "blend", s_drawpix_blend },
    { "drawpix", "depth-test", s_drawpix_depth },
    { "drawpix", "clip", s_drawpix_clip },
    { "copypix", "color", s_copypix_color },
    { "copypix", "transfer", s_copypix_transfer },
    { "copypix", "clip", s_copypix_clip },
    { "zsrect", "depth", s_zsrect_depth },
    { "zsrect", "stencil", s_zsrect_stencil },
    { "zsrect", "transfer", s_zsrect_transfer },
    { "zsrect", "copy", s_zsrect_copy },
    { "read", "types", s_read_types },
    { "read", "transfer", s_read_transfer },
    { "read", "stencil-bitmap", s_read_stencil_bitmap },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial
 * values (the whole pixel store, the transfer state and its maps, the
 * zoom, a valid raster position at the window's origin) */
void gls_reset_pixel(struct gls *e)
{
    static const GLfloat z = 0.0f;
    int i;
    set_store(e, 0, &store0);
    set_store(e, 1, &store0);
    e->gl.PixelStorei(GL_PACK_LSB_FIRST, 0);
    e->gl.PixelStorei(GL_UNPACK_LSB_FIRST, 0);
    xfer_reset(e);
    for (i = 0; i < 10; i++) e->gl.PixelMapfv(GL_PIXEL_MAP_I_TO_I + (GLenum)i, 1, &z);
    e->gl.PixelZoom(1.0f, 1.0f);
    e->gl.RasterPos2i(0, 0);
}
