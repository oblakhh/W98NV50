/* SPDX-License-Identifier: MIT */
/*
 * lock.h - the HAL lock: one recursive lock in nv50hal.dll's shared data
 * around every entry point, for every process
 * (docs/history/plans/hal-lock-plan.md section 5). Header only and free of
 * Windows types, so hal32/tests/test_lock.c checks it on Linux with pthreads.
 *
 * The lock word `owner` is the owner's thread id (system-wide on Win9x),
 * taken with a locked compare-exchange. The owner writes the rest of the
 * struct; `pid` last when it takes the lock and first (cleared) when it
 * gives it back, so a waiter that reads owner, pid, owner again and sees
 * the same owner twice never pairs a new owner with an old owner's pid.
 * A pid of 0 with an owner set is the window between the two writes: no
 * takeover for a dead owner then.
 *
 * A waiter gives the CPU away at once (Windows 98 runs one CPU): Sleep(0)
 * four times, then Sleep(1). After HL_LOUD_MS it logs the loud line (who
 * waits, for whom, how long the owner holds it, whether its process
 * lives) before anything else, and again every HL_LOUD_MS. It takes the
 * lock over
 *   - at once when the owner's process is gone (asked at the first failed
 *     try and every HL_ALIVE_MS): HL_DEAD;
 *   - when the same hold (owner and `gen` unchanged) has lasted
 *     HL_STEAL_MS from its first sight: HL_STOLEN. The old owner, if it
 *     runs on, finds the lock not its own at its leave, logs that and
 *     gives back nothing (n_late).
 * The abandon rule: a thread that owns the lock and enters again with its
 * frame (sp, the address of the entry's save area) at or above the
 * outermost entry's never left that entry (a fault the runtime caught);
 * a deeper frame is a nested entry. HL_ABANDONED, the lock stays its own
 * at depth 1.
 *
 * Hooks, defined by the includer before including this file:
 *   u32  HL_TID(void)        the calling thread's id, never 0
 *   u32  HL_PID(void)        its process's id, never 0
 *   int  HL_ALIVE(u32 pid)   the process lives
 *   u32  HL_TICK(void)       milliseconds (may wrap)
 *   void HL_SLEEP(u32 ms)    give the CPU away
 *   void HL_LOG(fmt, ...)    one line (wvsprintf's and printf's common
 *                            formats: %s, %lu, %lx with unsigned long
 *                            arguments); must not take this lock
 *   void HL_NOTE(char *buf)  up to HL_NOTE_MAX - 1 characters for the end
 *                            of the loud line (the channel's unkicked
 *                            words), read without the lock
 */
#ifndef NV50HAL_LOCK_H
#define NV50HAL_LOCK_H

#include "nv50core/types.h"

#ifndef HL_LOUD_MS
#define HL_LOUD_MS  3000u               /* no legitimate entry holds longer than its own 2 s give-up waits */
#endif
#ifndef HL_STEAL_MS
#define HL_STEAL_MS 10000u
#endif
#ifndef HL_ALIVE_MS
#define HL_ALIVE_MS 64u
#endif
#define HL_NOTE_MAX 96

/* why hal_lock_enter returned */
enum {
    HL_FREE,                            /* taken, it was free (maybe after a wait) */
    HL_NESTED,                          /* this thread owns it already, a deeper frame: depth + 1 */
    HL_DEAD,                            /* taken over: the owner's process is gone */
    HL_STOLEN,                          /* taken over: the owner held it HL_STEAL_MS */
    HL_ABANDONED                        /* this thread owned it from an entry it never left */
};

/* hal_lock_enter flags */
#define HL_F_OWN_PID_GONE 1u            /* every other thread of this process is gone (process detach):
                                         * an owner of this process is taken over at once */

struct hal_lock {
    volatile u32 owner;                 /* thread id of the owner, 0: free; the only word taken with a locked cmpxchg */
    volatile u32 pid;                   /* the owner's process; 0 while it is being taken or given back */
    volatile u32 depth;                 /* the owner's nesting, >= 1 while owned */
    volatile uptr outer_sp;             /* the outermost entry's frame (the abandon rule) */
    const char *volatile what;          /* the outermost entry point */
    volatile u32 t0;                    /* HL_TICK when taken */
    volatile u32 gen;                   /* outermost acquisitions: a waiter tells a new hold from the old one */
    volatile s32 waiters;               /* threads in the wait loop (interlocked) */
    /* statistics, written by the owner (n_late by the late leaver, interlocked) */
    u32 n_taken, n_waited, max_wait_ms, wait_ms, n_dead, n_stolen, n_abandoned;
    volatile s32 n_late;
    u32 n_logged;                       /* takeover and late-leave lines logged (a budget) */
};

/* what a takeover took over from (hal_lock_enter's *t; why also returned) */
struct hl_took {
    int why;
    u32 tid, pid;                       /* the previous owner (DEAD, STOLEN, ABANDONED) */
    const char *what;                   /* its entry point */
    u32 held_ms;                        /* how long it held the lock */
    u32 waited_ms;                      /* how long this caller waited (0: not at all) */
};

#define HL_BARRIER() __asm__ volatile("" : : : "memory")

static __inline u32 hl_cas(volatile u32 *p, u32 old, u32 nw)
{
    return __sync_val_compare_and_swap(p, old, nw);
}

static __inline const char *hl_name(const char *s) { return s ? s : "?"; }

/* the lock is this thread's now: the rest of the struct, pid last */
static __inline void hl_take(struct hal_lock *l, u32 pid, const char *what, uptr sp, u32 now, u32 waited)
{
    l->what = what;
    l->t0 = now;
    l->depth = 1;
    l->outer_sp = sp;
    l->gen++;
    l->n_taken++;
    if (waited) {
        l->n_waited++;
        l->wait_ms += waited;
        if (waited > l->max_wait_ms) l->max_wait_ms = waited;
    }
    HL_BARRIER();
    l->pid = pid;
}

static __inline void hl_loud(struct hal_lock *l, const char *what, u32 tid, u32 pid, u32 o, u32 p, u32 waited, u32 now,
                             int alive)
{
    char hl_nb[HL_NOTE_MAX];
    hl_nb[0] = 0;
    HL_NOTE(hl_nb);
    HL_LOG("lock: %s (pid %lx tid %lx) waits %lu ms for %s (pid %lx tid %lx, depth %lu), held for %lu ms; %s%s", what,
           (unsigned long)pid, (unsigned long)tid, (unsigned long)waited, hl_name(l->what), (unsigned long)p,
           (unsigned long)o, (unsigned long)l->depth, (unsigned long)(now - l->t0),
           !p ? "owner's pid not written yet" : alive ? "owner process alive" : "owner process gone", hl_nb);
}

/*
 * Take the lock for the entry point `what` whose save area is at sp.
 * Returns why (HL_*), with what it took over from in *t.
 */
static __inline int hal_lock_enter(struct hal_lock *l, const char *what, uptr sp, u32 flags, struct hl_took *t)
{
    u32 tid = HL_TID(), pid = HL_PID(), o, t_start, now, stuck_o = 0, stuck_gen = 0, stuck_t = 0, next_loud = HL_LOUD_MS,
        last_alive = 0;
    int tries = 0, asked = 0, alive = 1;
    t->why = HL_FREE;
    t->tid = t->pid = t->held_ms = t->waited_ms = 0;
    t->what = 0;
    if ((o = hl_cas(&l->owner, 0, tid)) == 0) {
        hl_take(l, pid, what, sp, HL_TICK(), 0);
        return HL_FREE;
    }
    if (o == tid && l->pid == pid) {
        if (sp < l->outer_sp) {         /* a deeper frame of the owner: nested */
            l->depth++;
            return t->why = HL_NESTED;
        }
        now = HL_TICK();
        t->why = HL_ABANDONED;
        t->tid = tid;
        t->pid = pid;
        t->what = l->what;
        t->held_ms = now - l->t0;
        l->n_abandoned++;
        if (l->n_logged++ < 64)
            HL_LOG("lock: pid %lx tid %lx left %s without leaving (a fault the runtime caught?) %lu ms ago, depth %lu; "
                   "%s enters again: the lock stays its own",
                   (unsigned long)pid, (unsigned long)tid, hl_name(t->what), (unsigned long)t->held_ms,
                   (unsigned long)l->depth, what);
        l->pid = 0;
        hl_take(l, pid, what, sp, now, 0);
        return HL_ABANDONED;
    }
    __sync_fetch_and_add(&l->waiters, 1);
    t_start = HL_TICK();
    for (;;) {
        u32 p, g, waited;
        if ((o = hl_cas(&l->owner, 0, tid)) == 0) {
            now = HL_TICK();
            t->why = HL_FREE;
            break;
        }
        p = l->pid;
        g = l->gen;
        HL_BARRIER();
        if (l->owner != o) continue;    /* not a consistent pair: again */
        now = HL_TICK();
        waited = now - t_start;
        if (o != stuck_o || g != stuck_gen) {   /* another hold than the one seen so far */
            if (o != stuck_o) asked = 0;        /* another owner: whether it lives, at once */
            stuck_o = o;
            stuck_gen = g;
            stuck_t = now;
        }
        if (p && (!asked || now - last_alive >= HL_ALIVE_MS)) {
            asked = 1;
            last_alive = now;
            alive = !((flags & HL_F_OWN_PID_GONE) && p == pid) && HL_ALIVE(p);
            if (!alive) {
                const char *ow = l->what;
                u32 ot0 = l->t0;
                if (hl_cas(&l->owner, o, tid) == o) {
                    t->why = HL_DEAD;
                    t->tid = o;
                    t->pid = p;
                    t->what = ow;
                    t->held_ms = now - ot0;
                    l->pid = 0;
                    if (l->n_logged++ < 64)
                        HL_LOG("lock: owner pid %lx (tid %lx) %s inside %s after %lu ms: taken over by %s (pid %lx "
                               "tid %lx) after %lu ms",
                               (unsigned long)p, (unsigned long)o,
                               p == pid ? "left (its thread is gone: process detach)" : "died", hl_name(ow),
                               (unsigned long)t->held_ms, what, (unsigned long)pid, (unsigned long)tid,
                               (unsigned long)waited);
                    break;
                }
                asked = 0;              /* the owner changed: ask about the next one at once */
                continue;
            }
        }
        if (waited >= next_loud) {
            hl_loud(l, what, tid, pid, o, p, waited, now, alive);
            next_loud += HL_LOUD_MS;
        }
        if (now - stuck_t >= HL_STEAL_MS) {
            const char *ow = l->what;
            u32 ot0 = l->t0, od = l->depth;
            if (hl_cas(&l->owner, o, tid) == o) {
                t->why = HL_STOLEN;
                t->tid = o;
                t->pid = p;
                t->what = ow;
                t->held_ms = now - ot0;
                l->pid = 0;
                HL_LOG("lock: %s (pid %lx tid %lx) takes the lock over from %s (pid %lx tid %lx, depth %lu, %s), held "
                       "for %lu ms: two threads may be inside from here",
                       what, (unsigned long)pid, (unsigned long)tid, hl_name(ow), (unsigned long)p, (unsigned long)o,
                       (unsigned long)od, p ? "process alive" : "pid not written", (unsigned long)t->held_ms);
                break;
            }
            continue;
        }
        HL_SLEEP(tries < 4 ? 0 : 1);
        tries++;
    }
    __sync_fetch_and_sub(&l->waiters, 1);
    t->waited_ms = now - t_start;
    if (t->why == HL_DEAD) l->n_dead++;
    if (t->why == HL_STOLEN) l->n_stolen++;
    hl_take(l, pid, what, sp, now, t->waited_ms ? t->waited_ms : 1);
    return t->why;
}

/*
 * The entry that took it (or nested in it) leaves; tid is the caller's
 * (hal_lock_enter's HL_TID). Returns 1 when the lock was this thread's,
 * 0 when it was taken over meanwhile (logged; nothing given back).
 */
static __inline int hal_lock_leave(struct hal_lock *l, u32 tid, const char *what)
{
    if (l->owner != tid) {
        __sync_fetch_and_add(&l->n_late, 1);
        if (l->n_logged++ < 64)
            HL_LOG("lock: %s (tid %lx) leaves, but the lock was taken over meanwhile (owner tid %lx, %s): nothing given "
                   "back",
                   what, (unsigned long)tid, (unsigned long)l->owner, hl_name(l->what));
        return 0;
    }
    if (l->depth > 1) {
        l->depth--;
        return 1;
    }
    l->depth = 0;
    l->pid = 0;
    HL_BARRIER();
    l->owner = 0;
    return 1;
}

/* given back whatever the depth (item 12's fault handler) */
static __inline int hal_lock_leave_fault(struct hal_lock *l, u32 tid)
{
    if (l->owner != tid) return 0;
    l->depth = 0;
    l->pid = 0;
    HL_BARRIER();
    l->owner = 0;
    return 1;
}

static __inline int hal_lock_mine(const struct hal_lock *l, u32 tid)
{
    return l->owner == tid;
}

#endif
