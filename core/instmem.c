/* SPDX-License-Identifier: MIT */
/*
 * instmem.c - instance memory: the VRAM region holding page tables, RAMHT,
 * RAMFC, DMA objects and engine context objects.
 *
 * Port of nouveau nvkm/subdev/instmem/nv50.c, instmem/base.c and
 * core/gpuobj.c (torvalds/linux @ 5b0764a53235). From source, unverified
 * on hardware.
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Divergences (docs/hw/bringup.md):
 *  - nouveau allocates instance objects anywhere in the VRAM heap, from the
 *    top (fb/ram.c nvkm_ram_get(.., back = true)), and maps each one into
 *    the BAR2 (= PCI BAR3) VM on demand with LRU eviction
 *    (nv50_instobj_kmap). We carve one region from the top of usable VRAM
 *    (below the 1 MB VBIOS tail, CLAUDE.md rule 6), allocate inside it top
 *    down with the same nvkm_mm_tail placement, and nv50_bar_init maps the
 *    whole region linearly into BAR3 once. Same objects, same alignment,
 *    simpler CPU access, no eviction. The region is at most BAR3's lower
 *    16 MiB: the upper half is the VBIOS's VBE alias of VRAM 0 (bar.c).
 *  - CPU access: through BAR3 once nv50_bar_init has enabled it
 *    (c->bar3_ready), through the PRAMIN window before that, exactly the
 *    two paths of nv50_instobj_fast / nv50_instobj_slow.
 */
#include "nv50core/core.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_regs_extra.h"

/* instmem/nv50.c nv50_instobj_wr32_slow: base = addr & 0xffffff00000ULL,
 * window offset = addr & 0x000000fffffULL. */
#define PRAMIN_BASE_MASK   0xffffff00000ull
#define PRAMIN_OFF_MASK    0x000000fffffull

int nv50_instmem_init(struct nv50_core *c)
{
    u64 top, size, view;
    int r;

    if (!c->vram_ready) return NV50_ERR_HW;
    /* Size: our policy, VRAM / 16 clamped to [8, 16] MiB and to BAR3's
     * instance view, which nv50_bar_init maps linearly (nouveau's BAR2 VM
     * covers the whole PCI BAR, bar/nv50.c nv50_bar_oneinit: size =
     * resource_size(NVKM_BAR2_INST), and maps objects into it on demand).
     * The view is BAR3 below the VBE alias at NV50_BAR3_VBE_OFFSET when
     * BAR3 has room for the alias (32 MiB on the GTS 250), else all of
     * BAR3. Every object stays CPU-reachable through BAR3: a full view is
     * an allocation failure (nv50_gpuobj_new), never an address outside
     * it. */
    view = c->bar3.cpu ? c->bar3.size : 0;
    c->bar3_vbe = 0;
    if (view >= NV50_BAR3_VBE_OFFSET + NV50_BAR3_VBE_SIZE) {
        c->bar3_vbe = NV50_BAR3_VBE_SIZE;
        view = NV50_BAR3_VBE_OFFSET;
    }
    size = c->vram_size / 16;
    if (size < NV50_INSTMEM_MIN) size = NV50_INSTMEM_MIN;
    if (size > NV50_INSTMEM_MAX) size = NV50_INSTMEM_MAX;
    if (view && size > view) size = view & ~0xfffffull;
    top = c->vram_size - c->vram_rsvd_tail;   /* rule 6: never the last 1 MB */

    c->im_size = size;
    c->im_base = (top - size) & ~0xfffffull;
    if (c->im_base < c->vram.base) return NV50_ERR_NOMEM;
    if (c->bar3_vbe > c->im_base) {           /* VRAM [0, 16 MiB) would reach the carve-out */
        os_warn("instmem: %llu MiB of VRAM leave no room for BAR3's VBE alias: none", (unsigned long long)(c->vram_size >> 20));
        c->bar3_vbe = 0;
    }
    /* Take the carve-out away from the general VRAM heap. */
    {
        u64 got;
        r = vram_alloc_tail(&c->vram, c->vram.base + c->vram.size - c->im_base, 4096, &got);
        if (r || got != c->im_base) {
            os_err("instmem: cannot reserve VRAM %llx..%llx", (unsigned long long)c->im_base,
                   (unsigned long long)(c->im_base + c->im_size));
            return NV50_ERR_NOMEM;
        }
    }
    r = vram_heap_init(&c->instmem, c->im_base, c->im_size);
    if (r) return r;
    /* instmem/nv50.c nv50_instmem_fini: imem->addr = ~0ULL */
    c->pramin_base = ~0ull;
    c->bar3_ready = NV_FALSE;
    c->instmem_ready = NV_TRUE;
    os_info("instmem: %llu KiB at VRAM %llx, BAR3 [0, %llu KiB); BAR3's VBE alias: %llu KiB", (unsigned long long)(c->im_size >> 10),
            (unsigned long long)c->im_base, (unsigned long long)(c->im_size >> 10), (unsigned long long)(c->bar3_vbe >> 10));
    return NV50_OK;
}

void nv50_instmem_window_lost(struct nv50_core *c)
{
    c->pramin_base = ~0ull;
}

static nv_bool via_bar3(const struct nv50_core *c, u64 addr)
{
    return c->bar3_ready && addr >= c->im_base && addr - c->im_base < c->im_size;
}

/* instmem/nv50.c nv50_instmem_set_bar0_window_addr */
static void window(struct nv50_core *c, u64 base)
{
    NV_SRC_SCOPE("subdev/instmem/nv50.c:420 nv50_instmem_set_bar0_window_addr");
    nv_wr32(c, NV_PBUS_HOST_MEM_PMEM, (u32)(base >> NV_PBUS_HOST_MEM_PMEM_OFFSET__SHR));
    c->pramin_base = base;
    NV_SRC_END();
}

/* instmem/nv50.c nv50_instobj_rd32_slow / nv50_instobj_rd32 */
u32 nv50_instmem_rd32(struct nv50_core *c, u64 addr)
{
    u64 base = addr & PRAMIN_BASE_MASK;
    if (via_bar3(c, addr))
        return os_rd32(&c->bar3, (u32)(addr - c->im_base));
    if (c->pramin_base != base) {
        /* nv50_instmem_set_bar0_window_addr: wr32(0x001700, addr >> 16) */
        window(c, base);
    }
    return nv_rd32(c, NV_PMEM + (u32)(addr & PRAMIN_OFF_MASK));
}

/* instmem/nv50.c nv50_instobj_wr32_slow / nv50_instobj_wr32 */
void nv50_instmem_wr32(struct nv50_core *c, u64 addr, u32 v)
{
    u64 base = addr & PRAMIN_BASE_MASK;
    if (via_bar3(c, addr)) {
        os_wr32(&c->bar3, (u32)(addr - c->im_base), v);
        return;
    }
    if (c->pramin_base != base) {
        window(c, base);
    }
    nv_wr32(c, NV_PMEM + (u32)(addr & PRAMIN_OFF_MASK), v);
}

/* nvkm_done -> instmem/nv50.c nv50_instobj_release: wmb(); nvkm_bar_flush() */
void nv50_instmem_done(struct nv50_core *c)
{
    os_wmb();
    nv50_bar_flush(c);
}

u32 nv50_ro32(struct nv50_core *c, const struct nv50_gpuobj *o, u32 off)
{
    return nv50_instmem_rd32(c, o->addr + off);
}

void nv50_wo32(struct nv50_core *c, const struct nv50_gpuobj *o, u32 off, u32 v)
{
    nv50_instmem_wr32(c, o->addr + off, v);
}

/* include/nvkm/core/memory.h nvkm_wo64: low word, then high word */
void nv50_wo64(struct nv50_core *c, const struct nv50_gpuobj *o, u32 off, u64 v)
{
    nv50_wo32(c, o, off + 0, (u32)v);
    nv50_wo32(c, o, off + 4, (u32)(v >> 32));
}

static u32 order_base_2(u32 n)
{
    u32 o = 0;
    while (((u32)1 << o) < n) o++;
    return o;
}

/* core/gpuobj.c nvkm_gpuobj_ctor; for parent == NULL also
 * instmem/base.c nvkm_instobj_new and instmem/nv50.c nv50_instobj_new. */
int nv50_gpuobj_new(struct nv50_core *c, u32 size, int align, nv_bool zero,
                    struct nv50_gpuobj *parent, struct nv50_gpuobj *o)
{
    u32 off;
    int r;

    os_memset(o, 0, sizeof *o);
    if (size == 0) return NV50_ERR_INVAL;
    if (parent) {
        u64 at;
        if (!parent->heap) {
            /* nvkm_mm_init(&gpuobj->heap, 0, 0, gpuobj->size, 1) */
            parent->heap = (struct vram_heap *)os_malloc(sizeof *parent->heap);
            if (!parent->heap) return NV50_ERR_NOMEM;
            if ((r = vram_heap_init_gran(parent->heap, 0, parent->size, 1)) != NV50_OK) {
                os_free(parent->heap);
                parent->heap = NULL;
                return r;
            }
        }
        /* align >= 0: nvkm_mm_head(.., max(align, 1)); else nvkm_mm_tail(.., -align) */
        if (align >= 0) r = vram_alloc(parent->heap, size, align > 0 ? (u64)align : 1, &at);
        else            r = vram_alloc_tail(parent->heap, size, (u64)(-align), &at);
        if (r) return r;
        o->parent = parent;
        o->offset = (u32)at;
        o->addr = parent->addr + at;
        o->size = size;
        if (zero) {
            NV_SRC("core/gpuobj.c:196-197 nvkm_gpuobj_ctor zero");
            for (off = 0; off < o->size; off += 4)
                nv50_wo32(c, o, off, 0x00000000);
            nv50_instmem_done(c);
        }
        return NV50_OK;
    } else {
        /* nv50_instobj_new: page = max(order_base_2(align), 12);
         * nvkm_ram_get(.., page, size, contig = true, back = true) */
        u32 a = (u32)(align < 0 ? -align : align);
        u32 page = order_base_2(a);
        u64 at;
        if (page < 12) page = 12;
        if (!c->instmem_ready) return NV50_ERR_HW;
        r = vram_alloc_tail(&c->instmem, NV_ALIGN((u64)size, (u64)1 << page), (u64)1 << page, &at);
        if (r) {
            os_err("instmem: OOM: %08x %08x %d", size, a, r);   /* instmem/base.c nvkm_instobj_new */
            return r;
        }
        o->addr = at;
        o->size = (u32)NV_ALIGN((u64)size, (u64)1 << page);   /* nvkm_vram_size: rounded */
        /* instmem/base.c nvkm_instobj_new: nv50_instmem .zero = false, so the
         * base code zeroes the requested size (not the rounded one). */
        if (zero) {
            NV_SRC("subdev/instmem/base.c:131-132 nvkm_instobj_new zero");
            for (off = 0; off < size; off += 4)
                nv50_instmem_wr32(c, o->addr + off, 0x00000000);
            nv50_instmem_done(c);
        }
        return NV50_OK;
    }
}

/* core/gpuobj.c nvkm_gpuobj_del */
void nv50_gpuobj_del(struct nv50_core *c, struct nv50_gpuobj *o)
{
    if (!o->size) return;
    if (o->heap) {
        vram_heap_fini(o->heap);
        os_free(o->heap);
    }
    if (o->parent) {
        if (o->parent->heap) vram_free(o->parent->heap, o->offset);
    } else {
        vram_free(&c->instmem, o->addr);
    }
    os_memset(o, 0, sizeof *o);
}
