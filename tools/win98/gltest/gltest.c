/*
 * gltest.c - the guest's OpenGL conformance test (docs/plans/opengl-plan.md
 * section 6, step G2): the scenes of gl/tests/scenes.c, which build/gl-gpu
 * runs on the card from Linux, through the real path of an application:
 * GDI's pixel-format functions, the system's OPENGL32.DLL, and whatever
 * driver it loads (nv50gl.dll, the ICD).
 *
 *   gltest [bpp=N] [group | group/name | pf | swap | share | crash | generic] ...
 *
 *   basic, xform, raster, read, tex, and G8's arrays, cva, mtex, envadd,
 *   clip, stencil, bgra   the scene groups (gl/tests/scenes.h), each
 *            on three windows as gl-gpu's three configurations: 64x48 and
 *            67x53 on pixel format 1 (depth 24, stencil 8), 67x53 on format
 *            3 (depth 16); the colour format is the desktop's. The
 *            extension entries come from wglGetProcAddress, so G8's groups
 *            need a build whose caps.c reports their extensions (each
 *            row's commit, applied for the run: rule 1 keeps a row only
 *            when its case passes here); the info line names what is
 *            missing
 *   pf       the pixel formats as GDI describes them: ours first (ICD:
 *            neither generic flag), the system's generic ones after;
 *            ChoosePixelFormat's picks for the games' requests; a context
 *            on each of our formats whose bits are the descriptor's, with
 *            the raster scenes on format 2
 *   swap     a first swap: four coloured quarters, SwapBuffers, and the
 *            window's pixels on the screen read back with GDI
 *   share    wglShareLists (DrvShareLists, step G5): a fresh context takes
 *            the first one's texture names, each draws the other's
 *            textures, a deletion in one is seen in the other, a context
 *            with a texture of its own is refused
 *   crash    process death (step G4's check of CHAN_OWN and BO_OWN on the
 *            real path): a child process makes a context, draws and
 *            kills itself inside the frame (TerminateProcess: no DLL
 *            detach), once after a finished frame with new drawing
 *            written and not kicked, once inside glBegin; each time the
 *            VxD's buffer objects and channels (BO_STATS) come back to
 *            what they were before the child
 *   generic  for the switch GlOff = 1: no ICD format is listed and a
 *            context's renderer is "GDI Generic" (then nothing else runs)
 *   none:    every scene group, pf, swap, share
 *   bpp=N    first changes the desktop to N bits a pixel at its size, as a
 *            game does before it makes its window
 *            (ChangeDisplaySettings, CDS_FULLSCREEN), and back at the end:
 *            bpp=16 for the R5G6B5 formats, bpp=8 with generic (the driver
 *            offers no format there)
 *
 * Output where the driver logs (common/tlog.h): "gltest: ok ..." or
 * "gltest: FAIL ..." a check, "gltest: info ..." lines, and last
 * "gltest: done: N failure(s)" (docs/testing.md 3.1). OPENGL32.DLL is
 * bound at run time, by name, as the games bind it.
 */
#include <windows.h>
#include "../common/tlog.h"
#include "scenes.h"

static unsigned fails, checks;
static HMODULE ogl;
static HINSTANCE inst;

static HGLRC (WINAPI *p_wglCreateContext)(HDC);
static BOOL (WINAPI *p_wglMakeCurrent)(HDC, HGLRC);
static BOOL (WINAPI *p_wglDeleteContext)(HGLRC);
static PROC (WINAPI *p_wglGetProcAddress)(LPCSTR);
static BOOL (WINAPI *p_wglShareLists)(HGLRC, HGLRC);

static void out(const char *fmt, ...)
{
    char line[1100];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(line, fmt, ap);
    va_end(ap);
    tlog_say("gltest: ", line);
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
    tlog_say("gltest: ", line);
}

static void print(void *ctx, const char *line)
{
    (void)ctx;
    tlog_say("gltest: ", line);
}

static gl_proc proc(void *ctx, const char *name)
{
    (void)ctx;
    return (gl_proc)GetProcAddress(ogl, name);
}

/* an extension entry: wglGetProcAddress with the context current, which
 * reaches the driver's DrvGetProcAddress */
static gl_proc xproc(void *ctx, const char *name)
{
    (void)ctx;
    return p_wglGetProcAddress ? (gl_proc)p_wglGetProcAddress(name) : NULL;
}

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

/* ------------------------------------------------------------ a window with a context */

struct win {
    HWND hwnd;
    HDC dc;
    HGLRC rc;
    int pf;
    PIXELFORMATDESCRIPTOR d;
    struct gls e;
};

static int desktop_bpp(void)
{
    HDC s = GetDC(NULL);
    int b = GetDeviceCaps(s, BITSPIXEL);
    ReleaseDC(NULL, s);
    return b;
}

static HWND make_window(int w, int h)
{
    static int registered;
    HWND hwnd;
    if (!registered) {
        WNDCLASSA wc;
        ZeroMemory(&wc, sizeof wc);
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
        wc.lpszClassName = "gltest";
        RegisterClassA(&wc);
        registered = 1;
    }
    /* a popup: the client area is the window, any size */
    hwnd = CreateWindowExA(WS_EX_TOPMOST, "gltest", "gltest", WS_POPUP | WS_VISIBLE, 120, 90, w, h, NULL, NULL, inst, NULL);
    if (hwnd) {
        SetForegroundWindow(hwnd);
        UpdateWindow(hwnd);
        pump();
    }
    return hwnd;
}

static void close_window(struct win *x)
{
    if (x->rc) {
        p_wglMakeCurrent(NULL, NULL);
        p_wglDeleteContext(x->rc);
    }
    if (x->dc) ReleaseDC(x->hwnd, x->dc);
    if (x->hwnd) DestroyWindow(x->hwnd);
    pump();
    ZeroMemory(x, sizeof *x);
}

static const char *flags_of(DWORD f)
{
    return (f & PFD_GENERIC_FORMAT) ? ((f & PFD_GENERIC_ACCELERATED) ? "MCD" : "generic")
                                    : ((f & PFD_GENERIC_ACCELERATED) ? "accelerated?" : "ICD");
}

/* a w x h window with pixel format `pf` and a current context; 0, or
 * non-zero (said) */
static int open_window(struct win *x, int w, int h, int pf, const char *what)
{
    ZeroMemory(x, sizeof *x);
    if (!(x->hwnd = make_window(w, h)) || !(x->dc = GetDC(x->hwnd))) {
        check(0, "%s: a %dx%d window", what, w, h);
        return 1;
    }
    if (!DescribePixelFormat(x->dc, pf, sizeof x->d, &x->d) || !SetPixelFormat(x->dc, pf, &x->d)) {
        check(0, "%s: SetPixelFormat(%d): error %lu", what, pf, GetLastError());
        close_window(x);
        return 1;
    }
    x->pf = pf;
    if (!(x->rc = p_wglCreateContext(x->dc))) {
        check(0, "%s: wglCreateContext on format %d: error %lu", what, pf, GetLastError());
        close_window(x);
        return 1;
    }
    if (!p_wglMakeCurrent(x->dc, x->rc)) {
        check(0, "%s: wglMakeCurrent: error %lu", what, GetLastError());
        close_window(x);
        return 1;
    }
    if (gls_bind(&x->e, proc, NULL)) {
        check(0, "%s: every entry the scenes call is exported by OPENGL32.DLL", what);
        close_window(x);
        return 1;
    }
    {
        int miss = gls_bind_ext(&x->e, xproc, NULL);
        if (miss) out("info %s: %d extension entries not given (G8's groups need a build with their caps.c rows)",
                      what, miss);
    }
    x->e.w = w;
    x->e.h = h;
    x->e.print = print;
    return 0;
}

static void strings(struct win *x, const char *what)
{
    out("info %s: format %d (%s): vendor \"%s\", renderer \"%s\", version \"%s\", extensions \"%s\"", what, x->pf,
        flags_of(x->d.dwFlags), (const char *)x->e.gl.GetString(GL_VENDOR), (const char *)x->e.gl.GetString(GL_RENDERER),
        (const char *)x->e.gl.GetString(GL_VERSION), (const char *)x->e.gl.GetString(GL_EXTENSIONS));
}

static int streq(const char *a, const char *b)
{
    return a && b && lstrcmpA(a, b) == 0;
}

/* ------------------------------------------------------------ the scenes */

static void run_scenes(int w, int h, int pf, const char *const *only, unsigned nonly)
{
    static char config[80];
    struct win x;
    PIXELFORMATDESCRIPTOR d;
    HDC s = GetDC(NULL);
    ZeroMemory(&d, sizeof d);
    DescribePixelFormat(s, pf, sizeof d, &d);
    ReleaseDC(NULL, s);
    wsprintfA(config, "%dx%d %s d%us%u", w, h, d.cColorBits == 16 ? "b5g6r5" : "bgra8", d.cDepthBits, d.cStencilBits);
    if (open_window(&x, w, h, pf, config)) return;
    strings(&x, config);
    check(!(x.d.dwFlags & (PFD_GENERIC_FORMAT | PFD_GENERIC_ACCELERATED)), "%s: format %d is the driver's (%s)", config, pf,
          flags_of(x.d.dwFlags));
    x.e.config = config;
    gls_run(&x.e, only, nonly);
    checks += x.e.checks;
    fails += x.e.fails;
    close_window(&x);
}

/* ------------------------------------------------------------ pf */

static void describe(char *o, int i, const PIXELFORMATDESCRIPTOR *d)
{
    wsprintfA(o, "%d %s: flags %08lx%s%s%s%s%s%s, %s %u (r%u@%u g%u@%u b%u@%u a%u@%u), accum %u, depth %u, stencil %u, aux %u",
              i, flags_of(d->dwFlags), d->dwFlags, (d->dwFlags & PFD_DOUBLEBUFFER) ? " DOUBLEBUFFER" : "",
              (d->dwFlags & PFD_DRAW_TO_WINDOW) ? " DRAW_TO_WINDOW" : "", (d->dwFlags & PFD_DRAW_TO_BITMAP) ? " DRAW_TO_BITMAP" : "",
              (d->dwFlags & PFD_SUPPORT_GDI) ? " SUPPORT_GDI" : "", (d->dwFlags & PFD_SUPPORT_OPENGL) ? " SUPPORT_OPENGL" : "",
              (d->dwFlags & PFD_NEED_PALETTE) ? " NEED_PALETTE" : "", d->iPixelType == PFD_TYPE_RGBA ? "RGBA" : "index",
              d->cColorBits, d->cRedBits, d->cRedShift, d->cGreenBits, d->cGreenShift, d->cBlueBits, d->cBlueShift,
              d->cAlphaBits, d->cAlphaShift, d->cAccumBits, d->cDepthBits, d->cStencilBits, d->cAuxBuffers);
}

static void choose(HDC dc, const char *who, int color, int depth, int stencil)
{
    PIXELFORMATDESCRIPTOR want, got;
    char line[400];
    int i;
    ZeroMemory(&want, sizeof want);
    want.nSize = sizeof want;
    want.nVersion = 1;
    want.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    want.iPixelType = PFD_TYPE_RGBA;
    want.cColorBits = (BYTE)color;
    want.cDepthBits = (BYTE)depth;
    want.cStencilBits = (BYTE)stencil;
    want.iLayerType = PFD_MAIN_PLANE;
    i = ChoosePixelFormat(dc, &want);
    ZeroMemory(&got, sizeof got);
    if (i) DescribePixelFormat(dc, i, sizeof got, &got);
    describe(line, i, &got);
    check(i >= 1 && !(got.dwFlags & (PFD_GENERIC_FORMAT | PFD_GENERIC_ACCELERATED)),
          "pf: ChoosePixelFormat for %s (colour %d, depth %d, stencil %d): %s", who, color, depth, stencil, line);
}

/* the formats as GDI lists them; returns how many of the driver's lead the list */
static int list_formats(HDC dc, int *total)
{
    PIXELFORMATDESCRIPTOR d;
    char line[400];
    int n, i, icd = 0, generic_after = 1;
    n = DescribePixelFormat(dc, 1, sizeof d, &d);
    *total = n;
    for (i = 1; i <= n; i++) {
        ZeroMemory(&d, sizeof d);
        if (!DescribePixelFormat(dc, i, sizeof d, &d)) {
            out("info pf: %d: DescribePixelFormat failed (error %lu)", i, GetLastError());
            continue;
        }
        describe(line, i, &d);
        out("info pf: %s", line);
        if (!(d.dwFlags & (PFD_GENERIC_FORMAT | PFD_GENERIC_ACCELERATED))) {
            if (icd != i - 1) generic_after = 0;        /* a driver format after a generic one */
            icd++;
        }
    }
    out("info pf: %d formats, %d of them the driver's, %s", n, icd,
        icd ? (generic_after ? "the generic ones after them" : "mixed with the generic ones") : "all generic");
    return generic_after ? icd : -icd;
}

static void pf(void)
{
    static const struct { int depth, stencil; } ours[3] = { { 24, 8 }, { 24, 0 }, { 16, 0 } };
    static const char *const raster[] = { "raster" };
    HWND hwnd;
    HDC dc;
    PIXELFORMATDESCRIPTOR d;
    int bpp = desktop_bpp(), n, total, i;
    if (!(hwnd = make_window(64, 48)) || !(dc = GetDC(hwnd))) {
        check(0, "pf: a window");
        return;
    }
    out("info pf: desktop %d bpp", bpp);
    n = list_formats(dc, &total);
    check(n == 3, "pf: three driver formats lead the list (%d), %d generic ones follow", n, total - (n > 0 ? n : -n));
    for (i = 1; i <= 3 && i <= n; i++) {
        ZeroMemory(&d, sizeof d);
        DescribePixelFormat(dc, i, sizeof d, &d);
        check(d.dwFlags == (PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER) && d.iPixelType == PFD_TYPE_RGBA &&
              d.cColorBits == bpp && d.cAlphaBits == (bpp == 32 ? 8 : 0) && d.cDepthBits == ours[i - 1].depth &&
              d.cStencilBits == ours[i - 1].stencil,
              "pf: format %d is window, OpenGL, double-buffered RGBA, colour %d, alpha %d, depth %d, stencil %d", i, bpp,
              bpp == 32 ? 8 : 0, ours[i - 1].depth, ours[i - 1].stencil);
    }
    /* the requests of section 2.2 and 5.3's sources */
    choose(dc, "Quake III at 32 bpp", 32, 24, 8);
    choose(dc, "Quake 2", 24, 32, 0);
    choose(dc, "Quake III at 16 bpp", 16, 16, 0);
    choose(dc, "no stencil", bpp, 24, 0);
    choose(dc, "Unreal Tournament at 32 bpp", 24, 32, 8);
    choose(dc, "Unreal Tournament at 16 bpp", 16, 16, 0);
    ReleaseDC(hwnd, dc);
    DestroyWindow(hwnd);
    pump();
    /* a context on each: its bits are the descriptor's */
    for (i = 1; i <= 3 && i <= n; i++) {
        struct win x;
        GLint r = -1, g = -1, b = -1, a = -1, z = -1, s = -1, db = -1;
        char what[40];
        wsprintfA(what, "pf format %d", i);
        if (open_window(&x, 64, 48, i, what)) continue;
        x.e.gl.GetIntegerv(GL_RED_BITS, &r);
        x.e.gl.GetIntegerv(GL_GREEN_BITS, &g);
        x.e.gl.GetIntegerv(GL_BLUE_BITS, &b);
        x.e.gl.GetIntegerv(GL_ALPHA_BITS, &a);
        x.e.gl.GetIntegerv(GL_DEPTH_BITS, &z);
        x.e.gl.GetIntegerv(GL_STENCIL_BITS, &s);
        x.e.gl.GetIntegerv(GL_DOUBLEBUFFER, &db);
        check(r == x.d.cRedBits && g == x.d.cGreenBits && b == x.d.cBlueBits && a == x.d.cAlphaBits && z == x.d.cDepthBits &&
              s == x.d.cStencilBits && db == 1 && GetPixelFormat(x.dc) == i,
              "pf: format %d's context: r%d g%d b%d a%d, depth %d, stencil %d, double %d (descriptor r%u g%u b%u a%u, %u, %u); "
              "GetPixelFormat %d", i, r, g, b, a, z, s, db, x.d.cRedBits, x.d.cGreenBits, x.d.cBlueBits, x.d.cAlphaBits,
              x.d.cDepthBits, x.d.cStencilBits, GetPixelFormat(x.dc));
        if (i == 1 && p_wglGetProcAddress && p_wglShareLists) {
            /* what reaches the driver's DrvGetProcAddress and DrvShareLists (its log has the calls);
             * texture names are shared since step G5 (`share` checks it) */
            HGLRC second = p_wglCreateContext(x.dc);
            PROC ext = p_wglGetProcAddress("wglSwapIntervalEXT"), core = p_wglGetProcAddress("glBegin");
            BOOL shared = second ? p_wglShareLists(x.rc, second) : FALSE;
            out("info pf: wglGetProcAddress(\"wglSwapIntervalEXT\") %08lx, (\"glBegin\") %08lx; a second context %08lx, "
                "wglShareLists %d (error %lu)", (DWORD)ext, (DWORD)core, (DWORD)second, shared, shared ? 0 : GetLastError());
            if (second) p_wglDeleteContext(second);
        }
        if (i == 2) {                   /* formats 1 and 3 run every scene; 2 the depth, stencil and blend ones */
            x.e.config = "64x48 format 2";
            gls_run(&x.e, raster, 1);
            checks += x.e.checks;
            fails += x.e.fails;
        }
        close_window(&x);
    }
}

/* ------------------------------------------------------------ swap */

static int near_(int v, int want)
{
    return want ? v >= 0xF0 : v <= 0x0F;
}

static void swap(void)
{
    static const struct { int x, y; GLfloat r, g, b; const char *name; } q[4] = {
        { 0, 0, 1, 0, 0, "red (lower left)" }, { 1, 0, 0, 1, 0, "green (lower right)" },
        { 0, 1, 0, 0, 1, "blue (upper left)" }, { 1, 1, 1, 1, 1, "white (upper right)" },
    };
    struct win x;
    HDC s;
    POINT o;
    int w = 96, h = 64, i, ok;
    if (open_window(&x, w, h, 1, "swap")) return;
    x.e.gl.Disable(GL_DITHER);
    x.e.gl.Enable(GL_SCISSOR_TEST);
    for (i = 0; i < 4; i++) {
        x.e.gl.Scissor(q[i].x * w / 2, q[i].y * h / 2, w / 2, h / 2);
        x.e.gl.ClearColor(q[i].r, q[i].g, q[i].b, 1.0f);
        x.e.gl.Clear(GL_COLOR_BUFFER_BIT);
    }
    x.e.gl.Disable(GL_SCISSOR_TEST);
    ok = SwapBuffers(x.dc);
    check(ok, "swap: SwapBuffers on a %dx%d window (error %lu)", w, h, ok ? 0 : GetLastError());
    x.e.gl.Finish();                    /* the copy is on the screen */
    o.x = o.y = 0;
    ClientToScreen(x.hwnd, &o);
    s = GetDC(NULL);
    for (i = 0; i < 4; i++) {
        /* the quarter's middle and its outer corner; GL's y runs up */
        int px[2], py[2], k;
        px[0] = q[i].x * w / 2 + w / 4;
        py[0] = h - 1 - (q[i].y * h / 2 + h / 4);
        px[1] = q[i].x ? w - 1 : 0;
        py[1] = q[i].y ? 0 : h - 1;
        for (k = 0; k < 2; k++) {
            COLORREF c = GetPixel(s, o.x + px[k], o.y + py[k]);
            check(c != CLR_INVALID && near_(GetRValue(c), q[i].r != 0) && near_(GetGValue(c), q[i].g != 0) &&
                  near_(GetBValue(c), q[i].b != 0),
                  "swap: screen pixel %ld,%ld (window %d,%d) is %s: %02x %02x %02x", o.x + px[k], o.y + py[k], px[k], py[k],
                  q[i].name, GetRValue(c), GetGValue(c), GetBValue(c));
        }
    }
    ReleaseDC(NULL, s);
    close_window(&x);
}

/* ------------------------------------------------------------ share */

/* a 1 x 1 texture of one colour under `name` in the current context */
static void solid_tex(struct win *x, GLuint name, GLubyte r, GLubyte g, GLubyte b)
{
    GLubyte c[4];
    c[0] = r; c[1] = g; c[2] = b; c[3] = 255;
    x->e.gl.BindTexture(GL_TEXTURE_2D, name);
    x->e.gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    x->e.gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, c);
}

/* the window covered with texture `name` (GL_REPLACE), its centre read back */
static void tex_px(struct win *x, GLuint name, GLubyte px[4])
{
    const struct gls_gl *g = &x->e.gl;
    g->Disable(GL_DITHER);
    g->ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->BindTexture(GL_TEXTURE_2D, name);
    g->Begin(GL_QUADS);
    g->TexCoord2f(0.5f, 0.5f);
    g->Vertex2f(-1.0f, -1.0f);
    g->Vertex2f(1.0f, -1.0f);
    g->Vertex2f(1.0f, 1.0f);
    g->Vertex2f(-1.0f, 1.0f);
    g->End();
    g->Disable(GL_TEXTURE_2D);
    px[0] = px[1] = px[2] = px[3] = 0;
    g->ReadPixels(x->e.w / 2, x->e.h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
}

static int rgb_is(const GLubyte *p, int r, int g, int b)
{
    return p[0] == r && p[1] == g && p[2] == b;
}

static void share(void)
{
    struct win a, b;
    HGLRC third;
    GLubyte px[4];
    BOOL r;
    GLuint n;
    if (!p_wglShareLists) {
        check(0, "share: OPENGL32.DLL's wglShareLists");
        return;
    }
    if (open_window(&a, 32, 32, 1, "share a")) return;
    solid_tex(&a, 7, 255, 0, 0);
    if (open_window(&b, 32, 32, 1, "share b")) {         /* b's context is current now */
        close_window(&a);
        return;
    }
    r = p_wglShareLists(a.rc, b.rc);
    check(r, "share: wglShareLists of a fresh context (error %lu)", r ? 0 : GetLastError());
    tex_px(&b, 7, px);
    check(b.e.gl.IsTexture(7) && rgb_is(px, 255, 0, 0), "share: the second context draws the first one's texture 7: %02x%02x%02x",
          px[0], px[1], px[2]);
    solid_tex(&b, 8, 0, 255, 0);
    p_wglMakeCurrent(a.dc, a.rc);
    tex_px(&a, 8, px);
    check(a.e.gl.IsTexture(8) && rgb_is(px, 0, 255, 0), "share: the first context draws the second one's texture 8: %02x%02x%02x",
          px[0], px[1], px[2]);
    third = p_wglCreateContext(b.dc);
    if (third && p_wglMakeCurrent(b.dc, third)) {
        b.e.gl.BindTexture(GL_TEXTURE_2D, 9);           /* a name of its own */
        p_wglMakeCurrent(a.dc, a.rc);
        r = p_wglShareLists(a.rc, third);
        check(!r, "share: wglShareLists into a context with a texture name of its own is refused (%d)", r);
    } else {
        check(0, "share: a third context (error %lu)", GetLastError());
    }
    if (third) p_wglDeleteContext(third);
    p_wglMakeCurrent(b.dc, b.rc);
    n = 7;
    b.e.gl.DeleteTextures(1, &n);
    p_wglMakeCurrent(a.dc, a.rc);
    check(!a.e.gl.IsTexture(7) && a.e.gl.IsTexture(8), "share: texture 7 deleted in the second context is gone in the first, 8 stays");
    close_window(&b);
    p_wglMakeCurrent(a.dc, a.rc);
    tex_px(&a, 8, px);
    check(a.e.gl.IsTexture(8) && rgb_is(px, 0, 255, 0), "share: the second context deleted, the first keeps texture 8: %02x%02x%02x",
          px[0], px[1], px[2]);
    check(a.e.gl.GetError() == GL_NO_ERROR, "share: no GL error");
    close_window(&a);
}

/* ------------------------------------------------------------ crash */

static void crash_child(int inside_begin)
{
    struct win x;
    if (open_window(&x, 64, 48, 1, "crash child")) ExitProcess(2);
    x.e.gl.ClearColor(0.0f, 0.0f, 1.0f, 1.0f);
    x.e.gl.Clear(GL_COLOR_BUFFER_BIT);
    x.e.gl.Finish();                    /* a frame the GPU has finished */
    x.e.gl.Begin(GL_TRIANGLES);         /* then drawing that is written and never kicked */
    x.e.gl.Color4ub(255, 0, 0, 255);
    x.e.gl.Vertex2f(1.0f, 1.0f);
    x.e.gl.Vertex2f(60.0f, 1.0f);
    x.e.gl.Vertex2f(30.0f, 40.0f);
    if (!inside_begin) {
        x.e.gl.End();
        x.e.gl.Clear(GL_DEPTH_BUFFER_BIT);
    }
    out("info crash child (pid %lx): dies %s", GetCurrentProcessId(), inside_begin ? "inside glBegin" : "with a frame written and not kicked");
    TerminateProcess(GetCurrentProcess(), 3);
}

static int stats(HANDLE dev, struct nv50_bo_stats_out *o)
{
    DWORD got;
    ZeroMemory(o, sizeof *o);
    return !DeviceIoControl(dev, NV50_IOCTL_BO_STATS, NULL, 0, o, sizeof *o, &got, NULL);
}

static void crash(void)
{
    static const char *const arg[2] = { "crash-child", "crash-child-begin" };
    char self[MAX_PATH], cmd[MAX_PATH + 40];
    struct nv50_bo_stats_out before, now;
    HANDLE dev = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    int i;
    if (dev == INVALID_HANDLE_VALUE || stats(dev, &before)) {
        check(0, "crash: nv50core.vxd's BO_STATS (error %lu)", GetLastError());
        return;
    }
    GetModuleFileNameA(NULL, self, sizeof self);
    for (i = 0; i < 2; i++) {
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        DWORD code = 0, t0, w;
        ZeroMemory(&si, sizeof si);
        si.cb = sizeof si;
        wsprintfA(cmd, "\"%s\" %s", self, arg[i]);
        if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            check(0, "crash: starting %s (error %lu)", cmd, GetLastError());
            continue;
        }
        w = WaitForSingleObject(pi.hProcess, 30000);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        check(w == WAIT_OBJECT_0 && code == 3, "crash: the child (%s) drew and killed itself (wait %lu, exit code %lu)", arg[i], w, code);
        /* the reclaim runs at Destroy_Process and again at every BO_STATS */
        t0 = GetTickCount();
        do {
            Sleep(50);
            stats(dev, &now);
        } while ((now.count != before.count || now.channels != before.channels || now.waiting) && GetTickCount() - t0 < 5000);
        check(now.count == before.count && now.channels == before.channels && !now.waiting,
              "crash: after the child (%s): %lu buffer objects (%lu KB), %lu channels, %lu waiting; before it %lu (%lu KB), %lu; "
              "%lu reclaimed so far, after %lu ms", arg[i], (DWORD)now.count, (DWORD)now.kb, (DWORD)now.channels, (DWORD)now.waiting,
              (DWORD)before.count, (DWORD)before.kb, (DWORD)before.channels, (DWORD)now.reclaimed, GetTickCount() - t0);
    }
    CloseHandle(dev);
}

/* ------------------------------------------------------------ generic (GlOff) */

static void generic(void)
{
    struct win x;
    HWND hwnd;
    HDC dc;
    PIXELFORMATDESCRIPTOR want;
    int n, total, i;
    if (!(hwnd = make_window(64, 48)) || !(dc = GetDC(hwnd))) {
        check(0, "generic: a window");
        return;
    }
    n = list_formats(dc, &total);
    check(n == 0 && total > 0, "generic: no driver format among the %d listed (%d)", total, n);
    ZeroMemory(&want, sizeof want);
    want.nSize = sizeof want;
    want.nVersion = 1;
    want.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    want.iPixelType = PFD_TYPE_RGBA;
    want.cColorBits = 32;
    want.cDepthBits = 24;
    want.cStencilBits = 8;
    i = ChoosePixelFormat(dc, &want);
    ReleaseDC(hwnd, dc);
    DestroyWindow(hwnd);
    pump();
    if (!i) {
        check(0, "generic: ChoosePixelFormat (error %lu)", GetLastError());
        return;
    }
    if (open_window(&x, 64, 48, i, "generic")) return;
    strings(&x, "generic");
    check(streq((const char *)x.e.gl.GetString(GL_RENDERER), "GDI Generic"), "generic: format %d's renderer is \"%s\"", i,
          (const char *)x.e.gl.GetString(GL_RENDERER));
    close_window(&x);
}

/* ------------------------------------------------------------ main */

static int set_bpp(int bpp)
{
    DEVMODEA dm;
    LONG r;
    ZeroMemory(&dm, sizeof dm);
    dm.dmSize = sizeof dm;
    dm.dmBitsPerPel = (DWORD)bpp;
    dm.dmPelsWidth = (DWORD)GetSystemMetrics(SM_CXSCREEN);
    dm.dmPelsHeight = (DWORD)GetSystemMetrics(SM_CYSCREEN);
    dm.dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT;
    r = ChangeDisplaySettingsA(&dm, CDS_FULLSCREEN);
    pump();
    check(r == DISP_CHANGE_SUCCESSFUL && desktop_bpp() == bpp, "bpp=%d: ChangeDisplaySettings %ld, the desktop is %lux%lu at %d bpp",
          bpp, r, dm.dmPelsWidth, dm.dmPelsHeight, desktop_bpp());
    return r != DISP_CHANGE_SUCCESSFUL;
}

static int number(const char *s)
{
    int v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return v;
}

static int is(const char *a, const char *b) { return lstrcmpA(a, b) == 0; }

void WINAPI _start(void)
{
    static char cmd[512];
    static const char *argv[32];
    const char *scenes[32];
    char path[MAX_PATH];
    unsigned argc = 0, nscenes = 0, i;
    int want_pf = 0, want_swap = 0, want_share = 0, want_generic = 0, want_crash = 0, child = 0, all, bpp, mode = 0, others = 0;
    char *p;
    inst = GetModuleHandleA(NULL);
    lstrcpynA(cmd, GetCommandLineA(), sizeof cmd);
    p = cmd;
    if (*p == '"') { for (p++; *p && *p != '"'; p++) ; if (*p) p++; }
    else while (*p && *p != ' ') p++;
    while (*p && argc < 32) {
        while (*p == ' ') *p++ = 0;
        if (!*p) break;
        argv[argc++] = p;
        while (*p && *p != ' ') p++;
    }
    for (i = 0; i < argc; i++) {
        if (argv[i][0] == 'b' && argv[i][1] == 'p' && argv[i][2] == 'p' && argv[i][3] == '=') { mode = number(argv[i] + 4); continue; }
        others++;
        if (is(argv[i], "pf")) want_pf = 1;
        else if (is(argv[i], "swap")) want_swap = 1;
        else if (is(argv[i], "share")) want_share = 1;
        else if (is(argv[i], "generic")) want_generic = 1;
        else if (is(argv[i], "crash")) want_crash = 1;
        else if (is(argv[i], "crash-child")) child = 1;
        else if (is(argv[i], "crash-child-begin")) child = 2;
        else scenes[nscenes++] = argv[i];
    }
    all = others == 0;
    if (mode && set_bpp(mode)) goto done;
    bpp = desktop_bpp();
    if (!(ogl = LoadLibraryA("opengl32"))) {
        check(0, "LoadLibrary(\"opengl32\"): error %lu", GetLastError());
        goto done;
    }
    path[0] = 0;
    GetModuleFileNameA(ogl, path, sizeof path);
    out("info OPENGL32 is %s at %08lx; desktop %d bpp; thread %lx", path, (DWORD)ogl, bpp, GetCurrentThreadId());
    p_wglCreateContext = (void *)GetProcAddress(ogl, "wglCreateContext");
    p_wglMakeCurrent = (void *)GetProcAddress(ogl, "wglMakeCurrent");
    p_wglDeleteContext = (void *)GetProcAddress(ogl, "wglDeleteContext");
    p_wglGetProcAddress = (void *)GetProcAddress(ogl, "wglGetProcAddress");
    p_wglShareLists = (void *)GetProcAddress(ogl, "wglShareLists");
    if (!p_wglCreateContext || !p_wglMakeCurrent || !p_wglDeleteContext) {
        check(0, "OPENGL32.DLL's wglCreateContext, wglMakeCurrent, wglDeleteContext");
        goto done;
    }
    if (child) crash_child(child == 2);
    if (want_generic) {
        generic();
        goto done;
    }
    if (all || nscenes) {
        /* gl-gpu's three configurations; the colour format is the desktop's */
        run_scenes(64, 48, 1, scenes, nscenes);
        run_scenes(67, 53, 1, scenes, nscenes);
        run_scenes(67, 53, 3, scenes, nscenes);
    }
    if (all || want_pf) pf();
    if (all || want_swap) swap();
    if (all || want_share) share();
    if (want_crash) crash();
done:
    if (mode) {
        ChangeDisplaySettingsA(NULL, 0);
        pump();
    }
    {
        char line[80];
        wsprintfA(line, "done: %u failure(s) of %u checks", fails, checks);
        tlog_say("gltest: ", line);
    }
    ExitProcess(fails ? 1 : 0);
}
