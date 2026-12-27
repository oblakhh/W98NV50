/* SPDX-License-Identifier: MIT */
/*
 * zconv24.h - a 24-bit integer Z buffer that serves a 16-bit depth
 * request (docs/history/plans/z24.md): its depth range is scaled by
 * s = 65535 g / (2^24 - 1), so g of its stored integers make one step of
 * a 16-bit buffer. g is a power of two, 1, 4 or 16 (at most 256). With
 * g = 1 the stored value is the 16-bit value itself.
 *
 * Here: the viewport's Z scale and translate and the depth range as the
 * card takes them, a Direct3D depth or clear value to the stored integer
 * and back, the stored integer to the 16-bit value a Z lock returns and
 * back, the 32-bit word with the depth in its high or its low 24 bits,
 * and the twin's row converters (SSE2, as zconv.h's). Header only, free
 * of Windows types: hal32/tests/test_zconv24.c checks them against a
 * model of the card. The HAL's users: hal32/design.md 14, "The 24-bit
 * buffer".
 *
 * Only 16-bit Z buffers become such a buffer, so a Z lock serves only
 * the 16-bit format. The 24 and 32-bit lock formats stay refused, as
 * for every other Z buffer.
 */
#ifndef NV50HAL_ZCONV24_H
#define NV50HAL_ZCONV24_H

#include <emmintrin.h>
#include "nv50core/types.h"

#define Z24_N 16777215.0        /* 2^24 - 1: the stored integer of depth 1.0 */

/* How the card turns window depth into the stored integer: rounding to
 * nearest, or truncation. The card rounds to nearest (docs/hw/3d.md "The
 * scaled 24-bit Z buffer"). For truncation the translate carries half a
 * stored integer, which turns it into rounding to nearest. */
#define Z24_NEAREST 0
#define Z24_TRUNC   1

/* log2 g */
static __inline u32 z24_shift(u32 g)
{
    u32 n = 0;
    while ((1u << n) < g) n++;
    return n;
}

/* The values the viewport and the depth range take for D3D's depth range
 * zmin..zmax (an XYZRHW draw passes 0 and 1): window depth
 * z_ndc * scale + translate = (zmin + z_ndc (zmax - zmin)) s, plus half a
 * stored integer for a truncating card, plus `lean` (zbias.h
 * zbias_lean24: window depth, 0 for a draw without one). znear and zfar
 * are the depth range: the window depth at z_ndc 0 and 1 without the
 * lean.
 * Each is computed in double and rounded once. */
static __inline void z24_viewport(float zmin, float zmax, u32 g, int rule, double lean,
                                  float *scale, float *translate, float *znear, float *zfar)
{
    double k = 65535.0 * (double)g, h = rule == Z24_TRUNC ? 0.5 : 0.0;
    *scale = (float)(((double)zmax - (double)zmin) * k / Z24_N);
    *translate = (float)(((double)zmin * k + h) / Z24_N + lean);
    *znear = (float)(((double)zmin * k + h) / Z24_N);
    *zfar = (float)(((double)zmax * k + h) / Z24_N);
}

/* A Direct3D depth to the stored integer: round(65535 g z), halves up,
 * exactly (the product is exact in double). Below 0 and NaN give 0,
 * above 1 gives 65535 g. With g = 1 this is the 16-bit reference rule,
 * D3D's (UINT16)(z * 65535 + 0.5). */
static __inline u32 z24_from_d3d(float z, u32 g)
{
    if (!(z > 0.0f)) return 0;
    if (z >= 1.0f) return 65535u * g;
    return (u32)((double)z * (65535.0 * (double)g) + 0.5);
}

/* A stored integer back to a Direct3D depth: k / (65535 g), which
 * z24_from_d3d takes back to k. */
static __inline float z24_to_d3d(u32 k, u32 g)
{
    return (float)((double)k / (65535.0 * (double)g));
}

/* CLEAR_DEPTH for a clear to z: the stored integer of z24_from_d3d, as
 * the float the card converts back to it (k / (2^24 - 1), plus half an
 * integer for a truncating card). Never z * s, which rounds twice. */
static __inline float z24_clear(float z, u32 g, int rule)
{
    return (float)(((double)z24_from_d3d(z, g) + (rule == Z24_TRUNC ? 0.5 : 0.0)) / Z24_N);
}

/* The Z lock. Read: the stored integer to the nearest 16-bit value,
 * halves up, (k + g/2) / g, at most 65535: a draw at z then reads
 * round(65535 z) wherever 65535 z lies more than 1/(2g) of a step from
 * a rounding edge, and everywhere at g = 1. Write: v to v g, the middle of the stored integers
 * that read v, which a draw at v / 65535 stores too. A truncating read
 * would give v - 1 for every draw below the middle of its step. */
static __inline u16 z24_to16(u32 k, u32 g)
{
    u32 v = (k + (g >> 1)) >> z24_shift(g);
    return (u16)(v > 0xFFFFu ? 0xFFFFu : v);
}

static __inline u32 z24_from16(u16 v, u32 g)
{
    return (u32)v << z24_shift(g);
}

/* The 32-bit word: depth in bits 8-31 (`hi`, ZETA_FORMAT S8_Z24) or in
 * bits 0-23 (Z24_S8 and Z24_X8). The other byte is stencil or unused:
 * a read ignores it, a write sets 0 (these buffers have no stencil). */
static __inline u32 z24_word(u32 k, int hi)
{
    return hi ? k << 8 : k & 0xFFFFFFu;
}

static __inline u32 z24_depth(u32 w, int hi)
{
    return hi ? w >> 8 : w & 0xFFFFFFu;
}

/* 8 depths (24 bits each) to 8 lock values, z24_to16. Saturation as in
 * zconv.h: v - 32768 packs signed, the top bit flipped back. */
static __inline __m128i zconv24_8_to16(__m128i a, __m128i b, __m128i sh, __m128i half)
{
    const __m128i bias = _mm_set1_epi32(32768), flip = _mm_set1_epi16((short)0x8000);
    a = _mm_sub_epi32(_mm_srl_epi32(_mm_add_epi32(a, half), sh), bias);
    b = _mm_sub_epi32(_mm_srl_epi32(_mm_add_epi32(b, half), sh), bias);
    return _mm_xor_si128(_mm_packs_epi32(a, b), flip);
}

/* n words s[] to lock values d[], and the same values to snap[] (NULL:
 * none). snap may be the source's own memory (snap == (u16 *)s), as in
 * zconv_to16: every word is read before its slot, or a later one's, is
 * written. */
static __inline void zconv24_to16(const u32 *s, u16 *d, u16 *snap, u32 n, u32 g, int hi)
{
    const __m128i sh = _mm_cvtsi32_si128((int)z24_shift(g));
    const __m128i half = _mm_set1_epi32((int)(g >> 1));
    const __m128i mask = _mm_set1_epi32(0xFFFFFF);
    u32 x = 0;
    for (; x + 8 <= n; x += 8) {
        __m128i a = _mm_loadu_si128((const __m128i *)(s + x)), b = _mm_loadu_si128((const __m128i *)(s + x + 4)), v;
        if (hi) {
            a = _mm_srli_epi32(a, 8);
            b = _mm_srli_epi32(b, 8);
        } else {
            a = _mm_and_si128(a, mask);
            b = _mm_and_si128(b, mask);
        }
        v = zconv24_8_to16(a, b, sh, half);
        _mm_storeu_si128((__m128i *)(d + x), v);
        if (snap) _mm_storeu_si128((__m128i *)(snap + x), v);
    }
    for (; x < n; x++) {                /* the last 1..7, one by one */
        u16 v = z24_to16(z24_depth(s[x], hi), g);
        d[x] = v;
        if (snap) snap[x] = v;
    }
}

/* n lock values back to words: z24_word(z24_from16(v)) */
static __inline void zconv24_from16(const u16 *s, u32 *d, u32 n, u32 g, int hi)
{
    const __m128i sh = _mm_cvtsi32_si128((int)(z24_shift(g) + (hi ? 8u : 0u)));
    const __m128i zero = _mm_setzero_si128();
    u32 x = 0;
    for (; x + 8 <= n; x += 8) {
        __m128i v = _mm_loadu_si128((const __m128i *)(s + x));
        _mm_storeu_si128((__m128i *)(d + x), _mm_sll_epi32(_mm_unpacklo_epi16(v, zero), sh));
        _mm_storeu_si128((__m128i *)(d + x + 4), _mm_sll_epi32(_mm_unpackhi_epi16(v, zero), sh));
    }
    for (; x < n; x++) d[x] = z24_word(z24_from16(s[x], g), hi);
}

#endif
