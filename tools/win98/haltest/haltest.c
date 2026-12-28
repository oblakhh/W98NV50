/* SPDX-License-Identifier: MIT */
/*
 * haltest.c - nv50hal.dll from several processes at once: the HAL lock
 * (stabilisation item 11, docs/history/plans/hal-lock-plan.md section 8).
 *
 *   haltest stress [s [roles]]  a dd, a tex7 and two d3d8 children at once
 *                         for s seconds (default 60); roles: another set,
 *                         e.g. "d3d8,tex7" (dd, tex7, d3d8, mix)
 *   haltest sb            two sb8 children whose state-block recordings
 *                         interleave (BEGIN, BEGIN, END, END), 20 rounds
 *   haltest kill [n]      n times (default 20) a kill child terminated 0
 *                         to 50 ms after it announced an iteration, while
 *                         a d3d8 child runs throughout; then a dd pass
 *   haltest endtask [n]   n times (default 4) a `kill win` child held
 *                         inside CreateSurfaceEx (LockHoldMs, set first),
 *                         ended by Windows' End Task from the host's keys
 *                         after the line "END TASK NOW"; a dd pass after
 *                         each shows whether DirectDraw wedged
 *   haltest abandon [same]  LockTest bit 0: one CreateSurfaceEx returns
 *                         without leaving the HAL; then a dd child must
 *                         get in (after the 10 s takeover), or with
 *                         "same" the same thread goes on (the abandon
 *                         rule); LockTest is 0 again at the end
 *   haltest first [s]     for s seconds (default 60) `first` children, two at
 *                         a time, over and over: does the HAL's work at a
 *                         process's first entry (its lookup of the program,
 *                         hal32/vxd.c own_lookup) get in the way of the
 *                         loader? A child that hangs is ended after 30 s
 *   haltest fault ENTRY KIND [AFTER [COUNT [ROLE]]]  item 12
 *                         (docs/history/plans/seh-plan.md section 6): a victim child (role by
 *                         entry, or ROLE: dd, tex7, d3d8, modes) armed with
 *                         SehTest for its pid, a bystander child beside it,
 *                         then a dd pass and the leak check
 *   haltest fault arm ENTRY KIND [AFTER [COUNT [PID]]]  only the switches
 *                         (PID in hex; none: any process but this one)
 *   haltest fault all KIND  the above for every entry with a role (3-15,
 *                         17-19, 23-25; modes for 12, 13: full screen, no
 *                         bystander)
 *   haltest fault disarm  SehTest kind 255
 *   haltest set NAME N    HKLM\Software\W98NV50\nv50 NAME = N (DWORD; the
 *                         HAL reads LockOff, LockHoldMs, LockTest at the
 *                         next DriverInit or ContextCreate)
 *   haltest start wait|leave CMD...  a launcher: starts CMD and waits for
 *                         it, or ends at once (settings through the program
 *                         that started a game, hal32/games.h). CMD may be
 *                         another `haltest start`. No DirectDraw of its own
 *   haltest role ROLE ... one child (below), also to start from outside:
 *                         `role kill` for rcagent's kill
 *
 * The parent starts children of itself (CreateProcessA), synchronises
 * them with named events and sums their exit codes (each child's failure
 * count). Every child is windowed (DDSCL_NORMAL, D3D8 Windowed) so that
 * none takes the others' surfaces. Roles:
 *   dd [n]      offscreen surfaces: colour fill, Blt to a second, Lock and
 *               read back every pixel; n iterations, 0: until stopped
 *   tex7        DX7: a mipmapped texture created, locked, filled, released
 *               (CreateSurfaceEx without the Win16 lock, docs/ddi/runtime.md 5)
 *   d3d8 k      D3D8 windowed device: textures created and released, a
 *               quad textured with the newest (its colour encodes the
 *               loop count) drawn into a lockable target, the centre read
 *   sb8 k       D3D8 state blocks with the partner (haltest sb)
 *   kill [win]  the tex7 loop, each iteration announced (log and event);
 *               win: with a visible window of its own (endtask)
 *   abandon [same]  one DX7 texture with LockTest armed, then waits (or
 *               goes on for 10 iterations)
 *   first       a thread that starts processes and loads DLLs without a
 *               pause, while the main one makes a D3D8 device, its first
 *               HAL entries, and draws
 *   none        ends at once (what `first` starts)
 *   mix [n]     one process: a d3d8 and a dd iteration in turn, n times
 *               (what needs two processes and what does not)
 * The leak check is the parent's: video memory (GetAvailableVidMem) and
 * the VxD's buffer objects (BO_STATS) back where they were once every
 * child is gone.
 *
 * Every line goes where the driver logs (common/tlog.h): "haltest: ..."
 * from the parent, "haltest: ROLE PID: ..." from a child; failures contain
 * "FAIL"; the last line is "haltest: done: N failure(s)". What the HAL
 * logs meanwhile (the "entered while" lines without the lock, the lock's
 * loud lines and takeovers) is in the same log.
 */
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <ddraw.h>
#include <d3d8.h>
#include "nv50core/api.h"
#include "../common/tlog.h"

#define EV_STOP  "w98nv50.haltest.stop"        /* manual reset: the children stop */
#define EV_ITER  "w98nv50.haltest.iter"        /* auto reset: a kill child started an iteration */
#define EV_HELD  "w98nv50.haltest.held"        /* the abandon child's CreateSurfaceEx returned */
#define EV_GO    "w98nv50.haltest.go"          /* the abandon child may make its texture (LockTest is armed) */
#define EV_SB    "w98nv50.haltest.sb%d"        /* sb8 k recorded its BEGIN (k = 0, 1) */

static int fails;
static char prefix[48] = "haltest: ";
static HANDLE stop_ev;
static DWORD deadline;                  /* GetTickCount after which a child stops on its own (0: none) */

/* no C runtime: GCC turns zeroing loops into memset calls */
void *memset(void *d, int c, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    while (n--) *p++ = (BYTE)c;
    return d;
}

static void say(const char *fmt, ...)
{
    char buf[700];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    tlog_say(prefix, buf);
}

static void check(BOOL ok, const char *fmt, ...)
{
    char buf[600];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    if (!ok) fails++;
    say("%s %s", ok ? "ok  " : "FAIL", buf);
}

static BOOL stopped(void)
{
    if (stop_ev && WaitForSingleObject(stop_ev, 0) == WAIT_OBJECT_0) return TRUE;
    return deadline && (LONG)(GetTickCount() - deadline) >= 0;
}

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

static DWORD rnd_state;
static DWORD rnd(DWORD n)
{
    rnd_state = rnd_state * 1103515245u + 12345u;
    return n ? (rnd_state >> 8) % n : 0;
}

/* ------------------------------------------------------------ command line */

static const char *args[8];
static int nargs;
static char argbuf[512];

static void parse_args(void)
{
    const char *c = GetCommandLineA();
    char *o = argbuf;
    if (*c == '"') { c++; while (*c && *c != '"') c++; if (*c) c++; }
    else while (*c && *c != ' ') c++;
    while (*c && nargs < 8 && o < argbuf + sizeof argbuf - 2) {
        while (*c == ' ') c++;
        if (!*c) break;
        args[nargs++] = o;
        while (*c && *c != ' ' && o < argbuf + sizeof argbuf - 2) *o++ = *c++;
        *o++ = 0;
    }
}

static DWORD num(const char *s, DWORD dflt)
{
    DWORD v = 0;
    if (!s || *s < '0' || *s > '9') return dflt;
    while (*s >= '0' && *s <= '9') v = v * 10 + (DWORD)(*s++ - '0');
    return v;
}

static BOOL is(int i, const char *s) { return i < nargs && lstrcmpiA(args[i], s) == 0; }

/* a process id as haltest and the HAL print it (hex, an optional 0x) */
static DWORD hexnum(const char *s)
{
    DWORD v = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    for (; *s; s++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10 : *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;
        if (d < 0) break;
        v = v * 16 + (DWORD)d;
    }
    return v;
}

/* ------------------------------------------------------------ VxD, registry */

static HANDLE vxd = INVALID_HANDLE_VALUE;

static BOOL bo_stats(struct nv50_bo_stats_out *s)
{
    DWORD got = 0;
    ZeroMemory(s, sizeof *s);
    if (vxd == INVALID_HANDLE_VALUE) vxd = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    return vxd != INVALID_HANDLE_VALUE &&
           DeviceIoControl(vxd, NV50_IOCTL_BO_STATS, NULL, 0, s, sizeof *s, &got, NULL) && got == sizeof *s;
}

static BOOL reg_set(const char *name, DWORD v)
{
    HKEY k;
    DWORD disp;
    LONG e = RegCreateKeyExA(HKEY_LOCAL_MACHINE, "Software\\W98NV50\\nv50", 0, NULL, 0, KEY_WRITE, NULL, &k, &disp);
    if (e != ERROR_SUCCESS) return FALSE;
    e = RegSetValueExA(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof v);
    RegCloseKey(k);
    return e == ERROR_SUCCESS;
}

static DWORD reg_get(const char *name)
{
    HKEY k;
    DWORD v = 0, type = 0, n = sizeof v;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\W98NV50\\nv50", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExA(k, name, NULL, &type, (BYTE *)&v, &n) != ERROR_SUCCESS || type != REG_DWORD) v = 0;
        RegCloseKey(k);
    }
    return v;
}

/* ------------------------------------------------------------ children */

typedef struct { PROCESS_INFORMATION pi; char what[64]; DWORD t0; } CHILD;

static BOOL spawn(CHILD *c, const char *role_args)
{
    char self[MAX_PATH], cmd[MAX_PATH + 96];
    STARTUPINFOA si;
    GetModuleFileNameA(NULL, self, sizeof self);
    wsprintfA(cmd, "\"%s\" role %s", self, role_args);
    lstrcpynA(c->what, role_args, sizeof c->what);
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    ZeroMemory(&c->pi, sizeof c->pi);
    c->t0 = GetTickCount();
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &c->pi)) {
        check(FALSE, "CreateProcess of %s (error %lu)", role_args, GetLastError());
        c->pi.hProcess = NULL;
        return FALSE;
    }
    say("child %s: pid %08lx", role_args, c->pi.dwProcessId);
    return TRUE;
}

/* wait for it; its exit code is its failure count */
static DWORD reap(CHILD *c, DWORD timeout_ms)
{
    DWORD code = 0;
    if (!c->pi.hProcess) return 1;
    if (WaitForSingleObject(c->pi.hProcess, timeout_ms) != WAIT_OBJECT_0) {
        check(FALSE, "child %s (pid %08lx) did not end in %lu ms: terminated", c->what, c->pi.dwProcessId, timeout_ms);
        TerminateProcess(c->pi.hProcess, 255);
        WaitForSingleObject(c->pi.hProcess, 5000);
        code = 1;
    } else if (!GetExitCodeProcess(c->pi.hProcess, &code)) {
        code = 1;
    }
    CloseHandle(c->pi.hThread);
    CloseHandle(c->pi.hProcess);
    c->pi.hProcess = NULL;
    return code;
}

/* ------------------------------------------------------------ DirectDraw helpers */

static DWORD bpp_of(LPDIRECTDRAW dd)
{
    DDSURFACEDESC sd;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDraw_GetDisplayMode(dd, &sd))) return 0;
    return sd.ddpfPixelFormat.dwRGBBitCount;
}

static HRESULT offscreen(LPDIRECTDRAW dd, DWORD w, DWORD h, LPDIRECTDRAWSURFACE *out)
{
    DDSURFACEDESC sd;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    sd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    sd.dwWidth = w;
    sd.dwHeight = h;
    *out = NULL;
    return IDirectDraw_CreateSurface(dd, &sd, out, NULL);
}

static DWORD vid_free(LPDIRECTDRAW dd)
{
    LPDIRECTDRAW2 dd2 = NULL;
    DDSCAPS caps;
    DWORD total = 0, free_ = 0;
    if (!dd || FAILED(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2))) return 0;
    caps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    IDirectDraw2_GetAvailableVidMem(dd2, &caps, &total, &free_);
    IDirectDraw2_Release(dd2);
    return free_;
}

/* ------------------------------------------------------------ role dd */

/* one dd iteration: 0 right, 1 wrong pixels, 2 an error (each logged a
 * few times). DDERR_SURFACEBUSY from Blt or Lock is the runtime refusing
 * while another process holds a video-memory lock (a D3D8 LockRect of its
 * target; DDBLT_WAIT does not wait for it, 2026-11-14): retried for up to
 * 2 s, as an application would, and counted (dd_busy). */
static DWORD dd_logged, dd_busy;

static HRESULT busy_retry(HRESULT hr, DWORD *t0)
{
    if (hr != DDERR_SURFACEBUSY) return hr;
    if (!*t0) *t0 = GetTickCount();
    if (GetTickCount() - *t0 > 2000) return hr;
    dd_busy++;
    Sleep(1);
    return S_FALSE;                     /* again */
}
static int dd_step(LPDIRECTDRAW dd, DWORD bpp, DWORD i)
{
    LPDIRECTDRAWSURFACE a, b;
    DDBLTFX fx;
    DDSURFACEDESC sd;
    DWORD c = ((i + 1) * 0x9E3779B1u ^ GetCurrentProcessId()) & (bpp == 16 ? 0xFFFF : 0xFFFFFFFF), bad = 0, got0 = 0, x, y;
    HRESULT hr;
    int r = 0;
    if (FAILED(hr = offscreen(dd, 64, 64, &a))) {
        if (dd_logged++ < 8) check(FALSE, "dd %lu: create A (%08lx)", i, hr);
        return 2;
    }
    if (FAILED(hr = offscreen(dd, 64, 64, &b))) {
        if (dd_logged++ < 8) check(FALSE, "dd %lu: create B (%08lx)", i, hr);
        IDirectDrawSurface_Release(a);
        return 2;
    }
    ZeroMemory(&fx, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = c;
    {
        DWORD t0 = 0;
        while ((hr = busy_retry(IDirectDrawSurface_Blt(a, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx), &t0)) == S_FALSE)
            ;
        t0 = 0;
        if (SUCCEEDED(hr))
            while ((hr = busy_retry(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT, NULL), &t0)) == S_FALSE)
                ;
    }
    if (FAILED(hr)) {
        if (dd_logged++ < 8) check(FALSE, "dd %lu: Blt (%08lx)", i, hr);
        r = 2;
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (!r) {
        DWORD t0 = 0;
        while ((hr = busy_retry(IDirectDrawSurface_Lock(b, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL), &t0)) == S_FALSE)
            ;
    }
    if (!r && SUCCEEDED(hr)) {
        for (y = 0; y < 64; y++)
            for (x = 0; x < 64; x++) {
                const BYTE *p = (const BYTE *)sd.lpSurface + y * sd.lPitch + x * (bpp / 8);
                DWORD v = bpp == 16 ? *(const WORD *)p : *(const DWORD *)p;
                if (v != c && !bad++) got0 = v;
            }
        IDirectDrawSurface_Unlock(b, NULL);
        if (bad) {
            if (dd_logged++ < 8)
                check(FALSE, "dd %lu: %lu of 4096 pixels not the fill colour %08lx (first %08lx)", i, bad, c, got0);
            r = 1;
        }
    } else if (!r) {
        if (dd_logged++ < 8) check(FALSE, "dd %lu: Lock (%08lx)", i, hr);
        r = 2;
    }
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(a);
    return r;
}

static LPDIRECTDRAW dd_open(DWORD *bpp)
{
    LPDIRECTDRAW dd = NULL;
    HRESULT hr;
    if (FAILED(hr = DirectDrawCreate(NULL, &dd, NULL))) { check(FALSE, "DirectDrawCreate (%08lx)", hr); return NULL; }
    IDirectDraw_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL);
    *bpp = bpp_of(dd);
    if (*bpp != 16 && *bpp != 32) {
        say("info: the desktop is at %lu bpp: dd runs at 16 and 32 only", *bpp);
        IDirectDraw_Release(dd);
        return NULL;
    }
    return dd;
}

static int role_dd(DWORD iters)
{
    DWORD bpp, i, n[3] = { 0, 0, 0 };
    LPDIRECTDRAW dd = dd_open(&bpp);
    if (!dd) return fails;
    for (i = 0; iters ? i < iters : !stopped(); i++) {
        n[dd_step(dd, bpp, i)]++;
        if (!(i & 15)) pump();
    }
    check(!n[1] && !n[2], "dd: %lu iterations, %lu with wrong pixels, %lu with errors; %lu SURFACEBUSY retries", i, n[1],
          n[2], dd_busy);
    IDirectDraw_Release(dd);
    return fails;
}

/* ------------------------------------------------------------ role tex7 / kill / abandon */

static LPDIRECTDRAW7 dd7_create(void)
{
    LPDIRECTDRAW7 dd = NULL;
    HRESULT hr = DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL);
    if (FAILED(hr)) { check(FALSE, "DirectDrawCreateEx (%08lx)", hr); return NULL; }
    IDirectDraw7_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL);
    return dd;
}

/* one DX7 texture of 64x64x32 with 4 levels: created, level 0 locked and
 * filled, released; FALSE on a failure (counted) */
static BOOL tex7_once(LPDIRECTDRAW7 dd, DWORD i)
{
    LPDIRECTDRAWSURFACE7 t = NULL;
    DDSURFACEDESC2 sd;
    HRESULT hr;
    DWORD x, y;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | DDSD_MIPMAPCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX | DDSCAPS_VIDEOMEMORY;
    sd.dwWidth = sd.dwHeight = 64;
    sd.dwMipMapCount = 4;
    sd.ddpfPixelFormat.dwSize = sizeof sd.ddpfPixelFormat;
    sd.ddpfPixelFormat.dwFlags = DDPF_RGB | DDPF_ALPHAPIXELS;
    sd.ddpfPixelFormat.dwRGBBitCount = 32;
    sd.ddpfPixelFormat.dwRBitMask = 0x00FF0000;
    sd.ddpfPixelFormat.dwGBitMask = 0x0000FF00;
    sd.ddpfPixelFormat.dwBBitMask = 0x000000FF;
    sd.ddpfPixelFormat.dwRGBAlphaBitMask = 0xFF000000;
    if (FAILED(hr = IDirectDraw7_CreateSurface(dd, &sd, &t, NULL))) {
        check(FALSE, "tex7 %lu: CreateSurface of a mipmapped texture (%08lx)", i, hr);
        return FALSE;
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (SUCCEEDED(hr = IDirectDrawSurface7_Lock(t, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) {
        for (y = 0; y < 64; y++)
            for (x = 0; x < 64; x++) ((DWORD *)((BYTE *)sd.lpSurface + y * sd.lPitch))[x] = 0xFF000000 | (i * 0x10203 + x + y);
        IDirectDrawSurface7_Unlock(t, NULL);
    } else {
        check(FALSE, "tex7 %lu: Lock (%08lx)", i, hr);
    }
    IDirectDrawSurface7_Release(t);
    return SUCCEEDED(hr);
}

/* `role kill win` (haltest endtask): a visible window with a title of
 * its own, so that the Close Program dialog lists the child apart from
 * the parent (both are "Haltest" without one); the tex7 loop pumps it only
 * every 16 iterations, so with LockHoldMs Windows finds it not responding,
 * as a game hung inside the HAL */
#define ENDTASK_TITLE "zz endtask victim"
static void victim_window(void)
{
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "haltest_victim";
    wc.hbrBackground = (HBRUSH)(COLOR_BTNSHADOW + 1);
    RegisterClassA(&wc);
    CreateWindowExA(0, "haltest_victim", ENDTASK_TITLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 320, 120, NULL, NULL,
                    wc.hInstance, NULL);
    pump();
}

static int role_tex7(BOOL announce)
{
    LPDIRECTDRAW7 dd = dd7_create();
    HANDLE iter = announce ? OpenEventA(EVENT_MODIFY_STATE, FALSE, EV_ITER) : NULL;
    DWORD i, bad = 0;
    if (!dd) return fails;
    for (i = 0; !stopped(); i++) {
        if (announce) {
            say("kill: iteration %lu", i);
            if (iter) SetEvent(iter);
        }
        if (!tex7_once(dd, i) && ++bad > 8) break;
        if (!(i & 15)) pump();
    }
    check(!bad, "tex7: %lu iterations, %lu failed", i, bad);
    IDirectDraw7_Release(dd);
    return fails;
}

/* LockTest is armed (the parent set it): the first CreateSurfaceEx in the
 * system after this process's DriverInit returns without hal_leave. Here
 * it is this thread's texture; then no further DirectDraw call (a Lock
 * would be the same thread entering again: the abandon rule) until
 * stopped, or with `same` 10 more textures by this thread at once. */
static int role_abandon(BOOL same)
{
    LPDIRECTDRAW7 dd = dd7_create();
    LPDIRECTDRAWSURFACE7 t = NULL;
    HANDLE held = OpenEventA(EVENT_MODIFY_STATE, FALSE, EV_HELD), go = OpenEventA(SYNCHRONIZE, FALSE, EV_GO);
    DDSURFACEDESC2 sd;
    DWORD i, t0, bad = 0;
    HRESULT hr;
    if (!dd) return fails;
    if (!go || WaitForSingleObject(go, 60000) != WAIT_OBJECT_0) {
        check(FALSE, "abandon: the parent's go did not come in 60 s");
        IDirectDraw7_Release(dd);
        return fails;
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY;
    sd.dwWidth = sd.dwHeight = 64;
    hr = IDirectDraw7_CreateSurface(dd, &sd, &t, NULL);
    check(SUCCEEDED(hr), "abandon: a texture made with LockTest armed (%08lx); tid %08lx", hr, GetCurrentThreadId());
    if (held) SetEvent(held);
    if (same) {
        t0 = GetTickCount();
        for (i = 1; i <= 10; i++)
            if (!tex7_once(dd, i)) bad++;
        check(!bad && GetTickCount() - t0 < 5000, "abandon same: 10 more textures by the same thread in %lu ms, %lu failed",
              GetTickCount() - t0, bad);
    } else {
        while (!stopped()) Sleep(50);
    }
    if (t) IDirectDrawSurface7_Release(t);
    IDirectDraw7_Release(dd);
    return fails;
}

/* ------------------------------------------------------------ D3D8 */

typedef IDirect3D8 *(WINAPI *CREATE8)(UINT);
typedef struct { float x, y, z, rhw; DWORD c; float u, v; } TTLV;
#define TTLV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1)
#define RT_W 64

static IDirect3D8 *d3d;
static IDirect3DDevice8 *dev;
static IDirect3DSurface8 *rt;
static DWORD rt_bpp;

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }

static BOOL d3d8_open(int k)
{
    HMODULE lib = LoadLibraryA("d3d8.dll");
    CREATE8 create = lib ? (CREATE8)(void *)GetProcAddress(lib, "Direct3DCreate8") : NULL;
    D3DDISPLAYMODE dm;
    D3DPRESENT_PARAMETERS pp;
    WNDCLASSA wc;
    HWND hwnd;
    HRESULT hr;
    if (!create || !(d3d = create(D3D_SDK_VERSION))) {
        check(FALSE, "Direct3DCreate8 (d3d8.dll %s)", lib ? "loaded" : "missing");
        return FALSE;
    }
    if (FAILED(hr = IDirect3D8_GetAdapterDisplayMode(d3d, D3DADAPTER_DEFAULT, &dm))) {
        check(FALSE, "GetAdapterDisplayMode (%08lx)", hr);
        return FALSE;
    }
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "haltest";
    RegisterClassA(&wc);
    hwnd = CreateWindowExA(WS_EX_TOOLWINDOW, "haltest", "haltest", WS_POPUP | WS_VISIBLE, 8 + 72 * k, 8, RT_W, RT_W, NULL,
                           NULL, wc.hInstance, NULL);
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_COPY;
    pp.BackBufferFormat = dm.Format;
    pp.BackBufferWidth = RT_W;
    pp.BackBufferHeight = RT_W;
    pp.hDeviceWindow = hwnd;
    hr = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                 &dev);
    if (FAILED(hr)) {
        check(FALSE, "CreateDevice HAL windowed (%08lx)", hr);
        return FALSE;
    }
    rt_bpp = dm.Format == D3DFMT_R5G6B5 ? 16 : 32;
    if (FAILED(hr = IDirect3DDevice8_CreateRenderTarget(dev, RT_W, RT_W, dm.Format, D3DMULTISAMPLE_NONE, TRUE, &rt)) ||
        FAILED(hr = IDirect3DDevice8_SetRenderTarget(dev, rt, NULL))) {
        check(FALSE, "lockable render target (%08lx)", hr);
        return FALSE;
    }
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MINFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice8_SetVertexShader(dev, TTLV_FVF);
    return TRUE;
}

static void d3d8_close(void)
{
    if (rt) IDirect3DSurface8_Release(rt);
    if (dev) IDirect3DDevice8_Release(dev);
    if (d3d) IDirect3D8_Release(d3d);
    rt = NULL;
    dev = NULL;
    d3d = NULL;
}

static void quad(DWORD diffuse)
{
    TTLV v[4];
    static const float qx[4] = { 0, RT_W, 0, RT_W }, qy[4] = { 0, 0, RT_W, RT_W };
    int i;
    for (i = 0; i < 4; i++) {
        v[i].x = qx[i];
        v[i].y = qy[i];
        v[i].z = 0.5f;
        v[i].rhw = 1.0f;
        v[i].c = diffuse;
        v[i].u = qx[i] / RT_W;
        v[i].v = qy[i] / RT_W;
    }
    if (SUCCEEDED(IDirect3DDevice8_BeginScene(dev))) {
        IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof v[0]);
        IDirect3DDevice8_EndScene(dev);
    }
}

/* the target's centre as X8R8G8B8 (16 bpp widened); ~0 when it cannot be read */
static DWORD centre(void)
{
    D3DLOCKED_RECT lr;
    DWORD v, r, g, b;
    const BYTE *p;
    if (FAILED(IDirect3DSurface8_LockRect(rt, &lr, NULL, D3DLOCK_READONLY))) return ~0u;
    p = (const BYTE *)lr.pBits + (RT_W / 2) * lr.Pitch + (RT_W / 2) * (rt_bpp / 8);
    v = rt_bpp == 16 ? *(const WORD *)p : *(const DWORD *)p & 0x00FFFFFF;
    IDirect3DSurface8_UnlockRect(rt);
    if (rt_bpp == 32) return v;
    r = (v >> 11) & 31; g = (v >> 5) & 63; b = v & 31;
    return (r << 19 | (r >> 2) << 16) | (g << 10 | (g >> 4) << 8) | (b << 3 | b >> 2);
}

static BOOL near_(DWORD a, DWORD b)
{
    int s, tol = rt_bpp == 16 ? 8 : 1;
    for (s = 0; s < 24; s += 8) {
        int d = (int)((a >> s) & 0xFF) - (int)((b >> s) & 0xFF);
        if (d < -tol || d > tol) return FALSE;
    }
    return TRUE;
}

static IDirect3DTexture8 *solid_tex(DWORD c)
{
    IDirect3DTexture8 *t = NULL;
    D3DLOCKED_RECT lr;
    UINT x, y;
    if (FAILED(IDirect3DDevice8_CreateTexture(dev, 16, 16, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t))) return NULL;
    if (FAILED(IDirect3DTexture8_LockRect(t, 0, &lr, NULL, 0))) {
        IDirect3DTexture8_Release(t);
        return NULL;
    }
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) ((DWORD *)((BYTE *)lr.pBits + y * lr.Pitch))[x] = c;
    IDirect3DTexture8_UnlockRect(t, 0);
    return t;
}

/* one d3d8 iteration with the ring of the 4 newest textures: 0 right,
 * 1 a wrong picture, 2 no texture */
static DWORD d3d8_logged;
static int d3d8_step(int k, DWORD i, IDirect3DTexture8 **ring)
{
    DWORD c = 0xFF000000 | ((i * 0x45 + (DWORD)k * 0x60) & 0xFF) << 16 | ((i * 0x9B + 0x40) & 0xFF) << 8 |
              ((i * 0x23 + 0x80 + (DWORD)k * 0x30) & 0xFF), got;
    IDirect3DTexture8 *t = solid_tex(c);
    if (!t) {
        if (d3d8_logged++ < 8) check(FALSE, "d3d8 %lu: CreateTexture/LockRect", i);
        return 2;
    }
    if (ring[i & 3]) IDirect3DTexture8_Release(ring[i & 3]);
    ring[i & 3] = t;
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0x00202020, 1.0f, 0);
    IDirect3DDevice8_SetTexture(dev, 0, (IDirect3DBaseTexture8 *)t);
    quad(0xFFFFFFFF);
    got = centre();
    if (near_(got, c & 0x00FFFFFF)) return 0;
    if (d3d8_logged++ < 8)
        check(FALSE, "d3d8 %lu: the centre is %06lx, want the newest texture's %06lx", i, got, c & 0x00FFFFFF);
    return 1;
}

static void ring_free(IDirect3DTexture8 **ring)
{
    int j;
    IDirect3DDevice8_SetTexture(dev, 0, NULL);
    for (j = 0; j < 4; j++)
        if (ring[j]) IDirect3DTexture8_Release(ring[j]);
}

static int role_d3d8(int k)
{
    IDirect3DTexture8 *ring[4] = { NULL, NULL, NULL, NULL };
    DWORD i, n[3] = { 0, 0, 0 };
    if (!d3d8_open(k)) { d3d8_close(); return fails; }
    for (i = 0; !stopped(); i++) {
        n[d3d8_step(k, i, ring)]++;
        if (!(i & 7)) pump();
    }
    ring_free(ring);
    check(!n[1] && !n[2], "d3d8: %lu iterations, %lu wrong pictures, %lu textures not made", i, n[1], n[2]);
    d3d8_close();
    return fails;
}

/* mix n: one process, a d3d8 and a dd iteration in turn (whether what
 * stress shows needs two processes) */
static int role_mix(DWORD iters)
{
    IDirect3DTexture8 *ring[4] = { NULL, NULL, NULL, NULL };
    DWORD i, bpp, nd[3] = { 0, 0, 0 }, n3[3] = { 0, 0, 0 };
    LPDIRECTDRAW dd = dd_open(&bpp);
    if (!dd) return fails;
    if (!d3d8_open(0)) { d3d8_close(); IDirectDraw_Release(dd); return fails; }
    for (i = 0; i < iters && !stopped(); i++) {
        n3[d3d8_step(0, i, ring)]++;
        nd[dd_step(dd, bpp, i)]++;
        if (!(i & 7)) pump();
    }
    ring_free(ring);
    check(!n3[1] && !n3[2] && !nd[1] && !nd[2],
          "mix: %lu iterations: d3d8 %lu wrong pictures, %lu textures not made; dd %lu with wrong pixels, %lu with errors, "
          "%lu SURFACEBUSY retries",
          i, n3[1], n3[2], nd[1], nd[2], dd_busy);
    d3d8_close();
    IDirectDraw_Release(dd);
    return fails;
}

/* sb8 k: in round r the one who goes first (k == r & 1) records first;
 * the calls are BeginStateBlock(first), BeginStateBlock(second),
 * EndStateBlock(first), EndStateBlock(second), each followed by a Clear
 * and a lock of the target (which flush the runtime's command buffer)
 * before the partner is told. Each side releases its own semaphore twice
 * a round and waits for the partner's twice (auto-reset events lost a
 * signal set twice before the partner's wait). Then each applies its
 * block over other values and draws: the centre must be the block's
 * TEXTUREFACTOR, selected by the block's stage state. (The D3D8 runtime
 * hands a block to the driver whole at EndStateBlock, BEGIN, states and
 * END in one batch, 2026-11-14: the HAL sees the two recordings one after
 * the other however the calls interleave.) */
static void flush(void)
{
    IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0x00101010, 1.0f, 0);
    centre();
}

static BOOL partner(HANDLE other, DWORD r, const char *what)
{
    if (WaitForSingleObject(other, 10000) == WAIT_OBJECT_0) return TRUE;
    check(FALSE, "sb8 round %lu: the partner's %s did not come in 10 s", r, what);
    return FALSE;
}

static int role_sb8(int k)
{
    char name[64];
    HANDLE mine, other;
    DWORD r, bad = 0, h;
    if (!d3d8_open(k)) { d3d8_close(); return fails; }
    wsprintfA(name, EV_SB, k);
    mine = OpenSemaphoreA(SEMAPHORE_MODIFY_STATE | SYNCHRONIZE, FALSE, name);
    wsprintfA(name, EV_SB, !k);
    other = OpenSemaphoreA(SEMAPHORE_MODIFY_STATE | SYNCHRONIZE, FALSE, name);
    if (!mine || !other) { check(FALSE, "sb8: the partner's events"); d3d8_close(); return fails; }
    for (r = 0; r < 20 && !stopped(); r++) {
        BOOL first = (int)(r & 1) == k, ok = TRUE;
        DWORD block = 0xFF000000 | (0x30 + 0x40 * (DWORD)k + r) << 16 | (0x90 - r) << 8 | (0x20 + 0x60 * (DWORD)k);
        DWORD later = 0xFF0000FF ^ (r << 8), diffuse = 0xFF00FF00 ^ (DWORD)k, got;
        HRESULT hr;
        if (!first) ok = partner(other, r, "BEGIN");
        IDirect3DDevice8_BeginStateBlock(dev);
        IDirect3DDevice8_SetRenderState(dev, D3DRS_TEXTUREFACTOR, block);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
        flush();
        ReleaseSemaphore(mine, 1, NULL);        /* my BEGIN is in the HAL */
        if (ok) ok = partner(other, r, first ? "BEGIN" : "END");
        h = 0;
        hr = IDirect3DDevice8_EndStateBlock(dev, &h);
        flush();
        ReleaseSemaphore(mine, 1, NULL);        /* my END is in the HAL */
        if (ok && first) ok = partner(other, r, "END");
        if (!ok) { bad++; break; }
        if (FAILED(hr) || !h) {
            check(FALSE, "sb8 round %lu: EndStateBlock (%08lx)", r, hr);
            bad++;
            continue;
        }
        IDirect3DDevice8_SetRenderState(dev, D3DRS_TEXTUREFACTOR, later);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        IDirect3DDevice8_SetTexture(dev, 0, NULL);
        IDirect3DDevice8_ApplyStateBlock(dev, h);
        quad(diffuse);
        got = centre();
        if (!near_(got, block & 0x00FFFFFF) && bad++ < 8)
            check(FALSE, "sb8 round %lu (%s): the centre is %06lx, want the block's %06lx (after: %06lx, diffuse %06lx)", r,
                  first ? "recorded first" : "recorded second", got, block & 0x00FFFFFF, later & 0x00FFFFFF,
                  diffuse & 0x00FFFFFF);
        IDirect3DDevice8_DeleteStateBlock(dev, h);
    }
    check(!bad, "sb8: %lu rounds, %lu wrong", r, bad);
    d3d8_close();
    return fails;
}

/* ------------------------------------------------------------ parent: subcommands */

static LPDIRECTDRAW parent_dd;

/* video memory and the VxD's BOs back where they were (polled up to 10 s:
 * DDHELP's cleanup and the VxD's reclaim may take a moment) */
/* the BOs that stay once the first Direct3D context has drawn (the 3D
 * buffers, 20 MB, until the DLL goes): a child draws once before the
 * parent counts, so the count after compares like with like */
static void warm_up(void)
{
    CHILD w;
    if (spawn(&w, "mix 2")) reap(&w, 60000);
}

static void leak_check(const char *what, DWORD free0, const struct nv50_bo_stats_out *s0, BOOL have0)
{
    struct nv50_bo_stats_out s;
    DWORD t0 = GetTickCount(), free1 = 0;
    BOOL have = FALSE;
    for (;;) {
        free1 = vid_free(parent_dd);
        have = have0 && bo_stats(&s);
        if (free1 == free0 && (!have || (s.count <= s0->count && !s.waiting))) break;
        if (GetTickCount() - t0 > 10000) break;
        Sleep(250);
    }
    check(free1 == free0, "%s: GetAvailableVidMem %lu KB free before, %lu KB after (%lu ms)", what, free0 >> 10,
          free1 >> 10, GetTickCount() - t0);
    if (have)
        check(s.count <= s0->count && !s.waiting,
              "%s: VxD BOs %lu (%lu KB) before, %lu (%lu KB) after, %lu waiting; reclaimed since load %lu, processes %lu",
              what, s0->count, s0->kb, s.count, s.kb, s.waiting, s.reclaimed, s.processes);
}

/* the children: "dd,tex7,d3d8,d3d8" by default, or a list of roles
 * (dd, tex7, d3d8, mix) separated by commas; the d3d8 ones numbered */
static void sub_stress(DWORD secs, const char *list)
{
    CHILD c[8];
    char role[8][16];
    struct nv50_bo_stats_out s0;
    DWORD free0, code, i, n = 0, k3 = 0;
    BOOL have0;
    const char *p = list ? list : "dd,tex7,d3d8,d3d8";
    warm_up();
    free0 = vid_free(parent_dd);
    have0 = bo_stats(&s0);
    while (*p && n < 8) {
        char name[8];
        int j = 0;
        while (*p && *p != ',' && j < 7) name[j++] = *p++;
        name[j] = 0;
        if (*p == ',') p++;
        if (!lstrcmpiA(name, "dd")) lstrcpyA(role[n++], "dd 0");
        else if (!lstrcmpiA(name, "tex7")) lstrcpyA(role[n++], "tex7");
        else if (!lstrcmpiA(name, "mix")) lstrcpyA(role[n++], "mix 1000000");
        else if (!lstrcmpiA(name, "d3d8")) wsprintfA(role[n++], "d3d8 %lu", k3++);
        else check(FALSE, "stress: unknown role %s", name);
    }
    say("stress: %lu s, %s; LockOff %lu, LockHoldMs %lu", secs, list ? list : "dd,tex7,d3d8,d3d8", reg_get("LockOff"),
        reg_get("LockHoldMs"));
    ResetEvent(stop_ev);
    for (i = 0; i < n; i++) spawn(&c[i], role[i]);
    for (i = 0; i < secs * 4; i++) Sleep(250);
    SetEvent(stop_ev);
    for (i = 0; i < n; i++) {
        code = reap(&c[i], 120000);
        check(code == 0, "stress: child %s: %lu failure(s)", c[i].what, code);
    }
    leak_check("stress", free0, &s0, have0);
}

/* ------------------------------------------------------------ start */

/* The command line behind `start wait|leave`, its quotes as they are */
static int sub_start(BOOL wait)
{
    const char *c = GetCommandLineA();
    PROCESS_INFORMATION pi;
    STARTUPINFOA si;
    DWORD code = 0;
    int i;
    if (*c == '"') for (c++; *c && *c != '"'; c++) ;
    for (i = 0; i < 3; i++) {
        while (*c && *c != ' ') c++;
        while (*c == ' ') c++;
    }
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessA(NULL, (char *)c, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        check(FALSE, "start: CreateProcess of %s (error %lu)", c, GetLastError());
        return 1;
    }
    say("start: pid %08lx started pid %08lx%s: %s", GetCurrentProcessId(), pi.dwProcessId, wait ? "" : " and ends", c);
    if (!wait) return 0;
    WaitForInputIdle(pi.hProcess, 5000);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    say("start: pid %08lx ended with %lu", pi.dwProcessId, code);
    return (int)code;
}

/* ------------------------------------------------------------ first */

static volatile LONG first_stop, first_procs, first_dlls;

static DWORD WINAPI first_loader(void *arg)
{
    static const char *const dlls[] = { "WINMM.DLL", "COMDLG32.DLL", "WINSPOOL.DRV", "OLEAUT32.DLL" };
    char self[MAX_PATH], cmd[MAX_PATH + 32];
    PROCESS_INFORMATION pi;
    STARTUPINFOA si;
    HMODULE m;
    DWORD i;
    (void)arg;
    GetModuleFileNameA(NULL, self, sizeof self);
    for (i = 0; !first_stop; i++) {
        if ((m = LoadLibraryA(dlls[i % 4])) != NULL) {
            FreeLibrary(m);
            first_dlls++;
        }
        if (i % 4) continue;
        wsprintfA(cmd, "\"%s\" role none", self);
        ZeroMemory(&si, sizeof si);
        si.cb = sizeof si;
        if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) continue;
        first_procs++;
        WaitForSingleObject(pi.hProcess, 5000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    return 0;
}

static int role_first(void)
{
    IDirect3DTexture8 *ring[4] = { NULL, NULL, NULL, NULL };
    DWORD id, i;
    HANDLE t;
    t = CreateThread(NULL, 0, first_loader, NULL, 0, &id);
    if (d3d8_open(0)) {
        for (i = 0; i < 3; i++) d3d8_step(0, i, ring);
        ring_free(ring);
    }
    first_stop = 1;
    check(WaitForSingleObject(t, 20000) == WAIT_OBJECT_0, "first: the loader thread ends");
    d3d8_close();
    say("first: %ld process(es) started, %ld DLL load(s) meanwhile", first_procs, first_dlls);
    return fails;
}

static void sub_first(DWORD secs)
{
    DWORD end = GetTickCount() + secs * 1000, n = 0, bad = 0;
    CHILD c[2];
    int i;
    while ((LONG)(GetTickCount() - end) < 0) {
        for (i = 0; i < 2; i++) spawn(&c[i], "first");
        for (i = 0; i < 2; i++, n++)
            if (reap(&c[i], 30000)) bad++;
    }
    check(n && !bad, "first: %lu program(s) in %lu s, %lu with a failure or ended by the watchdog", n, secs, bad);
}

static void sub_sb(void)
{
    CHILD c[2];
    HANDLE e0 = CreateSemaphoreA(NULL, 0, 64, "w98nv50.haltest.sb0"), e1 = CreateSemaphoreA(NULL, 0, 64, "w98nv50.haltest.sb1");
    DWORD code, i;
    say("sb: two D3D8 processes, their state-block recordings interleaved, 20 rounds");
    ResetEvent(stop_ev);
    spawn(&c[0], "sb8 0");
    spawn(&c[1], "sb8 1");
    for (i = 0; i < 2; i++) {
        code = reap(&c[i], 300000);
        check(code == 0, "sb: child %s: %lu failure(s)", c[i].what, code);
    }
    CloseHandle(e0);
    CloseHandle(e1);
}

static void sub_kill(DWORD n)
{
    CHILD d3, k, dd;
    HANDLE iter = CreateEventA(NULL, FALSE, FALSE, EV_ITER);
    struct nv50_bo_stats_out s0;
    DWORD free0, code, i, killed = 0;
    BOOL have0;
    warm_up();
    free0 = vid_free(parent_dd);
    have0 = bo_stats(&s0);
    say("kill: %lu children terminated inside the tex7 loop; LockOff %lu, LockHoldMs %lu", n, reg_get("LockOff"),
        reg_get("LockHoldMs"));
    ResetEvent(stop_ev);
    spawn(&d3, "d3d8 0");
    Sleep(2000);
    for (i = 0; i < n; i++) {
        DWORD need = 1 + rnd(3), seen = 0, wait_ms = rnd(51), t;
        ResetEvent(iter);
        if (!spawn(&k, "kill")) break;
        while (seen < need && WaitForSingleObject(iter, 30000) == WAIT_OBJECT_0) seen++;
        if (seen < need) {
            check(FALSE, "kill %lu: the child announced no iteration in 30 s", i);
            reap(&k, 1000);
            continue;
        }
        Sleep(wait_ms);
        t = GetTickCount();
        if (TerminateProcess(k.pi.hProcess, 99)) killed++;
        WaitForSingleObject(k.pi.hProcess, 30000);
        say("kill %lu: pid %08lx terminated %lu ms after the start of its iteration %lu (it ended %lu ms later)", i,
            k.pi.dwProcessId, wait_ms, need - 1, GetTickCount() - t);
        code = reap(&k, 1000);
        if (code != 99) check(FALSE, "kill %lu: exit code %lu, want 99 (terminated)", i, code);
        Sleep(200);
    }
    check(killed == n, "kill: %lu of %lu children terminated", killed, n);
    spawn(&dd, "dd 200");
    code = reap(&dd, 120000);
    check(code == 0, "kill: a dd pass of 200 iterations after the kills: %lu failure(s)", code);
    SetEvent(stop_ev);
    code = reap(&d3, 120000);
    check(code == 0, "kill: the d3d8 child that ran throughout: %lu failure(s)", code);
    leak_check("kill", free0, &s0, have0);
    CloseHandle(iter);
}

/* End Task of a program hung inside a HAL entry (docs/ddi/runtime.md
 * section 10, "A thread killed inside the HAL"): n times (default 4) a `kill win`
 * child whose every CreateSurfaceEx stays inside the HAL LockHoldMs ms
 * (the host sets 2000 first: `haltest set LockHoldMs 2000`; the parent's
 * own D3D8 device makes the HAL read it), ended from outside by Windows'
 * Close Program dialog (Ctrl+Alt+Del, End Task, and End Task again at "not
 * responding": the host's keys, after the line "END TASK NOW"). After
 * each a dd child of 50 iterations gets 60 s: whether DirectDraw's other
 * clients still get in. A dd child that does not end stops the rounds:
 * DirectDraw is wedged, which the line says (information: the runtime's).
 * Then LockHoldMs 0 (read again) and, if nothing wedged, the leak check. */
static void read_by_contextcreate(void);
static BOOL wedged_exit;                /* DirectDraw wedged: no Release, no DLL detach at the end */

static void sub_endtask(DWORD n)
{
    CHILD k, dd;
    HANDLE iter = CreateEventA(NULL, FALSE, FALSE, EV_ITER);
    struct nv50_bo_stats_out s0;
    DWORD free0, code, i, t, hold = reg_get("LockHoldMs"), ended = 0;
    BOOL have0, wedged = FALSE;
    warm_up();
    read_by_contextcreate();            /* the HAL reads LockHoldMs */
    free0 = vid_free(parent_dd);
    have0 = bo_stats(&s0);
    say("endtask: %lu children in the tex7 loop, every CreateSurfaceEx held %lu ms (LockHoldMs), each to be ended by "
        "End Task", n, hold);
    check(hold >= 1000, "endtask: LockHoldMs %lu (set 2000 first)", hold);
    ResetEvent(stop_ev);
    for (i = 0; i < n && !wedged; i++) {
        ResetEvent(iter);
        if (!spawn(&k, "kill win")) break;
        if (WaitForSingleObject(iter, 30000) != WAIT_OBJECT_0) {
            check(FALSE, "endtask %lu: the child announced no iteration in 30 s", i);
            SetEvent(stop_ev);
            reap(&k, 30000);
            ResetEvent(stop_ev);
            continue;
        }
        Sleep(300);
        say("endtask %lu: END TASK NOW: \"" ENDTASK_TITLE "\" (pid %08lx) is inside its CreateSurfaceEx", i,
            k.pi.dwProcessId);
        t = GetTickCount();
        if (WaitForSingleObject(k.pi.hProcess, 300000) != WAIT_OBJECT_0) {
            check(FALSE, "endtask %lu: the child was not ended within 300 s", i);
            SetEvent(stop_ev);
            reap(&k, 60000);
            ResetEvent(stop_ev);
            continue;
        }
        code = 0;
        GetExitCodeProcess(k.pi.hProcess, &code);
        CloseHandle(k.pi.hThread);
        CloseHandle(k.pi.hProcess);
        ended++;
        say("endtask %lu: pid %08lx ended %lu ms after the line, exit code %08lx", i, k.pi.dwProcessId,
            GetTickCount() - t, code);
        Sleep(1000);
        spawn(&dd, "dd 50");
        if (WaitForSingleObject(dd.pi.hProcess, 60000) != WAIT_OBJECT_0) {
            say("info: endtask %lu: DIRECTDRAW WEDGED: a dd child of 50 iterations (pid %08lx) did not end in 60 s "
                "after End Task %lu; left running", i, dd.pi.dwProcessId, i + 1);
            CloseHandle(dd.pi.hThread);
            CloseHandle(dd.pi.hProcess);
            wedged = TRUE;
            break;
        }
        code = reap(&dd, 1000);
        say("info: endtask %lu: a dd child of 50 iterations after End Task %lu: %lu failure(s)", i, i + 1, code);
    }
    check(ended == n || wedged, "endtask: %lu of %lu children ended from outside", ended, n);
    reg_set("LockHoldMs", 0);
    if (wedged) {
        say("info: endtask: LockHoldMs 0 in the registry; DirectDraw wedged: no further DirectDraw call, no leak check, "
            "this process ends with TerminateProcess (its DirectDraw object's Release and DDRAW.DLL's detach would wait "
            "for good)");
        wedged_exit = TRUE;
        return;
    }
    read_by_contextcreate();            /* the HAL reads 0 */
    leak_check("endtask", free0, &s0, have0);
    CloseHandle(iter);
}

/* LockTest arms when the HAL reads bit 0 set after a read without it, at
 * ContextCreate (vxd.c): 0 and a D3D8 device of the parent's own (the
 * HAL reads 0), then LockTestPid = the child's pid, LockTest 1 and a
 * second device (armed for the child alone), then the child makes its
 * texture. Then without `same` a dd child must get in after the 10 s
 * takeover (three loud lines before it in the log); with `same` the
 * child's thread enters again at once (the abandon rule). */
static void read_by_contextcreate(void)
{
    if (d3d8_open(7)) say("abandon: a D3D8 device of the parent (ContextCreate reads the switches)");
    d3d8_close();
}

static void sub_abandon(BOOL same)
{
    CHILD a, d;
    HANDLE held = CreateEventA(NULL, TRUE, FALSE, EV_HELD), go = CreateEventA(NULL, TRUE, FALSE, EV_GO);
    DWORD t0, code, dt;
    say("abandon%s: LockTest 1, a DX7 texture whose CreateSurfaceEx returns without leaving the HAL; LockOff %lu",
        same ? " same" : "", reg_get("LockOff"));
    ResetEvent(stop_ev);
    ResetEvent(held);
    ResetEvent(go);
    if (!spawn(&a, same ? "abandon same" : "abandon")) return;
    if (!reg_set("LockTest", 0) || !reg_set("LockTestPid", a.pi.dwProcessId)) {
        check(FALSE, "abandon: LockTest in the registry");
        SetEvent(stop_ev);
        reap(&a, 30000);
        return;
    }
    read_by_contextcreate();            /* the HAL reads 0 */
    reg_set("LockTest", 1);
    read_by_contextcreate();            /* armed for the child */
    reg_set("LockTest", 0);
    reg_set("LockTestPid", 0);
    SetEvent(go);
    code = WaitForSingleObject(held, 60000);
    if (code != WAIT_OBJECT_0) {
        check(FALSE, "abandon: the child made no texture in 60 s");
        SetEvent(stop_ev);
        reap(&a, 30000);
        return;
    }
    if (same) {
        code = reap(&a, 60000);
        check(code == 0, "abandon same: the child, which entered the HAL again after the entry it never left: %lu "
                         "failure(s)", code);
        CloseHandle(held);
        CloseHandle(go);
        read_by_contextcreate();        /* the HAL reads 0 again */
        return;
    }
    t0 = GetTickCount();
    spawn(&d, "dd 20");
    code = reap(&d, 120000);
    dt = GetTickCount() - t0;
    check(code == 0, "abandon: a dd child of 20 iterations beside the owner that never left: %lu failure(s)", code);
    check(dt >= 9000, "abandon: the dd child took %lu ms (the 10 s takeover; less: it was not kept out)", dt);
    SetEvent(stop_ev);
    code = reap(&a, 60000);
    check(code == 0, "abandon: the child that left the lock owned: %lu failure(s)", code);
    CloseHandle(held);
    CloseHandle(go);
    read_by_contextcreate();            /* the HAL reads 0 again */
}


/* ------------------------------------------------------------ fault injection (item 12) */

/* The HAL's SehTest switches (hal32/guard.c, docs/history/plans/seh-plan.md
 * section 6): written here, read by the HAL at a ContextCreate (a D3D8
 * device of this process: the value 0 first, then the value, as
 * sub_abandon does). Without a pid the HAL skips the arming process. */
#define EV_VGO "w98nv50.haltest.victim"     /* manual reset: the victim may start */

static BOOL seh_arm(DWORD entry, DWORD kind, DWORD after, DWORD count, DWORD pid)
{
    if (!reg_set("SehTest", 0) || !reg_set("SehTestPid", pid) || !reg_set("SehTestAfter", after) ||
        !reg_set("SehTestCount", count)) {
        check(FALSE, "fault: the SehTest switches in the registry");
        return FALSE;
    }
    read_by_contextcreate();            /* the HAL reads 0 */
    reg_set("SehTest", kind << 8 | entry);
    read_by_contextcreate();            /* armed */
    reg_set("SehTest", 0);              /* a read of 0 changes nothing in the HAL */
    reg_set("SehTestPid", 0);
    reg_set("SehTestAfter", 0);
    reg_set("SehTestCount", 0);
    say("fault: armed: entry %lu, kind %lu, after %lu, count %lu, pid %08lx", entry, kind, after, count, pid);
    return TRUE;
}

static void seh_disarm(void)
{
    reg_set("SehTest", 0);
    read_by_contextcreate();
    reg_set("SehTest", 0xFF00);         /* kind 255: disarm */
    read_by_contextcreate();
    reg_set("SehTest", 0);
}

/* the victim's role by entry (plan section 6); NULL: no role */
static const char *victim_role(DWORD entry)
{
    switch (entry) {
    case 4: case 5: case 6: case 7: case 8: case 9: case 10: case 11: case 14: return "dd";
    case 3: case 15: case 17: case 18: case 19: case 23: case 24: case 25: return "d3d8";
    case 12: case 13: return "modes";
    }
    return NULL;
}

/* ---- the victims: wait for EV_VGO, then a fixed run that logs every
 * HRESULT that is not S_OK (what an application sees after a fault) */

static BOOL victim_wait(void)
{
    HANDLE go = OpenEventA(SYNCHRONIZE, FALSE, EV_VGO);
    if (!go || WaitForSingleObject(go, 60000) != WAIT_OBJECT_0) {
        check(FALSE, "victim: the parent's go did not come in 60 s");
        return FALSE;
    }
    CloseHandle(go);
    say("victim: go (pid %08lx tid %08lx)", GetCurrentProcessId(), GetCurrentThreadId());
    return TRUE;
}

static DWORD v_bad;                     /* calls that did not return S_OK */
static void v_hr(DWORD i, const char *what, HRESULT hr)
{
    if (hr == S_OK) return;
    if (v_bad++ < 40) say("victim %lu: %s returned %08lx", i, what, (DWORD)hr);
}

static int victim_dd(DWORD iters)
{
    DWORD bpp, i, x, y, bad, right = 0, wrong = 0, first_bad = ~0u, total, free_;
    LPDIRECTDRAW dd;
    LPDIRECTDRAW2 dd2 = NULL;
    if (!victim_wait()) return fails;
    dd = dd_open(&bpp);
    if (!dd) return fails;
    IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2);
    for (i = 0; i < iters; i++) {
        LPDIRECTDRAWSURFACE a = NULL, b = NULL;
        DDBLTFX fx;
        DDSURFACEDESC sd;
        DDSCAPS caps;
        DWORD c = ((i + 1) * 0x9E3779B1u ^ GetCurrentProcessId()) & (bpp == 16 ? 0xFFFF : 0xFFFFFFFF), v0 = v_bad;
        HRESULT hr;
        bad = 0;
        caps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
        if (dd2) v_hr(i, "GetAvailableVidMem", IDirectDraw2_GetAvailableVidMem(dd2, &caps, &total, &free_));
        {
            DWORD line = 0;
            v_hr(i, "WaitForVerticalBlank", IDirectDraw_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL));
            hr = IDirectDraw_GetScanLine(dd, &line);
            v_hr(i, "GetScanLine", hr == DDERR_VERTICALBLANKINPROGRESS ? S_OK : hr);
        }
        v_hr(i, "CreateSurface A", hr = offscreen(dd, 64, 64, &a));
        if (SUCCEEDED(hr)) v_hr(i, "CreateSurface B", hr = offscreen(dd, 64, 64, &b));
        if (a && b) {
            ZeroMemory(&fx, sizeof fx);
            fx.dwSize = sizeof fx;
            fx.dwFillColor = c;
            v_hr(i, "Blt (fill)", hr = IDirectDrawSurface_Blt(a, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx));
            v_hr(i, "Blt (copy)", hr = IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT, NULL));
            hr = IDirectDrawSurface_GetBltStatus(b, DDGBS_ISBLTDONE);
            v_hr(i, "GetBltStatus", hr == DDERR_WASSTILLDRAWING ? S_OK : hr);   /* a blit still running: normal */
            ZeroMemory(&sd, sizeof sd);
            sd.dwSize = sizeof sd;
            v_hr(i, "Lock", hr = IDirectDrawSurface_Lock(b, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL));
            if (SUCCEEDED(hr)) {
                for (y = 0; y < 64; y++)
                    for (x = 0; x < 64; x++) {
                        const BYTE *p = (const BYTE *)sd.lpSurface + y * sd.lPitch + x * (bpp / 8);
                        DWORD v = bpp == 16 ? *(const WORD *)p : *(const DWORD *)p;
                        if (v != c) bad++;
                    }
                IDirectDrawSurface_Unlock(b, NULL);
            } else {
                bad = 1;
            }
        } else {
            bad = 1;
        }
        if (b) v_hr(i, "Release B (refcount)", IDirectDrawSurface_Release(b) ? S_FALSE : S_OK);
        if (a) v_hr(i, "Release A (refcount)", IDirectDrawSurface_Release(a) ? S_FALSE : S_OK);
        if (v_bad != v0 && first_bad == ~0u) first_bad = i;
        if (first_bad != ~0u && i > first_bad) {
            if (bad) wrong++; else right++;
        }
        if (bad && wrong + right < 4) say("victim %lu: %lu of 4096 pixels not the fill colour", i, bad);
    }
    say("victim dd: %lu iterations, %lu call(s) not S_OK, the first in iteration %ld; after it %lu right, %lu wrong", i,
        v_bad, first_bad == ~0u ? -1L : (long)first_bad, right, wrong);
    if (dd2) IDirectDraw2_Release(dd2);
    say("victim dd: IDirectDraw Release: refcount %lu", IDirectDraw_Release(dd));
    return v_bad ? 1 : 0;
}

static int victim_tex7(DWORD iters)
{
    LPDIRECTDRAW7 dd;
    DWORD i, x, y;
    if (!victim_wait()) return fails;
    if (!(dd = dd7_create())) return fails;
    for (i = 0; i < iters; i++) {
        LPDIRECTDRAWSURFACE7 t = NULL;
        DDSURFACEDESC2 sd;
        HRESULT hr;
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | DDSD_MIPMAPCOUNT;
        sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX | DDSCAPS_VIDEOMEMORY;
        sd.dwWidth = sd.dwHeight = 64;
        sd.dwMipMapCount = 4;
        sd.ddpfPixelFormat.dwSize = sizeof sd.ddpfPixelFormat;
        sd.ddpfPixelFormat.dwFlags = DDPF_RGB | DDPF_ALPHAPIXELS;
        sd.ddpfPixelFormat.dwRGBBitCount = 32;
        sd.ddpfPixelFormat.dwRBitMask = 0x00FF0000;
        sd.ddpfPixelFormat.dwGBitMask = 0x0000FF00;
        sd.ddpfPixelFormat.dwBBitMask = 0x000000FF;
        sd.ddpfPixelFormat.dwRGBAlphaBitMask = 0xFF000000;
        v_hr(i, "CreateSurface (mipmapped texture)", hr = IDirectDraw7_CreateSurface(dd, &sd, &t, NULL));
        if (FAILED(hr)) continue;
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        v_hr(i, "Lock", hr = IDirectDrawSurface7_Lock(t, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL));
        if (SUCCEEDED(hr)) {
            for (y = 0; y < 64; y++)
                for (x = 0; x < 64; x++) ((DWORD *)((BYTE *)sd.lpSurface + y * sd.lPitch))[x] = 0xFF000000 | (i + x + y);
            IDirectDrawSurface7_Unlock(t, NULL);
        }
        IDirectDrawSurface7_Release(t);
    }
    say("victim tex7: %lu iterations, %lu call(s) not S_OK", i, v_bad);
    say("victim tex7: IDirectDraw7 Release: refcount %lu", IDirectDraw7_Release(dd));
    return v_bad ? 1 : 0;
}

static int victim_d3d8(DWORD iters)
{
    IDirect3DTexture8 *ring[4] = { NULL, NULL, NULL, NULL };
    DWORD i, right = 0, wrong = 0, first_bad = ~0u, before_right = 0;
    if (!victim_wait()) return fails;
    if (!d3d8_open(5)) {
        say("victim d3d8: no device (the check above has the HRESULT)");
        d3d8_close();
        return 1;
    }
    for (i = 0; i < iters; i++) {
        DWORD c = 0xFF000000 | ((i * 0x45 + 0x30) & 0xFF) << 16 | ((i * 0x9B + 0x40) & 0xFF) << 8 | ((i * 0x23 + 0x80) & 0xFF),
              got, v0 = v_bad;
        IDirect3DTexture8 *t = NULL;
        D3DLOCKED_RECT lr;
        HRESULT hr;
        BOOL ok;
        TTLV v[4];
        static const float qx[4] = { 0, RT_W, 0, RT_W }, qy[4] = { 0, 0, RT_W, RT_W };
        int j;
        v_hr(i, "CreateTexture", hr = IDirect3DDevice8_CreateTexture(dev, 16, 16, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t));
        if (SUCCEEDED(hr)) {
            UINT x, y;
            v_hr(i, "LockRect (texture)", hr = IDirect3DTexture8_LockRect(t, 0, &lr, NULL, 0));
            if (SUCCEEDED(hr)) {
                for (y = 0; y < 16; y++)
                    for (x = 0; x < 16; x++) ((DWORD *)((BYTE *)lr.pBits + y * lr.Pitch))[x] = c;
                IDirect3DTexture8_UnlockRect(t, 0);
            }
            if (ring[i & 3]) IDirect3DTexture8_Release(ring[i & 3]);
            ring[i & 3] = t;
        }
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        v_hr(i, "Clear", IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0x00202020, 1.0f, 0));
        v_hr(i, "SetTexture", IDirect3DDevice8_SetTexture(dev, 0, (IDirect3DBaseTexture8 *)t));
        for (j = 0; j < 4; j++) {
            v[j].x = qx[j]; v[j].y = qy[j]; v[j].z = 0.5f; v[j].rhw = 1.0f; v[j].c = 0xFFFFFFFF;
            v[j].u = qx[j] / RT_W; v[j].v = qy[j] / RT_W;
        }
        v_hr(i, "BeginScene", IDirect3DDevice8_BeginScene(dev));
        v_hr(i, "DrawPrimitiveUP", IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof v[0]));
        v_hr(i, "EndScene", IDirect3DDevice8_EndScene(dev));
        got = centre();
        if (got == ~0u) v_hr(i, "LockRect (render target)", E_FAIL);
        v_hr(i, "Present", IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL));
        v_hr(i, "TestCooperativeLevel", IDirect3DDevice8_TestCooperativeLevel(dev));
        {
            DWORD passes = 0;
            v_hr(i, "ValidateDevice", IDirect3DDevice8_ValidateDevice(dev, &passes));
        }
        ok = near_(got, c & 0x00FFFFFF);
        if (v_bad != v0 && first_bad == ~0u) first_bad = i;
        if (first_bad == ~0u) {
            if (ok) before_right++;
        } else if (i > first_bad) {
            if (ok) right++; else wrong++;
        }
        if (!ok && (first_bad == ~0u || i <= first_bad + 3 || wrong < 4))
            say("victim %lu: the centre is %06lx, want %06lx", i, got, c & 0x00FFFFFF);
    }
    ring_free(ring);
    say("victim d3d8: %lu iterations, %lu call(s) not S_OK, the first in iteration %ld; pictures right before it %lu, "
        "after it %lu right, %lu wrong",
        i, v_bad, first_bad == ~0u ? -1L : (long)first_bad, before_right, right, wrong);
    if (rt) say("victim d3d8: render target Release: refcount %lu", IDirect3DSurface8_Release(rt));
    rt = NULL;
    if (dev) say("victim d3d8: device Release: refcount %lu", IDirect3DDevice8_Release(dev));
    dev = NULL;
    if (d3d) IDirect3D8_Release(d3d);
    d3d = NULL;
    return v_bad ? 1 : 0;
}

/* case G: exclusive mode, a flip chain, a mode change with the chain
 * still alive (the runtime frees what the mode change loses), then the
 * desktop mode back */
static int victim_modes(void)
{
    LPDIRECTDRAW dd = NULL;
    LPDIRECTDRAWSURFACE prim = NULL, back = NULL;
    DDSURFACEDESC sd;
    DDSCAPS caps;
    WNDCLASSA wc;
    HWND w;
    HRESULT hr;
    int i;
    if (!victim_wait()) return fails;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "haltestmodes";
    RegisterClassA(&wc);
    w = CreateWindowExA(WS_EX_TOPMOST, "haltestmodes", "haltest modes", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
                        wc.hInstance, NULL);
    v_hr(0, "DirectDrawCreate", hr = DirectDrawCreate(NULL, &dd, NULL));
    if (FAILED(hr)) return 1;
    v_hr(0, "SetCooperativeLevel (exclusive)", IDirectDraw_SetCooperativeLevel(dd, w, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
    v_hr(0, "SetDisplayMode 640x480x16", IDirectDraw_SetDisplayMode(dd, 640, 480, 16));
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = 1;
    v_hr(0, "CreateSurface (flip chain)", hr = IDirectDraw_CreateSurface(dd, &sd, &prim, NULL));
    if (SUCCEEDED(hr)) {
        caps.dwCaps = DDSCAPS_BACKBUFFER;
        v_hr(0, "GetAttachedSurface", IDirectDrawSurface_GetAttachedSurface(prim, &caps, &back));
        for (i = 0; i < 10; i++) {
            pump();
            v_hr((DWORD)i, "Flip", IDirectDrawSurface_Flip(prim, NULL, DDFLIP_WAIT));
            hr = IDirectDrawSurface_GetFlipStatus(prim, DDGFS_ISFLIPDONE);
            v_hr((DWORD)i, "GetFlipStatus", hr == DDERR_WASSTILLDRAWING ? S_OK : hr);
        }
    }
    say("victim modes: a mode change with the flip chain alive");
    v_hr(1, "SetDisplayMode 800x600x16", IDirectDraw_SetDisplayMode(dd, 800, 600, 16));
    if (prim) v_hr(2, "IsLost (primary)", IDirectDrawSurface_IsLost(prim));
    if (back) IDirectDrawSurface_Release(back);
    if (prim) say("victim modes: primary Release: refcount %lu", IDirectDrawSurface_Release(prim));
    v_hr(3, "RestoreDisplayMode", IDirectDraw_RestoreDisplayMode(dd));
    v_hr(3, "SetCooperativeLevel (normal)", IDirectDraw_SetCooperativeLevel(dd, w, DDSCL_NORMAL));
    say("victim modes: IDirectDraw Release: refcount %lu", IDirectDraw_Release(dd));
    DestroyWindow(w);
    say("victim modes: %lu call(s) not S_OK", v_bad);
    return v_bad ? 1 : 0;
}

static int role_victim(const char *role)
{
    if (!lstrcmpiA(role, "dd")) return victim_dd(20);
    if (!lstrcmpiA(role, "tex7")) return victim_tex7(20);
    if (!lstrcmpiA(role, "d3d8")) return victim_d3d8(30);
    if (!lstrcmpiA(role, "modes")) return victim_modes();
    check(FALSE, "victim: unknown role %s", role);
    return fails;
}

/* haltest fault ENTRY KIND [AFTER [COUNT [ROLE]]]: a victim child of the
 * entry's role (or ROLE) armed for its pid; a bystander child of the
 * other kind throughout (none for modes); afterwards a dd pass and the
 * leak check. Counted: a victim that does not end by itself within 60 s,
 * the bystander's failures, the dd pass's, a leak. */
static void sub_fault(DWORD entry, DWORD kind, DWORD after, DWORD count, const char *role)
{
    CHILD v, b, d;
    char vr[32];
    struct nv50_bo_stats_out s0;
    HANDLE go = CreateEventA(NULL, TRUE, FALSE, EV_VGO);
    DWORD free0, code, t0;
    BOOL have0, by;
    if (!role) role = victim_role(entry);
    if (!role) {
        check(FALSE, "fault %lu: no victim role for this entry (use fault arm with a program that calls it)", entry);
        return;
    }
    by = lstrcmpiA(role, "modes") != 0;
    say("fault: entry %lu, kind %lu, after %lu, count %lu: victim %s, bystander %s; SehOff %lu, LockOff %lu", entry, kind,
        after, count, role, !by ? "none" : !lstrcmpiA(role, "dd") ? "d3d8" : "dd", reg_get("SehOff"), reg_get("LockOff"));
    warm_up();
    free0 = vid_free(parent_dd);
    have0 = bo_stats(&s0);
    ResetEvent(stop_ev);
    ResetEvent(go);
    if (by) spawn(&b, !lstrcmpiA(role, "dd") ? "d3d8 0" : "dd 0");
    wsprintfA(vr, "victim %s", role);
    if (!spawn(&v, vr)) {
        SetEvent(stop_ev);
        if (by) reap(&b, 60000);
        return;
    }
    if (!seh_arm(entry, kind, after, count, v.pi.dwProcessId)) {
        SetEvent(go);
        SetEvent(stop_ev);
        reap(&v, 60000);
        if (by) reap(&b, 60000);
        return;
    }
    Sleep(500);
    t0 = GetTickCount();
    SetEvent(go);
    code = reap(&v, 60000);             /* a victim that does not end within 60 s is counted (reap) */
    say("fault: victim: %lu check(s) failed (not counted), ended %lu ms after the go", code, GetTickCount() - t0);
    seh_disarm();                       /* if it never fired */
    Sleep(1000);
    SetEvent(stop_ev);
    if (by) {
        code = reap(&b, 120000);
        check(code == 0, "fault: the bystander %s: %lu failure(s)", b.what, code);
    }
    ResetEvent(stop_ev);
    spawn(&d, "dd 200");
    code = reap(&d, 120000);
    check(code == 0, "fault: a dd pass of 200 iterations afterwards: %lu failure(s)", code);
    leak_check("fault", free0, &s0, have0);
    CloseHandle(go);
}

static void sub_fault_all(DWORD kind)
{
    static const DWORD entries[] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 17, 18, 19, 23, 24, 25 };
    unsigned i;
    for (i = 0; i < sizeof entries / sizeof entries[0]; i++) sub_fault(entries[i], kind, 0, 0, NULL);
    sub_fault(15, kind, 0, 0, "tex7");
}

void WINAPI start(void)
{
    int code = 0;
    rnd_state = GetTickCount() ^ GetCurrentProcessId();
    parse_args();
    if (is(0, "start") && nargs > 2) ExitProcess((UINT)sub_start(!is(1, "leave")));
    stop_ev = CreateEventA(NULL, TRUE, FALSE, EV_STOP);         /* opens it in a child */
    if (is(0, "role") && nargs >= 2) {
        int k = (int)num(nargs > 2 ? args[2] : NULL, 0);
        wsprintfA(prefix, "haltest: %s %08lx: ", args[1], GetCurrentProcessId());
        deadline = GetTickCount() + 30u * 60u * 1000u;  /* never more than 30 minutes */
        if (is(1, "dd")) code = role_dd(num(nargs > 2 ? args[2] : NULL, 0));
        else if (is(1, "tex7")) code = role_tex7(FALSE);
        else if (is(1, "kill")) {
            if (is(2, "win")) victim_window();
            code = role_tex7(TRUE);
        }
        else if (is(1, "d3d8")) code = role_d3d8(k);
        else if (is(1, "first")) code = role_first();
        else if (is(1, "none")) ExitProcess(0);
        else if (is(1, "sb8")) code = role_sb8(k & 1);
        else if (is(1, "abandon")) code = role_abandon(is(2, "same"));
        else if (is(1, "mix")) code = role_mix(num(nargs > 2 ? args[2] : NULL, 500));
        else if (is(1, "victim") && nargs > 2) code = role_victim(args[2]);
        else check(FALSE, "unknown role %s", args[1]);
        say("end: %d failure(s)", fails);
        ExitProcess(code > 250 ? 250 : (UINT)code);
    }
    if (is(0, "set") && nargs == 3) {
        DWORD v = num(args[2], 0);
        check(reg_set(args[1], v), "set HKLM\\Software\\W98NV50\\nv50 %s = %lu", args[1], v);
    } else {
        HRESULT hr = DirectDrawCreate(NULL, &parent_dd, NULL);
        if (FAILED(hr)) check(FALSE, "DirectDrawCreate in the parent (%08lx)", hr);
        else IDirectDraw_SetCooperativeLevel(parent_dd, NULL, DDSCL_NORMAL);
        if (is(0, "stress")) sub_stress(num(nargs > 1 ? args[1] : NULL, 60), nargs > 2 ? args[2] : NULL);
        else if (is(0, "sb")) sub_sb();
        else if (is(0, "first")) sub_first(num(nargs > 1 ? args[1] : NULL, 60));
        else if (is(0, "kill")) sub_kill(num(nargs > 1 ? args[1] : NULL, 20));
        else if (is(0, "endtask")) sub_endtask(num(nargs > 1 ? args[1] : NULL, 4));
        else if (is(0, "abandon")) sub_abandon(is(1, "same"));
        else if (is(0, "fault") && is(1, "arm") && nargs >= 4)
            seh_arm(num(args[2], 0), num(args[3], 1), num(nargs > 4 ? args[4] : NULL, 0), num(nargs > 5 ? args[5] : NULL, 0),
                    nargs > 6 ? hexnum(args[6]) : 0);
        else if (is(0, "fault") && is(1, "disarm")) seh_disarm();
        else if (is(0, "fault") && is(1, "all")) sub_fault_all(num(nargs > 2 ? args[2] : NULL, 1));
        else if (is(0, "fault") && nargs >= 3)
            sub_fault(num(args[1], 0), num(args[2], 1), num(nargs > 3 ? args[3] : NULL, 0), num(nargs > 4 ? args[4] : NULL, 0),
                      nargs > 5 ? args[5] : NULL);
        else check(FALSE, "usage: haltest stress [s] | sb | first [s] | kill [n] | endtask [n] | abandon [same] | fault ENTRY KIND [AFTER [COUNT [ROLE]]] "
                          "| fault arm ENTRY KIND [AFTER [COUNT [PID]]] | fault all KIND | fault disarm | set NAME N | start wait|leave CMD | role ROLE ...");
        if (parent_dd && !wedged_exit) IDirectDraw_Release(parent_dd);
    }
    say("done: %d failure(s)", fails);
    if (wedged_exit) TerminateProcess(GetCurrentProcess(), fails ? 1 : 0);
    ExitProcess(fails ? 1 : 0);
}
