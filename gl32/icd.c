/*
 * icd.c - nv50gl.dll's face to Windows 98's OPENGL32.DLL: the Drv*
 * exports of an installable client driver, the pixel formats, the windows
 * with their drawables, and the swap (docs/plans/opengl-plan.md 2.1, 4.6,
 * 4.7, section 6; what OPENGL32.DLL really does: docs/ddi/runtime.md 15a).
 *
 * How it is reached. OPENGL32.DLL (NT 4's 4.0.1381.4 on Windows 98 SE)
 * asks nv50.drv for the driver's name (OPENGL_GETINFO, drv16/control.c),
 * finds this DLL under OpenGLDrivers in the registry, loads it and takes
 * DrvValidateVersion, DrvSetCallbackProcs and the sixteen exports below
 * by name. It refuses the DLL without DrvCreateContext or
 * DrvCreateLayerContext, DrvDeleteContext, DrvSetContext,
 * DrvReleaseContext, DrvDescribePixelFormat, DrvSetPixelFormat,
 * DrvSwapBuffers and DrvValidateVersion. GDI's ChoosePixelFormat,
 * DescribePixelFormat, SetPixelFormat and SwapBuffers arrive here through
 * OPENGL32's wgl* functions; the gl* functions go through the table
 * DrvSetContext returns.
 *
 * Pixel formats (section 6): three, only on a 16- or 32-bpp desktop, all
 * DRAW_TO_WINDOW | SUPPORT_OPENGL | DOUBLEBUFFER in the desktop's colour
 * format; the descriptors differ in depth and stencil bits, the buffers
 * are the same. None when the switch GlOff is set, the VxD is missing or
 * too old, or the desktop has another depth: OPENGL32.DLL then serves
 * the DC with its software renderer.
 *
 * Windows and drawables. A window that got one of our formats is
 * remembered by its handle; its drawable (back buffer, depth/stencil) is
 * made at the first DrvSetContext on it, in the client area's size, and
 * follows that size at DrvSetContext and after each swap. The process's
 * GL (gl_drv_open: the channel and the fixed buffers) comes up with the
 * first context and goes with the last.
 *
 * The swap (G2: the whole client rectangle, no clipping to the visible
 * region, no vsync): SCREEN_GET, and only while the display is Windows'
 * and has the drawable's format a 2D-engine copy of the back buffer to
 * the client area's place on the desktop; at most two frames ahead.
 *
 * One GL thread at a time (G2): the current context is process-wide in
 * gl/; a DrvSetContext from a second thread while another thread's
 * context is current is refused and logged.
 *
 * Texture names are shared between contexts by DrvShareLists (G5).
 *
 * Every export logs its arguments, its answer, the thread and whether
 * the Win16 lock is held (the first calls of each, then at powers of
 * two; GlLog = 1: all), and runs inside a frame that logs a fault before
 * Windows handles it (4.8).
 */
#include "gl32.h"
#include "gen/gl_entries.h"

#define ICD_DRIVER_VERSION 1            /* drv16/nv50drv.h NV50_GL_DRIVER_VERSION: OPENGL_GETINFO's answer */
#define MAX_CTX 64
#define MAX_WIN 32
#define N_PF 3

static HINSTANCE self;
static CRITICAL_SECTION cs;
static DWORD sw_off, sw_log, sw_clamp; /* HKLM\Software\nvlegacy\nv50: GlOff, GlLog, GlClampSpec */

struct icd_win {
    HWND hwnd;                          /* NULL: free */
    int pf;                             /* 1..N_PF */
    struct gl_drawable *dr;
    u32 w, h, color;
    u32 seq[2];                         /* the fences of the last two swaps */
    DWORD dropped;                      /* frames not copied, logged at powers of two */
};
struct icd_ctx {
    struct gl_context *gl;              /* NULL: free */
    struct icd_win *win;
};
static struct icd_win wins[MAX_WIN];
static struct icd_ctx ctxs[MAX_CTX];
static struct icd_ctx *current;
static DWORD current_thread;
static u32 n_ctx;
static int gl_up;

static struct {
    int count;
    gl_proc entry[GL_E_COUNT];
} proc_table;

static const struct { BYTE depth, stencil; } pfs[N_PF] = { { 24, 8 }, { 24, 0 }, { 16, 0 } };

/* ------------------------------------------------------------ the log, the frame */

enum {
    E_VALIDATE, E_CALLBACKS, E_DESCRIBE, E_SETPF, E_CREATE, E_CREATELAYER, E_DELETE, E_SET, E_RELEASE, E_COPY,
    E_SHARE, E_GETPROC, E_SWAP, E_SWAPLAYER, E_DESCLAYER, E_SETLAYERPAL, E_GETLAYERPAL, E_REALIZELAYERPAL, E_N
};
static DWORD calls[E_N];

struct icd_frame {
    struct icd_frame *prev;             /* the registration record at fs:[0] */
    void *handler;
    const char *name;
    DWORD w16;
    int say;
};

/* A fault inside an export: logged first (rule 7), then passed on to the
 * application's own handling; nothing is answered or unwound here. */
static int __cdecl icd_fault(EXCEPTION_RECORD *rec, struct icd_frame *f, CONTEXT *c, void *disp)
{
    (void)disp;
    if (rec->ExceptionFlags & 6) {      /* an unwind through the frame: a handler above took it */
        LeaveCriticalSection(&cs);
        return 1;
    }
    if ((rec->ExceptionCode & 0xF0000000u) != 0xC0000000u) return 1;
    glv_log("FAULT in %s: code %08lx at %08lx (nv50gl+%lx), address %08lx; eax %08lx ebx %08lx ecx %08lx edx %08lx "
            "esi %08lx edi %08lx ebp %08lx esp %08lx; pid %lx thread %lx; passed on",
            f->name, rec->ExceptionCode, (DWORD)rec->ExceptionAddress,
            (DWORD)rec->ExceptionAddress - (DWORD)self,
            rec->NumberParameters >= 2 ? (DWORD)rec->ExceptionInformation[1] : 0, c->Eax, c->Ebx, c->Ecx, c->Edx,
            c->Esi, c->Edi, c->Ebp, c->Esp, GetCurrentProcessId(), GetCurrentThreadId());
    return 1;                           /* ExceptionContinueSearch */
}

static void frame_in(struct icd_frame *f, int e, const char *name)
{
    DWORD n;
    f->name = name;
    f->handler = (void *)icd_fault;
    f->w16 = glv_win16();
    __asm__ volatile("movl %%fs:0, %%eax; movl %%eax, (%0); movl %0, %%fs:0" : : "r"(f) : "eax", "memory");
    EnterCriticalSection(&cs);
    n = ++calls[e];
    f->say = sw_log || n <= 4 || !(n & (n - 1));
}

static void frame_out(struct icd_frame *f)
{
    LeaveCriticalSection(&cs);
    __asm__ volatile("movl (%0), %%eax; movl %%eax, %%fs:0" : : "r"(f) : "eax", "memory");
}

#define ENTER(e, name) struct icd_frame fr; frame_in(&fr, e, name)
#define LEAVE() frame_out(&fr)
/* the call's line: "DrvX(...) -> ...", then which call, thread, lock */
#define SAY(e, ...) do { if (fr.say) said(&fr, e, __VA_ARGS__); } while (0)

static void said(const struct icd_frame *f, int e, const char *fmt, ...)
{
    char text[400];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(text, fmt, ap);
    va_end(ap);
    glv_log("%s%s [call %lu, thread %lx, Win16 lock %lu]", f->name, text, calls[e], GetCurrentThreadId(), f->w16);
}

static DWORD reg_dword(const char *name)
{
    HKEY k;
    DWORD v = 0, type = 0, size = sizeof v;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\nvlegacy\\nv50", 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return 0;
    if (RegQueryValueExA(k, name, NULL, &type, (BYTE *)&v, &size) != ERROR_SUCCESS || type != REG_DWORD) v = 0;
    RegCloseKey(k);
    return v;
}

/* ------------------------------------------------------------ pixel formats */

/* how many formats this desktop gets, and its colour format */
static int pf_count(u32 *color)
{
    static DWORD why_logged;
    struct nv50_screen s;
    DWORD why = 0;
    if (color) *color = 0;
    if (sw_off) why = 1;
    else if (glv_open()) why = 2;
    else if (glv_screen(&s) || !s.width) why = 3;
    else if (s.bpp != 16 && s.bpp != 32) why = 4;
    if (why) {
        if (why != 2 && why_logged != why) {
            why_logged = why;
            glv_log("no pixel formats: %s", why == 1 ? "the switch GlOff is set" :
                                            why == 3 ? "the VxD does not know the desktop (SCREEN_GET)" :
                                                       "the desktop is not 16 or 32 bpp");
        }
        return 0;
    }
    why_logged = 0;
    if (color) *color = s.bpp == 32 ? GL_DRV_COLOR_BGRA8 : GL_DRV_COLOR_B5G6R5;
    return N_PF;
}

static void pf_fill(PIXELFORMATDESCRIPTOR *p, int i, u32 color)
{
    ZeroMemory(p, sizeof *p);
    p->nSize = sizeof *p;
    p->nVersion = 1;
    p->dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    p->iPixelType = PFD_TYPE_RGBA;
    if (color == GL_DRV_COLOR_BGRA8) {
        p->cColorBits = 32;
        p->cRedBits = 8;   p->cRedShift = 16;
        p->cGreenBits = 8; p->cGreenShift = 8;
        p->cBlueBits = 8;  p->cBlueShift = 0;
        p->cAlphaBits = 8; p->cAlphaShift = 24;
    } else {
        p->cColorBits = 16;
        p->cRedBits = 5;   p->cRedShift = 11;
        p->cGreenBits = 6; p->cGreenShift = 5;
        p->cBlueBits = 5;  p->cBlueShift = 0;
    }
    p->cDepthBits = pfs[i - 1].depth;
    p->cStencilBits = pfs[i - 1].stencil;
    p->iLayerType = PFD_MAIN_PLANE;
}

/* ------------------------------------------------------------ windows */

static struct icd_win *win_find(HWND hwnd)
{
    int i;
    if (hwnd)
        for (i = 0; i < MAX_WIN; i++)
            if (wins[i].hwnd == hwnd) return &wins[i];
    return NULL;
}

static void win_drop(struct icd_win *w)
{
    int i;
    for (i = 0; i < MAX_CTX; i++)
        if (ctxs[i].gl && ctxs[i].win == w) ctxs[i].win = NULL;
    if (w->dr) {
        if (current && current->win == NULL && gl_drv_current() == current->gl) {
            gl_drv_make_current(NULL, NULL);
            current = NULL;
        }
        gl_drv_drawable_destroy(w->dr);
    }
    ZeroMemory(w, sizeof *w);
}

/* windows that are gone give their drawables back */
static void win_reap(void)
{
    int i;
    for (i = 0; i < MAX_WIN; i++)
        if (wins[i].hwnd && !IsWindow(wins[i].hwnd)) win_drop(&wins[i]);
}

static void client_size(HWND hwnd, u32 *w, u32 *h)
{
    RECT r;
    r.right = r.bottom = 0;
    GetClientRect(hwnd, &r);
    *w = r.right > 0 ? (u32)r.right : 1;         /* a minimised window: one pixel */
    *h = r.bottom > 0 ? (u32)r.bottom : 1;
}

/* the window's drawable in the client area's size; 0, or non-zero */
static int win_drawable(struct icd_win *w)
{
    struct gl_drawable_desc d;
    u32 cw, ch;
    client_size(w->hwnd, &cw, &ch);
    if (w->dr) {
        if (cw == w->w && ch == w->h) return 0;
        if (gl_drv_drawable_resize(w->dr, cw, ch)) return 1;
        glv_log("window %lx: drawable %lux%lu -> %lux%lu", (DWORD)w->hwnd, (DWORD)w->w, (DWORD)w->h, (DWORD)cw, (DWORD)ch);
        w->w = cw;
        w->h = ch;
        return 0;
    }
    if (!pf_count(&w->color)) return 1;
    d.width = cw;
    d.height = ch;
    d.color = w->color;
    d.depth_bits = pfs[w->pf - 1].depth;
    d.stencil_bits = pfs[w->pf - 1].stencil;
    if (!(w->dr = gl_drv_drawable_create(&d))) return 1;
    w->w = cw;
    w->h = ch;
    w->seq[0] = w->seq[1] = 0;
    glv_log("window %lx: drawable %lux%lu, format %d (%s, depth %u, stencil %u)", (DWORD)w->hwnd, (DWORD)cw, (DWORD)ch,
            w->pf, w->color == GL_DRV_COLOR_BGRA8 ? "A8R8G8B8" : "R5G6B5", pfs[w->pf - 1].depth, pfs[w->pf - 1].stencil);
    return 0;
}

/* ------------------------------------------------------------ the process's GL */

static int gl_start(void)
{
    struct gl_os os;
    if (gl_up) return 0;
    if (sw_off || glv_open()) return 1;
    glv_os(&os);
    os.options = sw_clamp ? GL_OPT_CLAMP_SPEC : 0;
    if (gl_drv_open(&os)) return 1;
    gl_up = 1;
    return 0;
}

static void gl_stop(void)
{
    int i;
    if (!gl_up) return;
    if (gl_drv_current()) gl_drv_make_current(NULL, NULL);
    current = NULL;
    for (i = 0; i < MAX_CTX; i++)
        if (ctxs[i].gl) {
            gl_drv_context_destroy(ctxs[i].gl);
            ZeroMemory(&ctxs[i], sizeof ctxs[i]);
        }
    n_ctx = 0;
    for (i = 0; i < MAX_WIN; i++)
        if (wins[i].dr) {
            gl_drv_drawable_destroy(wins[i].dr);
            wins[i].dr = NULL;
        }
    gl_drv_close();
    gl_up = 0;
}

static struct icd_ctx *ctx_of(DHGLRC h)
{
    DWORD i = (DWORD)h - 1;
    return i < MAX_CTX && ctxs[i].gl ? &ctxs[i] : NULL;
}

static DHGLRC ctx_new(HDC hdc)
{
    HWND hwnd = WindowFromDC(hdc);
    int i;
    win_reap();
    if (!win_find(hwnd)) {
        glv_log("a context for DC %lx (window %lx), which has none of our pixel formats: refused", (DWORD)hdc, (DWORD)hwnd);
        return 0;
    }
    for (i = 0; i < MAX_CTX && ctxs[i].gl; i++) ;
    if (i == MAX_CTX) {
        glv_log("more than %d contexts: refused", MAX_CTX);
        return 0;
    }
    if (gl_start()) return 0;
    if (!(ctxs[i].gl = gl_drv_context_create())) {
        if (!n_ctx) gl_stop();
        return 0;
    }
    ctxs[i].win = NULL;
    n_ctx++;
    return (DHGLRC)(i + 1);
}

/* ------------------------------------------------------------ the exports */

BOOL APIENTRY DrvValidateVersion(ULONG version)
{
    BOOL r;
    ENTER(E_VALIDATE, "DrvValidateVersion");
    r = version == ICD_DRIVER_VERSION;
    SAY(E_VALIDATE, "(%lu) -> %d", version, r);
    LEAVE();
    return r;
}

VOID APIENTRY DrvSetCallbackProcs(INT count, PROC *procs)
{
    ENTER(E_CALLBACKS, "DrvSetCallbackProcs");
    SAY(E_CALLBACKS, "(%d, %08lx: %08lx %08lx %08lx)", count, (DWORD)procs, count > 0 ? (DWORD)procs[0] : 0,
        count > 1 ? (DWORD)procs[1] : 0, count > 2 ? (DWORD)procs[2] : 0);
    LEAVE();
}

LONG APIENTRY DrvDescribePixelFormat(HDC hdc, INT i, ULONG size, PIXELFORMATDESCRIPTOR *pfd)
{
    u32 color;
    LONG n;
    ENTER(E_DESCRIBE, "DrvDescribePixelFormat");
    n = pf_count(&color);
    if (pfd && n) {
        if (i < 1 || i > n || size < sizeof *pfd) n = 0;
        else pf_fill(pfd, i, color);
    }
    SAY(E_DESCRIBE, "(dc %lx, %d, %lu, %08lx) -> %ld", (DWORD)hdc, i, size, (DWORD)pfd, n);
    LEAVE();
    return n;
}

BOOL APIENTRY DrvSetPixelFormat(HDC hdc, LONG i)
{
    HWND hwnd;
    struct icd_win *w;
    BOOL r = FALSE;
    int k;
    ENTER(E_SETPF, "DrvSetPixelFormat");
    hwnd = WindowFromDC(hdc);
    win_reap();
    if (hwnd && i >= 1 && i <= pf_count(NULL)) {
        if ((w = win_find(hwnd)) != NULL) {
            r = w->pf == i;             /* a window's format is set once */
        } else {
            for (k = 0; k < MAX_WIN && wins[k].hwnd; k++) ;
            if (k < MAX_WIN) {
                wins[k].hwnd = hwnd;
                wins[k].pf = (int)i;
                r = TRUE;
            } else {
                glv_log("more than %d windows with a pixel format: refused", MAX_WIN);
            }
        }
    }
    SAY(E_SETPF, "(dc %lx, %ld) window %lx -> %d", (DWORD)hdc, i, (DWORD)hwnd, r);
    LEAVE();
    return r;
}

DHGLRC APIENTRY DrvCreateContext(HDC hdc)
{
    DHGLRC h;
    ENTER(E_CREATE, "DrvCreateContext");
    h = ctx_new(hdc);
    SAY(E_CREATE, "(dc %lx) -> %lu", (DWORD)hdc, (DWORD)h);
    LEAVE();
    return h;
}

/* OPENGL32.DLL calls this one for wglCreateContext too when it is
 * exported (layer 0: the main plane); there are no overlay planes */
DHGLRC APIENTRY DrvCreateLayerContext(HDC hdc, INT layer)
{
    DHGLRC h;
    ENTER(E_CREATELAYER, "DrvCreateLayerContext");
    h = layer == 0 ? ctx_new(hdc) : 0;
    SAY(E_CREATELAYER, "(dc %lx, %d) -> %lu", (DWORD)hdc, layer, (DWORD)h);
    LEAVE();
    return h;
}

BOOL APIENTRY DrvDeleteContext(DHGLRC h)
{
    struct icd_ctx *c;
    BOOL r = FALSE;
    ENTER(E_DELETE, "DrvDeleteContext");
    if ((c = ctx_of(h)) != NULL) {
        if (current == c) {
            gl_drv_make_current(NULL, NULL);
            current = NULL;
        }
        gl_drv_context_destroy(c->gl);
        ZeroMemory(c, sizeof *c);
        if (--n_ctx == 0) gl_stop();    /* the last one: the drawables and the channel go */
        else win_reap();
        r = TRUE;
    }
    SAY(E_DELETE, "(%lu) -> %d", (DWORD)h, r);
    LEAVE();
    return r;
}

PGLCLTPROCTABLE APIENTRY DrvSetContext(HDC hdc, DHGLRC h, PFN_SETPROCTABLE setproctable)
{
    struct icd_ctx *c;
    struct icd_win *w = NULL;
    HWND hwnd;
    PGLCLTPROCTABLE r = NULL;
    DWORD tid = GetCurrentThreadId();
    ENTER(E_SET, "DrvSetContext");
    hwnd = WindowFromDC(hdc);
    if (!(c = ctx_of(h)) || !(w = win_find(hwnd))) {
        glv_log("DrvSetContext: context %lu or window %lx (DC %lx) unknown", (DWORD)h, (DWORD)hwnd, (DWORD)hdc);
    } else if (current && current != c && current_thread != tid) {
        glv_log("DrvSetContext: thread %lx while thread %lx has a context current: one GL thread at a time, refused",
                tid, current_thread);
    } else if (!win_drawable(w) && !gl_drv_make_current(c->gl, w->dr)) {
        c->win = w;
        current = c;
        current_thread = tid;
        if (!proc_table.count) {
            u32 n, k;
            const gl_proc *t = gl_drv_table(&n);
            for (k = 0; k < n && k < GL_E_COUNT; k++) proc_table.entry[k] = t[k];
            proc_table.count = (int)n;
        }
        r = (PGLCLTPROCTABLE)&proc_table;
    }
    SAY(E_SET, "(dc %lx, %lu, %08lx) window %lx %lux%lu -> %08lx", (DWORD)hdc, (DWORD)h, (DWORD)setproctable,
        (DWORD)hwnd, w ? (DWORD)w->w : 0, w ? (DWORD)w->h : 0, (DWORD)r);
    LEAVE();
    return r;
}

BOOL APIENTRY DrvReleaseContext(DHGLRC h)
{
    struct icd_ctx *c;
    BOOL r = FALSE;
    ENTER(E_RELEASE, "DrvReleaseContext");
    if ((c = ctx_of(h)) != NULL) {
        if (current == c) {
            gl_drv_make_current(NULL, NULL);
            current = NULL;
        }
        r = TRUE;
    }
    SAY(E_RELEASE, "(%lu) -> %d", (DWORD)h, r);
    LEAVE();
    return r;
}

BOOL APIENTRY DrvCopyContext(DHGLRC src, DHGLRC dst, UINT mask)
{
    ENTER(E_COPY, "DrvCopyContext");
    SAY(E_COPY, "(%lu, %lu, %08x) -> 0 (not implemented)", (DWORD)src, (DWORD)dst, mask);
    LEAVE();
    return FALSE;
}

/* wglShareLists(a, b): b takes a's texture objects (gl_drv_share); it
 * fails when b has texture names of its own already (display lists are
 * not implemented: there is nothing else to share) */
BOOL APIENTRY DrvShareLists(DHGLRC a, DHGLRC b)
{
    struct icd_ctx *ca, *cb;
    BOOL r = FALSE;
    ENTER(E_SHARE, "DrvShareLists");
    if ((ca = ctx_of(a)) != NULL && (cb = ctx_of(b)) != NULL) r = gl_drv_share(ca->gl, cb->gl) == 0;
    SAY(E_SHARE, "(%lu, %lu) -> %d", (DWORD)a, (DWORD)b, r);
    LEAVE();
    return r;
}

PROC APIENTRY DrvGetProcAddress(LPCSTR name)
{
    PROC p;
    ENTER(E_GETPROC, "DrvGetProcAddress");
    p = gl_up ? (PROC)gl_drv_get_proc(name) : NULL;
    SAY(E_GETPROC, "(\"%.80s\") -> %08lx", name ? name : "", (DWORD)p);
    LEAVE();
    return p;
}

BOOL APIENTRY DrvSwapBuffers(HDC hdc)
{
    struct icd_win *w;
    struct nv50_screen s;
    struct gl_present pr;
    struct gl_rect rc;
    POINT pt;
    HWND hwnd;
    BOOL r = FALSE;
    const char *what = "no drawable";
    u32 seq = 0, color;
    ENTER(E_SWAP, "DrvSwapBuffers");
    hwnd = WindowFromDC(hdc);
    if ((w = win_find(hwnd)) != NULL && !w->dr) {
        r = TRUE;                       /* a format, but nothing was ever drawn */
    } else if (w) {
        color = 0;
        if (!glv_screen(&s) && (s.flags & NV50_SCREENF_FOREGROUND) && s.width)
            color = s.bpp == 32 ? GL_DRV_COLOR_BGRA8 : s.bpp == 16 ? GL_DRV_COLOR_B5G6R5 : 0;
        if (color != w->color) {
            /* the display is not Windows' (a full-screen DOS box), or the
             * desktop changed its depth under the drawable: the frame is
             * dropped (4.6) */
            DWORD n = ++w->dropped;
            if (!(n & (n - 1)))
                glv_log("window %lx: frame dropped (%lu so far): screen flags %lx, %lu bpp, the drawable is %s",
                        (DWORD)hwnd, n, (DWORD)s.flags, (DWORD)s.bpp, w->color == GL_DRV_COLOR_BGRA8 ? "32 bpp" : "16 bpp");
            what = "dropped";
            r = TRUE;
        } else {
            pt.x = pt.y = 0;
            ClientToScreen(hwnd, &pt);
            rc.x0 = rc.y0 = 0;
            rc.x1 = (s32)w->w;
            rc.y1 = (s32)w->h;
            pr.dst = s.fb_gpu + s.fb_offset;
            pr.pitch = s.pitch;
            pr.width = s.width;
            pr.height = s.height;
            pr.color = color;
            pr.dx = pt.x;
            pr.dy = pt.y;
            pr.nrect = 1;
            pr.rect = &rc;
            if (!gl_drv_present(w->dr, &pr, &seq)) {
                gl_drv_wait(w->seq[0]); /* at most two frames ahead */
                w->seq[0] = w->seq[1];
                w->seq[1] = seq;
                what = "copied";
                r = TRUE;
            } else {
                what = "the copy failed";
            }
        }
        /* the window's size now is the next frame's */
        if (r && !gl_drv_lost()) win_drawable(w);
    }
    SAY(E_SWAP, "(dc %lx) window %lx: %s, fence %lx -> %d", (DWORD)hdc, (DWORD)hwnd, what, (DWORD)seq, r);
    LEAVE();
    return r;
}

BOOL APIENTRY DrvSwapLayerBuffers(HDC hdc, UINT planes)
{
    ENTER(E_SWAPLAYER, "DrvSwapLayerBuffers");
    SAY(E_SWAPLAYER, "(dc %lx, %08x) -> 0 (no layer planes)", (DWORD)hdc, planes);
    LEAVE();
    return FALSE;
}

BOOL APIENTRY DrvDescribeLayerPlane(HDC hdc, INT pf, INT layer, UINT size, LPLAYERPLANEDESCRIPTOR d)
{
    ENTER(E_DESCLAYER, "DrvDescribeLayerPlane");
    SAY(E_DESCLAYER, "(dc %lx, %d, %d, %u, %08lx) -> 0 (no layer planes)", (DWORD)hdc, pf, layer, size, (DWORD)d);
    LEAVE();
    return FALSE;
}

INT APIENTRY DrvSetLayerPaletteEntries(HDC hdc, INT layer, INT start, INT n, CONST COLORREF *c)
{
    ENTER(E_SETLAYERPAL, "DrvSetLayerPaletteEntries");
    SAY(E_SETLAYERPAL, "(dc %lx, %d, %d, %d, %08lx) -> 0 (no layer planes)", (DWORD)hdc, layer, start, n, (DWORD)c);
    LEAVE();
    return 0;
}

INT APIENTRY DrvGetLayerPaletteEntries(HDC hdc, INT layer, INT start, INT n, COLORREF *c)
{
    ENTER(E_GETLAYERPAL, "DrvGetLayerPaletteEntries");
    SAY(E_GETLAYERPAL, "(dc %lx, %d, %d, %d, %08lx) -> 0 (no layer planes)", (DWORD)hdc, layer, start, n, (DWORD)c);
    LEAVE();
    return 0;
}

BOOL APIENTRY DrvRealizeLayerPalette(HDC hdc, INT layer, BOOL realize)
{
    ENTER(E_REALIZELAYERPAL, "DrvRealizeLayerPalette");
    SAY(E_REALIZELAYERPAL, "(dc %lx, %d, %d) -> 0 (no layer planes)", (DWORD)hdc, layer, realize);
    LEAVE();
    return FALSE;
}

/* ------------------------------------------------------------ the DLL */

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        char exe[MAX_PATH];
        const char *base;
        int i;
        self = inst;
        InitializeCriticalSection(&cs);
        DisableThreadLibraryCalls(inst);
        sw_off = reg_dword("GlOff");
        sw_log = reg_dword("GlLog");
        sw_clamp = reg_dword("GlClampSpec");
        exe[0] = 0;
        GetModuleFileNameA(NULL, exe, sizeof exe);
        for (base = exe, i = 0; exe[i]; i++)
            if (exe[i] == '\\') base = exe + i + 1;
        glv_log("nv50gl.dll loaded at %08lx into %s (pid %lx)%s%s%s", (DWORD)inst, base, GetCurrentProcessId(),
                sw_off ? "; GlOff: no pixel formats" : "", sw_log ? "; GlLog" : "",
                sw_clamp ? "; GlClampSpec: GL_CLAMP to GL 1.1's letter" : "");
    } else if (reason == DLL_PROCESS_DETACH) {
        /* FreeLibrary: everything is given back here. A process that
         * exits is cleaned up by the VxD (CHAN_OWN, BO_OWN): its other
         * threads are gone and may have died inside GL */
        if (!reserved) {
            gl_stop();
            glv_log("nv50gl.dll unloaded (pid %lx)", GetCurrentProcessId());
            glv_close();
            DeleteCriticalSection(&cs);
        } else if (gl_up) {
            glv_log("process %lx exits with %lu context(s): the VxD reclaims the channel and the buffers",
                    GetCurrentProcessId(), (DWORD)n_ctx);
        }
    }
    return TRUE;
}
