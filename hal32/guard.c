/*
 * guard.c - the structured-exception frame around every HAL entry point
 * (stabilisation item 12, docs/plans/seh-plan.md section 5): hal_call,
 * the trampoline, the handler's Windows side and the switches. The
 * portable part (the guard record, the stage machine, the budgets) is
 * seh.h, tested on the host (hal32/tests/test_seh.c) and in an ordinary
 * process (tools/win98/sehtest).
 *
 * Every callback the HAL hands the runtime is a HAL_ENTRY (hal.h): it
 * calls hal_call, which links a frame at fs:[0] (hal_guard_run, below)
 * around the entry's hal_enter, body and hal_leave. A fault inside reaches
 * our handler first (sehtest, 2026-11-14), which in this order logs it
 * (rule 7), writes the entry's fault answer into the callback's data,
 * gives back what the entry held (hal_leave_fault: unkicked words dropped,
 * state emitted again, the lock given back), unwinds the frames below with
 * KERNEL32's RtlUnwind and resumes in the trampoline, which returns the
 * answer to the runtime as if the callback had returned it. Nothing here
 * sleeps, thunks to 16-bit code, shows a dialog or terminates anything.
 *
 * Not covered by construction: a fault in ring 0 (inside a VxD call), a
 * stack that is gone, memory overwritten before the fault, a hang without
 * a fault (the lock's 3 s line and the fence timeouts are for those).
 */
#include "hal.h"

SASSERT(HAL_SAVE == 4, save_size);

DWORD hal_seh_off;
DWORD hal_fault_hr;

/* the global record of faults (hal_lock_report's line) */
DWORD hal_faults, hal_fault_last_pid, hal_fault_last_eip;
const char *hal_fault_last_what;

struct hal_guard;
static void g_log(struct hal_guard *g, EXCEPTION_RECORD *r, CONTEXT *c);
static DWORD g_answer(struct hal_guard *g);
static void g_leave(struct hal_guard *g);
static void g_done(struct hal_guard *g);
static void g_unwound(struct hal_guard *g);
void __cdecl hal_rtl_unwind(void *frame, void *rec);
void __cdecl hal_guard_resume(struct hal_guard *g, DWORD ret) __attribute__((noreturn));

#define SEH_LOG(g, rec, ctx) g_log((g), (EXCEPTION_RECORD *)(rec), (CONTEXT *)(ctx))
#define SEH_ANSWER(g) g_answer(g)
#define SEH_LEAVE(g) g_leave(g)
#define SEH_UNWIND(g, rec) hal_rtl_unwind((g), (rec))
#define SEH_DONE(g) g_done(g)
#define SEH_RESUME(g, ctx) (hal_guard_resume((g), (g)->ret), SEH_PASS)
#define SEH_UNWOUND(g) g_unwound(g)
#include "seh.h"

SASSERT(SEH_SAVE == HAL_SAVE, seh_save);
SASSERT(offsetof(struct hal_entry, fn) == SEH_ENTRY_FN_OFF, entry_fn);

DWORD __cdecl hal_guard_run(struct hal_guard *g);
int __cdecl hal_seh_handler(EXCEPTION_RECORD *rec, void *frame, CONTEXT *ctx, void *disp);

/* the trampoline (seh.h), the context variant's label unused */
__asm__(SEH_TRAMPOLINE_ASM("_hal_guard_run", "_hal_guard_resume", "_hal_guard_resume_ctx", "_hal_seh_handler"));
/* RtlUnwind keeps only ESP and EBP (its disassembly, 2026-11-14): EBX, ESI,
 * EDI saved around it */
__asm__(SEH_UNWIND_ASM("_hal_rtl_unwind"));

DWORD hal_call(const struct hal_entry *e, void *d)
{
    struct hal_guard g;
    g.e = e;
    g.d = d;
    g.stage = 0;
    g.save[0] = 0;
    if (hal_seh_off) return e->fn(d, (DWORD *)g.save);
    return hal_guard_run(&g);
}

int __cdecl hal_seh_handler(EXCEPTION_RECORD *rec, void *frame, CONTEXT *ctx, void *disp)
{
    (void)disp;
    return seh_dispatch((struct hal_guard *)frame, rec->ExceptionCode, rec->ExceptionFlags, rec, ctx);
}

/* ------------------------------------------------------------ the stages */

static struct seh_budget budget;        /* the log budget per process (seh.h) */

static DWORD image_size(void)
{
    static DWORD size;
    if (!size && hal_instance) {
        const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)hal_instance;
        const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)((const BYTE *)hal_instance + dos->e_lfanew);
        size = nt->OptionalHeader.SizeOfImage;
    }
    return size;
}

static const char *code_name(DWORD c)
{
    switch (c) {
    case 0xC0000005: return "access violation";
    case 0xC0000006: return "in-page error";
    case 0xC000001D: return "illegal instruction";
    case 0xC0000096: return "privileged instruction";
    case 0xC0000094: return "integer division by zero";
    case 0xC0000095: return "integer overflow";
    case 0xC00000FD: return "stack overflow";
    case 0xC000008C: return "array bounds exceeded";
    case 0xC00002B4: case 0xC00002B5: return "SSE exception";
    }
    if (c >= 0xC000008D && c <= 0xC0000093) return "x87 exception";
    return "system exception";
}

static const struct hal_entry *entry_of(const struct hal_guard *g)
{
    return (const struct hal_entry *)g->e;
}

/* stage 1: rule 7, before anything else */
static void g_log(struct hal_guard *g, EXCEPTION_RECORD *r, CONTEXT *c)
{
    const struct hal_entry *e = entry_of(g);
    DWORD pid = GetCurrentProcessId(), n, base = (DWORD)hal_instance, eip = c->Eip;
    char where[32], stack[8 * 9 + 16], params[48];
    int i;
    hal_log_fault();                    /* a fault inside the log path left this thread's slots taken */
    n = seh_count(&budget, pid);
    hal_faults = budget.all;
    hal_fault_last_pid = pid;
    hal_fault_last_eip = eip;
    hal_fault_last_what = e->name;
    g->level = (u32)seh_log_level(n);
    if (!g->level) return;
    if (eip - base < image_size()) wsprintfA(where, "nv50hal+%lx", eip - base);
    else lstrcpyA(where, "outside nv50hal");
    if (g->level == 1) {
        hal_log("FAULT in %s (pid %lx tid %lx): %08lx %s at eip %08lx (%s); fault %lu of this process, %lu in all "
                "(the faults since the last power of two not logged)",
                e->name, pid, GetCurrentThreadId(), r->ExceptionCode, code_name(r->ExceptionCode), eip, where, n,
                budget.all);
        return;
    }
    /* the faulting stack: above the handler's own frame (this local) and below the guard */
    if (c->Esp > (DWORD)&i && c->Esp + 32 <= (DWORD)g) {
        int k = 0;
        for (i = 0; i < 8; i++) k += wsprintfA(stack + k, "%s%08lx", i ? " " : "", ((const DWORD *)c->Esp)[i]);
    } else {
        lstrcpyA(stack, "not read (esp outside the entry's frame)");
    }
    params[0] = 0;
    if (r->NumberParameters >= 2)       /* Windows 98 gives 0 and ffffffff for any access (sehtest) */
        wsprintfA(params, " (parameters %lx %lx)", r->ExceptionInformation[0], r->ExceptionInformation[1]);
    hal_log("FAULT in %s (pid %lx tid %lx): %08lx %s%s at eip %08lx (%s); eax %08lx ebx %08lx ecx %08lx edx %08lx "
            "esi %08lx edi %08lx ebp %08lx esp %08lx; stack %s; d %08lx; lock depth %lu; unkicked words %lu; fault %lu "
            "of this process, %lu in all",
            e->name, pid, GetCurrentThreadId(), r->ExceptionCode, code_name(r->ExceptionCode), params, eip, where,
            c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp, c->Esp, stack, (DWORD)g->d, hal_lock_depth(),
            chan_pending_words(), n, budget.all);
}

/* stage 2: the entry's answer (if it faults, the stage machine leaves SEH_NOTHANDLED) */
static DWORD g_answer(struct hal_guard *g)
{
    hal_fault_hr = 0;
    return entry_of(g)->fault(g->d);
}

/* stage 3 (also for an unwind from above) */
static void g_leave(struct hal_guard *g)
{
    g->left = hal_leave_fault((const DWORD *)g->save);
}

static void g_unwound(struct hal_guard *g)
{
    hal_log("FAULT: %s (pid %lx tid %lx) unwound from above: an exception passed through the entry and a frame above "
            "took it; what the entry held is given back",
            entry_of(g)->name, GetCurrentProcessId(), GetCurrentThreadId());
}

/* stage 5: what the runtime gets and what was done */
static void g_done(struct hal_guard *g)
{
    static const char *const left[] = { "nothing to give back (the entry had not got in)", "lock given back",
                                        "the lock one level back (a nested entry)", "LockOff: no lock to give back",
                                        "the lock is not this thread's any more (taken over): nothing given back" };
    char skipped[160];
    int k = 0;
    if ((g->did & SEH_D_LOGGED) && !g->level) return;  /* budgeted away with the first line */
    skipped[0] = 0;
    if (!(g->did & SEH_D_LOGGED)) k += wsprintfA(skipped + k, "; the log stage faulted");
    if (!(g->did & SEH_D_ANSWERED)) k += wsprintfA(skipped + k, "; the answer faulted: nothing written");
    if (!(g->did & SEH_D_LEFT)) k += wsprintfA(skipped + k, "; the leave stage faulted");
    if (!(g->did & SEH_D_UNWOUND)) k += wsprintfA(skipped + k, "; the unwind faulted");
    if (g->nested) wsprintfA(skipped + k, "; %lu fault(s) inside the handler", (DWORD)g->nested);
    hal_log("FAULT in %s: answered %08lx, returns %lu (%s); %s%s", entry_of(g)->name,
            (g->did & SEH_D_ANSWERED) ? hal_fault_hr : 0, (DWORD)g->ret,
            g->ret == DDHAL_DRIVER_HANDLED ? "handled" : g->ret == DDHAL_DRIVER_NOTHANDLED ? "not handled" : "the value",
            (g->did & SEH_D_LEFT) && g->left < sizeof left / sizeof left[0] ? left[g->left] : "the leave stage did not run",
            skipped);
}

/* ------------------------------------------------------------ switches */

/* SehOff = 1 (HKLM\Software\nvlegacy\nv50, read with the lock's switches
 * at DriverInit and ContextCreate): no frame, a fault does what it did
 * before item 12 (for the A/B of the cost, and case H). */
void hal_seh_settings(void)
{
    DWORD v = hal_reg_dword("SehOff") & 1;
    if (v != hal_seh_off)
        hal_log("SehOff %lu: %s", v, v ? "no frame around the entry points (a fault hangs as before item 12)"
                                       : "the frame around every entry point");
    hal_seh_off = v;
}
