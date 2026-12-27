/* SPDX-License-Identifier: MIT */
/* test_g3d_pal.c - pushbuf/g3d_pal.c (docs/history/plans/paletted.md 3.1, 4.1)
 * against its definition, restated here byte by byte:
 *   - a word's bytes in memory are B, G, R, A for G3D_TF_BGRA8 and R, G,
 *     B, A for G3D_TF_RGBA8, for random components;
 *   - g3d_pal_table: every index of tables of every width from 1 to 256
 *     (powers of two) reads the entry at index & (width - 1), in both
 *     orders, with random entries and alpha;
 *   - g3d_pal_table_dd: DirectDraw PALETTEENTRYs with and without alpha
 *     (peFlags as alpha, or 0xff), every index, ranges that start inside
 *     the table and run past its end (dropped), the rest left alone;
 *   - g3d_pal_row: rows of every width from 1 to 4096 at every offset of
 *     the indices modulo 4, all 256 indices in each row, no word written
 *     past the row. */
#include "g3d_pal.h"
#include "g3d_tex.h"
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; if (fails < 20) { fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } } while (0)

static u32 seed = 12345;
static u32 rnd(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

/* the bytes of word w as it lies in memory */
static void bytes_of(u32 w, u8 *b)
{
    memcpy(b, &w, 4);
}

static void test_word(void)
{
    u32 i;
    for (i = 0; i < 2000; i++) {
        u32 r = rnd() & 255u, g = rnd() & 255u, b = rnd() & 255u, a = rnd() & 255u;
        u8 m[4];
        bytes_of(g3d_pal_word(G3D_TF_BGRA8, r, g, b, a), m);
        CHECK(m[0] == b && m[1] == g && m[2] == r && m[3] == a, "BGRA8 %u %u %u %u: %u %u %u %u", r, g, b, a, m[0],
              m[1], m[2], m[3]);
        bytes_of(g3d_pal_word(G3D_TF_RGBA8, r, g, b, a), m);
        CHECK(m[0] == r && m[1] == g && m[2] == b && m[3] == a, "RGBA8 %u %u %u %u: %u %u %u %u", r, g, b, a, m[0],
              m[1], m[2], m[3]);
    }
    /* components beyond a byte keep their low bits only */
    CHECK(g3d_pal_word(G3D_TF_BGRA8, 0x1ff, 0x100, 0x2ff, 0x180) == 0x80ff00ffu, "masked components");
}

static void test_table(void)
{
    static u8 rgba[G3D_PAL_N * 4];
    static u32 t[G3D_PAL_N];
    u32 width, i, k, tf;
    for (tf = 0; tf < 2; tf++) {
        u32 fmt = tf ? G3D_TF_RGBA8 : G3D_TF_BGRA8;
        for (width = 1; width <= 256; width <<= 1) {
            for (i = 0; i < sizeof rgba; i++) rgba[i] = (u8)rnd();
            for (i = 0; i < G3D_PAL_N; i++) t[i] = 0xdeadbeefu;
            g3d_pal_table(t, fmt, rgba, width);
            for (i = 0; i < G3D_PAL_N; i++) {
                const u8 *e = rgba + (i & (width - 1)) * 4;
                u8 m[4], want[4];
                bytes_of(t[i], m);
                if (tf) { want[0] = e[0]; want[1] = e[1]; want[2] = e[2]; }
                else { want[0] = e[2]; want[1] = e[1]; want[2] = e[0]; }
                want[3] = e[3];
                for (k = 0; k < 4 && m[k] == want[k]; k++)
                    ;
                CHECK(k == 4, "%s width %u index %u: %02x%02x%02x%02x, want %02x%02x%02x%02x", tf ? "RGBA8" : "BGRA8",
                      width, i, m[0], m[1], m[2], m[3], want[0], want[1], want[2], want[3]);
            }
        }
    }
}

static void test_dd(void)
{
    static u8 pe[G3D_PAL_N * 4];
    static u32 t[G3D_PAL_N];
    u32 i, alpha, start, n;
    for (alpha = 0; alpha < 2; alpha++) {
        for (i = 0; i < sizeof pe; i++) pe[i] = (u8)rnd();
        g3d_pal_table_dd(t, 0, pe, G3D_PAL_N, (int)alpha);
        for (i = 0; i < G3D_PAL_N; i++) {
            u8 m[4];
            bytes_of(t[i], m);
            CHECK(m[0] == pe[i * 4 + 2] && m[1] == pe[i * 4 + 1] && m[2] == pe[i * 4] &&
                  m[3] == (alpha ? pe[i * 4 + 3] : 0xff),
                  "dd alpha %u index %u", alpha, i);
        }
    }
    /* a range: only its entries change, the ones past 256 are dropped */
    for (start = 0; start < G3D_PAL_N; start += 37) {
        for (n = 0; n <= 300; n += 61) {
            for (i = 0; i < G3D_PAL_N; i++) t[i] = 0x11223344u + i;
            for (i = 0; i < sizeof pe; i++) pe[i] = (u8)rnd();
            g3d_pal_table_dd(t, start, pe, n, 1);
            for (i = 0; i < G3D_PAL_N; i++) {
                int in = i >= start && i < start + n;
                u32 want = in ? g3d_pal_word(G3D_TF_BGRA8, pe[(i - start) * 4], pe[(i - start) * 4 + 1],
                                             pe[(i - start) * 4 + 2], pe[(i - start) * 4 + 3])
                              : 0x11223344u + i;
                CHECK(t[i] == want, "dd range %u+%u index %u: %08x, want %08x", start, n, i, t[i], want);
            }
        }
    }
}

static void test_row(void)
{
    static u8 idx[4096 + 8];
    static u32 dst[4096 + 8], t[G3D_PAL_N];
    u32 w, off, i, bad;
    for (i = 0; i < G3D_PAL_N; i++) t[i] = rnd() | (rnd() << 24);
    for (w = 1; w <= 4096; w++) {
        for (off = 0; off < 4; off++) {
            for (i = 0; i < w; i++) idx[off + i] = (u8)(i < 256 ? i : rnd());
            for (i = 0; i < w + 4; i++) dst[i] = 0x5a5a5a5au;
            g3d_pal_row(dst, idx + off, w, t);
            for (bad = 0, i = 0; i < w; i++) bad += dst[i] != t[idx[off + i]];
            CHECK(!bad, "row of %u at offset %u: %u texels wrong", w, off, bad);
            for (bad = 0, i = w; i < w + 4; i++) bad += dst[i] != 0x5a5a5a5au;
            CHECK(!bad, "row of %u at offset %u: %u words written past it", w, off, bad);
        }
    }
}

int main(void)
{
    test_word();
    test_table();
    test_dd();
    test_row();
    printf("test_g3d_pal: %d checks, %d failures\n", checks, fails);
    if (!fails) printf("ok\n");
    return fails ? 1 : 0;
}
