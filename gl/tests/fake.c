/* SPDX-License-Identifier: MIT */
/*
 * fake.c - see fake.h.
 */
#include "fake.h"
#include "pb.h"
#include "nv50_classes.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_m2mf.h"
#include "hw/nv50_defs.h"
#include "msaa.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RING_WORDS (1u << 18)           /* 1 MiB, as the ICD's channel (4.3) */
#define IB_N 2048u
#define RING_GPU  0x10000000ull
#define IB_GPU    0x20000000ull
#define FENCE_GPU 0x30000000ull

static u32 ring[RING_WORDS], ib[IB_N * 2], ctrl[0x2000 / 4], fence_page[1024];
static struct pb pb;

struct fbo { gpu_addr gpu; u64 size; u8 *cpu; u32 handle; u32 kind, flags; };
static struct fbo bos[4096];
static u32 nbos, next_handle;
static gpu_addr next_va;

void *fake_cpu(struct fake *f, gpu_addr a)
{
    u32 i;
    (void)f;
    for (i = 0; i < nbos; i++)
        if (bos[i].cpu && a >= bos[i].gpu && a < bos[i].gpu + bos[i].size) return bos[i].cpu + (a - bos[i].gpu);
    return NULL;
}

/* ------------------------------------------------------------ the models */

static u32 bpp_of(u32 fmt)
{
    if (fmt == NV_G80_SURFACE_FORMAT_RG32_FLOAT) return 8;  /* GL 1.4's depth copies: a Z32_S8_X24 element (H5) */
    return fmt == NV_G80_SURFACE_FORMAT_B5G6R5_UNORM ? 2 : fmt == NV_G80_SURFACE_FORMAT_R8_UNORM ? 1 : 4;
}

/* byte offset of (x, y) in a surface: pitch-linear, or block-linear with
 * blocks of one GOB (64 B x 4 rows, linear inside) across and 1 << th
 * GOBs down, row-major (docs/hw/3d.md "Layout and storage types"; Mesa's
 * tile_mode th << 4; gpu3d.c surf_off for th 0) */
static u64 surf_off(int tiled, u32 pitch, u32 bpp, u32 x, u32 y, u32 th)
{
    u32 bh = 4u << th, xb = x * bpp;
    if (!tiled) return (u64)y * pitch + xb;
    return ((u64)(y / bh) * (pitch / 64) + xb / 64) * (256u << th) + ((y % bh) / 4) * 256 + (y % 4) * 64 + xb % 64;
}

u64 fake_surf_off(u32 pitch, u32 bpp, u32 tile_mode, u32 x, u32 y)
{
    return surf_off(1, pitch, bpp, x, y, (tile_mode >> 4) & 15);
}

/* The same for slice z of a block-linear 3D level (Mesa's layout_3d,
 * nv50_miptree.c: nv50_miptree_init_layout_tiled, nv50_mt_zslice_offset;
 * written from them, not from pushbuf/g3d_tex.c, which test_gl_tex holds
 * against this). A block is 64 B x (4 << th) rows x (1 << td) slices, th
 * and td the tile mode's bits 4-7 and 8-11: its slices lie one after the
 * other inside it, each as a 2D block; the blocks of a group of 1 << td
 * slices row-major; a group takes the pitch x the level's rows (`height`
 * rounded up to the block's) x (1 << td) bytes, and the groups follow
 * each other. What the card's texture unit, 2D engine and M2MF do with
 * such a level: docs/hw/3d.md "Layout and storage types". */
static u64 surf_off3(u32 pitch, u32 bpp, u32 th, u32 td, u32 height, u32 x, u32 y, u32 z)
{
    u32 bh = 4u << th, xb = x * bpp, rows = (height + bh - 1) / bh * bh;
    u64 block = (u64)64 * bh << td;                 /* a 3D block's bytes */
    u64 group = (u64)pitch * rows << td;            /* 1 << td slices of the level */
    return (z >> td) * group + ((u64)(y / bh) * (pitch / 64) + xb / 64) * block + (z & ((1u << td) - 1)) * (u64)64 * bh +
           (y % bh) * 64 + xb % 64;
}

u64 fake_surf_off3d(u32 pitch, u32 bpp, u32 tile_mode, u32 height, u32 x, u32 y, u32 z)
{
    return surf_off3(pitch, bpp, (tile_mode >> 4) & 15, (tile_mode >> 8) & 15, height, x, y, z);
}

/* a surface of the 2D engine or of M2MF as the methods describe it */
struct surf { int lin; u32 pitch, bpp, th, td, height, layer; };

static u64 soff(const struct surf *s, u32 x, u32 y)
{
    if (s->lin) return (u64)y * s->pitch + (u64)x * s->bpp;
    if (!s->td) return surf_off(1, s->pitch, s->bpp, x, y, s->th);
    return surf_off3(s->pitch, s->bpp, s->th, s->td, s->height, x, y, s->layer);
}

static u32 unorm(u32 bits_f, u32 n)
{
    float f;
    memcpy(&f, &bits_f, 4);
    if (!(f > 0.0f)) return 0;
    if (f > 1.0f) f = 1.0f;
    return (u32)(f * (float)n + 0.5f);
}

/* the block a pixel takes on the targets (MULTISAMPLE_MODE: 1X1, 2X1,
 * 2X2, 4X2; core/msaa.h) */
static void ms_shifts(const struct fake *f, u32 *sx, u32 *sy)
{
    u32 mode = f->last[NV50_SUBCH_3D][NV50_3D_MULTISAMPLE_MODE / 4];
    *sx = mode == NV50_3D_MULTISAMPLE_MODE_4X2 ? 2 : mode ? 1 : 0;
    *sy = mode >= NV50_3D_MULTISAMPLE_MODE_2X2 ? 1 : 0;
}

/* docs/history/plans/msaa-plan.md WP2: does the clear reach element (x, y)? Its
 * sample's bit of MSAA_MASK(0) (bit n sample n, docs/hw/3d.md
 * "Multisampling"). Whether the card applies the mask to CLEAR_BUFFERS is
 * not measured (the HAL and gl/ clear under every sample); the fake takes
 * it, so a clear under a coverage mask shows in the samples */
static int clear_sample(const struct fake *f, u32 x, u32 y)
{
    u32 sx, sy, n, mask = f->last[NV50_SUBCH_3D][NV50_3D_MSAA_MASK(0) / 4];
    int s;
    ms_shifts(f, &sx, &sy);
    n = 1u << (sx + sy);
    if (n == 1) return mask & 1u;
    s = nv50_ms_sample_at(n, x & ((1u << sx) - 1u), y & ((1u << sy) - 1u));
    return s >= 0 && ((mask >> s) & 1u);
}

/* the clear's rectangle in elements: SCREEN_SCISSOR's pixels, every
 * sample of each (docs/hw/3d.md "Multisampling": the clear reaches every
 * element) */
static void clear_rect(const struct fake *f, u32 *x0, u32 *y0, u32 *x1, u32 *y1)
{
    const u32 *m = f->last[NV50_SUBCH_3D];
    u32 sh = m[NV50_3D_SCREEN_SCISSOR_HORIZ / 4], sv = m[NV50_3D_SCREEN_SCISSOR_VERT / 4], sx, sy;
    ms_shifts(f, &sx, &sy);
    *x0 = (sh & 0xffff) << sx;
    *x1 = *x0 + ((sh >> 16) << sx);
    *y0 = (sv & 0xffff) << sy;
    *y1 = *y0 + ((sv >> 16) << sy);
}

static void do_clear(struct fake *f, u32 mode)
{
    const u32 *m = f->last[NV50_SUBCH_3D];
    gpu_addr rt = (u64)m[NV50_3D_RT_ADDRESS_HIGH(0) / 4] << 32 | m[NV50_3D_RT_ADDRESS_HIGH(0) / 4 + 1];
    u32 fmt = m[NV50_3D_RT_FORMAT(0) / 4], bpp = bpp_of(fmt), w = m[NV50_3D_RT_HORIZ(0) / 4] & 0x0fffffff;
    u32 x0, x1, y0, y1, x, y;
    u32 pitch = (w * bpp + 63) & ~63u;
    u8 *base = (u8 *)fake_cpu(f, rt);
    const u32 *cc = &m[NV50_3D_CLEAR_COLOR(0) / 4];
    clear_rect(f, &x0, &y0, &x1, &y1);
    if (!base || !(mode & 0x3c)) return;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            u8 *p = base + surf_off(1, pitch, bpp, x, y, 0);
            if (!clear_sample(f, x, y)) continue;
            if (bpp == 4) {             /* B, G, R, A */
                if (mode & NV50_3D_CLEAR_BUFFERS_B) p[0] = (u8)unorm(cc[2], 255);
                if (mode & NV50_3D_CLEAR_BUFFERS_G) p[1] = (u8)unorm(cc[1], 255);
                if (mode & NV50_3D_CLEAR_BUFFERS_R) p[2] = (u8)unorm(cc[0], 255);
                if (mode & NV50_3D_CLEAR_BUFFERS_A) p[3] = (u8)unorm(cc[3], 255);
            } else {
                u32 v = (u32)p[0] | (u32)p[1] << 8;
                if (mode & NV50_3D_CLEAR_BUFFERS_R) v = (v & 0x07ff) | unorm(cc[0], 31) << 11;
                if (mode & NV50_3D_CLEAR_BUFFERS_G) v = (v & 0xf81f) | unorm(cc[1], 63) << 5;
                if (mode & NV50_3D_CLEAR_BUFFERS_B) v = (v & 0xffe0) | unorm(cc[2], 31);
                p[0] = (u8)v;
                p[1] = (u8)(v >> 8);
            }
        }
}

/* the depth/stencil part of CLEAR_BUFFERS: Z32_S8_X24_FLOAT elements of 8
 * bytes, the depth float in the first four, the stencil in the fifth (as
 * gl/fb.c reads them; docs/hw/3d.md), block-linear tile mode 0 */
static void do_clear_zs(struct fake *f, u32 mode)
{
    const u32 *m = f->last[NV50_SUBCH_3D];
    gpu_addr za = (u64)m[NV50_3D_ZETA_ADDRESS_HIGH / 4] << 32 | m[NV50_3D_ZETA_ADDRESS_LOW / 4];
    u32 w = m[NV50_3D_ZETA_HORIZ / 4], pitch = (w * 8 + 63) & ~63u;
    u32 x0, x1, y0, y1, x, y;
    u8 *base = (u8 *)fake_cpu(f, za);
    clear_rect(f, &x0, &y0, &x1, &y1);
    if (!base || !m[NV50_3D_ZETA_ENABLE / 4] || !(mode & (NV50_3D_CLEAR_BUFFERS_Z | NV50_3D_CLEAR_BUFFERS_S))) return;
    if (m[NV50_3D_ZETA_FORMAT / 4] != NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT) {
        f->bad_blits++;
        return;
    }
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            u8 *p = base + surf_off(1, pitch, 8, x, y, 0);
            if (!clear_sample(f, x, y)) continue;
            if (mode & NV50_3D_CLEAR_BUFFERS_Z) memcpy(p, &m[NV50_3D_CLEAR_DEPTH / 4], 4);
            if (mode & NV50_3D_CLEAR_BUFFERS_S) p[4] = (u8)m[NV50_3D_CLEAR_STENCIL / 4];
        }
}

/* M2MF (pb_nv50_m2mf_rows/_out): LINE_COUNT lines of LINE_LENGTH_IN bytes,
 * each side pitch-linear or block-linear (tile mode 0..5 of 4-row GOBs),
 * the block-linear side from its POSITION (x in bytes); a block-linear
 * side whose tile mode has depth bits is slice POSITION_Z of a 3D level
 * of BLOCKLINEAR_HEIGHT rows (Mesa nv50_m2mf_transfer_rect) */
static void do_m2mf(struct fake *f)
{
    const u32 *m = f->last[NV50_SUBCH_M2MF];
    gpu_addr src = (u64)m[NV50_M2MF_OFFSET_IN_HIGH / 4] << 32 | m[NV50_M2MF_OFFSET_IN / 4];
    gpu_addr dst = (u64)m[NV50_M2MF_OFFSET_OUT_HIGH / 4] << 32 | m[NV50_M2MF_OFFSET_OUT / 4];
    int slin = m[NV50_M2MF_LAYOUT_IN / 4] != 0, dlin = m[NV50_M2MF_LAYOUT_OUT / 4] != 0;
    u32 len = m[NV50_M2MF_LINE_LENGTH_IN / 4], n = m[NV50_M2MF_LINE_COUNT / 4], l, b;
    u32 spos = m[NV50_M2MF_BLOCKLINEAR_POSITION_IN / 4], dpos = m[NV50_M2MF_BLOCKLINEAR_POSITION_OUT / 4];
    u32 sp = slin ? m[NV50_M2MF_PITCH_IN / 4] : (m[NV50_M2MF_BLOCKLINEAR_PITCH_IN / 4] + 63) & ~63u;
    u32 dp = dlin ? m[NV50_M2MF_PITCH_OUT / 4] : (m[NV50_M2MF_BLOCKLINEAR_PITCH_OUT / 4] + 63) & ~63u;
    u32 sth = (m[NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN / 4] >> 4) & 15, dth = (m[NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT / 4] >> 4) & 15;
    u8 *s = (u8 *)fake_cpu(f, src), *d = (u8 *)fake_cpu(f, dst);
    struct surf S, D;
    if (!s || !d) {
        f->bad_blits++;
        return;
    }
    S.lin = slin; S.pitch = sp; S.bpp = 1; S.th = sth;
    S.td = slin ? 0 : (m[NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN / 4] >> 8) & 15;
    S.height = m[NV50_M2MF_BLOCKLINEAR_HEIGHT_IN / 4];
    S.layer = m[NV50_M2MF_BLOCKLINEAR_POSITION_IN_Z / 4];
    D.lin = dlin; D.pitch = dp; D.bpp = 1; D.th = dth;
    D.td = dlin ? 0 : (m[NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT / 4] >> 8) & 15;
    D.height = m[NV50_M2MF_BLOCKLINEAR_HEIGHT_OUT / 4];
    D.layer = m[NV50_M2MF_BLOCKLINEAR_POSITION_OUT_Z / 4];
    if ((S.td && S.layer >= m[NV50_M2MF_BLOCKLINEAR_DEPTH_IN / 4]) || (D.td && D.layer >= m[NV50_M2MF_BLOCKLINEAR_DEPTH_OUT / 4])) {
        f->bad_blits++;                     /* a slice the level does not have */
        return;
    }
    for (l = 0; l < n; l++)
        for (b = 0; b < len; b++) {
            u64 so = slin ? (u64)l * sp + b : soff(&S, (spos & 0xffff) + b, (spos >> 16) + l);
            u64 dof = dlin ? (u64)l * dp + b : soff(&D, (dpos & 0xffff) + b, (dpos >> 16) + l);
            d[dof] = s[so];
        }
    f->m2mf++;
}

/* one channel of a texel as a value of `bits` bits, and back */
static u32 chan_get(const u8 *p, u32 bpp, u32 k, u32 *bits)
{
    if (bpp == 4 || bpp == 1) {         /* bytes: RGBA8, RGBX8, BGRA8; R8 */
        *bits = 8;
        return p[k];
    } else {
        u32 v = (u32)p[0] | (u32)p[1] << 8;     /* B5G6R5: k 0 blue, 1 green, 2 red */
        *bits = k == 1 ? 6 : 5;
        return k == 0 ? v & 31u : k == 1 ? (v >> 5) & 63u : v >> 11;
    }
}

static void chan_put(u8 *p, u32 bpp, u32 k, u32 q)
{
    if (bpp == 4 || bpp == 1) {
        p[k] = (u8)q;
    } else {
        u32 v = (u32)p[0] | (u32)p[1] << 8;
        if (k == 0) v = (v & ~31u) | q;
        else if (k == 1) v = (v & ~(63u << 5)) | q << 5;
        else v = (v & 0x07ffu) | q << 11;
        p[0] = (u8)v;
        p[1] = (u8)(v >> 8);
    }
}

/* an 8-bit channel whose weights are quarters: the mean s4 / 4 as the
 * card rounds it (docs/hw/2d.md "Stretched blits", gl-gpu ggenmip's
 * MD_CARD: to the nearest, a half down but where the value below it is
 * 16 m + 15 under 127) */
static u32 card_round(u32 s4)
{
    u32 k = s4 >> 2;
    if ((s4 & 3u) == 2u) return (k & 15u) == 15u && k < 127u ? k + 1u : k;
    return (s4 + 1u) >> 2;
}

/* The bilinear blit (FILTER_BILINEAR, ORIGIN_CORNER): destination
 * element (dx + i, dy + j) samples the source at (SRC_X + i DU, SRC_Y +
 * j DV) in elements from the source's corner (core/msaa.h: the resolve
 * puts it at the centre of each pixel's block; gl/genmip.c's 2:1
 * reduction half a step in); the four texels whose centres surround it,
 * weighted, clamped at the surface's edges. An 8-bit channel at weights
 * of quarters (the resolve's and the reduction's) by the card's rounding
 * (card_round), any other channel rounded to its bits. RGBX8_UNORM writes
 * its X byte 0 (H8). */
static void do_blit_bilinear(struct fake *f, u8 *d, int dlin, u32 dpitch, u32 dth, const u8 *s, int slin, u32 spitch,
                             u32 sth, u32 bpp, u32 fmt)
{
    const u32 *m = f->last[NV50_SUBCH_2D];
    u32 dx = m[NV50_2D_BLIT_DST_X / 4], dy = m[NV50_2D_BLIT_DST_Y / 4];
    u32 w = m[NV50_2D_BLIT_DST_W / 4], h = m[NV50_2D_BLIT_DST_H / 4], i, j, k;
    u32 sw = m[NV50_2D_SRC_WIDTH / 4], shh = m[NV50_2D_SRC_HEIGHT / 4];
    double du = m[NV50_2D_BLIT_DU_DX_INT / 4] + m[NV50_2D_BLIT_DU_DX_FRACT / 4] / 4294967296.0;
    double dv = m[NV50_2D_BLIT_DV_DY_INT / 4] + m[NV50_2D_BLIT_DV_DY_FRACT / 4] / 4294967296.0;
    double sx = (s32)m[NV50_2D_BLIT_SRC_X_INT / 4] + m[NV50_2D_BLIT_SRC_X_FRACT / 4] / 4294967296.0;
    double sy = (s32)m[NV50_2D_BLIT_SRC_Y_INT / 4] + m[NV50_2D_BLIT_SRC_Y_FRACT / 4] / 4294967296.0;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            double u = sx + i * du - 0.5, v = sy + j * dv - 0.5, fu, fv;
            int x0 = (int)(u + 1024.0) - 1024, y0 = (int)(v + 1024.0) - 1024, xs[2], ys[2], a, b;
            u8 *o = d + surf_off(!dlin, dpitch, bpp, dx + i, dy + j, dth);
            fu = u - x0;
            fv = v - y0;
            for (a = 0; a < 2; a++) {
                xs[a] = x0 + a < 0 ? 0 : x0 + a >= (int)sw ? (int)sw - 1 : x0 + a;
                ys[a] = y0 + a < 0 ? 0 : y0 + a >= (int)shh ? (int)shh - 1 : y0 + a;
            }
            if (fmt == NV_G80_SURFACE_FORMAT_R32_FLOAT) {
                /* a depth level's floats (GL 1.4's mipmaps of depth
                 * textures): the weighted mean rounded to a float (H8:
                 * within 2.98e-8 on the card, mostly that) */
                double acc = 0.0;
                float r;
                for (b = 0; b < 2; b++)
                    for (a = 0; a < 2; a++) {
                        float v;
                        memcpy(&v, s + surf_off(!slin, spitch, bpp, (u32)xs[a], (u32)ys[b], sth), 4);
                        acc += (a ? fu : 1.0 - fu) * (b ? fv : 1.0 - fv) * v;
                    }
                r = (float)acc;
                memcpy(o, &r, 4);
                continue;
            }
            for (k = 0; k < (bpp == 4 ? 4u : bpp == 1 ? 1u : 3u); k++) {
                double acc = 0.0;
                u32 bits = 8, s4 = 0;
                int quarters = (fu == 0.0 || fu == 0.5) && (fv == 0.0 || fv == 0.5);
                for (b = 0; b < 2; b++)
                    for (a = 0; a < 2; a++) {
                        const u8 *t = s + surf_off(!slin, spitch, bpp, (u32)xs[a], (u32)ys[b], sth);
                        double wgt = (a ? fu : 1.0 - fu) * (b ? fv : 1.0 - fv);
                        u32 v = chan_get(t, bpp, k, &bits);
                        acc += wgt * v;
                        s4 += (u32)(wgt * 4.0) * v;
                    }
                if (k == 3 && fmt == NV_G80_SURFACE_FORMAT_RGBX8_UNORM) chan_put(o, bpp, k, 0);
                else chan_put(o, bpp, k, quarters && bits == 8 ? card_round(s4) : (u32)(acc + 0.5));
            }
        }
    f->bilinear++;
}

/* A converting blit of the colour buffer into a GL texture level (WP4's
 * glCopyTex* path, docs/hw/3d.md M6): BGRA8 or B5G6R5 into RGBA8 or
 * RGBX8 bytes, a 5- or 6-bit component by bit replication as the card
 * expands it (copytex/expand, 2026-11-21; gl/ blits only from BGRA8),
 * alpha 1 from B5G6R5. 0: not such a pair */
static int convert_px(u32 sf, u32 df, const u8 *s, u8 *d)
{
    /* GL 1.4's depth copy (teximage.c zcopy_blit, H5): a Z32_S8_X24
     * element taken as RG32_FLOAT into an R32_FLOAT level, its first float
     * (the depth) bit for bit */
    if (sf == NV_G80_SURFACE_FORMAT_RG32_FLOAT && df == NV_G80_SURFACE_FORMAT_R32_FLOAT) {
        memcpy(d, s, 4);
        return 1;
    }
    if (df != NV_G80_SURFACE_FORMAT_RGBA8_UNORM && df != NV_G80_SURFACE_FORMAT_RGBX8_UNORM) return 0;
    if (sf == NV_G80_SURFACE_FORMAT_BGRA8_UNORM) {
        d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3];
    } else if (sf == NV_G80_SURFACE_FORMAT_B5G6R5_UNORM) {
        u32 v = (u32)s[0] | (u32)s[1] << 8;
        u32 r = v >> 11, g = (v >> 5) & 63u, b = v & 31u;
        d[0] = (u8)(r << 3 | r >> 2);
        d[1] = (u8)(g << 2 | g >> 4);
        d[2] = (u8)(b << 3 | b >> 2);
        d[3] = 255;
    } else {
        return 0;
    }
    if (df == NV_G80_SURFACE_FORMAT_RGBX8_UNORM) d[3] = 255;
    return 1;
}

static void do_blit(struct fake *f)
{
    const u32 *m = f->last[NV50_SUBCH_2D];
    gpu_addr dst = (u64)m[NV50_2D_DST_ADDRESS_HIGH / 4] << 32 | m[NV50_2D_DST_ADDRESS_LOW / 4];
    gpu_addr src = (u64)m[NV50_2D_SRC_ADDRESS_HIGH / 4] << 32 | m[NV50_2D_SRC_ADDRESS_LOW / 4];
    int dlin = m[NV50_2D_DST_LINEAR / 4] != 0, slin = m[NV50_2D_SRC_LINEAR / 4] != 0;
    u32 bpp = bpp_of(m[NV50_2D_DST_FORMAT / 4]), sbpp = bpp_of(m[NV50_2D_SRC_FORMAT / 4]);
    u32 dpitch = dlin ? m[NV50_2D_DST_PITCH / 4] : (m[NV50_2D_DST_WIDTH / 4] * bpp + 63) & ~63u;
    u32 spitch = slin ? m[NV50_2D_SRC_PITCH / 4] : (m[NV50_2D_SRC_WIDTH / 4] * sbpp + 63) & ~63u;
    int conv = m[NV50_2D_SRC_FORMAT / 4] != m[NV50_2D_DST_FORMAT / 4], flip;
    u8 probe[4] = { 0, 0, 0, 0 };
    u32 dx = m[NV50_2D_BLIT_DST_X / 4], dy = m[NV50_2D_BLIT_DST_Y / 4];
    u32 w = m[NV50_2D_BLIT_DST_W / 4], h = m[NV50_2D_BLIT_DST_H / 4];
    u32 sx = m[NV50_2D_BLIT_SRC_X_INT / 4], sy = m[NV50_2D_BLIT_SRC_Y_INT / 4], x, y;
    u32 dth = (m[NV50_2D_DST_BLOCK_DIMENSIONS / 4] & NV50_2D_DST_BLOCK_DIMENSIONS_HEIGHT__MASK) >> 4;
    u32 sth = (m[NV50_2D_SRC_BLOCK_DIMENSIONS / 4] & NV50_2D_DST_BLOCK_DIMENSIONS_HEIGHT__MASK) >> 4;
    u8 *d = (u8 *)fake_cpu(f, dst), *s = (u8 *)fake_cpu(f, src);
    struct surf S, D;
    if (dlin) dth = 0;
    if (slin) sth = 0;
    /* a block-linear side whose tile mode has depth bits: a 3D level of
     * DEPTH slices and HEIGHT rows (pb_nv50_2d_surface_tiled3d). The
     * destination is its slice DST_LAYER. The source's layer is 0 always:
     * the card answers any other SRC_LAYER with a DATA_ERROR and copies
     * nothing right, so a source slice is addressed by its offset (Mesa's
     * nv50_2d_texture_set; gl-gpu g3d3d, 2026-11-22) */
    D.lin = dlin; D.pitch = dpitch; D.bpp = bpp; D.th = dth;
    D.td = dlin ? 0 : (m[NV50_2D_DST_BLOCK_DIMENSIONS / 4] & NV50_2D_DST_BLOCK_DIMENSIONS_DEPTH__MASK) >> 8;
    D.height = m[NV50_2D_DST_HEIGHT / 4];
    D.layer = m[NV50_2D_DST_LAYER / 4];
    S.lin = slin; S.pitch = spitch; S.bpp = sbpp; S.th = sth;
    S.td = slin ? 0 : (m[NV50_2D_SRC_BLOCK_DIMENSIONS / 4] & NV50_2D_DST_BLOCK_DIMENSIONS_DEPTH__MASK) >> 8;
    S.height = m[NV50_2D_SRC_HEIGHT / 4];
    S.layer = m[NV50_2D_SRC_LAYER / 4];
    if ((!dlin && D.layer >= m[NV50_2D_DST_DEPTH / 4]) || (!slin && S.layer != 0)) {
        f->bad_blits++;                     /* a slice the surface does not have; a source layer */
        return;
    }
    if (!d || !s || (conv && !convert_px(m[NV50_2D_SRC_FORMAT / 4], m[NV50_2D_DST_FORMAT / 4], probe, probe))) {
        f->bad_blits++;
        return;
    }
    if ((m[NV50_2D_BLIT_CONTROL / 4] & NV50_2D_BLIT_CONTROL_FILTER_BILINEAR) == NV50_2D_BLIT_CONTROL_FILTER_BILINEAR) {
        if (!(m[NV50_2D_BLIT_CONTROL / 4] & NV50_2D_BLIT_CONTROL_ORIGIN_CORNER)) {
            f->bad_blits++;                 /* the resolve's origin is the corner (core/msaa.c) */
            return;
        }
        if (D.td || S.td) {
            f->bad_blits++;                 /* a resolve into or out of a 3D level: not modelled */
            return;
        }
        if (m[NV50_2D_DST_FORMAT / 4] == NV_G80_SURFACE_FORMAT_RG8_UNORM) {
            f->bad_blits++;                 /* the card refuses it: DATA_ERROR INVALID_ENUM (H8) */
            return;
        }
        do_blit_bilinear(f, d, dlin, dpitch, dth, s, slin, spitch, sth, bpp, m[NV50_2D_DST_FORMAT / 4]);
        f->blits++;
        return;
    }
    /* 1:1, or rows reversed (DV_DY -1 from the last row, Mesa's flipped
     * eng2d blit: ORIGIN_CENTER takes row SRC_Y - y) */
    flip = m[NV50_2D_BLIT_DV_DY_INT / 4] == 0xffffffffu;
    if (m[NV50_2D_BLIT_DU_DX_INT / 4] != 1 || (m[NV50_2D_BLIT_DV_DY_INT / 4] != 1 && !flip) ||
        m[NV50_2D_BLIT_DU_DX_FRACT / 4] || m[NV50_2D_BLIT_DV_DY_FRACT / 4] || (flip && sy + 1 < h)) {
        f->bad_blits++;                     /* a scaled point-sampled blit: not modelled */
        return;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            u8 *dp = d + soff(&D, dx + x, dy + y);
            const u8 *sp = s + soff(&S, sx + x, flip ? sy - y : sy + y);
            if (conv) convert_px(m[NV50_2D_SRC_FORMAT / 4], m[NV50_2D_DST_FORMAT / 4], sp, dp);
            else memcpy(dp, sp, bpp);
        }
    f->blits++;
}

/* ------------------------------------------------------------ the vertex fetch */

static void draw_index(struct fake *f, u32 idx)
{
    struct fake_draw *d = &f->draw;
    if (d->n == d->cap) {
        u32 cap = d->cap ? d->cap * 2 : 1024;
        u32 *ni = (u32 *)realloc(d->index, cap * sizeof *ni);
        float (*na)[16][4];
        if (!ni) return;
        d->index = ni;
        na = (float (*)[16][4])realloc(d->attr, cap * sizeof *na);
        if (!na) return;
        d->attr = na;
        d->cap = cap;
    }
    d->index[d->n++] = idx;
}

static float f32_of(u32 v)
{
    float x;
    memcpy(&x, &v, 4);
    return x;
}

/* attribute a of vertex idx as the bound arrays deliver it */
static void fetch_attr(struct fake *f, u32 a, u32 idx, float o[4])
{
    const u32 *m = f->last[NV50_SUBCH_3D];
    u32 at = m[NV50_3D_VERTEX_ARRAY_ATTRIB(a) / 4], b, fe, stride, ncomp, csize, k;
    u32 fmt = at & NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT__MASK, type = at & NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE__MASK;
    u64 start, limit, addr;
    const u8 *p;
    o[0] = o[1] = o[2] = 0.0f;
    o[3] = 1.0f;
    if (at & NV50_3D_VERTEX_ARRAY_ATTRIB_CONST) {
        for (k = 0; k < 4; k++) o[k] = f32_of(m[NV50_3D_VTX_ATTR_4F_X(a) / 4 + k]);
        return;
    }
    b = at & NV50_3D_VERTEX_ARRAY_ATTRIB_BUFFER__MASK;
    fe = m[NV50_3D_VERTEX_ARRAY_FETCH(b) / 4];
    if (!(fe & NV50_3D_VERTEX_ARRAY_FETCH_ENABLE)) {
        f->draw.off++;
        return;
    }
    stride = fe & NV50_3D_VERTEX_ARRAY_FETCH_STRIDE__MASK;
    start = (u64)m[NV50_3D_VERTEX_ARRAY_START_HIGH(b) / 4] << 32 | m[NV50_3D_VERTEX_ARRAY_START_LOW(b) / 4];
    limit = (u64)m[NV50_3D_VERTEX_ARRAY_LIMIT_HIGH(b) / 4] << 32 | m[NV50_3D_VERTEX_ARRAY_LIMIT_LOW(b) / 4];
    switch (fmt) {
    case NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32_32: ncomp = 4; csize = 4; break;
    case NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32: ncomp = 3; csize = 4; break;
    case NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32: ncomp = 2; csize = 4; break;
    case NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32: ncomp = 1; csize = 4; break;
    case NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8_8: ncomp = 4; csize = 1; break;
    case NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8: ncomp = 3; csize = 1; break;     /* GL 1.4's secondary colour (H7) */
    default: f->draw.badfmt++; return;
    }
    if ((csize == 4 && type != NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT) ||
        (csize == 1 && type != NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_UNORM)) {
        f->draw.badfmt++;
        return;
    }
    addr = start + (u64)idx * stride + ((at & NV50_3D_VERTEX_ARRAY_ATTRIB_OFFSET__MASK) >> NV50_3D_VERTEX_ARRAY_ATTRIB_OFFSET__SHIFT);
    if (addr + ncomp * csize - 1 > limit || !(p = (const u8 *)fake_cpu(f, addr)) || !fake_cpu(f, addr + ncomp * csize - 1)) {
        f->draw.oob++;
        o[0] = o[1] = o[2] = o[3] = 0.0f;
        return;
    }
    for (k = 0; k < ncomp; k++) {
        if (csize == 4) {
            u32 v;
            memcpy(&v, p + 4 * k, 4);
            o[k] = f32_of(v);
        } else {
            o[k] = p[k] / 255.0f;
        }
    }
}

static void draw_end(struct fake *f)
{
    struct fake_draw *d = &f->draw;
    u32 i, a;
    for (i = 0; i < d->n; i++)
        for (a = 0; a < 16; a++) fetch_attr(f, a, d->index[i], d->attr[i][a]);
    d->draws++;
    if (f->on_draw) f->on_draw(f);
}

/* ------------------------------------------------------------ the decoder */

static void record(struct fake *f, u32 subc, u32 mthd, u32 val)
{
    if (mthd >= 0x2000) return;
    f->last[subc][mthd / 4] = val;
    if (f->nlog == f->caplog) {
        u32 cap = f->caplog ? f->caplog * 2 : 65536;
        struct fake_rec *n = (struct fake_rec *)realloc(f->log, cap * sizeof *n);
        if (!n) return;
        f->log = n;
        f->caplog = cap;
    }
    f->log[f->nlog].subc = (u8)subc;
    f->log[f->nlog].mthd = (u16)mthd;
    f->log[f->nlog].val = val;
    f->nlog++;
    if (subc == NV50_SUBCH_3D && mthd == NV50_3D_CLEAR_BUFFERS) {
        do_clear(f, val);
        do_clear_zs(f, val);
    }
    if (subc == NV50_SUBCH_M2MF && mthd == NV50_M2MF_BUF_NOTIFY) do_m2mf(f);
    if (subc == NV50_SUBCH_2D && mthd == NV50_2D_BLIT_SRC_Y_INT) do_blit(f);
    if (subc == NV50_SUBCH_3D) {
        u32 k;
        switch (mthd) {
        case NV50_3D_VERTEX_BEGIN_GL:
            f->in_draw = 1;
            f->draw.prim = val;
            f->draw.n = 0;
            f->draw.oob = f->draw.off = f->draw.badfmt = 0;
            break;
        case NV50_3D_VB_ELEMENT_U32:
            if (f->in_draw) draw_index(f, val);
            break;
        case NV50_3D_VB_ELEMENT_U16:
            if (f->in_draw) {
                draw_index(f, val & 0xffffu);
                draw_index(f, val >> 16);
            }
            break;
        case NV50_3D_VERTEX_BUFFER_COUNT:
            if (f->in_draw)
                for (k = 0; k < val; k++) draw_index(f, f->last[NV50_SUBCH_3D][NV50_3D_VERTEX_BUFFER_FIRST / 4] + k);
            break;
        case NV50_3D_VERTEX_END_GL:
            if (f->in_draw) draw_end(f);
            f->in_draw = 0;
            break;
        }
    }
}

static void decode(struct fake *f, const u32 *w, u32 n)
{
    u32 i = 0;
    while (i < n) {
        u32 h = w[i++], type = h >> 29, cnt = (h >> 18) & 0x7ff, subc = (h >> 13) & 7, mthd = h & 0x1ffc, k;
        if ((type != 0 && type != 2) || (h & 3)) {
            f->bad_headers++;
            continue;
        }
        for (k = 0; k < cnt && i < n; k++, i++) record(f, subc, type == 2 ? mthd : mthd + 4 * k, w[i]);
    }
}

static int fake_submit(struct pb *p, u32 first, u32 count, void *ctx)
{
    struct fake *f = (struct fake *)ctx;
    u32 i;
    for (i = 0; i < count; i++) {
        u32 e = (first + i) % IB_N;
        u64 addr = (u64)ib[2 * e] | (u64)(ib[2 * e + 1] & 0xff) << 32;
        u32 len = (ib[2 * e + 1] >> 10) & 0x1fffff;
        u64 end = addr + (u64)len * 4;
        if (addr < RING_GPU || end > RING_GPU + sizeof ring) {
            f->bad_headers++;
            continue;
        }
        decode(f, ring + (addr - RING_GPU) / 4, len);
        f->words += len;
        /* consumed at once: the GET pointers move to the end */
        ctrl[0x58 / 4] = (u32)end;
        ctrl[0x5c / 4] = (u32)(end >> 32 & 0xff) | 0x80000000u;
    }
    ctrl[NV50_CHAN_IB_GET / 4] = (first + count) % IB_N;
    ctrl[NV50_CHAN_IB_PUT / 4] = p->ib_put;
    return 0;
}

/* ------------------------------------------------------------ the hooks */

static void *mem_alloc(void *ctx, u32 bytes) { (void)ctx; return calloc(1, bytes ? bytes : 1); }
static void mem_free(void *ctx, void *p) { (void)ctx; free(p); }

static void log_line(void *ctx, const char *line)
{
    struct fake *f = (struct fake *)ctx;
    f->lines++;
    if (strstr(line, "read-back buffer")) f->rback_lines++;
    strncpy(f->last_line, line, sizeof f->last_line - 1);
    f->last_line[sizeof f->last_line - 1] = 0;
    if (f->echo) printf("  [%s]\n", line);
}

static int bo_alloc(void *ctx, u64 size, u32 memtype, u32 flags, struct gl_bo *out)
{
    struct fake *f = (struct fake *)ctx;
    struct fbo *b;
    f->nbo_calls++;
    memset(out, 0, sizeof *out);
    if ((f->fail_bo && f->nbo_calls >= (u32)f->fail_bo) || nbos == sizeof bos / sizeof bos[0]) return 1;
    if (f->fail_kind && memtype == f->fail_kind) return 1;
    if (flags & f->fail_flags) return 1;
    b = &bos[nbos++];
    b->cpu = (u8 *)calloc(1, (size_t)size);
    if (!b->cpu) return 1;
    b->size = size;
    b->gpu = next_va;
    b->kind = memtype;
    b->flags = flags;
    b->handle = ++next_handle;
    next_va += (size + 0xffff) & ~0xffffull;
    out->handle = b->handle;
    out->gpu = b->gpu;
    out->cpu = (flags & GL_BO_CPU) ? b->cpu : NULL;
    out->size = size;
    return 0;
}

static void bo_free(void *ctx, struct gl_bo *bo)
{
    u32 i;
    (void)ctx;
    for (i = 0; i < nbos; i++)
        if (bos[i].handle == bo->handle && bos[i].cpu) {
            free(bos[i].cpu);
            bos[i].cpu = NULL;
        }
}

static int chan_open(void *ctx, struct pb **out)
{
    struct fake *f = (struct fake *)ctx;
    memset(ctrl, 0, sizeof ctrl);
    pb_init_ptrs(&pb, ring, RING_GPU, sizeof ring, ib, IB_GPU, IB_N, (volatile u8 *)ctrl, fence_page, FENCE_GPU, 7);
    pb.submit = fake_submit;
    pb.cb_ctx = f;
    *out = &pb;
    return 0;
}

static void chan_close(void *ctx) { (void)ctx; }

static u32 kick(void *ctx)
{
    struct fake *f = (struct fake *)ctx;
    u32 seq = pb_ref(&pb);
    if (!seq || pb_kick(&pb)) return 0;
    f->kicks++;
    f->seq = seq;
    return seq;
}

static int wait(void *ctx, u32 seq)
{
    struct fake *f = (struct fake *)ctx;
    f->waits++;
    if (f->lag && (s32)(f->done_seq - seq) < 0) f->done_seq = seq;
    f->now_us += f->wait_us;
    return 0;
}

static int passed(void *ctx, u32 seq)
{
    struct fake *f = (struct fake *)ctx;
    return !f->lag || (s32)(f->done_seq - seq) >= 0;
}

static u64 time_us(void *ctx) { return ((struct fake *)ctx)->now_us; }
static u32 aniso(void *ctx) { return ((struct fake *)ctx)->aniso; }
static u32 fsaa(void *ctx) { return ((struct fake *)ctx)->fsaa; }
static u32 taa(void *ctx) { return ((struct fake *)ctx)->taa; }

static u64 vram_free(void *ctx)
{
    struct fake *f = (struct fake *)ctx;
    f->vram_asked++;
    return f->vram_free ? f->vram_free : ~0ull;
}

void fake_init(struct fake *f)
{
    memset(f, 0, sizeof *f);
    nbos = 0;
    next_va = 0x100000000ull;
    f->os.ctx = f;
    f->os.mem_alloc = mem_alloc;
    f->os.mem_free = mem_free;
    f->os.log = log_line;
    f->os.bo_alloc = bo_alloc;
    f->os.bo_free = bo_free;
    f->os.chan_open = chan_open;
    f->os.chan_close = chan_close;
    f->os.kick = kick;
    f->os.wait = wait;
    f->os.passed = passed;
    f->os.time_us = time_us;
    f->os.aniso = aniso;
    f->os.fsaa = fsaa;
    f->os.taa = taa;
    f->os.vram_free = vram_free;
}

int fake_bo_info(gpu_addr a, u32 *kind, u32 *flags, u64 *size)
{
    u32 i;
    for (i = 0; i < nbos; i++)
        if (bos[i].cpu && bos[i].gpu == a) {
            if (kind) *kind = bos[i].kind;
            if (flags) *flags = bos[i].flags;
            if (size) *size = bos[i].size;
            return 0;
        }
    return 1;
}

u32 fake_live_bos(void)
{
    u32 i, n = 0;
    for (i = 0; i < nbos; i++) n += bos[i].cpu != NULL;
    return n;
}

void fake_fini(struct fake *f)
{
    u32 i;
    for (i = 0; i < nbos; i++) free(bos[i].cpu);
    nbos = 0;
    free(f->log);
    f->log = NULL;
    f->nlog = f->caplog = 0;
    free(f->draw.index);
    free(f->draw.attr);
    memset(&f->draw, 0, sizeof f->draw);
}

void fake_log_reset(struct fake *f)
{
    f->nlog = 0;
}

u32 fake_count(const struct fake *f, u32 subc, u32 mthd)
{
    u32 i, n = 0;
    for (i = 0; i < f->nlog; i++)
        if (f->log[i].subc == subc && f->log[i].mthd == mthd) n++;
    return n;
}

u32 fake_nth(const struct fake *f, u32 subc, u32 mthd, u32 nth)
{
    u32 i, n = 0;
    for (i = 0; i < f->nlog; i++)
        if (f->log[i].subc == subc && f->log[i].mthd == mthd && n++ == nth) return f->log[i].val;
    return ~0u;
}
