/* SPDX-License-Identifier: MIT */
/*
 * fifo.c - PFIFO, G84 style: channel table, playlist, RAMFC load/save,
 * USER areas, the DMA pusher (IB and NV4-style DMA mode), the puller
 * (object binding through RAMHT, semaphores, reference counter) and the
 * PFIFO interrupt.
 *
 * Sources: envytools docs/hw/fifo/dma-pusher.rst (pusher state, commands,
 * the pre-GF100 pusher pseudocode, channel control area), puller.rst
 * (puller methods, RAMHT objects, semaphores), intro.rst (engine ids);
 * rnndb fifo/g80_pfifo.xml (registers, G80_RAMFC, IB_ENTRY, USER_DMA).
 * envytools docs/hw/fifo/g80-pfifo.rst is all "todo"; channel table,
 * playlist and RAMHT hashing therefore partly follow nouveau, marked at
 * each spot.
 */
#include "sg_internal.h"

#include <stdlib.h>
#include <string.h>

#define ENG_SOFTWARE 0u   /* g80_pfifo_engine (rnndb) / fifo/intro.rst */
#define ENG_PGRAPH   1u

/* CACHE1.PULL0.SEMAPHORE_ERROR values, rnndb (= puller.rst G80:GF100 list) */
#define SEMERR_UNALIGNED 1u
#define SEMERR_STATE     2u
#define SEMERR_TOO_LARGE 3u
#define SEMERR_MEM_FAULT 4u

/* DMA_STATE.ERROR values, rnndb (= dma-pusher.rst "Errors") */
#define PBERR_CALL_SUBR_ACTIVE  1u
#define PBERR_INVALID_MTHD      2u
#define PBERR_RET_SUBR_INACTIVE 3u
#define PBERR_INVALID_CMD       4u
#define PBERR_IB_EMPTY          5u
#define PBERR_MEM_FAULT         6u

static struct sg_vmctx vmctx(const struct sg_chan *ch, u32 eng, u32 client, u32 sub)
{
    struct sg_vmctx c;
    c.inst = ch->inst;
    c.inst_tgt = ch->inst_tgt;
    c.eng = eng;
    c.client = client;
    c.sub = sub;
    return c;
}

/* ------------------------------------------------------------ RAMFC */

static u32 dma_state_word(const struct sg_chan *ch)
{
    return (ch->ni ? NV_PFIFO_CACHE1_DMA_STATE_NONINC : 0) |
           (ch->mthd << 2 & NV_PFIFO_CACHE1_DMA_STATE_METHOD__MASK) |
           (ch->subc << NV_PFIFO_CACHE1_DMA_STATE_SUBCHANNEL__SHIFT & NV_PFIFO_CACHE1_DMA_STATE_SUBCHANNEL__MASK) |
           (ch->lenp ? NV_PFIFO_CACHE1_DMA_STATE_LARGE_NONINCR_LEN_PENDING : 0) |
           (ch->subr_active ? NV_PFIFO_CACHE1_DMA_STATE_SUBROUTINE_ACTIVE : 0) |
           (ch->nonmain ? NV_PFIFO_CACHE1_DMA_STATE_NON_MAIN : 0) |
           (ch->push_err << 29);
}

static u32 pull1_word(const struct sg_chan *ch)
{
    return (ch->last_engine & NV_PFIFO_CACHE1_PULL1_ENGINE__MASK) |
           (ch->acq_active ? NV_PFIFO_CACHE1_PULL1_ACQUIRE_ACTIVE : 0) |
           (ch->acq_source ? NV_PFIFO_CACHE1_PULL1_ACQUIRE_SOURCE_NEW : 0) |
           (ch->acq_mode ? NV_PFIFO_CACHE1_PULL1_ACQUIRE_MODE_GEQUAL : 0);
}

static u32 semaphore_word(const struct sg_chan *ch)
{
    return ((ch->sem_off >> 2) & NV_PFIFO_CACHE1_SEMAPHORE_OFFSET__MASK) |
           (ch->sem_off_valid ? NV_PFIFO_CACHE1_SEMAPHORE_OFFSET_VALID : 0) |
           (ch->sem.sel << NV_PFIFO_CACHE1_SEMAPHORE_DMA_INST__SHIFT);
}

static u32 engine_word(const struct sg_chan *ch)
{
    u32 i, v = 0;
    for (i = 0; i < SG_NSUBC; i++)
        v |= (ch->engines[i] & 0xf) << (4 * i);
    return v;
}

static u32 rf(struct simgpu *g, const struct sg_chan *ch, u32 o)
{
    return sg_inst_rd32(g, ch->ramfc_tgt, ch->ramfc + o);
}

static void wf(struct simgpu *g, const struct sg_chan *ch, u32 o, u32 v)
{
    sg_inst_wr32(g, ch->ramfc_tgt, ch->ramfc + o, v);
}

/* Load a channel's state from its RAMFC (layout: rnndb G80_RAMFC; the
 * fields after CACHE_CNT are "following G84+"). The channel structure is
 * RAMFC.CHAN_INST (g80_channel); G84 channel structure layout:
 * g80-vm.rst "Channels" (engine context DMA objects at 0x000-0x200, page
 * directory at 0x200). */
static int chan_load(struct simgpu *g, struct sg_chan *ch)
{
    u32 w, i;
    ch->ramfc = (u64)(ch->table & NV_PFIFO_CHAN_TABLE_RAMFC_ADDR__MASK) << NV_PFIFO_CHAN_TABLE_RAMFC_ADDR__SHR;
    ch->ramfc_tgt = (ch->table & NV_PFIFO_CHAN_TABLE_RAMFC_TARGET__MASK) >> NV_PFIFO_CHAN_TABLE_RAMFC_TARGET__SHIFT;
    if (ch->ramfc_tgt == SG_TGT_BAD) {
        sg_error(g, SIMGPU_ERR_BAD_TARGET, ch->id, ch->table, 0, "channel table RAMFC target 1");
        return -1;
    }
    if (ch->ramfc == 0 && ch->ramfc_tgt == SG_TGT_VRAM)
        sg_error(g, SIMGPU_ERR_CHAN_SETUP, ch->id, ch->table, 0,
                 "channel enabled with RAMFC at VRAM address 0");
    w = rf(g, ch, NV_G80_RAMFC_CHAN_INST);
    ch->inst = sg_desc_addr(w);
    ch->inst_tgt = sg_desc_tgt(w);
    if (ch->inst_tgt == SG_TGT_BAD || (ch->inst == 0 && ch->inst_tgt == SG_TGT_VRAM)) {
        sg_error(g, SIMGPU_ERR_CHAN_SETUP, ch->id, w, (u32)ch->ramfc,
                 "RAMFC.CHAN_INST does not point at a channel structure");
        return -1;
    }
    ch->ib_put = rf(g, ch, NV_G80_RAMFC_IB_PUT);
    ch->ib_get = rf(g, ch, NV_G80_RAMFC_IB_GET);
    ch->dma_put = rf(g, ch, NV_G80_RAMFC_DMA_PUT) | (u64)(rf(g, ch, NV_G80_RAMFC_DMA_PUT_HIGH) & 0xff) << 32;
    ch->dma_get = rf(g, ch, NV_G80_RAMFC_DMA_GET) | (u64)(rf(g, ch, NV_G80_RAMFC_DMA_GET_HIGH) & 0xff) << 32;
    w = rf(g, ch, NV_G80_RAMFC_DMA_MGET_HIGH);
    ch->dma_mget = rf(g, ch, NV_G80_RAMFC_DMA_MGET) | (u64)(w & 0xff) << 32;
    ch->mget_valid = !!(w & 0x80000000u);
    w = rf(g, ch, NV_G80_RAMFC_DMA_STATE);
    ch->ni = !!(w & NV_PFIFO_CACHE1_DMA_STATE_NONINC);
    ch->mthd = (w & NV_PFIFO_CACHE1_DMA_STATE_METHOD__MASK) >> 2;
    ch->subc = (w & NV_PFIFO_CACHE1_DMA_STATE_SUBCHANNEL__MASK) >> NV_PFIFO_CACHE1_DMA_STATE_SUBCHANNEL__SHIFT;
    ch->lenp = !!(w & NV_PFIFO_CACHE1_DMA_STATE_LARGE_NONINCR_LEN_PENDING);
    ch->subr_active = !!(w & NV_PFIFO_CACHE1_DMA_STATE_SUBROUTINE_ACTIVE);
    ch->nonmain = !!(w & NV_PFIFO_CACHE1_DMA_STATE_NON_MAIN);
    ch->push_err = 0;
    ch->mcnt = rf(g, ch, NV_G80_RAMFC_METHOD_COUNT) & 0xffffff;
    ch->dcount = rf(g, ch, NV_G80_RAMFC_DMA_DCOUNT_SHADOW);
    ch->ib_enable = !!(rf(g, ch, NV_G80_RAMFC_DMA_FETCH) & NV_PFIFO_CACHE1_DMA_FETCH_IB_ENABLE);
    ch->subr_return = rf(g, ch, NV_G80_RAMFC_SUBROUTINE) & NV_PFIFO_CACHE1_SUBROUTINE_RETURN__MASK;
    ch->dma_limit = rf(g, ch, NV_G80_RAMFC_DMA_LIMIT);
    ch->ib_addr = rf(g, ch, NV_G80_RAMFC_IB_ADDRESS_LOW) |
                  (u64)(rf(g, ch, NV_G80_RAMFC_IB_CONFIG) & NV_PFIFO_CACHE1_IB_CONFIG_ADDRESS_HIGH__MASK) << 32;
    ch->ib_order = (rf(g, ch, NV_G80_RAMFC_IB_CONFIG) & NV_PFIFO_CACHE1_IB_CONFIG_ORDER__MASK)
                   >> NV_PFIFO_CACHE1_IB_CONFIG_ORDER__SHIFT;
    w = rf(g, ch, NV_G80_RAMFC_ENGINE);
    for (i = 0; i < SG_NSUBC; i++)
        ch->engines[i] = (w >> (4 * i)) & 0xf;
    w = rf(g, ch, NV_G80_RAMFC_PULL1);
    ch->last_engine = w & NV_PFIFO_CACHE1_PULL1_ENGINE__MASK;
    ch->acq_active = !!(w & NV_PFIFO_CACHE1_PULL1_ACQUIRE_ACTIVE);
    ch->acq_source = !!(w & NV_PFIFO_CACHE1_PULL1_ACQUIRE_SOURCE__MASK);
    ch->acq_mode = !!(w & NV_PFIFO_CACHE1_PULL1_ACQUIRE_MODE__MASK);
    ch->acq_value = rf(g, ch, NV_G80_RAMFC_ACQUIRE_VALUE);
    w = rf(g, ch, NV_G80_RAMFC_SEMAPHORE);
    ch->sem_off = (w & NV_PFIFO_CACHE1_SEMAPHORE_OFFSET__MASK) << 2;
    ch->sem_off_valid = !!(w & NV_PFIFO_CACHE1_SEMAPHORE_OFFSET_VALID);
    sg_dmaobj_read(g, ch->inst, ch->inst_tgt, w >> NV_PFIFO_CACHE1_SEMAPHORE_DMA_INST__SHIFT, &ch->sem);
    ch->ref = rf(g, ch, NV_G80_RAMFC_REF);
    w = rf(g, ch, NV_G80_RAMFC_SLI);
    ch->sli_mask = w & NV_PFIFO_SLI_MASK__MASK;
    ch->sli_active = !!(w & NV_PFIFO_SLI_ACTIVE);
    ch->sli_enable = !!(w & NV_PFIFO_SLI_ENABLE);
    ch->ramht = rf(g, ch, NV_G80_RAMFC_RAMHT);
    ch->sem_addr = rf(g, ch, NV_G80_RAMFC_SEMAPHORE_ADDRESS_LOW) |
                   (u64)(rf(g, ch, NV_G80_RAMFC_SEMAPHORE_ADDRESS_HIGH) & 0xff) << 32;
    ch->sem_seq = rf(g, ch, NV_G80_RAMFC_SEMAPHORE_SEQUENCE);
    /* the pushbuffer/IB DMA object (dma-pusher.rst dma_pushbuffer) */
    sg_dmaobj_read(g, ch->inst, ch->inst_tgt, rf(g, ch, NV_G80_RAMFC_DMA_INSTANCE) & 0xffff, &ch->pushbuf);
    sg_dmaobj_check_class(g, &ch->pushbuf, "pushbuffer DMA object class is not 0x2/0x3/0x3d");
    /* rnndb G80_RAMFC: CACHE_INST "following G84+" (and PFIFO.CACHE1
     * .CACHE_INST, ADDRESS >> 10). The model has no PFIFO CACHE to put there. */
    if (rf(g, ch, NV_G80_RAMFC_CACHE_INST) == 0)
        sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, ch->id, (u32)ch->ramfc, 0,
                "RAMFC.CACHE_INST is 0 on a G84+ channel (no PFIFO cache area)");
    if (ch->ib_enable) {
        if (ch->ib_order > 30) {
            sg_error(g, SIMGPU_ERR_CHAN_SETUP, ch->id, ch->ib_order, 0, "RAMFC IB_CONFIG.ORDER out of range");
            return -1;
        }
        if (ch->ib_addr & 7)
            sg_error(g, SIMGPU_ERR_CHAN_SETUP, ch->id, (u32)ch->ib_addr, 0,
                     "IB ring address not 8-byte aligned (IB entries are 8 bytes)");
        if (!ch->pushbuf.valid)
            sg_error(g, SIMGPU_ERR_CHAN_SETUP, ch->id, ch->pushbuf.sel, 0,
                     "RAMFC.DMA_INSTANCE: no pushbuffer DMA object");
    }
    ch->halt = 0;
    ch->gr_bad = 0;
    ch->loaded = 1;
    return 0;
}

static void chan_save(struct simgpu *g, struct sg_chan *ch)
{
    if (!ch->loaded)
        return;
    wf(g, ch, NV_G80_RAMFC_IB_PUT, ch->ib_put);
    wf(g, ch, NV_G80_RAMFC_IB_GET, ch->ib_get);
    wf(g, ch, NV_G80_RAMFC_DMA_PUT, (u32)ch->dma_put);
    wf(g, ch, NV_G80_RAMFC_DMA_PUT_HIGH, (u32)(ch->dma_put >> 32) & 0xff);
    wf(g, ch, NV_G80_RAMFC_DMA_GET, (u32)ch->dma_get);
    wf(g, ch, NV_G80_RAMFC_DMA_GET_HIGH, (u32)(ch->dma_get >> 32) & 0xff);
    wf(g, ch, NV_G80_RAMFC_DMA_MGET, (u32)ch->dma_mget);
    wf(g, ch, NV_G80_RAMFC_DMA_MGET_HIGH, ((u32)(ch->dma_mget >> 32) & 0xff) | (ch->mget_valid ? 0x80000000u : 0));
    wf(g, ch, NV_G80_RAMFC_DMA_STATE, dma_state_word(ch));
    wf(g, ch, NV_G80_RAMFC_METHOD_COUNT, ch->mcnt);
    wf(g, ch, NV_G80_RAMFC_DMA_DCOUNT_SHADOW, ch->dcount);
    wf(g, ch, NV_G80_RAMFC_SUBROUTINE, (u32)ch->subr_return);
    wf(g, ch, NV_G80_RAMFC_ENGINE, engine_word(ch));
    wf(g, ch, NV_G80_RAMFC_PULL1, pull1_word(ch));
    wf(g, ch, NV_G80_RAMFC_ACQUIRE_VALUE, ch->acq_value);
    wf(g, ch, NV_G80_RAMFC_SEMAPHORE, semaphore_word(ch));
    wf(g, ch, NV_G80_RAMFC_REF, ch->ref);
    wf(g, ch, NV_G80_RAMFC_SLI, ch->sli_mask | (ch->sli_active ? NV_PFIFO_SLI_ACTIVE : 0) |
                                (ch->sli_enable ? NV_PFIFO_SLI_ENABLE : 0));
    wf(g, ch, NV_G80_RAMFC_SEMAPHORE_ADDRESS_HIGH, (u32)(ch->sem_addr >> 32) & 0xff);
    wf(g, ch, NV_G80_RAMFC_SEMAPHORE_ADDRESS_LOW, (u32)ch->sem_addr);
    wf(g, ch, NV_G80_RAMFC_SEMAPHORE_SEQUENCE, ch->sem_seq);
    ch->loaded = 0;
    ch->user_put = 0;
    sg_gr_chan_gone(g, ch);
}

static int chan_has_work(const struct sg_chan *ch)
{
    if (!ch->loaded)
        return ch->user_put != 0;
    return ch->dma_get != ch->dma_put || (ch->ib_enable && ch->ib_get != ch->ib_put) ||
           ch->acq_active || ch->lenp;
}

/* CHAN_TABLE[i] (rnndb, G84- variant): RAMFC_ADDR 23:0 (>> 8),
 * RAMFC_TARGET 25:24, PENDING 30, ENABLE 31. The model loads the RAMFC on
 * ENABLE 0->1 and saves it on ENABLE 1->0 or an address change. PENDING
 * reads 1 while the channel has unprocessed work (model's reading of the
 * name; it is not described anywhere). The bind/start/stop write pattern
 * this has to accept is nouveau's: model follows nouveau here:
 * nvkm/engine/fifo/g84.c:g84_chan_bind, nv50.c:nv50_chan_start/stop,
 * no independent source. */
static void chan_table_write(struct simgpu *g, u32 i, u32 v)
{
    struct sg_chan *ch = &g->chan[i];
    u32 old = ch->table;
    v &= ~NV_PFIFO_CHAN_TABLE_PENDING;
    ch->table = v;
    if (ch->loaded && (!(v & NV_PFIFO_CHAN_TABLE_ENABLE) ||
                       ((old ^ v) & (NV_PFIFO_CHAN_TABLE_RAMFC_ADDR__MASK | NV_PFIFO_CHAN_TABLE_RAMFC_TARGET__MASK))))
        chan_save(g, ch);
    if ((v & NV_PFIFO_CHAN_TABLE_ENABLE) && !ch->loaded) {
        u32 put = ch->ib_put, dput = (u32)ch->dma_put;
        int user = ch->user_put;
        if (i == 0 || i == SG_NCHAN - 1)
            sg_error(g, SIMGPU_ERR_CHAN_SETUP, i, v, 0,
                     "channel 0 (PIO only) or 127 enabled for DMA (dma-pusher.rst: channels 1-126)");
        if (chan_load(g, ch) == 0 && user) {
            /* IB_PUT written through USER before the channel was loaded */
            if (ch->ib_enable) ch->ib_put = put;
            else ch->dma_put = (ch->dma_put & ~(u64)0xffffffffu) | dput;
        }
    }
}

/* Playlist: PLAYLIST (ADDRESS >> 12, TARGET) then PLAYLIST_LEN (LEN 11:0
 * on G84+, rnndb). The playlist entry format (one 32-bit channel id per
 * entry) is not documented: model follows nouveau here:
 * nvkm/engine/fifo/nv50.c:nv50_runl_insert_chan/nv50_runl_commit, no
 * independent source. The update is applied at once; the "update pending"
 * bit nouveau polls (0x100, nv50.c:nv50_runl_pending) and rnndb's UNK8
 * (bit 12 on G84+) both read 0. */
static void playlist_commit(struct simgpu *g, u32 len_reg)
{
    u32 pl = g->regs[NV_PFIFO_CACHE1_PLAYLIST >> 2];
    u64 base = (u64)(pl & NV_PFIFO_CACHE1_PLAYLIST_ADDRESS__MASK) << NV_PFIFO_CACHE1_PLAYLIST_ADDRESS__SHR;
    u32 tgt = (pl & NV_PFIFO_CACHE1_PLAYLIST_TARGET__MASK) >> NV_PFIFO_CACHE1_PLAYLIST_TARGET__SHIFT;
    u32 len = len_reg & NV_PFIFO_CACHE1_PLAYLIST_LEN_LEN__MASK, i, j;
    g->playlist_n = 0;
    if (len > SG_NCHAN) {
        sg_error(g, SIMGPU_ERR_CHAN_SETUP, len, pl, 0, "playlist longer than 128 channels");
        len = SG_NCHAN;
    }
    for (i = 0; i < len; i++) {
        u32 id = sg_inst_rd32(g, tgt, base + i * 4);
        if (id == 0 || id >= SG_NCHAN - 1) {
            sg_error(g, SIMGPU_ERR_CHAN_SETUP, id, i, pl, "playlist entry is not a DMA channel id 1..126");
            continue;
        }
        for (j = 0; j < g->playlist_n; j++)
            if (g->playlist[j] == id)
                break;
        if (j < g->playlist_n) {
            sg_error(g, SIMGPU_ERR_CHAN_SETUP, id, i, pl, "channel listed twice in the playlist");
            continue;
        }
        g->playlist[g->playlist_n++] = id;
    }
    g->rr = 0;
}

/* ------------------------------------------------------------ RAMHT */

/* RAMHT location and size: RAMFC.RAMHT with the PFIFO.RAMHT layout
 * (rnndb: INSTANCE 15:0 >> 4 within the channel structure, SEARCH 25:24,
 * SEARCH_FULL 26, SIZE 28:27 = 4K..32K). The hash and the entry format are
 * documented nowhere in envytools: model follows nouveau here:
 * nvkm/core/ramht.c:nvkm_ramht_hash and nvkm_ramht_update (8-byte entries
 * { handle, context }; context = engine << 20 | object offset >> 4, the
 * engine field width taken from rnndb g80_pfifo_engine (4 bits); an entry
 * with context 0 is empty; hash = XOR-fold of the handle in log2(entries)
 * bit pieces, with nouveau's channel-id term 0 because G80 RAMHTs are per
 * channel and nouveau inserts with chid 0), no independent source.
 * Collisions: linear probing, as in nvkm_ramht_insert; the model probes
 * the number of entries SEARCH says (all with SEARCH_FULL). */
static int ramht_lookup(struct simgpu *g, struct sg_chan *ch, u32 handle, u32 *engine, u32 *addr)
{
    u32 r = ch->ramht;
    u64 base = ch->inst + ((u64)(r & NV_PFIFO_RAMHT_INSTANCE__MASK) << NV_PFIFO_RAMHT_INSTANCE__SHR);
    u32 entries = (4096u << ((r & NV_PFIFO_RAMHT_SIZE__MASK) >> NV_PFIFO_RAMHT_SIZE__SHIFT)) / 8;
    u32 bits = 0, h = 0, x = handle, search, i;
    while ((1u << bits) < entries) bits++;
    while (x) {
        h ^= x & (entries - 1);
        x >>= bits;
    }
    search = (r & NV_PFIFO_RAMHT_SEARCH_FULL) ? entries
             : 16u << ((r & NV_PFIFO_RAMHT_SEARCH__MASK) >> NV_PFIFO_RAMHT_SEARCH__SHIFT);
    if (search > entries) search = entries;
    for (i = 0; i < search; i++) {
        u64 e = base + (u64)((h + i) & (entries - 1)) * 8;
        u32 eh = sg_inst_rd32(g, ch->inst_tgt, e);
        u32 ctx = sg_inst_rd32(g, ch->inst_tgt, e + 4);
        if (ctx != 0 && eh == handle) {
            *engine = (ctx >> 20) & 0xf;
            *addr = ctx & 0xffff;
            /* Not at its hash slot: a collision (nouveau probes linearly
             * too), or the inserting side hashes differently. Neither the
             * hash nor the probing is documented, so say so. */
            if (i)
                sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, handle, h, i,
                        "RAMHT entry found off its hash slot (collision, or a different hash)");
            return 0;
        }
    }
    return -1;
}

/* ------------------------------------------------------------ errors */

static void pusher_error(struct simgpu *g, struct sg_chan *ch, u32 code, u32 word, const char *what)
{
    static const u32 map[7] = { 0, SIMGPU_ERR_PB_CMD, SIMGPU_ERR_PB_MTHD, SIMGPU_ERR_PB_CMD,
                                SIMGPU_ERR_PB_CMD, SIMGPU_ERR_IB_ENTRY, SIMGPU_ERR_PB_MEM_FAULT };
    ch->push_err = code;
    ch->halt |= SG_HALT_PUSHER;
    g->fifo_intr |= NV_PFIFO_INTR_DMA_PUSHER;
    sg_error(g, map[code], ch->id, word, (u32)ch->dma_get, what);
}

static int cache_error(struct simgpu *g, struct sg_chan *ch, u32 code, u32 mthd, u32 data, const char *what)
{
    ch->halt |= SG_HALT_CACHE;
    g->fifo_intr |= NV_PFIFO_INTR_CACHE_ERROR;
    sg_error(g, code, ch->id, mthd, data, what);
    return SG_FAIL;
}

static int sem_error(struct simgpu *g, struct sg_chan *ch, u32 sub, u32 data, const char *what)
{
    ch->sem_err = sub;
    ch->halt |= SG_HALT_SEM;
    g->fifo_intr |= NV_PFIFO_INTR_SEMAPHORE;
    sg_error(g, SIMGPU_ERR_SEMAPHORE, ch->id, sub, data, what);
    return SG_FAIL;
}

/* ------------------------------------------------------------ puller */

/* puller.rst: methods 0-0xfc the G84 puller knows (table "Present on"
 * restricted to G84:GF100). */
static int puller_knows(u32 m)
{
    switch (m) {
    case NV50_M2MF_SUBCHAN_OBJECT: case NV50_M2MF_SUBCHAN_SEMAPHORE_ADDRESS_HIGH: case NV50_M2MF_SUBCHAN_SEMAPHORE_ADDRESS_LOW: case NV50_M2MF_SUBCHAN_SEMAPHORE_SEQUENCE: case NV50_M2MF_SUBCHAN_SEMAPHORE_TRIGGER: case NV50_M2MF_SUBCHAN_NOTIFY_INTR: case NV50_M2MF_SUBCHAN_WRCACHE_FLUSH:
    case NV50_M2MF_SUBCHAN_REF_CNT: case NV50_M2MF_SUBCHAN_DMA_SEMAPHORE: case NV50_M2MF_SUBCHAN_SEMAPHORE_OFFSET: case NV50_M2MF_SUBCHAN_SEMAPHORE_ACQUIRE: case NV50_M2MF_SUBCHAN_SEMAPHORE_RELEASE: case NV50_M2MF_SUBCHAN_YIELD:
        return 1;
    default:
        return m >= 0x100;
    }
}

static int sem_read(struct simgpu *g, struct sg_chan *ch, u64 addr, u32 eng, u32 *v)
{
    struct sg_vmctx c = vmctx(ch, eng, NV_G80_VM_CLIENT_PFIFO_READ, 1);
    u8 b[4];
    if (sg_dma_read(g, &c, &ch->sem, addr, b, 4))
        return -1;
    *v = sg_rd32le(b);
    return 0;
}

static int sem_write(struct simgpu *g, struct sg_chan *ch, u64 addr, const void *buf, u32 len)
{
    struct sg_vmctx c = vmctx(ch, NV_G80_VM_ENGINE_PFIFO, NV_G80_VM_CLIENT_PFIFO_WRITE, 1);
    return sg_dma_write(g, &c, &ch->sem, addr, buf, len);
}

static int acquire_ok(const struct sg_chan *ch, u32 word)
{
    if (ch->acq_mode == 0)
        return word == ch->acq_value;
    return (s32)(word - ch->acq_value) >= 0;
}

/* Retry a pending acquire (puller.rst: retries come from the SEMAPHORE_BG
 * VM engine on G84+). Returns 1 when the channel may continue. */
static int acquire_retry(struct simgpu *g, struct sg_chan *ch)
{
    u32 word;
    u64 a = ch->acq_source ? ch->sem_addr : ch->sem_off;
    if (sem_read(g, ch, a, NV_G80_VM_ENGINE_SEMAPHORE_BG, &word)) {
        ch->acq_active = 0;
        sem_error(g, ch, SEMERR_MEM_FAULT, (u32)a, "semaphore acquire retry faulted");
        return 0;
    }
    if (!acquire_ok(ch, word))
        return 0;
    ch->acq_active = 0;
    return 1;
}

static int acquire_start(struct simgpu *g, struct sg_chan *ch, u64 addr, u32 value, int mode, int source)
{
    u32 word;
    if (sem_read(g, ch, addr, NV_G80_VM_ENGINE_PFIFO, &word))
        return sem_error(g, ch, SEMERR_MEM_FAULT, (u32)addr, "semaphore acquire faulted");
    ch->acq_value = value;
    ch->acq_mode = mode;
    ch->acq_source = source;
    if (!acquire_ok(ch, word))
        ch->acq_active = 1;
    return SG_OK;
}

static u32 class_of(const struct sg_chan *ch, u32 subc)
{
    return ch->engines[subc] == ENG_PGRAPH ? ch->cls[subc] : 0;
}

static void method_event(struct simgpu *g, struct sg_chan *ch, u32 subc, u32 mthd, u32 data)
{
    sg_emit(g, SIMGPU_EV_METHOD, ch->id, subc << 16 | class_of(ch, subc), mthd, data, NULL);
}

/* Puller methods 0x10..0x80 for G84:GF100, puller.rst pseudocode. */
static int puller_method(struct simgpu *g, struct sg_chan *ch, u32 subc, u32 mthd, u32 data)
{
    u32 eng, addr;
    method_event(g, ch, subc, mthd, data);
    switch (mthd) {
    case NV50_M2MF_SUBCHAN_SEMAPHORE_ADDRESS_HIGH:      /* SEMAPHORE_ADDRESS_HIGH */
        if (data & 0xffffff00u)
            return sem_error(g, ch, SEMERR_TOO_LARGE, data, "SEMAPHORE_ADDRESS_HIGH over 40 bits");
        ch->sem_addr = (ch->sem_addr & 0xffffffffu) | (u64)data << 32;
        return SG_OK;
    case NV50_M2MF_SUBCHAN_SEMAPHORE_ADDRESS_LOW:      /* SEMAPHORE_ADDRESS_LOW */
        if (data & 3)
            return sem_error(g, ch, SEMERR_UNALIGNED, data, "SEMAPHORE_ADDRESS_LOW not 4-byte aligned");
        ch->sem_addr = (ch->sem_addr & ~(u64)0xffffffffu) | data;
        return SG_OK;
    case NV50_M2MF_SUBCHAN_SEMAPHORE_SEQUENCE:      /* SEMAPHORE_SEQUENCE */
        ch->sem_seq = data;
        return SG_OK;
    case NV50_M2MF_SUBCHAN_SEMAPHORE_TRIGGER: {    /* SEMAPHORE_TRIGGER */
        /* puller.rst: "bits 0-2: operation", op = param & 7; rnndb names
         * ACTION 3:0. The .rst pseudocode tests "param == 2" for the
         * release and stores "param" as the value although its prose says
         * semaphore_sequence; the model uses op and semaphore_sequence.
         * NVIDIA's class header settles it: nouveau
         * include/nvhw/class/cl826f.h SEMAPHORED_OPERATION 2:0 (ACQUIRE 1,
         * RELEASE 2, ACQ_GEQ 4), payload in SEMAPHOREC (= SEQUENCE). */
        u32 op = data & 7;
        if (op == 2) {
            u8 b[16];
            u64 t = sg_ptimer(g);
            sg_wr32le(b, ch->sem_seq);
            sg_wr32le(b + 4, 0);
            sg_wr32le(b + 8, (u32)t);
            sg_wr32le(b + 12, (u32)(t >> 32));
            if (sem_write(g, ch, ch->sem_addr, b, 16))
                return sem_error(g, ch, SEMERR_MEM_FAULT, (u32)ch->sem_addr, "semaphore release faulted");
            return SG_OK;
        }
        if (op == 1 || op == 4)
            return acquire_start(g, ch, ch->sem_addr, ch->sem_seq, op == 4, 1);
        /* puller.rst: "invalid combination - results in hang" */
        sg_error(g, SIMGPU_ERR_SEMAPHORE, ch->id, data, 0,
                 "SEMAPHORE_TRIGGER with an invalid operation (hangs real hardware)");
        return SG_FAIL;
    }
    case NV50_M2MF_SUBCHAN_NOTIFY_INTR:      /* NOTIFY_INTR */
        g->fifo_intr |= NV_PFIFO_INTR_NOTIFY;
        return SG_OK;
    case NV50_M2MF_SUBCHAN_WRCACHE_FLUSH:      /* WRCACHE_FLUSH: no write caches in the model */
    case NV50_M2MF_SUBCHAN_YIELD:      /* YIELD: the model schedules round-robin anyway */
        return SG_OK;
    case NV50_M2MF_SUBCHAN_REF_CNT:      /* REF_CNT */
        ch->ref = data;
        return SG_OK;
    case NV50_M2MF_SUBCHAN_DMA_SEMAPHORE:      /* DMA_SEMAPHORE: RAMHT lookup, "G80 doesn't bother with verification" */
        if (ramht_lookup(g, ch, data, &eng, &addr)) {
            ch->hash_failed = 1;
            return cache_error(g, ch, SIMGPU_ERR_RAMHT_MISS, mthd, data, "DMA_SEMAPHORE handle not in RAMHT");
        }
        sg_dmaobj_read(g, ch->inst, ch->inst_tgt, addr, &ch->sem);
        sg_dmaobj_check_class(g, &ch->sem, "semaphore DMA object class is not 0x2/0x3/0x3d");
        return SG_OK;
    case NV50_M2MF_SUBCHAN_SEMAPHORE_OFFSET:      /* SEMAPHORE_OFFSET */
        if (data & 3)
            return sem_error(g, ch, SEMERR_UNALIGNED, data, "SEMAPHORE_OFFSET not 4-byte aligned");
        if (data & 0xffff0000u)
            return sem_error(g, ch, SEMERR_TOO_LARGE, data, "SEMAPHORE_OFFSET over 16 bits");
        ch->sem_off = data;
        ch->sem_off_valid = 1;
        return SG_OK;
    case NV50_M2MF_SUBCHAN_SEMAPHORE_ACQUIRE:      /* SEMAPHORE_ACQUIRE */
        if (!ch->sem_off_valid)
            return sem_error(g, ch, SEMERR_STATE, data, "SEMAPHORE_ACQUIRE without SEMAPHORE_OFFSET");
        return acquire_start(g, ch, ch->sem_off, data, 0, 0);
    case NV50_M2MF_SUBCHAN_SEMAPHORE_RELEASE: {    /* SEMAPHORE_RELEASE */
        u8 b[4];
        if (!ch->sem_off_valid)
            return sem_error(g, ch, SEMERR_STATE, data, "SEMAPHORE_RELEASE without SEMAPHORE_OFFSET");
        sg_wr32le(b, data);
        if (sem_write(g, ch, ch->sem_off, b, 4))
            return sem_error(g, ch, SEMERR_MEM_FAULT, ch->sem_off, "semaphore release faulted");
        return SG_OK;
    }
    }
    return SG_OK;
}

/* Deliver one method from the command stream (puller.rst "Engine objects"
 * pseudocode, NV4:GF100 branch). Returns SG_OK, SG_STALL (not consumed) or
 * SG_FAIL (consumed, error raised). */
static int deliver(struct simgpu *g, struct sg_chan *ch, u32 subc, u32 mthd, u32 data)
{
    u32 eng, addr;
    int r;

    if (mthd == NV50_M2MF_SUBCHAN_OBJECT) {
        if (ramht_lookup(g, ch, data, &eng, &addr)) {
            method_event(g, ch, subc, mthd, data);
            ch->hash_failed = 1;
            return cache_error(g, ch, SIMGPU_ERR_RAMHT_MISS, mthd, data, "OBJECT handle not in RAMHT");
        }
        if (eng == ENG_PGRAPH && !sg_gr_ready(g, ch))
            return SG_STALL;
        method_event(g, ch, subc, mthd, data);
        if (eng == ENG_SOFTWARE)
            return cache_error(g, ch, SIMGPU_ERR_EMPTY_SUBCHANNEL, mthd, data,
                               "OBJECT binds an object of the SOFTWARE engine (CACHE_ERROR)");
        ch->engines[subc] = eng;
        ch->last_engine = eng;
        if (eng == ENG_PGRAPH)
            return sg_gr_bind(g, ch, subc, addr);
        sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, subc, eng, "object of an engine other than PGRAPH bound");
        return SG_OK;
    }
    if (mthd < 0x100)
        return puller_method(g, ch, subc, mthd, data);

    eng = ch->engines[subc];
    if (eng == ENG_PGRAPH && !sg_gr_ready(g, ch))
        return SG_STALL;
    method_event(g, ch, subc, mthd, data);
    if (mthd >= 0x180 && mthd < 0x200) {
        /* "these methods are expected to take object handles as parameters
         * and will be looked up in RAMHT by the puller before forwarding" */
        u32 e2;
        if (ramht_lookup(g, ch, data, &e2, &addr)) {
            ch->hash_failed = 1;
            return cache_error(g, ch, SIMGPU_ERR_RAMHT_MISS, mthd, data, "object handle not in RAMHT");
        }
        data = addr;
    }
    if (eng == ENG_SOFTWARE)
        return cache_error(g, ch, SIMGPU_ERR_EMPTY_SUBCHANNEL, mthd, subc,
                           "method to a subchannel with no engine object bound (CACHE_ERROR)");
    ch->last_engine = eng;
    if (eng != ENG_PGRAPH)
        return SG_OK;   /* recorded only */
    r = sg_gr_method(g, ch, subc, mthd, data);
    return r;
}

/* ------------------------------------------------------------ pusher */

static int pb_read(struct simgpu *g, struct sg_chan *ch, u64 addr, void *buf, u32 len)
{
    /* dma-pusher.rst: pushbuffer and IB go through dma_pushbuffer;
     * g80-vm.rst DMA slot 5/8/0 "FIFO pushbuf read". */
    struct sg_vmctx c = vmctx(ch, NV_G80_VM_ENGINE_PFIFO, NV_G80_VM_CLIENT_PFIFO_READ, 0);
    return sg_dma_read(g, &c, &ch->pushbuf, addr, buf, len);
}

static void advance_get(struct sg_chan *ch)
{
    ch->dma_get += 4;
    if (!ch->nonmain) {
        ch->dma_mget = ch->dma_get;
        ch->mget_valid = 1;
    }
}

/* Run channel ch for at most maxw command-stream steps, following the
 * dma-pusher.rst "pusher pseudocode - pre-GF100". Returns the number of
 * steps that made progress; *methods counts delivered methods. */
static u32 chan_run(struct simgpu *g, struct sg_chan *ch, u32 maxw, u32 *methods)
{
    u32 n = 0;
    while (n < maxw) {
        if (ch->halt)
            break;
        if (ch->acq_active && !acquire_retry(g, ch))
            break;
        if (ch->dma_get != ch->dma_put) {
            u8 b[4];
            u32 word;
            if (!ch->ib_enable && ch->dma_get >= ch->dma_limit) {
                pusher_error(g, ch, PBERR_MEM_FAULT, 0, "DMA_GET reached DMA_LIMIT (DMA mode)");
                break;
            }
            if (pb_read(g, ch, ch->dma_get, b, 4)) {
                pusher_error(g, ch, PBERR_MEM_FAULT, 0, "pushbuffer read faulted (MEM_FAULT)");
                break;
            }
            word = sg_rd32le(b);
            if (ch->lenp) {
                /* second word of a long non-increasing command */
                ch->lenp = 0;
                ch->mcnt = word & 0xffffff;
                advance_get(ch);
                n++;
                continue;
            }
            if (ch->mcnt) {
                u32 m = ch->mthd << 2;
                ch->data_shadow = word;
                if (!puller_knows(m)) {
                    advance_get(ch);
                    pusher_error(g, ch, PBERR_INVALID_MTHD, m, "method 0..0xfc the puller does not know (INVALID_MTHD)");
                    break;
                }
                if (!ch->sli_enable || ch->sli_active) {
                    int r = deliver(g, ch, ch->subc, m, word);
                    if (r == SG_STALL)
                        break;
                    (*methods)++;
                    sg_advance_method(g);
                }
                if (!ch->ni)
                    ch->mthd = (ch->mthd + 1) & 0x7ff;
                ch->mcnt--;
                ch->dcount++;
                advance_get(ch);
                n++;
                continue;
            }
            /* first word of a new command */
            ch->rsvd_shadow = word;
            advance_get(ch);
            n++;
            if ((word & 0xe0000003u) == 0x20000000u && !ch->ib_enable) {
                ch->dma_get = word & 0x1fffffffu;               /* old jump */
            } else if ((word & 3) == 1 && !ch->ib_enable) {
                ch->dma_get = word & 0xfffffffcu;               /* jump */
            } else if ((word & 3) == 2 && !ch->ib_enable) {
                if (ch->subr_active) {
                    pusher_error(g, ch, PBERR_CALL_SUBR_ACTIVE, word, "call while a subroutine is active");
                    break;
                }
                ch->subr_return = ch->dma_get;
                ch->subr_active = 1;
                ch->dma_get = word & 0xfffffffcu;
            } else if (word == 0x00020000u && !ch->ib_enable) {
                if (!ch->subr_active) {
                    pusher_error(g, ch, PBERR_RET_SUBR_INACTIVE, word, "return without a subroutine");
                    break;
                }
                ch->dma_get = ch->subr_return;
                ch->subr_active = 0;
            } else if ((word & 0xe0030003u) == 0) {             /* increasing */
                ch->mthd = (word >> 2) & 0x7ff;
                ch->subc = (word >> 13) & 7;
                ch->mcnt = (word >> 18) & 0x7ff;
                ch->ni = 0;
                ch->dcount = 0;
            } else if ((word & 0xe0030003u) == 0x40000000u) {   /* non-increasing */
                ch->mthd = (word >> 2) & 0x7ff;
                ch->subc = (word >> 13) & 7;
                ch->mcnt = (word >> 18) & 0x7ff;
                ch->ni = 1;
                ch->dcount = 0;
            } else if ((word & 0xffff0003u) == 0x00030000u && ch->ib_enable) {
                ch->mthd = (word >> 2) & 0x7ff;                 /* long non-increasing */
                ch->subc = (word >> 13) & 7;
                ch->lenp = 1;
                ch->ni = 1;
                ch->dcount = 0;
            } else if ((word & 0xffff0003u) == 0x00010000u && ch->sli_enable) {
                ch->sli_active = (ch->sli_mask & ((word >> 4) & 0xfff)) != 0;
            } else {
                pusher_error(g, ch, PBERR_INVALID_CMD, word, "invalid pushbuffer command word (INVALID_CMD)");
                break;
            }
        } else if (ch->ib_enable && ch->ib_get != ch->ib_put) {
            u8 b[8];
            u64 e;
            u32 len;
            if (pb_read(g, ch, ch->ib_addr + (u64)ch->ib_get * 8, b, 8)) {
                /* dma-pusher.rst pseudocode: ib_get is incremented only
                 * after both words were read; a fault leaves it. */
                pusher_error(g, ch, PBERR_MEM_FAULT, 0, "IB entry read faulted (MEM_FAULT)");
                break;
            }
            e = sg_rd32le(b) | (u64)sg_rd32le(b + 4) << 32;
            ch->ib_get = (ch->ib_get + 1) & ((1u << ch->ib_order) - 1);
            n++;
            /* rnndb IB_ENTRY (G80:GF100): ADDRESS 39:2, UNK40, NON_MAIN 41,
             * SIZE 63:42. dma-pusher.rst prose instead has SIZE in word-1
             * bits 10-30 and NO_PREFETCH at bit 63, while its pseudocode
             * uses 22 bits from 42 like rnndb. The model follows rnndb. */
            len = (u32)((e & NV_IB_ENTRY_SIZE__MASK) >> NV_IB_ENTRY_SIZE__SHIFT);
            if (e & 3)
                sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, ch->id, (u32)e, (u32)(e >> 32),
                        "IB entry bits 0-1 set (dma-pusher.rst: unused, should be 0)");
            if (e & NV_IB_ENTRY_UNK40)
                sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, ch->id, (u32)e, (u32)(e >> 32),
                        "IB entry bit 40 set (unknown in rnndb and dma-pusher.rst)");
            if (e >> 63)
                sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, ch->id, (u32)e, (u32)(e >> 32),
                        "IB entry bit 63 set: SIZE bit per rnndb G80:GF100 (model), NO_PREFETCH per dma-pusher.rst prose");
            if (!len) {
                pusher_error(g, ch, PBERR_IB_EMPTY, (u32)(e >> 32), "zero-length IB entry (IB_EMPTY)");
                break;
            }
            ch->dma_get = e & NV_IB_ENTRY_ADDRESS__MASK;
            ch->dma_put = ch->dma_get + (u64)len * 4;
            ch->nonmain = !!(e & NV_IB_ENTRY_NON_MAIN);
            if (!ch->nonmain) {
                ch->dma_mget = ch->dma_get;
                ch->mget_valid = 1;
            }
        } else {
            break;
        }
    }
    return n;
}

static int chan_runnable(const struct sg_chan *ch)
{
    return ch->loaded && (ch->table & NV_PFIFO_CHAN_TABLE_ENABLE) && !ch->halt;
}

/* Scheduler: round-robin over the playlist. PFIFO only switches and runs
 * channels with CACHES.REASSIGN, CACHE1.PUSH0.ACCESS and
 * CACHE1.PULL0.ACCESS set (the model's reading of those names; nouveau
 * sets all three in nv50.c:nv50_fifo_init). */
u32 sg_fifo_run(struct simgpu *g, u32 budget)
{
    u32 methods = 0, units = 0, k;
    u32 chan_units[SG_NCHAN];
    /* A pushbuffer can make progress without delivering methods (jumps,
     * SLI-masked data, empty headers). Each call is bounded in work units
     * too; hitting the bound means a runaway command stream, which rule 7
     * wants loud: an ERROR, and the channel that did most of the work is
     * halted until it is reloaded through the channel table. */
    u64 unit_cap = (u64)budget * 4 + 4096;
    int progress = 1;
    if (!(g->pmc_enable & NV_PMC_ENABLE_PFIFO) ||
        !(g->regs[NV_PFIFO_CACHES >> 2] & NV_PFIFO_CACHES_REASSIGN) ||
        !(g->regs[NV_PFIFO_CACHE1_PUSH0 >> 2] & NV_PFIFO_CACHE1_PUSH0_ACCESS) ||
        !(g->regs[NV_PFIFO_CACHE1_PULL0 >> 2] & NV_PFIFO_CACHE1_PULL0_ACCESS))
        return 0;
    g->in_run = 1;
    memset(chan_units, 0, sizeof(chan_units));
    while (progress && methods < budget && g->playlist_n) {
        if (units >= unit_cap) {
            u32 worst = 0;
            for (k = 1; k < SG_NCHAN; k++)
                if (chan_units[k] > chan_units[worst])
                    worst = k;
            g->chan[worst].halt |= SG_HALT_RUNAWAY;
            sg_error(g, SIMGPU_ERR_RUNAWAY, worst, units, methods,
                     "PFIFO kept making progress without going idle (runaway command stream); channel halted");
            break;
        }
        progress = 0;
        for (k = 0; k < g->playlist_n && methods < budget; k++) {
            struct sg_chan *ch = &g->chan[g->playlist[(g->rr + k) % g->playlist_n]];
            u32 n, quota = budget - methods;
            if (!chan_runnable(ch) || !chan_has_work(ch))
                continue;
            if (quota > 256) quota = 256;
            n = chan_run(g, ch, quota, &methods);
            if (n) {
                progress = 1;
                units += n;
                chan_units[ch->id] += n;
            }
            /* CACHE1 names the channel PFIFO worked on last, including
             * one that failed before making progress */
            if (n || ch->halt) {
                g->cur_chid = ch->id;
                g->cur_valid = 1;
            }
        }
        g->rr = g->playlist_n ? (g->rr + 1) % g->playlist_n : 0;
    }
    g->in_run = 0;
    return methods ? methods : (units ? 1 : 0);
}

int sg_fifo_line(const struct simgpu *g)
{
    return (g->fifo_intr & g->fifo_intr_en) != 0;
}

/* ------------------------------------------------------------ registers */

static void intr_ack(struct simgpu *g, u32 v)
{
    u32 i;
    g->fifo_intr &= ~v;
    /* Acknowledging an error lets the halted channels go on. The model
     * drops the rest of the failing pushbuffer segment (pusher errors) or
     * the failing method (puller errors). */
    for (i = 0; i < SG_NCHAN; i++) {
        struct sg_chan *ch = &g->chan[i];
        if ((v & NV_PFIFO_INTR_DMA_PUSHER) && (ch->halt & SG_HALT_PUSHER)) {
            ch->halt &= ~SG_HALT_PUSHER;
            ch->push_err = 0;
            ch->dma_get = ch->dma_put;
            ch->mcnt = 0;
            ch->lenp = 0;
        }
        if ((v & NV_PFIFO_INTR_CACHE_ERROR) && (ch->halt & SG_HALT_CACHE)) {
            ch->halt &= ~SG_HALT_CACHE;
            ch->hash_failed = 0;
        }
        if ((v & NV_PFIFO_INTR_SEMAPHORE) && (ch->halt & SG_HALT_SEM)) {
            ch->halt &= ~SG_HALT_SEM;
            ch->sem_err = 0;
        }
    }
}

u32 sg_fifo_rd(struct simgpu *g, u32 off)
{
    struct sg_chan *ch = g->cur_valid ? &g->chan[g->cur_chid] : NULL;
    if (off >= NV_PFIFO_CHAN_TABLE(0) && off < NV_PFIFO_CHAN_TABLE(SG_NCHAN)) {
        struct sg_chan *c = &g->chan[(off - NV_PFIFO_CHAN_TABLE(0)) / 4];
        return c->table | (chan_has_work(c) ? NV_PFIFO_CHAN_TABLE_PENDING : 0);
    }
    switch (off) {
    case NV_PFIFO_INTR:
        return g->fifo_intr;
    case NV_PFIFO_INTR_EN:
        return g->fifo_intr_en;
    case NV_PFIFO_CACHE1_PLAYLIST_LEN:
        return g->regs[off >> 2] & NV_PFIFO_CACHE1_PLAYLIST_LEN_LEN__MASK;
    }
    if (ch) {
        /* CACHE1 shows the channel PFIFO ran last */
        switch (off) {
        case NV_PFIFO_CACHE1_PUSH1:
            return ch->id | NV_PFIFO_CACHE1_PUSH1_MODE_DMA;
        case NV_PFIFO_CACHE1_DMA_PUT: return (u32)ch->dma_put;
        case NV_PFIFO_CACHE1_DMA_GET: return (u32)ch->dma_get;
        case NV_PFIFO_CACHE1_DMA_PUT_HIGH: return (u32)(ch->dma_put >> 32);
        case NV_PFIFO_CACHE1_DMA_GET_HIGH: return (u32)(ch->dma_get >> 32);
        case NV_PFIFO_CACHE1_REF: return ch->ref;
        case NV_PFIFO_CACHE1_IB_PUT: return ch->ib_put;
        case NV_PFIFO_CACHE1_IB_GET: return ch->ib_get;
        case NV_PFIFO_CACHE1_DMA_STATE: return dma_state_word(ch);
        case NV_PFIFO_CACHE1_METHOD_COUNT: return ch->mcnt;
        case NV_PFIFO_CACHE1_DMA_INSTANCE: return ch->pushbuf.sel;
        case NV_PFIFO_CACHE1_IB_ADDRESS_LOW: return (u32)ch->ib_addr;
        case NV_PFIFO_CACHE1_IB_CONFIG:
            return (u32)(ch->ib_addr >> 32) | ch->ib_order << NV_PFIFO_CACHE1_IB_CONFIG_ORDER__SHIFT;
        case NV_PFIFO_CACHE1_CHAN_INST: return (u32)(ch->inst >> 12) | ch->inst_tgt << 28;
        case NV_PFIFO_CACHE1_PULL1: return pull1_word(ch);
        case NV_PFIFO_CACHE1_SEMAPHORE: return semaphore_word(ch);
        case NV_PFIFO_CACHE1_SEMAPHORE_ADDRESS_HIGH: return (u32)(ch->sem_addr >> 32);
        case NV_PFIFO_CACHE1_SEMAPHORE_ADDRESS_LOW: return (u32)ch->sem_addr;
        case NV_PFIFO_CACHE1_SEMAPHORE_SEQUENCE: return ch->sem_seq;
        case NV_PFIFO_CACHE1_ACQUIRE_VALUE: return ch->acq_value;
        case NV_PFIFO_CACHE1_ENGINE: return engine_word(ch);
        case NV_PFIFO_CACHE1_DMA_RSVD_SHADOW: return ch->rsvd_shadow;
        case NV_PFIFO_CACHE1_DMA_DATA_SHADOW: return ch->data_shadow;
        case NV_PFIFO_CACHE1_DMA_DCOUNT_SHADOW: return ch->dcount;
        case NV_PFIFO_CACHE1_DMA_FETCH:
            return (g->regs[off >> 2] & ~NV_PFIFO_CACHE1_DMA_FETCH_IB_ENABLE) |
                   (ch->ib_enable ? NV_PFIFO_CACHE1_DMA_FETCH_IB_ENABLE : 0);
        case NV_PFIFO_CACHE1_DMA_LIMIT: return (u32)ch->dma_limit;
        case NV_PFIFO_CACHE1_SUBROUTINE: return (u32)ch->subr_return;
        case NV_PFIFO_CACHE1_DMA_MGET: return (u32)ch->dma_mget;
        case NV_PFIFO_CACHE1_DMA_MGET_HIGH:
            return ((u32)(ch->dma_mget >> 32) & 0xff) | (ch->mget_valid ? NV_PFIFO_CACHE1_DMA_MGET_HIGH_VALID : 0);
        case NV_PFIFO_CACHE1_PULL0:
            return (g->regs[off >> 2] & NV_PFIFO_CACHE1_PULL0_ACCESS) |
                   (ch->hash_failed ? NV_PFIFO_CACHE1_PULL0_HASH_FAILED : 0) |
                   (ch->acq_active ? NV_PFIFO_CACHE1_PULL0_ACQUIRE_BUSY : 0) |
                   ch->sem_err << 20;
        }
    }
    return g->regs[off >> 2];
}

/* Writes to the CACHE1 registers that hold the current channel's state
 * (the same set sg_fifo_rd mirrors, plus DMA_FETCH, DMA_LIMIT, SUBROUTINE
 * and DMA_MGET) change that channel's state; rnndb names each field. A
 * driver's error recovery depends on this (e.g. nouveau's DMA_PUSHER
 * handler writes DMA_GET or IB_GET, METHOD_COUNT and DMA_STATE before the
 * ack, nvkm/engine/fifo/nv04.c). Returns 0 if off is not one of them. */
static int cache1_chan_write(struct simgpu *g, struct sg_chan *ch, u32 off, u32 v)
{
    u32 i;
    switch (off) {
    case NV_PFIFO_CACHE1_DMA_PUT: ch->dma_put = (ch->dma_put & ~(u64)0xffffffffu) | v; return 1;
    case NV_PFIFO_CACHE1_DMA_GET: ch->dma_get = (ch->dma_get & ~(u64)0xffffffffu) | v; return 1;
    case NV_PFIFO_CACHE1_DMA_PUT_HIGH: ch->dma_put = (ch->dma_put & 0xffffffffu) | (u64)(v & 0xff) << 32; return 1;
    case NV_PFIFO_CACHE1_DMA_GET_HIGH: ch->dma_get = (ch->dma_get & 0xffffffffu) | (u64)(v & 0xff) << 32; return 1;
    case NV_PFIFO_CACHE1_DMA_MGET: ch->dma_mget = (ch->dma_mget & ~(u64)0xffffffffu) | v; return 1;
    case NV_PFIFO_CACHE1_DMA_MGET_HIGH:
        ch->dma_mget = (ch->dma_mget & 0xffffffffu) | (u64)(v & NV_PFIFO_CACHE1_DMA_MGET_HIGH_ADDR_HIGH__MASK) << 32;
        ch->mget_valid = !!(v & NV_PFIFO_CACHE1_DMA_MGET_HIGH_VALID);
        return 1;
    case NV_PFIFO_CACHE1_REF: ch->ref = v; return 1;
    case NV_PFIFO_CACHE1_IB_PUT:
    case NV_PFIFO_CACHE1_IB_GET:
        if (v >= (1u << ch->ib_order))
            sg_error(g, SIMGPU_ERR_CHAN_SETUP, ch->id, off, v, "CACHE1 IB_GET/IB_PUT written beyond the IB ring");
        v &= (1u << ch->ib_order) - 1;
        if (off == NV_PFIFO_CACHE1_IB_PUT) ch->ib_put = v;
        else ch->ib_get = v;
        return 1;
    case NV_PFIFO_CACHE1_DMA_STATE:
        ch->ni = !!(v & NV_PFIFO_CACHE1_DMA_STATE_NONINC);
        ch->mthd = (v & NV_PFIFO_CACHE1_DMA_STATE_METHOD__MASK) >> 2;
        ch->subc = (v & NV_PFIFO_CACHE1_DMA_STATE_SUBCHANNEL__MASK) >> NV_PFIFO_CACHE1_DMA_STATE_SUBCHANNEL__SHIFT;
        ch->lenp = !!(v & NV_PFIFO_CACHE1_DMA_STATE_LARGE_NONINCR_LEN_PENDING);
        ch->subr_active = !!(v & NV_PFIFO_CACHE1_DMA_STATE_SUBROUTINE_ACTIVE);
        ch->nonmain = !!(v & NV_PFIFO_CACHE1_DMA_STATE_NON_MAIN);
        ch->push_err = v >> 29;
        return 1;
    case NV_PFIFO_CACHE1_METHOD_COUNT: ch->mcnt = v & 0xffffff; return 1;
    case NV_PFIFO_CACHE1_DMA_FETCH: ch->ib_enable = !!(v & NV_PFIFO_CACHE1_DMA_FETCH_IB_ENABLE); return 1;
    case NV_PFIFO_CACHE1_DMA_LIMIT: ch->dma_limit = v; return 1;
    case NV_PFIFO_CACHE1_SUBROUTINE: ch->subr_return = v & NV_PFIFO_CACHE1_SUBROUTINE_RETURN__MASK; return 1;
    case NV_PFIFO_CACHE1_DMA_INSTANCE:
        sg_dmaobj_read(g, ch->inst, ch->inst_tgt, v & 0xffff, &ch->pushbuf);
        return 1;
    case NV_PFIFO_CACHE1_IB_ADDRESS_LOW: ch->ib_addr = (ch->ib_addr & ~(u64)0xffffffffu) | v; return 1;
    case NV_PFIFO_CACHE1_IB_CONFIG:
        ch->ib_addr = (ch->ib_addr & 0xffffffffu) |
                      (u64)(v & NV_PFIFO_CACHE1_IB_CONFIG_ADDRESS_HIGH__MASK) << 32;
        ch->ib_order = (v & NV_PFIFO_CACHE1_IB_CONFIG_ORDER__MASK) >> NV_PFIFO_CACHE1_IB_CONFIG_ORDER__SHIFT;
        if (ch->ib_order > 30) {
            sg_error(g, SIMGPU_ERR_CHAN_SETUP, ch->id, v, 0, "CACHE1 IB_CONFIG.ORDER out of range");
            ch->ib_order = 30;
        }
        return 1;
    case NV_PFIFO_CACHE1_CHAN_INST:
        ch->inst = sg_desc_addr(v);
        ch->inst_tgt = sg_desc_tgt(v);
        return 1;
    case NV_PFIFO_CACHE1_PULL1:
        ch->last_engine = v & NV_PFIFO_CACHE1_PULL1_ENGINE__MASK;
        ch->acq_active = !!(v & NV_PFIFO_CACHE1_PULL1_ACQUIRE_ACTIVE);
        ch->acq_source = !!(v & NV_PFIFO_CACHE1_PULL1_ACQUIRE_SOURCE__MASK);
        ch->acq_mode = !!(v & NV_PFIFO_CACHE1_PULL1_ACQUIRE_MODE__MASK);
        return 1;
    case NV_PFIFO_CACHE1_SEMAPHORE:
        ch->sem_off = (v & NV_PFIFO_CACHE1_SEMAPHORE_OFFSET__MASK) << 2;
        ch->sem_off_valid = !!(v & NV_PFIFO_CACHE1_SEMAPHORE_OFFSET_VALID);
        sg_dmaobj_read(g, ch->inst, ch->inst_tgt, v >> NV_PFIFO_CACHE1_SEMAPHORE_DMA_INST__SHIFT, &ch->sem);
        return 1;
    case NV_PFIFO_CACHE1_SEMAPHORE_ADDRESS_HIGH: ch->sem_addr = (ch->sem_addr & 0xffffffffu) | (u64)(v & 0xff) << 32; return 1;
    case NV_PFIFO_CACHE1_SEMAPHORE_ADDRESS_LOW: ch->sem_addr = (ch->sem_addr & ~(u64)0xffffffffu) | v; return 1;
    case NV_PFIFO_CACHE1_SEMAPHORE_SEQUENCE: ch->sem_seq = v; return 1;
    case NV_PFIFO_CACHE1_ACQUIRE_VALUE: ch->acq_value = v; return 1;
    case NV_PFIFO_CACHE1_ENGINE:
        for (i = 0; i < SG_NSUBC; i++)
            ch->engines[i] = (v >> (4 * i)) & 0xf;
        return 1;
    case NV_PFIFO_CACHE1_DMA_RSVD_SHADOW: ch->rsvd_shadow = v; return 1;
    case NV_PFIFO_CACHE1_DMA_DATA_SHADOW: ch->data_shadow = v; return 1;
    case NV_PFIFO_CACHE1_DMA_DCOUNT_SHADOW: ch->dcount = v; return 1;
    }
    return 0;
}

void sg_fifo_wr(struct simgpu *g, u32 off, u32 v)
{
    if (off >= NV_PFIFO_CHAN_TABLE(0) && off < NV_PFIFO_CHAN_TABLE(SG_NCHAN)) {
        chan_table_write(g, (off - NV_PFIFO_CHAN_TABLE(0)) / 4, v);
        return;
    }
    switch (off) {
    case NV_PFIFO_INTR:
        intr_ack(g, v);
        return;
    case NV_PFIFO_INTR_EN:
        g->fifo_intr_en = v;
        return;
    case NV_PFIFO_CACHE1_PLAYLIST_LEN:
        g->regs[off >> 2] = v;
        playlist_commit(g, v);
        return;
    case NV_PFIFO_CACHE1_KICK_CHANNEL:
        /* nouveau writes the channel descriptor and waits until the
         * register no longer reads 0xffffffff ("Tell engines to save out
         * contexts"): model follows nouveau here:
         * nvkm/engine/fifo/g84.c:g84_ectx_bind, no independent source. The
         * model unloads PGRAPH's context of that channel at once. */
        g->regs[off >> 2] = v;
        sg_gr_kick(g, v);
        return;
    case NV_PFIFO_CACHE1_PUSH0:
    case NV_PFIFO_CACHE1_PULL0:     /* ACCESS; the status fields are per channel */
    case NV_PFIFO_CACHE1_DMA_PUSH:  /* ACCESS; stored only */
    case NV_PFIFO_CACHE1_PLAYLIST:
        g->regs[off >> 2] = v;
        return;
    case NV_PFIFO_CACHE1_PUSH1:
        /* CHID selects the channel CACHE1 shows */
        if ((v & NV_PFIFO_CACHE1_PUSH1_CHID__MASK) == 0 || (v & NV_PFIFO_CACHE1_PUSH1_MODE__MASK) == 0)
            sg_warn(g, SIMGPU_ERR_UNMODELLED, off, v, 0, "CACHE1.PUSH1 names channel 0 / PIO mode: not modelled");
        g->cur_chid = v & NV_PFIFO_CACHE1_PUSH1_CHID__MASK;
        g->cur_valid = 1;
        return;
    }
    if (off >= NV_PFIFO_CACHE1 && off < NV_PFIFO + 0x2000) {
        if (g->cur_valid && cache1_chan_write(g, &g->chan[g->cur_chid], off, v))
            return;
        sg_warn(g, SIMGPU_ERR_UNMODELLED, off, v, g->cur_valid ? g->cur_chid : ~0u,
                g->cur_valid ? "CACHE1 register write the model gives no effect (stored only)"
                             : "CACHE1 channel-state write before any channel ran (stored only)");
    }
    g->regs[off >> 2] = v;
}

/* ------------------------------------------------------------ USER area */

/* dma-pusher.rst "Channel control area": G80 channels 1-126 at 0xc00000 +
 * 0x2000 * chid; DMA_PUT only writable when not in IB mode; reads of the
 * low part latch the high part into a read shadow. */
u32 sg_user_rd(struct simgpu *g, u32 off)
{
    u32 id = (off - NV_USER_DMA(0)) / NV_USER_DMA__ESIZE, r = (off & (NV_USER_DMA__ESIZE - 1)) + NV_USER_DMA(0);
    struct sg_chan *ch = &g->chan[id];
    if (id == 0 || id == SG_NCHAN - 1) {
        sg_error(g, SIMGPU_ERR_CHAN_USER, id, r, 0, "USER area of channel 0 or 127 (no DMA channel)");
        return 0;
    }
    switch (r) {
    case NV_USER_DMA_DMA_PUT(0): ch->put_high_rs = (u32)(ch->dma_put >> 32) & 0xff; return (u32)ch->dma_put;
    case NV_USER_DMA_DMA_GET(0): ch->get_high_rs = (u32)(ch->dma_get >> 32) & 0xff; return (u32)ch->dma_get;
    case NV_USER_DMA_REF(0): return ch->ref;
    case NV_USER_DMA_DMA_PUT_HIGH(0): return ch->put_high_rs;
    case NV_USER_DMA_DMA_CGET(0): return (u32)(ch->subr_active ? ch->subr_return : ch->dma_get);
    case NV_USER_DMA_DMA_MGET(0): ch->mget_high_rs = ((u32)(ch->dma_mget >> 32) & 0xff) | (ch->mget_valid ? 0x80000000u : 0);
               return (u32)ch->dma_mget;
    case NV_USER_DMA_DMA_MGET_HIGH(0): return ch->mget_high_rs;
    case NV_USER_DMA_DMA_GET_HIGH(0): return ch->get_high_rs;
    case NV_USER_DMA_IB_GET(0): return ch->ib_get;
    case NV_USER_DMA_IB_PUT(0): return ch->ib_put;
    }
    if (g->strict)
        sg_error(g, SIMGPU_ERR_MMIO_UNMODELLED, off, 0, 0, "read of an unknown USER area offset");
    return 0;
}

void sg_user_wr(struct simgpu *g, u32 off, u32 v)
{
    u32 id = (off - NV_USER_DMA(0)) / NV_USER_DMA__ESIZE, r = (off & (NV_USER_DMA__ESIZE - 1)) + NV_USER_DMA(0);
    struct sg_chan *ch = &g->chan[id];
    if (id == 0 || id == SG_NCHAN - 1) {
        sg_error(g, SIMGPU_ERR_CHAN_USER, id, r, v, "USER area of channel 0 or 127 (no DMA channel)");
        return;
    }
    switch (r) {
    case NV_USER_DMA_IB_PUT(0):
        if (ch->loaded && !ch->ib_enable) {
            sg_error(g, SIMGPU_ERR_CHAN_USER, id, v, 0, "IB_PUT written on a channel not in IB mode");
            return;
        }
        if (ch->loaded && v >= (1u << ch->ib_order)) {
            sg_error(g, SIMGPU_ERR_CHAN_USER, id, v, ch->ib_order, "IB_PUT beyond the IB ring");
            return;
        }
        ch->ib_put = v;
        ch->user_put = 1;
        return;
    case NV_USER_DMA_DMA_PUT(0):
        if (ch->loaded && ch->ib_enable) {
            sg_error(g, SIMGPU_ERR_MMIO_READONLY, off, v, 0, "DMA_PUT written in IB mode (read-only there)");
            return;
        }
        ch->dma_put = (u64)ch->put_high_ws << 32 | v;
        ch->user_put = 1;
        return;
    case NV_USER_DMA_DMA_PUT_HIGH(0):
        if (ch->loaded && ch->ib_enable) {
            sg_error(g, SIMGPU_ERR_MMIO_READONLY, off, v, 0, "DMA_PUT_HIGH written in IB mode");
            return;
        }
        ch->put_high_ws = v & 0xff;
        return;
    case NV_USER_DMA_DMA_GET(0): case NV_USER_DMA_REF(0): case NV_USER_DMA_DMA_CGET(0): case NV_USER_DMA_DMA_MGET(0): case NV_USER_DMA_DMA_MGET_HIGH(0): case NV_USER_DMA_DMA_GET_HIGH(0): case NV_USER_DMA_IB_GET(0):
        sg_error(g, SIMGPU_ERR_MMIO_READONLY, off, v, 0, "write to a read-only USER register");
        return;
    }
    if (g->strict)
        sg_error(g, SIMGPU_ERR_MMIO_UNMODELLED, off, v, 0, "write to an unknown USER area offset");
}

/* ------------------------------------------------------------ reset */

void sg_fifo_free(struct simgpu *g)
{
    u32 i;
    for (i = 0; i < SG_NCHAN; i++) {
        free(g->chan[i].gr);
        g->chan[i].gr = NULL;
    }
}

void sg_fifo_reset(struct simgpu *g)
{
    u32 i;
    sg_fifo_free(g);
    memset(g->chan, 0, sizeof(g->chan));
    for (i = 0; i < SG_NCHAN; i++)
        g->chan[i].id = i;
    g->playlist_n = 0;
    g->rr = 0;
    g->cur_valid = 0;
    g->fifo_intr = 0;
    g->fifo_intr_en = 0;
    memset(&g->regs[0x2000 >> 2], 0, 0x2000);
    g->gr_cur = -1;
}
