/* SPDX-License-Identifier: MIT */
/* test_g3d_cb.c - the constant-buffer method sequences of g3d.c: g3d_init
 * defines and binds the HAL's four buffers once (CB_DEF_ADDRESS_HIGH/LOW,
 * CB_DEF_SET, SET_PROGRAM_CB, as Mesa's nv50_screen_init_hwctx), and an
 * upload (g3d_cb_data) is CB_ADDR plus one non-incrementing CB_DATA packet
 * and nothing else. Until 2026-11-08 the HAL re-defined and re-bound a
 * buffer before every upload, and the draw still running picked up the
 * next draw's constants (docs/history/hardware-2026-12-13.md: 3DMark2001's Advanced Pixel
 * Shader water in warp-sized blocks of another draw's c0). */
#include "pb.h"
#include "g3d.h"
#include "nv50_classes.h"
#include "hw/nv50_defs.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static u32 ctrl[1024];

/* The k-th (0-based) value written to method m of the 3D subchannel in
 * words [from, to), or -1; *val gets it. */
static int nth(const u32 *w, u32 from, u32 to, u32 mthd, u32 k, u32 *val)
{
    u32 i = from;
    while (i < to) {
        u32 h = w[i], n = (h >> 18) & 0x7ff, m = h & 0x1ffc, j;
        int ni = (h >> 29) == 2;
        if (((h >> 13) & 7) != NV50_SUBCH_3D) { i += 1 + n; continue; }
        for (j = 0; j < n; j++)
            if ((ni ? m : m + 4 * j) == mthd) {
                if (k == 0) { *val = w[i + 1 + j]; return (int)(i + 1 + j); }
                k--;
            }
        i += 1 + n;
    }
    return -1;
}

static int count(const u32 *w, u32 from, u32 to, u32 mthd)
{
    u32 v;
    int n = 0;
    while (nth(w, from, to, mthd, (u32)n, &v) >= 0) n++;
    return n;
}

/* the one definition and binding of buffer buf in [from, to): address,
 * size, stage and c-space */
static void check_def(const u32 *w, u32 from, u32 to, u32 buf, u64 addr, u32 size, int fragment, u32 space)
{
    u32 v, k, lo, hi;
    int at = -1, pos, found = 0;
    for (k = 0; (pos = nth(w, from, to, NV50_3D_CB_DEF_SET, k, &v)) >= 0; k++)
        if ((v >> 16) == buf) {
            found++;
            at = pos;
            CHECK((v & 0xffff) == size);
        }
    CHECK(found == 1);
    if (at < 0) return;
    /* the address words come right before CB_DEF_SET in the same packet */
    hi = w[at - 2];
    lo = w[at - 1];
    CHECK(hi == (u32)(addr >> 32) && lo == (u32)addr);
    found = 0;
    for (k = 0; nth(w, from, to, NV50_3D_SET_PROGRAM_CB, k, &v) >= 0; k++)
        if (((v >> 12) & 0x7f) == buf) {
            found++;
            CHECK((v & 1) == 1);
            CHECK(((v >> 8) & 0xf) == space);
            CHECK(((v >> 4) & 0xf) == (fragment ? 3u : 0u));
        }
    CHECK(found == 1);
}

int main(void)
{
    static u32 ring[4096], ib[64], fence[1024];
    static const u32 data[3] = { 0x3f800000u, 0x3f000000u, 0x3e800000u };
    struct g3d_bufs b;
    struct pb p;
    u32 start, v, i;
    int pos;

    pb_init_ptrs(&p, ring, 0x2000000ull, sizeof ring, ib, 0x3000000ull, 32, (volatile u8 *)ctrl, fence,
                 0x4000000ull, 3);

    /* the HAL's init: four buffers defined and bound, each once */
    memset(&b, 0, sizeof b);
    b.code = 0x10000000ull;
    b.tls = 0x10200000ull;
    b.stack = 0x10300000ull;
    b.txc = 0x10400000ull;
    b.cb = 0x1234500000ull;
    start = p.cur;
    g3d_init(&p, &b);
    CHECK(count(ring, start, p.cur, NV50_3D_CB_DEF_SET) == 4);
    CHECK(count(ring, start, p.cur, NV50_3D_SET_PROGRAM_CB) == 4);
    check_def(ring, start, p.cur, G3D_CB_VS_USER, b.cb + (u64)G3D_CB_VS_USER * G3D_CB_MAX, G3D_CB_VS_USER_SIZE, 0,
              SH_NV50_CB_USER);
    check_def(ring, start, p.cur, G3D_CB_FS_USER, b.cb + (u64)G3D_CB_FS_USER * G3D_CB_MAX, G3D_CB_FS_USER_SIZE, 1,
              SH_NV50_CB_USER);
    check_def(ring, start, p.cur, G3D_CB_FS_AUX, b.cb + (u64)G3D_CB_FS_AUX * G3D_CB_MAX, G3D_CB_AUX_SIZE, 1,
              SH_NV50_CB_AUX);
    check_def(ring, start, p.cur, G3D_CB_VS_AUX, b.cb + (u64)G3D_CB_VS_AUX * G3D_CB_MAX, G3D_CB_AUX_SIZE, 0,
              SH_NV50_CB_AUX);
    CHECK(G3D_CB_VS_USER_SIZE % 256 == 0 && G3D_CB_FS_USER_SIZE % 256 == 0 && G3D_CB_AUX_SIZE % 256 == 0);
    CHECK(G3D_CB_VS_USER_SIZE <= G3D_CB_MAX && G3D_CB_AUX_SIZE <= G3D_CB_MAX);
    CHECK(count(ring, start, p.cur, NV50_3D_CB_DATA(0)) == 0);     /* init writes no constants */

    /* an upload: CB_ADDR and one non-incrementing CB_DATA packet of `fill`
     * words (the data, then zeros); no definition, no binding */
    start = p.cur;
    g3d_cb_data(&p, G3D_CB_FS_USER, 0, data, 3, G3D_CB_FS_USER_SIZE / 4);
    CHECK(count(ring, start, p.cur, NV50_3D_CB_DEF_SET) == 0);
    CHECK(count(ring, start, p.cur, NV50_3D_CB_DEF_ADDRESS_HIGH) == 0);
    CHECK(count(ring, start, p.cur, NV50_3D_SET_PROGRAM_CB) == 0);
    pos = nth(ring, start, p.cur, NV50_3D_CB_ADDR, 0, &v);
    CHECK(pos >= 0 && v == (0u << 8 | G3D_CB_FS_USER));
    pos = nth(ring, start, p.cur, NV50_3D_CB_DATA(0), 0, &v);
    CHECK(pos >= 0 && v == data[0]);
    if (pos >= 0) {
        u32 h = ring[pos - 1];
        CHECK((h >> 29) == 2 && ((h >> 18) & 0x7ff) == G3D_CB_FS_USER_SIZE / 4);   /* non-incrementing, fill words */
        CHECK(ring[pos + 1] == data[1] && ring[pos + 2] == data[2]);
        for (i = 3; i < G3D_CB_FS_USER_SIZE / 4; i++) CHECK(ring[pos + (int)i] == 0);
    }
    /* every CB_DATA word is in that one packet */
    CHECK(count(ring, start, p.cur, NV50_3D_CB_DATA(0)) == (int)(G3D_CB_FS_USER_SIZE / 4));

    /* a partial upload at a word offset, fill below the data: no zeros */
    start = p.cur;
    g3d_cb_data(&p, G3D_CB_VS_USER, 8, data, 3, 0);
    pos = nth(ring, start, p.cur, NV50_3D_CB_ADDR, 0, &v);
    CHECK(pos >= 0 && v == (8u << 8 | G3D_CB_VS_USER));
    pos = nth(ring, start, p.cur, NV50_3D_CB_DATA(0), 0, &v);
    CHECK(pos >= 0 && ((ring[pos - 1] >> 18) & 0x7ff) == 3);

    /* without a cb address g3d_init leaves the buffers to the client
     * (the shader runner binds a slot per program) */
    b.cb = 0;
    start = p.cur;
    g3d_init(&p, &b);
    CHECK(count(ring, start, p.cur, NV50_3D_CB_DEF_SET) == 0);
    CHECK(count(ring, start, p.cur, NV50_3D_SET_PROGRAM_CB) == 0);

    if (fails) return 1;
    printf("test_g3d_cb: ok\n");
    return 0;
}
