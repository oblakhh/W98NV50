/*
 * bar.c - device open: BAR mapping, chipset identification, VRAM sizing,
 * and later the BAR1/BAR3 VM channels (nouveau nvkm/subdev/bar/nv50.c).
 *
 * What works now (phase 0): open, BOOT0, VRAM size from PFB, info.
 * What is left for phase 1: nv50_bar_init (the BAR VM channels), which
 * needs instmem and mmu first.
 */
#include "nv50core/core.h"
#include "hw/nv50_regs.h"

/* VBIOS reservations per DESIGN.md; refine from the real card (ram/nv50.c
 * reads 0x100e10/0x100e20 style registers; nouveau hardcodes rsvd_head
 * 256 KB for VBIOS tables and rsvd_tail 1 MB for the display structures). */
#define VRAM_RSVD_HEAD   (256u * 1024u)
#define VRAM_RSVD_TAIL   (1024u * 1024u)

static u64 read_vram_size(struct nv50_core *c)
{
    /* nvkm/subdev/fb/ram/nv50.c: size = (0x10020c & 0xffffff00) | ((0x10020c & 0xff) << 32) */
    u32 r = nv_rd32(c, NV_PFB_VRAM_SIZE);
    return (u64)(r & 0xffffff00u) | ((u64)(r & 0xff) << 32);
}

int nv50_core_open(struct nv50_core *c)
{
    os_memset(c, 0, sizeof *c);
    c->next_handle = 1;

    if (os_device_open()) return NV50_ERR_HW;
    if (os_bar_map(OS_BAR0_MMIO, 0, &c->bar0)) { os_err("BAR0 map failed"); return NV50_ERR_HW; }

    c->boot0 = nv_rd32(c, NV_PMC_BOOT_0);
    c->chipset = NV_BOOT0_CHIPSET(c->boot0);
    if (c->boot0 == 0xffffffffu || c->boot0 == 0) {
        os_err("PMC_BOOT_0 reads %08x: device not responding (powered down? wrong device?)", c->boot0);
        return NV50_ERR_HW;
    }
    os_info("PMC_BOOT_0 = %08x, chipset NV%02x", c->boot0, c->chipset);
    if (NV_BOOT0_ARCH(c->boot0) != 0x80 && NV_BOOT0_ARCH(c->boot0) != 0x90 && NV_BOOT0_ARCH(c->boot0) != 0xa0) {
        os_warn("not a Tesla (NV50-family) chip; the core is written for NV92 and will refuse 3D init");
    }

    c->vram_size = read_vram_size(c);
    c->vram_rsvd_head = VRAM_RSVD_HEAD;
    c->vram_rsvd_tail = VRAM_RSVD_TAIL;
    os_info("VRAM %llu MB", (unsigned long long)(c->vram_size >> 20));

    /* BAR1 and BAR3 whole; BAR1 is 256 MB on this card. */
    if (os_bar_map(OS_BAR1_FB, 0, &c->bar1)) { os_err("BAR1 map failed"); return NV50_ERR_HW; }
    if (os_bar_map(OS_BAR3_RAMIN, 0, &c->bar3)) { os_warn("BAR3 map failed; instance memory will go through the PRAMIN window"); }

    /* The VBE framebuffer is whatever the BIOS left at offset 0; the display
     * driver fills in geometry after its first mode set. Linux has no VBE
     * state and leaves these zero. */
    return NV50_OK;
}

void nv50_core_close(struct nv50_core *c)
{
    nv50_intr_fini(c);
    os_bar_unmap(&c->bar3);
    os_bar_unmap(&c->bar1);
    os_bar_unmap(&c->bar0);
    os_device_close();
}

int nv50_bar_init(struct nv50_core *c)
{
    (void)c;
    /* Phase 1. Port of nvkm/subdev/bar/nv50.c:
     *   - allocate a BAR VM channel in instmem (0x1000 bytes of RAMFC-like object)
     *   - BAR3 page directory covering instmem, BAR1 page directory covering VRAM
     *   - write 0x1704 (bar channel instance >> 12 | 0x80000000), 0x1708, 0x170c
     *   - identity-map the VBE framebuffer into BAR1 at its current offset
     *     BEFORE enabling, so scanout memory stays CPU-visible at the same
     *     address the BIOS and the display driver expect. */
    return NV50_ERR_UNSUPP;
}

void nv50_core_get_info(const struct nv50_core *c, struct nv50_info *out)
{
    os_memset(out, 0, sizeof *out);
    out->api_version = NV50CORE_API_VERSION;
    out->core_flags = (c->debug ? NV50_COREF_DEBUG : 0) | NV50_COREF_SYSMEM;
    out->chipset = c->chipset;
    out->boot0 = c->boot0;
    out->vram_size = c->vram_size;
    out->vram_usable = c->vram_size > c->vram_rsvd_head + c->vram_rsvd_tail
                     ? c->vram_size - c->vram_rsvd_head - c->vram_rsvd_tail : 0;
    out->bar1_size = (u32)c->bar1.size;
    out->bar1_lin = (u32)(uptr)c->bar1.cpu;
    out->fb_offset = c->fb_offset;
    out->fb_pitch = c->fb_pitch;
    out->fb_width = c->fb_width;
    out->fb_height = c->fb_height;
    out->fb_bpp = c->fb_bpp;
}
