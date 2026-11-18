/* SPDX-License-Identifier: MIT */
/*
 * simgpu.c - device creation, BAR0 MMIO dispatch, PMC, PBUS, PTIMER, PFB,
 * PROM, the PMEM (PRAMIN) window, virtual time and observation.
 *
 * Sources: envytools docs/hw/bus/pmc.rst, ptimer.rst, bars.rst; rnndb
 * bus/pmc.xml, bus/pbus.xml, bus/ptimer.xml, memory/g80_pfb.xml (through
 * the generated core/hw/nv50_regs.h).
 */
#include "sg_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define BAR0_SIZE 0x01000000u   /* bars.rst: "a 16MB area of memory" */

/* ------------------------------------------------------------ events */

void sg_emit(struct simgpu *g, u32 kind, u32 a, u32 b, u32 c, u32 d, const char *what)
{
    struct simgpu_event e;
    e.seq = g->seq++;
    e.kind = kind;
    e.a = a; e.b = b; e.c = c; e.d = d;
    e.what = what;
    if (g->obs)
        g->obs(g->obs_ctx, &e);
}

void sg_error(struct simgpu *g, u32 code, u32 b, u32 c, u32 d, const char *what)
{
    g->errors++;
    g->last_error = what;
    if (g->log >= 1)
        fprintf(stderr, "simgpu: ERROR %u: %s (0x%x 0x%x 0x%x)\n", code, what, b, c, d);
    sg_emit(g, SIMGPU_EV_ERROR, code, b, c, d, what);
}

void sg_warn(struct simgpu *g, u32 code, u32 b, u32 c, u32 d, const char *what)
{
    g->warns++;
    if (g->log >= 2 && g->warns_logged < 50) {
        g->warns_logged++;
        fprintf(stderr, "simgpu: warning %u: %s (0x%x 0x%x 0x%x)\n", code, what, b, c, d);
    }
    sg_emit(g, SIMGPU_EV_WARN, code, b, c, d, what);
}

/* ------------------------------------------------------------ time */

/* ptimer.rst: the counter is "embedded in bits 5-60 of a 64-bit number";
 * TIME_LOW bits 0-4 and TIME_HIGH bits 29-31 read 0. The model counts
 * virtual nanoseconds and ignores CLOCK_DIV/CLOCK_MUL/CLOCK_SOURCE (it
 * behaves as if the driver had programmed a 1 ns tick). */
u64 sg_ptimer(const struct simgpu *g)
{
    return g->now & 0x1fffffffffffffe0ull;
}

static void advance(struct simgpu *g, u64 ns)
{
    u64 old = sg_ptimer(g);
    u64 nw;
    g->now += ns;
    nw = sg_ptimer(g);
    /* ALARM: "triggered whenever value of ALARM register is equal to value
     * of TIME_LOW register" (bits 5-31). Fire when TIME_LOW passes it. */
    if (nw != old) {
        u32 delta = (u32)(g->timer_alarm - (u32)old);
        if (nw - old >= 0x100000000ull || (delta != 0 && delta <= (u32)(nw - old)))
            g->timer_intr |= NV_PTIMER_INTR_ALARM;
    }
}

/* ------------------------------------------------------------ interrupts */

static u32 pmc_intr(const struct simgpu *g)
{
    u32 v = g->pmc_intr_sw;
    if (sg_fifo_line(g))
        v |= NV_PMC_INTR_HOST_PFIFO;
    if (sg_gr_line(g))
        v |= NV_PMC_INTR_HOST_PGRAPH;
    if (g->timer_intr & g->timer_intr_en)
        v |= NV_PMC_INTR_HOST_PTIMER;
    if (g->pbus_intr & g->pbus_intr_en)
        v |= NV_PMC_INTR_HOST_PBUS;
    return v;
}

/* pmc.rst INTR_ENABLE_HOST: bit 0 enables bits 0-30, bit 1 bit 31. */
int simgpu_irq_line(struct simgpu *g)
{
    u32 v = pmc_intr(g);
    return ((g->pmc_intr_en & NV_PMC_INTR_EN_HOST_HARDWARE) && (v & 0x7fffffffu)) ||
           ((g->pmc_intr_en & NV_PMC_INTR_EN_HOST_SOFTWARE) && (v & 0x80000000u));
}

/* ------------------------------------------------------------ units */

static int in(u32 off, u32 base, u32 len) { return off - base < len; }

static int unit_modelled(u32 off)
{
    return in(off, NV_PMC, 0x1000) ||
           in(off, NV_PBUS, 0x1000) ||
           in(off, NV_PFIFO, 0x2000) ||       /* incl. CACHE1 */
           in(off, NV_PTIMER, 0x1000) ||
           in(off, NV_PFIFO_FLUSH, NV_PFIFO_FLUSH__ESIZE) ||
           in(off, NV_PFB, 0x1000) ||
           in(off, NV_PROM, NV_PROM__LEN) ||
           in(off, NV_PGRAPH, 0x10000) ||     /* plain storage + modelled regs */
           in(off, 0x610000, 0x10000) ||      /* PDISPLAY (no base name generated): storage only */
           in(off, NV_PMEM, NV_PMEM__LEN) ||
           in(off, NV_USER_DMA(0), NV_USER_DMA__LEN * NV_USER_DMA__ESIZE);
}

static int fifo_off(u32 off)
{
    return in(off, NV_PFIFO, 0x2000) || in(off, NV_USER_DMA(0), NV_USER_DMA__LEN * NV_USER_DMA__ESIZE) || in(off, NV_PFIFO_FLUSH, NV_PFIFO_FLUSH__ESIZE);
}

static int engine_disabled(struct simgpu *g, u32 off)
{
    if (fifo_off(off) && !(g->pmc_enable & NV_PMC_ENABLE_PFIFO))
        return 1;
    if (in(off, NV_PGRAPH, 0x10000) && !(g->pmc_enable & NV_PMC_ENABLE_PGRAPH))
        return 1;
    return 0;
}

static void pmc_enable_write(struct simgpu *g, u32 v)
{
    u32 off_bits = g->pmc_enable & ~v;
    g->pmc_enable = v;
    /* pmc.rst: "Most engines disappear from MMIO space and reset to
     * default state when disabled." */
    if (off_bits & NV_PMC_ENABLE_PFIFO)
        sg_fifo_reset(g);
    if (off_bits & NV_PMC_ENABLE_PGRAPH)
        sg_gr_reset(g);
}

static u64 pmem_base(const struct simgpu *g, u32 *tgt)
{
    *tgt = (g->host_pmem & NV_PBUS_HOST_MEM_PMEM_TARGET__MASK) >> NV_PBUS_HOST_MEM_PMEM_TARGET__SHIFT;
    return (u64)((g->host_pmem & NV_PBUS_HOST_MEM_PMEM_OFFSET__MASK) >> NV_PBUS_HOST_MEM_PMEM_OFFSET__SHIFT)
           << NV_PBUS_HOST_MEM_PMEM_OFFSET__SHR;
}

static void readonly(struct simgpu *g, u32 off, u32 v)
{
    sg_error(g, SIMGPU_ERR_MMIO_READONLY, off, v, 0, "write to a read-only register");
}

static u32 mmio_read(struct simgpu *g, u32 off)
{
    u32 tgt;
    if (g->strict && !unit_modelled(off))
        sg_error(g, SIMGPU_ERR_MMIO_UNMODELLED, off, 0, 0, "read of an unmodelled MMIO offset");
    if (engine_disabled(g, off)) {
        sg_error(g, SIMGPU_ERR_MMIO_DISABLED, off, g->pmc_enable, 0,
                 "MMIO read of an engine that PMC_ENABLE has disabled");
        return 0;
    }
    if (in(off, NV_PMEM, NV_PMEM__LEN)) {
        u64 b = pmem_base(g, &tgt);
        return sg_inst_rd32(g, tgt, b + (off - NV_PMEM));
    }
    if (in(off, NV_PROM, NV_PROM__LEN)) {
        u32 o = off - NV_PROM, v = 0, i;
        for (i = 0; i < 4; i++)
            if (o + i < g->rom_len)
                v |= (u32)g->rom[o + i] << (8 * i);
        return v;
    }
    if (in(off, NV_PFIFO, 0x2000))
        return sg_fifo_rd(g, off);
    if (in(off, NV_USER_DMA(0), NV_USER_DMA__LEN * NV_USER_DMA__ESIZE))
        return sg_user_rd(g, off);
    if (in(off, NV_PGRAPH, 0x10000))
        return sg_gr_rd(g, off);

    switch (off) {
    case NV_PMC_ID:
        /* pmc.rst/rnndb: CHIPSET 28:20 (rnndb) / GPU id 27:20 (pmc.rst).
         * DEVICE_ID, STEPPING, FOUNDRY: no source gives the GTS 250's, 0. */
        return (g->chipset << NV_PMC_ID_CHIPSET__SHIFT) & NV_PMC_ID_CHIPSET__MASK;
    case NV_PMC_ENDIAN:
        return 0;   /* little endian; pmc.rst: reads 0 in little-endian mode */
    case NV_PMC_INTR_HOST:
        return pmc_intr(g);
    case NV_PMC_INTR_EN_HOST:
        return g->pmc_intr_en;
    case NV_PMC_INTR_LN_HOST:
        /* pmc.rst: "On NV1:GF100, 0 if the output line is active, 1 if inactive." */
        return simgpu_irq_line(g) ? 0 : 1;
    case NV_PMC_ENABLE:
        return g->pmc_enable;
    case NV_PBUS_INTR:
        return g->pbus_intr;
    case NV_PBUS_INTR_EN:
        return g->pbus_intr_en;
    case NV_PBUS_HWUNITS_0:
        return g->hwunits;
    case NV_PBUS_HOST_MEM_PMEM:
        return g->host_pmem;
    case NV_PBUS_HOST_MEM_CHAN:
        return g->host_chan_bar;
    case NV_PBUS_HOST_MEM_BAR1:
        return g->host_bar[0];
    case NV_PBUS_HOST_MEM_BAR3:
        return g->host_bar[1];
    case NV_PBUS_HOST_MEM_PEEPHOLE:
        return g->host_peep;
    case NV_PTIMER_INTR:
        return g->timer_intr;
    case NV_PTIMER_INTR_EN:
        return g->timer_intr_en;
    case NV_PTIMER_TIME_LOW:
        return (u32)sg_ptimer(g);
    case NV_PTIMER_TIME_HIGH:
        return (u32)(sg_ptimer(g) >> 32);
    case NV_PTIMER_ALARM:
        return g->timer_alarm;
    case NV_PFIFO_FLUSH_FLUSH_CTRL:
        return 0;   /* flushes complete at once: TRIGGER and BUSY read 0 */
    case NV_PFB_MEM_AMOUNT:
        /* rnndb MEM_AMOUNT: LOW = bits 31:12 in place, HIGH bit 0 = size bit 32 */
        return (u32)(g->vram_size & NV_PFB_MEM_AMOUNT_LOW__MASK) | (u32)((g->vram_size >> 32) & 1);
    case NV_PFB_MMU_TLB_FLUSH:
        return g->regs[off >> 2] & ~NV_PFB_MMU_TLB_FLUSH_TRIGGER;
    case NV_PFB_MMU_VM_FAULT:
        return g->fault_ctl | (g->fault_pending ? 0x80000000u : 0);
    case NV_PFB_MMU_VM_FAULT + 4: {         /* VM_FAULT_DATA */
        u32 idx = (g->fault_ctl & NV_PFB_MMU_VM_FAULT_INDEX__MASK) >> NV_PFB_MMU_VM_FAULT_INDEX__SHIFT;
        return idx < 6 ? g->fault_words[idx] : 0;
    }
    default:
        return g->regs[off >> 2];
    }
}

static void mmio_write(struct simgpu *g, u32 off, u32 v)
{
    u32 tgt;
    if (g->strict && !unit_modelled(off))
        sg_error(g, SIMGPU_ERR_MMIO_UNMODELLED, off, v, 0, "write to an unmodelled MMIO offset");
    if (engine_disabled(g, off)) {
        sg_error(g, SIMGPU_ERR_MMIO_DISABLED, off, v, g->pmc_enable,
                 "MMIO write to an engine that PMC_ENABLE has disabled");
        return;
    }
    if (in(off, NV_PMEM, NV_PMEM__LEN)) {
        u64 b = pmem_base(g, &tgt);
        sg_inst_wr32(g, tgt, b + (off - NV_PMEM), v);
        return;
    }
    if (in(off, NV_PROM, NV_PROM__LEN)) {
        readonly(g, off, v);
        return;
    }
    if (in(off, NV_PFIFO, 0x2000)) {
        sg_fifo_wr(g, off, v);
        return;
    }
    if (in(off, NV_USER_DMA(0), NV_USER_DMA__LEN * NV_USER_DMA__ESIZE)) {
        sg_user_wr(g, off, v);
        return;
    }
    if (in(off, NV_PGRAPH, 0x10000)) {
        sg_gr_wr(g, off, v);
        return;
    }

    switch (off) {
    case NV_PMC_ID:
    case NV_PMC_BOOT_2:
    case NV_PMC_INTR_LN_HOST:
    case NV_PFB_MEM_AMOUNT:
    case NV_PFB_MMU_VM_FAULT + 4:
        readonly(g, off, v);
        return;
    case NV_PMC_ENDIAN:
        if (v & 0x01000000u)
            sg_warn(g, SIMGPU_ERR_UNMODELLED, off, v, 0, "PMC_ENDIAN flip: big-endian mode is not modelled");
        return;
    case NV_PMC_INTR_HOST:
        /* pmc.rst: "Bits 0-30 are read-only, bit 31 can be written to
         * set/clear the software interrupt." */
        g->pmc_intr_sw = v & NV_PMC_INTR_HOST_SOFTWARE;
        return;
    case NV_PMC_INTR_EN_HOST:
        g->pmc_intr_en = v & (NV_PMC_INTR_EN_HOST_HARDWARE | NV_PMC_INTR_EN_HOST_SOFTWARE);
        return;
    case NV_PMC_ENABLE:
        pmc_enable_write(g, v);
        return;
    case NV_PMC_VRAM_HIDE_LOW:
        if (v & NV_PMC_VRAM_HIDE_LOW_ENABLE)
            sg_warn(g, SIMGPU_ERR_UNMODELLED, off, v, 0, "VRAM hidden area is not modelled");
        break;
    case NV_PBUS_INTR:
        g->pbus_intr &= ~v;
        return;
    case NV_PBUS_INTR_EN:
        g->pbus_intr_en = v;
        return;
    case NV_PBUS_INTR_USER0_TRIGGER:
        /* rnndb: INTR_USER0_TRIGGER next to INTR.USER (bit 26); the model
         * reads the name as "a write raises PBUS.INTR.USER". */
        g->pbus_intr |= NV_PBUS_INTR_USER;
        return;
    case NV_PBUS_HWUNITS_0:
        sg_warn(g, SIMGPU_ERR_UNMODELLED, off, v, 0, "write to PBUS.HWUNITS_0 ignored (unit fuses)");
        return;
    case NV_PBUS_HOST_MEM_PMEM:
        g->host_pmem = v;
        return;
    case NV_PBUS_HOST_MEM_CHAN:
        /* rnndb: CHAN (g80_channel) + WHICH: 0 PEEPHOLE, 1 BAR */
        if ((v & NV_PBUS_HOST_MEM_CHAN_WHICH__MASK) == NV_PBUS_HOST_MEM_CHAN_WHICH_BAR) {
            g->host_chan_bar = v & NV_PBUS_HOST_MEM_CHAN_CHAN__MASK;
            if (sg_desc_tgt(v) == SG_TGT_BAD)
                sg_error(g, SIMGPU_ERR_BAD_TARGET, off, v, 0, "BAR channel descriptor target 1");
            sg_bar_remap(g, 0);
            sg_bar_remap(g, 1);
        } else {
            g->host_chan_peep = v & NV_PBUS_HOST_MEM_CHAN_CHAN__MASK;
        }
        return;
    case NV_PBUS_HOST_MEM_BAR1:
        g->host_bar[0] = v;
        sg_bar_remap(g, 0);
        return;
    case NV_PBUS_HOST_MEM_BAR3:
        g->host_bar[1] = v;
        sg_bar_remap(g, 1);
        return;
    case NV_PBUS_HOST_MEM_PEEPHOLE:
        g->host_peep = v;
        if (v & NV_PBUS_HOST_MEM_PEEPHOLE_MODE__MASK)
            sg_warn(g, SIMGPU_ERR_UNMODELLED, off, v, 0, "PEEPHOLE is not modelled");
        return;
    case NV_PTIMER_INTR:
        g->timer_intr &= ~v;   /* ptimer.rst: write 1 to clear */
        return;
    case NV_PTIMER_INTR_EN:
        g->timer_intr_en = v & NV_PTIMER_INTR_EN_ALARM;
        return;
    case NV_PTIMER_TIME_LOW:
        g->now = (g->now & ~(u64)0xffffffffu) | (v & ~0x1fu);
        return;
    case NV_PTIMER_TIME_HIGH:
        g->now = (g->now & 0xffffffffu) | (u64)(v & 0x1fffffffu) << 32;
        return;
    case NV_PTIMER_ALARM:
        g->timer_alarm = v & ~0x1fu;
        return;
    case NV_PFIFO_FLUSH_FLUSH_CTRL:
        return;     /* the model has no write-post caches: flush is a no-op */
    case NV_PFB_MMU_TLB_FLUSH:
        /* g80-vm.rst "TLB flushes": write engine << 16 | 1, bit 0 auto-resets. */
        g->regs[off >> 2] = v & ~NV_PFB_MMU_TLB_FLUSH_TRIGGER;
        if (v & NV_PFB_MMU_TLB_FLUSH_TRIGGER) {
            u32 eng = (v & NV_PFB_MMU_TLB_FLUSH_ENGINE__MASK) >> NV_PFB_MMU_TLB_FLUSH_ENGINE__SHIFT;
            sg_tlb_flush(g, eng);
            if (eng == NV_G80_VM_ENGINE_BAR) {
                sg_bar_remap(g, 0);
                sg_bar_remap(g, 1);
            }
        }
        return;
    case NV_PFB_MMU_VM_FAULT:
        /* model follows nouveau here: nvkm/subdev/fb/nv50.c:nv50_fb_intr
         * (write INDEX to select a record word, write PENDING to ack), no
         * independent source. */
        g->fault_ctl = v & 0x07ffffffu;
        if (v & 0x80000000u)
            g->fault_pending = 0;
        return;
    default:
        break;
    }
    g->regs[off >> 2] = v;
}

/* ------------------------------------------------------------ API */

static void run_if_auto(struct simgpu *g)
{
    if (g->autorun && !g->in_run)
        sg_fifo_run(g, 1u << 20);
}

u32 simgpu_rd32(struct simgpu *g, u32 off)
{
    u32 v;
    advance(g, g->step);
    off &= BAR0_SIZE - 1;
    if (off & 3) {
        sg_error(g, SIMGPU_ERR_MMIO_ALIGN, off, 0, 0, "unaligned 32-bit MMIO read");
        off &= ~3u;
    }
    run_if_auto(g);     /* the GPU ran while the CPU was away: a poll sees progress */
    v = mmio_read(g, off);
    sg_emit(g, SIMGPU_EV_MMIO_RD, off, v, 0, 0, NULL);
    run_if_auto(g);
    return v;
}

void simgpu_wr32(struct simgpu *g, u32 off, u32 v)
{
    advance(g, g->step);
    off &= BAR0_SIZE - 1;
    if (off & 3) {
        sg_error(g, SIMGPU_ERR_MMIO_ALIGN, off, v, 0, "unaligned 32-bit MMIO write");
        off &= ~3u;
    }
    sg_emit(g, SIMGPU_EV_MMIO_WR, off, v, 0, 0, NULL);
    mmio_write(g, off, v);
    run_if_auto(g);
}

/* Byte accesses: real bytes in PROM and PMEM; elsewhere a byte lane of
 * the plain register storage (VGA alias areas etc.). */
u8 simgpu_rd08(struct simgpu *g, u32 off)
{
    u8 v;
    u32 tgt;
    advance(g, g->step);
    off &= BAR0_SIZE - 1;
    if (g->strict && !unit_modelled(off))
        sg_error(g, SIMGPU_ERR_MMIO_UNMODELLED, off, 0, 0, "read of an unmodelled MMIO offset");
    if (in(off, NV_PROM, NV_PROM__LEN))
        v = off - NV_PROM < g->rom_len ? g->rom[off - NV_PROM] : 0;
    else if (in(off, NV_PMEM, NV_PMEM__LEN)) {
        u64 b = pmem_base(g, &tgt);
        sg_phys_read(g, tgt, b + (off - NV_PMEM), &v, 1);
    } else
        v = ((u8 *)g->regs)[off];
    sg_emit(g, SIMGPU_EV_MMIO_RD, off, v, 1, 0, NULL);
    run_if_auto(g);
    return v;
}

void simgpu_wr08(struct simgpu *g, u32 off, u8 v)
{
    u32 tgt;
    advance(g, g->step);
    off &= BAR0_SIZE - 1;
    sg_emit(g, SIMGPU_EV_MMIO_WR, off, v, 1, 0, NULL);
    if (g->strict && !unit_modelled(off))
        sg_error(g, SIMGPU_ERR_MMIO_UNMODELLED, off, v, 0, "write to an unmodelled MMIO offset");
    if (in(off, NV_PROM, NV_PROM__LEN))
        readonly(g, off, v);
    else if (in(off, NV_PMEM, NV_PMEM__LEN)) {
        u64 b = pmem_base(g, &tgt);
        sg_phys_write(g, tgt, b + (off - NV_PMEM), &v, 1);
    } else if (in(off, NV_PMC, 0x10000) || in(off, NV_PFIFO, 0x2000) || in(off, NV_PFB, 0x1000) ||
               in(off, NV_PGRAPH, 0x10000) || in(off, NV_USER_DMA(0), NV_USER_DMA__LEN * NV_USER_DMA__ESIZE)) {
        sg_error(g, SIMGPU_ERR_MMIO_ALIGN, off, v, 0, "8-bit write to a 32-bit register unit");
    } else
        ((u8 *)g->regs)[off] = v;
    run_if_auto(g);
}

static void default_rom(struct simgpu *g)
{
    static u8 img[512];
    u32 i, sum = 0;
    memset(img, 0, sizeof(img));
    img[0] = 0x55; img[1] = 0xaa; img[2] = 1;  /* PCI expansion ROM header, 1 x 512 bytes */
    for (i = 0; i < sizeof(img) - 1; i++) sum += img[i];
    img[sizeof(img) - 1] = (u8)(0x100 - (sum & 0xff));
    simgpu_set_rom(g, img, sizeof(img));
}

struct simgpu *simgpu_create(const struct simgpu_config *cfg)
{
    struct simgpu *g = calloc(1, sizeof(*g));
    u32 vram_mb, b1, b3;
    if (!g)
        return NULL;
    g->memfd = -1;
    g->chipset = cfg && cfg->chipset ? cfg->chipset : SIMGPU_DEFAULT_CHIPSET;
    g->hwunits = cfg && cfg->hwunits ? cfg->hwunits : SIMGPU_DEFAULT_HWUNITS;
    g->strict = cfg ? cfg->strict : 0;
    vram_mb = cfg && cfg->vram_mb ? cfg->vram_mb : SIMGPU_DEFAULT_VRAM_MB;
    b1 = cfg && cfg->bar1_mb ? cfg->bar1_mb : SIMGPU_DEFAULT_BAR1_MB;
    b3 = cfg && cfg->bar3_mb ? cfg->bar3_mb : SIMGPU_DEFAULT_BAR3_MB;
    if (vram_mb < 2 || vram_mb > 4096 || b1 > 65536 || b3 > 65536)
        goto fail;
    g->vram_size = (u64)vram_mb << 20;
    g->bar_size[0] = (u64)b1 << 20;
    g->bar_size[1] = (u64)b3 << 20;
    g->rsvd_head = 256u << 10;
    g->rsvd_tail = 1u << 20;
    g->log = 1;
    g->step = 1000;
    g->autorun = 1;
    g->gr_cur = -1;
    /* Boot value of PMC_ENABLE: no source gives it. The model starts with
     * the units it implements enabled (as after a VBIOS POST, which must
     * at least run PFB, PTIMER and the display); drivers write it anyway. */
    g->pmc_enable = NV_PMC_ENABLE_PFIFO | NV_PMC_ENABLE_PGRAPH | NV_PMC_ENABLE_PTIMER |
                    NV_PMC_ENABLE_PFB | NV_PMC_ENABLE_PDISPLAY;

    g->regs = mmap(NULL, BAR0_SIZE, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (g->regs == MAP_FAILED) {
        g->regs = NULL;
        goto fail;
    }
    g->memfd = memfd_create("simgpu-vram", MFD_CLOEXEC);
    if (g->memfd < 0 || ftruncate(g->memfd, (off_t)g->vram_size) != 0)
        goto fail;
    g->vram = mmap(NULL, g->vram_size, PROT_READ | PROT_WRITE, MAP_SHARED, g->memfd, 0);
    if (g->vram == MAP_FAILED) {
        g->vram = NULL;
        goto fail;
    }
    if (sg_bar_init(g))
        goto fail;
    sg_fifo_reset(g);
    sg_gr_reset(g);
    default_rom(g);
    return g;
fail:
    simgpu_destroy(g);
    return NULL;
}

void simgpu_destroy(struct simgpu *g)
{
    if (!g)
        return;
    sg_bar_fini(g);
    sg_fifo_free(g);
    if (g->vram)
        munmap(g->vram, g->vram_size);
    if (g->memfd >= 0)
        close(g->memfd);
    if (g->regs)
        munmap(g->regs, BAR0_SIZE);
    free(g->sys);
    free(g->rom);
    free(g);
}

volatile u8 *simgpu_bar(struct simgpu *g, int bar, u64 *size)
{
    int i = bar == 1 ? 0 : bar == 3 ? 1 : -1;
    if (i < 0)
        return NULL;
    if (size)
        *size = g->bar_size[i];
    return g->bar_cpu[i];
}

u8 *simgpu_vram(struct simgpu *g, u64 *size)
{
    if (size)
        *size = g->vram_size;
    return g->vram;
}

int simgpu_sysmem_add(struct simgpu *g, u64 bus, void *host, u64 size)
{
    u32 i;
    if (!host || !size || bus + size < bus)
        return -1;
    for (i = 0; i < g->nsys; i++)
        if (bus < g->sys[i].bus + g->sys[i].size && g->sys[i].bus < bus + size)
            return -1;
    if (g->nsys == g->capsys) {
        u32 cap = g->capsys ? g->capsys * 2 : 16;
        struct sg_sysmem *n = realloc(g->sys, cap * sizeof(*n));
        if (!n)
            return -1;
        g->sys = n;
        g->capsys = cap;
    }
    g->sys[g->nsys].bus = bus;
    g->sys[g->nsys].size = size;
    g->sys[g->nsys].host = host;
    g->nsys++;
    return 0;
}

void simgpu_sysmem_remove(struct simgpu *g, u64 bus)
{
    u32 i;
    for (i = 0; i < g->nsys; i++)
        if (g->sys[i].bus == bus) {
            g->sys[i] = g->sys[--g->nsys];
            return;
        }
}

void simgpu_set_autorun(struct simgpu *g, int on)
{
    g->autorun = !!on;
}

u32 simgpu_step(struct simgpu *g, u32 budget)
{
    if (g->in_run)
        return 0;
    return sg_fifo_run(g, budget);
}

void simgpu_observe(struct simgpu *g, simgpu_observer fn, void *ctx)
{
    g->obs = fn;
    g->obs_ctx = ctx;
}

u32 simgpu_error_count(const struct simgpu *g) { return g->errors; }
u32 simgpu_warn_count(const struct simgpu *g) { return g->warns; }
const char *simgpu_last_error(const struct simgpu *g) { return g->last_error; }
void simgpu_set_log(struct simgpu *g, int level) { g->log = level; }

void simgpu_set_rom(struct simgpu *g, const void *img, u32 len)
{
    u8 *n;
    if (!img && len)
        return;     /* no image to copy: keep the current one */
    if (len > NV_PROM__LEN)
        len = NV_PROM__LEN;
    n = malloc(len ? len : 1);
    if (!n)
        return;
    if (len)
        memcpy(n, img, len);
    free(g->rom);
    g->rom = n;
    g->rom_len = len;
}

void simgpu_set_vbios_reserved(struct simgpu *g, u64 head, u64 tail)
{
    g->rsvd_head = head;
    g->rsvd_tail = tail;
}

u64 simgpu_time_ns(const struct simgpu *g) { return g->now; }
void simgpu_advance(struct simgpu *g, u64 ns) { advance(g, ns); }
void simgpu_set_time_step(struct simgpu *g, u32 ns) { g->step = ns; }

const u32 *simgpu_ctxprog(const struct simgpu *g, u32 *len)
{
    if (len)
        *len = g->ctx_len;
    return g->ctxprog;
}

void sg_advance_method(struct simgpu *g)
{
    advance(g, 32);
}
