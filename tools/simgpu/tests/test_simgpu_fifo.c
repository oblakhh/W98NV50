/* SPDX-License-Identifier: MIT */
/* test_simgpu_fifo.c - PFIFO: channel table, playlist, RAMFC load/save,
 * IB entries, every pushbuffer command form, subchannel binding through
 * RAMHT, semaphores, the reference counter, pusher/puller errors and the
 * PFIFO interrupt, stepping with autorun off, NV4-style DMA mode. */
#include "sgt.h"

/* METHOD events in order: returns how many matched the expected list */
struct mexp { u32 subc, cls, mthd, data; };
static void check_methods(struct sgt *t, u32 from, const struct mexp *e, u32 n, int line)
{
    u32 i, k = 0;
    for (i = from; i < t->nev && k < n; i++) {
        const struct simgpu_event *v = &t->ev[i];
        if (v->kind != SIMGPU_EV_METHOD)
            continue;
        if (v->a != CH || v->b != (e[k].subc << 16 | e[k].cls) || v->c != e[k].mthd || v->d != e[k].data) {
            sgt_fails++;
            fprintf(stderr, "FAIL line %d: method %u: got ch %u b 0x%x m 0x%x d 0x%x, want b 0x%x m 0x%x d 0x%x\n",
                    line, k, v->a, v->b, v->c, v->d, e[k].subc << 16 | e[k].cls, e[k].mthd, e[k].data);
        }
        k++;
    }
    if (k != n) {
        sgt_fails++;
        fprintf(stderr, "FAIL line %d: %u of %u methods seen\n", line, k, n);
    }
    for (; i < t->nev; i++)
        if (t->ev[i].kind == SIMGPU_EV_METHOD) {
            sgt_fails++;
            fprintf(stderr, "FAIL line %d: extra method 0x%x\n", line, t->ev[i].c);
            break;
        }
}

static void test_command_forms(void)
{
    struct sgt t;
    u32 from;
    struct mexp e[] = {
        { 2, 0, 0, H_M2MF },
        { 2, NV50_M2MF_CLASS, 0x30c, 0xa },          /* increasing */
        { 2, NV50_M2MF_CLASS, 0x310, 0xb },
        { 2, NV50_M2MF_CLASS, 0x314, 0xc },
        { 2, NV50_M2MF_CLASS, 0x320, 0xd },          /* non-increasing */
        { 2, NV50_M2MF_CLASS, 0x320, 0xe },
        { 2, NV50_M2MF_CLASS, 0x31c, 0xf0 },         /* long non-increasing */
        { 2, NV50_M2MF_CLASS, 0x31c, 0xf1 },
        { 2, NV50_M2MF_CLASS, 0x31c, 0xf2 },
        { 2, NV50_M2MF_CLASS, 0x318, 0x5 },          /* after the SLI-masked part */
        { 0, 0, 0x50, 0x1234 },                      /* REF_CNT on an unbound subchannel */
    };
    sgt_open(&t, NULL);
    sgt_global_init(&t);
    /* SLI enabled for this channel, mask 0x1 (RAMFC.SLI = PFIFO.SLI layout) */
    sgt_channel(&t);
    simgpu_wr32(t.g, NV_PFIFO_CHAN_TABLE(CH), RAMFC >> 8);
    vwr(&t, RAMFC + NV_G80_RAMFC_SLI, NV_PFIFO_SLI_ENABLE | NV_PFIFO_SLI_ACTIVE | 0x1);
    simgpu_wr32(t.g, NV_PFIFO_CHAN_TABLE(CH), RAMFC >> 8 | NV_PFIFO_CHAN_TABLE_ENABLE);
    from = t.nev;

    sgt_begin(&t);
    sgt_m(&t, 2, 0, H_M2MF);
    sgt_w(&t, hdr_inc(2, 0x30c, 3)); sgt_w(&t, 0xa); sgt_w(&t, 0xb); sgt_w(&t, 0xc);
    sgt_w(&t, hdr_inc(2, 0x400, 0));                 /* zero count: nothing */
    sgt_w(&t, hdr_ni(2, 0x320, 2)); sgt_w(&t, 0xd); sgt_w(&t, 0xe);
    sgt_w(&t, hdr_long_ni(2, 0x31c)); sgt_w(&t, 3); sgt_w(&t, 0xf0); sgt_w(&t, 0xf1); sgt_w(&t, 0xf2);
    sgt_w(&t, 0x00010000u | 0x2u << 4);              /* SLI conditional: mask 2 & 1 = 0 */
    sgt_m(&t, 2, 0x318, 0x99);                       /* dropped */
    sgt_w(&t, 0x00010000u | 0x3u << 4);              /* active again */
    sgt_m(&t, 2, 0x318, 0x5);
    sgt_kick(&t);
    /* a second IB entry, NON_MAIN */
    sgt_begin(&t);
    sgt_m(&t, 0, 0x50, 0x1234);
    sgt_ib_entry(&t, t.seg, (t.pb - t.seg) / 4, (u32)(NV_IB_ENTRY_NON_MAIN >> 32));
    simgpu_wr32(t.g, NV_USER_DMA_IB_PUT(CH), t.ib_put);

    check_methods(&t, from, e, sizeof(e) / sizeof(e[0]), __LINE__);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0x1234);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_IB_GET(CH)), 2);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_IB_PUT(CH)), 2);
    /* DMA_MGET follows the main pushbuffer only (dma-pusher.rst) */
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_DMA_MGET(CH)), t.seg);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_DMA_MGET_HIGH(CH)), NV_USER_DMA_DMA_MGET_HIGH_VALID);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_DMA_GET(CH)), t.pb);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CHAN_TABLE(CH)), RAMFC >> 8 | NV_PFIFO_CHAN_TABLE_ENABLE);
    /* CACHE1 shows the last channel */
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CACHE1_PUSH1) & NV_PFIFO_CACHE1_PUSH1_CHID__MASK, CH);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CACHE1_IB_GET), 2);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    CHECK_EQ(simgpu_warn_count(t.g), 0);     /* incl. no RAMHT entry off its hash slot */

    /* unload: the channel's state goes back to its RAMFC */
    simgpu_wr32(t.g, NV_PFIFO_CHAN_TABLE(CH), RAMFC >> 8);
    CHECK_EQ(vrd(&t, RAMFC + NV_G80_RAMFC_IB_GET), 2);
    CHECK_EQ(vrd(&t, RAMFC + NV_G80_RAMFC_REF), 0x1234);
    CHECK_EQ(vrd(&t, RAMFC + NV_G80_RAMFC_ENGINE) & 0xf00, 0x100);   /* subc 2: PGRAPH */
    /* IB_PUT written while unloaded is kept across the reload */
    sgt_begin(&t);
    sgt_m(&t, 0, 0x50, 0x777);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CHAN_TABLE(CH)) & NV_PFIFO_CHAN_TABLE_PENDING, NV_PFIFO_CHAN_TABLE_PENDING);
    simgpu_wr32(t.g, NV_PFIFO_CHAN_TABLE(CH), RAMFC >> 8 | NV_PFIFO_CHAN_TABLE_ENABLE);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0x777);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CHAN_TABLE(CH)) & NV_PFIFO_CHAN_TABLE_PENDING, 0);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    sgt_close(&t);
}

static void test_schedule(void)
{
    struct sgt t;
    sgt_full(&t);
    /* not in the playlist: no progress, PENDING */
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_PLAYLIST_LEN, 0);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x50, 1);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0);
    CHECK(simgpu_rd32(t.g, NV_PFIFO_CHAN_TABLE(CH)) & NV_PFIFO_CHAN_TABLE_PENDING);
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_PLAYLIST_LEN, 1);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 1);
    /* puller access off: stops */
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_PULL0, 0);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x50, 2);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 1);
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_PULL0, NV_PFIFO_CACHE1_PULL0_ACCESS);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 2);
    CHECK_EQ(simgpu_error_count(t.g), 0);

    /* autorun off: simgpu_step does the work, budgeted */
    simgpu_set_autorun(t.g, 0);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x50, 3);
    sgt_m(&t, 0, 0x50, 4);
    sgt_m(&t, 0, 0x50, 5);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 2);
    CHECK_EQ(simgpu_step(t.g, 2), 2);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 4);
    CHECK_EQ(simgpu_step(t.g, 100), 1);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 5);
    CHECK_EQ(simgpu_step(t.g, 100), 0);
    simgpu_set_autorun(t.g, 1);

    /* playlist and channel table misuse */
    vwr(&t, PLAYLIST + 4, 0);
    vwr(&t, PLAYLIST + 8, CH);
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_PLAYLIST_LEN, 3);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_CHAN_SETUP), 2);    /* chid 0, duplicate */
    simgpu_wr32(t.g, NV_PFIFO_CHAN_TABLE(5), RAMFC >> 8 | 1u << 24 | NV_PFIFO_CHAN_TABLE_ENABLE);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_BAD_TARGET), 1);
    /* USER area misuse */
    simgpu_wr32(t.g, NV_USER_DMA_IB_PUT(0), 1);
    simgpu_wr32(t.g, NV_USER_DMA_IB_PUT(CH), 1u << IB_ORDER);
    simgpu_wr32(t.g, NV_USER_DMA_IB_GET(CH), 0);
    simgpu_wr32(t.g, NV_USER_DMA_DMA_PUT(CH), 0);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_CHAN_USER), 2);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_MMIO_READONLY), 2);
    sgt_close(&t);
}

static void pusher_err(struct sgt *t, u32 code, u32 errs_before)
{
    CHECK_EQ(sgt_count(t, SIMGPU_EV_ERROR, code), 1);
    CHECK_EQ(simgpu_error_count(t->g), errs_before + 1);
    CHECK(simgpu_rd32(t->g, NV_PFIFO_INTR) & NV_PFIFO_INTR_DMA_PUSHER);
    simgpu_wr32(t->g, NV_PFIFO_INTR, NV_PFIFO_INTR_DMA_PUSHER);
    t->nev = 0;
}

static void test_pusher_errors(void)
{
    struct sgt t;
    u32 e;
    sgt_full(&t);
    simgpu_wr32(t.g, NV_PMC_INTR_EN_HOST, NV_PMC_INTR_EN_HOST_HARDWARE);

    /* IB_EMPTY: zero-length entry */
    sgt_ib_entry(&t, PBUF, 0, 0);
    simgpu_wr32(t.g, NV_USER_DMA_IB_PUT(CH), t.ib_put);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CACHE1_DMA_STATE) >> 29, 5);
    CHECK(simgpu_irq_line(t.g));
    CHECK(simgpu_rd32(t.g, NV_PMC_INTR_HOST) & NV_PMC_INTR_HOST_PFIFO);
    e = simgpu_error_count(t.g);
    pusher_err(&t, SIMGPU_ERR_IB_ENTRY, e - 1);
    CHECK(!simgpu_irq_line(t.g));

    /* halted channels make no progress until the ack */
    e = simgpu_error_count(t.g);
    sgt_begin(&t);
    sgt_w(&t, 0x00000001u);         /* NV1A jump form: invalid in IB mode */
    sgt_kick(&t);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x50, 0x55);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0);
    pusher_err(&t, SIMGPU_ERR_PB_CMD, e);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0x55);

    /* INVALID_MTHD: method 0x4 is not a puller method */
    e = simgpu_error_count(t.g);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x4, 1);
    sgt_kick(&t);
    pusher_err(&t, SIMGPU_ERR_PB_MTHD, e);

    /* MEM_FAULT: pushbuffer at an unmapped VA (page 1 has no PTE) */
    e = simgpu_error_count(t.g);
    sgt_ib_entry(&t, 0x1000, 4, 0);
    simgpu_wr32(t.g, NV_USER_DMA_IB_PUT(CH), t.ib_put);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_FAULT, NV_G80_VM_FAULT_PAGE_NOT_PRESENT), 1);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_VM_FAULT), 1);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_PB_MEM_FAULT), 1);
    CHECK_EQ(simgpu_error_count(t.g), e + 2);
    simgpu_wr32(t.g, NV_PFIFO_INTR, NV_PFIFO_INTR_DMA_PUSHER);
    t.nev = 0;

    /* undocumented IB entry bits: warnings, not errors */
    e = simgpu_error_count(t.g);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x50, 0x66);
    sgt_ib_entry(&t, t.seg, (t.pb - t.seg) / 4, (u32)(NV_IB_ENTRY_UNK40 >> 32));
    simgpu_wr32(t.g, NV_USER_DMA_IB_PUT(CH), t.ib_put);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0x66);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_DOC_AMBIGUOUS), 1);
    CHECK_EQ(simgpu_error_count(t.g), e);
    sgt_close(&t);
}

static void test_objects(void)
{
    struct sgt t;
    u32 e;
    sgt_full(&t);
    /* RAMHT miss: CACHE_ERROR, channel halted until the ack */
    sgt_begin(&t);
    sgt_m(&t, 1, 0, 0x12345678);
    sgt_m(&t, 0, 0x50, 0x10);
    sgt_kick(&t);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_RAMHT_MISS), 1);
    CHECK(simgpu_rd32(t.g, NV_PFIFO_INTR) & NV_PFIFO_INTR_CACHE_ERROR);
    CHECK(simgpu_rd32(t.g, NV_PFIFO_CACHE1_PULL0) & NV_PFIFO_CACHE1_PULL0_HASH_FAILED);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0);
    simgpu_wr32(t.g, NV_PFIFO_INTR, NV_PFIFO_INTR_CACHE_ERROR);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0x10);
    /* a method on a subchannel with nothing bound */
    e = simgpu_error_count(t.g);
    sgt_begin(&t);
    sgt_m(&t, 5, 0x200, 1);
    sgt_kick(&t);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_EMPTY_SUBCHANNEL), 1);
    simgpu_wr32(t.g, NV_PFIFO_INTR, NV_PFIFO_INTR_CACHE_ERROR);
    /* binding an object of the SOFTWARE engine (a DMA object) */
    sgt_begin(&t);
    sgt_m(&t, 4, 0, H_SWDMA);
    sgt_kick(&t);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_EMPTY_SUBCHANNEL), 2);
    simgpu_wr32(t.g, NV_PFIFO_INTR, NV_PFIFO_INTR_CACHE_ERROR);
    CHECK_EQ(simgpu_error_count(t.g), e + 2);
    /* binding all three classes; methods carry the class */
    t.nev = 0;
    sgt_begin(&t);
    sgt_m(&t, 1, 0, H_M2MF);
    sgt_m(&t, 2, 0, H_2D);
    sgt_m(&t, 3, 0, H_3D);
    sgt_m(&t, 1, 0x100, 0);
    sgt_m(&t, 2, 0x100, 0);
    sgt_m(&t, 3, 0x100, 0);
    sgt_kick(&t);
    {
        struct mexp x[] = {
            { 1, 0, 0, H_M2MF }, { 2, 0, 0, H_2D }, { 3, 0, 0, H_3D },
            { 1, NV50_M2MF_CLASS, 0x100, 0 }, { 2, NV50_2D_CLASS, 0x100, 0 }, { 3, NV50_3D_CLASS, 0x100, 0 },
        };
        check_methods(&t, 0, x, 6, __LINE__);
    }
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_CTXCTL_CUR), (INST >> 12) | NV_PGRAPH_CTXCTL_CUR_VALID);
    CHECK_EQ(simgpu_error_count(t.g), e + 2);
    /* a class G92 does not have: ILLEGAL_CLASS, PGRAPH stalls until acked */
    sgt_begin(&t);
    sgt_m(&t, 6, 0, H_BAD);
    sgt_m(&t, 1, 0x100, 0);
    sgt_kick(&t);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_GR_CLASS), 1);
    CHECK(simgpu_rd32(t.g, NV_PGRAPH_INTR) & NV_PGRAPH_INTR_ILLEGAL_CLASS);
    CHECK(simgpu_rd32(t.g, NV_PMC_INTR_HOST) & NV_PMC_INTR_HOST_PGRAPH);
    CHECK(simgpu_rd32(t.g, NV_PFIFO_CHAN_TABLE(CH)) & NV_PFIFO_CHAN_TABLE_PENDING);
    simgpu_wr32(t.g, NV_PGRAPH_INTR, NV_PGRAPH_INTR_ILLEGAL_CLASS);
    CHECK(!(simgpu_rd32(t.g, NV_PFIFO_CHAN_TABLE(CH)) & NV_PFIFO_CHAN_TABLE_PENDING));
    sgt_close(&t);
}

static void test_semaphores(void)
{
    struct sgt t;
    u32 e, t0;
    sgt_full(&t);
    simgpu_wr32(t.g, NV_PMC_INTR_EN_HOST, NV_PMC_INTR_EN_HOST_HARDWARE);
    /* new-style release (puller.rst): {sequence, 0, 64-bit PTIMER} */
    t0 = (u32)simgpu_time_ns(t.g);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x60, H_VM);                       /* DMA_SEMAPHORE */
    sgt_m(&t, 0, 0x10, 0);                          /* SEMAPHORE_ADDRESS_HIGH */
    sgt_m(&t, 0, 0x14, DATA + 0x100);               /* SEMAPHORE_ADDRESS_LOW */
    sgt_m(&t, 0, 0x18, 0x42);                       /* SEMAPHORE_SEQUENCE */
    sgt_m(&t, 0, 0x1c, 2);                          /* TRIGGER: WRITE_LONG */
    /* old-style through a DMA object with base DATA */
    sgt_m(&t, 0, 0x60, H_SMALL);
    sgt_m(&t, 0, 0x64, 0x200);                      /* SEMAPHORE_OFFSET */
    sgt_m(&t, 0, 0x6c, 0x77);                       /* SEMAPHORE_RELEASE */
    sgt_kick(&t);
    CHECK_EQ(vrd(&t, DATA + 0x100), 0x42);
    CHECK_EQ(vrd(&t, DATA + 0x104), 0);
    CHECK(vrd(&t, DATA + 0x108) > t0 && (vrd(&t, DATA + 0x108) & 0x1f) == 0);
    CHECK_EQ(vrd(&t, DATA + 0x200), 0x77);
    CHECK_EQ(simgpu_error_count(t.g), 0);

    /* acquire GEQUAL blocks until memory catches up */
    vwr(&t, DATA + 0x300, 3);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x60, H_VM);
    sgt_m(&t, 0, 0x14, DATA + 0x300);
    sgt_m(&t, 0, 0x18, 5);
    sgt_m(&t, 0, 0x1c, 4);                          /* ACQUIRE_GEQUAL */
    sgt_m(&t, 0, 0x50, 0xacc);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0);
    CHECK(simgpu_rd32(t.g, NV_PFIFO_CACHE1_PULL1) & NV_PFIFO_CACHE1_PULL1_ACQUIRE_ACTIVE);
    vwr(&t, DATA + 0x300, 4);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0);
    vwr(&t, DATA + 0x300, 6);                       /* >= 5: passes */
    simgpu_rd32(t.g, NV_PMC_ID);                    /* any access lets the model retry */
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0xacc);
    /* acquire EQUAL, old style */
    sgt_begin(&t);
    sgt_m(&t, 0, 0x60, H_SMALL);
    sgt_m(&t, 0, 0x64, 0x400);
    sgt_m(&t, 0, 0x68, 9);                          /* SEMAPHORE_ACQUIRE */
    sgt_m(&t, 0, 0x50, 0xacd);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0xacc);
    vwr(&t, DATA + 0x400, 10);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0xacc);
    vwr(&t, DATA + 0x400, 9);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0xacd);
    /* NOTIFY_INTR -> PFIFO INTR.NOTIFY -> PMC line 8 */
    CHECK(!simgpu_irq_line(t.g));
    sgt_begin(&t);
    sgt_m(&t, 0, 0x20, 0);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_INTR), NV_PFIFO_INTR_NOTIFY);
    CHECK_EQ(simgpu_rd32(t.g, NV_PMC_INTR_HOST), NV_PMC_INTR_HOST_PFIFO);
    CHECK(simgpu_irq_line(t.g));
    simgpu_wr32(t.g, NV_PFIFO_INTR_EN, 0);
    CHECK(!simgpu_irq_line(t.g));
    simgpu_wr32(t.g, NV_PFIFO_INTR_EN, 0xffffffffu);
    simgpu_wr32(t.g, NV_PFIFO_INTR, NV_PFIFO_INTR_NOTIFY);
    CHECK(!simgpu_irq_line(t.g));
    CHECK_EQ(simgpu_error_count(t.g), 0);

    /* errors: SEMAPHORE interrupt, PULL0.SEMAPHORE_ERROR */
    e = simgpu_error_count(t.g);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x14, 0x102);
    sgt_kick(&t);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_SEMAPHORE), 1);
    CHECK_EQ((simgpu_rd32(t.g, NV_PFIFO_CACHE1_PULL0) >> 20) & 0xf, 1);    /* ADDRESS_UNALIGNED */
    CHECK(simgpu_rd32(t.g, NV_PFIFO_INTR) & NV_PFIFO_INTR_SEMAPHORE);
    simgpu_wr32(t.g, NV_PFIFO_INTR, NV_PFIFO_INTR_SEMAPHORE);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x10, 0x100);                      /* over 40 bits */
    sgt_kick(&t);
    CHECK_EQ((simgpu_rd32(t.g, NV_PFIFO_CACHE1_PULL0) >> 20) & 0xf, 3);
    simgpu_wr32(t.g, NV_PFIFO_INTR, NV_PFIFO_INTR_SEMAPHORE);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x60, H_VM);
    sgt_m(&t, 0, 0x10, 0);
    sgt_m(&t, 0, 0x14, 0x1000);                     /* unmapped page */
    sgt_m(&t, 0, 0x1c, 2);
    sgt_kick(&t);
    CHECK_EQ((simgpu_rd32(t.g, NV_PFIFO_CACHE1_PULL0) >> 20) & 0xf, 4);    /* MEM_FAULT */
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_FAULT, ~0u), 1);
    simgpu_wr32(t.g, NV_PFIFO_INTR, NV_PFIFO_INTR_SEMAPHORE);
    CHECK_EQ(simgpu_error_count(t.g), e + 4);       /* 3 SEMAPHORE + 1 VM_FAULT */
    sgt_close(&t);

    /* release without SEMAPHORE_OFFSET: INVALID_STATE */
    sgt_full(&t);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x6c, 1);
    sgt_kick(&t);
    CHECK_EQ((simgpu_rd32(t.g, NV_PFIFO_CACHE1_PULL0) >> 20) & 0xf, 2);
    sgt_close(&t);
}

/* NV4-style DMA mode (dma-pusher.rst): DMA_PUT through USER, jumps, call
 * and return. */
static void test_dma_mode(void)
{
    struct sgt t;
    sgt_full(&t);
    simgpu_wr32(t.g, NV_PFIFO_CHAN_TABLE(CH), RAMFC >> 8);
    vwr(&t, RAMFC + NV_G80_RAMFC_DMA_FETCH, 0);
    vwr(&t, RAMFC + NV_G80_RAMFC_DMA_GET, PBUF);
    vwr(&t, RAMFC + NV_G80_RAMFC_DMA_PUT, PBUF);
    vwr(&t, RAMFC + NV_G80_RAMFC_DMA_LIMIT, 0x00ffffffu);
    simgpu_wr32(t.g, NV_PFIFO_CHAN_TABLE(CH), RAMFC >> 8 | NV_PFIFO_CHAN_TABLE_ENABLE);
    /* main: REF 1; call sub; REF 3; jump to 0x820000 */
    vwr(&t, PBUF + 0x00, hdr_inc(0, 0x50, 1)); vwr(&t, PBUF + 0x04, 1);
    vwr(&t, PBUF + 0x08, 0x818000u | 2);
    vwr(&t, PBUF + 0x0c, hdr_inc(0, 0x50, 1)); vwr(&t, PBUF + 0x10, 3);
    vwr(&t, PBUF + 0x14, 0x820000u | 1);
    /* subroutine: REF 2, return */
    vwr(&t, 0x818000, hdr_inc(0, 0x50, 1)); vwr(&t, 0x818004, 2);
    vwr(&t, 0x818008, 0x00020000u);
    /* jump target: old-style jump back to PBUF + 0x18, then REF 4 there */
    vwr(&t, 0x820000, 0x20000000u | (PBUF + 0x18));
    vwr(&t, PBUF + 0x18, hdr_inc(0, 0x50, 1)); vwr(&t, PBUF + 0x1c, 4);
    t.nev = 0;
    simgpu_wr32(t.g, NV_USER_DMA_DMA_PUT(CH), PBUF + 0x20);
    {
        struct mexp x[] = { { 0, 0, 0x50, 1 }, { 0, 0, 0x50, 2 }, { 0, 0, 0x50, 3 }, { 0, 0, 0x50, 4 } };
        check_methods(&t, 0, x, 4, __LINE__);
    }
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_DMA_GET(CH)), PBUF + 0x20);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    /* return without call */
    vwr(&t, PBUF + 0x20, 0x00020000u);
    simgpu_wr32(t.g, NV_USER_DMA_DMA_PUT(CH), PBUF + 0x24);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_PB_CMD), 1);
    sgt_close(&t);
}

/* A second channel (chid 5) sharing CH's channel structure, with its own
 * RAMFC at 0xe0000 and IB ring at 0x880000 of 2^order entries. */
#define CH2       5u
#define RAMFC2    0xe0000u
#define IBRING2   0x880000u
static void second_channel(struct sgt *t, u32 order)
{
    memcpy(t->vram + RAMFC2, t->vram + RAMFC, 0x100);
    vwr(t, RAMFC2 + NV_G80_RAMFC_IB_ADDRESS_LOW, IBRING2);
    vwr(t, RAMFC2 + NV_G80_RAMFC_IB_CONFIG, order << NV_PFIFO_CACHE1_IB_CONFIG_ORDER__SHIFT);
    vwr(t, RAMFC2 + NV_G80_RAMFC_IB_PUT, 0);
    vwr(t, RAMFC2 + NV_G80_RAMFC_IB_GET, 0);
    simgpu_wr32(t->g, NV_PFIFO_CHAN_TABLE(CH2), RAMFC2 >> 8 | NV_PFIFO_CHAN_TABLE_ENABLE);
}

static void ib2_entry(struct sgt *t, u32 idx, u32 addr, u32 words)
{
    vwr(t, IBRING2 + idx * 8, addr);
    vwr(t, IBRING2 + idx * 8 + 4, words << (NV_IB_ENTRY_SIZE__SHIFT - 32));
}

/* playlist with two channels, both run; IB ring wrap at 2^order */
static void test_multi_channel(void)
{
    struct sgt t;
    u32 i, from;
    sgt_full(&t);
    second_channel(&t, 2);                      /* 4-entry ring */
    vwr(&t, PLAYLIST + 4, CH2);
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_PLAYLIST_LEN, 2);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x50, 0x111);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0x111);
    /* six one-method segments through a four-entry ring: the ring wraps */
    for (i = 0; i < 6; i++) {
        vwr(&t, 0x870000 + i * 8, hdr_inc(0, 0x50, 1));
        vwr(&t, 0x870004 + i * 8, 0x200 + i);
    }
    from = t.nev;
    for (i = 0; i < 3; i++)
        ib2_entry(&t, i, 0x870000 + i * 8, 2);
    simgpu_wr32(t.g, NV_USER_DMA_IB_PUT(CH2), 3);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH2)), 0x202);
    for (i = 3; i < 6; i++)
        ib2_entry(&t, i & 3, 0x870000 + i * 8, 2);
    simgpu_wr32(t.g, NV_USER_DMA_IB_PUT(CH2), 6 & 3);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH2)), 0x205);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_IB_GET(CH2)), 2);
    {
        u32 n = 0;
        for (i = from; i < t.nev; i++)
            if (t.ev[i].kind == SIMGPU_EV_METHOD && t.ev[i].a == CH2) n++;
        CHECK_EQ(n, 6);
    }
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0x111);    /* the other channel untouched */
    CHECK_EQ(simgpu_error_count(t.g), 0);
    CHECK_EQ(simgpu_warn_count(t.g), 0);
    /* CACHE1 names a channel that faulted before making any progress */
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CACHE1_PUSH1) & NV_PFIFO_CACHE1_PUSH1_CHID__MASK, CH2);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x50, 1);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CACHE1_PUSH1) & NV_PFIFO_CACHE1_PUSH1_CHID__MASK, CH);
    ib2_entry(&t, 2, 0x1000, 2);                /* unmapped pushbuffer */
    simgpu_wr32(t.g, NV_USER_DMA_IB_PUT(CH2), 3);
    CHECK(simgpu_rd32(t.g, NV_PFIFO_INTR) & NV_PFIFO_INTR_DMA_PUSHER);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CACHE1_PUSH1) & NV_PFIFO_CACHE1_PUSH1_CHID__MASK, CH2);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CACHE1_DMA_STATE) >> 29, 6);  /* MEM_FAULT */
    sgt_close(&t);
}

/* incrementing methods wrap at the 11-bit method field (dma-pusher.rst
 * pseudocode: dma_state.mthd is b11) */
static void test_method_wrap(void)
{
    struct sgt t;
    u32 from;
    struct mexp e[] = {
        { 1, 0, 0, H_M2MF },
        { 1, NV50_M2MF_CLASS, 0x1ffc, 0x77 },
        { 1, NV50_M2MF_CLASS, 0x0000, H_2D },       /* wrapped to OBJECT */
        { 1, NV50_2D_CLASS, 0x100, 0 },
    };
    sgt_full(&t);
    from = t.nev;
    sgt_begin(&t);
    sgt_m(&t, 1, 0, H_M2MF);
    sgt_w(&t, hdr_inc(1, 0x1ffc, 2)); sgt_w(&t, 0x77); sgt_w(&t, H_2D);
    sgt_m(&t, 1, 0x100, 0);
    sgt_kick(&t);
    check_methods(&t, from, e, 4, __LINE__);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    sgt_close(&t);
}

/* Error recovery the way a driver does it through CACHE1 (nouveau
 * nvkm/engine/fifo/nv04.c DMA_PUSHER: IB_GET = IB_PUT, METHOD_COUNT and
 * DMA_STATE = 0, then the ack): the queued entry is skipped. */
static void test_cache1_recovery(void)
{
    struct sgt t;
    sgt_full(&t);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x50, 1);
    sgt_kick(&t);
    /* CACHE1 registers write the current channel's state */
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_REF, 0x99);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0x99);
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_SEMAPHORE_SEQUENCE, 0x1234);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CACHE1_SEMAPHORE_SEQUENCE), 0x1234);
    CHECK_EQ(simgpu_warn_count(t.g), 0);
    /* a CACHE1 register the model has nothing behind: warning */
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_GET, 4);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_UNMODELLED), 1);
    /* IB_EMPTY with another entry queued behind it */
    sgt_ib_entry(&t, PBUF, 0, 0);
    sgt_begin(&t);
    sgt_m(&t, 0, 0x50, 0x42);
    sgt_kick(&t);
    CHECK(simgpu_rd32(t.g, NV_PFIFO_INTR) & NV_PFIFO_INTR_DMA_PUSHER);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CACHE1_IB_GET), t.ib_put - 1);
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_IB_GET, simgpu_rd32(t.g, NV_PFIFO_CACHE1_IB_PUT));
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_METHOD_COUNT, 0);
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_DMA_STATE, 0);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CACHE1_DMA_STATE), 0);
    simgpu_wr32(t.g, NV_PFIFO_INTR, NV_PFIFO_INTR_DMA_PUSHER);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0x99);     /* 0x42 never ran */
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_IB_GET(CH)), t.ib_put);
    /* the channel goes on with new work */
    sgt_begin(&t);
    sgt_m(&t, 0, 0x50, 0x43);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_REF(CH)), 0x43);
    sgt_close(&t);
}

/* an IB entry read fault leaves IB_GET (dma-pusher.rst pseudocode) */
static void test_ib_fault(void)
{
    struct sgt t;
    sgt_full(&t);
    simgpu_wr32(t.g, NV_PFIFO_CHAN_TABLE(CH), RAMFC >> 8);
    vwr(&t, RAMFC + NV_G80_RAMFC_IB_ADDRESS_LOW, 0x2000);       /* unmapped */
    simgpu_wr32(t.g, NV_PFIFO_CHAN_TABLE(CH), RAMFC >> 8 | NV_PFIFO_CHAN_TABLE_ENABLE);
    simgpu_wr32(t.g, NV_USER_DMA_IB_PUT(CH), 1);
    CHECK(simgpu_rd32(t.g, NV_PFIFO_INTR) & NV_PFIFO_INTR_DMA_PUSHER);
    CHECK_EQ(simgpu_rd32(t.g, NV_USER_DMA_IB_GET(CH)), 0);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_PB_MEM_FAULT), 1);
    sgt_close(&t);
}

/* rule 7: a command stream that never goes idle is loud and stops */
static void test_runaway(void)
{
    struct sgt t;
    sgt_full(&t);
    simgpu_wr32(t.g, NV_PFIFO_CHAN_TABLE(CH), RAMFC >> 8);
    vwr(&t, RAMFC + NV_G80_RAMFC_DMA_FETCH, 0);
    vwr(&t, RAMFC + NV_G80_RAMFC_DMA_GET, PBUF);
    vwr(&t, RAMFC + NV_G80_RAMFC_DMA_PUT, PBUF);
    vwr(&t, RAMFC + NV_G80_RAMFC_DMA_LIMIT, 0x00ffffffu);
    simgpu_wr32(t.g, NV_PFIFO_CHAN_TABLE(CH), RAMFC >> 8 | NV_PFIFO_CHAN_TABLE_ENABLE);
    vwr(&t, PBUF, PBUF | 1);                    /* jump to itself */
    simgpu_set_autorun(t.g, 0);
    simgpu_wr32(t.g, NV_USER_DMA_DMA_PUT(CH), PBUF + 4);
    simgpu_step(t.g, 1000);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_RUNAWAY), 1);
    CHECK_EQ(simgpu_step(t.g, 1000), 0);        /* halted */
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_RUNAWAY), 1);
    simgpu_set_autorun(t.g, 1);
    sgt_close(&t);
}

int main(void)
{
    test_command_forms();
    test_schedule();
    test_pusher_errors();
    test_objects();
    test_semaphores();
    test_dma_mode();
    test_multi_channel();
    test_method_wrap();
    test_cache1_recovery();
    test_ib_fault();
    test_runaway();
    if (sgt_fails) {
        fprintf(stderr, "%d check(s) failed\n", sgt_fails);
        return 1;
    }
    printf("ok\n");
    return 0;
}
