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
    IDirect3D7_Release(d3d);
done:
    if (dd) IDirectDraw7_Release(dd);
    say("done: %d failure(s)", fails);
    ExitProcess(fails ? 1 : 0);
}
