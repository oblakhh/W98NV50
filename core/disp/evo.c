/* SPDX-License-Identifier: MIT */
/*
 * evo.c - the EVO core channel (disp.h): instance block and RAMHT, the
 * VRAM ctxdmas, the push buffer, notifier, UPDATE and GET_CAPABILITIES,
 * and the core method mirror dump.
 *
 * Ports: nvkm/engine/disp/nv50.c nv50_disp_core_init / nv50_disp_dmac_push
 * / nv50_disp_dmac_bind / nv50_disp_chan_intr / nv50_disp_chan_mthd with
 * g84.c's method lists; nvkm/core/ramht.c nvkm_ramht_insert/update;
 * nvkm/engine/dma/usernv50.c nv50_dmaobj_new/bind; dispnv50/disp.c
 * nv50_dmac_create/_wait/_wind/_kick/_free; dispnv50/core507d.c.
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Divergences (recorded in docs/history/plans/modeset-plan.md M3):
 *  - The push buffer is a 4 KiB VRAM BO (nouveau's default is coherent
 *    host memory, kms_vram_pushbuf selects VRAM): 0x610204 target bits 01
 *    instead of 11, and nv50_dmac_kick's 0x070000 flush before PUT.
 *  - The notifier ("disp->sync") is a 4 KiB VRAM BO of ours, its ctxdma
 *    covers that page; the VRAM ctxdma covers [0, VRAM size).
 */
#include "disp/disp.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_defs.h"

/* PDISPLAY registers nouveau uses by number (rnndb display/g80_pdisplay.xml
 * names them; not in the generated selection) */
#define NV50_PDISP_CHAN_CTRL(i)   (0x00610200u + (u32)(i) * 0x10u)
#define NV50_PDISP_CHAN_PUSH(i)   (0x00610204u + (u32)(i) * 0x10u)
#define NV50_PDISP_CHAN_UNK08(i)  (0x00610208u + (u32)(i) * 0x10u)
#define NV50_PDISP_CHAN_UNK0C(i)  (0x0061020cu + (u32)(i) * 0x10u)
#define NV50_PDISP_USER(i)        (0x00640000u + (u32)(i) * 0x1000u)   /* nv50_disp_chan_user */
#define NV50_EVO_PUT              0x0000      /* cl507c.h NV507C_PUT, PTR 11:2 */
#define NV50_EVO_GET              0x0004

/* ---------------------------------------------------------------- 507c DMA encoding */

/* nvif/push507c.h PUSH_HDR: OPCODE METHOD (0) in 31:29, COUNT 27:18, OFFSET 11:2 */
u32 nv50_evo_hdr(u32 mthd, u32 count)
{
    return ((count & 0x3ffu) << 18) | (mthd & 0xffcu);
}

/* PUSH_JUMP: OPCODE JUMP (1) in 31:29, OFFSET 11:2 */
u32 nv50_evo_jump(u32 offset)
{
    return (1u << 29) | (offset & 0xffcu);
}

static volatile u32 *push_mem(struct nv50_core *c)
{
    return (volatile u32 *)c->disp->core.push->cpu;
}

u32 nv50_evo_get(struct nv50_core *c)
{
    return (nv_rd32(c, NV50_PDISP_USER(0) + NV50_EVO_GET) & 0xffcu) >> 2;
}

/* nv50_dmac_kick: the push buffer is in VRAM, so flush the BAR writes
 * through (0x070000, as g84_bar_flush) before PUT moves. */
void nv50_evo_kick(struct nv50_core *c)
{
    struct nv50_evo_core *k = &c->disp->core;
    if (k->put != k->cur) {
        os_wmb();
        NV_SRC("dispnv50/disp.c:138-143 nv50_dmac_kick (VRAM push buffer flush)");
        nv50_bar_flush(c);
        NV_SRC("dispnv50/disp.c:146 nv50_dmac_kick PUT");
        nv_wr32(c, NV50_PDISP_USER(0) + NV50_EVO_PUT, k->cur << 2);
        k->put = k->cur;
    }
    k->bgn = k->cur;
}

/* nv50_dmac_free: NVIDIA stay 5 away from GET, do the same. */
static int evo_free(struct nv50_core *c)
{
    struct nv50_evo_core *k = &c->disp->core;
    u32 get = nv50_evo_get(c);
    if (get > k->cur) return (int)get - (int)k->cur - 5;
    return (int)NV50_EVO_PUSH_MAX - (int)k->cur;
}

/* nv50_dmac_wind: wait for GET to leave 0 so PUT == GET is never written,
 * then a JUMP to the start. */
static int evo_wind(struct nv50_core *c)
{
    struct nv50_evo_core *k = &c->disp->core;
    u64 start = os_time_us();
    if (nv50_evo_get(c) == 0) {
        u32 ms = nv50_disp_ms(c, 2000);
        /* Corner-case, HW idle, but non-committed work pending. */
        if (k->put == 0) nv50_evo_kick(c);
        while (nv50_evo_get(c) == 0) {
            if (os_time_us() - start > (u64)ms * 1000ull) {
                os_err("disp: evo: GET stuck at 0 while winding the push buffer (%u ms): the channel is latched stalled", ms);
                nv50_disp_timeout(c, "evo wind");
                k->stalled = NV_TRUE;
                return -1;
            }
            os_sleep_us(1);
        }
    }
    push_mem(c)[k->cur] = nv50_evo_jump(0);
    k->cur = 0;
    return 0;
}

/* nv50_dmac_wait */
int nv50_evo_wait(struct nv50_core *c, u32 dwords)
{
    struct nv50_evo_core *k = &c->disp->core;
    u64 start;
    u32 ms;
    if (!k->init || k->errored) {
        os_err("disp: evo: channel %s", k->init ? "errored" : "not initialised");
        return -1;
    }
    if (k->stalled) {
        if (!(k->stall_refused++ & 255u))
            os_err("disp: evo: the channel is latched stalled since a push found no room: %u push(es) refused (every 256th "
                   "logged); the next mode set re-initialises it", k->stall_refused);
        return -1;
    }
    if (dwords > NV50_EVO_PUSH_MAX) {
        os_err("disp: evo: a request of %u dwords exceeds the push buffer (%u usable)", dwords, NV50_EVO_PUSH_MAX);
        return -1;
    }
    if (k->cur + dwords >= NV50_EVO_PUSH_MAX) {
        if (evo_wind(c)) return -1;
        nv50_evo_kick(c);
    }
    start = os_time_us();
    ms = nv50_disp_ms(c, 2000);
    while (evo_free(c) < (int)dwords) {
        if (c->disp->core.errored) {
            os_err("disp: evo: channel errored while waiting for %u dwords", dwords);
            return -1;
        }
        if (os_time_us() - start > (u64)ms * 1000ull) {
            os_err("disp: evo: no room for %u dwords after %u ms (cur %u, GET %u, PUT %u): the channel is latched stalled",
                   dwords, ms, k->cur, nv50_evo_get(c), k->put);
            nv50_disp_timeout(c, "evo wait");
            k->stalled = NV_TRUE;
            return -1;
        }
        if (!c->have_irq) nv50_intr(c);     /* the ERROR interrupt, when nothing else delivers it */
        os_sleep_us(1);
    }
    k->bgn = k->cur;
    return 0;
}

void nv50_evo_mthd(struct nv50_core *c, u32 mthd, u32 count, const u32 *data)
{
    struct nv50_evo_core *k = &c->disp->core;
    volatile u32 *p = push_mem(c);
    u32 i;
    p[k->cur++] = nv50_evo_hdr(mthd, count);
    for (i = 0; i < count; i++) p[k->cur++] = data[i];
}

void nv50_evo_mthd1(struct nv50_core *c, u32 mthd, u32 data)
{
    nv50_evo_mthd(c, mthd, 1, &data);
}

/* ---------------------------------------------------------------- ctxdmas and the RAMHT */

/* The ctxdma words for the core channel's two handles, as nouveau builds
 * them: dispnv50/disp.c nv50_dmac_create asks NV_DMA_IN_MEMORY objects
 * with TARGET_VRAM and ACCESS_RDWR and no nv50_dma_v0 class data (lines
 * 291-311); engine/dma/user.c maps RDWR to NV_MEM_ACCESS_RW (130-131);
 * engine/dma/usernv50.c nv50_dmaobj_new takes the size == 0 defaults for a
 * non-VM target, PRIV_US / PART_256 / COMP_NONE / KIND_PITCH (106-109), and
 *   flags0 = comp << 29 | kind << 22 | user << 20 | class     (121-122)
 *          | 0x00010000  TARGET_VRAM                           (130)
 *          | 0x00080000  NV_MEM_ACCESS_RW                      (149-150)
 *          = 0x0019003d
 *   flags5 = part << 16 = 0x00010000                          (123)
 * then nv50_dmaobj_bind writes the 24-byte object (51-57). In rnndb's
 * terms (memory/g80_vm.xml G80_DMAOBJ, core/hw/nv50_defs.h): TARGET VRAM,
 * ACCESSRW READ_WRITE, ACCESSUS USER_SUPERVISOR, STORAGE_TYPE 0,
 * COMPRESSION 0, EXTRA2 PART_CYCLE SHORT.
 *
 * M3's first try left ACCESSRW at USEVM (0x0011003d) and the EVO refused
 * the handle, SET_CONTEXT_DMA_NOTIFIER -> ERROR 4 INVALID_ARG code 84 on
 * the card (docs/history/hardware-2026-12-13.md 2026-11-08); with READ_WRITE it works. Why a display
 * ctxdma with no VM behind it needs the access mode spelled out is not
 * understood (docs/hw/display.md "Not understood"). */
void nv50_evo_dmaobj_vram(struct nv50_core *c, struct nv50_gpuobj *o, u64 start, u64 limit)
{
    NV_SRC("engine/dma/usernv50.c:51-57 nv50_dmaobj_bind (disp ctxdma, VRAM, RW, priv US, part 256)");
    nv50_wo32(c, o, NV_G80_DMAOBJ_FLAGS, NV_G80_DMAOBJ_FLAGS_TARGET_VRAM | NV_G80_DMAOBJ_FLAGS_ACCESSRW_READ_WRITE |
                                         NV_G80_DMAOBJ_FLAGS_ACCESSUS_USER_SUPERVISOR | NV50_DISP_DMA_IN_MEMORY);
    nv50_wo32(c, o, NV_G80_DMAOBJ_LIMIT, (u32)limit);
    nv50_wo32(c, o, NV_G80_DMAOBJ_START, (u32)start);
    nv50_wo32(c, o, NV_G80_DMAOBJ_EXTRA, (u32)(limit >> 32) << NV_G80_DMAOBJ_EXTRA_LIMIT_HIGH__SHIFT | (u32)(start >> 32));
    nv50_wo32(c, o, NV_G80_DMAOBJ_COMP, 0x00000000);
    nv50_wo32(c, o, NV_G80_DMAOBJ_EXTRA2, NV_G80_DMAOBJ_EXTRA2_PART_CYCLE_SHORT);
    nv50_instmem_done(c);
}

static nv_bool ramht_slot_used(const struct nv50_disp *d, u32 co)
{
    u32 i;
    for (i = 0; i < d->ramht_n; i++)
        if (d->ramht_ent[i].co == co) return NV_TRUE;
    return NV_FALSE;
}

/* nv50_disp_dmac_bind -> nvkm_ramht_insert(ramht, object, chid, -10,
 * handle, chid << 28 | chid) for the core (chid 0): the object is bound
 * into disp->inst (nvkm_object_bind(.., 16, ..): head allocation, 16-byte
 * aligned), then context |= inst offset << 10. The dmaobj's instance
 * memory (mem.ctxdma[i]) is allocated on the first init and rewritten on
 * every one (the memory outlives the engine, disp.h). */
static int ramht_add(struct nv50_core *c, u32 handle, u64 start, u64 limit)
{
    struct nv50_disp *d = c->disp;
    struct nv50_disp_ramht_ent *e;
    struct nv50_gpuobj *o;
    const u32 chid = 0;
    u32 co, ho, context;
    int r;

    if (d->ramht_n >= NV50_DISP_RAMHT_OBJ) return NV50_ERR_NOMEM;
    co = ho = nv50_ramht_hash(d->ramht_bits, chid, handle);
    while (ramht_slot_used(d, co)) {
        if (++co >= (1u << d->ramht_bits)) co = 0;
        if (co == ho) return NV50_ERR_NOMEM;
    }
    e = &d->ramht_ent[d->ramht_n];
    o = &d->mem.ctxdma[d->ramht_n];
    e->co = co;
    e->handle = handle;
    if (!o->size && (r = nv50_gpuobj_new(c, 24, 16, NV_FALSE, &d->mem.inst, o)) != NV50_OK) return r;
    nv50_evo_dmaobj_vram(c, o, start, limit);
    d->ramht_n++;
    context = (chid << 28) | chid | (o->offset << 10);
    NV_SRC("core/ramht.c:93-94 nvkm_ramht_update (disp, addr -10)");
    nv50_wo32(c, &d->mem.ramht, (co << 3) + 0, handle);
    nv50_wo32(c, &d->mem.ramht, (co << 3) + 4, context);
    nv50_instmem_done(c);
    os_dbg("disp: ramht[%03x] = %08x %08x (ctxdma at inst+%04x: %llx..%llx)", co, handle, context,
           o->offset, (unsigned long long)start, (unsigned long long)limit);
    return NV50_OK;
}

/* ---------------------------------------------------------------- the memory block */

int nv50_evo_mem_init(struct nv50_core *c)
{
    struct nv50_disp_mem *m = &c->disp->mem;
    u32 i;
    int r;

    if (!m->inst.size && (r = nv50_gpuobj_new(c, 0x10000, 0x10000, NV_FALSE, NULL, &m->inst)) != NV50_OK) return r;
    /* nvkm_ramht_new(device, 0x1000, 0, disp->inst, ..): 512 entries, zeroed */
    if (!m->ramht.size && (r = nv50_gpuobj_new(c, 0x1000, 0, NV_TRUE, &m->inst, &m->ramht)) != NV50_OK) return r;
    if (!m->push) m->push = nv50_bo_new_kernel(c, NV50_EVO_PUSH_SIZE, NV50_BO_FLAG_ZERO);
    if (!m->sync) m->sync = nv50_bo_new_kernel(c, 0x1000, NV50_BO_FLAG_ZERO);
    if (!m->push || !m->sync || !m->push->cpu || !m->sync->cpu) {
        os_err("disp: cannot allocate the push buffer and notifier (CPU-mapped VRAM)");
        return NV50_ERR_NOMEM;
    }
    /* a re-init: whatever the VBIOS did with the memory while it had the
     * engine (it ran its mode set over our channel, 0x610010 ours), the
     * hash table, the push buffer and the notifier start empty */
    for (i = 0; i < 0x1000; i += 4) nv50_wo32(c, &m->ramht, i, 0);
    nv50_instmem_done(c);
    os_memset(m->push->cpu, 0, NV50_EVO_PUSH_SIZE);
    os_memset(m->sync->cpu, 0, 0x1000);
    os_wmb();
    return NV50_OK;
}

void nv50_evo_mem_free(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp_mem;
    u32 i;
    if (!d) return;
    for (i = 0; i < NV50_DISP_RAMHT_OBJ; i++) if (d->mem.ctxdma[i].size) nv50_gpuobj_del(c, &d->mem.ctxdma[i]);
    if (d->mem.ramht.size) nv50_gpuobj_del(c, &d->mem.ramht);
    if (d->mem.inst.size) nv50_gpuobj_del(c, &d->mem.inst);
    if (d->mem.push) nv50_bo_free(c, d->mem.push->handle, 0, 0);
    if (d->mem.sync) nv50_bo_free(c, d->mem.sync->handle, 0, 0);
    os_memset(&d->mem, 0, sizeof d->mem);
}

/* ---------------------------------------------------------------- core channel init */

/* nouveau's wait is one read with bit 31 clear. Ours wants the channel
 * idle for NV50_EVO_IDLE_US on end: after the unstick of a channel the
 * VBIOS left (state 0x02, below) the engine runs a sequence of its own,
 * 0x610200 = 0x8d0f0008 from the unstick write on, 0x8d0f001b after the
 * init write for up to one frame of the raster the VBIOS armed (2.7 to
 * 12.8 ms measured at its 800x525 text mode), then 0x890f001b for 2.6 ms,
 * then 0x490a001b; no supervisor interrupt comes. A single read right
 * after the init write found bit 31 clear in about half the re-takes
 * (the flag was up before the write and is up again a microsecond after
 * it), the channel was taken as up at 0x8d0f001b / 0x8f0f001b and the
 * mode set pushed into it died: ERROR 5 INVALID_STATE code 08 on the
 * UPDATE, or no completion at all (VM, card B, 2026-11-14,
 * docs/hw/display.md "The core channel"). */
#define NV50_EVO_IDLE_US 500u

static int core_wait_inactive(struct nv50_core *c, const char *what)
{
    u64 start = os_time_us(), now, idle_since = 0;
    u32 ctrl, flips = 0, busy_ctrl = 0, ms = nv50_disp_ms(c, 2000);

    NV_SRC("engine/disp/nv50.c:987 nv50_disp_core_init wait (ours: idle for 500 us)");
    for (;;) {
        ctrl = nv_rd32(c, NV50_PDISP_CHAN_CTRL(0));
        now = os_time_us();
        if (ctrl & NV50_DISP_CHAN_BUSY) {
            if (idle_since) flips++;
            idle_since = 0;
            busy_ctrl = ctrl;
        } else if (!idle_since) {
            idle_since = now ? now : 1;
            if (nv50_disp_hooks.early_take) {
                /* TEST HOOK (DispTest kind 2): nouveau's wait, the first
                 * idle read taken as up (a re-take dies about every second
                 * time, 2026-11-14) */
                nv50_disp_hooks.early_take--;
                os_warn("disp: TEST HOOK: core %s: the first idle read (%08x) taken as up", what, ctrl);
                return NV50_OK;
            }
        } else if (now - idle_since >= NV50_EVO_IDLE_US) {
            break;
        }
        if (now - start > (u64)ms * 1000ull) {
            os_err("disp: core %s: %08x (busy or not settled after %u ms; last busy value %08x, %u idle read(s) that did not last)",
                   what, ctrl, ms, busy_ctrl, flips);
            nv50_disp_timeout(c, "core init");
            return NV50_ERR_HW;
        }
    }
    if (flips)
        os_warn("disp: core %s: the channel read idle and was busy again %u time(s) (%08x) before it settled at %08x after %u us",
                what, flips, busy_ctrl, ctrl, (u32)(now - start));
    else if (now - start > 1000u + NV50_EVO_IDLE_US)
        os_info("disp: core %s: busy (%08x) for %u us", what, busy_ctrl, (u32)(now - start) - NV50_EVO_IDLE_US);
    return NV50_OK;
}

/* Ours, before the deactivation: an UPDATE in flight finishes first, its
 * supervisor stages run from here, until the channel is no longer busy
 * (2 s); a request still outstanding after that with no interrupt recorded
 * is acked once (nv50_disp_super_recover). A request left stalled blocks
 * nv50_disp_core_fini's state wait and the next init's busy wait: on the
 * card a channel deactivated under a stalled stage-2 request read
 * 0xcb0d0008 after the 2 s wait and the re-init timed out; and an ack
 * written while no request was outstanding (an earlier version forced one
 * after 100 ms of quiet) latched 0x610030 bit 31 and left the channel busy
 * for good (2026-11-08, docs/history/hardware-2026-12-13.md M7 prep). */
static int drain_loop(struct nv50_core *c, const char *why)
{
    u64 start = os_time_us();
    u32 ctrl, ran = 0, ms = nv50_disp_ms(c, 2000);

    while ((ctrl = nv_rd32(c, NV50_PDISP_CHAN_CTRL(0))) & NV50_DISP_CHAN_BUSY) {
        if (nv50_disp_super_poll(c)) ran++;
        if (os_time_us() - start > (u64)ms * 1000ull) {
            os_err("disp: %s: core channel still busy (%08x) after %u ms of draining (%u stage(s) run)", why, ctrl, ms, ran);
            nv50_disp_timeout(c, "core drain");
            return -1;
        }
        os_sleep_us(1000);
    }
    if (ran)
        os_info("disp: %s: drained an UPDATE in flight: %u stage(s) run, 0x610200 = %08x", why, ran, ctrl);
    return 0;
}

static void core_drain(struct nv50_core *c, const char *why)
{
    if (drain_loop(c, why)) nv50_disp_super_recover(c, why);
}

nv_bool nv50_evo_core_drain(struct nv50_core *c, const char *why)
{
    if (!c->disp || !drain_loop(c, why)) return NV_TRUE;
    if (!nv50_disp_super_recover(c, why)) return !(nv_rd32(c, NV50_PDISP_CHAN_CTRL(0)) & NV50_DISP_CHAN_BUSY);
    /* acked (E4): the engine may move on through its stages; the drain
     * again with full limits, no second forced ack (the plan's rule) */
    nv50_disp_attempt_begin(c, NV_TRUE, "drain after the forced ack");
    return drain_loop(c, why) == 0;
}

/* The deactivation's state wait, nouveau's "!(0x610200 & 0x001e0000)"
 * plus the state its core_init then unsticks: (ctrl & 0x009f0000) ==
 * 0x00020000 is finished too. On the card our own idle channel passes in
 * 32 ms (0x49000008), a channel with a supervisor request stalled never
 * does (0xcb0d0008), and the channel the VBIOS leaves after the handover
 * reads 0x0d02001b, after the deactivation 0x0d020008: state 0x02, the
 * unstick case, and the bits never clear, so the old wait cost the 2 s
 * timeout at every re-init after a DOS box (docs/history/hardware-2026-12-13.md 2026-11-08). */
static int core_fini_wait(struct nv50_core *c, u32 ms, u32 *ctrl)
{
    u64 start = os_time_us();
    for (;;) {
        *ctrl = nv_rd32(c, NV50_PDISP_CHAN_CTRL(0));
        if (!(*ctrl & 0x001e0000) || (*ctrl & 0x009f0000) == 0x00020000) return 0;
        if (os_time_us() - start > (u64)ms * 1000ull) return -1;
        os_sleep_us(100);
    }
}

void nv50_evo_core_fini(struct nv50_core *c, nv_bool foreign)
{
    struct nv50_evo_core *k = &c->disp->core;
    u32 ctrl, ms;

    core_drain(c, foreign ? "pre-init core fini" : "core fini");
    NV_SRC("engine/disp/nv50.c:949-950 nv50_disp_core_fini deactivate");
    nv_mask(c, NV50_PDISP_CHAN_CTRL(0), 0x00000010, 0x00000000);
    nv_mask(c, NV50_PDISP_CHAN_CTRL(0), 0x00000003, 0x00000000);
    NV_SRC("engine/disp/nv50.c:951-957 nv50_disp_core_fini wait");
    ms = nv50_disp_ms(c, foreign ? 100 : 2000);
    if (core_fini_wait(c, ms, &ctrl)) {
        if (foreign) {
            /* the VBIOS's channel in a state we do not know; the init's
             * own busy wait says whether it matters, the state is the
             * re-take's evidence (plan G2) */
            os_warn("disp: pre-init core fini: the VBIOS's channel reads %08x after %u ms (state bits 0x001e0000 set); proceeding",
                    ctrl, ms);
            nv50_disp_timeout(c, "pre-init core fini");
        } else {
            /* nouveau's nvkm_error, after which it proceeds; on this card
             * 0x490e0008 stays (bits 17-19 set) and the next init succeeds
             * (docs/history/hardware-2026-12-13.md 2026-11-08). Rule 7: the whole state, then on. */
            os_err("disp: core fini: %08x (state bits 0x001e0000 still set after %u ms; proceeding as nouveau does)", ctrl, ms);
            nv50_disp_timeout(c, "core fini");
        }
    }
    NV_SRC("engine/disp/nv50.c:959 nv50_disp_core_fini suspend_put");
    k->suspend_put = nv_rd32(c, NV50_PDISP_USER(0) + NV50_EVO_PUT);
    /* nvkm_disp_chan_fini: then intr(false) */
    NV_SRC("engine/disp/nv50.c:557-561 nv50_disp_chan_intr(false)");
    nv_mask(c, NV_PDISPLAY_INTR_EN_0, 0x00010001u << 0, 0x00000000);
    k->init = NV_FALSE;
    ctrl = nv_rd32(c, NV50_PDISP_CHAN_CTRL(0));
    os_info("disp: core channel deactivated: 0x610200 = %08x, PUT %08x kept for the next init", ctrl, k->suspend_put);
}

int nv50_evo_core_init(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    struct nv50_evo_core *k = &d->core;
    u32 ctrl;
    int r;

    k->push = d->mem.push;              /* nv50_evo_mem_init: allocated once, cleared for this init */
    k->sync = d->mem.sync;
    /* nv50_disp_dmac_push: NVKM_MEM_TARGET_VRAM -> 1, | addr >> 8 */
    k->push_ctrl = 0x00000001u | (u32)(k->push->vram_offset >> 8);
    k->cur = k->put = k->bgn = 0;
    k->suspend_put = 0;
    k->stalled = NV_FALSE;              /* G4: the latch ends with a new channel */
    k->stall_refused = 0;
    os_info("disp: core channel: push buffer VRAM %llx (0x610204 = %08x), notifier VRAM %llx, inst %llx",
            (unsigned long long)k->push->vram_offset, k->push_ctrl, (unsigned long long)k->sync->vram_offset,
            (unsigned long long)d->mem.inst.addr);

    /* nvkm_disp_chan_init: intr(true), then init */
    NV_SRC("engine/disp/nv50.c:593 nv50_disp_chan_intr");
    nv_mask(c, NV_PDISPLAY_INTR_EN_0, 0x00010001u << 0, 0x00010000u << 0);

    ctrl = nv_rd32(c, NV50_PDISP_CHAN_CTRL(0));
    os_info("disp: core channel state before init: 0x610200 = %08x, push %08x, PUT %08x GET %08x", ctrl,
            nv_rd32(c, NV50_PDISP_CHAN_PUSH(0)), nv_rd32(c, NV50_PDISP_USER(0) + NV50_EVO_PUT),
            nv_rd32(c, NV50_PDISP_USER(0) + NV50_EVO_GET));
    /* Ours: a channel left running by a previous owner (a run of this code
     * that never reached nv50_disp_fini; the VBIOS after a DOS box's mode
     * set, 0x0d02001b after the handover; after a VBE set it leaves it
     * inactive, 0x48000008) is deactivated first, as nv50_disp_core_fini
     * does at suspend, with the wait capped (core_fini_wait). Rewriting
     * the push address under a live channel gave PUSHBUFFER_ERR 02 on the
     * first method after the re-init (2026-11-08). Its PUT is not ours to
     * resume from: this push buffer starts at 0 again. */
    if (ctrl & 0x00000013) {
        nv50_evo_core_fini(c, NV_TRUE);
        k->suspend_put = 0;
        nv_mask(c, NV_PDISPLAY_INTR_EN_0, 0x00010001u << 0, 0x00010000u << 0);
        ctrl = nv_rd32(c, NV50_PDISP_CHAN_CTRL(0));
    }

    /* nv50_disp_core_init: attempt to unstick channel from some unknown state */
    NV_SRC("engine/disp/nv50.c:966-969 nv50_disp_core_init unstick");
    if ((ctrl & 0x009f0000) == 0x00020000)
        nv_mask(c, NV50_PDISP_CHAN_CTRL(0), 0x00800000, 0x00800000);
    if ((nv_rd32(c, NV50_PDISP_CHAN_CTRL(0)) & 0x003f0000) == 0x00030000)
        nv_mask(c, NV50_PDISP_CHAN_CTRL(0), 0x00600000, 0x00600000);

    /* initialise channel for dma command submission */
    NV_SRC("engine/disp/nv50.c:972-977 nv50_disp_core_init");
    nv_wr32(c, NV50_PDISP_CHAN_PUSH(0), k->push_ctrl);
    nv_wr32(c, NV50_PDISP_CHAN_UNK08(0), 0x00010000);
    nv_wr32(c, NV50_PDISP_CHAN_UNK0C(0), 0x00000000);
    nv_mask(c, NV50_PDISP_CHAN_CTRL(0), 0x00000010, 0x00000010);
    nv_wr32(c, NV50_PDISP_USER(0) + NV50_EVO_PUT, k->suspend_put);
    nv_wr32(c, NV50_PDISP_CHAN_CTRL(0), 0x01000013);
    if ((r = core_wait_inactive(c, "init")) != NV50_OK) return r;
    k->init = NV_TRUE;
    os_info("disp: core channel up: 0x610200 = %08x", nv_rd32(c, NV50_PDISP_CHAN_CTRL(0)));

    /* nv50_dmac_create: the sync (notifier page) and VRAM ctxdmas */
    if ((r = ramht_add(c, NV50_DISP_HANDLE_SYNCBUF, k->sync->vram_offset, k->sync->vram_offset + 0xfff)) != NV50_OK)
        return r;
    if ((r = ramht_add(c, NV50_DISP_HANDLE_VRAM, 0, c->vram_size - 1)) != NV50_OK) return r;

    /* core507d_init */
    if (nv50_evo_wait(c, 2)) return NV50_ERR_HW;
    nv50_evo_mthd1(c, 0x0088, NV50_DISP_HANDLE_SYNCBUF);    /* NV507D_SET_CONTEXT_DMA_NOTIFIER */
    nv50_evo_kick(c);
    return NV50_OK;
}

/* ---------------------------------------------------------------- notifier, update, caps */

struct ntfy_wait { u32 word; };

static nv_bool ntfy_done(struct nv50_core *c, void *ctx)
{
    struct ntfy_wait *w = (struct ntfy_wait *)ctx;
    volatile u32 *n = (volatile u32 *)c->disp->core.sync->cpu;
    return (n[w->word] & 1u) != 0;      /* NV_DISP_CORE_NOTIFIER_1_*_DONE */
}

/* nv50_disp_atomic_commit_core: ntfy_init, update(ntfy), ntfy_wait_done */
int nv50_evo_update(struct nv50_core *c, nv_bool ntfy, u32 ms)
{
    volatile u32 *n = (volatile u32 *)c->disp->core.sync->cpu;
    struct ntfy_wait w;
    u32 upd[2];

    if (ntfy) n[0] = 0;                 /* core507d_ntfy_init: COMPLETION_0 DONE FALSE */
    if (nv50_evo_wait(c, (ntfy ? 2u : 0u) + 3u)) return NV50_ERR_HW;
    if (ntfy)                           /* MODE WRITE, OFFSET NV50_DISP_CORE_NTFY (0) >> 2, NOTIFY ENABLE */
        nv50_evo_mthd1(c, 0x0084, 0x80000000u);
    upd[0] = 0x00000000;                /* UPDATE: no interlocks, NOT_DRIVER_* FALSE, INHIBIT_INTERRUPTS FALSE */
    upd[1] = 0x00000000;                /* SET_NOTIFIER_CONTROL: NOTIFY DISABLE */
    nv50_evo_mthd(c, 0x0080, 2, upd);
    c->disp->update_us = os_time_us();
    nv50_evo_kick(c);
    if (!ntfy) return NV50_OK;
    if (nv50_disp_hooks.lose_updates) nv50_disp_hooks.lose_updates--;     /* test hook: this one dies */
    else if (nv50_disp_hooks.fake_update_done) n[0] |= 1u;                /* test hook: the fake card never would */
    w.word = 0;
    if (nv50_disp_wait(c, ntfy_done, &w, ms)) {
        os_err("disp: core notifier timeout (%u ms): notifier %08x", ms, n[0]);
        return NV50_ERR_TIMEOUT;
    }
    os_dbg("disp: update complete, notifier %08x (timestamp %u)", n[0], (n[0] >> 16) & 0x3fff);
    return NV50_OK;
}

/* core507d_caps_init + core507d_read_caps */
int nv50_evo_read_caps(struct nv50_core *c, u32 ms)
{
    struct nv50_disp *d = c->disp;
    volatile u32 *n = (volatile u32 *)d->core.sync->cpu;
    struct ntfy_wait w;

    n[1] = 0;                           /* CAPABILITIES_1 DONE FALSE */
    if (nv50_evo_wait(c, 6)) return NV50_ERR_HW;
    nv50_evo_mthd1(c, 0x0084, 0x80000000u);
    nv50_evo_mthd1(c, 0x008c, 0x00000000);     /* NV507D_GET_CAPABILITIES */
    nv50_evo_mthd1(c, 0x0084, 0x00000000);
    nv50_evo_kick(c);
    w.word = 1;
    if (nv50_disp_wait(c, ntfy_done, &w, ms)) {
        os_err("disp: core caps notifier timeout (%u ms): notifier %08x %08x", ms, n[0], n[1]);
        return NV50_ERR_TIMEOUT;
    }
    d->caps[0] = n[1];
    d->caps[1] = n[2];
    d->caps_ok = NV_TRUE;
    os_info("disp: capabilities: %08x %08x", n[1], n[2]);
    return NV50_OK;
}

/* ---------------------------------------------------------------- the method mirror (nv50_disp_chan_mthd) */

struct mthd_ent { u16 mthd; u32 addr; };
struct mthd_list { u32 mthd_stride, addr_stride; const struct mthd_ent *data; };

/* nv50_disp_core_mthd_base */
static const struct mthd_ent core_base[] = {
    { 0x0080, 0x000000 }, { 0x0084, 0x610bb8 }, { 0x0088, 0x610b9c }, { 0x008c, 0x000000 }, { 0, 0 }
};
/* g84_disp_core_mthd_dac */
static const struct mthd_ent core_dac[] = {
    { 0x0400, 0x610b58 }, { 0x0404, 0x610bdc }, { 0x0420, 0x610bc4 }, { 0, 0 }
};
/* nv50_disp_core_mthd_sor / pior */
static const struct mthd_ent core_sor[]  = { { 0x0600, 0x610b70 }, { 0, 0 } };
static const struct mthd_ent core_pior[] = { { 0x0700, 0x610b80 }, { 0, 0 } };
/* g84_disp_core_mthd_head */
static const struct mthd_ent core_head[] = {
    { 0x0800, 0x610ad8 }, { 0x0804, 0x610ad0 }, { 0x0808, 0x610a48 }, { 0x080c, 0x610a78 },
    { 0x0810, 0x610ac0 }, { 0x0814, 0x610af8 }, { 0x0818, 0x610b00 }, { 0x081c, 0x610ae8 },
    { 0x0820, 0x610af0 }, { 0x0824, 0x610b08 }, { 0x0828, 0x610b10 }, { 0x082c, 0x610a68 },
    { 0x0830, 0x610a60 }, { 0x0834, 0x000000 }, { 0x0838, 0x610a40 }, { 0x0840, 0x610a24 },
    { 0x0844, 0x610a2c }, { 0x0848, 0x610aa8 }, { 0x084c, 0x610ab0 }, { 0x085c, 0x610c5c },
    { 0x0860, 0x610a84 }, { 0x0864, 0x610a90 }, { 0x0868, 0x610b18 }, { 0x086c, 0x610b20 },
    { 0x0870, 0x610ac8 }, { 0x0874, 0x610a38 }, { 0x0878, 0x610c50 }, { 0x0880, 0x610a58 },
    { 0x0884, 0x610a9c }, { 0x089c, 0x610c68 }, { 0x08a0, 0x610a70 }, { 0x08a4, 0x610a50 },
    { 0x08a8, 0x610ae0 }, { 0x08c0, 0x610b28 }, { 0x08c4, 0x610b30 }, { 0x08c8, 0x610b40 },
    { 0x08d4, 0x610b38 }, { 0x08d8, 0x610b48 }, { 0x08dc, 0x610b50 }, { 0x0900, 0x610a18 },
    { 0x0904, 0x610ab8 }, { 0x0910, 0x610c70 }, { 0x0914, 0x610c78 }, { 0, 0 }
};

static void mthd_list_log(struct nv50_core *c, const char *name, u32 inst, const struct mthd_list *l)
{
    u32 base = inst * l->addr_stride;
    const struct mthd_ent *e;
    for (e = l->data; e->mthd; e++) {
        u32 next, prev, mthd;
        if (!e->addr) continue;
        next = nv_rd32(c, e->addr + base + 0);          /* the pending (assembly) copy */
        prev = nv_rd32(c, e->addr + base + 4);          /* mthd->prev = 4: the armed copy */
        mthd = e->mthd + l->mthd_stride * inst;
        if (prev != next) os_info("disp:   %s %u  %04x: %08x -> %08x", name, inst, mthd, prev, next);
        else              os_info("disp:   %s %u  %04x: %08x", name, inst, mthd, prev);
    }
}

void nv50_disp_log_mthd(struct nv50_core *c)
{
    static const struct mthd_list base = { 0x0000, 0x000000, core_base };
    static const struct mthd_list dac  = { 0x0080, 0x000008, core_dac };
    static const struct mthd_list sor  = { 0x0040, 0x000008, core_sor };
    static const struct mthd_list pior = { 0x0040, 0x000008, core_pior };
    static const struct mthd_list head = { 0x0400, 0x000540, core_head };
    u32 i;
    os_info("disp: core method mirror (armed -> pending):");
    mthd_list_log(c, "Global", 0, &base);
    for (i = 0; i < NV50_DISP_DACS; i++)  mthd_list_log(c, "DAC", i, &dac);
    for (i = 0; i < NV50_DISP_SORS; i++)  mthd_list_log(c, "SOR", i, &sor);
    for (i = 0; i < NV50_DISP_PIORS; i++) mthd_list_log(c, "PIOR", i, &pior);
    for (i = 0; i < NV50_DISP_HEADS; i++) mthd_list_log(c, "HEAD", i, &head);
}

/* CLAUDE.md rule 7: read and log everything before anything is written. */
void nv50_disp_log_state(struct nv50_core *c, const char *why)
{
    struct nv50_disp *d = c->disp;
    os_err("--- PDISPLAY state (%s) ---", why);
    os_err("INTR_0 %08x INTR_1 %08x INTR_EN_0 %08x INTR_EN_1 %08x SUPERVISOR %08x", nv_rd32(c, NV_PDISPLAY_INTR_0),
           nv_rd32(c, NV_PDISPLAY_INTR_1), nv_rd32(c, NV_PDISPLAY_INTR_EN_0), nv_rd32(c, 0x61002c),
           nv_rd32(c, 0x610030));
    os_err("core 0x610200 %08x push %08x %08x %08x  PUT %08x GET %08x  error %08x %08x", nv_rd32(c, NV50_PDISP_CHAN_CTRL(0)),
           nv_rd32(c, NV50_PDISP_CHAN_PUSH(0)), nv_rd32(c, NV50_PDISP_CHAN_UNK08(0)), nv_rd32(c, NV50_PDISP_CHAN_UNK0C(0)),
           nv_rd32(c, NV50_PDISP_USER(0) + NV50_EVO_PUT), nv_rd32(c, NV50_PDISP_USER(0) + NV50_EVO_GET),
           nv_rd32(c, 0x610080), nv_rd32(c, 0x610084));
    os_err("cursor 0x610270 %08x FREE %08x  error %08x %08x", nv_rd32(c, NV50_PDISP_CHAN_CTRL(NV50_DISP_CURS_CHID)),
           nv_rd32(c, NV50_PDISP_USER(NV50_DISP_CURS_CHID) + NV50_CURS_FREE), nv_rd32(c, 0x610080 + NV50_DISP_CURS_CHID * 8),
           nv_rd32(c, 0x610084 + NV50_DISP_CURS_CHID * 8));
    if (d) {
        os_err("sw: cur %u put %u init %d errored %u (last %08x %08x); supervisors seen %u run %u pending %02x busy %u forced %u; errors %u; vblank %u %u",
               d->core.cur, d->core.put, d->core.init, d->core.errored, d->core.err_addr, d->core.err_data, d->super_seen,
               d->super_run, d->super_pending, d->super_busy, d->super_forced, d->errors, d->vblank[0], d->vblank[1]);
        if (d->intr1_unknown_n || d->intr0_unknown_n)
            os_err("sw: unknown INTR_1 bits %08x seen %u (masked %08x), INTR_0 bits %08x seen %u (masked %08x)",
                   d->intr1_unknown, d->intr1_unknown_n, d->intr1_masked, d->intr0_unknown, d->intr0_unknown_n, d->intr0_masked);
        if (d->core.sync && d->core.sync->cpu) {
            volatile u32 *n = (volatile u32 *)d->core.sync->cpu;
            os_err("notifier %08x %08x %08x", n[0], n[1], n[2]);
        }
    }
    os_err("VPLL0 %08x %08x %08x  rg clk %08x  SOR clk %08x %08x  SOR0 %08x %08x SOR1 %08x %08x  DAC %08x %08x %08x",
           nv_rd32(c, 0x614100), nv_rd32(c, 0x614104), nv_rd32(c, 0x614108), nv_rd32(c, 0x614200),
           nv_rd32(c, 0x614300), nv_rd32(c, 0x614b00), nv_rd32(c, 0x61c004), nv_rd32(c, 0x61c030),
           nv_rd32(c, 0x61c804), nv_rd32(c, 0x61c830), nv_rd32(c, 0x61a004), nv_rd32(c, 0x61a804), nv_rd32(c, 0x61b004));
    nv50_disp_log_mthd(c);
    os_err("--- end of PDISPLAY state ---");
}
