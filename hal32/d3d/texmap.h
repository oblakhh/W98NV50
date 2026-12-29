/* SPDX-License-Identifier: MIT */
/*
 * texmap.h - Direct3D's side of the HAL's textures (texture.c) over the
 * shared pushbuf/g3d_tex (docs/history/plans/opengl-plan.md 4.2, step G3): the
 * DirectDraw surface formats the HAL samples, each with the g3d_tex
 * format its block-linear copy holds, and a stage's sampler states as
 * g3d_tex's API-neutral sampler. Header only, free of Windows types:
 * hal32/tests/test_texmap.c holds it and g3d_tex.c to the words, offsets
 * and sizes texture.c produced before the move (tex_old.h), texture.c
 * checks the numbers below against the DDK headers at compile time.
 *
 * Numbers: D3DTADDRESS_*, D3DTFG_*, D3DTFN_*, D3DTFP_* of d3dtypes.h
 * (DX7; MIRRORONCE is DX8's), D3DFMT_* of d3d8types.h.
 */
#ifndef NV50HAL_TEXMAP_H
#define NV50HAL_TEXMAP_H

#include "nv50core/types.h"
#include "g3d_tex.h"

#define TM_ADDR_WRAP        1
#define TM_ADDR_MIRROR      2
#define TM_ADDR_CLAMP       3
#define TM_ADDR_BORDER      4
#define TM_ADDR_MIRRORONCE  5
#define TM_TFG_POINT        1
#define TM_TFG_LINEAR       2
#define TM_TFG_ANISOTROPIC  5
#define TM_TFN_POINT        1
#define TM_TFN_LINEAR       2
#define TM_TFN_ANISOTROPIC  3
#define TM_TFP_NONE         1
#define TM_TFP_POINT        2
#define TM_TFP_LINEAR       3
#define TM_FOURCC(a, b, c, d) ((u32)(u8)(a) | (u32)(u8)(b) << 8 | (u32)(u8)(c) << 16 | (u32)(u8)(d) << 24)
#define TM_FMT_L6V5U5       61
#define TM_FMT_Q8W8V8U8     63
#define TM_FMT_V16U16       64

/* ------------------------------------------------------------ formats */

#define TM_BUMP 0x80000000u             /* in .fourcc: a DDPF_BUMPDUDV format (rmask = du, amask = luminance) */
#define TM_PAL8 0x40000000u             /* in .fourcc: DDPF_PALETTEINDEXED8, 8-bit indices into a palette */
#define TM_CONV_NONE   0
#define TM_CONV_L6V5U5 1                /* an L6V5U5 surface, an X8L8V8U8 copy (texconv.h) */
#define TM_CONV_P8     2                /* P8 indices, an A8R8G8B8 copy of their palette's entries (paltab.h) */

/* A DirectDraw surface format the HAL samples, as format_of() matches it
 * (bits per pixel and masks of an RGB or bump DDPIXELFORMAT, or the
 * FOURCC; DX8's Q8W8V8U8 and V16U16 come as their D3DFORMAT in the FOURCC),
 * and the g3d_tex format of the copy the 3D engine samples. */
struct texmap_fmt {
    u32 bpp, rmask, amask, fourcc;
    u32 hw;                             /* G3D_TF_* */
    const char *name;
    u32 conv;                           /* TM_CONV_*: the copy is not the surface's texels */
};

static const struct texmap_fmt texmap_fmts[] = {
    { 32, 0x00FF0000, 0xFF000000, 0, G3D_TF_BGRA8, "A8R8G8B8", TM_CONV_NONE },
    { 32, 0x00FF0000, 0, 0, G3D_TF_BGRX8, "X8R8G8B8", TM_CONV_NONE },
    { 16, 0xF800, 0, 0, G3D_TF_B5G6R5, "R5G6B5", TM_CONV_NONE },
    { 16, 0x7C00, 0x8000, 0, G3D_TF_BGR5A1, "A1R5G5B5", TM_CONV_NONE },
    { 16, 0x7C00, 0, 0, G3D_TF_BGR5X1, "X1R5G5B5", TM_CONV_NONE },
    { 16, 0x0F00, 0xF000, 0, G3D_TF_BGRA4, "A4R4G4B4", TM_CONV_NONE },
    { 16, 0x0F00, 0, 0, G3D_TF_BGRX4, "X4R4G4B4", TM_CONV_NONE },
    /* bump maps: du and dv signed, luminance unsigned in .z
     * (shader/frontend/design.md: the fixed-function programs read du, dv from
     * .xy and L from .z) */
    { 16, 0x00FF, 0, TM_BUMP, G3D_TF_DUDV8, "V8U8", TM_CONV_NONE },
    /* L6V5U5: the G92 reads B6G5R5's 5-bit du/dv unsigned whatever the
     * TIC type says (docs/history/hardware-2026-12-13.md 2026-11-03), so the copy is X8L8V8U8,
     * converted by the CPU on upload (upload_conv, texconv.h); the
     * surface keeps its 16-bit texels for Lock, Blt and TEXBLT */
    { 16, 0x001F, 0xFC00, TM_BUMP, G3D_TF_DUDV8_L8, "L6V5U5", TM_CONV_L6V5U5 },
    { 32, 0x00FF, 0x00FF0000, TM_BUMP, G3D_TF_DUDV8_L8, "X8L8V8U8", TM_CONV_NONE },
    /* DX8's four-component and 16-bit bump formats (normal maps for
     * pixel shaders, 3DMark2001's Nature and pixel shader tests): the
     * runtime passes the D3DFORMAT as the FOURCC; all components signed */
    { 32, 0, 0, TM_FMT_Q8W8V8U8, G3D_TF_RGBA8_SNORM, "Q8W8V8U8", TM_CONV_NONE },
    { 32, 0, 0, TM_FMT_V16U16, G3D_TF_DUDV16, "V16U16", TM_CONV_NONE },
    /* DXT: DXT2 and DXT4 are DXT3 and DXT5 with premultiplied colour,
     * which sampling ignores */
    { 4, 0, 0, TM_FOURCC('D', 'X', 'T', '1'), G3D_TF_DXT1, "DXT1", TM_CONV_NONE },
    { 8, 0, 0, TM_FOURCC('D', 'X', 'T', '2'), G3D_TF_DXT3, "DXT2", TM_CONV_NONE },
    { 8, 0, 0, TM_FOURCC('D', 'X', 'T', '3'), G3D_TF_DXT3, "DXT3", TM_CONV_NONE },
    { 8, 0, 0, TM_FOURCC('D', 'X', 'T', '4'), G3D_TF_DXT5, "DXT4", TM_CONV_NONE },
    { 8, 0, 0, TM_FOURCC('D', 'X', 'T', '5'), G3D_TF_DXT5, "DXT5", TM_CONV_NONE },
    /* P8 (docs/history/plans/paletted.md): the card samples no indexed format, so
     * the copy holds the palette's entries, converted by the CPU when a
     * level or its palette changed (upload_conv, pushbuf/g3d_pal.h); the
     * surface keeps its indices for Lock, Blt and TEXBLT. The last row */
    { 8, 0, 0, TM_PAL8, G3D_TF_BGRA8, "P8", TM_CONV_P8 },
};
#define TEXMAP_NFMT (sizeof texmap_fmts / sizeof texmap_fmts[0])

/* ------------------------------------------------------------ samplers */

/* the texture stage states a sampler is made of, as the runtime set them
 * (D3DCTX.ts: DX8's filter numbers already mapped to DX7's) */
struct texmap_ts {
    u32 address_u, address_v, address_w;    /* D3DTSS_ADDRESSU/V/W: D3DTADDRESS_* */
    u32 mag, min, mip;                      /* MAGFILTER (D3DTFG_*), MINFILTER (D3DTFN_*), MIPFILTER (D3DTFP_*) */
    u32 max_anisotropy;                     /* MAXANISOTROPY */
    u32 lod_bias;                           /* MIPMAPLODBIAS: a float's bits */
    u32 max_mip_level;                      /* MAXMIPLEVEL: the largest level used */
    u32 border;                             /* BORDERCOLOR: A8R8G8B8 */
};

/* an address mode; values D3D does not define wrap */
static __inline u32 texmap_wrap(u32 a)
{
    switch (a) {
    case TM_ADDR_MIRROR: return G3D_WRAP_MIRROR;
    case TM_ADDR_CLAMP: return G3D_WRAP_EDGE;
    case TM_ADDR_BORDER: return G3D_WRAP_BORDER;
    case TM_ADDR_MIRRORONCE: return G3D_WRAP_MIRROR_ONCE;
    }
    return G3D_WRAP_REPEAT;
}

/* The sampler the stage's states describe (nv50_sampler_state_create's
 * input). point / clamp: PsDebug's bisecting switches (d3d.h
 * D3D_PSDBG_POINT: one texel of level 0, whatever the derivatives say;
 * D3D_PSDBG_CLAMP: clamp to the edge on u, v and w). cube: the stage's
 * texture is a cube map (G3D_SAMPLER_CUBE: clamped to the edge on every
 * axis whatever the address states say). force: the driver's forced
 * anisotropy (api.h settings.aniso, the tab and `nvset aniso`;
 * drivertab-plan T9): a linear (or anisotropic) minification becomes
 * anisotropic at at least that level, an application's higher
 * MAXANISOTROPY stays; point minification is left alone (pixel art,
 * fonts, lookup tables). Anisotropy is the application's only with an
 * ANISOTROPIC filter. Filters D3D does not define are linear; MIP filters
 * it does not define are none. MAXMIPLEVEL is the LOD's lower end;
 * the upper end is level 15. */
static __inline void texmap_sampler(struct g3d_sampler *g, const struct texmap_ts *s, int point, int clamp, int cube,
                                    u32 force)
{
    union { u32 u; float f; } bias;
    u32 mag = s->mag, min = s->min, mip = s->mip, aniso = 1;
    float minlod = (float)s->max_mip_level;
    bias.u = s->lod_bias;
    if (point) {
        mag = TM_TFG_POINT;
        min = TM_TFN_POINT;
        mip = TM_TFP_NONE;
        bias.f = 0.0f;
        minlod = 0.0f;
    }
    g->wrap_u = clamp ? G3D_WRAP_EDGE : texmap_wrap(s->address_u);
    g->wrap_v = clamp ? G3D_WRAP_EDGE : texmap_wrap(s->address_v);
    g->wrap_p = clamp ? G3D_WRAP_EDGE : texmap_wrap(s->address_w);
    g->flags = cube ? G3D_SAMPLER_CUBE : 0;
    g->compare = 0;                     /* Direct3D 7/8 has no depth textures */
    g->mag = mag == TM_TFG_POINT ? G3D_FILTER_NEAREST : G3D_FILTER_LINEAR;
    g->min = min == TM_TFN_POINT ? G3D_FILTER_NEAREST : G3D_FILTER_LINEAR;
    g->mip = mip == TM_TFP_POINT ? G3D_MIP_NEAREST : mip == TM_TFP_LINEAR ? G3D_MIP_LINEAR : G3D_MIP_NONE;
    if (min == TM_TFN_ANISOTROPIC || mag == TM_TFG_ANISOTROPIC) aniso = s->max_anisotropy;
    if (force >= 2 && (min == TM_TFN_LINEAR || min == TM_TFN_ANISOTROPIC) && aniso < force) aniso = force;
    g->max_aniso = aniso;
    g->lod_bias = bias.f;
    g->min_lod = minlod;
    g->max_lod = point ? 0.0f : 15.0f;
    g->border[0] = (float)((s->border >> 16) & 0xFF) / 255.0f;
    g->border[1] = (float)((s->border >> 8) & 0xFF) / 255.0f;
    g->border[2] = (float)(s->border & 0xFF) / 255.0f;
    g->border[3] = (float)(s->border >> 24) / 255.0f;
}

#endif
