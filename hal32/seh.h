/* SPDX-License-Identifier: MIT */
/*
 * seh.h - the structured-exception frame around every HAL entry point
 * (stabilisation item 12, docs/history/plans/seh-plan.md section 5): the guard
 * record, the trampoline's text, the handler's stage machine, the code
 * filter and the budgets. Header only and free of Windows types, so
 * hal32/tests/test_seh.c checks the stage machine on Linux with fake
 * hooks; hal32/guard.c (the HAL) and tools/win98/sehtest (a guest test in
 * an ordinary process) supply the Windows side.
 *
 * The frame. hal_guard_run(g) pushes EBP, EBX, ESI, EDI, keeps ESP in
 * g->esp, links g at fs:[0] (g->prev is the old head, g->handler ours) and
 * calls the entry's function (at +4 of the entry record: fn(d, g->save),
 * cdecl); on the way out it puts fs:[0] back. A fault inside reaches the
 * handler first (it is the innermost frame of the faulting thread). The
 * handler (seh_dispatch) runs its stages in order, each advanced in
 * g->stage *before* it runs, so a fault inside a stage brings the handler
 * in again (the nested exception reaches the same frame) and it goes on
 * with the next one:
 *   1 SEH_S_LOG     the fault logged (rule 7: before anything else)
 *   2 SEH_S_ANSWER  g->ret = the entry's fault answer (preset to
 *                   SEH_NOTHANDLED: if the answer faults, nothing written)
 *   3 SEH_S_LEAVE   what the entry held given back (the lock, hal_recover)
 *   4 SEH_S_UNWIND  the frames below unwound (RtlUnwind; nothing in the
 *                   context variant)
 *   5 SEH_S_RESUME  the second line, then the resume: the trampoline's
 *                   epilogue returns g->ret with EBX, ESI, EDI, EBP, ESP as
 *                   at entry, fs:[0] back at g->prev, DF clear, the x87
 *                   tags empty. Entered at stage 5 or later: resume at once.
 * Before the stages: an unwind through the frame (a frame above took an
 * exception that passed through ours) runs stage 3 once if it has not run
 * and passes; a code outside 0xC0000000..0xCFFFFFFF (breakpoints, single
 * steps, application-defined and C++ exceptions) passes on untouched.
 *
 * Hooks, defined by the includer before including this file when it
 * wants the handler (without SEH_LOG only the record, the filter and the
 * budgets are defined; g is the
 * struct hal_guard *, rec and ctx the dispatcher's EXCEPTION_RECORD * and
 * CONTEXT * as void *):
 *   void SEH_LOG(g, rec, ctx)    stage 1
 *   u32  SEH_ANSWER(g)           stage 2: the fault answer
 *   void SEH_LEAVE(g)            stage 3
 *   void SEH_UNWIND(g, rec)      stage 4
 *   void SEH_DONE(g)             stage 5's line (g->did says what ran)
 *   int  SEH_RESUME(g, ctx)      does not return (the jump variant) or
 *                                returns what the handler returns (the
 *                                context variant: 0, continue execution)
 *   void SEH_UNWOUND(g)          the line of an unwind from above
 */
#ifndef NV50HAL_SEH_H
#define NV50HAL_SEH_H

#include "nv50core/types.h"

#define SEH_SAVE 4                      /* hal.h HAL_SAVE: hal_enter's save area */
#define SEH_ENTRY_FN_OFF 4              /* the entry record's function pointer (after its name) */

#define SEH_X_UNWINDING   2u            /* EXCEPTION_UNWINDING */
#define SEH_X_EXIT_UNWIND 4u            /* EXCEPTION_EXIT_UNWIND */
#define SEH_PASS 1                      /* ExceptionContinueSearch */
#define SEH_CONTINUE 0                  /* ExceptionContinueExecution */
#define SEH_NOTHANDLED 0u               /* DDHAL_DRIVER_NOTHANDLED: the answer when the answer itself faults */

enum { SEH_S_NONE, SEH_S_LOG, SEH_S_ANSWER, SEH_S_LEAVE, SEH_S_UNWIND, SEH_S_RESUME };

/* g->did: the stages that ran to their end */
#define SEH_D_LOGGED   1u
#define SEH_D_ANSWERED 2u
#define SEH_D_LEFT     4u
#define SEH_D_UNWOUND  8u
#define SEH_D_FROM_ABOVE 16u            /* stage 3 ran for an unwind from above */

struct hal_guard {
    struct hal_guard *prev;             /* +0  the registration record: fs:[0]'s chain */
    void *handler;                      /* +4 */
    uptr esp;                           /* +8  hal_guard_run's stack pointer after its pushes */
    const void *e;                      /* +12 the entry (hal.h struct hal_entry; fn at +4) */
    void *d;                            /* +16 the callback's data */
    u32 stage;                          /* +20 the handler's progress: the stage started last */
    u32 save[SEH_SAVE];                 /* +24 hal_enter's save area */
    u32 ret;                            /* +40 the answer the trampoline returns after a fault */
    u32 code;                           /* +44 the exception code of the fault */
    u32 did;                            /* +48 SEH_D_* */
    u32 nested;                         /* +52 faults inside the handler's own stages */
    u32 left;                           /* +56 the includer's: what the leave stage did */
    u32 level;                          /* +60 the includer's: how the log stage logged */
    u32 eip;                            /* +64 the includer's: the faulting EIP, the log stage's first act */
};
/* The caller of RUN sets e, d, stage = 0 and save[0]; the handler sets
 * code, ret, did, nested, left, level when the first exception arrives. */

#if defined(__i386__)
typedef char seh_assert_prev[__builtin_offsetof(struct hal_guard, prev) == 0 ? 1 : -1];
typedef char seh_assert_esp[__builtin_offsetof(struct hal_guard, esp) == 8 ? 1 : -1];
typedef char seh_assert_e[__builtin_offsetof(struct hal_guard, e) == 12 ? 1 : -1];
typedef char seh_assert_d[__builtin_offsetof(struct hal_guard, d) == 16 ? 1 : -1];
typedef char seh_assert_save[__builtin_offsetof(struct hal_guard, save) == 24 ? 1 : -1];
#endif

/* Codes the frame takes: the system's errors, 0xC0000000..0xCFFFFFFF
 * (access violation c0000005, in-page error c0000006, illegal instruction
 * c000001d, privileged instruction c0000096, integer division c0000094 and
 * overflow c0000095, the float exceptions c000008d..c0000093, stack
 * overflow c00000fd). */
static __inline int seh_taken(u32 code)
{
    return (code & 0xF0000000u) == 0xC0000000u;
}

#if defined(SEH_LOG)                    /* the hooks are defined: the handler (else the record and the budgets only) */
/*
 * The handler: what to return to the dispatcher for an exception with
 * `code` and the record's flags `xflags` that reached frame g.
 */
static __inline int seh_dispatch(struct hal_guard *g, u32 code, u32 xflags, void *rec, void *ctx)
{
    (void)rec;
    (void)ctx;
    if (xflags & (SEH_X_UNWINDING | SEH_X_EXIT_UNWIND)) {
        if (g->stage < SEH_S_LEAVE) {   /* the entry will never return: give back what it holds, once */
            if (g->stage == SEH_S_NONE) g->did = g->nested = g->left = g->level = 0;
            g->stage = SEH_S_LEAVE;
            g->did |= SEH_D_FROM_ABOVE;
            SEH_UNWOUND(g);
            SEH_LEAVE(g);
            g->did |= SEH_D_LEFT;
        }
        return SEH_PASS;
    }
    if (g->stage == SEH_S_NONE) {
        if (!seh_taken(code)) return SEH_PASS;
        g->code = code;
        g->ret = SEH_NOTHANDLED;
        g->did = g->nested = g->left = g->level = g->eip = 0;
    } else if (g->stage < SEH_S_RESUME) {
        g->nested++;                    /* a stage faulted: on with the next one */
    }
    while (g->stage < SEH_S_RESUME) {
        switch (++g->stage) {
        case SEH_S_LOG:
            SEH_LOG(g, rec, ctx);
            g->did |= SEH_D_LOGGED;
            break;
        case SEH_S_ANSWER:
            g->ret = SEH_NOTHANDLED;
            g->ret = SEH_ANSWER(g);
            g->did |= SEH_D_ANSWERED;
            break;
        case SEH_S_LEAVE:
            SEH_LEAVE(g);
            g->did |= SEH_D_LEFT;
            break;
        case SEH_S_UNWIND:
            SEH_UNWIND(g, rec);
            g->did |= SEH_D_UNWOUND;
            break;
        case SEH_S_RESUME:
            SEH_DONE(g);
            break;
        }
    }
    return SEH_RESUME(g, ctx);
}
#endif

/* ------------------------------------------------------------ budgets */

/* The log budget per process: the first SEH_FULL faults of a process are
 * logged in full, then one line at every power of two. A table of
 * SEH_PIDS processes, each by a key that names one process instance (on
 * Windows 98 not the pid alone: pids are reused, and a new process would
 * inherit an old one's count); a new one takes the slot used least
 * recently. */
#define SEH_FULL 8u
#define SEH_PIDS 16
struct seh_budget {
    u32 pid[SEH_PIDS];
    u32 n[SEH_PIDS];
    u32 used[SEH_PIDS];                 /* `clock` when last counted */
    u32 clock;
    u32 all;                            /* faults in all */
};

/* count a fault of pid; returns its number in that process (1-based) */
static __inline u32 seh_count(struct seh_budget *b, u32 pid)
{
    int i, slot = -1;
    b->all++;
    b->clock++;
    for (i = 0; i < SEH_PIDS; i++)
        if (b->n[i] && b->pid[i] == pid) {
            b->used[i] = b->clock;
            return ++b->n[i];
        }
    for (i = 0; i < SEH_PIDS; i++) {
        if (!b->n[i]) {                 /* a free slot */
            slot = i;
            break;
        }
        if (slot < 0 || b->used[i] < b->used[slot]) slot = i;  /* else the least recently used */
    }
    b->pid[slot] = pid;
    b->n[slot] = 1;
    b->used[slot] = b->clock;
    return 1;
}

/* 2: the full line; 1: the short line (a power of two); 0: not logged */
static __inline int seh_log_level(u32 n)
{
    if (n <= SEH_FULL) return 2;
    return (n & (n - 1)) == 0 ? 1 : 0;
}

/* Per Direct3D context: the faults counted at stage 3; at SEH_CTX_MAX the
 * context is dead (its entries answer without running). Returns 1 exactly
 * once, when the count reaches the limit. */
#define SEH_CTX_MAX 16u
static __inline int seh_ctx_fault(u32 *faults)
{
    if (*faults >= SEH_CTX_MAX) return 0;
    return ++*faults == SEH_CTX_MAX;
}

/* ------------------------------------------------------------ the trampoline */

/*
 * The trampoline's assembly (32-bit x86, AT&T syntax, MinGW's leading
 * underscores), for a top-level __asm__ of the includer. RUN, RESUME,
 * RESUME_CTX and HANDLER are the symbol names as strings:
 *   u32 __cdecl RUN(struct hal_guard *g)       the guarded call
 *   void __cdecl RESUME(struct hal_guard *g, u32 ret)   never returns:
 *                                  the jump variant's way out of a handler
 *   RESUME_CTX                     the context variant's resume address,
 *                                  entered with EDX = g, EAX = ret and
 *                                  ESP = g->esp
 *   HANDLER                        int __cdecl (EXCEPTION_RECORD *, void
 *                                  *frame, CONTEXT *, void *)
 * The resume path puts fs:[0] back at g->prev (dropping every frame below
 * g that the unwind did not), clears DF, clears pending x87 exceptions and
 * marks the x87 registers empty (emms; the control word stays), and leaves
 * through RUN's epilogue.
 */
#define SEH_TRAMPOLINE_ASM(RUN, RESUME, RESUME_CTX, HANDLER)                                              \
    "    .text\n"                                                                                         \
    "    .globl " RUN "\n"                                                                                \
    RUN ":\n"                                                                                             \
    "    pushl %ebp\n"                                                                                    \
    "    pushl %ebx\n"                                                                                    \
    "    pushl %esi\n"                                                                                    \
    "    pushl %edi\n"                                                                                    \
    "    movl 20(%esp), %eax\n"         /* g */                                                           \
    "    movl %esp, 8(%eax)\n"                                                                            \
    "    movl $" HANDLER ", 4(%eax)\n"                                                                    \
    "    movl %fs:0, %edx\n"                                                                              \
    "    movl %edx, (%eax)\n"                                                                             \
    "    movl %eax, %fs:0\n"                                                                              \
    "    leal 24(%eax), %edx\n"                                                                           \
    "    pushl %edx\n"                  /* save */                                                        \
    "    pushl 16(%eax)\n"              /* d */                                                           \
    "    movl 12(%eax), %edx\n"                                                                           \
    "    call *4(%edx)\n"               /* e->fn(d, save) */                                              \
    "    addl $8, %esp\n"                                                                                 \
    "    movl 20(%esp), %edx\n"                                                                           \
    "    movl (%edx), %ecx\n"                                                                             \
    "    movl %ecx, %fs:0\n"                                                                              \
    RUN "_out:\n"                                                                                         \
    "    popl %edi\n"                                                                                     \
    "    popl %esi\n"                                                                                     \
    "    popl %ebx\n"                                                                                     \
    "    popl %ebp\n"                                                                                     \
    "    ret\n"                                                                                           \
    "    .globl " RESUME "\n"                                                                             \
    RESUME ":\n"                                                                                          \
    "    movl 4(%esp), %edx\n"                                                                            \
    "    movl 8(%esp), %eax\n"                                                                            \
    "    movl 8(%edx), %esp\n"                                                                            \
    "    .globl " RESUME_CTX "\n"                                                                         \
    RESUME_CTX ":\n"                                                                                      \
    "    movl (%edx), %ecx\n"                                                                             \
    "    movl %ecx, %fs:0\n"                                                                              \
    "    cld\n"                                                                                           \
    "    fnclex\n"                                                                                        \
    "    emms\n"                                                                                          \
    "    jmp " RUN "_out\n"

/*
 * KERNEL32's RtlUnwind(frame, TargetIp, rec, 0) called the way Microsoft's
 * __global_unwind2 calls it: EBX, ESI, EDI and EBP saved around the call
 * (the literature says it keeps only ESP), the return label as TargetIp.
 *   void __cdecl NAME(void *frame, void *rec)
 */
#define SEH_UNWIND_ASM(NAME)                                                                              \
    "    .text\n"                                                                                         \
    "    .globl " NAME "\n"                                                                               \
    NAME ":\n"                                                                                            \
    "    pushl %ebp\n"                                                                                    \
    "    pushl %ebx\n"                                                                                    \
    "    pushl %esi\n"                                                                                    \
    "    pushl %edi\n"                                                                                    \
    "    movl 20(%esp), %eax\n"         /* frame */                                                       \
    "    movl 24(%esp), %ecx\n"         /* rec */                                                         \
    "    pushl $0\n"                                                                                      \
    "    pushl %ecx\n"                                                                                    \
    "    pushl $" NAME "_ret\n"                                                                           \
    "    pushl %eax\n"                                                                                    \
    "    call _RtlUnwind@16\n"                                                                            \
    NAME "_ret:\n"                                                                                        \
    "    popl %edi\n"                                                                                     \
    "    popl %esi\n"                                                                                     \
    "    popl %ebx\n"                                                                                     \
    "    popl %ebp\n"                                                                                     \
    "    ret\n"

#endif
