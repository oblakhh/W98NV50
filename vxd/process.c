/* SPDX-License-Identifier: MIT */
/*
 * process.c - the Win32 processes Windows has running, for BO_OWN and
 * CHAN_OWN (api.h) and the reclaim of what a destroyed one owned
 * (core/owner.c).
 *
 * VMM broadcasts Create_Process (0x33) and Destroy_Process (0x34) to every
 * VxD with the process in EDX (vxd/SOURCES.md). Which value that is was
 * read off our own log, not documented: the first messages on the card
 * carried ffcf72e3 and fffe71eb, the same family as the process ids
 * GetCurrentProcessId gives the HAL (fffd2065, ...: Win98's obfuscated
 * process database addresses), not ring-0 addresses; vmdisp9x
 * (vxd_main.c, after the codeproject article it cites) takes EDX of
 * Destroy_Process as the process id too. The reading is guarded so that a
 * wrong one cannot free a live process's buffers:
 *
 *   - BO_OWN and CHAN_OWN take only a pid that a Create_Process
 *     announced and no Destroy_Process has removed. If EDX were not the
 *     process id, no client pid would ever match: nothing is owned,
 *     nothing reclaimed (a `BO_OWN ... not announced` line says so), the
 *     leak stays as before.
 *   - A Destroy_Process releases only channels and BOs whose owner is
 *     exactly that pid; core/owner.c destroys such a channel only when the
 *     GPU is idle on it, and frees the BOs only when the GPU is idle and
 *     the display does not show them.
 *   - A Create_Process for a pid still in the table (its Destroy_Process
 *     never came, and Win98 reuses ids) makes the old owner's channels and
 *     BOs nobody's instead of freeing them: they leak, nothing live is hit.
 *
 * A dynamically loaded VxD (nvinfo) misses the processes created before
 * it: their BO_OWN is refused. The table is only touched at task time
 * (control messages and ioctls, which VMM does not interleave in ring 0)
 * and under os_lock.
 */
#include "vxd.h"
#include "vxdlog.h"

#define MAX_PROCS 256
static u32 alive[MAX_PROCS];            /* pids, 0 = free */
static u32 n_alive, n_full_logged, n_seen_log, n_refused_log, n_again_log;

static int find(u32 pid)
{
    u32 i;
    for (i = 0; i < MAX_PROCS; i++)
        if (alive[i] == pid) return (int)i;
    return -1;
}

void vxd_process_created(struct vxd_state *v, u32 pid)
{
    int i;
    if (!pid) return;
    os_lock();
    i = find(pid);
    if (i < 0 && (i = find(0)) >= 0) {
        alive[i] = pid;
        n_alive++;
        i = -2;                         /* added */
    }
    os_unlock();
    if (i == -2) {
        if (n_seen_log++ < 4) os_info("process %08x created (%u known)", pid, n_alive);
        return;
    }
    if (i >= 0) {                       /* still known: the old owner went without Destroy_Process */
        u32 n = v->ready ? nv50_owner_disown_all(&v->core, pid) : 0;
        if (n || n_again_log++ < 8)
            os_warn("process %08x created again without a Destroy_Process: the %u channel(s) and buffer(s) it owned "
                    "are nobody's now", pid, n);
        return;
    }
    if (n_full_logged++ < 4)
        os_warn("process %08x created: the table of %u processes is full; its buffers stay unowned", pid, MAX_PROCS);
}

void vxd_process_destroyed(struct vxd_state *v, u32 pid)
{
    int i;
    if (!pid) return;
    os_lock();
    if ((i = find(pid)) >= 0) {
        alive[i] = 0;
        n_alive--;
    }
    os_unlock();
    if (i < 0 || !v->ready) return;     /* never announced: nothing of it can be owned */
    /* A process that still owned channels or buffers died without its
     * cleanup (a crashed game): a gamma ramp it set would outlive it
     * (DirectDraw puts an application's ramp back when it releases its
     * primary, which a killed one never does; an OpenGL game's ramp goes
     * through GDI), so the identity goes back. A process that owned
     * nothing (a calibration loader setting the desktop's ramp and
     * leaving) keeps its ramp, as GDI's semantics have it. */
    if (nv50_owner_release_all(&v->core, pid, NV50VXD_RECLAIM_WAIT_MS))
        nv50_gamma_reset(&v->core, "a process with buffers died without its cleanup");
}

nv_bool vxd_process_alive(u32 pid)
{
    nv_bool r;
    if (!pid) return NV_FALSE;
    os_lock();
    r = find(pid) >= 0;
    os_unlock();
    return r;
}

u32 vxd_processes(void)
{
    return n_alive;
}

/* BO_OWN's or CHAN_OWN's refusal for a pid not in the table, logged a few times */
void vxd_process_refused(const char *call, const char *what, u32 id, u32 pid, u32 tag)
{
    if (n_refused_log++ < 8)
        os_warn("%s %u: process %08x was not announced by Create_Process or is destroyed (DIOC tag %08x): "
                "the %s stays unowned", call, id, pid, tag, what);
}
