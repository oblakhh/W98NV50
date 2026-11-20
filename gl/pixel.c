/* SPDX-License-Identifier: MIT */
/*
 * pixel.c - the pixel core (GL 1.1 3.6, 4.3.2; docs/plans/gl11-plan.md
 * WP3 milestone 3.1): glPixelStore, glPixelTransfer, glPixelMap and
 * glGetPixelMap, the layout of a pixel rectangle in client memory, the
 * unpack and pack of its rows with the transfer operations, glGet's pixel
 * transfer, map size and zoom values.
 *
 * The layout (3.6.3 "Unpacking", table 3.1; 4.3.2 "Placement in client
 * memory", table 4.5): rows of `row length` (or the width) groups, each
 * row a multiple of the alignment when its elements are smaller than it,
 * the first group after `skip rows` rows and `skip pixels` groups; a
 * GL_BITMAP row is `alignment * ceil(length / (8 alignment))` bytes, its
 * first bit `skip pixels` bits in, the bits of a byte from the highest or,
 * under LSB_FIRST, from the lowest. SWAP_BYTES reverses the bytes of
 * every element of 2 or 4 bytes. gl_px_stride and gl_px_row give the
 * layout; the row functions take a row's first element (and bit).
 *
 * The rows. Colour: a row of client groups to RGBA floats or bytes
 * (gl_px_unpack_rgba, _rgba8) and back (gl_px_pack_rgba, _rgba8), with the
 * conversions of tables 3.4 and 4.7 (unsigned c / (2^b - 1), signed
 * (2c + 1) / (2^b - 1); back (2^b - 1) c and ((2^b - 1) c - 1) / 2),
 * luminance into R, G, B and out as R + G + B, components a format lacks
 * 0 and alpha 1. Indices (GL_COLOR_INDEX, GL_STENCIL_INDEX; also as
 * GL_BITMAP) as unsigned integers (gl_px_unpack_index, _pack_index),
 * depths as floats in [0, 1] (gl_px_unpack_depth, _pack_depth). The byte
 * forms copy when there is nothing to convert: the games' texture data.
 *
 * The transfer operations (3.6.3 "Transfer of Pixel Rectangles", 4.3.2),
 * applied when a row function is asked for them (GL_PX_XFER: every
 * command that takes or gives pixels but glGetTexImage, glPolygonStipple,
 * glBitmap and the copies display lists keep):
 *   - RGBA: scale and bias, then with GL_MAP_COLOR each component c
 *     looked up in its x_TO_x map at round(clamp(c) (size - 1)); the final
 *     clamp to [0, 1] is the conversion's;
 *   - colour indices: the shift (left for a positive GL_INDEX_SHIFT) and
 *     the offset; an index that becomes a colour (gl_px_unpack_rgba of
 *     GL_COLOR_INDEX: every pixel format is RGBA) is looked up in the
 *     I_TO_R, _G, _B, _A maps at index & (size - 1), with or without
 *     GL_MAP_COLOR, and takes no scale, bias or RGBA map (figure 3.7);
 *     one that stays an index goes through I_TO_I under GL_MAP_COLOR;
 *   - stencil indices: shift and offset, S_TO_S under GL_MAP_STENCIL;
 *   - depths: GL_DEPTH_SCALE and GL_DEPTH_BIAS, clamped to [0, 1].
 *
 * The maps (glPixelMap): sizes 1 .. GL_PIXEL_MAP_MAX, the four I_TO_x,
 * I_TO_I and S_TO_S powers of two; colour maps hold floats clamped to
 * [0, 1] (the integer forms as table 2.6 converts them), index maps
 * integers.
 */
#include "gl_int.h"

/* ------------------------------------------------------------ formats, layout */

u32 gl_px_esize(GLenum type)
{
    switch (type) {
    case GL_UNSIGNED_BYTE: case GL_BYTE: return 1;
    case GL_UNSIGNED_SHORT: case GL_SHORT: return 2;
    case GL_UNSIGNED_INT: case GL_INT: case GL_FLOAT: return 4;
    }
    return 0;
}

u32 gl_px_ncomp(GLenum format)
{
    switch (format) {
    case GL_COLOR_INDEX: case GL_STENCIL_INDEX: case GL_DEPTH_COMPONENT:
    case GL_RED: case GL_GREEN: case GL_BLUE: case GL_ALPHA: case GL_LUMINANCE: return 1;
    case GL_LUMINANCE_ALPHA: return 2;
    case GL_RGB: case GL_BGR_EXT: return 3;
    case GL_RGBA: case GL_BGRA_EXT: return 4;
    }
    return 0;
}

void gl_px_store_default(struct gl_pixelstore *ps)
{
    memset(ps, 0, sizeof *ps);
    ps->alignment = 4;
}

u32 gl_px_stride(const struct gl_pixelstore *ps, u32 w, GLenum format, GLenum type)
{
    u32 l = ps->row_length > 0 ? (u32)ps->row_length : w, a = (u32)ps->alignment, s = gl_px_esize(type), row;
    if (type == GL_BITMAP) return a * ((l + 8u * a - 1u) / (8u * a));
    row = l * gl_px_ncomp(format) * s;
    return s >= a ? row : (row + a - 1u) / a * a;
}

const u8 *gl_px_row(const struct gl_pixelstore *ps, u32 w, u32 h, GLenum format, GLenum type, const GLvoid *pixels,
                    u32 row, u32 *bit)
{
    const u8 *p = (const u8 *)pixels + ((size_t)(u32)ps->skip_rows + row) * gl_px_stride(ps, w, format, type);
    (void)h;
    if (type == GL_BITMAP) {
        if (bit) *bit = (u32)ps->skip_pixels & 7u;
        return p + ((u32)ps->skip_pixels >> 3);
    }
    if (bit) *bit = 0;
    return p + (size_t)(u32)ps->skip_pixels * gl_px_ncomp(format) * gl_px_esize(type);
}

u32 gl_px_image_bytes(u32 w, u32 h, GLenum format, GLenum type)
{
    struct gl_pixelstore d;
    gl_px_store_default(&d);
    return h * gl_px_stride(&d, w, format, type);
}

/* bit i of a bitmap row (3.6.3: the highest bit of a byte first, the
 * lowest under LSB_FIRST) */
static __inline u32 bit_get(const u8 *row, u32 i, int lsb)
{
    return (row[i >> 3] >> (lsb ? (i & 7u) : 7u - (i & 7u))) & 1u;
}

static __inline void bit_put(u8 *row, u32 i, int lsb, u32 v)
{
    u8 m = (u8)(1u << (lsb ? (i & 7u) : 7u - (i & 7u)));
    if (v) row[i >> 3] |= m;
    else row[i >> 3] &= (u8)~m;
}

void gl_px_copy_image(const struct gl_pixelstore *ps, u32 w, u32 h, GLenum format, GLenum type, const GLvoid *src,
                      u8 *dst)
{
    struct gl_pixelstore d;
    u32 s = gl_px_esize(type), n = w * gl_px_ncomp(format), stride, r, i, k, bit;
    gl_px_store_default(&d);
    stride = gl_px_stride(&d, w, format, type);
    for (r = 0; r < h; r++, dst += stride) {
        const u8 *p = gl_px_row(ps, w, h, format, type, src, r, &bit);
        if (type == GL_BITMAP) {
            memset(dst, 0, stride);
            for (i = 0; i < w; i++)
                if (bit_get(p, bit + i, ps->lsb_first)) dst[i >> 3] |= (u8)(0x80u >> (i & 7u));
            continue;
        }
        if (ps->swap_bytes && s > 1) {
            for (i = 0; i < n; i++)
                for (k = 0; k < s; k++) dst[i * s + k] = p[i * s + s - 1 - k];
        } else {
            memcpy(dst, p, n * s);
        }
        if (n * s < stride) memset(dst + n * s, 0, stride - n * s);
    }
}

/* ------------------------------------------------------------ elements */

/* an element of s bytes as an unsigned number (the host is little-endian) */
static __inline u32 rd(const u8 *p, u32 s, int swap)
{
    if (s == 1) return p[0];
    if (s == 2) return swap ? (u32)p[0] << 8 | p[1] : (u32)p[1] << 8 | p[0];
    return swap ? (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]
                : (u32)p[3] << 24 | (u32)p[2] << 16 | (u32)p[1] << 8 | p[0];
}

static __inline void wr(u8 *p, u32 s, int swap, u32 v)
{
    if (s == 1) {
        p[0] = (u8)v;
    } else if (s == 2) {
        p[swap ? 1 : 0] = (u8)v;
        p[swap ? 0 : 1] = (u8)(v >> 8);
    } else {
        u32 k;
        for (k = 0; k < 4; k++) p[swap ? 3 - k : k] = (u8)(v >> (8 * k));
    }
}

static __inline GLfloat f_of(u32 v) { union { u32 u; GLfloat f; } x; x.u = v; return x.f; }

/* a colour or depth component (table 3.4) */
static __inline GLfloat comp_in(GLenum type, const u8 *p, int swap)
{
    switch (type) {
    case GL_UNSIGNED_BYTE: return GL_NUB(p[0]);
    case GL_BYTE: return GL_NB((GLbyte)p[0]);
    case GL_UNSIGNED_SHORT: return GL_NUS(rd(p, 2, swap));
    case GL_SHORT: return GL_NS((GLshort)rd(p, 2, swap));
    case GL_UNSIGNED_INT: return GL_NUI(rd(p, 4, swap));
    case GL_INT: return GL_NI((GLint)rd(p, 4, swap));
    }
    return f_of(rd(p, 4, swap));
}

/* an index (3.6.3: integers as they are, a float's integer part) */
static __inline u32 index_in(GLenum type, const u8 *p, int swap)
{
    GLfloat f;
    switch (type) {
    case GL_UNSIGNED_BYTE: return p[0];
    case GL_BYTE: return (u32)(s32)(GLbyte)p[0];
    case GL_UNSIGNED_SHORT: return rd(p, 2, swap);
    case GL_SHORT: return (u32)(s32)(GLshort)rd(p, 2, swap);
    case GL_UNSIGNED_INT: case GL_INT: return rd(p, 4, swap);
    }
    f = f_of(rd(p, 4, swap));
    if (!(f > -2147483648.0f)) return 0x80000000u;      /* also a NaN */
    if (f >= 2147483648.0f) return f >= 4294967296.0f ? 0xffffffffu : (u32)(s32)(f - 2147483648.0f) + 0x80000000u;
    return (u32)(s32)f;
}

/* a non-negative double below 2^32 to the u32 below it (no unsigned
 * conversion: gl/ has no C runtime for one) */
static u32 trunc_u32(double v)
{
    if (v >= 4294967295.0) return 0xffffffffu;
    if (v >= 2147483648.0) return (u32)(s32)(v - 2147483648.0) + 0x80000000u;
    return (u32)(s32)v;
}

/* a colour or depth component out (4.3.2 "Final Conversion", table 4.7):
 * clamped to [0, 1] (a NaN gives 0), then c (2^b - 1) for the unsigned
 * types and ((2^b - 1) c - 1) / 2 for the signed ones, to the nearest */
static __inline void comp_out(u8 *p, GLenum type, int swap, GLfloat v)
{
    double c = v > 0.0f ? (v < 1.0f ? (double)v : 1.0) : 0.0;
    switch (type) {
    case GL_UNSIGNED_BYTE: p[0] = (u8)trunc_u32(c * 255.0 + 0.5); return;
    case GL_BYTE: p[0] = (u8)trunc_u32(c * 127.5); return;              /* (255 c - 1) / 2 + 1/2 */
    case GL_UNSIGNED_SHORT: wr(p, 2, swap, trunc_u32(c * 65535.0 + 0.5)); return;
    case GL_SHORT: wr(p, 2, swap, trunc_u32(c * 32767.5)); return;
    case GL_UNSIGNED_INT: wr(p, 4, swap, trunc_u32(c * 4294967295.0 + 0.5)); return;
    case GL_INT: wr(p, 4, swap, trunc_u32(c * 2147483647.5)); return;
    }
    wr(p, 4, swap, gl_fui((GLfloat)c));
}

/* an index out (4.3.2, table 4.6): masked to the type's bits, or a float */
static __inline void index_out(u8 *p, GLenum type, int swap, u32 v)
{
    switch (type) {
    case GL_UNSIGNED_BYTE: p[0] = (u8)v; return;
    case GL_BYTE: p[0] = (u8)(v & 0x7fu); return;
    case GL_UNSIGNED_SHORT: wr(p, 2, swap, v & 0xffffu); return;
    case GL_SHORT: wr(p, 2, swap, v & 0x7fffu); return;
    case GL_UNSIGNED_INT: wr(p, 4, swap, v); return;
    case GL_INT: wr(p, 4, swap, v & 0x7fffffffu); return;
    }
    wr(p, 4, swap, gl_fui(v >= 0x80000000u ? (GLfloat)(s32)(v - 0x80000000u) + 2147483648.0f : (GLfloat)(s32)v));
}

/* ------------------------------------------------------------ transfer */

#define MAP(k) ((k) - GL_PIXEL_MAP_I_TO_I)

int gl_px_color_identity(const struct gl_context *c)
{
    const struct gl_pixelxfer *x = &c->st.xfer;
    u32 k;
    if (x->map_color) return 0;
    for (k = 0; k < 4; k++)
        if (x->scale[k] != 1.0f || x->bias[k] != 0.0f) return 0;
    return 1;
}

/* an index map's entry at index i (the size is a power of two) */
static __inline u32 map_index(const struct gl_context *c, u32 k, u32 i)
{
    GLfloat v = c->pmap.v[k][i & ((u32)c->pmap.size[k] - 1u)];
    return v > 0.0f ? trunc_u32((double)v + 0.5) : 0u;
}

/* scale, bias and the RGBA maps over w RGBA groups */
static void xfer_rgba(const struct gl_context *c, GLfloat *v, u32 w)
{
    const struct gl_pixelxfer *x = &c->st.xfer;
    u32 i, k;
    for (k = 0; k < 4; k++) {
        if (x->scale[k] == 1.0f && x->bias[k] == 0.0f) continue;
        for (i = 0; i < w; i++) v[i * 4 + k] = v[i * 4 + k] * x->scale[k] + x->bias[k];
    }
    if (!x->map_color) return;
    for (k = 0; k < 4; k++) {
        u32 m = MAP(GL_PIXEL_MAP_R_TO_R) + k;
        GLfloat top = (GLfloat)(c->pmap.size[m] - 1);
        for (i = 0; i < w; i++) v[i * 4 + k] = c->pmap.v[m][(u32)(s32)(gl_clampf(v[i * 4 + k]) * top + 0.5f)];
    }
}

static void xfer_index(const struct gl_context *c, GLuint *v, u32 w, u32 flags)
{
    const struct gl_pixelxfer *x = &c->st.xfer;
    u32 i;
    if (x->index_shift > 0) {
        for (i = 0; i < w; i++) v[i] = x->index_shift < 32 ? v[i] << x->index_shift : 0u;
    } else if (x->index_shift < 0) {
        for (i = 0; i < w; i++) v[i] = x->index_shift > -32 ? v[i] >> -x->index_shift : 0u;
    }
    if (x->index_offset)
        for (i = 0; i < w; i++) v[i] += (u32)x->index_offset;
    if (flags & GL_PX_STENCIL) {
        if (x->map_stencil)
            for (i = 0; i < w; i++) v[i] = map_index(c, MAP(GL_PIXEL_MAP_S_TO_S), v[i]);
    } else if (x->map_color && !(flags & GL_PX_TO_RGBA)) {
        for (i = 0; i < w; i++) v[i] = map_index(c, MAP(GL_PIXEL_MAP_I_TO_I), v[i]);
    }
}

/* ------------------------------------------------------------ unpack */

#define CHUNK 64u                       /* groups a conversion step keeps on the stack */

void gl_px_unpack_index(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum type, const u8 *src, u32 bit,
                        u32 w, GLuint *out, u32 flags)
{
    u32 i, s = gl_px_esize(type);
    if (type == GL_BITMAP) {
        for (i = 0; i < w; i++) out[i] = bit_get(src, bit + i, ps->lsb_first);
    } else {
        for (i = 0; i < w; i++) out[i] = index_in(type, src + i * s, ps->swap_bytes);
    }
    if (flags & GL_PX_XFER) xfer_index(c, out, w, flags);
}

void gl_px_unpack_depth(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum type, const u8 *src, u32 w,
                        GLfloat *out, u32 flags)
{
    u32 i, s = gl_px_esize(type);
    for (i = 0; i < w; i++) {
        GLfloat z = comp_in(type, src + i * s, ps->swap_bytes);
        if (flags & GL_PX_XFER) z = z * c->st.xfer.depth_scale + c->st.xfer.depth_bias;
        out[i] = z > 0.0f ? (z < 1.0f ? z : 1.0f) : 0.0f;     /* a NaN: 0 */
    }
}

void gl_px_unpack_rgba(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum format, GLenum type,
                       const u8 *src, u32 bit, u32 w, GLfloat *out, u32 flags)
{
    u32 i, k, s = gl_px_esize(type);
    int sw = ps->swap_bytes;
    if (format == GL_COLOR_INDEX) {     /* 3.6.3: through the I_TO_x maps, no scale, bias or RGBA map */
        GLuint idx[CHUNK];
        u32 done, n;
        for (done = 0; done < w; done += n) {
            n = w - done < CHUNK ? w - done : CHUNK;
            gl_px_unpack_index(c, ps, type, type == GL_BITMAP ? src : src + done * s, bit + (type == GL_BITMAP ? done : 0),
                               n, idx, (flags & GL_PX_XFER) | GL_PX_TO_RGBA);
            for (i = 0; i < n; i++)
                for (k = 0; k < 4; k++) {
                    u32 m = MAP(GL_PIXEL_MAP_I_TO_R) + k;
                    out[(done + i) * 4 + k] = c->pmap.v[m][idx[i] & ((u32)c->pmap.size[m] - 1u)];
                }
        }
        return;
    }
    for (i = 0; i < w; i++, src += s * gl_px_ncomp(format)) {
        GLfloat *o = out + i * 4;
        o[0] = o[1] = o[2] = 0.0f;
        o[3] = 1.0f;
        switch (format) {
        case GL_RED: o[0] = comp_in(type, src, sw); break;
        case GL_GREEN: o[1] = comp_in(type, src, sw); break;
        case GL_BLUE: o[2] = comp_in(type, src, sw); break;
        case GL_ALPHA: o[3] = comp_in(type, src, sw); break;
        case GL_LUMINANCE: o[0] = o[1] = o[2] = comp_in(type, src, sw); break;
        case GL_LUMINANCE_ALPHA: o[0] = o[1] = o[2] = comp_in(type, src, sw); o[3] = comp_in(type, src + s, sw); break;
        case GL_RGB: for (k = 0; k < 3; k++) o[k] = comp_in(type, src + k * s, sw); break;
        case GL_BGR_EXT: for (k = 0; k < 3; k++) o[2 - k] = comp_in(type, src + k * s, sw); break;
        case GL_BGRA_EXT:
            for (k = 0; k < 3; k++) o[2 - k] = comp_in(type, src + k * s, sw);
            o[3] = comp_in(type, src + 3 * s, sw);
            break;
        default: for (k = 0; k < 4; k++) o[k] = comp_in(type, src + k * s, sw); break;
        }
    }
    if (flags & GL_PX_XFER) xfer_rgba(c, out, w);
}

void gl_px_unpack_rgba8(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum format, GLenum type,
                        const u8 *src, u32 bit, u32 w, GLubyte *out, u32 flags)
{
    GLfloat f[CHUNK * 4];
    u32 i, done, n, gs = gl_px_ncomp(format) * gl_px_esize(type);
    if (type == GL_UNSIGNED_BYTE && format != GL_COLOR_INDEX && (!(flags & GL_PX_XFER) || gl_px_color_identity(c))) {
        switch (format) {               /* nothing to convert */
        case GL_RGBA: memcpy(out, src, w * 4); return;
        case GL_RGB:
            for (i = 0; i < w; i++, src += 3, out += 4) { out[0] = src[0]; out[1] = src[1]; out[2] = src[2]; out[3] = 255; }
            return;
        case GL_BGRA_EXT:
            for (i = 0; i < w; i++, src += 4, out += 4) { out[0] = src[2]; out[1] = src[1]; out[2] = src[0]; out[3] = src[3]; }
            return;
        case GL_BGR_EXT:
            for (i = 0; i < w; i++, src += 3, out += 4) { out[0] = src[2]; out[1] = src[1]; out[2] = src[0]; out[3] = 255; }
            return;
        case GL_LUMINANCE:
            for (i = 0; i < w; i++, src++, out += 4) { out[0] = out[1] = out[2] = src[0]; out[3] = 255; }
            return;
        case GL_LUMINANCE_ALPHA:
            for (i = 0; i < w; i++, src += 2, out += 4) { out[0] = out[1] = out[2] = src[0]; out[3] = src[1]; }
            return;
        case GL_ALPHA:
            for (i = 0; i < w; i++, src++, out += 4) { out[0] = out[1] = out[2] = 0; out[3] = src[0]; }
            return;
        }
    }
    for (done = 0; done < w; done += n) {
        n = w - done < CHUNK ? w - done : CHUNK;
        gl_px_unpack_rgba(c, ps, format, type, type == GL_BITMAP ? src : src + done * gs,
                          bit + (type == GL_BITMAP ? done : 0), n, f, flags);
        for (i = 0; i < n * 4; i++) out[done * 4 + i] = gl_ubyte(f[i]);
    }
}

/* ------------------------------------------------------------ pack */

void gl_px_pack_index(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum type, const GLuint *idx, u32 w,
                      u8 *dst, u32 bit, u32 flags)
{
    GLuint v[CHUNK];
    u32 i, done, n, s = gl_px_esize(type);
    for (done = 0; done < w; done += n) {
        n = w - done < CHUNK ? w - done : CHUNK;
        memcpy(v, idx + done, n * sizeof v[0]);
        if (flags & GL_PX_XFER) xfer_index(c, v, n, flags);
        if (type == GL_BITMAP) {
            for (i = 0; i < n; i++) bit_put(dst, bit + done + i, ps->lsb_first, v[i] & 1u);
        } else {
            for (i = 0; i < n; i++) index_out(dst + (done + i) * s, type, ps->swap_bytes, v[i]);
        }
    }
}

void gl_px_pack_depth(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum type, const GLfloat *z, u32 w,
                      u8 *dst, u32 flags)
{
    u32 i, s = gl_px_esize(type);
    for (i = 0; i < w; i++) {
        GLfloat v = z[i];
        if (flags & GL_PX_XFER) v = v * c->st.xfer.depth_scale + c->st.xfer.depth_bias;
        comp_out(dst + i * s, type, ps->swap_bytes, v);
    }
}

void gl_px_pack_rgba(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum format, GLenum type,
                     const GLfloat *rgba, u32 w, u8 *dst, u32 flags)
{
    GLfloat v[CHUNK * 4];
    u32 i, k, done, n, s = gl_px_esize(type);
    int sw = ps->swap_bytes;
    for (done = 0; done < w; done += n) {
        n = w - done < CHUNK ? w - done : CHUNK;
        memcpy(v, rgba + done * 4, n * 4 * sizeof v[0]);
        if (flags & GL_PX_XFER) xfer_rgba(c, v, n);
        for (i = 0; i < n; i++, dst += s * gl_px_ncomp(format)) {
            const GLfloat *p = v + i * 4;
            switch (format) {
            case GL_RED: comp_out(dst, type, sw, p[0]); break;
            case GL_GREEN: comp_out(dst, type, sw, p[1]); break;
            case GL_BLUE: comp_out(dst, type, sw, p[2]); break;
            case GL_ALPHA: comp_out(dst, type, sw, p[3]); break;
            /* 4.3.2 "Conversion to L": R + G + B of the clamped components */
            case GL_LUMINANCE: comp_out(dst, type, sw, gl_clampf(p[0]) + gl_clampf(p[1]) + gl_clampf(p[2])); break;
            case GL_LUMINANCE_ALPHA:
                comp_out(dst, type, sw, gl_clampf(p[0]) + gl_clampf(p[1]) + gl_clampf(p[2]));
                comp_out(dst + s, type, sw, p[3]);
                break;
            case GL_RGB: for (k = 0; k < 3; k++) comp_out(dst + k * s, type, sw, p[k]); break;
            case GL_BGR_EXT: for (k = 0; k < 3; k++) comp_out(dst + k * s, type, sw, p[2 - k]); break;
            case GL_BGRA_EXT:
                for (k = 0; k < 3; k++) comp_out(dst + k * s, type, sw, p[2 - k]);
                comp_out(dst + 3 * s, type, sw, p[3]);
                break;
            default: for (k = 0; k < 4; k++) comp_out(dst + k * s, type, sw, p[k]); break;
            }
        }
    }
}

void gl_px_pack_rgba8(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum format, GLenum type,
                      const GLubyte *rgba, u32 w, u8 *dst, u32 flags)
{
    GLfloat f[CHUNK * 4];
    u32 i, done, n, gs = gl_px_ncomp(format) * gl_px_esize(type);
    if (type == GL_UNSIGNED_BYTE && (!(flags & GL_PX_XFER) || gl_px_color_identity(c))) {
        switch (format) {               /* nothing to convert */
        case GL_RGBA: memcpy(dst, rgba, w * 4); return;
        case GL_RGB:
            for (i = 0; i < w; i++, rgba += 4, dst += 3) { dst[0] = rgba[0]; dst[1] = rgba[1]; dst[2] = rgba[2]; }
            return;
        case GL_BGRA_EXT:
            for (i = 0; i < w; i++, rgba += 4, dst += 4) { dst[0] = rgba[2]; dst[1] = rgba[1]; dst[2] = rgba[0]; dst[3] = rgba[3]; }
            return;
        case GL_BGR_EXT:
            for (i = 0; i < w; i++, rgba += 4, dst += 3) { dst[0] = rgba[2]; dst[1] = rgba[1]; dst[2] = rgba[0]; }
            return;
        }
    }
    for (done = 0; done < w; done += n) {
        n = w - done < CHUNK ? w - done : CHUNK;
        for (i = 0; i < n * 4; i++) f[i] = GL_NUB(rgba[done * 4 + i]);
        gl_px_pack_rgba(c, ps, format, type, f, n, dst + done * gs, flags);
    }
}

/* ------------------------------------------------------------ glPixelStore */

/* 3.6.1, 4.3.2 (tables 3.1, 4.5) */
void gli_PixelStorei(struct gl_context *c, GLenum pname, GLint param)
{
    struct gl_pixelstore *ps = &c->unpack;
    GL_OUTSIDE(c);
    switch (pname) {
    case GL_PACK_SWAP_BYTES: case GL_PACK_LSB_FIRST: case GL_PACK_ROW_LENGTH: case GL_PACK_SKIP_ROWS:
    case GL_PACK_SKIP_PIXELS: case GL_PACK_ALIGNMENT:
        ps = &c->pack;
        break;
    }
    switch (pname) {
    case GL_PACK_ALIGNMENT: case GL_UNPACK_ALIGNMENT:
        if (param != 1 && param != 2 && param != 4 && param != 8) break;
        ps->alignment = param;
        return;
    case GL_PACK_SWAP_BYTES: case GL_UNPACK_SWAP_BYTES: ps->swap_bytes = param ? GL_TRUE : GL_FALSE; return;
    case GL_PACK_LSB_FIRST: case GL_UNPACK_LSB_FIRST: ps->lsb_first = param ? GL_TRUE : GL_FALSE; return;
    case GL_PACK_ROW_LENGTH: case GL_UNPACK_ROW_LENGTH:
        if (param < 0) break;
        ps->row_length = param;
        return;
    case GL_PACK_SKIP_ROWS: case GL_UNPACK_SKIP_ROWS:
        if (param < 0) break;
        ps->skip_rows = param;
        return;
    case GL_PACK_SKIP_PIXELS: case GL_UNPACK_SKIP_PIXELS:
        if (param < 0) break;
        ps->skip_pixels = param;
        return;
    default:
        gl_error_enum(c, pname, (GLenum)param);
        return;
    }
    gl_error(c, GL_INVALID_VALUE);
}

/* ------------------------------------------------------------ glPixelTransfer */

void gli_PixelTransferf(struct gl_context *c, GLenum pname, GLfloat param)
{
    struct gl_pixelxfer *x = &c->st.xfer;
    GL_OUTSIDE(c);
    switch (pname) {
    case GL_MAP_COLOR: x->map_color = param != 0.0f ? GL_TRUE : GL_FALSE; return;
    case GL_MAP_STENCIL: x->map_stencil = param != 0.0f ? GL_TRUE : GL_FALSE; return;
    /* integers (the i form's value arrives exactly while it fits a float) */
    case GL_INDEX_SHIFT: x->index_shift = (GLint)param; return;
    case GL_INDEX_OFFSET: x->index_offset = (GLint)param; return;
    case GL_RED_SCALE: x->scale[0] = param; return;
    case GL_GREEN_SCALE: x->scale[1] = param; return;
    case GL_BLUE_SCALE: x->scale[2] = param; return;
    case GL_ALPHA_SCALE: x->scale[3] = param; return;
    case GL_RED_BIAS: x->bias[0] = param; return;
    case GL_GREEN_BIAS: x->bias[1] = param; return;
    case GL_BLUE_BIAS: x->bias[2] = param; return;
    case GL_ALPHA_BIAS: x->bias[3] = param; return;
    case GL_DEPTH_SCALE: x->depth_scale = param; return;
    case GL_DEPTH_BIAS: x->depth_bias = param; return;
    }
    gl_error_enum(c, pname, 0);
}

/* ------------------------------------------------------------ glPixelMap */

/* the map's number, its size checked (3.6.3: 1 .. the table's size, the
 * index maps powers of two); -1 with the error set */
static int map_of(struct gl_context *c, GLenum map, GLint size, int set)
{
    if (map < GL_PIXEL_MAP_I_TO_I || map > GL_PIXEL_MAP_A_TO_A) {
        gl_error_enum(c, map, (GLenum)size);
        return -1;
    }
    if (set) {
        if (size < 1 || size > GL_PIXEL_MAP_MAX || (map <= GL_PIXEL_MAP_I_TO_A && (size & (size - 1)))) {
            gl_error(c, GL_INVALID_VALUE);
            return -1;
        }
    }
    return (int)MAP(map);
}

static int map_is_index(int k)
{
    return k == (int)MAP(GL_PIXEL_MAP_I_TO_I) || k == (int)MAP(GL_PIXEL_MAP_S_TO_S);
}

void gli_PixelMapfv(struct gl_context *c, GLenum map, GLint mapsize, const GLfloat *values)
{
    int k, i;
    GL_OUTSIDE(c);
    if ((k = map_of(c, map, mapsize, 1)) < 0) return;
    c->pmap.size[k] = mapsize;
    for (i = 0; i < mapsize; i++) {
        if (map_is_index(k)) c->pmap.v[k][i] = (GLfloat)(GLint)values[i];
        else c->pmap.v[k][i] = gl_clampf(values[i]);
    }
}

void gli_PixelMapuiv(struct gl_context *c, GLenum map, GLint mapsize, const GLuint *values)
{
    int k, i;
    GL_OUTSIDE(c);
    if ((k = map_of(c, map, mapsize, 1)) < 0) return;
    c->pmap.size[k] = mapsize;
    for (i = 0; i < mapsize; i++) {
        if (map_is_index(k)) c->pmap.v[k][i] = (GLfloat)(GLdouble)values[i];
        else c->pmap.v[k][i] = GL_NUI(values[i]);
    }
}

void gli_PixelMapusv(struct gl_context *c, GLenum map, GLint mapsize, const GLushort *values)
{
    int k, i;
    GL_OUTSIDE(c);
    if ((k = map_of(c, map, mapsize, 1)) < 0) return;
    c->pmap.size[k] = mapsize;
    for (i = 0; i < mapsize; i++) c->pmap.v[k][i] = map_is_index(k) ? (GLfloat)values[i] : GL_NUS(values[i]);
}

void gli_GetPixelMapfv(struct gl_context *c, GLenum map, GLfloat *values)
{
    int k;
    GL_OUTSIDE(c);
    if ((k = map_of(c, map, 0, 0)) < 0) return;
    memcpy(values, c->pmap.v[k], (u32)c->pmap.size[k] * sizeof values[0]);
}

/* 6.1.2's conversions: a colour map's entries onto the type's whole range,
 * an index map's as integers */
void gli_GetPixelMapuiv(struct gl_context *c, GLenum map, GLuint *values)
{
    int k, i;
    GL_OUTSIDE(c);
    if ((k = map_of(c, map, 0, 0)) < 0) return;
    for (i = 0; i < c->pmap.size[k]; i++) {
        GLfloat v = c->pmap.v[k][i];
        values[i] = map_is_index(k) ? (v > 0.0f ? trunc_u32((double)v + 0.5) : 0u)
                                    : trunc_u32((double)gl_clampf(v) * 4294967295.0 + 0.5);
    }
}

void gli_GetPixelMapusv(struct gl_context *c, GLenum map, GLushort *values)
{
    int k, i;
    GL_OUTSIDE(c);
    if ((k = map_of(c, map, 0, 0)) < 0) return;
    for (i = 0; i < c->pmap.size[k]; i++) {
        GLfloat v = c->pmap.v[k][i];
        values[i] = (GLushort)(map_is_index(k) ? (v > 0.0f ? trunc_u32((double)v + 0.5) : 0u)
                                               : trunc_u32((double)gl_clampf(v) * 65535.0 + 0.5));
    }
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

int gl_pixel_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    const struct gl_pixelxfer *x = &c->st.xfer;
    switch (pname) {
    case GL_MAP_COLOR: gl_set1(r, GL_K_ENUM, x->map_color); return 1;
    case GL_MAP_STENCIL: gl_set1(r, GL_K_ENUM, x->map_stencil); return 1;
    case GL_INDEX_SHIFT: gl_set1(r, GL_K_INT, x->index_shift); return 1;
    case GL_INDEX_OFFSET: gl_set1(r, GL_K_INT, x->index_offset); return 1;
    case GL_RED_SCALE: gl_set1(r, GL_K_INT, x->scale[0]); return 1;
    case GL_GREEN_SCALE: gl_set1(r, GL_K_INT, x->scale[1]); return 1;
    case GL_BLUE_SCALE: gl_set1(r, GL_K_INT, x->scale[2]); return 1;
    case GL_ALPHA_SCALE: gl_set1(r, GL_K_INT, x->scale[3]); return 1;
    case GL_RED_BIAS: gl_set1(r, GL_K_INT, x->bias[0]); return 1;
    case GL_GREEN_BIAS: gl_set1(r, GL_K_INT, x->bias[1]); return 1;
    case GL_BLUE_BIAS: gl_set1(r, GL_K_INT, x->bias[2]); return 1;
    case GL_ALPHA_BIAS: gl_set1(r, GL_K_INT, x->bias[3]); return 1;
    case GL_DEPTH_SCALE: gl_set1(r, GL_K_INT, x->depth_scale); return 1;
    case GL_DEPTH_BIAS: gl_set1(r, GL_K_INT, x->depth_bias); return 1;
    case GL_ZOOM_X: gl_set1(r, GL_K_INT, c->st.zoom_x); return 1;
    case GL_ZOOM_Y: gl_set1(r, GL_K_INT, c->st.zoom_y); return 1;
    }
    if (pname >= GL_PIXEL_MAP_I_TO_I_SIZE && pname <= GL_PIXEL_MAP_A_TO_A_SIZE) {
        gl_set1(r, GL_K_INT, c->pmap.size[pname - GL_PIXEL_MAP_I_TO_I_SIZE]);
        return 1;
    }
    return 0;
}

/* the scratch texture of glDrawPixels and glCopyPixels goes here once drawpix.c has one */
void gl_pixel_context_fini(struct gl_context *c)
{
}
