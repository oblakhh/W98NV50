/* SPDX-License-Identifier: MIT */
/* test_gl_dxtc.c - the S3TC codec (gl/dxtc.c, docs/history/plans/s3tc-plan.md WP1)
 * against the tests' reference decoder (gl/tests/dxtref.c, DXTREF_CARD):
 * - the decoder on the documented cases and 10^5 random blocks a format;
 * - the encoder: every solid colour of 5/6/5 values exact; every solid
 *   colour of one varying channel no worse than a brute force over that
 *   channel's endpoint pairs and indices; two such colours exact; RGBA
 *   DXT1's alpha threshold; DXT3's alpha to the 4-bit step; DXT5's alpha
 *   within (max - min) / 13 + 1 and exact for two values or 0, 255 and one
 *   more; gradients and random blocks within the mean squared errors
 *   below; partial blocks from the level's texels only; a decoded block
 *   encoded again decodes the same; the same bytes every time;
 * - the encoder's speed, printed (the plan's T6 is measured in the VM). */
#include "gltest.h"
#include "dxtref.h"
#include "dxtc.h"
#include <time.h>

/* the mean squared error a channel (red, green, blue; alpha for DXT5) may
 * reach over 20000 random blocks of each kind: the encoder's of
 * 2026-11-23 and a tenth (its numbers are printed; blue's is the largest,
 * weighted 2 of 9 in the encoder's error) */
#define MSE_GRADIENT  21.0      /* a ramp between two random colours across, down or diagonal (7 levels) */
#define MSE_TWOTONE   29.5      /* two random colours, each texel one of them plus noise of +-8 (24 by itself) */
#define MSE_NOISE   4150.0      /* every channel of every texel random: the worst case */

static const u32 ths[4] = { GL_TH_DXT1_RGB, GL_TH_DXT1, GL_TH_DXT3, GL_TH_DXT5 };
static const char *const names[4] = { "DXT1 RGB", "DXT1 RGBA", "DXT3", "DXT5" };

static u32 seed = 12345;
static u32 rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static int fmt_of(u32 th)
{
    return th == GL_TH_DXT1_RGB ? DXTREF_DXT1_RGB : th == GL_TH_DXT1 ? DXTREF_DXT1 : th == GL_TH_DXT3 ? DXTREF_DXT3 : DXTREF_DXT5;
}

static int ex5(int v) { return v << 3 | v >> 2; }
static int ex6(int v) { return v << 2 | v >> 4; }

/* the reference's decode of a block (the card's) */
static void ref(u32 th, const u8 *block, u8 t[64])
{
    dxtref_block(fmt_of(th), DXTREF_CARD, block, t);
}

/* the squared error of the decoded block against the source, the channels
 * of `chans` (bit c: channel c) */
static u32 sqerr(const u8 *src, const u8 *dec, int chans)
{
    u32 e = 0;
    int k, c;
    for (k = 0; k < 16; k++)
        for (c = 0; c < 4; c++)
            if (chans >> c & 1) {
                int d = src[4 * k + c] - dec[4 * k + c];
                e += (u32)(d * d);
            }
    return e;
}

static void put16(u8 *p, u32 v)
{
    p[0] = (u8)v, p[1] = (u8)(v >> 8);
}

/* a colour block of endpoints c0, c1, every index i */
static void colour_block(u8 *p, u32 c0, u32 c1, int i)
{
    u32 bits = 0;
    int k;
    for (k = 0; k < 16; k++) bits |= (u32)i << 2 * k;
    put16(p, c0), put16(p + 2, c1);
    p[4] = (u8)bits, p[5] = (u8)(bits >> 8), p[6] = (u8)(bits >> 16), p[7] = (u8)(bits >> 24);
}

/* the alpha block of a DXT3/5 block that decodes 255 everywhere */
static void opaque_alpha(u32 th, u8 *p)
{
    int k;
    for (k = 0; k < 8; k++) p[k] = th == GL_TH_DXT3 ? 0xff : 0;
    if (th == GL_TH_DXT5) p[0] = p[1] = 255;
}

static void solid(u8 *t, int r, int g, int b, int a)
{
    int k;
    for (k = 0; k < 16; k++) t[4 * k] = (u8)r, t[4 * k + 1] = (u8)g, t[4 * k + 2] = (u8)b, t[4 * k + 3] = (u8)a;
}

/* ------------------------------------------------------------ the decoder */

static void test_decoder(void)
{
    u8 b[16], t[64], r[64];
    int f, k, n, bad;
    /* white over black, four colours: the endpoints, then the thirds as
     * the card measured them (red and blue 0xaa/0x55, green 0xaf/0x50) */
    colour_block(b, 0xFFFF, 0x0000, 0);
    b[4] = b[5] = b[6] = b[7] = 0xE4;   /* indices 0 1 2 3 in each row */
    gl_dxt_decode(GL_TH_DXT1_RGB, b, t);
    CHECKF(t[0] == 255 && t[1] == 255 && t[2] == 255 && t[3] == 255 && t[4] == 0 && t[5] == 0 && t[6] == 0 &&
           t[8] == 0xaa && t[9] == 0xaf && t[10] == 0xaa && t[12] == 0x55 && t[13] == 0x50 && t[14] == 0x55,
           "white/black: %02x %02x %02x / %02x %02x %02x", t[8], t[9], t[10], t[12], t[13], t[14]);
    /* the same endpoints swapped: three colours, the mid point
     * 127/128/127 on the card, index 3 black: opaque in RGB DXT1,
     * transparent in RGBA DXT1; DXT3/5 decode four colours */
    colour_block(b, 0x0000, 0xFFFF, 0);
    b[4] = b[5] = b[6] = b[7] = 0xE4;
    gl_dxt_decode(GL_TH_DXT1_RGB, b, t);
    CHECKF(t[8] == 127 && t[9] == 128 && t[10] == 127 && t[11] == 255, "mid point %d %d %d", t[8], t[9], t[10]);
    CHECK(t[12] == 0 && t[13] == 0 && t[14] == 0 && t[15] == 255);
    gl_dxt_decode(GL_TH_DXT1, b, t);
    CHECK(t[12] == 0 && t[13] == 0 && t[14] == 0 && t[15] == 0 && t[11] == 255);
    memcpy(b + 8, b, 8);
    opaque_alpha(GL_TH_DXT3, b);
    gl_dxt_decode(GL_TH_DXT3, b, t);
    CHECK(t[8] == 0x55 && t[9] == 0x50 && t[12] == 0xaa && t[13] == 0xaf && t[15] == 255);
    /* DXT3's nibbles: texel k's alpha is nibble k (low first) times 17 */
    for (k = 0; k < 8; k++) b[k] = (u8)(2 * k | (2 * k + 1) << 4);
    gl_dxt_decode(GL_TH_DXT3, b, t);
    for (k = 0, bad = 0; k < 16; k++) bad += t[4 * k + 3] != k * 17;
    CHECK(!bad);
    /* DXT5: eight values (200, 60: 180 160 139 121 100 80) and six (60,
     * 200: 86 113 147 174, then 0 and 255), the indices 0..7 twice: the
     * card's alphas as sampled (gl-gpu gdxt, the plan's T2, 2026-11-23) */
    b[0] = 200, b[1] = 60;
    {
        u32 v = 0;
        for (k = 0; k < 8; k++) v |= (u32)k << 3 * k;
        b[2] = b[5] = (u8)v, b[3] = b[6] = (u8)(v >> 8), b[4] = b[7] = (u8)(v >> 16);
    }
    gl_dxt_decode(GL_TH_DXT5, b, t);
    {
        static const int eight[8] = { 200, 60, 180, 160, 139, 121, 100, 80 };
        static const int six[8] = { 60, 200, 86, 113, 147, 174, 0, 255 };
        for (k = 0, bad = 0; k < 16; k++) bad += t[4 * k + 3] != eight[k & 7];
        CHECK(!bad);
        b[0] = 60, b[1] = 200;
        gl_dxt_decode(GL_TH_DXT5, b, t);
        for (k = 0, bad = 0; k < 16; k++) bad += t[4 * k + 3] != six[k & 7];
        CHECK(!bad);
    }
    /* 10^5 random blocks a format, with c0 == c1 and a0 == a1 among them */
    for (f = 0; f < 4; f++) {
        for (n = 0, bad = 0; n < 100000; n++) {
            for (k = 0; k < 16; k++) b[k] = (u8)rnd();
            if (n % 16 == 0) b[2] = b[0], b[3] = b[1];
            if (n % 16 == 1) b[10] = b[8], b[11] = b[9];
            if (n % 16 == 2) b[1] = b[0];
            gl_dxt_decode(ths[f], b, t);
            ref(ths[f], b, r);
            if (memcmp(t, r, 64)) {
                if (!bad) fprintf(stderr, "%s: block %d decodes otherwise than dxtref\n", names[f], n);
                bad++;
            }
        }
        CHECKF(!bad, "%s: %d blocks", names[f], bad);
    }
    /* a row of blocks: only the w x h texels are written */
    {
        u8 blocks[3 * 16], rows[4 * 64];
        for (k = 0; k < 48; k++) blocks[k] = (u8)rnd();
        for (f = 0; f < 4; f++) {
            int y, x;
            memset(rows, 0xcd, sizeof rows);
            gl_dxt_decode_row(ths[f], blocks, 10, 3, rows, 64);
            for (y = 0, bad = 0; y < 4; y++)
                for (x = 0; x < 16; x++) {
                    if (y < 3 && x < 10) {
                        gl_dxt_decode(ths[f], blocks + (x / 4) * gl_th_bytes(ths[f]), t);
                        bad += memcmp(rows + 64 * y + 4 * x, t + 4 * (4 * y + x % 4), 4) != 0;
                    } else {
                        bad += rows[64 * y + 4 * x] != 0xcd || rows[64 * y + 4 * x + 3] != 0xcd;
                    }
                }
            CHECKF(!bad, "%s: decode_row %d texels", names[f], bad);
        }
    }
}

/* ------------------------------------------------------------ the encoder */

/* every colour of 5/6/5 values, as one solid block: decodes exactly */
static void test_exact_solid(void)
{
    u8 src[64], blk[16], t[64];
    int f, c, bad;
    for (f = 0; f < 4; f++) {
        for (c = 0, bad = 0; c < 65536; c++) {
            solid(src, ex5(c >> 11), ex6(c >> 5 & 63), ex5(c & 31), 255);
            gl_dxt_encode(ths[f], src, blk);
            ref(ths[f], blk, t);
            if (memcmp(src, t, 64)) {
                if (!bad) fprintf(stderr, "%s: 565 colour %04x not exact\n", names[f], (unsigned)c);
                bad++;
            }
        }
        CHECKF(!bad, "%s: %d colours", names[f], bad);
    }
}

/* Solid colours with one channel at every value 0..255 and the other two at
 * exact values (0, the middle, the top): no worse than every block whose
 * endpoints have the exact values in the other channels, any pair in the
 * varying one, and one index for all texels (the reference decodes it, so
 * DXT1's three-colour mode is among them when c0 <= c1). */
static void test_one_channel(void)
{
    static u8 dec[4096 * 4][4];         /* a pair's decoded texel at each index */
    static const int bg5[3] = { 0, 16, 31 }, bg6[3] = { 0, 32, 63 };
    u8 src[64], blk[16], t[64];
    int f, ch, bg, v, worse = 0, better = 0;
    for (f = 0; f < 4; f++)
        for (ch = 0; ch < 3; ch++)
            for (bg = 0; bg < 3; bg++) {
                int bits = ch == 1 ? 6 : 5, n = 1 << bits, a, b, i, base[3];
                u32 fixed = (u32)bg5[bg] << 11 | (u32)bg6[bg] << 5 | (u32)bg5[bg];
                u32 field = ch == 0 ? 31u << 11 : ch == 1 ? 63u << 5 : 31u, sh = ch == 0 ? 11 : ch == 1 ? 5 : 0;
                base[0] = ex5(bg5[bg]), base[1] = ex6(bg6[bg]), base[2] = ex5(bg5[bg]);
                for (a = 0; a < n; a++)
                    for (b = 0; b < n; b++)
                        for (i = 0; i < 4; i++) {
                            u8 p[16];
                            u32 c0 = (fixed & ~field) | (u32)a << sh, c1 = (fixed & ~field) | (u32)b << sh;
                            if (ths[f] == GL_TH_DXT1_RGB || ths[f] == GL_TH_DXT1) {
                                colour_block(p, c0, c1, i);
                            } else {
                                opaque_alpha(ths[f], p);
                                colour_block(p + 8, c0, c1, i);
                            }
                            ref(ths[f], p, t);
                            memcpy(dec[(a * n + b) * 4 + i], t, 4);
                        }
                for (v = 0; v < 256; v++) {
                    u32 bf = 0xffffffffu, e;
                    int col[3];
                    col[0] = base[0], col[1] = base[1], col[2] = base[2];
                    col[ch] = v;
                    for (a = 0; a < n * n * 4; a++) {
                        int dr = dec[a][0] - col[0], dg = dec[a][1] - col[1], db = dec[a][2] - col[2], da = dec[a][3] - 255;
                        e = (u32)(dr * dr + dg * dg + db * db + da * da);
                        if (e < bf) bf = e;
                    }
                    solid(src, col[0], col[1], col[2], 255);
                    gl_dxt_encode(ths[f], src, blk);
                    ref(ths[f], blk, t);
                    e = sqerr(src, t, 15);
                    if (e > 16 * bf) {
                        if (!worse) fprintf(stderr, "%s: (%d %d %d): %u, brute force %u\n", names[f], col[0], col[1], col[2], e, 16 * bf);
                        worse++;
                    }
                    better += e < 16 * bf;
                }
            }
    CHECKF(!worse, "%d colours worse than the brute force", worse);
    CHECKF(!better, "%d colours better than the brute force (it misses a block)", better);
}

/* two colours of 5/6/5 values anywhere in the block: exact */
static void test_two_colours(void)
{
    u8 src[64], blk[16], t[64];
    int f, n, k, bad;
    for (f = 0; f < 4; f++) {
        for (n = 0, bad = 0; n < 20000; n++) {
            u32 ca = rnd() & 0xffff, cb = rnd() & 0xffff, m = rnd();
            for (k = 0; k < 16; k++) {
                u32 c = m >> k & 1 ? ca : cb;
                src[4 * k] = (u8)ex5((int)(c >> 11)), src[4 * k + 1] = (u8)ex6((int)(c >> 5 & 63));
                src[4 * k + 2] = (u8)ex5((int)(c & 31)), src[4 * k + 3] = 255;
            }
            gl_dxt_encode(ths[f], src, blk);
            ref(ths[f], blk, t);
            if (memcmp(src, t, 64)) {
                if (!bad) fprintf(stderr, "%s: %04x/%04x mask %04x not exact\n", names[f], (unsigned)ca, (unsigned)cb, (unsigned)(m & 0xffff));
                bad++;
            }
        }
        CHECKF(!bad, "%s: %d blocks", names[f], bad);
    }
}

/* RGBA DXT1: alpha below 128 transparent black, else opaque; DXT3: the
 * nearest 4-bit alpha; DXT5: within (max - min) / 13 + 1 (the card's widest
 * step of eight values is 78.5 / 512 of the range), exact for two
 * values and for 0, 255 and one more */
static void test_alpha(void)
{
    u8 src[64], blk[16], t[64];
    int n, k, bad = 0, bad3 = 0, bad5 = 0, inexact = 0;
    for (n = 0; n < 50000; n++) {
        int kind = n % 5, mn = 255, mx = 0, x0 = (int)(rnd() & 255), x1 = (int)(rnd() & 255), x2 = (int)(rnd() & 255);
        for (k = 0; k < 64; k++) src[k] = (u8)rnd();
        for (k = 0; k < 16; k++) {
            int a;
            switch (kind) {
            case 0: a = (int)(rnd() & 255); break;                      /* noise */
            case 1: a = x0 + (x1 - x0) * k / 15; break;                 /* a ramp */
            case 2: a = rnd() & 1 ? x0 : x1; break;                     /* two values */
            case 3: { int r = (int)(rnd() % 3); a = r == 0 ? 0 : r == 1 ? 255 : x2; } break;
            default: a = 120 + (int)(rnd() % 16); break;                /* around the DXT1 threshold */
            }
            src[4 * k + 3] = (u8)a;
            if (a < mn) mn = a;
            if (a > mx) mx = a;
        }
        gl_dxt_encode(GL_TH_DXT1, src, blk);
        ref(GL_TH_DXT1, blk, t);
        for (k = 0; k < 16; k++) {
            int want = src[4 * k + 3] >= 128 ? 255 : 0;
            bad += t[4 * k + 3] != want || (!want && (t[4 * k] || t[4 * k + 1] || t[4 * k + 2]));
        }
        gl_dxt_encode(GL_TH_DXT3, src, blk);
        ref(GL_TH_DXT3, blk, t);
        for (k = 0; k < 16; k++) {
            int a = src[4 * k + 3], d = t[4 * k + 3] - a;
            bad3 += t[4 * k + 3] != (a + 8) / 17 * 17 || d > 8 || d < -8;
        }
        gl_dxt_encode(GL_TH_DXT5, src, blk);
        ref(GL_TH_DXT5, blk, t);
        for (k = 0; k < 16; k++) {
            int d = t[4 * k + 3] - src[4 * k + 3];
            if (d < 0) d = -d;
            if (13 * d > mx - mn + 13) {
                if (!bad5) fprintf(stderr, "DXT5 alpha %d for %d (range %d..%d)\n", t[4 * k + 3], src[4 * k + 3], mn, mx);
                bad5++;
            }
            inexact += (kind == 2 || kind == 3) && d;
        }
    }
    CHECKF(!bad, "DXT1 RGBA alpha threshold: %d texels", bad);
    CHECKF(!bad3, "DXT3 alpha: %d texels", bad3);
    CHECKF(!bad5, "DXT5 alpha bound: %d texels", bad5);
    CHECKF(!inexact, "DXT5 alpha of two values or 0, 255, x: %d texels inexact", inexact);
}

/* random blocks of three kinds: each format's mean squared error a channel */
static void test_mse(void)
{
    static const char *const kinds[3] = { "gradient", "two-tone", "noise" };
    static const double bound[3] = { MSE_GRADIENT, MSE_TWOTONE, MSE_NOISE };
    u8 src[64], blk[16], t[64];
    int kind, f, n, k, c;
    for (kind = 0; kind < 3; kind++)
        for (f = 0; f < 4; f++) {
            double sum[4] = { 0, 0, 0, 0 }, worst = 0;
            int nc = ths[f] == GL_TH_DXT5 ? 4 : 3;
            u32 s = seed;
            seed = 777u + (u32)kind;            /* the same blocks for every format */
            for (n = 0; n < 20000; n++) {
                int e0[4], e1[4], dir = (int)(rnd() % 3);
                for (c = 0; c < 4; c++) e0[c] = (int)(rnd() & 255), e1[c] = (int)(rnd() & 255);
                for (k = 0; k < 16; k++) {
                    int x = k & 3, y = k >> 2, pos = dir == 0 ? 5 * x : dir == 1 ? 5 * y : 5 * (x + y) / 2;
                    int which = (int)(rnd() & 1);
                    for (c = 0; c < 4; c++) {
                        int v;
                        if (kind == 0) v = e0[c] + (e1[c] - e0[c]) * pos / 15;
                        else if (kind == 1) v = (which ? e0[c] : e1[c]) + (int)(rnd() % 17) - 8;
                        else v = (int)(rnd() & 255);
                        src[4 * k + c] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
                    }
                    if (ths[f] != GL_TH_DXT5) src[4 * k + 3] = 255;
                }
                gl_dxt_encode(ths[f], src, blk);
                ref(ths[f], blk, t);
                for (c = 0; c < nc; c++) sum[c] += sqerr(src, t, 1 << c) / 16.0;
            }
            seed = s;
            for (c = 0; c < nc; c++) {
                sum[c] /= 20000;
                if (sum[c] > worst) worst = sum[c];
            }
            printf("info: %-9s %-9s mse r %.2f g %.2f b %.2f", names[f], kinds[kind], sum[0], sum[1], sum[2]);
            if (nc == 4) printf(" a %.2f", sum[3]);
            printf(" (bound %.1f)\n", bound[kind]);
            CHECKF(worst <= bound[kind], "%s %s: mse %.2f", names[f], kinds[kind], worst);
        }
}

/* partial blocks: encode_row reads only the w x h texels and encodes the
 * block of them repeated; 1x1 levels of 5/6/5 colours are exact */
static void test_partial(void)
{
    static const u32 sizes[][2] = { { 1, 1 }, { 2, 2 }, { 4, 2 }, { 2, 4 }, { 1, 4 }, { 4, 1 }, { 2, 1 }, { 1, 2 }, { 3, 3 }, { 6, 4 } };
    u8 rows[4 * 32], rows2[4 * 32], t[64], blk[32], blk2[32], want[32];
    unsigned s;
    int f, n, bad = 0, moved = 0, inexact = 0;
    for (f = 0; f < 4; f++)
        for (s = 0; s < sizeof sizes / sizeof sizes[0]; s++)
            for (n = 0; n < 200; n++) {
                u32 w = sizes[s][0], h = sizes[s][1], x, y, bx, bytes = gl_th_bytes(ths[f]);
                for (x = 0; x < sizeof rows; x++) rows[x] = (u8)rnd();
                if (n % 4 == 0) {           /* one exact colour */
                    u32 c = rnd() & 0xffff;
                    for (y = 0; y < h; y++)
                        for (x = 0; x < w; x++) {
                            u8 *p = rows + 32 * y + 4 * x;
                            p[0] = (u8)ex5((int)(c >> 11)), p[1] = (u8)ex6((int)(c >> 5 & 63)), p[2] = (u8)ex5((int)(c & 31)), p[3] = 255;
                        }
                }
                gl_dxt_encode_row(ths[f], rows, 32, w, h, blk);
                /* what it must be: each block of the texels it has, repeated */
                for (bx = 0; bx < (w + 3) / 4; bx++) {
                    u32 vw = w - 4 * bx < 4 ? w - 4 * bx : 4;
                    for (y = 0; y < 4; y++)
                        for (x = 0; x < 4; x++) memcpy(t + 4 * (4 * y + x), rows + 32 * (y % h) + 4 * (4 * bx + x % vw), 4);
                    gl_dxt_encode(ths[f], t, want + bx * bytes);
                }
                bad += memcmp(blk, want, (w + 3) / 4 * bytes) != 0;
                /* the bytes outside the level do not matter */
                memcpy(rows2, rows, sizeof rows);
                for (y = 0; y < 4; y++)
                    for (x = 0; x < 32; x++)
                        if (y >= h || x >= 4 * w) rows2[32 * y + x] = (u8)rnd();
                gl_dxt_encode_row(ths[f], rows2, 32, w, h, blk2);
                moved += memcmp(blk, blk2, (w + 3) / 4 * bytes) != 0;
                if (n % 4 == 0) {
                    gl_dxt_decode_row(ths[f], blk, w, h, rows2, 32);
                    for (y = 0; y < h; y++) inexact += memcmp(rows2 + 32 * y, rows + 32 * y, 4 * w) != 0;
                }
            }
    CHECKF(!bad, "%d partial rows not as their repeated blocks", bad);
    CHECKF(!moved, "%d partial rows changed by bytes outside the level", moved);
    CHECKF(!inexact, "%d rows of one 5/6/5 colour inexact", inexact);
}

/* a block the encoder can reproduce (both endpoints among its texels;
 * four colours, or three with endpoints that are not dark; DXT5's alpha
 * endpoints within 1..254, either mode): decoded, encoded and decoded
 * again it is the same */
static void test_reencode(void)
{
    u8 b[16], t[64], t2[64], blk[16];
    int f, n, k, bad = 0, tried;
    for (f = 0; f < 4; f++)
        for (n = 0, bad = 0, tried = 0; n < 20000; n++) {
            u8 *cb = ths[f] == GL_TH_DXT1_RGB || ths[f] == GL_TH_DXT1 ? b : b + 8;
            u32 c0, c1, bits = 0;
            int three = (ths[f] == GL_TH_DXT1_RGB || ths[f] == GL_TH_DXT1) && n % 2;
            for (k = 0; k < 16; k++) b[k] = (u8)rnd();
            do {
                c0 = rnd() & 0xffff, c1 = rnd() & 0xffff;
            } while (c0 == c1 || (three && ((c0 >> 11) < 12 || (c1 >> 11) < 12)));
            if (three ? c0 > c1 : c0 < c1) {
                u32 x = c0;
                c0 = c1, c1 = x;
            }
            for (k = 0; k < 16; k++) bits |= (rnd() & 3) << 2 * k;
            bits = (bits & ~15u) | 4u;          /* texel 0 index 0, texel 1 index 1 */
            colour_block(cb, c0, c1, 0);
            cb[4] = (u8)bits, cb[5] = (u8)(bits >> 8), cb[6] = (u8)(bits >> 16), cb[7] = (u8)(bits >> 24);
            if (ths[f] == GL_TH_DXT5) {
                u32 lo = 0, hi = 0;
                do {
                    b[0] = (u8)(1 + rnd() % 254), b[1] = (u8)(1 + rnd() % 254);
                } while (b[0] == b[1]);
                for (k = 2; k < 16; k++) *(k < 8 ? &lo : &hi) |= (rnd() & 7) << 3 * (k & 7);
                lo |= 1u << 3;                  /* texel 0 index 0, texel 1 index 1 */
                b[2] = (u8)lo, b[3] = (u8)(lo >> 8), b[4] = (u8)(lo >> 16);
                b[5] = (u8)hi, b[6] = (u8)(hi >> 8), b[7] = (u8)(hi >> 16);
            }
            gl_dxt_decode(ths[f], b, t);
            gl_dxt_encode(ths[f], t, blk);
            gl_dxt_decode(ths[f], blk, t2);
            tried++;
            if (memcmp(t, t2, 64)) {
                if (!bad) fprintf(stderr, "%s: %04x %04x %08x encoded again decodes otherwise\n", names[f], (unsigned)c0, (unsigned)c1, (unsigned)bits);
                bad++;
            }
            if (n == 19999) CHECKF(!bad, "%s: %d of %d blocks", names[f], bad, tried);
        }
}

/* the same image twice, and row by row against block by block: the same
 * bytes; a checksum of the encoded image for comparing builds */
static void test_determinism(void)
{
    static u8 img[64 * 64 * 4], out1[16 * 16 * 16], out2[16 * 16 * 16];
    int f, i, y;
    for (i = 0; i < (int)sizeof img; i++) img[i] = (u8)(i % 7 == 0 ? rnd() : (i * 37 + (i >> 8) * 11) & 255);
    for (f = 0; f < 4; f++) {
        u32 bytes = gl_th_bytes(ths[f]), h = 2166136261u;
        int bad = 0;
        for (y = 0; y < 16; y++) gl_dxt_encode_row(ths[f], img + y * 4 * 256, 256, 64, 4, out1 + y * 16 * bytes);
        for (y = 0; y < 16; y++) gl_dxt_encode_row(ths[f], img + y * 4 * 256, 256, 64, 4, out2 + y * 16 * bytes);
        CHECK(!memcmp(out1, out2, 256 * bytes));
        for (i = 0; i < 256; i++) {
            u8 t[64], blk[16];
            int r;
            for (r = 0; r < 4; r++) memcpy(t + 16 * r, img + ((i / 16) * 4 + r) * 256 + (i % 16) * 16, 16);
            gl_dxt_encode(ths[f], t, blk);
            bad += memcmp(blk, out1 + i * bytes, bytes) != 0;
        }
        CHECKF(!bad, "%s: %d blocks differ row by row", names[f], bad);
        for (i = 0; i < (int)(256 * bytes); i++) h = (h ^ out1[i]) * 16777619u;
        printf("info: %-9s checksum of the 64x64 test image %08x\n", names[f], (unsigned)h);
    }
}

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* the encoder's speed on a 256x256 image of gradients, noise and flat
 * areas, as megabytes of RGBA texels a second */
static void speed(void)
{
    static u8 img[256 * 256 * 4], out[64 * 64 * 16];
    int f, i, x, y, reps = 8;
    for (y = 0; y < 256; y++)
        for (x = 0; x < 256; x++) {
            u8 *p = img + 4 * (256 * y + x);
            int region = (x / 64 + y / 64) % 3;
            p[0] = (u8)(region == 0 ? (u32)x : region == 1 ? rnd() : 90u);
            p[1] = (u8)(region == 0 ? (u32)y : region == 1 ? rnd() : 160u);
            p[2] = (u8)(region == 0 ? (u32)(255 - x) : region == 1 ? rnd() : 40u);
            p[3] = (u8)(region == 2 ? 255 : (x * y) >> 8);
        }
    for (f = 0; f < 4; f++) {
        double t0 = now(), dt;
        for (i = 0; i < reps; i++)
            for (y = 0; y < 64; y++) gl_dxt_encode_row(ths[f], img + y * 4 * 1024, 1024, 256, 4, out + y * 64 * gl_th_bytes(ths[f]));
        dt = now() - t0;
        printf("info: %-9s encodes %.1f MB/s (%.0f blocks/s) on this host\n", names[f], reps * 0.25 / dt, reps * 4096 / dt);
    }
}

int main(void)
{
    gl_dxt_init();
    test_decoder();
    test_exact_solid();
    test_one_channel();
    test_two_colours();
    test_alpha();
    test_mse();
    test_partial();
    test_reencode();
    test_determinism();
    speed();
    return done("test_gl_dxtc");
}
