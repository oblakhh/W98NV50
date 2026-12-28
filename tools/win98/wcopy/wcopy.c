/* SPDX-License-Identifier: MIT */
/*
 * wcopy.exe - copy a file or a directory tree with CopyFileA, a Win32
 * program: for copies inside the guest (a CD to a hard disk) without
 * XCOPY, which on Windows 98 is a DOS stub (XCOPY32.EXE too) and opens a
 * DOS box, and in the VM a DOS box can hit its video BIOS fault
 * (docs/environment.md 5.7). rcagent's PUT reopens the file for every chunk,
 * which on FAT32 slows down with the file's size; this copies in one go.
 *
 *   WCOPY SRC DST     SRC a file: copied to DST (a file name, or an
 *                     existing directory to copy into); SRC a directory:
 *                     its tree copied into DST (created), files that exist
 *                     in DST with the same size are skipped
 *
 * One line per file copied, a summary line; to the console and appended to
 * C:\WCOPY.TXT. Exit 0, 1 when a copy failed, 2 for a usage error.
 * CRT-free like regpeek: kernel32 and user32 only.
 */
#include <windows.h>

void *memset(void *d, int c, unsigned int n);
void *memset(void *d, int c, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    while (n--) *p++ = (BYTE)c;
    return d;
}

static HANDLE con, logf;
static DWORD copied, skipped, failed;

static void out(const char *fmt, ...)
{
    char buf[700 + 3];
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

/* a + "\" + b into d (MAX_PATH); FALSE when it does not fit */
static BOOL join(char *d, const char *a, const char *b)
{
    int la = lstrlenA(a), lb = lstrlenA(b);
    if (la + 1 + lb >= MAX_PATH) return FALSE;
    lstrcpyA(d, a);
    if (la && a[la - 1] != '\\') lstrcatA(d, "\\");
    lstrcatA(d, b);
    return TRUE;
}

static void copy_file(const char *src, const char *dst, DWORD size)
{
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(dst, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        FindClose(h);
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.nFileSizeLow == size && !fd.nFileSizeHigh) {
            skipped++;
            return;
        }
        SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);
    }
    if (!CopyFileA(src, dst, FALSE)) {
        out("wcopy: %s -> %s: error %lu", src, dst, GetLastError());
        failed++;
        return;
    }
    SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);  /* a CD's read-only flag stays behind */
    out("%s: %lu bytes", dst, size);
    copied++;
}

static void copy_tree(const char *src, const char *dst)
{
    char pat[MAX_PATH], s[MAX_PATH], d[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    CreateDirectoryA(dst, NULL);                  /* fails when it exists: fine */
    if (!join(pat, src, "*.*")) return;
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!lstrcmpA(fd.cFileName, ".") || !lstrcmpA(fd.cFileName, "..")) continue;
        if (!join(s, src, fd.cFileName) || !join(d, dst, fd.cFileName)) {
            out("wcopy: %s\\%s: path too long", src, fd.cFileName);
            failed++;
            continue;
        }
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) copy_tree(s, d);
        else copy_file(s, d, fd.nFileSizeLow);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

/* the next argument of a command line, quotes removed, into a (MAX_PATH) */
static char *arg(char *p, char *a)
{
    int n = 0;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"') {
        for (p++; *p && *p != '"'; p++) if (n < MAX_PATH - 1) a[n++] = *p;
        if (*p) p++;
    } else {
        for (; *p && *p != ' ' && *p != '\t'; p++) if (n < MAX_PATH - 1) a[n++] = *p;
    }
    a[n] = 0;
    return p;
}

void __stdcall start(void)
{
    static char line[1024];
    char self[MAX_PATH], src[MAX_PATH], dst[MAX_PATH], d[MAX_PATH];
    char *p;
    DWORD attr, t0;

    con = GetStdHandle(STD_OUTPUT_HANDLE);
    logf = CreateFileA("C:\\WCOPY.TXT", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (logf != INVALID_HANDLE_VALUE) SetFilePointer(logf, 0, NULL, FILE_END);
    lstrcpynA(line, GetCommandLineA(), sizeof line);
    p = arg(line, self);
    p = arg(p, src);
    arg(p, dst);
    if (!src[0] || !dst[0]) {
        out("usage: WCOPY SRC DST (a file, or a directory tree; same-size files skipped)");
        ExitProcess(2);
    }
    t0 = GetTickCount();
    attr = GetFileAttributesA(src);
    if (attr == 0xFFFFFFFFu) {
        out("wcopy: %s: error %lu", src, GetLastError());
        ExitProcess(1);
    }
    if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        copy_tree(src, dst);
    } else {
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(src, &fd);
        DWORD da = GetFileAttributesA(dst);
        const char *name = src, *q;
        for (q = src; *q; q++) if (*q == '\\' || *q == ':') name = q + 1;
        if (h != INVALID_HANDLE_VALUE) FindClose(h);
        if (da != 0xFFFFFFFFu && (da & FILE_ATTRIBUTE_DIRECTORY)) {
            if (!join(d, dst, name)) ExitProcess(2);
        } else {
            lstrcpyA(d, dst);
        }
        copy_file(src, d, h != INVALID_HANDLE_VALUE ? fd.nFileSizeLow : 0);
    }
    out("wcopy: %lu copied, %lu skipped (same size), %lu failed, %lu ms", copied, skipped, failed,
        GetTickCount() - t0);
    if (logf != INVALID_HANDLE_VALUE) CloseHandle(logf);
    ExitProcess(failed ? 1 : 0);
}
