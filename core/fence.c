/* SPDX-License-Identifier: MIT */
/*
 * fence.c - sequence fences on a per-channel fence page.
 *
 * The pushbuffer side (pushbuf/pb.h: pb_fence()) emits Mesa's 3D-class
 * query release (nv50/nv50_screen.c nv50_screen_fence_emit) that writes
 * `seq` to word 0 of the channel's fence page; that is the only fence the
 * project uses (docs/hw/bringup.md "Fences" says why). This side reads it
 * back through the BAR1 mapping of the page and implements the timed wait
 * with hang diagnostics (CLAUDE.md rule 7).
 */
#include "nv50core/core.h"

u32 nv50_fence_current(struct nv50_core *c, u32 chan)
{
    struct nv50_chan *ch;
    if (chan == 0 || chan >= NV50_MAX_CHANNELS) return 0;
    ch = &c->chans[chan];
    if (!ch->active || !ch->fence || !ch->fence->cpu) return 0;
    return *(volatile u32 *)ch->fence->cpu;
}

int nv50_fence_wait(struct nv50_core *c, u32 chan, u32 seq, u32 timeout_ms)
{
    u64 start = os_time_us();
    u64 limit = start + (u64)timeout_ms * 1000ull;
    u32 spins = 0;

    if (chan == 0 || chan >= NV50_MAX_CHANNELS || !c->chans[chan].active) return NV50_ERR_INVAL;
    for (;;) {
        u32 cur = nv50_fence_current(c, chan);
        if ((s32)(cur - seq) >= 0) {
            nv50_bo_reap(c);
            return NV50_OK;
        }
        if (timeout_ms == 0) return NV50_ERR_TIMEOUT;
        if (c->chans[chan].errored) {
            os_err("fence: chan %u waiting for %u, current %u: channel errored", chan, seq, cur);
            nv50_dump_hang_state(c, chan);
            return NV50_ERR_HW;
        }
        if (os_time_us() >= limit) {
            /* rule 7: log before anything else happens */
            os_err("fence timeout: chan %u waiting for %u, current %u", chan, seq, cur);
            nv50_dump_hang_state(c, chan);
            return NV50_ERR_TIMEOUT;
        }
        /* Short spin, then yield. Without an interrupt line (or once intr.c
         * dropped it) run the interrupt handler from here so traps are
         * still decoded and acknowledged. */
        if (++spins < 1000) continue;
        if (!c->have_irq) nv50_intr(c);
        os_sleep_us(100);
    }
}
