/* SPDX-License-Identifier: MIT */
/*
 * dxtref.c - see dxtref.h. The appendix's decode and the card's, side by
 * side; nothing here is shared with gl/dxtc.c.
 */
#include "dxtref.h"

static unsigned get16(const unsigned char *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

/* the appendix: (w0 a + w1 b) / (w0 + w1) of components a, b out of max
 * (31, 63 or 255), as the nearest byte of 255 times it */
static int spec_mix(int w0, int a, int w1, int b, int max)
{
    long num = 255L * (w0 * a + w1 * b), den = (long)(w0 + w1) * max;
    return (int)((2 * num + den) / (2 * den));
}

static int expand5(int v) { return v << 3 | v >> 2; }
static int expand6(int v) { return v << 2 | v >> 4; }

/* the colour block at p: 16 RGB triples into rgba (alpha untouched);
 * four: the block decodes in four-colour mode whatever c0 and c1 (DXT3,
 * DXT5); returns a mask of the texels with index 3 in three-colour mode */
static unsigned colour_block(int card, int four, const unsigned char *p, unsigned char *rgba)
{
    unsigned c0 = get16(p), c1 = get16(p + 2);
    unsigned long bits = (unsigned long)p[4] | (unsigned long)p[5] << 8 | (unsigned long)p[6] << 16 |
                         (unsigned long)p[7] << 24;
    int r0 = (int)(c0 >> 11), g0 = (int)(c0 >> 5 & 63), b0 = (int)(c0 & 31);
    int r1 = (int)(c1 >> 11), g1 = (int)(c1 >> 5 & 63), b1 = (int)(c1 & 31);
    int pal[4][3], three = !four && c0 <= c1, k;
    unsigned black = 0;
    if (card) {                         /* the endpoints by bit replication (docs/hw/3d.md "Formats") */
        pal[0][0] = expand5(r0), pal[0][1] = expand6(g0), pal[0][2] = expand5(b0);
        pal[1][0] = expand5(r1), pal[1][1] = expand6(g1), pal[1][2] = expand5(b1);
    } else {                            /* c / 31, c / 63 to the nearest byte: within 1 of the replication */
        pal[0][0] = spec_mix(1, r0, 0, 0, 31), pal[0][1] = spec_mix(1, g0, 0, 0, 63), pal[0][2] = spec_mix(1, b0, 0, 0, 31);
        pal[1][0] = spec_mix(1, r1, 0, 0, 31), pal[1][1] = spec_mix(1, g1, 0, 0, 63), pal[1][2] = spec_mix(1, b1, 0, 0, 31);
    }
    if (card) {
        /* docs/hw/3d.md "Formats": red and blue from the 5-bit values, green
         * from the 8-bit expansions with d = G1 - G0, C division */
        int G0 = pal[0][1], G1 = pal[1][1], d = G1 - G0;
        if (!three) {
            pal[2][0] = (2 * r0 + r1) * 22 / 8;
            pal[2][1] = (256 * G0 + d / 4 + 128 + 80 * d) / 256;
            pal[2][2] = (2 * b0 + b1) * 22 / 8;
            pal[3][0] = (2 * r1 + r0) * 22 / 8;
            pal[3][1] = (256 * G1 - d / 4 + 128 - 80 * d) / 256;
            pal[3][2] = (2 * b1 + b0) * 22 / 8;
        } else {
            pal[2][0] = (r0 + r1) * 33 / 8;
            pal[2][1] = (256 * G0 + d / 4 + 128 + 128 * d) / 256;
            pal[2][2] = (b0 + b1) * 33 / 8;
            pal[3][0] = pal[3][1] = pal[3][2] = 0;
        }
    } else if (!three) {
        pal[2][0] = spec_mix(2, r0, 1, r1, 31), pal[2][1] = spec_mix(2, g0, 1, g1, 63), pal[2][2] = spec_mix(2, b0, 1, b1, 31);
        pal[3][0] = spec_mix(1, r0, 2, r1, 31), pal[3][1] = spec_mix(1, g0, 2, g1, 63), pal[3][2] = spec_mix(1, b0, 2, b1, 31);
    } else {
        pal[2][0] = spec_mix(1, r0, 1, r1, 31), pal[2][1] = spec_mix(1, g0, 1, g1, 63), pal[2][2] = spec_mix(1, b0, 1, b1, 31);
        pal[3][0] = pal[3][1] = pal[3][2] = 0;
    }
    for (k = 0; k < 16; k++) {
        int i = (int)(bits >> (2 * k) & 3);
        rgba[4 * k] = (unsigned char)pal[i][0];
        rgba[4 * k + 1] = (unsigned char)pal[i][1];
        rgba[4 * k + 2] = (unsigned char)pal[i][2];
        if (three && i == 3) black |= 1u << k;
    }
    return black;
}

/* The card's interpolated DXT5 alpha of index i (docs/hw/3d.md "Formats",
 * measured over every endpoint pair and index by gl-gpu gdxt, the plan's
 * T2, 2026-11-23): from the endpoint nearer the index a step of s units
 * towards the other, s 1, 2 or 4, a unit (u + 1/4) / 512 of their
 * difference with u 72 (eight values) or 96 (six values), rounded half up
 * at 512 / s: (2^(9 - sh) near + u e + floor(e / 4) + 2^(8 - sh)) >> (9 -
 * sh), e = far - near, s = 2^sh */
static int card_alpha(int a0, int a1, int i)
{
    /* the index's near endpoint (0: a0, 1: a1) and shift, eight then six values */
    static const signed char near8[8] = { 0, 0, 0, 0, 1, 0, 1, 1 }, sh8[8] = { 0, 0, 0, 1, 2, 2, 1, 0 };
    static const signed char near6[8] = { 0, 0, 0, 0, 1, 1, 0, 0 }, sh6[8] = { 0, 0, 0, 1, 1, 0, 0, 0 };
    int eight = a0 > a1, nr = eight ? near8[i] : near6[i], sh = eight ? sh8[i] : sh6[i], u = eight ? 72 : 96;
    int p = nr ? a1 : a0, e = (nr ? a0 : a1) - p, q4 = e >= 0 ? e / 4 : -((-e + 3) / 4);
    return (p * (1 << (9 - sh)) + u * e + q4 + (1 << (8 - sh))) >> (9 - sh);
}

/* DXT5's alpha block at p into the 16 alphas of rgba */
static void dxt5_alpha(int card, const unsigned char *p, unsigned char *rgba)
{
    int a0 = p[0], a1 = p[1], pal[8], i, k;
    pal[0] = a0;
    pal[1] = a1;
    if (a0 > a1) {
        for (i = 2; i < 8; i++) pal[i] = card ? card_alpha(a0, a1, i) : spec_mix(8 - i, a0, i - 1, a1, 255);
    } else {
        for (i = 2; i < 6; i++) pal[i] = card ? card_alpha(a0, a1, i) : spec_mix(6 - i, a0, i - 1, a1, 255);
        pal[6] = 0;
        pal[7] = 255;
    }
    for (k = 0; k < 16; k++) {
        int bit = 3 * k, v = 0, b;
        for (b = 0; b < 3; b++, bit++) v |= (p[2 + bit / 8] >> (bit % 8) & 1) << b;
        rgba[4 * k + 3] = (unsigned char)pal[v];
    }
}

unsigned dxtref_block_bytes(int fmt)
{
    return fmt == DXTREF_DXT3 || fmt == DXTREF_DXT5 ? 16u : 8u;
}

unsigned dxtref_image_bytes(int fmt, int w, int h)
{
    return (unsigned)((w + 3) / 4) * (unsigned)((h + 3) / 4) * dxtref_block_bytes(fmt);
}

void dxtref_block(int fmt, int card, const unsigned char *block, unsigned char rgba[64])
{
    int k;
    if (fmt == DXTREF_DXT1_RGB || fmt == DXTREF_DXT1) {
        unsigned black = colour_block(card, 0, block, rgba);
        for (k = 0; k < 16; k++) rgba[4 * k + 3] = (unsigned char)(fmt == DXTREF_DXT1 && (black >> k & 1) ? 0 : 255);
        return;
    }
    (void)colour_block(card, 1, block + 8, rgba);
    if (fmt == DXTREF_DXT3) {
        for (k = 0; k < 16; k++) rgba[4 * k + 3] = (unsigned char)((block[k / 2] >> (4 * (k & 1)) & 15) * 17);
        return;
    }
    dxt5_alpha(card, block, rgba);
}

void dxtref_texel(int fmt, int card, const unsigned char *image, int w, int x, int y, unsigned char rgba[4])
{
    unsigned char t[64];
    unsigned bpr = (unsigned)((w + 3) / 4), k;
    const unsigned char *b = image + dxtref_block_bytes(fmt) * (bpr * (unsigned)(y / 4) + (unsigned)(x / 4));
    dxtref_block(fmt, card, b, t);
    for (k = 0; k < 4; k++) rgba[k] = t[4 * (4 * (y % 4) + x % 4) + k];
}
