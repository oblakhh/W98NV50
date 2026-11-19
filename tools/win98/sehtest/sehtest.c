/* SPDX-License-Identifier: MIT */
/*
 * sehtest.c - the HAL's structured-exception frame (hal32/seh.h,
 * stabilisation item 12, docs/history/plans/seh-plan.md section 8 step 0) in
 * an ordinary Win32 process: whether a fault reaches a frame of ours first,
 * whether KERNEL32's RtlUnwind and a jump (or a changed CONTEXT) bring the
 * thread back, and what is left afterwards.
 *
 *   sehtest        the jump variant: stage 4 is RtlUnwind, stage 5 jumps
 *                  to the trampoline's epilogue
 *   sehtest ctx    the context variant: no RtlUnwind; stage 5 sets EIP,
 *                  ESP, EAX, EDX in the CONTEXT and continues execution
 *
 * Cases, each logged before it runs (a hang names its case):
 *   1  a guarded call without a fault: the handler is not called
 *   2  kinds 1-5 caught and answered: read of 0x10, write of 0x10 (only if
 *      the read faulted), call of 0xFF0, integer division by zero, ud2;
 *      the code, EIP and address the log stage saw; the save area inside
 *      the guard reached the leave stage
 *   3  EBX, ESI, EDI, EBP, ESP and fs:[0] after a fault as before (marker
 *      values loaded around the guarded call in assembly)
 *   4  100 000 faults in a loop: ESP and fs:[0] unchanged, time per fault
 *   5  a fault in a second thread
 *   6  a guard inside a guard: the inner takes its fault, the outer the
 *      next
 *   7  IsBadReadPtr(1, 1) and lstrlenA(1) in a guarded body: KERNEL32's own
 *      frames (our handler not called)
 *   8  a frame below ours that passes the fault on: its handler sees the
 *      unwind once (jump variant; none in the context variant)
 *   9  RaiseException(0xE0000001) in a guard under an outer test frame
 *      that takes everything: ours passes it on and sees the unwind once,
 *      the leave stage runs once (jump variant)
 *  10  x87: a fault with two values on the x87 stack; afterwards the tags
 *      are empty, the control word is the one set before, 8 loads work
 *  11  a fault inside the log stage: stages 2 onwards still run
 *  12  a fault inside the answer stage: the answer is SEH_NOTHANDLED
 *  13  a fault inside stage 5's line: the resume happens at once
 * and the first bytes of KERNEL32's RtlUnwind (a `mov cl, n` / `jmp` there
 * would be a thunk to 16-bit code, docs/ddi/runtime.md section 10).
 *
 * Every line goes where the driver logs (common/tlog.h); failures contain
 * "FAIL"; the last line is "sehtest: done: N failure(s)".
 */
#include <windows.h>
#include "nv50core/types.h"
#include "../common/tlog.h"

static int fails, use_ctx, verbose = 1;
/* the faulting address, through a variable so GCC does not see a null-page access */
static volatile u32 *volatile bad10 = (volatile u32 *)0x10;

/* no C runtime: GCC turns zeroing loops into memset calls */
void *memset(void *d, int c, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    while (n--) *p++ = (BYTE)c;
    return d;
}

static void say(const char *fmt, ...)
{
    char buf[700];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    tlog_say("sehtest: ", buf);
}

static void check(BOOL ok, const char *fmt, ...)
{
    char buf[600];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    if (!ok) fails++;
    say("%s %s", ok ? "ok  " : "FAIL", buf);
}

/* ------------------------------------------------------------ the hooks */

struct st_entry {                       /* the layout of hal.h's struct hal_entry */
    const char *name;
    u32 (*fn)(void *d, u32 *save);
    u32 (*fault)(void *d);
    u32 no;
};

static volatile LONG n_calls, n_unwinds, n_leave, n_log, n_unwound, n_done;
static volatile LONG log_fault, answer_fault, done_fault;  /* the next such stage faults once */
static volatile u32 last_code, last_eip, last_addr, last_rw, last_save0, last_did, last_nested, last_xaddr, last_np;
struct hal_guard;
static void st_log(struct hal_guard *g, EXCEPTION_RECORD *r, CONTEXT *c);
static void st_leave(struct hal_guard *g);
static void st_done(struct hal_guard *g);
static void st_unwound(struct hal_guard *g);
static int st_resume_how(struct hal_guard *g, CONTEXT *c);
void __cdecl st_unwind(void *frame, void *rec);

#define SEH_LOG(g, rec, ctx) st_log((g), (EXCEPTION_RECORD *)(rec), (CONTEXT *)(ctx))
#define SEH_ANSWER(g) ((const struct st_entry *)(g)->e)->fault((g)->d)
#define SEH_LEAVE(g) st_leave(g)
#define SEH_UNWIND(g, rec) do { if (!use_ctx) st_unwind((g), (rec)); } while (0)
#define SEH_DONE(g) st_done(g)
#define SEH_RESUME(g, ctx) st_resume_how((g), (CONTEXT *)(ctx))
#define SEH_UNWOUND(g) st_unwound(g)
#include "seh.h"

u32 __cdecl st_run(struct hal_guard *g);
void __cdecl st_resume(struct hal_guard *g, u32 ret) __attribute__((noreturn));
void st_resume_ctx(void);
u32 __cdecl all_run(struct hal_guard *g);
void __cdecl all_resume(struct hal_guard *g, u32 ret) __attribute__((noreturn));
void all_resume_ctx(void);
u32 __cdecl pass_run(struct hal_guard *g);
void __cdecl pass_resume(struct hal_guard *g, u32 ret) __attribute__((noreturn));
void pass_resume_ctx(void);
int __cdecl st_handler(EXCEPTION_RECORD *rec, void *frame, CONTEXT *ctx, void *disp);
int __cdecl all_handler(EXCEPTION_RECORD *rec, void *frame, CONTEXT *ctx, void *disp);
int __cdecl pass_handler(EXCEPTION_RECORD *rec, void *frame, CONTEXT *ctx, void *disp);

/* ours, an outer test frame that takes everything, an inner one that
 * passes everything on */
__asm__(SEH_TRAMPOLINE_ASM("_st_run", "_st_resume", "_st_resume_ctx", "_st_handler"));
__asm__(SEH_TRAMPOLINE_ASM("_all_run", "_all_resume", "_all_resume_ctx", "_all_handler"));
__asm__(SEH_TRAMPOLINE_ASM("_pass_run", "_pass_resume", "_pass_resume_ctx", "_pass_handler"));
__asm__(SEH_UNWIND_ASM("_st_unwind"));

static void st_log(struct hal_guard *g, EXCEPTION_RECORD *r, CONTEXT *c)
{
    __sync_fetch_and_add(&n_log, 1);
    if (log_fault && __sync_lock_test_and_set(&log_fault, 0)) (void)*bad10;  /* case 11 */
    last_code = r->ExceptionCode;
    last_eip = c->Eip;
    last_xaddr = (u32)r->ExceptionAddress;
    last_np = r->NumberParameters;
    last_rw = r->NumberParameters >= 2 ? r->ExceptionInformation[0] : ~0u;
    last_addr = r->NumberParameters >= 2 ? r->ExceptionInformation[1] : ~0u;
    if (verbose)
        say("  handler: %s: code %08lx flags %lx at eip %08lx (record %08lx), %lu parameter(s) %s %08lx, esp %08lx; "
            "frame %08lx, fs:0 chain head in the handler %08lx",
            ((const struct st_entry *)g->e)->name, r->ExceptionCode, r->ExceptionFlags, c->Eip,
            (DWORD)r->ExceptionAddress, r->NumberParameters, last_rw == 0 ? "read of" : last_rw == 1 ? "write of" : "-",
            last_addr, c->Esp,
            (DWORD)g, ({ DWORD f; __asm__ volatile("movl %%fs:0, %0" : "=r"(f)); f; }));
}

static void st_leave(struct hal_guard *g)
{
    __sync_fetch_and_add(&n_leave, 1);
    last_save0 = g->save[0];
    last_did = g->did;
    last_nested = g->nested;
}

static void st_done(struct hal_guard *g)
{
    __sync_fetch_and_add(&n_done, 1);
    last_did = g->did;
    last_nested = g->nested;
    if (done_fault && __sync_lock_test_and_set(&done_fault, 0)) (void)*bad10;  /* case 13 */
}

static void st_unwound(struct hal_guard *g)
{
    (void)g;
    __sync_fetch_and_add(&n_unwound, 1);
}

static int st_resume_how(struct hal_guard *g, CONTEXT *c)
{
    if (use_ctx) {
        c->Eip = (DWORD)st_resume_ctx;
        c->Esp = g->esp;
        c->Eax = g->ret;
        c->Edx = (DWORD)g;
        c->EFlags &= ~0x400ul;          /* DF */
        return SEH_CONTINUE;
    }
    st_resume(g, g->ret);
    return SEH_PASS;                    /* not reached */
}

int __cdecl st_handler(EXCEPTION_RECORD *rec, void *frame, CONTEXT *ctx, void *disp)
{
    (void)disp;
    __sync_fetch_and_add(&n_calls, 1);
    if (rec->ExceptionFlags & (SEH_X_UNWINDING | SEH_X_EXIT_UNWIND)) __sync_fetch_and_add(&n_unwinds, 1);
    return seh_dispatch((struct hal_guard *)frame, rec->ExceptionCode, rec->ExceptionFlags, rec, ctx);
}

/* the outer test frame: takes every exception (unwind and jump, or the context) */
static volatile LONG n_all;
static volatile u32 all_code;
int __cdecl all_handler(EXCEPTION_RECORD *rec, void *frame, CONTEXT *ctx, void *disp)
{
    struct hal_guard *g = (struct hal_guard *)frame;
    (void)disp;
    if (rec->ExceptionFlags & (SEH_X_UNWINDING | SEH_X_EXIT_UNWIND)) return SEH_PASS;
    __sync_fetch_and_add(&n_all, 1);
    all_code = rec->ExceptionCode;
    if (use_ctx) {
        ctx->Eip = (DWORD)all_resume_ctx;
        ctx->Esp = g->esp;
        ctx->Eax = 0xA11;
        ctx->Edx = (DWORD)g;
        ctx->EFlags &= ~0x400ul;
        return SEH_CONTINUE;
    }
    st_unwind(g, rec);
    all_resume(g, 0xA11);
    return SEH_PASS;                    /* not reached */
}

/* the inner test frame: passes everything on, counts what it sees */
static volatile LONG n_pass, n_pass_unwind;
int __cdecl pass_handler(EXCEPTION_RECORD *rec, void *frame, CONTEXT *ctx, void *disp)
{
    (void)frame; (void)ctx; (void)disp;
    if (rec->ExceptionFlags & (SEH_X_UNWINDING | SEH_X_EXIT_UNWIND)) __sync_fetch_and_add(&n_pass_unwind, 1);
    else __sync_fetch_and_add(&n_pass, 1);
    return SEH_PASS;
}

/* ------------------------------------------------------------ bodies */

static u32 answer_of(void *d) { return *(const u32 *)d; }
static u32 answer_faults(void *d)
{
    (void)d;
    return *bad10;       /* case 12 */
}

static u32 body_ok(void *d, u32 *save) { save[0] = 0x5AFE0000; return *(const u32 *)d + 1; }
static u32 body_read(void *d, u32 *save) { (void)d; save[0] = 0x5AFE0001; return *bad10; }
static u32 body_write(void *d, u32 *save) { (void)d; save[0] = 0x5AFE0002; *bad10 = 0; return 0; }
static u32 body_call(void *d, u32 *save)
{
    (void)d;
    save[0] = 0x5AFE0003;
    ((void (*)(void))(uptr)0xFF0)();
    return 0;
}
static u32 body_div(void *d, u32 *save)
{
    (void)d;
    save[0] = 0x5AFE0004;
    __asm__ volatile("xorl %%ecx, %%ecx\n\tmovl $1, %%eax\n\txorl %%edx, %%edx\n\tdivl %%ecx" : : : "eax", "ecx", "edx");
    return 0;
}
static u32 body_ud2(void *d, u32 *save) { (void)d; save[0] = 0x5AFE0005; __asm__ volatile("ud2"); return 0; }
static u32 body_fpu(void *d, u32 *save)
{
    (void)d;
    save[0] = 0x5AFE000A;
    __asm__ volatile("fld1\n\tfld1\n\tmovl (%0), %%eax" : : "r"(bad10) : "eax", "memory");
    return 0;
}
static u32 body_kernel32(void *d, u32 *save)
{
    u32 *out = (u32 *)d;
    save[0] = 0x5AFE0007;
    out[1] = (u32)IsBadReadPtr((const void *)1, 1);
    out[2] = (u32)lstrlenA((LPCSTR)1);
    return 0x7;
}
static u32 body_raise(void *d, u32 *save)
{
    (void)d;
    save[0] = 0x5AFE0009;
    RaiseException(0xE0000001, 0, 0, NULL);
    return 0x99;
}

static const struct st_entry E_ok = { "ok", body_ok, answer_of, 0 };
static const struct st_entry E_kind[6] = {
    { "none", body_ok, answer_of, 0 },
    { "read of 0x10", body_read, answer_of, 1 },
    { "write of 0x10", body_write, answer_of, 2 },
    { "call of 0xFF0", body_call, answer_of, 3 },
    { "division by zero", body_div, answer_of, 4 },
    { "ud2", body_ud2, answer_of, 5 },
};
static const struct st_entry E_fpu = { "x87", body_fpu, answer_of, 10 };
static const struct st_entry E_k32 = { "kernel32", body_kernel32, answer_of, 7 };
static const struct st_entry E_raise = { "raise", body_raise, answer_of, 9 };
static const struct st_entry E_badanswer = { "read, the answer faults", body_read, answer_faults, 12 };

/* a guarded call of e with data d (hal_call's part) */
static u32 guarded(const struct st_entry *e, void *d)
{
    struct hal_guard g;
    g.e = e;
    g.d = d;
    g.stage = 0;
    g.save[0] = 0;
    g.did = g.nested = g.code = 0;
    g.ret = 0;
    return st_run(&g);
}

static u32 fs0(void)
{
    u32 f;
    __asm__ volatile("movl %%fs:0, %0" : "=r"(f));
    return f;
}

static u32 esp_now(void)
{
    u32 s;
    __asm__ volatile("movl %%esp, %0" : "=r"(s));
    return s;
}

/* case 3: markers in EBX, ESI, EDI, EBP around a guarded call; rc[]:
 * 0 ESP before, 1 fs:[0] before, 2 ESP after, 3 EBX, 4 ESI, 5 EDI, 6 EBP,
 * 7 fs:[0] after, 8 EAX (the answer) */
u32 rc[9];
u32 __cdecl regs_around(struct hal_guard *g);
__asm__("    .text\n"
        "    .globl _regs_around\n"
        "_regs_around:\n"
        "    pushl %ebp\n"
        "    pushl %ebx\n"
        "    pushl %esi\n"
        "    pushl %edi\n"
        "    movl 20(%esp), %eax\n"
        "    movl %esp, _rc\n"
        "    movl %fs:0, %ecx\n"
        "    movl %ecx, _rc+4\n"
        "    movl $0x11111111, %ebx\n"
        "    movl $0x22222222, %esi\n"
        "    movl $0x33333333, %edi\n"
        "    movl $0x44444444, %ebp\n"
        "    pushl %eax\n"
        "    call _st_run\n"
        "    addl $4, %esp\n"
        "    movl %esp, _rc+8\n"
        "    movl %ebx, _rc+12\n"
        "    movl %esi, _rc+16\n"
        "    movl %edi, _rc+20\n"
        "    movl %ebp, _rc+24\n"
        "    movl %fs:0, %ecx\n"
        "    movl %ecx, _rc+28\n"
        "    movl %eax, _rc+32\n"
        "    movl _rc, %esp\n"          /* whatever came back */
        "    popl %edi\n"
        "    popl %esi\n"
        "    popl %ebx\n"
        "    popl %ebp\n"
        "    ret\n");

/* ------------------------------------------------------------ cases */

static BOOL read_faults;

static void case_kinds(void)
{
    static const u32 codes[6] = { 0, 0xC0000005, 0xC0000005, 0xC0000005, 0xC0000094, 0xC000001D };
    int k;
    for (k = 1; k <= 5; k++) {
        u32 ans = 0xA000 + (u32)k, r, before = (u32)n_leave, f0 = fs0();
        if (k == 2 && !read_faults) {
            check(FALSE, "2: kind 2 (write of 0x10) not run: the read of 0x10 did not fault");
            continue;
        }
        say("case 2, kind %d: %s", k, E_kind[k].name);
        last_code = last_eip = last_addr = 0;
        r = guarded(&E_kind[k], &ans);
        if (k == 1) read_faults = r == ans;
        check(r == ans && last_code == codes[k] && (u32)n_leave == before + 1 && last_save0 == 0x5AFE0000u + (u32)k &&
                  fs0() == f0,
              "2: kind %d (%s): answer %08lx (want %08lx), code %08lx (want %08lx), eip %08lx, %s %08lx; leave ran %lu "
              "time(s), the save area held %08lx; fs:0 %08lx -> %08lx",
              k, E_kind[k].name, r, ans, last_code, codes[k], last_eip,
              last_rw == 0 ? "read of" : last_rw == 1 ? "write of" : "info", last_addr, (u32)n_leave - before,
              last_save0, f0, fs0());
        /* Windows 98's access violation record carries no parameters (no
         * read/write flag, no address; 2026-11-14): information, not a check */
        if (k <= 2)
            say("info: kind %d: the record has %lu parameter(s) (%08lx %08lx)%s", k, last_np, last_rw, last_addr,
                last_np >= 2 && last_addr == 0x10 && last_rw == (u32)(k - 1) ? ": the access type and address"
                                                                             : ": not this access");
        if (k == 3) check(last_eip == 0xFF0, "2: kind 3: eip %08lx (want 00000ff0, outside any module)", last_eip);
    }
}

static void case_regs(void)
{
    struct hal_guard g;
    u32 ans = 0xA0003;
    say("case 3: registers and fs:0 around a fault");
    g.e = &E_kind[1];
    g.d = &ans;
    g.stage = 0;
    g.save[0] = 0;
    g.did = g.nested = 0;
    regs_around(&g);
    check(rc[2] == rc[0] && rc[7] == rc[1] && rc[3] == 0x11111111 && rc[4] == 0x22222222 && rc[5] == 0x33333333 &&
              rc[6] == 0x44444444 && rc[8] == ans,
          "3: after a fault: esp %08lx (before %08lx), ebx %08lx esi %08lx edi %08lx ebp %08lx (markers 11111111 22222222 "
          "33333333 44444444), fs:0 %08lx (before %08lx), eax %08lx (the answer %08lx)",
          rc[2], rc[0], rc[3], rc[4], rc[5], rc[6], rc[7], rc[1], rc[8], ans);
    g.e = &E_ok;
    g.stage = 0;
    regs_around(&g);
    check(rc[2] == rc[0] && rc[7] == rc[1] && rc[3] == 0x11111111 && rc[4] == 0x22222222 && rc[5] == 0x33333333 &&
              rc[6] == 0x44444444 && rc[8] == ans + 1,
          "3: without a fault: esp %08lx (before %08lx), ebx %08lx esi %08lx edi %08lx ebp %08lx, fs:0 %08lx (before "
          "%08lx), eax %08lx",
          rc[2], rc[0], rc[3], rc[4], rc[5], rc[6], rc[7], rc[1], rc[8]);
}

static void case_loop(void)
{
    LARGE_INTEGER f, t0, t1;
    u32 i, n = 100000, bad = 0, sp0, sp1, f0, f1, ans = 0xA0004, ok_ns, c0 = (u32)n_calls;
    DWORD k0, k1;
    say("case 4: %lu faults in a loop", n);
    verbose = 0;
    QueryPerformanceFrequency(&f);
    sp0 = esp_now();
    f0 = fs0();
    k0 = GetTickCount();
    QueryPerformanceCounter(&t0);
    for (i = 0; i < n; i++)
        if (guarded(&E_kind[1], &ans) != ans) bad++;
    QueryPerformanceCounter(&t1);
    k1 = GetTickCount();
    sp1 = esp_now();
    f1 = fs0();
    verbose = 1;
    check(!bad && sp0 == sp1 && f0 == f1,
          "4: %lu faults, %lu wrong answers; esp %08lx -> %08lx, fs:0 %08lx -> %08lx; %lu ms (GetTickCount %lu ms): %lu ns "
          "a fault; handler calls %lu",
          n, bad, sp0, sp1, f0, f1, (DWORD)((t1.QuadPart - t0.QuadPart) * 1000 / f.QuadPart), k1 - k0,
          (DWORD)((t1.QuadPart - t0.QuadPart) * 1000000000ull / f.QuadPart / n), (u32)n_calls - c0);
    QueryPerformanceCounter(&t0);
    for (i = 0; i < 1000000; i++) guarded(&E_ok, &ans);
    QueryPerformanceCounter(&t1);
    ok_ns = (u32)((t1.QuadPart - t0.QuadPart) * 1000000000ull / f.QuadPart / 10000);
    say("info: 1000000 guarded calls without a fault: %lu.%02lu ns a call (the guard, the trampoline and the body)",
        ok_ns / 100, ok_ns % 100);
}

static volatile u32 thr_r1, thr_r2, thr_tid;
static DWORD WINAPI thread_proc(LPVOID p)
{
    u32 ans = 0xA0005;
    (void)p;
    thr_tid = GetCurrentThreadId();
    thr_r1 = guarded(&E_kind[1], &ans);
    thr_r2 = guarded(&E_ok, &ans);
    return 0;
}

static void case_thread(void)
{
    DWORD tid;
    HANDLE h;
    say("case 5: a fault in a second thread");
    h = CreateThread(NULL, 0, thread_proc, NULL, 0, &tid);
    if (!h) {
        check(FALSE, "5: CreateThread (error %lu)", GetLastError());
        return;
    }
    if (WaitForSingleObject(h, 10000) != WAIT_OBJECT_0) {
        check(FALSE, "5: the thread did not end in 10 s");
        return;
    }
    CloseHandle(h);
    check(thr_r1 == 0xA0005 && thr_r2 == 0xA0006, "5: thread %08lx (main %08lx): fault answer %08lx, then %08lx",
          thr_tid, GetCurrentThreadId(), thr_r1, thr_r2);
}

static volatile u32 inner_r;
static u32 body_outer(void *d, u32 *save)
{
    u32 ans = 0xB1;
    (void)d;
    save[0] = 0x5AFE0006;
    inner_r = guarded(&E_kind[1], &ans);
    return *bad10;
}
static const struct st_entry E_outer = { "outer", body_outer, answer_of, 6 };

static void case_nested(void)
{
    u32 ans = 0xB2, r, f0 = fs0(), before = (u32)n_leave;
    say("case 6: a guard inside a guard");
    inner_r = 0;
    r = guarded(&E_outer, &ans);
    check(inner_r == 0xB1 && r == 0xB2 && (u32)n_leave == before + 2 && fs0() == f0,
          "6: the inner answer %08lx (want 000000b1), the outer %08lx (want 000000b2), leave %lu time(s), fs:0 %08lx -> "
          "%08lx",
          inner_r, r, (u32)n_leave - before, f0, fs0());
}

static void case_kernel32(void)
{
    u32 out[3] = { 0, 0xEEEE, 0xEEEE }, r, c0 = (u32)n_calls;
    say("case 7: IsBadReadPtr(1, 1) and lstrlenA(1) inside a guard");
    r = guarded(&E_k32, out);
    check(r == 0x7 && (u32)n_calls == c0,
          "7: IsBadReadPtr(1, 1) = %lu, lstrlenA(1) = %lu, the body returned %lx; our handler called %lu time(s) "
          "(KERNEL32's own frames take them: 0)",
          out[1], out[2], r, (u32)n_calls - c0);
}

/* case 8: our guard around an inner pass frame around kind 1 */
static u32 body_passframe(void *d, u32 *save)
{
    struct hal_guard p;
    (void)d;
    save[0] = 0x5AFE0008;
    p.e = &E_kind[1];
    p.d = NULL;
    p.stage = 0;
    return pass_run(&p);
}
static const struct st_entry E_passframe = { "a pass frame inside", body_passframe, answer_of, 8 };

static void case_unwind_below(void)
{
    u32 ans = 0xB8, r, f0 = fs0(), p0 = (u32)n_pass, pu0 = (u32)n_pass_unwind;
    say("case 8: a frame below ours that passes the fault on");
    r = guarded(&E_passframe, &ans);
    check(r == ans && (u32)n_pass == p0 + 1 && (u32)n_pass_unwind == pu0 + (use_ctx ? 0 : 1) && fs0() == f0,
          "8: answer %08lx; the inner frame saw the fault %lu time(s), the unwind %lu time(s) (want %d); fs:0 %08lx -> %08lx",
          r, (u32)n_pass - p0, (u32)n_pass_unwind - pu0, use_ctx ? 0 : 1, f0, fs0());
}

/* case 9: an outer test frame (takes everything) around our guard around RaiseException */
static u32 body_guard_raise(void *d, u32 *save)
{
    u32 ans = 0xB9;
    (void)d;
    save[0] = 0x5AFE0019;
    return guarded(&E_raise, &ans);
}
static const struct st_entry E_guard_raise = { "our guard around RaiseException", body_guard_raise, answer_of, 19 };

static void case_raise(void)
{
    struct hal_guard a;
    u32 r, f0 = fs0(), l0 = (u32)n_leave, u0 = (u32)n_unwound, uw0 = (u32)n_unwinds, a0 = (u32)n_all;
    say("case 9: RaiseException(0xE0000001) in our guard under an outer frame that takes everything");
    a.e = &E_guard_raise;
    a.d = NULL;
    a.stage = 0;
    r = all_run(&a);
    check(r == 0xA11 && (u32)n_all == a0 + 1 && all_code == 0xE0000001 && fs0() == f0 &&
              (u32)n_unwound == u0 + (use_ctx ? 0 : 1) && (u32)n_leave == l0 + (use_ctx ? 0 : 1) &&
              (u32)n_unwinds == uw0 + (use_ctx ? 0 : 1),
          "9: the outer frame took code %08lx (%lu time(s)) and returned %08lx; our handler saw the unwind %lu time(s), "
          "logged it %lu, the leave stage ran %lu time(s) (want %d); fs:0 %08lx -> %08lx",
          all_code, (u32)n_all - a0, r, (u32)n_unwinds - uw0, (u32)n_unwound - u0, (u32)n_leave - l0, use_ctx ? 0 : 1,
          f0, fs0());
}

static void case_x87(void)
{
    u32 env[7], ans = 0xBA, r, sum = 0;
    u16 cw0, cw = 0x007F, sw = 0;
    say("case 10: x87 after a fault with two values on its stack");
    __asm__ volatile("fnstcw %0" : "=m"(cw0));
    __asm__ volatile("fldcw %0\n\tfnclex" : : "m"(cw));
    r = guarded(&E_fpu, &ans);
    __asm__ volatile("fnstenv %0\n\tfldcw %0" : "=m"(env) : : "memory");    /* fnstenv masks everything: back */
    __asm__ volatile("fld1\n\tfld1\n\tfld1\n\tfld1\n\tfld1\n\tfld1\n\tfld1\n\tfld1\n\t"
                     "faddp\n\tfaddp\n\tfaddp\n\tfaddp\n\tfaddp\n\tfaddp\n\tfaddp\n\t"
                     "fistpl %0\n\tfnstsw %1"
                     : "=m"(sum), "=m"(sw)
                     :
                     : "memory");
    __asm__ volatile("fnclex\n\tfldcw %0" : : "m"(cw0));
    check(r == ans && (env[2] & 0xFFFF) == 0xFFFF && (env[0] & 0x0F3F) == (cw & 0x0F3F) && sum == 8 && !(sw & 0x41),
          "10: answer %08lx; after it the tag word %04lx (want ffff: all empty), control word %04lx (set %04x), status "
          "%04lx; 8 loads summed to %lu (want 8), status after %04x (stack fault and invalid clear)",
          r, env[2] & 0xFFFF, env[0] & 0xFFFF, cw, env[1] & 0xFFFF, sum, sw);
}

static void case_log_fault(void)
{
    u32 ans = 0xBB, r, l0 = (u32)n_leave, d0 = (u32)n_done;
    say("case 11: a fault inside the log stage");
    log_fault = 1;
    r = guarded(&E_kind[1], &ans);
    check(r == ans && (u32)n_leave == l0 + 1 && (u32)n_done == d0 + 1 && !(last_did & SEH_D_LOGGED) && last_nested == 1,
          "11: answer %08lx; leave %lu, line %lu; stages done %lx (logged bit clear), nested faults %lu", r,
          (u32)n_leave - l0, (u32)n_done - d0, last_did, last_nested);
}

static void case_answer_fault(void)
{
    u32 ans = 0xBC, r, l0 = (u32)n_leave;
    say("case 12: a fault inside the answer stage");
    r = guarded(&E_badanswer, &ans);
    check(r == SEH_NOTHANDLED && (u32)n_leave == l0 + 1 && !(last_did & SEH_D_ANSWERED) && last_nested == 1,
          "12: answer %08lx (want %08lx, nothing written), leave %lu, stages done %lx, nested faults %lu", r,
          (u32)SEH_NOTHANDLED, (u32)n_leave - l0, last_did, last_nested);
}

static void case_done_fault(void)
{
    u32 ans = 0xBD, r, f0 = fs0();
    say("case 13: a fault inside stage 5's line");
    done_fault = 1;
    r = guarded(&E_kind[1], &ans);
    check(r == ans && fs0() == f0, "13: answer %08lx; fs:0 %08lx -> %08lx", r, f0, fs0());
}

static void rtlunwind_bytes(void)
{
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    const BYTE *p = k ? (const BYTE *)(void *)GetProcAddress(k, "RtlUnwind") : NULL;
    char hex[200];
    int i, n = 0;
    if (!p) {
        check(FALSE, "RtlUnwind: not found in KERNEL32");
        return;
    }
    for (i = 0; i < 48; i++) n += wsprintfA(hex + n, "%02x", p[i]);
    say("info: KERNEL32 %08lx, RtlUnwind at %08lx: %s", (DWORD)k, (DWORD)p, hex);
}

void WINAPI start(void)
{
    const char *cl = GetCommandLineA();
    int n = lstrlenA(cl);
    u32 ans = 0xA0000, r;
    use_ctx = n >= 3 && lstrcmpiA(cl + n - 3, "ctx") == 0;
    say("start: pid %08lx tid %08lx, the %s variant; fs:0 %08lx, esp %08lx", GetCurrentProcessId(),
        GetCurrentThreadId(), use_ctx ? "context" : "RtlUnwind-and-jump", fs0(), esp_now());
    rtlunwind_bytes();
    say("case 1: a guarded call without a fault");
    r = guarded(&E_ok, &ans);
    check(r == ans + 1 && !n_calls, "1: returned %08lx (want %08lx), handler calls %lu", r, ans + 1, (u32)n_calls);
    case_kinds();
    case_regs();
    case_thread();
    case_nested();
    case_kernel32();
    case_unwind_below();
    case_raise();
    case_x87();
    case_loop();
    case_log_fault();
    case_answer_fault();
    case_done_fault();
    say("done: %d failure(s)", fails);
    ExitProcess(fails ? 1 : 0);
}
