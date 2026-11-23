/* SPDX-License-Identifier: MIT */
/* test_gl_dxtref.c - the tests' S3TC reference decoder (gl/tests/dxtref.c,
 * docs/history/plans/s3tc-plan.md 3.8) on the cases docs/hw/3d.md "Formats" and
 * the extension's appendix give: the endpoints, the white/black thirds
 * (green 0xaf/0x50 on the card, 0xaa/0x55 by the appendix), the
 * three-colour mode and its index 3 in RGB and RGBA DXT1, DXT3's 4-bit
 * alpha, DXT5's eight- and six-value modes, the block addressing of an
 * image. The codec's own test (test_gl_dxtc, the plan's WP1) judges
 * gl/dxtc.c against this. */
#include "gltest.h"
#include "dxtref.h"

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

/* a DXT1 colour block of endpoints c0, c1 whose texel k has index idx[k] */
static void colour(unsigned char *b, unsigned c0, unsigned c1, const int *idx)
{
    unsigned long bits = 0;
    int k;
    for (k = 0; k < 16; k++) bits |= (unsigned long)(idx[k] & 3) << (2 * k);
    put16(b, c0);
    put16(b + 2, c1);
    b[4] = (unsigned char)bits, b[5] = (unsigned char)(bits >> 8), b[6] = (unsigned char)(bits >> 16);
    b[7] = (unsigned char)(bits >> 24);
}

static int texel_is(const unsigned char *t, int k, int r, int g, int b, int a)
{
    return t[4 * k] == r && t[4 * k + 1] == g && t[4 * k + 2] == b && t[4 * k + 3] == a;
}

int main(void)
{
    static const int ramp[16] = { 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3 };
    unsigned char b[16], t[64], img[4 * 16], px[4];
    int card, k, i;
    CHECK(dxtref_block_bytes(DXTREF_DXT1_RGB) == 8 && dxtref_block_bytes(DXTREF_DXT1) == 8 &&
          dxtref_block_bytes(DXTREF_DXT3) == 16 && dxtref_block_bytes(DXTREF_DXT5) == 16);
    CHECK(dxtref_image_bytes(DXTREF_DXT1, 1, 1) == 8 && dxtref_image_bytes(DXTREF_DXT5, 2, 2) == 16 &&
          dxtref_image_bytes(DXTREF_DXT1, 70, 50) == 18u * 13u * 8u && dxtref_image_bytes(DXTREF_DXT3, 64, 4) == 256);

    /* white over black, four colours: the endpoints by bit replication, the
     * thirds as docs/hw/3d.md measured them (red and blue 0xaa/0x55 both
     * ways, green 0xaf/0x50 on the card) and as the appendix gives them */
    colour(b, 0xFFFF, 0x0000, ramp);
    for (card = 0; card < 2; card++) {
        dxtref_block(DXTREF_DXT1_RGB, card, b, t);
        CHECK(texel_is(t, 0, 255, 255, 255, 255) && texel_is(t, 1, 0, 0, 0, 255));
        if (card) {
            CHECKF(texel_is(t, 2, 0xaa, 0xaf, 0xaa, 255) && texel_is(t, 3, 0x55, 0x50, 0x55, 255), "%02x %02x %02x / %02x",
                   t[8], t[9], t[10], t[13]);
        } else {
            CHECK(texel_is(t, 2, 0xaa, 0xaa, 0xaa, 255) && texel_is(t, 3, 0x55, 0x55, 0x55, 255));
        }
        for (k = 4; k < 16; k++) CHECK(!memcmp(t + 4 * k, t + 4 * (k & 3), 4));
    }
    /* the endpoints of every 5- and 6-bit value: bit replication on the
     * card, the appendix's 255 c / 31 and 255 c / 63 to the nearest byte
     * (within 1 of it: 3 is 24 and 25) */
    for (i = 0; i < 64; i++) {
        unsigned c0 = (unsigned)(i & 31) << 11 | (unsigned)i << 5 | (unsigned)(31 - (i & 31));
        int z[16] = { 0 };
        colour(b, c0, 0, z);
        for (card = 0; card < 2; card++) {
            int r = i & 31, bl = 31 - (i & 31);
            dxtref_block(DXTREF_DXT1, card, b, t);
            if (card)
                CHECKF(t[0] == (r << 3 | r >> 2) && t[1] == (i << 2 | i >> 4) && t[2] == (bl << 3 | bl >> 2) && t[3] == 255,
                       "endpoint %d", i);
            else
                CHECKF(t[0] == (255 * r * 2 + 31) / 62 && t[1] == (255 * i * 2 + 63) / 126 &&
                       t[2] == (255 * bl * 2 + 31) / 62 && t[3] == 255, "endpoint %d", i);
        }
    }
    /* three colours (c0 <= c1): the mid point and index 3 black, opaque in
     * RGB DXT1 and transparent in RGBA DXT1 */
    colour(b, 0x0000, 0xFFFF, ramp);
    for (card = 0; card < 2; card++) {
        dxtref_block(DXTREF_DXT1_RGB, card, b, t);
        CHECKF(texel_is(t, 2, card ? 127 : 128, 128, card ? 127 : 128, 255), "mid %d %d %d", t[8], t[9], t[10]);
        CHECK(texel_is(t, 3, 0, 0, 0, 255) && texel_is(t, 0, 0, 0, 0, 255) && texel_is(t, 1, 255, 255, 255, 255));
        dxtref_block(DXTREF_DXT1, card, b, t);
        CHECK(texel_is(t, 3, 0, 0, 0, 0) && texel_is(t, 2, card ? 127 : 128, 128, card ? 127 : 128, 255) &&
              texel_is(t, 1, 255, 255, 255, 255));
    }
    /* equal endpoints are three-colour mode (c0 <= c1) */
    colour(b, 0x8410, 0x8410, ramp);
    dxtref_block(DXTREF_DXT1, 1, b, t);
    CHECK(t[15] == 0 && t[3] == 255 && t[0] == t[8] && t[1] == t[9]);

    /* DXT3: texel k's nibble k, alpha * 17; the colour block four-colour even
     * with c0 <= c1 (the appendix; Direct3D's rule until the plan's T3) */
    for (k = 0; k < 8; k++) b[k] = (unsigned char)((2 * k) | (2 * k + 1) << 4);
    colour(b + 8, 0x0000, 0xFFFF, ramp);
    for (card = 0; card < 2; card++) {
        dxtref_block(DXTREF_DXT3, card, b, t);
        for (k = 0; k < 16; k++) CHECKF(t[4 * k + 3] == k * 17, "DXT3 alpha %d: %d", k, t[4 * k + 3]);
        CHECK(texel_is(t, 3, card ? 0xaa : 0xaa, card ? 0xaf : 0xaa, 0xaa, 3 * 17));      /* (c0 + 2 c1) / 3, not black */
        CHECK(texel_is(t, 2, 0x55, card ? 0x50 : 0x55, 0x55, 2 * 17));
    }

    /* DXT5, eight values: a0 0xF0 > a1 0x30, texel k index k & 7 (d3dtest's
     * block); six values: a0 0x30 <= a1 0xF0, indices 6 and 7 are 0 and 255 */
    for (i = 0; i < 2; i++) {
        unsigned long long bits = 0;
        memset(b, 0, sizeof b);
        b[0] = (unsigned char)(i ? 0x30 : 0xF0);
        b[1] = (unsigned char)(i ? 0xF0 : 0x30);
        for (k = 0; k < 16; k++) bits |= (unsigned long long)(k & 7) << (3 * k);
        for (k = 0; k < 6; k++) b[2 + k] = (unsigned char)(bits >> (8 * k));
        colour(b + 8, 0xFFFF, 0xFFFF, ramp);
        for (card = 0; card < 2; card++) {
            /* the card's alphas of these two blocks as sampled (gl-gpu gdxt, 2026-11-23) */
            static const int measured[2][8] = { { 240, 48, 213, 186, 156, 132, 102, 75 }, { 48, 240, 84, 120, 168, 204, 0, 255 } };
            dxtref_block(DXTREF_DXT5, card, b, t);
            for (k = 0; k < 16; k++) {
                int v = k & 7, a0 = b[0], a1 = b[1], want;
                if (card) want = measured[i][v];
                else if (v == 0) want = a0;
                else if (v == 1) want = a1;
                else if (!i) want = (2 * ((8 - v) * a0 + (v - 1) * a1) + 7) / 14;
                else if (v < 6) want = (2 * ((6 - v) * a0 + (v - 1) * a1) + 5) / 10;
                else want = v == 6 ? 0 : 255;
                CHECKF(t[4 * k + 3] == want, "DXT5 mode %d card %d index %d: %d, want %d", i, card, v, t[4 * k + 3], want);
            }
            CHECK(texel_is(t, 0, 255, 255, 255, b[0]));
        }
    }
    /* an 8 x 8 image of four DXT1 blocks, each solid in its own colour:
     * texel (x, y) is block (x / 4, y / 4)'s */
    {
        static const unsigned c[4] = { 0xF800, 0x07E0, 0x001F, 0xFFE0 };
        int z[16] = { 0 }, x, y;
        for (k = 0; k < 4; k++) colour(img + 8 * k, c[k], 0, z);
        for (y = 0; y < 8; y++)
            for (x = 0; x < 8; x++) {
                unsigned want = c[(y / 4) * 2 + x / 4];
                dxtref_texel(DXTREF_DXT1, DXTREF_CARD, img, 8, x, y, px);
                CHECKF(px[0] == ((want >> 11) & 31) * 255 / 31 && px[1] == ((want >> 5) & 63) * 255 / 63 &&
                       px[2] == (want & 31) * 255 / 31 && px[3] == 255, "texel %d %d", x, y);
            }
        /* a 2-texel-wide image is one block a row */
        dxtref_texel(DXTREF_DXT1, DXTREF_SPEC, img, 2, 1, 5, px);
        CHECK(px[0] == 0 && px[1] == 255 && px[2] == 0);
    }
    return done("test_gl_dxtref");
}
