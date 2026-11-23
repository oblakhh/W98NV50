/* SPDX-License-Identifier: MIT */
/*
 * dxtc.c - the S3TC codec (dxtc.h; docs/history/plans/s3tc-plan.md WP1).
 *
 * The decoder follows docs/hw/3d.md "Formats" (D6, C1). The encoder is own
 * code after the common methods of S3TC encoders: single-colour tables
 * (the best endpoint pair of each 8-bit value, as stb_dxt and squish
 * have them), the principal axis of a block's colours with least-squares
 * refits of the endpoints from the indices (squish's range fit,
 * stb_dxt's refinement), a three-colour candidate with black for RGB DXT1
 * and the two alpha modes of DXT5 (libtxc_dxtn, Mesa's encoder, tries
 * both). Every error is measured through the decoder below, so the
 * endpoints and indices are chosen for what the card samples, not for the
 * appendix's arithmetic. Integer arithmetic throughout: the same bytes on
 * every compiler (no floating point, no table made at build time).
 *
 * A colour block's error is the sum of its texels' squared differences of
 * 8-bit values, red, green and blue weighted 3:4:2 (WR, WG, WB): a mild
 * perceptual weighting. Over the Quake III textures of `make dxtc-check`
 * it lowers the luma-weighted error by a tenth for 2 to 3 % more plain
 * squared error, and leaves both below libtxc_dxtn's (which weighs
 * 4:16:1). A block of one colour is weighted alike: its tables are
 * optimal in each channel.
 */
#include "dxtc.h"

/* ------------------------------------------------------------ the card's decode */

static int ex5(int v) { return v << 3 | v >> 2; }
static int ex6(int v) { return v << 2 | v >> 4; }

/* index 2 of a four-colour block for one channel whose c0 has value a and
 * c1 b (5 or 6 bits): docs/hw/3d.md "Formats": red and blue from the 5-bit
 * values, green from the 8-bit expansions with d = g1 - g0, C division.
 * Index 3 is mix4(bits, b, a): the formulas are symmetric ((-d) / 4 is
 * -(d / 4) in C) */
static int mix4(int bits, int a, int b)
{
    int g0, d;
    if (bits == 5) return (2 * a + b) * 22 / 8;
    g0 = ex6(a), d = ex6(b) - g0;
    return (256 * g0 + d / 4 + 128 + 80 * d) / 256;
}

/* index 2 of a three-colour block (the mid point); green is not symmetric */
static int mix3(int bits, int a, int b)
{
    int g0, d;
    if (bits == 5) return (a + b) * 33 / 8;
    g0 = ex6(a), d = ex6(b) - g0;
    return (256 * g0 + d / 4 + 128 + 128 * d) / 256;
}

/* the four colours of endpoints c0, c1 (565) in four- or three-colour
 * mode; entry 3 of three-colour mode is black */
static void palette(u32 c0, u32 c1, int three, int pal[4][3])
{
    int r0 = (int)(c0 >> 11), g0 = (int)(c0 >> 5 & 63), b0 = (int)(c0 & 31);
    int r1 = (int)(c1 >> 11), g1 = (int)(c1 >> 5 & 63), b1 = (int)(c1 & 31);
    pal[0][0] = ex5(r0), pal[0][1] = ex6(g0), pal[0][2] = ex5(b0);
    pal[1][0] = ex5(r1), pal[1][1] = ex6(g1), pal[1][2] = ex5(b1);
    if (three) {
        pal[2][0] = mix3(5, r0, r1), pal[2][1] = mix3(6, g0, g1), pal[2][2] = mix3(5, b0, b1);
        pal[3][0] = pal[3][1] = pal[3][2] = 0;
    } else {
        pal[2][0] = mix4(5, r0, r1), pal[2][1] = mix4(6, g0, g1), pal[2][2] = mix4(5, b0, b1);
        pal[3][0] = mix4(5, r1, r0), pal[3][1] = mix4(6, g1, g0), pal[3][2] = mix4(5, b1, b0);
    }
}

static u32 get16(const u8 *p)
{
    return (u32)p[0] | (u32)p[1] << 8;
}

static u32 get32(const u8 *p)
{
    return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

/* the colour block at p into the colours of 16 texels (alpha untouched);
 * four: four-colour mode whatever the order (DXT3, DXT5). The mask of the
 * texels with index 3 of a three-colour block. */
static u32 decode_colour(const u8 *p, int four, u8 *rgba)
{
    u32 c0 = get16(p), c1 = get16(p + 2), bits = get32(p + 4), black = 0;
    int pal[4][3], three = !four && c0 <= c1, k;
    palette(c0, c1, three, pal);
    for (k = 0; k < 16; k++) {
        int i = (int)(bits >> 2 * k & 3);
        rgba[4 * k] = (u8)pal[i][0];
        rgba[4 * k + 1] = (u8)pal[i][1];
        rgba[4 * k + 2] = (u8)pal[i][2];
        if (three && i == 3) black |= 1u << k;
    }
    return black;
}

/* an interpolated DXT5 alpha as the card computes it: k (1, 2 or 4) units
 * of w + 1/4 over 512 of the way from the nearer endpoint p to the other
 * one q, rounded half up; floor(e / 4) (C division truncates). The
 * numerator is never negative (e >= -p) */
static int alpha_mix(int p, int q, int k, int w)
{
    int e = q - p, f = e >= 0 ? e / 4 : -((3 - e) / 4);
    return (512 * p + k * (w * e + f) + 256) / 512;
}

/* DXT5's eight alphas as the card samples them (docs/hw/3d.md "Formats";
 * gl-gpu gdxt, the plan's T2: every (a0, a1) and index of both modes,
 * 2026-11-23). Eight-value mode when a0 > a1, units of 72.25 / 512 (1/7 is
 * 73.14): indices 2, 3, 5 are 1, 2, 4 units from a0, indices 7, 6, 4 are
 * 1, 2, 4 units from a1. Six values otherwise, units of 96.25 / 512 (1/5
 * is 102.4): indices 2, 3 are 1, 2 units from a0, 5, 4 from a1; 6 and 7
 * are 0 and 255 */
static void alpha_palette(int a0, int a1, int pal[8])
{
    pal[0] = a0;
    pal[1] = a1;
    if (a0 > a1) {
        pal[2] = alpha_mix(a0, a1, 1, 72);
        pal[3] = alpha_mix(a0, a1, 2, 72);
        pal[4] = alpha_mix(a1, a0, 4, 72);
        pal[5] = alpha_mix(a0, a1, 4, 72);
        pal[6] = alpha_mix(a1, a0, 2, 72);
        pal[7] = alpha_mix(a1, a0, 1, 72);
    } else {
        pal[2] = alpha_mix(a0, a1, 1, 96);
        pal[3] = alpha_mix(a0, a1, 2, 96);
        pal[4] = alpha_mix(a1, a0, 2, 96);
        pal[5] = alpha_mix(a1, a0, 1, 96);
        pal[6] = 0;
        pal[7] = 255;
    }
}

void gl_dxt_decode(u32 th, const u8 *block, u8 rgba[64])
{
    int k, pal[8];
    u32 lo, hi;
    if (gl_th_block(th) != 4) return;
    if (th == GL_TH_DXT1_RGB || th == GL_TH_DXT1) {
        u32 black = decode_colour(block, 0, rgba);
        for (k = 0; k < 16; k++) rgba[4 * k + 3] = (u8)(th == GL_TH_DXT1 && (black >> k & 1) ? 0 : 255);
        return;
    }
    (void)decode_colour(block + 8, 1, rgba);
    if (th == GL_TH_DXT3) {
        for (k = 0; k < 16; k++) rgba[4 * k + 3] = (u8)((block[k >> 1] >> 4 * (k & 1) & 15) * 17);
        return;
    }
    alpha_palette(block[0], block[1], pal);
    lo = (u32)block[2] | (u32)block[3] << 8 | (u32)block[4] << 16;     /* texels 0..7, 3 bits each */
    hi = (u32)block[5] | (u32)block[6] << 8 | (u32)block[7] << 16;     /* texels 8..15 */
    for (k = 0; k < 8; k++) {
        rgba[4 * k + 3] = (u8)pal[lo >> 3 * k & 7];
        rgba[4 * (k + 8) + 3] = (u8)pal[hi >> 3 * k & 7];
    }
}

/* ------------------------------------------------------------ the encoder's tables */

/* the endpoint pair of one channel whose interpolated value comes nearest
 * to an 8-bit value: a for c0, b for c1 */
struct one {
    u8 a, b;
};

static struct one t4_5[256], t4_6[256];     /* four colours, index 2 */
static struct one t3_5[256], t3_6[256];     /* three colours, index 2 (the mid point) */
static struct one t3_6up[256];              /* the same with a <= b (green when red cannot order the block) */
static u8 q5[256], q6[256];                 /* the nearest 5- and 6-bit value by bit replication */
static int ready;                           /* one GL thread at a time (gl/design.md 7) */

/* a table of one channel: for each value the pair with the nearest
 * interpolation; on a tie the lower value, then the smaller |a - b| (a == b
 * first), then the lower a and b */
static void table(struct one *t, int bits, int three, int up)
{
    int have[256], pa[256], pb[256], pd[256], n = 1 << bits, a, b, v;
    for (v = 0; v < 256; v++) have[v] = 0;
    for (a = 0; a < n; a++)
        for (b = 0; b < n; b++) {
            int x = three ? mix3(bits, a, b) : mix4(bits, a, b), d = a > b ? a - b : b - a;
            if (up && a > b) continue;
            if (!have[x] || d < pd[x]) have[x] = 1, pa[x] = a, pb[x] = b, pd[x] = d;
        }
    for (v = 0; v < 256; v++) {
        int d, x = v;
        for (d = 0; d < 256; d++) {
            if (v - d >= 0 && have[v - d]) { x = v - d; break; }
            if (v + d < 256 && have[v + d]) { x = v + d; break; }
        }
        t[v].a = (u8)pa[x], t[v].b = (u8)pb[x];
    }
}

static void quant(u8 *q, int bits)
{
    int v, a;
    for (v = 0; v < 256; v++) {
        int best = 0, be = 256;
        for (a = 0; a < 1 << bits; a++) {
            int e = (bits == 5 ? ex5(a) : ex6(a)) - v;
            if (e < 0) e = -e;
            if (e < be) be = e, best = a;
        }
        q[v] = (u8)best;
    }
}

void gl_dxt_init(void)
{
    if (ready) return;
    table(t4_5, 5, 0, 0);
    table(t4_6, 6, 0, 0);
    table(t3_5, 5, 1, 0);
    table(t3_6, 6, 1, 0);
    table(t3_6up, 6, 1, 1);
    quant(q5, 5);
    quant(q6, 6);
    ready = 1;
}

/* ------------------------------------------------------------ colour blocks */

#define K_FOUR 0                    /* DXT3, DXT5: four colours only */
#define K_RGB  1                    /* RGB DXT1: three colours with black at index 3 too */
#define K_RGBA 2                    /* RGBA DXT1: transparent texels at index 3 of a three-colour block */

/* the weights of red, green and blue in a colour block's error */
#define WR 3
#define WG 4
#define WB 2

/* a texel is dark (a seed of RGB DXT1's black) when no channel exceeds this */
#define DARK 24
/* a block whose channels span at most this also tries its mean colour by the tables */
#define NARROW 16

struct cblock {
    int px[16][3];
    s32 w2[16];                     /* WR r^2 + WG g^2 + WB b^2 of each texel */
    u32 mask;                       /* the texels whose colour counts */
    u32 clear;                      /* RGBA DXT1: the transparent texels */
};

struct cfit {
    u32 c0, c1, bits, err;          /* as stored */
};

static u32 pack565(const int c[3])
{
    return (u32)q5[c[0]] << 11 | (u32)q6[c[1]] << 5 | q5[c[2]];
}

/* Each texel of mask its nearest of the first n colours of pal (the lower
 * index on a tie): the indices into *bits (0 for the others), the error.
 * The weighted distance |p - q|^2 is |p|^2 + |q|^2 - 2 p.q, |p|^2 the
 * texel's w2; distance and index make one key (distance * 4 + index, at
 * most 9 * 255^2 * 4), whose least is the nearest colour and the lower
 * index on a tie, found without a branch. */
static u32 assign(const struct cblock *b, u32 mask, int pal[4][3], int n, u32 *bits)
{
    s32 kq[4], qr[4], qg[4], qb[4];
    u32 err = 0, out = 0;
    int k, i;
    for (i = 0; i < 4; i++) {
        int j = i < n ? i : 0;      /* entries beyond n repeat entry 0, which wins their tie */
        kq[i] = WR * pal[j][0] * pal[j][0] + WG * pal[j][1] * pal[j][1] + WB * pal[j][2] * pal[j][2];
        qr[i] = 2 * WR * pal[j][0], qg[i] = 2 * WG * pal[j][1], qb[i] = 2 * WB * pal[j][2];
    }
    for (k = 0; k < 16; k++) {
        const int *p = b->px[k];
        s32 w = b->w2[k];
        u32 m, x;
        if (!(mask >> k & 1)) continue;
        m = (u32)(w + kq[0] - qr[0] * p[0] - qg[0] * p[1] - qb[0] * p[2]) << 2;
        x = (u32)(w + kq[1] - qr[1] * p[0] - qg[1] * p[1] - qb[1] * p[2]) << 2 | 1;
        m = x < m ? x : m;
        x = (u32)(w + kq[2] - qr[2] * p[0] - qg[2] * p[1] - qb[2] * p[2]) << 2 | 2;
        m = x < m ? x : m;
        x = (u32)(w + kq[3] - qr[3] * p[0] - qg[3] * p[1] - qb[3] * p[2]) << 2 | 3;
        m = x < m ? x : m;
        err += m >> 2;
        out |= (m & 3) << 2 * k;
    }
    *bits = out;
    return err;
}

/* a four-colour candidate of endpoints c0, c1 in either order: stored
 * c0 > c1 (the palette is symmetric), or c0 == c1 with every index 0 */
static void eval4(const struct cblock *b, u32 c0, u32 c1, struct cfit *f)
{
    int pal[4][3];
    if (c0 < c1) {
        u32 t = c0;
        c0 = c1, c1 = t;
    }
    palette(c0, c1, 0, pal);
    f->c0 = c0, f->c1 = c1;
    f->err = assign(b, b->mask, pal, c0 == c1 ? 1 : 4, &f->bits);
}

/* a three-colour candidate: stored c0 <= c1; black at index 3 for any
 * texel when `black`; the transparent texels at index 3 */
static void eval3(const struct cblock *b, u32 c0, u32 c1, int black, struct cfit *f)
{
    int pal[4][3], k;
    if (c0 > c1) {
        u32 t = c0;
        c0 = c1, c1 = t;
    }
    palette(c0, c1, 1, pal);
    f->c0 = c0, f->c1 = c1;
    f->err = assign(b, b->mask, pal, black ? 4 : 3, &f->bits);
    for (k = 0; k < 16; k++)
        if (b->clear >> k & 1) f->bits |= 3u << 2 * k;
}

/* n / d to the nearest integer (d > 0), clamped to a byte; 32 bits while
 * 2 |n| + d fits */
static int rdiv255(s32 n, s32 d)
{
    s32 q = n >= 0 ? (2 * n + d) / (2 * d) : -((-2 * n + d) / (2 * d));
    return q < 0 ? 0 : q > 255 ? 255 : (int)q;
}

static int rdiv255_64(s64 n, s32 d)
{
    s64 q = n >= 0 ? (2 * n + d) / (2 * (s64)d) : -((-2 * n + d) / (2 * (s64)d));
    return q < 0 ? 0 : q > 255 ? 255 : (int)q;
}

/* The endpoints that fit the texels of mask best by least squares for the
 * indices `bits`: four colours with the card's weights (thirds for red and
 * blue, 11/16 and 5/16 for green, whose interpolation is at 0.3135),
 * three colours with halves and index 3 left out. 0 when the indices do
 * not determine two endpoints (one index for every texel). */
static int refit(const struct cblock *b, u32 mask, u32 bits, int three, u32 *c0, u32 *c1)
{
    static const int w3[4][2] = { { 3, 0 }, { 0, 3 }, { 2, 1 }, { 1, 2 } };
    static const int w16[4][2] = { { 16, 0 }, { 0, 16 }, { 11, 5 }, { 5, 11 } };
    static const int wh[4][2] = { { 2, 0 }, { 0, 2 }, { 1, 1 }, { 0, 0 } };
    const int (*u)[2] = three ? wh : w3, (*v)[2] = three ? wh : w16;      /* red and blue; green */
    s32 Wu = three ? 2 : 3, Wv = three ? 2 : 16, A[2] = { 0, 0 }, B[2] = { 0, 0 }, C[2] = { 0, 0 }, D[2];
    s32 X0[3] = { 0, 0, 0 }, X1[3] = { 0, 0, 0 };
    int e0[3], e1[3], c, k;
    for (k = 0; k < 16; k++) {
        const int *p = b->px[k], *wu, *wv;
        if (!(mask >> k & 1)) continue;
        wu = u[bits >> 2 * k & 3], wv = v[bits >> 2 * k & 3];
        A[0] += wu[0] * wu[0], B[0] += wu[1] * wu[1], C[0] += wu[0] * wu[1];
        A[1] += wv[0] * wv[0], B[1] += wv[1] * wv[1], C[1] += wv[0] * wv[1];
        X0[0] += wu[0] * p[0], X1[0] += wu[1] * p[0];
        X0[1] += wv[0] * p[1], X1[1] += wv[1] * p[1];
        X0[2] += wu[0] * p[2], X1[2] += wu[1] * p[2];
    }
    D[0] = A[0] * B[0] - C[0] * C[0], D[1] = A[1] * B[1] - C[1] * C[1];
    if (D[0] <= 0 || D[1] <= 0) return 0;
    /* |W (B X0 - C X1)| < 2^24 but for four-colour green (sixteenths): 2^33 */
    for (c = 0; c < 3; c++) {
        int g = c == 1;
        s32 W = g ? Wv : Wu, n0 = B[g] * X0[c] - C[g] * X1[c], n1 = A[g] * X1[c] - C[g] * X0[c];
        if (g && !three) {
            e0[c] = rdiv255_64((s64)W * n0, D[g]);
            e1[c] = rdiv255_64((s64)W * n1, D[g]);
        } else {
            e0[c] = rdiv255(W * n0, D[g]);
            e1[c] = rdiv255(W * n1, D[g]);
        }
    }
    *c0 = pack565(e0);
    *c1 = pack565(e1);
    return 1;
}

/* up to two refits of a candidate, each kept while the error falls */
static void improve(const struct cblock *b, int three, int black, struct cfit *best)
{
    struct cfit f;
    u32 c0, c1;
    int it;
    for (it = 0; it < 2 && best->err; it++) {
        if (!refit(b, b->mask, best->bits, three, &c0, &c1)) break;
        if (three) eval3(b, c0, c1, black, &f);
        else eval4(b, c0, c1, &f);
        if (f.err >= best->err) break;
        *best = f;
    }
}

/* the absolute value of a 32-bit integer */
static s32 iabs(s32 v)
{
    return v < 0 ? -v : v;
}

/* v scaled to a largest component of 512..1023; 0 when v is 0 */
static int norm(s32 v[3])
{
    s32 m = iabs(v[0]), i;
    if (iabs(v[1]) > m) m = iabs(v[1]);
    if (iabs(v[2]) > m) m = iabs(v[2]);
    if (!m) return 0;
    if (m >= 1024) {
        s32 q = m / 1024 + 1;
        for (i = 0; i < 3; i++) v[i] /= q;
    } else if (m < 512) {
        s32 f = 1023 / m;
        for (i = 0; i < 3; i++) v[i] *= f;
    }
    return 1;
}

/* The texels of mask (not empty) with the least and the greatest
 * projection on the principal axis of their colours: the covariance's
 * dominant eigenvector by four steps of power iteration in integers,
 * started from its column of the largest variance; the first texel on a
 * tie. */
static void axis_ends(const struct cblock *b, u32 mask, int lo[3], int hi[3])
{
    s32 s[3] = { 0, 0, 0 }, sxy[3][3], cov[3][3], v[3], w[3], m = 0, pmin, pmax, sh = 1;
    int n = 0, k, i, j, it, kmin = -1, kmax = -1, big = 0;
    for (i = 0; i < 3; i++)
        for (j = 0; j < 3; j++) sxy[i][j] = 0;
    for (k = 0; k < 16; k++) {
        const int *p = b->px[k];
        if (!(mask >> k & 1)) continue;
        if (kmin < 0) kmin = kmax = k;
        n++;
        for (i = 0; i < 3; i++) {
            s[i] += p[i];
            for (j = i; j < 3; j++) sxy[i][j] += p[i] * p[j];
        }
    }
    /* n^2 times the covariance: |n sxy - s s| < 2^24 */
    for (i = 0; i < 3; i++)
        for (j = i; j < 3; j++) cov[i][j] = cov[j][i] = n * sxy[i][j] - s[i] * s[j];
    for (i = 0; i < 3; i++)
        if (cov[i][i] > m) m = cov[i][i], big = i;
    if (m) {
        while (m / sh >= 32768) sh *= 2;            /* |cov| < 2^15, so |cov v| < 2^27 */
        for (i = 0; i < 3; i++)
            for (j = 0; j < 3; j++) cov[i][j] /= sh;
        for (i = 0; i < 3; i++) v[i] = cov[i][big];
        if (norm(v)) {
            for (it = 0; it < 4; it++) {
                for (i = 0; i < 3; i++) w[i] = cov[i][0] * v[0] + cov[i][1] * v[1] + cov[i][2] * v[2];
                if (!norm(w)) break;
                v[0] = w[0], v[1] = w[1], v[2] = w[2];
            }
            pmin = pmax = v[0] * b->px[kmin][0] + v[1] * b->px[kmin][1] + v[2] * b->px[kmin][2];
            for (k = kmin + 1; k < 16; k++) {
                const int *p = b->px[k];
                s32 x = v[0] * p[0] + v[1] * p[1] + v[2] * p[2];
                if (!(mask >> k & 1)) continue;
                if (x < pmin) pmin = x, kmin = k;
                if (x > pmax) pmax = x, kmax = k;
            }
        }
    }
    for (i = 0; i < 3; i++) lo[i] = b->px[kmin][i], hi[i] = b->px[kmax][i];
}

/* the endpoints of one colour c from the tables: four colours (index 2 or,
 * once eval4 orders them, 3) or three (index 2; c0 <= c1 kept: red orders
 * the block when its pair differs, else green with c0's value at most c1's,
 * else blue) */
static void one_colour(const int c[3], int three, u32 *c0, u32 *c1)
{
    const struct one *r, *g, *bl;
    if (!three) {
        r = &t4_5[c[0]], g = &t4_6[c[1]], bl = &t4_5[c[2]];
        *c0 = (u32)r->a << 11 | (u32)g->a << 5 | bl->a;
        *c1 = (u32)r->b << 11 | (u32)g->b << 5 | bl->b;
        return;
    }
    r = &t3_5[c[0]], bl = &t3_5[c[2]];
    g = r->a != r->b ? &t3_6[c[1]] : &t3_6up[c[1]];
    {
        u32 rl = r->a < r->b ? r->a : r->b, rh = r->a ^ r->b ^ rl;
        u32 bh = bl->a < bl->b ? bl->b : bl->a, bll = bl->a ^ bl->b ^ bh;
        *c0 = rl << 11 | (u32)g->a << 5 | bll;
        *c1 = rh << 11 | (u32)g->b << 5 | bh;
    }
}

static void put_colour(u8 *p, u32 c0, u32 c1, u32 bits)
{
    p[0] = (u8)c0, p[1] = (u8)(c0 >> 8);
    p[2] = (u8)c1, p[3] = (u8)(c1 >> 8);
    p[4] = (u8)bits, p[5] = (u8)(bits >> 8), p[6] = (u8)(bits >> 16), p[7] = (u8)(bits >> 24);
}

static void encode_colour(const u8 *rgba, int kind, u8 *out)
{
    struct cblock b;
    struct cfit best, f;
    int k, i, solid = 1, first = -1, n = 0, lo[3], hi[3], mn[3] = { 255, 255, 255 }, mx[3] = { 0, 0, 0 }, sum[3] = { 0, 0, 0 };
    u32 dark = 0, c0, c1;
    b.clear = 0;
    for (k = 0; k < 16; k++) {
        for (i = 0; i < 3; i++) b.px[k][i] = rgba[4 * k + i];
        b.w2[k] = WR * b.px[k][0] * b.px[k][0] + WG * b.px[k][1] * b.px[k][1] + WB * b.px[k][2] * b.px[k][2];
        if (kind == K_RGBA && rgba[4 * k + 3] < 128) b.clear |= 1u << k;
    }
    b.mask = ~b.clear & 0xffffu;
    if (!b.mask) {                  /* transparent: black, alpha 0 */
        put_colour(out, 0, 0, 0xffffffffu);
        return;
    }
    for (k = 0; k < 16; k++) {
        const int *p = b.px[k];
        if (!(b.mask >> k & 1)) continue;
        if (first < 0) first = k;
        else if (p[0] != b.px[first][0] || p[1] != b.px[first][1] || p[2] != b.px[first][2]) solid = 0;
        n++;
        for (i = 0; i < 3; i++) {
            sum[i] += p[i];
            if (p[i] < mn[i]) mn[i] = p[i];
            if (p[i] > mx[i]) mx[i] = p[i];
        }
        if (p[0] <= DARK && p[1] <= DARK && p[2] <= DARK) dark |= 1u << k;
    }
    best.err = 0xffffffffu;
    if (solid) {
        if (!b.clear) {
            one_colour(b.px[first], 0, &c0, &c1);
            eval4(&b, c0, c1, &best);
        }
        if (kind != K_FOUR) {
            one_colour(b.px[first], 1, &c0, &c1);
            eval3(&b, c0, c1, kind == K_RGB, &f);
            if (f.err < best.err) best = f;
        }
        put_colour(out, best.c0, best.c1, best.bits);
        return;
    }
    if (!b.clear) {                 /* four colours */
        axis_ends(&b, b.mask, lo, hi);
        eval4(&b, pack565(hi), pack565(lo), &best);
        improve(&b, 0, 0, &best);
        if (kind != K_FOUR && best.err && !(kind == K_RGB && dark)) {
            /* DXT1: three colours from the same ends (the mid point
             * serves three evenly spaced colours exactly) */
            eval3(&b, pack565(lo), pack565(hi), kind == K_RGB, &f);
            improve(&b, 1, kind == K_RGB, &f);
            if (f.err < best.err) best = f;
        }
        if (best.err && mx[0] - mn[0] <= NARROW && mx[1] - mn[1] <= NARROW && mx[2] - mn[2] <= NARROW) {
            int mean[3];
            for (i = 0; i < 3; i++) mean[i] = (sum[i] + n / 2) / n;
            one_colour(mean, 0, &c0, &c1);
            eval4(&b, c0, c1, &f);
            improve(&b, 0, 0, &f);
            if (f.err < best.err) best = f;
        }
    }
    /* three colours: forced by transparent texels, or RGB DXT1's black
     * for dark texels, fitted without them */
    if (best.err && (b.clear || (kind == K_RGB && dark))) {
        u32 seed = b.clear ? b.mask : b.mask & ~dark;
        if (!seed) seed = b.mask;
        axis_ends(&b, seed, lo, hi);
        eval3(&b, pack565(lo), pack565(hi), kind == K_RGB, &f);
        improve(&b, 1, kind == K_RGB, &f);
        if (f.err < best.err) best = f;
        if (b.clear && best.err && mx[0] - mn[0] <= NARROW && mx[1] - mn[1] <= NARROW && mx[2] - mn[2] <= NARROW) {
            int mean[3];
            for (i = 0; i < 3; i++) mean[i] = (sum[i] + n / 2) / n;
            one_colour(mean, 1, &c0, &c1);
            eval3(&b, c0, c1, 0, &f);
            improve(&b, 1, 0, &f);
            if (f.err < best.err) best = f;
        }
    }
    put_colour(out, best.c0, best.c1, best.bits);
}

/* ------------------------------------------------------------ alpha blocks */

static void encode_alpha3(const u8 *rgba, u8 *out)
{
    int k;
    for (k = 0; k < 8; k++) out[k] = 0;
    for (k = 0; k < 16; k++) out[k >> 1] |= (u8)((rgba[4 * k + 3] + 8) / 17 << 4 * (k & 1));
}

struct afit {
    int a0, a1, worst;              /* the endpoints, the largest distance of a texel */
    u32 err;
    u8 idx[16];
};

/* each alpha its nearest of the block's eight (the lower index on a tie:
 * the least key of distance * 8 + index) */
static void alpha_eval(const int *al, int a0, int a1, struct afit *f)
{
    int pal[8], k, i;
    alpha_palette(a0, a1, pal);
    f->a0 = a0, f->a1 = a1, f->err = 0, f->worst = 0;
    for (k = 0; k < 16; k++) {
        u32 m = 0xffffffffu;
        int d;
        for (i = 0; i < 8; i++) {
            u32 x;
            d = al[k] - pal[i];
            x = (u32)(d < 0 ? -d : d) << 3 | (u32)i;
            m = x < m ? x : m;
        }
        d = (int)(m >> 3);
        f->idx[k] = (u8)(m & 7);
        f->err += (u32)(d * d);
        if (d > f->worst) f->worst = d;
    }
}

/* the endpoints that fit the alphas best by least squares for f's indices
 * (sevenths or fifths; 0 and 255 of six-value mode left out); 0 when the
 * indices do not determine two */
static int alpha_refit(const int *al, const struct afit *f, int *a0, int *a1)
{
    int six = f->a0 <= f->a1, k;
    s32 W = six ? 5 : 7, A = 0, B = 0, C = 0, X0 = 0, X1 = 0, D;
    for (k = 0; k < 16; k++) {
        int i = f->idx[k], w0, w1;
        if (six && i >= 6) continue;
        w0 = i == 0 ? W : i == 1 ? 0 : (six ? 6 : 8) - i;
        w1 = i == 0 ? 0 : i == 1 ? W : i - 1;
        A += w0 * w0, B += w1 * w1, C += w0 * w1;
        X0 += w0 * al[k], X1 += w1 * al[k];
    }
    D = A * B - C * C;
    if (D <= 0) return 0;
    *a0 = rdiv255(W * (B * X0 - C * X1), D);         /* W |n| < 2^28 */
    *a1 = rdiv255(W * (A * X1 - C * X0), D);
    return 1;
}

/* up to two refits, each kept while the error falls and no texel is
 * further off than the block's bound (13 * worst <= range + 13: the
 * card's widest step of eight values is 78.5 / 512 of the range) */
static void alpha_improve(const int *al, int range, struct afit *best)
{
    struct afit f;
    int it, a0, a1, six = best->a0 <= best->a1;
    for (it = 0; it < 2 && best->err; it++) {
        if (!alpha_refit(al, best, &a0, &a1)) break;
        if (six ? a0 > a1 : a0 < a1) {
            int t = a0;
            a0 = a1, a1 = t;
        }
        if (!six && a0 == a1) break;
        alpha_eval(al, a0, a1, &f);
        if (f.err >= best->err || 13 * f.worst > range + 13) break;
        *best = f;
    }
}

static void encode_alpha5(const u8 *rgba, u8 *out)
{
    struct afit best, f;
    int al[16], k, mn = 255, mx = 0, lo = 255, hi = 0;
    u32 v;
    for (k = 0; k < 16; k++) {
        al[k] = rgba[4 * k + 3];
        if (al[k] < mn) mn = al[k];
        if (al[k] > mx) mx = al[k];
        if (al[k] != 0 && al[k] != 255) {
            if (al[k] < lo) lo = al[k];
            if (al[k] > hi) hi = al[k];
        }
    }
    if (mn == mx) {
        alpha_eval(al, mn, mn, &best);
    } else {
        alpha_eval(al, mx, mn, &best);              /* eight values from the extremes */
        alpha_improve(al, mx - mn, &best);
        if (best.err) {                             /* six values and 0, 255 */
            if (lo > hi) lo = hi = 0;               /* only 0 and 255: exact */
            alpha_eval(al, lo, hi, &f);
            alpha_improve(al, mx - mn, &f);
            if (f.err < best.err && 13 * f.worst <= mx - mn + 13) best = f;
        }
    }
    out[0] = (u8)best.a0;
    out[1] = (u8)best.a1;
    for (v = 0, k = 0; k < 8; k++) v |= (u32)best.idx[k] << 3 * k;
    out[2] = (u8)v, out[3] = (u8)(v >> 8), out[4] = (u8)(v >> 16);
    for (v = 0, k = 0; k < 8; k++) v |= (u32)best.idx[k + 8] << 3 * k;
    out[5] = (u8)v, out[6] = (u8)(v >> 8), out[7] = (u8)(v >> 16);
}

/* ------------------------------------------------------------ the interface */

void gl_dxt_encode(u32 th, const u8 rgba[64], u8 *block)
{
    if (!ready) gl_dxt_init();
    switch (th) {
    case GL_TH_DXT1_RGB:
        encode_colour(rgba, K_RGB, block);
        break;
    case GL_TH_DXT1:
        encode_colour(rgba, K_RGBA, block);
        break;
    case GL_TH_DXT3:
        encode_alpha3(rgba, block);
        encode_colour(rgba, K_FOUR, block + 8);
        break;
    case GL_TH_DXT5:
        encode_alpha5(rgba, block);
        encode_colour(rgba, K_FOUR, block + 8);
        break;
    }
}

void gl_dxt_encode_row(u32 th, const u8 *rows, u32 stride, u32 w, u32 h, u8 *blocks)
{
    u8 t[64];
    u32 bx, x, y, bytes = gl_th_bytes(th);
    if (gl_th_block(th) != 4 || !w || !h || h > 4) return;
    for (bx = 0; bx < (w + 3) / 4; bx++) {
        u32 vw = w - 4 * bx < 4 ? w - 4 * bx : 4;
        for (y = 0; y < 4; y++)
            for (x = 0; x < 4; x++) memcpy(t + 4 * (4 * y + x), rows + (y % h) * stride + 4 * (4 * bx + x % vw), 4);
        gl_dxt_encode(th, t, blocks + bx * bytes);
    }
}

void gl_dxt_decode_row(u32 th, const u8 *blocks, u32 w, u32 h, u8 *rows, u32 stride)
{
    u8 t[64];
    u32 bx, x, y, bytes = gl_th_bytes(th);
    if (gl_th_block(th) != 4 || h > 4) return;
    for (bx = 0; bx < (w + 3) / 4; bx++) {
        u32 vw = w - 4 * bx < 4 ? w - 4 * bx : 4;
        gl_dxt_decode(th, blocks + bx * bytes, t);
        for (y = 0; y < h; y++)
            for (x = 0; x < vw; x++) memcpy(rows + y * stride + 4 * (4 * bx + x), t + 4 * (4 * y + x), 4);
    }
}
