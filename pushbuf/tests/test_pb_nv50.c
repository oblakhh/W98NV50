/* test_pb_nv50.c - the 2D emitters of pb_nv50.c: word counts against their
 * *_WORDS constants and the method order the 2D class needs. */
#include "pb.h"
#include "pb_nv50.h"
#include "nv50_classes.h"
#include "hw/nv50_2d.h"
#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static u32 ctrl[1024];

/* The value written to method m of subchannel 2D in words [from, to). */
static int find(const u32 *w, u32 from, u32 to, u32 mthd, u32 *val)
{
    u32 i = from;
    while (i < to) {
        u32 h = w[i], n = (h >> 18) & 0x7ff, m = h & 0x1ffc, k;
        int ni = (h >> 29) == 2;
        if (((h >> 13) & 7) != NV50_SUBCH_2D) { i += 1 + n; continue; }
        for (k = 0; k < n; k++)
            if ((ni ? m : m + 4 * k) == mthd) {
                *val = w[i + 1 + k];
                return (int)(i + 1 + k);
            }
        i += 1 + n;
    }
    return -1;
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

    start = p.cur;
    pb_nv50_2d_color_key(&p, 1, NV50_2D_COLOR_KEY_FORMAT_32BPP, 0x00ff00ffu);
    CHECK(p.cur - start == PB_NV50_2D_COLOR_KEY_WORDS);
    CHECK(find(ring, start, p.cur, NV50_2D_COLOR_KEY_FORMAT, &v) >= 0 && v == NV50_2D_COLOR_KEY_FORMAT_32BPP);
    CHECK(find(ring, start, p.cur, NV50_2D_COLOR_KEY, &v) >= 0 && v == 0x00ff00ffu);
    pos = find(ring, start, p.cur, NV50_2D_COLOR_KEY_ENABLE, &v);
    CHECK(pos >= 0 && v == 1);

    if (fails) return 1;
    printf("test_pb_nv50: ok\n");
    return 0;
}
