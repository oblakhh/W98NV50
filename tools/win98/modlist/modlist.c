/* SPDX-License-Identifier: MIT */
/*
 * modlist.exe - the 32-bit modules each running process has loaded, with
 * their base and size: what the addresses of a profile are
 * (tools/vm/eipsample.py, docs/history/plans/gl-perf-plan.md GP0 P8).
 *
 *   MODLIST [NAME]            every process whose executable's path holds
 *                             NAME (any case), or every process
 *
 * One line a module, "modlist: PID base-end size name", through
 * common/tlog.h (port 0xE9 in the VM: debugcon.log; the VxD's log ring on
 * a PC) and appended to C:\MODLIST.TXT. Toolhelp32 (KERNEL32 on Windows 98)
 * sees the 32-bit modules only, not 16-bit ones (GDI.EXE, USER.EXE and
 * their thunks). GUI subsystem without a window: started while a game runs
 * full screen it takes no focus and sets no mode. CRT-free like nvlog:
 * kernel32 and user32 only. Exit code 0, 1 when no process matched.
 */
#include <windows.h>
#include <tlhelp32.h>
#include "../common/tlog.h"

void *memset(void *d, int c, unsigned int n);
void *memset(void *d, int c, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    while (n--) *p++ = (BYTE)c;
    return d;
}

static HANDLE file = INVALID_HANDLE_VALUE;

static void out(const char *fmt, ...)
{
    char line[600];
    va_list ap;
    DWORD n;
    va_start(ap, fmt);
    n = (DWORD)wvsprintfA(line, fmt, ap);
    va_end(ap);
    tlog_say("modlist: ", line);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD w;
        line[n++] = '\r';
        line[n++] = '\n';
        WriteFile(file, line, n, &w, NULL);
    }
}

/* does `hay` hold `needle`, any case (ASCII) */
static int holds(const char *hay, const char *needle)
{
    int i, k;
    if (!*needle) return 1;
    for (i = 0; hay[i]; i++) {
        for (k = 0; needle[k] && hay[i + k]; k++) {
            char a = hay[i + k], b = needle[k];
            if (a >= 'a' && a <= 'z') a = (char)(a - 32);
            if (b >= 'a' && b <= 'z') b = (char)(b - 32);
            if (a != b) break;
        }
        if (!needle[k]) return 1;
    }
    return 0;
}

/* the command line's first argument after the program's name */
static const char *arg1(void)
{
    const char *s = GetCommandLineA();
    if (*s == '"') {
        s++;
        while (*s && *s != '"') s++;
        if (*s) s++;
    } else {
        while (*s && *s != ' ') s++;
    }
    while (*s == ' ') s++;
    return s;
}

void __stdcall start(void)
{
    char name[MAX_PATH];
    const char *a = arg1();
    PROCESSENTRY32 pe;
    HANDLE ps;
    int i = 0, found = 0;
    while (a[i] && a[i] != ' ' && i < MAX_PATH - 1) {
        name[i] = a[i];
        i++;
    }
    name[i] = 0;
    file = CreateFileA("C:\\MODLIST.TXT", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    if (file != INVALID_HANDLE_VALUE) SetFilePointer(file, 0, NULL, FILE_END);
    out("the modules of %s", name[0] ? name : "every process");
    if ((ps = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)) == INVALID_HANDLE_VALUE) {
        out("no process snapshot: error %lu", GetLastError());
        ExitProcess(1);
    }
    pe.dwSize = sizeof pe;
    if (Process32First(ps, &pe)) {
        do {
            MODULEENTRY32 me;
            HANDLE ms;
            if (!holds(pe.szExeFile, name)) continue;
            found++;
            out("process %lx %s", pe.th32ProcessID, pe.szExeFile);
            if ((ms = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pe.th32ProcessID)) == INVALID_HANDLE_VALUE) {
                out("  no module snapshot: error %lu", GetLastError());
                continue;
            }
            me.dwSize = sizeof me;
            if (Module32First(ms, &me)) {
                do {
                    out("%lx %08lx-%08lx %8lx %s", pe.th32ProcessID, (DWORD)me.modBaseAddr,
                        (DWORD)me.modBaseAddr + me.modBaseSize, me.modBaseSize, me.szExePath);
                    me.dwSize = sizeof me;
                } while (Module32Next(ms, &me));
            }
            CloseHandle(ms);
            pe.dwSize = sizeof pe;
        } while (Process32Next(ps, &pe));
    }
    CloseHandle(ps);
    out("done: %d process(es)", found);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    ExitProcess(found ? 0 : 1);
}
