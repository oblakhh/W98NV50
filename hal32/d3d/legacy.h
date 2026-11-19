/* SPDX-License-Identifier: MIT */
/*
 * legacy.h - the DX5/DX6 render states of the pre-DX7 interfaces
 * (IDirect3DDevice2/3, ContextCreate interface 1/2) as stage-0 texture
 * stage states (legacy.c applies them). Header only, free of Windows
 * types: hal32/tests/test_legacy.c checks the tables.
 *
 * Sources (read, not copied):
 *   - Wine dlls/ddraw/device.c d3d_device3_SetRenderState: the
 *     TEXTUREMAPBLEND table below, MODULATE's alpha by whether the
 *     texture has an alpha channel (fixup_texture_alpha_op, re-run on
 *     every SetTexture), TEXTUREMAG/MIN to the sampler filters,
 *     TEXTUREADDRESS(U/V) to the address modes. DECALMASK and
 *     MODULATEMASK are a FIXME there.
 *   - vmhal9x mesa3d.c MesaApplyDX5TexBlend: the same mapping inside a
 *     DrawPrimitives2 driver, on stage 0, with MODULATE's alpha as an op
 *     of its own. Where it differs from Wine it looks wrong and is not
 *     followed (ref/vmhal9x, read 2026-11-10): DECALALPHA has colour and
 *     alpha ops swapped (colour SELECTARG2: the texture's colour lost),
 *     TEXTUREMIN reads LINEARMIPNEAREST / MIPLINEAR the GL way round,
 *     MIPNEAREST falls through to NEAREST (no mip levels), and the
 *     TEXTUREMIN case also sets the alpha-test function.
 *   - DX5/DX6 SDK "D3DTEXTUREBLEND": MODULATE multiplies the colours and
 *     takes the texture's alpha if it has one, else the vertex alpha;
 *     MODULATEALPHA multiplies both; DECAL and COPY replace colour and
 *     alpha; DECALALPHA blends the texture over the vertex colour by the
 *     texture's alpha and keeps the vertex alpha; ADD adds the colours
 *     and keeps the vertex alpha; DECALMASK and MODULATEMASK are "not
 *     supported" (DX6 SDK, as remembered: treated as DECAL / MODULATE
 *     and not advertised).
 * Both checked against ref/ on 2026-11-10 (Wine's table matches this
 * file; BORDERCOLOR is a FIXME in Wine, mapped here as the DX6 SDK's
 * stage-state successor).
 * Not verified against Windows here; d3dtest's legacy scenes compare
 * each value with the runtime's RGB device (docs/history/open-points-2026-11-13.md section 3).
 *
 * Numbers: D3DRENDERSTATE_* and D3DTSS_* of d3dtypes.h (DX7), D3DTOP_* /
 * D3DTA_* as keys.h FF_*, D3DTBLEND_* / D3DFILTER_* of d3dtypes.h;
 * test_legacy.c compares them with MinGW's headers when installed.
 */
#ifndef NV50HAL_LEGACY_H
#define NV50HAL_LEGACY_H

#include "nv50core/types.h"
#include "frontend/keys.h"

/* render states of the DX5/DX6 set (d3dtypes.h) */
#define LG_RS_TEXTUREHANDLE        1
#define LG_RS_ANTIALIAS            2
#define LG_RS_TEXTUREADDRESS       3
#define LG_RS_TEXTUREPERSPECTIVE   4
#define LG_RS_WRAPU                5
#define LG_RS_WRAPV                6
#define LG_RS_LINEPATTERN         10
#define LG_RS_MONOENABLE          11
#define LG_RS_ROP2                12
#define LG_RS_PLANEMASK           13
#define LG_RS_TEXTUREMAG          17
#define LG_RS_TEXTUREMIN          18
#define LG_RS_TEXTUREMAPBLEND     21
#define LG_RS_ZVISIBLE            30
#define LG_RS_SUBPIXEL            31
#define LG_RS_SUBPIXELX           32
#define LG_RS_STIPPLEDALPHA       33
#define LG_RS_STIPPLEENABLE       39
#define LG_RS_EDGEANTIALIAS       40
#define LG_RS_COLORKEYENABLE      41
#define LG_RS_BORDERCOLOR         43
#define LG_RS_TEXTUREADDRESSU     44
#define LG_RS_TEXTUREADDRESSV     45
#define LG_RS_MIPMAPLODBIAS       46
#define LG_RS_ZBIAS               47
#define LG_RS_ANISOTROPY          49
#define LG_RS_FLUSHBATCH          50
#define LG_RS_TRANSLUCENTSORTINDEPENDENT 51
#define LG_RS_STIPPLEPATTERN00    64
#define LG_RS_STIPPLEPATTERN31    95

/* DX7 texture stage states the mapping writes (d3dtypes.h D3DTSS_*) */
#define LG_TSS_COLOROP             1
#define LG_TSS_COLORARG1           2
#define LG_TSS_COLORARG2           3
#define LG_TSS_ALPHAOP             4
#define LG_TSS_ALPHAARG1           5
#define LG_TSS_ALPHAARG2           6
#define LG_TSS_ADDRESSU           13
#define LG_TSS_ADDRESSV           14
#define LG_TSS_BORDERCOLOR        15
#define LG_TSS_MAGFILTER          16
#define LG_TSS_MINFILTER          17
#define LG_TSS_MIPFILTER          18
#define LG_TSS_MIPMAPLODBIAS      19
#define LG_TSS_MAXANISOTROPY      21

/* D3DTEXTUREBLEND */
#define LG_TBLEND_DECAL            1
#define LG_TBLEND_MODULATE         2
#define LG_TBLEND_DECALALPHA       3
#define LG_TBLEND_MODULATEALPHA    4
#define LG_TBLEND_DECALMASK        5
#define LG_TBLEND_MODULATEMASK     6
#define LG_TBLEND_COPY             7
#define LG_TBLEND_ADD              8

/* D3DTEXTUREFILTER (DX5) and the DX7 stage filters */
#define LG_FILTER_NEAREST          1
#define LG_FILTER_LINEAR           2
#define LG_FILTER_MIPNEAREST       3
#define LG_FILTER_MIPLINEAR        4
#define LG_FILTER_LINEARMIPNEAREST 5
#define LG_FILTER_LINEARMIPLINEAR  6
#define LG_TFG_POINT               1   /* D3DTFG_*: magnification */
#define LG_TFG_LINEAR              2
#define LG_TFN_POINT               1   /* D3DTFN_*: minification */
#define LG_TFN_LINEAR              2
#define LG_TFP_NONE                1   /* D3DTFP_*: between mip levels */
#define LG_TFP_POINT               2
#define LG_TFP_LINEAR              3

#define LG_R2_COPYPEN             13   /* wingdi.h: ROP2's default */

/* what the HAL does with a render state of a pre-DX7 context */
enum legacy_kind {
    LG_NOT_LEGACY = 0,     /* a state of the DX7 set, handled as before */
    LG_MAP,                /* becomes stage-0 texture stage states (legacy_map) */
    LG_IGNORE,             /* nothing to do: what it asks for is what the hardware does (perspective
                            * correction, subpixel accuracy, RGB colour model, a flushed batch) */
    LG_UNSUPPORTED         /* not drawn as asked (no caps bit claims it): logged once when set to
                            * other than its default */
};

struct legacy_tss { u32 tss, value; };
#define LG_MAX_TSS 6

/* the DX5 TEXTUREMAPBLEND value as stage-0 states into out[] (up to
 * LG_MAX_TSS); tex_alpha: the bound texture has an alpha channel (MODULATE
 * only). Returns how many, 0 for a value there is no mapping for. */
static __inline u32 legacy_blend_tss(u32 blend, int tex_alpha, struct legacy_tss *out)
{
    u32 n = 0, cop, aop;
#define LG_PUT(t, v) do { out[n].tss = (t); out[n].value = (v); n++; } while (0)
    switch (blend) {
    case LG_TBLEND_DECAL:
    case LG_TBLEND_DECALMASK:           /* "not supported" (DX6 SDK): as DECAL */
    case LG_TBLEND_COPY:                /* DECAL's twin (Wine) */
        LG_PUT(LG_TSS_COLOROP, FF_D3DTOP_SELECTARG1);
        LG_PUT(LG_TSS_COLORARG1, FF_D3DTA_TEXTURE);
        LG_PUT(LG_TSS_ALPHAOP, FF_D3DTOP_SELECTARG1);
        LG_PUT(LG_TSS_ALPHAARG1, FF_D3DTA_TEXTURE);
        return n;
    case LG_TBLEND_MODULATE:
    case LG_TBLEND_MODULATEMASK:        /* "not supported": as MODULATE */
    case LG_TBLEND_MODULATEALPHA:
        cop = FF_D3DTOP_MODULATE;
        aop = blend == LG_TBLEND_MODULATEALPHA ? FF_D3DTOP_MODULATE
            : tex_alpha ? FF_D3DTOP_SELECTARG1 : FF_D3DTOP_SELECTARG2;
        LG_PUT(LG_TSS_COLOROP, cop);
        LG_PUT(LG_TSS_COLORARG1, FF_D3DTA_TEXTURE);
        LG_PUT(LG_TSS_COLORARG2, FF_D3DTA_CURRENT);
        LG_PUT(LG_TSS_ALPHAOP, aop);
        LG_PUT(LG_TSS_ALPHAARG1, FF_D3DTA_TEXTURE);
        LG_PUT(LG_TSS_ALPHAARG2, FF_D3DTA_CURRENT);
        return n;
    case LG_TBLEND_DECALALPHA:          /* texture over the vertex colour by its alpha; vertex alpha */
        LG_PUT(LG_TSS_COLOROP, FF_D3DTOP_BLENDTEXTUREALPHA);
        LG_PUT(LG_TSS_COLORARG1, FF_D3DTA_TEXTURE);
        LG_PUT(LG_TSS_COLORARG2, FF_D3DTA_CURRENT);
        LG_PUT(LG_TSS_ALPHAOP, FF_D3DTOP_SELECTARG2);
        LG_PUT(LG_TSS_ALPHAARG2, FF_D3DTA_CURRENT);
        return n;
    case LG_TBLEND_ADD:                 /* colours added; vertex alpha */
        LG_PUT(LG_TSS_COLOROP, FF_D3DTOP_ADD);
        LG_PUT(LG_TSS_COLORARG1, FF_D3DTA_TEXTURE);
        LG_PUT(LG_TSS_COLORARG2, FF_D3DTA_CURRENT);
        LG_PUT(LG_TSS_ALPHAOP, FF_D3DTOP_SELECTARG2);
        LG_PUT(LG_TSS_ALPHAARG2, FF_D3DTA_CURRENT);
        return n;
    default:
        return 0;
    }
#undef LG_PUT
}

/* MODULATE's stage-0 alpha is the texture's when it has alpha, else the
 * vertex's; a stage-0 state written while that rule is in force either
 * fits it (the runtime's own translation, or the same values again:
 * the rule stays, and an ALPHAOP is replaced by the texture's choice) or
 * not (the application drives stage 0 itself: the rule ends). DIFFUSE is
 * CURRENT on stage 0. */
static __inline int legacy_fits_modulate(u32 tss, u32 v)
{
    switch (tss) {
    case LG_TSS_COLOROP:   return v == FF_D3DTOP_MODULATE;
    case LG_TSS_COLORARG1: case LG_TSS_ALPHAARG1: return v == FF_D3DTA_TEXTURE;
    case LG_TSS_COLORARG2: case LG_TSS_ALPHAARG2: return v == FF_D3DTA_CURRENT || v == FF_D3DTA_DIFFUSE;
    case LG_TSS_ALPHAOP:   return v == FF_D3DTOP_SELECTARG1 || v == FF_D3DTOP_SELECTARG2;
    default:               return 1;
    }
}

/* TEXTUREMAG (D3DFILTER_*) as D3DTFG_*; the mip forms (not valid for
 * magnification) by their filter within a level */
static __inline u32 legacy_mag(u32 v)
{
    return v == LG_FILTER_LINEAR || v == LG_FILTER_MIPLINEAR || v == LG_FILTER_LINEARMIPLINEAR ? LG_TFG_LINEAR
                                                                                                : LG_TFG_POINT;
}

/* TEXTUREMIN (D3DFILTER_*) as D3DTFN_* and D3DTFP_* (Wine's table):
 * MIPNEAREST point + nearest level, MIPLINEAR bilinear + nearest level,
 * LINEARMIPNEAREST point + between levels, LINEARMIPLINEAR trilinear;
 * an unknown value is NEAREST (Wine: FIXME, point) */
static __inline void legacy_min(u32 v, u32 *min, u32 *mip)
{
    switch (v) {
    case LG_FILTER_LINEAR:           *min = LG_TFN_LINEAR; *mip = LG_TFP_NONE; break;
    case LG_FILTER_MIPNEAREST:       *min = LG_TFN_POINT;  *mip = LG_TFP_POINT; break;
    case LG_FILTER_MIPLINEAR:        *min = LG_TFN_LINEAR; *mip = LG_TFP_POINT; break;
    case LG_FILTER_LINEARMIPNEAREST: *min = LG_TFN_POINT;  *mip = LG_TFP_LINEAR; break;
    case LG_FILTER_LINEARMIPLINEAR:  *min = LG_TFN_LINEAR; *mip = LG_TFP_LINEAR; break;
    default:                         *min = LG_TFN_POINT;  *mip = LG_TFP_NONE; break;
    }
}

/* the DX5/DX6 render states of a pre-DX7 context (interface < 3), by
 * what the HAL does with them; *def: the default value (an UNSUPPORTED
 * state set to it is not logged) */
static __inline u32 legacy_kind(u32 rs, u32 *def)
{
    *def = 0;
    switch (rs) {
    case LG_RS_TEXTUREHANDLE: case LG_RS_TEXTUREADDRESS: case LG_RS_TEXTUREADDRESSU: case LG_RS_TEXTUREADDRESSV:
    case LG_RS_TEXTUREMAG: case LG_RS_TEXTUREMIN: case LG_RS_TEXTUREMAPBLEND: case LG_RS_BORDERCOLOR:
    case LG_RS_MIPMAPLODBIAS: case LG_RS_ANISOTROPY:
        return LG_MAP;
    case LG_RS_TEXTUREPERSPECTIVE:      /* always perspective correct (PERSPECTIVE cap) */
    case LG_RS_MONOENABLE:              /* the RGB colour model only */
    case LG_RS_ZVISIBLE:                /* "not supported" (DX5/6 SDK) */
    case LG_RS_SUBPIXEL: case LG_RS_SUBPIXELX:  /* always subpixel accurate */
    case LG_RS_FLUSHBATCH:              /* every DrawPrimitives2 call is kicked */
    case LG_RS_TRANSLUCENTSORTINDEPENDENT:     /* no cap claims it */
        return LG_IGNORE;
    case LG_RS_ROP2: *def = LG_R2_COPYPEN; return LG_UNSUPPORTED;     /* no ROP2 cap */
    case LG_RS_PLANEMASK: *def = 0xFFFFFFFFu; return LG_UNSUPPORTED;
    case LG_RS_ANTIALIAS:               /* no ANTIALIASSORT* cap (forced FSAA is the setting's) */
    case LG_RS_WRAPU: case LG_RS_WRAPV: /* cylindrical wrapping, as WRAP0-7: not emulated (shader/frontend/design.md section 8) */
    case LG_RS_LINEPATTERN:             /* no LINEPATTERNREP cap */
    case LG_RS_STIPPLEDALPHA: case LG_RS_STIPPLEENABLE:  /* no stipple caps */
    case LG_RS_EDGEANTIALIAS:           /* no ANTIALIASEDGES cap */
        return LG_UNSUPPORTED;
    case LG_RS_ZBIAS:                   /* the DX7 state as it is (emit_rs: polygon offset; ZBIAS cap) */
        return LG_NOT_LEGACY;
    default:
        if (rs >= LG_RS_STIPPLEPATTERN00 && rs <= LG_RS_STIPPLEPATTERN31) return LG_IGNORE;  /* only with STIPPLEENABLE */
        return LG_NOT_LEGACY;
    }
}

#endif
