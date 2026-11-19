/* SPDX-License-Identifier: MIT */
/*
 * glprobe.c - what Windows 98's OPENGL32.DLL and GDI offer an OpenGL ICD
 * (docs/history/plans/opengl-plan.md step G0: its log answers U1, U2, U6 and
 * U7 of section 11). Read-only: no registry or INI write, no escape that
 * changes anything, no driver call but GET_INFO; the one file written is the
 * result file C:\GLPROBE.TXT.
 *
 *   glprobe            (no arguments)
 *
 * One line each, where the test tools write theirs (common/tlog.h: port
 * 0xE9 in the VM, nv50core.vxd's ring on a PC) and the same lines into
 * C:\GLPROBE.TXT. In order:
 *  1. "file", "str": OPENGL32.DLL and GDI32.DLL from GetSystemDirectory:
 *     size, last write, PE time stamp, VS_FIXEDFILEINFO (found in the
 *     file's bytes: signature FEEF04BD, structure version 1.0); where the
 *     ICD loader's strings sit in their bytes (case-sensitive, single-byte
 *     and UTF-16LE), with the string around the first hit.
 *  2. "esc": QUERYESCSUPPORT through ExtEscape and Escape on the screen
 *     DC for OPENGL_CMD 0x1100, OPENGL_GETINFO 0x1101 (0 expected before
 *     G2), WNDOBJ_SETUP 0x1102, and as controls two escapes nv50.drv
 *     answers (DCICOMMAND 0x0C03, NV50_ESC_SETTINGS 0x4E3A).
 *  3. "reg", "ini": the OpenGLdrivers keys (9x and NT paths) with every
 *     value and one level of subkeys; SYSTEM.INI's and WIN.INI's section
 *     names, and the sections named like OpenGL.
 *  4. "pf", "choose": a visible CS_OWNDC window, as the games create:
 *     whether the first DescribePixelFormat loads OPENGL32.DLL by itself,
 *     every index decoded (flags, colour, alpha, accumulation, depth,
 *     stencil; "generic", "MCD" for GENERIC_ACCELERATED, "ICD" for
 *     neither), OPENGL32's wgl exports; ChoosePixelFormat for a typical
 *     game request (32-bit colour, 24 depth, 8 stencil, double-buffered)
 *     and Quake 2's (24 colour, 32 depth, no stencil).
 *  5. "ctx", "gl": SetPixelFormat on the first request's format,
 *     wglCreateContext, wglMakeCurrent, the four glGetString strings,
 *     wglGetProcAddress for extension entry points, a clear and
 *     SwapBuffers, then everything released.
 *  6. "rgn": GetRandomRgn(hdc, rgn, SYSRGN) and GetRegionData on window A
 *     with a topmost window B over its right half (client DC and window
 *     DC), over its lower right quarter, and with B hidden; each with the
 *     window, client and DC origin in screen coordinates and the clip box,
 *     so the region's coordinates can be told apart.
 *  7. "time": the average over 1000 calls of GetClientRect+ClientToScreen,
 *     of GetRandomRgn+GetRegionData, and of one nv50core GET_INFO (skipped
 *     when the VxD does not open), with QueryPerformanceCounter.
 * The last line is "glprobe: done: N failure(s)" (tools/vm/runtest.sh):
 * N counts the calls that failed, each a "FAIL" line with GetLastError;
 * the probe goes on after each. Answers such as "absent", a 0 from
 * QUERYESCSUPPORT or a NULL extension entry point are results, not
 * failures. A fault ends the run with a FAIL line naming the step, then
 * the done line (an unhandled-exception filter).
 *
 * CRT-free like the other tools: KERNEL32, USER32, GDI32, ADVAPI32
 * (audited against exports/win98se). OPENGL32.DLL is bound at run time
 * (no Win98 SE export list for it, and its absence is itself the answer),
 * GetRandomRgn too (MinGW's import library need not have it).
 */
#include <windows.h>
#include <stdarg.h>
#include "nv50core/api.h"
#include "../common/tlog.h"

#pragma GCC optimize("no-tree-loop-distribute-patterns")

void *memset(void *d, int c, size_t n);
void *memset(void *d, int c, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n);
void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;
    while (n--) *p++ = *q++;
    return d;
}

#ifndef SYSRGN
#define SYSRGN 4
#endif
#ifndef PFD_GENERIC_ACCELERATED
#define PFD_GENERIC_ACCELERATED 0x00001000
#endif
#ifndef PFD_SUPPORT_DIRECTDRAW
#define PFD_SUPPORT_DIRECTDRAW 0x00002000
#endif
#ifndef PFD_DIRECT3D_ACCELERATED
#define PFD_DIRECT3D_ACCELERATED 0x00004000
#endif
#ifndef PFD_SUPPORT_COMPOSITION
#define PFD_SUPPORT_COMPOSITION 0x00008000
#endif

#define ESC_OPENGL_CMD     0x1100
#define ESC_OPENGL_GETINFO 0x1101
#define ESC_WNDOBJ_SETUP   0x1102
#define ESC_DCICOMMAND     0x0C03
#define ESC_NV50_SETTINGS  0x4E3A      /* drv16/nv50drv.h */

#define P_GL_VENDOR     0x1F00
#define P_GL_RENDERER   0x1F01
#define P_GL_VERSION    0x1F02
#define P_GL_EXTENSIONS 0x1F03
#define P_GL_COLOR_BUFFER_BIT 0x4000

typedef HGLRC (WINAPI *t_wglCreateContext)(HDC);
typedef BOOL (WINAPI *t_wglMakeCurrent)(HDC, HGLRC);
typedef BOOL (WINAPI *t_wglDeleteContext)(HGLRC);
typedef PROC (WINAPI *t_wglGetProcAddress)(LPCSTR);
typedef const BYTE *(WINAPI *t_glGetString)(unsigned int);
typedef void (WINAPI *t_glClear)(unsigned int);
typedef unsigned int (WINAPI *t_glGetError)(void);
typedef void (WINAPI *t_glFinish)(void);
typedef int (WINAPI *t_GetRandomRgn)(HDC, HRGN, INT);

#define TIMED_CALLS 1000

static HANDLE outf = INVALID_HANDLE_VALUE;
static int fails;
static const char *step = "start";
static char sysdir[MAX_PATH];
static HINSTANCE inst;
static HMODULE glmod;
static t_GetRandomRgn p_GetRandomRgn;

/* ------------------------------------------------------------ the log */

/* "glprobe: " + text + "\r\n", to the log and the file */
static void put(const char *text)
{
    static const char prefix[] = "glprobe: ";
    char line[TLOG_LINE];
    DWORD w;
    int n = 0;
    const char *s;
    tlog_say(prefix, text);
    if (outf == INVALID_HANDLE_VALUE) return;
    for (s = prefix; *s; s++) line[n++] = *s;
    for (s = text; *s && n < TLOG_LINE - 2; s++) line[n++] = *s;
    line[n++] = '\r';
    line[n++] = '\n';
    WriteFile(outf, line, (DWORD)n, &w, NULL);
}

static void say(const char *fmt, ...)
{
    char buf[1100];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    put(buf);
}

/* a call that failed: "FAIL ...", counted */
static void failf(const char *fmt, ...)
{
    char buf[1100];
    va_list ap;
    lstrcpyA(buf, "FAIL ");
    va_start(ap, fmt);
    wvsprintfA(buf + 5, fmt, ap);
    va_end(ap);
    fails++;
    put(buf);
}

static void flush(void)
{
    if (outf != INVALID_HANDLE_VALUE) FlushFileBuffers(outf);
}

/* up to `max` characters of s into d, non-printable bytes as '.' */
static void printable(char *d, const char *s, int max)
{
    int i;
    for (i = 0; i < max && s[i]; i++) d[i] = (s[i] >= 0x20 && s[i] < 0x7F) ? s[i] : '.';
    d[i] = 0;
}

static LONG WINAPI fault_filter(EXCEPTION_POINTERS *e)
{
    failf("fault %08lx at %08lx in step \"%s\": the probe stops here", e->ExceptionRecord->ExceptionCode,
          (DWORD)(UINT_PTR)e->ExceptionRecord->ExceptionAddress, step);
    say("done: %d failure(s)", fails);
    flush();
    return EXCEPTION_EXECUTE_HANDLER;
}

static void pump(DWORD ms)
{
    DWORD t0 = GetTickCount();
    MSG m;
    do {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        Sleep(10);
    } while (GetTickCount() - t0 < ms);
}

static LRESULT CALLBACK wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    return DefWindowProcA(w, m, wp, lp);
}

/* ------------------------------------------------ 1. the files' bytes */

static DWORD rd32(const BYTE *p)
{
    return (DWORD)p[0] | (DWORD)p[1] << 8 | (DWORD)p[2] << 16 | (DWORD)p[3] << 24;
}

static int is_print(BYTE c)
{
    return c >= 0x20 && c < 0x7F;
}

/* the whole file into fresh memory (VirtualFree it); NULL and a line on failure */
static BYTE *read_file(const char *path, DWORD *size)
{
    HANDLE h;
    BYTE *b;
    DWORD got = 0;
    FILETIME ft;
    SYSTEMTIME st;
    h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        failf("file %s: CreateFile failed, error %lu", path, GetLastError());
        return NULL;
    }
    *size = GetFileSize(h, NULL);
    if (*size == 0xFFFFFFFFu || *size < 64) {
        failf("file %s: GetFileSize %lu, error %lu", path, *size, GetLastError());
        CloseHandle(h);
        return NULL;
    }
    if (GetFileTime(h, NULL, NULL, &ft) && FileTimeToSystemTime(&ft, &st))
        say("file %s: %lu bytes, last written %04u-%02u-%02u %02u:%02u:%02u (UTC)", path, *size, st.wYear, st.wMonth,
            st.wDay, st.wHour, st.wMinute, st.wSecond);
    else
        say("file %s: %lu bytes, last write time not readable (error %lu)", path, *size, GetLastError());
    b = (BYTE *)VirtualAlloc(NULL, *size + 16, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!b) {
        failf("file %s: VirtualAlloc(%lu) failed, error %lu", path, *size, GetLastError());
        CloseHandle(h);
        return NULL;
    }
    if (!ReadFile(h, b, *size, &got, NULL) || got != *size) {
        failf("file %s: ReadFile got %lu of %lu bytes, error %lu", path, got, *size, GetLastError());
        VirtualFree(b, 0, MEM_RELEASE);
        CloseHandle(h);
        return NULL;
    }
    CloseHandle(h);
    return b;
}

/* PE time stamp and VS_FIXEDFILEINFO (the version resource's fixed part,
 * found by its signature and structure version; one per module) */
static void file_version(const char *name, const BYTE *b, DWORD n)
{
    DWORD pe, i;
    if (b[0] == 'M' && b[1] == 'Z' && (pe = rd32(b + 0x3C)) < n && n - pe >= 28 && rd32(b + pe) == 0x00004550u)
        say("file %s: PE, machine %04lx, time stamp %08lx, linker %u.%u", name, rd32(b + pe + 4) & 0xFFFF,
            rd32(b + pe + 8), b[pe + 24 + 2], b[pe + 24 + 3]);
    else
        say("file %s: no PE header", name);
    for (i = 0; i + 52 <= n; i++)
        if (b[i] == 0xBD && rd32(b + i) == 0xFEEF04BDu && rd32(b + i + 4) == 0x00010000u) break;
    if (i + 52 > n) {
        say("file %s: no VS_FIXEDFILEINFO in the file", name);
        return;
    }
    say("file %s: version %lu.%lu.%lu.%lu, product %lu.%lu.%lu.%lu, flags %lx, OS %lx, type %lx (VS_FIXEDFILEINFO at 0x%lx)",
        name, rd32(b + i + 8) >> 16, rd32(b + i + 8) & 0xFFFF, rd32(b + i + 12) >> 16, rd32(b + i + 12) & 0xFFFF,
        rd32(b + i + 16) >> 16, rd32(b + i + 16) & 0xFFFF, rd32(b + i + 20) >> 16, rd32(b + i + 20) & 0xFFFF,
        rd32(b + i + 28), rd32(b + i + 32), rd32(b + i + 36), i);
}

/* hits of s in b, single bytes (wide 0) or UTF-16LE (wide 1); *first the
 * first one; ctx the printable string around it when longer than s */
static DWORD find(const BYTE *b, DWORD n, const char *s, int wide, DWORD *first, char *ctx)
{
    DWORD l = (DWORD)lstrlenA(s), st = wide ? 2 : 1, len = l * st, i, j, hits = 0, a, z;
    int k;
    ctx[0] = 0;
    *first = 0;
    if (n < len) return 0;
    for (i = 0; i + len <= n; i++) {
        if (b[i] != (BYTE)s[0]) continue;
        for (j = 0; j < l; j++)
            if (b[i + j * st] != (BYTE)s[j] || (wide && b[i + j * st + 1] != 0)) break;
        if (j < l) continue;
        if (!hits++) {
            *first = i;
            a = i;
            z = i + len;
            while (a >= st && i - a < 200 && is_print(b[a - st]) && (!wide || b[a - 1] == 0)) a -= st;
            while (z + st <= n && z - i < 200 && is_print(b[z]) && (!wide || b[z + 1] == 0)) z += st;
            if (z - a > len) {
                for (k = 0; a < z && k < 160; a += st) ctx[k++] = (char)b[a];
                ctx[k] = 0;
            }
        }
    }
    return hits;
}

static void strings(const char *name, const BYTE *b, DWORD n, const char *const *needles, int count)
{
    char part[2][260], ctx[2][200];
    DWORD first, hits;
    int i, w;
    for (i = 0; i < count; i++) {
        for (w = 0; w < 2; w++) {
            hits = find(b, n, needles[i], w, &first, ctx[w]);
            if (!hits) lstrcpyA(part[w], "none");
            else wsprintfA(part[w], "%lu hit(s), first at 0x%lx%s%s%s", hits, first, ctx[w][0] ? " in \"" : "", ctx[w],
                           ctx[w][0] ? "\"" : "");
        }
        say("str %s \"%s\": single-byte %s; utf-16 %s", name, needles[i], part[0], part[1]);
    }
}

static const char *const gl_needles[] = {
    "OpenGLdrivers", "OpenGLDrivers",
    "DrvValidateVersion", "DrvSetCallbackProcs", "DrvCopyContext", "DrvCreateContext", "DrvCreateLayerContext",
    "DrvDeleteContext", "DrvDescribeLayerPlane", "DrvDescribePixelFormat", "DrvGetLayerPaletteEntries",
    "DrvGetProcAddress", "DrvReleaseContext", "DrvRealizeLayerPalette", "DrvSetContext", "DrvSetLayerPaletteEntries",
    "DrvSetPixelFormat", "DrvShareLists", "DrvSwapBuffers", "DrvSwapLayerBuffers",
    "GDI Generic", "mcd32", "MCD32", "DCIMAN32", "dciman32", "DDRAW", "ddraw",
};

static const char *const gdi_needles[] = {
    "OPENGL32", "opengl32", "OpenGL32", "OpenGL",
    "wglChoosePixelFormat", "wglDescribePixelFormat", "wglSetPixelFormat", "wglGetPixelFormat", "wglSwapBuffers",
};

static void probe_file(const char *file, const char *const *needles, int count)
{
    char path[MAX_PATH + 16];
    BYTE *b;
    DWORD n = 0;
    wsprintfA(path, "%s\\%s", sysdir, file);
    b = read_file(path, &n);
    if (!b) return;
    file_version(file, b, n);
    strings(file, b, n, needles, count);
    VirtualFree(b, 0, MEM_RELEASE);
}

/* ------------------------------------------------------- 2. escapes */

static void escapes(HDC dc, const char *where)
{
    static const struct { DWORD code; const char *name; } e[] = {
        { ESC_OPENGL_CMD, "OPENGL_CMD" },
        { ESC_OPENGL_GETINFO, "OPENGL_GETINFO" },
        { ESC_WNDOBJ_SETUP, "WNDOBJ_SETUP" },
        { ESC_DCICOMMAND, "DCICOMMAND (control: nv50.drv answers it)" },
        { ESC_NV50_SETTINGS, "NV50_ESC_SETTINGS (control: nv50.drv answers it)" },
    };
    unsigned i;
    for (i = 0; i < sizeof e / sizeof e[0]; i++) {
        DWORD in = e[i].code, e1, e2;
        int r1, r2;
        SetLastError(0);
        r1 = ExtEscape(dc, QUERYESCSUPPORT, sizeof in, (LPCSTR)&in, 0, NULL);
        e1 = GetLastError();
        SetLastError(0);
        r2 = Escape(dc, QUERYESCSUPPORT, sizeof in, (LPCSTR)&in, NULL);
        e2 = GetLastError();
        if (r1 < 0 || r2 < 0)
            failf("esc %s: QUERYESCSUPPORT %04lx %s: ExtEscape %d (error %lu), Escape %d (error %lu)", where, e[i].code,
                  e[i].name, r1, e1, r2, e2);
        else
            say("esc %s: QUERYESCSUPPORT %04lx %s: ExtEscape %d, Escape %d", where, e[i].code, e[i].name, r1, r2);
    }
}

/* ------------------------------------------------- 3. registry, INI */

static const char *reg_type(DWORD t)
{
    switch (t) {
    case REG_SZ: return "REG_SZ";
    case REG_EXPAND_SZ: return "REG_EXPAND_SZ";
    case REG_BINARY: return "REG_BINARY";
    case REG_DWORD: return "REG_DWORD";
    case REG_MULTI_SZ: return "REG_MULTI_SZ";
    case REG_NONE: return "REG_NONE";
    default: return "type?";
    }
}

static void reg_value(const char *path, const char *name, DWORD type, const BYTE *d, DWORD len)
{
    char text[400], nm[200];
    DWORD i;
    int k = 0;
    printable(nm, name[0] ? name : "(default)", 190);
    if ((type == REG_SZ || type == REG_EXPAND_SZ || type == REG_MULTI_SZ) && len) {
        for (i = 0; i < len && k < 300; i++) {
            if (!d[i] && i + 1 == len) break;
            text[k++] = d[i] ? (is_print(d[i]) ? (char)d[i] : '.') : '|';
        }
        text[k] = 0;
        say("reg %s: \"%s\" %s \"%s\"", path, nm, reg_type(type), text);
    } else if (type == REG_DWORD && len == 4) {
        say("reg %s: \"%s\" REG_DWORD %08lx (%lu)", path, nm, rd32(d), rd32(d));
    } else {
        for (i = 0; i < len && i < 64; i++) k += wsprintfA(text + k, "%02x ", d[i]);
        text[k] = 0;
        say("reg %s: \"%s\" %s (%lu), %lu bytes: %s%s", path, nm, reg_type(type), type, len, text, len > 64 ? "..." : "");
    }
}

static void reg_dump(HKEY root, const char *rootname, const char *path, int depth)
{
    char full[600], name[260], sub[600];
    BYTE data[1024];
    HKEY k;
    LONG r;
    DWORD i, nsub = 0, nval = 0, nl, dl, type;
    wsprintfA(full, "%s\\%s", rootname, path);
    r = RegOpenKeyExA(root, path, 0, KEY_READ, &k);
    if (r != ERROR_SUCCESS) {
        say("reg %s: absent (RegOpenKeyEx %ld)", full, r);
        return;
    }
    r = RegQueryInfoKeyA(k, NULL, NULL, NULL, &nsub, NULL, NULL, &nval, NULL, NULL, NULL, NULL);
    if (r != ERROR_SUCCESS) failf("reg %s: RegQueryInfoKey %ld", full, r);
    else say("reg %s: present, %lu value(s), %lu subkey(s)", full, nval, nsub);
    for (i = 0;; i++) {
        nl = sizeof name;
        dl = sizeof data;
        r = RegEnumValueA(k, i, name, &nl, NULL, &type, data, &dl);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) {
            failf("reg %s: RegEnumValue %lu: %ld", full, i, r);
            break;
        }
        reg_value(full, name, type, data, dl);
    }
    for (i = 0;; i++) {
        r = RegEnumKeyA(k, i, name, sizeof name);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) {
            failf("reg %s: RegEnumKey %lu: %ld", full, i, r);
            break;
        }
        if (depth > 0) {
            wsprintfA(sub, "%s\\%s", path, name);
            reg_dump(root, rootname, sub, depth - 1);
        } else {
            say("reg %s: subkey \"%s\" (not opened)", full, name);
        }
    }
    RegCloseKey(k);
}

static int has_gl(const char *s)
{
    for (; s[0] && s[1]; s++)
        if ((s[0] == 'g' || s[0] == 'G') && (s[1] == 'l' || s[1] == 'L')) return 1;
    return 0;
}

static void ini_section(const char *ini, const char *sec)
{
    static char buf[8192];
    char line[1000];
    DWORD n, i;
    int k = 0;
    n = GetPrivateProfileSectionA(sec, buf, sizeof buf, ini);
    if (!n) {
        say("ini %s [%s]: absent or empty", ini, sec);
        return;
    }
    for (i = 0; i < n && k < 900; i++) line[k++] = buf[i] ? (is_print((BYTE)buf[i]) ? buf[i] : '.') : ';';
    line[k] = 0;
    say("ini %s [%s]: %s%s", ini, sec, line, i < n ? "..." : "");
}

static void ini_file(const char *ini)
{
    static char names[8192];
    static const char *const likely[] = { "OpenGL", "OpenGLdrivers", "OpenGL32", "MCD", "Mesa" };
    char line[1000];
    DWORD n, i;
    int k = 0;
    const char *p;
    unsigned j;
    n = GetPrivateProfileSectionNamesA(names, sizeof names, ini);
    for (i = 0; i < n && k < 900; i++) line[k++] = names[i] ? (is_print((BYTE)names[i]) ? names[i] : '.') : ' ';
    line[k] = 0;
    say("ini %s: %lu bytes of section names: %s%s", ini, n, line, i < n ? "..." : "");
    for (p = names; n && p < names + n && *p; p += lstrlenA(p) + 1)
        if (has_gl(p)) {
            say("ini %s: section [%s] has \"gl\" in its name", ini, p);
            ini_section(ini, p);
        }
    for (j = 0; j < sizeof likely / sizeof likely[0]; j++) ini_section(ini, likely[j]);
}

/* ------------------------------------------------ 4. pixel formats */

static void pfd_text(char *o, const PIXELFORMATDESCRIPTOR *p)
{
    static const struct { DWORD bit; const char *name; } f[] = {
        { PFD_DOUBLEBUFFER, "DOUBLEBUFFER" }, { PFD_STEREO, "STEREO" }, { PFD_DRAW_TO_WINDOW, "DRAW_TO_WINDOW" },
        { PFD_DRAW_TO_BITMAP, "DRAW_TO_BITMAP" }, { PFD_SUPPORT_GDI, "SUPPORT_GDI" },
        { PFD_SUPPORT_OPENGL, "SUPPORT_OPENGL" }, { PFD_GENERIC_FORMAT, "GENERIC_FORMAT" },
        { PFD_NEED_PALETTE, "NEED_PALETTE" }, { PFD_NEED_SYSTEM_PALETTE, "NEED_SYSTEM_PALETTE" },
        { PFD_SWAP_EXCHANGE, "SWAP_EXCHANGE" }, { PFD_SWAP_COPY, "SWAP_COPY" },
        { PFD_SWAP_LAYER_BUFFERS, "SWAP_LAYER_BUFFERS" }, { PFD_GENERIC_ACCELERATED, "GENERIC_ACCELERATED" },
        { PFD_SUPPORT_DIRECTDRAW, "SUPPORT_DIRECTDRAW" }, { PFD_DIRECT3D_ACCELERATED, "DIRECT3D_ACCELERATED" },
        { PFD_SUPPORT_COMPOSITION, "SUPPORT_COMPOSITION" },
    };
    char fl[400];
    DWORD rest = p->dwFlags;
    unsigned i;
    int k = 0;
    fl[0] = 0;
    for (i = 0; i < sizeof f / sizeof f[0]; i++)
        if (p->dwFlags & f[i].bit) {
            k += wsprintfA(fl + k, "%s%s", k ? "|" : "", f[i].name);
            rest &= ~f[i].bit;
        }
    if (rest) wsprintfA(fl + k, "%s%08lx", k ? "|" : "", rest);
    wsprintfA(o, "%s: flags %08lx %s; %s %u (r%u@%u g%u@%u b%u@%u a%u@%u); accum %u (%u %u %u %u); depth %u, stencil %u, aux %u; "
              "layer type %u, planes %u over %u under; masks %lx %lx %lx",
              !(p->dwFlags & PFD_GENERIC_FORMAT) ? "ICD" : (p->dwFlags & PFD_GENERIC_ACCELERATED) ? "MCD" : "generic",
              p->dwFlags, fl, p->iPixelType == PFD_TYPE_RGBA ? "RGBA" : p->iPixelType == PFD_TYPE_COLORINDEX ? "index" : "type?",
              p->cColorBits, p->cRedBits, p->cRedShift, p->cGreenBits, p->cGreenShift, p->cBlueBits, p->cBlueShift,
              p->cAlphaBits, p->cAlphaShift, p->cAccumBits, p->cAccumRedBits, p->cAccumGreenBits, p->cAccumBlueBits,
              p->cAccumAlphaBits, p->cDepthBits, p->cStencilBits, p->cAuxBuffers, p->iLayerType, p->bReserved & 15,
              p->bReserved >> 4, p->dwLayerMask, p->dwVisibleMask, p->dwDamageMask);
}

static HWND make_window(const char *title, DWORD ex, DWORD style, int x, int y, int w, int h)
{
    HWND win = CreateWindowExA(ex, "glprobe", title, style, x, y, w, h, NULL, NULL, inst, NULL);
    if (!win) failf("CreateWindowEx \"%s\" failed, error %lu", title, GetLastError());
    return win;
}

/* the format ChoosePixelFormat picks for one request; 0 on failure */
static int choose(HDC dc, const char *what, BYTE colour, BYTE depth, BYTE stencil)
{
    PIXELFORMATDESCRIPTOR req, got;
    char text[800];
    int i;
    memset(&req, 0, sizeof req);
    req.nSize = sizeof req;
    req.nVersion = 1;
    req.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    req.iPixelType = PFD_TYPE_RGBA;
    req.cColorBits = colour;
    req.cDepthBits = depth;
    req.cStencilBits = stencil;
    req.iLayerType = PFD_MAIN_PLANE;
    SetLastError(0);
    i = ChoosePixelFormat(dc, &req);
    if (!i) {
        failf("choose %s (colour %u, depth %u, stencil %u, double): ChoosePixelFormat 0, error %lu", what, colour, depth,
              stencil, GetLastError());
        return 0;
    }
    memset(&got, 0, sizeof got);
    if (!DescribePixelFormat(dc, i, sizeof got, &got)) {
        failf("choose %s: index %d, DescribePixelFormat failed, error %lu", what, i, GetLastError());
        return i;
    }
    pfd_text(text, &got);
    say("choose %s (colour %u, depth %u, stencil %u, double): index %d, %s", what, colour, depth, stencil, i, text);
    return i;
}

static int pixel_formats(HDC dc)
{
    static const char *const exports[] = {
        "wglCreateContext", "wglMakeCurrent", "wglDeleteContext", "wglGetProcAddress", "wglChoosePixelFormat",
        "wglDescribePixelFormat", "wglSetPixelFormat", "wglGetPixelFormat", "wglSwapBuffers", "wglSwapLayerBuffers",
        "wglGetDefaultProcAddress", "wglUseFontBitmapsA", "glGetString", "glDebugEntry",
    };
    PIXELFORMATDESCRIPTOR p;
    char text[800], missing[600], path[MAX_PATH];
    HMODULE before, after;
    int n, i, chosen, k = 0, n_gl = 0, n_icd = 0, n_mcd = 0, n_gen = 0;
    unsigned j;
    DWORD e;

    before = GetModuleHandleA("OPENGL32.DLL");
    memset(&p, 0, sizeof p);
    SetLastError(0);
    n = DescribePixelFormat(dc, 1, sizeof p, &p);
    e = GetLastError();
    after = GetModuleHandleA("OPENGL32.DLL");
    say("pf: OPENGL32.DLL loaded before the first DescribePixelFormat: %s; after it: %s (%08lx); it answered %d",
        before ? "yes" : "no", after ? "yes" : "no", (DWORD)(UINT_PTR)after, n);
    if (!n) say("pf: DescribePixelFormat(1) before the probe loads OPENGL32.DLL: 0, error %lu (retried after the load)", e);

    glmod = LoadLibraryA("OPENGL32.DLL");
    if (!glmod) {
        failf("pf: LoadLibrary(OPENGL32.DLL) failed, error %lu", GetLastError());
    } else {
        path[0] = 0;
        GetModuleFileNameA(glmod, path, sizeof path);
        say("pf: OPENGL32.DLL loaded at %08lx from %s", (DWORD)(UINT_PTR)glmod, path);
        missing[0] = 0;
        for (j = 0; j < sizeof exports / sizeof exports[0]; j++) {
            if (GetProcAddress(glmod, exports[j])) n_gl++;
            else if (k < 500) k += wsprintfA(missing + k, " %s", exports[j]);
        }
        say("pf: OPENGL32.DLL exports %d of %u looked up; missing:%s", n_gl, (unsigned)(sizeof exports / sizeof exports[0]),
            k ? missing : " none");
        n_gl = 0;
    }
    if (!n) {
        SetLastError(0);
        n = DescribePixelFormat(dc, 1, sizeof p, &p);
        if (!n) failf("pf: DescribePixelFormat(1) with OPENGL32.DLL loaded: 0, error %lu", GetLastError());
        else say("pf: DescribePixelFormat(1) with OPENGL32.DLL loaded: %d", n);
    }
    say("pf: %d pixel format(s) on the window DC (screen %dx%dx%d)", n, GetDeviceCaps(dc, HORZRES), GetDeviceCaps(dc, VERTRES),
        GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES));
    for (i = 1; i <= n && i <= 256; i++) {
        memset(&p, 0, sizeof p);
        SetLastError(0);
        if (!DescribePixelFormat(dc, i, sizeof p, &p)) {
            failf("pf %d: DescribePixelFormat failed, error %lu", i, GetLastError());
            continue;
        }
        pfd_text(text, &p);
        say("pf %d: %s", i, text);
        if ((p.dwFlags & (PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW)) == (PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW)) n_gl++;
        if (!(p.dwFlags & PFD_GENERIC_FORMAT)) n_icd++;
        else if (p.dwFlags & PFD_GENERIC_ACCELERATED) n_mcd++;
        else n_gen++;
    }
    say("pf: %d format(s): %d SUPPORT_OPENGL with DRAW_TO_WINDOW; %d ICD (neither generic flag), %d MCD (GENERIC_ACCELERATED), "
        "%d generic", n, n_gl, n_icd, n_mcd, n_gen);
    {
        DWORD in = ESC_OPENGL_GETINFO;
        say("pf: QUERYESCSUPPORT OPENGL_GETINFO on the window DC: ExtEscape %d",
            ExtEscape(dc, QUERYESCSUPPORT, sizeof in, (LPCSTR)&in, 0, NULL));
    }
    chosen = choose(dc, "game", 32, 24, 8);
    choose(dc, "quake2", 24, 32, 0);
    return chosen;
}

/* ------------------------------------------------- 5. a GL context */

/* void (*)(void) converts to every function pointer type without a
 * -Wcast-function-type warning (FARPROC returns int) */
typedef void (*anyfn)(void);

static anyfn glsym(const char *name)
{
    anyfn f = (anyfn)GetProcAddress(glmod, name);
    if (!f) failf("ctx: OPENGL32.DLL has no %s, error %lu", name, GetLastError());
    return f;
}

static void gl_string(t_glGetString gs, unsigned int which, const char *name)
{
    const char *s = (const char *)gs(which);
    char chunk[420];
    int len, off, part = 0;
    if (!s) {
        say("gl %s: NULL", name);
        return;
    }
    len = lstrlenA(s);
    if (len <= 400) {
        printable(chunk, s, 400);
        say("gl %s: \"%s\"", name, chunk);
        return;
    }
    for (off = 0; off < len; off += 400, part++) {     /* longer than one line: in pieces */
        printable(chunk, s + off, 400);
        say("gl %s (%d bytes) part %d: \"%s\"", name, len, part, chunk);
    }
}

static void context(HDC dc, int idx)
{
    static const char *const ext[] = {
        "wglSwapIntervalEXT", "wglGetSwapIntervalEXT", "glActiveTextureARB", "glMultiTexCoord2fARB", "glLockArraysEXT",
        "glColorTableEXT", "glAddSwapHintRectWIN", "wglGetExtensionsStringARB",
    };
    t_wglCreateContext p_create;
    t_wglMakeCurrent p_make;
    t_wglDeleteContext p_delete;
    t_wglGetProcAddress p_gpa;
    t_glGetString p_gs;
    t_glClear p_clear;
    t_glGetError p_err;
    t_glFinish p_finish;
    PIXELFORMATDESCRIPTOR p;
    HGLRC rc;
    unsigned j;
    BOOL ok;

    if (!glmod || !idx) {
        say("ctx: skipped (%s)", !glmod ? "no OPENGL32.DLL" : "no format chosen");
        return;
    }
    p_create = (t_wglCreateContext)glsym("wglCreateContext");
    p_make = (t_wglMakeCurrent)glsym("wglMakeCurrent");
    p_delete = (t_wglDeleteContext)glsym("wglDeleteContext");
    p_gpa = (t_wglGetProcAddress)glsym("wglGetProcAddress");
    p_gs = (t_glGetString)glsym("glGetString");
    p_clear = (t_glClear)glsym("glClear");
    p_err = (t_glGetError)glsym("glGetError");
    p_finish = (t_glFinish)glsym("glFinish");
    if (!p_create || !p_make || !p_delete || !p_gpa || !p_gs || !p_clear || !p_err || !p_finish) {
        say("ctx: skipped (entry points missing)");
        return;
    }
    memset(&p, 0, sizeof p);
    DescribePixelFormat(dc, idx, sizeof p, &p);
    step = "SetPixelFormat";
    SetLastError(0);
    if (!SetPixelFormat(dc, idx, &p)) {
        failf("ctx: SetPixelFormat(%d) failed, error %lu", idx, GetLastError());
        return;
    }
    say("ctx: SetPixelFormat(%d) ok; GetPixelFormat %d", idx, GetPixelFormat(dc));
    step = "wglCreateContext";
    SetLastError(0);
    rc = p_create(dc);
    if (!rc) {
        failf("ctx: wglCreateContext failed, error %lu", GetLastError());
        return;
    }
    step = "wglMakeCurrent";
    SetLastError(0);
    if (!p_make(dc, rc)) {
        failf("ctx: wglCreateContext %08lx, wglMakeCurrent failed, error %lu", (DWORD)(UINT_PTR)rc, GetLastError());
        p_delete(rc);
        return;
    }
    say("ctx: wglCreateContext %08lx, wglMakeCurrent ok", (DWORD)(UINT_PTR)rc);
    step = "glGetString";
    gl_string(p_gs, P_GL_VENDOR, "VENDOR");
    gl_string(p_gs, P_GL_RENDERER, "RENDERER");
    gl_string(p_gs, P_GL_VERSION, "VERSION");
    gl_string(p_gs, P_GL_EXTENSIONS, "EXTENSIONS");
    step = "wglGetProcAddress";
    for (j = 0; j < sizeof ext / sizeof ext[0]; j++) {
        PROC f;
        SetLastError(0);
        f = p_gpa(ext[j]);
        if (f) say("ctx: wglGetProcAddress %s: %08lx", ext[j], (DWORD)(UINT_PTR)f);
        else say("ctx: wglGetProcAddress %s: NULL (error %lu)", ext[j], GetLastError());
    }
    step = "glClear, SwapBuffers";
    p_clear(P_GL_COLOR_BUFFER_BIT);
    SetLastError(0);
    ok = SwapBuffers(dc);
    if (!ok) failf("ctx: SwapBuffers failed, error %lu", GetLastError());
    p_finish();
    say("ctx: glClear, SwapBuffers %s, glFinish; glGetError %04x", ok ? "ok" : "FAILED", p_err());
    step = "wgl clean-up";
    SetLastError(0);
    if (!p_make(NULL, NULL)) failf("ctx: wglMakeCurrent(NULL, NULL) failed, error %lu", GetLastError());
    SetLastError(0);
    if (!p_delete(rc)) failf("ctx: wglDeleteContext failed, error %lu", GetLastError());
    else say("ctx: released");
}

/* ------------------------------------------- 6. the visible region */

static void rgn_dump(const char *what, HWND w, HDC dc)
{
    static BYTE buf[8192];
    RGNDATA *rd = (RGNDATA *)buf;
    RECT wr, cr, cb, *r;
    POINT o, dco;
    HRGN rgn;
    DWORD sz, i, e;
    int got, cbk;

    GetWindowRect(w, &wr);
    GetClientRect(w, &cr);
    o.x = o.y = 0;
    ClientToScreen(w, &o);
    dco.x = dco.y = 0x7FFFFFFF;
    if (!GetDCOrgEx(dc, &dco)) failf("rgn %s: GetDCOrgEx failed, error %lu", what, GetLastError());
    cbk = GetClipBox(dc, &cb);
    say("rgn %s: window %ld,%ld-%ld,%ld, client %ldx%ld at %ld,%ld, DC origin %ld,%ld (screen); clip box %ld,%ld-%ld,%ld "
        "(kind %d)", what, wr.left, wr.top, wr.right, wr.bottom, cr.right, cr.bottom, o.x, o.y, dco.x, dco.y, cb.left, cb.top,
        cb.right, cb.bottom, cbk);
    if (!p_GetRandomRgn) {
        say("rgn %s: skipped (no GetRandomRgn)", what);
        return;
    }
    rgn = CreateRectRgn(0, 0, 0, 0);
    if (!rgn) {
        failf("rgn %s: CreateRectRgn failed, error %lu", what, GetLastError());
        return;
    }
    SetLastError(0);
    got = p_GetRandomRgn(dc, rgn, SYSRGN);
    e = GetLastError();
    if (got != 1) {
        if (got < 0) failf("rgn %s: GetRandomRgn(SYSRGN) %d, error %lu", what, got, e);
        else say("rgn %s: GetRandomRgn(SYSRGN) %d (no region), error %lu", what, got, e);
        DeleteObject(rgn);
        return;
    }
    SetLastError(0);
    sz = GetRegionData(rgn, 0, NULL);
    if (!sz) {
        failf("rgn %s: GetRegionData(size) 0, error %lu", what, GetLastError());
        DeleteObject(rgn);
        return;
    }
    if (sz > sizeof buf) {
        say("rgn %s: GetRandomRgn 1; GetRegionData needs %lu bytes (more than %lu): rectangles not listed", what, sz,
            (DWORD)sizeof buf);
        DeleteObject(rgn);
        return;
    }
    SetLastError(0);
    if (GetRegionData(rgn, sz, rd) != sz) {
        failf("rgn %s: GetRegionData(%lu) failed, error %lu", what, sz, GetLastError());
        DeleteObject(rgn);
        return;
    }
    say("rgn %s: GetRandomRgn 1, %lu rect(s), bound %ld,%ld-%ld,%ld (RGNDATAHEADER type %lu, size %lu)", what,
        rd->rdh.nCount, rd->rdh.rcBound.left, rd->rdh.rcBound.top, rd->rdh.rcBound.right, rd->rdh.rcBound.bottom,
        rd->rdh.iType, rd->rdh.dwSize);
    r = (RECT *)rd->Buffer;
    for (i = 0; i < rd->rdh.nCount && i < 32; i++)
        say("rgn %s: rect %lu: %ld,%ld-%ld,%ld", what, i, r[i].left, r[i].top, r[i].right, r[i].bottom);
    if (rd->rdh.nCount > 32) say("rgn %s: %lu more rect(s) not listed", what, rd->rdh.nCount - 32);
    DeleteObject(rgn);
}

/* ------------------------------------------------------ 7. timing */

static LARGE_INTEGER qpf;

static DWORD ns_each(LARGE_INTEGER a, LARGE_INTEGER b, DWORD calls)
{
    unsigned long long t = (unsigned long long)(b.QuadPart - a.QuadPart);
    if (!qpf.QuadPart) return 0;
    return (DWORD)(t * 1000000000ull / (unsigned long long)qpf.QuadPart / calls);
}

static void timing(HWND a, HDC dc)
{
    LARGE_INTEGER t0, t1;
    RECT r;
    POINT o;
    HRGN rgn;
    HANDLE dev;
    struct nv50_info info;
    static BYTE buf[8192];
    DWORD i, got, bad = 0;

    if (!QueryPerformanceFrequency(&qpf) || !qpf.QuadPart) {
        failf("time: QueryPerformanceFrequency failed, error %lu", GetLastError());
        return;
    }
    say("time: QueryPerformanceCounter at %lu Hz", (DWORD)qpf.QuadPart);

    step = "time GetClientRect";
    QueryPerformanceCounter(&t0);
    for (i = 0; i < TIMED_CALLS; i++) {
        GetClientRect(a, &r);
        o.x = o.y = 0;
        ClientToScreen(a, &o);
    }
    QueryPerformanceCounter(&t1);
    say("time GetClientRect+ClientToScreen: %lu ns each (%lu calls)", ns_each(t0, t1, TIMED_CALLS), (DWORD)TIMED_CALLS);

    step = "time GetRandomRgn";
    if (p_GetRandomRgn && (rgn = CreateRectRgn(0, 0, 0, 0)) != NULL) {
        QueryPerformanceCounter(&t0);
        for (i = 0; i < TIMED_CALLS; i++) {
            DWORD sz;
            if (p_GetRandomRgn(dc, rgn, SYSRGN) != 1) bad++;
            sz = GetRegionData(rgn, 0, NULL);
            if (!sz || sz > sizeof buf || GetRegionData(rgn, sz, (RGNDATA *)buf) != sz) bad++;
        }
        QueryPerformanceCounter(&t1);
        DeleteObject(rgn);
        say("time GetRandomRgn+GetRegionData (size and data): %lu ns each (%lu calls, %lu failed)", ns_each(t0, t1, TIMED_CALLS),
            (DWORD)TIMED_CALLS, bad);
        if (bad) failf("time GetRandomRgn+GetRegionData: %lu of %lu calls failed", bad, (DWORD)TIMED_CALLS);
    } else {
        say("time GetRandomRgn: skipped (%s)", p_GetRandomRgn ? "CreateRectRgn failed" : "no GetRandomRgn");
    }

    step = "time GET_INFO";
    dev = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (dev == INVALID_HANDLE_VALUE) {
        say("time GET_INFO: nv50core.vxd does not open (error %lu): skipped", GetLastError());
        return;
    }
    memset(&info, 0, sizeof info);
    if (!DeviceIoControl(dev, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &got, NULL)) {
        failf("time GET_INFO: DeviceIoControl failed, error %lu", GetLastError());
        CloseHandle(dev);
        return;
    }
    say("time GET_INFO: api %lu (this build %lu%s), chipset NV%lx, %lux%lux%lu", info.api_version,
        (DWORD)NV50CORE_API_VERSION, info.api_version == NV50CORE_API_VERSION ? "" : ", MISMATCH", info.chipset,
        info.fb_width, info.fb_height, info.fb_bpp);
    bad = 0;
    QueryPerformanceCounter(&t0);
    for (i = 0; i < TIMED_CALLS; i++)
        if (!DeviceIoControl(dev, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &got, NULL)) bad++;
    QueryPerformanceCounter(&t1);
    say("time GET_INFO (DeviceIoControl): %lu ns each (%lu calls, %lu failed)", ns_each(t0, t1, TIMED_CALLS),
        (DWORD)TIMED_CALLS, bad);
    if (bad) failf("time GET_INFO: %lu of %lu calls failed", bad, (DWORD)TIMED_CALLS);
    CloseHandle(dev);
}

/* ------------------------------------------------------------ main */

void __stdcall start(void)
{
    OSVERSIONINFOA v;
    WNDCLASSA wc;
    HDC sdc, dc;
    HWND w1, a, b;
    int chosen;
    char csd[140];

    inst = GetModuleHandleA(NULL);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    SetUnhandledExceptionFilter(fault_filter);
    outf = CreateFileA("C:\\GLPROBE.TXT", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    GetVersionExA(&v);
    printable(csd, v.szCSDVersion, 120);
    if (!GetSystemDirectoryA(sysdir, sizeof sysdir)) failf("GetSystemDirectory failed, error %lu", GetLastError());
    say("start: Windows %lu.%lu.%lu \"%s\" (platform %lu), system directory %s, results also in %s", v.dwMajorVersion,
        v.dwMinorVersion, v.dwBuildNumber & 0xFFFF, csd, v.dwPlatformId, sysdir,
        outf != INVALID_HANDLE_VALUE ? "C:\\GLPROBE.TXT" : "no file (C:\\GLPROBE.TXT not writable)");

    /* 1 */
    step = "files";
    probe_file("OPENGL32.DLL", gl_needles, (int)(sizeof gl_needles / sizeof gl_needles[0]));
    probe_file("GDI32.DLL", gdi_needles, (int)(sizeof gdi_needles / sizeof gdi_needles[0]));
    flush();

    /* 2 */
    step = "escapes";
    sdc = GetDC(NULL);
    if (!sdc) failf("esc: GetDC(NULL) failed, error %lu", GetLastError());
    else {
        say("esc: screen DC %dx%dx%d", GetDeviceCaps(sdc, HORZRES), GetDeviceCaps(sdc, VERTRES),
            GetDeviceCaps(sdc, BITSPIXEL) * GetDeviceCaps(sdc, PLANES));
        escapes(sdc, "screen DC");
        ReleaseDC(NULL, sdc);
    }
    flush();

    /* 3 */
    step = "registry";
    reg_dump(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Microsoft\\Windows\\CurrentVersion\\OpenGLdrivers", 1);
    reg_dump(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Microsoft\\Windows NT\\CurrentVersion\\OpenGLDrivers", 1);
    reg_dump(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Microsoft\\OpenGL", 1);
    step = "ini";
    ini_file("SYSTEM.INI");
    ini_file("WIN.INI");
    flush();

    /* 4, 5: a window as the games make it (CS_OWNDC, clipping styles) */
    memset(&wc, 0, sizeof wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "glprobe";
    if (!RegisterClassA(&wc)) failf("RegisterClass failed, error %lu", GetLastError());
    step = "pixel formats";
    w1 = make_window("glprobe pf", 0, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | WS_VISIBLE, 40, 40, 256, 192);
    if (w1) {
        pump(200);
        dc = GetDC(w1);
        if (!dc) failf("pf: GetDC(window) failed, error %lu", GetLastError());
        else {
            chosen = pixel_formats(dc);
            flush();
            step = "context";
            context(dc, chosen);
            ReleaseDC(w1, dc);
        }
        DestroyWindow(w1);
        pump(100);
    }
    flush();

    /* 6: A, and B (topmost) over A's right half, then its lower right quarter, then hidden */
    step = "regions";
    p_GetRandomRgn = (t_GetRandomRgn)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "GetRandomRgn");
    if (!p_GetRandomRgn) say("rgn: GDI32.DLL has no GetRandomRgn (error %lu)", GetLastError());
    else say("rgn: GetRandomRgn at %08lx", (DWORD)(UINT_PTR)p_GetRandomRgn);
    a = make_window("glprobe A", 0, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | WS_VISIBLE, 100, 100, 320, 240);
    b = make_window("glprobe B", WS_EX_TOPMOST | WS_EX_TOOLWINDOW, WS_POPUP | WS_BORDER | WS_VISIBLE, 260, 60, 320, 320);
    if (a) {
        pump(300);
        dc = GetDC(a);
        if (!dc) failf("rgn: GetDC(A) failed, error %lu", GetLastError());
        else {
            HDC wdc;
            rgn_dump(b ? "A right half covered, GetDC" : "A (no B), GetDC", a, dc);
            wdc = GetWindowDC(a);
            if (!wdc) failf("rgn: GetWindowDC(A) failed, error %lu", GetLastError());
            else {
                rgn_dump(b ? "A right half covered, GetWindowDC" : "A (no B), GetWindowDC", a, wdc);
                ReleaseDC(a, wdc);
            }
            if (b) {
                SetWindowPos(b, HWND_TOPMOST, 260, 220, 320, 200, SWP_NOACTIVATE);
                pump(300);
                rgn_dump("A lower right quarter covered, GetDC", a, dc);
                ShowWindow(b, SW_HIDE);
                pump(300);
                rgn_dump("A uncovered, GetDC", a, dc);
            }
            flush();
            /* 7 */
            timing(a, dc);
            ReleaseDC(a, dc);
        }
    } else {
        say("time: skipped (no window A)");
    }
    if (b) DestroyWindow(b);
    if (a) DestroyWindow(a);
    pump(100);
    if (glmod) FreeLibrary(glmod);

    step = "done";
    say("done: %d failure(s)", fails);
    flush();
    if (outf != INVALID_HANDLE_VALUE) CloseHandle(outf);
    ExitProcess(fails ? 1 : 0);
}
