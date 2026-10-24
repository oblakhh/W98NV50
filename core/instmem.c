/*
 * instmem.c - instance memory: the VRAM region holding page tables, RAMHT,
 * RAMFC and engine context objects, accessed by the CPU through BAR3
 * (or the 1 MB PRAMIN window at BAR0+0x700000 moved by 0x1700).
 *
 * Phase 1. Port of nvkm/subdev/instmem/nv50.c:
 *   - carve a region (16 MB is plenty) from the top of usable VRAM, below
 *     the VBIOS tail reservation, into c->instmem
 *   - before BAR3 has a VM, access it through the PRAMIN window:
 *       wr32(0x1700, addr >> 16); then BAR0 + 0x700000 + (addr & 0xffff)
 *   - after nv50_bar_init, BAR3 maps all of instmem linearly.
 */
#include "nv50core/core.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_regs_extra.h"

int nv50_instmem_init(struct nv50_core *c)
{
    (void)c;
    return NV50_ERR_UNSUPP;
}

u32 nv50_instmem_rd32(struct nv50_core *c, u64 off)
{
    /* PRAMIN window path, valid before and after bar init. */
    nv_wr32(c, NV_PBUS_HOST_MEM_PMEM, (u32)(off >> NV_PBUS_HOST_MEM_PMEM_OFFSET__SHR) | NV_PBUS_HOST_MEM_PMEM_TARGET_VRAM);
    return nv_rd32(c, NV_PMEM + (u32)(off & 0xffff));
}

void nv50_instmem_wr32(struct nv50_core *c, u64 off, u32 v)
{
    nv_wr32(c, NV_PBUS_HOST_MEM_PMEM, (u32)(off >> NV_PBUS_HOST_MEM_PMEM_OFFSET__SHR) | NV_PBUS_HOST_MEM_PMEM_TARGET_VRAM);
    nv_wr32(c, NV_PMEM + (u32)(off & 0xffff), v);
}
