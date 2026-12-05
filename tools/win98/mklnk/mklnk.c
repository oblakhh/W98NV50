/* SPDX-License-Identifier: MIT */
/*
 * mklnk.exe - make Windows shortcuts (.LNK) through the shell's
 * IShellLink, the way Explorer makes them: for setting up a PC's Start
 * menu from the host (rcagent puts files but cannot make a shortcut).
 *
 *   MKLNK LNK TARGET [ARGS [DIR [ICON [N]]]]
 *                     one shortcut: LNK its path (folders created),
 *                     TARGET the program, ARGS its arguments, DIR the
 *                     "Start in" folder (default: TARGET's folder), ICON
 *                     a file holding the icon, N its index ("" or "-"
 *                     for any field leaves it out)
 *   MKLNK /f LIST     one shortcut per line of the text file LIST, the
 *                     same fields separated by tabs; empty lines and
 *                     lines starting with ';' are skipped
 *
 * A target that does not exist is reported and the shortcut made anyway.
 * One line per shortcut to the console and appended to C:\MKLNK.TXT.
 * Exit 0, 1 when a shortcut failed, 2 for a usage error. CRT-free:
 * kernel32, user32 (wsprintfA) and ole32.
 */
#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>

void *memset(void *d, int c, unsigned int n);
void *memset(void *d, int c, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    while (n--) *p++ = (BYTE)c;
    return d;
}

static HANDLE con, logf;
static DWORD made, failed;

static void out(const char *fmt, ...)
{
    char buf[1100 + 3];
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

/* every folder above path, created from the top */
static void make_parents(const char *path)
{
    char d[MAX_PATH];
    int i;
    lstrcpynA(d, path, MAX_PATH);
    for (i = 3; d[i]; i++) {
        if (d[i] == '\\') {
            d[i] = 0;
            CreateDirectoryA(d, NULL);
            d[i] = '\\';
        }
    }
}

static int atoi10(const char *s)
{
    int v = 0, neg = 0;
    if (*s == '-') { neg = 1; s++; }
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

static int given(const char *s) { return s && s[0] && !(s[0] == '-' && !s[1]); }

static void make(const char *lnk, const char *target, const char *args, const char *dir,
                 const char *icon, const char *index)
{
    IShellLinkA *sl = NULL;
    IPersistFile *pf = NULL;
    WCHAR wlnk[MAX_PATH];
    char wd[MAX_PATH];
    HRESULT hr;
    int i, cut = -1;

    if (GetFileAttributesA(target) == 0xFFFFFFFFu) out("mklnk: note: %s does not exist", target);
    hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkA, (void **)&sl);
    if (FAILED(hr)) { out("mklnk: %s: CoCreateInstance %08lx", lnk, (unsigned long)hr); failed++; return; }
    IShellLinkA_SetPath(sl, target);
    if (given(args)) IShellLinkA_SetArguments(sl, args);
    if (given(dir)) {
        lstrcpynA(wd, dir, MAX_PATH);
    } else {
        lstrcpynA(wd, target, MAX_PATH);
        for (i = 0; wd[i]; i++) if (wd[i] == '\\') cut = i;
        if (cut > 2) wd[cut] = 0; else if (cut == 2) wd[3] = 0;
    }
    IShellLinkA_SetWorkingDirectory(sl, wd);
    if (given(icon)) IShellLinkA_SetIconLocation(sl, icon, given(index) ? atoi10(index) : 0);
    hr = IShellLinkA_QueryInterface(sl, &IID_IPersistFile, (void **)&pf);
    if (SUCCEEDED(hr)) {
        make_parents(lnk);
        MultiByteToWideChar(CP_ACP, 0, lnk, -1, wlnk, MAX_PATH);
        hr = IPersistFile_Save(pf, wlnk, TRUE);
        IPersistFile_Release(pf);
    }
    IShellLinkA_Release(sl);
    if (FAILED(hr)) { out("mklnk: %s: save %08lx", lnk, (unsigned long)hr); failed++; return; }
    out("%s -> %s %s (in %s)", lnk, target, given(args) ? args : "", wd);
    made++;
}

/* Split s in place at c (or, for c == ' ', at blanks with quotes grouping);
 * at most max fields, the rest empty. Returns the count. */
static int split(char *p, char c, char **f, int max)
{
    int n = 0;
    while (n < max) f[n++] = (char *)"";
    n = 0;
    if (c != ' ') {
        while (n < max) {
            f[n++] = p;
            while (*p && *p != c) p++;
            if (!*p) break;
            *p++ = 0;
        }
        return n;
    }
    while (*p && n < max) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '"') {
            f[n++] = ++p;
            while (*p && *p != '"') p++;
        } else {
            f[n++] = p;
            while (*p && *p != ' ' && *p != '\t') p++;
        }
        if (*p) *p++ = 0;
    }
    return n;
}

static void from_list(const char *name)
{
    static char buf[65536];
    char *f[6], *p, *line;
    DWORD got = 0;
    HANDLE h = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { out("mklnk: %s: error %lu", name, GetLastError()); failed++; return; }
    ReadFile(h, buf, sizeof buf - 1, &got, NULL);
    CloseHandle(h);
    buf[got] = 0;
    for (p = buf; *p; ) {
        line = p;
        while (*p && *p != '\n') p++;
        if (*p) *p++ = 0;
        if (p - line >= 2 && p[-2] == '\r') p[-2] = 0;
        if (!line[0] || line[0] == ';' || line[0] == '\r') continue;
        if (split(line, '\t', f, 6) < 2) { out("mklnk: %s: a line without a target: %s", name, line); failed++; continue; }
        make(f[0], f[1], f[2], f[3], f[4], f[5]);
    }
}

void __stdcall start(void)
{
    static char line[2048];
    char *a[8];
    int n;

    con = GetStdHandle(STD_OUTPUT_HANDLE);
    logf = CreateFileA("C:\\MKLNK.TXT", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (logf != INVALID_HANDLE_VALUE) SetFilePointer(logf, 0, NULL, FILE_END);
    lstrcpynA(line, GetCommandLineA(), sizeof line);
    n = split(line, ' ', a, 8);
    if (n < 3) {
        out("usage: MKLNK LNK TARGET [ARGS [DIR [ICON [N]]]]  or  MKLNK /f LIST (tab-separated fields)");
        ExitProcess(2);
    }
    if (FAILED(CoInitialize(NULL))) { out("mklnk: CoInitialize failed"); ExitProcess(1); }
    if (!lstrcmpiA(a[1], "/f")) from_list(a[2]);
    else make(a[1], a[2], a[3], a[4], a[5], a[6]);
    CoUninitialize();
    out("mklnk: %lu made, %lu failed", made, failed);
    if (logf != INVALID_HANDLE_VALUE) CloseHandle(logf);
    ExitProcess(failed ? 1 : 0);
}
