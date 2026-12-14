/* SPDX-License-Identifier: MIT */
/*
 * gr.c - PGRAPH: init with the generated context program, per-channel context
 * objects and class binding, the G84 TLB flush workaround, and interrupt /
 * trap decoding.
 *
 * Port of nouveau (torvalds/linux @ 5b0764a53235):
 *   engine/gr/nv50.c   nv50_gr_init, nv50_gr_chan_bind, nv50_gr_object_bind,
 *                      nv50_gr_intr, nv50_gr_trap_handler, nv50_gr_tp_trap,
 *                      nv50_gr_mp_trap, nv50_gr_prop_trap and their tables
 *   engine/gr/g84.c    g84_gr_tlb_flush, nv50_gr_status/vstatus tables
 *   engine/gr/ctxnv50.c nv50_grctx_init/fill, through the port in
 *                      grctx_nv50.c (grctx.h), run at the card check
 *   engine/fifo/g84.c  g84_ectx_bind (context in the channel's engine block)
 *   engine/fifo/chan.c nvkm_chan_cctx_bind (stop, bind, start)
 * Allocation/upload facts: docs/hw/ctxprog.md. From source, unverified on
 * hardware.
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * nv50_gr_trap_handler takes an extra `ack` flag: with ack the register
 * writes happen exactly as in nouveau (interrupt path); without, the same
 * decode only reads (hang dump, CLAUDE.md rule 7: log before anything
 * changes).
 */
#include "nv50core/core.h"
#include "hw/nv50_regs.h"
#include "grctx.h"
#include "nv50_classes.h"

/* gr/nv50.c nv50_gr_init: "some unknown zcull magic"; not in the rnndb
 * snapshot (core/hw/nv50_regs.h has ZCULL_REGION at 0x402c20 only). */
#define NV50_PGRAPH_ZCULL_UNK2CA8   0x402ca8u

/* engine/fifo/g84.c g84_fifo_runl_ctor: GR is engine 1 */
#define NV50_ENGN_GR    1

/* ---------------------------------------------------------------- init */

/* The one chipset the rest of the port is for (the gate, core.h) */
#define GR_CHIPSET      NV50_CORE_CHIPSET

/* The products of an earlier card check, generated for this chipset and
 * the bits of units that change the generator's output */
static nv_bool ctxgen_have(const struct nv50_core *c, u32 units)
{
    return c->ctxgen.prog && c->ctxgen.vals && c->ctxgen.chipset == c->chipset &&
           !((c->ctxgen.units ^ units) & nv50_grctx_units_mask(c->chipset));
}

static void ctxgen_free(struct nv50_core *c)
{
    if (c->ctxgen.prog) os_free(c->ctxgen.prog);
    if (c->ctxgen.vals) os_free(c->ctxgen.vals);
    os_memset(&c->ctxgen, 0, sizeof c->ctxgen);
}

/* The core's grctx products: nouveau's nv50_grctx_init (the program and
 * the context size, at nv50_gr_init) and nv50_grctx_fill (the default
 * values, at every channel's context) for the live chipset and 0x1540,
 * run once here (docs/hw/ctxprog.md "The generator in the core"). The
 * image, about 410 KiB, lives only for this call: what is kept is the
 * program (2 KiB) and the image's non-zero words (2232 of them, 17856
 * bytes, on the 8800 GT), which grctx_new writes into each zeroed context
 * in ascending offset. The RAM type is not read: the
 * generator reads it only from 0xa0 on, past the gate. Writes nothing to
 * the card. */
static int ctxgen_make(struct nv50_core *c, u32 units)
{
    struct nv50_grctx_dev dev;
    u32 *prog, *image, len = 0, size = 0, count;
    struct nv50_grctx_val *vals;
    const char *why;
    int r;

    ctxgen_free(c);
    dev.chipset = c->chipset;
    dev.units = units;
    dev.ram_type = NV50_GRCTX_RAM_UNKNOWN;
    prog = (u32 *)os_malloc(NV50_GRCTX_PROG_MAX * 4u);
    if (!prog) {
        os_err("gr: no memory for the context program (%u bytes)", NV50_GRCTX_PROG_MAX * 4u);
        return NV50_ERR_NOMEM;
    }
    r = nv50_grctx_init(&dev, prog, NV50_GRCTX_PROG_MAX, &len, &size);
    why = r == NV50_GRCTX_ERR_PROG ? "a program longer than the code RAM's 512 words" :
          r != NV50_GRCTX_OK ? "the generator failed" : nv50_grctx_refuse(units, len, size);
    if (why) {
        os_err("gr: 0x1540 %08x on NV%x: the generated context program (%u words, context %x bytes) is refused: %s",
               units, c->chipset, len, size, why);
        os_free(prog);
        c->ctxgen.refused = why;
        return NV50_ERR_HW;
    }
    image = (u32 *)os_malloc(size);
    if (!image) {
        os_err("gr: no memory for the default context image (%x bytes)", size);
        os_free(prog);
        return NV50_ERR_NOMEM;
    }
    r = nv50_grctx_fill(&dev, image, size);
    count = r == NV50_GRCTX_OK ? nv50_grctx_vals(image, size, 0, 0) : 0;
    if (r != NV50_GRCTX_OK || !count) {
        why = r != NV50_GRCTX_OK ? "a default value outside the context" : "a default context without a value";
        os_err("gr: 0x1540 %08x on NV%x: the generated context program is refused: %s", units, c->chipset, why);
        os_free(image);
        os_free(prog);
        c->ctxgen.refused = why;
        return NV50_ERR_HW;
    }
    vals = (struct nv50_grctx_val *)os_malloc(count * (u32)sizeof *vals);
    if (!vals) {
        os_err("gr: no memory for the default context's %u values", count);
        os_free(image);
        os_free(prog);
        return NV50_ERR_NOMEM;
    }
    nv50_grctx_vals(image, size, vals, count);
    os_free(image);
    c->ctxgen.chipset = c->chipset;
    c->ctxgen.units = units;
    c->ctxgen.prog = prog;
    c->ctxgen.len = len;
    c->ctxgen.size = size;
    c->ctxgen.vals = vals;
    c->ctxgen.count = count;
    c->ctxgen.confirmed = nv50_grctx_confirmed(c->chipset, units);
    return NV50_OK;
}

/* gr/nv50.c nv50_gr_init */
/* Ours: is this a card the port is for? Chipset 0x92, then the context
 * program generated for the live 0x1540 and its sanity checks
 * (ctxgen_make, grctx.h nv50_grctx_refuse). Reads 0x1540 and writes
 * nothing to the card. The products of an earlier check for the same
 * mask are kept. */
static int card_check(struct nv50_core *c, u32 *units)
{
    int r;
    NV_SRC("engine/gr/nv50.c:696 nv50_gr_init (ours: read first, for the ctxprog check)");
    *units = nv_rd32(c, NV_PBUS_HWUNITS_0);
    if (c->chipset != GR_CHIPSET) {
        os_err("gr: chipset NV%x, the port is for NV%x", c->chipset, GR_CHIPSET);
        return NV50_ERR_HW;
    }
    if (c->refuse_test) {
        os_err("gr: the card check refuses this card: RefuseCardTest, a test switch (TEST HOOK)");
        return NV50_ERR_HW;
    }
    if (ctxgen_have(c, *units)) return NV50_OK;
    if ((r = ctxgen_make(c, *units)) != NV50_OK) return r;
    if (c->ctxgen.confirmed)
        os_info("gr: 0x1540 %08x (mask %08x): context program generated, %u words, context %x bytes; "
                "the mask is confirmed on %s", *units, *units & nv50_grctx_units_mask(c->chipset),
                c->ctxgen.len, c->ctxgen.size, c->ctxgen.confirmed);
    else
        os_warn("gr: 0x1540 %08x (mask %08x): context program generated, %u words, context %x bytes; "
                "the mask is NOT confirmed on a card (docs/hw/ctxprog.md \"Confirmed masks\")",
                *units, *units & nv50_grctx_units_mask(c->chipset), c->ctxgen.len, c->ctxgen.size);
    return NV50_OK;
}

/* The gate at the top of nv50_core_init, before anything is written to
 * the card (no MC reset, no PFIFO/PGRAPH writes on a card the port is not
 * for) and outside the core lock: it allocates. c->force_init (nv50tool
 * --force) logs the mismatch and lets init go on; nv50_gr_init repeats
 * the check and still refuses PGRAPH. */
int nv50_core_check(struct nv50_core *c)
{
    u32 units;
    if (card_check(c, &units) == NV50_OK) return NV50_OK;
    if (!c->force_init) {
        os_err("init: refusing to touch the card (nothing written); --force overrides up to PGRAPH");
        return NV50_ERR_HW;
    }
    os_warn("init: forced past the card check; PGRAPH init will still refuse");
    return NV50_OK;
}

void nv50_gr_close(struct nv50_core *c)
{
    ctxgen_free(c);
}

int nv50_gr_init(struct nv50_core *c)
{
    u32 units, i;

    if (!c->fifo_ready) return NV50_ERR_HW;
    /* Ours, before touching PGRAPH: the program generated for the live
     * 0x1540, by the card check at nv50_core_init's top for this mask
     * (docs/hw/ctxprog.md). */
    if (card_check(c, &units) != NV50_OK) {
        os_err("gr: REFUSING PGRAPH init");
        return NV50_ERR_HW;
    }
    c->units = units;

    /* NV_PGRAPH_DEBUG_3_HW_CTX_SWITCH_ENABLED */
    NV_SRC("engine/gr/nv50.c:686 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_DEBUG_3, 0x00000004);

    /* reset/enable traps and interrupts */
    NV_SRC("engine/gr/nv50.c:689 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_DISPATCH_TRAP, 0xc0000000);
    NV_SRC("engine/gr/nv50.c:690 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_M2MF_TRAP, 0xc0000000);
    NV_SRC("engine/gr/nv50.c:691 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_VFETCH_TRAP, 0xc0000000);
    NV_SRC("engine/gr/nv50.c:692 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_STRMOUT_TRAP, 0xc0000000);
    NV_SRC("engine/gr/nv50.c:693 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_CCACHE_TRAP, 0xc0000000);
    NV_SRC("engine/gr/nv50.c:694 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_CLIPID_TRAP, 0xc0000000);

    NV_SRC("engine/gr/nv50.c:696 nv50_gr_init");
    units = nv_rd32(c, NV_PBUS_HWUNITS_0);
    for (i = 0; i < 16; i++) {
        if (!(units & ((u32)1 << i)))
            continue;
        /* chipset < 0xa0 */
        NV_SRC("engine/gr/nv50.c:702 nv50_gr_init");
        nv_wr32(c, NV_PGRAPH_TPC_TEX_TRAP(i), 0xc0000000);
        NV_SRC("engine/gr/nv50.c:703 nv50_gr_init");
        nv_wr32(c, NV_PGRAPH_TPC_PROP_TRAP(i), 0xc0000000);
        NV_SRC("engine/gr/nv50.c:704 nv50_gr_init");
        nv_wr32(c, NV_PGRAPH_TPC_MPC_TRAP(i), 0xc0000000);
    }

    NV_SRC("engine/gr/nv50.c:712 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_TRAP, 0xffffffff);
    NV_SRC("engine/gr/nv50.c:713 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_TRAP_EN, 0xffffffff);
    NV_SRC("engine/gr/nv50.c:714 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_INTR, 0xffffffff);
    NV_SRC("engine/gr/nv50.c:715 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_INTR_EN, 0xffffffff);
    NV_SRC("engine/gr/nv50.c:716 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_FIFO_CONTROL, 0x00010001);

    /* upload context program, initialise ctxctl defaults
     * (gr/ctxnv50.c nv50_grctx_init). The generator reads 0x1540 three
     * times while it builds the program (docs/hw/ctxprog.md); the core's
     * ran at the card check on the value read there, and the reads are
     * repeated so a trace lines up with nouveau's. */
    NV_SRC("engine/gr/ctxnv50.c:302 nv50_grctx_generate (PROG)");
    (void)nv_rd32(c, NV_PBUS_HWUNITS_0);
    NV_SRC("engine/gr/ctxnv50.c:1195 nv50_gr_construct_xfer1 (PROG)");
    (void)nv_rd32(c, NV_PBUS_HWUNITS_0);
    NV_SRC("engine/gr/ctxnv50.c:3278 nv50_gr_construct_xfer2 (PROG)");
    (void)nv_rd32(c, NV_PBUS_HWUNITS_0);
    NV_SRC("engine/gr/ctxnv50.c:280 nv50_grctx_init");
    nv_wr32(c, NV_PGRAPH_CTXCTL_INDEX, 0);
    NV_SRC("engine/gr/ctxnv50.c:282 nv50_grctx_init");
    for (i = 0; i < c->ctxgen.len; i++)
        nv_wr32(c, NV_PGRAPH_CTXCTL_DATA, c->ctxgen.prog[i]);
    c->grctx_size = c->ctxgen.size;   /* *size = ctx.ctxvals_pos * 4 */

    NV_SRC("engine/gr/nv50.c:723 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0, 0x00000000);
    NV_SRC("engine/gr/nv50.c:724 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_1, 0x00000000);
    NV_SRC("engine/gr/nv50.c:725 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_2, 0x00000000);
    NV_SRC("engine/gr/nv50.c:726 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_3, 0x00000000);
    NV_SRC("engine/gr/nv50.c:727 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_CTXCTL_CUR, 0x00000000);
    NV_SRC("engine/gr/nv50.c:728 nv50_gr_init");
    nv_wr32(c, NV_PGRAPH_CTXCTL_NEXT, 0x00000000);

    /* some unknown zcull magic: chipset & 0xf0 == 0x90 */
    NV_SRC("engine/gr/nv50.c:735 nv50_gr_init");
    nv_wr32(c, NV50_PGRAPH_ZCULL_UNK2CA8, 0x00000800);

    /* zero out zcull regions */
    for (i = 0; i < 8; i++) {
        NV_SRC("engine/gr/nv50.c:753 nv50_gr_init");
        nv_wr32(c, 0x402c20 + (i * 0x10), 0x00000000);
        NV_SRC("engine/gr/nv50.c:754 nv50_gr_init");
        nv_wr32(c, 0x402c24 + (i * 0x10), 0x00000000);
        NV_SRC("engine/gr/nv50.c:755 nv50_gr_init");
        nv_wr32(c, 0x402c28 + (i * 0x10), 0x00000000);
        NV_SRC("engine/gr/nv50.c:756 nv50_gr_init");
        nv_wr32(c, 0x402c2c + (i * 0x10), 0x00000000);
    }
    c->gr_ready = NV_TRUE;
    os_info("gr: ctxprog %u words uploaded, context %x bytes", c->ctxgen.len, c->grctx_size);
    return NV50_OK;
}

/* ---------------------------------------------------------------- context */

/* engine/fifo/cgrp.c nvkm_cgrp_vctx_get -> nvkm_object_bind(ectx, NULL, 0)
 * -> gr/nv50.c nv50_gr_chan_bind: nvkm_gpuobj_new(gr->size, 0, zero true,
 * NULL), then nvkm_kmap; nv50_grctx_fill; nvkm_done. */
static int grctx_new(struct nv50_core *c, struct nv50_chan *ch)
{
    u32 i;
    int r = nv50_gpuobj_new(c, c->grctx_size, 0, NV_TRUE, NULL, &ch->grctx);
    if (r) return r;
    /* nv50_grctx_fill runs the generator in VALS mode: three reads of
     * 0x1540, then one nvkm_wo32 per non-zero word. The core's ran at the
     * card check: here its non-zero words, in ascending offset. The tag
     * keeps the golden traces' text. */
    NV_SRC("engine/gr/ctxnv50.c:302 nv50_grctx_generate (VALS)");
    (void)nv_rd32(c, NV_PBUS_HWUNITS_0);
    NV_SRC("engine/gr/ctxnv50.c:1195 nv50_gr_construct_xfer1 (VALS)");
    (void)nv_rd32(c, NV_PBUS_HWUNITS_0);
    NV_SRC("engine/gr/ctxnv50.c:3278 nv50_gr_construct_xfer2 (VALS)");
    (void)nv_rd32(c, NV_PBUS_HWUNITS_0);
    NV_SRC("engine/gr/ctxnv50.c:788-789 nv50_grctx_fill via cp_ctx/dd_emit (the program's ctxvals[], gr_ctxprog_nv*.c)");
    for (i = 0; i < c->ctxgen.count; i++)
        nv50_wo32(c, &ch->grctx, c->ctxgen.vals[i].off, c->ctxgen.vals[i].val);
    nv50_instmem_done(c);
    ch->has_grctx = NV_TRUE;
    if (c->vm.engref_gr++ == 0 && c->vm.gr_tlb_stale) {   /* cgrp.c: atomic_inc(&vctx->vmm->engref[GR]) */
        /* ours (mmu.c nv50_vm_flush): the VM changed while GR held no
         * context on it and so was not flushed; GR may still hold the old
         * translations (a freed and reused VA, simgpu VA reuse test) */
        nv50_gr_tlb_flush(c);
        c->vm.gr_tlb_stale = NV_FALSE;
    }
    return NV50_OK;
}

/* engine/fifo/g84.c g84_ectx_bind, GR (ptr0 = 0x20). bind = false is the
 * cctx == NULL path (context save kick, then zero the entry); the kick's
 * wait is nouveau's 2000 ms, or less for the reclaim's teardown of a
 * channel whose work never ended (kick_ms, owner.c). */
static void ectx_bind(struct nv50_core *c, struct nv50_chan *ch, nv_bool bind, u32 kick_ms)
{
    const u32 ptr0 = 0x0020;
    u64 start = 0, limit = 0;
    u32 flags = 0, save;

    if (!bind) {
        NV_SRC("engine/fifo/g84.c:130 g84_ectx_bind");
        save = nv_mask(c, NV_PFIFO_ENGINE_CTRL, 0x0000003f, (u32)1 << (NV50_ENGN_GR - 1));
        NV_SRC("engine/fifo/g84.c:131 g84_ectx_bind");
        nv_wr32(c, NV_PFIFO_CACHE1_KICK_CHANNEL, (u32)(ch->inst.addr >> 12));
        NV_SRC("engine/fifo/g84.c:133 g84_ectx_bind");
        if (nv50_wait_ne(c, NV_PFIFO_CACHE1_KICK_CHANNEL, 0xffffffff, 0xffffffff, kick_ms))
            os_err("gr: channel %u: context save kick did not complete in %u ms", ch->id, kick_ms);
        NV_SRC("engine/fifo/g84.c:136 g84_ectx_bind");
        nv_wr32(c, NV_PFIFO_ENGINE_CTRL, save);
    } else {
        flags = 0x00190000;
        start = ch->grctx.addr;
        limit = start + ch->grctx.size - 1;   /* rounded size: docs/hw/ctxprog.md */
    }

    /* +0x0c ORs in lower_32_bits(start), not upper_32_bits, exactly as
     * g84.c (and nv50.c) write it; recorded, check against a dump. */
    NV_SRC("engine/fifo/g84.c:144-150 g84_ectx_bind");
    nv50_wo32(c, &ch->eng, ptr0 + 0x00, flags);
    nv50_wo32(c, &ch->eng, ptr0 + 0x04, (u32)limit);
    nv50_wo32(c, &ch->eng, ptr0 + 0x08, (u32)start);
    nv50_wo32(c, &ch->eng, ptr0 + 0x0c, (u32)(limit >> 32) << 24 | (u32)start);
    nv50_wo32(c, &ch->eng, ptr0 + 0x10, 0x00000000);
    nv50_wo32(c, &ch->eng, ptr0 + 0x14, 0x00000000);
    nv50_instmem_done(c);
}

/* engine/fifo/chan.c nvkm_chan_cctx_bind: block (stop), preempt (none on
 * g84), engn->bind, allow (start). nvkm_chan_allow only re-enables when
 * the block count drops to zero; nvkm_chan_error leaves an errored channel
 * blocked, so an errored channel stays disabled here. */
static void cctx_bind(struct nv50_core *c, struct nv50_chan *ch, nv_bool bind, u32 kick_ms)
{
    NV_SRC("engine/fifo/nv50.c:52 nv50_chan_stop");
    nv_mask(c, NV_PFIFO_CHAN_TABLE(ch->id), NV_PFIFO_CHAN_TABLE_ENABLE, 0x00000000);
    ectx_bind(c, ch, bind, kick_ms);
    if (!ch->errored) {
        NV_SRC("engine/fifo/nv50.c:60 nv50_chan_start");
        nv_mask(c, NV_PFIFO_CHAN_TABLE(ch->id), NV_PFIFO_CHAN_TABLE_ENABLE, NV_PFIFO_CHAN_TABLE_ENABLE);
    }
}

/* gr/nv50.c nv50_gr_object_bind: 16 bytes in the channel, class then zeros. */
static int bind_gr_object(struct nv50_core *c, struct nv50_chan *ch, struct nv50_gpuobj *o, u32 cls)
{
    int r = nv50_gpuobj_new(c, 16, 16, NV_FALSE, &ch->inst, o);
    if (r) return r;
    NV_SRC("engine/gr/nv50.c:50-53 nv50_gr_object_bind");
    nv50_wo32(c, o, 0x00, cls);
    nv50_wo32(c, o, 0x04, 0x00000000);
    nv50_wo32(c, o, 0x08, 0x00000000);
    nv50_wo32(c, o, 0x0c, 0x00000000);
    nv50_instmem_done(c);
    return NV50_OK;
}

/* The graphics objects every channel gets, in Mesa's creation order
 * (nv50/nv50_screen.c nv50_screen_create: M2MF, 2D, 3D). For each, the
 * steps of engine/fifo/uchan.c nvkm_uchan_object_new and _init_0. */
int nv50_gr_bind_classes(struct nv50_core *c, struct nv50_chan *ch)
{
    static const u32 cls[3] = { NV50_CLASS_M2MF, NV50_CLASS_2D, NV84_CLASS_3D };
    static const u32 handle[3] = { NV50_HANDLE_M2MF, NV50_HANDLE_2D, NV50_HANDLE_3D };
    u32 i;
    int r;

    if (!c->gr_ready) return NV50_ERR_HW;
    for (i = 0; i < 3; i++) {
        if (!ch->has_grctx && (r = grctx_new(c, ch)) != NV50_OK) return r;   /* nvkm_chan_cctx_get */
        r = nv50_ramht_add(c, ch, handle[i], NV50_ENGN_GR << 20, bind_gr_object, cls[i]);
        if (r) return r;
        if (!ch->grctx_bound) {   /* nvkm_uchan_object_init_0: first use binds */
            cctx_bind(c, ch, NV_TRUE, 0);
            ch->grctx_bound = NV_TRUE;
        }
    }
    return NV50_OK;
}

/* engine/fifo/uchan.c nvkm_uchan_object_fini_1, last graphics object. */
void nv50_gr_unbind(struct nv50_core *c, struct nv50_chan *ch, u32 kick_ms)
{
    if (!ch->grctx_bound) return;
    cctx_bind(c, ch, NV_FALSE, kick_ms);
    ch->grctx_bound = NV_FALSE;
}

/* ---------------------------------------------------------------- status tables */

/* gr/g84.c nv50_gr_status */
static const struct nv50_bitfield nv50_gr_status[] = {
    { 0x00000001, "BUSY" }, { 0x00000002, "DISPATCH" }, { 0x00000004, "UNK2" },
    { 0x00000008, "UNK3" }, { 0x00000010, "UNK4" }, { 0x00000020, "UNK5" },
    { 0x00000040, "M2MF" }, { 0x00000080, "UNK7" }, { 0x00000100, "CTXPROG" },
    { 0x00000200, "VFETCH" }, { 0x00000400, "CCACHE_PREGEOM" },
    { 0x00000800, "STRMOUT_VATTR_POSTGEOM" }, { 0x00001000, "VCLIP" },
    { 0x00002000, "RATTR_APLANE" }, { 0x00004000, "TRAST" }, { 0x00008000, "CLIPID" },
    { 0x00010000, "ZCULL" }, { 0x00020000, "ENG2D" }, { 0x00040000, "RMASK" },
    { 0x00080000, "TPC_RAST" }, { 0x00100000, "TPC_PROP" }, { 0x00200000, "TPC_TEX" },
    { 0x00400000, "TPC_GEOM" }, { 0x00800000, "TPC_MP" }, { 0x01000000, "ROP" },
    { 0, NULL }
};
/* gr/g84.c nv50_gr_vstatus_0..2 */
static const struct nv50_bitfield nv50_gr_vstatus_0[] = {
    { 0x01, "VFETCH" }, { 0x02, "CCACHE" }, { 0x04, "PREGEOM" }, { 0x08, "POSTGEOM" },
    { 0x10, "VATTR" }, { 0x20, "STRMOUT" }, { 0x40, "VCLIP" }, { 0, NULL }
};
static const struct nv50_bitfield nv50_gr_vstatus_1[] = {
    { 0x01, "TPC_RAST" }, { 0x02, "TPC_PROP" }, { 0x04, "TPC_TEX" }, { 0x08, "TPC_GEOM" },
    { 0x10, "TPC_MP" }, { 0, NULL }
};
static const struct nv50_bitfield nv50_gr_vstatus_2[] = {
    { 0x01, "RATTR" }, { 0x02, "APLANE" }, { 0x04, "TRAST" }, { 0x08, "CLIPID" },
    { 0x10, "ZCULL" }, { 0x20, "ENG2D" }, { 0x40, "RMASK" }, { 0x80, "ROP" }, { 0, NULL }
};

/* gr/g84.c nvkm_gr_vstatus_print: a unit is busy when its 3-bit field is 1 */
static void vstatus_print(int r, const struct nv50_bitfield *units, u32 status)
{
    u32 stat = status, mask = 0;
    char msg[96];
    int i;
    for (i = 0; units[i].name && status; i++) {
        if ((status & 7) == 1)
            mask |= (u32)1 << i;
        status >>= 3;
    }
    nv50_snprintbf(msg, sizeof msg, units, mask);
    os_err("gr: PGRAPH_VSTATUS%d: %08x [%s]", r, stat, msg);
}

/* ---------------------------------------------------------------- TLB flush */

static nv_bool vstatus_idle(u32 tmp)
{
    for (; tmp; tmp >>= 3)
        if ((tmp & 7) == 1)
            return NV_FALSE;
    return NV_TRUE;
}

/* gr/g84.c g84_gr_tlb_flush: stop PGRAPH's FIFO access, wait for idle
 * (2 s), flush VM engine 0, re-enable. */
int nv50_gr_tlb_flush(struct nv50_core *c)
{
    u64 start;
    nv_bool idle, timeout = NV_FALSE;

    NV_SRC_SCOPE("engine/gr/g84.c:128 g84_gr_tlb_flush");
    nv_mask(c, NV_PGRAPH_FIFO_CONTROL, 0x00000001, 0x00000000);
    start = os_time_us();
    do {
        NV_SRC("engine/gr/g84.c:134 g84_gr_tlb_flush");
        idle = vstatus_idle(nv_rd32(c, NV_PGRAPH_VSTATUS_0));
        NV_SRC("engine/gr/g84.c:139 g84_gr_tlb_flush");
        if (idle) idle = vstatus_idle(nv_rd32(c, NV_PGRAPH_VSTATUS_1));
        NV_SRC("engine/gr/g84.c:144 g84_gr_tlb_flush");
        if (idle) idle = vstatus_idle(nv_rd32(c, NV_PGRAPH_VSTATUS_2));
    } while (!idle && !(timeout = (os_time_us() - start > 2000000ull)));

    if (timeout) {
        char status[256];
        u32 tmp;
        os_err("gr: PGRAPH TLB flush idle timeout fail");
        tmp = nv_rd32(c, NV_PGRAPH_STATUS);
        nv50_snprintbf(status, sizeof status, nv50_gr_status, tmp);
        os_err("gr: PGRAPH_STATUS %08x [%s]", tmp, status);
        vstatus_print(0, nv50_gr_vstatus_0, nv_rd32(c, NV_PGRAPH_VSTATUS_0));
        vstatus_print(1, nv50_gr_vstatus_1, nv_rd32(c, NV_PGRAPH_VSTATUS_1));
        vstatus_print(2, nv50_gr_vstatus_2, nv_rd32(c, NV_PGRAPH_VSTATUS_2));
    }

    NV_SRC("engine/gr/g84.c:167 g84_gr_tlb_flush");
    nv_wr32(c, NV_PFB_MMU_TLB_FLUSH, 0x00000001);
    NV_SRC("engine/gr/g84.c:169 g84_gr_tlb_flush");
    if (nv50_wait_eq(c, NV_PFB_MMU_TLB_FLUSH, NV_PFB_MMU_TLB_FLUSH_TRIGGER, 0, 2000))
        os_err("gr: TLB flush did not complete");
    NV_SRC("engine/gr/g84.c:172 g84_gr_tlb_flush");
    nv_mask(c, NV_PGRAPH_FIFO_CONTROL, 0x00000001, 0x00000001);
    NV_SRC_END();
    return timeout ? -16 /* -EBUSY */ : 0;
}

/* ---------------------------------------------------------------- traps */

static const struct nv50_bitfield nv50_mp_exec_errors[] = {
    { 0x01, "STACK_UNDERFLOW" }, { 0x02, "STACK_MISMATCH" }, { 0x04, "QUADON_ACTIVE" },
    { 0x08, "TIMEOUT" }, { 0x10, "INVALID_OPCODE" }, { 0x20, "PM_OVERFLOW" },
    { 0x40, "BREAKPOINT" }, { 0, NULL }
};
static const struct nv50_bitfield nv50_mpc_traps[] = {
    { 0x0000001, "LOCAL_LIMIT_READ" }, { 0x0000010, "LOCAL_LIMIT_WRITE" },
    { 0x0000040, "STACK_LIMIT" }, { 0x0000100, "GLOBAL_LIMIT_READ" },
    { 0x0001000, "GLOBAL_LIMIT_WRITE" }, { 0x0010000, "MP0" }, { 0x0020000, "MP1" },
    { 0x0040000, "GLOBAL_LIMIT_RED" }, { 0x0400000, "GLOBAL_LIMIT_ATOM" },
    { 0x4000000, "MP2" }, { 0, NULL }
};
static const struct nv50_bitfield nv50_tex_traps[] = {
    { 0x00000001, "" }, { 0x00000002, "FAULT" }, { 0x00000004, "STORAGE_TYPE_MISMATCH" },
    { 0x00000008, "LINEAR_MISMATCH" }, { 0x00000020, "WRONG_MEMTYPE" }, { 0, NULL }
};
static const struct nv50_bitfield nv50_gr_trap_m2mf[] = {
    { 0x00000001, "NOTIFY" }, { 0x00000002, "IN" }, { 0x00000004, "OUT" }, { 0, NULL }
};
static const struct nv50_bitfield nv50_gr_trap_vfetch[] = { { 0x00000001, "FAULT" }, { 0, NULL } };
static const struct nv50_bitfield nv50_gr_trap_strmout[] = { { 0x00000001, "FAULT" }, { 0, NULL } };
static const struct nv50_bitfield nv50_gr_trap_ccache[] = { { 0x00000001, "FAULT" }, { 0, NULL } };

/* gr/nv50.c nv50_data_error_names */
static const struct nv50_enum nv50_data_error_names[] = {
    { 0x00000003, "INVALID_OPERATION", NULL }, { 0x00000004, "INVALID_VALUE", NULL },
    { 0x00000005, "INVALID_ENUM", NULL }, { 0x00000008, "INVALID_OBJECT", NULL },
    { 0x00000009, "READ_ONLY_OBJECT", NULL }, { 0x0000000a, "SUPERVISOR_OBJECT", NULL },
    { 0x0000000b, "INVALID_ADDRESS_ALIGNMENT", NULL }, { 0x0000000c, "INVALID_BITFIELD", NULL },
    { 0x0000000d, "BEGIN_END_ACTIVE", NULL }, { 0x0000000e, "SEMANTIC_COLOR_BACK_OVER_LIMIT", NULL },
    { 0x0000000f, "VIEWPORT_ID_NEEDS_GP", NULL }, { 0x00000010, "RT_DOUBLE_BIND", NULL },
    { 0x00000011, "RT_TYPES_MISMATCH", NULL }, { 0x00000012, "RT_LINEAR_WITH_ZETA", NULL },
    { 0x00000015, "FP_TOO_FEW_REGS", NULL }, { 0x00000016, "ZETA_FORMAT_CSAA_MISMATCH", NULL },
    { 0x00000017, "RT_LINEAR_WITH_MSAA", NULL }, { 0x00000018, "FP_INTERPOLANT_START_OVER_LIMIT", NULL },
    { 0x00000019, "SEMANTIC_LAYER_OVER_LIMIT", NULL }, { 0x0000001a, "RT_INVALID_ALIGNMENT", NULL },
    { 0x0000001b, "SAMPLER_OVER_LIMIT", NULL }, { 0x0000001c, "TEXTURE_OVER_LIMIT", NULL },
    { 0x0000001e, "GP_TOO_MANY_OUTPUTS", NULL }, { 0x0000001f, "RT_BPP128_WITH_MS8", NULL },
    { 0x00000021, "Z_OUT_OF_BOUNDS", NULL }, { 0x00000023, "XY_OUT_OF_BOUNDS", NULL },
    { 0x00000024, "VP_ZERO_INPUTS", NULL }, { 0x00000027, "CP_MORE_PARAMS_THAN_SHARED", NULL },
    { 0x00000028, "CP_NO_REG_SPACE_STRIPED", NULL }, { 0x00000029, "CP_NO_REG_SPACE_PACKED", NULL },
    { 0x0000002a, "CP_NOT_ENOUGH_WARPS", NULL }, { 0x0000002b, "CP_BLOCK_SIZE_MISMATCH", NULL },
    { 0x0000002c, "CP_NOT_ENOUGH_LOCAL_WARPS", NULL }, { 0x0000002d, "CP_NOT_ENOUGH_STACK_WARPS", NULL },
    { 0x0000002e, "CP_NO_BLOCKDIM_LATCH", NULL }, { 0x00000031, "ENG2D_FORMAT_MISMATCH", NULL },
    { 0x0000003f, "PRIMITIVE_ID_NEEDS_GP", NULL }, { 0x00000044, "SEMANTIC_VIEWPORT_OVER_LIMIT", NULL },
    { 0x00000045, "SEMANTIC_COLOR_FRONT_OVER_LIMIT", NULL }, { 0x00000046, "LAYER_ID_NEEDS_GP", NULL },
    { 0x00000047, "SEMANTIC_CLIP_OVER_LIMIT", NULL }, { 0x00000048, "SEMANTIC_PTSZ_OVER_LIMIT", NULL },
    { 0, NULL, NULL }
};

/* gr/nv50.c nv50_gr_intr_name */
static const struct nv50_bitfield nv50_gr_intr_name[] = {
    { 0x00000001, "NOTIFY" }, { 0x00000002, "COMPUTE_QUERY" }, { 0x00000010, "ILLEGAL_MTHD" },
    { 0x00000020, "ILLEGAL_CLASS" }, { 0x00000040, "DOUBLE_NOTIFY" },
    { 0x00001000, "CONTEXT_SWITCH" }, { 0x00010000, "BUFFER_NOTIFY" },
    { 0x00100000, "DATA_ERROR" }, { 0x00200000, "TRAP" }, { 0x01000000, "SINGLE_STEP" },
    { 0, NULL }
};

/* gr/nv50.c nv50_gr_trap_prop */
static const struct nv50_bitfield nv50_gr_trap_prop[] = {
    { 0x00000004, "SURF_WIDTH_OVERRUN" }, { 0x00000008, "SURF_HEIGHT_OVERRUN" },
    { 0x00000010, "DST2D_FAULT" }, { 0x00000020, "ZETA_FAULT" }, { 0x00000040, "RT_FAULT" },
    { 0x00000080, "CUDA_FAULT" }, { 0x00000100, "DST2D_STORAGE_TYPE_MISMATCH" },
    { 0x00000200, "ZETA_STORAGE_TYPE_MISMATCH" }, { 0x00000400, "RT_STORAGE_TYPE_MISMATCH" },
    { 0x00000800, "DST2D_LINEAR_MISMATCH" }, { 0x00001000, "RT_LINEAR_MISMATCH" }, { 0, NULL }
};

/* gr/nv50.c nv50_gr_prop_trap */
static void prop_trap(struct nv50_core *c, u32 ustatus_addr, u32 ustatus, u32 tp)
{
    u32 e0c = nv_rd32(c, ustatus_addr + 0x04);
    u32 e10 = nv_rd32(c, ustatus_addr + 0x08);
    u32 e14 = nv_rd32(c, ustatus_addr + 0x0c);
    u32 e18 = nv_rd32(c, ustatus_addr + 0x10);
    u32 e1c = nv_rd32(c, ustatus_addr + 0x14);
    u32 e20 = nv_rd32(c, ustatus_addr + 0x18);
    u32 e24 = nv_rd32(c, ustatus_addr + 0x1c);
    char msg[256];

    /* CUDA memory: l[], g[] or stack. */
    if (ustatus & 0x00000080) {
        if (e18 & 0x80000000) {
            os_err("gr: TRAP_PROP - TP %u - CUDA_FAULT - Global read fault at address %x%08x",
                   tp, e14, e10 | ((e18 >> 24) & 0x1f));
            e18 &= ~0x1f000000;
        } else if (e18 & 0xc) {
            os_err("gr: TRAP_PROP - TP %u - CUDA_FAULT - Global write fault at address %x%08x",
                   tp, e14, e10 | ((e18 >> 7) & 0x1f));
            e18 &= ~0x00000f80;
        } else {
            os_err("gr: TRAP_PROP - TP %u - Unknown CUDA fault at address %x%08x", tp, e14, e10);
        }
        ustatus &= ~0x00000080;
    }
    if (ustatus) {
        nv50_snprintbf(msg, sizeof msg, nv50_gr_trap_prop, ustatus);
        os_err("gr: TRAP_PROP - TP %u - %08x [%s] - Address %x%08x", tp, ustatus, msg, e14, e10);
        nv50_bo_describe_va(c, (u64)e14 << 32 | e10, "gr: TRAP_PROP");   /* ours: kind, compression, tags */
    }
    os_err("gr: TRAP_PROP - TP %u - e0c: %08x, e18: %08x, e1c: %08x, e20: %08x, e24: %08x",
           tp, e0c, e18, e1c, e20, e24);
}

/* gr/nv50.c nv50_gr_mp_trap (chipset < 0xa0 addressing) */
static void mp_trap(struct nv50_core *c, u32 tpid, nv_bool display, nv_bool ack)
{
    u32 units = nv_rd32(c, NV_PBUS_HWUNITS_0);
    u32 addr, mp10, status, pc, oplow, ophigh;
    char msg[128];
    u32 i;
    int mps = 0;
    for (i = 0; i < 4; i++) {
        if (!(units & ((u32)1 << (i + 24))))
            continue;
        addr = 0x408200 + (tpid << 12) + (i << 7);
        mp10 = nv_rd32(c, addr + 0x10);
        status = nv_rd32(c, addr + 0x14);
        if (!status)
            continue;
        if (display) {
            (void)nv_rd32(c, addr + 0x20);
            pc = nv_rd32(c, addr + 0x24);
            oplow = nv_rd32(c, addr + 0x70);
            ophigh = nv_rd32(c, addr + 0x74);
            nv50_snprintbf(msg, sizeof msg, nv50_mp_exec_errors, status);
            os_err("gr: TRAP_MP_EXEC - TP %u MP %u: %08x [%s] at %x warp %u, opcode %08x %08x",
                   tpid, i, status, msg, pc & 0xffffff, pc >> 24, oplow, ophigh);
        }
        if (ack) {
            nv_wr32(c, addr + 0x10, mp10);
            nv_wr32(c, addr + 0x14, 0);
        }
        mps++;
    }
    if (!mps && display)
        os_err("gr: TRAP_MP_EXEC - TP %u: No MPs claiming errors?", tpid);
}

/* gr/nv50.c nv50_gr_tp_trap (chipset < 0xa0: ustatus_old + (i << 12)) */
static void tp_trap(struct nv50_core *c, int type, u32 ustatus_old, nv_bool display, nv_bool ack,
                    const char *name)
{
    u32 units = nv_rd32(c, NV_PBUS_HWUNITS_0);
    u32 i, r, ustatus_addr, ustatus;
    int tps = 0;
    char msg[256];
    for (i = 0; i < 16; i++) {
        if (!(units & ((u32)1 << i)))
            continue;
        ustatus_addr = ustatus_old + (i << 12);
        ustatus = nv_rd32(c, ustatus_addr) & 0x7fffffff;
        if (!ustatus)
            continue;
        tps++;
        switch (type) {
        case 6: /* texture error... unknown for now */
            if (display) {
                os_err("gr: magic set %u:", i);
                for (r = ustatus_addr + 4; r <= ustatus_addr + 0x10; r += 4)
                    os_err("gr: \t%08x: %08x", r, nv_rd32(c, r));
                if (ustatus) {
                    nv50_snprintbf(msg, sizeof msg, nv50_tex_traps, ustatus);
                    os_err("gr: %s - TP%u: %08x [%s]", name, i, ustatus, msg);
                    ustatus = 0;
                }
            }
            break;
        case 7: /* MP error */
            if (ustatus & 0x04030000) {
                mp_trap(c, i, display, ack);
                ustatus &= ~0x04030000;
            }
            if (ustatus && display) {
                nv50_snprintbf(msg, sizeof msg, nv50_mpc_traps, ustatus);
                os_err("gr: %s - TP%u: %08x [%s]", name, i, ustatus, msg);
                ustatus = 0;
            }
            break;
        case 8: /* PROP error */
            if (display)
                prop_trap(c, ustatus_addr, ustatus, i);
            ustatus = 0;
            break;
        default:
            break;
        }
        if (ustatus && display)
            os_err("gr: %s - TP%u: Unhandled ustatus %08x", name, i, ustatus);
        if (ack) nv_wr32(c, ustatus_addr, 0xc0000000);
    }
    if (!tps && display)
        os_warn("gr: %s - No TPs claiming errors?", name);
}

/* gr/nv50.c nv50_gr_trap_handler. Returns 1 when something is left to
 * report (nouveau's convention), 0 when the trap was fully handled. */
int nv50_gr_trap_handler(struct nv50_core *c, nv_bool display, nv_bool ack, int chid, u64 inst)
{
    u32 status = nv_rd32(c, NV_PGRAPH_TRAP);
    u32 ustatus;
    char msg[128];

    if (!status && display) {
        os_err("gr: TRAP: no units reporting traps?");
        return 1;
    }

    /* DISPATCH: Relays commands to other units and handles NOTIFY, COND,
     * QUERY. If you get a trap from it, the command is still stuck in
     * DISPATCH and you need to do something about it. */
    if (status & 0x001) {
        ustatus = nv_rd32(c, NV_PGRAPH_DISPATCH_TRAP) & 0x7fffffff;
        if (!ustatus && display)
            os_err("gr: TRAP_DISPATCH - no ustatus?");
        if (ack) nv_wr32(c, NV_PGRAPH_FIFO_CONTROL, 0x00000000);

        /* Known to be triggered by screwed up NOTIFY and COND... */
        if (ustatus & 0x00000001) {
            u32 addr = nv_rd32(c, NV_PGRAPH_DISPATCH_CMD_ADDR);
            u32 subc = (addr & 0x00070000) >> 16;
            u32 mthd = (addr & 0x00001ffc);
            u32 datal = nv_rd32(c, NV_PGRAPH_DISPATCH_CMD_DATA_LOW);
            u32 datah = nv_rd32(c, NV_PGRAPH_DISPATCH_CMD_DATA_HIGH);
            u32 class = nv_rd32(c, NV_PGRAPH_DISPATCH_CTX_SWITCH_1);
            u32 r848 = nv_rd32(c, NV_PGRAPH_DISPATCH_MISC);

            os_err("gr: TRAP DISPATCH_FAULT");
            if (display && (addr & 0x80000000)) {
                os_err("gr: ch %d [%llx] subc %u class %04x mthd %04x data %08x%08x 400808 %08x 400848 %08x",
                       chid, (unsigned long long)inst, subc, class, mthd, datah, datal, addr, r848);
            } else if (display) {
                os_err("gr: no stuck command?");
            }
            if (ack) {
                nv_wr32(c, NV_PGRAPH_DISPATCH_CMD_ADDR, 0);
                nv_wr32(c, NV_PGRAPH_DISPATCH_COND, nv_rd32(c, NV_PGRAPH_DISPATCH_COND) & 3);
                nv_wr32(c, NV_PGRAPH_DISPATCH_MISC, 0);
            }
            ustatus &= ~0x00000001;
        }

        if (ustatus & 0x00000002) {
            u32 addr = nv_rd32(c, NV_PGRAPH_DISPATCH_ST2_ADDR);
            u32 subc = (addr & 0x00070000) >> 16;
            u32 mthd = (addr & 0x00001ffc);
            u32 data = nv_rd32(c, NV_PGRAPH_DISPATCH_ST2_DATA_LOW);
            u32 class = nv_rd32(c, NV_PGRAPH_DISPATCH_CTX_SWITCH_1);

            os_err("gr: TRAP DISPATCH_QUERY");
            if (display && (addr & 0x80000000)) {
                os_err("gr: ch %d [%llx] subc %u class %04x mthd %04x data %08x 40084c %08x",
                       chid, (unsigned long long)inst, subc, class, mthd, data, addr);
            } else if (display) {
                os_err("gr: no stuck command?");
            }
            if (ack) nv_wr32(c, NV_PGRAPH_DISPATCH_ST2_ADDR, 0);
            ustatus &= ~0x00000002;
        }

        if (ustatus && display)
            os_err("gr: TRAP_DISPATCH (unknown %08x)", ustatus);

        if (ack) {
            nv_wr32(c, NV_PGRAPH_DISPATCH_TRAP, 0xc0000000);
            nv_wr32(c, NV_PGRAPH_TRAP, 0x001);
        }
        status &= ~0x001;
        if (!status)
            return 0;
    }

    /* M2MF: Memory to memory copy engine. */
    if (status & 0x002) {
        ustatus = nv_rd32(c, NV_PGRAPH_M2MF_TRAP) & 0x7fffffff;
        if (display) {
            nv50_snprintbf(msg, sizeof msg, nv50_gr_trap_m2mf, ustatus);
            os_err("gr: TRAP_M2MF %08x [%s]", ustatus, msg);
            os_err("gr: TRAP_M2MF %08x %08x %08x %08x", nv_rd32(c, 0x406804), nv_rd32(c, 0x406808),
                   nv_rd32(c, 0x40680c), nv_rd32(c, 0x406810));
        }
        if (ack) {
            /* No sane way found yet -- just reset the bugger. */
            nv_wr32(c, NV_PGRAPH_DISABLE, 2);
            nv_wr32(c, NV_PGRAPH_DISABLE, 0);
            nv_wr32(c, NV_PGRAPH_M2MF_TRAP, 0xc0000000);
            nv_wr32(c, NV_PGRAPH_TRAP, 0x002);
        }
        status &= ~0x002;
    }

    /* VFETCH: Fetches data from vertex buffers. */
    if (status & 0x004) {
        ustatus = nv_rd32(c, NV_PGRAPH_VFETCH_TRAP) & 0x7fffffff;
        if (display) {
            nv50_snprintbf(msg, sizeof msg, nv50_gr_trap_vfetch, ustatus);
            os_err("gr: TRAP_VFETCH %08x [%s]", ustatus, msg);
            os_err("gr: TRAP_VFETCH %08x %08x %08x %08x", nv_rd32(c, 0x400c00), nv_rd32(c, 0x400c08),
                   nv_rd32(c, 0x400c0c), nv_rd32(c, 0x400c10));
        }
        if (ack) {
            nv_wr32(c, NV_PGRAPH_VFETCH_TRAP, 0xc0000000);
            nv_wr32(c, NV_PGRAPH_TRAP, 0x004);
        }
        status &= ~0x004;
    }

    /* STRMOUT: DirectX streamout / OpenGL transform feedback. */
    if (status & 0x008) {
        ustatus = nv_rd32(c, NV_PGRAPH_STRMOUT_TRAP) & 0x7fffffff;
        if (display) {
            nv50_snprintbf(msg, sizeof msg, nv50_gr_trap_strmout, ustatus);
            os_err("gr: TRAP_STRMOUT %08x [%s]", ustatus, msg);
            os_err("gr: TRAP_STRMOUT %08x %08x %08x %08x", nv_rd32(c, 0x401804), nv_rd32(c, 0x401808),
                   nv_rd32(c, 0x40180c), nv_rd32(c, 0x401810));
        }
        if (ack) {
            /* No sane way found yet -- just reset the bugger. */
            nv_wr32(c, NV_PGRAPH_DISABLE, 0x80);
            nv_wr32(c, NV_PGRAPH_DISABLE, 0);
            nv_wr32(c, NV_PGRAPH_STRMOUT_TRAP, 0xc0000000);
            nv_wr32(c, NV_PGRAPH_TRAP, 0x008);
        }
        status &= ~0x008;
    }

    /* CCACHE: Handles code and c[] caches and fills them. */
    if (status & 0x010) {
        ustatus = nv_rd32(c, NV_PGRAPH_CCACHE_TRAP) & 0x7fffffff;
        if (display) {
            nv50_snprintbf(msg, sizeof msg, nv50_gr_trap_ccache, ustatus);
            os_err("gr: TRAP_CCACHE %08x [%s]", ustatus, msg);
            os_err("gr: TRAP_CCACHE %08x %08x %08x %08x %08x %08x %08x",
                   nv_rd32(c, 0x405000), nv_rd32(c, 0x405004), nv_rd32(c, 0x405008),
                   nv_rd32(c, 0x40500c), nv_rd32(c, 0x405010), nv_rd32(c, 0x405014),
                   nv_rd32(c, 0x40501c));
        }
        if (ack) {
            nv_wr32(c, NV_PGRAPH_CCACHE_TRAP, 0xc0000000);
            nv_wr32(c, NV_PGRAPH_TRAP, 0x010);
        }
        status &= ~0x010;
    }

    /* Unknown, not seen yet... 0x402000 is the only trap status reg
     * remaining, so try to handle it anyway. Perhaps related to that
     * unknown DMA slot on tesla? (rnndb: CLIPID trap) */
    if (status & 0x20) {
        ustatus = nv_rd32(c, NV_PGRAPH_CLIPID_TRAP) & 0x7fffffff;
        if (display)
            os_err("gr: TRAP_UNKC04 %08x", ustatus);
        if (ack) nv_wr32(c, NV_PGRAPH_CLIPID_TRAP, 0xc0000000);
        /* no status modifiction on purpose */
    }

    /* TEXTURE: CUDA texturing units */
    if (status & 0x040) {
        tp_trap(c, 6, 0x408900, display, ack, "TRAP_TEXTURE");
        if (ack) nv_wr32(c, NV_PGRAPH_TRAP, 0x040);
        status &= ~0x040;
    }

    /* MP: CUDA execution engines. */
    if (status & 0x080) {
        tp_trap(c, 7, 0x408314, display, ack, "TRAP_MP");
        if (ack) nv_wr32(c, NV_PGRAPH_TRAP, 0x080);
        status &= ~0x080;
    }

    /* PROP: Handles TP-initiated uncached memory accesses: l[], g[],
     * stack, 2d surfaces, render targets. */
    if (status & 0x100) {
        tp_trap(c, 8, 0x408e08, display, ack, "TRAP_PROP");
        if (ack) nv_wr32(c, NV_PGRAPH_TRAP, 0x100);
        status &= ~0x100;
    }

    if (status) {
        if (display)
            os_err("gr: TRAP: unknown %08x", status);
        if (ack) nv_wr32(c, NV_PGRAPH_TRAP, status);
    }
    return 1;
}

/* gr/nv50.c nv50_gr_intr */
void nv50_gr_intr(struct nv50_core *c)
{
    u32 stat = nv_rd32(c, NV_PGRAPH_INTR);
    u32 inst = nv_rd32(c, NV_PGRAPH_CTXCTL_CUR) & 0x0fffffff;
    u32 addr = nv_rd32(c, NV_PGRAPH_TRAPPED_ADDR);
    u32 subc = (addr & 0x00070000) >> 16;
    u32 mthd = (addr & 0x00001ffc);
    u32 data = nv_rd32(c, NV_PGRAPH_TRAPPED_DATA_LOW);
    u32 class = nv_rd32(c, NV_PGRAPH_DISPATCH_CTX_SWITCH_1);
    u32 show = stat, show_bitfield = stat;
    const struct nv50_enum *en;
    struct nv50_chan *ch = nv50_chan_by_inst(c, (u64)inst << 12);
    int chid = ch ? (int)ch->id : -1;
    char msg[160];

    c->gr_intrs++;
    if (show & 0x00100000) {
        u32 ecode = nv_rd32(c, NV_PGRAPH_DATA_ERROR);
        en = nv50_enum_find(nv50_data_error_names, ecode);
        os_err("gr: DATA_ERROR %08x [%s]", ecode, en ? en->name : "");
        show_bitfield &= ~0x00100000;
    }

    if (stat & 0x00200000) {
        if (!nv50_gr_trap_handler(c, show ? NV_TRUE : NV_FALSE, NV_TRUE, chid, (u64)inst << 12))
            show &= ~0x00200000;
        show_bitfield &= ~0x00200000;
    }

    nv_wr32(c, NV_PGRAPH_INTR, stat);
    nv_wr32(c, NV_PGRAPH_FIFO_CONTROL, 0x00010001);

    if (show) {
        show &= show_bitfield;
        nv50_snprintbf(msg, sizeof msg, nv50_gr_intr_name, show);
        os_err("gr: %08x [%s] ch %d [%llx] subc %u class %04x mthd %04x data %08x",
               stat, msg, chid, (unsigned long long)inst << 12, subc, class, mthd, data);
    }

    if (nv_rd32(c, NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0) & 0x80000000u)
        nv_wr32(c, NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0,
                nv_rd32(c, NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0) & ~0x80000000u);
}

/* For the hang dump: PGRAPH status the way g84_gr_tlb_flush prints it on a
 * timeout, then the trap decode without acknowledging anything. */
void nv50_gr_dump(struct nv50_core *c)
{
    char status[256];
    u32 tmp = nv_rd32(c, NV_PGRAPH_STATUS);
    u32 inst = nv_rd32(c, NV_PGRAPH_CTXCTL_CUR) & 0x0fffffff;
    struct nv50_chan *ch = nv50_chan_by_inst(c, (u64)inst << 12);

    nv50_snprintbf(status, sizeof status, nv50_gr_status, tmp);
    os_err("gr: PGRAPH_STATUS %08x [%s]", tmp, status);
    vstatus_print(0, nv50_gr_vstatus_0, nv_rd32(c, NV_PGRAPH_VSTATUS_0));
    vstatus_print(1, nv50_gr_vstatus_1, nv_rd32(c, NV_PGRAPH_VSTATUS_1));
    vstatus_print(2, nv50_gr_vstatus_2, nv_rd32(c, NV_PGRAPH_VSTATUS_2));
    tmp = nv_rd32(c, NV_PGRAPH_INTR);
    nv50_snprintbf(status, sizeof status, nv50_gr_intr_name, tmp);
    os_err("gr: PGRAPH_INTR %08x [%s] ctx %llx (ch %d) trapped %08x/%08x class %04x", tmp, status,
           (unsigned long long)inst << 12, ch ? (int)ch->id : -1, nv_rd32(c, NV_PGRAPH_TRAPPED_ADDR),
           nv_rd32(c, NV_PGRAPH_TRAPPED_DATA_LOW), nv_rd32(c, NV_PGRAPH_DISPATCH_CTX_SWITCH_1));
    if (nv_rd32(c, NV_PGRAPH_TRAP))
        nv50_gr_trap_handler(c, NV_TRUE, NV_FALSE, ch ? (int)ch->id : -1, (u64)inst << 12);
}
