/*
 * nv50_regs.h - MMIO register offsets for the NV50 family (G92 in particular).
 *
 * PROVISIONAL, HAND-WRITTEN. The intended source is envytools' rnndb
 * (core/hw/gen/gen_regs.py over a committed rnndb snapshot). Until that
 * generator has run, this file holds only the registers phase 0 and the
 * early part of phase 1 touch, each with the nouveau file it was read
 * from so it can be checked. Do not add registers here from memory;
 * add them from rnndb or from nouveau source with a citation.
 *
 * Offsets are BAR0 byte offsets.
 */
#ifndef NV50_REGS_H
#define NV50_REGS_H

/* ---- PMC: master control (nvkm/subdev/mc/nv50.c, rnndb/nv_mmio.xml) */
#define NV_PMC_BOOT_0          0x000000   /* chipset id in bits 27:20 */
#define NV_PMC_INTR_0          0x000100   /* pending interrupt sources, write 1 to ack where applicable */
#define NV_PMC_INTR_EN_0       0x000140   /* 1 = hardware interrupt enabled */
#define NV_PMC_ENABLE          0x000200   /* engine enable bits */

#define NV_PMC_ENABLE_PFIFO    (1u << 8)
#define NV_PMC_ENABLE_PGRAPH   (1u << 12)
#define NV_PMC_ENABLE_PFB      (1u << 20)
#define NV_PMC_ENABLE_PDISPLAY (1u << 30)

#define NV_PMC_INTR_PFIFO      (1u << 8)
#define NV_PMC_INTR_PGRAPH     (1u << 12)
#define NV_PMC_INTR_PTIMER     (1u << 20)
#define NV_PMC_INTR_PDISPLAY   (1u << 26)
#define NV_PMC_INTR_SW         (1u << 31)

/* PMC_BOOT_0 decoding (nvkm/engine/device/base.c) */
#define NV_BOOT0_CHIPSET(b)    (((b) >> 20) & 0x1ff)
#define NV_BOOT0_ARCH(b)       (((b) >> 20) & 0x1f0)
#define NV_CHIPSET_G92         0x92

/* ---- PBUS */
#define NV_PBUS_RAMIN_WINDOW   0x001700   /* BAR3/PRAMIN window base, in 64 KB units (nouveau: nvkm_wr32(0x1700, addr >> 16)) */
#define NV_PBUS_BAR_CFG        0x001704   /* instance of the BAR1 VM channel (bar/nv50.c) */
#define NV_PBUS_BAR3_CFG       0x001708
#define NV_PBUS_BAR1_CFG       0x00170c

/* ---- PTIMER (nvkm/subdev/timer/nv04.c) */
#define NV_PTIMER_INTR_0       0x009100
#define NV_PTIMER_INTR_EN_0    0x009140
#define NV_PTIMER_NUMERATOR    0x009200
#define NV_PTIMER_DENOMINATOR  0x009210
#define NV_PTIMER_TIME_0       0x009400   /* low 32 bits, nanoseconds */
#define NV_PTIMER_TIME_1       0x009410   /* high 32 bits */

/* ---- PFB (nvkm/subdev/fb/nv50.c, ram/nv50.c) */
#define NV_PFB_CFG0            0x100200
#define NV_PFB_CFG1            0x100204
#define NV_PFB_VRAM_SIZE       0x10020c   /* bits 31:8 = size in 256 KB? no: (reg & 0xffffff00) bytes + (reg & 0xff) << 32; see ram/nv50.c nv50_fb_vram_rblock and nv50_ram_new */
#define NV_PFB_VRAM_RBLOCK_0   0x100250
#define NV_PFB_VRAM_RBLOCK_1   0x100254
#define NV_PFB_TRAP            0x100c90   /* VM fault status, nv50_fb_intr */

/* ---- PFIFO (nvkm/engine/fifo/nv50.c, g84.c, chan/gf100 no) */
#define NV_PFIFO_INTR          0x002100
#define NV_PFIFO_INTR_EN       0x002140
#define NV_PFIFO_CACHE1_PUSH0  0x003200
#define NV_PFIFO_CACHE1_PULL0  0x003250
#define NV_PFIFO_PLAYLIST      0x0032f4   /* playlist address >> 12 */
#define NV_PFIFO_PLAYLIST_LEN  0x0032ec
#define NV_PFIFO_CHAN_TABLE    0x002600   /* 128 entries of 4 bytes: channel context base */

/* Channel control areas (user-visible doorbells). nv50: 0x800000 + chid*0x2000 ?
 * g84+: 0xc00000 + chid*0x2000. DESIGN.md says 0xc00000 for this generation;
 * verify against fifo/g84.c (g84_fifo_chan: "user" = 0xc00000 + id*0x2000). */
#define NV_PFIFO_USER_BASE     0xc00000
#define NV_PFIFO_USER_STRIDE   0x002000
#define NV_PFIFO_USER_IB_GET   0x88
#define NV_PFIFO_USER_IB_PUT   0x8c

/* ---- PGRAPH (nvkm/engine/gr/nv50.c) */
#define NV_PGRAPH_INTR         0x400100
#define NV_PGRAPH_INTR_EN      0x40013c
#define NV_PGRAPH_STATUS       0x400700
#define NV_PGRAPH_TRAP         0x400108
#define NV_PGRAPH_CTXCTL_CUR   0x400784   /* current context */
#define NV_PGRAPH_CTXPROG_DATA 0x400324   /* ctxprog upload: write index to 0x400320, data here */
#define NV_PGRAPH_CTXPROG_IDX  0x400320

/* ---- PRAMIN window through BAR0 (legacy 1 MB window at 0x700000, moved by NV_PBUS_RAMIN_WINDOW) */
#define NV_PRAMIN_BASE         0x700000
#define NV_PRAMIN_SIZE         0x100000

/* ---- PDISPLAY (nvkm/engine/disp/nv50.c) - native modesetting track only */
#define NV_PDISPLAY_INTR_0     0x610020
#define NV_PDISPLAY_INTR_1     0x610024
#define NV_PDISPLAY_INTR_EN_0  0x610028
#define NV_PDISPLAY_INTR_EN_1  0x61002c

/* ---- VBIOS and legacy */
#define NV_PROM_BASE           0x300000   /* VBIOS shadow window, 64 KB (nvkm/subdev/bios/shadowrom.c) */
#define NV_PROM_SIZE           0x010000
#define NV_PRMVIO_BASE         0x0c0000   /* VGA registers mirrored at BAR0 + 0xc0000 (0x3c0-0x3df at 0x0c03c0 etc.) */

#endif /* NV50_REGS_H */
