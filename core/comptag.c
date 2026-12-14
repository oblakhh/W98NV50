/* SPDX-License-Identifier: MIT */
/*
 * comptag.c - the G80 compression tag pool
 * (docs/history/plans/fsaa-compression-plan.md section 1 and step C1).
 *
 * The memory controller keeps a hidden tag RAM, addressed in cells of
 * 0x200 tag bits (envytools g80-vm.rst "compression tag address"); a
 * compressed 64 KiB page takes 1 cell (COMPRESSION SINGLE) or 2 (DOUBLE),
 * named by the PTE's TAG field (bits 49-60). The tag RAM is not VRAM
 * (g80-vram.rst: compression saves bandwidth, not capacity), so rule 6 is
 * not touched.
 *
 * nouveau: the size is `rd32(0x100320) + 1` cells, or none if the register
 * reads 0 (fb/nv20.c nv20_fb_tags, G92's g84_fb uses it), never written;
 * the pool is a plain nvkm_mm over the cells (fb/base.c nvkm_fb_oneinit
 * `nvkm_mm_init(&fb->tags.mm, 0, 0, tags, 1)`), a BO takes one run of
 * (size >> 16) * comp cells with alignment 1 (core/memory.c
 * nvkm_memory_tags_get, `nvkm_mm_head(.., nr, nr, 1, ..)`), and an empty
 * pool is not an error: the map goes uncompressed (same function). On
 * nv50 nothing clears the cells (mmu/vmmnv50.c passes no clr callback):
 * stale tag bits last until the GPU first writes the page through its
 * compressed mapping (section 2 of the plan).
 *
 * Ours: the pool is a vram_heap of granularity 1 (vram.c: the same
 * first-fit-at-the-lowest-address rule as nvkm_mm_head, tested in
 * test_vram), offsets are cell numbers. Which kinds compress is a table
 * here (nv50_comptag_mode), not the caller's choice.
 */
#include "nv50core/core.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_defs.h"

int nv50_comptag_init(struct nv50_core *c)
{
    u32 v;
    nv50_comptag_fini(c);
    NV_SRC("subdev/fb/nv20.c:83 nv20_fb_tags");
    v = nv_rd32(c, NV_PFB_COMP_MAX_TAG);
    c->ntags = v ? v + 1 : 0;           /* 0xffffffff (a card off the bus) wraps to 0 too */
    if (c->ntags > NV50_COMPTAG_MAX) {
        os_warn("comptag: NV_PFB_COMP_MAX_TAG = %08x, more cells than the PTE's 12-bit TAG names: using %u",
                v, NV50_COMPTAG_MAX);
        c->ntags = NV50_COMPTAG_MAX;
    }
    if (!c->ntags) {
        os_info("comptag: NV_PFB_COMP_MAX_TAG = 0: no tag RAM, compressed BOs map uncompressed");
        return NV50_OK;
    }
    if (vram_heap_init_gran(&c->comptags, 0, c->ntags, 1) != NV50_OK) {
        os_err("comptag: no memory for the pool of %u cells: compression off", c->ntags);
        c->ntags = 0;
        return NV50_OK;
    }
    c->comptag_ready = NV_TRUE;
    os_info("comptag: %u tag cells (NV_PFB_COMP_MAX_TAG = %08x), %u MiB of SINGLE-compressed surfaces", c->ntags, v,
            c->ntags / 16);
    return NV50_OK;
}

void nv50_comptag_fini(struct nv50_core *c)
{
    if (c->comptag_ready) vram_heap_fini(&c->comptags);
    c->comptag_ready = NV_FALSE;
    c->ntags = 0;
}

/* The kinds COMPRESS accepts and the mode each gets: envytools
 * g80-surface.rst's storage type table lists SINGLE for the 32- and
 * 64-bit multisampled colour kinds (BLOCKLINEAR_32_MS4/MS8 0x78/0x79,
 * _64_MS4/MS8 0x7c/0x7d), Mesa allocates exactly these as 0xf8/0xf9/
 * 0xfc/0xfd = kind | SINGLE (nv50_miptree.c nv50_mt_choose_storage_type).
 * Z32 / Z32_S8_X24 at MS4/MS8 (0x42/0x43, 0x62/0x63) SINGLE: no reference
 * has them, the card does (plan C4, docs/history/hardware-2026-12-13.md 2026-11-10: `shader-gpu comp
 * zeta` byte-identical colour, Z and stencil, stored compressed, no trap;
 * DOUBLE traps ZETA_STORAGE_TYPE_MISMATCH on 0x6x and gains nothing on
 * 0x4x). 1x/2x colour on 0x78 (no gain, C3) and the Z kinds at MS1/MS2
 * (not tested) stay refused (CLAUDE.md rule 1 in spirit). */
u32 nv50_comptag_mode(u32 kind)
{
    switch (kind) {
    case 0x78: case 0x79: case 0x7c: case 0x7d:
    case NV_G80_STORAGE_TYPE_Z32_MS4: case NV_G80_STORAGE_TYPE_Z32_MS8:
    case NV_G80_STORAGE_TYPE_Z32_S8_X24_MS4: case NV_G80_STORAGE_TYPE_Z32_S8_X24_MS8:
        return NV_G80_COMPRESSION_SINGLE;
    default:
        return NV_G80_COMPRESSION_NONE;
    }
}

nv_bool nv50_comptag_zeta_kind(u32 kind)
{
    return (kind >= NV_G80_STORAGE_TYPE_Z32_MS1 && kind <= NV_G80_STORAGE_TYPE_Z32_MS8) ||
           (kind >= NV_G80_STORAGE_TYPE_Z32_S8_X24_MS1 && kind <= NV_G80_STORAGE_TYPE_Z32_S8_X24_MS8);
}

/* The C4 experiment (docs/history/plans/fsaa-compression-plan.md): no
 * reference compresses Z32_FLOAT or Z32_S8_X24 (Mesa allocates them without
 * the compression bits, envytools' zeta table is a TODO); `shader-gpu comp
 * zeta` and `bw` set c->comptag_zeta_try to SINGLE or DOUBLE to try one
 * on the card for every Z kind, over the table. Nothing else sets it (the
 * VxD's core stays at NONE: the table's 4x/8x SINGLE). */
u32 nv50_comptag_mode_for(const struct nv50_core *c, u32 kind)
{
    if (c->comptag_zeta_try != NV_G80_COMPRESSION_NONE && nv50_comptag_zeta_kind(kind)) {
        os_warn("comptag: EXPERIMENT: kind %02x compressed %s (comptag_zeta_try)", kind,
                c->comptag_zeta_try == NV_G80_COMPRESSION_DOUBLE ? "DOUBLE" : "SINGLE");
        return c->comptag_zeta_try == NV_G80_COMPRESSION_DOUBLE ? NV_G80_COMPRESSION_DOUBLE : NV_G80_COMPRESSION_SINGLE;
    }
    return nv50_comptag_mode(kind);
}

int nv50_comptag_alloc(struct nv50_core *c, u32 n, u32 *first)
{
    u64 at;
    if (!c->comptag_ready || n == 0 || n > c->ntags) return NV50_ERR_NOMEM;
    if (vram_alloc(&c->comptags, n, 1, &at) != NV50_OK) return NV50_ERR_NOMEM;
    *first = (u32)at;
    return NV50_OK;
}

void nv50_comptag_free(struct nv50_core *c, u32 first, u32 n)
{
    if (!c->comptag_ready || !nv50_comptag_owned(c, first, n) || vram_free(&c->comptags, first) != NV50_OK)
        os_err("comptag: free of cells %u..%u, which are not one allocated run", first, first + n - 1);
}

nv_bool nv50_comptag_owned(const struct nv50_core *c, u32 first, u32 n)
{
    const struct vram_block *b;
    if (!c->comptag_ready || n == 0 || first >= c->ntags || n > c->ntags - first) return NV_FALSE;
    for (b = c->comptags.head; b; b = b->next)
        if (b->offset == first) return b->used && b->size == n;
    return NV_FALSE;
}

u32 nv50_comptag_free_cells(const struct nv50_core *c)
{
    return c->comptag_ready ? (u32)(c->comptags.size - c->comptags.used) : 0;
}

u32 nv50_comptag_largest_free(const struct nv50_core *c)
{
    return c->comptag_ready ? (u32)vram_largest_free(&c->comptags) : 0;
}
