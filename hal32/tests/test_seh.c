/* SPDX-License-Identifier: MIT */
/*
 * test_seh.c - hal32/seh.h, the handler's stage machine, with fake hooks
 * and fake exception records: the order of the stages, the re-entry after
 * a fault in each stage (the hook of that stage enters the handler again,
 * as the dispatcher's nested exception does), an unwind from above, the
 * code filter, the resume at once past stage 5, the log budget per
 * process and the dead count of a context.
 *
 * The resume is a longjmp back to the test's guarded call (in the HAL it
 * is a jump to the trampoline's epilogue, which never returns either), so
 * a handler invocation abandoned by a nested one is abandoned here too.
 */
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "nv50core/types.h"

struct hal_guard;
static char trace[64];
static int n_trace;
static int fault_in;                    /* the stage whose hook faults (once), 0: none */
static u32 answer = 0xA001;
static jmp_buf resumed;

static void ev(char c)
{
    if (n_trace < (int)sizeof trace - 1) trace[n_trace++] = c;
    trace[n_trace] = 0;
}

static void maybe_fault(struct hal_guard *g, int stage);

#define SEH_LOG(g, rec, ctx) (ev('L'), maybe_fault((g), 1))
#define SEH_ANSWER(g) (ev('A'), maybe_fault((g), 2), answer)
#define SEH_LEAVE(g) (ev('V'), maybe_fault((g), 3))
#define SEH_UNWIND(g, rec) (ev('U'), maybe_fault((g), 4))
#define SEH_DONE(g) (ev('D'), maybe_fault((g), 5))
#define SEH_RESUME(g, ctx) (ev('R'), longjmp(resumed, 1), 0)
#define SEH_UNWOUND(g) ev('W')
#include "seh.h"

static void maybe_fault(struct hal_guard *g, int stage)
{
    if (fault_in != stage) return;
    fault_in = 0;
    ev('!');
    (void)seh_dispatch(g, 0xC0000005u, 0, NULL, NULL);     /* the nested exception: does not come back */
}

static int fails;
#define CHECK(c, ...)                                                                                     \
    do {                                                                                                  \
        if (!(c)) {                                                                                       \
            fails++;                                                                                      \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                   \
            printf(__VA_ARGS__);                                                                          \
            printf("\n");                                                                                 \
        }                                                                                                 \
    } while (0)

static void fresh(struct hal_guard *g)
{
    memset(g, 0, sizeof *g);
    n_trace = 0;
    trace[0] = 0;
}

/* a fault reaching the handler; returns what the handler returned, or -1 when it resumed */
static int fault(struct hal_guard *g, u32 code, u32 xflags)
{
    if (setjmp(resumed)) return -1;
    return seh_dispatch(g, code, xflags, NULL, NULL);
}

static void test_order(void)
{
    struct hal_guard g;
    fresh(&g);
    CHECK(fault(&g, 0xC0000005u, 0) == -1, "resumed");
    CHECK(!strcmp(trace, "LAVUDR"), "stages in order: %s", trace);
    CHECK(g.ret == answer && g.code == 0xC0000005u && g.nested == 0, "ret %x code %x nested %u", (unsigned)g.ret,
          (unsigned)g.code, (unsigned)g.nested);
    CHECK(g.did == (SEH_D_LOGGED | SEH_D_ANSWERED | SEH_D_LEFT | SEH_D_UNWOUND), "did %x", (unsigned)g.did);
}

static void test_fault_in_each_stage(void)
{
    static const char *const want[6] = { "", "L!AVUDR", "LA!VUDR", "LAV!UDR", "LAVU!DR", "LAVUD!R" };
    static const u32 lost[6] = { 0, SEH_D_LOGGED, SEH_D_ANSWERED, SEH_D_LEFT, SEH_D_UNWOUND, 0 };
    int s;
    for (s = 1; s <= 5; s++) {
        struct hal_guard g;
        u32 all = SEH_D_LOGGED | SEH_D_ANSWERED | SEH_D_LEFT | SEH_D_UNWOUND;
        fresh(&g);
        fault_in = s;
        CHECK(fault(&g, 0xC0000005u, 0) == -1, "stage %d: resumed", s);
        CHECK(!strcmp(trace, want[s]), "stage %d faults: %s, want %s", s, trace, want[s]);
        CHECK(g.did == (all & ~lost[s]), "stage %d faults: did %x, want %x", s, (unsigned)g.did, (unsigned)(all & ~lost[s]));
        CHECK(g.nested == (s < 5 ? 1u : 0u), "stage %d: nested %u", s, (unsigned)g.nested);
        CHECK(g.ret == (s == 2 ? SEH_NOTHANDLED : answer), "stage %d: ret %x", s, (unsigned)g.ret);
        CHECK(g.code == 0xC0000005u, "stage %d: the first code kept: %x", s, (unsigned)g.code);
    }
}

static void test_filter(void)
{
    static const u32 pass[] = { 0x80000003u, 0x80000004u, 0xE0000001u, 0xE06D7363u, 0x40010005u, 0x00000001u };
    static const u32 take[] = { 0xC0000005u, 0xC0000006u, 0xC000001Du, 0xC0000094u, 0xC0000095u, 0xC0000096u,
                                0xC000008Eu, 0xC00000FDu, 0xCFFFFFFFu };
    unsigned i;
    for (i = 0; i < NV_ARRAY_SIZE(pass); i++) {
        struct hal_guard g;
        fresh(&g);
        CHECK(fault(&g, pass[i], 0) == SEH_PASS && !trace[0] && g.stage == 0, "code %08x passes on: %s",
              (unsigned)pass[i], trace);
    }
    for (i = 0; i < NV_ARRAY_SIZE(take); i++) {
        struct hal_guard g;
        fresh(&g);
        CHECK(fault(&g, take[i], 0) == -1 && !strcmp(trace, "LAVUDR"), "code %08x taken: %s", (unsigned)take[i], trace);
    }
}

static void test_unwind_from_above(void)
{
    struct hal_guard g;
    int r;
    /* an exception that passed through ours, taken above: the unwind */
    fresh(&g);
    CHECK(fault(&g, 0xE0000001u, 0) == SEH_PASS && !trace[0], "passed on: %s", trace);
    r = fault(&g, 0xE0000001u, SEH_X_UNWINDING);
    CHECK(r == SEH_PASS && !strcmp(trace, "WV"), "the unwind: leave once (%d, %s)", r, trace);
    CHECK(g.did == (SEH_D_FROM_ABOVE | SEH_D_LEFT) && g.stage == SEH_S_LEAVE, "did %x stage %u", (unsigned)g.did,
          (unsigned)g.stage);
    r = fault(&g, 0xE0000001u, SEH_X_UNWINDING);
    CHECK(r == SEH_PASS && !strcmp(trace, "WV"), "a second unwind: nothing (%d, %s)", r, trace);
    /* exit unwind */
    fresh(&g);
    r = fault(&g, 0xC0000005u, SEH_X_EXIT_UNWIND);
    CHECK(r == SEH_PASS && !strcmp(trace, "WV"), "exit unwind: leave once (%d, %s)", r, trace);
    /* our own RtlUnwind calling our handler (stage 4 running): nothing */
    fresh(&g);
    g.stage = SEH_S_UNWIND;
    r = fault(&g, 0xC0000005u, SEH_X_UNWINDING);
    CHECK(r == SEH_PASS && !trace[0], "the handler's own unwind: nothing (%d, %s)", r, trace);
    /* an unwind after the leave stage ran in a nested call */
    fresh(&g);
    g.stage = SEH_S_LEAVE;
    r = fault(&g, 0xC0000005u, SEH_X_UNWINDING);
    CHECK(r == SEH_PASS && !trace[0], "leave already ran: nothing (%d, %s)", r, trace);
}

static void test_past_resume(void)
{
    struct hal_guard g;
    fresh(&g);
    g.stage = SEH_S_RESUME;
    CHECK(fault(&g, 0xC0000005u, 0) == -1 && !strcmp(trace, "R"), "at stage 5: resume at once (%s)", trace);
    fresh(&g);
    g.stage = SEH_S_RESUME + 3;
    CHECK(fault(&g, 0x80000003u, 0) == -1 && !strcmp(trace, "R"), "past stage 5, any code: resume at once (%s)", trace);
    /* a nested exception of a code the filter would pass: taken, the stages go on */
    fresh(&g);
    g.stage = SEH_S_LOG;
    g.code = 0xC0000005u;
    CHECK(fault(&g, 0x80000003u, 0) == -1 && !strcmp(trace, "AVUDR") && g.code == 0xC0000005u,
          "nested breakpoint inside stage 1: on with stage 2 (%s)", trace);
}

static void test_budget(void)
{
    struct seh_budget b;
    u32 i, n, full = 0, shrt = 0, none = 0;
    memset(&b, 0, sizeof b);
    for (i = 1; i <= 100; i++) {
        n = seh_count(&b, 0xfffd1234u);
        CHECK(n == i, "count %u, want %u", (unsigned)n, (unsigned)i);
        switch (seh_log_level(n)) {
        case 2: full++; break;
        case 1: shrt++; break;
        default: none++; break;
        }
    }
    CHECK(full == 8 && shrt == 3 && none == 89, "100 faults: %u full (8), %u short (16, 32, 64), %u silent",
          (unsigned)full, (unsigned)shrt, (unsigned)none);
    CHECK(b.all == 100, "all %u", (unsigned)b.all);
    /* case E of the plan: 16 faults are 8 full lines and one at 16 */
    for (i = 1, full = shrt = 0; i <= 16; i++) {
        int l = seh_log_level(i);
        full += l == 2;
        shrt += l == 1;
    }
    CHECK(full == 8 && shrt == 1, "16 faults: %u full, %u short", (unsigned)full, (unsigned)shrt);
    /* 16 other processes: the table is full; a 17th takes the slot used least recently */
    memset(&b, 0, sizeof b);
    for (i = 0; i < SEH_PIDS; i++) {
        seh_count(&b, 100 + i);
        seh_count(&b, 100 + i);
    }
    seh_count(&b, 100);                 /* pid 100 used again: 101 is now the least recent */
    CHECK(seh_count(&b, 999) == 1, "a new process starts at 1");
    CHECK(seh_count(&b, 100) == 4, "pid 100 kept its count");
    CHECK(seh_count(&b, 101) == 1, "pid 101 was dropped: starts again");
    CHECK(seh_count(&b, 999) == 2, "pid 999 kept its count");
}

static void test_ctx_dead(void)
{
    u32 f = 0, i;
    int dead = 0, when = 0;
    for (i = 1; i <= 40; i++)
        if (seh_ctx_fault(&f)) {
            dead++;
            when = (int)i;
        }
    CHECK(dead == 1 && when == (int)SEH_CTX_MAX && f == SEH_CTX_MAX, "dead once, at fault %d (count %u)", when,
          (unsigned)f);
}

int main(void)
{
    test_order();
    test_fault_in_each_stage();
    test_filter();
    test_unwind_from_above();
    test_past_resume();
    test_budget();
    test_ctx_dead();
    if (fails) {
        printf("test_seh: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_seh: ok\n");
    return 0;
}
