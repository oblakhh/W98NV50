/* SPDX-License-Identifier: MIT */
/*
 * g3d_tex.c - see g3d_tex.h. Moved from hal32/d3d/texture.c (step G3 of
 * the OpenGL phase): the arithmetic and the entry words are the ones the
 * HAL used since phase 6, which d3dtest and d3d8test checked on the card
 * (docs/hw/3d.md "Textures"), unchanged to the bit
 * (hal32/tests/test_texmap.c).
 */
#include "g3d_tex.h"

/* the address modes are the hardware's numbers */
typedef char g3d_wrap_numbers[(G3D_WRAP_REPEAT == NV_G80_TSC_WRAP_WRAP && G3D_WRAP_MIRROR == NV_G80_TSC_WRAP_MIRROR &&
                               G3D_WRAP_EDGE == NV_G80_TSC_WRAP_CLAMP_TO_EDGE && G3D_WRAP_BORDER == NV_G80_TSC_WRAP_BORDER &&
                               G3D_WRAP_CLAMP_GL == NV_G80_TSC_WRAP_CLAMP_OGL &&
                               G3D_WRAP_MIRROR_ONCE == NV_G80_TSC_WRAP_MIRROR_ONCE_CLAMP_TO_EDGE) ? 1 : -1];

#define RAW32 NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4
#define RAW16 NV_G80_SURFACE_FORMAT_B5G6R5_UNORM, 2

/* nv50_formats.c's rows where they exist (D3D's A8R8G8B8 is gallium's
 * B8G8R8A8_UNORM); the bump formats are the HAL's: du and dv signed,
 * luminance unsigned, read in x, y and z by the fixed-function programs
 * (shader/frontend/design.md); B6G5R5's 5-bit du/dv read unsigned whatever the
 * type says on the G92 (docs/history/hardware-2026-12-13.md 2026-11-03), hence L6V5U5's 32-bit copy. DXT
 * blocks are copied as 2 (DXT1) or 4 pixels of 4 bytes. */
const struct g3d_tex_fmt g3d_tex_fmts[G3D_TF_COUNT] = {
    [G3D_TF_BGRA8]       = { G3D_TIC0(A8B8G8R8, UNORM, UNORM, UNORM, UNORM, B, G, R, A), 1, 4, RAW32 },
    [G3D_TF_BGRX8]       = { G3D_TIC0(A8B8G8R8, UNORM, UNORM, UNORM, UNORM, B, G, R, ONE_FLOAT), 1, 4, RAW32 },
    [G3D_TF_B5G6R5]      = { G3D_TIC0(B5G6R5, UNORM, UNORM, UNORM, UNORM, B, G, R, ONE_FLOAT), 1, 2, RAW16 },
    [G3D_TF_BGR5A1]      = { G3D_TIC0(A1B5G5R5, UNORM, UNORM, UNORM, UNORM, B, G, R, A), 1, 2, RAW16 },
    [G3D_TF_BGR5X1]      = { G3D_TIC0(A1B5G5R5, UNORM, UNORM, UNORM, UNORM, B, G, R, ONE_FLOAT), 1, 2, RAW16 },
    [G3D_TF_BGRA4]       = { G3D_TIC0(A4B4G4R4, UNORM, UNORM, UNORM, UNORM, B, G, R, A), 1, 2, RAW16 },
    [G3D_TF_BGRX4]       = { G3D_TIC0(A4B4G4R4, UNORM, UNORM, UNORM, UNORM, B, G, R, ONE_FLOAT), 1, 2, RAW16 },
    [G3D_TF_DUDV8]       = { G3D_TIC0(G8R8, SNORM, SNORM, UNORM, UNORM, R, G, ONE_FLOAT, ONE_FLOAT), 1, 2, RAW16 },
    [G3D_TF_DUDV8_L8]    = { G3D_TIC0(A8B8G8R8, SNORM, SNORM, UNORM, UNORM, R, G, B, ONE_FLOAT), 1, 4, RAW32 },
    [G3D_TF_RGBA8_SNORM] = { G3D_TIC0(A8B8G8R8, SNORM, SNORM, SNORM, SNORM, R, G, B, A), 1, 4, RAW32 },
    [G3D_TF_DUDV16]      = { G3D_TIC0(R16_G16, SNORM, SNORM, SNORM, SNORM, R, G, ONE_FLOAT, ONE_FLOAT), 1, 4, RAW32 },
    [G3D_TF_DXT1]        = { G3D_TIC0(DXT1, UNORM, UNORM, UNORM, UNORM, R, G, B, A), 4, 8, RAW32 },
    [G3D_TF_DXT3]        = { G3D_TIC0(DXT23, UNORM, UNORM, UNORM, UNORM, R, G, B, A), 4, 16, RAW32 },
    [G3D_TF_DXT5]        = { G3D_TIC0(DXT45, UNORM, UNORM, UNORM, UNORM, R, G, B, A), 4, 16, RAW32 },
    [G3D_TF_RGBA8]       = { G3D_TIC0(A8B8G8R8, UNORM, UNORM, UNORM, UNORM, R, G, B, A), 1, 4, RAW32 },
    [G3D_TF_RGBX8]       = { G3D_TIC0(A8B8G8R8, UNORM, UNORM, UNORM, UNORM, R, G, B, ONE_FLOAT), 1, 4, RAW32 },
    [G3D_TF_DXT1_RGB]    = { G3D_TIC0(DXT1, UNORM, UNORM, UNORM, UNORM, R, G, B, ONE_FLOAT), 4, 8, RAW32 },
    [G3D_TF_Z32F]        = { G3D_TIC0(R32, FLOAT, FLOAT, FLOAT, FLOAT, R, R, R, ONE_FLOAT), 1, 4, RAW32 },
};

/* ------------------------------------------------------------ layout */

/* nv50_tex_choose_tile_dims(nbx, nby, 1, false): the block height that
 * covers twice the level's rows, 4 to 64 rows (NV50_TILE_SIZE_Y) */
u32 g3d_tex_tile_mode(u32 rows)
{
    u32 ny = rows * 2;
    return ny > 64 ? 0x40 : ny > 32 ? 0x30 : ny > 16 ? 0x20 : ny > 8 ? 0x10 : 0;
}

u32 g3d_tex_levels(u32 w, u32 h)
{
    u32 n = 1, m = w > h ? w : h;
    while (m > 1 && n < G3D_TEX_MAX_LEVELS) {
        m >>= 1;
        n++;
    }
    return n;
}

/* level i's size in blocks (u_minify, then whole blocks) */
static u32 blocks(u32 texels, u32 i, u32 bw)
{
    u32 t = texels >> i;
    if (!t) t = 1;
    return (t + bw - 1) / bw;
}

u32 g3d_tex_level(const struct g3d_tex_fmt *f, u32 w, u32 h, u32 l, struct g3d_tex_level *lv)
{
    u32 i, off = 0, bx, by, tm, rows;
    for (i = 0;; i++) {
        bx = blocks(w, i, f->bw);
        by = blocks(h, i, f->bw);
        tm = g3d_tex_tile_mode(by);
        rows = 4u << (tm >> 4);
        if (i == l) break;
        off += ((bx * f->bpb + 63u) & ~63u) * ((by + rows - 1) & ~(rows - 1));
    }
    if (lv) {
        lv->offset = off;
        lv->tile_mode = tm;
        lv->bx = bx;
        lv->by = by;
        lv->pitch = (bx * f->bpb + 63u) & ~63u;
        lv->rows = (by + rows - 1) & ~(rows - 1);
        lv->depth = 1;
        lv->slices = 1;
    }
    return off;
}

/* nv50_tex_choose_tile_dims(nbx, nby, nz, true): twice the rows as for a
 * 2D level but at most 0x20, then the depth bits */
u32 g3d_tex_tile_mode3d(u32 rows, u32 depth)
{
    u32 ny = rows * 2, tm = ny > 16 ? 0x20 : ny > 8 ? 0x10 : 0;
    if (depth > 16 && tm < 0x20) return tm | 0x500;
    if (depth > 8) return tm | 0x400;
    if (depth > 4) return tm | 0x300;
    if (depth > 2) return tm | 0x200;
    if (depth > 1) return tm | 0x100;
    return tm;
}

u32 g3d_tex_levels3d(u32 w, u32 h, u32 d)
{
    u32 n = g3d_tex_levels(w, h), nd = g3d_tex_levels(d, 1);
    return n > nd ? n : nd;
}

/* nv50_miptree_init_layout_tiled with layout_3d */
u32 g3d_tex_level3d(const struct g3d_tex_fmt *f, u32 w, u32 h, u32 d, u32 l, struct g3d_tex_level *lv)
{
    u32 i, off = 0, bx, by, dz, tm, rows, tz, pitch;
    for (i = 0;; i++) {
        bx = blocks(w, i, f->bw);
        by = blocks(h, i, f->bw);
        dz = blocks(d, i, 1);
        tm = g3d_tex_tile_mode3d(by, dz);
        rows = 4u << ((tm >> 4) & 15u);
        tz = 1u << ((tm >> 8) & 15u);
        pitch = (bx * f->bpb + 63u) & ~63u;
        if (i == l) break;
        off += pitch * ((by + rows - 1) & ~(rows - 1)) * ((dz + tz - 1) & ~(tz - 1));
    }
    if (lv) {
        lv->offset = off;
        lv->tile_mode = tm;
        lv->bx = bx;
        lv->by = by;
        lv->pitch = pitch;
        lv->rows = (by + rows - 1) & ~(rows - 1);
        lv->depth = dz;
        lv->slices = (dz + tz - 1) & ~(tz - 1);
    }
    return off;
}

u32 g3d_tex_size3d(const struct g3d_tex_fmt *f, u32 w, u32 h, u32 d, u32 nlvl)
{
    return g3d_tex_level3d(f, w, h, d, nlvl, NULL);
}

u32 g3d_tex_zslice(const struct g3d_tex_level *lv, u32 z)
{
    u32 tds = (lv->tile_mode >> 8) & 15u;
    u32 stride_2d = 256u << ((lv->tile_mode >> 4) & 15u);       /* NV50_TILE_SIZE_2D */
    u32 stride_3d = (lv->rows * lv->pitch) << tds;
    return (z & ((1u << tds) - 1)) * stride_2d + (z >> tds) * stride_3d;
}

u32 g3d_tex_block_off(const struct g3d_tex_level *lv, u32 bpb, u32 x, u32 y, u32 z)
{
    u32 ths = ((lv->tile_mode >> 4) & 15u) + 2, tds = (lv->tile_mode >> 8) & 15u, xb = x * bpb;
    u32 tile = (y >> ths) * (lv->pitch >> 6) + (xb >> 6);       /* the block's place in its group, row-major */
    return g3d_tex_zslice(lv, z) + ((tile << ths) << (6 + tds)) + ((y & ((1u << ths) - 1)) << 6) + (xb & 63u);
}

u32 g3d_tex_face_stride(const struct g3d_tex_fmt *f, u32 w, u32 h, u32 nlvl)
{
    struct g3d_tex_level l0;
    u32 a;
    g3d_tex_level(f, w, h, 0, &l0);
    a = 256u << (l0.tile_mode >> 4);
    return (g3d_tex_level(f, w, h, nlvl, NULL) + a - 1) & ~(a - 1);
}

u32 g3d_tex_size(const struct g3d_tex_fmt *f, u32 w, u32 h, u32 nlvl, u32 nface)
{
    return nface == 6 ? 6 * g3d_tex_face_stride(f, w, h, nlvl) : g3d_tex_level(f, w, h, nlvl, NULL);
}

/* ------------------------------------------------------------ TIC */

/* nv50_create_texture_view, block-linear, class > NV50_3D: word 2 holds
 * the address's high byte and level 0's GOBs per block in height (tile
 * mode bits 4-7 at 22, a 3D texture's slices per block, bits 8-11, at
 * 25); word 5 the depth (1: one layer, or a cube's 6 / 6; a 3D texture's
 * slices) and the last level; word 7 the levels the view samples. Without
 * normalised coordinates Mesa keeps no MAP_MIP_LEVEL. */
void g3d_tic_entry(u32 *e, const struct g3d_tic *t)
{
    u32 type = t->target == G3D_TEX_CUBE ? NV_TIC_2_TEXTURE_TYPE_CUBEMAP
             : t->target == G3D_TEX_RECT ? NV_TIC_2_TEXTURE_TYPE_TWO_D_NO_MIPMAP
             : t->target == G3D_TEX_3D ? NV_TIC_2_TEXTURE_TYPE_THREE_D : NV_TIC_2_TEXTURE_TYPE_TWO_D;
    u32 last = t->levels ? t->levels - 1 : 0;
    u32 depth = t->target == G3D_TEX_3D ? t->depth : 1;
    e[0] = t->tic0;
    e[1] = (u32)t->addr;
    e[2] = 0x00001000u | NV_TIC_2_BORDER_SOURCE_COLOR | (t->target == G3D_TEX_RECT ? 0 : NV_TIC_2_NORMALIZED_COORDS) |
           type | NV_TIC_2_LAYOUT_BLOCKLINEAR | ((u32)(t->addr >> 32) & 0xffu) | (t->tile_mode & 0xf0u) << 18 |
           (t->target == G3D_TEX_3D ? (t->tile_mode & 0xf00u) << 17 : 0);
    e[3] = 0x00300000u;
    e[4] = 0x80000000u | t->width;
    e[5] = t->height | depth << 16 | (t->target == G3D_TEX_RECT ? 0 : last << NV_TIC_5_MAP_MIP_LEVEL__SHIFT);
    e[6] = 0x03000000u;
    e[7] = last << 4;
}

/* ------------------------------------------------------------ TSC */

static u32 fui(float f)
{
    union { float f; u32 u; } x;
    x.f = f;
    return x.u;
}

/* a LOD limit as TSC word 2's 4.8 fixed point */
static u32 lod(float v)
{
    if (!(v >= 0.0f)) v = 0.0f;         /* also NaN */
    if (v > 15.0f) v = 15.0f;
    return (u32)(s32)(v * 256.0f) & 0xfffu;
}

/* nv50_sampler_state_create (state.c:484-588) */
void g3d_tsc_entry(u32 *k, const struct g3d_sampler *s)
{
    u32 wu = s->wrap_u, wv = s->wrap_v, wp = s->wrap_p, a = s->max_aniso;
    float bias = s->lod_bias;
    if (s->flags & G3D_SAMPLER_CUBE) wu = wv = wp = G3D_WRAP_EDGE;
    k[0] = 0x00026000u | (wu & 7u) << NV_TSC_0_ADDRESS_U__SHIFT | (wv & 7u) << NV_TSC_0_ADDRESS_V__SHIFT |
           (wp & 7u) << NV_TSC_0_ADDRESS_P__SHIFT;
    /* state.c:561-565: COMPARE_R_TO_TEXTURE sets bit 9, the function
     * nvgl_comparison_op (GL's number) & 7 in bits 10-12 */
    if (s->compare)
        k[0] |= NV_TSC_0_DEPTH_COMPARE | (s->compare & 7u) << NV_TSC_0_DEPTH_COMPARE_FUNC__SHIFT;
    k[1] = (s->mag == G3D_FILTER_NEAREST ? NV_TSC_1_MAG_FILTER_NEAREST : NV_TSC_1_MAG_FILTER_LINEAR) |
           (s->min == G3D_FILTER_NEAREST ? NV_TSC_1_MIN_FILTER_NEAREST : NV_TSC_1_MIN_FILTER_LINEAR) |
           (s->mip == G3D_MIP_NEAREST ? NV_TSC_1_MIP_FILTER_NEAREST
            : s->mip == G3D_MIP_LINEAR ? NV_TSC_1_MIP_FILTER_LINEAR : NV_TSC_1_MIP_FILTER_NONE);
    if (a >= 16) k[0] |= 7u << 20;
    else if (a >= 12) k[0] |= 6u << 20;
    else {
        k[0] |= (a >> 1) << 20;
        if (a >= 4) k[1] |= 6u << NV_TSC_1_TRILIN_OPT__SHIFT;
        else if (a >= 2) k[1] |= 4u << NV_TSC_1_TRILIN_OPT__SHIFT;
    }
    if (!(bias == bias)) bias = 0.0f;
    if (bias < -16.0f) bias = -16.0f;
    if (bias > 15.0f) bias = 15.0f;
    k[1] |= ((u32)(s32)(bias * 256.0f) & 0x1fffu) << 12;
    k[2] = lod(s->max_lod) << 12 | lod(s->min_lod);
    k[3] = 0;                           /* sRGB border bytes (and k[2] bits 24-31): no sRGB textures */
    k[4] = fui(s->border[0]);
    k[5] = fui(s->border[1]);
    k[6] = fui(s->border[2]);
    k[7] = fui(s->border[3]);
}
