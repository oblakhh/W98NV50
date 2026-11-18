/* SPDX-License-Identifier: MIT */
/*
 * test_bar3.c - BAR3's split (core/instmem.c, core/bar.c) over the fake OS
 * layer: the instance-memory carve-out at BAR3 [0, im_size), at most
 * 16 MiB, and the VBIOS's VBE alias at BAR3 [16 MiB, 32 MiB) = VRAM
 * [0, 16 MiB), where every VBE mode's PhysBasePtr points
 * (docs/hw/display.md "Framebuffer address"). The fake has no BAR VM, so
 * where BAR3 + off goes is read from the BAR3 VM's page table in fake
 * VRAM, decoded with the rnndb field definitions (G80_PTE) and the
 * contig-block rule of envytools docs/hw/memory/g80-vm.rst, independently
 * of mmu.c (as test_mmu.c check_contig does). core/tests/sim/
 * test_sim_bringup.c reads the same alias through the device model's
 * page-table walk.
 */
#include "testcore.h"
#include "hw/nv50_defs.h"

static struct nv50_core core;

#define MIB        (1ull << 20)
#define BAR3_VA    0x0100000000ull   /* bar.c: the BAR2 VM starts at 4 GiB (bar/nv50.c nv50_bar_oneinit) */
#define NOT_MAPPED (~0ull)

/* The VRAM byte BAR3 + off reaches through the BAR3 VM's page table, or
 * NOT_MAPPED. Every PTE of a contig block holds the block's first page's
 * address (g80-vm.rst), so the page is that plus the index in the block;
 * the PTE must equal the block's first one. *pte gets the raw entry. */
static u64 bar3_target(u64 off, u64 *pte_out)
{
    u64 va = BAR3_VA + off, pte;
    struct nv50_vm_pgt *pgt = &core.bar3_vm.pgt[(u32)(va >> 29) - core.bar3_vm.pde_first];
    u32 ptei = (u32)((va & 0x1fffffffull) >> 12), o, first;

    if (pte_out) *pte_out = 0;
    if (!pgt->pt.size || pgt->shift != 12) return NOT_MAPPED;
    pte = vram64(pgt->pt.addr + (u64)ptei * 8);
    if (pte_out) *pte_out = pte;
    if (!(pte & NV_G80_PTE_PRESENT)) return NOT_MAPPED;
    o = (u32)((pte & NV_G80_PTE_CONTIG_BLOCK_LOG2__MASK) >> NV_G80_PTE_CONTIG_BLOCK_LOG2__SHIFT);
    first = ptei & ~(((u32)1 << o) - 1);
    if (vram64(pgt->pt.addr + (u64)first * 8) != pte) return NOT_MAPPED - 1;   /* a broken block */
    return (pte & NV_G80_PTE_ADDRESS__MASK) + ((u64)(ptei - first) << 12) + (off & 0xfff);
}

/* Every page of BAR3: [0, im_size) the carve-out, then nothing up to the
 * alias, the alias, nothing after it. VRAM pages, kind 0, writable. */
static void check_split(void)
{
    u64 off, want, got, pte;
    u32 bad = 0, mapped = 0;
    for (off = 0; off < core.bar3.size; off += 4096) {
        if (off < core.im_size)
            want = core.im_base + off;
        else if (core.bar3_vbe && off >= NV50_BAR3_VBE_OFFSET && off < NV50_BAR3_VBE_OFFSET + core.bar3_vbe)
            want = off - NV50_BAR3_VBE_OFFSET;
        else
            want = NOT_MAPPED;
        got = bar3_target(off, &pte);
        if (got != NOT_MAPPED) {
            mapped++;
            if ((pte & NV_G80_PTE_TARGET__MASK) != NV_G80_PTE_TARGET_VRAM || (pte & NV_G80_PTE_READ_ONLY) ||
                (pte & NV_G80_PTE_STORAGE_TYPE__MASK))
                got = NOT_MAPPED - 2;
        }
        if (got != want) {
            if (bad++ < 4)
                fprintf(stderr, "FAIL BAR3 + %llx: VRAM %llx (PTE %016llx), expected %llx\n", (unsigned long long)off,
                        (unsigned long long)got, (unsigned long long)pte, (unsigned long long)want);
            CHECK_FAILED();
        }
    }
    CHECK_EQ(mapped, (core.im_size + core.bar3_vbe) >> 12);
}

/* The GTS 250: 1 GiB of VRAM, BAR3 32 MiB. The carve-out is 16 MiB at the
 * top below the VBIOS's last 1 MiB (VRAM/16 = 64 MiB, clamped); the 16 MiB
 * below it are heap. BAR3 + 16 MiB + x is VRAM x for every x < 16 MiB. */
static void test_card(void)
{
    struct fake_cfg cfg;
    u64 at;

    memset(&cfg, 0, sizeof cfg);
    cfg.vram_mb = 1024;
    cfg.bar3_mb = 32;
    cfg.irq = 1;
    CHECK(test_bringup(&core, &cfg, 2) == NV50_OK);
    CHECK_EQ(core.im_size, 16 * MIB);
    CHECK_EQ(core.im_base, 1024 * MIB - MIB - 16 * MIB);   /* 0x3ef00000 */
    CHECK_EQ(core.bar3_vbe, 16 * MIB);
    CHECK(core.bar3_ready);
    /* the VRAM heap reaches up to the carve-out */
    CHECK(vram_alloc_tail(&core.vram, 4096, 4096, &at) == NV50_OK);
    CHECK_EQ(at + 4096, core.im_base);
    vram_free(&core.vram, at);
    /* the BAR3 VM and its DMA object cover the whole BAR (bar/nv50.c) */
    CHECK_EQ(core.bar3_vm.limit - core.bar3_vm.start, 32 * MIB);
    CHECK_EQ(vram32(core.bar_dma3.addr + 0x04), (u32)(BAR3_VA + 32 * MIB - 1));
    check_split();
    /* the alias, at the offsets nv50tool vbe-fb reads on the card */
    CHECK_EQ(bar3_target(NV50_BAR3_VBE_OFFSET + 0x000000, NULL), 0x000000);
    CHECK_EQ(bar3_target(NV50_BAR3_VBE_OFFSET + 0x020000, NULL), 0x020000);
    CHECK_EQ(bar3_target(NV50_BAR3_VBE_OFFSET + 0x100000, NULL), 0x100000);
    CHECK_EQ(bar3_target(NV50_BAR3_VBE_OFFSET + 0x800000, NULL), 0x800000);
    CHECK_EQ(bar3_target(NV50_BAR3_VBE_OFFSET + 0xfe0000, NULL), 0xfe0000);
    CHECK_EQ(bar3_target(NV50_BAR3_VBE_OFFSET + 0xfffffc, NULL), 0xfffffc);
    /* the largest VBE mode (1600x1200x32, 7.3 MiB) and the 14336 KiB the
     * VBIOS reports: inside the alias */
    CHECK_EQ(bar3_target(NV50_BAR3_VBE_OFFSET + 1600 * 1200 * 4 - 4, NULL), 1600 * 1200 * 4 - 4);
    CHECK_EQ(bar3_target(NV50_BAR3_VBE_OFFSET + 14336 * 1024 - 4, NULL), 14336 * 1024 - 4);
    /* the PTEs are in the carve-out, not in the memory they map */
    CHECK(core.bar3_vm.pgt[(u32)(BAR3_VA >> 29) - core.bar3_vm.pde_first].pt.addr >= core.im_base);
    nv50_core_close(&core);
}

/* The default fake (64 MiB): an 8 MiB carve-out, so BAR3 [8, 16) MiB maps
 * nothing; the alias is there all the same. */
static void test_small_carveout(void)
{
    CHECK(test_bringup(&core, NULL, 2) == NV50_OK);
    CHECK_EQ(core.im_size, NV50_INSTMEM_MIN);
    CHECK_EQ(core.bar3_vbe, 16 * MIB);
    check_split();
    CHECK_EQ(bar3_target(8 * MIB, NULL), NOT_MAPPED);
    CHECK_EQ(bar3_target(NV50_BAR3_VBE_OFFSET - 4096, NULL), NOT_MAPPED);
    CHECK_EQ(bar3_target(NV50_BAR3_VBE_OFFSET + 0x123454, NULL), 0x123454);
    nv50_core_close(&core);
}

/* A BAR3 of 16 MiB (envytools bars.rst's minimum) has no room for the
 * alias: instance memory gets all of it, as before the split. */
static void test_no_alias(void)
{
    struct fake_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.vram_mb = 1024;
    cfg.bar3_mb = 16;
    cfg.irq = 1;
    CHECK(test_bringup(&core, &cfg, 2) == NV50_OK);
    CHECK_EQ(core.bar3_vbe, 0);
    CHECK_EQ(core.im_size, 16 * MIB);
    CHECK_EQ(core.bar3_vm.limit - core.bar3_vm.start, 16 * MIB);
    check_split();
    nv50_core_close(&core);
}

/* Instance memory filled to the last page on the card's layout, with the
 * engines up: every object inside the carve-out and below the alias, the
 * failing allocation an NV50_ERR_NOMEM that hands back nothing, a channel
 * create refused without a leak, the alias untouched, and no CPU access
 * through BAR3 at or above im_size. Then room again, and a channel. */
#define MAX_SMALL 4096
static struct nv50_gpuobj big[16], small[MAX_SMALL];

static void check_obj(const struct nv50_gpuobj *o)
{
    CHECK(o->addr >= core.im_base && o->addr + o->size <= core.im_base + core.im_size);
    CHECK(o->addr - core.im_base + o->size <= NV50_BAR3_VBE_OFFSET);
}

static void test_full(void)
{
    struct fake_cfg cfg;
    struct nv50_gpuobj spare;
    struct nv50_chan_create_in in;
    struct nv50_chan_create_out out;
    u32 nbig = 0, nsmall = 0, i, active;
    u64 vram_used, im_used;
    int r;

    memset(&cfg, 0, sizeof cfg);
    cfg.vram_mb = 1024;
    cfg.bar3_mb = 32;
    cfg.irq = 1;
    CHECK(test_bringup(&core, &cfg, 4) == NV50_OK);
    CHECK(core.gr_ready);
    printf("test_full: %llu KiB of %llu KiB instance memory in use after bring-up\n",
           (unsigned long long)(core.instmem.used >> 10), (unsigned long long)(core.im_size >> 10));

    while (nbig < NV_ARRAY_SIZE(big) && (r = nv50_gpuobj_new(&core, 1u << 20, 0, NV_FALSE, NULL, &big[nbig])) == NV50_OK)
        check_obj(&big[nbig++]);
    CHECK(nbig < NV_ARRAY_SIZE(big));
    CHECK_EQ(r, NV50_ERR_NOMEM);
    CHECK_EQ(big[nbig].size, 0);
    while (nsmall < MAX_SMALL && (r = nv50_gpuobj_new(&core, 4096, 0, NV_TRUE, NULL, &small[nsmall])) == NV50_OK)
        check_obj(&small[nsmall++]);
    CHECK(nsmall < MAX_SMALL);
    CHECK_EQ(r, NV50_ERR_NOMEM);
    CHECK_EQ(small[nsmall].size, 0);
    CHECK_EQ(core.instmem.used, core.im_size);          /* to the last page, and not one more */
    CHECK_EQ(vram_check(&core.instmem), 0);
    printf("test_full: %u objects of 1 MiB and %u of 4 KiB filled it\n", nbig, nsmall);

    /* the last word of every object, through BAR3 */
    for (i = 0; i < nbig; i++) nv50_wo32(&core, &big[i], big[i].size - 4, 0xb1600000u + i);
    for (i = 0; i < nsmall; i++) nv50_wo32(&core, &small[i], small[i].size - 4, 0x5a000000u + i);
    for (i = 0; i < nbig; i++) CHECK_EQ(vram32(big[i].addr + big[i].size - 4), 0xb1600000u + i);
    for (i = 0; i < nsmall; i++) CHECK_EQ(vram32(small[i].addr + small[i].size - 4), 0x5a000000u + i);
    CHECK(fake_bar3_high() <= core.im_size);

    /* a channel cannot be made: refused, nothing kept */
    vram_used = core.vram.used;
    im_used = core.instmem.used;
    memset(&in, 0, sizeof in);
    in.client_type = NV50_CLIENT_TOOL;
    in.pb_size = 0x10000;
    in.ib_entries = 256;
    r = nv50_chan_create(&core, &in, 0, &out);
    CHECK_EQ(r, NV50_ERR_NOMEM);
    for (i = active = 0; i < NV50_MAX_CHANNELS; i++) active += core.chans[i].active ? 1 : 0;
    CHECK_EQ(active, 0);
    CHECK_EQ(core.instmem.used, im_used);
    CHECK_EQ(core.vram.used, vram_used);
    CHECK(nv50_gpuobj_new(&core, 4096, 0, NV_FALSE, NULL, &spare) == NV50_ERR_NOMEM);

    check_split();                                       /* the alias and the carve-out's PTEs as they were */
    CHECK(fake_bar3_high() <= core.im_size);

    /* room for a channel again: the 1 MiB objects go */
    for (i = 0; i < nbig; i++) nv50_gpuobj_del(&core, &big[i]);
    r = nv50_chan_create(&core, &in, 0, &out);
    CHECK_EQ(r, NV50_OK);
    if (r == NV50_OK) {
        CHECK_EQ(nv50_chan_destroy(&core, out.chan), NV50_OK);
    }
    for (i = 0; i < nsmall; i++) nv50_gpuobj_del(&core, &small[i]);
    check_split();
    CHECK(fake_bar3_high() <= core.im_size);
    nv50_core_close(&core);
}

int main(void)
{
    test_card();
    test_small_carveout();
    test_no_alias();
    test_full();
    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
