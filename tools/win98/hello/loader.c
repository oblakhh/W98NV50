/* SPDX-License-Identifier: MIT */
/*
 * loader.c - runs the hello DLL variants on Windows 98 (docs/toolchain.md
 * "Load tests on Windows 98 SE"): LoadLibrary each, call its exports, write what
 * happened to D:\HELLO.TXT (the transfer disk, read back on the host with
 * mtools) and to the console.
 *
 * No MinGW CRT: own entry point, KERNEL32 and USER32 (wsprintfA) only, so
 * the loader itself cannot be the thing Win98 refuses.
 *
 *   hellodll.dll    the recipe hal32 will use (tools/win98/Makefile)
 *   hellotls.dll    the same plus a TLS directory without callbacks
 *   hellosub5.dll   the same with subsystem/OS version 5.0
 */
#include <windows.h>

typedef DWORD (__stdcall *fn1)(DWORD);
typedef DWORD (__stdcall *fn2)(DWORD, DWORD);
typedef DWORD (__stdcall *fnp)(DWORD *);

static HANDLE out, con;

static void say(const char *s)
{
    DWORD n;
    if (out != INVALID_HANDLE_VALUE) WriteFile(out, s, (DWORD)lstrlenA(s), &n, NULL);
    if (con != INVALID_HANDLE_VALUE) WriteFile(con, s, (DWORD)lstrlenA(s), &n, NULL);
}

static void test(const char *name)
{
    char buf[256];
    HMODULE h;
    fn1 heap;
    fn2 math;
    fnp info;
    DWORD v = 0, r;

    SetLastError(0);
    h = LoadLibraryA(name);
    if (!h) {
        wsprintfA(buf, "%s: LoadLibrary FAILED, GetLastError %lu\r\n", name, GetLastError());
        say(buf);
        return;
    }
    math = (fn2)GetProcAddress(h, "HelloMath");
    heap = (fn1)GetProcAddress(h, "HelloHeap");
    info = (fnp)GetProcAddress(h, "HelloInfo");
    wsprintfA(buf, "%s: loaded at %08lx, exports %s %s %s\r\n", name, (DWORD)h,
              math ? "HelloMath" : "-", heap ? "HelloHeap" : "-", info ? "HelloInfo" : "-");
    say(buf);
    if (math) {
        r = math(7, 3);
        wsprintfA(buf, "%s: HelloMath(7,3) = %lu\r\n", name, r);
        say(buf);
    }
    if (heap) {
        r = heap(5);
        wsprintfA(buf, "%s: HelloHeap(5) = %lu (want %lu)\r\n", name, r, 0x05050505ul + 4);
        say(buf);
    }
    if (info) {
        r = info(&v);   /* no NV50CORE VxD yet: expect "file not found" (2) */
        wsprintfA(buf, "%s: HelloInfo = %lu, api_version %lu\r\n", name, r, v);
        say(buf);
    }
    wsprintfA(buf, "%s: FreeLibrary %s\r\n", name, FreeLibrary(h) ? "ok" : "FAILED");
    say(buf);
}

void __stdcall start(void)
{
    OSVERSIONINFOA os;
    char buf[160];

    con = GetStdHandle(STD_OUTPUT_HANDLE);
    out = CreateFileA("D:\\HELLO.TXT", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    os.dwOSVersionInfoSize = sizeof os;
    GetVersionExA(&os);
    wsprintfA(buf, "hello loader: Windows %lu.%lu build %lu platform %lu %s\r\n", os.dwMajorVersion,
              os.dwMinorVersion, os.dwBuildNumber & 0xffff, os.dwPlatformId, os.szCSDVersion);
    say(buf);
    test("hellodll.dll");
    test("hellotls.dll");
    test("hellosub5.dll");
    say("hello loader: done\r\n");
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    ExitProcess(0);
}
