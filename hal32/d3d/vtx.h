/* SPDX-License-Identifier: MIT */
/*
 * vtx.h - vertex copies into the ring (draw.c): an SSE2 copy, and the
 * copies of one DrawPrimitives2 call that later draws of the same call
 * may use again. Header only, free of Windows types: hal32/tests/test_vtx.c.
 *
 * Why a copy may serve another draw of the same call, and no longer: the
 * HAL copies a draw's vertices while it walks the DrawPrimitives2 call's
 * tokens, and during the walk the application's thread is inside the
 * runtime, which is inside this call: nothing writes the memory the
 * call's draws read but the HAL itself (BUFFERBLT). So a copy made for an
 * earlier draw of the call holds byte for byte what a later draw would
 * copy from the same addresses. Across calls nothing tells the HAL what
 * the application changed (the DX8 runtime's vertex and index buffers are
 * its system memory, caps 0x00810800, and no driver Lock is called for
 * them): the cache is emptied at every call (draw.c d3d_vertices), at
 * every BUFFERBLT and whenever the ring takes a segment again (its gen).
 */
#ifndef NV50HAL_VTX_H
#define NV50HAL_VTX_H

#include <emmintrin.h>
#include "nv50core/types.h"

/* n bytes from src to dst (write-combined VRAM: ordinary 16-byte stores,
 * drained by the kick's uncached IB_PUT write like any other) */
static __inline void vtx_copy(u8 *dst, const u8 *src, u32 n)
{
    u32 i = 0;
    if (!(((unsigned long)dst) & 15)) {
        for (; i + 64 <= n; i += 64) {
            __m128i a = _mm_loadu_si128((const __m128i *)(src + i));
            __m128i b = _mm_loadu_si128((const __m128i *)(src + i + 16));
            __m128i c = _mm_loadu_si128((const __m128i *)(src + i + 32));
            __m128i d = _mm_loadu_si128((const __m128i *)(src + i + 48));
            _mm_store_si128((__m128i *)(dst + i), a);
            _mm_store_si128((__m128i *)(dst + i + 16), b);
            _mm_store_si128((__m128i *)(dst + i + 32), c);
            _mm_store_si128((__m128i *)(dst + i + 48), d);
        }
        for (; i + 16 <= n; i += 16) _mm_store_si128((__m128i *)(dst + i), _mm_loadu_si128((const __m128i *)(src + i)));
    }
    for (; i + 4 <= n; i += 4) {
        u32 w;
        __builtin_memcpy(&w, src + i, 4);
        __builtin_memcpy(dst + i, &w, 4);
    }
    for (; i < n; i++) dst[i] = src[i];
}

#define VTX_CACHE_N 16

struct vtx_cache {
    struct { const u8 *src; u32 bytes; u64 gpu; u32 gen; } e[VTX_CACHE_N];
    u32 n, next;
};

static __inline void vtx_cache_reset(struct vtx_cache *c)
{
    c->n = 0;
    c->next = 0;
}

/* A copy of this call holding [src, src + bytes), made while the ring's
 * gen was `gen`: 1 and its GPU address in *gpu, or 0. The address keeps
 * the source's alignment mod 4 (vertex fetch addresses are the element
 * offsets added to the copy's address, as for a fresh copy). */
static __inline int vtx_cache_find(const struct vtx_cache *c, const u8 *src, u32 bytes, u32 gen, u64 *gpu)
{
    u32 i;
    for (i = 0; i < c->n; i++) {
        unsigned long off = (unsigned long)src - (unsigned long)c->e[i].src;
        if (c->e[i].gen != gen || src < c->e[i].src || off > c->e[i].bytes || bytes > c->e[i].bytes - off ||
            (off & 3))
            continue;
        *gpu = c->e[i].gpu + off;
        return 1;
    }
    return 0;
}

/* a copy of [src, src + bytes) at gpu, made at ring gen `gen` (the oldest
 * entry goes when full) */
static __inline void vtx_cache_add(struct vtx_cache *c, const u8 *src, u32 bytes, u64 gpu, u32 gen)
{
    u32 i;
    if (c->n < VTX_CACHE_N) {
        i = c->n++;
    } else {
        i = c->next;
        c->next = (c->next + 1) % VTX_CACHE_N;
    }
    c->e[i].src = src;
    c->e[i].bytes = bytes;
    c->e[i].gpu = gpu;
    c->e[i].gen = gen;
}

#endif
