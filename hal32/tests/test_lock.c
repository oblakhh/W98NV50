/* SPDX-License-Identifier: MIT */
/*
 * test_lock.c - hal32/lock.h, the HAL lock, with pthreads and fake hooks:
 * exclusion (4 threads and a counter), nesting, the abandon rule, a dead
 * owner taken over at the first try and one found within HL_ALIVE_MS, a
 * thread of the detaching process, the pid-cleared window (no takeover
 * for a dead owner whose pid is not written yet), the loud line's contents
 * at 3, 6 and 9 s, the takeover at 10 s from a live owner (not from a new
 * hold of the same thread), the old owner's late leave, leave_fault.
 *
 * Thread and process ids are per-thread fakes; the clock is a fake that
 * HL_SLEEP advances (by ms, so Sleep(0) does not move it) when clock_auto
 * is set, and stands still otherwise (the exclusion run, which must never
 * reach a takeover).
 */
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "nv50core/types.h"

static __thread u32 my_tid, my_pid;
static volatile u32 fake_now = 1000;
static volatile int clock_auto;
static volatile u32 dead_pid[8];
static volatile u32 die_pid, die_at;     /* that process dies when the clock gets there (0: none) */
static volatile u32 alive_asks;
static pthread_mutex_t log_mx = PTHREAD_MUTEX_INITIALIZER;
static char logs[32][600];
static int n_logs;

static u32 t_tid(void) { return my_tid; }
static u32 t_pid(void) { return my_pid; }
static u32 t_tick(void) { return fake_now; }
static int t_alive(u32 pid)
{
    int i;
    __sync_fetch_and_add(&alive_asks, 1);
    for (i = 0; i < 8; i++)
        if (dead_pid[i] == pid) return 0;
    return 1;
}
static void t_sleep(u32 ms)
{
    if (clock_auto) {
        u32 now = __sync_add_and_fetch(&fake_now, ms);
        if (die_pid && now >= die_at) dead_pid[0] = die_pid;
    }
    sched_yield();
}
static void t_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void t_log(const char *fmt, ...)
{
    va_list ap;
    pthread_mutex_lock(&log_mx);
    if (n_logs < 32) {
        va_start(ap, fmt);
        vsnprintf(logs[n_logs], sizeof logs[0], fmt, ap);
        va_end(ap);
        n_logs++;
    }
    pthread_mutex_unlock(&log_mx);
}
static void t_note(char *buf) { strcpy(buf, "; unkicked words 212"); }

#define HL_TID() t_tid()
#define HL_PID() t_pid()
#define HL_ALIVE(p) t_alive(p)
#define HL_TICK() t_tick()
#define HL_SLEEP(ms) t_sleep(ms)
#define HL_LOG(...) t_log(__VA_ARGS__)
#define HL_NOTE(b) t_note(b)
#include "lock.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 30) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static struct hal_lock L;

static void reset(void)
{
    memset(&L, 0, sizeof L);
    memset((void *)dead_pid, 0, sizeof dead_pid);
    die_pid = 0;
    n_logs = 0;
    clock_auto = 0;
    fake_now = 1000;
}

static int log_has(const char *s)
{
    int i;
    for (i = 0; i < n_logs; i++)
        if (strstr(logs[i], s)) return 1;
    return 0;
}

/* another (fake) thread owns the lock: what its hal_lock_enter left */
static void owned_by(u32 tid, u32 pid, const char *what, u32 depth)
{
    L.owner = tid;
    L.what = what;
    L.t0 = fake_now;
    L.depth = depth;
    L.outer_sp = 0x7000;
    L.gen++;
    L.pid = pid;
}

/* ------------------------------------------------------------ exclusion */

#define N_THREADS 4
#define N_ITER 100000
static volatile long counter;
static volatile int inside, inside_max;

static void *worker(void *arg)
{
    int i, k = (int)(long)arg;
    struct hl_took t;
    my_tid = 0x100 + (u32)k;
    my_pid = 0x1000 + (u32)(k & 1);     /* two threads in each of two processes */
    for (i = 0; i < N_ITER; i++) {
        long c;
        int in;
        hal_lock_enter(&L, "worker", 0x8000, 0, &t);
        in = __sync_add_and_fetch(&inside, 1);
        if (in > inside_max) inside_max = in;
        c = counter;
        if ((i & 63) == 0) sched_yield();       /* inside: let the others try */
        counter = c + 1;
        __sync_sub_and_fetch(&inside, 1);
        hal_lock_leave(&L, my_tid, "worker");
    }
    return NULL;
}

static void test_exclusion(void)
{
    pthread_t th[N_THREADS];
    int i;
    reset();
    counter = 0;
    for (i = 0; i < N_THREADS; i++) pthread_create(&th[i], NULL, worker, (void *)(long)i);
    for (i = 0; i < N_THREADS; i++) pthread_join(th[i], NULL);
    CHECK(counter == (long)N_THREADS * N_ITER, "exclusion: counter %ld, want %ld", counter, (long)N_THREADS * N_ITER);
    CHECK(inside_max == 1, "exclusion: %d threads inside at once", inside_max);
    CHECK(L.owner == 0 && L.pid == 0 && L.depth == 0, "exclusion: the lock is free at the end (owner %x pid %x)",
          L.owner, L.pid);
    CHECK(L.n_taken == (u32)N_THREADS * N_ITER, "exclusion: n_taken %u", L.n_taken);
    CHECK(L.n_dead == 0 && L.n_stolen == 0 && L.n_abandoned == 0 && L.n_late == 0, "exclusion: no takeover");
    CHECK(L.waiters == 0, "exclusion: waiters %d at the end", L.waiters);
    CHECK(n_logs == 0, "exclusion: %d lines logged (%s)", n_logs, n_logs ? logs[0] : "");
    printf("test_lock: exclusion: %d threads x %d, %u of the acquisitions waited\n", N_THREADS, N_ITER, L.n_waited);
}

/* ------------------------------------------------------------ one thread */

static void test_nesting_abandon(void)
{
    struct hl_took t;
    reset();
    my_tid = 0x51;
    my_pid = 0x5000;
    CHECK(hal_lock_enter(&L, "DrawPrimitives2", 0x8000, 0, &t) == HL_FREE, "first enter: free");
    CHECK(L.owner == 0x51 && L.pid == 0x5000 && L.depth == 1 && L.outer_sp == 0x8000, "first enter: owned");
    CHECK(hal_lock_mine(&L, 0x51) && !hal_lock_mine(&L, 0x52), "mine");
    CHECK(hal_lock_enter(&L, "Clear2", 0x7f00, 0, &t) == HL_NESTED && L.depth == 2, "deeper frame: nested");
    CHECK(L.what && !strcmp(L.what, "DrawPrimitives2"), "nested: the outer entry stays named");
    CHECK(hal_lock_leave(&L, 0x51, "Clear2") == 1 && L.depth == 1 && L.owner == 0x51, "nested leave: still owned");
    CHECK(hal_lock_leave(&L, 0x51, "DrawPrimitives2") == 1 && L.owner == 0 && L.pid == 0, "outer leave: free");

    /* the abandon rule: an entry that never left, then the same frame again */
    hal_lock_enter(&L, "CreateSurfaceEx", 0x8000, 0, &t);
    fake_now += 250;
    CHECK(hal_lock_enter(&L, "Lock", 0x8000, 0, &t) == HL_ABANDONED, "same frame again: abandoned");
    CHECK(t.what && !strcmp(t.what, "CreateSurfaceEx") && t.held_ms == 250 && t.tid == 0x51 && t.pid == 0x5000,
          "abandoned: what was left (%s, %u ms)", t.what ? t.what : "-", t.held_ms);
    CHECK(L.depth == 1 && L.owner == 0x51 && L.pid == 0x5000 && !strcmp(L.what, "Lock"), "abandoned: depth 1, ours");
    CHECK(log_has("left CreateSurfaceEx without leaving") && log_has("pid 5000 tid 51"), "abandoned: logged (%s)",
          n_logs ? logs[0] : "nothing");
    CHECK(hal_lock_enter(&L, "Blt", 0x8100, 0, &t) == HL_ABANDONED, "a higher frame: abandoned too");
    CHECK(L.n_abandoned == 2, "n_abandoned %u", L.n_abandoned);
    CHECK(hal_lock_leave(&L, 0x51, "Blt") == 1 && L.owner == 0, "after the abandon rule one leave frees it");

    /* leave_fault: whatever the depth */
    hal_lock_enter(&L, "DrawPrimitives2", 0x8000, 0, &t);
    hal_lock_enter(&L, "DrawPrimitives2", 0x7000, 0, &t);
    CHECK(!hal_lock_leave_fault(&L, 0x52), "leave_fault of another thread: nothing");
    CHECK(hal_lock_leave_fault(&L, 0x51) && L.owner == 0 && L.depth == 0 && L.pid == 0, "leave_fault: free");

    /* the same thread id in another process (a dead thread's id reused): not ours */
    owned_by(0x51, 0x6000, "Flip", 1);
    dead_pid[0] = 0x6000;
    CHECK(hal_lock_enter(&L, "Blt", 0x8000, 0, &t) == HL_DEAD && t.pid == 0x6000, "our tid, another pid: a dead owner");
    hal_lock_leave(&L, 0x51, "Blt");
}

static void test_dead(void)
{
    struct hl_took t;
    reset();
    my_tid = 0x61;
    my_pid = 0x6100;
    owned_by(0x71, 0x7100, "CreateSurfaceEx", 1);
    dead_pid[0] = 0x7100;
    fake_now += 40;
    CHECK(hal_lock_enter(&L, "DestroySurface", 0x8000, 0, &t) == HL_DEAD, "dead owner: taken over");
    CHECK(t.tid == 0x71 && t.pid == 0x7100 && t.what && !strcmp(t.what, "CreateSurfaceEx") && t.held_ms == 40,
          "dead owner: who (%x %x %s %u)", t.tid, t.pid, t.what ? t.what : "-", t.held_ms);
    CHECK(t.waited_ms == 0, "dead owner: at the first try (%u ms)", t.waited_ms);
    CHECK(L.owner == 0x61 && L.pid == 0x6100 && L.depth == 1 && L.n_dead == 1, "dead owner: ours now");
    CHECK(log_has("owner pid 7100 (tid 71) died inside CreateSurfaceEx after 40 ms: taken over by DestroySurface"),
          "dead owner: the line (%s)", n_logs ? logs[0] : "nothing");
    hal_lock_leave(&L, 0x61, "DestroySurface");
}

/* a waiter in a thread of its own (fake ids), its result kept */
struct waiter { u32 tid, pid, flags; const char *what; int r; struct hl_took t; volatile int done; };
static void *waiter_main(void *arg)
{
    struct waiter *w = (struct waiter *)arg;
    my_tid = w->tid;
    my_pid = w->pid;
    w->r = hal_lock_enter(&L, w->what, 0x8000, w->flags, &w->t);
    w->done = 1;
    return NULL;
}

static void test_dead_later(void)
{
    struct waiter w;
    pthread_t th;
    reset();
    clock_auto = 1;
    owned_by(0x72, 0x7200, "DrawPrimitives2", 1);
    memset(&w, 0, sizeof w);
    w.tid = 0x62; w.pid = 0x6200; w.what = "Blt";
    die_at = fake_now + 30;                     /* the owner dies after 30 ms of the waiter's sleeps: by the */
    die_pid = 0x7200;                           /* clock, as a thread that watches it can be late on a busy host */
    pthread_create(&th, NULL, waiter_main, &w);
    pthread_join(th, NULL);
    CHECK(w.r == HL_DEAD, "died while waited for: taken over (%d)", w.r);
    CHECK(w.t.waited_ms >= 30 && w.t.waited_ms <= 30 + HL_ALIVE_MS + 2, "died while waited for: within %u ms (%u)",
          HL_ALIVE_MS, w.t.waited_ms);
    CHECK(!log_has("waits"), "died while waited for: no loud line");
    CHECK(L.owner == 0x62 && L.pid == 0x6200, "died while waited for: the waiter owns it");
    my_tid = 0x62;
    hal_lock_leave(&L, 0x62, "Blt");

    /* the process detach rule: an owner of this process, the caller's
     * other threads gone (DLL_PROCESS_DETACH with lpReserved) */
    reset();
    owned_by(0x73, 0x6300, "Lock", 1);
    my_tid = 0x63;
    my_pid = 0x6300;
    {
        struct hl_took t;
        CHECK(hal_lock_enter(&L, "DllMain", 0x8000, HL_F_OWN_PID_GONE, &t) == HL_DEAD && t.tid == 0x73,
              "process detach: this process's other thread taken over at once");
        CHECK(log_has("its thread is gone"), "process detach: said so (%s)", n_logs ? logs[0] : "nothing");
        hal_lock_leave(&L, 0x63, "DllMain");
    }
}

/* the window between `owner` and `pid`: an owner whose pid is not written
 * yet is not taken for dead (alive(0) is false), only stolen at 10 s */
static void test_pid_window(void)
{
    struct waiter w;
    pthread_t th;
    reset();
    clock_auto = 1;
    L.owner = 0x74;                     /* taken, pid not written */
    L.what = "CreateSurfaceEx";
    L.t0 = fake_now;
    L.gen = 1;
    dead_pid[0] = 0;                    /* alive(0) is "alive" for the fake; make 0 dead too */
    dead_pid[1] = 0x7400;
    memset(&w, 0, sizeof w);
    w.tid = 0x64; w.pid = 0x6400; w.what = "Blt";
    {
        u32 a0 = alive_asks;
        pthread_create(&th, NULL, waiter_main, &w);
        pthread_join(th, NULL);
        CHECK(alive_asks == a0, "pid not written: never asked whether pid 0 lives (%u asks)", alive_asks - a0);
    }
    CHECK(w.r == HL_STOLEN && w.t.waited_ms >= HL_STEAL_MS, "pid not written: stolen at %u ms, not taken for dead (%d)",
          w.t.waited_ms, w.r);
    CHECK(log_has("owner's pid not written yet"), "pid not written: the loud line says so");
    my_tid = 0x64;
    hal_lock_leave(&L, 0x64, "Blt");
}

/* a live owner holds for good: loud at 3, 6, 9 s, taken over at 10 s;
 * then the old owner leaves late */
static void test_loud_steal(void)
{
    struct hl_took t;
    int i, loud = 0;
    reset();
    clock_auto = 1;
    my_tid = 0x65;
    my_pid = 0x6500;
    owned_by(0x75, 0x7500, "DrawPrimitives2", 2);
    fake_now += 11;                     /* held 11 ms before the waiter came */
    CHECK(hal_lock_enter(&L, "Blt", 0x8000, 0, &t) == HL_STOLEN, "live owner: stolen");
    CHECK(t.waited_ms >= HL_STEAL_MS && t.waited_ms < HL_STEAL_MS + 5, "stolen at %u ms", t.waited_ms);
    CHECK(t.tid == 0x75 && t.pid == 0x7500 && t.what && !strcmp(t.what, "DrawPrimitives2"), "stolen from whom");
    for (i = 0; i < n_logs; i++)
        if (strstr(logs[i], "waits")) loud++;
    CHECK(loud == 3, "three loud lines before the takeover (%d)", loud);
    CHECK(log_has("lock: Blt (pid 6500 tid 65) waits 3000 ms for DrawPrimitives2 (pid 7500 tid 75, depth 2), held for "
                  "3011 ms; owner process alive; unkicked words 212"),
          "the 3 s line: %s", n_logs ? logs[0] : "nothing");
    CHECK(log_has("waits 6000 ms") && log_has("waits 9000 ms"), "the 6 s and 9 s lines");
    CHECK(log_has("lock: Blt (pid 6500 tid 65) takes the lock over from DrawPrimitives2 (pid 7500 tid 75, depth 2"),
          "the takeover line (%s)", n_logs > 3 ? logs[3] : "-");
    CHECK(L.owner == 0x65 && L.pid == 0x6500 && L.depth == 1 && L.n_stolen == 1, "stolen: ours, depth 1");
    /* the old owner runs on and leaves twice (depth 2) */
    my_tid = 0x75;
    my_pid = 0x7500;
    CHECK(hal_lock_leave(&L, 0x75, "DrawPrimitives2") == 0, "late leave: nothing given back");
    CHECK(hal_lock_leave(&L, 0x75, "DrawPrimitives2") == 0, "late leave again");
    CHECK(L.owner == 0x65 && L.depth == 1 && L.n_late == 2, "late leave: the stealer keeps it (n_late %d)", L.n_late);
    CHECK(log_has("DrawPrimitives2 (tid 75) leaves, but the lock was taken over"), "late leave: logged");
    my_tid = 0x65;
    my_pid = 0x6500;
    CHECK(hal_lock_leave(&L, 0x65, "Blt") == 1 && L.owner == 0, "the stealer gives it back");
}

/* a live owner that keeps taking the lock again (a new hold each time)
 * is not stolen from: only the same hold for 10 s is */
static volatile int churn_stop;
static void *churner(void *arg)
{
    struct hl_took t;
    (void)arg;
    my_tid = 0x76;
    my_pid = 0x7600;
    while (!churn_stop) {
        hal_lock_enter(&L, "GetBltStatus", 0x8000, 0, &t);
        __sync_fetch_and_add(&fake_now, 2);     /* 2 ms inside */
        hal_lock_leave(&L, 0x76, "GetBltStatus");
    }
    return NULL;
}

static void test_no_steal_from_new_holds(void)
{
    struct waiter w;
    pthread_t c, th;
    u32 t0;
    reset();
    clock_auto = 1;
    churn_stop = 0;
    pthread_create(&c, NULL, churner, NULL);
    memset(&w, 0, sizeof w);
    w.tid = 0x66; w.pid = 0x6600; w.what = "Flip";
    t0 = fake_now;
    pthread_create(&th, NULL, waiter_main, &w);
    while (!w.done && fake_now - t0 < 30000) sched_yield();
    pthread_join(th, NULL);
    CHECK(w.r == HL_FREE, "new holds only: taken free, not stolen (%d after %u ms)", w.r, w.t.waited_ms);
    CHECK(L.n_stolen == 0 && L.n_late == 0, "new holds only: no takeover (stolen %u late %d; %s)", L.n_stolen,
          L.n_late, n_logs ? logs[0] : "");
    hal_lock_leave(&L, 0x66, "Flip");   /* the waiter's hold, given back for it */
    churn_stop = 1;
    pthread_join(c, NULL);
    CHECK(L.owner == 0, "new holds only: free at the end");
}

int main(void)
{
    test_exclusion();
    test_nesting_abandon();
    test_dead();
    test_dead_later();
    test_pid_window();
    test_loud_steal();
    test_no_steal_from_new_holds();
    if (fails) {
        printf("%d failures\n", fails);
        return 1;
    }
    printf("ok\n");
    return 0;
}
