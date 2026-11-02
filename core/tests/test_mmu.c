/*
 * test_mmu.c - NV50 VM structures and the mmu.c port, no hardware.
 *
 * The PDE/PTE encodings are checked against the field definitions
 * generated from envytools rnndb (core/hw/nv50_defs.h: G80_PDE, G80_PTE),
 * i.e. against the documentation rather than against nouveau, which the
 * code ports. Contig-block PTEs are checked with an independent decoder of
 * the rule in envytools docs/hw/memory/g80-vm.rst ("2^o adjacent pages
 * starting on 2^o page aligned boundary ... all PTEs for that range should
 * have bits 7-9 set equal to o, and linear address fields set to the
 * linear address of the *first* page in the contig block").
 */
#include "testcore.h"
#include "hw/nv50_defs.h"

static struct nv50_core core;

static void test_pde(void)
{
    struct nv50_vm_pgt pgt;
    u64 pde;

    /* no page table: nouveau writes 0xdeadcafe00000000 (vmmnv50.c
     * nv50_vmm_pde); rnndb: PT_TYPE 0 = NOT_PRESENT */
    CHECK_EQ(nv50_vm_pde(NULL, &pde), NV50_OK);
    CHECK_EQ(pde, 0xdeadcafe00000000ull);
    CHECK_EQ(pde & NV_G80_PDE_PT_TYPE__MASK, NV_G80_PDE_PT_TYPE_NOT_PRESENT);

    memset(&pgt, 0, sizeof pgt);
    pgt.shift = 12;
    pgt.pt.addr = 0x3de0000;
    pgt.pt.size = 0x100000;   /* 0x20000 PTEs */
    CHECK_EQ(nv50_vm_pde(&pgt, &pde), NV50_OK);
    CHECK_EQ(pde & NV_G80_PDE_PT_TYPE__MASK, NV_G80_PDE_PT_TYPE_4K);
    CHECK_EQ(pde & NV_G80_PDE_TARGET__MASK, NV_G80_PDE_TARGET_VRAM);
    CHECK_EQ(pde & NV_G80_PDE_PT_SIZE__MASK, NV_G80_PDE_PT_SIZE_FULL);
    CHECK_EQ(pde & NV_G80_PDE_ADDRESS__MASK, 0x3de0000);
    CHECK_EQ(pde & ~(NV_G80_PDE_PT_TYPE__MASK | NV_G80_PDE_TARGET__MASK | NV_G80_PDE_PT_SIZE__MASK |
                     NV_G80_PDE_ADDRESS__MASK), 0);

    /* nouveau's smaller small-page tables: 0x40000 bytes = 0x8000 PTEs =
     * 128 MiB of VA, which rnndb calls PT_SIZE_128M */
    pgt.pt.size = 0x40000;
    CHECK_EQ(nv50_vm_pde(&pgt, &pde), NV50_OK);
    CHECK_EQ(pde & NV_G80_PDE_PT_SIZE__MASK, NV_G80_PDE_PT_SIZE_128M);
    pgt.pt.size = 0x20000;
    CHECK_EQ(nv50_vm_pde(&pgt, &pde), NV50_OK);
    CHECK_EQ(pde & NV_G80_PDE_PT_SIZE__MASK, NV_G80_PDE_PT_SIZE_64M);
    pgt.pt.size = 0x10000;
    CHECK_EQ(nv50_vm_pde(&pgt, &pde), NV50_OK);
    CHECK_EQ(pde & NV_G80_PDE_PT_SIZE__MASK, NV_G80_PDE_PT_SIZE_32M);
    /* any other size: nouveau WARN_ONs and writes nothing (vmmnv50.c
     * nv50_vmm_pde); we log and fail instead of encoding 32M */
    pgt.pt.size = 0x8000;
    pde = 0x1111;
    fake_log_quiet(1);
    CHECK_EQ(nv50_vm_pde(&pgt, &pde), NV50_ERR_INVAL);
    fake_log_quiet(0);
    CHECK_EQ(pde, 0x1111);
    pgt.shift = 14;
    pgt.pt.size = 0x10000;
    fake_log_quiet(1);
    CHECK_EQ(nv50_vm_pde(&pgt, &pde), NV50_ERR_INVAL);
    fake_log_quiet(0);

    pgt.shift = 16;
    pgt.pt.size = 0x10000;
    pgt.pt.addr = 0x1234567000ull;   /* 40-bit address: bits 39:32 go to word 1 */
    CHECK_EQ(nv50_vm_pde(&pgt, &pde), NV50_OK);
    CHECK_EQ(pde & NV_G80_PDE_PT_TYPE__MASK, NV_G80_PDE_PT_TYPE_64K);
    CHECK_EQ(pde & NV_G80_PDE_ADDRESS__MASK, 0x1234567000ull);
    CHECK_EQ(pde >> 32, 0x12);
}

static void test_pte(void)
{
    struct nv50_vm_map m;
    u64 pte;

    memset(&m, 0, sizeof m);
    m.shift = 12;
    m.aper = 0;
    pte = nv50_vm_pte(0x00345000, &m, 0);
    CHECK(pte & NV_G80_PTE_PRESENT);
    CHECK_EQ(pte & NV_G80_PTE_TARGET__MASK, NV_G80_PTE_TARGET_VRAM);
    CHECK_EQ(pte & NV_G80_PTE_ADDRESS__MASK, 0x345000);
    CHECK_EQ(pte & NV_G80_PTE_STORAGE_TYPE__MASK, 0);
    CHECK(!(pte & NV_G80_PTE_READ_ONLY) && !(pte & NV_G80_PTE_SUPERVISOR_ONLY));

    /* every nouveau aperture lands on the rnndb target of the same meaning:
     * nv50_vmm_valid HOST -> aper 2, NCOH -> aper 3 */
    m.aper = 2;
    CHECK_EQ(nv50_vm_pte(0, &m, 0) & NV_G80_PTE_TARGET__MASK, NV_G80_PTE_TARGET_SYSRAM);
    m.aper = 3;
    CHECK_EQ(nv50_vm_pte(0, &m, 0) & NV_G80_PTE_TARGET__MASK, NV_G80_PTE_TARGET_SYSRAM_NO_SNOOP);

    /* memtype in the storage-type field; ro and priv in their bits */
    m.aper = 0;
    m.kind = 0x70;
    m.ro = NV_TRUE;
    m.priv = NV_TRUE;
    pte = nv50_vm_pte(0x12345670000ull & 0xffffff0000ull, &m, 7);
    CHECK_EQ((pte & NV_G80_PTE_STORAGE_TYPE__MASK) >> NV_G80_PTE_STORAGE_TYPE__SHIFT, 0x70);
    CHECK(pte & NV_G80_PTE_READ_ONLY);
    CHECK(pte & NV_G80_PTE_SUPERVISOR_ONLY);
    CHECK_EQ((pte & NV_G80_PTE_CONTIG_BLOCK_LOG2__MASK) >> NV_G80_PTE_CONTIG_BLOCK_LOG2__SHIFT, 7);
    CHECK_EQ(pte & NV_G80_PTE_COMPRESSION__MASK, 0);

    /* kinds: nouveau mmu/nv50.c nv50_mmu_kind table */
    CHECK(nv50_mmu_kind_valid(0x00));
    CHECK(nv50_mmu_kind_valid(0x70));
    CHECK(nv50_mmu_kind_valid(0x7a));
    CHECK(!nv50_mmu_kind_valid(0x01));
    CHECK(!nv50_mmu_kind_valid(0x7f));
    CHECK(!nv50_mmu_kind_valid(0x80));
    /* a few the table and rnndb G80_STORAGE_TYPE agree are real formats */
    CHECK(nv50_mmu_kind_valid(NV_G80_STORAGE_TYPE_S8_Z24_MS1));
    CHECK(nv50_mmu_kind_valid(NV_G80_STORAGE_TYPE_Z24_S8_MS1));
}

/* Independent check of a mapped range against g80-vm.rst. */
static void check_contig(u64 pt_addr, u32 ptei0, u32 ptes, u64 phys0, u32 shift, const struct nv50_vm_map *m)
{
    u32 i;
    for (i = ptei0; i < ptei0 + ptes; i++) {
        u64 pte = vram64(pt_addr + (u64)i * 8);
        u32 o = (u32)((pte & NV_G80_PTE_CONTIG_BLOCK_LOG2__MASK) >> NV_G80_PTE_CONTIG_BLOCK_LOG2__SHIFT);
        u32 first = i & ~(((u32)1 << o) - 1);
        u64 want_addr = phys0 + ((u64)(first - ptei0) << shift);
        CHECK(pte & NV_G80_PTE_PRESENT);
        CHECK(first >= ptei0 && first + ((u32)1 << o) <= ptei0 + ptes);   /* block inside the mapping */
        CHECK_EQ(pte & NV_G80_PTE_ADDRESS__MASK, want_addr);               /* first page's address */
        CHECK_EQ(pte, vram64(pt_addr + (u64)first * 8));                    /* identical PTEs */
        CHECK_EQ(pte & ~(NV_G80_PTE_ADDRESS__MASK | NV_G80_PTE_CONTIG_BLOCK_LOG2__MASK),
                 nv50_vm_pte(0, m, 0) & ~NV_G80_PTE_ADDRESS__MASK);
    }
    /* neighbours untouched */
    if (ptei0) CHECK_EQ(vram64(pt_addr + (u64)(ptei0 - 1) * 8), 0);
    CHECK_EQ(vram64(pt_addr + (u64)(ptei0 + ptes) * 8), 0);
}

static void test_map(void)
{
    struct nv50_vm_map m;
    struct nv50_vm_pgt *pgt;
    u64 va = NV50_VM_SMALL_BASE + 5 * 4096;
    u32 orders[8] = { 0 };
    u32 i, flushes;

    CHECK(test_bringup(&core, NULL, 2) == NV50_OK);
    memset(&m, 0, sizeof m);
    m.shift = 12;

    /* 300 small pages at an odd PTE index: blocks of 1, 2, 8, 16, 32, 64,
     * 128, 32, 16, 1 pages (vmmnv50.c nv50_vmm_pgt_pte) */
    CHECK(nv50_vm_get(&core, &core.vm, va, 300 * 4096, 12) == NV50_OK);
    CHECK(nv50_vm_map_vram(&core, &core.vm, va, 300 * 4096, 0x1230000, &m) == NV50_OK);
    pgt = &core.vm.pgt[1];
    CHECK_EQ(pgt->shift, 12);
    CHECK_EQ(pgt->pt.size, 0x100000);
    check_contig(pgt->pt.addr, 5, 300, 0x1230000, 12, &m);
    for (i = 5; i < 305; i++)
        orders[(vram32(pgt->pt.addr + (u64)i * 8) >> 7) & 7]++;
    CHECK_EQ(orders[0], 2);         /* the 1-page blocks at 5 and 304 */
    CHECK_EQ(orders[7], 128);
    CHECK_EQ(orders[5], 32 + 32);   /* the 32-page blocks at 32 and 256 */

    /* unmap clears exactly the range */
    nv50_vm_unmap(&core, &core.vm, va, 300 * 4096, 12);
    for (i = 0; i < 310; i++) CHECK_EQ(vram64(pgt->pt.addr + (u64)i * 8), 0);

    /* large pages, kind, a run crossing no PDE */
    m.shift = 16;
    m.kind = 0x70;
    CHECK(nv50_vm_get(&core, &core.vm, NV50_VM_LARGE_BASE, 70 << 16, 16) == NV50_OK);
    CHECK(nv50_vm_map_vram(&core, &core.vm, NV50_VM_LARGE_BASE, 70 << 16, 0x400000, &m) == NV50_OK);
    pgt = &core.vm.pgt[NV50_VM_LARGE_BASE >> 29];
    CHECK_EQ(pgt->shift, 16);
    CHECK_EQ(pgt->pt.size, 0x10000);
    check_contig(pgt->pt.addr, 0, 70, 0x400000, 16, &m);

    /* mixing page sizes inside one 512 MiB PDE is refused */
    CHECK(nv50_vm_get(&core, &core.vm, NV50_VM_LARGE_BASE + 0x100000, 4096, 12) != NV50_OK);

    /* BAR1 maps flush VM engine BAR (6) via 0x100c80 */
    flushes = fake_reg_writes(NV_PFB_MMU_TLB_FLUSH);
    {
        u64 off;
        CHECK(nv50_bar1_map(&core, 0x800000, 0x3000, 0, &off) == NV50_OK);
        CHECK(off >= core.bar1_ident);
        CHECK(fake_reg_writes(NV_PFB_MMU_TLB_FLUSH) > flushes);
        CHECK_EQ(fake_reg(NV_PFB_MMU_TLB_FLUSH), (NV_G80_VM_ENGINE_BAR << 16) | 1);
        nv50_bar1_unmap(&core, off, 0x3000);
    }
    /* BAR1 PTEs carry the BO's storage type, as nouveau_ttm_io_mem_reserve
     * passes mem->kind to the BAR1 mapping */
    {
        u64 off;
        struct nv50_vm_pgt *bp;
        CHECK(nv50_bar1_map(&core, 0x800000, 0x1000, 0x70, &off) == NV50_OK);
        bp = &core.bar1_vm.pgt[(off >> 29) - core.bar1_vm.pde_first];
        CHECK_EQ((vram64(bp->pt.addr + ((off & 0x1fffffff) >> 12) * 8) >> 40) & 0x7f, 0x70);
        nv50_bar1_unmap(&core, off, 0x1000);
    }
    /* kinds of type 0x01 (no bank swizzle, like memtype 0) are valid on
     * the untyped heap; bank-swizzled kinds are refused until the heap is
     * typed (bo.c, docs/hw/bringup.md "Known gaps") */
    {
        struct nv50_bo_alloc_in in;
        struct nv50_bo_alloc_out out;
        struct nv50_bo *b;
        memset(&in, 0, sizeof in);
        in.size = 0x10000;
        in.domain = NV50_BO_DOMAIN_VRAM;
        in.memtype = 0x72;                       /* type 0x02 */
        CHECK_EQ(nv50_bo_alloc(&core, &in, 0, &out), NV50_ERR_UNSUPP);
        in.memtype = 0x74;                       /* type 0x01: tiled 128-bit colour (Mesa nv50_miptree.c) */
        CHECK_EQ(nv50_bo_alloc(&core, &in, 0, &out), NV50_OK);
        b = nv50_bo_lookup(&core, out.handle);
        CHECK(b && b->memtype == 0x74);
        in.memtype = 0x70;
        CHECK_EQ(nv50_bo_alloc(&core, &in, 0, &out), NV50_OK);
        in.memtype = 0;
        CHECK_EQ(nv50_bo_alloc(&core, &in, 0, &out), NV50_OK);
        CHECK_EQ(nv50_mmu_kind_type(0x18), 0x02);
        CHECK_EQ(nv50_mmu_kind_type(0x01), 0x7f);
    }
    /* no GR context yet: nouveau's engref would flush nothing here; we
     * flush VM engine 5 (PFIFO) for the channel VM (mmu.c nv50_vm_flush) */
    flushes = fake_reg_writes(NV_PFB_MMU_TLB_FLUSH);
    m.shift = 12;
    m.kind = 0;
    CHECK(nv50_vm_map_vram(&core, &core.vm, va, 4096, 0x1230000, &m) == NV50_OK);
    CHECK_EQ(fake_reg_writes(NV_PFB_MMU_TLB_FLUSH), flushes + 1);
    CHECK_EQ(fake_reg(NV_PFB_MMU_TLB_FLUSH), (NV_G80_VM_ENGINE_PFIFO << 16) | 1);

    /* VA allocator: windows and alignment */
    {
        gpu_addr a, b;
        CHECK(nv50_mmu_map(&core, NV50_BO_DOMAIN_VRAM, 0x500000, 0x1000, 0, 12, &a) == NV50_OK);
        CHECK(a >= NV50_VM_SMALL_BASE && a < NV50_VM_LARGE_BASE);
        CHECK(nv50_mmu_map(&core, NV50_BO_DOMAIN_VRAM, 0x600000, 0x20000, 0x70, 16, &b) == NV50_OK);
        CHECK(b >= NV50_VM_LARGE_BASE && (b & 0xffff) == 0);
        CHECK(nv50_mmu_map(&core, NV50_BO_DOMAIN_VRAM, 0x600000, 0x20000, 0x01, 16, &b) == NV50_ERR_INVAL);
        CHECK(nv50_mmu_map(&core, NV50_BO_DOMAIN_SYSMEM, 0x100000000ull, 0x2000, 0, 16, &b) == NV50_ERR_INVAL);
        CHECK(nv50_mmu_map(&core, NV50_BO_DOMAIN_SYSMEM, 0x100000000ull, 0x2000, 0, 12, &b) == NV50_OK);
        /* host pages: one PTE each, aperture 2, no contig blocks */
        pgt = &core.vm.pgt[b >> 29];
        i = (u32)((b & 0x1fffffff) >> 12);
        CHECK_EQ(vram64(pgt->pt.addr + (u64)i * 8), nv50_vm_pte(0x100000000ull, &(struct nv50_vm_map){ 12, 2, 0, 0, 0 }, 0));
    }
    nv50_core_close(&core);
}

int main(void)
{
    test_pde();
    test_pte();
    test_map();
    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
