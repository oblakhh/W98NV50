/* SPDX-License-Identifier: MIT */
/*
 * dfree.exe - free and total space of drives, for checking a PC's disk
 * from the host without a DOS box (rcagent has no such verb).
 *
 *   DFREE [D:\ ...]   each drive given (default C:\): free and total MB
 *
 * One line per drive to the console and appended to C:\DFREE.TXT.
 * GetDiskFreeSpaceExA (Windows 95 OSR2 and later), so FAT32 drives over
 * 2 GB report their real size. Exit 0, 1 when a drive failed. CRT-free:
 * kernel32 and user32 (wsprintfA).
 */
#include <windows.h>

static HANDLE con, logf;

static void out(const char *fmt, ...)
{
    char buf[400 + 3];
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
    if (logf != INVALID_HANDLE_VALUE) WriteFile(logf, buf, (DWORD)n, &w, NULL);
}

static DWORD mb(ULARGE_INTEGER v) { return (DWORD)(v.QuadPart >> 20); }

static int one(const char *root)
{
    ULARGE_INTEGER avail, total, freeb;
    if (!GetDiskFreeSpaceExA(root, &avail, &total, &freeb)) {
        out("dfree: %s: error %lu", root, GetLastError());
        return 1;
    }
    out("%s free %lu MB of %lu MB", root, mb(avail), mb(total));
    return 0;
}

void __stdcall start(void)
{
    static char line[512];
    char *p, *q;
    int fail = 0, any = 0;

    con = GetStdHandle(STD_OUTPUT_HANDLE);
    logf = CreateFileA("C:\\DFREE.TXT", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (logf != INVALID_HANDLE_VALUE) SetFilePointer(logf, 0, NULL, FILE_END);
    lstrcpynA(line, GetCommandLineA(), sizeof line);
    p = line;
    if (*p == '"') { for (p++; *p && *p != '"'; p++) ; if (*p) p++; }
    else while (*p && *p != ' ') p++;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        q = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (*p) *p++ = 0;
        fail |= one(q);
        any = 1;
    }
    if (!any) fail = one("C:\\");
    if (logf != INVALID_HANDLE_VALUE) CloseHandle(logf);
    ExitProcess(fail);
}
