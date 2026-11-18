/* SPDX-License-Identifier: MIT */
/*
 * test_vtx.c - hal32/d3d/vtx.h: the SSE2 vertex copy at every length and
 * alignment (nothing written outside [dst, dst + n)), and the per-call
 * copy cache: a hit only inside a copy, at the source's offset mod 4, of
 * the ring gen it was made at, nothing after a reset; FIFO replacement.
 */
#include <stdio.h>
#include <string.h>
#include "d3d/vtx.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static u8 src[1024], dst[1200] __attribute__((aligned(16))), ref[1200];

int main(void)
{
    u32 n, so, d, i;
    struct vtx_cache c;
    u64 g;
    for (i = 0; i < sizeof src; i++) src[i] = (u8)(i * 37 + 11);
    for (d = 0; d < 20; d++)
        for (so = 0; so < 20; so++)
            for (n = 0; n < 700; n += (n < 140 ? 1 : 13)) {
                memset(dst, 0xCC, sizeof dst);
                memset(ref, 0xCC, sizeof ref);
                memcpy(ref + 64 + d, src + so, n);
                vtx_copy(dst + 64 + d, src + so, n);
                CHECK(!memcmp(dst, ref, sizeof dst), "copy n %u dst+%u src+%u", n, d, so);
            }

    vtx_cache_reset(&c);
    CHECK(!vtx_cache_find(&c, src, 16, 1, &g), "empty cache hit");
    vtx_cache_add(&c, src + 100, 320, 0x10000000ull, 7);
    CHECK(vtx_cache_find(&c, src + 100, 320, 7, &g) && g == 0x10000000ull, "whole copy");
    CHECK(vtx_cache_find(&c, src + 132, 64, 7, &g) && g == 0x10000020ull, "inside");
    CHECK(vtx_cache_find(&c, src + 400, 20, 7, &g) && g == 0x1000012Cull, "at the end");
    CHECK(!vtx_cache_find(&c, src + 404, 20, 7, &g), "past the end");
    CHECK(!vtx_cache_find(&c, src + 96, 20, 7, &g), "before the start");
    CHECK(!vtx_cache_find(&c, src + 101, 20, 7, &g), "offset not a multiple of 4");
    CHECK(!vtx_cache_find(&c, src + 100, 321, 7, &g), "one byte too many");
    CHECK(!vtx_cache_find(&c, src + 100, 320, 8, &g), "another ring gen");
    CHECK(!vtx_cache_find(&c, src + 100, 0xFFFFFFF0u, 7, &g), "huge length");
    vtx_cache_reset(&c);
    CHECK(!vtx_cache_find(&c, src + 100, 320, 7, &g), "after reset");
    /* FIFO: the 17th copy pushes out the first */
    for (i = 0; i < VTX_CACHE_N + 1; i++) vtx_cache_add(&c, src + 16 * i, 16, 0x20000000ull + 0x100 * i, 3);
    CHECK(!vtx_cache_find(&c, src, 16, 3, &g), "oldest replaced");
    for (i = 1; i < VTX_CACHE_N + 1; i++)
        CHECK(vtx_cache_find(&c, src + 16 * i, 16, 3, &g) && g == 0x20000000ull + 0x100 * i, "entry %u", i);
    if (fails) {
        printf("%d failures\n", fails);
        return 1;
    }
    printf("ok\n");
    return 0;
}
