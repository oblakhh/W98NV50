/* SPDX-License-Identifier: MIT */
/*
 * test_fifo.c - instance memory, RAMHT, RAMFC, DMA objects, engine block,
 * channel table and run list as the core writes them, over the fake OS
 * layer; decoded with the rnndb-generated field definitions where rnndb has
 * them (G80_RAMFC offsets, PFIFO.RAMHT, CACHE1_IB_CONFIG, CACHE1_DMA_FETCH,
 * CHAN_TABLE, G80_DMAOBJ), otherwise against nouveau's values. No hardware.
 */
#include "testcore.h"
#include "hw/nv50_defs.h"
#include "nv50_classes.h"
#include "grctx.h"
#include "ctxprog/gr_ctxprog_nv92_tpc8.h"   /* nouveau's programs for the two confirmed masks */
#include "ctxprog/gr_ctxprog_nv92_tpc7.h"

static struct nv50_core core;

/* core/ramht.c nvkm_ramht_hash, written out again from the nouveau source */
static u32 ref_hash(u32 bits, u32 chid, u32 handle)
{
    u32 hash = 0;
    while (handle) {
        hash ^= handle & ((1u << bits) - 1);
        handle >>= bits;
    }
    return hash ^ (chid << (bits - 4));
}

static void test_ramht_hash(void)
{
    u32 h;
    /* envytools documents no G80 RAMHT hash (docs/hw/fifo/g80-pfifo.rst is
     * a stub; puller.rst only says a handle is looked up), so the formula
     * can only be checked against nouveau and by hand. */
    CHECK_EQ(nv50_ramht_hash(12, 0, 0xbeef0000), 0x000 ^ 0xef0 ^ 0x0be);
    CHECK_EQ(nv50_ramht_hash(12, 0, 0xbeef0010), 0x010 ^ 0xef0 ^ 0x0be);
    CHECK_EQ(nv50_ramht_hash(12, 0, 0), 0);
    CHECK_EQ(nv50_ramht_hash(12, 1, 0), 0x100);   /* chid << (bits - 4) */
    CHECK_EQ(nv50_ramht_hash(9, 0, 0x1ff), 0x1ff);
    for (h = 0; h < 100000; h++) {
        u32 handle = h * 2654435761u;
        CHECK_EQ(nv50_ramht_hash(12, 0, handle), ref_hash(12, 0, handle));
        CHECK(nv50_ramht_hash(12, 0, handle) < 4096);
    }
}

static void test_instmem(void)
{
    struct nv50_gpuobj a, b, k1, k2, k3;
    u32 w0;

    CHECK(test_bringup(&core, NULL, 1) == NV50_OK);
    /* carve-out: top of usable VRAM below the 1 MiB VBIOS tail (rule 6) */
    CHECK(core.im_base + core.im_size <= core.vram_size - (1u << 20));
    CHECK(core.im_size >= NV50_INSTMEM_MIN);
    {   /* the carve-out is taken out of the VRAM heap */
        u64 at;
        CHECK(vram_alloc_tail(&core.vram, 4096, 4096, &at) == NV50_OK && at + 4096 <= core.im_base);
        vram_free(&core.vram, at);
    }
    CHECK(core.vram.base >= (256u << 10));

    /* nvkm_ram_get(.., back = true): top-level objects from the top,
     * 4 KiB aligned, size rounded (instmem/nv50.c nv50_instobj_new) */
    CHECK(nv50_gpuobj_new(&core, 0x20000, 0, NV_FALSE, NULL, &a) == NV50_OK);
    CHECK_EQ(a.addr + a.size, core.im_base + core.im_size);
    CHECK(nv50_gpuobj_new(&core, 0x66700, 0, NV_TRUE, NULL, &b) == NV50_OK);
    CHECK_EQ(b.size, 0x67000);
    CHECK_EQ(b.addr + b.size, a.addr);
    CHECK_EQ(b.addr & 0xfff, 0);

    /* children: head with alignment, tail with -align (gpuobj.c) */
    CHECK(nv50_gpuobj_new(&core, 0x200, 0, NV_TRUE, &a, &k1) == NV50_OK);
    CHECK_EQ(k1.offset, 0);
    CHECK(nv50_gpuobj_new(&core, 24, 16, NV_FALSE, &a, &k2) == NV50_OK);
    CHECK_EQ(k2.offset, 0x200);
    CHECK(nv50_gpuobj_new(&core, 24, -16, NV_FALSE, &a, &k3) == NV50_OK);
    CHECK_EQ(k3.offset, (0x20000 - 24) & ~15u);
    CHECK_EQ(k3.addr, a.addr + k3.offset);

    /* PRAMIN path before BAR3: 0x1700 = addr >> 16 of the 1 MiB-aligned
     * base, data at 0x700000 + (addr & 0xfffff) (instmem/nv50.c slow path) */
    w0 = fake_reg_writes(NV_PBUS_HOST_MEM_PMEM);
    nv50_wo32(&core, &k2, 4, 0xcafe1234);
    CHECK_EQ(fake_reg(NV_PBUS_HOST_MEM_PMEM), (u32)((k2.addr & ~0xfffffull) >> 16));
    CHECK_EQ(vram32(k2.addr + 4), 0xcafe1234);
    CHECK_EQ(nv50_ro32(&core, &k2, 4), 0xcafe1234);
    nv50_wo32(&core, &k2, 8, 1);   /* same window: no second 0x1700 write */
    CHECK(fake_reg_writes(NV_PBUS_HOST_MEM_PMEM) <= w0 + 1);
    nv50_wo64(&core, &k2, 0x10, 0x1122334455667788ull);
    CHECK_EQ(vram32(k2.addr + 0x10), 0x55667788);   /* low word first (nvkm_wo64) */
    CHECK_EQ(vram32(k2.addr + 0x14), 0x11223344);

    nv50_gpuobj_del(&core, &k3);
    nv50_gpuobj_del(&core, &k2);
    nv50_gpuobj_del(&core, &k1);
    nv50_gpuobj_del(&core, &b);
    nv50_gpuobj_del(&core, &a);
    CHECK_EQ(core.instmem.used, 0);
    nv50_core_close(&core);
}

static void test_channel(void)
{
    struct nv50_chan_create_in in;
    struct nv50_chan_create_out out;
    struct nv50_chan *ch;
    u32 v, i, ramht_found;
    u64 ramfc, dma;

    CHECK(test_bringup(&core, NULL, 4) == NV50_OK);
    CHECK(core.gr_ready);
    /* fifo init left PFIFO enabled and the channel table clear */
    CHECK_EQ(fake_reg(NV_PFIFO_INTR_EN), 0xbfffffff);
    CHECK_EQ(fake_reg(NV_PFIFO_CACHES), 1);
    /* gr init: the program generated for the GTS 250's mask uploaded word
     * by word, nouveau's (gr_ctxprog_nv92_tpc8.h) */
    CHECK_EQ(fake_reg_writes(NV_PGRAPH_CTXCTL_DATA), NV92_TPC8_CTXPROG_LEN);
    CHECK_EQ(fake_reg(NV_PGRAPH_CTXCTL_DATA), nv92_tpc8_ctxprog[NV92_TPC8_CTXPROG_LEN - 1]);
    CHECK_EQ(core.ctxgen.len, NV92_TPC8_CTXPROG_LEN);
    CHECK(core.ctxgen.len == NV92_TPC8_CTXPROG_LEN && !memcmp(core.ctxgen.prog, nv92_tpc8_ctxprog, NV92_TPC8_CTXPROG_LEN * sizeof(u32)));
    CHECK_EQ(core.ctxgen.count, NV92_TPC8_CTXVALS_COUNT);
    CHECK(core.ctxgen.count == NV92_TPC8_CTXVALS_COUNT &&
          !memcmp(core.ctxgen.vals, nv92_tpc8_ctxvals, NV92_TPC8_CTXVALS_COUNT * sizeof *core.ctxgen.vals));
    CHECK(core.ctxgen.confirmed && !strcmp(core.ctxgen.confirmed, "the GeForce GTS 250"));

    memset(&in, 0, sizeof in);
    in.client_type = NV50_CLIENT_TOOL;
    in.pb_size = 0x10000;
    in.ib_entries = 256;
    CHECK(nv50_chan_create(&core, &in, 0, &out) == NV50_OK);
    CHECK_EQ(out.chan, 1);   /* chid 0 is unusable (fifo/nv50.c nv50_fifo_chid_ctor) */
    ch = &core.chans[out.chan];
    /* a client cannot free the channel's own buffers, nor name a channel past the table */
    CHECK(nv50_bo_free_client(&core, ch->fence->handle, 0, 0) == NV50_ERR_INVAL);
    CHECK(nv50_bo_free_client(&core, ch->pb->handle, 0, 0) == NV50_ERR_INVAL);
    CHECK(nv50_bo_lookup(&core, ch->fence->handle) == ch->fence);
    CHECK(nv50_bo_free_client(&core, 12345, NV50_MAX_CHANNELS, 1) == NV50_ERR_INVAL);
    ramfc = ch->ramfc.addr;

    /* channel table: RAMFC address >> 8, enabled (fifo/g84.c g84_chan_bind) */
    v = fake_reg(NV_PFIFO_CHAN_TABLE(out.chan));
    CHECK(v & NV_PFIFO_CHAN_TABLE_ENABLE);
    CHECK_EQ((u64)(v & NV_PFIFO_CHAN_TABLE_RAMFC_ADDR__MASK) << NV_PFIFO_CHAN_TABLE_RAMFC_ADDR__SHR, ramfc);
    CHECK_EQ(v & NV_PFIFO_CHAN_TABLE_RAMFC_TARGET__MASK, NV_PFIFO_CHAN_TABLE_RAMFC_TARGET_VRAM);

    /* "no channel" has a zeroed RAMFC of its own, not VRAM address 0 */
    v = fake_reg(NV_PFIFO_CHAN_TABLE(NV50_CHAN_NONE));
    CHECK(!(v & NV_PFIFO_CHAN_TABLE_ENABLE) && core.runl_mem.addr);
    CHECK_EQ((u64)(v & NV_PFIFO_CHAN_TABLE_RAMFC_ADDR__MASK) << NV_PFIFO_CHAN_TABLE_RAMFC_ADDR__SHR,
             core.runl_mem.addr + NV50_NONE_RAMFC);
    for (v = 0; v < 0x100; v += 4) CHECK_EQ(vram32(core.runl_mem.addr + NV50_NONE_RAMFC + v), 0);

    /* run list: one entry, the chid (fifo/nv50.c nv50_runl_insert_chan) */
    CHECK_EQ(fake_reg(NV_PFIFO_CACHE1_PLAYLIST_LEN), 1);
    CHECK_EQ((u64)(fake_reg(NV_PFIFO_CACHE1_PLAYLIST) & NV_PFIFO_CACHE1_PLAYLIST_ADDRESS__MASK) << 12,
             core.runl_mem.addr);
    CHECK_EQ(vram32(core.runl_mem.addr), out.chan);

    /* RAMFC (g84_chan_ramfc_write), decoded with rnndb's PFIFO.CACHE1
     * register fields where the RAMFC slot mirrors one */
    v = vram32(ramfc + NV_G80_RAMFC_DMA_FETCH);
    CHECK(v & NV_PFIFO_CACHE1_DMA_FETCH_IB_ENABLE);   /* IB mode */
    CHECK_EQ(v, 0x403f6078);
    v = vram32(ramfc + NV_G80_RAMFC_IB_CONFIG);
    CHECK_EQ((v & NV_PFIFO_CACHE1_IB_CONFIG_ORDER__MASK) >> NV_PFIFO_CACHE1_IB_CONFIG_ORDER__SHIFT, 8);   /* log2(256) */
    CHECK_EQ(v & NV_PFIFO_CACHE1_IB_CONFIG_ADDRESS_HIGH__MASK, (u32)(out.ib_gpu >> 32));
    CHECK_EQ(vram32(ramfc + NV_G80_RAMFC_IB_ADDRESS_LOW), (u32)out.ib_gpu);
    v = vram32(ramfc + NV_G80_RAMFC_RAMHT);
    CHECK_EQ(v & NV_PFIFO_RAMHT_SIZE__MASK, NV_PFIFO_RAMHT_SIZE_32K);
    CHECK(v & NV_PFIFO_RAMHT_SEARCH_FULL);
    CHECK_EQ((u64)(v & NV_PFIFO_RAMHT_INSTANCE__MASK) << NV_PFIFO_RAMHT_INSTANCE__SHR, ch->ramht.gpuobj.offset);
    CHECK_EQ(vram32(ramfc + NV_G80_RAMFC_CHAN_INST), (u32)(ch->inst.addr >> 12));
    CHECK_EQ(vram32(ramfc + NV_G80_RAMFC_CACHE_INST), (u32)(ch->cache.addr >> 10));
    CHECK_EQ(vram32(ramfc + NV_G80_RAMFC_SLI), 0x30000001);
    CHECK_EQ(vram32(ramfc + NV_G80_RAMFC_ACQUIRE_TIMEOUT), 0x7fffffff);
    CHECK_EQ((u64)vram32(ramfc + NV_G80_RAMFC_DMA_INSTANCE) << 4, ch->push.offset);
    CHECK_EQ(ch->push.offset & 15, 0);
    CHECK(ch->push.offset + 24 <= 0x10000 && ch->push.offset >= 0x10000 - 24 - 15);   /* tail */

    /* push ctxdma: G80_DMAOBJ, VM target, everything from the page tables */
    dma = ch->inst.addr + ch->push.offset;
    v = vram32(dma + NV_G80_DMAOBJ_FLAGS);
    CHECK_EQ(v & NV_G80_DMAOBJ_FLAGS_CLASS__MASK, 0x0002);
    CHECK_EQ(v & NV_G80_DMAOBJ_FLAGS_TARGET__MASK, NV_G80_DMAOBJ_FLAGS_TARGET_VM);
    CHECK_EQ(v & NV_G80_DMAOBJ_FLAGS_ACCESSRW__MASK, NV_G80_DMAOBJ_FLAGS_ACCESSRW_USEVM);
    CHECK_EQ(v & NV_G80_DMAOBJ_FLAGS_ACCESSUS__MASK, NV_G80_DMAOBJ_FLAGS_ACCESSUS_USEVM);
    CHECK_EQ((v & NV_G80_DMAOBJ_FLAGS_STORAGE_TYPE__MASK) >> NV_G80_DMAOBJ_FLAGS_STORAGE_TYPE__SHIFT, 0x7f);
    CHECK_EQ((v & NV_G80_DMAOBJ_FLAGS_COMPRESSION__MASK) >> NV_G80_DMAOBJ_FLAGS_COMPRESSION__SHIFT, 3);
    CHECK_EQ(vram32(dma + NV_G80_DMAOBJ_LIMIT), 0xffffffff);
    CHECK_EQ(vram32(dma + NV_G80_DMAOBJ_START), 0);
    v = vram32(dma + NV_G80_DMAOBJ_EXTRA);
    CHECK_EQ((v & NV_G80_DMAOBJ_EXTRA_LIMIT_HIGH__MASK) >> NV_G80_DMAOBJ_EXTRA_LIMIT_HIGH__SHIFT, 0xff);   /* 1 TiB - 1 */
    CHECK_EQ(v & NV_G80_DMAOBJ_EXTRA_START_HIGH__MASK, 0);

    /* page directory in the instance block at 0x200 (g84), every PDE of
     * the shared VM; the IB's PDE points at a small-page table */
    {
        u64 pde = vram64(ch->inst.addr + 0x200 + (out.ib_gpu >> 29) * 8), want = 0;
        CHECK_EQ(pde & NV_G80_PDE_PT_TYPE__MASK, NV_G80_PDE_PT_TYPE_4K);
        CHECK_EQ(nv50_vm_pde(&core.vm.pgt[out.ib_gpu >> 29], &want), NV50_OK);
        CHECK_EQ(pde, want);
        CHECK_EQ(vram64(ch->inst.addr + 0x200 + 0x7ff * 8), 0xdeadcafe00000000ull);
    }

    /* RAMHT: 6 objects at their hash slots, context = engine << 20 |
     * offset >> 4 (fifo/nv50.c nv50_eobj_ramht_add, core/ramht.c) */
    ramht_found = 0;
    for (i = 0; i < 4096; i++) {
        u64 e = ch->ramht.gpuobj.addr + (u64)i * 8;
        u32 handle = vram32(e), ctx = vram32(e + 4);
        u64 obj;
        if (!ctx) continue;
        ramht_found++;
        CHECK_EQ(i, nv50_ramht_hash(12, 0, handle));   /* no collisions for these handles */
        obj = ch->inst.addr + ((u64)(ctx & 0xffff) << 4);
        if (handle == NV50_HANDLE_DMA_VRAM || handle == NV50_HANDLE_DMA_GART) {
            CHECK_EQ(ctx >> 20, 0);   /* DMAOBJ engine 0 */
            CHECK_EQ(vram32(obj) & NV_G80_DMAOBJ_FLAGS_CLASS__MASK, 0x003d);
        } else if (handle == NV50_HANDLE_NOTIFY) {
            /* notifier ctxdma: [fence page + 0x100, + 32) as abi16 makes it */
            u64 start = out.fence_gpu + NV50_NOTIFY_OFFSET, limit = start + NV50_NOTIFY_SIZE - 1;
            CHECK_EQ(ctx >> 20, 0);
            CHECK_EQ(vram32(obj) & NV_G80_DMAOBJ_FLAGS_TARGET__MASK, NV_G80_DMAOBJ_FLAGS_TARGET_VM);
            CHECK_EQ(vram32(obj + NV_G80_DMAOBJ_START), (u32)start);
            CHECK_EQ(vram32(obj + NV_G80_DMAOBJ_LIMIT), (u32)limit);
            CHECK_EQ(vram32(obj + NV_G80_DMAOBJ_EXTRA), (u32)(limit >> 32) << 24 | (u32)(start >> 32));
        } else {
            u32 cls = vram32(obj);
            CHECK_EQ(ctx >> 20, 1);   /* GR engine 1 */
            CHECK(cls == NV50_CLASS_M2MF || cls == NV50_CLASS_2D || cls == NV84_CLASS_3D);
            CHECK(handle == (cls == NV50_CLASS_M2MF ? NV50_HANDLE_M2MF :
                             cls == NV50_CLASS_2D ? NV50_HANDLE_2D : NV50_HANDLE_3D));
            CHECK_EQ(vram32(obj + 4) | vram32(obj + 8) | vram32(obj + 12), 0);
        }
    }
    CHECK_EQ(ramht_found, 6);

    /* PGRAPH context: allocation and engine block (docs/hw/ctxprog.md) */
    CHECK_EQ(ch->grctx.size, NV92_TPC8_CTXVALS_ALLOC_SIZE);
    CHECK_EQ(ch->grctx.addr & 0xfff, 0);
    CHECK_EQ(vram32(ch->grctx.addr + nv92_tpc8_ctxvals[0].off), nv92_tpc8_ctxvals[0].val);
    CHECK_EQ(vram32(ch->grctx.addr + nv92_tpc8_ctxvals[NV92_TPC8_CTXVALS_COUNT - 1].off),
             nv92_tpc8_ctxvals[NV92_TPC8_CTXVALS_COUNT - 1].val);
    CHECK_EQ(vram32(ch->grctx.addr + 4), 0x400828 == nv92_tpc8_ctxvals_word(4) ? 0x400828 : nv92_tpc8_ctxvals_word(4));
    CHECK_EQ(vram32(ch->eng.addr + 0x20), 0x00190000);
    CHECK_EQ(vram32(ch->eng.addr + 0x24), (u32)(ch->grctx.addr + 0x67000 - 1));
    CHECK_EQ(vram32(ch->eng.addr + 0x28), (u32)ch->grctx.addr);
    CHECK_EQ(vram32(ch->eng.addr + 0x2c), (u32)ch->grctx.addr);   /* g84.c ORs lower_32_bits(start), recorded as written */
    CHECK_EQ(core.vm.engref_gr, 1);

    /* debug submit validates IB entries against the pushbuffer */
    {
        volatile u32 *ib = (volatile u32 *)ch->ib->cpu;
        u32 seq;
        u64 e = (out.pb_gpu & NV_IB_ENTRY_ADDRESS__MASK) | ((u64)4 << NV_IB_ENTRY_SIZE__SHIFT);
        ib[0] = (u32)e; ib[1] = (u32)(e >> 32);
        CHECK(nv50_chan_submit(&core, out.chan, 0, 1, &seq) == NV50_OK);
        CHECK_EQ(fake_reg(NV_USER_DMA_IB_PUT(out.chan)), 1);
        e = ((out.pb_gpu + out.pb_size) & NV_IB_ENTRY_ADDRESS__MASK) | ((u64)4 << NV_IB_ENTRY_SIZE__SHIFT);
        ib[2] = (u32)e; ib[3] = (u32)(e >> 32);
        CHECK(nv50_chan_submit(&core, out.chan, 1, 1, &seq) == NV50_ERR_INVAL);
        CHECK_EQ(fake_reg(NV_USER_DMA_IB_PUT(out.chan)), 1);
    }

    /* a second channel, then destroy both */
    {
        struct nv50_chan_create_out out2;
        CHECK(nv50_chan_create(&core, &in, 0, &out2) == NV50_OK);
        CHECK_EQ(out2.chan, 2);
        CHECK_EQ(fake_reg(NV_PFIFO_CACHE1_PLAYLIST_LEN), 2);
        CHECK_EQ(core.vm.engref_gr, 2);
        /* channel 1 has IB_PUT 1 and the fake never moves IB_GET: destroy
         * waits the full channel timeout (fifo.c chan_drain, rule 7), then
         * tears down anyway */
        {
            u64 t0 = os_time_us();
            CHECK(fake_reg(NV_USER_DMA_IB_GET(out.chan)) != fake_reg(NV_USER_DMA_IB_PUT(out.chan)));
            CHECK(nv50_chan_destroy(&core, out.chan) == NV50_OK);
            CHECK(os_time_us() - t0 >= 10000ull * 1000);
        }
        CHECK_EQ(fake_reg(NV_PFIFO_CHAN_TABLE(out.chan)), 0);
        CHECK_EQ(fake_reg(NV_PFIFO_CACHE1_PLAYLIST_LEN), 1);
        CHECK_EQ(vram32(core.runl_mem.addr), out2.chan);
        {
            /* nothing submitted on channel 2: no wait */
            u64 t0 = os_time_us();
            CHECK(nv50_chan_destroy(&core, out2.chan) == NV50_OK);
            CHECK(os_time_us() - t0 < 1000000);
        }
        CHECK_EQ(fake_reg(NV_PFIFO_CACHE1_PLAYLIST_LEN), 0);
        CHECK_EQ(core.vm.engref_gr, 0);
        CHECK(nv50_chan_destroy(&core, out2.chan) == NV50_ERR_INVAL);
    }
    /* the run lists since then left the RAMFC of "no channel" alone */
    for (v = 0; v < 0x100; v += 4) CHECK_EQ(vram32(core.runl_mem.addr + NV50_NONE_RAMFC + v), 0);
    nv50_core_close(&core);
}

/* CHAN_DESTROY of a channel whose work is not done (it held the core lock,
 * interrupts off in the VxD, for the drain's 10 s): back within
 * NV50_CHAN_DESTROY_MSEC with the lock let go between the polls, the
 * channel handed to the reclaim and destroyed once the GPU is idle on it;
 * PGRAPH busy holds the wait too (a context unbind under running work
 * traps the next channel, core/design.md "Channel teardown"); one
 * that never goes idle is torn down NV50_CHAN_MSEC after the handover,
 * every look of the reclaim holding the lock briefly. */
static void test_destroy_bound(void)
{
    struct nv50_chan_create_in in;
    struct nv50_chan_create_out a, b;
    struct nv50_chan *ch;
    u64 t0;
    u32 seq;

    CHECK(test_bringup(&core, NULL, 4) == NV50_OK);
    memset(&in, 0, sizeof in);
    in.client_type = NV50_CLIENT_GL;
    in.pb_size = 0x10000;
    in.ib_entries = 256;

    /* idle: destroyed at once */
    CHECK(nv50_chan_create(&core, &in, 0, &a) == NV50_OK);
    t0 = os_time_us();
    CHECK_EQ(nv50_chan_destroy_client(&core, a.chan), NV50_OK);
    CHECK(!core.chans[a.chan].active);
    CHECK(os_time_us() - t0 < 10000);
    CHECK_EQ(core.n_chan_orphans, 0);

    /* its pointers drained, PGRAPH busy: handed over after the bound */
    CHECK(nv50_chan_create(&core, &in, 0, &a) == NV50_OK);
    ch = &core.chans[a.chan];
    fake_set_reg(NV_PGRAPH_STATUS, NV_PGRAPH_STATUS_ALL);
    fake_log_clear();
    fake_lock_hold_take();
    t0 = os_time_us();
    CHECK_EQ(nv50_chan_destroy_client(&core, a.chan), NV50_OK);
    CHECK(os_time_us() - t0 >= (u64)NV50_CHAN_DESTROY_MSEC * 1000);
    CHECK(os_time_us() - t0 < (u64)(NV50_CHAN_DESTROY_MSEC + 10) * 1000);
    CHECK(fake_lock_hold_take() < 1000);                 /* let go between the polls */
    CHECK(ch->active && ch->orphan && ch->handed);
    CHECK_EQ(core.n_chan_orphans, 1);
    CHECK_EQ(fake_log_count("handed to the reclaim"), 1);
    CHECK_EQ(fake_log_count("--- hang state, channel"), 1);
    CHECK_EQ(nv50_chan_destroy_client(&core, a.chan), NV50_ERR_INVAL);   /* the reclaim's now */
    CHECK_EQ(nv50_chan_own(&core, a.chan, 0x1234), NV50_ERR_INVAL);
    nv50_owner_reap(&core);                              /* still busy */
    CHECK(ch->active);
    fake_set_reg(NV_PGRAPH_STATUS, 0);                   /* the work ends: the next look destroys it */
    nv50_owner_reap(&core);
    CHECK(!core.chans[a.chan].active);
    CHECK_EQ(core.n_chan_orphans, 0);
    CHECK_EQ(fake_log_count("handed over by CHAN_DESTROY destroyed"), 1);

    /* never idle: IB_PUT 1, and the fake never moves IB_GET */
    CHECK(nv50_chan_create(&core, &in, 0, &b) == NV50_OK);
    ch = &core.chans[b.chan];
    {
        volatile u32 *ib = (volatile u32 *)ch->ib->cpu;
        u64 e = (b.pb_gpu & NV_IB_ENTRY_ADDRESS__MASK) | ((u64)4 << NV_IB_ENTRY_SIZE__SHIFT);
        ib[0] = (u32)e; ib[1] = (u32)(e >> 32);
        CHECK(nv50_chan_submit(&core, b.chan, 0, 1, &seq) == NV50_OK);
    }
    fake_lock_hold_take();
    t0 = os_time_us();
    CHECK_EQ(nv50_chan_destroy_client(&core, b.chan), NV50_OK);
    CHECK(os_time_us() - t0 < (u64)(NV50_CHAN_DESTROY_MSEC + 10) * 1000);
    CHECK(fake_lock_hold_take() < 1000);
    CHECK(ch->active && ch->handed);
    CHECK(nv50_chan_create(&core, &in, 0, &a) == NV50_OK);     /* another slot meanwhile */
    CHECK(a.chan != b.chan);
    CHECK_EQ(nv50_chan_destroy_client(&core, a.chan), NV50_OK);
    os_sleep_us(NV50_CHAN_MSEC * 1000u - 1000000u);
    nv50_owner_reap(&core);                              /* 9 s on: it waits */
    CHECK(ch->active);
    os_sleep_us(2000000u);
    fake_log_clear();
    fake_lock_hold_take();
    nv50_owner_reap(&core);                              /* 11 s on: torn down */
    CHECK(!ch->active);
    CHECK_EQ(core.n_chan_orphans, 0);
    CHECK_EQ(fake_log_count("the GPU still not idle on it, torn down"), 1);
    CHECK_EQ(fake_log_count("--- hang state, channel"), 1);
    CHECK(fake_lock_hold_take() < (u64)(NV50_CHAN_DESTROY_MSEC + 50) * 1000);
    CHECK_EQ(fake_reg(NV_PFIFO_CHAN_TABLE(b.chan)), 0);
    CHECK_EQ(fake_reg(NV_PFIFO_CACHE1_PLAYLIST_LEN), 0);
    CHECK(nv50_chan_create(&core, &in, 0, &a) == NV50_OK);     /* its slot is free again */
    CHECK_EQ(a.chan, b.chan);
    CHECK(nv50_chan_destroy(&core, a.chan) == NV50_OK);
    CHECK_EQ(core.vm.engref_gr, 0);
    nv50_core_close(&core);
}

/* The GeForce 8800 GT's unit mask (0x1540 = f30f007f, TPC 7 fused off,
 * BOOT0 092880a2): PGRAPH takes the program generated for it, nouveau's,
 * and a channel's context is its image (docs/hw/ctxprog.md "Confirmed
 * masks"). */
static void test_units_tpc7(void)
{
    struct fake_cfg cfg;
    struct nv50_chan_create_in in;
    struct nv50_chan_create_out out;
    struct nv50_chan *ch;
    u32 i, bad = 0;

    memset(&cfg, 0, sizeof cfg);
    cfg.boot0 = 0x092880a2;
    cfg.units = 0xf30f007f;
    cfg.irq = 1;
    CHECK(test_bringup(&core, &cfg, 4) == NV50_OK);
    CHECK(core.gr_ready);
    CHECK_EQ(core.units, 0xf30f007f);
    CHECK_EQ(fake_reg_writes(NV_PGRAPH_CTXCTL_DATA), NV92_TPC7_CTXPROG_LEN);
    CHECK_EQ(fake_reg(NV_PGRAPH_CTXCTL_DATA), nv92_tpc7_ctxprog[NV92_TPC7_CTXPROG_LEN - 1]);
    CHECK_EQ(core.grctx_size, NV92_TPC7_CTXVALS_SIZE);
    CHECK(core.ctxgen.confirmed && !strcmp(core.ctxgen.confirmed, "the GeForce 8800 GT"));
    /* the TPC traps of the seven TPCs there are, none for TPC 7 */
    for (i = 0; i < 8; i++)
        CHECK_EQ(fake_reg_writes(NV_PGRAPH_TPC_TEX_TRAP(i)), i < 7 ? 1u : 0u);

    memset(&in, 0, sizeof in);
    in.client_type = NV50_CLIENT_TOOL;
    in.pb_size = 0x10000;
    in.ib_entries = 256;
    CHECK(nv50_chan_create(&core, &in, 0, &out) == NV50_OK);
    ch = &core.chans[out.chan];
    CHECK_EQ(ch->grctx.size, NV92_TPC7_CTXVALS_ALLOC_SIZE);
    for (i = 0; i < NV92_TPC7_CTXVALS_COUNT; i++)
        if (vram32(ch->grctx.addr + nv92_tpc7_ctxvals[i].off) != nv92_tpc7_ctxvals[i].val) bad++;
    CHECK_EQ(bad, 0);
    CHECK_EQ(vram32(ch->eng.addr + 0x24), (u32)(ch->grctx.addr + NV92_TPC7_CTXVALS_ALLOC_SIZE - 1));
    CHECK(nv50_chan_destroy(&core, out.chan) == NV50_OK);
    nv50_core_close(&core);
}

/* A G92 mask no card of ours reads (7 TPCs, 3 partitions): the core
 * generates its program and runs, with the mask not confirmed. The card
 * check generates once: nv50_gr_init takes its products. */
static void test_units_unconfirmed(void)
{
    struct fake_cfg cfg;
    const u32 *prog;
    memset(&cfg, 0, sizeof cfg);
    cfg.units = 0x0307007f;
    cfg.irq = 1;
    fake_configure(&cfg);
    fake_log_quiet(1);
    CHECK(nv50_core_open(&core) == NV50_OK);
    CHECK(nv50_core_check(&core) == NV50_OK);
    CHECK_EQ(fake_reg_writes(NV_PMC_ENABLE), 0);    /* the check writes nothing */
    prog = core.ctxgen.prog;
    CHECK(prog != NULL);
    CHECK(core.ctxgen.confirmed == NULL);
    CHECK(core.ctxgen.len > 0 && core.ctxgen.len <= NV50_GRCTX_PROG_MAX);
    CHECK(nv50_core_init(&core) == NV50_OK);
    CHECK(core.gr_ready);
    CHECK(core.ctxgen.prog == prog);                /* generated once */
    CHECK_EQ(fake_reg_writes(NV_PGRAPH_CTXCTL_DATA), core.ctxgen.len);
    CHECK_EQ(fake_reg(NV_PGRAPH_CTXCTL_DATA), prog[core.ctxgen.len - 1]);
    CHECK_EQ(core.grctx_size, core.ctxgen.size);
    nv50_core_close(&core);
    CHECK(core.ctxgen.prog == NULL && core.ctxgen.vals == NULL);
}

/* What the card check refuses, before PGRAPH and before the first write:
 * another chipset, and a 0x1540 the generated program cannot be for (no
 * TPC, no memory partition; grctx.h nv50_grctx_refuse) */
static void test_refuse_units(void)
{
    static const u32 bad[] = { 0x030f0000u, 0x030000ffu, 0x0000ff00u };
    struct fake_cfg cfg;
    u32 i;
    memset(&cfg, 0, sizeof cfg);
    cfg.irq = 1;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        cfg.units = bad[i];
        CHECK(test_bringup(&core, &cfg, 3) == NV50_OK);
        CHECK(nv50_gr_init(&core) == NV50_ERR_HW);
        CHECK_EQ(fake_reg_writes(NV_PGRAPH_CTXCTL_DATA), 0);   /* refused before touching PGRAPH */
        CHECK_EQ(fake_reg_writes(NV_PGRAPH_DEBUG_3), 0);
        CHECK(core.ctxgen.prog == NULL);
        nv50_core_close(&core);

        /* nv50_core_init checks before its first write: nothing at all is
         * written to the card (no MC reset) */
        fake_configure(&cfg);
        CHECK(nv50_core_open(&core) == NV50_OK);
        CHECK(nv50_core_init(&core) == NV50_ERR_HW);
        CHECK_EQ(fake_reg_writes(NV_PMC_ENABLE), 0);
        CHECK_EQ(fake_reg_writes(NV_PMC_INTR_EN_HOST), 1);    /* the open's unarm only, never armed */
        CHECK_EQ(fake_reg(NV_PMC_INTR_EN_HOST), 0);
        nv50_core_close(&core);
    }

    /* a different chipset is refused by the open, before its first write:
     * not even the interrupt enable is touched */
    cfg.units = 0;
    cfg.boot0 = 0x094a00a1;   /* chipset 0x94 (test value) */
    fake_configure(&cfg);
    CHECK(nv50_core_open(&core) == NV50_ERR_HW);
    CHECK_EQ(fake_reg_writes(NV_PMC_INTR_EN_HOST), 0);
    CHECK_EQ(fake_reg_writes(NV_PBUS_HOST_MEM_BAR1), 0);
    CHECK_EQ(fake_reg_writes(NV_PMC_ENABLE), 0);
    /* opened anyway (nv50tool --force, the card-information tools), the card
     * check refuses it the same way */
    fake_configure(&cfg);
    CHECK(nv50_core_open_any(&core) == NV50_OK);
    CHECK(nv50_core_init(&core) == NV50_ERR_HW);
    CHECK_EQ(fake_reg_writes(NV_PMC_ENABLE), 0);
    nv50_core_close(&core);

    /* the test switch (the VxD's RefuseCardTest 1): a good card refused at the
     * card check the same way, nothing written past the open */
    cfg.boot0 = 0;
    fake_configure(&cfg);
    CHECK(nv50_core_open(&core) == NV50_OK);
    core.refuse_test = NV_TRUE;
    CHECK(nv50_core_init(&core) == NV50_ERR_HW);
    CHECK_EQ(fake_reg_writes(NV_PMC_ENABLE), 0);
    CHECK_EQ(fake_reg_writes(NV_PMC_INTR_EN_HOST), 1);    /* the open's unarm only */
    nv50_core_close(&core);

    /* --force: init goes on up to PGRAPH, which still refuses */
    cfg.boot0 = 0;
    cfg.units = 0x030f0000;
    fake_configure(&cfg);
    CHECK(nv50_core_open(&core) == NV50_OK);
    core.force_init = NV_TRUE;
    CHECK(nv50_core_init(&core) == NV50_ERR_HW);
    CHECK(fake_reg_writes(NV_PMC_ENABLE) > 0);
    CHECK(core.fifo_ready);
    CHECK_EQ(fake_reg_writes(NV_PGRAPH_CTXCTL_DATA), 0);
    nv50_core_close(&core);
}

/* intr.c: PNVIO (GPIO) and PBUS sources are handled at their unit and do
 * not cost the PMC master enable; a source with no handler does, loudly.
 * And the core lock is balanced and taken by the handler. */
static void test_intr(void)
{
    struct fake_cfg cfg;
    u32 locks;
    memset(&cfg, 0, sizeof cfg);
    cfg.irq = 1;
    CHECK(test_bringup(&core, &cfg, 3) == NV50_OK);
    CHECK(core.have_irq);

    /* GPIO line 0 rising (hi bit 0) enabled and pending */
    fake_set_reg(NV_PMC_INTR_HOST, 0x00200000);
    fake_set_reg(0x00e050, 0x00010001);
    fake_set_reg(0x00e054, 0x00000001);
    locks = fake_lock_count();
    nv50_intr(&core);
    CHECK(fake_lock_count() > locks);
    CHECK_EQ(fake_lock_depth(), 0);
    CHECK(core.have_irq);
    CHECK_EQ(fake_reg(0x00e050), 0x00010000);   /* only the line that fired is masked */
    CHECK_EQ(fake_reg_writes(0x00e054), 1);     /* acknowledged as nv50_gpio_intr_stat does */
    CHECK_EQ(fake_reg(NV_PMC_INTR_EN_HOST), NV_PMC_INTR_EN_HOST_HARDWARE);   /* rearmed */

    /* PBUS MMIO fault: acknowledged */
    fake_set_reg(NV_PMC_INTR_HOST, 0x10000000);
    fake_set_reg(NV_PBUS_INTR_EN, NV_PBUS_INTR_EN_MMIO_FAULT);
    fake_set_reg(NV_PBUS_INTR, NV_PBUS_INTR_MMIO_FAULT);
    nv50_intr(&core);
    CHECK(core.have_irq);
    CHECK_EQ(fake_reg_writes(NV_PBUS_INTR), 1);

    /* DISP with no owner of the engine (c->disp NULL: released for the
     * VBIOS, or never taken): the engine's enables are cleared, nothing is
     * acked (the status is the VBIOS's: it polls INTR_1 bit 8), counted
     * once, PMC interrupts stay on (M7) */
    fake_set_reg(NV_PMC_INTR_HOST, 0x04000000);
    fake_set_reg(0x61002c, 0x00000370);
    fake_set_reg(0x610028, 0x00010000);
    fake_set_reg(0x610024, 0x00000100);
    nv50_intr(&core);
    CHECK(core.have_irq);
    CHECK_EQ(fake_reg(NV_PMC_INTR_EN_HOST), NV_PMC_INTR_EN_HOST_HARDWARE);
    CHECK_EQ(fake_reg(0x61002c), 0);
    CHECK_EQ(fake_reg(0x610028), 0);
    CHECK_EQ(fake_reg(0x610024), 0x00000100);            /* not acked */
    CHECK_EQ(core.disp_orphan_intr, 1);
    CHECK_EQ(fake_lock_depth(), 0);
    /* an unknown source still turns them off (fences poll) */
    fake_set_reg(NV_PMC_INTR_HOST, 0x00020000);          /* VP */
    nv50_intr(&core);
    CHECK(!core.have_irq);
    CHECK_EQ(fake_reg(NV_PMC_INTR_EN_HOST), 0);
    CHECK_EQ(fake_lock_depth(), 0);
    fake_set_reg(NV_PMC_INTR_HOST, 0);
    nv50_core_close(&core);
    CHECK_EQ(fake_lock_depth(), 0);
}

/* What an owner finds and what it leaves (docs/hw/display.md "What survives
 * the VM's POST"): PMC_INTR_EN and the BAR modes come through a bus reset
 * and the POST, so the open unarms before anything else, the close unarms
 * whether it armed or not, and nv50_core_quiesce (Windows' shutdown) leaves
 * interrupts and BARs as a fini would without a write to the display. */
static void test_handover(void)
{
    struct fake_cfg cfg;
    u32 w200, w2c, w30, w94e8;

    /* a previous owner's leftovers: armed, a source pending, BARs in VM mode */
    memset(&cfg, 0, sizeof cfg);
    fake_configure(&cfg);
    fake_log_quiet(1);
    fake_preset(NV_PMC_INTR_EN_HOST, 0x00000001);
    fake_preset(NV_PMC_INTR_HOST, 0x00000100);
    fake_preset(NV_PBUS_HOST_MEM_BAR1, 0x80000422);
    fake_preset(NV_PBUS_HOST_MEM_BAR3, 0x80000420);
    CHECK(nv50_core_open(&core) == NV50_OK);
    CHECK_EQ(fake_reg(NV_PMC_INTR_EN_HOST), 0);
    CHECK_EQ(fake_reg_writes(NV_PMC_INTR_EN_HOST), 1);
    CHECK_EQ(fake_reg(NV_PBUS_HOST_MEM_BAR1), 0);
    CHECK_EQ(fake_reg(NV_PBUS_HOST_MEM_BAR3), 0);
    CHECK(fake_reg_write_seq(NV_PMC_INTR_EN_HOST) < fake_reg_write_seq(NV_PBUS_HOST_MEM_BAR1));   /* the first write */
    CHECK(fake_reg_write_seq(NV_PMC_INTR_EN_HOST) < fake_reg_write_seq(NV_PBUS_HOST_MEM_BAR3));
    CHECK_EQ(fake_log_count("left armed by a previous owner"), 1);
    CHECK_EQ(fake_reg(NV_PMC_INTR_HOST), 0x00000100);    /* nothing acked: the source's owner does that */
    fake_set_reg(NV_PMC_INTR_HOST, 0);
    /* never armed (no init), armed behind our back: the close unarms all the same */
    fake_set_reg(NV_PMC_INTR_EN_HOST, 0x00000001);
    nv50_core_close(&core);
    CHECK_EQ(fake_reg(NV_PMC_INTR_EN_HOST), 0);

    /* a clean card: one unarm, no warning */
    fake_configure(&cfg);
    fake_log_clear();
    CHECK(nv50_core_open(&core) == NV50_OK);
    CHECK_EQ(fake_reg_writes(NV_PMC_INTR_EN_HOST), 1);
    CHECK_EQ(fake_log_count("left armed"), 0);
    nv50_core_close(&core);

    /* the quiesce of a running core, with and without an interrupt line */
    cfg.irq = 1;
    CHECK(test_bringup(&core, &cfg, 3) == NV50_OK);
    CHECK(core.have_irq);
    CHECK_EQ(fake_reg(NV_PMC_INTR_EN_HOST), NV_PMC_INTR_EN_HOST_HARDWARE);
    CHECK(fake_reg(NV_PBUS_HOST_MEM_BAR1) & 0x80000000u);
    CHECK(fake_reg(NV_PBUS_HOST_MEM_BAR3) & 0x80000000u);
    w200 = fake_reg_writes(0x610200); w2c = fake_reg_writes(0x61002c);
    w30 = fake_reg_writes(0x610030); w94e8 = fake_reg_writes(0x6194e8);
    nv50_core_quiesce(&core);
    CHECK(!core.have_irq);
    CHECK(!core.bar3_ready);
    CHECK_EQ(fake_reg(NV_PMC_INTR_EN_HOST), 0);
    CHECK_EQ(fake_reg(NV_PBUS_HOST_MEM_BAR1), 0);
    CHECK_EQ(fake_reg(NV_PBUS_HOST_MEM_BAR3), 0);
    CHECK(fake_reg_write_seq(NV_PMC_INTR_EN_HOST) < fake_reg_write_seq(NV_PBUS_HOST_MEM_BAR1));   /* unarmed first */
    CHECK_EQ(fake_reg_writes(0x610200), w200);           /* the display is the VBIOS's now */
    CHECK_EQ(fake_reg_writes(0x61002c), w2c);
    CHECK_EQ(fake_reg_writes(0x610030), w30);
    CHECK_EQ(fake_reg_writes(0x6194e8), w94e8);
    CHECK_EQ(fake_lock_depth(), 0);
    nv50_core_quiesce(&core);                            /* again: the same state */
    CHECK_EQ(fake_reg(NV_PMC_INTR_EN_HOST), 0);
    nv50_core_close(&core);                              /* the one call allowed after it */
    CHECK_EQ(fake_reg(NV_PMC_INTR_EN_HOST), 0);
    CHECK_EQ(fake_lock_depth(), 0);

    cfg.irq = 0;
    CHECK(test_bringup(&core, &cfg, 3) == NV50_OK);
    CHECK(!core.have_irq);
    fake_set_reg(NV_PMC_INTR_EN_HOST, 0x00000001);       /* polled, and yet somebody armed it */
    nv50_core_quiesce(&core);
    CHECK_EQ(fake_reg(NV_PMC_INTR_EN_HOST), 0);
    CHECK_EQ(fake_reg(NV_PBUS_HOST_MEM_BAR1), 0);
    CHECK_EQ(fake_reg(NV_PBUS_HOST_MEM_BAR3), 0);
    nv50_core_close(&core);
}

int main(void)
{
    test_ramht_hash();
    test_instmem();
    test_channel();
    CHECK_EQ(fake_lock_depth(), 0);
    test_destroy_bound();
    CHECK_EQ(fake_lock_depth(), 0);
    test_intr();
    test_units_tpc7();
    test_units_unconfirmed();
    test_refuse_units();
    test_handover();
    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
