/* SPDX-License-Identifier: MIT */
/*
 * gdibench.c - times the GDI operations a Win98 desktop is made of, with
 * nv50.drv's GPU drawing on and off (drv16/design.md section 3,
 * "Measured effect"; docs/history/hardware-2026-12-13.md has the numbers).
 *
 * Covers the screen with a topmost popup, hides the cursor (so the DIB
 * engine never has to exclude it), and runs each test twice: GPU drawing
 * on, then off, switched through nv50.drv's private escape NV50_ESC_ACCEL
 * (drv16/nv50drv.h). With another display driver the escape fails and only
 * one pass runs. Every test ends with GdiFlush and is timed with
 * QueryPerformanceCounter.
 *
 * "gdibench stats" only makes the driver log its BitBlt statistics.
 * "gdibench trap" provokes a PGRAPH trap and times the recovery (IRQ path).
 * "gdibench soak N" draws a random mix of everything for N minutes with the
 * cursor visible, runs the check every minute and switches the mode every
 * ten minutes (D4 "hours of use").
 * "gdibench matrix" runs the check in every 8, 16 and 32 bpp mode the
 * driver offers (EnumDisplaySettings), switching live with
 * ChangeDisplaySettings, and returns to the starting mode.
 * "gdibench check" instead compares: each case (ROPs, brushes, screen to
 * screen blits) is drawn on the same background once with GPU drawing on
 * and once with it off (the DIB engine, the reference), both read back
 * and compared pixel by pixel. Reports mismatches and how many operations
 * the GPU did (escape NV50_ESC_COUNT), so a case the driver hands to the
 * DIB engine is visible as "GPU 0".
 *
 * Output: where the driver logs (common/tlog.h: port 0xE9 in the VM,
 * $VM_DIR/debugcon.log, which ring-3 code in the System VM may write,
 * docs/toolchain.md "16-bit driver logging"; the VxD's ring on a PC,
 * NVLOG.EXE). Nothing is written to disk. No CRT startup; msvcrt only for
 * what GCC emits, audited by check_imports.
 */
#include <windows.h>
#include "../common/tlog.h"

#define NV50_ESC_ACCEL 0x4E35   /* drv16/nv50drv.h */
#define NV50_ESC_COUNT 0x4E36
#define NV50_ESC_LOG   0x4E37
#define NV50_ESC_TRAP  0x4E38

/* whole lines with their "\r\n" (common/tlog.h: port 0xE9 or the VxD's ring) */
static void say(const char *s)
{
    tlog_line(s, -1);
}

enum kind { FILL, SCROLL, PATINV, TEXT_T, TEXT_O, M2S, S2M, TEXT_T_SWOFF, FILL_SPACED };

struct test {
    const char *name;
    enum kind kind;
    int n, w, h;
};

static const struct test tests[] = {
    { "fill 64x64 PATCOPY",        FILL,   4000,   64,   64 },
    { "fill 512x512 PATCOPY",      FILL,    500,  512,  512 },
    /* each fill followed by 50 us of waiting: the GPU is idle at every call,
     * so (GPU - CPU) / n is the driver's submission cost, not the GPU's */
    { "fill 64x64, 50 us apart",   FILL_SPACED, 2000, 64,  64 },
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
    if (t->kind == TEXT_T || t->kind == TEXT_O || t->kind == TEXT_T_SWOFF) {
        SIZE sz;
        GetTextExtentPoint32A(dc, text60, 60, &sz);
        tw = sz.cx;
        th = sz.cy;
        SetBkMode(dc, t->kind == TEXT_O ? OPAQUE : TRANSPARENT);
    }
    GdiFlush();
    QueryPerformanceCounter(&a);
    for (i = 0; i < t->n; i++) {
        x = (i * 37) % (W - tw + 1);
        y = (i * 53) % (H - th + 1);
        switch (t->kind) {
        case FILL:   PatBlt(dc, x, y, tw, th, PATCOPY); break;
        case FILL_SPACED: {
            LARGE_INTEGER t0, t1;
            PatBlt(dc, x, y, tw, th, PATCOPY);
            QueryPerformanceCounter(&t0);
            do QueryPerformanceCounter(&t1); while ((t1.QuadPart - t0.QuadPart) * 1000000 < 50 * freq.QuadPart);
            break;
        }
        case PATINV: PatBlt(dc, x, y, tw, th, PATINVERT); break;
        case SCROLL: BitBlt(dc, 0, 0, W, H - 8, dc, 0, 8, SRCCOPY); break;
        case TEXT_T:
        case TEXT_O:
        case TEXT_T_SWOFF: TextOutA(dc, x, y, text60, 60); break;
        case M2S:    BitBlt(dc, x, y, tw, th, mem, 0, 0, SRCCOPY); break;
        case S2M:    BitBlt(mem, 0, 0, tw, th, dc, x, y, SRCCOPY); break;
        }
    }
    GdiFlush();
    GetPixel(dc, 0, 0);     /* a CPU read of the screen: waits for queued GPU work */
    QueryPerformanceCounter(&b);
    return (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / freq.QuadPart);
}

static DWORD pixels(const struct test *t)
{
    if (t->kind == SCROLL) return (DWORD)W * (DWORD)(H - 8);
    if (t->kind == TEXT_T || t->kind == TEXT_O || t->kind == TEXT_T_SWOFF) {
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

/* ------------------------------------------------------------ check mode */

enum brushkind { B_NONE, B_SOLID, B_HATCH, B_MONO, B_COLOR };
enum opkind { OP_PAT, OP_BLT };

struct ccase {
    const char *name;
    enum opkind op;
    DWORD rop;
    enum brushkind brush;
    int bk_transparent;
    int org_x, org_y;           /* brush origin */
    int x, y, w, h;             /* destination, relative to the test area */
    int sx, sy;                 /* source (OP_BLT), relative to the test area */
};

#define AX 301                  /* test area on the screen: odd position */
#define AY 203
#define AW 160
#define AH 120

static const struct ccase cases[] = {
    { "PATCOPY solid",            OP_PAT, PATCOPY,    B_SOLID, 0, 0, 0,  10, 10, 100, 50,  0,  0 },
    { "BLACKNESS",                OP_PAT, BLACKNESS,  B_NONE,  0, 0, 0,   5,  7,  33, 21,  0,  0 },
    { "WHITENESS",                OP_PAT, WHITENESS,  B_NONE,  0, 0, 0,   5,  7,  33, 21,  0,  0 },
    { "DSTINVERT",                OP_PAT, DSTINVERT,  B_NONE,  0, 0, 0,   3,  4, 120, 90,  0,  0 },
    { "PATINVERT solid",          OP_PAT, PATINVERT,  B_SOLID, 0, 0, 0,   3,  4, 120, 90,  0,  0 },
    { "PATCOPY hatched",          OP_PAT, PATCOPY,    B_HATCH, 0, 0, 0,   1,  2, 150, 100, 0,  0 },
    { "PATCOPY hatched transp.",  OP_PAT, PATCOPY,    B_HATCH, 1, 0, 0,   1,  2, 150, 100, 0,  0 },
    { "PATINVERT hatched",        OP_PAT, PATINVERT,  B_HATCH, 0, 0, 0,   1,  2, 150, 100, 0,  0 },
    { "PATCOPY mono pattern",     OP_PAT, PATCOPY,    B_MONO,  0, 0, 0,   7,  9, 131, 77,  0,  0 },
    { "PATINVERT mono pattern",   OP_PAT, PATINVERT,  B_MONO,  0, 0, 0,   7,  9, 131, 77,  0,  0 },
    { "PATCOPY color pattern",    OP_PAT, PATCOPY,    B_COLOR, 0, 0, 0,   7,  9, 131, 77,  0,  0 },
    { "PATCOPY color, org 3,5",   OP_PAT, PATCOPY,    B_COLOR, 0, 3, 5,   7,  9, 131, 77,  0,  0 },
    { "PATINVERT mono, org 1,6",  OP_PAT, PATINVERT,  B_MONO,  0, 1, 6,   7,  9, 131, 77,  0,  0 },
    { "PATCOPY solid 1x1",        OP_PAT, PATCOPY,    B_SOLID, 0, 0, 0,  50, 50,   1,  1,  0,  0 },
    { "PATCOPY hatched, full",    OP_PAT, PATCOPY,    B_HATCH, 0, 0, 0,   0,  0, 160, 120, 0,  0 },
    { "PATCOPY color, org, full", OP_PAT, PATCOPY,    B_COLOR, 0, 5, 2,   0,  0, 160, 120, 0,  0 },
    { "PATINVERT solid 1x60",     OP_PAT, PATINVERT,  B_SOLID, 0, 0, 0,  50, 30,   1, 60,  0,  0 },
    { "SRCCOPY right+down",       OP_BLT, SRCCOPY,    B_NONE,  0, 0, 0,  20, 15,  90, 70,  3,  2 },
    { "SRCCOPY left+up",          OP_BLT, SRCCOPY,    B_NONE,  0, 0, 0,   3,  2,  90, 70, 20, 15 },
    { "SRCINVERT",                OP_BLT, SRCINVERT,  B_NONE,  0, 0, 0,  20, 15,  90, 70,  3,  2 },
    { "SRCAND",                   OP_BLT, SRCAND,     B_NONE,  0, 0, 0,  20, 15,  90, 70,  3,  2 },
    { "SRCPAINT",                 OP_BLT, SRCPAINT,   B_NONE,  0, 0, 0,  20, 15,  90, 70,  3,  2 },
    { "NOTSRCCOPY",               OP_BLT, NOTSRCCOPY, B_NONE,  0, 0, 0,  20, 15,  90, 70,  3,  2 },
    { "MERGEPAINT",               OP_BLT, MERGEPAINT, B_NONE,  0, 0, 0,  20, 15,  90, 70,  3,  2 },
    { "MERGECOPY solid",          OP_BLT, MERGECOPY,  B_SOLID, 0, 0, 0,  20, 15,  90, 70,  3,  2 },
    { "0xB8074A solid",           OP_BLT, 0xB8074A,   B_SOLID, 0, 0, 0,  20, 15,  90, 70,  3,  2 },
    { "0xB8074A color pattern",   OP_BLT, 0xB8074A,   B_COLOR, 0, 0, 0,  20, 15,  90, 70,  3,  2 },
};
#define NCASES (int)(sizeof cases / sizeof cases[0])

static HDC bgdc, rddc;
static DWORD *rdbits;
static DWORD *result[2];

static HBRUSH make_brush(enum brushkind k)
{
    static const WORD halftone[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x33, 0xCC, 0x0F, 0xF0 };
    HBITMAP bm;
    HDC m;
    HBRUSH b;
    int x, y;
    switch (k) {
    case B_SOLID: return CreateSolidBrush(RGB(0x30, 0x90, 0xC0));
    case B_HATCH: return CreateHatchBrush(HS_DIAGCROSS, RGB(0xE0, 0x20, 0x40));
    case B_MONO:
        bm = CreateBitmap(8, 8, 1, 1, halftone);
        b = CreatePatternBrush(bm);
        DeleteObject(bm);
        return b;
    case B_COLOR:
        bm = CreateCompatibleBitmap(dc, 8, 8);
        m = CreateCompatibleDC(dc);
        SelectObject(m, bm);
        for (y = 0; y < 8; y++)
            for (x = 0; x < 8; x++)
                SetPixel(m, x, y, RGB(x * 32, y * 32, (x ^ y) * 32));
        DeleteDC(m);
        b = CreatePatternBrush(bm);
        DeleteObject(bm);
        return b;
    default:
        return NULL;
    }
}

/* The background: a memory bitmap with something different in every pixel
 * neighbourhood, copied to the test area before each run. */
static void make_background(void)
{
    HBITMAP bm = CreateCompatibleBitmap(dc, AW, AH);
    int x, y;
    bgdc = CreateCompatibleDC(dc);
    SelectObject(bgdc, bm);
    for (y = 0; y < AH; y++)
        for (x = 0; x < AW; x++)
            SetPixel(bgdc, x, y, RGB((x * 7 + y) & 0xFF, (y * 5 + x * 3) & 0xFF, ((x ^ y) * 9) & 0xFF));
}

static void make_readback(void)
{
    BITMAPINFO bi;
    void *bits;
    HBITMAP bm;
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = AW;
    bi.bmiHeader.biHeight = -AH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    rddc = CreateCompatibleDC(dc);
    SelectObject(rddc, bm);
    rdbits = (DWORD *)bits;
    result[0] = (DWORD *)GlobalAlloc(GMEM_FIXED, AW * AH * 4);
    result[1] = (DWORD *)GlobalAlloc(GMEM_FIXED, AW * AH * 4);
}

static void run_case(const struct ccase *c, DWORD *out)
{
    HBRUSH b = make_brush(c->brush), old = NULL;
    int i;
    BitBlt(dc, AX, AY, AW, AH, bgdc, 0, 0, SRCCOPY);
    SetBkMode(dc, c->bk_transparent ? TRANSPARENT : OPAQUE);
    SetTextColor(dc, RGB(0x10, 0x20, 0x30));
    SetBkColor(dc, RGB(0xF0, 0xE0, 0x80));
    SetBrushOrgEx(dc, c->org_x, c->org_y, NULL);
    if (b) old = (HBRUSH)SelectObject(dc, b);
    if (c->op == OP_PAT)
        PatBlt(dc, AX + c->x, AY + c->y, c->w, c->h, c->rop);
    else
        BitBlt(dc, AX + c->x, AY + c->y, c->w, c->h, dc, AX + c->sx, AY + c->sy, c->rop);
    if (b) {
        SelectObject(dc, old);
        DeleteObject(b);
    }
    SetBrushOrgEx(dc, 0, 0, NULL);
    GdiFlush();
    BitBlt(rddc, 0, 0, AW, AH, dc, AX, AY, SRCCOPY);
    GdiFlush();
    for (i = 0; i < AW * AH; i++) out[i] = rdbits[i] & 0x00FFFFFF;
}

static int check_bad_cases, check_gpu_cases;

static void run_check(void)
{
    char buf[256];
    int i, k, bad_cases = 0, gpu_cases = 0;
    make_background();
    make_readback();
    wsprintfA(buf, "gdicheck: %dx%dx%d, test area %dx%d at %d,%d, %d cases\r\n", W, H, BPP, AW, AH, AX, AY, NCASES);
    say(buf);
    for (i = 0; i < NCASES; i++) {
        const struct ccase *c = &cases[i];
        int before, after, bad = 0, first = -1;
        set_accel(1);
        before = ExtEscape(dc, NV50_ESC_COUNT, 0, NULL, 0, NULL);
        run_case(c, result[0]);
        after = ExtEscape(dc, NV50_ESC_COUNT, 0, NULL, 0, NULL);
        set_accel(0);
        run_case(c, result[1]);
        for (k = 0; k < AW * AH; k++)
            if (result[0][k] != result[1][k]) {
                if (first < 0) first = k;
                bad++;
            }
        if (after - before > 0) gpu_cases++;
        if (bad) bad_cases++;
        if (bad)
            wsprintfA(buf, "gdicheck: %-26s GPU %d  MISMATCH %d px, first at %d,%d: GPU %06lx, DIB engine %06lx\r\n",
                      c->name, after - before, bad, first % AW, first / AW, result[0][first], result[1][first]);
        else
            wsprintfA(buf, "gdicheck: %-26s GPU %d  ok\r\n", c->name, after - before);
        say(buf);
        pump(20);
    }
    set_accel(1);
    wsprintfA(buf, "gdicheck: %d cases, %d drawn by the GPU, %d mismatched\r\n", NCASES, gpu_cases, bad_cases);
    say(buf);
    check_bad_cases = bad_cases;
    check_gpu_cases = gpu_cases;
    DeleteDC(bgdc);
    DeleteDC(rddc);
    GlobalFree(result[0]);
    GlobalFree(result[1]);
}

/* ----------------------------------------------------------------- soak */

static DWORD rnd_state = 12345;
static DWORD rnd(DWORD n)
{
    rnd_state = rnd_state * 1103515245ul + 12345ul;
    return (rnd_state >> 8) % n;
}

static void soak_one(void)
{
    static const DWORD rops[] = { SRCCOPY, SRCINVERT, SRCAND, SRCPAINT, NOTSRCCOPY, MERGEPAINT, 0xB8074A };
    int x = (int)rnd(W), y = (int)rnd(H), w = 1 + (int)rnd(W / 2), h = 1 + (int)rnd(H / 2);
    HBRUSH b = NULL, old = NULL;
    DWORD k = rnd(100);
    if (x + w > W) w = W - x;
    if (y + h > H) h = H - y;
    if (k < 70) {                       /* brushes for the PatBlt kinds */
        DWORD bk = rnd(4);
        b = make_brush(bk == 0 ? B_SOLID : bk == 1 ? B_HATCH : bk == 2 ? B_MONO : B_COLOR);
        old = (HBRUSH)SelectObject(dc, b);
        SetBrushOrgEx(dc, (int)rnd(8), (int)rnd(8), NULL);
    }
    if (k < 35)       PatBlt(dc, x, y, w, h, PATCOPY);
    else if (k < 50)  PatBlt(dc, x, y, w, h, PATINVERT);
    else if (k < 55)  PatBlt(dc, x, y, w, h, DSTINVERT);
    else if (k < 70)  BitBlt(dc, x, y, w, h, dc, (int)rnd(W - w + 1), (int)rnd(H - h + 1), rops[rnd(7)]);
    else if (k < 85)  { SetBkMode(dc, rnd(2) ? OPAQUE : TRANSPARENT); TextOutA(dc, x, y, text60, 1 + (int)rnd(59)); }
    else if (k < 95)  BitBlt(dc, x, y, w < 256 ? w : 256, h < 256 ? h : 256, mem, 0, 0, SRCCOPY);
    else              BitBlt(dc, (int)rnd(W - w + 1), (int)rnd(H - h + 1), w, h, dc, x, y, SRCCOPY);
    if (b) {
        SelectObject(dc, old);
        DeleteObject(b);
    }
}

static void soak(HWND wnd, int minutes)
{
    char buf[256];
    DWORD t0 = GetTickCount(), last_check = t0, ops = 0;
    int checks = 0, bad = 0, switches = 0;
    DEVMODEA start, dm;
    ShowCursor(TRUE);
    ZeroMemory(&start, sizeof start);
    start.dmSize = sizeof start;
    EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &start);
    wsprintfA(buf, "gdisoak: %d minutes at %dx%dx%d\r\n", minutes, W, H, BPP);
    say(buf);
    while (GetTickCount() - t0 < (DWORD)minutes * 60000ul) {
        int i;
        for (i = 0; i < 500; i++) soak_one();
        ops += 500;
        pump(10);
        if (GetTickCount() - last_check >= 60000ul) {
            DWORD m = (GetTickCount() - t0) / 60000ul;
            last_check = GetTickCount();
            run_check();
            checks++;
            if (check_bad_cases) bad++;
            wsprintfA(buf, "gdisoak: minute %lu, %lu operations, check %d: %d on the GPU, %d mismatched (%d checks, %d bad, %d mode switches)\r\n",
                      m, ops, checks, check_gpu_cases, check_bad_cases, checks, bad, switches);
            say(buf);
            ExtEscape(dc, NV50_ESC_LOG, 0, NULL, 0, NULL);
            if (m % 10 == 0) {          /* a live mode switch and back */
                DWORD n, k = 0, want = (DWORD)(switches * 4 + 1) % 15;   /* the want-th mode of 8 bpp and up */
                DEVMODEA pick = start;
                for (n = 0; ; n++) {
                    ZeroMemory(&dm, sizeof dm);
                    dm.dmSize = sizeof dm;
                    if (!EnumDisplaySettingsA(NULL, n, &dm)) break;
                    if (dm.dmBitsPerPel < 8) continue;
                    if (k++ == want) { pick = dm; break; }
                }
                dm = pick;
                dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
                ReleaseDC(wnd, dc);
                ChangeDisplaySettingsA(&dm, 0);
                pump(2000);
                start.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
                ChangeDisplaySettingsA(&start, 0);
                W = GetSystemMetrics(SM_CXSCREEN);
                H = GetSystemMetrics(SM_CYSCREEN);
                SetWindowPos(wnd, HWND_TOPMOST, 0, 0, W, H, SWP_SHOWWINDOW);
                pump(1500);
                dc = GetDC(wnd);
                SelectObject(dc, GetStockObject(ANSI_VAR_FONT));
                switches++;
                wsprintfA(buf, "gdisoak: switched to %lux%lux%lu and back\r\n", dm.dmPelsWidth, dm.dmPelsHeight,
                          dm.dmBitsPerPel);
                say(buf);
            }
        }
    }
    wsprintfA(buf, "gdisoak: done, %d minutes, %lu operations, %d checks, %d bad, %d mode switches\r\n", minutes, ops,
              checks, bad, switches);
    say(buf);
}

/* Every mode of 8 bpp and up: switch, cover the screen, check, next. */
static void run_matrix(HWND wnd)
{
    DEVMODEA dm, start;
    char buf[256];
    DWORD i;
    int n = 0, bad = 0, failed = 0;
    ZeroMemory(&start, sizeof start);
    start.dmSize = sizeof start;
    EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &start);
    for (i = 0; ; i++) {
        LONG r;
        ZeroMemory(&dm, sizeof dm);
        dm.dmSize = sizeof dm;
        if (!EnumDisplaySettingsA(NULL, i, &dm)) break;
        if (dm.dmBitsPerPel < 8) continue;
        dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
        ReleaseDC(wnd, dc);
        r = ChangeDisplaySettingsA(&dm, 0);
        W = GetSystemMetrics(SM_CXSCREEN);
        H = GetSystemMetrics(SM_CYSCREEN);
        SetWindowPos(wnd, HWND_TOPMOST, 0, 0, W, H, SWP_SHOWWINDOW);
        pump(1500);
        dc = GetDC(wnd);
        BPP = GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES);
        if (r != DISP_CHANGE_SUCCESSFUL || W != (int)dm.dmPelsWidth || BPP != (int)dm.dmBitsPerPel) {
            wsprintfA(buf, "gdimatrix: %lux%lux%lu: ChangeDisplaySettings %ld, now %dx%dx%d\r\n", dm.dmPelsWidth,
                      dm.dmPelsHeight, dm.dmBitsPerPel, r, W, H, BPP);
            say(buf);
            failed++;
            continue;
        }
        n++;
        run_check();
        if (check_bad_cases) bad++;
        wsprintfA(buf, "gdimatrix: %dx%dx%d: %d cases on the GPU, %d mismatched\r\n", W, H, BPP,
                  check_gpu_cases, check_bad_cases);
        say(buf);
    }
    ReleaseDC(wnd, dc);
    start.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    ChangeDisplaySettingsA(&start, 0);
    pump(1500);
    dc = GetDC(wnd);
    wsprintfA(buf, "gdimatrix: %d modes checked, %d with mismatches, %d could not be set\r\n", n, bad, failed);
    say(buf);
}

void __stdcall start(void)
{
    char buf[256];
    WNDCLASSA wc;
    HWND wnd;
    HBRUSH br;
    HBITMAP bm;
    DWORD us[3][16];
    int gpu_ops[16];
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
    {
        const char *cl = GetCommandLineA();
        int j;
        for (j = 0; cl[j]; j++)         /* "gdibench soak N" */
            if (cl[j] == 's' && cl[j + 1] == 'o' && cl[j + 2] == 'a' && cl[j + 3] == 'k')
                break;
        if (cl[j]) {
            int minutes = 0, q = j + 4;
            while (cl[q] == ' ') q++;
            while (cl[q] >= '0' && cl[q] <= '9') minutes = minutes * 10 + (cl[q++] - '0');
            if (minutes <= 0) minutes = 60;
            if (was == 1 || was == 2) soak(wnd, minutes);
            else say("gdisoak: needs nv50.drv\r\n");
            say("gdibench: done\r\n");
            ReleaseDC(wnd, dc);
            DestroyWindow(wnd);
            ExitProcess(0);
        }
        for (j = 0; cl[j]; j++)         /* "gdibench trap": provoke a PGRAPH trap, time the recovery */
            if (cl[j] == 't' && cl[j + 1] == 'r' && cl[j + 2] == 'a' && cl[j + 3] == 'p')
                break;
        if (cl[j]) {
            LARGE_INTEGER a, b;
            int r;
            QueryPerformanceCounter(&a);
            r = ExtEscape(dc, NV50_ESC_TRAP, 0, NULL, 0, NULL);
            QueryPerformanceCounter(&b);
            wsprintfA(buf, "gdibench: trap test: escape %d (2 = acceleration survived), %lu us\r\n", r,
                      (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / freq.QuadPart));
            say(buf);
            say("gdibench: done\r\n");
            ShowCursor(TRUE);
            ReleaseDC(wnd, dc);
            DestroyWindow(wnd);
            ExitProcess(0);
        }
        for (j = 0; cl[j]; j++)         /* "gdibench stats": only the driver's statistics */
            if (cl[j] == 's' && cl[j + 1] == 't' && cl[j + 2] == 'a' && cl[j + 3] == 't' && cl[j + 4] == 's')
                break;
        if (cl[j]) {
            ExtEscape(dc, NV50_ESC_LOG, 0, NULL, 0, NULL);
            say("gdibench: done\r\n");
            ShowCursor(TRUE);
            ReleaseDC(wnd, dc);
            DestroyWindow(wnd);
            ExitProcess(0);
        }
        for (j = 0; cl[j]; j++)
            if ((cl[j] == 'c' && cl[j + 1] == 'h' && cl[j + 2] == 'e' && cl[j + 3] == 'c' && cl[j + 4] == 'k') ||
                (cl[j] == 'm' && cl[j + 1] == 'a' && cl[j + 2] == 't' && cl[j + 3] == 'r'))
                break;
        if (cl[j]) {
            int m;
            for (m = 0; cl[m]; m++)
                if (cl[m] == 'm' && cl[m + 1] == 'a' && cl[m + 2] == 't' && cl[m + 3] == 'r') break;
            if (!(was == 1 || was == 2)) say("gdicheck: needs nv50.drv (escape 0x4E35)\r\n");
            else if (cl[m]) run_matrix(wnd);
            else run_check();
            say("gdibench: done\r\n");
            ShowCursor(TRUE);
            ReleaseDC(wnd, dc);
            DestroyWindow(wnd);
            ExitProcess(0);
        }
    }
    passes = (was == 1 || was == 2) ? 3 : 1;    /* GPU, CPU, GPU again (order effects) */
    wsprintfA(buf, "gdibench: %dx%dx%d, QPC %lu Hz, nv50.drv escape %d (%s)\r\n", W, H, BPP,
              (DWORD)freq.QuadPart, was, passes == 3 ? "GPU, CPU, GPU again; GPU = the better run" : "one pass");
    say(buf);

    for (pass = 0; pass < passes; pass++) {
        if (passes == 3) set_accel(pass == 1 ? 0 : 1);
        for (i = 0; i < NTESTS; i++) {
            int c0 = ExtEscape(dc, NV50_ESC_COUNT, 0, NULL, 0, NULL);
            int swoff = tests[i].kind == TEXT_T_SWOFF && passes == 3 && pass != 1;
            if (swoff) set_accel(0);
            us[pass][i] = run(&tests[i]);
            if (swoff) set_accel(1);
            if (pass == 0) gpu_ops[i] = ExtEscape(dc, NV50_ESC_COUNT, 0, NULL, 0, NULL) - c0;
            pump(50);
        }
    }
    if (passes == 3) set_accel(was == 2 ? 1 : 0);

    for (i = 0; i < NTESTS; i++) {
        const struct test *t = &tests[i];
        DWORD px = pixels(t), n = (DWORD)t->n;
        DWORD on = us[0][i] ? us[0][i] : 1, off = passes == 3 && us[1][i] ? us[1][i] : 1;
        DWORD again = passes == 3 && us[2][i] ? us[2][i] : 1;
        if (again < on) on = again;     /* the better of the two GPU runs */
        if (passes == 3)
            wsprintfA(buf, "gdibench: %-27s x%-4lu  GPU %8lu us (%5lu us/op, %4lu Mpix/s, %d GPU ops)  CPU %8lu us (%5lu us/op, %4lu Mpix/s)  x%lu.%lu\r\n",
                      t->name, n, on, on / n, (DWORD)((ULONGLONG)px * n / on), gpu_ops[i], off, off / n,
                      (DWORD)((ULONGLONG)px * n / off), off / on, (off * 10 / on) % 10);
        else
            wsprintfA(buf, "gdibench: %-27s x%-4lu  %8lu us (%5lu us/op, %4lu Mpix/s)\r\n",
                      t->name, n, on, on / n, (DWORD)((ULONGLONG)px * n / on));
        say(buf);
    }
    if (passes == 3)
        for (i = 0; i < NTESTS; i++) {
            wsprintfA(buf, "gdibench: raw %-27s GPU %lu us, CPU %lu us, GPU again %lu us\r\n",
                      tests[i].name, us[0][i], us[1][i], us[2][i]);
            say(buf);
        }
    say("gdibench: done\r\n");

    ShowCursor(TRUE);
    ReleaseDC(wnd, dc);
    DestroyWindow(wnd);
    ExitProcess(0);
}
