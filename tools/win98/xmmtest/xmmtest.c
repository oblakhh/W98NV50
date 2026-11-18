/* SPDX-License-Identifier: MIT */
/* xmmtest.exe - does Win98 keep a thread's SSE state across task switches?
 *
 * Before the HAL is built for SSE2 (docs/toolchain.md "SSE2"), check on the
 * target (the VM with an SSE2 CPU model, later bare metal):
 *   - CPUID reports SSE and SSE2;
 *   - the OS has set CR4.OSFXSR (otherwise the first SSE instruction faults:
 *     the process dies here, which is the answer too);
 *   - four threads, each with its own xmm0..xmm7 pattern and MXCSR rounding
 *     mode, yield to each other thousands of times and every one finds its
 *     registers intact afterwards (FXSAVE/FXRSTOR per thread);
 *   - an SSE2 integer instruction (paddd) runs.
 * Built without -msse, so the compiler never touches XMM itself: all XMM
 * use is in the asm blocks. Results: the console and where the driver
 * logs (common/tlog.h: port 0xE9 in the VM, the VxD's ring on a PC);
 * exit code 0 = all good. CRT-free like nvinfo. */
#include <windows.h>
#include "../common/tlog.h"

static void out(const char *s)
{
    DWORD n;
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    tlog_say("xmmtest: ", s);
    if (h != INVALID_HANDLE_VALUE && h != NULL) { WriteFile(h, s, lstrlenA(s), &n, NULL); WriteFile(h, "\r\n", 2, &n, NULL); }
}

#define NTHREADS 4
#define ROUNDS   4000
static volatile LONG bad[NTHREADS], done_rounds[NTHREADS];

static DWORD WINAPI worker(LPVOID arg)
{
    DWORD id = (DWORD)arg, i, k, mx_in, mx_out;
    static __attribute__((aligned(16))) DWORD pat[NTHREADS][32], got[NTHREADS][32];
    DWORD *p = pat[id], *g = got[id];
    for (k = 0; k < 32; k++) p[k] = 0x11111111u * (id + 1) + k * 0x01010101u;
    mx_in = 0x1f80u | (id << 13);       /* all exceptions masked, rounding mode = id */
    __asm__ volatile("ldmxcsr %0" : : "m"(mx_in));
    __asm__ volatile("movdqa 0(%0),%%xmm0\n movdqa 16(%0),%%xmm1\n movdqa 32(%0),%%xmm2\n movdqa 48(%0),%%xmm3\n"
                     "movdqa 64(%0),%%xmm4\n movdqa 80(%0),%%xmm5\n movdqa 96(%0),%%xmm6\n movdqa 112(%0),%%xmm7"
                     : : "r"(p) : "memory");
    for (i = 0; i < ROUNDS; i++) {
        if (i & 1) Sleep(0); else { volatile DWORD spin; for (spin = 0; spin < 2000; spin++) {} }
        __asm__ volatile("movdqa %%xmm0,0(%0)\n movdqa %%xmm1,16(%0)\n movdqa %%xmm2,32(%0)\n movdqa %%xmm3,48(%0)\n"
                         "movdqa %%xmm4,64(%0)\n movdqa %%xmm5,80(%0)\n movdqa %%xmm6,96(%0)\n movdqa %%xmm7,112(%0)\n"
                         "stmxcsr %1" : : "r"(g), "m"(mx_out) : "memory");
        for (k = 0; k < 32; k++) if (g[k] != p[k]) { bad[id]++; break; }
        if ((mx_out & 0xffbfu) != (mx_in & 0xffbfu)) bad[id]++;     /* bit 6 (DAZ) may read either way */
        done_rounds[id]++;
    }
    return 0;
}

void __stdcall start(void)
{
    char buf[200];
    DWORD a, b, c, d, i, total = 0;
    HANDLE th[NTHREADS];
    UINT rc = 0;
    static __attribute__((aligned(16))) DWORD v1[4] = { 1, 2, 3, 0x7fffffff }, v2[4] = { 10, 20, 30, 1 }, r[4];

    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    wsprintfA(buf, "CPUID 1: eax %08lx edx %08lx ecx %08lx: SSE %s, SSE2 %s, SSE3 %s", a, d, c,
              d & (1u << 25) ? "yes" : "no", d & (1u << 26) ? "yes" : "no", c & 1u ? "yes" : "no");
    out(buf);
    if (!(d & (1u << 26))) { out("no SSE2: nothing more to test"); ExitProcess(2); }
    __asm__ volatile("movdqa %1,%%xmm0\n paddd %2,%%xmm0\n movdqa %%xmm0,%0" : "=m"(r) : "m"(v1), "m"(v2) : "memory");
    wsprintfA(buf, "paddd: %lu %lu %lu %08lx (want 11 22 33 80000000)", r[0], r[1], r[2], r[3]);
    out(buf);
    if (r[0] != 11 || r[1] != 22 || r[2] != 33 || r[3] != 0x80000000u) rc = 1;
    for (i = 0; i < NTHREADS; i++) th[i] = CreateThread(NULL, 0, worker, (LPVOID)i, 0, &a);
    WaitForMultipleObjects(NTHREADS, th, TRUE, 120000);
    for (i = 0; i < NTHREADS; i++) {
        wsprintfA(buf, "thread %lu: %ld rounds, %ld with XMM or MXCSR changed", i, done_rounds[i], bad[i]);
        out(buf);
        total += bad[i];
        if (done_rounds[i] != ROUNDS) rc = 1;
    }
    if (total) rc = 1;
    out(rc ? "done: FAIL" : "done: ok, the thread's SSE state survives task switches");
    ExitProcess(rc);
}
