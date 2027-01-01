/* SPDX-License-Identifier: MIT */
/*
 * d3d.h - the Direct3D part of nv50hal.dll (hal32/design.md sections 10-29).
 *
 * D0 (discovery): the HAL offers a DX7-level Direct3D device and logs what
 * the runtime does with it; nothing is drawn yet. The DLL's data is shared
 * by all processes (hal.h), so contexts and surface handles live in global
 * tables keyed by what the runtime hands us (context id, DirectDraw local
 * object + handle); only the parse-unknown callback is per process.
 */
#ifndef NV50_D3D_H
#define NV50_D3D_H

#include "hal.h"
#include "frontend/keys.h"

/* init.c: DriverInit and GetDriverInfo */
void d3d_fill_halinfo(DDHALINFO *hi);
int  d3d_get_driver_info(LPDDHAL_GETDRIVERINFODATA d);     /* 1: answered */
PFND3DPARSEUNKNOWNCOMMAND d3d_parse_unknown(void);          /* this process's, or NULL */

/* Lights the HAL keeps per context, in slots keyed by the application's
 * light index (any DWORD: DX8 programs number them as they like; until
 * 2026-11-07 indices of 32 and up were dropped and 3DMark2001's high
 * polygon creatures drew black, its Car Chase high detail too dark) */
#define D3D_MAX_LIGHTS 128

/* D7: where the fixed-function inputs come from, from an FVF code or a
 * DX8 vertex declaration (draw.c d3d_parse_fvf / d3d_parse_decl): per
 * element its stream, byte offset in that stream's vertex, components and
 * the hardware's VERTEX_ARRAY_ATTRIB format bits */
#define D3D_MAX_STREAMS 16
typedef struct {
    BYTE present, comps, offset, stream;
    DWORD fmt;
} D3DVELEM;
typedef struct {
    D3DVELEM pos, normal, psize, diffuse, specular, tc[8];
    DWORD decl;                         /* FF_DECL_* */
    BYTE  tc_dims[8];
    WORD  streams;                      /* mask of the streams the elements read */
    WORD  vsize[D3D_MAX_STREAMS];       /* per stream: the bytes of a vertex the elements cover */
    WORD  vreg_mask;                    /* phase 6: a vertex shader's declaration, inputs v0..v15 by register */
    D3DVELEM vreg[16];
} D3DVLAYOUT;
void d3d_parse_fvf(DWORD fvf, D3DVLAYOUT *v);
/* a DX8 declaration (D3DVSD_* tokens, n DWORDs at most): NULL, or why it
 * cannot feed the fixed-function pipeline (vs = 0) or a vertex shader
 * (vs = 1: registers v0..v15 into vreg[], every data type) */
const char *d3d_parse_decl(const DWORD *tok, DWORD n, D3DVLAYOUT *v, int vs);

/* shader.c: DX8 shader tokens by (context, kind, handle) (phase 6) */
#define D3DSH_VS 0
#define D3DSH_PS 1
DWORD d3dsh_create(DWORD ctx_id, DWORD kind, DWORD handle, const DWORD *pre, DWORD npre, const DWORD *code, DWORD ncode);
int   d3dsh_find(DWORD ctx_id, DWORD kind, DWORD handle);   /* entry index, -1: none */
DWORD d3dsh_serial(int i);
int   d3dsh_live(int i, DWORD serial);                    /* entry i still holds that shader */
const DWORD *d3dsh_code(int i, DWORD *ncode);             /* the shader's tokens */
const DWORD *d3dsh_pre(int i, DWORD *npre);               /* vs: its declaration */
BYTE *d3dsh_bad(int i);                                   /* set when it does not compile */
void  d3dsh_delete(DWORD ctx_id, DWORD kind, DWORD handle);
void  d3dsh_forget(DWORD ctx_id);
DWORD d3dsh_count(DWORD ctx_id);         /* the census: its live shaders */

/* context.c: contexts and DrawPrimitives2 surface handles */
typedef struct {
    DWORD id;                           /* dwhContext, 0 = free slot */
    DWORD pid;
    DWORD key;                          /* the process instance (hal_process_key): the census */
    DWORD dxif;                         /* the interface version ContextCreate passed in dwhContext */
    LPDDRAWI_DIRECTDRAW_LCL ddlcl;
    DWORD rt_handle, z_handle;          /* CreateSurfaceEx handles of the targets */
    LPDDRAWI_DDRAWSURFACE_LCL rt, z;    /* the targets (z may be NULL) */
    DWORD dp2_calls, draws;
    DWORD fog_draws;                    /* draws with Direct3D's fog on (draw.c prepare; the first is logged) */
    DWORD tokens[128];                  /* DrawPrimitives2 tokens seen, by D3DDP2OP_* */
    DWORD logged[128];                  /* of those, logged */
    /* D2: state for drawing */
    struct ff_d3d_state ff;             /* what the fixed-function programs depend on */
    DWORD rs[256];                      /* render states (D3DRS numbers < 256) */
    DWORD tex_handle[FF_MAX_STAGES];    /* D3DTSS_TEXTUREMAP: surface handles, 0 = none */
    LPDDRAWI_DDRAWSURFACE_LCL tex_lcl[FF_MAX_STAGES];  /* their surfaces as of handle generation tex_gen */
    DWORD tex_gen[FF_MAX_STAGES];
    DWORD ts[FF_MAX_STAGES][32];        /* texture stage states by D3DTSS_* number (sampler state) */
    DWORD ts_raw[FF_MAX_STAGES][32];    /* the same as the runtime sent them (DX8 filter numbers unmapped), for
                                           state block capture */
    /* D4: transform and lighting (tnl.c) */
    D3DMATRIX world[4];                 /* WORLD, WORLD1..3 */
    D3DMATRIX view, proj, texm[FF_MAX_STAGES];
    D3DMATERIAL7 mat;
    float clipplane[8][4];              /* user clip planes as SETCLIPPLANE gives them: world space (fixed function), clip space with a vertex shader */
    struct { BYTE used, on; DWORD index; D3DLIGHT7 l; } light[D3D_MAX_LIGHTS];
    BYTE light_map[FF_MAX_LIGHTS];      /* enabled light k (key state order) -> light[] index */
    BYTE light_order[FF_MAX_LIGHTS];    /* ff_build_keys: constant slot -> enabled light k */
    /* D7: the DX8 vertex source: an FVF code or a declaration over streams */
    DWORD fvf8;                         /* SETVERTEXSHADER: the FVF code (bit 0 clear), else 0 */
    DWORD vs_handle;                    /* SETVERTEXSHADER as given (a declaration if bit 0 is set) */
    D3DVLAYOUT lay8;                    /* its layout */
    BYTE  lay8_ok;                      /* 0: no vertex shader set, or one we cannot draw with */
    DWORD strm_handle[D3D_MAX_STREAMS]; /* SETSTREAMSOURCE (handle 0: none) */
    DWORD strm_stride[D3D_MAX_STREAMS];
    WORD  strm_um;                      /* SETSTREAMSOURCEUM: streams that are the call's user memory */
    DWORD ib_handle, ib_stride;         /* SETINDICES */
    DWORD sb_rec;                       /* D7: recording into state block entry sb_rec - 1 (dp2.c), 0: not */
    /* phase 6: shaders (shader.c entries; the serial tells a recreated handle) */
    DWORD vs_serial;                    /* the bound vertex shader with code, 0: none (FVF or a plain declaration) */
    DWORD ps_handle, ps_serial;         /* SETPIXELSHADER; serial 0: fixed function */
    int   vs_idx, ps_idx;               /* their entries when the serials were taken */
    float vs_const[256][4];             /* SETVERTEXSHADERCONST, declaration CONSTMEM */
    float ps_const[8][4];               /* SETPIXELSHADERCONST */
    /* pre-DX7 contexts (interface < 3, legacy.c): the DX5/DX6 texture
     * render states as stage-0 states */
    DWORD legacy_blend;                 /* TEXTUREMAPBLEND as last set, 0: never */
    BYTE  legacy_alpha_fix;             /* it is MODULATE: stage 0's alpha follows the texture's format */
    BYTE  legacy_setting;               /* inside legacy.c's own d3d_set_tss calls */
    DWORD vx, vy, vw, vh;               /* viewport (VIEWPORTINFO) */
    float zmin, zmax;                   /* ZRANGE */
    float wnear, wfar;                  /* WINFO: the projection's w range (equal: affine), how a context
                                         * whose vertices the runtime transforms learns of it */
    float ckey[2][4];                   /* stage 0's colour key range in the pixel constants (draw.c prepare) */
    DWORD dirty;                        /* D3DDIRTY_* */
    /* transparency antialiasing (docs/history/plans/transparency-aa-plan.md; draw.c
     * emit_rs): the setting's switch as emit_rs last took it, and the
     * decisions logged (TD10: a key each, at most 16 a context) */
    DWORD taa_on;
    DWORD taa_seen[16], taa_nseen;
    /* the lean (window depth) prepare chose for the draw on a scaled
     * 24-bit Z buffer (zbias.h zbias_lean24, hal32/design.md 14) */
    double zlean;
    BOOL plain_dither;                  /* BlendDither 4, read at ContextCreate: no dither through the blend (dblend.h) */
    /* item 12 (guard.c): faults caught in this context's entries; at
     * SEH_CTX_MAX (16) it is dead: ctx_of does not find it, so its
     * entries answer D3DHAL_CONTEXT_BAD without running, until
     * ContextDestroy (which finds it with ctx_of_any) */
    DWORD faults, dead;
    /* P8 textures (pal.c): levels converted and their texels, palette
     * tokens seen (the first 8 logged) */
    DWORD pal_conv, pal_texels, pal_logged;
    BOOL  pal_conv_logged;              /* its first conversion logged ("texture: P8 ...") */
} D3DCTX;

#define D3DDIRTY_RS        0x1u         /* render states that are 3D-class state */
#define D3DDIRTY_VIEWPORT  0x2u
#define D3DDIRTY_VSCONST   0x4u         /* vertex program constants */
#define D3DDIRTY_PSCONST   0x8u         /* pixel program constants */
#define D3DDIRTY_ALL       0xfu

/* TaaVariant (HKLM\Software\W98NV50\nv50, core/msaa.h NV50_TAA_VARIANT_*:
 * absent the default), read at every ContextCreate as PsDebug is
 * (context.c) */
extern DWORD d3d_taa_variant;
void d3d_read_taa_variant(void);

/* pal.c: the palettes of P8 textures (hal32/design.md 18, "Paletted textures") */
extern DWORD hal_pal_on;                /* PalTextures: 0 P8 not offered, 1 before DX8, 2 to DX8 too (DriverInit) */
void d3dpal_read_switch(void);          /* DriverInit */
void d3dpal_set(D3DCTX *c, const D3DHAL_DP2SETPALETTE *s);
void d3dpal_update(D3DCTX *c, const D3DHAL_DP2UPDATEPALETTE *u);
const u32 *d3dpal_of(SURFREC *top, DWORD *gen);   /* a texture's palette as G3D_TF_BGRA8 words, its generation */
BOOL d3dpal_alpha(SURFREC *top);        /* its palette has alpha (DDRAWIPAL_ALPHA) */
void d3dpal_forget(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD key);
void d3dpal_report(D3DCTX *c);          /* ContextDestroy */

/* The scaled 24-bit Z buffer of a pre-DX7 context's 16-bit request
 * (hal32/design.md 14, "The 24-bit buffer"): g of its integers make one
 * 16-bit step, and a pass that only tests and only modulates leans by
 * D3D_Z24_LEAN eighths of a step (zbias.h zbias_lean24) */
#define D3D_Z24_G       4u              /* 16-bit steps of g integers: the one place to change it */
#define D3D_Z24_LEAN    1u              /* eighths of a 16-bit step: u = 1/8 */
void zeta_z24(SURFREC *z, const D3DCTX *c);     /* shadow.c: the first bind chooses the format */

D3DCTX *ctx_of(ULONG_PTR id);          /* a live context (not a dead one) */
D3DCTX *ctx_of_any(ULONG_PTR id);      /* dead ones too (ContextDestroy) */
/* the fault handler's leave stage for a context's entry (21-25): counted,
 * dead at 16; a recording state block of a faulted DrawPrimitives2 broken */
void  d3d_ctx_fault(ULONG_PTR id, DWORD entry);
void  d3d_sb_fault(D3DCTX *ctx);        /* dp2.c: the context's recording marked broken and ended */
extern DWORD d3d_handle_gen;            /* changes whenever a surface handle comes or goes (never 0) */
LPDDRAWI_DDRAWSURFACE_LCL d3d_surface(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD handle);
LPDDRAWI_DDRAWSURFACE_LCL d3d_surface_orig(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD handle);  /* the runtime's local */
/* the same; *ours: it is this process's copy of the local, valid for as
 * long as the handle (no IsBadReadPtr needed) */
LPDDRAWI_DDRAWSURFACE_LCL d3d_surface_ours(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD handle, BOOL *ours);
void d3d_surface_destroyed(LPDDRAWI_DDRAWSURFACE_LCL s);   /* DestroySurface: its handles go */
DWORD WINAPI ContextCreate32(LPD3DHAL_CONTEXTCREATEDATA d);
DWORD WINAPI ContextDestroy32(LPD3DHAL_CONTEXTDESTROYDATA d);
DWORD WINAPI ContextDestroyAll32(LPD3DHAL_CONTEXTDESTROYALLDATA d);
DWORD WINAPI CreateSurfaceEx32(LPDDHAL_CREATESURFACEEXDATA d);
DWORD WINAPI GetDriverState32(LPDDHAL_GETDRIVERSTATEDATA d);
DWORD WINAPI DestroyDDLocal32(LPDDHAL_DESTROYDDLOCALDATA d);

/* hw.c: the 3D engine on the DirectDraw channel */
BOOL     d3dhw_ready(void);
extern BOOL d3dhw_fb_changed;           /* the framebuffer was emitted again (viewport etc. reset) */
DWORD    d3dhw_code_cpu(void);          /* CPU address of the code buffer (G3D_VP_SEG / G3D_FP_SEG) */
DWORD    d3dhw_epoch(void);             /* 0: no 3D context (none is made); else changes with every new code buffer */
/* where in each code segment the internal programs are (zpass.c): the
 * program cache (draw.c) stays below, the 4 KiB the GP prefetches past
 * the end follow (g3d.h G3D_CODE_SIZE) */
#define  D3D_VP_INTERNAL (G3D_VP_SIZE - 0x3000u)
#define  D3D_FP_INTERNAL (G3D_FP_SIZE - 0x3000u)
#define  D3D_CODE_INTERNAL_SIZE 0x2000u
DWORD    d3dhw_txc_cpu(void);           /* CPU address of the TIC table (TSC table at G3D_TSC_OFF) */
u64      d3dhw_txc_gpu(void);
u64      d3dhw_cb_gpu(void);            /* constant buffers, G3D_CB_MAX each */
BYTE    *d3dhw_ring(DWORD n, u64 *gpu); /* vertex ring space */
void     d3dhw_ring_fence(DWORD seq);
DWORD    d3dhw_ring_gen(void);          /* changes whenever a ring segment is taken for writing again */
void     d3dhw_ring_touch(u64 gpu);     /* an earlier copy at gpu is read again: fence its segment with this batch */
void     d3d_vtx_forget(void);          /* draw.c: the HAL wrote into a buffer (BUFFERBLT): no copy of this call is reused */
SURFREC *d3dhw_bound_z(void);           /* the Z buffer of the framebuffer, or NULL */
DWORD    d3dhw_bound_ms(void);          /* the framebuffer's samples a pixel (1 without one), T10 */
BOOL     d3dhw_bound_ms_app(void);      /* ...and they are the application's (MultiSampleType), not forced */
SURFREC *d3dhw_bind(D3DCTX *c);         /* the context's targets as the framebuffer; its RT or NULL */
void     d3dhw_clear(D3DCTX *c, DWORD flags, DWORD color, float z, DWORD stencil, const RECT *rects, DWORD n);

/* draw.c: drawing (D2) */
void d3d_ctx_init(D3DCTX *c);           /* D3D's default state */
void d3d_set_rs(D3DCTX *c, DWORD rs, DWORD v);
void d3d_set_tss(D3DCTX *c, DWORD stage, DWORD tss, DWORD v);
/* one DrawPrimitives2 call's vertex buffer: base, vertex size, FVF, vertices */
void d3d_vertices(D3DCTX *c, const BYTE *base, DWORD stride, DWORD fvf, DWORD first, DWORD count);
/* a DP2 primitive token */
void d3d_draw_token(D3DCTX *c, const D3DHAL_DP2COMMAND *cmd);
/* D7: a DX8 draw with c->lay8 from vb[s] (stride[s] apart, avail[s]
 * bytes readable there, 0xFFFFFFFF: not known) for each stream s of the
 * layout, n_v vertices */
void d3d_draw8(D3DCTX *c, DWORD pt, DWORD nprims, const BYTE *const *vb, const DWORD *stride, const DWORD *avail,
               DWORD n_v, const BYTE *ib, DWORD istride, DWORD sub);
void d3d_draw_flush(D3DCTX *c);         /* kick what the call drew */

/* zpass.c: a 16-bit Z buffer's lock on the card (d3d/shadow.c zeta_resolve) */
BOOL zpass_convert(SURFREC *z, u64 dst); /* emit: z's depth to R16 in the block-linear dst; FALSE: cannot */

/* legacy.c: pre-DX7 contexts (interface < 3) */
BOOL  d3d_legacy_rs(D3DCTX *c, DWORD rs, DWORD v);     /* TRUE: a DX5/DX6 texture state, now stage-0 state */
DWORD d3d_legacy_tss(D3DCTX *c, DWORD tss, DWORD v);   /* a stage-0 colour/alpha write under MODULATE: the value to keep */
void  d3d_legacy_texture(D3DCTX *c);                   /* stage 0's texture changed under MODULATE */

/* tnl.c: transform and lighting state (D4) */
void tnl_init(D3DCTX *c);
void tnl_set_transform(D3DCTX *c, DWORD type, const D3DMATRIX *m);
void tnl_multiply_transform(D3DCTX *c, DWORD type, const D3DMATRIX *m);  /* D7: m * current */
void tnl_mat_mul(D3DMATRIX *r, const D3DMATRIX *a, const D3DMATRIX *b);    /* r = a * b */
const D3DMATRIX *tnl_transform(const D3DCTX *c, DWORD type);            /* the current matrix, NULL: no such type */
BOOL tnl_light_get(const D3DCTX *c, DWORD index, BYTE *on, D3DLIGHT7 *l);
void tnl_create_light(D3DCTX *c, DWORD index);
void tnl_set_light(D3DCTX *c, DWORD index, DWORD what, const D3DLIGHT7 *l);
void tnl_set_material(D3DCTX *c, const D3DMATERIAL7 *m);
void tnl_set_clip_plane(D3DCTX *c, DWORD index, const float *plane);
void tnl_lights(D3DCTX *c);                     /* enabled lights into c->ff */
/* the T&L constants into k; nvec: the vec4 the program reads (matrices
 * wholly past it are not computed) */
void tnl_constants(D3DCTX *c, float (*k)[4], const BYTE *order, DWORD nvec);

/* texture.c: textures (D3) */
DWORD d3dtex_target(D3DCTX *c, DWORD stage);  /* IR_TEX_2D / _CUBE / _3D of the stage's texture, 0 = none */
/* the stage's texture has a source colour key: its range for the pixel
 * program (ffconst.h FFPS_C_CKEY_LO / HI) */
BOOL  d3dtex_ckey(D3DCTX *c, DWORD stage, float lo[4], float hi[4]);
/* up to date, with its sampler, as fragment unit `stage`; dbg: the
 * PsDebug sampler bits (D3D_PSDBG_*) for this draw, 0 normally */
void d3dtex_bind(D3DCTX *c, DWORD stage, DWORD dbg);
void d3dtex_drawn(DWORD mask);          /* after the draw's methods: its samplers (sampler_mask) */
void d3dtex_forget(SURFREC *r);
void d3dtex_reset(void);
/* the GPU's budget is short by `need` bytes: textures' copies dropped, the
 * least recently used first (surface.c vid_gpu_room) */
void d3dtex_evict(DWORD need);
void d3ddraw_vp_cleared(void);          /* draw.c: a Clear set VIEWPORT_HORIZ (hw.c d3dhw_clear) */
void d3ddraw_cb_reset(void);            /* draw.c: the constant buffers are new memory (d3dhw_ready) */
void d3dtex_unbind(void);
void d3dtex_blt(D3DCTX *c, const D3DHAL_DP2TEXBLT *b);
void d3dtex_volume_blt(D3DCTX *c, const D3DHAL_DP2VOLUMEBLT *b);

/* dp2.c: DrawPrimitives2 and the other per-context calls */
DWORD WINAPI DrawPrimitives2_32(LPD3DHAL_DRAWPRIMITIVES2DATA d);
void d3d_decl_forget(DWORD ctx_id);     /* D7: the context's vertex declarations and state blocks go */
void d3d_decl_count(DWORD ctx_id, DWORD *decls, DWORD *sbs);     /* the census: its declarations and state blocks */
DWORD WINAPI Clear2_32(LPD3DHAL_CLEAR2DATA d);
DWORD WINAPI ValidateTextureStageState32(LPD3DHAL_VALIDATETEXTURESTAGESTATEDATA d);
DWORD WINAPI SetRenderTarget32(LPD3DHAL_SETRENDERTARGETDATA d);
DWORD WINAPI Clear32(LPD3DHAL_CLEARDATA d);

/* PsDebug (hal32/design.md "PsDebug"): a bisecting switch for ps 1.4
 * programs, HKLM\Software\W98NV50\nv50 PsDebug (DWORD, absent = 0), read
 * at every ContextCreate. Bits 0-6 go to the compiler (shader.h
 * SH_DEBUG_*, part of the program cache key); the HAL applies these to the
 * samplers of a draw with a ps 1.4 program: */
#define D3D_PSDBG_POINT    0x100u       /* point filtering, no anisotropy, LOD 0 only */
#define D3D_PSDBG_CLAMP    0x200u       /* CLAMP_TO_EDGE on u, v and w */
/* and to every point draw, whatever the programs (draw.c point_state): */
#define D3D_PSDBG_PTRULES  0x400u       /* POINT_RASTER_RULES D3D instead of OGL (Mesa's) */
extern DWORD d3d_ps_debug;
void d3d_read_ps_debug(void);           /* context.c */

/* The largest point the hardware draws: Mesa nv50_screen.c max_point_size
 * 64. Caps MaxPointSize (init.c); every size is clamped to it (draw.c). */
#define D3D_MAX_POINT_SIZE 64.0f

#define D3D_MAX_VOLUME 512u             /* a volume texture's side, MaxVolumeExtent */

/* Pre-DX7 contexts' geometry moves up and left by this much of a pixel
 * (draw.c emit_viewport): a texel's edge on a pixel centre, which the
 * card's interpolation leaves a hair either side, then samples the texel
 * right of and below it, as D3D's arithmetic does. Wine's former fixed
 * offset (ref/wine wined3d adapter_gl.c, -1/64 in its units of half a
 * pixel); two steps of the card's 1/256 sub-pixel grid. hal32/design.md
 * 16 "The nudge of pre-DX7 contexts", docs/hw/3d.md "Rasterisation and
 * interpolation". */
#define D3D_LEGACY_NUDGE (1.0f / 128.0f)

/* Log budget: debugcon output traps to the host for every byte, so the
 * D3D paths log the first calls in full and then only what is new. */
extern DWORD d3d_log_budget;
#define D3D_LOG(...) do { if (d3d_log_budget) { d3d_log_budget--; hal_log(__VA_ARGS__); } } while (0)

#endif
