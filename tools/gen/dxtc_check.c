/* SPDX-License-Identifier: MIT */
/*
 * dxtc_check.c - `make dxtc-check` (docs/history/plans/s3tc-plan.md WP1): gl/dxtc.c's
 * encoder against libtxc_dxtn, the encoder Mesa ships
 * (ref/mesa/src/util/format/texcompress_s3tc_tmp.h, MIT, compiled here as
 * it is), over a corpus of images and their mip chains down to 1x1, both
 * judged by the card's decode (gl/tests/dxtref.c, DXTREF_CARD; the
 * appendix's arithmetic is printed beside it).
 *
 * The corpus: ten images made here (gradients, noise, smooth noise,
 * alpha edges over garbage colours, text, checkers, bricks, a glow on
 * black, sinusoids, a radial ramp), 256x256, and the PAM files (P7,
 * RGB or RGB_ALPHA, 8 bits) named on the command line
 * (tools/gen/dxtc_corpus.py makes them from a game's archives). Both
 * encoders see the same 4x4 blocks: a partial block of a level 1 or 2
 * texels wide is filled as gl_dxt_encode_row fills it (Mesa's own path,
 * util_format_dxtn_pack_rgba_8unorm, also encodes whole 4x4 blocks), and
 * only the level's texels are judged:
 * - RGB DXT1: red, green, blue;
 * - RGBA DXT1: red, green, blue of the texels with alpha 128 or more
 *   (the others are black by the format), alpha of all;
 * - DXT3, DXT5: the four channels.
 *
 * Fails when the mean squared error of gl/dxtc.c exceeds 1.1 times
 * libtxc_dxtn's in any format, over the corpus or as the geometric mean of
 * the images' ratios (the noise image alone would dominate the corpus's
 * sum), or when gl_dxt_decode disagrees with
 * dxtref's decode of any block either encoder wrote. Needs ref/ (rule 4:
 * no build does).
 */
#include "dxtc.h"
#include "dxtref.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

/* what texcompress_s3tc_tmp.h needs besides glapi.h's types and enums
 * (its util/glheader.h is an empty file made by the Makefile) */
#define UNUSED __attribute__((unused))
#define UNREACHABLE(why) abort()
#include "util/format/texcompress_s3tc_tmp.h"

#define RATIO_MAX 1.1

static const u32 ths[4] = { GL_TH_DXT1_RGB, GL_TH_DXT1, GL_TH_DXT3, GL_TH_DXT5 };
static const GLenum gls[4] = { GL_COMPRESSED_RGB_S3TC_DXT1_EXT, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT,
                               GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT };
static const int refs[4] = { DXTREF_DXT1_RGB, DXTREF_DXT1, DXTREF_DXT3, DXTREF_DXT5 };
static const char *const names[4] = { "DXT1 RGB", "DXT1 RGBA", "DXT3", "DXT5" };

struct image {
    char name[64];
    int w, h;
    unsigned char *px;              /* RGBA */
};

/* squared errors and samples: [encoder][format][decode][channel] */
static double sse[2][4][2][4], cnt[4][4];
static double img_sse[2][4];        /* the current image's, card decode, all channels */
static double luma[2][4];           /* red, green, blue weighted 0.299, 0.587, 0.114 (card decode) */
static double log_ratio[4], worst_ratio[4];
static char worst_name[4][64];
static int nratio[4];
static double secs[2][4];
static long decode_bad, blocks;

static unsigned rs = 1;
static unsigned rnd(void)
{
    rs ^= rs << 13;
    rs ^= rs >> 17;
    rs ^= rs << 5;
    return rs;
}

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

static int clamp(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

/* ------------------------------------------------------------ the made images */

static struct image *new_image(const char *name, int w, int h)
{
    struct image *im = calloc(1, sizeof *im);
    snprintf(im->name, sizeof im->name, "%s", name);
    im->w = w, im->h = h;
    im->px = calloc((size_t)w * h, 4);
    return im;
}

static void set(struct image *im, int x, int y, int r, int g, int b, int a)
{
    unsigned char *p = im->px + 4 * ((size_t)y * im->w + x);
    p[0] = (unsigned char)clamp(r), p[1] = (unsigned char)clamp(g), p[2] = (unsigned char)clamp(b), p[3] = (unsigned char)clamp(a);
}

/* a smooth random field: bilinear between the points of a (n+1)^2 grid */
static void field(int n, int *grid)
{
    int i;
    for (i = 0; i < (n + 1) * (n + 1); i++) grid[i] = (int)(rnd() & 255);
}

static int field_at(int n, const int *grid, int x, int y, int size)
{
    int cx = x * n / size, cy = y * n / size, fx = x * n % size, fy = y * n % size;
    int a = grid[cy * (n + 1) + cx], b = grid[cy * (n + 1) + cx + 1];
    int c = grid[(cy + 1) * (n + 1) + cx], d = grid[(cy + 1) * (n + 1) + cx + 1];
    int top = a * (size - fx) + b * fx, bot = c * (size - fx) + d * fx;
    return (top * (size - fy) + bot * fy) / (size * size);
}

/* a sine of a turn's fraction t/1024 as -256..256, by a parabola pair (enough for texture) */
static int sine(int t)
{
    int x;
    t &= 1023;
    x = t & 511;
    x = x * (512 - x) / 256;            /* 0..256 */
    return t < 512 ? x : -x;
}

static int made(struct image **out)
{
    static const char glyph_rows = 7;
    struct image *im;
    int n = 0, x, y, i, S = 256;
    int g1[17 * 17], g2[17 * 17], g3[17 * 17], g4[17 * 17];

    im = new_image("gradient", S, S);
    for (y = 0; y < S; y++)
        for (x = 0; x < S; x++) set(im, x, y, x, y, (x + y) / 2, 255 - x);
    out[n++] = im;

    im = new_image("radial", S, S);
    for (y = 0; y < S; y++)
        for (x = 0; x < S; x++) {
            int dx = x - 128, dy = y - 100, d = dx * dx + dy * dy;
            int v = 255 - d / 100;
            set(im, x, y, v, v * 3 / 4, 255 - v / 2, v);
        }
    out[n++] = im;

    im = new_image("noise", S, S);
    for (y = 0; y < S; y++)
        for (x = 0; x < S; x++) set(im, x, y, (int)(rnd() & 255), (int)(rnd() & 255), (int)(rnd() & 255), (int)(rnd() & 255));
    out[n++] = im;

    im = new_image("smooth", S, S);
    field(16, g1), field(16, g2), field(16, g3), field(8, g4);
    for (y = 0; y < S; y++)
        for (x = 0; x < S; x++)
            set(im, x, y, field_at(16, g1, x, y, S) + (int)(rnd() % 9) - 4, field_at(16, g2, x, y, S) + (int)(rnd() % 9) - 4,
                field_at(16, g3, x, y, S) + (int)(rnd() % 9) - 4, field_at(8, g4, x, y, S));
    out[n++] = im;

    /* discs of a colour over transparent garbage, edges a two-texel ramp */
    im = new_image("alpha-edges", S, S);
    for (y = 0; y < S; y++)
        for (x = 0; x < S; x++) {
            int best = 1 << 30, col = 0;
            for (i = 0; i < 6; i++) {
                int cx = 30 + i * 40, cy = 40 + (i * 71) % 180, dx = x - cx, dy = y - cy, d = dx * dx + dy * dy - (20 + i * 4) * (20 + i * 4);
                if (d < best) best = d, col = i;
            }
            {
                int a = best <= -80 ? 255 : best >= 80 ? 0 : (80 - best) * 255 / 160;
                if (a) set(im, x, y, 60 + col * 30, 200 - col * 25, 40 + (col * 97) % 200, a);
                else set(im, x, y, (int)(rnd() & 255), (int)(rnd() & 255), (int)(rnd() & 255), 0);
            }
        }
    out[n++] = im;

    /* text: random 5x7 glyphs at twice their size, white on black with
     * alpha the brightness (a console font), and red on dark grey */
    im = new_image("text", S, S);
    {
        int cell, gx, gy;
        for (y = 0; y < S; y++)
            for (x = 0; x < S; x++) set(im, x, y, y < 128 ? 0 : 40, y < 128 ? 0 : 40, y < 128 ? 0 : 40, y < 128 ? 0 : 255);
        for (cell = 0; cell < (S / 12) * (S / 16); cell++) {
            unsigned bits = rnd();
            int ox = (cell % (S / 12)) * 12, oy = (cell / (S / 12)) * 16;
            for (gy = 0; gy < glyph_rows; gy++)
                for (gx = 0; gx < 5; gx++) {
                    int on = (bits >> ((gy * 5 + gx) % 32) & 1) && ((gx + gy + cell) % 3);
                    int sx, sy;
                    if (!on) continue;
                    for (sy = 0; sy < 2; sy++)
                        for (sx = 0; sx < 2; sx++) {
                            int px = ox + 1 + 2 * gx + sx, py = oy + 1 + 2 * gy + sy;
                            if (py < 128) set(im, px, py, 255, 255, 255, 255);
                            else set(im, px, py, 220, 30, 20, 255);
                        }
                }
        }
        /* soften: one pass of a 2x2 box on the top half (antialiased glyphs) */
        for (y = 0; y < 127; y++)
            for (x = 0; x < S - 1; x++) {
                unsigned char *p = im->px + 4 * (y * S + x);
                int v = (p[0] + p[4] + p[4 * S] + p[4 * S + 4]) / 4;
                p[0] = p[1] = p[2] = p[3] = (unsigned char)v;
            }
    }
    out[n++] = im;

    im = new_image("checkers", S, S);
    for (y = 0; y < S; y++)
        for (x = 0; x < S; x++) {
            int c8 = ((x / 8) ^ (y / 8)) & 1, c3 = ((x / 3) + (y / 3)) & 1;
            if (y < 128) set(im, x, y, c8 ? 230 : 30, c8 ? 40 : 160, c8 ? 40 : 220, 255);
            else set(im, x, y, c3 ? 250 : 10, c3 ? 250 : 10, c3 ? 0 : 128, c3 ? 255 : 64);
        }
    out[n++] = im;

    im = new_image("bricks", S, S);
    for (y = 0; y < S; y++)
        for (x = 0; x < S; x++) {
            int row = y / 16, bx = (x + (row & 1) * 16) % 32, by = y % 16, mortar = bx < 2 || by < 2;
            int nz = (int)(rnd() % 31) - 15, tone = ((x + (row & 1) * 16) / 32 * 37 + row * 53) % 40;
            if (mortar) set(im, x, y, 150 + nz / 2, 145 + nz / 2, 135 + nz / 2, 255);
            else set(im, x, y, 140 + tone + nz, 60 + tone / 2 + nz, 40 + nz, 255);
        }
    out[n++] = im;

    /* a glow on black (an additive effect texture) */
    im = new_image("glow", S, S);
    for (y = 0; y < S; y++)
        for (x = 0; x < S; x++) {
            int dx = x - 128, dy = y - 128, d = dx * dx + dy * dy, v = 255 * 2000 / (2000 + d);
            if (v < 24) v = 0;
            set(im, x, y, v, v * 2 / 3, v / 4, 255);
        }
    out[n++] = im;

    im = new_image("sines", S, S);
    for (y = 0; y < S; y++)
        for (x = 0; x < S; x++)
            set(im, x, y, 128 + sine(x * 12) / 3 + sine(y * 7) / 4, 128 + sine((x + y) * 9) / 2, 128 + sine(x * 3 - y * 13) / 2,
                128 + sine(y * 5) / 2);
    out[n++] = im;
    return n;
}

/* ------------------------------------------------------------ PAM files */

static struct image *read_pam(const char *path)
{
    FILE *f = fopen(path, "rb");
    char line[256];
    const char *base;
    int w = 0, h = 0, depth = 0, maxval = 0, x, y;
    struct image *im;
    if (!f) return NULL;
    if (!fgets(line, sizeof line, f) || strncmp(line, "P7", 2)) {
        fclose(f);
        return NULL;
    }
    while (fgets(line, sizeof line, f) && strncmp(line, "ENDHDR", 6)) {
        sscanf(line, "WIDTH %d", &w);
        sscanf(line, "HEIGHT %d", &h);
        sscanf(line, "DEPTH %d", &depth);
        sscanf(line, "MAXVAL %d", &maxval);
    }
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || (depth != 3 && depth != 4) || maxval != 255) {
        fclose(f);
        return NULL;
    }
    base = strrchr(path, '/');
    im = new_image(base ? base + 1 : path, w, h);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            unsigned char p[4] = { 0, 0, 0, 255 };
            if (fread(p, 1, (size_t)depth, f) != (size_t)depth) {
                fclose(f);
                return NULL;
            }
            memcpy(im->px + 4 * ((size_t)y * w + x), p, 4);
        }
    fclose(f);
    return im;
}

/* ------------------------------------------------------------ the comparison */

/* the next level: 2x2 boxes (a side of 1 stays 1) */
static struct image *half(const struct image *im)
{
    int w = im->w > 1 ? im->w / 2 : 1, h = im->h > 1 ? im->h / 2 : 1, x, y, c;
    struct image *o = new_image(im->name, w, h);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            for (c = 0; c < 4; c++) {
                int x0 = im->w > 1 ? 2 * x : x, y0 = im->h > 1 ? 2 * y : y, x1 = im->w > 1 ? x0 + 1 : x0, y1 = im->h > 1 ? y0 + 1 : y0;
                const unsigned char *p = im->px;
                int s = p[4 * (y0 * im->w + x0) + c] + p[4 * (y0 * im->w + x1) + c] + p[4 * (y1 * im->w + x0) + c] +
                        p[4 * (y1 * im->w + x1) + c];
                o->px[4 * (y * w + x) + c] = (unsigned char)((s + 2) / 4);
            }
    return o;
}

/* one level in one format by both encoders */
static void level(const struct image *im, int f)
{
    int bw = (im->w + 3) / 4, bh = (im->h + 3) / 4, bx, by, e, x, y, c, d;
    unsigned bytes = dxtref_block_bytes(refs[f]);
    unsigned char *out[2];
    out[0] = malloc((size_t)bw * bh * bytes);
    out[1] = malloc((size_t)bw * bh * bytes);
    /* gl/dxtc.c, a row of blocks at a time as gl/ calls it */
    {
        double t0 = now();
        for (by = 0; by < bh; by++) {
            int rows = im->h - 4 * by < 4 ? im->h - 4 * by : 4;
            gl_dxt_encode_row(ths[f], im->px + (size_t)4 * by * 4 * im->w, (u32)(4 * im->w), (u32)im->w, (u32)rows,
                              out[0] + (size_t)by * bw * bytes);
        }
        secs[0][f] += now() - t0;
    }
    /* libtxc_dxtn, a 4x4 block at a time of the same texels */
    {
        double t0 = now();
        for (by = 0; by < bh; by++)
            for (bx = 0; bx < bw; bx++) {
                GLubyte t[64];
                int vw = im->w - 4 * bx < 4 ? im->w - 4 * bx : 4, vh = im->h - 4 * by < 4 ? im->h - 4 * by : 4;
                for (y = 0; y < 4; y++)
                    for (x = 0; x < 4; x++) memcpy(t + 4 * (4 * y + x), im->px + 4 * ((size_t)(4 * by + y % vh) * im->w + 4 * bx + x % vw), 4);
                tx_compress_dxtn(4, 4, 4, t, gls[f], out[1] + ((size_t)by * bw + bx) * bytes, 0);
            }
        secs[1][f] += now() - t0;
    }
    for (e = 0; e < 2; e++)
        for (by = 0; by < bh; by++)
            for (bx = 0; bx < bw; bx++) {
                const unsigned char *blk = out[e] + ((size_t)by * bw + bx) * bytes;
                unsigned char dec[2][64], mine[64];
                gl_dxt_decode(ths[f], blk, mine);
                dxtref_block(refs[f], DXTREF_CARD, blk, dec[0]);
                dxtref_block(refs[f], DXTREF_SPEC, blk, dec[1]);
                blocks++;
                if (memcmp(mine, dec[0], 64)) {
                    if (!decode_bad) fprintf(stderr, "dxtc-check: gl_dxt_decode differs from dxtref (%s)\n", names[f]);
                    decode_bad++;
                }
                for (y = 0; y < 4 && 4 * by + y < im->h; y++)
                    for (x = 0; x < 4 && 4 * bx + x < im->w; x++) {
                        const unsigned char *s = im->px + 4 * ((size_t)(4 * by + y) * im->w + 4 * bx + x);
                        for (c = 0; c < 4; c++) {
                            if (c == 3 ? f == 0 : f == 1 && s[3] < 128) continue;
                            if (e == 0) cnt[f][c] += 1;
                            for (d = 0; d < 2; d++) {
                                int diff = s[c] - dec[d][4 * (4 * y + x) + c];
                                sse[e][f][d][c] += diff * diff;
                                if (d == 0) img_sse[e][f] += diff * diff;
                                if (d == 0 && c < 3) luma[e][f] += (c == 0 ? 0.299 : c == 1 ? 0.587 : 0.114) * diff * diff;
                            }
                        }
                    }
            }
    free(out[0]);
    free(out[1]);
}

static double mse(int e, int f, int d)
{
    double s = 0, n = 0;
    int c;
    for (c = 0; c < 4; c++) s += sse[e][f][d][c], n += cnt[f][c];
    return n ? s / n : 0;
}

int main(int argc, char **argv)
{
    struct image *imgs[256];
    int n, i, f, fail = 0, verbose = 0;
    gl_dxt_init();
    n = made(imgs);
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v")) {
            verbose = 1;
            continue;
        }
        if (n < 256 && (imgs[n] = read_pam(argv[i])) != NULL) n++;
        else fprintf(stderr, "dxtc-check: %s: not read (P7, 8 bits, RGB or RGB_ALPHA)\n", argv[i]);
    }
    printf("dxtc-check: %d images and their mip chains; gl/dxtc.c against libtxc_dxtn (Mesa), the card's decode\n", n);
    for (i = 0; i < n; i++) {
        struct image *lv = imgs[i];
        memset(img_sse, 0, sizeof img_sse);
        for (;;) {
            struct image *next;
            for (f = 0; f < 4; f++) level(lv, f);
            if (lv->w == 1 && lv->h == 1) break;
            next = half(lv);
            if (lv != imgs[i]) {
                free(lv->px);
                free(lv);
            }
            lv = next;
        }
        for (f = 0; f < 4; f++) {
            /* the image's ratio; an image both encode exactly counts 1 */
            double r = img_sse[1][f] ? img_sse[0][f] / img_sse[1][f] : img_sse[0][f] ? 100.0 : 1.0;
            log_ratio[f] += log(r);
            nratio[f]++;
            if (r > worst_ratio[f]) worst_ratio[f] = r, snprintf(worst_name[f], sizeof worst_name[f], "%s", imgs[i]->name);
        }
        if (verbose || i < 10)
            printf("  %-40s %4dx%-4d ours/Mesa: %.3f %.3f %.3f %.3f\n", imgs[i]->name, imgs[i]->w, imgs[i]->h,
                   img_sse[0][0] / (img_sse[1][0] ? img_sse[1][0] : 1), img_sse[0][1] / (img_sse[1][1] ? img_sse[1][1] : 1),
                   img_sse[0][2] / (img_sse[1][2] ? img_sse[1][2] : 1), img_sse[0][3] / (img_sse[1][3] ? img_sse[1][3] : 1));
    }
    if (n > 10 && !verbose) printf("  ... (-v prints every image)\n");
    printf("  %-10s %-36s %-36s %s\n", "format", "mse ours (r g b a) card", "mse Mesa (r g b a) card", "ratio (appendix's decode)");
    for (f = 0; f < 4; f++) {
        double r = mse(0, f, 0) / mse(1, f, 0), rs_ = mse(0, f, 1) / mse(1, f, 1);
        int c;
        printf("  %-10s", names[f]);
        for (c = 0; c < 4; c++) printf(" %7.2f", cnt[f][c] ? sse[0][f][0][c] / cnt[f][c] : 0.0);
        printf("   ");
        for (c = 0; c < 4; c++) printf(" %7.2f", cnt[f][c] ? sse[1][f][0][c] / cnt[f][c] : 0.0);
        printf("    %.3f (%.3f)%s\n", r, rs_, r > RATIO_MAX ? "  FAIL" : "");
        if (r > RATIO_MAX) fail = 1;
    }
    printf("  %-10s %-24s %-34s %s\n", "format", "images: geometric mean", "worst image", "luma-weighted colour mse ours/Mesa");
    for (f = 0; f < 4; f++) {
        double g = exp(log_ratio[f] / nratio[f]);
        printf("  %-10s %-24.3f %.3f %-28s %.3f%s\n", names[f], g, worst_ratio[f], worst_name[f], luma[0][f] / luma[1][f],
               g > RATIO_MAX ? "  FAIL" : "");
        if (g > RATIO_MAX) fail = 1;
    }
    for (f = 0; f < 4; f++)
        printf("  %-10s encoder time: ours %.3f s, Mesa %.3f s\n", names[f], secs[0][f], secs[1][f]);
    printf("dxtc-check: %ld blocks decoded; gl_dxt_decode against dxtref: %ld differ\n", blocks, decode_bad);
    if (decode_bad) fail = 1;
    printf("dxtc-check: %s (bound: ours at most %.1f times Mesa's mean squared error a format)\n", fail ? "FAILED" : "ok", RATIO_MAX);
    return fail;
}
