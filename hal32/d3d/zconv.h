/* SPDX-License-Identifier: MIT */
/*
 * zconv.h - a 16-bit Z buffer's twin on the CPU with SSE2 (docs/toolchain.md
 * "SSE2": the HAL may use it): the depth (Z32_FLOAT, copied raw by M2MF
 * into the staging buffer) to D3D's 16-bit Z, round(z * 65535), and back,
 * and the comparison that tells whether the CPU changed the twin
 * (d3d/shadow.c zeta_resolve / zeta_upload). Header only, free of Windows
 * types: hal32/tests/test_zconv.c checks every function against the
 * plain loops of 2026-11-12 it replaces, at every length and alignment.
 * zconv_to16's rule is also the card's (d3d/zpass.c, the program of
 * shader/frontend/internal.c): shader/tests/test_internal.c and
 * `shader-gpu zconv` check that program against this function.
 */
#ifndef NV50HAL_ZCONV_H
#define NV50HAL_ZCONV_H

#include <string.h>
#include <emmintrin.h>
#include "nv50core/types.h"

/* 8 depths to 16 bits: clamp(z * 65535 + 0.5, 0, 65535) truncated, which
 * is the plain loop's f <= 0 ? 0 : f >= 65535 ? 0xFFFF : (u16)f (a NaN
 * gives 0). Through signed 16-bit saturation: v - 32768 packs exactly,
 * the top bit flipped back. */
static __inline __m128i zconv_8_to16(__m128 a, __m128 b)
{
    const __m128 k = _mm_set1_ps(65535.0f), half = _mm_set1_ps(0.5f), zero = _mm_setzero_ps();
    const __m128i bias = _mm_set1_epi32(32768), flip = _mm_set1_epi16((short)0x8000);
    __m128i ia, ib;
    a = _mm_min_ps(_mm_max_ps(_mm_add_ps(_mm_mul_ps(a, k), half), zero), k);   /* maxps: a NaN gives 0 */
    b = _mm_min_ps(_mm_max_ps(_mm_add_ps(_mm_mul_ps(b, k), half), zero), k);
    ia = _mm_sub_epi32(_mm_cvttps_epi32(a), bias);
    ib = _mm_sub_epi32(_mm_cvttps_epi32(b), bias);
    return _mm_xor_si128(_mm_packs_epi32(ia, ib), flip);
}

/* n depths s[] to d[], and the same values to snap[] (NULL: none). snap
 * may be the source's own memory (snap == (u16 *)s): every value is
 * read before its slot, or a later one's, is written. */
static __inline void zconv_to16(const float *s, u16 *d, u16 *snap, u32 n)
{
    u32 x = 0;
    for (; x + 8 <= n; x += 8) {
        __m128i v = zconv_8_to16(_mm_loadu_ps(s + x), _mm_loadu_ps(s + x + 4));
        _mm_storeu_si128((__m128i *)(d + x), v);
        if (snap) _mm_storeu_si128((__m128i *)(snap + x), v);
    }
    if (x < n) {                        /* the last 1..7 through a copy (no store can reach an unread value) */
        float t[8];
        u16 r[8];
        memset(t, 0, sizeof t);
        memcpy(t, s + x, (n - x) * sizeof *t);
        _mm_storeu_si128((__m128i *)r, zconv_8_to16(_mm_loadu_ps(t), _mm_loadu_ps(t + 4)));
        memcpy(d + x, r, (n - x) * sizeof *r);
        if (snap) memcpy(snap + x, r, (n - x) * sizeof *r);
    }
}

/* n 16-bit depths back to floats: s * (1 / 65535), as the plain loop */
static __inline void zconv_to32(const u16 *s, float *d, u32 n)
{
    const __m128 k = _mm_set1_ps(1.0f / 65535.0f);
    const __m128i zero = _mm_setzero_si128();
    u32 x = 0;
    u16 t[8];
    float r[8];
    for (; x + 8 <= n; x += 8) {
        __m128i v = _mm_loadu_si128((const __m128i *)(s + x));
        _mm_storeu_ps(d + x, _mm_mul_ps(_mm_cvtepi32_ps(_mm_unpacklo_epi16(v, zero)), k));
        _mm_storeu_ps(d + x + 4, _mm_mul_ps(_mm_cvtepi32_ps(_mm_unpackhi_epi16(v, zero)), k));
    }
    if (x < n) {
        __m128i v;
        memset(t, 0, sizeof t);
        memcpy(t, s + x, (n - x) * sizeof *t);
        v = _mm_loadu_si128((const __m128i *)t);
        _mm_storeu_ps(r, _mm_mul_ps(_mm_cvtepi32_ps(_mm_unpacklo_epi16(v, zero)), k));
        _mm_storeu_ps(r + 4, _mm_mul_ps(_mm_cvtepi32_ps(_mm_unpackhi_epi16(v, zero)), k));
        memcpy(d + x, r, (n - x) * sizeof *r);
    }
}

/* 1 when a[0..n) equals b[0..n) */
static __inline int zconv_same(const u16 *a, const u16 *b, u32 n)
{
    __m128i acc = _mm_set1_epi8(-1);
    u32 x = 0;
    for (; x + 16 <= n; x += 16) {
        __m128i e0 = _mm_cmpeq_epi8(_mm_loadu_si128((const __m128i *)(a + x)), _mm_loadu_si128((const __m128i *)(b + x)));
        __m128i e1 = _mm_cmpeq_epi8(_mm_loadu_si128((const __m128i *)(a + x + 8)), _mm_loadu_si128((const __m128i *)(b + x + 8)));
        acc = _mm_and_si128(acc, _mm_and_si128(e0, e1));
    }
    if (_mm_movemask_epi8(acc) != 0xFFFF) return 0;
    for (; x < n; x++)
        if (a[x] != b[x]) return 0;
    return 1;
}

#endif
