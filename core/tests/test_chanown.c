/* SPDX-License-Identifier: MIT */
/*
 * test_chanown.c - the channels of a destroyed process (api.h CHAN_OWN,
 * core/owner.c, fifo.c nv50_chan_gpu_idle; docs/history/plans/opengl-plan.md
 * step G4: nv50gl.dll's channel goes with the game that crashed), no hardware.
 *
 * What is checked is ours: CHAN_OWN takes only an existing channel
 * without an owner that no other process shares; a release makes the
 * owner's channels orphans and destroys one only while the GPU is idle on
 * it (its IB and pushbuffer fetched, or the core stopped it, and PGRAPH
 * not busy: here the USER area and PGRAPH's STATUS, which the fake keeps
 * as plain storage), its slot coming back to the next CHAN_CREATE; words
 * written and never kicked (a process that died inside a frame) do not
 * keep it; the process's BOs go after its channel, and wait while any
 * channel has work, a BO_FREE it left gated on its channel's fence with
 * the channel; channels of other processes and of nobody are never
 * touched, a live owner's busy one included; a busy orphan keeps its slot
 * and is logged with the hang state, CHAN_DESTROY and CHAN_OWN leave it
 * alone, and every later look (BO_STATS, BO_ALLOC, CHAN_CREATE) tries
 * again; a disowned channel is never reclaimed.
 */
#include "testcore.h"
#include "hw/nv50_regs.h"
#include <stddef.h>

static struct nv50_core core;

static u32 chan_new(u32 type)
{
    struct nv50_chan_create_in in;
    struct nv50_chan_create_out out;
    memset(&in, 0, sizeof in);
    memset(&out, 0, sizeof out);
    in.client_type = type;
    in.pb_size = 0x10000;
    in.ib_entries = 256;
    CHECK_EQ(nv50_chan_create(&core, &in, 0, &out), NV50_OK);
    return out.chan;
}

static u32 bo_new(u32 owner)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out o;
    memset(&in, 0, sizeof in);
    memset(&o, 0, sizeof o);
    in.size = 0x10000;
    in.domain = NV50_BO_DOMAIN_VRAM;
    CHECK_EQ(nv50_bo_alloc(&core, &in, 0, &o), NV50_OK);
    if (owner) CHECK_EQ(nv50_bo_own(&core, o.handle, owner), NV50_OK);
    return o.handle;
}

/* IB_PUT ahead of IB_GET: kicked work PFIFO has not fetched */
static void busy(u32 chan)
{
    fake_set_reg(NV_USER_DMA_IB_PUT(chan), 5);
    fake_set_reg(NV_USER_DMA_IB_GET(chan), 2);
}

static void idle(u32 chan)
{
    fake_set_reg(NV_USER_DMA_IB_GET(chan), fake_reg(NV_USER_DMA_IB_PUT(chan)));
}

static struct nv50_bo_stats_out stats(void)
{
    struct nv50_bo_stats_out s;
    nv50_bo_stats(&core, &s);
    return s;
}

static nv_bool alive(u32 chan)
{
    return core.chans[chan].active;
}

int main(void)
{
    struct nv50_bo_stats_out s;
    u32 g1, g2, gdi, dd, tool, a, b, c, d, h, k, m, i;
    const u32 P = 0xfffd2065u, Q = 0xfffe71ebu, R = 0xffcf72e3u;
    char hang[64];

    CHECK(test_bringup(&core, NULL, 4) == NV50_OK);
    fake_set_reg(NV_PGRAPH_STATUS, 0);
    CHECK_EQ(NV50_IOCTL_CHAN_OWN, 0x0022);
    CHECK_EQ(NV50_CLIENT_GL, 5);
    CHECK_EQ(sizeof(struct nv50_chan_own_in), 8);
    CHECK_EQ(sizeof(struct nv50_bo_stats_out), 40);                 /* reserved became channels: no layout change */
    CHECK_EQ(offsetof(struct nv50_bo_stats_out, channels), 36);

    gdi = chan_new(NV50_CLIENT_GDI);
    dd = chan_new(NV50_CLIENT_DDRAW);
    g1 = chan_new(NV50_CLIENT_GL);
    g2 = chan_new(NV50_CLIENT_GL);
    tool = chan_new(NV50_CLIENT_TOOL);
    CHECK_EQ(stats().channels, 5);

    /* ---- CHAN_OWN: an existing channel without an owner, a non-zero
     * owner, never the shared ones ---- */
    CHECK_EQ(nv50_chan_own(&core, g1, 0), NV50_ERR_INVAL);
    CHECK_EQ(nv50_chan_own(&core, 0, P), NV50_ERR_INVAL);
    CHECK_EQ(nv50_chan_own(&core, NV50_MAX_CHANNELS, P), NV50_ERR_INVAL);
    CHECK_EQ(nv50_chan_own(&core, tool + 1, P), NV50_ERR_INVAL);   /* no such channel */
    CHECK_EQ(nv50_chan_own(&core, gdi, P), NV50_ERR_INVAL);        /* nv50.drv's */
    CHECK_EQ(nv50_chan_own(&core, dd, P), NV50_ERR_INVAL);         /* the HAL's, every process's */
    CHECK_EQ(nv50_chan_own(&core, g1, P), NV50_OK);
    CHECK_EQ(nv50_chan_own(&core, g1, P), NV50_ERR_INVAL);         /* owned already */
    CHECK_EQ(nv50_chan_own(&core, g1, Q), NV50_ERR_INVAL);
    CHECK_EQ(nv50_chan_own(&core, g2, Q), NV50_OK);
    CHECK_EQ(nv50_chan_own(&core, tool, R), NV50_OK);
    CHECK_EQ(core.chans[g1].owner, P);
    CHECK_EQ(core.chans[gdi].owner, 0);
    a = bo_new(P);
    b = bo_new(Q);

    /* ---- P dies inside a frame: words written into its pushbuffer and
     * never kicked (IB_PUT not moved). Q, alive, has work queued. P's
     * channel goes at once (the GPU is idle on it); its BO waits (Q's
     * work could still be running when PFIFO switches back); nothing of
     * Q's, R's or nobody's is touched ---- */
    {
        volatile u32 *pb = (volatile u32 *)core.chans[g1].pb->cpu;
        for (i = 0; i < 64; i++) pb[i] = 0x20010000u + i;  /* a half-written batch */
    }
    /* a BO_FREE it left waiting for its own fence (sequence 7; the page
     * says 0): not an orphan, it goes with the channel */
    d = bo_new(P);
    CHECK_EQ(nv50_bo_free_client(&core, d, g1, 7), NV50_OK);
    CHECK(nv50_bo_lookup(&core, d) != NULL);
    /* what each process holds (nv50_owner_held, the gamma rule's
     * question): P its channel and a, not d (freed, waiting for its
     * fence); Q its channel and b; nobody's are nobody's */
    CHECK_EQ(nv50_owner_held(&core, P, &k), 2);
    CHECK_EQ(k, 64);
    CHECK_EQ(nv50_owner_held(&core, Q, NULL), 2);
    CHECK_EQ(nv50_owner_held(&core, 0, &k), 0);
    CHECK_EQ(k, 0);
    busy(g2);
    fake_log_clear();
    CHECK_EQ(nv50_owner_release_all(&core, P, 5), 2);           /* one channel, one BO */
    CHECK_EQ(nv50_owner_held(&core, P, NULL), 0);               /* its BO waits as an orphan: nobody holds it */
    CHECK(!alive(g1));
    CHECK(nv50_bo_lookup(&core, d) == NULL);                    /* before the next CHAN_CREATE takes the id */
    CHECK_EQ(core.chans_reclaimed, 1);
    CHECK(alive(g2)); CHECK_EQ(core.chans[g2].owner, Q); CHECK(!core.chans[g2].orphan);
    CHECK(alive(gdi)); CHECK(alive(dd)); CHECK(alive(tool)); CHECK_EQ(core.chans[tool].owner, R);
    CHECK(nv50_bo_lookup(&core, a) != NULL);                    /* waits for Q's work */
    CHECK(nv50_bo_lookup(&core, b) != NULL && !nv50_bo_lookup(&core, b)->orphan);
    CHECK_EQ(core.n_chan_orphans, 0);
    CHECK_EQ(fake_log_count("hang state"), 0);                  /* nothing of P's hung */
    s = stats();
    CHECK_EQ(s.channels, 4);
    CHECK_EQ(s.waiting, 1);
    /* Q's work fetched: P's BO goes at the next look, Q's stays */
    idle(g2);
    s = stats();
    CHECK(nv50_bo_lookup(&core, a) == NULL);
    CHECK(nv50_bo_lookup(&core, b) != NULL);
    CHECK_EQ(s.waiting, 0);
    CHECK_EQ(s.reclaimed, 1);
    /* the slot comes back: the lowest free id (fifo.c), P's old one */
    h = chan_new(NV50_CLIENT_GL);
    CHECK_EQ(h, g1);
    CHECK_EQ(core.chans[h].owner, 0);                           /* nothing of P's carries over */
    CHECK(!core.chans[h].orphan);

    /* ---- the next game dies with a kick in flight: its channel keeps
     * the slot (logged with the hang state, once), CHAN_DESTROY and
     * CHAN_OWN leave it alone, every later look tries again; it goes when
     * its work is fetched and PGRAPH is idle, its BO right after ---- */
    CHECK_EQ(nv50_chan_own(&core, h, P), NV50_OK);              /* Win98 gave the new process P's pid */
    c = bo_new(P);
    busy(h);
    fake_log_clear();
    CHECK_EQ(nv50_owner_release_all(&core, P, 5), 2);
    CHECK(alive(h));
    CHECK(core.chans[h].orphan);
    CHECK_EQ(core.n_chan_orphans, 1);
    snprintf(hang, sizeof hang, "--- hang state, channel %u ---", h);
    CHECK_EQ(fake_log_count(hang), 1);                          /* rule 7 */
    CHECK_EQ(fake_log_count("keeps its slot"), 1);
    CHECK_EQ(nv50_chan_destroy_client(&core, h), NV50_ERR_INVAL);
    CHECK(alive(h));
    CHECK_EQ(nv50_chan_own(&core, h, Q), NV50_ERR_INVAL);       /* an orphan takes no new owner */
    CHECK_EQ(nv50_owner_release_all(&core, P, 5), 0);           /* a second Destroy_Process for the pid: nothing new */
    (void)bo_new(0);                                            /* BO_ALLOC looks again: still busy */
    CHECK(alive(h));
    CHECK(nv50_bo_lookup(&core, c) != NULL);
    s = stats();
    CHECK_EQ(s.channels, 5);
    CHECK_EQ(s.waiting, 1);
    idle(h);
    fake_set_reg(NV_PGRAPH_STATUS, NV_PGRAPH_STATUS_ALL);      /* fetched, but PGRAPH still runs something */
    s = stats();
    CHECK(alive(h));
    CHECK(nv50_bo_lookup(&core, c) != NULL);
    fake_set_reg(NV_PGRAPH_STATUS, 0);
    s = stats();
    CHECK(!alive(h));
    CHECK(nv50_bo_lookup(&core, c) == NULL);
    CHECK_EQ(s.channels, 4);
    CHECK_EQ(s.waiting, 0);
    CHECK_EQ(core.n_chan_orphans, 0);
    CHECK_EQ(core.chans_reclaimed, 2);
    CHECK_EQ(nv50_chan_destroy_client(&core, h), NV50_ERR_INVAL);   /* gone: nothing to destroy */

    /* ---- a channel the core stopped after a fault (errored: it never
     * looks drained) goes once PGRAPH is idle; while PGRAPH is busy it
     * waits, and CHAN_CREATE takes the slot back as soon as it is ---- */
    k = chan_new(NV50_CLIENT_GL);
    CHECK_EQ(nv50_chan_own(&core, k, P), NV50_OK);
    busy(k);
    nv50_chan_kill(&core, k);
    CHECK(core.chans[k].errored);
    fake_set_reg(NV_PGRAPH_STATUS, NV_PGRAPH_STATUS_ALL);
    CHECK_EQ(nv50_owner_release_all(&core, P, 3), 1);
    CHECK(alive(k));
    fake_set_reg(NV_PGRAPH_STATUS, 0);
    m = chan_new(NV50_CLIENT_GL);                               /* reaps first: k's slot */
    CHECK_EQ(m, k);
    CHECK(!core.chans[m].errored);
    CHECK(!core.chans[m].orphan);
    CHECK_EQ(core.n_chan_orphans, 0);
    idle(m);                                                    /* the fake's USER area is plain storage: k's words */

    /* ---- a pid created again without its Destroy_Process (process.c):
     * the channel becomes nobody's and is never reclaimed ---- */
    CHECK_EQ(nv50_chan_own(&core, m, R), NV50_OK);
    CHECK_EQ(nv50_owner_disown_all(&core, R), 2);               /* m and tool */
    CHECK_EQ(nv50_owner_release_all(&core, R, 5), 0);
    CHECK(alive(m)); CHECK(alive(tool));
    CHECK_EQ(core.chans[m].owner, 0);

    /* ---- a live owner's own cleanup: CHAN_DESTROY of its channel works
     * as before; its death then has only the BO left ---- */
    CHECK_EQ(nv50_chan_destroy_client(&core, g2), NV50_OK);
    CHECK(!alive(g2));
    CHECK_EQ(nv50_owner_release_all(&core, Q, 5), 1);
    CHECK(nv50_bo_lookup(&core, b) == NULL);

    CHECK(alive(gdi)); CHECK(alive(dd));
    CHECK_EQ(core.n_chan_orphans, 0);
    CHECK_EQ(core.n_orphans, 0);
    CHECK_EQ(fake_lock_depth(), 0);
    nv50_core_close(&core);
    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
