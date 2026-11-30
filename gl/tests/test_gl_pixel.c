/* SPDX-License-Identifier: MIT */
/* test_gl_pixel.c - the pixel core (gl/pixel.c) against a reference written
 * from GL 1.1 3.6 and 4.3.2: the layout of a rectangle in client memory
 * under every pixel store parameter (table 3.1), the element conversions
 * of every format and type (tables 3.4, 4.6, 4.7), the transfer operations
 * (scale, bias, the ten maps, index shift and offset, depth scale and
 * bias) in both directions over random images and states; the entries
 * (glPixelStore, glPixelTransfer, glPixelMap, glGetPixelMap, their errors
 * and glGet values); GL 1.2's packed types (docs/history/plans/gl13-plan.md WP1)
 * against a reference written from 1.2.1's tables 3.8-3.12 and 4.7 in
 * every type, format, byte order and alignment, their round trips and
 * every value of the 8- and 16-bit types, the pairing of table 3.8, the
 * three-dimensional rows, the pixel store's image fields; then, over the
 * fake channel, the raster position, glBitmap's and glDrawPixels'
 * vertices, the depth and stencil rectangles and glReadPixels' pack
 * state. The parts of GL 1.2 judge its entries by gl_caps_core(12): a
 * build with -DGL_CORE_BUILT=12 runs them in force, the others check that
 * GL 1.1 refuses them. */
#include "gltest.h"

/* ------------------------------------------------------------ the reference */

static u32 rnd_state = 12345u;
static u32 rnd(void)
{
    rnd_state = rnd_state * 1664525u + 1013904223u;
    return rnd_state >> 8;
}

static const GLenum types[7] = { GL_UNSIGNED_BYTE, GL_BYTE, GL_UNSIGNED_SHORT, GL_SHORT, GL_UNSIGNED_INT, GL_INT, GL_FLOAT };
static const GLenum cfmts[10] = { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA, GL_LUMINANCE, GL_LUMINANCE_ALPHA, GL_RGB, GL_RGBA,
                                  GL_BGR_EXT, GL_BGRA_EXT };

static u32 r_esize(GLenum t)
{
    return t == GL_UNSIGNED_BYTE || t == GL_BYTE ? 1 : t == GL_UNSIGNED_SHORT || t == GL_SHORT ? 2 : 4;
}

static u32 r_ncomp(GLenum f)
{
    return f == GL_LUMINANCE_ALPHA ? 2 : f == GL_RGB || f == GL_BGR_EXT ? 3 : f == GL_RGBA || f == GL_BGRA_EXT ? 4 : 1;
}

/* table 3.1 and the text under it: where group (x, y) of a w-wide image starts */
static size_t r_offset(const struct gl_pixelstore *ps, u32 w, GLenum f, GLenum t, u32 x, u32 y)
{
    u32 l = ps->row_length > 0 ? (u32)ps->row_length : w, n = r_ncomp(f), s = r_esize(t), a = (u32)ps->alignment, k;
    k = s >= a ? n * l : a / s * ((s * n * l + a - 1) / a);     /* elements a row */
    return ((size_t)ps->skip_rows + y) * k * s + ((size_t)ps->skip_pixels + x) * n * s;
}

/* an element as the host reads it after SWAP_BYTES */
static void r_elem(const u8 *p, u32 s, int swap, void *out)
{
    u8 b[4];
    u32 i;
    for (i = 0; i < s; i++) b[i] = swap ? p[s - 1 - i] : p[i];
    memcpy(out, b, s);
}

static double r_comp(GLenum t, const u8 *p, int swap)
{
    switch (t) {
    case GL_UNSIGNED_BYTE: return p[0] / 255.0;
    case GL_BYTE: return (2.0 * (signed char)p[0] + 1.0) / 255.0;
    case GL_UNSIGNED_SHORT: { unsigned short v; r_elem(p, 2, swap, &v); return v / 65535.0; }
    case GL_SHORT: { short v; r_elem(p, 2, swap, &v); return (2.0 * v + 1.0) / 65535.0; }
    case GL_UNSIGNED_INT: { unsigned v; r_elem(p, 4, swap, &v); return v / 4294967295.0; }
    case GL_INT: { int v; r_elem(p, 4, swap, &v); return (2.0 * v + 1.0) / 4294967295.0; }
    default: { float v; r_elem(p, 4, swap, &v); return v; }
    }
}

static double clamp01(double v) { return v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v; }

/* 3.6.3's RGBA transfer: scale and bias, then the x_TO_x maps; `nudge` moves
 * the map's index a hair (a float's product against the double's at a
 * rounding edge) */
static void r_xfer(const struct gl_context *c, double *v, double nudge)
{
    u32 k;
    for (k = 0; k < 4; k++) {
        v[k] = v[k] * c->st.xfer.scale[k] + c->st.xfer.bias[k];
        if (c->st.xfer.map_color) {
            u32 m = GL_PIXEL_MAP_R_TO_R - GL_PIXEL_MAP_I_TO_I + k;
            v[k] = c->pmap.v[m][(int)(clamp01(v[k] + nudge) * (c->pmap.size[m] - 1) + 0.5)];
        }
    }
}

static void r_group(GLenum f, GLenum t, const u8 *p, int swap, double *o)
{
    u32 s = r_esize(t);
    o[0] = o[1] = o[2] = 0.0;
    o[3] = 1.0;
    switch (f) {
    case GL_RED: o[0] = r_comp(t, p, swap); break;
    case GL_GREEN: o[1] = r_comp(t, p, swap); break;
    case GL_BLUE: o[2] = r_comp(t, p, swap); break;
    case GL_ALPHA: o[3] = r_comp(t, p, swap); break;
    case GL_LUMINANCE: o[0] = o[1] = o[2] = r_comp(t, p, swap); break;
    case GL_LUMINANCE_ALPHA: o[0] = o[1] = o[2] = r_comp(t, p, swap); o[3] = r_comp(t, p + s, swap); break;
    case GL_RGB: o[0] = r_comp(t, p, swap); o[1] = r_comp(t, p + s, swap); o[2] = r_comp(t, p + 2 * s, swap); break;
    case GL_BGR_EXT: o[2] = r_comp(t, p, swap); o[1] = r_comp(t, p + s, swap); o[0] = r_comp(t, p + 2 * s, swap); break;
    case GL_BGRA_EXT:
        o[2] = r_comp(t, p, swap); o[1] = r_comp(t, p + s, swap); o[0] = r_comp(t, p + 2 * s, swap);
        o[3] = r_comp(t, p + 3 * s, swap);
        break;
    default:
        o[0] = r_comp(t, p, swap); o[1] = r_comp(t, p + s, swap); o[2] = r_comp(t, p + 2 * s, swap);
        o[3] = r_comp(t, p + 3 * s, swap);
        break;
    }
}

/* table 4.7 */
static void r_out(GLenum t, double c, int swap, u8 *p, double *frac)
{
    u8 b[4];
    u32 s = r_esize(t), i;
    double x = 0.0;
    c = clamp01(c);
    switch (t) {
    case GL_UNSIGNED_BYTE: { x = c * 255.0; b[0] = (u8)(x + 0.5); break; }
    case GL_BYTE: { x = (255.0 * c - 1.0) / 2.0; b[0] = (u8)(signed char)(x + 0.5); break; }
    case GL_UNSIGNED_SHORT: { unsigned short v; x = c * 65535.0; v = (unsigned short)(x + 0.5); memcpy(b, &v, 2); break; }
    case GL_SHORT: { short v; x = (65535.0 * c - 1.0) / 2.0; v = (short)(x + 0.5); memcpy(b, &v, 2); break; }
    case GL_UNSIGNED_INT: { unsigned v; x = c * 4294967295.0; v = x + 0.5 >= 4294967295.0 ? 0xffffffffu : (unsigned)(x + 0.5); memcpy(b, &v, 4); break; }
    case GL_INT: { int v; x = (4294967295.0 * c - 1.0) / 2.0; v = x + 0.5 >= 2147483647.0 ? 0x7fffffff : (int)(x + 0.5); memcpy(b, &v, 4); break; }
    default: { float v = (float)c; memcpy(b, &v, 4); break; }
    }
    for (i = 0; i < s; i++) p[i] = swap ? b[s - 1 - i] : b[i];
    *frac = x + 0.5 - (double)(long long)(x + 0.5);
}

/* the element at p as a signed number of the host */
static long long r_value(GLenum t, const u8 *p, int swap)
{
    switch (t) {
    case GL_UNSIGNED_BYTE: return p[0];
    case GL_BYTE: return (signed char)p[0];
    case GL_UNSIGNED_SHORT: { unsigned short v; r_elem(p, 2, swap, &v); return v; }
    case GL_SHORT: { short v; r_elem(p, 2, swap, &v); return v; }
    case GL_UNSIGNED_INT: { unsigned v; r_elem(p, 4, swap, &v); return v; }
    case GL_INT: { int v; r_elem(p, 4, swap, &v); return v; }
    default: { float v; r_elem(p, 4, swap, &v); return (long long)v; }
    }
}

/* ------------------------------------------------------------ random states */

static void random_store(struct gl_pixelstore *ps, u32 w)
{
    static const GLint al[4] = { 1, 2, 4, 8 };
    ps->alignment = al[rnd() % 4];
    ps->row_length = rnd() % 3 ? 0 : (GLint)(w + rnd() % 5);
    ps->skip_rows = rnd() % 3 ? 0 : (GLint)(rnd() % 3);
    ps->skip_pixels = rnd() % 3 ? 0 : (GLint)(rnd() % 4);
    ps->swap_bytes = (GLboolean)(rnd() % 3 == 0);
    ps->lsb_first = (GLboolean)(rnd() % 2);
}

static void random_xfer(void)
{
    static const GLenum sc[4] = { GL_RED_SCALE, GL_GREEN_SCALE, GL_BLUE_SCALE, GL_ALPHA_SCALE };
    static const GLenum bi[4] = { GL_RED_BIAS, GL_GREEN_BIAS, GL_BLUE_BIAS, GL_ALPHA_BIAS };
    u32 k, i;
    for (k = 0; k < 4; k++) {
        G(PixelTransferf)(sc[k], rnd() % 2 ? 1.0f : (GLfloat)(rnd() % 400) / 100.0f - 1.0f);
        G(PixelTransferf)(bi[k], rnd() % 2 ? 0.0f : (GLfloat)(rnd() % 200) / 100.0f - 1.0f);
    }
    G(PixelTransferi)(GL_MAP_COLOR, rnd() % 3 == 0);
    G(PixelTransferi)(GL_MAP_STENCIL, rnd() % 2);
    G(PixelTransferi)(GL_INDEX_SHIFT, rnd() % 2 ? 0 : (GLint)(rnd() % 7) - 3);
    G(PixelTransferi)(GL_INDEX_OFFSET, rnd() % 2 ? 0 : (GLint)(rnd() % 9) - 4);
    G(PixelTransferf)(GL_DEPTH_SCALE, rnd() % 2 ? 1.0f : (GLfloat)(rnd() % 300) / 100.0f - 1.0f);
    G(PixelTransferf)(GL_DEPTH_BIAS, rnd() % 2 ? 0.0f : (GLfloat)(rnd() % 100) / 100.0f - 0.5f);
    for (k = 0; k < 10; k++) {
        GLfloat v[256];
        GLint n = k < 6 ? 1 << (rnd() % 9) : 1 + (GLint)(rnd() % 256);
        for (i = 0; i < (u32)n; i++) v[i] = k < 2 ? (GLfloat)(rnd() % 300) : (GLfloat)(rnd() % 1001) / 1000.0f;
        G(PixelMapfv)(GL_PIXEL_MAP_I_TO_I + k, n, v);
    }
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static int near(double a, double b)
{
    double d = a - b, m = b < 0 ? -b : b;
    if (d < 0) d = -d;
    return d <= 1e-5 * (m > 1.0 ? m : 1.0);
}

/* ------------------------------------------------------------ layout, colour rows */

static u8 img[64 * 1024];
static u8 out[64 * 1024];

static void test_color(void)
{
    u32 it, x, y, k, bad_un = 0, bad_un8 = 0, bad_pk = 0, bad_lay = 0, bad_pk8 = 0;
    for (it = 0; it < 4000; it++) {
        struct gl_pixelstore ps;
        GLenum f = cfmts[rnd() % 10], t = types[rnd() % 7];
        u32 w = 1 + rnd() % 70, h = 1 + rnd() % 3, flags = rnd() % 4 ? GL_PX_XFER : 0, s = r_esize(t), n = r_ncomp(f), i;
        GLfloat got[70 * 4], src[70 * 4];
        GLubyte got8[70 * 4];
        random_store(&ps, w);
        if (it % 16 == 0) random_xfer();
        for (i = 0; i < sizeof img; i++) img[i] = (u8)rnd();
        if (t == GL_FLOAT)              /* floats around [0, 1] */
            for (i = 0; i + 4 <= sizeof img; i += 4) {
                float v = (float)(rnd() % 1500) / 1000.0f - 0.25f;
                u8 b[4];
                memcpy(b, &v, 4);
                for (k = 0; k < 4; k++) img[i + k] = ps.swap_bytes ? b[3 - k] : b[k];
            }
        /* the layout */
        if (gl_px_stride(&ps, w, f, t) != r_offset(&ps, w, f, t, 0, 1) - r_offset(&ps, w, f, t, 0, 0)) bad_lay++;
        for (y = 0; y < h; y++) {
            const u8 *row = gl_px_row(&ps, w, h, f, t, img, y, NULL);
            if (row != img + r_offset(&ps, w, f, t, 0, y)) bad_lay++;
            gl_px_unpack_rgba(C, &ps, f, t, row, 0, w, got, flags);
            gl_px_unpack_rgba8(C, &ps, f, t, row, 0, w, got8, flags);
            for (x = 0; x < w; x++) {
                static const double nudges[3] = { 0.0, 1e-5, -1e-5 };
                u32 ok = 0, ok8 = 0, nd;
                for (nd = 0; nd < 3; nd++) {
                    double want[4];
                    r_group(f, t, img + r_offset(&ps, w, f, t, x, y), ps.swap_bytes, want);
                    if (flags) r_xfer(C, want, nudges[nd]);
                    for (k = 0; k < 4; k++) {
                        double b = clamp01(want[k]) * 255.0;
                        int q = (int)(b + 0.5), d = q - got8[x * 4 + k];
                        double fr = b + 0.5 - q;
                        if (near(got[x * 4 + k], want[k])) ok |= 1u << k;
                        if (!d || ((d == 1 || d == -1) && (fr < 1e-3 || fr > 1.0 - 1e-3))) ok8 |= 1u << k;
                    }
                }
                if (ok != 15) bad_un++;
                if (ok8 != 15) bad_un8++;
            }
        }
        /* the other way: a row of RGBA floats into the format */
        for (i = 0; i < w * 4; i++) src[i] = (GLfloat)(rnd() % 1400) / 1000.0f - 0.2f;
        memset(out, 0xaa, w * n * s + 8);
        gl_px_pack_rgba(C, &ps, f, t, src, w, out, flags);
        if (out[w * n * s] != 0xaa) bad_pk++;
        for (x = 0; x < w; x++) {
          static const double nudges[3] = { 0.0, 1e-5, -1e-5 };
          u32 okm = 0, nd, ncs = 0;
          for (nd = 0; nd < 3; nd++) {
            double v[4], o[4], fr;
            u8 e[4];
            u32 nc = 0;
            for (k = 0; k < 4; k++) v[k] = src[x * 4 + k];
            if (flags) r_xfer(C, v, nudges[nd]);
            switch (f) {
            case GL_RED: o[nc++] = v[0]; break;
            case GL_GREEN: o[nc++] = v[1]; break;
            case GL_BLUE: o[nc++] = v[2]; break;
            case GL_ALPHA: o[nc++] = v[3]; break;
            case GL_LUMINANCE: o[nc++] = clamp01(v[0]) + clamp01(v[1]) + clamp01(v[2]); break;
            case GL_LUMINANCE_ALPHA: o[nc++] = clamp01(v[0]) + clamp01(v[1]) + clamp01(v[2]); o[nc++] = v[3]; break;
            case GL_RGB: o[0] = v[0]; o[1] = v[1]; o[2] = v[2]; nc = 3; break;
            case GL_BGR_EXT: o[0] = v[2]; o[1] = v[1]; o[2] = v[0]; nc = 3; break;
            case GL_BGRA_EXT: o[0] = v[2]; o[1] = v[1]; o[2] = v[0]; o[3] = v[3]; nc = 4; break;
            default: o[0] = v[0]; o[1] = v[1]; o[2] = v[2]; o[3] = v[3]; nc = 4; break;
            }
            ncs = nc;
            for (k = 0; k < nc; k++) {
                const u8 *g = out + (x * n + k) * s;
                int good = 1;
                r_out(t, o[k], ps.swap_bytes, e, &fr);
                if (t == GL_FLOAT) {
                    float a, b;
                    r_elem(g, 4, ps.swap_bytes, &a);
                    r_elem(e, 4, ps.swap_bytes, &b);
                    if (!near(a, b)) good = 0;
                } else if (memcmp(g, e, s)) {
                    /* a float's product against the double's: one step, where the value lies at a rounding edge
                     * or the type has more bits than a float */
                    long long a = r_value(t, g, ps.swap_bytes), b = r_value(t, e, ps.swap_bytes), d = a - b;
                    long long tol = s == 4 ? 600 : 1;
                    if (d < 0) d = -d;
                    if (d > tol || (s < 4 && fr > 2e-2 && fr < 1.0 - 2e-2)) good = 0;
                }
                if (good) okm |= 1u << k;
            }
          }
          if (okm != (1u << ncs) - 1u) bad_pk++;
        }
        /* the byte form: what the float form gives for the bytes' values */
        if (it % 4 == 0) {
            GLubyte b8[70 * 4];
            u8 o2[70 * 16];
            for (i = 0; i < w * 4; i++) {
                b8[i] = (GLubyte)rnd();
                src[i] = b8[i] / 255.0f;
            }
            gl_px_pack_rgba8(C, &ps, f, t, b8, w, out, flags);
            gl_px_pack_rgba(C, &ps, f, t, src, w, o2, flags);
            if (memcmp(out, o2, w * n * s)) bad_pk8++;
        }
    }
    CHECKF(bad_lay == 0, "%u rows not where table 3.1 puts them", bad_lay);
    CHECKF(bad_un == 0, "%u components unpacked wrongly", bad_un);
    CHECKF(bad_un8 == 0, "%u components unpacked to bytes wrongly", bad_un8);
    CHECKF(bad_pk == 0, "%u components packed wrongly", bad_pk);
    CHECKF(bad_pk8 == 0, "%u rows packed from bytes differ from the float form", bad_pk8);
}

/* ------------------------------------------------------------ indices, bitmaps, depths */

static u32 r_bit(const struct gl_pixelstore *ps, u32 w, const u8 *p, u32 x, u32 y)
{
    u32 l = ps->row_length > 0 ? (u32)ps->row_length : w, a = (u32)ps->alignment;
    u32 k = a * ((l + 8 * a - 1) / (8 * a));
    const u8 *row = p + ((size_t)ps->skip_rows + y) * k;
    u32 i = (u32)ps->skip_pixels + x;
    return ps->lsb_first ? (row[i / 8] >> (i % 8)) & 1u : (row[i / 8] >> (7 - i % 8)) & 1u;
}

static u32 r_index_xfer(const struct gl_context *c, u32 v, int stencil, int to_rgba)
{
    const struct gl_pixelxfer *x = &c->st.xfer;
    u32 m;
    if (x->index_shift > 0) v <<= x->index_shift;
    else if (x->index_shift < 0) v >>= -x->index_shift;
    v += (u32)x->index_offset;
    m = stencil ? 1 : 0;                /* GL_PIXEL_MAP_S_TO_S, _I_TO_I */
    if (stencil ? x->map_stencil : (x->map_color && !to_rgba)) v = (u32)(c->pmap.v[m][v & (u32)(c->pmap.size[m] - 1)] + 0.5f);
    return v;
}

static void test_index(void)
{
    u32 it, x, y, k, bad_i = 0, bad_b = 0, bad_ci = 0, bad_z = 0, bad_po = 0, bad_pz = 0, bad_copy = 0;
    for (it = 0; it < 3000; it++) {
        struct gl_pixelstore ps, def;
        GLenum t = types[rnd() % 7];
        u32 w = 1 + rnd() % 70, h = 1 + rnd() % 3, flags = rnd() % 4 ? GL_PX_XFER : 0, s = r_esize(t), i, bit;
        int stencil = (int)(rnd() % 2);
        GLuint got[70], src[70];
        GLfloat gz[70], rgba[70 * 4], zs[70];
        random_store(&ps, w);
        gl_px_store_default(&def);
        if (it % 16 == 0) random_xfer();
        for (i = 0; i < sizeof img; i++) img[i] = (u8)rnd();
        if (t == GL_FLOAT)
            for (i = 0; i + 4 <= sizeof img; i += 4) {
                float v = (float)(rnd() % 3000) / 10.0f;
                u8 b[4];
                memcpy(b, &v, 4);
                for (k = 0; k < 4; k++) img[i + k] = ps.swap_bytes ? b[3 - k] : b[k];
            }
        for (y = 0; y < h; y++) {
            const u8 *row = gl_px_row(&ps, w, h, GL_COLOR_INDEX, t, img, y, &bit);
            /* indices of every type, as indices and as colours */
            gl_px_unpack_index(C, &ps, t, row, bit, w, got, flags | (stencil ? GL_PX_STENCIL : 0));
            gl_px_unpack_rgba(C, &ps, GL_COLOR_INDEX, t, row, bit, w, rgba, flags);
            gl_px_unpack_depth(C, &ps, t, row, w, gz, flags);
            for (x = 0; x < w; x++) {
                const u8 *p = img + r_offset(&ps, w, GL_COLOR_INDEX, t, x, y);
                u32 v = (u32)r_value(t, p, ps.swap_bytes), vi = flags ? r_index_xfer(C, v, stencil, 0) : v;
                u32 vc = flags ? r_index_xfer(C, v, 0, 1) : v;
                double z = r_comp(t, p, ps.swap_bytes);
                if (got[x] != vi) bad_i++;
                for (k = 0; k < 4; k++)
                    if (rgba[x * 4 + k] != C->pmap.v[2 + k][vc & (u32)(C->pmap.size[2 + k] - 1)]) bad_ci++;
                if (flags) z = z * C->st.xfer.depth_scale + C->st.xfer.depth_bias;
                if (!near(gz[x], clamp01(z))) bad_z++;
            }
            /* bitmaps */
            row = gl_px_row(&ps, w, h, GL_COLOR_INDEX, GL_BITMAP, img, y, &bit);
            gl_px_unpack_index(C, &ps, GL_BITMAP, row, bit, w, got, 0);
            for (x = 0; x < w; x++)
                if (got[x] != r_bit(&ps, w, img, x, y)) bad_b++;
        }
        /* an image copied into the default layout reads the same there */
        {
            GLenum f = rnd() % 2 ? GL_COLOR_INDEX : cfmts[rnd() % 10], ct = rnd() % 4 ? t : GL_BITMAP;
            if (ct == GL_BITMAP) f = GL_COLOR_INDEX;
            memset(out, 0x55, sizeof out);
            gl_px_copy_image(&ps, w, h, f, ct, img, out);
            if (out[gl_px_image_bytes(w, h, f, ct)] != 0x55) bad_copy++;
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++) {
                    if (ct == GL_BITMAP) {
                        if (r_bit(&ps, w, img, x, y) != r_bit(&def, w, out, x, y)) bad_copy++;
                    } else {
                        const u8 *a = img + r_offset(&ps, w, f, ct, x, y), *b = out + r_offset(&def, w, f, ct, x, y);
                        for (k = 0; k < r_ncomp(f); k++)
                            if (r_value(ct, a + k * s, ps.swap_bytes) != r_value(ct, b + k * s, 0) && ct != GL_FLOAT) bad_copy++;
                    }
                }
        }
        /* packing indices (table 4.6) and depths */
        for (i = 0; i < w; i++) {
            src[i] = rnd() % 4 ? rnd() % 300 : rnd() << 8 | rnd();
            zs[i] = (GLfloat)(rnd() % 1400) / 1000.0f - 0.2f;
        }
        memset(out, 0, sizeof out);
        gl_px_pack_index(C, &ps, t, src, w, out, 0, flags | (stencil ? GL_PX_STENCIL : 0));
        for (x = 0; x < w; x++) {
            static const u32 mask[7] = { 0xffu, 0x7fu, 0xffffu, 0x7fffu, 0xffffffffu, 0x7fffffffu, 0 };
            u32 v = flags ? r_index_xfer(C, src[x], stencil, 0) : src[x], ti;
            for (ti = 0; types[ti] != t; ti++) {}
            if (t == GL_FLOAT) {
                float a;
                r_elem(out + x * 4, 4, ps.swap_bytes, &a);
                if (!near(a, (double)v)) bad_po++;
            } else if ((u32)r_value(t, out + x * s, ps.swap_bytes) != (v & mask[ti])) {
                bad_po++;
            }
        }
        gl_px_pack_index(C, &ps, GL_BITMAP, src, w, out, 3, 0);
        for (x = 0; x < w; x++) {
            u32 i2 = x + 3, b = ps.lsb_first ? (out[i2 / 8] >> (i2 % 8)) & 1u : (out[i2 / 8] >> (7 - i2 % 8)) & 1u;
            if (b != (src[x] & 1u)) bad_po++;
        }
        gl_px_pack_depth(C, &ps, t, zs, w, out, flags);
        for (x = 0; x < w; x++) {
            double z = zs[x], fr;
            u8 e[4];
            if (flags) z = z * C->st.xfer.depth_scale + C->st.xfer.depth_bias;
            r_out(t, z, ps.swap_bytes, e, &fr);
            if (t == GL_FLOAT) {
                float a, b;
                r_elem(out + x * 4, 4, ps.swap_bytes, &a);
                r_elem(e, 4, ps.swap_bytes, &b);
                if (!near(a, b)) bad_pz++;
            } else {
                long long d = r_value(t, out + x * s, ps.swap_bytes) - r_value(t, e, ps.swap_bytes);
                if (d < 0) d = -d;
                if (d > (s == 4 ? 600 : 1)) bad_pz++;
            }
        }
    }
    CHECKF(bad_i == 0, "%u indices unpacked wrongly", bad_i);
    CHECKF(bad_ci == 0, "%u indices not the I_TO_x maps' colours", bad_ci);
    CHECKF(bad_b == 0, "%u bitmap bits wrong", bad_b);
    CHECKF(bad_z == 0, "%u depths unpacked wrongly", bad_z);
    CHECKF(bad_copy == 0, "%u elements of copied images differ", bad_copy);
    CHECKF(bad_po == 0, "%u indices packed wrongly", bad_po);
    CHECKF(bad_pz == 0, "%u depths packed wrongly", bad_pz);
}

/* ------------------------------------------------------------ the entries */

static void reset_xfer(void)
{
    static const GLenum one[5] = { GL_RED_SCALE, GL_GREEN_SCALE, GL_BLUE_SCALE, GL_ALPHA_SCALE, GL_DEPTH_SCALE };
    static const GLenum zero[9] = { GL_RED_BIAS, GL_GREEN_BIAS, GL_BLUE_BIAS, GL_ALPHA_BIAS, GL_DEPTH_BIAS, GL_MAP_COLOR,
                                    GL_MAP_STENCIL, GL_INDEX_SHIFT, GL_INDEX_OFFSET };
    GLfloat z = 0.0f;
    u32 i;
    for (i = 0; i < 5; i++) G(PixelTransferf)(one[i], 1.0f);
    for (i = 0; i < 9; i++) G(PixelTransferf)(zero[i], 0.0f);
    for (i = 0; i < 10; i++) G(PixelMapfv)(GL_PIXEL_MAP_I_TO_I + i, 1, &z);
}

/* the float forms of glPixelStore and glPixelTransfer (1.2.1 3.6.1, 3.6.3;
 * GL 1.1 the same): an integer parameter takes the value rounded to the
 * nearest integer, a boolean one GL_TRUE for any value but 0; the
 * generated glPixelStoref (gldispatch.py derive) and pixel.c */
static void test_float_params(void)
{
    static const struct { GLfloat f; GLint want; } rounds[] = {
        { 2.6f, 3 }, { 2.4f, 2 }, { 2.5f, 3 }, { 0.49999997f, 0 }, { -0.4f, 0 }, { 7.0f, 7 }, { 1e20f, 2147483647 },
    };
    static const GLenum ints[3] = { GL_UNPACK_ROW_LENGTH, GL_PACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS };
    static const GLenum bools[4] = { GL_PACK_SWAP_BYTES, GL_PACK_LSB_FIRST, GL_UNPACK_SWAP_BYTES, GL_UNPACK_LSB_FIRST };
    GLint v;
    u32 k, i;
    for (k = 0; k < 3; k++)
        for (i = 0; i < sizeof rounds / sizeof rounds[0]; i++) {
            v = -5;
            G(PixelStoref)(ints[k], rounds[i].f);
            G(GetIntegerv)(ints[k], &v);
            CHECKF(G(GetError)() == GL_NO_ERROR && v == rounds[i].want, "glPixelStoref(0x%x, %g): %d, want %d",
                   ints[k], (double)rounds[i].f, v, rounds[i].want);
        }
    /* -0.6 rounds to -1: out of range, the value kept */
    G(PixelStoref)(GL_UNPACK_ROW_LENGTH, -0.6f);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(GetIntegerv)(GL_UNPACK_ROW_LENGTH, &v);
    CHECK(v == 2147483647);
    /* the alignment: 3.6 and 4.4 round to 4, 1.6 to 2; 2.5 to 3 is out of range */
    G(PixelStoref)(GL_PACK_ALIGNMENT, 3.6f);
    G(GetIntegerv)(GL_PACK_ALIGNMENT, &v);
    CHECK(G(GetError)() == GL_NO_ERROR && v == 4);
    G(PixelStoref)(GL_UNPACK_ALIGNMENT, 1.6f);
    G(GetIntegerv)(GL_UNPACK_ALIGNMENT, &v);
    CHECK(G(GetError)() == GL_NO_ERROR && v == 2);
    G(PixelStoref)(GL_UNPACK_ALIGNMENT, 2.5f);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(PixelStoref)(GL_PACK_ALIGNMENT, 4.4f);
    G(GetIntegerv)(GL_PACK_ALIGNMENT, &v);
    CHECK(G(GetError)() == GL_NO_ERROR && v == 4);
    for (k = 0; k < 4; k++) {
        G(PixelStoref)(bools[k], 0.25f);        /* not 0: GL_TRUE, though it rounds to 0 */
        G(GetIntegerv)(bools[k], &v);
        CHECKF(G(GetError)() == GL_NO_ERROR && v == GL_TRUE, "glPixelStoref(0x%x, 0.25): %d", bools[k], v);
        G(PixelStoref)(bools[k], -0.0f);
        G(GetIntegerv)(bools[k], &v);
        CHECK(G(GetError)() == GL_NO_ERROR && v == GL_FALSE);
    }
    for (k = 0; k < 3; k++) G(PixelStorei)(ints[k], 0);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 4);
    /* glPixelTransferf's two integers; the i form exact */
    G(PixelTransferf)(GL_INDEX_SHIFT, 2.6f);
    G(GetIntegerv)(GL_INDEX_SHIFT, &v);
    CHECK(v == 3 && C->st.xfer.index_shift == 3);
    G(PixelTransferf)(GL_INDEX_SHIFT, -2.6f);
    G(GetIntegerv)(GL_INDEX_SHIFT, &v);
    CHECK(v == -3 && C->st.xfer.index_shift == -3);
    G(PixelTransferf)(GL_INDEX_OFFSET, 9.5f);
    G(GetIntegerv)(GL_INDEX_OFFSET, &v);
    CHECK(v == 10 && C->st.xfer.index_offset == 10);
    G(PixelTransferf)(GL_INDEX_OFFSET, -1.4f);
    CHECK(C->st.xfer.index_offset == -1);
    G(PixelTransferi)(GL_INDEX_OFFSET, -7);
    CHECK(C->st.xfer.index_offset == -7);
    G(PixelTransferf)(GL_MAP_COLOR, 0.25f);
    CHECK(C->st.xfer.map_color == GL_TRUE);
    CHECK(G(GetError)() == GL_NO_ERROR);
    reset_xfer();
}

static void test_entries(void)
{
    static const GLenum store[12] = { GL_PACK_SWAP_BYTES, GL_PACK_LSB_FIRST, GL_PACK_ROW_LENGTH, GL_PACK_SKIP_ROWS,
                                      GL_PACK_SKIP_PIXELS, GL_PACK_ALIGNMENT, GL_UNPACK_SWAP_BYTES, GL_UNPACK_LSB_FIRST,
                                      GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS,
                                      GL_UNPACK_ALIGNMENT };
    GLint v, i;
    GLfloat f, fv[300];
    GLuint ui[300];
    GLushort us[300];
    u32 k;
    /* table 6.17's initial values */
    for (k = 0; k < 12; k++) {
        G(GetIntegerv)(store[k], &v);
        CHECK(v == (k % 6 == 5 ? 4 : 0));
    }
    G(GetFloatv)(GL_RED_SCALE, &f);
    CHECK(f == 1.0f);
    G(GetFloatv)(GL_DEPTH_BIAS, &f);
    CHECK(f == 0.0f);
    G(GetIntegerv)(GL_PIXEL_MAP_A_TO_A_SIZE, &v);
    CHECK(v == 1);
    G(GetFloatv)(GL_ZOOM_X, &f);
    CHECK(f == 1.0f && G(GetError)() == GL_NO_ERROR);
    /* glPixelStore: every parameter, both forms */
    for (k = 0; k < 12; k++) {
        GLint val = k % 6 < 2 ? 1 : k % 6 == 5 ? 8 : 3 + (GLint)k;
        G(PixelStorei)(store[k], k % 6 < 2 ? 7 : val);          /* a boolean: any non-zero */
        G(GetIntegerv)(store[k], &v);
        CHECK(v == val && G(GetError)() == GL_NO_ERROR);
        if (k % 6 >= 2) {
            G(PixelStorei)(store[k], -1);
            CHECK(G(GetError)() == GL_INVALID_VALUE);
        }
        G(PixelStoref)(store[k], k % 6 == 5 ? 4.0f : 0.0f);
        G(GetIntegerv)(store[k], &v);
        CHECK(v == (k % 6 == 5 ? 4 : 0));
    }
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 3);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(PixelStorei)(GL_ZOOM_X, 1);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
    G(PixelTransferf)(GL_RED_SCALE, 2.0f);
    G(PixelMapfv)(GL_PIXEL_MAP_R_TO_R, 1, fv);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION && C->unpack.alignment == 4 && C->st.xfer.scale[0] == 1.0f);
    /* glPixelTransfer */
    G(PixelTransferf)(GL_GREEN_BIAS, 0.25f);
    G(PixelTransferi)(GL_INDEX_SHIFT, -3);
    G(PixelTransferi)(GL_INDEX_OFFSET, 77);
    G(PixelTransferi)(GL_MAP_STENCIL, 5);
    G(GetFloatv)(GL_GREEN_BIAS, &f);
    G(GetIntegerv)(GL_INDEX_SHIFT, &v);
    G(GetIntegerv)(GL_INDEX_OFFSET, &i);
    CHECK(f == 0.25f && v == -3 && i == 77 && C->st.xfer.map_stencil == GL_TRUE);
    G(PixelTransferf)(GL_ZOOM_X, 1.0f);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    /* glPixelMap: sizes, the three forms, the conversions back */
    for (k = 0; k < 300; k++) {
        fv[k] = (GLfloat)k / 128.0f - 0.25f;
        ui[k] = k * 0x01010101u;
        us[k] = (GLushort)(k * 257u);
    }
    G(PixelMapfv)(GL_PIXEL_MAP_R_TO_R, 0, fv);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(PixelMapfv)(GL_PIXEL_MAP_R_TO_R, GL_PIXEL_MAP_MAX + 1, fv);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(PixelMapfv)(GL_PIXEL_MAP_I_TO_R, 12, fv);                 /* an index map: a power of two */
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(PixelMapfv)(GL_PIXEL_MAP_S_TO_S, 3, fv);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(PixelMapfv)(GL_PIXEL_MAP_A_TO_A + 1, 4, fv);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(PixelMapfv)(GL_PIXEL_MAP_G_TO_G, 200, fv);
    G(GetIntegerv)(GL_PIXEL_MAP_G_TO_G_SIZE, &v);
    CHECK(v == 200 && G(GetError)() == GL_NO_ERROR);
    memset(fv, 0, sizeof fv);
    G(GetPixelMapfv)(GL_PIXEL_MAP_G_TO_G, fv);
    CHECK(fv[0] == 0.0f && fv[64] == 0.25f && fv[199] == 1.0f && fv[200] == 0.0f);     /* clamped to [0, 1] */
    G(GetPixelMapuiv)(GL_PIXEL_MAP_G_TO_G, ui);
    CHECK(ui[0] == 0 && ui[199] == 0xffffffffu && ui[96] == 0x80000000u);
    G(GetPixelMapusv)(GL_PIXEL_MAP_G_TO_G, us);
    CHECK(us[0] == 0 && us[199] == 0xffff && us[96] == 0x8000);
    for (k = 0; k < 256; k++) {
        ui[k] = 1000 - k;
        us[k] = (GLushort)(k * 257u);
    }
    G(PixelMapuiv)(GL_PIXEL_MAP_I_TO_I, 256, ui);
    G(PixelMapusv)(GL_PIXEL_MAP_B_TO_B, 256, us);
    G(PixelMapuiv)(GL_PIXEL_MAP_A_TO_A, 2, ui + 300 - 2);
    memset(ui, 0, sizeof ui);
    G(GetPixelMapuiv)(GL_PIXEL_MAP_I_TO_I, ui);
    G(GetPixelMapfv)(GL_PIXEL_MAP_B_TO_B, fv);
    G(GetPixelMapusv)(GL_PIXEL_MAP_I_TO_I, us);
    CHECK(ui[0] == 1000 && ui[255] == 745 && us[7] == 993 && fv[255] == 1.0f && near(fv[128], 128.0 / 255.0));
    G(GetPixelMapfv)(GL_PIXEL_MAP_A_TO_A, fv);
    CHECK(near(fv[0], (double)(298u * 0x01010101u) / 4294967295.0) && G(GetError)() == GL_NO_ERROR);
    G(GetPixelMapfv)(GL_PIXEL_MAP_I_TO_I - 1, fv);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    reset_xfer();
    CHECK(gl_px_color_identity(C) && G(GetError)() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ GL 1.2's packed types */

/* tables 3.9-3.11 as the specification draws them: each type's element
 * bytes and the most and least significant bit of its first to fourth
 * component (docs/history/plans/gl13-plan.md WP1) */
static const struct {
    GLenum type;
    u32 size, n;
    int hi[4], lo[4];
} r_pk[12] = {
    { GL_UNSIGNED_BYTE_3_3_2, 1, 3, { 7, 4, 1, 0 }, { 5, 2, 0, 0 } },
    { GL_UNSIGNED_BYTE_2_3_3_REV, 1, 3, { 2, 5, 7, 0 }, { 0, 3, 6, 0 } },
    { GL_UNSIGNED_SHORT_5_6_5, 2, 3, { 15, 10, 4, 0 }, { 11, 5, 0, 0 } },
    { GL_UNSIGNED_SHORT_5_6_5_REV, 2, 3, { 4, 10, 15, 0 }, { 0, 5, 11, 0 } },
    { GL_UNSIGNED_SHORT_4_4_4_4, 2, 4, { 15, 11, 7, 3 }, { 12, 8, 4, 0 } },
    { GL_UNSIGNED_SHORT_4_4_4_4_REV, 2, 4, { 3, 7, 11, 15 }, { 0, 4, 8, 12 } },
    { GL_UNSIGNED_SHORT_5_5_5_1, 2, 4, { 15, 10, 5, 0 }, { 11, 6, 1, 0 } },
    { GL_UNSIGNED_SHORT_1_5_5_5_REV, 2, 4, { 4, 9, 14, 15 }, { 0, 5, 10, 15 } },
    { GL_UNSIGNED_INT_8_8_8_8, 4, 4, { 31, 23, 15, 7 }, { 24, 16, 8, 0 } },
    { GL_UNSIGNED_INT_8_8_8_8_REV, 4, 4, { 7, 15, 23, 31 }, { 0, 8, 16, 24 } },
    { GL_UNSIGNED_INT_10_10_10_2, 4, 4, { 31, 21, 11, 1 }, { 22, 12, 2, 0 } },
    { GL_UNSIGNED_INT_2_10_10_10_REV, 4, 4, { 9, 19, 29, 31 }, { 0, 10, 20, 30 } },
};

/* every format an image command knows */
static const GLenum all_fmts[13] = { GL_COLOR_INDEX, GL_STENCIL_INDEX, GL_DEPTH_COMPONENT, GL_RED, GL_GREEN, GL_BLUE,
                                     GL_ALPHA, GL_RGB, GL_RGBA, GL_BGR, GL_BGRA, GL_LUMINANCE, GL_LUMINANCE_ALPHA };

/* the f-th format type t pairs with (table 3.8) */
static GLenum r_pk_fmt(u32 t, u32 f)
{
    return r_pk[t].n == 3 ? GL_RGB : f ? GL_BGRA : GL_RGBA;
}

/* table 3.7: the element at p as the number it is after SWAP_BYTES */
static u32 r_pk_elem(u32 size, const u8 *p, int swap)
{
    u32 v = 0, i;
    for (i = 0; i < size; i++) v |= (u32)p[swap ? size - 1 - i : i] << (8 * i);
    return v;
}

static void r_pk_put(u32 size, u32 v, int swap, u8 *p)
{
    u32 i;
    for (i = 0; i < size; i++) p[swap ? size - 1 - i : i] = (u8)(v >> (8 * i));
}

/* table 3.12: the component (0 R .. 3 A) component k of a group of `format` is */
static u32 r_pk_comp(GLenum format, u32 k)
{
    static const u32 bgra[4] = { 2, 1, 0, 3 };
    return format == GL_BGRA ? bgra[k] : k;
}

static u32 r_pk_bits(u32 t, u32 k)
{
    return (u32)(r_pk[t].hi[k] - r_pk[t].lo[k] + 1);
}

/* 3.6.4 "Conversion to floating-point": field c of N bits is c / (2^N - 1) */
static void r_pk_group(u32 t, GLenum format, u32 v, double *o)
{
    u32 k;
    o[0] = o[1] = o[2] = 0.0;
    o[3] = 1.0;
    for (k = 0; k < r_pk[t].n; k++) {
        u32 m = (1u << r_pk_bits(t, k)) - 1u;
        o[r_pk_comp(format, k)] = (double)((v >> r_pk[t].lo[k]) & m) / (double)m;
    }
}

/* table 3.1 with 3.6.4's rule for packed groups (one element of `size` bytes) */
static size_t r_pk_offset(const struct gl_pixelstore *ps, u32 w, u32 size, u32 x, u32 y)
{
    u32 l = ps->row_length > 0 ? (u32)ps->row_length : w, a = (u32)ps->alignment, k;
    k = size >= a ? l : a / size * ((size * l + a - 1) / a);
    return ((size_t)ps->skip_rows + y) * k * size + ((size_t)ps->skip_pixels + x) * size;
}

/* the packed group at p is RGBA v packed by table 4.7 (c = (2^N - 1) f of
 * each field, f clamped to [0, 1], to the nearest); a field may be one
 * step off where the float's product and the double's lie on either side
 * of a rounding edge */
static int r_pk_packed_ok(u32 t, GLenum format, const double *v, u32 got)
{
    u32 k;
    for (k = 0; k < r_pk[t].n; k++) {
        u32 m = (1u << r_pk_bits(t, k)) - 1u, a = (got >> r_pk[t].lo[k]) & m;
        double e = clamp01(v[r_pk_comp(format, k)]) * m + 0.5, fr = e - (double)(u32)e;
        u32 b = (u32)e;
        if (a != b && !((a + 1 == b || b + 1 == a) && (fr < 1e-4 || fr > 1.0 - 1e-4))) return 0;
    }
    return 1;
}

static void test_packed(void)
{
    static const GLint al[4] = { 1, 2, 4, 8 };
    static const double nudges[3] = { 0.0, 1e-5, -1e-5 };
    u32 t, fi, sw, ai, it, x, y, k, i, cases = 0;
    u32 bad_lay = 0, bad_un = 0, bad_un8 = 0, bad_pk = 0, bad_pk8 = 0, bad_rt = 0, bad_err = 0, bad_val = 0;
    /* the element sizes and fields */
    for (t = 0; t < 12; t++) {
        CHECK(gl_px_esize(r_pk[t].type) == r_pk[t].size && gl_px_packed(r_pk[t].type) == r_pk[t].n);
        CHECK(gl_px_nelem(GL_RGBA, r_pk[t].type) == 1 && gl_px_gsize(GL_BGRA, r_pk[t].type) == r_pk[t].size);
        CHECK(gl_px_nelem(0x1234, r_pk[t].type) == 0);
    }
    CHECK(gl_px_packed(GL_UNSIGNED_BYTE) == 0 && gl_px_packed(GL_FLOAT) == 0 && gl_px_packed(GL_BITMAP) == 0);
    CHECK(gl_px_nelem(GL_RGBA, GL_UNSIGNED_SHORT) == 4 && gl_px_gsize(GL_RGB, GL_FLOAT) == 12);
    /* the pairing (table 3.8) while GL 1.2 is in force; before, no type at all */
    for (t = 0; t < 12; t++)
        for (fi = 0; fi < 13; fi++) {
            GLenum f = all_fmts[fi], want;
            int pairs = r_pk[t].n == 3 ? f == GL_RGB : f == GL_RGBA || f == GL_BGRA;
            want = !gl_caps_core(12) ? GL_INVALID_ENUM : pairs ? GL_NO_ERROR : GL_INVALID_OPERATION;
            if (gl_px_type_error(f, r_pk[t].type) != want) bad_err++;
        }
    for (fi = 0; fi < 13; fi++)
        if (gl_px_type_error(all_fmts[fi], GL_UNSIGNED_SHORT) || gl_px_type_error(all_fmts[fi], GL_BITMAP)) bad_err++;
    CHECKF(bad_err == 0, "%u format and type pairs judged against table 3.8 wrongly", bad_err);
    /* every type and format, swapped or not, under every alignment, with random row lengths and skips */
    for (t = 0; t < 12; t++)
        for (fi = 0; fi < (r_pk[t].n == 3 ? 1u : 2u); fi++)
            for (sw = 0; sw < 2; sw++)
                for (ai = 0; ai < 4; ai++)
                    for (it = 0; it < 12; it++) {
                        GLenum f = r_pk_fmt(t, fi), ty = r_pk[t].type;
                        struct gl_pixelstore ps;
                        u32 s = r_pk[t].size, w = 1 + rnd() % 70, h = 1 + rnd() % 3, flags = it % 4 == 3 ? GL_PX_XFER : 0;
                        GLfloat got[70 * 4], src[70 * 4];
                        GLubyte got8[70 * 4], b8[70 * 4];
                        u8 back[70 * 4];
                        const u8 *row;
                        cases++;
                        random_store(&ps, w);
                        ps.swap_bytes = (GLboolean)sw;
                        ps.alignment = al[ai];
                        if (it == 7) random_xfer();
                        if (it == 11) reset_xfer();
                        for (i = 0; i < sizeof img; i++) img[i] = (u8)rnd();
                        if (gl_px_stride(&ps, w, f, ty) != r_pk_offset(&ps, w, s, 0, 1) - r_pk_offset(&ps, w, s, 0, 0))
                            bad_lay++;
                        for (y = 0; y < h; y++) {
                            row = gl_px_row(&ps, w, h, f, ty, img, y, NULL);
                            if (row != img + r_pk_offset(&ps, w, s, 0, y)) bad_lay++;
                            gl_px_unpack_rgba(C, &ps, f, ty, row, 0, w, got, flags);
                            gl_px_unpack_rgba8(C, &ps, f, ty, row, 0, w, got8, flags);
                            for (x = 0; x < w; x++) {
                                u32 ok = 0, ok8 = 0, nd;
                                for (nd = 0; nd < 3; nd++) {
                                    double want[4];
                                    r_pk_group(t, f, r_pk_elem(s, img + r_pk_offset(&ps, w, s, x, y), (int)sw), want);
                                    if (flags) r_xfer(C, want, nudges[nd]);
                                    for (k = 0; k < 4; k++) {
                                        double b = clamp01(want[k]) * 255.0;
                                        int q = (int)(b + 0.5), d = q - got8[x * 4 + k];
                                        double fr = b + 0.5 - q;
                                        if (near(got[x * 4 + k], want[k])) ok |= 1u << k;
                                        if (!d || ((d == 1 || d == -1) && (fr < 1e-3 || fr > 1.0 - 1e-3))) ok8 |= 1u << k;
                                    }
                                }
                                if (ok != 15) bad_un++;
                                if (ok8 != 15) bad_un8++;
                            }
                        }
                        /* packing a row of floats (table 4.7), then of bytes (as the float form of the bytes) */
                        for (i = 0; i < w * 4; i++) src[i] = (GLfloat)(rnd() % 1400) / 1000.0f - 0.2f;
                        memset(out, 0xaa, w * s + 8);
                        gl_px_pack_rgba(C, &ps, f, ty, src, w, out, flags);
                        if (out[w * s] != 0xaa) bad_pk++;
                        for (x = 0; x < w; x++) {
                            u32 nd, good = 0;
                            for (nd = 0; nd < 3 && !good; nd++) {
                                double v[4];
                                for (k = 0; k < 4; k++) v[k] = src[x * 4 + k];
                                if (flags) r_xfer(C, v, nudges[nd]);
                                good = (u32)r_pk_packed_ok(t, f, v, r_pk_elem(s, out + x * s, (int)sw));
                            }
                            if (!good) bad_pk++;
                        }
                        for (i = 0; i < w * 4; i++) {
                            b8[i] = (GLubyte)rnd();
                            src[i] = b8[i] / 255.0f;
                        }
                        gl_px_pack_rgba8(C, &ps, f, ty, b8, w, out, flags);
                        gl_px_pack_rgba(C, &ps, f, ty, src, w, out + 4096, flags);
                        if (memcmp(out, out + 4096, w * s)) bad_pk8++;
                        /* round trips without transfer: every element back as it was, through floats and,
                         * for fields of at most 8 bits, through bytes */
                        row = gl_px_row(&ps, w, h, f, ty, img, 0, NULL);
                        gl_px_unpack_rgba(C, &ps, f, ty, row, 0, w, got, 0);
                        gl_px_pack_rgba(C, &ps, f, ty, got, w, back, 0);
                        if (memcmp(back, row, w * s)) bad_rt++;
                        gl_px_unpack_rgba8(C, &ps, f, ty, row, 0, w, got8, 0);
                        gl_px_pack_rgba8(C, &ps, f, ty, got8, w, back, 0);
                        if (r_pk_bits(t, 0) <= 8 && memcmp(back, row, w * s)) bad_rt++;
                    }
    reset_xfer();
    /* every value of the two 8-bit types and of the 16-bit ones, each format, swapped and not */
    for (t = 0; t < 8; t++)
        for (fi = 0; fi < (r_pk[t].n == 3 ? 1u : 2u); fi++)
            for (sw = 0; sw < 2; sw++) {
                struct gl_pixelstore d;
                GLenum f = r_pk_fmt(t, fi);
                u32 v, top = r_pk[t].size == 1 ? 256u : 65536u;
                gl_px_store_default(&d);
                d.swap_bytes = (GLboolean)sw;
                for (v = 0; v < top; v++) {
                    u8 e[2], back[2];
                    GLfloat f4[4];
                    GLubyte b4[4];
                    double want[4];
                    r_pk_put(r_pk[t].size, v, (int)sw, e);
                    gl_px_unpack_rgba(C, &d, f, r_pk[t].type, e, 0, 1, f4, GL_PX_XFER);
                    gl_px_unpack_rgba8(C, &d, f, r_pk[t].type, e, 0, 1, b4, GL_PX_XFER);
                    r_pk_group(t, f, v, want);
                    for (k = 0; k < 4; k++)
                        if (!near(f4[k], want[k]) || b4[k] != (GLubyte)(want[k] * 255.0 + 0.5)) bad_val++;
                    gl_px_pack_rgba(C, &d, f, r_pk[t].type, f4, 1, back, GL_PX_XFER);
                    if (memcmp(back, e, r_pk[t].size)) bad_val++;
                    gl_px_pack_rgba8(C, &d, f, r_pk[t].type, b4, 1, back, GL_PX_XFER);
                    if (memcmp(back, e, r_pk[t].size)) bad_val++;
                }
            }
    CHECKF(bad_lay == 0, "%u rows of packed groups not where table 3.1 puts them", bad_lay);
    CHECKF(bad_un == 0, "%u packed components unpacked wrongly (of %u images)", bad_un, cases);
    CHECKF(bad_un8 == 0, "%u packed components unpacked to bytes wrongly", bad_un8);
    CHECKF(bad_pk == 0, "%u packed groups packed wrongly", bad_pk);
    CHECKF(bad_pk8 == 0, "%u packed rows from bytes differ from the float form", bad_pk8);
    CHECKF(bad_rt == 0, "%u packed rows changed by an unpack and a pack", bad_rt);
    CHECKF(bad_val == 0, "%u values of the 8- and 16-bit types wrong", bad_val);
}

/* three-dimensional addressing (GL 1.2 3.8.1): images `image height`
 * rows apart, `skip images` of them skipped; the 2D layout ignores both */
static void test_row3(void)
{
    u32 it, bad = 0;
    for (it = 0; it < 500; it++) {
        struct gl_pixelstore ps;
        GLenum f = cfmts[rnd() % 10], t = types[rnd() % 7];
        u32 w = 1 + rnd() % 20, h = 1 + rnd() % 5, im = rnd() % 4, row = rnd() % h, rows;
        size_t base;
        random_store(&ps, w);
        ps.skip_images = rnd() % 2 ? 0 : (GLint)(rnd() % 3);
        ps.image_height = rnd() % 2 ? 0 : (GLint)(h + rnd() % 3);
        rows = ps.image_height > 0 ? (u32)ps.image_height : h;
        base = ((size_t)ps.skip_images + im) * rows * (r_offset(&ps, w, f, t, 0, 1) - r_offset(&ps, w, f, t, 0, 0));
        if (gl_px_row3(&ps, w, h, f, t, img, im, row, NULL) != img + base + r_offset(&ps, w, f, t, 0, row)) bad++;
        if (gl_px_row(&ps, w, h, f, t, img, row, NULL) != img + r_offset(&ps, w, f, t, 0, row)) bad++;
    }
    CHECKF(bad == 0, "%u rows of three-dimensional images misplaced", bad);
}

/* the entries with GL 1.2's pixels: the four pixel store names (table
 * 3.1, 4.3.2; also GL_EXT_texture3D's, its row pending or reported) and
 * the pairing error of every image command while 1.2 is in force,
 * GL_INVALID_ENUM for all of it before */
static void test_packed_entries(void)
{
    static const GLenum names[4] = { GL_PACK_SKIP_IMAGES, GL_PACK_IMAGE_HEIGHT, GL_UNPACK_SKIP_IMAGES,
                                     GL_UNPACK_IMAGE_HEIGHT };
    static u8 buf[256];
    static const GLuint tex77 = 77;
    int core = gl_caps_core(12), st = gl_has_tex3d();
    GLenum bad_err = core ? GL_INVALID_OPERATION : GL_INVALID_ENUM, ok_err = core ? GL_NO_ERROR : GL_INVALID_ENUM;
    GLenum st_err = st ? GL_NO_ERROR : GL_INVALID_ENUM;
    GLint v;
    GLfloat f;
    u32 k;
    for (k = 0; k < 4; k++) {
        v = -5;
        G(GetIntegerv)(names[k], &v);
        CHECK(st ? v == 0 && G(GetError)() == GL_NO_ERROR : v == -5 && G(GetError)() == GL_INVALID_ENUM);
        G(PixelStorei)(names[k], 3 + (GLint)k);
        CHECK(G(GetError)() == st_err);
        G(PixelStoref)(names[k], 7.0f);
        CHECK(G(GetError)() == st_err);
        G(PixelStorei)(names[k], -1);
        CHECK(G(GetError)() == (st ? GL_INVALID_VALUE : GL_INVALID_ENUM));
        if (st) {
            G(GetFloatv)(names[k], &f);
            CHECK(f == 7.0f);
        }
    }
    if (st) {
        CHECK(C->pack.skip_images == 7 && C->pack.image_height == 7 && C->unpack.skip_images == 7 &&
              C->unpack.image_height == 7);
        G(PushClientAttrib)(GL_CLIENT_PIXEL_STORE_BIT);
        G(PixelStorei)(GL_UNPACK_SKIP_IMAGES, 1);
        G(PixelStorei)(GL_PACK_IMAGE_HEIGHT, 2);
        G(PopClientAttrib)();
        CHECK(C->unpack.skip_images == 7 && C->pack.image_height == 7 && G(GetError)() == GL_NO_ERROR);
        for (k = 0; k < 4; k++) G(PixelStorei)(names[k], 0);
    }
    /* the image commands: a pair of table 3.8, then mismatches */
    G(BindTexture)(GL_TEXTURE_2D, 77);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_BGRA, GL_UNSIGNED_SHORT_4_4_4_4_REV, buf);
    CHECK(G(GetError)() == ok_err);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_SHORT_5_6_5, buf);
    CHECK(G(GetError)() == bad_err);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE_3_3_2, buf);
    CHECK(G(GetError)() == bad_err);
    G(TexImage1D)(GL_TEXTURE_1D, 0, GL_RGB, 2, 0, GL_BGR, GL_UNSIGNED_SHORT_5_6_5, buf);
    CHECK(G(GetError)() == bad_err);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGB, 2, 2, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5_REV, buf);
    CHECK(G(GetError)() == ok_err);
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_LUMINANCE, GL_UNSIGNED_INT_8_8_8_8, buf);
    CHECK(G(GetError)() == bad_err);
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_INT_10_10_10_2, buf);
    CHECK(G(GetError)() == ok_err);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, 0x1234, GL_UNSIGNED_SHORT_5_6_5, buf);   /* no format first */
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    memset(buf, 0xcd, sizeof buf);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_RGB, GL_UNSIGNED_SHORT_1_5_5_5_REV, buf);
    CHECK(G(GetError)() == bad_err && buf[0] == 0xcd);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_BGRA, GL_UNSIGNED_SHORT_1_5_5_5_REV, buf);
    CHECK(G(GetError)() == ok_err);
    G(RasterPos2i)(0, 0);
    G(DrawPixels)(1, 1, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT_10_10_10_2, buf);
    CHECK(G(GetError)() == bad_err);
    G(DrawPixels)(1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE_3_3_2, buf);
    CHECK(G(GetError)() == bad_err);
    G(DrawPixels)(1, 1, GL_RGB, GL_UNSIGNED_INT_8_8_8_8_REV, buf);
    CHECK(G(GetError)() == bad_err);
    memset(buf, 0xcd, sizeof buf);
    G(ReadPixels)(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE_2_3_3_REV, buf);
    CHECK(G(GetError)() == bad_err && buf[0] == 0xcd);
    G(ReadPixels)(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT_4_4_4_4, buf);
    CHECK(G(GetError)() == bad_err && buf[0] == 0xcd);
    G(ReadPixels)(0, 0, 1, 1, GL_BGRA, GL_UNSIGNED_SHORT_4_4_4_4, buf);
    CHECK(G(GetError)() == ok_err);
    G(DeleteTextures)(1, &tex77);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ over the fake channel */

/* does the last draw have a vertex with an attribute (x, y, ., 1) */
static int draw_has(float x, float y)
{
    u32 v, a;
    for (v = 0; v < F.draw.n; v++)
        for (a = 0; a < 16; a++)
            if (F.draw.attr[v][a][0] == x && F.draw.attr[v][a][1] == y && F.draw.attr[v][a][3] == 1.0f) return 1;
    return 0;
}

static void test_drawing(u32 fsaa)
{
    static GLfloat zin[5 * 3], zout[16 * 12];
    static GLubyte sin[5 * 3], sout[16 * 12], img[6 * 4 * 4], rd[64 * 16];
    static const GLubyte glyph[2] = { 0xf0, 0x81 };
    GLfloat p[4];
    GLboolean valid = 0;
    u32 i, draws, bad;
    int x, y;
    setup_fsaa = fsaa;
    CHECK(setup(16, 12, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    setup_fsaa = 0;
    G(MatrixMode)(GL_PROJECTION);
    G(Ortho)(0.0, 16.0, 0.0, 12.0, -1.0, 1.0);
    G(MatrixMode)(GL_MODELVIEW);
    /* the raster position */
    G(RasterPos3f)(5.0f, 6.0f, -0.5f);
    G(GetFloatv)(GL_CURRENT_RASTER_POSITION, p);
    G(GetBooleanv)(GL_CURRENT_RASTER_POSITION_VALID, &valid);
    CHECK(valid == GL_TRUE && near(p[0], 5.0) && near(p[1], 6.0) && near(p[2], 0.75) && near(p[3], 1.0));
    G(RasterPos2i)(-1, 3);
    G(GetBooleanv)(GL_CURRENT_RASTER_POSITION_VALID, &valid);
    CHECK(valid == GL_FALSE);
    draws = F.draw.draws;
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
    G(Bitmap)(8, 2, 0, 0, 3, 0, glyph);                 /* invalid: nothing, no move */
    CHECK(F.draw.draws == draws && G(GetError)() == GL_NO_ERROR);
    /* a bitmap: a quad a run of bits, at the window positions */
    G(RasterPos2i)(5, 6);
    G(Bitmap)(8, 2, 1.0f, 0.0f, 3.0f, -2.0f, glyph);    /* row 0: bits 0..3; row 1: bits 0 and 7; origin x 1 */
    gl_idle();
    CHECK(F.draw.draws == draws + 1 && F.draw.prim == GL_QUADS && F.draw.n == 12);
    CHECK(draw_has(4, 6) && draw_has(8, 7) && draw_has(4, 7) && draw_has(5, 8) && draw_has(11, 7) && draw_has(12, 8));
    G(GetFloatv)(GL_CURRENT_RASTER_POSITION, p);
    CHECK(near(p[0], 8.0) && near(p[1], 4.0));
    CHECK(C->st.vp_w == 16 && C->st.depth_far == 1.0f && gl_on(C, GLC_LIGHTING) == 0);      /* the state is back */
    /* a colour image: its texels in the scratch texture, one quad */
    for (i = 0; i < sizeof img; i++) img[i] = (GLubyte)(i * 7 + 1);
    G(RasterPos2i)(2, 3);
    G(PixelZoom)(2.0f, -1.0f);
    G(DrawPixels)(6, 4, GL_RGBA, GL_UNSIGNED_BYTE, img);
    G(PixelZoom)(1.0f, 1.0f);
    gl_idle();
    CHECK(F.draw.draws == draws + 2 && F.draw.n == 4 && draw_has(2, 3) && draw_has(14, -1));
    CHECK(C->px_tex && C->px_tex->w0 == 64 && C->bound[0] != C->px_tex);
    if (C->px_tex) {
        const struct g3d_tex_fmt *f = gl_tex_fmt(GL_TH_RGBA8);
        struct g3d_tex_level lv;
        const u8 *base = (const u8 *)fake_cpu(&F, C->px_tex->bo.gpu);
        bad = 0;
        g3d_tex_level(f, 64, 64, 0, &lv);
        for (y = 0; y < 4; y++)
            for (x = 0; x < 6; x++)
                if (memcmp(base + fake_surf_off(lv.pitch, 4, lv.tile_mode, (u32)x, (u32)y), img + (y * 6 + x) * 4, 4)) bad++;
        CHECKF(bad == 0, "%u texels of the scratch texture wrong", bad);
    }
    if (gl_caps_core(12) && C->px_tex) {    /* a packed image (3.6.4): the fields as bytes, B first under GL_BGRA */
        static const GLushort px4[3] = { 0x1234, 0xf0a5, 0x0f00 };
        const struct g3d_tex_fmt *f = gl_tex_fmt(GL_TH_RGBA8);
        struct g3d_tex_level lv;
        const u8 *base = (const u8 *)fake_cpu(&F, C->px_tex->bo.gpu);
        G(RasterPos2i)(2, 3);
        G(DrawPixels)(3, 1, GL_BGRA, GL_UNSIGNED_SHORT_4_4_4_4, px4);
        gl_idle();
        g3d_tex_level(f, C->px_tex->w0, C->px_tex->h0, 0, &lv);
        bad = 0;
        for (x = 0; x < 3; x++) {
            const u8 *t = base + fake_surf_off(lv.pitch, 4, lv.tile_mode, (u32)x, 0);
            u32 v = px4[x], k;
            /* fields B, G, R, A from the top: R is the third, (v >> 4) & 15 */
            u8 w4[4];
            w4[0] = (u8)(((v >> 4) & 15u) * 17u);
            w4[1] = (u8)(((v >> 8) & 15u) * 17u);
            w4[2] = (u8)(((v >> 12) & 15u) * 17u);
            w4[3] = (u8)((v & 15u) * 17u);
            for (k = 0; k < 4; k++)
                if (t[k] != w4[k]) bad++;
        }
        CHECKF(bad == 0 && G(GetError)() == GL_NO_ERROR, "%u components of a packed image in the scratch texture wrong", bad);
    }
    /* depth and stencil rectangles (D2): through M2MF both ways, every sample */
    G(ClearDepth)(0.5);
    G(ClearStencil)(0x33);
    G(Clear)(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    for (i = 0; i < 15; i++) {
        zin[i] = (GLfloat)i / 16.0f;
        sin[i] = (GLubyte)(i * 17 + 5);
    }
    G(RasterPos2i)(3, 2);
    G(DrawPixels)(5, 3, GL_DEPTH_COMPONENT, GL_FLOAT, zin);     /* no depth test: nothing */
    G(Enable)(GL_DEPTH_TEST);
    G(DepthFunc)(GL_LESS);
    G(RasterPos2i)(9, 8);
    G(DrawPixels)(5, 3, GL_DEPTH_COMPONENT, GL_FLOAT, zin);     /* only the depths below 0.5 */
    G(Disable)(GL_DEPTH_TEST);
    G(StencilMask)(0xf0);
    G(RasterPos2i)(1, 7);
    G(DrawPixels)(5, 3, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sin);
    G(StencilMask)(~0u);
    G(PixelStorei)(GL_PACK_ALIGNMENT, 1);
    G(ReadPixels)(0, 0, 16, 12, GL_DEPTH_COMPONENT, GL_FLOAT, zout);
    G(ReadPixels)(0, 0, 16, 12, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sout);
    bad = 0;
    for (y = 0; y < 12; y++)
        for (x = 0; x < 16; x++) {
            float wz = 0.5f;
            u8 ws = 0x33;
            if (x >= 9 && x < 14 && y >= 8 && y < 11 && zin[(y - 8) * 5 + x - 9] < 0.5f) wz = zin[(y - 8) * 5 + x - 9];
            if (x >= 1 && x < 6 && y >= 7 && y < 10) ws = (u8)((sin[(y - 7) * 5 + x - 1] & 0xf0) | 0x03);
            if (zout[y * 16 + x] != wz || sout[y * 16 + x] != ws) bad++;
        }
    CHECKF(bad == 0 && G(GetError)() == GL_NO_ERROR, "fsaa %u: %u depths or stencil indices wrong", fsaa, bad);
    /* glCopyPixels of both, zoomed */
    G(Enable)(GL_DEPTH_TEST);
    G(DepthFunc)(GL_ALWAYS);
    G(PixelZoom)(2.0f, 1.0f);
    G(RasterPos2i)(0, 0);
    G(CopyPixels)(11, 8, 2, 2, GL_DEPTH);
    G(CopyPixels)(1, 7, 2, 2, GL_STENCIL);
    G(PixelZoom)(1.0f, 1.0f);
    G(Disable)(GL_DEPTH_TEST);
    G(ReadPixels)(0, 0, 4, 2, GL_DEPTH_COMPONENT, GL_FLOAT, zout + 100);
    G(ReadPixels)(0, 0, 4, 2, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sout + 100);
    bad = 0;
    for (y = 0; y < 2; y++)
        for (x = 0; x < 4; x++)
            if (zout[100 + y * 4 + x] != zout[(8 + y) * 16 + 11 + x / 2] || sout[100 + y * 4 + x] != sout[(7 + y) * 16 + 1 + x / 2])
                bad++;
    CHECKF(bad == 0 && G(GetError)() == GL_NO_ERROR, "fsaa %u: %u copied depths or indices wrong", fsaa, bad);
    /* glReadPixels under the pack state: the groups where table 4.5 puts them */
    G(ClearColor)(0.0f, 1.0f, 0.0f, 1.0f);
    G(Clear)(GL_COLOR_BUFFER_BIT);
    G(PixelStorei)(GL_PACK_ROW_LENGTH, 9);
    G(PixelStorei)(GL_PACK_SKIP_ROWS, 1);
    G(PixelStorei)(GL_PACK_SKIP_PIXELS, 2);
    G(PixelStorei)(GL_PACK_ALIGNMENT, 4);
    memset(rd, 0xcd, sizeof rd);
    G(ReadPixels)(-1, 2, 5, 3, GL_RGB, GL_UNSIGNED_BYTE, rd);  /* the first column outside: not written */
    bad = 0;
    for (i = 0; i < sizeof rd; i++) {
        u32 row = i / 28, col = i % 28;                 /* 9 groups of 3 bytes, padded to 28 */
        int in = row >= 1 && row < 4 && col >= 3 * 3 && col < 7 * 3;
        u8 want = in ? ((col % 3) == 1 ? 255 : 0) : 0xcd;
        if (rd[i] != want) bad++;
    }
    CHECKF(bad == 0 && G(GetError)() == GL_NO_ERROR, "%u bytes of a read under the pack state wrong", bad);
    if (gl_caps_core(12)) {             /* GL 1.2's packed types out of the drawable (4.3.2, table 4.7) */
        GLushort s565[4];
        G(PixelStorei)(GL_PACK_ROW_LENGTH, 0);
        G(PixelStorei)(GL_PACK_SKIP_ROWS, 0);
        G(PixelStorei)(GL_PACK_SKIP_PIXELS, 0);
        G(PixelStorei)(GL_PACK_SWAP_BYTES, 1);
        memset(rd, 0xcd, sizeof rd);
        G(ReadPixels)(3, 3, 3, 1, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, s565);
        G(ReadPixels)(3, 3, 2, 1, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8, rd);
        G(PixelStorei)(GL_PACK_SWAP_BYTES, 0);
        CHECK(s565[0] == 0xe007 && s565[2] == 0xe007 && rd[0] == 0 && rd[1] == 0xff && rd[2] == 0 && rd[3] == 0xff &&
              rd[7] == 0xff && rd[8] == 0xcd && G(GetError)() == GL_NO_ERROR);
    }
    /* stencil indices as a bitmap */
    memset(rd, 0xff, 8);
    G(PixelStorei)(GL_PACK_ROW_LENGTH, 0);
    G(PixelStorei)(GL_PACK_SKIP_ROWS, 0);
    G(PixelStorei)(GL_PACK_SKIP_PIXELS, 0);
    G(PixelStorei)(GL_PACK_ALIGNMENT, 1);
    G(ReadPixels)(0, 7, 8, 1, GL_STENCIL_INDEX, GL_BITMAP, rd);
    {
        u8 want = 0;
        for (x = 0; x < 8; x++) want |= (u8)((sout[7 * 16 + x] & 1) << (7 - x));
        CHECK(rd[0] == want && rd[1] == 0xff && G(GetError)() == GL_NO_ERROR);
    }
    G(ReadPixels)(0, 0, 1, 1, GL_RGBA, GL_BITMAP, rd);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(DrawPixels)(1, 1, GL_COLOR_INDEX, GL_DOUBLE, rd);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(CopyPixels)(0, 0, 1, 1, GL_RGBA);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(Bitmap)(-1, 1, 0, 0, 0, 0, glyph);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    CHECK(F.bad_blits == 0);
    teardown();
    CHECK(fake_live_bos() == 0);
}

int main(void)
{
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    test_entries();
    test_float_params();
    test_color();
    test_index();
    reset_xfer();
    test_packed();
    test_row3();
    test_packed_entries();
    teardown();
    test_drawing(0);
    test_drawing(4);
    setup_fail_flags = GL_BO_SYSMEM;    /* no read-back buffer: the depth and stencil merges through BAR1 */
    test_drawing(0);
    test_drawing(4);
    setup_fail_flags = 0;
    return done("test_gl_pixel");
}
