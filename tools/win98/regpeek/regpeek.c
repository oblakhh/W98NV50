/* SPDX-License-Identifier: MIT */
/*
 * regpeek.exe - read card registers through the installed nv50core.vxd's
 * read-only REG_PEEK (api.h), from a running Windows: for looking at the
 * display engine while something else owns the screen (a full-screen DOS
 * box, a game), where no other tool can run on top.
 *
 *   REGPEEK ADDR[xN] ...      each ADDR (hex BAR0 offset, 4-byte aligned)
 *                             read once, or N times 1 ms apart with xN
 *                             (e.g. 616340x4: head 0's line counter moving)
 *
 * One line per read, "ADDR VALUE", to the console and appended to
 * C:\REGPEEK.TXT (with a time stamp line first). Exit code 0, 1 when the
 * VxD could not be opened, 2 for a usage error. Writes nothing to the card.
 * CRT-free like nvlog: kernel32 and user32 only.
 */
#include <windows.h>
#include "nv50core/api.h"

void *memset(void *d, int c, unsigned int n);
void *memset(void *d, int c, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    while (n--) *p++ = (BYTE)c;
    return d;
}

static HANDLE con, file;

static void out(const char *fmt, ...)
{
    char buf[256 + 3];
    DWORD w;
    int n;
    va_list ap;
    va_start(ap, fmt);
    n = wvsprintfA(buf, fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    buf[n++] = '\r';
    buf[n++] = '\n';
    if (con && con != INVALID_HANDLE_VALUE) WriteFile(con, buf, (DWORD)n, &w, NULL);
    if (file != INVALID_HANDLE_VALUE) WriteFile(file, buf, (DWORD)n, &w, NULL);
}

static int hexval(const char *s, DWORD *v, const char **end)
{
    DWORD x = 0;
    int n = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    for (;; s++, n++) {
        char c = *s;
        if (c >= '0' && c <= '9') x = x * 16 + (DWORD)(c - '0');
        else if (c >= 'a' && c <= 'f') x = x * 16 + (DWORD)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') x = x * 16 + (DWORD)(c - 'A' + 10);
        else break;
    }
    *v = x;
    *end = s;
    return n > 0;
}

void __stdcall start(void)
{
    static char line[1024];
    char *p, *a;
    HANDLE h;
    SYSTEMTIME st;
    int argc = 0, rc = 0;

    con = GetStdHandle(STD_OUTPUT_HANDLE);
    file = CreateFileA("C:\\REGPEEK.TXT", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) SetFilePointer(file, 0, NULL, FILE_END);
    lstrcpynA(line, GetCommandLineA(), sizeof line);
    p = line;
    if (*p == '"') {                            /* the program's own name */
        for (p++; *p && *p != '"'; p++) {}
        if (*p) p++;
    } else {
        while (*p && *p != ' ' && *p != '\t') p++;
    }
    GetLocalTime(&st);
    out("regpeek: %04u-%02u-%02u %02u:%02u:%02u.%03u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
        st.wSecond, st.wMilliseconds);
    h = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        out("regpeek: cannot open %s (error %lu)", NV50CORE_DEVICE_NAME, GetLastError());
        ExitProcess(1);
    }
    for (;;) {
        DWORD addr, count = 1, i, got;
        const char *e;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        a = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (*p) *p++ = 0;
        argc++;
        if (!hexval(a, &addr, &e) || (addr & 3u)) {
            out("regpeek: %s: not a 4-byte aligned hex address", a);
            rc = 2;
            continue;
        }
        if (*e == 'x' || *e == 'X') {
            DWORD n = 0;
            for (e++; *e >= '0' && *e <= '9'; e++) n = n * 10 + (DWORD)(*e - '0');
            count = n ? n : 1;
            if (count > 1000) count = 1000;
        }
        for (i = 0; i < count; i++) {
            struct nv50_reg_in in;
            struct nv50_reg_out o;
            in.offset = addr;
            in.value = 0;
            o.value = 0xDEADDEADu;
            if (!DeviceIoControl(h, NV50_IOCTL_REG_PEEK, &in, sizeof in, &o, sizeof o, &got, NULL)) {
                out("%06lx error %lu", addr, GetLastError());
                rc = 1;
                break;
            }
            out("%06lx %08lx", addr, o.value);
            if (i + 1 < count) Sleep(1);
        }
    }
    if (!argc) {
        out("usage: REGPEEK ADDR[xN] ... (hex BAR0 offsets; xN: N reads 1 ms apart)");
        rc = 2;
    }
    CloseHandle(h);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    ExitProcess((UINT)rc);
}
