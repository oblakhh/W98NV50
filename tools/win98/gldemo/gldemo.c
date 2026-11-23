/* SPDX-License-Identifier: MIT */
/*
 * gldemo.c - a small visible OpenGL program that does what a game does
 * with its window and the display (docs/history/plans/opengl-plan.md steps G6
 * and G7, gates 8.1 and 8.2): a textured cube turning over a textured floor,
 * in a window or full screen at a mode it sets itself, with a swap
 * interval, a gamma ramp, a frame counter in the picture, and the checks a
 * program can make of its own picture.
 *
 *   gldemo [WxH] [full | full=WxHxBPP] [interval=N] [gamma=G] [secs=N]
 *          [front] [at=X,Y] [always] [nap=N] [modes[=SECS]] [cycle=N] [ms=N]
 *
 *   WxH          the window's client area (default 640x480)
 *   full         full screen at the desktop's mode; full=WxHxBPP at that
 *                mode (ChangeDisplaySettings, CDS_FULLSCREEN, as the games
 *                do; the desktop's mode comes back at the end). Alt+Tab
 *                away minimises the window and gives the desktop its mode
 *                back, the way back sets the mode again (Quake 2's
 *                AppActivate)
 *   interval=N   wglSwapIntervalEXT(N) when the driver has it (logged
 *                when not)
 *   gamma=G      SetDeviceGammaRamp on the window's DC with the curve
 *                out = in ^ (1 / (G / 10)) (gamma=13: 1.3, brighter), the
 *                ramp found at the start put back at the end and while
 *                the program is not the active one (Quake III's way)
 *   secs=N       ends by itself after N seconds (default: runs until Esc)
 *   front        draws with glDrawBuffer(GL_FRONT) and glFinish instead
 *                of swapping
 *   at=X,Y       the window's place (default 80,60)
 *   always       goes on drawing while another program is the active one
 *                (a game does not: it sleeps; this is for watching the
 *                driver drop frames under a full-screen DOS box,
 *                tools/vm/gl-dosbox.sh)
 *   nap=N        sleeps N ms after every frame (with `always`: leaves the
 *                processor to the DOS box that is being opened)
 *   modes        gate 8.2's "every mode": for each 16- and 32-bpp mode
 *                EnumDisplaySettings lists (each size once a depth), full
 *                screen at it for SECS seconds (default 2) with a new
 *                window and context, the picture checked, then the next
 *   cycle=N      N times full screen at the mode given and back to the
 *                window, 2 s each, the picture checked in both
 *   ms=N         the window's pixel format through wglChoosePixelFormatARB
 *                (docs/history/plans/msaa-plan.md WP1) with N samples (0: none
 *                asked), its pointer taken the way NeHe 46 and Soldier of
 *                Fortune II take it: under a dummy window's context that
 *                is deleted before the real window's format is chosen;
 *                with no such format (or no WGL_ARB_pixel_format)
 *                ChoosePixelFormat's, as those programs fall back. The
 *                format, GL_SAMPLE_BUFFERS and GL_SAMPLES are logged
 *
 *   Keys: Esc ends; V the next swap interval (0, 1, 2); G the gamma ramp
 *   on and off; F the front buffer on and off.
 *
 * The picture carries four 8-pixel squares in its corners (red lower
 * left, green lower right, blue upper left, white upper right) and the
 * frame rate in seven-segment digits at the top. Once a second (and at
 * the end of every step of `modes` and `cycle`) the program reads the
 * squares back from the screen with GDI and logs "gldemo: ok ..." or
 * "gldemo: FAIL ..." with the frame rate; a window that is covered or
 * not in front is not judged. Lines go where the driver logs
 * (common/tlog.h); the last is "gldemo: done: N failure(s)". OPENGL32.DLL
 * is bound at run time, as the games bind it. Calls GL 1.1 entries that
 * step G5 has: immediate mode, one texture, the depth test.
 */
#include <windows.h>
#include "../common/tlog.h"
#include "glapi.h"
#include "gen/gl_entries.h"
#include "wgl.h"

static unsigned fails, checks;
static HINSTANCE inst;
static HMODULE ogl;

static HGLRC (WINAPI *p_wglCreateContext)(HDC);
static BOOL (WINAPI *p_wglMakeCurrent)(HDC, HGLRC);
static BOOL (WINAPI *p_wglDeleteContext)(HGLRC);
static PROC (WINAPI *p_wglGetProcAddress)(LPCSTR);
static int (WINAPI *p_wglSwapIntervalEXT)(int);
static int (WINAPI *p_wglGetSwapIntervalEXT)(void);
static BOOL (WINAPI *p_wglChoosePixelFormatARB)(HDC, const int *, const FLOAT *, UINT, int *, UINT *);
static const char *(WINAPI *p_wglGetExtensionsStringARB)(HDC);

#define GLFUNCS(X) X(Clear) X(ClearColor) X(Enable) X(Disable) X(Viewport) X(MatrixMode) X(LoadIdentity) X(Frustum) \
    X(Ortho) X(Translatef) X(Rotatef) X(Begin) X(End) X(TexCoord2f) X(Vertex3f) X(Vertex2f) X(Color3f) X(TexImage2D) \
    X(TexParameteri) X(BindTexture) X(DepthFunc) X(Finish) X(Flush) X(DrawBuffer) X(GetString) X(GetError) X(TexEnvi) \
    X(GetIntegerv)
#define X(n) static gl_pfn_##n gl##n;
GLFUNCS(X)
#undef X

static void out(const char *fmt, ...)
{
    char line[1100];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(line, fmt, ap);
    va_end(ap);
    tlog_say("gldemo: ", line);
}

static void check(int ok, const char *fmt, ...)
{
    char line[1100];
    va_list ap;
    lstrcpyA(line, ok ? "ok   " : "FAIL ");
    va_start(ap, fmt);
    wvsprintfA(line + 5, fmt, ap);
    va_end(ap);
    checks++;
    if (!ok) fails++;
    tlog_say("gldemo: ", line);
}

static LONGLONG now_us(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1000000 / f.QuadPart;
}

/* x ^ y for x > 0 on the x87 (no C runtime) */
static double power(double x, double y)
{
    double r;
    __asm__("fyl2x; fld %%st(0); frndint; fxch; fsub %%st(1), %%st; f2xm1; fld1; faddp; fscale; fstp %%st(1)"
            : "=t"(r) : "0"(x), "u"(y) : "st(1)");
    return r;
}

/* ------------------------------------------------------------ state */

static struct {
    int w, h;                           /* the window's client area as asked */
    int x, y;
    int full, fw, fh, fbpp;             /* full screen, and its mode (0: the desktop's) */
    int interval, have_interval;        /* -1: not asked */
    int gamma;                          /* tenths; 0: none */
    int secs, front;
    int modes, mode_secs, cycle;
    int always, nap;
    int ms;                             /* ms=N: samples through wglChoosePixelFormatARB; -1: not asked */
} opt = { 640, 480, 80, 60, 0, 0, 0, 0, -1, 0, 0, 0, 0, 0, 2, 0, 0, 0, -1 };

static HWND hwnd;
static HDC dc;
static HGLRC rc;
static int cw, ch;                      /* the client area now */
static int active = 1, mode_set, quit, gamma_on, gamma_saved;
static WORD ramp_old[3][256], ramp_new[3][256];
static DWORD fps100;                    /* the last second's frame rate in hundredths */
static DWORD frames;
static DEVMODEA full_dm;

/* ------------------------------------------------------------ gamma, mode */

static void gamma_apply(int on)
{
    BOOL ok;
    if (!opt.gamma || !gamma_saved || on == gamma_on) return;
    ok = SetDeviceGammaRamp(dc, on ? ramp_new : ramp_old);
    out("info gamma %s: SetDeviceGammaRamp %d (error %lu)", on ? "on" : "off", ok, ok ? 0 : GetLastError());
    if (ok) gamma_on = on;
}

static void gamma_init(void)
{
    int i, k;
    HDC desk;
    if (!opt.gamma) return;
    desk = GetDC(GetDesktopWindow());
    gamma_saved = GetDeviceGammaRamp(desk, ramp_old);
    ReleaseDC(GetDesktopWindow(), desk);
    if (!gamma_saved) {
        out("info gamma: GetDeviceGammaRamp fails (error %lu): the display driver offers no gamma ramp; none set", GetLastError());
        return;
    }
    for (i = 0; i < 256; i++) {
        double v = i ? power(i / 255.0, 10.0 / opt.gamma) * 65535.0 + 0.5 : 0.0;
        for (k = 0; k < 3; k++) ramp_new[k][i] = (WORD)(v > 65535.0 ? 65535.0 : v);
    }
    out("info gamma %d.%d: entry 64 %04x, 128 %04x, 192 %04x (the ramp found: %04x, %04x, %04x)", opt.gamma / 10, opt.gamma % 10,
        ramp_new[0][64], ramp_new[0][128], ramp_new[0][192], ramp_old[0][64], ramp_old[0][128], ramp_old[0][192]);
}

static int mode_apply(int on)
{
    LONG r;
    if (on == mode_set) return 0;
    if (on) {
        r = ChangeDisplaySettingsA(&full_dm, CDS_FULLSCREEN);
        out("info ChangeDisplaySettings %lux%lux%lu: %ld", full_dm.dmPelsWidth, full_dm.dmPelsHeight, full_dm.dmBitsPerPel, r);
        if (r != DISP_CHANGE_SUCCESSFUL) return 1;
    } else {
        r = ChangeDisplaySettingsA(NULL, 0);
        out("info ChangeDisplaySettings back to the desktop's mode: %ld", r);
    }
    mode_set = on;
    return 0;
}

/* ------------------------------------------------------------ the window */

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_SIZE:
        cw = LOWORD(lp);
        ch = HIWORD(lp);
        return 0;
    case WM_ACTIVATEAPP:
        /* Quake 2's AppActivate: away from a full-screen game the desktop
         * gets its mode and its ramp back and the window is minimised */
        active = wp != 0;
        out("info WM_ACTIVATEAPP %d%s", active, opt.full ? " (full screen)" : "");
        if (h == hwnd && rc) {
            if (active) {
                if (opt.full) {
                    mode_apply(1);
                    ShowWindow(h, SW_RESTORE);
                    SetWindowPos(h, HWND_TOPMOST, 0, 0, (int)full_dm.dmPelsWidth, (int)full_dm.dmPelsHeight, 0);
                }
                gamma_apply(1);
            } else {
                gamma_apply(0);
                if (opt.full) {
                    ShowWindow(h, SW_MINIMIZE);
                    mode_apply(0);
                }
            }
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) quit = 1;
        else if (wp == 'V' && p_wglSwapIntervalEXT) {
            opt.interval = (p_wglGetSwapIntervalEXT() + 1) % 3;
            out("info wglSwapIntervalEXT(%d): %d", opt.interval, p_wglSwapIntervalEXT(opt.interval));
        } else if (wp == 'G') gamma_apply(!gamma_on);
        else if (wp == 'F') {
            opt.front = !opt.front;
            glDrawBuffer(opt.front ? GL_FRONT : GL_BACK);
            out("info glDrawBuffer(%s)", opt.front ? "GL_FRONT" : "GL_BACK");
        }
        return 0;
    case WM_CLOSE:
        quit = 1;
        return 0;
    case WM_ERASEBKGND:
        return 1;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

static void texture(void)
{
    static GLubyte px[64 * 64 * 4];
    int x, y;
    for (y = 0; y < 64; y++)
        for (x = 0; x < 64; x++) {
            GLubyte *p = px + (y * 64 + x) * 4;
            int c = ((x >> 3) ^ (y >> 3)) & 1;
            p[0] = (GLubyte)(c ? 255 : 40 + x * 2);
            p[1] = (GLubyte)(c ? 220 : 40 + y * 2);
            p[2] = (GLubyte)(c ? 160 : 90);
            p[3] = 255;
        }
    glBindTexture(GL_TEXTURE_2D, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

static void window_close(void)
{
    if (rc) {
        gamma_apply(0);
        p_wglMakeCurrent(NULL, NULL);
        p_wglDeleteContext(rc);
        rc = NULL;
    }
    if (dc) ReleaseDC(hwnd, dc);
    dc = NULL;
    if (hwnd) DestroyWindow(hwnd);
    hwnd = NULL;
    pump();
}

/* ms=N: the pointers under a dummy window's context, which goes with its
 * window before the real window's format is chosen (NeHe 46, Soldier of
 * Fortune II); once a run. 0, or non-zero: no WGL_ARB_pixel_format */
static int ms_pointers(void)
{
    static int asked;
    static const char cls[] = "gldemo-dummy";
    PIXELFORMATDESCRIPTOR want, got;
    HWND w;
    HDC d;
    HGLRC r;
    int pf;
    if (asked) return !p_wglChoosePixelFormatARB;
    asked = 1;
    {
        WNDCLASSA wc;
        ZeroMemory(&wc, sizeof wc);
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = inst;
        wc.lpszClassName = cls;
        RegisterClassA(&wc);
    }
    if (!(w = CreateWindowExA(0, cls, cls, WS_POPUP, 0, 0, 32, 32, NULL, NULL, inst, NULL)) || !(d = GetDC(w))) {
        check(0, "ms=%d: a dummy window", opt.ms);
        if (w) DestroyWindow(w);
        return 1;
    }
    ZeroMemory(&want, sizeof want);
    want.nSize = sizeof want;
    want.nVersion = 1;
    want.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    want.iPixelType = PFD_TYPE_RGBA;
    want.cColorBits = 24;
    want.cDepthBits = 32;
    ZeroMemory(&got, sizeof got);
    if ((pf = ChoosePixelFormat(d, &want)) && DescribePixelFormat(d, pf, sizeof got, &got) && SetPixelFormat(d, pf, &got) &&
        (r = p_wglCreateContext(d)) != NULL) {
        if (p_wglMakeCurrent(d, r) && p_wglGetProcAddress) {
            p_wglChoosePixelFormatARB = (void *)p_wglGetProcAddress("wglChoosePixelFormatARB");
            p_wglGetExtensionsStringARB = (void *)p_wglGetProcAddress("wglGetExtensionsStringARB");
            out("info ms=%d: under a dummy window's context (format %d): wglChoosePixelFormatARB %s, WGL string \"%s\"", opt.ms,
                pf, p_wglChoosePixelFormatARB ? "there" : "not offered",
                p_wglGetExtensionsStringARB ? p_wglGetExtensionsStringARB(d) : "(no wglGetExtensionsStringARB)");
        }
        p_wglMakeCurrent(NULL, NULL);
        p_wglDeleteContext(r);
    }
    ReleaseDC(w, d);
    DestroyWindow(w);
    pump();
    return !p_wglChoosePixelFormatARB;
}

/* ms=N: the format wglChoosePixelFormatARB puts first for the window (no
 * context current); 0: none */
static int ms_format(void)
{
    int il[] = { WGL_DRAW_TO_WINDOW_ARB, 1, WGL_SUPPORT_OPENGL_ARB, 1, WGL_DOUBLE_BUFFER_ARB, 1,
                 WGL_ACCELERATION_ARB, WGL_FULL_ACCELERATION_ARB, WGL_PIXEL_TYPE_ARB, WGL_TYPE_RGBA_ARB,
                 WGL_COLOR_BITS_ARB, 16, WGL_DEPTH_BITS_ARB, 24, WGL_SAMPLE_BUFFERS_ARB, 1, WGL_SAMPLES_ARB, 0, 0, 0 };
    int f[4] = { 0, 0, 0, 0 };
    UINT n = 0;
    if (ms_pointers()) {
        out("info ms=%d: no wglChoosePixelFormatARB: ChoosePixelFormat's format", opt.ms);
        return 0;
    }
    if (GetDeviceCaps(dc, BITSPIXEL) > 16) il[11] = 24;
    if (opt.ms > 0) il[17] = opt.ms;
    else il[14] = 0;                    /* ms=0: no samples asked, the list ends before them */
    if (!p_wglChoosePixelFormatARB(dc, il, NULL, 4, f, &n) || !n) {
        out("info ms=%d: wglChoosePixelFormatARB gives no format (%lu formats, error %lu): ChoosePixelFormat's format", opt.ms,
            (DWORD)n, GetLastError());
        return 0;
    }
    out("info ms=%d: wglChoosePixelFormatARB with no context current: %lu formats, %d %d %d %d", opt.ms, (DWORD)n, f[0], f[1],
        f[2], f[3]);
    return f[0];
}

/* the window (full screen: the mode first, as the games do), its pixel
 * format and context; 0, or non-zero (said) */
static int window_open(void)
{
    static int registered;
    PIXELFORMATDESCRIPTOR want, got;
    RECT r;
    int pf;
    if (!registered) {
        WNDCLASSA wc;
        ZeroMemory(&wc, sizeof wc);
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = wndproc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
        wc.lpszClassName = "gldemo";
        RegisterClassA(&wc);
        registered = 1;
    }
    if (opt.full) {
        ZeroMemory(&full_dm, sizeof full_dm);
        full_dm.dmSize = sizeof full_dm;
        if (opt.fw) {
            full_dm.dmPelsWidth = (DWORD)opt.fw;
            full_dm.dmPelsHeight = (DWORD)opt.fh;
            full_dm.dmBitsPerPel = (DWORD)opt.fbpp;
        } else {
            HDC s = GetDC(NULL);
            full_dm.dmPelsWidth = (DWORD)GetSystemMetrics(SM_CXSCREEN);
            full_dm.dmPelsHeight = (DWORD)GetSystemMetrics(SM_CYSCREEN);
            full_dm.dmBitsPerPel = (DWORD)GetDeviceCaps(s, BITSPIXEL);
            ReleaseDC(NULL, s);
        }
        full_dm.dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT;
        if (mode_apply(1)) {
            check(0, "full screen: the mode %lux%lux%lu", full_dm.dmPelsWidth, full_dm.dmPelsHeight, full_dm.dmBitsPerPel);
            return 1;
        }
        hwnd = CreateWindowExA(WS_EX_TOPMOST, "gldemo", "gldemo", WS_POPUP | WS_VISIBLE, 0, 0, (int)full_dm.dmPelsWidth,
                               (int)full_dm.dmPelsHeight, NULL, NULL, inst, NULL);
    } else {
        r.left = r.top = 0;
        r.right = opt.w;
        r.bottom = opt.h;
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        hwnd = CreateWindowExA(0, "gldemo", "gldemo", WS_OVERLAPPEDWINDOW | WS_VISIBLE, opt.x, opt.y, r.right - r.left,
                               r.bottom - r.top, NULL, NULL, inst, NULL);
    }
    if (!hwnd || !(dc = GetDC(hwnd))) {
        check(0, "a window");
        return 1;
    }
    SetForegroundWindow(hwnd);
    pump();
    GetClientRect(hwnd, &r);
    cw = r.right;
    ch = r.bottom;
    ZeroMemory(&want, sizeof want);
    want.nSize = sizeof want;
    want.nVersion = 1;
    want.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    want.iPixelType = PFD_TYPE_RGBA;
    want.cColorBits = 24;               /* Quake 2's request */
    want.cDepthBits = 32;
    want.iLayerType = PFD_MAIN_PLANE;
    ZeroMemory(&got, sizeof got);
    pf = opt.ms >= 0 ? ms_format() : 0;
    if (!pf) pf = ChoosePixelFormat(dc, &want);
    if (!pf || !DescribePixelFormat(dc, pf, sizeof got, &got) || !SetPixelFormat(dc, pf, &got) ||
        !(rc = p_wglCreateContext(dc)) || !p_wglMakeCurrent(dc, rc)) {
        check(0, "a pixel format and a context (format %d, error %lu)", pf, GetLastError());
        window_close();
        return 1;
    }
    p_wglSwapIntervalEXT = p_wglGetProcAddress ? (void *)p_wglGetProcAddress("wglSwapIntervalEXT") : NULL;
    p_wglGetSwapIntervalEXT = p_wglGetProcAddress ? (void *)p_wglGetProcAddress("wglGetSwapIntervalEXT") : NULL;
    out("info %s %dx%d, pixel format %d (%s, colour %u, depth %u, stencil %u); \"%s\", \"%s\"; wglSwapIntervalEXT %s",
        opt.full ? "full screen" : "window", cw, ch, pf, (got.dwFlags & PFD_GENERIC_FORMAT) ? "generic" : "ICD", got.cColorBits,
        got.cDepthBits, got.cStencilBits, (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION),
        p_wglSwapIntervalEXT ? "there" : "not offered");
    if (opt.ms >= 0) {
        GLint sb = -1, sm = -1;
        glGetIntegerv(GL_SAMPLE_BUFFERS, &sb);
        glGetIntegerv(GL_SAMPLES, &sm);
        out("info ms=%d: format %d, GL_SAMPLE_BUFFERS %d, GL_SAMPLES %d", opt.ms, pf, sb, sm);
    }
    if (opt.interval >= 0) {
        if (p_wglSwapIntervalEXT) out("info wglSwapIntervalEXT(%d): %d", opt.interval, p_wglSwapIntervalEXT(opt.interval));
        else out("info interval=%d: the driver has no wglSwapIntervalEXT", opt.interval);
    }
    texture();
    if (opt.front) glDrawBuffer(GL_FRONT);
    gamma_on = 0;
    gamma_apply(1);
    return 0;
}

/* ------------------------------------------------------------ the picture */

static void quad2(float x0, float y0, float x1, float y1)
{
    glVertex2f(x0, y0);
    glVertex2f(x1, y0);
    glVertex2f(x1, y1);
    glVertex2f(x0, y1);
}

/* a number in seven-segment digits, its lower left corner at (x, y), a
 * digit 12 x 20 pixels */
static void digits(float x, float y, DWORD v, int point_after)
{
    static const BYTE seg[10] = { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };
    char s[12];
    int n = wsprintfA(s, "%lu", v), i;
    for (i = 0; i < n; i++, x += 16) {
        BYTE b = seg[s[i] - '0'];
        if (b & 0x01) quad2(x + 2, y + 18, x + 10, y + 20);     /* a: top */
        if (b & 0x02) quad2(x + 10, y + 10, x + 12, y + 18);    /* b: upper right */
        if (b & 0x04) quad2(x + 10, y + 2, x + 12, y + 10);     /* c: lower right */
        if (b & 0x08) quad2(x + 2, y, x + 10, y + 2);           /* d: bottom */
        if (b & 0x10) quad2(x, y + 2, x + 2, y + 10);           /* e: lower left */
        if (b & 0x20) quad2(x, y + 10, x + 2, y + 18);          /* f: upper left */
        if (b & 0x40) quad2(x + 2, y + 9, x + 10, y + 11);      /* g: middle */
        if (i == n - 1 - point_after && point_after) quad2(x + 13, y, x + 15, y + 2);
    }
}

static void cube(void)
{
    static const float v[8][3] = { { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 }, { -1, 1, -1 },
                                   { -1, -1, 1 },  { 1, -1, 1 },  { 1, 1, 1 },  { -1, 1, 1 } };
    static const int f[6][4] = { { 4, 5, 6, 7 }, { 1, 0, 3, 2 }, { 5, 1, 2, 6 }, { 0, 4, 7, 3 }, { 7, 6, 2, 3 }, { 0, 1, 5, 4 } };
    static const float col[6][3] = { { 1, 1, 1 }, { 1, 0.6f, 0.6f }, { 0.6f, 1, 0.6f }, { 0.6f, 0.6f, 1 }, { 1, 1, 0.6f }, { 0.6f, 1, 1 } };
    static const float tc[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    int i, k;
    glBegin(GL_QUADS);
    for (i = 0; i < 6; i++) {
        glColor3f(col[i][0], col[i][1], col[i][2]);
        for (k = 0; k < 4; k++) {
            glTexCoord2f(tc[k][0], tc[k][1]);
            glVertex3f(v[f[i][k]][0], v[f[i][k]][1], v[f[i][k]][2]);
        }
    }
    glEnd();
}

static void frame(LONGLONG t)
{
    float a = (float)(t % 36000000) / 100000.0f;        /* a turn in 3.6 s */
    float w = (float)cw, h = (float)ch, bar;
    if (cw < 1 || ch < 1) return;
    glViewport(0, 0, cw, ch);
    glClearColor(0.19f, 0.19f, 0.19f, 1.0f);            /* 0x303030: the capture card takes it */
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-0.5 * w / h, 0.5 * w / h, -0.5, 0.5, 1.0, 50.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glTranslatef(0.0f, 0.0f, -5.0f);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 1);
    /* the floor */
    glColor3f(0.7f, 0.7f, 0.7f);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex3f(-6.0f, -1.6f, 4.0f);
    glTexCoord2f(6, 0); glVertex3f(6.0f, -1.6f, 4.0f);
    glTexCoord2f(6, 6); glVertex3f(6.0f, -1.6f, -12.0f);
    glTexCoord2f(0, 6); glVertex3f(-6.0f, -1.6f, -12.0f);
    glEnd();
    glRotatef(a, 0.3f, 1.0f, 0.2f);
    cube();
    /* the overlay, in window pixels */
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, w, 0.0, h, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glBegin(GL_QUADS);
    /* a bar that crosses the picture once a second: a tear shows as a step in it */
    bar = (float)(t % 1000000) / 1000000.0f * w;
    glColor3f(1.0f, 0.5f, 0.0f);
    quad2(bar, h * 0.25f, bar + 6.0f, h * 0.75f);
    glColor3f(1, 0, 0); quad2(0, 0, 8, 8);
    glColor3f(0, 1, 0); quad2(w - 8, 0, w, 8);
    glColor3f(0, 0, 1); quad2(0, h - 8, 8, h);
    glColor3f(1, 1, 1); quad2(w - 8, h - 8, w, h);
    glColor3f(1.0f, 1.0f, 0.2f);
    digits(16.0f, h - 30.0f, fps100 / 10, 1);
    glColor3f(0.6f, 0.9f, 0.6f);
    digits(16.0f, h - 56.0f, frames, 0);
    glEnd();
    if (opt.front) glFinish();
    else SwapBuffers(dc);
    frames++;
}

/* the four corner squares as the screen has them; judged only when the
 * window is the one in front and whole on the screen */
static void judge(const char *what)
{
    static const struct { int x, y, r, g, b; const char *name; } q[4] = {
        { 0, 1, 255, 0, 0, "red lower left" }, { 1, 1, 0, 255, 0, "green lower right" },
        { 0, 0, 0, 0, 255, "blue upper left" }, { 1, 0, 255, 255, 255, "white upper right" },
    };
    POINT o;
    HDC s;
    COLORREF c[4];
    int i, ok = 1, sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    if (!active || IsIconic(hwnd) || GetForegroundWindow() != hwnd) {
        out("info %s: not in front: the picture is not judged; %lu.%02lu fps, %lu frames", what, fps100 / 100, fps100 % 100, frames);
        return;
    }
    o.x = o.y = 0;
    ClientToScreen(hwnd, &o);
    if (o.x < 0 || o.y < 0 || o.x + cw > sw || o.y + ch > sh) {
        out("info %s: partly off the screen: the picture is not judged; %lu.%02lu fps", what, fps100 / 100, fps100 % 100);
        return;
    }
    glFinish();
    s = GetDC(NULL);
    for (i = 0; i < 4; i++) {
        c[i] = GetPixel(s, o.x + (q[i].x ? cw - 3 : 2), o.y + (q[i].y ? ch - 3 : 2));
        if (c[i] == CLR_INVALID || GetRValue(c[i]) / 16 != q[i].r / 16 || GetGValue(c[i]) / 16 != q[i].g / 16 ||
            GetBValue(c[i]) / 16 != q[i].b / 16) ok = 0;
    }
    ReleaseDC(NULL, s);
    check(ok, "%s: %dx%d at %ld,%ld on a %dx%d screen: corners %06lx %06lx %06lx %06lx (BGR; red, green, blue, white); "
          "%lu.%02lu fps, %lu frames, swap interval %d", what, cw, ch, o.x, o.y, sw, sh, (DWORD)c[0], (DWORD)c[1], (DWORD)c[2],
          (DWORD)c[3], fps100 / 100, fps100 % 100, frames, p_wglGetSwapIntervalEXT ? p_wglGetSwapIntervalEXT() : -1);
}

/* draws for `secs` seconds (0: until Esc), a judged line a second */
static void run(int secs, const char *what)
{
    LONGLONG t0 = now_us(), t1 = t0, t;
    DWORD f1 = frames;
    char title[80];
    while (!quit) {
        pump();
        if (quit) break;
        t = now_us();
        if ((!active && !opt.always) || IsIconic(hwnd)) Sleep(20);      /* not ours: no drawing (the games' way) */
        else {
            frame(t);
            if (opt.nap) Sleep((DWORD)opt.nap);
        }
        if (t - t1 >= 1000000) {
            fps100 = (DWORD)((LONGLONG)(frames - f1) * 100000000 / (t - t1));
            f1 = frames;
            t1 = t;
            judge(what);
            if (!opt.full && hwnd) {
                wsprintfA(title, "gldemo - %lu.%lu fps", fps100 / 100, fps100 % 100 / 10);
                SetWindowTextA(hwnd, title);
            }
        }
        if (secs && t - t0 >= (LONGLONG)secs * 1000000) break;
    }
    if (!quit && t1 != t0 && now_us() - t1 > 300000) judge(what);       /* the step's last picture */
}

/* ------------------------------------------------------------ modes, cycle */

static void all_modes(void)
{
    static struct { DWORD w, h, bpp; } list[96];
    DEVMODEA dm;
    unsigned n = 0, i, k;
    char what[60];
    for (i = 0; n < 96; i++) {
        ZeroMemory(&dm, sizeof dm);
        dm.dmSize = sizeof dm;
        if (!EnumDisplaySettingsA(NULL, i, &dm)) break;
        if (dm.dmBitsPerPel != 16 && dm.dmBitsPerPel != 32) continue;
        for (k = 0; k < n; k++)
            if (list[k].w == dm.dmPelsWidth && list[k].h == dm.dmPelsHeight && list[k].bpp == dm.dmBitsPerPel) break;
        if (k < n) continue;
        list[n].w = dm.dmPelsWidth;
        list[n].h = dm.dmPelsHeight;
        list[n].bpp = dm.dmBitsPerPel;
        n++;
    }
    out("info modes: %u modes of 16 and 32 bpp listed", n);
    opt.full = 1;
    for (i = 0; i < n && !quit; i++) {
        opt.fw = (int)list[i].w;
        opt.fh = (int)list[i].h;
        opt.fbpp = (int)list[i].bpp;
        wsprintfA(what, "mode %lux%lux%lu", list[i].w, list[i].h, list[i].bpp);
        if (window_open()) continue;
        run(opt.mode_secs, what);
        window_close();
        mode_apply(0);
        pump();
    }
}

static void cycles(void)
{
    char what[60];
    int i;
    for (i = 1; i <= opt.cycle && !quit; i++) {
        opt.full = 1;
        wsprintfA(what, "cycle %d full screen", i);
        if (!window_open()) run(2, what);
        window_close();
        mode_apply(0);
        pump();
        opt.full = 0;
        wsprintfA(what, "cycle %d window", i);
        if (!window_open()) run(2, what);
        window_close();
    }
}

/* ------------------------------------------------------------ main */

static int number(const char **s)
{
    int v = 0;
    while (**s >= '0' && **s <= '9') v = v * 10 + (*(*s)++ - '0');
    return v;
}

static int starts(const char *a, const char *b)
{
    while (*b && *a == *b) a++, b++;
    return !*b;
}

void WINAPI _start(void)
{
    static char cmd[512];
    char *p;
    inst = GetModuleHandleA(NULL);
    lstrcpynA(cmd, GetCommandLineA(), sizeof cmd);
    p = cmd;
    if (*p == '"') { for (p++; *p && *p != '"'; p++) ; if (*p) p++; }
    else while (*p && *p != ' ') p++;
    while (*p) {
        const char *a;
        while (*p == ' ') p++;
        if (!*p) break;
        a = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = 0;
        if (starts(a, "full=")) {
            a += 5;
            opt.full = 1;
            opt.fw = number(&a); if (*a) a++;
            opt.fh = number(&a); if (*a) a++;
            opt.fbpp = number(&a);
        } else if (starts(a, "full")) opt.full = 1;
        else if (starts(a, "interval=")) { a += 9; opt.interval = number(&a); }
        else if (starts(a, "gamma=")) { a += 6; opt.gamma = number(&a); }
        else if (starts(a, "secs=")) { a += 5; opt.secs = number(&a); }
        else if (starts(a, "front")) opt.front = 1;
        else if (starts(a, "always")) opt.always = 1;
        else if (starts(a, "nap=")) { a += 4; opt.nap = number(&a); }
        else if (starts(a, "at=")) { a += 3; opt.x = number(&a); if (*a) a++; opt.y = number(&a); }
        else if (starts(a, "modes=")) { a += 6; opt.modes = 1; opt.mode_secs = number(&a); }
        else if (starts(a, "modes")) opt.modes = 1;
        else if (starts(a, "cycle=")) { a += 6; opt.cycle = number(&a); }
        else if (starts(a, "ms=")) { a += 3; opt.ms = number(&a); }
        else if (*a >= '0' && *a <= '9') { opt.w = number(&a); if (*a) a++; opt.h = number(&a); }
        else out("info unknown argument \"%s\"", a);
    }
    if (opt.full && opt.fw && (!opt.fh || !opt.fbpp)) opt.fw = 0;
    if (!(ogl = LoadLibraryA("opengl32"))) {
        check(0, "LoadLibrary(\"opengl32\"): error %lu", GetLastError());
        goto done;
    }
    p_wglCreateContext = (void *)GetProcAddress(ogl, "wglCreateContext");
    p_wglMakeCurrent = (void *)GetProcAddress(ogl, "wglMakeCurrent");
    p_wglDeleteContext = (void *)GetProcAddress(ogl, "wglDeleteContext");
    p_wglGetProcAddress = (void *)GetProcAddress(ogl, "wglGetProcAddress");
    {
        int missing = 0;
#define X(n) if (!(gl##n = (void *)GetProcAddress(ogl, "gl" #n))) missing++;
        GLFUNCS(X)
#undef X
        if (missing || !p_wglCreateContext || !p_wglMakeCurrent || !p_wglDeleteContext) {
            check(0, "OPENGL32.DLL's entries (%d missing)", missing);
            goto done;
        }
    }
    gamma_init();
    if (opt.modes) all_modes();
    else if (opt.cycle) cycles();
    else if (!window_open()) {
        run(opt.secs, opt.full ? "full screen" : "window");
        window_close();
    }
    mode_apply(0);
    pump();
done:
    out("done: %u failure(s) of %u checks, %lu frames", fails, checks, frames);
    ExitProcess(fails ? 1 : 0);
}
