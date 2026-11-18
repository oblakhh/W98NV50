/* SPDX-License-Identifier: MIT */
/*
 * inputtest.exe - what a DirectInput game sees of injected input
 * (the nvagent repository's host/README.md "Input through nvinput.vxd";
 * nvagent and nvinput.vxd moved there on 2026-11-18).
 *
 *   inputtest [seconds] [/kbd ex|nonex|off] [/mouse ex|nonex|off] [/log FILE]
 *
 * Opens a window and, through DirectInput 5 (the interface every DirectX
 * from 5 on serves), the system keyboard and mouse with buffered data, by
 * default in exclusive foreground mode as games do; then for `seconds`
 * (default 30) logs everything that arrives:
 *   dinput key   DIK code (= set-1 scan code, | 0x80 for an E0 key), down/up
 *   dinput mouse summed dx, dy, wheel per 10 ms poll; button down/up
 *   WM_KEYDOWN / WM_KEYUP / WM_SYS* (VK, scan code and extended bit from
 *   lParam), WM_CHAR, WM_*BUTTON*, WM_MOUSEMOVE (counted, the last
 *   position per poll), and the cursor position when it changes.
 * Exclusive mouse mode hides the cursor and keeps mouse messages from
 * Windows: use /mouse nonex to see both. The DirectInput devices are
 * acquired only while the window is in the foreground (DISCL_FOREGROUND);
 * the log says when. The last line counts what arrived. Lines go where
 * the test tools' go (common/tlog.h: port 0xE9 in the VM, nv50core.vxd's
 * ring on a PC) and to FILE (default C:\INPUTTEST.LOG, for `nvremote get`),
 * with milliseconds since the start.
 *
 * The question it answers: does DirectInput see keybd_event's keys (no,
 * expected on Win9x) and nvinput.vxd's (yes, expected)? Run it, bring it
 * to the front (nvremote focus inputtest), send keys both ways, read the
 * log.
 *
 * CRT-free like the other tools; DINPUT.DLL is bound at run time
 * (tools/win98/exports has no Win98 SE list for it), libdinput.a and
 * libdxguid.a give only the data formats and GUIDs (static data).
 */
#define DIRECTINPUT_VERSION 0x0500
#include <windows.h>
#include <dinput.h>
#include <stdarg.h>
#include "../common/tlog.h"

#pragma GCC optimize("no-tree-loop-distribute-patterns")

void *memset(void *d, int c, size_t n);
void *memset(void *d, int c, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}

enum { MODE_OFF, MODE_NONEX, MODE_EX };

static HANDLE logf = INVALID_HANDLE_VALUE;
static DWORD t0;
static HWND win;
static LPDIRECTINPUTDEVICEA kbd, mouse;
static int kbd_acq, mouse_acq;
static DWORD n_dikey, n_dimouse, n_wmkey, n_wmmove, n_wmbutton, n_wmchar;
static DWORD moves_pending;
static POINT move_last;

static void say(const char *fmt, ...)
{
    char text[1100], line[1200];
    va_list ap;
    DWORD w;
    int n;
    va_start(ap, fmt);
    wvsprintfA(text, fmt, ap);
    va_end(ap);
    n = wsprintfA(line, "[%6lu] %s", GetTickCount() - t0, text);
    tlog_say("inputtest: ", line);
    if (logf != INVALID_HANDLE_VALUE) {
        line[n++] = '\r';
        line[n++] = '\n';
        WriteFile(logf, line, (DWORD)n, &w, NULL);
    }
}

static const char *mode_name(int m)
{
    return m == MODE_EX ? "exclusive foreground" : m == MODE_NONEX ? "non-exclusive foreground" : "off";
}

/* a device in buffered mode; NULL (and a line) when something fails */
static LPDIRECTINPUTDEVICEA open_dev(LPDIRECTINPUTA di, REFGUID g, LPCDIDATAFORMAT fmt, int mode, const char *name)
{
    LPDIRECTINPUTDEVICEA d = NULL;
    DIPROPDWORD p;
    HRESULT hr;
    if (mode == MODE_OFF) return NULL;
    hr = IDirectInput_CreateDevice(di, g, &d, NULL);
    if (FAILED(hr)) {
        say("dinput %s: CreateDevice failed, hr %08lx", name, hr);
        return NULL;
    }
    hr = IDirectInputDevice_SetDataFormat(d, fmt);
    if (FAILED(hr)) say("dinput %s: SetDataFormat failed, hr %08lx", name, hr);
    hr = IDirectInputDevice_SetCooperativeLevel(d, win, DISCL_FOREGROUND | (mode == MODE_EX ? DISCL_EXCLUSIVE : DISCL_NONEXCLUSIVE));
    if (FAILED(hr) && mode == MODE_EX) {
        say("dinput %s: exclusive foreground refused (hr %08lx); non-exclusive instead", name, hr);
        hr = IDirectInputDevice_SetCooperativeLevel(d, win, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE);
    }
    if (FAILED(hr)) say("dinput %s: SetCooperativeLevel failed, hr %08lx", name, hr);
    memset(&p, 0, sizeof p);
    p.diph.dwSize = sizeof p;
    p.diph.dwHeaderSize = sizeof p.diph;
    p.diph.dwHow = DIPH_DEVICE;
    p.dwData = 256;
    hr = IDirectInputDevice_SetProperty(d, DIPROP_BUFFERSIZE, &p.diph);
    if (FAILED(hr)) say("dinput %s: buffer size refused, hr %08lx", name, hr);
    say("dinput %s: open, %s, buffered", name, mode_name(mode));
    return d;
}

/* (re)acquire; logs each change */
static void acquire(LPDIRECTINPUTDEVICEA d, int *state, const char *name)
{
    HRESULT hr;
    if (!d || *state == 1) return;
    hr = IDirectInputDevice_Acquire(d);
    if (SUCCEEDED(hr)) {
        say("dinput %s: acquired", name);
        *state = 1;
    } else if (*state != (int)hr) {
        say("dinput %s: Acquire failed, hr %08lx%s", name, hr,
            GetForegroundWindow() == win ? "" : " (not the foreground window: nvremote focus inputtest)");
        *state = (int)hr;
    }
}

static void lost(int *state, const char *name, HRESULT hr)
{
    if (*state == 1) say("dinput %s: lost (hr %08lx)", name, hr);
    *state = 0;
}

static void poll_kbd(void)
{
    DIDEVICEOBJECTDATA d[64];
    DWORD n = 64, i;
    HRESULT hr;
    if (!kbd) return;
    acquire(kbd, &kbd_acq, "keyboard");
    if (kbd_acq != 1) return;
    hr = IDirectInputDevice_GetDeviceData(kbd, sizeof d[0], d, &n, 0);
    if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
        lost(&kbd_acq, "keyboard", hr);
        return;
    }
    if (hr == DI_BUFFEROVERFLOW) say("dinput keyboard: buffer overflow");
    else if (FAILED(hr)) {
        say("dinput keyboard: GetDeviceData failed, hr %08lx", hr);
        return;
    }
    for (i = 0; i < n; i++) {
        n_dikey++;
        say("dinput key %02lx %s (scan %s%02lx, t %lu)", d[i].dwOfs, (d[i].dwData & 0x80) ? "down" : "up",
            (d[i].dwOfs & 0x80) ? "e0 " : "", d[i].dwOfs & 0x7F, d[i].dwTimeStamp);
    }
}

static void poll_mouse(void)
{
    DIDEVICEOBJECTDATA d[64];
    DWORD n = 64, i;
    LONG dx = 0, dy = 0, dz = 0;
    HRESULT hr;
    if (!mouse) return;
    acquire(mouse, &mouse_acq, "mouse");
    if (mouse_acq != 1) return;
    hr = IDirectInputDevice_GetDeviceData(mouse, sizeof d[0], d, &n, 0);
    if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
        lost(&mouse_acq, "mouse", hr);
        return;
    }
    if (hr == DI_BUFFEROVERFLOW) say("dinput mouse: buffer overflow");
    else if (FAILED(hr)) {
        say("dinput mouse: GetDeviceData failed, hr %08lx", hr);
        return;
    }
    for (i = 0; i < n; i++) {
        n_dimouse++;
        switch (d[i].dwOfs) {
        case DIMOFS_X: dx += (LONG)d[i].dwData; break;
        case DIMOFS_Y: dy += (LONG)d[i].dwData; break;
        case DIMOFS_Z: dz += (LONG)d[i].dwData; break;
        case DIMOFS_BUTTON0: case DIMOFS_BUTTON1: case DIMOFS_BUTTON2: case DIMOFS_BUTTON3:
            say("dinput mouse button %lu %s", d[i].dwOfs - DIMOFS_BUTTON0, (d[i].dwData & 0x80) ? "down" : "up");
            break;
        default:
            say("dinput mouse: offset %lu data %lu", d[i].dwOfs, d[i].dwData);
        }
    }
    if (dx || dy || dz) say("dinput mouse dx %ld dy %ld wheel %ld", dx, dy, dz);
}

static const char *key_msg(UINT m)
{
    switch (m) {
    case WM_KEYDOWN: return "WM_KEYDOWN";
    case WM_KEYUP: return "WM_KEYUP";
    case WM_SYSKEYDOWN: return "WM_SYSKEYDOWN";
    default: return "WM_SYSKEYUP";
    }
}

static LRESULT CALLBACK wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        n_wmkey++;
        say("%s vk %02x scan %s%02x repeat %u", key_msg(m), (unsigned)wp, (lp & (1L << 24)) ? "e0 " : "",
            (unsigned)((lp >> 16) & 0xFF), (unsigned)(lp & 0xFFFF));
        if (m == WM_SYSKEYDOWN || m == WM_SYSKEYUP) break;      /* Alt+F4 and friends still work */
        return 0;
    case WM_CHAR:
        n_wmchar++;
        say("WM_CHAR %02x '%c'", (unsigned)wp, wp >= 32 && wp < 127 ? (int)wp : '.');
        return 0;
    case WM_MOUSEMOVE:
        n_wmmove++;
        moves_pending++;
        move_last.x = (short)LOWORD(lp);
        move_last.y = (short)HIWORD(lp);
        return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_LBUTTONDBLCLK:
        n_wmbutton++;
        say("WM_%cBUTTON%s at %d,%d (client)", m <= WM_LBUTTONDBLCLK ? 'L' : m <= WM_RBUTTONDBLCLK ? 'R' : 'M',
            (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN) ? "DOWN" :
            m == WM_LBUTTONDBLCLK ? "DBLCLK" : "UP", (short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_ACTIVATEAPP:
        say("WM_ACTIVATEAPP %s", wp ? "active" : "inactive");
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        char t[200];
        HDC dc = BeginPaint(w, &ps);
        int n = wsprintfA(t, "inputtest: dinput keys %lu, mouse %lu; WM keys %lu, moves %lu", n_dikey, n_dimouse,
                          n_wmkey, n_wmmove);
        TextOutA(dc, 8, 8, t, n);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static int parse_mode(const char *s, int *out)
{
    if (!lstrcmpiA(s, "ex")) *out = MODE_EX;
    else if (!lstrcmpiA(s, "nonex")) *out = MODE_NONEX;
    else if (!lstrcmpiA(s, "off")) *out = MODE_OFF;
    else return 0;
    return 1;
}

typedef HRESULT (WINAPI *t_DirectInputCreateA)(HINSTANCE, DWORD, LPDIRECTINPUTA *, LPUNKNOWN);

void __stdcall start(void)
{
    static char cl[1024];
    char *argv[16], *p, logname[MAX_PATH];
    int argc = 0, i, kmode = MODE_EX, mmode = MODE_EX, quit = 0;
    DWORD secs = 30, end, last_paint = 0;
    HINSTANCE inst = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    MSG msg;
    POINT cur, cur_last;
    HMODULE dll;
    t_DirectInputCreateA create;
    LPDIRECTINPUTA di = NULL;
    HRESULT hr;

    t0 = GetTickCount();
    lstrcpynA(cl, GetCommandLineA(), sizeof cl);
    lstrcpyA(logname, "C:\\INPUTTEST.LOG");
    for (p = cl; *p && argc < 16;) {                /* argv[0] may be quoted */
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '"') {
            argv[argc++] = ++p;
            while (*p && *p != '"') p++;
        } else {
            argv[argc++] = p;
            while (*p && *p != ' ' && *p != '\t') p++;
        }
        if (*p) *p++ = 0;
    }
    for (i = 1; i < argc; i++) {
        if (!lstrcmpiA(argv[i], "/kbd") && i + 1 < argc && parse_mode(argv[i + 1], &kmode)) i++;
        else if (!lstrcmpiA(argv[i], "/mouse") && i + 1 < argc && parse_mode(argv[i + 1], &mmode)) i++;
        else if (!lstrcmpiA(argv[i], "/log") && i + 1 < argc) lstrcpynA(logname, argv[++i], MAX_PATH);
        else if (argv[i][0] >= '0' && argv[i][0] <= '9') {
            for (secs = 0, p = argv[i]; *p >= '0' && *p <= '9' && secs < 100000; p++) secs = secs * 10 + (DWORD)(*p - '0');
        } else {
            MessageBoxA(NULL, "inputtest [seconds] [/kbd ex|nonex|off] [/mouse ex|nonex|off] [/log FILE]", "inputtest",
                        MB_OK | MB_ICONINFORMATION);
            ExitProcess(2);
        }
    }
    if (!secs) secs = 30;
    logf = CreateFileA(logname, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    say("start: %lu s, keyboard %s, mouse %s, log %s", secs, mode_name(kmode), mode_name(mmode),
        logf != INVALID_HANDLE_VALUE ? logname : "(file not writable)");

    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "inputtest";
    wc.style = CS_DBLCLKS;
    RegisterClassA(&wc);
    win = CreateWindowA("inputtest", "inputtest", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 560, 160, NULL, NULL, inst, NULL);
    if (!win) {
        say("CreateWindow failed (%lu)", GetLastError());
        ExitProcess(1);
    }
    SetForegroundWindow(win);
    say("window %08lx, %s", (DWORD)(UINT_PTR)win, GetForegroundWindow() == win ? "in the foreground" : "NOT in the foreground");

    dll = LoadLibraryA("DINPUT.DLL");
    create = dll ? (t_DirectInputCreateA)GetProcAddress(dll, "DirectInputCreateA") : NULL;
    if (!create) {
        say("DINPUT.DLL / DirectInputCreateA not available (%lu): window messages only", GetLastError());
    } else {
        hr = create(inst, 0x0500, &di, NULL);
        if (FAILED(hr)) {
            say("DirectInputCreateA(0x0500) failed, hr %08lx: window messages only", hr);
            di = NULL;
        }
    }
    if (di) {
        kbd = open_dev(di, &GUID_SysKeyboard, &c_dfDIKeyboard, kmode, "keyboard");
        mouse = open_dev(di, &GUID_SysMouse, &c_dfDIMouse, mmode, "mouse");
    }

    GetCursorPos(&cur_last);
    say("cursor at %ld,%ld", cur_last.x, cur_last.y);
    end = GetTickCount() + secs * 1000;
    while (!quit && (LONG)(GetTickCount() - end) < 0) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) quit = 1;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        poll_kbd();
        poll_mouse();
        if (moves_pending) {
            say("WM_MOUSEMOVE x%lu, last at %ld,%ld (client)", moves_pending, move_last.x, move_last.y);
            moves_pending = 0;
        }
        if (GetCursorPos(&cur) && (cur.x != cur_last.x || cur.y != cur_last.y)) {
            say("cursor at %ld,%ld", cur.x, cur.y);
            cur_last = cur;
        }
        if (GetTickCount() - last_paint > 500) {
            InvalidateRect(win, NULL, TRUE);
            last_paint = GetTickCount();
        }
        Sleep(10);
    }
    say("summary: dinput keys %lu, dinput mouse events %lu; WM_KEY* %lu, WM_CHAR %lu, WM_MOUSEMOVE %lu, WM_*BUTTON* %lu",
        n_dikey, n_dimouse, n_wmkey, n_wmchar, n_wmmove, n_wmbutton);
    if (kbd) {
        IDirectInputDevice_Unacquire(kbd);
        IDirectInputDevice_Release(kbd);
    }
    if (mouse) {
        IDirectInputDevice_Unacquire(mouse);
        IDirectInputDevice_Release(mouse);
    }
    if (di) IDirectInput_Release(di);
    if (logf != INVALID_HANDLE_VALUE) CloseHandle(logf);
    DestroyWindow(win);
    ExitProcess(0);
}
