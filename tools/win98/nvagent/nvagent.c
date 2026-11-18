/* SPDX-License-Identifier: MIT */
/*
 * nvagent.exe - remote control agent for a Windows 98 test PC.
 *
 * Lets the development host drive a bare-metal Win98 machine over the LAN
 * without extra hardware: run and kill programs, move files, inject
 * keyboard and mouse input, take GDI screenshots, reboot. The host side is
 * tools/remote/nvremote.py; protocol, security and limits are in
 * tools/remote/README.md (keep the three in step: the command numbers below
 * are cross-checked by tools/remote/test_nvremote.py).
 *
 *   nvagent [/port N] [/bind IP] [/allow IP]... [/key FILE] [/log FILE] [/vxdinput]
 *   nvagent /install [options] [/quiet]   copy to C:\NVAGENT\NVAGENT.EXE,
 *                                         add the RunServices entry, start it
 *   nvagent /uninstall [/quiet]           remove the entries, stop the agent
 *   nvagent /stop                         stop the running agent
 *
 * Refuses to start without the shared token in C:\NVAGENT.KEY (8..64
 * bytes, surrounding white space ignored); every request carries it. One
 * client at a time; its own actions are logged to C:\NVAGENT.LOG.
 *
 * Input goes through keybd_event/mouse_event, or, when a request asks for
 * it (or /vxdinput makes it the default), through nvinput.vxd
 * (tools/win98/nvinput): VKD and VMOUSE services, below USER, where
 * DirectInput and the Ctrl+Alt+Del handler look. The agent loads the VxD
 * from its own directory or C:\NVAGENT\ on first use and unloads it after
 * NVI_IDLE_MS unused (not after mouse packets), on INPUT unload and when
 * it exits; without it the USER path runs and the reply says so.
 *
 * Win32 GUI program without a window (no console), no C runtime
 * (-nodefaultlibs; memset/memcpy below for what GCC emits itself), imports
 * from kernel32, user32, gdi32 and advapi32 only, audited by
 * check_imports.py against the Win98 SE export lists. WSOCK32.DLL (Winsock
 * 1.1, on every Win9x with TCP/IP) is bound at run time with GetProcAddress:
 * tools/win98/exports has no Win98 SE export list for it yet, and every
 * function used is in the Winsock 1.1 specification. RegisterServiceProcess
 * (Win9x only) the same way, so the binary also starts on NT for a test.
 */
#include <windows.h>
#include <winsock.h>
#include <tlhelp32.h>
#include <stdarg.h>
#include <stddef.h>
#include "nvinput.h"

/* GCC would turn these loops back into calls to themselves */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);

void *memset(void *d, int c, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;
    while (n--) *p++ = *q++;
    return d;
}

/* ------------------------------------------------------------ protocol
 * Little-endian throughout. Request: 12-byte header, the token, payload.
 *   u32 magic "NVA1"  u16 cmd  u16 keylen (1..64)  u32 len
 *   key[keylen]  payload[len]
 * Response: 12-byte header, payload.
 *   u32 magic "NVR1"  u32 status (NVA_OK or an error class)  u32 len
 *   payload[len]      (on an error: a message, ASCII)
 * Strings in payloads end at a NUL or at the end of the payload. */
#define NVA_VERSION     "1.1"
#define NVA_PROTO       2      /* 2: input path flags, INPUT, KILL's flags and reply, RUN_NOFOCUS */
#define NVA_MAGIC_REQ   0x3141564Eu     /* "NVA1" */
#define NVA_MAGIC_RSP   0x3152564Eu     /* "NVR1" */
#define NVA_PORT        9898
#define NVA_MAX_KEY     64
#define NVA_MIN_KEY     8
#define NVA_MAX_REQ     65536u          /* payload of every request but PUT */

#define NVA_CMD_PING    0x01   /* -> text: version, Windows version, host name, uptime */
#define NVA_CMD_RUN     0x02   /* u32 flags, u32 timeout_ms, cmdline, cwd -> u32 pid, state, exit code */
#define NVA_CMD_KILL    0x03   /* u32 pid, u32 exit code [, u32 flags, u32 grace ms] -> text */
#define NVA_CMD_WAIT    0x04   /* u32 pid, u32 timeout_ms -> u32 state, exit code */
#define NVA_CMD_PS      0x05   /* -> text: pid, parent, threads, exe per line */
#define NVA_CMD_PUT     0x10   /* u32 offset, u32 flags, u16 pathlen, path, data -> u32 file size */
#define NVA_CMD_GET     0x11   /* u32 offset, u32 maxlen, path -> u32 file size, data */
#define NVA_CMD_LS      0x12   /* path or pattern -> text: type, size, mtime, attrs, name per line */
#define NVA_CMD_RM      0x13   /* u32 flags, path -> text: what was removed */
#define NVA_CMD_MKDIR   0x14   /* path (parents created too) */
#define NVA_CMD_MOVE    0x15   /* u32 flags, src, dst */
#define NVA_CMD_KEY     0x20   /* n x 8-byte events (see cmd_key) */
#define NVA_CMD_TYPE    0x21   /* u16 delay_ms, u16 flags, text -> u32 typed, u32 skipped [, u32 path] */
#define NVA_CMD_INPUT   0x22   /* u32 op (INPUT_*) -> text: nvinput.vxd's state */
#define NVA_CMD_MOUSE   0x30   /* u32 op, i32 x, i32 y, u32 arg -> i32 cursor x, y [, u32 path] */
#define NVA_CMD_SCREEN  0x31   /* -> 11 x i32 (see cmd_screen) */
#define NVA_CMD_SHOT    0x32   /* -> BMP file, 24 bpp */
#define NVA_CMD_WINLIST 0x33   /* -> text: visible top-level windows */
#define NVA_CMD_FOCUS   0x34   /* u32 hwnd, title substring -> u32 hwnd, u32 now foreground */
#define NVA_CMD_POWER   0x40   /* u32 mode (0 logoff, 1 shutdown, 2 reboot, 3 power off), u32 force */
#define NVA_CMD_QUIT    0x41   /* stop the agent */
#define NVA_CMD_UPDATE  0x42   /* path of a new nvagent.exe: it replaces this one and restarts */

#define NVA_OK          0
#define NVA_EAUTH       1      /* wrong token (the connection is closed) */
#define NVA_EPROTO      2      /* malformed request */
#define NVA_ECMD        3      /* unknown command */
#define NVA_EFAIL       4      /* the operation failed; the message names the Win32 error */
#define NVA_ETIMEOUT    5      /* a wait timed out (RUN/WAIT: the process still runs) */
#define NVA_EARG        6      /* an argument is out of range */

#define RUN_WAIT        0x1u
#define RUN_HIDDEN      0x2u
#define RUN_SHELL       0x4u   /* through %COMSPEC% /C */
#define RUN_NOFOCUS     0x8u   /* SW_SHOWNOACTIVATE; the foreground window keeps (or gets back) the focus */
#define KILL_HARD       0x1u   /* TerminateProcess at once, no WM_CLOSE first */
#define KILL_KEEPMODE   0x2u   /* leave the display mode as the killed program left it */
#define KILL_GRACE_MS   5000u  /* how long WM_CLOSE gets when the request names no time */
/* input paths: a request's flags ask for one, the reply says which ran */
#define PATH_USER       0x1u   /* keybd_event / mouse_event */
#define PATH_VXD        0x2u   /* nvinput.vxd */
#define KEYF_EXT        0x1u   /* KEY event flags: extended key (E0) */
#define KEYF_VXD        0x2u   /*   through nvinput.vxd */
#define KEYF_USER       0x4u   /*   through keybd_event (wins over /vxdinput) */
#define TYPEF_VXD       0x1u   /* TYPE flags: through nvinput.vxd */
#define TYPEF_USER      0x2u   /*   through keybd_event */
#define TYPEF_REPORT    0x4u   /*   reply with the path too (12 bytes) */
#define MOUSE_VXD       0x100u /* MOUSE op bits: through nvinput.vxd */
#define MOUSE_USER      0x200u /*   through mouse_event */
#define MOUSE_REPORT    0x400u /*   reply with the path too (12 bytes) */
#define INPUT_STATUS    0
#define INPUT_LOAD      1
#define INPUT_UNLOAD    2
#define NVI_IDLE_MS     600000u     /* nvinput.vxd is unloaded after this long unused */
#define PUT_CREATE      0x1u   /* create or truncate (the first chunk) */
#define RM_RECURSIVE    0x1u
#define RM_FORCE        0x2u   /* clear the read-only attribute first */
#define MOVE_REPLACE    0x1u

#define IDLE_MS         120000u     /* a connected client may be silent this long */
#define IO_MS           30000u      /* a request's payload, per piece of at most 64 KiB */
#define HDR_MS          10000u      /* a request's header and token, from its first byte;
                                     * also the first request after connecting */
#define LOG_MAX         (1024u * 1024u)

/* ------------------------------------------------------------ helpers */
static DWORD rd16(const BYTE *p) { return (DWORD)p[0] | ((DWORD)p[1] << 8); }
static DWORD rd32(const BYTE *p)
{
    return (DWORD)p[0] | ((DWORD)p[1] << 8) | ((DWORD)p[2] << 16) | ((DWORD)p[3] << 24);
}
static void wr32(BYTE *p, DWORD v)
{
    p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); p[2] = (BYTE)(v >> 16); p[3] = (BYTE)(v >> 24);
}
static void wr16(BYTE *p, DWORD v) { p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); }

static int is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

/* case-insensitive (ASCII) substring test */
static int contains_i(const char *hay, const char *needle)
{
    const char *h, *n;
    if (!*needle) return 1;
    for (; *hay; hay++) {
        for (h = hay, n = needle; *h && *n && lower(*h) == lower(*n); h++, n++) {}
        if (!*n) return 1;
    }
    return 0;
}

/* case-insensitive (ASCII): is the first n characters of s equal to p? */
static int prefix_i(const char *s, const char *p, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (!s[i] || lower(s[i]) != lower(p[i])) return 0;
    return 1;
}

static void copy_str(char *d, const char *s, int size) { lstrcpynA(d, s, size); }

/* ------------------------------------------------------------ config */
static struct {
    WORD port;
    DWORD bind_ip;              /* network order; 0 = any */
    DWORD allow[8];
    int nallow;
    int quiet;
    char keyfile[MAX_PATH];
    char logfile[MAX_PATH];
    int vxdinput;               /* /vxdinput: requests without a path flag go through nvinput.vxd */
} cfg;

static char g_self[MAX_PATH];       /* this executable */
static char g_opts[512];            /* the options, for a restarted or updated copy */
static char g_replace[MAX_PATH];    /* /replace: the old exe this copy overwrites */
static int g_restarts = -1;         /* /restarted N */
static BYTE g_key[NVA_MAX_KEY];
static DWORD g_keylen;
static HANDLE g_quit_ev;            /* "nvagent.quit": /stop and /uninstall set it */
static HANDLE g_mutex;              /* "nvagent.running": one agent at a time */
static int g_quit;

static BYTE g_buf[NVA_MAX_REQ + 1]; /* request payload, NUL after it */
static BYTE g_io[65536];            /* file and socket staging */

/* ------------------------------------------------------------ log */
static HANDLE g_log = INVALID_HANDLE_VALUE;
static int g_log_lines;

static void log_open(void)
{
    DWORD size;
    char old[MAX_PATH + 8];
    int n;
    g_log = CreateFileA(cfg.logfile, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_log == INVALID_HANDLE_VALUE) return;
    size = GetFileSize(g_log, NULL);
    if (size != 0xFFFFFFFFu && size > LOG_MAX) {
        CloseHandle(g_log);
        copy_str(old, cfg.logfile, MAX_PATH);
        n = lstrlenA(old);
        if (n > 4 && old[n - 4] == '.') old[n - 4] = 0;
        lstrcatA(old, ".OLD");
        DeleteFileA(old);
        MoveFileA(cfg.logfile, old);
        g_log = CreateFileA(cfg.logfile, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (g_log == INVALID_HANDLE_VALUE) return;
    }
    SetFilePointer(g_log, 0, NULL, FILE_END);
}

static void alog(const char *fmt, ...)
{
    char line[24 + 1025 + 3];
    SYSTEMTIME t;
    va_list ap;
    int n;
    DWORD w;
    if (g_log == INVALID_HANDLE_VALUE) return;
    GetLocalTime(&t);
    n = wsprintfA(line, "%04u-%02u-%02u %02u:%02u:%02u.%03u ", t.wYear, t.wMonth, t.wDay,
                  t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_start(ap, fmt);
    n += wvsprintfA(line + n, fmt, ap);
    va_end(ap);
    line[n++] = '\r';
    line[n++] = '\n';
    WriteFile(g_log, line, (DWORD)n, &w, NULL);
    if (++g_log_lines % 256 == 0 && GetFileSize(g_log, NULL) > LOG_MAX) {
        CloseHandle(g_log);
        log_open();
    }
}

/* "text of the error (N)" */
static const char *errtext(DWORD e)
{
    static char b[300];
    char num[16];
    DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, e, 0,
                             b, sizeof b - 20, NULL);
    while (n > 0 && (is_space(b[n - 1]) || b[n - 1] == '.')) n--;
    b[n] = 0;
    wsprintfA(num, n ? " (%lu)" : "error %lu", e);
    lstrcatA(b, num);
    return b;
}

static void say(const char *msg, UINT icon)
{
    alog("%s", msg);
    if (!cfg.quiet) MessageBoxA(NULL, msg, "nvagent", MB_OK | MB_SETFOREGROUND | icon);
}

/* ------------------------------------------------------------ winsock, bound at run time */
typedef int (PASCAL *t_WSAStartup)(WORD, LPWSADATA);
typedef int (PASCAL *t_WSAGetLastError)(void);
typedef SOCKET (PASCAL *t_socket)(int, int, int);
typedef int (PASCAL *t_bind)(SOCKET, const struct sockaddr *, int);
typedef int (PASCAL *t_listen)(SOCKET, int);
typedef SOCKET (PASCAL *t_accept)(SOCKET, struct sockaddr *, int *);
typedef int (PASCAL *t_recv)(SOCKET, char *, int, int);
typedef int (PASCAL *t_send)(SOCKET, const char *, int, int);
typedef int (PASCAL *t_closesocket)(SOCKET);
typedef int (PASCAL *t_select)(int, fd_set *, fd_set *, fd_set *, const struct timeval *);
typedef int (PASCAL *t_setsockopt)(SOCKET, int, int, const char *, int);
typedef int (PASCAL *t_shutdown)(SOCKET, int);

static struct {
    t_WSAStartup WSAStartup;
    t_WSAGetLastError WSAGetLastError;
    t_socket socket;
    t_bind bind;
    t_listen listen;
    t_accept accept;
    t_recv recv;
    t_send send;
    t_closesocket closesocket;
    t_select select;
    t_setsockopt setsockopt;
    t_shutdown shutdown;
} ws;

static int ws_load(void)
{
    static const char *const names[] = {
        "WSAStartup", "WSAGetLastError", "socket", "bind", "listen", "accept", "recv", "send",
        "closesocket", "select", "setsockopt", "shutdown"
    };
    FARPROC *slot = (FARPROC *)&ws;
    HMODULE m = LoadLibraryA("WSOCK32.DLL");
    WSADATA wd;
    unsigned i;
    int r;
    if (!m) {
        alog("WSOCK32.DLL does not load: %s (is TCP/IP installed?)", errtext(GetLastError()));
        return -1;
    }
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        slot[i] = GetProcAddress(m, names[i]);
        if (!slot[i]) {
            alog("WSOCK32.DLL has no %s", names[i]);
            return -1;
        }
    }
    r = ws.WSAStartup(0x0101, &wd);
    if (r) {
        alog("WSAStartup failed: %d", r);
        return -1;
    }
    return 0;
}

static WORD swap16(WORD v) { return (WORD)((v >> 8) | (v << 8)); }

/* dotted quad -> network-order address; 0 on a malformed one */
static int parse_ip(const char *s, DWORD *out)
{
    DWORD v = 0, part;
    int i;
    for (i = 0; i < 4; i++) {
        if (*s < '0' || *s > '9') return 0;
        for (part = 0; *s >= '0' && *s <= '9'; s++) {
            part = part * 10 + (DWORD)(*s - '0');
            if (part > 255) return 0;
        }
        v |= part << (8 * i);
        if (i < 3 && *s++ != '.') return 0;
    }
    if (*s) return 0;
    *out = v;
    return 1;
}

static void fmt_ip(char *b, DWORD a)
{
    wsprintfA(b, "%u.%u.%u.%u", a & 0xFF, (a >> 8) & 0xFF, (a >> 16) & 0xFF, a >> 24);
}

static int quit_requested(void)
{
    if (!g_quit && g_quit_ev && WaitForSingleObject(g_quit_ev, 0) == WAIT_OBJECT_0) {
        alog("stop requested (nvagent /stop)");
        g_quit = 1;
    }
    return g_quit;
}

/* 1 ready, 0 timed out, -1 error, -2 the agent is stopping */
static int wait_sock(SOCKET s, int for_write, DWORD ms)
{
    for (;;) {
        fd_set fs;
        struct timeval tv;
        DWORD slice = ms > 500 ? 500 : ms;
        int r;
        if (quit_requested()) return -2;
        fs.fd_count = 1;
        fs.fd_array[0] = s;
        tv.tv_sec = (long)(slice / 1000);
        tv.tv_usec = (long)(slice % 1000) * 1000;
        r = ws.select(0, for_write ? NULL : &fs, for_write ? &fs : NULL, NULL, &tv);
        if (r < 0) return -1;
        if (r > 0 && fs.fd_count) return 1;
        ms -= slice;
        if (!ms) return 0;
    }
}

/* all n bytes within ms in total (a slow trickle cannot hold the one
 * client slot); 0, -1 closed or error, -2 timed out or stopping */
static int recv_exact(SOCKET s, void *buf, DWORD n, DWORD ms)
{
    char *p = (char *)buf;
    DWORD t0 = GetTickCount();
    while (n) {
        DWORD spent = GetTickCount() - t0;
        int r = spent >= ms ? 0 : wait_sock(s, 0, ms - spent);
        if (r == 0 || r == -2) return -2;
        if (r < 0) return -1;
        r = ws.recv(s, p, n > 65536 ? 65536 : (int)n, 0);
        if (r <= 0) return -1;
        p += r;
        n -= (DWORD)r;
    }
    return 0;
}

static int send_all(SOCKET s, const void *buf, DWORD n)
{
    const char *p = (const char *)buf;
    while (n) {
        int r = wait_sock(s, 1, IO_MS);
        if (r <= 0) return -1;              /* timed out, error, or stopping */
        r = ws.send(s, p, n > 32768 ? 32768 : (int)n, 0);
        if (r <= 0) return -1;
        p += r;
        n -= (DWORD)r;
    }
    return 0;
}

/* read and drop n bytes of a request we cannot use, so the stream stays in step */
static int drain(SOCKET s, DWORD n)
{
    while (n) {
        DWORD k = n > sizeof g_io ? sizeof g_io : n;
        if (recv_exact(s, g_io, k, IO_MS)) return -1;
        n -= k;
    }
    return 0;
}

static int reply_hdr(SOCKET s, DWORD status, DWORD len)
{
    BYTE h[12];
    wr32(h, NVA_MAGIC_RSP);
    wr32(h + 4, status);
    wr32(h + 8, len);
    return send_all(s, h, 12);
}

static int reply(SOCKET s, DWORD status, const void *d, DWORD n)
{
    if (reply_hdr(s, status, n)) return -1;
    if (n && send_all(s, d, n)) return -1;
    return 0;
}

static int fail(SOCKET s, DWORD status, const char *fmt, ...)
{
    char m[1100];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(m, fmt, ap);
    va_end(ap);
    alog("  error %lu: %s", status, m);
    return reply(s, status, m, (DWORD)lstrlenA(m));
}

/* ------------------------------------------------------------ text replies */
static struct {
    char *p;
    DWORD n, cap;
    int oom;
} tb;

static void tb_reset(void)
{
    if (!tb.p) {
        tb.cap = 64 * 1024;
        tb.p = (char *)HeapAlloc(GetProcessHeap(), 0, tb.cap);
        if (!tb.p) tb.cap = 0;
    }
    tb.n = 0;
    tb.oom = 0;
}

static void tb_add(const char *fmt, ...)
{
    char line[1100];
    va_list ap;
    DWORD k;
    va_start(ap, fmt);
    k = (DWORD)wvsprintfA(line, fmt, ap);
    va_end(ap);
    if (tb.oom || k > 1024) {               /* k > 1024: a negative return */
        tb.oom = 1;
        return;
    }
    if (tb.n + k > tb.cap) {
        DWORD cap = tb.cap * 2 + k;
        char *q;
        if (!tb.p || cap > 16u * 1024 * 1024) {
            tb.oom = 1;
            return;
        }
        q = (char *)HeapReAlloc(GetProcessHeap(), 0, tb.p, cap);
        if (!q) {
            tb.oom = 1;
            return;
        }
        tb.p = q;
        tb.cap = cap;
    }
    memcpy(tb.p + tb.n, line, k);
    tb.n += k;
}

static int tb_reply(SOCKET s)
{
    if (tb.oom) return fail(s, NVA_EFAIL, "reply too large or out of memory");
    return reply(s, NVA_OK, tb.p, tb.n);
}

/* ------------------------------------------------------------ payload parsing */
struct rd {
    const BYTE *p;
    DWORD n;
    int bad;
};

static DWORD rd_u32(struct rd *r)
{
    DWORD v;
    if (r->n < 4) { r->bad = 1; return 0; }
    v = rd32(r->p);
    r->p += 4;
    r->n -= 4;
    return v;
}

static DWORD rd_u16(struct rd *r)
{
    DWORD v;
    if (r->n < 2) { r->bad = 1; return 0; }
    v = rd16(r->p);
    r->p += 2;
    r->n -= 2;
    return v;
}

/* a string up to a NUL or the payload's end (g_buf has a NUL after it) */
static const char *rd_str(struct rd *r)
{
    const char *s = (const char *)r->p;
    while (r->n && *r->p) { r->p++; r->n--; }
    if (r->n) { r->p++; r->n--; }       /* the NUL */
    return s;
}

/* a path component that names a DOS device (CON, NUL, COM1, LPT1.TXT...):
 * C:\CON\CON crashes Win9x, PUT to LPT1 blocks on a missing printer */
static int is_device(const char *c, int n)
{
    static const char *const dev[] = { "CON", "NUL", "AUX", "PRN", "CLOCK$", "CONIN$", "CONOUT$" };
    char b[12];
    int i, k;
    for (k = 0; k < n && c[k] != '.'; k++) {}
    if (k == 0 || k > 7) return 0;
    for (i = 0; i < k; i++) b[i] = (char)(c[i] >= 'a' && c[i] <= 'z' ? c[i] - 32 : c[i]);
    b[k] = 0;
    for (i = 0; i < (int)(sizeof dev / sizeof dev[0]); i++)
        if (!lstrcmpA(b, dev[i])) return 1;
    return k == 4 && (prefix_i(b, "COM", 3) || prefix_i(b, "LPT", 3)) && b[3] >= '1' && b[3] <= '9';
}

static int path_ok(const char *p)
{
    const char *c = p, *q;
    if (!*p || lstrlenA(p) >= MAX_PATH - 16) return 0;
    for (q = p;; q++) {
        if (*q == '\\' || *q == '/' || *q == ':' || !*q) {
            if (is_device(c, (int)(q - c))) return 0;
            if (!*q) return 1;
            c = q + 1;
        }
    }
}

/* ------------------------------------------------------------ nvinput.vxd
 * Loaded on the first request that wants it (CreateFile on the file, with
 * FILE_FLAG_DELETE_ON_CLOSE: closing our handle unloads it), from the
 * agent's own directory or C:\NVAGENT\; kept across connections (VMOUSE may
 * keep the MOUSE_INSTANCE pointer it was given, which lives in the VxD)
 * and closed after NVI_IDLE_MS unused (never once a mouse packet went
 * through, until VM test 8 shows that is safe), on INPUT unload and at
 * exit. Every
 * request is followed by a LOG request: the VxD's own line for each
 * service call (registers in, carry out) lands in C:\NVAGENT.LOG. */
static HANDLE g_nvi = INVALID_HANDLE_VALUE;
static struct nvinput_info g_nvi_info;
static char g_nvi_path[MAX_PATH];
static DWORD g_nvi_err;              /* why the last load failed (0: it did not) */
static int g_nvi_failed;             /* a load failed: not again until INPUT load or the next client */
static DWORD g_nvi_used;             /* GetTickCount of the last use */
static int g_nvi_mouse;              /* a mouse packet went through since the load: no idle unload */
static void release_vxd_held(void);

/* NVINPUT.VXD next to the agent, else in C:\NVAGENT\; 0 when neither has one */
static int nvi_find(char *out)
{
    char d[MAX_PATH];
    int n;
    copy_str(d, g_self, MAX_PATH);
    for (n = lstrlenA(d); n && d[n - 1] != '\\'; n--) {}
    d[n] = 0;
    if (n + lstrlenA(NVINPUT_FILE) < MAX_PATH) {
        lstrcatA(d, NVINPUT_FILE);
        if (GetFileAttributesA(d) != 0xFFFFFFFFu) {
            copy_str(out, d, MAX_PATH);
            return 1;
        }
    }
    GetWindowsDirectoryA(d, MAX_PATH);
    d[3] = 0;
    lstrcatA(d, "NVAGENT\\" NVINPUT_FILE);
    if (GetFileAttributesA(d) != 0xFFFFFFFFu) {
        copy_str(out, d, MAX_PATH);
        return 1;
    }
    return 0;
}

/* the VxD's log lines (one per service call, its load report) into ours */
static void nvi_pull_log(void)
{
    static char b[2048];
    DWORD got, i, s;
    if (g_nvi == INVALID_HANDLE_VALUE) return;
    for (;;) {
        got = 0;
        if (!DeviceIoControl(g_nvi, NVINPUT_IOCTL_LOG, NULL, 0, b, sizeof b - 1, &got, NULL) || !got) return;
        if (got > sizeof b - 1) got = sizeof b - 1;
        b[got] = 0;
        for (i = s = 0; i < got; i++) {
            if (b[i] == '\n') {
                b[i] = 0;
                if (i > s) alog("  %.300s", b + s);
                s = i + 1;
            }
        }
        if (s < got) alog("  %.300s", b + s);
        if (got < sizeof b - 1) return;
    }
}

/* Keys and buttons held through the VxD are released through it first:
 * VKD would keep them down. After mouse packets the unload is the risk VM
 * test 8 looks at (VMOUSE may keep the MOUSE_INSTANCE pointer). */
static void nvi_close(const char *why)
{
    if (g_nvi == INVALID_HANDLE_VALUE) return;
    release_vxd_held();
    nvi_pull_log();
    if (g_nvi_mouse) alog("nvinput: unloading after mouse packets (README VM test 8: a crash now means VMOUSE kept our MOUSE_INSTANCE)");
    CloseHandle(g_nvi);
    g_nvi = INVALID_HANDLE_VALUE;
    g_nvi_mouse = 0;
    alog("nvinput: handle closed (%s); the VxD unloads", why);
}

/* 1 when nvinput.vxd is loaded (now or before) and speaks our interface */
static int nvi_open(void)
{
    char dev[MAX_PATH + 8];
    DWORD got = 0;
    if (g_nvi != INVALID_HANDLE_VALUE) return 1;
    if (g_nvi_failed) return 0;
    g_nvi_failed = 1;
    if (!nvi_find(g_nvi_path)) {
        g_nvi_err = ERROR_FILE_NOT_FOUND;
        g_nvi_path[0] = 0;
        alog("nvinput: no %s next to the agent or in C:\\NVAGENT", NVINPUT_FILE);
        return 0;
    }
    wsprintfA(dev, "\\\\.\\%s", g_nvi_path);
    alog("nvinput: loading %s", dev);
    g_nvi = CreateFileA(dev, 0, 0, NULL, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (g_nvi == INVALID_HANDLE_VALUE) {
        g_nvi_err = GetLastError();
        alog("nvinput: loading failed: %s", errtext(g_nvi_err));
        return 0;
    }
    memset(&g_nvi_info, 0, sizeof g_nvi_info);
    if (!DeviceIoControl(g_nvi, NVINPUT_IOCTL_INFO, NULL, 0, &g_nvi_info, sizeof g_nvi_info, &got, NULL) ||
        got != sizeof g_nvi_info || g_nvi_info.version != NVINPUT_VERSION || g_nvi_info.size != sizeof g_nvi_info) {
        g_nvi_err = GetLastError() ? GetLastError() : ERROR_REVISION_MISMATCH;
        alog("nvinput: INFO failed or another interface (got %lu bytes, version %lu, size %lu; want %u, %u)",
             got, g_nvi_info.version, g_nvi_info.size, NVINPUT_VERSION, (unsigned)sizeof g_nvi_info);
        nvi_close("wrong interface");
        return 0;
    }
    nvi_pull_log();
    alog("nvinput: loaded: keys %s, mouse relative %s, absolute %s; VKD %08lX (%lu services), VMD %08lX (%lu services)%s",
         (g_nvi_info.flags & NVINPUT_HAVE_KEYS) ? "yes" : "no", (g_nvi_info.flags & NVINPUT_HAVE_MOUSE) ? "yes" : "no",
         (g_nvi_info.flags & NVINPUT_HAVE_ABS) ? "yes" : "no", g_nvi_info.vkd_version, g_nvi_info.vkd_services,
         g_nvi_info.vmd_version, g_nvi_info.vmd_services,
         (g_nvi_info.flags & NVINPUT_HAVE_DEBUGCON) ? ", its lines also on port 0xE9" : "");
    g_nvi_failed = 0;
    g_nvi_err = 0;
    g_nvi_used = GetTickCount();
    return 1;
}

/* the path a request takes: PATH_VXD when asked for (or /vxdinput and not
 * PATH_USER asked for) and the loaded VxD has what it needs (NVINPUT_HAVE_*) */
static DWORD input_path(int ask_vxd, int ask_user, DWORD need)
{
    if (ask_user || (!ask_vxd && !cfg.vxdinput)) return PATH_USER;
    if (nvi_open() && (g_nvi_info.flags & need) == need) {
        g_nvi_used = GetTickCount();
        return PATH_VXD;
    }
    alog("  nvinput.vxd %s: through %s instead", g_nvi == INVALID_HANDLE_VALUE ? "not loaded" : "lacks that service",
         need == NVINPUT_HAVE_KEYS ? "keybd_event" : "mouse_event");
    return PATH_USER;
}

/* scan codes through VKD_Force_Keys; 0 or a Win32 error. A full VKD
 * buffer (carry) is retried for the codes it did not take, 20 ms apart,
 * for up to 2 s. */
static DWORD nvi_keys(const BYTE *sc, DWORD n)
{
    struct nvinput_keys in;
    struct nvinput_result out;
    DWORD got, k, tries = 0, e;
    while (n) {
        k = n > NVINPUT_MAX_SCAN ? NVINPUT_MAX_SCAN : n;
        memset(&in, 0, sizeof in);
        in.count = k;
        memcpy(in.scan, sc, k);
        memset(&out, 0, sizeof out);
        if (!DeviceIoControl(g_nvi, NVINPUT_IOCTL_KEYS, &in, sizeof in, &out, sizeof out, &got, NULL)) {
            e = GetLastError();
            nvi_pull_log();
            return e ? e : ERROR_GEN_FAILURE;
        }
        nvi_pull_log();
        if (out.carry) {
            if (out.left > k) out.left = k;
            k -= out.left;
            /* a prefix taken without its code: send it again with the code
             * (E0 E0 xx is the lesser evil than a bare xx, another key) */
            if (k && (sc[k - 1] == 0xE0 || sc[k - 1] == 0xE1)) k--;
            if (!k && ++tries > 100) return ERROR_BUSY;
            Sleep(20);
        } else {
            tries = 0;
        }
        sc += k;
        n -= k;
    }
    g_nvi_used = GetTickCount();
    return 0;
}

static DWORD nvi_mouse(DWORD kind, LONG x, LONG y, DWORD buttons, DWORD flags)
{
    struct nvinput_mouse in;
    struct nvinput_result out;
    DWORD got, e;
    in.kind = kind;
    in.x = x;
    in.y = y;
    in.buttons = buttons;
    in.flags = flags;
    if (!DeviceIoControl(g_nvi, NVINPUT_IOCTL_MOUSE, &in, sizeof in, &out, sizeof out, &got, NULL)) {
        e = GetLastError();
        nvi_pull_log();
        return e ? e : ERROR_GEN_FAILURE;
    }
    nvi_pull_log();
    g_nvi_used = GetTickCount();
    g_nvi_mouse = 1;
    return 0;
}

/* ------------------------------------------------------------ held keys and buttons */
static struct { BYTE vk, scan, ext, vxd; } g_held[32];
static int g_nheld;
static DWORD g_buttons;              /* MOUSEEVENTF_*DOWN of buttons held (mouse_event) */
static DWORD g_vbuttons;             /* NVINPUT_BTN_* held (nvinput.vxd) */

/* one key transition; through nvinput.vxd as set-1 scan codes (E0 first
 * for an extended key, break = make | 80h). 0 or a Win32 error. */
static DWORD key_event(BYTE vk, BYTE scan, int ext, int up, int vxd)
{
    int i;
    if (!scan && vk) scan = (BYTE)MapVirtualKeyA(vk, 0);
    if (!vk && scan) vk = (BYTE)MapVirtualKeyA(scan, 1);
    if (up) {                           /* released the way it was pressed */
        for (i = 0; i < g_nheld; i++)
            if (g_held[i].vk == vk && g_held[i].scan == scan && g_held[i].ext == ext) {
                vxd = g_held[i].vxd && g_nvi != INVALID_HANDLE_VALUE;
                break;
            }
    }
    if (vxd) {
        BYTE b[2];
        DWORD n = 0, e;
        if (!scan || (scan & 0x80)) return ERROR_INVALID_PARAMETER;
        if (ext) b[n++] = 0xE0;
        b[n++] = (BYTE)(scan | (up ? 0x80 : 0));
        if ((e = nvi_keys(b, n)) != 0) return e;
    } else {
        keybd_event(vk, scan, (ext ? KEYEVENTF_EXTENDEDKEY : 0) | (up ? KEYEVENTF_KEYUP : 0), 0);
    }
    for (i = 0; i < g_nheld; i++)
        if (g_held[i].vk == vk && g_held[i].scan == scan && g_held[i].ext == ext && (up || g_held[i].vxd == vxd)) break;
    if (up && i < g_nheld) g_held[i] = g_held[--g_nheld];
    else if (!up && i == g_nheld && g_nheld < 32) {
        g_held[g_nheld].vk = vk;
        g_held[g_nheld].scan = scan;
        g_held[g_nheld].ext = (BYTE)ext;
        g_held[g_nheld].vxd = (BYTE)vxd;
        g_nheld++;
    }
    return 0;
}

/* the keys and buttons held through nvinput, released through it */
static void release_vxd_held(void)
{
    int i, n = 0;
    for (i = g_nheld; i-- > 0;) {
        if (g_held[i].vxd) {
            BYTE b[2];
            DWORD k = 0;
            if (g_held[i].ext) b[k++] = 0xE0;
            b[k++] = (BYTE)(g_held[i].scan | 0x80);
            if (g_nvi != INVALID_HANDLE_VALUE) nvi_keys(b, k);
            g_held[i] = g_held[--g_nheld];      /* the last entry was visited already */
            n++;
        }
    }
    if (n) alog("released %d key(s) left down through nvinput", n);
    if (g_vbuttons) {
        alog("releasing mouse button(s) %lx left down through nvinput", g_vbuttons);
        if (g_nvi != INVALID_HANDLE_VALUE) nvi_mouse(NVINPUT_MOUSE_REL, 0, 0, 0, 0);
        g_vbuttons = 0;
    }
}

/* a client that went away must not leave Ctrl or a mouse button down */
static void release_held(void)
{
    release_vxd_held();
    if (g_nheld) alog("releasing %d key(s) the client left down", g_nheld);
    while (g_nheld) {
        g_nheld--;
        keybd_event(g_held[g_nheld].vk, g_held[g_nheld].scan,
                    (g_held[g_nheld].ext ? KEYEVENTF_EXTENDEDKEY : 0) | KEYEVENTF_KEYUP, 0);
    }
    if (g_buttons) {
        alog("releasing mouse button(s) %lx the client left down", g_buttons);
        mouse_event(g_buttons << 1, 0, 0, 0, 0);    /* xDOWN << 1 = xUP */
        g_buttons = 0;
    }
}

/* ------------------------------------------------------------ processes */
#define NPROC 32
static struct { DWORD pid; HANDLE h; } g_proc[NPROC];
static int g_proc_next;

static void proc_add(DWORD pid, HANDLE h)
{
    int i;
    for (i = 0; i < NPROC; i++)
        if (!g_proc[i].h) break;
    if (i == NPROC) {                       /* full: forget the oldest */
        i = g_proc_next;
        g_proc_next = (g_proc_next + 1) % NPROC;
        CloseHandle(g_proc[i].h);
    }
    g_proc[i].pid = pid;
    g_proc[i].h = h;
}

/* our handle, or one opened now (*own = 1: close it after use) */
static HANDLE proc_handle(DWORD pid, int *own)
{
    int i;
    HANDLE h;
    *own = 0;
    for (i = 0; i < NPROC; i++)
        if (g_proc[i].h && g_proc[i].pid == pid) return g_proc[i].h;
    h = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (h) *own = 1;
    return h;
}

/* waits up to ms for the process; gives up early when the client hangs up.
 * 1 exited, 0 still running, -1 the client is gone */
static int proc_wait(SOCKET s, HANDLE h, DWORD ms)
{
    for (;;) {
        DWORD slice = ms > 200 ? 200 : ms;
        char c;
        if (WaitForSingleObject(h, slice) == WAIT_OBJECT_0) return 1;
        if (ms != INFINITE) ms -= slice;
        if (!ms) return 0;
        if (wait_sock(s, 0, 1) == 1 && ws.recv(s, &c, 1, MSG_PEEK) <= 0) return -1;
        if (quit_requested()) return 0;
    }
}

static int focus_window(HWND w);

/* RUN_NOFOCUS: the program was shown with SW_SHOWNOACTIVATE, which a
 * program may ignore (regedit took a full-screen game's focus,
 * 2026-11-13): once it is idle, give the foreground back to the window
 * that had it */
static void keep_focus(HANDLE proc, HWND prev)
{
    HWND fg;
    WaitForInputIdle(proc, 3000);
    Sleep(200);
    fg = GetForegroundWindow();
    if (fg != prev && IsWindow(prev)) {
        int ok = focus_window(prev);
        alog("  --nofocus: %08lX took the foreground; back to %08lX: %s", (DWORD)(UINT_PTR)fg,
             (DWORD)(UINT_PTR)prev, ok ? "done" : "refused");
    }
}

static int cmd_run(SOCKET s, struct rd *r)
{
    static char line[NVA_MAX_REQ + MAX_PATH + 8];
    HWND prev_fg = NULL;
    DWORD flags = rd_u32(r), timeout = rd_u32(r), code = 0, state = 0;
    const char *cmd, *cwd;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    BYTE out[12];
    int w;
    BOOL ok;
    UINT em;
    DWORD e;
    if (r->bad) return fail(s, NVA_EPROTO, "run: short request");
    cmd = rd_str(r);
    cwd = rd_str(r);
    if (!*cmd) return fail(s, NVA_EARG, "run: empty command line");
    if (*cwd && !path_ok(cwd)) return fail(s, NVA_EARG, "run: bad working directory");
    line[0] = 0;
    if (flags & RUN_SHELL) {
        if (!GetEnvironmentVariableA("COMSPEC", line, MAX_PATH) || lstrlenA(line) >= MAX_PATH)
            copy_str(line, "COMMAND.COM", MAX_PATH);
        lstrcatA(line, " /C ");
    }
    lstrcatA(line, cmd);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = (flags & RUN_HIDDEN) ? SW_HIDE : (flags & RUN_NOFOCUS) ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL;
    if (flags & RUN_NOFOCUS) prev_fg = GetForegroundWindow();
    alog("run [%.400s]%s%s%s%s", line, *cwd ? " in " : "", cwd, (flags & RUN_WAIT) ? " (wait)" : "",
         (flags & RUN_NOFOCUS) ? " (no focus)" : "");
    /* the child inherits the error mode: give it the default one, so a
     * missing DLL or an empty drive shows its box on the screen */
    em = SetErrorMode(0);
    ok = CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, *cwd ? cwd : NULL, &si, &pi);
    e = GetLastError();
    SetErrorMode(em);
    if (!ok) return fail(s, NVA_EFAIL, "run: %s", errtext(e));
    CloseHandle(pi.hThread);
    alog("  pid %08lX", pi.dwProcessId);
    if (prev_fg) keep_focus(pi.hProcess, prev_fg);
    if (flags & RUN_WAIT) {
        w = proc_wait(s, pi.hProcess, timeout ? timeout : INFINITE);
        if (w < 0) {
            alog("  client went away while waiting; pid %08lX keeps running", pi.dwProcessId);
            proc_add(pi.dwProcessId, pi.hProcess);
            return -1;
        }
        if (w > 0) {
            GetExitCodeProcess(pi.hProcess, &code);
            state = 1;
            alog("  exited with %lu", code);
        }
    }
    if (state == 1) CloseHandle(pi.hProcess);
    else proc_add(pi.dwProcessId, pi.hProcess);
    wr32(out, pi.dwProcessId);
    wr32(out + 4, state);
    wr32(out + 8, code);
    return reply(s, (flags & RUN_WAIT) && !state ? NVA_ETIMEOUT : NVA_OK, out, 12);
}

static int cmd_wait(SOCKET s, struct rd *r)
{
    DWORD pid = rd_u32(r), timeout = rd_u32(r), code = 0, state = 0;
    HANDLE h;
    int own, w;
    BYTE out[8];
    if (r->bad) return fail(s, NVA_EPROTO, "wait: short request");
    h = proc_handle(pid, &own);
    if (!h) return fail(s, NVA_EFAIL, "wait: no process %08lX: %s", pid, errtext(GetLastError()));
    w = proc_wait(s, h, timeout);
    if (w > 0) {
        GetExitCodeProcess(h, &code);
        state = 1;
    }
    if (own) CloseHandle(h);
    if (w < 0) return -1;
    wr32(out, state);
    wr32(out + 4, code);
    return reply(s, state ? NVA_OK : NVA_ETIMEOUT, out, 8);
}

struct closer {
    DWORD pid;
    int visible_only;
    int n;
};

static BOOL CALLBACK close_cb(HWND w, LPARAM lp)
{
    struct closer *c = (struct closer *)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == c->pid && (!c->visible_only || IsWindowVisible(w))) {
        PostMessageA(w, WM_CLOSE, 0, 0);
        c->n++;
    }
    return TRUE;
}

/* After TerminateProcess: a program that held an exclusive DirectDraw mode
 * leaves the desktop in its mode (Win9x runs no DLL_PROCESS_DETACH for a
 * terminated process, so DirectDraw never restores it), and the next start
 * of such a program hung (2026-11-13). Back to the registry's mode when the
 * current one differs. */
static void restore_mode(void)
{
    DEVMODEA reg;
    HDC dc = GetDC(NULL);
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN), bpp = 0;
    LONG rc;
    if (dc) {
        bpp = GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES);
        ReleaseDC(NULL, dc);
    }
    memset(&reg, 0, sizeof reg);
    reg.dmSize = sizeof reg;
    if (!EnumDisplaySettingsA(NULL, ENUM_REGISTRY_SETTINGS, &reg)) {
        alog("  display %dx%d %d bpp; the registry's mode is unknown: ChangeDisplaySettings(NULL, 0)", w, h, bpp);
        rc = ChangeDisplaySettingsA(NULL, 0);
        tb_add("display: %dx%d %d bpp, registry mode unknown; ChangeDisplaySettings(NULL, 0) = %ld\n", w, h, bpp, rc);
        return;
    }
    if ((DWORD)w == reg.dmPelsWidth && (DWORD)h == reg.dmPelsHeight && (!reg.dmBitsPerPel || (DWORD)bpp == reg.dmBitsPerPel)) {
        tb_add("display: %dx%d %d bpp, the desktop's mode\n", w, h, bpp);
        return;
    }
    rc = ChangeDisplaySettingsA(NULL, 0);
    alog("  display was %dx%d %d bpp: desktop mode %lux%lu %lu bpp restored, ChangeDisplaySettings = %ld", w, h, bpp,
         reg.dmPelsWidth, reg.dmPelsHeight, reg.dmBitsPerPel, rc);
    tb_add("display: was %dx%d %d bpp; the desktop's %lux%lu %lu bpp restored (ChangeDisplaySettings(NULL, 0) = %ld%s)\n",
           w, h, bpp, reg.dmPelsWidth, reg.dmPelsHeight, reg.dmBitsPerPel, rc, rc == DISP_CHANGE_SUCCESSFUL ? ", ok" : ", FAILED");
}

/* KILL: WM_CLOSE to the process's top-level windows (its visible ones, or
 * all when none is visible) and up to `grace` ms for it to exit, then
 * TerminateProcess and the display mode back (restore_mode). Reply: text,
 * what happened (a client of protocol 1 sends 8 bytes and ignores it). */
static int cmd_kill(SOCKET s, struct rd *r)
{
    DWORD pid = rd_u32(r), code = rd_u32(r), flags = 0, grace = KILL_GRACE_MS, ec = 0;
    struct closer c;
    HANDLE h;
    int own, ok, w;
    if (r->bad) return fail(s, NVA_EPROTO, "kill: short request");
    if (r->n >= 8) {
        flags = rd_u32(r);
        grace = rd_u32(r);
    }
    if (pid == GetCurrentProcessId()) return fail(s, NVA_EARG, "kill: that is the agent (use quit)");
    if (grace > 600000u) grace = 600000u;
    alog("kill %08lX%s", pid, (flags & KILL_HARD) ? " (hard)" : "");
    h = proc_handle(pid, &own);
    if (!h) return fail(s, NVA_EFAIL, "kill: no process %08lX: %s", pid, errtext(GetLastError()));
    tb_reset();
    if (!(flags & KILL_HARD)) {
        c.pid = pid;
        c.visible_only = 1;
        c.n = 0;
        EnumWindows(close_cb, (LPARAM)&c);
        if (!c.n) {
            c.visible_only = 0;
            EnumWindows(close_cb, (LPARAM)&c);
        }
        if (c.n) {
            alog("  WM_CLOSE to %d window(s), up to %lu ms", c.n, grace);
            w = proc_wait(s, h, grace);
            if (w < 0) {                /* the client hung up: finish the kill, no reply */
                alog("  the client went away during the wait; terminating anyway");
                if (WaitForSingleObject(h, 0) != WAIT_OBJECT_0 && TerminateProcess(h, code)) {
                    WaitForSingleObject(h, 5000);
                    if (!(flags & KILL_KEEPMODE)) {
                        Sleep(300);
                        restore_mode();
                    }
                }
                if (own) CloseHandle(h);
                return -1;
            }
            if (w > 0) {
                GetExitCodeProcess(h, &ec);
                alog("  closed, exit code %lu", ec);
                tb_add("closed: WM_CLOSE to %d window(s), exited with %lu\n", c.n, ec);
                if (own) CloseHandle(h);
                return tb_reply(s);
            }
            tb_add("WM_CLOSE to %d window(s): still running after %lu ms\n", c.n, grace);
        } else {
            tb_add("no top-level window to send WM_CLOSE\n");
        }
    }
    ok = TerminateProcess(h, code);
    if (!ok) {
        DWORD e = GetLastError();
        if (own) CloseHandle(h);
        return fail(s, NVA_EFAIL, "kill %08lX: %s", pid, errtext(e));
    }
    WaitForSingleObject(h, 5000);
    if (own) CloseHandle(h);
    tb_add("terminated (exit code %lu)\n", code);
    if (!(flags & KILL_KEEPMODE)) {
        Sleep(300);
        restore_mode();
    }
    return tb_reply(s);
}

static int cmd_ps(SOCKET s)
{
    PROCESSENTRY32 pe;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    BOOL more;
    if (snap == INVALID_HANDLE_VALUE) return fail(s, NVA_EFAIL, "ps: %s", errtext(GetLastError()));
    tb_reset();
    memset(&pe, 0, sizeof pe);
    pe.dwSize = sizeof pe;
    for (more = Process32First(snap, &pe); more; more = Process32Next(snap, &pe)) {
        pe.szExeFile[sizeof pe.szExeFile - 1] = 0;
        tb_add("0x%08lX\t0x%08lX\t%lu\t%s\n", pe.th32ProcessID, pe.th32ParentProcessID,
               pe.cntThreads, pe.szExeFile);
        pe.dwSize = sizeof pe;
    }
    CloseHandle(snap);
    return tb_reply(s);
}

/* ------------------------------------------------------------ files */
static int cmd_put(SOCKET s, DWORD len)
{
    static char path[MAX_PATH];
    BYTE h[10];
    DWORD off, flags, plen, left, werr = 0, w, size;
    HANDLE f;
    if (len < 10) {
        if (drain(s, len)) return -1;
        return fail(s, NVA_EPROTO, "put: short request");
    }
    if (recv_exact(s, h, 10, IO_MS)) return -1;
    off = rd32(h);
    flags = rd32(h + 4);
    plen = rd16(h + 8);
    left = len - 10;
    if (plen == 0 || plen >= MAX_PATH - 16 || plen > left) {
        if (drain(s, left)) return -1;
        return fail(s, NVA_EARG, "put: bad path length %lu", plen);
    }
    if (recv_exact(s, path, plen, IO_MS)) return -1;
    path[plen] = 0;
    left -= plen;
    if (lstrlenA(path) != (int)plen) {
        if (drain(s, left)) return -1;
        return fail(s, NVA_EARG, "put: NUL in the path");
    }
    if (off == 0 || (flags & PUT_CREATE)) alog("put %s (%lu bytes at %lu%s)", path, left, off,
                                               (flags & PUT_CREATE) ? ", create" : "");
    f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                    (flags & PUT_CREATE) ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        werr = GetLastError();
        if (drain(s, left)) return -1;
        return fail(s, NVA_EFAIL, "put %s: %s", path, errtext(werr));
    }
    if (SetFilePointer(f, (LONG)off, NULL, FILE_BEGIN) == 0xFFFFFFFFu && GetLastError() != NO_ERROR)
        werr = GetLastError();
    while (left) {
        DWORD k = left > sizeof g_io ? sizeof g_io : left;
        if (recv_exact(s, g_io, k, IO_MS)) {
            CloseHandle(f);
            alog("  put %s: the client went away", path);
            return -1;
        }
        if (!werr && (!WriteFile(f, g_io, k, &w, NULL) || w != k))
            werr = GetLastError() ? GetLastError() : ERROR_DISK_FULL;
        left -= k;
    }
    size = GetFileSize(f, NULL);
    CloseHandle(f);
    if (werr) return fail(s, NVA_EFAIL, "put %s: %s", path, errtext(werr));
    wr32(h, size);
    return reply(s, NVA_OK, h, 4);
}

static int cmd_get(SOCKET s, struct rd *r)
{
    DWORD off = rd_u32(r), max = rd_u32(r), size, n, got;
    const char *path;
    HANDLE f;
    BYTE h[4];
    if (r->bad) return fail(s, NVA_EPROTO, "get: short request");
    path = rd_str(r);
    if (!path_ok(path)) return fail(s, NVA_EARG, "get: bad path");
    f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return fail(s, NVA_EFAIL, "get %s: %s", path, errtext(GetLastError()));
    size = GetFileSize(f, NULL);
    if (size == 0xFFFFFFFFu) {
        DWORD e = GetLastError();
        CloseHandle(f);
        return fail(s, NVA_EFAIL, "get %s: %s", path, errtext(e));
    }
    n = off >= size ? 0 : size - off;
    if (n > max) n = max;
    if (off == 0) alog("get %s (%lu of %lu bytes)", path, n, size);
    if (n && SetFilePointer(f, (LONG)off, NULL, FILE_BEGIN) == 0xFFFFFFFFu && GetLastError() != NO_ERROR) {
        DWORD e = GetLastError();
        CloseHandle(f);
        return fail(s, NVA_EFAIL, "get %s: %s", path, errtext(e));
    }
    wr32(h, size);
    if (reply_hdr(s, NVA_OK, 4 + n) || send_all(s, h, 4)) {
        CloseHandle(f);
        return -1;
    }
    while (n) {
        DWORD k = n > sizeof g_io ? sizeof g_io : n;
        if (!ReadFile(f, g_io, k, &got, NULL) || got != k) {
            /* the length is promised already: all we can do is hang up */
            alog("  get %s: read failed after the header: %s", path, errtext(GetLastError()));
            CloseHandle(f);
            return -1;
        }
        if (send_all(s, g_io, k)) {
            CloseHandle(f);
            return -1;
        }
        n -= k;
    }
    CloseHandle(f);
    return 0;
}

static int is_dir(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != 0xFFFFFFFFu && (a & FILE_ATTRIBUTE_DIRECTORY);
}

/* dir + "\" + name into out (MAX_PATH); 0 when it does not fit */
static int join(char *out, const char *dir, const char *name)
{
    int n = lstrlenA(dir);
    if (n + 1 + lstrlenA(name) >= MAX_PATH) return 0;
    lstrcpyA(out, dir);
    if (n && out[n - 1] != '\\' && out[n - 1] != ':') lstrcatA(out, "\\");
    lstrcatA(out, name);
    return 1;
}

static void fmt_time(char *b, const FILETIME *ft)
{
    FILETIME lt;
    SYSTEMTIME st;
    if (!FileTimeToLocalFileTime(ft, &lt) || !FileTimeToSystemTime(&lt, &st)) {
        lstrcpyA(b, "-");
        return;
    }
    wsprintfA(b, "%04u-%02u-%02u %02u:%02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour,
              st.wMinute, st.wSecond);
}

static int cmd_ls(SOCKET s, struct rd *r)
{
    char pat[MAX_PATH], tm[32], at[5];
    const char *path = rd_str(r);
    WIN32_FIND_DATAA fd;
    HANDLE h;
    DWORD e;
    if (!*path) path = "C:\\";
    if (!path_ok(path)) return fail(s, NVA_EARG, "ls: bad path");
    if (is_dir(path)) {
        if (!join(pat, path, "*.*")) return fail(s, NVA_EARG, "ls: path too long");
    } else {
        copy_str(pat, path, MAX_PATH);
    }
    tb_reset();
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        e = GetLastError();
        if ((e == ERROR_FILE_NOT_FOUND || e == ERROR_NO_MORE_FILES) && is_dir(path)) return tb_reply(s);
        return fail(s, NVA_EFAIL, "ls %s: %s", path, errtext(e));
    }
    do {
        if (!lstrcmpA(fd.cFileName, ".") || !lstrcmpA(fd.cFileName, "..")) continue;
        fmt_time(tm, &fd.ftLastWriteTime);
        at[0] = (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) ? 'r' : '-';
        at[1] = (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) ? 'h' : '-';
        at[2] = (fd.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) ? 's' : '-';
        at[3] = (fd.dwFileAttributes & FILE_ATTRIBUTE_ARCHIVE) ? 'a' : '-';
        at[4] = 0;
        tb_add("%c\t%lu\t%s\t%s\t%s\n", (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 'd' : 'f',
               fd.nFileSizeLow, tm, at, fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return tb_reply(s);
}

/* path -> its full and short forms; 0 when it has "." or ".." or empty
 * components or one that ends in a dot or space (other spellings) */
static int canon(const char *path, char *full, char *shrt)
{
    char *fp;
    const char *c, *q;
    DWORD n;
    for (c = q = path + 3;; q++) {                 /* after "X:\" */
        if (*q == '\\' || *q == '/' || !*q) {
            int k = (int)(q - c);
            if (k == 0 && *q) return 0;
            if ((k == 1 && c[0] == '.') || (k == 2 && c[0] == '.' && c[1] == '.')) return 0;
            if (k && (c[k - 1] == '.' || c[k - 1] == ' ')) return 0;
            if (!*q) break;
            c = q + 1;
        }
    }
    n = GetFullPathNameA(path, MAX_PATH, full, &fp);
    if (!n || n >= MAX_PATH) return 0;
    if (n > 3 && full[n - 1] == '\\') full[--n] = 0;
    if (!GetShortPathNameA(full, shrt, MAX_PATH)) lstrcpyA(shrt, full);
    return 1;
}

/* is p (n chars) dir, in its long or short form, or a directory above it? */
static int above(const char *dir, const char *p, int n)
{
    char d[MAX_PATH], sd[MAX_PATH];
    int k;
    copy_str(d, dir, MAX_PATH);
    k = lstrlenA(d);
    if (k > 3 && d[k - 1] == '\\') d[k - 1] = 0;
    if (!GetShortPathNameA(d, sd, MAX_PATH)) lstrcpyA(sd, d);
    return (prefix_i(d, p, n) && (d[n] == 0 || d[n] == '\\')) ||
           (prefix_i(sd, p, n) && (sd[n] == 0 || sd[n] == '\\'));
}

/* recursive delete: refuses drive roots, relative and odd spellings, and
 * the Windows and system directories and everything above them; full gets
 * the path rm_tree works on */
static int rm_protected(const char *path, char *full)
{
    char shrt[MAX_PATH], w[MAX_PATH];
    int n, ns;
    if (!(path[0] && path[1] == ':' && path[2] == '\\') || !canon(path, full, shrt)) return 1;
    n = lstrlenA(full);
    ns = lstrlenA(shrt);
    if (n <= 3 || ns <= 3) return 1;
    GetWindowsDirectoryA(w, MAX_PATH);
    if (above(w, full, n) || above(w, shrt, ns)) return 1;
    GetSystemDirectoryA(w, MAX_PATH);
    if (above(w, full, n) || above(w, shrt, ns)) return 1;
    return 0;
}

/* do two paths name the same file (case, short names)? */
static int same_file(const char *a, const char *b)
{
    char fa[MAX_PATH], fb[MAX_PATH], sa[MAX_PATH], sb[MAX_PATH], *fp;
    if (!GetFullPathNameA(a, MAX_PATH, fa, &fp) || !GetFullPathNameA(b, MAX_PATH, fb, &fp)) return 0;
    if (!lstrcmpiA(fa, fb)) return 1;
    return GetShortPathNameA(fa, sa, MAX_PATH) && GetShortPathNameA(fb, sb, MAX_PATH) && !lstrcmpiA(sa, sb);
}

static DWORD g_rm_files, g_rm_dirs, g_rm_err;
static char g_rm_errpath[MAX_PATH];

static void rm_note(const char *p)
{
    if (!g_rm_err) {
        g_rm_err = GetLastError();
        if (!g_rm_err) g_rm_err = ERROR_ACCESS_DENIED;
        copy_str(g_rm_errpath, p, MAX_PATH);
    }
}

static void rm_tree(const char *dir, int depth)
{
    char pat[MAX_PATH], child[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    if (depth > 64 || !join(pat, dir, "*.*")) {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        rm_note(dir);
        return;
    }
    h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!lstrcmpA(fd.cFileName, ".") || !lstrcmpA(fd.cFileName, "..")) continue;
            if (!join(child, dir, fd.cFileName)) {
                SetLastError(ERROR_FILENAME_EXCED_RANGE);
                rm_note(dir);
                continue;
            }
            SetFileAttributesA(child, FILE_ATTRIBUTE_NORMAL);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                rm_tree(child, depth + 1);
            } else if (DeleteFileA(child)) {
                g_rm_files++;
            } else {
                rm_note(child);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (RemoveDirectoryA(dir)) g_rm_dirs++;
    else rm_note(dir);
}

static int cmd_rm(SOCKET s, struct rd *r)
{
    static char full[MAX_PATH];
    DWORD flags = rd_u32(r), a;
    const char *path;
    if (r->bad) return fail(s, NVA_EPROTO, "rm: short request");
    path = rd_str(r);
    if (!path_ok(path)) return fail(s, NVA_EARG, "rm: bad path");
    a = GetFileAttributesA(path);
    if (a == 0xFFFFFFFFu) return fail(s, NVA_EFAIL, "rm %s: %s", path, errtext(GetLastError()));
    alog("rm %s%s", path, (flags & RM_RECURSIVE) ? " (recursive)" : "");
    tb_reset();
    if (a & FILE_ATTRIBUTE_DIRECTORY) {
        if (flags & RM_RECURSIVE) {
            if (rm_protected(path, full)) return fail(s, NVA_EARG, "rm: refusing to delete %s recursively", path);
            g_rm_files = g_rm_dirs = g_rm_err = 0;
            rm_tree(full, 0);
            alog("  %lu files, %lu directories", g_rm_files, g_rm_dirs);
            if (g_rm_err) return fail(s, NVA_EFAIL, "rm %s: %lu files and %lu directories removed, then %s: %s",
                                      path, g_rm_files, g_rm_dirs, g_rm_errpath, errtext(g_rm_err));
            tb_add("%lu files, %lu directories\n", g_rm_files, g_rm_dirs);
        } else {
            if (!RemoveDirectoryA(path)) return fail(s, NVA_EFAIL, "rm %s: %s", path, errtext(GetLastError()));
            tb_add("1 directory\n");
        }
    } else {
        if ((flags & RM_FORCE) && (a & FILE_ATTRIBUTE_READONLY))
            SetFileAttributesA(path, a & ~(DWORD)FILE_ATTRIBUTE_READONLY);
        if (!DeleteFileA(path)) return fail(s, NVA_EFAIL, "rm %s: %s", path, errtext(GetLastError()));
        tb_add("1 file\n");
    }
    return tb_reply(s);
}

static int cmd_mkdir(SOCKET s, struct rd *r)
{
    char p[MAX_PATH];
    const char *path = rd_str(r);
    int i;
    DWORD e;
    if (!path_ok(path)) return fail(s, NVA_EARG, "mkdir: bad path");
    copy_str(p, path, MAX_PATH);
    alog("mkdir %s", p);
    /* the parents, after "X:\" (or after the first character) */
    for (i = (p[1] == ':' && p[2] == '\\') ? 3 : 1; i < lstrlenA(p); i++) {
        if (p[i] == '\\') {
            p[i] = 0;
            CreateDirectoryA(p, NULL);
            p[i] = '\\';
        }
    }
    if (!CreateDirectoryA(p, NULL)) {
        e = GetLastError();
        if (!is_dir(p)) return fail(s, NVA_EFAIL, "mkdir %s: %s", p, errtext(e));
    }
    return reply(s, NVA_OK, NULL, 0);
}

static int cmd_move(SOCKET s, struct rd *r)
{
    char tmp[MAX_PATH];
    DWORD flags = rd_u32(r), a, e;
    const char *src, *dst;
    if (r->bad) return fail(s, NVA_EPROTO, "move: short request");
    src = rd_str(r);
    dst = rd_str(r);
    if (!path_ok(src) || !path_ok(dst)) return fail(s, NVA_EARG, "move: bad path");
    alog("move %s -> %s", src, dst);
    a = GetFileAttributesA(dst);
    if ((flags & MOVE_REPLACE) && a != 0xFFFFFFFFu && !(a & FILE_ATTRIBUTE_DIRECTORY) && !same_file(src, dst)) {
        /* the old dst is set aside, not deleted, until the move worked */
        if (lstrlenA(dst) + 5 >= MAX_PATH) return fail(s, NVA_EARG, "move: path too long");
        lstrcpyA(tmp, dst);
        lstrcatA(tmp, ".NV~");
        SetFileAttributesA(tmp, FILE_ATTRIBUTE_NORMAL);
        DeleteFileA(tmp);
        if (!MoveFileA(dst, tmp)) return fail(s, NVA_EFAIL, "move: cannot replace %s: %s", dst, errtext(GetLastError()));
        if (!MoveFileA(src, dst)) {
            e = GetLastError();
            MoveFileA(tmp, dst);
            return fail(s, NVA_EFAIL, "move %s %s: %s", src, dst, errtext(e));
        }
        SetFileAttributesA(tmp, FILE_ATTRIBUTE_NORMAL);
        DeleteFileA(tmp);
        return reply(s, NVA_OK, NULL, 0);
    }
    if (!MoveFileA(src, dst)) return fail(s, NVA_EFAIL, "move %s %s: %s", src, dst, errtext(GetLastError()));
    return reply(s, NVA_OK, NULL, 0);
}

/* ------------------------------------------------------------ keyboard and mouse */
/* events of 8 bytes: u8 action (1 down, 2 up, 3 tap), u8 vk, u8 scan,
 * u8 flags (KEYF_*: extended key, path), u16 delay_ms after the event,
 * u16 0. A zero scan code is looked up from the VK (MapVirtualKey), a zero
 * VK from the scan code. Reply: u32 the paths used (PATH_*; a client of
 * protocol 1 ignores it). */
static int cmd_key(SOCKET s, struct rd *r)
{
    DWORD n = r->n / 8, i, used = 0, path, err;
    const BYTE *e = r->p;
    BYTE out[4];
    if (r->n % 8 || !n) return fail(s, NVA_EPROTO, "key: payload of %lu bytes", r->n);
    alog("key: %lu event(s)", n);
    for (i = 0; i < n; i++, e += 8) {
        BYTE act = e[0], vk = e[1], sc = e[2];
        int ext = e[3] & KEYF_EXT;
        DWORD delay = rd16(e + 4);
        if (act < 1 || act > 3 || (!vk && !sc) || (e[3] & ~(KEYF_EXT | KEYF_VXD | KEYF_USER)))
            return fail(s, NVA_EARG, "key: bad event %lu (action %u vk %u scan %u flags %u)", i, act, vk, sc, e[3]);
        path = input_path(e[3] & KEYF_VXD, e[3] & KEYF_USER, NVINPUT_HAVE_KEYS);
        if (path == PATH_VXD && ((sc & 0x80) || (!sc && !MapVirtualKeyA(vk, 0))))
            return fail(s, NVA_EARG, "key: event %lu (vk %u scan %u) has no set-1 scan code for nvinput", i, vk, sc);
        used |= path;
        err = 0;
        if (act != 2) err = key_event(vk, sc, ext, 0, path == PATH_VXD);
        if (act == 3 && !err) Sleep(30);
        if (act != 1 && !err) err = key_event(vk, sc, ext, 1, path == PATH_VXD);
        if (err) return fail(s, NVA_EFAIL, "key: event %lu through nvinput: %s", i, errtext(err));
        if (delay) Sleep(delay > 10000 ? 10000 : delay);
    }
    if (used & PATH_VXD) alog("  through nvinput.vxd%s", (used & PATH_USER) ? " and keybd_event" : "");
    wr32(out, used);
    return reply(s, NVA_OK, out, 4);
}

/* one character's keys through nvinput: modifiers and the key down, 10 ms,
 * up again in reverse; 0 or a Win32 error */
static DWORD type_vxd(BYTE vk, BYTE mods)
{
    BYTE b[4];
    DWORD n = 0, e;
    BYTE sc = (BYTE)MapVirtualKeyA(vk, 0);
    if (!sc || (sc & 0x80)) return ERROR_INVALID_PARAMETER;
    if (mods & 2) b[n++] = 0x1D;
    if (mods & 4) b[n++] = 0x38;
    if (mods & 1) b[n++] = 0x2A;
    b[n++] = sc;
    e = nvi_keys(b, n);
    Sleep(10);
    n = 0;
    b[n++] = (BYTE)(sc | 0x80);
    if (mods & 1) b[n++] = 0xAA;
    if (mods & 4) b[n++] = 0xB8;
    if (mods & 2) b[n++] = 0x9D;
    if (!e) e = nvi_keys(b, n);
    else nvi_keys(b, n);                /* release what went down, whatever failed */
    return e;
}

/* text in the guest's ANSI code page through its own keyboard layout
 * (VkKeyScan), so the right keys are pressed whatever the layout */
static int cmd_type(SOCKET s, struct rd *r)
{
    DWORD delay = rd_u16(r), flags = rd_u16(r), typed = 0, skipped = 0, i, path, e;
    BYTE out[12];
    if (r->bad) return fail(s, NVA_EPROTO, "type: short request");
    if (flags & ~(TYPEF_VXD | TYPEF_USER | TYPEF_REPORT)) return fail(s, NVA_EARG, "type: flags %lx", flags);
    if (delay > 1000) delay = 1000;
    path = input_path(flags & TYPEF_VXD, flags & TYPEF_USER, NVINPUT_HAVE_KEYS);
    alog("type: %lu character(s)%s", r->n, path == PATH_VXD ? " through nvinput.vxd" : "");
    for (i = 0; i < r->n; i++) {
        char ch = (char)r->p[i];
        SHORT k;
        BYTE vk, mods;
        if (ch == '\r') continue;
        if (ch == '\n') k = VK_RETURN;
        else if (ch == '\t') k = VK_TAB;
        else k = VkKeyScanA(ch);
        if (k == -1 || (k & 0xFF) == 0xFF) {
            skipped++;
            continue;
        }
        vk = (BYTE)k;
        mods = (BYTE)(k >> 8);
        if (path == PATH_VXD) {
            e = type_vxd(vk, mods);
            if (e == ERROR_INVALID_PARAMETER) {         /* no scan code for that VK */
                skipped++;
                continue;
            }
            if (e) return fail(s, NVA_EFAIL, "type: character %lu through nvinput: %s", i, errtext(e));
        } else {
            if (mods & 2) key_event(VK_CONTROL, 0x1D, 0, 0, 0);
            if (mods & 4) key_event(VK_MENU, 0x38, 0, 0, 0);
            if (mods & 1) key_event(VK_SHIFT, 0x2A, 0, 0, 0);
            key_event(vk, 0, 0, 0, 0);
            key_event(vk, 0, 0, 1, 0);
            if (mods & 1) key_event(VK_SHIFT, 0x2A, 0, 1, 0);
            if (mods & 4) key_event(VK_MENU, 0x38, 0, 1, 0);
            if (mods & 2) key_event(VK_CONTROL, 0x1D, 0, 1, 0);
        }
        typed++;
        Sleep(delay);
    }
    if (skipped) alog("  %lu character(s) have no key in this layout", skipped);
    wr32(out, typed);
    wr32(out + 4, skipped);
    wr32(out + 8, path);
    return reply(s, NVA_OK, out, (flags & TYPEF_REPORT) ? 12 : 8);
}

#ifndef MOUSEEVENTF_WHEEL
#define MOUSEEVENTF_WHEEL 0x0800
#endif
#define MOUSE_ABS     1        /* x, y in desktop pixels; arg bit 0: correct with SetCursorPos */
#define MOUSE_REL     2        /* dx, dy in mickeys (Windows' acceleration applies) */
#define MOUSE_DOWN    3        /* arg: 1 left, 2 right, 3 middle */
#define MOUSE_UP      4
#define MOUSE_CLICK   5
#define MOUSE_WHEEL   6        /* arg: signed delta, 120 per notch, positive away from the user */
#define MOUSE_VXDRAW  7        /* nvinput only: x, y as given; arg bits 0-7 = AL as is, bit 8 absolute */
#define MOUSE_OPMASK  0xFFu

static DWORD norm(LONG v, int size)
{
    DWORD n;
    if (v <= 0 || size <= 1) return 0;
    if (v >= size) v = size - 1;
    /* the smallest n with n * size / 65536 == v: USER's mapping back */
    n = ((DWORD)v * 65536u + (DWORD)size - 1) / (DWORD)size;
    return n > 65535 ? 65535 : n;
}

/* MOUSE through nvinput.vxd: VMOUSE packets with the button state the VxD
 * path holds (g_vbuttons). 0 or a Win32 error. */
static DWORD mouse_vxd(DWORD op, LONG x, LONG y, DWORD arg)
{
    static const DWORD bit[4] = { 0, NVINPUT_BTN_LEFT, NVINPUT_BTN_RIGHT, NVINPUT_BTN_MIDDLE };
    DWORD e;
    switch (op) {
    case MOUSE_ABS: {
        int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
        return nvi_mouse(NVINPUT_MOUSE_ABS, (LONG)norm(x, w), (LONG)norm(y, h), g_vbuttons, 0);
    }
    case MOUSE_REL:
        return nvi_mouse(NVINPUT_MOUSE_REL, x, y, g_vbuttons, 0);
    case MOUSE_DOWN:
        g_vbuttons |= bit[arg];
        return nvi_mouse(NVINPUT_MOUSE_REL, 0, 0, g_vbuttons, 0);
    case MOUSE_UP:
        g_vbuttons &= ~bit[arg];
        return nvi_mouse(NVINPUT_MOUSE_REL, 0, 0, g_vbuttons, 0);
    case MOUSE_CLICK:
        e = nvi_mouse(NVINPUT_MOUSE_REL, 0, 0, g_vbuttons | bit[arg], 0);
        Sleep(40);
        if (!e) e = nvi_mouse(NVINPUT_MOUSE_REL, 0, 0, g_vbuttons, 0);
        return e;
    case MOUSE_VXDRAW:
        return nvi_mouse((arg & 0x100) ? NVINPUT_MOUSE_ABS : NVINPUT_MOUSE_REL, x, y, arg & 0xFF, NVINPUT_MF_RAW);
    }
    return ERROR_INVALID_PARAMETER;
}

static int cmd_mouse(SOCKET s, struct rd *r)
{
    DWORD rawop = rd_u32(r), arg, op, path, e;
    LONG x = (LONG)rd_u32(r), y = (LONG)rd_u32(r);
    static const DWORD down[4] = { 0, MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_MIDDLEDOWN };
    POINT pt;
    BYTE out[12];
    arg = rd_u32(r);
    if (r->bad) return fail(s, NVA_EPROTO, "mouse: short request");
    op = rawop & MOUSE_OPMASK;
    if (rawop & ~(MOUSE_OPMASK | MOUSE_VXD | MOUSE_USER | MOUSE_REPORT)) return fail(s, NVA_EARG, "mouse: op %lx", rawop);
    if ((op == MOUSE_DOWN || op == MOUSE_UP || op == MOUSE_CLICK) && (arg < 1 || arg > 3))
        return fail(s, NVA_EARG, "mouse: button %lu", arg);
    if (op == MOUSE_VXDRAW) {
        if (arg & ~0x1FFu) return fail(s, NVA_EARG, "mouse: raw arg %lx", arg);
        if (!nvi_open()) return fail(s, NVA_EFAIL, "mouse: nvinput.vxd not loaded: %s", errtext(g_nvi_err));
        path = PATH_VXD;
    } else if (op == MOUSE_WHEEL) {
        path = PATH_USER;              /* VMOUSE's packets have no wheel */
    } else {
        path = input_path(rawop & MOUSE_VXD, rawop & MOUSE_USER, op == MOUSE_ABS ? NVINPUT_HAVE_ABS : NVINPUT_HAVE_MOUSE);
    }
    if (path == PATH_VXD && op == MOUSE_REL && (x < -4096 || x > 4096 || y < -4096 || y > 4096))
        return fail(s, NVA_EARG, "mouse: relative move %ld,%ld beyond +-4096 for nvinput", x, y);
    if (path == PATH_VXD) {
        alog("mouse: op %lu %ld,%ld arg %lx through nvinput.vxd", op, x, y, arg);
        e = mouse_vxd(op, x, y, arg);
        if (e) return fail(s, NVA_EFAIL, "mouse: nvinput: %s", errtext(e));
        if (op == MOUSE_ABS) {
            int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
            Sleep(20);
            if (GetCursorPos(&pt) && (pt.x != x || pt.y != y)) {
                alog("mouse: nvinput absolute move to %ld,%ld landed at %ld,%ld%s", x, y, pt.x, pt.y,
                     ((arg & 1) && x >= 0 && y >= 0 && x < w && y < h) ? "; SetCursorPos" : "");
                if ((arg & 1) && x >= 0 && y >= 0 && x < w && y < h) SetCursorPos(x, y);
            }
        }
        goto done;
    }
    switch (op) {
    case MOUSE_ABS: {
        int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
        mouse_event(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE, norm(x, w), norm(y, h), 0, 0);
        Sleep(20);
        if ((arg & 1) && GetCursorPos(&pt) && (pt.x != x || pt.y != y) && x >= 0 && y >= 0 && x < w && y < h) {
            alog("mouse: absolute move to %ld,%ld landed at %ld,%ld; SetCursorPos", x, y, pt.x, pt.y);
            SetCursorPos(x, y);
        }
        break;
    }
    case MOUSE_REL:
        mouse_event(MOUSEEVENTF_MOVE, (DWORD)x, (DWORD)y, 0, 0);
        break;
    case MOUSE_DOWN:
        mouse_event(down[arg], 0, 0, 0, 0);
        g_buttons |= down[arg];
        break;
    case MOUSE_UP:
        mouse_event(down[arg] << 1, 0, 0, 0, 0);
        g_buttons &= ~down[arg];
        break;
    case MOUSE_CLICK:
        mouse_event(down[arg], 0, 0, 0, 0);
        Sleep(40);
        mouse_event(down[arg] << 1, 0, 0, 0, 0);
        break;
    case MOUSE_WHEEL:
        mouse_event(MOUSEEVENTF_WHEEL, 0, 0, arg, 0);
        break;
    default:
        return fail(s, NVA_EARG, "mouse: op %lu", op);
    }
done:
    Sleep(10);
    if (!GetCursorPos(&pt)) pt.x = pt.y = -1;
    wr32(out, (DWORD)pt.x);
    wr32(out + 4, (DWORD)pt.y);
    wr32(out + 8, path);
    return reply(s, NVA_OK, out, (rawop & MOUSE_REPORT) ? 12 : 8);
}

/* INPUT: nvinput.vxd's state, and loading / unloading it by hand */
static int cmd_input(SOCKET s, struct rd *r)
{
    DWORD op = rd_u32(r);
    if (r->bad) return fail(s, NVA_EPROTO, "input: short request");
    if (op > INPUT_UNLOAD) return fail(s, NVA_EARG, "input: op %lu", op);
    alog("input: %s", op == INPUT_LOAD ? "load" : op == INPUT_UNLOAD ? "unload" : "status");
    if (op == INPUT_LOAD) {
        g_nvi_failed = 0;
        if (!nvi_open()) return fail(s, NVA_EFAIL, "input: nvinput.vxd %s: %s", g_nvi_path[0] ? g_nvi_path : "not found",
                                     errtext(g_nvi_err));
    } else if (op == INPUT_UNLOAD) {
        nvi_close("INPUT unload");
    }
    if (g_nvi != INVALID_HANDLE_VALUE) nvi_pull_log();
    tb_reset();
    tb_add("default path: %s\n", cfg.vxdinput ? "nvinput.vxd (/vxdinput)" : "keybd_event/mouse_event");
    if (g_nvi != INVALID_HANDLE_VALUE) {
        DWORD got = 0;
        DeviceIoControl(g_nvi, NVINPUT_IOCTL_INFO, NULL, 0, &g_nvi_info, sizeof g_nvi_info, &got, NULL);
        tb_add("nvinput.vxd: loaded from %s\n", g_nvi_path);
        tb_add("services: keys %s, mouse relative %s, absolute %s\n", (g_nvi_info.flags & NVINPUT_HAVE_KEYS) ? "yes" : "no",
               (g_nvi_info.flags & NVINPUT_HAVE_MOUSE) ? "yes" : "no", (g_nvi_info.flags & NVINPUT_HAVE_ABS) ? "yes" : "no");
        tb_add("VKD version %08lX, %lu services; VMD version %08lX, %lu services\n", g_nvi_info.vkd_version,
               g_nvi_info.vkd_services, g_nvi_info.vmd_version, g_nvi_info.vmd_services);
        tb_add("calls %lu, log bytes lost %lu, sys VM %08lX%s\n", g_nvi_info.calls, g_nvi_info.log_lost, g_nvi_info.sys_vm,
               (g_nvi_info.flags & NVINPUT_HAVE_DEBUGCON) ? ", lines also on port 0xE9" : "");
        tb_add("unused for %lu s (unloaded after %lu s%s)\n", (GetTickCount() - g_nvi_used) / 1000, NVI_IDLE_MS / 1000,
               g_nvi_mouse ? "; not now: mouse packets went through" : "");
    } else {
        char p[MAX_PATH];
        tb_add("nvinput.vxd: not loaded; file %s\n", nvi_find(p) ? p : "not found (agent's directory, C:\\NVAGENT)");
        if (g_nvi_err) tb_add("last load: %s\n", errtext(g_nvi_err));
    }
    return tb_reply(s);
}

#ifndef SM_XVIRTUALSCREEN
#define SM_XVIRTUALSCREEN 76
#define SM_YVIRTUALSCREEN 77
#define SM_CXVIRTUALSCREEN 78
#define SM_CYVIRTUALSCREEN 79
#define SM_CMONITORS 80
#endif

/* w, h, bpp, refresh (0 when the driver does not say), virtual desktop
 * x, y, w, h, monitors, cursor x, y */
static int cmd_screen(SOCKET s)
{
    BYTE out[44];
    HDC dc = GetDC(NULL);
    POINT pt;
    int v[11], i;
    v[0] = GetSystemMetrics(SM_CXSCREEN);
    v[1] = GetSystemMetrics(SM_CYSCREEN);
    v[2] = dc ? GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES) : 0;
    v[3] = dc ? GetDeviceCaps(dc, VREFRESH) : 0;
    if (dc) ReleaseDC(NULL, dc);
    v[4] = GetSystemMetrics(SM_XVIRTUALSCREEN);
    v[5] = GetSystemMetrics(SM_YVIRTUALSCREEN);
    v[6] = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    v[7] = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    v[8] = GetSystemMetrics(SM_CMONITORS);
    if (!GetCursorPos(&pt)) pt.x = pt.y = -1;
    v[9] = pt.x;
    v[10] = pt.y;
    for (i = 0; i < 11; i++) wr32(out + 4 * i, (DWORD)v[i]);
    return reply(s, NVA_OK, out, sizeof out);
}

/* the primary desktop through GDI as a 24-bpp bottom-up BMP. Sees what
 * GDI sees: not an exclusive full-screen DirectDraw/Direct3D surface. */
static int cmd_shot(SOCKET s)
{
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    DWORD stride, img;
    BITMAPINFO bi;
    BYTE hdr[54];
    void *bits = NULL;
    HDC sdc, mdc;
    HBITMAP bm, oldbm;
    int r;
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) return fail(s, NVA_EFAIL, "shot: screen %dx%d", w, h);
    stride = ((DWORD)w * 3 + 3) & ~3u;
    img = stride * (DWORD)h;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    bi.bmiHeader.biCompression = BI_RGB;
    sdc = GetDC(NULL);
    if (!sdc) return fail(s, NVA_EFAIL, "shot: no screen DC");
    mdc = CreateCompatibleDC(sdc);
    bm = mdc ? CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
    if (!bm || !bits) {
        DWORD e = GetLastError();
        if (mdc) DeleteDC(mdc);
        ReleaseDC(NULL, sdc);
        return fail(s, NVA_EFAIL, "shot: no %dx%d DIB section: %s", w, h, errtext(e));
    }
    oldbm = (HBITMAP)SelectObject(mdc, bm);
    r = BitBlt(mdc, 0, 0, w, h, sdc, 0, 0, SRCCOPY);
    GdiFlush();
    SelectObject(mdc, oldbm);
    DeleteDC(mdc);
    ReleaseDC(NULL, sdc);
    if (!r) {
        DWORD e = GetLastError();
        DeleteObject(bm);
        return fail(s, NVA_EFAIL, "shot: BitBlt from the screen failed: %s", errtext(e));
    }
    memset(hdr, 0, sizeof hdr);
    hdr[0] = 'B';
    hdr[1] = 'M';
    wr32(hdr + 2, 54 + img);
    wr32(hdr + 10, 54);
    wr32(hdr + 14, 40);
    wr32(hdr + 18, (DWORD)w);
    wr32(hdr + 22, (DWORD)h);
    wr16(hdr + 26, 1);
    wr16(hdr + 28, 24);
    wr32(hdr + 34, img);
    wr32(hdr + 38, 2835);
    wr32(hdr + 42, 2835);
    alog("shot %dx%d", w, h);
    r = (reply_hdr(s, NVA_OK, 54 + img) || send_all(s, hdr, 54) || send_all(s, bits, img)) ? -1 : 0;
    DeleteObject(bm);
    return r;
}

struct winfind {
    const char *title;
    HWND found;
};

static BOOL CALLBACK win_list_cb(HWND w, LPARAM lp)
{
    char title[256], cls[128];
    RECT rc;
    DWORD pid = 0;
    (void)lp;
    if (!IsWindowVisible(w)) return TRUE;
    title[0] = cls[0] = 0;
    GetWindowTextA(w, title, sizeof title);
    GetClassNameA(w, cls, sizeof cls);
    GetWindowThreadProcessId(w, &pid);
    if (!GetWindowRect(w, &rc)) rc.left = rc.top = rc.right = rc.bottom = 0;
    tb_add("%c\t0x%08lX\t0x%08lX\t%ld,%ld,%ld,%ld\t%s\t%s\n", w == GetForegroundWindow() ? '*' : '-',
           (DWORD)(UINT_PTR)w, pid, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, cls, title);
    return TRUE;
}

static BOOL CALLBACK win_find_cb(HWND w, LPARAM lp)
{
    struct winfind *f = (struct winfind *)lp;
    char title[256];
    if (!IsWindowVisible(w)) return TRUE;
    title[0] = 0;
    GetWindowTextA(w, title, sizeof title);
    if (title[0] && contains_i(title, f->title)) {
        f->found = w;
        return FALSE;
    }
    return TRUE;
}

static int cmd_winlist(SOCKET s)
{
    tb_reset();
    EnumWindows(win_list_cb, 0);
    return tb_reply(s);
}

/* brings a window to the foreground: a process without the foreground may
 * not take it on Win98 (the taskbar button flashes instead), so attach to
 * the foreground thread's input first */
static int cmd_focus(SOCKET s, struct rd *r)
{
    struct winfind f;
    BYTE out[8];
    f.found = (HWND)(UINT_PTR)rd_u32(r);
    if (r->bad) return fail(s, NVA_EPROTO, "focus: short request");
    f.title = rd_str(r);
    if (!f.found) {
        if (!*f.title) return fail(s, NVA_EARG, "focus: no window named");
        EnumWindows(win_find_cb, (LPARAM)&f);
        if (!f.found) return fail(s, NVA_EFAIL, "focus: no visible window titled *%.200s*", f.title);
    } else if (!IsWindow(f.found)) {
        return fail(s, NVA_EFAIL, "focus: no window %08lX", (DWORD)(UINT_PTR)f.found);
    }
    alog("focus %08lX", (DWORD)(UINT_PTR)f.found);
    wr32(out, (DWORD)(UINT_PTR)f.found);
    wr32(out + 4, (DWORD)focus_window(f.found));
    return reply(s, NVA_OK, out, 8);
}

/* 1 when w is the foreground window afterwards */
static int focus_window(HWND w)
{
    HWND fg;
    DWORD fgt, me = GetCurrentThreadId();
    int attached = 0;
    if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
    fg = GetForegroundWindow();
    fgt = fg ? GetWindowThreadProcessId(fg, NULL) : 0;
    if (fgt && fgt != me) attached = AttachThreadInput(me, fgt, TRUE);
    SetForegroundWindow(w);
    BringWindowToTop(w);
    if (attached) AttachThreadInput(me, fgt, FALSE);
    Sleep(50);
    return GetForegroundWindow() == w;
}

/* ------------------------------------------------------------ after the reply */
enum { AFTER_NONE, AFTER_POWER, AFTER_QUIT, AFTER_UPDATE };
static int g_after;
static UINT g_power_flags;
static char g_update[MAX_PATH];

static int cmd_power(SOCKET s, struct rd *r)
{
    static const UINT modes[4] = { EWX_LOGOFF, EWX_SHUTDOWN, EWX_REBOOT, EWX_SHUTDOWN | EWX_POWEROFF };
    DWORD mode = rd_u32(r), force = rd_u32(r);
    if (r->bad) return fail(s, NVA_EPROTO, "power: short request");
    if (mode > 3) return fail(s, NVA_EARG, "power: mode %lu", mode);
    g_power_flags = modes[mode] | (force ? EWX_FORCE : 0);
    g_after = AFTER_POWER;
    return reply(s, NVA_OK, NULL, 0);
}

static int cmd_update(SOCKET s, struct rd *r)
{
    const char *p = rd_str(r);
    DWORD a;
    if (!path_ok(p)) return fail(s, NVA_EARG, "update: bad path");
    a = GetFileAttributesA(p);
    if (a == 0xFFFFFFFFu || (a & FILE_ATTRIBUTE_DIRECTORY))
        return fail(s, NVA_EFAIL, "update: no file %s", p);
    if (!lstrcmpiA(p, g_self)) return fail(s, NVA_EARG, "update: %s is the running agent", p);
    copy_str(g_update, p, MAX_PATH);
    g_after = AFTER_UPDATE;
    return reply(s, NVA_OK, NULL, 0);
}

static int cmd_ping(SOCKET s)
{
    OSVERSIONINFOA v;
    char host[MAX_COMPUTERNAME_LENGTH + 1], m[512];
    DWORD hn = sizeof host;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    GetVersionExA(&v);
    if (!GetComputerNameA(host, &hn)) lstrcpyA(host, "?");
    wsprintfA(m, "nvagent %s proto %d; Windows %lu.%lu.%lu %s; host %s; up %lu s; exe %s; input %s, nvinput %s",
              NVA_VERSION, NVA_PROTO, v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber & 0xFFFF,
              v.szCSDVersion, host, GetTickCount() / 1000, g_self, cfg.vxdinput ? "vxd" : "user",
              g_nvi != INVALID_HANDLE_VALUE ? "loaded" : nvi_find(g_nvi_path) ? "not loaded" : "missing");
    return reply(s, NVA_OK, m, (DWORD)lstrlenA(m));
}

static int dispatch(SOCKET s, DWORD cmd, DWORD len)
{
    struct rd r;
    r.p = g_buf;
    r.n = len;
    r.bad = 0;
    switch (cmd) {
    case NVA_CMD_PING:    return cmd_ping(s);
    case NVA_CMD_RUN:     return cmd_run(s, &r);
    case NVA_CMD_KILL:    return cmd_kill(s, &r);
    case NVA_CMD_WAIT:    return cmd_wait(s, &r);
    case NVA_CMD_PS:      return cmd_ps(s);
    case NVA_CMD_GET:     return cmd_get(s, &r);
    case NVA_CMD_LS:      return cmd_ls(s, &r);
    case NVA_CMD_RM:      return cmd_rm(s, &r);
    case NVA_CMD_MKDIR:   return cmd_mkdir(s, &r);
    case NVA_CMD_MOVE:    return cmd_move(s, &r);
    case NVA_CMD_KEY:     return cmd_key(s, &r);
    case NVA_CMD_TYPE:    return cmd_type(s, &r);
    case NVA_CMD_INPUT:   return cmd_input(s, &r);
    case NVA_CMD_MOUSE:   return cmd_mouse(s, &r);
    case NVA_CMD_SCREEN:  return cmd_screen(s);
    case NVA_CMD_SHOT:    return cmd_shot(s);
    case NVA_CMD_WINLIST: return cmd_winlist(s);
    case NVA_CMD_FOCUS:   return cmd_focus(s, &r);
    case NVA_CMD_POWER:   return cmd_power(s, &r);
    case NVA_CMD_UPDATE:  return cmd_update(s, &r);
    case NVA_CMD_QUIT:
        g_after = AFTER_QUIT;
        return reply(s, NVA_OK, NULL, 0);
    default:
        return fail(s, NVA_ECMD, "unknown command 0x%02lX", cmd);
    }
}

/* ------------------------------------------------------------ connections */
static int key_matches(const BYTE *k, DWORD n)
{
    DWORD i, diff = n ^ g_keylen;
    for (i = 0; i < NVA_MAX_KEY; i++)
        diff |= (DWORD)((i < n ? k[i] : 0) ^ (i < g_keylen ? g_key[i] : 0));
    return diff == 0;
}

static void serve_client(SOCKET s, const char *peer)
{
    BYTE h[12], key[NVA_MAX_KEY];
    DWORD cmd, klen, len;
    int r, n = 0;
    for (;;) {
        r = wait_sock(s, 0, n ? IDLE_MS : HDR_MS);
        r = r == 1 ? recv_exact(s, h, 12, HDR_MS) : (r == 0 ? -2 : r);
        if (r) {
            if (r == -2 && !g_quit) alog("%s: idle, closing", peer);
            break;
        }
        if (rd32(h) != NVA_MAGIC_REQ) {
            alog("%s: not an nvagent request (%02X %02X %02X %02X)", peer, h[0], h[1], h[2], h[3]);
            fail(s, NVA_EPROTO, "bad magic: this is nvagent protocol %d", NVA_PROTO);
            break;
        }
        cmd = rd16(h + 4);
        klen = rd16(h + 6);
        len = rd32(h + 8);
        if (klen > NVA_MAX_KEY) {
            fail(s, NVA_EPROTO, "key longer than %d bytes", NVA_MAX_KEY);
            break;
        }
        if (recv_exact(s, key, klen, HDR_MS)) break;
        if (!key_matches(key, klen)) {
            alog("%s: wrong key, closing", peer);
            Sleep(2000);                       /* slows down guessing */
            fail(s, NVA_EAUTH, "wrong key");
            break;
        }
        n++;
        if (cmd == NVA_CMD_PUT) {
            r = cmd_put(s, len);
        } else if (len > NVA_MAX_REQ) {
            fail(s, NVA_EPROTO, "request of %lu bytes (at most %lu)", len, NVA_MAX_REQ);
            break;
        } else {
            if (recv_exact(s, g_buf, len, IO_MS)) break;
            g_buf[len] = 0;
            r = dispatch(s, cmd, len);
        }
        if (r < 0 || g_after || g_quit) break;
    }
    release_held();
}

static SOCKET make_listener(void)
{
    struct sockaddr_in a;
    SOCKET ls;
    char ip[20];
    int tries = 0;
    for (;;) {
        ls = ws.socket(AF_INET, SOCK_STREAM, 0);
        if (ls != INVALID_SOCKET) {
            memset(&a, 0, sizeof a);
            a.sin_family = AF_INET;
            a.sin_port = swap16(cfg.port);
            a.sin_addr.s_addr = cfg.bind_ip;
            if (ws.bind(ls, (struct sockaddr *)&a, sizeof a) == 0 && ws.listen(ls, 2) == 0) {
                fmt_ip(ip, cfg.bind_ip);
                alog("listening on %s:%u", ip, cfg.port);
                return ls;
            }
            ws.closesocket(ls);
        }
        /* TCP/IP may not be up yet when RunServices starts us */
        if (tries++ % 30 == 0) alog("cannot listen on port %u (winsock error %d); retrying every 2 s",
                                    cfg.port, ws.WSAGetLastError());
        if (WaitForSingleObject(g_quit_ev, 2000) == WAIT_OBJECT_0) {
            g_quit = 1;
            return INVALID_SOCKET;
        }
    }
}

static int peer_allowed(DWORD ip)
{
    int i;
    if (!cfg.nallow) return 1;
    for (i = 0; i < cfg.nallow; i++)
        if (cfg.allow[i] == ip) return 1;
    return 0;
}

static int spawn(const char *exe, const char *args)
{
    static char line[MAX_PATH * 3 + 600];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    if (lstrlenA(exe) + lstrlenA(args) + 4 >= (int)sizeof line) return 0;
    lstrcpyA(line, "\"");                 /* not wsprintfA: it stops at 1024 characters */
    lstrcatA(line, exe);
    lstrcatA(line, "\" ");
    lstrcatA(line, args);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessA(exe, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        alog("starting %s failed: %s", line, errtext(GetLastError()));
        return 0;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    alog("started %s", line);
    return 1;
}

static void do_after(void)
{
    char args[MAX_PATH + 600];
    switch (g_after) {
    case AFTER_POWER:
        alog("ExitWindowsEx(%x)", g_power_flags);
        if (!ExitWindowsEx(g_power_flags, 0)) alog("  failed: %s", errtext(GetLastError()));
        break;
    case AFTER_QUIT:
        alog("quit requested by the client");
        g_quit = 1;
        break;
    case AFTER_UPDATE:
        /* the new copy waits for our mutex, overwrites us and starts us again */
        lstrcpyA(args, "/replace \"");
        lstrcatA(args, g_self);
        lstrcatA(args, "\" ");
        lstrcatA(args, g_opts);
        if (spawn(g_update, args)) {
            alog("update: handing over to %s", g_update);
            g_quit = 1;
        }
        break;
    }
    g_after = AFTER_NONE;
}

static void serve(void)
{
    while (!g_quit) {
        SOCKET ls = make_listener(), c;
        int errors = 0;
        if (ls == INVALID_SOCKET) return;
        while (!g_quit) {
            struct sockaddr_in pa;
            int plen = sizeof pa, one = 1, r;
            char peer[24];
            r = wait_sock(ls, 0, 60000u);
            if (r == -2) break;
            if (g_nvi != INVALID_HANDLE_VALUE && !g_nvi_mouse && GetTickCount() - g_nvi_used > NVI_IDLE_MS)
                nvi_close("unused for 10 minutes");
            if (r == 0) continue;
            if (r < 0 || (c = ws.accept(ls, (struct sockaddr *)&pa, &plen)) == INVALID_SOCKET) {
                alog("accept failed (winsock error %d)", ws.WSAGetLastError());
                if (++errors > 10) break;       /* make a new listener */
                Sleep(500);
                continue;
            }
            errors = 0;
            if (g_restarts > 0) g_restarts = 0;     /* past start-up: not a crash loop */
            fmt_ip(peer, pa.sin_addr.s_addr);
            if (!peer_allowed(pa.sin_addr.s_addr)) {
                alog("%s: not in /allow, refused", peer);
                ws.closesocket(c);
                continue;
            }
            alog("%s: connected", peer);
            g_nvi_failed = 0;                   /* a failed nvinput load is tried again */
            ws.setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
            serve_client(c, peer);
            ws.shutdown(c, 1);
            ws.closesocket(c);
            alog("%s: disconnected", peer);
            if (g_after) {
                if (g_after == AFTER_UPDATE || g_after == AFTER_QUIT) {
                    ws.closesocket(ls);       /* free the port for the next agent */
                    ls = INVALID_SOCKET;
                }
                do_after();
                if (ls == INVALID_SOCKET) break;
            }
        }
        if (ls != INVALID_SOCKET) ws.closesocket(ls);
    }
}

/* ------------------------------------------------------------ start up */
static LONG WINAPI crash_filter(EXCEPTION_POINTERS *e)
{
    char args[600];
    release_held();
    alog("CRASH: exception %08lX at %08lX", e->ExceptionRecord->ExceptionCode,
         (DWORD)(UINT_PTR)e->ExceptionRecord->ExceptionAddress);
    if (g_restarts < 5) {
        wsprintfA(args, "/restarted %d %s", g_restarts < 0 ? 1 : g_restarts + 1, g_opts);
        spawn(g_self, args);
    } else {
        alog("crashed %d times in a row; not restarting", g_restarts);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

static int read_key(void)
{
    HANDLE f = CreateFileA(cfg.keyfile, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    char b[256];
    DWORD n = 0, i = 0;
    if (f == INVALID_HANDLE_VALUE) return 0;
    if (!ReadFile(f, b, sizeof b, &n, NULL)) n = 0;
    CloseHandle(f);
    while (n && is_space(b[n - 1])) n--;
    while (i < n && is_space(b[i])) i++;
    n -= i;
    if (n < NVA_MIN_KEY || n > NVA_MAX_KEY) return 0;
    memcpy(g_key, b + i, n);
    g_keylen = n;
    return 1;
}

/* split in place; quotes group words */
static int split(char *p, char **argv, int max)
{
    int argc = 0;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || argc == max) break;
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

static int is_opt(const char *a, const char *name)
{
    return (a[0] == '/' || a[0] == '-') && !lstrcmpiA(a + 1, name);
}

/* 0 when the options no longer fit (they must survive a restart whole) */
static int opt_add(const char *fmt, const char *v)
{
    char b[MAX_PATH + 32];
    if (lstrlenA(v) >= MAX_PATH) return 0;
    wsprintfA(b, fmt, v);
    if (lstrlenA(g_opts) + lstrlenA(b) + 1 >= (int)sizeof g_opts) return 0;
    lstrcatA(g_opts, b);
    return 1;
}

enum { MODE_RUN, MODE_INSTALL, MODE_UNINSTALL, MODE_STOP };

/* returns the mode, or -1 with a message box on a bad option */
static int parse_args(void)
{
    static char line[2048];
    char *argv[40], msg[600];
    int argc, i, mode = MODE_RUN;
    DWORD v;
    copy_str(line, GetCommandLineA(), sizeof line);
    argc = split(line, argv, 40);
    cfg.port = NVA_PORT;
    copy_str(cfg.keyfile, "C:\\NVAGENT.KEY", MAX_PATH);
    copy_str(cfg.logfile, "C:\\NVAGENT.LOG", MAX_PATH);
    for (i = 1; i < argc; i++) {
        const char *a = argv[i], *val = i + 1 < argc ? argv[i + 1] : NULL;
        if (is_opt(a, "install")) mode = MODE_INSTALL;
        else if (is_opt(a, "uninstall")) mode = MODE_UNINSTALL;
        else if (is_opt(a, "stop")) mode = MODE_STOP;
        else if (is_opt(a, "quiet")) cfg.quiet = 1;
        else if (is_opt(a, "vxdinput")) {
            cfg.vxdinput = 1;
            if (!opt_add("%s", "/vxdinput ")) goto bad;
        }
        else if (is_opt(a, "port") && val) {
            for (v = 0; *val >= '0' && *val <= '9' && v < 70000; val++) v = v * 10 + (DWORD)(*val - '0');
            if (*val || v < 1 || v > 65535) goto bad;
            cfg.port = (WORD)v;
            if (!opt_add("/port %s ", argv[++i])) goto bad;
        } else if (is_opt(a, "bind") && val) {
            if (!parse_ip(val, &cfg.bind_ip)) goto bad;
            if (!opt_add("/bind %s ", argv[++i])) goto bad;
        } else if (is_opt(a, "allow") && val) {
            if (cfg.nallow == 8 || !parse_ip(val, &cfg.allow[cfg.nallow])) goto bad;
            cfg.nallow++;
            if (!opt_add("/allow %s ", argv[++i])) goto bad;
        } else if (is_opt(a, "key") && val && lstrlenA(val) < MAX_PATH) {
            copy_str(cfg.keyfile, val, MAX_PATH);
            if (!opt_add("/key \"%s\" ", argv[++i])) goto bad;
        } else if (is_opt(a, "log") && val && lstrlenA(val) < MAX_PATH) {
            copy_str(cfg.logfile, val, MAX_PATH);
            if (!opt_add("/log \"%s\" ", argv[++i])) goto bad;
        } else if (is_opt(a, "replace") && val && lstrlenA(val) < MAX_PATH) {
            copy_str(g_replace, argv[++i], MAX_PATH);
        } else if (is_opt(a, "restarted") && val) {
            g_restarts = 0;
            for (; *val >= '0' && *val <= '9' && g_restarts < 100; val++) g_restarts = g_restarts * 10 + (*val - '0');
            i++;
        } else {
            goto bad;
        }
        continue;
    bad:
        wsprintfA(msg, "nvagent: bad option (or options too long) %.100s\n\nnvagent [/port N] [/bind IP] [/allow IP]... [/key FILE] [/log FILE] [/vxdinput]\n"
                  "nvagent /install [options] [/quiet]\nnvagent /uninstall [/quiet]\nnvagent /stop", a);
        say(msg, MB_ICONSTOP);
        return -1;
    }
    return mode;
}

#define RUN_KEY     "Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUNSVC_KEY  "Software\\Microsoft\\Windows\\CurrentVersion\\RunServices"
#define QUIT_EVENT  "nvagent.quit"
#define RUN_MUTEX   "nvagent.running"

/* asks a running agent to stop; 1 when one was running and has stopped */
static int stop_running(void)
{
    HANDLE ev = OpenEventA(EVENT_MODIFY_STATE, FALSE, QUIT_EVENT), m;
    DWORD w;
    if (!ev) return 0;
    SetEvent(ev);
    CloseHandle(ev);
    m = CreateMutexA(NULL, FALSE, RUN_MUTEX);
    if (!m) return 0;
    w = WaitForSingleObject(m, 15000);
    if (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED) ReleaseMutex(m);
    CloseHandle(m);
    return w != WAIT_TIMEOUT;
}

static void reg_remove(void)
{
    HKEY k;
    if (RegOpenKeyA(HKEY_LOCAL_MACHINE, RUNSVC_KEY, &k) == ERROR_SUCCESS) {
        RegDeleteValueA(k, "nvagent");
        RegCloseKey(k);
    }
    if (RegOpenKeyA(HKEY_LOCAL_MACHINE, RUN_KEY, &k) == ERROR_SUCCESS) {
        RegDeleteValueA(k, "nvagent");
        RegCloseKey(k);
    }
}

static int install(void)
{
    char dir[MAX_PATH], dest[MAX_PATH], cmd[MAX_PATH + 1100], msg[MAX_PATH * 2 + 1400], vsrc[MAX_PATH], vdst[MAX_PATH];
    const char *vxd = "not found next to nvagent.exe or in its BENCH folder: input through keybd_event/mouse_event only";
    HKEY k;
    LONG e;
    int n, i;
    if (!read_key()) {
        wsprintfA(msg, "nvagent: %s is missing or not 8..64 characters long.\n\nCreate it first "
                  "(one line, the token the host's nvremote.py uses), then run nvagent /install again.",
                  cfg.keyfile);
        say(msg, MB_ICONSTOP);
        return 1;
    }
    GetWindowsDirectoryA(dir, MAX_PATH);
    dir[3] = 0;                                    /* "C:\" */
    lstrcatA(dir, "NVAGENT");
    wsprintfA(dest, "%s\\NVAGENT.EXE", dir);
    if (stop_running()) alog("install: stopped the running agent");
    if (lstrcmpiA(dest, g_self)) {
        int i, ok = 0;
        CreateDirectoryA(dir, NULL);
        /* a stopped agent's exe stays locked until its process is gone */
        for (i = 0; i < 20 && !(ok = CopyFileA(g_self, dest, FALSE)); i++) Sleep(250);
        if (!ok) {
            wsprintfA(msg, "nvagent: copying to %s failed: %s", dest, errtext(GetLastError()));
            say(msg, MB_ICONSTOP);
            return 1;
        }
    }
    /* nvinput.vxd (the VxD input path) goes along: from next to us, or from
     * BENCH\\ below us (the bare-metal kit: NVLEGACY\\NVAGENT.EXE and
     * NVLEGACY\\BENCH\\NVINPUT.VXD) */
    wsprintfA(vdst, "%s\\%s", dir, NVINPUT_FILE);
    for (i = 0; i < 2; i++) {
        copy_str(vsrc, g_self, MAX_PATH);
        for (n = lstrlenA(vsrc); n && vsrc[n - 1] != '\\'; n--) {}
        vsrc[n] = 0;
        if (n + lstrlenA(NVINPUT_FILE) + 6 >= MAX_PATH) break;
        if (i) lstrcatA(vsrc, "BENCH\\");
        lstrcatA(vsrc, NVINPUT_FILE);
        if (!lstrcmpiA(vsrc, vdst)) {
            if (GetFileAttributesA(vdst) != 0xFFFFFFFFu) {
                vxd = "in place";
                break;
            }
        } else if (GetFileAttributesA(vsrc) != 0xFFFFFFFFu) {
            vxd = CopyFileA(vsrc, vdst, FALSE) ? "copied" : "COPY FAILED (in use? nvagent /stop first)";
            break;
        }
    }
    alog("install: %s: %s", vdst, vxd);
    wsprintfA(cmd, "\"%s\" %s", dest, g_opts);
    e = RegCreateKeyA(HKEY_LOCAL_MACHINE, RUNSVC_KEY, &k);
    if (e == ERROR_SUCCESS) {
        e = RegSetValueExA(k, "nvagent", 0, REG_SZ, (const BYTE *)cmd, (DWORD)lstrlenA(cmd) + 1);
        RegCloseKey(k);
    }
    if (e != ERROR_SUCCESS) {
        wsprintfA(msg, "nvagent: writing HKLM\\%s failed: %s", RUNSVC_KEY, errtext((DWORD)e));
        say(msg, MB_ICONSTOP);
        return 1;
    }
    alog("install: HKLM\\%s\\nvagent = %s", RUNSVC_KEY, cmd);
    spawn(dest, g_opts);
    wsprintfA(msg, "nvagent installed as %s and started; it starts with Windows from\n"
              "HKLM\\%s.\n\nPort %u, key %s, log %s.\n%s: %s.", dest, RUNSVC_KEY, cfg.port, cfg.keyfile,
              cfg.logfile, vdst, vxd);
    say(msg, MB_ICONINFORMATION);
    return 0;
}

typedef DWORD (WINAPI *t_RegisterServiceProcess)(DWORD, DWORD);

void __stdcall start(void)
{
    char msg[1200];
    int mode;
    DWORD w;
    t_RegisterServiceProcess rsp;

    GetModuleFileNameA(NULL, g_self, MAX_PATH);
    mode = parse_args();
    if (mode < 0) ExitProcess(2);
    log_open();
    if (mode == MODE_STOP) {
        alog("/stop: %s", stop_running() ? "the agent stopped" : "no agent was running");
        ExitProcess(0);
    }
    if (mode == MODE_UNINSTALL) {
        reg_remove();
        stop_running();
        say("nvagent: removed from RunServices and Run, and stopped. Delete C:\\NVAGENT, "
            "C:\\NVAGENT.KEY and C:\\NVAGENT.LOG by hand if you want them gone.", MB_ICONINFORMATION);
        ExitProcess(0);
    }
    if (mode == MODE_INSTALL) ExitProcess((UINT)install());

    alog("nvagent %s starting: %s %s", NVA_VERSION, g_self, g_opts);
    if (!read_key()) {
        wsprintfA(msg, "nvagent: %s is missing or not 8..64 characters long; refusing to start.", cfg.keyfile);
        say(msg, MB_ICONSTOP);
        ExitProcess(1);
    }
    g_mutex = CreateMutexA(NULL, FALSE, RUN_MUTEX);
    w = g_mutex ? WaitForSingleObject(g_mutex, (g_replace[0] || g_restarts >= 0) ? 20000 : 0) : WAIT_FAILED;
    if (w != WAIT_OBJECT_0 && w != WAIT_ABANDONED) {
        alog("another nvagent is running; exiting");
        ExitProcess(0);
    }
    if (g_replace[0]) {
        int i, ok = 0;
        for (i = 0; i < 40 && !(ok = CopyFileA(g_self, g_replace, FALSE)); i++) Sleep(500);
        if (ok) {
            alog("update: %s copied over %s", g_self, g_replace);
            ReleaseMutex(g_mutex);
            CloseHandle(g_mutex);
            wsprintfA(msg, "/restarted 0 %s", g_opts);
            if (spawn(g_replace, msg)) ExitProcess(0);
            g_mutex = CreateMutexA(NULL, FALSE, RUN_MUTEX);
            WaitForSingleObject(g_mutex, 20000);
        } else {
            alog("update: copying over %s failed: %s; running from %s", g_replace,
                 errtext(GetLastError()), g_self);
        }
    }
    g_quit_ev = CreateEventA(NULL, TRUE, FALSE, QUIT_EVENT);
    ResetEvent(g_quit_ev);
    SetUnhandledExceptionFilter(crash_filter);
    /* no "insert disk" box may block the agent (cmd_run gives children the default mode) */
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    /* Win9x: survive logoff and stay out of the Ctrl+Alt+Del list */
    rsp = (t_RegisterServiceProcess)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "RegisterServiceProcess");
    if (rsp) rsp(0, 1);
    {
        MSG m;                       /* a message queue, for AttachThreadInput (focus) */
        PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE);
    }
    if (ws_load()) {
        say("nvagent: Winsock (WSOCK32.DLL) is not usable; is TCP/IP installed? See C:\\NVAGENT.LOG.", MB_ICONSTOP);
        ExitProcess(1);
    }
    serve();
    release_held();
    nvi_close("the agent stops");
    alog("nvagent stopped");
    if (g_mutex) {
        ReleaseMutex(g_mutex);
        CloseHandle(g_mutex);
    }
    ExitProcess(0);
}
