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
 *
 * Which process calls now (the gamma ramp's setter, robustness plan RQ15):
 * a request that comes through nv50.drv's PM API carries no pid, so the
 * VxD asks VWIN32_GetCurrentProcessHandle (vmm9x.h) for the ring-0 handle
 * of the Win32 process whose thread runs. A BO_OWN or CHAN_OWN, which
 * runs in its client's process and names it with GetCurrentProcessId,
 * gives that process's handle beside its pid: it is kept in the table, so
 * a later request from a process that owns buffers or a channel finds its
 * pid by its handle (vxd_process_current). Every such pair is checked
 * against the first one's pid ^ handle (a Win98 process id is that handle
 * XOR one value per boot, docs/ddi/runtime.md section 10; the log line
 * says when a pair breaks that), and that value names, for the log only,
 * the processes the table has no handle for (DDHELP, a program without
 * buffers). At Create_Process the process that runs is the creator.
 */
#include "vxd.h"
#include "vxdlog.h"
#include "disp/disp.h"

#define MAX_PROCS 256
static u32 alive[MAX_PROCS];            /* pids, 0 = free */
static u32 r0h[MAX_PROCS];              /* VWIN32's ring-0 handle of each, from its first BO_OWN or CHAN_OWN; 0 not yet */
static u32 n_alive, n_full_logged, n_seen_log, n_refused_log, n_again_log;
static u32 pid_xor, n_learn_log, n_xor_bad;  /* pid ^ ring-0 handle as the first pair showed it */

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
        r0h[i] = 0;
        n_alive++;
        i = -2;                         /* added */
    } else if (i >= 0) {
        r0h[i] = 0;                     /* a new process under the old id: its handle is learned again */
    }
    os_unlock();
    if (i == -2) {
        if (n_seen_log++ < 8) {
            u32 h = vwin32_current_process();
            os_info("process %08x created (%u known; VWIN32's current process then %08x, pid ^ it %08x)", pid, n_alive, h,
                    pid ^ h);
        }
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
        r0h[i] = 0;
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
     * leaving) keeps its ramp, as GDI's semantics have it.
     * GammaDeathReset 0 (a test switch, vxd/design.md 7) leaves the reset
     * out, so that what the runtime does after a killed program shows. */
    if (nv50_owner_release_all(&v->core, pid, NV50VXD_RECLAIM_WAIT_MS)) {
        u32 t = 1;
        if (vxd_reg_number("GammaDeathReset", &t)) t = 1;
        if (t) nv50_gamma_reset(&v->core, "a process with buffers died without its cleanup");
        else os_warn("gamma: GammaDeathReset 0: TEST HOOK: the identity is not put back at process %08x's death", pid);
    }
}

/* BO_OWN or CHAN_OWN from `pid`, which the caller checked is alive: its
 * process runs now, so VWIN32's handle is that pid's */
void vxd_process_learn(u32 pid, u32 tag)
{
    u32 h = vwin32_current_process(), x;
    int i;
    nv_bool learned = NV_FALSE;
    os_lock();
    if ((i = find(pid)) >= 0 && !r0h[i] && h) {
        r0h[i] = h;
        learned = NV_TRUE;
    }
    os_unlock();
    if (!learned) return;
    x = pid ^ h;
    if (!pid_xor) pid_xor = x;
    if (x != pid_xor) {
        if (n_xor_bad++ < 8)
            os_warn("process %08x: VWIN32's ring-0 handle %08x, pid ^ handle %08x, not %08x as before: the xor names no "
                    "process for the log", pid, h, x, pid_xor);
    } else if (n_learn_log++ < 16) {
        os_info("process %08x: VWIN32's ring-0 handle %08x (pid ^ handle %08x; DIOC tag %08x)", pid, h, x, tag);
    }
}

u32 vxd_process_current(u32 *handle)
{
    u32 h = vwin32_current_process(), pid = 0, i;
    os_lock();
    for (i = 0; h && i < MAX_PROCS; i++)
        if (alive[i] && r0h[i] == h) {
            pid = alive[i];
            break;
        }
    os_unlock();
    if (handle) *handle = h;
    return pid;
}

/* GAMMA_SET: who sets which ramp, and what that process holds then (the
 * gamma rule's question; robustness plan section 4). The first 64 of a
 * boot are logged, later ones when the setter or the identity changes. */
static u32 gamma_pid, gamma_h;          /* the last GAMMA_SET's process, when it set a ramp */

void vxd_process_gamma(struct vxd_state *v, const struct nv50_gamma *g, nv_bool pm)
{
    static u32 n, last_h = 0xffffffffu;
    static nv_bool last_id;
    const u16 *w = (const u16 *)g->ramp;
    u32 h, pid = vxd_process_current(&h), held, kb = 0;
    nv_bool id = nv50_gamma_is_identity(w);
    gamma_pid = id ? 0u : pid;
    gamma_h = id ? 0u : h;
    n++;
    if (n > 64 && h == last_h && id == last_id) return;
    last_h = h;
    last_id = id;
    held = pid ? nv50_owner_held(&v->core, pid, &kb) : 0;
    os_info("gamma: GAMMA_SET %u through %s: %s (R %04x %04x, G %04x %04x, B %04x %04x at 128/255) from process %08x "
            "(ring-0 %08x%s, by the xor %08x), which holds %u buffer(s) and channel(s), %u KB", n,
            pm ? "nv50.drv" : "DeviceIoControl", id ? "the identity" : "a ramp", w[128], w[255], w[384], w[511], w[640],
            w[767], pid, h, pid ? "" : ": no BO_OWN or CHAN_OWN of it seen", pid_xor ? h ^ pid_xor : 0u, held, kb);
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

/* MODE_SET with a ramp on: whose it is and what that process holds now */
void vxd_process_gamma_mode_set(struct vxd_state *v)
{
    static struct nv50_gamma g;         /* 1.5 KB: not on the VxD stack */
    u32 held, kb = 0;
    if (nv50_gamma_get(&v->core, &g) != NV50_OK || !(g.flags & NV50_GAMMAF_ON)) return;
    held = gamma_pid ? nv50_owner_held(&v->core, gamma_pid, &kb) : 0;
    os_info("gamma: a ramp is on at this MODE_SET, set by process %08x (ring-0 %08x), which holds %u buffer(s) and "
            "channel(s), %u KB, now", gamma_pid, gamma_h, held, kb);
}
