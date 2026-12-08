/* SPDX-License-Identifier: MIT */
/*
 * mmu.c - NV50 GPU virtual memory.
 *
 * Port of nouveau nvkm/subdev/mmu/vmmnv50.c (PDE/PTE encoding, join, flush),
 * the parts of mmu/vmm.c that drive it (nvkm_vmm_iter: PT allocation, PDE
 * write, PTE write, flush points) and mmu/nv50.c / g84.c (pd_offset 0x200,
 * kind table). torvalds/linux @ 5b0764a53235. From source, unverified on
 * hardware.
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Structure (envytools docs/hw/memory/g80-vm.rst agrees): two levels. The
 * page directory has 0x800 8-byte PDEs, each covering 512 MiB, and lives
 * inside every instance block that uses the VM, at 0x200 on G84+. A PDE
 * points at a page table of 4 KiB pages (0x20000 PTEs, 1 MiB) or 64 KiB
 * pages (0x2000 PTEs, 64 KiB); nouveau always allocates full-size tables
 * (vmm.c nvkm_vmm_ref_hwpt: size = desc->size << desc->bits).
 *
 * Divergences (docs/hw/bringup.md):
 *  - page tables are never freed once allocated (nouveau frees a PT when its
 *    last PTE reference goes and rewrites the PDE); a PT is 1 MiB per
 *    512 MiB of small-page VA, so this is cheap and avoids PDE churn;
 *  - the shared VM's VA allocator splits small and large pages into fixed
 *    windows (NV50_VM_SMALL_BASE / NV50_VM_LARGE_BASE) instead of nouveau's
 *    per-allocation page_block alignment; the effect, no PDE mixing page
 *    sizes, is the same.
 */
#include "nv50core/core.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_defs.h"

/* mmu/g84.c g84_mmu .vmm = { .., nv50_vmm_new, false, 0x0200 }: pd_offset */
#define NV50_VMM_PD_OFFSET   0x200
#define NV50_PDE_SHIFT       29          /* mmu/vmmnv50.c .page_block = 1 << 29 */

/* mmu/vmmnv50.c nv50_vmm_desc_12 / _16: { PGT, bits, 8, 0x1000 } */
static u32 pt_bits(u32 shift)  { return shift == 12 ? 17 : 13; }
static u32 pt_size(u32 shift)  { return 8u << pt_bits(shift); }   /* desc->size * (1 << desc->bits) */

/* mmu/nv50.c nv50_mmu_kind(): 0x01 no bank swizzle, 0x02 swizzled, 0x7f invalid */
static const u8 nv50_kind[128] = {
    0x01, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, /* 0x00 */
    0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f,
    0x01, 0x01, 0x01, 0x01, 0x7f, 0x7f, 0x7f, 0x7f, /* 0x10 */
    0x02, 0x02, 0x02, 0x02, 0x7f, 0x7f, 0x7f, 0x7f,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x7f, /* 0x20 */
    0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x7f,
    0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, /* 0x30 */
    0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, /* 0x40 */
    0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x7f, 0x7f,
    0x7f, 0x7f, 0x7f, 0x7f, 0x01, 0x01, 0x01, 0x7f, /* 0x50 */
    0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x7f, /* 0x60 */
    0x01, 0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02,
    0x01, 0x7f, 0x02, 0x7f, 0x01, 0x7f, 0x02, 0x7f, /* 0x70 */
    0x01, 0x01, 0x02, 0x02, 0x01, 0x01, 0x7f, 0x7f
};

/* mmu/vmmnv50.c nv50_vmm_valid: kind >= kindn || kindm[kind] == kind_inv -> -EINVAL */
nv_bool nv50_mmu_kind_valid(u32 kind)
{
    return kind < 128 && nv50_kind[kind] != 0x7f;
}

/* nv50_kind[]: 0x01 no bank swizzle, 0x02 bank swizzled, 0x7f invalid */
u32 nv50_mmu_kind_type(u32 kind)
{
    return kind < 128 ? nv50_kind[kind] : 0x7f;
}

/* mmu/vmmnv50.c nv50_vmm_pde */
int nv50_vm_pde(const struct nv50_vm_pgt *pgt, u64 *pdata)
{
    u64 data = 0xdeadcafe00000000ull;
    if (pgt && pgt->shift) {
        switch (pgt->shift) {
        case 16: data = 0x00000001; break;
        case 12:
            data = 0x00000003;
            switch (pgt->pt.size) {
            case 0x100000: data |= 0x00000000; break;
            case 0x040000: data |= 0x00000020; break;
            case 0x020000: data |= 0x00000040; break;
            case 0x010000: data |= 0x00000060; break;
            default:
                /* nouveau: WARN_ON(1); return false */
                os_err("mmu: small-page table of unexpected size %llx", (unsigned long long)pgt->pt.size);
                return NV50_ERR_INVAL;
            }
            break;
        default:
            os_err("mmu: page table with unexpected page shift %u", pgt->shift);
            return NV50_ERR_INVAL;
        }
        data |= 0x00000000;   /* NVKM_MEM_TARGET_VRAM: page tables live in instance memory */
        data |= pgt->pt.addr;
    }
    *pdata = data;
    return NV50_OK;
}

/* The "type" part of a PTE, mmu/vmmnv50.c nv50_vmm_valid():
 *   BIT(0) valid | ro << 3 | aper << 4 | priv << 6 | kind << 40
 * and, for a compressed map, comp << 47 | first tag cell << 49
 * (vmmnv50.c:307-313; rnndb G80_PTE COMPRESSION and TAG), plus the
 * contiguous-block order nv50_vmm_pgt_pte() ORs in at bit 7. */
u64 nv50_vm_pte(u64 addr, const struct nv50_vm_map *map, u32 log2blk)
{
    u64 type = 1;
    type |= (u64)(map->ro ? 1 : 0) << 3;
    type |= (u64)map->aper << 4;
    type |= (u64)(map->priv ? 1 : 0) << 6;
    type |= (u64)map->kind << 40;
    if (map->comp) {
        type |= (u64)(map->comp & 3) << 47;
        type |= (u64)(map->tag & (NV50_COMPTAG_MAX - 1)) << 49;
    }
    return (addr + type) | ((u64)log2blk << 7);
}

int nv50_vm_new(struct nv50_core *c, struct nv50_vm *vm, const char *name, u64 start, u64 size)
{
    (void)c;
    os_memset(vm, 0, sizeof *vm);
    if (size == 0 || start + size > NV50_VM_LIMIT) return NV50_ERR_INVAL;
    vm->name = name;
    vm->start = start;
    vm->limit = start + size;
    vm->pde_first = (u32)(start >> NV50_PDE_SHIFT);
    vm->pde_count = (u32)((vm->limit - 1) >> NV50_PDE_SHIFT) - vm->pde_first + 1;
    vm->pgt = (struct nv50_vm_pgt *)os_malloc(vm->pde_count * (u32)sizeof(struct nv50_vm_pgt));
    if (!vm->pgt) return NV50_ERR_NOMEM;
    os_memset(vm->pgt, 0, vm->pde_count * (u32)sizeof(struct nv50_vm_pgt));
    return NV50_OK;
}

void nv50_vm_del(struct nv50_core *c, struct nv50_vm *vm)
{
    u32 i;
    if (!vm->pgt) return;
    for (i = 0; i < vm->pde_count; i++)
        if (vm->pgt[i].shift) nv50_gpuobj_del(c, &vm->pgt[i].pt);
    os_free(vm->pgt);
    os_memset(vm, 0, sizeof *vm);
}

/* mmu/vmmnv50.c nv50_vmm_join */
int nv50_vm_join(struct nv50_core *c, struct nv50_vm *vm, const struct nv50_gpuobj *inst)
{
    u32 pdei;
    u64 data;
    int r = NV50_OK;
    if (vm->njoin >= NV50_VM_MAX_JOIN) return NV50_ERR_NOMEM;
    vm->join[vm->njoin++] = inst->addr;
    NV_SRC("subdev/mmu/vmmnv50.c:360 nv50_vmm_join");
    for (pdei = 0; pdei < vm->pde_count; pdei++) {
        if ((r = nv50_vm_pde(&vm->pgt[pdei], &data)) != NV50_OK) break;   /* ret = -EINVAL; break */
        nv50_wo64(c, inst, NV50_VMM_PD_OFFSET + (vm->pde_first + pdei) * 8, data);
    }
    nv50_instmem_done(c);
    return r;
}

/* mmu/vmmnv50.c nv50_vmm_part */
void nv50_vm_part(struct nv50_core *c, struct nv50_vm *vm, const struct nv50_gpuobj *inst)
{
    u32 i;
    (void)c;
    for (i = 0; i < vm->njoin; i++) {
        if (vm->join[i] != inst->addr) continue;
        vm->join[i] = vm->join[--vm->njoin];
        return;
    }
}

/* mmu/vmmnv50.c nv50_vmm_flush: for each engine with a reference on the VM
 * (subdev enum order: BAR before GR), write engine << 16 | 1 to 0x100c80 and
 * wait. GR goes through the "unfortunate hw bug workaround"
 * g84_gr_tlb_flush (gr/g84.c); g84_gr has .tlb_flush, so the plain id-0
 * write is never used for GR.
 *
 * Divergence (ours, docs/hw/bringup.md "TLB flushes"): for the shared
 * channel VM we also flush VM engine 5 (PFIFO: pushbuffer and IB reads,
 * envytools g80-vm.rst) on every change. GR is flushed only while it holds
 * a context on the VM (engref), as nouveau does; changes made while it has
 * none are remembered (gr_tlb_stale) and GR's TLB is flushed once when the
 * next GR context is created on the VM (gr.c grctx_new, ours: nouveau does
 * not, and whether a context load invalidates GR's TLB on the card is an
 * open question). nouveau flushes only engines with an engine context, so a VA freed and reused for a new pushbuffer can be
 * translated through PFIFO's stale TLB entry; simgpu, which keeps per-engine
 * TLBs stale until flushed as g80-vm.rst describes, shows exactly that
 * (core/tests/sim/test_sim_bringup.c "VA reuse"). Whether the card also
 * invalidates PFIFO's TLB on a channel switch is an open question. */
static void flush_engine(struct nv50_core *c, struct nv50_vm *vm, u32 engine, const char *src)
{
    NV_SRC_SCOPE(src);
    nv_wr32(c, NV_PFB_MMU_TLB_FLUSH, (engine << 16) | 1);
    NV_SRC("subdev/mmu/vmmnv50.c:217 nv50_vmm_flush");
    if (nv50_wait_eq(c, NV_PFB_MMU_TLB_FLUSH, NV_PFB_MMU_TLB_FLUSH_TRIGGER, 0, 2000))
        os_err("mmu: %s: engine %x mmu invalidate timeout", vm->name, engine);
    NV_SRC_END();
}

void nv50_vm_flush(struct nv50_core *c, struct nv50_vm *vm)
{
    if (vm->engref_bar)
        flush_engine(c, vm, NV_G80_VM_ENGINE_BAR, "subdev/mmu/vmmnv50.c:215 nv50_vmm_flush BAR");
    if (vm->engref_gr)
        nv50_gr_tlb_flush(c);
    else
        vm->gr_tlb_stale = NV_TRUE;   /* flushed when GR next gets a context (gr.c grctx_new) */
    if (vm->chan_vm)
        flush_engine(c, vm, NV_G80_VM_ENGINE_PFIFO, "subdev/mmu/vmmnv50.c:215 nv50_vmm_flush (ours: PFIFO, id 5)");
}

/* mmu/vmm.c nvkm_vmm_ref_hwpt: page table for PDE pdei (allocated zeroed
 * through nvkm_mmu_ptc_get(mmu, size, 0x1000, zero = true)), then the PDE
 * written into every joined instance block (nv50_vmm_pgd_pde). Returns 1 if
 * *wrote = 1 if a PDE was written (the caller flushes). */
static int ref_pt(struct nv50_core *c, struct nv50_vm *vm, u32 pdei, u32 shift, int *wrote)
{
    struct nv50_vm_pgt *pgt = &vm->pgt[pdei - vm->pde_first];
    u64 data;
    u32 i;
    int r;

    if (pgt->shift == shift) return NV50_OK;
    if (pgt->shift) {
        os_err("mmu: %s: PDE %x has %u-bit pages, %u-bit mapping refused", vm->name, pdei, pgt->shift, shift);
        return NV50_ERR_INVAL;
    }
    r = nv50_gpuobj_new(c, pt_size(shift), 0x1000, NV_TRUE, NULL, &pgt->pt);
    if (r) return r;
    pgt->shift = shift;
    /* mmu/vmmnv50.c nv50_vmm_pgd_pde: if nv50_vmm_pde fails nothing is
     * written; then one kmap/wo64/done per joined block */
    if ((r = nv50_vm_pde(pgt, &data)) != NV50_OK) {
        nv50_gpuobj_del(c, &pgt->pt);
        pgt->shift = 0;
        return r;
    }
    for (i = 0; i < vm->njoin; i++) {
        struct nv50_gpuobj inst;
        os_memset(&inst, 0, sizeof inst);
        inst.addr = vm->join[i];
        NV_SRC("subdev/mmu/vmmnv50.c:156 nv50_vmm_pgd_pde");
        nv50_wo64(c, &inst, NV50_VMM_PD_OFFSET + pdei * 8, data);
        nv50_instmem_done(c);
    }
    *wrote = 1;
    return NV50_OK;
}

/* nvkm_vmm_get/nvkm_vmm_ptes_get: make sure page tables exist for the range. */
int nv50_vm_get(struct nv50_core *c, struct nv50_vm *vm, u64 va, u64 size, u32 shift)
{
    u64 end = va + size;
    u32 pdei;
    int r, flush = 0;

    if (va < vm->start || end > vm->limit || size == 0) return NV50_ERR_INVAL;
    if ((va | size) & (((u64)1 << shift) - 1)) return NV50_ERR_INVAL;
    for (pdei = (u32)(va >> NV50_PDE_SHIFT); pdei <= (u32)((end - 1) >> NV50_PDE_SHIFT); pdei++) {
        r = ref_pt(c, vm, pdei, shift, &flush);
        if (r) {
            if (flush) nv50_vm_flush(c, vm);
            return r;
        }
    }
    if (flush) nv50_vm_flush(c, vm);   /* vmm.c nvkm_vmm_iter -> nvkm_vmm_flush */
    return NV50_OK;
}

/* mmu/vmm.c nvkm_vmm_boot: page tables for the whole range, smallest page. */
int nv50_vm_boot(struct nv50_core *c, struct nv50_vm *vm)
{
    return nv50_vm_get(c, vm, vm->start, vm->limit - vm->start, 12);
}

static struct nv50_vm_pgt *pgt_of(struct nv50_vm *vm, u64 va)
{
    return &vm->pgt[(u32)(va >> NV50_PDE_SHIFT) - vm->pde_first];
}

/* mmu/vmmnv50.c nv50_vmm_pgt_pte: contiguous memory, contig-block orders.
 * Every PTE of a block is the block's first page's, the tag included
 * (`data = next | log2blk << 7` written pten times); the next block
 * starts pten pages on: map->next = 1 << shift, plus comp << 49 for a
 * compressed map (vmmnv50.c:39, 55-56, 310-313), i.e. `comp` cells a page. */
static void pgt_pte(struct nv50_core *c, struct nv50_gpuobj *pt, u32 ptei, u32 ptes,
                    const struct nv50_vm_map *map, u64 addr)
{
    u64 next = nv50_vm_pte(addr, map, 0), data;
    u64 step = ((u64)1 << map->shift) + ((u64)(map->comp & 3) << 49);
    u32 pten;
    int log2blk;

    while (ptes) {
        for (log2blk = 7; log2blk >= 0; log2blk--) {
            pten = (u32)1 << log2blk;
            if (ptes >= pten && (ptei & (pten - 1)) == 0)
                break;
        }
        pten = (u32)1 << log2blk;
        data = next | ((u64)log2blk << 7);
        next += (u64)pten * step;          /* map->next = 1 << page->shift | ctag */
        ptes -= pten;
        while (pten--)
            nv50_wo64(c, pt, ptei++ * 8, data);
    }
}

/* nvkm_vmm_map -> VMM_MAP_ITER_MEM(nv50_vmm_pgt_pte), per page table:
 * nvkm_kmap; PTEs; nvkm_done. Then nvkm_vmm_flush. */
int nv50_vm_map_vram(struct nv50_core *c, struct nv50_vm *vm, u64 va, u64 size,
                     u64 vram, const struct nv50_vm_map *map)
{
    u64 end = va + size;
    struct nv50_vm_map m = *map;        /* m.tag: the first cell of the next page table's run */
    if (m.comp && m.shift != 16) return NV50_ERR_INVAL;   /* xVxC: 64 KiB pages only */
    while (va < end) {
        struct nv50_vm_pgt *pgt = pgt_of(vm, va);
        u32 ptei = (u32)((va & (((u64)1 << NV50_PDE_SHIFT) - 1)) >> m.shift);
        u32 pten = (u32)1 << pt_bits(m.shift);
        u64 left = (end - va) >> m.shift;
        u32 ptes = left < (u64)(pten - ptei) ? (u32)left : pten - ptei;
        if (pgt->shift != m.shift) return NV50_ERR_INVAL;   /* nv50_vm_get first */
        NV_SRC("subdev/mmu/vmmnv50.c:53 nv50_vmm_pgt_pte");
        pgt_pte(c, &pgt->pt, ptei, ptes, &m, vram);
        nv50_instmem_done(c);
        va += (u64)ptes << m.shift;
        vram += (u64)ptes << m.shift;
        m.tag += ptes * m.comp;          /* vmmnv50.c:39 map->type += ptes * map->ctag */
    }
    nv50_vm_flush(c, vm);
    return NV50_OK;
}

/* mmu/vmmnv50.c nv50_vmm_pgt_dma, PAGE_SHIFT case: one PTE per 4 KiB host
 * page, data = dma address + type, no contig blocks. The host pages here are
 * one bus-contiguous range (os_pinned); a page list comes with the VxD. */
int nv50_vm_map_dma(struct nv50_core *c, struct nv50_vm *vm, u64 va, u64 size,
                    u64 bus, const struct nv50_vm_map *map)
{
    u64 end = va + size;
    if (map->shift != 12 || map->comp) return NV50_ERR_INVAL;   /* host pages never compress (vmmnv50.c:294) */
    while (va < end) {
        struct nv50_vm_pgt *pgt = pgt_of(vm, va);
        u32 ptei = (u32)((va & (((u64)1 << NV50_PDE_SHIFT) - 1)) >> 12);
        u32 pten = (u32)1 << pt_bits(12);
        u64 left = (end - va) >> 12;
        u32 ptes = left < (u64)(pten - ptei) ? (u32)left : pten - ptei;
        if (pgt->shift != 12) return NV50_ERR_INVAL;
        NV_SRC("subdev/mmu/vmmnv50.c:73 nv50_vmm_pgt_dma");
        va += (u64)ptes << 12;
        while (ptes--) {
            nv50_wo64(c, &pgt->pt, ptei++ * 8, nv50_vm_pte(bus, map, 0));
            bus += 4096;
        }
        nv50_instmem_done(c);
    }
    nv50_vm_flush(c, vm);
    return NV50_OK;
}

/* nvkm_vmm_unmap -> mmu/vmmnv50.c nv50_vmm_pgt_unmap: VMM_FO064(pt, 0, ptes),
 * one nvkm_fill (kmap .. done) per page table, then flush. */
void nv50_vm_unmap(struct nv50_core *c, struct nv50_vm *vm, u64 va, u64 size, u32 shift)
{
    u64 end = va + size;
    while (va < end) {
        struct nv50_vm_pgt *pgt = pgt_of(vm, va);
        u32 ptei = (u32)((va & (((u64)1 << NV50_PDE_SHIFT) - 1)) >> shift);
        u32 pten = (u32)1 << pt_bits(shift);
        u64 left = (end - va) >> shift;
        u32 ptes = left < (u64)(pten - ptei) ? (u32)left : pten - ptei;
        va += (u64)ptes << shift;
        if (pgt->shift != shift) continue;
        NV_SRC("subdev/mmu/vmmnv50.c:94 nv50_vmm_pgt_unmap");
        while (ptes--)
            nv50_wo64(c, &pgt->pt, ptei++ * 8, 0);
        nv50_instmem_done(c);
    }
    nv50_vm_flush(c, vm);
}

/* ---------------------------------------------------------------- shared VM */

/* One VM for every channel (docs/design.md "Shared GPU core": per-process
 * isolation is not a goal on Win98). Covers the full 40-bit space like
 * nouveau's client VMMs (vmm.c nvkm_vmm_ctor: limit = 1ULL << bits). */
int nv50_mmu_init(struct nv50_core *c)
{
    int r;
    if (!c->instmem_ready) return NV50_ERR_HW;
    if ((r = nv50_vm_new(c, &c->vm, "chan", 0, NV50_VM_LIMIT)) != NV50_OK) return r;
    c->vm.chan_vm = NV_TRUE;
    if ((r = vram_heap_init_gran(&c->va_small, NV50_VM_SMALL_BASE,
                                 NV50_VM_LARGE_BASE - NV50_VM_SMALL_BASE, 0x1000)) != NV50_OK) return r;
    if ((r = vram_heap_init_gran(&c->va_large, NV50_VM_LARGE_BASE,
                                 NV50_VM_LIMIT - NV50_VM_LARGE_BASE, 0x10000)) != NV50_OK) return r;
    c->mmu_ready = NV_TRUE;
    return NV50_OK;
}

void nv50_mmu_fini(struct nv50_core *c)
{
    if (!c->mmu_ready) return;
    nv50_vm_del(c, &c->vm);
    vram_heap_fini(&c->va_small);
    vram_heap_fini(&c->va_large);
    c->mmu_ready = NV_FALSE;
}

/* Allocate VA, make page tables, map. VRAM goes to aperture 0 with the
 * memtype; sysmem to aperture 2 (NVKM_MEM_TARGET_HOST, snooped). */
int nv50_mmu_map(struct nv50_core *c, u32 domain, u64 phys, u64 size, u32 memtype, u32 shift, gpu_addr *va)
{
    return nv50_mmu_map_comp(c, domain, phys, size, memtype, shift, NV_G80_COMPRESSION_NONE, 0, va);
}

int nv50_mmu_map_comp(struct nv50_core *c, u32 domain, u64 phys, u64 size, u32 memtype, u32 shift,
                      u32 comp, u32 tag, gpu_addr *va)
{
    struct nv50_vm_map map;
    struct vram_heap *h = shift == 16 ? &c->va_large : &c->va_small;
    u64 at;
    int r;

    if (!c->mmu_ready) return NV50_ERR_HW;
    if (!nv50_mmu_kind_valid(memtype)) return NV50_ERR_INVAL;
    if (domain != NV50_BO_DOMAIN_VRAM && (shift != 12 || memtype != 0)) return NV50_ERR_INVAL;
    size = NV_ALIGN(size, (u64)1 << shift);
    if (comp) {
        /* mmu/vmmnv50.c nv50_vmm_valid: aper != 0 or a page type without
         * NVKM_VMM_PAGE_COMP (only the 64 KiB page has it, vmmnv50.c:374)
         * -> -EINVAL. Ours on top: the cells must be one allocated run
         * of exactly the size's count, so two mappings can never share a
         * cell by mistake (plan section 5). */
        u32 n = (u32)(size >> 16) * comp;
        if (comp > NV_G80_COMPRESSION_DOUBLE || domain != NV50_BO_DOMAIN_VRAM || shift != 16) {
            os_err("mmu: compression %u refused for %s with %u-bit pages (VRAM, 64 KiB pages only)", comp,
                   domain == NV50_BO_DOMAIN_VRAM ? "VRAM" : "system memory", shift);
            return NV50_ERR_INVAL;
        }
        if (!nv50_comptag_owned(c, tag, n)) {
            os_err("mmu: tag cells %u..%u (of %u) are not one allocated run: compressed map refused", tag, tag + n - 1,
                   c->ntags);
            return NV50_ERR_INVAL;
        }
    }
    if ((r = vram_alloc(h, size, (u64)1 << shift, &at)) != NV50_OK) return r;
    if ((r = nv50_vm_get(c, &c->vm, at, size, shift)) != NV50_OK) {
        vram_free(h, at);
        return r;
    }
    os_memset(&map, 0, sizeof map);
    map.shift = shift;
    map.kind = memtype;
    map.comp = comp;
    map.tag = comp ? tag : 0;
    if (domain == NV50_BO_DOMAIN_VRAM) {
        map.aper = 0;
        r = nv50_vm_map_vram(c, &c->vm, at, size, phys, &map);
    } else {
        map.aper = 2;
        r = nv50_vm_map_dma(c, &c->vm, at, size, phys, &map);
    }
    if (r) {
        vram_free(h, at);
        return r;
    }
    *va = at;
    return NV50_OK;
}

void nv50_mmu_unmap(struct nv50_core *c, gpu_addr va, u64 size, u32 shift)
{
    if (!c->mmu_ready || !va) return;
    size = NV_ALIGN(size, (u64)1 << shift);
    nv50_vm_unmap(c, &c->vm, va, size, shift);
    vram_free(shift == 16 ? &c->va_large : &c->va_small, va);
}

void nv50_mmu_flush(struct nv50_core *c)
{
    nv50_vm_flush(c, &c->vm);
}
