/*
 * ddtest.c - checks of nv50hal.dll, the DirectDraw HAL (hal32/README.md).
 *
 * H0: does DirectDraw take our HAL? Creates a DirectDraw object on the
 * display driver, prints the caps the HAL reported (driver) and those of
 * DirectDraw's own emulation (HEL), then locks the primary surface, writes
 * a test pattern into it the way a DirectDraw program does, unlocks, and
 * reads the pixels back through GDI.
 *
 * Output: port 0xE9 (QEMU debugcon, ~/win98/debugcon.log); nothing on disk.
 */
#include <windows.h>
#include <ddraw.h>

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
    e9("ddtest: ");
    e9(buf);
    e9("\r\n");
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    return DefWindowProcA(h, m, wp, lp);
}

/* The pattern pixel at (x, y) in the primary's format, and as a COLORREF. */
static DWORD pattern(int x, int y, DWORD bpp, COLORREF *rgb)
{
    BYTE r = (BYTE)(x * 8), g = (BYTE)(y * 8), b = (BYTE)((x ^ y) * 16);
    if (bpp == 32) {
        *rgb = RGB(r, g, b);
        return (DWORD)r << 16 | (DWORD)g << 8 | b;
    }
    if (bpp == 16) {
        r &= 0xF8; g &= 0xFC; b &= 0xF8;
        *rgb = RGB(r, g, b);
        return (DWORD)(r >> 3) << 11 | (DWORD)(g >> 2) << 5 | (b >> 3);
    }
    *rgb = 0;
    return 0;
}

void __stdcall start(void)
{
    LPDIRECTDRAW dd = NULL;
    LPDIRECTDRAWSURFACE prim = NULL;
    DDCAPS hal, hel;
    DDSURFACEDESC sd;
    HRESULT hr;
    WNDCLASSA wc;
    HWND wnd;
    HDC dc;
    int x, y, bad = 0, checked = 0;
    const int X0 = 100, Y0 = 100, N = 32;

    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "ddtest";
    RegisterClassA(&wc);
    wnd = CreateWindowExA(0, "ddtest", "ddtest", WS_POPUP | WS_VISIBLE, 0, 0, 1, 1, NULL, NULL, wc.hInstance, NULL);

    hr = DirectDrawCreate(NULL, &dd, NULL);
    say("DirectDrawCreate: %08lx", hr);
    if (FAILED(hr)) goto out;

    ZeroMemory(&hal, sizeof hal);
    ZeroMemory(&hel, sizeof hel);
    hal.dwSize = hel.dwSize = sizeof hal;
    hr = IDirectDraw_GetCaps(dd, &hal, &hel);
    say("GetCaps: %08lx; driver dwCaps %08lx dwCaps2 %08lx ddsCaps %08lx vidmem %lu; HEL dwCaps %08lx", hr,
        hal.dwCaps, hal.dwCaps2, hal.ddsCaps.dwCaps, hal.dwVidMemTotal, hel.dwCaps);

    hr = IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    say("SetCooperativeLevel(NORMAL): %08lx", hr);

    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    hr = IDirectDraw_CreateSurface(dd, &sd, &prim, NULL);
    say("CreateSurface(primary): %08lx", hr);
    if (FAILED(hr)) goto out;

    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    hr = IDirectDrawSurface_Lock(prim, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
    say("Lock(primary): %08lx, %lux%lu, pitch %ld, %lu bpp, pointer %08lx", hr, sd.dwWidth, sd.dwHeight, sd.lPitch,
        sd.ddpfPixelFormat.dwRGBBitCount, (DWORD)sd.lpSurface);
    if (FAILED(hr)) goto out;
    if (sd.ddpfPixelFormat.dwRGBBitCount >= 16) {
        DWORD bpp = sd.ddpfPixelFormat.dwRGBBitCount;
        for (y = 0; y < N; y++)
            for (x = 0; x < N; x++) {
                COLORREF c;
                BYTE *p = (BYTE *)sd.lpSurface + (Y0 + y) * sd.lPitch + (X0 + x) * (bpp / 8);
                DWORD v = pattern(x, y, bpp, &c);
                if (bpp == 32) *(DWORD *)p = v;
                else *(WORD *)p = (WORD)v;
            }
    }
    hr = IDirectDrawSurface_Unlock(prim, NULL);
    say("Unlock: %08lx", hr);

    if (sd.ddpfPixelFormat.dwRGBBitCount >= 16) {
        dc = GetDC(NULL);
        for (y = 0; y < N; y += 3)
            for (x = 0; x < N; x += 3) {
                COLORREF want, got;
                pattern(x, y, sd.ddpfPixelFormat.dwRGBBitCount, &want);
                got = GetPixel(dc, X0 + x, Y0 + y) & 0xFFFFFF;
                checked++;
                if (got != want) {
                    if (!bad) say("pixel %d,%d: GDI reads %06lx, written %06lx", X0 + x, Y0 + y, got, want);
                    bad++;
                }
            }
        ReleaseDC(NULL, dc);
        say("primary written through Lock, read back through GDI: %d of %d pixels right", checked - bad, checked);
    }
out:
    if (prim) IDirectDrawSurface_Release(prim);
    if (dd) IDirectDraw_Release(dd);
    say("done");
    DestroyWindow(wnd);
    InvalidateRect(NULL, NULL, TRUE);
    ExitProcess(0);
}
