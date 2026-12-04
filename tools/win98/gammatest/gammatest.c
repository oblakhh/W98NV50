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
 *                      the identity must be back once it is gone (with the
 *                      VxD's GammaDeathReset 0: reported, not judged)
 *   gammatest ddmode   a ramp set in exclusive mode with a flip chain, then
 *                      SetDisplayMode to 800x600x32 and to 640x480x16
 *   gammatest d3dreset a ramp set on a full-screen Direct3D 8 device, then
 *                      Reset to the same 640x480 and to 800x600
 *   gammatest d3drelease  a full-screen Direct3D 8 device at the desktop's own
 *                      mode released with a ramp set, the process alive
 *   gammatest gdimode  a ramp set through GDI by a program with an OpenGL
 *                      context current, ChangeDisplaySettings to 800x600 and
 *                      back, then the context deleted (the gamma rule, below)
 *   gammatest gdiloader  a child without video memory sets a ramp through GDI
 *                      and exits; then a mode change
 *   gammatest gdiexit  a child with an OpenGL context sets a ramp through GDI
 *                      and exits without putting it back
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
 * restoring the ramp is reported ("after release ...",
 * docs/ddi/questions-settled.md 26), not judged.
 *
 * ddmode, d3dreset and d3drelease: the ramp after a mode change, a Reset
 * or a Release, through the API's Get and through the VxD, with a HOLD for
 * the capture card each (docs/ddi/runtime.md 11 has what the runtimes send
 * then: DirectDraw's SetDisplayMode the identity, d3d8's Reset the ramp
 * again, its Release the identity). gdimode, gdiloader and gdiexit: the
 * gamma rule (core/owner.c, the robustness plan's K2): a ramp set by a
 * program that holds video memory stays across mode sets while it holds
 * it and goes when the program ends or gives up its last buffer; one set
 * by a program that holds none stays until the next mode change. Which
 * GAMMA_SET and MODE_SET requests arrived, in which order and from which
 * process, is in the VxD's log ("gamma: ..."); the program's own pid is
 * logged at the start for that log's process names.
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

/* which of the test's ramps r is, for the reports */
static const char *ramp_kind(const struct ramp *r)
{
    struct ramp k;
    int i;
    for (i = RAMP_IDENTITY; i <= RAMP_CHANNELS; i++) {
        ramp_make(&k, i);
        if (ramp_diff(r, &k) < 0) return ramp_name[i];
    }
    return "another ramp";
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

/* what the VxD holds and head 0 shows now, and what the API answers
 * (api_ramp NULL: not asked), as one info line; TRUE when the VxD's ramp
 * is on */
static BOOL vxd_report(const char *api, const char *when, const struct ramp *api_ramp)
{
    static struct nv50_gamma g;
    static struct nv50_gamma_lut_out lo;
    struct ramp got;
    Sleep(100);
    ZeroMemory(&g, sizeof g);
    ZeroMemory(&lo, sizeof lo);
    vxd_io(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g);
    vxd_io(NV50_IOCTL_GAMMA_LUT, NULL, 0, &lo, sizeof lo);
    memcpy(got.w, g.ramp, sizeof got.w);
    say("info %s %s: the VxD holds %s (flags %lx), head 0 LUT_LO %08lx at %lu bpp; the API answers %s", api, when,
        ramp_kind(&got), g.flags, lo.lut_lo[0], lo.bpp, api_ramp ? ramp_kind(api_ramp) : "(not asked)");
    return (g.flags & NV50_GAMMAF_ON) != 0;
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

/* The window never paints or erases itself: after a mode change GDI asks
 * it to repaint, and an erase with a brush would cover the flip chain's
 * front buffer (the framebuffer's start) with black at the next message
 * loop, the bands drawn through DirectDraw or Direct3D gone from the
 * capture. What it shows is drawn by the tests. */
static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        return 0;
    }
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
    wc.hbrBackground = NULL;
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

static void d3d8_params(D3DPRESENT_PARAMETERS *pp, D3DFORMAT fmt, UINT w, UINT h)
{
    ZeroMemory(pp, sizeof *pp);
    pp->Windowed = FALSE;
    pp->BackBufferWidth = w;
    pp->BackBufferHeight = h;
    pp->BackBufferFormat = fmt;
    pp->BackBufferCount = 1;
    pp->SwapEffect = D3DSWAPEFFECT_FLIP;
    pp->hDeviceWindow = wnd;
    pp->FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;
}

static IDirect3DDevice8 *d3d8_device_at(IDirect3D8 *d3d, D3DFORMAT fmt, UINT w, UINT h, const char *api)
{
    D3DPRESENT_PARAMETERS pp;
    IDirect3DDevice8 *dev = NULL;
    HRESULT hr;
    d3d8_params(&pp, fmt, w, h);
    hr = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, wnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev);
    check(SUCCEEDED(hr), "%s: full-screen device %ux%u (%08lx)", api, w, h, hr);
    return SUCCEEDED(hr) ? dev : NULL;
}

static IDirect3DDevice8 *d3d8_device(IDirect3D8 *d3d, D3DFORMAT fmt, const char *api)
{
    return d3d8_device_at(d3d, fmt, 640, 480, api);
}

/* a grey ramp in 16 bands over w x h, drawn with Clear rectangles,
 * presented into both buffers */
static void d3d8_ramp_at(IDirect3DDevice8 *dev, int w, int h)
{
    int i, k;
    for (k = 0; k < 2; k++) {
        for (i = 0; i < 16; i++) {
            D3DRECT rc;
            rc.x1 = i * w / 16; rc.x2 = (i + 1) * w / 16; rc.y1 = 0; rc.y2 = h;
            IDirect3DDevice8_Clear(dev, 1, &rc, D3DCLEAR_TARGET, D3DCOLOR_XRGB(i * 17, i * 17, i * 17), 1.0f, 0);
        }
        IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
    }
}

static void d3d8_ramp(IDirect3DDevice8 *dev)
{
    d3d8_ramp_at(dev, 640, 480);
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

/* ---------------------------------------------------------------- the probe's cases */

/* the VxD's test switch GammaDeathReset (vxd/design.md 7) is 0 */
static BOOL death_reset_off(void)
{
    HKEY k;
    DWORD v = 1, type = 0, size = sizeof v;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\nvlegacy\\nv50", 0, KEY_READ, &k) != ERROR_SUCCESS) return FALSE;
    if (RegQueryValueExA(k, "GammaDeathReset", NULL, &type, (BYTE *)&v, &size) != ERROR_SUCCESS || type != REG_DWORD) v = 1;
    RegCloseKey(k);
    return v == 0;
}

/* a ramp a probe left on the desktop, taken off through GDI */
static void identity_by_gdi(const char *api)
{
    HDC dc = GetDC(NULL);
    struct ramp r;
    ramp_make(&r, RAMP_IDENTITY);
    check(SetDeviceGammaRamp(dc, r.w), "%s: the identity put back through GDI", api);
    ReleaseDC(NULL, dc);
}

/* DirectDraw: one colour in the surface's pixel format */
static DWORD dd_color(const DDPIXELFORMAT *pf, DWORD r, DWORD g, DWORD b)
{
    const DWORD m[3] = { pf->dwRBitMask, pf->dwGBitMask, pf->dwBBitMask }, c[3] = { r, g, b };
    DWORD v = 0, i;
    for (i = 0; i < 3; i++) {
        DWORD mask = m[i], shift = 0, bits = 0;
        if (!mask) continue;
        while (!(mask & 1)) { mask >>= 1; shift++; }
        while (mask & 1) { mask >>= 1; bits++; }
        v |= (bits >= 8 ? c[i] << (bits - 8) : c[i] >> (8 - bits)) << shift;
    }
    return v;
}

/* a game's video memory beside its flip chain (the HAL places a flip
 * chain in the framebuffer's window, which no process owns; an offscreen
 * surface is a buffer the HAL hands to this process with BO_OWN) */
static LPDIRECTDRAWSURFACE dd_extra;

/* a primary with one back buffer, the grey bands in both buffers, its
 * gamma control, and a 256x256 offscreen surface in video memory */
static BOOL dd_chain(LPDIRECTDRAW dd, DWORD w, DWORD h, LPDIRECTDRAWSURFACE *prim, LPDIRECTDRAWGAMMACONTROL *gc,
                     const char *api)
{
    DDSURFACEDESC sd;
    DDSCAPS caps;
    LPDIRECTDRAWSURFACE back = NULL;
    HRESULT hr;
    int i, k;
    *prim = NULL;
    *gc = NULL;
    if (!dd_extra) {
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
        sd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
        sd.dwWidth = 256;
        sd.dwHeight = 256;
        hr = IDirectDraw_CreateSurface(dd, &sd, &dd_extra, NULL);
        check(SUCCEEDED(hr), "%s: an offscreen surface in video memory, the process's own buffer (%08lx)", api, hr);
        if (FAILED(hr)) dd_extra = NULL;
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = 1;
    hr = IDirectDraw_CreateSurface(dd, &sd, prim, NULL);
    check(SUCCEEDED(hr), "%s: a flip chain with one back buffer (%08lx)", api, hr);
    if (FAILED(hr)) { *prim = NULL; return FALSE; }
    ZeroMemory(&caps, sizeof caps);
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    hr = IDirectDrawSurface_GetAttachedSurface(*prim, &caps, &back);
    if (SUCCEEDED(hr)) {
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        IDirectDrawSurface_GetSurfaceDesc(back, &sd);
        for (k = 0; k < 2; k++) {
            for (i = 0; i < 16; i++) {
                DDBLTFX fx;
                RECT rc;
                ZeroMemory(&fx, sizeof fx);
                fx.dwSize = sizeof fx;
                fx.dwFillColor = dd_color(&sd.ddpfPixelFormat, (DWORD)i * 17, (DWORD)i * 17, (DWORD)i * 17);
                rc.left = (LONG)(i * w / 16); rc.right = (LONG)((i + 1) * w / 16); rc.top = 0; rc.bottom = (LONG)h;
                IDirectDrawSurface_Blt(back, &rc, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
            }
            IDirectDrawSurface_Flip(*prim, NULL, DDFLIP_WAIT);
        }
        IDirectDrawSurface_Release(back);
    }
    hr = IDirectDrawSurface_QueryInterface(*prim, &IID_IDirectDrawGammaControl, (void **)gc);
    check(SUCCEEDED(hr), "%s: IDirectDrawGammaControl of the flip chain's primary (%08lx)", api, hr);
    if (FAILED(hr)) { *gc = NULL; return FALSE; }
    return TRUE;
}

static void dd_unchain(LPDIRECTDRAWSURFACE *prim, LPDIRECTDRAWGAMMACONTROL *gc)
{
    if (*gc) IDirectDrawGammaControl_Release(*gc);
    if (*prim) IDirectDrawSurface_Release(*prim);
    if (dd_extra) IDirectDrawSurface_Release(dd_extra);
    *gc = NULL;
    *prim = NULL;
    dd_extra = NULL;
}

/* the API's own answer through a gamma control (NULL: none to ask, or the
 * call failed, logged) */
static const struct ramp *dd_api_ramp(LPDIRECTDRAWGAMMACONTROL gc, struct ramp *r)
{
    HRESULT hr;
    ZeroMemory(r, sizeof *r);
    if (!gc) return NULL;
    hr = IDirectDrawGammaControl_GetGammaRamp(gc, 0, (LPDDGAMMARAMP)r->w);
    if (FAILED(hr)) say("info: GetGammaRamp: %08lx", hr);
    return SUCCEEDED(hr) ? r : NULL;
}

/* ddmode: a game's own mode change with its ramp set (RQ13). The ramp is
 * set on a flip chain at 640x480x32, then SetDisplayMode goes to
 * 800x600x32 and, with the ramp set again on the new chain, to
 * 640x480x16; after each the chain is made again as a game makes it. */
static void ddmode_test(void)
{
    static const DWORD modes[3][3] = { { 640, 480, 32 }, { 800, 600, 32 }, { 640, 480, 16 } };
    LPDIRECTDRAW dd = NULL;
    LPDIRECTDRAWSURFACE prim = NULL;
    LPDIRECTDRAWGAMMACONTROL gc = NULL;
    struct ramp r, got;
    static struct nv50_gamma g;
    HRESULT hr;
    int m;
    BOOL on;
    const char *api = "ddmode";
    hr = DirectDrawCreate(NULL, &dd, NULL);
    if (FAILED(hr)) { check(FALSE, "%s: DirectDrawCreate (%08lx)", api, hr); return; }
    window_make();
    hr = IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    if (SUCCEEDED(hr)) hr = IDirectDraw_SetDisplayMode(dd, modes[0][0], modes[0][1], modes[0][2]);
    if (FAILED(hr)) { check(FALSE, "%s: exclusive 640x480x32 (%08lx)", api, hr); goto out; }
    if (!dd_chain(dd, modes[0][0], modes[0][1], &prim, &gc, api)) goto out;
    ramp_make(&r, RAMP_HALF);
    for (m = 1; m < 3; m++) {
        hr = IDirectDrawGammaControl_SetGammaRamp(gc, 0, (LPDDGAMMARAMP)r.w);
        check(SUCCEEDED(hr), "%s: SetGammaRamp \"half\" at %lux%lux%lu (%08lx)", api, modes[m - 1][0], modes[m - 1][1],
              modes[m - 1][2], hr);
        vxd_expect(api, &r, TRUE, modes[m - 1][2]);
        hold(api, RAMP_HALF, modes[m - 1][2]);
        say("%s: SetDisplayMode %lux%lux%lu with \"half\" set", api, modes[m][0], modes[m][1], modes[m][2]);
        hr = IDirectDraw_SetDisplayMode(dd, modes[m][0], modes[m][1], modes[m][2]);
        say("%s: SetDisplayMode returned", api);
        check(SUCCEEDED(hr), "%s: SetDisplayMode %lux%lux%lu (%08lx)", api, modes[m][0], modes[m][1], modes[m][2], hr);
        if (FAILED(hr)) goto out;
        vxd_report(api, "right after SetDisplayMode, the old chain's control", dd_api_ramp(gc, &got));
        say("%s: the old chain released", api);
        dd_unchain(&prim, &gc);
        say("%s: a new chain at %lux%lux%lu", api, modes[m][0], modes[m][1], modes[m][2]);
        if (!dd_chain(dd, modes[m][0], modes[m][1], &prim, &gc, api)) goto out;
        {
            const struct ramp *ar = dd_api_ramp(gc, &got);
            on = vxd_report(api, "on the new chain", ar);
            /* DirectDraw's own rule: its SetDisplayMode sends the identity
             * after the mode set, and a new primary answers the identity:
             * what the screen shows must be what the API says */
            check(ar && (ramp_diff(ar, &r) < 0) == on, "%s: after SetDisplayMode %lux%lux%lu the screen's ramp (%s) is the "
                  "new primary's (%s)", api, modes[m][0], modes[m][1], modes[m][2], on ? "half" : "the identity",
                  ar ? ramp_kind(ar) : "no answer");
        }
        say("info %s: after SetDisplayMode %lux%lux%lu the ramp is %s (HOLD next: the bands %s)", api, modes[m][0],
            modes[m][1], modes[m][2], on ? "KEPT" : "the identity, DirectDraw's", on ? "dark" : "bright");
        hold(api, on ? RAMP_HALF : RAMP_IDENTITY, modes[m][2]);
    }
    ramp_make(&r, RAMP_IDENTITY);
    hr = IDirectDrawGammaControl_SetGammaRamp(gc, 0, (LPDDGAMMARAMP)r.w);
    check(SUCCEEDED(hr), "%s: SetGammaRamp identity (%08lx)", api, hr);
out:
    dd_unchain(&prim, &gc);
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    IDirectDraw_Release(dd);
    DestroyWindow(wnd);
    ZeroMemory(&g, sizeof g);
    vxd_io(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g);
    check(!(g.flags & NV50_GAMMAF_ON), "%s: back on the desktop the ramp is the identity (VxD flags %lx)", api, g.flags);
}

/* d3dreset: Reset with the ramp set (RQ13): to the same 640x480, then,
 * with the ramp set again, to 800x600 */
static void d3dreset_test(IDirect3D8 *d3d)
{
    static const UINT sizes[3][2] = { { 640, 480 }, { 640, 480 }, { 800, 600 } };
    IDirect3DDevice8 *dev;
    D3DPRESENT_PARAMETERS pp;
    struct ramp r, got;
    static struct nv50_gamma g;
    HRESULT hr;
    int m;
    BOOL on;
    const char *api = "d3dreset";
    window_make();
    if (!(dev = d3d8_device(d3d, D3DFMT_X8R8G8B8, api))) { DestroyWindow(wnd); return; }
    d3d8_ramp(dev);
    ramp_make(&r, RAMP_HALF);
    for (m = 1; m < 3; m++) {
        IDirect3DDevice8_SetGammaRamp(dev, D3DSGR_NO_CALIBRATION, (const D3DGAMMARAMP *)r.w);
        vxd_expect(api, &r, TRUE, 32);
        hold(api, RAMP_HALF, 32);
        say("%s: Reset to %ux%u with \"half\" set", api, sizes[m][0], sizes[m][1]);
        d3d8_params(&pp, D3DFMT_X8R8G8B8, sizes[m][0], sizes[m][1]);
        hr = IDirect3DDevice8_Reset(dev, &pp);
        say("%s: Reset returned", api);
        check(SUCCEEDED(hr), "%s: Reset to %ux%u (%08lx)", api, sizes[m][0], sizes[m][1], hr);
        if (FAILED(hr)) break;
        d3d8_ramp_at(dev, (int)sizes[m][0], (int)sizes[m][1]);
        ZeroMemory(&got, sizeof got);
        IDirect3DDevice8_GetGammaRamp(dev, (D3DGAMMARAMP *)got.w);
        on = vxd_report(api, "after Reset", &got);
        check(on && ramp_diff(&got, &r) < 0, "%s: after Reset to %ux%u the ramp is on and the API answers it (%s)", api,
              sizes[m][0], sizes[m][1], ramp_kind(&got));
        vxd_expect(api, &r, TRUE, 32);
        say("info %s: after Reset to %ux%u the ramp is %s (HOLD next: the bands %s)", api, sizes[m][0], sizes[m][1],
            on ? "KEPT" : "LOST (the identity)", on ? "dark" : "bright");
        hold(api, on ? RAMP_HALF : RAMP_IDENTITY, 32);
    }
    ramp_make(&r, RAMP_IDENTITY);
    IDirect3DDevice8_SetGammaRamp(dev, D3DSGR_NO_CALIBRATION, (const D3DGAMMARAMP *)r.w);
    IDirect3DDevice8_Release(dev);
    DestroyWindow(wnd);
    Sleep(200);
    ZeroMemory(&g, sizeof g);
    vxd_io(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g);
    check(!(g.flags & NV50_GAMMAF_ON), "%s: back on the desktop the ramp is the identity (VxD flags %lx)", api, g.flags);
}

/* d3drelease: question 26's first half (RQ14). A full-screen device at
 * the desktop's own size and depth, so that its Release needs no mode
 * change whose identity would hide what d3d8 does; the ramp left on. */
static void d3drelease_test(IDirect3D8 *d3d)
{
    HDC dc = GetDC(NULL);
    UINT w = (UINT)GetSystemMetrics(SM_CXSCREEN), h = (UINT)GetSystemMetrics(SM_CYSCREEN);
    DWORD bpp = (DWORD)GetDeviceCaps(dc, BITSPIXEL);
    IDirect3DDevice8 *dev;
    struct ramp r;
    BOOL on;
    const char *api = "d3drelease";
    ReleaseDC(NULL, dc);
    if (bpp != 32 && bpp != 16) {
        say("info %s: the desktop is at %lu bpp, no Direct3D 8 back buffer format of that depth: not run", api, bpp);
        return;
    }
    window_make();
    if (!(dev = d3d8_device_at(d3d, bpp == 32 ? D3DFMT_X8R8G8B8 : D3DFMT_R5G6B5, w, h, api))) { DestroyWindow(wnd); return; }
    d3d8_ramp_at(dev, (int)w, (int)h);
    ramp_make(&r, RAMP_HALF);
    IDirect3DDevice8_SetGammaRamp(dev, D3DSGR_NO_CALIBRATION, (const D3DGAMMARAMP *)r.w);
    vxd_expect(api, &r, TRUE, bpp);
    hold(api, RAMP_HALF, bpp);
    say("%s: Release at the desktop's mode %ux%ux%lu with \"half\" set", api, w, h, bpp);
    IDirect3DDevice8_Release(dev);
    say("%s: Release returned", api);
    Sleep(300);
    on = vxd_report(api, "after Release, the process alive", NULL);
    DestroyWindow(wnd);
    check(!on, "%s: after Release, the process alive, the ramp is the identity (d3d8 sends it at Release)", api);
    if (on) identity_by_gdi(api);
}

/* ---------------------------------------------------------------- the gamma rule */

/* this program again with `arg`, waited for (30 s); its exit code */
static BOOL run_child(const char *arg, DWORD *code)
{
    char cmd[MAX_PATH + 32];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    GetModuleFileNameA(NULL, cmd + 1, MAX_PATH);
    cmd[0] = '"';
    lstrcatA(cmd, "\" ");
    lstrcatA(cmd, arg);
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    *code = 0;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        check(FALSE, "%s: the child started (error %lu)", arg, GetLastError());
        return FALSE;
    }
    WaitForSingleObject(pi.hProcess, 30000);
    GetExitCodeProcess(pi.hProcess, code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return TRUE;
}

/* the VxD's ramp flags, waiting up to ms for them to lose NV50_GAMMAF_ON
 * when `off` (Destroy_Process comes after the handle is signalled) */
static DWORD vxd_flags_wait(BOOL off, DWORD ms, DWORD *took)
{
    static struct nv50_gamma g;
    DWORD t0 = GetTickCount();
    for (;;) {
        ZeroMemory(&g, sizeof g);
        vxd_io(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g);
        if (!off || !(g.flags & NV50_GAMMAF_ON) || GetTickCount() - t0 >= ms) break;
        Sleep(100);
    }
    if (took) *took = GetTickCount() - t0;
    return g.flags;
}

/* An OpenGL context of this process's own, made current and used once:
 * nv50gl.dll's channel and buffers, which it hands to the process with
 * CHAN_OWN and BO_OWN. The video memory of an OpenGL game, which a mode
 * change leaves alone (a DirectDraw surface's goes: DDHELP destroys a
 * lost surface's memory after another program's mode change). OPENGL32's
 * entries through GetProcAddress, so the program links without it. */
typedef HGLRC (WINAPI *WGLCREATE)(HDC);
typedef BOOL (WINAPI *WGLMAKE)(HDC, HGLRC);
typedef BOOL (WINAPI *WGLDELETE)(HGLRC);
typedef void (WINAPI *GLCLEAR)(unsigned int);
typedef void (WINAPI *GLFINISH)(void);
struct glhold { HMODULE lib; HWND w; HDC dc; HGLRC rc; WGLMAKE make; WGLDELETE del; };

static BOOL gl_hold(struct glhold *g, const char *api)
{
    PIXELFORMATDESCRIPTOR pfd;
    WNDCLASSA wc;
    WGLCREATE create;
    GLCLEAR clear;
    GLFINISH finish;
    int pf;
    ZeroMemory(g, sizeof *g);
    g->lib = LoadLibraryA("opengl32.dll");
    create = g->lib ? (WGLCREATE)(void *)GetProcAddress(g->lib, "wglCreateContext") : NULL;
    g->make = g->lib ? (WGLMAKE)(void *)GetProcAddress(g->lib, "wglMakeCurrent") : NULL;
    g->del = g->lib ? (WGLDELETE)(void *)GetProcAddress(g->lib, "wglDeleteContext") : NULL;
    clear = g->lib ? (GLCLEAR)(void *)GetProcAddress(g->lib, "glClear") : NULL;
    finish = g->lib ? (GLFINISH)(void *)GetProcAddress(g->lib, "glFinish") : NULL;
    if (!create || !g->make || !g->del || !clear || !finish) {
        check(FALSE, "%s: OPENGL32.DLL and its entries", api);
        return FALSE;
    }
    ZeroMemory(&wc, sizeof wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "gammatestgl";
    RegisterClassA(&wc);
    g->w = CreateWindowExA(0, "gammatestgl", "gammatest gl", WS_POPUP | WS_VISIBLE, 0, 0, 64, 64, NULL, NULL,
                           wc.hInstance, NULL);
    g->dc = g->w ? GetDC(g->w) : NULL;
    ZeroMemory(&pfd, sizeof pfd);
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.iLayerType = PFD_MAIN_PLANE;
    pf = g->dc ? ChoosePixelFormat(g->dc, &pfd) : 0;
    if (!pf || !SetPixelFormat(g->dc, pf, &pfd) || !(g->rc = create(g->dc)) || !g->make(g->dc, g->rc)) {
        check(FALSE, "%s: an OpenGL context of the process's own (format %d, error %lu)", api, pf, GetLastError());
        return FALSE;
    }
    clear(0x4000);                      /* GL_COLOR_BUFFER_BIT: the ICD's channel and buffers in use */
    finish();
    check(TRUE, "%s: an OpenGL context of the process's own (format %d), current", api, pf);
    return TRUE;
}

/* the context deleted, the window and OPENGL32 gone: the ICD's buffers
 * and channel with them */
static void gl_drop(struct glhold *g)
{
    if (g->rc) { g->make(NULL, NULL); g->del(g->rc); }
    if (g->dc) ReleaseDC(g->w, g->dc);
    if (g->w) DestroyWindow(g->w);
    if (g->lib) FreeLibrary(g->lib);
    ZeroMemory(g, sizeof *g);
}

static BOOL gdi_set(const struct ramp *r)
{
    HDC dc = GetDC(NULL);
    BOOL ok = SetDeviceGammaRamp(dc, (LPVOID)r->w);
    ReleaseDC(NULL, dc);
    return ok;
}

static BOOL gdi_get(struct ramp *r)
{
    HDC dc = GetDC(NULL);
    BOOL ok;
    ZeroMemory(r, sizeof *r);
    ok = GetDeviceGammaRamp(dc, r->w);
    ReleaseDC(NULL, dc);
    return ok;
}

static DWORD desktop_bpp(void)
{
    HDC dc = GetDC(NULL);
    DWORD bpp = (DWORD)GetDeviceCaps(dc, BITSPIXEL);
    ReleaseDC(NULL, dc);
    return bpp;
}

/* ChangeDisplaySettings to w x h at the desktop's depth (not stored),
 * or back to the stored desktop (w 0) */
static BOOL cds(const char *api, DWORD w, DWORD h, DWORD bpp)
{
    DEVMODEA dm;
    LONG r;
    ZeroMemory(&dm, sizeof dm);
    dm.dmSize = sizeof dm;
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    dm.dmPelsWidth = w;
    dm.dmPelsHeight = h;
    dm.dmBitsPerPel = bpp;
    say("%s: ChangeDisplaySettings %s", api, w ? "800x600 (not stored)" : "back to the desktop");
    r = w ? ChangeDisplaySettingsA(&dm, CDS_FULLSCREEN) : ChangeDisplaySettingsA(NULL, 0);
    check(r == DISP_CHANGE_SUCCESSFUL, "%s: ChangeDisplaySettings %lux%lux%lu (%ld)", api, w, h, bpp, r);
    Sleep(300);
    return r == DISP_CHANGE_SUCCESSFUL;
}

/* gdimode: the gamma rule's own case. An OpenGL program (the ICD's
 * channel and buffers) sets its ramp through GDI and changes the mode with
 * ChangeDisplaySettings: the ramp stays across the change and back, and
 * goes at once when the program gives up its context, the program alive. */
static void gdimode_test(void)
{
    struct glhold gl;
    struct ramp r, got;
    DWORD bpp = desktop_bpp(), w0 = (DWORD)GetSystemMetrics(SM_CXSCREEN), h0 = (DWORD)GetSystemMetrics(SM_CYSCREEN), fl, ms;
    const char *api = "gdimode";
    if (bpp != 32 && bpp != 16) { say("info %s: the desktop is at %lu bpp: not run", api, bpp); return; }
    if (!gl_hold(&gl, api)) goto out;
    window_make();
    window_ramp();
    ramp_make(&r, RAMP_HALF);
    check(gdi_set(&r), "%s: SetDeviceGammaRamp \"half\", the process holding the ICD's channel and buffers", api);
    vxd_expect(api, &r, TRUE, bpp);
    hold(api, RAMP_HALF, bpp);
    if (cds(api, 800, 600, bpp)) {
        window_ramp();
        if (!gdi_get(&got)) ZeroMemory(&got, sizeof got);
        check(ramp_diff(&got, &r) < 0, "%s: after the change GetDeviceGammaRamp answers \"half\" (%s)", api, ramp_kind(&got));
        vxd_expect(api, &r, TRUE, bpp);
        say("info %s: at 800x600 the ramp is kept (HOLD next: the bands dark)", api);
        hold(api, RAMP_HALF, bpp);
        cds(api, 0, 0, 0);
        window_ramp();
        check(GetSystemMetrics(SM_CXSCREEN) == (int)w0 && GetSystemMetrics(SM_CYSCREEN) == (int)h0, "%s: the desktop "
              "back at %lux%lu", api, w0, h0);
        vxd_expect(api, &r, TRUE, bpp);
        hold(api, RAMP_HALF, bpp);
    }
    say("%s: the OpenGL context deleted and OPENGL32 freed, the program alive", api);
    gl_drop(&gl);
    fl = vxd_flags_wait(TRUE, 2000, &ms);
    check(!(fl & NV50_GAMMAF_ON), "%s: the identity %lu ms after the program gave up its last buffer (VxD flags %lx)", api,
          ms, fl);
    if (fl & NV50_GAMMAF_ON) identity_by_gdi(api);
    DestroyWindow(wnd);
    return;
out:
    gl_drop(&gl);
}

/* a child: an OpenGL context (with_buffer), the half ramp through GDI, an
 * exit that puts nothing back and deletes nothing */
static void gdi_child(BOOL with_buffer)
{
    struct glhold gl;
    struct ramp r;
    if (with_buffer && !gl_hold(&gl, "exit child")) ExitProcess(2);
    ramp_make(&r, RAMP_HALF);
    if (!gdi_set(&r)) ExitProcess(3);
    say("%s child (pid %08lx): the half ramp set through GDI%s; ExitProcess now", with_buffer ? "exit" : "loader",
        GetCurrentProcessId(), with_buffer ? ", an OpenGL context current" : "");
    Sleep(300);
    ExitProcess(0);
}

/* gdiloader: a program that holds no video memory (a calibration loader)
 * sets the desktop's ramp and exits: the ramp stays, until the next mode
 * change loads the identity */
static void gdiloader_test(void)
{
    struct ramp r;
    DWORD code, fl, bpp = desktop_bpp(), ms;
    const char *api = "gdiloader";
    if (bpp != 32 && bpp != 16) { say("info %s: the desktop is at %lu bpp: not run", api, bpp); return; }
    if (!run_child("loader-child", &code)) return;
    check(code == 0, "%s: the child set its ramp and left (%lu)", api, code);
    Sleep(500);
    ramp_make(&r, RAMP_HALF);
    vxd_expect(api, &r, TRUE, bpp);
    window_make();
    window_ramp();
    say("info %s: the loader's ramp stays after its exit (HOLD next: the bands dark)", api);
    hold(api, RAMP_HALF, bpp);
    DestroyWindow(wnd);
    if (cds(api, 800, 600, bpp)) cds(api, 0, 0, 0);
    fl = vxd_flags_wait(FALSE, 0, &ms);
    check(!(fl & NV50_GAMMAF_ON), "%s: the next mode change loaded the identity (VxD flags %lx)", api, fl);
    if (fl & NV50_GAMMAF_ON) identity_by_gdi(api);
}

/* gdiexit: an OpenGL program sets its ramp through GDI and exits without
 * putting it back or deleting its context: the identity once it has ended */
static void gdiexit_test(void)
{
    DWORD code, fl, ms;
    const char *api = "gdiexit";
    if (!run_child("exit-child", &code)) return;
    fl = vxd_flags_wait(TRUE, 3000, &ms);
    check(code == 0 && !(fl & NV50_GAMMAF_ON), "%s: the identity %lu ms after the child's exit (code %lu, VxD flags %lx)",
          api, ms, code, fl);
    if (fl & NV50_GAMMAF_ON) identity_by_gdi(api);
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
    say("crash child (pid %08lx): the half ramp set; TerminateProcess now", GetCurrentProcessId());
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
    if (death_reset_off()) {
        /* question 26: the VxD's own reset is off, what comes back is the runtime's (DDHELP) or a mode set's */
        check(code == 3 && !(g.flags & NV50_GAMMAF_ON),
              "crash: GammaDeathReset 0: the identity is back %lu ms after the child died all the same (VxD flags %lx: "
              "DDHELP sends it, docs/ddi/runtime.md 11)", GetTickCount() - t0, g.flags);
        if (g.flags & NV50_GAMMAF_ON) identity_by_gdi("crash");
        return;
    }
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
    if (arg_is(cl, "loader-child") || arg_is(cl, "exit-child")) {
        gdi_child(arg_is(cl, "exit-child"));
        ExitProcess(2);
    }
    if (!vxd_open()) {
        say("done: %d failure(s)", fails);
        ExitProcess(1);
    }
    say("pid %08lx", GetCurrentProcessId());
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
    } else if (arg_is(cl, "ddmode")) {
        say("start: ddmode");
        ddmode_test();
    } else if (arg_is(cl, "gdimode")) {
        say("start: gdimode");
        gdimode_test();
    } else if (arg_is(cl, "gdiloader")) {
        say("start: gdiloader");
        gdiloader_test();
    } else if (arg_is(cl, "gdiexit")) {
        say("start: gdiexit");
        gdiexit_test();
    } else if (arg_is(cl, "d3dreset") || arg_is(cl, "d3drelease")) {
        IDirect3D8 *d3d;
        say("start: %s", arg_is(cl, "d3dreset") ? "d3dreset" : "d3drelease");
        if ((d3d = d3d8_create()) != NULL) {
            if (arg_is(cl, "d3dreset")) d3dreset_test(d3d);
            else d3drelease_test(d3d);
            IDirect3D8_Release(d3d);
        }
    } else {
        IDirect3D8 *d3d;
        say("start: gdi, ddraw (8/16/32 bpp), d3d8 (32/16 bpp), ddmode, d3dreset, d3drelease, gdimode, gdiloader, gdiexit, "
            "crash");
        gdi_tests(0);
        ddraw_one(8); ddraw_one(16); ddraw_one(32);
        d3d8_tests();
        ddmode_test();
        if ((d3d = d3d8_create()) != NULL) {
            d3dreset_test(d3d);
            d3drelease_test(d3d);
            IDirect3D8_Release(d3d);
        }
        gdimode_test();
        gdiloader_test();
        gdiexit_test();
        crash_test();
    }
    say("done: %d failure(s), %d skip(s)", fails, skips);
    ExitProcess(fails != 0);
}
