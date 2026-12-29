/* SPDX-License-Identifier: MIT */
/*
 * icd.c - nv50gl.dll's face to Windows 98's OPENGL32.DLL: the Drv*
 * exports of an installable client driver, the pixel formats, the windows
 * with their drawables, and the swap (docs/history/plans/opengl-plan.md 2.1,
 * 4.6, 4.7, section 6; what OPENGL32.DLL really does: docs/ddi/runtime.md
 * 15a).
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
 * Pixel formats (section 6): the rows of gl/caps.c (gl_caps_pf; three,
 * since gl32 never counts the pending ones) as gl/pf.c describes them,
 * only on a 16- or 32-bpp desktop, all DRAW_TO_WINDOW | SUPPORT_OPENGL |
 * DOUBLEBUFFER in the desktop's colour format; the descriptors differ in
 * depth and stencil bits, the buffers are the same. A format with samples
 * (docs/history/plans/msaa-plan.md, pending) comes after the plain ones and
 * describes as its twin; the switch GlMsFormats = 0 leaves them out. None
 * when the switch GlOff is set, the VxD is missing or too old, or the
 * desktop has another depth: OPENGL32.DLL then serves the DC with its
 * software renderer. WGL_ARB_pixel_format's functions (wgl.c) answer the
 * same formats by their attributes.
 *
 * Windows and drawables. A window that got one of our formats is
 * remembered by its handle; its drawable (back buffer, depth/stencil) is
 * made at the first DrvSetContext on it, in the client area's size, and
 * follows that size at DrvSetContext and after each swap. The process's
 * GL (gl_drv_open: the channel and the fixed buffers) comes up with the
 * first context and goes with the last.
 *
 * The swap (4.6; G6, G7). Always a copy: SCREEN_GET at every swap, and
 * only while the display is Windows' and has the drawable's format a
 * 2D-engine copy of the back buffer into the window's visible region on
 * the desktop: GetRandomRgn(SYSRGN), which Windows 98 answers in the DC's
 * coordinates (docs/ddi/runtime.md 15a), so a window that is covered, partly off
 * the screen, minimised or hidden gets exactly its visible pixels and the
 * windows above it keep theirs (SCREEN_GET last, after USER and GDI:
 * win_show). Else the frame is dropped (a full-screen
 * DOS box, a depth change under the drawable): its drawing is still sent,
 * nothing is copied, the call succeeds. Before the copy the swap rule
 * nv50hal.dll's flips follow (core/settings.c nv50_flip_rule: the tab's
 * vsync and frame limit, and the application's interval from
 * WGL_EXT_swap_control, 1 by default): with vsync the frame's GPU work is
 * waited for, then the display's blank after `takes` refreshes since the
 * last copy went out (win_blank), and the copy is queued there; a frame
 * limit that is not a whole number of refreshes holds the swap by time.
 * After it, at most two frames ahead of the GPU (nv50_flip_lead). The
 * drawable follows the client area's size after every swap. A full-screen
 * window that swaps while it is minimised and the foreground window (GLQuake
 * 0.97 at its start) is restored after the swap (win_restore_due).
 *
 * glDrawBuffer(GL_FRONT): gl/ calls icd_front at glFlush and glFinish
 * (gl_os.front), which is the copy alone, without the rule.
 *
 * One GL thread at a time (G2): the current context is process-wide in
 * gl/; a DrvSetContext from a second thread while another thread's
 * context is current is refused and logged.
 *
 * Texture names and display lists are shared between contexts by
 * DrvShareLists (G5); DrvCopyContext copies attribute groups.
 *
 * Every export logs its arguments, its answer, the thread and whether
 * the Win16 lock is held (the first calls of each, then at powers of
 * two; GlLog = 1: all), and runs inside a frame that logs a fault before
 * Windows handles it (4.8).
 */
#include "gl32.h"
#include "pf.h"
#include "gen/gl_entries.h"
#include "settings.h"
#include "nv50core/version.h"

#define ICD_DRIVER_VERSION 1            /* drv16/nv50drv.h NV50_GL_DRIVER_VERSION: OPENGL_GETINFO's answer */
#define MAX_CTX 64
#define MAX_WIN 32
#define SWAP_LEAD 2                     /* swaps the CPU may be ahead of the GPU (hal32/flip.c FLIP_LEAD) */
#define SYSRGN 4                        /* GetRandomRgn: the visible region */

static HINSTANCE self;
static CRITICAL_SECTION cs;
static DWORD sw_off, sw_log, sw_clamp; /* HKLM\Software\W98NV50\nv50: GlOff, GlLog, GlClampSpec */
static DWORD sw_pal;                    /* PalTextures: 1, the default, puts the paletted textures' rows in force
                                         * (GL_OPT_PAL, gl/design.md 8), 0 leaves them out */
static DWORD sw_taa;                    /* TaaVariant: transparency antialiasing's variant (gl_os.taa_variant;
                                         * core/msaa.h NV50_TAA_VARIANT_*: 0 the default) */
static DWORD sw_ms = 1;                /* GlMsFormats: 0 offers the formats without samples only (docs/history/plans/msaa-plan.md P-D1) */
static DWORD sw_units;                  /* GlTexUnits: 2 to 4 bounds the texture units (gl_os.tex_units; docs/history/plans/gl14-plan.md WP9) */
static DWORD show_tick;                 /* GetTickCount when the swap or front present under way was entered */
static int rgn_dc_relative;             /* Windows 9x: GetRandomRgn(SYSRGN) answers in the DC's coordinates */

struct icd_win {
    HWND hwnd;                          /* NULL: free */
    int pf;                             /* 1..icd_pf_count() */
    struct gl_drawable *dr;
    u32 w, h, color;
    u32 interval;                       /* WGL_EXT_swap_control's, kept when the drawable is made anew */
    u32 lead[SWAP_LEAD], lead_pos;      /* the fences of the last swaps (nv50_flip_lead) */
    u32 gen;                            /* SCREEN_GET's generation at the last swap */
    u64 t_ok;                           /* the frame limit by time: when the last swap was let through */
    u64 t_blank;                        /* vsync: when the blank the last copy went into began; 0: none */
    struct nv50_flip_rule rule;         /* the last swap's, logged when it changes */
    DWORD swaps, copied, dropped, hidden, fronts, late;
    DWORD vs_waits, vs_slow, vs_missed; /* vsync: waits; the program later than its blank; the poll missed the blank */
    DWORD vs_after;                     /* vsync: copies just after a blank the poll stepped over (win_blank) */
    DWORD user_ms;                      /* the longest a swap spent in USER and GDI since the last screen report */
    DWORD copy_tick;                    /* GetTickCount at the last copy (the generation line: what was written how late) */
    HWND restore;                       /* a minimised full-screen window in the foreground to restore after this swap
                                         * (win_restore_due), outside the frame */
    DWORD restores, restore_tick;       /* how many were restored; GetTickCount at the last */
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

/* ------------------------------------------------------------ the log, the frame */

static DWORD calls[E_N];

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

void icd_frame_in(struct icd_frame *f, int e, const char *name)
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

void icd_frame_out(struct icd_frame *f)
{
    LeaveCriticalSection(&cs);
    __asm__ volatile("movl (%0), %%eax; movl %%eax, %%fs:0" : : "r"(f) : "eax", "memory");
}

void icd_said(const struct icd_frame *f, int e, const char *fmt, ...)
{
    char text[1025];                    /* wvsprintfA writes up to 1024 characters */
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(text, fmt, ap);
    va_end(ap);
    glv_log("%s%s [call %lu, thread %lx, Win16 lock %lu]", f->name, text, calls[e], GetCurrentThreadId(), f->w16);
}

/* a DWORD switch under HKLM\Software\W98NV50\nv50; `def` when it is not there */
static DWORD reg_dword_or(const char *name, DWORD def)
{
    HKEY k;
    DWORD v = def, type = 0, size = sizeof v;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\W98NV50\\nv50", 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return def;
    if (RegQueryValueExA(k, name, NULL, &type, (BYTE *)&v, &size) != ERROR_SUCCESS || type != REG_DWORD) v = def;
    RegCloseKey(k);
    return v;
}

static DWORD reg_dword(const char *name)
{
    return reg_dword_or(name, 0);
}

/* ------------------------------------------------------------ pixel formats */

/* the PFD_* flags gl/pf.h names by their values */
typedef char pf_flags_check[GL_PF_DOUBLEBUFFER == PFD_DOUBLEBUFFER && GL_PF_DRAW_TO_WINDOW == PFD_DRAW_TO_WINDOW &&
                            GL_PF_SUPPORT_OPENGL == PFD_SUPPORT_OPENGL ? 1 : -1];

int icd_ms_formats(void)
{
    return sw_ms != 0;
}

/* how many formats this desktop gets (gl/pf.c), and its colour format.
 * Asks only the VxD (SCREEN_GET), never gl/'s screen state: the WGL
 * functions call it with no context current (docs/history/plans/msaa-plan.md P-D4) */
int icd_pf_count(u32 *color)
{
    static DWORD why_logged;
    struct nv50_screen s;
    DWORD why = 0;
    u32 c;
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
    c = s.bpp == 32 ? GL_DRV_COLOR_BGRA8 : GL_DRV_COLOR_B5G6R5;
    if (color) *color = c;
    return (int)gl_pf_count(c, icd_ms_formats());
}

/* format i's descriptor (gl/pf.c gl_pf_describe; a format with samples
 * describes as its twin); 0, or non-zero: no such format */
static int pf_fill(PIXELFORMATDESCRIPTOR *p, int i, u32 color)
{
    struct gl_pf_desc d;
    if (gl_pf_describe(i, color, icd_ms_formats(), &d)) return 1;
    ZeroMemory(p, sizeof *p);
    p->nSize = sizeof *p;
    p->nVersion = 1;
    p->dwFlags = d.flags;
    p->iPixelType = PFD_TYPE_RGBA;
    p->cColorBits = (BYTE)d.color_bits;
    p->cRedBits = (BYTE)d.red_bits;     p->cRedShift = (BYTE)d.red_shift;
    p->cGreenBits = (BYTE)d.green_bits; p->cGreenShift = (BYTE)d.green_shift;
    p->cBlueBits = (BYTE)d.blue_bits;   p->cBlueShift = (BYTE)d.blue_shift;
    p->cAlphaBits = (BYTE)d.alpha_bits; p->cAlphaShift = (BYTE)d.alpha_shift;
    p->cDepthBits = (BYTE)d.depth_bits;
    p->cStencilBits = (BYTE)d.stencil_bits;
    p->iLayerType = PFD_MAIN_PLANE;
    return 0;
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

static void win_stats(const struct icd_win *w)
{
    if (w->swaps || w->fronts)
        glv_log("window %lx: %lu swaps and %lu front presents: %lu copied, %lu dropped, %lu with nothing visible; "
                "vsync: %lu waits, %lu with the program later than its blank, %lu blanks missed by the poll, %lu copies "
                "just after a blank the poll stepped over, %lu that saw no blank", (DWORD)w->hwnd, w->swaps, w->fronts,
                w->copied, w->dropped, w->hidden, w->vs_waits, w->vs_slow, w->vs_missed, w->vs_after, w->late);
}

static void win_drop(struct icd_win *w)
{
    int i;
    win_stats(w);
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
    const struct gl_pf *f;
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
    if (!icd_pf_count(&w->color) || !(f = gl_caps_pf((u32)w->pf))) return 1;
    d.width = cw;
    d.height = ch;
    d.color = w->color;
    d.depth_bits = f->depth;
    d.stencil_bits = f->stencil;
    d.samples = f->samples;             /* the format's (docs/history/plans/msaa-plan.md P-D3; gl/ takes them from WP2 on) */
    if (!(w->dr = gl_drv_drawable_create(&d))) return 1;
    gl_drv_set_swap_interval(w->dr, w->interval);
    w->w = cw;
    w->h = ch;
    w->lead[0] = w->lead[1] = w->lead_pos = 0;
    w->t_blank = 0;
    glv_log("window %lx: drawable %lux%lu, format %d (%s, depth %u, stencil %u)", (DWORD)w->hwnd, (DWORD)cw, (DWORD)ch,
            w->pf, w->color == GL_DRV_COLOR_BGRA8 ? "A8R8G8B8" : "R5G6B5", f->depth, f->stencil);
    return 0;
}

/* ------------------------------------------------------------ the process's GL */

static void icd_front(void *ctx, struct gl_drawable *dr);

static int gl_start(void)
{
    struct gl_os os;
    if (gl_up) return 0;
    if (sw_off || glv_open()) return 1;
    glv_os(&os);
    os.options = (sw_clamp ? GL_OPT_CLAMP_SPEC : 0) | (sw_pal ? GL_OPT_PAL : 0);
    os.tex_units = sw_units;
    os.taa_variant = sw_taa;
    os.front = icd_front;
    glv_settings(1);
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
            win_stats(&wins[i]);
            wins[i].swaps = wins[i].fronts = 0;
            wins[i].interval = gl_drv_swap_interval(wins[i].dr);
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
    n = icd_pf_count(&color);
    if (pfd && n) {
        if (i < 1 || i > n || size < sizeof *pfd || pf_fill(pfd, i, color)) n = 0;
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
    if (hwnd && i >= 1 && i <= icd_pf_count(NULL)) {
        if ((w = win_find(hwnd)) != NULL) {
            r = w->pf == i;             /* a window's format is set once */
        } else {
            for (k = 0; k < MAX_WIN && wins[k].hwnd; k++) ;
            if (k < MAX_WIN) {
                wins[k].hwnd = hwnd;
                wins[k].pf = (int)i;
                wins[k].interval = 1;   /* the extension's default */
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

/* wglCopyContext(src, dst, mask): the attribute groups of mask (the
 * glPushAttrib bits) from src into dst (gl_drv_copy: a push on src, a
 * pop on dst; texture bindings by name in dst's namespace). Fails for an
 * unknown handle or a dst inside glBegin */
BOOL APIENTRY DrvCopyContext(DHGLRC src, DHGLRC dst, UINT mask)
{
    struct icd_ctx *cs, *cd;
    BOOL r = FALSE;
    ENTER(E_COPY, "DrvCopyContext");
    if ((cs = ctx_of(src)) != NULL && (cd = ctx_of(dst)) != NULL) r = gl_drv_copy(cs->gl, cd->gl, mask) == 0;
    SAY(E_COPY, "(%lu, %lu, %08x) -> %d", (DWORD)src, (DWORD)dst, mask, r);
    LEAVE();
    return r;
}

/* wglShareLists(a, b): b takes a's texture objects and display lists
 * (gl_drv_share), both or neither; it fails when b has texture names or
 * lists of its own already */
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
    /* the WGL rows' functions are gl32's (wgl.c) and need no GL: answered
     * first, also with gl/ down (OPENGL32.DLL asks only with a context
     * current; the functions work without one: docs/history/plans/msaa-plan.md P-D4) */
    if (!(p = wgl_proc(name))) p = gl_up ? (PROC)gl_drv_get_proc(name) : NULL;
    SAY(E_GETPROC, "(\"%.80s\") -> %08lx", name ? name : "", (DWORD)p);
    LEAVE();
    return p;
}

/* ------------------------------------------------------------ the swap */

/* The window's visible region as rectangles of the drawable (client
 * coordinates) and the client area's origin on the screen. Windows 98
 * answers GetRandomRgn(SYSRGN) relative to the DC's origin
 * (docs/ddi/runtime.md 15a; NT: the screen's), which GetDCOrgEx gives: the client area's for
 * the DC of GetDC or a CS_OWNDC window, the window's corner for
 * GetWindowDC. Without a region (the call fails): the client rectangle
 * while the window is the foreground one, nothing otherwise (4.6).
 * Returns the rectangles (*rc: static or heap memory, *heap to free), 0
 * with *rc NULL when nothing is visible. */
#define RGN_RECTS 128
static u32 win_region(struct icd_win *w, HDC hdc, POINT *origin, struct gl_rect **rc, void **heap)
{
    static HRGN rgn;
    static struct { RGNDATAHEADER h; RECT r[RGN_RECTS]; } buf;
    static struct gl_rect rects[RGN_RECTS];
    static DWORD failed;
    RGNDATA *d = (RGNDATA *)&buf;
    struct gl_rect *out = rects;
    POINT org;
    DWORD size, n, i;
    const RECT *r;
    *rc = NULL;
    *heap = NULL;
    origin->x = origin->y = 0;
    ClientToScreen(w->hwnd, origin);
    if (!rgn) rgn = CreateRectRgn(0, 0, 0, 0);
    if (!rgn || GetRandomRgn(hdc, rgn, SYSRGN) != 1 || !(size = GetRegionData(rgn, 0, NULL))) {
        HWND top = w->hwnd, up;
        if (!failed++) glv_log("window %lx: no visible region from GetRandomRgn (error %lu): the client rectangle while it is "
                               "the foreground window", (DWORD)w->hwnd, GetLastError());
        while ((GetWindowLongA(top, GWL_STYLE) & WS_CHILD) && (up = GetParent(top)) != NULL) top = up;
        if (GetForegroundWindow() != top || IsIconic(top)) return 0;
        rects[0].x0 = rects[0].y0 = 0;
        rects[0].x1 = (s32)w->w;
        rects[0].y1 = (s32)w->h;
        *rc = rects;
        return 1;
    }
    if (size > sizeof buf) {
        /* more rectangles than the static buffers hold: both from the heap */
        n = (size - sizeof(RGNDATAHEADER)) / sizeof(RECT);
        if (!(*heap = HeapAlloc(GetProcessHeap(), 0, size + n * sizeof(struct gl_rect)))) return 0;
        d = (RGNDATA *)*heap;
        out = (struct gl_rect *)((char *)*heap + size);
    }
    if (!GetRegionData(rgn, size, d)) return 0;
    org = *origin;
    if (rgn_dc_relative) GetDCOrgEx(hdc, &org); /* the rectangles are relative to this point of the screen */
    else org.x = org.y = 0;
    n = d->rdh.nCount;
    r = (const RECT *)d->Buffer;
    for (i = 0; i < n; i++) {
        out[i].x0 = r[i].left + org.x - origin->x;
        out[i].y0 = r[i].top + org.y - origin->y;
        out[i].x1 = r[i].right + org.x - origin->x;
        out[i].y1 = r[i].bottom + org.y - origin->y;
    }
    *rc = out;
    return n;
}

/* Vsync for a copy: returns when the display is in the blank after
 * `takes` refreshes since the blank the last copy went into (the first
 * blank to come when there was none, or the program took longer than
 * that). The raster is outside the desktop's picture from the line where
 * the display has fetched its last line until it starts again: on the VBE
 * path [take_line, total) (the display fetches a frame from line 0,
 * core/mode_vbe.c), natively from the picture's end through the vertical
 * blank to its first line (the picture is centred or scaled inside the
 * sink's timing: SCANOUT_STATUS pic_first, pic_lines). The blanks are
 * counted by time from the last one's start, taken again from the line
 * counter at every copy so nothing adds up: a program that draws for
 * longer than a refresh is not polling meanwhile and cannot count them on
 * the counter; an eighth of a frame early covers the guest's clock (off
 * by a few per cent against the display's under load, hal32/flip.c).
 * Polls with Sleep(0) while more than half a frame is left, without it
 * from there and for the blank itself. A
 * display that shows no blank within the frames asked for and two more is
 * said once a window and counted (rule 7 in small).
 *
 * The blank is short (natively 35 of 1235 lines, 0.47 ms, with 1024x768
 * scaled to 1600x1200) and a poll can lose the processor for longer
 * inside a game (0.5 to 2.7 ms on the way back from the VxD, the Serious
 * Sam demos in the reference VM, gl/design.md section 6): a poll that
 * steps over the blank it was due for, or comes just after it, and finds
 * the raster within the first sixteenth of the frame's lines past the
 * blank copies at once (the copy, 45 times faster than the raster, can
 * only tear the picture's top sixteenth for that one refresh) instead of
 * holding the frame for a whole refresh more. */
static void win_blank(struct icd_win *w, const struct nv50_screen *s, const struct nv50_scanout_status_out *first, u32 takes)
{
    struct nv50_scanout_status_out st = *first;
    u64 frame = first->frame_us, t0 = glv_time_us(), now = t0, target, limit = t0 + (u64)(takes + 2) * frame + 50000u;
    u64 now0, t_prev = 0;
    u32 start, end, since, prev = 0, polls = 0;
    target = w->t_blank ? w->t_blank + (u64)takes * frame - frame / 8 : 0;
    while (now < target && now < limit) {
        /* a yield can cost a time slice when another thread is ready (a
         * window on a busy desktop: Quake 2 with gl_swapinterval 1 lost a
         * fifth of its blanks to it): only while half a frame is left */
        if (target - now > frame / 2) Sleep(0);
        now = glv_time_us();
    }
    now0 = now;
    w->vs_waits++;
    if (target && now > target + frame / 8 + frame / 2) w->vs_slow++;  /* the program came after the blank it was due for */
    for (;;) {
        if (glv_scanout(&st) || !st.frame_us) break;
        if (s->flags & NV50_SCREENF_NATIVE) {
            start = st.pic_first + st.pic_lines;
            end = st.pic_first;
        } else {
            start = st.take_line;
            end = 0;
        }
        now = glv_time_us();
        if (st.line >= start || st.line < end) {
            since = st.line >= start ? st.line - start : st.line + st.total - start;
            {
                u64 blank = now - (u64)since * st.frame_us / st.total;
                /* in time for its blank and still a frame later: the poll lost the processor over it */
                if (target && now0 <= target + frame / 8 + frame / 2 && blank > target + frame / 8 + frame / 2) w->vs_missed++;
                w->t_blank = blank;
            }
            return;
        }
        /* just past the blank: stepped over it since the last poll (the
         * raster went back up within a refresh), or the first poll came
         * just after the blank it was due for (from its start through the
         * window) */
        if (st.line - end < st.total / 16 &&
            (polls ? st.line < prev && now - t_prev < frame
                   : target && now0 <= target + frame / 8 + (u64)(st.total - start + end + st.total / 16) * frame / st.total)) {
            since = st.line + st.total - start;
            w->t_blank = now - (u64)since * st.frame_us / st.total;
            w->vs_after++;
            return;
        }
        prev = st.line;
        t_prev = now;
        polls++;
        if (now >= limit) break;
    }
    if (!w->late++)
        glv_log("window %lx: vsync: no blank seen in %lu ms (line %lu of %lu, picture %lu+%lu, take %lu, frame %lu us): "
                "copied without it", (DWORD)w->hwnd, (DWORD)((glv_time_us() - t0) / 1000u),
                (DWORD)st.line, (DWORD)st.total, (DWORD)st.pic_first, (DWORD)st.pic_lines, (DWORD)st.take_line, (DWORD)st.frame_us);
    w->t_blank = 0;
}

/* The window's top-level window (a GL child's frame) when it is a
 * full-screen window that is minimised while it is the foreground window,
 * and so a swap with nothing visible should restore it; NULL otherwise
 * (gl/design.md section 6, "A minimised full-screen window").
 *
 * GLQuake 0.97 minimises its own window whenever the window loses the
 * keyboard focus while it is full screen (its WM_KILLFOCUS:
 * ShowWindow(SW_SHOWMINNOACTIVE)), and at every start it shows its
 * "Creating 15 bit inverse palette" progress dialog (DS_SETFOREGROUND)
 * right after it made its full-screen window the foreground one. "Only
 * done once" says the dialog, but with the shareware data the palette it
 * writes to id1\glquake\15to8.pal is not read back (the shareware build
 * opens no loose file in a subfolder: COM_FOpenFile in Quake's released
 * source), so it comes at every start. The dialog takes the focus, the
 * window minimises itself, and when the dialog goes the window is the
 * foreground window again but stays minimised, while GLQuake draws and
 * swaps as if it were shown. Its visible region is empty, so nothing is
 * copied and the screen keeps the desktop in GLQuake's mode until Alt+Tab,
 * whose way back GLQuake answers with ShowWindow(SW_SHOWNORMAL) (the
 * reference VM, a WinEvent trace of the start, 2026-12-13).
 *
 * The state is one a person cannot see or leave from the full-screen
 * mode: a foreground window that is minimised, has no caption, keeps
 * swapping, and whose restored size covers the whole screen. A program
 * minimised by the user is not the foreground window, and windowed
 * programs keep their caption or a smaller size. At most one restore a
 * second a window, so a program that minimises itself again is not fought
 * at its frame rate. */
static HWND win_restore_due(struct icd_win *w, const struct nv50_screen *s)
{
    WINDOWPLACEMENT wp;
    HWND top = w->hwnd, up;
    DWORD now = GetTickCount();
    while ((GetWindowLongA(top, GWL_STYLE) & WS_CHILD) && (up = GetParent(top)) != NULL) top = up;
    if (!IsIconic(top) || GetForegroundWindow() != top) return NULL;
    if ((GetWindowLongA(top, GWL_STYLE) & WS_CAPTION) == WS_CAPTION) return NULL;
    wp.length = sizeof wp;
    if (!GetWindowPlacement(top, &wp) || wp.rcNormalPosition.right - wp.rcNormalPosition.left < (LONG)s->width ||
        wp.rcNormalPosition.bottom - wp.rcNormalPosition.top < (LONG)s->height)
        return NULL;
    if (w->restores && now - w->restore_tick < 1000) return NULL;
    w->restores++;
    w->restore_tick = now;
    if (w->restores <= 4 || !(w->restores & (w->restores - 1)))
        glv_log("window %lx: minimised while it is the foreground window, full screen (restored %ldx%ld on %lux%lu) and "
                "swapping: window %lx restored (%lu so far)", (DWORD)w->hwnd,
                wp.rcNormalPosition.right - wp.rcNormalPosition.left, wp.rcNormalPosition.bottom - wp.rcNormalPosition.top,
                (DWORD)s->width, (DWORD)s->height, (DWORD)top, w->restores);
    return top;
}

/* the colour format a client may write the desktop in now: 0 while the
 * display is not Windows' or has a depth GL has no drawable for */
static u32 screen_color(const struct nv50_screen *s)
{
    if (!(s->flags & NV50_SCREENF_FOREGROUND) || !s->width) return 0;
    return s->bpp == 32 ? GL_DRV_COLOR_BGRA8 : s->bpp == 16 ? GL_DRV_COLOR_B5G6R5 : 0;
}

/* Shows the window's drawable: a swap (with the rule and the two frames
 * ahead) or a front present (the copy alone). TRUE unless the copy
 * failed; *what says what happened.
 *
 * The order matters. The waits come first, then USER and GDI (the
 * region; they wait for the Win16 lock, up to 373 ms seen), and
 * SCREEN_GET last, just before the copy is queued (api.h), so the answer
 * is as fresh as a ring-3 client can have it. Around a DOS box going full
 * screen the program does not get to swap at all (VM, both paths, five
 * switches: the last copy 0.5 to 1.3 s before the first swap after it,
 * which finds nv50.drv's report made although the VBIOS had the display
 * 0.26 to 0.4 s before that report; docs/ddi/runtime.md 15a). What is left is a
 * switch that starts in the few instructions between this answer and the
 * kick. */
static BOOL win_show(struct icd_win *w, HDC hdc, int swap, const char **what, u32 *seq_out)
{
    struct nv50_screen s;
    struct nv50_scanout_status_out st;
    struct nv50_flip_rule rule;
    struct gl_present pr;
    struct gl_rect *rc;
    void *heap;
    POINT pt;
    DWORD waited;
    u32 seq = 0, interval, n;
    int have_st = 0, shown, paced = 0, ours;
    *seq_out = 0;
    ZeroMemory(&rule, sizeof rule);
    rule.nowait = rule.latest = 1;
    rule.takes = 1;
    /* a first look, for the rule only: is there a display of ours to wait for */
    ours = !glv_screen(&s) && screen_color(&s) == w->color;
    if (swap) {
        w->swaps++;
        interval = w->interval = gl_drv_swap_interval(w->dr);
        have_st = !glv_scanout(&st) && st.frame_us;
        nv50_flip_rule(glv_settings(0), interval == 0, interval, have_st ? st.frame_us : 0, &rule);
        paced = !rule.nowait && !rule.min_us;
        if (!have_st || !ours) rule.nowait = 1;
        if (rule.takes != w->rule.takes || rule.nowait != w->rule.nowait || rule.min_us != w->rule.min_us) {
            glv_log("window %lx: swap rule: %s, every %lu refresh(es), least %lu us between swaps (interval %lu, settings "
                    "vsync %lu, frame limit %lu fps, frame %lu us)", (DWORD)w->hwnd, rule.nowait ? "no wait" : "vsync",
                    (DWORD)rule.takes, (DWORD)rule.min_us, (DWORD)interval, (DWORD)glv_settings(0)->vsync,
                    (DWORD)glv_settings(0)->fps_max, have_st ? (DWORD)st.frame_us : 0);
            w->rule = rule;
        }
        if (rule.min_us) {
            /* the frame limit by time, counted from the swaps let through */
            u64 now;
            while ((now = glv_time_us()) - w->t_ok < rule.min_us) Sleep(0);
            w->t_ok = now;
        }
        if (!rule.nowait && !gl_drv_finish()) win_blank(w, &s, &st, rule.takes);
    } else {
        w->fronts++;
    }
    n = win_region(w, hdc, &pt, &rc, &heap);
    /* how long this call was in USER and GDI (DrvSwapBuffers' WindowFromDC
     * included): the Win16 lock's holder, if anything */
    waited = GetTickCount() - show_tick;
    if (waited > w->user_ms) w->user_ms = waited;
    ours = !glv_screen(&s) && screen_color(&s) == w->color;     /* the answer the copy goes by */
    if (s.gen != w->gen) {
        /* a report from nv50.drv since the last swap: a mode set, a DOS
         * box, the way back; the geometry below is this answer's */
        if (w->swaps + w->fronts > 1)
            glv_log("window %lx: screen generation %lu -> %lu: %s, %lux%lux%lu pitch %lu at VRAM %lx%s (swap %lu, %lu copied, "
                    "%lu dropped so far; tick %lu, the last copy at %lu; this call's wait in USER and GDI %lu ms, the "
                    "longest since the last report %lu ms)", (DWORD)w->hwnd,
                    (DWORD)w->gen, (DWORD)s.gen, (s.flags & NV50_SCREENF_FOREGROUND) ? "Windows'" : "not Windows'",
                    (DWORD)s.width, (DWORD)s.height, (DWORD)s.bpp, (DWORD)s.pitch, (DWORD)s.fb_offset,
                    (s.flags & NV50_SCREENF_NATIVE) ? ", native" : "", w->swaps, w->copied, w->dropped, GetTickCount(),
                    w->copy_tick, waited, w->user_ms);
        w->gen = s.gen;
        w->t_blank = 0;
        w->user_ms = 0;
    }
    pr.color = w->color;
    pr.nrect = 0;
    pr.rect = NULL;
    pr.dst = 0;
    pr.pitch = pr.width = pr.height = 0;
    pr.dx = pr.dy = 0;
    if (!ours) {
        /* the display is not Windows' (a full-screen DOS box), or the
         * desktop changed its depth under the drawable: the frame is
         * dropped (4.6); its drawing goes to the GPU all the same. A
         * program held to the display's pace is held to about it here
         * too, so it does not spin while the DOS box has the screen */
        DWORD k = ++w->dropped;
        if (!(k & (k - 1)))
            glv_log("window %lx: frame dropped (%lu so far): screen flags %lx, %lu bpp, the drawable is %s",
                    (DWORD)w->hwnd, k, (DWORD)s.flags, (DWORD)s.bpp, w->color == GL_DRV_COLOR_BGRA8 ? "32 bpp" : "16 bpp");
        *what = "dropped";
        shown = !gl_drv_present(w->dr, &pr, &seq);
        if (paced) Sleep(15);
    } else {
        pr.dst = s.fb_gpu + s.fb_offset;
        pr.pitch = s.pitch;
        pr.width = s.width;
        pr.height = s.height;
        pr.dx = pt.x;
        pr.dy = pt.y;
        pr.nrect = n;
        pr.rect = rc;
        shown = !gl_drv_present(w->dr, &pr, &seq);
        if (n) {
            w->copied++;
            w->copy_tick = GetTickCount();
            *what = "copied";
        } else {
            w->hidden++;
            *what = "nothing visible";
            if (swap && (w->restore = win_restore_due(w, &s)) != NULL) *what = "nothing visible, the window to restore";
        }
    }
    if (heap) HeapFree(GetProcessHeap(), 0, heap);
    if (!shown) {
        *what = "the copy failed";
        return FALSE;
    }
    *seq_out = seq;
    if (swap) {
        gl_drv_wait(nv50_flip_lead(w->lead, SWAP_LEAD, &w->lead_pos, seq));     /* at most SWAP_LEAD frames ahead */
        /* the window's size now is the next frame's */
        if (!gl_drv_lost()) win_drawable(w);
    }
    return TRUE;
}

/* gl/'s glFlush or glFinish with the front buffer as the draw buffer
 * (gl_os.front): from inside a gl* entry of the thread whose context is
 * current. The window's own DC for the region: the one the application
 * swaps with is not known here. */
static void icd_front(void *ctx, struct gl_drawable *dr)
{
    const char *what = "";
    HDC dc;
    u32 seq;
    int i;
    (void)ctx;
    EnterCriticalSection(&cs);
    for (i = 0; i < MAX_WIN; i++)
        if (wins[i].hwnd && wins[i].dr == dr) {
            show_tick = GetTickCount();
            if (IsWindow(wins[i].hwnd) && (dc = GetDC(wins[i].hwnd)) != NULL) {
                win_show(&wins[i], dc, 0, &what, &seq);
                ReleaseDC(wins[i].hwnd, dc);
                if (sw_log) glv_log("front present of window %lx: %s, fence %lx", (DWORD)wins[i].hwnd, what, (DWORD)seq);
            }
            break;
        }
    LeaveCriticalSection(&cs);
}

BOOL APIENTRY DrvSwapBuffers(HDC hdc)
{
    struct icd_win *w;
    HWND hwnd;
    BOOL r = FALSE;
    const char *what = "no drawable";
    HWND restore = NULL;
    u32 seq = 0;
    ENTER(E_SWAP, "DrvSwapBuffers");
    show_tick = GetTickCount();
    hwnd = WindowFromDC(hdc);
    if ((w = win_find(hwnd)) != NULL && !w->dr) r = TRUE;       /* a format, but nothing was ever drawn */
    else if (w) {
        r = win_show(w, hdc, 1, &what, &seq);
        restore = w->restore;
        w->restore = NULL;
    }
    SAY(E_SWAP, "(dc %lx) window %lx: %s, fence %lx -> %d", (DWORD)hdc, (DWORD)hwnd, what, (DWORD)seq, r);
    LEAVE();
    /* outside the frame: ShowWindow sends the program's window its messages
     * in this thread and waits for the Win16 lock, which another thread
     * may hold while it waits for the frame's lock (win_restore_due) */
    if (restore && IsIconic(restore)) ShowWindow(restore, SW_RESTORE);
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
        char exe[MAX_PATH], units[160];
        const char *base;
        int i;
        self = inst;
        InitializeCriticalSection(&cs);
        DisableThreadLibraryCalls(inst);
        rgn_dc_relative = (GetVersion() & 0x80000000u) != 0;
        sw_off = reg_dword("GlOff");
        sw_log = reg_dword("GlLog");
        sw_clamp = reg_dword("GlClampSpec");
        sw_ms = reg_dword_or("GlMsFormats", 1);
        sw_units = reg_dword("GlTexUnits");
        sw_taa = reg_dword("TaaVariant");
        sw_pal = reg_dword_or("PalTextures", 1) != 0;
        exe[0] = 0;
        GetModuleFileNameA(NULL, exe, sizeof exe);
        for (base = exe, i = 0; exe[i]; i++)
            if (exe[i] == '\\') base = exe + i + 1;
        units[0] = 0;
        if (sw_units >= 2) wsprintfA(units, "; GlTexUnits: at most %lu texture units", sw_units);
        if (sw_taa) wsprintfA(units + lstrlenA(units), "; TaaVariant %lx", sw_taa);
        if (!sw_pal) lstrcatA(units, "; PalTextures 0: no paletted textures");
        glv_log("nv50gl.dll " W98NV50_VERSION_STR " loaded at %08lx into %s (pid %lx)%s%s%s%s%s", (DWORD)inst, base,
                GetCurrentProcessId(), sw_off ? "; GlOff: no pixel formats" : "", sw_log ? "; GlLog" : "",
                sw_clamp ? "; GlClampSpec: GL_CLAMP to GL 1.1's letter" : "",
                sw_ms ? "" : "; GlMsFormats 0: the formats without samples only", units);
        glv_game();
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
            int i;
            for (i = 0; i < MAX_WIN; i++)
                if (wins[i].hwnd) win_stats(&wins[i]);
            glv_log("process %lx exits with %lu context(s): the VxD reclaims the channel and the buffers",
                    GetCurrentProcessId(), (DWORD)n_ctx);
        }
    }
    return TRUE;
}
