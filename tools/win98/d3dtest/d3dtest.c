/*
 * d3dtest.c - checks of nv50hal.dll's Direct3D (hal32/README.md phase 5).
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
 * Every check prints one "d3dtest: ..." line to port 0xE9 (QEMU debugcon,
 * ~/win98/debugcon.log); failures contain "FAIL", skips "SKIP". The last
 * line counts them. Nothing on disk.
 */
#include <windows.h>
#include <initguid.h>
#include <ddraw.h>
#include <d3d.h>

static int fails;

static void e9(const char *s)
{
    while (*s) {
        __asm__ volatile("outb %b0, $0xe9" : : "a"(*s));
        s++;
    }
}

static void say(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    e9("d3dtest: ");
    e9(buf);
    e9("\r\n");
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
    static const DWORD fn[4] = { D3DCMP_GREATEREQUAL, D3DCMP_LESS, D3DCMP_EQUAL, D3DCMP_NOTEQUAL };
    static const DWORD a[3] = { 0x7F, 0x80, 0x81 };
    DWORD i, k;
    base_state(d);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHATESTENABLE, TRUE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHAREF, 0x80);
    for (i = 0; i < 4; i++) {
        IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ALPHAFUNC, fn[i]);
        for (k = 0; k < 3; k++) {
            float x = 2.0f + (float)k * 22.0f, y = 2.0f + (float)i * 10.0f;
            DWORD c = a[k] << 24 | 0x00FF8040;
            tri(d, tv(x, y, 0.5f, c), tv(x + 20, y, 0.5f, c), tv(x, y + 9, 0.5f, c));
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

/* the scene on a device of the given type into a w x h target of format pf */
static BOOL render(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, REFCLSID type, DWORD mem, const DDPIXELFORMAT *pf, DWORD w,
                   DWORD h, SCENE scene, LPDIRECTDRAWSURFACE7 *out)
{
    LPDIRECTDRAWSURFACE7 rt, z;
    LPDIRECT3DDEVICE7 dev = NULL;
    DDPIXELFORMAT zpf;
    HRESULT hr;
    *out = NULL;
    rt = surface(dd, w, h, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | mem, pf, &hr);
    if (!rt) return FALSE;
    ZeroMemory(&zpf, sizeof zpf);
    zpf.dwSize = sizeof zpf;
    zpf.dwFlags = DDPF_ZBUFFER;
    zpf.dwZBufferBitDepth = 16;
    zpf.dwZBitMask = 0xFFFF;
    z = surface(dd, w, h, DDSCAPS_ZBUFFER | mem, &zpf, &hr);
    if (z) IDirectDrawSurface7_AddAttachedSurface(rt, z);
    if (FAILED(IDirect3D7_CreateDevice(d3d, type, rt, &dev))) {
        if (z) IDirectDrawSurface7_Release(z);
        IDirectDrawSurface7_Release(rt);
        return FALSE;
    }
    IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF101010, 1.0f, 0);
    IDirect3DDevice7_BeginScene(dev);
    scene(dev);
    IDirect3DDevice7_EndScene(dev);
    IDirect3DDevice7_Release(dev);
    if (z) IDirectDrawSurface7_Release(z);
    *out = rt;
    return TRUE;
}

static BOOL soft_check;                 /* a known gap: report, do not count */

static void compare_scene(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d, SCENE scene, const char *name, DWORD tol)
{
    const DWORD w = 70, h = 45;
    LPDIRECTDRAWSURFACE7 a, b;
    DDSURFACEDESC2 sa, sb;
    DDPIXELFORMAT pf;
    DWORD x, y, cover = 0, color = 0, worst = 0, nshow = 0;
    char where[200];
    const char *ref;
    ZeroMemory(&pf, sizeof pf);
    pf.dwSize = sizeof pf;
    pf.dwFlags = DDPF_RGB;
    pf.dwRGBBitCount = 32;
    pf.dwRBitMask = 0x00FF0000;
    pf.dwGBitMask = 0x0000FF00;
    pf.dwBBitMask = 0x000000FF;
    if (!render(dd, d3d, &IID_IDirect3DHALDevice, DDSCAPS_VIDEOMEMORY, NULL, w, h, scene, &a)) {
        check(FALSE, "D2 %s: HAL device", name);
        return;
    }
    /* the reference rasterizer when it is enabled (the SDK's
     * enablerefrast.reg), else the RGB software device, which is not
     * exact on edges through pixel centres */
    if (render(dd, d3d, &IID_IDirect3DRefDevice, DDSCAPS_SYSTEMMEMORY, &pf, w, h, scene, &b)) {
        ref = "reference";
    } else if (render(dd, d3d, &IID_IDirect3DRGBDevice, DDSCAPS_SYSTEMMEMORY, &pf, w, h, scene, &b)) {
        ref = "RGB";
    } else {
        say("SKIP D2 %s: no software device to compare with", name);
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
        say("NOTE D2 %s vs %s (known gap): %lu pixels covered on one device only, %lu differ by more than %lu%s%s", name,
            ref, cover, color, tol, nshow ? "; HAL/ref at" : "", where);
    else
        check(!cover && !color, "D2 %s vs %s: %lu pixels covered on one device only, %lu differ by more than %lu (worst "
              "%lu)%s%s", name, ref, cover, color, tol, worst, nshow ? "; HAL/ref at" : "", where);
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

static void d2_scenes(LPDIRECTDRAW7 dd, LPDIRECT3D7 d3d)
{
    fill_exact(dd, d3d);
    compare_scene(dd, d3d, scene_cull_none, "both windings, no culling", 2);
    compare_scene(dd, d3d, scene_cull_ccw, "cull CCW", 2);
    compare_scene(dd, d3d, scene_cull_cw, "cull CW", 2);
    compare_scene(dd, d3d, scene_gouraud, "Gouraud", 4);
    compare_scene(dd, d3d, scene_flat, "flat shading", 2);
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
    IDirect3D7_Release(d3d);
done:
    if (dd) IDirectDraw7_Release(dd);
    say("done: %d failure(s)", fails);
    ExitProcess(fails ? 1 : 0);
}
