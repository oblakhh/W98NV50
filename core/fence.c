/*
 * fence.c - sequence fences on a per-channel fence page.
 *
 * The pushbuffer side (pushbuf/pb.h: pb_fence()) emits a semaphore release
 * on the 3D or M2MF subchannel that writes `seq` to the fence page. This
 * side reads it back and implements the timed wait with hang diagnostics
 * (CLAUDE.md rule 7).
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

    for (;;) {
        u32 cur = nv50_fence_current(c, chan);
        if ((s32)(cur - seq) >= 0) return NV50_OK;
        if (timeout_ms == 0) return NV50_ERR_TIMEOUT;
        if (os_time_us() >= limit) {
            os_err("fence timeout: chan %u waiting for %u, current %u", chan, seq, cur);
            nv50_dump_hang_state(c, chan);
            return NV50_ERR_TIMEOUT;
        }
        /* Short spin, then yield; an interrupt-driven wakeup replaces the
         * sleep once intr.c wires the semaphore/ nonstall interrupt. */
        if (++spins < 1000) continue;
        os_sleep_us(100);
    }
}
