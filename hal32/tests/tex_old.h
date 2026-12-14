/* SPDX-License-Identifier: MIT */
/*
 * tex_old.h - the texture layout, the TIC entries and the TSC entries of
 * hal32/d3d/texture.c as they were before step G3 of the OpenGL phase
 * moved their D3D-independent parts into pushbuf/g3d_tex.c
 * (docs/history/plans/opengl-plan.md section 8): the record test_texmap.c
 * holds the shared code and the HAL's D3D mapping to, byte for byte.
 *
 * Below the shims, every line is texture.c's text at commit 955e74b
 * (lines 35-38, 40-111, 128-162, 281-296, 514-537, 552-607), taken out of
 * the file by a script, except:
 *   - tic_write takes the entry's address `e` instead of its number in
 *     the HAL's table, and does not set flush_needed;
 *   - sampler takes the stage's states `s` (D3DCTX.ts[stage]) and the
 *     forced anisotropy `force` (hal_settings()->aniso) as arguments, and
 *     returns the eight words in `out` where it looked them up in the TSC
 *     cache and wrote them to the table (the cache is not the entry); its
 *     unused `*w` is gone.
 * The names are renamed by the macros below, so the test can hold the new
 * code beside them. Not to be edited: test_texmap.c pins the outputs over
 * its cases with digests taken before the move.
 */
#ifndef NV50HAL_TEX_OLD_H
#define NV50HAL_TEX_OLD_H

#include "nv50core/types.h"
#include "hw/nv50_defs.h"

/* ------------------------------------------------------------ shims */

typedef u32 DWORD;                      /* 32 bits, as on Win32 */
typedef u8 BYTE;
typedef int BOOL;
#define TRUE  1
#define FALSE 0

/* the numbers of d3dtypes.h (DX7) and d3d8types.h; test_texmap.c compares
 * them with MinGW's headers */
#define D3DTSS_ADDRESSU        13
#define D3DTSS_ADDRESSV        14
#define D3DTSS_BORDERCOLOR     15
#define D3DTSS_MAGFILTER       16
#define D3DTSS_MINFILTER       17
#define D3DTSS_MIPFILTER       18
#define D3DTSS_MIPMAPLODBIAS   19
#define D3DTSS_MAXMIPLEVEL     20
#define D3DTSS_MAXANISOTROPY   21
#define D3DTADDRESS_WRAP       1
#define D3DTADDRESS_MIRROR     2
#define D3DTADDRESS_CLAMP      3
#define D3DTADDRESS_BORDER     4
#define D3DTFG_POINT           1
#define D3DTFG_LINEAR          2
#define D3DTFG_ANISOTROPIC     5
#define D3DTFN_POINT           1
#define D3DTFN_LINEAR          2
#define D3DTFN_ANISOTROPIC     3
#define D3DTFP_NONE            1
#define D3DTFP_POINT           2
#define D3DTFP_LINEAR          3
#define D3DFMT_Q8W8V8U8        63
#define D3DFMT_V16U16          64
#define MAKEFOURCC(ch0, ch1, ch2, ch3) \
    ((DWORD)(BYTE)(ch0) | ((DWORD)(BYTE)(ch1) << 8) | ((DWORD)(BYTE)(ch2) << 16) | ((DWORD)(BYTE)(ch3) << 24))
/* hal32/d3d/d3d.h */
#define D3D_PSDBG_POINT        0x100u
#define D3D_PSDBG_CLAMP        0x200u

/* the old names, out of the way of the new code */
#define TXFMT        old_TXFMT
#define fmts         old_fmts
#define SURFREC      old_SURFREC
#define TEX          old_TEX
#define tile_mode    old_tile_mode
#define blocks_x     old_blocks_x
#define blocks_y     old_blocks_y
#define level_offset old_level_offset
#define face_stride  old_face_stride
#define tic_write    old_tic_write
#define wrap         old_wrap
#define dwf          old_dwf
#define fui          old_fui
#define sampler      old_sampler

/* ------------------------------------------------------------ texture.c at 955e74b */

#define MAX_TEX    1024                 /* TIC entries 0..1023 (the table has 2048) */
#define MAX_LEVELS 13                   /* 4096 x 4096 */
#define MAX_TSC    512
#define TS_ADDRESSW 25                  /* D3DTSS_ADDRESSW (DX8; DX7's d3dtypes.h stops at 24) */

/* Direct3D's formats and Mesa's TIC words for the matching gallium
 * formats (nv50_formats.c): D3DFMT_A8R8G8B8 is PIPE_FORMAT_B8G8R8A8_UNORM,
 * R5G6B5 B5G6R5_UNORM, A1R5G5B5 B5G5R5A1_UNORM, A4R4G4B4 B4G4R4A4_UNORM */
#define UNORM4 (NV_G80_TIC_TYPE_UNORM << NV_TIC_0_R_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_UNORM << NV_TIC_0_G_DATA_TYPE__SHIFT | \
                NV_G80_TIC_TYPE_UNORM << NV_TIC_0_B_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_UNORM << NV_TIC_0_A_DATA_TYPE__SHIFT)
#define SWZ(x, y, z, w) (NV_G80_TIC_SOURCE_##x << NV_TIC_0_X_SOURCE__SHIFT | NV_G80_TIC_SOURCE_##y << NV_TIC_0_Y_SOURCE__SHIFT | \
                         NV_G80_TIC_SOURCE_##z << NV_TIC_0_Z_SOURCE__SHIFT | NV_G80_TIC_SOURCE_##w << NV_TIC_0_W_SOURCE__SHIFT)
#define BUMP4 (NV_G80_TIC_TYPE_SNORM << NV_TIC_0_R_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_SNORM << NV_TIC_0_G_DATA_TYPE__SHIFT | \
               NV_G80_TIC_TYPE_UNORM << NV_TIC_0_B_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_UNORM << NV_TIC_0_A_DATA_TYPE__SHIFT)
#define SNORM4 (NV_G80_TIC_TYPE_SNORM << NV_TIC_0_R_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_SNORM << NV_TIC_0_G_DATA_TYPE__SHIFT | \
                NV_G80_TIC_TYPE_SNORM << NV_TIC_0_B_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_SNORM << NV_TIC_0_A_DATA_TYPE__SHIFT)
#define BUMP 0x80000000u                /* in .fourcc: a DDPF_BUMPDUDV format (rmask = du, amask = luminance) */
typedef struct {
    DWORD bpp, rmask, amask, fourcc;
    DWORD bw, bpb;                      /* block width and height (texels), bytes per block */
    DWORD tic0;
    DWORD copy, cpb;                    /* 2D-engine format of a raw copy, its bytes per pixel */
    const char *name;
    DWORD conv;                         /* CONV_*: the copy is not the surface's texels (bpb is the copy's) */
} TXFMT;
#define CONV_NONE   0
#define CONV_L6V5U5 1                   /* an L6V5U5 surface, an X8L8V8U8 copy (texconv.h) */
#define BGRA8 NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4
#define RAW16 NV_G80_SURFACE_FORMAT_B5G6R5_UNORM, 2
static const TXFMT fmts[] = {
    { 32, 0x00FF0000, 0xFF000000, 0, 1, 4, NV_TIC_0_COMPONENTS_SIZES_A8B8G8R8 | UNORM4 | SWZ(B, G, R, A), BGRA8,
      "A8R8G8B8", CONV_NONE },
    { 32, 0x00FF0000, 0, 0, 1, 4, NV_TIC_0_COMPONENTS_SIZES_A8B8G8R8 | UNORM4 | SWZ(B, G, R, ONE_FLOAT), BGRA8,
      "X8R8G8B8", CONV_NONE },
    { 16, 0xF800, 0, 0, 1, 2, NV_TIC_0_COMPONENTS_SIZES_B5G6R5 | UNORM4 | SWZ(B, G, R, ONE_FLOAT), RAW16,
      "R5G6B5", CONV_NONE },
    { 16, 0x7C00, 0x8000, 0, 1, 2, NV_TIC_0_COMPONENTS_SIZES_A1B5G5R5 | UNORM4 | SWZ(B, G, R, A), RAW16,
      "A1R5G5B5", CONV_NONE },
    { 16, 0x7C00, 0, 0, 1, 2, NV_TIC_0_COMPONENTS_SIZES_A1B5G5R5 | UNORM4 | SWZ(B, G, R, ONE_FLOAT), RAW16,
      "X1R5G5B5", CONV_NONE },
    { 16, 0x0F00, 0xF000, 0, 1, 2, NV_TIC_0_COMPONENTS_SIZES_A4B4G4R4 | UNORM4 | SWZ(B, G, R, A), RAW16,
      "A4R4G4B4", CONV_NONE },
    { 16, 0x0F00, 0, 0, 1, 2, NV_TIC_0_COMPONENTS_SIZES_A4B4G4R4 | UNORM4 | SWZ(B, G, R, ONE_FLOAT), RAW16,
      "X4R4G4B4", CONV_NONE },
    /* bump maps: du and dv signed, luminance unsigned in .z
     * (shader/frontend/design.md: the fixed-function programs read du, dv from
     * .xy and L from .z) */
    { 16, 0x00FF, 0, BUMP, 1, 2, NV_TIC_0_COMPONENTS_SIZES_G8R8 | BUMP4 | SWZ(R, G, ONE_FLOAT, ONE_FLOAT), RAW16,
      "V8U8", CONV_NONE },
    /* L6V5U5: the G92 reads B6G5R5's 5-bit du/dv unsigned whatever the
     * TIC type says (docs/history/hardware-2026-12-13.md 2026-11-03), so the copy is X8L8V8U8,
     * converted by the CPU on upload (upload_conv, texconv.h); the
     * surface keeps its 16-bit texels for Lock, Blt and TEXBLT */
    { 16, 0x001F, 0xFC00, BUMP, 1, 4, NV_TIC_0_COMPONENTS_SIZES_A8B8G8R8 | BUMP4 | SWZ(R, G, B, ONE_FLOAT), BGRA8,
      "L6V5U5", CONV_L6V5U5 },
    { 32, 0x00FF, 0x00FF0000, BUMP, 1, 4, NV_TIC_0_COMPONENTS_SIZES_A8B8G8R8 | BUMP4 | SWZ(R, G, B, ONE_FLOAT), BGRA8,
      "X8L8V8U8", CONV_NONE },
    /* DX8's four-component and 16-bit bump formats (normal maps for
     * pixel shaders, 3DMark2001's Nature and pixel shader tests): the
     * runtime passes the D3DFORMAT as the FOURCC; all components signed */
    { 32, 0, 0, D3DFMT_Q8W8V8U8, 1, 4, NV_TIC_0_COMPONENTS_SIZES_A8B8G8R8 | SNORM4 | SWZ(R, G, B, A), BGRA8,
      "Q8W8V8U8", CONV_NONE },
    { 32, 0, 0, D3DFMT_V16U16, 1, 4, NV_TIC_0_COMPONENTS_SIZES_R16_G16 | SNORM4 | SWZ(R, G, ONE_FLOAT, ONE_FLOAT), BGRA8,
      "V16U16", CONV_NONE },
    /* DXT: Mesa's DXT1_RGBA, DXT3_RGBA, DXT5_RGBA; DXT2 and DXT4 are the
     * same blocks with premultiplied colour, which sampling ignores */
    { 4, 0, 0, MAKEFOURCC('D', 'X', 'T', '1'), 4, 8, NV_TIC_0_COMPONENTS_SIZES_DXT1 | UNORM4 | SWZ(R, G, B, A), BGRA8,
      "DXT1", CONV_NONE },
    { 8, 0, 0, MAKEFOURCC('D', 'X', 'T', '2'), 4, 16, NV_TIC_0_COMPONENTS_SIZES_DXT23 | UNORM4 | SWZ(R, G, B, A),
      BGRA8, "DXT2", CONV_NONE },
    { 8, 0, 0, MAKEFOURCC('D', 'X', 'T', '3'), 4, 16, NV_TIC_0_COMPONENTS_SIZES_DXT23 | UNORM4 | SWZ(R, G, B, A),
      BGRA8, "DXT3", CONV_NONE },
    { 8, 0, 0, MAKEFOURCC('D', 'X', 'T', '4'), 4, 16, NV_TIC_0_COMPONENTS_SIZES_DXT45 | UNORM4 | SWZ(R, G, B, A),
      BGRA8, "DXT4", CONV_NONE },
    { 8, 0, 0, MAKEFOURCC('D', 'X', 'T', '5'), 4, 16, NV_TIC_0_COMPONENTS_SIZES_DXT45 | UNORM4 | SWZ(R, G, B, A),
      BGRA8, "DXT5", CONV_NONE },
};
#define NFMT (sizeof fmts / sizeof fmts[0])

/* shim: what blocks_x/y and level_offset read of a texture (the SURFREC
 * of each level holds its size; create() made it max(1, top >> level)) */
typedef struct {
    DWORD width, height;
} SURFREC;
typedef struct {
    SURFREC *lvl[6 * MAX_LEVELS];
    DWORD nlvl, nface, fmt;
} TEX;

/* nv50_tex_choose_tile_dims(nbx, nby, 1, false): the block height that
 * covers twice the level's rows, 4 to 64 rows (NV50_TILE_SIZE_Y) */
static DWORD tile_mode(DWORD h)
{
    DWORD ny = h * 2;
    return ny > 64 ? 0x40 : ny > 32 ? 0x30 : ny > 16 ? 0x20 : ny > 8 ? 0x10 : 0;
}

/* a level's size in blocks (texels for RGB formats) */
static DWORD blocks_x(const TEX *t, DWORD l) { return (t->lvl[l]->width + fmts[t->fmt].bw - 1) / fmts[t->fmt].bw; }
static DWORD blocks_y(const TEX *t, DWORD l) { return (t->lvl[l]->height + fmts[t->fmt].bw - 1) / fmts[t->fmt].bw; }

/* byte offset of level l in the block-linear copy and its tile mode
 * (Mesa: from the rows of blocks); l == nlvl gives the total size */
static DWORD level_offset(const TEX *t, DWORD l, DWORD *tm)
{
    DWORD i, off = 0;
    for (i = 0; i < t->nlvl; i++) {
        DWORD by = blocks_y(t, i), m = tile_mode(by), rows = 4u << (m >> 4);
        if (i == l) break;
        off += ((blocks_x(t, i) * fmts[t->fmt].bpb + 63) & ~63ul) * ((by + rows - 1) & ~(rows - 1));
    }
    if (tm) *tm = i < t->nlvl ? tile_mode(blocks_y(t, i)) : 0;
    return off;
}

/* bytes from one cube face to the next: Mesa's layer_stride, the chain
 * aligned to NV50_TILE_SIZE of level 0's tile mode (256 << (tm >> 4)) */
static DWORD face_stride(const TEX *t)
{
    DWORD tm0, a;
    level_offset(t, 0, &tm0);
    a = 256u << (tm0 >> 4);
    return (level_offset(t, t->nlvl, NULL) + a - 1) & ~(a - 1);
}

static void tic_write(DWORD *e, DWORD f, u64 addr, DWORD tm, BOOL cube, DWORD w, DWORD h, DWORD nlvl)
{
    e[0] = fmts[f].tic0;
    e[1] = (DWORD)addr;
    e[2] = 0x00001000u | NV_TIC_2_BORDER_SOURCE_COLOR | NV_TIC_2_NORMALIZED_COORDS |
           (cube ? NV_TIC_2_TEXTURE_TYPE_CUBEMAP : NV_TIC_2_TEXTURE_TYPE_TWO_D) | NV_TIC_2_LAYOUT_BLOCKLINEAR |
           ((DWORD)(addr >> 32) & 0xFF) | (tm & 0xF0) << 18;
    e[3] = 0x00300000;
    e[4] = 0x80000000u | w;
    e[5] = h | 1u << 16 | (nlvl - 1) << NV_TIC_5_MAP_MIP_LEVEL__SHIFT;      /* depth: cubes = 6 / 6 */
    e[6] = 0x03000000;
    e[7] = (nlvl - 1) << 4;             /* levels 0..nlvl-1 */
    (void)*(volatile DWORD *)&e[7];
}

static DWORD wrap(DWORD a)
{
    switch (a) {
    case D3DTADDRESS_MIRROR: return NV_G80_TSC_WRAP_MIRROR;
    case D3DTADDRESS_CLAMP: return NV_G80_TSC_WRAP_CLAMP_TO_EDGE;
    case D3DTADDRESS_BORDER: return NV_G80_TSC_WRAP_BORDER;
    case 5: return NV_G80_TSC_WRAP_MIRROR_ONCE_CLAMP_TO_EDGE;     /* D3DTADDRESS_MIRRORONCE (DX8) */
    }
    return NV_G80_TSC_WRAP_WRAP;
}

static float dwf(DWORD u)
{
    union { DWORD u; float f; } x;
    x.u = u;
    return x.f;
}

static DWORD fui(float f)
{
    union { DWORD u; float f; } x;
    x.f = f;
    return x.u;
}

static void sampler(const DWORD *s, DWORD dbg, BOOL cube, DWORD force, DWORD out[8])
{
    DWORD k[8], i, mag = s[D3DTSS_MAGFILTER], min = s[D3DTSS_MINFILTER], mip = s[D3DTSS_MIPFILTER], aniso = 1;
    DWORD au = s[D3DTSS_ADDRESSU], av = s[D3DTSS_ADDRESSV], aw = s[TS_ADDRESSW];
    float bias = dwf(s[D3DTSS_MIPMAPLODBIAS]), minlod = (float)s[D3DTSS_MAXMIPLEVEL];
    if (dbg & D3D_PSDBG_POINT) {        /* bisecting: one texel of level 0, whatever the derivatives say */
        mag = D3DTFG_POINT;
        min = D3DTFN_POINT;
        mip = D3DTFP_NONE;
        bias = 0.0f;
        minlod = 0.0f;
    }
    if ((dbg & D3D_PSDBG_CLAMP) || cube) au = av = aw = D3DTADDRESS_CLAMP;
    k[0] = 0x00026000u | wrap(au) << NV_TSC_0_ADDRESS_U__SHIFT | wrap(av) << NV_TSC_0_ADDRESS_V__SHIFT |
           wrap(aw) << NV_TSC_0_ADDRESS_P__SHIFT;
    k[1] = (mag == D3DTFG_POINT ? NV_TSC_1_MAG_FILTER_NEAREST : NV_TSC_1_MAG_FILTER_LINEAR) |
           (min == D3DTFN_POINT ? NV_TSC_1_MIN_FILTER_NEAREST : NV_TSC_1_MIN_FILTER_LINEAR) |
           (mip == D3DTFP_POINT ? NV_TSC_1_MIP_FILTER_NEAREST
            : mip == D3DTFP_LINEAR ? NV_TSC_1_MIP_FILTER_LINEAR : NV_TSC_1_MIP_FILTER_NONE);
    if (min == D3DTFN_ANISOTROPIC || mag == D3DTFG_ANISOTROPIC) aniso = s[D3DTSS_MAXANISOTROPY];
    if (force >= 2 && (min == D3DTFN_LINEAR || min == D3DTFN_ANISOTROPIC) && aniso < force) aniso = force;
    if (aniso >= 16) k[0] |= 7u << 20;
    else if (aniso >= 12) k[0] |= 6u << 20;
    else {
        k[0] |= (aniso >> 1) << 20;
        if (aniso >= 4) k[1] |= 6u << NV_TSC_1_TRILIN_OPT__SHIFT;
        else if (aniso >= 2) k[1] |= 4u << NV_TSC_1_TRILIN_OPT__SHIFT;
    }
    if (!(bias == bias)) bias = 0.0f;
    if (bias < -16.0f) bias = -16.0f;
    if (bias > 15.0f) bias = 15.0f;
    k[1] |= ((DWORD)(int)(bias * 256.0f) & 0x1FFF) << 12;
    if (minlod > 15.0f) minlod = 15.0f;  /* MAXMIPLEVEL: the largest level used */
    k[2] = (DWORD)((dbg & D3D_PSDBG_POINT) ? 0 : 15 * 256) << 12 | ((DWORD)(minlod * 256.0f) & 0xFFF);
    k[3] = 0;                           /* sRGB border bytes: no sRGB textures */
    k[4] = fui((float)((s[D3DTSS_BORDERCOLOR] >> 16) & 0xFF) / 255.0f);
    k[5] = fui((float)((s[D3DTSS_BORDERCOLOR] >> 8) & 0xFF) / 255.0f);
    k[6] = fui((float)(s[D3DTSS_BORDERCOLOR] & 0xFF) / 255.0f);
    k[7] = fui((float)(s[D3DTSS_BORDERCOLOR] >> 24) / 255.0f);
    for (i = 0; i < 8; i++) out[i] = k[i];
}

#endif
