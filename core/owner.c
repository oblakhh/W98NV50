/* SPDX-License-Identifier: MIT */
/*
 * owner.c - what a dead process left behind (Win98 games crash).
 *
 * A client BO gets an owner, a Win32 process id, only through BO_OWN
 * (api.h; the VxD first checks Windows announced the process and has not
 * destroyed it, vxd/process.c). Owner 0 is nobody: nv50.drv's BOs, the
 * HAL's shared buffers, the core's own; never reclaimed. When Windows
 * destroys an owner (the VxD's Destroy_Process), nv50_owner_release_all
 * makes its BOs orphans. An orphan is freed only when nothing can use it:
 * the GPU idle (nv50_gpu_idle: the dead process's last blits and draws
 * were queued on channels other processes share; what it wrote and never
 * kicked, the HAL drops itself, hal32 chan_drop_dead) and the display not
 * scanning out of it (a full-screen program's last flip). Until then it
 * waits: the release polls the GPU for wait_ms, every BO_ALLOC and
 * BO_STATS tries again without waiting. Handles are never reused
 * (bo.c next_handle), so a late BO_FREE of a reclaimed BO (DirectDraw's
 * own cleanup after Destroy_Process) finds nothing and frees nothing
 * else. nv50tool never calls any of this.
 *
 * Channels (CHAN_OWN, docs/history/plans/opengl-plan.md 4.3: nv50gl.dll's, one
 * per process) take the same path: at the release an owned channel becomes
 * an orphan, destroyed once the GPU is idle on it (fifo.c
 * nv50_chan_gpu_idle: all of it fetched and drained, or stopped by the
 * core, and PGRAPH not busy). Orphan channels go first, so the BO reap,
 * which wants every channel drained, finds the dead process's work gone
 * with its channel. A channel that never drains keeps its slot (and the
 * BOs wait with it): logged with the hang state when the release's wait
 * ends, never killed here. Channel ids are reused (fifo.c takes the
 * lowest free one), so the ioctl's CHAN_DESTROY leaves orphans alone
 * (nv50_chan_destroy_client) and CHAN_CREATE reaps first.
 *
 * CHAN_DESTROY hands over a channel whose work is not done after
 * NV50_CHAN_DESTROY_MSEC (fifo.c, `handed`): an orphan like the others,
 * destroyed once the GPU is idle on it, and torn down NV50_CHAN_MSEC after
 * the handover if it never is, as the destroy itself did after its drain
 * (nv50_chan_teardown: the context save kick bounded too), so that no
 * call holds the core lock for long.
 */
#include "nv50core/core.h"
#include "disp/disp.h"

static u32 kb_of(const struct nv50_bo *b)
{
    return (u32)((b->size + 1023u) >> 10);
}

int nv50_bo_own(struct nv50_core *c, u32 handle, u32 owner)
{
    struct nv50_bo *b;
    int r = NV50_ERR_INVAL;
    if (!owner) return NV50_ERR_INVAL;
    os_lock();
    b = nv50_bo_lookup(c, handle);
    if (b && !b->kernel && !b->owner && !b->orphan && !b->pending_free_chan) {
        b->owner = owner;
        r = NV50_OK;
    }
    os_unlock();
    return r;
}

int nv50_chan_own(struct nv50_core *c, u32 chan, u32 owner)
{
    struct nv50_chan *ch;
    int r = NV50_ERR_INVAL;
    if (!owner || chan == 0 || chan >= NV50_MAX_CHANNELS) return NV50_ERR_INVAL;
    os_lock();
    ch = &c->chans[chan];
    if (ch->active && !ch->owner && !ch->orphan && ch->client_type != NV50_CLIENT_GDI &&
        ch->client_type != NV50_CLIENT_DDRAW) {
        ch->owner = owner;
        r = NV50_OK;
    }
    os_unlock();
    return r;
}

/* the orphan channels the GPU is idle on, destroyed; how many still wait.
 * A BO_FREE the process left waiting for such a channel's fence (bo.c
 * pending_free_chan; not an orphan, it "is going anyway") goes right
 * after: that fence never moves again, and the id is the next
 * CHAN_CREATE's, whose fence would gate it from then on. */
static u32 reap_chans(struct nv50_core *c)
{
    u32 i, n = 0;
    if (!c->n_chan_orphans) return 0;
    for (i = 1; i < NV50_MAX_CHANNELS; i++) {
        struct nv50_chan *ch = &c->chans[i];
        u32 owner, type, ms;
        nv_bool handed, idle;
        if (!ch->active || !ch->orphan) continue;
        owner = ch->owner;
        type = ch->client_type;
        handed = ch->handed;
        ms = (u32)((os_time_us() - ch->orphan_us) / 1000u);
        idle = nv50_chan_gpu_idle(c, i);
        if (!idle && (!handed || ms < NV50_CHAN_MSEC)) continue;
        if (!idle) {
            /* CHAN_DESTROY handed it over and its work has not ended in
             * NV50_CHAN_MSEC: the teardown a destroy made after its drain,
             * with the context save kick bounded (rule 7: the state first) */
            os_err("owner: channel %u (%s) handed over by CHAN_DESTROY %u ms ago: the GPU still not idle on it, torn down",
                   i, nv50_client_name(type), ms);
            nv50_dump_hang_state(c, i);
        }
        /* idle: no drain again (it would hold the lock if a client kicked
         * meanwhile); fifo.c counts n_chan_orphans down */
        if (nv50_chan_teardown(c, i) != NV50_OK) continue;
        c->chans_reclaimed++;
        n++;
        if (handed)
            os_info("owner: channel %u (%s, owner %08x) handed over by CHAN_DESTROY destroyed, %u ms after it; %u channel(s) "
                    "still wait", i, nv50_client_name(type), owner, ms, c->n_chan_orphans);
        else
            os_info("owner: channel %u (%s) of destroyed process %08x destroyed, %u ms after the process; %u channel(s) "
                    "still wait", i, nv50_client_name(type), owner, ms, c->n_chan_orphans);
    }
    if (n) nv50_bo_reap(c);             /* frees gated on a channel that is gone */
    return c->n_chan_orphans;
}

/* the display's start lies inside b (VRAM BOs only) */
static nv_bool scanned_out(const struct nv50_bo *b, u32 base, nv_bool have_base)
{
    return have_base && b->domain == NV50_BO_DOMAIN_VRAM && base >= b->vram_offset &&
           (u64)base - b->vram_offset < b->size;
}

/* the orphans freed if the GPU is idle now, channels first; how many
 * (channels and BOs) are left */
static u32 reap_now(struct nv50_core *c)
{
    struct nv50_bo *b;
    struct nv50_scanout_status_out st;
    nv_bool have_base;
    u32 n = 0, kb = 0;
    reap_chans(c);
    if (!c->n_orphans) return c->n_chan_orphans;
    have_base = nv50_scanout_status(c, &st) == NV50_OK;
    for (b = c->bos; b && !(b->orphan && !scanned_out(b, st.base, have_base)); b = b->next) {}
    if (!b || !nv50_gpu_idle(c)) return c->n_orphans + c->n_chan_orphans;  /* only shown ones (no idle wait for them), or busy */
    for (;;) {                          /* bo.c frees by handle and edits the list: look again each time */
        for (b = c->bos; b && !(b->orphan && !scanned_out(b, st.base, have_base)); b = b->next) {}
        if (!b) break;
        n++;
        kb += kb_of(b);
        if (nv50_bo_free(c, b->handle, 0, 0) != NV50_OK) break;    /* bo_release counts n_orphans down */
    }
    if (n) {
        c->reclaimed += n;
        c->reclaimed_kb += kb;
        os_info("owner: %u buffer(s) (%u KB) of destroyed processes freed, %u still wait", n, kb, c->n_orphans);
    }
    return c->n_orphans + c->n_chan_orphans;
}

void nv50_owner_reap(struct nv50_core *c)
{
    os_lock();
    reap_now(c);
    os_unlock();
}

u32 nv50_owner_release_all(struct nv50_core *c, u32 owner, u32 wait_ms)
{
    struct nv50_bo *b;
    u32 i, n = 0, kb = 0, nch = 0, left;
    u64 now, limit;
    if (!owner) return 0;
    os_lock();
    now = os_time_us();
    for (i = 1; i < NV50_MAX_CHANNELS; i++) {
        struct nv50_chan *ch = &c->chans[i];
        if (ch->active && ch->owner == owner && !ch->orphan) {
            ch->orphan = NV_TRUE;
            ch->orphan_us = now;
            c->n_chan_orphans++;
            nch++;
        }
    }
    for (b = c->bos; b; b = b->next)    /* a BO_FREE waiting for its fence is going anyway */
        if (b->owner == owner && !b->orphan && !b->kernel && !b->pending_free_chan) {
            b->orphan = NV_TRUE;
            c->n_orphans++;
            n++;
            kb += kb_of(b);
        }
    os_unlock();
    if (!n && !nch) return 0;
    os_info("owner: process %08x destroyed with %u channel(s) and %u buffer(s) (%u KB) it owned", owner, nch, n, kb);
    limit = now + (u64)wait_ms * 1000ull;
    for (;;) {
        os_lock();
        left = reap_now(c);
        os_unlock();
        if (!left || os_time_us() >= limit) break;
        if (nv50_chan_any_errored(c) && !c->n_chan_orphans) break;  /* a killed channel never drains: no spinning */
        os_sleep_us(1000);
    }
    if (!left) return n + nch;
    /* rule 7: a dead process's channel that does not drain is a hang */
    for (i = 1; i < NV50_MAX_CHANNELS; i++) {
        struct nv50_chan *ch = &c->chans[i];
        if (!ch->active || !ch->orphan || ch->owner != owner || ch->orphan_us != now) continue;  /* this release's (pids are reused) */
        os_err("owner: channel %u (%s) of destroyed process %08x is not idle %u ms after it: it keeps its slot until "
               "the GPU is idle on it", i, nv50_client_name(ch->client_type), owner, wait_ms);
        nv50_dump_hang_state(c, i);
    }
    os_info("owner: %u channel(s) and %u buffer(s) wait: the GPU is busy or the display shows one", c->n_chan_orphans,
            c->n_orphans);
    return n + nch;
}

u32 nv50_owner_disown_all(struct nv50_core *c, u32 owner)
{
    struct nv50_bo *b;
    u32 i, n = 0;
    if (!owner) return 0;
    os_lock();
    for (i = 1; i < NV50_MAX_CHANNELS; i++)
        if (c->chans[i].active && c->chans[i].owner == owner && !c->chans[i].orphan) {
            c->chans[i].owner = 0;
            n++;
        }
    for (b = c->bos; b; b = b->next)
        if (b->owner == owner && !b->orphan) {
            b->owner = 0;
            n++;
        }
    os_unlock();
    return n;
}

u32 nv50_owner_held(struct nv50_core *c, u32 owner, u32 *kb)
{
    struct nv50_bo *b;
    u32 i, n = 0, k = 0;
    if (owner) {
        os_lock();
        for (i = 1; i < NV50_MAX_CHANNELS; i++)
            if (c->chans[i].active && c->chans[i].owner == owner && !c->chans[i].orphan) n++;
        for (b = c->bos; b; b = b->next)
            if (b->owner == owner && !b->orphan && !b->kernel && !b->pending_free_chan) {
                n++;
                k += kb_of(b);
            }
        os_unlock();
    }
    if (kb) *kb = k;
    return n;
}

/* ---- the gamma rule (core.h): a ramp kept while its program holds
 * buffers. The setter is a pid the VxD names (vxd/process.c); what it
 * holds is what BO_OWN and CHAN_OWN gave it. */

int nv50_gamma_set_by(struct nv50_core *c, const struct nv50_gamma *in, u32 pid)
{
    u32 held = 0, kb = 0, was = c->gamma_pid;
    int r = nv50_gamma_set(c, in);
    if (r != NV50_OK) return r;
    if (pid && nv50_native_gamma_is_on(c)) held = nv50_owner_held(c, pid, &kb);
    c->gamma_pid = held ? pid : 0u;
    if (c->gamma_pid && c->gamma_pid != was)
        os_info("gamma: process %08x sets a ramp holding %u buffer(s) and channel(s) (%u KB): kept across mode sets while "
                "it holds them", pid, held, kb);
    else if (!c->gamma_pid && was)
        os_info("gamma: process %08x's ramp replaced (%s by process %08x)", was,
                nv50_native_gamma_is_on(c) ? "a ramp that goes at the next mode set" : "the identity", pid);
    return r;
}

nv_bool nv50_gamma_mode_set_keep(struct nv50_core *c)
{
    u32 held = 0, kb = 0;
    nv_bool keep = NV_FALSE;
    if (c->gamma_pid && nv50_native_gamma_is_on(c)) {
        held = nv50_owner_held(c, c->gamma_pid, &kb);
        keep = held != 0;
        if (keep)
            os_info("gamma: the ramp of process %08x stays across this mode set (%u buffer(s) and channel(s), %u KB)",
                    c->gamma_pid, held, kb);
        else
            os_info("gamma: process %08x holds nothing now: this mode set loads the identity", c->gamma_pid);
    }
    nv50_native_gamma_keep(c, keep);
    return keep;
}

nv_bool nv50_gamma_owner_gone(struct nv50_core *c, u32 dead_pid)
{
    if (!c->gamma_pid) return NV_FALSE;
    if (!nv50_native_gamma_is_on(c)) {      /* a release, a give-up or a mode set took it: nothing to keep */
        c->gamma_pid = 0;
        return NV_FALSE;
    }
    if (dead_pid) return dead_pid == c->gamma_pid;
    return nv50_owner_held(c, c->gamma_pid, NULL) == 0;
}

void nv50_gamma_owner_end(struct nv50_core *c, nv_bool reset, const char *why)
{
    u32 pid = c->gamma_pid;
    c->gamma_pid = 0;
    if (!reset) {
        os_warn("gamma: process %08x %s: TEST HOOK (GammaDeathReset 0): its ramp stays", pid, why);
        return;
    }
    os_info("gamma: process %08x %s: the identity", pid, why);
    nv50_gamma_reset(c, why);
}

void nv50_bo_stats(struct nv50_core *c, struct nv50_bo_stats_out *out)
{
    struct nv50_bo *b;
    os_memset(out, 0, sizeof *out);
    os_lock();
    reap_now(c);
    for (b = c->bos; b; b = b->next) {
        out->count++;
        out->kb += kb_of(b);
        if (b->orphan) {
            out->waiting++;
            out->waiting_kb += kb_of(b);
        } else if (b->owner) {
            out->owned++;
            out->owned_kb += kb_of(b);
        }
    }
    out->reclaimed = c->reclaimed;
    out->reclaimed_kb = c->reclaimed_kb;
    {
        u32 i;
        for (i = 1; i < NV50_MAX_CHANNELS; i++)
            if (c->chans[i].active) out->channels++;
    }
    os_unlock();
}
