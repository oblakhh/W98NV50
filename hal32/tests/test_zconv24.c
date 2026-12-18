/* SPDX-License-Identifier: MIT */
/*
 * test_zconv24.c - hal32/d3d/zconv24.h: the 24-bit Z buffer whose depth
 * range is scaled by 65535 g / (2^24 - 1), for g = 1, 4 and 16, against
 * a model of the card for both store rules it may have (rounding to
 * nearest, truncation with the half-integer translate), the window depth
 * computed as a separately rounded product and sum or as one fused
 * multiply-add:
 * - the viewport's scale and translate and the depth range, bit for bit;
 * - for all 65536 16-bit values v: a draw at v / 65535 stores v g, the
 *   lock reads v back, a lock write of v gives v g, where a draw at
 *   v / 65535 passes EQUAL and fails LESS, a clear to v / 65535 stores
 *   v g, and draws off the middle of a step read v while they lie more
 *   than 1/(2g) of a step from its edges (g = 1: anywhere);
 * - every stored integer through z24_to_d3d and z24_from_d3d and through
 *   a clear, on both rules;
 * - 0, 1.0, NaN, outside [0, 1], depths one float either side of every
 *   rounding edge, the far plane with EQUAL and LESS;
 * - draws through a depth range other than 0..1 against the reference
 *   rule, away from the edges;
 * - the row converters against plain loops at every length 0..300 and
 *   alignment, both word layouts, in place.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "d3d/zconv24.h"

static u32 rng = 2424;
static u32 rnd(void)
{
    rng = rng * 1664525u + 1013904223u;
    return rng;
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 30) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static const u32 gs[3] = { 1, 4, 16 };

static u32 bits(float f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

/* the stored integer of window depth w */
static u32 store(double x, int rule)
{
    x = rule == Z24_TRUNC ? floor(x) : floor(x + 0.5);
    return x < 0.0 ? 0u : x > Z24_N ? 16777215u : (u32)x;
}

/* the card: z_ndc * scale + translate in float, then the store rule */
static u32 card(float z, float scale, float translate, int rule, int fused)
{
    float w;
    if (fused) w = fmaf(z, scale, translate);
    else {
        volatile float p = z * scale;
        w = p + translate;
    }
    return store((double)w * Z24_N, rule);
}

/* the 16-bit value of a stored integer, by the plain arithmetic */
static u16 plain_to16(u32 w, u32 g, int hi)
{
    u32 k = hi ? w >> 8 : w & 0xFFFFFFu;
    u32 v = (k + g / 2) / g;
    return (u16)(v > 65535u ? 65535u : v);
}

int main(void)
{
    u32 gi, v, k, n, a, i;
    int rule, fused, hi;
    float sc, tr, zn, zf;

    /* the values as programmed, pinned to the correctly rounded floats
     * (exact rational arithmetic, tmp/z24 scripts) */
    {
        static const u32 want_scale[3] = { 0x3b7fff01, 0x3c7fff01, 0x3d7fff01 };
        static const u32 want_far_trunc[3] = { 0x3b7fff81, 0x3c7fff21, 0x3d7fff09 };
        for (gi = 0; gi < 3; gi++) {
            z24_viewport(0.0f, 1.0f, gs[gi], Z24_NEAREST, 0.0, &sc, &tr, &zn, &zf);
            CHECK(bits(sc) == want_scale[gi] && bits(tr) == 0 && bits(zn) == 0 && bits(zf) == want_scale[gi],
                  "g %u nearest: scale %08x translate %08x range %08x..%08x", gs[gi], bits(sc), bits(tr), bits(zn), bits(zf));
            z24_viewport(0.0f, 1.0f, gs[gi], Z24_TRUNC, 0.0, &sc, &tr, &zn, &zf);
            CHECK(bits(sc) == want_scale[gi] && bits(tr) == 0x33000001 && bits(zn) == 0x33000001 && bits(zf) == want_far_trunc[gi],
                  "g %u truncation: scale %08x translate %08x range %08x..%08x", gs[gi], bits(sc), bits(tr), bits(zn), bits(zf));
            /* a depth range: scale (zmax - zmin) s, translate zmin s */
            z24_viewport(0.25f, 0.75f, gs[gi], Z24_NEAREST, 0.0, &sc, &tr, &zn, &zf);
            CHECK(sc == (float)(0.5 * 65535.0 * gs[gi] / Z24_N) && tr == (float)(0.25 * 65535.0 * gs[gi] / Z24_N) && zn == tr &&
                  zf == (float)(0.75 * 65535.0 * gs[gi] / Z24_N), "g %u range 0.25..0.75", gs[gi]);
            /* 1.0 converts to 65535 g on either rule, clear and draw */
            CHECK(z24_from_d3d(1.0f, gs[gi]) == 65535u * gs[gi], "g %u: 1.0 stores %u", gs[gi], z24_from_d3d(1.0f, gs[gi]));
            for (rule = 0; rule < 2; rule++) {
                z24_viewport(0.0f, 1.0f, gs[gi], rule, 0.0, &sc, &tr, &zn, &zf);
                CHECK(store((double)z24_clear(1.0f, gs[gi], rule) * Z24_N, rule) == 65535u * gs[gi], "g %u rule %d: clear 1.0", gs[gi], rule);
                CHECK(card(1.0f, sc, tr, rule, 0) == 65535u * gs[gi] && card(1.0f, sc, tr, rule, 1) == 65535u * gs[gi],
                      "g %u rule %d: draw at 1.0", gs[gi], rule);
                CHECK(card(0.0f, sc, tr, rule, 0) == 0 && card(0.0f, sc, tr, rule, 1) == 0, "g %u rule %d: draw at 0", gs[gi], rule);
                CHECK(store((double)z24_clear(0.0f, gs[gi], rule) * Z24_N, rule) == 0, "g %u rule %d: clear 0", gs[gi], rule);
            }
        }
    }

    /* every 16-bit value: draw, lock read, lock write, EQUAL, LESS, clear */
    for (gi = 0; gi < 3; gi++) {
        u32 g = gs[gi];
        for (rule = 0; rule < 2; rule++) {
            z24_viewport(0.0f, 1.0f, g, rule, 0.0, &sc, &tr, &zn, &zf);
            for (fused = 0; fused < 2; fused++)
                for (v = 0; v < 65536; v++) {
                    float z = (float)v / 65535.0f;
                    u32 kd = card(z, sc, tr, rule, fused), kl = z24_from16((u16)v, g);
                    CHECK(kd == v * g, "g %u rule %d fused %d: a draw at %u/65535 stores %u", g, rule, fused, v, kd);
                    CHECK(z24_from_d3d(z, g) == v * g, "g %u: the reference of %u/65535 is %u", g, v, z24_from_d3d(z, g));
                    CHECK(z24_to16(kd, g) == v, "g %u rule %d: the lock reads %u for %u", g, rule, z24_to16(kd, g), v);
                    CHECK(kd == kl && !(kd < kl), "g %u rule %d: after a lock write of %u, EQUAL fails or LESS passes", g, rule, v);
                    CHECK(store((double)z24_clear(z, g, rule) * Z24_N, rule) == v * g, "g %u rule %d: clear to %u/65535", g, rule, v);
                    if (!fused) {
                        /* off the middle: reads v while more than 1/(2g) from the edges (margin 1/32) */
                        static const double fr[4] = { -0.25, 0.25, -1.0, 1.0 };
                        for (i = 0; i < 4; i++) {
                            double f = fabs(fr[i]) == 1.0 ? fr[i] * (0.5 - (g > 1 ? 0.5 / g : 0.0) - 1.0 / 32.0) : fr[i];
                            float zo = (float)((v + f) / 65535.0);
                            u32 ko;
                            if (zo < 0.0f || zo > 1.0f) continue;
                            ko = card(zo, sc, tr, rule, 0);
                            CHECK(z24_to16(ko, g) == v, "g %u rule %d: a draw at (%u%+g)/65535 stores %u, reads %u", g, rule, v, f, ko,
                                  z24_to16(ko, g));
                        }
                    }
                }
        }
        /* the lock: write then read, read then write */
        for (v = 0; v < 65536; v++) CHECK(z24_to16(z24_from16((u16)v, g), g) == v, "g %u: lock round trip %u", g, v);
        for (k = 0; k <= 65535u * g; k++) {
            u32 r = z24_from16(z24_to16(k, g), g);
            CHECK(r + g / 2 >= k && r <= k + g / 2 && r % g == 0, "g %u: %u reads back as %u", g, k, r);
        }
        /* a truncating read misses: a quarter step below the middle reads v - 1 for g > 1 */
        if (g > 1) {
            u32 miss = 0;
            z24_viewport(0.0f, 1.0f, g, Z24_NEAREST, 0.0, &sc, &tr, &zn, &zf);
            for (v = 1; v < 65536; v++)
                if (card((float)((v - 0.25) / 65535.0), sc, tr, Z24_NEAREST, 0) / g != v) miss++;
            CHECK(miss == 65535, "g %u: a truncating read misses %u of 65535 draws a quarter step low, want all", g, miss);
        }
    }

    /* every stored integer: to a depth and back, through a clear */
    for (gi = 0; gi < 3; gi++)
        for (k = 0; k <= 65535u * gs[gi]; k++) {
            float z = z24_to_d3d(k, gs[gi]);
            CHECK(z24_from_d3d(z, gs[gi]) == k, "g %u: %u -> %.9g -> %u", gs[gi], k, z, z24_from_d3d(z, gs[gi]));
            for (rule = 0; rule < 2; rule++)
                CHECK(store((double)z24_clear(z, gs[gi], rule) * Z24_N, rule) == k, "g %u rule %d: clear to stored %u", gs[gi], rule, k);
        }

    /* the edges: one float either side of every (k + 1/2) / (65535 g) */
    for (gi = 0; gi < 3; gi++) {
        u32 g = gs[gi];
        for (k = 0; k < 65535u * g; k++) {
            double e = (k + 0.5) / (65535.0 * g);
            float lo = (float)e, hi_ = lo;
            while ((double)lo * 65535.0 * g >= k + 0.5) lo = nextafterf(lo, -1.0f);
            hi_ = nextafterf(lo, 2.0f);
            CHECK(z24_from_d3d(lo, g) == k && z24_from_d3d(hi_, g) == k + 1, "g %u: edge %u: %u %u", g, k, z24_from_d3d(lo, g),
                  z24_from_d3d(hi_, g));
        }
        CHECK(z24_from_d3d(NAN, g) == 0 && z24_from_d3d(-0.5f, g) == 0 && z24_from_d3d(-0.0f, g) == 0, "g %u: NaN or below 0", g);
        CHECK(z24_from_d3d(1.5f, g) == 65535u * g && z24_from_d3d(INFINITY, g) == 65535u * g, "g %u: above 1", g);
        CHECK(z24_from_d3d(1e-30f, g) == 0, "g %u: tiny", g);
    }

    /* the far plane, cleared to 1.0: at 1 - 0.4/65535 a 16-bit buffer
     * stores 65535 (EQUAL passes), at 1 - 0.6/65535 65534 (LESS passes).
     * g = 1 does the same. Finer buffers tell 1 - 0.4/65535 from 1.0, so
     * EQUAL fails and LESS passes there, while the lock reads 65535. */
    for (gi = 0; gi < 3; gi++) {
        u32 g = gs[gi], far = 65535u * g;
        for (rule = 0; rule < 2; rule++) {
            u32 c, k4, k6;
            z24_viewport(0.0f, 1.0f, g, rule, 0.0, &sc, &tr, &zn, &zf);
            c = store((double)z24_clear(1.0f, g, rule) * Z24_N, rule);
            k4 = card(1.0f - 0.4f / 65535.0f, sc, tr, rule, 0);
            k6 = card(1.0f - 0.6f / 65535.0f, sc, tr, rule, 0);
            CHECK(c == far, "g %u rule %d: clear 1.0 stores %u", g, rule, c);
            CHECK(k4 == far - (u32)floor(0.4 * g + 0.5) && (g == 1) == (k4 == c), "g %u rule %d: 1 - 0.4/65535 stores %u", g, rule, k4);
            CHECK(k6 == far - (u32)floor(0.6 * g + 0.5) && k6 < c, "g %u rule %d: 1 - 0.6/65535 stores %u", g, rule, k6);
            /* at g = 4, 65534.4 lies within 1/8 of a step of its edge, so the lock reads 65535 there */
            CHECK(z24_to16(k4, g) == 65535 && z24_to16(k6, g) == (g == 4 ? 65535 : 65534), "g %u rule %d: the lock reads %u and %u", g, rule,
                  z24_to16(k4, g), z24_to16(k6, g));
        }
    }

    /* depths through a range other than 0..1 against round(65535 g z),
     * z = zmin + z_ndc (zmax - zmin), away from the edges by the float
     * error of the window depth: three roundings (scale, product, sum)
     * of half a float step each, 3/2 of 65535 g 2^-24 stored integers */
    {
        static const float rg[3][2] = { { 0.25f, 0.75f }, { 0.1f, 0.9f }, { 0.0f, 1.0f } };
        u32 r;
        for (gi = 0; gi < 3; gi++)
            for (r = 0; r < 3; r++)
                for (rule = 0; rule < 2; rule++) {
                    u32 near_edge = 0;
                    double margin = 1.5 * 65535.0 * gs[gi] / 16777216.0 + 1e-4;
                    z24_viewport(rg[r][0], rg[r][1], gs[gi], rule, 0.0, &sc, &tr, &zn, &zf);
                    for (i = 0; i < 200000; i++) {
                        float zndc = (float)(rnd() & 0xFFFFFF) / 16777215.0f;
                        double x = ((double)rg[r][0] + (double)zndc * ((double)rg[r][1] - (double)rg[r][0])) * 65535.0 * gs[gi];
                        double ph = x - floor(x);
                        u32 want = (u32)floor(x + 0.5);
                        if (fabs(ph - 0.5) < margin) {
                            near_edge++;
                            continue;
                        }
                        for (fused = 0; fused < 2; fused++)
                            CHECK(card(zndc, sc, tr, rule, fused) == want, "g %u range %g..%g rule %d fused %d: z_ndc %.9g stores %u want %u",
                                  gs[gi], rg[r][0], rg[r][1], rule, fused, zndc, card(zndc, sc, tr, rule, fused), want);
                    }
                    CHECK(near_edge < 200000 * 2 * margin * 1.25 + 50, "g %u: %u of 200000 skipped near an edge", gs[gi], near_edge);
                }
    }

    /* the words and the row converters */
    for (hi = 0; hi < 2; hi++)
        for (gi = 0; gi < 3; gi++) {
            static u32 src[400], words[400];
            static u16 d[400], snap[400], want[400], back16[400];
            static union { u32 w[400]; u16 h[800]; } inpl;
            u32 g = gs[gi];
            for (k = 0; k < 1u << 24; k += 1 + (rnd() & 0xFF)) {
                u32 w = z24_word(k, hi) | (hi ? rnd() & 0xFF : rnd() & 0xFF000000u);
                CHECK(z24_depth(w, hi) == k, "hi %d: the depth of %08x", hi, w);
            }
            for (v = 0; v < 65536; v++)
                CHECK(z24_depth(z24_word(z24_from16((u16)v, g), hi), hi) == v * g && (hi ? (z24_word(v * g, hi) & 0xFF) == 0
                                                                                          : (z24_word(v * g, hi) >> 24) == 0),
                      "hi %d g %u: the word of %u", hi, g, v);
            for (n = 0; n <= 300; n++)
                for (a = 0; a < 8; a++) {
                    for (i = 0; i < n; i++) {
                        u32 r = rnd(), kk;
                        switch (r & 3) {
                        case 0: kk = (r >> 8) % (65535u * g + 1); break;                 /* anything stored */
                        case 1: kk = ((r >> 8) & 0xFFFF) * g + g / 2 - ((r >> 7) & 1); break;   /* either side of a half */
                        case 2: kk = (r & 4) ? 65535u * g : 0; break;
                        default: kk = (r >> 8) & 0xFFFFFF; break;                        /* not from a draw: clamps */
                        }
                        src[a + i] = z24_word(kk, hi) | (hi ? rnd() & 0xFF : rnd() & 0xFF000000u);
                        want[i] = plain_to16(src[a + i], g, hi);
                    }
                    memset(d, 0xAB, sizeof d);
                    memset(snap, 0xCD, sizeof snap);
                    zconv24_to16(src + a, d + a, snap + (7 - a), n, g, hi);
                    for (i = 0; i < n; i++) {
                        CHECK(d[a + i] == want[i], "to16 hi %d g %u n %u align %u [%u]: %08x -> %04x want %04x", hi, g, n, a, i,
                              src[a + i], d[a + i], want[i]);
                        CHECK(snap[7 - a + i] == want[i], "to16 snapshot hi %d g %u n %u align %u [%u]", hi, g, n, a, i);
                    }
                    CHECK(d[a + n] == 0xABAB && (a == 0 || d[a - 1] == 0xABAB), "to16 wrote outside hi %d g %u n %u align %u", hi, g, n, a);
                    CHECK(snap[7 - a + n] == 0xCDCD, "to16 snapshot wrote outside hi %d g %u n %u", hi, g, n);
                    zconv24_to16(src + a, d + a, NULL, n, g, hi);
                    for (i = 0; i < n; i++) CHECK(d[a + i] == want[i], "to16 without snapshot hi %d g %u n %u", hi, g, n);

                    /* in place: the snapshot over the source's own words */
                    memcpy(inpl.w, src + a, n * 4);
                    for (i = n; i < 400; i++) inpl.w[i] = 0x77777777u;
                    zconv24_to16(inpl.w, d, inpl.h, n, g, hi);
                    for (i = 0; i < n; i++) {
                        CHECK(inpl.h[i] == want[i], "to16 in place hi %d g %u n %u [%u]: %04x want %04x", hi, g, n, i, inpl.h[i], want[i]);
                        CHECK(d[i] == want[i], "to16 in place, the twin, hi %d g %u n %u [%u]", hi, g, n, i);
                    }
                    for (i = n; i < 400; i++) CHECK(inpl.w[i] == 0x77777777u, "to16 in place wrote past the row hi %d n %u", hi, n);

                    /* back */
                    for (i = 0; i < n; i++) back16[a + i] = (u16)rnd();
                    if (n > 2) {
                        back16[a] = 0;
                        back16[a + n - 1] = 0xFFFF;
                    }
                    memset(words, 0xEE, sizeof words);
                    zconv24_from16(back16 + a, words + a, n, g, hi);
                    for (i = 0; i < n; i++)
                        CHECK(words[a + i] == z24_word((u32)back16[a + i] * g, hi), "from16 hi %d g %u n %u align %u [%u]: %04x -> %08x", hi,
                              g, n, a, i, back16[a + i], words[a + i]);
                    CHECK(words[a + n] == 0xEEEEEEEEu && (a == 0 || words[a - 1] == 0xEEEEEEEEu), "from16 wrote outside hi %d n %u", hi, n);
                    /* and through the lock read again */
                    zconv24_to16(words + a, d, NULL, n, g, hi);
                    for (i = 0; i < n; i++) CHECK(d[i] == back16[a + i], "from16 then to16 hi %d g %u [%u]", hi, g, i);
                }
        }

    if (fails) {
        printf("test_zconv24: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_zconv24: ok\n");
    return 0;
}
