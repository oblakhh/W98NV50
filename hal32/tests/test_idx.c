/* SPDX-License-Identifier: MIT */
/*
 * test_idx.c - hal32/d3d/idx.h against the plain loops of draw.c and
 * dp2.c it replaces (as they were before 2026-11-09): every length 0..300
 * at every start alignment, random and extreme values (0, 0xFFFF,
 * 0xFFFFFFFF, values around the sign bits the SSE2 tricks flip).
 */
#include <stdio.h>
#include <string.h>
#include "d3d/idx.h"

static u32 rng = 777;
static u32 rnd(void)
{
    rng = rng * 1664525u + 1013904223u;
    return rng;
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static u32 val16(int mode)
{
    switch (mode) {
    case 0: return rnd() & 0xFFFF;
    case 1: return 0x7FF0 + (rnd() & 0x1F);     /* across the sign bit */
    case 2: return (rnd() & 1) ? 0xFFFF : 0;
    default: return 100 + (rnd() & 0xFF);
    }
}

static u32 val32(int mode)
{
    switch (mode) {
    case 0: return rnd();
    case 1: return 0x7FFFFFF0u + (rnd() & 0x1F);
    case 2: return (rnd() & 1) ? 0xFFFFFFFFu : 0;
    default: return 70000 + (rnd() & 0xFFFF);
    }
}

int main(void)
{
    static u16 b16[400];
    static u32 b32[400], out[400], ref[400];
    u32 n, off, mode, j;
    for (mode = 0; mode < 4; mode++)
        for (off = 0; off < 8; off++)
            for (n = 0; n <= 300; n++) {
                u16 *x = b16 + off;
                u32 *y = b32 + off;
                u32 lo, hi, rlo = 0xFFFF, rhi = 0, sub;
                for (j = 0; j < n + 8; j++) x[j] = (u16)val16(mode);
                for (j = 0; j < n; j++) {
                    if (x[j] < rlo) rlo = x[j];
                    if (x[j] > rhi) rhi = x[j];
                }
                if (n) {
                    idx_range16(x, n, &lo, &hi);
                    CHECK(lo == rlo && hi == rhi, "range16 n %u off %u mode %u: %u..%u, want %u..%u", n, off, mode, lo,
                          hi, rlo, rhi);
                    CHECK(idx_max16(x, n) == rhi, "max16 n %u", n);
                }
                /* pack16 of n / 2 words from x, less the minimum, guard words untouched */
                sub = n ? rlo : 0;
                for (j = 0; j < 400; j++) out[j] = ref[j] = 0xA5A5A5A5u;
                for (j = 0; j < n / 2; j++) ref[j] = (((u32)x[2 * j] - sub) & 0xFFFF) | ((u32)x[2 * j + 1] - sub) << 16;
                idx_pack16(out, x, n / 2, sub);
                CHECK(!memcmp(out, ref, sizeof out), "pack16 n %u off %u mode %u", n, off, mode);

                rlo = 0xFFFFFFFFu;
                rhi = 0;
                for (j = 0; j < n + 8; j++) y[j] = val32(mode);
                for (j = 0; j < n; j++) {
                    if (y[j] < rlo) rlo = y[j];
                    if (y[j] > rhi) rhi = y[j];
                }
                if (n) {
                    idx_range32(y, n, &lo, &hi);
                    CHECK(lo == rlo && hi == rhi, "range32 n %u off %u mode %u: %x..%x, want %x..%x", n, off, mode, lo,
                          hi, rlo, rhi);
                }
                sub = n ? rlo : 0;
                for (j = 0; j < 400; j++) out[j] = ref[j] = 0x5A5A5A5Au;
                for (j = 0; j < n; j++) ref[j] = y[j] - sub;
                idx_pack32(out, y, n, sub);
                CHECK(!memcmp(out, ref, sizeof out), "pack32 n %u off %u mode %u", n, off, mode);
            }
    if (fails) {
        printf("%d failures\n", fails);
        return 1;
    }
    printf("ok\n");
    return 0;
}
