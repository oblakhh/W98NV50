/* SPDX-License-Identifier: MIT */
/*
 * nv50_regs_extra.h - the few MMIO facts the core needs that the generated
 * headers do not carry. HAND-WRITTEN; every entry cites its source.
 *
 * Everything here is "from source, unverified on hardware".
 *
 * Why these are not generated: the BAR0 windows below are defined in
 * rnndb's nv_mmio.xml, which imports the whole MMIO database (~100 files);
 * snapshotting all of it for three constants is not worth it. The values
 * are cross-checked against that file by tools/gen/check_headers.py
 * (`make gen-check`), so a disagreement still fails loudly.
 */
#ifndef NV50_REGS_EXTRA_H
#define NV50_REGS_EXTRA_H

/* PROM: VBIOS image mirrored into BAR0. rnndb nv_mmio.xml
 * <reg8 offset="0x300000" name="PROM" length="0x100000" variants="NV4-"/>;
 * nouveau nvkm/subdev/bios/shadowrom.c nvbios_prom_read() reads
 * 0x300000 + offset and refuses to read past 0x00100000. nouveau calls
 * nvkm_pci_rom_shadow(pci, false) first (clears bit 0 of PCI config
 * register 0x50, nvkm/subdev/pci/base.c), see nvbios_prom_init(). */
#define NV_PROM                 0x00300000
#define NV_PROM__LEN            0x00100000

/* PMEM ("PRAMIN"): 1 MB window onto VRAM/sysram, positioned by
 * NV_PBUS_HOST_MEM_PMEM (0x1700, offset >> 16). rnndb nv_mmio.xml
 * <reg8 offset="0x700000" name="PMEM" length="0x100000" variants="G80-"/>;
 * nouveau nvkm/subdev/instmem/nv50.c nv50_instobj_rd32_slow() /
 * nv50_instobj_wr32_slow() access 0x700000 + (addr & 0xfffff) after
 * nv50_instmem_set_bar0_window_addr() wrote 0x1700 = addr >> 16. */
#define NV_PMEM                 0x00700000
#define NV_PMEM__LEN            0x00100000

/* Architecture of a chipset id (NV_PMC_ID_CHIPSET): nouveau
 * nvkm/engine/device/base.c nvkm_device_ctor() switches on
 * (chipset & 0x1f0) and maps 0x050, 0x080, 0x090 and 0x0a0 to NV_50
 * (Tesla). */
#define NV_CHIPSET_ARCH(chipset)    ((chipset) & 0x1f0)
#define NV_CHIPSET_IS_TESLA(chipset) \
    (NV_CHIPSET_ARCH(chipset) == 0x050 || NV_CHIPSET_ARCH(chipset) == 0x080 || \
     NV_CHIPSET_ARCH(chipset) == 0x090 || NV_CHIPSET_ARCH(chipset) == 0x0a0)

/* VRAM size. rnndb memory/g80_pfb.xml MEM_AMOUNT (0x10020c) describes bit 0
 * as size bit 32 and bits 31:12 as size bits 31:12. nouveau
 * nvkm/subdev/fb/ramnv50.c nv50_ram_ctor() decodes the same register as
 *   size = (r & 0x000000ff) << 32 | (r & 0xffffff00)
 * i.e. 8 high bits and bits 31:8. The two agree for every size a G92
 * board can have (< 4 GB, MB aligned); the core follows nouveau. */
#define NV_PFB_MEM_AMOUNT_NOUVEAU_HIGH_MASK  0x000000ffu
#define NV_PFB_MEM_AMOUNT_NOUVEAU_LOW_MASK   0xffffff00u

/* PDISPLAY.VGA.CR: the VGA CRTC registers, one byte each at
 * 0x619400 + index (rnndb display/g80_pdisplay.xml: PDISPLAY at 0x610000,
 * array VGA at +0x8000, CR at +0x1400, a reg8 per index). VERIFIED on the
 * GTS 250 (2026-11-02, tools/win98/dispprobe, docs/hw/history.md): in the
 * VBE modes the scanout starts at the address these hold, in 4-byte
 * units: CR0D bits 7:0, CR0C bits 15:8 (the standard VGA start address;
 * rnndb's display/nv_vga.xml calls CR0C/CR0D CURSOR_ADDR, which in VGA
 * is CR0E/CR0F) and CR35 bits 23:16 (NVIDIA extension), as VBE 4F07 left
 * them for x and y offsets from 7 pixels to 767 lines. */
#define NV_PDISPLAY_VGA_CR(i)            (0x00619400 + (i))
#define NV_VGA_CR_START_HI               0x0c
#define NV_VGA_CR_START_LO               0x0d
#define NV_VGA_CR_START_EXT              0x35

/* Head raster position and timing state, as nouveau reads them on every
 * NV50 (nvkm/engine/disp/nv50.c): nv50_head_rgpos reads the line at
 * 0x616340 + head * 0x800 (bits 15:0; reading it latches the pixel at
 * 0x616344), nv50_head_state the timings at 0x610ae8 + head * 0x540 (+4:
 * the armed copy): VBLANK_END 0x610ae8, VBLANK_START 0x610af0, TOTAL
 * 0x610af8, SYNC_END 0x610b00, each v << 16 | h; the pixel clock in kHz
 * at 0x610ad0 bits 21:0 (65000 at 1024x768@60: 65 MHz). rnndb lists these only
 * from GT215 on (HEAD_STAT). VERIFIED on the GTS 250 (2026-11-02,
 * dispprobe, 1024x768@60): head 0 total 806 x 1344, vertical blank ends
 * at line 33 and starts at 801, sync ends at 5; the line counter runs
 * 0..805, one wrap per frame; head 1 holds placeholders (total 5 x 8). */
#define NV_PDISPLAY_HEAD_CLOCK(h)        (0x00610ad0 + (h) * 0x540)   /* bits 21:0: pixel clock, kHz (nv50_head_state) */
#define NV_PDISPLAY_HEAD_RG_VLINE(h)     (0x00616340 + (h) * 0x800)
#define NV_PDISPLAY_HEAD_RG_HLINE(h)     (0x00616344 + (h) * 0x800)
#define NV_PDISPLAY_HEAD_VBLANK_END(h)   (0x00610ae8 + (h) * 0x540)
#define NV_PDISPLAY_HEAD_VBLANK_START(h) (0x00610af0 + (h) * 0x540)
#define NV_PDISPLAY_HEAD_TOTAL(h)        (0x00610af8 + (h) * 0x540)
#define NV_PDISPLAY_HEAD_SYNC_END(h)     (0x00610b00 + (h) * 0x540)

/* PDISPLAY.VGA.PAL: the VGA DAC, one dword per entry at 0x619800 +
 * entry * 4 (rnndb display/g80_pdisplay.xml: array PAL at +0x1800 of
 * VGA, stride 4, reg8 B, G, R). VERIFIED on the GTS 250 (2026-11-02,
 * ddtest palette): after the DAC was loaded through ports 3C8/3C9 the
 * mirror held the same 6-bit values, B in bits 7:0, G in 15:8, R in
 * 23:16, bits 31:24 zero. */
#define NV_PDISPLAY_VGA_PAL(i)           (0x00619800 + (i) * 4)

#endif /* NV50_REGS_EXTRA_H */
