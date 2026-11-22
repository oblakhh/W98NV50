/* SPDX-License-Identifier: MIT */
/* test_pb_nv50.c - the 2D emitters of pb_nv50.c: word counts against their
 * *_WORDS constants and the method order the 2D class needs; the M2MF
 * band copy's offsets and positions. */
#include "pb.h"
#include "pb_nv50.h"
#include "nv50_classes.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_m2mf.h"
#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static u32 ctrl[1024];

/* The value written to method m of subchannel sub in words [from, to). */
static int find_sub(const u32 *w, u32 from, u32 to, u32 sub, u32 mthd, u32 *val)
{
    u32 i = from;
    while (i < to) {
        u32 h = w[i], n = (h >> 18) & 0x7ff, m = h & 0x1ffc, k;
        int ni = (h >> 29) == 2;
        if (((h >> 13) & 7) != sub) { i += 1 + n; continue; }
        for (k = 0; k < n; k++)
            if ((ni ? m : m + 4 * k) == mthd) {
                *val = w[i + 1 + k];
                return (int)(i + 1 + k);
            }
        i += 1 + n;
    }
    return -1;
}

/* the value of the n-th write (from 0) of method m of subchannel sub in
 * words [from, to): 1, or 0 if there are fewer */
static int nth_sub(const u32 *w, u32 from, u32 to, u32 sub, u32 mthd, u32 n, u32 *val)
{
    u32 i = from;
    while (i < to) {
        u32 h = w[i], cnt = (h >> 18) & 0x7ff, m = h & 0x1ffc, k;
        int ni = (h >> 29) == 2;
        if (((h >> 13) & 7) == sub)
            for (k = 0; k < cnt; k++)
                if ((ni ? m : m + 4 * k) == mthd && n-- == 0) {
                    *val = w[i + 1 + k];
                    return 1;
                }
        i += 1 + cnt;
    }
    return 0;
}

static int find(const u32 *w, u32 from, u32 to, u32 mthd, u32 *val)
{
    return find_sub(w, from, to, NV50_SUBCH_2D, mthd, val);
}

int main(void)
{
    static u32 ring[1024], ib[64], fence[1024];
    struct pb p;
    u32 v, start;
    int last, pos;

    pb_init_ptrs(&p, ring, 0x2000000ull, sizeof ring, ib, 0x3000000ull, 32, (volatile u8 *)ctrl, fence,
                 0x4000000ull, 3);

    start = p.cur;
    pb_nv50_2d_blit_scaled(&p, 10, 20, 300, 200, 0, 0x80000000u, 2, 0x40000000u, 5, 0x1000u, 7, 0x2000u);
    CHECK(p.cur - start == PB_NV50_2D_BLIT_SCALED_WORDS);
    CHECK(find(ring, start, p.cur, NV50_2D_BLIT_DST_W, &v) >= 0 && v == 300);
    CHECK(find(ring, start, p.cur, NV50_2D_BLIT_DU_DX_FRACT, &v) >= 0 && v == 0x80000000u);
    CHECK(find(ring, start, p.cur, NV50_2D_BLIT_DU_DX_INT, &v) >= 0 && v == 0);
    CHECK(find(ring, start, p.cur, NV50_2D_BLIT_DV_DY_INT, &v) >= 0 && v == 2);
    CHECK(find(ring, start, p.cur, NV50_2D_BLIT_SRC_X_INT, &v) >= 0 && v == 5);
    CHECK(find(ring, start, p.cur, NV50_2D_BLIT_SRC_Y_FRACT, &v) >= 0 && v == 0x2000u);
    last = find(ring, start, p.cur, NV50_2D_BLIT_SRC_Y_INT, &v);
    CHECK(last == (int)p.cur - 1 && v == 7);    /* SRC_Y_INT starts the blit: the last word */

    CHECK(find(ring, start, p.cur, NV50_2D_BLIT_CONTROL, &v) >= 0 &&
          v == (NV50_2D_BLIT_CONTROL_FILTER_POINT_SAMPLE | NV50_2D_BLIT_CONTROL_ORIGIN_CENTER));

    /* the multisample resolve (core/msaa.h): bilinear, corner origin, a
     * negative source origin pushed as two's complement */
    start = p.cur;
    pb_nv50_2d_blit_ctl(&p, NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER, 0, 0, 64, 64,
                        2, 0, 2, 0, -1, 0xc0000000u, 1, 0);
    CHECK(p.cur - start == PB_NV50_2D_BLIT_CTL_WORDS);
    CHECK(find(ring, start, p.cur, NV50_2D_BLIT_CONTROL, &v) >= 0 && v == 0x11);
    CHECK(find(ring, start, p.cur, NV50_2D_BLIT_DU_DX_INT, &v) >= 0 && v == 2);
    CHECK(find(ring, start, p.cur, NV50_2D_BLIT_SRC_X_INT, &v) >= 0 && v == 0xffffffffu);
    CHECK(find(ring, start, p.cur, NV50_2D_BLIT_SRC_X_FRACT, &v) >= 0 && v == 0xc0000000u);
    last = find(ring, start, p.cur, NV50_2D_BLIT_SRC_Y_INT, &v);
    CHECK(last == (int)p.cur - 1 && v == 1);

    start = p.cur;
    pb_nv50_2d_blit(&p, 1, 2, 3, 4, 5, 6);
    CHECK(p.cur - start == PB_NV50_2D_BLIT_WORDS);

    /* a block-linear surface: one layer, and slice 5 of a 3D level of 16 slices */
    start = p.cur;
    pb_nv50_2d_surface_tiled(&p, 0, 0x123456000ull, 0x30, 640, 480, 0xcf);
    CHECK(p.cur - start == PB_NV50_2D_SURFACE_WORDS);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_FORMAT, &v) >= 0 && v == 0xcf);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_LINEAR, &v) >= 0 && v == 0);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_BLOCK_DIMENSIONS, &v) >= 0 && v == 0x30);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_DEPTH, &v) >= 0 && v == 1);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_LAYER, &v) >= 0 && v == 0);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_WIDTH, &v) >= 0 && v == 640);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_HEIGHT, &v) >= 0 && v == 480);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_ADDRESS_HIGH, &v) >= 0 && v == 1);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_ADDRESS_LOW, &v) >= 0 && v == 0x23456000u);
    start = p.cur;
    pb_nv50_2d_surface_tiled3d(&p, 0, 0x123456000ull, 0x420, 16, 5, 64, 48, 0xcf);
    CHECK(p.cur - start == PB_NV50_2D_SURFACE_WORDS);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_BLOCK_DIMENSIONS, &v) >= 0 && v == 0x420);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_DEPTH, &v) >= 0 && v == 16);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_LAYER, &v) >= 0 && v == 5);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_WIDTH, &v) >= 0 && v == 64);
    CHECK(find(ring, start, p.cur, NV50_2D_DST_HEIGHT, &v) >= 0 && v == 48);
    start = p.cur;
    pb_nv50_2d_surface_tiled3d(&p, 1, 0x7000ull, 0x310, 8, 0, 8, 8, 0xe8);
    CHECK(p.cur - start == PB_NV50_2D_SURFACE_WORDS);
    CHECK(find(ring, start, p.cur, NV50_2D_SRC_FORMAT, &v) >= 0 && v == 0xe8);
    CHECK(find(ring, start, p.cur, NV50_2D_SRC_LINEAR, &v) >= 0 && v == 0);
    CHECK(find(ring, start, p.cur, NV50_2D_SRC_BLOCK_DIMENSIONS, &v) >= 0 && v == 0x310);
    CHECK(find(ring, start, p.cur, NV50_2D_SRC_DEPTH, &v) >= 0 && v == 8);
    CHECK(find(ring, start, p.cur, NV50_2D_SRC_LAYER, &v) >= 0 && v == 0);
    CHECK(find(ring, start, p.cur, NV50_2D_SRC_ADDRESS_LOW, &v) >= 0 && v == 0x7000u);

    start = p.cur;
    pb_nv50_2d_color_key(&p, 1, NV50_2D_COLOR_KEY_FORMAT_32BPP, 0x00ff00ffu);
    CHECK(p.cur - start == PB_NV50_2D_COLOR_KEY_WORDS);
    CHECK(find(ring, start, p.cur, NV50_2D_COLOR_KEY_FORMAT, &v) >= 0 && v == NV50_2D_COLOR_KEY_FORMAT_32BPP);
    CHECK(find(ring, start, p.cur, NV50_2D_COLOR_KEY, &v) >= 0 && v == 0x00ff00ffu);
    pos = find(ring, start, p.cur, NV50_2D_COLOR_KEY_ENABLE, &v);
    CHECK(pos >= 0 && v == 1);

    /* M2MF: rows 150..299 of a 1600x1200 Z32 surface, block-linear (tile
     * mode 0) to pitch-linear: the band starts at row 150 on both sides */
    start = p.cur;
    pb_nv50_m2mf_rows(&p, 0x2000000000ull, 6400, 0, 0x40000000ull, 0, 0, 1600, 1200, 150, 150, 4);
    CHECK(p.cur - start <= PB_NV50_M2MF_RECT_WORDS);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, &v) >= 0 && v == 0x40000000u);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_OUT, &v) >= 0 && v == 150u * 6400u);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_OUT_HIGH, &v) >= 0 && v == 0x20);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_IN, &v) >= 0 && v == 150u << 16);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_OUT, &v) < 0);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_LINE_COUNT, &v) >= 0 && v == 150);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, &v) >= 0 && v == 6400);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_HEIGHT_IN, &v) >= 0 && v == 1200);
    /* and back: pitch-linear rows 300..449 into the block-linear surface */
    start = p.cur;
    pb_nv50_m2mf_rows(&p, 0x40000000ull, 0, 0, 0x2000000000ull, 6400, 0, 1600, 1200, 300, 150, 4);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, &v) >= 0 && v == 300u * 6400u);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_OUT, &v) >= 0 && v == 0x40000000u);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_OUT, &v) >= 0 && v == 300u << 16);
    /* the whole surface is one band from row 0: what pb_nv50_m2mf_rect emits */
    start = p.cur;
    pb_nv50_m2mf_rect(&p, 0x2000000000ull, 6400, 0, 0x40000000ull, 0, 0, 1600, 1200, 4);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_OUT, &v) >= 0 && v == 0);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_LINE_COUNT, &v) >= 0 && v == 1200);

    /* a 3 x 5 rectangle at (17, 40) of a 67 x 53 block-linear Z32_S8_X24
     * buffer (8 bytes an element) to the start of a pitch-linear one */
    start = p.cur;
    pb_nv50_m2mf_out(&p, 0x2000000040ull, 64, 0x40000000ull, 0, 67, 53, 17, 40, 3, 5, 8);
    CHECK(p.cur - start == PB_NV50_M2MF_OUT_WORDS);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, &v) >= 0 && v == 0);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_PITCH_IN, &v) >= 0 && v == 67u * 8u);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_HEIGHT_IN, &v) >= 0 && v == 53);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, &v) >= 0 && v == 1);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_PITCH_OUT, &v) >= 0 && v == 64);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, &v) >= 0 && v == 0x40000000u);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_OUT, &v) >= 0 && v == 0x40);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_OUT_HIGH, &v) >= 0 && v == 0x20);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_IN, &v) >= 0 &&
          v == (40u << 16 | 17u * 8u));
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, &v) >= 0 && v == 24);
    CHECK(find_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_LINE_COUNT, &v) >= 0 && v == 5);
    /* 4100 rows: three copies, each from where the last ended */
    start = p.cur;
    pb_nv50_m2mf_out(&p, 0x1000000ull, 128, 0x40000000ull, 0, 16, 8192, 0, 10, 16, 4100, 8);
    CHECK(p.cur - start == PB_NV50_M2MF_OUT_WORDS + 2 * 13);
    CHECK(nth_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_IN, 0, &v) && v == 10u << 16);
    CHECK(nth_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_IN, 1, &v) &&
          v == (10u + 2047u) << 16);
    CHECK(nth_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_IN, 2, &v) &&
          v == (10u + 4094u) << 16);
    CHECK(nth_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_OUT, 1, &v) && v == 0x1000000u + 2047u * 128u);
    CHECK(nth_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_OUT, 2, &v) && v == 0x1000000u + 4094u * 128u);
    CHECK(nth_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_LINE_COUNT, 1, &v) && v == 2047);
    CHECK(nth_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_LINE_COUNT, 2, &v) && v == 6);
    CHECK(!nth_sub(ring, start, p.cur, NV50_SUBCH_M2MF, NV50_M2MF_LINE_COUNT, 3, &v));

    if (fails) return 1;
    printf("test_pb_nv50: ok\n");
    return 0;
}
