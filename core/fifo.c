/* SPDX-License-Identifier: MIT */
/*
 * fifo.c - PFIFO, the run list, IB-mode channels, RAMHT and DMA objects.
 *
 * Port of nouveau (torvalds/linux @ 5b0764a53235), for NV92 = g84_fifo:
 *   engine/fifo/nv50.c   nv50_fifo_init, nv50_runl_* (update/commit/wait/
 *                        pending), nv50_chan_start/stop/unbind,
 *                        nv50_eobj_ramht_add/del
 *   engine/fifo/g84.c    g84_chan_bind, g84_chan_ramfc_write, g84_ectx_bind
 *                        (in gr.c), g84_fifo_runl_ctor (engine ids)
 *   engine/fifo/chan.c   nvkm_chan_new_ (creation order), nvkm_chan_del,
 *                        block/allow/insert/remove, nvkm_chan_error
 *   engine/fifo/uchan.c  nvkm_uchan_init/fini (bind, start, run list)
 *   core/ramht.c         hash, insert, remove
 *   engine/dma/usernv50.c nv50_dmaobj_bind
 *   nouveau_chan.c       the push/vram/gart ctxdmas the DRM creates
 * From source, unverified on hardware.
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Divergences (docs/hw/bringup.md): one shared VM for every channel; the
 * pushbuffer, IB ring and fence page are core-allocated VRAM BOs; the run
 * list holds the active channels in creation order (nouveau rotates its
 * cgrp list after every update, and so do we).
 */
#include "nv50core/core.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_defs.h"
#include "nv50_classes.h"

/* nvif/class.h */
#define NV_DMA_FROM_MEMORY      0x0002
#define NV_DMA_IN_MEMORY        0x003d

/* engine/fifo/g84.c g84_fifo_runl_ctor: SW and DMAOBJ are engine 0, GR 1;
 * nv50_eobj_ramht_add passes engn->id << 20 as the RAMHT context. */
#define NV50_ENGN_SW            0
#define NV50_ENGN_GR            1

/* NV50_CHAN_MSEC (core.h) is engine/fifo/base.c nvkm_fifo_new_'s
 * fifo->timeout.chan_msec = 10000 */

static void chan_stop(struct nv50_core *c, struct nv50_chan *ch)
{
    NV_SRC("engine/fifo/nv50.c:52 nv50_chan_stop");
    nv_mask(c, NV_PFIFO_CHAN_TABLE(ch->id), NV_PFIFO_CHAN_TABLE_ENABLE, 0x00000000);
}

static void chan_start(struct nv50_core *c, struct nv50_chan *ch)
{
    NV_SRC("engine/fifo/nv50.c:60 nv50_chan_start");
    nv_mask(c, NV_PFIFO_CHAN_TABLE(ch->id), NV_PFIFO_CHAN_TABLE_ENABLE, NV_PFIFO_CHAN_TABLE_ENABLE);
}

/* ---------------------------------------------------------------- run list */

/* engine/fifo/nv50.c nv50_runl_wait / nv50_runl_pending. 0x0032ec bit 8 is
 * "update pending" for nouveau; rnndb (fifo/g80_pfifo.xml PLAYLIST_LEN)
 * makes bits 11:0 the length and names bit 12 UNK8. We follow nouveau;
 * docs/hw/registers.md has the open question. */
static int runl_wait(struct nv50_core *c)
{
    NV_SRC("engine/fifo/nv50.c:220 nv50_runl_pending");
    if (nv50_wait_eq(c, NV_PFIFO_CACHE1_PLAYLIST_LEN, 0x00000100, 0, NV50_CHAN_MSEC)) {
        os_err("fifo: run list update still pending after %u ms (0x32ec = %08x)",
               (u32)NV50_CHAN_MSEC, nv_rd32(c, NV_PFIFO_CACHE1_PLAYLIST_LEN));
        return NV50_ERR_TIMEOUT;
    }
    return NV50_OK;
}

/* engine/fifo/nv50.c nv50_runl_update (+ nv50_runl_alloc, insert_chan,
 * commit), and runl.c nvkm_runl_update_locked's wait. */
static int runl_update(struct nv50_core *c, nv_bool wait)
{
    const u32 entry = 4;   /* nv50_runl .size */
    u32 segment = (u32)NV_ALIGN((u64)c->runl_n * entry, 0x1000);
    u32 start, i;
    int r;

    /* nv50_runl_alloc */
    if (!c->runl_mem.size) {
        /* maxsize = chid->nr (128); nvkm_memory_new(INST, maxsize * 2 * size, 0, false) */
        r = nv50_gpuobj_new(c, 0x1000, 0, NV_FALSE, NULL, &c->runl_mem);     /* a page: with none_ramfc's */
        if (r) return r;
    } else if (c->runl_offset + segment >= c->runl_mem.size) {
        if ((r = runl_wait(c)) != NV50_OK) return r;   /* "rewind timeout" */
        c->runl_offset = 0;
    }
    start = c->runl_offset;
    c->runl_offset += segment;

    NV_SRC("engine/fifo/nv50.c:250 nv50_runl_insert_chan");
    for (i = 0; i < c->runl_n; i++)
        nv50_wo32(c, &c->runl_mem, start + i * entry, c->runl_order[i]);
    nv50_instmem_done(c);

    /* list_rotate_left(&runl->cgrps) */
    if (c->runl_n > 1) {
        u32 first = c->runl_order[0];
        for (i = 1; i < c->runl_n; i++) c->runl_order[i - 1] = c->runl_order[i];
        c->runl_order[c->runl_n - 1] = first;
    }

    NV_SRC("engine/fifo/nv50.c:243 nv50_runl_commit");
    nv_wr32(c, NV_PFIFO_CACHE1_PLAYLIST, (u32)((c->runl_mem.addr + start) >> 12));
    NV_SRC("engine/fifo/nv50.c:244 nv50_runl_commit");
    nv_wr32(c, NV_PFIFO_CACHE1_PLAYLIST_LEN, c->runl_n);
    return wait ? runl_wait(c) : NV50_OK;
}

/* PFIFO names channel 127 while it runs none, and reads that channel's
 * RAMFC when it goes on to a real one. nouveau leaves 0 in its table
 * entry, which is VRAM address 0: the picture, when the VBIOS set the mode
 * (docs/hw/bringup.md "PFIFO"). A zeroed one of its own, in the run list's
 * page: every list begins at the page's start (runl_update's segment is a
 * page) and ends far below it. */
static void none_ramfc(struct nv50_core *c)
{
    u32 i;
    NV_SRC("ours: fifo.c none_ramfc (channel 127 is no channel)");
    for (i = 0; i < 0x100; i += 4) nv50_wo32(c, &c->runl_mem, NV50_NONE_RAMFC + i, 0);
    nv50_instmem_done(c);
    NV_SRC("ours: fifo.c none_ramfc (channel 127 is no channel)");
    nv_wr32(c, NV_PFIFO_CHAN_TABLE(NV50_CHAN_NONE), (u32)((c->runl_mem.addr + NV50_NONE_RAMFC) >> 8));
}

/* engine/fifo/nv50.c nv50_fifo_init */
int nv50_fifo_init(struct nv50_core *c)
{
    int i, r;

    if (!c->bar_ready) return NV50_ERR_HW;
    NV_SRC("engine/fifo/nv50.c:345 nv50_fifo_init");
    nv_mask(c, NV_PMC_ENABLE, NV_PMC_ENABLE_PFIFO, 0x00000000);
    NV_SRC("engine/fifo/nv50.c:346 nv50_fifo_init");
    nv_mask(c, NV_PMC_ENABLE, NV_PMC_ENABLE_PFIFO, NV_PMC_ENABLE_PFIFO);
    NV_SRC("engine/fifo/nv50.c:347 nv50_fifo_init");
    nv_wr32(c, NV_PFIFO_CHSW_DEBUG_1, 0x6f3cfc34);
    NV_SRC("engine/fifo/nv50.c:348 nv50_fifo_init");
    nv_wr32(c, NV_PFIFO_DMA_TIMESLICE, 0x01003fff);

    NV_SRC("engine/fifo/nv50.c:350 nv50_fifo_init");
    nv_wr32(c, NV_PFIFO_INTR, 0xffffffff);
    NV_SRC("engine/fifo/nv50.c:351 nv50_fifo_init");
    nv_wr32(c, NV_PFIFO_INTR_EN, 0xbfffffff);

    NV_SRC("engine/fifo/nv50.c:354 nv50_fifo_init");
    for (i = 0; i < 128; i++)
        nv_wr32(c, NV_PFIFO_CHAN_TABLE(i), 0x00000000);

    c->runl_n = 0;
    c->runl_offset = 0;
    if ((r = runl_update(c, NV_FALSE)) != NV50_OK) return r;   /* runl->func->update(runl) */
    none_ramfc(c);

    NV_SRC("engine/fifo/nv50.c:359 nv50_fifo_init");
    nv_wr32(c, NV_PFIFO_CACHE1_PUSH0, 0x00000001);
    NV_SRC("engine/fifo/nv50.c:360 nv50_fifo_init");
    nv_wr32(c, NV_PFIFO_CACHE1_PULL0, 0x00000001);
    NV_SRC("engine/fifo/nv50.c:361 nv50_fifo_init");
    nv_wr32(c, NV_PFIFO_CACHES, 0x00000001);
    c->fifo_ready = NV_TRUE;
    return NV50_OK;
}

/* ---------------------------------------------------------------- RAMHT */

/* core/ramht.c nvkm_ramht_hash. NB: chid << (bits - 4) is not masked to
 * `bits`; nv50 always passes chid 0 (nv50_eobj_ramht_add), where it
 * vanishes. envytools documents no G80 hash (docs/hw/fifo/g80-pfifo.rst
 * is a stub, puller.rst only describes the lookup); unverified. */
u32 nv50_ramht_hash(u32 bits, u32 chid, u32 handle)
{
    u32 hash = 0;
    while (handle) {
        hash ^= (handle & (((u32)1 << bits) - 1));
        handle >>= bits;
    }
    hash ^= chid << (bits - 4);
    return hash;
}

static nv_bool ramht_slot_used(const struct nv50_ramht *ht, u32 co, u32 *idx)
{
    u32 i;
    for (i = 0; i < ht->n; i++)
        if (ht->ent[i].co == co) { if (idx) *idx = i; return NV_TRUE; }
    return NV_FALSE;
}

/* core/ramht.c nvkm_ramht_new(device, 0x8000, 16, chan->inst, ..) */
static int ramht_new(struct nv50_core *c, struct nv50_chan *ch, u32 size, int align)
{
    struct nv50_ramht *ht = &ch->ramht;
    os_memset(ht, 0, sizeof *ht);
    ht->size = size >> 3;
    ht->bits = 0;
    while (((u32)1 << ht->bits) < ht->size) ht->bits++;   /* order_base_2 */
    return nv50_gpuobj_new(c, size, align, NV_TRUE, &ch->inst, &ht->gpuobj);
}

/* core/ramht.c nvkm_ramht_insert + nvkm_ramht_update; chid is always 0
 * (engine/fifo/nv50.c nv50_eobj_ramht_add(.., chid 0, addr 4, handle,
 * engn->id << 20)). The object is bound (allocated in the channel and
 * written) inside update, then the entry is written. */
int nv50_ramht_add(struct nv50_core *c, struct nv50_chan *ch, u32 handle, u32 context,
                   nv50_bind_fn bind, u32 arg)
{
    struct nv50_ramht *ht = &ch->ramht;
    struct nv50_ramht_ent *e;
    u32 co, ho, i;
    int r;

    for (i = 0; i < ht->n; i++)
        if (ht->ent[i].handle == handle) return NV50_ERR_INVAL;   /* -EEXIST */
    if (ht->n >= NV50_RAMHT_MAX_OBJ) return NV50_ERR_NOMEM;
    co = ho = nv50_ramht_hash(ht->bits, 0, handle);
    while (ramht_slot_used(ht, co, NULL)) {
        if (++co >= ht->size) co = 0;
        if (co == ho) return NV50_ERR_NOMEM;   /* -ENOSPC */
    }
    e = &ht->ent[ht->n];
    os_memset(e, 0, sizeof *e);
    e->co = co;
    e->handle = handle;
    if ((r = bind(c, ch, &e->inst, arg)) != NV50_OK) return r;
    ht->n++;
    /* card_type >= NV_50: inst = node->offset; addr 4: context |= inst >> 4 */
    context |= e->inst.offset >> 4;
    NV_SRC("core/ramht.c:93-94 nvkm_ramht_update");
    nv50_wo32(c, &ht->gpuobj, (co << 3) + 0, handle);
    nv50_wo32(c, &ht->gpuobj, (co << 3) + 4, context);
    nv50_instmem_done(c);
    return NV50_OK;
}

/* core/ramht.c nvkm_ramht_remove -> nvkm_ramht_update(.., NULL, -1, 0, 0, 0) */
static void ramht_remove(struct nv50_core *c, struct nv50_chan *ch, u32 idx)
{
    struct nv50_ramht *ht = &ch->ramht;
    struct nv50_ramht_ent *e = &ht->ent[idx];
    u32 co = e->co;
    nv50_gpuobj_del(c, &e->inst);
    NV_SRC("core/ramht.c:93-94 nvkm_ramht_update (remove)");
    nv50_wo32(c, &ht->gpuobj, (co << 3) + 0, 0);
    nv50_wo32(c, &ht->gpuobj, (co << 3) + 4, 0);
    nv50_instmem_done(c);
    ht->ent[idx] = ht->ent[ht->n - 1];
    ht->n--;
}

/* ---------------------------------------------------------------- DMA objects */

/* engine/dma/usernv50.c nv50_dmaobj_bind with the values nv50_dmaobj_new
 * computes for target VM, access VM and no class data (size == 0):
 * priv = PRIV_VM 0, part = PART_VM 0, comp = COMP_VM 3, kind = KIND_VM 0x7f:
 *   flags0 = comp << 29 | kind << 22 | user << 20 | class = 0x7fc00000 | class
 *   flags5 = part << 16 = 0 */
void nv50_dmaobj_bind(struct nv50_core *c, struct nv50_gpuobj *o, u32 cls, u64 start, u64 limit)
{
    NV_SRC("engine/dma/usernv50.c:51-57 nv50_dmaobj_bind");
    nv50_wo32(c, o, 0x00, (3u << 29) | (0x7fu << 22) | (0u << 20) | cls);
    nv50_wo32(c, o, 0x04, (u32)limit);
    nv50_wo32(c, o, 0x08, (u32)start);
    nv50_wo32(c, o, 0x0c, (u32)(limit >> 32) << 24 | (u32)(start >> 32));
    nv50_wo32(c, o, 0x10, 0x00000000);
    nv50_wo32(c, o, 0x14, 0x00000000);   /* flags5 */
    nv50_instmem_done(c);
}

/* RAMHT binder for a VM ctxdma covering the whole VM (nouveau_chan.c
 * nouveau_channel_init: NV_DMA_IN_MEMORY, TARGET_VM, ACCESS_VM, start 0,
 * limit vmm.limit - 1). arg = class. */
static int bind_vm_dma(struct nv50_core *c, struct nv50_chan *ch, struct nv50_gpuobj *o, u32 arg)
{
    int r = nv50_gpuobj_new(c, 24, 16, NV_FALSE, &ch->inst, o);
    if (r) return r;
    nv50_dmaobj_bind(c, o, arg, 0, c->vm.limit - 1);
    return NV50_OK;
}

/* The notifier ctxdma, nouveau_abi16.c nouveau_abi16_ioctl_notifierobj_alloc
 * for Tesla: NV_DMA_IN_MEMORY, TARGET_VM, ACCESS_VM, [start, start + size - 1]
 * where start is the notifier's VA (here inside the fence page). */
static int bind_notify_dma(struct nv50_core *c, struct nv50_chan *ch, struct nv50_gpuobj *o, u32 arg)
{
    u64 start = ch->fence->gpu + NV50_NOTIFY_OFFSET;
    int r = nv50_gpuobj_new(c, 24, 16, NV_FALSE, &ch->inst, o);
    if (r) return r;
    nv50_dmaobj_bind(c, o, arg, start, start + NV50_NOTIFY_SIZE - 1);
    return NV50_OK;
}

/* ---------------------------------------------------------------- channels */

struct nv50_chan *nv50_chan_by_inst(struct nv50_core *c, u64 inst)
{
    u32 i;
    for (i = 1; i < NV50_MAX_CHANNELS; i++)
        if (c->chans[i].active && c->chans[i].inst.addr == inst) return &c->chans[i];
    return NULL;
}

static u32 ilog2(u32 v)
{
    u32 r = 0;
    while (v >>= 1) r++;
    return r;
}

/* engine/fifo/g84.c g84_chan_ramfc_write */
static int ramfc_write(struct nv50_core *c, struct nv50_chan *ch, u64 offset, u64 length, u32 devm)
{
    const u32 limit2 = ilog2((u32)(length / 8));
    int r;

    if ((r = nv50_gpuobj_new(c, 0x0200, 0, NV_TRUE, &ch->inst, &ch->eng)) != NV50_OK) return r;
    if ((r = nv50_gpuobj_new(c, 0x4000, 0, NV_FALSE, &ch->inst, &ch->pgd)) != NV50_OK) return r;
    if ((r = nv50_gpuobj_new(c, 0x1000, 0x400, NV_TRUE, &ch->inst, &ch->cache)) != NV50_OK) return r;
    if ((r = nv50_gpuobj_new(c, 0x100, 0x100, NV_TRUE, &ch->inst, &ch->ramfc)) != NV50_OK) return r;
    if ((r = ramht_new(c, ch, 0x8000, 16)) != NV50_OK) return r;

    NV_SRC("engine/fifo/g84.c:70-82 g84_chan_ramfc_write");
    nv50_wo32(c, &ch->ramfc, NV_G80_RAMFC_DMA_FETCH, 0x403f6078);
    nv50_wo32(c, &ch->ramfc, NV_G80_RAMFC_DMA_TIMESLICE, 0x01003fff);
    nv50_wo32(c, &ch->ramfc, NV_G80_RAMFC_DMA_INSTANCE, ch->push.offset >> 4);
    nv50_wo32(c, &ch->ramfc, NV_G80_RAMFC_IB_ADDRESS_LOW, (u32)offset);
    nv50_wo32(c, &ch->ramfc, NV_G80_RAMFC_IB_CONFIG, (u32)(offset >> 32) | (limit2 << 16));
    nv50_wo32(c, &ch->ramfc, NV_G80_RAMFC_ACQUIRE_TIMEOUT, 0x7fffffff);
    nv50_wo32(c, &ch->ramfc, NV_G80_RAMFC_UNK88, 0x00000000);
    nv50_wo32(c, &ch->ramfc, NV_G80_RAMFC_SLI, 0x30000000 | devm);
    nv50_wo32(c, &ch->ramfc, NV_G80_RAMFC_RAMHT, ((ch->ramht.bits - 9) << 27) |
                                                 (4 << 24) /* SEARCH_FULL */ |
                                                 (ch->ramht.gpuobj.offset >> 4));
    nv50_wo32(c, &ch->ramfc, NV_G80_RAMFC_CACHE_INST, (u32)(ch->cache.addr >> 10));
    nv50_wo32(c, &ch->ramfc, NV_G80_RAMFC_CHAN_INST, (u32)(ch->inst.addr >> 12));
    nv50_instmem_done(c);
    return NV50_OK;
}

static void chan_free(struct nv50_core *c, struct nv50_chan *ch)
{
    u32 id = ch->id;
    /* engine/fifo/chan.c nvkm_chan_del */
    nv50_gpuobj_del(c, &ch->ramht.gpuobj);
    nv50_gpuobj_del(c, &ch->pgd);
    nv50_gpuobj_del(c, &ch->eng);
    nv50_gpuobj_del(c, &ch->cache);
    nv50_gpuobj_del(c, &ch->ramfc);
    if (ch->inst.size) nv50_vm_part(c, &c->vm, &ch->inst);
    nv50_gpuobj_del(c, &ch->push);
    nv50_gpuobj_del(c, &ch->inst);
    if (ch->pb) nv50_bo_free(c, ch->pb->handle, 0, 0);
    if (ch->ib) nv50_bo_free(c, ch->ib->handle, 0, 0);
    if (ch->fence) nv50_bo_free(c, ch->fence->handle, 0, 0);
    os_memset(ch, 0, sizeof *ch);
    ch->id = id;
}

static int nv50_chan_create_locked(struct nv50_core *c, const struct nv50_chan_create_in *in, u32 owner, struct nv50_chan_create_out *out)
{
    struct nv50_chan *ch = NULL;
    u32 pb_size, ib_entries, i;
    int r;

    if (!c->fifo_ready || !c->gr_ready) return NV50_ERR_HW;
    pb_size = in->pb_size ? in->pb_size : 256u * 1024u;
    ib_entries = in->ib_entries ? in->ib_entries : 512u;
    if ((ib_entries & (ib_entries - 1)) || ib_entries < 2 || ib_entries > 0x8000u || (pb_size & 3))
        return NV50_ERR_INVAL;

    /* engine/fifo/chid.c nvkm_chid_get: lowest free id; 0 is unusable
     * (nv50.c nv50_fifo_chid_ctor) */
    for (i = 1; i < NV50_MAX_CHANNELS; i++)
        if (!c->chans[i].active && !c->chans[i].inst.size) { ch = &c->chans[i]; break; }
    if (!ch) return NV50_ERR_NOCHAN;
    os_memset(ch, 0, sizeof *ch);
    ch->id = i;
    ch->client_type = in->client_type;
    ch->owner = owner;
    ch->ib_entries = ib_entries;
    ch->user = NV_USER_DMA(i);

    /* The buffers the DRM allocates before the channel (nouveau_chan.c
     * nouveau_channel_prep): pushbuffer and IB ring, plus our fence page. */
    ch->pb = nv50_bo_new_kernel(c, pb_size, 0);
    ch->ib = nv50_bo_new_kernel(c, (u64)ib_entries * 8, NV50_BO_FLAG_ZERO);
    ch->fence = nv50_bo_new_kernel(c, 4096, NV50_BO_FLAG_ZERO);
    if (!ch->pb || !ch->ib || !ch->fence || !ch->pb->cpu || !ch->ib->cpu || !ch->fence->cpu) {
        r = NV50_ERR_NOMEM;
        goto fail;
    }

    /* engine/fifo/chan.c nvkm_chan_new_ */
    if ((r = nv50_gpuobj_new(c, 0x10000, 0x1000, NV_FALSE, NULL, &ch->inst)) != NV50_OK) goto fail;   /* nv50_chan_inst */
    if ((r = nv50_vm_join(c, &c->vm, &ch->inst)) != NV50_OK) goto fail;
    /* push ctxdma: nvkm_object_bind(&dmaobj->object, chan->inst, -16, &chan->push);
     * nouveau_chan.c: NV_DMA_FROM_MEMORY, TARGET_VM, ACCESS_VM, [0, vmm.limit - 1] */
    if ((r = nv50_gpuobj_new(c, 24, -16, NV_FALSE, &ch->inst, &ch->push)) != NV50_OK) goto fail;
    nv50_dmaobj_bind(c, &ch->push, NV_DMA_FROM_MEMORY, 0, c->vm.limit - 1);
    /* ramfc: offset/length of the IB ring; devm = BIT(0) (nouveau_chan.c) */
    if ((r = ramfc_write(c, ch, ch->ib->gpu, (u64)ib_entries * 8, 0x001)) != NV50_OK) goto fail;

    /* engine/fifo/uchan.c nvkm_uchan_init: bind, allow (start), insert */
    NV_SRC("engine/fifo/g84.c:39 g84_chan_bind");
    nv_wr32(c, NV_PFIFO_CHAN_TABLE(ch->id), (u32)(ch->ramfc.addr >> 8));
    chan_start(c, ch);
    ch->active = NV_TRUE;
    c->runl_order[c->runl_n++] = ch->id;
    if ((r = runl_update(c, NV_TRUE)) != NV50_OK) {
        nv50_dump_hang_state(c, ch->id);
        goto fail_active;
    }

    /* the objects every client gets: ctxdmas (vram, gart as nouveau_chan.c
     * nouveau_channel_init; the notifier as abi16), M2MF/2D/3D (gr.c) */
    if ((r = nv50_ramht_add(c, ch, NV50_HANDLE_DMA_VRAM, NV50_ENGN_SW << 20, bind_vm_dma, NV_DMA_IN_MEMORY)) != NV50_OK)
        goto fail_active;
    if ((r = nv50_ramht_add(c, ch, NV50_HANDLE_DMA_GART, NV50_ENGN_SW << 20, bind_vm_dma, NV_DMA_IN_MEMORY)) != NV50_OK)
        goto fail_active;
    if ((r = nv50_ramht_add(c, ch, NV50_HANDLE_NOTIFY, NV50_ENGN_SW << 20, bind_notify_dma, NV_DMA_IN_MEMORY)) != NV50_OK)
        goto fail_active;
    if ((r = nv50_gr_bind_classes(c, ch)) != NV50_OK) goto fail_active;

    os_memset(out, 0, sizeof *out);
    out->chan = ch->id;
    out->pb_lin = (u32)(uptr)ch->pb->cpu;
    out->pb_gpu = ch->pb->gpu;
    out->pb_size = (u32)ch->pb->size;
    out->ib_lin = (u32)(uptr)ch->ib->cpu;
    out->ib_gpu = ch->ib->gpu;
    out->ib_entries = ib_entries;
    out->ctrl_lin = c->bar0.cpu ? (u32)(uptr)(c->bar0.cpu + ch->user) : 0;
    out->fence_lin = (u32)(uptr)ch->fence->cpu;
    out->fence_gpu = ch->fence->gpu;
    out->ramht_lin = 0;
    os_info("fifo: channel %u (%s): inst %llx ramfc %llx ib %llx/%u pb %llx fence %llx", ch->id,
            nv50_client_name(ch->client_type), (unsigned long long)ch->inst.addr, (unsigned long long)ch->ramfc.addr,
            (unsigned long long)ch->ib->gpu, ib_entries, (unsigned long long)ch->pb->gpu,
            (unsigned long long)ch->fence->gpu);
    return NV50_OK;

fail_active:
    nv50_chan_destroy(c, ch->id);
    return r;
fail:
    chan_free(c, ch);
    return r;
}

int nv50_chan_create(struct nv50_core *c, const struct nv50_chan_create_in *in, u32 owner, struct nv50_chan_create_out *out)
{
    int r;
    os_lock();
    if (c->n_chan_orphans) nv50_owner_reap(c);  /* a destroyed process's channel gives its slot back, if idle now */
    r = nv50_chan_create_locked(c, in, owner, out);
    os_unlock();
    return r;
}

static void runl_remove(struct nv50_core *c, u32 id)
{
    u32 i, j;
    for (i = j = 0; i < c->runl_n; i++)
        if (c->runl_order[i] != id) c->runl_order[j++] = c->runl_order[i];
    c->runl_n = j;
}

/* Has PFIFO consumed everything submitted on this channel? The USER area
 * shows the channel's pointers whether or not it is loaded (envytools
 * dma-pusher.rst "Channel control area"); CACHE1 only when PUSH1 names it.
 * Methods already in CACHE1 and work PGRAPH is still executing are not
 * waited for here; the context-save kick in gr.c ectx_bind (unbind)
 * follows. The CACHE1 method queue pointers (0x3210 PUT/0x3270 GET) are
 * not compared: simgpu keeps them as plain storage, so after the
 * CACHE_ERROR handler advances GET they never match again. Open item in
 * docs/hw/bringup.md. */
static nv_bool chan_idle(struct nv50_core *c, struct nv50_chan *ch)
{
    if (nv_rd32(c, NV_USER_DMA_IB_GET(ch->id)) != nv_rd32(c, NV_USER_DMA_IB_PUT(ch->id))) return NV_FALSE;
    if (nv_rd32(c, NV_USER_DMA_DMA_GET(ch->id)) != nv_rd32(c, NV_USER_DMA_DMA_PUT(ch->id))) return NV_FALSE;
    if ((nv_rd32(c, NV_PFIFO_CACHE1_PUSH1) & NV_PFIFO_CACHE1_PUSH1_CHID__MASK) == ch->id) {
        if (nv_rd32(c, NV_PFIFO_CACHE1_DMA_GET) != nv_rd32(c, NV_PFIFO_CACHE1_DMA_PUT)) return NV_FALSE;
    }
    return NV_TRUE;
}

/* Ours (owner.c's reclaim): every channel has had all its IB entries and
 * pushbuffer words fetched and CACHE1 drained, and PGRAPH is not busy
 * (STATUS bit 0, "any unit busy", as gr.c reads it on a hang): no work
 * queued before this point can still touch memory. A channel that never
 * drains (killed, stuck) keeps the answer no. CACHE1 is read only for the
 * channel PFIFO has loaded; one switched out with methods still in its
 * saved cache looks idle while PGRAPH waits for the switch back (review
 * 2026-11-10; the core does not know the fences clients emitted, which
 * would close this), so the answer must hold twice, 2 ms apart: PFIFO
 * switches back to a channel with work long before that. */
static nv_bool gpu_idle_once(struct nv50_core *c)
{
    u32 i;
    for (i = 1; i < NV50_MAX_CHANNELS; i++)
        if (c->chans[i].active && !chan_idle(c, &c->chans[i])) return NV_FALSE;
    return !(nv_rd32(c, NV_PGRAPH_STATUS) & NV_PGRAPH_STATUS_ALL);
}

nv_bool nv50_gpu_idle(struct nv50_core *c)
{
    if (!gpu_idle_once(c)) return NV_FALSE;
    os_sleep_us(2000);
    return gpu_idle_once(c);
}

/* Ours (owner.c's channel reclaim, api.h CHAN_OWN): the GPU is idle on
 * this channel. Everything it was given is fetched and out of CACHE1, or
 * the core stopped it (an errored channel: disabled in the channel
 * table, nothing more is fetched; it never looks drained), and PGRAPH is
 * not busy; twice, 2 ms apart, for the reason nv50_gpu_idle gives. PGRAPH
 * busy with another channel's work holds it too: the core cannot tell
 * whose work PGRAPH runs. */
static nv_bool chan_gpu_idle_once(struct nv50_core *c, struct nv50_chan *ch)
{
    if (!ch->active) return NV_TRUE;
    if (!ch->errored && !chan_idle(c, ch)) return NV_FALSE;
    return !(nv_rd32(c, NV_PGRAPH_STATUS) & NV_PGRAPH_STATUS_ALL);
}

nv_bool nv50_chan_gpu_idle(struct nv50_core *c, u32 chan)
{
    struct nv50_chan *ch;
    if (chan == 0 || chan >= NV50_MAX_CHANNELS) return NV_FALSE;
    ch = &c->chans[chan];
    if (!chan_gpu_idle_once(c, ch)) return NV_FALSE;
    os_sleep_us(2000);
    return chan_gpu_idle_once(c, ch);
}

const char *nv50_client_name(u32 client_type)
{
    switch (client_type) {
    case NV50_CLIENT_GDI:   return "GDI";
    case NV50_CLIENT_D3D:   return "D3D";
    case NV50_CLIENT_TOOL:  return "tool";
    case NV50_CLIENT_DDRAW: return "DirectDraw";
    case NV50_CLIENT_GL:    return "GL";
    default:                return "client ?";
    }
}

nv_bool nv50_chan_any_errored(struct nv50_core *c)
{
    u32 i;
    for (i = 1; i < NV50_MAX_CHANNELS; i++)
        if (c->chans[i].active && c->chans[i].errored) return NV_TRUE;
    return NV_FALSE;
}

/* nouveau_abi16.c:182 nouveau_abi16_chan_fini -> nouveau_chan.c
 * nouveau_channel_idle: before the channel is torn down, wait for the
 * work already submitted on it. nouveau emits a fence and waits for it;
 * the core does not own the channel's pushbuffer, so it waits for the
 * channel's work to be done (ours): everything kicked fetched and out of
 * CACHE1, or the core stopped the channel, and PGRAPH not busy, twice 2 ms
 * apart (chan_gpu_idle_once, as the reclaim's test). PFIFO alone is not
 * enough: a context unbind while PGRAPH still runs the channel's work
 * drops the rest of it and leaves PGRAPH trapping on the next channel's
 * first work until a new core init (docs/hw/bringup.md "Channel
 * teardown"). PGRAPH busy with another channel's work holds the wait too.
 * Rule 7: bounded; the caller logs the hang state when it runs out. While
 * the core lock is held the IRQ thread cannot run, so interrupts are
 * serviced from here (a trap may be what the channel is stuck on). */
static int chan_drain(struct nv50_core *c, struct nv50_chan *ch, u32 ms)
{
    u64 limit = os_time_us() + (u64)ms * 1000ull;

    NV_SRC("ours: fifo.c chan_drain (nouveau_channel_idle waits on a fence)");
    for (;;) {
        if (chan_gpu_idle_once(c, ch)) {
            os_sleep_us(2000);
            if (chan_gpu_idle_once(c, ch)) return NV50_OK;
        }
        if (os_time_us() >= limit) return NV50_ERR_TIMEOUT;
        nv50_intr(c);
        os_sleep_us(100);
    }
}

/* The teardown after the drain (drain_ms 0: none; none for a channel the
 * core stopped, as before), the context save kick waiting up to kick_ms. */
static int nv50_chan_destroy_locked(struct nv50_core *c, u32 chan, u32 drain_ms, u32 kick_ms)
{
    struct nv50_chan *ch;
    u64 t0 = os_time_us(), t1, t2, t3;

    if (chan == 0 || chan >= NV50_MAX_CHANNELS || !c->chans[chan].active) return NV50_ERR_INVAL;
    ch = &c->chans[chan];

    if (drain_ms && !ch->errored && chan_drain(c, ch, drain_ms) != NV50_OK) {
        os_err("fifo: channel %u: its work not done after %u ms, destroying anyway", ch->id, drain_ms);
        nv50_dump_hang_state(c, ch->id);
    }
    t1 = os_time_us();

    /* object fini: the last graphics object unbinds the PGRAPH context
     * (engine/fifo/uchan.c nvkm_uchan_object_fini_1) */
    nv50_gr_unbind(c, ch, kick_ms);
    t2 = os_time_us();

    /* engine/fifo/uchan.c nvkm_uchan_fini: block, remove (+ run list
     * update and wait), unbind */
    if (!ch->errored) chan_stop(c, ch);
    runl_remove(c, ch->id);
    if (runl_update(c, NV_TRUE) != NV50_OK)
        os_err("fifo: channel %u: run list removal did not complete", ch->id);
    t3 = os_time_us();
    /* the core lock is held throughout (interrupts off in the VxD):
     * a long teardown is said with its parts */
    if (t3 - t0 >= 50000u)
        os_warn("fifo: channel %u: destroyed in %u ms under the core lock (drain %u, context unbind %u, run list %u)",
                ch->id, (u32)((t3 - t0) / 1000u), (u32)((t1 - t0) / 1000u), (u32)((t2 - t1) / 1000u),
                (u32)((t3 - t2) / 1000u));
    NV_SRC("engine/fifo/nv50.c:68 nv50_chan_unbind");
    nv_wr32(c, NV_PFIFO_CHAN_TABLE(ch->id), 0x00000000);
    ch->active = NV_FALSE;

    /* object dtors: RAMHT entries, then the context (vctx) */
    while (ch->ramht.n) ramht_remove(c, ch, ch->ramht.n - 1);
    if (ch->has_grctx) {
        nv50_gpuobj_del(c, &ch->grctx);
        c->vm.engref_gr--;
        ch->has_grctx = NV_FALSE;
    }
    if (ch->orphan && c->n_chan_orphans) c->n_chan_orphans--;  /* owner.c */
    chan_free(c, ch);
    return NV50_OK;
}

#define NV50_KICK_MSEC 2000u            /* g84_ectx_bind's nvkm_msec */

int nv50_chan_destroy(struct nv50_core *c, u32 chan)
{
    int r;
    os_lock();
    r = nv50_chan_destroy_locked(c, chan, NV50_CHAN_MSEC, NV50_KICK_MSEC);
    os_unlock();
    return r;
}

/* owner.c's reclaim: the channel's work done (its idle test) or given up
 * on (NV50_CHAN_MSEC after CHAN_DESTROY's handover): no drain, the context
 * save kick bounded by NV50_CHAN_DESTROY_MSEC */
int nv50_chan_teardown(struct nv50_core *c, u32 chan)
{
    int r;
    os_lock();
    r = nv50_chan_destroy_locked(c, chan, 0, NV50_CHAN_DESTROY_MSEC);
    os_unlock();
    return r;
}

/* CHAN_DESTROY (api.h): not a channel whose owner is destroyed; owner.c
 * destroys that one when the GPU is idle on it. The channel's work is
 * waited for NV50_CHAN_DESTROY_MSEC at most, polled with the core lock let
 * go between the polls (the VxD's interrupts on, the ISR acknowledging
 * what the channel may be stuck on); a channel whose work is not done by
 * then is handed to the reclaim (owner.c), which destroys it once the GPU
 * is idle on it, or tears it down NV50_CHAN_MSEC after the handover. The
 * caller's channel is gone either way: the answer is NV50_OK. */
int nv50_chan_destroy_client(struct nv50_core *c, u32 chan)
{
    struct nv50_chan *ch;
    u64 t0, limit;
    nv_bool seen = NV_FALSE, done = NV_FALSE;
    int r = NV50_OK;

    if (chan == 0 || chan >= NV50_MAX_CHANNELS) return NV50_ERR_INVAL;
    ch = &c->chans[chan];
    os_lock();
    if (!ch->active) {
        os_unlock();
        return NV50_ERR_INVAL;
    }
    if (ch->orphan) {
        os_warn("fifo: CHAN_DESTROY %u refused: the channel of %s %08x waits for the reclaim", chan,
                ch->handed ? "an earlier CHAN_DESTROY, owner" : "destroyed process", ch->owner);
        os_unlock();
        return NV50_ERR_INVAL;
    }
    t0 = os_time_us();
    limit = t0 + (u64)NV50_CHAN_DESTROY_MSEC * 1000ull;
    for (;;) {
        nv_bool once = chan_gpu_idle_once(c, ch);
        if (once && seen) { done = NV_TRUE; break; }      /* twice, 2 ms apart */
        seen = once;
        if (os_time_us() >= limit) break;
        os_unlock();
        if (!c->have_irq) nv50_intr(c);
        os_sleep_us(seen ? 2000u : 500u);
        os_lock();
        if (!ch->active || ch->orphan) {                  /* nothing else destroys it; defensive */
            os_unlock();
            return NV50_ERR_INVAL;
        }
    }
    if (done) {
        r = nv50_chan_destroy_locked(c, chan, 0, NV50_KICK_MSEC);
    } else {
        /* rule 7: the wait ran out, the state first */
        os_err("fifo: channel %u (%s, owner %08x): its work not done %u ms after CHAN_DESTROY: handed to the reclaim, "
               "destroyed once the GPU is idle on it, torn down %u ms after this at the latest", chan,
               nv50_client_name(ch->client_type), ch->owner, (u32)((os_time_us() - t0) / 1000u), NV50_CHAN_MSEC);
        nv50_dump_hang_state(c, chan);
        ch->orphan = NV_TRUE;
        ch->handed = NV_TRUE;
        ch->orphan_us = os_time_us();
        c->n_chan_orphans++;
    }
    os_unlock();
    return r;
}

/* engine/fifo/chan.c nvkm_chan_error: block the channel (g84 has no
 * preempt), keep it in the run list until destroy. */
static void nv50_chan_kill_locked(struct nv50_core *c, u32 chan)
{
    struct nv50_chan *ch;
    if (chan == 0 || chan >= NV50_MAX_CHANNELS || !c->chans[chan].active) return;
    ch = &c->chans[chan];
    if (ch->errored) return;
    os_err("fifo: channel %u: errored - disabling channel", chan);
    chan_stop(c, ch);
    ch->errored = NV_TRUE;
}

void nv50_chan_kill(struct nv50_core *c, u32 chan)
{
    os_lock();
    nv50_chan_kill_locked(c, chan);
    os_unlock();
}

/* Debug submit (api.h NV50_IOCTL_SUBMIT): check that each IB entry points
 * into this channel's pushbuffer, then write IB_PUT through MMIO. Returns
 * the fence page's current value; clients track their own sequence. */
static int nv50_chan_submit_locked(struct nv50_core *c, u32 chan, u32 ib_first, u32 ib_count, u32 *fence_seq)
{
    struct nv50_chan *ch;
    volatile u32 *ib;
    u32 i, put;

    if (chan == 0 || chan >= NV50_MAX_CHANNELS || !c->chans[chan].active) return NV50_ERR_INVAL;
    ch = &c->chans[chan];
    if (ch->errored) return NV50_ERR_HW;
    if (ib_first >= ch->ib_entries || ib_count == 0 || ib_count >= ch->ib_entries) return NV50_ERR_INVAL;
    ib = (volatile u32 *)ch->ib->cpu;
    for (i = 0; i < ib_count; i++) {
        u32 n = (ib_first + i) % ch->ib_entries;
        u64 e = (u64)ib[n * 2] | ((u64)ib[n * 2 + 1] << 32);
        u64 addr = e & NV_IB_ENTRY_ADDRESS__MASK;
        u64 len = ((e & NV_IB_ENTRY_SIZE__MASK) >> NV_IB_ENTRY_SIZE__SHIFT) << NV_IB_ENTRY_SIZE__SHR;
        if (len == 0 || addr < ch->pb->gpu || addr + len > ch->pb->gpu + ch->pb->size) {
            os_err("submit: chan %u IB[%u] = %08x%08x outside the pushbuffer %llx+%llx", chan, n,
                   (u32)(e >> 32), (u32)e, (unsigned long long)ch->pb->gpu, (unsigned long long)ch->pb->size);
            return NV50_ERR_INVAL;
        }
    }
    put = (ib_first + ib_count) % ch->ib_entries;
    os_wmb();
    nv_wr32(c, NV_USER_DMA_IB_PUT(ch->id), put);
    ch->ib_put = put;
    if (fence_seq) *fence_seq = nv50_fence_current(c, chan);
    return NV50_OK;
}

int nv50_chan_submit(struct nv50_core *c, u32 chan, u32 ib_first, u32 ib_count, u32 *fence_seq)
{
    int r;
    os_lock();
    r = nv50_chan_submit_locked(c, chan, ib_first, ib_count, fence_seq);
    os_unlock();
    return r;
}
