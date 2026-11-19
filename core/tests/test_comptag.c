/* SPDX-License-Identifier: MIT */
/*
 * test_comptag.c - the compression tag pool and NV50_BO_FLAG_COMPRESS
 * (core/comptag.c, core/bo.c; docs/history/plans/fsaa-compression-plan.md C1),
 * no hardware.
 *
 * The rules under test are nouveau's: the pool is NV_PFB_COMP_MAX_TAG + 1
 * cells, none if the register reads 0 (fb/nv20.c nv20_fb_tags); a BO takes
 * one run of (size >> 16) * comp cells, first fit (core/memory.c
 * nvkm_memory_tags_get, nvkm_mm_head); an empty pool maps uncompressed
 * (same); compression only on 64 KiB VRAM pages (mmu/vmmnv50.c
 * nv50_vmm_valid). The PTE words are decoded with the rnndb field masks
 * (core/hw/nv50_defs.h G80_PTE), the per-page cell inside a contig block
 * as nouveau computes it (vmmnv50.c nv50_vmm_pgt_pte: a block's PTEs are
 * its first page's, the tag included; page i of the block is the first
 * page + i in address and + i * comp in cells), which the card confirms in
 * C2 (`shader-gpu comp`: a 16-page target is one contig block).
 */
#include "testcore.h"
#include "hw/nv50_defs.h"

static struct nv50_core core;

static int alloc(u64 size, u32 kind, u32 flags, u32 domain, struct nv50_bo **out)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out o;
    int r;
    memset(&in, 0, sizeof in);
    in.size = size;
    in.domain = domain;
    in.memtype = kind;
    in.layout = kind ? NV50_BO_LAYOUT_BLOCK : NV50_BO_LAYOUT_PITCH;
    in.flags = flags;
    r = nv50_bo_alloc(&core, &in, 0, &o);
    *out = r == NV50_OK ? nv50_bo_lookup(&core, o.handle) : NULL;
    return r;
}

static void bo_free(struct nv50_bo *b)
{
    if (b) CHECK_EQ(nv50_bo_free(&core, b->handle, 0, 0), NV50_OK);
}

static u64 pte_at(gpu_addr va, u32 shift)
{
    const struct nv50_vm_pgt *pgt = &core.vm.pgt[(u32)(va >> 29) - core.vm.pde_first];
    CHECK_EQ(pgt->shift, shift);
    return vram64(pgt->pt.addr + ((va & 0x1fffffffull) >> shift) * 8);
}

/* every 64 KiB page of b: present, its kind, the BO's compression, and
 * the address and cell nouveau's contig-block rule gives page i */
static void check_bo_ptes(const struct nv50_bo *b)
{
    u32 i, n = (u32)(b->size >> 16);
    for (i = 0; i < n; i++) {
        u64 pte = pte_at(b->gpu + ((u64)i << 16), 16);
        u32 o = (u32)((pte & NV_G80_PTE_CONTIG_BLOCK_LOG2__MASK) >> NV_G80_PTE_CONTIG_BLOCK_LOG2__SHIFT);
        u32 in_blk = (u32)(((b->gpu >> 16) + i) & ((1u << o) - 1));   /* blocks align in PTE index */
        u64 addr = (pte & NV_G80_PTE_ADDRESS__MASK) + ((u64)in_blk << 16);
        u32 tag = (u32)((pte & NV_G80_PTE_TAG__MASK) >> NV_G80_PTE_TAG__SHIFT) + in_blk * b->comp;
        CHECK(pte & NV_G80_PTE_PRESENT);
        CHECK_EQ((pte & NV_G80_PTE_STORAGE_TYPE__MASK) >> NV_G80_PTE_STORAGE_TYPE__SHIFT, b->memtype);
        CHECK_EQ((pte & NV_G80_PTE_COMPRESSION__MASK) >> NV_G80_PTE_COMPRESSION__SHIFT, b->comp);
        CHECK_EQ(addr, b->vram_offset + ((u64)i << 16));
        if (b->comp) CHECK_EQ(tag, b->tag + i * b->comp);
        else CHECK_EQ(pte & NV_G80_PTE_TAG__MASK, 0);
    }
}

static void set_pool(u32 reg)
{
    fake_set_reg(NV_PFB_COMP_MAX_TAG, reg);
    CHECK_EQ(nv50_comptag_init(&core), NV50_OK);
}

static void test_pool(void)
{
    /* the fake reads 0: no tag RAM, compression off, not an error */
    CHECK_EQ(core.ntags, 0);
    CHECK_EQ(nv50_comptag_free_cells(&core), 0);
    /* the card: 00000fbf (ref/dumps/2026-11-01-after-3d.txt) = 4032 cells */
    set_pool(0xfbf);
    CHECK_EQ(core.ntags, 4032);
    CHECK_EQ(nv50_comptag_free_cells(&core), 4032);
    CHECK_EQ(nv50_comptag_largest_free(&core), 4032);
    /* a card off the bus reads all ones: + 1 wraps to none */
    set_pool(0xffffffffu);
    CHECK_EQ(core.ntags, 0);
    /* more than the PTE's 12-bit TAG can name: clamped */
    set_pool(0x1fff);
    CHECK_EQ(core.ntags, NV50_COMPTAG_MAX);

    /* the kinds that compress, and how */
    CHECK_EQ(nv50_comptag_mode(0x78), NV_G80_COMPRESSION_SINGLE);
    CHECK_EQ(nv50_comptag_mode(0x79), NV_G80_COMPRESSION_SINGLE);
    CHECK_EQ(nv50_comptag_mode(0x7c), NV_G80_COMPRESSION_SINGLE);
    CHECK_EQ(nv50_comptag_mode(0x7d), NV_G80_COMPRESSION_SINGLE);
    CHECK_EQ(nv50_comptag_mode(0x70), NV_G80_COMPRESSION_NONE);
    CHECK_EQ(nv50_comptag_mode(0x00), NV_G80_COMPRESSION_NONE);
    CHECK_EQ(nv50_comptag_mode(0x40), NV_G80_COMPRESSION_NONE);
    CHECK_EQ(nv50_comptag_mode(0x61), NV_G80_COMPRESSION_NONE);
    /* C4: the Z kinds at 4x/8x, SINGLE (passed on the card) */
    CHECK_EQ(nv50_comptag_mode(0x42), NV_G80_COMPRESSION_SINGLE);
    CHECK_EQ(nv50_comptag_mode(0x43), NV_G80_COMPRESSION_SINGLE);
    CHECK_EQ(nv50_comptag_mode(0x62), NV_G80_COMPRESSION_SINGLE);
    CHECK_EQ(nv50_comptag_mode(0x63), NV_G80_COMPRESSION_SINGLE);
    CHECK_EQ(nv50_comptag_mode(0x41), NV_G80_COMPRESSION_NONE);
    CHECK_EQ(nv50_comptag_mode(0x2a), NV_G80_COMPRESSION_NONE);
    /* the C4 experiment switch: Z kinds only, and only while it is set */
    CHECK_EQ(nv50_comptag_mode_for(&core, 0x42), NV_G80_COMPRESSION_SINGLE);
    CHECK_EQ(nv50_comptag_mode_for(&core, 0x40), NV_G80_COMPRESSION_NONE);
    core.comptag_zeta_try = NV_G80_COMPRESSION_DOUBLE;
    CHECK_EQ(nv50_comptag_mode_for(&core, 0x42), NV_G80_COMPRESSION_DOUBLE);
    CHECK_EQ(nv50_comptag_mode_for(&core, 0x63), NV_G80_COMPRESSION_DOUBLE);
    CHECK_EQ(nv50_comptag_mode_for(&core, 0x44), NV_G80_COMPRESSION_NONE);
    CHECK_EQ(nv50_comptag_mode_for(&core, 0x2a), NV_G80_COMPRESSION_NONE);
    CHECK_EQ(nv50_comptag_mode_for(&core, 0x78), NV_G80_COMPRESSION_SINGLE);
    core.comptag_zeta_try = NV_G80_COMPRESSION_SINGLE;
    CHECK_EQ(nv50_comptag_mode_for(&core, 0x60), NV_G80_COMPRESSION_SINGLE);
    core.comptag_zeta_try = NV_G80_COMPRESSION_NONE;
    CHECK_EQ(nv50_comptag_mode_for(&core, 0x60), NV_G80_COMPRESSION_NONE);
    CHECK_EQ(nv50_comptag_mode_for(&core, 0x63), NV_G80_COMPRESSION_SINGLE);

    /* the allocator itself: first fit, runs, frees */
    set_pool(0x3f);
    {
        u32 a, b, c, d;
        CHECK_EQ(nv50_comptag_alloc(&core, 10, &a), NV50_OK);
        CHECK_EQ(nv50_comptag_alloc(&core, 20, &b), NV50_OK);
        CHECK_EQ(nv50_comptag_alloc(&core, 30, &c), NV50_OK);
        CHECK_EQ(a, 0);
        CHECK_EQ(b, 10);
        CHECK_EQ(c, 30);
        CHECK_EQ(nv50_comptag_free_cells(&core), 4);
        CHECK_EQ(nv50_comptag_alloc(&core, 5, &d), NV50_ERR_NOMEM);
        CHECK(nv50_comptag_owned(&core, 10, 20));
        CHECK(!nv50_comptag_owned(&core, 11, 19));
        CHECK(!nv50_comptag_owned(&core, 10, 19));
        CHECK(!nv50_comptag_owned(&core, 60, 4));          /* free */
        nv50_comptag_free(&core, b, 20);
        CHECK_EQ(nv50_comptag_alloc(&core, 15, &d), NV50_OK);
        CHECK_EQ(d, 10);                                   /* first fit: the hole */
        CHECK_EQ(nv50_comptag_largest_free(&core), 5);     /* 25..29; 60..63 is 4 */
        nv50_comptag_free(&core, 11, 3);                   /* not a run: logged, nothing freed */
        CHECK_EQ(nv50_comptag_free_cells(&core), 9);
        nv50_comptag_free(&core, a, 10);
        nv50_comptag_free(&core, c, 30);
        nv50_comptag_free(&core, d, 15);
        CHECK_EQ(nv50_comptag_free_cells(&core), 64);
        CHECK_EQ(vram_check(&core.comptags), 0);
        CHECK_EQ(nv50_comptag_alloc(&core, 0, &d), NV50_ERR_NOMEM);
        CHECK_EQ(nv50_comptag_alloc(&core, 65, &d), NV50_ERR_NOMEM);
    }
}

static void test_bo(void)
{
    struct nv50_bo *a, *b, *c, *d, *e, *f, *g;
    u32 v = (u32)NV50_BO_DOMAIN_VRAM;

    /* no pool: COMPRESS maps uncompressed (nouveau: not an error) */
    set_pool(0);
    CHECK_EQ(alloc(0x100000, 0x78, NV50_BO_FLAG_COMPRESS, v, &a), NV50_OK);
    CHECK(a && a->comp == NV_G80_COMPRESSION_NONE && a->ntags == 0 && a->gpu);
    if (a) check_bo_ptes(a);
    bo_free(a);

    set_pool(0x3f);                                     /* 64 cells = 4 MiB of SINGLE */
    /* refusals: nothing allocated, no cell taken */
    CHECK_EQ(alloc(0x100000, 0x78, NV50_BO_FLAG_COMPRESS | NV50_BO_FLAG_CPU_MAP, v, &a), NV50_ERR_INVAL);
    CHECK_EQ(alloc(0x100000, 0x78, NV50_BO_FLAG_COMPRESS | NV50_BO_FLAG_ZERO, v, &a), NV50_ERR_INVAL);
    CHECK_EQ(alloc(0x100000, 0, NV50_BO_FLAG_COMPRESS, NV50_BO_DOMAIN_SYSMEM, &a), NV50_ERR_INVAL);
    CHECK_EQ(alloc(0x100000, 0x70, NV50_BO_FLAG_COMPRESS, v, &a), NV50_ERR_INVAL);
    CHECK_EQ(alloc(0x100000, 0x00, NV50_BO_FLAG_COMPRESS, v, &a), NV50_ERR_INVAL);
    CHECK_EQ(alloc(0x100000, 0x41, NV50_BO_FLAG_COMPRESS, v, &a), NV50_ERR_INVAL);   /* Z at 2x: not tested (C4) */
    CHECK_EQ(alloc(0x8000, 0x78, NV50_BO_FLAG_COMPRESS, v, &a), NV50_ERR_INVAL);     /* 4 KiB pages */
    CHECK_EQ(nv50_comptag_free_cells(&core), 64);
    /* C4: a 4x Z32_S8_X24 companion compresses SINGLE */
    CHECK_EQ(alloc(0x200000, 0x62, NV50_BO_FLAG_COMPRESS, v, &a), NV50_OK);
    CHECK(a && a->comp == NV_G80_COMPRESSION_SINGLE && a->ntags == 32);
    if (a) check_bo_ptes(a);
    bo_free(a);
    CHECK_EQ(nv50_comptag_free_cells(&core), 64);

    /* cells = (size >> 16) * comp, first fit, in allocation order */
    CHECK_EQ(alloc(0x100000, 0x78, NV50_BO_FLAG_COMPRESS, v, &a), NV50_OK);
    CHECK_EQ(alloc(0x80000, 0x79, NV50_BO_FLAG_COMPRESS, v, &b), NV50_OK);
    CHECK_EQ(alloc(0x10000, 0x7c, NV50_BO_FLAG_COMPRESS, v, &c), NV50_OK);
    CHECK_EQ(alloc(100000, 0x7d, NV50_BO_FLAG_COMPRESS, v, &d), NV50_OK);   /* rounded to 2 pages */
    CHECK(a && b && c && d);
    if (!a || !b || !c || !d) return;
    CHECK_EQ(a->comp, NV_G80_COMPRESSION_SINGLE);
    CHECK_EQ(a->tag, 0);
    CHECK_EQ(a->ntags, 16);
    CHECK_EQ(b->tag, 16);
    CHECK_EQ(b->ntags, 8);
    CHECK_EQ(c->tag, 24);
    CHECK_EQ(c->ntags, 1);
    CHECK_EQ(d->tag, 25);
    CHECK_EQ(d->ntags, 2);
    CHECK_EQ(d->size, 0x20000);
    CHECK_EQ(nv50_comptag_free_cells(&core), 64 - 27);
    CHECK(nv50_comptag_owned(&core, 16, 8));
    check_bo_ptes(a);
    check_bo_ptes(b);
    check_bo_ptes(c);
    check_bo_ptes(d);
    /* an uncompressed BO of a compressible kind takes no cell */
    CHECK_EQ(alloc(0x100000, 0x78, 0, v, &e), NV50_OK);
    CHECK(e && e->comp == 0 && e->ntags == 0);
    if (e) check_bo_ptes(e);
    CHECK_EQ(nv50_comptag_free_cells(&core), 64 - 27);

    /* fault description: the BO a VA lies in */
    CHECK(nv50_bo_by_gpu(&core, a->gpu) == a);
    CHECK(nv50_bo_by_gpu(&core, a->gpu + 0x12345) == a);
    CHECK(nv50_bo_by_gpu(&core, b->gpu + b->size - 1) == b);
    CHECK(nv50_bo_by_gpu(&core, 0x1000) == NULL);
    nv50_bo_describe_va(&core, a->gpu + 0x34567, "test");
    nv50_bo_describe_va(&core, 0x1000, "test");

    /* free returns the cells; first fit reuses the hole */
    bo_free(a);
    CHECK_EQ(nv50_comptag_free_cells(&core), 64 - 11);
    CHECK_EQ(alloc(0x40000, 0x78, NV50_BO_FLAG_COMPRESS, v, &a), NV50_OK);
    CHECK(a && a->tag == 0 && a->ntags == 4);
    bo_free(a);
    bo_free(b);
    bo_free(c);
    bo_free(d);
    bo_free(e);
    CHECK_EQ(nv50_comptag_free_cells(&core), 64);
    CHECK_EQ(vram_check(&core.comptags), 0);

    /* exhaustion: the pool runs out -> uncompressed, mapped, logged; the
     * next BO that fits still gets cells; free all -> compressed again */
    CHECK_EQ(alloc(60 * 0x10000, 0x78, NV50_BO_FLAG_COMPRESS, v, &e), NV50_OK);
    CHECK_EQ(alloc(8 * 0x10000, 0x78, NV50_BO_FLAG_COMPRESS, v, &f), NV50_OK);
    CHECK_EQ(alloc(4 * 0x10000, 0x79, NV50_BO_FLAG_COMPRESS, v, &g), NV50_OK);
    CHECK(e && f && g);
    if (!e || !f || !g) return;
    CHECK_EQ(e->comp, NV_G80_COMPRESSION_SINGLE);
    CHECK_EQ(f->comp, NV_G80_COMPRESSION_NONE);
    CHECK_EQ(f->ntags, 0);
    CHECK(f->gpu != 0);
    check_bo_ptes(f);
    CHECK_EQ(g->comp, NV_G80_COMPRESSION_SINGLE);
    CHECK_EQ(g->tag, 60);
    CHECK_EQ(nv50_comptag_free_cells(&core), 0);
    bo_free(e);
    bo_free(f);
    bo_free(g);
    CHECK_EQ(nv50_comptag_free_cells(&core), 64);
    CHECK_EQ(alloc(64 * 0x10000, 0x78, NV50_BO_FLAG_COMPRESS, v, &e), NV50_OK);
    CHECK(e && e->comp == NV_G80_COMPRESSION_SINGLE && e->tag == 0 && e->ntags == 64);
    if (e) check_bo_ptes(e);
    bo_free(e);
    CHECK_EQ(nv50_comptag_free_cells(&core), 64);
}

static void test_map_refusals(void)
{
    gpu_addr va;
    u32 t;
    set_pool(0x3f);
    CHECK_EQ(nv50_comptag_alloc(&core, 4, &t), NV50_OK);
    /* the owned run, exactly: ok */
    CHECK_EQ(nv50_mmu_map_comp(&core, NV50_BO_DOMAIN_VRAM, 0x800000, 4 * 0x10000, 0x78, 16,
                               NV_G80_COMPRESSION_SINGLE, t, &va), NV50_OK);
    nv50_mmu_unmap(&core, va, 4 * 0x10000, 16);
    /* DOUBLE: 2 cells a page, the same run for two pages */
    CHECK_EQ(nv50_mmu_map_comp(&core, NV50_BO_DOMAIN_VRAM, 0x800000, 2 * 0x10000, 0x78, 16,
                               NV_G80_COMPRESSION_DOUBLE, t, &va), NV50_OK);
    nv50_mmu_unmap(&core, va, 2 * 0x10000, 16);
    /* not the run: shifted, shorter, longer, free cells */
    CHECK_EQ(nv50_mmu_map_comp(&core, NV50_BO_DOMAIN_VRAM, 0x800000, 3 * 0x10000, 0x78, 16,
                               NV_G80_COMPRESSION_SINGLE, t + 1, &va), NV50_ERR_INVAL);
    CHECK_EQ(nv50_mmu_map_comp(&core, NV50_BO_DOMAIN_VRAM, 0x800000, 3 * 0x10000, 0x78, 16,
                               NV_G80_COMPRESSION_SINGLE, t, &va), NV50_ERR_INVAL);
    CHECK_EQ(nv50_mmu_map_comp(&core, NV50_BO_DOMAIN_VRAM, 0x800000, 5 * 0x10000, 0x78, 16,
                               NV_G80_COMPRESSION_SINGLE, t, &va), NV50_ERR_INVAL);
    CHECK_EQ(nv50_mmu_map_comp(&core, NV50_BO_DOMAIN_VRAM, 0x800000, 4 * 0x10000, 0x78, 16,
                               NV_G80_COMPRESSION_SINGLE, 20, &va), NV50_ERR_INVAL);
    /* 4 KiB pages, system memory, mode 3 (USEVM, DMA objects only) */
    CHECK_EQ(nv50_mmu_map_comp(&core, NV50_BO_DOMAIN_VRAM, 0x800000, 4 * 0x10000, 0x78, 12,
                               NV_G80_COMPRESSION_SINGLE, t, &va), NV50_ERR_INVAL);
    CHECK_EQ(nv50_mmu_map_comp(&core, NV50_BO_DOMAIN_SYSMEM, 0x100000000ull, 4 * 0x10000, 0, 12,
                               NV_G80_COMPRESSION_SINGLE, t, &va), NV50_ERR_INVAL);
    CHECK_EQ(nv50_mmu_map_comp(&core, NV50_BO_DOMAIN_VRAM, 0x800000, 4 * 0x10000, 0x78, 16,
                               NV_G80_COMPRESSION_USEVM, t, &va), NV50_ERR_INVAL);
    nv50_comptag_free(&core, t, 4);
    CHECK_EQ(nv50_comptag_free_cells(&core), 64);
}

int main(void)
{
    CHECK(test_bringup(&core, NULL, 2) == NV50_OK);
    test_pool();
    test_bo();
    test_map_refusals();
    nv50_core_close(&core);
    CHECK_EQ(core.comptag_ready, 0);
    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
