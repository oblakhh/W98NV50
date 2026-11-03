/*
 * d3d.h - the Direct3D part of nv50hal.dll (hal32/README.md, phase 5).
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

/* init.c: DriverInit and GetDriverInfo */
void d3d_fill_halinfo(DDHALINFO *hi);
int  d3d_get_driver_info(LPDDHAL_GETDRIVERINFODATA d);     /* 1: answered */
PFND3DPARSEUNKNOWNCOMMAND d3d_parse_unknown(void);          /* this process's, or NULL */

/* context.c: contexts and DrawPrimitives2 surface handles */
typedef struct {
    DWORD id;                           /* dwhContext, 0 = free slot */
    DWORD pid;
    DWORD dxif;                         /* the interface version ContextCreate passed in dwhContext */
    LPDDRAWI_DIRECTDRAW_LCL ddlcl;
    DWORD rt_handle, z_handle;          /* CreateSurfaceEx handles of the targets */
    LPDDRAWI_DDRAWSURFACE_LCL rt, z;    /* the targets (z may be NULL) */
    DWORD dp2_calls, draws;
    DWORD tokens[128];                  /* DrawPrimitives2 tokens seen, by D3DDP2OP_* */
    DWORD logged[128];                  /* of those, logged */
} D3DCTX;

D3DCTX *ctx_of(ULONG_PTR id);
LPDDRAWI_DDRAWSURFACE_LCL d3d_surface(LPDDRAWI_DIRECTDRAW_LCL ddlcl, DWORD handle);
DWORD WINAPI ContextCreate32(LPD3DHAL_CONTEXTCREATEDATA d);
DWORD WINAPI ContextDestroy32(LPD3DHAL_CONTEXTDESTROYDATA d);
DWORD WINAPI ContextDestroyAll32(LPD3DHAL_CONTEXTDESTROYALLDATA d);
DWORD WINAPI CreateSurfaceEx32(LPDDHAL_CREATESURFACEEXDATA d);
DWORD WINAPI GetDriverState32(LPDDHAL_GETDRIVERSTATEDATA d);
DWORD WINAPI DestroyDDLocal32(LPDDHAL_DESTROYDDLOCALDATA d);

/* hw.c: the 3D engine on the DirectDraw channel */
BOOL     d3dhw_ready(void);
SURFREC *d3dhw_bind(D3DCTX *c);         /* the context's targets as the framebuffer; its RT or NULL */
void     d3dhw_clear(D3DCTX *c, DWORD flags, DWORD color, float z, DWORD stencil, const RECT *rects, DWORD n);

/* dp2.c: DrawPrimitives2 and the other per-context calls */
DWORD WINAPI DrawPrimitives2_32(LPD3DHAL_DRAWPRIMITIVES2DATA d);
DWORD WINAPI Clear2_32(LPD3DHAL_CLEAR2DATA d);
DWORD WINAPI ValidateTextureStageState32(LPD3DHAL_VALIDATETEXTURESTAGESTATEDATA d);
DWORD WINAPI SetRenderTarget32(LPD3DHAL_SETRENDERTARGETDATA d);
DWORD WINAPI Clear32(LPD3DHAL_CLEARDATA d);

/* Log budget: debugcon output traps to the host for every byte, so the
 * D3D paths log the first calls in full and then only what is new. */
extern DWORD d3d_log_budget;
#define D3D_LOG(...) do { if (d3d_log_budget) { d3d_log_budget--; hal_log(__VA_ARGS__); } } while (0)

#endif
