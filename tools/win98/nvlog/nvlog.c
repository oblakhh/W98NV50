/* SPDX-License-Identifier: MIT */
/*
 * nvlog.exe - nv50core.vxd's log ring into a file (api.h "log", LOG_READ):
 * on a PC, where nothing listens on QEMU's port 0xE9 or on COM1, the
 * driver's log lives in the VxD's memory (4 MiB, the oldest lines go
 * first), and this is how it gets out.
 *
 *   NVLOG [file]           everything the ring holds into the file (default
 *                          C:\NVLOG.TXT), then a message box with the count
 *   NVLOG /q [file]        the same without the message box (for batch files)
 *   NVLOG /follow [file]   the same, then every new line as it comes (also
 *                          on the console), flushed to disk each time, until
 *                          Ctrl+C, the window is closed or Windows shuts
 *                          down (a last line says which): for a hang, the
 *                          file has everything up to the moment it stopped
 *   NVLOG /clear           empties the ring
 *
 * The file is replaced; the three before it are kept as the same name
 * with the extensions .1 (the last one) to .3 (C:\NVLOG.1), so a /follow
 * started from the StartUp folder does not overwrite the log of a boot
 * that hung: after the restart that is NVLOG.1. Lines end in
 * CR LF. The first lines say when the file was written and how the driver
 * logs (LogTo, api.h); each line of the log starts with the seconds since
 * the VxD loaded. Lines in [E] [W] [I] [D] are the VxD's own, "nv50drv:"
 * nv50.drv's, "nv50hal:" nv50hal.dll's.
 *
 * The file starts with the driver's record of the last start, read from the
 * registry (StartLast, StartFail, StartFails, StartGood, StartRepair:
 * vxd/design.md 6), also in a
 * boot without the VxD (after a failed start), where it is all the file
 * holds.
 *
 * Exit code 0 when the ring was read, 1 when the VxD could not be reached
 * or has no ring, 2 for a usage error. CRT-free like nvset: kernel32,
 * user32 and advapi32 (the registry) only.
 */
#include <windows.h>
#include "nv50core/api.h"
#include "nv50core/version.h"

#define READ_MAX    65536u
#define FOLLOW_MS   200u
#define KEEP        3                   /* earlier files kept: NVLOG.1 (the last) to NVLOG.3 */

/* no C runtime: GCC may emit these for zeroing and struct copies */
void *memset(void *d, int c, unsigned int n);
void *memcpy(void *d, const void *s, unsigned int n);
void *memset(void *d, int c, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    while (n--) *p++ = (BYTE)c;
    return d;
}
void *memcpy(void *d, const void *s, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    const BYTE *q = (const BYTE *)s;
    while (n--) *p++ = *q++;
    return d;
}

static BYTE rbuf[sizeof(struct nv50_log_read_out) + READ_MAX];
static char obuf[2 * READ_MAX + 256];
static HANDLE con;

static void out_console(const char *s, DWORD n)
{
    DWORD w;
    if (con && con != INVALID_HANDLE_VALUE) WriteFile(con, s, n, &w, NULL);
}

static void say(const char *fmt, ...)
{
    char buf[1024 + 3];     /* wvsprintf writes up to 1024 */
    int n;
    va_list ap;
    va_start(ap, fmt);
    n = wvsprintfA(buf, fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    buf[n++] = '\r';
    buf[n++] = '\n';
    out_console(buf, (DWORD)n);
}

/* '\n' -> CR LF into obuf; returns the length */
static DWORD crlf(const BYTE *s, DWORD n)
{
    DWORD i, o = 0;
    for (i = 0; i < n; i++) {
        if (s[i] == '\n') obuf[o++] = '\r';
        obuf[o++] = (char)s[i];
    }
    return o;
}

static BOOL put(HANDLE f, const char *s, DWORD n)
{
    DWORD w = 0;
    return WriteFile(f, s, n, &w, NULL) && w == n;
}

static void put_line(HANDLE f, const char *fmt, ...)
{
    char buf[1024 + 3];
    int n;
    va_list ap;
    va_start(ap, fmt);
    n = wvsprintfA(buf, fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    buf[n++] = '\r';
    buf[n++] = '\n';
    put(f, buf, (DWORD)n);
}

/* /follow and the end of a session: a /follow left running (hidden,
 * started through nvagent) held up a restart of the test PC for good on
 * 2026-11-15, and the same in the VM: the shutdown stops before any
 * WM_ENDSESSION while a console program runs, its console being a
 * WINOLDAP window like a DOS box's, which asks the user (an answer
 * nobody sees when the console is hidden). So a /follow started hidden
 * (rcagent's run --hidden, a shortcut's SW_HIDE) gives its console up at
 * once, and one with a console gives it up when Windows first asks to end
 * the session. An invisible window says yes to WM_QUERYENDSESSION and
 * stops at WM_ENDSESSION (and WM_CLOSE, rcagent's kill), and the
 * console's events (Ctrl+C, Ctrl+Break, close, logoff, shutdown) stop it
 * too: the lines up to then, a last line with the reason, the file
 * closed, the process gone. The console handler runs on a thread of its
 * own: it wakes the follow loop (stop_ev) and waits for it (done_ev, at
 * most 3 s). */
static HANDLE follow_dev, follow_file, stop_ev, done_ev;
static DWORD follow_pos;
static const char *volatile follow_why;
static const char *follow_path;

static BOOL write_read(HANDLE f, const struct nv50_log_read_out *o, BOOL echo);
static DWORD log_read(HANDLE h, DWORD from, DWORD flags, DWORD cap, struct nv50_log_read_out **out);

/* everything new since follow_pos into the file */
static void follow_read(void)
{
    struct nv50_log_read_out *o;
    DWORD e;
    do {
        if ((e = log_read(follow_dev, follow_pos, 0, READ_MAX, &o)) != 0) {
            put_line(follow_file, "nvlog: --- LOG_READ failed (error %lu): stopped ---", e);
            say("nvlog: LOG_READ failed (error %lu): stopped", e);
            CloseHandle(follow_file);
            SetEvent(done_ev);
            ExitProcess(1);
        }
        if (o->count || o->lost) {
            if (!write_read(follow_file, o, TRUE)) {
                say("nvlog: writing %s failed (error %lu): stopped", follow_path, GetLastError());
                SetEvent(done_ev);
                ExitProcess(1);
            }
            FlushFileBuffers(follow_file);  /* on disk now: a hang loses nothing written so far */
        }
        follow_pos = o->next;
    } while (o->count && o->next != o->head);
}

static void follow_end(void)
{
    follow_read();
    put_line(follow_file, "nvlog: --- stopped: %s ---", follow_why);
    say("nvlog: stopped: %s", follow_why);
    FlushFileBuffers(follow_file);
    CloseHandle(follow_file);
    SetEvent(done_ev);
    ExitProcess(0);
}

static LRESULT CALLBACK follow_wnd(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_QUERYENDSESSION:
        if (con != INVALID_HANDLE_VALUE) {   /* before WINOLDAP asks about it, with luck */
            put_line(follow_file, "nvlog: --- Windows asks to end the session: the console given up ---");
            FlushFileBuffers(follow_file);
            FreeConsole();
            con = INVALID_HANDLE_VALUE;
        }
        return TRUE;
    case WM_ENDSESSION:
        if (wp) {
            follow_why = "Windows ends the session (WM_ENDSESSION)";
            follow_end();
        }
        return 0;
    case WM_CLOSE:
        follow_why = "asked to close (WM_CLOSE)";
        follow_end();
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static BOOL WINAPI follow_ctrl(DWORD ev)
{
    switch (ev) {
    case CTRL_C_EVENT: follow_why = "Ctrl+C"; break;
    case CTRL_BREAK_EVENT: follow_why = "Ctrl+Break"; break;
    case CTRL_CLOSE_EVENT: follow_why = "the console was closed"; break;
    case CTRL_LOGOFF_EVENT: follow_why = "logoff"; break;
    case CTRL_SHUTDOWN_EVENT: follow_why = "Windows shuts down"; break;
    default: follow_why = "a console event"; break;
    }
    SetEvent(stop_ev);
    WaitForSingleObject(done_ev, 3000);
    ExitProcess(0);
    return TRUE;
}

static BOOL follow_hidden;

/* Before anything else of /follow (the first read of a full ring takes
 * seconds): a kill's WM_CLOSE in that time went to the console's WINOLDAP
 * window, whose "cannot shut down this program automatically" question
 * then stayed on the screen (VM, 2026-11-15). The window and the handler
 * only act once follow_loop runs; a stop asked for before waits for it. */
static void follow_prepare(void)
{
    WNDCLASSA wc;
    STARTUPINFOA si;
    stop_ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    done_ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = follow_wnd;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "nvlogFollow";
    if (!RegisterClassA(&wc) ||
        !CreateWindowExA(0, wc.lpszClassName, "nvlog /follow", WS_POPUP, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL))
        say("nvlog: no window for Windows' shutdown (error %lu): close this console before shutting down",
            GetLastError());
    SetConsoleCtrlHandler(follow_ctrl, TRUE);
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    GetStartupInfoA(&si);
    if ((si.dwFlags & STARTF_USESHOWWINDOW) && si.wShowWindow == SW_HIDE) {
        FreeConsole();
        con = INVALID_HANDLE_VALUE;
        follow_hidden = TRUE;
    }
}

static void follow_loop(HANDLE h, HANDLE f, DWORD pos, const char *path)
{
    MSG msg;
    follow_dev = h;
    follow_file = f;
    follow_pos = pos;
    follow_path = path;
    if (follow_hidden)
        put_line(f, "nvlog: started hidden: following without a console (it would hold up Windows' shutdown)");
    for (;;) {
        MsgWaitForMultipleObjects(1, &stop_ev, FALSE, FOLLOW_MS, QS_ALLINPUT);
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        if (follow_why) follow_end();
        follow_read();
    }
}

/* Split the command line in place; quotes group words. Returns argc. */
static int split(char *p, char **argv, int max)
{
    int argc = 0;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (argc == max) break;
        if (*p == '"') {
            argv[argc++] = ++p;
            while (*p && *p != '"') p++;
        } else {
            argv[argc++] = p;
            while (*p && *p != ' ' && *p != '\t') p++;
        }
        if (*p) *p++ = 0;
    }
    return argc;
}

static const char *targets_text(DWORD t, char *buf)
{
    buf[0] = 0;
    if (t & NV50_LOGT_PORT) lstrcatA(buf, " port 0xE9");
    if (t & NV50_LOGT_RING) lstrcatA(buf, " the ring");
    if (t & NV50_LOGT_COM1) lstrcatA(buf, " COM1");
    if (!buf[0]) lstrcpyA(buf, " nowhere");
    return buf;
}

/* One LOG_READ into rbuf. 0 or the Win32 error. */
static DWORD log_read(HANDLE h, DWORD from, DWORD flags, DWORD cap, struct nv50_log_read_out **out)
{
    struct nv50_log_read_in in;
    DWORD got = 0;
    in.from = from;
    in.flags = flags;
    *out = (struct nv50_log_read_out *)rbuf;
    if (!DeviceIoControl(h, NV50_IOCTL_LOG_READ, &in, sizeof in, rbuf, sizeof(struct nv50_log_read_out) + cap, &got,
                         NULL))
        return GetLastError();
    if (got < sizeof(struct nv50_log_read_out)) return ERROR_INVALID_DATA;
    return 0;
}

/* Writes what one read returned: a note for lost bytes, then the text. */
static BOOL write_read(HANDLE f, const struct nv50_log_read_out *o, BOOL echo)
{
    DWORD n;
    if (o->lost == NV50_LOG_LOST_RESET) {
        put_line(f, "nvlog: --- the VxD's ring started over (a reload?): from its oldest line ---");
        if (echo) say("nvlog: --- the VxD's ring started over ---");
    } else if (o->lost) {
        put_line(f, "nvlog: --- %lu bytes lost: the driver wrote faster than nvlog read ---", (DWORD)o->lost);
        if (echo) say("nvlog: --- %lu bytes lost ---", (DWORD)o->lost);
    }
    if (!o->count) return TRUE;
    n = crlf(rbuf + sizeof *o, o->count);
    if (echo) out_console(obuf, n);
    return put(f, obuf, n);
}

/* The driver's record of the last start (HKLM\Software\nvlegacy\nv50,
 * written by nv50core.vxd from nv50.drv's start report; vxd/design.md 6),
 * read through the registry: it is there whether or not the VxD runs in
 * this boot (after a failed start Windows may run vga.drv). CR LF lines
 * into buf. */
static void start_record(char *buf, DWORD max)
{
    char val[256], line[400];
    HKEY k;
    DWORD type, n, d = 0, r = 0;

    buf[0] = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\nvlegacy\\nv50", 0, KEY_READ, &k) != ERROR_SUCCESS) {
        lstrcpynA(buf, "nvlog: no HKLM\\Software\\nvlegacy\\nv50 in the registry: no start recorded\r\n", max);
        return;
    }
    n = sizeof val - 1;
    if (RegQueryValueExA(k, "StartLast", NULL, &type, (BYTE *)val, &n) == ERROR_SUCCESS && type == REG_SZ) {
        val[n] = 0;
        wsprintfA(line, "nvlog: the last start (registry, nv50.drv's report): %s\r\n", val);
    } else {
        lstrcpyA(line, "nvlog: the last start: none recorded (no start since this driver was installed)\r\n");
    }
    lstrcatA(buf, line);
    n = sizeof d;
    if (RegQueryValueExA(k, "StartFails", NULL, &type, (BYTE *)&d, &n) == ERROR_SUCCESS && type == REG_DWORD) {
        wsprintfA(line, "nvlog: StartFails %lu (starts that failed in a row; 0: the last start was good)\r\n", d);
        if ((DWORD)lstrlenA(buf) + (DWORD)lstrlenA(line) < max) lstrcatA(buf, line);
    }
    n = sizeof val - 1;
    if (RegQueryValueExA(k, "StartFail", NULL, &type, (BYTE *)val, &n) == ERROR_SUCCESS && type == REG_SZ) {
        val[n] = 0;
        wsprintfA(line, "nvlog: the last failed start%s: %s\r\n", d ? "" : " (a good one came after it)", val);
        if ((DWORD)lstrlenA(buf) + (DWORD)lstrlenA(line) < max) lstrcatA(buf, line);
    }
    n = sizeof val - 1;
    if (RegQueryValueExA(k, "StartGood", NULL, &type, (BYTE *)val, &n) == ERROR_SUCCESS && type == REG_SZ) {
        val[n] = 0;
        wsprintfA(line, "nvlog: StartGood %s (width, height, bits: the desktop of the last good start)\r\n", val);
        if ((DWORD)lstrlenA(buf) + (DWORD)lstrlenA(line) < max) lstrcatA(buf, line);
    }
    n = sizeof r;
    if (RegQueryValueExA(k, "StartRepair", NULL, &type, (BYTE *)&r, &n) == ERROR_SUCCESS && type == REG_DWORD && r) {
        wsprintfA(line, "nvlog: StartRepair %lu (the driver put Windows' display settings back once for these failed "
                  "starts; not again before a good start)\r\n", r);
        if ((DWORD)lstrlenA(buf) + (DWORD)lstrlenA(line) < max) lstrcatA(buf, line);
    }
    RegCloseKey(k);
}

/* the file name with the extension .N */
static void gen_name(const char *path, int n, char *out)
{
    int i, dot = -1;
    char ext[4];
    lstrcpynA(out, path, MAX_PATH - 5);
    for (i = 0; out[i]; i++) {
        if (out[i] == '.') dot = i;
        if (out[i] == '\\' || out[i] == '/' || out[i] == ':') dot = -1;
    }
    if (dot >= 0) out[dot] = 0;
    ext[0] = '.';
    ext[1] = (char)('0' + n);
    ext[2] = 0;
    lstrcatA(out, ext);
}

/* file -> file.1 -> .2 -> .3 (the oldest goes); quiet where there is none */
static void rotate(const char *path, char *first)
{
    char a[MAX_PATH], b[MAX_PATH];
    int n;
    gen_name(path, KEEP, a);
    DeleteFileA(a);
    for (n = KEEP; n > 1; n--) {
        gen_name(path, n - 1, b);
        MoveFileA(b, a);
        lstrcpyA(a, b);
    }
    MoveFileA(path, a);
    lstrcpyA(first, a);
}

void __stdcall start(void)
{
    static char line[1024];
    static char msg[1024 + MAX_PATH];
    static char rec[1400];
    char *argv[8], old[MAX_PATH], tbuf[64];
    const char *path = "C:\\NVLOG.TXT";
    struct nv50_info info;
    struct nv50_log_read_out *o;
    SYSTEMTIME st;
    HANDLE h, f;
    DWORD n = 0, e, pos, bytes = 0;
    BOOL follow = FALSE, clear = FALSE, quiet = FALSE;
    int argc, i;

    con = GetStdHandle(STD_OUTPUT_HANDLE);
    lstrcpynA(line, GetCommandLineA(), sizeof line);
    argc = split(line, argv, 8);           /* argv[0] = the program */
    for (i = 1; i < argc; i++) {
        if (lstrcmpiA(argv[i], "/follow") == 0 || lstrcmpiA(argv[i], "-follow") == 0) follow = TRUE;
        else if (lstrcmpiA(argv[i], "/clear") == 0 || lstrcmpiA(argv[i], "-clear") == 0) clear = TRUE;
        else if (lstrcmpiA(argv[i], "/q") == 0 || lstrcmpiA(argv[i], "-q") == 0) quiet = TRUE;
        else if (argv[i][0] == '/' || argv[i][0] == '-') {
            say("usage: NVLOG [/q] [file] | NVLOG /follow [file] | NVLOG /clear   (file: C:\\NVLOG.TXT)");
            ExitProcess(2);
        } else path = argv[i];
    }

    if (follow) follow_prepare();
    start_record(rec, sizeof rec);
    GetLocalTime(&st);
    h = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        e = GetLastError();
        say("nvlog: cannot open %s (error %lu): nv50core.vxd is not loaded (is the nvlegacy driver installed and "
            "this the boot it was installed for?)", NV50CORE_DEVICE_NAME, e);
        out_console(rec, (DWORD)lstrlenA(rec));
        if (clear) ExitProcess(1);
        /* the file all the same: the start record is what is left of a
         * boot whose start failed */
        rotate(path, old);
        f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            put_line(f, "nvlog: " NVLEGACY_NAME_STR " driver log, read %04u-%02u-%02u %02u:%02u:%02u by nvlog "
                     NVLEGACY_VERSION_STR, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            put(f, rec, (DWORD)lstrlenA(rec));
            put_line(f, "nvlog: nv50core.vxd is not loaded in this boot (error %lu): this boot has no driver log", e);
            CloseHandle(f);
        }
        if (!quiet && !follow) {
            wsprintfA(msg, "nv50core.vxd is not loaded: no driver log of this boot.\n\n%s\nWritten to %s.", rec, path);
            MessageBoxA(NULL, msg, "nvlog", MB_OK | MB_ICONSTOP);
        }
        ExitProcess(1);
    }
    ZeroMemory(&info, sizeof info);
    if (!DeviceIoControl(h, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &n, NULL))
        say("nvlog: GET_INFO failed (error %lu); reading the log anyway", GetLastError());
    else if (info.api_version != NV50CORE_API_VERSION)
        say("nvlog: nv50core.vxd is API %lu, nvlog API %lu (different builds); reading the log anyway",
            (DWORD)info.api_version, (DWORD)NV50CORE_API_VERSION);

    if (clear) {
        e = log_read(h, 0, NV50_LOGR_OLDEST | NV50_LOGR_CLEAR, 0, &o);
        if (e) {
            say("nvlog: LOG_READ failed (error %lu)%s", e,
                e == ERROR_NOT_SUPPORTED ? ": this nv50core.vxd has no log ring (an older build)" : "");
            ExitProcess(1);
        }
        say("nvlog: ring cleared (%lu lines written since the VxD loaded)", (DWORD)o->lines);
        ExitProcess(0);
    }

    e = log_read(h, 0, NV50_LOGR_OLDEST, READ_MAX, &o);
    if (e || !o->size) {
        say("nvlog: %s (error %lu)", e == ERROR_NOT_SUPPORTED ? "this nv50core.vxd has no log ring (an older build)"
                                                               : e ? "LOG_READ failed" : "the VxD has no ring (its allocation failed: COM1 has why)", e);
        if (!quiet && !follow)
            MessageBoxA(NULL, "nv50core.vxd has no log ring to read (see the console).", "nvlog", MB_OK | MB_ICONSTOP);
        ExitProcess(1);
    }

    rotate(path, old);
    f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        say("nvlog: cannot create %s (error %lu)", path, GetLastError());
        if (!quiet && !follow) MessageBoxA(NULL, "Cannot create the log file (see the console).", "nvlog", MB_OK | MB_ICONSTOP);
        ExitProcess(1);
    }
    put_line(f, "nvlog: " NVLEGACY_NAME_STR " driver log, read %04u-%02u-%02u %02u:%02u:%02u%s by nvlog " NVLEGACY_VERSION_STR, st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute, st.wSecond, follow ? " (following)" : "");
    put_line(f, "nvlog: nv50core.vxd API %lu, chipset %lx, VRAM %lu MB; ring %lu KB, %lu lines since the VxD loaded, "
             "oldest kept at byte %lu", (DWORD)info.api_version, (DWORD)info.chipset, (DWORD)(info.vram_size >> 20),
             (DWORD)o->size >> 10, (DWORD)o->lines, (DWORD)o->oldest);
    put_line(f, "nvlog: LogTo %lu (%s): nv50.drv and nv50hal.dll log to%s; the VxD to the ring%s; port 0xE9 %s QEMU's "
             "debugcon", (DWORD)o->logto, o->logto ? "registry" : "automatic",
             targets_text(o->targets & (NV50_LOGT_PORT | NV50_LOGT_RING | NV50_LOGT_COM1), tbuf),
             (o->targets & NV50_LOGT_VXD_COM1) ? " and COM1" : "", (o->targets & NV50_LOGT_DEBUGCON) ? "is" : "is not");
    put(f, rec, (DWORD)lstrlenA(rec));
    put_line(f, "nvlog: time stamps are seconds since the VxD loaded; [E] [W] [I] [D] lines are the VxD's");
    if (follow) say("nvlog: writing %s; new lines follow here. Ctrl+C, closing the window or Windows' shutdown stops.", path);

    for (;;) {                              /* everything held */
        if (!write_read(f, o, FALSE)) {
            say("nvlog: writing %s failed (error %lu)", path, GetLastError());
            ExitProcess(1);
        }
        bytes += o->count;
        pos = o->next;
        if (o->next == o->head || !o->count) break;
        if ((e = log_read(h, pos, 0, READ_MAX, &o)) != 0) break;
    }
    FlushFileBuffers(f);

    if (!follow) {
        CloseHandle(f);
        say("nvlog: %lu KB of log written to %s (the one before, if any, is now %s)", (bytes + 1023) >> 10, path, old);
        if (!quiet) {
            wsprintfA(msg, "%lu KB of the driver log written to %s.\n\nPlease send this file.", (bytes + 1023) >> 10,
                      path);
            MessageBoxA(NULL, msg, "nvlog", MB_OK | MB_ICONINFORMATION);
        }
        ExitProcess(0);
    }

    follow_loop(h, f, pos, path);
}
