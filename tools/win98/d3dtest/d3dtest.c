/* SPDX-License-Identifier: MIT */
/*
 * d3dtest.c - checks of nv50hal.dll's Direct3D (hal32/design.md sections
 * 10-24).
 *
 * D1 (targets and clears): a DX7 HAL device on an offscreen render target
 * with a Z buffer attached, in the desktop's format and, if the runtime
 * allows it, in R5G6B5. Clear (colour + Z) of the whole target, then of a
 * rectangle; Lock reads it back. A Blt of the target to another surface
 * must show the same (the HAL copies its block-linear shadow out first).
 * CPU writes through Lock must survive a later Clear of another rectangle
 * (the shadow takes the linear surface's content before drawing).
 *
 * D2 (pre-transformed draws): scenes of XYZRHW vertices drawn on the HAL
 * device and on DX7's RGB software device into targets of the same
 * format, compared pixel for pixel: coverage exactly (a pixel drawn on
 * one and not the other), colours within a tolerance (interpolation
 * precision differs). Scenes: culling of clockwise/counter-clockwise
 * triangles, Gouraud colours, the fill rule on shared edges, the depth
 * test, alpha blending and alpha test, strips, fans, indexed lists,
 * lines, points, specular add, flat shading.
 *
 * D3 (textures): scenes with textures compared with the RGB device the
 * same way: point sampling in each texture format, bilinear filtering,
 * the address modes, mip levels by size, LOD bias and MAXMIPLEVEL, a
 * linear mip filter, two stages, texture alpha with blending, and a
 * texture written between two draws of one scene; a mip level and a cube
 * face set as textures on their own (the runtime binds none; HAL alone).
 * Each device gets its
 * own textures (video memory for the HAL, system memory for the RGB
 * device) with the same texels. Anisotropic filtering (T9) at 1x..16x on
 * the HAL alone, measured as the contrast of stripes on a steep floor
 * (`d3dtest aniso` runs only that). Bump mapping (`d3dtest bump` runs
 * only that) on the HAL against the computed result: BUMPENVMAP(LUMINANCE)
 * with V8U8, L6V5U5 and X8L8V8U8 maps, and L6V5U5's values read through
 * a ramp, its texels by Lock, a managed copy, Load and a second Lock.
 *
 * CK (colour keying, `d3dtest ckey` runs only these, the DX6/DX5 ones
 * too): COLORKEYENABLE with source-keyed textures over a background, on
 * the HAL against the computed result and against the RGB device: keys
 * from CreateSurface and from SetColorKey (changed between two draws),
 * X8R8G8B8, R5G6B5 and A8R8G8B8 (alpha part of the key), the state off,
 * bilinear filtering, no depth written at key texels, a managed texture;
 * through IDirect3DDevice3 and IDirect3DDevice2 (TEXTUREMAPBLEND COPY).
 *
 * T10 (`d3dtest fsaa`, docs/history/plans/fsaa-plan.md F3): forced full-screen
 * antialiasing on a DX7 flip chain, set through nv50core.vxd's settings
 * before each chain: the conformance triangle's edge pixels against the
 * sample table of core/msaa.c at 2x, 4x, 8x (binary at the
 * application's choice), and a Lock of the back buffer between two draws
 * (a game's HUD) keeping both the written pixels and the edges; at 4x
 * transparency antialiasing's ladder (the driver's switch on, alpha to
 * coverage against nv50_ms_a2c_mask, docs/history/plans/transparency-aa-plan.md),
 * and 4x once more at 16 bpp.
 *
 * ZBIAS (zbias_tests, and L3/L2 in the legacy scenes): coplanar
 * rectangles with ZBIAS 0/1/16 and the offset of one bias against
 * rectangles behind by eighths of a Z step, on 16- and 32-bit buffers,
 * against the computed picture, and a shadow with ZBIAS 16 on a steep
 * ground plane under a nearer object: through DX5 and DX6 the object
 * stays whole (no slope term), through DX7 the shadow covers it (the
 * slope factor -16).
 *
 * Z (zundef_tests, `d3dtest zundef` runs only these): a new 16-bit,
 * 24-bit and 24/8 stencil Z buffer in video memory that held set bits,
 * never cleared, a quad drawn with the depth test on is whole (the HAL
 * defines a new buffer's depth as 1.0, hal32/design.md 14).
 *
 * TF (table fog, tablefog_tests, and L3/L2 in the legacy scenes; `d3dtest
 * fog` runs only these): FOGTABLEMODE LINEAR, EXP and EXP2 on the HAL and
 * the T&L HAL against the computed picture: XYZRHW with rhw 1 and a z
 * gradient, z constant under varying rhw (rhw 0 too) without a
 * projection (z fog), the same with a perspective projection set (w =
 * 1 / rhw), untransformed quads through a perspective (w) and an
 * orthographic projection (z), and LINEAR with FOGSTART == FOGEND (a
 * step); the z cases and (IDirect3DDevice3) the w case through the
 * legacy interfaces with the DX5 FOGTABLE* states; through a DX3
 * execute buffer (L1) XYZRHW without a projection fogged by w, also
 * with Shadows of the Empire's values.
 *
 * D4 (transform and lighting): scenes of untransformed vertices on the
 * T&L HAL device against the RGB device, whose transform and lighting is
 * the runtime's software pipeline: transforms with a perspective
 * projection and the depth test, clipping at the near plane and the
 * viewport, directional, point and spot lights, specular with and
 * without a local viewer, material sources, vertex fog, texture
 * coordinate generation, and the viewport's depth range.
 *
 * L (legacy interfaces, `d3dtest legacy` runs only these and the dither
 * scene): the DX5/DX6 texture render states through IDirect3DDevice3 and
 * IDirect3DDevice2 (TEXTUREHANDLE, every TEXTUREMAPBLEND value with
 * textures with and without alpha, TEXTUREMAG/MIN, TEXTUREADDRESS(U/V),
 * BORDERCOLOR, MIPMAPLODBIAS) against the RGB device or the expected
 * texels; L1: IDirect3DDevice's (DX3) execute buffers, which end in EXIT,
 * one with a TRIANGLE after its EXIT, and table fog by w, against the
 * computed picture.
 * Dither (`d3dtest dither`): DITHERENABLE into R5G6B5 against the
 * 4x4 Bayer pattern and the exact average, and into X8R8G8B8 unchanged,
 * then blended layers the same way (dither_blend_tests).
 * With this argument alone also what the card writes for a blended value
 * into R5G6B5 (blend_rule_tests).
 *
 * Entries (`d3dtest entries`): the calls that could reach the HAL entries
 * no game calls (GetInfo, SetRenderTarget and the clears of the DX7, DX6,
 * DX5 and DX3 interfaces), each clear read back; `d3dtest exitlive`
 * leaves a DX7 device alive at ExitProcess (DDHELP's ContextDestroyAll).
 * Both beside `haltest fault arm` (docs/history/plans/seh-plan.md section 13).
 *
 * Every check prints one "d3dtest: ..." line where the driver logs
 * (common/tlog.h: port 0xE9 in the VM, $VM_DIR/debugcon.log; the VxD's
 * ring on a PC, NVLOG.EXE); failures contain "FAIL", skips "SKIP". The last
 * line counts them. Nothing on disk.
 */
#include <windows.h>
#include <initguid.h>
#include <ddraw.h>
#include <d3d.h>
#include "nv50core/api.h"
#include "../common/tlog.h"
#include "msaa.h"
#include "z16rows.h"

static int fails;
static BOOL g_stencil;                  /* render(): a Z buffer with 8 stencil bits (D24S8) */
static BOOL g_z24;                      /* render(): Z24X8 (32 bits, no stencil) instead of Z16 */

static void say(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    tlog_say("d3dtest: ", buf);
}

static void check(BOOL ok, const char *fmt, ...)
{
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    if (!ok) fails++;
    say("%s %s", ok ? "ok  " : "FAIL", buf);
}

typedef HRESULT (WINAPI *DDCREATEEX)(GUID *, LPVOID *, REFIID, IUnknown *);

static LPDIRECTDRAWSURFACE7 surface(LPDIRECTDRAW7 dd, DWORD w, DWORD h, DWORD caps, const DDPIXELFORMAT *pf,
                                    HRESULT *hr)
{
    DDSURFACEDESC2 sd;
    LPDIRECTDRAWSURFACE7 s = NULL;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | (pf ? DDSD_PIXELFORMAT : 0);
    sd.dwWidth = w;
    sd.dwHeight = h;
    sd.ddsCaps.dwCaps = caps;
    if (pf) sd.ddpfPixelFormat = *pf;
    *hr = IDirectDraw7_CreateSurface(dd, &sd, &s, NULL);
    return SUCCEEDED(*hr) ? s : NULL;
}

/* pixel (x, y) of a locked surface, as 32 bits (16-bit surfaces: low half) */
static DWORD pixel(const DDSURFACEDESC2 *sd, DWORD bpp, DWORD x, DWORD y)
{
    const BYTE *p = (const BYTE *)sd->lpSurface + y * sd->lPitch + x * (bpp / 8);
    return bpp == 16 ? *(const WORD *)p : *(const DWORD *)p;
}

static DWORD pack(DWORD argb, DWORD bpp)
{
    if (bpp == 16) return ((argb >> 8) & 0xF800) | ((argb >> 5) & 0x07E0) | ((argb >> 3) & 0x001F);
    return argb & 0x00FFFFFF;           /* X8R8G8B8: the top byte is not ours to judge */
}

/* count the pixels of s that are not `inside` within r and `outside` elsewhere */
static DWORD compare(LPDIRECTDRAWSURFACE7 s, DWORD bpp, DWORD w, DWORD h, const RECT *r, DWORD inside, DWORD outside,
                     DWORD *first_bad)
{
    DDSURFACEDESC2 sd;
    DWORD x, y, bad = 0, mask = bpp == 16 ? 0xFFFF : 0x00FFFFFF;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface7_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) return w * h;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            BOOL in = r && (LONG)x >= r->left && (LONG)x < r->right && (LONG)y >= r->top && (LONG)y < r->bottom;
            DWORD got = pixel(&sd, bpp, x, y) & mask, want = in ? inside : outside;
            if (got != want) {
                if (!bad && first_bad) *first_bad = (x << 24) | (y << 16) | (got & 0xFFFF);
                bad++;
            }
        }
    IDirectDrawSurface7_Unlock(s, NULL);
    return bad;
}

static void targets_and_clears(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, const DDPIXELFORMAT *pf, const char *what)
{
    const DWORD w = 70, h = 45, ca = 0xFF4080C0, cb = 0x00FF0080, cc = 0x0011EE77;
    D3DRECT r1, r2;
    RECT rr1 = { 10, 5, 31, 22 }, rr2 = { 40, 30, 60, 41 };
    LPDIRECTDRAWSURFACE7 rt, z, copy;
    LPDIRECT3DDEVICE7 dev = NULL;
    DDPIXELFORMAT zpf;
    DDSURFACEDESC2 sd;
    HRESULT hr;
    DWORD bpp, bad, fb = 0, x, y;

    r1.x1 = 10; r1.y1 = 5; r1.x2 = 31; r1.y2 = 22;
    r2.x1 = 40; r2.y1 = 30; r2.x2 = 60; r2.y2 = 41;
    rt = surface(dd, w, h, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, pf, &hr);
    if (!rt) { say("SKIP %s: render target not created (%08lx)", what, hr); return; }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    IDirectDrawSurface7_GetSurfaceDesc(rt, &sd);
    bpp = sd.ddpfPixelFormat.dwRGBBitCount;
    ZeroMemory(&zpf, sizeof zpf);
    zpf.dwSize = sizeof zpf;
    zpf.dwFlags = DDPF_ZBUFFER;
    zpf.dwZBufferBitDepth = 16;
    zpf.dwZBitMask = 0xFFFF;
    z = surface(dd, w, h, DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY, &zpf, &hr);
    check(z != NULL, "%s: Z buffer created (%08lx)", what, hr);
    if (z) {
        hr = IDirectDrawSurface7_AddAttachedSurface(rt, z);
        check(SUCCEEDED(hr), "%s: Z attached (%08lx)", what, hr);
    }
    hr = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, rt, &dev);
    if (FAILED(hr)) {
        if (pf) say("SKIP %s: no HAL device on this target (%08lx)", what, hr);
        else check(FALSE, "%s: HAL device created (%08lx)", what, hr);
        goto out;
    }
    check(TRUE, "%s: HAL device on a %lux%lu target, %lu bpp", what, w, h, bpp);

    hr = IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, ca, 1.0f, 0);
    check(SUCCEEDED(hr), "%s: Clear colour and Z (%08lx)", what, hr);
    bad = compare(rt, bpp, w, h, NULL, 0, pack(ca, bpp), &fb);
    check(!bad, "%s: whole clear: %lu of %lu pixels wrong (first at %lu,%lu: %04lx)", what, bad, w * h, fb >> 24,
          (fb >> 16) & 0xFF, fb & 0xFFFF);
    hr = IDirect3DDevice7_Clear(dev, 1, &r1, D3DCLEAR_TARGET, cb, 1.0f, 0);
    bad = compare(rt, bpp, w, h, &rr1, pack(cb, bpp), pack(ca, bpp), &fb);
    check(SUCCEEDED(hr) && !bad, "%s: clear of (10,5)-(31,22): %lu pixels wrong (first at %lu,%lu: %04lx)", what,
          bad, fb >> 24, (fb >> 16) & 0xFF, fb & 0xFFFF);

    /* the target copied by Blt shows the same */
    copy = surface(dd, w, h, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY, pf, &hr);
    if (copy) {
        hr = IDirectDrawSurface7_Blt(copy, NULL, rt, NULL, DDBLT_WAIT, NULL);
        bad = compare(copy, bpp, w, h, &rr1, pack(cb, bpp), pack(ca, bpp), &fb);
        check(SUCCEEDED(hr) && !bad, "%s: Blt of the target: %lu pixels wrong", what, bad);
        IDirectDrawSurface7_Release(copy);
    }

    /* CPU writes survive a clear elsewhere */
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (SUCCEEDED(IDirectDrawSurface7_Lock(rt, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) {
        for (y = 0; y < 4; y++)
            for (x = 0; x < w; x++) {
                BYTE *p = (BYTE *)sd.lpSurface + y * sd.lPitch + x * (bpp / 8);
                if (bpp == 16) *(WORD *)p = (WORD)pack(cc, 16);
                else *(DWORD *)p = cc;
            }
        IDirectDrawSurface7_Unlock(rt, NULL);
        hr = IDirect3DDevice7_Clear(dev, 1, &r2, D3DCLEAR_TARGET, cb, 1.0f, 0);
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        bad = 0;
        if (SUCCEEDED(IDirectDrawSurface7_Lock(rt, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
            DWORD mask = bpp == 16 ? 0xFFFF : 0x00FFFFFF;
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++) {
                    BOOL in1 = (LONG)x >= rr1.left && (LONG)x < rr1.right && (LONG)y >= rr1.top && (LONG)y < rr1.bottom;
                    BOOL in2 = (LONG)x >= rr2.left && (LONG)x < rr2.right && (LONG)y >= rr2.top && (LONG)y < rr2.bottom;
                    DWORD want = y < 4 ? pack(cc, bpp) : (in1 || in2) ? pack(cb, bpp) : pack(ca, bpp);
                    if ((pixel(&sd, bpp, x, y) & mask) != want) bad++;
                }
            IDirectDrawSurface7_Unlock(rt, NULL);
        } else {
            bad = w * h;
        }
        check(SUCCEEDED(hr) && !bad, "%s: CPU-written rows kept by a later clear: %lu pixels wrong", what, bad);
    }
    IDirect3DDevice7_Release(dev);
out:
    if (z) IDirectDrawSurface7_Release(z);
    IDirectDrawSurface7_Release(rt);
}

/* ------------------------------------------------------------- D2 scenes */

typedef struct { float x, y, z, rhw; DWORD c, s; } TLV;   /* XYZRHW | DIFFUSE | SPECULAR */
#define TLV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR)

/* scene vertices are moved off the pixel grid, so that no edge passes
 * through a pixel centre: the RGB software device does not follow the
 * top-left rule there (the fill rule has its own exact check below) */
static float off_x = 0.1f, off_y = 0.17f;

static TLV tv(float x, float y, float z, DWORD c)
{
    TLV v;
    v.x = x + off_x; v.y = y + off_y; v.z = z; v.rhw = 1.0f; v.c = c; v.s = 0;
    return v;
}

static void base_state(LPDIRECT3DDEVICE7 d)
{
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_LIGHTING, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DITHERENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SPECULARENABLE, FALSE);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
}

static void tri(LPDIRECT3DDEVICE7 d, TLV a, TLV b, TLV c)
{
    TLV v[3];
    v[0] = a; v[1] = b; v[2] = c;
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLELIST, TLV_FVF, v, 3, 0);
}

static void scene_cull(LPDIRECT3DDEVICE7 d, DWORD mode)
{
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_CULLMODE, mode);
    /* clockwise on screen (y down) on the left, counter-clockwise on the right */
    tri(d, tv(4, 4, 0.5f, 0xFFFF0000), tv(30, 6, 0.5f, 0xFFFF0000), tv(8, 40, 0.5f, 0xFFFF0000));
    tri(d, tv(40, 4, 0.5f, 0xFF00FF00), tv(44, 40, 0.5f, 0xFF00FF00), tv(66, 6, 0.5f, 0xFF00FF00));
}
static void scene_cull_none(LPDIRECT3DDEVICE7 d) { scene_cull(d, D3DCULL_NONE); }
static void scene_cull_ccw(LPDIRECT3DDEVICE7 d) { scene_cull(d, D3DCULL_CCW); }
static void scene_cull_cw(LPDIRECT3DDEVICE7 d) { scene_cull(d, D3DCULL_CW); }

static void scene_gouraud(LPDIRECT3DDEVICE7 d)
{
    base_state(d);
    tri(d, tv(2, 2, 0.5f, 0xFFFF0000), tv(67, 10, 0.5f, 0xFF00FF00), tv(20, 43, 0.5f, 0xFF0000FF));
}

static void scene_flat(LPDIRECT3DDEVICE7 d)
{
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT);
    tri(d, tv(2, 2, 0.5f, 0xFF20C040), tv(67, 10, 0.5f, 0xFF00FF00), tv(20, 43, 0.5f, 0xFF0000FF));
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD);
}

/* D3DSHADE_FLAT on triangles whose vertices have different rhw: the first
 * vertex's colour over the whole triangle, whatever the pixel's w. The
 * 3D class's SHADE_MODEL FLAT held the colour interpolant at c / w of that
 * vertex and the pixel program's perspective multiply made c w_pixel /
 * w_vertex of it: Sega Bass Fishing's water strips brighter and darker by
 * triangle (2026-11-17, docs/hw/3d.md); the HAL's pixel programs take
 * flat inputs since */
static void scene_flat_w(LPDIRECT3DDEVICE7 d)
{
    TLV v[6];
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT);
    v[0] = tv(2, 2, 0.5f, 0xFF20C040); v[0].rhw = 1.0f;
    v[1] = tv(67, 10, 0.5f, 0xFF00FF00); v[1].rhw = 0.25f;
    v[2] = tv(20, 43, 0.5f, 0xFF0000FF); v[2].rhw = 0.05f;
    v[3] = tv(66, 14, 0.5f, 0xFF806020); v[3].rhw = 0.02f;
    v[4] = tv(66, 46, 0.5f, 0xFFFFFFFF); v[4].rhw = 1.0f;
    v[5] = tv(24, 46, 0.5f, 0xFFFFFFFF); v[5].rhw = 0.3f;
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLELIST, TLV_FVF, v, 6, 0);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD);
}

/* edges on pixel centres and between them: a fan of thin triangles
 * sharing edges, and a quad split along its diagonal */
static void scene_fill(LPDIRECT3DDEVICE7 d)
{
    DWORD i;
    base_state(d);
    for (i = 0; i < 8; i++) {
        float a = 3.0f + (float)i * 4.0f, b = a + 4.0f;
        DWORD c = 0xFF000000 | (i * 0x1F3D7B);
        tri(d, tv(35, 22, 0.5f, c), tv(a, 2, 0.5f, c), tv(b, 2, 0.5f, c));
        tri(d, tv(35, 22, 0.5f, c ^ 0x00FFFFFF), tv(b + 30, 42, 0.5f, c ^ 0x00FFFFFF), tv(a + 30, 42, 0.5f, c ^ 0x00FFFFFF));
    }
    tri(d, tv(2.5f, 30.5f, 0.5f, 0xFFFFFF00), tv(20.5f, 30.5f, 0.5f, 0xFFFFFF00), tv(2.5f, 43.5f, 0.5f, 0xFFFFFF00));
    tri(d, tv(20.5f, 30.5f, 0.5f, 0xFF00FFFF), tv(20.5f, 43.5f, 0.5f, 0xFF00FFFF), tv(2.5f, 43.5f, 0.5f, 0xFF00FFFF));
}

static void scene_depth(LPDIRECT3DDEVICE7 d)
{
    float ox = off_x, oy = off_y;
    off_x = 9.0f / 64.0f;               /* every pixel centre >= 0.007 pixels from an edge (searched) */
    off_y = 2.0f / 64.0f;
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    /* far red, then near green over part of it, then a sloped blue through both */
    tri(d, tv(2, 2, 0.8f, 0xFFFF0000), tv(60, 4, 0.8f, 0xFFFF0000), tv(10, 40, 0.8f, 0xFFFF0000));
    tri(d, tv(20, 10, 0.3f, 0xFF00FF00), tv(66, 12, 0.3f, 0xFF00FF00), tv(30, 43, 0.3f, 0xFF00FF00));
    /* sloped through both; no pixel centre within a hair of its edges (the
     * G92 snaps vertices to 1/256 pixel, the RGB device has its own fixed
     * point: (4,30) put pixel (18,28) 1e-4 inside the edge) and its depth
     * never within 1/65536 of theirs (16-bit Z there, Z32F here) */
    tri(d, tv(4, 31, 0.05f, 0xFF0000FF), tv(68, 20, 0.97f, 0xFF0000FF), tv(50, 44, 0.52f, 0xFF0000FF));
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, FALSE);
    off_x = ox;
    off_y = oy;
}

static void scene_blend(LPDIRECT3DDEVICE7 d)
{
    base_state(d);
    tri(d, tv(2, 2, 0.5f, 0xFFFF0000), tv(60, 4, 0.5f, 0xFF0000FF), tv(10, 40, 0.5f, 0xFF00FF00));
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
    tri(d, tv(20, 10, 0.5f, 0x80FFFFFF), tv(66, 12, 0.5f, 0x40FFFF00), tv(30, 43, 0.5f, 0xC000FFFF));
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SRCBLEND, D3DBLEND_ONE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DESTBLEND, D3DBLEND_ONE);
    tri(d, tv(40, 2, 0.5f, 0xFF202020), tv(68, 30, 0.5f, 0xFF404040), tv(44, 30, 0.5f, 0xFF606060));
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
}

/* constant alphas just below, at and above the reference, per function */
static void scene_alphatest(LPDIRECT3DDEVICE7 d)
{
    static const DWORD fn[8] = { D3DCMP_GREATEREQUAL, D3DCMP_LESS, D3DCMP_EQUAL, D3DCMP_NOTEQUAL,
                                 D3DCMP_NEVER, D3DCMP_LESSEQUAL, D3DCMP_GREATER, D3DCMP_ALWAYS };
    static const DWORD a[3] = { 0x7F, 0x80, 0x81 };
    DWORD i, k;
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHATESTENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHAREF, 0x80);
    for (i = 0; i < 8; i++) {
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHAFUNC, fn[i]);
        for (k = 0; k < 3; k++) {
            float x = 2.0f + (float)k * 22.0f, y = 1.0f + (float)i * 5.0f;
            DWORD c = a[k] << 24 | 0x00FF8040;
            tri(d, tv(x, y, 0.5f, c), tv(x + 20, y, 0.5f, c), tv(x, y + 4, 0.5f, c));
        }
    }
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHATESTENABLE, FALSE);
}

static void scene_prims(LPDIRECT3DDEVICE7 d)
{
    TLV v[8];
    WORD idx[6] = { 0, 1, 2, 2, 1, 3 };
    base_state(d);
    v[0] = tv(2, 2, 0.5f, 0xFFFF0000); v[1] = tv(20, 2, 0.5f, 0xFF00FF00);
    v[2] = tv(2, 18, 0.5f, 0xFF0000FF); v[3] = tv(22, 20, 0.5f, 0xFFFFFFFF);
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, TLV_FVF, v, 4, 0);
    v[0] = tv(45, 12, 0.5f, 0xFF808080); v[1] = tv(45, 2, 0.5f, 0xFFFF0000); v[2] = tv(58, 6, 0.5f, 0xFF00FF00);
    v[3] = tv(60, 18, 0.5f, 0xFF0000FF); v[4] = tv(48, 24, 0.5f, 0xFFFFFF00); v[5] = tv(34, 16, 0.5f, 0xFF00FFFF);
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLEFAN, TLV_FVF, v, 6, 0);
    v[0] = tv(4, 26, 0.5f, 0xFFFF00FF); v[1] = tv(24, 26, 0.5f, 0xFF00FF00);
    v[2] = tv(4, 42, 0.5f, 0xFF0000FF); v[3] = tv(26, 44, 0.5f, 0xFFFFFFFF);
    IDirect3DDevice7_DrawIndexedPrimitive(d, D3DPT_TRIANGLELIST, TLV_FVF, v, 4, idx, 6, 0);
}

static void scene_lines(LPDIRECT3DDEVICE7 d)
{
    TLV v[4];
    base_state(d);
    v[0] = tv(30.5f, 30.5f, 0.5f, 0xFFFFFFFF); v[1] = tv(68.5f, 33.5f, 0.5f, 0xFFFFFFFF);
    v[2] = tv(30.5f, 40.5f, 0.5f, 0xFFFF8000); v[3] = tv(50.5f, 44.5f, 0.5f, 0xFFFF8000);
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_LINELIST, TLV_FVF, v, 4, 0);
}

static void scene_points(LPDIRECT3DDEVICE7 d)
{
    TLV v[3];
    base_state(d);
    v[0] = tv(60, 40, 0.5f, 0xFFFFFFFF); v[1] = tv(62, 42, 0.5f, 0xFF00FF00); v[2] = tv(10, 8, 0.5f, 0xFFFF0000);
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_POINTLIST, TLV_FVF, v, 3, 0);
}

/* stencil: REPLACE where a triangle passes, EQUAL / NOTEQUAL tests, a
 * z-fail INCRSAT, a read mask, DECR wrapping below 0 and a write mask */
static void sten(LPDIRECT3DDEVICE7 d, DWORD func, DWORD ref, DWORD pass, DWORD zfail, DWORD mask, DWORD wmask)
{
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_STENCILENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_STENCILFUNC, func);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_STENCILREF, ref);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_STENCILPASS, pass);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_STENCILZFAIL, zfail);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_STENCILFAIL, D3DSTENCILOP_KEEP);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_STENCILMASK, mask);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_STENCILWRITEMASK, wmask);
}

static void scene_stencil(LPDIRECT3DDEVICE7 d)
{
    float ox = off_x, oy = off_y;
    off_x = 18.0f / 64.0f;              /* every pixel centre >= 0.014 pixels from an edge (searched) */
    off_y = 2.0f / 64.0f;
    base_state(d);
    /* 1 where the first triangle is (drawn red) */
    sten(d, D3DCMP_ALWAYS, 1, D3DSTENCILOP_REPLACE, D3DSTENCILOP_KEEP, 0xFF, 0xFF);
    tri(d, tv(2, 2, 0.5f, 0xFFFF0000), tv(40, 4, 0.5f, 0xFFFF0000), tv(6, 40, 0.5f, 0xFFFF0000));
    /* green where it is 1, inside a bigger triangle that increments everywhere it passes */
    sten(d, D3DCMP_EQUAL, 1, D3DSTENCILOP_INCRSAT, D3DSTENCILOP_KEEP, 0xFF, 0xFF);
    tri(d, tv(0, 0, 0.5f, 0xFF00FF00), tv(66, 0, 0.5f, 0xFF00FF00), tv(0, 44, 0.5f, 0xFF00FF00));
    /* a near quad in Z only, then a far one whose z-fails increment */
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_STENCILENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);     /* Z only: 0 x src + 1 x dst */
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SRCBLEND, D3DBLEND_ZERO);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DESTBLEND, D3DBLEND_ONE);
    tri(d, tv(30, 10, 0.2f, 0xFFFFFFFF), tv(68, 12, 0.2f, 0xFFFFFFFF), tv(40, 44, 0.2f, 0xFFFFFFFF));
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    sten(d, D3DCMP_ALWAYS, 0, D3DSTENCILOP_KEEP, D3DSTENCILOP_INCRSAT, 0xFF, 0xFF);
    tri(d, tv(20, 20, 0.8f, 0xFF0000FF), tv(68, 22, 0.8f, 0xFF0000FF), tv(30, 44, 0.8f, 0xFF0000FF));
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, FALSE);
    /* yellow where the low bits are 1 (read mask 0x0F, ref 0x31) */
    sten(d, D3DCMP_EQUAL, 0x31, D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP, 0x0F, 0xFF);
    tri(d, tv(0, 0, 0.5f, 0xFFFFFF00), tv(68, 0, 0.5f, 0xFFFFFF00), tv(68, 44, 0.5f, 0xFFFFFF00));
    /* where it is 0: DECR wraps to 255 (written through mask 0xF0: 0xF0), then magenta where 0xF0 */
    sten(d, D3DCMP_EQUAL, 0, D3DSTENCILOP_DECR, D3DSTENCILOP_KEEP, 0xFF, 0xF0);
    tri(d, tv(44, 2, 0.5f, 0x00000000), tv(68, 2, 0.5f, 0x00000000), tv(68, 30, 0.5f, 0x00000000));
    sten(d, D3DCMP_EQUAL, 0xF0, D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP, 0xFF, 0xFF);
    tri(d, tv(0, 0, 0.5f, 0xFFFF00FF), tv(68, 0, 0.5f, 0xFFFF00FF), tv(68, 44, 0.5f, 0xFFFF00FF));
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_STENCILENABLE, FALSE);
    off_x = ox;
    off_y = oy;
}

static void scene_specular(LPDIRECT3DDEVICE7 d)
{
    TLV a = tv(2, 2, 0.5f, 0xFF402010), b = tv(67, 10, 0.5f, 0xFF102040), c = tv(20, 43, 0.5f, 0xFF204010);
    base_state(d);
    a.s = 0xFF800000; b.s = 0xFF008000; c.s = 0xFF000080;
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SPECULARENABLE, TRUE);
    tri(d, a, b, c);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SPECULARENABLE, FALSE);
}

typedef void (*SCENE)(LPDIRECT3DDEVICE7);

/* textures of the scene being rendered: made for the device's memory
 * type, released after the device */
static LPDIRECTDRAW7 g_dd;
static DWORD g_mem;
static LPDIRECTDRAWSURFACE7 g_tex[16];
static BOOL g_managed;                  /* textures DDSCAPS2_TEXTUREMANAGE (the runtime places them) */
static BOOL g_ckey_on;                  /* texture_in: with a source colour key (DDSD_CKSRCBLT) ... */
static DWORD g_ckey;                    /* ... of this pixel value (low = high) */
static DWORD g_ntex;

static void release_textures(void)
{
    while (g_ntex) {
        LPDIRECTDRAWSURFACE7 t = g_tex[--g_ntex];
        IDirectDrawSurface7_Release(t);
    }
}

/* the scene on a device of the given type into a w x h target of format pf */
static BOOL render(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, REFCLSID type, DWORD mem, const DDPIXELFORMAT *pf, DWORD w,
                   DWORD h, SCENE scene, LPDIRECTDRAWSURFACE7 *out)
{
    LPDIRECTDRAWSURFACE7 rt, z;
    LPDIRECT3DDEVICE7 dev = NULL;
    DDPIXELFORMAT zpf;
    HRESULT hr;
    *out = NULL;
    g_dd = dd;
    g_mem = mem;
    rt = surface(dd, w, h, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | mem, pf, &hr);
    if (!rt) return FALSE;
    ZeroMemory(&zpf, sizeof zpf);
    zpf.dwSize = sizeof zpf;
    zpf.dwFlags = DDPF_ZBUFFER;
    zpf.dwZBufferBitDepth = 16;
    zpf.dwZBitMask = 0xFFFF;
    if (g_z24 && (mem & DDSCAPS_VIDEOMEMORY)) {     /* the HAL; the software devices have no Z24X8 and
                                                     * compare in Z16 (the scenes need no more) */
        zpf.dwZBufferBitDepth = 32;
        zpf.dwZBitMask = 0x00FFFFFF;
    }
    if (g_stencil) {
        zpf.dwFlags |= DDPF_STENCILBUFFER;
        zpf.dwZBufferBitDepth = 32;
        zpf.dwStencilBitDepth = 8;
        zpf.dwZBitMask = 0xFFFFFF00;
        zpf.dwStencilBitMask = 0x000000FF;
    }
    z = surface(dd, w, h, DDSCAPS_ZBUFFER | mem, &zpf, &hr);
    if (z) IDirectDrawSurface7_AddAttachedSurface(rt, z);
    if (FAILED(IDirect3D7_CreateDevice(d3d, type, rt, &dev))) {
        if (z) IDirectDrawSurface7_Release(z);
        IDirectDrawSurface7_Release(rt);
        return FALSE;
    }
    if (g_stencil && !z) {              /* no stencil buffer on this device: nothing to compare */
        IDirect3DDevice7_Release(dev);
        IDirectDrawSurface7_Release(rt);
        return FALSE;
    }
    IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | (g_stencil ? D3DCLEAR_STENCIL : 0),
                           0xFF101010, 1.0f, 0);
    IDirect3DDevice7_BeginScene(dev);
    scene(dev);
    IDirect3DDevice7_EndScene(dev);
    IDirect3DDevice7_Release(dev);
    release_textures();
    if (z) IDirectDrawSurface7_Release(z);
    *out = rt;
    return TRUE;
}

static BOOL soft_check;                 /* a known gap: report, do not count */

static const char *phase = "D2";
static const GUID *g_hal = &IID_IDirect3DHALDevice;     /* the HAL device scenes run on (D4: T&L HAL) */
static BOOL g_ref_hal;                  /* D4: compare with the HAL device, where the runtime does T&L */

static void compare_scene(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, SCENE scene, const char *name, DWORD tol)
{
    const DWORD w = 70, h = 45;
    LPDIRECTDRAWSURFACE7 a, b;
    DDSURFACEDESC2 sa, sb;
    DDPIXELFORMAT pf;
    DWORD x, y, cover = 0, color = 0, worst = 0, nshow = 0, drawn = 0;
    char where[200];
    const char *ref;
    ZeroMemory(&pf, sizeof pf);
    pf.dwSize = sizeof pf;
    pf.dwFlags = DDPF_RGB;
    pf.dwRGBBitCount = 32;
    pf.dwRBitMask = 0x00FF0000;
    pf.dwGBitMask = 0x0000FF00;
    pf.dwBBitMask = 0x000000FF;
    if (!render(dd, d3d, g_hal, DDSCAPS_VIDEOMEMORY, NULL, w, h, scene, &a)) {
        check(FALSE, "%s %s: HAL device", phase, name);
        return;
    }
    /* the reference rasterizer when it is enabled (the SDK's
     * enablerefrast.reg), else the RGB software device, which is not
     * exact on edges through pixel centres */
    if (g_ref_hal) {
        if (!render(dd, d3d, &IID_IDirect3DHALDevice, DDSCAPS_VIDEOMEMORY, NULL, w, h, scene, &b)) {
            check(FALSE, "%s %s: HAL device with the runtime's T&L", phase, name);
            IDirectDrawSurface7_Release(a);
            return;
        }
        ref = "software T&L";
    } else if (render(dd, d3d, &IID_IDirect3DRefDevice, DDSCAPS_SYSTEMMEMORY, &pf, w, h, scene, &b)) {
        ref = "reference";
    } else if (render(dd, d3d, &IID_IDirect3DRGBDevice, DDSCAPS_SYSTEMMEMORY, &pf, w, h, scene, &b)) {
        ref = "RGB";
    } else {
        say("SKIP %s %s: no software device to compare with", phase, name);
        IDirectDrawSurface7_Release(a);
        return;
    }
    where[0] = 0;
    ZeroMemory(&sa, sizeof sa);
    sa.dwSize = sizeof sa;
    ZeroMemory(&sb, sizeof sb);
    sb.dwSize = sizeof sb;
    if (SUCCEEDED(IDirectDrawSurface7_Lock(a, NULL, &sa, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        if (SUCCEEDED(IDirectDrawSurface7_Lock(b, NULL, &sb, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++) {
                    DWORD pa = pixel(&sa, 32, x, y) & 0xFFFFFF, pb = pixel(&sb, 32, x, y) & 0xFFFFFF, k, d = 0;
                    BOOL ca = pa != 0x101010, cb = pb != 0x101010;
                    for (k = 0; k < 24; k += 8) {
                        DWORD u = (pa >> k) & 0xFF, v = (pb >> k) & 0xFF, dd_ = u > v ? u - v : v - u;
                        if (dd_ > d) d = dd_;
                    }
                    drawn += ca;
                    if (ca != cb) cover++;
                    else if (d > tol) color++;
                    if (d > worst) worst = d;
                    if ((ca != cb || d > tol) && nshow < 3) {
                        wsprintfA(where + lstrlenA(where), " (%lu,%lu) %06lx/%06lx", x, y, pa, pb);
                        nshow++;
                    }
                }
            IDirectDrawSurface7_Unlock(b, NULL);
        }
        IDirectDrawSurface7_Unlock(a, NULL);
    }
    if (soft_check && (cover || color))
        say("NOTE %s %s vs %s (known gap): %lu pixels covered on one device only, %lu differ by more than %lu%s%s", phase,
            name, ref, cover, color, tol, nshow ? "; HAL/ref at" : "", where);
    else
        check(!cover && !color && drawn, "%s %s vs %s: %lu pixels covered on one device only, %lu differ by more than "
              "%lu (worst %lu, %lu drawn)%s%s", phase, name, ref, cover, color, tol, worst, drawn,
              nshow ? "; HAL/ref at" : "", where);
    IDirectDrawSurface7_Release(a);
    IDirectDrawSurface7_Release(b);
}

/* The top-left rule, exactly: triangles with integer vertices (edges
 * through pixel centres) drawn white on the HAL device, against a CPU
 * rasterizer: a pixel centre on an edge counts as if the sample were at
 * (x + e, y + e^2) for an infinitesimal e, which includes left edges
 * (the triangle to the right) and top edges (horizontal, triangle below),
 * as D3D's rule says. */
static const int fill_tris[][6] = {
    { 2, 2, 20, 2, 2, 20 }, { 20, 2, 20, 20, 2, 20 },        /* a square split along its diagonal */
    { 24, 2, 40, 10, 24, 18 }, { 24, 18, 40, 10, 44, 26 },   /* shared slanted edge */
    { 46, 2, 66, 2, 56, 12 }, { 46, 2, 56, 12, 46, 22 },     /* horizontal top edge, vertical left edge */
    { 56, 12, 66, 2, 66, 22 }, { 46, 22, 56, 12, 66, 22 },   /* vertical right edge, horizontal bottom edge */
    { 3, 24, 9, 43, 19, 30 }, { 22, 26, 22, 26, 30, 40 },    /* a thin one; a degenerate one */
    { 32, 28, 60, 30, 34, 44 }, { 60, 30, 64, 44, 34, 44 }
};

static void scene_fillexact(LPDIRECT3DDEVICE7 d)
{
    DWORD i;
    base_state(d);
    for (i = 0; i < sizeof fill_tris / sizeof fill_tris[0]; i++) {
        const int *t = fill_tris[i];
        tri(d, tv((float)t[0], (float)t[1], 0.5f, 0xFFFFFFFF), tv((float)t[2], (float)t[3], 0.5f, 0xFFFFFFFF),
            tv((float)t[4], (float)t[5], 0.5f, 0xFFFFFFFF));
    }
}

static BOOL covered(const int *t, int x, int y)
{
    long area = (long)(t[2] - t[0]) * (t[5] - t[1]) - (long)(t[3] - t[1]) * (t[4] - t[0]);
    int k;
    if (!area) return FALSE;
    for (k = 0; k < 3; k++) {
        int ax = t[2 * k], ay = t[2 * k + 1], bx = t[(2 * k + 2) % 6], by = t[(2 * k + 3) % 6];
        long e = (long)(bx - ax) * (y - ay) - (long)(by - ay) * (x - ax), dx = -(long)(by - ay), dy = bx - ax;
        if (area < 0) { e = -e; dx = -dx; dy = -dy; }
        if (e < 0 || (e == 0 && !(dx > 0 || (dx == 0 && dy > 0)))) return FALSE;
    }
    return TRUE;
}

static void fill_exact(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    const DWORD w = 70, h = 45;
    LPDIRECTDRAWSURFACE7 a;
    DDSURFACEDESC2 sa;
    DWORD x, y, bad = 0, nshow = 0, i, inside = 0;
    char where[200];
    where[0] = 0;
    off_x = off_y = 0.0f;
    if (!render(dd, d3d, &IID_IDirect3DHALDevice, DDSCAPS_VIDEOMEMORY, NULL, w, h, scene_fillexact, &a)) {
        off_x = 0.1f;
        off_y = 0.17f;
        check(FALSE, "D2 fill rule (exact): HAL device");
        return;
    }
    off_x = 0.1f;
    off_y = 0.17f;
    ZeroMemory(&sa, sizeof sa);
    sa.dwSize = sizeof sa;
    if (SUCCEEDED(IDirectDrawSurface7_Lock(a, NULL, &sa, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                BOOL want = FALSE, got = (pixel(&sa, 32, x, y) & 0xFFFFFF) == 0xFFFFFF;
                for (i = 0; i < sizeof fill_tris / sizeof fill_tris[0]; i++)
                    if (covered(fill_tris[i], (int)x, (int)y)) want = TRUE;
                inside += want;
                if (want != got) {
                    bad++;
                    if (nshow++ < 4) wsprintfA(where + lstrlenA(where), " (%lu,%lu) %s", x, y, got ? "drawn" : "missing");
                }
            }
        IDirectDrawSurface7_Unlock(a, NULL);
    } else {
        bad = w * h;
    }
    check(!bad, "D2 fill rule (exact, top-left): %lu of %lu pixels against the CPU's %lu covered%s", bad, w * h, inside,
          where);
    IDirectDrawSurface7_Release(a);
}

/* an axis-aligned rectangle: its edges stay off_x/off_y away from pixel centres */
/* XYZRHW depths outside [0, 1] and at the far plane (hal32/design.md 14,
 * "Depths outside [0, 1] and the far plane"), over a Z buffer cleared to
 * 1.0: a green quad a row, ZWRITEENABLE off. Direct3D clamps such depths
 * to [0, 1] on a device without D3DPMISCCAPS_CLIPTLVERTS (Wine's d3d8
 * depth_clamp_test, recorded on Windows), so every row shows but the
 * fifth: z 1.0 under LESSEQUAL and EQUAL, 1 ulp above 1.0 and 1.2 under
 * LESSEQUAL, 1.2 under LESS (hidden: it lies at 1.0), 0.0 under EQUAL
 * over a red quad written at -0.1, 1.0 at rhw 0.3, and a quad whose
 * depth runs from -0.5 to 1.5 across the row under ALWAYS. Rows of 4
 * pixels from y 2, 5 apart, x 2 to 67. The legacy interfaces draw it as
 * lscene_farplane, DX7 as scene_farplane, judged without the runtime's
 * clipping (D3DDP_DONOTCLIP, CLIPPING FALSE). With it the runtime of
 * DirectX 7 and before drops every row at or beyond 1.0 or below 0 and
 * cuts the last one at 0 and 1 before the HAL sees them: that run is
 * reported (fp_note), not counted. */
#define FP_ROWS 8
static const struct { float zl, zr, rhw; DWORD func; } fp_row[FP_ROWS] = {
    { 1.0f, 1.0f, 1.0f, D3DCMP_LESSEQUAL }, { 1.0f, 1.0f, 1.0f, D3DCMP_EQUAL },
    { 1.00000012f, 1.00000012f, 1.0f, D3DCMP_LESSEQUAL }, { 1.2f, 1.2f, 1.0f, D3DCMP_LESSEQUAL },
    { 1.2f, 1.2f, 1.0f, D3DCMP_LESS }, { 0.0f, 0.0f, 1.0f, D3DCMP_EQUAL },
    { 1.0f, 1.0f, 0.3f, D3DCMP_LESSEQUAL }, { -0.5f, 1.5f, 1.0f, D3DCMP_ALWAYS }
};
#define FP_PRE_ROW 5                    /* the row drawn over a red quad written at -0.1 */
static DWORD fp_flags;                  /* the DrawPrimitive flags: 0 or D3DDP_DONOTCLIP */
static DWORD fp_bad[FP_ROWS];           /* the pixels of each row that differ, from the last check */
static BOOL fp_note;                    /* the check only reported, not counted: what the runtime's own clipping
                                         * leaves of the rows */

static DWORD want_farplane(DWORD x, DWORD y)
{
    DWORD r = (y - 2) / 5;
    if (x < 2 || x >= 68 || y < 2 || (y - 2) % 5 >= 4 || r >= FP_ROWS) return 0x101010;
    return r == 4 ? 0x101010 : 0x00FF00;
}

/* the rows that failed the last check of the scene, by their number */
static void fp_report(void)
{
    char line[160];
    DWORD r;
    line[0] = 0;
    for (r = 0; r < FP_ROWS; r++) {
        wsprintfA(line + lstrlenA(line), " %lu", fp_bad[r]);
        fp_bad[r] = 0;
    }
    say("  far-plane rows, pixels wrong of 264 each:%s", line);
}

static void rect(LPDIRECT3DDEVICE7 d, float x0, float y0, float x1, float y1, float z, DWORD c)
{
    tri(d, tv(x0, y0, z, c), tv(x1, y0, z, c), tv(x0, y1, z, c));
    tri(d, tv(x1, y0, z, c), tv(x1, y1, z, c), tv(x0, y1, z, c));
}

/* every Z function: a far, an equal and a near rectangle against what is
 * there (a red one at 0.5, the cleared 1.0 elsewhere) */
static DWORD g_zfunc;
static void scene_zfunc(LPDIRECT3DDEVICE7 d)
{
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
    rect(d, 4, 4, 40, 40, 0.5f, 0xFFFF0000);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, g_zfunc);
    rect(d, 20, 2, 66, 14, 0.25f, 0xFF00FF00);     /* nearer than red and than the clear */
    rect(d, 10, 18, 60, 28, 0.5f, 0xFF0000FF);     /* equal to red, nearer than the clear */
    rect(d, 2, 32, 68, 43, 0.75f, 0xFFFFFF00);     /* farther than red, nearer than the clear */
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, FALSE);
}

static void fp_quad7(LPDIRECT3DDEVICE7 d, DWORD r, float zl, float zr, float rhw, DWORD c)
{
    TLV v[4];
    DWORD i;
    for (i = 0; i < 4; i++) {
        v[i].x = (i & 1) ? 67.5f : 1.5f;
        v[i].y = (float)(1.5 + 5.0 * r) + ((i & 2) ? 4.0f : 0.0f);
        v[i].z = (i & 1) ? zr : zl;
        v[i].rhw = rhw;
        v[i].c = c;
        v[i].s = 0;
    }
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, TLV_FVF, v, 4, 0);
}

static void scene_farplane(LPDIRECT3DDEVICE7 d)
{
    DWORD r;
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_CLIPPING, fp_flags ? FALSE : TRUE);
    for (r = 0; r < FP_ROWS; r++) {
        if (r == FP_PRE_ROW) {
            IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
            IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
            fp_quad7(d, r, -0.1f, -0.1f, 1.0f, 0xFFFF0000);
        }
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, FALSE);
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, fp_row[r].func);
        fp_quad7(d, r, fp_row[r].zl, fp_row[r].zr, fp_row[r].rhw, 0xFF00FF00);
    }
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_CLIPPING, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, FALSE);
}

/* a blend factor pair over a background of varied colour: a gradient in
 * colour and alpha drawn with SRCBLEND/DESTBLEND = g_src/g_dst */
static DWORD g_src, g_dst;
static void scene_blendfactor(LPDIRECT3DDEVICE7 d)
{
    base_state(d);
    rect(d, 0, 0, 35, 44, 0.5f, 0xFFC04020);
    rect(d, 35, 0, 70, 44, 0.5f, 0xFF2080E0);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SRCBLEND, g_src);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DESTBLEND, g_dst);
    tri(d, tv(2, 2, 0.5f, 0x20FF0000), tv(68, 4, 0.5f, 0xE000FF00), tv(10, 42, 0.5f, 0x8040A0FF));
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
}

/* a stencil op on 0xFF (left) and 0x00 (right), then a colour per result */
static DWORD g_sop;
static void scene_stencil_op(LPDIRECT3DDEVICE7 d)
{
    static const DWORD ref[5] = { 0x00, 0x01, 0xFE, 0xFF, 0x80 };
    static const DWORD col[5] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00, 0xFFFF00FF };
    DWORD i;
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);     /* stencil only */
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SRCBLEND, D3DBLEND_ZERO);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DESTBLEND, D3DBLEND_ONE);
    sten(d, D3DCMP_ALWAYS, 0xFF, D3DSTENCILOP_REPLACE, D3DSTENCILOP_KEEP, 0xFF, 0xFF);
    rect(d, 0, 0, 35, 44, 0.5f, 0xFFFFFFFF);
    sten(d, D3DCMP_ALWAYS, 0x80, g_sop, D3DSTENCILOP_KEEP, 0xFF, 0xFF);
    rect(d, 4, 4, 66, 40, 0.5f, 0xFFFFFFFF);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    for (i = 0; i < 5; i++) {
        sten(d, D3DCMP_EQUAL, ref[i], D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP, 0xFF, 0xFF);
        rect(d, 0, 0, 70, 44, 0.5f, col[i]);
    }
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_STENCILENABLE, FALSE);
}

static void d2_caps_scenes(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    static const struct { DWORD v; const char *n; } cmp[8] = {
        { D3DCMP_NEVER, "NEVER" }, { D3DCMP_LESS, "LESS" }, { D3DCMP_EQUAL, "EQUAL" },
        { D3DCMP_LESSEQUAL, "LESSEQUAL" }, { D3DCMP_GREATER, "GREATER" }, { D3DCMP_NOTEQUAL, "NOTEQUAL" },
        { D3DCMP_GREATEREQUAL, "GREATEREQUAL" }, { D3DCMP_ALWAYS, "ALWAYS" } };
    static const struct { DWORD v; const char *n; } bl[13] = {
        { D3DBLEND_ZERO, "ZERO" }, { D3DBLEND_ONE, "ONE" }, { D3DBLEND_SRCCOLOR, "SRCCOLOR" },
        { D3DBLEND_INVSRCCOLOR, "INVSRCCOLOR" }, { D3DBLEND_SRCALPHA, "SRCALPHA" },
        { D3DBLEND_INVSRCALPHA, "INVSRCALPHA" }, { D3DBLEND_DESTALPHA, "DESTALPHA" },
        { D3DBLEND_INVDESTALPHA, "INVDESTALPHA" }, { D3DBLEND_DESTCOLOR, "DESTCOLOR" },
        { D3DBLEND_INVDESTCOLOR, "INVDESTCOLOR" }, { D3DBLEND_SRCALPHASAT, "SRCALPHASAT" },
        { D3DBLEND_BOTHSRCALPHA, "BOTHSRCALPHA" }, { D3DBLEND_BOTHINVSRCALPHA, "BOTHINVSRCALPHA" } };
    static const struct { DWORD v; const char *n; } sop[8] = {
        { D3DSTENCILOP_KEEP, "KEEP" }, { D3DSTENCILOP_ZERO, "ZERO" }, { D3DSTENCILOP_REPLACE, "REPLACE" },
        { D3DSTENCILOP_INCRSAT, "INCRSAT" }, { D3DSTENCILOP_DECRSAT, "DECRSAT" },
        { D3DSTENCILOP_INVERT, "INVERT" }, { D3DSTENCILOP_INCR, "INCR" }, { D3DSTENCILOP_DECR, "DECR" } };
    static char name[64];
    DWORD i;
    for (i = 0; i < 8; i++) {
        g_zfunc = cmp[i].v;
        wsprintfA(name, "Z function %s", cmp[i].n);
        compare_scene(dd, d3d, scene_zfunc, name, 2);
    }
    g_z24 = TRUE;                       /* the 32-bit Z format without stencil */
    compare_scene(dd, d3d, scene_depth, "depth test, Z24X8", 2);
    g_zfunc = D3DCMP_LESSEQUAL;
    compare_scene(dd, d3d, scene_zfunc, "Z function LESSEQUAL, Z24X8", 2);
    g_z24 = FALSE;
    for (i = 0; i < 13; i++) {          /* each as source factor (destination ZERO; BOTH* set both) */
        g_src = bl[i].v;
        g_dst = D3DBLEND_ZERO;
        wsprintfA(name, "blend source %s", bl[i].n);
        compare_scene(dd, d3d, scene_blendfactor, name, 4);
    }
    for (i = 0; i < 10; i++) {          /* each that may be a destination factor (source ONE) */
        g_src = D3DBLEND_ONE;
        g_dst = bl[i].v;
        wsprintfA(name, "blend destination %s", bl[i].n);
        compare_scene(dd, d3d, scene_blendfactor, name, 4);
    }
    g_stencil = TRUE;
    for (i = 0; i < 8; i++) {
        g_sop = sop[i].v;
        wsprintfA(name, "stencil op %s", sop[i].n);
        compare_scene(dd, d3d, scene_stencil_op, name, 2);
    }
    g_stencil = FALSE;
}

static void d2_scenes(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    fill_exact(dd, d3d);
    compare_scene(dd, d3d, scene_cull_none, "both windings, no culling", 2);
    compare_scene(dd, d3d, scene_cull_ccw, "cull CCW", 2);
    compare_scene(dd, d3d, scene_cull_cw, "cull CW", 2);
    compare_scene(dd, d3d, scene_gouraud, "Gouraud", 4);
    compare_scene(dd, d3d, scene_flat, "flat shading", 2);
    compare_scene(dd, d3d, scene_flat_w, "flat shading, a different rhw at each vertex", 2);
    compare_scene(dd, d3d, scene_fill, "fill rule", 2);
    compare_scene(dd, d3d, scene_depth, "depth test", 2);
    compare_scene(dd, d3d, scene_blend, "alpha blending", 4);
    compare_scene(dd, d3d, scene_alphatest, "alpha test", 4);
    compare_scene(dd, d3d, scene_prims, "strip, fan, indexed list", 4);
    compare_scene(dd, d3d, scene_points, "points", 4);
    soft_check = TRUE;                  /* lines: D3D draws the last pixel and picks the nearest row; D2 does not yet */
    compare_scene(dd, d3d, scene_lines, "lines", 4);
    soft_check = FALSE;
    compare_scene(dd, d3d, scene_specular, "specular add", 4);
    g_stencil = TRUE;
    compare_scene(dd, d3d, scene_stencil, "stencil", 2);
    g_stencil = FALSE;
    d2_caps_scenes(dd, d3d);
}

/* ------------------------------------------------------------- D3 scenes */

typedef struct { float x, y, z, rhw; DWORD c, s; float u0, v0, u1, v1; } TTLV;
#define TTLV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX2)

/* texel generators: ARGB of texel (x, y) of level l */
typedef DWORD (*TEXELS)(DWORD l, DWORD x, DWORD y);

static const struct { const char *name; DWORD bpp, r, g, b, a; } tfmt[] = {
    { "A8R8G8B8", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000 },
    { "X8R8G8B8", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0 },
    { "R5G6B5", 16, 0xF800, 0x07E0, 0x001F, 0 },
    { "A1R5G5B5", 16, 0x7C00, 0x03E0, 0x001F, 0x8000 },
    { "A4R4G4B4", 16, 0x0F00, 0x00F0, 0x000F, 0xF000 },
};
enum { TF_A8R8G8B8, TF_X8R8G8B8, TF_R5G6B5, TF_A1R5G5B5, TF_A4R4G4B4 };

static DWORD field(DWORD v8, DWORD mask)        /* an 8-bit value into a mask's bits (top bits) */
{
    DWORD shift = 0, bits = 0;
    if (!mask) return 0;
    while (!((mask >> shift) & 1)) shift++;
    while ((mask >> (shift + bits)) & 1) bits++;
    return ((v8 >> (8 - bits)) << shift) & mask;
}

static void fill_level(LPDIRECTDRAWSURFACE7 s, DWORD f, DWORD l, TEXELS tx)
{
    DDSURFACEDESC2 sd;
    DWORD x, y;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface7_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) return;
    for (y = 0; y < sd.dwHeight; y++)
        for (x = 0; x < sd.dwWidth; x++) {
            DWORD c = tx(l, x, y), v = field(c >> 16 & 0xFF, tfmt[f].r) | field(c >> 8 & 0xFF, tfmt[f].g) |
                                         field(c & 0xFF, tfmt[f].b) | field(c >> 24, tfmt[f].a);
            BYTE *p = (BYTE *)sd.lpSurface + y * sd.lPitch + x * (tfmt[f].bpp / 8);
            if (tfmt[f].bpp == 16) *(WORD *)p = (WORD)v;
            else *(DWORD *)p = v;
        }
    IDirectDrawSurface7_Unlock(s, NULL);
}

/* a w x h texture of format f with `levels` mip levels (1: none) for the
 * device being rendered on, filled by tx; NULL if it cannot be made */
static LPDIRECTDRAWSURFACE7 texture_in(DWORD w, DWORD h, DWORD f, DWORD levels, TEXELS tx, DWORD mem);

static LPDIRECTDRAWSURFACE7 texture(DWORD w, DWORD h, DWORD f, DWORD levels, TEXELS tx)
{
    return texture_in(w, h, f, levels, tx, g_mem);
}

static LPDIRECTDRAWSURFACE7 texture_in(DWORD w, DWORD h, DWORD f, DWORD levels, TEXELS tx, DWORD mem)
{
    DDSURFACEDESC2 sd;
    LPDIRECTDRAWSURFACE7 s = NULL, l;
    DDSCAPS2 caps;
    DWORD i;
    HRESULT hr;
    if (g_ntex == 16) return NULL;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | (levels > 1 ? DDSD_MIPMAPCOUNT : 0);
    sd.dwWidth = w;
    sd.dwHeight = h;
    sd.dwMipMapCount = levels;
    sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | (g_managed ? 0 : mem) | (levels > 1 ? DDSCAPS_MIPMAP | DDSCAPS_COMPLEX : 0);
    if (g_managed) sd.ddsCaps.dwCaps2 = DDSCAPS2_TEXTUREMANAGE;
    sd.ddpfPixelFormat.dwSize = sizeof sd.ddpfPixelFormat;
    sd.ddpfPixelFormat.dwFlags = DDPF_RGB | (tfmt[f].a ? DDPF_ALPHAPIXELS : 0);
    sd.ddpfPixelFormat.dwRGBBitCount = tfmt[f].bpp;
    sd.ddpfPixelFormat.dwRBitMask = tfmt[f].r;
    sd.ddpfPixelFormat.dwGBitMask = tfmt[f].g;
    sd.ddpfPixelFormat.dwBBitMask = tfmt[f].b;
    sd.ddpfPixelFormat.dwRGBAlphaBitMask = tfmt[f].a;
    if (g_ckey_on) {
        sd.dwFlags |= DDSD_CKSRCBLT;
        sd.ddckCKSrcBlt.dwColorSpaceLowValue = sd.ddckCKSrcBlt.dwColorSpaceHighValue = g_ckey;
    }
    if (FAILED(hr = IDirectDraw7_CreateSurface(g_dd, &sd, &s, NULL))) {
        say("texture %lux%lu %s, %lu levels, %s memory: CreateSurface %08lx", w, h, tfmt[f].name, levels,
            mem == DDSCAPS_VIDEOMEMORY ? "video" : "system", hr);
        return NULL;
    }
    g_tex[g_ntex++] = s;
    l = s;
    IDirectDrawSurface7_AddRef(l);
    for (i = 0; i < levels && l; i++) {
        LPDIRECTDRAWSURFACE7 next = NULL;
        fill_level(l, f, i, tx);
        ZeroMemory(&caps, sizeof caps);
        caps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP;
        if (i + 1 < levels) IDirectDrawSurface7_GetAttachedSurface(l, &caps, &next);
        IDirectDrawSurface7_Release(l);
        l = next;
    }
    if (l) IDirectDrawSurface7_Release(l);
    return s;
}

/* 64 distinct colours by texel position (6 bits: x 0..7, y 0..7) */
static DWORD tx_grid(DWORD l, DWORD x, DWORD y)
{
    DWORD k = (y & 7) * 8 + (x & 7);
    (void)l;
    return 0xFF000000 | ((k & 3) * 0x55) << 16 | (((k >> 2) & 3) * 0x55) << 8 | ((k >> 4) & 3) * 0x55;
}

/* the grid with alpha falling along x */
static DWORD tx_alpha(DWORD l, DWORD x, DWORD y)
{
    return (tx_grid(l, x, y) & 0xFFFFFF) | (0xFF - (x & 7) * 0x22) << 24;
}

/* a solid colour per mip level */
static DWORD tx_levels(DWORD l, DWORD x, DWORD y)
{
    static const DWORD c[6] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00, 0xFF00FFFF, 0xFFFF00FF };
    (void)x;
    (void)y;
    return c[l % 6];
}

/* a quad (two triangles) from (x0, y0) to (x1, y1) with texture
 * coordinates (u0, v0) to (u1, v1) for both sets */
static void quad_z(LPDIRECT3DDEVICE7 d, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                   DWORD color, float z)
{
    TTLV v[4];
    DWORD i;
    for (i = 0; i < 4; i++) {
        v[i].x = (i & 1) ? x1 : x0;
        v[i].y = (i & 2) ? y1 : y0;
        v[i].z = z;
        v[i].rhw = 1.0f;
        v[i].c = color;
        v[i].s = 0;
        v[i].u0 = v[i].u1 = (i & 1) ? u1 : u0;
        v[i].v0 = v[i].v1 = (i & 2) ? v1 : v0;
    }
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, TTLV_FVF, v, 4, 0);
}

static void quad(LPDIRECT3DDEVICE7 d, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                 DWORD color)
{
    quad_z(d, x0, y0, x1, y1, u0, v0, u1, v1, color, 0.5f);
}

/* A new Z buffer the application never clears (Max Payne 2's videos,
 * docs/software.md; hal32/design.md 14, "A new Z buffer"): 96 MB of video
 * memory filled with set bits and freed, then a 256x256 target with a
 * 16-bit, a 24-bit and a 24/8 stencil Z buffer, the target cleared, the
 * depth not, a quad at depth 0.5 drawn with the depth test LESSEQUAL.
 * Checked: the quad covers its rectangle, the rest keeps the clear. */
static void zundef_tests(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    static const struct { DWORD bits, zmask, sbits, smask; const char *name; } zf[3] = {
        { 16, 0xFFFF, 0, 0, "Z16" }, { 32, 0x00FFFFFF, 0, 0, "Z24X8" }, { 32, 0xFFFFFF00, 8, 0xFF, "Z24S8" } };
    const DWORD w = 256, h = 256, cl = 0xFF203040, cq = 0xFFC08020;
    RECT rq = { 16, 16, 240, 200 };
    DWORD i, k, bad, fb = 0;
    for (i = 0; i < 3; i++) {
        LPDIRECTDRAWSURFACE7 junk[24], rt, z;
        LPDIRECT3DDEVICE7 dev = NULL;
        DDPIXELFORMAT pf, zpf;
        DDSURFACEDESC2 sd;
        HRESULT hr;
        ZeroMemory(&pf, sizeof pf);
        pf.dwSize = sizeof pf;
        pf.dwFlags = DDPF_RGB;
        pf.dwRGBBitCount = 32;
        pf.dwRBitMask = 0x00FF0000;
        pf.dwGBitMask = 0x0000FF00;
        pf.dwBBitMask = 0x000000FF;
        for (k = 0; k < 24; k++) {          /* what the new surfaces find: every bit set */
            junk[k] = surface(dd, 1024, 1024, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY, &pf, &hr);
            ZeroMemory(&sd, sizeof sd);
            sd.dwSize = sizeof sd;
            if (junk[k] && SUCCEEDED(IDirectDrawSurface7_Lock(junk[k], NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) {
                DWORD y;
                for (y = 0; y < 1024; y++) FillMemory((BYTE *)sd.lpSurface + y * sd.lPitch, 4096, 0xFF);
                IDirectDrawSurface7_Unlock(junk[k], NULL);
            }
        }
        for (k = 0; k < 24; k++)
            if (junk[k]) IDirectDrawSurface7_Release(junk[k]);
        rt = surface(dd, w, h, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, &pf, &hr);
        ZeroMemory(&zpf, sizeof zpf);
        zpf.dwSize = sizeof zpf;
        zpf.dwFlags = DDPF_ZBUFFER | (zf[i].sbits ? DDPF_STENCILBUFFER : 0);
        zpf.dwZBufferBitDepth = zf[i].bits;
        zpf.dwZBitMask = zf[i].zmask;
        zpf.dwStencilBitDepth = zf[i].sbits;
        zpf.dwStencilBitMask = zf[i].smask;
        z = rt ? surface(dd, w, h, DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY, &zpf, &hr) : NULL;
        if (!rt || !z) {
            check(FALSE, "zundef %s: target and Z buffer created (%08lx)", zf[i].name, hr);
            if (rt) IDirectDrawSurface7_Release(rt);
            continue;
        }
        IDirectDrawSurface7_AddAttachedSurface(rt, z);
        if (FAILED(hr = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, rt, &dev))) {
            check(FALSE, "zundef %s: HAL device (%08lx)", zf[i].name, hr);
        } else {
            IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET, cl, 1.0f, 0);    /* the depth never */
            IDirect3DDevice7_BeginScene(dev);
            base_state(dev);
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, TRUE);
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
            quad_z(dev, (float)rq.left, (float)rq.top, (float)rq.right, (float)rq.bottom, 0, 0, 1, 1, cq, 0.5f);
            IDirect3DDevice7_EndScene(dev);
            bad = compare(rt, 32, w, h, &rq, pack(cq, 32), pack(cl, 32), &fb);
            check(!bad, "zundef %s: a quad at depth 0.5 over a Z buffer never cleared: %lu of %lu pixels wrong (first at "
                  "%lu,%lu: %04lx)", zf[i].name, bad, w * h, fb >> 24, (fb >> 16) & 0xFF, fb & 0xFFFF);
            IDirect3DDevice7_Release(dev);
        }
        IDirectDrawSurface7_Release(z);
        IDirectDrawSurface7_Release(rt);
    }
}

static void tex_state(LPDIRECT3DDEVICE7 d, DWORD stage, DWORD mag, DWORD min, DWORD mip)
{
    IDirect3DDevice7_SetTextureStageState(d, stage, D3DTSS_MAGFILTER, mag);
    IDirect3DDevice7_SetTextureStageState(d, stage, D3DTSS_MINFILTER, min);
    IDirect3DDevice7_SetTextureStageState(d, stage, D3DTSS_MIPFILTER, mip);
}

/* base state, stage 0 = the texture alone */
static void tex_base(LPDIRECT3DDEVICE7 d, LPDIRECTDRAWSURFACE7 t)
{
    base_state(d);
    IDirect3DDevice7_SetTexture(d, 0, t);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    tex_state(d, 0, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_NONE);
}

/* point sampling, 8 x 8 pixels per texel: no pixel centre near a texel
 * edge (quad edges halfway between pixel centres) */
static DWORD scene_fmt;
static void scene_tex_point(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture(8, 8, scene_fmt, 1, tx_grid);
    if (!t) return;
    tex_base(d, t);
    quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

static void scene_tex_bilinear(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture(8, 8, TF_A8R8G8B8, 1, tx_grid);
    if (!t) return;
    tex_base(d, t);
    tex_state(d, 0, D3DTFG_LINEAR, D3DTFN_LINEAR, D3DTFP_NONE);
    quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

/* D3DSHADE_FLAT on textured triangles: each triangle takes its first
 * vertex's diffuse and specular, the texture coordinates are still
 * interpolated (a strip and a list, MODULATE, 8 x 8 pixels a texel). Sega
 * Bass Fishing's menu and sky (2026-11-13): the HAL's FP input order let
 * SEMANTIC_COLOR name a texture coordinate, and FLAT flattened that. */
static void scene_flat_tex(LPDIRECT3DDEVICE7 d)
{
    static const DWORD col[4] = { 0xFFFF8040, 0xFF40FF80, 0xFF8040FF, 0xFFFFFFFF };
    static const DWORD spec[4] = { 0x00000000, 0x00600000, 0x00006000, 0x00000060 };
    LPDIRECTDRAWSURFACE7 t = texture(8, 8, TF_A8R8G8B8, 1, tx_grid);
    TTLV v[6];
    DWORD i;
    if (!t) return;
    tex_base(d, t);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SPECULARENABLE, TRUE);
    for (i = 0; i < 4; i++) {           /* a strip over the top half */
        v[i].x = (i & 1) ? 63.5f : -0.5f;
        v[i].y = (i & 2) ? 19.5f : -0.5f;
        v[i].z = 0.5f;
        v[i].rhw = 1.0f;
        v[i].c = col[i];
        v[i].s = spec[i];
        v[i].u0 = v[i].u1 = (i & 1) ? 1.0f : 0.0f;
        v[i].v0 = v[i].v1 = (i & 2) ? 0.5f : 0.0f;
    }
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, TTLV_FVF, v, 4, 0);
    for (i = 0; i < 6; i++) {           /* two listed triangles over the bottom half */
        DWORD k = i < 3 ? i : 5 - i;    /* 0 1 2, 2 1 3 */
        v[i].x = (k & 1) ? 63.5f : -0.5f;
        v[i].y = (k & 2) ? 39.5f : 19.5f;
        v[i].z = 0.5f;
        v[i].rhw = 1.0f;
        v[i].c = col[3 - k];
        v[i].s = spec[3 - k];
        v[i].u0 = v[i].u1 = (k & 1) ? 1.0f : 0.0f;
        v[i].v0 = v[i].v1 = (k & 2) ? 1.0f : 0.5f;
    }
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLELIST, TTLV_FVF, v, 6, 0);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SPECULARENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD);
}

/* each address mode on a quad with coordinates -1..2 (12 texels over 32
 * pixels: no pixel centre on a texel edge) */
static void scene_tex_address(LPDIRECT3DDEVICE7 d)
{
    static const DWORD mode[4] = { D3DTADDRESS_WRAP, D3DTADDRESS_MIRROR, D3DTADDRESS_CLAMP, D3DTADDRESS_BORDER };
    LPDIRECTDRAWSURFACE7 t = texture(4, 4, TF_A8R8G8B8, 1, tx_grid);
    DWORD i;
    if (!t) return;
    tex_base(d, t);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BORDERCOLOR, 0xFF80FF40);
    for (i = 0; i < 4; i++) {
        float x = -0.5f + (float)(i & 1) * 34.0f, y = -0.5f + (float)(i >> 1) * 22.0f;
        IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_ADDRESSU, mode[i]);
        IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_ADDRESSV, mode[i]);
        quad(d, x, y, x + 32.0f, y + 20.0f, -1.0f, -1.0f, 2.0f, 2.0f, 0xFFFFFFFF);
    }
}

/* a 32 x 32 texture with 6 levels on quads of 32, 16, 8, 4 and 2 pixels:
 * LOD 0..4 exactly, nearest level */
static void scene_tex_mip(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture(32, 32, TF_A8R8G8B8, 6, tx_levels);
    float x = -0.5f, s = 32.0f;
    DWORD i;
    if (!t) return;
    tex_base(d, t);
    tex_state(d, 0, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_POINT);
    for (i = 0; i < 5; i++, x += s + 1.0f, s *= 0.5f) quad(d, x, -0.5f, x + s, -0.5f + s, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

/* LOD bias +1 and MAXMIPLEVEL 2 on 32-pixel quads (LOD 0) */
static void scene_tex_lod(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture(32, 32, TF_A8R8G8B8, 6, tx_levels);
    union { float f; DWORD u; } b;
    if (!t) return;
    tex_base(d, t);
    tex_state(d, 0, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_POINT);
    b.f = 1.0f;
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_MIPMAPLODBIAS, b.u);
    quad(d, -0.5f, -0.5f, 31.5f, 31.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
    b.f = 0.0f;
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_MIPMAPLODBIAS, b.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_MAXMIPLEVEL, 2);
    quad(d, 33.5f, -0.5f, 65.5f, 31.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

/* a linear mip filter halfway between two levels: quad of 32/sqrt(2) */
static void scene_tex_miplinear(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture(32, 32, TF_A8R8G8B8, 6, tx_levels);
    if (!t) return;
    tex_base(d, t);
    tex_state(d, 0, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_LINEAR);
    quad(d, -0.5f, -0.5f, 22.127f, 22.127f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

/* stage 0: texture x diffuse; stage 1: + a second texture */
static void scene_tex_stages(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t0 = texture(8, 8, TF_A8R8G8B8, 1, tx_grid), t1 = texture(4, 4, TF_R5G6B5, 1, tx_levels);
    if (!t0 || !t1) return;
    tex_base(d, t0);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    IDirect3DDevice7_SetTexture(d, 1, t1);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_COLOROP, D3DTOP_ADD);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_COLORARG2, D3DTA_CURRENT);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_ALPHAARG1, D3DTA_CURRENT);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_TEXCOORDINDEX, 1);
    tex_state(d, 1, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_NONE);
    quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF406080);
    IDirect3DDevice7_SetTexture(d, 1, NULL);
}

/* texture alpha blended over the background and a diffuse quad */
static void scene_tex_alpha(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture(8, 8, scene_fmt, 1, tx_alpha);
    if (!t) return;
    base_state(d);
    quad(d, 20.5f, 10.5f, 50.5f, 30.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF2080F0);
    tex_base(d, t);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
    quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
}

/* the 16-bit depth at (x, y) of a Z buffer through Lock, 0xFFFFFFFF when
 * the lock fails; with a value, the depth written there instead */
static DWORD z16_access(LPDIRECTDRAWSURFACE7 z, DWORD x, DWORD y, DWORD write, DWORD w, DWORD h)
{
    DDSURFACEDESC2 sd;
    DWORD v = 0xFFFFFFFF, i, j;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface7_Lock(z, NULL, &sd, DDLOCK_WAIT | (write ? 0 : DDLOCK_READONLY), NULL))) return v;
    if (write) {
        for (j = 0; j < h; j++)
            for (i = 0; i < w; i++) *(WORD *)((BYTE *)sd.lpSurface + (y + j) * sd.lPitch + (x + i) * 2) = (WORD)write;
    } else {
        v = *(const WORD *)((const BYTE *)sd.lpSurface + y * sd.lPitch + x * 2);
    }
    IDirectDrawSurface7_Unlock(z, NULL);
    return v;
}

/* Motorhead's light pass (docs/history/hardware-2026-12-13.md 2026-11-12), the DX7 way:
 * the sky at z 0.999 with ZFUNC ALWAYS (the game never clears Z), a
 * wall at 0.25 on the left, then the Z buffer locked and read (the
 * game's lens-flare visibility test: it reads the depth at each light)
 * with the two depths drawn as marker quads (red = z >> 8; green: the
 * lock failed), the flare: SRCBLEND ONE / DESTBLEND ONE, Z test on, Z
 * write off, alpha test GREATER 0x80 on an A4R4G4B4 texture, point
 * sampling, at 0.5: hidden by the wall, added over the sky; then a
 * writable lock puts 0.125 in a rectangle and a quad at 0.5 shows where
 * that holds. The HAL's Z buffer is a block-linear float the 2D engine
 * converts to and from the linear 16-bit twin the lock returns. */
static void scene_lights(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture(8, 8, TF_A4R4G4B4, 1, tx_alpha), rt = NULL, z = NULL;
    DDSCAPS2 caps;
    DWORD za, zb, i;
    if (!t) return;
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
    quad_z(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF203040, 0.999f);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    quad_z(d, -0.5f, -0.5f, 31.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF804020, 0.25f);
    ZeroMemory(&caps, sizeof caps);
    caps.dwCaps = DDSCAPS_ZBUFFER;
    if (SUCCEEDED(IDirect3DDevice7_GetRenderTarget(d, &rt)) && rt) IDirectDrawSurface7_GetAttachedSurface(rt, &caps, &z);
    za = z ? z16_access(z, 16, 20, 0, 0, 0) : 0xFFFFFFFF;
    zb = z ? z16_access(z, 48, 20, 0, 0, 0) : 0xFFFFFFFF;
    say("%s lights: z at (16,20) %08lx, at (48,20) %08lx", phase, za, zb);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
    for (i = 0; i < 2; i++) {
        DWORD v = i ? zb : za;
        float x = i ? 50.5f : 2.5f;
        quad_z(d, x, 32.5f, x + 10.0f, 38.5f, 0.0f, 0.0f, 1.0f, 1.0f,
               v == 0xFFFFFFFF ? 0xFF00FF00 : 0xFF000000 | ((v >> 8) & 0xFF) << 16, 0.999f);
    }
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SRCBLEND, D3DBLEND_ONE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DESTBLEND, D3DBLEND_ONE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHATESTENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHAREF, 0x80);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHAFUNC, D3DCMP_GREATER);
    tex_base(d, t);
    tex_state(d, 0, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_NONE);
    quad_z(d, 16.5f, 6.5f, 48.5f, 22.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF, 0.5f);   /* 32 x 16 pixels for 8 x 8 texels: no
                                                                                        * pixel centre on a texel edge */
    IDirect3DDevice7_SetTexture(d, 0, NULL);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHATESTENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    if (z) z16_access(z, 40, 28, 0x2000, 12, 4);
    quad_z(d, 35.5f, 26.5f, 59.5f, 32.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF20C020, 0.5f);
    if (z) IDirectDrawSurface7_Release(z);
    if (rt) IDirectDrawSurface7_Release(rt);
}

/* A 16-bit Z buffer as big as a game's: the HAL copies its depth to the
 * linear twin and back in bands of rows (d3d/shadow.c, 2026-11-13; 640
 * wide: three bands, rows 0-203, 204-407, 408-479) and copies back only
 * the bands the CPU changed. Depth 0.25 on the left half, 0.75 on the
 * right, read in every band; 0.125 written into R1 (band 1) through a
 * writable lock; a quad at 0.5 (LESS, no Z write) green; then R3 (band
 * 0) drawn at 0.25 after the last lock, a DDBLT_DEPTHFILL of 0.125 on R2
 * (band 0: the HAL brings the twin up to date first, or band 0's copy
 * back would undo R3), a quad at 0.5 yellow over the right half. The
 * depths read are kept for zbands_check. */
#define ZB_W 640
#define ZB_H 480
static const RECT zb_r1 = { 500, 300, 516, 310 }, zb_r2 = { 400, 100, 420, 120 }, zb_r3 = { 330, 50, 390, 150 };
static DWORD zb_read[5], zb_after[5], zb_fill;
static const DWORD zb_pt[5][2] = { { 100, 10 }, { 100, 470 }, { 500, 10 }, { 500, 250 }, { 500, 470 } };

static void zb_quad(LPDIRECT3DDEVICE7 d, const RECT *r, DWORD color, float z)
{
    quad_z(d, (float)r->left - 0.5f, (float)r->top - 0.5f, (float)r->right - 0.5f, (float)r->bottom - 0.5f, 0.0f, 0.0f,
           1.0f, 1.0f, color, z);
}

static void scene_zbands(LPDIRECT3DDEVICE7 d)
{
    static const RECT left = { 0, 0, ZB_W / 2, ZB_H }, right = { ZB_W / 2, 0, ZB_W, ZB_H }, all = { 0, 0, ZB_W, ZB_H };
    LPDIRECTDRAWSURFACE7 rt = NULL, z = NULL;
    DDSCAPS2 caps;
    DDBLTFX fx;
    RECT r2 = zb_r2;
    DWORD i;
    base_state(d);
    ZeroMemory(&caps, sizeof caps);
    caps.dwCaps = DDSCAPS_ZBUFFER;
    if (SUCCEEDED(IDirect3DDevice7_GetRenderTarget(d, &rt)) && rt) IDirectDrawSurface7_GetAttachedSurface(rt, &caps, &z);
    for (i = 0; i < 5; i++) zb_read[i] = zb_after[i] = 0xFFFFFFFF;
    zb_fill = E_FAIL;
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
    zb_quad(d, &left, 0xFF804020, 0.25f);
    zb_quad(d, &right, 0xFF203040, 0.75f);
    if (!z) goto out;
    for (i = 0; i < 5; i++) zb_read[i] = z16_access(z, zb_pt[i][0], zb_pt[i][1], 0, 0, 0);
    z16_access(z, zb_r1.left, zb_r1.top, 0x2000, zb_r1.right - zb_r1.left, zb_r1.bottom - zb_r1.top);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, FALSE);
    zb_quad(d, &all, 0xFF20C020, 0.5f);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    zb_quad(d, &zb_r3, 0xFF4060A0, 0.25f);
    ZeroMemory(&fx, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillDepth = 0x2000;
    zb_fill = (DWORD)IDirectDrawSurface7_Blt(z, &r2, NULL, NULL, DDBLT_DEPTHFILL | DDBLT_WAIT, &fx);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, FALSE);
    zb_quad(d, &right, 0xFFC0C020, 0.5f);
    zb_after[0] = z16_access(z, zb_r1.left + 3, zb_r1.top + 2, 0, 0, 0);
    zb_after[1] = z16_access(z, zb_r2.left + 3, zb_r2.top + 2, 0, 0, 0);
    zb_after[2] = z16_access(z, zb_r3.left + 3, zb_r3.top + 2, 0, 0, 0);
    zb_after[3] = z16_access(z, 600, 470, 0, 0, 0);
    zb_after[4] = z16_access(z, 100, 250, 0, 0, 0);
out:
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    if (z) IDirectDrawSurface7_Release(z);
    if (rt) IDirectDrawSurface7_Release(rt);
}

static BOOL in_rect(const RECT *r, DWORD x, DWORD y)
{
    return (LONG)x >= r->left && (LONG)x < r->right && (LONG)y >= r->top && (LONG)y < r->bottom;
}

static DWORD want_zbands(DWORD x, DWORD y)
{
    if (x < ZB_W / 2) return 0x804020;
    if (in_rect(&zb_r1, x, y)) return 0x203040;
    if (in_rect(&zb_r2, x, y)) return 0x20C020;
    if (in_rect(&zb_r3, x, y)) return 0x4060A0;
    return 0xC0C020;
}

static BOOL znear(DWORD v, DWORD want)
{
    return v != 0xFFFFFFFF && (v > want ? v - want : want - v) <= 1;
}

static void zbands_check(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    static const DWORD want_read[5] = { 0x4000, 0x4000, 0xBFFF, 0xBFFF, 0xBFFF };
    static const DWORD want_after[5] = { 0x2000, 0x2000, 0x4000, 0xBFFF, 0x4000 };
    LPDIRECTDRAWSURFACE7 a;
    DDSURFACEDESC2 sa;
    DDPIXELFORMAT pf;
    DWORD x, y, i, bad = 0, nshow = 0, zbad = 0;
    char where[200];
    where[0] = 0;
    ZeroMemory(&pf, sizeof pf);
    pf.dwSize = sizeof pf;
    pf.dwFlags = DDPF_RGB;
    pf.dwRGBBitCount = 32;
    pf.dwRBitMask = 0x00FF0000;
    pf.dwGBitMask = 0x0000FF00;
    pf.dwBBitMask = 0x000000FF;
    if (!render(dd, d3d, g_hal, DDSCAPS_VIDEOMEMORY, &pf, ZB_W, ZB_H, scene_zbands, &a)) {
        check(FALSE, "%s Z buffer %ux%u in bands: HAL device", phase, ZB_W, ZB_H);
        return;
    }
    for (i = 0; i < 5; i++) {
        if (!znear(zb_read[i], want_read[i])) zbad++;
        if (!znear(zb_after[i], want_after[i])) zbad++;
    }
    say("%s Z buffer %ux%u in bands: read %04lx %04lx %04lx %04lx %04lx, after %04lx %04lx %04lx %04lx %04lx, depth fill "
        "%08lx", phase, ZB_W, ZB_H, zb_read[0], zb_read[1], zb_read[2], zb_read[3], zb_read[4], zb_after[0], zb_after[1],
        zb_after[2], zb_after[3], zb_after[4], zb_fill);
    ZeroMemory(&sa, sizeof sa);
    sa.dwSize = sizeof sa;
    if (SUCCEEDED(IDirectDrawSurface7_Lock(a, NULL, &sa, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        for (y = 0; y < ZB_H; y++)
            for (x = 0; x < ZB_W; x++) {
                DWORD g = pixel(&sa, 32, x, y) & 0xFFFFFF, e = want_zbands(x, y), k, d = 0;
                for (k = 0; k < 24; k += 8) {
                    DWORD u = (g >> k) & 0xFF, v = (e >> k) & 0xFF;
                    if ((u > v ? u - v : v - u) > d) d = u > v ? u - v : v - u;
                }
                if (d > 2) {
                    bad++;
                    if (nshow++ < 3) wsprintfA(where + lstrlenA(where), " (%lu,%lu) %06lx/%06lx", x, y, g, e);
                }
            }
        IDirectDrawSurface7_Unlock(a, NULL);
    } else {
        bad = ZB_W * ZB_H;
    }
    IDirectDrawSurface7_Release(a);
    check(!bad && !zbad && zb_fill == DD_OK,
          "%s Z buffer %ux%u locked in bands: depths read in every band, a write in one band and a depth fill in another "
          "copied back alone: %lu pixels differ by more than 2, %lu depths off by more than 1, depth fill %08lx%s%s", phase,
          ZB_W, ZB_H,
          bad, zbad, zb_fill, nshow ? "; HAL/expected at" : "", where);
}

/* A 16-bit Z buffer's lock converted on the card (hal32/d3d/zpass.c,
 * docs/history/hardware-2026-12-13.md 2026-11-13) against the CPU's rule (hal32/d3d/zconv.h:
 * z * 65535 + 0.5, each step rounded to float, clamped to [0, 65535],
 * truncated). Each of the 480 rows gets its own depth from a Clear of
 * that row (the ROP stores the float as given; a quad of constant z
 * does not: its depth was off by an ulp at some pixels, 2026-11-13): 0,
 * 1, the float below 1, 0.5, 0.25, 0.999, 1e-30, 0.5 / 65535 and 65534.5
 * / 65535 with their neighbours, then 93 steps v spread over [0, 65535),
 * each as the float nearest its rounding edge (v + 0.5) / 65535 and the
 * two floats on either side; a read-only lock compares every pixel with
 * the rule, exactly. Then a writable lock writes all 65536 values (y *
 * 640 + x mod 65536), a draw that writes nothing (ZFUNC NEVER) leaves
 * the depth newer than the lock, and a second read-only lock must give
 * every value back: the HAL's write-back (the CPU's v / 65535 into the
 * float depth) and the card's conversion return each step to itself. */
#define ZC_W 640
#define ZC_H 480
static DWORD zc_bad[2], zc_where[2][3], zc_lockfail;

static float zc_bits(DWORD u)
{
    union { DWORD u; float f; } x;
    x.u = u;
    return x.f;
}

static DWORD zc_ubits(float f)
{
    union { DWORD u; float f; } x;
    x.f = f;
    return x.u;
}

/* the CPU's rule (zconv.h), each step rounded to float (volatile: x87) */
static DWORD zc_rule(float z)
{
    volatile float f = z * 65535.0f;
    volatile float g = f + 0.5f;
    if (!(g > 0.0f)) return 0;
    if (g >= 65535.0f) return 0xFFFF;
    return (DWORD)g;
}

static float zc_depth(DWORD row)
{
    static const DWORD special[16] = { 0x00000000, 0x3f800000, 0x3f7fffff, 0x3f000000, 0x3e800000, 0x3f7fbe77,
                                       0x0da24260, 0x37000080, 0x37000081, 0x3700007f, 0x37000082, 0x3700007e,
                                       0x3f7fff80, 0x3f7fff7f, 0x3f7fff81, 0x3f7fff7e };
    DWORD v, k;
    float e;
    if (row < 16) return zc_bits(special[row]);    /* 0x370000xx: about 0.5 / 65535; 0x3f7fffxx: 65534.5 / 65535 */
    k = (row - 16) / 5;
    v = k * 709 + k % 7;                /* 0 .. 65235 */
    e = ((float)v + 0.5f) / 65535.0f;
    switch ((row - 16) % 5) {
    case 1: return zc_bits(zc_ubits(e) + 1);
    case 2: return v || zc_ubits(e) > 1 ? zc_bits(zc_ubits(e) - 1) : e;
    case 3: return zc_bits(zc_ubits(e) + 2);
    case 4: return v || zc_ubits(e) > 2 ? zc_bits(zc_ubits(e) - 2) : e;
    }
    return e;
}

/* every pixel of the Z buffer against want(x, y); the first misses kept */
static DWORD zc_compare(LPDIRECTDRAWSURFACE7 z, int trip, DWORD flags)
{
    DDSURFACEDESC2 sd;
    DWORD x, y, bad = 0;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface7_Lock(z, NULL, &sd, DDLOCK_WAIT | flags, NULL))) {
        zc_lockfail++;
        return ZC_W * ZC_H;
    }
    for (y = 0; y < ZC_H; y++)
        for (x = 0; x < ZC_W; x++) {
            WORD *p = (WORD *)((BYTE *)sd.lpSurface + y * sd.lPitch + x * 2);
            DWORD want = trip ? (y * ZC_W + x) & 0xFFFF : zc_rule(zc_depth(y));
            if (flags & DDLOCK_WRITEONLY) {
                *p = (WORD)want;
                continue;
            }
            if (*p != want && !bad++) {
                zc_where[trip][0] = x;
                zc_where[trip][1] = y;
                zc_where[trip][2] = (DWORD)*p << 16 | want;
            }
        }
    IDirectDrawSurface7_Unlock(z, NULL);
    return bad;
}

static void scene_zconv(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 rt = NULL, z = NULL;
    DDSCAPS2 caps;
    DWORD y;
    base_state(d);
    zc_bad[0] = zc_bad[1] = ZC_W * ZC_H;
    zc_lockfail = 0;
    ZeroMemory(zc_where, sizeof zc_where);
    ZeroMemory(&caps, sizeof caps);
    caps.dwCaps = DDSCAPS_ZBUFFER;
    if (SUCCEEDED(IDirect3DDevice7_GetRenderTarget(d, &rt)) && rt) IDirectDrawSurface7_GetAttachedSurface(rt, &caps, &z);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    for (y = 0; y < ZC_H; y++) {
        D3DRECT r;
        r.x1 = 0;
        r.y1 = (LONG)y;
        r.x2 = ZC_W;
        r.y2 = (LONG)y + 1;
        IDirect3DDevice7_Clear(d, 1, &r, D3DCLEAR_ZBUFFER, 0, zc_depth(y), 0);
    }
    if (!z) goto out;
    zc_bad[0] = zc_compare(z, 0, DDLOCK_READONLY);
    zc_compare(z, 1, DDLOCK_WRITEONLY);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_NEVER);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, FALSE);
    quad_z(d, 9.5f, 9.5f, 19.5f, 19.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF, 0.5f);
    zc_bad[1] = zc_compare(z, 1, DDLOCK_READONLY);
out:
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    if (z) IDirectDrawSurface7_Release(z);
    if (rt) IDirectDrawSurface7_Release(rt);
}

static void zconv_check(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    LPDIRECTDRAWSURFACE7 a;
    DDPIXELFORMAT pf;
    ZeroMemory(&pf, sizeof pf);
    pf.dwSize = sizeof pf;
    pf.dwFlags = DDPF_RGB;
    pf.dwRGBBitCount = 32;
    pf.dwRBitMask = 0x00FF0000;
    pf.dwGBitMask = 0x0000FF00;
    pf.dwBBitMask = 0x000000FF;
    if (!render(dd, d3d, g_hal, DDSCAPS_VIDEOMEMORY, &pf, ZC_W, ZC_H, scene_zconv, &a)) {
        check(FALSE, "%s Z buffer %ux%u depths against the CPU's rule: HAL device", phase, ZC_W, ZC_H);
        return;
    }
    IDirectDrawSurface7_Release(a);
    check(!zc_bad[0] && !zc_bad[1] && !zc_lockfail,
          "%s Z buffer %ux%u locked: 480 cleared depths (0, 1, rounding edges and their neighbouring floats) against "
          "the CPU's rule: %lu pixels differ (first (%lu,%lu) %04lx, want %04lx); all 65536 values written, a draw, read back: %lu "
          "differ (first (%lu,%lu) %04lx, want %04lx); %lu locks failed", phase, ZC_W, ZC_H, zc_bad[0], zc_where[0][0],
          zc_where[0][1], zc_where[0][2] >> 16, zc_where[0][2] & 0xFFFF, zc_bad[1], zc_where[1][0], zc_where[1][1],
          zc_where[1][2] >> 16, zc_where[1][2] & 0xFFFF, zc_lockfail);
}

/* the texture is written between two draws: the second must see it */
static DWORD tx_other(DWORD l, DWORD x, DWORD y)
{
    return tx_grid(l, 7 - x, y) ^ 0x00FFFFFF;
}

static void scene_tex_update(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture(8, 8, TF_A8R8G8B8, 1, tx_grid);
    if (!t) return;
    tex_base(d, t);
    quad(d, -0.5f, -0.5f, 31.5f, 31.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
    fill_level(t, TF_A8R8G8B8, 0, tx_other);
    quad(d, 33.5f, -0.5f, 65.5f, 31.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

static DWORD want_dxt1(DWORD x, DWORD y);

static DWORD want_point565(DWORD x, DWORD y);

/* The scene on the HAL device against what it must give, pixel by pixel
 * (RGB; NOCHECK: not judged). For what the RGB device does not do
 * exactly: its bilinear weights are coarse, its LOD is an approximation
 * that ignores the LOD bias, and it does one texture stage. */
#define NOCHECK 0xFFFFFFFFu
typedef DWORD (*EXPECT)(DWORD x, DWORD y);

static void expect_scene(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, SCENE scene, const char *name, EXPECT want, DWORD tol)
{
    const DWORD w = 70, h = 45;
    LPDIRECTDRAWSURFACE7 a;
    DDSURFACEDESC2 sa;
    DWORD x, y, bad = 0, worst = 0, nshow = 0;
    char where[200];
    where[0] = 0;
    if (!render(dd, d3d, g_hal, DDSCAPS_VIDEOMEMORY, NULL, w, h, scene, &a)) {
        check(FALSE, "%s %s: HAL device", phase, name);
        return;
    }
    ZeroMemory(&sa, sizeof sa);
    sa.dwSize = sizeof sa;
    if (SUCCEEDED(IDirectDrawSurface7_Lock(a, NULL, &sa, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                DWORD e = want(x, y), g = pixel(&sa, 32, x, y) & 0xFFFFFF, k, d = 0;
                if (e == NOCHECK) continue;
                for (k = 0; k < 24; k += 8) {
                    DWORD u = (g >> k) & 0xFF, v = (e >> k) & 0xFF, dd_ = u > v ? u - v : v - u;
                    if (dd_ > d) d = dd_;
                }
                if (d > worst) worst = d;
                if (d > tol) {
                    bad++;
                    if (want == want_farplane && y >= 2 && (y - 2) / 5 < FP_ROWS) fp_bad[(y - 2) / 5]++;
                    if (nshow++ < 3) wsprintfA(where + lstrlenA(where), " (%lu,%lu) %06lx/%06lx", x, y, g, e & 0xFFFFFF);
                }
            }
        IDirectDrawSurface7_Unlock(a, NULL);
    } else {
        bad = w * h;
    }
    if (bad && want == want_dxt1 &&
        SUCCEEDED(IDirectDrawSurface7_Lock(a, NULL, &sa, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        DWORD tx, ty;                   /* the card's texels, for working out its decoding */
        for (ty = 0; ty < 8; ty++) {
            char line[200];
            line[0] = 0;
            for (tx = 0; tx < 8; tx++)
                wsprintfA(line + lstrlenA(line), " %06lx", pixel(&sa, 32, tx * 8 + 4, ty * 5 + 2) & 0xFFFFFF);
            say("  DXT1 texels row %lu:%s", ty, line);
        }
        IDirectDrawSurface7_Unlock(a, NULL);
    }
    if (fp_note)
        say("NOTE %s %s (not counted): %lu pixels differ from the rows drawn whole", phase, name, bad);
    else
        check(!bad, "%s %s (exact): %lu pixels differ by more than %lu (worst %lu)%s%s", phase, name, bad, tol, worst,
              nshow ? "; HAL/expected at" : "", where);
    IDirectDrawSurface7_Release(a);
}

/* scene_farplane through IDirect3DDevice7 on a 16-bit Z buffer: float
 * depth, no grid (DX7 context) */
static void farplane7(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    const char *ph = phase;
    phase = "D2";
    fp_flags = D3DDP_DONOTCLIP;         /* scene_farplane: CLIPPING FALSE (DX7 ignores the flag) */
    expect_scene(dd, d3d, scene_farplane, "XYZRHW depths at 1.0 and outside [0, 1], CLIPPING FALSE (drawn, clamped "
                 "to [0, 1])", want_farplane, 0);
    fp_report();
    fp_flags = 0;                       /* CLIPPING TRUE: the runtime clips them first */
    fp_note = TRUE;
    expect_scene(dd, d3d, scene_farplane, "XYZRHW depths at 1.0 and outside [0, 1], CLIPPING TRUE", want_farplane, 0);
    fp_note = FALSE;
    fp_report();
    phase = ph;
}

/* the 8 x 8 grid on the 64 x 40 quad (point sampling; 16-bit formats
 * keep the grid's 0x55 steps up to rounding) */
static DWORD want_point565(DWORD x, DWORD y)
{
    if (x >= 64 || y >= 40) return 0x101010;
    return tx_grid(0, x / 8, y / 5) & 0xFFFFFF;
}

static DWORD rgb_of(float r, float g, float b)
{
    DWORD c[3], i;
    float f[3];
    f[0] = r; f[1] = g; f[2] = b;
    for (i = 0; i < 3; i++) {
        float v = f[i] < 0.0f ? 0.0f : f[i] > 255.0f ? 255.0f : f[i];
        c[i] = (DWORD)(v + 0.5f);
    }
    return c[0] << 16 | c[1] << 8 | c[2];
}

/* bilinear of the 8 x 8 grid, wrapped, on the 64 x 40 quad */
static DWORD want_bilinear(DWORD x, DWORD y)
{
    float u, v, fx, fy, acc[3] = { 0, 0, 0 };
    int x0, y0, i, k;
    if (x >= 64 || y >= 40) return 0x101010;
    u = ((float)x + 0.5f) / 64.0f * 8.0f - 0.5f;
    v = ((float)y + 0.5f) / 40.0f * 8.0f - 0.5f;
    x0 = u < 0 ? -1 : (int)u;
    y0 = v < 0 ? -1 : (int)v;
    fx = u - (float)x0;
    fy = v - (float)y0;
    for (i = 0; i < 4; i++) {
        DWORD t = tx_grid(0, (DWORD)(x0 + (i & 1)) & 7, (DWORD)(y0 + (i >> 1)) & 7);
        float wgt = ((i & 1) ? fx : 1.0f - fx) * ((i >> 1) ? fy : 1.0f - fy);
        for (k = 0; k < 3; k++) acc[k] += wgt * (float)((t >> (16 - 8 * k)) & 0xFF);
    }
    return rgb_of(acc[0], acc[1], acc[2]);
}

/* quads of 32, 16, 8, 4, 2 pixels: levels 0..4 */
static DWORD want_mip(DWORD x, DWORD y)
{
    float x0 = -0.5f, s = 32.0f;
    DWORD i;
    for (i = 0; i < 5; i++, x0 += s + 1.0f, s *= 0.5f)
        if ((float)x > x0 && (float)x < x0 + s && (float)y < -0.5f + s) return tx_levels(i, 0, 0) & 0xFFFFFF;
    return 0x101010;
}

/* LOD 0 + bias 1: level 1; MAXMIPLEVEL 2: level 2 */
static DWORD want_lod(DWORD x, DWORD y)
{
    if (y < 32 && x < 32) return tx_levels(1, 0, 0) & 0xFFFFFF;
    if (y < 32 && x >= 34 && x < 66) return tx_levels(2, 0, 0) & 0xFFFFFF;
    return 0x101010;
}

/* LOD 0.5 with a linear mip filter: levels 0 and 1 half and half */
static DWORD want_miplinear(DWORD x, DWORD y)
{
    if (x <= 22 && y <= 22) return rgb_of(127.5f, 127.5f, 0.0f);
    return 0x101010;
}

/* stage 0: grid x diffuse 406080; stage 1: + red (4 x 4 R5G6B5 level 0) */
static DWORD want_stages(DWORD x, DWORD y)
{
    DWORD t;
    if (x >= 64 || y >= 40) return 0x101010;
    t = tx_grid(0, x / 8, y / 5);
    return rgb_of((float)((t >> 16) & 0xFF) * 64.0f / 255.0f + 255.0f, (float)((t >> 8) & 0xFF) * 96.0f / 255.0f,
                  (float)(t & 0xFF) * 128.0f / 255.0f);
}

/* IDirect3DDevice7::Load (TEXBLT): part of a system-memory texture into
 * the device's texture at an offset, then a whole mip chain */
static void scene_load(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 dst = texture(8, 8, TF_A8R8G8B8, 1, tx_levels),
                         src = texture_in(8, 8, TF_A8R8G8B8, 1, tx_grid, DDSCAPS_SYSTEMMEMORY);
    POINT pt;
    RECT r;
    HRESULT hr;
    if (!dst || !src) return;
    pt.x = 1;
    pt.y = 3;
    SetRect(&r, 2, 2, 6, 5);
    if (FAILED(hr = IDirect3DDevice7_Load(d, dst, &pt, src, &r, 0))) say("Load: %08lx", hr);
    tex_base(d, dst);
    quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

static void scene_load_mip(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 dst = texture(32, 32, TF_A8R8G8B8, 6, tx_grid),
                         src = texture_in(32, 32, TF_A8R8G8B8, 6, tx_levels, DDSCAPS_SYSTEMMEMORY);
    float x = -0.5f, s = 32.0f;
    POINT pt;
    RECT r;
    DWORD i;
    HRESULT hr;
    if (!dst || !src) return;
    pt.x = pt.y = 0;
    SetRect(&r, 0, 0, 32, 32);          /* DX7 refuses a NULL rectangle here (E_INVALIDARG, seen 2026-11-03) */
    if (FAILED(hr = IDirect3DDevice7_Load(d, dst, &pt, src, &r, 0))) say("Load: %08lx", hr);
    tex_base(d, dst);
    tex_state(d, 0, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_POINT);
    for (i = 0; i < 5; i++, x += s + 1.0f, s *= 0.5f) quad(d, x, -0.5f, x + s, -0.5f + s, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

/* ------------------------------------------------- bump mapping */

/* a 4 x 4 bump map of one value in V8U8, L6V5U5 or X8L8V8U8; stage 0
 * BUMPENVMAP(LUMINANCE) moves stage 1's coordinates into the 8 x 8 grid
 * by +1 texel in u and -1 in v (the matrix undoes the format's scale) */
static DWORD scene_bump_fmt;            /* 0 V8U8, 1 L6V5U5, 2 X8L8V8U8 */

/* L6V5U5 texels: du, dv 5-bit two's complement, luminance 6 bits */
#define L6(du, dv, l) ((WORD)((l) << 10 | ((dv) & 31) << 5 | ((du) & 31)))
static const WORD l6_tab[4][4] = {      /* the ends, +-1, odd and even values, every sign pair */
    { L6(0, 0, 0), L6(15, 15, 63), L6(-16, -16, 32), L6(-15, 15, 48) },
    { L6(-1, 1, 1), L6(1, -1, 16), L6(7, -7, 20), L6(-7, 7, 36) },
    { L6(3, -3, 63), L6(-3, 3, 0), L6(8, -8, 32), L6(-8, 8, 62) },
    { L6(12, -12, 5), L6(-12, 12, 40), L6(15, -16, 63), L6(-16, 15, 10) }
};
static BOOL g_bump_tab;                 /* bump_texture: L6V5U5 l6_tab instead of one value */

/* bump_texture's texels into a locked map (zero: all 0) */
static void bump_fill(LPDIRECTDRAWSURFACE7 t, BOOL zero)
{
    DDSURFACEDESC2 sd;
    DWORD x, y;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface7_Lock(t, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) {
        say("bump texture format %lu: Lock failed", scene_bump_fmt);
        return;
    }
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++) {
            BYTE *q = (BYTE *)sd.lpSurface + y * sd.lPitch + x * (scene_bump_fmt == 2 ? 4 : 2);
            if (zero) {
                if (scene_bump_fmt == 2) *(DWORD *)q = 0;
                else *(WORD *)q = 0;
            } else if (scene_bump_fmt == 0) *(WORD *)q = 0xC040;              /* du 64, dv -64 */
            else if (scene_bump_fmt == 1) *(WORD *)q = g_bump_tab ? l6_tab[y][x] : L6(8, -8, 32);
            else *(DWORD *)q = 0x0080C040;                                    /* du 64, dv -64, L 128 */
        }
    IDirectDrawSurface7_Unlock(t, NULL);
}

static LPDIRECTDRAWSURFACE7 bump_texture_in(DWORD mem, BOOL managed, BOOL zero)
{
    DDSURFACEDESC2 sd;
    LPDIRECTDRAWSURFACE7 t = NULL;
    HRESULT hr;
    if (g_ntex == 16) return NULL;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    sd.dwWidth = sd.dwHeight = 4;
    sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | (managed ? 0 : mem);
    if (managed) sd.ddsCaps.dwCaps2 = DDSCAPS2_TEXTUREMANAGE;
    sd.ddpfPixelFormat.dwSize = sizeof sd.ddpfPixelFormat;
    sd.ddpfPixelFormat.dwFlags = DDPF_BUMPDUDV | (scene_bump_fmt ? DDPF_BUMPLUMINANCE : 0);
    sd.ddpfPixelFormat.dwBumpBitCount = scene_bump_fmt == 2 ? 32 : 16;
    sd.ddpfPixelFormat.dwBumpDuBitMask = scene_bump_fmt == 1 ? 0x001F : 0x00FF;
    sd.ddpfPixelFormat.dwBumpDvBitMask = scene_bump_fmt == 1 ? 0x03E0 : 0xFF00;
    sd.ddpfPixelFormat.dwBumpLuminanceBitMask = scene_bump_fmt == 1 ? 0xFC00 : scene_bump_fmt == 2 ? 0x00FF0000 : 0;
    if (FAILED(hr = IDirectDraw7_CreateSurface(g_dd, &sd, &t, NULL))) {
        say("bump texture format %lu: CreateSurface failed (%08lx)", scene_bump_fmt, hr);
        return NULL;
    }
    g_tex[g_ntex++] = t;
    bump_fill(t, zero);
    return t;
}

static LPDIRECTDRAWSURFACE7 bump_texture(void)
{
    return bump_texture_in(g_mem, g_managed, FALSE);
}

static void scene_bump(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 b = bump_texture(), t = texture(8, 8, TF_A8R8G8B8, 1, tx_grid);
    union { float f; DWORD u; } m, z, one;
    if (!b || !t) return;
    tex_base(d, b);
    /* one texel of the grid (1/8) per unit of the format's du/dv: 64/127
     * or 8/15 (L6V5U5's du 8 is 68/127 on the card: 1.004 texels in u,
     * dv -8 is -1/2: 0.94 in v; pixel centres stay inside their texel) */
    m.f = scene_bump_fmt == 1 ? 15.0f / 64.0f : 127.0f / 512.0f;
    z.f = 0.0f;
    one.f = 1.0f;
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLOROP, scene_bump_fmt ? D3DTOP_BUMPENVMAPLUMINANCE
                                                                                : D3DTOP_BUMPENVMAP);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVMAT00, m.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVMAT01, z.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVMAT10, z.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVMAT11, m.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVLSCALE, one.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVLOFFSET, z.u);
    IDirect3DDevice7_SetTexture(d, 1, t);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_TEXCOORDINDEX, 0);
    tex_state(d, 1, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_NONE);
    quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
    IDirect3DDevice7_SetTexture(d, 1, NULL);
}

/* BumpWaves' setup: V8U8 with BUMPENVMAPLUMINANCE (no luminance in the
 * map: L = 1), LSCALE 0.9, stage 1 through the second coordinate set,
 * which is the first moved by +2 texels in u */
static void scene_bump_set1(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 b, t;
    union { float f; DWORD u; } m, z, ls;
    TTLV v[4];
    DWORD i;
    scene_bump_fmt = 0;
    b = bump_texture();
    t = texture(8, 8, TF_A8R8G8B8, 1, tx_grid);
    if (!b || !t) return;
    tex_base(d, b);
    m.f = 127.0f / 512.0f;
    z.f = 0.0f;
    ls.f = 0.9f;
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLOROP, D3DTOP_BUMPENVMAPLUMINANCE);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG2, D3DTA_CURRENT);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVMAT00, m.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVMAT01, z.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVMAT10, z.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVMAT11, m.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVLSCALE, ls.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVLOFFSET, z.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_ADDRESS, D3DTADDRESS_MIRROR);
    IDirect3DDevice7_SetTexture(d, 1, t);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_COLORARG2, D3DTA_CURRENT);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_TEXCOORDINDEX, 1);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_ADDRESS, D3DTADDRESS_MIRROR);
    tex_state(d, 1, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_NONE);
    for (i = 0; i < 4; i++) {
        v[i].x = (i & 1) ? 63.5f : -0.5f;
        v[i].y = (i & 2) ? 39.5f : -0.5f;
        v[i].z = 0.5f;
        v[i].rhw = 1.0f;
        v[i].c = 0xFFFFFFFF;
        v[i].s = 0;
        v[i].u0 = (i & 1) ? 1.0f : 0.0f;
        v[i].v0 = (i & 2) ? 1.0f : 0.0f;
        v[i].u1 = v[i].u0 + 0.25f;
        v[i].v1 = v[i].v0;
    }
    {
        HRESULT hr = IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, TTLV_FVF, v, 4, 0);
        if (FAILED(hr)) say("bump scene: DrawPrimitive %08lx", hr);
    }
    IDirect3DDevice7_SetTexture(d, 1, NULL);
}

/* mirror: texel index k of 8 past the edge comes back as 15 - k */
static DWORD want_bump_set1(DWORD x, DWORD y)
{
    DWORD t, tx = x / 8 + 1 + 2, ty = (y / 5 + 7) & 7;
    if (x >= 64 || y >= 40) return 0x101010;
    if (y / 5 == 0) ty = 0;             /* v - 1/8 below 0 mirrors back onto row 0 */
    if (tx > 7) tx = 15 - tx;
    t = tx_grid(0, tx, ty);
    return rgb_of((float)((t >> 16) & 0xFF) * 0.9f, (float)((t >> 8) & 0xFF) * 0.9f, (float)(t & 0xFF) * 0.9f);
}

static DWORD want_bump(DWORD x, DWORD y)
{
    DWORD t;
    float l = scene_bump_fmt == 1 ? 32.0f / 63.0f : scene_bump_fmt == 2 ? 128.0f / 255.0f : 1.0f;
    if (x >= 64 || y >= 40) return 0x101010;
    t = tx_grid(0, (x / 8 + 1) & 7, (y / 5 + 7) & 7);
    return rgb_of((float)((t >> 16) & 0xFF) * l, (float)((t >> 8) & 0xFF) * l, (float)(t & 0xFF) * l);
}

/* L6V5U5's values (l6_tab, negative and positive du/dv, luminance 0..63):
 * stage 1 samples a 256 x 256 ramp (red = the u texel, green = the v
 * texel, blue 255; clamped, point sampled) at texel (128, 128) from a
 * constant second coordinate set, moved by half of each (du, dv)
 * (BUMPENVMAT 0.5 on the diagonal): the u texel is floor(128.5 + 128 du),
 * so the colour reads the format's value of du and dv to an eighth of a
 * 5-bit step. Left 32 x 32: BUMPENVMAP; right: BUMPENVMAPLUMINANCE
 * (LSCALE 1, LOFFSET 0: times L / 63). The map's texels arrive by
 * g_bump_mode: 0 Lock, 1 a managed texture (the runtime's Blt from its
 * system-memory copy), 2 Load (TEXBLT) from a system-memory map into a
 * map of zeros, 3 a map of zeros drawn once, then written by Lock and
 * drawn again (the converted copy made a second time). */
static DWORD g_bump_mode;
static DWORD tx_ramp(DWORD l, DWORD x, DWORD y)
{
    (void)l;
    return 0xFF0000FF | (x & 255) << 16 | (y & 255) << 8;
}

static void bump_l6_quad(LPDIRECT3DDEVICE7 d, float x0, DWORD op)
{
    TTLV v[4];
    DWORD i;
    HRESULT hr;
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLOROP, op);
    for (i = 0; i < 4; i++) {
        v[i].x = x0 + ((i & 1) ? 32.0f : 0.0f) - 0.5f;
        v[i].y = ((i & 2) ? 32.0f : 0.0f) - 0.5f;
        v[i].z = 0.5f;
        v[i].rhw = 1.0f;
        v[i].c = 0xFFFFFFFF;
        v[i].s = 0;
        v[i].u0 = (i & 1) ? 1.0f : 0.0f;
        v[i].v0 = (i & 2) ? 1.0f : 0.0f;
        v[i].u1 = v[i].v1 = 128.5f / 256.0f;
    }
    if (FAILED(hr = IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, TTLV_FVF, v, 4, 0)))
        say("L6V5U5 scene: DrawPrimitive %08lx", hr);
}

static void scene_bump_l6(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 b, t;
    union { float f; DWORD u; } m, z, one;
    scene_bump_fmt = 1;
    g_bump_tab = TRUE;
    if (g_bump_mode == 2) {
        LPDIRECTDRAWSURFACE7 src = bump_texture_in(DDSCAPS_SYSTEMMEMORY, FALSE, FALSE);
        POINT pt;
        RECT r;
        HRESULT hr;
        b = bump_texture_in(g_mem, FALSE, TRUE);
        if (b && src) {
            pt.x = pt.y = 0;
            SetRect(&r, 0, 0, 4, 4);
            if (FAILED(hr = IDirect3DDevice7_Load(d, b, &pt, src, &r, 0))) say("L6V5U5 scene: Load %08lx", hr);
        }
    } else {
        b = bump_texture_in(g_mem, g_bump_mode == 1, g_bump_mode == 3);
    }
    t = texture(256, 256, TF_A8R8G8B8, 1, tx_ramp);
    if (!b || !t) {
        g_bump_tab = FALSE;
        return;
    }
    tex_base(d, b);
    m.f = 0.5f;
    z.f = 0.0f;
    one.f = 1.0f;
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVMAT00, m.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVMAT01, z.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVMAT10, z.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVMAT11, m.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVLSCALE, one.u);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_BUMPENVLOFFSET, z.u);
    IDirect3DDevice7_SetTexture(d, 1, t);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_TEXCOORDINDEX, 1);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_ADDRESS, D3DTADDRESS_CLAMP);
    tex_state(d, 1, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_NONE);
    if (g_bump_mode == 3) {             /* the zeros' copy first */
        bump_l6_quad(d, 0.0f, D3DTOP_BUMPENVMAP);
        bump_fill(b, FALSE);
    }
    bump_l6_quad(d, 0.0f, D3DTOP_BUMPENVMAP);
    bump_l6_quad(d, 32.0f, D3DTOP_BUMPENVMAPLUMINANCE);
    IDirect3DDevice7_SetTextureStageState(d, 1, D3DTSS_ADDRESS, D3DTADDRESS_WRAP);
    IDirect3DDevice7_SetTexture(d, 1, NULL);
    g_bump_tab = FALSE;
}

/* D3D's value of a 5-bit du/dv as Windows drivers read it (hal32/d3d/
 * texconv.h: 15 -> 1, -16 -> -1, negative v / 16, positive v / 15) */
static float d3d_s5(DWORD v)
{
    int s = (v & 16) ? (int)(v & 31) - 32 : (int)(v & 31);
    return s < 0 ? (float)s / 16.0f : (float)s / 15.0f;
}

static float ramp_texel(float d)        /* the ramp's texel at 128.5 / 256 + d / 2, clamped */
{
    float t = (float)(int)(128.5f + 128.0f * d + 1024.0f) - 1024.0f;    /* floor */
    return t < 0.0f ? 0.0f : t > 255.0f ? 255.0f : t;
}

static DWORD want_bump_l6(DWORD x, DWORD y)
{
    DWORD t;
    float r, g, l;
    if (x >= 64 || y >= 32) return 0x101010;
    t = l6_tab[y / 8][(x & 31) / 8];
    r = ramp_texel(d3d_s5(t));
    g = ramp_texel(d3d_s5(t >> 5));
    l = x < 32 ? 1.0f : (float)(t >> 10) / 63.0f;
    return rgb_of(r * l, g * l, 255.0f * l);
}

/* ------------------------------------------------- colour keying */

/* D3DRENDERSTATE_COLORKEYENABLE with a source-keyed texture (DDSD_CKSRCBLT
 * or a later SetColorKey): texels matching the key are not drawn, so the
 * untextured background quad shows there, the texture everywhere else
 * (hal32/design.md "Colour keying"). The 8 x 8 texture is the grid with
 * the key's magenta on every third diagonal (the grid's own texel (3, 6)
 * is magenta too); in A8R8G8B8 the key texels in odd columns have alpha
 * 0x80, which is not the key (alpha is part of it: Windows, Wine ddraw4.c
 * test_ck_rgba). ck_mode: 0 the key from CreateSurface, 1 none at
 * CreateSurface, SetColorKey(magenta) before the left half's draw and
 * SetColorKey(green, texel (4, 1)) before the right half's, 2 bilinear
 * filtering of 2 x 2 key blocks (a pixel whose four texels are all key is
 * discarded, one with none is the blend, the ones between are not judged:
 * shader/frontend/design.md section 6 item 13), 3 the keyed quad in front with
 * Z on, then a yellow quad behind it (a discarded pixel writes no depth:
 * yellow at the key texels), 4 a managed texture (the runtime's video-memory
 * copy) */
#define CK_BG   0xFF2080F0
#define CK_KEY  0xFFFF00FF
#define CK_KEY2 0xFF00FF00
static DWORD ck_fmt = TF_X8R8G8B8, ck_mode;
static BOOL ck_enable;

static DWORD tx_keyed(DWORD l, DWORD x, DWORD y)
{
    if (ck_mode == 2) return ((x / 2 + y / 2) & 1) ? CK_KEY : tx_grid(l, x, y);
    if ((x + y) % 3 == 0) return (ck_fmt == TF_A8R8G8B8 && (x & 1)) ? 0x80FF00FF : CK_KEY;
    return tx_grid(l, x, y);
}

/* an ARGB colour as format f holds it (the top bits, as fill_level writes it) */
static DWORD ck_raw(DWORD argb, DWORD f)
{
    return field(argb >> 16 & 0xFF, tfmt[f].r) | field(argb >> 8 & 0xFF, tfmt[f].g) | field(argb & 0xFF, tfmt[f].b) |
           field(argb >> 24, tfmt[f].a);
}

static void ck_quad(LPDIRECT3DDEVICE7 d, float x0, float x1, float u0, float u1, float z, DWORD color)
{
    TTLV v[4];
    DWORD i;
    for (i = 0; i < 4; i++) {
        v[i].x = (i & 1) ? x1 : x0;
        v[i].y = (i & 2) ? 39.5f : -0.5f;
        v[i].z = z;
        v[i].rhw = 1.0f;
        v[i].c = color;
        v[i].s = 0;
        v[i].u0 = v[i].u1 = (i & 1) ? u1 : u0;
        v[i].v0 = v[i].v1 = (i & 2) ? 1.0f : 0.0f;
    }
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, TTLV_FVF, v, 4, 0);
}

static void ck_set(LPDIRECTDRAWSURFACE7 t, DWORD argb)
{
    DDCOLORKEY ck;
    HRESULT hr;
    ck.dwColorSpaceLowValue = ck.dwColorSpaceHighValue = ck_raw(argb, ck_fmt);
    if (FAILED(hr = IDirectDrawSurface7_SetColorKey(t, DDCKEY_SRCBLT, &ck))) say("SetColorKey %08lx: %08lx", argb, hr);
}

static void scene_ckey(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t;
    base_state(d);
    if (ck_mode != 3) ck_quad(d, -0.5f, 63.5f, 0.0f, 1.0f, 0.5f, CK_BG);
    g_ckey_on = ck_mode != 1;
    g_ckey = ck_raw(CK_KEY, ck_fmt);
    g_managed = ck_mode == 4;
    t = texture(8, 8, ck_fmt, 1, tx_keyed);
    g_ckey_on = g_managed = FALSE;
    if (!t) return;
    tex_base(d, t);
    if (ck_mode == 2) tex_state(d, 0, D3DTFG_LINEAR, D3DTFN_LINEAR, D3DTFP_NONE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_COLORKEYENABLE, ck_enable);
    if (ck_mode == 1) {
        ck_set(t, CK_KEY);
        ck_quad(d, -0.5f, 31.5f, 0.0f, 0.5f, 0.5f, 0xFFFFFFFF);
        ck_set(t, CK_KEY2);
        ck_quad(d, 31.5f, 63.5f, 0.5f, 1.0f, 0.5f, 0xFFFFFFFF);
    } else if (ck_mode == 3) {
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, TRUE);
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
        ck_quad(d, -0.5f, 63.5f, 0.0f, 1.0f, 0.25f, 0xFFFFFFFF);
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_COLORKEYENABLE, FALSE);
        IDirect3DDevice7_SetTexture(d, 0, NULL);
        base_state(d);
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, TRUE);
        ck_quad(d, -0.5f, 63.5f, 0.0f, 1.0f, 0.75f, 0xFFFFFF00);
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, FALSE);
    } else {
        ck_quad(d, -0.5f, 63.5f, 0.0f, 1.0f, 0.5f, 0xFFFFFFFF);
    }
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_COLORKEYENABLE, FALSE);
}

static BOOL ck_is_key(DWORD argb, DWORD key)
{
    return ck_raw(argb, ck_fmt) == ck_raw(key, ck_fmt);
}

/* bilinear (mode 2): all four texels key -> background, none -> their
 * blend, else not judged */
static DWORD want_ckey_linear(DWORD x, DWORD y)
{
    float u = ((float)x + 0.5f) / 64.0f * 8.0f - 0.5f, v = ((float)y + 0.5f) / 40.0f * 8.0f - 0.5f, fx, fy;
    float acc[3] = { 0, 0, 0 };
    int x0 = u < 0 ? -1 : (int)u, y0 = v < 0 ? -1 : (int)v, i, k, nkey = 0;
    fx = u - (float)x0;
    fy = v - (float)y0;
    for (i = 0; i < 4; i++) {
        DWORD t = tx_keyed(0, (DWORD)(x0 + (i & 1)) & 7, (DWORD)(y0 + (i >> 1)) & 7);
        float w = ((i & 1) ? fx : 1.0f - fx) * ((i >> 1) ? fy : 1.0f - fy);
        if (ck_is_key(t, CK_KEY)) nkey++;
        for (k = 0; k < 3; k++) acc[k] += w * (float)((t >> (16 - 8 * k)) & 0xFF);
    }
    if (nkey == 4) return CK_BG & 0xFFFFFF;
    if (nkey) return NOCHECK;
    return rgb_of(acc[0], acc[1], acc[2]);
}

static DWORD want_ckey(DWORD x, DWORD y)
{
    DWORD t;
    if (x >= 64 || y >= 40) return 0x101010;
    if (ck_mode == 2) return ck_enable ? want_ckey_linear(x, y) : NOCHECK;
    t = tx_keyed(0, x / 8, y / 5);
    /* mode 1: both quads are in one DrawPrimitives2 batch, which the runtime
     * flushes after the second SetColorKey, so both draw with CK_KEY2 (the
     * RGB device does the same; VM 2026-11-10: HAL and RGB identical) */
    if (ck_enable && ck_is_key(t, ck_mode == 1 ? CK_KEY2 : CK_KEY))
        return ck_mode == 3 ? 0xFFFF00 : CK_BG & 0xFFFFFF;
    return t & 0xFFFFFF;
}

/* `d3dtest ckey` runs these and the legacy interfaces' (l_ckey_scenes) */
static void d3_ckey(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    static const struct { DWORD fmt, mode; BOOL on, rgb; DWORD tol; const char *name; } s[] = {
        { TF_X8R8G8B8, 0, TRUE, TRUE, 0, "colour key, X8R8G8B8, point" },
        { TF_R5G6B5, 0, TRUE, TRUE, 8, "colour key, R5G6B5, point" },
        { TF_A8R8G8B8, 0, TRUE, FALSE, 0, "colour key, A8R8G8B8 (alpha is part of the key)" },
        { TF_X8R8G8B8, 0, FALSE, TRUE, 0, "COLORKEYENABLE off, keyed texture" },
        { TF_R5G6B5, 0, FALSE, TRUE, 8, "COLORKEYENABLE off, keyed R5G6B5 texture" },
        { TF_X8R8G8B8, 1, TRUE, TRUE, 0, "SetColorKey after creation, another key for the second draw" },
        { TF_R5G6B5, 1, TRUE, TRUE, 8, "SetColorKey after creation, R5G6B5" },
        { TF_X8R8G8B8, 2, TRUE, FALSE, 1, "colour key, bilinear filtering" },
        { TF_X8R8G8B8, 3, TRUE, TRUE, 0, "keyed texels write no depth" },
        { TF_X8R8G8B8, 4, TRUE, FALSE, 0, "colour key, managed texture" },
    };
    DWORD i;
    const char *ph = phase;
    phase = "CK";
    for (i = 0; i < sizeof s / sizeof s[0]; i++) {
        ck_fmt = s[i].fmt;
        ck_mode = s[i].mode;
        ck_enable = s[i].on;
        expect_scene(dd, d3d, scene_ckey, s[i].name, want_ckey, s[i].tol);
        if (s[i].rgb) compare_scene(dd, d3d, scene_ckey, s[i].name, s[i].tol);
    }
    ck_fmt = TF_X8R8G8B8;
    ck_mode = 0;
    phase = ph;
}

/* ------------------------------------------------- cube maps */

/* a 4 x 4 cube map, texel (x, y) of face f = (40 f, 60 x + 30, 60 y + 30) */
static DWORD cube_texel(DWORD f, DWORD x, DWORD y)
{
    return 0xFF000000 | (40 * f) << 16 | (60 * x + 30) << 8 | (60 * y + 30);
}

static LPDIRECTDRAWSURFACE7 cube_texture(void)
{
    DDSURFACEDESC2 sd;
    LPDIRECTDRAWSURFACE7 s = NULL;
    DWORD f, x, y;
    if (g_ntex == 16) return NULL;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    sd.dwWidth = sd.dwHeight = 4;
    sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_COMPLEX | g_mem;
    sd.ddsCaps.dwCaps2 = DDSCAPS2_CUBEMAP | DDSCAPS2_CUBEMAP_ALLFACES;
    sd.ddpfPixelFormat.dwSize = sizeof sd.ddpfPixelFormat;
    sd.ddpfPixelFormat.dwFlags = DDPF_RGB | DDPF_ALPHAPIXELS;
    sd.ddpfPixelFormat.dwRGBBitCount = 32;
    sd.ddpfPixelFormat.dwRBitMask = 0x00FF0000;
    sd.ddpfPixelFormat.dwGBitMask = 0x0000FF00;
    sd.ddpfPixelFormat.dwBBitMask = 0x000000FF;
    sd.ddpfPixelFormat.dwRGBAlphaBitMask = 0xFF000000;
    if (FAILED(IDirectDraw7_CreateSurface(g_dd, &sd, &s, NULL))) {
        say("cube texture: CreateSurface failed");
        return NULL;
    }
    g_tex[g_ntex++] = s;
    for (f = 0; f < 6; f++) {
        LPDIRECTDRAWSURFACE7 face = s;
        DDSURFACEDESC2 ld;
        if (f) {
            DDSCAPS2 caps;
            ZeroMemory(&caps, sizeof caps);
            caps.dwCaps = DDSCAPS_TEXTURE;
            caps.dwCaps2 = DDSCAPS2_CUBEMAP_POSITIVEX << f;
            if (FAILED(IDirectDrawSurface7_GetAttachedSurface(s, &caps, &face))) continue;
        }
        ZeroMemory(&ld, sizeof ld);
        ld.dwSize = sizeof ld;
        if (SUCCEEDED(IDirectDrawSurface7_Lock(face, NULL, &ld, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) {
            for (y = 0; y < 4; y++)
                for (x = 0; x < 4; x++) *(DWORD *)((BYTE *)ld.lpSurface + y * ld.lPitch + 4 * x) = cube_texel(f, x, y);
            IDirectDrawSurface7_Unlock(face, NULL);
        }
        if (f) IDirectDrawSurface7_Release(face);
    }
    return s;
}

typedef struct { float x, y, z, rhw; DWORD c, s; float u, v, w; } CTLV;
#define CTLV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE3(0))

/* the direction for face f with face coordinates (a, b) = (sc, tc) / |ma|
 * of D3D's cube addressing */
static void cube_dir(DWORD f, float a, float b, float *d)
{
    switch (f) {
    case 0: d[0] = 1; d[1] = -b; d[2] = -a; break;
    case 1: d[0] = -1; d[1] = -b; d[2] = a; break;
    case 2: d[0] = a; d[1] = 1; d[2] = b; break;
    case 3: d[0] = a; d[1] = -1; d[2] = -b; break;
    case 4: d[0] = a; d[1] = -b; d[2] = 1; break;
    default: d[0] = -a; d[1] = -b; d[2] = -1; break;
    }
}

/* face f on a 22 x 20 quad at column f % 3, row f / 3, (a, b) from -0.9 to 0.9 */
static void scene_cube(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = cube_texture();
    DWORD f, i;
    if (!t) return;
    tex_base(d, t);
    for (f = 0; f < 6; f++) {
        CTLV v[4];
        float x0 = 0.5f + 23.0f * (float)(f % 3), y0 = 0.5f + 22.0f * (float)(f / 3);
        for (i = 0; i < 4; i++) {
            float a = (i & 1) ? 0.9f : -0.9f, b = (i & 2) ? 0.9f : -0.9f, dir[3];
            cube_dir(f, a, b, dir);
            v[i].x = x0 + ((i & 1) ? 22.0f : 0.0f);
            v[i].y = y0 + ((i & 2) ? 20.0f : 0.0f);
            v[i].z = 0.5f;
            v[i].rhw = 1.0f;
            v[i].c = 0xFFFFFFFF;
            v[i].s = 0;
            v[i].u = dir[0];
            v[i].v = dir[1];
            v[i].w = dir[2];
        }
        IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, CTLV_FVF, v, 4, 0);
    }
}

static DWORD want_cube(DWORD x, DWORD y)
{
    DWORD f;
    for (f = 0; f < 6; f++) {
        DWORD x0 = 1 + 23 * (f % 3), y0 = 1 + 22 * (f / 3);
        if (x >= x0 && x < x0 + 22 && y >= y0 && y < y0 + 20) {
            float a = -0.9f + 1.8f * ((float)(x - x0) + 0.5f) / 22.0f, b = -0.9f + 1.8f * ((float)(y - y0) + 0.5f) / 20.0f;
            return cube_texel(f, (DWORD)((a + 1.0f) * 2.0f), (DWORD)((b + 1.0f) * 2.0f)) & 0xFFFFFF;
        }
    }
    return 0x101010;
}

/* A mip level and a cube face set as textures on their own. DX7's
 * SetTexture accepts any surface of a chain, but for a mip level or a
 * cube face the runtime binds no texture: the HAL gets texture handle 0
 * (the card, 2026-11-10: "texture handle 0", logged once per context),
 * and the stage reads as untextured, here the white diffuse colour. The
 * scene checks that, around what must still be right: the 32 x 32
 * tx_levels chain at level 0 (red, pixels 0..31); its level 2 on its own
 * at 34..41 x 0..7 and 44..47 x 0..3 (white); the 4 x 4 cube map sampled
 * as a cube once (face 0 texel 1, 1 at 53..56 x 10..13), then its face 2
 * (+Y) on its own at 34..49 x 10..25 (white). A SetTexture the runtime
 * refuses is an info line and its part unchecked. */
static BOOL sub_level_ok, sub_face_ok;
static void scene_sub_texture(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture(32, 32, TF_A8R8G8B8, 6, tx_levels), c = cube_texture(), l1 = NULL, l2 = NULL,
                         face = NULL;
    DDSCAPS2 caps;
    HRESULT hr;
    DWORD i;
    sub_level_ok = sub_face_ok = FALSE;
    if (!t || !c) return;
    tex_base(d, t);
    tex_state(d, 0, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_POINT);
    quad(d, -0.5f, -0.5f, 31.5f, 31.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
    ZeroMemory(&caps, sizeof caps);
    caps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP;
    if (SUCCEEDED(IDirectDrawSurface7_GetAttachedSurface(t, &caps, &l1)))
        IDirectDrawSurface7_GetAttachedSurface(l1, &caps, &l2);
    if (l2) {
        hr = IDirect3DDevice7_SetTexture(d, 0, l2);
        if (SUCCEEDED(hr)) {
            sub_level_ok = TRUE;
            quad(d, 33.5f, -0.5f, 41.5f, 7.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
            quad(d, 43.5f, -0.5f, 47.5f, 3.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
        } else
            say("info: sub-textures: SetTexture of mip level 2 refused (%08lx)", hr);
    } else
        say("info: sub-textures: mip level 2 not found");
    IDirect3DDevice7_SetTexture(d, 0, c);
    tex_state(d, 0, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_NONE);
    {
        CTLV v[4];
        float dir[3];
        cube_dir(0, -0.5f, -0.5f, dir);
        for (i = 0; i < 4; i++) {
            v[i].x = 52.5f + ((i & 1) ? 4.0f : 0.0f);
            v[i].y = 9.5f + ((i & 2) ? 4.0f : 0.0f);
            v[i].z = 0.5f;
            v[i].rhw = 1.0f;
            v[i].c = 0xFFFFFFFF;
            v[i].s = 0;
            v[i].u = dir[0];
            v[i].v = dir[1];
            v[i].w = dir[2];
        }
        IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, CTLV_FVF, v, 4, 0);
    }
    ZeroMemory(&caps, sizeof caps);
    caps.dwCaps = DDSCAPS_TEXTURE;
    caps.dwCaps2 = DDSCAPS2_CUBEMAP_POSITIVEY;
    if (SUCCEEDED(IDirectDrawSurface7_GetAttachedSurface(c, &caps, &face))) {
        hr = IDirect3DDevice7_SetTexture(d, 0, face);
        if (SUCCEEDED(hr)) {
            sub_face_ok = TRUE;
            quad(d, 33.5f, 9.5f, 49.5f, 25.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
        } else
            say("info: sub-textures: SetTexture of cube face +Y refused (%08lx)", hr);
    } else
        say("info: sub-textures: cube face +Y not found");
    IDirect3DDevice7_SetTexture(d, 0, NULL);
    if (face) IDirectDrawSurface7_Release(face);
    if (l2) IDirectDrawSurface7_Release(l2);
    if (l1) IDirectDrawSurface7_Release(l1);
}

static DWORD want_sub_texture(DWORD x, DWORD y)
{
    if (x < 32 && y < 32) return tx_levels(0, 0, 0) & 0xFFFFFF;
    if (x >= 34 && x < 42 && y < 8) return sub_level_ok ? 0xFFFFFF : NOCHECK;
    if (x >= 44 && x < 48 && y < 4) return sub_level_ok ? 0xFFFFFF : NOCHECK;
    if (x >= 53 && x < 57 && y >= 10 && y < 14) return cube_texel(0, 1, 1) & 0xFFFFFF;
    if (x >= 34 && x < 50 && y >= 10 && y < 26) return sub_face_ok ? 0xFFFFFF : NOCHECK;
    return 0x101010;
}

/* ------------------------------------------------- DXT (compressed) */

/* block (bx, by) of level l, 8 or 16 bytes */
typedef void (*BLOCKS)(DWORD l, DWORD bx, DWORD by, BYTE *out);

static LPDIRECTDRAWSURFACE7 texture_dxt(DWORD w, DWORD h, DWORD fourcc, DWORD levels, BLOCKS bf)
{
    DDSURFACEDESC2 sd;
    LPDIRECTDRAWSURFACE7 s = NULL, l;
    DDSCAPS2 caps;
    DWORD i, bs = fourcc == MAKEFOURCC('D', 'X', 'T', '1') ? 8 : 16;
    HRESULT hr;
    if (g_ntex == 16) return NULL;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | (levels > 1 ? DDSD_MIPMAPCOUNT : 0);
    sd.dwWidth = w;
    sd.dwHeight = h;
    sd.dwMipMapCount = levels;
    sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | g_mem | (levels > 1 ? DDSCAPS_MIPMAP | DDSCAPS_COMPLEX : 0);
    sd.ddpfPixelFormat.dwSize = sizeof sd.ddpfPixelFormat;
    sd.ddpfPixelFormat.dwFlags = DDPF_FOURCC;
    sd.ddpfPixelFormat.dwFourCC = fourcc;
    if (FAILED(hr = IDirectDraw7_CreateSurface(g_dd, &sd, &s, NULL))) {
        say("texture %lux%lu %.4s, %lu levels: CreateSurface %08lx", w, h, (const char *)&fourcc, levels, hr);
        return NULL;
    }
    g_tex[g_ntex++] = s;
    l = s;
    IDirectDrawSurface7_AddRef(l);
    for (i = 0; i < levels && l; i++) {
        LPDIRECTDRAWSURFACE7 next = NULL;
        DDSURFACEDESC2 ld;
        ZeroMemory(&ld, sizeof ld);
        ld.dwSize = sizeof ld;
        if (SUCCEEDED(IDirectDrawSurface7_Lock(l, NULL, &ld, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) {
            DWORD nbx = (ld.dwWidth + 3) / 4, nby = (ld.dwHeight + 3) / 4, x, y;
            if (i == 0 && (ld.dwFlags & DDSD_LINEARSIZE) && ld.dwLinearSize != nbx * nby * bs)
                say("NOTE %.4s %lux%lu: linear size %lu, expected %lu", (const char *)&fourcc, w, h, ld.dwLinearSize,
                    nbx * nby * bs);
            for (y = 0; y < nby; y++)   /* blocks packed row after row */
                for (x = 0; x < nbx; x++) bf(i, x, y, (BYTE *)ld.lpSurface + (y * nbx + x) * bs);
            IDirectDrawSurface7_Unlock(l, NULL);
        }
        ZeroMemory(&caps, sizeof caps);
        caps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP;
        if (i + 1 < levels) IDirectDrawSurface7_GetAttachedSurface(l, &caps, &next);
        IDirectDrawSurface7_Release(l);
        l = next;
    }
    if (l) IDirectDrawSurface7_Release(l);
    return s;
}

static void put16(BYTE *p, DWORD v) { p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); }
static void put32(BYTE *p, DWORD v) { put16(p, v & 0xFFFF); put16(p + 2, v >> 16); }

/* 565 -> 8-bit channels by bit replication */
static DWORD rgb565(DWORD c)
{
    DWORD r = c >> 11, g = (c >> 5) & 63, b = c & 31;
    return (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
}

/* DXT1 colour blocks of the 8 x 8 texture: block 0 and 3 have four
 * colours (c0 > c1), 1 and 2 three and transparent black (c0 <= c1);
 * texel (x, y) of a block uses index (x + y) & 3 */
static const DWORD dxt1_c[4][2] = { { 0xF800, 0x001F }, { 0x07E0, 0xFFE0 }, { 0x0010, 0x8410 }, { 0xFFFF, 0x0000 } };

static void dxt1_colors(DWORD l, DWORD bx, DWORD by, BYTE *out)
{
    DWORD k = by * 2 + bx, idx = 0, i;
    (void)l;
    for (i = 0; i < 16; i++) idx |= (((i & 3) + (i >> 2)) & 3) << (2 * i);
    put16(out, dxt1_c[k][0]);
    put16(out + 2, dxt1_c[k][1]);
    put32(out + 4, idx);
}

/* The G92's DXT1 decoding (measured 2026-11-03, docs/history/hardware-2026-12-13.md): red and blue
 * interpolated from the 5-bit values, (2a + b) * 22 / 8 (four colours)
 * or (a + b) * 33 / 8 (three); green from the expanded 8-bit values with
 * weights 80/256 and 128/256 and its own rounding. It is the decoder
 * rgbcx calls cBC1NVidia; the plain thirds of the format description
 * are up to 5 levels off in green. */
static int cdiv(int a, int b) { return a / b; }          /* C truncation, as written */

static DWORD dxt1_texel(DWORD x, DWORD y)
{
    DWORD k = (y / 4) * 2 + x / 4, i = ((x & 3) + (y & 3)) & 3, c0 = dxt1_c[k][0], c1 = dxt1_c[k][1];
    int r0 = (int)(c0 >> 11), g0 = (int)((c0 >> 5) & 63), b0 = (int)(c0 & 31);
    int r1 = (int)(c1 >> 11), g1 = (int)((c1 >> 5) & 63), b1 = (int)(c1 & 31);
    int G0 = g0 << 2 | g0 >> 4, G1 = g1 << 2 | g1 >> 4, gd = G1 - G0, r, g, b;
    if (i == 0) return rgb565(c0);
    if (i == 1) return rgb565(c1);
    if (c0 > c1) {
        if (i == 2) {
            r = (2 * r0 + r1) * 22 / 8;
            g = cdiv(256 * G0 + cdiv(gd, 4) + 128 + gd * 80, 256);
            b = (2 * b0 + b1) * 22 / 8;
        } else {
            r = (2 * r1 + r0) * 22 / 8;
            g = cdiv(256 * G1 - cdiv(gd, 4) + 128 - gd * 80, 256);
            b = (2 * b1 + b0) * 22 / 8;
        }
    } else {
        if (i == 3) return 0;           /* transparent black */
        r = (r0 + r1) * 33 / 8;
        g = cdiv(256 * G0 + cdiv(gd, 4) + 128 + gd * 128, 256);
        b = (b0 + b1) * 33 / 8;
    }
    return (DWORD)r << 16 | (DWORD)g << 8 | (DWORD)b;
}

static void scene_dxt1(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture_dxt(8, 8, MAKEFOURCC('D', 'X', 'T', '1'), 1, dxt1_colors);
    if (!t) return;
    tex_base(d, t);
    quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

static DWORD want_dxt1(DWORD x, DWORD y)
{
    if (x >= 64 || y >= 40) return 0x101010;
    return dxt1_texel(x / 8, y / 5);
}

/* a 32 x 32 DXT1 chain, a solid colour per level (565-exact) */
static void dxt1_levels(DWORD l, DWORD bx, DWORD by, BYTE *out)
{
    static const DWORD c[6] = { 0xF800, 0x07E0, 0x001F, 0xFFE0, 0x07FF, 0xF81F };
    (void)bx;
    (void)by;
    put16(out, c[l % 6]);
    put16(out + 2, c[l % 6]);
    put32(out + 4, 0);
}

static void scene_dxt1_mip(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture_dxt(32, 32, MAKEFOURCC('D', 'X', 'T', '1'), 6, dxt1_levels);
    float x = -0.5f, s = 32.0f;
    DWORD i;
    if (!t) return;
    tex_base(d, t);
    tex_state(d, 0, D3DTFG_POINT, D3DTFN_POINT, D3DTFP_POINT);
    for (i = 0; i < 5; i++, x += s + 1.0f, s *= 0.5f) quad(d, x, -0.5f, x + s, -0.5f + s, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

/* DXT3: explicit 4-bit alpha a = (x + 4y) & 15; DXT5: alpha0 = 0xF0,
 * alpha1 = 0x30, index (x + y) & 7. Shown as grey (ALPHAREPLICATE). */
static void dxt3_alpha(DWORD l, DWORD bx, DWORD by, BYTE *out)
{
    DWORD i;
    (void)l;
    (void)bx;
    (void)by;
    for (i = 0; i < 16; i += 2) out[i / 2] = (BYTE)((((i & 3) + 4 * (i >> 2)) & 15) | ((((i + 1) & 3) + 4 * ((i + 1) >> 2)) & 15) << 4);
    put16(out + 8, 0xFFFF);
    put16(out + 10, 0xFFFF);
    put32(out + 12, 0);
}

static void dxt5_alpha(DWORD l, DWORD bx, DWORD by, BYTE *out)
{
    DWORD i, b;
    (void)l;
    (void)bx;
    (void)by;
    ZeroMemory(out, 16);
    out[0] = 0xF0;
    out[1] = 0x30;
    for (i = 0; i < 16; i++) {          /* 48 bits of 3-bit indices from byte 2 */
        DWORD v = ((i & 3) + (i >> 2)) & 7;
        for (b = 0; b < 3; b++)
            if ((v >> b) & 1) out[2 + (3 * i + b) / 8] |= (BYTE)(1u << ((3 * i + b) % 8));
    }
    put16(out + 8, 0xFFFF);
    put16(out + 10, 0xFFFF);
}

static DWORD scene_fourcc;
/* DXT2/DXT4 are DXT3/DXT5 with premultiplied colour: the same blocks, decoded the same */
#define DXT23(fc) ((fc) == MAKEFOURCC('D', 'X', 'T', '2') || (fc) == MAKEFOURCC('D', 'X', 'T', '3'))
static void scene_dxt_alpha(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture_dxt(4, 4, scene_fourcc, 1,
                                         DXT23(scene_fourcc) ? dxt3_alpha : dxt5_alpha);
    if (!t) return;
    tex_base(d, t);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE | D3DTA_ALPHAREPLICATE);
    quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

static DWORD want_dxt_alpha(DWORD x, DWORD y)
{
    DWORD tx, ty, a;
    if (x >= 64 || y >= 40) return 0x101010;
    tx = x / 16;
    ty = y / 10;
    if (DXT23(scene_fourcc)) {
        a = ((tx + 4 * ty) & 15) * 17;
    } else {
        DWORD i = (tx + ty) & 7;
        a = i == 0 ? 0xF0 : i == 1 ? 0x30 : ((8 - i) * 0xF0 + (i - 1) * 0x30 + 3) / 7;
    }
    return a << 16 | a << 8 | a;
}


/* ------------------------------------------------------------- anisotropic filtering (T9)
 * The DX7 path of d3d8test's aniso_tests (that file has the geometry and
 * the reasoning): a 128x128 floor seen at a steep angle (rhw 1 at the
 * bottom, 0.25 at the top; u 0..1 across, v 0..8 up: a footprint ratio of
 * 2 at the bottom to 32 at the top), a texture of vertical stripes two
 * texels wide whose level 2 and up are grey; the stripes' contrast in
 * four bands of rows at 1x..16x on the HAL device (the software devices
 * do not filter anisotropically, so nothing to compare with); MAXANISOTROPY
 * 1 must be trilinear. D3DTFN_ANISOTROPIC and D3DTFG_ANISOTROPIC are the
 * DX7 numbers the HAL reads directly. */
#define AN_W 128
#define AN_H 128
static DWORD an_img[7][AN_H][AN_W];
static DWORD an_mag, an_min, an_level;
static const struct { int y0, y1, n; const char *what; } an_bands[4] = {
    { 81, 125, 2, "ratio 2.1-3.8" }, { 46, 76, 4, "ratio 4.2-7.3" }, { 20, 41, 8, "ratio 8.4-14.6" },
    { 1, 15, 16, "ratio 18-30" },
};

static DWORD tx_stripes(DWORD l, DWORD x, DWORD y)
{
    (void)y;
    if (l == 0) return (x >> 1) & 1 ? 0xFF000000 : 0xFFFFFFFF;
    if (l == 1) return x & 1 ? 0xFF000000 : 0xFFFFFFFF;
    return 0xFF808080;
}

static void scene_aniso(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture(128, 128, TF_A8R8G8B8, 8, tx_stripes);
    TTLV v[4];
    DWORD i;
    if (!t) return;
    tex_base(d, t);
    tex_state(d, 0, an_mag, an_min, D3DTFP_LINEAR);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_MAXANISOTROPY, an_level);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
    for (i = 0; i < 4; i++) {
        v[i].x = (i & 1) ? (float)AN_W : 0.0f;
        v[i].y = (i & 2) ? (float)AN_H : 0.0f;
        v[i].z = 0.5f;
        v[i].rhw = (i & 2) ? 1.0f : 0.25f;
        v[i].c = 0xFFFFFFFF;
        v[i].s = 0;
        v[i].u0 = v[i].u1 = (i & 1) ? 1.0f : 0.0f;
        v[i].v0 = v[i].v1 = (i & 2) ? 0.0f : 8.0f;
    }
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, TTLV_FVF, v, 4, 0);
}

static BOOL aniso_draw(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, DWORD mag, DWORD min, DWORD level, int k)
{
    LPDIRECTDRAWSURFACE7 a;
    DDSURFACEDESC2 sd;
    DWORD x, y;
    an_mag = mag;
    an_min = min;
    an_level = level;
    if (!render(dd, d3d, g_hal, DDSCAPS_VIDEOMEMORY, NULL, AN_W, AN_H, scene_aniso, &a)) return FALSE;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface7_Lock(a, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        IDirectDrawSurface7_Release(a);
        return FALSE;
    }
    for (y = 0; y < AN_H; y++)
        for (x = 0; x < AN_W; x++) an_img[k][y][x] = pixel(&sd, 32, x, y) & 0xFFFFFF;
    IDirectDrawSurface7_Unlock(a, NULL);
    IDirectDrawSurface7_Release(a);
    return TRUE;
}

static int aniso_contrast(int k, int b)
{
    int x, y;
    long sum = 0;
    for (y = an_bands[b].y0; y < an_bands[b].y1; y++) {
        long mean = 0, dev = 0;
        for (x = 8; x < AN_W - 8; x++) mean += (long)((an_img[k][y][x] >> 8) & 0xFF);
        mean /= AN_W - 16;
        for (x = 8; x < AN_W - 8; x++) {
            long d = (long)((an_img[k][y][x] >> 8) & 0xFF) - mean;
            dev += d < 0 ? -d : d;
        }
        sum += dev / (AN_W - 16);
    }
    return (int)(sum / (an_bands[b].y1 - an_bands[b].y0));
}

static int aniso_differ(int a, int b)
{
    int x, y, n = 0;
    for (y = 0; y < AN_H; y++)
        for (x = 0; x < AN_W; x++)
            if (an_img[a][y][x] != an_img[b][y][x]) n++;
    return n;
}

static void d3_aniso(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    static const DWORD lv[5] = { 1, 2, 4, 8, 16 };
    int c[5][4], k, b, n, mono;
    BOOL ok = TRUE;
    for (k = 0; k < 5 && ok; k++) ok = aniso_draw(dd, d3d, D3DTFG_LINEAR, D3DTFN_ANISOTROPIC, lv[k], k);
    ok = ok && aniso_draw(dd, d3d, D3DTFG_LINEAR, D3DTFN_LINEAR, 1, 5);
    ok = ok && aniso_draw(dd, d3d, D3DTFG_ANISOTROPIC, D3DTFN_ANISOTROPIC, 1, 6);
    check(ok, "%s anisotropic filtering: the floor drawn at 1x, 2x, 4x, 8x, 16x", phase);
    if (!ok) return;
    n = aniso_differ(0, 5);
    check(n == 0, "%s aniso: MINFILTER ANISOTROPIC at MAXANISOTROPY 1 is trilinear: %d pixels differ", phase, n);
    n = aniso_differ(6, 5);
    check(n == 0, "%s aniso: MIN and MAG ANISOTROPIC at MAXANISOTROPY 1 is trilinear: %d pixels differ", phase, n);
    for (k = 0; k < 5; k++)
        for (b = 0; b < 4; b++) c[k][b] = aniso_contrast(k, b);
    for (b = 0; b < 4; b++) {
        say("info: %s aniso: rows %d-%d (%s): contrast 1x %d, 2x %d, 4x %d, 8x %d, 16x %d (of 127)", phase,
            an_bands[b].y0, an_bands[b].y1 - 1, an_bands[b].what, c[0][b], c[1][b], c[2][b], c[3][b], c[4][b]);
        check(c[b + 1][b] >= c[0][b] + 24, "%s aniso: %dx keeps the stripes where the footprint is %s: contrast %d, 1x "
              "%d (want at least 24 more)", phase, an_bands[b].n, an_bands[b].what, c[b + 1][b], c[0][b]);
        for (k = 1, mono = 1; k < 5; k++)
            if (c[k][b] + 6 < c[k - 1][b]) mono = 0;
        check(mono, "%s aniso: %s: no level loses detail against the one below it (%d %d %d %d %d)", phase,
              an_bands[b].what, c[0][b], c[1][b], c[2][b], c[3][b], c[4][b]);
    }
    check(c[4][3] >= 40, "%s aniso: 16x at %s keeps contrast %d (want at least 40)", phase, an_bands[3].what, c[4][3]);
    check(c[0][3] <= 8, "%s aniso: 1x at %s has lost the stripes: contrast %d (at most 8)", phase, an_bands[3].what,
          c[0][3]);
}

/* bump mapping (`d3dtest bump` runs only these): one value per format,
 * BumpWaves' setup, managed textures; L6V5U5 (converted to X8L8V8U8 on
 * upload, hal32/d3d/texconv.h) with every kind of value through each
 * way its texels arrive */
static void d3_bump(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    static const char *const fn[3] = { "bump env map, V8U8", "bump env map with luminance, L6V5U5 (du 8, dv -8, L 32)",
                                       "bump env map with luminance, X8L8V8U8" };
    static const char *const ln[4] = { "L6V5U5 values (du/dv -16..15, L 0..63), BUMPENVMAP | LUMINANCE, Lock",
                                       "L6V5U5 values, managed texture (the runtime's Blt)",
                                       "L6V5U5 values, Load (TEXBLT) from system memory",
                                       "L6V5U5 values written by Lock after a draw" };
    for (scene_bump_fmt = 0; scene_bump_fmt < 3; scene_bump_fmt++)
        expect_scene(dd, d3d, scene_bump, fn[scene_bump_fmt], want_bump, 1);
    for (g_bump_mode = 0; g_bump_mode < 4; g_bump_mode++)
        expect_scene(dd, d3d, scene_bump_l6, ln[g_bump_mode], want_bump_l6, 2);
    g_bump_mode = 0;
    expect_scene(dd, d3d, scene_bump_set1, "bump luminance, V8U8, second coordinate set, mirror", want_bump_set1, 1);
    g_managed = TRUE;                   /* the same with textures the runtime manages (BumpWaves, BumpEarth) */
    expect_scene(dd, d3d, scene_bump_set1, "bump luminance, managed textures", want_bump_set1, 1);
    g_managed = FALSE;
}

/* D3DRENDERSTATE_ZBIAS (D3DPRASTERCAPS_ZBIAS) through IDirect3DDevice7
 * and the legacy interfaces, on the HAL against the computed picture
 * (d3d8test's ZBIAS lines measure the offset). Rows: a red rectangle at
 * 0.5 (ZFUNC ALWAYS), over it with ZFUNC LESS green ones at the same
 * depth with ZBIAS 0 (red stays), 1, 16; the same at 0.9; between them a
 * sweep: green behind the red by j steps of an eighth of what ZBIAS
 * zb_bias makes on the Z format (a 16-bit buffer: one ZBIAS unit is
 * 2^-16; 32 bits: 2^-24), j = 1..16 in 4-pixel columns, green up to
 * j = 6, red from j = 10. Pixel edges at .5: no fill-rule cases. */
typedef void (*ZBQUAD)(void *dev, int x0, int y0, int x1, int y1, float z, DWORD bias, DWORD func, DWORD c);
static DWORD zb_bias = 1;
static float zb_step = 1.0f / 524288.0f;

static void zb_layout(ZBQUAD q, void *d)
{
    static const DWORD bias[3] = { 0, 1, 16 };
    static const int ys[2] = { 2, 30 };
    static const float zs[2] = { 0.5f, 0.9f };
    int r, i, j;
    for (r = 0; r < 2; r++) {
        q(d, 2, ys[r], 68, ys[r] + 12, zs[r], 0, D3DCMP_ALWAYS, 0xFFFF0000);
        for (i = 0; i < 3; i++) q(d, 2 + 22 * i, ys[r], 24 + 22 * i, ys[r] + 12, zs[r], bias[i], D3DCMP_LESS, 0xFF00FF00);
    }
    q(d, 2, 16, 66, 28, 0.5f, 0, D3DCMP_ALWAYS, 0xFFFF0000);
    for (j = 1; j <= 16; j++)
        q(d, 2 + 4 * (j - 1), 16, 6 + 4 * (j - 1), 28, 0.5f + zb_step * (float)j, zb_bias, D3DCMP_LESS, 0xFF00FF00);
}

static DWORD want_zbias(DWORD x, DWORD y)
{
    DWORD j;
    if ((y >= 2 && y < 14) || (y >= 30 && y < 42)) {
        if (x >= 2 && x < 24) return 0xFF0000;
        if (x >= 24 && x < 68) return 0x00FF00;
    }
    if (y >= 16 && y < 28 && x >= 2 && x < 66) {
        j = (x - 2) / 4 + 1;
        return j <= 6 ? 0x00FF00 : j <= 9 ? NOCHECK : 0xFF0000;
    }
    return 0x101010;
}

static void zb_quad7(void *dev, int x0, int y0, int x1, int y1, float z, DWORD bias, DWORD func, DWORD c)
{
    LPDIRECT3DDEVICE7 d = (LPDIRECT3DDEVICE7)dev;
    TLV v[4];
    DWORD i;
    for (i = 0; i < 4; i++) {
        v[i].x = (float)((i & 1) ? x1 : x0) - 0.5f;
        v[i].y = (float)((i & 2) ? y1 : y0) - 0.5f;
        v[i].z = z;
        v[i].rhw = 1.0f;
        v[i].c = c;
        v[i].s = 0;
    }
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, func);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZBIAS, bias);
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, TLV_FVF, v, 4, 0);
}

static void scene_zbias(LPDIRECT3DDEVICE7 d)
{
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    zb_layout(zb_quad7, d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZBIAS, 0);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, FALSE);
}

/* ZBIAS's slope term, by interface (Motorhead's car and its shadow,
 * docs/software.md "Motorhead", hal32/design.md section 14): a steep
 * ground plane, z = 0.3 + 0.6 (y - 4) / 36 over rows 4..40 (1/60 a
 * row), red. An object parallel to it and 0.01 nearer, blue, ZBIAS 0.
 * Then the shadow on the ground's plane, wider than the object, green,
 * ZBIAS 16, ZWRITEENABLE off, ZFUNC LESSEQUAL. Through DX5 and DX6 (no
 * slope term) it shows on the ground around the object and not on the
 * object, since 16 steps are 2.4e-4 on a 16-bit buffer and 9.5e-7 on a
 * 32-bit one. Through DX7 the slope factor of -16 adds 0.27 and puts
 * the shadow over the object (zs_slope). The ground is drawn with ZFUNC
 * ALWAYS, as the first rectangle of every Z scene here: the legacy
 * scenes' Z buffer is not cleared (l_render). */
typedef void (*ZSQUAD)(void *dev, int x0, int y0, int x1, int y1, float dz, DWORD bias, DWORD func, BOOL zwrite, DWORD c);

static float zs_ground(float vy)
{
    return 0.3f + 0.6f * (vy - 3.5f) / 36.0f;
}

static void zs_layout(ZSQUAD q, void *d)
{
    q(d, 2, 4, 68, 40, 0.0f, 0, D3DCMP_ALWAYS, TRUE, 0xFFFF0000);
    q(d, 20, 10, 50, 34, 0.01f, 0, D3DCMP_LESSEQUAL, TRUE, 0xFF0000FF);
    q(d, 10, 8, 60, 36, 0.0f, 16, D3DCMP_LESSEQUAL, FALSE, 0xFF00FF00);
}

static BOOL zs_slope;                   /* the context has the slope factor (DX7) */

static DWORD want_zslope(DWORD x, DWORD y)
{
    if (!zs_slope && x >= 20 && x < 50 && y >= 10 && y < 34) return 0x0000FF;
    if (x >= 10 && x < 60 && y >= 8 && y < 36) return 0x00FF00;
    if (x >= 2 && x < 68 && y >= 4 && y < 40) return 0xFF0000;
    return 0x101010;
}

static void zs_quad7(void *dev, int x0, int y0, int x1, int y1, float dz, DWORD bias, DWORD func, BOOL zwrite, DWORD c)
{
    LPDIRECT3DDEVICE7 d = (LPDIRECT3DDEVICE7)dev;
    TLV v[4];
    DWORD i;
    for (i = 0; i < 4; i++) {
        v[i].x = (float)((i & 1) ? x1 : x0) - 0.5f;
        v[i].y = (float)((i & 2) ? y1 : y0) - 0.5f;
        v[i].z = zs_ground(v[i].y) - dz;
        v[i].rhw = 1.0f;
        v[i].c = c;
        v[i].s = 0;
    }
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZFUNC, func);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, zwrite);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZBIAS, bias);
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, TLV_FVF, v, 4, 0);
}

static void scene_zslope(LPDIRECT3DDEVICE7 d)
{
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, TRUE);
    zs_layout(zs_quad7, d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZBIAS, 0);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, FALSE);
}

static void zbias_tests(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    zb_bias = 1;
    zb_step = 1.0f / 524288.0f;         /* 2^-19: an eighth of 2^-16 */
    zs_slope = TRUE;
    expect_scene(dd, d3d, scene_zbias, "ZBIAS on a 16-bit Z buffer: coplanar at 0.5 and 0.9, ZBIAS 1's offset", want_zbias, 0);
    expect_scene(dd, d3d, scene_zslope, "ZBIAS on a 16-bit Z buffer: a shadow with ZBIAS 16 on a steep ground covers a nearer "
                 "object (DX7's slope factor)", want_zslope, 0);
    g_z24 = TRUE;
    zb_bias = 16;
    zb_step = 1.0f / 8388608.0f;        /* 2^-23: an eighth of 16 x 2^-24 */
    expect_scene(dd, d3d, scene_zbias, "ZBIAS on a 32-bit Z buffer: coplanar at 0.5 and 0.9, ZBIAS 16's offset", want_zbias, 0);
    expect_scene(dd, d3d, scene_zslope, "ZBIAS on a 32-bit Z buffer: a shadow with ZBIAS 16 on a steep ground covers a nearer "
                 "object (DX7's slope factor)", want_zslope, 0);
    g_z24 = FALSE;
    zs_slope = FALSE;
    zb_bias = 1;
    zb_step = 1.0f / 524288.0f;
}

static void d3_scenes(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    static char names[5][40];
    DWORD f;
    phase = "D3";
    zbias_tests(dd, d3d);
    for (f = 0; f < 5; f++) {
        scene_fmt = f;
        wsprintfA(names[f], "point sampling, %s", tfmt[f].name);
        compare_scene(dd, d3d, scene_tex_point, names[f], f >= TF_R5G6B5 ? 8 : 0);
    }
    expect_scene(dd, d3d, scene_tex_bilinear, "bilinear", want_bilinear, 1);
    compare_scene(dd, d3d, scene_flat_tex, "flat shading with a texture: colours flat, coordinates interpolated", 4);
    compare_scene(dd, d3d, scene_tex_address, "address modes", 0);
    expect_scene(dd, d3d, scene_tex_mip, "mip levels by size", want_mip, 0);
    expect_scene(dd, d3d, scene_tex_lod, "LOD bias, MAXMIPLEVEL", want_lod, 0);
    expect_scene(dd, d3d, scene_tex_miplinear, "linear mip filter", want_miplinear, 2);
    expect_scene(dd, d3d, scene_tex_stages, "two stages", want_stages, 1);
    scene_fmt = TF_A8R8G8B8;
    compare_scene(dd, d3d, scene_tex_alpha, "texture alpha, A8R8G8B8", 4);
    scene_fmt = TF_A4R4G4B4;
    compare_scene(dd, d3d, scene_tex_alpha, "texture alpha, A4R4G4B4", 12);
    compare_scene(dd, d3d, scene_lights, "Z buffer locked and read, sky with ZFUNC ALWAYS, additive alpha-tested flare, "
                  "Z written back (Motorhead's lights)", 12);
    zbands_check(dd, d3d);
    zconv_check(dd, d3d);
    compare_scene(dd, d3d, scene_tex_update, "texture written between draws", 0);
    compare_scene(dd, d3d, scene_load, "Load of a rectangle (TEXBLT)", 0);
    expect_scene(dd, d3d, scene_load_mip, "Load of a mip chain (TEXBLT)", want_mip, 0);
    d3_bump(dd, d3d);
    g_managed = TRUE;
    scene_fmt = TF_R5G6B5;
    expect_scene(dd, d3d, scene_tex_point, "point sampling, managed R5G6B5 texture", want_point565, 8);
    g_managed = FALSE;
    expect_scene(dd, d3d, scene_cube, "cube map faces and orientation", want_cube, 0);
    expect_scene(dd, d3d, scene_sub_texture, "a mip level and a cube face set on their own: no texture bound",
                 want_sub_texture, 0);
    expect_scene(dd, d3d, scene_dxt1, "DXT1 colours", want_dxt1, 0);
    expect_scene(dd, d3d, scene_dxt1_mip, "DXT1 mip levels (32 to 2)", want_mip, 0);
    scene_fourcc = MAKEFOURCC('D', 'X', 'T', '3');
    expect_scene(dd, d3d, scene_dxt_alpha, "DXT3 alpha", want_dxt_alpha, 1);
    scene_fourcc = MAKEFOURCC('D', 'X', 'T', '5');
    expect_scene(dd, d3d, scene_dxt_alpha, "DXT5 alpha", want_dxt_alpha, 2);
    scene_fourcc = MAKEFOURCC('D', 'X', 'T', '2');
    expect_scene(dd, d3d, scene_dxt_alpha, "DXT2 alpha", want_dxt_alpha, 1);
    scene_fourcc = MAKEFOURCC('D', 'X', 'T', '4');
    expect_scene(dd, d3d, scene_dxt_alpha, "DXT4 alpha", want_dxt_alpha, 2);
    d3_aniso(dd, d3d);
    d3_ckey(dd, d3d);
    phase = "D2";
}

/* ------------------------------------------------------------- D4 scenes */

typedef struct { float x, y, z, nx, ny, nz; DWORD c; float u, v; } LVX;
#define LVX_FVF (D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX1)

/* sin and cos without a C library: Taylor series after reduction */
static float tsin(float x)
{
    float x2, r;
    while (x > 3.14159265f) x -= 6.28318531f;
    while (x < -3.14159265f) x += 6.28318531f;
    x2 = x * x;
    r = x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f * (1.0f - x2 / 72.0f * (1.0f - x2 / 110.0f *
        (1.0f - x2 / 156.0f))))));
    return r;
}
static float tcos(float x) { return tsin(x + 1.57079633f); }

static void mat_identity(D3DMATRIX *m)
{
    ZeroMemory(m, sizeof *m);
    m->_11 = m->_22 = m->_33 = m->_44 = 1.0f;
}

/* camera at (0, 0, -4) looking along +z, planes at 1 and 20, with a 60
 * degree vertical field, or orthographic over 4.6 units (g_ortho): the
 * RGB device interpolates colours linearly on the screen, the G92
 * perspective-correctly, so scenes that judge lighting use the
 * orthographic camera, where the two agree; the world turned by (ax, ay)
 * radians */
static BOOL g_ortho;

static void camera(LPDIRECT3DDEVICE7 d, float ax, float ay)
{
    D3DMATRIX m;
    float h = 1.7320508f, w = h * 45.0f / 70.0f, q = 20.0f / 19.0f, ca = tcos(ax), sa = tsin(ax), cb = tcos(ay),
          sb = tsin(ay);
    ZeroMemory(&m, sizeof m);
    if (g_ortho) {
        m._11 = 2.0f / (4.6f * 70.0f / 45.0f); m._22 = 2.0f / 4.6f; m._33 = 1.0f / 19.0f; m._43 = -1.0f / 19.0f;
        m._44 = 1.0f;
    } else {
        m._11 = w; m._22 = h; m._33 = q; m._34 = 1.0f; m._43 = -q;
    }
    IDirect3DDevice7_SetTransform(d, D3DTRANSFORMSTATE_PROJECTION, &m);
    mat_identity(&m);
    m._43 = 4.0f;
    IDirect3DDevice7_SetTransform(d, D3DTRANSFORMSTATE_VIEW, &m);
    /* rotation about x by ax, then about y by ay (row vectors) */
    mat_identity(&m);
    m._11 = cb;       m._12 = 0.0f; m._13 = -sb;
    m._21 = sa * sb;  m._22 = ca;   m._23 = sa * cb;
    m._31 = ca * sb;  m._32 = -sa;  m._33 = ca * cb;
    IDirect3DDevice7_SetTransform(d, D3DTRANSFORMSTATE_WORLD, &m);
}

static void tnl_base(LPDIRECT3DDEVICE7 d)
{
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_CULLMODE, D3DCULL_CCW);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    camera(d, 0.3f, 0.5f);
}

/* a sphere of radius r: 10 stacks x 14 slices, indexed, colours by position */
static void sphere(LPDIRECT3DDEVICE7 d, float r, float cx)
{
    static LVX v[11 * 15];
    static WORD idx[10 * 14 * 6];
    DWORD i, j, n = 0;
    for (i = 0; i <= 10; i++)
        for (j = 0; j <= 14; j++) {
            float th = 3.14159265f * (float)i / 10.0f, ph = 6.28318531f * (float)j / 14.0f;
            LVX *p = &v[i * 15 + j];
            p->nx = tsin(th) * tcos(ph);
            p->ny = tcos(th);
            p->nz = tsin(th) * tsin(ph);
            p->x = cx + r * p->nx;
            p->y = r * p->ny;
            p->z = r * p->nz;
            p->c = 0xFF000000 | (DWORD)(128 + 127 * p->nx) << 16 | (DWORD)(128 + 127 * p->ny) << 8 |
                   (DWORD)(128 + 127 * p->nz);
            p->u = (float)j / 14.0f;
            p->v = (float)i / 10.0f;
        }
    for (i = 0; i < 10; i++)
        for (j = 0; j < 14; j++) {
            WORD a = (WORD)(i * 15 + j), b = (WORD)(a + 1), c = (WORD)(a + 15), e = (WORD)(c + 1);
            idx[n++] = a; idx[n++] = b; idx[n++] = c;     /* clockwise seen from outside */
            idx[n++] = b; idx[n++] = e; idx[n++] = c;
        }
    IDirect3DDevice7_DrawIndexedPrimitive(d, D3DPT_TRIANGLELIST, LVX_FVF, v, 11 * 15, idx, n, 0);
}

static void scene_tnl_transform(LPDIRECT3DDEVICE7 d)
{
    tnl_base(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_LIGHTING, FALSE);
    sphere(d, 1.2f, -0.8f);
    sphere(d, 1.0f, 0.9f);              /* intersecting: the depth test decides */
}

/* reaching through the near plane and out of the viewport */
static void scene_tnl_clip(LPDIRECT3DDEVICE7 d)
{
    tnl_base(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_LIGHTING, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    sphere(d, 3.3f, 0.6f);
}

static void light_dir(D3DLIGHT7 *l, D3DLIGHTTYPE t, float dx, float dy, float dz)
{
    ZeroMemory(l, sizeof *l);
    l->dltType = t;
    l->dcvDiffuse.r = 1.0f; l->dcvDiffuse.g = 0.9f; l->dcvDiffuse.b = 0.7f;
    l->dcvSpecular.r = l->dcvSpecular.g = l->dcvSpecular.b = 1.0f;
    l->dcvAmbient.r = 0.1f; l->dcvAmbient.g = 0.1f; l->dcvAmbient.b = 0.2f;
    l->dvDirection.x = dx; l->dvDirection.y = dy; l->dvDirection.z = dz;
    l->dvRange = 100.0f;
}

static void material(LPDIRECT3DDEVICE7 d, float power)
{
    D3DMATERIAL7 m;
    ZeroMemory(&m, sizeof m);
    m.dcvDiffuse.r = 0.8f; m.dcvDiffuse.g = 0.6f; m.dcvDiffuse.b = 0.4f; m.dcvDiffuse.a = 1.0f;
    m.dcvAmbient.r = 0.5f; m.dcvAmbient.g = 0.5f; m.dcvAmbient.b = 0.5f;
    m.dcvSpecular.r = 0.9f; m.dcvSpecular.g = 0.9f; m.dcvSpecular.b = 0.9f;
    m.dcvEmissive.b = 0.1f;
    m.dvPower = power;
    IDirect3DDevice7_SetMaterial(d, &m);
}

static void lit_base(LPDIRECT3DDEVICE7 d)
{
    tnl_base(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_LIGHTING, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_COLORVERTEX, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_AMBIENT, 0xFF202020);
    material(d, 0.0f);
}

static void scene_tnl_directional(LPDIRECT3DDEVICE7 d)
{
    D3DLIGHT7 l;
    lit_base(d);
    light_dir(&l, D3DLIGHT_DIRECTIONAL, 0.5f, -0.6f, 1.0f);
    IDirect3DDevice7_SetLight(d, 0, &l);
    IDirect3DDevice7_LightEnable(d, 0, TRUE);
    light_dir(&l, D3DLIGHT_DIRECTIONAL, -1.0f, 0.2f, 0.3f);
    l.dcvDiffuse.r = 0.0f; l.dcvDiffuse.g = 0.3f; l.dcvDiffuse.b = 0.6f;
    IDirect3DDevice7_SetLight(d, 3, &l);
    IDirect3DDevice7_LightEnable(d, 3, TRUE);
    sphere(d, 1.6f, 0.0f);
}

static void scene_tnl_point(LPDIRECT3DDEVICE7 d)
{
    D3DLIGHT7 l;
    lit_base(d);
    light_dir(&l, D3DLIGHT_POINT, 0, 0, 0);
    l.dvPosition.x = 1.5f; l.dvPosition.y = 1.0f; l.dvPosition.z = -2.0f;
    l.dvRange = 4.5f;
    l.dvAttenuation0 = 0.2f; l.dvAttenuation1 = 0.3f; l.dvAttenuation2 = 0.05f;
    IDirect3DDevice7_SetLight(d, 1, &l);
    IDirect3DDevice7_LightEnable(d, 1, TRUE);
    sphere(d, 1.6f, 0.0f);
}

static void scene_tnl_spot(LPDIRECT3DDEVICE7 d)
{
    D3DLIGHT7 l;
    lit_base(d);
    light_dir(&l, D3DLIGHT_SPOT, -0.3f, -0.2f, 1.0f);
    l.dvPosition.x = 0.8f; l.dvPosition.y = 0.6f; l.dvPosition.z = -3.0f;
    l.dvAttenuation0 = 1.0f;
    l.dvTheta = 0.3f;
    l.dvPhi = 0.7f;
    l.dvFalloff = 1.0f;
    IDirect3DDevice7_SetLight(d, 0, &l);
    IDirect3DDevice7_LightEnable(d, 0, TRUE);
    sphere(d, 1.6f, 0.0f);
}

static BOOL g_localviewer;
static void scene_tnl_specular(LPDIRECT3DDEVICE7 d)
{
    D3DLIGHT7 l;
    lit_base(d);
    material(d, 12.0f);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SPECULARENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_LOCALVIEWER, g_localviewer);
    light_dir(&l, D3DLIGHT_DIRECTIONAL, 0.4f, -0.5f, 1.0f);
    IDirect3DDevice7_SetLight(d, 0, &l);
    IDirect3DDevice7_LightEnable(d, 0, TRUE);
    sphere(d, 1.6f, 0.0f);
}

/* vertex colours as diffuse and ambient material, emissive from the material */
static void scene_tnl_matsource(LPDIRECT3DDEVICE7 d)
{
    D3DLIGHT7 l;
    lit_base(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_COLORVERTEX, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DIFFUSEMATERIALSOURCE, D3DMCS_COLOR1);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_AMBIENTMATERIALSOURCE, D3DMCS_COLOR1);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_EMISSIVEMATERIALSOURCE, D3DMCS_MATERIAL);
    light_dir(&l, D3DLIGHT_DIRECTIONAL, 0.5f, -0.6f, 1.0f);
    IDirect3DDevice7_SetLight(d, 0, &l);
    IDirect3DDevice7_LightEnable(d, 0, TRUE);
    sphere(d, 1.6f, 0.0f);
}

static void scene_tnl_fog(LPDIRECT3DDEVICE7 d)
{
    union { float f; DWORD u; } a, b;
    tnl_base(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_LIGHTING, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGCOLOR, 0x00406080);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGVERTEXMODE, D3DFOG_LINEAR);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGTABLEMODE, D3DFOG_NONE);
    a.f = 2.5f;
    b.f = 5.5f;
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGSTART, a.u);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGEND, b.u);
    sphere(d, 1.6f, 0.0f);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGENABLE, FALSE);
}

/* texture coordinates under T&L: the vertices' own, through a texture
 * matrix, generated from the camera-space normal, and both; point
 * sampling of 8 x 8 colours */
static DWORD g_texmode;                 /* bit 0: texture matrix, bit 1: camera-space normal */
static void scene_tnl_texgen(LPDIRECT3DDEVICE7 d)
{
    LPDIRECTDRAWSURFACE7 t = texture(8, 8, TF_A8R8G8B8, 1, tx_grid);
    D3DMATRIX m;
    if (!t) return;
    tnl_base(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_LIGHTING, FALSE);
    IDirect3DDevice7_SetTexture(d, 0, t);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    if (g_texmode & 2) IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACENORMAL);
    if (g_texmode & 1) {
        IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
        mat_identity(&m);
        m._11 = 0.5f; m._22 = -0.5f; m._41 = 0.5f; m._42 = 0.5f;
        IDirect3DDevice7_SetTransform(d, D3DTRANSFORMSTATE_TEXTURE0, &m);
    }
    sphere(d, 1.6f, 0.0f);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_TEXCOORDINDEX, 0);
    IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
}

/* two user clip planes (world space): keep x >= -0.3 and y <= 0.5 */
static void scene_tnl_clipplanes(LPDIRECT3DDEVICE7 d)
{
    float p0[4] = { 1.0f, 0.0f, 0.0f, 0.3f }, p1[4] = { 0.0f, -1.0f, 0.0f, 0.5f };
    tnl_base(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_LIGHTING, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice7_SetClipPlane(d, 0, p0);
    IDirect3DDevice7_SetClipPlane(d, 2, p1);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_CLIPPLANEENABLE, (1u << 0) | (1u << 2));
    sphere(d, 1.6f, 0.0f);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_CLIPPLANEENABLE, 0);
}

/* a viewport of the right half with depth 0.5..1: the sphere's depth
 * against a pre-transformed quad at z 0.74 */
static void scene_tnl_viewport(LPDIRECT3DDEVICE7 d)
{
    D3DVIEWPORT7 vp;
    tnl_base(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_LIGHTING, FALSE);
    vp.dwX = 30;
    vp.dwY = 5;
    vp.dwWidth = 40;
    vp.dwHeight = 36;
    vp.dvMinZ = 0.5f;
    vp.dvMaxZ = 1.0f;
    IDirect3DDevice7_SetViewport(d, &vp);
    sphere(d, 1.6f, 0.0f);
    tri(d, tv(20, 0, 0.74f, 0xFFFFFFFF), tv(70, 0, 0.74f, 0xFFFFFFFF), tv(70, 45, 0.74f, 0xFFFFFFFF));
}

/* each D4 scene twice: against the HAL device with the runtime's T&L
 * (the same rasterizer, perspective camera), and against the RGB device
 * (orthographic camera; not for textures: the RGB device does not
 * texture untransformed vertices, seen 2026-11-03) */
static void d4_scenes(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    DWORD pass;
    phase = "D4";
    g_hal = &IID_IDirect3DTnLHalDevice;
    for (pass = 0; pass < 2; pass++) {
        g_ref_hal = pass == 0;
        g_ortho = pass == 1;
        compare_scene(dd, d3d, scene_tnl_transform, "transform, depth", 2);
        compare_scene(dd, d3d, scene_tnl_clip, "clipping (near plane, viewport)", 2);
        compare_scene(dd, d3d, scene_tnl_directional, "two directional lights", 3);
        compare_scene(dd, d3d, scene_tnl_point, "point light, attenuation, range", 3);
        compare_scene(dd, d3d, scene_tnl_spot, "spot light", 3);
        g_localviewer = FALSE;
        compare_scene(dd, d3d, scene_tnl_specular, "specular", 3);
        g_localviewer = TRUE;
        compare_scene(dd, d3d, scene_tnl_specular, "specular, local viewer", 3);
        compare_scene(dd, d3d, scene_tnl_matsource, "material sources", 3);
        compare_scene(dd, d3d, scene_tnl_fog, "vertex fog", 4);
        compare_scene(dd, d3d, scene_tnl_viewport, "viewport depth range", 2);
        compare_scene(dd, d3d, scene_tnl_clipplanes, "user clip planes", 2);
        if (pass == 0)
            for (g_texmode = 0; g_texmode < 4; g_texmode++)
                compare_scene(dd, d3d, scene_tnl_texgen,
                              g_texmode == 0 ? "texture coordinates" : g_texmode == 1 ? "texture matrix"
                              : g_texmode == 2 ? "texgen (camera-space normal)" : "texgen and texture matrix", 0);
    }
    g_ref_hal = FALSE;
    g_ortho = FALSE;
    g_hal = &IID_IDirect3DHALDevice;
    phase = "D2";
}

/* ------------------------------------------------------ TF: table fog */

/*
 * Table (pixel) fog, D3DPRASTERCAPS_FOGTABLE / ZFOG / WFOG, on the HAL
 * against the computed picture. Up to three bands (rows 2-13, 16-27,
 * 30-41; columns 2-67, pixel edges at .5: no fill-rule cases), each one
 * quad with its own FOGTABLEMODE, geometry colour TF_C and fog colour
 * TF_FOG apart in every channel. The factor is the SDK's ("Fog
 * Formulas"): LINEAR (end - d) / (end - start), EXP e^-(d density), EXP2
 * e^-(d density)^2, saturated; colour f * c + (1 - f) * fog. FOGSTART ==
 * FOGEND under LINEAR table fog is a step, unfogged in front of it and
 * fogged from it on (Wine ddraw7.c test_fog_special, Windows; vertex fog
 * fogs everything there). The depth d is the case's rule ("Eye-Relative
 * vs. Z-based Depth": w when the projection matrix is not affine, else
 * z):
 *   TFK_RHW, no projection set (identity): the vertices' z, whatever rhw
 *     (Wine ddraw7.c test_table_fog_zw, rhw 0 included; the z rows keep
 *     rhw at 1 or z constant, so how z is interpolated does not decide);
 *   TFK_RHW with a perspective projection set: w = 1 / rhw, with 1 / w
 *     linear on the screen (the SDK: "the reciprocal of the RHW"; Wine
 *     d3d9 visual.c test_fog, XYZRHW rows with _44 != 1);
 *   TFK_PERSP: untransformed vertices, perspective projection: the view
 *     depth w, 1 / w linear on the screen;
 *   TFK_ORTHO: untransformed, orthographic projection: z_clip = z_view /
 *     10, linear on the screen (Wine d3d9 test_fog ortho rows; on an
 *     affine projection NVIDIA uses the vertex's z, shader/frontend/design.md
 *     section 6);
 *   TFK_DX3: XYZRHW in a DX3 execute buffer (L1), no projection: w = 1 /
 *     rhw as with a perspective one. A DX3 game sets no projection for
 *     its pre-transformed vertices and gives FOGTABLESTART/END in eye
 *     units (Shadows of the Empire, hal32/design.md 24 "Table fog of
 *     execute buffers").
 *   TFK_RHW_EYE: as TFK_RHW without a projection, but with a fog that
 *     would stay below 1/8 at every z from 0 to 1: w = 1 / rhw (Thief II,
 *     hal32/design.md 24 "Table fog without a projection").
 * The quads of TFK_PERSP and TFK_ORTHO are screen rectangles: in view
 * space their corners are (X, Y) on the screen times the depth (PERSP),
 * a plane whose depth runs from zl at the left edge to zr at the right.
 */
#define TF_C 0xFFF04010u
#define TF_FOG 0x0020A0E0u
enum { TFK_RHW, TFK_PERSP, TFK_ORTHO, TFK_DX3, TFK_RHW_EYE };
#define TF_IS_RHW(k) ((k) == TFK_RHW || (k) == TFK_RHW_EYE)
typedef struct {
    const char *name;
    DWORD kind;
    BOOL proj;                          /* TFK_RHW: a perspective projection set first */
    float start, end;
    DWORD mode[3];                      /* FOGTABLEMODE of each band; D3DFOG_NONE: no band */
    float dens[3];
    float zl[3], zr[3];                 /* z at the left / right edge: screen z (RHW) or view z */
    float rl[3], rr[3];                 /* rhw at the left / right edge (RHW) */
} TFCASE;
static const TFCASE tf_cases[] = {
    { "XYZRHW, rhw 1, z 0 .. 1 across: z fog", TFK_RHW, FALSE, 0.2f, 0.8f,
      { D3DFOG_LINEAR, D3DFOG_EXP, D3DFOG_EXP2 }, { 0.0f, 2.5f, 2.0f },
      { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } },
    { "XYZRHW, z 0.7 / 0.4 / 0.3, rhw 1 .. 0.2 and 0, no projection: z fog whatever rhw", TFK_RHW, FALSE, 0.2f, 0.8f,
      { D3DFOG_LINEAR, D3DFOG_EXP, D3DFOG_LINEAR }, { 0.0f, 2.5f, 0.0f },
      { 0.7f, 0.4f, 0.3f }, { 0.7f, 0.4f, 0.3f }, { 1.0f, 1.0f, 0.0f }, { 0.2f, 0.2f, 0.0f } },
    { "XYZRHW, z 0.5, w 1.5 .. 6, perspective projection: w fog", TFK_RHW, TRUE, 2.0f, 5.0f,
      { D3DFOG_LINEAR, D3DFOG_EXP, D3DFOG_EXP2 }, { 0.0f, 0.3f, 0.25f },
      { 0.5f, 0.5f, 0.5f }, { 0.5f, 0.5f, 0.5f }, { 1.0f / 1.5f, 1.0f / 1.5f, 1.0f / 1.5f },
      { 1.0f / 6.0f, 1.0f / 6.0f, 1.0f / 6.0f } },
    { "untransformed, perspective projection, view z 1.5 .. 6: w fog", TFK_PERSP, FALSE, 2.0f, 5.0f,
      { D3DFOG_LINEAR, D3DFOG_EXP, D3DFOG_EXP2 }, { 0.0f, 0.3f, 0.25f },
      { 1.5f, 1.5f, 1.5f }, { 6.0f, 6.0f, 6.0f }, { 0 }, { 0 } },
    { "untransformed, orthographic projection, z_clip 0.15 .. 0.6: z fog", TFK_ORTHO, FALSE, 0.2f, 0.5f,
      { D3DFOG_LINEAR, D3DFOG_EXP, D3DFOG_EXP2 }, { 0.0f, 3.0f, 2.5f },
      { 1.5f, 1.5f, 1.5f }, { 6.0f, 6.0f, 6.0f }, { 0 }, { 0 } },
    { "XYZRHW, z 0 .. 1, LINEAR with FOGSTART == FOGEND == 0.5: a step", TFK_RHW, FALSE, 0.5f, 0.5f,
      { D3DFOG_LINEAR, D3DFOG_NONE, D3DFOG_NONE }, { 0.0f, 0.0f, 0.0f },
      { 0.0f }, { 1.0f }, { 1.0f }, { 1.0f } },
    { "XYZRHW, z 0.5, w 1.5 .. 6, no projection: w fog", TFK_DX3, FALSE, 2.0f, 5.0f,
      { D3DFOG_LINEAR, D3DFOG_EXP, D3DFOG_EXP2 }, { 0.0f, 0.3f, 0.25f },
      { 0.5f, 0.5f, 0.5f }, { 0.5f, 0.5f, 0.5f }, { 1.0f / 1.5f, 1.0f / 1.5f, 1.0f / 1.5f },
      { 1.0f / 6.0f, 1.0f / 6.0f, 1.0f / 6.0f } },
    { "XYZRHW as Shadows of the Empire's, z 1 - 1 / w, w 10 .. 300, LINEAR 16 .. 165, no projection: w fog", TFK_DX3,
      FALSE, 16.0f, 165.0f, { D3DFOG_LINEAR, D3DFOG_NONE, D3DFOG_NONE }, { 0.0f, 0.0f, 0.0f },
      { 0.9f }, { 1.0f - 1.0f / 300.0f }, { 0.1f }, { 1.0f / 300.0f } },
    { "XYZRHW, w 10 .. 300, EXP 0.01 as Thief II's, no projection: w fog",
      TFK_RHW_EYE, FALSE, 16.0f, 165.0f, { D3DFOG_LINEAR, D3DFOG_EXP, D3DFOG_EXP2 }, { 0.0f, 0.01f, 0.008f },
      { 0.9f, 0.9f, 0.9f }, { 1.0f - 1.0f / 300.0f, 1.0f - 1.0f / 300.0f, 1.0f - 1.0f / 300.0f },
      { 0.1f, 0.1f, 0.1f }, { 1.0f / 300.0f, 1.0f / 300.0f, 1.0f / 300.0f } },
    { "XYZRHW, a thin fog that still shows by z, no projection: z fog",
      TFK_RHW, FALSE, 0.0f, 5.0f, { D3DFOG_LINEAR, D3DFOG_EXP, D3DFOG_EXP2 }, { 0.0f, 0.2f, 0.45f },
      { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } },
};
#define TF_NCASES (sizeof tf_cases / sizeof tf_cases[0])
static const TFCASE *g_tf = &tf_cases[0];
static const int tf_y0[3] = { 2, 16, 30 };

/* e^x for x <= 0 without libm: (e^(x/64))^64, the inner one by its series */
static double tf_exp(double x)
{
    double s = x / 64.0, r = 1.0 + s * (1.0 + s / 2.0 * (1.0 + s / 3.0 * (1.0 + s / 4.0 * (1.0 + s / 5.0))));
    int i;
    for (i = 0; i < 6; i++) r *= r;
    return r;
}

static DWORD tf_bits(float f) { union { float f; DWORD u; } c; c.f = f; return c.u; }

/* the perspective projection of the w cases (near 1, far 20, x and y
 * scaled by 1), and the orthographic one (z_clip = z / 10) */
static void tf_projection(D3DMATRIX *m, BOOL ortho)
{
    ZeroMemory(m, sizeof *m);
    m->_11 = 1.0f;
    m->_22 = 1.0f;
    if (ortho) {
        m->_33 = 0.1f;
        m->_44 = 1.0f;
    } else {
        m->_33 = 20.0f / 19.0f;
        m->_34 = 1.0f;
        m->_43 = -20.0f / 19.0f;
    }
}

static DWORD want_tablefog(DWORD x, DWORD y)
{
    const TFCASE *c = g_tf;
    double t, d, f, v;
    DWORD b, k, out = 0;
    for (b = 0; b < 3; b++)
        if (c->mode[b] != D3DFOG_NONE && (int)y >= tf_y0[b] && (int)y < tf_y0[b] + 12 && x >= 2 && x < 68) break;
    if (b == 3) return 0x101010;
    t = ((double)x - 1.5) / 66.0;
    if (c->kind == TFK_PERSP) d = 1.0 / (1.0 / c->zl[b] + (1.0 / c->zr[b] - 1.0 / c->zl[b]) * t);
    else if (c->kind == TFK_ORTHO) d = 0.1 * (c->zl[b] + (c->zr[b] - c->zl[b]) * t);
    else if (c->proj || c->kind == TFK_DX3 || c->kind == TFK_RHW_EYE) d = 1.0 / (c->rl[b] + (c->rr[b] - c->rl[b]) * t);
    else d = c->zl[b] + (c->zr[b] - c->zl[b]) * t;
    if (c->mode[b] == D3DFOG_LINEAR) f = c->end == c->start ? (d < c->end ? 1.0 : 0.0) : (c->end - d) / (c->end - c->start);
    else if (c->mode[b] == D3DFOG_EXP) f = tf_exp(-d * c->dens[b]);
    else f = tf_exp(-(d * c->dens[b]) * (d * c->dens[b]));
    if (f < 0.0) f = 0.0;
    if (f > 1.0) f = 1.0;
    for (k = 0; k < 24; k += 8) {
        v = f * (double)((TF_C >> k) & 0xFF) + (1.0 - f) * (double)((TF_FOG >> k) & 0xFF);
        out |= (DWORD)(v + 0.5) << k;
    }
    return out;
}

typedef struct { float x, y, z; DWORD c; } XYZC;      /* XYZ | DIFFUSE */

static void scene_tablefog(LPDIRECT3DDEVICE7 d)
{
    const TFCASE *c = g_tf;
    D3DMATRIX m;
    DWORD b, i;
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGCOLOR, TF_FOG);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGVERTEXMODE, D3DFOG_NONE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGSTART, tf_bits(c->start));
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGEND, tf_bits(c->end));
    if (!TF_IS_RHW(c->kind) || c->proj) {
        tf_projection(&m, c->kind == TFK_ORTHO);
        IDirect3DDevice7_SetTransform(d, D3DTRANSFORMSTATE_PROJECTION, &m);
        mat_identity(&m);
        IDirect3DDevice7_SetTransform(d, D3DTRANSFORMSTATE_VIEW, &m);
        IDirect3DDevice7_SetTransform(d, D3DTRANSFORMSTATE_WORLD, &m);
    }
    /* pre-transformed vertices with rhw 0 are only drawn unclipped (Wine) */
    if (TF_IS_RHW(c->kind)) IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_CLIPPING, FALSE);
    for (b = 0; b < 3; b++) {
        float y0 = (float)tf_y0[b] - 0.5f, y1 = y0 + 12.0f;
        if (c->mode[b] == D3DFOG_NONE) continue;
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGTABLEMODE, c->mode[b]);
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGDENSITY, tf_bits(c->dens[b]));
        if (TF_IS_RHW(c->kind)) {
            TLV v[4];
            for (i = 0; i < 4; i++) {
                v[i].x = (i & 1) ? 67.5f : 1.5f;
                v[i].y = (i & 2) ? y1 : y0;
                v[i].z = (i & 1) ? c->zr[b] : c->zl[b];
                v[i].rhw = (i & 1) ? c->rr[b] : c->rl[b];
                v[i].c = TF_C;
                v[i].s = 0;
            }
            IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, TLV_FVF, v, 4, 0);
        } else {
            /* screen (X, Y) = (35 + 35 x / w, 22.5 - 22.5 y / w); w = z
             * (perspective) or 1 (orthographic) */
            XYZC v[4];
            for (i = 0; i < 4; i++) {
                float z = (i & 1) ? c->zr[b] : c->zl[b], s = c->kind == TFK_PERSP ? z : 1.0f;
                v[i].x = s * (((i & 1) ? 67.5f : 1.5f) - 35.0f) / 35.0f;
                v[i].y = s * (22.5f - ((i & 2) ? y1 : y0)) / 22.5f;
                v[i].z = z;
                v[i].c = TF_C;
            }
            IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, D3DFVF_XYZ | D3DFVF_DIFFUSE, v, 4, 0);
        }
    }
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_CLIPPING, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_FOGENABLE, FALSE);
}

/* every case on the HAL device (the runtime's T&L for untransformed
 * vertices) and on the T&L HAL device; 32 bpp: within 2 of the float
 * result */
static void tablefog_tests(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    static char names[2 * TF_NCASES][120];
    DWORD dev, i;
    const char *saved = phase;
    phase = "TF";
    for (dev = 0; dev < 2; dev++) {
        g_hal = dev ? &IID_IDirect3DTnLHalDevice : &IID_IDirect3DHALDevice;
        for (i = 0; i < TF_NCASES; i++) {
            char *n = names[dev * TF_NCASES + i];
            if (tf_cases[i].kind == TFK_DX3) continue;      /* L1's (x_tablefog) */
            wsprintfA(n, "%s: table fog, %s", dev ? "T&L HAL" : "HAL", tf_cases[i].name);
            g_tf = &tf_cases[i];
            expect_scene(dd, d3d, scene_tablefog, n, want_tablefog, 2);
        }
    }
    g_hal = &IID_IDirect3DHALDevice;
    g_tf = &tf_cases[0];
    phase = saved;
}

/* ------------------------------------------- L: the DX5/DX6 interfaces */

/*
 * Legacy Direct3D (hal32/design.md "Pre-DX7 contexts"): the same
 * kind of scenes through IDirect3D3/IDirect3DDevice3 (DX6: SetTexture and
 * the DX5 render states) and, where the runtime offers IDirect3D2 to this
 * program, IDirect3DDevice2 (DX5: TEXTUREHANDLE from
 * IDirect3DTexture2::GetHandle). Pre-transformed D3DTLVERTEX quads; the
 * DX5 texture states TEXTUREMAPBLEND (every value), TEXTUREMAG/MIN,
 * TEXTUREADDRESS(U/V), BORDERCOLOR and MIPMAPLODBIAS; HAL against the RGB
 * device where it is exact, else against the expected texels. The HAL
 * logs `legacy:` lines that say who translated what.
 */
typedef struct {
    int ver;                            /* 2: IDirect3DDevice2, 3: IDirect3DDevice3 */
    LPDIRECT3DDEVICE2 d2;
    LPDIRECT3DDEVICE3 d3;
    DWORD mem;
    LPDIRECT3DVIEWPORT3 vp3;            /* the current viewport of a version-3 device (Clear2) */
    LPDIRECT3DVIEWPORT2 vp2;            /* the current viewport of a version-2 device (Clear) */
    LPDIRECTDRAWSURFACE4 rt;            /* the target (lscene_zmixed's DX7 device) */
} LDEV;
typedef void (*LSCENE)(LDEV *);

static LPDIRECTDRAW4 l_dd4;
static LPDIRECT3D2 l_d3d2;
static LPDIRECT3D3 l_d3d3;
static LPDIRECTDRAWSURFACE4 l_tex[16];
static LPDIRECT3DTEXTURE2 l_tex2[16];
static DWORD l_ntex;
static BOOL l_zbuf;                     /* l_render: a 16-bit Z buffer attached to the target, in l_z */
static LPDIRECTDRAWSURFACE4 l_z;
static BOOL l_ckey_on;                  /* l_texture: with a source colour key of pixel value l_ckey */
static DWORD l_ckey;

/* a render state; one the runtime refuses is said once per interface
 * (a scene that sets nothing would compare equal on both devices) */
static void l_rs(LDEV *d, D3DRENDERSTATETYPE rs, DWORD v)
{
    static DWORD refused[2][8];
    HRESULT hr = d->ver == 2 ? IDirect3DDevice2_SetRenderState(d->d2, rs, v) : IDirect3DDevice3_SetRenderState(d->d3, rs, v);
    DWORD *r = &refused[d->ver == 2][((DWORD)rs >> 5) & 7];
    if (FAILED(hr) && (DWORD)rs < 256 && !(*r & (1u << (rs & 31)))) {
        *r |= 1u << (rs & 31);
        check(FALSE, "L%d: the runtime refuses render state %lu = %lx on the %s device (%08lx)", d->ver, (DWORD)rs, v,
              d->mem == DDSCAPS_VIDEOMEMORY ? "HAL" : "RGB", hr);
    }
}

static LPDIRECTDRAWSURFACE4 l_surface(DWORD w, DWORD h, DWORD caps, const DDPIXELFORMAT *pf)
{
    DDSURFACEDESC2 sd;
    LPDIRECTDRAWSURFACE4 s = NULL;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | (pf ? DDSD_PIXELFORMAT : 0);
    sd.dwWidth = w;
    sd.dwHeight = h;
    sd.ddsCaps.dwCaps = caps;
    if (pf) sd.ddpfPixelFormat = *pf;
    return SUCCEEDED(IDirectDraw4_CreateSurface(l_dd4, &sd, &s, NULL)) ? s : NULL;
}

static void l_fill_level(LPDIRECTDRAWSURFACE4 s, DWORD f, DWORD l, TEXELS tx)
{
    DDSURFACEDESC2 sd;
    DWORD x, y;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface4_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) return;
    for (y = 0; y < sd.dwHeight; y++)
        for (x = 0; x < sd.dwWidth; x++) {
            DWORD c = tx(l, x, y), v = field(c >> 16 & 0xFF, tfmt[f].r) | field(c >> 8 & 0xFF, tfmt[f].g) |
                                         field(c & 0xFF, tfmt[f].b) | field(c >> 24, tfmt[f].a);
            BYTE *p = (BYTE *)sd.lpSurface + y * sd.lPitch + x * (tfmt[f].bpp / 8);
            if (tfmt[f].bpp == 16) *(WORD *)p = (WORD)v;
            else *(DWORD *)p = v;
        }
    IDirectDrawSurface4_Unlock(s, NULL);
}

/* a texture for the device (video memory for the HAL, system memory for
 * the RGB device), bound to stage 0 the interface's way: SetTexture for
 * IDirect3DDevice3, D3DRENDERSTATE_TEXTUREHANDLE for IDirect3DDevice2 */
static BOOL l_texture(LDEV *d, DWORD w, DWORD h, DWORD f, DWORD levels, TEXELS tx)
{
    DDSURFACEDESC2 sd;
    LPDIRECTDRAWSURFACE4 s = NULL, l;
    LPDIRECT3DTEXTURE2 t2 = NULL;
    DDSCAPS2 caps;
    D3DTEXTUREHANDLE th = 0;
    DWORD i;
    HRESULT hr;
    if (l_ntex == 16) return FALSE;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | (levels > 1 ? DDSD_MIPMAPCOUNT : 0);
    sd.dwWidth = w;
    sd.dwHeight = h;
    sd.dwMipMapCount = levels;
    sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | d->mem | (levels > 1 ? DDSCAPS_MIPMAP | DDSCAPS_COMPLEX : 0);
    sd.ddpfPixelFormat.dwSize = sizeof sd.ddpfPixelFormat;
    sd.ddpfPixelFormat.dwFlags = DDPF_RGB | (tfmt[f].a ? DDPF_ALPHAPIXELS : 0);
    sd.ddpfPixelFormat.dwRGBBitCount = tfmt[f].bpp;
    sd.ddpfPixelFormat.dwRBitMask = tfmt[f].r;
    sd.ddpfPixelFormat.dwGBitMask = tfmt[f].g;
    sd.ddpfPixelFormat.dwBBitMask = tfmt[f].b;
    sd.ddpfPixelFormat.dwRGBAlphaBitMask = tfmt[f].a;
    if (l_ckey_on) {
        sd.dwFlags |= DDSD_CKSRCBLT;
        sd.ddckCKSrcBlt.dwColorSpaceLowValue = sd.ddckCKSrcBlt.dwColorSpaceHighValue = l_ckey;
    }
    if (FAILED(hr = IDirectDraw4_CreateSurface(l_dd4, &sd, &s, NULL))) {
        say("legacy texture %lux%lu %s: CreateSurface %08lx", w, h, tfmt[f].name, hr);
        return FALSE;
    }
    l = s;
    IDirectDrawSurface4_AddRef(l);
    for (i = 0; i < levels && l; i++) {
        LPDIRECTDRAWSURFACE4 next = NULL;
        l_fill_level(l, f, i, tx);
        ZeroMemory(&caps, sizeof caps);
        caps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP;
        if (i + 1 < levels) IDirectDrawSurface4_GetAttachedSurface(l, &caps, &next);
        IDirectDrawSurface4_Release(l);
        l = next;
    }
    if (l) IDirectDrawSurface4_Release(l);
    if (FAILED(hr = IDirectDrawSurface4_QueryInterface(s, &IID_IDirect3DTexture2, (LPVOID *)&t2))) {
        say("legacy texture: IDirect3DTexture2 %08lx", hr);
        IDirectDrawSurface4_Release(s);
        return FALSE;
    }
    l_tex[l_ntex] = s;
    l_tex2[l_ntex++] = t2;
    if (d->ver == 3) return SUCCEEDED(IDirect3DDevice3_SetTexture(d->d3, 0, t2));
    if (FAILED(hr = IDirect3DTexture2_GetHandle(t2, d->d2, &th)) || !th) {
        say("legacy texture: GetHandle %08lx (handle %lu)", hr, th);
        return FALSE;
    }
    IDirect3DDevice2_SetRenderState(d->d2, D3DRENDERSTATE_TEXTUREHANDLE, th);
    return TRUE;
}

static void l_untextured(LDEV *d)
{
    if (d->ver == 3) IDirect3DDevice3_SetTexture(d->d3, 0, NULL);
    else IDirect3DDevice2_SetRenderState(d->d2, D3DRENDERSTATE_TEXTUREHANDLE, 0);
}

static void l_release_textures(void)
{
    while (l_ntex) {
        l_ntex--;
        IDirect3DTexture2_Release(l_tex2[l_ntex]);
        IDirectDrawSurface4_Release(l_tex[l_ntex]);
    }
}

/* a D3DTLVERTEX quad (x0, y0)-(x1, y1), texture coordinates (u0, v0)-(u1, v1) */
static void l_quad_z(LDEV *d, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, DWORD color,
                     float z)
{
    D3DTLVERTEX v[4];
    DWORD i;
    for (i = 0; i < 4; i++) {
        v[i].sx = (i & 1) ? x1 : x0;
        v[i].sy = (i & 2) ? y1 : y0;
        v[i].sz = z;
        v[i].rhw = 1.0f;
        v[i].color = color;
        v[i].specular = 0;
        v[i].tu = (i & 1) ? u1 : u0;
        v[i].tv = (i & 2) ? v1 : v0;
    }
    if (d->ver == 2) IDirect3DDevice2_DrawPrimitive(d->d2, D3DPT_TRIANGLESTRIP, D3DVT_TLVERTEX, v, 4, 0);
    else IDirect3DDevice3_DrawPrimitive(d->d3, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, v, 4, 0);
}

static void l_quad(LDEV *d, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, DWORD color)
{
    l_quad_z(d, x0, y0, x1, y1, u0, v0, u1, v1, color, 0.5f);
}

/* the scene on a version-2 or -3 device of the given type into a w x h
 * target (pf NULL: the desktop's format), cleared to 0x101010 by a
 * DirectDraw colour fill first (a viewport's Clear would need a
 * background material) */
static BOOL l_render(int ver, REFCLSID type, DWORD mem, const DDPIXELFORMAT *pf, DWORD w, DWORD h, LSCENE scene,
                     LPDIRECTDRAWSURFACE4 *out)
{
    LPDIRECTDRAWSURFACE4 rt;
    LPDIRECTDRAWSURFACE rt1 = NULL;
    LDEV d;
    D3DVIEWPORT2 vp;
    LPDIRECT3DVIEWPORT2 vp2 = NULL;
    LPDIRECT3DVIEWPORT3 vp3 = NULL;
    DDBLTFX fx;
    HRESULT hr = E_FAIL;
    BOOL ok = FALSE;
    *out = NULL;
    ZeroMemory(&d, sizeof d);
    d.ver = ver;
    d.mem = mem;
    if (!(rt = l_surface(w, h, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | mem, pf))) return FALSE;
    d.rt = rt;
    l_z = NULL;
    if (l_zbuf) {
        DDPIXELFORMAT zpf;
        ZeroMemory(&zpf, sizeof zpf);
        zpf.dwSize = sizeof zpf;
        zpf.dwFlags = DDPF_ZBUFFER;
        zpf.dwZBufferBitDepth = 16;
        zpf.dwZBitMask = 0xFFFF;
        if (!(l_z = l_surface(w, h, DDSCAPS_ZBUFFER | mem, &zpf)) || FAILED(IDirectDrawSurface4_AddAttachedSurface(rt, l_z))) {
            say("L%d: %s device: no 16-bit Z buffer on the target", ver, mem == DDSCAPS_VIDEOMEMORY ? "HAL" : "RGB");
            if (l_z) IDirectDrawSurface4_Release(l_z);
            l_z = NULL;
            IDirectDrawSurface4_Release(rt);
            return FALSE;
        }
    }
    ZeroMemory(&fx, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = 0x00101010;
    IDirectDrawSurface4_Blt(rt, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    ZeroMemory(&vp, sizeof vp);
    vp.dwSize = sizeof vp;
    vp.dwWidth = w;
    vp.dwHeight = h;
    vp.dvClipX = -1.0f;
    vp.dvClipY = 1.0f;
    vp.dvClipWidth = 2.0f;
    vp.dvClipHeight = 2.0f;
    vp.dvMaxZ = 1.0f;
    if (ver == 3) {
        if (FAILED(hr = IDirect3D3_CreateDevice(l_d3d3, type, rt, &d.d3, NULL))) goto done;
        if (FAILED(IDirect3D3_CreateViewport(l_d3d3, &vp3, NULL))) goto done;
        IDirect3DDevice3_AddViewport(d.d3, vp3);
        IDirect3DViewport3_SetViewport2(vp3, &vp);
        IDirect3DDevice3_SetCurrentViewport(d.d3, vp3);
        d.vp3 = vp3;
        if (FAILED(IDirect3DDevice3_BeginScene(d.d3))) goto done;
        scene(&d);
        IDirect3DDevice3_EndScene(d.d3);
    } else {
        if (FAILED(IDirectDrawSurface4_QueryInterface(rt, &IID_IDirectDrawSurface, (LPVOID *)&rt1))) goto done;
        if (FAILED(hr = IDirect3D2_CreateDevice(l_d3d2, type, rt1, &d.d2))) goto done;
        if (FAILED(IDirect3D2_CreateViewport(l_d3d2, &vp2, NULL))) goto done;
        IDirect3DDevice2_AddViewport(d.d2, vp2);
        IDirect3DViewport2_SetViewport2(vp2, &vp);
        IDirect3DDevice2_SetCurrentViewport(d.d2, vp2);
        d.vp2 = vp2;
        if (FAILED(IDirect3DDevice2_BeginScene(d.d2))) goto done;
        scene(&d);
        IDirect3DDevice2_EndScene(d.d2);
    }
    ok = TRUE;
done:
    if (!ok) say("L%d: %s device on a %s target: %08lx", ver, mem == DDSCAPS_VIDEOMEMORY ? "HAL" : "RGB",
                 pf ? "32-bit" : "desktop-format", hr);
    if (vp3) { IDirect3DDevice3_DeleteViewport(d.d3, vp3); IDirect3DViewport3_Release(vp3); }
    if (vp2) { IDirect3DDevice2_DeleteViewport(d.d2, vp2); IDirect3DViewport2_Release(vp2); }
    if (d.d3) IDirect3DDevice3_Release(d.d3);
    if (d.d2) IDirect3DDevice2_Release(d.d2);
    if (l_z) {
        IDirectDrawSurface4_DeleteAttachedSurface(rt, 0, l_z);
        IDirectDrawSurface4_Release(l_z);
        l_z = NULL;
    }
    l_release_textures();
    if (rt1) IDirectDrawSurface_Release(rt1);
    if (ok) *out = rt;
    else IDirectDrawSurface4_Release(rt);
    return ok;
}

static DWORD l_pixel(const DDSURFACEDESC2 *sd, DWORD x, DWORD y)
{
    return *(const DWORD *)((const BYTE *)sd->lpSurface + y * sd->lPitch + x * 4) & 0xFFFFFF;
}

static int l_ver;                       /* the interface the scenes run on */
static DWORD l_hash;                    /* l_compare: FNV-1a of the HAL's image */

/* the scene on the HAL and on the RGB device, compared like compare_scene */
static void l_compare(LSCENE scene, const char *name, DWORD tol)
{
    const DWORD w = 70, h = 45;
    LPDIRECTDRAWSURFACE4 a, b;
    DDSURFACEDESC2 sa, sb;
    DDPIXELFORMAT pf;
    DWORD x, y, cover = 0, color = 0, worst = 0, nshow = 0, drawn = 0;
    char where[200];
    ZeroMemory(&pf, sizeof pf);
    pf.dwSize = sizeof pf;
    pf.dwFlags = DDPF_RGB;
    pf.dwRGBBitCount = 32;
    pf.dwRBitMask = 0x00FF0000;
    pf.dwGBitMask = 0x0000FF00;
    pf.dwBBitMask = 0x000000FF;
    if (!l_render(l_ver, &IID_IDirect3DHALDevice, DDSCAPS_VIDEOMEMORY, NULL, w, h, scene, &a)) {
        check(FALSE, "L%d %s: HAL device", l_ver, name);
        return;
    }
    if (!l_render(l_ver, &IID_IDirect3DRGBDevice, DDSCAPS_SYSTEMMEMORY, &pf, w, h, scene, &b)) {
        say("SKIP L%d %s: no RGB device to compare with", l_ver, name);
        IDirectDrawSurface4_Release(a);
        return;
    }
    where[0] = 0;
    l_hash = 2166136261u;
    ZeroMemory(&sa, sizeof sa);
    sa.dwSize = sizeof sa;
    ZeroMemory(&sb, sizeof sb);
    sb.dwSize = sizeof sb;
    if (SUCCEEDED(IDirectDrawSurface4_Lock(a, NULL, &sa, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        if (SUCCEEDED(IDirectDrawSurface4_Lock(b, NULL, &sb, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++) {
                    DWORD pa = l_pixel(&sa, x, y), pb = l_pixel(&sb, x, y), k, d = 0;
                    BOOL ca = pa != 0x101010, cb = pb != 0x101010;
                    l_hash = (l_hash ^ pa) * 16777619u;
                    for (k = 0; k < 24; k += 8) {
                        DWORD u = (pa >> k) & 0xFF, v = (pb >> k) & 0xFF, dd_ = u > v ? u - v : v - u;
                        if (dd_ > d) d = dd_;
                    }
                    drawn += ca;
                    if (ca != cb) cover++;
                    else if (d > tol) color++;
                    if (d > worst) worst = d;
                    if ((ca != cb || d > tol) && nshow < 3) {
                        wsprintfA(where + lstrlenA(where), " (%lu,%lu) %06lx/%06lx", x, y, pa, pb);
                        nshow++;
                    }
                }
            IDirectDrawSurface4_Unlock(b, NULL);
        }
        IDirectDrawSurface4_Unlock(a, NULL);
    }
    if (soft_check && (cover || color))
        say("NOTE L%d %s vs RGB (not advertised): %lu pixels covered on one device only, %lu differ by more than %lu%s%s",
            l_ver, name, cover, color, tol, nshow ? "; HAL/ref at" : "", where);
    else if (soft_check)
        say("NOTE L%d %s vs RGB (not advertised): the same (worst %lu)", l_ver, name, worst);
    else
        check(!cover && !color && drawn, "L%d %s vs RGB: %lu pixels covered on one device only, %lu differ by more than %lu "
              "(worst %lu, %lu drawn)%s%s", l_ver, name, cover, color, tol, worst, drawn, nshow ? "; HAL/ref at" : "", where);
    IDirectDrawSurface4_Release(a);
    IDirectDrawSurface4_Release(b);
}

/* the scene on the HAL against the expected texels (what the RGB device
 * does not do exactly: bilinear weights, LOD, LOD bias) */
static void l_expect(LSCENE scene, const char *name, EXPECT want, DWORD tol)
{
    const DWORD w = 70, h = 45;
    LPDIRECTDRAWSURFACE4 a;
    DDSURFACEDESC2 sa;
    DWORD x, y, bad = 0, worst = 0, nshow = 0;
    char where[200];
    where[0] = 0;
    if (!l_render(l_ver, &IID_IDirect3DHALDevice, DDSCAPS_VIDEOMEMORY, NULL, w, h, scene, &a)) {
        check(FALSE, "L%d %s: HAL device", l_ver, name);
        return;
    }
    ZeroMemory(&sa, sizeof sa);
    sa.dwSize = sizeof sa;
    if (SUCCEEDED(IDirectDrawSurface4_Lock(a, NULL, &sa, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                DWORD e = want(x, y), g = l_pixel(&sa, x, y), k, d = 0;
                if (e == NOCHECK) continue;
                for (k = 0; k < 24; k += 8) {
                    DWORD u = (g >> k) & 0xFF, v = (e >> k) & 0xFF, dd_ = u > v ? u - v : v - u;
                    if (dd_ > d) d = dd_;
                }
                if (d > worst) worst = d;
                if (d > tol) {
                    bad++;
                    if (want == want_farplane && y >= 2 && (y - 2) / 5 < FP_ROWS) fp_bad[(y - 2) / 5]++;
                    if (nshow++ < 3) wsprintfA(where + lstrlenA(where), " (%lu,%lu) %06lx/%06lx", x, y, g, e & 0xFFFFFF);
                }
            }
        IDirectDrawSurface4_Unlock(a, NULL);
    } else {
        bad = w * h;
    }
    if (fp_note)
        say("NOTE L%d %s (not counted): %lu pixels differ from the rows drawn whole", l_ver, name, bad);
    else
        check(!bad, "L%d %s (exact): %lu pixels differ by more than %lu (worst %lu)%s%s", l_ver, name, bad, tol, worst,
              nshow ? "; HAL/expected at" : "", where);
    IDirectDrawSurface4_Release(a);
}

/* the DX5 defaults the scenes rely on, said explicitly */
static void l_base(LDEV *d)
{
    l_rs(d, D3DRENDERSTATE_ZENABLE, FALSE);
    l_rs(d, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    l_rs(d, D3DRENDERSTATE_DITHERENABLE, FALSE);
    l_rs(d, D3DRENDERSTATE_SPECULARENABLE, FALSE);
    l_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    l_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_MODULATE);
    l_rs(d, D3DRENDERSTATE_TEXTUREMAG, D3DFILTER_NEAREST);
    l_rs(d, D3DRENDERSTATE_TEXTUREMIN, D3DFILTER_NEAREST);
    l_rs(d, D3DRENDERSTATE_TEXTUREADDRESS, D3DTADDRESS_WRAP);
    l_untextured(d);
}

/* TEXTUREMAPBLEND: an untextured quad (handle 0: Gouraud only), then the
 * texture over everything with the value under test, alpha blended, so
 * the alpha each value gives shows in the colour; the diffuse has alpha
 * 0x80, the texture alpha falls along x (tx_alpha) or there is none */
static DWORD l_blend, l_fmt;
static void lscene_blend(LDEV *d)
{
    l_base(d);
    l_quad(d, 20.5f, 10.5f, 50.5f, 30.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF2080F0);
    if (!l_texture(d, 8, 8, l_fmt, 1, tfmt[l_fmt].a ? tx_alpha : tx_grid)) return;
    l_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
    l_rs(d, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
    l_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, l_blend);
    l_quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0x80C0A060);
}

/* SHADEMODE FLAT with a MODULATE texture: a strip with a colour per
 * vertex (the game's way: Sega Bass Fishing through IDirect3DDevice3) */
static void lscene_flat(LDEV *d)
{
    static const DWORD col[4] = { 0xFFFF8040, 0xFF40FF80, 0xFF8040FF, 0xFFFFFFFF };
    D3DTLVERTEX v[4];
    DWORD i;
    l_base(d);
    if (!l_texture(d, 8, 8, TF_A8R8G8B8, 1, tx_grid)) return;
    l_rs(d, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT);
    for (i = 0; i < 4; i++) {
        v[i].sx = (i & 1) ? 63.5f : -0.5f;
        v[i].sy = (i & 2) ? 39.5f : -0.5f;
        v[i].sz = 0.5f;
        v[i].rhw = 1.0f;
        v[i].color = col[i];
        v[i].specular = 0;
        v[i].tu = (i & 1) ? 1.0f : 0.0f;
        v[i].tv = (i & 2) ? 1.0f : 0.0f;
    }
    if (d->ver == 2) IDirect3DDevice2_DrawPrimitive(d->d2, D3DPT_TRIANGLESTRIP, D3DVT_TLVERTEX, v, 4, 0);
    else IDirect3DDevice3_DrawPrimitive(d->d3, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, v, 4, 0);
    l_rs(d, D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD);
}

/* the same with a different rhw at each vertex and one (white) texel over
 * the strip: each triangle its first vertex's colour, whatever the pixel's w
 * (Sega Bass Fishing's water, 2026-11-17: scene_flat_w) */
static void lscene_flat_w(LDEV *d)
{
    static const DWORD col[4] = { 0xFFFF8040, 0xFF40FF80, 0xFF8040FF, 0xFFFFFFFF };
    static const float rhw[4] = { 1.0f, 0.25f, 0.05f, 0.5f };
    D3DTLVERTEX v[4];
    DWORD i;
    l_base(d);
    if (!l_texture(d, 8, 8, TF_A8R8G8B8, 1, tx_grid)) return;
    l_rs(d, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT);
    for (i = 0; i < 4; i++) {
        v[i].sx = (i & 1) ? 63.5f : -0.5f;
        v[i].sy = (i & 2) ? 39.5f : -0.5f;
        v[i].sz = 0.5f;
        v[i].rhw = rhw[i];
        v[i].color = col[i];
        v[i].specular = 0;
        v[i].tu = 0.9375f;                /* the grid's white texel */
        v[i].tv = 0.9375f;
    }
    if (d->ver == 2) IDirect3DDevice2_DrawPrimitive(d->d2, D3DPT_TRIANGLESTRIP, D3DVT_TLVERTEX, v, 4, 0);
    else IDirect3DDevice3_DrawPrimitive(d->d3, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, v, 4, 0);
    l_rs(d, D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD);
}

/* MODULATE, then a texture with alpha replaced by one without (and back):
 * MODULATE's alpha must follow the bound texture's format */
static void lscene_modulate_switch(LDEV *d)
{
    l_base(d);
    l_quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF2080F0);
    l_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
    l_rs(d, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
    l_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_MODULATE);
    if (!l_texture(d, 8, 8, TF_A8R8G8B8, 1, tx_alpha)) return;
    l_quad(d, -0.5f, -0.5f, 31.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0x80C0A060);
    /* 16 rows for 8 texels: no pixel centre on a texel edge (20 rows put
     * one every 2.5 rows, where the HAL and the RGB device pick different
     * texels: the first VM run, 2026-11-10) */
    if (!l_texture(d, 8, 8, TF_R5G6B5, 1, tx_grid)) return;
    l_quad(d, 31.5f, -0.5f, 63.5f, 15.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0x80C0A060);
    if (!l_texture(d, 8, 8, TF_A4R4G4B4, 1, tx_alpha)) return;
    l_quad(d, 31.5f, 19.5f, 63.5f, 35.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0x80C0A060);
}

/* TEXTUREMAG/MIN LINEAR: bilinear, as the DX7 scene "bilinear" */
static void lscene_bilinear(LDEV *d)
{
    l_base(d);
    if (!l_texture(d, 8, 8, TF_A8R8G8B8, 1, tx_grid)) return;
    l_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_DECAL);
    l_rs(d, D3DRENDERSTATE_TEXTUREMAG, D3DFILTER_LINEAR);
    l_rs(d, D3DRENDERSTATE_TEXTUREMIN, D3DFILTER_LINEAR);
    l_quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

/* NEAREST at 1:1 with texel corners on pixel centres, as the Shadows of
 * the Empire demo draws its font (docs/software.md): 6x12 quads at integer
 * positions, each a 6x12 block of a 64x64 texture from integer texel
 * coordinates, so every pixel centre lies on a texel's top-left corner.
 * D3D's arithmetic gives the texel right of and below it (u * 64 is the
 * integer itself). The card's interpolation leaves the coordinate a hair
 * either side, so without the nudge of pre-DX7 contexts (hal32/design.md
 * 16 "The nudge of pre-DX7 contexts") most quads lost or doubled a column
 * or a row.
 * Quad (i, j) of the 10 x 3 grid lies at (1 + 7i, 1 + 14j) and shows the
 * texels from (TE_U(i, j), TE_V(i, j)). te_rhw: the vertices' rhw, 1 or
 * the demo's 0.0001. Also L1's execute buffer (x_texedge). */
#define TE_QW 6
#define TE_QH 12
#define TE_NX 10
#define TE_NY 3
#define TE_U(i, j) (((i) * 5 + (j) * 3) % (64 - TE_QW))
#define TE_V(i, j) (((j) * 17 + (i) * 3) % (64 - TE_QH))
static float te_rhw = 1.0f;

/* neighbours 36 apart in red (along x) or green (along y): a texel one
 * off shows in a 16-bit target too */
static DWORD tx_edge(DWORD l, DWORD x, DWORD y)
{
    (void)l;
    return 0xFF000000 | ((x & 7) * 36) << 16 | ((y & 7) * 36) << 8 | ((x >> 3) + (y >> 3) * 8) * 4;
}

/* the four corners of quad (i, j), in TRIANGLESTRIP order */
static void te_quad(D3DTLVERTEX *v, DWORD i, DWORD j)
{
    DWORD k;
    for (k = 0; k < 4; k++) {
        v[k].sx = (float)(1 + 7 * i + ((k & 1) ? TE_QW : 0));
        v[k].sy = (float)(1 + 14 * j + ((k & 2) ? TE_QH : 0));
        v[k].sz = 0.5f;
        v[k].rhw = te_rhw;
        v[k].color = 0xFFFFFFFF;
        v[k].specular = 0;
        v[k].tu = (float)(TE_U(i, j) + ((k & 1) ? TE_QW : 0)) / 64.0f;
        v[k].tv = (float)(TE_V(i, j) + ((k & 2) ? TE_QH : 0)) / 64.0f;
    }
}

static DWORD want_texedge(DWORD x, DWORD y)
{
    DWORD i, j;
    if (x < 1 || y < 1) return 0x101010;
    i = (x - 1) / 7;
    j = (y - 1) / 14;
    if (i >= TE_NX || j >= TE_NY || (x - 1) % 7 >= TE_QW || (y - 1) % 14 >= TE_QH) return 0x101010;
    return tx_edge(0, TE_U(i, j) + (x - 1) % 7, TE_V(i, j) + (y - 1) % 14) & 0xFFFFFF;
}

static void lscene_texedge(LDEV *d)
{
    D3DTLVERTEX v[4];
    DWORD i, j;
    l_base(d);
    if (!l_texture(d, 64, 64, TF_A8R8G8B8, 1, tx_edge)) return;
    l_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_DECAL);
    l_rs(d, D3DRENDERSTATE_TEXTUREMAG, D3DFILTER_NEAREST);
    l_rs(d, D3DRENDERSTATE_TEXTUREMIN, D3DFILTER_NEAREST);
    for (j = 0; j < TE_NY; j++)
        for (i = 0; i < TE_NX; i++) {
            te_quad(v, i, j);
            if (d->ver == 2) IDirect3DDevice2_DrawPrimitive(d->d2, D3DPT_TRIANGLESTRIP, D3DVT_TLVERTEX, v, 4, 0);
            else IDirect3DDevice3_DrawPrimitive(d->d3, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, v, 4, 0);
        }
}

/* TEXTUREMIN with a nearest-level filter (MIPNEAREST, MIPLINEAR): the
 * level by size, as the DX7 scene "mip levels by size"; one colour per
 * level, so the filter within a level does not show */
static DWORD l_min;
static void lscene_mip(LDEV *d)
{
    float x = -0.5f, s = 32.0f;
    DWORD i;
    l_base(d);
    if (!l_texture(d, 32, 32, TF_A8R8G8B8, 6, tx_levels)) return;
    l_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_DECAL);
    l_rs(d, D3DRENDERSTATE_TEXTUREMIN, l_min);
    for (i = 0; i < 5; i++, x += s + 1.0f, s *= 0.5f) l_quad(d, x, -0.5f, x + s, -0.5f + s, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

/* TEXTUREMIN with a filter between levels (LINEARMIPNEAREST,
 * LINEARMIPLINEAR: the DX5 SDK's "interpolates between the two nearest
 * mipmaps"; Wine's table, vmhal9x reads LINEARMIPNEAREST the GL way):
 * halfway between levels 0 and 1, as the DX7 scene "linear mip filter" */
static void lscene_miplinear(LDEV *d)
{
    l_base(d);
    if (!l_texture(d, 32, 32, TF_A8R8G8B8, 6, tx_levels)) return;
    l_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_DECAL);
    l_rs(d, D3DRENDERSTATE_TEXTUREMIN, l_min);
    l_quad(d, -0.5f, -0.5f, 22.127f, 22.127f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

/* MIPMAPLODBIAS +1 on a 32-pixel quad (LOD 0): level 1 */
static void lscene_lodbias(LDEV *d)
{
    union { float f; DWORD u; } b;
    l_base(d);
    if (!l_texture(d, 32, 32, TF_A8R8G8B8, 6, tx_levels)) return;
    l_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_DECAL);
    l_rs(d, D3DRENDERSTATE_TEXTUREMIN, D3DFILTER_MIPNEAREST);
    b.f = 1.0f;
    l_rs(d, D3DRENDERSTATE_MIPMAPLODBIAS, b.u);
    l_quad(d, -0.5f, -0.5f, 31.5f, 31.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
}

static DWORD want_lodbias(DWORD x, DWORD y)
{
    if (x < 32 && y < 32) return tx_levels(1, 0, 0) & 0xFFFFFF;
    return 0x101010;
}

/* TEXTUREADDRESS WRAP, MIRROR, CLAMP and TEXTUREADDRESSU/V BORDER with
 * BORDERCOLOR, as the DX7 scene "address modes"; then U and V apart */
static void lscene_address(LDEV *d)
{
    static const DWORD mode[3] = { D3DTADDRESS_WRAP, D3DTADDRESS_MIRROR, D3DTADDRESS_CLAMP };
    DWORD i;
    l_base(d);
    if (!l_texture(d, 4, 4, TF_A8R8G8B8, 1, tx_grid)) return;
    l_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_DECAL);
    l_rs(d, D3DRENDERSTATE_BORDERCOLOR, 0xFF80FF40);
    for (i = 0; i < 4; i++) {
        float x = -0.5f + (float)(i & 1) * 34.0f, y = -0.5f + (float)(i >> 1) * 22.0f;
        if (i < 3) {
            l_rs(d, D3DRENDERSTATE_TEXTUREADDRESS, mode[i]);
        } else {
            l_rs(d, D3DRENDERSTATE_TEXTUREADDRESSU, D3DTADDRESS_BORDER);
            l_rs(d, D3DRENDERSTATE_TEXTUREADDRESSV, D3DTADDRESS_BORDER);
        }
        l_quad(d, x, y, x + 32.0f, y + 20.0f, -1.0f, -1.0f, 2.0f, 2.0f, 0xFFFFFFFF);
    }
}

static void lscene_address_uv(LDEV *d)
{
    l_base(d);
    if (!l_texture(d, 4, 4, TF_A8R8G8B8, 1, tx_grid)) return;
    l_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_DECAL);
    l_rs(d, D3DRENDERSTATE_TEXTUREADDRESSU, D3DTADDRESS_MIRROR);
    l_rs(d, D3DRENDERSTATE_TEXTUREADDRESSV, D3DTADDRESS_CLAMP);
    l_quad(d, -0.5f, -0.5f, 31.5f, 19.5f, -1.0f, -1.0f, 2.0f, 2.0f, 0xFFFFFFFF);
    l_rs(d, D3DRENDERSTATE_TEXTUREADDRESSU, D3DTADDRESS_CLAMP);
    l_rs(d, D3DRENDERSTATE_TEXTUREADDRESSV, D3DTADDRESS_WRAP);
    l_quad(d, 33.5f, -0.5f, 65.5f, 19.5f, -1.0f, -1.0f, 2.0f, 2.0f, 0xFFFFFFFF);
}

/* colour keying through the DX6 / DX5 interfaces (want_ckey, mode 0):
 * the background untextured, then the keyed texture with
 * TEXTUREMAPBLEND COPY and COLORKEYENABLE as ck_enable says */
static void lscene_ckey(LDEV *d)
{
    BOOL ok;
    l_base(d);
    l_quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, CK_BG);
    l_ckey_on = TRUE;
    l_ckey = ck_raw(CK_KEY, ck_fmt);
    ok = l_texture(d, 8, 8, ck_fmt, 1, tx_keyed);
    l_ckey_on = FALSE;
    if (!ok) return;
    l_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_COPY);
    l_rs(d, D3DRENDERSTATE_COLORKEYENABLE, ck_enable);
    l_quad(d, -0.5f, -0.5f, 63.5f, 39.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
    l_rs(d, D3DRENDERSTATE_COLORKEYENABLE, FALSE);
}

/* the 16-bit depth at (x, y) of l_z through Lock (0xFFFFFFFF: the lock
 * failed), or with a value, that depth written into w x h there */
static DWORD l_z16(DWORD x, DWORD y, DWORD write, DWORD w, DWORD h)
{
    DDSURFACEDESC2 sd;
    DWORD v = 0xFFFFFFFF, i, j;
    if (!l_z) return v;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface4_Lock(l_z, NULL, &sd, DDLOCK_WAIT | (write ? 0 : DDLOCK_READONLY), NULL))) return v;
    if (write) {
        for (j = 0; j < h; j++)
            for (i = 0; i < w; i++) *(WORD *)((BYTE *)sd.lpSurface + (y + j) * sd.lPitch + (x + i) * 2) = (WORD)write;
    } else {
        v = *(const WORD *)((const BYTE *)sd.lpSurface + y * sd.lPitch + x * 2);
    }
    IDirectDrawSurface4_Unlock(l_z, NULL);
    return v;
}

/* Motorhead's light pass through the DX5/DX6 interfaces (the game is
 * DX5; docs/history/hardware-2026-12-13.md 2026-11-12), as scene_lights: the sky at 0.999
 * with ZFUNC ALWAYS, a wall at 0.25 on the left, the Z buffer locked and
 * read at two points (the game's lens-flare visibility test) and the
 * depths drawn as markers (red = z >> 8; green: the lock failed), the
 * flare with the game's states (ONE/ONE, Z test on, Z write off, alpha
 * test GREATER, point sampling, TEXTUREMAPBLEND MODULATE on an A4R4G4B4
 * texture), then a writable lock writing 0.125 into a rectangle that a
 * quad at 0.5 then fails the Z test in */
static void lscene_lights(LDEV *d)
{
    DWORD za, zb, i;
    l_base(d);
    l_rs(d, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
    l_quad_z(d, -0.5f, -0.5f, 69.5f, 44.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF203040, 0.999f);
    l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    l_quad_z(d, -0.5f, -0.5f, 34.5f, 44.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF804020, 0.25f);
    za = l_z16(16, 20, 0, 0, 0);
    zb = l_z16(52, 20, 0, 0, 0);
    say("L%d lights: %s device: z at (16,20) %08lx, at (52,20) %08lx", d->ver, d->mem == DDSCAPS_VIDEOMEMORY ? "HAL" : "RGB",
        za, zb);
    l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
    for (i = 0; i < 2; i++) {
        DWORD v = i ? zb : za;
        float x = i ? 56.5f : 2.5f;
        l_quad_z(d, x, 36.5f, x + 10.0f, 42.5f, 0.0f, 0.0f, 1.0f, 1.0f,
                 v == 0xFFFFFFFF ? 0xFF00FF00 : 0xFF000000 | ((v >> 8) & 0xFF) << 16, 0.999f);
    }
    l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    if (!l_texture(d, 8, 8, TF_A4R4G4B4, 1, tx_alpha)) return;
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, FALSE);
    l_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_SRCBLEND, D3DBLEND_ONE);
    l_rs(d, D3DRENDERSTATE_DESTBLEND, D3DBLEND_ONE);
    l_rs(d, D3DRENDERSTATE_ALPHATESTENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_ALPHAREF, 0x80);
    l_rs(d, D3DRENDERSTATE_ALPHAFUNC, D3DCMP_GREATER);
    l_rs(d, D3DRENDERSTATE_TEXTUREMAG, D3DFILTER_NEAREST);
    l_rs(d, D3DRENDERSTATE_TEXTUREMIN, D3DFILTER_NEAREST);
    l_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_MODULATE);
    l_quad_z(d, 18.5f, 6.5f, 50.5f, 22.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF, 0.5f);  /* 32 x 16 pixels for 8 x 8 texels */
    l_untextured(d);
    l_rs(d, D3DRENDERSTATE_ALPHATESTENABLE, FALSE);
    l_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    l_z16(44, 30, 0x2000, 14, 4);
    l_quad_z(d, 38.5f, 28.5f, 65.5f, 34.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF20C020, 0.5f);
}

static void l_ckey_scenes(void)
{
    static const struct { DWORD fmt; BOOL on; DWORD tol; const char *name; } s[] = {
        { TF_X8R8G8B8, TRUE, 0, "COLORKEYENABLE, keyed X8R8G8B8 texture" },
        { TF_R5G6B5, TRUE, 8, "COLORKEYENABLE, keyed R5G6B5 texture" },
        { TF_X8R8G8B8, FALSE, 0, "COLORKEYENABLE off, keyed X8R8G8B8 texture" },
    };
    DWORD i;
    ck_mode = 0;
    for (i = 0; i < sizeof s / sizeof s[0]; i++) {
        ck_fmt = s[i].fmt;
        ck_enable = s[i].on;
        l_expect(lscene_ckey, s[i].name, want_ckey, s[i].tol);
        l_compare(lscene_ckey, s[i].name, s[i].tol);
    }
    ck_fmt = TF_X8R8G8B8;
}

/* ZBIAS through IDirect3DDevice3 / IDirect3DDevice2 (scene_zbias's rows
 * on the 16-bit Z buffer) */
static void zb_quadl(void *dev, int x0, int y0, int x1, int y1, float z, DWORD bias, DWORD func, DWORD c)
{
    LDEV *d = (LDEV *)dev;
    l_rs(d, D3DRENDERSTATE_ZFUNC, func);
    l_rs(d, D3DRENDERSTATE_ZBIAS, bias);
    l_quad_z(d, (float)x0 - 0.5f, (float)y0 - 0.5f, (float)x1 - 0.5f, (float)y1 - 0.5f, 0.0f, 0.0f, 1.0f, 1.0f, c, z);
}

/* scene_zslope's shadow on the steep ground, as Motorhead draws it
 * (IDirect3DDevice2 there) */
static void zs_quadl(void *dev, int x0, int y0, int x1, int y1, float dz, DWORD bias, DWORD func, BOOL zwrite, DWORD c)
{
    LDEV *d = (LDEV *)dev;
    D3DTLVERTEX v[4];
    DWORD i;
    for (i = 0; i < 4; i++) {
        v[i].sx = (float)((i & 1) ? x1 : x0) - 0.5f;
        v[i].sy = (float)((i & 2) ? y1 : y0) - 0.5f;
        v[i].sz = zs_ground(v[i].sy) - dz;
        v[i].rhw = 1.0f;
        v[i].color = c;
        v[i].specular = 0;
        v[i].tu = 0.0f;
        v[i].tv = 0.0f;
    }
    l_rs(d, D3DRENDERSTATE_ZFUNC, func);
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, zwrite);
    l_rs(d, D3DRENDERSTATE_ZBIAS, bias);
    if (d->ver == 2) IDirect3DDevice2_DrawPrimitive(d->d2, D3DPT_TRIANGLESTRIP, D3DVT_TLVERTEX, v, 4, 0);
    else IDirect3DDevice3_DrawPrimitive(d->d3, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, v, 4, 0);
}

static void lscene_zslope(LDEV *d)
{
    l_base(d);
    l_rs(d, D3DRENDERSTATE_ZENABLE, TRUE);
    zs_layout(zs_quadl, d);
    l_rs(d, D3DRENDERSTATE_ZBIAS, 0);
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_ZENABLE, FALSE);
}

/* Two passes over one surface whose vertices differ in the last bits
 * of y, as Half-Life's Direct3D renderer draws a wall's texture and its
 * lightmap (docs/software.md "Gunman Chronicles and MDK"): the lightmap
 * pass's y lies a few ulps above the texture pass's. Where such a vertex
 * sits on a rounding point of the card's sub-pixel grid, the two passes'
 * triangles get different depth planes, and on a float depth buffer the
 * second pass, ZWRITEENABLE off and ZFUNC LESSEQUAL or EQUAL, fails on a
 * pattern of pixels. The HAL's scaled 24-bit buffer for a 16-bit request
 * stores both passes' depths on its grid (hal32/design.md 14, "The
 * 24-bit buffer"). 24 quads of 10x10 pixels, each a fan of two
 * triangles, their top and bottom edges at k/256 or (k + 1/2)/256 of a
 * pixel above a pixel edge, pass 1 there plus 4 ulps (red), pass 2 there
 * minus 4 ulps (green); depth only along y, 16 quarter steps of a 16-bit
 * step a pixel, on a multiple of 2^-18 at each pixel centre. Every quad
 * must show green. */
#define TP_Q 262144.0                   /* quarter steps of a 16-bit step in 1.0: 2^18 */
static DWORD tp_func;                   /* pass 2's ZFUNC */

static float tp_ulps(float f, int n)
{
    union { float f; DWORD u; } v;
    v.f = f;
    v.u = (DWORD)((long)v.u + n);       /* positive floats: the next or previous one */
    return v.f;
}

static void tp_quad(LDEV *d, DWORD i, DWORD j, int ulps, DWORD c)
{
    D3DTLVERTEX v[4];
    float frac = (float)((i * 7 + j * 13) % 48) / 256.0f + ((i + j) & 1 ? 0.5f / 256.0f : 0.0f);
    float yt = (float)(2 + 11 * j) - 0.5f + frac, yb = yt + 10.0f;
    float x0 = (float)(1 + 11 * i) - 0.5f + 1.0f / 1024.0f, x1 = x0 + 10.0f;
    DWORD k;
    for (k = 0; k < 4; k++) {
        float y = (k == 0 || k == 1) ? yt : yb;
        v[k].sx = (k == 0 || k == 3) ? x0 : x1;
        v[k].sy = tp_ulps(y, ulps);
        v[k].sz = (float)((259600.0 + 16.0 * ((double)y + 0.5)) / TP_Q);
        v[k].rhw = 1.0f;
        v[k].color = c;
        v[k].specular = 0;
        v[k].tu = 0.0f;
        v[k].tv = 0.0f;
    }
    if (d->ver == 2) IDirect3DDevice2_DrawPrimitive(d->d2, D3DPT_TRIANGLEFAN, D3DVT_TLVERTEX, v, 4, 0);
    else IDirect3DDevice3_DrawPrimitive(d->d3, D3DPT_TRIANGLEFAN, D3DFVF_TLVERTEX, v, 4, 0);
}

static DWORD want_twopass(DWORD x, DWORD y)
{
    if (x < 1 || y < 2 || (x - 1) % 11 >= 10 || (y - 2) % 11 >= 10 || (x - 1) / 11 >= 6 || (y - 2) / 11 >= 4) return 0x101010;
    return 0x00FF00;
}

static void lscene_twopass(LDEV *d)
{
    DWORD i, j;
    l_base(d);
    l_rs(d, D3DRENDERSTATE_ZENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
    l_quad_z(d, -0.5f, -0.5f, 69.5f, 44.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF101010, 0.999f);
    l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    for (j = 0; j < 4; j++)
        for (i = 0; i < 6; i++) tp_quad(d, i, j, 4, 0xFFFF0000);
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, FALSE);
    l_rs(d, D3DRENDERSTATE_ZFUNC, tp_func);
    for (j = 0; j < 4; j++)
        for (i = 0; i < 6; i++) tp_quad(d, i, j, -4, 0xFF00FF00);
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    l_rs(d, D3DRENDERSTATE_ZENABLE, FALSE);
}

/* The 16-bit Z scenes of z16rows.h (hal32/design.md 14, "The 24-bit
 * buffer"): rows of flat quads, depths in quarter steps of a 16-bit step
 * (g = 4 of the 24-bit buffer).
 * Rows of 5 pixels every 6, from x 2 to 67. */
static DWORD z_row0;                    /* the first z16_edge row of the scene */

static void z_states(LDEV *d, BOOL zw, DWORD func, BOOL modulate)
{
    l_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, modulate);
    if (modulate) {
        l_rs(d, D3DRENDERSTATE_SRCBLEND, D3DBLEND_ZERO);
        l_rs(d, D3DRENDERSTATE_DESTBLEND, D3DBLEND_SRCCOLOR);
    }
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, zw);
    l_rs(d, D3DRENDERSTATE_ZFUNC, func);
}

static void z_row(LDEV *d, DWORD r, float z, DWORD color)
{
    float y0 = (float)(2 + 6 * r) - 0.5f;
    l_quad_z(d, 1.5f, y0, 67.5f, y0 + 5.0f, 0.0f, 0.0f, 1.0f, 1.0f, color, z);
}

static void z_back(LDEV *d)             /* the background at 0.999, depth written */
{
    l_base(d);
    l_rs(d, D3DRENDERSTATE_ZENABLE, TRUE);
    z_states(d, TRUE, D3DCMP_ALWAYS, FALSE);
    l_quad_z(d, -0.5f, -0.5f, 69.5f, 44.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF101010, 0.999f);
}

static void z_end(LDEV *d)
{
    l_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    l_rs(d, D3DRENDERSTATE_ZBIAS, 0);
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    l_rs(d, D3DRENDERSTATE_ZENABLE, FALSE);
}

/* z16_edge: a first pass painted red at q1, a second at q2 with
 * ZWRITEENABLE off that modulates (ZERO x SRCCOLOR, half red where it
 * passes) or paints green */
static void lscene_z16edge(LDEV *d)
{
    DWORD r;
    z_back(d);
    for (r = 0; r < 7; r++) {
        const Z16ROW *e = &z16_edge[z_row0 + r];
        z_states(d, TRUE, D3DCMP_LESSEQUAL, FALSE);
        z_row(d, r, (float)((Z16_EDGE_BASE + e->q1) / Z16_Q), 0xFFFF0000);
        z_states(d, FALSE, e->func, e->modulate);
        z_row(d, r, (float)((Z16_EDGE_BASE + e->q2) / Z16_Q), e->modulate ? 0xFF800000 : 0xFF00FF00);
    }
    z_end(d);
}

static DWORD want_z16rows(DWORD x, DWORD y, const Z16ROW *rows, DWORD n)
{
    DWORD r = (y - 2) / 6;
    if (x < 2 || x >= 68 || y < 2 || (y - 2) % 6 >= 5 || r >= n) return 0x101010;
    if (!rows[r].shown) return rows[r].q1 == Z16_Q ? 0x101010 : 0xFF0000;
    return rows[r].modulate ? 0x800000 : 0x00FF00;
}

static DWORD want_z16edge(DWORD x, DWORD y)
{
    return want_z16rows(x, y, z16_edge + z_row0, 7);
}

/* z16_far: the buffer at 1.0 (IDirect3DDevice3: Clear2; IDirect3DDevice2,
 * whose viewport clears no depth: a quad with ZFUNC ALWAYS), then green
 * rows just in front of it */
static void lscene_z16far(LDEV *d)
{
    D3DRECT rc;
    DWORD r;
    l_base(d);
    l_rs(d, D3DRENDERSTATE_ZENABLE, TRUE);
    if (d->ver == 3) {
        rc.x1 = 0; rc.y1 = 0; rc.x2 = 70; rc.y2 = 45;
        IDirect3DViewport3_Clear2(d->vp3, 1, &rc, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
    } else {
        z_states(d, TRUE, D3DCMP_ALWAYS, FALSE);
        l_quad_z(d, -0.5f, -0.5f, 69.5f, 44.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF101010, (float)(Z16_FAR_BASE / Z16_Q));
    }
    for (r = 0; r < Z16_FAR_ROWS; r++) {
        z_states(d, FALSE, z16_far[r].func, FALSE);
        z_row(d, r, (float)(z16_far[r].q2 / Z16_Q), 0xFF00FF00);
    }
    z_end(d);
}

static DWORD want_z16far(DWORD x, DWORD y)
{
    return want_z16rows(x, y, z16_far, Z16_FAR_ROWS);
}

/* z16_bias: per row a depth, per column of 16 pixels a base (red), a
 * blocker m4 quarter steps nearer (blue) and a decal with ZBIAS n (green)
 * under LESSEQUAL */
static void lscene_z16bias(LDEV *d)
{
    DWORD r, c;
    z_back(d);
    for (r = 0; r < Z16_BIAS_Z; r++)
        for (c = 0; c < Z16_BIAS_COLS; c++) {
            float x0 = (float)(2 + 17 * c) - 0.5f, y0 = (float)(2 + 10 * r) - 0.5f;
            double q = z16_bias_q[r];
            z_states(d, TRUE, D3DCMP_ALWAYS, FALSE);
            l_quad_z(d, x0, y0, x0 + 15.0f, y0 + 8.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFF0000, (float)(q / Z16_Q));
            z_states(d, TRUE, D3DCMP_LESSEQUAL, FALSE);
            l_quad_z(d, x0, y0, x0 + 15.0f, y0 + 8.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF0000FF,
                     (float)((q - z16_bias[c].m4) / Z16_Q));
            z_states(d, FALSE, D3DCMP_LESSEQUAL, FALSE);
            l_rs(d, D3DRENDERSTATE_ZBIAS, z16_bias[c].n);
            l_quad_z(d, x0, y0, x0 + 15.0f, y0 + 8.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF00FF00, (float)(q / Z16_Q));
            l_rs(d, D3DRENDERSTATE_ZBIAS, 0);
        }
    z_end(d);
}

static DWORD want_z16bias(DWORD x, DWORD y)
{
    DWORD r = (y - 2) / 10, c = (x - 2) / 17;
    if (x < 2 || y < 2 || (x - 2) % 17 >= 15 || (y - 2) % 10 >= 8 || r >= Z16_BIAS_Z || c >= Z16_BIAS_COLS) return 0x101010;
    return z16_bias[c].shown ? 0x00FF00 : 0x0000FF;
}

/* The Z lock: each column's value written through a Lock into rows 1 and
 * 2, then green draws at v / 65535 under EQUAL (row 1, shown) and LESS
 * (row 2, hidden); draws at (v + f) / 65535 in row 3, read back through
 * a Lock, and a marker per column in row 4, drawn without depth: green
 * where the lock read z16_lock_read, red where not */
static void lscene_z16lock(LDEV *d)
{
    DWORD c, got[Z16_LOCK_COLS];
    z_back(d);
    for (c = 0; c < Z16_LOCK_COLS; c++) l_z16(2 + 11 * c, 2, z16_lock_v[c], 10, 11);
    for (c = 0; c < Z16_LOCK_COLS; c++) {
        float x0 = (float)(2 + 11 * c) - 0.5f, z = (float)((double)z16_lock_v[c] / 65535.0);
        z_states(d, FALSE, D3DCMP_EQUAL, FALSE);
        l_quad_z(d, x0, 1.5f, x0 + 10.0f, 6.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF00FF00, z);
        z_states(d, FALSE, D3DCMP_LESS, FALSE);
        l_quad_z(d, x0, 7.5f, x0 + 10.0f, 12.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF00FF00, z);
        z_states(d, TRUE, D3DCMP_ALWAYS, FALSE);
        l_quad_z(d, x0, 13.5f, x0 + 10.0f, 18.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF0000FF,
                 (float)(((double)z16_lock_v[c] + z16_lock_f[c]) / 65535.0));
    }
    for (c = 0; c < Z16_LOCK_COLS; c++) got[c] = l_z16(2 + 11 * c + 5, 16, 0, 0, 0);
    l_rs(d, D3DRENDERSTATE_ZENABLE, FALSE);
    for (c = 0; c < Z16_LOCK_COLS; c++) {
        float x0 = (float)(2 + 11 * c) - 0.5f;
        if (got[c] != z16_lock_read[c])
            say("L%d Z lock: a draw at %lu + %lu/10 read %08lx, want %lu", d->ver, (DWORD)z16_lock_v[c],
                (DWORD)(z16_lock_f[c] * 10.0 + 0.5), got[c], (DWORD)z16_lock_read[c]);
        l_quad_z(d, x0, 19.5f, x0 + 10.0f, 24.5f, 0.0f, 0.0f, 1.0f, 1.0f,
                 got[c] == z16_lock_read[c] ? 0xFF00FF00 : 0xFFFF0000, 0.5f);
    }
    z_end(d);
}

static DWORD want_z16lock(DWORD x, DWORD y)
{
    if (x < 2 || (x - 2) % 11 >= 10 || (x - 2) / 11 >= Z16_LOCK_COLS || y < 2 || y >= 25) return 0x101010;
    if (y < 7) return 0x00FF00;
    if (y < 13) return 0x101010;
    if (y < 14) return NOCHECK;
    if (y < 19) return 0x0000FF;
    if (y < 20) return NOCHECK;
    return 0x00FF00;
}

/* DDBLT_DEPTHFILL (DirectDraw's emulation writes the lock twin): each
 * value of z16_fill_v into two rows, a green draw at v / 65535 under EQUAL
 * (shown) and one under LESS (hidden) */
static void lscene_z16fill(LDEV *d)
{
    DWORD i;
    DDBLTFX fx;
    RECT rc;
    z_back(d);
    for (i = 0; i < Z16_FILLS; i++) {
        float z = (float)z16_fill_z(z16_fill_v[i]);
        ZeroMemory(&fx, sizeof fx);
        fx.dwSize = sizeof fx;
        fx.dwFillDepth = z16_fill_v[i];
        rc.left = 0; rc.right = 70; rc.top = (LONG)(2 + 12 * i); rc.bottom = rc.top + 11;
        if (FAILED(IDirectDrawSurface4_Blt(l_z, &rc, NULL, NULL, DDBLT_DEPTHFILL | DDBLT_WAIT, &fx)))
            say("L%d depth fill %04lx: refused", d->ver, (DWORD)z16_fill_v[i]);
        z_states(d, FALSE, D3DCMP_EQUAL, FALSE);
        z_row(d, 2 * i, z, 0xFF00FF00);
        z_states(d, FALSE, D3DCMP_LESS, FALSE);
        z_row(d, 2 * i + 1, z, 0xFF00FF00);
    }
    z_end(d);
}

static DWORD want_z16fill(DWORD x, DWORD y)
{
    DWORD r = (y - 2) / 6;
    if (x < 2 || x >= 68 || y < 2 || (y - 2) % 6 >= 5 || r >= 2 * Z16_FILLS) return 0x101010;
    return r & 1 ? 0x101010 : 0x00FF00;
}

/* One Z buffer, two contexts (hal32/design.md 14, "The 24-bit buffer":
 * the first bind chooses the buffer's format, and its scale belongs to
 * the buffer). z_mixed 0: the IDirect3DDevice3 binds it first, drawing
 * the background and a base at 0.3 (depth only), then an
 * IDirect3DDevice2 on the same target draws the rows; 1: the other way
 * round. Rows: green at 0.3 under EQUAL (shown), a step behind under
 * LESSEQUAL (hidden), a step in front under LESS (shown), red at 0.6
 * under LESS (hidden). A DX7 context cannot share the buffer here: the
 * DirectDraw object of DirectDrawCreate gives no IDirectDraw7
 * (E_NOINTERFACE). */
static DWORD z_mixed;

static void zm_quad(LDEV *d, BOOL two, DWORD r, float z, DWORD func, DWORD color)
{
    D3DTLVERTEX v[4];
    DWORD i;
    float y0 = (float)(2 + 6 * r) - 0.5f;
    for (i = 0; i < 4; i++) {
        v[i].sx = (i & 1) ? 67.5f : 1.5f;
        v[i].sy = (i & 2) ? y0 + 5.0f : y0;
        v[i].sz = z;
        v[i].rhw = 1.0f;
        v[i].color = color;
        v[i].specular = 0;
        v[i].tu = v[i].tv = 0.0f;
    }
    if (two) {
        IDirect3DDevice2_SetRenderState(d->d2, D3DRENDERSTATE_ZFUNC, func);
        IDirect3DDevice2_DrawPrimitive(d->d2, D3DPT_TRIANGLESTRIP, D3DVT_TLVERTEX, v, 4, 0);
    } else {
        IDirect3DDevice3_SetRenderState(d->d3, D3DRENDERSTATE_ZFUNC, func);
        IDirect3DDevice3_DrawPrimitive(d->d3, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, v, 4, 0);
    }
}

static void zm_draw(LDEV *d, BOOL two, BOOL base)
{
    const float zc = 0.3f, st = 1.0f / 65536.0f;
    DWORD r;
    if (two) {
        IDirect3DDevice2_SetRenderState(d->d2, D3DRENDERSTATE_ZENABLE, TRUE);
        IDirect3DDevice2_SetRenderState(d->d2, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
        IDirect3DDevice2_SetRenderState(d->d2, D3DRENDERSTATE_ZWRITEENABLE, base);
    } else {
        IDirect3DDevice3_SetRenderState(d->d3, D3DRENDERSTATE_ZENABLE, TRUE);
        IDirect3DDevice3_SetRenderState(d->d3, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
        IDirect3DDevice3_SetRenderState(d->d3, D3DRENDERSTATE_ZWRITEENABLE, base);
    }
    if (base) {
        D3DTLVERTEX v[4];
        DWORD i;
        for (i = 0; i < 4; i++) {
            v[i].sx = (i & 1) ? 69.5f : -0.5f;
            v[i].sy = (i & 2) ? 44.5f : -0.5f;
            v[i].sz = 0.999f;
            v[i].rhw = 1.0f;
            v[i].color = 0xFF101010;
            v[i].specular = 0;
            v[i].tu = v[i].tv = 0.0f;
        }
        if (two) {
            IDirect3DDevice2_SetRenderState(d->d2, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
            IDirect3DDevice2_DrawPrimitive(d->d2, D3DPT_TRIANGLESTRIP, D3DVT_TLVERTEX, v, 4, 0);
        } else {
            IDirect3DDevice3_SetRenderState(d->d3, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
            IDirect3DDevice3_DrawPrimitive(d->d3, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, v, 4, 0);
        }
        for (r = 0; r < 4; r++) zm_quad(d, two, r, zc, D3DCMP_ALWAYS, 0xFF101010);
        return;
    }
    zm_quad(d, two, 0, zc, D3DCMP_EQUAL, 0xFF00FF00);
    zm_quad(d, two, 1, zc + st, D3DCMP_LESSEQUAL, 0xFF00FF00);
    zm_quad(d, two, 2, zc - st, D3DCMP_LESS, 0xFF00FF00);
    zm_quad(d, two, 3, 0.6f, D3DCMP_LESS, 0xFFFF0000);
}

static void lscene_zmixed(LDEV *d)
{
    LPDIRECTDRAWSURFACE rt1 = NULL;
    LPDIRECT3DVIEWPORT2 vp2 = NULL;
    D3DVIEWPORT2 vp;
    LDEV e = *d;
    HRESULT hr;
    l_base(d);
    if (!z_mixed) zm_draw(d, FALSE, TRUE);
    IDirect3DDevice3_EndScene(d->d3);
    e.d2 = NULL;
    ZeroMemory(&vp, sizeof vp);
    vp.dwSize = sizeof vp;
    vp.dwWidth = 70;
    vp.dwHeight = 45;
    vp.dvClipX = -1.0f;
    vp.dvClipY = 1.0f;
    vp.dvClipWidth = 2.0f;
    vp.dvClipHeight = 2.0f;
    vp.dvMaxZ = 1.0f;
    if (FAILED(hr = IDirectDrawSurface4_QueryInterface(d->rt, &IID_IDirectDrawSurface, (LPVOID *)&rt1)) ||
        FAILED(hr = IDirect3D2_CreateDevice(l_d3d2, &IID_IDirect3DHALDevice, rt1, &e.d2)) ||
        FAILED(hr = IDirect3D2_CreateViewport(l_d3d2, &vp2, NULL))) {
        say("L%d two contexts: no IDirect3DDevice2 on the target (%08lx)", d->ver, hr);
    } else {
        IDirect3DDevice2_AddViewport(e.d2, vp2);
        IDirect3DViewport2_SetViewport2(vp2, &vp);
        IDirect3DDevice2_SetCurrentViewport(e.d2, vp2);
        if (SUCCEEDED(IDirect3DDevice2_BeginScene(e.d2))) {
            zm_draw(&e, TRUE, z_mixed != 0);
            IDirect3DDevice2_EndScene(e.d2);
        }
        IDirect3DDevice2_DeleteViewport(e.d2, vp2);
    }
    if (vp2) IDirect3DViewport2_Release(vp2);
    if (e.d2) IDirect3DDevice2_Release(e.d2);
    if (rt1) IDirectDrawSurface_Release(rt1);
    IDirect3DDevice3_BeginScene(d->d3);
    if (z_mixed) zm_draw(d, FALSE, FALSE);
    z_end(d);
}

static DWORD want_zmixed(DWORD x, DWORD y)
{
    DWORD r = (y - 2) / 6;
    if (x < 2 || x >= 68 || y < 2 || (y - 2) % 6 >= 5 || r >= 4) return 0x101010;
    return r == 0 || r == 2 ? 0x00FF00 : 0x101010;
}

/* A clear and ZBIAS on the 24-bit buffer (hal32/design.md 14, "The
 * 24-bit buffer"). Through IDirect3DDevice3 the Z buffer is cleared to
 * 0.3 (Clear2), between two 16-bit steps: row 1 draws at 0.3 under LESSEQUAL and
 * row 2 under EQUAL, both shown; row 3 one 16-bit step behind 0.3 stays
 * hidden. Through IDirect3DDevice2, whose Clear takes no depth, rows 1 to
 * 3 are not drawn. Rows 4 and 5: a surface (red)
 * whose depth runs over 25 quarter steps along x, around 0.1 and 0.4,
 * then the same quad with ZBIAS 1 (green) under LESSEQUAL: it covers it
 * everywhere. */
static void lscene_zclear(LDEV *d)
{
    D3DRECT r;
    D3DTLVERTEX v[4];
    const float zc = 0.3f;
    DWORD i, k;
    l_base(d);
    l_rs(d, D3DRENDERSTATE_ZENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    if (d->ver == 3) {
        r.x1 = 0; r.y1 = 0; r.x2 = 70; r.y2 = 45;
        IDirect3DViewport3_Clear2(d->vp3, 1, &r, D3DCLEAR_ZBUFFER, 0, 0.3f, 0);
        l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
        l_quad_z(d, 1.5f, 1.5f, 67.5f, 6.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF00FF00, zc);
        l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_EQUAL);
        l_quad_z(d, 1.5f, 9.5f, 67.5f, 14.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF00FF00, zc);
        l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
        l_quad_z(d, 1.5f, 17.5f, 67.5f, 22.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF00FF00, zc + 1.0f / 65536.0f);
    } else {
        l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
        l_quad_z(d, -0.5f, -0.5f, 69.5f, 44.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF101010, 0.999f);
    }
    for (i = 0; i < 2; i++) {
        float y0 = i ? 33.5f : 25.5f, z0 = i ? 0.4f : 0.1f;
        DWORD pass;
        for (pass = 0; pass < 2; pass++) {
            l_rs(d, D3DRENDERSTATE_ZFUNC, pass ? D3DCMP_LESSEQUAL : D3DCMP_ALWAYS);
            l_rs(d, D3DRENDERSTATE_ZBIAS, pass);
            for (k = 0; k < 4; k++) {
                v[k].sx = (k & 1) ? 67.5f : 1.5f;
                v[k].sy = (k & 2) ? y0 + 5.0f : y0;
                v[k].sz = z0 + ((k & 1) ? 25.0f : 0.0f) / 262144.0f;
                v[k].rhw = 1.0f;
                v[k].color = pass ? 0xFF00FF00 : 0xFFFF0000;
                v[k].specular = 0;
                v[k].tu = v[k].tv = 0.0f;
            }
            if (d->ver == 2) IDirect3DDevice2_DrawPrimitive(d->d2, D3DPT_TRIANGLESTRIP, D3DVT_TLVERTEX, v, 4, 0);
            else IDirect3DDevice3_DrawPrimitive(d->d3, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, v, 4, 0);
        }
    }
    l_rs(d, D3DRENDERSTATE_ZBIAS, 0);
    l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    l_rs(d, D3DRENDERSTATE_ZENABLE, FALSE);
}

static DWORD want_zclear(DWORD x, DWORD y)
{
    if (x < 2 || x >= 68) return 0x101010;
    if ((l_ver == 3 && ((y >= 2 && y < 7) || (y >= 10 && y < 15))) || (y >= 26 && y < 31) || (y >= 34 && y < 39))
        return 0x00FF00;
    return 0x101010;
}

/* scene_farplane's rows through IDirect3DDevice3 (Clear2 to 1.0) and
 * IDirect3DDevice2 (the viewport's Clear, to 1.0), on a 16-bit Z buffer */
static void lfp_quad(LDEV *d, DWORD r, float zl, float zr, float rhw, DWORD c)
{
    D3DTLVERTEX v[4];
    DWORD i;
    for (i = 0; i < 4; i++) {
        v[i].sx = (i & 1) ? 67.5f : 1.5f;
        v[i].sy = (float)(1.5 + 5.0 * r) + ((i & 2) ? 4.0f : 0.0f);
        v[i].sz = (i & 1) ? zr : zl;
        v[i].rhw = rhw;
        v[i].color = c;
        v[i].specular = 0;
        v[i].tu = v[i].tv = 0.0f;
    }
    if (d->ver == 2) IDirect3DDevice2_DrawPrimitive(d->d2, D3DPT_TRIANGLESTRIP, D3DVT_TLVERTEX, v, 4, fp_flags);
    else IDirect3DDevice3_DrawPrimitive(d->d3, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, v, 4, fp_flags);
}

static void lscene_farplane(LDEV *d)
{
    D3DRECT rc;
    DWORD r;
    l_base(d);
    l_rs(d, D3DRENDERSTATE_ZENABLE, TRUE);
    rc.x1 = 0; rc.y1 = 0; rc.x2 = 70; rc.y2 = 45;
    if (d->ver == 3) IDirect3DViewport3_Clear2(d->vp3, 1, &rc, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
    else IDirect3DViewport2_Clear(d->vp2, 1, &rc, D3DCLEAR_ZBUFFER);
    for (r = 0; r < FP_ROWS; r++) {
        if (r == FP_PRE_ROW) {
            l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
            l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
            lfp_quad(d, r, -0.1f, -0.1f, 1.0f, 0xFFFF0000);
        }
        l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, FALSE);
        l_rs(d, D3DRENDERSTATE_ZFUNC, fp_row[r].func);
        lfp_quad(d, r, fp_row[r].zl, fp_row[r].zr, fp_row[r].rhw, 0xFF00FF00);
    }
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    l_rs(d, D3DRENDERSTATE_ZENABLE, FALSE);
}

static void lscene_zbias(LDEV *d)
{
    l_base(d);
    l_rs(d, D3DRENDERSTATE_ZENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    zb_layout(zb_quadl, d);
    l_rs(d, D3DRENDERSTATE_ZBIAS, 0);
    l_rs(d, D3DRENDERSTATE_ZENABLE, FALSE);
}

/* table fog through IDirect3DDevice3 / IDirect3DDevice2: the TF cases of
 * pre-transformed vertices (D3DTLVERTEX), the DX5 render states
 * FOGTABLEMODE, FOGTABLESTART/END/DENSITY; unclipped (rhw 0) */
static void lscene_tablefog(LDEV *d)
{
    const TFCASE *c = g_tf;
    D3DTLVERTEX v[4];
    DWORD b, i;
    l_base(d);
    l_rs(d, D3DRENDERSTATE_FOGENABLE, TRUE);
    l_rs(d, D3DRENDERSTATE_FOGCOLOR, TF_FOG);
    l_rs(d, D3DRENDERSTATE_FOGTABLESTART, tf_bits(c->start));
    l_rs(d, D3DRENDERSTATE_FOGTABLEEND, tf_bits(c->end));
    if (c->proj) {
        D3DMATRIX m;
        tf_projection(&m, FALSE);
        if (d->ver == 3) IDirect3DDevice3_SetTransform(d->d3, D3DTRANSFORMSTATE_PROJECTION, &m);
        else IDirect3DDevice2_SetTransform(d->d2, D3DTRANSFORMSTATE_PROJECTION, &m);
    }
    for (b = 0; b < 3; b++) {
        float y0 = (float)tf_y0[b] - 0.5f, y1 = y0 + 12.0f;
        if (c->mode[b] == D3DFOG_NONE) continue;
        l_rs(d, D3DRENDERSTATE_FOGTABLEMODE, c->mode[b]);
        l_rs(d, D3DRENDERSTATE_FOGTABLEDENSITY, tf_bits(c->dens[b]));
        for (i = 0; i < 4; i++) {
            v[i].sx = (i & 1) ? 67.5f : 1.5f;
            v[i].sy = (i & 2) ? y1 : y0;
            v[i].sz = (i & 1) ? c->zr[b] : c->zl[b];
            v[i].rhw = (i & 1) ? c->rr[b] : c->rl[b];
            v[i].color = TF_C;
            v[i].specular = 0;
            v[i].tu = v[i].tv = 0.0f;
        }
        if (d->ver == 2) IDirect3DDevice2_DrawPrimitive(d->d2, D3DPT_TRIANGLESTRIP, D3DVT_TLVERTEX, v, 4, D3DDP_DONOTCLIP);
        else IDirect3DDevice3_DrawPrimitive(d->d3, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, v, 4, D3DDP_DONOTCLIP);
    }
    l_rs(d, D3DRENDERSTATE_FOGENABLE, FALSE);
}

/* the z cases on both interfaces; the w case (a perspective projection
 * with XYZRHW) on IDirect3DDevice3 only: W fog came with DX6
 * (D3DPRASTERCAPS_WFOG), what a DX5 application gets there is not
 * documented */
static void l_tablefog_scenes(void)
{
    static char names[TF_NCASES][120];
    DWORD i;
    for (i = 0; i < TF_NCASES; i++) {
        if (!TF_IS_RHW(tf_cases[i].kind) || (tf_cases[i].proj && l_ver == 2)) continue;
        wsprintfA(names[i], "table fog, %s", tf_cases[i].name);
        g_tf = &tf_cases[i];
        l_expect(lscene_tablefog, names[i], want_tablefog, 2);
    }
    g_tf = &tf_cases[0];
}

static void l_scenes(void)
{
    static const struct { DWORD v; const char *name; BOOL adv; } blends[] = {
        { D3DTBLEND_DECAL, "DECAL", TRUE }, { D3DTBLEND_MODULATE, "MODULATE", TRUE },
        { D3DTBLEND_DECALALPHA, "DECALALPHA", TRUE }, { D3DTBLEND_MODULATEALPHA, "MODULATEALPHA", TRUE },
        { D3DTBLEND_COPY, "COPY", TRUE }, { D3DTBLEND_ADD, "ADD", TRUE },
        { D3DTBLEND_DECALMASK, "DECALMASK", FALSE }, { D3DTBLEND_MODULATEMASK, "MODULATEMASK", FALSE }
    };
    static const DWORD fmts[3] = { TF_A8R8G8B8, TF_R5G6B5, TF_A4R4G4B4 };
    static char names[8 * 3][64];
    DWORD i, j, f, h[8], same = 0;
    for (i = 0; i < 8; i++)
        for (f = 0; f < 3; f++) {
            char *n = names[i * 3 + f];
            l_blend = blends[i].v;
            l_fmt = fmts[f];
            wsprintfA(n, "TEXTUREMAPBLEND %s, %s texture", blends[i].name, tfmt[l_fmt].name);
            soft_check = !blends[i].adv;
            l_hash = 0;
            l_compare(lscene_blend, n, l_fmt == TF_A8R8G8B8 ? 4 : 12);
            if (!f) h[i] = l_hash;
        }
    soft_check = FALSE;
    /* the values took effect: DECAL and COPY draw alike, every other pair
     * of the advertised ones differently (else both devices ignored the
     * state and agreed on nothing) */
    for (i = 0; i < 6; i++)
        for (j = i + 1; j < 6; j++)
            if ((h[i] == h[j]) != (blends[i].v == D3DTBLEND_DECAL && blends[j].v == D3DTBLEND_COPY)) same++;
    check(!same, "L%d TEXTUREMAPBLEND: DECAL and COPY alike, the other values each their own picture on the HAL "
          "(%lu pairs not)", l_ver, same);
    l_compare(lscene_modulate_switch, "MODULATE across textures with and without alpha", 12);
    l_expect(lscene_bilinear, "TEXTUREMAG/TEXTUREMIN LINEAR", want_bilinear, 1);
    te_rhw = 1.0f;
    l_expect(lscene_texedge, "TEXTUREMAG/TEXTUREMIN NEAREST 1:1, texel corners on pixel centres, rhw 1", want_texedge, 8);
    te_rhw = 0.0001f;
    l_expect(lscene_texedge, "TEXTUREMAG/TEXTUREMIN NEAREST 1:1, texel corners on pixel centres, rhw 0.0001",
             want_texedge, 8);
    te_rhw = 1.0f;
    l_min = D3DFILTER_MIPNEAREST;
    l_expect(lscene_mip, "TEXTUREMIN MIPNEAREST, levels by size", want_mip, 0);
    l_min = D3DFILTER_MIPLINEAR;
    l_expect(lscene_mip, "TEXTUREMIN MIPLINEAR, levels by size", want_mip, 0);
    l_min = D3DFILTER_LINEARMIPNEAREST;
    l_expect(lscene_miplinear, "TEXTUREMIN LINEARMIPNEAREST, between levels", want_miplinear, 2);
    l_min = D3DFILTER_LINEARMIPLINEAR;
    l_expect(lscene_miplinear, "TEXTUREMIN LINEARMIPLINEAR, between levels", want_miplinear, 2);
    l_expect(lscene_lodbias, "MIPMAPLODBIAS", want_lodbias, 0);
    l_compare(lscene_address, "TEXTUREADDRESS, BORDERCOLOR", 0);
    l_compare(lscene_address_uv, "TEXTUREADDRESSU/V apart", 0);
    l_compare(lscene_flat, "SHADEMODE FLAT with a MODULATE texture: colours flat, coordinates interpolated", 4);
    l_compare(lscene_flat_w, "SHADEMODE FLAT, a different rhw at each vertex", 4);
    l_zbuf = TRUE;
    l_expect(lscene_zbias, "ZBIAS on a 16-bit Z buffer: coplanar at 0.5 and 0.9, ZBIAS 1's offset", want_zbias, 0);
    l_expect(lscene_zslope, "ZBIAS on a 16-bit Z buffer: a shadow with ZBIAS 16 on a steep ground under a nearer object, "
             "which stays whole (no slope term before DX7)", want_zslope, 0);
    l_compare(lscene_lights, "Z buffer locked and read, sky with ZFUNC ALWAYS, additive alpha-tested flare, Z written back "
              "(Motorhead's lights)", 12);
    tp_func = D3DCMP_LESSEQUAL;
    l_expect(lscene_twopass, "16-bit Z: a second pass with y a few ulps off, ZFUNC LESSEQUAL, covers the first "
             "(Half-Life's lightmaps)", want_twopass, 0);
    tp_func = D3DCMP_EQUAL;
    l_expect(lscene_twopass, "16-bit Z: a second pass with y a few ulps off, ZFUNC EQUAL, covers the first "
             "(Half-Life's lightmaps on alpha-tested surfaces)", want_twopass, 0);
    z_row0 = 0;
    l_expect(lscene_z16edge, "16-bit Z: modulating second passes either side of an edge of a quarter step (LESSEQUAL, "
             "GREATEREQUAL: shown), 1.2 quarter steps behind and LESS over itself (hidden); painting ones across the "
             "edge (hidden), at the same depth (shown) and 0.73 of a step behind (hidden)", want_z16edge, 2);
    z_row0 = 7;
    l_expect(lscene_z16edge, "16-bit Z: a modulating pass a step behind (hidden), EQUAL at the same depth (shown) and "
             "across an edge (hidden), modulating EQUAL within a quarter step, LESSEQUAL 0.9 behind and GREATEREQUAL "
             "0.9 in front (shown), LESS a quarter step in front (shown)", want_z16edge, 2);
    l_expect(lscene_z16far, "16-bit Z: the far plane, cleared to 1.0: draws 0.3 of a quarter step in front (EQUAL, "
             "LESSEQUAL shown, LESS hidden), 0.7 and 1.3 in front (LESS shown, EQUAL hidden)", want_z16far, 0);
    l_expect(lscene_z16bias, "16-bit Z: ZBIAS 1 and 2 at 0.5 and 0.75 over a blocker a quarter step less or more "
             "than n steps in front (shown, hidden)", want_z16bias, 0);
    l_expect(lscene_z16lock, "16-bit Z: values written through a Lock, then draws at them (EQUAL shown, LESS hidden); "
             "draws read back through a Lock", want_z16lock, 0);
    l_expect(lscene_z16fill, "16-bit Z: DDBLT_DEPTHFILL 0xFFFF, 0x4CCD and 0, then draws at them (EQUAL shown, LESS "
             "hidden; for 0xFFFF 0.3 of a quarter step in front)", want_z16fill, 0);
    if (l_ver == 3 && l_d3d2) {
        z_mixed = 0;
        l_expect(lscene_zmixed, "16-bit Z: one buffer, written at 0.3 by an IDirect3DDevice3 that binds it first, "
                 "drawn by an IDirect3DDevice2 (EQUAL and in front shown, a step behind hidden)", want_zmixed, 0);
        z_mixed = 1;
        l_expect(lscene_zmixed, "16-bit Z: one buffer, written at 0.3 by an IDirect3DDevice2 that binds it first, "
                 "drawn by an IDirect3DDevice3 (EQUAL and in front shown, a step behind hidden)", want_zmixed, 0);
    }
    l_expect(lscene_zclear, "16-bit Z: draws at a cleared depth between two 16-bit steps (LESSEQUAL, EQUAL: shown; "
             "a step behind: hidden), ZBIAS 1 over a surface at 0.1 and 0.4 (shown)", want_zclear, 0);
    fp_flags = D3DDP_DONOTCLIP;
    l_expect(lscene_farplane, "16-bit Z: XYZRHW depths at 1.0 and outside [0, 1], D3DDP_DONOTCLIP (drawn, clamped "
             "to [0, 1])", want_farplane, 0);
    fp_report();
    fp_flags = 0;                       /* the runtime clips them first */
    fp_note = TRUE;
    l_expect(lscene_farplane, "16-bit Z: XYZRHW depths at 1.0 and outside [0, 1], clipping on", want_farplane, 0);
    fp_note = FALSE;
    fp_report();
    l_zbuf = FALSE;
    l_tablefog_scenes();
    l_ckey_scenes();
}

/*
 * L1: IDirect3DDevice (DX3) execute buffers (hal32/design.md section 24).
 * The runtime hands an execute buffer's instructions to DrawPrimitives2 as
 * they are: what it does itself (PROCESSVERTICES here) the HAL hands back
 * with D3DERR_COMMAND_UNPARSED and the instruction's offset from the
 * command surface's start, and the runtime calls again after it; EXIT
 * (11), the last one, ends the HAL's walk. The Shadows of the Empire
 * demo's every batch ends so (docs/software.md). Each buffer: D3DTLVERTEX
 * vertices, STATERENDER, PROCESSVERTICES COPY, an empty TRIANGLE that
 * aligns the next one's data to 8 bytes (the DX3 SDK's OP_NOP), TRIANGLE,
 * EXIT; Execute must return D3D_OK and draw the quad, against the
 * computed picture. The second buffer has a TRIANGLE after its EXIT inside
 * its instruction length: nothing of that one is drawn. Then the Z buffer
 * a DX3 game makes and clears: the deepest depth the device description
 * offers, attached to the target, filled through a write-only Lock before
 * each Execute (the demo's every frame, hal32/design.md section 14): filled
 * near, a LESSEQUAL quad is hidden; filled far, it is drawn.
 */
#define X_W 32
#define X_H 32

static BYTE *x_op(BYTE *p, BYTE op, BYTE size, WORD count)
{
    LPD3DINSTRUCTION i = (LPD3DINSTRUCTION)p;
    i->bOpcode = op;
    i->bSize = size;
    i->wCount = count;
    return p + sizeof *i;
}

static BYTE *x_quad(BYTE *p, WORD first)
{
    LPD3DTRIANGLE t = (LPD3DTRIANGLE)p;
    t[0].v1 = first; t[0].v2 = (WORD)(first + 1); t[0].v3 = (WORD)(first + 2);
    t[0].wFlags = D3DTRIFLAG_EDGEENABLETRIANGLE;
    t[1].v1 = (WORD)(first + 1); t[1].v2 = (WORD)(first + 3); t[1].v3 = (WORD)(first + 2);
    t[1].wFlags = D3DTRIFLAG_EDGEENABLETRIANGLE;
    return p + 2 * sizeof *t;
}

/* one execute buffer: quad A (vertices 0-3, red, z 0.5) drawn, quad B
 * (4-7, green) after the EXIT when junk is set; zon: the Z test
 * LESSEQUAL with Z writes, else no Z; Execute's result in *hr */
static BOOL x_execute(LPDIRECT3DDEVICE dev, LPDIRECT3DVIEWPORT vp, BOOL junk, BOOL zon, HRESULT *hr)
{
    static const float qx[2][2] = { { 3.5f, 13.5f }, { 17.5f, 27.5f } };
    D3DEXECUTEBUFFERDESC bd;
    D3DEXECUTEDATA ed;
    LPDIRECT3DEXECUTEBUFFER eb = NULL;
    LPD3DTLVERTEX v;
    LPD3DSTATE s;
    LPD3DPROCESSVERTICES pv;
    BYTE *base, *ins, *p;
    DWORD i;
    ZeroMemory(&bd, sizeof bd);
    bd.dwSize = sizeof bd;
    bd.dwFlags = D3DDEB_BUFSIZE;
    bd.dwBufferSize = 1024;
    if (FAILED(*hr = IDirect3DDevice_CreateExecuteBuffer(dev, &bd, &eb, NULL))) return FALSE;
    ZeroMemory(&bd, sizeof bd);
    bd.dwSize = sizeof bd;
    if (FAILED(*hr = IDirect3DExecuteBuffer_Lock(eb, &bd))) {
        IDirect3DExecuteBuffer_Release(eb);
        return FALSE;
    }
    base = (BYTE *)bd.lpData;
    ZeroMemory(base, 1024);
    v = (LPD3DTLVERTEX)base;
    for (i = 0; i < 8; i++) {
        v[i].sx = qx[i >> 2][i & 1];
        v[i].sy = (i & 2) ? 27.5f : 3.5f;
        v[i].sz = 0.5f;
        v[i].rhw = 1.0f;
        v[i].color = i < 4 ? 0xFFFF0000 : 0xFF00FF00;
        v[i].specular = 0;
    }
    ins = p = base + 8 * sizeof *v;
    p = x_op(p, D3DOP_STATERENDER, sizeof(D3DSTATE), 5);
    s = (LPD3DSTATE)p;
    s[0].drstRenderStateType = D3DRENDERSTATE_ZENABLE; s[0].dwArg[0] = zon;
    s[1].drstRenderStateType = D3DRENDERSTATE_ZFUNC; s[1].dwArg[0] = D3DCMP_LESSEQUAL;
    s[2].drstRenderStateType = D3DRENDERSTATE_ZWRITEENABLE; s[2].dwArg[0] = zon;
    s[3].drstRenderStateType = D3DRENDERSTATE_CULLMODE; s[3].dwArg[0] = D3DCULL_NONE;
    s[4].drstRenderStateType = D3DRENDERSTATE_TEXTUREHANDLE; s[4].dwArg[0] = 0;
    p += 5 * sizeof *s;
    p = x_op(p, D3DOP_PROCESSVERTICES, sizeof(D3DPROCESSVERTICES), 1);
    pv = (LPD3DPROCESSVERTICES)p;
    pv->dwFlags = D3DPROCESSVERTICES_COPY;
    pv->wStart = 0;
    pv->wDest = 0;
    pv->dwCount = 8;
    p += sizeof *pv;
    if (!((p - base) & 7)) p = x_op(p, D3DOP_TRIANGLE, sizeof(D3DTRIANGLE), 0);
    p = x_op(p, D3DOP_TRIANGLE, sizeof(D3DTRIANGLE), 2);
    p = x_quad(p, 0);
    p = x_op(p, D3DOP_EXIT, 0, 0);
    if (junk) {
        if (!((p - base) & 7)) p = x_op(p, D3DOP_TRIANGLE, sizeof(D3DTRIANGLE), 0);
        p = x_op(p, D3DOP_TRIANGLE, sizeof(D3DTRIANGLE), 2);
        p = x_quad(p, 4);
        p = x_op(p, D3DOP_EXIT, 0, 0);
    }
    IDirect3DExecuteBuffer_Unlock(eb);
    ZeroMemory(&ed, sizeof ed);
    ed.dwSize = sizeof ed;
    ed.dwVertexOffset = 0;
    ed.dwVertexCount = 8;
    ed.dwInstructionOffset = (DWORD)(ins - base);
    ed.dwInstructionLength = (DWORD)(p - ins);
    if (FAILED(*hr = IDirect3DExecuteBuffer_SetExecuteData(eb, &ed))) {
        IDirect3DExecuteBuffer_Release(eb);
        return FALSE;
    }
    if (SUCCEEDED(*hr = IDirect3DDevice_BeginScene(dev))) {
        *hr = IDirect3DDevice_Execute(dev, eb, vp, D3DEXECUTE_UNCLIPPED);
        IDirect3DDevice_EndScene(dev);
    }
    IDirect3DExecuteBuffer_Release(eb);
    return TRUE;
}

/* the target filled with 0x101010 for the next Execute */
static void x_fill(LPDIRECTDRAWSURFACE4 s)
{
    DDBLTFX fx;
    ZeroMemory(&fx, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = 0x101010;
    IDirectDrawSurface4_Blt(s, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
}

/* the target against quad A (drawn) or the fill alone */
static void x_check(LPDIRECTDRAWSURFACE4 s, BOOL drawn, const char *what)
{
    DDSURFACEDESC2 sd;
    DWORD x, y, bad = 0, gx = 0, gy = 0, got = 0;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (SUCCEEDED(IDirectDrawSurface4_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        for (y = 0; y < X_H; y++)
            for (x = 0; x < X_W; x++) {
                DWORD want = (drawn && x >= 4 && x <= 13 && y >= 4 && y <= 27) ? 0xFF0000 : 0x101010, c = l_pixel(&sd, x, y);
                if (c != want && !bad++) { gx = x; gy = y; got = c; }
            }
        IDirectDrawSurface4_Unlock(s, NULL);
    } else
        bad = X_W * X_H;
    check(!bad, "L1: %s (%lu pixels wrong, the first at %lu,%lu: %06lx)", what, bad, gx, gy, got);
}

/* a w x h 32-bit target, its IDirectDrawSurface, with z attached when
 * given, and an IDirect3DDevice (DX3) on it with a viewport over it */
static BOOL x_device(LPDIRECT3D d3d1, LPDIRECTDRAWSURFACE z, DWORD w, DWORD h, LPDIRECTDRAWSURFACE4 *a,
                     LPDIRECTDRAWSURFACE *a1, LPDIRECT3DDEVICE *dev, LPDIRECT3DVIEWPORT *vp, HRESULT *hr)
{
    DDPIXELFORMAT p32;
    D3DVIEWPORT v;
    ZeroMemory(&p32, sizeof p32);
    p32.dwSize = sizeof p32;
    p32.dwFlags = DDPF_RGB;
    p32.dwRGBBitCount = 32;
    p32.dwRBitMask = 0xFF0000;
    p32.dwGBitMask = 0x00FF00;
    p32.dwBBitMask = 0x0000FF;
    *hr = E_FAIL;
    if (!(*a = l_surface(w, h, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, &p32)) ||
        FAILED(*hr = IDirectDrawSurface4_QueryInterface(*a, &IID_IDirectDrawSurface, (LPVOID *)a1)) ||
        (z && FAILED(*hr = IDirectDrawSurface_AddAttachedSurface(*a1, z))) ||
        FAILED(*hr = IDirectDrawSurface_QueryInterface(*a1, &IID_IDirect3DHALDevice, (LPVOID *)dev)) ||
        FAILED(*hr = IDirect3D_CreateViewport(d3d1, vp, NULL)))
        return FALSE;
    ZeroMemory(&v, sizeof v);
    v.dwSize = sizeof v;
    v.dwWidth = w;
    v.dwHeight = h;
    v.dvScaleX = (float)w / 2.0f;
    v.dvScaleY = (float)h / 2.0f;
    v.dvMaxX = 1.0f;
    v.dvMaxY = 1.0f;
    v.dvMaxZ = 1.0f;
    IDirect3DDevice_AddViewport(*dev, *vp);
    IDirect3DViewport_SetViewport(*vp, &v);
    return TRUE;
}

static void x_release(LPDIRECTDRAWSURFACE z, LPDIRECTDRAWSURFACE4 a, LPDIRECTDRAWSURFACE a1, LPDIRECT3DDEVICE dev,
                      LPDIRECT3DVIEWPORT vp)
{
    if (vp) { if (dev) IDirect3DDevice_DeleteViewport(dev, vp); IDirect3DViewport_Release(vp); }
    if (dev) IDirect3DDevice_Release(dev);
    if (z && a1) IDirectDrawSurface_DeleteAttachedSurface(a1, 0, z);
    if (a1) IDirectDrawSurface_Release(a1);
    if (a) IDirectDrawSurface4_Release(a);
}

/* lscene_texedge's quads through one execute buffer on a 70x45 DX3
 * device, textured through a DX3 handle (IDirect3DTexture::GetHandle),
 * against want_texedge; rhw as te_rhw */
#define XT_W 70
#define XT_H 45
#define XT_N (TE_NX * TE_NY)
static void x_texedge(LPDIRECT3D d3d1)
{
    LPDIRECTDRAWSURFACE4 a = NULL, t = NULL;
    LPDIRECTDRAWSURFACE a1 = NULL;
    LPDIRECT3DDEVICE dev = NULL;
    LPDIRECT3DVIEWPORT vp = NULL;
    LPDIRECT3DTEXTURE t1 = NULL;
    LPDIRECT3DEXECUTEBUFFER eb = NULL;
    D3DTEXTUREHANDLE th = 0;
    D3DEXECUTEBUFFERDESC bd;
    D3DEXECUTEDATA ed;
    DDSURFACEDESC2 sd;
    DDPIXELFORMAT pf;
    LPD3DSTATE s;
    LPD3DPROCESSVERTICES pv;
    BYTE *base, *ins, *p;
    DWORD i, j, x, y, bad = 0, gx = 0, gy = 0, got = 0;
    HRESULT hr = E_FAIL;
    const char *what = te_rhw == 1.0f ? "rhw 1" : "rhw 0.0001";
    ZeroMemory(&pf, sizeof pf);
    pf.dwSize = sizeof pf;
    pf.dwFlags = DDPF_RGB | DDPF_ALPHAPIXELS;
    pf.dwRGBBitCount = 32;
    pf.dwRBitMask = tfmt[TF_A8R8G8B8].r;
    pf.dwGBitMask = tfmt[TF_A8R8G8B8].g;
    pf.dwBBitMask = tfmt[TF_A8R8G8B8].b;
    pf.dwRGBAlphaBitMask = tfmt[TF_A8R8G8B8].a;
    if (!x_device(d3d1, NULL, XT_W, XT_H, &a, &a1, &dev, &vp, &hr) ||
        !(t = l_surface(64, 64, DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY, &pf))) {
        check(FALSE, "L1: a 70x45 DX3 device and a 64x64 A8R8G8B8 texture (%08lx)", hr);
        goto out;
    }
    l_fill_level(t, TF_A8R8G8B8, 0, tx_edge);
    if (FAILED(hr = IDirectDrawSurface4_QueryInterface(t, &IID_IDirect3DTexture, (LPVOID *)&t1)) ||
        FAILED(hr = IDirect3DTexture_GetHandle(t1, dev, &th)) || !th) {
        check(FALSE, "L1: IDirect3DTexture::GetHandle (%08lx, handle %lu)", hr, th);
        goto out;
    }
    ZeroMemory(&bd, sizeof bd);
    bd.dwSize = sizeof bd;
    bd.dwFlags = D3DDEB_BUFSIZE;
    bd.dwBufferSize = 8192;
    if (FAILED(hr = IDirect3DDevice_CreateExecuteBuffer(dev, &bd, &eb, NULL))) goto fail;
    ZeroMemory(&bd, sizeof bd);
    bd.dwSize = sizeof bd;
    if (FAILED(hr = IDirect3DExecuteBuffer_Lock(eb, &bd))) goto fail;
    base = (BYTE *)bd.lpData;
    ZeroMemory(base, 8192);
    for (j = 0; j < TE_NY; j++)
        for (i = 0; i < TE_NX; i++) te_quad((LPD3DTLVERTEX)base + 4 * (j * TE_NX + i), i, j);
    ins = p = base + 4 * XT_N * sizeof(D3DTLVERTEX);
    p = x_op(p, D3DOP_STATERENDER, sizeof(D3DSTATE), 7);
    s = (LPD3DSTATE)p;
    s[0].drstRenderStateType = D3DRENDERSTATE_ZENABLE; s[0].dwArg[0] = FALSE;
    s[1].drstRenderStateType = D3DRENDERSTATE_CULLMODE; s[1].dwArg[0] = D3DCULL_NONE;
    s[2].drstRenderStateType = D3DRENDERSTATE_DITHERENABLE; s[2].dwArg[0] = FALSE;
    s[3].drstRenderStateType = D3DRENDERSTATE_TEXTUREHANDLE; s[3].dwArg[0] = th;
    s[4].drstRenderStateType = D3DRENDERSTATE_TEXTUREMAPBLEND; s[4].dwArg[0] = D3DTBLEND_DECAL;
    s[5].drstRenderStateType = D3DRENDERSTATE_TEXTUREMAG; s[5].dwArg[0] = D3DFILTER_NEAREST;
    s[6].drstRenderStateType = D3DRENDERSTATE_TEXTUREMIN; s[6].dwArg[0] = D3DFILTER_NEAREST;
    p += 7 * sizeof *s;
    p = x_op(p, D3DOP_PROCESSVERTICES, sizeof(D3DPROCESSVERTICES), 1);
    pv = (LPD3DPROCESSVERTICES)p;
    pv->dwFlags = D3DPROCESSVERTICES_COPY;
    pv->wStart = 0;
    pv->wDest = 0;
    pv->dwCount = 4 * XT_N;
    p += sizeof *pv;
    if (!((p - base) & 7)) p = x_op(p, D3DOP_TRIANGLE, sizeof(D3DTRIANGLE), 0);
    p = x_op(p, D3DOP_TRIANGLE, sizeof(D3DTRIANGLE), 2 * XT_N);
    for (i = 0; i < XT_N; i++) p = x_quad(p, (WORD)(4 * i));
    p = x_op(p, D3DOP_EXIT, 0, 0);
    IDirect3DExecuteBuffer_Unlock(eb);
    ZeroMemory(&ed, sizeof ed);
    ed.dwSize = sizeof ed;
    ed.dwVertexCount = 4 * XT_N;
    ed.dwInstructionOffset = (DWORD)(ins - base);
    ed.dwInstructionLength = (DWORD)(p - ins);
    if (FAILED(hr = IDirect3DExecuteBuffer_SetExecuteData(eb, &ed))) goto fail;
    x_fill(a);
    if (FAILED(hr = IDirect3DDevice_BeginScene(dev))) goto fail;
    hr = IDirect3DDevice_Execute(dev, eb, vp, D3DEXECUTE_UNCLIPPED);
    IDirect3DDevice_EndScene(dev);
    if (hr != D3D_OK) goto fail;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (SUCCEEDED(IDirectDrawSurface4_Lock(a, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        for (y = 0; y < XT_H; y++)
            for (x = 0; x < XT_W; x++) {
                DWORD c = l_pixel(&sd, x, y);
                if (c != want_texedge(x, y) && !bad++) { gx = x; gy = y; got = c; }
            }
        IDirectDrawSurface4_Unlock(a, NULL);
    } else
        bad = XT_W * XT_H;
    if (bad)
        check(FALSE, "L1: TEXTUREMAG/TEXTUREMIN NEAREST 1:1, texel corners on pixel centres, %s (%lu pixels wrong, the "
              "first at %lu,%lu: %06lx, expected %06lx)", what, bad, gx, gy, got, want_texedge(gx, gy));
    else
        check(TRUE, "L1: TEXTUREMAG/TEXTUREMIN NEAREST 1:1, texel corners on pixel centres, %s (0 pixels wrong)", what);
    goto out;
fail:
    check(FALSE, "L1: the textured execute buffer, %s (%08lx)", what, hr);
out:
    if (eb) IDirect3DExecuteBuffer_Release(eb);
    if (t1) IDirect3DTexture_Release(t1);
    if (t) IDirectDrawSurface4_Release(t);
    x_release(NULL, a, a1, dev, vp);
}

/* table fog through one execute buffer on a 70x45 DX3 device: the
 * TFK_DX3 case g_tf's bands (TF's layout), each after its own
 * STATERENDER of FOGTABLEMODE and FOGTABLEDENSITY, against
 * want_tablefog within 2 */
static void x_tablefog(LPDIRECT3D d3d1)
{
    const TFCASE *c = g_tf;
    LPDIRECTDRAWSURFACE4 a = NULL;
    LPDIRECTDRAWSURFACE a1 = NULL;
    LPDIRECT3DDEVICE dev = NULL;
    LPDIRECT3DVIEWPORT vp = NULL;
    LPDIRECT3DEXECUTEBUFFER eb = NULL;
    D3DEXECUTEBUFFERDESC bd;
    D3DEXECUTEDATA ed;
    DDSURFACEDESC2 sd;
    LPD3DTLVERTEX v;
    LPD3DSTATE s;
    LPD3DPROCESSVERTICES pv;
    BYTE *base, *ins, *p;
    DWORD b, i, x, y, bad = 0, gx = 0, gy = 0, got = 0;
    HRESULT hr = E_FAIL;
    if (!x_device(d3d1, NULL, XT_W, XT_H, &a, &a1, &dev, &vp, &hr)) {
        check(FALSE, "L1: table fog, %s: a 70x45 DX3 device (%08lx)", c->name, hr);
        goto out;
    }
    ZeroMemory(&bd, sizeof bd);
    bd.dwSize = sizeof bd;
    bd.dwFlags = D3DDEB_BUFSIZE;
    bd.dwBufferSize = 2048;
    if (FAILED(hr = IDirect3DDevice_CreateExecuteBuffer(dev, &bd, &eb, NULL))) goto fail;
    ZeroMemory(&bd, sizeof bd);
    bd.dwSize = sizeof bd;
    if (FAILED(hr = IDirect3DExecuteBuffer_Lock(eb, &bd))) goto fail;
    base = (BYTE *)bd.lpData;
    ZeroMemory(base, 2048);
    v = (LPD3DTLVERTEX)base;
    for (b = 0; b < 3; b++)
        for (i = 0; i < 4; i++) {
            LPD3DTLVERTEX q = v + 4 * b + i;
            q->sx = (i & 1) ? 67.5f : 1.5f;
            q->sy = (float)tf_y0[b] - 0.5f + ((i & 2) ? 12.0f : 0.0f);
            q->sz = (i & 1) ? c->zr[b] : c->zl[b];
            q->rhw = (i & 1) ? c->rr[b] : c->rl[b];
            q->color = TF_C;
            q->specular = 0;
        }
    ins = p = base + 12 * sizeof *v;
    p = x_op(p, D3DOP_STATERENDER, sizeof(D3DSTATE), 8);
    s = (LPD3DSTATE)p;
    s[0].drstRenderStateType = D3DRENDERSTATE_ZENABLE; s[0].dwArg[0] = FALSE;
    s[1].drstRenderStateType = D3DRENDERSTATE_CULLMODE; s[1].dwArg[0] = D3DCULL_NONE;
    s[2].drstRenderStateType = D3DRENDERSTATE_DITHERENABLE; s[2].dwArg[0] = FALSE;
    s[3].drstRenderStateType = D3DRENDERSTATE_TEXTUREHANDLE; s[3].dwArg[0] = 0;
    s[4].drstRenderStateType = D3DRENDERSTATE_FOGENABLE; s[4].dwArg[0] = TRUE;
    s[5].drstRenderStateType = D3DRENDERSTATE_FOGCOLOR; s[5].dwArg[0] = TF_FOG;
    s[6].drstRenderStateType = D3DRENDERSTATE_FOGTABLESTART; s[6].dwArg[0] = tf_bits(c->start);
    s[7].drstRenderStateType = D3DRENDERSTATE_FOGTABLEEND; s[7].dwArg[0] = tf_bits(c->end);
    p += 8 * sizeof *s;
    p = x_op(p, D3DOP_PROCESSVERTICES, sizeof(D3DPROCESSVERTICES), 1);
    pv = (LPD3DPROCESSVERTICES)p;
    pv->dwFlags = D3DPROCESSVERTICES_COPY;
    pv->wStart = 0;
    pv->wDest = 0;
    pv->dwCount = 12;
    p += sizeof *pv;
    for (b = 0; b < 3; b++) {
        if (c->mode[b] == D3DFOG_NONE) continue;
        p = x_op(p, D3DOP_STATERENDER, sizeof(D3DSTATE), 2);
        s = (LPD3DSTATE)p;
        s[0].drstRenderStateType = D3DRENDERSTATE_FOGTABLEMODE; s[0].dwArg[0] = c->mode[b];
        s[1].drstRenderStateType = D3DRENDERSTATE_FOGTABLEDENSITY; s[1].dwArg[0] = tf_bits(c->dens[b]);
        p += 2 * sizeof *s;
        if (!((p - base) & 7)) p = x_op(p, D3DOP_TRIANGLE, sizeof(D3DTRIANGLE), 0);
        p = x_op(p, D3DOP_TRIANGLE, sizeof(D3DTRIANGLE), 2);
        p = x_quad(p, (WORD)(4 * b));
    }
    p = x_op(p, D3DOP_EXIT, 0, 0);
    IDirect3DExecuteBuffer_Unlock(eb);
    ZeroMemory(&ed, sizeof ed);
    ed.dwSize = sizeof ed;
    ed.dwVertexCount = 12;
    ed.dwInstructionOffset = (DWORD)(ins - base);
    ed.dwInstructionLength = (DWORD)(p - ins);
    if (FAILED(hr = IDirect3DExecuteBuffer_SetExecuteData(eb, &ed))) goto fail;
    x_fill(a);
    if (FAILED(hr = IDirect3DDevice_BeginScene(dev))) goto fail;
    hr = IDirect3DDevice_Execute(dev, eb, vp, D3DEXECUTE_UNCLIPPED);
    IDirect3DDevice_EndScene(dev);
    if (hr != D3D_OK) goto fail;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (SUCCEEDED(IDirectDrawSurface4_Lock(a, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        for (y = 0; y < XT_H; y++)
            for (x = 0; x < XT_W; x++) {
                DWORD g = l_pixel(&sd, x, y), w = want_tablefog(x, y), k, off = 0;
                for (k = 0; k < 24; k += 8) {
                    int d = (int)((g >> k) & 0xFF) - (int)((w >> k) & 0xFF);
                    if (d > 2 || d < -2) off = 1;
                }
                if (off && !bad++) { gx = x; gy = y; got = g; }
            }
        IDirectDrawSurface4_Unlock(a, NULL);
    } else
        bad = XT_W * XT_H;
    if (bad)
        check(FALSE, "L1: table fog, %s (%lu pixels off by more than 2, the first at %lu,%lu: %06lx, expected %06lx)",
              c->name, bad, gx, gy, got, want_tablefog(gx, gy));
    else
        check(TRUE, "L1: table fog, %s (0 pixels off by more than 2)", c->name);
    goto out;
fail:
    check(FALSE, "L1: table fog, %s: the execute buffer (%08lx)", c->name, hr);
out:
    if (eb) IDirect3DExecuteBuffer_Release(eb);
    x_release(NULL, a, a1, dev, vp);
}

/* L1's table fog: every TFK_DX3 case (`d3dtest legacy` and `d3dtest fog`) */
static void x_tablefog_scenes(LPDIRECTDRAW dd1)
{
    LPDIRECT3D d3d1 = NULL;
    HRESULT hr;
    DWORD i;
    if (FAILED(hr = IDirectDraw_QueryInterface(dd1, &IID_IDirect3D, (LPVOID *)&d3d1))) {
        check(FALSE, "L1: table fog: IDirect3D (%08lx)", hr);
        return;
    }
    for (i = 0; i < TF_NCASES; i++) {
        if (tf_cases[i].kind != TFK_DX3) continue;
        g_tf = &tf_cases[i];
        x_tablefog(d3d1);
    }
    g_tf = &tf_cases[0];
    IDirect3D_Release(d3d1);
}

static void l1_exec(LPDIRECTDRAW dd1)
{
    LPDIRECTDRAWSURFACE4 a = NULL, b = NULL;
    LPDIRECTDRAWSURFACE a1 = NULL, b1 = NULL, z = NULL;
    LPDIRECT3D d3d1 = NULL;
    LPDIRECT3DDEVICE dev = NULL, devz = NULL;
    LPDIRECT3DVIEWPORT vp = NULL, vpz = NULL;
    D3DDEVICEDESC hal, hel;
    DDSURFACEDESC zd;
    HRESULT hr = E_FAIL;
    DWORD junk, depth, far_, y;
    char what[96];
    say("L1: IDirect3DDevice (DX3) execute buffers");
    if (FAILED(hr = IDirectDraw_QueryInterface(dd1, &IID_IDirect3D, (LPVOID *)&d3d1)) ||
        !x_device(d3d1, NULL, X_W, X_H, &a, &a1, &dev, &vp, &hr)) {
        check(FALSE, "L1: IDirect3DDevice (DX3) HAL device on a 32-bit target (%08lx)", hr);
        goto out;
    }
    for (junk = 0; junk < 2; junk++) {
        x_fill(a);
        if (!x_execute(dev, vp, junk, FALSE, &hr)) {
            check(FALSE, "L1: execute buffer %lu: creating, locking or SetExecuteData (%08lx)", junk + 1, hr);
            continue;
        }
        check(hr == D3D_OK, "L1: Execute of a buffer ending in EXIT%s returns D3D_OK (%08lx)",
              junk ? " with a TRIANGLE after it" : "", hr);
        x_check(a, TRUE, junk ? "execute buffer 2: TRIANGLE drawn, the one after EXIT not" : "execute buffer 1: TRIANGLE drawn");
    }
    te_rhw = 1.0f;
    x_texedge(d3d1);
    te_rhw = 0.0001f;
    x_texedge(d3d1);
    te_rhw = 1.0f;
    /* the Z buffer of the deepest depth the device description offers */
    ZeroMemory(&hal, sizeof hal);
    ZeroMemory(&hel, sizeof hel);
    hal.dwSize = hel.dwSize = sizeof hal;
    if (FAILED(hr = IDirect3DDevice_GetCaps(dev, &hal, &hel))) {
        check(FALSE, "L1: IDirect3DDevice::GetCaps (%08lx)", hr);
        goto out;
    }
    depth = (hal.dwDeviceZBufferBitDepth & DDBD_32) ? 32 : (hal.dwDeviceZBufferBitDepth & DDBD_24) ? 24 : 16;
    ZeroMemory(&zd, sizeof zd);
    zd.dwSize = sizeof zd;
    zd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_ZBUFFERBITDEPTH;
    zd.ddsCaps.dwCaps = DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY;
    zd.dwWidth = X_W;
    zd.dwHeight = X_H;
    zd.dwZBufferBitDepth = depth;
    if (FAILED(hr = IDirectDraw_CreateSurface(dd1, &zd, &z, NULL)) ||
        !x_device(d3d1, z, X_W, X_H, &b, &b1, &devz, &vpz, &hr)) {
        check(FALSE, "L1: a %lu-bit Z buffer (the device description's depths %08lx) on a DX3 device (%08lx)", depth,
              hal.dwDeviceZBufferBitDepth, hr);
        goto out;
    }
    for (far_ = 0; far_ < 2; far_++) {
        x_fill(b);
        ZeroMemory(&zd, sizeof zd);
        zd.dwSize = sizeof zd;
        hr = IDirectDrawSurface_Lock(z, NULL, &zd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
        check(SUCCEEDED(hr), "L1: write-only Lock of the %lu-bit Z buffer, the deepest of the device description's "
              "depths %08lx (%08lx)", depth, hal.dwDeviceZBufferBitDepth, hr);
        if (FAILED(hr)) break;
        for (y = 0; y < X_H; y++) FillMemory((BYTE *)zd.lpSurface + y * zd.lPitch, X_W * depth / 8, far_ ? 0xFF : 0x00);
        IDirectDrawSurface_Unlock(z, NULL);
        if (!x_execute(devz, vpz, FALSE, TRUE, &hr) || hr != D3D_OK) {
            check(FALSE, "L1: Execute with the Z test (%08lx)", hr);
            continue;
        }
        wsprintfA(what, "Z buffer filled %s through the Lock: the LESSEQUAL quad at z 0.5 %s", far_ ? "far" : "near",
                  far_ ? "drawn" : "hidden");
        x_check(b, far_ != 0, what);
    }
out:
    x_release(z, b, b1, devz, vpz);
    x_release(NULL, a, a1, dev, vp);
    if (z) IDirectDrawSurface_Release(z);
    if (d3d1) IDirect3D_Release(d3d1);
}

typedef HRESULT (WINAPI *DDCREATE)(GUID *, LPDIRECTDRAW *, IUnknown *);

static BOOL l_ckey_only;              /* `d3dtest ckey`: the colour key scenes alone */
static BOOL l_fog_only;               /* `d3dtest fog`: the table fog scenes alone */
static void legacy_tests(HMODULE ddraw)
{
    DDCREATE create = (DDCREATE)GetProcAddress(ddraw, "DirectDrawCreate");
    LPDIRECTDRAW dd1 = NULL;
    HRESULT hr;
    say("legacy (DX5/DX6 interfaces: IDirect3D3/IDirect3DDevice3, IDirect3D2/IDirect3DDevice2)");
    if (!create || FAILED(hr = create(NULL, &dd1, NULL))) {
        check(FALSE, "legacy: DirectDrawCreate");
        return;
    }
    IDirectDraw_SetCooperativeLevel(dd1, NULL, DDSCL_NORMAL);
    hr = IDirectDraw_QueryInterface(dd1, &IID_IDirectDraw4, (LPVOID *)&l_dd4);
    check(SUCCEEDED(hr), "legacy: IDirectDraw4 (%08lx)", hr);
    if (l_dd4) {
        hr = IDirectDraw4_QueryInterface(l_dd4, &IID_IDirect3D3, (LPVOID *)&l_d3d3);
        check(SUCCEEDED(hr), "legacy: IDirect3D3 (%08lx)", hr);
    }
    hr = IDirectDraw_QueryInterface(dd1, &IID_IDirect3D2, (LPVOID *)&l_d3d2);
    say("legacy: IDirect3D2 from the DirectDraw object: %08lx%s", hr, SUCCEEDED(hr) ? "" : " (the DX5 scenes are skipped)");
    if (l_d3d3) {
        l_ver = 3;
        if (l_ckey_only) l_ckey_scenes(); else if (l_fog_only) l_tablefog_scenes(); else l_scenes();
    }
    if (l_d3d2 && l_dd4) {
        l_ver = 2;
        if (l_ckey_only) l_ckey_scenes(); else if (l_fog_only) l_tablefog_scenes(); else l_scenes();
    } else {
        say("SKIP L2: no IDirect3D2");
    }
    if (l_dd4 && !l_ckey_only && !l_fog_only) l1_exec(dd1);
    if (l_dd4 && !l_ckey_only) x_tablefog_scenes(dd1);
    if (l_d3d2) IDirect3D2_Release(l_d3d2);
    if (l_d3d3) IDirect3D3_Release(l_d3d3);
    if (l_dd4) IDirectDraw4_Release(l_dd4);
    l_d3d2 = NULL;
    l_d3d3 = NULL;
    l_dd4 = NULL;
    IDirectDraw_Release(dd1);
}

/* ------------------------------------------------- dither (all versions) */

/*
 * D3DRENDERSTATE_DITHERENABLE on the DX7 HAL device: 16 bands of 4 x 40
 * pixels, each one flat colour, into an R5G6B5 target with and without
 * dithering. Undithered, the G92's ROP rounds to 8 bits and keeps the
 * top bits: q = c >> (8 - bits) for an 8-bit colour c (docs/history/hardware-2026-12-13.md
 * 2026-11-10: this test's first run, 960 of 7680 channel values off
 * round(c n / 255), exactly the ones that rule predicts). Dithered, the
 * pixel programs write what that rule turns into the ideal ordered
 * dither (shader/frontend/dither.c): q = floor(c n / 255 + (M + 0.5) /
 * 16), n = 31 / 63 / 31, M the 4x4 Bayer matrix by window pixel (no
 * ties: c n / 255 is never a multiple of 1/32 off half a step). Judged:
 * the undithered image follows the ROP's rule; the dithered one is the
 * ideal pattern (or, noted, the same pattern shifted or flipped); every
 * 4x4 block averages to the exact value within 0.1 step; dithering
 * changed something. Misses are printed with the candidate rules'
 * values. Into an X8R8G8B8 target the two images are equal.
 */
#define DI_W 64
#define DI_H 40
static BOOL di_on;
static DWORD di_color(DWORD k)          /* band k's colour */
{
    return 0xFF000000 | (0x20 + 9 * k) << 16 | (0x30 + 5 * k) << 8 | (0xC0 - 7 * k);
}

static void scene_dither(LPDIRECT3DDEVICE7 d)
{
    DWORD k;
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DITHERENABLE, di_on);
    for (k = 0; k < 16; k++) rect(d, -0.5f + 4.0f * (float)k, -0.5f, 3.5f + 4.0f * (float)k, 39.5f, 0.5f, di_color(k));
}

static const int bayer4[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

static DWORD di_expect(DWORD c8, DWORD n, int m)    /* m < 0: undithered (the ROP's top bits) */
{
    float v;
    if (m < 0) return c8 >> (n == 63 ? 2 : 3);
    v = (float)c8 * (float)n / 255.0f + ((float)m + 0.5f) / 16.0f;
    return (DWORD)v;
}

static DWORD di_nearest(DWORD c8, DWORD n)
{
    return (DWORD)((float)c8 * (float)n / 255.0f + 0.5f);
}

static BOOL di_read(LPDIRECTDRAWSURFACE7 s, DWORD bpp, DWORD *img)
{
    DDSURFACEDESC2 sd;
    DWORD x, y;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface7_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) return FALSE;
    for (y = 0; y < DI_H; y++)
        for (x = 0; x < DI_W; x++) img[y * DI_W + x] = pixel(&sd, bpp, x, y) & (bpp == 16 ? 0xFFFF : 0xFFFFFF);
    IDirectDrawSurface7_Unlock(s, NULL);
    return TRUE;
}

static DWORD di_img[2][DI_W * DI_H];

static void dither_tests(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    static const DWORD shift[3] = { 11, 5, 0 }, nmax[3] = { 31, 63, 31 }, cshift[3] = { 16, 8, 0 };
    DDPIXELFORMAT p565, p32;
    LPDIRECTDRAWSURFACE7 s;
    DWORD i, x, y, c, k, round_bad = 0, changed = 0, best = 0, best_flip = 0, best_dx = 0, best_dy = 0, flip, dx, dy;
    DWORD nshow = 0, said = 0;
    float worst_avg = 0.0f;
    say("dither (D3DRENDERSTATE_DITHERENABLE, DX7 HAL device)");
    ZeroMemory(&p565, sizeof p565);
    p565.dwSize = sizeof p565;
    p565.dwFlags = DDPF_RGB;
    p565.dwRGBBitCount = 16;
    p565.dwRBitMask = 0xF800;
    p565.dwGBitMask = 0x07E0;
    p565.dwBBitMask = 0x001F;
    p32 = p565;
    p32.dwRGBBitCount = 32;
    p32.dwRBitMask = 0x00FF0000;
    p32.dwGBitMask = 0x0000FF00;
    p32.dwBBitMask = 0x000000FF;
    for (i = 0; i < 2; i++) {
        di_on = i;
        if (!render(dd, d3d, &IID_IDirect3DHALDevice, DDSCAPS_VIDEOMEMORY, &p565, DI_W, DI_H, scene_dither, &s)) {
            check(FALSE, "dither: R5G6B5 target on the HAL device");
            return;
        }
        if (!di_read(s, 16, di_img[i])) check(FALSE, "dither: Lock of the R5G6B5 target");
        IDirectDrawSurface7_Release(s);
    }
    /* undithered: round to nearest of each band's value */
    for (y = 0; y < DI_H; y++)
        for (x = 0; x < DI_W; x++)
            for (c = 0; c < 3; c++) {
                DWORD got = (di_img[0][y * DI_W + x] >> shift[c]) & nmax[c];
                DWORD c8 = (di_color(x / 4) >> cshift[c]) & 0xFF;
                if (got != di_expect(c8, nmax[c], -1)) {
                    round_bad++;
                    if (y == 0 && (x & 3) == 0 && nshow++ < 8)  /* once a band: the value and the candidate rules */
                        say("  dither off: band %lu channel %lu, colour %02lx: wrote %lu; top bits %lu, nearest %lu",
                            x / 4, c, c8, got, di_expect(c8, nmax[c], -1), di_nearest(c8, nmax[c]));
                }
                if (di_img[0][y * DI_W + x] != di_img[1][y * DI_W + x]) changed++;
            }
    check(!round_bad, "dither: off, R5G6B5: every channel the ROP's rule, the 8-bit value's top bits (%lu of %lu not)",
          round_bad, DI_W * DI_H * 3);
    check(changed > 0, "dither: on, R5G6B5: the image differs from the undithered one (%lu channel values)", changed / 3);
    /* the Bayer pattern, also shifted or flipped (noted) */
    for (flip = 0; flip < 2; flip++)
        for (dy = 0; dy < 4; dy++)
            for (dx = 0; dx < 4; dx++) {
                DWORD match = 0;
                for (y = 0; y < DI_H; y++)
                    for (x = 0; x < DI_W; x++) {
                        DWORD by = (y + dy) & 3, bx = (x + dx) & 3, ok = 1;
                        int m = bayer4[flip ? 3 - by : by][bx];
                        for (c = 0; c < 3; c++) {
                            DWORD got = (di_img[1][y * DI_W + x] >> shift[c]) & nmax[c];
                            if (got != di_expect((di_color(x / 4) >> cshift[c]) & 0xFF, nmax[c], m)) ok = 0;
                        }
                        match += ok;
                    }
                if (match > best) { best = match; best_flip = flip; best_dx = dx; best_dy = dy; }
            }
    for (y = 0; y < DI_H && said < 6; y++)
        for (x = 0; x < DI_W && said < 6; x++)
            for (c = 0; c < 3 && said < 6; c++) {
                DWORD got = (di_img[1][y * DI_W + x] >> shift[c]) & nmax[c];
                DWORD c8 = (di_color(x / 4) >> cshift[c]) & 0xFF, want = di_expect(c8, nmax[c], bayer4[y & 3][x & 3]);
                if (got != want) {
                    say("  dither on: (%lu,%lu) channel %lu, colour %02lx, M %d: wrote %lu, ideal %lu", x, y, c, c8,
                        bayer4[y & 3][x & 3], got, want);
                    said++;
                }
            }
    check(best * 100 >= DI_W * DI_H * 99, "dither: on, R5G6B5: the 4x4 Bayer pattern at %lu of %lu pixels (best alignment: "
          "x + %lu, y + %lu%s)", best, DI_W * DI_H, best_dx, best_dy, best_flip ? ", rows flipped" : "");
    if (best_dx || best_dy || best_flip)
        say("NOTE dither: the pattern is D3D's window pixel shifted or flipped (the fragment position's x, y; "
            "shader/backend/nv50/design.md section 2: unverified on the card until now)");
    /* every 4x4 block averages to the band's exact value */
    for (y = 0; y + 4 <= DI_H; y += 4)
        for (x = 0; x + 4 <= DI_W; x += 4)
            for (c = 0; c < 3; c++) {
                DWORD sum = 0, j;
                float exact = (float)((di_color(x / 4) >> cshift[c]) & 0xFF) * (float)nmax[c] / 255.0f, e;
                for (j = 0; j < 16; j++) sum += (di_img[1][(y + j / 4) * DI_W + x + (j & 3)] >> shift[c]) & nmax[c];
                e = (float)sum / 16.0f - exact;
                if (e < 0.0f) e = -e;
                if (e > worst_avg) worst_avg = e;
            }
    k = (DWORD)(worst_avg * 1000.0f + 0.5f);
    check(worst_avg <= 0.1f, "dither: on, R5G6B5: every 4x4 block within 0.1 step of the exact value on average "
          "(worst %lu.%03lu)", k / 1000, k % 1000);
    /* 32 bpp: the state changes nothing */
    for (i = 0; i < 2; i++) {
        di_on = i;
        if (!render(dd, d3d, &IID_IDirect3DHALDevice, DDSCAPS_VIDEOMEMORY, &p32, DI_W, DI_H, scene_dither, &s)) {
            check(FALSE, "dither: X8R8G8B8 target on the HAL device");
            return;
        }
        if (!di_read(s, 32, di_img[i])) check(FALSE, "dither: Lock of the X8R8G8B8 target");
        IDirectDrawSurface7_Release(s);
    }
    for (changed = 0, i = 0; i < DI_W * DI_H; i++) changed += di_img[0][i] != di_img[1][i];
    check(!changed, "dither: X8R8G8B8: the same image with and without DITHERENABLE (%lu pixels differ)", changed);
}

/* ------------------------------------------- the blend in a 16-bit target */

/*
 * What the card writes for a blended value into R5G6B5 (`d3dtest dither`
 * alone). The background is 64 columns, each one level of every channel,
 * drawn with its bits repeated. Over it a layer a row, one constant
 * colour and alpha:
 *
 *   1. ONE, ONE, black, DITHERENABLE on: what an additive layer does that
 *      should do nothing. The pixel program writes the middle of level 0,
 *      3.5 of 255 on 5 bits and 1.5 on 6.
 *   2. SRCALPHA, INVSRCALPHA: 16 colours at 16 alphas.
 *   3. ONE, ONE: 256 colours.
 *   4. ONE, INVSRCALPHA with colours that are no multiples of 1/255
 *      (diffuse x TEXTUREFACTOR): does a source keep its fraction?
 *
 * DITHERENABLE is off in 2 to 4. Every pixel is compared with the rules
 * of bl_rule: how the card reads a stored level q of n back (its bits
 * repeated, or q / n) and how it stores the sum. The first is the card's
 * (docs/hw/3d.md "ROP: writing colour"): the source cut to 12 bits and
 * rounded to 8, the sum rounded to 8 bits, its top bits kept.
 * Pixels whose sum lies within 0.03 of a rounding edge count apart. When
 * neither of the first two rules fits, the levels are printed, a
 * character each (0-9 A-Z a-z + -), for a look on the host.
 *
 * Then one soft layer, 11 colours over 11 backgrounds at alpha 0 to 0.4:
 * into R5G6B5 with DITHERENABLE, and into X8R8G8B8 with one dither at the
 * end. The mean of each 4x4 block against the exact blend, in levels: only
 * printed. With BlendDither 4 the first is the blend of a dithered colour.
 */
#define BL_W 64
#define BL_H 256
#define BL_SW 164                       /* 41 alphas */
#define BL_SH 484                       /* 11 x 11 pairs */
#define BL_RULES 12
enum { BL_BLACK, BL_ALPHA, BL_ADD, BL_FRACTION, BL_SOFT };
static const char *const bl_name[4] = { "ONE, ONE, black, dithered", "SRCALPHA, INVSRCALPHA", "ONE, ONE",
                                        "ONE, INVSRCALPHA, colours between the 8-bit steps" };
static const char *const bl_rule_name[BL_RULES] = {
    "bits repeated, the source cut to 12 bits and rounded to 8", "q / n, the source cut to 12 bits and rounded to 8",
    "bits repeated, only the sum rounded to 8 bits", "q / n, only the sum rounded to 8 bits",
    "bits repeated, the source rounded to 8 bits first", "q / n, the source rounded to 8 bits first",
    "bits repeated, each product rounded to 8 bits", "q / n, each product rounded to 8 bits",
    "bits repeated, cut to 8 bits, top bits", "q / n, cut to 8 bits, top bits",
    "bits repeated, the nearest level", "q / n, the nearest level" };
static int bl_mode;
static DWORD bl_img[BL_SW * BL_SH];

/* row y's layer: colour and source factor (0..255, 0..1), alpha (0..255) and TEXTUREFACTOR */
static void bl_layer(DWORD y, DWORD *c, DWORD *a, DWORD *f)
{
    static const BYTE col[16] = { 0, 255, 7, 8, 16, 33, 40, 60, 77, 100, 128, 150, 170, 200, 222, 240 };
    static const BYTE alp[16] = { 0, 1, 3, 8, 13, 26, 38, 51, 64, 77, 96, 128, 160, 200, 254, 255 };
    *f = 255;
    *a = 255;
    *c = y;
    if (bl_mode == BL_BLACK) *c = 0;
    if (bl_mode == BL_ALPHA || bl_mode == BL_FRACTION) {
        *c = col[y / 16];
        *a = alp[y % 16];
    }
    if (bl_mode == BL_FRACTION) *f = 129 + y * 53 % 126;
}

static DWORD grey(DWORD c, DWORD a) { return a << 24 | c << 16 | c << 8 | c; }

static void bl_quad(LPDIRECT3DDEVICE7 d, DWORD x, DWORD y, DWORD w, DWORD h, DWORD c)
{
    rect(d, (float)x - 0.5f, (float)y - 0.5f, (float)(x + w) - 0.5f, (float)(y + h) - 0.5f, 0.5f, c);
}

static void scene_blend_rule(LPDIRECT3DDEVICE7 d)
{
    DWORD x, y, c, a, f;
    base_state(d);
    if (bl_mode == BL_SOFT) {
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DITHERENABLE, TRUE);
        for (y = 0; y < 121; y++) bl_quad(d, 0, 4 * y, BL_SW, 4, grey(10 + 13 * (y / 11), 255));
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
        for (y = 0; y < 121; y++)
            for (x = 0; x < 41; x++) bl_quad(d, 4 * x, 4 * y, 4, 4, grey(10 + 13 * (y % 11), (255 * x + 50) / 100));
    } else {
        for (x = 0; x < BL_W; x++) {
            DWORD r = x & 31, b = 31 - r;
            bl_quad(d, x, 0, 1, BL_H, 0xFF000000 | (r << 3 | r >> 2) << 16 | (x << 2 | x >> 4) << 8 | (b << 3 | b >> 2));
        }
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DITHERENABLE, bl_mode == BL_BLACK);
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SRCBLEND, bl_mode == BL_ALPHA ? D3DBLEND_SRCALPHA : D3DBLEND_ONE);
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DESTBLEND,
                                        bl_mode == BL_ALPHA || bl_mode == BL_FRACTION ? D3DBLEND_INVSRCALPHA : D3DBLEND_ONE);
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
        if (bl_mode == BL_FRACTION) {
            IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
            IDirect3DDevice7_SetTextureStageState(d, 0, D3DTSS_COLORARG2, D3DTA_TFACTOR);
        }
        for (y = 0; y < BL_H; y++) {
            bl_layer(y, &c, &a, &f);
            if (bl_mode == BL_FRACTION) IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_TEXTUREFACTOR, grey(f, 255));
            bl_quad(d, 0, y, BL_W, 1, grey(c, a));
        }
    }
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_DITHERENABLE, FALSE);
}

static BOOL bl_draw(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, const DDPIXELFORMAT *pf, DWORD bpp, DWORD w, DWORD h)
{
    LPDIRECTDRAWSURFACE7 s;
    DDSURFACEDESC2 sd;
    DWORD x, y;
    BOOL ok = FALSE;
    if (!render(dd, d3d, &IID_IDirect3DHALDevice, DDSCAPS_VIDEOMEMORY, pf, w, h, scene_blend_rule, &s)) return FALSE;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (SUCCEEDED(IDirectDrawSurface7_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) bl_img[y * w + x] = pixel(&sd, bpp, x, y);
        IDirectDrawSurface7_Unlock(s, NULL);
        ok = TRUE;
    }
    IDirectDrawSurface7_Release(s);
    return ok;
}

static float bl_round(float v) { return (float)(int)(v + 0.5f); }

/* the level rule `k` stores for colour src (0..255) times sf over level
 * q times df, and how far the sum is from where the level changes */
static DWORD bl_rule(DWORD k, float src, float sf, float df, DWORD q, DWORD bits, float *edge)
{
    DWORD n = (1u << bits) - 1, drop = 8 - bits, r;
    float back = (k & 1) ? (float)q * 255.0f / (float)n : (float)(q << drop | q >> (2 * bits - 8)), v, s = (float)(1u << drop), e;
    if (k >> 1 == 0) src = bl_round((float)(int)(src * (4096.0f / 255.0f)) * (255.0f / 4096.0f));
    if (k >> 1 == 2) src = bl_round(src);
    v = k >> 1 == 3 ? bl_round(src * sf) + bl_round(back * df) : src * sf + back * df;
    if (v > 255.0f) v = 255.0f;
    if (k >> 1 == 5) { v = v * (float)n / 255.0f + 0.5f; s = 1.0f; r = (DWORD)v; }
    else {
        if (k >> 1 != 4) v += 0.5f;
        r = (DWORD)v >> drop;
    }
    e = v / s;
    e = (e - (float)(int)(e + 0.5f)) * s;
    *edge = e < 0.0f ? -e : e;
    return r > n ? n : r;
}

static const DWORD bl_shift[3] = { 11, 5, 0 }, bl_bits[3] = { 5, 6, 5 };
static DWORD bl_level(DWORD p, DWORD ch) { return p >> bl_shift[ch] & ((1u << bl_bits[ch]) - 1); }
static DWORD bl_back(DWORD x, DWORD ch) { return ch == 1 ? x : ch ? 31 - (x & 31) : x & 31; }

static void bl_levels(void)             /* every row's red and green levels */
{
    static const char dig[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz+-";
    DWORD x, y, c, a, f;
    for (y = 0; y < BL_H; y++) {
        char r[33], g[65];
        for (x = 0; x < 64; x++) {
            if (x < 32) r[x] = dig[bl_level(bl_img[y * BL_W + x], 0)];
            g[x] = dig[bl_level(bl_img[y * BL_W + x], 1)];
        }
        r[32] = g[64] = 0;
        bl_layer(y, &c, &a, &f);
        say("  levels %d: colour %lu x %lu, alpha %lu: red %s green %s", bl_mode, c, f, a, r, g);
    }
}

/* returns which of the two read-backs fits bl_mode's picture, -1 neither */
static int bl_judge(void)
{
    DWORD x, y, ch, k, c, a, f, off[BL_RULES], edge[BL_RULES], up = 0, down = 0;
    int fit;
    ZeroMemory(off, sizeof off);
    ZeroMemory(edge, sizeof edge);
    for (y = 0; y < BL_H; y++) {
        bl_layer(y, &c, &a, &f);
        for (x = 0; x < BL_W; x++)
            for (ch = 0; ch < 3; ch++) {
                DWORD got = bl_level(bl_img[y * BL_W + x], ch), q = bl_back(x, ch);
                float src = (float)c * (float)f / 255.0f, al = (float)a / 255.0f, e;
                if (bl_mode == BL_BLACK) src = ch == 1 ? 1.5f : 3.5f;
                for (k = 0; k < BL_RULES; k++) {
                    DWORD want = bl_rule(k, src, bl_mode == BL_ALPHA ? al : 1.0f,
                                         bl_mode == BL_ALPHA || bl_mode == BL_FRACTION ? 1.0f - al : 1.0f, q, bl_bits[ch], &e);
                    if (got == want) continue;
                    if (e <= 0.03f) edge[k]++;
                    else off[k]++;
                    if (!k && e <= 0.03f) { if (got > want) up++; else down++; }
                }
            }
    }
    for (k = 0; k < BL_RULES; k++)
        say("  %s: %s: %lu of %lu off, %lu more within 0.03 of an edge", bl_name[bl_mode], bl_rule_name[k], off[k],
            BL_W * BL_H * 3ul, edge[k]);
    fit = off[0] && off[1] ? -1 : off[1] < off[0] || (off[1] == off[0] && edge[1] < edge[0]);
    check(fit >= 0, "blend: R5G6B5, %s: the source cut to 12 bits and rounded to 8, the sum rounded to 8 and its top bits kept, a "
          "stored level read back as %s",
          bl_name[bl_mode], fit < 0 ? "neither of the two" : off[0] == off[1] && edge[0] == edge[1] ? "either of the two"
          : fit ? "q / n" : "its bits repeated");
    say("  at the edges, by the first rule: %lu one level up, %lu one level down", up, down);
    if (fit < 0) bl_levels();
    return fit;
}

static DWORD milli(float v) { return (DWORD)(v * 1000.0f + 0.5f); }

/* one soft layer: channel ch of bl_img, 32 bits dithered here */
static void bl_soft(const char *what, DWORD bpp, DWORD ch)
{
    DWORD n = (1u << bl_bits[ch]) - 1, x, y, i, cnt = 0;
    float worst = 0.0f, sum = 0.0f, jump = 0.0f;
    for (y = 0; y < 121; y++) {
        float last = 0.0f, lastv = 0.0f;
        for (x = 0; x < 41; x++) {
            DWORD t = 0;
            float al = (float)((255 * x + 50) / 100) / 255.0f, m, v, e, j;
            for (i = 0; i < 16; i++) {
                DWORD p = bl_img[(4 * y + i / 4) * BL_SW + 4 * x + (i & 3)];
                t += bpp == 16 ? bl_level(p, ch) : di_expect(p >> (16 - 8 * ch) & 0xFF, n, bayer4[i / 4][i & 3]);
            }
            m = (float)t / 16.0f;
            v = ((float)(10 + 13 * (y / 11)) * (1.0f - al) + (float)(10 + 13 * (y % 11)) * al) * (float)n / 255.0f;
            e = m > v ? m - v : v - m;
            if (e > worst) worst = e;
            sum += e;
            cnt++;
            if (x) {
                j = (m > last ? m - last : last - m) - (v > lastv ? v - lastv : lastv - v);
                if (j > jump) jump = j;
            }
            last = m;
            lastv = v;
        }
    }
    say("blend: one soft layer, %lu bits, %s: largest jump %lu/1000 of a level, mean error %lu, worst %lu", bl_bits[ch], what,
        milli(jump), milli(sum / (float)cnt), milli(worst));
}

static void blend_rule_tests(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    DDPIXELFORMAT p565, p32;
    DWORD x, ch, q, i;
    say("blend (what a blended value becomes in a 16-bit target, DX7 HAL device)");
    ZeroMemory(&p565, sizeof p565);
    p565.dwSize = sizeof p565;
    p565.dwFlags = DDPF_RGB;
    p565.dwRGBBitCount = 16;
    p565.dwRBitMask = 0xF800;
    p565.dwGBitMask = 0x07E0;
    p565.dwBBitMask = 0x001F;
    p32 = p565;
    p32.dwRGBBitCount = 32;
    p32.dwRBitMask = 0x00FF0000;
    p32.dwGBitMask = 0x0000FF00;
    p32.dwBBitMask = 0x000000FF;
    for (bl_mode = BL_BLACK; bl_mode <= BL_FRACTION; bl_mode++) {
        if (!bl_draw(dd, d3d, &p565, 16, BL_W, BL_H)) {
            check(FALSE, "blend: the R5G6B5 target");
            return;
        }
        if (bl_mode == BL_BLACK)
            for (ch = 0; ch < 2; ch++) {        /* which levels rise, as a row of 0 and 1 from level 0 on */
                char s[65];
                DWORD rows = 0, n = 1u << bl_bits[ch];
                for (x = 0; x < n; x++) {
                    q = bl_level(bl_img[x], ch);
                    s[x] = (char)(q >= x ? '0' + (q - x) : '-');
                    for (i = 1; i < BL_H; i++) rows += bl_level(bl_img[i * BL_W + x], ch) != q;
                }
                s[n] = 0;
                say("blend: a dithered black layer with ONE, ONE lifts the levels 0 to %lu by %s (%lu pixels differ between rows)",
                    n - 1, s, rows);
            }
        bl_judge();
    }
    bl_mode = BL_SOFT;
    for (i = 0; i < 2; i++) {
        if (!bl_draw(dd, d3d, i ? &p32 : &p565, i ? 32 : 16, BL_SW, BL_SH)) {
            check(FALSE, "blend: the soft layer's %s target", i ? "X8R8G8B8" : "R5G6B5");
            return;
        }
        for (ch = 0; ch < 2; ch++) bl_soft(i ? "X8R8G8B8 and one dither at the end" : "R5G6B5 with DITHERENABLE", i ? 32 : 16, ch);
    }
}

/* ------------------------------------------- the dither through the blend */

/*
 * A soft layer over dark colours steps by whole levels when its dither is
 * lost in the blend. The pixel programs carry it through (shader/frontend/
 * dither.c, hal32/design.md section 24), for SRCALPHA with INVSRCALPHA.
 * Judged on the DX7, the DX6 and the DX5 device, in R5G6B5:
 *
 *   layers    23 pairs of a layer's colour over a background, 64 bands of
 *             alpha 0 to 0.3, 4 x 4 pixels each. In levels of the channel
 *             the mean of a block is within 0.4 + 0.9 d of the exact blend,
 *             d the distance from the layer's colour to the result (0 to
 *             1), and two neighbouring bands differ by no more than 0.5
 *             beyond the exact blend. The simulation stays below 0.31 + 0.9
 *             d and 0.44. Today's card without it jumps by 0.9.
 *   nothing   16 layers of alpha 0, each another colour: no pixel changes.
 *   switches  draws without blending, with the two factors, with and
 *             without dither, additive ones and a lightmap pass, every
 *             kind after every other: each as in a picture of its kind
 *             alone. A program of one form under the factors of another
 *             would show here.
 *   32 bits   the layers into X8R8G8B8, the same with and without
 *             DITHERENABLE.
 *
 * `d3dtest dither` also draws the layers with the driver's switch
 * BlendDither at 4, the old way, and prints the same numbers for it. With
 * the switch at 4 from outside nothing of the layers is judged.
 */
#define DL_W 256
#define DL_H 92
#define DL_ROWS 23
#define DL_KINDS 6
enum { DL_LAYERS, DL_NOTHING, DL_SWITCHES };
typedef struct { LPDIRECT3DDEVICE7 d7; LDEV *l; } DLDEV;
static LPDIRECTDRAW7 dl_dd;
static LPDIRECT3D7 dl_d3d;
static int dl_scene;
static DWORD dl_arg;                    /* DL_LAYERS: DITHERENABLE. DL_NOTHING: with the layers. DL_SWITCHES: the one kind
                                         * drawn, DL_KINDS all */
static DWORD dl_img[DL_KINDS + 1][DL_W * DL_H];

/* row r's layer and background; its group: 0 dark over dark, 1 white over
 * dark, 2 dark over bright */
static DWORD dl_pair(DWORD r, DWORD *c, DWORD *b)
{
    static const BYTE dark[4] = { 20, 60, 100, 140 }, under[3] = { 10, 40, 70 };
    if (r < 16) { *c = dark[r / 4]; *b = dark[r % 4]; return 0; }
    if (r < 19) { *c = 255; *b = under[r - 16]; return 1; }
    *c = (r - 19) / 2 * 20;
    *b = (r - 19) % 2 ? 250 : 180;
    return 2;
}
static DWORD dl_alpha(DWORD band) { return (77 * band + 31) / 63; }

static void dl_rs(DLDEV *d, D3DRENDERSTATETYPE rs, DWORD v)
{
    if (d->d7) IDirect3DDevice7_SetRenderState(d->d7, rs, v);
    else l_rs(d->l, rs, v);
}

/* the pixels x..x+w-1, y..y+h-1, the edges halfway between pixel centres */
static void dl_quad(DLDEV *d, DWORD x, DWORD y, DWORD w, DWORD h, DWORD c)
{
    TLV v[4];
    DWORD i;
    if (!d->d7) {
        l_quad(d->l, (float)x - 0.5f, (float)y - 0.5f, (float)(x + w) - 0.5f, (float)(y + h) - 0.5f, 0.0f, 0.0f, 1.0f, 1.0f, c);
        return;
    }
    for (i = 0; i < 4; i++) {
        v[i].x = (float)((i & 1) ? x + w : x) - 0.5f;
        v[i].y = (float)((i & 2) ? y + h : y) - 0.5f;
        v[i].z = 0.5f;
        v[i].rhw = 1.0f;
        v[i].c = c;
        v[i].s = 0;
    }
    IDirect3DDevice7_DrawPrimitive(d->d7, D3DPT_TRIANGLESTRIP, TLV_FVF, v, 4, 0);
}

static void dl_factors(DLDEV *d, DWORD src, DWORD dst)
{
    dl_rs(d, D3DRENDERSTATE_SRCBLEND, src);
    dl_rs(d, D3DRENDERSTATE_DESTBLEND, dst);
}

static void dl_layers(DLDEV *d)
{
    DWORD r, x, c, b;
    for (r = 0; r < DL_ROWS; r++) {
        dl_pair(r, &c, &b);
        dl_quad(d, 0, 4 * r, DL_W, 4, grey(b, 255));
    }
    dl_factors(d, D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA);
    dl_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    for (r = 0; r < DL_ROWS; r++) {
        dl_pair(r, &c, &b);
        for (x = 0; x < 64; x++) dl_quad(d, 4 * x, 4 * r, 4, 4, grey(c, dl_alpha(x)));
    }
}

/* draw k of the 72: 36 pairs of kinds, so every kind follows every other */
static DWORD dl_kind(DWORD k) { return (k & 1) ? k / 2 % DL_KINDS : k / 2 / DL_KINDS; }

static void dl_switch_draw(DLDEV *d, DWORD k)
{
    static const struct { BYTE blend, src, dst, dither; } st[DL_KINDS] = {
        { FALSE, D3DBLEND_ONE, D3DBLEND_ZERO, TRUE },
        { TRUE, D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, TRUE },
        { TRUE, D3DBLEND_ONE, D3DBLEND_ONE, TRUE },
        { TRUE, D3DBLEND_DESTCOLOR, D3DBLEND_ZERO, TRUE },
        { TRUE, D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, FALSE },
        { TRUE, D3DBLEND_SRCALPHA, D3DBLEND_ONE, TRUE } };
    DWORD j = dl_kind(k);
    if (dl_arg != DL_KINDS && dl_arg != j) return;
    dl_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, st[j].blend);
    dl_rs(d, D3DRENDERSTATE_DITHERENABLE, st[j].dither);
    dl_factors(d, st[j].src, st[j].dst);
    if (d->d7)                          /* and another program every third draw */
        IDirect3DDevice7_SetTextureStageState(d->d7, 0, D3DTSS_COLOROP, k % 3 ? D3DTOP_SELECTARG1 : D3DTOP_MODULATE);
    dl_quad(d, k % 12 * 8, k / 12 * 8, 8, 8, (64 + 2 * k) << 24 | (30 + 3 * k) << 16 | (200 - 2 * k) << 8 | (90 + k));
}

static void dl_draw(DLDEV *d)
{
    DWORD k;
    if (d->d7) {
        base_state(d->d7);
        IDirect3DDevice7_SetRenderState(d->d7, D3DRENDERSTATE_TEXTUREFACTOR, 0xFFC0FFE0);
        IDirect3DDevice7_SetTextureStageState(d->d7, 0, D3DTSS_COLORARG2, D3DTA_TFACTOR);
    } else {
        l_base(d->l);
    }
    dl_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    dl_rs(d, D3DRENDERSTATE_DITHERENABLE, dl_scene == DL_LAYERS ? dl_arg : TRUE);
    if (dl_scene == DL_LAYERS) {
        dl_layers(d);
        return;
    }
    for (k = 0; k < 64; k++) dl_quad(d, 4 * k, 0, 4, DL_H, grey(4 * k + 2, 255));
    if (dl_scene == DL_SWITCHES) {
        for (k = 0; k < 72; k++) dl_switch_draw(d, k);
    } else if (dl_arg) {
        dl_factors(d, D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA);
        dl_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
        for (k = 0; k < 16; k++) dl_quad(d, 0, 0, DL_W, DL_H, grey(17 * k, 0));
    }
}

static void dl_scene7(LPDIRECT3DDEVICE7 d7) { DLDEV d; d.d7 = d7; d.l = NULL; dl_draw(&d); }
static void dl_scenel(LDEV *l) { DLDEV d; d.d7 = NULL; d.l = l; dl_draw(&d); }

/* the picture of scene and arg on interface ver into img */
static BOOL dl_picture(int ver, DWORD bpp, int scene, DWORD arg, DWORD *img)
{
    DDPIXELFORMAT pf;
    DDSURFACEDESC2 sd;
    LPDIRECTDRAWSURFACE7 s7 = NULL;
    LPDIRECTDRAWSURFACE4 s4 = NULL;
    DWORD x, y;
    HRESULT hr;
    ZeroMemory(&pf, sizeof pf);
    pf.dwSize = sizeof pf;
    pf.dwFlags = DDPF_RGB;
    pf.dwRGBBitCount = bpp;
    pf.dwRBitMask = bpp == 16 ? 0xF800 : 0x00FF0000;
    pf.dwGBitMask = bpp == 16 ? 0x07E0 : 0x0000FF00;
    pf.dwBBitMask = bpp == 16 ? 0x001F : 0x000000FF;
    dl_scene = scene;
    dl_arg = arg;
    if (ver == 7 ? !render(dl_dd, dl_d3d, &IID_IDirect3DHALDevice, DDSCAPS_VIDEOMEMORY, &pf, DL_W, DL_H, dl_scene7, &s7)
                 : !l_render(ver, &IID_IDirect3DHALDevice, DDSCAPS_VIDEOMEMORY, &pf, DL_W, DL_H, dl_scenel, &s4)) {
        check(FALSE, "dither: blended, DX%d: the %lu-bit target on the HAL device", ver == 7 ? 7 : ver == 3 ? 6 : 5, bpp);
        return FALSE;
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    hr = s7 ? IDirectDrawSurface7_Lock(s7, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL)
            : IDirectDrawSurface4_Lock(s4, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL);
    if (SUCCEEDED(hr)) {
        for (y = 0; y < DL_H; y++)
            for (x = 0; x < DL_W; x++) img[y * DL_W + x] = pixel(&sd, bpp, x, y) & (bpp == 16 ? 0xFFFF : 0xFFFFFF);
        if (s7) IDirectDrawSurface7_Unlock(s7, NULL);
        else IDirectDrawSurface4_Unlock(s4, NULL);
    } else {
        check(FALSE, "dither: blended: Lock of the target (%08lx)", hr);
    }
    if (s7) IDirectDrawSurface7_Release(s7);
    if (s4) IDirectDrawSurface4_Release(s4);
    return SUCCEEDED(hr);
}

/* the layers in img against the exact blend: a line for each group,
 * counted when `judge` */
static void dl_judge(const DWORD *img, BOOL judge, const char *what)
{
    static const char *const name[3] = { "dark layers over dark", "white over dark", "dark over bright" };
    DWORD g, r, x, i, ch, c, b;
    for (g = 0; g < 3; g++) {
        float over = 0.0f, jump[2] = { 0.0f, 0.0f }, sum[2] = { 0.0f, 0.0f }, worst[2] = { 0.0f, 0.0f };
        DWORD n = 0;
        char buf[320];
        for (r = 0; r < DL_ROWS; r++) {
            if (dl_pair(r, &c, &b) != g) continue;
            n += 64;
            for (ch = 0; ch < 2; ch++) {
                float last = 0.0f, lastv = 0.0f, top = (float)((1u << bl_bits[ch]) - 1);
                for (x = 0; x < 64; x++) {
                    float al = (float)dl_alpha(x) / 255.0f, v8 = (float)b * (1.0f - al) + (float)c * al;
                    float v = v8 * top / 255.0f, m, e, d = ((float)c - v8) / 255.0f, j;
                    DWORD t = 0;
                    for (i = 0; i < 16; i++) t += bl_level(img[(4 * r + i / 4) * DL_W + 4 * x + (i & 3)], ch);
                    m = (float)t / 16.0f;
                    e = m > v ? m - v : v - m;
                    if (d < 0.0f) d = -d;
                    sum[ch] += e;
                    if (e > worst[ch]) worst[ch] = e;
                    if (e - 0.9f * d > over) over = e - 0.9f * d;
                    j = (m > last ? m - last : last - m) - (v > lastv ? v - lastv : lastv - v);
                    if (x && j > jump[ch]) jump[ch] = j;
                    last = m;
                    lastv = v;
                }
            }
        }
        wsprintfA(buf, "dither: blended, %s, %s, in 1/1000 of a level (5 and 6 bits): largest jump %lu and %lu, mean error %lu "
                  "and %lu, worst %lu and %lu, %lu beyond 0.9 d", what, name[g], milli(jump[0]), milli(jump[1]),
                  milli(sum[0] / (float)n), milli(sum[1] / (float)n), milli(worst[0]), milli(worst[1]), milli(over));
        if (judge) check(jump[0] <= 0.5f && jump[1] <= 0.5f && over <= 0.4f, "%s", buf);
        else say("  %s", buf);
    }
}

/* the driver's switch: its value, 0 without one, and a new one (0: none) */
static DWORD dl_switch(void)
{
    HKEY k;
    DWORD v = 0, type = 0, n = sizeof v;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\W98NV50\\nv50", 0, KEY_READ, &k) != ERROR_SUCCESS) return 0;
    if (RegQueryValueExA(k, "BlendDither", NULL, &type, (BYTE *)&v, &n) != ERROR_SUCCESS || type != REG_DWORD) v = 0;
    RegCloseKey(k);
    return v;
}

static BOOL dl_set_switch(DWORD v)
{
    HKEY k;
    LONG r;
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, "Software\\W98NV50\\nv50", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) != ERROR_SUCCESS)
        return FALSE;
    r = v ? RegSetValueExA(k, "BlendDither", 0, REG_DWORD, (const BYTE *)&v, sizeof v) : RegDeleteValueA(k, "BlendDither");
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

static void dl_interface(int ver, DWORD had, BOOL old_way)
{
    static const char *const name[3] = { "DX5", "DX6", "DX7" };
    const char *dx = name[ver == 7 ? 2 : ver - 2];
    DWORD i, k, x, y, bad;
    char what[60];
    if (dl_picture(ver, 16, DL_LAYERS, TRUE, dl_img[0])) {
        wsprintfA(what, "%s%s", dx, had == 4 ? ", BlendDither 4 (not judged)" : "");
        dl_judge(dl_img[0], had != 4, what);
    }
    if (dl_picture(ver, 16, DL_NOTHING, 0, dl_img[0]) && dl_picture(ver, 16, DL_NOTHING, 1, dl_img[1])) {
        for (bad = 0, i = 0; i < DL_W * DL_H; i++) bad += dl_img[0][i] != dl_img[1][i];
        check(!bad, "dither: blended, %s: 16 layers of alpha 0 change nothing (%lu of %lu pixels changed)", dx, bad,
              (DWORD)(DL_W * DL_H));
    }
    for (k = 0; k <= DL_KINDS && dl_picture(ver, 16, DL_SWITCHES, k, dl_img[k]); k++) ;
    if (k > DL_KINDS) {
        DWORD first = 72, touched = 0;
        for (bad = 0, k = 0; k < 72; k++)
            for (y = k / 12 * 8; y < k / 12 * 8 + 8; y++)
                for (x = k % 12 * 8; x < k % 12 * 8 + 8; x++) {
                    DWORD p = dl_img[DL_KINDS][y * DL_W + x];
                    touched += p != dl_img[(dl_kind(k) + 1) % DL_KINDS][y * DL_W + x];    /* against the bare background */
                    if (p == dl_img[dl_kind(k)][y * DL_W + x]) continue;
                    if (!bad++) first = k;
                }
        check(!bad && touched > 72 * 32, "dither: blended, %s: 72 draws of 6 kinds in turn, each as with its kind alone (%lu of 4608 "
              "pixels not, the first in draw %lu of kind %lu, %lu drawn)", dx, bad, first, dl_kind(first % 72), touched);
    }
    if (dl_picture(ver, 32, DL_LAYERS, FALSE, dl_img[0]) && dl_picture(ver, 32, DL_LAYERS, TRUE, dl_img[1])) {
        for (bad = 0, i = 0; i < DL_W * DL_H; i++) bad += dl_img[0][i] != dl_img[1][i];
        check(!bad, "dither: blended, %s: X8R8G8B8: the same image with and without DITHERENABLE (%lu pixels differ)", dx, bad);
    }
    if (!old_way || had == 4) return;
    if (!dl_set_switch(4)) {
        check(FALSE, "dither: blended: BlendDither 4 in the registry");
        return;
    }
    if (dl_picture(ver, 16, DL_LAYERS, TRUE, dl_img[0])) {
        wsprintfA(what, "%s, BlendDither 4 (not judged)", dx);
        dl_judge(dl_img[0], FALSE, what);
    }
    check(dl_set_switch(had), "dither: blended: BlendDither put back to %lu", had);
}

static void dither_blend_tests(HMODULE ddraw, LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, BOOL old_way)
{
    DDCREATE create = (DDCREATE)GetProcAddress(ddraw, "DirectDrawCreate");
    LPDIRECTDRAW dd1 = NULL;
    DWORD had = dl_switch();
    say("dither: blended draws (SRCALPHA, INVSRCALPHA into R5G6B5, BlendDither %lu)", had);
    dl_dd = dd;
    dl_d3d = d3d;
    dl_interface(7, had, old_way);
    if (create && SUCCEEDED(create(NULL, &dd1, NULL))) {
        IDirectDraw_SetCooperativeLevel(dd1, NULL, DDSCL_NORMAL);
        IDirectDraw_QueryInterface(dd1, &IID_IDirectDraw4, (LPVOID *)&l_dd4);
        IDirectDraw_QueryInterface(dd1, &IID_IDirect3D2, (LPVOID *)&l_d3d2);
        if (l_dd4) IDirectDraw4_QueryInterface(l_dd4, &IID_IDirect3D3, (LPVOID *)&l_d3d3);
    }
    if (l_dd4 && l_d3d3) dl_interface(3, had, old_way);
    else check(FALSE, "dither: blended: IDirect3D3");
    if (l_dd4 && l_d3d2) dl_interface(2, had, old_way);
    else say("SKIP dither: blended, DX5: no IDirect3D2");
    if (l_d3d2) IDirect3D2_Release(l_d3d2);
    if (l_d3d3) IDirect3D3_Release(l_d3d3);
    if (l_dd4) IDirectDraw4_Release(l_dd4);
    l_d3d2 = NULL;
    l_d3d3 = NULL;
    l_dd4 = NULL;
    if (dd1) IDirectDraw_Release(dd1);
}

/* d3dtest fs16: in 640x480x16 full screen, what the T&L HAL device lists
 * as texture formats, and whether a managed V8U8 texture can be made
 * (BumpEarth fails there and not on the 32-bit desktop) */
static HRESULT CALLBACK list_format(DDPIXELFORMAT *pf, VOID *ctx)
{
    (void)ctx;
    say("  format flags %08lx fourcc %08lx bits %lu masks %08lx %08lx %08lx %08lx", pf->dwFlags, pf->dwFourCC,
        pf->dwRGBBitCount, pf->dwRBitMask, pf->dwGBitMask, pf->dwBBitMask, pf->dwRGBAlphaBitMask);
    return DDENUMRET_OK;
}

static void probe_fs16(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    HWND wnd = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "d3dtest", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
                               NULL, NULL);
    DDSURFACEDESC2 sd;
    LPDIRECTDRAWSURFACE7 prim = NULL, back = NULL, t = NULL;
    LPDIRECT3DDEVICE7 dev = NULL;
    DDSCAPS2 caps;
    HRESULT hr;
    hr = IDirectDraw7_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    say("fs16: SetCooperativeLevel %08lx", hr);
    hr = IDirectDraw7_SetDisplayMode(dd, 640, 480, 16, 0, 0);
    say("fs16: SetDisplayMode 640x480x16 %08lx", hr);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
    sd.dwBackBufferCount = 1;
    hr = IDirectDraw7_CreateSurface(dd, &sd, &prim, NULL);
    say("fs16: flip chain %08lx", hr);
    if (prim) {
        ZeroMemory(&caps, sizeof caps);
        caps.dwCaps = DDSCAPS_BACKBUFFER;
        IDirectDrawSurface7_GetAttachedSurface(prim, &caps, &back);
    }
    if (back) hr = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DTnLHalDevice, back, &dev);
    say("fs16: T&L HAL device %08lx", hr);
    if (dev) {
        IDirect3DDevice7_EnumTextureFormats(dev, list_format, NULL);
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | DDSD_TEXTURESTAGE;
        sd.dwWidth = 512;
        sd.dwHeight = 256;
        sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
        sd.ddsCaps.dwCaps2 = DDSCAPS2_TEXTUREMANAGE;
        sd.ddpfPixelFormat.dwSize = sizeof sd.ddpfPixelFormat;
        sd.ddpfPixelFormat.dwFlags = DDPF_BUMPDUDV;
        sd.ddpfPixelFormat.dwBumpBitCount = 16;
        sd.ddpfPixelFormat.dwBumpDuBitMask = 0xFF;
        sd.ddpfPixelFormat.dwBumpDvBitMask = 0xFF00;
        hr = IDirectDraw7_CreateSurface(dd, &sd, &t, NULL);
        say("fs16: managed V8U8 512x256: %08lx", hr);
        if (t) IDirectDrawSurface7_Release(t);
        sd.ddsCaps.dwCaps2 = 0;
        sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY;
        t = NULL;
        hr = IDirectDraw7_CreateSurface(dd, &sd, &t, NULL);
        say("fs16: video-memory V8U8 512x256: %08lx", hr);
        if (t) IDirectDrawSurface7_Release(t);
        sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
        t = NULL;
        hr = IDirectDraw7_CreateSurface(dd, &sd, &t, NULL);
        say("fs16: system-memory V8U8 512x256: %08lx", hr);
        if (t) IDirectDrawSurface7_Release(t);
        IDirect3DDevice7_Release(dev);
    }
    if (back) IDirectDrawSurface7_Release(back);
    if (prim) IDirectDrawSurface7_Release(prim);
    IDirectDraw7_RestoreDisplayMode(dd);
    IDirectDraw7_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    DestroyWindow(wnd);
}


/* ------------------------------------------------------------- FSAA (T10) */

#define FS_BG 0x00204060
#define FS_FG 0x00E0A020
#define FS_RC 0x0040C040
#define FS_ANY 0xFFFFFFFF

static HANDLE fs_vxd = INVALID_HANDLE_VALUE;

static BOOL fs_io(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
    DWORD got = 0;
    if (fs_vxd == INVALID_HANDLE_VALUE) {
        struct nv50_info info;
        fs_vxd = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (fs_vxd == INVALID_HANDLE_VALUE) return FALSE;
        ZeroMemory(&info, sizeof info);
        if (!DeviceIoControl(fs_vxd, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &got, NULL) ||
            info.api_version != NV50CORE_API_VERSION) {
            check(FALSE, "fsaa: nv50core.vxd API %lu, d3dtest was built for %lu", (DWORD)info.api_version,
                  (DWORD)NV50CORE_API_VERSION);
            CloseHandle(fs_vxd);
            fs_vxd = INVALID_HANDLE_VALUE;
            return FALSE;
        }
    }
    return DeviceIoControl(fs_vxd, code, in, in_size, out, out_size, &got, NULL) && got == out_size;
}

static BOOL fs_set(DWORD level)
{
    struct nv50_settings s, got;
    if (!fs_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &s, sizeof s)) return FALSE;
    s.fsaa = level;
    return fs_io(NV50_IOCTL_SETTINGS_SET, &s, sizeof s, &got, sizeof got) && got.fsaa == level;
}

/* D3D's pixel centres are at integer coordinates: vertex (v) is at
 * (v + 1/2) in the hardware's pixel grid, which nv50_ms_tri_cover uses */
static DWORD fs_expect(int x, int y, DWORD N)
{
    s32 v[3][2];
    u32 k, c, out = 0;
    int edge;
    if (x >= 70 && x < 100 && y >= 70 && y < 110) return FS_RC;
    v[0][0] = 8 * 16 + 8;  v[0][1] = 8 * 16 + 8;
    v[1][0] = 56 * 16 + 8; v[1][1] = 8 * 16 + 8;
    v[2][0] = 8 * 16 + 8;  v[2][1] = 56 * 16 + 8;
    k = nv50_ms_tri_cover(N, v, (u32)x, (u32)y, &edge);
    if (edge) return FS_ANY;
    for (c = 0; c < 24; c += 8) {
        u32 b = (FS_BG >> c) & 0xFF, f = (FS_FG >> c) & 0xFF;
        out |= ((b * (N - k) + f * k + N / 2) / N) << c;
    }
    return out;
}

static DWORD fs_widen(DWORD p, DWORD bpp)
{
    DWORD r, g, b;
    if (bpp == 32) return p & 0x00FFFFFF;
    r = (p >> 11) & 31; g = (p >> 5) & 63; b = p & 31;
    return (r << 19 | (r >> 2) << 16) | (g << 10 | (g >> 4) << 8) | (b << 3 | b >> 2);
}

static int fs_diff(DWORD a, DWORD b)
{
    int d = 0, s;
    for (s = 0; s < 24; s += 8) {
        int x = (int)((a >> s) & 0xFF) - (int)((b >> s) & 0xFF);
        if (x < 0) x = -x;
        if (x > d) d = x;
    }
    return d;
}

static TLV fs_v(float x, float y, DWORD c)
{
    TLV v;
    v.x = x; v.y = y; v.z = 0.5f; v.rhw = 1.0f; v.c = c; v.s = 0;
    return v;
}

static void fs_scene(LPDIRECT3DDEVICE7 d)
{
    TLV t[3], r[4];
    IDirect3DDevice7_Clear(d, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, FS_BG, 1.0f, 0);
    if (FAILED(IDirect3DDevice7_BeginScene(d))) return;
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT);
    t[0] = fs_v(8, 8, FS_FG); t[1] = fs_v(56, 8, FS_FG); t[2] = fs_v(8, 56, FS_FG);
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLELIST, TLV_FVF, t, 3, 0);
    /* edges on pixel boundaries (integer D3D coordinates are pixel centres): v - 1/2 */
    r[0] = fs_v(69.5f, 69.5f, FS_RC); r[1] = fs_v(99.5f, 69.5f, FS_RC);
    r[2] = fs_v(69.5f, 109.5f, FS_RC); r[3] = fs_v(99.5f, 109.5f, FS_RC);
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLESTRIP, TLV_FVF, r, 4, 0);
    IDirect3DDevice7_EndScene(d);
}

/* the front buffer's w x h corner against fs_expect (N) or the two
 * colours (binary); the white 10x10 block at (110, 20) when `block` */
static BOOL fs_compare(LPDIRECTDRAWSURFACE7 prim, DWORD bpp, int w, int h, DWORD N, BOOL binary, BOOL block,
                       const char *what)
{
    DDSURFACEDESC2 sd;
    int x, y, bad = 0, bx = 0, by = 0, aa = 0, judged = 0, lost = 0, tol = (bpp == 16 ? 8 : 2) + (N == 8 ? 1 : 0);
    DWORD got0 = 0, want0 = 0;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface7_Lock(prim, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        check(FALSE, "%s: Lock of the primary", what);
        return FALSE;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            DWORD got = fs_widen(pixel(&sd, bpp, (DWORD)x, (DWORD)y), bpp), want;
            int ok;
            if (block && x >= 110 && x < 120 && y >= 20 && y < 30) {
                if (fs_diff(got, 0xFFFFFF) > tol) lost++;
                continue;
            }
            if (binary) {
                want = fs_expect(x, y, 1);
                ok = fs_diff(got, FS_BG) <= tol || fs_diff(got, FS_FG) <= tol || fs_diff(got, FS_RC) <= tol;
                if (ok && want != FS_ANY && fs_diff(got, want) > tol) ok = 0;
            } else {
                want = fs_expect(x, y, N);
                if (want == FS_ANY) continue;
                ok = fs_diff(got, want) <= tol;
                if (want != FS_BG && want != FS_FG && want != FS_RC) {
                    judged++;
                    if (fs_diff(got, FS_BG) > tol && fs_diff(got, FS_FG) > tol) aa++;
                }
            }
            if (!ok) {
                if (!bad) { bx = x; by = y; got0 = got; want0 = want; }
                if (bad < 6) say("     %s: %d,%d is %06lx, want %06lx", what, x, y, got, want);
                bad++;
            }
        }
    IDirectDrawSurface7_Unlock(prim, NULL);
    if (binary)
        check(bad == 0, "%s: binary edges: %d pixels neither colour (first %d,%d: %06lx)", what, bad, bx, by, got0);
    else
        check(bad == 0, "%s: %d pixels off (first %d,%d: %06lx, want %06lx); %d of %d edge pixels blended", what, bad,
              bx, by, got0, want0, aa, judged);
    if (block) check(lost == 0, "%s: the pixels written through Lock survive the next draw: %d of 100 lost", what, lost);
    return bad == 0;
}

/* Transparency antialiasing on the DX7 chain (docs/history/plans/transparency-aa-plan.md
 * TA2): the switch on (NV50_FLAG_TAA) at the forced level, a ladder of 16
 * cells of flat diffuse alpha k x 17 under GREATEREQUAL 0x80, blending
 * off, each pixel the mix of the samples nv50_ms_a2c_mask covers (the
 * test replaced, of the alpha nv50_taa_sharp_alpha8 gives, or of the
 * plain alpha with TaaVariant 2), the switch put back */
static DWORD fs_taa_variant(void)
{
    HKEY k;
    DWORD v = 0, type = 0, n = sizeof v;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\W98NV50\\nv50", 0, KEY_READ, &k) != ERROR_SUCCESS) return 0;
    if (RegQueryValueExA(k, "TaaVariant", NULL, &type, (BYTE *)&v, &n) != ERROR_SUCCESS || type != REG_DWORD) v = 0;
    RegCloseKey(k);
    return v;
}

static void fs_taa(LPDIRECTDRAWSURFACE7 prim, LPDIRECT3DDEVICE7 dev, DWORD bpp, DWORD N, const char *what)
{
    struct nv50_settings s, got, was;
    DDSURFACEDESC2 sd;
    TLV r[4];
    int k, x, y, bad = 0, bx = 0, by = 0, tol = (bpp == 16 ? 8 : 2) + (N == 8 ? 1 : 0);
    DWORD v = fs_taa_variant(), got0 = 0, want0 = 0;
    BOOL sharp = !NV50_TAA_VARIANT_IS_REPLACE(v);
    if (!fs_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &was, sizeof was)) {
        check(FALSE, "%s, transparency antialiasing: SETTINGS_GET", what);
        return;
    }
    s = was;
    s.flags |= NV50_FLAG_TAA;
    if (!fs_io(NV50_IOCTL_SETTINGS_SET, &s, sizeof s, &got, sizeof got) || !(got.flags & NV50_FLAG_TAA)) {
        check(FALSE, "%s, transparency antialiasing: SETTINGS_SET with the switch on", what);
        return;
    }
    Sleep(300);                         /* the HAL reads the settings at most every 250 ms */
    IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, FS_BG, 1.0f, 0);
    if (SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
        base_state(dev);
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT);
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHATESTENABLE, TRUE);
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHAFUNC, D3DCMP_GREATEREQUAL);
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHAREF, 0x80);
        for (k = 0; k < 16; k++) {
            DWORD c = (DWORD)(k * 17) << 24 | FS_FG;
            float x0 = 16.0f * k - 0.5f;
            r[0] = fs_v(x0, 199.5f, c); r[1] = fs_v(x0 + 16.0f, 199.5f, c);
            r[2] = fs_v(x0, 215.5f, c); r[3] = fs_v(x0 + 16.0f, 215.5f, c);
            IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, TLV_FVF, r, 4, 0);
        }
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHATESTENABLE, FALSE);
        IDirect3DDevice7_EndScene(dev);
    }
    IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface7_Lock(prim, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        check(FALSE, "%s, transparency antialiasing: Lock of the primary", what);
    } else {
        for (y = 200; y < 216; y++)
            for (x = 0; x < 256; x++) {
                DWORD a = (DWORD)(x / 16) * 17, n = 0, c, want = 0, got1 = fs_widen(pixel(&sd, bpp, (DWORD)x, (DWORD)y), bpp), m;
                /* a flat alpha: fwidth 0, and no sharpened alpha at half-way */
                if (sharp) a = nv50_taa_sharp_alpha8(a, 0x80, nv50_taa_sharp_width(v), 0, NULL);
                m = nv50_ms_a2c_mask(N, a, (u32)x, (u32)y);
                while (m) { n += m & 1; m >>= 1; }
                for (c = 0; c < 24; c += 8) {
                    DWORD b = (FS_BG >> c) & 0xFF, f = (FS_FG >> c) & 0xFF;
                    want |= ((b * (N - n) + f * n + N / 2) / N) << c;
                }
                if (fs_diff(got1, want) > tol) {
                    if (!bad) { bx = x; by = y; got0 = got1; want0 = want; }
                    bad++;
                }
            }
        IDirectDrawSurface7_Unlock(prim, NULL);
        check(bad == 0, "%s, transparency antialiasing (the switch on, TaaVariant %lx: the test %s): a ladder of diffuse "
              "alpha k x 17 under GREATEREQUAL 0x80: %d of 4096 pixels off (first %d,%d: %06lx, want %06lx)", what, v,
              sharp ? "replaced, the alpha sharpened" : "replaced, the alpha plain", bad, bx, by, got0, want0);
    }
    if (!fs_io(NV50_IOCTL_SETTINGS_SET, &was, sizeof was, &got, sizeof got))
        check(FALSE, "%s, transparency antialiasing: the switch put back", what);
}

/* the layers of dither_blend_tests on the chain at 16 bpp: every sample of
 * a pixel carries the same dither, so the resolve keeps it */
static void fs_blend(LPDIRECTDRAWSURFACE7 prim, LPDIRECT3DDEVICE7 dev, const char *what)
{
    DDSURFACEDESC2 sd;
    char w2[128];
    DWORD x, y, had = dl_switch();
    IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, FS_BG, 1.0f, 0);
    if (FAILED(IDirect3DDevice7_BeginScene(dev))) return;
    dl_scene = DL_LAYERS;
    dl_arg = TRUE;
    dl_scene7(dev);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DITHERENABLE, FALSE);
    IDirect3DDevice7_EndScene(dev);
    IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface7_Lock(prim, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        check(FALSE, "%s, blended layers: Lock of the primary", what);
        return;
    }
    for (y = 0; y < DL_H; y++)
        for (x = 0; x < DL_W; x++) dl_img[0][y * DL_W + x] = pixel(&sd, 16, x, y) & 0xFFFF;
    IDirectDrawSurface7_Unlock(prim, NULL);
    wsprintfA(w2, "%s%s", what, had == 4 ? ", BlendDither 4 (not judged)" : "");
    dl_judge(dl_img[0], had != 4, w2);
}

static void fs_level(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, DWORD bpp, DWORD level)
{
    DDSURFACEDESC2 sd;
    DDPIXELFORMAT zpf;
    DDSCAPS2 caps;
    LPDIRECTDRAWSURFACE7 prim = NULL, back = NULL, z;
    LPDIRECT3DDEVICE7 dev = NULL;
    HRESULT hr;
    char what[80], w2[96];
    DWORD N = level ? level : 1;
    wsprintfA(what, "fsaa forced %s", level ? (level == 2 ? "2x" : level == 4 ? "4x" : "8x") : "app (1x)");
    if (!fs_set(level)) {
        check(FALSE, "%s: SETTINGS_SET fsaa", what);
        return;
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
    sd.dwBackBufferCount = 1;
    hr = IDirectDraw7_CreateSurface(dd, &sd, &prim, NULL);
    check(SUCCEEDED(hr), "%s: flip chain with one back buffer (%08lx)", what, hr);
    if (!prim) return;
    ZeroMemory(&caps, sizeof caps);
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    IDirectDrawSurface7_GetAttachedSurface(prim, &caps, &back);
    ZeroMemory(&zpf, sizeof zpf);
    zpf.dwSize = sizeof zpf;
    zpf.dwFlags = DDPF_ZBUFFER;
    zpf.dwZBufferBitDepth = 16;
    zpf.dwZBitMask = 0xFFFF;
    z = back ? surface(dd, 640, 480, DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY, &zpf, &hr) : NULL;
    if (z && back) IDirectDrawSurface7_AddAttachedSurface(back, z);
    if (back) hr = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DTnLHalDevice, back, &dev);
    check(dev != NULL, "%s: T&L HAL device on the back buffer, Z16 attached (%08lx)", what, hr);
    if (dev) {
        fs_scene(dev);
        IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT);
        fs_compare(prim, bpp, 128, 128, N, level == 0, FALSE, what);
        if (level) {
            /* a Lock of the back buffer between two draws (a game's HUD) */
            wsprintfA(w2, "%s, Lock of the back buffer between draws", what);
            fs_scene(dev);
            ZeroMemory(&sd, sizeof sd);
            sd.dwSize = sizeof sd;
            hr = IDirectDrawSurface7_Lock(back, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
            check(SUCCEEDED(hr), "%s: Lock of the back buffer (%08lx)", what, hr);
            if (SUCCEEDED(hr)) {
                int x, y;
                for (y = 20; y < 30; y++)
                    for (x = 110; x < 120; x++) {
                        BYTE *p = (BYTE *)sd.lpSurface + y * sd.lPitch + x * (bpp / 8);
                        if (bpp == 16) *(WORD *)p = 0xFFFF; else *(DWORD *)p = 0x00FFFFFF;
                    }
                IDirectDrawSurface7_Unlock(back, NULL);
                if (SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
                    TLV t[3];
                    t[0] = fs_v(300, 300, FS_FG); t[1] = fs_v(380, 300, FS_FG); t[2] = fs_v(300, 380, FS_FG);
                    IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, TLV_FVF, t, 3, 0);
                    IDirect3DDevice7_EndScene(dev);
                }
                IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT);
                fs_compare(prim, bpp, 128, 128, N, FALSE, TRUE, w2);
            }
        }
        if (level == 4) fs_taa(prim, dev, bpp, N, what);
        if (level == 4 && bpp == 16) fs_blend(prim, dev, what);
        IDirect3DDevice7_Release(dev);
    }
    if (z) IDirectDrawSurface7_Release(z);
    if (back) IDirectDrawSurface7_Release(back);
    IDirectDrawSurface7_Release(prim);
}

static void fsaa_tests(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    HWND wnd = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "d3dtest", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
                               NULL, NULL);
    struct nv50_settings saved, got;
    static const DWORD lv[4] = { 0, 2, 4, 8 };
    DWORD bpp = 32;
    HRESULT hr;
    int i;
    if (!fs_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &saved, sizeof saved)) {
        check(FALSE, "fsaa: SETTINGS_GET through nv50core.vxd (error %lu)", GetLastError());
        DestroyWindow(wnd);
        return;
    }
    say("fsaa: settings found: fsaa %lu (gen %lu); put back at the end", (DWORD)saved.fsaa, (DWORD)saved.gen);
    hr = IDirectDraw7_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    check(SUCCEEDED(hr), "fsaa: SetCooperativeLevel exclusive (%08lx)", hr);
    hr = IDirectDraw7_SetDisplayMode(dd, 640, 480, 32, 0, 0);
    if (FAILED(hr)) {
        bpp = 16;
        hr = IDirectDraw7_SetDisplayMode(dd, 640, 480, 16, 0, 0);
    }
    check(SUCCEEDED(hr), "fsaa: SetDisplayMode 640x480x%lu (%08lx)", bpp, hr);
    if (SUCCEEDED(hr))
        for (i = 0; i < 4; i++) fs_level(dd, d3d, bpp, lv[i]);
    /* 4x once more at 16 bpp (transparency antialiasing's ladder on R5G6B5,
     * and blended layers under the dither) */
    if (bpp == 32) {
        hr = IDirectDraw7_SetDisplayMode(dd, 640, 480, 16, 0, 0);
        check(SUCCEEDED(hr), "fsaa: SetDisplayMode 640x480x16 (%08lx)", hr);
        if (SUCCEEDED(hr)) fs_level(dd, d3d, 16, 4);
    }
    if (fs_io(NV50_IOCTL_SETTINGS_SET, &saved, sizeof saved, &got, sizeof got))
        say("fsaa: settings put back: fsaa %lu", (DWORD)got.fsaa);
    else
        check(FALSE, "fsaa: putting the settings back (SETTINGS_SET)");
    IDirectDraw7_RestoreDisplayMode(dd);
    IDirectDraw7_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    DestroyWindow(wnd);
}

/* ------------------------------------------- backfill (`d3dtest backfill`) */

/* Colour fills (DDBLT_COLORFILL) onto the back buffer of a DX7 flip chain
 * that Direct3D draws into: the Driver demo clears its back buffer so
 * every frame (docs/software.md "Driver demo"), and the HAL fills the
 * buffer's shadow (hal32/design.md section 13). Each frame is flipped and
 * the front read back: a whole fill under a triangle with a fill of part
 * of it drawn after the triangle, a fill of part of the CPU's writes of a
 * Lock under a triangle, a whole fill alone, and a Lock of the back
 * buffer after a fill. Then the Locks, which go to the shadow too: a Lock
 * that reads what was drawn and writes, under a second triangle, and two
 * Locks of parts open at once with DDFLIP_NOVSYNC, over many flips. */
#define BF_C1 0x00103050
#define BF_C2 0x00C03060
#define BF_WH 0x00FFFFFF

static DWORD bf_pack(DWORD c, DWORD bpp)
{
    if (bpp == 32) return c;
    return ((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31);
}

static void bf_fill(LPDIRECTDRAWSURFACE7 s, const RECT *r, DWORD c, DWORD bpp, const char *what)
{
    DDBLTFX fx;
    HRESULT hr;
    ZeroMemory(&fx, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = bf_pack(c, bpp);
    hr = IDirectDrawSurface7_Blt(s, (RECT *)r, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    check(SUCCEEDED(hr), "%s: Blt COLORFILL %06lx onto the back buffer%s (%08lx)", what, c, r ? " (part of it)" : "", hr);
}

static void bf_tri(LPDIRECT3DDEVICE7 d, float x, float y)
{
    TLV t[3];
    if (FAILED(IDirect3DDevice7_BeginScene(d))) return;
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT);
    t[0] = fs_v(x, y, FS_FG); t[1] = fs_v(x + 48, y, FS_FG); t[2] = fs_v(x, y + 48, FS_FG);
    IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLELIST, TLV_FVF, t, 3, 0);
    IDirect3DDevice7_EndScene(d);
}

/* n points of `s` against their colours */
static void bf_check(LPDIRECTDRAWSURFACE7 s, DWORD bpp, const int (*pt)[2], const DWORD *want, int n, const char *what)
{
    DDSURFACEDESC2 sd;
    int i, bad = 0, tol = bpp == 16 ? 8 : 0;
    char m[160];
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface7_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        check(FALSE, "%s: Lock for the read-back", what);
        return;
    }
    m[0] = 0;
    for (i = 0; i < n; i++) {
        DWORD got = fs_widen(pixel(&sd, bpp, (DWORD)pt[i][0], (DWORD)pt[i][1]), bpp);
        if (fs_diff(got, want[i]) > tol) {
            if (!bad) wsprintfA(m, " (first at %d,%d: %06lx, want %06lx)", pt[i][0], pt[i][1], got, want[i]);
            bad++;
        }
    }
    IDirectDrawSurface7_Unlock(s, NULL);
    check(bad == 0, "%s: %d of %d points off%s", what, bad, n, m);
}

static void bf_block(const DDSURFACEDESC2 *sd, DWORD bpp, int x, int y, DWORD c)
{
    int i, j;
    for (j = 0; j < 8; j++)
        for (i = 0; i < 8; i++) {
            BYTE *p = (BYTE *)sd->lpSurface + (y + j) * sd->lPitch + (x + i) * (bpp / 8);
            if (bpp == 16) *(WORD *)p = (WORD)bf_pack(c, bpp);
            else *(DWORD *)p = c;
        }
}

static void bf_locks(LPDIRECTDRAWSURFACE7 prim, LPDIRECTDRAWSURFACE7 back, LPDIRECT3DDEVICE7 dev, DWORD bpp)
{
    static const int p5[5][2] = { { 104, 104 }, { 12, 12 }, { 204, 14 }, { 300, 300 }, { 639, 479 } };
    static const int p6[4][2] = { { 304, 304 }, { 104, 404 }, { 12, 12 }, { 500, 470 } };
    DWORD w5[5], w6[4], got;
    DDSURFACEDESC2 sd, s2;
    RECT ra, rb;
    HRESULT hr;
    char what[64];
    int i, bad = 0, failed = 0, tol = bpp == 16 ? 8 : 0;
    /* 5: the CPU sees the fill and the triangle, writes two blocks, a second triangle is drawn over one */
    wsprintfA(what, "backfill %lu bpp, a Lock that reads and writes", bpp);
    bf_fill(back, NULL, BF_C1, bpp, what);
    bf_tri(dev, 8, 8);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    hr = IDirectDrawSurface7_Lock(back, NULL, &sd, DDLOCK_WAIT, NULL);
    check(SUCCEEDED(hr), "%s: Lock (%08lx)", what, hr);
    if (SUCCEEDED(hr)) {
        got = fs_widen(pixel(&sd, bpp, 12, 12), bpp);
        check(fs_diff(got, FS_FG) <= tol, "%s: the CPU reads the triangle (%06lx)", what, got);
        got = fs_widen(pixel(&sd, bpp, 639, 479), bpp);
        check(fs_diff(got, BF_C1) <= tol, "%s: the CPU reads the fill in the last pixel (%06lx)", what, got);
        bf_block(&sd, bpp, 100, 100, BF_C2);
        bf_block(&sd, bpp, 200, 10, BF_C2);
        IDirectDrawSurface7_Unlock(back, NULL);
    }
    bf_tri(dev, 200, 10);
    IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT);
    w5[0] = BF_C2; w5[1] = FS_FG; w5[2] = FS_FG; w5[3] = BF_C1; w5[4] = BF_C1;
    bf_check(prim, bpp, p5, w5, 5, what);
    /* 6: the Driver demo's intro: a fill and Locks a frame, flips that wait for nothing */
    wsprintfA(what, "backfill %lu bpp, 60 frames of a fill and two Locks", bpp);
    for (i = 0; i < 60; i++) {
        DDBLTFX fx;
        DWORD c = i & 1 ? BF_C1 : BF_C2;
        ZeroMemory(&fx, sizeof fx);
        fx.dwSize = sizeof fx;
        fx.dwFillColor = bf_pack(c, bpp);
        IDirectDrawSurface7_Blt(back, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
        SetRect(&ra, 300, 300, 320, 320);
        SetRect(&rb, 100, 400, 120, 420);
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        s2 = sd;
        if (FAILED(IDirectDrawSurface7_Lock(back, &ra, &sd, DDLOCK_WAIT, NULL))) { failed++; break; }
        if (FAILED(IDirectDrawSurface7_Lock(back, &rb, &s2, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) failed++;
        else bf_block(&s2, bpp, 0, 0, BF_WH);
        bf_block(&sd, bpp, 0, 0, FS_FG);
        if (!failed) IDirectDrawSurface7_Unlock(back, &rb);
        IDirectDrawSurface7_Unlock(back, &ra);
        if (FAILED(IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT | DDFLIP_NOVSYNC))) failed++;
        w6[0] = FS_FG; w6[1] = BF_WH; w6[2] = w6[3] = c;
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        if (FAILED(IDirectDrawSurface7_Lock(prim, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) { failed++; break; }
        for (got = 0; got < 4; got++)
            if (fs_diff(fs_widen(pixel(&sd, bpp, (DWORD)p6[got][0], (DWORD)p6[got][1]), bpp), w6[got]) > tol) bad++;
        IDirectDrawSurface7_Unlock(prim, NULL);
    }
    check(!failed && !bad, "%s: %d of 240 points off, %d calls failed", what, bad, failed);
}

static void bf_chain(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, DWORD bpp)
{
    static const int p1[5][2] = { { 100, 100 }, { 12, 12 }, { 25, 12 }, { 210, 210 }, { 300, 300 } };
    static const int p2[7][2] = { { 112, 25 }, { 117, 25 }, { 122, 25 }, { 200, 100 }, { 305, 305 }, { 304, 354 }, { 12, 12 } };
    static const int p3[3][2] = { { 100, 100 }, { 112, 25 }, { 304, 354 } };
    static const int p4[2][2] = { { 100, 100 }, { 420, 420 } };
    DWORD w1[5], w2[7], w3[3], w4[2];
    DDSURFACEDESC2 sd;
    DDSCAPS2 caps;
    LPDIRECTDRAWSURFACE7 prim = NULL, back = NULL;
    LPDIRECT3DDEVICE7 dev = NULL;
    RECT r;
    HRESULT hr;
    char what[64];
    int i;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
    sd.dwBackBufferCount = 1;
    hr = IDirectDraw7_CreateSurface(dd, &sd, &prim, NULL);
    check(SUCCEEDED(hr), "backfill %lu bpp: flip chain with one back buffer (%08lx)", bpp, hr);
    if (!prim) return;
    ZeroMemory(&caps, sizeof caps);
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    IDirectDrawSurface7_GetAttachedSurface(prim, &caps, &back);
    if (back) hr = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, back, &dev);
    check(dev != NULL, "backfill %lu bpp: HAL device on the back buffer (%08lx)", bpp, hr);
    if (dev) {
        /* 1: the whole back buffer filled, a triangle, a fill of part of it over the triangle, one elsewhere */
        wsprintfA(what, "backfill %lu bpp, frame 1", bpp);
        bf_fill(back, NULL, BF_C1, bpp, what);
        bf_tri(dev, 8, 8);
        SetRect(&r, 20, 10, 40, 20);
        bf_fill(back, &r, BF_C2, bpp, what);
        SetRect(&r, 200, 200, 260, 240);
        bf_fill(back, &r, BF_C2, bpp, what);
        IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT);
        w1[0] = BF_C1; w1[1] = FS_FG; w1[2] = BF_C2; w1[3] = BF_C2; w1[4] = BF_C1;
        bf_check(prim, bpp, p1, w1, 5, what);
        /* 2: the other buffer (black since the chain was made): the CPU's white blocks, a fill over half of one, a triangle */
        wsprintfA(what, "backfill %lu bpp, frame 2", bpp);
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        hr = IDirectDrawSurface7_Lock(back, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
        check(SUCCEEDED(hr), "%s: Lock of the back buffer (%08lx)", what, hr);
        if (SUCCEEDED(hr)) {
            int x, y;
            for (y = 20; y < 30; y++)
                for (x = 110; x < 120; x++) {
                    BYTE *p = (BYTE *)sd.lpSurface + y * sd.lPitch + x * (bpp / 8);
                    BYTE *q = (BYTE *)sd.lpSurface + (y + 280) * sd.lPitch + (x + 190) * (bpp / 8);
                    if (bpp == 16) *(WORD *)p = *(WORD *)q = 0xFFFF;
                    else *(DWORD *)p = *(DWORD *)q = BF_WH;
                }
            IDirectDrawSurface7_Unlock(back, NULL);
        }
        SetRect(&r, 115, 20, 125, 30);
        bf_fill(back, &r, BF_C2, bpp, what);
        bf_tri(dev, 300, 350);
        IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT);
        w2[0] = BF_WH; w2[1] = BF_C2; w2[2] = BF_C2; w2[3] = 0; w2[4] = BF_WH; w2[5] = FS_FG; w2[6] = 0;
        bf_check(prim, bpp, p2, w2, 7, what);
        /* 3: frame 1's buffer filled whole, nothing drawn */
        wsprintfA(what, "backfill %lu bpp, frame 3", bpp);
        bf_fill(back, NULL, BF_C1, bpp, what);
        IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT);
        for (i = 0; i < 3; i++) w3[i] = BF_C1;
        bf_check(prim, bpp, p3, w3, 3, what);
        /* 4: a Lock of the back buffer after a whole fill and a fill of part of it */
        wsprintfA(what, "backfill %lu bpp, a Lock after the fills", bpp);
        bf_fill(back, NULL, BF_C2, bpp, what);
        SetRect(&r, 400, 400, 440, 440);
        bf_fill(back, &r, BF_C1, bpp, what);
        w4[0] = BF_C2; w4[1] = BF_C1;
        bf_check(back, bpp, p4, w4, 2, what);
        bf_locks(prim, back, dev, bpp);
        IDirect3DDevice7_Release(dev);
    }
    if (back) IDirectDrawSurface7_Release(back);
    IDirectDrawSurface7_Release(prim);
}

static void backfill_tests(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    HWND wnd = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "d3dtest", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
                               NULL, NULL);
    static const DWORD bpps[2] = { 32, 16 };
    HRESULT hr;
    int i;
    hr = IDirectDraw7_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    check(SUCCEEDED(hr), "backfill: SetCooperativeLevel exclusive (%08lx)", hr);
    for (i = 0; i < 2; i++) {
        hr = IDirectDraw7_SetDisplayMode(dd, 640, 480, bpps[i], 0, 0);
        check(SUCCEEDED(hr), "backfill: SetDisplayMode 640x480x%lu (%08lx)", bpps[i], hr);
        if (SUCCEEDED(hr)) bf_chain(dd, d3d, bpps[i]);
    }
    IDirectDraw7_RestoreDisplayMode(dd);
    IDirectDraw7_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    DestroyWindow(wnd);
}

/* ------------------------------------------- entries (`d3dtest entries`) */

/* The calls that might reach the HAL entries no game or test program was
 * seen to call (docs/history/plans/seh-plan.md section 13 item 10):
 * GetDriverState (IDirect3DDevice7::GetInfo), SetRenderTarget, Clear, Clear2
 * (the DX7, DX6, DX5 and DX3 interfaces' clears and target changes). Each
 * clear is read back, so a clear that reaches an entry which draws nothing
 * fails. Beside `haltest fault arm N 1` the same calls show the fault answers. */
#define E_W 32
#define E_H 32

static DWORD e_read4(LPDIRECTDRAWSURFACE4 s)
{
    DDSURFACEDESC2 sd;
    DWORD v = 0xDEADBEEF;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (SUCCEEDED(IDirectDrawSurface4_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        v = l_pixel(&sd, 5, 7);
        IDirectDrawSurface4_Unlock(s, NULL);
    }
    return v;
}

static DWORD e_read7(LPDIRECTDRAWSURFACE7 s)
{
    DDSURFACEDESC2 sd;
    DWORD v = 0xDEADBEEF;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (SUCCEEDED(IDirectDrawSurface7_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        v = pixel(&sd, 32, 5, 7) & 0xFFFFFF;
        IDirectDrawSurface7_Unlock(s, NULL);
    }
    return v;
}

static void e_fill4(LPDIRECTDRAWSURFACE4 s, DWORD c)
{
    DDBLTFX fx;
    ZeroMemory(&fx, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = c;
    IDirectDrawSurface4_Blt(s, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
}

static void e_clear_check(const char *what, HRESULT hr, DWORD got, DWORD want)
{
    check(SUCCEEDED(hr) && got == want, "entries: %s: %08lx, pixel %06lx (want %06lx)", what, hr, got, want);
}

static void e_material(D3DMATERIAL *m, DWORD rgb)
{
    ZeroMemory(m, sizeof *m);
    m->dwSize = sizeof *m;
    m->diffuse.r = (float)((rgb >> 16) & 0xFF) / 255.0f;
    m->diffuse.g = (float)((rgb >> 8) & 0xFF) / 255.0f;
    m->diffuse.b = (float)(rgb & 0xFF) / 255.0f;
    m->diffuse.a = 1.0f;
}

static void e_dx7(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, const DDPIXELFORMAT *p32)
{
    LPDIRECTDRAWSURFACE7 a, b = NULL;
    LPDIRECT3DDEVICE7 dev = NULL;
    BYTE info[256];
    D3DRECT r;
    HRESULT hr;
    DWORD id;
    r.x1 = 0; r.y1 = 0; r.x2 = E_W; r.y2 = E_H;
    if (!(a = surface(dd, E_W, E_H, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, p32, &hr)) ||
        !(b = surface(dd, E_W, E_H, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, p32, &hr)) ||
        FAILED(hr = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, a, &dev))) {
        check(FALSE, "entries: DX7 HAL device on a 32-bit target (%08lx)", hr);
        goto out;
    }
    for (id = 1; id <= 4; id++) {
        ZeroMemory(info, sizeof info);
        hr = IDirect3DDevice7_GetInfo(dev, id, info, sizeof info);
        say("entries: DX7 GetInfo(%lu): %08lx", id, hr);
    }
    hr = IDirect3DDevice7_Clear(dev, 1, &r, D3DCLEAR_TARGET, 0x00102030, 1.0f, 0);
    e_clear_check("DX7 Clear", hr, e_read7(a), 0x102030);
    hr = IDirect3DDevice7_SetRenderTarget(dev, b, 0);
    say("entries: DX7 SetRenderTarget: %08lx", hr);
    hr = IDirect3DDevice7_Clear(dev, 1, &r, D3DCLEAR_TARGET, 0x00405060, 1.0f, 0);
    e_clear_check("DX7 Clear after SetRenderTarget", hr, e_read7(b), 0x405060);
out:
    if (dev) IDirect3DDevice7_Release(dev);
    if (b) IDirectDrawSurface7_Release(b);
    if (a) IDirectDrawSurface7_Release(a);
}

static void e_dx6(const DDPIXELFORMAT *p32)
{
    LPDIRECTDRAWSURFACE4 a, b = NULL;
    LPDIRECT3DDEVICE3 dev = NULL;
    LPDIRECT3DVIEWPORT3 vp = NULL;
    LPDIRECT3DMATERIAL3 mat = NULL;
    D3DMATERIALHANDLE mh = 0;
    D3DMATERIAL m;
    D3DVIEWPORT2 v;
    D3DRECT r;
    HRESULT hr = E_FAIL;
    r.x1 = 0; r.y1 = 0; r.x2 = E_W; r.y2 = E_H;
    if (!(a = l_surface(E_W, E_H, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, p32)) ||
        !(b = l_surface(E_W, E_H, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, p32)) ||
        FAILED(hr = IDirect3D3_CreateDevice(l_d3d3, &IID_IDirect3DHALDevice, a, &dev, NULL)) ||
        FAILED(hr = IDirect3D3_CreateViewport(l_d3d3, &vp, NULL))) {
        check(FALSE, "entries: IDirect3DDevice3 on a 32-bit target (%08lx)", hr);
        goto out;
    }
    ZeroMemory(&v, sizeof v);
    v.dwSize = sizeof v;
    v.dwWidth = E_W;
    v.dwHeight = E_H;
    v.dvClipX = -1.0f;
    v.dvClipY = 1.0f;
    v.dvClipWidth = 2.0f;
    v.dvClipHeight = 2.0f;
    v.dvMaxZ = 1.0f;
    IDirect3DDevice3_AddViewport(dev, vp);
    IDirect3DViewport3_SetViewport2(vp, &v);
    IDirect3DDevice3_SetCurrentViewport(dev, vp);
    e_fill4(a, 0);
    hr = IDirect3DViewport3_Clear2(vp, 1, &r, D3DCLEAR_TARGET, 0x00112233, 1.0f, 0);
    e_clear_check("IDirect3DViewport3::Clear2", hr, e_read4(a), 0x112233);
    if (SUCCEEDED(IDirect3D3_CreateMaterial(l_d3d3, &mat, NULL))) {
        e_material(&m, 0x00FF00);
        IDirect3DMaterial3_SetMaterial(mat, &m);
        IDirect3DMaterial3_GetHandle(mat, dev, &mh);
        IDirect3DViewport3_SetBackground(vp, mh);
        e_fill4(a, 0);
        hr = IDirect3DViewport3_Clear(vp, 1, &r, D3DCLEAR_TARGET);
        e_clear_check("IDirect3DViewport3::Clear (background material)", hr, e_read4(a), 0x00FF00);
    }
    hr = IDirect3DDevice3_SetRenderTarget(dev, b, 0);
    say("entries: IDirect3DDevice3::SetRenderTarget: %08lx", hr);
    e_fill4(b, 0);
    hr = IDirect3DViewport3_Clear2(vp, 1, &r, D3DCLEAR_TARGET, 0x00445566, 1.0f, 0);
    e_clear_check("IDirect3DViewport3::Clear2 after SetRenderTarget", hr, e_read4(b), 0x445566);
out:
    if (vp) { if (dev) IDirect3DDevice3_DeleteViewport(dev, vp); IDirect3DViewport3_Release(vp); }
    if (mat) IDirect3DMaterial3_Release(mat);
    if (dev) IDirect3DDevice3_Release(dev);
    if (b) IDirectDrawSurface4_Release(b);
    if (a) IDirectDrawSurface4_Release(a);
}

static void e_dx5(const DDPIXELFORMAT *p32)
{
    LPDIRECTDRAWSURFACE4 a, b = NULL;
    LPDIRECTDRAWSURFACE a1 = NULL, b1 = NULL;
    LPDIRECT3DDEVICE2 dev = NULL;
    LPDIRECT3DVIEWPORT2 vp = NULL;
    LPDIRECT3DMATERIAL2 mat = NULL;
    D3DMATERIALHANDLE mh = 0;
    D3DMATERIAL m;
    D3DVIEWPORT2 v;
    D3DRECT r;
    HRESULT hr = E_FAIL;
    r.x1 = 0; r.y1 = 0; r.x2 = E_W; r.y2 = E_H;
    if (!(a = l_surface(E_W, E_H, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, p32)) ||
        !(b = l_surface(E_W, E_H, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, p32)) ||
        FAILED(hr = IDirectDrawSurface4_QueryInterface(a, &IID_IDirectDrawSurface, (LPVOID *)&a1)) ||
        FAILED(hr = IDirectDrawSurface4_QueryInterface(b, &IID_IDirectDrawSurface, (LPVOID *)&b1)) ||
        FAILED(hr = IDirect3D2_CreateDevice(l_d3d2, &IID_IDirect3DHALDevice, a1, &dev)) ||
        FAILED(hr = IDirect3D2_CreateViewport(l_d3d2, &vp, NULL)) ||
        FAILED(hr = IDirect3D2_CreateMaterial(l_d3d2, &mat, NULL))) {
        check(FALSE, "entries: IDirect3DDevice2 on a 32-bit target (%08lx)", hr);
        goto out;
    }
    ZeroMemory(&v, sizeof v);
    v.dwSize = sizeof v;
    v.dwWidth = E_W;
    v.dwHeight = E_H;
    v.dvClipX = -1.0f;
    v.dvClipY = 1.0f;
    v.dvClipWidth = 2.0f;
    v.dvClipHeight = 2.0f;
    v.dvMaxZ = 1.0f;
    IDirect3DDevice2_AddViewport(dev, vp);
    IDirect3DViewport2_SetViewport2(vp, &v);
    IDirect3DDevice2_SetCurrentViewport(dev, vp);
    e_material(&m, 0xFF0000);
    IDirect3DMaterial2_SetMaterial(mat, &m);
    IDirect3DMaterial2_GetHandle(mat, dev, &mh);
    IDirect3DViewport2_SetBackground(vp, mh);
    e_fill4(a, 0);
    hr = IDirect3DViewport2_Clear(vp, 1, &r, D3DCLEAR_TARGET);
    e_clear_check("IDirect3DViewport2::Clear (background material)", hr, e_read4(a), 0xFF0000);
    hr = IDirect3DDevice2_SetRenderTarget(dev, b1, 0);
    say("entries: IDirect3DDevice2::SetRenderTarget: %08lx", hr);
    e_fill4(b, 0);
    hr = IDirect3DViewport2_Clear(vp, 1, &r, D3DCLEAR_TARGET);
    e_clear_check("IDirect3DViewport2::Clear after SetRenderTarget", hr, e_read4(b), 0xFF0000);
out:
    if (vp) { if (dev) IDirect3DDevice2_DeleteViewport(dev, vp); IDirect3DViewport2_Release(vp); }
    if (mat) IDirect3DMaterial2_Release(mat);
    if (dev) IDirect3DDevice2_Release(dev);
    if (b1) IDirectDrawSurface_Release(b1);
    if (a1) IDirectDrawSurface_Release(a1);
    if (b) IDirectDrawSurface4_Release(b);
    if (a) IDirectDrawSurface4_Release(a);
}

/* DX3: the device is the surface's interface, the viewport's Clear takes
 * the background material */
static void e_dx3(LPDIRECTDRAW dd1, const DDPIXELFORMAT *p32)
{
    LPDIRECTDRAWSURFACE4 a;
    LPDIRECTDRAWSURFACE a1 = NULL;
    LPDIRECT3D d3d1 = NULL;
    LPDIRECT3DDEVICE dev = NULL;
    LPDIRECT3DVIEWPORT vp = NULL;
    LPDIRECT3DMATERIAL mat = NULL;
    D3DMATERIALHANDLE mh = 0;
    D3DMATERIAL m;
    D3DVIEWPORT v;
    D3DRECT r;
    HRESULT hr = E_FAIL;
    r.x1 = 0; r.y1 = 0; r.x2 = E_W; r.y2 = E_H;
    if (!(a = l_surface(E_W, E_H, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, p32)) ||
        FAILED(hr = IDirectDrawSurface4_QueryInterface(a, &IID_IDirectDrawSurface, (LPVOID *)&a1)) ||
        FAILED(hr = IDirectDraw_QueryInterface(dd1, &IID_IDirect3D, (LPVOID *)&d3d1)) ||
        FAILED(hr = IDirectDrawSurface_QueryInterface(a1, &IID_IDirect3DHALDevice, (LPVOID *)&dev)) ||
        FAILED(hr = IDirect3D_CreateViewport(d3d1, &vp, NULL)) ||
        FAILED(hr = IDirect3D_CreateMaterial(d3d1, &mat, NULL))) {
        check(FALSE, "entries: IDirect3DDevice (DX3) on a 32-bit target (%08lx)", hr);
        goto out;
    }
    ZeroMemory(&v, sizeof v);
    v.dwSize = sizeof v;
    v.dwWidth = E_W;
    v.dwHeight = E_H;
    v.dvScaleX = (float)E_W / 2.0f;
    v.dvScaleY = (float)E_H / 2.0f;
    v.dvMaxX = 1.0f;
    v.dvMaxY = 1.0f;
    v.dvMaxZ = 1.0f;
    IDirect3DDevice_AddViewport(dev, vp);
    hr = IDirect3DViewport_SetViewport(vp, &v);
    if (FAILED(hr)) say("entries: DX3 SetViewport %08lx", hr);
    e_material(&m, 0x0000FF);
    IDirect3DMaterial_SetMaterial(mat, &m);
    IDirect3DMaterial_GetHandle(mat, dev, &mh);
    IDirect3DViewport_SetBackground(vp, mh);
    e_fill4(a, 0);
    hr = IDirect3DViewport_Clear(vp, 1, &r, D3DCLEAR_TARGET);
    e_clear_check("IDirect3DViewport::Clear (DX3, background material)", hr, e_read4(a), 0x0000FF);
out:
    if (vp) { if (dev) IDirect3DDevice_DeleteViewport(dev, vp); IDirect3DViewport_Release(vp); }
    if (mat) IDirect3DMaterial_Release(mat);
    if (dev) IDirect3DDevice_Release(dev);
    if (d3d1) IDirect3D_Release(d3d1);
    if (a1) IDirectDrawSurface_Release(a1);
    if (a) IDirectDrawSurface4_Release(a);
}

static void entries_tests(HMODULE ddraw, LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    DDCREATE create = (DDCREATE)GetProcAddress(ddraw, "DirectDrawCreate");
    LPDIRECTDRAW dd1 = NULL;
    DDPIXELFORMAT p32;
    ZeroMemory(&p32, sizeof p32);
    p32.dwSize = sizeof p32;
    p32.dwFlags = DDPF_RGB;
    p32.dwRGBBitCount = 32;
    p32.dwRBitMask = 0xFF0000;
    p32.dwGBitMask = 0x00FF00;
    p32.dwBBitMask = 0x0000FF;
    say("entries (GetInfo, SetRenderTarget and the clears of the DX7, DX6, DX5 and DX3 interfaces)");
    e_dx7(dd, d3d, &p32);
    if (!create || FAILED(create(NULL, &dd1, NULL))) {
        check(FALSE, "entries: DirectDrawCreate");
        return;
    }
    IDirectDraw_SetCooperativeLevel(dd1, NULL, DDSCL_NORMAL);
    if (FAILED(IDirectDraw_QueryInterface(dd1, &IID_IDirectDraw4, (LPVOID *)&l_dd4))) l_dd4 = NULL;
    if (l_dd4 && FAILED(IDirectDraw4_QueryInterface(l_dd4, &IID_IDirect3D3, (LPVOID *)&l_d3d3))) l_d3d3 = NULL;
    if (FAILED(IDirectDraw_QueryInterface(dd1, &IID_IDirect3D2, (LPVOID *)&l_d3d2))) l_d3d2 = NULL;
    if (l_d3d3) e_dx6(&p32); else check(FALSE, "entries: no IDirect3D3");
    if (l_d3d2 && l_dd4) e_dx5(&p32); else check(FALSE, "entries: no IDirect3D2");
    if (l_dd4) e_dx3(dd1, &p32);
    if (l_d3d2) IDirect3D2_Release(l_d3d2);
    if (l_d3d3) IDirect3D3_Release(l_d3d3);
    if (l_dd4) IDirectDraw4_Release(l_dd4);
    l_d3d2 = NULL;
    l_d3d3 = NULL;
    l_dd4 = NULL;
    IDirectDraw_Release(dd1);
}

/* --------------------------------------- pal: 8-bit paletted textures */

/*
 * P8 textures (docs/history/plans/paletted.md 4.2; hal32/design.md 18): a texture
 * of 8-bit indices with a DirectDraw palette, drawn 1:1 with point
 * sampling and texel centres on pixel centres, read back and compared
 * pixel by pixel with the palette's entry of each index (exact into an
 * X8R8G8B8 target, within one 5- or 6-bit step into an R5G6B5 one).
 * Through IDirect3DDevice7, IDirect3DDevice3 and IDirect3DDevice2
 * (TEXTUREHANDLE), each into both targets: the texture, a palette
 * changed between two draws of one batch, another palette attached
 * between two draws, 32 textures on one palette changed between frames,
 * a Lock of a sub-rectangle, a system-to-video Blt and a 2D Blt between
 * P8 surfaces, a mip chain of one index a level, LINEAR filtering (the
 * entries' ramp, not the indices'), COLORKEYENABLE with a key index,
 * DDPCAPS_ALPHA palettes blended over a known colour, and a managed
 * texture. `d3dtest pal` runs these; `d3dtest palprobe` runs the same
 * calls with every judgement a note and every step said, so the HAL's
 * log shows what each call hands it (plan step S1). `d3dtest palanim`
 * times palette animation: 64 textures of 256x256 on one palette, 16
 * drawn each frame, the palette changed every frame against not.
 */
#define PW 160
#define PH 72

typedef struct {
    int ver;                            /* 7: IDirect3DDevice7, 3: IDirect3DDevice3, 2: IDirect3DDevice2 */
    DWORD bpp;                          /* the target's: 32 (X8R8G8B8) or 16 (R5G6B5) */
    LPDIRECT3DDEVICE7 d7;
    LPDIRECT3DDEVICE3 d3;
    LPDIRECT3DDEVICE2 d2;
    LPDIRECTDRAWSURFACE7 rt7;
    LPDIRECTDRAWSURFACE4 rt4;
    LPDIRECTDRAWSURFACE rt1;
    LPDIRECT3DVIEWPORT3 vp3;
    LPDIRECT3DVIEWPORT2 vp2;
} PDEV;

typedef struct {
    LPDIRECTDRAWSURFACE7 s7;
    LPDIRECTDRAWSURFACE4 s4;
    LPDIRECT3DTEXTURE2 t2;
    D3DTEXTUREHANDLE th;
    DWORD w, h, levels;
} PTEX;

static LPDIRECTDRAW7 p_dd7;
static LPDIRECT3D7 g_pd3d;
static BOOL p_probe;                    /* palprobe: notes, not checks */
static char p_tag[24];                  /* "DX7 32", "DX6 16", ... */
static DWORD p_img[PH][PW];             /* the target read back, X8R8G8B8 */

static void pcheck(BOOL ok, const char *fmt, ...)
{
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    if (p_probe) say("palprobe %s: %s %s", p_tag, ok ? "as a check: ok  " : "as a check: FAILS", buf);
    else check(ok, "pal %s: %s", p_tag, buf);
}

static void pstep(const char *fmt, ...)
{
    char buf[300];
    va_list ap;
    if (!p_probe) return;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    say("palprobe %s: step: %s", p_tag, buf);
}

/* entry i of palette set k: the red channel differs for every index of a set */
static PALETTEENTRY pe_of(DWORD k, DWORD i)
{
    PALETTEENTRY e;
    e.peRed = (BYTE)(i + k * 85);
    e.peGreen = (BYTE)(i * 7 + k * 50 + 3);
    e.peBlue = (BYTE)(255 - i + k * 30);
    e.peFlags = 0;
    return e;
}
static DWORD rgb_pe(PALETTEENTRY e) { return (DWORD)e.peRed << 16 | (DWORD)e.peGreen << 8 | e.peBlue; }
static DWORD rgb_of_set(DWORD k, DWORD i) { return rgb_pe(pe_of(k, i)); }

typedef BYTE (*PIDX)(DWORD l, DWORD x, DWORD y);
static BYTE idx_pattern(DWORD l, DWORD x, DWORD y) { (void)l; return (BYTE)(x * 5 + y * 67 + (x * y >> 4)); }
static BYTE idx_pattern2(DWORD l, DWORD x, DWORD y) { (void)l; return (BYTE)(255 - x * 3 - y * 11); }
static BYTE idx_pattern3(DWORD l, DWORD x, DWORD y) { (void)l; return (BYTE)((x ^ y) * 9 + 1); }
static BYTE idx_levels(DWORD l, DWORD x, DWORD y) { (void)x; (void)y; return (BYTE)(10 + l * 20); }

static void p_rs(PDEV *d, D3DRENDERSTATETYPE s, DWORD v)
{
    if (d->ver == 7) IDirect3DDevice7_SetRenderState(d->d7, s, v);
    else if (d->ver == 3) IDirect3DDevice3_SetRenderState(d->d3, s, v);
    else IDirect3DDevice2_SetRenderState(d->d2, s, v);
}

static void p_tss(PDEV *d, D3DTEXTURESTAGESTATETYPE s, DWORD v)
{
    if (d->ver == 7) IDirect3DDevice7_SetTextureStageState(d->d7, 0, s, v);
    else if (d->ver == 3) IDirect3DDevice3_SetTextureStageState(d->d3, 0, s, v);
}

/* point or linear sampling, with or without nearest mip levels; clamped */
static void p_filter(PDEV *d, BOOL linear, BOOL mip)
{
    if (d->ver == 2) {
        p_rs(d, D3DRENDERSTATE_TEXTUREMAG, linear ? D3DFILTER_LINEAR : D3DFILTER_NEAREST);
        p_rs(d, D3DRENDERSTATE_TEXTUREMIN, mip ? D3DFILTER_MIPNEAREST : linear ? D3DFILTER_LINEAR : D3DFILTER_NEAREST);
        p_rs(d, D3DRENDERSTATE_TEXTUREADDRESS, D3DTADDRESS_CLAMP);
        return;
    }
    p_tss(d, D3DTSS_MAGFILTER, linear ? D3DTFG_LINEAR : D3DTFG_POINT);
    p_tss(d, D3DTSS_MINFILTER, linear ? D3DTFN_LINEAR : D3DTFN_POINT);
    p_tss(d, D3DTSS_MIPFILTER, mip ? D3DTFP_POINT : D3DTFP_NONE);
    p_tss(d, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    p_tss(d, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
}

static void p_state(PDEV *d)
{
    p_rs(d, D3DRENDERSTATE_ZENABLE, FALSE);
    p_rs(d, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    p_rs(d, D3DRENDERSTATE_DITHERENABLE, FALSE);
    p_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    p_rs(d, D3DRENDERSTATE_COLORKEYENABLE, FALSE);
    if (d->ver == 7) IDirect3DDevice7_SetRenderState(d->d7, D3DRENDERSTATE_LIGHTING, FALSE);
    if (d->ver == 2) {
        p_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_COPY);    /* texture colour and alpha (legacy.h) */
    } else {
        p_tss(d, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        p_tss(d, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        p_tss(d, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        p_tss(d, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    }
    p_filter(d, FALSE, FALSE);
}

static void p_fill(PDEV *d, DWORD rgb)
{
    DDBLTFX fx;
    ZeroMemory(&fx, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = pack(rgb, d->bpp);
    if (d->ver == 7) IDirectDrawSurface7_Blt(d->rt7, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    else IDirectDrawSurface4_Blt(d->rt4, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
}

static void p_close(PDEV *d)
{
    if (d->vp3) { IDirect3DDevice3_DeleteViewport(d->d3, d->vp3); IDirect3DViewport3_Release(d->vp3); }
    if (d->vp2) { IDirect3DDevice2_DeleteViewport(d->d2, d->vp2); IDirect3DViewport2_Release(d->vp2); }
    if (d->d7) IDirect3DDevice7_Release(d->d7);
    if (d->d3) IDirect3DDevice3_Release(d->d3);
    if (d->d2) IDirect3DDevice2_Release(d->d2);
    if (d->rt1) IDirectDrawSurface_Release(d->rt1);
    if (d->rt7) IDirectDrawSurface7_Release(d->rt7);
    if (d->rt4) IDirectDrawSurface4_Release(d->rt4);
    ZeroMemory(d, sizeof *d);
}

static BOOL p_open(PDEV *d, int ver, DWORD bpp, DWORD w, DWORD h)
{
    DDPIXELFORMAT pf;
    D3DVIEWPORT2 vp;
    HRESULT hr = E_FAIL;
    ZeroMemory(d, sizeof *d);
    d->ver = ver;
    d->bpp = bpp;
    ZeroMemory(&pf, sizeof pf);
    pf.dwSize = sizeof pf;
    pf.dwFlags = DDPF_RGB;
    pf.dwRGBBitCount = bpp;
    pf.dwRBitMask = bpp == 16 ? 0xF800 : 0x00FF0000;
    pf.dwGBitMask = bpp == 16 ? 0x07E0 : 0x0000FF00;
    pf.dwBBitMask = bpp == 16 ? 0x001F : 0x000000FF;
    ZeroMemory(&vp, sizeof vp);
    vp.dwSize = sizeof vp;
    vp.dwWidth = w;
    vp.dwHeight = h;
    vp.dvClipX = -1.0f;
    vp.dvClipY = 1.0f;
    vp.dvClipWidth = 2.0f;
    vp.dvClipHeight = 2.0f;
    vp.dvMaxZ = 1.0f;
    if (ver == 7) {
        if (!(d->rt7 = surface(p_dd7, w, h, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, &pf, &hr)))
            goto fail;
        if (FAILED(hr = IDirect3D7_CreateDevice(g_pd3d, &IID_IDirect3DHALDevice, d->rt7, &d->d7))) goto fail;
    } else {
        if (!(d->rt4 = l_surface(w, h, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, &pf))) goto fail;
        if (ver == 3) {
            if (FAILED(hr = IDirect3D3_CreateDevice(l_d3d3, &IID_IDirect3DHALDevice, d->rt4, &d->d3, NULL))) goto fail;
            if (FAILED(hr = IDirect3D3_CreateViewport(l_d3d3, &d->vp3, NULL))) goto fail;
            IDirect3DDevice3_AddViewport(d->d3, d->vp3);
            IDirect3DViewport3_SetViewport2(d->vp3, &vp);
            IDirect3DDevice3_SetCurrentViewport(d->d3, d->vp3);
        } else {
            if (FAILED(hr = IDirectDrawSurface4_QueryInterface(d->rt4, &IID_IDirectDrawSurface, (LPVOID *)&d->rt1)))
                goto fail;
            if (FAILED(hr = IDirect3D2_CreateDevice(l_d3d2, &IID_IDirect3DHALDevice, d->rt1, &d->d2))) goto fail;
            if (FAILED(hr = IDirect3D2_CreateViewport(l_d3d2, &d->vp2, NULL))) goto fail;
            IDirect3DDevice2_AddViewport(d->d2, d->vp2);
            IDirect3DViewport2_SetViewport2(d->vp2, &vp);
            IDirect3DDevice2_SetCurrentViewport(d->d2, d->vp2);
        }
    }
    return TRUE;
fail:
    check(FALSE, "pal %s: the HAL device on a %lu-bit target (%08lx)", p_tag, bpp, hr);
    p_close(d);
    return FALSE;
}

static void p_begin(PDEV *d)
{
    if (d->ver == 7) IDirect3DDevice7_BeginScene(d->d7);
    else if (d->ver == 3) IDirect3DDevice3_BeginScene(d->d3);
    else IDirect3DDevice2_BeginScene(d->d2);
    p_state(d);
}

static void p_end(PDEV *d)
{
    if (d->ver == 7) IDirect3DDevice7_EndScene(d->d7);
    else if (d->ver == 3) IDirect3DDevice3_EndScene(d->d3);
    else IDirect3DDevice2_EndScene(d->d2);
}

/* a quad of D3DTLVERTEX, texture coordinates (u0, v0)-(u1, v1) */
static void p_quad(PDEV *d, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, DWORD c)
{
    D3DTLVERTEX v[4];
    DWORD i;
    for (i = 0; i < 4; i++) {
        v[i].sx = (i & 1) ? x1 : x0;
        v[i].sy = (i & 2) ? y1 : y0;
        v[i].sz = 0.5f;
        v[i].rhw = 1.0f;
        v[i].color = c;
        v[i].specular = 0;
        v[i].tu = (i & 1) ? u1 : u0;
        v[i].tv = (i & 2) ? v1 : v0;
    }
    if (d->ver == 7) IDirect3DDevice7_DrawPrimitive(d->d7, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, v, 4, 0);
    else if (d->ver == 3) IDirect3DDevice3_DrawPrimitive(d->d3, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, v, 4, 0);
    else IDirect3DDevice2_DrawPrimitive(d->d2, D3DPT_TRIANGLESTRIP, D3DVT_TLVERTEX, v, 4, 0);
}

/* the texture 1:1 at (x, y): w x h pixels, texel centres on pixel centres */
static void p_draw(PDEV *d, DWORD x, DWORD y, DWORD w, DWORD h)
{
    p_quad(d, (float)x - 0.5f, (float)y - 0.5f, (float)(x + w) - 0.5f, (float)(y + h) - 0.5f, 0.0f, 0.0f, 1.0f, 1.0f,
           0xFFFFFFFF);
}

static void p_bind(PDEV *d, PTEX *t)
{
    if (d->ver == 7) IDirect3DDevice7_SetTexture(d->d7, 0, t ? t->s7 : NULL);
    else if (d->ver == 3) IDirect3DDevice3_SetTexture(d->d3, 0, t ? t->t2 : NULL);
    else IDirect3DDevice2_SetRenderState(d->d2, D3DRENDERSTATE_TEXTUREHANDLE, t ? t->th : 0);
}

/* the target into p_img (X8R8G8B8) */
static BOOL p_read(PDEV *d)
{
    DDSURFACEDESC2 sd;
    DWORD x, y;
    HRESULT hr;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    hr = d->ver == 7 ? IDirectDrawSurface7_Lock(d->rt7, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL)
                     : IDirectDrawSurface4_Lock(d->rt4, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL);
    if (FAILED(hr)) return FALSE;
    for (y = 0; y < PH && y < sd.dwHeight; y++)
        for (x = 0; x < PW && x < sd.dwWidth; x++) {
            DWORD p = pixel(&sd, d->bpp, x, y);
            if (d->bpp == 16) {
                DWORD r = (p >> 11) & 31, g = (p >> 5) & 63, b = p & 31;
                p = (r << 19 | (r >> 2) << 16) | (g << 10 | (g >> 4) << 8) | (b << 3 | b >> 2);
            }
            p_img[y][x] = p & 0xFFFFFF;
        }
    if (d->ver == 7) IDirectDrawSurface7_Unlock(d->rt7, NULL);
    else IDirectDrawSurface4_Unlock(d->rt4, NULL);
    return TRUE;
}

/* the farthest channel distance */
static DWORD p_diff(DWORD a, DWORD b)
{
    DWORD k, d = 0;
    for (k = 0; k < 24; k += 8) {
        DWORD u = (a >> k) & 0xFF, v = (b >> k) & 0xFF, e = u > v ? u - v : v - u;
        if (e > d) d = e;
    }
    return d;
}

typedef DWORD (*PWANT)(DWORD x, DWORD y);   /* the colour expected at (x, y) of a rectangle */

/* the rectangle (x0, y0, w, h) of p_img against want(); the bad pixels */
static DWORD p_judge(PDEV *d, DWORD x0, DWORD y0, DWORD w, DWORD h, PWANT want, DWORD tol, char *where)
{
    DWORD x, y, bad = 0, t = tol + (d->bpp == 16 ? 8 : 0);
    if (where) where[0] = 0;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            DWORD e = want(x, y), g = p_img[y0 + y][x0 + x];
            if (p_diff(e, g) > t) {
                if (!bad && where) wsprintfA(where, " first at %lu,%lu: %06lx, want %06lx", x0 + x, y0 + y, g, e);
                bad++;
            }
        }
    return bad;
}

/* the judge and its line */
static void p_expect(PDEV *d, DWORD x0, DWORD y0, DWORD w, DWORD h, PWANT want, DWORD tol, const char *what)
{
    char where[96];
    DWORD bad = p_judge(d, x0, y0, w, h, want, tol, where);
    pcheck(bad == 0, "%s: %lu of %lu pixels wrong%s", what, bad, w * h, where);
}

static LPDIRECTDRAWPALETTE p_palette(PDEV *d, DWORD set, BOOL alpha)
{
    PALETTEENTRY pe[256];
    LPDIRECTDRAWPALETTE p = NULL;
    DWORD i, caps = DDPCAPS_8BIT | DDPCAPS_ALLOW256 | (alpha ? DDPCAPS_ALPHA : 0);
    HRESULT hr;
    for (i = 0; i < 256; i++) pe[i] = pe_of(set, i);
    hr = d->ver == 7 ? IDirectDraw7_CreatePalette(p_dd7, caps, pe, &p, NULL)
                     : IDirectDraw4_CreatePalette(l_dd4, caps, pe, &p, NULL);
    if (FAILED(hr)) {
        pcheck(FALSE, "CreatePalette (caps %08lx): %08lx", caps, hr);
        return NULL;
    }
    pstep("CreatePalette set %lu caps %08lx: %08lx", set, caps, (DWORD)p);
    return p;
}

static void p_entries(LPDIRECTDRAWPALETTE p, DWORD set)
{
    PALETTEENTRY pe[256];
    DWORD i;
    HRESULT hr;
    for (i = 0; i < 256; i++) pe[i] = pe_of(set, i);
    hr = IDirectDrawPalette_SetEntries(p, 0, 0, 256, pe);
    pstep("SetEntries %08lx: 256 of set %lu: %08lx", (DWORD)p, set, hr);
    if (FAILED(hr)) pcheck(FALSE, "SetEntries: %08lx", hr);
}

/* the indices of every level from f (DX7 or DX4 surfaces) */
static void p_fill_tex(PTEX *t, PIDX f)
{
    DDSURFACEDESC2 sd;
    LPDIRECTDRAWSURFACE7 l7 = t->s7, n7;
    LPDIRECTDRAWSURFACE4 l4 = t->s4, n4;
    DDSCAPS2 caps;
    DWORD l, x, y;
    HRESULT hr;
    if (l7) IDirectDrawSurface7_AddRef(l7);
    if (l4) IDirectDrawSurface4_AddRef(l4);
    for (l = 0; l < t->levels && (l7 || l4); l++) {
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        hr = l7 ? IDirectDrawSurface7_Lock(l7, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL)
                : IDirectDrawSurface4_Lock(l4, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
        if (SUCCEEDED(hr)) {
            for (y = 0; y < sd.dwHeight; y++)
                for (x = 0; x < sd.dwWidth; x++) ((BYTE *)sd.lpSurface)[y * sd.lPitch + x] = f(l, x, y);
            if (l7) IDirectDrawSurface7_Unlock(l7, NULL);
            else IDirectDrawSurface4_Unlock(l4, NULL);
        } else {
            pcheck(FALSE, "Lock of level %lu: %08lx", l, hr);
        }
        ZeroMemory(&caps, sizeof caps);
        caps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP;
        n7 = NULL;
        n4 = NULL;
        if (l + 1 < t->levels) {
            if (l7) IDirectDrawSurface7_GetAttachedSurface(l7, &caps, &n7);
            else IDirectDrawSurface4_GetAttachedSurface(l4, &caps, &n4);
        }
        if (l7) IDirectDrawSurface7_Release(l7);
        if (l4) IDirectDrawSurface4_Release(l4);
        l7 = n7;
        l4 = n4;
    }
    if (l7) IDirectDrawSurface7_Release(l7);
    if (l4) IDirectDrawSurface4_Release(l4);
}

static void p_free(PTEX *t)
{
    if (t->t2) IDirect3DTexture2_Release(t->t2);
    if (t->s7) IDirectDrawSurface7_Release(t->s7);
    if (t->s4) IDirectDrawSurface4_Release(t->s4);
    ZeroMemory(t, sizeof *t);
}

/* a P8 texture of the device's DirectDraw object: video memory, or
 * managed (DDSCAPS2_TEXTUREMANAGE); its indices from f, its palette p */
static BOOL p_tex(PDEV *d, PTEX *t, DWORD w, DWORD h, DWORD levels, BOOL managed, PIDX f, LPDIRECTDRAWPALETTE p)
{
    DDSURFACEDESC2 sd;
    HRESULT hr;
    ZeroMemory(t, sizeof *t);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | (levels > 1 ? DDSD_MIPMAPCOUNT : 0);
    sd.dwWidth = w;
    sd.dwHeight = h;
    sd.dwMipMapCount = levels;
    sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | (managed ? 0 : DDSCAPS_VIDEOMEMORY) |
                        (levels > 1 ? DDSCAPS_MIPMAP | DDSCAPS_COMPLEX : 0);
    sd.ddsCaps.dwCaps2 = managed ? DDSCAPS2_TEXTUREMANAGE : 0;
    sd.ddpfPixelFormat.dwSize = sizeof sd.ddpfPixelFormat;
    sd.ddpfPixelFormat.dwFlags = DDPF_RGB | DDPF_PALETTEINDEXED8;
    sd.ddpfPixelFormat.dwRGBBitCount = 8;
    t->w = w;
    t->h = h;
    t->levels = levels;
    if (d->ver == 7) hr = IDirectDraw7_CreateSurface(p_dd7, &sd, &t->s7, NULL);
    else hr = IDirectDraw4_CreateSurface(l_dd4, &sd, &t->s4, NULL);
    pstep("CreateSurface P8 %lux%lu, %lu levels%s: %08lx", w, h, levels, managed ? ", managed" : "", hr);
    if (FAILED(hr)) {
        pcheck(FALSE, "CreateSurface P8 %lux%lu, %lu levels%s: %08lx", w, h, levels, managed ? ", managed" : "", hr);
        ZeroMemory(t, sizeof *t);
        return FALSE;
    }
    if (d->ver != 7) {
        if (FAILED(hr = IDirectDrawSurface4_QueryInterface(t->s4, &IID_IDirect3DTexture2, (LPVOID *)&t->t2))) {
            pcheck(FALSE, "IDirect3DTexture2: %08lx", hr);
            p_free(t);
            return FALSE;
        }
        if (d->ver == 2 && (FAILED(hr = IDirect3DTexture2_GetHandle(t->t2, d->d2, &t->th)) || !t->th)) {
            pcheck(FALSE, "GetHandle: %08lx", hr);
            p_free(t);
            return FALSE;
        }
    }
    if (f) p_fill_tex(t, f);
    if (p) {
        hr = d->ver == 7 ? IDirectDrawSurface7_SetPalette(t->s7, p) : IDirectDrawSurface4_SetPalette(t->s4, p);
        pstep("SetPalette %08lx on the texture: %08lx", (DWORD)p, hr);
        if (FAILED(hr)) pcheck(FALSE, "SetPalette: %08lx", hr);
    }
    return TRUE;
}

static HRESULT p_setpal(PDEV *d, PTEX *t, LPDIRECTDRAWPALETTE p)
{
    HRESULT hr = d->ver == 7 ? IDirectDrawSurface7_SetPalette(t->s7, p) : IDirectDrawSurface4_SetPalette(t->s4, p);
    pstep("SetPalette %08lx on the texture: %08lx", (DWORD)p, hr);
    return hr;
}

/* the expectations: palette set p_set over the pattern p_pat, at level p_lvl */
static DWORD p_set;
static PIDX p_pat;
static DWORD want_pat(DWORD x, DWORD y) { return rgb_of_set(p_set, p_pat(0, x, y)); }
static RECT p_lockr;
static DWORD want_locked(DWORD x, DWORD y)
{
    BYTE i = idx_pattern(0, x, y);
    if ((LONG)x >= p_lockr.left && (LONG)x < p_lockr.right && (LONG)y >= p_lockr.top && (LONG)y < p_lockr.bottom)
        i = (BYTE)(i + 100);
    return rgb_of_set(0, i);
}

static void p_scene_texture(PDEV *d)
{
    LPDIRECTDRAWPALETTE a;
    PTEX t;
    if (!(a = p_palette(d, 0, FALSE))) return;
    if (p_tex(d, &t, 64, 64, 1, FALSE, idx_pattern, a)) {
        p_fill(d, 0x101010);
        p_begin(d);
        p_bind(d, &t);
        p_draw(d, 0, 0, 64, 64);
        p_end(d);
        pstep("drawn, read back");
        if (p_read(d)) {
            p_set = 0;
            p_pat = idx_pattern;
            p_expect(d, 0, 0, 64, 64, want_pat, 0, "texture: every index its entry");
        }
        p_bind(d, NULL);
        p_free(&t);
    }
    IDirectDrawPalette_Release(a);
}

/* SetEntries between two draws of one batch: the first quad keeps the old colours */
static void p_scene_change(PDEV *d)
{
    LPDIRECTDRAWPALETTE a;
    PTEX t;
    if (!(a = p_palette(d, 0, FALSE))) return;
    if (p_tex(d, &t, 64, 64, 1, FALSE, idx_pattern, a)) {
        p_fill(d, 0x101010);
        p_begin(d);
        p_bind(d, &t);
        p_draw(d, 0, 0, 64, 64);
        pstep("drawn left; SetEntries next, in the same scene");
        p_entries(a, 1);
        p_draw(d, 80, 0, 64, 64);
        p_end(d);
        pstep("drawn right, read back");
        if (p_read(d)) {
            p_pat = idx_pattern;
            p_set = 0;
            p_expect(d, 0, 0, 64, 64, want_pat, 0, "change: the draw before SetEntries, the old entries");
            p_set = 1;
            p_expect(d, 80, 0, 64, 64, want_pat, 0, "change: the draw after SetEntries, the new entries");
        }
        p_bind(d, NULL);
        p_free(&t);
    }
    IDirectDrawPalette_Release(a);
}

/* another palette attached between two draws */
static void p_scene_setpalette(PDEV *d)
{
    LPDIRECTDRAWPALETTE a, b;
    PTEX t;
    if (!(a = p_palette(d, 0, FALSE))) return;
    if (!(b = p_palette(d, 2, FALSE))) {
        IDirectDrawPalette_Release(a);
        return;
    }
    if (p_tex(d, &t, 64, 64, 1, FALSE, idx_pattern, a)) {
        p_fill(d, 0x101010);
        p_begin(d);
        p_bind(d, &t);
        p_draw(d, 0, 0, 64, 64);
        pstep("drawn left; SetPalette(B) next, in the same scene");
        p_setpal(d, &t, b);
        p_draw(d, 80, 0, 64, 64);
        p_end(d);
        if (p_read(d)) {
            p_pat = idx_pattern;
            p_set = 0;
            p_expect(d, 0, 0, 64, 64, want_pat, 0, "setpalette: the draw before, palette A");
            p_set = 2;
            p_expect(d, 80, 0, 64, 64, want_pat, 0, "setpalette: the draw after SetPalette, palette B");
        }
        p_bind(d, NULL);
        p_free(&t);
    }
    IDirectDrawPalette_Release(a);
    IDirectDrawPalette_Release(b);
}

/* 32 textures of 8x8 on one palette: drawn, the palette changed, drawn */
static void p_scene_shared(PDEV *d)
{
    LPDIRECTDRAWPALETTE a;
    static PTEX t[32];
    DWORD i, k, n = 0, bad[2] = { 0, 0 };
    if (!(a = p_palette(d, 0, FALSE))) return;
    for (i = 0; i < 32; i++)
        if (p_tex(d, &t[i], 8, 8, 1, FALSE, idx_pattern, a)) n++;
    if (n == 32) {
        for (k = 0; k < 2; k++) {
            if (k) p_entries(a, 3);
            p_fill(d, 0x101010);
            p_begin(d);
            for (i = 0; i < 32; i++) {
                p_bind(d, &t[i]);
                p_draw(d, (i % 16) * 10, (i / 16) * 10, 8, 8);
            }
            p_end(d);
            if (!p_read(d)) continue;
            p_pat = idx_pattern;
            p_set = k ? 3 : 0;
            for (i = 0; i < 32; i++) bad[k] += p_judge(d, (i % 16) * 10, (i / 16) * 10, 8, 8, want_pat, 0, NULL);
        }
        pcheck(bad[0] == 0, "shared: 32 textures on one palette: %lu pixels wrong", bad[0]);
        pcheck(bad[1] == 0, "shared: the palette changed, all 32 drawn again: %lu pixels wrong", bad[1]);
    }
    p_bind(d, NULL);
    for (i = 0; i < 32; i++) p_free(&t[i]);
    IDirectDrawPalette_Release(a);
}

/* indices changed through a Lock of a sub-rectangle */
static void p_scene_lock(PDEV *d)
{
    LPDIRECTDRAWPALETTE a;
    PTEX t;
    DDSURFACEDESC2 sd;
    DWORD x, y;
    HRESULT hr;
    if (!(a = p_palette(d, 0, FALSE))) return;
    if (p_tex(d, &t, 64, 64, 1, FALSE, idx_pattern, a)) {
        p_fill(d, 0x101010);
        p_begin(d);
        p_bind(d, &t);
        p_draw(d, 0, 0, 64, 64);
        p_end(d);
        p_read(d);
        SetRect(&p_lockr, 16, 8, 40, 24);
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        hr = d->ver == 7 ? IDirectDrawSurface7_Lock(t.s7, &p_lockr, &sd, DDLOCK_WAIT, NULL)
                         : IDirectDrawSurface4_Lock(t.s4, &p_lockr, &sd, DDLOCK_WAIT, NULL);
        pstep("Lock of 16,8-40,24: %08lx", hr);
        if (SUCCEEDED(hr)) {
            for (y = 0; y < 16; y++)
                for (x = 0; x < 24; x++)
                    ((BYTE *)sd.lpSurface)[y * sd.lPitch + x] = (BYTE)(idx_pattern(0, 16 + x, 8 + y) + 100);
            if (d->ver == 7) IDirectDrawSurface7_Unlock(t.s7, &p_lockr);
            else IDirectDrawSurface4_Unlock(t.s4, &p_lockr);
        }
        p_fill(d, 0x101010);
        p_begin(d);
        p_bind(d, &t);
        p_draw(d, 0, 0, 64, 64);
        p_end(d);
        if (SUCCEEDED(hr) && p_read(d)) p_expect(d, 0, 0, 64, 64, want_locked, 0, "lock: a sub-rectangle's new indices");
        else pcheck(FALSE, "lock: Lock of a sub-rectangle %08lx", hr);
        p_bind(d, NULL);
        p_free(&t);
    }
    IDirectDrawPalette_Release(a);
}

/* indices from a system-memory surface (Blt) and from another P8 texture (2D Blt) */
static void p_scene_blt(PDEV *d)
{
    LPDIRECTDRAWPALETTE a;
    PTEX t, u;
    DDSURFACEDESC2 sd;
    LPDIRECTDRAWSURFACE7 m7 = NULL;
    LPDIRECTDRAWSURFACE4 m4 = NULL;
    DWORD x, y;
    HRESULT hr = E_FAIL;
    if (!(a = p_palette(d, 0, FALSE))) return;
    if (!p_tex(d, &t, 64, 64, 1, FALSE, idx_pattern, a)) {
        IDirectDrawPalette_Release(a);
        return;
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    sd.dwWidth = 64;
    sd.dwHeight = 64;
    sd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    sd.ddpfPixelFormat.dwSize = sizeof sd.ddpfPixelFormat;
    sd.ddpfPixelFormat.dwFlags = DDPF_RGB | DDPF_PALETTEINDEXED8;
    sd.ddpfPixelFormat.dwRGBBitCount = 8;
    if (d->ver == 7) hr = IDirectDraw7_CreateSurface(p_dd7, &sd, &m7, NULL);
    else hr = IDirectDraw4_CreateSurface(l_dd4, &sd, &m4, NULL);
    if (SUCCEEDED(hr)) {
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        hr = m7 ? IDirectDrawSurface7_Lock(m7, NULL, &sd, DDLOCK_WAIT, NULL)
                : IDirectDrawSurface4_Lock(m4, NULL, &sd, DDLOCK_WAIT, NULL);
        if (SUCCEEDED(hr)) {
            for (y = 0; y < 64; y++)
                for (x = 0; x < 64; x++) ((BYTE *)sd.lpSurface)[y * sd.lPitch + x] = idx_pattern2(0, x, y);
            if (m7) IDirectDrawSurface7_Unlock(m7, NULL);
            else IDirectDrawSurface4_Unlock(m4, NULL);
        }
        hr = m7 ? IDirectDrawSurface7_Blt(t.s7, NULL, m7, NULL, DDBLT_WAIT, NULL)
                : IDirectDrawSurface4_Blt(t.s4, NULL, m4, NULL, DDBLT_WAIT, NULL);
        pstep("Blt system memory -> texture: %08lx", hr);
    }
    pcheck(SUCCEEDED(hr), "blt: system-memory P8 surface onto the texture (%08lx)", hr);
    p_fill(d, 0x101010);
    p_begin(d);
    p_bind(d, &t);
    p_draw(d, 0, 0, 64, 64);
    p_end(d);
    if (SUCCEEDED(hr) && p_read(d)) {
        p_set = 0;
        p_pat = idx_pattern2;
        p_expect(d, 0, 0, 64, 64, want_pat, 0, "blt: the system-memory surface's indices");
    }
    if (p_tex(d, &u, 64, 64, 1, FALSE, idx_pattern3, NULL)) {
        hr = d->ver == 7 ? IDirectDrawSurface7_Blt(t.s7, NULL, u.s7, NULL, DDBLT_WAIT, NULL)
                         : IDirectDrawSurface4_Blt(t.s4, NULL, u.s4, NULL, DDBLT_WAIT, NULL);
        pstep("Blt P8 texture -> P8 texture: %08lx", hr);
        pcheck(SUCCEEDED(hr), "blt: one P8 texture onto another (%08lx)", hr);
        p_fill(d, 0x101010);
        p_begin(d);
        p_bind(d, &t);
        p_draw(d, 0, 0, 64, 64);
        p_end(d);
        if (SUCCEEDED(hr) && p_read(d)) {
            p_set = 0;
            p_pat = idx_pattern3;
            p_expect(d, 0, 0, 64, 64, want_pat, 0, "blt: the other texture's indices");
        }
        p_free(&u);
    }
    if (m7) IDirectDrawSurface7_Release(m7);
    if (m4) IDirectDrawSurface4_Release(m4);
    p_bind(d, NULL);
    p_free(&t);
    IDirectDrawPalette_Release(a);
}

/* a 64x64 chain of 7 levels, one index each, every level drawn at its size */
static DWORD p_lvl;
static DWORD want_level(DWORD x, DWORD y) { (void)x; (void)y; return rgb_of_set(p_set, idx_levels(p_lvl, 0, 0)); }
static const DWORD lvl_x[7] = { 0, 68, 104, 124, 136, 144, 150 };
static void p_scene_mip(PDEV *d)
{
    LPDIRECTDRAWPALETTE a;
    PTEX t;
    DWORD k, l, bad;
    char what[96], where[96];
    LPDIRECTDRAWSURFACE7 l1 = NULL;
    DDSCAPS2 caps;
    if (!(a = p_palette(d, 0, FALSE))) return;
    if (p_tex(d, &t, 64, 64, 7, FALSE, idx_levels, a)) {
        if (d->ver == 7) {          /* a sublevel takes no palette: every level uses the top's */
            ZeroMemory(&caps, sizeof caps);
            caps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP;
            if (SUCCEEDED(IDirectDrawSurface7_GetAttachedSurface(t.s7, &caps, &l1))) {
                HRESULT hr = IDirectDrawSurface7_SetPalette(l1, a);
                pstep("SetPalette on level 1: %08lx", hr);
                pcheck(hr == DDERR_NOTONMIPMAPSUBLEVEL, "mip: SetPalette on a sublevel refused (%08lx)", hr);
                IDirectDrawSurface7_Release(l1);
            }
        }
        for (k = 0; k < 2; k++) {
            if (k) p_entries(a, 1);
            p_fill(d, 0x101010);
            p_begin(d);
            p_filter(d, FALSE, TRUE);
            p_bind(d, &t);
            for (l = 0; l < 7; l++) p_draw(d, lvl_x[l], 0, 64 >> l, 64 >> l);
            p_end(d);
            if (!p_read(d)) continue;
            p_set = k;
            for (l = 0; l < 7; l++) {
                p_lvl = l;
                bad = p_judge(d, lvl_x[l], 0, 64 >> l, 64 >> l, want_level, 0, where);
                wsprintfA(what, "mip: level %lu drawn at its size%s: %lu pixels wrong%s", l,
                          k ? " after the palette changed" : "", bad, where);
                pcheck(bad == 0, "%s", what);
            }
        }
        p_bind(d, NULL);
        p_free(&t);
    }
    IDirectDrawPalette_Release(a);
}

/* LINEAR between two texels of black and white entries (indices 7 and 250) */
static DWORD want_ramp(DWORD x, DWORD y)
{
    /* u at the pixel centre (x + 0.5) / 64 of 2 texels, clamped */
    float t = ((float)x + 0.5f) / 32.0f - 0.5f;
    DWORD v;
    (void)y;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    v = (DWORD)(t * 255.0f + 0.5f);
    return v << 16 | v << 8 | v;
}
static BYTE idx_two(DWORD l, DWORD x, DWORD y) { (void)l; (void)y; return x ? 250 : 7; }
static void p_scene_filter(PDEV *d)
{
    LPDIRECTDRAWPALETTE a;
    PTEX t;
    PALETTEENTRY e[2];
    if (!(a = p_palette(d, 0, FALSE))) return;
    e[0].peRed = e[0].peGreen = e[0].peBlue = 0;
    e[1].peRed = e[1].peGreen = e[1].peBlue = 255;
    e[0].peFlags = e[1].peFlags = 0;
    IDirectDrawPalette_SetEntries(a, 0, 7, 1, &e[0]);
    IDirectDrawPalette_SetEntries(a, 0, 250, 1, &e[1]);
    if (p_tex(d, &t, 2, 1, 1, FALSE, idx_two, a)) {
        p_fill(d, 0x101010);
        p_begin(d);
        p_filter(d, TRUE, FALSE);
        p_bind(d, &t);
        p_quad(d, -0.5f, -0.5f, 63.5f, 7.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
        p_end(d);
        if (p_read(d)) p_expect(d, 0, 0, 64, 8, want_ramp, 4, "filter: LINEAR between two entries, the entries' ramp");
        p_bind(d, NULL);
        p_free(&t);
    }
    IDirectDrawPalette_Release(a);
}

/* COLORKEYENABLE with key index 37: its texels are not drawn */
static DWORD want_keyed(DWORD x, DWORD y)
{
    BYTE i = idx_pattern(0, x, y);
    return i == 37 ? 0x204060 : rgb_of_set(0, i);
}
static void p_scene_ckey(PDEV *d)
{
    LPDIRECTDRAWPALETTE a;
    PTEX t;
    DDCOLORKEY ck;
    PALETTEENTRY dup;
    HRESULT hr;
    DWORD x, y, n = 0;
    if (!(a = p_palette(d, 0, FALSE))) return;
    if (p_tex(d, &t, 64, 64, 1, FALSE, idx_pattern, a)) {
        ck.dwColorSpaceLowValue = ck.dwColorSpaceHighValue = 37;
        hr = d->ver == 7 ? IDirectDrawSurface7_SetColorKey(t.s7, DDCKEY_SRCBLT, &ck)
                         : IDirectDrawSurface4_SetColorKey(t.s4, DDCKEY_SRCBLT, &ck);
        pstep("SetColorKey index 37: %08lx", hr);
        p_fill(d, 0x204060);
        p_begin(d);
        p_rs(d, D3DRENDERSTATE_COLORKEYENABLE, TRUE);
        p_bind(d, &t);
        p_draw(d, 0, 0, 64, 64);
        p_end(d);
        if (p_read(d)) p_expect(d, 0, 0, 64, 64, want_keyed, 0, "ckey: the texels of key index 37 not drawn");
        /* entry 200 made the colour of entry 37: discarded as well (a NOTE) */
        dup = pe_of(0, 37);
        IDirectDrawPalette_SetEntries(a, 0, 200, 1, &dup);
        p_fill(d, 0x204060);
        p_begin(d);
        p_rs(d, D3DRENDERSTATE_COLORKEYENABLE, TRUE);
        p_bind(d, &t);
        p_draw(d, 0, 0, 64, 64);
        p_end(d);
        if (p_read(d)) {
            for (y = 0; y < 64; y++)
                for (x = 0; x < 64; x++)
                    if (idx_pattern(0, x, y) == 200 && p_img[y][x] == 0x204060) n++;
            say("NOTE pal %s: ckey: index 200 with the key index's colour: %lu of its texels not drawn either", p_tag, n);
        }
        p_bind(d, NULL);
        p_free(&t);
    }
    IDirectDrawPalette_Release(a);
}

/* a DDPCAPS_ALPHA palette (alphas 0, 0x80, 0xff in peFlags) blended over
 * 0x204060; the same entries without DDPCAPS_ALPHA draw opaque. Before DX7
 * once more under TEXTUREMAPBLEND MODULATE, whose alpha is the texture's
 * when the texture has one: an alpha palette counts, although the P8
 * format names no alpha (Final Fantasy VIII's backgrounds) */
static BYTE idx_three(DWORD l, DWORD x, DWORD y) { (void)l; (void)y; return (BYTE)(x / 16 < 3 ? x / 16 : 2); }
static BOOL p_alpha_on;
static DWORD want_alpha(DWORD x, DWORD y)
{
    static const DWORD al[3] = { 0, 0x80, 0xFF };
    DWORD i = x / 16 < 3 ? x / 16 : 2, c = rgb_of_set(0, i), a = p_alpha_on ? al[i] : 255, k, r = 0;
    (void)y;
    for (k = 0; k < 24; k += 8) {
        DWORD s = (c >> k) & 0xFF, b = (0x204060 >> k) & 0xFF;
        r |= ((s * a + b * (255 - a) + 127) / 255) << k;
    }
    return r;
}
static void p_scene_alpha(PDEV *d)
{
    PALETTEENTRY pe[256];
    LPDIRECTDRAWPALETTE p;
    PTEX t;
    DWORD i, k, m;
    HRESULT hr;
    for (k = 0; k < 2; k++) {
        for (i = 0; i < 256; i++) pe[i] = pe_of(0, i);
        pe[0].peFlags = 0;
        pe[1].peFlags = 0x80;
        pe[2].peFlags = 0xFF;
        p = NULL;
        hr = d->ver == 7 ? IDirectDraw7_CreatePalette(p_dd7, DDPCAPS_8BIT | DDPCAPS_ALLOW256 | (k ? 0 : DDPCAPS_ALPHA),
                                                       pe, &p, NULL)
                         : IDirectDraw4_CreatePalette(l_dd4, DDPCAPS_8BIT | DDPCAPS_ALLOW256 | (k ? 0 : DDPCAPS_ALPHA),
                                                       pe, &p, NULL);
        pstep("CreatePalette%s: %08lx", k ? "" : " DDPCAPS_ALPHA", hr);
        if (FAILED(hr)) {
            pcheck(FALSE, "alpha: CreatePalette%s (%08lx)", k ? "" : " DDPCAPS_ALPHA", hr);
            continue;
        }
        /* 64 wide: DX5's GetHandle refuses a width that is not a power
         * of two (D3DERR_TEXTURE_BADSIZE); columns 48-63 repeat the third */
        if (p_tex(d, &t, 64, 8, 1, FALSE, idx_three, p)) {
          for (m = 0; m < (d->ver < 7 ? 2u : 1u); m++) {
            p_fill(d, 0x204060);
            p_begin(d);
            if (m) p_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_MODULATE);
            p_rs(d, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
            p_rs(d, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
            p_rs(d, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
            p_bind(d, &t);
            p_draw(d, 0, 0, 64, 8);
            p_end(d);
            p_alpha_on = !k;
            if (p_read(d))
                p_expect(d, 0, 0, 64, 8, want_alpha, 1,
                         k ? m ? "alpha: the same entries without DDPCAPS_ALPHA under MODULATE, opaque"
                               : "alpha: the same entries without DDPCAPS_ALPHA, opaque"
                           : m ? "alpha: a DDPCAPS_ALPHA palette under MODULATE, alphas 0, 0x80, 0xff blended"
                               : "alpha: a DDPCAPS_ALPHA palette, alphas 0, 0x80, 0xff blended");
            p_bind(d, NULL);
            p_state(d);
          }
            p_free(&t);
        }
        IDirectDrawPalette_Release(p);
    }
}

/* a managed P8 texture, then a palette change */
static void p_scene_managed(PDEV *d)
{
    LPDIRECTDRAWPALETTE a;
    PTEX t;
    DWORD k;
    if (d->ver == 2) {                  /* texture management came with DX6 (DDSCAPS2_TEXTUREMANAGE) */
        say("info: pal %s: managed: no managed textures on the DX5 interface", p_tag);
        return;
    }
    if (!(a = p_palette(d, 0, FALSE))) return;
    if (p_tex(d, &t, 64, 64, 1, TRUE, idx_pattern, a)) {
        for (k = 0; k < 2; k++) {
            if (k) p_entries(a, 1);
            p_fill(d, 0x101010);
            p_begin(d);
            p_bind(d, &t);
            p_draw(d, 0, 0, 64, 64);
            p_end(d);
            p_set = k;
            p_pat = idx_pattern;
            if (p_read(d)) p_expect(d, 0, 0, 64, 64, want_pat, 0, k ? "managed: after the palette changed" : "managed");
        }
        p_bind(d, NULL);
        p_free(&t);
    }
    IDirectDrawPalette_Release(a);
}

/* the format list ends with P8; ALPHAPALETTE in the device's caps */
static DWORD p_nfmt, p_p8_at;
static HRESULT WINAPI p_enum4(LPDDPIXELFORMAT f, LPVOID ctx)
{
    (void)ctx;
    p_nfmt++;
    if ((f->dwFlags & DDPF_PALETTEINDEXED8) && f->dwRGBBitCount == 8) p_p8_at = p_nfmt;
    return D3DENUMRET_OK;
}
static HRESULT WINAPI p_enum2(LPDDSURFACEDESC s, LPVOID ctx)
{
    return p_enum4(&s->ddpfPixelFormat, ctx);
}
static void p_scene_caps(PDEV *d)
{
    DWORD tc = 0;
    p_nfmt = p_p8_at = 0;
    if (d->ver == 7) {
        D3DDEVICEDESC7 dd;
        IDirect3DDevice7_EnumTextureFormats(d->d7, p_enum4, NULL);
        if (SUCCEEDED(IDirect3DDevice7_GetCaps(d->d7, &dd))) tc = dd.dpcTriCaps.dwTextureCaps;
    } else if (d->ver == 3) {
        D3DDEVICEDESC hw, sw;
        IDirect3DDevice3_EnumTextureFormats(d->d3, p_enum4, NULL);
        ZeroMemory(&hw, sizeof hw);
        ZeroMemory(&sw, sizeof sw);
        hw.dwSize = sw.dwSize = sizeof hw;
        if (SUCCEEDED(IDirect3DDevice3_GetCaps(d->d3, &hw, &sw))) tc = hw.dpcTriCaps.dwTextureCaps;
    } else {
        D3DDEVICEDESC hw, sw;
        IDirect3DDevice2_EnumTextureFormats(d->d2, p_enum2, NULL);
        ZeroMemory(&hw, sizeof hw);
        ZeroMemory(&sw, sizeof sw);
        hw.dwSize = sw.dwSize = sizeof hw;
        if (SUCCEEDED(IDirect3DDevice2_GetCaps(d->d2, &hw, &sw))) tc = hw.dpcTriCaps.dwTextureCaps;
    }
    pcheck(p_p8_at && p_p8_at == p_nfmt, "caps: P8 in the texture formats at %lu of %lu (the last)", p_p8_at, p_nfmt);
    pcheck((tc & D3DPTEXTURECAPS_ALPHAPALETTE) != 0, "caps: D3DPTEXTURECAPS_ALPHAPALETTE (texture caps %08lx)", tc);
}

static void p_scenes(int ver, DWORD bpp)
{
    PDEV d;
    wsprintfA(p_tag, "DX%d %lu", ver == 7 ? 7 : ver == 3 ? 6 : 5, bpp);
    if (!p_open(&d, ver, bpp, PW, PH)) return;
    if (bpp == 32) p_scene_caps(&d);
    p_scene_texture(&d);
    p_scene_change(&d);
    p_scene_setpalette(&d);
    p_scene_shared(&d);
    p_scene_lock(&d);
    p_scene_blt(&d);
    p_scene_mip(&d);
    p_scene_filter(&d);
    p_scene_ckey(&d);
    p_scene_alpha(&d);
    p_scene_managed(&d);
    p_close(&d);
}

/* Palette animation (plan section 6): 64 textures of 256x256 on one
 * palette, the same 16 drawn each frame (a million texels), 300 frames
 * with the palette changed every frame against 300 without, a device of
 * its own each (the HAL logs the conversions per context at its end),
 * twice. A frame ends with a Lock of one row of the target. */
static double p_ms(LARGE_INTEGER a, LARGE_INTEGER b, LARGE_INTEGER f)
{
    return (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)f.QuadPart;
}
static BYTE idx_anim(DWORD l, DWORD x, DWORD y) { (void)l; return (BYTE)(x + y); }
static void palanim_tests(void)
{
    static PTEX t[64];
    LPDIRECTDRAWPALETTE a = NULL;
    PALETTEENTRY pe[256];
    PDEV d;
    LARGE_INTEGER f, t0, t1;
    DDSURFACEDESC2 sd;
    RECT row;
    DWORD run, k, fr, i, n = 0;
    double ms[2][2];
    lstrcpyA(p_tag, "DX7 32");
    QueryPerformanceFrequency(&f);
    SetRect(&row, 0, 0, 64, 1);
    for (run = 0; run < 2; run++)
        for (k = 0; k < 2; k++) {
            if (!p_open(&d, 7, 32, 256, 256)) return;
            if (!a && !(a = p_palette(&d, 0, FALSE))) { p_close(&d); return; }
            if (!n)
                for (i = 0; i < 64; i++)
                    if (p_tex(&d, &t[i], 256, 256, 1, FALSE, idx_anim, a)) n++;
            if (n != 64) {
                check(FALSE, "palanim: 64 textures of 256x256 (%lu made)", n);
                p_close(&d);
                goto out;
            }
            say("palanim run %lu: %s: device %lu", run + 1, k ? "the palette changed every frame" : "the palette unchanged",
                run * 2 + k + 1);
            for (fr = 0; fr < 301; fr++) {
                if (fr == 1) QueryPerformanceCounter(&t0);     /* the first frame makes the copies */
                if (k) {
                    for (i = 0; i < 256; i++) pe[i] = pe_of(0, (i + fr) & 255);
                    IDirectDrawPalette_SetEntries(a, 0, 0, 256, pe);
                }
                p_begin(&d);
                for (i = 0; i < 16; i++) {
                    p_bind(&d, &t[i]);
                    p_quad(&d, (float)(i % 4) * 64.0f, (float)(i / 4) * 64.0f, (float)(i % 4) * 64.0f + 64.0f,
                           (float)(i / 4) * 64.0f + 64.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
                }
                p_end(&d);
                ZeroMemory(&sd, sizeof sd);
                sd.dwSize = sizeof sd;
                if (SUCCEEDED(IDirectDrawSurface7_Lock(d.rt7, &row, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL)))
                    IDirectDrawSurface7_Unlock(d.rt7, &row);
            }
            QueryPerformanceCounter(&t1);
            ms[run][k] = p_ms(t0, t1, f) / 300.0;
            p_bind(&d, NULL);
            p_close(&d);
        }
    for (run = 0; run < 2; run++) {
        double diff = ms[run][1] - ms[run][0];
        say("info: palanim run %lu: %ld.%03ld ms a frame unchanged, %ld.%03ld ms with the palette changed every frame: "
            "%ld.%03ld ms more for 16 textures of 256x256 (bound 4 ms)", run + 1, (long)ms[run][0],
            (long)(ms[run][0] * 1000.0) % 1000, (long)ms[run][1], (long)(ms[run][1] * 1000.0) % 1000,
            (long)diff, (long)((diff < 0 ? -diff : diff) * 1000.0) % 1000);
        check(diff <= 4.0, "palanim run %lu: a palette change costs at most 4 ms a frame", run + 1);
    }
out:
    for (i = 0; i < 64; i++) p_free(&t[i]);
    if (a) IDirectDrawPalette_Release(a);
}

static void pal_tests(HMODULE ddraw, LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, BOOL anim)
{
    DDCREATE create = (DDCREATE)GetProcAddress(ddraw, "DirectDrawCreate");
    LPDIRECTDRAW dd1 = NULL;
    p_dd7 = dd;
    g_pd3d = d3d;
    if (anim) {
        say("palanim (palette animation: 64 textures of 256x256 on one palette, 16 drawn a frame)");
        palanim_tests();
        return;
    }
    say("%s (8-bit paletted textures through IDirect3DDevice7, IDirect3DDevice3 and IDirect3DDevice2)",
        p_probe ? "palprobe" : "pal");
    p_scenes(7, 32);
    p_scenes(7, 16);
    if (!create || FAILED(create(NULL, &dd1, NULL))) {
        check(FALSE, "pal: DirectDrawCreate");
        return;
    }
    IDirectDraw_SetCooperativeLevel(dd1, NULL, DDSCL_NORMAL);
    if (FAILED(IDirectDraw_QueryInterface(dd1, &IID_IDirectDraw4, (LPVOID *)&l_dd4))) l_dd4 = NULL;
    if (l_dd4 && FAILED(IDirectDraw4_QueryInterface(l_dd4, &IID_IDirect3D3, (LPVOID *)&l_d3d3))) l_d3d3 = NULL;
    if (FAILED(IDirectDraw_QueryInterface(dd1, &IID_IDirect3D2, (LPVOID *)&l_d3d2))) l_d3d2 = NULL;
    if (l_d3d3) {
        p_scenes(3, 32);
        p_scenes(3, 16);
    } else check(FALSE, "pal: no IDirect3D3");
    if (l_d3d2 && l_dd4) {
        p_scenes(2, 32);
        p_scenes(2, 16);
    } else check(FALSE, "pal: no IDirect3D2");
    if (l_d3d2) IDirect3D2_Release(l_d3d2);
    if (l_d3d3) IDirect3D3_Release(l_d3d3);
    if (l_dd4) IDirectDraw4_Release(l_dd4);
    l_d3d2 = NULL;
    l_d3d3 = NULL;
    l_dd4 = NULL;
    IDirectDraw_Release(dd1);
}

/* ------------------------------------------- edges (`d3dtest edges`) */

/* A picture drawn from (0, 0) without a Clear (Motorhead;
 * hal32/design.md 15, "The first column and row"). Direct3D's pixel
 * centres are at whole coordinates, so a pre-transformed quad from (0, 0)
 * to (width, height) covers every pixel, but with several samples a pixel
 * those left of and above the centres of the first column and row lie
 * outside it. A flip chain's back buffer is filled with another colour each
 * frame and drawn over with such a quad, and every pixel must be the
 * quad's, on every edge: through IDirect3DDevice7, 3 and 2, at 1x and
 * every forced level. A texture drawn 1:1 at the corner must stay as it
 * is, texel for texel: the picture is neither shifted nor filtered. */
#define ED_W 640
#define ED_H 480

static BYTE ed_index(DWORD l, DWORD x, DWORD y) { (void)l; return idx_pattern(0, x, y); }
static DWORD ed_want(DWORD x, DWORD y) { return rgb_of_set(0, ed_index(0, x, y)); }

static void ed_solid(PDEV *d, DWORD rgb, float x0, float y0, float x1, float y1)
{
    p_bind(d, NULL);
    if (d->ver == 2) {
        p_rs(d, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_MODULATE);
    } else {
        p_tss(d, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        p_tss(d, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    }
    p_quad(d, x0, y0, x1, y1, 0.0f, 0.0f, 1.0f, 1.0f, 0xFF000000 | rgb);
}

/* the target against one colour: pixels off in the first and last column
 * and row and elsewhere */
static BOOL ed_read(PDEV *d, DWORD rgb, DWORD off[5], DWORD *first)
{
    DDSURFACEDESC2 sd;
    DWORD x, y, p, i, want = pack(rgb, d->bpp);
    HRESULT hr;
    for (i = 0; i < 5; i++) off[i] = 0;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    hr = d->ver == 7 ? IDirectDrawSurface7_Lock(d->rt7, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL)
                     : IDirectDrawSurface4_Lock(d->rt4, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL);
    if (FAILED(hr)) return FALSE;
    for (y = 0; y < ED_H; y++)
        for (x = 0; x < ED_W; x++) {
            p = pixel(&sd, d->bpp, x, y);
            if (d->bpp == 32) p &= 0xFFFFFF;
            if (p == want) continue;
            if (!x && y == ED_H / 2) *first = p;
            i = !x ? 0 : !y ? 1 : x == ED_W - 1 ? 2 : y == ED_H - 1 ? 3 : 4;
            off[i]++;
        }
    if (d->ver == 7) IDirectDrawSurface7_Unlock(d->rt7, NULL);
    else IDirectDrawSurface4_Unlock(d->rt4, NULL);
    return TRUE;
}

/* a flip chain on ver's DirectDraw object and the HAL device on its back buffer */
static BOOL ed_open(PDEV *d, int ver, DWORD bpp, LPDIRECTDRAWSURFACE7 *prim7, LPDIRECTDRAWSURFACE4 *prim4)
{
    DDSURFACEDESC2 sd;
    DDSCAPS2 caps;
    D3DVIEWPORT2 vp;
    HRESULT hr;
    ZeroMemory(d, sizeof *d);
    d->ver = ver;
    d->bpp = bpp;
    *prim7 = NULL;
    *prim4 = NULL;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
    sd.dwBackBufferCount = 1;
    ZeroMemory(&caps, sizeof caps);
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    ZeroMemory(&vp, sizeof vp);
    vp.dwSize = sizeof vp;
    vp.dwWidth = ED_W;
    vp.dwHeight = ED_H;
    vp.dvClipX = -1.0f;
    vp.dvClipY = 1.0f;
    vp.dvClipWidth = 2.0f;
    vp.dvClipHeight = 2.0f;
    vp.dvMaxZ = 1.0f;
    if (ver == 7) {
        if (FAILED(hr = IDirectDraw7_CreateSurface(p_dd7, &sd, prim7, NULL)) ||
            FAILED(hr = IDirectDrawSurface7_GetAttachedSurface(*prim7, &caps, &d->rt7)) ||
            FAILED(hr = IDirect3D7_CreateDevice(g_pd3d, &IID_IDirect3DHALDevice, d->rt7, &d->d7))) goto fail;
        return TRUE;
    }
    if (FAILED(hr = IDirectDraw4_CreateSurface(l_dd4, &sd, prim4, NULL)) ||
        FAILED(hr = IDirectDrawSurface4_GetAttachedSurface(*prim4, &caps, &d->rt4))) goto fail;
    if (ver == 3) {
        if (FAILED(hr = IDirect3D3_CreateDevice(l_d3d3, &IID_IDirect3DHALDevice, d->rt4, &d->d3, NULL)) ||
            FAILED(hr = IDirect3D3_CreateViewport(l_d3d3, &d->vp3, NULL))) goto fail;
        IDirect3DDevice3_AddViewport(d->d3, d->vp3);
        IDirect3DViewport3_SetViewport2(d->vp3, &vp);
        IDirect3DDevice3_SetCurrentViewport(d->d3, d->vp3);
    } else {
        if (FAILED(hr = IDirectDrawSurface4_QueryInterface(d->rt4, &IID_IDirectDrawSurface, (LPVOID *)&d->rt1)) ||
            FAILED(hr = IDirect3D2_CreateDevice(l_d3d2, &IID_IDirect3DHALDevice, d->rt1, &d->d2)) ||
            FAILED(hr = IDirect3D2_CreateViewport(l_d3d2, &d->vp2, NULL))) goto fail;
        IDirect3DDevice2_AddViewport(d->d2, d->vp2);
        IDirect3DViewport2_SetViewport2(d->vp2, &vp);
        IDirect3DDevice2_SetCurrentViewport(d->d2, d->vp2);
    }
    return TRUE;
fail:
    check(FALSE, "edges DX%d %lu bpp: the HAL device on a flip chain (%08lx)", ver == 2 ? 5 : ver == 3 ? 6 : 7, bpp, hr);
    return FALSE;
}

static void ed_level(int ver, DWORD bpp, DWORD level)
{
    static const DWORD stale[4] = { 0xFF0000, 0x0000FF, 0xFFFFFF, 0x000000 };
    LPDIRECTDRAWSURFACE7 prim7;
    LPDIRECTDRAWSURFACE4 prim4;
    LPDIRECTDRAWPALETTE pal;
    PDEV d;
    PTEX t;
    DWORD off[5], sum[5], i, k, shown[4];
    char tag[40];
    wsprintfA(tag, "edges DX%d %lu bpp %lux", ver == 2 ? 5 : ver == 3 ? 6 : 7, bpp, level ? level : 1);
    if (!fs_set(level)) {
        check(FALSE, "%s: SETTINGS_SET fsaa", tag);
        return;
    }
    if (ed_open(&d, ver, bpp, &prim7, &prim4)) {
        for (i = 0; i < 5; i++) sum[i] = 0;
        for (k = 0; k < 4; k++) {
            p_fill(&d, stale[k]);
            p_begin(&d);
            ed_solid(&d, 0x00FF00, 0.0f, 0.0f, (float)ED_W, (float)ED_H);
            p_end(&d);
            shown[k] = pack(0x00FF00, bpp);
            if (!ed_read(&d, 0x00FF00, off, &shown[k])) check(FALSE, "%s: Lock", tag);
            for (i = 0; i < 5; i++) sum[i] += off[i];
            if (prim7) IDirectDrawSurface7_Flip(prim7, NULL, DDFLIP_WAIT);
            if (prim4) IDirectDrawSurface4_Flip(prim4, NULL, DDFLIP_WAIT);
        }
        check(!(sum[0] | sum[1] | sum[2] | sum[3] | sum[4]), "%s: a quad from 0,0 over four other colours, no Clear: pixels off "
              "in the first column %lu, first row %lu, last column %lu, last row %lu, elsewhere %lu (column 0 reads %06lx %06lx "
              "%06lx %06lx)", tag, sum[0], sum[1], sum[2], sum[3], sum[4], shown[0], shown[1], shown[2], shown[3]);
        ZeroMemory(&t, sizeof t);
        if ((pal = p_palette(&d, 0, FALSE)) != NULL && p_tex(&d, &t, 64, 64, 1, FALSE, ed_index, pal)) {
            /* texel centres on pixel centres, then, on the legacy
             * interfaces, texel corners on them (section 16's nudge) */
            for (k = 0; k < (ver == 7 ? 1u : 2u); k++) {
                char where[96];
                p_fill(&d, 0xFF00FF);
                p_begin(&d);
                p_bind(&d, &t);
                if (k) p_quad(&d, 0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
                else p_draw(&d, 0, 0, 64, 64);
                p_end(&d);
                p_bind(&d, NULL);
                if (p_read(&d)) {
                    DWORD bad = p_judge(&d, 0, 0, 64, 64, ed_want, 0, where);
                    check(!bad, "%s: a texture drawn 1:1 at the top left corner, its %s on the pixels' centres: %lu pixels off%s", tag,
                          k ? "corners" : "texels", bad, where);
                } else {
                    check(FALSE, "%s: Lock", tag);
                }
            }
        }
        p_free(&t);
        if (pal) IDirectDrawPalette_Release(pal);
    }
    p_close(&d);
    if (prim7) IDirectDrawSurface7_Release(prim7);
    if (prim4) IDirectDrawSurface4_Release(prim4);
}

static void edges_tests(HMODULE ddraw, LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    static const DWORD bpps[2] = { 32, 16 }, lv[4] = { 0, 2, 4, 8 };
    static const int vers[3] = { 7, 3, 2 };
    DDCREATE create = (DDCREATE)GetProcAddress(ddraw, "DirectDrawCreate");
    HWND wnd = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "d3dtest", WS_POPUP | WS_VISIBLE, 0, 0, ED_W, ED_H, NULL, NULL,
                               NULL, NULL);
    struct nv50_settings saved, got;
    LPDIRECTDRAW dd1 = NULL;
    HRESULT hr;
    int v, b, i;
    say("edges (a picture from 0,0 over a flip chain's old contents, at 1x and every forced level)");
    p_dd7 = dd;
    g_pd3d = d3d;
    if (!fs_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &saved, sizeof saved)) {
        check(FALSE, "edges: SETTINGS_GET through nv50core.vxd (error %lu)", GetLastError());
        DestroyWindow(wnd);
        return;
    }
    if (!create || FAILED(create(NULL, &dd1, NULL)) ||
        FAILED(IDirectDraw_QueryInterface(dd1, &IID_IDirectDraw4, (LPVOID *)&l_dd4)) ||
        FAILED(IDirectDraw4_QueryInterface(l_dd4, &IID_IDirect3D3, (LPVOID *)&l_d3d3)) ||
        FAILED(IDirectDraw_QueryInterface(dd1, &IID_IDirect3D2, (LPVOID *)&l_d3d2))) {
        check(FALSE, "edges: IDirectDraw4, IDirect3D3, IDirect3D2");
        goto out;
    }
    for (v = 0; v < 3; v++) {
        hr = vers[v] == 7 ? IDirectDraw7_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)
                          : IDirectDraw4_SetCooperativeLevel(l_dd4, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
        for (b = 0; b < 2 && SUCCEEDED(hr); b++) {
            hr = vers[v] == 7 ? IDirectDraw7_SetDisplayMode(dd, ED_W, ED_H, bpps[b], 0, 0)
                              : IDirectDraw4_SetDisplayMode(l_dd4, ED_W, ED_H, bpps[b], 0, 0);
            if (SUCCEEDED(hr))
                for (i = 0; i < 4; i++) ed_level(vers[v], bpps[b], lv[i]);
        }
        check(SUCCEEDED(hr), "edges: exclusive %dx%d (%08lx)", ED_W, ED_H, hr);
        if (vers[v] == 7) {
            IDirectDraw7_RestoreDisplayMode(dd);
            IDirectDraw7_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
        } else {
            IDirectDraw4_RestoreDisplayMode(l_dd4);
            IDirectDraw4_SetCooperativeLevel(l_dd4, wnd, DDSCL_NORMAL);
        }
    }
out:
    if (!fs_io(NV50_IOCTL_SETTINGS_SET, &saved, sizeof saved, &got, sizeof got))
        check(FALSE, "edges: putting the settings back (SETTINGS_SET)");
    if (l_d3d2) IDirect3D2_Release(l_d3d2);
    if (l_d3d3) IDirect3D3_Release(l_d3d3);
    if (l_dd4) IDirectDraw4_Release(l_dd4);
    l_d3d2 = NULL;
    l_d3d3 = NULL;
    l_dd4 = NULL;
    if (dd1) IDirectDraw_Release(dd1);
    DestroyWindow(wnd);
}

void __stdcall start(void)
{
    HMODULE ddraw = LoadLibraryA("ddraw.dll");
    DDCREATEEX create = ddraw ? (DDCREATEEX)GetProcAddress(ddraw, "DirectDrawCreateEx") : NULL;
    LPDIRECTDRAW7 dd = NULL;
    LPDIRECT3D7 d3d = NULL;
    DDPIXELFORMAT p565;
    HRESULT hr;
    say("start (DX7 interfaces)");
    if (!create || FAILED(hr = create(NULL, (LPVOID *)&dd, &IID_IDirectDraw7, NULL))) {
        check(FALSE, "DirectDrawCreateEx");
        goto done;
    }
    IDirectDraw7_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL);
    if (FAILED(hr = IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (LPVOID *)&d3d))) {
        check(FALSE, "IDirect3D7 (%08lx)", hr);
        goto done;
    }
    if (lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 4, "fs16") == 0) {
        probe_fs16(dd, d3d);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 4 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 4, "fsaa") == 0) {
        say("fsaa (T10: forced full-screen antialiasing on a DX7 flip chain)");
        fsaa_tests(dd, d3d);
        edges_tests(ddraw, dd, d3d);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 5 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 5, "edges") == 0) {
        edges_tests(ddraw, dd, d3d);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 8 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 8, "backfill") == 0) {
        say("backfill (colour fills onto a DX7 flip chain's back buffer that Direct3D draws into)");
        backfill_tests(dd, d3d);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 5 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 5, "aniso") == 0) {
        phase = "D3";
        d3_aniso(dd, d3d);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 6 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 6, "legacy") == 0) {
        farplane7(dd, d3d);             /* the legacy scenes' far plane through IDirect3DDevice7 too */
        legacy_tests(ddraw);
        dither_tests(dd, d3d);
        dither_blend_tests(ddraw, dd, d3d, FALSE);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 7 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 7, "entries") == 0) {
        entries_tests(ddraw, dd, d3d);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 8 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 8, "exitlive") == 0) {
        /* a DX7 device and its target left alive at ExitProcess: DirectDraw's
         * cleanup (DDHELP) destroys the context through ContextDestroyAll */
        LPDIRECTDRAWSURFACE7 rt;
        LPDIRECT3DDEVICE7 dev = NULL;
        D3DRECT r;
        r.x1 = 0; r.y1 = 0; r.x2 = E_W; r.y2 = E_H;
        rt = surface(dd, E_W, E_H, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY, NULL, &hr);
        if (rt) hr = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, rt, &dev);
        check(rt && SUCCEEDED(hr), "exitlive: DX7 HAL device (%08lx)", hr);
        if (dev) {
            hr = IDirect3DDevice7_Clear(dev, 1, &r, D3DCLEAR_TARGET, 0x00102030, 1.0f, 0);
            check(SUCCEEDED(hr), "exitlive: Clear (%08lx); exiting with the device, the target and DirectDraw alive", hr);
        }
        say("done: %d failure(s)", fails);
        ExitProcess(fails ? 1 : 0);
    }
    if (lstrlenA(GetCommandLineA()) >= 6 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 6, "dither") == 0) {
        dither_tests(dd, d3d);
        dither_blend_tests(ddraw, dd, d3d, TRUE);
        blend_rule_tests(dd, d3d);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 4 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 4, "bump") == 0) {
        phase = "D3";
        d3_bump(dd, d3d);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 3 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 3, "fog") == 0) {
        tablefog_tests(dd, d3d);
        l_fog_only = TRUE;
        legacy_tests(ddraw);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 6 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 6, "zundef") == 0) {
        zundef_tests(dd, d3d);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 7 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 7, "palanim") == 0) {
        pal_tests(ddraw, dd, d3d, TRUE);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 8 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 8, "palprobe") == 0) {
        p_probe = TRUE;
        pal_tests(ddraw, dd, d3d, FALSE);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 4 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 4, " pal") == 0) {
        pal_tests(ddraw, dd, d3d, FALSE);
        IDirect3D7_Release(d3d);
        goto done;
    }
    if (lstrlenA(GetCommandLineA()) >= 4 && lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 4, "ckey") == 0) {
        d3_ckey(dd, d3d);
        l_ckey_only = TRUE;
        legacy_tests(ddraw);
        IDirect3D7_Release(d3d);
        goto done;
    }
    targets_and_clears(dd, d3d, NULL, "desktop format");
    ZeroMemory(&p565, sizeof p565);
    p565.dwSize = sizeof p565;
    p565.dwFlags = DDPF_RGB;
    p565.dwRGBBitCount = 16;
    p565.dwRBitMask = 0xF800;
    p565.dwGBitMask = 0x07E0;
    p565.dwBBitMask = 0x001F;
    targets_and_clears(dd, d3d, &p565, "R5G6B5");
    d2_scenes(dd, d3d);
    farplane7(dd, d3d);
    d3_scenes(dd, d3d);
    d4_scenes(dd, d3d);
    tablefog_tests(dd, d3d);
    zundef_tests(dd, d3d);
    legacy_tests(ddraw);
    dither_tests(dd, d3d);
    dither_blend_tests(ddraw, dd, d3d, FALSE);
    IDirect3D7_Release(d3d);
done:
    if (dd) IDirectDraw7_Release(dd);
    say("done: %d failure(s)", fails);
    ExitProcess(fails ? 1 : 0);
}
