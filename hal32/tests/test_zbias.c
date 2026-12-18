/* SPDX-License-Identifier: MIT */
/*
 * test_zbias.c - hal32/d3d/zbias.h: the polygon offset of D3DRS_ZBIAS.
 * Pins what emit_rs sends for every bias on both Z depths and every
 * interface: units of -n steps of the application's Z format in the
 * card's 2^-24 units, the clamp at 16, a slope factor of -n on DX7 and
 * DX8 contexts (interface 3 and 4) and none before DX7 (0 to 2), and
 * the offset's size against Motorhead's traced shadow (docs/software.md
 * "Motorhead").
 *
 * The 24-bit buffer for a 16-bit request (zbias_offset24, zbias_lean24,
 * with d3d/zconv24.h's viewport and a model of the card for both store
 * rules): ZBIAS n moves the stored value by n g, a decal over a blocker
 * m steps nearer shows as on a 16-bit buffer, the lean's translate bit
 * for bit, a test-only pass within u of its first pass always passes
 * LESSEQUAL and one 1/g + u or more behind never does (at g = 1: one
 * step plus u), the share between them, the study's table of 2.2, and
 * Half-Life's two passes with vertices 1 to 12 float steps apart: the
 * failures without the lean (about k g / 256) and none with it.
 */
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "d3d/zbias.h"
#include "d3d/zconv24.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static const u32 gs[3] = { 1, 4, 16 };

static u32 bits(float f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

/* the card as test_zconv24.c models it, plus a polygon offset of `off`
 * stored integers added before the conversion */
static u32 card(float z, float scale, float translate, int rule, int fused, double off)
{
    float w;
    double x;
    if (fused) w = fmaf(z, scale, translate);
    else {
        volatile float p = z * scale;
        w = p + translate;
    }
    x = (double)w * Z24_N + off;
    x = rule == Z24_TRUNC ? floor(x) : floor(x + 0.5);
    return x < 0.0 ? 0u : x > Z24_N ? 16777215u : (u32)x;
}

/* the share of positions where a test-only pass d steps behind its first
 * pass (at x1 = v + phase, written without lean) passes LESSEQUAL with a
 * lean of e/8; M phases, v spread over the depths */
static double share(u32 g, int rule, u32 e, double d, u32 m)
{
    float sc, tr0, trl, zn, zf;
    u32 j, pass = 0;
    z24_viewport(0.0f, 1.0f, g, rule, 0.0, &sc, &tr0, &zn, &zf);
    z24_viewport(0.0f, 1.0f, g, rule, zbias_lean24(e, g, ZBIAS_CMP_LESSEQUAL), &sc, &trl, &zn, &zf);
    for (j = 0; j < m; j++) {
        double x1 = 1000.0 + (double)((j * 7919u) % 63000u) + ((double)j + 0.5) / m;
        u32 k1 = card((float)(x1 / 65535.0), sc, tr0, rule, 0, 0.0);
        u32 k2 = card((float)((x1 + d) / 65535.0), sc, trl, rule, 0, 0.0);
        pass += k2 <= k1;
    }
    return (double)pass / m;
}

static void z24_part(void)
{
    u32 gi, n, i, upi, e, v, m;
    int rule, fused;
    float f, u, sc, tr, zn, zf;

    /* ZBIAS n: n g stored integers in units of 1 or 1/2 integer, no slope */
    for (gi = 0; gi < 3; gi++)
        for (upi = 1; upi <= 2; upi++) {
            f = u = 99.0f;
            CHECK(!zbias_offset24(0, gs[gi], upi, &f, &u) && f == 0.0f && u == 0.0f, "Z24 ZBIAS 0, g %u upi %u", gs[gi], upi);
            for (n = 1; n <= 40; n++) {
                u32 c = n > 16 ? 16 : n;
                f = u = 99.0f;
                CHECK(zbias_offset24(n, gs[gi], upi, &f, &u) && f == 0.0f && u == -(float)(c * gs[gi] * upi),
                      "Z24 ZBIAS %u, g %u upi %u: factor %g units %g", n, gs[gi], upi, f, u);
            }
        }

    /* through the card: the stored value moves by exactly n g at every
     * depth, and a decal at step k with ZBIAS n over a blocker m steps
     * nearer shows under LESSEQUAL for m <= n, under LESS for m < n */
    for (gi = 0; gi < 3; gi++)
        for (rule = 0; rule < 2; rule++)
            for (upi = 1; upi <= 2; upi++) {
                u32 g = gs[gi];
                z24_viewport(0.0f, 1.0f, g, rule, 0.0, &sc, &tr, &zn, &zf);
                for (n = 0; n <= 16; n++) {
                    zbias_offset24(n, g, upi, &f, &u);
                    for (i = 0; i < 4000; i++) {
                        double x = 20.0 + (double)i * 16.37;                    /* steps, any phase */
                        float z = (float)(x / 65535.0);
                        u32 k0 = card(z, sc, tr, rule, 0, 0.0), kb = card(z, sc, tr, rule, 0, (double)u / upi);
                        CHECK(kb == k0 - n * g, "Z24 ZBIAS %u g %u rule %d upi %u at %g steps: %u, want %u", n, g, rule, upi, x, kb, k0 - n * g);
                    }
                    for (m = 0; m <= n + 2 && m < 20; m++) {
                        v = 30000;
                        {
                            u32 blk = card((float)((double)(v - m) / 65535.0), sc, tr, rule, 0, 0.0);
                            u32 dec = card((float)((double)v / 65535.0), sc, tr, rule, 0, (double)u / upi);
                            CHECK((dec <= blk) == (m <= n) && (dec < blk) == (m + 1 <= n), "Z24 decal ZBIAS %u over a blocker %u nearer, g %u", n,
                                  m, g);
                        }
                    }
                }
            }

    /* the lean: toward the passing side under LESSEQUAL and GREATEREQUAL
     * only, and the translate bit for bit (exact rational arithmetic) */
    {
        static const u32 want[3][2][3] = {
            { { 0xb2000001, 0xb2800001, 0xb3000001 }, { 0x32c00001, 0x32800001, 0x00000000 } },
            { { 0xb3000001, 0xb3800001, 0xb4000001 }, { 0x00000000, 0xb3000001, 0xb3c00001 } },
            { { 0xb4000001, 0xb4800001, 0xb5000001 }, { 0xb3c00001, 0xb4600001, 0xb4f00001 } },
        };
        static const u32 es[3] = { 1, 2, 4 };
        for (gi = 0; gi < 3; gi++)
            for (i = 0; i < 3; i++) {
                double l = zbias_lean24(es[i], gs[gi], ZBIAS_CMP_LESSEQUAL);
                u32 fn;
                CHECK(l == -(double)es[i] * gs[gi] / 8.0 / 16777215.0 && zbias_lean24(es[i], gs[gi], ZBIAS_CMP_GREATEREQUAL) == -l,
                      "Z24 lean %u/8 g %u: %g", es[i], gs[gi], l);
                for (fn = 0; fn <= 9; fn++)
                    if (fn != ZBIAS_CMP_LESSEQUAL && fn != ZBIAS_CMP_GREATEREQUAL)
                        CHECK(zbias_lean24(es[i], gs[gi], fn) == 0.0, "Z24 lean under D3DCMP %u", fn);
                for (rule = 0; rule < 2; rule++) {
                    float sc0, tr0, zn0, zf0;
                    z24_viewport(0.0f, 1.0f, gs[gi], rule, 0.0, &sc0, &tr0, &zn0, &zf0);
                    z24_viewport(0.0f, 1.0f, gs[gi], rule, l, &sc, &tr, &zn, &zf);
                    CHECK(bits(tr) == want[gi][rule][i] && sc == sc0 && zn == zn0 && zf == zf0,
                          "Z24 lean %u/8 g %u rule %d: translate %08x, want %08x", es[i], gs[gi], rule, bits(tr), want[gi][rule][i]);
                }
            }
    }

    /* the bounds of 2.2: a test-only pass d steps behind passes LESSEQUAL
     * always for d <= u and never for d >= u + 1/g (margin 1/64 step);
     * mirrored under GREATEREQUAL */
    for (gi = 0; gi < 3; gi++)
        for (rule = 0; rule < 2; rule++)
            for (e = 0; e <= 4; e++) {
                u32 g = gs[gi];
                double uu = e / 8.0, mg = 1.0 / 64.0;
                double ds[6];
                float sc0, tr0, trl, trg;
                u32 bad[6] = { 0, 0, 0, 0, 0, 0 }, di;
                ds[0] = 0.0; ds[1] = uu / 2; ds[2] = uu - mg;
                ds[3] = uu + 1.0 / g + mg; ds[4] = 1.0 + uu + mg; ds[5] = 1.5 + uu;
                z24_viewport(0.0f, 1.0f, g, rule, 0.0, &sc0, &tr0, &zn, &zf);
                z24_viewport(0.0f, 1.0f, g, rule, zbias_lean24(e, g, ZBIAS_CMP_LESSEQUAL), &sc, &trl, &zn, &zf);
                z24_viewport(0.0f, 1.0f, g, rule, zbias_lean24(e, g, ZBIAS_CMP_GREATEREQUAL), &sc, &trg, &zn, &zf);
                for (di = 0; di < 6; di++) {
                    if (ds[di] < 0.0) continue;
                    for (fused = 0; fused < 2; fused++)
                        for (i = 0; i < 20000; i++) {
                            double x1 = 100.0 + (double)((i * 7919u) % 65000u) + (i % 997) / 997.0 * (1.0 - 1e-9);
                            u32 k1 = card((float)(x1 / 65535.0), sc0, tr0, rule, fused, 0.0);
                            u32 kl = card((float)((x1 + ds[di]) / 65535.0), sc0, trl, rule, fused, 0.0);
                            u32 kg = card((float)((x1 - ds[di]) / 65535.0), sc0, trg, rule, fused, 0.0);
                            int want = di < 3;
                            if ((kl <= k1) != want || (kg >= k1) != want) bad[di]++;
                        }
                    CHECK(bad[di] == 0, "Z24 g %u rule %d lean %u/8: %u positions %s at %g steps behind", g, rule, e, bad[di],
                          di < 3 ? "fail" : "pass", ds[di]);
                }
            }

    /* the share in between, 1 - g (d - u), and the table of 2.2 at g = 1 */
    {
        static const double d[10] = { 0, 1.0 / 256, 1.0 / 64, 0.1, 0.25, 0.5, 1.0, 1.125, 1.25, 1.5 };
        static const double tab[4][10] = {
            { 1, .996, .984, .90, .75, .50, 0, 0, 0, 0 },
            { 1, 1, 1, 1, .875, .625, .125, 0, 0, 0 },
            { 1, 1, 1, 1, 1, .75, .25, .125, 0, 0 },
            { 1, 1, 1, 1, 1, 1, .50, .375, .25, 0 },
        };
        static const u32 es4[4] = { 0, 1, 2, 4 };
        u32 r, c;
        for (r = 0; r < 4; r++)
            for (c = 0; c < 10; c++)
                for (rule = 0; rule < 2; rule++) {
                    double p = share(1, rule, es4[r], d[c], 4096);
                    CHECK(fabs(p - tab[r][c]) < 0.003, "Z24 table 2.2, u %u/8, d %g, rule %d: %.4f, want %.3f", es4[r], d[c], rule, p, tab[r][c]);
                }
        for (gi = 1; gi < 3; gi++)
            for (r = 0; r < 4; r++)
                for (c = 0; c < 10; c++) {
                    double w = 1.0 - gs[gi] * (d[c] - es4[r] / 8.0);
                    double p = share(gs[gi], Z24_NEAREST, es4[r], d[c], 4096);
                    w = w < 0.0 ? 0.0 : w > 1.0 ? 1.0 : w;
                    /* 0.01: at g = 16 one float step of z in [0.5, 1) is 1/16 of a stored integer */
                    CHECK(fabs(p - w) < 0.01, "Z24 g %u, u %u/8, d %g: %.4f, want %.4f", gs[gi], es4[r], d[c], p, w);
                }
    }

    /* Half-Life's two passes: the second pass's z k float steps (ulps)
     * above the first's, at depths 0.92 and 0.99, where one ulp is 1/256
     * of a step. LESSEQUAL fails at about k g / 256 of the pixels without
     * a lean (the 186 of 48326 measured are 1/256), at none with u = 1/8
     * or more. */
    {
        static const u32 ks[4] = { 1, 2, 4, 12 };
        static const u32 es4[4] = { 0, 1, 2, 4 };
        static const float starts[2] = { 0.92f, 0.99f };
        u32 ki, r, s, cnt = 1u << 17;
        printf("test_zbias: Z24 two passes k ulps apart, LESSEQUAL failures in %u pixels (g; u = 0, 1/8, 1/4, 1/2):\n", 2 * cnt);
        for (gi = 0; gi < 3; gi++)
            for (ki = 0; ki < 4; ki++) {
                u32 fl[4] = { 0, 0, 0, 0 };
                for (rule = 0; rule < 2; rule++)
                    for (r = 0; r < 4; r++) {
                        float sc0, tr0, trl;
                        u32 fails_ = 0;
                        z24_viewport(0.0f, 1.0f, gs[gi], rule, 0.0, &sc0, &tr0, &zn, &zf);
                        z24_viewport(0.0f, 1.0f, gs[gi], rule, zbias_lean24(es4[r], gs[gi], ZBIAS_CMP_LESSEQUAL), &sc, &trl, &zn, &zf);
                        for (s = 0; s < 2; s++)
                            for (fused = 0; fused < 2; fused++) {
                                float z1 = starts[s];
                                for (i = 0; i < cnt / 2; i++) {
                                    float z2 = z1;
                                    u32 j;
                                    for (j = 0; j < ks[ki]; j++) z2 = nextafterf(z2, 2.0f);
                                    fails_ += card(z2, sc0, trl, rule, fused, 0.0) > card(z1, sc0, tr0, rule, fused, 0.0);
                                    z1 = nextafterf(z1, 2.0f);
                                }
                            }
                        if (r == 0) {
                            double want = ks[ki] * gs[gi] * 65535.0 / 16777216.0;
                            double got = (double)fails_ / (2 * cnt);
                            CHECK(fabs(got - want) < want * 0.05 + 0.0005, "Z24 g %u rule %d, %u ulps, no lean: %.4f of pixels fail, want %.4f",
                                  gs[gi], rule, ks[ki], got, want);
                        } else
                            CHECK(fails_ == 0, "Z24 g %u rule %d, %u ulps, lean %u/8: %u pixels fail", gs[gi], rule, ks[ki], es4[r], fails_);
                        if (rule == Z24_NEAREST) fl[r] = fails_;
                    }
                printf("  g %2u, %2u ulps: %6u (%.2f %%) %u %u %u\n", gs[gi], ks[ki], fl[0], 100.0 * fl[0] / (2 * cnt), fl[1], fl[2], fl[3]);
            }
    }
}

int main(void)
{
    static const u32 bpps[3] = { 16, 24, 32 };
    u32 n, b, i;
    float f, u;

    for (i = 0; i <= 4; i++) {
        int slope = i >= 3;             /* DX7 and DX8 */
        for (b = 0; b < 3; b++) {
            float step = bpps[b] == 16 ? 256.0f : 1.0f;     /* one Z step in 2^-24 units */
            f = u = 99.0f;
            CHECK(!zbias_offset(0, bpps[b], i, &f, &u), "ZBIAS 0 on %u bits, interface %u: enabled", bpps[b], i);
            CHECK(f == 0.0f && u == 0.0f, "ZBIAS 0 on %u bits, interface %u: factor %g units %g", bpps[b], i, f, u);
            for (n = 1; n <= 40; n++) {
                u32 c = n > 16 ? 16 : n;
                float wf = slope ? -(float)c : 0.0f;
                f = u = 99.0f;
                CHECK(zbias_offset(n, bpps[b], i, &f, &u), "ZBIAS %u on %u bits, interface %u: not enabled", n, bpps[b], i);
                CHECK(f == wf, "ZBIAS %u on %u bits, interface %u: factor %g, want %g", n, bpps[b], i, f, wf);
                CHECK(u == -(float)c * step, "ZBIAS %u on %u bits, interface %u: units %g, want %g", n, bpps[b], i, u,
                      -(float)c * step);
            }
            f = u = 99.0f;
            CHECK(zbias_offset(0xFFFFFFFFu, bpps[b], i, &f, &u) && f == (slope ? -16.0f : 0.0f) && u == -16.0f * step,
                  "ZBIAS ~0 on %u bits, interface %u: %g %g", bpps[b], i, f, u);
        }
    }

    /* Motorhead's shadow in the view from ahead, through
     * IDirect3DDevice2 (interface 1): ZBIAS 16 on a 16-bit buffer, the
     * quad's depth slope 2e-4 a row, the car 0.98757 to 0.98840. The
     * offset factor * slope + units * 2^-24 stays below the car's depth
     * range. The same draw through DX7 moves by 3.4e-3, over the car. */
    zbias_offset(16, 16, 1, &f, &u);
    {
        float off = -(f * 2.0e-4f + u * (1.0f / 16777216.0f));
        CHECK(off > 2.4e-4f && off < 2.5e-4f, "Motorhead's shadow moves by %g, want 16 D16 steps (2.44e-4)", off);
        CHECK(off < 0.98840f - 0.98757f, "the shadow's offset %g covers the car's depth range", off);
    }
    zbias_offset(16, 16, 3, &f, &u);
    {
        float off = -(f * 2.0e-4f + u * (1.0f / 16777216.0f));
        CHECK(off > 3.4e-3f && off < 3.5e-3f, "the same shadow through DX7 moves by %g, want 3.44e-3", off);
    }

    z24_part();

    if (fails) {
        printf("test_zbias: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_zbias: ok\n");
    return 0;
}
