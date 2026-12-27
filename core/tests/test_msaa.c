/* SPDX-License-Identifier: MIT */
/* test_msaa.c - the multisampling model (core/msaa.c) against Mesa's nv50
 * driver (docs/history/plans/fsaa-plan.md 1.1-1.5): levels, block shifts and
 * modes, the PTE kinds, surface sizes, the sample positions, the triangle
 * coverage the conformance scenes expect, the 2D blit parameters of the
 * resolve (nv50_blit_eng2d's formulas, the two-pass 8x decomposition) and
 * of the replication upload, the video memory cost table, and the
 * transparency antialiasing decision (docs/history/plans/transparency-aa-plan.md
 * TD1-TD12). No hardware, no fake card. */
#include "testcore.h"
#include "msaa.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"

static void test_levels(void)
{
    static const u32 in[] = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 16, 0xffffffffu };
    static const u32 out[] = { 1, 1, 2, 2, 4, 4, 4, 8, 8, 8, 8 };
    u32 i;
    for (i = 0; i < sizeof in / sizeof in[0]; i++) CHECK_EQ(nv50_ms_level(in[i]), out[i]);
    CHECK_EQ(NV50_MS_MAX, 8);
    /* nv50_miptree_init_ms_mode: 2x = 2x1 (MS2), 4x = 2x2 (MS4), 8x = 4x2 (MS8) */
    CHECK_EQ(nv50_ms_shift_x(1), 0); CHECK_EQ(nv50_ms_shift_y(1), 0);
    CHECK_EQ(nv50_ms_shift_x(2), 1); CHECK_EQ(nv50_ms_shift_y(2), 0);
    CHECK_EQ(nv50_ms_shift_x(4), 1); CHECK_EQ(nv50_ms_shift_y(4), 1);
    CHECK_EQ(nv50_ms_shift_x(8), 2); CHECK_EQ(nv50_ms_shift_y(8), 1);
    CHECK_EQ(nv50_ms_mode(1), NV50_3D_MULTISAMPLE_MODE_1X1);
    CHECK_EQ(nv50_ms_mode(2), NV50_3D_MULTISAMPLE_MODE_2X1);
    CHECK_EQ(nv50_ms_mode(4), NV50_3D_MULTISAMPLE_MODE_2X2);
    CHECK_EQ(nv50_ms_mode(8), NV50_3D_MULTISAMPLE_MODE_4X2);
    CHECK_EQ(nv50_ms_mode(0), 0);
    CHECK_EQ(nv50_ms_mode(3), NV50_3D_MULTISAMPLE_MODE_2X1);
    /* the mode numbers Mesa uses (MS1..MS8 = 0..3, and 1 << mode = samples) */
    CHECK_EQ(NV50_3D_MULTISAMPLE_MODE_2X1, 1);
    CHECK_EQ(NV50_3D_MULTISAMPLE_MODE_2X2, 2);
    CHECK_EQ(NV50_3D_MULTISAMPLE_MODE_4X2, 3);
}

/* nv50_mt_choose_storage_type with the compression bits masked off */
static void test_kinds(void)
{
    CHECK_EQ(nv50_ms_kind(0x70, 32, 1), 0x70);
    CHECK_EQ(nv50_ms_kind(0x70, 32, 2), 0x70);
    CHECK_EQ(nv50_ms_kind(0x70, 32, 4), 0x78);     /* Mesa 0xf8 & ~0x180 */
    CHECK_EQ(nv50_ms_kind(0x70, 32, 8), 0x79);     /* 0xf9 & ~0x180 */
    /* 16-bit colour (B5G6R5): 0x70 at every count (miptree.c case 16) */
    CHECK_EQ(nv50_ms_kind(0x70, 16, 1), 0x70);
    CHECK_EQ(nv50_ms_kind(0x70, 16, 2), 0x70);
    CHECK_EQ(nv50_ms_kind(0x70, 16, 4), 0x70);
    CHECK_EQ(nv50_ms_kind(0x70, 16, 8), 0x70);
    CHECK_EQ(nv50_ms_kind(0x70, 8, 8), 0x70);
    CHECK_EQ(nv50_ms_kind(0x40, 32, 1), 0x40);
    CHECK_EQ(nv50_ms_kind(0x40, 32, 2), 0x41);
    CHECK_EQ(nv50_ms_kind(0x40, 32, 4), 0x42);
    CHECK_EQ(nv50_ms_kind(0x40, 32, 8), 0x43);
    CHECK_EQ(nv50_ms_kind(0x60, 64, 2), 0x61);
    CHECK_EQ(nv50_ms_kind(0x60, 64, 4), 0x62);
    CHECK_EQ(nv50_ms_kind(0x60, 64, 8), 0x63);
    CHECK_EQ(nv50_ms_kind(0x20, 32, 1), 0x20);
    CHECK_EQ(nv50_ms_kind(0x20, 32, 2), 0x21);
    CHECK_EQ(nv50_ms_kind(0x20, 32, 8), NV_G80_STORAGE_TYPE_Z24_S8_MS8);
    CHECK_EQ(nv50_ms_kind(0x78, 32, 4), NV_G80_STORAGE_TYPE_BLOCKLINEAR_32_MS4);
    CHECK_EQ(nv50_ms_kind(0x40, 32, 4), NV_G80_STORAGE_TYPE_Z32_MS4);
    CHECK_EQ(nv50_ms_kind(0x60, 64, 8), NV_G80_STORAGE_TYPE_Z32_S8_X24_MS8);
    CHECK_EQ(nv50_ms_kind(0, 32, 4), 0);           /* pitch stays pitch */
    CHECK_EQ(nv50_ms_kind(0x74, 128, 4), 0x74);    /* 128-bit colour: not ours */
    /* every kind the HAL can ask for is a "no bank swizzle" one the
     * untyped heap takes: mmu/nv50.c nv50_mmu_kind() type 0x01
     * (core/mmu.c nv50_kind[]): 0x20-0x23, 0x40-0x43, 0x60-0x63, 0x70, 0x78, 0x79 */
    CHECK(nv50_mmu_kind_valid(0x20) && nv50_mmu_kind_type(0x20) == 0x01);
    CHECK(nv50_mmu_kind_valid(0x23) && nv50_mmu_kind_type(0x23) == 0x01);
    CHECK(nv50_mmu_kind_valid(0x41) && nv50_mmu_kind_type(0x41) == 0x01);
    CHECK(nv50_mmu_kind_valid(0x43) && nv50_mmu_kind_type(0x43) == 0x01);
    CHECK(nv50_mmu_kind_valid(0x61) && nv50_mmu_kind_type(0x61) == 0x01);
    CHECK(nv50_mmu_kind_valid(0x63) && nv50_mmu_kind_type(0x63) == 0x01);
    CHECK(nv50_mmu_kind_valid(0x78) && nv50_mmu_kind_type(0x78) == 0x01);
    CHECK(nv50_mmu_kind_valid(0x79) && nv50_mmu_kind_type(0x79) == 0x01);
}

static void test_sizes(void)
{
    /* 1024x768x32 at 1x: today's shadow (pitch 4096, 768 rows) */
    CHECK_EQ(nv50_ms_pitch(1024, 32, 1), 4096);
    CHECK_EQ(nv50_ms_rows(768, 1), 768);
    CHECK_EQ(nv50_ms_surface_bytes(1024, 768, 32, 1), 3u << 20);
    /* 2x: twice as wide; 4x: twice as wide and high; 8x: four times as wide, twice as high */
    CHECK_EQ(nv50_ms_surface_bytes(1024, 768, 32, 2), 6u << 20);
    CHECK_EQ(nv50_ms_surface_bytes(1024, 768, 32, 4), 12u << 20);
    CHECK_EQ(nv50_ms_pitch(1024, 32, 8), 16384);
    CHECK_EQ(nv50_ms_rows(768, 8), 1536);
    CHECK_EQ(nv50_ms_surface_bytes(1024, 768, 32, 8), 24u << 20);
    /* 16 bpp halves the colour; Z32_S8 is 8 bytes an element */
    CHECK_EQ(nv50_ms_surface_bytes(1024, 768, 16, 4), 6u << 20);
    CHECK_EQ(nv50_ms_surface_bytes(1024, 768, 64, 4), 24u << 20);
    /* odd sizes: the pitch 64-aligned, the rows to a GOB of 4 */
    CHECK_EQ(nv50_ms_pitch(70, 32, 1), 320);
    CHECK_EQ(nv50_ms_pitch(70, 32, 2), 576);        /* 140 elements x 4 = 560 -> 576 */
    CHECK_EQ(nv50_ms_pitch(70, 16, 8), 576);        /* 280 x 2 = 560 */
    CHECK_EQ(nv50_ms_rows(45, 1), 48);
    CHECK_EQ(nv50_ms_rows(45, 4), 92);              /* 90 -> 92 */
    /* the 8x intermediate: 2w x h at the single-sample kind, nothing below 8x */
    CHECK_EQ(nv50_ms_temp_bytes(1024, 768, 32, 4), 0);
    CHECK_EQ(nv50_ms_temp_bytes(1024, 768, 32, 8), 6u << 20);
    CHECK_EQ(nv50_ms_temp_bytes(1024, 768, 16, 8), 3u << 20);
}

/* nv50_context_get_sample_position and msaa_sample_xy_offsets */
static void test_positions(void)
{
    static const u8 want[15][4] = {
        { 0x8, 0x8, 0, 0 },
        { 0x4, 0x4, 0, 0 }, { 0xc, 0xc, 1, 0 },
        { 0x6, 0x2, 0, 0 }, { 0xe, 0x6, 1, 0 }, { 0x2, 0xa, 0, 1 }, { 0xa, 0xe, 1, 1 },
        { 0x1, 0x7, 0, 0 }, { 0x5, 0x3, 1, 0 }, { 0x3, 0xd, 0, 1 }, { 0x7, 0xb, 1, 1 },
        { 0x9, 0x5, 2, 0 }, { 0xf, 0x1, 3, 0 }, { 0xb, 0xf, 2, 1 }, { 0xd, 0x9, 3, 1 }
    };
    static const u32 levels[4] = { 1, 2, 4, 8 };
    u32 k, i, x, y, ex, ey, n = 0, seen;
    for (k = 0; k < 4; k++) {
        u32 l = levels[k];
        seen = 0;
        for (i = 0; i < l; i++, n++) {
            CHECK(nv50_ms_sample_pos(l, i, &x, &y, &ex, &ey));
            CHECK_EQ(x, want[n][0]);
            CHECK_EQ(y, want[n][1]);
            CHECK_EQ(ex, want[n][2]);
            CHECK_EQ(ey, want[n][3]);
            /* every sample in its own element of the block, inside the pixel */
            CHECK(ex < (1u << nv50_ms_shift_x(l)) && ey < (1u << nv50_ms_shift_y(l)));
            CHECK(!(seen & (1u << (ey * 4 + ex))));
            seen |= 1u << (ey * 4 + ex);
            CHECK(x < 16 && y < 16);
            CHECK_EQ(nv50_ms_sample_at(l, ex, ey), i);
        }
        CHECK(!nv50_ms_sample_pos(l, l, &x, &y, &ex, &ey));
        CHECK_EQ(nv50_ms_sample_at(l, 3, 1), l == 8 ? 7 : -1);
    }
    CHECK(nv50_ms_sample_pos(3, 1, &x, &y, NULL, NULL) && x == 0xc);     /* 3 -> 2x */
    CHECK(nv50_ms_sample_pos(0, 0, &x, &y, NULL, NULL) && x == 8 && y == 8);
    /* 4x: the sum of the positions is the pixel centre (a rotated grid) */
    {
        u32 sx = 0, sy = 0;
        for (i = 0; i < 4; i++) { nv50_ms_sample_pos(4, i, &x, &y, NULL, NULL); sx += x; sy += y; }
        CHECK_EQ(sx, 32);
        CHECK_EQ(sy, 32);
        sx = sy = 0;
        for (i = 0; i < 8; i++) { nv50_ms_sample_pos(8, i, &x, &y, NULL, NULL); sx += x; sy += y; }
        CHECK_EQ(sx, 64);
        CHECK_EQ(sy, 64);
    }
}

/* the coverage the conformance scenes expect: the right triangle (8,8)
 * (56,8) (8,56) in pixels (hypotenuse x + y = 64, sample positions never
 * on it since x16 + y16 is never a multiple of 16 on the table... except
 * where it is, which the function reports) */
static void test_cover(void)
{
    static const s32 tri[3][2] = { { 8 * 16, 8 * 16 }, { 56 * 16, 8 * 16 }, { 8 * 16, 56 * 16 } };
    static const s32 tri_cw[3][2] = { { 8 * 16, 8 * 16 }, { 8 * 16, 56 * 16 }, { 56 * 16, 8 * 16 } };
    static const u32 levels[4] = { 1, 2, 4, 8 };
    u32 k, px, py, l, n, i, x16, y16;
    int edge;
    for (k = 0; k < 4; k++) {
        l = levels[k];
        /* well inside: all; well outside: none */
        CHECK_EQ(nv50_ms_tri_cover(l, tri, 20, 20, &edge), l);
        CHECK_EQ(edge, 0);
        CHECK_EQ(nv50_ms_tri_cover(l, tri, 50, 50, &edge), 0);
        CHECK_EQ(edge, 0);
        CHECK_EQ(nv50_ms_tri_cover(l, tri, 2, 20, NULL), 0);
        CHECK_EQ(nv50_ms_tri_cover(l, tri_cw, 20, 20, NULL), l);        /* winding does not matter */
        /* on the hypotenuse: the samples with x16 + y16 < 16 of pixel (px, 63 - px) are in */
        for (px = 9; px < 55; px++) {
            py = 63 - px;
            n = 0;
            for (i = 0; i < l; i++) {
                nv50_ms_sample_pos(l, i, &x16, &y16, NULL, NULL);
                if (x16 + y16 < 16) n++;
            }
            CHECK_EQ(nv50_ms_tri_cover(l, tri, px, py, &edge), n);
            CHECK_EQ(nv50_ms_tri_cover(l, tri_cw, px, py, &edge), n);
        }
        /* the vertical edge x = 8: pixel 7's samples are all out, pixel 8's all in (x16 > 0) */
        CHECK_EQ(nv50_ms_tri_cover(l, tri, 7, 20, &edge), 0);
        CHECK_EQ(nv50_ms_tri_cover(l, tri, 8, 20, &edge), l);
        CHECK_EQ(edge, 0);
    }
    /* 1x: the pixel centre (8, 8); the hypotenuse pixels have it exactly on
     * the edge (8 + 8 = 16): reported, not counted */
    CHECK_EQ(nv50_ms_tri_cover(1, tri, 30, 33, &edge), 0);
    CHECK_EQ(edge, 1);
    /* 4x on the diagonal: s0 (6,2) and s2 (2,a) in, s1 (e,6) and s3 (a,e) out: 2 of 4 */
    CHECK_EQ(nv50_ms_tri_cover(4, tri, 30, 33, &edge), 2);
    CHECK_EQ(edge, 0);
    /* 2x: s0 (4,4) in, s1 (c,c) out */
    CHECK_EQ(nv50_ms_tri_cover(2, tri, 30, 33, NULL), 1);
    /* 8x: (1,7) (5,3) (3,d) (7,b)... sums 8, 8, 16, 18, 14, 16, 26, 22: in 1 2 5; on edge 3 6 */
    CHECK_EQ(nv50_ms_tri_cover(8, tri, 30, 33, &edge), 3);
    CHECK_EQ(edge, 1);
    /* a sample exactly on an edge is reported and not counted */
    {
        static const s32 t[3][2] = { { 0, 0 }, { 160, 0 }, { 0, 160 } };      /* x + y = 10 pixels */
        CHECK_EQ(nv50_ms_tri_cover(2, t, 5, 4, &edge), 1);       /* (5*16+4) + (4*16+4) = 152 < 160 in; (5*16+c)+(4*16+c) = 168 out */
        CHECK_EQ(edge, 0);
        CHECK_EQ(nv50_ms_tri_cover(1, t, 4, 5, &edge), 0);       /* 72 + 88 = 160: on the edge */
        CHECK_EQ(edge, 1);
    }
}

static void blit_eq(const struct nv50_ms_blit *b, u32 control, u32 dw, u32 dh, u32 sw, u32 sh, u32 du_i, u32 du_f,
                    u32 dv_i, u32 dv_f, s32 sx_i, u32 sx_f, s32 sy_i, u32 sy_f, int line)
{
    if (b->control != control || b->dw != dw || b->dh != dh || b->sw != sw || b->sh != sh || b->du_int != du_i ||
        b->du_frac != du_f || b->dv_int != dv_i || b->dv_frac != dv_f || b->sx_int != sx_i || b->sx_frac != sx_f ||
        b->sy_int != sy_i || b->sy_frac != sy_f) {
        fails++;
        fprintf(stderr, "FAIL %s:%d: blit control %x dst %ux%u src %ux%u du %u.%08x dv %u.%08x sx %d.%08x sy %d.%08x\n",
                __FILE__, line, b->control, b->dw, b->dh, b->sw, b->sh, b->du_int, b->du_frac, b->dv_int, b->dv_frac,
                b->sx_int, b->sx_frac, b->sy_int, b->sy_frac);
    }
}
#define BLIT_EQ(b, ...) blit_eq(b, __VA_ARGS__, __LINE__)

/* nv50_blit_eng2d for a w x h resolve: du_dx = ((w << 32) / w) << src.ms_x
 * = 1 << ms_x elements a pixel, srcx = (0 << ms_x) + (1 << ms_x) / 2 (the
 * block's centre), FILTER_BILINEAR | ORIGIN_CORNER */
static void test_resolve(void)
{
    const u32 bl = NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER;
    struct nv50_ms_blit b;
    CHECK_EQ(NV50_2D_BLIT_CONTROL_FILTER_BILINEAR, 0x10);
    CHECK_EQ(NV50_2D_BLIT_CONTROL_ORIGIN_CORNER, 0x1);
    CHECK_EQ(nv50_ms_resolve_passes(2), 1);
    CHECK_EQ(nv50_ms_resolve_passes(4), 1);
    CHECK_EQ(nv50_ms_resolve_passes(8), 2);
    /* 2x: 2 elements a pixel in x, 1 in y: srcx 1.0, srcy 0.5 */
    nv50_ms_resolve_blit(640, 480, 2, 0, 0, &b);
    BLIT_EQ(&b, bl, 640, 480, 1280, 480, 2, 0, 1, 0, 1, 0, 0, 0x80000000u);
    /* 4x: 2 x 2, srcx = srcy = 1.0 */
    nv50_ms_resolve_blit(1024, 768, 4, 0, 0, &b);
    BLIT_EQ(&b, bl, 1024, 768, 2048, 1536, 2, 0, 2, 0, 1, 0, 1, 0);
    /* 8x pass 0: the 4096 x 1536 surface into the 2048 x 768 intermediate,
     * 2 x 2 per element, origin (1, 1); pass 1: the intermediate as a 2 x
     * 1 surface into the picture */
    nv50_ms_resolve_blit(1024, 768, 8, 0, 0, &b);
    BLIT_EQ(&b, bl, 2048, 768, 4096, 1536, 2, 0, 2, 0, 1, 0, 1, 0);
    nv50_ms_resolve_blit(1024, 768, 8, 1, 0, &b);
    BLIT_EQ(&b, bl, 1024, 768, 2048, 768, 2, 0, 1, 0, 1, 0, 0, 0x80000000u);
    /* the phase F1 sweeps: 1/16 element steps on both axes */
    nv50_ms_resolve_blit(64, 64, 4, 0, 8, &b);
    BLIT_EQ(&b, bl, 64, 64, 128, 128, 2, 0, 2, 0, 1, 0x80000000u, 1, 0x80000000u);
    nv50_ms_resolve_blit(64, 64, 4, 0, -8, &b);
    BLIT_EQ(&b, bl, 64, 64, 128, 128, 2, 0, 2, 0, 0, 0x80000000u, 0, 0x80000000u);
    nv50_ms_resolve_blit(64, 64, 2, 0, -16, &b);
    BLIT_EQ(&b, bl, 64, 64, 128, 64, 2, 0, 1, 0, 0, 0, -1, 0x80000000u);
    nv50_ms_resolve_blit(64, 64, 4, 0, 1, &b);
    BLIT_EQ(&b, bl, 64, 64, 128, 128, 2, 0, 2, 0, 1, 0x10000000u, 1, 0x10000000u);
    /* 1x (nothing to resolve): the identity, which the HAL never emits */
    nv50_ms_resolve_blit(64, 64, 1, 0, 0, &b);
    BLIT_EQ(&b, bl, 64, 64, 64, 64, 1, 0, 1, 0, 0, 0x80000000u, 0, 0x80000000u);
    /* the box mean on the CPU, as the card test and the HAL expect it: a
     * block of 2 x 2 elements e, the tap at its centre with ORIGIN_CORNER
     * weights each element 1/4; check the arithmetic of the two 8x passes
     * on an example (255, 0, 128, 64 | 32, 16, 8, 4) = mean 63.375 -> 63 */
    {
        u32 e[8] = { 255, 0, 128, 64, 32, 16, 8, 4 }, p0 = (e[0] + e[1] + e[4] + e[5] + 2) / 4,
            p1 = (e[2] + e[3] + e[6] + e[7] + 2) / 4, r = (p0 + p1 + 1) / 2, sum = 0, i;
        for (i = 0; i < 8; i++) sum += e[i];
        CHECK_EQ(p0, 76);
        CHECK_EQ(p1, 51);
        CHECK_EQ(r, 64);                        /* two roundings: 1 off the exact 63 */
        CHECK((sum + 4) / 8 == 63);
    }
}

/* The first column, row and corner: which elements of the surface a
 * destination element's bilinear tap reads (ORIGIN_CORNER: position p
 * lies between the centres of elements floor(p - 1/2) and the next), and
 * so which samples each pixel of the picture is the mean of. */
static u32 tap(s32 i, u32 f, u32 step, u32 k, u32 el[2])
{
    u32 p2 = (u32)(i * 2) + (f >> 31) + k * step * 2 - 1;  /* twice (position - 1/2): whole numbers here */
    el[0] = p2 / 2;
    el[1] = p2 / 2 + 1;
    return p2 & 1 ? 2 : 1;
}

static void test_edges(void)
{
    static const u32 lv[3] = { 2, 4, 8 };
    enum { W = 6, H = 5 };
    u32 n, i, k, x, y, a, c;
    for (n = 0; n < 3; n++) {
        u32 l = lv[n], sx = nv50_ms_shift_x(l), sy = nv50_ms_shift_y(l), two = l == 8, bad = 0;
        u32 got[H][2 * W];              /* bit s: sample s of the pixel, per element of the destination */
        struct nv50_ms_blit b;
        memset(got, 0, sizeof got);
        for (i = 0; i <= NV50_MS_EDGE_BLITS; i++) {
            if (i) nv50_ms_edge_blit(W, H, l, i - 1, &b);
            else nv50_ms_resolve_blit(W, H, l, 0, 0, &b);
            CHECK_EQ(b.tw, two ? 2 * W : W);
            CHECK_EQ(b.th, H);
            CHECK_EQ(b.sw, W << sx);
            CHECK_EQ(b.sh, H << sy);
            CHECK_EQ(b.dw, i == 1 || i == 3 ? 1 : b.tw);
            CHECK_EQ(b.dh, i >= 2 ? 1 : b.th);
            for (y = 0; y < b.dh; y++)
                for (x = 0; x < b.dw; x++) {
                    u32 ex[2], ey[2], nx = tap(b.sx_int, b.sx_frac, b.du_int, x, ex), ny = tap(b.sy_int, b.sy_frac, b.dv_int, y, ey);
                    u32 m = 0;
                    for (a = 0; a < nx; a++)
                        for (c = 0; c < ny; c++) {
                            int s;
                            if (ex[a] >> sx != (two ? x / 2 : x) || ey[c] >> sy != y) bad++;    /* another pixel's */
                            s = nv50_ms_sample_at(l, ex[a] & ((1u << sx) - 1), ey[c] & ((1u << sy) - 1));
                            if (s < 0) bad++;
                            else m |= 1u << s;
                        }
                    got[y][x] = m;
                }
        }
        CHECK_EQ(bad, 0);
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++) {
                u32 want = 0, m = two ? got[y][2 * x] | got[y][2 * x + 1] : got[y][x];
                for (k = 0; k < l; k++) {
                    u32 px = 0, py = 0;
                    nv50_ms_sample_pos(l, k, &px, &py, NULL, NULL);
                    if ((x || px > 8) && (y || py > 8)) want |= 1u << k;
                }
                CHECK_EQ(m, want);
            }
    }
}

/* the replication: DU = 1 / N, SRC = -(1/2 - 1/(2N)): element i reads
 * floor(SRC + i / N + 1/2) = floor((i + 1/2) / N) = pixel i / N, never on
 * a half (the engine truncates fractions, docs/history/hardware-2026-12-13.md 2026-11-02) */
static void test_upload(void)
{
    const u32 pt = NV50_2D_BLIT_CONTROL_FILTER_POINT_SAMPLE | NV50_2D_BLIT_CONTROL_ORIGIN_CENTER;
    const u32 pc = NV50_2D_BLIT_CONTROL_FILTER_POINT_SAMPLE | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER;
    struct nv50_ms_blit b;
    u32 i, n, mx;
    CHECK_EQ(NV50_MS_UPLOAD_RULE, NV50_MS_UPLOAD_CENTER);
    nv50_ms_upload_blit(640, 480, 2, NV50_MS_UPLOAD_CENTER, &b);
    BLIT_EQ(&b, pt, 1280, 480, 640, 480, 0, 0x80000000u, 1, 0, -1, 0xc0000000u, 0, 0);
    nv50_ms_upload_blit(640, 480, 4, NV50_MS_UPLOAD_CENTER, &b);
    BLIT_EQ(&b, pt, 1280, 960, 640, 480, 0, 0x80000000u, 0, 0x80000000u, -1, 0xc0000000u, -1, 0xc0000000u);
    nv50_ms_upload_blit(640, 480, 8, NV50_MS_UPLOAD_CENTER, &b);
    BLIT_EQ(&b, pt, 2560, 960, 640, 480, 0, 0x40000000u, 0, 0x80000000u, -1, 0xa0000000u, -1, 0xc0000000u);
    nv50_ms_upload_blit(640, 480, 4, NV50_MS_UPLOAD_CORNER, &b);
    BLIT_EQ(&b, pc, 1280, 960, 640, 480, 0, 0x80000000u, 0, 0x80000000u, 0, 0, 0, 0);
    nv50_ms_upload_blit(640, 480, 1, NV50_MS_UPLOAD_CENTER, &b);
    BLIT_EQ(&b, pt, 640, 480, 640, 480, 1, 0, 1, 0, 0, 0, 0, 0);
    /* the measured rule, element by element, for every level: pixel i >> ms */
    for (mx = 1; mx <= 2; mx++) {
        s64 du, src;
        nv50_ms_upload_blit(16, 16, mx == 1 ? 2 : 8, NV50_MS_UPLOAD_CENTER, &b);
        du = ((s64)b.du_int << 32) | b.du_frac;
        src = ((s64)b.sx_int << 32) | b.sx_frac;
        n = 16u << mx;
        for (i = 0; i < n; i++) {
            s64 pos = src + (s64)i * du + ((s64)1 << 31);     /* SRC + i * DU + 1/2, 32.32 */
            CHECK_EQ((u32)(pos >> 32), i >> mx);
            CHECK((u32)pos != 0);                               /* never exactly on an integer */
        }
    }
}

/* docs/history/plans/fsaa-plan.md 1.5: MB, 32 bpp, double-buffered, Z32
 * (Z32_S8 in brackets): 1024x768 9 (12) / 18 (24) / 36 (48) / 72 + 6 (96 + 6);
 * the intermediate here is one per buffer, so 8x reads 72 + 12 */
static void test_cost(void)
{
    CHECK_EQ(nv50_fsaa_cost(1024, 768, 32, 1, 0, 2) >> 20, 9);
    CHECK_EQ(nv50_fsaa_cost(1024, 768, 32, 1, 1, 2) >> 20, 12);
    CHECK_EQ(nv50_fsaa_cost(1024, 768, 32, 2, 0, 2) >> 20, 18);
    CHECK_EQ(nv50_fsaa_cost(1024, 768, 32, 2, 1, 2) >> 20, 24);
    CHECK_EQ(nv50_fsaa_cost(1024, 768, 32, 4, 0, 2) >> 20, 36);
    CHECK_EQ(nv50_fsaa_cost(1024, 768, 32, 4, 1, 2) >> 20, 48);
    CHECK_EQ(nv50_fsaa_cost(1024, 768, 32, 8, 0, 2) >> 20, 72 + 12);
    CHECK_EQ(nv50_fsaa_cost(1024, 768, 32, 8, 1, 2) >> 20, 96 + 12);
    CHECK_EQ(nv50_fsaa_cost(1280, 1024, 32, 4, 0, 2) >> 20, 60);
    CHECK_EQ(nv50_fsaa_cost(1280, 1024, 32, 4, 1, 2) >> 20, 80);
    CHECK_EQ(nv50_fsaa_cost(1600, 1200, 32, 4, 1, 2) >> 20, 117);
    CHECK_EQ(nv50_fsaa_cost(1600, 1200, 32, 8, 1, 2) >> 20, 234 + 29);
    /* 16 bpp halves the colour part */
    CHECK_EQ(nv50_fsaa_cost(1024, 768, 16, 4, 0, 2) >> 20, 24);
    /* the DirectDraw budget: 240 MB (surface.c vid_total) takes 8x at
     * 1600x1200 with stencil only down at 4x (117 MB); 1024x768 8x fits */
    CHECK_EQ(nv50_fsaa_fit(1600, 1200, 32, 8, 1, 2, 240u << 20), 4);
    CHECK_EQ(nv50_fsaa_fit(1024, 768, 32, 8, 1, 2, 240u << 20), 8);
    CHECK_EQ(nv50_fsaa_fit(1024, 768, 32, 8, 1, 2, 100u << 20), 4);
    CHECK_EQ(nv50_fsaa_fit(1024, 768, 32, 8, 1, 2, 20u << 20), 1);
    CHECK_EQ(nv50_fsaa_fit(1024, 768, 32, 4, 1, 2, 0), 1);
    CHECK_EQ(nv50_fsaa_fit(1024, 768, 32, 1, 1, 2, 0), 1);
    /* one buffer (a game's single back buffer), no overflow at the largest sizes */
    CHECK_EQ(nv50_fsaa_cost(1024, 768, 32, 4, 0, 1) >> 20, 24);
    CHECK(nv50_fsaa_cost(4096, 4096, 64, 8, 1, 8) == 0xffffffffu);
}

/* nv50_taa (docs/history/plans/transparency-aa-plan.md TD1-TD6, TD11): a draw that
 * takes it, then every condition that stops it, one at a time */
static void taa_base(struct nv50_taa_in *in)
{
    in->on = 1;
    in->variant = NV50_TAA_VARIANT_DEFAULT;
    in->samples = 4;
    in->ms_enable = 1;
    in->alpha_test = 1;
    in->func = NV50_3D_ALPHA_TEST_FUNC_GEQUAL;
    in->ref16 = 128u * 257u;
    in->blend_plain = 1;
    in->app_ms_ops = 0;
    in->driver_pass = 0;
}

/* nv50_ms_a2c_mask against card B's measurement (gl-gpu msprobe taa,
 * 2026-12-01): a few of its "step" lines, the orders, and the properties
 * the probe checks (none at 0, all at 255, nested, the 2 x 2 mean within
 * one sample of alpha x N, period 2 x 2) */
static void test_a2c_mask(void)
{
    /* alpha, then the masks at (0,0) (1,0) (0,1) (1,1), x then the stored row */
    static const u32 m4[6][5] = { { 7, 0, 0, 0, 0 }, { 8, 0x08, 0, 0, 0 }, { 24, 0x08, 0, 0, 0x08 },
                                  { 136, 0x0b, 0x09, 0x09, 0x09 }, { 232, 0x0f, 0x0f, 0x0b, 0x0f },
                                  { 248, 0x0f, 0x0f, 0x0f, 0x0f } };
    static const u32 m2[4][5] = { { 16, 0x02, 0, 0, 0 }, { 80, 0x02, 0x01, 0, 0x02 }, { 144, 0x03, 0x01, 0x01, 0x02 },
                                  { 240, 0x03, 0x03, 0x03, 0x03 } };
    static const u32 m8[5][5] = { { 4, 0x40, 0, 0, 0 }, { 68, 0x64, 0x22, 0x44, 0x22 },
                                  { 156, 0x6e, 0x76, 0x6e, 0x76 }, { 220, 0xfe, 0xf7, 0xef, 0x7f },
                                  { 252, 0xff, 0xff, 0xff, 0xff } };
    static const u32 lv[3] = { 2, 4, 8 };
    u32 i, l, a, x, y;
    for (i = 0; i < 6; i++)
        for (x = 0; x < 4; x++) CHECK_EQ(nv50_ms_a2c_mask(4, m4[i][0], x & 1, x >> 1), m4[i][1 + x]);
    for (i = 0; i < 4; i++)
        for (x = 0; x < 4; x++) CHECK_EQ(nv50_ms_a2c_mask(2, m2[i][0], x & 1, x >> 1), m2[i][1 + x]);
    for (i = 0; i < 5; i++)
        for (x = 0; x < 4; x++) CHECK_EQ(nv50_ms_a2c_mask(8, m8[i][0], x & 1, x >> 1), m8[i][1 + x]);
    for (l = 0; l < 3; l++) {
        u32 n = lv[l], full = (1u << n) - 1u;
        for (a = 0; a < 256; a++) {
            u32 sum = 0;
            for (y = 0; y < 4; y++)
                for (x = 0; x < 4; x++) {
                    u32 m = nv50_ms_a2c_mask(n, a, x, y);
                    CHECK_EQ(m & ~full, 0);
                    CHECK_EQ(m, nv50_ms_a2c_mask(n, a, x & 1, y & 1));
                    if (a) CHECK_EQ(nv50_ms_a2c_mask(n, a - 1, x, y) & ~m, 0);
                    if (x < 2 && y < 2) {
                        u32 b = m;
                        while (b) { sum += b & 1u; b >>= 1; }
                    }
                }
            /* the quad's mean within one sample of alpha x N: |sum / 4 - a N / 255| <= 1 */
            CHECK(sum * 255u <= a * n * 4u + 4u * 255u && sum * 255u + 4u * 255u >= a * n * 4u);
        }
        CHECK_EQ(nv50_ms_a2c_mask(n, 0, 0, 0) | nv50_ms_a2c_mask(n, 0, 1, 1), 0);
        CHECK_EQ(nv50_ms_a2c_mask(n, 255, 0, 1), full);
        CHECK_EQ(nv50_ms_a2c_mask(n, 999, 1, 0), full);
    }
    CHECK_EQ(nv50_ms_a2c_mask(1, 127, 0, 0), 0);
    CHECK_EQ(nv50_ms_a2c_mask(1, 128, 0, 0), 1);
}

static void test_taa(void)
{
    static const u32 lv[4] = { 1, 2, 4, 8 };
    /* Direct3D's ALPHAREF (x 257) and GL's floats (x 65535 rounded): the
     * band is 1/4..3/4 inclusive (TD3) */
    static const u32 ref8[7] = { 0, 63, 64, 128, 191, 192, 255 };
    static const u32 ref8_in[7] = { 0, 0, 1, 1, 1, 0, 0 };
    struct nv50_taa_in in;
    u32 i, f;
    /* the default: the sharpened alpha by its derivatives (the owner,
     * 2026-12-02); TaaVariant 2 plain alpha to coverage */
    taa_base(&in);
    CHECK_EQ(nv50_taa(&in), NV50_TAA_A2C | NV50_TAA_SHARPEN);
    CHECK(strcmp(nv50_taa_why(&in), "alpha to coverage of the sharpened alpha, the test replaced") == 0);
    CHECK_EQ(nv50_taa_sharp_width(in.variant), NV50_TAA_SHARP_DERIV);
    in.variant = NV50_TAA_VARIANT_REPLACE;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_A2C);
    CHECK(strcmp(nv50_taa_why(&in), "alpha to coverage, the test replaced") == 0);
    /* no alpha test: nothing, whatever else */
    taa_base(&in);
    in.alpha_test = 0;
    CHECK_EQ(nv50_taa(&in), 0);
    CHECK(strcmp(nv50_taa_why(&in), "no alpha test") == 0);
    in.on = 0;
    CHECK_EQ(nv50_taa(&in), 0);
    /* the switch off (TD8) */
    taa_base(&in);
    in.on = 0;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_TEST);
    CHECK(strcmp(nv50_taa_why(&in), "not taken (the switch is off)") == 0);
    /* the sample counts: never at 1x (TD6) */
    for (i = 0; i < 4; i++) {
        taa_base(&in);
        in.samples = lv[i];
        CHECK_EQ(nv50_taa(&in), lv[i] >= 4 ? NV50_TAA_A2C | NV50_TAA_SHARPEN : NV50_TAA_TEST);   /* 4x and 8x only */
        in.ms_enable = 0;               /* TD5 */
        CHECK_EQ(nv50_taa(&in), NV50_TAA_TEST);
    }
    taa_base(&in);
    in.samples = 1;
    CHECK(strcmp(nv50_taa_why(&in), "not taken (one sample)") == 0);
    in.samples = 2;
    CHECK(strcmp(nv50_taa_why(&in), "not taken (2x: 4x and 8x only)") == 0);
    in.samples = 4;
    in.ms_enable = 0;
    CHECK(strcmp(nv50_taa_why(&in), "not taken (multisampling off)") == 0);
    /* the eight functions: GREATER and GEQUAL only (TD4) */
    for (f = NV50_3D_ALPHA_TEST_FUNC_NEVER; f <= NV50_3D_ALPHA_TEST_FUNC_ALWAYS; f++) {
        taa_base(&in);
        in.func = f;
        CHECK_EQ(nv50_taa(&in), f == NV50_3D_ALPHA_TEST_FUNC_GREATER || f == NV50_3D_ALPHA_TEST_FUNC_GEQUAL
                                    ? NV50_TAA_A2C | NV50_TAA_SHARPEN : NV50_TAA_TEST);
    }
    CHECK(strcmp(nv50_taa_func_name(NV50_3D_ALPHA_TEST_FUNC_GEQUAL), "GEQUAL") == 0);
    CHECK(strcmp(nv50_taa_func_name(NV50_3D_ALPHA_TEST_FUNC_NEVER), "NEVER") == 0);
    CHECK(strcmp(nv50_taa_func_name(NV50_3D_ALPHA_TEST_FUNC_ALWAYS), "ALWAYS") == 0);
    CHECK(strcmp(nv50_taa_func_name(0x1ff), "?") == 0);
    CHECK(strcmp(nv50_taa_func_name(0x208), "?") == 0);
    taa_base(&in);
    in.func = NV50_3D_ALPHA_TEST_FUNC_LESS;
    CHECK(strcmp(nv50_taa_why(&in), "not taken (the function is not GREATER or GEQUAL)") == 0);
    /* the reference band (TD3) */
    for (i = 0; i < 7; i++) {
        taa_base(&in);
        in.ref16 = ref8[i] * 257u;
        CHECK_EQ(nv50_taa(&in), ref8_in[i] ? NV50_TAA_A2C | NV50_TAA_SHARPEN : NV50_TAA_TEST);
        in.func = NV50_3D_ALPHA_TEST_FUNC_GREATER;
        CHECK_EQ(nv50_taa(&in), ref8_in[i] ? NV50_TAA_A2C | NV50_TAA_SHARPEN : NV50_TAA_TEST);
    }
    taa_base(&in);
    in.variant = NV50_TAA_VARIANT_REPLACE;      /* the band's ends, also for plain alpha to coverage */
    in.ref16 = (u32)(0.25 * 65535.0 + 0.5);     /* GL 0.25: in */
    CHECK_EQ(in.ref16, 0x4000);
    CHECK_EQ(nv50_taa(&in), NV50_TAA_A2C);
    in.ref16 = (u32)(0.75 * 65535.0 + 0.5);     /* GL 0.75: in */
    CHECK_EQ(in.ref16, 0xbfff);
    CHECK_EQ(nv50_taa(&in), NV50_TAA_A2C);
    in.ref16 = NV50_TAA_REF_LO - 1;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_TEST);
    CHECK(strcmp(nv50_taa_why(&in), "not taken (reference outside 0.25..0.75)") == 0);
    in.ref16 = NV50_TAA_REF_HI;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_A2C);
    in.ref16 = NV50_TAA_REF_HI + 1;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_TEST);
    /* blending (TD1): off or ONE/ZERO/ADD takes it (taa_base), any other never */
    taa_base(&in);
    in.blend_plain = 0;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_TEST);
    CHECK(strcmp(nv50_taa_why(&in), "not taken (blending)") == 0);
    in.variant = NV50_TAA_VARIANT_REPLACE;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_TEST);
    /* the application's own multisample operations (GL) */
    taa_base(&in);
    in.app_ms_ops = 1;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_TEST);
    CHECK(strcmp(nv50_taa_why(&in), "not taken (the application's alpha to coverage or alpha to one)") == 0);
    /* a driver pass */
    taa_base(&in);
    in.driver_pass = 1;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_TEST);
    CHECK(strcmp(nv50_taa_why(&in), "not taken (a driver pass)") == 0);
    /* TaaVariant 3 with its width; every value not named (1, the old
     * keep, 0x12, 7) is the default */
    taa_base(&in);
    in.variant = NV50_TAA_VARIANT_SHARPEN;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_A2C | NV50_TAA_SHARPEN);
    in.variant = NV50_TAA_VARIANT_SHARPEN | 8u << 8;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_A2C | NV50_TAA_SHARPEN);
    in.samples = 2;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_TEST);
    in.samples = 8;
    in.blend_plain = 0;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_TEST);
    taa_base(&in);
    in.variant = 1;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_A2C | NV50_TAA_SHARPEN);
    in.variant = 0x12;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_A2C | NV50_TAA_SHARPEN);
    in.variant = 7;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_A2C | NV50_TAA_SHARPEN);
    in.variant = NV50_TAA_VARIANT_REPLACE | 4u << 8;
    CHECK_EQ(nv50_taa(&in), NV50_TAA_A2C);
    CHECK_EQ(nv50_taa_sharp_width(NV50_TAA_VARIANT_DEFAULT), NV50_TAA_SHARP_DERIV);
    CHECK_EQ(nv50_taa_sharp_width(NV50_TAA_VARIANT_SHARPEN), NV50_TAA_SHARP_DERIV);
    CHECK_EQ(nv50_taa_sharp_width(NV50_TAA_VARIANT_SHARPEN | 4u << 8), 4);
    CHECK_EQ(nv50_taa_sharp_width(NV50_TAA_VARIANT_SHARPEN | 0xffu << 8), NV50_TAA_SHARP_DERIV);
    CHECK_EQ(nv50_taa_sharp_width(7u | 4u << 8), NV50_TAA_SHARP_DERIV);     /* a width only with 3 */
    /* the smallest 8-bit alpha the test passes: Direct3D's ALPHAREF r
     * gives r under GEQUAL, r + 1 under GREATER; GL's floats by 257 a
     * against ref16 */
    for (i = 0; i < 255; i++) {
        CHECK_EQ(nv50_taa_pass8(NV50_3D_ALPHA_TEST_FUNC_GEQUAL, i * 257u), i);
        CHECK_EQ(nv50_taa_pass8(NV50_3D_ALPHA_TEST_FUNC_GREATER, i * 257u), i + 1);
    }
    CHECK_EQ(nv50_taa_pass8(NV50_3D_ALPHA_TEST_FUNC_GEQUAL, 32768), 128);     /* GL 0.5: 127/255 < 0.5 <= 128/255 */
    CHECK_EQ(nv50_taa_pass8(NV50_3D_ALPHA_TEST_FUNC_GREATER, 32768), 128);
    CHECK_EQ(nv50_taa_pass8(NV50_3D_ALPHA_TEST_FUNC_GEQUAL, 0x4000), 64);     /* GL 0.25: 63.75 */
    CHECK_EQ(nv50_taa_pass8(NV50_3D_ALPHA_TEST_FUNC_GREATER, 0x4000), 64);
    CHECK_EQ(nv50_taa_pass8(NV50_3D_ALPHA_TEST_FUNC_GEQUAL, 0xbfff), 192);    /* GL 0.75: 191.25 */
}

/* the sharpened alpha's model (msaa.h nv50_taa_sharp_alpha8) against the
 * formula in doubles: sat((a - c) k + 128/255), c = (4 P - 1) / 1020 */
static void test_taa_sharp(void)
{
    static const u32 width[4] = { 4, 8, 3, NV50_TAA_SHARP_DERIV };
    static const u32 fws[5] = { 0, 1, 17, 36, 255 };
    u32 w, a, p, f, lo, hi, amb = 0, n = 0;
    for (w = 0; w < 4; w++)
        for (f = 0; f < (width[w] == NV50_TAA_SHARP_DERIV ? 5u : 1u); f++)
            for (p = 64; p < 194; p += 7)
                for (a = 0; a < 256; a++) {
                    double c = (4.0 * p - 1.0) / 1020.0, k, v;
                    k = width[w] != NV50_TAA_SHARP_DERIV ? (double)width[w]
                      : fws[f] ? 255.0 / fws[f] : (double)NV50_TAA_SHARP_EPS;
                    v = ((a / 255.0 - c) * k + 128.0 / 255.0) * 255.0;
                    v = v < 0.0 ? 0.0 : v > 255.0 ? 255.0 : v;
                    lo = nv50_taa_sharp_alpha8(a, p, width[w], fws[f], &hi);
                    n++;
                    if (lo != hi) {
                        amb++;
                        CHECK(hi == lo + 1 && v > lo + 0.48 && v < lo + 0.52);
                    } else {
                        CHECK(lo == (u32)(v + 0.5));
                    }
                }
    /* an even width never lands half-way; P covers more than half, P - 1
     * less; fwidth 0 is the test's step */
    for (p = 64; p < 193; p++) {
        CHECK_EQ(nv50_taa_sharp_alpha8(p, p, 4, 0, &hi), 129);
        CHECK_EQ(hi, 129);
        CHECK_EQ(nv50_taa_sharp_alpha8(p - 1, p, 4, 0, NULL), 125);
        CHECK_EQ(nv50_taa_sharp_alpha8(p, p, 8, 0, NULL), 130);
        CHECK_EQ(nv50_taa_sharp_alpha8(p, p, NV50_TAA_SHARP_DERIV, 0, NULL), 255);
        CHECK_EQ(nv50_taa_sharp_alpha8(p - 1, p, NV50_TAA_SHARP_DERIV, 0, NULL), 0);
    }
    CHECK_EQ(nv50_taa_sharp_alpha8(0, 128, 4, 0, NULL), 0);
    CHECK_EQ(nv50_taa_sharp_alpha8(255, 128, 4, 0, NULL), 255);
    CHECK(amb < n / 64);                /* the quarter step keeps nearly every value off half-way */
}

int main(void)
{
    test_levels();
    test_kinds();
    test_sizes();
    test_positions();
    test_cover();
    test_resolve();
    test_edges();
    test_upload();
    test_cost();
    test_a2c_mask();
    test_taa();
    test_taa_sharp();
    if (fails) {
        fprintf(stderr, "test_msaa: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_msaa: ok\n");
    return 0;
}
