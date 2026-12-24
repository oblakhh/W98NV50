/* SPDX-License-Identifier: MIT */
/*
 * legacy.c - the DX5/DX6 texture render states of pre-DX7 contexts
 * (interface 1/2: IDirect3DDevice2/3) as stage-0 texture stage states,
 * the way Wine's ddraw and vmhal9x map them (d3d/legacy.h has the tables
 * and their sources). Called from d3d_set_rs / d3d_set_tss when such a
 * state or stage 0's texture changes; a draw costs nothing more.
 *
 * Who translates: Motorhead (interface 1, 2026-11-10) got TEXTUREMAPBLEND
 * MODULATE together with stage-0 COLOROP MODULATE / TEXTURE / DIFFUSE,
 * so the runtime translated that one; whether it does so for every value
 * and for TEXTUREMAG/MIN/ADDRESS is not known (docs/ddi/questions-settled.md
 * 30, docs/open-points.md "Windows runtime").
 * Both work: the last write wins, as in Wine. MODULATE's alpha (the
 * texture's if it has alpha, else the vertex's) follows stage 0's texture
 * at every texture change, and an ALPHAOP the runtime writes as its own
 * translation is replaced by the texture's choice, for as long as
 * TEXTUREMAPBLEND is MODULATE and stage 0 looks like MODULATE
 * (legacy_fits_modulate on all six colour and alpha states); while the
 * application drives stage 0 otherwise, nothing is changed. The first
 * times each happens are logged.
 */
#include "d3d/d3d.h"
#include "d3d/legacy.h"

static DWORD n_map_log, n_end_log;

/* stage 0's texture has an alpha channel (Wine fixup_texture_alpha_op:
 * no texture counts as alpha, which the key reads as no texture anyway;
 * a format without dwRGBAlphaBitMask does not). DXT2-5 count as alpha
 * (Wine's test takes every FOURCC as without), DXT1 as without (its
 * DDPIXELFORMAT has no alpha; its 1-bit alpha is punch-through); DX6
 * introduced them, so no DX5 game asks. A P8 texture has alpha when its
 * palette has: its format never names one */
static BOOL tex_alpha(D3DCTX *c)
{
    LPDDRAWI_DDRAWSURFACE_LCL s;
    const DDPIXELFORMAT *pf;
    if (!c->tex_handle[0] || !c->ddlcl || !(s = d3d_surface(c->ddlcl, c->tex_handle[0]))) return TRUE;
    if (!(s->dwFlags & DDRAWISURF_HASPIXELFORMAT)) return FALSE;     /* the display's format: no alpha */
    pf = &s->lpGbl->ddpfSurface;
    if (pf->dwFlags & DDPF_FOURCC)
        return pf->dwFourCC == MAKEFOURCC('D', 'X', 'T', '2') || pf->dwFourCC == MAKEFOURCC('D', 'X', 'T', '3') ||
               pf->dwFourCC == MAKEFOURCC('D', 'X', 'T', '4') || pf->dwFourCC == MAKEFOURCC('D', 'X', 'T', '5');
    if (pf->dwFlags & DDPF_PALETTEINDEXED8) return d3dpal_alpha(surf_of(s->lpGbl));
    return (pf->dwFlags & DDPF_ALPHAPIXELS) && pf->dwRGBAlphaBitMask;
}

static void set0(D3DCTX *c, DWORD tss, DWORD v)
{
    c->legacy_setting = 1;
    d3d_set_tss(c, 0, tss, v);
    c->legacy_setting = 0;
}

static void apply_blend(D3DCTX *c)
{
    struct legacy_tss t[LG_MAX_TSS];
    BOOL alpha = tex_alpha(c);
    u32 n = legacy_blend_tss(c->legacy_blend, alpha, t), i;
    if (!n) {
        if (n_map_log++ < 8) hal_log("legacy: TEXTUREMAPBLEND %lu: no such value, stage 0 left as it is", c->legacy_blend);
        return;
    }
    for (i = 0; i < n; i++) set0(c, t[i].tss, t[i].value);
    if (n_map_log++ < 8)
        hal_log("legacy: ctx %lu TEXTUREMAPBLEND %lu -> stage 0 COLOROP %lu ALPHAOP %lu (texture %lu, %s alpha)", c->id,
                c->legacy_blend, c->ts[0][D3DTSS_COLOROP], c->ts[0][D3DTSS_ALPHAOP], c->tex_handle[0],
                alpha ? "with" : "without");
}

/* rs < 128 (d3d_set_rs) */
BOOL d3d_legacy_rs(D3DCTX *c, DWORD rs, DWORD v)
{
    u32 def, min, mip;
    static DWORD logged[4];             /* UNSUPPORTED states logged, by number (< 128) */
    switch (legacy_kind(rs, &def)) {
    case LG_MAP:
        break;
    case LG_UNSUPPORTED:
        if (v != def && rs < 128 && !(logged[rs >> 5] & (1u << (rs & 31)))) {
            logged[rs >> 5] |= 1u << (rs & 31);
            hal_log("legacy: ctx %lu render state %lu = %lx is not drawn (no caps bit claims it; logged once)", c->id, rs, v);
        }
        c->rs[rs] = v;                  /* kept, read by nothing: no state or constant is marked */
        return TRUE;
    case LG_IGNORE:
        c->rs[rs] = v;
        return TRUE;
    default:
        return FALSE;
    }
    c->rs[rs] = v;
    switch (rs) {
    case LG_RS_TEXTUREHANDLE: {
        static DWORD logged_th;
        if (v && logged_th++ < 4) D3D_LOG("TEXTUREHANDLE %lu -> stage 0 (interface %lu)", v, c->dxif);
        d3d_set_tss(c, 0, D3DTSS_TEXTUREMAP, v);    /* and the MODULATE rule there */
        break;
    }
    case LG_RS_TEXTUREMAPBLEND:
        if (v == c->legacy_blend) break;            /* Wine: the same value again changes nothing */
        c->legacy_blend = v;
        c->legacy_alpha_fix = v == LG_TBLEND_MODULATE || v == LG_TBLEND_MODULATEMASK;
        apply_blend(c);
        break;
    case LG_RS_TEXTUREMAG:
        set0(c, D3DTSS_MAGFILTER, legacy_mag(v));
        break;
    case LG_RS_TEXTUREMIN:
        legacy_min(v, &min, &mip);
        set0(c, D3DTSS_MINFILTER, min);
        set0(c, D3DTSS_MIPFILTER, mip);
        break;
    case LG_RS_TEXTUREADDRESS:
        set0(c, D3DTSS_ADDRESSU, v);
        set0(c, D3DTSS_ADDRESSV, v);
        break;
    case LG_RS_TEXTUREADDRESSU: set0(c, D3DTSS_ADDRESSU, v); break;
    case LG_RS_TEXTUREADDRESSV: set0(c, D3DTSS_ADDRESSV, v); break;
    case LG_RS_BORDERCOLOR:     set0(c, D3DTSS_BORDERCOLOR, v); break;
    case LG_RS_MIPMAPLODBIAS:   set0(c, D3DTSS_MIPMAPLODBIAS, v); break;   /* a float either way */
    case LG_RS_ANISOTROPY:      set0(c, D3DTSS_MAXANISOTROPY, v); break;   /* with an ANISOTROPIC filter only */
    }
    return TRUE;
}

/* stage 0 fits MODULATE with state tss set to v */
static BOOL looks_modulate(const D3DCTX *c, DWORD tss, DWORD v)
{
    static const DWORD st[6] = { D3DTSS_COLOROP, D3DTSS_COLORARG1, D3DTSS_COLORARG2, D3DTSS_ALPHAOP, D3DTSS_ALPHAARG1,
                                 D3DTSS_ALPHAARG2 };
    DWORD i;
    for (i = 0; i < 6; i++)
        if (!legacy_fits_modulate(st[i], st[i] == tss ? v : c->ts[0][st[i]])) return FALSE;
    return TRUE;
}

DWORD d3d_legacy_tss(D3DCTX *c, DWORD tss, DWORD v)
{
    BOOL was = looks_modulate(c, 0, 0), is = looks_modulate(c, tss, v);
    if (was && !is && n_end_log++ < 8)
        hal_log("legacy: ctx %lu stage 0 state %lu = %lu with TEXTUREMAPBLEND MODULATE: stage 0 is the application's "
                "(MODULATE's alpha follows the texture again when stage 0 is MODULATE's)", c->id, tss, v);
    if (is && tss == D3DTSS_ALPHAOP) return tex_alpha(c) ? D3DTOP_SELECTARG1 : D3DTOP_SELECTARG2;
    return v;
}

void d3d_legacy_texture(D3DCTX *c)
{
    DWORD aop;
    if (!looks_modulate(c, 0, 0)) return;
    aop = tex_alpha(c) ? D3DTOP_SELECTARG1 : D3DTOP_SELECTARG2;
    if (c->ts[0][D3DTSS_ALPHAOP] != aop) set0(c, D3DTSS_ALPHAOP, aop);
}
