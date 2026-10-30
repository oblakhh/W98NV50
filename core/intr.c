/*
 * intr.c - interrupt dispatch and hang diagnostics.
 *
 * Phase 1. nvkm/subdev/mc/nv50.c has the PMC source table; each engine's
 * intr handler (fifo/nv50.c nv50_fifo_intr, gr/nv50.c nv50_gr_intr,
 * fb/nv50.c nv50_fb_intr for VM faults) decodes and clears its own status.
 * Under VFIO, INTx stays masked until this handler returns, so every
 * pending source must be cleared here or the line wedges.
 */
#include "nv50core/core.h"
#include "hw/nv50_regs.h"

static void intr_handler(void *ctx)
{
    struct nv50_core *c = (struct nv50_core *)ctx;
    u32 handled = NV_PMC_INTR_HOST_PFIFO | NV_PMC_INTR_HOST_PGRAPH | NV_PMC_INTR_HOST_PTIMER;
    /* PMC_INTR_HOST is the pending-source summary; PMC_INTR_EN_HOST only
     * has the HARDWARE/SOFTWARE master enables (rnndb bus/pmc.xml), so it
     * cannot be used as a per-source mask. */
    u32 stat = nv_rd32(c, NV_PMC_INTR_HOST);
    if (!(nv_rd32(c, NV_PMC_INTR_EN_HOST) & NV_PMC_INTR_EN_HOST_HARDWARE)) return;
    if (stat & NV_PMC_INTR_HOST_PFIFO)  { os_dbg("PFIFO intr %08x", nv_rd32(c, NV_PFIFO_INTR));  nv_wr32(c, NV_PFIFO_INTR, 0xffffffffu); }
    if (stat & NV_PMC_INTR_HOST_PGRAPH) { os_dbg("PGRAPH intr %08x", nv_rd32(c, NV_PGRAPH_INTR)); nv_wr32(c, NV_PGRAPH_INTR, 0xffffffffu); }
    if (stat & NV_PMC_INTR_HOST_PTIMER) { nv_wr32(c, NV_PTIMER_INTR, 0xffffffffu); }
    if (stat & ~handled) {
        /* Phase 1: route the rest to their engines (nvkm/subdev/mc/g84.c
         * g84_mc_intrs). Until then there is no per-source mask at PMC
         * level, so drop the hardware master enable rather than let a
         * level-triggered source wedge the line. */
        os_warn("unhandled PMC intr %08x, disabling PMC interrupts", stat & ~handled);
        nv_wr32(c, NV_PMC_INTR_EN_HOST, 0);
        c->have_irq = NV_FALSE;   /* fences fall back to polling */
    }
}

int nv50_intr_init(struct nv50_core *c)
{
    nv_wr32(c, NV_PMC_INTR_EN_HOST, 0);
    if (os_irq_hook(intr_handler, c)) {
        os_warn("no IRQ; fences will poll only");
        c->have_irq = NV_FALSE;
        return NV50_OK;
    }
    c->have_irq = NV_TRUE;
    nv_wr32(c, NV_PMC_INTR_EN_HOST, NV_PMC_INTR_EN_HOST_HARDWARE);   /* per-engine enables come with fifo/gr init */
    return NV50_OK;
}

void nv50_intr_fini(struct nv50_core *c)
{
    if (c->bar0.cpu) nv_wr32(c, NV_PMC_INTR_EN_HOST, 0);
    os_irq_unhook();
    c->have_irq = NV_FALSE;
}

void nv50_dump_hang_state(struct nv50_core *c, u32 chan)
{
    os_err("--- hang state, channel %u ---", chan);
    os_err("PMC_INTR   %08x  EN %08x", nv_rd32(c, NV_PMC_INTR_HOST), nv_rd32(c, NV_PMC_INTR_EN_HOST));
    os_err("PFIFO_INTR %08x", nv_rd32(c, NV_PFIFO_INTR));
    /* CTXCTL_CUR (0x40032c) is the current context: nouveau gr/nv50.c
     * nv50_gr_intr() reads it as the channel instance (& 0x0fffffff). */
    os_err("PGRAPH_INTR %08x STATUS %08x TRAP %08x CTX %08x",
           nv_rd32(c, NV_PGRAPH_INTR), nv_rd32(c, NV_PGRAPH_STATUS),
           nv_rd32(c, NV_PGRAPH_TRAP), nv_rd32(c, NV_PGRAPH_CTXCTL_CUR));
    os_err("PFB_VM_FAULT %08x DATA %08x", nv_rd32(c, NV_PFB_MMU_VM_FAULT), nv_rd32(c, NV_PFB_MMU_VM_FAULT_DATA));
    if (chan && chan < NV50_MAX_CHANNELS && c->chans[chan].user) {
        os_err("IB_GET %08x IB_PUT %08x (sw put %08x)",
               *(volatile u32 *)(c->chans[chan].user + NV50_CHAN_IB_GET),
               *(volatile u32 *)(c->chans[chan].user + NV50_CHAN_IB_PUT),
               c->chans[chan].ib_put);
    }
    /* Phase 1: decode PGRAPH trap units (gr/nv50.c nv50_gr_trap_handler)
     * and dump the faulting method/data from PFIFO cache for the channel. */
}
