/* SPDX-License-Identifier: MIT */
/* test_g3d_tex.c - pushbuf/g3d_tex.c against Mesa's nv50 driver, restated
 * here in Mesa's own structure (rule 5; ref/mesa/src/gallium/drivers/
 * nouveau/nv50, read 2026-11-15):
 *   - the format table: each entry named after an nv50_formats.c row is
 *     that row's TIC word 0 (C4: four components, F3: alpha ONE_FLOAT);
 *   - the layout: nv50_miptree_init_layout_tiled (level by level,
 *     u_minify, util_format_get_nblocks, align to NV50_TILE_SIZE_X/Y) and
 *     the layer stride (align to NV50_TILE_SIZE of level 0's tile mode),
 *     for every format x 30 widths x 30 heights x every mip count;
 *   - TIC entries: nv50_create_texture_view for PIPE_TEXTURE_2D, _CUBE
 *     (array size 6) and _RECT (SCALED_COORDS) at a class above NV50_3D;
 *   - TSC entries: nv50_sampler_state_create for every wrap on every axis,
 *     every filter triple, anisotropy 0..20, LOD values across and beyond
 *     the clamps, border colours (the sRGB border bytes Mesa computes are
 *     0 here: no sRGB textures); the cube flag clamps every axis to the
 *     edge;
 *   - the GL texture parameters G5 will map (GL_REPEAT, GL_CLAMP as
 *     clamp-to-edge by decision D3, GL_CLAMP_TO_EDGE, the six minification
 *     filters) give the fields Mesa's state tracker would.
 * hal32/tests/test_texmap.c holds the same code to what the HAL wrote
 * before step G3. */
#include "g3d_tex.h"
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; if (fails < 20) { fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } } while (0)

/* ------------------------------------------------------------ formats */

/* nv50_formats.c: SF(c, pf, sf, r, g, b, a, t0..t3, sz, u) puts sz, the
 * four types and the four sources into tic.*, and nv50_create_texture_view
 * shifts them into word 0 with the identity swizzle */
static u32 sf(u32 sz, u32 t0, u32 t1, u32 t2, u32 t3, u32 r, u32 g, u32 b, u32 a)
{
    return sz << NV_TIC_0_COMPONENTS_SIZES__SHIFT | t0 << NV_TIC_0_R_DATA_TYPE__SHIFT | t1 << NV_TIC_0_G_DATA_TYPE__SHIFT |
           t2 << NV_TIC_0_B_DATA_TYPE__SHIFT | t3 << NV_TIC_0_A_DATA_TYPE__SHIFT | r << NV_TIC_0_X_SOURCE__SHIFT |
           g << NV_TIC_0_Y_SOURCE__SHIFT | b << NV_TIC_0_Z_SOURCE__SHIFT | a << NV_TIC_0_W_SOURCE__SHIFT;
}
#define S(x) NV_G80_TIC_SOURCE_##x
#define T(x) NV_G80_TIC_TYPE_##x
#define Z(x) NV_TIC_0_COMPONENTS_SIZES_##x
#define C4(r, g, b, a, t, s) sf(Z(s), T(t), T(t), T(t), T(t), S(r), S(g), S(b), S(a))
#define F3(r, g, b, t, s) C4(r, g, b, ONE_FLOAT, t, s)

static void test_formats(void)
{
    static const struct { u32 id, tic0, bw, bpb; const char *row; } rows[] = {
        { G3D_TF_BGRA8, 0, 1, 4, "C4(A, B8G8R8A8_UNORM, BGRA8_UNORM, B, G, R, A, UNORM, A8B8G8R8)" },
        { G3D_TF_BGRX8, 0, 1, 4, "F3(A, B8G8R8X8_UNORM, BGRX8_UNORM, B, G, R, xx, UNORM, A8B8G8R8)" },
        { G3D_TF_B5G6R5, 0, 1, 2, "F3(A, B5G6R5_UNORM, B5G6R5_UNORM, B, G, R, xx, UNORM, B5G6R5)" },
        { G3D_TF_BGR5A1, 0, 1, 2, "C4(A, B5G5R5A1_UNORM, BGR5_A1_UNORM, B, G, R, A, UNORM, A1B5G5R5)" },
        { G3D_TF_BGR5X1, 0, 1, 2, "F3(A, B5G5R5X1_UNORM, BGR5_X1_UNORM, B, G, R, xx, UNORM, A1B5G5R5)" },
        { G3D_TF_BGRA4, 0, 1, 2, "C4(A, B4G4R4A4_UNORM, NONE, B, G, R, A, UNORM, A4B4G4R4)" },
        { G3D_TF_BGRX4, 0, 1, 2, "F3(A, B4G4R4X4_UNORM, NONE, B, G, R, xx, UNORM, A4B4G4R4)" },
        { G3D_TF_RGBA8_SNORM, 0, 1, 4, "C4(A, R8G8B8A8_SNORM, RGBA8_SNORM, R, G, B, A, SNORM, A8B8G8R8)" },
        { G3D_TF_DXT1, 0, 4, 8, "C4(A, DXT1_RGBA, NONE, R, G, B, A, UNORM, DXT1)" },
        { G3D_TF_DXT3, 0, 4, 16, "C4(A, DXT3_RGBA, NONE, R, G, B, A, UNORM, DXT23)" },
        { G3D_TF_DXT5, 0, 4, 16, "C4(A, DXT5_RGBA, NONE, R, G, B, A, UNORM, DXT45)" },
        { G3D_TF_RGBA8, 0, 1, 4, "C4(A, R8G8B8A8_UNORM, RGBA8_UNORM, R, G, B, A, UNORM, A8B8G8R8)" },
        { G3D_TF_RGBX8, 0, 1, 4, "F3(A, R8G8B8X8_UNORM, RGBX8_UNORM, R, G, B, xx, UNORM, A8B8G8R8)" },
    };
    u32 want[13], i;
    want[0] = C4(B, G, R, A, UNORM, A8B8G8R8);
    want[1] = F3(B, G, R, UNORM, A8B8G8R8);
    want[2] = F3(B, G, R, UNORM, B5G6R5);
    want[3] = C4(B, G, R, A, UNORM, A1B5G5R5);
    want[4] = F3(B, G, R, UNORM, A1B5G5R5);
    want[5] = C4(B, G, R, A, UNORM, A4B4G4R4);
    want[6] = F3(B, G, R, UNORM, A4B4G4R4);
    want[7] = C4(R, G, B, A, SNORM, A8B8G8R8);
    want[8] = C4(R, G, B, A, UNORM, DXT1);
    want[9] = C4(R, G, B, A, UNORM, DXT23);
    want[10] = C4(R, G, B, A, UNORM, DXT45);
    want[11] = C4(R, G, B, A, UNORM, A8B8G8R8);
    want[12] = F3(R, G, B, UNORM, A8B8G8R8);
    for (i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        const struct g3d_tex_fmt *f = &g3d_tex_fmts[rows[i].id];
        CHECK(f->tic0 == want[i], "format %u: tic0 %08x, Mesa's %s %08x", rows[i].id, f->tic0, rows[i].row, want[i]);
        CHECK(f->bw == rows[i].bw && f->bpb == rows[i].bpb, "format %u: block %ux%u of %u bytes", rows[i].id, f->bw,
              f->bw, f->bpb);
    }
    /* the bump formats (no Mesa row with these sources): du, dv signed in
     * x, y; luminance unsigned in z, or 1 */
    CHECK(g3d_tex_fmts[G3D_TF_DUDV8].tic0 == sf(Z(G8R8), T(SNORM), T(SNORM), T(UNORM), T(UNORM), S(R), S(G),
                                                 S(ONE_FLOAT), S(ONE_FLOAT)), "DUDV8");
    CHECK(g3d_tex_fmts[G3D_TF_DUDV8_L8].tic0 == sf(Z(A8B8G8R8), T(SNORM), T(SNORM), T(UNORM), T(UNORM), S(R), S(G),
                                                    S(B), S(ONE_FLOAT)), "DUDV8_L8");
    CHECK(g3d_tex_fmts[G3D_TF_DUDV16].tic0 == sf(Z(R16_G16), T(SNORM), T(SNORM), T(SNORM), T(SNORM), S(R), S(G),
                                                  S(ONE_FLOAT), S(ONE_FLOAT)), "DUDV16");
    /* ZX(A, Z32_FLOAT, Z32_FLOAT, R, R, R, xx, FLOAT, ZF32): the depth
     * type in R, UINT in the others, alpha ONE_FLOAT */
    CHECK(G3D_TIC0_Z32F == sf(Z(ZF32), T(FLOAT), T(UINT), T(UINT), T(UINT), S(R), S(R), S(R), S(ONE_FLOAT)), "Z32F");
    /* every entry: a raw copy moves whole blocks in whole pixels */
    for (i = 0; i < G3D_TF_COUNT; i++) {
        const struct g3d_tex_fmt *f = &g3d_tex_fmts[i];
        CHECK(f->tic0 != 0 && f->bpb % f->cpb == 0 && (f->cpb == 2 || f->cpb == 4) &&
              (f->copy == NV_G80_SURFACE_FORMAT_BGRA8_UNORM) == (f->cpb == 4) &&
              (f->copy == NV_G80_SURFACE_FORMAT_B5G6R5_UNORM) == (f->cpb == 2),
              "format %u: copy %02x x %u bytes for %u-byte blocks", i, f->copy, f->cpb, f->bpb);
    }
}

/* ------------------------------------------------------------ layout */

#define NV50_TILE_SIZE_X(m) 64u
#define NV50_TILE_SIZE_Y(m) (4u << (((m) >> 4) & 0xfu))
#define NV50_TILE_SIZE(m)   (NV50_TILE_SIZE_X(m) * NV50_TILE_SIZE_Y(m))     /* 2D: z 1 */
static u32 align(u32 v, u32 a) { return (v + a - 1) / a * a; }
static u32 u_minify(u32 v, u32 l) { return v >> l ? v >> l : 1; }

static u32 mesa_tile_dims(u32 ny)       /* nv50_tex_choose_tile_dims(nx, ny, 1, false) */
{
    ny *= 2;
    if (ny > 64) return 0x040;
    if (ny > 32) return 0x030;
    if (ny > 16) return 0x020;
    if (ny > 8) return 0x010;
    return 0x000;
}

struct mesa_mt {
    u32 offset[G3D_TEX_MAX_LEVELS + 1], tile_mode[G3D_TEX_MAX_LEVELS], pitch[G3D_TEX_MAX_LEVELS];
    u32 total_size, layer_stride;
};

static void mesa_layout(const struct g3d_tex_fmt *f, u32 w, u32 h, u32 last_level, struct mesa_mt *mt)
{
    u32 l;
    mt->total_size = 0;
    for (l = 0; l <= last_level; ++l) {
        u32 nbx = (w + f->bw - 1) / f->bw, nby = (h + f->bw - 1) / f->bw;
        mt->offset[l] = mt->total_size;
        mt->tile_mode[l] = mesa_tile_dims(nby);
        mt->pitch[l] = align(nbx * f->bpb, NV50_TILE_SIZE_X(mt->tile_mode[l]));
        mt->total_size += mt->pitch[l] * align(nby, NV50_TILE_SIZE_Y(mt->tile_mode[l]));
        w = u_minify(w, 1);
        h = u_minify(h, 1);
    }
    mt->offset[l] = mt->total_size;
    mt->layer_stride = align(mt->total_size, NV50_TILE_SIZE(mt->tile_mode[0]));
}

static const u32 sizes[] = { 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 100, 127, 128, 129, 255,
                             256, 300, 512, 640, 1000, 1024, 2048, 4096 };
#define NS (sizeof sizes / sizeof sizes[0])

static void test_layout(void)
{
    u32 f, i, j, n, l, cases = 0;
    CHECK(g3d_tex_levels(1, 1) == 1 && g3d_tex_levels(2, 1) == 2 && g3d_tex_levels(256, 4) == 9 &&
          g3d_tex_levels(3, 5) == 3 && g3d_tex_levels(4096, 4096) == 13 && g3d_tex_levels(8192, 1) == 13, "levels");
    for (f = 0; f < G3D_TF_COUNT; f++)
        for (i = 0; i < NS; i++)
            for (j = 0; j < NS; j++)
                for (n = 1; n <= g3d_tex_levels(sizes[i], sizes[j]); n++) {
                    const struct g3d_tex_fmt *x = &g3d_tex_fmts[f];
                    struct mesa_mt mt;
                    u32 w = sizes[i], h = sizes[j];
                    mesa_layout(x, w, h, n - 1, &mt);
                    for (l = 0; l < n; l++) {
                        struct g3d_tex_level lv;
                        u32 off = g3d_tex_level(x, w, h, l, &lv);
                        CHECK(off == mt.offset[l] && lv.offset == off && lv.tile_mode == mt.tile_mode[l] &&
                              lv.pitch == mt.pitch[l] && lv.bx == (u_minify(w, l) + x->bw - 1) / x->bw &&
                              lv.by == (u_minify(h, l) + x->bw - 1) / x->bw &&
                              lv.rows == align(lv.by, NV50_TILE_SIZE_Y(lv.tile_mode)),
                              "format %u %ux%u, %u levels, level %u: offset %u tm %x pitch %u (Mesa %u %x %u)", f, w, h,
                              n, l, off, lv.tile_mode, lv.pitch, mt.offset[l], mt.tile_mode[l], mt.pitch[l]);
                    }
                    CHECK(g3d_tex_level(x, w, h, n, NULL) == mt.total_size &&
                          g3d_tex_size(x, w, h, n, 1) == mt.total_size &&
                          g3d_tex_face_stride(x, w, h, n) == mt.layer_stride &&
                          g3d_tex_size(x, w, h, n, 6) == 6 * mt.layer_stride,
                          "format %u %ux%u, %u levels: size %u stride %u (Mesa %u %u)", f, w, h, n,
                          g3d_tex_size(x, w, h, n, 1), g3d_tex_face_stride(x, w, h, n), mt.total_size, mt.layer_stride);
                    cases++;
                }
    printf("  layout: %u chains match nv50_miptree_init_layout_tiled\n", cases);
}

/* ------------------------------------------------------------ TIC */

/* nv50_create_texture_view for a tiled miptree, class_3d > NV50_3D_CLASS,
 * no MSAA, view levels 0..last_level */
static void mesa_tic(u32 *tic, u32 tic0, u64 addr, u32 target, u32 tile_mode, u32 w, u32 h, u32 last_level)
{
    u32 depth = target == G3D_TEX_CUBE ? 6 : 1;          /* MAX2(array_size, depth0) */
    tic[0] = tic0;
    tic[2] = 0x00001000 | NV_TIC_2_BORDER_SOURCE_COLOR;
    if (target != G3D_TEX_RECT) tic[2] |= NV_TIC_2_NORMALIZED_COORDS;
    tic[1] = (u32)addr;
    tic[2] |= (u32)(addr >> 32) & 0xff;
    tic[2] |= ((tile_mode & 0x0f0) << (22 - 4)) | ((tile_mode & 0xf00) << (25 - 8));
    if (target == G3D_TEX_2D) tic[2] |= NV_TIC_2_TEXTURE_TYPE_TWO_D;
    else if (target == G3D_TEX_RECT) tic[2] |= NV_TIC_2_TEXTURE_TYPE_TWO_D_NO_MIPMAP;
    else { depth /= 6; tic[2] |= NV_TIC_2_TEXTURE_TYPE_CUBEMAP; }
    tic[3] = 0x00300000;
    tic[4] = (1u << 31) | w;
    tic[5] = h & 0xffff;
    tic[5] |= depth << 16;
    tic[5] |= last_level << NV_TIC_5_MAP_MIP_LEVEL__SHIFT;
    tic[6] = 0x03000000;
    tic[7] = (last_level << 4) | 0;
    if (!(tic[2] & NV_TIC_2_NORMALIZED_COORDS))
        if (last_level) tic[5] &= ~NV_TIC_5_MAP_MIP_LEVEL__MASK;
}

static void test_tic(void)
{
    static const u64 addrs[] = { 0x0ull, 0x1000ull, 0x20000000ull, 0x123456000ull, 0xfffffff000ull };
    u32 f, i, n, a, tg, cases = 0;
    for (f = 0; f < G3D_TF_COUNT; f++)
        for (i = 0; i < NS; i++)
            for (n = 1; n <= g3d_tex_levels(sizes[i], sizes[NS - 1 - i]); n++)
                for (a = 0; a < sizeof addrs / sizeof addrs[0]; a++)
                    for (tg = 0; tg < 3; tg++) {
                        struct g3d_tic t;
                        struct g3d_tex_level l0;
                        u32 e[8], m[8], k, levels = tg == G3D_TEX_RECT ? 1 : n;
                        g3d_tex_level(&g3d_tex_fmts[f], sizes[i], sizes[NS - 1 - i], 0, &l0);
                        t.tic0 = g3d_tex_fmts[f].tic0;
                        t.addr = addrs[a];
                        t.target = tg;
                        t.tile_mode = l0.tile_mode;
                        t.width = sizes[i];
                        t.height = sizes[NS - 1 - i];
                        t.levels = levels;
                        memset(e, 0xee, sizeof e);
                        g3d_tic_entry(e, &t);
                        mesa_tic(m, t.tic0, t.addr, tg, t.tile_mode, t.width, t.height, levels - 1);
                        for (k = 0; k < 8; k++)
                            CHECK(e[k] == m[k], "format %u %ux%u target %u, %u levels: word %u %08x, Mesa %08x", f,
                                  t.width, t.height, tg, levels, k, e[k], m[k]);
                        cases++;
                    }
    printf("  TIC: %u entries match nv50_create_texture_view\n", cases);
}

/* ------------------------------------------------------------ TSC */

static u32 fui(float f)
{
    union { float f; u32 u; } x;
    x.f = f;
    return x.u;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }    /* Mesa's CLAMP */

/* nv50_sampler_state_create, G80 class, no compare; pipe's wrap modes are
 * the G3D_WRAP_* through nv50_tsc_wrap_mode. Without the sRGB border
 * bytes Mesa adds (util_format_linear_float_to_srgb_8unorm of the border
 * into word 2 bits 24-31 and word 3): no sRGB textures here. */
static void mesa_tsc(u32 *tsc, const struct g3d_sampler *s)
{
    float f[2];
    unsigned max_anisotropy = s->max_aniso;
    tsc[0] = (0x00026000 | (s->wrap_u << 0) | (s->wrap_v << 3) | (s->wrap_p << 6));
    tsc[1] = s->mag == G3D_FILTER_LINEAR ? NV_TSC_1_MAG_FILTER_LINEAR : NV_TSC_1_MAG_FILTER_NEAREST;
    tsc[1] |= s->min == G3D_FILTER_LINEAR ? NV_TSC_1_MIN_FILTER_LINEAR : NV_TSC_1_MIN_FILTER_NEAREST;
    tsc[1] |= s->mip == G3D_MIP_LINEAR ? NV_TSC_1_MIP_FILTER_LINEAR
            : s->mip == G3D_MIP_NEAREST ? NV_TSC_1_MIP_FILTER_NEAREST : NV_TSC_1_MIP_FILTER_NONE;
    if (max_anisotropy >= 16)
        tsc[0] |= (7 << 20);
    else if (max_anisotropy >= 12)
        tsc[0] |= (6 << 20);
    else {
        tsc[0] |= (max_anisotropy >> 1) << 20;
        if (max_anisotropy >= 4)
            tsc[1] |= 6 << NV_TSC_1_TRILIN_OPT__SHIFT;
        else if (max_anisotropy >= 2)
            tsc[1] |= 4 << NV_TSC_1_TRILIN_OPT__SHIFT;
    }
    f[0] = clampf(s->lod_bias, -16.0f, 15.0f);
    tsc[1] |= ((u32)(int)(f[0] * 256.0f) & 0x1fff) << 12;
    f[0] = clampf(s->min_lod, 0.0f, 15.0f);
    f[1] = clampf(s->max_lod, 0.0f, 15.0f);
    tsc[2] = (((u32)(int)(f[1] * 256.0f) & 0xfff) << 12) | ((u32)(int)(f[0] * 256.0f) & 0xfff);
    tsc[3] = 0;
    tsc[4] = fui(s->border[0]);
    tsc[5] = fui(s->border[1]);
    tsc[6] = fui(s->border[2]);
    tsc[7] = fui(s->border[3]);
}

static void sampler_default(struct g3d_sampler *s)
{
    memset(s, 0, sizeof *s);
    s->wrap_u = s->wrap_v = s->wrap_p = G3D_WRAP_REPEAT;
    s->mag = s->min = G3D_FILTER_LINEAR;
    s->mip = G3D_MIP_LINEAR;
    s->max_aniso = 1;
    s->max_lod = 15.0f;
}

static u32 tsc_cases;

static void tsc_check(const struct g3d_sampler *s)
{
    u32 k[8], m[8], i;
    struct g3d_sampler ms = *s;
    if (s->flags & G3D_SAMPLER_CUBE) ms.wrap_u = ms.wrap_v = ms.wrap_p = G3D_WRAP_EDGE;
    memset(k, 0xee, sizeof k);
    g3d_tsc_entry(k, s);
    mesa_tsc(m, &ms);
    for (i = 0; i < 8; i++)
        CHECK(k[i] == m[i], "wrap %u %u %u, filter %u %u %u, aniso %u, lod %g %g %g, flags %x: word %u %08x, Mesa %08x",
              s->wrap_u, s->wrap_v, s->wrap_p, s->mag, s->min, s->mip, s->max_aniso, (double)s->lod_bias,
              (double)s->min_lod, (double)s->max_lod, s->flags, i, k[i], m[i]);
    tsc_cases++;
}

static void test_tsc(void)
{
    static const float lods[] = { -100.0f, -17.0f, -16.0f, -15.99f, -1.0f, -0.25f, -1.0f / 512, 0.0f, 1.0f / 512,
                                  1.0f / 256, 0.3f, 1.0f, 2.5f, 12.0f, 14.9f, 15.0f, 15.001f, 16.0f, 1000.0f };
    static const float borders[][4] = { { 0, 0, 0, 0 }, { 1, 1, 1, 1 }, { 0.25f, 0.5f, 0.75f, 1.0f },
                                        { 1, 0, 0, 0.5f }, { 128.0f / 255, 64.0f / 255, 32.0f / 255, 16.0f / 255 } };
    struct g3d_sampler s;
    u32 a, b, c, i, j;
    for (a = 0; a < 6; a++)                 /* every wrap on every axis, with and without the cube rule */
        for (b = 0; b < 6; b++)
            for (c = 0; c < 6; c++)
                for (i = 0; i < 2; i++) {
                    sampler_default(&s);
                    s.wrap_u = a;
                    s.wrap_v = b;
                    s.wrap_p = c;
                    s.flags = i ? G3D_SAMPLER_CUBE : 0;
                    tsc_check(&s);
                    if (i) {
                        u32 k[8];
                        g3d_tsc_entry(k, &s);
                        CHECK((k[0] & 0x1ffu) == G3D_WRAP_EDGE * 0x49u, "cube: word 0 %08x, not edge on every axis", k[0]);
                    }
                }
    for (a = 0; a < 2; a++)                 /* filters x anisotropy */
        for (b = 0; b < 2; b++)
            for (c = 0; c < 3; c++)
                for (i = 0; i <= 20; i++) {
                    sampler_default(&s);
                    s.mag = a;
                    s.min = b;
                    s.mip = c;
                    s.max_aniso = i;
                    tsc_check(&s);
                }
    for (i = 0; i < sizeof lods / sizeof lods[0]; i++)     /* bias x min x max */
        for (j = 0; j < sizeof lods / sizeof lods[0]; j++)
            for (a = 0; a < sizeof lods / sizeof lods[0]; a++) {
                sampler_default(&s);
                s.lod_bias = lods[i];
                s.min_lod = lods[j];
                s.max_lod = lods[a];
                tsc_check(&s);
            }
    for (i = 0; i < sizeof borders / sizeof borders[0]; i++) {
        sampler_default(&s);
        s.wrap_u = s.wrap_v = G3D_WRAP_BORDER;
        memcpy(s.border, borders[i], sizeof s.border);
        tsc_check(&s);
    }
    /* NaN: no LOD (Mesa's CLAMP keeps a NaN, whose int conversion C
     * leaves undefined) */
    {
        u32 k[8];
        union { u32 u; float f; } nan;
        nan.u = 0x7fc00000u;
        sampler_default(&s);
        s.lod_bias = s.min_lod = s.max_lod = nan.f;
        g3d_tsc_entry(k, &s);
        CHECK(((k[1] >> 12) & 0x1fff) == 0 && k[2] == 0, "NaN LOD values: bias %x, word 2 %08x", (k[1] >> 12) & 0x1fff,
              k[2]);
    }
    printf("  TSC: %u entries match nv50_sampler_state_create\n", tsc_cases);
}

/* ------------------------------------------------------------ GL's parameters (G5) */

/* GL/gl.h's numbers and what Mesa's state tracker makes of them
 * (st_atom_sampler.c: GL_CLAMP is PIPE_TEX_WRAP_CLAMP there; here
 * clamp-to-edge by decision D3, G3D_WRAP_CLAMP_GL under GlClampSpec) */
#define GL_NEAREST                0x2600
#define GL_LINEAR                 0x2601
#define GL_NEAREST_MIPMAP_NEAREST 0x2700
#define GL_LINEAR_MIPMAP_NEAREST  0x2701
#define GL_NEAREST_MIPMAP_LINEAR  0x2702
#define GL_LINEAR_MIPMAP_LINEAR   0x2703
#define GL_CLAMP                  0x2900
#define GL_REPEAT                 0x2901
#define GL_CLAMP_TO_EDGE          0x812F

static void test_gl(void)
{
    static const struct { u32 gl, min, mip; } mins[] = {
        { GL_NEAREST, NV_TSC_1_MIN_FILTER_NEAREST, NV_TSC_1_MIP_FILTER_NONE },
        { GL_LINEAR, NV_TSC_1_MIN_FILTER_LINEAR, NV_TSC_1_MIP_FILTER_NONE },
        { GL_NEAREST_MIPMAP_NEAREST, NV_TSC_1_MIN_FILTER_NEAREST, NV_TSC_1_MIP_FILTER_NEAREST },
        { GL_LINEAR_MIPMAP_NEAREST, NV_TSC_1_MIN_FILTER_LINEAR, NV_TSC_1_MIP_FILTER_NEAREST },
        { GL_NEAREST_MIPMAP_LINEAR, NV_TSC_1_MIN_FILTER_NEAREST, NV_TSC_1_MIP_FILTER_LINEAR },
        { GL_LINEAR_MIPMAP_LINEAR, NV_TSC_1_MIN_FILTER_LINEAR, NV_TSC_1_MIP_FILTER_LINEAR },
    };
    static const struct { u32 gl, spec, hw; } wraps[] = {
        { GL_REPEAT, 0, NV_G80_TSC_WRAP_WRAP }, { GL_CLAMP, 0, NV_G80_TSC_WRAP_CLAMP_TO_EDGE },
        { GL_CLAMP, 1, NV_G80_TSC_WRAP_CLAMP_OGL }, { GL_CLAMP_TO_EDGE, 0, NV_G80_TSC_WRAP_CLAMP_TO_EDGE },
    };
    u32 i, j, k[8];
    struct g3d_sampler s;
    for (i = 0; i < sizeof mins / sizeof mins[0]; i++)
        for (j = 0; j < sizeof wraps / sizeof wraps[0]; j++) {
            u32 g = mins[i].gl;
            memset(&s, 0, sizeof s);
            /* G5's mapping, as gl/ will write it: the filter pair, the wrap, GL 1.1's LOD range */
            s.min = g == GL_NEAREST || g == GL_NEAREST_MIPMAP_NEAREST || g == GL_NEAREST_MIPMAP_LINEAR
                  ? G3D_FILTER_NEAREST : G3D_FILTER_LINEAR;
            s.mip = g == GL_NEAREST || g == GL_LINEAR ? G3D_MIP_NONE
                  : g == GL_NEAREST_MIPMAP_NEAREST || g == GL_LINEAR_MIPMAP_NEAREST ? G3D_MIP_NEAREST : G3D_MIP_LINEAR;
            s.mag = G3D_FILTER_LINEAR;
            s.wrap_u = s.wrap_v = s.wrap_p = wraps[j].gl == GL_REPEAT ? G3D_WRAP_REPEAT
                                           : wraps[j].gl == GL_CLAMP && wraps[j].spec ? G3D_WRAP_CLAMP_GL : G3D_WRAP_EDGE;
            s.max_lod = 15.0f;
            g3d_tsc_entry(k, &s);
            CHECK((k[1] & NV_TSC_1_MIN_FILTER__MASK) == mins[i].min && (k[1] & NV_TSC_1_MIP_FILTER__MASK) == mins[i].mip &&
                  (k[1] & NV_TSC_1_MAG_FILTER__MASK) == NV_TSC_1_MAG_FILTER_LINEAR,
                  "GL min filter %04x: word 1 %08x", g, k[1]);
            CHECK((k[0] & NV_TSC_0_ADDRESS_U__MASK) >> NV_TSC_0_ADDRESS_U__SHIFT == wraps[j].hw &&
                  (k[0] & NV_TSC_0_ADDRESS_V__MASK) >> NV_TSC_0_ADDRESS_V__SHIFT == wraps[j].hw &&
                  (k[0] & NV_TSC_0_MAX_ANISOTROPY__MASK) == 0,
                  "GL wrap %04x (spec %u): word 0 %08x", wraps[j].gl, wraps[j].spec, k[0]);
            CHECK(k[2] == (15u * 256 << 12) && k[3] == 0, "GL LOD range: word 2 %08x", k[2]);
        }
}

int main(void)
{
    test_formats();
    test_layout();
    test_tic();
    test_tsc();
    test_gl();
    printf("test_g3d_tex: %d checks, %d failures\n", checks, fails);
    if (!fails) printf("ok\n");
    return fails ? 1 : 0;
}
