/* SPDX-License-Identifier: MIT */
/* test_gl_pixel.c - the pixel core (gl/pixel.c) against a reference written
 * from GL 1.1 3.6 and 4.3.2: the layout of a rectangle in client memory
 * under every pixel store parameter (table 3.1), the element conversions
 * of every format and type (tables 3.4, 4.6, 4.7), the transfer operations
 * (scale, bias, the ten maps, index shift and offset, depth scale and
 * bias) in both directions over random images and states; the entries
 * (glPixelStore, glPixelTransfer, glPixelMap, glGetPixelMap, their errors
 * and glGet values); then, over the fake channel, the raster position,
 * glBitmap's and glDrawPixels' vertices, the depth and stencil rectangles
 * and glReadPixels' pack state. */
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
    test_color();
    test_index();
    reset_xfer();
    teardown();
    test_drawing(0);
    test_drawing(4);
    return done("test_gl_pixel");
}
