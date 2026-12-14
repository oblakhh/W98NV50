/* SPDX-License-Identifier: MIT */
/*
 * crt.c - the few C library functions the shader compiler (shader/ir,
 * shader/frontend, shader/backend/nv50) needs inside nv50hal.dll, which
 * links no C runtime (hal32/design.md section 1).
 *
 * Not msvcrt.dll: this DLL's import table is in its shared data, patched
 * once, and msvcrt is loaded per process (at its preferred base usually,
 * but not by contract, and not at all in a process that links its C
 * runtime statically); kernel32 and user32 live in the shared arena at
 * one address for every process. GCC calls memset/memcpy/memmove/memcmp
 * on its own (struct zeroing and copies), so they are here too, and the
 * link uses -nodefaultlibs: until 2026-11-03 memset and memcmp came from
 * msvcrt.dll, and the second Direct3D process to start jumped through the
 * shared import table into unmapped memory in its ContextCreate, which
 * hung Windows (docs/history/hardware-2026-12-13.md).
 *
 * Memory comes from the calling process's heap: the compiler allocates
 * and frees within one call, and the HAL copies what it keeps (code into
 * the code buffer, program info into its shared cache) before the call
 * returns, so no pointer into one process's heap outlives it.
 */
#include <windows.h>
#include <stdarg.h>
#include <stddef.h>

void *malloc(size_t n)
{
    return HeapAlloc(GetProcessHeap(), 0, n ? n : 1);
}

void *calloc(size_t a, size_t b)
{
    size_t n = a * b;
    if (b && n / b != a) return NULL;
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1);
}

void *realloc(void *p, size_t n)
{
    if (!p) return malloc(n);
    if (!n) n = 1;
    return HeapReAlloc(GetProcessHeap(), 0, p, n);
}

void free(void *p)
{
    if (p) HeapFree(GetProcessHeap(), 0, p);
}

/* GCC would turn these loops back into calls to themselves */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

void *memset(void *d, int c, size_t n)
{
    unsigned char *dd = (unsigned char *)d;
    DWORD w = (unsigned char)c * 0x01010101u;
    while (n && ((DWORD)dd & 3)) { *dd++ = (unsigned char)c; n--; }
    for (; n >= 4; n -= 4, dd += 4) *(DWORD *)dd = w;
    while (n--) *dd++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    if ((((DWORD)dd | (DWORD)ss) & 3) == 0)
        for (; n >= 4; n -= 4, dd += 4, ss += 4) *(DWORD *)dd = *(const DWORD *)ss;
    while (n--) *dd++ = *ss++;
    return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    for (; n; n--, x++, y++)
        if (*x != *y) return *x < *y ? -1 : 1;
    return 0;
}

void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    if (dd < ss)
        while (n--) *dd++ = *ss++;
    else if (dd > ss)
        while (n--) dd[n] = ss[n];
    return d;
}

/* heapsort: no recursion, no extra memory */
static void swap_bytes(unsigned char *a, unsigned char *b, size_t n)
{
    while (n--) {
        unsigned char t = *a;
        *a++ = *b;
        *b++ = t;
    }
}

static void sift(unsigned char *base, size_t start, size_t end, size_t size, int (*cmp)(const void *, const void *))
{
    size_t root = start;
    while (2 * root + 1 <= end) {
        size_t child = 2 * root + 1, sw = root;
        if (cmp(base + sw * size, base + child * size) < 0) sw = child;
        if (child + 1 <= end && cmp(base + sw * size, base + (child + 1) * size) < 0) sw = child + 1;
        if (sw == root) return;
        swap_bytes(base + root * size, base + sw * size, size);
        root = sw;
    }
}

void qsort(void *b, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    unsigned char *base = (unsigned char *)b;
    size_t i, end;
    if (n < 2 || !size) return;
    for (i = (n - 2) / 2 + 1; i-- > 0;) sift(base, i, n - 1, size, cmp);
    for (end = n - 1; end > 0; end--) {
        swap_bytes(base, base + end * size, size);
        sift(base, 0, end - 1, size, cmp);
    }
}

/* vsnprintf for the compiler's diagnostics: %d %u %x %X %s %c %%, with
 * flags '-' and '0', a width and 'l'; floats (only the IR printer, not
 * linked here) print as '?'. Always terminates; returns the length it
 * would have written. */
int __ms_vsnprintf(char *out, size_t cap, const char *fmt, va_list ap)
{
    size_t n = 0;
#define PUT(ch) do { if (n + 1 < cap) out[n] = (ch); n++; } while (0)
    for (; *fmt; fmt++) {
        char num[24], *s;
        int left = 0, zero = 0, width = 0, len, i;
        num[0] = 0;
        unsigned long v;
        if (*fmt != '%') { PUT(*fmt); continue; }
        fmt++;
        for (;; fmt++) {
            if (*fmt == '-') left = 1;
            else if (*fmt == '0') zero = 1;
            else break;
        }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.') {                      /* precision: only skipped */
            fmt++;
            while (*fmt >= '0' && *fmt <= '9') fmt++;
        }
        while (*fmt == 'l' || *fmt == 'h' || *fmt == 'z') fmt++;
        s = num;
        switch (*fmt) {
        case 'd': {
            long x = va_arg(ap, long);
            int neg = x < 0;
            v = neg ? (unsigned long)-x : (unsigned long)x;
            i = 0;
            do { num[i++] = (char)('0' + v % 10); v /= 10; } while (v);
            if (neg) num[i++] = '-';
            num[i] = 0;
            break;
        }
        case 'u':
            v = va_arg(ap, unsigned long);
            i = 0;
            do { num[i++] = (char)('0' + v % 10); v /= 10; } while (v);
            num[i] = 0;
            break;
        case 'x':
        case 'X':
            v = va_arg(ap, unsigned long);
            i = 0;
            do { num[i++] = "0123456789abcdef0123456789ABCDEF"[(v & 15) + (*fmt == 'X' ? 16 : 0)]; v >>= 4; } while (v);
            num[i] = 0;
            break;
        case 's':
            s = va_arg(ap, char *);
            if (!s) s = "(null)";
            break;
        case 'c':
            num[0] = (char)va_arg(ap, int);
            num[1] = 0;
            break;
        case 'f':
        case 'g':
        case 'e':
            (void)va_arg(ap, double);
            num[0] = '?';
            num[1] = 0;
            break;
        case '%':
            num[0] = '%';
            num[1] = 0;
            break;
        default:
            num[0] = 0;
            if (!*fmt) fmt--;
            break;
        }
        if (s == num && *fmt != 'c' && *fmt != '%' && num[0] && *fmt != 'f' && *fmt != 'g' && *fmt != 'e') {
            /* digits were produced backwards */
            int a = 0, b = (int)lstrlenA(num) - 1;
            while (a < b) { char t = num[a]; num[a++] = num[b]; num[b--] = t; }
        }
        len = lstrlenA(s);
        if (!left) for (i = len; i < width; i++) PUT(zero ? '0' : ' ');
        for (i = 0; i < len; i++) PUT(s[i]);
        if (left) for (i = len; i < width; i++) PUT(' ');
    }
    if (cap) out[n < cap ? n : cap - 1] = 0;
#undef PUT
    return (int)n;
}
