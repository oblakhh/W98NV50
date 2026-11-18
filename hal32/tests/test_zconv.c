/* SPDX-License-Identifier: MIT */
/*
 * test_zconv.c - hal32/d3d/zconv.h against the plain loops of
 * d3d/shadow.c it replaces (as they were on 2026-11-12): every length
 * 0..300 at every start alignment, depths across [0, 1], outside it, the
 * values whose z * 65535 + 0.5 lands on or next to a whole number, NaN;
 * the conversion in place (the snapshot in the source's own memory, as
 * zeta_resolve keeps it in the staging rows) and the comparison with a
 * difference at every position.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "d3d/zconv.h"

static u32 rng = 4242;
static u32 rnd(void)
{
    rng = rng * 1664525u + 1013904223u;
    return rng;
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

/* the loops of 2026-11-12 */
static u16 plain16(float z)
{
    float f = z * 65535.0f + 0.5f;
    if (f != f) return 0;               /* (WORD)NaN: cvttss2si's 0x80000000, low half 0 */
    return f <= 0.0f ? 0 : f >= 65535.0f ? 0xFFFF : (u16)f;
}

static float plain32(u16 v)
{
    return (float)v * (1.0f / 65535.0f);
}

static float depth(int mode)
{
    u32 r = rnd();
    switch (mode) {
    case 0: return (float)(r & 0xFFFFFF) / (float)0xFFFFFF;            /* [0, 1] */
    case 1: return ((float)(r & 0xFFFF) + 0.5f) / 65535.0f;             /* near a rounding edge */
    case 2: { float f = ((float)(r & 0xFFFF) - 0.5f) / 65535.0f; return nextafterf(f, (r & 0x10000) ? 2.0f : -2.0f); }
    case 3: return (r & 1) ? 0.0f : 1.0f;
    case 4: return (r & 1) ? -0.25f - (float)(r & 0xFF) : 1.5f + (float)(r & 0xFFFF) * 1e5f;   /* outside, huge */
    case 5: return (r & 3) ? 1e-9f : NAN;
    default: return (float)(r & 0xFFFF) / 65535.0f;                     /* exactly representable steps */
    }
}

int main(void)
{
    static float src[400], keep[400];
    static u16 d[400], snap[400], want[400];
    static float back[400];
    static union { float f[400]; u16 h[800]; } inpl;
    u32 n, a, i, mode;

    for (mode = 0; mode < 7; mode++)
        for (n = 0; n <= 300; n++)
            for (a = 0; a < 8; a++) {
                for (i = 0; i < n; i++) {
                    src[a + i] = depth(mode);
                    want[i] = plain16(src[a + i]);
                }
                memset(d, 0xAB, sizeof d);
                memset(snap, 0xCD, sizeof snap);
                zconv_to16(src + a, d + a, snap + (7 - a), n);
                for (i = 0; i < n; i++) {
                    CHECK(d[a + i] == want[i], "to16 mode %u n %u align %u [%u]: %.9g -> %04x, want %04x", mode, n, a, i,
                          src[a + i], d[a + i], want[i]);
                    CHECK(snap[7 - a + i] == want[i], "to16 snapshot mode %u n %u align %u [%u]", mode, n, a, i);
                }
                CHECK(d[a + n] == 0xABAB && (a == 0 || d[a - 1] == 0xABAB), "to16 wrote outside mode %u n %u align %u", mode, n, a);
                CHECK(snap[7 - a + n] == 0xCDCD, "to16 snapshot wrote outside mode %u n %u align %u", mode, n, a);
                zconv_to16(src + a, d + a, NULL, n);
                for (i = 0; i < n; i++) CHECK(d[a + i] == want[i], "to16 without snapshot mode %u n %u", mode, n);

                /* in place: the snapshot over the source's own floats */
                memcpy(keep, src + a, n * sizeof *keep);
                memcpy(inpl.f, src + a, n * sizeof *keep);
                for (i = n; i < 400; i++) inpl.f[i] = 7.0f;
                zconv_to16(inpl.f, d, inpl.h, n);
                for (i = 0; i < n; i++) {
                    CHECK(inpl.h[i] == want[i], "to16 in place mode %u n %u [%u]: %04x want %04x", mode, n, i, inpl.h[i], want[i]);
                    CHECK(d[i] == want[i], "to16 in place, the twin, mode %u n %u [%u]", mode, n, i);
                }
                for (i = n; i < 400; i++) CHECK(inpl.f[i] == 7.0f, "to16 in place wrote past the row mode %u n %u", mode, n);

                /* back */
                memset(back, 0, sizeof back);
                for (i = 0; i < n; i++) d[a + i] = (u16)rnd();
                if (mode == 3) for (i = 0; i < n; i++) d[a + i] = (i & 1) ? 0xFFFF : 0;
                zconv_to32(d + a, back + a, n);
                for (i = 0; i < n; i++) {
                    float w = plain32(d[a + i]);
                    CHECK(memcmp(&back[a + i], &w, sizeof w) == 0, "to32 n %u align %u [%u]: %04x -> %.9g want %.9g", n, a, i,
                          d[a + i], back[a + i], w);
                }
                CHECK(back[a + n] == 0.0f && (a == 0 || back[a - 1] == 0.0f), "to32 wrote outside n %u align %u", n, a);
                (void)keep;
            }

    /* the comparison: equal, and one difference anywhere */
    for (n = 0; n <= 300; n++)
        for (a = 0; a < 8; a++) {
            for (i = 0; i < n; i++) d[a + i] = snap[i] = (u16)rnd();
            CHECK(zconv_same(d + a, snap, n), "same: equal rows n %u align %u", n, a);
            for (i = 0; i < n; i++) {
                u16 bit = (u16)(1u << (rnd() & 15));
                d[a + i] ^= bit;
                CHECK(!zconv_same(d + a, snap, n), "same: a difference at %u (bit %04x) not seen, n %u align %u", i, bit, n, a);
                d[a + i] ^= bit;
            }
        }

    if (fails) {
        printf("test_zconv: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_zconv: ok\n");
    return 0;
}
