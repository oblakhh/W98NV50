/* SPDX-License-Identifier: MIT */
/*
 * gltest.c - the guest's OpenGL conformance test
 * (docs/history/plans/opengl-plan.md section 6, step G2): the scenes of
 * gl/tests/scenes.c, which build/gl-gpu runs on the card from Linux, through
 * the real path of an application: GDI's pixel-format functions, the system's
 * OPENGL32.DLL, and whatever driver it loads (nv50gl.dll, the ICD).
 *
 *   gltest [bpp=N] [group | group/name | pf | swap | swap:NAME | share | copy | font | getproc | wgl | wgl:NAME | dxtspeed | texspeed |
 *           readspeed | palspeed | crash | generic | aniso:forced | fsaa:forced | fsaa:N | msaa:N | taa:forced] ...
 *
 *   basic, xform, raster, read, tex, swap, G8's arrays, cva, mtex,
 *   envadd, clip, stencil, bgra, G9's lists and compat (and read/depth,
 *   read/stencil), G10's fog, fogdist, aniso, G21's light, material,
 *   texgen, texmat, cube
 *            the scene groups (gl/tests/scenes.h), each
 *            on three windows as gl-gpu's three configurations: 64x48 and
 *            67x53 on pixel format 1 (depth 24, stencil 8), 67x53 on format
 *            3 (depth 16); the colour format is the desktop's. The
 *            extension entries come from wglGetProcAddress, so G8's groups
 *            need a build whose caps.c reports their extensions (each
 *            row's commit, applied for the run: rule 1 keeps a row only
 *            when its case passes here); the info line names what is
 *            missing
 *   pf       the pixel formats as GDI describes them: ours first (ICD:
 *            neither generic flag; 3, or 12 with the formats with samples,
 *            4 to 12 each describing as its twin), the system's generic
 *            ones after;
 *            ChoosePixelFormat's picks for the games' requests; a context
 *            on each of our formats whose bits are the descriptor's, with
 *            the raster scenes on format 2
 *   swap     the window and the display (steps G6, G7), each case judged
 *            from the screen's pixels read back with GDI, the clock or
 *            the VxD's answers; `swap:NAME` runs one:
 *              first     four coloured quarters swapped
 *              covered   a window above the middle, then above the right
 *                        half: the swap copies around it
 *              move      moved; half off each pair of the screen's edges
 *              resize    larger, smaller, odd, minimised and restored
 *              iconic    a full-screen window minimised while it stays
 *                        the foreground window (GLQuake 0.97's start):
 *                        the swap restores it; minimised beside another
 *                        foreground window it stays minimised
 *              front     glDrawBuffer(GL_FRONT): glFlush/glFinish show
 *              interval  the frame rate under the driver's vsync and
 *                        frame-limit settings and wglSwapIntervalEXT 0-3
 *                        (the settings are changed and put back)
 *              mode      ChangeDisplaySettings to another size and back
 *                        under a live context; to the other depth (frames
 *                        dropped) and back
 *              gamma     SetDeviceGammaRamp on the GL window's DC reaches
 *                        the VxD and reads back
 *              dropped   the display reported not Windows' (as for a
 *                        full-screen DOS box): swaps succeed, copy nothing
 *            and the scene group `swap` (swap/interval: the extension's
 *            name and functions)
 *   share    wglShareLists (DrvShareLists, step G5): a fresh context takes
 *            the first one's texture names and display lists, each draws
 *            the other's textures and calls the other's lists, a deletion
 *            in one is seen in the other, a context with a texture or a
 *            list of its own is refused and gets neither
 *   copy     wglCopyContext (DrvCopyContext): the groups of the mask
 *            reach the second context (read back with glGet and drawn),
 *            the others stay, a texture binding goes by name,
 *            GL_ALL_ATTRIB_BITS copies the rest
 *   font     wglUseFontBitmapsA (Arial and the System font) and
 *            wglUseFontOutlinesA (WGL_FONT_POLYGONS, WGL_FONT_LINES, an
 *            extruded one): OPENGL32.DLL's lists called with text, no GL
 *            error, the picture against the system's software renderer
 *            on a generic format drawing the same, the Arial bitmaps also
 *            against GDI's glyph bitmaps (GetGlyphOutline)
 *   wgl      the WGL extensions' functions (docs/history/plans/msaa-plan.md WP1),
 *            their pointers taken under a dummy window's context that is
 *            then deleted (the calls run with no context current unless a
 *            case says otherwise; a build without the WGL rows gives none
 *            and the cases check only that); `wgl:NAME` runs one:
 *              strings   wglGetExtensionsStringARB/EXT: the same string,
 *                        its form, the names as the functions are given,
 *                        GL_EXTENSIONS with no WGL name but
 *                        WGL_EXT_swap_control, the ARB one on the
 *                        screen's DC and NULL for no DC, with a context
 *                        current, with none, after the last one went
 *              attribs   wglGetPixelFormatAttribivARB/fvARB: every
 *                        attribute of every format against its
 *                        descriptor, the count (format 0 too), the
 *                        errors (format, attribute, plane, DC)
 *              choose    wglChoosePixelFormatARB: each answer judged by
 *                        the extension's rules and Mesa's order through
 *                        the attributes; plain requests give 1 to 3
 *                        first; impossible ones none; every sample count;
 *                        the lists of NeHe 46 (a context current), the
 *                        Serious Engine and Soldier of Fortune II (none)
 *              flow      a format chosen with no context current on a
 *                        second window, set, a context, a frame on the
 *                        screen
 *              set       every format on a fresh window: GL_SAMPLE_BUFFERS
 *                        and GL_SAMPLES as its attributes say; again with
 *                        the tab's FSAA at 8x (SETTINGS_SET, put back):
 *                        the formats with samples keep theirs, the plain
 *                        ones none GL sees, and a 2x window's edges show 2
 *                        samples (msaa/wins; docs/history/plans/msaa-plan.md P-D3)
 *   dxtspeed the S3TC encoder's speed in this guest (docs/history/plans/s3tc-plan.md
 *            T6; only when named): glTexImage2D of 256x256 RGBA images
 *            (gradients and noise, as game textures are) into each S3TC
 *            format and into GL_RGBA8, and of whole chains to 1x1 as the
 *            Quake III-engine games give theirs, each timed to glFinish;
 *            info lines of MB of RGBA a second; "not offered" without
 *            GL_EXT_texture_compression_s3tc's formats
 *   texspeed the speed of texture uploads in this guest (only when
 *            named): gl/tests/scenes_texspeed.c, the code build/gl-gpu
 *            texspeed runs on the card from Linux: glTexImage2D of 256 to
 *            2048 a side into RGBA8, RGB8, L8, RGB DXT1 (encoded) and DXT5
 *            (raw blocks), new and again, a 724 x 724 sub-image, and 128
 *            new 256 x 256 RGBA8 textures with their levels; info lines
 *   scenes   every scene group and nothing else: no swap, pf, wgl or
 *            other part that reads the screen through GDI or changes the
 *            driver's settings, so that another program can draw beside
 *            it (docs/testing.md 3.1, two 3D programs at once)
 *   readspeed the speed of read-backs in this guest (only when named):
 *            gl/tests/scenes_readspeed.c, the code build/gl-gpu readspeed
 *            runs on the card from Linux, in a 512 x 512 window:
 *            glReadPixels of depths, colours and stencil indices,
 *            glCopyTexSubImage2D into RGBA8, ALPHA8 and LUMINANCE8,
 *            glGetTexImage, the shadow-map demo's 8-bit step; info lines
 *   palspeed the cost of palette animation (only when named,
 *            docs/history/plans/paletted.md section 6): 64 colour index textures
 *            of 256x256, 16 drawn a frame, the tables unchanged against
 *            the shared table and the textures' own tables changed every
 *            frame, twice; info lines and a check of the 4 ms bound
 *   getproc  wglGetProcAddress (DrvGetProcAddress) by the version
 *            GL_VERSION names (docs/history/plans/gl13-plan.md section 5,
 *            docs/history/plans/gl14-plan.md section 5): every core-named entry of
 *            GL 1.2, 1.3 and 1.4 (the 47 of 1.4) is given while its version
 *            is reported and NULL before (glDrawRangeElements also while
 *            GL_EXT_draw_range_elements is), the EXT 3D entries by
 *            GL_EXT_texture3D, the imaging subset's never without
 *            GL_ARB_imaging (X1; glBlendColor and glBlendEquation are 1.4's,
 *            D1), the ARB names of 1.3's entries (multitexture, transpose,
 *            multisample, compression) and the EXT and ARB names of 1.4's
 *            (blend colour, equation, separate, fog coordinate, multiple
 *            draws, point parameters, secondary colour, window position)
 *            and GL_EXT_paletted_texture's five only by their extension's
 *            name, a GL 1.1 name NULL or OPENGL32.DLL's own export;
 *            GL_EXTENSIONS at most 999 bytes (gl/design.md 7)
 *   crash    process death (step G4's check of CHAN_OWN and BO_OWN on the
 *            real path): a child process makes a context, draws and
 *            kills itself inside the frame (TerminateProcess: no DLL
 *            detach), once after a finished frame with new drawing
 *            written and not kicked, once inside glBegin; each time the
 *            VxD's buffer objects and channels (BO_STATS) come back to
 *            what they were before the child
 *   aniso:forced  the driver's forced anisotropy (G10): the tab's aniso
 *            set to 16 (SETTINGS_SET), the aniso group on the three
 *            windows with the models taking it, the settings put back.
 *            The other runs take the setting as found
 *   fsaa:forced  the driver's forced FSAA (G11): the tab's fsaa set to 2,
 *            4 and 8 in turn (SETTINGS_SET; the ICD takes it when it
 *            makes a window's buffers), the named scene groups (none:
 *            every group) on the three windows, the models covering each
 *            sample at that level, the settings put back; `fsaa:N` one
 *            level. The other runs take the setting as found (the models
 *            too)
 *   taa:forced  transparency antialiasing (docs/history/plans/transparency-aa-plan.md
 *            TA3): the tab's switch on (SETTINGS_SET flags) with fsaa 2, 4
 *            and 8 in turn, the named groups (none: taa, basic, attrib,
 *            pixel, depth) on the three windows judged per sample with the
 *            models taking the switch and TaaVariant; then the same on the
 *            msaa:4 windows with fsaa app; the settings put back. The other
 *            runs take the switch as found (the models too)
 *   msaa:N   a pixel format's N samples (docs/history/plans/msaa-plan.md WP2; N 2,
 *            4, 8): the named scene groups (none: every group, the msaa
 *            group among them) on the three windows on the twins of
 *            formats 1, 1 and 3 with N samples (formats 4 to 12), the
 *            models covering each sample at what GL_SAMPLES says;
 *            "not offered" on a build without them
 *   generic  for the switch GlOff = 1: no ICD format is listed and a
 *            context's renderer is "GDI Generic" (then nothing else runs)
 *   none:    every scene group, pf, swap, share, copy, font, getproc, wgl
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
#include "wgl.h"

static unsigned fails, checks;
static HMODULE ogl;
static HINSTANCE inst;
static int scene_aniso;                 /* the tab's forced anisotropy the scenes' models take (gls.aniso_force) */
static int scene_fsaa;                  /* the tab's forced FSAA the scenes' models take (gls.ms; G11) */
static int scene_taa, scene_taa_variant;  /* the tab's transparency antialiasing and TaaVariant (gls.taa, taa_variant) */

static HGLRC (WINAPI *p_wglCreateContext)(HDC);
static BOOL (WINAPI *p_wglMakeCurrent)(HDC, HGLRC);
static BOOL (WINAPI *p_wglDeleteContext)(HGLRC);
static PROC (WINAPI *p_wglGetProcAddress)(LPCSTR);
static BOOL (WINAPI *p_wglShareLists)(HGLRC, HGLRC);
static BOOL (WINAPI *p_wglCopyContext)(HGLRC, HGLRC, UINT);
static gl_pfn_DrawBuffer p_glDrawBuffer;        /* the swap cases' two entries beyond the scenes' */
static gl_pfn_Flush p_glFlush;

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
    x->e.aniso_force = scene_aniso;
    x->e.ms = scene_fsaa;
    x->e.taa = scene_taa;
    x->e.taa_variant = scene_taa_variant;
    /* a pixel format's sample buffers (docs/history/plans/msaa-plan.md WP2): as GL
     * says them; such a format's drawable is not forced by the tab (P-D3),
     * so a fall back to one sample leaves one */
    {
        GLint sb = 0, sn = 0;
        const char *v = (const char *)x->e.gl.GetString(GL_VERSION);
        if (v && (v[0] > '1' || (v[0] == '1' && v[2] >= '3'))) {
            x->e.gl.GetIntegerv(GL_SAMPLE_BUFFERS, &sb);
            x->e.gl.GetIntegerv(GL_SAMPLES, &sn);
            while (x->e.gl.GetError() != GL_NO_ERROR) { }
        }
        x->e.app_ms = sb == 1 && sn > 1;
        if (x->e.app_ms) x->e.ms = sn;
        else if (pf > 3 && !(x->d.dwFlags & (PFD_GENERIC_FORMAT | PFD_GENERIC_ACCELERATED))) x->e.ms = 1;
    }
    x->e.dxt_card = 1;                  /* the s3tc models decode as the card */
    if (p_wglGetProcAddress) {          /* WGL_EXT_swap_control, when the driver hands it out (swap/interval) */
        x->e.SwapIntervalEXT = (void *)p_wglGetProcAddress("wglSwapIntervalEXT");
        x->e.GetSwapIntervalEXT = (void *)p_wglGetProcAddress("wglGetSwapIntervalEXT");
    }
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
    if (pf > 3) wsprintfA(config + lstrlenA(config), " format %d", pf);
    if (open_window(&x, w, h, pf, config)) return;
    if (x.e.app_ms) wsprintfA(config + lstrlenA(config), " msaa %dx", x.e.ms);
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
    /* three, or twelve with the formats with samples (docs/history/plans/msaa-plan.md
     * P-D1: after the plain ones, each describing as its twin) */
    check(n == 3 || n == 12, "pf: the driver's formats lead the list (%d: 3, or 12 with the formats with samples), %d generic "
          "ones follow", n, total - (n > 0 ? n : -n));
    for (i = 1; i <= n; i++) {
        PIXELFORMATDESCRIPTOR twin;
        int k = (i - 1) % 3;
        ZeroMemory(&d, sizeof d);
        ZeroMemory(&twin, sizeof twin);
        DescribePixelFormat(dc, i, sizeof d, &d);
        DescribePixelFormat(dc, k + 1, sizeof twin, &twin);
        check(d.dwFlags == (PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER) && d.iPixelType == PFD_TYPE_RGBA &&
              d.cColorBits == bpp && d.cAlphaBits == (bpp == 32 ? 8 : 0) && d.cDepthBits == ours[k].depth &&
              d.cStencilBits == ours[k].stencil && !memcmp(&d, &twin, sizeof d),
              "pf: format %d is window, OpenGL, double-buffered RGBA, colour %d, alpha %d, depth %d, stencil %d%s", i, bpp,
              bpp == 32 ? 8 : 0, ours[k].depth, ours[k].stencil, i > 3 ? " (its twin's descriptor)" : "");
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

/* Steps G6 and G7: what a game does with its window and the display, each
 * case judged by the program itself from the screen's pixels (GDI's
 * GetPixel after glFinish: the driver's copy has landed), from the clock,
 * or from what the VxD answers. */

static int near_(int v, int want)
{
    return v >= want - 12 && v <= want + 12;    /* R5G6B5 keeps 5 or 6 bits; dithering is off */
}

static int is_rgb(COLORREF c, int r, int g, int b)
{
    return c != CLR_INVALID && near_(GetRValue(c), r) && near_(GetGValue(c), g) && near_(GetBValue(c), b);
}

/* the screen's pixel at client position (x, y) of the window (y down) */
static COLORREF scr(struct win *x, int cx, int cy)
{
    POINT o;
    HDC s;
    COLORREF c;
    o.x = cx;
    o.y = cy;
    ClientToScreen(x->hwnd, &o);
    s = GetDC(NULL);
    c = GetPixel(s, o.x, o.y);
    ReleaseDC(NULL, s);
    return c;
}

static void fill(struct win *x, int r, int g, int b)
{
    x->e.gl.ClearColor(r / 255.0f, g / 255.0f, b / 255.0f, 1.0f);
    x->e.gl.Clear(GL_COLOR_BUFFER_BIT);
}

/* the window filled with one colour and swapped; the copy is on the screen */
static BOOL show(struct win *x, int r, int g, int b)
{
    BOOL ok;
    fill(x, r, g, b);
    ok = SwapBuffers(x->dc);
    x->e.gl.Finish();
    return ok;
}

/* check that the screen at client (cx, cy) is (r, g, b) */
static void want_px(struct win *x, const char *what, int cx, int cy, int r, int g, int b)
{
    COLORREF c = scr(x, cx, cy);
    check(is_rgb(c, r, g, b), "swap %s: screen pixel at client %d,%d is %02x %02x %02x, want %02x %02x %02x", what, cx, cy,
          GetRValue(c), GetGValue(c), GetBValue(c), r, g, b);
}

static int open_swap(struct win *x, int w, int h, const char *what)
{
    if (open_window(x, w, h, 1, what)) return 1;
    x->e.gl.Disable(GL_DITHER);
    return 0;
}

static void swap_first(void)
{
    static const struct { int x, y; int r, g, b; const char *name; } q[4] = {
        { 0, 0, 255, 0, 0, "red (lower left)" }, { 1, 0, 0, 255, 0, "green (lower right)" },
        { 0, 1, 0, 0, 255, "blue (upper left)" }, { 1, 1, 255, 255, 255, "white (upper right)" },
    };
    struct win x;
    int w = 96, h = 64, i, ok;
    if (open_swap(&x, w, h, "swap")) return;
    x.e.gl.Enable(GL_SCISSOR_TEST);
    for (i = 0; i < 4; i++) {
        x.e.gl.Scissor(q[i].x * w / 2, q[i].y * h / 2, w / 2, h / 2);
        fill(&x, q[i].r, q[i].g, q[i].b);
    }
    x.e.gl.Disable(GL_SCISSOR_TEST);
    ok = SwapBuffers(x.dc);
    check(ok, "swap: SwapBuffers on a %dx%d window (error %lu)", w, h, ok ? 0 : GetLastError());
    x.e.gl.Finish();                    /* the copy is on the screen */
    for (i = 0; i < 4; i++) {
        /* the quarter's middle and its outer corner; GL's y runs up */
        want_px(&x, q[i].name, q[i].x * w / 2 + w / 4, h - 1 - (q[i].y * h / 2 + h / 4), q[i].r, q[i].g, q[i].b);
        want_px(&x, q[i].name, q[i].x ? w - 1 : 0, q[i].y ? 0 : h - 1, q[i].r, q[i].g, q[i].b);
    }
    close_window(&x);
}

/* a window of one colour that GDI paints, above the GL windows */
static HWND cover_window(int x, int y, int w, int h)
{
    static int registered;
    HWND hwnd;
    if (!registered) {
        WNDCLASSA wc;
        ZeroMemory(&wc, sizeof wc);
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = inst;
        wc.hbrBackground = CreateSolidBrush(RGB(255, 0, 255));
        wc.lpszClassName = "gltest-cover";
        RegisterClassA(&wc);
        registered = 1;
    }
    hwnd = CreateWindowExA(WS_EX_TOPMOST, "gltest-cover", "cover", WS_POPUP | WS_VISIBLE, x, y, w, h, NULL, NULL, inst, NULL);
    if (hwnd) {
        UpdateWindow(hwnd);
        pump();
    }
    return hwnd;
}

/* A window above the GL window's middle: the swap copies around it (four
 * rectangles of visible region), the covering window's pixels stay; with
 * it gone the next swap fills the hole. Then one over the right half (one
 * rectangle). */
static void swap_covered(void)
{
    struct win x;
    HWND cover;
    POINT o;
    int w = 120, h = 90;
    if (open_swap(&x, w, h, "swap covered")) return;
    check(show(&x, 255, 0, 0), "swap covered: the uncovered window swaps");
    want_px(&x, "covered: before, the middle", 60, 45, 255, 0, 0);
    o.x = o.y = 0;
    ClientToScreen(x.hwnd, &o);
    cover = cover_window(o.x + 40, o.y + 30, 40, 30);
    check(cover != NULL, "swap covered: a window above the middle third");
    want_px(&x, "covered: the cover is painted", 60, 45, 255, 0, 255);
    check(show(&x, 0, 255, 0), "swap covered: the covered window swaps");
    want_px(&x, "covered: under the cover", 60, 45, 255, 0, 255);
    want_px(&x, "covered: the cover's first pixel", 40, 30, 255, 0, 255);
    want_px(&x, "covered: the cover's last pixel", 79, 59, 255, 0, 255);
    want_px(&x, "covered: above it", 60, 29, 0, 255, 0);
    want_px(&x, "covered: below it", 60, 60, 0, 255, 0);
    want_px(&x, "covered: left of it", 39, 45, 0, 255, 0);
    want_px(&x, "covered: right of it", 80, 45, 0, 255, 0);
    want_px(&x, "covered: the window's first pixel", 0, 0, 0, 255, 0);
    want_px(&x, "covered: the window's last pixel", w - 1, h - 1, 0, 255, 0);
    DestroyWindow(cover);
    pump();
    check(show(&x, 0, 0, 255), "swap covered: uncovered again");
    want_px(&x, "uncovered: the middle", 60, 45, 0, 0, 255);
    want_px(&x, "uncovered: a corner", w - 1, 0, 0, 0, 255);
    cover = cover_window(o.x + w / 2, o.y - 10, w, h + 20);
    check(show(&x, 255, 255, 0), "swap covered: the right half covered");
    want_px(&x, "half covered: the left half", w / 2 - 1, 45, 255, 255, 0);
    want_px(&x, "half covered: under the cover", w / 2, 45, 255, 0, 255);
    want_px(&x, "half covered: under the cover, the right edge", w - 1, h - 1, 255, 0, 255);
    if (cover) DestroyWindow(cover);
    pump();
    close_window(&x);
}

/* The window moved: the next swap lands at the new place; moved half off
 * the screen's left and top edges it shows its visible part. */
static void swap_move(void)
{
    struct win x;
    RECT r;
    int w = 96, h = 64;
    if (open_swap(&x, w, h, "swap move")) return;
    check(show(&x, 255, 0, 0), "swap move: at the first place");
    want_px(&x, "move: before", 10, 10, 255, 0, 0);
    SetWindowPos(x.hwnd, NULL, 300, 200, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    pump();
    GetWindowRect(x.hwnd, &r);
    check(r.left == 300 && r.top == 200, "swap move: the window is at %ld,%ld", r.left, r.top);
    check(show(&x, 0, 255, 0), "swap move: at 300,200");
    want_px(&x, "move: the new place, first pixel", 0, 0, 0, 255, 0);
    want_px(&x, "move: the new place, last pixel", w - 1, h - 1, 0, 255, 0);
    {
        HDC s = GetDC(NULL);
        COLORREF c = GetPixel(s, 300 + w, 200 + h / 2), d = GetPixel(s, 299, 200 + h / 2);
        ReleaseDC(NULL, s);
        check(!is_rgb(c, 0, 255, 0) && !is_rgb(d, 0, 255, 0), "swap move: nothing written beside the window (%06lx, %06lx)",
              (DWORD)c, (DWORD)d);
    }
    SetWindowPos(x.hwnd, NULL, -w / 2, -h / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    pump();
    check(show(&x, 0, 0, 255), "swap move: half off the screen's left and top edges");
    want_px(&x, "move: off the edge, the screen's first pixel", w / 2, h / 2, 0, 0, 255);
    want_px(&x, "move: off the edge, the window's last pixel", w - 1, h - 1, 0, 0, 255);
    {
        int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        SetWindowPos(x.hwnd, NULL, sw - w / 2, sh - h / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        pump();
        check(show(&x, 255, 255, 0), "swap move: half off the screen's right and bottom edges");
        want_px(&x, "move: off the far edge, the window's first pixel", 0, 0, 255, 255, 0);
        want_px(&x, "move: off the far edge, the screen's last pixel", w / 2 - 1, h / 2 - 1, 255, 255, 0);
    }
    close_window(&x);
}

static void quarters(struct win *x, int w, int h)
{
    x->e.gl.Viewport(0, 0, w, h);
    x->e.gl.Enable(GL_SCISSOR_TEST);
    x->e.gl.Scissor(0, 0, w / 2, h / 2);         fill(x, 255, 0, 0);
    x->e.gl.Scissor(w / 2, 0, w - w / 2, h / 2); fill(x, 0, 255, 0);
    x->e.gl.Scissor(0, h / 2, w / 2, h - h / 2); fill(x, 0, 0, 255);
    x->e.gl.Scissor(w / 2, h / 2, w - w / 2, h - h / 2); fill(x, 255, 255, 255);
    x->e.gl.Disable(GL_SCISSOR_TEST);
}

static void want_quarters(struct win *x, const char *what, int w, int h)
{
    char s[80];
    wsprintfA(s, "%s %dx%d: lower left", what, w, h);  want_px(x, s, 0, h - 1, 255, 0, 0);
    wsprintfA(s, "%s %dx%d: lower right", what, w, h); want_px(x, s, w - 1, h - 1, 0, 255, 0);
    wsprintfA(s, "%s %dx%d: upper left", what, w, h);  want_px(x, s, 0, 0, 0, 0, 255);
    wsprintfA(s, "%s %dx%d: upper right", what, w, h); want_px(x, s, w - 1, 0, 255, 255, 255);
    wsprintfA(s, "%s %dx%d: the middle's lower left", what, w, h);  want_px(x, s, w / 2 - 1, h - h / 2, 255, 0, 0);
    wsprintfA(s, "%s %dx%d: the middle's upper right", what, w, h); want_px(x, s, w / 2, h - h / 2 - 1, 255, 255, 255);
}

/* The window resized: the drawable follows at the swap after the change
 * (one frame is drawn into the old size), then a picture drawn for the
 * new size fills the new client area exactly. Larger, smaller, minimised
 * and restored. */
static void swap_resize(void)
{
    static const struct { int w, h; } sizes[3] = { { 200, 150 }, { 50, 40 }, { 131, 77 } };
    struct win x;
    int i, ok;
    if (open_swap(&x, 96, 64, "swap resize")) return;
    quarters(&x, 96, 64);
    SwapBuffers(x.dc);
    x.e.gl.Finish();
    want_quarters(&x, "resize: first", 96, 64);
    for (i = 0; i < 3; i++) {
        int w = sizes[i].w, h = sizes[i].h;
        RECT r;
        SetWindowPos(x.hwnd, NULL, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER);
        pump();
        GetClientRect(x.hwnd, &r);
        check(r.right == w && r.bottom == h, "swap resize: the client area is %ldx%ld", r.right, r.bottom);
        fill(&x, 0, 0, 0);
        ok = SwapBuffers(x.dc);         /* the frame in flight; the drawable takes the new size after it */
        check(ok, "swap resize: the swap after the change to %dx%d", w, h);
        quarters(&x, w, h);
        ok = SwapBuffers(x.dc);
        x.e.gl.Finish();
        check(ok, "swap resize: the first frame at %dx%d", w, h);
        want_quarters(&x, "resize:", w, h);
        {
            /* the drawable has the new size: a read-back of its far corner */
            GLubyte px[4] = { 0, 0, 0, 0 };
            quarters(&x, w, h);
            x.e.gl.ReadPixels(w - 1, h - 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
            check(px[0] >= 0xf0 && px[1] >= 0xf0 && px[2] >= 0xf0, "swap resize: glReadPixels at %d,%d of the new drawable: "
                  "%02x %02x %02x", w - 1, h - 1, px[0], px[1], px[2]);
        }
    }
    ShowWindow(x.hwnd, SW_MINIMIZE);
    pump();
    fill(&x, 255, 0, 255);
    ok = SwapBuffers(x.dc);
    check(ok && IsIconic(x.hwnd), "swap resize: a minimised window swaps (%d)", ok);
    ok = SwapBuffers(x.dc);
    x.e.gl.Finish();
    check(ok, "swap resize: and again (%d)", ok);
    ShowWindow(x.hwnd, SW_RESTORE);
    pump();
    fill(&x, 0, 0, 0);
    SwapBuffers(x.dc);
    quarters(&x, 131, 77);
    ok = SwapBuffers(x.dc);
    x.e.gl.Finish();
    check(ok && !IsIconic(x.hwnd), "swap resize: restored");
    want_quarters(&x, "resize: restored", 131, 77);
    check(x.e.gl.GetError() == GL_NO_ERROR, "swap resize: no GL error");
    close_window(&x);
}

/* A full-screen window that is minimised while it stays the foreground
 * window, as GLQuake 0.97's own progress dialog leaves it at every start
 * (gl/design.md section 6, "A minimised full-screen window"): another
 * window of the program takes the foreground, the window minimises itself
 * without activation, the other window goes and the program makes the
 * minimised window the foreground one. Its swap restores it and the next
 * frames show. Minimised while another window keeps the foreground, it
 * stays minimised through its swaps. */
static void swap_iconic(void)
{
    struct win x;
    HWND other;
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    BOOL ok;
    if (open_swap(&x, w, h, "swap iconic")) return;
    SetWindowPos(x.hwnd, NULL, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    pump();
    check(show(&x, 255, 0, 0), "swap iconic: a %dx%d window at 0,0 swaps", w, h);
    want_px(&x, "iconic: full screen, the middle", w / 2, h / 2, 255, 0, 0);
    other = cover_window(w / 2 - 50, h / 2 - 50, 100, 100);
    SetForegroundWindow(other);
    ShowWindow(x.hwnd, SW_SHOWMINNOACTIVE);
    pump();
    DestroyWindow(other);
    SetForegroundWindow(x.hwnd);
    pump();
    if (!IsIconic(x.hwnd) || GetForegroundWindow() != x.hwnd) {
        check(0, "swap iconic: the window is minimised (%d) and the foreground window (%d)", IsIconic(x.hwnd),
              GetForegroundWindow() == x.hwnd);
        close_window(&x);
        return;
    }
    fill(&x, 0, 255, 0);
    ok = SwapBuffers(x.dc);
    check(ok && !IsIconic(x.hwnd), "swap iconic: minimised and the foreground window, the swap restores it (%d, minimised %d)",
          ok, IsIconic(x.hwnd));
    pump();
    show(&x, 0, 0, 0);                  /* the frame in flight at the minimised size; the drawable takes the full size after it */
    check(show(&x, 0, 255, 0), "swap iconic: a swap after the restore");
    want_px(&x, "iconic: restored, the middle", w / 2, h / 2, 0, 255, 0);
    want_px(&x, "iconic: restored, the last pixel", w - 1, h - 1, 0, 255, 0);
    other = cover_window(w / 2 - 50, h / 2 - 50, 100, 100);
    SetForegroundWindow(other);
    ShowWindow(x.hwnd, SW_SHOWMINNOACTIVE);
    pump();
    fill(&x, 0, 0, 255);
    ok = SwapBuffers(x.dc);
    ok = SwapBuffers(x.dc) && ok;
    x.e.gl.Finish();
    check(ok && IsIconic(x.hwnd) && GetForegroundWindow() == other, "swap iconic: minimised with another window in the "
          "foreground, it stays minimised through two swaps (%d, minimised %d)", ok, IsIconic(x.hwnd));
    DestroyWindow(other);
    pump();
    check(x.e.gl.GetError() == GL_NO_ERROR, "swap iconic: no GL error");
    close_window(&x);
}

/* glDrawBuffer(GL_FRONT): glFlush and glFinish show the picture without a
 * swap; back on GL_BACK they do not. */
static void swap_front(void)
{
    struct win x;
    int w = 96, h = 64;
    if (open_swap(&x, w, h, "swap front")) return;
    check(show(&x, 255, 0, 0), "swap front: a first swap");
    p_glDrawBuffer(GL_FRONT);
    fill(&x, 0, 255, 0);
    want_px(&x, "front: drawn, not flushed", 10, 10, 255, 0, 0);
    p_glFlush();
    x.e.gl.Finish();
    want_px(&x, "front: after glFlush", 10, 10, 0, 255, 0);
    want_px(&x, "front: after glFlush, last pixel", w - 1, h - 1, 0, 255, 0);
    fill(&x, 0, 0, 255);
    x.e.gl.Finish();
    want_px(&x, "front: after glFinish", 10, 10, 0, 0, 255);
    p_glDrawBuffer(GL_BACK);
    fill(&x, 255, 255, 0);
    p_glFlush();
    x.e.gl.Finish();
    want_px(&x, "front: GL_BACK again, glFinish shows nothing", 10, 10, 0, 0, 255);
    check(SwapBuffers(x.dc), "swap front: a swap after it");
    x.e.gl.Finish();
    want_px(&x, "front: the swap shows the back buffer", 10, 10, 255, 255, 0);
    check(x.e.gl.GetError() == GL_NO_ERROR, "swap front: no GL error");
    close_window(&x);
}

static HANDLE vxd = INVALID_HANDLE_VALUE;
static DWORD vxd_io(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
    DWORD got;
    if (vxd == INVALID_HANDLE_VALUE) vxd = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (vxd == INVALID_HANDLE_VALUE) return ERROR_DEV_NOT_EXIST;
    return DeviceIoControl(vxd, code, in, in_size, out, out_size, &got, NULL) ? 0 : GetLastError();
}

static LONGLONG now_us(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1000000 / f.QuadPart;
}

/* frames a second of `n` swaps of a small window, in hundredths, after
 * `skip` swaps to settle; for at most `ms` */
static DWORD swap_rate(struct win *x, int skip, int n, DWORD ms, int *got)
{
    LONGLONG t0, t1;
    int i;
    for (i = 0; i < skip; i++) {
        fill(x, 0, i * 20, 0);
        SwapBuffers(x->dc);
    }
    t0 = t1 = now_us();
    for (i = 0; i < n && t1 - t0 < (LONGLONG)ms * 1000; i++) {
        fill(x, (i & 1) ? 255 : 0, 0, (i & 1) ? 0 : 255);
        SwapBuffers(x->dc);
        t1 = now_us();
    }
    *got = i;
    return t1 > t0 ? (DWORD)((LONGLONG)i * 100000000 / (t1 - t0)) : 0;
}

static int within(DWORD v, DWORD want, DWORD percent)
{
    return v * 100 >= want * (100 - percent) && v * 100 <= want * (100 + percent);
}

/* The swap rule (G7): the frame rate of a window that only clears and
 * swaps, under the driver's settings and the application's interval, at
 * the display's refresh rate (SCANOUT_STATUS). The settings are changed
 * through the VxD for each case and put back. The guest's clock is the
 * yardstick: 4 % is what it is good for against the display's
 * (hal32/flip.c). */
static void swap_interval(void)
{
    static const struct { DWORD vsync, fps_max; int interval; DWORD of_refresh; DWORD fps; const char *what; } cases[] = {
        /* of_refresh: the expected rate in 1/100 of the refresh rate; fps: an absolute one; both 0: only above twice the refresh */
        { NV50_VSYNC_APP, 0, 1, 100, 0, "application, interval 1" },
        { NV50_VSYNC_APP, 0, 2, 50, 0, "application, interval 2" },
        { NV50_VSYNC_APP, 0, 3, 33, 0, "application, interval 3" },
        { NV50_VSYNC_APP, 0, 0, 0, 0, "application, interval 0" },
        { NV50_VSYNC_ON, 0, 0, 100, 0, "on, interval 0" },
        { NV50_VSYNC_OFF, 0, 1, 0, 0, "off, interval 1" },
        { NV50_VSYNC_ON, 30, 1, 0, 30, "on with a 30 fps limit (refreshes when it divides)" },
        { NV50_VSYNC_OFF, 45, 0, 0, 45, "off with a 45 fps limit (by time)" },
        { NV50_VSYNC_OFF, 200, 0, 0, 200, "off with a 200 fps limit" },
    };
    struct win x;
    struct nv50_settings saved, s, got;
    struct nv50_scanout_status_out st;
    DWORD e, refresh;                   /* hundredths of a hertz */
    unsigned i;
    int n;
    if (open_swap(&x, 96, 64, "swap interval")) return;
    check((x.e.SwapIntervalEXT != NULL) == (x.e.GetSwapIntervalEXT != NULL), "swap interval: wglGetProcAddress gives both "
          "functions or neither (%08lx, %08lx)", (DWORD)x.e.SwapIntervalEXT, (DWORD)x.e.GetSwapIntervalEXT);
    ZeroMemory(&st, sizeof st);
    if ((e = vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &saved, sizeof saved)) != 0 ||
        (e = vxd_io(NV50_IOCTL_SCANOUT_STATUS, NULL, 0, &st, sizeof st)) != 0 || !st.frame_us) {
        check(0, "swap interval: the VxD's settings and the display's frame time (error %lu, %lu us)", e, (DWORD)st.frame_us);
        close_window(&x);
        return;
    }
    refresh = 100000000u / st.frame_us;
    out("info swap interval: the display: %lu.%02lu Hz (%lu us a frame, %lu lines, picture %lu+%lu); settings as found: vsync "
        "%lu, frame limit %lu", refresh / 100, refresh % 100, (DWORD)st.frame_us, (DWORD)st.total, (DWORD)st.pic_first,
        (DWORD)st.pic_lines, (DWORD)saved.vsync, (DWORD)saved.fps_max);
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        DWORD rate, want;
        int ok;
        if (cases[i].interval != 1 && !x.e.SwapIntervalEXT) {
            out("info swap interval: %s: skipped, no wglSwapIntervalEXT", cases[i].what);
            continue;
        }
        s = saved;
        s.vsync = cases[i].vsync;
        s.fps_max = cases[i].fps_max;
        if ((e = vxd_io(NV50_IOCTL_SETTINGS_SET, &s, sizeof s, &got, sizeof got)) != 0) {
            check(0, "swap interval: SETTINGS_SET (error %lu)", e);
            break;
        }
        Sleep(300);                     /* the driver reads the settings at most every 250 ms */
        if (x.e.SwapIntervalEXT) {
            ok = x.e.SwapIntervalEXT(cases[i].interval);
            check(ok && x.e.GetSwapIntervalEXT() == cases[i].interval, "swap interval: wglSwapIntervalEXT(%d) -> %d, reads %d",
                  cases[i].interval, ok, x.e.GetSwapIntervalEXT());
        }
        rate = swap_rate(&x, 6, cases[i].of_refresh || cases[i].fps ? 90 : 4000, 2500, &n);
        if (cases[i].of_refresh) {
            want = refresh * cases[i].of_refresh / 100;
            if (cases[i].of_refresh == 33) want = refresh / 3;
            check(within(rate, want, 4), "swap interval: settings %s: %lu.%02lu frames a second over %d swaps, want %lu.%02lu "
                  "(the refresh rate / %lu)", cases[i].what, rate / 100, rate % 100, n, want / 100, want % 100,
                  (100 + cases[i].of_refresh / 2) / cases[i].of_refresh);
        } else if (cases[i].fps) {
            want = cases[i].fps * 100;
            check(within(rate, want, 4), "swap interval: settings %s: %lu.%02lu frames a second over %d swaps, want %lu.00",
                  cases[i].what, rate / 100, rate % 100, n, want / 100);
        } else {
            check(rate > refresh * 2, "swap interval: settings %s: %lu.%02lu frames a second over %d swaps, not held to the "
                  "display's %lu.%02lu", cases[i].what, rate / 100, rate % 100, n, refresh / 100, refresh % 100);
        }
    }
    if (x.e.SwapIntervalEXT) x.e.SwapIntervalEXT(1);
    e = vxd_io(NV50_IOCTL_SETTINGS_SET, &saved, sizeof saved, &got, sizeof got);
    check(e == 0 && got.vsync == saved.vsync && got.fps_max == saved.fps_max, "swap interval: the settings are back (vsync %lu, "
          "frame limit %lu; error %lu)", (DWORD)got.vsync, (DWORD)got.fps_max, e);
    close_window(&x);
}

/* the driver's anisotropy, forced from the tab (G10): set to 16, the
 * aniso scenes judged with it, put back */
static void aniso_forced(void)
{
    static const char *const an[1] = { "aniso" };
    struct nv50_settings saved, s, got;
    DWORD e;
    if ((e = vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &saved, sizeof saved)) != 0) {
        check(0, "aniso:forced: SETTINGS_GET (error %lu)", e);
        return;
    }
    s = saved;
    s.aniso = 16;
    if ((e = vxd_io(NV50_IOCTL_SETTINGS_SET, &s, sizeof s, &got, sizeof got)) != 0 || got.aniso != 16) {
        check(0, "aniso:forced: SETTINGS_SET aniso 16 (error %lu, reads %lu)", e, (DWORD)got.aniso);
        return;
    }
    Sleep(300);                         /* the driver reads the settings at most every 250 ms */
    scene_aniso = 16;
    out("info aniso:forced: the tab's anisotropy 16 (was %lu)", (DWORD)saved.aniso);
    run_scenes(64, 48, 1, an, 1);
    run_scenes(67, 53, 1, an, 1);
    run_scenes(67, 53, 3, an, 1);
    scene_aniso = (int)saved.aniso;
    e = vxd_io(NV50_IOCTL_SETTINGS_SET, &saved, sizeof saved, &got, sizeof got);
    check(e == 0 && got.aniso == saved.aniso, "aniso:forced: the settings are back (anisotropy %lu; error %lu)",
          (DWORD)got.aniso, e);
}

/* the driver's FSAA, forced from the tab (G11): each level in turn, the
 * groups judged with the models at it, put back. The ICD reads the
 * settings afresh when it makes a window's buffers */
static void fsaa_forced(DWORD only_level, const char *const *only, unsigned nonly)
{
    static const DWORD levels[3] = { 2, 4, 8 };
    struct nv50_settings saved, s, got;
    DWORD e, i;
    if ((e = vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &saved, sizeof saved)) != 0) {
        check(0, "fsaa:forced: SETTINGS_GET (error %lu)", e);
        return;
    }
    for (i = 0; i < 3; i++) {
        if (only_level && levels[i] != only_level) continue;
        s = saved;
        s.fsaa = levels[i];
        if ((e = vxd_io(NV50_IOCTL_SETTINGS_SET, &s, sizeof s, &got, sizeof got)) != 0 || got.fsaa != levels[i]) {
            check(0, "fsaa:forced: SETTINGS_SET fsaa %lu (error %lu, reads %lu)", levels[i], e, (DWORD)got.fsaa);
            continue;
        }
        Sleep(300);                     /* as the other settings: read at most every 250 ms */
        scene_fsaa = (int)levels[i];
        out("info fsaa:forced: the tab's fsaa %lux (was %lu)", levels[i], (DWORD)saved.fsaa);
        run_scenes(64, 48, 1, only, nonly);
        run_scenes(67, 53, 1, only, nonly);
        run_scenes(67, 53, 3, only, nonly);
    }
    scene_fsaa = (int)saved.fsaa;
    e = vxd_io(NV50_IOCTL_SETTINGS_SET, &saved, sizeof saved, &got, sizeof got);
    check(e == 0 && got.fsaa == saved.fsaa, "fsaa:forced: the settings are back (fsaa %lu; error %lu)", (DWORD)got.fsaa, e);
}

static LONG set_mode(DWORD w, DWORD h, DWORD bpp)
{
    DEVMODEA dm;
    LONG r;
    ZeroMemory(&dm, sizeof dm);
    dm.dmSize = sizeof dm;
    dm.dmBitsPerPel = bpp;
    dm.dmPelsWidth = w;
    dm.dmPelsHeight = h;
    dm.dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT;
    r = ChangeDisplaySettingsA(&dm, CDS_FULLSCREEN);
    pump();
    return r;
}

/* Mode changes under a live window and context (G7): to another size at
 * the same depth and back, as a game going full screen does around its
 * window: the swaps land in the new mode's desktop. To the other depth:
 * the drawable keeps its format, its frames are dropped (the swap still
 * succeeds), and they show again once the depth is back. */
static void swap_mode(void)
{
    struct win x;
    DWORD w0 = (DWORD)GetSystemMetrics(SM_CXSCREEN), h0 = (DWORD)GetSystemMetrics(SM_CYSCREEN), bpp = (DWORD)desktop_bpp();
    DWORD w1 = w0 == 640 ? 800 : 640, h1 = w0 == 640 ? 600 : 480, other = bpp == 32 ? 16 : 32;
    struct nv50_screen s0, s1;
    LONG r;
    if (open_swap(&x, 96, 64, "swap mode")) return;
    vxd_io(NV50_IOCTL_SCREEN_GET, NULL, 0, &s0, sizeof s0);
    check(show(&x, 255, 0, 0), "swap mode: at %lux%lux%lu", w0, h0, bpp);
    want_px(&x, "mode: before", 10, 10, 255, 0, 0);
    r = set_mode(w1, h1, bpp);
    vxd_io(NV50_IOCTL_SCREEN_GET, NULL, 0, &s1, sizeof s1);
    check(r == DISP_CHANGE_SUCCESSFUL && (DWORD)GetSystemMetrics(SM_CXSCREEN) == w1, "swap mode: ChangeDisplaySettings to "
          "%lux%lux%lu: %ld; the VxD's screen: generation %lu -> %lu, %lux%lu pitch %lu, flags %lx", w1, h1, bpp, r, (DWORD)s0.gen,
          (DWORD)s1.gen, (DWORD)s1.width, (DWORD)s1.height, (DWORD)s1.pitch, (DWORD)s1.flags);
    if (r == DISP_CHANGE_SUCCESSFUL) {
        SetWindowPos(x.hwnd, HWND_TOPMOST, 120, 90, 0, 0, SWP_NOSIZE);
        pump();
        check(show(&x, 0, 255, 0), "swap mode: a swap at %lux%lu", w1, h1);
        want_px(&x, "mode: the new mode, first pixel", 0, 0, 0, 255, 0);
        want_px(&x, "mode: the new mode, last pixel", 95, 63, 0, 255, 0);
        {
            HDC s = GetDC(NULL);
            COLORREF c = GetPixel(s, 120 + 96, 90 + 32), d = GetPixel(s, 120 + 48, 90 + 64);
            ReleaseDC(NULL, s);
            check(!is_rgb(c, 0, 255, 0) && !is_rgb(d, 0, 255, 0), "swap mode: nothing written beside the window in the new "
                  "pitch (%06lx, %06lx)", (DWORD)c, (DWORD)d);
        }
    }
    r = set_mode(w0, h0, other);
    check(r == DISP_CHANGE_SUCCESSFUL && (DWORD)desktop_bpp() == other, "swap mode: ChangeDisplaySettings to %lux%lux%lu: %ld",
          w0, h0, other, r);
    if (r == DISP_CHANGE_SUCCESSFUL) {
        BOOL ok = show(&x, 255, 255, 0);
        COLORREF c = scr(&x, 10, 10);
        check(ok && !is_rgb(c, 255, 255, 0), "swap mode: at the other depth the swap succeeds (%d) and the frame is dropped "
              "(the screen shows %06lx)", ok, (DWORD)c);
        ok = SwapBuffers(x.dc);
        check(ok, "swap mode: and again");
    }
    r = set_mode(w0, h0, bpp);
    check(r == DISP_CHANGE_SUCCESSFUL && (DWORD)desktop_bpp() == bpp, "swap mode: back to %lux%lux%lu: %ld", w0, h0, bpp, r);
    SetWindowPos(x.hwnd, HWND_TOPMOST, 120, 90, 0, 0, SWP_NOSIZE);
    pump();
    check(show(&x, 0, 0, 255), "swap mode: a swap after the way back");
    want_px(&x, "mode: back, first pixel", 0, 0, 0, 0, 255);
    want_px(&x, "mode: back, last pixel", 95, 63, 0, 0, 255);
    check(x.e.gl.GetError() == GL_NO_ERROR, "swap mode: no GL error");
    close_window(&x);
}

/* The gamma ramp as Quake III sets it (win_gamma.c): GetDeviceGammaRamp
 * on the desktop's DC for the ramp to restore, SetDeviceGammaRamp on the
 * GL window's DC. It must reach the VxD (GAMMA_GET: the same words, the
 * LUT on) and read back; then the first ramp again. Where the display
 * driver offers no ramp (the VBE path) both calls fail and the game keeps
 * its own brightness scaling: reported, not judged. */
static void swap_gamma(void)
{
    static WORD old[3][256], ramp[3][256], back[3][256];
    static struct nv50_gamma g;
    struct win x;
    HDC desk;
    BOOL ok, got;
    DWORD e;
    int i, k, same;
    if (open_swap(&x, 96, 64, "swap gamma")) return;
    show(&x, 255, 255, 255);
    desk = GetDC(GetDesktopWindow());
    got = GetDeviceGammaRamp(desk, old);
    if (!got) {
        for (k = 0; k < 3; k++)
            for (i = 0; i < 256; i++) ramp[k][i] = (WORD)(i * 257);
        ok = SetDeviceGammaRamp(x.dc, ramp);
        out("info swap gamma: GetDeviceGammaRamp fails (error %lu) and SetDeviceGammaRamp answers %d: the display driver "
            "offers no gamma ramp here (the VBE path); not judged", GetLastError(), ok);
        ReleaseDC(GetDesktopWindow(), desk);
        close_window(&x);
        return;
    }
    for (k = 0; k < 3; k++)
        for (i = 0; i < 256; i++) {
            /* a brighter curve, as r_gamma 1.3 / r_overBrightBits make: clamped doubling of the lower half */
            int v = i * 2 * 257;
            ramp[k][i] = (WORD)(v > 65535 ? 65535 : v);
        }
    ok = SetDeviceGammaRamp(x.dc, ramp);
    check(ok, "swap gamma: SetDeviceGammaRamp on the GL window's DC (error %lu)", ok ? 0 : GetLastError());
    ZeroMemory(back, sizeof back);
    got = GetDeviceGammaRamp(x.dc, back);
    for (same = 1, k = 0; k < 3; k++)
        for (i = 0; i < 256; i++)
            if (back[k][i] != ramp[k][i]) same = 0;
    check(got && same, "swap gamma: GetDeviceGammaRamp reads the ramp back (%d, entry 64: %04x, set %04x)", got, back[0][64],
          ramp[0][64]);
    ZeroMemory(&g, sizeof g);
    e = vxd_io(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g);
    for (same = 1, k = 0; k < 3; k++)
        for (i = 0; i < 256; i++)
            if (((const WORD *)g.ramp)[k * 256 + i] != ramp[k][i]) same = 0;
    check(e == 0 && same && (g.flags & NV50_GAMMAF_ON) && g.heads, "swap gamma: the VxD holds the ramp (error %lu, same %d), "
          "flags %lx (on), heads %lx", e, same, (DWORD)g.flags, (DWORD)g.heads);
    check(show(&x, 128, 128, 128), "swap gamma: a swap under the ramp");
    want_px(&x, "gamma: the framebuffer keeps the drawn value", 10, 10, 128, 128, 128);
    ok = SetDeviceGammaRamp(x.dc, old);
    ZeroMemory(&g, sizeof g);
    e = vxd_io(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g);
    for (same = 1, k = 0; k < 3; k++)
        for (i = 0; i < 256; i++)
            if (((const WORD *)g.ramp)[k * 256 + i] != old[k][i]) same = 0;
    check(ok && e == 0 && same, "swap gamma: the first ramp is back (%d, error %lu, same %d; flags %lx)", ok, e, same, (DWORD)g.flags);
    ReleaseDC(GetDesktopWindow(), desk);
    close_window(&x);
}

/* The display is not Windows' (G7): what nv50.drv reports when a DOS box
 * goes full screen (SCREEN_SET without FOREGROUND), sent here by the test
 * itself while the desktop in fact stays: swaps succeed and copy nothing,
 * the program goes on drawing, and with the report taken back the next
 * swap shows again. (The real switch: tools/vm/gl-dosbox.sh with gldemo.) */
static void swap_dropped(void)
{
    struct win x;
    struct nv50_screen s, off, now;
    DWORD e;
    BOOL ok;
    int i;
    if (open_swap(&x, 96, 64, "swap dropped")) return;
    if ((e = vxd_io(NV50_IOCTL_SCREEN_GET, NULL, 0, &s, sizeof s)) != 0 || !(s.flags & NV50_SCREENF_FOREGROUND)) {
        check(0, "swap dropped: SCREEN_GET (error %lu, flags %lx)", e, (DWORD)s.flags);
        close_window(&x);
        return;
    }
    check(show(&x, 255, 0, 0), "swap dropped: a swap while the display is Windows'");
    want_px(&x, "dropped: before", 10, 10, 255, 0, 0);
    off = s;
    off.flags = 0;
    e = vxd_io(NV50_IOCTL_SCREEN_SET, &off, sizeof off, NULL, 0);
    vxd_io(NV50_IOCTL_SCREEN_GET, NULL, 0, &now, sizeof now);
    check(e == 0 && !(now.flags & NV50_SCREENF_FOREGROUND) && now.gen != s.gen, "swap dropped: reported not Windows' (error %lu, "
          "flags %lx, generation %lu -> %lu)", e, (DWORD)now.flags, (DWORD)s.gen, (DWORD)now.gen);
    for (ok = TRUE, i = 0; i < 20; i++) ok = show(&x, 0, 255, 0) && ok;
    check(ok, "swap dropped: 20 swaps succeed meanwhile");
    want_px(&x, "dropped: nothing copied", 10, 10, 255, 0, 0);
    {
        GLubyte px[4] = { 0, 0, 0, 0 };
        fill(&x, 0, 255, 0);
        x.e.gl.ReadPixels(10, 10, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        check(px[0] < 16 && px[1] >= 0xf0 && px[2] < 16, "swap dropped: the drawing goes on (the back buffer reads %02x %02x %02x)",
              px[0], px[1], px[2]);
    }
    p_glDrawBuffer(GL_FRONT);
    fill(&x, 255, 255, 0);
    x.e.gl.Finish();
    p_glDrawBuffer(GL_BACK);
    want_px(&x, "dropped: a front present copies nothing either", 10, 10, 255, 0, 0);
    s.flags = NV50_SCREENF_FOREGROUND;
    e = vxd_io(NV50_IOCTL_SCREEN_SET, &s, sizeof s, NULL, 0);
    vxd_io(NV50_IOCTL_SCREEN_GET, NULL, 0, &now, sizeof now);
    check(e == 0 && (now.flags & NV50_SCREENF_FOREGROUND), "swap dropped: reported Windows' again (error %lu, flags %lx)", e,
          (DWORD)now.flags);
    check(show(&x, 0, 0, 255), "swap dropped: a swap after it");
    want_px(&x, "dropped: shown again", 10, 10, 0, 0, 255);
    close_window(&x);
}

static const struct { const char *name; void (*run)(void); } swap_cases[] = {
    { "first", swap_first }, { "covered", swap_covered }, { "move", swap_move }, { "resize", swap_resize },
    { "iconic", swap_iconic }, { "front", swap_front }, { "interval", swap_interval }, { "mode", swap_mode },
    { "gamma", swap_gamma }, { "dropped", swap_dropped },
};

/* every case, or the one named ("swap:covered"). The pointer waits near the
 * lower left corner, where no case reads, and goes back at the end: without
 * the hardware cursor (NativeDisplay=0) it is pixels of the screen, and the
 * DIB engine puts back what was under it, over the swap's picture, when
 * GetPixel reads there. */
static void swap(const char *only)
{
    unsigned i, ran = 0;
    POINT at;
    BOOL moved = GetCursorPos(&at) && SetCursorPos(8, GetSystemMetrics(SM_CYSCREEN) - 40);
    pump();
    for (i = 0; i < sizeof swap_cases / sizeof swap_cases[0]; i++)
        if (!only || lstrcmpA(only, swap_cases[i].name) == 0) {
            swap_cases[i].run();
            ran++;
        }
    if (moved) SetCursorPos(at.x, at.y);
    if (!ran) check(0, "swap: no case \"%s\"", only);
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

#define LIST_A 40                       /* the share case's list names */
#define LIST_B 41
#define LIST_OWN 60

/* list `name` (which sets the colour) called, then the window covered
 * untextured, its centre read back */
static void list_px(struct win *x, GLuint name, GLubyte px[4])
{
    const struct gls_gl *g = &x->e.gl;
    g->Disable(GL_DITHER);
    g->ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);
    g->Color4ub(255, 255, 255, 255);
    g->CallList(name);
    g->Rectf(-1.0f, -1.0f, 1.0f, 1.0f);
    px[0] = px[1] = px[2] = px[3] = 0;
    g->ReadPixels(x->e.w / 2, x->e.h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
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
    p_wglMakeCurrent(a.dc, a.rc);
    a.e.gl.NewList(LIST_A, GL_COMPILE);         /* a display list of the first context */
    a.e.gl.Color4ub(0, 0, 255, 255);
    a.e.gl.EndList();
    p_wglMakeCurrent(b.dc, b.rc);
    r = p_wglShareLists(a.rc, b.rc);
    check(r, "share: wglShareLists of a fresh context (error %lu)", r ? 0 : GetLastError());
    list_px(&b, LIST_A, px);
    check(b.e.gl.IsList(LIST_A) && rgb_is(px, 0, 0, 255), "share: the second context calls the first one's list %d: %02x%02x%02x",
          LIST_A, px[0], px[1], px[2]);
    b.e.gl.NewList(LIST_B, GL_COMPILE);
    b.e.gl.Color4ub(255, 255, 0, 255);
    b.e.gl.EndList();
    p_wglMakeCurrent(a.dc, a.rc);
    list_px(&a, LIST_B, px);
    check(a.e.gl.IsList(LIST_B) && rgb_is(px, 255, 255, 0), "share: the first context calls the second one's list %d: %02x%02x%02x",
          LIST_B, px[0], px[1], px[2]);
    p_wglMakeCurrent(b.dc, b.rc);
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
        p_wglMakeCurrent(b.dc, third);
        check(!b.e.gl.IsList(LIST_A), "share: the refused context has none of the first one's lists");
        p_wglMakeCurrent(a.dc, a.rc);
    } else {
        check(0, "share: a third context (error %lu)", GetLastError());
    }
    if (third) p_wglDeleteContext(third);
    third = p_wglCreateContext(b.dc);
    if (third && p_wglMakeCurrent(b.dc, third)) {
        b.e.gl.NewList(LIST_OWN, GL_COMPILE);       /* a list of its own */
        b.e.gl.EndList();
        p_wglMakeCurrent(a.dc, a.rc);
        r = p_wglShareLists(a.rc, third);
        check(!r, "share: wglShareLists into a context with a display list of its own is refused (%d)", r);
        p_wglMakeCurrent(b.dc, third);
        check(!b.e.gl.IsTexture(7) && !b.e.gl.IsList(LIST_A) && b.e.gl.IsList(LIST_OWN),
              "share: the refused context has neither the first one's textures nor its lists, and keeps its own list");
        p_wglMakeCurrent(a.dc, a.rc);
    } else {
        check(0, "share: a fourth context (error %lu)", GetLastError());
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
    list_px(&a, LIST_B, px);
    check(a.e.gl.IsList(LIST_B) && rgb_is(px, 255, 255, 0), "share: the second context deleted, the first keeps list %d: %02x%02x%02x",
          LIST_B, px[0], px[1], px[2]);
    a.e.gl.DeleteLists(LIST_A, 2);
    check(!a.e.gl.IsList(LIST_A) && !a.e.gl.IsList(LIST_B), "share: the lists deleted");
    check(a.e.gl.GetError() == GL_NO_ERROR, "share: no GL error");
    close_window(&a);
}

/* ------------------------------------------------------------ copy */

static int fnear(GLfloat a, double b)
{
    double d = (double)a - b;
    return d < 0.002 && d > -0.002;
}

/* wglCopyContext (DrvCopyContext, gl_drv_copy): the groups of the mask
 * reach the second context, the others stay; a texture binding goes by
 * name; GL_ALL_ATTRIB_BITS takes the rest */
/* ------------------------------------------------------------ getproc */

static int has_word(const char *list, const char *word)
{
    const char *p = list;
    int n = lstrlenA(word);
    while (p && *p) {
        int k = 0, i = 0;
        while (p[k] && p[k] != ' ') k++;
        if (k == n) {
            while (i < n && p[i] == word[i]) i++;
            if (i == n) return 1;
        }
        p += k;
        while (*p == ' ') p++;
    }
    return 0;
}

/* wglGetProcAddress of each name against whether it should be given */
static void getproc_names(const char *const *names, unsigned n, int want, const char *why)
{
    unsigned i, wrong = 0;
    for (i = 0; i < n; i++) {
        PROC f = p_wglGetProcAddress(names[i]);
        if ((f != NULL) != want) {
            wrong++;
            check(0, "getproc: %s: %08lx (%s)", names[i], (DWORD)f, why);
        }
    }
    check(wrong == 0, "getproc: %u entries %s (%s): %u wrong", n, want ? "given" : "NULL", why, wrong);
}

static void getproc(void)
{
    static const char *const v12[] = { "glTexImage3D", "glTexSubImage3D", "glCopyTexSubImage3D" };
    static const char *const range[] = { "glDrawRangeElements" };
    static const char *const ext3d[] = { "glTexImage3DEXT", "glTexSubImage3DEXT" };
    static const char *const v13[] = {
        "glActiveTexture", "glClientActiveTexture", "glMultiTexCoord1d", "glMultiTexCoord1dv", "glMultiTexCoord1f",
        "glMultiTexCoord1fv", "glMultiTexCoord1i", "glMultiTexCoord1iv", "glMultiTexCoord1s", "glMultiTexCoord1sv",
        "glMultiTexCoord2d", "glMultiTexCoord2dv", "glMultiTexCoord2f", "glMultiTexCoord2fv", "glMultiTexCoord2i",
        "glMultiTexCoord2iv", "glMultiTexCoord2s", "glMultiTexCoord2sv", "glMultiTexCoord3d", "glMultiTexCoord3dv",
        "glMultiTexCoord3f", "glMultiTexCoord3fv", "glMultiTexCoord3i", "glMultiTexCoord3iv", "glMultiTexCoord3s",
        "glMultiTexCoord3sv", "glMultiTexCoord4d", "glMultiTexCoord4dv", "glMultiTexCoord4f", "glMultiTexCoord4fv",
        "glMultiTexCoord4i", "glMultiTexCoord4iv", "glMultiTexCoord4s", "glMultiTexCoord4sv", "glLoadTransposeMatrixf",
        "glLoadTransposeMatrixd", "glMultTransposeMatrixf", "glMultTransposeMatrixd", "glSampleCoverage",
        "glCompressedTexImage3D", "glCompressedTexImage2D", "glCompressedTexImage1D", "glCompressedTexSubImage3D",
        "glCompressedTexSubImage2D", "glCompressedTexSubImage1D", "glGetCompressedTexImage",
    };
    /* GL 1.4's 47 (docs/history/plans/gl14-plan.md section 1; Mesa's glext.h GL_VERSION_1_4) */
    static const char *const v14[] = {
        "glBlendFuncSeparate", "glMultiDrawArrays", "glMultiDrawElements", "glPointParameterf", "glPointParameterfv",
        "glPointParameteri", "glPointParameteriv", "glFogCoordf", "glFogCoordfv", "glFogCoordd", "glFogCoorddv",
        "glFogCoordPointer", "glSecondaryColor3b", "glSecondaryColor3bv", "glSecondaryColor3d", "glSecondaryColor3dv",
        "glSecondaryColor3f", "glSecondaryColor3fv", "glSecondaryColor3i", "glSecondaryColor3iv", "glSecondaryColor3s",
        "glSecondaryColor3sv", "glSecondaryColor3ub", "glSecondaryColor3ubv", "glSecondaryColor3ui",
        "glSecondaryColor3uiv", "glSecondaryColor3us", "glSecondaryColor3usv", "glSecondaryColorPointer",
        "glWindowPos2d", "glWindowPos2dv", "glWindowPos2f", "glWindowPos2fv", "glWindowPos2i", "glWindowPos2iv",
        "glWindowPos2s", "glWindowPos2sv", "glWindowPos3d", "glWindowPos3dv", "glWindowPos3f", "glWindowPos3fv",
        "glWindowPos3i", "glWindowPos3iv", "glWindowPos3s", "glWindowPos3sv", "glBlendColor", "glBlendEquation",
    };
    /* the imaging subset's other entries (1.2.1 3.6.2): not offered (docs/history/plans/gl13-plan.md X1, narrowed
     * by docs/history/plans/gl14-plan.md D1: glBlendColor and glBlendEquation are 1.4's, above) */
    static const char *const imaging[] = {
        "glColorTable", "glColorSubTable", "glCopyColorTable", "glColorTableParameterfv",
        "glGetColorTable", "glConvolutionFilter1D", "glConvolutionFilter2D", "glSeparableFilter2D",
        "glCopyConvolutionFilter1D", "glGetConvolutionFilter", "glHistogram", "glResetHistogram", "glGetHistogram",
        "glMinmax", "glResetMinmax", "glGetMinmax",
    };
    /* the EXT and ARB names of 1.4's entries (47): given by their extension rows only, whatever the version */
    static const char *const ext_bcolor[] = { "glBlendColorEXT" };
    static const char *const ext_beq[] = { "glBlendEquationEXT" };
    static const char *const ext_bsep[] = { "glBlendFuncSeparateEXT" };
    static const char *const ext_fog[] = { "glFogCoordfEXT", "glFogCoordfvEXT", "glFogCoorddEXT", "glFogCoorddvEXT",
                                           "glFogCoordPointerEXT" };
    static const char *const ext_mdraw[] = { "glMultiDrawArraysEXT", "glMultiDrawElementsEXT" };
    static const char *const arb_point[] = { "glPointParameterfARB", "glPointParameterfvARB" };
    static const char *const ext_point[] = { "glPointParameterfEXT", "glPointParameterfvEXT" };
    static const char *const ext_scolor[] = {
        "glSecondaryColor3bEXT", "glSecondaryColor3bvEXT", "glSecondaryColor3dEXT", "glSecondaryColor3dvEXT",
        "glSecondaryColor3fEXT", "glSecondaryColor3fvEXT", "glSecondaryColor3iEXT", "glSecondaryColor3ivEXT",
        "glSecondaryColor3sEXT", "glSecondaryColor3svEXT", "glSecondaryColor3ubEXT", "glSecondaryColor3ubvEXT",
        "glSecondaryColor3uiEXT", "glSecondaryColor3uivEXT", "glSecondaryColor3usEXT", "glSecondaryColor3usvEXT",
        "glSecondaryColorPointerEXT",
    };
    static const char *const arb_wpos[] = {
        "glWindowPos2dARB", "glWindowPos2dvARB", "glWindowPos2fARB", "glWindowPos2fvARB", "glWindowPos2iARB",
        "glWindowPos2ivARB", "glWindowPos2sARB", "glWindowPos2svARB", "glWindowPos3dARB", "glWindowPos3dvARB",
        "glWindowPos3fARB", "glWindowPos3fvARB", "glWindowPos3iARB", "glWindowPos3ivARB", "glWindowPos3sARB",
        "glWindowPos3svARB",
    };
    /* the ARB names of 1.3's entries: given by their extension rows only, whatever the version */
    static const char *const arb_mtex[] = { "glActiveTextureARB", "glClientActiveTextureARB", "glMultiTexCoord2fARB",
                                            "glMultiTexCoord4fvARB" };
    static const char *const arb_transpose[] = { "glLoadTransposeMatrixfARB", "glMultTransposeMatrixdARB" };
    static const char *const arb_ms[] = { "glSampleCoverageARB" };
    static const char *const arb_comp[] = { "glCompressedTexImage3DARB", "glCompressedTexImage2DARB",
                                            "glCompressedTexImage1DARB", "glCompressedTexSubImage3DARB",
                                            "glCompressedTexSubImage2DARB", "glCompressedTexSubImage1DARB",
                                            "glGetCompressedTexImageARB" };
    /* GL_EXT_paletted_texture's five, glColorSubTableEXT among them (docs/history/plans/paletted.md G1) */
    static const char *const ext_pal[] = { "glColorTableEXT", "glColorSubTableEXT", "glGetColorTableEXT",
                                           "glGetColorTableParameterivEXT", "glGetColorTableParameterfvEXT" };
    static const char *const v11[] = { "glBegin", "glTexImage2D", "glBindTexture", "glDrawElements" };
    struct win x;
    const char *ver, *ext;
    int v, i;
    if (!p_wglGetProcAddress) {
        check(0, "getproc: OPENGL32.DLL's wglGetProcAddress");
        return;
    }
    if (open_window(&x, 32, 32, 1, "getproc")) return;
    ver = (const char *)x.e.gl.GetString(GL_VERSION);
    ext = (const char *)x.e.gl.GetString(GL_EXTENSIONS);
    if (!ver || !ext) {
        check(0, "getproc: GL_VERSION, GL_EXTENSIONS");
        close_window(&x);
        return;
    }
    /* as gls_run reads it: 11, 12, 13, 14 (also above 1.4) */
    v = ver[0] > '1' || (ver[0] == '1' && ver[1] == '.' && ver[2] >= '4') ? 14 :
        ver[0] == '1' && ver[2] == '3' ? 13 : ver[0] == '1' && ver[2] == '2' ? 12 : 11;
    out("info getproc: GL_VERSION \"%s\": GL %d.%d's entries", ver, v / 10, v % 10);
    getproc_names(v12, sizeof v12 / sizeof v12[0], v >= 12, v >= 12 ? "GL 1.2 reported" : "GL 1.2 not reported");
    getproc_names(range, 1, v >= 12 || has_word(ext, "GL_EXT_draw_range_elements"),
                  "GL 1.2 or GL_EXT_draw_range_elements");
    getproc_names(ext3d, 2, has_word(ext, "GL_EXT_texture3D"), "GL_EXT_texture3D");
    getproc_names(v13, sizeof v13 / sizeof v13[0], v >= 13, v >= 13 ? "GL 1.3 reported" : "GL 1.3 not reported");
    getproc_names(v14, sizeof v14 / sizeof v14[0], v >= 14, v >= 14 ? "GL 1.4 reported" : "GL 1.4 not reported");
    getproc_names(imaging, sizeof imaging / sizeof imaging[0], has_word(ext, "GL_ARB_imaging"), "the imaging subset");
    getproc_names(arb_mtex, sizeof arb_mtex / sizeof arb_mtex[0], has_word(ext, "GL_ARB_multitexture"),
                  "GL_ARB_multitexture");
    getproc_names(arb_transpose, 2, has_word(ext, "GL_ARB_transpose_matrix"), "GL_ARB_transpose_matrix");
    getproc_names(arb_ms, 1, has_word(ext, "GL_ARB_multisample"), "GL_ARB_multisample");
    getproc_names(arb_comp, sizeof arb_comp / sizeof arb_comp[0], has_word(ext, "GL_ARB_texture_compression"),
                  "GL_ARB_texture_compression");
    getproc_names(ext_bcolor, 1, has_word(ext, "GL_EXT_blend_color"), "GL_EXT_blend_color");
    getproc_names(ext_beq, 1, has_word(ext, "GL_EXT_blend_minmax") || has_word(ext, "GL_EXT_blend_subtract"),
                  "GL_EXT_blend_minmax or GL_EXT_blend_subtract");
    getproc_names(ext_bsep, 1, has_word(ext, "GL_EXT_blend_func_separate"), "GL_EXT_blend_func_separate");
    getproc_names(ext_fog, sizeof ext_fog / sizeof ext_fog[0], has_word(ext, "GL_EXT_fog_coord"), "GL_EXT_fog_coord");
    getproc_names(ext_mdraw, 2, has_word(ext, "GL_EXT_multi_draw_arrays"), "GL_EXT_multi_draw_arrays");
    getproc_names(arb_point, 2, has_word(ext, "GL_ARB_point_parameters"), "GL_ARB_point_parameters");
    getproc_names(ext_point, 2, has_word(ext, "GL_EXT_point_parameters"), "GL_EXT_point_parameters");
    getproc_names(ext_scolor, sizeof ext_scolor / sizeof ext_scolor[0], has_word(ext, "GL_EXT_secondary_color"),
                  "GL_EXT_secondary_color");
    /* in force with GL 1.4 while its name gives way to the paletted names (caps.c GL_EXT_SW_GIVE) */
    getproc_names(arb_wpos, sizeof arb_wpos / sizeof arb_wpos[0], v >= 14 || has_word(ext, "GL_ARB_window_pos"),
                  "GL_ARB_window_pos or GL 1.4");
    getproc_names(ext_pal, sizeof ext_pal / sizeof ext_pal[0], has_word(ext, "GL_EXT_paletted_texture"),
                  "GL_EXT_paletted_texture");
    /* the shared palette is the paletted textures' companion; the string within the Unreal engine's 999 bytes */
    check(!has_word(ext, "GL_EXT_shared_texture_palette") || has_word(ext, "GL_EXT_paletted_texture"),
          "getproc: GL_EXT_shared_texture_palette with GL_EXT_paletted_texture");
    check(lstrlenA(ext) <= 999, "getproc: GL_EXTENSIONS %d bytes (at most 999)", lstrlenA(ext));
    for (i = 0; i < (int)(sizeof v11 / sizeof v11[0]); i++) {
        PROC f = p_wglGetProcAddress(v11[i]), d = GetProcAddress(ogl, v11[i]);
        check(f == NULL || f == d, "getproc: %s: %08lx (NULL or OPENGL32.DLL's %08lx)", v11[i], (DWORD)f, (DWORD)d);
    }
    close_window(&x);
}

/* ------------------------------------------------------------ wgl */

/* The WGL extensions' functions (docs/history/plans/msaa-plan.md WP1): the five
 * that DrvGetProcAddress hands out while their rows are in force. Each
 * case takes the pointers as a program does, under a dummy window's
 * context on format 1, deletes that context and window (the last context:
 * the ICD's GL goes down) and calls them from then on with no context
 * current (P-D4; Soldier of Fortune II's case), some also with one. A
 * build that reports no WGL row gives none of them: the cases say so and
 * check only that. */

typedef const char *(WINAPI *pfn_wgl_ext_arb)(HDC);
typedef const char *(WINAPI *pfn_wgl_ext_ext)(void);
typedef BOOL (WINAPI *pfn_wgl_attribiv)(HDC, int, int, UINT, const int *, int *);
typedef BOOL (WINAPI *pfn_wgl_attribfv)(HDC, int, int, UINT, const int *, FLOAT *);
typedef BOOL (WINAPI *pfn_wgl_choose)(HDC, const int *, const FLOAT *, UINT, int *, UINT *);

static struct {
    int asked, failed;
    pfn_wgl_ext_arb ext_arb;
    pfn_wgl_ext_ext ext_ext;
    pfn_wgl_attribiv attribiv;
    pfn_wgl_attribfv attribfv;
    pfn_wgl_choose choose;
    PROC swap_interval;
    char gl_ext[1100];                  /* GL_EXTENSIONS of that context */
} wp;

/* 0, or non-zero: no window or context for the pointers (said) */
static int wgl_procs(void)
{
    struct win x;
    const char *s;
    if (wp.asked) return wp.failed;
    wp.asked = 1;
    if (!p_wglGetProcAddress || open_window(&x, 32, 32, 1, "wgl: the dummy window")) {
        check(0, "wgl: a dummy window with a context for wglGetProcAddress");
        return wp.failed = 1;
    }
    wp.ext_arb = (pfn_wgl_ext_arb)(void *)p_wglGetProcAddress("wglGetExtensionsStringARB");
    wp.ext_ext = (pfn_wgl_ext_ext)(void *)p_wglGetProcAddress("wglGetExtensionsStringEXT");
    wp.attribiv = (pfn_wgl_attribiv)(void *)p_wglGetProcAddress("wglGetPixelFormatAttribivARB");
    wp.attribfv = (pfn_wgl_attribfv)(void *)p_wglGetProcAddress("wglGetPixelFormatAttribfvARB");
    wp.choose = (pfn_wgl_choose)(void *)p_wglGetProcAddress("wglChoosePixelFormatARB");
    wp.swap_interval = p_wglGetProcAddress("wglSwapIntervalEXT");
    s = (const char *)x.e.gl.GetString(GL_EXTENSIONS);
    lstrcpynA(wp.gl_ext, s ? s : "", sizeof wp.gl_ext);
    close_window(&x);
    out("info wgl: under the dummy window's context wglGetExtensionsStringARB %08lx, wglGetExtensionsStringEXT %08lx, "
        "wglGetPixelFormatAttribivARB %08lx, wglGetPixelFormatAttribfvARB %08lx, wglChoosePixelFormatARB %08lx; the "
        "context and window are gone, the calls below have none current unless they say so", (DWORD)wp.ext_arb,
        (DWORD)wp.ext_ext, (DWORD)wp.attribiv, (DWORD)wp.attribfv, (DWORD)wp.choose);
    return 0;
}

/* the driver's formats as GDI lists them: those before the first generic one */
static int driver_formats(HDC dc)
{
    PIXELFORMATDESCRIPTOR d;
    int n = DescribePixelFormat(dc, 1, sizeof d, &d), i;
    for (i = 1; i <= n; i++) {
        ZeroMemory(&d, sizeof d);
        if (!DescribePixelFormat(dc, i, sizeof d, &d) || (d.dwFlags & (PFD_GENERIC_FORMAT | PFD_GENERIC_ACCELERATED))) break;
    }
    return i - 1;
}

/* the WGL string's form: names "WGL_...", one space between two, none at
 * either end, in byte order, each once */
static int wgl_form(const char *s)
{
    const char *prev = NULL, *p = s;
    if (!s) return 0;
    if (!*s) return 1;
    for (;;) {
        const char *q = p;
        if (q[0] != 'W' || q[1] != 'G' || q[2] != 'L' || q[3] != '_') return 0;
        while (*q && *q != ' ') q++;
        if (prev) {
            /* prev < p in byte order */
            const char *a = prev, *b = p;
            while (*a != ' ' && *a == *b) a++, b++;
            if (*a == ' ' ? (*b == ' ' || !*b) : (*b == ' ' || !*b || (unsigned char)*a > (unsigned char)*b)) return 0;
        }
        if (!*q) return 1;
        if (q[1] == ' ' || !q[1]) return 0;
        prev = p;
        p = q + 1;
    }
}

static void wgl_strings(void)
{
    static const char *const wgl_rows[] = { "WGL_ARB_extensions_string", "WGL_EXT_extensions_string", "WGL_ARB_pixel_format",
                                            "WGL_ARB_multisample" };
    struct win x;
    const char *a, *e, *s;
    HDC screen;
    PROC again;
    DWORD err;
    int k, others = 0;
    if (wgl_procs()) return;
    /* P-D7: GL_EXTENSIONS names no WGL name but WGL_EXT_swap_control */
    for (k = 0; k < (int)(sizeof wgl_rows / sizeof wgl_rows[0]); k++) others += has_word(wp.gl_ext, wgl_rows[k]);
    check(others == 0 && has_word(wp.gl_ext, "WGL_EXT_swap_control") == (wp.swap_interval != NULL),
          "wgl:strings: GL_EXTENSIONS names WGL_EXT_swap_control as wglSwapIntervalEXT is given (%d) and no other WGL name (%d)",
          wp.swap_interval != NULL, others);
    if (!wp.ext_arb && !wp.ext_ext) {
        out("info wgl:strings: neither wglGetExtensionsStringARB nor wglGetExtensionsStringEXT is given (this build reports "
            "no WGL string row)");
        check(!wp.attribiv && !wp.attribfv && !wp.choose,
              "wgl:strings: nor are WGL_ARB_pixel_format's functions (a program could not find them)");
        return;
    }
    /* with a context current, as NeHe 46 calls it (wglGetCurrentDC) */
    if (open_window(&x, 32, 32, 1, "wgl:strings")) return;
    a = wp.ext_arb ? wp.ext_arb(x.dc) : NULL;
    e = wp.ext_ext ? wp.ext_ext() : NULL;
    s = a ? a : e;
    out("info wgl:strings: \"%s\" (%d bytes)", s ? s : "(NULL)", s ? lstrlenA(s) : 0);
    check(s && wgl_form(s), "wgl:strings: the string's form (WGL_ names, single spaces, byte order, each once)");
    check(!a || !e || streq(a, e), "wgl:strings: the ARB and the EXT function give the same string");
    check(s && has_word(s, "WGL_ARB_extensions_string") == (wp.ext_arb != NULL) &&
          has_word(s, "WGL_EXT_extensions_string") == (wp.ext_ext != NULL),
          "wgl:strings: the string names the extensions string functions given (ARB %d, EXT %d)", wp.ext_arb != NULL,
          wp.ext_ext != NULL);
    check(s && has_word(s, "WGL_ARB_pixel_format") == (wp.choose != NULL) && (wp.choose != NULL) == (wp.attribiv != NULL) &&
          (wp.choose != NULL) == (wp.attribfv != NULL),
          "wgl:strings: WGL_ARB_pixel_format named as its three functions are given (%d %d %d)", wp.choose != NULL,
          wp.attribiv != NULL, wp.attribfv != NULL);
    check(s && has_word(s, "WGL_EXT_swap_control") == (wp.swap_interval != NULL),
          "wgl:strings: WGL_EXT_swap_control named as wglSwapIntervalEXT is given (%d)", wp.swap_interval != NULL);
    if (wp.ext_arb) {
        screen = GetDC(NULL);
        check(streq(wp.ext_arb(screen), s), "wgl:strings: wglGetExtensionsStringARB on the screen's DC");
        ReleaseDC(NULL, screen);
        SetLastError(0);
        a = wp.ext_arb(NULL);
        err = GetLastError();
        /* the string whatever the DC, as Mesa's stw: a program that passes
         * wglGetCurrentDC() with nothing current gets it, not NULL */
        check(a != NULL && streq(a, s), "wgl:strings: wglGetExtensionsStringARB(NULL) answers the string: %08lx, error %lu",
              (DWORD)a, err);
    }
    /* with no context current: what OPENGL32.DLL's wglGetProcAddress does
     * then (it does not reach the ICD), and the pointers taken before */
    p_wglMakeCurrent(NULL, NULL);
    again = p_wglGetProcAddress("wglGetExtensionsStringARB");
    out("info wgl:strings: wglGetProcAddress(\"wglGetExtensionsStringARB\") with no context current: %08lx (error %lu)",
        (DWORD)again, again ? 0 : GetLastError());
    check((!wp.ext_arb || streq(wp.ext_arb(x.dc), s)) && (!wp.ext_ext || streq(wp.ext_ext(), s)),
          "wgl:strings: the same string with no context current");
    close_window(&x);
    /* the context and window gone (the ICD's GL down) */
    screen = GetDC(NULL);
    check((!wp.ext_arb || streq(wp.ext_arb(screen), s)) && (!wp.ext_ext || streq(wp.ext_ext(), s)),
          "wgl:strings: the same string after the last context went");
    ReleaseDC(NULL, screen);
}

/* every attribute of WGL_ARB_pixel_format but the count, and WGL_ARB_multisample's two */
static int wgl_attr_list(int *a)
{
    int n = 0, k;
    for (k = WGL_DRAW_TO_WINDOW_ARB; k <= WGL_TRANSPARENT_ARB; k++) a[n++] = k;
    for (k = WGL_SHARE_DEPTH_ARB; k <= WGL_AUX_BUFFERS_ARB; k++) a[n++] = k;
    for (k = WGL_TRANSPARENT_RED_VALUE_ARB; k <= WGL_TRANSPARENT_INDEX_VALUE_ARB; k++) a[n++] = k;
    a[n++] = WGL_SAMPLE_BUFFERS_ARB;
    a[n++] = WGL_SAMPLES_ARB;
    return n;
}

/* what the descriptor says the attribute is (the samples: what the format answers, judged apart) */
static int wgl_from_pfd(const PIXELFORMATDESCRIPTOR *d, int a, int samples)
{
    DWORD f = d->dwFlags;
    switch (a) {
    case WGL_DRAW_TO_WINDOW_ARB: return (f & PFD_DRAW_TO_WINDOW) != 0;
    case WGL_DRAW_TO_BITMAP_ARB: return (f & PFD_DRAW_TO_BITMAP) != 0;
    case WGL_ACCELERATION_ARB:
        return !(f & PFD_GENERIC_FORMAT) ? WGL_FULL_ACCELERATION_ARB :
               (f & PFD_GENERIC_ACCELERATED) ? WGL_GENERIC_ACCELERATION_ARB : WGL_NO_ACCELERATION_ARB;
    case WGL_NEED_PALETTE_ARB: return (f & PFD_NEED_PALETTE) != 0;
    case WGL_NEED_SYSTEM_PALETTE_ARB: return (f & PFD_NEED_SYSTEM_PALETTE) != 0;
    case WGL_SWAP_LAYER_BUFFERS_ARB: return (f & PFD_SWAP_LAYER_BUFFERS) != 0;
    case WGL_SWAP_METHOD_ARB:
        return (f & PFD_SWAP_COPY) ? WGL_SWAP_COPY_ARB : (f & PFD_SWAP_EXCHANGE) ? WGL_SWAP_EXCHANGE_ARB : WGL_SWAP_UNDEFINED_ARB;
    case WGL_NUMBER_OVERLAYS_ARB: return d->bReserved & 15;
    case WGL_NUMBER_UNDERLAYS_ARB: return d->bReserved >> 4;
    case WGL_TRANSPARENT_ARB: case WGL_TRANSPARENT_RED_VALUE_ARB: case WGL_TRANSPARENT_GREEN_VALUE_ARB:
    case WGL_TRANSPARENT_BLUE_VALUE_ARB: case WGL_TRANSPARENT_ALPHA_VALUE_ARB: case WGL_TRANSPARENT_INDEX_VALUE_ARB:
        return 0;                       /* no layer planes, nothing transparent */
    case WGL_SHARE_DEPTH_ARB: case WGL_SHARE_STENCIL_ARB: case WGL_SHARE_ACCUM_ARB: return 1;       /* the main plane: always */
    case WGL_SUPPORT_GDI_ARB: return (f & PFD_SUPPORT_GDI) != 0;
    case WGL_SUPPORT_OPENGL_ARB: return (f & PFD_SUPPORT_OPENGL) != 0;
    case WGL_DOUBLE_BUFFER_ARB: return (f & PFD_DOUBLEBUFFER) != 0;
    case WGL_STEREO_ARB: return (f & PFD_STEREO) != 0;
    case WGL_PIXEL_TYPE_ARB: return d->iPixelType == PFD_TYPE_RGBA ? WGL_TYPE_RGBA_ARB : WGL_TYPE_COLORINDEX_ARB;
    case WGL_COLOR_BITS_ARB: return d->cColorBits;
    case WGL_RED_BITS_ARB: return d->cRedBits;
    case WGL_RED_SHIFT_ARB: return d->cRedShift;
    case WGL_GREEN_BITS_ARB: return d->cGreenBits;
    case WGL_GREEN_SHIFT_ARB: return d->cGreenShift;
    case WGL_BLUE_BITS_ARB: return d->cBlueBits;
    case WGL_BLUE_SHIFT_ARB: return d->cBlueShift;
    case WGL_ALPHA_BITS_ARB: return d->cAlphaBits;
    case WGL_ALPHA_SHIFT_ARB: return d->cAlphaShift;
    case WGL_ACCUM_BITS_ARB: return d->cAccumBits;
    case WGL_ACCUM_RED_BITS_ARB: return d->cAccumRedBits;
    case WGL_ACCUM_GREEN_BITS_ARB: return d->cAccumGreenBits;
    case WGL_ACCUM_BLUE_BITS_ARB: return d->cAccumBlueBits;
    case WGL_ACCUM_ALPHA_BITS_ARB: return d->cAccumAlphaBits;
    case WGL_DEPTH_BITS_ARB: return d->cDepthBits;
    case WGL_STENCIL_BITS_ARB: return d->cStencilBits;
    case WGL_AUX_BUFFERS_ARB: return d->cAuxBuffers;
    case WGL_SAMPLE_BUFFERS_ARB: return samples > 0;
    case WGL_SAMPLES_ARB: return samples;
    }
    return -12345;
}

/* a format's samples by WGL_SAMPLES_ARB (0 when the functions are not given or it fails) */
static int wgl_samples(HDC dc, int i)
{
    static const int a[1] = { WGL_SAMPLES_ARB };
    int v = 0;
    if (!wp.attribiv || !wp.attribiv(dc, i, 0, 1, a, &v)) return 0;
    return v;
}

/* one query that must fail with `want` */
static void wgl_attr_error(HDC dc, const char *when, const char *what, int i, int plane, int attribute, DWORD want)
{
    int a[3], v[3];
    FLOAT fv[3];
    BOOL ri, rf;
    DWORD ei, ef;
    a[0] = WGL_DRAW_TO_WINDOW_ARB, a[1] = attribute, a[2] = WGL_COLOR_BITS_ARB;
    SetLastError(0);
    ri = wp.attribiv(dc, i, plane, 3, a, v);
    ei = GetLastError();
    SetLastError(0);
    rf = wp.attribfv(dc, i, plane, 3, a, fv);
    ef = GetLastError();
    check(!ri && !rf && ei == want && ef == want, "wgl:attribs %s: %s (format %d, plane %d, attribute %x): iv %d error %lu, fv %d "
          "error %lu, want FALSE with %lu", when, what, i, plane, attribute, ri, ei, rf, ef, want);
}

static void wgl_attribs_on(HDC dc, const char *when)
{
    int attrs[48], vi[48], na = wgl_attr_list(attrs), n = driver_formats(dc), i, k, count = -1, wrong;
    FLOAT vf[48], fcount = -1.0f;
    static const int num[1] = { WGL_NUMBER_PIXEL_FORMATS_ARB };
    PIXELFORMATDESCRIPTOR d, twin;
    BOOL ri, rf;
    /* the count: the driver's formats (P-D5), whatever the format number and
     * plane (each call made before its check: the message shows its answer) */
    ri = wp.attribiv(dc, 0, 0, 1, num, &count);
    rf = wp.attribfv(dc, 0, 0, 1, num, &fcount);
    check(ri && count == n && rf && fcount == (FLOAT)n,
          "wgl:attribs %s: WGL_NUMBER_PIXEL_FORMATS_ARB with format 0: %d (float %d), the driver's formats %d", when, count,
          (int)fcount, n);
    count = -1;
    ri = wp.attribiv(dc, n + 5, 3, 1, num, &count);
    check(ri && count == n, "wgl:attribs %s: the count with format %d, plane 3: %d", when, n + 5, count);
    for (i = 1; i <= n; i++) {
        int samples;
        ZeroMemory(&d, sizeof d);
        DescribePixelFormat(dc, i, sizeof d, &d);
        for (k = 0; k < na; k++) vi[k] = -12345, vf[k] = -12345.0f;
        if (!wp.attribiv(dc, i, 0, (UINT)na, attrs, vi) || !wp.attribfv(dc, i, 0, (UINT)na, attrs, vf)) {
            check(0, "wgl:attribs %s: format %d's %d attributes (error %lu)", when, i, na, GetLastError());
            continue;
        }
        samples = vi[na - 1];
        for (wrong = 0, k = 0; k < na; k++) {
            int want = wgl_from_pfd(&d, attrs[k], samples);
            if (vi[k] != want || vf[k] != (FLOAT)want) {
                if (wrong++ < 4) out("info wgl:attribs %s: format %d attribute %x: %d (float %d), the descriptor says %d", when, i,
                                     attrs[k], vi[k], (int)vf[k], want);
            }
        }
        check(wrong == 0, "wgl:attribs %s: format %d's %d attributes, integer and float, as its descriptor says (%d differ); "
              "samples %d", when, i, na, wrong, samples);
        if (i <= 3) {
            check(samples == 0, "wgl:attribs %s: format %d has no samples (%d)", when, i, samples);
        } else {
            /* a format with samples describes as its twin among 1-3 */
            ZeroMemory(&twin, sizeof twin);
            DescribePixelFormat(dc, (i - 1) % 3 + 1, sizeof twin, &twin);
            check((samples == 2 || samples == 4 || samples == 8) && !memcmp(&d, &twin, sizeof d),
                  "wgl:attribs %s: format %d (%d samples) describes as format %d", when, i, samples, (i - 1) % 3 + 1);
        }
    }
    /* the errors (SetLastError) */
    wgl_attr_error(dc, when, "format 0", 0, 0, WGL_DEPTH_BITS_ARB, ERROR_INVALID_PIXEL_FORMAT);
    wgl_attr_error(dc, when, "format -1", -1, 0, WGL_DEPTH_BITS_ARB, ERROR_INVALID_PIXEL_FORMAT);
    wgl_attr_error(dc, when, "a format beyond the count", n + 1, 0, WGL_DEPTH_BITS_ARB, ERROR_INVALID_PIXEL_FORMAT);
    wgl_attr_error(dc, when, "an unknown attribute (the 3dfx samples)", 1, 0, 0x2061, ERROR_INVALID_DATA);
    wgl_attr_error(dc, when, "the count's neighbour 0x200B", 1, 0, 0x200B, ERROR_INVALID_DATA);
    wgl_attr_error(dc, when, "a layer plane", 1, 1, WGL_DEPTH_BITS_ARB, ERROR_INVALID_DATA);
    wgl_attr_error(dc, when, "an underlay plane", 1, -1, WGL_SAMPLES_ARB, ERROR_INVALID_DATA);
    wgl_attr_error(NULL, when, "no DC", 1, 0, WGL_DEPTH_BITS_ARB, ERROR_DC_NOT_FOUND);
    {   /* the attributes that ignore the plane are answered on any */
        static const int any[2] = { WGL_DRAW_TO_WINDOW_ARB, WGL_SWAP_METHOD_ARB };
        int v[2] = { -1, -1 };
        ri = wp.attribiv(dc, 1, 2, 2, any, v);
        check(ri && v[0] == 1 && v[1] == WGL_SWAP_UNDEFINED_ARB,
              "wgl:attribs %s: WGL_DRAW_TO_WINDOW_ARB and WGL_SWAP_METHOD_ARB on plane 2: %d %x", when, v[0], v[1]);
        check(wp.attribiv(dc, 1, 0, 0, NULL, NULL) && wp.attribfv(dc, 1, 0, 0, NULL, NULL),
              "wgl:attribs %s: no attribute asked", when);
    }
}

static void wgl_attribs(void)
{
    struct win x;
    HWND hwnd;
    HDC dc;
    if (wgl_procs()) return;
    if (!wp.attribiv || !wp.attribfv) {
        out("info wgl:attribs: WGL_ARB_pixel_format is not offered by this build");
        return;
    }
    /* no context current, a fresh window without a format (the dummy's are gone) */
    if (!(hwnd = make_window(32, 32)) || !(dc = GetDC(hwnd))) {
        check(0, "wgl:attribs: a window");
        return;
    }
    wgl_attribs_on(dc, "with no context");
    ReleaseDC(hwnd, dc);
    DestroyWindow(hwnd);
    pump();
    /* and on a window with a format and a context current */
    if (open_window(&x, 32, 32, 1, "wgl:attribs")) return;
    wgl_attribs_on(x.dc, "with a context");
    close_window(&x);
}

/* ---- wgl:choose: each answer judged by the extension's rules through the
 * attributes the formats answer, the order by Mesa's weights (P-D6) */

static int wgl_how(int a, int *weight)
{
    *weight = 0;
    switch (a) {
    case WGL_DRAW_TO_WINDOW_ARB: case WGL_DRAW_TO_BITMAP_ARB: case WGL_NEED_PALETTE_ARB: case WGL_NEED_SYSTEM_PALETTE_ARB:
    case WGL_SWAP_LAYER_BUFFERS_ARB: case WGL_SUPPORT_GDI_ARB: case WGL_SUPPORT_OPENGL_ARB: case WGL_DOUBLE_BUFFER_ARB:
    case WGL_STEREO_ARB:
        return 'b';                     /* exact, a boolean */
    case WGL_ACCELERATION_ARB: case WGL_SWAP_METHOD_ARB: case WGL_PIXEL_TYPE_ARB:
        return 'e';                     /* exact */
    case WGL_NUMBER_OVERLAYS_ARB: case WGL_NUMBER_UNDERLAYS_ARB: *weight = 4; return 'm';
    case WGL_COLOR_BITS_ARB: case WGL_RED_BITS_ARB: case WGL_GREEN_BITS_ARB: case WGL_BLUE_BITS_ARB: case WGL_ALPHA_BITS_ARB:
    case WGL_ACCUM_BITS_ARB: case WGL_ACCUM_RED_BITS_ARB: case WGL_ACCUM_GREEN_BITS_ARB: case WGL_ACCUM_BLUE_BITS_ARB:
    case WGL_ACCUM_ALPHA_BITS_ARB: case WGL_DEPTH_BITS_ARB: case WGL_STENCIL_BITS_ARB:
        *weight = 1;
        return 'm';                     /* at least; the excess a unit */
    case WGL_AUX_BUFFERS_ARB: case WGL_SAMPLE_BUFFERS_ARB: case WGL_SAMPLES_ARB: *weight = 2; return 'm';
    }
    return 0;                           /* ignored or unknown */
}

/* format i against a list: -1 not a match, else its cost */
static int wgl_cost(HDC dc, int i, const int *il)
{
    int cost = 0, w, have, how;
    for (; il && il[0]; il += 2) {
        if (!(how = wgl_how(il[0], &w))) continue;
        if (!wp.attribiv(dc, i, 0, 1, il, &have)) return -1;
        if (how == 'b' ? (have != 0) != (il[1] != 0) : how == 'e' ? have != il[1] : have < il[1]) return -1;
        if (how == 'm') cost += (have - il[1]) * w;
    }
    return cost;
}

/* a choice of up to `max` (no context current unless the caller made one):
 * the formats returned match and are in the order of their cost, a tie
 * by number; with max at least the count, every match is returned. The
 * float list, when given, is the integer one in floats (judged as it) */
static UINT wgl_choice(HDC dc, const char *what, const int *il, int with_floats, UINT max, int *got)
{
    FLOAT fl[64];
    UINT num = 99, k;
    int n = driver_formats(dc), i, ok = 1, prev = -1, prev_i = 0, matches = 0, cost;
    BOOL r;
    if (with_floats) {
        for (k = 0; il[2 * k] && k < 31; k++) fl[2 * k] = (FLOAT)il[2 * k], fl[2 * k + 1] = (FLOAT)il[2 * k + 1];
        fl[2 * k] = 0.0f, fl[2 * k + 1] = 0.0f;
    }
    for (k = 0; k < 16; k++) got[k] = 0;
    SetLastError(0);
    r = with_floats ? wp.choose(dc, NULL, fl, max, got, &num) : wp.choose(dc, il, NULL, max, got, &num);
    if (!r || num > max) {
        check(0, "wgl:choose: %s: %d, %u formats (error %lu)", what, r, num, GetLastError());
        return 0;
    }
    for (k = 0; k < num; k++) {
        cost = wgl_cost(dc, got[k], il);
        if (got[k] < 1 || got[k] > n || cost < 0 || cost < prev || (cost == prev && got[k] < prev_i)) ok = 0;
        prev = cost;
        prev_i = got[k];
    }
    for (i = 1; i <= n; i++) matches += wgl_cost(dc, i, il) >= 0;
    if ((int)max >= n && (int)num != matches) ok = 0;
    if ((int)max < n && (int)num != (matches < (int)max ? matches : (int)max)) ok = 0;
    check(ok, "wgl:choose: %s%s: %u of %d matches (max %u): %d %d %d %d ...", what, with_floats ? " (float list)" : "", num,
          matches, max, got[0], got[1], got[2], got[3]);
    return num;
}

static void wgl_choose(void)
{
    struct win x;
    HWND hwnd;
    HDC dc;
    int bpp = desktop_bpp(), n, got[16], count, samples, k, any_ms = 0;
    UINT num;
    if (wgl_procs()) return;
    if (!wp.choose || !wp.attribiv) {
        out("info wgl:choose: WGL_ARB_pixel_format is not offered by this build");
        return;
    }
    if (!(hwnd = make_window(32, 32)) || !(dc = GetDC(hwnd))) {
        check(0, "wgl:choose: a window");
        return;
    }
    n = driver_formats(dc);
    for (k = 4; k <= n; k++) any_ms |= wgl_samples(dc, k) > 0;
    out("info wgl:choose: %d driver formats at %d bpp, %s", n, bpp, any_ms ? "some with samples" : "none with samples");
    {   /* the plain requests: format 1 to 3 first */
        int game[] = { WGL_DRAW_TO_WINDOW_ARB, 1, WGL_SUPPORT_OPENGL_ARB, 1, WGL_DOUBLE_BUFFER_ARB, 1,
                       WGL_PIXEL_TYPE_ARB, WGL_TYPE_RGBA_ARB, WGL_COLOR_BITS_ARB, bpp, WGL_DEPTH_BITS_ARB, 24,
                       WGL_STENCIL_BITS_ARB, 8, 0, 0 };
        int d24s0[] = { WGL_DEPTH_BITS_ARB, 24, WGL_STENCIL_BITS_ARB, 0, WGL_ACCELERATION_ARB, WGL_FULL_ACCELERATION_ARB, 0 };
        int d16[] = { WGL_DEPTH_BITS_ARB, 16, WGL_SUPPORT_OPENGL_ARB, 1, 0 };
        int none[] = { 0 };
        num = wgl_choice(dc, "no attributes", none, 0, 64, got);
        check(num == (UINT)n && got[0] == 1 && got[1] == 2 && got[2] == 3, "wgl:choose: no attributes: every format, 1 2 3 first");
        num = wgl_choice(dc, "a game's request (depth 24, stencil 8)", game, 0, 64, got);
        check(num >= 1 && got[0] == 1, "wgl:choose: a game's request: format %d first", got[0]);
        wgl_choice(dc, "a game's request", game, 1, 64, got);
        num = wgl_choice(dc, "depth 24, no stencil", d24s0, 0, 64, got);
        {   /* 2 first; of the plain formats 2, then 1 (its twins with samples between: no attribute
             * of the list tells them from 2, so they tie with it and go by number, Mesa's order) */
            int plain[2] = { 0, 0 }, np = 0, k;
            for (k = 0; k < (int)num && k < 64 && np < 2; k++)
                if (got[k] <= 3) plain[np++] = got[k];
            check(num >= 2 && got[0] == 2 && plain[1] == 1, "wgl:choose: depth 24, no stencil: %d first, the plain ones %d %d",
                  got[0], plain[0], plain[1]);
        }
        num = wgl_choice(dc, "depth 16", d16, 0, 64, got);
        check(num >= 3 && got[0] == 3, "wgl:choose: depth 16: %d first", got[0]);
        wgl_choice(dc, "depth 16", d16, 1, 64, got);
        num = wgl_choice(dc, "at most one", d16, 0, 1, got);
        check(num == 1 && got[0] == 3, "wgl:choose: nMaxFormats 1: %u, %d", num, got[0]);
        BOOL r;
        DWORD err;
        num = 99;
        r = wp.choose(dc, d16, NULL, 0, got, &num);
        check(r && num == 0, "wgl:choose: nMaxFormats 0: %d, %u formats", r, num);
        SetLastError(0);
        num = 99;
        r = wp.choose(NULL, d16, NULL, 4, got, &num);
        err = GetLastError();
        check(!r && err == ERROR_DC_NOT_FOUND && num == 0, "wgl:choose: no DC: %d, error %lu, %u formats", r, err, num);
    }
    {   /* what no format has */
        static const int never[][2] = {
            { WGL_DRAW_TO_BITMAP_ARB, 1 }, { WGL_ACCELERATION_ARB, WGL_GENERIC_ACCELERATION_ARB },
            { WGL_ACCELERATION_ARB, WGL_NO_ACCELERATION_ARB }, { WGL_SUPPORT_GDI_ARB, 1 }, { WGL_STEREO_ARB, 1 },
            { WGL_PIXEL_TYPE_ARB, WGL_TYPE_COLORINDEX_ARB }, { WGL_SWAP_METHOD_ARB, WGL_SWAP_COPY_ARB },
            { WGL_SWAP_METHOD_ARB, WGL_SWAP_EXCHANGE_ARB }, { WGL_DOUBLE_BUFFER_ARB, 0 }, { WGL_ACCUM_BITS_ARB, 1 },
            { WGL_AUX_BUFFERS_ARB, 1 }, { WGL_NUMBER_OVERLAYS_ARB, 1 }, { WGL_COLOR_BITS_ARB, 33 },
            { WGL_DEPTH_BITS_ARB, 32 }, { WGL_STENCIL_BITS_ARB, 9 }, { WGL_SAMPLES_ARB, 9 },
        };
        unsigned bad = 0;
        for (k = 0; k < (int)(sizeof never / sizeof never[0]); k++) {
            int il[3];
            il[0] = never[k][0], il[1] = never[k][1], il[2] = 0;
            num = 99;
            if (!wp.choose(dc, il, NULL, 16, got, &num) || num != 0) {
                bad++;
                out("info wgl:choose: attribute %x = %d: %u formats", never[k][0], never[k][1], num);
            }
        }
        check(bad == 0, "wgl:choose: %u impossible requests give no format (%u did)", (unsigned)(sizeof never / sizeof never[0]),
              bad);
    }
    /* every sample count, and the sample buffers */
    for (samples = 0; samples <= 16; samples = samples ? samples * 2 : 1) {
        int il[] = { WGL_SAMPLES_ARB, samples, WGL_SUPPORT_OPENGL_ARB, 1, 0 };
        char what[40];
        wsprintfA(what, "samples %d", samples);
        num = wgl_choice(dc, what, il, 0, 64, got);
        if (samples == 0) check(num == (UINT)n && got[0] == 1, "wgl:choose: samples 0: the plain formats first (%d)", got[0]);
    }
    {
        int sb1[] = { WGL_SAMPLE_BUFFERS_ARB, 1, 0 };
        num = wgl_choice(dc, "sample buffers 1", sb1, 0, 64, got);
        check((num > 0) == any_ms, "wgl:choose: sample buffers 1: %u formats (%s with samples)", num, any_ms ? "some" : "none");
    }
    /* the Serious Engine's T-buffer request (WP0's reading 6a.5): the count
     * with format 0, unknown 3dfx attributes, no float list: a plain format */
    {
        static const int num_attr[1] = { WGL_NUMBER_PIXEL_FORMATS_ARB };
        int il[] = { WGL_DRAW_TO_WINDOW_ARB, 1, WGL_SUPPORT_OPENGL_ARB, 1, WGL_DOUBLE_BUFFER_ARB, 1,
                     WGL_PIXEL_TYPE_ARB, WGL_TYPE_RGBA_ARB, WGL_COLOR_BITS_ARB, bpp, WGL_DEPTH_BITS_ARB, 0,
                     0x2060, 1, 0x2061, 2, 0, 0 };
        int fmts[64];
        BOOL r;
        count = -1;
        r = wp.attribiv(dc, 0, 0, 1, num_attr, &count);
        check(r && count == n, "wgl:choose: Serious Engine: the count with format 0: %d", count);
        num = 99;
        if (count > 0 && count <= 64 && wp.choose(dc, il, NULL, (UINT)count, fmts, &num))
            check(num == (UINT)n && fmts[0] >= 1 && fmts[0] <= 3 && wgl_samples(dc, fmts[0]) == 0,
                  "wgl:choose: Serious Engine's T-buffer request: %u formats, the first %d (a plain one)", num, fmts[0]);
        else
            check(0, "wgl:choose: Serious Engine's T-buffer request (error %lu)", GetLastError());
    }
    /* Soldier of Fortune II (6a.3, 6a.4): no context current, nMaxFormats 2,
     * no WGL_SUPPORT_OPENGL_ARB, r_ext_multisample's raw value */
    {
        static const int ns[] = { 1, 2, 3, 4, 8, 16 };
        for (k = 0; k < (int)(sizeof ns / sizeof ns[0]); k++) {
            int il[] = { WGL_COLOR_BITS_ARB, bpp > 16 ? 24 : 16, WGL_ALPHA_BITS_ARB, bpp > 16 ? 8 : 0,
                         WGL_DEPTH_BITS_ARB, bpp > 16 ? 24 : 16, WGL_STENCIL_BITS_ARB, bpp > 16 ? 8 : 0,
                         WGL_SAMPLES_ARB, ns[k], WGL_DRAW_TO_WINDOW_ARB, 1, WGL_ACCELERATION_ARB, WGL_FULL_ACCELERATION_ARB,
                         WGL_DOUBLE_BUFFER_ARB, 1, WGL_SAMPLE_BUFFERS_ARB, 1, 0, 0 };
            char what[60];
            wsprintfA(what, "Soldier of Fortune II, r_ext_multisample %d", ns[k]);
            num = wgl_choice(dc, what, il, 0, 2, got);
            check(any_ms || num == 0, "wgl:choose: %s: no format without formats with samples (%u)", what, num);
            if (num) check(wgl_samples(dc, got[0]) >= ns[k], "wgl:choose: %s: format %d has %d samples", what, got[0],
                           wgl_samples(dc, got[0]));
        }
    }
    ReleaseDC(hwnd, dc);
    DestroyWindow(hwnd);
    pump();
    /* NeHe lesson 46 (6a.1, 6a.2): with its window's context current, nMaxFormats 1 */
    if (open_window(&x, 32, 32, 1, "wgl:choose NeHe 46")) return;
    for (samples = 4; samples >= 2; samples -= 2) {
        int il[] = { WGL_DRAW_TO_WINDOW_ARB, 1, WGL_SUPPORT_OPENGL_ARB, 1, WGL_ACCELERATION_ARB, WGL_FULL_ACCELERATION_ARB,
                     WGL_COLOR_BITS_ARB, 24, WGL_ALPHA_BITS_ARB, 8, WGL_DEPTH_BITS_ARB, 16, WGL_STENCIL_BITS_ARB, 0,
                     WGL_DOUBLE_BUFFER_ARB, 1, WGL_SAMPLE_BUFFERS_ARB, 1, WGL_SAMPLES_ARB, samples, 0, 0 };
        FLOAT fl[2] = { 0.0f, 0.0f };
        char what[60];
        wsprintfA(what, "NeHe 46, %d samples", samples);
        wgl_choice(x.dc, what, il, 0, 1, got);
        BOOL r;
        num = 99;
        got[0] = 0;
        r = wp.choose(x.dc, il, fl, 1, got, &num);
        check(r && (any_ms && bpp == 32 ? num == 1 && wgl_samples(x.dc, got[0]) == samples : num == 0),
              "wgl:choose: %s with its float list {0, 0}: %u, format %d", what, num, got[0]);
    }
    close_window(&x);
}

/* the dummy-window flow (P-D4): the pointers from a context that is gone,
 * the format chosen on a second window, set there, a context, a frame */
static void wgl_flow(void)
{
    struct win x;
    int bpp = desktop_bpp(), f[4];
    UINT num = 0;
    GLint sb = -1, sm = -1;
    if (wgl_procs()) return;
    if (!wp.choose) {
        out("info wgl:flow: WGL_ARB_pixel_format is not offered by this build");
        return;
    }
    ZeroMemory(&x, sizeof x);
    if (!(x.hwnd = make_window(64, 48)) || !(x.dc = GetDC(x.hwnd))) {
        check(0, "wgl:flow: the second window");
        close_window(&x);
        return;
    }
    {
        int il[] = { WGL_DRAW_TO_WINDOW_ARB, 1, WGL_SUPPORT_OPENGL_ARB, 1, WGL_DOUBLE_BUFFER_ARB, 1,
                     WGL_PIXEL_TYPE_ARB, WGL_TYPE_RGBA_ARB, WGL_COLOR_BITS_ARB, bpp > 16 ? 24 : 16, WGL_DEPTH_BITS_ARB, 16,
                     WGL_ACCELERATION_ARB, WGL_FULL_ACCELERATION_ARB, 0, 0 };
        f[0] = 0;
        if (!wp.choose(x.dc, il, NULL, 4, f, &num) || num < 1) {
            check(0, "wgl:flow: wglChoosePixelFormatARB with no context current: %u formats (error %lu)", num, GetLastError());
            close_window(&x);
            return;
        }
    }
    ZeroMemory(&x.d, sizeof x.d);
    if (!DescribePixelFormat(x.dc, f[0], sizeof x.d, &x.d) || !SetPixelFormat(x.dc, f[0], &x.d) ||
        !(x.rc = p_wglCreateContext(x.dc)) || !p_wglMakeCurrent(x.dc, x.rc) || gls_bind(&x.e, proc, NULL)) {
        check(0, "wgl:flow: format %d set, a context on it (error %lu)", f[0], GetLastError());
        close_window(&x);
        return;
    }
    x.pf = f[0];
    pump();
    x.e.gl.GetIntegerv(GL_SAMPLE_BUFFERS, &sb);
    x.e.gl.GetIntegerv(GL_SAMPLES, &sm);
    check(GetPixelFormat(x.dc) == f[0] && sb == (wgl_samples(x.dc, f[0]) > 0) && sm == wgl_samples(x.dc, f[0]),
          "wgl:flow: format %d chosen with no context current and set on a second window; GetPixelFormat %d, "
          "GL_SAMPLE_BUFFERS %d, GL_SAMPLES %d", f[0], GetPixelFormat(x.dc), sb, sm);
    show(&x, 40, 200, 90);
    want_px(&x, "wgl:flow: the frame", 32, 24, 40, 200, 90);
    want_px(&x, "wgl:flow: the frame", 2, 2, 40, 200, 90);
    close_window(&x);
}

/* every format the build offers, set on a fresh window with a context:
 * GL_SAMPLE_BUFFERS and GL_SAMPLES as its attributes say (formats 4 to 12,
 * the tab's forced FSAA beside them: the plan's WP2) */
static void wgl_set(void)
{
    HWND hwnd;
    HDC dc;
    int n, i;
    if (wgl_procs()) return;
    if (!(hwnd = make_window(32, 32)) || !(dc = GetDC(hwnd))) {
        check(0, "wgl:set: a window");
        return;
    }
    n = driver_formats(dc);
    ReleaseDC(hwnd, dc);
    DestroyWindow(hwnd);
    pump();
    for (i = 1; i <= n; i++) {
        struct win x;
        GLint sb = -1, sm = -1;
        int samples;
        char what[40];
        wsprintfA(what, "wgl:set format %d", i);
        if (open_window(&x, 32, 32, i, what)) continue;
        samples = wgl_samples(x.dc, i);
        x.e.gl.GetIntegerv(GL_SAMPLE_BUFFERS, &sb);
        x.e.gl.GetIntegerv(GL_SAMPLES, &sm);
        check(sb == (samples > 0) && sm == samples, "wgl:set: format %d (%d samples%s): GL_SAMPLE_BUFFERS %d, GL_SAMPLES %d", i,
              samples, wp.attribiv ? "" : ", WGL_ARB_pixel_format not offered", sb, sm);
        close_window(&x);
    }
    /* the tab's FSAA at 8x beside them (P-D3): a format with samples keeps
     * its own, a plain one is forced below GL; a 2x window's edges show 2 */
    if (n > 3) {
        static const char *const only[2] = { "msaa/buffers", "msaa/wins" };
        struct nv50_settings saved, st, got;
        DWORD e;
        if ((e = vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &saved, sizeof saved)) != 0) {
            check(0, "wgl:set: SETTINGS_GET (error %lu)", e);
            return;
        }
        st = saved;
        st.fsaa = 8;
        if ((e = vxd_io(NV50_IOCTL_SETTINGS_SET, &st, sizeof st, &got, sizeof got)) != 0 || got.fsaa != 8) {
            check(0, "wgl:set: SETTINGS_SET fsaa 8 (error %lu)", e);
            return;
        }
        Sleep(300);                     /* the driver reads the settings at most every 250 ms */
        scene_fsaa = 8;
        for (i = 1; i <= n; i++) {
            struct win x;
            GLint sb = -1, sm = -1;
            int samples;
            char what[48];
            wsprintfA(what, "wgl:set format %d, tab 8x", i);
            if (open_window(&x, 64, 48, i, what)) continue;
            samples = wgl_samples(x.dc, i);
            x.e.gl.GetIntegerv(GL_SAMPLE_BUFFERS, &sb);
            x.e.gl.GetIntegerv(GL_SAMPLES, &sm);
            check(sb == (samples > 0) && sm == samples,
                  "wgl:set: format %d (%d samples) beside the tab's 8x: GL_SAMPLE_BUFFERS %d, GL_SAMPLES %d", i, samples, sb, sm);
            if (i == 4 || i == 1) {     /* the 2x format, and a plain one forced to 8x: their edges */
                x.e.config = i == 4 ? "64x48 format 4 (2x) beside the tab's 8x" : "64x48 format 1 under the tab's 8x";
                gls_run(&x.e, only, 2);
                checks += x.e.checks;
                fails += x.e.fails;
            }
            close_window(&x);
        }
        scene_fsaa = (int)saved.fsaa;
        e = vxd_io(NV50_IOCTL_SETTINGS_SET, &saved, sizeof saved, &got, sizeof got);
        check(e == 0 && got.fsaa == saved.fsaa, "wgl:set: the settings are back (fsaa %lu; error %lu)", (DWORD)got.fsaa, e);
    }
}

/* TaaVariant (HKLM\Software\W98NV50\nv50) as nv50gl.dll reads it at load */
static int taa_variant_reg(void)
{
    HKEY k;
    DWORD v = 0, type = 0, n = sizeof v;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\W98NV50\\nv50", 0, KEY_READ, &k) != ERROR_SUCCESS) return 0;
    if (RegQueryValueExA(k, "TaaVariant", NULL, &type, (BYTE *)&v, &n) != ERROR_SUCCESS || type != REG_DWORD) v = 0;
    RegCloseKey(k);
    return (int)v;
}

static void msaa_formats(DWORD n, const char *const *only, unsigned nonly);

/* transparency antialiasing (docs/history/plans/transparency-aa-plan.md TA3): the
 * tab's switch on at each forced level, then on the msaa:4 windows with
 * nothing forced; the models take it; put back */
static void taa_forced(const char *const *only, unsigned nonly)
{
    static const DWORD levels[3] = { 2, 4, 8 };
    static const char *const tg[5] = { "taa", "basic", "attrib", "pixel", "depth" };
    struct nv50_settings saved, s, got;
    DWORD e, i;
    if (!nonly) {
        only = tg;
        nonly = 5;
    }
    if ((e = vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &saved, sizeof saved)) != 0) {
        check(0, "taa:forced: SETTINGS_GET (error %lu)", e);
        return;
    }
    scene_taa_variant = taa_variant_reg();
    for (i = 0; i < 4; i++) {
        s = saved;
        s.fsaa = i < 3 ? levels[i] : 0;
        s.flags |= NV50_FLAG_TAA;
        if ((e = vxd_io(NV50_IOCTL_SETTINGS_SET, &s, sizeof s, &got, sizeof got)) != 0 || got.fsaa != s.fsaa ||
            !(got.flags & NV50_FLAG_TAA)) {
            check(0, "taa:forced: SETTINGS_SET fsaa %lu with the switch on (error %lu)", (DWORD)s.fsaa, e);
            continue;
        }
        Sleep(300);                     /* the ICD reads the settings at most every 250 ms */
        scene_fsaa = (int)s.fsaa;
        scene_taa = 1;
        out("info taa:forced: the tab's switch on, fsaa %lu, TaaVariant %d", (DWORD)s.fsaa, scene_taa_variant);
        if (i < 3) {
            run_scenes(64, 48, 1, only, nonly);
            run_scenes(67, 53, 1, only, nonly);
            run_scenes(67, 53, 3, only, nonly);
        } else {
            msaa_formats(4, only, nonly);
        }
    }
    scene_fsaa = (int)saved.fsaa;
    scene_taa = (saved.flags & NV50_FLAG_TAA) != 0;
    e = vxd_io(NV50_IOCTL_SETTINGS_SET, &saved, sizeof saved, &got, sizeof got);
    check(e == 0 && got.fsaa == saved.fsaa && got.flags == saved.flags, "taa:forced: the settings are back (fsaa %lu, flags "
          "%lx; error %lu)", (DWORD)got.fsaa, (DWORD)got.flags, e);
}

/* ------------------------------------------------------------ msaa:N */

/* the scene groups on the three windows of gl-gpu's configurations, on the
 * twins of formats 1, 1 and 3 with N samples (P-D1's order: 3 + 3 log2 N) */
static void msaa_formats(DWORD n, const char *const *only, unsigned nonly)
{
    HWND hwnd;
    HDC dc;
    int count, k = n == 2 ? 3 : n == 4 ? 6 : n == 8 ? 9 : 0;
    if (!k) {
        check(0, "msaa:%lu: 2, 4 or 8 samples", n);
        return;
    }
    if (!(hwnd = make_window(32, 32)) || !(dc = GetDC(hwnd))) {
        check(0, "msaa:%lu: a window", n);
        return;
    }
    count = driver_formats(dc);
    ReleaseDC(hwnd, dc);
    DestroyWindow(hwnd);
    pump();
    if (count < 3 + k) {
        out("info msaa:%lu: not offered (%d driver formats: the build has no formats with samples)", n, count);
        return;
    }
    run_scenes(64, 48, 1 + k, only, nonly);
    run_scenes(67, 53, 1 + k, only, nonly);
    run_scenes(67, 53, 3 + k, only, nonly);
}

static void wgl(const char *only)
{
    if (!only || streq(only, "strings")) wgl_strings();
    if (!only || streq(only, "attribs")) wgl_attribs();
    if (!only || streq(only, "choose")) wgl_choose();
    if (!only || streq(only, "flow")) wgl_flow();
    if (!only || streq(only, "set")) wgl_set();
}

/* ------------------------------------------------------------ dxtspeed */

/* a 256x256 RGBA image of smooth gradients with noise and a few hard
 * edges, alpha a ramp with steps (seed: another image) */
static void dxt_image(GLubyte *img, unsigned seed)
{
    unsigned x, y, s = seed * 2654435761u + 7u;
    for (y = 0; y < 256; y++)
        for (x = 0; x < 256; x++) {
            GLubyte *p = img + (y * 256 + x) * 4;
            unsigned n;
            s = s * 1103515245u + 12345u;
            n = (s >> 16) & 31u;
            p[0] = (GLubyte)((x + n + seed * 40) & 255);
            p[1] = (GLubyte)((y / 2 + 64 + n) & 255);
            p[2] = (GLubyte)(((x ^ y) & 32 ? 200 : 40) + (n >> 1));
            p[3] = (GLubyte)((x / 32) * 36);
        }
}

/* the mean time of `reps` uploads of `what` (glFinish before and after), in us */
static DWORD dxt_time(struct win *x, GLint internal, int chain, int reps, const GLubyte *img, GLubyte *half)
{
    const struct gls_gl *g = &x->e.gl;
    LONGLONG t0;
    int r, l;
    g->Finish();
    t0 = now_us();
    for (r = 0; r < reps; r++) {
        g->TexImage2D(GL_TEXTURE_2D, 0, internal, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        for (l = 1; chain && l <= 8; l++)       /* the games' own smaller levels: here every other texel */
            g->TexImage2D(GL_TEXTURE_2D, l, internal, 256 >> l, 256 >> l, 0, GL_RGBA, GL_UNSIGNED_BYTE, half);
    }
    g->Finish();
    return (DWORD)((now_us() - t0) / reps);
}

static void dxtspeed(void)
{
    static const struct { GLint f; const char *name; } fm[5] = {
        { 0x83f0, "RGB DXT1" }, { 0x83f1, "RGBA DXT1" }, { 0x83f2, "DXT3" }, { 0x83f3, "DXT5" }, { GL_RGBA8, "GL_RGBA8" },
    };
    struct win x;
    GLubyte *img, *half;
    GLuint name = 77;
    int i;
    if (open_window(&x, 32, 32, 1, "dxtspeed")) return;
    img = (GLubyte *)HeapAlloc(GetProcessHeap(), 0, 256 * 256 * 4 * 2);
    if (!img) {
        check(0, "dxtspeed: memory");
        close_window(&x);
        return;
    }
    half = img + 256 * 256 * 4;
    dxt_image(img, 1);
    dxt_image(half, 2);
    x.e.gl.BindTexture(GL_TEXTURE_2D, name);
    x.e.gl.TexImage2D(GL_TEXTURE_2D, 0, 0x83f0, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    if (x.e.gl.GetError() != GL_NO_ERROR) {
        out("info dxtspeed: not offered: GL_EXT_texture_compression_s3tc");
    } else {
        for (i = 0; i < 5; i++) {
            DWORD one = dxt_time(&x, fm[i].f, 0, 8, img, half), chain = dxt_time(&x, fm[i].f, 1, 4, img, half);
            /* 256 KiB of RGBA an image, 341.3 KiB a chain to 1x1 */
            out("info dxtspeed: %s: a 256x256 image in %lu us (%lu.%lu MB/s of RGBA), a chain to 1x1 in %lu us",
                fm[i].name, one, one ? 262144UL / one : 0UL, one ? (2621440UL / one) % 10UL : 0UL, chain);
        }
        check(x.e.gl.GetError() == GL_NO_ERROR, "dxtspeed: no GL error");
    }
    x.e.gl.DeleteTextures(1, &name);
    HeapFree(GetProcessHeap(), 0, img);
    close_window(&x);
}

/* ------------------------------------------------------------ texspeed */

static unsigned long long ts_us(void *ctx)
{
    (void)ctx;
    return (unsigned long long)now_us();
}

/* the speed of texture uploads (gl/tests/scenes_texspeed.c, the code
 * build/gl-gpu texspeed runs on the card from Linux) */
static void texspeed(void)
{
    struct win x;
    unsigned char *img;
    DWORD i;
    if (open_window(&x, 64, 48, 1, "texspeed")) return;
    if (!(img = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, 2048 * 2048 * 4))) {
        check(0, "texspeed: memory");
        close_window(&x);
        return;
    }
    for (i = 0; i < 2048u * 2048u * 4u; i++) img[i] = (unsigned char)((i * 2654435761u) >> 24 ^ (i >> 12));
    gls_texspeed(&x.e, img, ts_us, NULL);
    check(x.e.gl.GetError() == GL_NO_ERROR, "texspeed: no GL error");
    HeapFree(GetProcessHeap(), 0, img);
    close_window(&x);
}

/* ------------------------------------------------------------ palspeed */

/* Palette animation (docs/history/plans/paletted.md section 6, d3dtest palanim's
 * counterpart): 64 GL_COLOR_INDEX8_EXT textures of 256x256, the same 16
 * drawn each frame (a million texels) in a 256x256 window, 300 frames
 * timed after a first one that makes the copies, each frame ended by a
 * one-pixel glReadPixels. Three ways, a context each (the ICD logs the
 * conversions per context when it goes: 16 chains unchanged, 4816 with a
 * change every frame, none of the 48 textures not drawn): the tables
 * unchanged, the shared table changed every frame
 * (GL_SHARED_TEXTURE_PALETTE_EXT, as Quake 2), each drawn texture's own
 * table changed every frame. Twice, back to back. */
static void pal_table(GLubyte *t, DWORD shift)
{
    DWORD i;
    for (i = 0; i < 256; i++) {
        DWORD j = (i + shift) & 255;
        t[i * 4 + 0] = (GLubyte)j;
        t[i * 4 + 1] = (GLubyte)(255 - j);
        t[i * 4 + 2] = (GLubyte)(j * 7);
        t[i * 4 + 3] = 255;
    }
}

static int near8(int a, int b, int tol)
{
    return a - b <= tol && b - a <= tol;
}

static void palspeed(void)
{
    static const char *const way[3] = { "the tables unchanged", "the shared table changed every frame",
                                        "each drawn texture's table changed every frame" };
    struct win x;
    GLubyte *idx, tbl[256 * 4], px[4];
    GLuint tex[64];
    DWORD run, k, fr, i, y;
    LONGLONG t0 = 0, t1;
    long us[2][3];
    if (!(idx = (GLubyte *)HeapAlloc(GetProcessHeap(), 0, 256 * 256))) {
        check(0, "palspeed: memory");
        return;
    }
    for (y = 0; y < 256; y++)
        for (i = 0; i < 256; i++) idx[y * 256 + i] = (GLubyte)((i >> 3) + (y >> 3) * 3);   /* 8x8 blocks */
    for (run = 0; run < 2; run++)
        for (k = 0; k < 3; k++) {
            us[run][k] = -1;
            if (open_window(&x, 256, 256, 1, "palspeed")) goto out;
            if (!x.e.gl.ColorTableEXT) {
                out("info palspeed: not offered: GL_EXT_paletted_texture (PalTextures 0?)");
                close_window(&x);
                goto out;
            }
            x.e.gl.Viewport(0, 0, 256, 256);
            x.e.gl.MatrixMode(GL_PROJECTION);
            x.e.gl.LoadIdentity();
            x.e.gl.Ortho(0.0, 256.0, 0.0, 256.0, -1.0, 1.0);
            x.e.gl.MatrixMode(GL_MODELVIEW);
            x.e.gl.LoadIdentity();
            x.e.gl.Disable(GL_DITHER);
            x.e.gl.Enable(GL_TEXTURE_2D);
            x.e.gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
            pal_table(tbl, 0);
            x.e.gl.ColorTableEXT(GL_SHARED_TEXTURE_PALETTE_EXT, GL_RGBA, 256, GL_RGBA, GL_UNSIGNED_BYTE, tbl);
            if (k == 1) x.e.gl.Enable(GL_SHARED_TEXTURE_PALETTE_EXT);
            x.e.gl.GenTextures(64, tex);
            for (i = 0; i < 64; i++) {
                x.e.gl.BindTexture(GL_TEXTURE_2D, tex[i]);
                x.e.gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                x.e.gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                x.e.gl.ColorTableEXT(GL_TEXTURE_2D, GL_RGBA, 256, GL_RGBA, GL_UNSIGNED_BYTE, tbl);
                x.e.gl.TexImage2D(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 256, 256, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, idx);
            }
            check(x.e.gl.GetError() == GL_NO_ERROR, "palspeed run %lu: 64 textures of 256x256 made (%s)", run + 1, way[k]);
            for (fr = 0; fr < 301; fr++) {
                if (fr == 1) t0 = now_us();     /* the first frame makes the copies */
                if (k == 1) {
                    pal_table(tbl, fr);
                    x.e.gl.ColorTableEXT(GL_SHARED_TEXTURE_PALETTE_EXT, GL_RGBA, 256, GL_RGBA, GL_UNSIGNED_BYTE, tbl);
                }
                if (k == 2) pal_table(tbl, fr);
                for (i = 0; i < 16; i++) {
                    float l = (float)(i % 4) * 64.0f, b = (float)(i / 4) * 64.0f;
                    x.e.gl.BindTexture(GL_TEXTURE_2D, tex[i]);
                    if (k == 2) x.e.gl.ColorTableEXT(GL_TEXTURE_2D, GL_RGBA, 256, GL_RGBA, GL_UNSIGNED_BYTE, tbl);
                    x.e.gl.Begin(GL_QUADS);
                    x.e.gl.TexCoord2f(0.0f, 0.0f);
                    x.e.gl.Vertex2f(l, b);
                    x.e.gl.TexCoord2f(1.0f, 0.0f);
                    x.e.gl.Vertex2f(l + 64.0f, b);
                    x.e.gl.TexCoord2f(1.0f, 1.0f);
                    x.e.gl.Vertex2f(l + 64.0f, b + 64.0f);
                    x.e.gl.TexCoord2f(0.0f, 1.0f);
                    x.e.gl.Vertex2f(l, b + 64.0f);
                    x.e.gl.End();
                }
                x.e.gl.ReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
            }
            t1 = now_us();
            us[run][k] = (long)((t1 - t0) / 300);
            /* the last frame: pixel (0, 0) shows texel (2, 2), index 0, through the last table (within a
             * 5-bit step at 16 bpp) */
            {
                int tol = desktop_bpp() < 24 ? 8 : 0;
                check(near8(px[0], tbl[0], tol) && near8(px[1], tbl[1], tol) && near8(px[2], tbl[2], tol),
                      "palspeed run %lu: %s: the last frame drawn with the last table: %02x%02x%02x, expected "
                      "%02x%02x%02x", run + 1, way[k], px[0], px[1], px[2], tbl[0], tbl[1], tbl[2]);
            }
            check(x.e.gl.GetError() == GL_NO_ERROR, "palspeed run %lu: %s: no GL error", run + 1, way[k]);
            x.e.gl.DeleteTextures(64, tex);
            close_window(&x);
        }
    for (run = 0; run < 2; run++)
        for (k = 1; k < 3; k++) {
            long d = us[run][k] - us[run][0];
            out("info palspeed run %lu: %ld.%03ld ms a frame with %s, %ld.%03ld ms with %s: %s%ld.%03ld ms for 16 "
                "textures of 256x256 (bound 4 ms)", run + 1, us[run][0] / 1000, us[run][0] % 1000, way[0],
                us[run][k] / 1000, us[run][k] % 1000, way[k], d < 0 ? "-" : "+", (d < 0 ? -d : d) / 1000,
                (d < 0 ? -d : d) % 1000);
            check(d <= 4000, "palspeed run %lu: %s costs at most 4 ms a frame", run + 1, way[k]);
        }
out:
    HeapFree(GetProcessHeap(), 0, idx);
}

/* the speed of read-backs (gl/tests/scenes_readspeed.c, the code
 * build/gl-gpu readspeed runs on the card from Linux) */
static void readspeed(void)
{
    struct win x;
    unsigned char *buf;
    if (open_window(&x, 512, 512, 1, "readspeed")) return;
    if (!(buf = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, 512 * 512 * 4))) {
        check(0, "readspeed: memory");
        close_window(&x);
        return;
    }
    gls_readspeed(&x.e, buf, ts_us, NULL);
    check(x.e.gl.GetError() == GL_NO_ERROR, "readspeed: no GL error");
    HeapFree(GetProcessHeap(), 0, buf);
    close_window(&x);
}

static void copy(void)
{
    struct win a, b;
    GLfloat f[4];
    GLint v[1];
    GLubyte px[4];
    BOOL r;
    if (!p_wglCopyContext) {
        check(0, "copy: OPENGL32.DLL's wglCopyContext");
        return;
    }
    if (open_window(&a, 32, 32, 1, "copy a")) return;
    if (open_window(&b, 32, 32, 1, "copy b")) {
        close_window(&a);
        return;
    }
    p_wglMakeCurrent(a.dc, a.rc);
    a.e.gl.ClearColor(0.0f, 0.0f, 1.0f, 1.0f);         /* GL_COLOR_BUFFER_BIT */
    a.e.gl.Color4ub(255, 0, 0, 255);                    /* GL_CURRENT_BIT */
    a.e.gl.Enable(GL_CULL_FACE);                        /* GL_ENABLE_BIT (and GL_POLYGON_BIT) */
    a.e.gl.CullFace(GL_FRONT);                          /* GL_POLYGON_BIT: not copied first */
    a.e.gl.DepthFunc(GL_GREATER);                       /* GL_DEPTH_BUFFER_BIT: not copied first */
    a.e.gl.LineWidth(3.0f);                             /* GL_LINE_BIT: not copied first */
    a.e.gl.BindTexture(GL_TEXTURE_2D, 5);               /* GL_TEXTURE_BIT: by name */
    a.e.gl.Finish();
    r = p_wglCopyContext(a.rc, b.rc, GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT | GL_ENABLE_BIT | GL_TEXTURE_BIT);
    check(r, "copy: wglCopyContext(a, b, COLOR | CURRENT | ENABLE | TEXTURE) (error %lu)", r ? 0 : GetLastError());
    p_wglMakeCurrent(b.dc, b.rc);
    b.e.gl.GetFloatv(GL_COLOR_CLEAR_VALUE, f);
    check(fnear(f[0], 0) && fnear(f[1], 0) && fnear(f[2], 1) && fnear(f[3], 1), "copy: the clear colour copied: %d %d %d %d (/1000)",
          (int)(f[0] * 1000), (int)(f[1] * 1000), (int)(f[2] * 1000), (int)(f[3] * 1000));
    b.e.gl.GetFloatv(GL_CURRENT_COLOR, f);
    check(fnear(f[0], 1) && fnear(f[1], 0) && fnear(f[2], 0) && fnear(f[3], 1), "copy: the current colour copied: %d %d %d %d (/1000)",
          (int)(f[0] * 1000), (int)(f[1] * 1000), (int)(f[2] * 1000), (int)(f[3] * 1000));
    check(b.e.gl.IsEnabled(GL_CULL_FACE), "copy: GL_CULL_FACE's enable copied");
    v[0] = 0;
    b.e.gl.GetIntegerv(GL_CULL_FACE_MODE, v);
    check(v[0] == GL_BACK, "copy: the cull face mode (GL_POLYGON_BIT) not copied: %x", v[0]);
    v[0] = 0;
    b.e.gl.GetIntegerv(GL_DEPTH_FUNC, v);
    check(v[0] == GL_LESS, "copy: the depth function (GL_DEPTH_BUFFER_BIT) not copied: %x", v[0]);
    b.e.gl.GetFloatv(GL_LINE_WIDTH, f);
    check(fnear(f[0], 1), "copy: the line width (GL_LINE_BIT) not copied: %d/1000", (int)(f[0] * 1000));
    v[0] = 0;
    b.e.gl.GetIntegerv(GL_TEXTURE_BINDING_2D, v);
    check(v[0] == 5, "copy: the texture binding copied by name: %d", v[0]);
    /* the picture: the copied clear colour, then a rectangle in the copied current colour */
    b.e.gl.Disable(GL_DITHER);
    b.e.gl.Disable(GL_TEXTURE_2D);
    b.e.gl.Clear(GL_COLOR_BUFFER_BIT);
    px[0] = px[1] = px[2] = px[3] = 0;
    b.e.gl.ReadPixels(16, 16, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    check(rgb_is(px, 0, 0, 255), "copy: the second context clears to the copied colour: %02x%02x%02x", px[0], px[1], px[2]);
    b.e.gl.Disable(GL_CULL_FACE);
    b.e.gl.Rectf(-1.0f, -1.0f, 1.0f, 1.0f);
    b.e.gl.ReadPixels(16, 16, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    check(rgb_is(px, 255, 0, 0), "copy: the second context draws in the copied colour: %02x%02x%02x", px[0], px[1], px[2]);
    p_wglMakeCurrent(a.dc, a.rc);
    r = p_wglCopyContext(a.rc, b.rc, GL_ALL_ATTRIB_BITS);
    check(r, "copy: wglCopyContext(a, b, GL_ALL_ATTRIB_BITS) (error %lu)", r ? 0 : GetLastError());
    p_wglMakeCurrent(b.dc, b.rc);
    v[0] = 0;
    b.e.gl.GetIntegerv(GL_DEPTH_FUNC, v);
    check(v[0] == GL_GREATER, "copy: all groups: the depth function copied: %x", v[0]);
    v[0] = 0;
    b.e.gl.GetIntegerv(GL_CULL_FACE_MODE, v);
    check(v[0] == GL_FRONT, "copy: all groups: the cull face mode copied: %x", v[0]);
    check(b.e.gl.IsEnabled(GL_CULL_FACE), "copy: all groups: GL_CULL_FACE on again");
    b.e.gl.GetFloatv(GL_LINE_WIDTH, f);
    check(fnear(f[0], 3), "copy: all groups: the line width copied: %d/1000", (int)(f[0] * 1000));
    check(b.e.gl.GetError() == GL_NO_ERROR, "copy: no GL error in the second context");
    p_wglMakeCurrent(a.dc, a.rc);
    check(a.e.gl.GetError() == GL_NO_ERROR, "copy: no GL error in the first context");
    close_window(&b);
    close_window(&a);
}

/* ------------------------------------------------------------ font */

/* wglUseFontBitmapsA and wglUseFontOutlinesA (OPENGL32.DLL builds display
 * lists through the ICD's entries). Each picture is drawn twice, by the
 * driver and by the system's software renderer on a generic pixel format,
 * with the same font, lists and calls, and the two are compared as masks
 * of lit pixels (exact for bitmaps; for the polygons a tolerance at the
 * edges, where the rasterisers may differ; the lines' pixels each within
 * a pixel of the other's, as a line on a pixel edge may go to either
 * side, and their counts within a third). The TrueType bitmaps are also
 * judged against GDI's glyph bitmaps (GetGlyphOutline GGO_BITMAP placed as
 * glBitmap would place them: the origin at -gmptGlyphOrigin.x,
 * gmBlackBoxY - gmptGlyphOrigin.y, the advance gmCellIncX).
 * glPassThrough(1) around each call marks a traced driver's log (a no-op
 * in GL_RENDER). */

#define FW 128
#define FH 64
#define FBASE 1000
#define FTEXT "nv50 Legacy, gl!"
#define FDIGITS "0123456789"
#define OTEXT "nv50 GL"

enum { F_BITMAP_TT, F_BITMAP_SYS, F_POLYGONS, F_LINES, F_EXTRUDED, F_N };
static const char *const f_name[F_N] = { "bitmaps (Arial)", "bitmaps (System)", "outlines (polygons)", "outlines (lines)",
                                         "outlines (polygons, extruded)" };
static GLubyte f_px[2][F_N][FW * FH * 4];
static BOOL f_ok[2][F_N];
static GLYPHMETRICSFLOAT f_gmf[96];
static BOOL (WINAPI *p_wglUseFontBitmapsA)(HDC, DWORD, DWORD, DWORD);
static BOOL (WINAPI *p_wglUseFontOutlinesA)(HDC, DWORD, DWORD, DWORD, FLOAT, FLOAT, int, LPGLYPHMETRICSFLOAT);

static HFONT f_arial(void)
{
    return CreateFontA(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, ANSI_CHARSET, OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS,
                       NONANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, "Arial");
}

static int lit(const GLubyte *p)
{
    return p[0] > 127 || p[1] > 127 || p[2] > 127;
}

static unsigned lit_count(const GLubyte *img)
{
    unsigned i, n = 0;
    for (i = 0; i < FW * FH; i++) n += (unsigned)lit(img + 4 * i);
    return n;
}

/* pixel i of a is lit and no pixel of b within one pixel is (a line
 * exactly on a pixel edge may go to either side: rasterisers differ) */
static int lonely(const GLubyte *a, const GLubyte *b, unsigned i)
{
    int x = (int)(i % FW), y = (int)(i / FW), dx, dy;
    if (!lit(a + 4 * i)) return 0;
    for (dy = -1; dy <= 1; dy++)
        for (dx = -1; dx <= 1; dx++)
            if (x + dx >= 0 && x + dx < FW && y + dy >= 0 && y + dy < FH && lit(b + 4 * ((y + dy) * FW + x + dx))) return 0;
    return 1;
}

/* one picture of kind k in x's context, read back into o; who: 0 the driver, 1 generic */
static void f_draw(struct win *x, HFONT tt, int k, GLubyte *o, int who)
{
    const struct gls_gl *g = &x->e.gl;
    GLenum err;
    BOOL r;
    HGDIOBJ old = SelectObject(x->dc, k == F_BITMAP_SYS ? GetStockObject(SYSTEM_FONT) : (HGDIOBJ)tt);
    g->PassThrough(1.0f);
    if (k == F_BITMAP_TT || k == F_BITMAP_SYS)
        r = p_wglUseFontBitmapsA(x->dc, 32, 96, FBASE);
    else
        r = p_wglUseFontOutlinesA(x->dc, 32, 96, FBASE, 0.0f, k == F_EXTRUDED ? 0.2f : 0.0f,
                                  k == F_LINES ? WGL_FONT_LINES : WGL_FONT_POLYGONS, f_gmf);
    g->PassThrough(1.0f);
    SelectObject(x->dc, old);
    err = g->GetError();
    f_ok[who][k] = r;
    if (who == 0) {
        check(r, "font: %s: wglUseFont%s (error %lu)", f_name[k], k < F_POLYGONS ? "BitmapsA" : "OutlinesA", r ? 0 : GetLastError());
        check(err == GL_NO_ERROR, "font: %s: no GL error after the lists are made: %x", f_name[k], err);
        check(!r || g->IsList(FBASE + 'A' - 32), "font: %s: the list of 'A' exists", f_name[k]);
        if (r && k >= F_POLYGONS)
            check(f_gmf['A' - 32].gmfCellIncX > 0.3f && f_gmf['A' - 32].gmfCellIncX < 1.5f,
                  "font: %s: 'A' advances %d/1000 em", f_name[k], (int)(f_gmf['A' - 32].gmfCellIncX * 1000));
    } else if (!r || err != GL_NO_ERROR) {
        out("info font: %s: the generic renderer's wglUseFont call %d, GL error %x", f_name[k], r, err);
    }
    g->Disable(GL_DITHER);
    g->Disable(GL_DEPTH_TEST);
    g->Disable(GL_LIGHTING);
    g->Disable(GL_CULL_FACE);
    g->Disable(GL_TEXTURE_2D);
    g->ShadeModel(GL_FLAT);
    g->ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, FW, 0.0, FH, -1.0, 1.0);
    g->MatrixMode(GL_MODELVIEW);
    g->LoadIdentity();
    g->Color4ub(255, 255, 255, 255);
    g->ListBase(FBASE - 32);
    g->PassThrough(1.0f);
    if (k < F_POLYGONS) {
        g->RasterPos2f(4.25f, 40.25f);
        g->CallLists(sizeof FTEXT - 1, GL_UNSIGNED_BYTE, FTEXT);
        g->RasterPos2f(4.25f, 12.25f);
        g->CallLists(sizeof FDIGITS - 1, GL_UNSIGNED_BYTE, FDIGITS);
    } else {
        g->Translatef(4.0f, 20.0f, 0.0f);
        g->Scalef(26.0f, 26.0f, 0.04f);         /* the extrusion's depth stays inside the volume */
        g->CallLists(sizeof OTEXT - 1, GL_UNSIGNED_BYTE, OTEXT);
    }
    g->PassThrough(1.0f);
    g->Finish();
    ZeroMemory(o, FW * FH * 4);
    g->ReadPixels(0, 0, FW, FH, GL_RGBA, GL_UNSIGNED_BYTE, o);
    err = g->GetError();
    if (who == 0) check(err == GL_NO_ERROR, "font: %s: no GL error after the text is drawn: %x", f_name[k], err);
    g->ListBase(0);
    g->DeleteLists(FBASE, 96);
    g->LoadIdentity();
}

/* the TrueType bitmap text as GDI's glyph bitmaps place it: the pixels
 * that differ from img; *model_lit the model's lit pixels */
static unsigned f_gdi_model(HDC dc, HFONT tt, const GLubyte *img, unsigned *model_lit)
{
    static BYTE m[FW * FH];
    static BYTE buf[4096];
    static const char *const text[2] = { FTEXT, FDIGITS };
    static const int ry[2] = { 40, 12 };
    MAT2 id;
    HGDIOBJ old = SelectObject(dc, tt);
    unsigned bad = 0, i, t;
    ZeroMemory(&id, sizeof id);
    id.eM11.value = 1;
    id.eM22.value = 1;
    ZeroMemory(m, sizeof m);
    for (t = 0; t < 2; t++) {
        int px = 4, py = ry[t];
        const char *c;
        for (c = text[t]; *c; c++) {
            GLYPHMETRICS gm;
            DWORD n = GetGlyphOutlineA(dc, (UINT)(BYTE)*c, GGO_BITMAP, &gm, sizeof buf, buf, &id);
            if (n != GDI_ERROR && n) {
                int pitch = (int)((gm.gmBlackBoxX + 31) / 32 * 4), r, col;
                for (r = 0; r < (int)gm.gmBlackBoxY; r++)
                    for (col = 0; col < (int)gm.gmBlackBoxX; col++) {
                        int x = px + gm.gmptGlyphOrigin.x + col, y = py + gm.gmptGlyphOrigin.y - 1 - r;
                        if ((buf[r * pitch + col / 8] >> (7 - col % 8)) & 1 && x >= 0 && x < FW && y >= 0 && y < FH)
                            m[y * FW + x] = 1;
                    }
            }
            if (n != GDI_ERROR) px += gm.gmCellIncX;
        }
    }
    SelectObject(dc, old);
    *model_lit = 0;
    for (i = 0; i < FW * FH; i++) {
        *model_lit += m[i];
        bad += m[i] != (BYTE)lit(img + 4 * i);
    }
    return bad;
}

/* a generic (software) double-buffered RGBA window format at the desktop's depth; 0: none */
static int generic_format(HDC dc)
{
    PIXELFORMATDESCRIPTOR d;
    int i, n = DescribePixelFormat(dc, 1, sizeof d, &d), bpp = desktop_bpp();
    for (i = 1; i <= n; i++) {
        if (!DescribePixelFormat(dc, i, sizeof d, &d)) continue;
        if ((d.dwFlags & (PFD_GENERIC_FORMAT | PFD_GENERIC_ACCELERATED)) == PFD_GENERIC_FORMAT &&
            (d.dwFlags & (PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER)) ==
                (PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER) &&
            d.iPixelType == PFD_TYPE_RGBA && d.cColorBits == bpp)
            return i;
    }
    return 0;
}

static void font(void)
{
    struct win x;
    HFONT tt;
    TEXTMETRICA tm;
    HWND hw;
    HDC dc;
    int gpf, k;
    p_wglUseFontBitmapsA = (void *)GetProcAddress(ogl, "wglUseFontBitmapsA");
    p_wglUseFontOutlinesA = (void *)GetProcAddress(ogl, "wglUseFontOutlinesA");
    if (!p_wglUseFontBitmapsA || !p_wglUseFontOutlinesA) {
        check(0, "font: OPENGL32.DLL's wglUseFontBitmapsA and wglUseFontOutlinesA");
        return;
    }
    if (!(tt = f_arial())) {
        check(0, "font: CreateFont(Arial) (error %lu)", GetLastError());
        return;
    }
    /* the driver's pictures */
    if (open_window(&x, FW, FH, 1, "font")) {
        DeleteObject(tt);
        return;
    }
    {
        HGDIOBJ old = SelectObject(x.dc, tt);
        GetTextMetricsA(x.dc, &tm);
        SelectObject(x.dc, old);
        out("info font: Arial at %ld pixels (ascent %ld, descent %ld), %s", tm.tmHeight, tm.tmAscent, tm.tmDescent,
            (tm.tmPitchAndFamily & TMPF_TRUETYPE) ? "TrueType" : "not TrueType");
    }
    for (k = 0; k < F_N; k++) f_draw(&x, tt, k, f_px[0][k], 0);
    {
        unsigned ml, bad = f_gdi_model(x.dc, tt, f_px[0][F_BITMAP_TT], &ml);
        check(f_ok[0][F_BITMAP_TT] && ml > 50 && bad == 0, "font: %s: the driver's text against GDI's glyph bitmaps: %u lit "
              "pixels, the model %u, %u differ", f_name[F_BITMAP_TT], lit_count(f_px[0][F_BITMAP_TT]), ml, bad);
    }
    close_window(&x);
    /* the system's software renderer, the same calls */
    if (!(hw = make_window(FW, FH)) || !(dc = GetDC(hw))) {
        check(0, "font: a window for the generic format");
        DeleteObject(tt);
        return;
    }
    gpf = generic_format(dc);
    ReleaseDC(hw, dc);
    DestroyWindow(hw);
    pump();
    if (!gpf) {
        check(0, "font: no generic %d-bpp double-buffered window format", desktop_bpp());
        DeleteObject(tt);
        return;
    }
    if (open_window(&x, FW, FH, gpf, "font generic")) {
        DeleteObject(tt);
        return;
    }
    out("info font: the reference is format %d, renderer \"%s\"", gpf, (const char *)x.e.gl.GetString(GL_RENDERER));
    for (k = 0; k < F_N; k++) f_draw(&x, tt, k, f_px[1][k], 1);
    {
        unsigned ml, bad = f_gdi_model(x.dc, tt, f_px[1][F_BITMAP_TT], &ml);
        out("info font: %s: the generic renderer's text against GDI's glyph bitmaps: %u lit pixels, the model %u, %u differ",
            f_name[F_BITMAP_TT], lit_count(f_px[1][F_BITMAP_TT]), ml, bad);
    }
    close_window(&x);
    DeleteObject(tt);
    /* the driver against the reference */
    for (k = 0; k < F_N; k++) {
        unsigned i, bad = 0, n0 = lit_count(f_px[0][k]), n1 = lit_count(f_px[1][k]), allow;
        int x0 = FW, y0 = FH, x1 = -1, y1 = -1, ok;
        for (i = 0; i < FW * FH; i++)
            if (k == F_LINES ? lonely(f_px[0][k], f_px[1][k], i) || lonely(f_px[1][k], f_px[0][k], i)
                             : lit(f_px[0][k] + 4 * i) != lit(f_px[1][k] + 4 * i)) {
                int px = (int)(i % FW), py = (int)(i / FW);
                bad++;
                if (px < x0) x0 = px;
                if (px > x1) x1 = px;
                if (py < y0) y0 = py;
                if (py > y1) y1 = py;
            }
        if (!f_ok[1][k]) {
            check(!f_ok[0][k] || n0 > 30, "font: %s: the generic renderer made no lists; the driver's picture has %u lit pixels",
                  f_name[k], n0);
            continue;
        }
        allow = k < F_POLYGONS ? 0 : n1 / 10 + 8;
        ok = f_ok[0][k] && n0 > 30 && bad <= allow && (k != F_LINES || (n0 * 4 >= n1 * 3 && n0 * 3 <= n1 * 4));
        check(ok, "font: %s: the driver's picture against the generic renderer's: %u and %u lit pixels, %u %s (allowed %u; "
              "in x %d..%d, y %d..%d)", f_name[k], n0, n1, bad, k == F_LINES ? "without a neighbour in the other" : "differ",
              allow, x0, x1, y0, y1);
        if (ok) continue;
        /* the pictures where they differ, top row first: # both, d the driver only, g the generic renderer only */
        for (i = (unsigned)y1 + 1; x1 >= 0 && i-- > (unsigned)y0;) {
            char row[FW + 1];
            int c;
            for (c = x0; c <= x1; c++) {
                int a = lit(f_px[0][k] + 4 * (i * FW + (unsigned)c)), b = lit(f_px[1][k] + 4 * (i * FW + (unsigned)c));
                row[c - x0] = a && b ? '#' : a ? 'd' : b ? 'g' : '.';
            }
            row[x1 - x0 + 1] = 0;
            out("info font: %s: y %2u %s", f_name[k], i, row);
        }
    }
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
    const char *swap_only = NULL, *wgl_only = NULL;
    unsigned argc = 0, nscenes = 0, i;
    int want_pf = 0, want_swap = 0, want_share = 0, want_generic = 0, want_crash = 0, child = 0, all, bpp, mode = 0, others = 0;
    int want_copy = 0, want_font = 0, want_getproc = 0, want_dxtspeed = 0, want_texspeed = 0, want_readspeed = 0, want_palspeed = 0, want_wgl = 0, want_scenes = 0;
    int want_aniso_forced = 0, want_fsaa_forced = 0, want_taa_forced = 0;
    DWORD fsaa_level = 0, msaa_level = 0;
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
        else if (is(argv[i], "swap")) { want_swap = 1; scenes[nscenes++] = "swap"; }
        else if (argv[i][0] == 's' && argv[i][1] == 'w' && argv[i][2] == 'a' && argv[i][3] == 'p' && argv[i][4] == ':') {
            want_swap = 1;
            swap_only = argv[i] + 5;
        }
        else if (is(argv[i], "wgl")) want_wgl = 1;
        else if (argv[i][0] == 'w' && argv[i][1] == 'g' && argv[i][2] == 'l' && argv[i][3] == ':') {
            want_wgl = 1;
            wgl_only = argv[i] + 4;
        }
        else if (is(argv[i], "share")) want_share = 1;
        else if (is(argv[i], "copy")) want_copy = 1;
        else if (is(argv[i], "font")) want_font = 1;
        else if (is(argv[i], "getproc")) want_getproc = 1;
        else if (is(argv[i], "dxtspeed")) want_dxtspeed = 1;
        else if (is(argv[i], "texspeed")) want_texspeed = 1;
        else if (is(argv[i], "readspeed")) want_readspeed = 1;
        else if (is(argv[i], "palspeed")) want_palspeed = 1;
        else if (is(argv[i], "scenes")) want_scenes = 1;
        else if (is(argv[i], "generic")) want_generic = 1;
        else if (is(argv[i], "crash")) want_crash = 1;
        else if (is(argv[i], "crash-child")) child = 1;
        else if (is(argv[i], "crash-child-begin")) child = 2;
        else if (is(argv[i], "aniso:forced")) want_aniso_forced = 1;
        else if (is(argv[i], "fsaa:forced")) want_fsaa_forced = 1;
        else if (is(argv[i], "taa:forced")) want_taa_forced = 1;
        else if (argv[i][0] == 'f' && argv[i][1] == 's' && argv[i][2] == 'a' && argv[i][3] == 'a' && argv[i][4] == ':') {
            want_fsaa_forced = 1;
            fsaa_level = number(argv[i] + 5);
        }
        else if (argv[i][0] == 'm' && argv[i][1] == 's' && argv[i][2] == 'a' && argv[i][3] == 'a' && argv[i][4] == ':')
            msaa_level = number(argv[i] + 5);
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
    p_wglCopyContext = (void *)GetProcAddress(ogl, "wglCopyContext");
    p_glDrawBuffer = (void *)GetProcAddress(ogl, "glDrawBuffer");
    p_glFlush = (void *)GetProcAddress(ogl, "glFlush");
    if (!p_wglCreateContext || !p_wglMakeCurrent || !p_wglDeleteContext || !p_glDrawBuffer || !p_glFlush) {
        check(0, "OPENGL32.DLL's wglCreateContext, wglMakeCurrent, wglDeleteContext, glDrawBuffer, glFlush");
        goto done;
    }
    if (child) crash_child(child == 2);
    if (want_generic) {
        generic();
        goto done;
    }
    {   /* the tab's anisotropy as found: the aniso models take it (G10) */
        struct nv50_settings st;
        if (!vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &st, sizeof st)) scene_aniso = (int)st.aniso;
        if (scene_aniso) out("info the driver forces anisotropy %d (the tab): the aniso scenes take it", scene_aniso);
        if (!vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &st, sizeof st)) scene_fsaa = (int)st.fsaa;
        if (scene_fsaa) out("info the driver forces FSAA %dx (the tab): the models cover each sample", scene_fsaa);
        if (!vxd_io(NV50_IOCTL_SETTINGS_GET, NULL, 0, &st, sizeof st)) scene_taa = (st.flags & NV50_FLAG_TAA) != 0;
        scene_taa_variant = taa_variant_reg();
        if (scene_taa) out("info the driver's transparency antialiasing is on (the tab; TaaVariant %d): the models take it",
                           scene_taa_variant);
    }
    if (all || nscenes || want_scenes) {
        /* gl-gpu's three configurations; the colour format is the desktop's */
        run_scenes(64, 48, 1, scenes, nscenes);
        run_scenes(67, 53, 1, scenes, nscenes);
        run_scenes(67, 53, 3, scenes, nscenes);
    }
    if (all || want_pf) pf();
    if (all || want_swap) swap(swap_only);
    if (all || want_share) share();
    if (all || want_copy) copy();
    if (all || want_font) font();
    if (all || want_getproc) getproc();
    if (all || want_wgl) wgl(wgl_only);
    if (want_dxtspeed) dxtspeed();
    if (want_texspeed) texspeed();
    if (want_readspeed) readspeed();
    if (want_palspeed) palspeed();
    if (want_crash) crash();
    if (want_aniso_forced) aniso_forced();
    if (want_fsaa_forced) fsaa_forced(fsaa_level, scenes, nscenes);
    if (msaa_level) msaa_formats(msaa_level, scenes, nscenes);
    if (want_taa_forced) taa_forced(scenes, nscenes);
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
