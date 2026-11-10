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
 */
#include "nv50core/core.h"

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

/* the display's start lies inside b (VRAM BOs only) */
static nv_bool scanned_out(const struct nv50_bo *b, u32 base, nv_bool have_base)
{
    return have_base && b->domain == NV50_BO_DOMAIN_VRAM && base >= b->vram_offset &&
           (u64)base - b->vram_offset < b->size;
}

/* the orphans freed if the GPU is idle now; how many are left */
static u32 reap_now(struct nv50_core *c)
{
    struct nv50_bo *b;
    struct nv50_scanout_status_out st;
    nv_bool have_base;
    u32 n = 0, kb = 0;
    if (!c->n_orphans) return 0;
    have_base = nv50_scanout_status(c, &st) == NV50_OK;
    for (b = c->bos; b && !(b->orphan && !scanned_out(b, st.base, have_base)); b = b->next) {}
    if (!b || !nv50_gpu_idle(c)) return c->n_orphans;   /* only shown ones (no idle wait for them), or busy */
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
    return c->n_orphans;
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
    u32 i, n = 0, kb = 0, left;
    u64 limit;
    if (!owner) return 0;
    for (i = 1; i < NV50_MAX_CHANNELS; i++)     /* none today: channels are never owned */
        if (c->chans[i].active && c->chans[i].owner == owner)
            nv50_chan_destroy(c, i);
    os_lock();
    for (b = c->bos; b; b = b->next)    /* a BO_FREE waiting for its fence is going anyway */
        if (b->owner == owner && !b->orphan && !b->kernel && !b->pending_free_chan) {
            b->orphan = NV_TRUE;
            c->n_orphans++;
            n++;
            kb += kb_of(b);
        }
    os_unlock();
    if (!n) return 0;
    os_info("owner: process %08x destroyed with %u buffer(s) (%u KB) it owned", owner, n, kb);
    if (nv50_chan_any_errored(c)) wait_ms = 0;  /* that channel never drains: no spinning at every destroy */
    limit = os_time_us() + (u64)wait_ms * 1000ull;
    for (;;) {
        os_lock();
        left = reap_now(c);
        os_unlock();
        if (!left || os_time_us() >= limit) break;
        os_sleep_us(1000);
    }
    if (left) os_info("owner: %u buffer(s) wait: the GPU is busy or the display shows one", left);
    return n;
}

u32 nv50_owner_disown_all(struct nv50_core *c, u32 owner)
{
    struct nv50_bo *b;
    u32 n = 0;
    if (!owner) return 0;
    os_lock();
    for (b = c->bos; b; b = b->next)
        if (b->owner == owner && !b->orphan) {
            b->owner = 0;
            n++;
        }
    os_unlock();
    return n;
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
    os_unlock();
}
