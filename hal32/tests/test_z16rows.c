/* SPDX-License-Identifier: MIT */
/*
 * test_z16rows.c - d3dtest legacy's 16-bit Z scenes (tools/win98/d3dtest
 * z16rows.h) on a model of the HAL's scaled 24-bit buffer for a 16-bit Z
 * buffer in a pre-DX7 context (hal32/design.md 14, "The 24-bit buffer"):
 * d3d/zconv24.h's viewport, clears and lock, d3d/zbias.h's ZBIAS and
 * lean, and the card as shader-gpu z24 measured it (docs/hw/3d.md "The
 * scaled 24-bit Z buffer": window depth in float, the stored integer
 * round(w (2^24 - 1)), DEPTH_RANGE discards outside it), at g = 4 with a
 * lean of 1/8 of a step. Every row must come out as the scene expects.
 */
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "d3d/zbias.h"
#include "d3d/zconv24.h"
#include "../../tools/win98/d3dtest/z16rows.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 40) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

#define G 4u
#define LEAN 1u

static int cmp_d(double a, double b, unsigned f)  /* the new value a against the stored b */
{
    switch (f) {
    case Z16_LESS: return a < b;
    case Z16_EQUAL: return a == b;
    case Z16_LESSEQ: return a <= b;
    case Z16_GREATEREQ: return a >= b;
    default: return 1;
    }
}

/* a draw at z (XYZRHW, the viewport 0..1) with a lean: the stored integer,
 * or -1 where DEPTH_RANGE discards it */
static double z24_draw(float z, double lean)
{
    float sc, tr, zn, zf;
    volatile float p;
    float w;
    z24_viewport(0.0f, 1.0f, G, Z24_NEAREST, lean, &sc, &tr, &zn, &zf);
    if (lean < 0.0) zn = (float)((double)zn + lean);
    if (lean > 0.0) zf = (float)((double)zf + lean);
    p = z * sc;
    w = p + tr;
    if (w < zn || w > zf) return -1.0;
    return floor((double)w * Z24_N + 0.5);
}

static double z24_lean(unsigned func, int modulate)
{
    return modulate ? zbias_lean24(LEAN, G, func) : 0.0;
}

static int z24_row(const Z16ROW *r, double base)
{
    double s1 = r->q1 == Z16_Q ? (double)z24_from_d3d(1.0f, G) : z24_draw((float)((base + r->q1) / Z16_Q), 0.0);
    double s2 = z24_draw((float)((base + r->q2) / Z16_Q), z24_lean(r->func, r->modulate));
    return s2 >= 0.0 && cmp_d(s2, s1, r->func);
}

int main(void)
{
    unsigned i, j;
    for (i = 0; i < Z16_EDGE_ROWS; i++) {
        CHECK(z24_row(&z16_edge[i], Z16_EDGE_BASE) == (int)z16_edge[i].shown, "edge row %u: %s", i,
              z16_edge[i].shown ? "hidden" : "shown");
    }
    CHECK(z24_draw((float)(Z16_FAR_BASE / Z16_Q), 0.0) == (double)z24_from_d3d(1.0f, G), "far base");
    for (i = 0; i < Z16_FAR_ROWS; i++)
        CHECK(z24_row(&z16_far[i], 0.0) == (int)z16_far[i].shown, "far row %u", i);
    /* ZBIAS: base at q, blocker m4 q nearer, decal with ZBIAS n at q */
    for (i = 0; i < Z16_BIAS_Z; i++)
        for (j = 0; j < Z16_BIAS_COLS; j++) {
            const Z16BIAS *b = &z16_bias[j];
            float z = (float)(z16_bias_q[i] / Z16_Q), zb = (float)((z16_bias_q[i] - b->m4) / Z16_Q), f24, u24;
            double blk = z24_draw(zb, 0.0), dec;
            zbias_offset24(b->n, G, 1, &f24, &u24);
            dec = z24_draw(z, 0.0) + u24;
            CHECK((dec <= blk) == (int)b->shown, "ZBIAS row %u col %u", i, j);
        }
    /* the Z lock: written v, a draw at v / 65535 under EQUAL and LESS */
    for (i = 0; i < Z16_LOCK_COLS; i++) {
        u16 v = (u16)z16_lock_v[i];
        float z = (float)((double)v / 65535.0), zr = (float)(((double)v + z16_lock_f[i]) / 65535.0);
        double k = (double)z24_from16(v, G), d = z24_draw(z, 0.0);
        CHECK(d == k, "lock write %u, then EQUAL", v);
        CHECK(!(d < k), "lock write %u, then LESS", v);
        CHECK(z24_to16((u32)z24_draw(zr, 0.0), G) == z16_lock_read[i], "draw at %u + %.1f, lock read", v,
              z16_lock_f[i]);
    }
    for (i = 0; i < Z16_FILLS; i++) {
        u16 v = (u16)z16_fill_v[i];
        float z = (float)z16_fill_z(v);
        CHECK(z24_draw(z, 0.0) == (double)z24_from16(v, G), "depth fill %04x, then EQUAL", v);
    }
    /* a clear between two 16-bit steps (lscene_zclear): a draw at the
     * cleared depth compares equal */
    CHECK(z24_draw(0.3f, 0.0) == (double)z24_from_d3d(0.3f, G), "clear 0.3, then EQUAL");
    if (fails) {
        printf("test_z16rows: %d failures\n", fails);
        return 1;
    }
    printf("test_z16rows: ok (%u edge, %u far, %u ZBIAS, %u lock, %u fill rows on the 24-bit buffer)\n", Z16_EDGE_ROWS,
           Z16_FAR_ROWS, Z16_BIAS_Z * Z16_BIAS_COLS, Z16_LOCK_COLS, Z16_FILLS);
    return 0;
}
