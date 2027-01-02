/* SPDX-License-Identifier: MIT */
/*
 * d3d8test.c - checks of nv50hal.dll's DX8 path (hal32/design.md section 20).
 *
 * A DX8 HAL device (windowed, hardware vertex processing) draws into a
 * lockable render target with a D16 depth buffer; the target is read back
 * and compared with what the scene must give, computed on the CPU. The
 * scenes are built so that the expectation is exact: axis-aligned
 * rectangles on pixel edges in flat colours (D3D's fill rule makes their
 * coverage exact), and textures sampled at texel centres.
 *
 * What it covers is what D7 adds over the DX7 path (d3dtest): the
 * GetDriverInfo2 caps and format list as an application sees them
 * (GetDeviceCaps, CheckDeviceFormat), and the DX8 tokens: vertices from
 * user memory (DrawPrimitiveUP: SETSTREAMSOURCEUM + DRAWPRIMITIVE), from a
 * vertex buffer at an offset (SETSTREAMSOURCE), indexed with 16- and
 * 32-bit index buffers, a base vertex index and a minimum index
 * (SETINDICES + DRAWINDEXEDPRIMITIVE), DrawIndexedPrimitiveUP, every
 * primitive type, untransformed vertices through SetTransform and through
 * MultiplyTransform, the blend operations (D3DPMISCCAPS_BLENDOP), the
 * colour write mask (D3DPMISCCAPS_COLORWRITEENABLE), and the DX8 filter
 * numbers (D3DTEXF_*) for magnification and the mip filter. Vertex
 * declarations (fixed-function vertex shaders) over several streams, with
 * SKIP, a second texture-coordinate set and normals on their own stream.
 * State blocks (recorded, applied, captured, D3DSBT_ALL; MultiplyTransform
 * while recording is not recorded). A DrawPrimitiveUP array that ends at a
 * PAGE_NOACCESS page, with a stride shorter than the FVF.
 *
 * T9 (aniso_tests): anisotropic filtering at 1x..16x on a floor seen at a
 * steep angle, measured as the stripes' contrast in bands of rows, and
 * the level the driver's settings force (`d3d8test aniso` runs only it).
 *
 * `d3d8test draw`: D7, T9 and phase 6 without the parts that change the
 * driver's settings (T3's Present pacing, T9's forced level) and without
 * the full-screen exit, so that another 3D program can draw beside it
 * (docs/testing.md 3.3).
 *
 * Phase 6 (shader_tests): vertex shaders 1.1 (m4x4, a0.x, declaration
 * types and D3DVSD_CONST, oD0 saturation, oT0 into fixed-function
 * texturing, handle reuse, oFog, user clip planes in clip space), pixel
 * shaders 1.1-1.4 (modulate, the constant clamp, modifiers, co-issue,
 * cnd, lrp, texbem, texreg2ar, texm3x2tex, texkill, phase/texld/_x8,
 * texdepth, projected tex, texm3x3tex into a cube, a cube's face edges
 * under WRAP sampled LINEAR, Q8W8V8U8, fog after a shader) and state
 * blocks holding shaders and their constants, and the dither of a blended
 * draw behind a ps 1.1 (blend_dither_tests). Beside them: textures
 * released while the card still draws with them. The shaders are assembled
 * at build time from shaders.asm (tools/gen/d3dasm -h). Scenes known to
 * fail today print "FAIL(known: why)" and are counted apart.
 *
 * T10 (fsaa_tests, `d3d8test fsaa` only): multisampling, forced through
 * the driver's settings on a full-screen chain and explicit through
 * MultiSampleType where the format list offers it
 * (docs/history/plans/fsaa-plan.md F3/F5): the conformance triangle's edge
 * pixels against the sample table of core/msaa.c, MULTISAMPLEANTIALIAS FALSE,
 * a Lock between draws, what CheckDeviceMultiSampleType answers,
 * D3DRS_MULTISAMPLEMASK (each bit one sample on the application's targets, no
 * effect on a forced level), rectangles over the screen's top row and left
 * column in the full colour.
 *
 * ZBIAS (scene_zbias): coplanar rectangles at three depths, the offset
 * swept in eighths of a Z step on D16 and D24S8 ("info: ZBIAS ..."), a
 * decal on a tilted plane.
 *
 * Limits (limit_tests, `d3d8test limits` alone): a 4096x4096 texture
 * sampled across its whole range and at its far corner, WRAP at texel
 * indices +-8192 (MaxTextureRepeat), and GetAvailableTextureMem against
 * the video memory a texture and a render target take (memory_tests).
 *
 * Volume textures (volume_tests, `d3d8test volume` alone): every slice and
 * level of each format and of extreme sizes, filtering between slices and
 * between levels, addressing in the third direction, LockBox,
 * UpdateTexture, two volumes in a shader.
 *
 * Transparency antialiasing (taa_tests, `d3d8test taa` only): alpha to
 * coverage on alpha-tested draws with the driver's switch on, against
 * nv50_ms_a2c_mask (docs/history/plans/transparency-aa-plan.md TA2; its comment
 * below lists the scenes).
 *
 * Video (video_tests, `d3d8test video` alone): Max Payne 2's logo videos,
 * six textures given a whole new picture and drawn every frame over a
 * depth buffer never cleared (its comment below).
 *
 * Points (point_tests): D3DRS_POINTSIZE, PSIZE per vertex, the MIN/MAX
 * clamps, POINTSPRITEENABLE (the sprite coordinate's orientation),
 * POINTSCALEENABLE at three distances, and a vs 1.1 writing oPts; each
 * square measured ("info: points: ...").
 *
 * Every check prints one "d3d8test: ..." line where the driver logs
 * (common/tlog.h: port 0xE9 in the VM, $VM_DIR/debugcon.log; the VxD's
 * ring on a PC, NVLOG.EXE); failures contain "FAIL". The last line
 * counts them. Nothing on disk.
 */
#define COBJMACROS
#include <windows.h>
#include <d3d8.h>
#include "nv50core/api.h"
#include "../common/tlog.h"
#include "msaa.h"

#define W 128
#define H 128

static int fails, fails_known;
static const char *g_known;             /* set while a scene known to fail today runs: why */
static IDirect3D8 *g_d3d;
static IDirect3DDevice8 *g_dev;
static D3DFORMAT g_adapter_fmt;          /* the desktop's format (CheckDeviceFormat) */
static IDirect3DSurface8 *g_rt, *g_z;
static D3DFORMAT g_fmt;
static DWORD g_bpp;

static void say(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    tlog_say("d3d8test: ", buf);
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

/* ------------------------------------------------------------ images */

/* no C runtime: GCC turns zeroing loops into memset calls */
void *memset(void *d, int c, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    while (n--) *p++ = (BYTE)c;
    return d;
}

static DWORD want[H][W];                /* the expected image, X8R8G8B8 */
static BYTE anyok[H][W];                /* 1: any colour is right (on a sampling boundary) */

static void want_fill(DWORD c)
{
    int x, y;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) { want[y][x] = c; anyok[y][x] = 0; }
}

static void want_rect(int x0, int y0, int x1, int y1, DWORD c)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) want[y][x] = c;
}

/* the target's pixel as X8R8G8B8 (16 bpp: widened, low bits copied) */
static DWORD widen(DWORD p)
{
    DWORD r, g, b;
    if (g_bpp == 32) return p & 0x00FFFFFF;
    r = (p >> 11) & 31; g = (p >> 5) & 63; b = p & 31;
    return (r << 19 | (r >> 2) << 16) | (g << 10 | (g >> 4) << 8) | (b << 3 | b >> 2);
}

static DWORD narrow(DWORD c)            /* what the target can hold of c, widened again */
{
    if (g_bpp == 32) return c & 0x00FFFFFF;
    return widen(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
}

static int chan_diff(DWORD a, DWORD b)
{
    int d = 0, s;
    for (s = 0; s < 24; s += 8) {
        int x = (int)((a >> s) & 0xFF) - (int)((b >> s) & 0xFF);
        if (x < 0) x = -x;
        if (x > d) d = x;
    }
    return d;
}

/* compare the target with want[]; tol: per-channel difference allowed */
static void compare(const char *what, int tol)
{
    D3DLOCKED_RECT lr;
    int x, y, bad = 0, bx = 0, by = 0;
    DWORD got0 = 0, want0 = 0;
    HRESULT hr = IDirect3DSurface8_LockRect(g_rt, &lr, NULL, D3DLOCK_READONLY);
    if (FAILED(hr)) {
        check(FALSE, "%s: LockRect of the target failed (%08lx)", what, hr);
        return;
    }
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            const BYTE *p = (const BYTE *)lr.pBits + y * lr.Pitch + x * (g_bpp / 8);
            DWORD got = widen(g_bpp == 16 ? *(const WORD *)p : *(const DWORD *)p), w = narrow(want[y][x]);
            if (!anyok[y][x] && chan_diff(got, w) > tol) {
                if (!bad) { bx = x; by = y; got0 = got; want0 = w; }
                if (bad < 8) say("     %s: %d,%d is %06lx, want %06lx", what, x, y, got, w);
                bad++;
            }
        }
    IDirect3DSurface8_UnlockRect(g_rt);
    if (bad && g_known) {               /* a known failure: counted apart, not hidden */
        fails_known++;
        say("FAIL(known: %s) %s: %d pixels wrong, first at %d,%d: %06lx, want %06lx", g_known, what, bad, bx, by, got0,
            want0);
    } else if (bad) check(FALSE, "%s: %d pixels wrong, first at %d,%d: %06lx, want %06lx", what, bad, bx, by, got0, want0);
    else if (g_known) check(TRUE, "%s (marked a known failure for \"%s\": passes, drop the mark)", what, g_known);
    else check(TRUE, "%s", what);
}

/* ------------------------------------------------------------ device */

static void base_state(void)
{
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_BLENDOP, D3DBLENDOP_ADD);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_COLORWRITEENABLE, 0xF);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_SHADEMODE, D3DSHADE_FLAT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
}

static void clear(DWORD c)
{
    IDirect3DDevice8_Clear(g_dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, c, 1.0f, 0);
    want_fill(c);
}

static BOOL begin(void) { return SUCCEEDED(IDirect3DDevice8_BeginScene(g_dev)); }
static void end(void) { IDirect3DDevice8_EndScene(g_dev); }

/* ------------------------------------------------------------ vertices */

typedef struct { float x, y, z, rhw; DWORD c; } TLV;
#define TLV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE)
typedef struct { float x, y, z; DWORD c; } LV;
#define LV_FVF (D3DFVF_XYZ | D3DFVF_DIFFUSE)
typedef struct { float x, y, z, rhw; DWORD c; float u, v; } TTLV;
#define TTLV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1)

static TLV tv(float x, float y, DWORD c)
{
    TLV v;
    v.x = x; v.y = y; v.z = 0.5f; v.rhw = 1.0f; v.c = c;
    return v;
}

/* a rectangle as 6 list vertices, 4 strip vertices or 4 fan vertices
 * (the fan in corner order) */
static void rect_list(TLV *v, int x0, int y0, int x1, int y1, DWORD c)
{
    v[0] = tv((float)x0, (float)y0, c); v[1] = tv((float)x1, (float)y0, c); v[2] = tv((float)x0, (float)y1, c);
    v[3] = tv((float)x1, (float)y0, c); v[4] = tv((float)x1, (float)y1, c); v[5] = tv((float)x0, (float)y1, c);
}

static void rect_strip(TLV *v, int x0, int y0, int x1, int y1, DWORD c)
{
    v[0] = tv((float)x0, (float)y0, c); v[1] = tv((float)x1, (float)y0, c);
    v[2] = tv((float)x0, (float)y1, c); v[3] = tv((float)x1, (float)y1, c);
}

static void rect_fan(TLV *v, int x0, int y0, int x1, int y1, DWORD c)
{
    v[0] = tv((float)x0, (float)y0, c); v[1] = tv((float)x1, (float)y0, c);
    v[2] = tv((float)x1, (float)y1, c); v[3] = tv((float)x0, (float)y1, c);
}

/* the three rectangles every vertex-source scene draws */
#define R1 8, 8, 40, 30, 0x00FF0000
#define R2 50, 20, 100, 60, 0x0000FF00
#define R3 20, 70, 90, 120, 0x000000FF

static void want_three(void)
{
    want_fill(0x00202020);
    want_rect(R1);
    want_rect(R2);
    want_rect(R3);
}

/* user memory: list, strip and fan, one DrawPrimitiveUP each */
static void scene_up(void)
{
    TLV l[6], s[4], f[4];
    rect_list(l, R1);
    rect_strip(s, R2);
    rect_fan(f, R3);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, l, sizeof(TLV));
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, s, sizeof(TLV));
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLEFAN, 2, f, sizeof(TLV));
}

static IDirect3DVertexBuffer8 *make_vb(const void *data, UINT bytes, DWORD fvf, D3DPOOL pool)
{
    IDirect3DVertexBuffer8 *vb = NULL;
    BYTE *p;
    if (FAILED(IDirect3DDevice8_CreateVertexBuffer(g_dev, bytes, D3DUSAGE_WRITEONLY, fvf, pool, &vb))) return NULL;
    if (FAILED(IDirect3DVertexBuffer8_Lock(vb, 0, bytes, &p, 0))) {
        IDirect3DVertexBuffer8_Release(vb);
        return NULL;
    }
    CopyMemory(p, data, bytes);
    IDirect3DVertexBuffer8_Unlock(vb);
    return vb;
}

static IDirect3DIndexBuffer8 *make_ib(const void *data, UINT bytes, D3DFORMAT f)
{
    IDirect3DIndexBuffer8 *ib = NULL;
    BYTE *p;
    if (FAILED(IDirect3DDevice8_CreateIndexBuffer(g_dev, bytes, D3DUSAGE_WRITEONLY, f, D3DPOOL_DEFAULT, &ib))) return NULL;
    if (FAILED(IDirect3DIndexBuffer8_Lock(ib, 0, bytes, &p, 0))) {
        IDirect3DIndexBuffer8_Release(ib);
        return NULL;
    }
    CopyMemory(p, data, bytes);
    IDirect3DIndexBuffer8_Unlock(ib);
    return ib;
}

/* one vertex buffer with junk before each rectangle: DrawPrimitive's
 * StartVertex must skip it */
static BOOL scene_vb(void)
{
    TLV v[3 + 6 + 2 + 4 + 5 + 4];
    IDirect3DVertexBuffer8 *vb;
    int i;
    for (i = 0; i < (int)(sizeof v / sizeof v[0]); i++) v[i] = tv(0, 0, 0x00FFFFFF);     /* junk: would draw white */
    v[0] = tv(0, 0, 0x00FFFFFF); v[1] = tv(127, 0, 0x00FFFFFF); v[2] = tv(0, 127, 0x00FFFFFF);
    rect_list(v + 3, R1);
    rect_strip(v + 11, R2);
    rect_fan(v + 20, R3);
    vb = make_vb(v, sizeof v, TLV_FVF, D3DPOOL_DEFAULT);
    if (!vb) return FALSE;
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, vb, sizeof(TLV));
    IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLELIST, 3, 2);
    IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLESTRIP, 11, 2);
    IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLEFAN, 20, 2);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, NULL, 0);
    IDirect3DVertexBuffer8_Release(vb);
    return TRUE;
}

/* indexed: the three rectangles' 12 corners after 5 junk vertices; the
 * draws use BaseVertexIndex 5 and index ranges that start above 0 */
static BOOL scene_indexed(BOOL i32)
{
    TLV v[5 + 12];
    WORD i16[6 + 4 + 4 + 3];
    DWORD i32v[6 + 4 + 4 + 3];
    IDirect3DVertexBuffer8 *vb;
    IDirect3DIndexBuffer8 *ib;
    static const WORD idx[] = { 9, 9, 9,                    /* junk indices skipped by StartIndex */
                                0, 1, 2, 1, 3, 2,           /* R1 list (corners 0..3) */
                                4, 5, 6, 7,                 /* R2 strip (4..7) */
                                8, 9, 10, 11 };             /* R3 fan (8..11) */
    int i;
    TLV s[4];
    for (i = 0; i < 5; i++) v[i] = tv(0, 0, 0x00FFFFFF);
    rect_strip(s, R1);
    for (i = 0; i < 4; i++) v[5 + i] = s[i];
    rect_strip(v + 9, R2);
    rect_fan(v + 13, R3);
    for (i = 0; i < 17; i++) { i16[i] = idx[i]; i32v[i] = idx[i]; }
    vb = make_vb(v, sizeof v, TLV_FVF, D3DPOOL_DEFAULT);
    ib = i32 ? make_ib(i32v, sizeof i32v, D3DFMT_INDEX32) : make_ib(i16, sizeof i16, D3DFMT_INDEX16);
    if (!vb || !ib) {
        if (vb) IDirect3DVertexBuffer8_Release(vb);
        if (ib) IDirect3DIndexBuffer8_Release(ib);
        return FALSE;
    }
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, vb, sizeof(TLV));
    IDirect3DDevice8_SetIndices(g_dev, ib, 5);
    IDirect3DDevice8_DrawIndexedPrimitive(g_dev, D3DPT_TRIANGLELIST, 0, 4, 3, 2);
    IDirect3DDevice8_DrawIndexedPrimitive(g_dev, D3DPT_TRIANGLESTRIP, 4, 4, 9, 2);
    IDirect3DDevice8_DrawIndexedPrimitive(g_dev, D3DPT_TRIANGLEFAN, 8, 4, 13, 2);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, NULL, 0);
    IDirect3DDevice8_SetIndices(g_dev, NULL, 0);
    IDirect3DVertexBuffer8_Release(vb);
    IDirect3DIndexBuffer8_Release(ib);
    return TRUE;
}

/* DrawIndexedPrimitiveUP: indices into user-memory vertices, MinIndex 2 */
static void scene_indexed_up(void)
{
    TLV v[2 + 4];
    static const WORD idx[] = { 2, 3, 4, 3, 5, 4 };
    v[0] = tv(0, 0, 0x00FFFFFF); v[1] = tv(0, 0, 0x00FFFFFF);
    rect_strip(v + 2, R1);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DrawIndexedPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, 4, 2, idx, D3DFMT_INDEX16, v, sizeof(TLV));
    rect_strip(v + 2, R2);
    IDirect3DDevice8_DrawIndexedPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, 4, 2, idx, D3DFMT_INDEX16, v, sizeof(TLV));
    rect_strip(v + 2, R3);
    IDirect3DDevice8_DrawIndexedPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, 4, 2, idx, D3DFMT_INDEX16, v, sizeof(TLV));
}

/* points and lines: one-pixel points just off the pixel centres (D3D's
 * centres are at integers; a point at x.5 lies on the edge between two
 * pixels and either may be lit, as d3dtest's offsets avoid); a horizontal
 * line from x0 to x1 covers [x0, x1) of its row */
static void scene_points_lines(void)
{
    TLV p[4], l[4];
    p[0] = tv(10.1f, 10.17f, 0x00FF0000); p[1] = tv(20.1f, 10.17f, 0x0000FF00);
    p[2] = tv(30.1f, 12.17f, 0x000000FF); p[3] = tv(40.1f, 14.17f, 0x00FFFF00);
    TLV s[3];
    /* on the row's pixel centres (D3D: integer coordinates) */
    l[0] = tv(10.0f, 40.0f, 0x00FF00FF); l[1] = tv(60.0f, 40.0f, 0x00FF00FF);
    l[2] = tv(10.0f, 50.0f, 0x0000FFFF); l[3] = tv(90.0f, 50.0f, 0x0000FFFF);
    s[0] = tv(10.0f, 60.0f, 0x00FFFFFF); s[1] = tv(40.0f, 60.0f, 0x00FFFFFF); s[2] = tv(70.0f, 60.0f, 0x00FFFFFF);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 4, p, sizeof(TLV));
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_LINELIST, 2, l, sizeof(TLV));
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_LINESTRIP, 2, s, sizeof(TLV));
    want_fill(0x00202020);
    want[10][10] = 0x00FF0000; want[10][20] = 0x0000FF00; want[12][30] = 0x000000FF; want[14][40] = 0x00FFFF00;
    want_rect(10, 40, 60, 41, 0x00FF00FF);
    want_rect(10, 50, 90, 51, 0x0000FFFF);
    want_rect(10, 60, 70, 61, 0x00FFFFFF);
}

/* Clears in two viewports, each after drawing in the other, as the DX8.1
 * SDK's Cull draws its two views: left half (clear, a rectangle), right
 * half (clear, a rectangle), left half again. The HAL's clear rectangle is
 * also bounded by VIEWPORT_HORIZ(0) (hal32/design.md 16, "Clears"): with
 * the last draw's viewport there, the right half kept the scene's grey and
 * the left half the first clear's red */
static void scene_vp_clear(void)
{
    D3DVIEWPORT8 vp;
    TLV l[6];
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    vp.X = 0; vp.Y = 0; vp.Width = W / 2; vp.Height = H; vp.MinZ = 0.0f; vp.MaxZ = 1.0f;
    IDirect3DDevice8_SetViewport(g_dev, &vp);
    IDirect3DDevice8_Clear(g_dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0x00800000, 1.0f, 0);
    rect_list(l, 8, 8, 40, 30, 0x00FF0000);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, l, sizeof(TLV));
    vp.X = W / 2;
    IDirect3DDevice8_SetViewport(g_dev, &vp);
    IDirect3DDevice8_Clear(g_dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0x00008000, 1.0f, 0);
    rect_list(l, 72, 70, 120, 100, 0x000000FF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, l, sizeof(TLV));
    vp.X = 0;
    IDirect3DDevice8_SetViewport(g_dev, &vp);
    IDirect3DDevice8_Clear(g_dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0x00404040, 1.0f, 0);
    rect_list(l, 8, 40, 50, 60, 0x00FFFF00);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, l, sizeof(TLV));
    vp.Width = W;                       /* the whole target again for the next scene */
    IDirect3DDevice8_SetViewport(g_dev, &vp);
    want_fill(0x00404040);
    want_rect(W / 2, 0, W, H, 0x00008000);
    want_rect(72, 70, 120, 100, 0x000000FF);
    want_rect(8, 40, 50, 60, 0x00FFFF00);
}

/* the depth test on the D16 buffer: far red, near blue over its right
 * half, then green between them over both: green shows over red only */
static void scene_depth(void)
{
    TLV v[6];
    int k;
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZWRITEENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZFUNC, D3DCMP_LESS);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    rect_list(v, 10, 10, 110, 110, 0x00FF0000);
    for (k = 0; k < 6; k++) v[k].z = 0.8f;
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    rect_list(v, 60, 10, 110, 110, 0x000000FF);
    for (k = 0; k < 6; k++) v[k].z = 0.2f;
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    rect_list(v, 30, 40, 90, 80, 0x0000FF00);
    for (k = 0; k < 6; k++) v[k].z = 0.5f;
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZENABLE, FALSE);
    want_fill(0x00202020);
    want_rect(10, 10, 60, 110, 0x00FF0000);
    want_rect(60, 10, 110, 110, 0x000000FF);
    want_rect(30, 40, 60, 80, 0x0000FF00);
}

/* Wine d3d8 visual.c depth_clamp_test, scaled to the target: the
 * viewport's MaxZ 7.5, the Z buffer cleared to 1.0, LESSEQUAL with
 * writes. XYZRHW quads at z 5 (the whole target, blue) and 10 (a band,
 * yellow) with CLIPPING FALSE, at 5 and 10 (two white squares) with
 * CLIPPING TRUE; XYZ quads at z 10 under identity matrices with CLIPPING
 * FALSE (green) and TRUE (red). Windows without D3DPMISCCAPS_CLIPTLVERTS
 * (the HAL offers none) draws every XYZRHW quad, its depth clamped to
 * [0, 1], and clips the XYZ ones beyond the far plane (hal32/design.md
 * 14, "Depths outside [0, 1] and the far plane") */
static void scene_depth_clamp(void)
{
    static const float q[4][5] = {      /* x0 y0 x1 y1 z */
        { 0, 0, W, H, 5.0f }, { 0, 60, W, 72, 10.0f }, { 22, 22, 42, 42, 5.0f }, { 8, 8, 22, 22, 10.0f } };
    static const DWORD qc[4] = { 0x00002B7F, 0x00F9E814, 0x00FFFFFF, 0x00FFFFFF };
    static const float lq[2][4] = { { -0.5f, 0.5f, 0.5f, -0.5f }, { -1.0f, 0.5f, 1.0f, 0.25f } };
    D3DVIEWPORT8 vp;
    D3DMATRIX m;
    TLV v[6];
    LV l[4];
    int i, k;
    vp.X = 0; vp.Y = 0; vp.Width = W; vp.Height = H; vp.MinZ = 0.0f; vp.MaxZ = 7.5f;
    IDirect3DDevice8_SetViewport(g_dev, &vp);
    IDirect3DDevice8_Clear(g_dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0x0000FF00, 1.0f, 0);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZWRITEENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    for (i = 0; i < 4; i++) {
        IDirect3DDevice8_SetRenderState(g_dev, D3DRS_CLIPPING, i >= 2);
        rect_list(v, (int)q[i][0], (int)q[i][1], (int)q[i][2], (int)q[i][3], qc[i]);
        for (k = 0; k < 6; k++) v[k].z = q[i][4];
        IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    }
    ZeroMemory(&m, sizeof m);
    m._11 = m._22 = m._33 = m._44 = 1.0f;
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &m);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_VIEW, &m);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_PROJECTION, &m);
    IDirect3DDevice8_SetVertexShader(g_dev, LV_FVF);
    for (i = 0; i < 2; i++) {
        IDirect3DDevice8_SetRenderState(g_dev, D3DRS_CLIPPING, i);
        for (k = 0; k < 4; k++) {
            l[k].x = (k & 1) ? lq[i][2] : lq[i][0];
            l[k].y = (k & 2) ? lq[i][3] : lq[i][1];
            l[k].z = 10.0f;
            l[k].c = i ? 0x00F91414 : 0x0014F914;
        }
        IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, l, sizeof(LV));
    }
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_CLIPPING, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZENABLE, FALSE);
    vp.MaxZ = 1.0f;
    IDirect3DDevice8_SetViewport(g_dev, &vp);
    want_fill(qc[0]);
    for (i = 1; i < 4; i++) want_rect((int)q[i][0], (int)q[i][1], (int)q[i][2], (int)q[i][3], qc[i]);
}

/* 32-bit indices above 0xFFFF, with the loose range applications pass
 * (MinIndex 0, NumVertices the whole buffer): R1 from vertices 70000+ */
static BOOL scene_bigindex(void)
{
    enum { NV = 70004 };
    static const DWORD idx[6] = { 70000, 70001, 70002, 70001, 70003, 70002 };
    IDirect3DVertexBuffer8 *vb = NULL;
    IDirect3DIndexBuffer8 *ib;
    TLV *p, s[4];
    int i;
    if (FAILED(IDirect3DDevice8_CreateVertexBuffer(g_dev, NV * sizeof(TLV), D3DUSAGE_WRITEONLY, TLV_FVF, D3DPOOL_DEFAULT,
                                                   &vb)))
        return FALSE;
    if (FAILED(IDirect3DVertexBuffer8_Lock(vb, 0, 0, (BYTE **)&p, 0))) {
        IDirect3DVertexBuffer8_Release(vb);
        return FALSE;
    }
    for (i = 0; i < NV; i++) p[i] = tv(0, 0, 0x00FFFFFF);
    rect_strip(s, R1);
    for (i = 0; i < 4; i++) p[70000 + i] = s[i];
    IDirect3DVertexBuffer8_Unlock(vb);
    ib = make_ib(idx, sizeof idx, D3DFMT_INDEX32);
    if (!ib) {
        IDirect3DVertexBuffer8_Release(vb);
        return FALSE;
    }
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, vb, sizeof(TLV));
    IDirect3DDevice8_SetIndices(g_dev, ib, 0);
    IDirect3DDevice8_DrawIndexedPrimitive(g_dev, D3DPT_TRIANGLELIST, 0, NV, 0, 2);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, NULL, 0);
    IDirect3DDevice8_SetIndices(g_dev, NULL, 0);
    IDirect3DVertexBuffer8_Release(vb);
    IDirect3DIndexBuffer8_Release(ib);
    want_fill(0x00202020);
    want_rect(R1);
    return TRUE;
}

/* untransformed vertices: an orthographic projection that maps x, y in
 * [0, W] x [0, H] onto the target, y down, through world * view * proj */
static void ortho(D3DMATRIX *m)
{
    ZeroMemory(m, sizeof *m);
    m->_11 = 2.0f / W;
    m->_22 = -2.0f / H;
    m->_33 = 1.0f;
    m->_41 = -1.0f;
    m->_42 = 1.0f;
    m->_44 = 1.0f;
}

static void ident(D3DMATRIX *m)
{
    ZeroMemory(m, sizeof *m);
    m->_11 = m->_22 = m->_33 = m->_44 = 1.0f;
}

static LV lv(float x, float y, DWORD c)
{
    LV v;
    v.x = x; v.y = y; v.z = 0.5f; v.c = c;
    return v;
}

/* world = translate (6, 4), then scale 2: v' = (v + t) * 2. Set
 * directly, or as the scale with MultiplyTransform by the translation,
 * which gives translation * scale only in the right order (the other
 * order puts everything 6, 4 pixels off) */
static void scene_tnl(BOOL multiply)
{
    D3DMATRIX w, p, i, t, sc;
    LV v[6];
    int k;
    ident(&i);
    ident(&t);
    t._41 = 6.0f;
    t._42 = 4.0f;
    ident(&sc);
    sc._11 = sc._22 = 2.0f;
    w = sc;                             /* t * sc */
    w._41 = 12.0f;
    w._42 = 8.0f;
    ortho(&p);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_VIEW, &i);
    if (multiply) {
        IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &sc);
        IDirect3DDevice8_MultiplyTransform(g_dev, D3DTS_WORLD, &t);
        IDirect3DDevice8_SetTransform(g_dev, D3DTS_PROJECTION, &i);
        IDirect3DDevice8_MultiplyTransform(g_dev, D3DTS_PROJECTION, &p);
    } else {
        IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &w);
        IDirect3DDevice8_SetTransform(g_dev, D3DTS_PROJECTION, &p);
    }
    IDirect3DDevice8_SetVertexShader(g_dev, LV_FVF);
    {
        static const int r[3][4] = { { 4, 4, 20, 15 }, { 25, 10, 50, 30 }, { 10, 35, 45, 58 } };
        static const DWORD col[3] = { 0x00FF0000, 0x0000FF00, 0x000000FF };
        for (k = 0; k < 3; k++) {
            float x0 = (float)r[k][0], y0 = (float)r[k][1], x1 = (float)r[k][2], y1 = (float)r[k][3];
            v[0] = lv(x0, y0, col[k]); v[1] = lv(x1, y0, col[k]); v[2] = lv(x0, y1, col[k]);
            v[3] = lv(x1, y0, col[k]); v[4] = lv(x1, y1, col[k]); v[5] = lv(x0, y1, col[k]);
            IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(LV));
        }
    }
    want_fill(0x00202020);
    want_rect((4 + 6) * 2, (4 + 4) * 2, (20 + 6) * 2, (15 + 4) * 2, 0x00FF0000);
    want_rect((25 + 6) * 2, (10 + 4) * 2, (50 + 6) * 2, (30 + 4) * 2, 0x0000FF00);
    want_rect((10 + 6) * 2, (35 + 4) * 2, (45 + 6) * 2, (58 + 4) * 2, 0x000000FF);
}

/* ------------------------------------------------------------ lighting */

static DWORD g_arg;                     /* a scene's parameter (run() takes none) */

/* a quad facing the viewer (normal toward -z), lit by one directional
 * light shining along +z with diffuse (0.5, 0.75, 1.0), material diffuse
 * white, ambient black: (128, 191, 255). The light has index 1000 (DX8
 * programs number lights freely; the HAL once kept only indices below
 * 32). g_arg 0: the light is switched off again: black. */
typedef struct { float x, y, z, nx, ny, nz; } NV;
#define NV_FVF (D3DFVF_XYZ | D3DFVF_NORMAL)
static void scene_light(void)
{
    D3DMATRIX i, p;
    D3DLIGHT8 l;
    D3DMATERIAL8 m;
    NV v[4];
    int k;
    ident(&i);
    ortho(&p);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &i);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_VIEW, &i);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_PROJECTION, &p);
    ZeroMemory(&m, sizeof m);
    m.Diffuse.r = m.Diffuse.g = m.Diffuse.b = m.Diffuse.a = 1.0f;
    IDirect3DDevice8_SetMaterial(g_dev, &m);
    ZeroMemory(&l, sizeof l);
    l.Type = D3DLIGHT_DIRECTIONAL;
    l.Diffuse.r = 0.5f; l.Diffuse.g = 0.75f; l.Diffuse.b = 1.0f; l.Diffuse.a = 1.0f;
    l.Direction.z = 1.0f;
    IDirect3DDevice8_SetLight(g_dev, 1000, &l);
    IDirect3DDevice8_LightEnable(g_dev, 1000, TRUE);
    if (!g_arg) IDirect3DDevice8_LightEnable(g_dev, 1000, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_LIGHTING, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_AMBIENT, 0);
    for (k = 0; k < 4; k++) { v[k].z = 0.5f; v[k].nx = v[k].ny = 0; v[k].nz = -1.0f; }
    v[0].x = 20; v[0].y = 20; v[1].x = 100; v[1].y = 20; v[2].x = 20; v[2].y = 100; v[3].x = 100; v[3].y = 100;
    IDirect3DDevice8_SetVertexShader(g_dev, NV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(NV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_LightEnable(g_dev, 1000, FALSE);
    want_fill(0x00202020);
    want_rect(20, 20, 100, 100, g_arg ? 0x0080BFFF : 0x00000000);
}

/* ------------------------------------------------------------ blending */

static DWORD sat(int v) { return v < 0 ? 0 : v > 255 ? 255 : (DWORD)v; }

static DWORD blend_expect(DWORD dst, DWORD src, DWORD op)
{
    DWORD out = 0;
    int s;
    for (s = 0; s < 24; s += 8) {
        int a = (int)((src >> s) & 0xFF), b = (int)((dst >> s) & 0xFF), r;
        switch (op) {
        case D3DBLENDOP_ADD: r = a + b; break;
        case D3DBLENDOP_SUBTRACT: r = a - b; break;
        case D3DBLENDOP_REVSUBTRACT: r = b - a; break;
        case D3DBLENDOP_MIN: r = a < b ? a : b; break;
        default: r = a > b ? a : b; break;
        }
        out |= sat(r) << s;
    }
    return out;
}

/* source ONE, destination ONE, one rectangle per operation over a
 * background of two colours (left and right half) */
static void scene_blendop(DWORD op)
{
    TLV v[6];
    DWORD bg1 = 0x00406080, bg2 = 0x00C0A020, src = 0x00805030;
    rect_list(v, 0, 0, W / 2, H, bg1);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    rect_list(v, W / 2, 0, W, H, bg2);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHABLENDENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_SRCBLEND, D3DBLEND_ONE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_DESTBLEND, D3DBLEND_ONE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_BLENDOP, op);
    rect_list(v, 16, 16, 112, 112, src);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_BLENDOP, D3DBLENDOP_ADD);
    want_rect(0, 0, W / 2, H, bg1);
    want_rect(W / 2, 0, W, H, bg2);
    want_rect(16, 16, W / 2, 112, blend_expect(bg1, src, op));
    want_rect(W / 2, 16, 112, 112, blend_expect(bg2, src, op));
}

/* the colour write mask: one channel (or two) of a white rectangle reach
 * the target */
static void scene_colorwrite(DWORD mask)
{
    TLV v[6];
    DWORD keep = 0x00406080, out = keep;
    if (mask & D3DCOLORWRITEENABLE_RED) out |= 0x00FF0000;
    if (mask & D3DCOLORWRITEENABLE_GREEN) out |= 0x0000FF00;
    if (mask & D3DCOLORWRITEENABLE_BLUE) out |= 0x000000FF;
    rect_list(v, 0, 0, W, H, keep);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_COLORWRITEENABLE, mask);
    rect_list(v, 20, 30, 100, 90, 0x00FFFFFF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_COLORWRITEENABLE, 0xF);
    want_fill(keep);
    want_rect(20, 30, 100, 90, out);
}

/* ------------------------------------------------------------ textures */

static WORD to565(DWORD c) { return (WORD)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F)); }
static WORD to1555(DWORD c) { return (WORD)(0x8000 | ((c >> 9) & 0x7C00) | ((c >> 6) & 0x03E0) | ((c >> 3) & 0x001F)); }
static WORD to4444(DWORD c) { return (WORD)(0xF000 | ((c >> 12) & 0x0F00) | ((c >> 8) & 0x00F0) | ((c >> 4) & 0x000F)); }

/* f: A8R8G8B8, R5G6B5, A1R5G5B5 or A4R4G4B4 */
static IDirect3DTexture8 *make_tex_fmt(D3DFORMAT f, UINT w, UINT h, UINT levels, DWORD (*texel)(UINT l, UINT x, UINT y))
{
    IDirect3DTexture8 *t = NULL;
    UINT l;
    if (FAILED(IDirect3DDevice8_CreateTexture(g_dev, w, h, levels, 0, f, D3DPOOL_MANAGED, &t))) return NULL;
    for (l = 0; l < levels; l++) {
        D3DLOCKED_RECT lr;
        UINT x, y, lw = w >> l ? w >> l : 1, lh = h >> l ? h >> l : 1;
        if (FAILED(IDirect3DTexture8_LockRect(t, l, &lr, NULL, 0))) {
            IDirect3DTexture8_Release(t);
            return NULL;
        }
        for (y = 0; y < lh; y++)
            for (x = 0; x < lw; x++) {
                BYTE *p = (BYTE *)lr.pBits + y * lr.Pitch;
                DWORD c = texel(l, x, y);
                if (f == D3DFMT_R5G6B5) ((WORD *)p)[x] = to565(c);
                else if (f == D3DFMT_A1R5G5B5) ((WORD *)p)[x] = to1555(c);
                else if (f == D3DFMT_A4R4G4B4) ((WORD *)p)[x] = to4444(c);
                else ((DWORD *)p)[x] = c;
            }
        IDirect3DTexture8_UnlockRect(t, l);
    }
    return t;
}

static IDirect3DTexture8 *make_tex(UINT w, UINT h, UINT levels, DWORD (*texel)(UINT l, UINT x, UINT y))
{
    return make_tex_fmt(D3DFMT_A8R8G8B8, w, h, levels, texel);
}

static const DWORD checker[4] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00 };
static DWORD tx_checker(UINT l, UINT x, UINT y) { (void)l; return checker[(x + 2 * y) & 3]; }
static const DWORD level_col[3] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF };
static DWORD tx_levels(UINT l, UINT x, UINT y) { (void)x; (void)y; return level_col[l < 3 ? l : 2]; }

static TTLV ttv(float x, float y, float u, float v)
{
    TTLV t;
    t.x = x; t.y = y; t.z = 0.5f; t.rhw = 1.0f; t.c = 0xFFFFFFFF; t.u = u; t.v = v;
    return t;
}

static void tex_quad(float x0, float y0, float x1, float y1)
{
    TTLV v[4];
    v[0] = ttv(x0, y0, 0, 0); v[1] = ttv(x1, y0, 1, 0); v[2] = ttv(x0, y1, 0, 1); v[3] = ttv(x1, y1, 1, 1);
    IDirect3DDevice8_SetVertexShader(g_dev, TTLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(TTLV));
}

static void tex_stage(IDirect3DTexture8 *t, DWORD mag, DWORD min, DWORD mip)
{
    IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)t);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAGFILTER, mag);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MINFILTER, min);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MIPFILTER, mip);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
}

/* a 4x4 checker magnified 16 times with D3DTEXF_POINT: exact blocks */
static void scene_mag_point(IDirect3DTexture8 *t)
{
    int x, y;
    tex_stage(t, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE);
    tex_quad(0, 0, 64, 64);
    want_fill(0x00202020);
    for (y = 0; y < 64; y++)
        for (x = 0; x < 64; x++) want[y][x] = tx_checker(0, x / 16, y / 16) & 0x00FFFFFF;
}

/* the same with D3DTEXF_LINEAR: block centres keep the texel colour (the
 * runtime is told LINEAR = 2, which in DX7 numbering is LINEAR as well,
 * so this checks the filter reaches the sampler at all); between them the
 * colours mix, so a POINT result fails the second check */
static void mag_linear(IDirect3DTexture8 *t)
{
    D3DLOCKED_RECT lr;
    DWORD c, mixed;
    tex_stage(t, D3DTEXF_LINEAR, D3DTEXF_LINEAR, D3DTEXF_NONE);
    clear(0x00202020);
    if (!begin()) return;
    tex_quad(0, 0, 64, 64);
    end();
    if (FAILED(IDirect3DSurface8_LockRect(g_rt, &lr, NULL, D3DLOCK_READONLY))) {
        check(FALSE, "magnify LINEAR: LockRect failed");
        return;
    }
    #define PX(x, y) widen(g_bpp == 16 ? ((const WORD *)((const BYTE *)lr.pBits + (y) * lr.Pitch))[x] \
                                       : ((const DWORD *)((const BYTE *)lr.pBits + (y) * lr.Pitch))[x])
    c = PX(24, 24);                     /* centre of texel (1, 1) */
    mixed = PX(16, 24);                 /* on the edge between texels (0, 1) and (1, 1) */
    IDirect3DSurface8_UnlockRect(g_rt);
    check(chan_diff(c, narrow(tx_checker(0, 1, 1))) <= 8, "magnify D3DTEXF_LINEAR: texel centre %06lx (want %06lx)", c,
          narrow(tx_checker(0, 1, 1) & 0x00FFFFFF));
    check(chan_diff(mixed, narrow(tx_checker(0, 0, 1))) > 32 && chan_diff(mixed, narrow(tx_checker(0, 1, 1))) > 32,
          "magnify D3DTEXF_LINEAR: between two texels %06lx is a mix", mixed);
}

/* a 64x64 texture with three coloured levels drawn at 32x32: level 1 */
static void scene_mip(IDirect3DTexture8 *t, DWORD mip)
{
    tex_stage(t, D3DTEXF_POINT, D3DTEXF_POINT, mip);
    tex_quad(0, 0, 32, 32);
    want_fill(0x00202020);
    want_rect(0, 0, 32, 32, (mip == D3DTEXF_NONE ? level_col[0] : level_col[1]) & 0x00FFFFFF);
}

/* D3DTEXF_LINEAR between levels: drawn at 45 of 64 texels (LOD about
 * 0.5) the colour mixes level 0 (red) and level 1 (green); D3DTEXF_POINT
 * gives one of them (a mip filter read as DX7's POINT/NONE fails) */
static void mip_between(IDirect3DTexture8 *t)
{
    D3DLOCKED_RECT lr;
    DWORD c[2];
    int k;
    for (k = 0; k < 2; k++) {
        tex_stage(t, D3DTEXF_POINT, D3DTEXF_POINT, k ? D3DTEXF_LINEAR : D3DTEXF_POINT);
        clear(0x00202020);
        if (!begin()) return;
        tex_quad(0, 0, 45, 45);
        end();
        if (FAILED(IDirect3DSurface8_LockRect(g_rt, &lr, NULL, D3DLOCK_READONLY))) {
            check(FALSE, "mip between levels: LockRect failed");
            return;
        }
        c[k] = widen(g_bpp == 16 ? ((const WORD *)((const BYTE *)lr.pBits + 22 * lr.Pitch))[22]
                                 : ((const DWORD *)((const BYTE *)lr.pBits + 22 * lr.Pitch))[22]);
        IDirect3DSurface8_UnlockRect(g_rt);
    }
    check((((c[0] >> 16) & 0xFF) > 0xE0) != (((c[0] >> 8) & 0xFF) > 0xE0),
          "mip filter D3DTEXF_POINT at LOD 0.5: one level (%06lx)", c[0]);
    check(((c[1] >> 16) & 0xFF) > 0x30 && ((c[1] >> 16) & 0xFF) < 0xD0 && ((c[1] >> 8) & 0xFF) > 0x30 &&
          ((c[1] >> 8) & 0xFF) < 0xD0, "mip filter D3DTEXF_LINEAR at LOD 0.5: levels 0 and 1 mixed (%06lx)", c[1]);
}

/* ------------------------------------------------------------ cube maps */

static void run(void (*s)(void), const char *name, int tol);
static void (*g_after)(void);           /* run(): called after the comparison, then cleared */

/* A cube texture with mip levels in format f: face k, level l a solid
 * colour; drawn as 8 quads (face centres along +-X/Y/Z at level 0 and
 * level 1 by minification) with 3D texture coordinates, point sampled. */
static DWORD cube_col(DWORD f, DWORD l)
{
    static const DWORD c[6] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00, 0xFFFF00FF, 0xFF00FFFF };
    DWORD v = c[f];
    return l ? (v & 0xFF808080) | 0x00404040 : v;   /* level 1: the same hue, other values */
}

static IDirect3DCubeTexture8 *make_cube(D3DFORMAT fmt, UINT size)
{
    IDirect3DCubeTexture8 *t = NULL;
    DWORD f, l, x, y;
    if (FAILED(IDirect3DDevice8_CreateCubeTexture(g_dev, size, 2, 0, fmt, D3DPOOL_MANAGED, &t))) return NULL;
    for (f = 0; f < 6; f++)
        for (l = 0; l < 2; l++) {
            D3DLOCKED_RECT lr;
            DWORD n = size >> l, c = cube_col(f, l);
            if (FAILED(IDirect3DCubeTexture8_LockRect(t, (D3DCUBEMAP_FACES)f, l, &lr, NULL, 0))) {
                IDirect3DCubeTexture8_Release(t);
                return NULL;
            }
            if (fmt == D3DFMT_DXT1) {           /* 4x4 blocks: colour0 = colour1, all indices 0 */
                for (y = 0; y < (n + 3) / 4; y++)
                    for (x = 0; x < (n + 3) / 4; x++) {
                        WORD *b = (WORD *)((BYTE *)lr.pBits + y * lr.Pitch + x * 8);
                        b[0] = b[1] = to565(c);
                        b[2] = b[3] = 0;
                    }
            } else if (fmt == D3DFMT_DXT2 || fmt == D3DFMT_DXT3 || fmt == D3DFMT_DXT4 || fmt == D3DFMT_DXT5) {
                /* 16-byte blocks: an opaque alpha block (DXT2/3: all
                 * nibbles 15; DXT4/5: alpha0 = alpha1 = 255, indices 0),
                 * then the colour block as in DXT1 */
                for (y = 0; y < (n + 3) / 4; y++)
                    for (x = 0; x < (n + 3) / 4; x++) {
                        WORD *b = (WORD *)((BYTE *)lr.pBits + y * lr.Pitch + x * 16);
                        if (fmt == D3DFMT_DXT2 || fmt == D3DFMT_DXT3) b[0] = b[1] = b[2] = b[3] = 0xFFFF;
                        else { b[0] = 0xFFFF; b[1] = b[2] = b[3] = 0; }
                        b[4] = b[5] = to565(c);
                        b[6] = b[7] = 0;
                    }
            } else {
                for (y = 0; y < n; y++)
                    for (x = 0; x < n; x++) {
                        BYTE *p = (BYTE *)lr.pBits + y * lr.Pitch;
                        if (fmt == D3DFMT_R5G6B5) ((WORD *)p)[x] = to565(c);
                        else if (fmt == D3DFMT_A1R5G5B5) ((WORD *)p)[x] = to1555(c);
                        else if (fmt == D3DFMT_A4R4G4B4) ((WORD *)p)[x] = to4444(c);
                        else ((DWORD *)p)[x] = c;
                    }
            }
            IDirect3DCubeTexture8_UnlockRect(t, (D3DCUBEMAP_FACES)f, l);
        }
    return t;
}

typedef struct { float x, y, z, rhw; float u, v, w; } CUBEV;
#define CUBEV_FVF (D3DFVF_XYZRHW | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE3(0))

static void cube_quad(float x0, float y0, float x1, float y1, const float *dir)
{
    CUBEV v[4];
    int k;
    for (k = 0; k < 4; k++) {
        v[k].z = 0.5f; v[k].rhw = 1.0f;
        v[k].u = dir[0]; v[k].v = dir[1]; v[k].w = dir[2];
    }
    v[0].x = x0; v[0].y = y0; v[1].x = x1; v[1].y = y0; v[2].x = x0; v[2].y = y1; v[3].x = x1; v[3].y = y1;
    IDirect3DDevice8_SetVertexShader(g_dev, CUBEV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(CUBEV));
}

/* level 0: the six faces in 20x20 quads (the direction constant over the
 * quad, so LOD 0); level 1 needs a derivative: a quad whose direction
 * changes by two texels per pixel would do, but a constant direction
 * gives LOD 0 everywhere, so level 1 is checked with MAXMIPLEVEL 1 */
static D3DFORMAT g_cubefmt;
static IDirect3DCubeTexture8 *g_cube;
static DWORD g_cubelvl;
static void s_cube(void)
{
    static const float dir[6][3] = { { 1, 0.1f, 0.1f }, { -1, 0.1f, 0.1f }, { 0.1f, 1, 0.1f },
                                     { 0.1f, -1, 0.1f }, { 0.1f, 0.1f, 1 }, { 0.1f, 0.1f, -1 } };
    DWORD f;
    IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)g_cube);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MINFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MIPFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAXMIPLEVEL, g_cubelvl);
    want_fill(0x00202020);
    for (f = 0; f < 6; f++) {
        float x0 = (float)(4 + (f % 3) * 40), y0 = (float)(4 + (f / 3) * 40);
        cube_quad(x0, y0, x0 + 20, y0 + 20, dir[f]);
        want_rect((int)x0, (int)y0, (int)x0 + 20, (int)y0 + 20, cube_col(f, g_cubelvl) & 0x00FFFFFF);
    }
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAXMIPLEVEL, 0);
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
}

static void cube_tests(void)
{
    static const struct { D3DFORMAT f; const char *n; int tol; } cf[] = {
        { D3DFMT_A8R8G8B8, "A8R8G8B8", 0 }, { D3DFMT_X8R8G8B8, "X8R8G8B8", 0 },
        { D3DFMT_R5G6B5, "R5G6B5", 8 }, { D3DFMT_A1R5G5B5, "A1R5G5B5", 8 }, { D3DFMT_A4R4G4B4, "A4R4G4B4", 17 },
        { D3DFMT_DXT1, "DXT1", 8 }, { D3DFMT_DXT2, "DXT2", 8 }, { D3DFMT_DXT3, "DXT3", 8 },
        { D3DFMT_DXT4, "DXT4", 8 }, { D3DFMT_DXT5, "DXT5", 8 },
    };
    char name[96];
    UINT i;
    for (i = 0; i < sizeof cf / sizeof cf[0]; i++) {
        g_cubefmt = cf[i].f;
        g_cube = make_cube(cf[i].f, 16);
        check(g_cube != NULL, "%s cube texture, 16x16, 2 levels (CreateCubeTexture)", cf[i].n);
        if (!g_cube) continue;
        for (g_cubelvl = 0; g_cubelvl < 2; g_cubelvl++) {
            wsprintfA(name, "%s cube map, six faces, level %lu", cf[i].n, g_cubelvl);
            run(s_cube, name, cf[i].tol);
        }
        IDirect3DCubeTexture8_Release(g_cube);
        g_cube = NULL;
    }
}

/* ------------------------------------------- vertex declarations (D7) */

/* Fixed-function "vertex shaders" made of a declaration only
 * (CreateVertexShader without a function: CREATEVERTEXSHADER, then
 * SETVERTEXSHADER with its handle). A declaration cannot describe
 * transformed vertices, so these scenes go through the ortho transform
 * (x, y in pixels) with lighting off unless said otherwise. */

static void xf_ortho(void)
{
    D3DMATRIX i, p;
    ident(&i);
    ortho(&p);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &i);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_VIEW, &i);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_PROJECTION, &p);
}

static DWORD make_decl(const DWORD *d, const char *what)
{
    DWORD h = 0;
    HRESULT hr = IDirect3DDevice8_CreateVertexShader(g_dev, d, NULL, &h, 0);
    check(SUCCEEDED(hr), "CreateVertexShader, declaration %s (%08lx), handle %lx", what, hr, h);
    return SUCCEEDED(hr) ? h : 0;
}

static void drop_decl(DWORD h)
{
    IDirect3DDevice8_SetVertexShader(g_dev, LV_FVF);
    if (h) IDirect3DDevice8_DeleteVertexShader(g_dev, h);
}

static void lv_rect(LV *v, int x0, int y0, int x1, int y1, DWORD c)
{
    v[0] = lv((float)x0, (float)y0, c); v[1] = lv((float)x1, (float)y0, c); v[2] = lv((float)x0, (float)y1, c);
    v[3] = lv((float)x1, (float)y0, c); v[4] = lv((float)x1, (float)y1, c); v[5] = lv((float)x0, (float)y1, c);
}

/* one stream, position and D3DCOLOR: the LV_FVF layout as a declaration,
 * from user memory */
static void scene_decl_up(void)
{
    static const DWORD d[] = { D3DVSD_STREAM(0), D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3),
                               D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR), D3DVSD_END() };
    DWORD h = make_decl(d, "position + D3DCOLOR");
    LV v[18];
    want_three();
    if (!h) return;
    xf_ortho();
    lv_rect(v, R1);
    lv_rect(v + 6, R2);
    lv_rect(v + 12, R3);
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 6, v, sizeof(LV));
    drop_decl(h);
}

/* positions (FLOAT3, 12 bytes) and colours (D3DCOLOR, then a DWORD the
 * declaration does not mention: stride 8) on two streams, 3 junk vertices before the 18 of the three
 * rectangles in both. g_arg bit 0: indexed (BaseVertexIndex 3, two junk
 * indices before StartIndex); bit 1: position on stream 3, colour on
 * stream 0 (the position need not be on stream 0) */
typedef struct { float x, y, z; } P3;
typedef struct { DWORD c, junk; } C4;
static BOOL scene_decl_streams(DWORD mode)
{
    DWORD ps = mode & 2 ? 3 : 0, cs = mode & 2 ? 0 : 1, h, i;
    DWORD d[8];
    P3 pos[3 + 18];
    C4 col[3 + 18];
    LV v[18];
    WORD idx[2 + 18];
    IDirect3DVertexBuffer8 *vp, *vc;
    IDirect3DIndexBuffer8 *ib = NULL;
    want_three();
    d[0] = D3DVSD_STREAM(ps);
    d[1] = D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3);
    d[2] = D3DVSD_STREAM(cs);
    d[3] = D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR);
    d[4] = D3DVSD_END();
    lv_rect(v, R1);
    lv_rect(v + 6, R2);
    lv_rect(v + 12, R3);
    pos[0].x = 0; pos[0].y = 0; pos[1].x = 127; pos[1].y = 0; pos[2].x = 0; pos[2].y = 127;    /* junk: covers all */
    for (i = 0; i < 3; i++) { pos[i].z = 0.5f; col[i].c = 0xFFFFFFFF; col[i].junk = 0; }
    for (i = 0; i < 18; i++) {
        pos[3 + i].x = v[i].x; pos[3 + i].y = v[i].y; pos[3 + i].z = 0.5f;
        col[3 + i].junk = 0xFFFFFFFF;   /* white if read as the next vertex's colour */
        col[3 + i].c = v[i].c;
    }
    idx[0] = idx[1] = 20;               /* junk, before StartIndex */
    for (i = 0; i < 18; i++) idx[2 + i] = (WORD)i;
    vp = make_vb(pos, sizeof pos, 0, D3DPOOL_DEFAULT);
    vc = make_vb(col, sizeof col, 0, D3DPOOL_DEFAULT);
    if (mode & 1) ib = make_ib(idx, sizeof idx, D3DFMT_INDEX16);
    h = make_decl(d, mode & 2 ? "position on stream 3, D3DCOLOR on 0" : "position on 0, D3DCOLOR on 1");
    if (!vp || !vc || ((mode & 1) && !ib) || !h) {
        if (vp) IDirect3DVertexBuffer8_Release(vp);
        if (vc) IDirect3DVertexBuffer8_Release(vc);
        if (ib) IDirect3DIndexBuffer8_Release(ib);
        drop_decl(h);
        return FALSE;
    }
    xf_ortho();
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    IDirect3DDevice8_SetStreamSource(g_dev, ps, vp, sizeof(P3));
    IDirect3DDevice8_SetStreamSource(g_dev, cs, vc, sizeof(C4));
    if (mode & 1) {
        IDirect3DDevice8_SetIndices(g_dev, ib, 3);
        IDirect3DDevice8_DrawIndexedPrimitive(g_dev, D3DPT_TRIANGLELIST, 0, 18, 2, 6);
        IDirect3DDevice8_SetIndices(g_dev, NULL, 0);
        IDirect3DIndexBuffer8_Release(ib);
    } else
        IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLELIST, 3, 6);
    IDirect3DDevice8_SetStreamSource(g_dev, ps, NULL, 0);
    IDirect3DDevice8_SetStreamSource(g_dev, cs, NULL, 0);
    IDirect3DVertexBuffer8_Release(vp);
    IDirect3DVertexBuffer8_Release(vc);
    drop_decl(h);
    return TRUE;
}

/* FLOAT2 texture coordinates on stream 1 as TEXCOORD0 (g_arg 0; 8 more
 * bytes the declaration does not mention after each), or as
 * TEXCOORD1 behind a TEXCOORD0 of junk (1; stage 0 reads set 1), the
 * position on stream 0: the 4x4 checker magnified 16 times (as
 * scene_mag_point). For fixed-function vertex processing the DX8 runtime
 * takes only the FVF's types and no SKIP (decl_probe), so SHORT2, UBYTE4
 * and SKIP wait for vertex shaders. */
static IDirect3DTexture8 *g_dtex;
static BOOL scene_decl_tc(DWORD set1)
{
    static const float q[4][2] = { { 0, 0 }, { 64, 0 }, { 0, 64 }, { 64, 64 } };
    P3 pos[4];
    float tc[4][4];                     /* set 0 (junk with set1), set 1 */
    DWORD d[7], h, i;
    int x, y;
    IDirect3DVertexBuffer8 *vp, *vt;
    want_fill(0x00202020);
    for (y = 0; y < 64; y++)
        for (x = 0; x < 64; x++) want[y][x] = tx_checker(0, x / 16, y / 16) & 0x00FFFFFF;
    for (i = 0; i < 4; i++) {
        float u = q[i][0] > 0 ? 1.0f : 0.0f, v = q[i][1] > 0 ? 1.0f : 0.0f;
        pos[i].x = q[i][0]; pos[i].y = q[i][1]; pos[i].z = 0.5f;
        if (set1) { tc[i][0] = 0.6f; tc[i][1] = 0.6f; tc[i][2] = u; tc[i][3] = v; }
        else { tc[i][0] = u; tc[i][1] = v; tc[i][2] = tc[i][3] = 0.6f; }
    }
    d[0] = D3DVSD_STREAM(0);
    d[1] = D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3);
    d[2] = D3DVSD_STREAM(1);
    d[3] = D3DVSD_REG(D3DVSDE_TEXCOORD0, D3DVSDT_FLOAT2);
    d[4] = set1 ? D3DVSD_REG(D3DVSDE_TEXCOORD1, D3DVSDT_FLOAT2) : D3DVSD_END();
    d[5] = D3DVSD_END();                /* set 0 alone: the stream's stride (16) is past its 8 bytes */
    vp = make_vb(pos, sizeof pos, 0, D3DPOOL_DEFAULT);
    vt = make_vb(tc, sizeof tc, 0, D3DPOOL_DEFAULT);
    h = make_decl(d, set1 ? "TEXCOORD0 + TEXCOORD1 on stream 1" : "TEXCOORD0 on stream 1, stride 16");
    if (!vp || !vt || !h || !g_dtex) {
        if (vp) IDirect3DVertexBuffer8_Release(vp);
        if (vt) IDirect3DVertexBuffer8_Release(vt);
        drop_decl(h);
        return FALSE;
    }
    xf_ortho();
    tex_stage(g_dtex, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_TEXCOORDINDEX, set1);
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, vp, sizeof(P3));
    IDirect3DDevice8_SetStreamSource(g_dev, 1, vt, sizeof tc[0]);
    IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLESTRIP, 0, 2);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, NULL, 0);
    IDirect3DDevice8_SetStreamSource(g_dev, 1, NULL, 0);
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_TEXCOORDINDEX, 0);
    IDirect3DVertexBuffer8_Release(vp);
    IDirect3DVertexBuffer8_Release(vt);
    drop_decl(h);
    return TRUE;
}

/* which declarations the runtime takes for fixed-function vertex
 * processing: logged, not checked (the runtime's rule, not ours) */
static void decl_probe(void)
{
    static const struct { DWORD reg, type; const char *n; } pr[] = {
        { D3DVSDE_DIFFUSE, D3DVSDT_FLOAT4, "FLOAT4 diffuse" }, { D3DVSDE_DIFFUSE, D3DVSDT_UBYTE4, "UBYTE4 diffuse" },
        { D3DVSDE_TEXCOORD0, D3DVSDT_SHORT2, "SHORT2 texcoord" }, { D3DVSDE_TEXCOORD0, D3DVSDT_UBYTE4, "UBYTE4 texcoord" },
        { D3DVSDE_TEXCOORD0, D3DVSDT_D3DCOLOR, "D3DCOLOR texcoord" }, { D3DVSDE_NORMAL, D3DVSDT_SHORT4, "SHORT4 normal" },
        { D3DVSDE_PSIZE, D3DVSDT_FLOAT1, "FLOAT1 point size" }, { D3DVSDE_SPECULAR, D3DVSDT_D3DCOLOR, "D3DCOLOR specular" },
    };
    DWORD d[5], h, i;
    {
        HRESULT hr;
        d[0] = D3DVSD_STREAM(0);
        d[1] = D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3);
        d[2] = D3DVSD_SKIP(1);
        d[3] = D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR);
        d[4] = D3DVSD_END();
        h = 0;
        hr = IDirect3DDevice8_CreateVertexShader(g_dev, d, NULL, &h, 0);
        say("declaration probe: position, SKIP(1), D3DCOLOR: %s (%08lx)", SUCCEEDED(hr) ? "taken" : "refused", hr);
        if (SUCCEEDED(hr)) IDirect3DDevice8_DeleteVertexShader(g_dev, h);
    }
    for (i = 0; i < sizeof pr / sizeof pr[0]; i++) {
        HRESULT hr;
        d[0] = D3DVSD_STREAM(0);
        d[1] = D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3);
        d[2] = D3DVSD_REG(pr[i].reg, pr[i].type);
        d[3] = D3DVSD_END();
        h = 0;
        hr = IDirect3DDevice8_CreateVertexShader(g_dev, d, NULL, &h, 0);
        say("declaration probe: position + %s: %s (%08lx)", pr[i].n, SUCCEEDED(hr) ? "taken" : "refused", hr);
        if (SUCCEEDED(hr)) IDirect3DDevice8_DeleteVertexShader(g_dev, h);
    }
}

/* scene_light's quad with the normals on stream 1: (128, 191, 255) */
static BOOL scene_decl_light(void)
{
    static const DWORD d[] = { D3DVSD_STREAM(0), D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3), D3DVSD_STREAM(1),
                               D3DVSD_REG(D3DVSDE_NORMAL, D3DVSDT_FLOAT3), D3DVSD_END() };
    static const P3 pos[4] = { { 20, 20, 0.5f }, { 100, 20, 0.5f }, { 20, 100, 0.5f }, { 100, 100, 0.5f } };
    static const P3 nrm[4] = { { 0, 0, -1 }, { 0, 0, -1 }, { 0, 0, -1 }, { 0, 0, -1 } };
    D3DLIGHT8 l;
    D3DMATERIAL8 m;
    DWORD h;
    IDirect3DVertexBuffer8 *vp = make_vb(pos, sizeof pos, 0, D3DPOOL_DEFAULT), *vn = make_vb(nrm, sizeof nrm, 0, D3DPOOL_DEFAULT);
    want_fill(0x00202020);
    want_rect(20, 20, 100, 100, 0x0080BFFF);
    h = make_decl(d, "normals on stream 1");
    if (!vp || !vn || !h) {
        if (vp) IDirect3DVertexBuffer8_Release(vp);
        if (vn) IDirect3DVertexBuffer8_Release(vn);
        drop_decl(h);
        return FALSE;
    }
    xf_ortho();
    ZeroMemory(&m, sizeof m);
    m.Diffuse.r = m.Diffuse.g = m.Diffuse.b = m.Diffuse.a = 1.0f;
    IDirect3DDevice8_SetMaterial(g_dev, &m);
    ZeroMemory(&l, sizeof l);
    l.Type = D3DLIGHT_DIRECTIONAL;
    l.Diffuse.r = 0.5f; l.Diffuse.g = 0.75f; l.Diffuse.b = 1.0f; l.Diffuse.a = 1.0f;
    l.Direction.z = 1.0f;
    IDirect3DDevice8_SetLight(g_dev, 7, &l);
    IDirect3DDevice8_LightEnable(g_dev, 7, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_LIGHTING, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_AMBIENT, 0);
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, vp, sizeof(P3));
    IDirect3DDevice8_SetStreamSource(g_dev, 1, vn, sizeof(P3));
    IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLESTRIP, 0, 2);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_LightEnable(g_dev, 7, FALSE);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, NULL, 0);
    IDirect3DDevice8_SetStreamSource(g_dev, 1, NULL, 0);
    IDirect3DVertexBuffer8_Release(vp);
    IDirect3DVertexBuffer8_Release(vn);
    drop_decl(h);
    return TRUE;
}

/* -------------------------------- projected texgen behind a bump stage */

/* BumpWaves' water (DX8.1 SDK; drew as stripes, 2026-11-07): stage 1
 * looks its texture up through D3DTSS_TCI_CAMERASPACEPOSITION, the
 * texture matrix and D3DTTFF_COUNT3 | PROJECTED, behind a BUMPENVMAP
 * stage 0. Here: a quad over x, y in [0, 64) pixels (ortho, view and world
 * identity, so camera space is pixels) with z from 0.25 at x = 0 to 0.75
 * at x = 64; the matrix gives (A x, A y, z), so u = A x / z; the texture
 * has four columns (red, green, blue, yellow), point sampled, clamped.
 * g_arg 0: stage 0 passes white, no bump; 1: stage 0 BUMPENVMAP with
 * (du, dv) = 0; 2: du = 64 (V8U8), BUMPENVMAT00 0.25: u += 0.126, added
 * after the divide. */
#define PB_A (0.75f / 64.0f)
static DWORD tx_cols(UINT l, UINT x, UINT y) { (void)l; (void)y; return checker[x & 3]; }
static IDirect3DTexture8 *g_ptex;

static IDirect3DTexture8 *make_bump(BYTE du)
{
    IDirect3DTexture8 *t = NULL;
    D3DLOCKED_RECT lr;
    UINT x, y;
    if (FAILED(IDirect3DDevice8_CreateTexture(g_dev, 4, 4, 1, 0, D3DFMT_V8U8, D3DPOOL_MANAGED, &t))) return NULL;
    if (FAILED(IDirect3DTexture8_LockRect(t, 0, &lr, NULL, 0))) { IDirect3DTexture8_Release(t); return NULL; }
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++) ((WORD *)((BYTE *)lr.pBits + y * lr.Pitch))[x] = du;   /* dv 0 */
    IDirect3DTexture8_UnlockRect(t, 0);
    return t;
}

typedef struct { float x, y, z, u, v; } PBV;
static BOOL scene_projbump(DWORD mode)
{
    PBV q[4];
    D3DMATRIX tm;
    IDirect3DTexture8 *bump = NULL;
    float off = 0.0f;
    int x, y;
    static const float qx[4] = { 0, 64, 0, 64 }, qy[4] = { 0, 0, 64, 64 };
    for (x = 0; x < 4; x++) {
        q[x].x = qx[x]; q[x].y = qy[x]; q[x].z = 0.25f + 0.5f * qx[x] / 64.0f; q[x].u = q[x].v = 0.5f;
    }
    want_fill(0x00202020);
    if (mode == 2) off = (64.0f / 127.0f) * 0.25f;
    for (y = 0; y < 64; y++)
        for (x = 0; x < 64; x++) {
            float xc = x + 0.5f, z = 0.25f + 0.5f * xc / 64.0f, u = PB_A * xc / z + off, t = u * 4.0f;
            int k = t < 0 ? 0 : t >= 3.999f ? 3 : (int)t;
            want[y][x] = checker[k] & 0x00FFFFFF;
            if (t - (float)(int)t < 0.03f || t - (float)(int)t > 0.97f) anyok[y][x] = 1;
        }
    if (!g_ptex) return FALSE;
    if (mode) {
        bump = make_bump(mode == 2 ? 64 : 0);
        if (!bump) return FALSE;
    }
    xf_ortho();
    ZeroMemory(&tm, sizeof tm);
    tm._11 = PB_A; tm._22 = PB_A; tm._33 = 1.0f;
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_TEXTURE1, &tm);
    if (mode) {
        IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)bump);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_BUMPENVMAP);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG2, D3DTA_CURRENT);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_BUMPENVMAT00, 0x3E800000);     /* 0.25 */
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_BUMPENVMAT01, 0);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_BUMPENVMAT10, 0);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_BUMPENVMAT11, 0);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MINFILTER, D3DTEXF_POINT);
    } else {
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    }
    IDirect3DDevice8_SetTexture(g_dev, 1, (IDirect3DBaseTexture8 *)g_ptex);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_MAGFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_MINFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_MIPFILTER, D3DTEXF_NONE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION | 1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT3 | D3DTTFF_PROJECTED);
    IDirect3DDevice8_SetTextureStageState(g_dev, 2, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice8_SetVertexShader(g_dev, D3DFVF_XYZ | D3DFVF_TEX1);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(PBV));
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_TEXCOORDINDEX, 1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
    IDirect3DDevice8_SetTexture(g_dev, 1, NULL);
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
    if (bump) IDirect3DTexture8_Release(bump);
    return TRUE;
}

/* ------------------------------------------------- state blocks (D7) */

/* Four rectangles coloured by the texture factor (stage 0 selects
 * TFACTOR), each drawn after a state-block step: (1) a block recorded
 * with TFACTOR red: recording must not change the device, blue; (2) the
 * block applied: red; (3) green captured into it, blue set, applied:
 * green; (4) CreateStateBlock(D3DSBT_ALL) over yellow, blue set, applied:
 * yellow. The runtime hands these to the driver (DP2 STATESET); ignored,
 * CD3DFont's states leaked into the samples' scenes (2026-11-07). */
static void tf_rect(int x0, int y0, int x1, int y1)
{
    TLV v[6];
    rect_list(v, x0, y0, x1, y1, 0);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
}

static void scene_stateblock(void)
{
    DWORD h = 0, h2 = 0;
    HRESULT hr;
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFF0000FF);
    IDirect3DDevice8_BeginStateBlock(g_dev);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFFFF0000);
    hr = IDirect3DDevice8_EndStateBlock(g_dev, &h);
    check(SUCCEEDED(hr), "BeginStateBlock/EndStateBlock (%08lx), handle %lx", hr, h);
    tf_rect(8, 8, 56, 56);                                  /* blue */
    IDirect3DDevice8_ApplyStateBlock(g_dev, h);
    tf_rect(72, 8, 120, 56);                                /* red */
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFF00FF00);
    IDirect3DDevice8_CaptureStateBlock(g_dev, h);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFF0000FF);
    IDirect3DDevice8_ApplyStateBlock(g_dev, h);
    tf_rect(8, 72, 56, 120);                                /* green */
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFFFFFF00);
    hr = IDirect3DDevice8_CreateStateBlock(g_dev, D3DSBT_ALL, &h2);
    check(SUCCEEDED(hr), "CreateStateBlock(D3DSBT_ALL) (%08lx), handle %lx", hr, h2);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFF0000FF);
    if (h2) IDirect3DDevice8_ApplyStateBlock(g_dev, h2);
    tf_rect(72, 72, 120, 120);                              /* yellow */
    if (h) IDirect3DDevice8_DeleteStateBlock(g_dev, h);
    if (h2) IDirect3DDevice8_DeleteStateBlock(g_dev, h2);
    want_fill(0x00202020);
    want_rect(8, 8, 56, 56, 0x000000FF);
    want_rect(72, 8, 120, 56, 0x00FF0000);
    want_rect(8, 72, 56, 120, 0x0000FF00);
    want_rect(72, 72, 120, 120, 0x00FFFF00);
}

/* untransformed rectangle [x0, x1) x [y0, y1) in colour c (6 list vertices) */
static void lv_draw_rect(int x0, int y0, int x1, int y1, DWORD c)
{
    LV v[6];
    lv_rect(v, x0, y0, x1, y1, c);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(LV));
}

/* MultiplyTransform(WORLD, translate (8, 6)) between BeginStateBlock and
 * EndStateBlock over an identity world (hal32/design.md "21. State blocks").
 * D3D8 does not record MultiplyTransform: it changes the device's world at
 * once and the block holds nothing (Wine d3d8 tests/device.c
 * test_multiply_transform, written against Windows; the card 2026-11-10). Red
 * right after recording: already 8, 6 off; green after one apply: the same;
 * blue after the world is reset to identity and the block applied twice: in
 * place (a recorded multiply or product would move it). */
static void scene_sb_multiply(void)
{
    D3DMATRIX i, p, t;
    DWORD h = 0;
    HRESULT hr;
    ident(&i);
    ident(&t);
    t._41 = 8.0f;
    t._42 = 6.0f;
    ortho(&p);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_VIEW, &i);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_PROJECTION, &p);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &i);
    IDirect3DDevice8_SetVertexShader(g_dev, LV_FVF);
    IDirect3DDevice8_BeginStateBlock(g_dev);
    IDirect3DDevice8_MultiplyTransform(g_dev, D3DTS_WORLD, &t);
    hr = IDirect3DDevice8_EndStateBlock(g_dev, &h);
    check(SUCCEEDED(hr), "BeginStateBlock, MultiplyTransform(WORLD), EndStateBlock (%08lx), handle %lx", hr, h);
    lv_draw_rect(4, 4, 30, 20, 0x00FF0000);                /* 12, 10 - 38, 26 */
    if (h) IDirect3DDevice8_ApplyStateBlock(g_dev, h);
    lv_draw_rect(4, 40, 30, 60, 0x0000FF00);               /* 12, 46 - 38, 66 */
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &i);
    if (h) {
        IDirect3DDevice8_ApplyStateBlock(g_dev, h);
        IDirect3DDevice8_ApplyStateBlock(g_dev, h);
    }
    lv_draw_rect(60, 40, 100, 70, 0x000000FF);             /* in place */
    if (h) IDirect3DDevice8_DeleteStateBlock(g_dev, h);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &i);
    want_fill(0x00202020);
    want_rect(12, 10, 38, 26, 0x00FF0000);
    want_rect(12, 46, 38, 66, 0x0000FF00);
    want_rect(60, 40, 100, 70, 0x000000FF);
}

/* DrawPrimitiveUP from an array that ends where a PAGE_NOACCESS page
 * begins (docs/ddi/runtime.md section 6): the HAL must read the draw's
 * vertices and nothing past them. 204 vertices (34 bands of two triangles:
 * well above the few vertices the runtime copies into its own buffer instead
 * of passing user memory) of the 20-byte TLV, drawn with the 28-byte FVF
 * XYZRHW | DIFFUSE | TEX1 at stride 20: each vertex's texture coordinates read
 * 8 bytes of the next vertex (unused: no texture), and the last vertex's lie
 * in the guard page. The HAL read them until 2026-11-10 (a fault inside
 * DrawPrimitives2 hangs Windows; with that HAL this scene hangs). If the
 * runtime refuses a stride shorter than the FVF, the same array of TTLV at
 * stride 28: then too no byte past it may be read. */
#define GUARD_BANDS 34
static BYTE *g_guard_mem;               /* freed after the comparison (run's g_after) */
static void guard_free(void)
{
    if (g_guard_mem) VirtualFree(g_guard_mem, 0, MEM_RELEASE);
    g_guard_mem = NULL;
}

static void scene_up_guard(void)
{
    BYTE *mem = g_guard_mem, *base;
    DWORD old, k, stride = sizeof(TLV), pass;
    HRESULT hr = E_FAIL;
    BOOL guarded;
    want_fill(0x00202020);
    if (!mem) {
        check(FALSE, "UP guard page: VirtualAlloc failed");
        return;
    }
    guarded = VirtualProtect(mem + 2 * 4096, 4096, PAGE_NOACCESS, &old);
    check(guarded, "UP guard page: PAGE_NOACCESS after the array");
    for (pass = 0; guarded && pass < 2; pass++) {
        stride = pass ? sizeof(TTLV) : sizeof(TLV);
        base = mem + 2 * 4096 - GUARD_BANDS * 6 * stride;
        for (k = 0; k < GUARD_BANDS; k++) {
            TTLV q[6];
            DWORD c = (k & 1) ? 0x0000FF00 : 0x00FF0000, j;
            int x0 = 16, x1 = 112, y0 = 8 + 3 * (int)k, y1 = y0 + 3;
            TLV t[6];
            t[0] = tv((float)x0, (float)y0, c); t[1] = tv((float)x1, (float)y0, c); t[2] = tv((float)x0, (float)y1, c);
            t[3] = tv((float)x1, (float)y0, c); t[4] = tv((float)x1, (float)y1, c); t[5] = tv((float)x0, (float)y1, c);
            for (j = 0; j < 6; j++) {
                CopyMemory(&q[j], &t[j], sizeof(TLV));
                q[j].u = q[j].v = 0.0f;
                CopyMemory(base + (k * 6 + j) * stride, &q[j], stride);
            }
        }
        IDirect3DDevice8_SetVertexShader(g_dev, TTLV_FVF);
        hr = IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, GUARD_BANDS * 2, base, stride);
        if (SUCCEEDED(hr)) break;
        say("info: UP guard page: DrawPrimitiveUP at stride %lu with the %u-byte FVF refused (%08lx)", stride,
            (unsigned)sizeof(TTLV), hr);
    }
    check(SUCCEEDED(hr), "UP guard page: DrawPrimitiveUP of %u vertices at stride %lu, FVF of %u bytes (%08lx)",
          GUARD_BANDS * 6, stride, (unsigned)sizeof(TTLV), hr);
    if (SUCCEEDED(hr))
        for (k = 0; k < GUARD_BANDS; k++)
            want_rect(16, 8 + 3 * (int)k, 112, 11 + 3 * (int)k, (k & 1) ? 0x0000FF00 : 0x00FF0000);
}

/* ------------------------------ vertex and pixel shaders (phase 6) */

/* The shaders' tokens, assembled at build time from shaders.asm by
 * tools/gen/d3dasm -h (tools/win98/Makefile). */
#define D3DASM_WORD DWORD
#include "shaders.h"

/* Vertex shaders get the ortho transform in c0..c3, one row per dp4 of
 * their m4x4 (x, y in pixels to clip space, as ortho()); pixel shader
 * scenes draw transformed vertices through the fixed-function vertex
 * pipeline. A textured quad over 64 pixels runs its coordinates from TQ0
 * to TQ1: pixel x samples at (x + 0.25) / 64, a quarter pixel away from
 * every texel edge and threshold the scenes use, so the expectation holds
 * whether pixel centres are read at integers (D3D) or at .5. Colours are
 * chosen so every expected channel is a whole 8-bit value, or at worst
 * a half (noted); the shader scenes compare with tolerance 1. */
#define TQ0 (0.25f / 64.0f)
#define TQ1 (64.25f / 64.0f)

static void vs_consts(void)
{
    static const float rows[4][4] = { { 2.0f / W, 0, 0, -1 }, { 0, -2.0f / H, 0, 1 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    IDirect3DDevice8_SetVertexShaderConstant(g_dev, 0, rows, 4);
}

static DWORD make_vs(const DWORD *decl, const DWORD *code, const char *what)
{
    DWORD h = 0;
    HRESULT hr = IDirect3DDevice8_CreateVertexShader(g_dev, decl, code, &h, 0);
    check(SUCCEEDED(hr), "CreateVertexShader %s (%08lx), handle %lx", what, hr, h);
    return SUCCEEDED(hr) ? h : 0;
}

static void drop_vs(DWORD h)
{
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    if (h) IDirect3DDevice8_DeleteVertexShader(g_dev, h);
}

static DWORD make_ps(const DWORD *code, const char *what)
{
    DWORD h = 0;
    HRESULT hr = IDirect3DDevice8_CreatePixelShader(g_dev, code, &h);
    check(SUCCEEDED(hr), "CreatePixelShader %s (%08lx), handle %lx", what, hr, h);
    return SUCCEEDED(hr) ? h : 0;
}

static void drop_ps(DWORD h)
{
    IDirect3DDevice8_SetPixelShader(g_dev, 0);
    if (h) IDirect3DDevice8_DeletePixelShader(g_dev, h);
}

static void set_c(BOOL vs, DWORD reg, float x, float y, float z, float w)
{
    float v[4];
    v[0] = x; v[1] = y; v[2] = z; v[3] = w;
    if (vs) IDirect3DDevice8_SetVertexShaderConstant(g_dev, reg, v, 1);
    else IDirect3DDevice8_SetPixelShaderConstant(g_dev, reg, v, 1);
}
#define VSC(reg, x, y, z, w) set_c(TRUE, reg, x, y, z, w)
#define PSC(reg, x, y, z, w) set_c(FALSE, reg, x, y, z, w)

/* the DX8 declaration of a shader's inputs by register: v0 FLOAT3 */
static const DWORD decl_v0[] = { D3DVSD_STREAM(0), D3DVSD_REG(0, D3DVSDT_FLOAT3), D3DVSD_END() };
static const int rects3[3][4] = { { 8, 8, 40, 30 }, { 50, 20, 100, 60 }, { 20, 70, 90, 120 } };   /* R1..R3 */

/* a rectangle as 6 FLOAT3 vertices (v0), in pixels */
static void vs_rect(int x0, int y0, int x1, int y1)
{
    P3 v[6];
    int k;
    v[0].x = (float)x0; v[0].y = (float)y0; v[1].x = (float)x1; v[1].y = (float)y0; v[2].x = (float)x0; v[2].y = (float)y1;
    v[3].x = (float)x1; v[3].y = (float)y0; v[4].x = (float)x1; v[4].y = (float)y1; v[5].x = (float)x0; v[5].y = (float)y1;
    for (k = 0; k < 6; k++) v[k].z = 0.5f;
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(P3));
}

/* c[reg] = the colour as floats, then the rectangle (so the R1..R3 macros fit) */
static void vs_rect_c(DWORD reg, int x0, int y0, int x1, int y1, DWORD c)
{
    VSC(reg, ((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f, 1.0f);
    vs_rect(x0, y0, x1, y1);
}

/* m4x4 through the ortho rows, the colour from c4, changed between draws */
static void scene_vs_const(void)
{
    DWORD h = make_vs(decl_v0, vs_m4x4_const, "m4x4 oPos + constant colour");
    want_three();
    if (!h) return;
    vs_consts();
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    vs_rect_c(4, R1);
    vs_rect_c(4, R2);
    vs_rect_c(4, R3);
    drop_vs(h);
}

/* a0.x from v1.x (0, 1, 2), the colour from c[a0.x + 8] = c8..c10 */
typedef struct { float x, y, z, idx; } P3I;
static void scene_vs_a0(void)
{
    static const DWORD decl[] = { D3DVSD_STREAM(0), D3DVSD_REG(0, D3DVSDT_FLOAT3), D3DVSD_REG(1, D3DVSDT_FLOAT1),
                                  D3DVSD_END() };
    const int (*r)[4] = rects3;
    DWORD h = make_vs(decl, vs_a0rel, "a0.x relative constant read");
    P3I v[6];
    int i, k;
    want_three();
    if (!h) return;
    vs_consts();
    VSC(8, 1, 0, 0, 1);
    VSC(9, 0, 1, 0, 1);
    VSC(10, 0, 0, 1, 1);
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    for (i = 0; i < 3; i++) {
        float x0 = (float)r[i][0], y0 = (float)r[i][1], x1 = (float)r[i][2], y1 = (float)r[i][3];
        v[0].x = x0; v[0].y = y0; v[1].x = x1; v[1].y = y0; v[2].x = x0; v[2].y = y1;
        v[3].x = x1; v[3].y = y0; v[4].x = x1; v[4].y = y1; v[5].x = x0; v[5].y = y1;
        for (k = 0; k < 6; k++) { v[k].z = 0.5f; v[k].idx = (float)i; }
        IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(P3I));
    }
    drop_vs(h);
}

/* Declaration types: v0 FLOAT3 (the position less the SHORT2 offset),
 * a SKIPped DWORD, v1 UBYTE4 (x = the colour constant's index, the rest
 * 200: a bad index if read instead), v2 SHORT2 (the offset in pixels,
 * not normalised), v3 D3DCOLOR (0xFFCC66CC, normalised, BGRA order):
 * colour = D3DCOLOR * c[8 + index] = (CC, 0, 0), (0, 66, 0), (0, 0, CC). */
typedef struct { float x, y, z; DWORD junk; BYTE idx[4]; short off[2]; DWORD col; } VTYPES;
static void scene_vs_types(void)
{
    static const DWORD decl[] = { D3DVSD_STREAM(0), D3DVSD_REG(0, D3DVSDT_FLOAT3), D3DVSD_SKIP(1),
                                  D3DVSD_REG(1, D3DVSDT_UBYTE4), D3DVSD_REG(2, D3DVSDT_SHORT2),
                                  D3DVSD_REG(3, D3DVSDT_D3DCOLOR), D3DVSD_END() };
    const int (*r)[4] = rects3;
    DWORD h = make_vs(decl, vs_types, "SKIP, UBYTE4, SHORT2, D3DCOLOR inputs");
    VTYPES v[6];
    int i, k;
    want_fill(0x00202020);
    want_rect(8, 8, 40, 30, 0x00CC0000);
    want_rect(50, 20, 100, 60, 0x00006600);
    want_rect(20, 70, 90, 120, 0x000000CC);
    if (!h) return;
    vs_consts();
    VSC(8, 1, 0, 0, 1);
    VSC(9, 0, 1, 0, 1);
    VSC(10, 0, 0, 1, 1);
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    for (i = 0; i < 3; i++) {
        float x0 = (float)r[i][0] - 10, y0 = (float)r[i][1] - 20, x1 = (float)r[i][2] - 10, y1 = (float)r[i][3] - 20;
        v[0].x = x0; v[0].y = y0; v[1].x = x1; v[1].y = y0; v[2].x = x0; v[2].y = y1;
        v[3].x = x1; v[3].y = y0; v[4].x = x1; v[4].y = y1; v[5].x = x0; v[5].y = y1;
        for (k = 0; k < 6; k++) {
            v[k].z = 0.5f;
            v[k].junk = 0xFFFFFFFF;
            v[k].idx[0] = (BYTE)i; v[k].idx[1] = v[k].idx[2] = v[k].idx[3] = 200;
            v[k].off[0] = 10; v[k].off[1] = 20;
            v[k].col = 0xFFCC66CC;
        }
        IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(VTYPES));
    }
    drop_vs(h);
}

/* D3DVSD_CONST in the declaration: c4 = yellow is loaded when the shader
 * is set (over the blue set before); a SetVertexShaderConstant after
 * that wins: R1 yellow, R2 blue */
static void scene_vs_declconst(void)
{
    static const DWORD decl[] = { D3DVSD_STREAM(0), D3DVSD_REG(0, D3DVSDT_FLOAT3),
                                  D3DVSD_CONST(4, 1), 0x3F800000, 0x3F800000, 0x00000000, 0x3F800000,
                                  D3DVSD_END() };
    DWORD h;
    want_fill(0x00202020);
    want_rect(8, 8, 40, 30, 0x00FFFF00);
    want_rect(50, 20, 100, 60, 0x000000FF);
    vs_consts();
    VSC(4, 0, 0, 1, 1);
    h = make_vs(decl, vs_m4x4_const, "with D3DVSD_CONST c4 = yellow");
    if (!h) return;
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    vs_rect(8, 8, 40, 30);
    VSC(4, 0, 0, 1, 1);
    vs_rect(50, 20, 100, 60);
    drop_vs(h);
}

/* oD0 is clamped to [0, 1] when written: c4 = (1.5, -0.5, 0.4) modulated
 * by TFACTOR 0x808080 in the fixed-function stage gives (128, 0, 51)
 * (unclamped: (192, 0, 51)); the right rectangle with c4 = (1, 0, 0.4) is
 * the control, the same colour */
static void scene_vs_sat(void)
{
    DWORD h = make_vs(decl_v0, vs_m4x4_const, "for oD0 saturation");
    want_fill(0x00202020);
    want_rect(8, 8, 56, 56, 0x00800033);
    want_rect(72, 8, 120, 56, 0x00800033);
    if (!h) return;
    vs_consts();
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFF808080);
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    VSC(4, 1.5f, -0.5f, 0.4f, 1);
    vs_rect(8, 8, 56, 56);
    VSC(4, 1.0f, 0.0f, 0.4f, 1);
    vs_rect(72, 8, 120, 56);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    drop_vs(h);
}

/* the vertex shader writes oT0 from v1 (FLOAT2), the fixed-function
 * stage 0 samples the 4x4 checker: magnified 16 times, as scene_mag_point */
static IDirect3DTexture8 *g_stex;       /* the 4x4 checker */
static void scene_vs_tex(void)
{
    static const DWORD decl[] = { D3DVSD_STREAM(0), D3DVSD_REG(0, D3DVSDT_FLOAT3), D3DVSD_REG(1, D3DVSDT_FLOAT2),
                                  D3DVSD_END() };
    DWORD h = make_vs(decl, vs_tex, "oT0 for fixed-function texturing");
    PBV v[4];
    int k, x, y;
    want_fill(0x00202020);
    for (y = 0; y < 64; y++)
        for (x = 0; x < 64; x++) want[y][x] = tx_checker(0, x / 16, y / 16) & 0x00FFFFFF;
    if (!h || !g_stex) return;
    vs_consts();
    VSC(4, 1, 1, 1, 1);
    tex_stage(g_stex, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE);
    for (k = 0; k < 4; k++) {
        v[k].x = k & 1 ? 64.0f : 0.0f; v[k].y = k & 2 ? 64.0f : 0.0f; v[k].z = 0.5f;
        v[k].u = k & 1 ? TQ1 : TQ0; v[k].v = k & 2 ? TQ1 : TQ0;
    }
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(PBV));
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
    drop_vs(h);
}

/* DeleteVertexShader, then a shader with other code (oD0 from c5) which
 * the runtime may give the same handle: R2 must come from the new code
 * (c5 = green), not the deleted shader's (c4 = red) */
static void scene_vs_reuse(void)
{
    DWORD h1 = make_vs(decl_v0, vs_m4x4_const, "(to be deleted)"), h2;
    want_three();
    if (!h1) return;
    vs_consts();
    IDirect3DDevice8_SetVertexShader(g_dev, h1);
    vs_rect_c(4, R1);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DeleteVertexShader(g_dev, h1);
    h2 = make_vs(decl_v0, vs_c5, "after the delete (oD0 from c5)");
    say("handle reuse: deleted %lx, new %lx (%s)", h1, h2, h1 == h2 ? "the same handle" : "another handle");
    if (!h2) return;
    IDirect3DDevice8_SetVertexShader(g_dev, h2);
    vs_rect_c(5, R2);
    vs_rect_c(5, R3);
    drop_vs(h2);
}

/* a shader with code bound, then a declaration without code (position +
 * D3DCOLOR through the fixed-function transform) draws R2 and R3 */
static void scene_vs_then_decl(void)
{
    static const DWORD d[] = { D3DVSD_STREAM(0), D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3),
                               D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR), D3DVSD_END() };
    DWORD h = make_vs(decl_v0, vs_m4x4_const, "before a declaration-only handle"), hd;
    LV v[12];
    want_three();
    if (!h) return;
    vs_consts();
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    vs_rect_c(4, R1);
    hd = make_decl(d, "position + D3DCOLOR after shaders with code");
    if (hd) {
        xf_ortho();
        lv_rect(v, R2);
        lv_rect(v + 6, R3);
        IDirect3DDevice8_SetVertexShader(g_dev, hd);
        IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 4, v, sizeof(LV));
        drop_decl(hd);
    }
    drop_vs(h);
}

/* oFog from c5.x with vertex fog (FOGTABLEMODE NONE, fog colour green),
 * the colour red from c4: fog factor 1 leaves red, 0.6 gives (153, 102,
 * 0), 0 the fog colour. Wine d3d8 visual.c fog_with_shader_test, the
 * "foggy vertex shader" rows: the shader's oFog is the factor whatever
 * FOGVERTEXMODE says. */
static void scene_vs_fog(void)
{
    DWORD h = make_vs(decl_v0, vs_fog, "writing oFog");
    want_fill(0x00202020);
    want_rect(8, 8, 40, 30, 0x00FF0000);
    want_rect(50, 20, 100, 60, 0x00996600);
    want_rect(20, 70, 90, 120, 0x0000FF00);
    if (!h) return;
    vs_consts();
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGCOLOR, 0xFF00FF00);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGTABLEMODE, D3DFOG_NONE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGVERTEXMODE, D3DFOG_LINEAR);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGSTART, 0);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGEND, 0x3F800000);
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    VSC(4, 1, 0, 0, 1);
    VSC(5, 1.0f, 0, 0, 0);
    vs_rect(8, 8, 40, 30);
    VSC(5, 0.6f, 0, 0, 0);
    vs_rect(50, 20, 100, 60);
    VSC(5, 0.0f, 0, 0, 0);
    vs_rect(20, 70, 90, 120);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGVERTEXMODE, D3DFOG_NONE);
    drop_vs(h);
}

/* User clip planes with a vertex shader (CLAUDE.md rule 1: they back
 * MaxUserClipPlanes for programmable vertex processing; d3dtest's "user
 * clip planes" covers fixed function, world space). With a vertex shader
 * a plane is in clip space: a vertex is inside plane k when dp4(oPos,
 * plane k) >= 0 (D3D9 SDK SetClipPlane: "When the programmable pipeline
 * is used the plane equations are assumed to be in the clipping space";
 * Wine stateblock.c passes them untransformed with a vs). vs_clipw2
 * writes oPos = 2 * the ortho position: w = 2, the same picture. WORLD
 * and VIEW are translations the shader does not use, set before the
 * planes. In pixels (xc = x / 64 - 1, yc = 1 - y / 64):
 *   (1, 0, 0, 0)       x >= 0          keeps x >= 64
 *   (-1, -1, 0, 0.5)   x + y <= 0.5 w  keeps x - y <= 32
 *   (-1, 0, 0, 0)      x <= 0          keeps x <= 64
 *   (1, 0, 0, 0.8)     x >= -0.8 w     keeps x >= 12.8: nothing of the quad
 *   (0, -1, 0, 0.8)    y <= 0.8 w      keeps y >= 12.8: nothing of the quad
 * In the wrong spaces the cuts move: on the input position (pixels) the
 * planes cut nothing or everything; moved to view space as for fixed
 * function (inverse(VIEW) * p, tnl.c) the first two keep x >= 96 and
 * x - y <= 80; dotted with (x, y, z, 1) instead of oPos the last two cut
 * at 38.4 and the diagonal at x - y = 16. Ignored planes fail g_arg 0
 * and 3, the sign the other way round 0, 2 and 3. want_clipped() is the
 * model: each enabled plane's dp4 at the pixel centre, pixels within one
 * pixel of a cut line either colour. g_arg: 0 planes 0 and 3 cut the
 * quad; 1 the same planes, CLIPPLANEENABLE 0: the whole quad; 2 planes
 * that cut nothing; 3 ClipMirror-like: planes on, a plane changed and the
 * mask narrowed between draws, then off. */
#define CLIP_Q 16, 16, 112, 112         /* the quad, pixels */
static const float clip_p[5][4] = { { 1, 0, 0, 0 }, { -1, -1, 0, 0.5f }, { -1, 0, 0, 0 }, { 1, 0, 0, 0.8f },
                                    { 0, -1, 0, 0.8f } };
static float g_clip[8][4];              /* the planes as set, for the model */

static void want_clipped(int x0, int y0, int x1, int y1, DWORD c, DWORD mask)
{
    int x, y, k;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            /* oPos at the pixel centre: 2 * (x / 64 - 1, 1 - y / 64, 0.5, 1) */
            float X = 2.0f * (2.0f * (float)x / W - 1.0f), Y = 2.0f * (1.0f - 2.0f * (float)y / H), Z = 1.0f, Wp = 2.0f;
            int in = 1, edge = 0;
            for (k = 0; k < 8; k++) {
                const float *p = g_clip[k];
                float d, g2;
                if (!(mask & (1u << k))) continue;
                d = p[0] * X + p[1] * Y + p[2] * Z + p[3] * Wp;
                /* d changes by 4 / W * (p0, -p1) a pixel: within one pixel of the line */
                g2 = (p[0] * p[0] + p[1] * p[1]) * (4.0f / W) * (4.0f / H);
                if (d * d <= g2) edge = 1;
                else if (d < 0.0f) in = 0;
            }
            if (!in) continue;          /* cut: what was there */
            if (edge) anyok[y][x] = 1;
            else { want[y][x] = c; anyok[y][x] = 0; }
        }
}

static void clip_plane(DWORD h, DWORD k, const float *p)
{
    HRESULT hr;
    CopyMemory(g_clip[k], p, sizeof g_clip[k]);
    if (!h) return;
    hr = IDirect3DDevice8_SetClipPlane(g_dev, k, p);
    if (FAILED(hr)) check(FALSE, "SetClipPlane(%lu) (%08lx)", k, hr);
}

/* the rectangle in c through the shader, CLIPPLANEENABLE = mask */
static void clip_draw(DWORD h, int x0, int y0, int x1, int y1, DWORD c, DWORD mask)
{
    want_clipped(x0, y0, x1, y1, c, mask);
    if (!h) return;
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_CLIPPLANEENABLE, mask);
    vs_rect_c(4, x0, y0, x1, y1, c);
}

static void scene_vs_clip(void)
{
    DWORD h = make_vs(decl_v0, vs_clipw2, "oPos = 2 * m4x4 (w = 2), for user clip planes");
    D3DMATRIX wm, vm;
    ident(&wm);
    wm._41 = -0.25f; wm._42 = 0.5f;
    ident(&vm);
    vm._41 = 0.5f; vm._42 = 0.25f;
    if (h) {
        IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &wm);
        IDirect3DDevice8_SetTransform(g_dev, D3DTS_VIEW, &vm);
        vs_consts();
        VSC(5, 2, 2, 2, 2);
        IDirect3DDevice8_SetVertexShader(g_dev, h);
    }
    ZeroMemory(g_clip, sizeof g_clip);
    switch (g_arg) {
    case 0:
    case 1:
        clip_plane(h, 0, clip_p[0]);
        clip_plane(h, 3, clip_p[1]);
        clip_draw(h, CLIP_Q, 0x0000FF00, g_arg ? 0 : 0x9);
        break;
    case 2:
        clip_plane(h, 0, clip_p[3]);
        clip_plane(h, 3, clip_p[4]);
        clip_draw(h, CLIP_Q, 0x0000FF00, 0x9);
        break;
    default:
        clip_plane(h, 0, clip_p[0]);
        clip_plane(h, 3, clip_p[1]);
        clip_draw(h, CLIP_Q, 0x00FF0000, 0x9);      /* red: x >= 64, x - y <= 32 */
        clip_plane(h, 0, clip_p[2]);
        clip_draw(h, CLIP_Q, 0x000000FF, 0x1);      /* blue: x <= 64 */
        clip_draw(h, 88, 16, 112, 40, 0x0000FF00, 0);   /* green: where both cut, whole */
        break;
    }
    if (!h) return;
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_CLIPPLANEENABLE, 0);
    xf_ortho();
    drop_vs(h);
}

/* -------------------------------------------------- pixel shader scenes */

/* Transformed vertices for the pixel shader scenes: TLV (x, y, z, rhw,
 * diffuse), then the texture coordinate floats the FVF declares, packed
 * at the FVF's stride. Strip order (x0,y0) (x1,y0) (x0,y1) (x1,y1). */
typedef union { float f; DWORD d; } FW;
static FW g_psv[4 * 17];
static void ps_quad(float x0, float y0, float x1, float y1, DWORD c, UINT ntc, const float tc[4][12], DWORD fvf)
{
    UINT k, i, words = 5 + ntc;
    for (k = 0; k < 4; k++) {
        FW *v = g_psv + k * words;
        v[0].f = k & 1 ? x1 : x0; v[1].f = k & 2 ? y1 : y0; v[2].f = 0.5f; v[3].f = 1.0f;
        v[4].d = c;
        for (i = 0; i < ntc; i++) v[5 + i].f = tc[k][i];
    }
    IDirect3DDevice8_SetVertexShader(g_dev, fvf);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, g_psv, words * 4);
}

/* components at..at+1 of each vertex: the quad's 2D coordinates u0..u1, v0..v1 */
static void tc_2d(float tc[4][12], UINT at, float u0, float v0, float u1, float v1)
{
    int k;
    for (k = 0; k < 4; k++) { tc[k][at] = k & 1 ? u1 : u0; tc[k][at + 1] = k & 2 ? v1 : v0; }
}

/* components at..at+n-1 of each vertex: the same n values */
static void tc_const(float tc[4][12], UINT at, UINT n, float a, float b, float c, float d)
{
    int k;
    for (k = 0; k < 4; k++) {
        tc[k][at] = a;
        if (n > 1) tc[k][at + 1] = b;
        if (n > 2) tc[k][at + 2] = c;
        if (n > 3) tc[k][at + 3] = d;
    }
}

#define FVF_T2       (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1)
#define FVF_T3       (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE3(0))
#define FVF_T4       (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE4(0))
#define FVF_T2T2     (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX2)
#define FVF_T2x5     (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX5)
#define FVF_T2T3T3   (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX3 | D3DFVF_TEXCOORDSIZE3(1) | D3DFVF_TEXCOORDSIZE3(2))
#define FVF_T2T3T3T3 (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX4 | D3DFVF_TEXCOORDSIZE3(1) | D3DFVF_TEXCOORDSIZE3(2) | \
                      D3DFVF_TEXCOORDSIZE3(3))

/* stage s samples t point-filtered with the addressing mode a */
static void ps_stage(DWORD s, IDirect3DBaseTexture8 *t, DWORD a)
{
    IDirect3DDevice8_SetTexture(g_dev, s, t);
    IDirect3DDevice8_SetTextureStageState(g_dev, s, D3DTSS_MAGFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, s, D3DTSS_MINFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, s, D3DTSS_MIPFILTER, D3DTEXF_NONE);
    IDirect3DDevice8_SetTextureStageState(g_dev, s, D3DTSS_ADDRESSU, a);
    IDirect3DDevice8_SetTextureStageState(g_dev, s, D3DTSS_ADDRESSV, a);
}

/* after a pixel shader scene: no shader, no textures, default addressing */
static void ps_done(DWORD h)
{
    DWORD s;
    drop_ps(h);
    for (s = 0; s < 4; s++) {
        IDirect3DDevice8_SetTexture(g_dev, s, NULL);
        IDirect3DDevice8_SetTextureStageState(g_dev, s, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
        IDirect3DDevice8_SetTextureStageState(g_dev, s, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
    }
}

/* The 4x4 "map": texel (x, y) = (x * 85, y * 85, 128), 16 colours, so a
 * sampled block says which texel it read. The scenes draw it over a
 * 64x64 quad in 16x16 blocks. */
static DWORD map_col(int tx, int ty) { return ((DWORD)(tx * 85) << 16) | ((DWORD)(ty * 85) << 8) | 0x80; }
static DWORD tx_map(UINT l, UINT x, UINT y) { (void)l; return 0xFF000000 | map_col((int)x, (int)y); }
/* alpha and red at texel centres of the map: (32 + 64 x) / 255 * 4 = x + 0.5 */
static DWORD tx_ar(UINT l, UINT x, UINT y) { (void)l; return ((DWORD)(32 + 64 * x) << 24) | ((DWORD)(32 + 64 * y) << 16); }
static DWORD tx_rg(UINT l, UINT x, UINT y) { (void)l; return 0xFF000000 | ((DWORD)(32 + 64 * x) << 16) | ((DWORD)(32 + 64 * y) << 8); }
static DWORD tx_solid(UINT l, UINT x, UINT y) { (void)l; (void)x; (void)y; return 0xFFFF99FF; }
/* texel i = x + 4 y points (after _bx2) along cube face i % 6: +X -X +Y -Y +Z -Z */
static DWORD tx_dirs(UINT l, UINT x, UINT y)
{
    static const DWORD d[6] = { 0xFFFF8080, 0xFF008080, 0xFF80FF80, 0xFF800080, 0xFF8080FF, 0xFF808000 };
    (void)l;
    return d[(x + 4 * y) % 6];
}
static IDirect3DTexture8 *g_map, *g_ar, *g_rg, *g_solid, *g_dirs;
static IDirect3DCubeTexture8 *g_pcube;

/* the 64x64 quad at the origin in 16x16 blocks: block (bx, by) in f(bx, by) */
static void want_blocks(DWORD (*f)(int bx, int by))
{
    int x, y;
    want_fill(0x00202020);
    for (y = 0; y < 64; y++)
        for (x = 0; x < 64; x++) want[y][x] = f(x / 16, y / 16) & 0x00FFFFFF;
}

static DWORD mulc(DWORD a, DWORD b)     /* per channel a * b / 255, rounded */
{
    DWORD out = 0;
    int s;
    for (s = 0; s < 24; s += 8) out |= ((((a >> s) & 255) * ((b >> s) & 255) + 127) / 255) << s;
    return out;
}

static DWORD g_psh;                     /* the scene's shader handle(s) */
static DWORD g_psh2;

/* tex t0, mul r0, t0, c0: the checker modulated by c0 = (1, 0.6, 0.2) */
static DWORD f_mod(int bx, int by) { return mulc(tx_checker(0, bx, by), 0x00FF9933); }
static void scene_ps_mod(void)
{
    float tc[4][12];
    g_psh = make_ps(ps_mod, "ps_1_1 tex t0; mul r0, t0, c0");
    want_blocks(f_mod);
    if (!g_psh || !g_stex) return;
    ps_stage(0, (IDirect3DBaseTexture8 *)g_stex, D3DTADDRESS_CLAMP);
    PSC(0, 1.0f, 0.6f, 0.2f, 1.0f);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    ps_quad(0, 0, 64, 64, 0xFFFFFFFF, 2, tc, FVF_T2);
    ps_done(g_psh);
}

/* A stage the shader samples without a texture reads opaque black: r0 =
 * t1.a * c0 + t1 = c0. A draw with the checker in stage 1 comes first, on
 * the right, so that a driver which leaves the unit alone shows it. */
static DWORD f_null(int bx, int by) { (void)bx; (void)by; return 0x00336699; }
static void scene_ps_null(void)
{
    float tc[4][12];
    int x, y;
    g_psh = make_ps(ps_null, "ps_1_1 tex t0, t1; mad r0, t1.a, c0, t1");
    want_blocks(f_null);
    for (y = 0; y < 64; y++)
        for (x = 64; x < 128; x++) want[y][x] = tx_checker(0, (UINT)(x - 64) / 16, (UINT)y / 16) & 0x00FFFFFF;
    if (!g_psh || !g_stex) return;
    ps_stage(0, (IDirect3DBaseTexture8 *)g_stex, D3DTADDRESS_CLAMP);
    ps_stage(1, (IDirect3DBaseTexture8 *)g_stex, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    tc_2d(tc, 2, TQ0, TQ0, TQ1, TQ1);
    PSC(0, 0.0f, 0.0f, 0.0f, 0.0f);
    ps_quad(64, 0, 128, 64, 0xFFFFFFFF, 4, tc, FVF_T2T2);
    IDirect3DDevice8_SetTexture(g_dev, 1, NULL);
    PSC(0, 0.2f, 0.4f, 0.6f, 1.0f);
    ps_quad(0, 0, 64, 64, 0xFFFFFFFF, 4, tc, FVF_T2T2);
    ps_done(g_psh);
}

/* Wine d3d9 visual.c constant_clamp_ps_test: c1 = (1.25, -0.5, -1.5),
 * c2 = (-0.5, 1.25, 2) are clamped to [-1, 1] when a 1.x shader reads
 * them (the def in the 1.4 shader too): mov r1, c1; add r0, r1, c2 =
 * (0.5, 0.5, 0), 0x808000 (half values: tolerance 1) */
static void scene_ps_clamp(void)
{
    float tc[4][12];
    g_psh = make_ps(ps_clamp11, "constant clamp, ps_1_1");
    g_psh2 = make_ps(ps_clamp14, "constant clamp, ps_1_4 with def c2");
    want_fill(0x00202020);
    want_rect(8, 8, 56, 56, 0x00808000);
    want_rect(72, 8, 120, 56, 0x00808000);
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    PSC(1, 1.25f, -0.5f, -1.5f, 1.0f);
    PSC(2, -0.5f, 1.25f, 2.0f, 1.0f);
    if (g_psh) {
        IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
        ps_quad(8, 8, 56, 56, 0xFFFFFFFF, 2, tc, FVF_T2);
    }
    if (g_psh2) {
        IDirect3DDevice8_SetPixelShader(g_dev, g_psh2);
        ps_quad(72, 8, 120, 56, 0xFFFFFFFF, 2, tc, FVF_T2);
    }
    ps_done(g_psh);
    drop_ps(g_psh2);
}

/* source modifiers _bx2 and _bias, result shifts _x2 and _d2 on the
 * diffuse (204, 153, 102): bx2 (2v - 1) = (153, 51, 0); bias (v - 0.5) =
 * (76.5, 25.5, 0); x2 = (255, 255, 204); d2 = (102, 76.5, 51) */
static void scene_ps_mods(void)
{
    static const struct { const DWORD *code; const char *n; int x, y; DWORD want; } m[4] = {
        { ps_bx2, "v0_bx2", 8, 8, 0x00993300 }, { ps_bias, "v0_bias", 72, 8, 0x004C1900 },
        { ps_x2, "mov_x2", 8, 72, 0x00FFFFCC }, { ps_d2, "mov_d2", 72, 72, 0x00664C33 },
    };
    float tc[4][12];
    int i;
    want_fill(0x00202020);
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    for (i = 0; i < 4; i++) {
        DWORD h = make_ps(m[i].code, m[i].n);
        want_rect(m[i].x, m[i].y, m[i].x + 48, m[i].y + 48, m[i].want);
        if (!h) continue;
        IDirect3DDevice8_SetPixelShader(g_dev, h);
        ps_quad((float)m[i].x, (float)m[i].y, (float)(m[i].x + 48), (float)(m[i].y + 48), 0xFFCC9966, 2, tc, FVF_T2);
        drop_ps(h);
    }
}

/* co-issue: mul r0.rgb, v0, r0.a reads the r0.a from before the pair
 * (c0.a = 0.5), +mov r0.a, c1.a writes the alpha the alpha test sees
 * (GREATEREQUAL 0xC0): the left rectangle (204, 102, 0) * 0.5 = (102,
 * 51, 0) with c1.a = 1; the right one with c1.a = 0 is discarded */
static void scene_ps_coissue(void)
{
    float tc[4][12];
    g_psh = make_ps(ps_coissue, "co-issued mul.rgb + mov.a");
    want_fill(0x00202020);
    want_rect(8, 8, 56, 56, 0x00663300);
    if (!g_psh) return;
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHATESTENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHAREF, 0xC0);
    PSC(0, 0, 0, 0, 0.5f);
    PSC(1, 0, 0, 0, 1.0f);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    ps_quad(8, 8, 56, 56, 0xFFCC6600, 2, tc, FVF_T2);
    PSC(1, 0, 0, 0, 0.0f);
    ps_quad(72, 8, 120, 56, 0xFFCC6600, 2, tc, FVF_T2);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHATESTENABLE, FALSE);
    ps_done(g_psh);
}

/* Wine d3d8 visual.c cnd_test: cnd picks c1 (black) where its selector
 * is above 0.5, else c2 (white). ps_1_1 (left quad): the selector is
 * r0.a = u: white for x < 32, black from 32. ps_1_4 (right quad, x from
 * 64): per component with (u, v, 0): white, cyan, magenta, blue
 * quadrants. */
static void scene_ps_cnd(void)
{
    float tc[4][12];
    int x, y;
    g_psh = make_ps(ps_cnd11, "cnd, ps_1_1");
    g_psh2 = make_ps(ps_cnd14, "cnd, ps_1_4");
    want_fill(0x00202020);
    for (y = 0; y < 64; y++)
        for (x = 0; x < 64; x++) {
            want[y][x] = x < 32 ? 0x00FFFFFF : 0x00000000;
            want[y][64 + x] = (x < 32 ? 0x00FF0000 : 0) | (y < 32 ? 0x0000FF00 : 0) | 0x000000FF;
        }
    PSC(1, 0, 0, 0, 0);
    PSC(2, 1, 1, 1, 1);
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    if (g_psh) {
        IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
        ps_quad(0, 0, 64, 64, 0xFFFFFFFF, 2, tc, FVF_T2);
    }
    if (g_psh2) {
        IDirect3DDevice8_SetPixelShader(g_dev, g_psh2);
        ps_quad(64, 0, 128, 64, 0xFFFFFFFF, 2, tc, FVF_T2);
    }
    ps_done(g_psh);
    drop_ps(g_psh2);
}

/* lrp r0, c0, v0, c1 = c0 * v0 + (1 - c0) * c1 with c0 = 0.6, v0 red,
 * c1 blue: (0.6, 0, 0.4) = (153, 0, 102) */
static void scene_ps_lrp(void)
{
    float tc[4][12];
    g_psh = make_ps(ps_lrp, "lrp");
    want_fill(0x00202020);
    want_rect(8, 8, 120, 120, 0x00990066);
    if (!g_psh) return;
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    PSC(0, 0.6f, 0.6f, 0.6f, 1.0f);
    PSC(1, 0, 0, 1, 1);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    ps_quad(8, 8, 120, 120, 0xFFFF0000, 2, tc, FVF_T2);
    ps_done(g_psh);
}

/* a 4x4 V8U8 texture, every texel (du, dv) = (127, -127) = (1, -1) */
static D3DFORMAT g_bump2_fmt = D3DFMT_V8U8;    /* make_bump2's format (V8U8, or L6V5U5 with the same values) */
static IDirect3DTexture8 *make_bump2(WORD dudv)
{
    IDirect3DTexture8 *t = NULL;
    D3DLOCKED_RECT lr;
    UINT x, y;
    if (FAILED(IDirect3DDevice8_CreateTexture(g_dev, 4, 4, 1, 0, g_bump2_fmt, D3DPOOL_MANAGED, &t))) return NULL;
    if (FAILED(IDirect3DTexture8_LockRect(t, 0, &lr, NULL, 0))) { IDirect3DTexture8_Release(t); return NULL; }
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++) ((WORD *)((BYTE *)lr.pBits + y * lr.Pitch))[x] = dudv;
    IDirect3DTexture8_UnlockRect(t, 0);
    return t;
}

/* Wine d3d9 visual.c texbem_test (its own values): tex t0 reads the
 * bump map (du, dv) = (1, -1), texbem t1, t0 samples stage 1 at t1 +
 * (du M00 + dv M10, du M01 + dv M11) with stage 1's BUMPENVMAT = (0.25,
 * 0.5, 0, 0): one texel right, two down (wrapping) in the map. A
 * transposed matrix would give (-0.25, 0) instead. With g_bump2_fmt
 * L6V5U5 the same (1, -1) as (15, -16) (hal32/d3d/texconv.h), through
 * the HAL's X8L8V8U8 copy. */
static DWORD f_texbem(int bx, int by) { return map_col((bx + 1) & 3, (by + 2) & 3); }
static void scene_ps_texbem(void)
{
    float tc[4][12];
    IDirect3DTexture8 *bump = make_bump2(g_bump2_fmt == D3DFMT_L6V5U5 ? 0x020F : 0x817F);
    g_psh = make_ps(ps_texbem, "texbem");
    check(bump != NULL, "4x4 %s bump map for texbem", g_bump2_fmt == D3DFMT_L6V5U5 ? "L6V5U5" : "V8U8");
    want_blocks(f_texbem);
    if (!g_psh || !bump || !g_map) { if (bump) IDirect3DTexture8_Release(bump); return; }
    ps_stage(0, (IDirect3DBaseTexture8 *)bump, D3DTADDRESS_WRAP);
    ps_stage(1, (IDirect3DBaseTexture8 *)g_map, D3DTADDRESS_WRAP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_BUMPENVMAT00, 0x3E800000);   /* 0.25 */
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_BUMPENVMAT01, 0x3F000000);   /* 0.5 */
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_BUMPENVMAT10, 0);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_BUMPENVMAT11, 0);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    tc_2d(tc, 2, TQ0, TQ0, TQ1, TQ1);
    ps_quad(0, 0, 64, 64, 0xFFFFFFFF, 4, tc, FVF_T2T2);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_BUMPENVMAT00, 0);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_BUMPENVMAT01, 0);
    ps_done(g_psh);
    IDirect3DTexture8_Release(bump);
}

/* Textures released right after a draw that samples them, while the card
 * still draws: the driver may give a texture's memory back only after the
 * draw's own fence. Each draw is one strip that covers the target REL_LAYERS
 * times, 20 ms and more on a GTS 250, so a release that waits for an
 * earlier fence frees the texture under the draw. What is then read is 0, and
 * the card logs TRAP_TEXTURE.
 *
 * rel_new: one draw of two textures never used before. Binding the second
 * one uploads it, and that upload goes out ahead of the draw.
 * rel_known: 16 textures drawn once before, then a strip with each through a
 * viewport of its own. Together their vertices go round the driver's 16 MB
 * ring, which sends the draws before that point off in the middle of one. */
#define REL_LAYERS 20000                /* two vertices each: 1.1 MB, three draws to a 4 MB part of the ring */
#define REL_TEX 16                      /* so the 13th draw at the latest comes round to the first one's part */
#define REL_BYTES ((2 * REL_LAYERS + 4 * REL_TEX) * sizeof(TTLV))
static DWORD rel_col;
static DWORD tx_rel(UINT l, UINT x, UINT y) { (void)l; (void)x; (void)y; return 0xFF000000 | rel_col; }

static IDirect3DVertexBuffer8 *rel_strip(void)
{
    IDirect3DVertexBuffer8 *vb = NULL;
    BYTE *p;
    UINT i;
    if (FAILED(IDirect3DDevice8_CreateVertexBuffer(g_dev, REL_BYTES, D3DUSAGE_WRITEONLY, TTLV_FVF, D3DPOOL_DEFAULT, &vb)))
        return NULL;
    if (FAILED(IDirect3DVertexBuffer8_Lock(vb, 0, REL_BYTES, &p, 0))) {
        IDirect3DVertexBuffer8_Release(vb);
        return NULL;
    }
    for (i = 0; i < REL_BYTES / sizeof(TTLV); i++)
        ((TTLV *)p)[i] = ttv(i & 1 ? (float)W : 0.0f, i & 2 ? (float)H : 0.0f, (float)(i & 1), (float)(i >> 1 & 1));
    IDirect3DVertexBuffer8_Unlock(vb);
    return vb;
}

static void rel_draw(IDirect3DVertexBuffer8 *vb, UINT start)
{
    HRESULT hr;
    IDirect3DDevice8_SetVertexShader(g_dev, TTLV_FVF);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, vb, sizeof(TTLV));
    hr = IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLESTRIP, start, 2 * REL_LAYERS - 2);
    if (FAILED(hr)) check(FALSE, "textures released under a draw: DrawPrimitive %08lx", hr);
}

static void scene_rel_new(void)
{
    IDirect3DVertexBuffer8 *vb = rel_strip();
    IDirect3DTexture8 *a, *b;
    rel_col = 0xC00000;
    a = make_tex(4, 4, 1, tx_rel);
    rel_col = 0x0060C0;
    b = make_tex(4, 4, 1, tx_rel);
    want_fill(0x00C060C0);
    if (vb && a && b) {
        tex_stage(a, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE);
        ps_stage(1, (IDirect3DBaseTexture8 *)b, D3DTADDRESS_CLAMP);
        IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_TEXCOORDINDEX, 0);
        IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_COLOROP, D3DTOP_ADD);
        IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_COLORARG2, D3DTA_CURRENT);
        rel_draw(vb, 0);
        IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_TEXCOORDINDEX, 1);
        IDirect3DDevice8_SetStreamSource(g_dev, 0, NULL, 0);
        ps_done(0);
    } else check(FALSE, "textures released under a draw: the buffer and the textures");
    if (a) IDirect3DTexture8_Release(a);    /* the one bound before the other's upload goes first */
    if (b) IDirect3DTexture8_Release(b);
    if (vb) IDirect3DVertexBuffer8_Release(vb);
}

static void scene_rel_known(void)
{
    IDirect3DVertexBuffer8 *vb = rel_strip();
    IDirect3DTexture8 *t[REL_TEX];
    D3DVIEWPORT8 vp = { 0, 0, W, H, 0.0f, 1.0f };
    BOOL ok = vb != NULL;
    int i;
    for (i = 0; i < REL_TEX; i++) {
        rel_col = 0xFF0000 | (DWORD)(i * 17) << 8 | (DWORD)(255 - i * 17);
        want_rect(i * (W / REL_TEX), 0, (i + 1) * (W / REL_TEX), H, rel_col);
        if (!(t[i] = make_tex(4, 4, 1, tx_rel))) ok = FALSE;
    }
    if (ok) {
        for (i = 0; i < REL_TEX; i++) {
            tex_stage(t[i], D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE);
            tex_quad(0, 0, 8, 8);
        }
        vp.Width = W / REL_TEX;
        for (i = 0; i < REL_TEX; i++) {
            vp.X = (DWORD)i * vp.Width;
            IDirect3DDevice8_SetViewport(g_dev, &vp);
            IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)t[i]);
            rel_draw(vb, 4 * (UINT)i);          /* a start of its own: no earlier copy holds these vertices */
        }
        vp.X = 0;
        vp.Width = W;
        IDirect3DDevice8_SetViewport(g_dev, &vp);
        IDirect3DDevice8_SetStreamSource(g_dev, 0, NULL, 0);
        ps_done(0);
    } else check(FALSE, "textures released under a draw: the buffer and the textures");
    for (i = 0; i < REL_TEX; i++)
        if (t[i]) IDirect3DTexture8_Release(t[i]);
    if (vb) IDirect3DVertexBuffer8_Release(vb);
}

/* texreg2ar t1, t0 samples stage 1 at (t0.a, t0.r): the "ar" texture
 * holds the map's texel centres in alpha and red, so the map appears as
 * it is (a wrong channel pair would give one column or row) */
static DWORD f_ident(int bx, int by) { return map_col(bx, by); }
static void scene_ps_texreg2ar(void)
{
    float tc[4][12];
    g_psh = make_ps(ps_texreg2ar, "texreg2ar");
    want_blocks(f_ident);
    if (!g_psh || !g_ar || !g_map) return;
    ps_stage(0, (IDirect3DBaseTexture8 *)g_ar, D3DTADDRESS_CLAMP);
    ps_stage(1, (IDirect3DBaseTexture8 *)g_map, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    tc_2d(tc, 2, TQ0, TQ0, TQ1, TQ1);
    ps_quad(0, 0, 64, 64, 0xFFFFFFFF, 4, tc, FVF_T2T2);
    ps_done(g_psh);
}

/* texm3x2pad t1, t0 / texm3x2tex t2, t0: stage 2 sampled at (t1 . t0,
 * t2 . t0) with t1 = (0, 1, 0), t2 = (1, 0, 0) and t0 = the "rg" texture
 * (red = column centre, green = row centre): the map transposed */
static DWORD f_transp(int bx, int by) { return map_col(by, bx); }
static void scene_ps_texm3x2(void)
{
    float tc[4][12];
    g_psh = make_ps(ps_texm3x2tex, "texm3x2pad + texm3x2tex");
    want_blocks(f_transp);
    if (!g_psh || !g_rg || !g_map) return;
    ps_stage(0, (IDirect3DBaseTexture8 *)g_rg, D3DTADDRESS_CLAMP);
    ps_stage(2, (IDirect3DBaseTexture8 *)g_map, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    tc_const(tc, 2, 3, 0, 1, 0, 0);
    tc_const(tc, 5, 3, 1, 0, 0, 0);
    ps_quad(0, 0, 64, 64, 0xFFFFFFFF, 8, tc, FVF_T2T3T3);
    ps_done(g_psh);
}

/* Wine d3d9 visual.c texkill_test: texkill t0 discards where t0.x, .y
 * or .z is negative, .w is ignored. The left quad's x and y cross 0 at
 * pixel 32 (w = -1 everywhere): only its lower-right quarter stays, red
 * (c0). The right quad has z = -1: nothing. */
static void scene_ps_texkill(void)
{
    float tc[4][12];
    g_psh = make_ps(ps_texkill, "texkill");
    want_fill(0x00202020);
    want_rect(32, 32, 64, 64, 0x00FF0000);
    if (!g_psh) return;
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    tc_2d(tc, 0, (0.25f - 32.0f) / 32.0f, (0.25f - 32.0f) / 32.0f, (64.25f - 32.0f) / 32.0f, (64.25f - 32.0f) / 32.0f);
    tc_const(tc, 2, 2, 1.0f, -1.0f, 0, 0);
    ps_quad(0, 0, 64, 64, 0xFFFFFFFF, 4, tc, FVF_T4);
    tc_const(tc, 0, 4, 0.5f, 0.5f, -1.0f, 1.0f);
    ps_quad(72, 8, 120, 56, 0xFFFFFFFF, 4, tc, FVF_T4);
    ps_done(g_psh);
}

/* ps_1_4 phases: phase 1 scales the coordinates by 1/8 (texcrd, mul)
 * and samples stage 2 (solid (1, 0.6, 1)); phase 2 scales back with the
 * _x8 result shift and samples stage 1 (the map) through r0: the map
 * with its green at 0.6 */
static DWORD f_phase(int bx, int by) { return mulc(map_col(bx, by), 0x00FF99FF); }
static void scene_ps_phase(void)
{
    float tc[4][12];
    g_psh = make_ps(ps_phase, "ps_1_4 texcrd, texld, _x8, phase, texld r1, r0");
    want_blocks(f_phase);
    if (!g_psh || !g_map || !g_solid) return;
    ps_stage(1, (IDirect3DBaseTexture8 *)g_map, D3DTADDRESS_CLAMP);
    ps_stage(2, (IDirect3DBaseTexture8 *)g_solid, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    ps_quad(0, 0, 64, 64, 0xFFFFFFFF, 2, tc, FVF_T2);
    ps_done(g_psh);
}

/* The constant upload against the draw before it (docs/history/hardware-2026-12-13.md
 * 2026-11-08, 3DMark2001's Advanced Pixel Shader water): a long ps_1_4
 * (five texld, two of them dependent, lrp, and c0 read by its last
 * instruction) over a 4x4 grid of 32x32 quads, c0 set before every draw,
 * the grid drawn 8 times (128 draws). All five stages sample the solid
 * texture (dependent coordinates 1..2 clamp to it), so every quad must be
 * the solid colour times its own c0: white or (0.25, 0.5, 0.125). A block
 * of the other colour is the draw reading the next draw's c0. */
static void scene_ps_race(void)
{
    float tc[4][12];
    int pass, i, j;
    DWORD s;
    g_psh = make_ps(ps_race, "ps_1_4 five texld (two dependent), lrp, mul r0, r0, c0 last");
    want_fill(0x00202020);
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++)
            want_rect(i * 32, j * 32, i * 32 + 32, j * 32 + 32,
                      mulc(0x00FF99FF, (i + j) & 1 ? 0x00FFFFFF : 0x00408020));
    if (!g_psh || !g_solid) return;
    for (s = 0; s < 5; s++) ps_stage(s, (IDirect3DBaseTexture8 *)g_solid, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    /* t0..t4, one set each: the D3D8 runtime rejects a ps_1_4 that reads
     * a texture coordinate register twice (CreatePixelShader 8876086c) */
    for (s = 0; s < 5; s++) tc_2d(tc, s * 2, TQ0, TQ0, TQ1, TQ1);
    for (pass = 0; pass < 8; pass++)
        for (j = 0; j < 4; j++)
            for (i = 0; i < 4; i++) {
                if ((i + j) & 1) PSC(0, 1.0f, 1.0f, 1.0f, 1.0f);
                else PSC(0, 0.25f, 0.5f, 0.125f, 1.0f);
                ps_quad((float)(i * 32), (float)(j * 32), (float)(i * 32 + 32), (float)(j * 32 + 32), 0xFFFFFFFF, 10,
                        tc, FVF_T2x5);
            }
    ps_done(g_psh);
    IDirect3DDevice8_SetTexture(g_dev, 4, NULL);
    IDirect3DDevice8_SetTextureStageState(g_dev, 4, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 4, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
}

/* Wine d3d9 visual.c texdepth_test: the depth buffer holds a gradient
 * z = (x + 0.25) / 128 over a yellow quad (ZFUNC ALWAYS); then with
 * ZFUNC GREATER and no depth write the shader sets the depth to r5.x /
 * r5.y (constants clamp to [-1, 1]; w = 0 gives 1) and paints blue where
 * it passes: band y 0-20 with (0.25, 2) = 0.25: x < 32; y 20-40 with
 * (0.0625, 0.5) = 0.125: x < 16; y 40-64 with (0.5, 0) = 1: all. */
static void scene_ps_texdepth(void)
{
    float tc[4][12];
    TLV v[4];
    int k;
    g_psh = make_ps(ps_texdepth, "ps_1_4 texdepth");
    want_fill(0x00202020);
    want_rect(0, 0, 64, 64, 0x00FFFF00);
    want_rect(0, 0, 32, 20, 0x000000FF);
    want_rect(0, 20, 16, 40, 0x000000FF);
    want_rect(0, 40, 64, 64, 0x000000FF);
    if (!g_psh) return;
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZWRITEENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZFUNC, D3DCMP_ALWAYS);
    for (k = 0; k < 4; k++) {
        v[k] = tv(k & 1 ? 64.0f : 0.0f, k & 2 ? 64.0f : 0.0f, 0x00FFFF00);
        v[k].z = (k & 1 ? 64.25f : 0.25f) / 128.0f;
    }
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(TLV));
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZFUNC, D3DCMP_GREATER);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZWRITEENABLE, FALSE);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    PSC(0, 0.25f, 2.0f, 0, 0);
    ps_quad(0, 0, 64, 20, 0xFFFFFFFF, 2, tc, FVF_T2);
    PSC(0, 0.0625f, 0.5f, 0, 0);
    ps_quad(0, 20, 64, 40, 0xFFFFFFFF, 2, tc, FVF_T2);
    PSC(0, 0.5f, 0.0f, 0, 0);
    ps_quad(0, 40, 64, 64, 0xFFFFFFFF, 2, tc, FVF_T2);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZWRITEENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    ps_done(g_psh);
}

/* tex t0 on a stage with D3DTTFF_COUNT3 | D3DTTFF_PROJECTED: the 3D
 * coordinates (2u, 2v, 2) are divided by the third, the map appears as
 * it is (undivided they would wrap it twice) */
static void scene_ps_proj(void)
{
    float tc[4][12];
    int k;
    g_psh = make_ps(ps_tex, "tex t0 (projected stage)");
    want_blocks(f_ident);
    if (!g_psh || !g_map) return;
    ps_stage(0, (IDirect3DBaseTexture8 *)g_map, D3DTADDRESS_WRAP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT3 | D3DTTFF_PROJECTED);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    tc_2d(tc, 0, 2 * TQ0, 2 * TQ0, 2 * TQ1, 2 * TQ1);
    for (k = 0; k < 4; k++) tc[k][2] = 2.0f;
    ps_quad(0, 0, 64, 64, 0xFFFFFFFF, 3, tc, FVF_T3);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    ps_done(g_psh);
}

/* texm3x3pad/texm3x3tex with _bx2 sources and the identity in t1..t3:
 * the cube texture at stage 3 is looked up along the direction texel
 * (x, y) of the "dirs" texture encodes, face (x + 4 y) % 6 */
static DWORD f_cube(int bx, int by) { return cube_col((DWORD)((bx + 4 * by) % 6), 0); }
static void scene_ps_texm3x3(void)
{
    float tc[4][12];
    g_psh = make_ps(ps_texm3x3tex, "texm3x3pad x2 + texm3x3tex, cube");
    want_blocks(f_cube);
    if (!g_psh || !g_dirs || !g_pcube) return;
    ps_stage(0, (IDirect3DBaseTexture8 *)g_dirs, D3DTADDRESS_CLAMP);
    ps_stage(3, (IDirect3DBaseTexture8 *)g_pcube, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    tc_const(tc, 2, 3, 1, 0, 0, 0);
    tc_const(tc, 5, 3, 0, 1, 0, 0);
    tc_const(tc, 8, 3, 0, 0, 1, 0);
    ps_quad(0, 0, 64, 64, 0xFFFFFFFF, 11, tc, FVF_T2T3T3T3);
    ps_done(g_psh);
}

/* Q8W8V8U8 (D3DFORMAT 63 as a FOURCC): texel (x, y) = (U, V, W, Q) =
 * (ramp[x], ramp[y], 0, 127) with ramp = -127, -64, 64, 127, sampled
 * signed; the shader shows (t + 1) / 2: (0, 63, 192, 255) across, down,
 * blue 127.5 */
static const signed char q8ramp[4] = { -127, -64, 64, 127 };
static DWORD f_q8(int bx, int by)
{
    DWORD r = (DWORD)((q8ramp[bx] / 127.0f * 0.5f + 0.5f) * 255.0f + 0.5f);
    DWORD g = (DWORD)((q8ramp[by] / 127.0f * 0.5f + 0.5f) * 255.0f + 0.5f);
    return (r << 16) | (g << 8) | 0x80;
}
static void scene_ps_q8w8v8u8(void)
{
    float tc[4][12];
    IDirect3DTexture8 *t = NULL;
    D3DLOCKED_RECT lr;
    HRESULT hr = IDirect3DDevice8_CreateTexture(g_dev, 4, 4, 1, 0, D3DFMT_Q8W8V8U8, D3DPOOL_MANAGED, &t);
    UINT x, y;
    check(SUCCEEDED(hr), "4x4 Q8W8V8U8 texture (%08lx)", hr);
    g_psh = make_ps(ps_signed, "tex t0; mad r0, t0, 0.5, 0.5");
    want_blocks(f_q8);
    if (FAILED(hr) || !g_psh) { if (t) IDirect3DTexture8_Release(t); return; }
    if (SUCCEEDED(IDirect3DTexture8_LockRect(t, 0, &lr, NULL, 0))) {
        for (y = 0; y < 4; y++)
            for (x = 0; x < 4; x++) {
                BYTE *p = (BYTE *)lr.pBits + y * lr.Pitch + x * 4;
                p[0] = (BYTE)q8ramp[x]; p[1] = (BYTE)q8ramp[y]; p[2] = 0; p[3] = 127;
            }
        IDirect3DTexture8_UnlockRect(t, 0);
    } else check(FALSE, "Q8W8V8U8 LockRect");
    ps_stage(0, (IDirect3DBaseTexture8 *)t, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    tc_2d(tc, 0, TQ0, TQ0, TQ1, TQ1);
    ps_quad(0, 0, 64, 64, 0xFFFFFFFF, 2, tc, FVF_T2);
    ps_done(g_psh);
    IDirect3DTexture8_Release(t);
}

/* Wine d3d8 visual.c fog_with_shader_test, rows "only pixel shader":
 * fog is applied after a pixel shader (mov r0, v0) from the depth
 * (FOGTABLEMODE LINEAR, g_arg 0) or the vertex (FOGVERTEXMODE LINEAR,
 * g_arg 1), start 0.1, end 0.9, colour green: red at z = 0.74 gives
 * factor 0.2, (51, 204, 0); z = 0.1 stays red, z = 0.9 is green */
static void scene_ps_fog(void)
{
    LV v[18];
    int k;
    g_psh = make_ps(ps_v0, "mov r0, v0 (fog after it)");
    want_fill(0x00202020);
    want_rect(8, 8, 40, 30, 0x00FF0000);
    want_rect(50, 20, 100, 60, 0x0033CC00);
    want_rect(20, 70, 90, 120, 0x0000FF00);
    if (!g_psh) return;
    xf_ortho();
    lv_rect(v, R1);
    lv_rect(v + 6, R2);
    lv_rect(v + 12, R3);
    for (k = 0; k < 18; k++) { v[k].c = 0xFFFF0000; v[k].z = k < 6 ? 0.1f : k < 12 ? 0.74f : 0.9f; }
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGCOLOR, 0xFF00FF00);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGTABLEMODE, g_arg ? D3DFOG_NONE : D3DFOG_LINEAR);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGVERTEXMODE, g_arg ? D3DFOG_LINEAR : D3DFOG_NONE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGSTART, 0x3DCCCCCD);     /* 0.1 */
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGEND, 0x3F666666);       /* 0.9 */
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    IDirect3DDevice8_SetVertexShader(g_dev, LV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 6, v, sizeof(LV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGTABLEMODE, D3DFOG_NONE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_FOGVERTEXMODE, D3DFOG_NONE);
    ps_done(g_psh);
}

/* ---------------------------------------- state blocks with shaders (P3) */

/* A vertex shader colouring from c4 and a pixel shader multiplying by
 * c0. CreateStateBlock(D3DSBT_ALL) over c4 white, the pixel shader set,
 * c0 = (1, 0.6, 0.2); then c4 blue, c0 grey, no pixel shader: the left
 * rectangle is blue (fixed function). Applied: the right one is (255,
 * 153, 51); a constant not restored gives (0, 0, 51) or (51, 51, 51), the
 * shader handle not restored white. */
static void scene_sb_all(void)
{
    DWORD hv = make_vs(decl_v0, vs_m4x4_const, "for the state block scenes"), sb = 0;
    HRESULT hr;
    g_psh = make_ps(ps_mulv0c0, "mul r0, v0, c0 (state blocks)");
    want_fill(0x00202020);
    want_rect(8, 8, 56, 56, 0x000000FF);
    want_rect(72, 8, 120, 56, 0x00FF9933);
    if (!hv || !g_psh) { drop_vs(hv); drop_ps(g_psh); return; }
    vs_consts();
    VSC(4, 1, 1, 1, 1);
    PSC(0, 1.0f, 0.6f, 0.2f, 1.0f);
    IDirect3DDevice8_SetVertexShader(g_dev, hv);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    hr = IDirect3DDevice8_CreateStateBlock(g_dev, D3DSBT_ALL, &sb);
    check(SUCCEEDED(hr), "CreateStateBlock(D3DSBT_ALL) with shaders bound (%08lx), handle %lx", hr, sb);
    VSC(4, 0, 0, 1, 1);
    PSC(0, 0.2f, 0.2f, 0.2f, 1.0f);
    IDirect3DDevice8_SetPixelShader(g_dev, 0);
    vs_rect(8, 8, 56, 56);
    if (sb) {
        IDirect3DDevice8_ApplyStateBlock(g_dev, sb);
        vs_rect(72, 8, 120, 56);
        IDirect3DDevice8_DeleteStateBlock(g_dev, sb);
    }
    IDirect3DDevice8_SetPixelShader(g_dev, 0);
    drop_ps(g_psh);
    drop_vs(hv);
}

/* A block recorded with SetPixelShader, SetPixelShaderConstant c0 =
 * (0.2, 1, 0.6) and SetVertexShaderConstant c4 = (1, 0.4, 1): recording
 * leaves the device alone (left rectangle white, no pixel shader);
 * applied: (51, 102, 153). */
static void scene_sb_record(void)
{
    DWORD hv = make_vs(decl_v0, vs_m4x4_const, "for the recorded block"), sb = 0;
    HRESULT hr;
    g_psh = make_ps(ps_mulv0c0, "mul r0, v0, c0 (recorded block)");
    want_fill(0x00202020);
    want_rect(8, 8, 56, 56, 0x00FFFFFF);
    want_rect(72, 8, 120, 56, 0x00336699);
    if (!hv || !g_psh) { drop_vs(hv); drop_ps(g_psh); return; }
    vs_consts();
    VSC(4, 1, 1, 1, 1);
    PSC(0, 1, 1, 1, 1);
    IDirect3DDevice8_SetVertexShader(g_dev, hv);
    IDirect3DDevice8_SetPixelShader(g_dev, 0);
    IDirect3DDevice8_BeginStateBlock(g_dev);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    PSC(0, 0.2f, 1.0f, 0.6f, 1.0f);
    VSC(4, 1.0f, 0.4f, 1.0f, 1.0f);
    hr = IDirect3DDevice8_EndStateBlock(g_dev, &sb);
    check(SUCCEEDED(hr), "EndStateBlock of SetPixelShader + shader constants (%08lx), handle %lx", hr, sb);
    vs_rect(8, 8, 56, 56);
    if (sb) {
        IDirect3DDevice8_ApplyStateBlock(g_dev, sb);
        vs_rect(72, 8, 120, 56);
        IDirect3DDevice8_DeleteStateBlock(g_dev, sb);
    }
    drop_ps(g_psh);
    drop_vs(hv);
}

/* the shader scenes, after the fixed-function ones */
/* ---------------------------- alpha-tested mipmapped DXT at a distance */

/* 3DMark2001's Advanced Pixel Shader vegetation (2026-11-09): sprites
 * with an alpha-tested DXT texture, minified. A 64x64 texture of 7 levels
 * whose alpha alternates per level between passing and failing
 * GREATEREQUAL 0x80 (DXT5: alpha0 = alpha1 = the level's alpha, indices
 * 0; DXT1: four-colour blocks, opaque, on even levels, three-colour
 * blocks with every index 3, transparent black, on odd ones), each level
 * its own colour. Four quads with the texture once across them, 64, 32,
 * 16 and 8 pixels wide (LOD 0, 1, 2, 3): with mip filter POINT each
 * shows its level where that level's alpha passes and the background
 * where it does not; LINEAR at these whole LODs the same; NONE level 0
 * everywhere. Through the fixed-function stage (alpha SELECTARG1
 * TEXTURE) and through ps_1_1 "tex t0, mov r0, t0" (3DMark's shader). */
static const DWORD dxt_col[7] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00, 0xFFFF00FF, 0xFF00FFFF,
                                  0xFFFFFFFF };
static const BYTE dxt5_a[7] = { 0xFF, 0x40, 0xC0, 0x10, 0xE0, 0x00, 0xA0 };
static const DWORD ps_tex_mov[] = { 0xFFFF0101, 0x00000042, 0xB00F0000, 0x00000001, 0x800F0000, 0xB0E40000,
                                    0x0000FFFF };
static D3DFORMAT g_dxtfmt;
static IDirect3DTexture8 *g_dxt;
static DWORD g_dxtmip, g_dxtps;

static BOOL dxt_passes(DWORD l)        /* the level's alpha passes GREATEREQUAL 0x80 */
{
    return g_dxtfmt == D3DFMT_DXT1 ? !(l & 1) : dxt5_a[l] >= 0x80;
}

static IDirect3DTexture8 *make_dxt_alpha(D3DFORMAT fmt)
{
    IDirect3DTexture8 *t = NULL;
    DWORD l, x, y;
    if (FAILED(IDirect3DDevice8_CreateTexture(g_dev, 64, 64, 7, 0, fmt, D3DPOOL_MANAGED, &t))) return NULL;
    for (l = 0; l < 7; l++) {
        D3DLOCKED_RECT lr;
        DWORD n = 64 >> l;
        if (FAILED(IDirect3DTexture8_LockRect(t, l, &lr, NULL, 0))) {
            IDirect3DTexture8_Release(t);
            return NULL;
        }
        for (y = 0; y < (n + 3) / 4; y++)
            for (x = 0; x < (n + 3) / 4; x++)
                if (fmt == D3DFMT_DXT1) {
                    WORD *b = (WORD *)((BYTE *)lr.pBits + y * lr.Pitch + x * 8);
                    if (l & 1) {        /* colour0 <= colour1, every index 3: transparent black */
                        b[0] = 0;
                        b[1] = to565(dxt_col[l]);
                        b[2] = b[3] = 0xFFFF;
                    } else {            /* colour0 > colour1, index 0: opaque colour0 */
                        b[0] = to565(dxt_col[l]);
                        b[1] = 0;
                        b[2] = b[3] = 0;
                    }
                } else {
                    BYTE *b = (BYTE *)lr.pBits + y * lr.Pitch + x * 16;
                    WORD *c = (WORD *)(b + 8);
                    b[0] = b[1] = dxt5_a[l];
                    b[2] = b[3] = b[4] = b[5] = b[6] = b[7] = 0;
                    c[0] = c[1] = to565(dxt_col[l]);
                    c[2] = c[3] = 0;
                }
        IDirect3DTexture8_UnlockRect(t, l);
    }
    return t;
}

static void s_dxt_alpha(void)
{
    static const int sz[4] = { 64, 32, 16, 8 }, x0[4] = { 0, 66, 100, 118 };
    DWORD q, h = 0;
    want_fill(0x00202020);
    tex_stage(g_dxt, D3DTEXF_POINT, D3DTEXF_POINT, g_dxtmip);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHATESTENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHAREF, 0x80);
    if (g_dxtps && !(h = make_ps(ps_tex_mov, "ps_1_1 tex t0, mov r0, t0"))) return;
    if (h) IDirect3DDevice8_SetPixelShader(g_dev, h);
    for (q = 0; q < 4; q++) {
        DWORD lvl = g_dxtmip == D3DTEXF_NONE ? 0 : q;
        tex_quad((float)x0[q], 0, (float)(x0[q] + sz[q]), (float)sz[q]);
        if (dxt_passes(lvl)) want_rect(x0[q], 0, x0[q] + sz[q], sz[q], dxt_col[lvl] & 0x00FFFFFF);
    }
    if (h) drop_ps(h);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHATESTENABLE, FALSE);
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
}

static void dxt_alpha_tests(void)
{
    static const struct { D3DFORMAT f; const char *n; } df[] = { { D3DFMT_DXT1, "DXT1" }, { D3DFMT_DXT5, "DXT5" } };
    static const struct { DWORD mip; const char *n; } mf[] = {
        { D3DTEXF_POINT, "POINT" }, { D3DTEXF_LINEAR, "LINEAR" }, { D3DTEXF_NONE, "NONE" } };
    char name[128];
    UINT i, m;
    for (i = 0; i < sizeof df / sizeof df[0]; i++) {
        g_dxtfmt = df[i].f;
        g_dxt = make_dxt_alpha(df[i].f);
        check(g_dxt != NULL, "%s texture 64x64, 7 levels, alpha per level (CreateTexture, managed)", df[i].n);
        if (!g_dxt) continue;
        for (m = 0; m < sizeof mf / sizeof mf[0]; m++)
            for (g_dxtps = 0; g_dxtps < 2; g_dxtps++) {
                g_dxtmip = mf[m].mip;
                wsprintfA(name, "alpha test GREATEREQUAL 0x80, mipmapped %s at LOD 0-3, mip filter %s%s", df[i].n,
                          mf[m].n, g_dxtps ? ", ps_1_1 tex/mov" : "");
                run(s_dxt_alpha, name, 8);
            }
        IDirect3DTexture8_Release(g_dxt);
    }
}

/* ------------------------------------------------ cube map face edges
 * D3D cube maps filter within a face; on this card WRAP addressing makes
 * linear filtering at a face's edge pull in the same face's opposite edge
 * (docs/hw/3d.md "Cube maps"), so the HAL forces CLAMP_TO_EDGE on cube
 * textures whatever ADDRESSU/V/W say. An 8x8 cube of one level whose
 * faces carry a gradient (texel (x, y) of face f: red 32 x, green 32 y,
 * blue 40 f) is magnified LINEAR onto two 56x56 quads through ps_1_1
 * "tex t0, mov r0, t0", the directions (1, v, u) spanning the +X face
 * with u, v from -1 to 1 shifted by a quarter pixel (every sample inside
 * the face, the outermost a quarter pixel from its edge, so no tie
 * between axes picks a neighbour face): the left quad with WRAP, the
 * right one, 64 pixels on, with CLAMP. The halves must agree within 2 at
 * every pixel, and the CLAMP half must show the face's gradient (else a
 * texture that never sampled would pass). Below them the same gradient
 * as a 2D texture with WRAP and CLAMP, reported only ("info:"): there
 * WRAP does bleed at the edges, which shows the comparison can see one.
 * The quads are "any" for run()'s own model (it checks the background);
 * cube_edges_report compares the halves. */
#define CE_N 56                         /* the quads' size */
#define CE_NAME "cube map: WRAP addressing renders as CLAMP_TO_EDGE (linear, face edges)"
static const int ce_x[2] = { 4, 68 }, ce_y[2] = { 4, 68 };  /* WRAP / CLAMP column; cube / 2D row */
static IDirect3DCubeTexture8 *g_ecube;
static IDirect3DTexture8 *g_egrad;
static DWORD g_eps;

static DWORD grad_col(DWORD f, UINT x, UINT y)
{
    return 0xFF000000 | (DWORD)(x * 32) << 16 | (DWORD)(y * 32) << 8 | f * 40;
}
static DWORD tx_grad(UINT l, UINT x, UINT y) { (void)l; return grad_col(0, x, y); }

static IDirect3DCubeTexture8 *make_grad_cube(void)
{
    IDirect3DCubeTexture8 *t = NULL;
    DWORD f;
    UINT x, y;
    if (FAILED(IDirect3DDevice8_CreateCubeTexture(g_dev, 8, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t))) return NULL;
    for (f = 0; f < 6; f++) {
        D3DLOCKED_RECT lr;
        if (FAILED(IDirect3DCubeTexture8_LockRect(t, (D3DCUBEMAP_FACES)f, 0, &lr, NULL, 0))) {
            IDirect3DCubeTexture8_Release(t);
            return NULL;
        }
        for (y = 0; y < 8; y++)
            for (x = 0; x < 8; x++) ((DWORD *)((BYTE *)lr.pBits + y * lr.Pitch))[x] = grad_col(f, x, y);
        IDirect3DCubeTexture8_UnlockRect(t, (D3DCUBEMAP_FACES)f, 0);
    }
    return t;
}

/* stage 0 samples t LINEAR, one level, addressing a on U, V and W */
static void edge_stage(IDirect3DBaseTexture8 *t, DWORD a)
{
    IDirect3DDevice8_SetTexture(g_dev, 0, t);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSU, a);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSV, a);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSW, a);
}

static void scene_cube_edges(void)
{
    float tc[4][12], e = 0.5f / CE_N;   /* a quarter pixel of [-1, 1] over CE_N pixels */
    int i, j, k, x, y;
    g_eps = make_ps(ps_tex_mov, "ps_1_1 tex t0, mov r0, t0 (cube face edges)");
    want_fill(0x00202020);
    for (i = 0; i < 2; i++)
        for (j = 0; j < 2; j++)
            for (y = ce_y[j]; y < ce_y[j] + CE_N; y++)
                for (x = ce_x[i]; x < ce_x[i] + CE_N; x++) anyok[y][x] = 1;
    if (!g_eps || !g_ecube || !g_egrad) {
        drop_ps(g_eps);
        return;
    }
    IDirect3DDevice8_SetPixelShader(g_dev, g_eps);
    for (k = 0; k < 4; k++) {           /* +X: s = (1 - u) / 2 across, t = (1 - v) / 2 down */
        tc[k][0] = 1.0f;
        tc[k][1] = (k & 2 ? 1.0f : -1.0f) + e;
        tc[k][2] = (k & 1 ? 1.0f : -1.0f) + e;
    }
    for (i = 0; i < 2; i++) {
        edge_stage((IDirect3DBaseTexture8 *)g_ecube, i ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP);
        ps_quad((float)ce_x[i], (float)ce_y[0], (float)(ce_x[i] + CE_N), (float)(ce_y[0] + CE_N), 0xFFFFFFFF, 3, tc,
                FVF_T3);
    }
    tc_2d(tc, 0, e / 2, e / 2, 1.0f + e / 2, 1.0f + e / 2);
    for (i = 0; i < 2; i++) {
        edge_stage((IDirect3DBaseTexture8 *)g_egrad, i ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP);
        ps_quad((float)ce_x[i], (float)ce_y[1], (float)(ce_x[i] + CE_N), (float)(ce_y[1] + CE_N), 0xFFFFFFFF, 2, tc,
                FVF_T2);
    }
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MINFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSW, D3DTADDRESS_WRAP);
    ps_done(g_eps);
}

static DWORD rt_at(const D3DLOCKED_RECT *lr, int x, int y)
{
    const BYTE *p = (const BYTE *)lr->pBits + y * lr->Pitch + x * (g_bpp / 8);
    return widen(g_bpp == 16 ? *(const WORD *)p : *(const DWORD *)p);
}

/* the WRAP quad of row j against the CLAMP quad beside it: the largest
 * channel difference, where (target coordinates of the WRAP pixel), both
 * colours */
static int edge_worst(const D3DLOCKED_RECT *lr, int j, int *wx, int *wy, DWORD *wc, DWORD *cc)
{
    int x, y, worst = -1;
    for (y = ce_y[j]; y < ce_y[j] + CE_N; y++)
        for (x = 0; x < CE_N; x++) {
            DWORD a = rt_at(lr, ce_x[0] + x, y), b = rt_at(lr, ce_x[1] + x, y);
            int d = chan_diff(a, b);
            if (d > worst) { worst = d; *wx = ce_x[0] + x; *wy = y; *wc = a; *cc = b; }
        }
    return worst;
}

static void cube_edges_report(void)
{
    D3DLOCKED_RECT lr;
    int x, y, worst, wx = 0, wy = 0, w2, x2 = 0, y2 = 0, rlo = 255, rhi = 0, glo = 255, ghi = 0, bhi = 0;
    DWORD wc = 0, cc = 0, wc2 = 0, cc2 = 0;
    BOOL grad;
    if (!g_eps || !g_ecube || !g_egrad) {
        check(FALSE, "%s: no shader or no textures", CE_NAME);
        return;
    }
    if (FAILED(IDirect3DSurface8_LockRect(g_rt, &lr, NULL, D3DLOCK_READONLY))) {
        check(FALSE, "%s: LockRect of the target failed", CE_NAME);
        return;
    }
    worst = edge_worst(&lr, 0, &wx, &wy, &wc, &cc);
    w2 = edge_worst(&lr, 1, &x2, &y2, &wc2, &cc2);
    for (y = ce_y[0]; y < ce_y[0] + CE_N; y++)
        for (x = ce_x[1]; x < ce_x[1] + CE_N; x++) {
            DWORD c = rt_at(&lr, x, y);
            int r = (int)((c >> 16) & 0xFF), g = (int)((c >> 8) & 0xFF), b = (int)(c & 0xFF);
            if (r < rlo) rlo = r;
            if (r > rhi) rhi = r;
            if (g < glo) glo = g;
            if (g > ghi) ghi = g;
            if (b > bhi) bhi = b;
        }
    IDirect3DSurface8_UnlockRect(g_rt);
    grad = rlo <= 0x10 && rhi >= 0xD0 && glo <= 0x10 && ghi >= 0xD0 && bhi <= 8;
    check(worst <= 2 && grad, "%s: the WRAP and CLAMP halves within 2: worst %d at %d,%d (WRAP %06lx, CLAMP %06lx); "
          "CLAMP red %02x-%02x, green %02x-%02x, blue <= %02x (the +X face: 00-e0, 00-e0, 00)%s", CE_NAME, worst, wx,
          wy, wc, cc, rlo, rhi, glo, ghi, bhi, grad ? "" : ", NOT the face's gradient");
    say("info: %s: the 2D control (the same gradient, not a cube): WRAP differs from CLAMP by up to %d at %d,%d "
        "(%06lx, CLAMP %06lx)%s", CE_NAME, w2, x2, y2, wc2, cc2,
        w2 > 32 ? ": WRAP bleeds there, the comparison sees a bleed" : ": no bleed seen");
}

static void run(void (*s)(void), const char *name, int tol);
static void shader_tests(void)
{
    g_stex = make_tex(4, 4, 1, tx_checker);
    g_map = make_tex(4, 4, 1, tx_map);
    g_ar = make_tex(4, 4, 1, tx_ar);
    g_rg = make_tex(4, 4, 1, tx_rg);
    g_solid = make_tex(4, 4, 1, tx_solid);
    g_dirs = make_tex(4, 4, 1, tx_dirs);
    g_pcube = make_cube(D3DFMT_A8R8G8B8, 16);
    g_ecube = make_grad_cube();
    g_egrad = make_tex(8, 8, 1, tx_grad);
    check(g_stex && g_map && g_ar && g_rg && g_solid && g_dirs && g_pcube && g_ecube && g_egrad,
          "textures for the shader scenes");

    run(scene_vs_const, "vs_1_1: m4x4 oPos, v0, c0-c3; oD0 from c4 set between draws", 1);
    run(scene_vs_a0, "vs_1_1: mov a0.x, v1.x; oD0 from c[a0.x + 8]", 1);
    run(scene_vs_types, "vs_1_1: declaration with SKIP, UBYTE4 index, SHORT2 offset, D3DCOLOR", 1);
    run(scene_vs_declconst, "vs_1_1: D3DVSD_CONST c4 in the declaration, loaded at SetVertexShader", 1);
    run(scene_vs_sat, "vs_1_1: oD0 saturated, modulated by TFACTOR 0x808080", 1);
    run(scene_vs_tex, "vs_1_1: oT0 from v1, fixed-function stage 0 samples the checker", 0);
    run(scene_vs_reuse, "vs_1_1: DeleteVertexShader, then a new shader (handle reuse)", 1);
    run(scene_vs_then_decl, "vs_1_1 then a declaration without code", 1);
    run(scene_vs_fog, "vs_1_1: oFog from c5.x, vertex fog, colour green", 1);
    g_arg = 0;
    run(scene_vs_clip, "vs_1_1: user clip planes 0 and 3 in clip space (x >= 0, x + y <= 0.5 w; oPos.w 2), "
        "WORLD and VIEW not identity", 1);
    g_arg = 1;
    run(scene_vs_clip, "vs_1_1: the same clip planes set, CLIPPLANEENABLE 0: the whole quad", 1);
    g_arg = 2;
    run(scene_vs_clip, "vs_1_1: clip planes 0 and 3 that cut nothing in clip space (x >= -0.8 w, y <= 0.8 w)", 1);
    g_arg = 3;
    run(scene_vs_clip, "vs_1_1: clip planes changed and narrowed between draws, then off (ClipMirror-like)", 1);

    run(scene_ps_mod, "ps_1_1: tex t0; mul r0, t0, c0 = (1, 0.6, 0.2)", 1);
    run(scene_ps_clamp, "ps_1_1 / ps_1_4: constants clamped to [-1, 1] (Wine constant_clamp_ps_test)", 1);
    run(scene_ps_null, "ps_1_1: a stage without a texture samples opaque black, not the draw before", 1);
    run(scene_ps_mods, "ps_1_1: v0_bx2, v0_bias, mov_x2, mov_d2 on (204, 153, 102)", 1);
    run(scene_ps_coissue, "ps_1_1: co-issued mul.rgb + mov.a, alpha test GREATEREQUAL 0xC0", 1);
    run(scene_ps_cnd, "ps_1_1 / ps_1_4: cnd (Wine cnd_test)", 1);
    run(scene_ps_lrp, "ps_1_1: lrp r0, c0 = 0.6, red, blue", 1);
    run(scene_ps_texbem, "ps_1_1: texbem, V8U8 (1, -1), BUMPENVMAT (0.25, 0.5, 0, 0) on stage 1", 1);
    /* L6V5U5 (converted to X8L8V8U8 by the HAL) once the format list offers it */
    if (SUCCEEDED(IDirect3D8_CheckDeviceFormat(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, g_adapter_fmt, 0,
                                               D3DRTYPE_TEXTURE, D3DFMT_L6V5U5))) {
        g_bump2_fmt = D3DFMT_L6V5U5;
        run(scene_ps_texbem, "ps_1_1: texbem, L6V5U5 (15, -16) = (1, -1), BUMPENVMAT (0.25, 0.5, 0, 0) on stage 1", 1);
        g_bump2_fmt = D3DFMT_V8U8;
    } else {
        say("SKIP ps_1_1: texbem with L6V5U5: not in the format list");
    }
    run(scene_rel_new, "two new textures released right after a slow draw with both", 1);
    run(scene_rel_known, "16 textures released right after slow draws that go round the vertex ring", 1);
    run(scene_ps_texreg2ar, "ps_1_1: texreg2ar", 1);
    run(scene_ps_texm3x2, "ps_1_1: texm3x2pad + texm3x2tex (transposed map)", 1);
    run(scene_ps_texkill, "ps_1_1: texkill t0 (x, y cross 0 at 32; z < 0 kills all; w ignored)", 1);
    run(scene_ps_phase, "ps_1_4: texcrd, texld, mul_x8, phase, texld r1, r0", 1);
    run(scene_ps_race, "ps_1_4: 128 draws, c0 set before each; five texld, c0 read last (constant upload vs the draw before)", 1);
    run(scene_ps_texdepth, "ps_1_4: texdepth r5 against a depth gradient, ZFUNC GREATER", 1);
    run(scene_ps_proj, "ps_1_1: tex t0 with D3DTTFF_COUNT3 | PROJECTED", 1);
    run(scene_ps_texm3x3, "ps_1_1: texm3x3pad, texm3x3pad, texm3x3tex into a cube texture", 1);
    g_after = cube_edges_report;
    run(scene_cube_edges, "cube map and 2D quads, LINEAR, WRAP and CLAMP: nothing drawn outside them", 0);
    run(scene_ps_q8w8v8u8, "ps_1_1: Q8W8V8U8 texture sampled signed, (t + 1) / 2", 1);
    g_known = "fog after a pixel shader is not in the HAL yet (phase6-plan P0b/P4)";
    g_arg = 0;
    run(scene_ps_fog, "ps_1_1 then table fog LINEAR from the depth (Wine fog_with_shader_test)", 1);
    g_arg = 1;
    run(scene_ps_fog, "ps_1_1 then vertex fog LINEAR (Wine fog_with_shader_test)", 1);
    g_known = NULL;

    run(scene_sb_all, "state block D3DSBT_ALL: vertex shader constants, pixel shader, its constants", 1);
    run(scene_sb_record, "state block recorded: SetPixelShader, SetPixelShaderConstant, SetVertexShaderConstant", 1);

    if (g_stex) IDirect3DTexture8_Release(g_stex);
    if (g_map) IDirect3DTexture8_Release(g_map);
    if (g_ar) IDirect3DTexture8_Release(g_ar);
    if (g_rg) IDirect3DTexture8_Release(g_rg);
    if (g_solid) IDirect3DTexture8_Release(g_solid);
    if (g_dirs) IDirect3DTexture8_Release(g_dirs);
    if (g_pcube) IDirect3DCubeTexture8_Release(g_pcube);
    if (g_ecube) IDirect3DCubeTexture8_Release(g_ecube);
    if (g_egrad) IDirect3DTexture8_Release(g_egrad);
}

/* ------------------------------------------------- the dither of a blend
 * SRCALPHA, INVSRCALPHA with DITHERENABLE into an R5G6B5 target: the pixel
 * program multiplies by the alpha and carries the dither (hal32/design.md
 * section 24), here behind a ps 1.1 shader. d3dtest dither has the same
 * layers through the fixed function and the limits' reasons. Dark layers
 * over dark, 64 bands of alpha 0 to 0.3, 4 x 4 pixels each: the mean of a
 * block within 0.4 + 0.9 d of the exact blend, neighbours no more than 0.5
 * beyond it. The fixed function draws the same picture. Then shader draws
 * between fixed-function ones, blended and not, every kind after every
 * other: each as in a picture of its kind alone. BlendDither 4 in the
 * registry (the old way): the layers are only printed. */
#define DT_W 256
#define DT_H 64
#define DT_KINDS 5
static IDirect3DSurface8 *dt_rt;
static WORD dt_img[DT_KINDS + 1][DT_W * DT_H];

static void dt_quad(int x, int y, int w, int h, DWORD c)
{
    TLV v[4];
    rect_strip(v, x, y, x + w, y + h, c);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(TLV));
}

static DWORD dt_grey(DWORD c, DWORD a) { return a << 24 | c << 16 | c << 8 | c; }
static DWORD dt_alpha(DWORD band) { return (77 * band + 31) / 63; }
static DWORD dt_color(DWORD k) { return 20 + 40 * k; }

static void dt_state(BOOL blend, DWORD src, DWORD dst, DWORD ps)
{
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHABLENDENABLE, blend);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_SRCBLEND, src);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_DESTBLEND, dst);
    IDirect3DDevice8_SetPixelShader(g_dev, ps);
}

/* row r of 16: colour r / 4 over background r % 4 */
static void dt_layers(DWORD ps)
{
    int r, x;
    dt_state(FALSE, D3DBLEND_ONE, D3DBLEND_ZERO, 0);
    for (r = 0; r < 16; r++) dt_quad(0, 4 * r, DT_W, 4, dt_grey(dt_color((DWORD)r % 4), 255));
    dt_state(TRUE, D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, ps);
    for (r = 0; r < 16; r++)
        for (x = 0; x < 64; x++) dt_quad(4 * x, 4 * r, 4, 4, dt_grey(dt_color((DWORD)r / 4), dt_alpha((DWORD)x)));
}

static int dt_kind(int k) { return (k & 1) ? k / 2 % DT_KINDS : k / 2 / DT_KINDS; }

/* draws of one kind, or all (DT_KINDS): 50, in cells of 8 x 8 */
static void dt_mixed(int only, DWORD ps)
{
    static const struct { BYTE blend, src, dst, ps; } st[DT_KINDS] = {
        { TRUE, D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, FALSE }, { TRUE, D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, TRUE },
        { FALSE, D3DBLEND_ONE, D3DBLEND_ZERO, FALSE }, { FALSE, D3DBLEND_ONE, D3DBLEND_ZERO, TRUE },
        { TRUE, D3DBLEND_ONE, D3DBLEND_ONE, TRUE } };
    int k, j;
    dt_state(FALSE, D3DBLEND_ONE, D3DBLEND_ZERO, 0);
    for (k = 0; k < 64; k++) dt_quad(4 * k, 0, 4, DT_H, dt_grey((DWORD)(4 * k + 2), 255));
    for (k = 0; k < 2 * DT_KINDS * DT_KINDS; k++) {
        j = dt_kind(k);
        if (only != DT_KINDS && only != j) continue;
        dt_state(st[j].blend, st[j].src, st[j].dst, st[j].ps ? ps : 0);
        dt_quad(k % 10 * 8, k / 10 * 8, 8, 8, (DWORD)(64 + 3 * k) << 24 | (DWORD)(30 + 4 * k) << 16 | (DWORD)(200 - 3 * k) << 8 |
                (DWORD)(90 + k));
    }
}

/* one picture: the layers with ps, or dt_mixed(only) */
static BOOL dt_draw(BOOL layers, int only, DWORD ps, WORD *img)
{
    D3DLOCKED_RECT lr;
    int x, y;
    IDirect3DDevice8_Clear(g_dev, 0, NULL, D3DCLEAR_TARGET, 0, 1.0f, 0);
    if (!begin()) return FALSE;
    base_state();
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_DITHERENABLE, TRUE);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    if (layers) dt_layers(ps);
    else dt_mixed(only, ps);
    dt_state(FALSE, D3DBLEND_ONE, D3DBLEND_ZERO, 0);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_DITHERENABLE, FALSE);
    end();
    if (FAILED(IDirect3DSurface8_LockRect(dt_rt, &lr, NULL, D3DLOCK_READONLY))) return FALSE;
    for (y = 0; y < DT_H; y++)
        for (x = 0; x < DT_W; x++) img[y * DT_W + x] = ((const WORD *)((const BYTE *)lr.pBits + y * lr.Pitch))[x];
    IDirect3DSurface8_UnlockRect(dt_rt);
    return TRUE;
}

static BOOL dt_old_way(void)
{
    HKEY k;
    DWORD v = 0, type = 0, n = sizeof v;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\W98NV50\\nv50", 0, KEY_READ, &k) != ERROR_SUCCESS) return FALSE;
    if (RegQueryValueExA(k, "BlendDither", NULL, &type, (BYTE *)&v, &n) != ERROR_SUCCESS || type != REG_DWORD) v = 0;
    RegCloseKey(k);
    return v == 4;
}

static void dt_judge(const WORD *img)
{
    float over = 0.0f, jump = 0.0f;
    int r, x, i, ch;
    DWORD o, j;
    for (r = 0; r < 16; r++)
        for (ch = 0; ch < 2; ch++) {    /* red, 5 bits, and green, 6 */
            float last = 0.0f, lastv = 0.0f, top = ch ? 63.0f : 31.0f;
            for (x = 0; x < 64; x++) {
                float al = (float)dt_alpha((DWORD)x) / 255.0f, c = (float)dt_color((DWORD)r / 4), d, m, v, e;
                DWORD t = 0;
                v = (float)dt_color((DWORD)r % 4) * (1.0f - al) + c * al;
                d = (c > v ? c - v : v - c) / 255.0f;
                v = v * top / 255.0f;
                for (i = 0; i < 16; i++) {
                    DWORD p = img[(4 * r + i / 4) * DT_W + 4 * x + (i & 3)];
                    t += ch ? p >> 5 & 63 : p >> 11;
                }
                m = (float)t / 16.0f;
                e = (m > v ? m - v : v - m) - 0.9f * d;
                if (e > over) over = e;
                e = (m > last ? m - last : last - m) - (v > lastv ? v - lastv : lastv - v);
                if (x && e > jump) jump = e;
                last = m;
                lastv = v;
            }
        }
    o = (DWORD)(over * 1000.0f + 0.5f);
    j = (DWORD)(jump * 1000.0f + 0.5f);
    if (dt_old_way()) say("info: blend dither: ps_1_1, BlendDither 4 (not judged): largest jump %lu/1000 of a level", j);
    else check(over <= 0.4f && jump <= 0.5f, "blend dither: ps_1_1 layers into R5G6B5: largest jump %lu/1000 of a level, %lu/1000 "
               "beyond 0.9 d from the exact blend", j, o);
}

static void blend_dither_tests(void)
{
    DWORD ps;
    HRESULT hr;
    int k, x, y, bad = 0, first = 0;
    hr = IDirect3DDevice8_CreateRenderTarget(g_dev, DT_W, DT_H, D3DFMT_R5G6B5, D3DMULTISAMPLE_NONE, TRUE, &dt_rt);
    if (FAILED(hr)) {
        say("SKIP blend dither: the runtime gives no R5G6B5 render target on this desktop (%08lx)", hr);
        return;
    }
    ps = make_ps(ps_diffuse, "ps_1_1 mov r0, v0");
    hr = IDirect3DDevice8_SetRenderTarget(g_dev, dt_rt, NULL);
    check(SUCCEEDED(hr), "blend dither: SetRenderTarget R5G6B5 (%08lx)", hr);
    if (ps && SUCCEEDED(hr)) {
        if (dt_draw(TRUE, 0, ps, dt_img[0]) && dt_draw(TRUE, 0, 0, dt_img[1])) {
            dt_judge(dt_img[0]);
            for (k = 0; k < DT_W * DT_H; k++) bad += dt_img[0][k] != dt_img[1][k];
            check(!bad, "blend dither: the fixed function draws the shader's picture (%d pixels differ)", bad);
        } else {
            check(FALSE, "blend dither: the layers drawn and read back");
        }
        for (k = 0; k <= DT_KINDS && dt_draw(FALSE, k, ps, dt_img[k]); k++) ;
        check(k > DT_KINDS, "blend dither: the mixed draws drawn and read back");
        if (k > DT_KINDS) {
            for (bad = 0, k = 0; k < 2 * DT_KINDS * DT_KINDS; k++)
                for (y = k / 10 * 8; y < k / 10 * 8 + 8; y++)
                    for (x = k % 10 * 8; x < k % 10 * 8 + 8; x++)
                        if (dt_img[DT_KINDS][y * DT_W + x] != dt_img[dt_kind(k)][y * DT_W + x] && !bad++) first = k;
            check(!bad, "blend dither: 50 draws, a shader's and the fixed function's, blended and not, in turn: each as with its "
                  "kind alone (%d of 3200 pixels not, the first in draw %d of kind %d)", bad, first, dt_kind(first));
        }
    }
    IDirect3DDevice8_SetRenderTarget(g_dev, g_rt, g_z);
    drop_ps(ps);
    IDirect3DSurface8_Release(dt_rt);
    dt_rt = NULL;
}

/* ------------------------------------------------------------ points
 * Point size and point sprites (phase 6; CLAUDE.md rule 1: these scenes
 * back MaxPointSize and D3DFVFCAPS_PSIZE). D3D draws a point of size s at
 * (x, y) as the screen-aligned square [x - s/2, x + s/2) x [y - s/2, y +
 * s/2) under the fill rule: pixel p (centre at the integer p) is covered
 * when x - s/2 <= p < x + s/2. The size is D3DRS_POINTSIZE, or the
 * vertex's PSIZE, or a vertex shader's oPts; with POINTSCALEENABLE (fixed
 * function, untransformed vertices) it is Vh * size * sqrt(1 / (A + B De
 * + C De^2)), De the distance from the eye; then clamped to
 * [POINTSIZE_MIN, POINTSIZE_MAX] and MaxPointSize (D3D8 SDK "Point
 * Sprites"). With POINTSPRITEENABLE every texture coordinate is the
 * sprite coordinate, (0, 0) at the top-left corner to (1, 1) at the
 * bottom-right; without it the point takes the vertex's coordinates.
 * Each scene also prints the square every colour covers ("info: points:
 * ..."): the size as measured. */

typedef struct { float x, y, z, rhw, size; DWORD c; } PTLV;
#define PTLV_FVF (D3DFVF_XYZRHW | D3DFVF_PSIZE | D3DFVF_DIFFUSE)

static struct { DWORD c; int x0, y0, x1, y1; } g_box[8];
static int g_nbox;

static void rsf(DWORD rs, float f)
{
    FW w;
    w.f = f;
    IDirect3DDevice8_SetRenderState(g_dev, rs, w.d);
}

/* the first integer at or above v (v >= 0) */
static int ceil_pos(float v)
{
    int i = (int)v;
    return (float)i < v ? i + 1 : i;
}

/* the square of a point of size s at (x, y) in want[], and in the box list */
static void want_pt(float x, float y, float s, DWORD c)
{
    int x0 = ceil_pos(x - s / 2), x1 = ceil_pos(x + s / 2), y0 = ceil_pos(y - s / 2), y1 = ceil_pos(y + s / 2);
    want_rect(x0, y0, x1, y1, c);
    if (g_nbox < 8) {
        g_box[g_nbox].c = c;
        g_box[g_nbox].x0 = x0; g_box[g_nbox].y0 = y0; g_box[g_nbox].x1 = x1; g_box[g_nbox].y1 = y1;
        g_nbox++;
    }
}

/* what each colour of the box list covers on the target */
static void box_report(const char *what)
{
    D3DLOCKED_RECT lr;
    int i, x, y;
    if (FAILED(IDirect3DSurface8_LockRect(g_rt, &lr, NULL, D3DLOCK_READONLY))) return;
    for (i = 0; i < g_nbox; i++) {
        int bx0 = W, by0 = H, bx1 = -1, by1 = -1;
        DWORD w = narrow(g_box[i].c);
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++) {
                const BYTE *p = (const BYTE *)lr.pBits + y * lr.Pitch + x * (g_bpp / 8);
                if (chan_diff(widen(g_bpp == 16 ? *(const WORD *)p : *(const DWORD *)p), w) > 1) continue;
                if (x < bx0) bx0 = x;
                if (x > bx1) bx1 = x;
                if (y < by0) by0 = y;
                if (y > by1) by1 = y;
            }
        if (bx1 < 0)
            say("info: points: %s: %06lx nowhere, want x %d-%d, y %d-%d (%dx%d)", what, g_box[i].c & 0xFFFFFF,
                g_box[i].x0, g_box[i].x1 - 1, g_box[i].y0, g_box[i].y1 - 1, g_box[i].x1 - g_box[i].x0,
                g_box[i].y1 - g_box[i].y0);
        else
            say("info: points: %s: %06lx covers x %d-%d, y %d-%d (%dx%d), want x %d-%d, y %d-%d (%dx%d)", what,
                g_box[i].c & 0xFFFFFF, bx0, bx1, by0, by1, bx1 - bx0 + 1, by1 - by0 + 1, g_box[i].x0, g_box[i].x1 - 1,
                g_box[i].y0, g_box[i].y1 - 1, g_box[i].x1 - g_box[i].x0, g_box[i].y1 - g_box[i].y0);
    }
    IDirect3DSurface8_UnlockRect(g_rt);
}

/* the point render states at D3D's defaults (D3D8 SDK D3DRENDERSTATETYPE) */
static void pt_defaults(void)
{
    rsf(D3DRS_POINTSIZE, 1.0f);
    rsf(D3DRS_POINTSIZE_MIN, 1.0f);
    rsf(D3DRS_POINTSIZE_MAX, 64.0f);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_POINTSPRITEENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_POINTSCALEENABLE, FALSE);
    rsf(D3DRS_POINTSCALE_A, 1.0f);
    rsf(D3DRS_POINTSCALE_B, 0.0f);
    rsf(D3DRS_POINTSCALE_C, 0.0f);
}

static void pt1(float x, float y, DWORD c)
{
    TLV v = tv(x, y, c);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 1, &v, sizeof(TLV));
}

static PTLV ptv(float x, float y, float s, DWORD c)
{
    PTLV v;
    v.x = x; v.y = y; v.z = 0.5f; v.rhw = 1.0f; v.size = s; v.c = c;
    return v;
}

/* D3DRS_POINTSIZE on pre-transformed vertices: 8 and 5 on pixel centres
 * (8: every edge on one), 6 off the grid, 1, and 64 (MaxPointSize) */
static void scene_pt_size(void)
{
    pt_defaults();
    rsf(D3DRS_POINTSIZE, 8.0f);
    pt1(20.0f, 20.0f, 0x00FF0000);
    rsf(D3DRS_POINTSIZE, 5.0f);
    pt1(60.0f, 20.0f, 0x0000FF00);
    rsf(D3DRS_POINTSIZE, 6.0f);
    pt1(90.3f, 20.7f, 0x000000FF);
    rsf(D3DRS_POINTSIZE, 1.0f);
    pt1(110.1f, 10.17f, 0x00FFFFFF);
    rsf(D3DRS_POINTSIZE, 64.0f);
    pt1(64.25f, 90.25f, 0x00FFFF00);
    pt_defaults();
    want_pt(20.0f, 20.0f, 8.0f, 0x00FF0000);
    want_pt(60.0f, 20.0f, 5.0f, 0x0000FF00);
    want_pt(90.3f, 20.7f, 6.0f, 0x000000FF);
    want_pt(110.1f, 10.17f, 1.0f, 0x00FFFFFF);
    want_pt(64.25f, 90.25f, 64.0f, 0x00FFFF00);
}

/* PSIZE per vertex (D3DFVF_PSIZE): 3, 7, 12, 2.5 in one draw;
 * D3DRS_POINTSIZE 20 is not used */
static void scene_pt_psize(void)
{
    PTLV v[4];
    pt_defaults();
    rsf(D3DRS_POINTSIZE, 20.0f);
    v[0] = ptv(15.0f, 15.0f, 3.0f, 0x00FF0000);
    v[1] = ptv(40.0f, 15.0f, 7.0f, 0x0000FF00);
    v[2] = ptv(80.25f, 20.25f, 12.0f, 0x000000FF);
    v[3] = ptv(20.0f, 60.0f, 2.5f, 0x00FFFFFF);
    IDirect3DDevice8_SetVertexShader(g_dev, PTLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 4, v, sizeof(PTLV));
    pt_defaults();
    want_pt(15.0f, 15.0f, 3.0f, 0x00FF0000);
    want_pt(40.0f, 15.0f, 7.0f, 0x0000FF00);
    want_pt(80.25f, 20.25f, 12.0f, 0x000000FF);
    want_pt(20.0f, 60.0f, 2.5f, 0x00FFFFFF);
}

/* POINTSIZE_MIN and _MAX on the render state's size and the vertex's */
static void scene_pt_clamp(void)
{
    PTLV v[2];
    pt_defaults();
    rsf(D3DRS_POINTSIZE_MIN, 6.0f);
    rsf(D3DRS_POINTSIZE, 2.0f);
    pt1(20.0f, 20.0f, 0x00FF0000);                  /* 2 -> 6 */
    rsf(D3DRS_POINTSIZE_MIN, 1.0f);
    rsf(D3DRS_POINTSIZE_MAX, 10.0f);
    rsf(D3DRS_POINTSIZE, 40.0f);
    pt1(60.0f, 60.0f, 0x0000FF00);                  /* 40 -> 10 */
    rsf(D3DRS_POINTSIZE_MIN, 6.0f);
    v[0] = ptv(100.5f, 100.5f, 30.0f, 0x000000FF);  /* 30 -> 10 */
    v[1] = ptv(20.25f, 100.25f, 1.0f, 0x00FFFFFF);  /* 1 -> 6 */
    IDirect3DDevice8_SetVertexShader(g_dev, PTLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 2, v, sizeof(PTLV));
    pt_defaults();
    want_pt(20.0f, 20.0f, 6.0f, 0x00FF0000);
    want_pt(60.0f, 60.0f, 10.0f, 0x0000FF00);
    want_pt(100.5f, 100.5f, 10.0f, 0x000000FF);
    want_pt(20.25f, 100.25f, 6.0f, 0x00FFFFFF);
}

/* a 4x4 texture in quadrants: top-left red, top-right green, bottom-left
 * blue, bottom-right yellow */
static const DWORD quad_col[4] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00 };
static DWORD tx_quadrants(UINT l, UINT x, UINT y) { (void)l; return quad_col[(x >= 2) + 2 * (y >= 2)]; }
static IDirect3DTexture8 *g_qtex;

/* a sprite of size 16 at (n + 0.25, m + 0.25) covers n - 7 .. n + 8; the
 * coordinate at pixel p is (p - n + 7.75) / 16, never on a texel edge:
 * the top-left quadrant is n - 7 .. n, the bottom-right n + 1 .. n + 8 */
static void want_sprite(float x, float y)
{
    int n = (int)x, m = (int)y;
    want_rect(n - 7, m - 7, n + 1, m + 1, quad_col[0]);
    want_rect(n + 1, m - 7, n + 9, m + 1, quad_col[1]);
    want_rect(n - 7, m + 1, n + 1, m + 9, quad_col[2]);
    want_rect(n + 1, m + 1, n + 9, m + 9, quad_col[3]);
}

/* POINTSPRITEENABLE: a sprite without texture coordinates in its vertex,
 * one whose vertex has (0.9, 0.1) (replaced: the four quadrants again),
 * and with sprites off a point that takes its vertex's (0.9, 0.9): all
 * yellow. The texture point sampled, clamped. */
static void scene_pt_sprite(void)
{
    TTLV t;
    pt_defaults();
    tex_stage(g_qtex, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE);
    rsf(D3DRS_POINTSIZE, 16.0f);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_POINTSPRITEENABLE, TRUE);
    pt1(32.25f, 32.25f, 0x00FFFFFF);
    t = ttv(96.25f, 32.25f, 0.9f, 0.1f);
    IDirect3DDevice8_SetVertexShader(g_dev, TTLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 1, &t, sizeof(TTLV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_POINTSPRITEENABLE, FALSE);
    t = ttv(64.25f, 96.25f, 0.9f, 0.9f);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 1, &t, sizeof(TTLV));
    pt_defaults();
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
    want_sprite(32.25f, 32.25f);
    want_sprite(96.25f, 32.25f);
    want_rect(57, 89, 73, 105, quad_col[3]);
}

/* the first sprite's orientation, read inside each quadrant */
static void sprite_report(void)
{
    static const char *qn[4] = { "top-left", "top-right", "bottom-left", "bottom-right" };
    D3DLOCKED_RECT lr;
    int q;
    if (FAILED(IDirect3DSurface8_LockRect(g_rt, &lr, NULL, D3DLOCK_READONLY))) return;
    for (q = 0; q < 4; q++) {
        int x = (q & 1) ? 36 : 28, y = (q & 2) ? 36 : 28;
        const BYTE *p = (const BYTE *)lr.pBits + y * lr.Pitch + x * (g_bpp / 8);
        DWORD got = widen(g_bpp == 16 ? *(const WORD *)p : *(const DWORD *)p);
        say("info: points: sprite quadrant %s at %d,%d is %06lx, the texture's %06lx", qn[q], x, y, got,
            quad_col[q] & 0xFFFFFF);
    }
    IDirect3DSurface8_UnlockRect(g_rt);
}

/* square root by Newton's method (no C runtime), v > 0 */
static float sqrt_n(float v)
{
    float r = v > 1.0f ? v : 1.0f;
    int i;
    for (i = 0; i < 40; i++) r = 0.5f * (r + v / r);
    return r;
}

/* the view-space vertex at screen (sx, sy) and distance de from the eye,
 * under scene_pt_scale's projection (x, y in [-1, 1] over the target, z / 10) */
static LV lv_at(float sx, float sy, float de, DWORD c)
{
    LV v;
    v.x = (sx - 64.0f) / 64.0f;
    v.y = (64.0f - sy) / 64.0f;
    v.z = sqrt_n(de * de - v.x * v.x - v.y * v.y);
    v.c = c;
    return v;
}

/* POINTSCALEENABLE, untransformed vertices, POINTSIZE 0.25, viewport
 * height 128: A 0, B 0, C 1 at distances 2 and 4 give 128 * 0.25 / De =
 * 16 and 8; A 1, B 2, C 1 at distance 3 gives 32 / sqrt(16) = 8 */
static void scene_pt_scale(void)
{
    D3DMATRIX i, p;
    LV v;
    ident(&i);
    ident(&p);
    p._33 = 0.1f;
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &i);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_VIEW, &i);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_PROJECTION, &p);
    pt_defaults();
    rsf(D3DRS_POINTSIZE, 0.25f);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_POINTSCALEENABLE, TRUE);
    rsf(D3DRS_POINTSCALE_A, 0.0f);
    rsf(D3DRS_POINTSCALE_B, 0.0f);
    rsf(D3DRS_POINTSCALE_C, 1.0f);
    IDirect3DDevice8_SetVertexShader(g_dev, LV_FVF);
    v = lv_at(32.25f, 32.25f, 2.0f, 0x00FF0000);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 1, &v, sizeof(LV));
    v = lv_at(96.25f, 32.25f, 4.0f, 0x0000FF00);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 1, &v, sizeof(LV));
    rsf(D3DRS_POINTSCALE_A, 1.0f);
    rsf(D3DRS_POINTSCALE_B, 2.0f);
    v = lv_at(32.25f, 96.25f, 3.0f, 0x000000FF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 1, &v, sizeof(LV));
    pt_defaults();
    want_pt(32.25f, 32.25f, 16.0f, 0x00FF0000);
    want_pt(96.25f, 32.25f, 8.0f, 0x0000FF00);
    want_pt(32.25f, 96.25f, 8.0f, 0x000000FF);
}

/* vs 1.1: oPts from the vertex (6, and 20 against POINTSIZE_MAX 12); a
 * shader without oPts takes D3DRS_POINTSIZE (5). POINTSCALEENABLE (with
 * A 100) does not apply to a vertex shader's points. */
typedef struct { float x, y, z, size; } P3S;
static void scene_pt_vs(void)
{
    static const DWORD decl[] = { D3DVSD_STREAM(0), D3DVSD_REG(0, D3DVSDT_FLOAT3), D3DVSD_REG(1, D3DVSDT_FLOAT1),
                                  D3DVSD_END() };
    DWORD h = make_vs(decl, vs_psize, "m4x4 oPos, oPts from v1.x"), h2;
    P3S v[2];
    P3 q;
    want_pt(20.0f, 20.0f, 6.0f, 0x00FF0000);
    want_pt(60.25f, 20.25f, 12.0f, 0x0000FF00);
    want_pt(20.0f, 60.0f, 5.0f, 0x000000FF);
    if (!h) return;
    pt_defaults();
    vs_consts();
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_POINTSCALEENABLE, TRUE);
    rsf(D3DRS_POINTSCALE_A, 100.0f);
    rsf(D3DRS_POINTSIZE_MAX, 12.0f);
    rsf(D3DRS_POINTSIZE, 5.0f);
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    VSC(4, 1, 0, 0, 1);
    v[0].x = 20.0f; v[0].y = 20.0f; v[0].z = 0.5f; v[0].size = 6.0f;
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 1, &v[0], sizeof(P3S));
    VSC(4, 0, 1, 0, 1);
    v[1].x = 60.25f; v[1].y = 20.25f; v[1].z = 0.5f; v[1].size = 20.0f;
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 1, &v[1], sizeof(P3S));
    drop_vs(h);
    h2 = make_vs(decl_v0, vs_m4x4_const, "m4x4 oPos, no oPts");
    if (h2) {
        IDirect3DDevice8_SetVertexShader(g_dev, h2);
        VSC(4, 0, 0, 1, 1);
        q.x = 20.0f; q.y = 60.0f; q.z = 0.5f;
        IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 1, &q, sizeof(P3));
        drop_vs(h2);
    }
    pt_defaults();
}

static void point_tests(void)
{
    D3DCAPS8 c;
    ZeroMemory(&c, sizeof c);
    if (SUCCEEDED(IDirect3DDevice8_GetDeviceCaps(g_dev, &c)))
        say("points: MaxPointSize %ld.%02ld, FVFCaps %08lx (PSIZE %s)", (long)c.MaxPointSize,
            (long)(c.MaxPointSize * 100.0f) % 100, c.FVFCaps, (c.FVFCaps & D3DFVFCAPS_PSIZE) ? "yes" : "no");
    run(scene_pt_size, "points: POINTSIZE 8 and 5 on pixel centres, 6 off them, 1, 64", 0);
    run(scene_pt_psize, "points: PSIZE per vertex 3, 7, 12, 2.5 (POINTSIZE 20 unused)", 0);
    run(scene_pt_clamp, "points: POINTSIZE_MIN 6 and _MAX 10 on the render state's and the vertex's size", 0);
    g_qtex = make_tex(4, 4, 1, tx_quadrants);
    check(g_qtex != NULL, "points: 4x4 texture in quadrants");
    if (g_qtex) {
        g_after = sprite_report;
        run(scene_pt_sprite, "points: POINTSPRITEENABLE, quadrants top-left to bottom-right; off: the vertex's "
            "coordinates", 0);
        IDirect3DTexture8_Release(g_qtex);
    }
    run(scene_pt_scale, "points: POINTSCALEENABLE, 16 at distance 2 and 8 at 4 (C 1), 8 at 3 (A 1, B 2, C 1)", 0);
    run(scene_pt_vs, "points: vs 1.1 oPts 6, and 20 clamped to 12; a shader without oPts: POINTSIZE 5", 0);
}

/* ------------------------------------------------------------ texture limits
 * The caps MaxTextureWidth/Height 4096 and MaxTextureRepeat 8192
 * (hal32/d3d/init.c extcaps; hal32/design.md "25. Caps"). `d3d8test limits`
 * runs only these.
 *
 * 4096x4096: one A8R8G8B8 level (64 MB, managed: the runtime's copy and
 * the HAL's surface and block-linear texture in video memory), every
 * texel its own colour (tx_big), point sampled. Drawn at 64x64 the quad
 * samples every 64th texel across the whole range (texel 64x + 32: a
 * texel centre under D3D's integer pixel centres), then 1:1 the 64x64
 * texels of the far corner (4032..4095), so a wrong width, height, pitch
 * or tiling in the TIC or the upload shows as wrong texels.
 *
 * MaxTextureRepeat 8192 without D3DPTEXTURECAPS_TEXREPEATNOTSCALEDBYSIZE:
 * the texel index u * size may reach +-8192. A 16x16 texture with WRAP
 * drawn 1:1 with indices 8128..8191 and -8192..-8129 must give the same
 * texels as at 0..63. */
static DWORD tx_big(UINT l, UINT x, UINT y)
{
    (void)l;
    return 0xFF000000 | (DWORD)(x & 0xFF) << 16 | (DWORD)(y & 0xFF) << 8 | (DWORD)(((x >> 8) & 15) | ((y >> 8) & 15) << 4);
}

static DWORD tx_rep(UINT l, UINT x, UINT y)
{
    (void)l;
    return 0xFF000000 | (DWORD)(x * 16 + 8) << 16 | (DWORD)(y * 16 + 8) << 8 | (DWORD)((x ^ y) * 16);
}

static IDirect3DTexture8 *g_ltex;
static float g_lim_t0, g_lim_step;      /* the texel index at pixel 0 and per pixel, both axes */
static UINT g_lim_size;                 /* the texture's size */

/* a 64x64 quad whose pixel x (y) samples texel index t0 + x * step: the
 * vertices sit on pixel centres' integer coordinates (D3D) */
static void scene_limits(void)
{
    TTLV v[4];
    float s = (float)g_lim_size, u0 = g_lim_t0 / s, u1 = (g_lim_t0 + 64.0f * g_lim_step) / s;
    int x, y;
    tex_stage(g_ltex, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
    v[0] = ttv(0, 0, u0, u0); v[1] = ttv(64, 0, u1, u0); v[2] = ttv(0, 64, u0, u1); v[3] = ttv(64, 64, u1, u1);
    IDirect3DDevice8_SetVertexShader(g_dev, TTLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(TTLV));
    want_fill(0x00202020);
    for (y = 0; y < 64; y++)
        for (x = 0; x < 64; x++) {
            int tx = (int)(g_lim_t0 + (float)x * g_lim_step), ty = (int)(g_lim_t0 + (float)y * g_lim_step);
            if (g_lim_t0 < 0) { tx -= 1; ty -= 1; }         /* floor of the negative index (t0 is x.5) */
            tx &= (int)g_lim_size - 1;
            ty &= (int)g_lim_size - 1;
            want[y][x] = (g_lim_size == 16 ? tx_rep(0, (UINT)tx, (UINT)ty) : tx_big(0, (UINT)tx, (UINT)ty)) & 0x00FFFFFF;
        }
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
}

/* GetAvailableTextureMem against what a texture and a render target take
 * (hal32/design.md section 5, "Two budgets"; hal32/surface.c, the
 * two budgets): the Windows-facing count holds what the application asked
 * for, so a 1024x1024 32-bit texture (4 MB) in D3DPOOL_DEFAULT takes its
 * 4 MB at CreateTexture and nothing more at the first draw that samples
 * it (its block-linear copy is in the GPU's own budget); a 1024x1024
 * render target takes its size, its shadow nothing more. Released,
 * everything comes back. The runtime rounds to a MB: 1.5 MB of slack
 * each way. */
#define MEM_SLACK (1536u << 10)
static UINT mem_avail(void) { return IDirect3DDevice8_GetAvailableTextureMem(g_dev); }

static void mem_check(const char *what, UINT before, UINT now, UINT want)
{
    UINT drop = before > now ? before - now : 0;
    check(before >= now && drop + MEM_SLACK >= want && drop <= want + MEM_SLACK,
          "memory: %s: available %u KB -> %u KB, %u KB less (want about %u KB)", what, before >> 10, now >> 10, drop >> 10,
          want >> 10);
}

static void mem_draw(IDirect3DTexture8 *t)
{
    TLV v[4];
    base_state();
    IDirect3DDevice8_Clear(g_dev, 0, NULL, D3DCLEAR_TARGET, 0x00202020, 1.0f, 0);
    if (!begin()) return;
    if (t) {
        tex_stage(t, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE);
        tex_quad(0, 0, 32, 32);
        IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
    } else {
        rect_strip(v, 0, 0, 32, 32, 0x00FF0000);
        IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
        IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(TLV));
    }
    end();
}

static void memory_tests(void)
{
    const UINT size = 1024u * 1024u * 4u;
    IDirect3DTexture8 *t = NULL;
    IDirect3DSurface8 *rt = NULL;
    UINT m0, m1, m2, m3;
    HRESULT hr;
    m0 = mem_avail();
    hr = IDirect3DDevice8_CreateTexture(g_dev, 1024, 1024, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t);
    check(SUCCEEDED(hr), "memory: 1024x1024 A8R8G8B8 texture in D3DPOOL_DEFAULT (%08lx)", hr);
    if (SUCCEEDED(hr)) {
        m1 = mem_avail();
        mem_check("CreateTexture 1024x1024x32 (its surface)", m0, m1, size);
        mem_draw(t);
        m2 = mem_avail();
        mem_check("the texture drawn with (its copy is the GPU's, not counted)", m0, m2, size);
        IDirect3DTexture8_Release(t);
        m3 = mem_avail();
        mem_check("the texture released", m0, m3, 0);
    }
    m0 = mem_avail();
    hr = IDirect3DDevice8_CreateRenderTarget(g_dev, 1024, 1024, g_fmt, D3DMULTISAMPLE_NONE, FALSE, &rt);
    check(SUCCEEDED(hr), "memory: 1024x1024 render target (%08lx)", hr);
    if (SUCCEEDED(hr)) {
        m1 = mem_avail();
        mem_check("CreateRenderTarget 1024x1024 (its surface)", m0, m1, 1024u * 1024u * (g_bpp / 8));
        hr = IDirect3DDevice8_SetRenderTarget(g_dev, rt, NULL);
        check(SUCCEEDED(hr), "memory: SetRenderTarget to it without a depth buffer (%08lx)", hr);
        if (SUCCEEDED(hr)) {
            mem_draw(NULL);
            m2 = mem_avail();
            mem_check("the render target drawn into (its shadow is the GPU's, not counted)", m0, m2,
                      1024u * 1024u * (g_bpp / 8));
        }
        IDirect3DDevice8_SetRenderTarget(g_dev, g_rt, g_z);
        IDirect3DSurface8_Release(rt);
        m3 = mem_avail();
        mem_check("the render target released", m0, m3, 0);
    }
}

/* Textures whose sizes are no powers of two (D3DPTEXTURECAPS_
 * NONPOW2CONDITIONAL: one level, CLAMP, no DXT). Two parts per size: a
 * managed texture filled by the CPU, and a render target texture drawn
 * into and then sampled, which is what Halo does with one of the screen's
 * size. A texel's colour names its place, so a wrong pitch or a wrong
 * scale of the coordinates shows. The 16-bit formats take one of the eight
 * full colours, which each of them holds exactly, from every bit of the
 * place. Each is drawn 1:1, its four corners in the target's four
 * quarters. */
static UINT g_np_w, g_np_h;
static BOOL g_np_16;                    /* a 16-bit format */
static DWORD np_full(UINT x, UINT y)
{
    UINT k = x * 0x9E3779B1u ^ y * 0x85EBCA77u;     /* scattered: no shift gives the same picture */
    k = (k ^ k >> 15) * 0xC2B2AE3Du >> 29;
    return 0xFF000000 | (k & 4 ? 0xFF0000 : 0) | (k & 2 ? 0xFF00 : 0) | (k & 1 ? 0xFF : 0);
}
static DWORD np_col(UINT x, UINT y)
{
    if (g_np_16) return np_full(x, y);
    return 0xFF000000 | ((x * 7 + y) & 0xFF) << 16 | (y & 0xFF) << 8 | (x & 0xFF);
}
static DWORD tx_np(UINT l, UINT x, UINT y) { (void)l; return np_col(x, y); }
/* the render target's picture: cells of 16x16 texels */
static DWORD np_cell(UINT x, UINT y)
{
    x /= 16; y /= 16;
    if (g_np_16) return np_full(x, y) & 0x00FFFFFF;
    return ((x * 37 + 20) & 0xFF) << 16 | ((y * 53 + 40) & 0xFF) << 8 | ((x + y) & 1 ? 0xC0 : 0x30);
}

static BOOL g_np_rt;
static void scene_np2(void)
{
    UINT qw = g_np_w < W / 2 ? g_np_w : W / 2, qh = g_np_h < H / 2 ? g_np_h : H / 2, q, x, y;
    want_fill(0x00202020);
    tex_stage(g_ltex, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE);
    IDirect3DDevice8_SetVertexShader(g_dev, TTLV_FVF);
    for (q = 0; q < 4; q++) {
        UINT tx = q & 1 ? g_np_w - qw : 0, ty = q & 2 ? g_np_h - qh : 0, sx = q & 1 ? W / 2 : 0, sy = q & 2 ? H / 2 : 0;
        float u0 = ((float)tx + 0.5f) / (float)g_np_w, u1 = ((float)(tx + qw) + 0.5f) / (float)g_np_w;
        float v0 = ((float)ty + 0.5f) / (float)g_np_h, v1 = ((float)(ty + qh) + 0.5f) / (float)g_np_h;
        TTLV v[4];
        v[0] = ttv((float)sx, (float)sy, u0, v0);
        v[1] = ttv((float)(sx + qw), (float)sy, u1, v0);
        v[2] = ttv((float)sx, (float)(sy + qh), u0, v1);
        v[3] = ttv((float)(sx + qw), (float)(sy + qh), u1, v1);
        IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(TTLV));
        for (y = 0; y < qh; y++)
            for (x = 0; x < qw; x++)
                want[sy + y][sx + x] = (g_np_rt ? np_cell(tx + x, ty + y) : np_col(tx + x, ty + y)) & 0x00FFFFFF;
    }
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
}

/* the cells drawn into the render target texture */
static BOOL np_draw(IDirect3DTexture8 *t)
{
    IDirect3DSurface8 *s = NULL;
    BOOL ok = FALSE;
    UINT x, y;
    if (FAILED(IDirect3DTexture8_GetSurfaceLevel(t, 0, &s))) return FALSE;
    if (SUCCEEDED(IDirect3DDevice8_SetRenderTarget(g_dev, s, NULL))) {
        IDirect3DDevice8_Clear(g_dev, 0, NULL, D3DCLEAR_TARGET, 0x00FF00FF, 1.0f, 0);
        if (begin()) {
            base_state();
            IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
            for (y = 0; y < g_np_h; y += 16)
                for (x = 0; x < g_np_w; x += 16) {
                    TLV v[6];
                    rect_list(v, (int)x, (int)y, (int)(x + 16 < g_np_w ? x + 16 : g_np_w),
                              (int)(y + 16 < g_np_h ? y + 16 : g_np_h), np_cell(x, y));
                    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
                }
            end();
            ok = TRUE;
        }
    }
    IDirect3DSurface8_Release(s);
    return SUCCEEDED(IDirect3DDevice8_SetRenderTarget(g_dev, g_rt, g_z)) && ok;
}

static void np2_tests(void)
{
    static const UINT size[][2] = { { 3, 5 }, { 33, 17 }, { 100, 60 }, { 400, 300 }, { 640, 480 }, { 800, 600 },
                                    { 1024, 768 }, { 1280, 1024 }, { 1600, 1200 } };
    /* filled by the CPU; drawn into */
    static const struct { D3DFORMAT f; const char *n; } cf[4] = {
        { D3DFMT_A8R8G8B8, "A8R8G8B8" }, { D3DFMT_R5G6B5, "R5G6B5" }, { D3DFMT_A1R5G5B5, "A1R5G5B5" },
        { D3DFMT_A4R4G4B4, "A4R4G4B4" } };
    static const struct { D3DFORMAT f; const char *n; } rf[3] = {
        { D3DFMT_A8R8G8B8, "A8R8G8B8" }, { D3DFMT_X8R8G8B8, "X8R8G8B8" }, { D3DFMT_R5G6B5, "R5G6B5" } };
    BOOL cf_ok[4], rf_ok[3];
    D3DCAPS8 c;
    HRESULT hr;
    char name[96];
    UINT i, k;
    IDirect3DDevice8_GetDeviceCaps(g_dev, &c);
    if ((c.TextureCaps & D3DPTEXTURECAPS_POW2) && !(c.TextureCaps & D3DPTEXTURECAPS_NONPOW2CONDITIONAL)) {
        say("SKIP np2: only powers of two are offered (TextureCaps %08lx)", c.TextureCaps);
        return;
    }
    for (k = 0; k < 4; k++) {
        hr = IDirect3D8_CheckDeviceFormat(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, g_adapter_fmt, 0, D3DRTYPE_TEXTURE,
                                          cf[k].f);
        cf_ok[k] = SUCCEEDED(hr);
        if (FAILED(hr)) say("SKIP np2: %s textures: not offered (%08lx)", cf[k].n, hr);
    }
    for (k = 0; k < 3; k++) {
        rf_ok[k] = FALSE;
        if (rf[k].f != D3DFMT_R5G6B5 && g_bpp != 32) {
            say("SKIP np2: %s render target textures: a 16-bit desktop cannot show their colours exactly", rf[k].n);
            continue;
        }
        hr = IDirect3D8_CheckDeviceFormat(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, g_adapter_fmt, D3DUSAGE_RENDERTARGET,
                                          D3DRTYPE_TEXTURE, rf[k].f);
        rf_ok[k] = SUCCEEDED(hr);
        if (FAILED(hr)) say("SKIP np2: %s render target textures: the runtime gives none on this desktop (%08lx)", rf[k].n, hr);
    }
    for (i = 0; i < sizeof size / sizeof size[0]; i++) {
        g_np_w = size[i][0];
        g_np_h = size[i][1];
        g_np_rt = FALSE;
        for (k = 0; k < 4; k++) {
            if (!cf_ok[k]) continue;
            g_np_16 = cf[k].f != D3DFMT_A8R8G8B8;
            g_ltex = make_tex_fmt(cf[k].f, g_np_w, g_np_h, 1, tx_np);
            check(g_ltex != NULL, "np2: %ux%u %s texture created", g_np_w, g_np_h, cf[k].n);
            if (!g_ltex) continue;
            wsprintfA(name, "np2: %ux%u %s filled by the CPU, its corners 1:1", g_np_w, g_np_h, cf[k].n);
            run(scene_np2, name, 0);
            IDirect3DTexture8_Release(g_ltex);
        }
        if (g_np_w < 100) continue;
        g_np_rt = TRUE;
        for (k = 0; k < 3; k++) {
            if (!rf_ok[k]) continue;
            g_np_16 = rf[k].f == D3DFMT_R5G6B5;
            g_ltex = NULL;
            hr = IDirect3DDevice8_CreateTexture(g_dev, g_np_w, g_np_h, 1, D3DUSAGE_RENDERTARGET, rf[k].f, D3DPOOL_DEFAULT,
                                                &g_ltex);
            check(SUCCEEDED(hr), "np2: %ux%u %s render target texture (%08lx)", g_np_w, g_np_h, rf[k].n, hr);
            if (FAILED(hr)) continue;
            check(np_draw(g_ltex), "np2: %ux%u %s drawn into", g_np_w, g_np_h, rf[k].n);
            wsprintfA(name, "np2: %ux%u %s render target sampled, its corners 1:1", g_np_w, g_np_h, rf[k].n);
            run(scene_np2, name, 0);
            IDirect3DTexture8_Release(g_ltex);
        }
    }
    g_ltex = NULL;
}

static void limit_tests(void)
{
    D3DCAPS8 c;
    IDirect3DDevice8_GetDeviceCaps(g_dev, &c);
    say("info: limits: MaxTextureWidth %lu, MaxTextureHeight %lu, MaxTextureRepeat %lu, TextureCaps %08lx",
        c.MaxTextureWidth, c.MaxTextureHeight, c.MaxTextureRepeat, c.TextureCaps);
    if (c.MaxTextureWidth >= 4096 && c.MaxTextureHeight >= 4096) {
        g_ltex = make_tex(4096, 4096, 1, tx_big);
        check(g_ltex != NULL, "limits: 4096x4096 A8R8G8B8 texture (managed) created and filled");
        if (g_ltex) {
            g_lim_size = 4096;
            g_lim_t0 = 32.5f;
            g_lim_step = 64.0f;
            run(scene_limits, "limits: 4096x4096 point sampled at every 64th texel (32..4064)", 0);
            g_lim_t0 = 4032.5f;
            g_lim_step = 1.0f;
            run(scene_limits, "limits: 4096x4096 texels 4032..4095 1:1 (the far corner)", 0);
            IDirect3DTexture8_Release(g_ltex);
        }
    }
    if (c.MaxTextureRepeat >= 8192 && !(c.TextureCaps & D3DPTEXTURECAPS_TEXREPEATNOTSCALEDBYSIZE)) {
        g_ltex = make_tex(16, 16, 1, tx_rep);
        check(g_ltex != NULL, "limits: 16x16 texture for MaxTextureRepeat");
        if (g_ltex) {
            g_lim_size = 16;
            g_lim_step = 1.0f;
            g_lim_t0 = 0.5f;
            run(scene_limits, "limits: WRAP 16x16 at texel indices 0..63 (the reference)", 0);
            g_lim_t0 = 8128.5f;
            run(scene_limits, "limits: WRAP 16x16 at texel indices 8128..8191 (MaxTextureRepeat 8192)", 0);
            g_lim_t0 = -8191.5f;
            run(scene_limits, "limits: WRAP 16x16 at texel indices -8192..-8129", 0);
            IDirect3DTexture8_Release(g_ltex);
        }
    }
    np2_tests();
    memory_tests();
}

/* ------------------------------------------------------------ textures
 * More live textures than the TIC table has entries (2046), and more
 * textures' copies than the GPU's budget holds (texture_tests, `d3d8test
 * textures` runs only them; hal32/design.md 18, "TIC and TSC").
 *
 * Many: 3000 managed 4x4 textures, each of its own colour (never white),
 * each drawn as one pixel of the target with stage 0 SELECTARG1(TEXTURE),
 * first in order, then in reverse order, so that the second pass binds
 * again the textures whose entries the first pass's later ones took. A
 * texture the HAL did not make draws the diffuse white instead. Grand
 * Theft Auto III has more than 1024 textures live in its city.
 *
 * Copies: the GPU's budget capped at 48 MB (GpuBudgetMB, read at the
 * ContextCreate of the device made for it), then 64 managed 512x512 textures
 * (64 MB of copies) drawn as 2x2 squares, twice: the copies the budget
 * cannot hold are dropped and made again (the HAL's "copies dropped"
 * line). The cap is removed and a device made again before the rest. */
#define TM_N 3000
#define TM_BIG 64
static BOOL g_no_settings;              /* "d3d8test draw" (defined with the other modes) */
static IDirect3DTexture8 *g_tm[TM_N];
static UINT g_tm_n, g_tm_i, g_tm_cell;   /* textures made; the one being filled; a square's size */
static BOOL g_tm_rev;

static DWORD tm_col(UINT i)
{
    return 0xFF000000 | ((0x40 + (i >> 8) * 8) << 16) | ((i & 0xFF) << 8) | (0xFF - (i & 0xFF));
}
static DWORD tx_tm(UINT l, UINT x, UINT y) { (void)l; (void)x; (void)y; return tm_col(g_tm_i); }

static void scene_texmany(void)
{
    UINT k, per_row = W / g_tm_cell;
    tex_stage(g_tm[0], D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE);
    for (k = 0; k < g_tm_n; k++) {
        UINT i = g_tm_rev ? g_tm_n - 1 - k : k;
        int x = (int)((i % per_row) * g_tm_cell), y = (int)((i / per_row) * g_tm_cell);
        IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)g_tm[i]);
        tex_quad((float)x, (float)y, (float)(x + (int)g_tm_cell), (float)(y + (int)g_tm_cell));
        want_rect(x, y, x + (int)g_tm_cell, y + (int)g_tm_cell, tm_col(i) & 0xFFFFFF);
    }
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
}

static void tm_release(void)
{
    UINT i;
    for (i = 0; i < g_tm_n; i++) IDirect3DTexture8_Release(g_tm[i]);
    g_tm_n = 0;
}

static BOOL tm_make(UINT n, UINT size)
{
    for (g_tm_n = 0; g_tm_n < n; g_tm_n++) {
        g_tm_i = g_tm_n;
        if (!(g_tm[g_tm_n] = make_tex(size, size, 1, tx_tm))) break;
    }
    check(g_tm_n == n, "textures: %u managed %ux%u textures made (%u asked)", g_tm_n, size, size, n);
    return g_tm_n == n;
}

static void tm_budget(DWORD mb)
{
    HKEY k;
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, "Software\\W98NV50\\nv50", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) !=
        ERROR_SUCCESS)
        return;
    if (mb) RegSetValueExA(k, "GpuBudgetMB", 0, REG_DWORD, (const BYTE *)&mb, sizeof mb);
    else RegDeleteValueA(k, "GpuBudgetMB");
    RegCloseKey(k);
}

/* a windowed device like the main one (lockable target, D16) on its own
 * window: its ContextCreate reads the GPU's budget again */
static BOOL tm_device(HWND *hw, IDirect3DDevice8 **dev, IDirect3DSurface8 **rt, IDirect3DSurface8 **z)
{
    D3DPRESENT_PARAMETERS pp;
    *dev = NULL; *rt = *z = NULL;
    *hw = CreateWindowExA(0, "d3d8test", "d3d8test textures", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL,
                          GetModuleHandleA(NULL), NULL);
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_COPY;
    pp.BackBufferFormat = g_fmt;
    pp.BackBufferWidth = W;
    pp.BackBufferHeight = H;
    pp.hDeviceWindow = *hw;
    if (FAILED(IDirect3D8_CreateDevice(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, *hw,
                                       D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, dev)))
        return FALSE;
    if (FAILED(IDirect3DDevice8_CreateRenderTarget(*dev, W, H, g_fmt, D3DMULTISAMPLE_NONE, TRUE, rt)) ||
        FAILED(IDirect3DDevice8_CreateDepthStencilSurface(*dev, W, H, D3DFMT_D16, D3DMULTISAMPLE_NONE, z)) ||
        FAILED(IDirect3DDevice8_SetRenderTarget(*dev, *rt, *z)))
        return FALSE;
    return TRUE;
}

static void tm_device_drop(HWND hw, IDirect3DDevice8 *dev, IDirect3DSurface8 *rt, IDirect3DSurface8 *z)
{
    if (z) IDirect3DSurface8_Release(z);
    if (rt) IDirect3DSurface8_Release(rt);
    if (dev) IDirect3DDevice8_Release(dev);
    if (hw) DestroyWindow(hw);
}

static void texture_tests(void)
{
    IDirect3DDevice8 *main_dev = g_dev, *dev;
    IDirect3DSurface8 *main_rt = g_rt, *main_z = g_z, *rt, *z;
    HWND hw;
    BOOL ok;
    g_tm_cell = 1;
    if (tm_make(TM_N, 4)) {
        g_tm_rev = FALSE;
        run(scene_texmany, "textures: 3000 live textures, one pixel each (more than the 2046 TIC entries)", 2);
        g_tm_rev = TRUE;
        run(scene_texmany, "textures: the 3000 again in reverse order (the first ones' entries were taken)", 2);
    }
    tm_release();
    if (g_no_settings) return;          /* "d3d8test draw": the budget is the driver's, beside another program */
    tm_budget(48);
    ok = tm_device(&hw, &dev, &rt, &z);
    check(ok, "textures: a device with the GPU's budget capped at 48 MB (GpuBudgetMB)");
    if (ok) {
        g_dev = dev; g_rt = rt; g_z = z;
        g_tm_cell = 2;
        if (tm_make(TM_BIG, 512)) {
            g_tm_rev = FALSE;
            run(scene_texmany, "textures: 64 textures of 512x512 (64 MB of copies in a 48 MB budget)", 2);
            g_tm_rev = TRUE;
            run(scene_texmany, "textures: the 64 again in reverse order (the copies dropped are made again)", 2);
        }
        tm_release();
        g_dev = main_dev; g_rt = main_rt; g_z = main_z;
    }
    tm_device_drop(hw, dev, rt, z);
    tm_budget(0);
    ok = tm_device(&hw, &dev, &rt, &z);  /* its ContextCreate puts the budget back */
    check(ok, "textures: a device with the budget back");
    tm_device_drop(hw, dev, rt, z);
}

/* ------------------------------------------------------- volume textures
 * volume_tests, `d3d8test volume` alone (hal32/design.md 18, "Volume
 * textures"). A texel's colour is its place: in the 32-bit formats x, y
 * and z + 64 * level, in the others one of eight full colours from all
 * four (DXT: from its block), so every format shows it exactly. Tiles of
 * 16x16 pixels are drawn 1:1, each at one r. */
static IDirect3DVolumeTexture8 *g_vol, *g_vol2;
static UINT g_vw, g_vh, g_vd, g_vl;     /* the volume's size; the level drawn */
static D3DFORMAT g_vf;
static BOOL g_vbox;                     /* the box written later is there */
static UINT g_va;                       /* the address mode in W */

static BOOL vol_dxt(D3DFORMAT f)
{
    return f == D3DFMT_DXT1 || f == D3DFMT_DXT2 || f == D3DFMT_DXT3 || f == D3DFMT_DXT4 || f == D3DFMT_DXT5;
}
static BOOL vol_32(D3DFORMAT f) { return f == D3DFMT_A8R8G8B8 || f == D3DFMT_X8R8G8B8; }

static BOOL in_vbox(UINT l, UINT x, UINT y, UINT z) { return !l && x >= 4 && x < 12 && y >= 2 && y < 6 && z >= 3 && z < 6; }

static DWORD vol_col(D3DFORMAT f, UINT l, UINT x, UINT y, UINT z)
{
    UINT k;
    if (g_vbox && in_vbox(l, x, y, z)) return 0xFFFF00FF;
    if (vol_32(f)) return 0xFF000000 | (x & 255) << 16 | (y & 255) << 8 | ((z + 64 * l) & 255);
    if (vol_dxt(f)) { x /= 4; y /= 4; }
    k = ((x ^ x >> 3) + 3 * (y ^ y >> 3) + 5 * (z ^ z >> 3) + 7 * l) & 7;
    return 0xFF000000 | (k & 4 ? 0xFF0000 : 0) | (k & 2 ? 0xFF00 : 0) | (k & 1 ? 0xFF : 0);
}

static UINT vsize(UINT n, UINT l) { return n >> l ? n >> l : 1; }

/* one level through LockBox, the whole of it or the box above */
static BOOL vol_fill(IDirect3DVolumeTexture8 *t, D3DFORMAT f, UINT l, BOOL box)
{
    D3DLOCKED_BOX lb;
    D3DBOX b;
    UINT x, y, z, w = vsize(g_vw, l), h = vsize(g_vh, l), d = vsize(g_vd, l), x0 = 0, y0 = 0, z0 = 0;
    if (box) {
        b.Left = x0 = 4; b.Top = y0 = 2; b.Front = z0 = 3;
        b.Right = 12; b.Bottom = 6; b.Back = 6;
        w = 8; h = 4; d = 3;
    }
    if (FAILED(IDirect3DVolumeTexture8_LockBox(t, l, &lb, box ? &b : NULL, 0))) return FALSE;
    if (vol_dxt(f)) { w = (w + 3) / 4; h = (h + 3) / 4; }
    for (z = 0; z < d; z++)
        for (y = 0; y < h; y++) {
            BYTE *p = (BYTE *)lb.pBits + z * lb.SlicePitch + y * lb.RowPitch;
            for (x = 0; x < w; x++) {
                DWORD c = vol_dxt(f) ? vol_col(f, l, x * 4, y * 4, z) : vol_col(f, l, x0 + x, y0 + y, z0 + z);
                if (vol_32(f)) ((DWORD *)p)[x] = c;
                else if (f == D3DFMT_R5G6B5) ((WORD *)p)[x] = to565(c);
                else if (f == D3DFMT_A1R5G5B5) ((WORD *)p)[x] = to1555(c);
                else if (f == D3DFMT_A4R4G4B4) ((WORD *)p)[x] = to4444(c);
                else {
                    WORD *q = (WORD *)p + x * (f == D3DFMT_DXT1 ? 4 : 8);
                    if (f != D3DFMT_DXT1) {
                        q[0] = q[1] = q[2] = q[3] = 0xFFFF;
                        if (f == D3DFMT_DXT4 || f == D3DFMT_DXT5) q[1] = q[2] = q[3] = 0;
                        q += 4;
                    }
                    q[0] = q[1] = to565(c);
                    q[2] = q[3] = 0;
                }
            }
        }
    IDirect3DVolumeTexture8_UnlockBox(t, l);
    return TRUE;
}

static IDirect3DVolumeTexture8 *make_vol(D3DFORMAT f, UINT w, UINT h, UINT d, UINT levels, D3DPOOL pool, BOOL fill)
{
    IDirect3DVolumeTexture8 *t = NULL;
    UINT l;
    HRESULT hr = IDirect3DDevice8_CreateVolumeTexture(g_dev, w, h, d, levels, 0, f, pool, &t);
    g_vw = w; g_vh = h; g_vd = d; g_vf = f; g_vl = 0;
    if (FAILED(hr)) {
        say("info: volume: CreateVolumeTexture %ux%ux%u, %u levels, format %lu, pool %lu: %08lx", w, h, d, levels, (DWORD)f,
            (DWORD)pool, hr);
        return NULL;
    }
    for (l = 0; fill && l < levels; l++)
        if (!vol_fill(t, f, l, FALSE)) {
            say("info: volume: LockBox of level %u failed", l);
            IDirect3DVolumeTexture8_Release(t);
            return NULL;
        }
    return t;
}

static void vol_stage(DWORD s, IDirect3DVolumeTexture8 *t, DWORD filter)
{
    ps_stage(s, (IDirect3DBaseTexture8 *)t, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetTextureStageState(g_dev, s, D3DTSS_ADDRESSW, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetTextureStageState(g_dev, s, D3DTSS_MAGFILTER, filter);
    IDirect3DDevice8_SetTextureStageState(g_dev, s, D3DTSS_MINFILTER, filter);
    IDirect3DDevice8_SetTextureStageState(g_dev, s, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, s, D3DTSS_COLORARG1, D3DTA_TEXTURE);
}

/* the texels from (tx, ty) of the level at r, 1:1, in tile `tile` */
static void vol_tile(UINT tile, UINT tx, UINT ty, float r, UINT l)
{
    float tc[4][12];
    UINT w = vsize(g_vw, l), h = vsize(g_vh, l), tw = w - tx < 16 ? w - tx : 16, th = h - ty < 16 ? h - ty : 16, k;
    float x = (float)(tile % 8 * 16), y = (float)(tile / 8 * 16);
    tc_2d(tc, 0, (float)tx / w, (float)ty / h, (float)(tx + tw) / w, (float)(ty + th) / h);
    for (k = 0; k < 4; k++) tc[k][2] = r;
    ps_quad(x - 0.5f, y - 0.5f, x + tw - 0.5f, y + th - 0.5f, 0xFFFFFFFF, 3, tc, FVF_T3);
}

static void vol_want(UINT tile, UINT tx, UINT ty, UINT z, UINT l)
{
    UINT x, y, w = vsize(g_vw, l), h = vsize(g_vh, l);
    for (y = 0; y < 16 && ty + y < h; y++)
        for (x = 0; x < 16 && tx + x < w; x++)
            want[tile / 8 * 16 + y][tile % 8 * 16 + x] = vol_col(g_vf, l, tx + x, ty + y, z) & 0xFFFFFF;
}

/* up to 64 tiles: the slices of level g_vl at their centres, all of them or
 * the first, the last and those between evenly, at the near and the far
 * corner */
static void scene_vol(void)
{
    UINT d = vsize(g_vd, g_vl), w = vsize(g_vw, g_vl), h = vsize(g_vh, g_vl), n = d < 32 ? d : 32, i, k;
    want_fill(0x00202020);
    vol_stage(0, g_vol, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MIPFILTER, D3DTEXF_POINT);
    for (k = 0; k < 2; k++)
        for (i = 0; i < n; i++) {
            UINT z = n < 2 ? 0 : i * (d - 1) / (n - 1), tx = k && w > 16 ? w - 16 : 0, ty = k && h > 16 ? h - 16 : 0;
            vol_tile(k * 32 + i, tx, ty, ((float)z + 0.5f) / d, g_vl);
            vol_want(k * 32 + i, tx, ty, z, g_vl);
        }
    ps_done(0);
}

/* LINEAR halfway between two slices: the mean of both */
static void scene_vol_linear(void)
{
    UINT z, x, y;
    want_fill(0x00202020);
    vol_stage(0, g_vol, D3DTEXF_LINEAR);
    for (z = 0; z + 1 < g_vd; z++) {
        vol_tile(z, 0, 0, (float)(z + 1) / g_vd, 0);
        for (y = 0; y < g_vh; y++)
            for (x = 0; x < g_vw; x++) {
                DWORD a = vol_col(g_vf, 0, x, y, z), b = vol_col(g_vf, 0, x, y, z + 1), c = 0, s;
                for (s = 0; s < 24; s += 8) c |= (((a >> s & 255) + (b >> s & 255)) / 2) << s;
                want[z / 8 * 16 + y][z % 8 * 16 + x] = c;
            }
    }
    ps_done(0);
}

/* MIPFILTER LINEAR halfway between levels g_vl and g_vl + 1: level 0 drawn
 * 1:1 has LOD 0, D3DTSS_MIPMAPLODBIAS makes it g_vl + 0.5, and the rule
 * gives the mean of the nearest texel of both levels. How finely the
 * hardware divides the way between two levels is left to it: volume_tests
 * allows 1/32 of it, and one step of a 16-bit target. */
static void scene_vol_mip(void)
{
    union { float f; DWORD u; } bias;
    UINT z, x, y, l = g_vl;
    want_fill(0x00202020);
    vol_stage(0, g_vol, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
    bias.f = (float)l + 0.5f;
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MIPMAPLODBIAS, bias.u);
    for (z = 0; z < g_vd; z++) {
        vol_tile(z, 0, 0, ((float)z + 0.5f) / g_vd, 0);
        for (y = 0; y < g_vh; y++)
            for (x = 0; x < g_vw; x++) {
                DWORD a = vol_col(g_vf, l, x >> l, y >> l, z >> l), c = 0, s;
                DWORD b = vol_col(g_vf, l + 1, x >> (l + 1), y >> (l + 1), z >> (l + 1));
                for (s = 0; s < 24; s += 8) c |= (((a >> s & 255) + (b >> s & 255)) / 2) << s;
                want[z / 8 * 16 + y][z % 8 * 16 + x] = c;
            }
    }
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MIPMAPLODBIAS, 0);
    ps_done(0);
}

/* r from two volumes before the first slice to two behind the last */
static void scene_vol_address(void)
{
    static const DWORD mode[3] = { D3DTADDRESS_WRAP, D3DTADDRESS_MIRROR, D3DTADDRESS_CLAMP };
    int i, d = (int)g_vd;
    want_fill(0x00202020);
    vol_stage(0, g_vol, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSW, mode[g_va]);
    for (i = 0; i < 5 * d && i < 64; i++) {
        int k = i - 2 * d, m = ((k % (2 * d)) + 2 * d) % (2 * d);
        int z = g_va == 0 ? m % d : g_va == 1 ? (m < d ? m : 2 * d - 1 - m) : k < 0 ? 0 : k >= d ? d - 1 : k;
        vol_tile((UINT)i, 0, 0, ((float)k + 0.5f) / d, 0);
        vol_want((UINT)i, 0, 0, (UINT)z, 0);
    }
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSW, D3DTADDRESS_WRAP);
    ps_done(0);
}

/* c0 = red, c1 = green: x of one slice of the first volume, y of another
 * slice of the second */
#define FVF_T3T3 (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX2 | D3DFVF_TEXCOORDSIZE3(0) | D3DFVF_TEXCOORDSIZE3(1))
static void scene_vol_ps(void)
{
    float tc[4][12];
    UINT z, x, y, k;
    want_fill(0x00202020);
    g_psh = g_arg ? make_ps(ps_vol14, "ps_1_4: two volumes, texld from t0.xyz and t1.xyz")
                  : make_ps(ps_vol2, "ps_1_1: two volumes, tex t0 and t1");
    if (!g_psh) return;
    vol_stage(0, g_vol, D3DTEXF_POINT);
    vol_stage(1, g_vol2, D3DTEXF_POINT);
    IDirect3DDevice8_SetPixelShader(g_dev, g_psh);
    PSC(0, 1.0f, 0.0f, 1.0f, 0.0f);
    PSC(1, 0.0f, 1.0f, 0.0f, 0.0f);
    for (z = 0; z < g_vd; z++) {
        UINT z2 = g_vd - 1 - z;
        tc_2d(tc, 0, 0.0f, 0.0f, 1.0f, 1.0f);
        tc_2d(tc, 3, 0.0f, 0.0f, 1.0f, 1.0f);
        for (k = 0; k < 4; k++) { tc[k][2] = ((float)z + 0.5f) / g_vd; tc[k][5] = ((float)z2 + 0.5f) / g_vd; }
        ps_quad((float)(z % 8 * 16) - 0.5f, (float)(z / 8 * 16) - 0.5f, (float)(z % 8 * 16 + g_vw) - 0.5f,
                (float)(z / 8 * 16 + g_vh) - 0.5f, 0xFFFFFFFF, 6, tc, FVF_T3T3);
        for (y = 0; y < g_vh; y++)
            for (x = 0; x < g_vw; x++)
                want[z / 8 * 16 + y][z % 8 * 16 + x] =
                    (vol_col(g_vf, 0, x, y, z) & 0xFF00FF) | (vol_col(D3DFMT_R5G6B5, 0, x, y, z2) & 0x00FF00);
    }
    ps_done(g_psh);
}

/* one stage, one state: a volume, a cube, a 2D texture, the volume again */
static void scene_vol_change(void)
{
    float tc[4][12];
    UINT x, y;
    want_fill(0x00202020);
    vol_stage(0, g_vol, D3DTEXF_POINT);
    vol_tile(0, 0, 0, 1.5f / g_vd, 0);
    vol_want(0, 0, 0, 1, 0);
    IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)g_cube);
    tc_const(tc, 0, 3, 0.0f, 1.0f, 0.0f, 0.0f);
    ps_quad(15.5f, -0.5f, 31.5f, 15.5f, 0xFFFFFFFF, 3, tc, FVF_T3);
    want_rect(16, 0, 32, 16, cube_col(2, 0) & 0xFFFFFF);
    IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)g_ltex);
    tc_2d(tc, 0, 0.0f, 0.0f, 1.0f, 1.0f);
    ps_quad(31.5f, -0.5f, 47.5f, 15.5f, 0xFFFFFFFF, 2, tc, FVF_T2);
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) want[y][32 + x] = tx_checker(0, x / 4, y / 4) & 0xFFFFFF;
    IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)g_vol);
    vol_tile(3, 0, 0, 5.5f / g_vd, 0);
    vol_want(3, 0, 0, 5, 0);
    ps_done(0);
}

/* 40 volumes of 2 MB each, then again from the last: more copies than the budget */
#define VM_N 40
static IDirect3DVolumeTexture8 *g_vm[VM_N];
static void scene_vol_many(void)
{
    UINT i, k;
    want_fill(0x00202020);
    vol_stage(0, g_vm[0], D3DTEXF_POINT);
    for (k = 0; k < 2; k++)
        for (i = 0; i < VM_N; i++) {
            UINT n = k ? VM_N - 1 - i : i;
            IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)g_vm[n]);
            vol_tile(n, n, n, ((float)n + 0.5f) / g_vd, 0);
            vol_want(n, n, n, n, 0);
        }
    ps_done(0);
}

static void volume_budget(void)
{
    IDirect3DDevice8 *main_dev = g_dev, *dev;
    IDirect3DSurface8 *main_rt = g_rt, *main_z = g_z, *rt, *z;
    HWND hw;
    UINT i;
    BOOL ok;
    if (g_no_settings) return;
    tm_budget(48);
    ok = tm_device(&hw, &dev, &rt, &z);
    check(ok, "volume: a device with the GPU's budget capped at 48 MB");
    if (ok) {
        g_dev = dev; g_rt = rt; g_z = z;
        for (i = 0; i < VM_N && (g_vm[i] = make_vol(D3DFMT_A8R8G8B8, 64, 64, 128, 1, D3DPOOL_MANAGED, TRUE)) != NULL; i++)
            ;
        check(i == VM_N, "volume: %u volumes of 64x64x128 made (%u asked)", i, VM_N);
        if (i == VM_N) run(scene_vol_many, "volume: 40 volumes (80 MB of copies in a 48 MB budget), there and back", 0);
        while (i--) IDirect3DVolumeTexture8_Release(g_vm[i]);
        g_dev = main_dev; g_rt = main_rt; g_z = main_z;
    }
    tm_device_drop(hw, dev, rt, z);
    tm_budget(0);
    ok = tm_device(&hw, &dev, &rt, &z);
    check(ok, "volume: a device with the budget back");
    tm_device_drop(hw, dev, rt, z);
}

static void volume_tests(void)
{
    static const struct { D3DFORMAT f; const char *n; } vf[] = {
        { D3DFMT_A8R8G8B8, "A8R8G8B8" }, { D3DFMT_X8R8G8B8, "X8R8G8B8" }, { D3DFMT_R5G6B5, "R5G6B5" },
        { D3DFMT_A1R5G5B5, "A1R5G5B5" }, { D3DFMT_A4R4G4B4, "A4R4G4B4" }, { D3DFMT_DXT1, "DXT1" }, { D3DFMT_DXT2, "DXT2" },
        { D3DFMT_DXT3, "DXT3" }, { D3DFMT_DXT4, "DXT4" }, { D3DFMT_DXT5, "DXT5" } };
    static const UINT vs[][3] = { { 4, 4, 64 }, { 64, 64, 64 }, { 2, 2, 2 }, { 1, 1, 8 }, { 128, 64, 32 }, { 256, 16, 4 },
                                  { 512, 4, 2 }, { 8, 8, 512 } };
    static const char *const an[3] = { "WRAP", "MIRROR", "CLAMP" };
    D3DCAPS8 c;
    char name[128];
    UINT i, l;
    D3DDISPLAYMODE dm;
    IDirect3DDevice8_GetDeviceCaps(g_dev, &c);
    say("info: volume: TextureCaps %08lx, filters %08lx, addressing %08lx, MaxVolumeExtent %lu", c.TextureCaps,
        c.VolumeTextureFilterCaps, c.VolumeTextureAddressCaps, c.MaxVolumeExtent);
    if (!(c.TextureCaps & D3DPTEXTURECAPS_VOLUMEMAP)) {
        say("SKIP volume: not offered");
        return;
    }
    IDirect3D8_GetAdapterDisplayMode(g_d3d, D3DADAPTER_DEFAULT, &dm);
    g_vbox = FALSE;
    for (i = 0; i < sizeof vf / sizeof vf[0]; i++) {
        HRESULT hr = IDirect3D8_CheckDeviceFormat(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, dm.Format, 0,
                                                  D3DRTYPE_VOLUMETEXTURE, vf[i].f);
        if (FAILED(hr)) { say("SKIP volume: %s is not offered", vf[i].n); continue; }
        g_vol = make_vol(vf[i].f, 16, 8, 8, 4, D3DPOOL_MANAGED, TRUE);
        check(g_vol != NULL, "volume: %s 16x8x8, 4 levels", vf[i].n);
        if (!g_vol) continue;
        for (g_vl = 0; g_vl < 4; g_vl++) {     /* DXT: levels 2 (4x2) and 3 (2x1) are smaller than a block */
            wsprintfA(name, "volume: %s, every slice of level %u", vf[i].n, g_vl);
            run(scene_vol, name, 0);
        }
        IDirect3DVolumeTexture8_Release(g_vol);
    }
    for (i = 0; i < sizeof vs / sizeof vs[0]; i++) {
        for (l = 1; vs[i][0] >> l || vs[i][1] >> l; l++)    /* the runtime counts width and height only */
            ;
        g_vol = make_vol(D3DFMT_A8R8G8B8, vs[i][0], vs[i][1], vs[i][2], l, D3DPOOL_MANAGED, TRUE);
        check(g_vol != NULL, "volume: %ux%ux%u, %u levels", vs[i][0], vs[i][1], vs[i][2], l);
        if (!g_vol) continue;
        for (g_vl = 0; g_vl < l; g_vl++) {
            wsprintfA(name, "volume: %ux%ux%u, level %u", vs[i][0], vs[i][1], vs[i][2], g_vl);
            run(scene_vol, name, 0);
        }
        IDirect3DVolumeTexture8_Release(g_vol);
    }
    if (c.RasterCaps & D3DPRASTERCAPS_MIPMAPLODBIAS) {
        g_vol = make_vol(D3DFMT_R5G6B5, 16, 8, 8, 4, D3DPOOL_MANAGED, TRUE);
        check(g_vol != NULL, "volume: R5G6B5 16x8x8, 4 levels, for MIPFILTER LINEAR");
        for (g_vl = 0; g_vol && g_vl < 3; g_vl++) {
            wsprintfA(name, "volume: MIPFILTER LINEAR halfway between levels %u and %u", g_vl, g_vl + 1);
            run(scene_vol_mip, name, g_bpp == 32 ? 8 : 16);
        }
        if (g_vol) IDirect3DVolumeTexture8_Release(g_vol);
    } else say("SKIP volume: MIPFILTER LINEAR: no MIPMAPLODBIAS offered");
    g_vol = make_vol(D3DFMT_A8R8G8B8, 16, 8, 8, 1, D3DPOOL_MANAGED, TRUE);
    g_vol2 = make_vol(D3DFMT_R5G6B5, 16, 8, 8, 1, D3DPOOL_MANAGED, TRUE);
    g_vf = D3DFMT_A8R8G8B8;
    g_cube = make_cube(D3DFMT_A8R8G8B8, 16);
    g_ltex = make_tex(4, 4, 1, tx_checker);
    check(g_vol && g_vol2 && g_cube && g_ltex, "volume: the textures of the next scenes");
    if (g_vol && g_vol2 && g_cube && g_ltex) {
        run(scene_vol_linear, "volume: LINEAR halfway between two slices", 1);
        for (g_va = 0; g_va < 3; g_va++) {
            wsprintfA(name, "volume: %s in W, r from -2 to 3", an[g_va]);
            run(scene_vol_address, name, 0);
        }
        for (g_arg = 0; g_arg < 2; g_arg++)
            run(scene_vol_ps, g_arg ? "volume: two in a ps 1.4" : "volume: two in a ps 1.1", 0);
        run(scene_vol_change, "volume: a stage from a volume to a cube, to 2D and back", 0);
        g_vbox = TRUE;
        check(vol_fill(g_vol, D3DFMT_A8R8G8B8, 0, TRUE), "volume: LockBox of a box in the middle, managed");
        run(scene_vol, "volume: the box written after the first draw", 0);
        g_vbox = FALSE;
    }
    if (g_vol) IDirect3DVolumeTexture8_Release(g_vol);
    if (g_vol2) IDirect3DVolumeTexture8_Release(g_vol2);
    if (g_cube) IDirect3DCubeTexture8_Release(g_cube);
    if (g_ltex) IDirect3DTexture8_Release(g_ltex);
    g_cube = NULL;
    g_ltex = NULL;
    /* from system memory: all of it, then the dirty box only */
    g_vol2 = make_vol(D3DFMT_A8R8G8B8, 16, 8, 8, 4, D3DPOOL_SYSTEMMEM, TRUE);
    g_vol = make_vol(D3DFMT_A8R8G8B8, 16, 8, 8, 4, D3DPOOL_DEFAULT, FALSE);
    check(g_vol && g_vol2, "volume: one in system memory, one in the default pool");
    if (g_vol && g_vol2) {
        HRESULT hr = IDirect3DDevice8_UpdateTexture(g_dev, (IDirect3DBaseTexture8 *)g_vol2, (IDirect3DBaseTexture8 *)g_vol);
        check(SUCCEEDED(hr), "volume: UpdateTexture (%08lx)", hr);
        for (g_vl = 0; g_vl < 4; g_vl++) {
            wsprintfA(name, "volume: UpdateTexture, level %u", g_vl);
            run(scene_vol, name, 0);
        }
        g_vl = 0;
        g_vbox = TRUE;
        check(vol_fill(g_vol2, D3DFMT_A8R8G8B8, 0, TRUE), "volume: LockBox of a box, system memory");
        hr = IDirect3DDevice8_UpdateTexture(g_dev, (IDirect3DBaseTexture8 *)g_vol2, (IDirect3DBaseTexture8 *)g_vol);
        check(SUCCEEDED(hr), "volume: UpdateTexture of the box (%08lx)", hr);
        run(scene_vol, "volume: UpdateTexture of the box", 0);
        g_vbox = FALSE;
    }
    if (g_vol) IDirect3DVolumeTexture8_Release(g_vol);
    if (g_vol2) IDirect3DVolumeTexture8_Release(g_vol2);
    g_vol = g_vol2 = NULL;
    /* the only volumes whose locks reach the driver */
    if (c.Caps2 & D3DCAPS2_DYNAMICTEXTURES) {
        HRESULT hr = IDirect3DDevice8_CreateVolumeTexture(g_dev, 16, 8, 8, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                                          &g_vol);
        g_vw = 16; g_vh = g_vd = 8; g_vf = D3DFMT_A8R8G8B8; g_vl = 0;
        check(SUCCEEDED(hr) && vol_fill(g_vol, g_vf, 0, FALSE), "volume: a dynamic one made and filled (%08lx)", hr);
        if (g_vol) {
            run(scene_vol, "volume: dynamic", 0);
            g_vbox = TRUE;
            check(vol_fill(g_vol, g_vf, 0, TRUE), "volume: LockBox of a box, dynamic");
            run(scene_vol, "volume: dynamic, the box written", 0);
            g_vbox = FALSE;
            IDirect3DVolumeTexture8_Release(g_vol);
            g_vol = NULL;
        }
    }
    volume_budget();
}

/* ------------------------------------------------------------ runner */

typedef void (*SCENE)(void);

/* D3DRS_ZBIAS (D3DPRASTERCAPS_ZBIAS): with ZFUNC LESS, a rectangle drawn
 * over a red one at the same depth shows only with a bias; one drawn
 * behind by j steps shows while the bias is larger. One ZBIAS step is
 * meant to be one step of the application's Z format (hal32 draw.c
 * emit_rs: 2^-16 on D16, 2^-24 on a 32-bit format, for depths in
 * [0.5, 1)), so the sweeps' boundaries lie at j = 8 of steps an eighth of
 * the bias; j 7..9 are not judged, the boundary found is printed
 * ("info: ZBIAS ..."). Rows of 12 pixels:
 *   0  coplanar at 0.5:  ZBIAS 0 (red stays), 1, 4, 16 (green)
 *   1  coplanar at 0.9;  2  coplanar at 0.25 (the unit is half there)
 *   3  ZBIAS 1 at 0.5, green behind by j * 2^-19, j = 1..16
 *   4  ZBIAS 1 at 0.9, the same;  5  ZBIAS 16 at 0.5, by j * 2^-15
 *   6  a decal on a plane tilted from 0.3 to 0.9 across, its own
 *      vertices on the plane, ZBIAS 1: green throughout
 * then on a D24S8 buffer (g_z24): 7  coplanar ZBIAS 1 at 0.5;
 *   8  ZBIAS 16 at 0.5, behind by j * 2^-23 */
#define ZB_RED 0x00FF0000
#define ZB_GREEN 0x0000FF00
static IDirect3DSurface8 *g_z24;

static void zb_rect(int x0, int y0, int x1, int y1, float z, DWORD bias, DWORD c)
{
    TLV v[6];
    int k;
    rect_list(v, x0, y0, x1, y1, c);
    for (k = 0; k < 6; k++) v[k].z = z;
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZBIAS, bias);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
}

static int zb_y(int row) { return 2 + row * 14; }

static void zb_coplanar(int row, float z)
{
    static const DWORD bias[4] = { 0, 1, 4, 16 };
    int y = zb_y(row), i;
    zb_rect(8, y, 120, y + 12, z, 0, ZB_RED);
    for (i = 0; i < 4; i++) {
        zb_rect(8 + 28 * i, y, 36 + 28 * i, y + 12, z, bias[i], ZB_GREEN);
        want_rect(8 + 28 * i, y, 36 + 28 * i, y + 12, bias[i] ? ZB_GREEN : ZB_RED);
    }
}

static void zb_sweep(int row, float z, DWORD bias, float step)
{
    int y = zb_y(row), j, x;
    zb_rect(8, y, 120, y + 12, z, 0, ZB_RED);
    for (j = 1; j <= 16; j++) {
        x = 8 + 7 * (j - 1);
        zb_rect(x, y, x + 7, y + 12, z + step * (float)j, bias, ZB_GREEN);
        want_rect(x, y, x + 7, y + 12, j <= 6 ? ZB_GREEN : ZB_RED);
        if (j >= 7 && j <= 9) {
            int yy, xx;
            for (yy = y; yy < y + 12; yy++)
                for (xx = x; xx < x + 7; xx++) anyok[yy][xx] = 1;
        }
    }
}

static void scene_zbias(void)
{
    TLV v[6];
    int y = zb_y(6), k;
    float x0 = 8.0f, x1 = 120.0f, d0 = 20.0f, d1 = 108.0f;
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZWRITEENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZFUNC, D3DCMP_LESS);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    want_fill(0x00202020);
    zb_coplanar(0, 0.5f);
    zb_coplanar(1, 0.9f);
    zb_coplanar(2, 0.25f);
    zb_sweep(3, 0.5f, 1, 1.0f / 524288.0f);
    zb_sweep(4, 0.9f, 1, 1.0f / 524288.0f);
    zb_sweep(5, 0.5f, 16, 1.0f / 32768.0f);
    /* the tilted plane z = 0.3 + 0.6 (x - 8) / 112 */
    rect_list(v, 8, y, 120, y + 12, ZB_RED);
    for (k = 0; k < 6; k++) v[k].z = 0.3f + 0.6f * (v[k].x - x0) / (x1 - x0);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZBIAS, 0);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    rect_list(v, (int)d0, y, (int)d1, y + 12, ZB_GREEN);
    for (k = 0; k < 6; k++) v[k].z = 0.3f + 0.6f * (v[k].x - x0) / (x1 - x0);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZBIAS, 1);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    want_rect(8, y, 120, y + 12, ZB_RED);
    want_rect(20, y, 108, y + 12, ZB_GREEN);
    /* a 32-bit Z format: one step is 2^-24 */
    if (g_z24 && SUCCEEDED(IDirect3DDevice8_SetRenderTarget(g_dev, g_rt, g_z24))) {
        IDirect3DDevice8_Clear(g_dev, 0, NULL, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
        y = zb_y(7);
        zb_rect(8, y, 120, y + 12, 0.5f, 0, ZB_RED);
        zb_rect(8, y, 64, y + 12, 0.5f, 0, ZB_GREEN);
        zb_rect(64, y, 120, y + 12, 0.5f, 1, ZB_GREEN);
        want_rect(8, y, 64, y + 12, ZB_RED);
        want_rect(64, y, 120, y + 12, ZB_GREEN);
        zb_sweep(8, 0.5f, 16, 1.0f / 8388608.0f);
        IDirect3DDevice8_SetRenderTarget(g_dev, g_rt, g_z);
    }
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZBIAS, 0);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZENABLE, FALSE);
}

/* the sweeps' boundaries: the last green column of each, as the bias's
 * offset in eighths of the bias the format's step makes (8 = exact) */
static void zbias_report(void)
{
    static const struct { int row; const char *what; } r[4] = {
        { 3, "ZBIAS 1 at 0.5 on D16" }, { 4, "ZBIAS 1 at 0.9 on D16" }, { 5, "ZBIAS 16 at 0.5 on D16" },
        { 8, "ZBIAS 16 at 0.5 on D24S8" } };
    D3DLOCKED_RECT lr;
    int i, j;
    if (FAILED(IDirect3DSurface8_LockRect(g_rt, &lr, NULL, D3DLOCK_READONLY))) return;
    for (i = 0; i < 4; i++) {
        int y = zb_y(r[i].row) + 6, last = 0;
        if (r[i].row == 8 && !g_z24) continue;
        for (j = 1; j <= 16; j++) {
            int x = 8 + 7 * (j - 1) + 3;
            const BYTE *p = (const BYTE *)lr.pBits + y * lr.Pitch + x * (g_bpp / 8);
            DWORD got = widen(g_bpp == 16 ? *(const WORD *)p : *(const DWORD *)p);
            if (chan_diff(got, ZB_GREEN) < 64) last = j;
        }
        say("info: %s: green up to %d of 16 eighths behind (the offset is %d to %d eighths of one Z step a "
            "ZBIAS unit; 8 = one step)", r[i].what, last, last, last + 1);
    }
    IDirect3DSurface8_UnlockRect(g_rt);
}

static void run(SCENE s, const char *name, int tol)
{
    void (*after)(void) = g_after;
    g_after = NULL;
    g_nbox = 0;
    base_state();
    clear(0x00202020);
    if (!begin()) {
        check(FALSE, "%s: BeginScene failed", name);
        return;
    }
    s();
    end();
    compare(name, tol);
    if (g_nbox) box_report(name);
    if (after) after();
}

static void s_blendop(void) { scene_blendop(g_arg); }
static void s_colorwrite(void) { scene_colorwrite(g_arg); }
static void s_tnl(void) { scene_tnl(g_arg != 0); }
static void s_three_up(void) { scene_up(); want_three(); }
static void s_three_iup(void) { scene_indexed_up(); want_three(); }
static BOOL g_ok;
static void s_three_vb(void) { g_ok = scene_vb(); want_three(); }
static void s_three_ib(void) { g_ok = scene_indexed(g_arg != 0); want_three(); }
static IDirect3DTexture8 *g_tex;
static void s_mag_point(void) { scene_mag_point(g_tex); }
static void s_mip(void) { scene_mip(g_tex, g_arg); }
static void s_bigindex(void) { g_ok = scene_bigindex(); }
static void s_decl_streams(void) { g_ok = scene_decl_streams(g_arg); }
static void s_decl_tc(void) { g_ok = scene_decl_tc(g_arg); }
static void s_decl_light(void) { g_ok = scene_decl_light(); }
static void s_projbump(void) { g_ok = scene_projbump(g_arg); }

static BOOL g_only_p8;                  /* below */
static void caps_and_formats(D3DDISPLAYMODE *dm)
{
    D3DCAPS8 c;
    static const struct { D3DFORMAT f; DWORD usage; D3DRESOURCETYPE rt; const char *name; BOOL want; } fm[] = {
        { D3DFMT_A8R8G8B8, 0, D3DRTYPE_TEXTURE, "A8R8G8B8 texture", TRUE },
        { D3DFMT_X8R8G8B8, 0, D3DRTYPE_TEXTURE, "X8R8G8B8 texture", TRUE },
        { D3DFMT_R5G6B5, 0, D3DRTYPE_TEXTURE, "R5G6B5 texture", TRUE },
        { D3DFMT_A1R5G5B5, 0, D3DRTYPE_TEXTURE, "A1R5G5B5 texture", TRUE },
        { D3DFMT_A4R4G4B4, 0, D3DRTYPE_TEXTURE, "A4R4G4B4 texture", TRUE },
        { D3DFMT_DXT1, 0, D3DRTYPE_TEXTURE, "DXT1 texture", TRUE },
        { D3DFMT_DXT5, 0, D3DRTYPE_TEXTURE, "DXT5 texture", TRUE },
        { D3DFMT_V8U8, 0, D3DRTYPE_TEXTURE, "V8U8 texture", TRUE },
        { D3DFMT_L6V5U5, 0, D3DRTYPE_TEXTURE, "L6V5U5 texture (an X8L8V8U8 copy in the HAL)", TRUE },
        { D3DFMT_Q8W8V8U8, 0, D3DRTYPE_TEXTURE, "Q8W8V8U8 texture (phase 6, D3DFORMAT 63 as FOURCC)", TRUE },
        { D3DFMT_A8R8G8B8, 0, D3DRTYPE_CUBETEXTURE, "A8R8G8B8 cube texture", TRUE },
        { D3DFMT_D16, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE, "D16 depth", TRUE },
        { D3DFMT_D24S8, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE, "D24S8 depth", TRUE },
        { D3DFMT_D24X8, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE, "D24X8 depth", TRUE },
        { D3DFMT_L8, 0, D3DRTYPE_TEXTURE, "L8 texture (not offered)", FALSE },
        { D3DFMT_A8R8G8B8, 0, D3DRTYPE_VOLUMETEXTURE, "A8R8G8B8 volume texture", TRUE },
        { D3DFMT_P8, 0, D3DRTYPE_TEXTURE, "P8 texture (only with PalTextures 2)", FALSE },
    };
    UINT i;
    HRESULT hr = IDirect3D8_GetDeviceCaps(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &c);
    check(SUCCEEDED(hr), "GetDeviceCaps(HAL) (%08lx)", hr);
    if (FAILED(hr)) return;
    say("caps: DevCaps %08lx, PrimitiveMiscCaps %08lx, RasterCaps %08lx, TextureCaps %08lx, TextureFilterCaps %08lx",
        c.DevCaps, c.PrimitiveMiscCaps, c.RasterCaps, c.TextureCaps, c.TextureFilterCaps);
    say("caps: MaxStreams %lu, MaxVertexIndex %lx, VS %lx, PS %lx, lights %lu, clip planes %lu, stages %lu",
        c.MaxStreams, c.MaxVertexIndex, c.VertexShaderVersion, c.PixelShaderVersion, c.MaxActiveLights,
        c.MaxUserClipPlanes, c.MaxTextureBlendStages);
    check(c.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT, "the HAL does transform and lighting");
    check(c.MaxStreams == 16, "MaxStreams %lu: 16 (declarations over streams, D7)", c.MaxStreams);
    /* T3: Win98 SE's DX8.1 runtime builds PresentationIntervals from
     * DDCAPS2_FLIPINTERVAL and DDCAPS2_FLIPNOVSYNC in the driver's
     * D3DCAPS8.Caps2 (d3d8.dll 0x410B12-0x410B32), which the HAL sets since
     * 2026-11-15; before, the runtime answered ONE only.
     * present_tests() measures each interval */
    check(c.PresentationIntervals == (D3DPRESENT_INTERVAL_IMMEDIATE | D3DPRESENT_INTERVAL_ONE | D3DPRESENT_INTERVAL_TWO |
                                      D3DPRESENT_INTERVAL_THREE | D3DPRESENT_INTERVAL_FOUR),
          "PresentationIntervals %08lx: IMMEDIATE and ONE..FOUR (8000000f)", c.PresentationIntervals);
    /* phase 6 (CLAUDE.md rule 1: these caps are backed by the shader
     * scenes below, shader_tests()) */
    check(c.VertexShaderVersion == D3DVS_VERSION(1, 1), "VertexShaderVersion %lx: 1.1", c.VertexShaderVersion);
    check(c.MaxVertexShaderConst >= 96, "MaxVertexShaderConst %lu: at least 96 (DX8 minimum)", c.MaxVertexShaderConst);
    check(c.PixelShaderVersion == D3DPS_VERSION(1, 4), "PixelShaderVersion %lx: 1.4", c.PixelShaderVersion);
    check(c.MaxPixelShaderValue == 8.0f, "MaxPixelShaderValue: 8.0 (is %s, float bits %lx)",
          c.MaxPixelShaderValue == 8.0f ? "8.0" : c.MaxPixelShaderValue == 1.0f ? "1.0" : "something else",
          ((const FW *)&c.MaxPixelShaderValue)->d);
    check((c.PrimitiveMiscCaps & (D3DPMISCCAPS_BLENDOP | D3DPMISCCAPS_COLORWRITEENABLE)) ==
          (D3DPMISCCAPS_BLENDOP | D3DPMISCCAPS_COLORWRITEENABLE), "BLENDOP and COLORWRITEENABLE caps");
    /* T9: backed by aniso_tests() */
    check(c.MaxAnisotropy == 16 && (c.RasterCaps & D3DPRASTERCAPS_ANISOTROPY) &&
          (c.TextureFilterCaps & (D3DPTFILTERCAPS_MINFANISOTROPIC | D3DPTFILTERCAPS_MAGFANISOTROPIC)) ==
          (D3DPTFILTERCAPS_MINFANISOTROPIC | D3DPTFILTERCAPS_MAGFANISOTROPIC),
          "anisotropic filtering caps: MaxAnisotropy %lu (16), RASTERCAPS_ANISOTROPY, MIN/MAGFANISOTROPIC",
          c.MaxAnisotropy);
    /* points: backed by point_tests() */
    check(c.MaxPointSize == 64.0f && (c.FVFCaps & D3DFVFCAPS_PSIZE), "point caps: MaxPointSize %ld (64), "
          "FVFCAPS_PSIZE %s", (long)c.MaxPointSize, (c.FVFCaps & D3DFVFCAPS_PSIZE) ? "yes" : "no");
    for (i = 0; i < sizeof fm / sizeof fm[0]; i++) {
        if (g_only_p8 && fm[i].f == D3DFMT_P8) continue;       /* p8_caps judges it */
        hr = IDirect3D8_CheckDeviceFormat(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, dm->Format, fm[i].usage, fm[i].rt,
                                          fm[i].f);
        check(SUCCEEDED(hr) == fm[i].want, "CheckDeviceFormat %s: %s (%08lx)", fm[i].name,
              SUCCEEDED(hr) ? "yes" : "no", hr);
    }
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }

typedef IDirect3D8 *(WINAPI *CREATE8)(UINT);

static void aniso_tests(void);
static BOOL g_only_aniso;               /* "d3d8test aniso": the device, then aniso_tests() only */
static BOOL g_only_limits;              /* "d3d8test limits": the device, then limit_tests() only */
static BOOL g_only_volume;              /* "d3d8test volume": the device, then volume_tests() only */
static BOOL g_only_textures;            /* "d3d8test textures": the device, then texture_tests() only */
static BOOL g_no_settings;              /* "d3d8test draw": the driver's settings are not changed */
static BOOL g_only_p8;                  /* "d3d8test p8" / "palprobe": the device, then p8_tests() only */

/* ------------------------------------------------------------ P8 */

/*
 * D3DFMT_P8 textures (docs/history/plans/paletted.md 4.3): the format's caps, Wine's
 * p8_texture_test as a scene (two 1x1 textures under palettes 0 and 1,
 * SetCurrentTexturePalette between the draws, a palette switch for the same
 * texture, the alpha palette blended), SetPaletteEntries with alpha entries
 * (test_set_palette), a managed 64x64 texture with a LockRect of a
 * sub-rectangle, UpdateTexture from a SYSTEMMEM P8 texture into a DEFAULT
 * one (a TEXBLT of 8-bit rows), a mip chain of one index a level, and a
 * state block that records SetCurrentTexturePalette. `d3d8test p8` runs
 * them; `d3d8test palprobe` makes the same calls with every step said and
 * nothing judged (plan step S1).
 */
static BOOL p8_probe;

static void p8_step(const char *fmt, ...)
{
    char buf[300];
    va_list ap;
    if (!p8_probe) return;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    say("palprobe DX8: step: %s", buf);
}

static void p8_compare(const char *what, int tol)
{
    if (p8_probe) say("palprobe DX8: (not judged) %s", what);
    else compare(what, tol);
}

static PALETTEENTRY p8_pe(DWORD k, DWORD i)
{
    PALETTEENTRY e;
    e.peRed = (BYTE)(i + k * 85);
    e.peGreen = (BYTE)(i * 7 + k * 50 + 3);
    e.peBlue = (BYTE)(255 - i + k * 30);
    e.peFlags = 0xFF;                   /* D3D8: peFlags is the alpha */
    return e;
}
static DWORD p8_rgb(DWORD k, DWORD i) { PALETTEENTRY e = p8_pe(k, i); return (DWORD)e.peRed << 16 | (DWORD)e.peGreen << 8 | e.peBlue; }

static HRESULT p8_palette(UINT n, DWORD k)
{
    PALETTEENTRY pe[256];
    DWORD i;
    HRESULT hr;
    for (i = 0; i < 256; i++) pe[i] = p8_pe(k, i);
    hr = IDirect3DDevice8_SetPaletteEntries(g_dev, n, pe);
    p8_step("SetPaletteEntries(%u) set %lu: %08lx", n, k, hr);
    return hr;
}

static BYTE p8_pattern(UINT l, UINT x, UINT y) { (void)l; return (BYTE)(x * 5 + y * 67 + (x * y >> 4)); }
static BYTE p8_levels(UINT l, UINT x, UINT y) { (void)x; (void)y; return (BYTE)(10 + l * 20); }

static IDirect3DTexture8 *p8_tex(UINT w, UINT h, UINT levels, D3DPOOL pool, BYTE (*f)(UINT, UINT, UINT))
{
    IDirect3DTexture8 *t = NULL;
    UINT l, x, y;
    HRESULT hr = IDirect3DDevice8_CreateTexture(g_dev, w, h, levels, 0, D3DFMT_P8, pool, &t);
    p8_step("CreateTexture P8 %ux%u, %u levels, pool %u: %08lx", w, h, levels, (UINT)pool, hr);
    if (FAILED(hr)) {
        check(FALSE, "P8: CreateTexture %ux%u, %u levels, pool %u (%08lx)", w, h, levels, (UINT)pool, hr);
        return NULL;
    }
    if (!f || pool == D3DPOOL_DEFAULT) return t;
    for (l = 0; l < levels; l++) {
        D3DLOCKED_RECT lr;
        UINT lw = w >> l ? w >> l : 1, lh = h >> l ? h >> l : 1;
        if (FAILED(IDirect3DTexture8_LockRect(t, l, &lr, NULL, 0))) continue;
        for (y = 0; y < lh; y++)
            for (x = 0; x < lw; x++) ((BYTE *)lr.pBits)[y * lr.Pitch + x] = f(l, x, y);
        IDirect3DTexture8_UnlockRect(t, l);
    }
    return t;
}

/* the texture at (x, y), w x h pixels, texel centres on pixel centres */
static void p8_quad(int x, int y, int w, int h)
{
    TTLV v[4];
    float x0 = (float)x - 0.5f, y0 = (float)y - 0.5f, x1 = (float)(x + w) - 0.5f, y1 = (float)(y + h) - 0.5f;
    v[0] = ttv(x0, y0, 0, 0); v[1] = ttv(x1, y0, 1, 0); v[2] = ttv(x0, y1, 0, 1); v[3] = ttv(x1, y1, 1, 1);
    IDirect3DDevice8_SetVertexShader(g_dev, TTLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(TTLV));
}

static void p8_stage(IDirect3DTexture8 *t, DWORD mip)
{
    tex_stage(t, D3DTEXF_POINT, D3DTEXF_POINT, mip);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
}

static void p8_want_pattern(int x0, int y0, int w, int h, DWORD k, BYTE (*f)(UINT, UINT, UINT))
{
    int x, y;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) want[y0 + y][x0 + x] = p8_rgb(k, f(0, x, y));
}

static void p8_caps(void)
{
    D3DCAPS8 c;
    static const struct { D3DFORMAT f; DWORD usage; D3DRESOURCETYPE rt; const char *name; BOOL want; } fm[] = {
        { D3DFMT_P8, 0, D3DRTYPE_TEXTURE, "P8 texture", TRUE },
        { D3DFMT_P8, 0, D3DRTYPE_CUBETEXTURE, "P8 cube texture (not offered)", FALSE },
        { D3DFMT_P8, 0, D3DRTYPE_VOLUMETEXTURE, "P8 volume texture (not offered)", FALSE },
        { D3DFMT_P8, D3DUSAGE_RENDERTARGET, D3DRTYPE_TEXTURE, "P8 render target texture (not offered)", FALSE },
        { D3DFMT_A8P8, 0, D3DRTYPE_TEXTURE, "A8P8 texture (not offered)", FALSE },
    };
    UINT i;
    HRESULT hr;
    for (i = 0; i < sizeof fm / sizeof fm[0]; i++) {
        hr = IDirect3D8_CheckDeviceFormat(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, g_adapter_fmt, fm[i].usage, fm[i].rt,
                                          fm[i].f);
        if (p8_probe) say("palprobe DX8: CheckDeviceFormat %s: %08lx", fm[i].name, hr);
        else check(SUCCEEDED(hr) == fm[i].want, "P8: CheckDeviceFormat %s: %s (%08lx)", fm[i].name,
                   SUCCEEDED(hr) ? "yes" : "no", hr);
    }
    hr = IDirect3DDevice8_GetDeviceCaps(g_dev, &c);
    if (p8_probe) say("palprobe DX8: TextureCaps %08lx", c.TextureCaps);
    else check(SUCCEEDED(hr) && (c.TextureCaps & D3DPTEXTURECAPS_ALPHAPALETTE), "P8: D3DPTEXTURECAPS_ALPHAPALETTE "
               "(TextureCaps %08lx)", c.TextureCaps);
}

/* Wine's p8_texture_test as a scene: texture A index 1, texture B index 2,
 * A under palette 0 at the left, B under palette 1 at the right, then A
 * under palette 1 below; with SetPaletteEntries(0) changed between two draws
 * of A in the same scene */
static IDirect3DTexture8 *p8_a, *p8_b;
static BYTE p8_one(UINT l, UINT x, UINT y) { (void)l; (void)x; (void)y; return 1; }
static BYTE p8_two(UINT l, UINT x, UINT y) { (void)l; (void)x; (void)y; return 2; }
static void s_p8_palettes(void)
{
    HRESULT hr;
    p8_palette(0, 0);
    p8_palette(1, 1);
    p8_stage(p8_a, D3DTEXF_NONE);
    hr = IDirect3DDevice8_SetCurrentTexturePalette(g_dev, 0);
    p8_step("SetCurrentTexturePalette(0): %08lx; draw A left", hr);
    tex_quad(0, 0, 32, 32);
    hr = IDirect3DDevice8_SetCurrentTexturePalette(g_dev, 1);
    p8_step("SetCurrentTexturePalette(1): %08lx; draw B right", hr);
    p8_stage(p8_b, D3DTEXF_NONE);
    tex_quad(64, 0, 96, 32);
    p8_step("draw A below, palette 1 still current");
    p8_stage(p8_a, D3DTEXF_NONE);
    tex_quad(0, 64, 32, 96);
    IDirect3DDevice8_SetCurrentTexturePalette(g_dev, 0);
    p8_step("palette 0: draw A, SetPaletteEntries(0) set 2, draw A again");
    tex_quad(32, 64, 48, 96);
    p8_palette(0, 2);
    tex_quad(48, 64, 64, 96);
    want_fill(0x00202020);
    want_rect(0, 0, 32, 32, p8_rgb(0, 1));
    want_rect(64, 0, 96, 32, p8_rgb(1, 2));
    want_rect(0, 64, 32, 96, p8_rgb(1, 1));
    want_rect(32, 64, 48, 96, p8_rgb(0, 1));
    want_rect(48, 64, 64, 96, p8_rgb(2, 1));
}

/* the alpha palette: entry 1 with alpha 0x80, blended over the background */
static void s_p8_alpha(void)
{
    PALETTEENTRY pe[256];
    DWORD i, k, c, r = 0;
    HRESULT hr;
    for (i = 0; i < 256; i++) pe[i] = p8_pe(0, i);
    pe[1].peFlags = 0x80;
    hr = IDirect3DDevice8_SetPaletteEntries(g_dev, 3, pe);
    p8_step("SetPaletteEntries(3) with alpha 0x80 at entry 1: %08lx", hr);
    if (!p8_probe) check(SUCCEEDED(hr), "P8: SetPaletteEntries with an alpha entry, ALPHAPALETTE set (%08lx)", hr);
    IDirect3DDevice8_SetCurrentTexturePalette(g_dev, 3);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHABLENDENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    p8_stage(p8_a, D3DTEXF_NONE);
    tex_quad(0, 0, 32, 32);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice8_SetCurrentTexturePalette(g_dev, 0);
    want_fill(0x00202020);
    c = p8_rgb(0, 1);
    for (k = 0; k < 24; k += 8) r |= ((((c >> k) & 0xFF) * 0x80 + 0x20 * 0x7F + 127) / 255) << k;
    want_rect(0, 0, 32, 32, r);
}

static IDirect3DTexture8 *p8_t;
static void s_p8_managed(void)
{
    D3DLOCKED_RECT lr;
    RECT r;
    int x, y;
    p8_palette(0, 0);
    IDirect3DDevice8_SetCurrentTexturePalette(g_dev, 0);
    p8_stage(p8_t, D3DTEXF_NONE);
    p8_quad(0, 0, 64, 64);
    SetRect(&r, 16, 8, 40, 24);
    if (SUCCEEDED(IDirect3DTexture8_LockRect(p8_t, 0, &lr, &r, 0))) {
        for (y = 0; y < 16; y++)
            for (x = 0; x < 24; x++) ((BYTE *)lr.pBits)[y * lr.Pitch + x] = (BYTE)(p8_pattern(0, 16 + x, 8 + y) + 100);
        IDirect3DTexture8_UnlockRect(p8_t, 0);
        p8_step("LockRect 16,8-40,24 of the managed texture, new indices");
    }
    p8_quad(64, 0, 64, 64);
    want_fill(0x00202020);
    p8_want_pattern(0, 0, 64, 64, 0, p8_pattern);
    p8_want_pattern(64, 0, 64, 64, 0, p8_pattern);
    for (y = 8; y < 24; y++)
        for (x = 16; x < 40; x++) want[y][64 + x] = p8_rgb(0, (BYTE)(p8_pattern(0, x, y) + 100));
}

static void s_p8_update(void)
{
    IDirect3DTexture8 *src = p8_tex(64, 64, 1, D3DPOOL_SYSTEMMEM, NULL), *dst = p8_tex(64, 64, 1, D3DPOOL_DEFAULT, NULL);
    D3DLOCKED_RECT lr;
    HRESULT hr = E_FAIL;
    int x, y;
    want_fill(0x00202020);
    if (src && dst && SUCCEEDED(IDirect3DTexture8_LockRect(src, 0, &lr, NULL, 0))) {
        for (y = 0; y < 64; y++)
            for (x = 0; x < 64; x++) ((BYTE *)lr.pBits)[y * lr.Pitch + x] = p8_pattern(0, x, y);
        IDirect3DTexture8_UnlockRect(src, 0);
        hr = IDirect3DDevice8_UpdateTexture(g_dev, (IDirect3DBaseTexture8 *)src, (IDirect3DBaseTexture8 *)dst);
        p8_step("UpdateTexture SYSTEMMEM -> DEFAULT: %08lx", hr);
        if (!p8_probe) check(SUCCEEDED(hr), "P8: UpdateTexture from a SYSTEMMEM P8 texture (%08lx)", hr);
        p8_palette(1, 1);
        IDirect3DDevice8_SetCurrentTexturePalette(g_dev, 1);
        p8_stage(dst, D3DTEXF_NONE);
        p8_quad(0, 0, 64, 64);
        p8_want_pattern(0, 0, 64, 64, 1, p8_pattern);
        IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
    }
    if (src) IDirect3DTexture8_Release(src);
    if (dst) IDirect3DTexture8_Release(dst);
}

static const int p8_lx[7] = { 0, 64, 96, 112, 120, 124, 126 };
static void s_p8_mip(void)
{
    IDirect3DTexture8 *t = p8_tex(64, 64, 7, D3DPOOL_MANAGED, p8_levels);
    int l;
    want_fill(0x00202020);
    if (!t) return;
    p8_palette(0, 0);
    IDirect3DDevice8_SetCurrentTexturePalette(g_dev, 0);
    p8_stage(t, D3DTEXF_POINT);
    for (l = 0; l < 7; l++) {
        p8_quad(p8_lx[l], 0, 64 >> l, 64 >> l);
        want_rect(p8_lx[l], 0, p8_lx[l] + (64 >> l), 64 >> l, p8_rgb(0, p8_levels(l, 0, 0)));
    }
    p8_palette(0, 1);
    for (l = 0; l < 7; l++) {
        p8_quad(p8_lx[l], 64, 64 >> l, 64 >> l);
        want_rect(p8_lx[l], 64, p8_lx[l] + (64 >> l), 64 + (64 >> l), p8_rgb(1, p8_levels(l, 0, 0)));
    }
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
    IDirect3DTexture8_Release(t);
}

static void s_p8_stateblock(void)
{
    DWORD h = 0;
    HRESULT hr;
    p8_palette(0, 0);
    p8_palette(1, 1);
    IDirect3DDevice8_BeginStateBlock(g_dev);
    IDirect3DDevice8_SetCurrentTexturePalette(g_dev, 1);
    hr = IDirect3DDevice8_EndStateBlock(g_dev, &h);
    p8_step("state block recording SetCurrentTexturePalette(1): %08lx, handle %lx", hr, h);
    IDirect3DDevice8_SetCurrentTexturePalette(g_dev, 0);
    p8_stage(p8_a, D3DTEXF_NONE);
    tex_quad(0, 0, 32, 32);
    if (SUCCEEDED(hr)) {
        hr = IDirect3DDevice8_ApplyStateBlock(g_dev, h);
        p8_step("ApplyStateBlock: %08lx; draw A", hr);
        tex_quad(64, 0, 96, 32);
        IDirect3DDevice8_DeleteStateBlock(g_dev, h);
    }
    IDirect3DDevice8_SetCurrentTexturePalette(g_dev, 0);
    want_fill(0x00202020);
    want_rect(0, 0, 32, 32, p8_rgb(0, 1));
    want_rect(64, 0, 96, 32, p8_rgb(1, 1));
}

/* run() with P8 notes in the probe */
static void p8_run(SCENE s, const char *name)
{
    base_state();
    clear(0x00202020);
    if (!begin()) {
        check(FALSE, "%s: BeginScene failed", name);
        return;
    }
    s();
    end();
    p8_compare(name, 0);
}

/* a palette for each of 3000 textures, as Grand Theft Auto III makes
 * them: each texture is one texel of index 1 and drawn as one pixel. In
 * order with the palettes set, then in reverse with none set again */
static BOOL p8_many_set;
static void s_p8_many(void)
{
    PALETTEENTRY pe[256];
    UINT k;
    for (k = 0; k < g_tm_n; k++) {
        UINT i = p8_many_set ? k : g_tm_n - 1 - k;
        DWORD c = tm_col(i);
        int x = (int)(i % W), y = (int)(i / W);
        if (p8_many_set) {
            FillMemory(pe, sizeof pe, 0xFF);
            pe[1].peRed = (BYTE)(c >> 16); pe[1].peGreen = (BYTE)(c >> 8); pe[1].peBlue = (BYTE)c;
            IDirect3DDevice8_SetPaletteEntries(g_dev, 100 + i, pe);
        }
        IDirect3DDevice8_SetCurrentTexturePalette(g_dev, 100 + i);
        p8_stage(g_tm[i], D3DTEXF_NONE);
        p8_quad(x, y, 1, 1);
        want_rect(x, y, x + 1, y + 1, c & 0xFFFFFF);
    }
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
}

static void p8_many(void)
{
    for (g_tm_n = 0; g_tm_n < TM_N; g_tm_n++)
        if (!(g_tm[g_tm_n] = p8_tex(1, 1, 1, D3DPOOL_MANAGED, p8_one))) break;
    check(g_tm_n == TM_N, "P8: %u textures made (%u asked)", g_tm_n, (UINT)TM_N);
    p8_many_set = TRUE;
    p8_run(s_p8_many, "P8: 3000 textures, each with its own palette");
    p8_many_set = FALSE;
    p8_run(s_p8_many, "P8: the 3000 again in reverse order");
    tm_release();
}

/* PalTextures 2 for the run: P8 for DX8 programs, which the driver does
 * not offer by itself (read at DriverInit, i.e. at Direct3DCreate8) */
static void p8_switch(BOOL on)
{
    static DWORD old;
    static BOOL had;
    DWORD v = 2, n = sizeof old, ty;
    HKEY k;
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, "Software\\W98NV50\\nv50", 0, NULL, 0, KEY_READ | KEY_WRITE, NULL, &k, NULL) !=
        ERROR_SUCCESS)
        return;
    if (on) had = RegQueryValueExA(k, "PalTextures", NULL, &ty, (BYTE *)&old, &n) == ERROR_SUCCESS;
    if (on || had) RegSetValueExA(k, "PalTextures", 0, REG_DWORD, (const BYTE *)(on ? &v : &old), sizeof v);
    else RegDeleteValueA(k, "PalTextures");
    RegCloseKey(k);
}

static void p8_tests(void)
{
    say("%s (D3DFMT_P8 textures, SetPaletteEntries, SetCurrentTexturePalette)", p8_probe ? "palprobe" : "p8");
    p8_caps();
    p8_a = p8_tex(1, 1, 1, D3DPOOL_MANAGED, p8_one);
    p8_b = p8_tex(1, 1, 1, D3DPOOL_MANAGED, p8_two);
    if (p8_a && p8_b) {
        p8_run(s_p8_palettes, "P8: two 1x1 textures under palettes 0 and 1, a palette switch and a change between draws");
        p8_run(s_p8_alpha, "P8: the alpha palette, alpha 0x80 blended");
        p8_run(s_p8_stateblock, "P8: a state block recording SetCurrentTexturePalette");
    }
    p8_t = p8_tex(64, 64, 1, D3DPOOL_MANAGED, p8_pattern);
    if (p8_t) {
        p8_run(s_p8_managed, "P8: a managed 64x64 texture, then a LockRect of a sub-rectangle");
        IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
        IDirect3DTexture8_Release(p8_t);
        p8_t = NULL;
    }
    p8_run(s_p8_update, "P8: UpdateTexture from a SYSTEMMEM P8 texture (TEXBLT of 8-bit rows)");
    p8_run(s_p8_mip, "P8: a mip chain of one index a level, each drawn at its size, then a palette change");
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
    if (p8_a) IDirect3DTexture8_Release(p8_a);
    if (p8_b) IDirect3DTexture8_Release(p8_b);
    p8_a = p8_b = NULL;
    p8_many();
}

static void tests(void)
{
    WNDCLASSA wc;
    HWND hwnd;
    HMODULE lib = LoadLibraryA("d3d8.dll");
    CREATE8 create = lib ? (CREATE8)(void *)GetProcAddress(lib, "Direct3DCreate8") : NULL;
    D3DDISPLAYMODE dm;
    D3DPRESENT_PARAMETERS pp;
    HRESULT hr;
    static const DWORD ops[5] = { D3DBLENDOP_ADD, D3DBLENDOP_SUBTRACT, D3DBLENDOP_REVSUBTRACT, D3DBLENDOP_MIN,
                                  D3DBLENDOP_MAX };
    static const char *opn[5] = { "ADD", "SUBTRACT", "REVSUBTRACT", "MIN", "MAX" };
    static const DWORD masks[3] = { D3DCOLORWRITEENABLE_RED, D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE, 0 };
    char name[64];
    int i;

    if (!create || !(g_d3d = create(D3D_SDK_VERSION))) {
        check(FALSE, "Direct3DCreate8 (d3d8.dll %s)", lib ? "loaded" : "missing");
        return;
    }
    {
        /* what an application reads to name the card (DirectDraw's device
         * identifier: the INF's model name, drv16/nv50.inf); a line, not a check */
        D3DADAPTER_IDENTIFIER8 id;
        ZeroMemory(&id, sizeof id);
        if (SUCCEEDED(IDirect3D8_GetAdapterIdentifier(g_d3d, D3DADAPTER_DEFAULT, D3DENUM_NO_WHQL_LEVEL, &id)))
            say("adapter \"%s\", driver %s %lu.%lu.%lu.%lu, PCI %04lx:%04lx", id.Description, id.Driver,
                (DWORD)HIWORD(id.DriverVersion.HighPart), (DWORD)LOWORD(id.DriverVersion.HighPart),
                (DWORD)HIWORD(id.DriverVersion.LowPart), (DWORD)LOWORD(id.DriverVersion.LowPart), id.VendorId,
                id.DeviceId);
        else
            say("adapter: GetAdapterIdentifier failed");
    }
    hr = IDirect3D8_GetAdapterDisplayMode(g_d3d, D3DADAPTER_DEFAULT, &dm);
    check(SUCCEEDED(hr), "desktop %lux%lu, format %lu", dm.Width, dm.Height, (DWORD)dm.Format);
    if (FAILED(hr)) return;
    g_adapter_fmt = dm.Format;
    caps_and_formats(&dm);

    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "d3d8test";
    RegisterClassA(&wc);
    hwnd = CreateWindowExA(0, "d3d8test", "d3d8test", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL, wc.hInstance,
                           NULL);
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_COPY;
    pp.BackBufferFormat = dm.Format;
    pp.BackBufferWidth = W;
    pp.BackBufferHeight = H;
    pp.hDeviceWindow = hwnd;
    hr = IDirect3D8_CreateDevice(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                 &pp, &g_dev);
    check(SUCCEEDED(hr), "CreateDevice HAL, hardware vertex processing (%08lx)", hr);
    if (FAILED(hr)) return;
    g_fmt = dm.Format;
    g_bpp = (dm.Format == D3DFMT_R5G6B5) ? 16 : 32;
    hr = IDirect3DDevice8_CreateRenderTarget(g_dev, W, H, g_fmt, D3DMULTISAMPLE_NONE, TRUE, &g_rt);
    check(SUCCEEDED(hr), "lockable render target (%08lx)", hr);
    if (SUCCEEDED(hr)) {
        hr = IDirect3DDevice8_CreateDepthStencilSurface(g_dev, W, H, D3DFMT_D16, D3DMULTISAMPLE_NONE, &g_z);
        check(SUCCEEDED(hr), "D16 depth buffer (%08lx)", hr);
    }
    if (SUCCEEDED(hr)) {
        hr = IDirect3DDevice8_SetRenderTarget(g_dev, g_rt, g_z);
        check(SUCCEEDED(hr), "SetRenderTarget (%08lx)", hr);
    }
    if (FAILED(hr)) goto out;

    base_state();
    clear(0x00336699);
    compare("Clear", 0);
    if (g_only_aniso) {
        aniso_tests();
        goto out;
    }
    if (g_only_limits) {
        limit_tests();
        goto out;
    }
    if (g_only_volume) {
        volume_tests();
        goto out;
    }
    if (g_only_textures) {
        texture_tests();
        goto out;
    }
    if (g_only_p8) {
        p8_tests();
        goto out;
    }
    run(s_three_up, "DrawPrimitiveUP: list, strip, fan (SETSTREAMSOURCEUM)", 0);
    run(s_three_vb, "DrawPrimitive from a vertex buffer at StartVertex 3, 11, 20", 0);
    check(g_ok, "vertex buffer created");
    g_arg = 0;
    run(s_three_ib, "DrawIndexedPrimitive, 16-bit indices, BaseVertexIndex 5, MinIndex 0/4/8", 0);
    check(g_ok, "16-bit index buffer created");
    g_arg = 1;
    run(s_three_ib, "DrawIndexedPrimitive, 32-bit indices", 0);
    check(g_ok, "32-bit index buffer created");
    run(s_three_iup, "DrawIndexedPrimitiveUP, MinIndex 2", 0);
    g_guard_mem = (BYTE *)VirtualAlloc(NULL, 3 * 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    g_after = guard_free;
    run(scene_up_guard, "DrawPrimitiveUP: 204 vertices ending at a PAGE_NOACCESS page, stride 20 under a 28-byte FVF",
        0);
    run(scene_points_lines, "points, lines, a line strip", 0);
    run(scene_depth, "depth test LESS on D16", 0);
    run(scene_depth_clamp, "XYZRHW depths beyond MaxZ drawn at 1.0, XYZ ones clipped (Wine depth_clamp_test)", 0);
    run(scene_vp_clear, "Clear in each half's viewport after drawing in the other half (Cull's two views)", 0);
    {
        D3DCAPS8 zc;
        HRESULT hz = IDirect3DDevice8_CreateDepthStencilSurface(g_dev, W, H, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, &g_z24);
        if (FAILED(hz)) { g_z24 = NULL; say("info: no D24S8 depth buffer (%08lx): ZBIAS rows 7-8 not drawn", hz); }
        if (SUCCEEDED(IDirect3DDevice8_GetDeviceCaps(g_dev, &zc)))
            say("info: D3DPRASTERCAPS_ZBIAS %s", (zc.RasterCaps & D3DPRASTERCAPS_ZBIAS) ? "advertised" : "not advertised");
        g_after = zbias_report;
        run(scene_zbias, "ZBIAS: coplanar at 0.5, 0.9, 0.25; offsets on D16 and D24S8; a decal on a tilted plane", 0);
        if (g_z24) { IDirect3DSurface8_Release(g_z24); g_z24 = NULL; }
    }
    g_arg = 1;
    run(scene_light, "a directional light with index 1000", 2);
    g_arg = 0;
    run(scene_light, "light 1000 switched off: black", 0);
    run(s_bigindex, "32-bit indices 70000-70003, MinIndex 0, NumVertices 70004", 0);
    check(g_ok, "70004-vertex buffer and its index buffer created");
    g_arg = 0;
    run(s_tnl, "untransformed vertices: SetTransform world (translate * scale), view, projection", 1);
    g_arg = 1;
    run(s_tnl, "untransformed vertices: MultiplyTransform (scale, then by the translation)", 1);
    for (i = 0; i < 5; i++) {
        g_arg = ops[i];
        wsprintfA(name, "blend operation %s", opn[i]);
        run(s_blendop, name, 1);
    }
    for (i = 0; i < 3; i++) {
        g_arg = masks[i];
        wsprintfA(name, "COLORWRITEENABLE %lx", masks[i]);
        run(s_colorwrite, name, 0);
    }
    g_tex = make_tex(4, 4, 1, tx_checker);
    check(g_tex != NULL, "4x4 managed texture");
    if (g_tex) {
        run(s_mag_point, "magnify D3DTEXF_POINT", 0);
        base_state();
        mag_linear(g_tex);
        IDirect3DTexture8_Release(g_tex);
    }
    cube_tests();
    dxt_alpha_tests();
    run(scene_stateblock, "state blocks: record, apply, capture, CreateStateBlock(ALL)", 0);
    run(scene_sb_multiply, "MultiplyTransform while recording a state block: at once, not in the block", 1);
    g_ptex = make_tex(4, 4, 1, tx_cols);
    for (i = 0; i < 3; i++) {
        static const char *pn[3] = { "camera-space texgen, COUNT3 | PROJECTED", "the same behind BUMPENVMAP, bump 0",
                                     "the same behind BUMPENVMAP, du 64 x 0.25" };
        g_arg = (DWORD)i;
        run(s_projbump, pn[i], 0);
        check(g_ok, "%s: set up", pn[i]);
    }
    if (g_ptex) IDirect3DTexture8_Release(g_ptex);
    decl_probe();
    run(scene_decl_up, "declaration: position + D3DCOLOR, DrawPrimitiveUP", 1);
    for (i = 0; i < 4; i++) {
        static const char *dn[4] = { "streams 0 + 1, DrawPrimitive at 3", "streams 0 + 1, indexed, base 3",
                                     "streams 3 + 0, DrawPrimitive at 3", "streams 3 + 0, indexed, base 3" };
        g_arg = (DWORD)i;
        wsprintfA(name, "declaration: %s", dn[i]);
        run(s_decl_streams, name, 1);
        check(g_ok, "%s: buffers and declaration created", name);
    }
    g_dtex = make_tex(4, 4, 1, tx_checker);
    for (i = 0; i < 2; i++) {
        g_arg = (DWORD)i;
        run(s_decl_tc, i ? "declaration: TEXCOORD1 on stream 1, stage 0 reads set 1" : "declaration: TEXCOORD0 on stream 1, stride 16", 0);
        check(g_ok, "texture-coordinate scene %d set up", i);
    }
    if (g_dtex) IDirect3DTexture8_Release(g_dtex);
    run(s_decl_light, "declaration: normals on stream 1, lit", 2);
    check(g_ok, "lit declaration scene set up");
    g_tex = make_tex(64, 64, 3, tx_levels);
    check(g_tex != NULL, "64x64 texture, 3 levels");
    if (g_tex) {
        g_arg = D3DTEXF_NONE;
        run(s_mip, "minify, mip filter D3DTEXF_NONE: level 0", 0);
        g_arg = D3DTEXF_POINT;
        run(s_mip, "minify, mip filter D3DTEXF_POINT: level 1", 0);
        g_arg = D3DTEXF_LINEAR;
        run(s_mip, "minify, mip filter D3DTEXF_LINEAR at LOD 1: level 1", 2);
        base_state();
        mip_between(g_tex);
        IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
        IDirect3DTexture8_Release(g_tex);
    }
    limit_tests();
    texture_tests();
    volume_tests();
    aniso_tests();
    shader_tests();
    blend_dither_tests();
    point_tests();
out:
    if (g_z) IDirect3DSurface8_Release(g_z);
    if (g_rt) IDirect3DSurface8_Release(g_rt);
    IDirect3DDevice8_Release(g_dev);
    IDirect3D8_Release(g_d3d);
    DestroyWindow(hwnd);
}

/* ------------------------------------------------------------ present (T3)
 * docs/history/plans/drivertab-plan.md T3: Present's rate in a full-screen
 * 640x480 device (one back buffer, SWAPEFFECT_FLIP) for each
 * FullScreen_PresentationInterval under each vsync / frame-limit setting,
 * which this test sets through nv50core.vxd (SETTINGS_SET) and puts back at
 * the end. The runtime turns IMMEDIATE into DDFLIP_NOVSYNC and TWO..FOUR into
 * DDFLIP_INTERVALn (the HAL logs the flags of each chain's first two Flip
 * calls: "Flip call 1 of this chain: flags ..."). Each case: SETTINGS_SET,
 * Reset with the interval (a new chain: the HAL reads the settings there), 400
 * ms of Clear + Present to settle, then the Presents in 2 s against the
 * refresh measured on the display's line counter: a held case at refresh / n
 * within 4 % and 2 frames, one that is not held at least at 1.5 x
 * refresh. In full screen the runtime shows the COPY swap effects' frames
 * with Flip too, so they follow the same rules. */

static HANDLE g_vxd = INVALID_HANDLE_VALUE;
static struct nv50_settings g_saved;
static BOOL g_have_saved;

static BOOL vxd_io(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
    DWORD got = 0;
    if (g_vxd == INVALID_HANDLE_VALUE) {
        struct nv50_info info;
        g_vxd = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (g_vxd == INVALID_HANDLE_VALUE) return FALSE;
        ZeroMemory(&info, sizeof info);
        if (!DeviceIoControl(g_vxd, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &got, NULL) ||
            info.api_version != NV50CORE_API_VERSION) {
            check(FALSE, "present: nv50core.vxd API %lu, d3d8test was built for %lu", (DWORD)info.api_version,
                  (DWORD)NV50CORE_API_VERSION);
            CloseHandle(g_vxd);
            g_vxd = INVALID_HANDLE_VALUE;
            return FALSE;
        }
    }
    return DeviceIoControl(g_vxd, code, in, in_size, out, out_size, &got, NULL) && got == out_size;
}

/* vsync and the frame limit (fps_max, 0 none; since 2026-11-10 the limit
 * is in fps, the cases' `div` becomes refresh / div rounded to the 5 fps
 * steps: 30 / 20 / 15 at 60 Hz) */
static BOOL set_policy(DWORD vsync, DWORD fps)
{
    struct nv50_settings s, got;
    if (!vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &s, sizeof s)) return FALSE;
    s.vsync = vsync;
    s.fps_max = fps;
    return vxd_io(NV50_IOCTL_SETTINGS_SET, &s, sizeof s, &got, sizeof got) && got.vsync == vsync && got.fps_max == fps;
}

static BOOL scan_status(struct nv50_scanout_status_out *st)
{
    ZeroMemory(st, sizeof *st);
    return vxd_io(NV50_IOCTL_SCANOUT_STATUS, NULL, 0, st, sizeof *st) && st->total;
}

/* microseconds a frame, on the line counter: 30 wraps timed with QPC */
static DWORD measure_frame_us(void)
{
    struct nv50_scanout_status_out st;
    LARGE_INTEGER f, a, b;
    DWORD prev, wraps = 0, t0 = GetTickCount();
    QueryPerformanceFrequency(&f);
    if (!scan_status(&st)) return 0;
    prev = st.line;
    for (;;) {
        if (!scan_status(&st) || GetTickCount() - t0 > 200) return 0;
        if (st.line < prev) break;
        prev = st.line;
    }
    QueryPerformanceCounter(&a);
    prev = st.line;
    while (wraps < 30 && GetTickCount() - t0 < 1500) {
        if (!scan_status(&st)) return 0;
        if (st.line < prev) wraps++;
        prev = st.line;
    }
    QueryPerformanceCounter(&b);
    return wraps == 30 ? (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart / 30) : 0;
}

static void pump(void)
{
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

struct pcase {
    DWORD vsync, div, interval;
    DWORD n;                            /* refreshes a Present, 0 = not held */
    const char *what;
    DWORD swap;                         /* the swap effect, 0 = FLIP */
};

static const struct pcase pcases[] = {
    { NV50_VSYNC_APP, 1, D3DPRESENT_INTERVAL_ONE, 1, "application, interval ONE", 0 },
    { NV50_VSYNC_APP, 1, D3DPRESENT_INTERVAL_DEFAULT, 1, "application, interval DEFAULT", 0 },
    { NV50_VSYNC_APP, 1, D3DPRESENT_INTERVAL_IMMEDIATE, 0, "application, interval IMMEDIATE: not held", 0 },
    { NV50_VSYNC_APP, 1, D3DPRESENT_INTERVAL_TWO, 2, "application, interval TWO", 0 },
    { NV50_VSYNC_APP, 1, D3DPRESENT_INTERVAL_THREE, 3, "application, interval THREE", 0 },
    { NV50_VSYNC_APP, 1, D3DPRESENT_INTERVAL_FOUR, 4, "application, interval FOUR", 0 },
    { NV50_VSYNC_ON, 1, D3DPRESENT_INTERVAL_IMMEDIATE, 1, "vsync on: IMMEDIATE waits", 0 },
    { NV50_VSYNC_ON, 1, D3DPRESENT_INTERVAL_TWO, 1, "vsync on: TWO ignored", 0 },
    { NV50_VSYNC_OFF, 1, D3DPRESENT_INTERVAL_ONE, 0, "vsync off: ONE not held", 0 },
    { NV50_VSYNC_OFF, 1, D3DPRESENT_INTERVAL_THREE, 0, "vsync off: THREE ignored", 0 },
    { NV50_VSYNC_APP, 2, D3DPRESENT_INTERVAL_ONE, 2, "frame limit 1/2", 0 },
    { NV50_VSYNC_APP, 2, D3DPRESENT_INTERVAL_IMMEDIATE, 2, "frame limit 1/2 with IMMEDIATE: still 1/2", 0 },
    { NV50_VSYNC_APP, 3, D3DPRESENT_INTERVAL_TWO, 3, "frame limit 1/3 over TWO: the larger, 3", 0 },
    { NV50_VSYNC_APP, 2, D3DPRESENT_INTERVAL_FOUR, 4, "frame limit 1/2 under FOUR: the larger, 4", 0 },
    { NV50_VSYNC_OFF, 4, D3DPRESENT_INTERVAL_ONE, 4, "vsync off, frame limit 1/4", 0 },
    { NV50_VSYNC_APP, 1, D3DPRESENT_INTERVAL_DEFAULT, 1, "application, COPY", D3DSWAPEFFECT_COPY },
    { NV50_VSYNC_APP, 1, D3DPRESENT_INTERVAL_DEFAULT, 1, "application, COPY_VSYNC", D3DSWAPEFFECT_COPY_VSYNC },
    { NV50_VSYNC_ON, 1, D3DPRESENT_INTERVAL_DEFAULT, 1, "vsync on, COPY", D3DSWAPEFFECT_COPY },
    { NV50_VSYNC_ON, 1, D3DPRESENT_INTERVAL_DEFAULT, 1, "vsync on, COPY_VSYNC", D3DSWAPEFFECT_COPY_VSYNC },
    { NV50_VSYNC_ON, 2, D3DPRESENT_INTERVAL_DEFAULT, 2, "vsync on, frame limit 1/2: COPY", D3DSWAPEFFECT_COPY },
};

static void present_tests(void)
{
    HMODULE lib = LoadLibraryA("d3d8.dll");
    CREATE8 create = lib ? (CREATE8)(void *)GetProcAddress(lib, "Direct3DCreate8") : NULL;
    IDirect3D8 *d3d;
    IDirect3DDevice8 *dev = NULL;
    D3DPRESENT_PARAMETERS pp;
    D3DFORMAT fmt;
    WNDCLASSA wc;
    HWND hwnd;
    HRESULT hr;
    DWORD frame_us, i, offered;

    if (!create || !(d3d = create(D3D_SDK_VERSION))) {
        check(FALSE, "present: Direct3DCreate8");
        return;
    }
    if (!vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &g_saved, sizeof g_saved)) {
        check(FALSE, "present: SETTINGS_GET through nv50core.vxd (error %lu)", GetLastError());
        IDirect3D8_Release(d3d);
        return;
    }
    g_have_saved = TRUE;
    say("present: settings found: vsync %lu, frame limit %lu fps (0 none) (gen %lu); put back at the end",
        (DWORD)g_saved.vsync, (DWORD)g_saved.fps_max, (DWORD)g_saved.gen);
    fmt = SUCCEEDED(IDirect3D8_CheckDeviceType(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                                D3DFMT_X8R8G8B8, FALSE)) ? D3DFMT_X8R8G8B8 : D3DFMT_R5G6B5;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "d3d8present";
    wc.hbrBackground = NULL;            /* no gdi32: the device paints the window */
    RegisterClassA(&wc);
    hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d8present", "d3d8test present", WS_POPUP | WS_VISIBLE, 0, 0,
                           GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, wc.hInstance, NULL);
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = FALSE;
    pp.BackBufferWidth = 640;
    pp.BackBufferHeight = 480;
    pp.BackBufferFormat = fmt;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_FLIP;
    pp.hDeviceWindow = hwnd;
    pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    set_policy(NV50_VSYNC_APP, 0);
    hr = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                 &dev);
    check(SUCCEEDED(hr), "present: full-screen device 640x480, format %lu, one back buffer, FLIP (%08lx)", (DWORD)fmt, hr);
    if (FAILED(hr)) goto out;
    for (i = 0; i < 20; i++) {
        IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0, 1.0f, 0);
        IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
        pump();
    }
    frame_us = measure_frame_us();
    check(frame_us >= 5000 && frame_us <= 50000, "present: the display's frame on the line counter: %lu us", frame_us);
    if (frame_us < 5000 || frame_us > 50000) goto out;
    {
        D3DCAPS8 dc;
        ZeroMemory(&dc, sizeof dc);
        offered = SUCCEEDED(IDirect3DDevice8_GetDeviceCaps(dev, &dc)) ? dc.PresentationIntervals : D3DPRESENT_INTERVAL_ONE;
    }
    for (i = 0; i < sizeof pcases / sizeof pcases[0]; i++) {
        const struct pcase *c = &pcases[i];
        LARGE_INTEGER f, a, b;
        DWORD n = 0, us, rate10, want10, t0;
        HRESULT first = D3D_OK;
        BOOL ok;
        if (c->interval != D3DPRESENT_INTERVAL_DEFAULT && !(offered & c->interval)) {
            say("present %s: skipped, the runtime does not offer interval %08lx (PresentationIntervals %08lx)", c->what,
                c->interval, offered);
            continue;
        }
        if (!set_policy(c->vsync, c->div > 1 ? (1000000 / (frame_us * c->div) + 2) / 5 * 5 : 0)) {
            check(FALSE, "present %s: SETTINGS_SET", c->what);
            continue;
        }
        pp.FullScreen_PresentationInterval = c->interval;
        pp.SwapEffect = c->swap ? (D3DSWAPEFFECT)c->swap : D3DSWAPEFFECT_FLIP;
        hr = IDirect3DDevice8_Reset(dev, &pp);
        if (FAILED(hr)) {
            check(FALSE, "present %s: Reset with interval %08lx (%08lx)", c->what, c->interval, hr);
            continue;
        }
        t0 = GetTickCount();
        while (GetTickCount() - t0 < 400) {     /* settle: the HAL re-reads the settings within 250 ms anyway */
            IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0x00202020, 1.0f, 0);
            hr = IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
            if (FAILED(hr) && SUCCEEDED(first)) first = hr;
            pump();
        }
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&a);
        do {
            IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET, (n & 7) * 0x00101010, 1.0f, 0);
            hr = IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
            if (FAILED(hr) && SUCCEEDED(first)) first = hr;
            n++;
            if (!(n & 15)) pump();
            QueryPerformanceCounter(&b);
        } while ((b.QuadPart - a.QuadPart) * 1000 / f.QuadPart < 2000);
        us = (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart);
        rate10 = (DWORD)((__int64)n * 10000000 / us);
        if (c->n) {
            DWORD want = (DWORD)((__int64)us / ((__int64)frame_us * c->n));
            want10 = 10000000 / (frame_us * c->n);
            ok = n + 2 + want / 25 >= want && n <= want + 2 + want / 25;
            check(ok && SUCCEEDED(first), "present %s: %lu.%lu a second, want %lu.%lu (refresh / %lu) (%08lx)", c->what,
                  rate10 / 10, rate10 % 10, want10 / 10, want10 % 10, c->n, first);
        } else {
            want10 = 15000000 / frame_us;
            check(rate10 >= want10 && SUCCEEDED(first), "present %s: %lu.%lu a second, want at least %lu.%lu "
                  "(1.5 x refresh) (%08lx)", c->what, rate10 / 10, rate10 % 10, want10 / 10, want10 % 10, first);
        }
    }
out:
    if (dev) IDirect3DDevice8_Release(dev);
    IDirect3D8_Release(d3d);
    DestroyWindow(hwnd);
    if (g_have_saved) {
        struct nv50_settings got;
        if (vxd_io(NV50_IOCTL_SETTINGS_SET, &g_saved, sizeof g_saved, &got, sizeof got))
            say("present: settings put back: vsync %lu, frame limit %lu fps (0 none)", (DWORD)got.vsync, (DWORD)got.fps_max);
        else
            check(FALSE, "present: putting the settings back (SETTINGS_SET)");
        g_have_saved = FALSE;
    }
}


/* ------------------------------------------------------------ trails
 * Grand Theft Auto III's "Trails" (docs/software.md) blends the frames
 * before over the scene, through a 1024x1024 A8R8G8B8 texture of
 * D3DPOOL_DEFAULT. A timed scene of a back buffer read every frame: a
 * full-screen 1024x768 device with a lockable back buffer (X8R8G8B8,
 * FLIP, interval IMMEDIATE, the driver's vsync "application"), per frame
 * a Clear, a quad, LockRect of the back buffer (READONLY, or 0), its 768
 * rows copied by the CPU into a D3DPOOL_SYSTEMMEM twin of the texture
 * (a default-pool texture is not lockable), UpdateTexture, the texture
 * blended over the screen, Present. Printed: frames a second, the lock
 * and the read, UpdateTexture, in milliseconds a frame ("info: trails:
 * ...").
 * Checked: what the locks read (whole and a rectangle) is what was drawn,
 * and pixels written through a writable lock stay through the next
 * draws. */
#define TR_W 1024
#define TR_H 768
#define TR_CLEAR 0x00203040
#define TR_QUAD 0x00C08020
static void tr_draw(IDirect3DDevice8 *dev, DWORD clear, int x0, int y0, int x1, int y1, DWORD c)
{
    TLV v[4];
    IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET, clear, 1.0f, 0);
    IDirect3DDevice8_BeginScene(dev);
    IDirect3DDevice8_SetTexture(dev, 0, NULL);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    rect_strip(v, x0, y0, x1, y1, c);
    IDirect3DDevice8_SetVertexShader(dev, TLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(TLV));
    IDirect3DDevice8_EndScene(dev);
}

static DWORD tr_at(const D3DLOCKED_RECT *lr, int x, int y)
{
    return ((const DWORD *)((const BYTE *)lr->pBits + y * lr->Pitch))[x] & 0xFFFFFF;
}

/* the back buffer as tr_draw left it: wrong pixels in a sparse grid and
 * at the quad's edges, from the lock's pointer at (ox, oy) */
static int tr_wrong(const D3DLOCKED_RECT *lr, int ox, int oy, int w, int h, int x0, int y0, int x1, int y1, DWORD c)
{
    int x, y, bad = 0;
    for (y = 0; y < h; y += (y % 64 == 0 || y + oy == y0 - 1 || y + oy == y0 || y + oy == y1 - 1 || y + oy == y1) ? 1 : 7)
        for (x = 0; x < w; x += 5) {
            int ax = x + ox, ay = y + oy;
            DWORD want = ax >= x0 && ax < x1 && ay >= y0 && ay < y1 ? c : TR_CLEAR;
            if (tr_at(lr, x, y) != want) {
                if (bad < 4) say("     trails: %d,%d is %06lx, want %06lx", ax, ay, tr_at(lr, x, y), want);
                bad++;
            }
        }
    return bad;
}

static void trails_tests(void)
{
    HMODULE lib = LoadLibraryA("d3d8.dll");
    CREATE8 create = lib ? (CREATE8)(void *)GetProcAddress(lib, "Direct3DCreate8") : NULL;
    IDirect3D8 *d3d;
    IDirect3DDevice8 *dev = NULL;
    IDirect3DSurface8 *bb = NULL;
    IDirect3DTexture8 *tex = NULL, *sys = NULL;
    D3DPRESENT_PARAMETERS pp;
    D3DLOCKED_RECT bl, tl;
    WNDCLASSA wc;
    HWND hwnd;
    HRESULT hr;
    RECT r;
    int k, bad;

    if (!create || !(d3d = create(D3D_SDK_VERSION))) {
        check(FALSE, "trails: Direct3DCreate8");
        return;
    }
    if (vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &g_saved, sizeof g_saved)) g_have_saved = TRUE;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "d3d8trails";
    RegisterClassA(&wc);
    hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d8trails", "d3d8test trails", WS_POPUP | WS_VISIBLE, 0, 0,
                           GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, wc.hInstance, NULL);
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = FALSE;
    pp.BackBufferWidth = TR_W;
    pp.BackBufferHeight = TR_H;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_FLIP;
    pp.Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    pp.hDeviceWindow = hwnd;
    pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    if (g_have_saved) set_policy(NV50_VSYNC_APP, 0);
    hr = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                 &dev);
    check(SUCCEEDED(hr), "trails: full-screen device 1024x768 X8R8G8B8, lockable back buffer, FLIP, IMMEDIATE (%08lx)",
          hr);
    if (FAILED(hr)) goto out;
    hr = IDirect3DDevice8_CreateTexture(dev, 1024, 1024, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex);
    check(SUCCEEDED(hr), "trails: 1024x1024 A8R8G8B8 texture in D3DPOOL_DEFAULT (%08lx)", hr);
    if (FAILED(hr)) goto out;
    hr = IDirect3DDevice8_CreateTexture(dev, 1024, 1024, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys);
    check(SUCCEEDED(hr), "trails: its 1024x1024 A8R8G8B8 twin in D3DPOOL_SYSTEMMEM (%08lx)", hr);
    if (FAILED(hr)) goto out;
    hr = IDirect3DDevice8_GetBackBuffer(dev, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
    if (FAILED(hr)) goto out;

    /* what a READONLY lock reads: whole, then a rectangle */
    tr_draw(dev, TR_CLEAR, 300, 200, 700, 500, TR_QUAD);
    hr = IDirect3DSurface8_LockRect(bb, &bl, NULL, D3DLOCK_READONLY);
    bad = SUCCEEDED(hr) ? tr_wrong(&bl, 0, 0, TR_W, TR_H, 300, 200, 700, 500, TR_QUAD) : -1;
    if (SUCCEEDED(hr)) IDirect3DSurface8_UnlockRect(bb);
    check(bad == 0, "trails: a READONLY lock of the back buffer reads what was drawn (%d wrong, %08lx)", bad, hr);
    SetRect(&r, 280, 180, 380, 260);
    hr = IDirect3DSurface8_LockRect(bb, &bl, &r, D3DLOCK_READONLY);
    bad = SUCCEEDED(hr) ? tr_wrong(&bl, 280, 180, 100, 80, 300, 200, 700, 500, TR_QUAD) : -1;
    if (SUCCEEDED(hr)) IDirect3DSurface8_UnlockRect(bb);
    check(bad == 0, "trails: a READONLY lock of a rectangle (280,180)-(380,260) reads what was drawn (%d wrong, %08lx)",
          bad, hr);
    /* a writable lock: its pixels stay through the next draw */
    hr = IDirect3DSurface8_LockRect(bb, &bl, &r, 0);
    if (SUCCEEDED(hr)) {
        int x, y;
        for (y = 0; y < 80; y++)
            for (x = 0; x < 100; x++) ((DWORD *)((BYTE *)bl.pBits + y * bl.Pitch))[x] = 0x0011EE22;
        IDirect3DSurface8_UnlockRect(bb);
    }
    {
        TLV v[4];
        IDirect3DDevice8_BeginScene(dev);
        rect_strip(v, 600, 600, 700, 700, 0x000000FF);
        IDirect3DDevice8_SetVertexShader(dev, TLV_FVF);
        IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(TLV));
        IDirect3DDevice8_EndScene(dev);
    }
    bad = -1;
    if (SUCCEEDED(hr) && SUCCEEDED(hr = IDirect3DSurface8_LockRect(bb, &bl, NULL, D3DLOCK_READONLY))) {
        bad = (tr_at(&bl, 280, 180) != 0x11EE22) + (tr_at(&bl, 379, 259) != 0x11EE22) + (tr_at(&bl, 380, 260) != TR_QUAD) +
              (tr_at(&bl, 650, 650) != 0x0000FF) + (tr_at(&bl, 650, 450) != TR_QUAD) + (tr_at(&bl, 100, 100) != TR_CLEAR);
        if (bad)
            say("     trails: 280,180 %06lx, 379,259 %06lx, 380,260 %06lx, 650,650 %06lx, 650,450 %06lx, 100,100 %06lx",
                tr_at(&bl, 280, 180), tr_at(&bl, 379, 259), tr_at(&bl, 380, 260), tr_at(&bl, 650, 650),
                tr_at(&bl, 650, 450), tr_at(&bl, 100, 100));
        IDirect3DSurface8_UnlockRect(bb);
    }
    check(bad == 0, "trails: pixels written through a writable lock stay through the next draw (%d wrong, %08lx)", bad,
          hr);

    /* the timed scene, READONLY and then writable locks: the back buffer
     * read into the system-memory twin, UpdateTexture into the texture,
     * the texture blended over the screen */
    for (k = 0; k < 2; k++) {
        DWORD flags = k ? 0 : D3DLOCK_READONLY, n = 0, fps10, read_us, upd_us;
        LARGE_INTEGER f, a, b, c0, c1, c2;
        __int64 read = 0, upd = 0;
        BOOL first_ok = FALSE, all_ok = TRUE;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&a);
        do {
            TTLV q[4];
            int x0 = (int)(n * 8 % 800);
            BOOL ok = FALSE;
            tr_draw(dev, TR_CLEAR, x0, 300, x0 + 200, 468, TR_QUAD);
            QueryPerformanceCounter(&c0);
            if (SUCCEEDED(IDirect3DSurface8_LockRect(bb, &bl, NULL, flags))) {
                if (SUCCEEDED(IDirect3DTexture8_LockRect(sys, 0, &tl, NULL, 0))) {
                    int y, x;
                    for (y = 0; y < TR_H; y++) {
                        const DWORD *sp = (const DWORD *)((const BYTE *)bl.pBits + y * bl.Pitch);
                        DWORD *d = (DWORD *)((BYTE *)tl.pBits + y * tl.Pitch);
                        for (x = 0; x < TR_W; x++) d[x] = sp[x] | 0xFF000000;
                    }
                    ok = (((const DWORD *)tl.pBits)[0] & 0xFFFFFF) == TR_CLEAR &&
                         (((const DWORD *)((const BYTE *)tl.pBits + 400 * tl.Pitch))[x0 + 100] & 0xFFFFFF) == TR_QUAD;
                    IDirect3DTexture8_UnlockRect(sys, 0);
                }
                IDirect3DSurface8_UnlockRect(bb);
            }
            if (!n) first_ok = ok;
            if (!ok) all_ok = FALSE;
            QueryPerformanceCounter(&c1);
            IDirect3DDevice8_UpdateTexture(dev, (IDirect3DBaseTexture8 *)sys, (IDirect3DBaseTexture8 *)tex);
            QueryPerformanceCounter(&c2);
            read += c1.QuadPart - c0.QuadPart;
            upd += c2.QuadPart - c1.QuadPart;
            IDirect3DDevice8_BeginScene(dev);
            IDirect3DDevice8_SetTexture(dev, 0, (IDirect3DBaseTexture8 *)tex);
            IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
            IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
            IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, TRUE);
            IDirect3DDevice8_SetRenderState(dev, D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            IDirect3DDevice8_SetRenderState(dev, D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            q[0] = ttv(0, 0, 0, 0); q[1] = ttv(TR_W, 0, 1, 0); q[2] = ttv(0, TR_H, 0, 0.75f);
            q[3] = ttv(TR_W, TR_H, 1, 0.75f);
            for (x0 = 0; x0 < 4; x0++) q[x0].c = 0x80FFFFFF;
            IDirect3DDevice8_SetVertexShader(dev, TTLV_FVF);
            IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(TTLV));
            IDirect3DDevice8_SetTexture(dev, 0, NULL);
            IDirect3DDevice8_EndScene(dev);
            IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
            n++;
            if (!(n & 7)) pump();
            QueryPerformanceCounter(&b);
        } while ((b.QuadPart - a.QuadPart) * 1000 / f.QuadPart < 3000);
        fps10 = (DWORD)((__int64)n * 10 * f.QuadPart / (b.QuadPart - a.QuadPart));
        read_us = (DWORD)(read * 1000000 / f.QuadPart / n);
        upd_us = (DWORD)(upd * 1000000 / f.QuadPart / n);
        say("info: trails: %s back-buffer locks: %lu frames in 3 s, %lu.%lu a second; a frame: the lock and the read "
            "%lu.%lu ms, UpdateTexture %lu.%lu ms", flags ? "READONLY" : "writable", n, fps10 / 10, fps10 % 10,
            read_us / 1000, read_us % 1000 / 100, upd_us / 1000, upd_us % 1000 / 100);
        check(first_ok && all_ok, "trails: every frame's lock read the frame drawn (%s locks)",
              flags ? "READONLY" : "writable");
    }
out:
    if (bb) IDirect3DSurface8_Release(bb);
    if (tex) IDirect3DTexture8_Release(tex);
    if (sys) IDirect3DTexture8_Release(sys);
    if (dev) IDirect3DDevice8_Release(dev);
    IDirect3D8_Release(d3d);
    DestroyWindow(hwnd);
    if (g_have_saved) {
        struct nv50_settings got;
        if (!vxd_io(NV50_IOCTL_SETTINGS_SET, &g_saved, sizeof g_saved, &got, sizeof got))
            check(FALSE, "trails: putting the settings back (SETTINGS_SET)");
        g_have_saved = FALSE;
    }
}

/* ------------------------------------------------------------ video
 * Max Payne 2's logo videos (docs/software.md): every frame six video
 * textures (256x256, 256x256, 128x256, twice) get a whole new picture and
 * are drawn in the same frame, each update just before its draw, with
 * the depth test on (LESSEQUAL, writes on) over a D24S8 depth buffer the
 * game never clears. Here the same on a full-screen 1024x768 X8R8G8B8
 * device, IMMEDIATE, with and without 4x multisampling: six
 * D3DPOOL_DEFAULT X8R8G8B8 textures filled from D3DPOOL_SYSTEMMEM twins
 * through UpdateTexture (TEXBLT), then the same with six managed textures
 * written through LockRect (a Blt onto the video copy). Before each
 * device, another one fills 96 MB of textures with all bits set and
 * frees them, so that the new depth buffer's memory holds NaN as float
 * depth (hal32/design.md 14, "A new Z buffer"). Each texel holds its
 * frame's number in red and its texture, column and row in green and
 * blue, never black. The tiles are drawn 1:1 with point sampling as two
 * rows of 640 x 256 at depth 0.5, a vertex buffer holding all six quads,
 * the target cleared each frame, the depth never. 240 frames a pass,
 * every fourth frame read back from the front buffer and compared in
 * full. Checked: no pixel of the 640 x 512 picture differs from its
 * frame's texel; a miss prints its counts as black, from an earlier frame
 * and other. */
#define TU_W 1024
#define TU_H 768
#define TU_FRAMES 240
static const int tu_x[6] = { 0, 256, 512, 0, 256, 512 }, tu_y[6] = { 0, 0, 0, 256, 256, 256 },
                 tu_w[6] = { 256, 256, 128, 256, 256, 128 };

static DWORD tu_texel(DWORD f, int k, int x, int y)
{
    DWORD r = 0x20 + (f * 7 + (DWORD)k * 31) % 0xC0, g = 0x10 + (DWORD)(x * 3 + k * 37) % 0xE0,
          b = 0x10 + (DWORD)(y * 5 + (int)f) % 0xE0;
    return 0xFF000000 | r << 16 | g << 8 | b;
}

static BOOL tu_fill(IDirect3DTexture8 *t, DWORD f, int k)
{
    D3DLOCKED_RECT lr;
    int x, y;
    if (FAILED(IDirect3DTexture8_LockRect(t, 0, &lr, NULL, 0))) return FALSE;
    for (y = 0; y < 256; y++) {
        DWORD *d = (DWORD *)((BYTE *)lr.pBits + y * lr.Pitch);
        for (x = 0; x < tu_w[k]; x++) d[x] = tu_texel(f, k, x, y);
    }
    IDirect3DTexture8_UnlockRect(t, 0);
    return TRUE;
}

/* the front buffer against frame f: wrong pixels, as black, as the same
 * texel of one of the eight frames before, and other */
static int tu_compare(IDirect3DDevice8 *dev, IDirect3DSurface8 *img, DWORD f, int *black, int *stale, int *other)
{
    D3DLOCKED_RECT lr;
    int k, x, y, bad = 0;
    if (FAILED(IDirect3DDevice8_GetFrontBuffer(dev, img)) ||
        FAILED(IDirect3DSurface8_LockRect(img, &lr, NULL, D3DLOCK_READONLY)))
        return -1;
    for (k = 0; k < 6; k++)
        for (y = 0; y < 256; y++) {
            const DWORD *p = (const DWORD *)((const BYTE *)lr.pBits + (tu_y[k] + y) * lr.Pitch) + tu_x[k];
            for (x = 0; x < tu_w[k]; x++) {
                DWORD got = p[x] & 0xFFFFFF, d;
                if (got == (tu_texel(f, k, x, y) & 0xFFFFFF)) continue;
                if (!bad && *black + *stale + *other == 0)     /* the first miss of the pass */
                    say("     video: frame %lu, tile %d, texel %d,%d is %06lx, want %06lx", f, k, x, y, got,
                        tu_texel(f, k, x, y) & 0xFFFFFF);
                bad++;
                if (got < 0x080808) { (*black)++; continue; }
                for (d = 1; d <= 8 && d <= f; d++)
                    if (got == (tu_texel(f - d, k, x, y) & 0xFFFFFF)) break;
                if (d <= 8 && d <= f) (*stale)++;
                else (*other)++;
            }
        }
    IDirect3DSurface8_UnlockRect(img);
    return bad;
}

/* 96 MB of video memory with every bit set, freed again: what a new
 * surface finds there (24 textures of 1024x1024 A8R8G8B8 filled through
 * UpdateTexture and drawn once, so that their linear surfaces and their
 * copies hold the bits) */
static void tu_dirty(IDirect3D8 *d3d, HWND hwnd)
{
    IDirect3DDevice8 *dev = NULL;
    IDirect3DTexture8 *t[24], *sys = NULL;
    D3DPRESENT_PARAMETERS pp;
    D3DLOCKED_RECT lr;
    int k, y;
    ZeroMemory(t, sizeof t);
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = FALSE;
    pp.BackBufferWidth = TU_W;
    pp.BackBufferHeight = TU_H;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_FLIP;
    pp.hDeviceWindow = hwnd;
    pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    if (FAILED(IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                       &pp, &dev))) {
        check(FALSE, "video: the device that fills video memory with set bits");
        return;
    }
    if (SUCCEEDED(IDirect3DDevice8_CreateTexture(dev, 1024, 1024, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys)) &&
        SUCCEEDED(IDirect3DTexture8_LockRect(sys, 0, &lr, NULL, 0))) {
        for (y = 0; y < 1024; y++) FillMemory((BYTE *)lr.pBits + y * lr.Pitch, 4096, 0xFF);
        IDirect3DTexture8_UnlockRect(sys, 0);
        IDirect3DDevice8_BeginScene(dev);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE);
        for (k = 0; k < 24; k++) {
            TTLV v[4];
            if (FAILED(IDirect3DDevice8_CreateTexture(dev, 1024, 1024, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t[k]))) break;
            IDirect3DDevice8_UpdateTexture(dev, (IDirect3DBaseTexture8 *)sys, (IDirect3DBaseTexture8 *)t[k]);
            IDirect3DDevice8_SetTexture(dev, 0, (IDirect3DBaseTexture8 *)t[k]);
            v[0] = ttv(0, 0, 0, 0); v[1] = ttv(8, 0, 1, 0); v[2] = ttv(0, 8, 0, 1); v[3] = ttv(8, 8, 1, 1);
            IDirect3DDevice8_SetVertexShader(dev, TTLV_FVF);
            IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(TTLV));
        }
        IDirect3DDevice8_SetTexture(dev, 0, NULL);
        IDirect3DDevice8_EndScene(dev);
        IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
    }
    for (k = 0; k < 24; k++)
        if (t[k]) IDirect3DTexture8_Release(t[k]);
    if (sys) IDirect3DTexture8_Release(sys);
    IDirect3DDevice8_Release(dev);
    pump();
}

static void video_pass(IDirect3D8 *d3d, HWND hwnd, DWORD ms, BOOL managed)
{
    IDirect3DDevice8 *dev = NULL;
    IDirect3DTexture8 *tex[6], *sys[6];
    IDirect3DVertexBuffer8 *vb = NULL;
    IDirect3DSurface8 *img = NULL;
    D3DPRESENT_PARAMETERS pp;
    TTLV *v;
    HRESULT hr;
    char what[96];
    DWORD f;
    int k, bad = 0, frames_bad = 0, black = 0, stale = 0, other = 0, reads = 0;
    wsprintfA(what, "video: %s, %s", managed ? "managed textures written through LockRect" :
              "default-pool textures through UpdateTexture", ms ? "4x multisampling" : "no multisampling");
    if (ms && FAILED(IDirect3D8_CheckDeviceMultiSampleType(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                                           FALSE, (D3DMULTISAMPLE_TYPE)ms))) {
        say("SKIP %s: 4x not offered for X8R8G8B8", what);
        return;
    }
    tu_dirty(d3d, hwnd);
    ZeroMemory(tex, sizeof tex);
    ZeroMemory(sys, sizeof sys);
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = FALSE;
    pp.BackBufferWidth = TU_W;
    pp.BackBufferHeight = TU_H;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = ms ? D3DSWAPEFFECT_DISCARD : D3DSWAPEFFECT_FLIP;
    pp.MultiSampleType = (D3DMULTISAMPLE_TYPE)ms;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    pp.hDeviceWindow = hwnd;
    pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    hr = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                 &dev);
    check(SUCCEEDED(hr), "%s: full-screen device 1024x768 X8R8G8B8, D24S8, IMMEDIATE (%08lx)", what, hr);
    if (FAILED(hr)) return;
    for (k = 0; k < 6; k++) {
        hr = IDirect3DDevice8_CreateTexture(dev, tu_w[k], 256, 1, 0, D3DFMT_X8R8G8B8,
                                            managed ? D3DPOOL_MANAGED : D3DPOOL_DEFAULT, &tex[k]);
        if (SUCCEEDED(hr) && !managed)
            hr = IDirect3DDevice8_CreateTexture(dev, tu_w[k], 256, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &sys[k]);
        if (FAILED(hr)) break;
    }
    check(k == 6, "%s: six %s textures of 256x256, 256x256, 128x256 (%08lx)", what, managed ? "managed" : "default-pool",
          hr);
    if (k < 6) goto out;
    if (FAILED(IDirect3DDevice8_CreateVertexBuffer(dev, 24 * sizeof(TTLV), D3DUSAGE_WRITEONLY, TTLV_FVF, D3DPOOL_MANAGED,
                                                   &vb)) ||
        FAILED(IDirect3DVertexBuffer8_Lock(vb, 0, 0, (BYTE **)&v, 0)) ||
        FAILED(IDirect3DDevice8_CreateImageSurface(dev, TU_W, TU_H, D3DFMT_A8R8G8B8, &img))) {
        check(FALSE, "%s: vertex buffer and front-buffer image", what);
        goto out;
    }
    for (k = 0; k < 6; k++) {
        float x0 = (float)tu_x[k] - 0.5f, y0 = (float)tu_y[k] - 0.5f, x1 = x0 + (float)tu_w[k], y1 = y0 + 256.0f;
        v[4 * k] = ttv(x0, y0, 0, 0); v[4 * k + 1] = ttv(x1, y0, 1, 0);
        v[4 * k + 2] = ttv(x0, y1, 0, 1); v[4 * k + 3] = ttv(x1, y1, 1, 1);
    }
    IDirect3DVertexBuffer8_Unlock(vb);
    for (f = 0; f < TU_FRAMES; f++) {
        for (k = 0; k < 6; k++) tu_fill(managed ? tex[k] : sys[k], f, k);
        IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);   /* the depth never, as the game */
        IDirect3DDevice8_BeginScene(dev);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, D3DZB_TRUE);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ZWRITEENABLE, TRUE);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MINFILTER, D3DTEXF_POINT);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
        IDirect3DDevice8_SetVertexShader(dev, TTLV_FVF);
        IDirect3DDevice8_SetStreamSource(dev, 0, vb, sizeof(TTLV));
        for (k = 0; k < 6; k++) {
            if (!managed)
                IDirect3DDevice8_UpdateTexture(dev, (IDirect3DBaseTexture8 *)sys[k], (IDirect3DBaseTexture8 *)tex[k]);
            IDirect3DDevice8_SetTexture(dev, 0, (IDirect3DBaseTexture8 *)tex[k]);
            IDirect3DDevice8_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, 4 * k, 2);
        }
        IDirect3DDevice8_SetTexture(dev, 0, NULL);
        IDirect3DDevice8_EndScene(dev);
        IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
        if (!(f & 7)) pump();
        if ((f & 3) == 3) {
            int b = tu_compare(dev, img, f, &black, &stale, &other);
            reads++;
            if (b) frames_bad++;
            if (b < 0) { bad = -1; break; }
            bad += b;
        }
    }
    if (bad)
        say("     video: %d of %d frames read wrong: %d pixels black, %d from an earlier frame, %d other", frames_bad,
            reads, black, stale, other);
    check(bad == 0, "%s: %d frames, every fourth read back: each picture is its frame's (%d pixels wrong)", what,
          TU_FRAMES, bad);
out:
    if (img) IDirect3DSurface8_Release(img);
    if (vb) IDirect3DVertexBuffer8_Release(vb);
    for (k = 0; k < 6; k++) {
        if (tex[k]) IDirect3DTexture8_Release(tex[k]);
        if (sys[k]) IDirect3DTexture8_Release(sys[k]);
    }
    IDirect3DDevice8_Release(dev);
    pump();
}

static void video_tests(void)
{
    HMODULE lib = LoadLibraryA("d3d8.dll");
    CREATE8 create = lib ? (CREATE8)(void *)GetProcAddress(lib, "Direct3DCreate8") : NULL;
    IDirect3D8 *d3d;
    WNDCLASSA wc;
    HWND hwnd;
    if (!create || !(d3d = create(D3D_SDK_VERSION))) {
        check(FALSE, "video: Direct3DCreate8");
        return;
    }
    if (vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &g_saved, sizeof g_saved)) g_have_saved = TRUE;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "d3d8video";
    RegisterClassA(&wc);
    hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d8video", "d3d8test video", WS_POPUP | WS_VISIBLE, 0, 0,
                           GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, wc.hInstance, NULL);
    if (g_have_saved) set_policy(NV50_VSYNC_APP, 0);
    video_pass(d3d, hwnd, 0, FALSE);
    video_pass(d3d, hwnd, 4, FALSE);
    video_pass(d3d, hwnd, 0, TRUE);
    video_pass(d3d, hwnd, 4, TRUE);
    IDirect3D8_Release(d3d);
    DestroyWindow(hwnd);
    if (g_have_saved) {
        struct nv50_settings got;
        if (!vxd_io(NV50_IOCTL_SETTINGS_SET, &g_saved, sizeof g_saved, &got, sizeof got))
            check(FALSE, "video: putting the settings back (SETTINGS_SET)");
        g_have_saved = FALSE;
    }
}

/* ------------------------------------------------------------ stale
 * Grand Theft Auto III before its menu: a new
 * full-screen flip chain shows buffers the program has not drawn yet
 * (hal32/design.md 7, "A new flip chain is black"). A first device at 1024x768
 * clears every buffer of its chain magenta and presents it, then goes.
 * A second device in the same mode, the same chain, presents as often as
 * the chain is long without a Clear or a draw: the front buffer
 * (GetFrontBuffer) before the first Present and after each one is black,
 * no pixel magenta and none brighter than 8,8,8. The same after a Reset
 * of that device, whose buffers were magenta before it. Then a back
 * buffer locked and written before its first Present keeps what was
 * written (a lockable back buffer, one back buffer only). Passes: one
 * back buffer, two, and one with 4x multisampling (DISCARD). */
#define ST_LOUD 0x00FF00FF

/* the front buffer: pixels magenta, pixels not black (-1: no read) */
static int st_read(IDirect3DDevice8 *dev, IDirect3DSurface8 *img, int *loud)
{
    D3DLOCKED_RECT lr;
    int x, y, lit = 0;
    *loud = 0;
    if (FAILED(IDirect3DDevice8_GetFrontBuffer(dev, img)) ||
        FAILED(IDirect3DSurface8_LockRect(img, &lr, NULL, D3DLOCK_READONLY)))
        return -1;
    for (y = 0; y < TU_H; y++) {
        const DWORD *p = (const DWORD *)((const BYTE *)lr.pBits + y * lr.Pitch);
        for (x = 0; x < TU_W; x++) {
            DWORD c = p[x] & 0xFFFFFF;
            if (chan_diff(c, ST_LOUD) <= 8) (*loud)++;
            if (chan_diff(c, 0) > 8) lit++;
        }
    }
    IDirect3DSurface8_UnlockRect(img);
    return lit;
}

/* Present n times without drawing (n + 1 reads with the one before) */
static void st_check(IDirect3DDevice8 *dev, IDirect3DSurface8 *img, DWORD n, const char *what, const char *when)
{
    DWORD i;
    int lit, loud, bad = 0, worst_lit = 0, worst_loud = 0;
    for (i = 0; i <= n; i++) {
        if (i) IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
        pump();
        lit = st_read(dev, img, &loud);
        if (lit != 0) bad++;
        if (lit > worst_lit || lit < 0) worst_lit = lit;
        if (loud > worst_loud) worst_loud = loud;
        if (lit != 0) say("     stale: %s, %s, read %lu: %d pixels not black, %d magenta", what, when, i, lit, loud);
    }
    check(bad == 0, "stale: %s, %s: the front buffer before and after %lu Presents without a draw is black (%d of %lu "
          "reads not; at worst %d pixels not black, %d magenta)", what, when, n, bad, n + 1, worst_lit, worst_loud);
}

static void st_loud(IDirect3DDevice8 *dev, DWORD n)
{
    DWORD i;
    for (i = 0; i <= n; i++) {
        IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xFF000000 | ST_LOUD, 1.0f, 0);
        IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
        pump();
    }
}

static void stale_pass(IDirect3D8 *d3d, HWND hwnd, DWORD backs, DWORD ms)
{
    IDirect3DDevice8 *dev = NULL;
    IDirect3DSurface8 *img = NULL, *bb = NULL;
    D3DPRESENT_PARAMETERS pp;
    D3DLOCKED_RECT lr;
    HRESULT hr;
    char what[64];
    int lit, loud, x, y, bad;
    wsprintfA(what, "%lu back buffer(s)%s", backs, ms ? ", 4x multisampling" : "");
    if (ms && FAILED(IDirect3D8_CheckDeviceMultiSampleType(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                                           FALSE, (D3DMULTISAMPLE_TYPE)ms))) {
        say("SKIP stale: %s: 4x not offered for X8R8G8B8", what);
        return;
    }
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = FALSE;
    pp.BackBufferWidth = TU_W;
    pp.BackBufferHeight = TU_H;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = backs;
    pp.SwapEffect = ms ? D3DSWAPEFFECT_DISCARD : D3DSWAPEFFECT_FLIP;
    pp.MultiSampleType = (D3DMULTISAMPLE_TYPE)ms;
    pp.Flags = ms ? 0 : D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    pp.hDeviceWindow = hwnd;
    pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    /* the first device: every buffer magenta, shown */
    hr = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                 &dev);
    check(SUCCEEDED(hr), "stale: %s: the first full-screen device 1024x768 X8R8G8B8 (%08lx)", what, hr);
    if (FAILED(hr)) return;
    if (FAILED(IDirect3DDevice8_CreateImageSurface(dev, TU_W, TU_H, D3DFMT_A8R8G8B8, &img))) {
        check(FALSE, "stale: %s: the front-buffer image", what);
        IDirect3DDevice8_Release(dev);
        return;
    }
    st_loud(dev, backs);
    lit = st_read(dev, img, &loud);
    check(loud == TU_W * TU_H, "stale: %s: the first device shows magenta (%d of %d pixels)", what, loud, TU_W * TU_H);
    IDirect3DSurface8_Release(img);
    img = NULL;
    IDirect3DDevice8_Release(dev);
    dev = NULL;
    pump();
    /* the second device in the same mode: nothing drawn */
    hr = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                 &dev);
    check(SUCCEEDED(hr), "stale: %s: the second device in the same mode (%08lx)", what, hr);
    if (FAILED(hr)) return;
    if (FAILED(IDirect3DDevice8_CreateImageSurface(dev, TU_W, TU_H, D3DFMT_A8R8G8B8, &img))) {
        check(FALSE, "stale: %s: the front-buffer image", what);
        goto out;
    }
    st_check(dev, img, backs + 1, what, "a new device");
    /* a Reset of a device whose buffers were magenta */
    st_loud(dev, backs);
    IDirect3DSurface8_Release(img);
    img = NULL;
    hr = IDirect3DDevice8_Reset(dev, &pp);
    check(SUCCEEDED(hr), "stale: %s: Reset (%08lx)", what, hr);
    if (FAILED(hr) || FAILED(IDirect3DDevice8_CreateImageSurface(dev, TU_W, TU_H, D3DFMT_A8R8G8B8, &img))) goto out;
    st_check(dev, img, backs + 1, what, "after a Reset");
    if (ms || backs != 1) goto out;
    /* written through a lock before its first Present: kept */
    hr = IDirect3DDevice8_GetBackBuffer(dev, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
    if (SUCCEEDED(hr)) hr = IDirect3DSurface8_LockRect(bb, &lr, NULL, 0);
    if (FAILED(hr)) {
        check(FALSE, "stale: %s: Lock of the back buffer (%08lx)", what, hr);
        goto out;
    }
    for (y = 0; y < TU_H; y++) {
        DWORD *p = (DWORD *)((BYTE *)lr.pBits + y * lr.Pitch);
        for (x = 0; x < TU_W; x++) p[x] = 0x00208040 + (DWORD)((x ^ y) & 0x3F);
    }
    IDirect3DSurface8_UnlockRect(bb);
    IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
    bad = -1;
    if (SUCCEEDED(IDirect3DDevice8_GetFrontBuffer(dev, img)) &&
        SUCCEEDED(IDirect3DSurface8_LockRect(img, &lr, NULL, D3DLOCK_READONLY))) {
        bad = 0;
        for (y = 0; y < TU_H; y++) {
            const DWORD *p = (const DWORD *)((const BYTE *)lr.pBits + y * lr.Pitch);
            for (x = 0; x < TU_W; x++)
                if ((p[x] & 0xFFFFFF) != 0x00208040 + (DWORD)((x ^ y) & 0x3F)) bad++;
        }
        IDirect3DSurface8_UnlockRect(img);
    }
    check(bad == 0, "stale: %s: a back buffer written through a lock before its first Present shows what was written "
          "(%d pixels wrong)", what, bad);
out:
    if (bb) IDirect3DSurface8_Release(bb);
    if (img) IDirect3DSurface8_Release(img);
    if (dev) IDirect3DDevice8_Release(dev);
    (void)lit;
}

static void stale_tests(void)
{
    HMODULE lib = LoadLibraryA("d3d8.dll");
    CREATE8 create = lib ? (CREATE8)(void *)GetProcAddress(lib, "Direct3DCreate8") : NULL;
    IDirect3D8 *d3d;
    WNDCLASSA wc;
    HWND hwnd;
    if (!create || !(d3d = create(D3D_SDK_VERSION))) {
        check(FALSE, "stale: Direct3DCreate8");
        return;
    }
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "d3d8stale";
    RegisterClassA(&wc);
    hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d8stale", "d3d8test stale", WS_POPUP | WS_VISIBLE, 0, 0,
                           GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, wc.hInstance, NULL);
    stale_pass(d3d, hwnd, 1, 0);
    stale_pass(d3d, hwnd, 2, 0);
    stale_pass(d3d, hwnd, 1, 4);
    IDirect3D8_Release(d3d);
    DestroyWindow(hwnd);
}


/* ------------------------------------------------------------ exit
 * The UT2003 demo's Direct3D exit (hal32/design.md 13, 2026-11-18): a
 * full-screen device in the desktop's own mode (no mode set at the end,
 * which would repaint the whole screen), one back buffer, FLIP. After an
 * odd number of Presents the back buffer is GDI's screen memory; the
 * program clears it red without presenting, then destroys its window
 * before it releases the device, as the demo does. Windows repaints the
 * desktop into that memory, and the runtime's release flips back to it
 * and destroys the chain. The HAL's draws wait in a render-target shadow
 * until a Flip copies them, and before 2026-11-18 that last Flip copied
 * the red clear over the repainted desktop (d3d/shadow.c gdi_check).
 * Checked: GDI's screen (GetPixel, gdi32 loaded at run time) at 24
 * points holds none of the red after the release. */
typedef COLORREF (WINAPI *GETPIXEL)(HDC, int, int);

static void exit_wait(DWORD ms)
{
    DWORD t0 = GetTickCount();
    while (GetTickCount() - t0 < ms) {
        pump();
        Sleep(20);
    }
}

static void exit_tests(void)
{
    HMODULE lib = LoadLibraryA("d3d8.dll"), gdi = LoadLibraryA("gdi32.dll");
    CREATE8 create = lib ? (CREATE8)(void *)GetProcAddress(lib, "Direct3DCreate8") : NULL;
    GETPIXEL get_pixel = gdi ? (GETPIXEL)(void *)GetProcAddress(gdi, "GetPixel") : NULL;
    IDirect3D8 *d3d;
    IDirect3DDevice8 *dev = NULL;
    IDirect3DVertexBuffer8 *vb = NULL;
    BYTE *p;
    D3DPRESENT_PARAMETERS pp;
    D3DDISPLAYMODE dm;
    WNDCLASSA wc;
    HWND hwnd;
    HDC dc;
    HRESULT hr;
    DWORD i, red = 0, other = 0;

    if (!create || !get_pixel || !(d3d = create(D3D_SDK_VERSION))) {
        check(FALSE, "exit: Direct3DCreate8, gdi32's GetPixel");
        return;
    }
    if (FAILED(IDirect3D8_GetAdapterDisplayMode(d3d, D3DADAPTER_DEFAULT, &dm))) {
        check(FALSE, "exit: GetAdapterDisplayMode");
        IDirect3D8_Release(d3d);
        return;
    }
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "d3d8exit";
    wc.hbrBackground = NULL;
    RegisterClassA(&wc);
    hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d8exit", "d3d8test exit", WS_POPUP | WS_VISIBLE, 0, 0,
                           GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, wc.hInstance, NULL);
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = FALSE;
    pp.BackBufferWidth = dm.Width;
    pp.BackBufferHeight = dm.Height;
    pp.BackBufferFormat = dm.Format;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_FLIP;
    pp.hDeviceWindow = hwnd;
    pp.FullScreen_RefreshRateInHz = dm.RefreshRate;
    pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    hr = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                 &dev);
    check(SUCCEEDED(hr), "exit: full-screen device in the desktop's mode %lux%lu, format %lu, one back buffer (%08lx)",
          (DWORD)dm.Width, (DWORD)dm.Height, (DWORD)dm.Format, hr);
    if (FAILED(hr)) {
        IDirect3D8_Release(d3d);
        DestroyWindow(hwnd);
        return;
    }
    for (i = 0; i < 3; i++) {           /* odd: the back buffer is GDI's screen memory now */
        IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0x000000FF, 1.0f, 0);
        IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
        pump();
    }
    /* never presented: a red clear and a red quad from a vertex buffer,
     * which the Lock after them makes the runtime send (it holds a
     * frame's commands until the Present otherwise, and drops them at the
     * release) */
    IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, D3DZB_FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0x00FF0000, 1.0f, 0);
    if (SUCCEEDED(IDirect3DDevice8_CreateVertexBuffer(dev, 6 * sizeof(TLV), D3DUSAGE_WRITEONLY, TLV_FVF, D3DPOOL_DEFAULT,
                                                      &vb)) &&
        SUCCEEDED(IDirect3DVertexBuffer8_Lock(vb, 0, 6 * sizeof(TLV), &p, 0))) {
        rect_list((TLV *)(void *)p, 0, 0, (int)dm.Width, (int)dm.Height, 0x00FF0000);
        IDirect3DVertexBuffer8_Unlock(vb);
        if (SUCCEEDED(IDirect3DDevice8_BeginScene(dev))) {
            IDirect3DDevice8_SetVertexShader(dev, TLV_FVF);
            IDirect3DDevice8_SetStreamSource(dev, 0, vb, sizeof(TLV));
            IDirect3DDevice8_DrawPrimitive(dev, D3DPT_TRIANGLELIST, 0, 2);
            IDirect3DDevice8_EndScene(dev);
        }
        if (SUCCEEDED(IDirect3DVertexBuffer8_Lock(vb, 0, 6 * sizeof(TLV), &p, 0))) IDirect3DVertexBuffer8_Unlock(vb);
        IDirect3DDevice8_SetStreamSource(dev, 0, NULL, 0);
    } else {
        check(FALSE, "exit: a vertex buffer for the last draw");
    }
    DestroyWindow(hwnd);                /* the desktop repaints into the back buffer */
    exit_wait(1000);
    if (vb) IDirect3DVertexBuffer8_Release(vb);
    IDirect3DDevice8_Release(dev);      /* the runtime flips back to GDI's screen and destroys the chain */
    IDirect3D8_Release(d3d);
    exit_wait(1000);
    dc = GetDC(NULL);
    for (i = 0; i < 24; i++) {
        COLORREF c = get_pixel(dc, (int)(dm.Width * (2 * (i % 6) + 1) / 12), (int)(dm.Height * (2 * (i / 6) + 1) / 8));
        if (c == RGB(255, 0, 0)) red++;
        else if (c == RGB(0, 0, 255)) other++;
    }
    ReleaseDC(NULL, dc);
    check(red == 0 && other == 0, "exit: GDI's screen after the release: %lu of 24 points hold the never presented red "
          "clear, %lu the presented blue, want 0 and 0", red, other);
}


/* ------------------------------------------------------------ anisotropic filtering (T9)
 * docs/history/plans/drivertab-plan.md T9 (CLAUDE.md rule 1: these scenes back
 * MaxAnisotropy 16, D3DPRASTERCAPS_ANISOTROPY and the ANISOTROPIC filter
 * caps). A floor seen at a steep angle: the whole 128x128 target, rhw 1
 * at the bottom edge and 0.25 at the top, u 0..1 across every row (one
 * level-0 texel a pixel, the same in every row), v 0..8 from the bottom
 * to the top (perspective: 2 texels a row at the bottom, 32 at the top).
 * The footprint is axis-aligned and its ratio dv/dy : du/dx = 32 / (4 -
 * 3s)^2 grows from 2 at the bottom (s = 0) to 32 at the top (s = 1). The
 * texture (128x128, the full chain, box-filtered by hand) has vertical
 * stripes two texels wide: level 0 white-white-black-black, level 1
 * white-black, level 2 and up grey. Trilinear at 1x picks the LOD of the
 * long axis, log2(ratio), so the stripes fade out from ratio 4 on; N x
 * anisotropic filtering samples along the long axis and picks log2(ratio
 * / N), so in the band of rows where the ratio is N..2N the stripes keep
 * their contrast at N x and lose it at 1x. Measured: the mean absolute
 * deviation of green across each row (x 8..119), averaged over the band. */
#define ANISO_IMGS 10
static DWORD aimg[ANISO_IMGS][H][W];
static const struct { int y0, y1, n; const char *what; } abands[4] = {
    { 81, 125, 2, "ratio 2.1-3.8" }, { 46, 76, 4, "ratio 4.2-7.3" }, { 20, 41, 8, "ratio 8.4-14.6" },
    { 1, 15, 16, "ratio 18-30" },
};

static DWORD tx_stripes(UINT l, UINT x, UINT y)
{
    (void)y;
    if (l == 0) return (x >> 1) & 1 ? 0xFF000000 : 0xFFFFFFFF;
    if (l == 1) return x & 1 ? 0xFF000000 : 0xFFFFFFFF;
    return 0xFF808080;                  /* half white, half black */
}

/* the floor with min/mag/mip filters and MAXANISOTROPY into aimg[k] */
static BOOL aniso_draw(IDirect3DTexture8 *t, DWORD mag, DWORD min, DWORD mip, DWORD level, int k)
{
    D3DLOCKED_RECT lr;
    TTLV v[4];
    int x, y;
    IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)t);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAGFILTER, mag);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MINFILTER, min);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MIPFILTER, mip);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAXANISOTROPY, level);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
    clear(0x00202020);
    if (!begin()) return FALSE;
    v[0] = ttv(0, 0, 0, 8); v[1] = ttv((float)W, 0, 1, 8);
    v[2] = ttv(0, (float)H, 0, 0); v[3] = ttv((float)W, (float)H, 1, 0);
    v[0].rhw = v[1].rhw = 0.25f;
    IDirect3DDevice8_SetVertexShader(g_dev, TTLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(TTLV));
    end();
    if (FAILED(IDirect3DSurface8_LockRect(g_rt, &lr, NULL, D3DLOCK_READONLY))) return FALSE;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            const BYTE *p = (const BYTE *)lr.pBits + y * lr.Pitch + x * (g_bpp / 8);
            aimg[k][y][x] = widen(g_bpp == 16 ? *(const WORD *)p : *(const DWORD *)p);
        }
    IDirect3DSurface8_UnlockRect(g_rt);
    return TRUE;
}

static int aniso_contrast(int k, int b)
{
    int x, y;
    long sum = 0;
    for (y = abands[b].y0; y < abands[b].y1; y++) {
        long mean = 0, dev = 0;
        for (x = 8; x < W - 8; x++) mean += (long)((aimg[k][y][x] >> 8) & 0xFF);
        mean /= W - 16;
        for (x = 8; x < W - 8; x++) {
            long d = (long)((aimg[k][y][x] >> 8) & 0xFF) - mean;
            dev += d < 0 ? -d : d;
        }
        sum += dev / (W - 16);
    }
    return (int)(sum / (abands[b].y1 - abands[b].y0));
}

/* pixels of aimg[a] and aimg[b] more than tol apart */
static int aniso_differ(int a, int b, int tol)
{
    int x, y, n = 0;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            if (chan_diff(aimg[a][y][x], aimg[b][y][x]) > tol) n++;
    return n;
}

static void aniso_tests(void)
{
    static const DWORD lv[5] = { 1, 2, 4, 8, 16 };
    IDirect3DTexture8 *t;
    struct nv50_settings saved, s, got;
    int c[5][4], k, b, n, mono;
    BOOL ok = TRUE;

    base_state();
    t = make_tex(128, 128, 8, tx_stripes);
    check(t != NULL, "aniso: 128x128 texture with 8 levels");
    if (!t) return;
    for (k = 0; k < 5 && ok; k++)       /* N x: MIN ANISOTROPIC, MAG LINEAR, MIP LINEAR */
        ok = aniso_draw(t, D3DTEXF_LINEAR, D3DTEXF_ANISOTROPIC, D3DTEXF_LINEAR, lv[k], k);
    ok = ok && aniso_draw(t, D3DTEXF_LINEAR, D3DTEXF_LINEAR, D3DTEXF_LINEAR, 1, 5);           /* trilinear */
    ok = ok && aniso_draw(t, D3DTEXF_ANISOTROPIC, D3DTEXF_ANISOTROPIC, D3DTEXF_LINEAR, 1, 6); /* both, 1x */
    check(ok, "aniso: the floor drawn and read back at 1x, 2x, 4x, 8x, 16x");
    if (!ok) goto out;

    /* MAXANISOTROPY 1 is plain trilinear, whatever the filter says */
    n = aniso_differ(0, 5, 0);
    check(n == 0, "aniso: MINFILTER ANISOTROPIC at MAXANISOTROPY 1 is trilinear: %d pixels differ", n);
    n = aniso_differ(6, 5, 0);
    check(n == 0, "aniso: MIN and MAG ANISOTROPIC at MAXANISOTROPY 1 is trilinear: %d pixels differ", n);

    for (k = 0; k < 5; k++)
        for (b = 0; b < 4; b++) c[k][b] = aniso_contrast(k, b);
    for (b = 0; b < 4; b++)
        say("info: aniso: rows %d-%d (%s): contrast 1x %d, 2x %d, 4x %d, 8x %d, 16x %d (of 127)", abands[b].y0,
            abands[b].y1 - 1, abands[b].what, c[0][b], c[1][b], c[2][b], c[3][b], c[4][b]);
    /* in each band its level keeps the stripes, and no level does worse than the one below */
    for (b = 0; b < 4; b++) {
        int nk = b + 1;                 /* abands[b].n = lv[nk] */
        check(c[nk][b] >= c[0][b] + 24, "aniso: %dx keeps the stripes where the footprint is %s: contrast %d, 1x %d "
              "(want at least 24 more)", abands[b].n, abands[b].what, c[nk][b], c[0][b]);
        for (k = 1, mono = 1; k < 5; k++)
            if (c[k][b] + 6 < c[k - 1][b]) mono = 0;
        check(mono, "aniso: %s: no level loses detail against the one below it (%d %d %d %d %d)", abands[b].what,
              c[0][b], c[1][b], c[2][b], c[3][b], c[4][b]);
    }
    check(c[4][3] >= 40, "aniso: 16x at %s keeps contrast %d (want at least 40)", abands[3].what, c[4][3]);
    check(c[0][3] <= 8, "aniso: 1x at %s has lost the stripes: contrast %d (at most 8; the scene works as meant)",
          abands[3].what, c[0][3]);

    /* forced by the driver's settings (nvset aniso, the tab): linear
     * minification becomes 16x, point minification stays; the HAL reads
     * the settings at most every 250 ms; not in `d3d8test draw`, where
     * another program's driver may draw under the same settings */
    if (g_no_settings) {
        say("info: aniso: the forced level not run (draw: the driver's settings stay)");
        goto out;
    }
    if (!vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &saved, sizeof saved)) {
        say("SKIP aniso: forced level: nv50core.vxd's settings not reachable");
        goto out;
    }
    ok = aniso_draw(t, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_LINEAR, 1, 7);
    s = saved;
    s.aniso = 16;
    if (!vxd_io(NV50_IOCTL_SETTINGS_SET, &s, sizeof s, &got, sizeof got) || got.aniso != 16) {
        check(FALSE, "aniso: SETTINGS_SET aniso 16");
        goto out;
    }
    Sleep(400);
    ok = ok && aniso_draw(t, D3DTEXF_LINEAR, D3DTEXF_LINEAR, D3DTEXF_LINEAR, 1, 8);
    ok = ok && aniso_draw(t, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_LINEAR, 1, 9);
    if (!vxd_io(NV50_IOCTL_SETTINGS_SET, &saved, sizeof saved, &got, sizeof got))
        check(FALSE, "aniso: settings put back (SETTINGS_SET)");
    else
        say("aniso: settings put back: anisotropy %lu", (DWORD)got.aniso);
    check(ok, "aniso: the forced scenes drawn");
    if (!ok) goto out;
    n = aniso_differ(8, 4, 0);
    check(n == 0, "aniso: forced 16x on a trilinear texture is the application's 16x: %d pixels differ (contrast %d, "
          "16x %d)", n, aniso_contrast(8, 3), c[4][3]);
    n = aniso_differ(9, 7, 0);
    check(n == 0, "aniso: forced 16x leaves point minification alone: %d pixels differ", n);
out:
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAXANISOTROPY, 1);
    IDirect3DTexture8_Release(t);
    base_state();
}


/* ------------------------------------------------------------ FSAA / multisampling (T10)
 * docs/history/plans/fsaa-plan.md F3 (CLAUDE.md rule 1: these scenes gate the
 * DX8 multisample types of the format list, F6). The conformance scene: a
 * flat right triangle (8,8) (56,8) (8,56) in the foreground colour on
 * the background, whose hypotenuse crosses the pixels of the diagonal
 * at a known slope, plus an axis-aligned rectangle on pixel edges
 * (vertices at v - 1/2) that must stay exact. D3D's pixel centres are at integer coordinates, so
 * in the hardware's pixel grid (pixel (x, y) spanning [x, x + 1)) the
 * vertices sit at (v + 1/2): nv50_ms_tri_cover (core/msaa.c, the sample
 * positions of Mesa's table) gives the covered samples k of each pixel,
 * and the resolved pixel must be mix(bg, fg, k / N) within 2/255 (one
 * more for 8x's two roundings; 8 more on a 16-bit desktop). A pixel
 * with a sample exactly on the edge is not judged (the fill rule).
 *
 * Part (b), forced: a full-screen 640x480 device created after
 * SETTINGS_SET fsaa N (the chain's shadows take the level), the picture
 * read back with GetFrontBuffer after Present: N = app (binary edges:
 * the scene works), 2, 4, 8; D3DRS_MULTISAMPLEANTIALIAS FALSE on the
 * forced chain gives binary edges again; a Lock of the back buffer
 * after the draw (a DX7 game's HUD: the HAL resolves, the CPU writes,
 * the next draw re-uploads every sample) keeps both the written pixels
 * and the antialiased edges. Part (a), explicit: a windowed device with
 * MultiSampleType N where CheckDeviceMultiSampleType offers it, else
 * "SKIP" (no type is advertised before F6). F5: what
 * CheckDeviceMultiSampleType answers per format and type is printed
 * either way (with the FsaaProbe registry value the HAL sets two
 * candidate bits on R5G6B5, hal32/d3d/init.c). */
#define FS_W 640
#define FS_H 480
#define FS_BG 0x00204060
#define FS_FG 0x00E0A020
#define FS_RC 0x0040C040
#define FS_ANY 0xFFFFFFFF

static struct nv50_settings fs_saved;
static BOOL fs_have_saved;

/* the expected pixel at (x, y) of the scene drawn at offset (ox, oy) on
 * an N-sample target; FS_ANY where the fill rule decides */
static DWORD fsaa_expect(int x, int y, int ox, int oy, DWORD N)
{
    s32 v[3][2];
    u32 k, c, out = 0;
    int edge;
    if (x >= ox + 70 && x < ox + 100 && y >= oy + 70 && y < oy + 110) return FS_RC;
    v[0][0] = (ox + 8) * 16 + 8;  v[0][1] = (oy + 8) * 16 + 8;
    v[1][0] = (ox + 56) * 16 + 8; v[1][1] = (oy + 8) * 16 + 8;
    v[2][0] = (ox + 8) * 16 + 8;  v[2][1] = (oy + 56) * 16 + 8;
    if (x < 0 || y < 0) return FS_BG;
    k = nv50_ms_tri_cover(N, v, (u32)x, (u32)y, &edge);
    if (edge) return FS_ANY;
    for (c = 0; c < 24; c += 8) {
        u32 b = (FS_BG >> c) & 0xFF, f = (FS_FG >> c) & 0xFF;
        out |= ((b * (N - k) + f * k + N / 2) / N) << c;
    }
    return out;
}

/* the scene on the current device: clear, the triangle, the rectangle */
static void fsaa_scene(IDirect3DDevice8 *dev, int ox, int oy, DWORD fg)
{
    TLV t[3], r[6];
    float x0 = (float)(ox + 70) - 0.5f, y0 = (float)(oy + 70) - 0.5f, x1 = (float)(ox + 100) - 0.5f,
          y1 = (float)(oy + 110) - 0.5f;
    IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, FS_BG, 1.0f, 0);
    if (FAILED(IDirect3DDevice8_BeginScene(dev))) return;
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_SHADEMODE, D3DSHADE_FLAT);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice8_SetTexture(dev, 0, NULL);
    IDirect3DDevice8_SetVertexShader(dev, TLV_FVF);
    t[0] = tv((float)(ox + 8), (float)(oy + 8), fg);
    t[1] = tv((float)(ox + 56), (float)(oy + 8), fg);
    t[2] = tv((float)(ox + 8), (float)(oy + 56), fg);
    IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, t, sizeof(TLV));
    /* the rectangle's edges on pixel boundaries (D3D's pixel centres are at
     * integers, so v - 1/2): every sample of [70,100) x [70,110) in, none
     * outside, at every level; review 2026-11-10 */
    r[0] = tv(x0, y0, FS_RC); r[1] = tv(x1, y0, FS_RC); r[2] = tv(x0, y1, FS_RC);
    r[3] = tv(x1, y0, FS_RC); r[4] = tv(x1, y1, FS_RC); r[5] = tv(x0, y1, FS_RC);
    IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, r, sizeof(TLV));
    IDirect3DDevice8_EndScene(dev);
}

/* The front buffer (GetFrontBuffer: a screen-sized A8R8G8B8 image
 * surface) against fsaa_expect over the w x h region at (ox, oy); the
 * counts of the diagonal's pixels with k strictly between 0 and N
 * (antialiased) and at the ends are printed. `binary`: every pixel
 * must be FS_BG or FS_FG instead (1x, or MULTISAMPLEANTIALIAS FALSE). */
static BOOL fsaa_compare(IDirect3DDevice8 *dev, int ox, int oy, int w, int h, DWORD N, int tol, BOOL binary,
                         const char *what)
{
    IDirect3DSurface8 *img = NULL;
    D3DLOCKED_RECT lr;
    HRESULT hr;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN), x, y, bad = 0, bx = 0, by = 0;
    int aa = 0, judged = 0;
    DWORD got0 = 0, want0 = 0;
    hr = IDirect3DDevice8_CreateImageSurface(dev, sw, sh, D3DFMT_A8R8G8B8, &img);
    if (FAILED(hr) || !img) { check(FALSE, "%s: CreateImageSurface %dx%d (%08lx)", what, sw, sh, hr); return FALSE; }
    hr = IDirect3DDevice8_GetFrontBuffer(dev, img);
    if (FAILED(hr)) {
        check(FALSE, "%s: GetFrontBuffer (%08lx)", what, hr);
        IDirect3DSurface8_Release(img);
        return FALSE;
    }
    if (FAILED(IDirect3DSurface8_LockRect(img, &lr, NULL, D3DLOCK_READONLY))) {
        check(FALSE, "%s: LockRect of the front buffer copy", what);
        IDirect3DSurface8_Release(img);
        return FALSE;
    }
    for (y = oy; y < oy + h && y < sh; y++)
        for (x = ox; x < ox + w && x < sw; x++) {
            DWORD got = *(const DWORD *)((const BYTE *)lr.pBits + y * lr.Pitch + x * 4) & 0x00FFFFFF, want;
            int ok;
            if (binary) {
                want = fsaa_expect(x, y, ox, oy, 1);
                ok = chan_diff(got, FS_BG) <= tol || chan_diff(got, FS_FG) <= tol || chan_diff(got, FS_RC) <= tol;
                if (ok && want != FS_ANY && chan_diff(got, want) > tol) ok = 0;
            } else {
                want = fsaa_expect(x, y, ox, oy, N);
                if (want == FS_ANY) continue;
                ok = chan_diff(got, want) <= tol;
                if (want != FS_BG && want != FS_FG && want != FS_RC) {
                    judged++;
                    if (chan_diff(got, FS_BG) > tol && chan_diff(got, FS_FG) > tol) aa++;
                }
            }
            if (!ok) {
                if (!bad) { bx = x; by = y; got0 = got; want0 = want; }
                if (bad < 6) say("     %s: %d,%d is %06lx, want %06lx", what, x, y, got, want);
                bad++;
            }
        }
    IDirect3DSurface8_UnlockRect(img);
    IDirect3DSurface8_Release(img);
    if (binary)
        check(bad == 0, "%s: binary edges: %d pixels neither colour (first %d,%d: %06lx)", what, bad, bx, by, got0);
    else
        check(bad == 0, "%s: %d pixels off (first %d,%d: %06lx, want %06lx); %d of %d edge pixels blended", what, bad,
              bx, by, got0, want0, aa, judged);
    return bad == 0;
}

/* The screen's edges (hal32/design.md 15): four rectangles in FS_FG on
 * FS_BG, each over the screen's top row or left column, every sample of
 * every pixel they cover in, so the pixels come out in the full colour:
 *   corner   pre-transformed, from (-0.5, -0.5): pixels [0, 48) x [0, 24);
 *   left     untransformed (identity transforms), from x -1.5 in clip
 *            space, across the left edge: [0, 48) x [32, 56);
 *   top      untransformed, from y 1.5, across the top edge: [64, 112) x
 *            [0, 24);
 *   far      pre-transformed, from x = -10000: [0, 48) x [64, 88).
 * The 128 x 128 pixels at the top-left corner are judged, the rest
 * FS_BG; the counts of pixels off in row 0 and column 0 are printed. */
#define FE_N 128
static DWORD fe_img[FE_N][FE_N];

static float fe_cx(int px, int w) { return 2.0f * ((float)px - 0.5f) / (float)w - 1.0f; }
static float fe_cy(int py, int h) { return 1.0f - 2.0f * ((float)py - 0.5f) / (float)h; }

static void fe_rect_tl(IDirect3DDevice8 *dev, float x0, float y0, float x1, float y1)
{
    TLV r[6];
    r[0] = tv(x0, y0, FS_FG); r[1] = tv(x1, y0, FS_FG); r[2] = tv(x0, y1, FS_FG);
    r[3] = tv(x1, y0, FS_FG); r[4] = tv(x1, y1, FS_FG); r[5] = tv(x0, y1, FS_FG);
    IDirect3DDevice8_SetVertexShader(dev, TLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, r, sizeof(TLV));
}

static void fe_rect_l(IDirect3DDevice8 *dev, float x0, float y0, float x1, float y1)
{
    LV r[6];
    r[0] = lv(x0, y0, FS_FG); r[1] = lv(x1, y0, FS_FG); r[2] = lv(x0, y1, FS_FG);
    r[3] = lv(x1, y0, FS_FG); r[4] = lv(x1, y1, FS_FG); r[5] = lv(x0, y1, FS_FG);
    IDirect3DDevice8_SetVertexShader(dev, LV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, r, sizeof(LV));
}

static int fe_in(int x, int y)
{
    return (x < 48 && y < 24) || (x < 48 && y >= 32 && y < 56) || (x >= 64 && x < 112 && y < 24) ||
           (x < 48 && y >= 64 && y < 88);
}

static void fsaa_edges(IDirect3DDevice8 *dev, const char *what, int w, int h, int tol, BOOL judge)
{
    IDirect3DSurface8 *img = NULL;
    D3DLOCKED_RECT lr;
    D3DMATRIX id;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN), x, y, bad = 0, row = 0, col = 0;
    int bx = 0, by = 0;
    DWORD got0 = 0;
    ident(&id);
    IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, FS_BG, 1.0f, 0);
    if (SUCCEEDED(IDirect3DDevice8_BeginScene(dev))) {
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        IDirect3DDevice8_SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        IDirect3DDevice8_SetTexture(dev, 0, NULL);
        IDirect3DDevice8_SetTransform(dev, D3DTS_WORLD, &id);
        IDirect3DDevice8_SetTransform(dev, D3DTS_VIEW, &id);
        IDirect3DDevice8_SetTransform(dev, D3DTS_PROJECTION, &id);
        fe_rect_tl(dev, -0.5f, -0.5f, 47.5f, 23.5f);
        fe_rect_l(dev, -1.5f, fe_cy(32, h), fe_cx(48, w), fe_cy(56, h));
        fe_rect_l(dev, fe_cx(64, w), 1.5f, fe_cx(112, w), fe_cy(24, h));
        fe_rect_tl(dev, -10000.0f, 63.5f, 47.5f, 87.5f);
        IDirect3DDevice8_SetVertexShader(dev, TLV_FVF);    /* what the other scenes draw with */
        IDirect3DDevice8_EndScene(dev);
    }
    IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
    pump();
    if (FAILED(IDirect3DDevice8_CreateImageSurface(dev, sw, sh, D3DFMT_A8R8G8B8, &img)) || !img) {
        check(FALSE, "%s, the screen's edges: CreateImageSurface", what);
        return;
    }
    if (FAILED(IDirect3DDevice8_GetFrontBuffer(dev, img)) ||
        FAILED(IDirect3DSurface8_LockRect(img, &lr, NULL, D3DLOCK_READONLY))) {
        check(FALSE, "%s, the screen's edges: GetFrontBuffer", what);
        IDirect3DSurface8_Release(img);
        return;
    }
    for (y = 0; y < FE_N; y++)
        for (x = 0; x < FE_N; x++) fe_img[y][x] = *(const DWORD *)((const BYTE *)lr.pBits + y * lr.Pitch + x * 4) & 0xFFFFFF;
    IDirect3DSurface8_UnlockRect(img);
    IDirect3DSurface8_Release(img);
    for (y = 0; y < FE_N; y++)
        for (x = 0; x < FE_N; x++)
            if (chan_diff(fe_img[y][x], fe_in(x, y) ? FS_FG : FS_BG) > tol) {
                if (!bad) { bx = x; by = y; got0 = fe_img[y][x]; }
                if (bad < 4) say("     %s, the screen's edges: %d,%d is %06lx, want %06lx", what, x, y, fe_img[y][x],
                                 fe_in(x, y) ? (DWORD)FS_FG : (DWORD)FS_BG);
                bad++;
                if (y == 0) row++;
                if (x == 0) col++;
            }
    if (judge)
        check(bad == 0, "%s, the screen's edges (rectangles over the top row and left column, pre-transformed and "
              "untransformed, one from x = -10000): %d of %d pixels off (row 0: %d, column 0: %d; first %d,%d: %06lx)",
              what, bad, FE_N * FE_N, row, col, bx, by, got0);
    else
        say("info: %s, the screen's edges: %d of %d pixels off (row 0: %d, column 0: %d; first %d,%d: %06lx)", what, bad,
            FE_N * FE_N, row, col, bx, by, got0);
}

/* A picture drawn from (0, 0) without a Clear on a forced level
 * (hal32/design.md 15, "The first column and row"): every sample of the
 * back buffer another colour each frame, then a pre-transformed quad
 * from (0, 0) to (w, h), which covers every pixel's centre. Every pixel
 * of the target's edges must be the quad's. */
static void fsaa_corner(IDirect3DDevice8 *dev, const char *what, int w, int h, D3DFORMAT fmt)
{
    static const DWORD stale[4] = { 0x00FF0000, 0x000000FF, 0x00FFFFFF, 0x00000000 };
    IDirect3DSurface8 *back = NULL;
    D3DLOCKED_RECT lr;
    int k, i, x, y, off[4] = { 0, 0, 0, 0 };
    DWORD seen = 0;
    for (k = 0; k < 4; k++) {
        TLV r[4];
        float a, b;
        int pass;
        if (FAILED(IDirect3DDevice8_BeginScene(dev))) return;
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
        IDirect3DDevice8_SetVertexShader(dev, TLV_FVF);
        for (pass = 0; pass < 2; pass++) {
            DWORD c = pass ? 0x0000FF00 : stale[k];
            a = pass ? 0.0f : -0.5f;
            b = pass ? 0.0f : 0.5f;
            r[0] = tv(a, a, c); r[1] = tv((float)w + b, a, c); r[2] = tv(a, (float)h + b, c);
            r[3] = tv((float)w + b, (float)h + b, c);
            IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, r, sizeof(TLV));
        }
        IDirect3DDevice8_EndScene(dev);
        back = NULL;
        if (FAILED(IDirect3DDevice8_GetBackBuffer(dev, 0, D3DBACKBUFFER_TYPE_MONO, &back)) || !back) return;
        if (SUCCEEDED(IDirect3DSurface8_LockRect(back, &lr, NULL, D3DLOCK_READONLY))) {
            for (i = 0; i < 4; i++) {
                int n = i & 1 ? w : h, j;
                for (j = 0; j < n; j++) {
                    DWORD p;
                    x = i == 0 ? 0 : i == 2 ? w - 1 : j;
                    y = i == 1 ? 0 : i == 3 ? h - 1 : j;
                    if (fmt == D3DFMT_R5G6B5) p = ((const WORD *)((const BYTE *)lr.pBits + y * lr.Pitch))[x];
                    else p = ((const DWORD *)((const BYTE *)lr.pBits + y * lr.Pitch))[x] & 0xFFFFFF;
                    if (p == (fmt == D3DFMT_R5G6B5 ? 0x07E0u : 0x0000FF00u)) continue;
                    off[i]++;
                    if (!i) seen = p;
                }
            }
            IDirect3DSurface8_UnlockRect(back);
        } else {
            check(FALSE, "%s, a quad from 0,0: LockRect", what);
        }
        IDirect3DSurface8_Release(back);
        IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
        pump();
    }
    check(!(off[0] | off[1] | off[2] | off[3]), "%s, a quad from 0,0 over four other colours, no Clear: pixels off in the first "
          "column %d (%06lx), first row %d, last column %d, last row %d", what, off[0], seen, off[1], off[2], off[3]);
}

/* D3DRS_MULTISAMPLEMASK: a rectangle in FS_FG over FS_BG drawn with the
 * mask, read at its centre from the front buffer after Present: on an
 * N-sample target of the application's (MultiSampleType) the pixel
 * resolves to mix(bg, fg, k / N) for k the mask's bits below N, so each
 * mask (1 << i) - 1 adds a sample and each single bit is one; on a
 * forced level the application has a single-sample buffer, where the
 * mask has "no effect": FS_FG. MULTISAMPLEANTIALIAS FALSE with the mask
 * of one sample is printed only ("info:"; D3D's docs say nothing). */
static DWORD fs_pixel(IDirect3DDevice8 *dev, int x, int y)
{
    IDirect3DSurface8 *img = NULL;
    D3DLOCKED_RECT lr;
    DWORD v = 0xFFFFFFFF;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    if (FAILED(IDirect3DDevice8_CreateImageSurface(dev, sw, sh, D3DFMT_A8R8G8B8, &img)) || !img) return v;
    if (SUCCEEDED(IDirect3DDevice8_GetFrontBuffer(dev, img)) &&
        SUCCEEDED(IDirect3DSurface8_LockRect(img, &lr, NULL, D3DLOCK_READONLY))) {
        v = *(const DWORD *)((const BYTE *)lr.pBits + y * lr.Pitch + x * 4) & 0x00FFFFFF;
        IDirect3DSurface8_UnlockRect(img);
    }
    IDirect3DSurface8_Release(img);
    return v;
}

static DWORD fs_mix(DWORD k, DWORD N)
{
    DWORD c, out = 0;
    for (c = 0; c < 24; c += 8) {
        DWORD b = (FS_BG >> c) & 0xFF, f = (FS_FG >> c) & 0xFF;
        out |= ((b * (N - k) + f * k + N / 2) / N) << c;
    }
    return out;
}

static DWORD fs_masked(IDirect3DDevice8 *dev, DWORD mask)
{
    TLV r[6];
    float x0 = 19.5f, y0 = 69.5f, x1 = 59.5f, y1 = 109.5f;
    IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, FS_BG, 1.0f, 0);
    if (SUCCEEDED(IDirect3DDevice8_BeginScene(dev))) {
        IDirect3DDevice8_SetRenderState(dev, D3DRS_MULTISAMPLEMASK, mask);
        r[0] = tv(x0, y0, FS_FG); r[1] = tv(x1, y0, FS_FG); r[2] = tv(x0, y1, FS_FG);
        r[3] = tv(x1, y0, FS_FG); r[4] = tv(x1, y1, FS_FG); r[5] = tv(x0, y1, FS_FG);
        IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, r, sizeof(TLV));
        IDirect3DDevice8_SetRenderState(dev, D3DRS_MULTISAMPLEMASK, 0xFFFFFFFF);
        IDirect3DDevice8_EndScene(dev);
    }
    IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
    pump();
    return fs_pixel(dev, 40, 90);
}

static DWORD popcount(DWORD v)
{
    DWORD n = 0;
    while (v) { n += v & 1; v >>= 1; }
    return n;
}

static void fsaa_mask(IDirect3DDevice8 *dev, const char *what, DWORD N, BOOL app, int tol)
{
    DWORD masks[20], n = 0, i, bad = 0;
    char line[256];
    if (app) {
        for (i = 0; i <= N; i++) masks[n++] = (1u << i) - 1;      /* 0, 1, 3, 7, ... */
        for (i = 1; i < N; i++) masks[n++] = 1u << i;             /* each other single sample */
    } else {
        masks[n++] = 1;
        masks[n++] = 0;
    }
    lstrcpyA(line, "");
    for (i = 0; i < n; i++) {
        DWORD got = fs_masked(dev, masks[i]), want = app ? fs_mix(popcount(masks[i] & ((1u << N) - 1)), N) : FS_FG;
        if (chan_diff(got, want) > tol) {
            bad++;
            say("     %s: MULTISAMPLEMASK %02lx gives %06lx, want %06lx", what, masks[i], got, want);
        }
        if (lstrlenA(line) < 200) wsprintfA(line + lstrlenA(line), " %02lx:%06lx", masks[i], got);
    }
    check(bad == 0, "%s, MULTISAMPLEMASK (%s): %lu of %lu masks wrong;%s", what,
          app ? "bit n writes sample n" : "no effect on a forced level", bad, n, line);
    if (app) {
        IDirect3DDevice8_SetRenderState(dev, D3DRS_MULTISAMPLEANTIALIAS, FALSE);
        say("info: %s, MULTISAMPLEANTIALIAS FALSE, MULTISAMPLEMASK 01: %06lx (all %06lx, none %06lx, one sample %06lx)",
            what, fs_masked(dev, 1), FS_FG, FS_BG, fs_mix(1, N));
        IDirect3DDevice8_SetRenderState(dev, D3DRS_MULTISAMPLEANTIALIAS, TRUE);
    }
}

static BOOL fsaa_set(DWORD level)
{
    struct nv50_settings s, got;
    if (!vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &s, sizeof s)) return FALSE;
    s.fsaa = level;
    return vxd_io(NV50_IOCTL_SETTINGS_SET, &s, sizeof s, &got, sizeof got) && got.fsaa == level;
}

/* The edges' scene on a device with software vertex processing at a
 * forced level: the runtime transforms and clips the untransformed
 * rectangles itself, at the centres of the first column and row (the HAL
 * offers no guard band), and the resolve leaves the samples out that it
 * cuts off (hal32/design.md 15, "The first column and row") */
static void fsaa_edges_swvp(IDirect3D8 *d3d, HWND hwnd, D3DFORMAT fmt, DWORD level)
{
    IDirect3DDevice8 *dev = NULL;
    D3DPRESENT_PARAMETERS pp;
    char what[80];
    if (!fsaa_set(level)) return;
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = FALSE;
    pp.BackBufferWidth = FS_W;
    pp.BackBufferHeight = FS_H;
    pp.BackBufferFormat = fmt;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_FLIP;
    pp.hDeviceWindow = hwnd;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D16;
    pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    wsprintfA(what, "fsaa forced %lux, software vertex processing", level);
    if (FAILED(IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING,
                                       &pp, &dev)) || !dev) {
        say("info: %s: no device", what);
        return;
    }
    pump();
    fsaa_edges(dev, what, FS_W, FS_H, fmt == D3DFMT_R5G6B5 ? 8 : 2, TRUE);
    IDirect3DDevice8_Release(dev);
    pump();
}

static void fsaa_caps(IDirect3D8 *d3d, D3DFORMAT display)
{
    static const struct { D3DFORMAT f; const char *n; } fm[6] = {
        { D3DFMT_X8R8G8B8, "X8R8G8B8" }, { D3DFMT_A8R8G8B8, "A8R8G8B8" }, { D3DFMT_R5G6B5, "R5G6B5" },
        { D3DFMT_D16, "D16" }, { D3DFMT_D24X8, "D24X8" }, { D3DFMT_D24S8, "D24S8" } };
    int i, win;
    DWORD t;
    for (i = 0; i < 6; i++)
        for (win = 0; win < 2; win++) {
            char line[200], one[24];
            wsprintfA(line, "info: fsaa: CheckDeviceMultiSampleType %s %s:", fm[i].n, win ? "windowed" : "full screen");
            for (t = 2; t <= 8; t++) {
                HRESULT hr = IDirect3D8_CheckDeviceMultiSampleType(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, fm[i].f, win,
                                                                   (D3DMULTISAMPLE_TYPE)t);
                wsprintfA(one, " %lu:%s", t, SUCCEEDED(hr) ? "yes" : hr == D3DERR_NOTAVAILABLE ? "no" : "err");
                lstrcatA(line, one);
            }
            say("%s", line);
        }
    (void)display;
}

/* part (b): one forced level on a full-screen chain */
static void fsaa_forced(IDirect3D8 *d3d, HWND hwnd, D3DFORMAT fmt, DWORD level)
{
    IDirect3DDevice8 *dev = NULL;
    IDirect3DSurface8 *back = NULL;
    D3DPRESENT_PARAMETERS pp;
    HRESULT hr;
    char what[64];
    int tol = (fmt == D3DFMT_R5G6B5 ? 8 : 2) + (level == 8 ? 1 : 0);
    DWORD N = level ? level : 1;
    if (!fsaa_set(level)) {
        check(FALSE, "fsaa forced %lu: SETTINGS_SET fsaa", level);
        return;
    }
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = FALSE;
    pp.BackBufferWidth = FS_W;
    pp.BackBufferHeight = FS_H;
    pp.BackBufferFormat = fmt;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_FLIP;
    pp.hDeviceWindow = hwnd;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D16;
    pp.Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    hr = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                 &dev);
    wsprintfA(what, "fsaa forced %s", level ? (level == 2 ? "2x" : level == 4 ? "4x" : "8x") : "app (1x)");
    check(SUCCEEDED(hr), "%s: full-screen device %dx%d, D16, lockable back buffer (%08lx)", what, FS_W, FS_H, hr);
    if (FAILED(hr)) return;
    fsaa_scene(dev, 0, 0, FS_FG);
    IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
    pump();
    fsaa_compare(dev, 0, 0, 128, 128, N, tol, level == 0, what);
    fsaa_edges(dev, what, FS_W, FS_H, tol, TRUE);
    fsaa_corner(dev, what, FS_W, FS_H, fmt);
    if (level) {
        char w2[80];
        /* the application turns multisample rasterization off: whole pixels */
        wsprintfA(w2, "%s, MULTISAMPLEANTIALIAS FALSE", what);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_MULTISAMPLEANTIALIAS, FALSE);
        fsaa_scene(dev, 0, 0, FS_FG);
        IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
        pump();
        fsaa_compare(dev, 0, 0, 128, 128, N, tol, TRUE, w2);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_MULTISAMPLEANTIALIAS, TRUE);
        /* a Lock of the back buffer between two draws (the HUD case) */
        wsprintfA(w2, "%s, Lock of the back buffer between draws", what);
        fsaa_scene(dev, 0, 0, FS_FG);
        hr = IDirect3DDevice8_GetBackBuffer(dev, 0, D3DBACKBUFFER_TYPE_MONO, &back);
        if (SUCCEEDED(hr) && back) {
            D3DLOCKED_RECT lr;
            RECT rc = { 110, 20, 120, 30 };
            hr = IDirect3DSurface8_LockRect(back, &lr, &rc, 0);
            if (SUCCEEDED(hr)) {
                int x, y;
                for (y = 0; y < 10; y++)
                    for (x = 0; x < 10; x++) {
                        BYTE *p = (BYTE *)lr.pBits + y * lr.Pitch + x * (fmt == D3DFMT_R5G6B5 ? 2 : 4);
                        if (fmt == D3DFMT_R5G6B5) *(WORD *)p = 0xFFFF; else *(DWORD *)p = 0x00FFFFFF;
                    }
                IDirect3DSurface8_UnlockRect(back);
            }
            check(SUCCEEDED(hr), "%s: LockRect of the back buffer (%08lx)", what, hr);
            IDirect3DSurface8_Release(back);
            if (SUCCEEDED(hr)) {
                TLV t[3];
                /* a second triangle far from the first, then Present: the
                 * white block and the first triangle's edges must both survive */
                if (SUCCEEDED(IDirect3DDevice8_BeginScene(dev))) {
                    t[0] = tv(300, 300, FS_FG); t[1] = tv(380, 300, FS_FG); t[2] = tv(300, 380, FS_FG);
                    IDirect3DDevice8_SetVertexShader(dev, TLV_FVF);
                    IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, t, sizeof(TLV));
                    IDirect3DDevice8_EndScene(dev);
                }
                IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
                pump();
                if (fsaa_compare(dev, 0, 0, 108, 128, N, tol, FALSE, w2)) {
                    IDirect3DSurface8 *img = NULL;
                    D3DLOCKED_RECT lr;
                    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN), x, y, bad = 0;
                    if (SUCCEEDED(IDirect3DDevice8_CreateImageSurface(dev, sw, sh, D3DFMT_A8R8G8B8, &img)) && img) {
                        if (SUCCEEDED(IDirect3DDevice8_GetFrontBuffer(dev, img)) &&
                            SUCCEEDED(IDirect3DSurface8_LockRect(img, &lr, NULL, D3DLOCK_READONLY))) {
                            for (y = 20; y < 30; y++)
                                for (x = 110; x < 120; x++)
                                    if (chan_diff(*(const DWORD *)((const BYTE *)lr.pBits + y * lr.Pitch + x * 4) & 0xFFFFFF,
                                                  0xFFFFFF) > tol) bad++;
                            IDirect3DSurface8_UnlockRect(img);
                        }
                        IDirect3DSurface8_Release(img);
                    }
                    check(bad == 0, "%s: the pixels written through Lock survive the next draw: %d of 100 lost", what,
                          bad);
                }
            }
        } else {
            check(FALSE, "%s: GetBackBuffer (%08lx)", what, hr);
        }
        fsaa_mask(dev, what, N, FALSE, tol);
    }
    IDirect3DDevice8_Release(dev);
}

/* part (a): an explicit type the application asks for, where offered:
 * windowed on the desktop's format, or full screen on fmt, with the Z
 * format zfmt of the same type (D3D8 wants DISCARD and no lockable back
 * buffer with multisampling) */
static void fsaa_explicit(IDirect3D8 *d3d, HWND hwnd, BOOL windowed, D3DFORMAT fmt, D3DFORMAT zfmt, DWORD type)
{
    IDirect3DDevice8 *dev = NULL;
    D3DPRESENT_PARAMETERS pp;
    HRESULT hr, hz;
    char what[96], what2[128];
    int tol = (fmt == D3DFMT_R5G6B5 ? 8 : 2) + (type == 8 ? 1 : 0);
    wsprintfA(what, "fsaa explicit %lux %s %s %s", type, windowed ? "windowed" : "full screen",
              fmt == D3DFMT_R5G6B5 ? "R5G6B5" : fmt == D3DFMT_A8R8G8B8 ? "A8R8G8B8" : "X8R8G8B8", zfmt == D3DFMT_D16 ? "D16" : zfmt == D3DFMT_D24S8 ? "D24S8" : "D24X8");
    hr = IDirect3D8_CheckDeviceMultiSampleType(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, fmt, windowed,
                                               (D3DMULTISAMPLE_TYPE)type);
    hz = IDirect3D8_CheckDeviceMultiSampleType(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, zfmt, windowed,
                                               (D3DMULTISAMPLE_TYPE)type);
    if (FAILED(hr) || FAILED(hz)) {
        say("SKIP %s: CheckDeviceMultiSampleType says %08lx / Z %08lx (not advertised)", what, hr, hz);
        return;
    }
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = windowed;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;  /* multisampling needs DISCARD */
    pp.BackBufferFormat = fmt;
    pp.BackBufferWidth = windowed ? 128 : FS_W;
    pp.BackBufferHeight = windowed ? 128 : FS_H;
    pp.BackBufferCount = 1;
    pp.hDeviceWindow = hwnd;
    pp.MultiSampleType = (D3DMULTISAMPLE_TYPE)type;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = zfmt;
    if (!windowed) pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (windowed) SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 128, 128, SWP_SHOWWINDOW);
    hr = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                 &dev);
    check(SUCCEEDED(hr), "%s: device with MultiSampleType %lu (%08lx)", what, type, hr);
    if (FAILED(hr)) return;
    pump();
    fsaa_scene(dev, 0, 0, FS_FG);
    IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
    pump();
    fsaa_compare(dev, 0, 0, 128, 128, type, tol, FALSE, what);
    fsaa_edges(dev, what, windowed ? 128 : FS_W, windowed ? 128 : FS_H, tol, TRUE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_MULTISAMPLEANTIALIAS, FALSE);
    fsaa_scene(dev, 0, 0, FS_FG);
    IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
    pump();
    wsprintfA(what2, "%s, MULTISAMPLEANTIALIAS FALSE", what);
    fsaa_compare(dev, 0, 0, 128, 128, type, tol, TRUE, what2);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_MULTISAMPLEANTIALIAS, TRUE);
    fsaa_mask(dev, what, type, TRUE, tol);
    IDirect3DDevice8_Release(dev);
    pump();
}

static void fsaa_tests(void)
{
    HMODULE lib = LoadLibraryA("d3d8.dll");
    CREATE8 create = lib ? (CREATE8)(void *)GetProcAddress(lib, "Direct3DCreate8") : NULL;
    IDirect3D8 *d3d;
    D3DDISPLAYMODE dm;
    D3DFORMAT fmt;
    WNDCLASSA wc;
    HWND hwnd;
    DWORD lv[4] = { 0, 2, 4, 8 };
    int i;
    if (!create || !(d3d = create(D3D_SDK_VERSION))) {
        check(FALSE, "fsaa: Direct3DCreate8");
        return;
    }
    if (FAILED(IDirect3D8_GetAdapterDisplayMode(d3d, D3DADAPTER_DEFAULT, &dm))) dm.Format = D3DFMT_X8R8G8B8;
    fsaa_caps(d3d, dm.Format);
    if (!vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &fs_saved, sizeof fs_saved)) {
        check(FALSE, "fsaa: SETTINGS_GET through nv50core.vxd (error %lu)", GetLastError());
        IDirect3D8_Release(d3d);
        return;
    }
    fs_have_saved = TRUE;
    say("fsaa: settings found: fsaa %lu (gen %lu); put back at the end", (DWORD)fs_saved.fsaa, (DWORD)fs_saved.gen);
    fmt = SUCCEEDED(IDirect3D8_CheckDeviceType(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                                D3DFMT_X8R8G8B8, FALSE)) ? D3DFMT_X8R8G8B8 : D3DFMT_R5G6B5;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "d3d8fsaa";
    wc.hbrBackground = NULL;
    RegisterClassA(&wc);
    hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d8fsaa", "d3d8test fsaa", WS_POPUP | WS_VISIBLE, 0, 0,
                           GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, wc.hInstance, NULL);
    for (i = 0; i < 4; i++) fsaa_forced(d3d, hwnd, fmt, lv[i]);
    fsaa_edges_swvp(d3d, hwnd, fmt, 4);
    /* part (a), with nothing forced: full screen on X8R8G8B8 / D24S8,
     * R5G6B5 / D16 and X8R8G8B8 / D24X8, then windowed on the desktop's format with D16 and
     * D24S8 */
    fsaa_set(0);
    for (i = 1; i < 4; i++) {
        fsaa_explicit(d3d, hwnd, FALSE, fmt, D3DFMT_D24S8, lv[i]);
        fsaa_explicit(d3d, hwnd, FALSE, D3DFMT_R5G6B5, D3DFMT_D16, lv[i]);
        fsaa_explicit(d3d, hwnd, FALSE, fmt, D3DFMT_D24X8, lv[i]);
        fsaa_explicit(d3d, hwnd, FALSE, D3DFMT_A8R8G8B8, D3DFMT_D24S8, lv[i]);
    }
    for (i = 1; i < 4; i++) {
        fsaa_explicit(d3d, hwnd, TRUE, dm.Format, D3DFMT_D16, lv[i]);
        fsaa_explicit(d3d, hwnd, TRUE, dm.Format, D3DFMT_D24S8, lv[i]);
        fsaa_explicit(d3d, hwnd, TRUE, D3DFMT_A8R8G8B8, D3DFMT_D16, lv[i]);
    }
    DestroyWindow(hwnd);
    IDirect3D8_Release(d3d);
    if (fs_have_saved) {
        struct nv50_settings got;
        if (vxd_io(NV50_IOCTL_SETTINGS_SET, &fs_saved, sizeof fs_saved, &got, sizeof got))
            say("fsaa: settings put back: fsaa %lu", (DWORD)got.fsaa);
        else
            check(FALSE, "fsaa: putting the settings back (SETTINGS_SET)");
        fs_have_saved = FALSE;
    }
}

/* ------------------------------------------------------------ transparency antialiasing */

/*
 * `d3d8test taa` (docs/history/plans/transparency-aa-plan.md TA2): with the
 * driver's switch on (NV50_FLAG_TAA) an alpha-tested draw into a target
 * with samples gets alpha to coverage (core/msaa.h nv50_taa). On a
 * full-screen 640x480 device at a forced 2x (not taken: the plain test),
 * 4x and 8x, X8R8G8B8 and R5G6B5, read back with GetFrontBuffer after
 * Present, each pixel against the model: the mix of the samples
 * nv50_ms_a2c_mask covers (the card's masks, docs/hw/3d.md "In OpenGL";
 * the HAL's rows are the window's, top-down), the alpha test replaced and
 * the alpha sharpened first (nv50_taa_sharp_alpha8, by default the
 * derivatives' width from the quad's alphas, or TaaVariant 3's constant
 * width; a pixel whose sharpened alpha lies at half-way may take either
 * level), or plain with TaaVariant 2 (HKLM\Software\W98NV50\nv50, read
 * here as the HAL reads it):
 *   ladder   16 cells of flat diffuse alpha k x 17 under GREATEREQUAL 0x80,
 *            blending off;
 *   texel    a point-sampled A8R8G8B8 texture one texel a pixel, every
 *            alpha (the HAL's anchor);
 *   cutout   a 2 x 2 alpha texture (0 and 1) magnified 16 times with
 *            bilinear filtering: nothing where alpha is 0, everything
 *            where it is 1, the columns' coverage monotone, the half
 *            point within a pixel of alpha 0.5;
 *   layers   the Serious Engine's way: the keyed pass with Z writes,
 *            then ZFUNC EQUAL, the test off, another colour: the same
 *            samples change;
 *   off      the alpha test's binary result where the decision leaves it
 *            alone: ALPHABLENDENABLE with SRCALPHA, ALPHAFUNC LESS,
 *            ALPHAREF 0 (GREATER), MULTISAMPLEANTIALIAS FALSE, the switch
 *            off (a live change: SETTINGS_SET, 300 ms, the next frame),
 *            and at 1x (fsaa app);
 *   mask     MULTISAMPLEMASK ANDed on an explicit 4x type.
 * The settings are put back at the end. Not part of `draw` or the full
 * run (it changes the settings). The scenes start at the screen's
 * top-left corner, so their first row and column are the screen's.
 */
#define TA_BG 0x00204060
#define TA_FG 0x00E0A020
#define TA_L2 0x0040C040
#define TA_W 256
#define TA_H 128

static DWORD ta_img[TA_H][TA_W], ta_want[TA_H][TA_W];
static DWORD ta_alt[TA_H][TA_W];        /* TA_ALT | another colour the pixel may take (a sharpened alpha at
                                         * half-way between two 8-bit values); ta_compare clears it */
#define TA_ALT 0x01000000u
static DWORD ta_variant;

static DWORD ta_reg_variant(void)
{
    HKEY k;
    DWORD v = 0, type = 0, n = sizeof v;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\W98NV50\\nv50", 0, KEY_READ, &k) != ERROR_SUCCESS) return 0;
    if (RegQueryValueExA(k, "TaaVariant", NULL, &type, (BYTE *)&v, &n) != ERROR_SUCCESS || type != REG_DWORD) v = 0;
    RegCloseKey(k);
    return v;
}

static BOOL ta_set(DWORD level, BOOL on)
{
    struct nv50_settings s, got;
    if (!vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &s, sizeof s)) return FALSE;
    s.fsaa = level;
    s.flags = on ? s.flags | NV50_FLAG_TAA : s.flags & ~NV50_FLAG_TAA;
    return vxd_io(NV50_IOCTL_SETTINGS_SET, &s, sizeof s, &got, sizeof got) && got.fsaa == level &&
           (got.flags & NV50_FLAG_TAA) == (on ? NV50_FLAG_TAA : 0u);
}

static DWORD ta_mix(DWORD bg, DWORD fg, DWORD k, DWORD N)
{
    DWORD c, out = 0;
    for (c = 0; c < 24; c += 8) {
        DWORD b = (bg >> c) & 0xFF, f = (fg >> c) & 0xFF;
        out |= ((b * (N - k) + f * k + N / 2) / N) << c;
    }
    return out;
}

static DWORD ta_popc(DWORD v)
{
    DWORD n = 0;
    while (v) { n += v & 1; v >>= 1; }
    return n;
}

/* the samples of window pixel (x, y) an alpha-tested draw of alpha a
 * (GREATEREQUAL 0x80) covers: taa 0 the plain test, else (at 4x and 8x)
 * alpha to coverage instead of the test, of the sharpened alpha (fw8 the
 * quad's fwidth in 8-bit steps for the derivatives' width) or of the
 * plain one (TaaVariant 2) as the variant says; *alt (may be NULL) the
 * other candidate where the sharpened alpha lies at half-way */
static DWORD ta_cover2(DWORD N, DWORD a, int x, int y, BOOL taa, DWORD fw8, DWORD *alt)
{
    DWORD full = (1u << N) - 1u, m, lo;
    u32 hi;
    if (!taa || N < NV50_TAA_MIN_SAMPLES) m = a >= 0x80 ? full : 0;
    else if (!NV50_TAA_VARIANT_IS_REPLACE(ta_variant)) {
        lo = nv50_taa_sharp_alpha8(a, 0x80, nv50_taa_sharp_width(ta_variant), fw8, &hi);
        if (alt) *alt = nv50_ms_a2c_mask(N, hi, (u32)x, (u32)y);
        return nv50_ms_a2c_mask(N, lo, (u32)x, (u32)y);
    } else m = nv50_ms_a2c_mask(N, a, (u32)x, (u32)y);
    if (alt) *alt = m;
    return m;
}

/* ta_want (and ta_alt) at (x, y): the mix of the samples covered of fg over the background */
static void ta_want_cover(int x, int y, DWORD N, DWORD a, BOOL taa, DWORD fw8, DWORD mask, DWORD fg)
{
    DWORD alt, m = ta_cover2(N, a, x, y, taa, fw8, &alt) & mask;
    ta_want[y][x] = ta_mix(TA_BG, fg, ta_popc(m), N);
    alt &= mask;
    if (alt != m) ta_alt[y][x] = TA_ALT | ta_mix(TA_BG, fg, ta_popc(alt), N);
}

/* the texel scene's alpha at window pixel (x, y) */
static DWORD ta_texel(int x, int y)
{
    return (DWORD)((x * 7 + (y - 16) * 29) & 255);
}

static int ta_absdiff(DWORD a, DWORD b)
{
    return a > b ? (int)(a - b) : (int)(b - a);
}

/* the front buffer's TA_W x TA_H top-left pixels into ta_img */
static BOOL ta_grab(IDirect3DDevice8 *dev, const char *what)
{
    IDirect3DSurface8 *img = NULL;
    D3DLOCKED_RECT lr;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN), x, y;
    BOOL ok = FALSE;
    IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
    pump();
    if (FAILED(IDirect3DDevice8_CreateImageSurface(dev, sw, sh, D3DFMT_A8R8G8B8, &img)) || !img) {
        check(FALSE, "%s: CreateImageSurface", what);
        return FALSE;
    }
    if (SUCCEEDED(IDirect3DDevice8_GetFrontBuffer(dev, img)) &&
        SUCCEEDED(IDirect3DSurface8_LockRect(img, &lr, NULL, D3DLOCK_READONLY))) {
        for (y = 0; y < TA_H; y++)
            for (x = 0; x < TA_W; x++) ta_img[y][x] = *(const DWORD *)((const BYTE *)lr.pBits + y * lr.Pitch + x * 4) & 0xFFFFFF;
        IDirect3DSurface8_UnlockRect(img);
        ok = TRUE;
    } else {
        check(FALSE, "%s: GetFrontBuffer", what);
    }
    IDirect3DSurface8_Release(img);
    return ok;
}

/* ta_img against ta_want over [x0, x1) x [y0, y1) */
static void ta_compare(const char *what, int x0, int y0, int x1, int y1, int tol)
{
    int x, y, bad = 0, bx = 0, by = 0;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            if (chan_diff(ta_img[y][x], ta_want[y][x]) > tol &&
                (!(ta_alt[y][x] & TA_ALT) || chan_diff(ta_img[y][x], ta_alt[y][x] & 0xFFFFFF) > tol)) {
                if (!bad) { bx = x; by = y; }
                if (bad < 4) say("     %s: %d,%d is %06lx, want %06lx", what, x, y, ta_img[y][x], ta_want[y][x]);
                bad++;
            }
            ta_alt[y][x] = 0;
        }
    check(bad == 0, "%s: %d of %d pixels off (first %d,%d)", what, bad, (x1 - x0) * (y1 - y0), bx, by);
}

static void ta_state(IDirect3DDevice8 *dev)
{
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_SHADEMODE, D3DSHADE_FLAT);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHATESTENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHAREF, 0x80);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice8_SetTexture(dev, 0, NULL);
    IDirect3DDevice8_SetVertexShader(dev, TLV_FVF);
}

/* the ladder: 16 cells of 16 x 16 at (16 k, y0), alpha k x 17 in fg */
static void ta_ladder(IDirect3DDevice8 *dev, int y0, DWORD fg)
{
    TLV r[6];
    int k;
    for (k = 0; k < 16; k++) {
        DWORD c = (DWORD)(k * 17) << 24 | fg;
        float x0 = 16.0f * k - 0.5f, x1 = x0 + 16.0f, ya = (float)y0 - 0.5f, yb = ya + 16.0f;
        r[0] = tv(x0, ya, c); r[1] = tv(x1, ya, c); r[2] = tv(x0, yb, c);
        r[3] = tv(x1, ya, c); r[4] = tv(x1, yb, c); r[5] = tv(x0, yb, c);
        IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, r, sizeof(TLV));
    }
}

/* the expected ladder at y0 for the sample count, the decision and the
 * mask: the mix of the covered samples (blend: SRCALPHA, the test alone) */
static void ta_ladder_want(int y0, DWORD N, BOOL taa, DWORD mask, BOOL blend)
{
    int x, y;
    for (y = y0; y < y0 + 16; y++)
        for (x = 0; x < 256; x++) {
            DWORD a = (DWORD)(x / 16) * 17;
            if (blend) ta_want[y][x] = a >= 0x80 ? ta_mix(TA_BG, TA_FG, a, 255) : TA_BG;
            else ta_want_cover(x, y, N, a, taa, 0, mask, TA_FG);
        }
}

static IDirect3DTexture8 *ta_texture(IDirect3DDevice8 *dev, int w, int h, int kind)
{
    IDirect3DTexture8 *t = NULL;
    D3DLOCKED_RECT lr;
    int x, y;
    if (FAILED(IDirect3DDevice8_CreateTexture(dev, w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t)) || !t) return NULL;
    if (FAILED(IDirect3DTexture8_LockRect(t, 0, &lr, NULL, 0))) {
        IDirect3DTexture8_Release(t);
        return NULL;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            DWORD a = kind ? (x ? 255u : 0u) : (DWORD)((x * 7 + y * 29) & 255);
            *(DWORD *)((BYTE *)lr.pBits + y * lr.Pitch + x * 4) = a << 24 | TA_FG;
        }
    IDirect3DTexture8_UnlockRect(t, 0);
    return t;
}

static void ta_quad_tex(IDirect3DDevice8 *dev, IDirect3DTexture8 *t, float x0, float y0, float w, float h, BOOL linear)
{
    TTLV q[4];
    int i;
    for (i = 0; i < 4; i++) {
        q[i].x = x0 + ((i & 1) ? w : 0.0f) - 0.5f;
        q[i].y = y0 + ((i & 2) ? h : 0.0f) - 0.5f;
        q[i].z = 0.5f;
        q[i].rhw = 1.0f;
        q[i].c = 0xFFFFFFFF;
        q[i].u = (i & 1) ? 1.0f : 0.0f;
        q[i].v = (i & 2) ? 1.0f : 0.0f;
    }
    IDirect3DDevice8_SetTexture(dev, 0, (IDirect3DBaseTexture8 *)t);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MINFILTER, linear ? D3DTEXF_LINEAR : D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MAGFILTER, linear ? D3DTEXF_LINEAR : D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetVertexShader(dev, TTLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(TTLV));
    IDirect3DDevice8_SetTexture(dev, 0, NULL);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetVertexShader(dev, TLV_FVF);
}

static IDirect3DDevice8 *ta_device(IDirect3D8 *d3d, HWND hwnd, D3DFORMAT fmt, DWORD type, const char *what)
{
    IDirect3DDevice8 *dev = NULL;
    D3DPRESENT_PARAMETERS pp;
    HRESULT hr;
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = FALSE;
    pp.BackBufferWidth = FS_W;
    pp.BackBufferHeight = FS_H;
    pp.BackBufferFormat = fmt;
    pp.BackBufferCount = 1;
    pp.SwapEffect = type ? D3DSWAPEFFECT_DISCARD : D3DSWAPEFFECT_FLIP;
    pp.MultiSampleType = (D3DMULTISAMPLE_TYPE)type;
    pp.hDeviceWindow = hwnd;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D16;
    pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    hr = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                 &dev);
    check(SUCCEEDED(hr), "%s: full-screen device %dx%d, D16 (%08lx)", what, FS_W, FS_H, hr);
    if (FAILED(hr)) return NULL;
    pump();
    return dev;
}

/* one forced level with the switch on: every scene */
static void taa_forced(IDirect3D8 *d3d, HWND hwnd, D3DFORMAT fmt, DWORD level)
{
    IDirect3DDevice8 *dev;
    IDirect3DTexture8 *tx, *cut;
    char what[80], w2[120];
    int tol = (fmt == D3DFMT_R5G6B5 ? 8 : 2) + (level == 8 ? 1 : 0), x, y;
    DWORD N = level ? level : 1, full = (1u << N) - 1u;
    wsprintfA(what, "taa %s %s", level ? (level == 2 ? "2x" : level == 4 ? "4x" : "8x") : "1x (fsaa app)",
              fmt == D3DFMT_R5G6B5 ? "R5G6B5" : "X8R8G8B8");
    if (!ta_set(level, TRUE)) {
        check(FALSE, "%s: SETTINGS_SET fsaa %lu with the switch on", what, level);
        return;
    }
    Sleep(300);
    if (!(dev = ta_device(d3d, hwnd, fmt, 0, what))) return;
    /* ladder (y 0), texel (y 16), cutout (y 80), layers (y 112) */
    tx = ta_texture(dev, 64, 64, 0);
    cut = ta_texture(dev, 2, 2, 1);
    IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, TA_BG, 1.0f, 0);
    if (SUCCEEDED(IDirect3DDevice8_BeginScene(dev))) {
        ta_state(dev);
        ta_ladder(dev, 0, TA_FG);
        if (tx) ta_quad_tex(dev, tx, 0.0f, 16.0f, 64.0f, 64.0f, FALSE);
        if (cut) ta_quad_tex(dev, cut, 80.0f, 16.0f, 32.0f, 32.0f, TRUE);
        /* layers: the keyed pass writes Z, the second pass draws where Z is equal */
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, TRUE);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ZWRITEENABLE, TRUE);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        ta_ladder(dev, 112, TA_FG);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ZFUNC, D3DCMP_EQUAL);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHATESTENABLE, FALSE);
        ta_ladder(dev, 112, TA_L2);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
        IDirect3DDevice8_EndScene(dev);
    }
    if (ta_grab(dev, what)) {
        ta_ladder_want(0, N, TRUE, full, FALSE);
        wsprintfA(w2, "%s ladder (diffuse alpha k x 17, GREATEREQUAL 0x80)", what);
        ta_compare(w2, 0, 0, 256, 16, tol);
        /* the derivatives' width: fwidth from the pixel's quad (even x and
         * row; the texture lies on whole quads) */
        for (y = 16; y < 80; y++)
            for (x = 0; x < 64; x++) {
                int x0 = x & ~1, y0 = y & ~1;
                DWORD fw = (DWORD)(ta_absdiff(ta_texel(x0 + 1, y), ta_texel(x0, y)) + ta_absdiff(ta_texel(x, y0 + 1), ta_texel(x, y0)));
                ta_want_cover(x, y, N, ta_texel(x, y), TRUE, fw, 0xFF, TA_FG);
            }
        wsprintfA(w2, "%s texel (a point-sampled texture's every alpha)", what);
        if (tx) ta_compare(w2, 0, 16, 64, 80, tol);
        else check(FALSE, "%s: CreateTexture", w2);
        /* cutout: alpha (x - 87.5) / 16 clamped (the texel centres at 88 and 104);
         * judged on pairs of columns, the 2 x 2 dither's period */
        {
            int bad = 0, half = -1, mono = 1;
            double prev = -1.0;
            for (x = 80; x < 112; x += 2) {
                double sum = 0.0;
                int c;
                for (y = 16; y < 48; y++)
                    for (c = 0; c < 2; c++) {
                        DWORD v = ta_img[y][x + c];
                        sum += (double)((int)((v >> 16) & 0xFF) - 0x20) / (double)(0xE0 - 0x20);
                        if (x + c <= 87 && chan_diff(v, TA_BG) > tol) bad++;
                        if (x + c >= 104 && chan_diff(v, TA_FG) > tol) bad++;
                    }
                sum /= 64.0;
                if (sum + 0.04 < prev) mono = 0;
                prev = sum;
                if (half < 0 && sum >= 0.5 - 0.04) half = x;
            }
            check(cut && bad == 0 && mono && half >= 94 && half <= 96, "%s cutout (2 x 2 texels magnified 16 times, "
                  "bilinear): %d pixels off where alpha is 0 or 1, the coverage of pairs of columns %s, half covered "
                  "from the pair at %d (alpha 0.5 at 95.5)", what, bad, mono ? "monotone" : "NOT monotone", half);
        }
        for (y = 112; y < 128; y++)
            for (x = 0; x < 256; x++) ta_want_cover(x, y, N, (DWORD)(x / 16) * 17, TRUE, 0, 0xFF, TA_L2);
        wsprintfA(w2, "%s layers (the keyed pass's Z, then ZFUNC EQUAL with the test off)", what);
        ta_compare(w2, 0, 112, 256, 128, tol);
    }
    if (tx) IDirect3DTexture8_Release(tx);
    if (cut) IDirect3DTexture8_Release(cut);
    if (level) {
        /* the cases the decision leaves alone: the plain test, on one ladder each */
        static const struct { const char *n; int blend, func, ref, msaa; } off[4] = {
            { "ALPHABLENDENABLE SRCALPHA/INVSRCALPHA", 1, D3DCMP_GREATEREQUAL, 0x80, 1 },
            { "ALPHAFUNC LESS", 0, D3DCMP_LESS, 0x80, 1 },
            { "ALPHAREF 0, GREATER", 0, D3DCMP_GREATER, 0, 1 },
            { "MULTISAMPLEANTIALIAS FALSE", 0, D3DCMP_GREATEREQUAL, 0x80, 0 } };
        int i;
        IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, TA_BG, 1.0f, 0);
        if (SUCCEEDED(IDirect3DDevice8_BeginScene(dev))) {
            ta_state(dev);
            for (i = 0; i < 4; i++) {
                IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, off[i].blend);
                IDirect3DDevice8_SetRenderState(dev, D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
                IDirect3DDevice8_SetRenderState(dev, D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
                IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHAFUNC, off[i].func);
                IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHAREF, off[i].ref);
                IDirect3DDevice8_SetRenderState(dev, D3DRS_MULTISAMPLEANTIALIAS, off[i].msaa);
                ta_ladder(dev, 16 * i, TA_FG);
            }
            IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE);
            IDirect3DDevice8_SetRenderState(dev, D3DRS_MULTISAMPLEANTIALIAS, TRUE);
            IDirect3DDevice8_EndScene(dev);
        }
        if (ta_grab(dev, what))
            for (i = 0; i < 4; i++) {
                for (y = 16 * i; y < 16 * i + 16; y++)
                    for (x = 0; x < 256; x++) {
                        DWORD a = (DWORD)(x / 16) * 17;
                        BOOL pass = off[i].func == D3DCMP_LESS ? a < 0x80 : off[i].func == D3DCMP_GREATER ? a > 0
                                                                                                           : a >= 0x80;
                        ta_want[y][x] = !pass ? TA_BG : off[i].blend ? ta_mix(TA_BG, TA_FG, a, 255) : TA_FG;
                    }
                wsprintfA(w2, "%s off: %s (the alpha test alone)", what, off[i].n);
                ta_compare(w2, 0, 16 * i, 256, 16 * i + 16, tol);
            }
        /* a live change: the switch off between two frames */
        if (!ta_set(level, FALSE)) {
            check(FALSE, "%s: SETTINGS_SET with the switch off", what);
        } else {
            Sleep(300);
            IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, TA_BG, 1.0f, 0);
            if (SUCCEEDED(IDirect3DDevice8_BeginScene(dev))) {
                ta_state(dev);
                ta_ladder(dev, 0, TA_FG);
                IDirect3DDevice8_EndScene(dev);
            }
            if (ta_grab(dev, what)) {
                ta_ladder_want(0, N, FALSE, full, FALSE);
                wsprintfA(w2, "%s off: the switch turned off while the device runs (the next frame after 300 ms)", what);
                ta_compare(w2, 0, 0, 256, 16, tol);
            }
            ta_set(level, TRUE);
        }
    }
    IDirect3DDevice8_Release(dev);
    pump();
}

/* MULTISAMPLEMASK on the application's own 4x type: ANDed with the coverage */
static void taa_explicit(IDirect3D8 *d3d, HWND hwnd, D3DFORMAT fmt)
{
    IDirect3DDevice8 *dev;
    char what[80];
    int tol = fmt == D3DFMT_R5G6B5 ? 8 : 2;
    wsprintfA(what, "taa explicit 4x %s, MULTISAMPLEMASK 05", fmt == D3DFMT_R5G6B5 ? "R5G6B5" : "X8R8G8B8");
    if (FAILED(IDirect3D8_CheckDeviceMultiSampleType(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, fmt, FALSE,
                                                     D3DMULTISAMPLE_4_SAMPLES))) {
        say("SKIP %s: 4x not offered", what);
        return;
    }
    if (!ta_set(0, TRUE)) {
        check(FALSE, "%s: SETTINGS_SET fsaa app with the switch on", what);
        return;
    }
    Sleep(300);
    if (!(dev = ta_device(d3d, hwnd, fmt, 4, what))) return;
    IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, TA_BG, 1.0f, 0);
    if (SUCCEEDED(IDirect3DDevice8_BeginScene(dev))) {
        ta_state(dev);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_MULTISAMPLEMASK, 0x5);
        ta_ladder(dev, 0, TA_FG);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_MULTISAMPLEMASK, 0xFFFFFFFF);
        ta_ladder(dev, 16, TA_FG);
        IDirect3DDevice8_EndScene(dev);
    }
    if (ta_grab(dev, what)) {
        ta_ladder_want(0, 4, TRUE, 0x5, FALSE);
        ta_compare(what, 0, 0, 256, 16, tol);
        ta_ladder_want(16, 4, TRUE, 0xF, FALSE);
        ta_compare("taa explicit 4x: the ladder on the application's own samples", 0, 16, 256, 32, tol);
    }
    IDirect3DDevice8_Release(dev);
    pump();
}

static void taa_tests(void)
{
    HMODULE lib = LoadLibraryA("d3d8.dll");
    CREATE8 create = lib ? (CREATE8)(void *)GetProcAddress(lib, "Direct3DCreate8") : NULL;
    IDirect3D8 *d3d;
    WNDCLASSA wc;
    HWND hwnd;
    struct nv50_settings saved, got;
    static const DWORD lv[4] = { 2, 4, 8, 0 };
    D3DFORMAT fm[2];
    int i, f;
    if (!create || !(d3d = create(D3D_SDK_VERSION))) {
        check(FALSE, "taa: Direct3DCreate8");
        return;
    }
    if (!vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &saved, sizeof saved)) {
        check(FALSE, "taa: SETTINGS_GET through nv50core.vxd (error %lu)", GetLastError());
        IDirect3D8_Release(d3d);
        return;
    }
    ta_variant = ta_reg_variant();
    say("taa: settings found: fsaa %lu, taa %s; TaaVariant %lx (the model: the test replaced, the alpha %s, at 4x and 8x); "
        "put back at the end", (DWORD)saved.fsaa, saved.flags & NV50_FLAG_TAA ? "on" : "off", ta_variant,
        NV50_TAA_VARIANT_IS_REPLACE(ta_variant) ? "plain" : "sharpened");
    fm[0] = SUCCEEDED(IDirect3D8_CheckDeviceType(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, D3DFMT_X8R8G8B8,
                                                  FALSE)) ? D3DFMT_X8R8G8B8 : D3DFMT_R5G6B5;
    fm[1] = D3DFMT_R5G6B5;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "d3d8taa";
    RegisterClassA(&wc);
    hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d8taa", "d3d8test taa", WS_POPUP | WS_VISIBLE, 0, 0,
                           GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, wc.hInstance, NULL);
    for (f = 0; f < 2; f++) {
        for (i = 0; i < 4; i++) taa_forced(d3d, hwnd, fm[f], lv[i]);
        taa_explicit(d3d, hwnd, fm[f]);
    }
    DestroyWindow(hwnd);
    IDirect3D8_Release(d3d);
    if (vxd_io(NV50_IOCTL_SETTINGS_SET, &saved, sizeof saved, &got, sizeof got))
        say("taa: settings put back: fsaa %lu, taa %s", (DWORD)got.fsaa, got.flags & NV50_FLAG_TAA ? "on" : "off");
    else
        check(FALSE, "taa: putting the settings back (SETTINGS_SET)");
}

void WINAPI start(void)
{
    const char *cl = GetCommandLineA();
    if (lstrlenA(cl) >= 4 && lstrcmpiA(cl + lstrlenA(cl) - 4, "fsaa") == 0) {
        say("start: fsaa (T10: multisampling, forced and explicit)");
        fsaa_tests();
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 4 && lstrcmpiA(cl + lstrlenA(cl) - 4, " taa") == 0) {
        say("start: taa (transparency antialiasing: alpha to coverage on alpha-tested draws)");
        taa_tests();
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 5 && lstrcmpiA(cl + lstrlenA(cl) - 5, "aniso") == 0) {
        say("start: aniso (T9: anisotropic filtering)");
        g_only_aniso = TRUE;
        tests();
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 6 && lstrcmpiA(cl + lstrlenA(cl) - 6, "limits") == 0) {
        say("start: limits (4096x4096 textures, MaxTextureRepeat, GetAvailableTextureMem)");
        g_only_limits = TRUE;
        tests();
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 6 && lstrcmpiA(cl + lstrlenA(cl) - 6, "volume") == 0) {
        say("start: volume (volume textures)");
        g_only_volume = TRUE;
        tests();
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 8 && lstrcmpiA(cl + lstrlenA(cl) - 8, "textures") == 0) {
        say("start: textures (more live textures than TIC entries, more copies than the GPU's budget)");
        g_only_textures = TRUE;
        tests();
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 8 && lstrcmpiA(cl + lstrlenA(cl) - 8, "palprobe") == 0) {
        say("start: palprobe (what reaches the HAL of D3DFMT_P8 textures and their palettes)");
        g_only_p8 = TRUE;
        p8_probe = TRUE;
        p8_switch(TRUE);
        tests();
        p8_switch(FALSE);
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 3 && lstrcmpiA(cl + lstrlenA(cl) - 3, " p8") == 0) {
        say("start: p8 (D3DFMT_P8 textures and their palettes)");
        g_only_p8 = TRUE;
        p8_switch(TRUE);
        tests();
        p8_switch(FALSE);
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 6 && lstrcmpiA(cl + lstrlenA(cl) - 6, "trails") == 0) {
        say("start: trails (a lockable back buffer read every frame into a texture, timed)");
        trails_tests();
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 6 && lstrcmpiA(cl + lstrlenA(cl) - 6, " video") == 0) {
        say("start: video (six textures given a whole new picture and drawn every frame over a depth buffer never cleared, "
            "as Max Payne 2's videos)");
        video_tests();
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 6 && lstrcmpiA(cl + lstrlenA(cl) - 6, " stale") == 0) {
        say("start: stale (a new full-screen flip chain and one after a Reset are black before the first draw)");
        stale_tests();
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 4 && lstrcmpiA(cl + lstrlenA(cl) - 4, "exit") == 0) {
        say("start: exit (a full-screen device's last draws and GDI's repaint)");
        exit_tests();
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 4 && lstrcmpiA(cl + lstrlenA(cl) - 4, "draw") == 0) {
        /* the drawing tests only: no Present pacing (it changes the
         * driver's vsync settings), no forced anisotropy (T9's second
         * half sets the tab's level) and no full-screen device, so that
         * another program can draw beside it */
        say("start: draw (D7 and phase 6 without T3's pacing, T9's forced level and the full-screen exit)");
        g_no_settings = TRUE;
        tests();
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    if (lstrlenA(cl) >= 7 && lstrcmpiA(cl + lstrlenA(cl) - 7, "present") == 0) {
        say("start: present (T3: Present's rate per interval and vsync setting)");
        present_tests();
        say("done: %d failure(s), %d known failure(s)", fails, fails_known);
        ExitProcess(fails != 0);
    }
    say("start (D7: the DX8 path; phase 6: shaders; T3: Present's rate)");
    tests();
    present_tests();
    trails_tests();
    video_tests();
    stale_tests();
    exit_tests();
    say("done: %d failure(s), %d known failure(s) (marked \"FAIL(known: ...)\", expected today)", fails, fails_known);
    ExitProcess(fails != 0);
}
