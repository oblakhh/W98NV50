/* SPDX-License-Identifier: MIT */
/*
 * pal.c - the palettes of P8 textures (hal32/design.md 18, "Paletted
 * textures"; docs/history/plans/paletted.md 3.2).
 *
 * The runtimes of every interface, DX5 to DX8, hand a texture's palette to
 * the HAL in DrawPrimitives2, before the draw that samples it
 * (docs/ddi/runtime.md 6, "Palettes"): D3DDP2OP_SETPALETTE binds a palette
 * handle to a surface handle and gives the palette's DDRAWIPAL_* flags,
 * D3DDP2OP_UPDATEPALETTE writes entries of a palette handle. DirectDraw's
 * palette callbacks are not called for textures. The palettes live in a
 * table keyed by the DirectDraw local and the handle (paltab.h), the
 * binding in the record of the texture's top level (SURFREC.pal_*). A
 * draw that samples a P8 texture compares the palette's generation with
 * the one its copy was made with (texture.c d3dtex_bind).
 */
#include "d3d/d3d.h"
#include "d3d/paltab.h"

DWORD hal_pal_on;                       /* PalTextures: 0 P8 not offered, 1 before DX8, 2 to DX8 too */
static struct paltab pt;                /* every process's palettes (the DLL's shared data) */
static u32 white_words[256];             /* a texture without a palette: opaque white */
static DWORD n_unbound, n_nosurf, n_full;

/* PalTextures (SETTINGS.md): 1, the default, offers P8 and ALPHAPALETTE
 * in the DX5-7 list, 0 hides them. 2, for tests, offers them to DX8
 * programs too: those take other formats when they find no P8, and
 * Grand Theft Auto III made hundreds of palettes only because it was
 * there. Read at DriverInit, where the format lists are made:
 * a change is in force after a restart. Logged when the value differs
 * from the one logged last, as the other switches are (DriverInit comes
 * for every DirectDraw object). */
static DWORD pal_logged = ~0ul;

void d3dpal_read_switch(void)
{
    hal_pal_on = hal_reg_dword_or("PalTextures", 1);
    if (hal_pal_on > 2) hal_pal_on = 1;
    if (hal_pal_on != pal_logged)
        hal_log("PalTextures %lu: P8 textures %s", hal_pal_on,
                hal_pal_on == 2 ? "offered" : hal_pal_on ? "offered before DX8" : "not offered");
    pal_logged = hal_pal_on;
}

/* the palette's entry, made if new; a DX8 context's palettes have alpha
 * (D3D8's peFlags is the alpha: SetPaletteEntries refuses alpha other
 * than 0xff unless ALPHAPALETTE is set) */
static int entry_of(D3DCTX *c, DWORD handle)
{
    int i = paltab_get(&pt, (u32)c->ddlcl, handle, hal_process_key());
    if (i < 0) {
        if (n_full++ < 4)
            hal_log("ctx %lu: palette handle %lu: the HAL's palette table is full (%u palettes): its textures are drawn "
                    "white", c->id, handle, PALTAB_N);
        return -1;
    }
    if (c->dxif >= 4) paltab_set_alpha(&pt, i, 1);
    return i;
}

static void log_tok(D3DCTX *c, const char *what, DWORD a, DWORD b, DWORD x, const DWORD *e, DWORD n)
{
    if (c->pal_logged++ >= 8) return;
    hal_log("ctx %lu (interface %lu): %s palette %lu %s %lu %s %lu%s %08lx %08lx", c->id, c->dxif, what, a,
            e ? "start" : "surface", b, e ? "entries" : "flags", x, e ? ":" : "", e && n ? e[0] : 0,
            e && n > 1 ? e[n - 1] : 0);
}

/* D3DDP2OP_SETPALETTE: the palette of surface handle s->dwSurfaceHandle,
 * with its flags; the top level of a texture of ours keeps it (a managed
 * texture's system-memory original gets one too, and is not ours) */
void d3dpal_set(D3DCTX *c, const D3DHAL_DP2SETPALETTE *s)
{
    LPDDRAWI_DDRAWSURFACE_LCL l = s->dwSurfaceHandle ? d3d_surface(c->ddlcl, s->dwSurfaceHandle) : NULL;
    SURFREC *r = l ? surf_of(l->lpGbl) : NULL;
    int i = entry_of(c, s->dwPaletteHandle);
    log_tok(c, "SETPALETTE", s->dwPaletteHandle, s->dwSurfaceHandle, s->dwPaletteFlags, NULL, 0);
    if (i >= 0 && c->dxif < 4) paltab_set_alpha(&pt, i, (s->dwPaletteFlags & DDRAWIPAL_ALPHA) != 0);
    if (!r) {
        n_nosurf++;
        return;
    }
    r->pal_dd = (DWORD)c->ddlcl;
    r->pal_h = s->dwPaletteHandle;
    r->pal_i = i >= 0 ? (DWORD)i + 1 : 0;
    /* DX5 MODULATE takes the texture's alpha if it has one: the bound
     * texture's palette may have brought it (legacy.c tex_alpha) */
    if (c->legacy_alpha_fix) d3d_legacy_texture(c);
}

/* D3DDP2OP_UPDATEPALETTE: entries of a palette (PALETTEENTRYs as DWORDs,
 * peRed in the low byte; token_end sized one structure) */
void d3dpal_update(D3DCTX *c, const D3DHAL_DP2UPDATEPALETTE *u)
{
    const DWORD *e = (const DWORD *)(u + 1);
    int i = entry_of(c, u->dwPaletteHandle);
    log_tok(c, "UPDATEPALETTE", u->dwPaletteHandle, u->wStartIndex, u->wNumEntries, e, u->wNumEntries);
    if (i >= 0) paltab_update(&pt, i, u->wStartIndex, (const u32 *)e, u->wNumEntries);
}

/* the table's entry of the texture whose top level is r, -1: none */
static int index_of(SURFREC *r)
{
    int i;
    if (!r->pal_dd) return -1;
    if (r->pal_i && r->pal_i <= pt.used && pt.e[r->pal_i - 1].a == r->pal_dd && pt.e[r->pal_i - 1].b == r->pal_h)
        return (int)r->pal_i - 1;
    if ((i = paltab_find(&pt, r->pal_dd, r->pal_h)) >= 0) r->pal_i = (DWORD)i + 1;
    return i;
}

BOOL d3dpal_alpha(SURFREC *r)
{
    int i = r ? index_of(r) : -1;
    return i >= 0 && pt.e[i].alpha;
}

/* The palette of the texture whose top level is r: its words
 * (G3D_TF_BGRA8) and generation. A texture no SETPALETTE named samples
 * opaque white, logged once for each record. */
const u32 *d3dpal_of(SURFREC *r, DWORD *gen)
{
    int i = index_of(r);
    if (!white_words[0]) {
        DWORD k;
        for (k = 0; k < 256; k++) white_words[k] = 0xFFFFFFFFu;
    }
    if (i < 0) {
        if (n_unbound++ < 8)
            hal_log("P8 texture %lux%lu: no palette named for it (SETPALETTE): drawn opaque white", r->width, r->height);
        *gen = 1;
        return white_words;
    }
    *gen = pt.e[i].gen;
    return paltab_words(&pt, i);
}

/* the palettes of a DirectDraw local (DestroyDDLocal), of a process
 * instance gone without one (the census's sweep: ddlcl NULL) */
void d3dpal_forget(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD key)
{
    DWORD n = paltab_free_local(&pt, (u32)ddlcl, key);
    if (n) hal_log("palettes: %lu freed (%s %08lx), %lu in use", n, ddlcl ? "dd local" : "process", ddlcl ? (DWORD)ddlcl : key,
                   pt.used);
}

/* ContextDestroy: what the context's P8 textures cost */
void d3dpal_report(D3DCTX *c)
{
    if (!c->pal_conv && !c->pal_logged) return;
    hal_log("ctx %lu: P8: %lu levels converted (%lu texels), %lu palette tokens; palettes in use %lu, SETPALETTE for "
            "surfaces not ours %lu", c->id, c->pal_conv, c->pal_texels, c->pal_logged, pt.used, n_nosurf);
}
