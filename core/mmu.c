/*
 * mmu.c - NV50 GPU virtual memory.
 *
 * Phase 1. Port of nvkm/subdev/mmu/vmmnv50.c:
 *   - page directory: 0x1400 bytes, one 8-byte PDE per 32 MB of VA (two
 *     PDE formats: 4 KB and 64 KB pages, selected per PDE)
 *   - PTE (8 bytes): bit 0 present, bits 2..3 target (0 VRAM, 2 sysmem
 *     snooped, 3 sysmem non-snooped), bits 4..5 read-only/..., bits 7..9
 *     storage type (memtype), bits 12..39 physical page, upper word carries
 *     the comptag and memtype high bits; see vmmnv50.c nv50_vmm_pgt_pte()
 *   - TLB flush: wr32(0x100c80, engine << 16 | 1) and poll bit 0 clear
 * One shared VM for every channel at first (all clients see everything);
 * per-process isolation is not a goal on Win98.
 */
#include "nv50core/core.h"

int nv50_mmu_init(struct nv50_core *c) { (void)c; return NV50_ERR_UNSUPP; }
int nv50_mmu_map(struct nv50_core *c, gpu_addr va, u64 phys, u64 size, u32 memtype, nv_bool sysmem)
{ (void)c; (void)va; (void)phys; (void)size; (void)memtype; (void)sysmem; return NV50_ERR_UNSUPP; }
int nv50_mmu_unmap(struct nv50_core *c, gpu_addr va, u64 size) { (void)c; (void)va; (void)size; return NV50_ERR_UNSUPP; }
void nv50_mmu_flush(struct nv50_core *c) { (void)c; }
