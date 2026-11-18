/* SPDX-License-Identifier: MIT */
/* test_simgpu_vm.c - DMA objects, page tables (4K/64K pages, contig
 * blocks, sysram targets), faults and their PFB record, stale TLBs until
 * a flush, and the BAR1/BAR3 CPU windows. Uses the model's internal
 * translation entry point (sg_internal.h) for the unit checks. */
#include "sgt.h"
#include "sg_internal.h"

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

static struct sg_vmctx ctx_gr(void)
{
    struct sg_vmctx c;
    c.inst = INST;
    c.inst_tgt = 0;
    c.eng = NV_G80_VM_ENGINE_PGRAPH;
    c.client = NV_G80_VM_CLIENT_DISPATCH;
    c.sub = 4;
    return c;
}

static int xl(struct sgt *t, const struct sg_vmctx *c, const struct sg_dmaobj *o, u64 a, int wr,
              u32 *tgt, u64 *phys, u32 *reason)
{
    return sg_xlate(t->g, c, o, a, 4, wr ? SG_XL_WRITE : 0, tgt, phys, reason);
}

static void test_translate(void)
{
    struct sgt t;
    struct sg_vmctx c = ctx_gr();
    struct sg_dmaobj vm, small, ro, usevm, null;
    static u32 host[0x4000];
    u32 tgt, r, v;
    u64 phys;
    sgt_full(&t);
    sg_dmaobj_read(t.g, INST, 0, DMA_VM_OFF >> 4, &vm);
    sg_dmaobj_read(t.g, INST, 0, DMA_SMALL_OFF >> 4, &small);
    sg_dmaobj_read(t.g, INST, 0, DMA_RO_OFF >> 4, &ro);
    sg_dmaobj_read(t.g, INST, 0, 0, &null);
    sgt_dmaobj(&t, INST + 0x10060, DMA_FLAGS_VM_RW & ~NV_G80_DMAOBJ_FLAGS_ACCESSRW__MASK, 0, 0xffffffffffull);
    sg_dmaobj_read(t.g, INST, 0, 0x1006, &usevm);
    CHECK(vm.valid && vm.target == 0 && vm.limit == 0xffffffffffull);

    /* 4 KiB pages, identity mapped */
    CHECK_EQ(xl(&t, &c, &vm, DATA + 0x123, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(tgt, SG_TGT_VRAM);
    CHECK_EQ(phys, DATA + 0x123);
    /* DMA object base is added: small has base DATA */
    CHECK_EQ(xl(&t, &c, &small, 0x10, 1, &tgt, &phys, &r), 0);
    CHECK_EQ(phys, DATA + 0x10);

    /* 64 KiB pages at VA 0x20000000 (PDE 1) */
    sgt_pte(&t, PT64K, 0, 0x2200000, PTE_VRAM);
    sgt_pte(&t, PT64K, 1, 0x80000000ull, NV_G80_PTE_PRESENT | NV_G80_PTE_TARGET_SYSRAM);
    /* contig block of order 2: four identical PTEs naming the first page */
    sgt_pte(&t, PT64K, 4, 0x2400000, PTE_VRAM | 2u << NV_G80_PTE_CONTIG_BLOCK_LOG2__SHIFT);
    sgt_pte(&t, PT64K, 5, 0x2400000, PTE_VRAM | 2u << NV_G80_PTE_CONTIG_BLOCK_LOG2__SHIFT);
    sgt_pte(&t, PT64K, 6, 0x2400000, PTE_VRAM | 2u << NV_G80_PTE_CONTIG_BLOCK_LOG2__SHIFT);
    sgt_pte(&t, PT64K, 7, 0x2400000, PTE_VRAM | 2u << NV_G80_PTE_CONTIG_BLOCK_LOG2__SHIFT);
    CHECK_EQ(xl(&t, &c, &vm, 0x2000f678ull, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(phys, 0x220f678);
    CHECK_EQ(xl(&t, &c, &vm, 0x20050010ull, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(phys, 0x2410010);
    CHECK_EQ(xl(&t, &c, &vm, 0x2007fffcull, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(phys, 0x243fffc);
    /* sysram target: reads/writes reach the registered host memory */
    CHECK_EQ(simgpu_sysmem_add(t.g, 0x80000000ull, host, sizeof(host)), 0);
    CHECK_EQ(xl(&t, &c, &vm, 0x20010008ull, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(tgt, SG_TGT_SYS);
    CHECK_EQ(phys, 0x80000008ull);
    host[2] = 0x5a5a1234u;
    CHECK_EQ(sg_dma_read(t.g, &c, &vm, 0x20010008ull, &v, 4), 0);
    CHECK_EQ(v, 0x5a5a1234u);
    v = 77;
    CHECK_EQ(sg_dma_write(t.g, &c, &vm, 0x2001fffcull, &v, 4), 0);
    CHECK_EQ(host[0x3fff], 77);
    /* an access crossing a page boundary is split per page */
    vwr(&t, 0x2200000 + 0xfffc, 0x11111111u);
    vwr(&t, 0x2200000 + 0x10000, 0x22222222u);  /* not where VA 0x20010000 goes */
    host[0] = 0x33333333u;
    {
        u32 two[2];
        CHECK_EQ(sg_dma_read(t.g, &c, &vm, 0x2000fffcull, two, 8), 0);
        CHECK_EQ(two[0], 0x11111111u);
        CHECK_EQ(two[1], 0x33333333u);
    }
    CHECK_EQ(simgpu_error_count(t.g), 0);

    /* faults, each with its G80_VM_FAULT reason */
    CHECK(xl(&t, &c, &vm, 0x1000, 0, &tgt, &phys, &r) != 0);
    CHECK_EQ(r, NV_G80_VM_FAULT_PAGE_NOT_PRESENT);
    CHECK(xl(&t, &c, &vm, 0x4000000, 0, &tgt, &phys, &r) != 0);       /* PT_SIZE 64M */
    CHECK_EQ(r, NV_G80_VM_FAULT_PT_TOO_SHORT);
    CHECK(xl(&t, &c, &vm, 0x40000000ull, 0, &tgt, &phys, &r) != 0);   /* PDE 2 empty */
    CHECK_EQ(r, NV_G80_VM_FAULT_PT_NOT_PRESENT);
    CHECK(xl(&t, &c, &small, 0x1000, 0, &tgt, &phys, &r) != 0);
    CHECK_EQ(r, NV_G80_VM_FAULT_DMAOBJ_LIMIT);
    CHECK_EQ(xl(&t, &c, &small, 0xffc, 0, &tgt, &phys, &r), 0);        /* limit inclusive */
    CHECK(sg_xlate(t.g, &c, &small, 0xffd, 4, 0, &tgt, &phys, &r) != 0);
    CHECK_EQ(r, NV_G80_VM_FAULT_DMAOBJ_LIMIT);
    CHECK(xl(&t, &c, &null, 0, 0, &tgt, &phys, &r) != 0);
    CHECK_EQ(r, NV_G80_VM_FAULT_NULL_DMAOBJ);
    CHECK(xl(&t, &c, &ro, DATA, 1, &tgt, &phys, &r) != 0);              /* DMA object RO */
    CHECK_EQ(r, NV_G80_VM_FAULT_PAGE_READ_ONLY);
    CHECK_EQ(xl(&t, &c, &ro, DATA, 0, &tgt, &phys, &r), 0);
    sgt_pte(&t, PT4K, 0x1100, 0x1100000, PTE_VRAM | NV_G80_PTE_READ_ONLY);
    CHECK(xl(&t, &c, &usevm, 0x1100000, 1, &tgt, &phys, &r) != 0);      /* PTE RO */
    CHECK_EQ(r, NV_G80_VM_FAULT_PAGE_READ_ONLY);
    CHECK_EQ(xl(&t, &c, &vm, 0x1100000, 1, &tgt, &phys, &r), 0);        /* DMA object overrides RW */
    sgt_pte(&t, PT64K, 8, 0x5000000, PTE_VRAM);                         /* past 64 MiB */
    CHECK(xl(&t, &c, &vm, 0x20080000ull, 0, &tgt, &phys, &r) != 0);
    CHECK_EQ(r, NV_G80_VM_FAULT_VRAM_LIMIT);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_FAULT, ~0u), 9);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_VM_FAULT), 9);
    sgt_pte(&t, PT64K, 9, 0x2500000, NV_G80_PTE_PRESENT | NV_G80_PTE_TARGET_P2P);
    CHECK(xl(&t, &c, &vm, 0x20090000ull, 0, &tgt, &phys, &r) != 0);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_BAD_TARGET), 1);
    sgt_close(&t);
}

static void test_fault_record(void)
{
    struct sgt t;
    struct sg_vmctx c = ctx_gr();
    struct sg_dmaobj vm;
    u32 tgt, r, w[6], i, ctl;
    u64 phys;
    sgt_full(&t);
    sg_dmaobj_read(t.g, INST, 0, DMA_VM_OFF >> 4, &vm);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFB_MMU_VM_FAULT) >> 31, 0);
    CHECK(sg_xlate(t.g, &c, &vm, 0x12345678ull, 4, SG_XL_WRITE, &tgt, &phys, &r) != 0);
    CHECK(sg_xlate(t.g, &c, &vm, 0x2000, 4, 0, &tgt, &phys, &r) != 0);    /* second: not latched */
    ctl = simgpu_rd32(t.g, NV_PFB_MMU_VM_FAULT);
    CHECK_EQ(ctl >> 31, 1);
    /* the read-out sequence of nouveau's nv50_fb_intr */
    for (i = 0; i < 6; i++) {
        simgpu_wr32(t.g, NV_PFB_MMU_VM_FAULT, (ctl & 0x00ffffffu) | i << 24);
        w[i] = simgpu_rd32(t.g, NV_PFB_MMU_VM_FAULT + 4);
    }
    CHECK_EQ(w[0] & 0xf, NV_G80_VM_ENGINE_PGRAPH);
    CHECK_EQ((w[0] >> 4) & 0xf, NV_G80_VM_FAULT_PT_TOO_SHORT);     /* PDE 0's table covers 64M */
    CHECK_EQ((w[0] >> 8) & 0xf, NV_G80_VM_CLIENT_DISPATCH);
    CHECK_EQ((w[0] >> 12) & 0xf, 4);
    CHECK_EQ(((w[2] << 16) | w[1]) << 12, INST);
    CHECK_EQ(w[3], 0x5678);
    CHECK_EQ(w[4], 0x1234);
    CHECK_EQ(w[5], 0);                      /* write: bit 8 clear */
    simgpu_wr32(t.g, NV_PFB_MMU_VM_FAULT, (ctl & 0x00ffffffu) | 0x80000000u);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFB_MMU_VM_FAULT) >> 31, 0);
    sgt_close(&t);
}

static void test_tlb(void)
{
    struct sgt t;
    struct sg_vmctx c = ctx_gr(), cf = ctx_gr();
    struct sg_dmaobj vm;
    u32 tgt, r;
    u64 phys;
    sgt_full(&t);
    cf.eng = NV_G80_VM_ENGINE_PFIFO;
    sg_dmaobj_read(t.g, INST, 0, DMA_VM_OFF >> 4, &vm);
    CHECK_EQ(xl(&t, &c, &vm, DATA, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(phys, DATA);
    /* remap the page without a flush: PGRAPH's TLB still has the old one */
    sgt_pte(&t, PT4K, DATA >> 12, 0x1800000, PTE_VRAM);
    CHECK_EQ(xl(&t, &c, &vm, DATA + 4, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(phys, DATA + 4);
    /* another engine walks the tables itself */
    CHECK_EQ(xl(&t, &cf, &vm, DATA + 4, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(phys, 0x1800004);
    /* flushing PFIFO does not help PGRAPH */
    simgpu_wr32(t.g, NV_PFB_MMU_TLB_FLUSH, NV_G80_VM_ENGINE_PFIFO << 16 | NV_PFB_MMU_TLB_FLUSH_TRIGGER);
    CHECK_EQ(xl(&t, &c, &vm, DATA + 4, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(phys, DATA + 4);
    simgpu_wr32(t.g, NV_PFB_MMU_TLB_FLUSH, NV_G80_VM_ENGINE_PGRAPH << 16 | NV_PFB_MMU_TLB_FLUSH_TRIGGER);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFB_MMU_TLB_FLUSH) & NV_PFB_MMU_TLB_FLUSH_TRIGGER, 0);
    CHECK_EQ(xl(&t, &c, &vm, DATA + 4, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(phys, 0x1800004);
    /* unmapping without a flush: still translated (stale) */
    sgt_pte(&t, PT4K, DATA >> 12, 0, 0);
    CHECK_EQ(xl(&t, &c, &vm, DATA + 8, 0, &tgt, &phys, &r), 0);
    simgpu_wr32(t.g, NV_PFB_MMU_TLB_FLUSH, NV_G80_VM_ENGINE_PGRAPH << 16 | NV_PFB_MMU_TLB_FLUSH_TRIGGER);
    CHECK(xl(&t, &c, &vm, DATA + 8, 0, &tgt, &phys, &r) != 0);
    CHECK_EQ(r, NV_G80_VM_FAULT_PAGE_NOT_PRESENT);
    sgt_close(&t);
}

/* Touch one byte in a child process; returns the signal it died of (0 if
 * none). */
static int touch(volatile u8 *p, int write)
{
    pid_t pid = fork();
    int st;
    if (pid == 0) {
        if (write) p[0] = 1;
        else (void)p[0];
        _exit(0);
    }
    if (pid < 0 || waitpid(pid, &st, 0) != pid)
        return -1;
    return WIFSIGNALED(st) ? WTERMSIG(st) : 0;
}

#define BAR1_DMA 0x100u
#define BAR3_DMA 0x120u
#define BAR1_PT  0x500000u      /* 4K PT, full size (0x20000 entries, 1 MiB) */
#define BAR1_VA  0x20000000u

static void test_bar(void)
{
    struct sgt t;
    u64 s1, s3;
    volatile u8 *b1, *b3;
    sgt_open(&t, NULL);
    b1 = simgpu_bar(t.g, 1, &s1);
    b3 = simgpu_bar(t.g, 3, &s3);
    CHECK(b1 && b3);
    CHECK_EQ(s1, 256u << 20);
    CHECK_EQ(s3, 16u << 20);
    CHECK(simgpu_bar(t.g, 2, NULL) == NULL);

    /* before configuration: linear windows onto VRAM */
    *(volatile u32 *)(b1 + 0x700000) = 0xfeedface;
    CHECK_EQ(vrd(&t, 0x700000), 0xfeedface);
    vwr(&t, 0x600000, 0x01020304);
    CHECK_EQ(*(volatile u32 *)(b3 + 0x600000), 0x01020304);
    CHECK_EQ(touch(b1 + (64u << 20) - 1, 0), 0);
    CHECK_EQ(touch(b1 + (64u << 20), 0), SIGSEGV);      /* past VRAM: unmapped */

    /* BAR VM: channel with a page directory, DMA objects, page tables */
    memset(t.vram + BARINST, 0, 0x5000);
    memset(t.vram + BAR1_PT, 0, 0x100000);
    memset(t.vram + BARPT, 0, 0x10000);
    sgt_pde(&t, BARINST, 0, BARPT, NV_G80_PDE_PT_TYPE_4K, NV_G80_PDE_PT_SIZE_32M, NV_G80_PDE_TARGET_VRAM);
    sgt_pde(&t, BARINST, 1, BAR1_PT, NV_G80_PDE_PT_TYPE_4K, NV_G80_PDE_PT_SIZE_FULL, NV_G80_PDE_TARGET_VRAM);
    sgt_dmaobj(&t, BARINST + BAR1_DMA, DMA_FLAGS_VM_RW & ~NV_G80_DMAOBJ_FLAGS_ACCESSRW__MASK,
               BAR1_VA, BAR1_VA + (256u << 20) - 1);
    sgt_dmaobj(&t, BARINST + BAR3_DMA, DMA_FLAGS_VM_RW & ~NV_G80_DMAOBJ_FLAGS_ACCESSRW__MASK, 0, (16u << 20) - 1);
    sgt_pte(&t, BAR1_PT, 0, 0x2000000, PTE_VRAM);
    sgt_pte(&t, BAR1_PT, 1, 0x2005000, PTE_VRAM);
    sgt_pte(&t, BAR1_PT, 2, 0x2008000, PTE_VRAM | NV_G80_PTE_READ_ONLY);
    sgt_pte(&t, BAR1_PT, 0xffff, 0x2009000, PTE_VRAM);
    sgt_pte(&t, BARPT, 0, 0x2100000, PTE_VRAM);
    simgpu_wr32(t.g, NV_PBUS_HOST_MEM_CHAN, BARINST >> 12);
    simgpu_wr32(t.g, NV_PBUS_HOST_MEM_CHAN, BARINST >> 12 | NV_PBUS_HOST_MEM_CHAN_WHICH_BAR);
    simgpu_wr32(t.g, NV_PBUS_HOST_MEM_BAR1, NV_PBUS_HOST_MEM_BAR1_MODE_DMAOBJ | BAR1_DMA >> 4);
    simgpu_wr32(t.g, NV_PBUS_HOST_MEM_BAR3, NV_PBUS_HOST_MEM_BAR3_MODE_DMAOBJ | BAR3_DMA >> 4);

    *(volatile u32 *)(b1 + 0x10) = 0xa1;
    *(volatile u32 *)(b1 + 0x1ffc) = 0xa2;
    CHECK_EQ(vrd(&t, 0x2000010), 0xa1);
    CHECK_EQ(vrd(&t, 0x2005ffc), 0xa2);
    vwr(&t, 0x2008040, 0xa3);
    CHECK_EQ(*(volatile u32 *)(b1 + 0x2040), 0xa3);
    CHECK_EQ(touch(b1 + 0x2040, 1), SIGSEGV);           /* read-only PTE */
    CHECK_EQ(touch(b1 + 0x3000, 0), SIGSEGV);           /* no PTE */
    CHECK_EQ(touch(b1 + 0x700000, 0), SIGSEGV);         /* the old linear view is gone */
    *(volatile u32 *)(b1 + 0xffff000) = 0xa4;
    CHECK_EQ(vrd(&t, 0x2009000), 0xa4);
    *(volatile u32 *)(b3 + 0x20) = 0xb1;
    CHECK_EQ(vrd(&t, 0x2100020), 0xb1);
    CHECK_EQ(touch(b3 + 0x1000, 0), SIGSEGV);

    /* stale until the BAR engine's TLB is flushed */
    sgt_pte(&t, BAR1_PT, 0, 0x2010000, PTE_VRAM);
    sgt_pte(&t, BAR1_PT, 3, 0x2011000, PTE_VRAM);
    *(volatile u32 *)(b1 + 0x14) = 0xc1;
    CHECK_EQ(vrd(&t, 0x2000014), 0xc1);
    CHECK_EQ(touch(b1 + 0x3000, 0), SIGSEGV);
    simgpu_wr32(t.g, NV_PFB_MMU_TLB_FLUSH, NV_G80_VM_ENGINE_BAR << 16 | NV_PFB_MMU_TLB_FLUSH_TRIGGER);
    *(volatile u32 *)(b1 + 0x18) = 0xc2;
    CHECK_EQ(vrd(&t, 0x2010018), 0xc2);
    *(volatile u32 *)(b1 + 0x3000) = 0xc3;
    CHECK_EQ(vrd(&t, 0x2011000), 0xc3);
    CHECK_EQ(simgpu_error_count(t.g), 0);

    /* back to the linear view */
    simgpu_wr32(t.g, NV_PBUS_HOST_MEM_BAR1, NV_PBUS_HOST_MEM_BAR1_MODE_VRAM);
    CHECK_EQ(*(volatile u32 *)(b1 + 0x700000), 0xfeedface);
    sgt_close(&t);
}

/* PT_SIZE codes (g80-vm.rst: 1 = 0x8000, 2 = 0x4000, 3 = 0x2000 entries),
 * the NO_SNOOP sysram target, and the warnings for what the model does not
 * store faithfully. */
static void test_pt_sizes_targets(void)
{
    struct sgt t;
    struct sg_vmctx c = ctx_gr();
    struct sg_dmaobj vm, ro2, wo3;
    static u32 host[1024];
    u32 tgt, r, v;
    u64 phys;
    sgt_full(&t);
    sg_dmaobj_read(t.g, INST, 0, DMA_VM_OFF >> 4, &vm);
    /* PDE 2 (VA 0x40000000): 4K pages, 32M table; PDE 3: 128M table */
    memset(t.vram + 0x240000, 0, 0x10000);
    memset(t.vram + 0x260000, 0, 0x40000);
    sgt_pde(&t, INST, 2, 0x240000, NV_G80_PDE_PT_TYPE_4K, NV_G80_PDE_PT_SIZE_32M, NV_G80_PDE_TARGET_VRAM);
    sgt_pde(&t, INST, 3, 0x260000, NV_G80_PDE_PT_TYPE_4K, NV_G80_PDE_PT_SIZE_128M, NV_G80_PDE_TARGET_VRAM);
    sgt_pte(&t, 0x240000, 0x1fff, 0x1001000, PTE_VRAM);
    sgt_pte(&t, 0x260000, 0x7fff, 0x1002000, PTE_VRAM);
    CHECK_EQ(xl(&t, &c, &vm, 0x40000000ull + (0x1fffull << 12), 0, &tgt, &phys, &r), 0);
    CHECK_EQ(phys, 0x1001000);
    CHECK(xl(&t, &c, &vm, 0x40000000ull + (0x2000ull << 12), 0, &tgt, &phys, &r) != 0);
    CHECK_EQ(r, NV_G80_VM_FAULT_PT_TOO_SHORT);
    CHECK_EQ(xl(&t, &c, &vm, 0x60000000ull + (0x7fffull << 12), 0, &tgt, &phys, &r), 0);
    CHECK_EQ(phys, 0x1002000);
    CHECK(xl(&t, &c, &vm, 0x60000000ull + (0x8000ull << 12), 0, &tgt, &phys, &r) != 0);
    CHECK_EQ(r, NV_G80_VM_FAULT_PT_TOO_SHORT);
    CHECK_EQ(simgpu_warn_count(t.g), 0);

    /* SYSRAM_NO_SNOOP target (3) reaches registered system memory too */
    CHECK_EQ(simgpu_sysmem_add(t.g, 0x90000000ull, host, sizeof(host)), 0);
    sgt_pte(&t, PT64K, 2, 0x90000000ull, NV_G80_PTE_PRESENT | NV_G80_PTE_TARGET_SYSRAM_NO_SNOOP);
    host[1] = 0xc0ffee;
    CHECK_EQ(xl(&t, &c, &vm, 0x20020004ull, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(tgt, SG_TGT_SYS_NS);
    CHECK_EQ(sg_dma_read(t.g, &c, &vm, 0x20020004ull, &v, 4), 0);
    CHECK_EQ(v, 0xc0ffee);
    CHECK_EQ(simgpu_error_count(t.g), 2);      /* the two PT_TOO_SHORT faults */

    /* storage type (PTE word 1 bits 8-14) other than PITCH: warning; a DMA
     * object storage type of PITCH overrides the PTE's */
    sgt_pte(&t, PT4K, 0x1003, 0x1003000, PTE_VRAM);
    vwr(&t, PT4K + 0x1003 * 8 + 4, NV_G80_STORAGE_TYPE_BLOCKLINEAR << 8);
    CHECK_EQ(xl(&t, &c, &vm, 0x1003000, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_UNMODELLED), 1);
    sgt_dmaobj(&t, INST + 0x10060, DMA_FLAGS_VM_RW & ~NV_G80_DMAOBJ_FLAGS_STORAGE_TYPE__MASK, 0, 0xffffffffffull);
    sg_dmaobj_read(t.g, INST, 0, 0x1006, &ro2);
    CHECK_EQ(xl(&t, &c, &ro2, 0x1003000, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_UNMODELLED), 1);
    /* compression from the PTE: warning */
    vwr(&t, PT4K + 0x1003 * 8 + 4, 1u << 15);
    simgpu_wr32(t.g, NV_PFB_MMU_TLB_FLUSH, NV_G80_VM_ENGINE_PGRAPH << 16 | NV_PFB_MMU_TLB_FLUSH_TRIGGER);
    CHECK_EQ(xl(&t, &c, &vm, 0x1003000, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_UNMODELLED), 2);

    /* class 0x2 is read-only, 0x3 write-only (g80-vm.rst) */
    sgt_dmaobj(&t, INST + 0x10060, (DMA_FLAGS_VM_RW & ~0xffffu) | 2, 0, 0xffffffffffull);
    sg_dmaobj_read(t.g, INST, 0, 0x1006, &ro2);
    sgt_dmaobj(&t, INST + 0x10080, (DMA_FLAGS_VM_RW & ~0xffffu) | 3, 0, 0xffffffffffull);
    sg_dmaobj_read(t.g, INST, 0, 0x1008, &wo3);
    CHECK_EQ(sg_dma_read(t.g, &c, &ro2, DATA, &v, 4), 0);
    CHECK_EQ(sg_dma_write(t.g, &c, &wo3, DATA, &v, 4), 0);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_DOC_AMBIGUOUS), 0);
    CHECK_EQ(sg_dma_write(t.g, &c, &ro2, DATA, &v, 4), 0);
    CHECK_EQ(sg_dma_read(t.g, &c, &wo3, DATA, &v, 4), 0);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_DOC_AMBIGUOUS), 2);
    CHECK_EQ(simgpu_error_count(t.g), 2);
    sgt_close(&t);
}

/* the inclusive limit and zero-length accesses; the VM_FAULT enable bits */
static void test_limit_and_fault_enable(void)
{
    struct sgt t;
    struct sg_vmctx c = ctx_gr();
    struct sg_dmaobj small, vm;
    u32 tgt, r;
    u64 phys;
    sgt_full(&t);
    sg_dmaobj_read(t.g, INST, 0, DMA_SMALL_OFF >> 4, &small);
    CHECK_EQ(xl(&t, &c, &small, 0xff8, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(simgpu_warn_count(t.g), 0);
    CHECK_EQ(xl(&t, &c, &small, 0xffc, 0, &tgt, &phys, &r), 0);    /* ends on the limit byte */
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_DOC_AMBIGUOUS), 1);
    /* zero length: checked like one byte */
    CHECK_EQ(sg_xlate(t.g, &c, &small, 0x10, 0, 0, &tgt, &phys, &r), 0);
    CHECK_EQ(phys, DATA + 0x10);
    CHECK(sg_xlate(t.g, &c, &small, 0x1000, 0, 0, &tgt, &phys, &r) != 0);
    CHECK_EQ(r, NV_G80_VM_FAULT_DMAOBJ_LIMIT);
    sgt_close(&t);

    /* without VM_FAULT bits 0-10 set (what nouveau writes) a fault warns */
    sgt_open(&t, NULL);
    sgt_channel(&t);
    sg_dmaobj_read(t.g, INST, 0, DMA_VM_OFF >> 4, &vm);
    CHECK(xl(&t, &c, &vm, 0x1000, 0, &tgt, &phys, &r) != 0);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_DOC_AMBIGUOUS), 1);
    simgpu_wr32(t.g, NV_PFB_MMU_VM_FAULT, 0x80000000u | 0x001d07ffu);
    CHECK(xl(&t, &c, &vm, 0x1000, 0, &tgt, &phys, &r) != 0);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_DOC_AMBIGUOUS), 1);
    sgt_close(&t);
}

int main(void)
{
    test_translate();
    test_fault_record();
    test_tlb();
    test_bar();
    test_pt_sizes_targets();
    test_limit_and_fault_enable();
    if (sgt_fails) {
        fprintf(stderr, "%d check(s) failed\n", sgt_fails);
        return 1;
    }
    printf("ok\n");
    return 0;
}
