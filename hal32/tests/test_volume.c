/* SPDX-License-Identifier: MIT */
/*
 * test_volume.c - hal32/d3d/volume.h: the offset of a locked box and
 * VOLUMEBLT's boxes, checked texel by texel on small volumes.
 */
#include <stdio.h>
#include <string.h>
#include "d3d/volume.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 40) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

#define N 16u
static unsigned char src[N * N * N], dst[N * N * N], want[N * N * N];

static struct vol_level lev(u32 w, u32 h, u32 d)
{
    struct vol_level v;
    v.w = w; v.h = h; v.d = d;
    v.side = v.bpb = 1; v.pitch = N; v.slice = N * N;
    return v;
}

static u32 at(u32 x, u32 y, u32 z) { return (z * N + y) * N + x; }

static void copy_case(struct vol_copy c, struct vol_level s, struct vol_level t)
{
    u32 x, y, z, w = 0, h = 0, d = 0;
    memset(dst, 0, sizeof dst);
    memset(want, 0, sizeof want);
    for (z = c.z0; z < c.z1; z++)
        for (y = c.y0; y < c.y1; y++)
            for (x = c.x0; x < c.x1; x++) {
                u32 tx = c.x + x - c.x0, ty = c.y + y - c.y0, tz = c.z + z - c.z0;
                if (x < s.w && y < s.h && z < s.d && tx < t.w && ty < t.h && tz < t.d) want[at(tx, ty, tz)] = src[at(x, y, z)];
            }
    if (vol_clip(&c, &s, &t, &w, &h, &d))
        for (z = 0; z < d; z++)
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++) dst[at(c.x + x, c.y + y, c.z + z)] = src[at(c.x0 + x, c.y0 + y, c.z0 + z)];
    CHECK(!memcmp(dst, want, sizeof dst), "copy %u,%u,%u-%u,%u,%u to %u,%u,%u (%ux%ux%u into %ux%ux%u)", c.x0, c.y0, c.z0,
          c.x1, c.y1, c.z1, c.x, c.y, c.z, s.w, s.h, s.d, t.w, t.h, t.d);
}

int main(void)
{
    struct vol_level v = lev(8, 4, 16);
    struct vol_copy c;
    u32 i, k;
    for (i = 0; i < sizeof src; i++) src[i] = (unsigned char)(1 + i * 7 % 251);
    v.bpb = 4; v.pitch = 64; v.slice = 256;
    CHECK(vol_lock_offset(&v, 0, 0, 16u << 16 | 8, 4) == 0, "the whole level");
    CHECK(vol_lock_offset(&v, 3u << 16 | 2, 1, 5u << 16 | 6, 3) == 3 * 256 + 64 + 8, "a box in the middle");
    CHECK(vol_lock_offset(&v, 15u << 16 | 7, 3, 16u << 16 | 8, 4) == 15 * 256 + 3 * 64 + 28, "the last texel");
    CHECK(vol_lock_offset(&v, 0, 0, 17u << 16 | 8, 4) == ~0u, "too deep");
    CHECK(vol_lock_offset(&v, 0, 0, 16u << 16 | 9, 4) == ~0u, "too wide");
    CHECK(vol_lock_offset(&v, 0, 0, 16u << 16 | 8, 5) == ~0u, "too high");
    CHECK(vol_lock_offset(&v, 2u << 16, 0, 2u << 16 | 8, 4) == ~0u, "no slices");
    CHECK(vol_lock_offset(&v, 4, 0, 1u << 16 | 4, 4) == ~0u, "no columns");
    v = lev(16, 8, 4);
    v.side = 4; v.bpb = 8; v.pitch = 32; v.slice = 64;
    CHECK(vol_lock_offset(&v, 2u << 16 | 8, 4, 3u << 16 | 16, 8) == 2 * 64 + 32 + 16, "a box of DXT1 blocks");
    /* every start, end and corner of three values each, equal and unequal levels */
    for (k = 0; k < 2; k++)
        for (i = 0; i < 19683; i++) {
            static const u32 a[3] = { 0, 3, 7 }, b[3] = { 4, 8, 12 }, e[3] = { 0, 2, 9 };
            u32 n = i, q[9], j;
            for (j = 0; j < 9; j++) { q[j] = n % 3; n /= 3; }
            c.x0 = a[q[0]]; c.y0 = a[q[1]]; c.z0 = a[q[2]];
            c.x1 = b[q[3]]; c.y1 = b[q[4]]; c.z1 = b[q[5]];
            c.x = e[q[6]]; c.y = e[q[7]]; c.z = e[q[8]];
            copy_case(c, lev(8, 8, 8), k ? lev(4, 16, 8) : lev(8, 8, 8));
        }
    c.x0 = 3; c.y0 = 0; c.z0 = 5; c.x1 = 7; c.y1 = 1; c.z1 = 8; c.x = 3; c.y = 0; c.z = 5;
    vol_next(&c);
    CHECK(c.x0 == 1 && c.y0 == 0 && c.z0 == 2 && c.x1 == 4 && c.y1 == 1 && c.z1 == 4 && c.x == 1 && c.y == 0 && c.z == 2,
          "the next level's box covers the first's texels");
    if (fails) {
        printf("test_volume: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_volume: ok\n");
    return 0;
}
