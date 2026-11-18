/* SPDX-License-Identifier: MIT */
/*
 * idx.h - indices on the CPU with SSE2 (docs/toolchain.md "SSE2": the HAL
 * may use it, core/ and shader/ may not): the range a draw's indices
 * span, and indices into the pushbuffer as VB_ELEMENT words. Header only,
 * free of Windows types: hal32/tests/test_idx.c checks every function
 * against the plain loop it replaces, at every length and alignment.
 *
 * The pushbuffer is write-combined VRAM: the stores here are ordinary
 * 16-byte stores (no streaming stores, no fence), drained like the
 * 4-byte stores of pb_push by the uncached IB_PUT write of the kick.
 */
#ifndef NV50HAL_IDX_H
#define NV50HAL_IDX_H

#include <emmintrin.h>
#include "nv50core/types.h"

/* the smallest and largest of n 16-bit indices (n > 0) */
static __inline void idx_range16(const u16 *x, u32 n, u32 *lo, u32 *hi)
{
    u32 i = 0, a = 0xFFFFu, b = 0;
    if (n >= 16) {
        /* unsigned 16-bit min/max through the signed ones (SSE2 has no
         * unsigned 16-bit min): x ^ 0x8000 orders as x does */
        const __m128i flip = _mm_set1_epi16((short)0x8000);
        __m128i mn0 = _mm_set1_epi16(0x7FFF), mn1 = mn0, mx0 = _mm_set1_epi16((short)0x8000), mx1 = mx0;
        u16 t[8];
        int k;
        for (; i + 16 <= n; i += 16) {
            __m128i v0 = _mm_xor_si128(_mm_loadu_si128((const __m128i *)(x + i)), flip);
            __m128i v1 = _mm_xor_si128(_mm_loadu_si128((const __m128i *)(x + i + 8)), flip);
            mn0 = _mm_min_epi16(mn0, v0);
            mx0 = _mm_max_epi16(mx0, v0);
            mn1 = _mm_min_epi16(mn1, v1);
            mx1 = _mm_max_epi16(mx1, v1);
        }
        _mm_storeu_si128((__m128i *)t, _mm_xor_si128(_mm_min_epi16(mn0, mn1), flip));
        for (k = 0; k < 8; k++) if (t[k] < a) a = t[k];
        _mm_storeu_si128((__m128i *)t, _mm_xor_si128(_mm_max_epi16(mx0, mx1), flip));
        for (k = 0; k < 8; k++) if (t[k] > b) b = t[k];
    }
    for (; i < n; i++) {
        if (x[i] < a) a = x[i];
        if (x[i] > b) b = x[i];
    }
    *lo = a;
    *hi = b;
}

/* the same for 32-bit indices */
static __inline void idx_range32(const u32 *x, u32 n, u32 *lo, u32 *hi)
{
    u32 i = 0, a = 0xFFFFFFFFu, b = 0;
    if (n >= 8) {
        /* signed compares on x ^ 0x80000000, a select by mask (SSE2 has
         * no 32-bit min/max at all) */
        const __m128i flip = _mm_set1_epi32((int)0x80000000u);
        __m128i mn = _mm_set1_epi32(0x7FFFFFFF), mx = _mm_set1_epi32((int)0x80000000u);
        u32 t[4];
        int k;
        for (; i + 4 <= n; i += 4) {
            __m128i v = _mm_xor_si128(_mm_loadu_si128((const __m128i *)(x + i)), flip), m;
            m = _mm_cmplt_epi32(v, mn);
            mn = _mm_or_si128(_mm_and_si128(m, v), _mm_andnot_si128(m, mn));
            m = _mm_cmpgt_epi32(v, mx);
            mx = _mm_or_si128(_mm_and_si128(m, v), _mm_andnot_si128(m, mx));
        }
        _mm_storeu_si128((__m128i *)t, _mm_xor_si128(mn, flip));
        for (k = 0; k < 4; k++) if (t[k] < a) a = t[k];
        _mm_storeu_si128((__m128i *)t, _mm_xor_si128(mx, flip));
        for (k = 0; k < 4; k++) if (t[k] > b) b = t[k];
    }
    for (; i < n; i++) {
        if (x[i] < a) a = x[i];
        if (x[i] > b) b = x[i];
    }
    *lo = a;
    *hi = b;
}

/* the largest of n 16-bit indices (n > 0) */
static __inline u32 idx_max16(const u16 *x, u32 n)
{
    u32 lo, hi;
    idx_range16(x, n, &lo, &hi);
    return hi;
}

/* VB_ELEMENT_U16 words: w words, each two indices x[2j] - sub (low half)
 * and x[2j + 1] - sub (high half), as draw.c packs them; every index >=
 * sub. On little-endian memory the words are the indices themselves, less
 * sub, 16 bits each. */
static __inline void idx_pack16(u32 *dst, const u16 *x, u32 w, u32 sub)
{
    u32 j = 0;
    const __m128i s = _mm_set1_epi16((short)sub);
    for (; j + 8 <= w; j += 8) {
        __m128i v0 = _mm_loadu_si128((const __m128i *)(x + 2 * j));
        __m128i v1 = _mm_loadu_si128((const __m128i *)(x + 2 * j + 8));
        _mm_storeu_si128((__m128i *)(dst + j), _mm_sub_epi16(v0, s));
        _mm_storeu_si128((__m128i *)(dst + j + 4), _mm_sub_epi16(v1, s));
    }
    for (; j + 4 <= w; j += 4)
        _mm_storeu_si128((__m128i *)(dst + j), _mm_sub_epi16(_mm_loadu_si128((const __m128i *)(x + 2 * j)), s));
    for (; j < w; j++) dst[j] = (((u32)x[2 * j] - sub) & 0xFFFFu) | ((u32)x[2 * j + 1] - sub) << 16;
}

/* VB_ELEMENT_U32 words: n indices x[j] - sub */
static __inline void idx_pack32(u32 *dst, const u32 *x, u32 n, u32 sub)
{
    u32 j = 0;
    const __m128i s = _mm_set1_epi32((int)sub);
    for (; j + 8 <= n; j += 8) {
        __m128i v0 = _mm_loadu_si128((const __m128i *)(x + j));
        __m128i v1 = _mm_loadu_si128((const __m128i *)(x + j + 4));
        _mm_storeu_si128((__m128i *)(dst + j), _mm_sub_epi32(v0, s));
        _mm_storeu_si128((__m128i *)(dst + j + 4), _mm_sub_epi32(v1, s));
    }
    for (; j < n; j++) dst[j] = x[j] - sub;
}

#endif
