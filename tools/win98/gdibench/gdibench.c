/*
 * gdibench.c - times the GDI operations a Win98 desktop is made of, with
 * nv50.drv's GPU drawing on and off (drv16/README.md D3 "desktop visibly
 * faster"; docs/hw/STATUS.md has the numbers).
 *
 * Covers the screen with a topmost popup, hides the cursor (so the DIB
 * engine never has to exclude it), and runs each test twice: GPU drawing
 * on, then off, switched through nv50.drv's private escape NV50_ESC_ACCEL
 * (drv16/nv50drv.h). With another display driver the escape fails and only
 * one pass runs. Every test ends with GdiFlush and is timed with
 * QueryPerformanceCounter.
 *
 * Output: port 0xE9 (QEMU debugcon, ~/win98/debugcon.log), which ring-3
 * code in the System VM may write (docs/toolchain.md "16-bit driver
 * logging"). Nothing is written to disk. No CRT startup; msvcrt only for
 * what GCC emits, audited by check_imports.
 */
#include <windows.h>

#define NV50_ESC_ACCEL 0x4E35   /* drv16/nv50drv.h */

static void e9(const char *s)
{
    while (*s) {
        __asm__ volatile("outb %b0, $0xe9" : : "a"(*s));
        s++;
    }
}

enum kind { FILL, SCROLL, PATINV, TEXT_T, TEXT_O, M2S, S2M };

struct test {
    const char *name;
    enum kind kind;
    int n, w, h;
};

static const struct test tests[] = {
    { "fill 64x64 PATCOPY",        FILL,   4000,   64,   64 },
    { "fill 512x512 PATCOPY",      FILL,    500,  512,  512 },
    { "scroll full screen 8px",    SCROLL,   50,    0,    0 },   /* about 1 s each in software */
    { "PATINVERT 256x256",         PATINV,  100,  256,  256 },
    { "text 60 chars transparent", TEXT_T, 2000,    0,    0 },
    { "text 60 chars opaque",      TEXT_O, 2000,    0,    0 },
    { "memory->screen 256x256",    M2S,     500,  256,  256 },
    { "screen->memory 256x256",    S2M,      50,  256,  256 },
};
#define NTESTS (int)(sizeof tests / sizeof tests[0])

static int W, H, BPP;
static HDC dc, mem;
static LARGE_INTEGER freq;
static const char text60[] = "The quick brown fox jumps over the lazy dog 0123456789 ABCDE";

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND) return 1;
    return DefWindowProcA(h, m, wp, lp);
}

static void pump(DWORD ms)
{
    DWORD end = GetTickCount() + ms;
    MSG msg;
    while ((LONG)(GetTickCount() - end) < 0) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        Sleep(10);
    }
}

/* Runs one test; returns microseconds. */
static DWORD run(const struct test *t)
{
    LARGE_INTEGER a, b;
    int i, x, y, tw = t->w, th = t->h;
    if (t->kind == TEXT_T || t->kind == TEXT_O) {
        SIZE sz;
        GetTextExtentPoint32A(dc, text60, 60, &sz);
        tw = sz.cx;
        th = sz.cy;
        SetBkMode(dc, t->kind == TEXT_T ? TRANSPARENT : OPAQUE);
    }
    GdiFlush();
    QueryPerformanceCounter(&a);
    for (i = 0; i < t->n; i++) {
        x = (i * 37) % (W - tw + 1);
        y = (i * 53) % (H - th + 1);
        switch (t->kind) {
        case FILL:   PatBlt(dc, x, y, tw, th, PATCOPY); break;
        case PATINV: PatBlt(dc, x, y, tw, th, PATINVERT); break;
        case SCROLL: BitBlt(dc, 0, 0, W, H - 8, dc, 0, 8, SRCCOPY); break;
        case TEXT_T:
        case TEXT_O: TextOutA(dc, x, y, text60, 60); break;
        case M2S:    BitBlt(dc, x, y, tw, th, mem, 0, 0, SRCCOPY); break;
        case S2M:    BitBlt(mem, 0, 0, tw, th, dc, x, y, SRCCOPY); break;
        }
    }
    GdiFlush();
    QueryPerformanceCounter(&b);
    return (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / freq.QuadPart);
}

static DWORD pixels(const struct test *t)
{
    if (t->kind == SCROLL) return (DWORD)W * (DWORD)(H - 8);
    if (t->kind == TEXT_T || t->kind == TEXT_O) {
        SIZE sz;
        GetTextExtentPoint32A(dc, text60, 60, &sz);
        return (DWORD)sz.cx * (DWORD)sz.cy;
    }
    return (DWORD)t->w * (DWORD)t->h;
}

static int set_accel(WORD on)
{
    return ExtEscape(dc, NV50_ESC_ACCEL, sizeof on, (LPCSTR)&on, 0, NULL);
}

void __stdcall start(void)
{
    char buf[256];
    WNDCLASSA wc;
    HWND wnd;
    HBRUSH br;
    HBITMAP bm;
    DWORD us[2][16];
    int pass, i, passes, was;

    W = GetSystemMetrics(SM_CXSCREEN);
    H = GetSystemMetrics(SM_CYSCREEN);
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "gdibench";
    RegisterClassA(&wc);
    wnd = CreateWindowExA(WS_EX_TOPMOST, "gdibench", "gdibench", WS_POPUP | WS_VISIBLE,
                          0, 0, W, H, NULL, NULL, wc.hInstance, NULL);
    ShowCursor(FALSE);
    pump(1000);
    dc = GetDC(wnd);
    BPP = GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES);
    QueryPerformanceFrequency(&freq);

    br = CreateSolidBrush(RGB(0x20, 0x60, 0xA0));
    SelectObject(dc, br);
    SelectObject(dc, GetStockObject(ANSI_VAR_FONT));
    SetTextColor(dc, RGB(0xFF, 0xFF, 0xFF));
    SetBkColor(dc, RGB(0x40, 0x00, 0x40));
    mem = CreateCompatibleDC(dc);
    bm = CreateCompatibleBitmap(dc, 256, 256);
    SelectObject(mem, bm);
    SelectObject(mem, br);
    PatBlt(mem, 0, 0, 256, 256, PATCOPY);
    PatBlt(dc, 0, 0, W, H, PATCOPY);

    was = set_accel(0xFFFF);        /* 1 = off, 2 = on, else no nv50.drv */
    passes = (was == 1 || was == 2) ? 2 : 1;
    wsprintfA(buf, "gdibench: %dx%dx%d, QPC %lu Hz, nv50.drv escape %d (%s)\r\n", W, H, BPP,
              (DWORD)freq.QuadPart, was, passes == 2 ? "GPU on and off" : "one pass");
    e9(buf);

    for (pass = 0; pass < passes; pass++) {
        if (passes == 2) set_accel(pass == 0 ? 1 : 0);
        for (i = 0; i < NTESTS; i++) {
            us[pass][i] = run(&tests[i]);
            pump(50);
        }
    }
    if (passes == 2) set_accel(was == 2 ? 1 : 0);

    for (i = 0; i < NTESTS; i++) {
        const struct test *t = &tests[i];
        DWORD px = pixels(t), n = (DWORD)t->n;
        DWORD on = us[0][i] ? us[0][i] : 1, off = passes == 2 && us[1][i] ? us[1][i] : 1;
        if (passes == 2)
            wsprintfA(buf, "gdibench: %-27s x%-4lu  GPU %8lu us (%5lu us/op, %4lu Mpix/s)  CPU %8lu us (%5lu us/op, %4lu Mpix/s)  x%lu.%lu\r\n",
                      t->name, n, on, on / n, (DWORD)((ULONGLONG)px * n / on), off, off / n,
                      (DWORD)((ULONGLONG)px * n / off), off / on, (off * 10 / on) % 10);
        else
            wsprintfA(buf, "gdibench: %-27s x%-4lu  %8lu us (%5lu us/op, %4lu Mpix/s)\r\n",
                      t->name, n, on, on / n, (DWORD)((ULONGLONG)px * n / on));
        e9(buf);
    }
    e9("gdibench: done\r\n");

    ShowCursor(TRUE);
    ReleaseDC(wnd, dc);
    DestroyWindow(wnd);
    ExitProcess(0);
}
