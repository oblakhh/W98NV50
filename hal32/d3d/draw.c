/* SPDX-License-Identifier: MIT */
/*
 * draw.c - drawing with the fixed-function programs (hal32/design.md section
 * 16).
 *
 * Per draw: the framebuffer (hw.c), the fixed-function keys from the
 * context's state (shader/frontend: ff_build_keys), the two programs from
 * a cache (compiled on a miss by sh_compile_ffvs/ffps and placed in the
 * code buffer), their linkage, the constants (shader/frontend/ffconst.h),
 * the render states that are 3D-class state, the viewport, and the vertex
 * fetch from the vertex ring, into which each DrawPrimitives2 call's
 * vertices are copied (they are in system memory). Then the primitive.
 *
 * The program cache is the DLL's shared data and holds no pointer into a
 * process's heap (crt.c): code goes to the code buffer, the program info
 * and its defs are copied.
 */
#include "d3d/d3d.h"
#include "d3d/dblend.h"
#include "d3d/idx.h"
#include "d3d/vtx.h"
#include "d3d/zbias.h"
#include "d3d/zconv24.h"
#include "g3d.h"
#include "pcache.h"
#include "msaa.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "frontend/ffconst.h"
#include "ir/ir.h"

#define S3D NV50_SUBCH_3D

static u32 fui(float f)
{
    union { float f; u32 u; } x;
    x.f = f;
    return x.u;
}

static float dwf(DWORD u)
{
    union { DWORD u; float f; } x;
    x.u = u;
    return x.f;
}

static float rsf(const D3DCTX *c, DWORD rs)
{
    union { DWORD u; float f; } x;
    x.u = c->rs[rs];
    return x.f;
}

static void m1(DWORD mthd, DWORD v)
{
    pb_method1(chan_pb(), S3D, mthd, v);
}

/* --------------------------------------------------------- state set */

void d3d_ctx_init(D3DCTX *c)
{
    DWORD i;
    ff_state_init(&c->ff);
    tnl_init(c);
    c->wnear = c->wfar = 1.0f;
    c->rs[D3DRS_ZENABLE] = 1;
    c->rs[D3DRS_ZWRITEENABLE] = 1;
    c->rs[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
    c->rs[D3DRS_CULLMODE] = D3DCULL_CCW;
    c->rs[D3DRS_SHADEMODE] = D3DSHADE_GOURAUD;
    c->rs[D3DRS_FILLMODE] = D3DFILL_SOLID;
    c->rs[D3DRS_SRCBLEND] = D3DBLEND_ONE;
    c->rs[D3DRS_DESTBLEND] = D3DBLEND_ZERO;
    c->rs[D3DRS_ALPHAFUNC] = D3DCMP_ALWAYS;
    c->rs[D3DRS_BLENDOP] = D3DBLENDOP_ADD;
    c->rs[D3DRS_COLORWRITEENABLE] = 0xF;
    c->rs[D3DRS_STENCILFAIL] = c->rs[D3DRS_STENCILZFAIL] = c->rs[D3DRS_STENCILPASS] = D3DSTENCILOP_KEEP;
    c->rs[D3DRS_STENCILFUNC] = D3DCMP_ALWAYS;
    c->rs[D3DRS_STENCILMASK] = c->rs[D3DRS_STENCILWRITEMASK] = 0xFFFFFFFF;
    c->rs[D3DRS_POINTSIZE] = fui(1.0f);
    c->rs[D3DRS_POINTSIZE_MIN] = fui(1.0f);     /* D3D's defaults (Wine stateblock.c init_default_state) */
    c->rs[D3DRS_POINTSIZE_MAX] = fui(64.0f);
    c->rs[D3DRS_POINTSCALE_A] = fui(1.0f);
    c->rs[D3DRS_FOGEND] = fui(1.0f);
    c->rs[D3DRS_FOGDENSITY] = fui(1.0f);
    c->rs[D3DRS_MULTISAMPLEANTIALIAS] = TRUE;   /* DX8: multisample rasterization on by default (T10) */
    c->rs[D3DRS_MULTISAMPLEMASK] = 0xFFFFFFFF;
    c->zmin = 0.0f;
    c->zmax = 1.0f;
    c->dirty = D3DDIRTY_ALL;
    for (i = 0; i < FF_MAX_STAGES; i++) {   /* D3D's sampler defaults */
        c->ts[i][D3DTSS_ADDRESSU] = c->ts[i][D3DTSS_ADDRESSV] = c->ts[i][25] = D3DTADDRESS_WRAP;
        c->ts[i][D3DTSS_MAGFILTER] = D3DTFG_POINT;
        c->ts[i][D3DTSS_MINFILTER] = D3DTFN_POINT;
        c->ts[i][D3DTSS_MIPFILTER] = D3DTFP_NONE;
        c->ts[i][D3DTSS_MAXANISOTROPY] = 1;
    }
    /* the raw values state block capture reads (dp2.c): the same defaults,
     * the mip filter in DX8 numbering for DX8 contexts (D3DTEXF_NONE 0;
     * POINT is 1 in both); 2026-11-07 review */
    CopyMemory(c->ts_raw, c->ts, sizeof c->ts_raw);
    if (c->dxif >= 4)
        for (i = 0; i < FF_MAX_STAGES; i++) c->ts_raw[i][D3DTSS_MIPFILTER] = D3DTEXF_NONE;
}

/* Render states no constant reads (vs_constants, ps_constants,
 * fog_constants, tnl_constants: AMBIENT, FOG*, POINT*, TEXTUREFACTOR are
 * the ones they do) and the fixed-function keys do not hold either
 * (ff_state_set_rs): depth, stencil, blending, alpha test, culling, fill
 * and shade mode, colour writes, emitted by emit_rs alone. A change of one
 * of them leaves the constants as they are; every other state rebuilds
 * them as before (2026-11-09: every state did, and every draw pushed whole
 * constant sets). DITHERENABLE is key state since 2026-11-10 (the pixel
 * key's dither) but reads no constant: a new key is a new program, which
 * marks the constants itself (prepare). The blend states likewise under
 * a dither (dblend.h), and COLORKEYENABLE (the
 * key's ckey; prepare marks the constants when the key's range changes). */
#define RS_COLORKEYBLENDENABLE 144      /* d3dtypes.h D3DRENDERSTATE_COLORKEYBLENDENABLE (DX7 only) */

static BOOL rs_raster_only(DWORD rs)
{
    switch (rs) {
    case D3DRS_ZENABLE: case D3DRS_FILLMODE: case D3DRS_SHADEMODE: case D3DRS_ZWRITEENABLE:
    case D3DRS_ALPHATESTENABLE: case D3DRS_LASTPIXEL: case D3DRS_SRCBLEND: case D3DRS_DESTBLEND:
    case D3DRS_CULLMODE: case D3DRS_ZFUNC: case D3DRS_ALPHAREF: case D3DRS_ALPHAFUNC: case D3DRS_DITHERENABLE:
    case D3DRS_ALPHABLENDENABLE: case D3DRS_STENCILENABLE: case D3DRS_STENCILFAIL: case D3DRS_STENCILZFAIL:
    case D3DRS_STENCILPASS: case D3DRS_STENCILFUNC: case D3DRS_STENCILREF: case D3DRS_STENCILMASK:
    case D3DRS_STENCILWRITEMASK: case D3DRS_COLORWRITEENABLE: case D3DRS_BLENDOP:
    case D3DRS_MULTISAMPLEANTIALIAS: case D3DRS_MULTISAMPLEMASK: case FF_D3DRS_COLORKEYENABLE: case D3DRS_ZBIAS:
        return TRUE;
    }
    return FALSE;
}

void d3d_set_rs(D3DCTX *c, DWORD rs, DWORD v)
{
    /* DX3/5/6 applications (interface 0-2): their texture render states
     * (TEXTUREHANDLE, TEXTUREMAPBLEND, TEXTUREMAG/MIN, TEXTUREADDRESS(U/V),
     * BORDERCOLOR, MIPMAPLODBIAS, ANISOTROPY) become stage-0 states
     * (legacy.c); the states nothing draws are logged once there. The
     * runtime hands a DrawPrimitives2 driver the CreateSurfaceEx handle
     * of the texture's surface as TEXTUREHANDLE (Motorhead, interface 1,
     * 2026-11-10); vmhal9x's mesa3d.c binds stage 0 from it the same way.
     * DX7+ applications set D3DTSS_TEXTUREMAP. */
    if (c->dxif < 3 && rs < 128 && d3d_legacy_rs(c, rs, v)) return;
    if (rs < 256) {
        BOOL same = c->rs[rs] == v;     /* the hardware state and the constants are made from c->rs */
        c->rs[rs] = v;
        ff_state_set_rs(&c->ff, rs, v);
        if (same) return;
        if (rs == FF_D3DRS_COLORKEYENABLE) {
            static DWORD n_cke;
            if (n_cke++ < 8) hal_log("ctx %lu (interface %lu): COLORKEYENABLE = %lu", c->id, c->dxif, v);
        }
        if (rs == RS_COLORKEYBLENDENABLE && v) {
            /* DX7: key texels blended as transparent black instead of
             * discarded; no D3DPTEXTURECAPS_COLORKEYBLEND, so they are
             * discarded as with COLORKEYENABLE alone
             * (shader/frontend/design.md section 6) */
            static DWORD n_ckb;
            if (!n_ckb++) hal_log("ctx %lu: COLORKEYBLENDENABLE is not done (no COLORKEYBLEND cap): keyed texels are "
                                  "discarded as with COLORKEYENABLE alone (logged once)", c->id);
        }
        c->dirty |= D3DDIRTY_RS;
        if (!rs_raster_only(rs)) c->dirty |= D3DDIRTY_VSCONST | D3DDIRTY_PSCONST;
        return;
    }
    ff_state_set_rs(&c->ff, rs, v);
    c->dirty |= D3DDIRTY_RS | D3DDIRTY_VSCONST | D3DDIRTY_PSCONST;
}

/* the stage states a constant reads: the bump-env matrices and the
 * luminance scale and offset (ps_constants' aux c-space); the others are
 * sampler state (texture.c reads c->ts at every bind) or key state, and
 * a new key is a new program, which marks the constants (prepare) */
static BOOL tss_in_constants(DWORD tss)
{
    return tss >= 32 || (tss >= D3DTSS_BUMPENVMAT00 && tss <= D3DTSS_BUMPENVMAT11) || tss == D3DTSS_BUMPENVLSCALE ||
           tss == D3DTSS_BUMPENVLOFFSET;
}

void d3d_set_tss(D3DCTX *c, DWORD stage, DWORD tss, DWORD v)
{
    BOOL same;
    if (stage >= FF_MAX_STAGES) return;
    if (tss < 32) c->ts_raw[stage][tss] = v;
    if (tss == D3DTSS_TEXTUREMAP) {     /* DX7: a CreateSurfaceEx handle */
        c->tex_handle[stage] = v;
        c->tex_gen[stage] = 0;
        if (!stage && c->legacy_alpha_fix) d3d_legacy_texture(c);    /* DX5 MODULATE: alpha by the format */
        return;
    }
    if (!stage && c->legacy_alpha_fix && !c->legacy_setting && tss >= D3DTSS_COLOROP && tss <= D3DTSS_ALPHAARG2)
        v = d3d_legacy_tss(c, tss, v);
    /* DX8+ contexts (interface 4 and up) send D3DTEXF_* filters; the
     * sampler code reads the DX7 D3DTFG/TFN/TFP numbers (open question
     * 12: the runtime does not translate for a DX8-level driver, as
     * vmhal9x's mesa3d.c also assumes) */
    if (c->dxif >= 4) {
        if (tss == D3DTSS_MAGFILTER) v = v == D3DTEXF_POINT ? D3DTFG_POINT : v == D3DTEXF_ANISOTROPIC ? D3DTFG_ANISOTROPIC
                                         : v == D3DTEXF_NONE ? D3DTFG_POINT : D3DTFG_LINEAR;
        else if (tss == D3DTSS_MINFILTER) v = v == D3DTEXF_POINT || v == D3DTEXF_NONE ? D3DTFN_POINT
                                              : v == D3DTEXF_ANISOTROPIC ? D3DTFN_ANISOTROPIC : D3DTFN_LINEAR;
        else if (tss == D3DTSS_MIPFILTER) v = v == D3DTEXF_NONE ? D3DTFP_NONE : v == D3DTEXF_POINT ? D3DTFP_POINT
                                              : D3DTFP_LINEAR;
    }
    same = tss < 32 && c->ts[stage][tss] == v;
    if (tss < 32) c->ts[stage][tss] = v;
    if (tss == D3DTSS_ADDRESS) c->ts[stage][D3DTSS_ADDRESSU] = c->ts[stage][D3DTSS_ADDRESSV] = v;
    ff_state_set_tss(&c->ff, stage, tss, v);
    if (!same && tss_in_constants(tss)) c->dirty |= D3DDIRTY_PSCONST;
}

/* ------------------------------------------------------ program cache */

#define MAX_DEFS  96                     /* vs_1_1 may def any of c0..c95 */
typedef struct {
    DWORD used, stage, user, hash, keylen;  /* user: compiled from an application's tokens (key UKEY) */
    DWORD seq;                          /* the kick its last lookup's draw goes out with, or a few later (make_room) */
    DWORD ps14;                         /* an application's ps 1.4: PsDebug applies (d3d.h) */
    BYTE  key[sizeof(struct ffvs_key) > sizeof(struct ffps_key) ? sizeof(struct ffvs_key) : sizeof(struct ffps_key)];
    DWORD off;                          /* in the stage's code segment */
    struct sh_nv50_info info;
    struct sh_nv50_def defs[MAX_DEFS];
} PROG;
static PROG progs[PCACHE_PLACES];
static struct pcache pc;                /* the places of progs[] and their code (pcache.h) */
static DWORD draw_clock;                /* pc.clock when prepare() began its lookups */
static DWORD n_dropped, n_compiled, n_ulog, cache_epoch, n_unbound, n_ps_seen, n_pslog, n_dither_log, n_dblend_log, n_ckey_log;

/* The rasterizer's point state (Mesa nv50_state.c rasterizer create,
 * nv50_shader_state.c nv50_sprite_coords_validate); point_state() */
typedef struct {
    DWORD sprite;                       /* POINT_SPRITE_ENABLE: a point is the square of its size (D3D's) */
    DWORD map[8];                       /* POINT_COORD_REPLACE_MAP(0..7) */
    DWORD size;                         /* POINT_SIZE (float bits): for programs without a point size output */
    DWORD rules;                        /* POINT_RASTER_RULES */
} POINTST;

/* what the hardware state says (the DirectDraw channel's 3D object) */
static struct {
    D3DCTX *owner;                      /* the context whose state was emitted last */
    PROG *vp, *fp;
    DWORD vtx_gen;                      /* the call.gen whose streams are bound, 0 = none */
    /* what bind_streams emitted last (kept: a draw with the same ones
     * binds nothing); valid with vtx_gen != 0 */
    const PROG *b_vp;
    WORD b_streams;
    D3DVLAYOUT b_lay;
    DWORD b_stride[D3D_MAX_STREAMS], b_bytes[D3D_MAX_STREAMS];
    u64 b_gpu[D3D_MAX_STREAMS];
    BOOL d2_init;
    BOOL vp_rhw;                        /* the viewport as emitted is for XYZRHW vertices */
    double vp_lean;                     /* the lean the viewport's depth was emitted with (zrange) */
    BOOL vp_cleared;                    /* a Clear wrote VIEWPORT_HORIZ (d3ddraw_vp_cleared) */
    DWORD pcmap[8];                     /* the bound programs' POINT_COORD_REPLACE_MAP (sh_nv50_linkage) */
    POINTST pt;                         /* the point state as emitted (point_state) */
    BOOL pt_known;                      /* pt is what the channel has (not since g3d_init) */
} st;

/* A free place and room for a program's code: when there is none, the
 * programs used longest ago go, one by one. Their code is overwritten, so
 * the GPU must be done with it: a draw goes out at most PROG_KICKS kicks
 * after its programs' lookup (a ring segment or a texture may kick in
 * between), and one that recent may still be in the pushbuffer, which is
 * kicked first. A game that needs a new program now and then drops ones
 * it has not used for seconds and waits for nothing. */
#define PROG_KICKS 64u
static DWORD make_room(DWORD stage, DWORD hash, DWORD bytes)
{
    DWORD i, v, last, limit = stage ? D3D_FP_INTERNAL : D3D_VP_INTERNAL;    /* zpass.c's programs follow */
    while ((i = pcache_place(&pc, stage, hash, bytes, limit)) == PCACHE_END) {
        if ((v = pcache_oldest(&pc)) == PCACHE_END) return PCACHE_END;
        last = progs[v].seq + PROG_KICKS;
        if ((LONG)(last - blk->halLastSeq) > 0) {
            chan_submit();
            last = blk->halLastSeq;
        }
        chan_wait(last, PW_PROGDROP);
        if (st.vp == &progs[v]) st.vp = NULL;
        if (st.fp == &progs[v]) st.fp = NULL;
        if ((LONG)(pc.p[v].last - draw_clock) > 0) cache_epoch++;   /* this draw's own: looked up again (prepare) */
        progs[v].used = 0;
        pcache_drop(&pc, v);
        if (n_dropped++ < 4 || !(n_dropped & 255))
            hal_log("3D: program cache full: %lu dropped so far of %lu compiled, %lu held", n_dropped, n_compiled, pc.count);
    }
    return i;
}

/* the loaded copy of a compiled program as the code needs it elsewhere */
static void as_program(const PROG *p, struct sh_program *out)
{
    ZeroMemory(out, sizeof *out);
    out->stage = p->stage ? SH_STAGE_PIXEL : SH_STAGE_VERTEX;
    out->nv50 = p->info;
    out->nv50.defs = (struct sh_nv50_def *)p->defs;
}

/* phase 6: an application's shader, by its shader.c serial and the
 * state the compile depends on */
typedef struct {
    DWORD serial;
    struct sh_parse_opts o;
} UKEY;

/* The program each lookup kind (stage, user) found last: most draws ask
 * for the same programs as the draw before, and the key's comparison is
 * cheaper than its hash and the walk over the table (3DMark2001 SE's
 * game tests, 2026-11-18: the hash and the walk grew with OpenGL's key
 * fields to 20 % more `prog` time, 0.8 % of a high-detail frame). Checked
 * in full at every use, so a dropped program (used 0, or the place holding
 * another key) is never handed out. */
static PROG *prog_last[2][2];

static PROG *prog_found(DWORD i)
{
    pcache_use(&pc, i);
    progs[i].seq = blk->halLastSeq + 1;
    return &progs[i];
}

static PROG *get_prog(DWORD stage, DWORD user, const void *key, DWORD keylen, const DWORD *tok, DWORD ntok)
{
    DWORD h, i, bytes, *dst;
    struct sh_program sp;
    struct sh_diag d;
    int r;
    PROG *p = prog_last[stage ? 1 : 0][user ? 1 : 0];
    if (p && p->used && p->stage == stage && p->user == user && p->keylen == keylen && !memcmp(p->key, key, keylen))
        return prog_found((DWORD)(p - progs));
    h = ff_key_hash(key, keylen);
    for (i = pcache_first(&pc, h); i != PCACHE_END; i = pcache_next(&pc, i))
        if (progs[i].hash == h && progs[i].stage == stage && progs[i].user == user && progs[i].keylen == keylen &&
            !memcmp(progs[i].key, key, keylen))
            return prog_last[stage ? 1 : 0][user ? 1 : 0] = prog_found(i);
    ZeroMemory(&sp, sizeof sp);
    if (user)
        r = sh_compile_tokens_opts((const u32 *)tok, ntok, &((const UKEY *)key)->o, &sp, &d);
    else
        r = stage ? sh_compile_ffps((const struct ffps_key *)key, &sp, &d) : sh_compile_ffvs((const struct ffvs_key *)key, &sp, &d);
    if (r != SH_OK) {
        hal_log("3D: %s%s program does not compile: %s (token %lx: %08lx)", user ? "application's " : "",
                stage ? "pixel" : "vertex", d.msg, d.token, user && d.token < ntok ? tok[d.token] : 0);
        return NULL;
    }
    bytes = (sp.code_words * 4 + 255) & ~255ul;
    if (sp.nv50.ndef > MAX_DEFS || bytes > D3D_FP_INTERNAL || (i = make_room(stage, h, bytes)) == PCACHE_END) {
        hal_log("3D: %s program too large (%lu defs, %lu bytes)", stage ? "pixel" : "vertex", sp.nv50.ndef, bytes);
        sh_program_free(&sp);
        return NULL;
    }
    p = &progs[i];
    ZeroMemory(p, sizeof *p);
    p->used = 1;
    p->user = user;
    p->ps14 = user && stage && ntok && tok[0] == 0xFFFF0104ul;
    p->stage = stage;
    p->hash = h;
    p->keylen = keylen;
    CopyMemory(p->key, key, keylen);
    p->seq = blk->halLastSeq + 1;
    p->off = pcache_offset(&pc, i);
    p->info = sp.nv50;
    p->info.defs = NULL;
    if (sp.nv50.ndef) CopyMemory(p->defs, sp.nv50.defs, sp.nv50.ndef * sizeof(struct sh_nv50_def));
    /* a place nothing runs from (make_room); the bind flushes the code cache (g3d_programs) */
    dst = (DWORD *)(d3dhw_code_cpu() + (stage ? G3D_FP_SEG : G3D_VP_SEG) + p->off);
    CopyMemory(dst, sp.code, sp.code_words * 4);
    (void)*(volatile DWORD *)&dst[sp.code_words - 1];   /* the writes land before what follows */
    sh_program_free(&sp);
    n_compiled++;
    PROF_COUNT(PK_COMPILE, 1);
    if (user && n_ulog++ < 64) hal_log("3D: application's %s shader (serial %lu): program %lu, %lu instructions, %lu inputs, %lu outputs, "
                      "%lu gprs, %lu defs, samplers %lx, PsDebug %lx", stage ? "pixel" : "vertex", ((const UKEY *)key)->serial,
                      n_compiled, p->info.instructions, p->info.ninput, p->info.noutput, p->info.gpr_count, p->info.ndef,
                      p->info.sampler_mask, ((const UKEY *)key)->o.debug);
    else D3D_LOG("3D: %s program %lu: %lu instructions at %lx, %lu inputs, %lu gprs", stage ? "pixel" : "vertex",
                 n_compiled, p->info.instructions, p->off, p->info.ninput, p->info.gpr_count);
    if (p->ps14 && n_ulog <= 64) {      /* where its fetches landed (the APS water: 4 12 8 16 20, before 2026-11-08 1 11 7 15 19) */
        char line[96], *o = line;
        DWORD k;
        for (k = 0; k + 1 < p->info.instructions * 2 && o < line + sizeof line - 8; k += 2)
            if ((dst[k] & 0xf0000003ul) == 0xf0000001ul && (dst[k + 1] >> 29) <= 2) o += wsprintfA(o, " $r%lu", (dst[k] >> 2) & 0x7ful);
        *o = 0;
        hal_log("3D: ps 1.4 program %lu: texture blocks at%s", n_compiled, line);
    }
    return p;
}

/* ------------------------------------------- vertex fetch (FVF, D7 decl) */

typedef D3DVELEM VELEM;
typedef D3DVLAYOUT FVFINFO;

static DWORD float_fmt(DWORD n)
{
    static const DWORD f[5] = { 0, NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32, NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32,
                                NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32, NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32_32 };
    return f[n] | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT;
}

#define FMT_D3DCOLOR (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8_8 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_UNORM | \
                      NV50_3D_VERTEX_ARRAY_ATTRIB_BGRA)     /* bytes B, G, R, A */

static void elem(FVFINFO *v, VELEM *e, DWORD stream, DWORD off, DWORD comps, DWORD fmt, DWORD bytes)
{
    e->present = 1;
    e->stream = (BYTE)stream;
    e->offset = (BYTE)off;
    e->comps = (BYTE)comps;
    e->fmt = fmt;
    v->streams |= (WORD)(1u << stream);
    if (off + bytes > v->vsize[stream]) v->vsize[stream] = (WORD)(off + bytes);
}

void d3d_parse_fvf(DWORD fvf, FVFINFO *v)
{
    DWORD off = 0, i, ntex;
    static const BYTE tcsize[4] = { 2, 3, 4, 1 };   /* D3DFVF_TEXCOORDSIZEn codes */
    ZeroMemory(v, sizeof *v);
    switch (fvf & D3DFVF_POSITION_MASK) {
    case 0:                             /* no position: nothing to draw (the draw is refused) */
        break;
    case D3DFVF_XYZRHW:
        elem(v, &v->pos, 0, 0, 4, float_fmt(4), 16);
        off = 16;
        v->decl |= FF_DECL_XYZRHW;
        break;
    case D3DFVF_XYZ:
        elem(v, &v->pos, 0, 0, 3, float_fmt(3), 12);
        off = 12;
        break;
    default: {                          /* XYZB1..5: blending weights after xyz (D4) */
        DWORD nb = (((fvf & D3DFVF_POSITION_MASK) - D3DFVF_XYZB1) >> 1) + 1;
        elem(v, &v->pos, 0, 0, 3, float_fmt(3), 12);
        off = 12 + 4 * nb;
        break;
    }
    }
    if (fvf & D3DFVF_NORMAL) {
        elem(v, &v->normal, 0, off, 3, float_fmt(3), 12);
        off += 12;
        v->decl |= FF_DECL_NORMAL;
    }
    if (fvf & D3DFVF_PSIZE) {
        elem(v, &v->psize, 0, off, 1, float_fmt(1), 4);
        off += 4;
        v->decl |= FF_DECL_PSIZE;
    }
    if (fvf & D3DFVF_DIFFUSE) {
        elem(v, &v->diffuse, 0, off, 4, FMT_D3DCOLOR, 4);
        off += 4;
        v->decl |= FF_DECL_DIFFUSE;
    }
    if (fvf & D3DFVF_SPECULAR) {
        elem(v, &v->specular, 0, off, 4, FMT_D3DCOLOR, 4);
        off += 4;
        v->decl |= FF_DECL_SPECULAR;
    }
    ntex = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
    for (i = 0; i < ntex && i < 8; i++) {
        DWORD n = tcsize[(fvf >> (16 + 2 * i)) & 3];
        elem(v, &v->tc[i], 0, off, n, float_fmt(n), 4 * n);
        v->tc_dims[i] = (BYTE)n;
        off += 4 * n;
    }
}

/* DX8 declaration tokens (d3d8types.h D3DVSD_*): STREAM selects a stream
 * and restarts the offset at 0, STREAMDATA REG places a register's data
 * there, SKIP passes DWORDs over, CONSTMEM carries constants for a vertex
 * shader (none for fixed function), EXT is skipped, END ends it. The
 * registers are the fixed-function inputs (D3DVSDE_*): tweening
 * (POSITION2, NORMAL2), the tessellator and blend weights are not
 * advertised, so a declaration using them is refused. */
const char *d3d_parse_decl(const DWORD *tok, DWORD n, FVFINFO *v, int vs)
{
    static const BYTE dsize[8] = { 4, 8, 12, 16, 4, 4, 4, 8 };    /* D3DVSDT_* bytes */
    static const BYTE dcomp[8] = { 1, 2, 3, 4, 4, 4, 2, 4 };
    DWORD i, stream = 0, off = 0;
    ZeroMemory(v, sizeof *v);
    for (i = 0; i < n; i++) {
        DWORD t = tok[i], type = t >> 29;
        if (t == 0xFFFFFFFFul) break;   /* D3DVSD_END */
        switch (type) {
        case 0:                         /* NOP */
            break;
        case 1:                         /* STREAM */
            if (t & (1ul << 28)) return "tessellator stream";
            stream = t & 0xF;
            off = 0;
            break;
        case 2:                         /* STREAMDATA: REG or SKIP */
            if (t & (1ul << 28)) {
                off += 4 * ((t >> 16) & 0xF);
            } else {
                DWORD reg = t & 0x1F, dt = (t >> 16) & 0xF, fmt;
                VELEM *e;
                if (dt > 7) return "unknown data type";
                switch (dt) {
                case 4: fmt = FMT_D3DCOLOR; break;     /* D3DCOLOR */
                case 5: fmt = NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8_8 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_USCALED; break;
                case 6: fmt = NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_16_16 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_SSCALED; break;
                case 7: fmt = NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_16_16_16_16 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_SSCALED; break;
                default: fmt = float_fmt(dt + 1); break;
                }
                if (vs) {               /* a vertex shader: v# as given, any type (phase 6) */
                    if (reg >= 16) return "vertex shader input above v15";
                    if (off + dsize[dt] > 256) return "element past 256 bytes";
                    elem(v, &v->vreg[reg], stream, off, dcomp[dt], fmt, dsize[dt]);
                    v->vreg_mask |= (WORD)(1u << reg);
                    off += dsize[dt];
                    break;
                }
                switch (reg) {
                case 0:                 /* POSITION: xyz (fixed function has no w input) */
                    if (dt != 2) return "position not FLOAT3";
                    e = &v->pos;
                    break;
                case 3: e = &v->normal; v->decl |= FF_DECL_NORMAL; break;
                case 4: e = &v->psize; v->decl |= FF_DECL_PSIZE; break;
                case 5: e = &v->diffuse; v->decl |= FF_DECL_DIFFUSE; break;
                case 6: e = &v->specular; v->decl |= FF_DECL_SPECULAR; break;
                case 1: return "blend weights (no vertex blending advertised)";
                case 2: return "blend indices (no indexed vertex blending advertised)";
                default:
                    if (reg >= 7 && reg <= 14) {
                        e = &v->tc[reg - 7];
                        v->tc_dims[reg - 7] = dcomp[dt];
                        break;
                    }
                    return "tweening or an unknown register";
                }
                if (off + dsize[dt] > 256) return "element past 256 bytes";
                elem(v, e, stream, off, dcomp[dt], fmt, dsize[dt]);
                off += dsize[dt];
            }
            break;
        case 3:
            return "tessellator";
        case 4:                         /* CONSTMEM: count 4-DWORD constants follow */
            i += 4 * ((t >> 25) & 0xF);
            break;
        case 5:                         /* EXT: count DWORDs follow */
            i += (t >> 24) & 0x1F;
            break;
        default:
            return "unknown token";
        }
    }
    if (vs ? !v->vreg_mask : !v->pos.present) return vs ? "no inputs" : "no position";
    return NULL;
}

static const VELEM *elem_for(const FVFINFO *v, DWORD sem, DWORD idx)
{
    switch (sem) {
    case IR_SEM_POSITION:
    case IR_SEM_POSITIONT: return idx == 0 ? &v->pos : NULL;
    case IR_SEM_NORMAL: return idx == 0 ? &v->normal : NULL;
    case IR_SEM_PSIZE: return &v->psize;
    case IR_SEM_COLOR: return idx == 0 ? &v->diffuse : idx == 1 ? &v->specular : NULL;
    case IR_SEM_TEXCOORD: return idx < 8 ? &v->tc[idx] : NULL;
    case IR_SEM_GENERIC: return idx < 16 && v->vreg_mask ? &v->vreg[idx] : NULL;   /* DX8 vs_1_1: v# */
    }
    return NULL;
}

/* the vertex program's inputs from streams at gpu[s], stride[s] apart,
 * count vertices in each (bytes[s] of them in the ring) */
static void bind_streams(const PROG *vp, const FVFINFO *v, const DWORD *stride, const u64 *gpu, const DWORD *bytes)
{
    struct pb *p = chan_pb();
    DWORD attrib[16], fetch_on = 0, k, a;
    for (a = 0; a < 16; a++) attrib[a] = 0x7e080010;           /* FLOAT 32_32_32_32 CONST: (0, 0, 0, 1) */
    for (k = 0; k < vp->info.ninput; k++) {
        const struct sh_nv50_varying *in = &vp->info.in[k];
        const VELEM *e = elem_for(v, in->sem, in->sem_index);
        a = in->hw;
        if (a >= 16) continue;
        if (e && e->present) {
            attrib[a] = e->fmt | a;     /* array a, offset 0: the array address has the element offset */
            fetch_on |= 1u << a;
        }
    }
    pb_space(p, 20 + 16 * 8);
    pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_ATTRIB(0), 16);
    for (a = 0; a < 16; a++) pb_push(p, attrib[a]);
    for (k = 0; k < vp->info.ninput; k++) {
        const struct sh_nv50_varying *in = &vp->info.in[k];
        const VELEM *e = elem_for(v, in->sem, in->sem_index);
        a = in->hw;
        if (a >= 16) continue;
        if (!(fetch_on & (1u << a))) {
            /* not in the vertices: D3D's defaults, diffuse white, the rest (0, 0, 0, 1) */
            float d = in->sem == IR_SEM_COLOR && in->sem_index == 0 ? 1.0f : 0.0f;
            pb_method1(p, S3D, NV50_3D_VERTEX_ARRAY_FETCH(a), 0);
            pb_begin(p, S3D, NV50_3D_VTX_ATTR_4F_X(a), 4);
            pb_push(p, fui(d));
            pb_push(p, fui(d));
            pb_push(p, fui(d));
            pb_push(p, fui(1.0f));
            continue;
        }
        pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_FETCH(a), 3);
        pb_push(p, NV50_3D_VERTEX_ARRAY_FETCH_ENABLE | stride[e->stream]);
        pb_push64(p, gpu[e->stream] + e->offset);
        pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_LIMIT_HIGH(a), 2);
        pb_push64(p, gpu[e->stream] + (bytes[e->stream] ? bytes[e->stream] : 1) - 1);
    }
    for (a = 0; a < 16; a++)
        if (!(fetch_on & (1u << a))) {
            BOOL input = FALSE;
            for (k = 0; k < vp->info.ninput; k++) if (vp->info.in[k].hw == a) input = TRUE;
            if (!input) pb_method1(p, S3D, NV50_3D_VERTEX_ARRAY_FETCH(a), 0);
        }
}

/* ------------------------------------------------------------ constants */

/*
 * The four constant buffers (g3d.h G3D_CB_*) are defined and bound once,
 * by g3d_init; a program's constants go in with CB_ADDR / CB_DATA alone,
 * Mesa's way for user uniforms (nv50_constbufs_validate). Until
 * 2026-11-08 every upload re-emitted CB_DEF_SET and SET_PROGRAM_CB first,
 * and the draw still running read the next draw's constants: 3DMark2001's
 * Advanced Pixel Shader water (87 instructions, c0 read last) came out
 * multiplied by another draw's c0 in warp-sized blocks (docs/history/hardware-2026-12-13.md).
 *
 * Reads beyond a program's own constants: the backend's contract says
 * they return 0 (shader/backend/nv50/design.md section 1: the bound size's
 * padding is zeroed, beyond the bound size the hardware returns 0). The vertex
 * user buffer is bound at its full 4 KB, so an upload zeroes what the previous
 * upload wrote past this program's constants (cb_words tracks it); the
 * other three are always written whole.
 *
 * Since 2026-11-09 an upload goes out as a difference against a copy of
 * what the buffer holds (g3d_cb_update): only the words that changed,
 * the same buffer contents after it as a whole upload gives (before, every
 * upload was whole). Whole uploads, which remain for a copy not yet
 * trusted, keep the copy too; it is trusted from the first upload after
 * d3ddraw_cb_reset on, which writes the whole buffer (cb_words says so).
 */
#define CB_SHADOW_WORDS (G3D_CB_VS_USER_SIZE / 4)    /* the largest bound size; uploads reach 256 vec4 at most */
static DWORD cb_words[4];               /* words the last upload wrote to each buffer (data, not fill) */
static u32 cb_shadow[4][CB_SHADOW_WORDS];   /* each buffer's first words as the stream leaves them */
static BOOL cb_known[4];                /* cb_shadow[buf] is the whole bound buffer */
static const DWORD cb_size[4] = { G3D_CB_VS_USER_SIZE / 4, G3D_CB_FS_USER_SIZE / 4, G3D_CB_AUX_SIZE / 4,
                                  G3D_CB_AUX_SIZE / 4 };
SASSERT(G3D_CB_VS_USER == 0 && G3D_CB_FS_USER == 1 && G3D_CB_FS_AUX == 2 && G3D_CB_VS_AUX == 3, cb_order);

/* d3dhw_clear wrote VIEWPORT_HORIZ with its context's viewport: the next
 * draw emits its own again */
void d3ddraw_vp_cleared(void)
{
    st.vp_cleared = TRUE;
}

void d3ddraw_cb_reset(void)
{
    st.pt_known = FALSE;                /* g3d_init put the point state back to its defaults */
    st.d2_init = FALSE;                 /* and the viewport transform off */
    cb_words[G3D_CB_VS_USER] = G3D_CB_VS_USER_SIZE / 4;   /* new memory: zero all of it once */
    cb_words[G3D_CB_FS_USER] = G3D_CB_FS_USER_SIZE / 4;
    cb_words[G3D_CB_FS_AUX] = cb_words[G3D_CB_VS_AUX] = G3D_CB_AUX_SIZE / 4;
    ZeroMemory(cb_known, sizeof cb_known);
}

static void cb_data(DWORD buf, const u32 *data, DWORD words, DWORD size)
{
    DWORD fill = size / 4, total, i;
    if (cb_words[buf] > fill) fill = cb_words[buf];
    total = fill > words ? fill : words;
    if (cb_known[buf] && total <= CB_SHADOW_WORDS) {
        DWORD sent = g3d_cb_update(chan_pb(), buf, cb_shadow[buf], data, words, fill);
        PROF_BYTES(PB_CONST, 4 * sent);
    } else {
        PROF_BYTES(PB_CONST, 4 * total);
        g3d_cb_data(chan_pb(), buf, 0, data, words, fill);
        for (i = 0; i < total && i < CB_SHADOW_WORDS; i++) cb_shadow[buf][i] = i < words ? data[i] : 0;
        if (total >= cb_size[buf]) cb_known[buf] = TRUE;
    }
    cb_words[buf] = words;
}

static void upload_cb(DWORD buf, const PROG *pr, const float (*c)[4], DWORD napp)
{
    static float cb[256][4];
    struct sh_program sp;
    DWORD n = pr->info.user_cb_vec4 ? pr->info.user_cb_vec4 : 1, size;
    if (n > 256) n = 256;               /* D2: no indexed vertex blending yet */
    as_program(pr, &sp);
    sh_nv50_build_user_cb(&sp, c, napp, cb, n);
    size = (n * 16 + 255) & ~255ul;
    cb_data(buf, (const u32 *)cb, n * 4, size);
}

static void d3dcolor(DWORD c, float out[4])
{
    out[0] = (float)((c >> 16) & 0xFF) / 255.0f;
    out[1] = (float)((c >> 8) & 0xFF) / 255.0f;
    out[2] = (float)(c & 0xFF) / 255.0f;
    out[3] = (float)(c >> 24) / 255.0f;
}

/* the aux c-space (SH_NV50_CB_AUX) of a program: buffer buf (G3D_CB_FS_AUX
 * for the pixel stage, G3D_CB_VS_AUX for the vertex stage) with the
 * IR_FILE_BUMPENV layout (ir.h): IR_MAX_AUX vec4 */
SASSERT(IR_MAX_AUX * 16 <= G3D_CB_AUX_SIZE, aux_cb_fits);
static void upload_aux(DWORD buf, const PROG *pr, const float (*aux)[4])
{
    static float cb[IR_MAX_AUX][4];
    struct sh_program sp;
    as_program(pr, &sp);
    sh_nv50_build_aux_cb(&sp, aux, cb, IR_MAX_AUX);
    cb_data(buf, (const u32 *)cb, IR_MAX_AUX * 4, G3D_CB_AUX_SIZE);
}

/*
 * The fog stage's constants, the same for the fixed-function pixel
 * program (ffconst.h FFPS_C_FOGCOLOR / FOG / FOGSEL) and the epilogue
 * behind an application pixel shader (ir.h IR_AUX_FOGCOLOR / FOG /
 * FOGSEL): colour; (end, 1 / (end - start), density); and the depth
 * select for table fog from the fragment position (window z, 1 / w): d =
 * |(z * A + B) / (1 / w)|. D3D picks z or w by the projection matrix,
 * also with a vertex shader bound (Wine stateblock.c ortho_fog, the DX8
 * docs ask for a W-friendly projection matrix for W fog with shaders):
 * affine -> z_clip = z_ndc * w through the viewport's depth range, else w.
 */
static void fog_constants(const D3DCTX *c, float color[4], float param[4], float sel[4])
{
    const D3DMATRIX *p = &c->proj;
    float fs = rsf(c, D3DRS_FOGSTART), fe = rsf(c, D3DRS_FOGEND), zr = c->zmax - c->zmin;
    d3dcolor(c->rs[D3DRS_FOGCOLOR], color);
    /* LINEAR with start == end is a step at end: unfogged in front of it,
     * fogged from it on (Wine ddraw7 test_fog_special, table fog on
     * Windows; vertex fog fogs everything there, FFVS_C_FOG) */
    param[0] = fe;
    param[1] = fe != fs ? 1.0f / (fe - fs) : 1e30f;
    param[2] = rsf(c, D3DRS_FOGDENSITY);
    param[3] = 0.0f;
    if (zr == 0.0f) zr = 1.0f;
    if (p->_14 == 0.0f && p->_24 == 0.0f && p->_34 == 0.0f && p->_44 == 1.0f) {
        sel[0] = 1.0f / zr;
        sel[1] = -c->zmin / zr;
    } else {
        sel[0] = 0.0f;
        sel[1] = 1.0f;
    }
    sel[2] = sel[3] = 0.0f;
}

/*
 * TRUE when the table fog the application asks for stays below 1/8 at
 * every z from 0 to 1. No application asks for a fog nobody sees: its
 * start, end and density are in eye units and mean w. Thief II (DX6, no
 * projection) sets EXP with a density of 0.01, which is 1 % fog at z = 1.
 * EXP and EXP2 are 1/8 at density * z = 0.1335 and 0.3654.
 */
static BOOL z_fog_unseen(const D3DCTX *c)
{
    float fs = rsf(c, D3DRS_FOGSTART), fe = rsf(c, D3DRS_FOGEND), d = rsf(c, D3DRS_FOGDENSITY);
    switch (c->rs[D3DRS_FOGTABLEMODE]) {
    case D3DFOG_EXP: return d < 0.1335f;
    case D3DFOG_EXP2: return d < 0.3654f;
    case D3DFOG_LINEAR:
        if (fe == fs) return fe > 1.0f;                     /* a step at end (fog_constants) */
        return -fs / (fe - fs) < 0.125f && (1.0f - fs) / (fe - fs) < 0.125f;
    }
    return FALSE;
}

/*
 * The table-fog depth of XYZRHW vertices: z for an affine projection,
 * else w = 1 / rhw (SDK "Eye-Relative vs. Z-based Depth"; Wine d3d9
 * test_fog, ddraw7 test_table_fog_zw). A T&L context gets the projection
 * by SETTRANSFORM, one whose vertices the runtime transforms only its w
 * range by WINFO (d3dtest TF, 2026-11-13); tnl_constants decides again
 * for untransformed vertices. A DX3 context (interface 0, execute
 * buffers) always takes w: its games set no projection for their
 * pre-transformed vertices and give FOGTABLESTART/END in eye units, for
 * the hardware of their time that fogged by w (hal32/design.md 24 "Table
 * fog of execute buffers", d3dtest L1). A later context without a
 * projection takes w too when its fog cannot show by z (z_fog_unseen).
 */
static BOOL rhw_fog_w(const D3DCTX *c)
{
    const D3DMATRIX *p = &c->proj;
    if (c->dxif == 0) return TRUE;
    if (!(p->_14 == 0.0f && p->_24 == 0.0f && p->_34 == 0.0f && p->_44 == 1.0f && c->wnear == c->wfar)) return TRUE;
    return z_fog_unseen(c);
}

/* the largest point size: D3DRS_POINTSIZE_MAX, at most the hardware's
 * (caps MaxPointSize) */
static float point_max(const D3DCTX *c)
{
    float m = rsf(c, D3DRS_POINTSIZE_MAX);
    return m < D3D_MAX_POINT_SIZE ? m : D3D_MAX_POINT_SIZE;
}

static void vs_constants(D3DCTX *c, const PROG *vp, const SURFREC *rt)
{
    static float k[256][4];
    DWORD nvec = vp->info.user_cb_vec4 ? vp->info.user_cb_vec4 : 1;    /* what upload_cb sends of k */
    if (nvec > 256) nvec = 256;
    if (vp->user) {                     /* an application's shader: its constants as set */
        upload_cb(G3D_CB_VS_USER, vp, (const float (*)[4])c->vs_const, 256);
        if (vp->info.aux_count) {       /* the clip-plane epilogue: planes as the application set them (clip space) */
            static float aux[IR_MAX_AUX][4];
            DWORD i;
            ZeroMemory(aux, sizeof aux);
            for (i = 0; i < 8; i++) CopyMemory(aux[IR_AUX_CLIPPLANE + i], c->clipplane[i], 16);
            aux[IR_AUX_PSIZE][0] = rsf(c, D3DRS_POINTSIZE_MIN);    /* the oPts clamp (user_prog) */
            aux[IR_AUX_PSIZE][1] = point_max(c);
            upload_aux(G3D_CB_VS_AUX, vp, (const float (*)[4])aux);
        }
        return;
    }
    float w = (float)(c->vw ? c->vw : rt->width), h = (float)(c->vh ? c->vh : rt->height);
    float x = (float)c->vx, y = (float)c->vy, fs = rsf(c, D3DRS_FOGSTART), fe = rsf(c, D3DRS_FOGEND);
    /* upload_cb reads k[0, nvec) only (sh_nv50_build_user_cb) */
    ZeroMemory(k, nvec * sizeof k[0]);
    /* XYZRHW: screen -> clip (ffconst.h); D3D's pixel centres (pixel i
     * at x = i, at window x = i + 0.5) are the viewport's half pixel */
    k[FFVS_C_SCREEN_SCALE][0] = 2.0f / w;
    k[FFVS_C_SCREEN_SCALE][1] = -2.0f / h;
    k[FFVS_C_SCREEN_SCALE][2] = 1.0f;
    k[FFVS_C_SCREEN_OFFSET][0] = -1.0f - 2.0f * x / w;
    k[FFVS_C_SCREEN_OFFSET][1] = 1.0f + 2.0f * y / h;
    d3dcolor(c->rs[D3DRS_AMBIENT], k[FFVS_C_AMBIENT]);
    if (fe != fs) {
        k[FFVS_C_FOG][0] = fe;
        k[FFVS_C_FOG][1] = 1.0f / (fe - fs);
    }
    k[FFVS_C_FOG][2] = rsf(c, D3DRS_FOGDENSITY);
    if (rhw_fog_w(c)) k[FFVS_C_FOGSEL][1] = 1.0f;
    else k[FFVS_C_FOGSEL][0] = 1.0f;
    k[FFVS_C_POINT][0] = rsf(c, D3DRS_POINTSIZE);
    k[FFVS_C_POINT][1] = rsf(c, D3DRS_POINTSIZE_MIN);
    k[FFVS_C_POINT][2] = point_max(c);
    k[FFVS_C_POINTSCALE][0] = rsf(c, D3DRS_POINTSCALE_A);
    k[FFVS_C_POINTSCALE][1] = rsf(c, D3DRS_POINTSCALE_B);
    k[FFVS_C_POINTSCALE][2] = rsf(c, D3DRS_POINTSCALE_C);
    k[FFVS_C_POINTSCALE][3] = h;
    if (!(c->ff.decl & FF_DECL_XYZRHW)) tnl_constants(c, k, c->light_order, nvec);   /* D4 */
    upload_cb(G3D_CB_VS_USER, vp, (const float (*)[4])k, 256);
}

SASSERT(FFPS_CONST_COUNT <= 16, ff_ps_constants_fit);
static void ps_constants(D3DCTX *c, const PROG *fp)
{
    static float k[16][4];
    float color[4], param[4], sel[4];
    fog_constants(c, color, param, sel);
    if (fp->user) {                     /* c0..c7 as set; the program's defs and ps 1.x clamp in upload_cb */
        upload_cb(G3D_CB_FS_USER, fp, (const float (*)[4])c->ps_const, 8);
    } else {
        ZeroMemory(k, sizeof k);
        d3dcolor(c->rs[D3DRS_TEXTUREFACTOR], k[FFPS_C_TFACTOR]);
        CopyMemory(k[FFPS_C_FOGCOLOR], color, 16);
        CopyMemory(k[FFPS_C_FOG], param, 16);
        CopyMemory(k[FFPS_C_FOGSEL], sel, 16);
        CopyMemory(k[FFPS_C_CKEY_LO], c->ckey[0], 16);     /* read only by a keyed program (prepare) */
        CopyMemory(k[FFPS_C_CKEY_HI], c->ckey[1], 16);
        upload_cb(G3D_CB_FS_USER, fp, (const float (*)[4])k, 16);
    }
    if (fp->info.aux_count) {           /* aux c-space, buffer 2: bump-env matrices and luminance scale/offset
                                         * (both program kinds), the fog stage behind an application pixel shader */
        static float aux[IR_MAX_AUX][4];
        DWORD s;
        ZeroMemory(aux, sizeof aux);
        for (s = 0; s < 8; s++) {
            const DWORD *t = c->ts[s];
            aux[2 * s][0] = dwf(t[D3DTSS_BUMPENVMAT00]);
            aux[2 * s][1] = dwf(t[D3DTSS_BUMPENVMAT01]);
            aux[2 * s][2] = dwf(t[D3DTSS_BUMPENVMAT10]);
            aux[2 * s][3] = dwf(t[D3DTSS_BUMPENVMAT11]);
            aux[2 * s + 1][0] = dwf(t[D3DTSS_BUMPENVLSCALE]);
            aux[2 * s + 1][1] = dwf(t[D3DTSS_BUMPENVLOFFSET]);
        }
        CopyMemory(aux[IR_AUX_FOGCOLOR], color, 16);
        CopyMemory(aux[IR_AUX_FOG], param, 16);
        CopyMemory(aux[IR_AUX_FOGSEL], sel, 16);
        upload_aux(G3D_CB_FS_AUX, fp, (const float (*)[4])aux);
    }
}

/* --------------------------------------------- render states, viewport */

static DWORD gl_cmp(DWORD d3dcmp)       /* D3DCMP_NEVER..ALWAYS = GL's order */
{
    return d3dcmp >= 1 && d3dcmp <= 8 ? 0x200 + d3dcmp - 1 : 0x207;
}

static DWORD gl_blend_gl(DWORD b, BOOL alpha);

/* G80_BLEND_FACTOR (rnndb nv_3ddefs.xml; Mesa nv50_blend_fac): GL's
 * factor numbers with 0x4000 */
static DWORD gl_blend(DWORD b, BOOL alpha)
{
    return 0x4000u | gl_blend_gl(b, alpha);
}

static DWORD gl_blend_gl(DWORD b, BOOL alpha)
{
    switch (b) {
    case D3DBLEND_ZERO: return 0x0000;
    case D3DBLEND_ONE: return 0x0001;
    case D3DBLEND_SRCCOLOR: return alpha ? 0x0302 : 0x0300;
    case D3DBLEND_INVSRCCOLOR: return alpha ? 0x0303 : 0x0301;
    case D3DBLEND_SRCALPHA: return 0x0302;
    case D3DBLEND_INVSRCALPHA: return 0x0303;
    case D3DBLEND_DESTALPHA: return 0x0304;
    case D3DBLEND_INVDESTALPHA: return 0x0305;
    case D3DBLEND_DESTCOLOR: return alpha ? 0x0304 : 0x0306;
    case D3DBLEND_INVDESTCOLOR: return alpha ? 0x0305 : 0x0307;
    case D3DBLEND_SRCALPHASAT: return 0x0308;
    }
    return 0x0001;
}

static DWORD gl_blendop(DWORD op)
{
    switch (op) {
    case D3DBLENDOP_SUBTRACT: return 0x800a;
    case D3DBLENDOP_REVSUBTRACT: return 0x800b;
    case D3DBLENDOP_MIN: return 0x8007;
    case D3DBLENDOP_MAX: return 0x8008;
    }
    return 0x8006;
}

/* D3DSTENCILOP_* to GL's numbers (nvgl_stencil_op) */
static DWORD gl_stencil_op(DWORD op)
{
    switch (op) {
    case D3DSTENCILOP_ZERO: return 0x0000;
    case D3DSTENCILOP_REPLACE: return 0x1e01;
    case D3DSTENCILOP_INCRSAT: return 0x1e02;
    case D3DSTENCILOP_DECRSAT: return 0x1e03;
    case D3DSTENCILOP_INVERT: return 0x150a;
    case D3DSTENCILOP_INCR: return 0x8507;
    case D3DSTENCILOP_DECR: return 0x8508;
    }
    return 0x1e00;                      /* KEEP */
}

/* Transparency antialiasing (docs/history/plans/transparency-aa-plan.md, core/msaa.h
 * nv50_taa): the alpha test and MULTISAMPLE_CTRL from one decision, so
 * that every write of the one is a write of the other (TR7). src and dst
 * are the blend factors with DX6's BOTH forms resolved; ms_on is
 * MULTISAMPLE_ENABLE as emit_rs sends it. Each context logs its first
 * decision and each new combination of function, reference, blending
 * and samples (TD10), at most 16 lines; with the switch off one line. */
static BOOL reads_src_alpha(DWORD b)
{
    return b == D3DBLEND_SRCALPHA || b == D3DBLEND_INVSRCALPHA || b == D3DBLEND_SRCALPHASAT;
}

/* DX6 BOTHSRCALPHA / BOTHINVSRCALPHA: source and destination together */
static void blend_factors(const D3DCTX *c, DWORD *src, DWORD *dst)
{
    *src = c->rs[D3DRS_SRCBLEND];
    *dst = c->rs[D3DRS_DESTBLEND];
    if (*src == D3DBLEND_BOTHSRCALPHA) { *src = D3DBLEND_SRCALPHA; *dst = D3DBLEND_INVSRCALPHA; }
    else if (*src == D3DBLEND_BOTHINVSRCALPHA) { *src = D3DBLEND_INVSRCALPHA; *dst = D3DBLEND_SRCALPHA; }
}

/* MULTISAMPLE_ENABLE as emit_rs sends it (T10): a multisampled target
 * unless the application turned it off (DX8 D3DRS_MULTISAMPLEANTIALIAS) */
static DWORD ms_enable(const D3DCTX *c)
{
    return d3dhw_bound_ms() > 1 && c->rs[D3DRS_MULTISAMPLEANTIALIAS] != 0;
}

/* the decision's input for the context's state now */
static void taa_in(const D3DCTX *c, DWORD src, DWORD dst, DWORD ms_on, struct nv50_taa_in *t)
{
    DWORD blend = c->rs[D3DRS_ALPHABLENDENABLE] != 0;
    t->on = c->taa_on;
    t->variant = d3d_taa_variant;
    t->samples = d3dhw_bound_ms();
    t->ms_enable = ms_on;
    t->alpha_test = c->rs[D3DRS_ALPHATESTENABLE] != 0;
    t->func = gl_cmp(c->rs[D3DRS_ALPHAFUNC]);
    t->ref16 = (c->rs[D3DRS_ALPHAREF] & 0xFF) * 257u;
    t->blend_plain = !blend || (src == D3DBLEND_ONE && dst == D3DBLEND_ZERO &&
                                (c->rs[D3DRS_BLENDOP] == D3DBLENDOP_ADD || c->rs[D3DRS_BLENDOP] == 0));
    t->app_ms_ops = 0;                  /* DX8 has no alpha to coverage of its own */
    t->driver_pass = 0;                 /* zpass.c sets MULTISAMPLE_CTRL 0 itself */
}

/* The sharpened alpha (core/msaa.h nv50_taa_sharp_*): the pixel programs
 * sharpen the alpha of a draw the decision takes with NV50_TAA_SHARPEN.
 * prepare() asks before it picks the programs: the fixed-function pixel
 * key's a2c fields and an application pixel shader's ps_a2c option (both
 * part of their cache keys) come from c->ff.a2c_*. */
static void taa_sharp(D3DCTX *c)
{
    struct nv50_taa_in t;
    DWORD src, dst;
    c->ff.a2c_width = c->ff.a2c_ref = 0;
    if (!c->taa_on || !c->rs[D3DRS_ALPHATESTENABLE]) return;
    blend_factors(c, &src, &dst);
    taa_in(c, src, dst, ms_enable(c), &t);
    if (!(nv50_taa(&t) & NV50_TAA_SHARPEN)) return;
    c->ff.a2c_width = nv50_taa_sharp_width(t.variant);
    c->ff.a2c_ref = nv50_taa_pass8(t.func, t.ref16);
}

static DWORD taa_decide(D3DCTX *c, DWORD src, DWORD dst, DWORD ms_on)
{
    struct nv50_taa_in t;
    DWORD r, blend = c->rs[D3DRS_ALPHABLENDENABLE] != 0, b, key, i;
    taa_in(c, src, dst, ms_on, &t);
    r = nv50_taa(&t);
    if (!t.alpha_test) return r;
    b = !blend ? 0 : t.blend_plain ? 1 : reads_src_alpha(src) || reads_src_alpha(dst) ? 3 : 2;
    key = t.on ? 1u | (t.func & 7u) << 1 | (c->rs[D3DRS_ALPHAREF] & 0xFFu) << 4 | b << 12 | t.samples << 14 | ms_on << 18
               : 0x80000000u;
    for (i = 0; i < c->taa_nseen && c->taa_seen[i] != key; i++) ;
    if (i == c->taa_nseen && c->taa_nseen < 16) {
        static const char *const bn[4] = { "blend off", "blend ONE, ZERO", "blend on", "blend on, reading the source alpha" };
        DWORD ref = c->rs[D3DRS_ALPHAREF] & 0xFF;
        c->taa_seen[c->taa_nseen++] = key;
        hal_log("taa: context %lu: alpha test %s %lu.%03lu, %s, %lux%s: %s", c->id, nv50_taa_func_name(t.func),
                ref / 255, (ref % 255 * 1000 + 127) / 255, bn[b], t.samples, ms_on ? "" : " (multisampling off)",
                nv50_taa_why(&t));
    }
    return r;
}

static void emit_rs(D3DCTX *c)
{
    struct pb *p = chan_pb();
    BOOL z = d3dhw_bound_z() != NULL;
    DWORD src, dst, cull = c->rs[D3DRS_CULLMODE], fill, cw;
    blend_factors(c, &src, &dst);
    pb_space(p, 100);
    m1(NV50_3D_DEPTH_TEST_ENABLE, z && c->rs[D3DRS_ZENABLE] != 0);
    m1(NV50_3D_DEPTH_WRITE_ENABLE, z && c->rs[D3DRS_ZENABLE] != 0 && c->rs[D3DRS_ZWRITEENABLE] != 0);
    m1(NV50_3D_DEPTH_TEST_FUNC, gl_cmp(c->rs[D3DRS_ZFUNC]));
    /* stencil (nv50_zsa_state_create), with a buffer that has it */
    if (z && d3dhw_bound_z()->zfmt == NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT && c->rs[D3DRS_STENCILENABLE]) {
        pb_begin(p, S3D, NV50_3D_STENCIL_ENABLE, 8);
        pb_push(p, 1);
        pb_push(p, gl_stencil_op(c->rs[D3DRS_STENCILFAIL]));
        pb_push(p, gl_stencil_op(c->rs[D3DRS_STENCILZFAIL]));
        pb_push(p, gl_stencil_op(c->rs[D3DRS_STENCILPASS]));
        pb_push(p, gl_cmp(c->rs[D3DRS_STENCILFUNC]));
        pb_push(p, c->rs[D3DRS_STENCILREF] & 0xFF);
        pb_push(p, c->rs[D3DRS_STENCILWRITEMASK] & 0xFF);
        pb_push(p, c->rs[D3DRS_STENCILMASK] & 0xFF);
    } else {
        m1(NV50_3D_STENCIL_ENABLE, 0);
    }
    m1(NV50_3D_STENCIL_TWO_SIDE_ENABLE, 0);
    /* D3D's triangles are clockwise on screen (y down) when they face the
     * viewer; window y here is D3D's y (SCREEN_Y_CONTROL 0) */
    cw = NV50_3D_FRONT_FACE_CW;
    pb_begin(p, S3D, NV50_3D_CULL_FACE_ENABLE, 3);
    pb_push(p, cull == D3DCULL_CW || cull == D3DCULL_CCW);
    pb_push(p, cw);
    pb_push(p, cull == D3DCULL_CW ? NV50_3D_CULL_FACE_FRONT : NV50_3D_CULL_FACE_BACK);
    m1(NV50_3D_SHADE_MODEL, c->rs[D3DRS_SHADEMODE] == D3DSHADE_FLAT ? NV50_3D_SHADE_MODEL_FLAT : NV50_3D_SHADE_MODEL_SMOOTH);
    fill = c->rs[D3DRS_FILLMODE] == D3DFILL_POINT ? NV50_3D_POLYGON_MODE_FRONT_POINT
         : c->rs[D3DRS_FILLMODE] == D3DFILL_WIREFRAME ? NV50_3D_POLYGON_MODE_FRONT_LINE : NV50_3D_POLYGON_MODE_FRONT_FILL;
    pb_begin(p, S3D, NV50_3D_POLYGON_MODE_FRONT, 2);
    pb_push(p, fill);
    pb_push(p, fill);
    m1(NV50_3D_BLEND_ENABLE(0), c->rs[D3DRS_ALPHABLENDENABLE] != 0);
    pb_begin(p, S3D, NV50_3D_BLEND_EQUATION_RGB, 5);
    pb_push(p, gl_blendop(c->rs[D3DRS_BLENDOP]));
    pb_push(p, gl_blend(dblend_src(c->ff.rt_dblend, src), FALSE));  /* ONE where the program multiplies (dblend.h) */
    pb_push(p, gl_blend(dst, FALSE));
    pb_push(p, gl_blendop(c->rs[D3DRS_BLENDOP]));
    pb_push(p, gl_blend(src, TRUE));
    m1(NV50_3D_BLEND_FUNC_DST_ALPHA, gl_blend(dst, TRUE));
    /* T10: coverage per sample on a multisampled target unless the
     * application turned it off (DX8 D3DRS_MULTISAMPLEANTIALIAS, default
     * TRUE); on a single-sampled one the method stays 0 as g3d_init left
     * it. The alpha test and alpha to coverage from taa_decide */
    {
        DWORD ms_on = ms_enable(c), r = taa_decide(c, src, dst, ms_on);
        m1(NV50_3D_ALPHA_TEST_ENABLE, (r & NV50_TAA_TEST) != 0);
        m1(NV50_3D_MULTISAMPLE_ENABLE, ms_on);
        g3d_ms_ctrl(p, (r & NV50_TAA_A2C) != 0, 0);
    }
    /* D3DRS_MULTISAMPLEMASK: bit n writes sample n, on a target the
     * application made multisampled (MultiSampleType); "no effect when
     * rendering to a single sample buffer", which is what a forced level's
     * chain is to the application, so every sample there. Mesa's
     * nv50_validate_sample_mask writes the 16-bit mask to all four
     * MSAA_MASK words; Clear writes every sample (hw.c d3dhw_clear).
     * Measured with d3d8test's `fsaa ... MULTISAMPLEMASK` lines. */
    {
        g3d_sample_mask(p, d3dhw_bound_ms_app() ? c->rs[D3DRS_MULTISAMPLEMASK] & 0xFFFF : 0xFFFF);
    }
    /* D3DRS_ZBIAS (DX5-DX8, 0..16; larger is nearer) as a polygon
     * offset toward the viewer: n steps of the application's Z format,
     * and a slope factor of -n on DX7 and DX8 contexts only (d3d/zbias.h
     * has the values and the reasons, hal32/tests/test_zbias.c pins
     * them). */
    {
        SURFREC *zb = d3dhw_bound_z();
        float factor = 0.0f, units = 0.0f;
        BOOL on = zb && zbias_offset(c->rs[D3DRS_ZBIAS], zb->bpp, c->dxif, &factor, &units);
        if (on && zb->zg) {             /* a scaled 24-bit buffer: n g of its integers, the factor as above */
            float f24;
            zbias_offset24(c->rs[D3DRS_ZBIAS], zb->zg, 1, &f24, &units);
        }
        pb_begin(p, S3D, NV50_3D_POLYGON_OFFSET_POINT_ENABLE, 3);
        pb_push(p, on);
        pb_push(p, on);
        pb_push(p, on);
        if (on) {
            m1(NV50_3D_POLYGON_OFFSET_FACTOR, fui(factor));
            m1(NV50_3D_POLYGON_OFFSET_UNITS, fui(units));
            m1(NV50_3D_POLYGON_OFFSET_CLAMP, fui(0.0f));
        }
    }
    m1(NV50_3D_ALPHA_TEST_REF, fui((float)(c->rs[D3DRS_ALPHAREF] & 0xFF) / 255.0f));
    m1(NV50_3D_ALPHA_TEST_FUNC, gl_cmp(c->rs[D3DRS_ALPHAFUNC]));
    {
        DWORD cw_ = c->rs[D3DRS_COLORWRITEENABLE];
        m1(NV50_3D_COLOR_MASK(0), ((cw_ & 1) ? 0x0001u : 0) | ((cw_ & 2) ? 0x0010u : 0) | ((cw_ & 4) ? 0x0100u : 0) |
                                      ((cw_ & 8) ? 0x1000u : 0));
    }
}

/* The depth part of the viewport: XYZRHW z is the depth itself, clip-space
 * z [0, 1] maps to the viewport's MinZ..MaxZ (ZRANGE). On a scaled 24-bit
 * Z buffer (hal32/design.md 14, "The 24-bit buffer") all of it is scaled
 * by 65535 g / (2^24 - 1) (zconv24.h z24_viewport), and the draw's lean
 * (prepare, zbias.h zbias_lean24) moves the translate and widens the
 * depth range by as much, which otherwise discards what the lean moves
 * past its end (VIEW_VOLUME_CLIP_CTRL G3D_CLIP_SCISSOR). */
static void zrange(D3DCTX *c, BOOL rhw, float *zs, float *zt, float *zn, float *zf)
{
    const SURFREC *zb = d3dhw_bound_z();
    float zmin = rhw ? 0.0f : c->zmin, zmax = rhw ? 1.0f : c->zmax;
    st.vp_lean = 0.0;
    if (zb && zb->zg) {
        z24_viewport(zmin, zmax, zb->zg, Z24_NEAREST, c->zlean, zs, zt, zn, zf);
        if (c->zlean < 0.0) *zn = (float)((double)*zn + c->zlean);
        if (c->zlean > 0.0) *zf = (float)((double)*zf + c->zlean);
        st.vp_lean = c->zlean;
        return;
    }
    *zs = zmax - zmin;
    *zt = zmin;
    *zn = zmin;
    *zf = zmax;
}

/* a lean that changed alone: the translate and the depth range */
static void emit_zlean(D3DCTX *c)
{
    struct pb *p = chan_pb();
    float zs, zt, zn, zf;
    zrange(c, st.vp_rhw, &zs, &zt, &zn, &zf);
    pb_space(p, 6);
    m1(NV50_3D_VIEWPORT_TRANSLATE_Z(0), fui(zt));
    pb_begin(p, S3D, NV50_3D_DEPTH_RANGE_NEAR(0), 2);
    pb_push(p, fui(zn));
    pb_push(p, fui(zf));
}

static void emit_viewport(D3DCTX *c, const SURFREC *rt)
{
    struct pb *p = chan_pb();
    DWORD x = c->vx, y = c->vy, w = c->vw ? c->vw : rt->width, h = c->vh ? c->vh : rt->height;
    BOOL rhw = (c->ff.decl & FF_DECL_XYZRHW) != 0;
    float zs, zt, zn, zf, nudge;
    zrange(c, rhw, &zs, &zt, &zn, &zf);
    if (x + w > rt->width) w = rt->width > x ? rt->width - x : 0;
    if (y + h > rt->height) h = rt->height > y ? rt->height - y : 0;
    pb_space(p, 30);
    if (!st.d2_init) {                  /* the viewport transform on (screen.c:596-607) */
        m1(NV50_3D_VIEWPORT_TRANSFORM_EN, 1);
        st.d2_init = TRUE;
    }
    /* x and y bounded by the scissor below, not cut at the viewport's
     * edges, which lie on the first row's and column's pixel centres
     * (g3d.h, hal32/design.md 15 "The screen's edges"). XYZRHW depths
     * are clamped to [0, 1], not clipped (hal32/design.md 14, "Depths
     * outside [0, 1] and the far plane") */
    m1(NV50_3D_VIEW_VOLUME_CLIP_CTRL, rhw ? G3D_CLIP_SCISSOR_ZCLAMP : G3D_CLIP_SCISSOR);
    /* window = ndc * scale + translate: D3D's screen coordinates plus half
     * a pixel (D3D's pixel centres are integers, the hardware's at .5).
     * Pre-DX7 contexts get D3D_LEGACY_NUDGE less: a texel's edge on a
     * pixel centre then samples the texel right of and below it
     * (hal32/design.md 16 "The nudge of pre-DX7 contexts") */
    nudge = c->dxif < 3 ? D3D_LEGACY_NUDGE : 0.0f;
    pb_begin(p, S3D, NV50_3D_VIEWPORT_SCALE_X(0), 3);
    pb_push(p, fui((float)w * 0.5f));
    pb_push(p, fui(-(float)h * 0.5f));
    pb_push(p, fui(zs));
    pb_begin(p, S3D, NV50_3D_VIEWPORT_TRANSLATE_X(0), 3);
    pb_push(p, fui((float)x + (float)w * 0.5f + 0.5f - nudge));
    pb_push(p, fui((float)y + (float)h * 0.5f + 0.5f - nudge));
    pb_push(p, fui(zt));
    pb_begin(p, S3D, NV50_3D_DEPTH_RANGE_NEAR(0), 2);
    pb_push(p, fui(zn));
    pb_push(p, fui(zf));
    st.vp_rhw = rhw;
    pb_begin(p, S3D, NV50_3D_VIEWPORT_HORIZ(0), 2);   /* also what clears cover */
    pb_push(p, x | w << 16);
    pb_push(p, y | h << 16);
    pb_begin(p, S3D, NV50_3D_SCISSOR_HORIZ(0), 2);    /* D3D clips to the viewport */
    pb_push(p, x | (x + w) << 16);
    pb_push(p, y | (y + h) << 16);
}

/* ----------------------------------------------------------- the draw */

/* The vertices being drawn: this DrawPrimitives2 call's (DX7 tokens,
 * stream 0 with its FVF), or a DX8 draw's streams while d3d_draw8 runs */
typedef struct {
    const BYTE *base[D3D_MAX_STREAMS];  /* the first vertex of each stream the layout reads */
    DWORD stride[D3D_MAX_STREAMS];
    DWORD bytes[D3D_MAX_STREAMS];       /* copied of each: (count - 1) * stride + the layout's vsize */
    DWORD avail[D3D_MAX_STREAMS];       /* readable at base[s]; less than bytes: the rest reads as 0 */
    u64 gpu[D3D_MAX_STREAMS];           /* their copies in the vertex ring, less skip */
    DWORD skip[D3D_MAX_STREAMS];        /* bytes before the copy's start (stream 0 of a DX7 call: first) */
    DWORD count;
    DWORD first;                        /* DX7: the lowest vertex the call's tokens use; vertices below it
                                         * are not copied, the streams' addresses lie that far before the copy */
    FVFINFO lay;
    BOOL copied;                        /* in the ring */
    DWORD gen;                          /* changes with every new set of vertices or copy (never 0) */
} CALLVTX;
static CALLVTX call;
static BOOL call_drew;
static DWORD vtx_gen;
static struct vtx_cache vcache;         /* this call's copies (vtx.h) */

void d3d_vtx_forget(void)
{
    vtx_cache_reset(&vcache);
}

static DWORD next_gen(void)
{
    if (!++vtx_gen) vtx_gen = 1;
    return vtx_gen;
}

void d3d_vertices(D3DCTX *c, const BYTE *base, DWORD stride, DWORD fvf, DWORD first, DWORD count)
{
    (void)c;
    call.base[0] = base;
    call.stride[0] = stride;
    call.avail[0] = 0xFFFFFFFFul;       /* DX7: dwVertexLength covers the call's draws (dp2.c) */
    call.count = count;
    call.first = first < count ? first : 0;
    d3d_parse_fvf(fvf, &call.lay);
    call.copied = FALSE;
    call.gen = next_gen();
    call_drew = FALSE;
    vtx_cache_reset(&vcache);           /* a new call: the application may have written anything */
}

/* the streams of `call` into the vertex ring, one allocation, each
 * stream's copy 16-byte aligned; FALSE: they do not fit. *wrote: the CPU
 * wrote into the ring (the vertex fetch must be flushed). Since
 * 2026-11-09 (before, every draw copied its own) a draw whose every stream
 * lies in a copy made earlier in this call takes those (vtx.h); copies
 * are remembered when they hold only the source's bytes (no zeros past
 * the buffer's end). */
static BOOL copy_streams(BOOL *wrote)
{
    DWORD s, total = 0, off[D3D_MAX_STREAMS], skip[D3D_MAX_STREAMS], gen;
    u64 gpu, hit[D3D_MAX_STREAMS];
    BYTE *dst;
    BOOL reuse = TRUE;                  /* every stream so far lies in an earlier copy */
    *wrote = FALSE;
    gen = d3dhw_ring_gen();
    for (s = 0; s < D3D_MAX_STREAMS; s++) {
        call.bytes[s] = 0;
        if (!(call.lay.streams & (1u << s)) || !call.base[s]) continue;
        call.bytes[s] = (call.count - 1) * call.stride[s] + call.lay.vsize[s];
        /* a DX7 call's stream 0 from its first used vertex on (dp2.c
         * vertices_used): bytes counts from the base, the copy from there */
        skip[s] = s == 0 ? call.first * call.stride[0] : 0;
        if (skip[s] >= call.bytes[s]) skip[s] = 0;
        off[s] = total;
        total += (call.bytes[s] - skip[s] + 15) & ~15ul;
        /* all streams from earlier copies, or all copied (a fresh
         * allocation may take the segment an earlier copy is in) */
        if (reuse && !(call.avail[s] >= call.bytes[s] &&
                       vtx_cache_find(&vcache, call.base[s] + skip[s], call.bytes[s] - skip[s], gen, &hit[s])))
            reuse = FALSE;
    }
    if (!total) return FALSE;
    if (reuse) {
        for (s = 0; s < D3D_MAX_STREAMS; s++)
            if (call.bytes[s]) {
                call.gpu[s] = hit[s] - skip[s];
                call.skip[s] = skip[s];
                d3dhw_ring_touch(hit[s]);   /* the batch's ring fence covers this read too */
            }
        PROF_COUNT(PK_VTXREUSE, 1);
        call.copied = TRUE;
        call.gen = next_gen();
        return TRUE;
    }
    PROF_BYTES(PB_VTX, total);
    if (!(dst = d3dhw_ring(total, &gpu))) {
        hal_log("3D: %lu bytes of vertices do not fit the ring", total);
        return FALSE;
    }
    gen = d3dhw_ring_gen();             /* after the allocation, which may have taken a segment */
    for (s = 0; s < D3D_MAX_STREAMS; s++)
        if (call.bytes[s]) {
            DWORD want = call.bytes[s] - skip[s];
            DWORD have = call.avail[s] > skip[s] ? call.avail[s] - skip[s] : 0;
            DWORD n = have < want ? have : want;
            vtx_copy(dst + off[s], call.base[s] + skip[s], n);
            if (n < want) ZeroMemory(dst + off[s] + n, want - n);
            call.gpu[s] = gpu + off[s] - skip[s];
            call.skip[s] = skip[s];
            if (n == want) vtx_cache_add(&vcache, call.base[s] + skip[s], n, gpu + off[s], gen);
        }
    *wrote = TRUE;
    call.copied = TRUE;
    call.gen = next_gen();
    return TRUE;
}

/* are the streams bind_streams would emit for vp and call the ones
 * emitted last */
static BOOL binding_kept(const PROG *vp)
{
    DWORD s;
    if (!st.vtx_gen || st.b_vp != vp || st.b_streams != call.lay.streams ||
        memcmp(&call.lay, &st.b_lay, sizeof call.lay))
        return FALSE;
    for (s = 0; s < D3D_MAX_STREAMS; s++)
        if ((call.lay.streams & (1u << s)) &&
            (st.b_gpu[s] != call.gpu[s] || st.b_stride[s] != call.stride[s] || st.b_bytes[s] != call.bytes[s]))
            return FALSE;
    return TRUE;
}

static void binding_remember(const PROG *vp)
{
    DWORD s;
    st.b_vp = vp;
    st.b_streams = call.lay.streams;
    st.b_lay = call.lay;
    for (s = 0; s < D3D_MAX_STREAMS; s++) {
        st.b_gpu[s] = call.gpu[s];
        st.b_stride[s] = call.stride[s];
        st.b_bytes[s] = call.bytes[s];
    }
}

static void vtx_flush(void);

/* everything a draw needs; FALSE: nothing to draw into, or no programs */
/* the program of the context's vertex (stage 0) or pixel (1) shader,
 * compiled for the current state; NULL: none we can draw with (logged) */
static PROG *user_prog(D3DCTX *c, DWORD stage)
{
    DWORD serial = stage ? c->ps_serial : c->vs_serial, ntok, i;
    int *idx = stage ? &c->ps_idx : &c->vs_idx;
    const DWORD *tok;
    UKEY k;
    PROG *p;
    if (!serial) return NULL;
    if (!d3dsh_live(*idx, serial)) {    /* a handle we do not have */
        if (n_unbound++ < 8) hal_log("3D: draw skipped: the %s shader set is not there (serial %lx)", stage ? "pixel" : "vertex",
                                     serial);
        return NULL;
    }
    if (*d3dsh_bad(*idx)) return NULL;
    tok = d3dsh_code(*idx, &ntok);
    ZeroMemory(&k, sizeof k);
    k.serial = serial;
    sh_parse_opts_init(&k.o);
    k.o.level = SH_LEVEL_SM1;
    if (stage) {
        /* ps 1.0-1.3 sample the texture bound to stage N: its type and
         * projection; 1.4 advertised, so every 1.x shader gets [-8, 8]
         * (shader/ir/design.md section 10) */
        for (i = 0; i < 8; i++) {
            DWORD t = d3dtex_target(c, i);
            k.o.ps1_tex_target[i] = (u8)(t ? t : IR_TEX_2D);  /* none samples like 2D: one program, not two */
            if (c->ts[i][D3DTSS_TEXTURETRANSFORMFLAGS] & D3DTTFF_PROJECTED) k.o.ps1_projected |= 1u << i;
        }
        k.o.ps1_max_value = 8.0f;
        /* PsDebug's compiler bits, ps 1.4 only (3DMark2001's Advanced
         * Pixel Shader water; d3d.h) */
        if (ntok && tok[0] == 0xFFFF0104ul) k.o.debug = d3d_ps_debug & SH_DEBUG_COMPILER_MASK;
        /* the fog stage D3D runs after a ps 1.x shader (shader.h ps_fog):
         * the key builder's mode for this state (prepare() sets
         * ff.vs_is_ff / vs_writes_* before compiling the pixel shader);
         * its constants go to the aux c-space (ps_constants) */
        k.o.ps_fog = ff_fog_mode(&c->ff);
        /* and the 16-bpp dither after it (prepare() sets ff.rt_dither
         * and ff.rt_dblend) */
        k.o.ps_dither = ff_dither_mode(&c->ff);
        k.o.ps_dblend = ff_dblend_mode(&c->ff);
        /* D3DRS_SHADEMODE FLAT: v0 and v1 as flat inputs, as the
         * fixed-function pixel key's `flat` (keys.h) */
        k.o.ps_flat = ff_flat_mode(&c->ff);
        /* transparency antialiasing's sharpened alpha last (prepare()
         * sets ff.a2c_* from the decision, taa_sharp) */
        k.o.ps_a2c = c->ff.a2c_width;
        k.o.ps_a2c_ref = c->ff.a2c_ref;
    } else {
        /* user clip planes with a vertex shader: CLIPDIST k = dp4(oPos,
         * plane k), the planes in clip space as set (vs_constants) */
        k.o.vs_clip_mask = c->rs[D3DRS_CLIPPLANEENABLE] & 0xffu;
        /* an oPts the shader writes is clamped to POINTSIZE_MIN/MAX and
         * MaxPointSize like the fixed-function size (Wine glsl_shader.c
         * clamps gl_PointSize to ffp_point.size_min/max); the bounds go to
         * the aux c-space (vs_constants) */
        k.o.vs_psize_clamp = 1;
    }
    p = get_prog(stage, 1, &k, sizeof k, tok, ntok);
    if (!p) *d3dsh_bad(*idx) = 1;       /* logged once by get_prog; its draws are skipped */
    else if (stage && n_compiled != n_ps_seen && n_pslog++ < 48) {  /* compiled just now: the state it was for */
        n_ps_seen = n_compiled;
        hal_log("3D: pixel shader serial %lu for targets %u %u %u %u, projected %lx, fog %lu, dither %lu, a2c %lu %lu; "
                "ttff %lx %lx %lx %lx, tci %lx %lx %lx %lx", serial, k.o.ps1_tex_target[0], k.o.ps1_tex_target[1],
                k.o.ps1_tex_target[2], k.o.ps1_tex_target[3], k.o.ps1_projected, k.o.ps_fog, k.o.ps_dither, k.o.ps_a2c,
                k.o.ps_a2c_ref, c->ts[0][D3DTSS_TEXTURETRANSFORMFLAGS], c->ts[1][D3DTSS_TEXTURETRANSFORMFLAGS],
                c->ts[2][D3DTSS_TEXTURETRANSFORMFLAGS], c->ts[3][D3DTSS_TEXTURETRANSFORMFLAGS], c->ts[0][D3DTSS_TEXCOORDINDEX],
                c->ts[1][D3DTSS_TEXCOORDINDEX], c->ts[2][D3DTSS_TEXCOORDINDEX], c->ts[3][D3DTSS_TEXCOORDINDEX]);
    }
    return p;
}

/* the program lookups of prepare(), timed apart */
static PROG *user_prog_t(D3DCTX *c, DWORD stage)
{
    PROG *p;
    PROF_PUSH(PC_PROG);
    p = user_prog(c, stage);
    PROF_POP(PC_PROG);
    return p;
}

static PROG *get_prog_t(DWORD stage, const void *key, DWORD keylen)
{
    PROG *p;
    PROF_PUSH(PC_PROG);
    p = get_prog(stage, 0, key, keylen, NULL, 0);
    PROF_POP(PC_PROG);
    return p;
}

/*
 * Points (Mesa nv50_state.c rasterizer, nv50_shader_state.c
 * nv50_sprite_coords_validate and fp_linkage_validate). The size: the
 * vertex program's point size output when it writes one (SEMANTIC_PTSZ,
 * sh_nv50_link: the fixed-function program for every point draw, with
 * D3DRS_POINTSIZE or the vertex's PSIZE, scaled, clamped (ffvs.c
 * gen_point); a vertex shader's oPts through the clamp epilogue), else
 * POINT_SIZE: D3DRS_POINTSIZE clamped to MIN/MAX here (a vertex shader
 * without oPts). A point that can be other than one pixel, or a sprite,
 * is drawn with POINT_SPRITE_ENABLE: GL's point sprite rasterization,
 * the square [x - s/2, x + s/2) around the point under the fill rule,
 * which is D3D's; GL's plain points round their size (an even size
 * would land a pixel off). Plain one-pixel points stay as before.
 * D3DRS_POINTSPRITEENABLE replaces every texture coordinate the pixel
 * program reads by the point coordinate (st.pcmap, from the linkage);
 * COORD_ORIGIN UPPER_LEFT puts (0, 0) at the point's smallest window
 * row, D3D's top (window y is D3D's y, SCREEN_Y_CONTROL 0; Gallium's
 * UPPER_LEFT, which Mesa's state tracker picks for GL's UPPER_LEFT on a
 * y-down window buffer). Any other primitive gets the state of before
 * (g3d_init's), so a fill-mode-point triangle is drawn as it was.
 * vp_size: the vertex program's size may differ between vertices.
 */
static void point_state(const D3DCTX *c, BOOL points, BOOL vp_size)
{
    struct pb *p = chan_pb();
    POINTST w;
    float size = 1.0f;
    DWORD i;
    ZeroMemory(&w, sizeof w);
    if (points) {
        BOOL sprite = c->rs[D3DRS_POINTSPRITEENABLE] != 0;
        float mn = rsf(c, D3DRS_POINTSIZE_MIN), mx = point_max(c);
        size = rsf(c, D3DRS_POINTSIZE);
        if (size < mn) size = mn;       /* then MAX: it wins over a larger MIN (Wine: min = max) */
        if (size > mx) size = mx;
        w.sprite = sprite || vp_size || size != 1.0f;
        if (sprite) CopyMemory(w.map, st.pcmap, sizeof w.map);
    }
    w.size = fui(size);
    w.rules = (d3d_ps_debug & D3D_PSDBG_PTRULES) ? NV50_3D_POINT_RASTER_RULES_D3D : NV50_3D_POINT_RASTER_RULES_OGL;
    if (st.pt_known && !memcmp(&w, &st.pt, sizeof w)) return;
    pb_space(p, 20);
    m1(NV50_3D_POINT_SPRITE_ENABLE, w.sprite);
    m1(NV50_3D_POINT_SPRITE_CTRL, NV50_3D_POINT_SPRITE_CTRL_COORD_ORIGIN_UPPER_LEFT);
    pb_begin(p, S3D, NV50_3D_POINT_COORD_REPLACE_MAP(0), 8);
    for (i = 0; i < 8; i++) pb_push(p, w.map[i]);
    m1(NV50_3D_POINT_SIZE, w.size);
    m1(NV50_3D_POINT_RASTER_RULES, w.rules);
    st.pt = w;
    st.pt_known = TRUE;
}

/* a pass that only modulates the colour stored: blended DESTCOLOR x
 * SRCCOLOR (Half-Life's lightmaps), ZERO x SRCCOLOR or DESTCOLOR x ZERO,
 * so its result is the stored colour times its own. If it passes
 * where it lies a little behind, it lights a surface slightly wrong and
 * paints nothing hidden over it. */
static BOOL light_pass(const D3DCTX *c)
{
    DWORD src, dst;
    if (!c->rs[D3DRS_ALPHABLENDENABLE]) return FALSE;
    blend_factors(c, &src, &dst);
    return (src == D3DBLEND_ZERO || src == D3DBLEND_DESTCOLOR) && (dst == D3DBLEND_ZERO || dst == D3DBLEND_SRCCOLOR) &&
           !(src == D3DBLEND_ZERO && dst == D3DBLEND_ZERO);
}

/* D3DRS_DITHERENABLE (shader/frontend/dither.c): the pixel programs
 * dither into a 16-bpp target, by the format the 3D engine renders (the
 * shadow's, d3d/shadow.c); 32-bpp targets ignore the state, as NVIDIA's
 * drivers of the time did (their dither applied below 8 bits a channel
 * only), so their programs stay exactly what they were */
static u32 rt_dither(const SURFREC *rt)
{
    switch (rt->sh_fmt) {
    case NV_G80_SURFACE_FORMAT_B5G6R5_UNORM: return FFPS_DITHER_565;
    case NV_G80_SURFACE_FORMAT_BGR5_A1_UNORM:
    case NV_G80_SURFACE_FORMAT_BGR5_X1_UNORM: return FFPS_DITHER_555;
    default: return FFPS_DITHER_NONE;
    }
}

/* The dither of a blended draw goes through the blend (dblend.h): the form
 * for this draw's state, asked before the programs are picked. It is the
 * one source of the program's form and of the factor emit_rs sends, so a
 * new form marks the render states, whatever state brought it */
static void dither_blend(D3DCTX *c)
{
    DWORD src, dst, form;
    blend_factors(c, &src, &dst);
    form = c->plain_dither ? FFPS_DBLEND_NONE
         : dblend_form(ff_dither_mode(&c->ff), c->rs[D3DRS_ALPHABLENDENABLE], c->rs[D3DRS_BLENDOP], src, dst);
    if (form == c->ff.rt_dblend) return;
    c->ff.rt_dblend = form;
    c->dirty |= D3DDIRTY_RS;
    if (!n_dblend_log++)
        hal_log("3D: a blended draw with DITHERENABLE into a 16-bpp target: the dither goes through the blend (factors %lu, "
                "%lu)", src, dst);
}

static BOOL prepare(D3DCTX *c, BOOL points)
{
    struct ffvs_key vk;
    struct ffps_key pk;
    u8 order[FF_MAX_LIGHTS];
    PROG *vp, *fp, *uvp, *ufp;
    DWORD epoch, tries;
    SURFREC *rt = d3dhw_bind(c);
    DWORD i;
    if (!rt) return FALSE;
    if (st.owner != c || d3dhw_fb_changed) {
        c->dirty |= D3DDIRTY_ALL;
        st.owner = c;
        st.vp = st.fp = NULL;
        st.vtx_gen = 0;
        d3dhw_fb_changed = FALSE;
    }
    if (st.vp_cleared) {                /* VIEWPORT_HORIZ may be another context's viewport */
        c->dirty |= D3DDIRTY_VIEWPORT;
        st.vp_cleared = FALSE;
    }
    if ((!call.lay.pos.present && !call.lay.vreg_mask) || !call.count) return FALSE;
    {
        /* transparency antialiasing's switch, live (TD7: the settings are
         * read at most every 250 ms); before the programs, which take
         * the sharpened alpha from its decision (taa_sharp) */
        DWORD on = (hal_settings(FALSE)->flags & NV50_FLAG_TAA) != 0;
        if (on != c->taa_on) {
            c->taa_on = on;
            c->dirty |= D3DDIRTY_RS;
        }
    }
    taa_sharp(c);
    /* a scaled 24-bit Z buffer (hal32/design.md 14, "The 24-bit buffer")
     * rounds every depth to its grid on the card. A pass that only tests
     * and only modulates what is stored (light_pass) leans a fraction of a
     * 16-bit step toward the comparison's passing side under LESSEQUAL and
     * GREATEREQUAL, on the viewport's translate (zrange), so that it passes
     * over its own surface also where two passes' depths lie either side
     * of a step's edge */
    {
        const SURFREC *zb = d3dhw_bound_z();
        c->zlean = 0.0;
        if (zb && zb->zg && c->rs[D3DRS_ZENABLE] && !c->rs[D3DRS_ZWRITEENABLE] && light_pass(c))
            c->zlean = zbias_lean24(zb->zlean, zb->zg, c->rs[D3DRS_ZFUNC]);
    }
    c->ff.rt_dither = rt_dither(rt);    /* the key's dither: with DITHERENABLE (ff_dither_mode) */
    if (c->ff.rt_dither && c->ff.dither_enable && !n_dither_log++)
        hal_log("3D: DITHERENABLE into a %lu-bpp target: the pixel programs dither (4x4 ordered, mode %lu)", rt->bpp,
                (DWORD)c->ff.rt_dither);
    dither_blend(c);
    /* phase 6: the application's shaders. A vertex shader only with its
     * own declaration's layout (a DX7 token's FVF vertices in the same
     * call use the fixed-function one) */
    tries = 0;
again:
    epoch = cache_epoch;
    draw_clock = pc.clock;
    uvp = ufp = NULL;
    if (call.lay.vreg_mask) {
        if (!(uvp = user_prog_t(c, 0))) return FALSE;
    }
    /* what the vertex stage gives the pixel stage's fog (ff_fog_mode, for
     * the FF pixel key and the epilogue option of an application's pixel
     * shader): oFog, else oD1.w, else nothing (fully fogged) */
    c->ff.vs_is_ff = !uvp;
    c->ff.vs_writes_fog = c->ff.vs_writes_specular = 0;
    if (uvp)
        for (i = 0; i < uvp->info.noutput; i++) {
            if (uvp->info.out[i].sem == IR_SEM_FOG) c->ff.vs_writes_fog = 1;
            if (uvp->info.out[i].sem == IR_SEM_COLOR && uvp->info.out[i].sem_index == 1) c->ff.vs_writes_specular = 1;
        }
    if (c->ps_serial && !(ufp = user_prog_t(c, 1))) return FALSE;
    if (epoch != cache_epoch) {         /* the pixel shader's compile dropped the vertex shader's program */
        if (tries++) return FALSE;
        goto again;
    }
    c->ff.decl = call.lay.decl;
    for (i = 0; i < FF_MAX_STAGES; i++) {
        c->ff.decl_tc_dims[i] = call.lay.tc_dims[i];
        c->ff.tex_target[i] = 0;
    }
    /* textures of the stages up to the first disabled one */
    PROF_PUSH(PC_TEX);
    for (i = 0; i < FF_MAX_STAGES && c->ff.tss[i].colorop != D3DTOP_DISABLE; i++)
        c->ff.tex_target[i] = (u8)d3dtex_target(c, i);
    /* colour keying (COLORKEYENABLE, DX5-7): stage 0's texture's source
     * key, read at every keyed draw (SetColorKey may change it); the
     * pixel key's ckey and its range in c[FFPS_C_CKEY_LO/HI]. Off, or an
     * unkeyed texture: the programs are what they were. */
    c->ff.tex_ckey = 0;
    if (c->ff.colorkey_enable && c->ff.tex_target[0]) {
        float k[2][4];
        if (d3dtex_ckey(c, 0, k[0], k[1])) {
            c->ff.tex_ckey = 1;
            if (memcmp(k, c->ckey, sizeof k)) {
                CopyMemory(c->ckey, k, sizeof k);
                c->dirty |= D3DDIRTY_PSCONST;
            }
            if (!n_ckey_log++)
                hal_log("3D: COLORKEYENABLE with a keyed texture: the pixel programs discard key texels (stage 0, "
                        "range %d..%d/1000 red)", (int)(k[0][0] * 1000.0f), (int)(k[1][0] * 1000.0f));
        }
    }
    PROF_POP(PC_TEX);
    if (c->ff.decl & FF_DECL_XYZRHW) c->ff.nlights = 0;
    else tnl_lights(c);                 /* D4 */
    if (((c->ff.decl & FF_DECL_XYZRHW) != 0) != st.vp_rhw) c->dirty |= D3DDIRTY_VIEWPORT | D3DDIRTY_VSCONST;
    c->ff.draw_points = points;
    c->ff.ps_is_ff = !ufp;
    ff_build_keys(&c->ff, &vk, &pk, order);
    CopyMemory(c->light_order, order, sizeof order);
    if (ff_fog_mode(&c->ff) != FFPS_FOG_NONE && !c->fog_draws++)
        hal_log("3D: ctx %lu (interface %lu): first draw with fog: FOGTABLEMODE %lu, FOGVERTEXMODE %lu, %s vertices, "
                "the pixel stage's fog %lu, colour %06lx, start %ld end %ld density %ld (/1000)", c->id, c->dxif,
                c->rs[D3DRS_FOGTABLEMODE], c->rs[D3DRS_FOGVERTEXMODE],
                !(c->ff.decl & FF_DECL_XYZRHW) ? "untransformed" : ff_fog_mode(&c->ff) < FFPS_FOG_LINEAR ? "XYZRHW"
                : rhw_fog_w(c) ? "XYZRHW (table fog by w)" : "XYZRHW (table fog by z)",
                ff_fog_mode(&c->ff), c->rs[D3DRS_FOGCOLOR] & 0xFFFFFFul, (LONG)(rsf(c, D3DRS_FOGSTART) * 1000.0f),
                (LONG)(rsf(c, D3DRS_FOGEND) * 1000.0f), (LONG)(rsf(c, D3DRS_FOGDENSITY) * 1000.0f));
    vp = uvp ? uvp : get_prog_t(0, &vk, sizeof vk);
    fp = ufp ? ufp : get_prog_t(1, &pk, sizeof pk);
    if (!vp || !fp) return FALSE;
    /* a compile dropped a program got before it */
    if (epoch != cache_epoch) {
        if (tries++) return FALSE;
        goto again;
    }
    if (vp != st.vp || fp != st.fp) {
        struct sh_program sv, sf;
        struct sh_nv50_linkage lk;
        struct sh_diag d;
        PROF_PUSH(PC_PROG);
        as_program(vp, &sv);
        as_program(fp, &sf);
        if (sh_nv50_link(&sv, &sf, &lk, &d) != SH_OK) {
            PROF_POP(PC_PROG);
            hal_log("3D: programs do not link: %s", d.msg);
            return FALSE;
        }
        g3d_programs(chan_pb(), &vp->info, vp->off, &fp->info, fp->off, &lk);
        CopyMemory(st.pcmap, lk.point_coord_map, sizeof st.pcmap);
        PROF_COUNT(PK_PROGBIND, 1);
        PROF_POP(PC_PROG);
        if (vp != st.vp) { c->dirty |= D3DDIRTY_VSCONST; st.vtx_gen = 0; }
        if (fp != st.fp) c->dirty |= D3DDIRTY_PSCONST;
        st.vp = vp;
        st.fp = fp;
    }
    point_state(c, points, uvp ? vp->info.vp_psize_slot != SH_NV50_SLOT_NONE : vk.point_per_vertex || vk.point_scale);
    for (i = 0; i < FF_MAX_STAGES; i++)
        if (fp->info.sampler_mask & (1u << i))
            d3dtex_bind(c, i, fp->ps14 ? d3d_ps_debug & (D3D_PSDBG_POINT | D3D_PSDBG_CLAMP) : 0);
    PROF_PUSH(PC_RS);
    if (c->dirty & D3DDIRTY_RS) { emit_rs(c); PROF_COUNT(PK_RS, 1); }
    if (c->dirty & D3DDIRTY_VIEWPORT) { emit_viewport(c, rt); c->dirty |= D3DDIRTY_VSCONST; PROF_COUNT(PK_VP, 1); }
    else if (c->zlean != st.vp_lean) emit_zlean(c);
    PROF_POP(PC_RS);
    /* the pixel stage's table-fog depth select follows the projection
     * matrix and the depth range, which only mark the vertex constants */
    if (c->dirty & D3DDIRTY_VSCONST) c->dirty |= D3DDIRTY_PSCONST;
    PROF_PUSH(PC_CONST);
    if (c->dirty & D3DDIRTY_VSCONST) { vs_constants(c, vp, rt); PROF_COUNT(PK_VSCONST, 1); }
    if (c->dirty & D3DDIRTY_PSCONST) { ps_constants(c, fp); PROF_COUNT(PK_PSCONST, 1); }
    PROF_POP(PC_CONST);
    c->dirty = 0;
    /* the call's vertices into the ring, once */
    PROF_PUSH(PC_VTX);
    if (!call.copied) {
        BOOL wrote;
        if (!copy_streams(&wrote)) {
            PROF_POP(PC_VTX);
            return FALSE;
        }
        if (wrote) vtx_flush();         /* nothing new in the ring: nothing to flush */
    } else {
        /* the call's vertices copied by an earlier token (DX7, or bound
         * again after a DX8 draw): this draw reads them too, so their
         * segments go into the batch the next ring fence covers (a fence
         * between the tokens cleared the bits; 2026-11-09 review) */
        DWORD s;
        for (s = 0; s < D3D_MAX_STREAMS; s++)
            if (call.bytes[s]) d3dhw_ring_touch(call.gpu[s] + call.skip[s]);
    }
    if (st.vtx_gen != call.gen) {
        if (binding_kept(vp)) {
            PROF_COUNT(PK_BINDKEPT, 1);
        } else {
            bind_streams(vp, &call.lay, call.stride, call.gpu, call.bytes);
            PROF_COUNT(PK_STREAMS, 1);
            binding_remember(vp);
        }
        st.vtx_gen = call.gen;
    }
    PROF_POP(PC_VTX);
    return TRUE;
}

/* The CPU wrote vertex data the GPU is about to fetch: the vertex fetch
 * may still hold what it read at those addresses on the ring's last lap.
 * Mesa does the same after every upload of user vertex data
 * (nv50_vbo.c: vbo_dirty -> VERTEX_ARRAY_FLUSH before the draw). Without
 * it 3DMark2000's monks had vertices from elsewhere in some frames
 * (2026-11-03). */
static void vtx_flush(void)
{
    struct pb *p = chan_pb();
    pb_space(p, 2);
    m1(NV50_3D_VERTEX_ARRAY_FLUSH, 0);
}

static void draw_arrays(DWORD prim, DWORD first, DWORD count)
{
    struct pb *p = chan_pb();
    if (!count) return;
    PROF_PUSH(PC_EMIT);
    pb_space(p, 8);
    m1(NV50_3D_VERTEX_BEGIN_GL, prim);
    pb_begin(p, S3D, NV50_3D_VERTEX_BUFFER_FIRST, 2);
    pb_push(p, first);
    pb_push(p, count);
    m1(NV50_3D_VERTEX_END_GL, 0);
    PROF_POP(PC_EMIT);
}

/* indices: n of them, `step` WORDs apart (INDEXEDTRIANGLELIST has a
 * fourth word per triangle), relative to base */
static void draw_indexed(DWORD prim, const WORD *idx, DWORD n, DWORD per, DWORD step, DWORD base)
{
    struct pb *p = chan_pb();
    DWORD i;
    if (!n) return;
    /* As Mesa and the DX8 path (draw_elements) send them: an odd first
     * one through U32, then the pairs in non-incrementing VB_ELEMENT_U16
     * packets of up to 2047 words (until 2026-11-09 a method header per
     * pair, 8 bytes for two indices) */
#define IDX(j) ((DWORD)idx[((j) / per) * step + (j) % per])
    PROF_PUSH(PC_IDX);
    PROF_BYTES(PB_IDX, 2 * n + (n & 1) * 6 + (n / 4094 + 1) * 4);
    pb_space(p, 6);
    m1(NV50_3D_VB_ELEMENT_BASE, base);
    m1(NV50_3D_VERTEX_BEGIN_GL, prim);
    i = 0;
    if (n & 1) {
        pb_method1(p, S3D, NV50_3D_VB_ELEMENT_U32, IDX(0));
        i = 1;
    }
    while (i < n) {
        DWORD w = (n - i) / 2 < 2047 ? (n - i) / 2 : 2047, j;
        if (!pb_space(p, w + 1)) break;
        pb_begin_ni(p, S3D, NV50_3D_VB_ELEMENT_U16, w);
        if (step == per) {          /* contiguous (all but INDEXEDTRIANGLELIST): SSE2 (idx.h) */
            idx_pack16((u32 *)&p->base[p->cur], idx + i, w, 0);
            __asm__ volatile("" ::: "memory");
            p->cur += w;
            i += 2 * w;
        } else
            for (j = 0; j < w; j++, i += 2) pb_push(p, IDX(i) | IDX(i + 1) << 16);
    }
#undef IDX
    pb_space(p, 4);
    m1(NV50_3D_VERTEX_END_GL, 0);
    m1(NV50_3D_VB_ELEMENT_BASE, 0);
    PROF_POP(PC_IDX);
}

/* IMM tokens: vertices inline in the command buffer */
static void draw_inline(D3DCTX *c, DWORD prim, const BYTE *v, DWORD count)
{
    DWORD bytes = count * call.stride[0];
    u64 gpu[D3D_MAX_STREAMS];
    DWORD sz[D3D_MAX_STREAMS];
    BYTE *dst;
    if (!count || !st.vp) return;
    PROF_PUSH(PC_VTX);
    dst = d3dhw_ring(bytes, &gpu[0]);
    if (!dst) {
        PROF_POP(PC_VTX);
        return;
    }
    PROF_BYTES(PB_VTX, bytes);
    vtx_copy(dst, v, bytes);
    vtx_flush();
    sz[0] = bytes;
    bind_streams(st.vp, &call.lay, call.stride, gpu, sz);   /* DX7: the FVF reads stream 0 only */
    PROF_COUNT(PK_STREAMS, 1);
    PROF_POP(PC_VTX);
    st.vtx_gen = 0;                     /* the call's own vertices are bound again for the next token */
    draw_arrays(prim, 0, count);
    (void)c;
}

void d3d_draw_token(D3DCTX *c, const D3DHAL_DP2COMMAND *cmd)
{
    const BYTE *p = (const BYTE *)(cmd + 1), *imm = (const BYTE *)(((DWORD)p + 3) & ~3ul);
    DWORD n = cmd->wPrimitiveCount, i;
    BOOL points = cmd->bCommand == D3DDP2OP_POINTS, ok;
    if (!n) return;
    PROF_PUSH(PC_PREP);
    ok = prepare(c, points);
    PROF_POP(PC_PREP);
    PROF_COUNT(ok ? PK_DRAWS : PK_DRAWSKIP, 1);
    if (!ok) return;
    call_drew = TRUE;
    switch (cmd->bCommand) {
    case D3DDP2OP_POINTS:
        for (i = 0; i < n; i++) {
            const D3DHAL_DP2POINTS *q = (const D3DHAL_DP2POINTS *)p + i;
            draw_arrays(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_POINTS, q->wVStart, q->wCount);
        }
        break;
    case D3DDP2OP_LINELIST:
        draw_arrays(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINES, *(const WORD *)p, 2 * n);
        break;
    case D3DDP2OP_LINESTRIP:
        draw_arrays(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINE_STRIP, *(const WORD *)p, n + 1);
        break;
    case D3DDP2OP_TRIANGLELIST:
        draw_arrays(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, *(const WORD *)p, 3 * n);
        break;
    case D3DDP2OP_TRIANGLESTRIP:
        draw_arrays(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_STRIP, *(const WORD *)p, n + 2);
        break;
    case D3DDP2OP_TRIANGLEFAN:
        draw_arrays(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_FAN, *(const WORD *)p, n + 2);
        break;
    case D3DDP2OP_INDEXEDLINELIST:
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINES, (const WORD *)p, 2 * n, 2, 2, 0);
        break;
    case D3DDP2OP_INDEXEDLINESTRIP:
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINE_STRIP, (const WORD *)p, n + 1, 1, 1, 0);
        break;
    case D3DDP2OP_INDEXEDTRIANGLELIST:  /* v1 v2 v3 and an edge-flag word per triangle */
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, (const WORD *)p, 3 * n, 3, 4, 0);
        break;
    case D3DDP2OP_INDEXEDTRIANGLESTRIP:
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_STRIP, (const WORD *)p, n + 2, 1, 1, 0);
        break;
    case D3DDP2OP_INDEXEDTRIANGLEFAN:
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_FAN, (const WORD *)p, n + 2, 1, 1, 0);
        break;
    case D3DDP2OP_INDEXEDTRIANGLELIST2: {
        WORD start = ((const D3DHAL_DP2STARTVERTEX *)p)->wVStart;
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, (const WORD *)(p + sizeof(D3DHAL_DP2STARTVERTEX)), 3 * n,
                     3, 3, start);
        break;
    }
    case D3DDP2OP_INDEXEDLINELIST2: {
        WORD start = ((const D3DHAL_DP2STARTVERTEX *)p)->wVStart;
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINES, (const WORD *)(p + sizeof(D3DHAL_DP2STARTVERTEX)), 2 * n, 2,
                     2, start);
        break;
    }
    case D3DDP2OP_TRIANGLEFAN_IMM:
        draw_inline(c, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_FAN, imm + sizeof(D3DHAL_DP2TRIANGLEFAN_IMM), n + 2);
        break;
    case D3DDP2OP_LINELIST_IMM:
        draw_inline(c, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINES, imm, 2 * n);
        break;
    default:
        break;
    }
    d3dtex_drawn(st.fp->info.sampler_mask);
}

/* ------------------------------------------------------- DX8 draws (D7) */

/* D3DPRIMITIVETYPE and a primitive count: the GPU's primitive, vertices */
static BOOL prim8(DWORD pt, DWORD n, DWORD *prim, DWORD *nverts)
{
    switch (pt) {
    case D3DPT_POINTLIST: *prim = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_POINTS; *nverts = n; break;
    case D3DPT_LINELIST: *prim = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINES; *nverts = 2 * n; break;
    case D3DPT_LINESTRIP: *prim = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINE_STRIP; *nverts = n + 1; break;
    case D3DPT_TRIANGLELIST: *prim = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES; *nverts = 3 * n; break;
    case D3DPT_TRIANGLESTRIP: *prim = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_STRIP; *nverts = n + 2; break;
    case D3DPT_TRIANGLEFAN: *prim = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_FAN; *nverts = n + 2; break;
    default: return FALSE;
    }
    return n != 0;
}

/* n indices of istride bytes (2 or 4) at ib, each minus sub, inline in
 * the push buffer (VB_ELEMENT_U16 takes two per word, the odd one first
 * through U32); at most 2047 words per method header */
static void draw_elements(DWORD prim, const BYTE *ib, DWORD istride, DWORD n, DWORD sub)
{
    struct pb *p = chan_pb();
    DWORD i = 0, k;
    PROF_PUSH(PC_IDX);
    PROF_BYTES(PB_IDX, istride == 4 ? 4 * n : 2 * n + (n & 1) * 6);
    pb_space(p, 2);
    m1(NV50_3D_VERTEX_BEGIN_GL, prim);
    if (istride == 4) {
        const DWORD *x = (const DWORD *)ib;
        while (i < n) {
            k = n - i < 2047 ? n - i : 2047;
            if (!pb_space(p, k + 1)) break;
            pb_begin_ni(p, S3D, NV50_3D_VB_ELEMENT_U32, k);
            idx_pack32((u32 *)&p->base[p->cur], (const u32 *)x + i, k, sub);   /* SSE2 (idx.h) */
            __asm__ volatile("" ::: "memory");
            p->cur += k;
            i += k;
        }
    } else {
        const WORD *x = (const WORD *)ib;
        if (n & 1) {
            pb_space(p, 2);
            pb_method1(p, S3D, NV50_3D_VB_ELEMENT_U32, (DWORD)x[i++] - sub);
        }
        while (i < n) {
            k = (n - i) / 2 < 2047 ? (n - i) / 2 : 2047;
            if (!pb_space(p, k + 1)) break;
            pb_begin_ni(p, S3D, NV50_3D_VB_ELEMENT_U16, k);
            idx_pack16((u32 *)&p->base[p->cur], x + i, k, sub);
            __asm__ volatile("" ::: "memory");
            p->cur += k;
            i += 2 * k;
        }
    }
    pb_space(p, 2);
    m1(NV50_3D_VERTEX_END_GL, 0);
    PROF_POP(PC_IDX);
}

/* A DX8 draw (DRAWPRIMITIVE and relatives) of the FVF vertices of stream
 * 0: vb is the first vertex the draw can use, n_v of them (non-indexed:
 * the primitive's own count). With indices, index - sub numbers a vertex
 * from vb. The vertices go into the ring like a DX7 call's; the call's own
 * (DX7 tokens in the same DrawPrimitives2) are bound again afterwards. */
void d3d_draw8(D3DCTX *c, DWORD pt, DWORD nprims, const BYTE *const *vb, const DWORD *stride, const DWORD *avail,
               DWORD n_v, const BYTE *ib, DWORD istride, DWORD sub)
{
    static CALLVTX saved;               /* the call's own vertices (DX7 tokens); not on the stack: 1 KB */
    DWORD prim, nverts, s;
    BOOL ok = FALSE;
    static DWORD trace;
    if (!c->lay8_ok || !prim8(pt, nprims, &prim, &nverts)) return;
    if (trace < 12) hal_log("  d3d_draw8: prim %lu, %lu vertices, streams %x, stream 0 %lu bytes apart from %08lx", pt,
                            ib ? n_v : nverts, c->lay8.streams, stride[0], (DWORD)vb[0]);
    saved = call;
    for (s = 0; s < D3D_MAX_STREAMS; s++) {
        call.base[s] = vb[s];
        call.stride[s] = stride[s];
        call.avail[s] = avail[s];
    }
    call.lay = c->lay8;
    call.count = ib ? n_v : nverts;
    call.first = 0;
    call.copied = FALSE;
    call.gen = next_gen();
    if (call.count) {
        PROF_PUSH(PC_PREP);
        ok = prepare(c, pt == D3DPT_POINTLIST);
        PROF_POP(PC_PREP);
        PROF_COUNT(ok ? PK_DRAWS : PK_DRAWSKIP, 1);
    }
    if (ok) {
        call_drew = TRUE;
        if (trace < 12) hal_log("  d3d_draw8: prepared, ring %08lx%08lx", (DWORD)(call.gpu[0] >> 32), (DWORD)call.gpu[0]);
        if (ib) draw_elements(prim, ib, istride, nverts, sub);
        else draw_arrays(prim, 0, nverts);
        d3dtex_drawn(st.fp->info.sampler_mask);
    }
    if (trace < 12) hal_log("  d3d_draw8: done");
    trace++;
    call = saved;
    call.gen = next_gen();              /* bound again if a DX7 token follows */
}

void d3d_draw_flush(D3DCTX *c)
{
    SURFREC *rt;
    DWORD seq;
    if (!call_drew) return;
    call_drew = FALSE;
    rt = c->rt ? surf_of(c->rt->lpGbl) : NULL;
    if (!(seq = chan_submit())) return;
    d3dhw_ring_fence(seq);
    if (rt) {
        rt->sh_gpu_newer = TRUE;
        rt->last_seq = seq;
    }
    if (d3dhw_bound_z()) d3dhw_bound_z()->last_seq = seq;
}
