/* SPDX-License-Identifier: MIT */
/*
 * gammatest.c - the display's gamma ramp through every Win98 API that sets
 * one (hal32/design.md "9. Gamma", api.h GAMMA_*).
 *
 *   gammatest          gdi, ddraw, d3d8, crash (below), in that order
 *   gammatest gdi      GDI's SetDeviceGammaRamp on the desktop as it is
 *   gammatest ddraw    IDirectDrawGammaControl, exclusive 640x480 at 8/16/32 bpp
 *   gammatest d3d8     IDirect3DDevice8::SetGammaRamp, full screen 640x480 at 32 and 16 bpp
 *   gammatest crash    a child sets a ramp through Direct3D 8 and kills itself:
 *                      the identity must be back once it is gone
 *   gammatest hold     GDI: the half ramp for 20 s (a long look on the capture card)
 *
 * Every API step: the ramp is set, read back through the API's own Get
 * (exact words), then nv50core.vxd is asked what it holds (GAMMA_GET: the
 * ramp and NV50_GAMMAF_ON) and what the hardware does (GAMMA_LUT: head
 * 0's armed BASE_LUT_LO must have ENABLE and, at 16/32 bpp, HIRES; the
 * table it points at must hold each entry as nouveau's
 * drm_color_lut_extract(v, 11) << 3, computed here independently). Two
 * ramps, each held 3 s with a "HOLD" line for the capture card:
 *   half      every colour at half output (white shows as 128,128,128)
 *   channels  red as it is, green at half, blue off (white shows yellow-ish
 *             128 green: 255,128,0; a grey ramp turns orange)
 * Then the identity through the same API, and the VxD must show the LUT
 * off again at 16/32 bpp (or the palette alone at 8). DirectDraw and
 * Direct3D: what the runtime does when the application releases without
 * restoring the ramp is reported ("after release ...": open for d3d8,
 * docs/ddi/questions-settled.md 26), not judged.
 *
 * The caps (DDCAPS2_PRIMARYGAMMA, D3DCAPS2_FULLSCREENGAMMA) are logged;
 * an API refusing a ramp without its cap is a "skip", with the cap a FAIL.
 *
 * Every check prints one "gammatest: ..." line where the driver logs
 * (common/tlog.h: port 0xE9 in the VM, $VM_DIR/debugcon.log; the VxD's
 * ring on a PC, NVLOG.EXE); failures contain "FAIL". The last line counts
 * them. Nothing on disk.
 */
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <ddraw.h>
#include <d3d8.h>
#include "nv50core/api.h"
#include "../common/tlog.h"

#define HOLD_MS 3000
#ifndef D3DSGR_NO_CALIBRATION
#define D3DSGR_NO_CALIBRATION 0x00000000L   /* d3d8.h of the DX8 SDK; MinGW's lacks it */
#endif

static int fails, skips;
static HANDLE vxd = INVALID_HANDLE_VALUE;
static HWND wnd;

/* no C runtime: GCC turns zeroing loops and struct copies into calls */
void *memset(void *d, int c, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    while (n--) *p++ = (BYTE)c;
    return d;
}

void *memcpy(void *d, const void *s, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    const BYTE *q = (const BYTE *)s;
    while (n--) *p++ = *q++;
    return d;
}

static void say(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    tlog_say("gammatest: ", buf);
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

/* ---------------------------------------------------------------- ramps */

struct ramp { WORD w[768]; };           /* GDI's WORD[3][256], DDGAMMARAMP, D3DGAMMARAMP */

enum { RAMP_IDENTITY, RAMP_HALF, RAMP_CHANNELS };
static const char *ramp_name[] = { "identity", "half", "channels" };

static void ramp_make(struct ramp *r, int kind)
{
    DWORD i;
    for (i = 0; i < 256; i++) {
        switch (kind) {
        case RAMP_HALF:
            r->w[i] = r->w[256 + i] = r->w[512 + i] = (WORD)(i * 128);
            break;
        case RAMP_CHANNELS:
            r->w[i] = (WORD)(i * 257);
            r->w[256 + i] = (WORD)(i * 128);
            r->w[512 + i] = 0;
            break;
        default:
            r->w[i] = r->w[256 + i] = r->w[512 + i] = (WORD)(i * 257);
        }
    }
}

/* the first word that differs, -1 when none */
static int ramp_diff(const struct ramp *a, const struct ramp *b)
{
    int i;
    for (i = 0; i < 768; i++) if (a->w[i] != b->w[i]) return i;
    return -1;
}

/* nouveau's head507d_olut_load: drm_color_lut_extract(v, 11) << 3 */
static WORD lut_word(DWORD v)
{
    v = (v + 16) >> 5;
    if (v > 0x7ff) v = 0x7ff;
    return (WORD)(v << 3);
}

/* ---------------------------------------------------------------- nv50core.vxd */

static BOOL vxd_io(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
    DWORD got;
    if (vxd == INVALID_HANDLE_VALUE) return FALSE;
    return DeviceIoControl(vxd, code, in, in_size, out, out_size, &got, NULL);
}

static BOOL vxd_open(void)
{
    struct nv50_info info;
    vxd = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (vxd == INVALID_HANDLE_VALUE) {
        check(FALSE, "nv50core.vxd opened (error %lu)", GetLastError());
        return FALSE;
    }
    ZeroMemory(&info, sizeof info);
    if (!vxd_io(NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info) || info.api_version != NV50CORE_API_VERSION) {
        check(FALSE, "nv50core.vxd: API version %lu (gammatest built for %u)", info.api_version, NV50CORE_API_VERSION);
        return FALSE;
    }
    say("info: display state %lu, %lux%lux%lu, heads %lx", info.disp_state, info.fb_width, info.fb_height, info.fb_bpp,
        info.disp_heads);
    return TRUE;
}

/* what the VxD holds and the hardware shows for ramp `want` at `bpp` */
static void vxd_expect(const char *api, const struct ramp *want, BOOL on, DWORD bpp)
{
    static struct nv50_gamma g;
    static struct nv50_gamma_lut_out lo;
    struct ramp got;
    DWORD k, bad = 0, first = 0;
    int d;
    Sleep(100);                         /* the UPDATE is taken at the next vertical blank */
    if (!vxd_io(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g)) {
        check(FALSE, "%s: VxD GAMMA_GET (error %lu: a VxD without the gamma calls?)", api, GetLastError());
        return;
    }
    memcpy(got.w, g.ramp, sizeof got.w);
    d = ramp_diff(&got, want);
    check(d < 0, "%s: the VxD holds the ramp set (first difference at word %d)", api, d);
    check(((g.flags & NV50_GAMMAF_ON) != 0) == on && (g.flags & NV50_GAMMAF_NATIVE),
          "%s: VxD flags %lx (want %s, native), heads %lx", api, g.flags, on ? "ON" : "not ON", g.heads);
    if (!vxd_io(NV50_IOCTL_GAMMA_LUT, NULL, 0, &lo, sizeof lo)) {
        check(FALSE, "%s: VxD GAMMA_LUT (error %lu)", api, GetLastError());
        return;
    }
    say("%s: head 0 armed LUT_LO %08lx LUT_HI %08lx ctxdma %08lx; head 1 %08lx %08lx %08lx; mode %lu bpp, heads %lx", api,
        lo.lut_lo[0], lo.lut_hi[0], lo.lut_ctxdma[0], lo.lut_lo[1], lo.lut_hi[1], lo.lut_ctxdma[1], lo.bpp, lo.heads);
    check(lo.bpp == bpp, "%s: the VxD's mode is %lu bpp (want %lu)", api, lo.bpp, bpp);
    if (bpp == 8) {
        check((lo.lut_lo[0] & 0xc0000000u) == 0x80000000u, "%s: 8 bpp: head 0's LUT on, LORES (the palette%s)", api,
              on ? " through the ramp" : " alone");
        return;
    }
    if (!on) {
        check(!(lo.lut_lo[0] & 0x80000000u), "%s: %lu bpp: head 0's LUT off again", api, bpp);
        return;
    }
    check((lo.lut_lo[0] & 0xc0000000u) == 0xc0000000u, "%s: %lu bpp: head 0's LUT on, HIRES", api, bpp);
    check(lo.table_ok && lo.table_offset == lo.lut_hi[0] << 8, "%s: head 0 reads the driver's table at VRAM %08lx",
          api, lo.table_offset);
    if (!lo.table_ok) return;
    for (k = 0; k < 257; k++) {
        DWORD e = k < 256 ? k : 255;
        WORD r = (WORD)(lo.table[2 * k] & 0xffff), gg = (WORD)(lo.table[2 * k] >> 16), b = (WORD)(lo.table[2 * k + 1] & 0xffff);
        if (r != lut_word(want->w[e]) || gg != lut_word(want->w[256 + e]) || b != lut_word(want->w[512 + e])) {
            if (!bad++) first = k;
        }
    }
    check(!bad, "%s: the table's 257 entries are the ramp as 11 bits << 3 (%lu wrong, first %lu: %04lx %04lx %04lx)", api,
          bad, first, lo.table[2 * first] & 0xffff, lo.table[2 * first] >> 16, lo.table[2 * first + 1] & 0xffff);
}

static void hold(const char *api, int kind, DWORD bpp)
{
    MSG msg;
    DWORD t0 = GetTickCount();
    say("HOLD %s: ramp \"%s\" at %lu bpp for %u ms (capture now: %s)", api, ramp_name[kind], bpp, HOLD_MS,
        kind == RAMP_HALF ? "white -> 128,128,128" : "white -> 255,128,0, a grey ramp orange");
    while (GetTickCount() - t0 < HOLD_MS) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        Sleep(20);
    }
}

/* ---------------------------------------------------------------- the window */

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    return DefWindowProcA(h, m, wp, lp);
}

/* a full-screen window with a grey ramp (16 bands), white at the right */
static void paint_ramp(HDC dc, int w, int h)
{
    int i;
    for (i = 0; i < 16; i++) {
        RECT rc;
        HBRUSH b = CreateSolidBrush(RGB(i * 17, i * 17, i * 17));
        rc.left = i * w / 16; rc.right = (i + 1) * w / 16; rc.top = 0; rc.bottom = h;
        FillRect(dc, &rc, b);
        DeleteObject(b);
    }
}

static void window_make(void)
{
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "gammatest";
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClassA(&wc);
    wnd = CreateWindowExA(WS_EX_TOPMOST, "gammatest", "gammatest", WS_POPUP | WS_VISIBLE, 0, 0,
                          GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, wc.hInstance, NULL);
}

static void window_ramp(void)
{
    HDC dc = GetDC(wnd);
    RECT rc;
    GetClientRect(wnd, &rc);
    paint_ramp(dc, rc.right, rc.bottom);
    ReleaseDC(wnd, dc);
    GdiFlush();
}

/* ---------------------------------------------------------------- GDI */

static void gdi_tests(DWORD hold_ms)
{
    HDC dc = GetDC(NULL);
    struct ramp saved, r, got;
    DWORD bpp = (DWORD)GetDeviceCaps(dc, BITSPIXEL);
    int kinds[2] = { RAMP_HALF, RAMP_CHANNELS }, i, d;
    say("gdi: desktop %dx%d at %lu bpp", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), bpp);
    window_make();
    window_ramp();
    ZeroMemory(&saved, sizeof saved);
    if (!GetDeviceGammaRamp(dc, saved.w)) {
        check(FALSE, "gdi: GetDeviceGammaRamp (nv50.drv without C1_GAMMA_RAMP: the VBE path, or an older driver)");
        ReleaseDC(NULL, dc);
        DestroyWindow(wnd);
        return;
    }
    ramp_make(&r, RAMP_IDENTITY);
    d = ramp_diff(&saved, &r);
    say("gdi: the ramp before: %s (R %04x %04x, G %04x %04x, B %04x %04x at 128/255)", d < 0 ? "the identity" : "NOT the identity",
        saved.w[128], saved.w[255], saved.w[384], saved.w[511], saved.w[640], saved.w[767]);
    for (i = 0; i < 2; i++) {
        ramp_make(&r, kinds[i]);
        check(SetDeviceGammaRamp(dc, r.w), "gdi: SetDeviceGammaRamp \"%s\"", ramp_name[kinds[i]]);
        ZeroMemory(&got, sizeof got);
        d = GetDeviceGammaRamp(dc, got.w) ? ramp_diff(&got, &r) : -2;
        check(d == -1, "gdi: GetDeviceGammaRamp answers \"%s\" (first difference at word %d; -2: the call failed)",
              ramp_name[kinds[i]], d);
        vxd_expect("gdi", &r, TRUE, bpp);
        if (hold_ms > HOLD_MS && i == 0) {
            say("HOLD gdi: ramp \"half\" for %lu ms", hold_ms);
            Sleep(hold_ms);
            break;
        }
        hold("gdi", kinds[i], bpp);
    }
    ramp_make(&r, RAMP_IDENTITY);
    check(SetDeviceGammaRamp(dc, r.w), "gdi: SetDeviceGammaRamp identity");
    vxd_expect("gdi identity", &r, FALSE, bpp);
    if (ramp_diff(&saved, &r) >= 0) {
        check(SetDeviceGammaRamp(dc, saved.w), "gdi: the ramp from before put back");
    }
    ReleaseDC(NULL, dc);
    DestroyWindow(wnd);
}

/* ---------------------------------------------------------------- DirectDraw */

static void ddraw_one(DWORD bpp)
{
    LPDIRECTDRAW dd = NULL;
    LPDIRECTDRAWSURFACE prim = NULL;
    LPDIRECTDRAWGAMMACONTROL gc = NULL;
    DDSURFACEDESC sd;
    DDCAPS hal, hel;
    struct ramp saved, r, got;
    static struct nv50_gamma g;
    BOOL cap;
    HRESULT hr;
    int kinds[2] = { RAMP_HALF, RAMP_CHANNELS }, i, d;
    char api[32];
    wsprintfA(api, "ddraw %lu bpp", bpp);
    hr = DirectDrawCreate(NULL, &dd, NULL);
    if (FAILED(hr)) { check(FALSE, "%s: DirectDrawCreate (%08lx)", api, hr); return; }
    ZeroMemory(&hal, sizeof hal); hal.dwSize = sizeof hal;
    ZeroMemory(&hel, sizeof hel); hel.dwSize = sizeof hel;
    IDirectDraw_GetCaps(dd, &hal, &hel);
    cap = (hal.dwCaps2 & DDCAPS2_PRIMARYGAMMA) != 0;
    say("%s: caps: DDCAPS2_PRIMARYGAMMA %s (HAL dwCaps2 %08lx, HEL %08lx)", api, cap ? "set" : "clear", hal.dwCaps2,
        hel.dwCaps2);
    window_make();
    hr = IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    if (SUCCEEDED(hr)) hr = IDirectDraw_SetDisplayMode(dd, 640, 480, bpp);
    if (FAILED(hr)) { check(FALSE, "%s: exclusive 640x480 (%08lx)", api, hr); goto out; }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    hr = IDirectDraw_CreateSurface(dd, &sd, &prim, NULL);
    if (FAILED(hr)) { check(FALSE, "%s: primary (%08lx)", api, hr); goto out; }
    window_ramp();
    hr = IDirectDrawSurface_QueryInterface(prim, &IID_IDirectDrawGammaControl, (void **)&gc);
    if (FAILED(hr)) {
        if (cap) check(FALSE, "%s: QueryInterface(IDirectDrawGammaControl) with the cap set (%08lx)", api, hr);
        else { skips++; say("skip %s: no IDirectDrawGammaControl without DDCAPS2_PRIMARYGAMMA (%08lx)", api, hr); }
        goto out;
    }
    ZeroMemory(&saved, sizeof saved);
    hr = IDirectDrawGammaControl_GetGammaRamp(gc, 0, (LPDDGAMMARAMP)saved.w);
    say("%s: GetGammaRamp before: %08lx, R %04x at 255", api, hr, saved.w[255]);
    for (i = 0; i < 2; i++) {
        ramp_make(&r, kinds[i]);
        hr = IDirectDrawGammaControl_SetGammaRamp(gc, 0, (LPDDGAMMARAMP)r.w);
        if (FAILED(hr) && !cap) {
            skips++;
            say("skip %s: SetGammaRamp refused without DDCAPS2_PRIMARYGAMMA (%08lx)", api, hr);
            goto out;
        }
        check(SUCCEEDED(hr), "%s: SetGammaRamp \"%s\" (%08lx)", api, ramp_name[kinds[i]], hr);
        ZeroMemory(&got, sizeof got);
        hr = IDirectDrawGammaControl_GetGammaRamp(gc, 0, (LPDDGAMMARAMP)got.w);
        d = SUCCEEDED(hr) ? ramp_diff(&got, &r) : -2;
        check(d == -1, "%s: GetGammaRamp answers \"%s\" (%08lx, first difference at word %d)", api, ramp_name[kinds[i]], hr, d);
        vxd_expect(api, &r, TRUE, bpp);
        hold(api, kinds[i], bpp);
    }
    ramp_make(&r, RAMP_IDENTITY);
    hr = IDirectDrawGammaControl_SetGammaRamp(gc, 0, (LPDDGAMMARAMP)r.w);
    check(SUCCEEDED(hr), "%s: SetGammaRamp identity (%08lx)", api, hr);
    vxd_expect(api, &r, FALSE, bpp);
    /* the runtime and a ramp left on at release (no Set of the identity) */
    ramp_make(&r, RAMP_HALF);
    IDirectDrawGammaControl_SetGammaRamp(gc, 0, (LPDDGAMMARAMP)r.w);
    IDirectDrawGammaControl_Release(gc);
    gc = NULL;
    IDirectDrawSurface_Release(prim);
    prim = NULL;
    Sleep(100);
    ZeroMemory(&g, sizeof g);
    vxd_io(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g);
    say("%s: after release of the primary with \"half\" set: the VxD's ramp is %s (DirectDraw %s it)", api,
        (g.flags & NV50_GAMMAF_ON) ? "still on" : "the identity", (g.flags & NV50_GAMMAF_ON) ? "did not restore" : "restored");
out:
    if (gc) IDirectDrawGammaControl_Release(gc);
    if (prim) IDirectDrawSurface_Release(prim);
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    IDirectDraw_Release(dd);
    DestroyWindow(wnd);
    ZeroMemory(&g, sizeof g);
    vxd_io(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g);
    check(!(g.flags & NV50_GAMMAF_ON), "%s: back on the desktop the ramp is the identity (VxD flags %lx)", api, g.flags);
}

/* ---------------------------------------------------------------- Direct3D 8 */

typedef IDirect3D8 *(WINAPI *CREATE8)(UINT);

static IDirect3DDevice8 *d3d8_device(IDirect3D8 *d3d, D3DFORMAT fmt, const char *api)
{
    D3DPRESENT_PARAMETERS pp;
    IDirect3DDevice8 *dev = NULL;
    HRESULT hr;
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = FALSE;
    pp.BackBufferWidth = 640;
    pp.BackBufferHeight = 480;
    pp.BackBufferFormat = fmt;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_FLIP;
    pp.hDeviceWindow = wnd;
    pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    hr = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, wnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev);
    check(SUCCEEDED(hr), "%s: full-screen device 640x480 (%08lx)", api, hr);
    return SUCCEEDED(hr) ? dev : NULL;
}

/* a grey ramp in 16 bands, drawn with Clear rectangles, presented */
static void d3d8_ramp(IDirect3DDevice8 *dev)
{
    int i;
    for (i = 0; i < 16; i++) {
        D3DRECT rc;
        rc.x1 = i * 40; rc.x2 = (i + 1) * 40; rc.y1 = 0; rc.y2 = 480;
        IDirect3DDevice8_Clear(dev, 1, &rc, D3DCLEAR_TARGET, D3DCOLOR_XRGB(i * 17, i * 17, i * 17), 1.0f, 0);
    }
    IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
    for (i = 0; i < 16; i++) {
        D3DRECT rc;
        rc.x1 = i * 40; rc.x2 = (i + 1) * 40; rc.y1 = 0; rc.y2 = 480;
        IDirect3DDevice8_Clear(dev, 1, &rc, D3DCLEAR_TARGET, D3DCOLOR_XRGB(i * 17, i * 17, i * 17), 1.0f, 0);
    }
    IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
}

static IDirect3D8 *d3d8_create(void)
{
    HMODULE lib = LoadLibraryA("d3d8.dll");
    CREATE8 create = lib ? (CREATE8)(void *)GetProcAddress(lib, "Direct3DCreate8") : NULL;
    IDirect3D8 *d3d = create ? create(D3D_SDK_VERSION) : NULL;
    if (!d3d) check(FALSE, "Direct3DCreate8 (d3d8.dll %s)", lib ? "loaded" : "missing");
    return d3d;
}

static void d3d8_one(IDirect3D8 *d3d, D3DFORMAT fmt, DWORD bpp)
{
    IDirect3DDevice8 *dev;
    D3DCAPS8 dc;
    struct ramp r, got;
    static struct nv50_gamma g;
    int kinds[2] = { RAMP_HALF, RAMP_CHANNELS }, i, d;
    BOOL cap;
    char api[32];
    wsprintfA(api, "d3d8 %lu bpp", bpp);
    window_make();
    if (!(dev = d3d8_device(d3d, fmt, api))) { DestroyWindow(wnd); return; }
    ZeroMemory(&dc, sizeof dc);
    IDirect3DDevice8_GetDeviceCaps(dev, &dc);
    cap = (dc.Caps2 & D3DCAPS2_FULLSCREENGAMMA) != 0;
    say("%s: caps: D3DCAPS2_FULLSCREENGAMMA %s (Caps2 %08lx)", api, cap ? "set" : "clear", dc.Caps2);
    d3d8_ramp(dev);
    for (i = 0; i < 2; i++) {
        ramp_make(&r, kinds[i]);
        IDirect3DDevice8_SetGammaRamp(dev, D3DSGR_NO_CALIBRATION, (const D3DGAMMARAMP *)r.w);
        ZeroMemory(&got, sizeof got);
        IDirect3DDevice8_GetGammaRamp(dev, (D3DGAMMARAMP *)got.w);
        d = ramp_diff(&got, &r);
        check(d < 0, "%s: GetGammaRamp answers \"%s\" (first difference at word %d)", api, ramp_name[kinds[i]], d);
        if (!cap) {
            /* without the cap the runtime may keep the ramp to itself */
            ZeroMemory(&g, sizeof g);
            vxd_io(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g);
            if (!(g.flags & NV50_GAMMAF_ON)) {
                skips++;
                say("skip %s: without D3DCAPS2_FULLSCREENGAMMA the ramp did not reach the driver", api);
                break;
            }
            say("%s: the ramp reached the driver without the cap", api);
        }
        vxd_expect(api, &r, TRUE, bpp);
        d3d8_ramp(dev);
        hold(api, kinds[i], bpp);
    }
    ramp_make(&r, RAMP_IDENTITY);
    IDirect3DDevice8_SetGammaRamp(dev, D3DSGR_NO_CALIBRATION, (const D3DGAMMARAMP *)r.w);
    if (cap) vxd_expect(api, &r, FALSE, bpp);
    /* a ramp left on at Release */
    ramp_make(&r, RAMP_HALF);
    IDirect3DDevice8_SetGammaRamp(dev, D3DSGR_NO_CALIBRATION, (const D3DGAMMARAMP *)r.w);
    Sleep(100);
    IDirect3DDevice8_Release(dev);
    Sleep(200);
    ZeroMemory(&g, sizeof g);
    vxd_io(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g);
    say("%s: after Release with \"half\" set: the VxD's ramp is %s", api, (g.flags & NV50_GAMMAF_ON) ? "still on" : "the identity");
    DestroyWindow(wnd);
    check(!(g.flags & NV50_GAMMAF_ON), "%s: back on the desktop the ramp is the identity (VxD flags %lx)", api, g.flags);
}

static void d3d8_tests(void)
{
    IDirect3D8 *d3d = d3d8_create();
    if (!d3d) return;
    d3d8_one(d3d, D3DFMT_X8R8G8B8, 32);
    d3d8_one(d3d, D3DFMT_R5G6B5, 16);
    IDirect3D8_Release(d3d);
}

/* ---------------------------------------------------------------- a crash */

/* the child: a full-screen device (its buffers are its own, BO_OWN), the
 * half ramp, then TerminateProcess: no Release, no DLL_PROCESS_DETACH */
static void crash_child(void)
{
    IDirect3D8 *d3d = d3d8_create();
    IDirect3DDevice8 *dev;
    struct ramp r;
    if (!d3d) ExitProcess(2);
    window_make();
    if (!(dev = d3d8_device(d3d, D3DFMT_X8R8G8B8, "crash child"))) ExitProcess(2);
    d3d8_ramp(dev);
    ramp_make(&r, RAMP_HALF);
    IDirect3DDevice8_SetGammaRamp(dev, D3DSGR_NO_CALIBRATION, (const D3DGAMMARAMP *)r.w);
    Sleep(500);
    say("crash child: the half ramp set; TerminateProcess now");
    TerminateProcess(GetCurrentProcess(), 3);
}

static void crash_test(void)
{
    char cmd[MAX_PATH + 32];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    static struct nv50_gamma g;
    DWORD code = 0, t0;
    GetModuleFileNameA(NULL, cmd + 1, MAX_PATH);
    cmd[0] = '"';
    lstrcatA(cmd, "\" crash-child");
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        check(FALSE, "crash: the child started (error %lu)", GetLastError());
        return;
    }
    WaitForSingleObject(pi.hProcess, 30000);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    say("crash: the child left with %lu", code);
    /* Destroy_Process (the VxD's reset) and DDHELP's cleanup (the mode
     * back) come after the handle is signalled: wait up to 5 s */
    t0 = GetTickCount();
    do {
        Sleep(200);
        ZeroMemory(&g, sizeof g);
        vxd_io(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g);
    } while ((g.flags & NV50_GAMMAF_ON) && GetTickCount() - t0 < 5000);
    check(code == 3 && !(g.flags & NV50_GAMMAF_ON),
          "crash: the identity is back %lu ms after the child died (VxD flags %lx; its log names who reset it)",
          GetTickCount() - t0, g.flags);
}

/* ---------------------------------------------------------------- main */

static BOOL arg_is(const char *cl, const char *a)
{
    int n = lstrlenA(cl), k = lstrlenA(a);
    return n >= k && lstrcmpiA(cl + n - k, a) == 0 && (n == k || cl[n - k - 1] == ' ' || cl[n - k - 1] == '"');
}

void WINAPI start(void)
{
    const char *cl = GetCommandLineA();
    if (arg_is(cl, "crash-child")) {
        vxd_open();
        crash_child();
        ExitProcess(2);
    }
    if (!vxd_open()) {
        say("done: %d failure(s)", fails);
        ExitProcess(1);
    }
    if (arg_is(cl, "hold")) {
        gdi_tests(20000);
    } else if (arg_is(cl, "gdi")) {
        say("start: gdi");
        gdi_tests(0);
    } else if (arg_is(cl, "ddraw")) {
        say("start: ddraw");
        ddraw_one(8); ddraw_one(16); ddraw_one(32);
    } else if (arg_is(cl, "d3d8")) {
        say("start: d3d8");
        d3d8_tests();
    } else if (arg_is(cl, "crash")) {
        say("start: crash");
        crash_test();
    } else {
        say("start: gdi, ddraw (8/16/32 bpp), d3d8 (32/16 bpp), crash");
        gdi_tests(0);
        ddraw_one(8); ddraw_one(16); ddraw_one(32);
        d3d8_tests();
        crash_test();
    }
    say("done: %d failure(s), %d skip(s)", fails, skips);
    ExitProcess(fails != 0);
}
