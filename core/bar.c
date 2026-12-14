/* SPDX-License-Identifier: MIT */
/*
 * bar.c - device open and bring-up order, and the BAR1/BAR3 VMs.
 *
 * nv50_bar_init is a port of nouveau nvkm/subdev/bar/nv50.c
 * (nv50_bar_oneinit, nv50_bar_bar2_init, nv50_bar_bar1_init, nv50_bar_init)
 * with g84.c's flush and pgd_addr, called the way bar/base.c and
 * instmem/base.c call them. torvalds/linux @ 5b0764a53235. From source,
 * unverified on hardware. nouveau's "bar2" is PCI BAR3 here.
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Divergences (docs/hw/bringup.md):
 *  - BAR3 maps the whole instance memory carve-out linearly at init, right
 *    after nvkm_vmm_boot made its page table; nouveau maps objects one by
 *    one (instmem/nv50.c nv50_instobj_kmap).
 *  - BAR3 [16 MiB, 32 MiB) maps VRAM [0, 16 MiB), the alias the VBIOS's
 *    VBE modes put their linear framebuffer in (NV50_BAR3_VBE_OFFSET);
 *    the carve-out gets BAR3's lower half. nouveau has no such mapping.
 *  - BAR1 gets an identity mapping of the VBE framebuffer window BEFORE
 *    0x1708 switches BAR1 to the VM, so the CPU view of scanout memory does
 *    not change (core/design.md section 3). nouveau enables BAR1 with
 *    an empty VM and maps buffers later.
 */
#include "nv50core/core.h"
#include "nv50core/version.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_regs_extra.h"
#include "board.h"

/* VBIOS reservations per docs/architecture.md and CLAUDE.md rule 6; the same numbers
 * nouveau hardcodes in nvkm/subdev/fb/ramnv50.c nv50_ram_ctor():
 * rsvd_head = 256 KB ("vga memory"), rsvd_tail = 1 MB ("vbios etc"). */
#define VRAM_RSVD_HEAD   (256u * 1024u)
#define VRAM_RSVD_TAIL   (1024u * 1024u)

/* bar/g84.c g84_bar_new: nv50_bar_new_(.., pgd_addr = 0x200, ..) */
#define G84_BAR_PGD_ADDR 0x200
/* bar/nv50.c nv50_bar_init: 8 registers from 0x001900, not in the rnndb
 * snapshot (core/hw/nv50_regs.h has no PBUS 0x1900 range). */
#define NV50_BAR_1900(i) (0x001900u + (u32)(i) * 4u)

static u64 read_vram_size(struct nv50_core *c)
{
    /* nouveau nvkm/subdev/fb/ramnv50.c nv50_ram_ctor():
     *   size = (r & 0x000000ff) << 32 | (r & 0xffffff00)
     * rnndb's MEM_AMOUNT layout (bit 0 = size bit 32, 31:12 = size 31:12)
     * agrees for every real G92 size; see hw/nv50_regs_extra.h. */
    u32 r = nv_rd32(c, NV_PFB_MEM_AMOUNT);
    return (u64)(r & NV_PFB_MEM_AMOUNT_NOUVEAU_LOW_MASK) |
           ((u64)(r & NV_PFB_MEM_AMOUNT_NOUVEAU_HIGH_MASK) << 32);
}

/* Ours: the card by its PCI ID (board.c), one line. On a card the
 * driver is not confirmed on it is loud and says where to report
 * (INSTALL.md section 10). */
static void card_line(const struct nv50_core *c)
{
    char buf[40];
    const struct nv50_board *b = nv50_board_find(c->pci_id);
    const char *name = nv50_board_name(c->pci_id, c->chipset, buf, sizeof buf);
    if (b && b->confirmed)
        os_info("card: %s, PCI %04x:%04x, subsystem %04x:%04x, a confirmed card", name, c->pci_id & 0xffffu,
                c->pci_id >> 16, c->subsys & 0xffffu, c->subsys >> 16);
    else
        os_warn("card: %s, PCI %04x:%04x, subsystem %04x:%04x: W98NV50 is NOT CONFIRMED on this card. Please report "
                "how it runs, good or bad: " W98NV50_ISSUES_URL " (INSTALL.TXT section 10)", name, c->pci_id & 0xffffu,
                c->pci_id >> 16, c->subsys & 0xffffu, c->subsys >> 16);
}

static int core_open(struct nv50_core *c, nv_bool any)
{
    os_memset(c, 0, sizeof *c);
    c->next_handle = 1;

    if (os_device_open()) return NV50_ERR_HW;
    c->pci_id = os_pci_read32(0);       /* the board's name for the clients (GET_INFO pci_id) */
    c->subsys = os_pci_read32(0x2c);    /* the board for nouveau's DCB fixups (bios.h nv50_bios_set_board) */
    if (os_bar_map(OS_BAR0_MMIO, 0, &c->bar0)) { os_err("BAR0 map failed"); return NV50_ERR_HW; }

    c->boot0 = nv_rd32(c, NV_PMC_ID);
    c->chipset = (c->boot0 & NV_PMC_ID_CHIPSET__MASK) >> NV_PMC_ID_CHIPSET__SHIFT;
    if (c->boot0 == 0xffffffffu || c->boot0 == 0) {
        os_err("PMC_BOOT_0 reads %08x: device not responding (powered down? wrong device?)", c->boot0);
        return NV50_ERR_HW;
    }
    os_info("PMC_BOOT_0 = %08x, chipset NV%x", c->boot0, c->chipset);
    card_line(c);

    /* Ours: the chipset part of the gate (gr.c card_check) before the
     * first write, so a chip the port is not for keeps its interrupt
     * enable and BAR modes as they are (docs/plans/tesla.md 1.6). */
    if (c->chipset != NV50_CORE_CHIPSET && !any) {
        os_err("open: chipset NV%x: W98NV50 is for the G92 (NV%x) alone: the card is refused, nothing written",
               c->chipset, NV50_CORE_CHIPSET);
        return NV50_ERR_HW;
    }

    /* engine/device/base.c nvkm_device_preinit: nvkm_intr_unarm before
     * anything else. Ours to need: PMC_INTR_EN comes through a bus reset
     * and the VBIOS's POST as the last owner left it, and with it at 1 any
     * source left pending (a BAR fault: PFIFO INTR bit 4) asserts the line
     * with nobody to take it; Windows then crawls through an interrupt
     * storm from VPICD's start on, without a log line (card B, 2026-11-15,
     * docs/hw/display.md "What survives the VM's POST"). The first write of
     * every owner. nv50_intr_init arms again when the handler is hooked. */
    {
        u32 en = nv_rd32(c, NV_PMC_INTR_EN_HOST);
        if (en)
            os_warn("intr: PMC_INTR_EN %08x left armed by a previous owner (PMC_INTR %08x pending): unarmed", en,
                    nv_rd32(c, NV_PMC_INTR_HOST));
        NV_SRC("subdev/mc/nv04.c:88 nv04_mc_intr_unarm");
        nv_wr32(c, NV_PMC_INTR_EN_HOST, 0x00000000);
        (void)nv_rd32(c, NV_PMC_INTR_EN_HOST);
    }
    if (!NV_CHIPSET_IS_TESLA(c->chipset)) {
        os_warn("not a Tesla (NV50-family) chip; the core is written for NV92 and will refuse 3D init");
    }

    c->vram_size = read_vram_size(c);
    c->vram_rsvd_head = VRAM_RSVD_HEAD;
    c->vram_rsvd_tail = VRAM_RSVD_TAIL;
    os_info("VRAM %llu MB", (unsigned long long)(c->vram_size >> 20));

    /* BAR1 and BAR3 whole; BAR1 is 256 MB on this card. */
    if (os_bar_map(OS_BAR1_FB, 0, &c->bar1)) { os_err("BAR1 map failed"); return NV50_ERR_HW; }
    if (os_bar_map(OS_BAR3_RAMIN, 0, &c->bar3)) { os_warn("BAR3 map failed; instance memory will go through the PRAMIN window"); }

    /* BAR1/BAR3 left in VM mode by a previous owner: back to linear, as
     * nvkm_bar_fini leaves them (bar_fini below). Nothing of ours owns them
     * at open. A VM session's VxD leaves 0x1708 = 0x80000422 and 0x170c =
     * 0x80000420 behind (QEMU's bus reset does not clear PBUS, nor does the
     * VBIOS's POST), and BAR1 then reads through the dead VM's page tables:
     * vram-test saw 243712 of 262144 words wrong (2026-11-08). nouveau's
     * unbind runs the same fini, which is why binding it once "fixed" the
     * card. */
    {
        u32 b1 = nv_rd32(c, NV_PBUS_HOST_MEM_BAR1), b3 = nv_rd32(c, NV_PBUS_HOST_MEM_BAR3);
        if (b1 || b3) {
            os_warn("bar: BAR1 %08x, BAR3 %08x left in VM mode by a previous owner: back to linear", b1, b3);
            NV_SRC("subdev/bar/nv50.c:61 nv50_bar_bar1_fini");
            nv_wr32(c, NV_PBUS_HOST_MEM_BAR1, 0x00000000);
            NV_SRC("subdev/bar/nv50.c:81 nv50_bar_bar2_fini");
            nv_wr32(c, NV_PBUS_HOST_MEM_BAR3, 0x00000000);
        }
    }

    /* The VBE framebuffer is whatever the BIOS left at offset 0; the display
     * driver fills in geometry after its first mode set. Linux has no VBE
     * state and leaves these zero. */
    return NV50_OK;
}

int nv50_core_open(struct nv50_core *c)
{
    return core_open(c, NV_FALSE);
}

int nv50_core_open_any(struct nv50_core *c)
{
    return core_open(c, NV_TRUE);
}

void nv50_core_close(struct nv50_core *c)
{
    nv50_core_fini(c);
    nv50_native_fini(c);
    nv50_intr_fini(c);
    nv50_gr_close(c);
    os_bar_unmap(&c->bar3);
    os_bar_unmap(&c->bar1);
    os_bar_unmap(&c->bar0);
    os_device_close();
}

/* The owner goes away without a fini: Windows' shutdown, where the display
 * must stay as the VBIOS took it (a deactivated core channel blanks it and
 * the shutdown's INT 10h cannot light it again, docs/hw/display.md "Release
 * and DOS boxes"). Of nouveau's nvkm_device_fini this is what the next
 * owner, or nobody, needs and what the display does not see: interrupts
 * unarmed (its last step, nvkm_intr_unarm) and unhooked, and BAR1/BAR3
 * linear again (nvkm_bar_fini's two registers; the VMs' objects stay where
 * they are, nothing reads them any more). Without it PMC_INTR_EN = 1 and
 * the BAR modes outlive the session, the bus reset and the POST, and one
 * access through such a BAR hangs the next boot (2026-11-15). The core is
 * not usable afterwards except for nv50_core_close: CPU mappings through
 * BAR1 point elsewhere, instance memory goes through the PRAMIN window. */
void nv50_core_quiesce(struct nv50_core *c)
{
    nv50_intr_fini(c);
    os_lock();
    NV_SRC("subdev/bar/nv50.c:61 nv50_bar_bar1_fini");
    nv_wr32(c, NV_PBUS_HOST_MEM_BAR1, 0x00000000);
    NV_SRC("subdev/bar/nv50.c:81 nv50_bar_bar2_fini");
    nv_wr32(c, NV_PBUS_HOST_MEM_BAR3, 0x00000000);
    c->bar3_ready = NV_FALSE;
    os_unlock();
    os_info("core: quiesced for the next owner: PMC_INTR_EN %08x (PMC_INTR %08x), BAR1 %08x, BAR3 %08x; the display is not touched",
            nv_rd32(c, NV_PMC_INTR_EN_HOST), nv_rd32(c, NV_PMC_INTR_HOST), nv_rd32(c, NV_PBUS_HOST_MEM_BAR1),
            nv_rd32(c, NV_PBUS_HOST_MEM_BAR3));
}

/* engine/device/base.c nvkm_device_init, for the subdevs and engines we use. */
static int nv50_core_init_locked(struct nv50_core *c)
{
    int r;

    /* nvkm_device_init -> nvkm_device_fini(POWEROFF): every subdev's fini
     * ends in nvkm_mc_reset (core/subdev.c nvkm_subdev_fini), reverse
     * layout order, so GR before FIFO (mc/g84.c g84_mc_reset masks). */
    nv50_mc_reset(c, NV_PMC_ENABLE_PGRAPH | NV_PMC_ENABLE_PGRAPH_CHSW);   /* 0x00201000 */
    nv50_mc_reset(c, NV_PMC_ENABLE_PFIFO);                                /* 0x00000100 */
    /* then nvkm_intr_rearm, then subdev inits in layout order */
    if ((r = nv50_intr_init(c)) != NV50_OK) return r;
    nv50_mc_init(c);
    if ((r = nv50_vram_init(c)) != NV50_OK) return r;
    if ((r = nv50_instmem_init(c)) != NV50_OK) return r;
    if ((r = nv50_fb_init(c)) != NV50_OK) return r;
    if ((r = nv50_mmu_init(c)) != NV50_OK) return r;
    if ((r = nv50_bar_init(c)) != NV50_OK) return r;
    /* engines, on first use in nouveau (fifo at channel creation, gr when
     * the first graphics object is made); here eagerly, fifo first. */
    if ((r = nv50_fifo_init(c)) != NV50_OK) return r;
    if ((r = nv50_gr_init(c)) != NV50_OK) return r;
    return NV50_OK;
}

int nv50_core_init(struct nv50_core *c)
{
    int r;
    /* ours: the chipset gate and the context program generated for the
     * live 0x1540, before the first write (gr.c). Outside the lock (cli in
     * the VxD): it allocates and runs the generator. */
    if ((r = nv50_core_check(c)) != NV50_OK) return r;
    os_lock();
    r = nv50_core_init_locked(c);
    os_unlock();
    return r;
}

/* bar/base.c nvkm_bar_fini: bar1.fini (0x1708 = 0), then nvkm_bar_bar2_fini
 * (0x170c = 0). Leaves BAR1 a linear window onto VRAM again for VBE. */
static void bar_fini(struct nv50_core *c)
{
    if (!c->bar_ready) return;
    NV_SRC("subdev/bar/nv50.c:61 nv50_bar_bar1_fini");
    nv_wr32(c, NV_PBUS_HOST_MEM_BAR1, 0x00000000);
    NV_SRC("subdev/bar/nv50.c:81 nv50_bar_bar2_fini");
    nv_wr32(c, NV_PBUS_HOST_MEM_BAR3, 0x00000000);
    c->bar3_ready = NV_FALSE;
    nv50_vm_del(c, &c->bar1_vm);
    nv50_vm_del(c, &c->bar3_vm);
    vram_heap_fini(&c->bar1_va);
    nv50_gpuobj_del(c, &c->bar_dma1);
    nv50_gpuobj_del(c, &c->bar_dma3);
    nv50_gpuobj_del(c, &c->bar_pgd);
    nv50_gpuobj_del(c, &c->bar_pad);
    nv50_gpuobj_del(c, &c->bar_mem);
    c->bar_ready = NV_FALSE;
}

static void nv50_core_fini_locked(struct nv50_core *c)
{
    u32 i;
    struct nv50_bo *b, *n;

    if (!c->vram_ready) return;
    for (i = 1; i < NV50_MAX_CHANNELS; i++)
        if (c->chans[i].active) nv50_chan_destroy(c, i);
    for (b = c->bos; b; b = n) {
        n = b->next;
        b->pending_free_chan = 0;
        nv50_bo_free(c, b->handle, 0, 0);
    }
    if (c->fifo_ready) nv50_gpuobj_del(c, &c->runl_mem);
    c->fifo_ready = NV_FALSE;
    c->gr_ready = NV_FALSE;
    bar_fini(c);
    nv50_scanout_unmap(c);
    nv50_mmu_fini(c);
    nv50_fb_fini(c);
    if (c->instmem_ready) vram_heap_fini(&c->instmem);
    c->instmem_ready = NV_FALSE;
    if (c->vram_ready) vram_heap_fini(&c->vram);
    c->vram_ready = NV_FALSE;
    nv50_comptag_fini(c);
}

void nv50_core_fini(struct nv50_core *c)
{
    /* the display engine first, before its instance memory and BOs go, and
     * outside the lock: its fini deactivates the core channel with a 2 s
     * wait and runs a last supervisor poll (os_lock is cli in the VxD) */
    if (c->vram_ready && c->disp) nv50_disp_fini(c);
    if (c->vram_ready) nv50_disp_mem_free(c);   /* the engine's memory, kept across releases, goes with the core */
    os_lock();
    nv50_core_fini_locked(c);
    os_unlock();
}

/* bar/g84.c g84_bar_flush (nvkm_bar_flush): 0x070000 = 1, wait for bit 1
 * to clear, 2 s. rnndb: PFIFO_FLUSH.FLUSH_CTRL TRIGGER / BUSY. */
void nv50_bar_flush(struct nv50_core *c)
{
    NV_SRC_SCOPE("subdev/bar/g84.c:34 g84_bar_flush");
    nv_wr32(c, NV_PFIFO_FLUSH_FLUSH_CTRL, NV_PFIFO_FLUSH_FLUSH_CTRL_TRIGGER);
    NV_SRC("subdev/bar/g84.c:36 g84_bar_flush");
    if (nv50_wait_eq(c, NV_PFIFO_FLUSH_FLUSH_CTRL, NV_PFIFO_FLUSH_FLUSH_CTRL_BUSY, 0, 2000))
        os_err("bar: flush timeout, 0x070000 = %08x", nv_rd32(c, NV_PFIFO_FLUSH_FLUSH_CTRL));
    NV_SRC_END();
}

/* bar/nv50.c nv50_bar_oneinit: the 24-byte DMA object of a BAR VM. */
static void bar_dmaobj(struct nv50_core *c, const struct nv50_gpuobj *o, u64 start, u64 limit,
                       const char *src)
{
    NV_SRC(src);
    nv50_wo32(c, o, 0x00, 0x7fc00000);
    nv50_wo32(c, o, 0x04, (u32)limit);
    nv50_wo32(c, o, 0x08, (u32)start);
    nv50_wo32(c, o, 0x0c, (u32)(limit >> 32) << 24 | (u32)(start >> 32));
    nv50_wo32(c, o, 0x10, 0x00000000);
    nv50_wo32(c, o, 0x14, 0x00000000);
    nv50_instmem_done(c);
}

int nv50_bar_init(struct nv50_core *c)
{
    struct nv50_vm_map map;
    u64 start, limit, size;
    int r;

    if (!c->mmu_ready) return NV50_ERR_HW;
    os_memset(&map, 0, sizeof map);
    map.shift = 12;
    map.aper = 0;

    /* ---- nv50_bar_oneinit ---- */
    if ((r = nv50_gpuobj_new(c, 0x20000, 0, NV_FALSE, NULL, &c->bar_mem)) != NV50_OK) return r;
    if ((r = nv50_gpuobj_new(c, G84_BAR_PGD_ADDR, 0, NV_FALSE, &c->bar_mem, &c->bar_pad)) != NV50_OK) return r;
    if ((r = nv50_gpuobj_new(c, 0x4000, 0, NV_FALSE, &c->bar_mem, &c->bar_pgd)) != NV50_OK) return r;

    /* BAR2 (PCI BAR3): VA [4 GiB, 4 GiB + BAR size) */
    start = 0x0100000000ull;
    size = c->bar3.size;
    if (!size) {
        os_err("bar: BAR3 not mapped; nouveau refuses here too (-ENOMEM)");
        return NV50_ERR_NOMEM;
    }
    limit = start + size;
    if ((r = nv50_vm_new(c, &c->bar3_vm, "bar2", start, size)) != NV50_OK) return r;
    c->bar3_vm.engref_bar++;
    if ((r = nv50_vm_boot(c, &c->bar3_vm)) != NV50_OK) return r;
    /* ours: the whole carve-out, linearly (instmem.c), at BAR3 [0, im_size) */
    if ((r = nv50_vm_map_vram(c, &c->bar3_vm, start, c->im_size, c->im_base, &map)) != NV50_OK) return r;
    /* ours: the VBIOS's VBE alias, BAR3 [16 MiB, 32 MiB) = VRAM [0, 16 MiB)
     * as in the BARs' linear mode: every VBE mode's PhysBasePtr is BAR3 +
     * 16 MiB (docs/hw/display.md "Framebuffer address"), so a DOS
     * program's linear framebuffer reaches the screen with the core up,
     * not the carve-out. VRAM 0 on: the VBE modes scan out from 0. */
    if (c->bar3_vbe &&
        (r = nv50_vm_map_vram(c, &c->bar3_vm, start + NV50_BAR3_VBE_OFFSET, c->bar3_vbe, 0, &map)) != NV50_OK)
        return r;
    if ((r = nv50_vm_join(c, &c->bar3_vm, &c->bar_mem)) != NV50_OK) return r;
    if ((r = nv50_gpuobj_new(c, 24, 16, NV_FALSE, &c->bar_mem, &c->bar_dma3)) != NV50_OK) return r;
    limit--;
    bar_dmaobj(c, &c->bar_dma3, start, limit, "subdev/bar/nv50.c:156-162 nv50_bar_oneinit bar2 dmaobj");

    /* nvkm_bar_bar2_init -> nv50_bar_bar2_init, then bar2.wait */
    NV_SRC("subdev/bar/nv50.c:89 nv50_bar_bar2_init");
    nv_wr32(c, NV_PBUS_HOST_MEM_CHAN, 0x00000000 | (u32)(c->bar_mem.addr >> 12));
    NV_SRC("subdev/bar/nv50.c:90 nv50_bar_bar2_init");
    nv_wr32(c, NV_PBUS_HOST_MEM_CHAN, NV_PBUS_HOST_MEM_CHAN_WHICH_BAR | (u32)(c->bar_mem.addr >> 12));
    NV_SRC("subdev/bar/nv50.c:91 nv50_bar_bar2_init");
    nv_wr32(c, NV_PBUS_HOST_MEM_BAR3, NV_PBUS_HOST_MEM_BAR3_MODE_DMAOBJ | c->bar_dma3.offset >> 4);
    nv50_bar_flush(c);
    c->bar3_ready = NV_TRUE;   /* bar/base.c nvkm_bar_bar2_init: bar->bar2 = true */

    /* BAR1: VA [0, BAR size) */
    start = 0;
    size = c->bar1.size;
    if (!size) return NV50_ERR_NOMEM;
    limit = start + size;
    if ((r = nv50_vm_new(c, &c->bar1_vm, "bar1", start, size)) != NV50_OK) return r;
    c->bar1_vm.engref_bar++;
    if ((r = nv50_vm_join(c, &c->bar1_vm, &c->bar_mem)) != NV50_OK) return r;
    if ((r = nv50_gpuobj_new(c, 24, 16, NV_FALSE, &c->bar_mem, &c->bar_dma1)) != NV50_OK) return r;
    limit--;
    bar_dmaobj(c, &c->bar_dma1, start, limit, "subdev/bar/nv50.c:192-198 nv50_bar_oneinit bar1 dmaobj");

    /* ours: identity-map the VBE window before BAR1 switches to the VM */
    if (c->bar1_ident) {
        if ((r = nv50_vm_get(c, &c->bar1_vm, 0, c->bar1_ident, 12)) != NV50_OK) return r;
        if ((r = nv50_vm_map_vram(c, &c->bar1_vm, 0, c->bar1_ident, 0, &map)) != NV50_OK) return r;
    }
    if ((r = vram_heap_init(&c->bar1_va, c->bar1_ident, c->bar1.size - c->bar1_ident)) != NV50_OK) return r;

    /* ---- nvkm_bar_init: bar1.init, bar1.wait, then nv50_bar_init ---- */
    NV_SRC("subdev/bar/nv50.c:69 nv50_bar_bar1_init");
    nv_wr32(c, NV_PBUS_HOST_MEM_BAR1, NV_PBUS_HOST_MEM_BAR1_MODE_DMAOBJ | c->bar_dma1.offset >> 4);
    nv50_bar_flush(c);
    {
        int i;
        NV_SRC("subdev/bar/nv50.c:102 nv50_bar_init");
        for (i = 0; i < 8; i++)
            nv_wr32(c, NV50_BAR_1900(i), 0x00000000);
    }
    c->bar_ready = NV_TRUE;
    os_info("bar: BAR3 VM over instmem (%llu KiB) and VRAM [0, %llu KiB) at BAR3 + %u MiB, BAR1 VM with %llu KiB identity window",
            (unsigned long long)(c->im_size >> 10), (unsigned long long)(c->bar3_vbe >> 10),
            (u32)(NV50_BAR3_VBE_OFFSET >> 20), (unsigned long long)(c->bar1_ident >> 10));
    return NV50_OK;
}

/* A VRAM range made CPU-visible through BAR1 page tables (4 KiB pages),
 * with the BO's storage type: nouveau_bo.c nouveau_ttm_io_mem_reserve
 * passes args.nv50.kind = mem->kind to the BAR1 mapping (line 1310), as
 * nouveau_mem.c nouveau_mem_map does for the GPU VM. */
int nv50_bar1_map(struct nv50_core *c, u64 vram, u64 size, u32 kind, u64 *bar1_off)
{
    struct nv50_vm_map map;
    u64 at;
    int r;

    if (!c->bar_ready) return NV50_ERR_HW;
    size = NV_ALIGN(size, 4096);
    if ((r = vram_alloc(&c->bar1_va, size, 4096, &at)) != NV50_OK) return r;
    os_memset(&map, 0, sizeof map);
    map.shift = 12;
    map.kind = kind;
    if ((r = nv50_vm_get(c, &c->bar1_vm, at, size, 12)) == NV50_OK)
        r = nv50_vm_map_vram(c, &c->bar1_vm, at, size, vram, &map);
    if (r) {
        vram_free(&c->bar1_va, at);
        return r;
    }
    *bar1_off = at;
    return NV50_OK;
}

void nv50_bar1_unmap(struct nv50_core *c, u64 bar1_off, u64 size)
{
    if (!c->bar_ready) return;
    nv50_vm_unmap(c, &c->bar1_vm, bar1_off, NV_ALIGN(size, 4096), 12);
    vram_free(&c->bar1_va, bar1_off);
}

void nv50_core_get_info(const struct nv50_core *c, struct nv50_info *out)
{
    os_memset(out, 0, sizeof *out);
    out->api_version = NV50CORE_API_VERSION;
    out->core_flags = (c->debug ? NV50_COREF_DEBUG : 0) | NV50_COREF_SYSMEM;
    out->chipset = c->chipset;
    out->boot0 = c->boot0;
    out->pci_id = c->pci_id;
    out->vram_size = c->vram_size;
    out->vram_usable = c->vram_size > c->vram_rsvd_head + c->vram_rsvd_tail
                     ? c->vram_size - c->vram_rsvd_head - c->vram_rsvd_tail : 0;
    out->bar1_size = (u32)c->bar1.size;
    out->bar1_lin = (u32)(uptr)c->bar1.cpu;
    out->va_user_base = c->mmu_ready ? NV50_VM_SMALL_BASE : 0;
    out->va_user_size = c->mmu_ready ? NV50_VM_LIMIT - NV50_VM_SMALL_BASE : 0;
    out->fb_offset = c->fb_offset;
    out->fb_pitch = c->fb_pitch;
    out->fb_width = c->fb_width;
    out->fb_height = c->fb_height;
    out->fb_bpp = c->fb_bpp;
    out->fb_gpu = c->fb_gpu;
    out->fb_gpu_size = c->fb_gpu ? (u32)c->bar1_ident : 0;
    nv50_native_get_info(c, out);       /* NV50_COREF_NATIVE_DISP and the disp_* words */
    out->curs_lin = nv50_native_curs_lin(c);    /* M8: the cursor channel's user page while it is up */
}
