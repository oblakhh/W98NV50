/* SPDX-License-Identifier: MIT */
/*
 * bo.c - buffer objects over the VRAM heap and pinned system memory.
 *
 * Every BO is mapped into the shared GPU VM (mmu.c) when it is allocated;
 * VRAM BOs asked for with NV50_BO_FLAG_CPU_MAP are also mapped into BAR1
 * through the BAR1 page tables (bar.c), so CPU access is no longer limited
 * to the first 256 MB of VRAM.
 *
 * Page size (our policy, following nouveau's choice in spirit:
 * mmu/vmmnv50.c offers 64 KiB pages for VRAM only, NVKM_VMM_PAGE_xVxC, and
 * 4 KiB pages for VRAM and host, xVHx): VRAM BOs of 64 KiB or more use
 * 64 KiB pages and are 64 KiB aligned in VRAM; everything else 4 KiB.
 *
 * NV50_BO_FLAG_COMPRESS (docs/history/plans/fsaa-compression-plan.md C1): the
 * BO's PTEs carry COMPRESSION and TAG with (size >> 16) * comp cells of the
 * tag pool (comptag.c), mode by kind (nv50_comptag_mode). Refused (INVAL,
 * logged): a kind without a compressed form, system memory and BOs below
 * 64 KiB (4 KiB pages cannot carry compression, mmu/vmmnv50.c
 * nv50_vmm_valid), and CPU_MAP or ZERO: a CPU mapping goes through BAR1's
 * 4 KiB pages without the tag and sees the raw sectors (nouveau maps
 * BAR1 with 4 KiB pages, mmu/memnv50.c:60, so it never CPU-maps a
 * compressed BO either). No free run of cells: the BO maps uncompressed,
 * logged once (nouveau's rule, core/memory.c nvkm_memory_tags_get).
 */
#include "nv50core/core.h"
#include "hw/nv50_defs.h"

/* VRAM layout: [0, 256 KiB) VBIOS, [0, bar1_ident) the scanout window
 * (kept out of the heap: the display engine reads it; the VBE modes scan
 * out from 0, the native desktop from NV50_NATIVE_FB_OFFSET, flip chains
 * follow the screen), then the heap, then the instmem carve-out
 * (instmem.c), then the 1 MiB VBIOS tail. The window is a fixed size
 * (NV50_BAR1_IDENT_DEFAULT, 32 MiB): this runs before anything knows a
 * mode, and BAR1's VA heap starts at its end. */
int nv50_vram_init(struct nv50_core *c)
{
    u64 ident, base, top;
    int r;

    ident = NV50_BAR1_IDENT_DEFAULT;
    if (ident > c->bar1.size) ident = c->bar1.size & ~0xffffull;
    if (ident > c->vram_size / 2) ident = (c->vram_size / 2) & ~0xffffull;
    c->bar1_ident = ident;

    base = NV_MAX(c->vram_rsvd_head, ident);
    top = c->vram_size - c->vram_rsvd_tail;
    if (top <= base) return NV50_ERR_NOMEM;
    if ((r = vram_heap_init(&c->vram, base, top - base)) != NV50_OK) return r;
    c->vram_ready = NV_TRUE;
    /* nouveau sizes the tag pool in nvkm_fb_oneinit, with the RAM */
    return nv50_comptag_init(c);
}

struct nv50_bo *nv50_bo_lookup(struct nv50_core *c, u32 handle)
{
    struct nv50_bo *b;
    for (b = c->bos; b; b = b->next)
        if (b->handle == handle) return b;
    return NULL;
}

static void bo_release(struct nv50_core *c, struct nv50_bo *b)
{
    if (b->orphan && c->n_orphans) c->n_orphans--;  /* owner.c: also when a late BO_FREE takes it first */
    if (b->gpu) nv50_mmu_unmap(c, b->gpu, b->size, b->page_shift);
    /* after the unmap and its TLB flush: nothing translates to the cells
     * any more (nvkm_memory_tags_put on the memory's destructor) */
    if (b->ntags) nv50_comptag_free(c, b->tag, b->ntags);
    if (b->bar1_off != ~0ull) nv50_bar1_unmap(c, b->bar1_off, b->size);
    if (b->domain == NV50_BO_DOMAIN_VRAM) vram_free(&c->vram, b->vram_offset);
    else os_pinned_free(&b->sys);
    os_free(b);
}

static int nv50_bo_alloc_locked(struct nv50_core *c, const struct nv50_bo_alloc_in *in, u32 owner, struct nv50_bo_alloc_out *out)
{
    struct nv50_bo *b;
    u64 align;
    u32 comp = NV_G80_COMPRESSION_NONE;
    int r;

    if (in->size == 0) return NV50_ERR_INVAL;
    if (in->domain != NV50_BO_DOMAIN_VRAM && in->domain != NV50_BO_DOMAIN_SYSMEM) return NV50_ERR_INVAL;
    if (in->align & (in->align - 1)) return NV50_ERR_INVAL;
    if (!nv50_mmu_kind_valid(in->memtype)) return NV50_ERR_INVAL;
    if (in->domain == NV50_BO_DOMAIN_SYSMEM && in->memtype) return NV50_ERR_INVAL;
    if (nv50_mmu_kind_type(in->memtype) != 0x01) {
        /* nouveau types VRAM by bank swizzle (fb/ramnv50.c nv50_ram_ctor +
         * nvkm_mm node types) and refuses a kind whose type differs from
         * the memory's (mmu/vmmnv50.c nv50_vmm_valid, line 286). Our heap is
         * untyped, i.e. all of it is what memtype 0 is, type 0x01 "no bank
         * swizzle": kinds of that type (0x70 / 0x74 tiled colour, ...) are
         * valid on it, swizzled ones (type 0x02) need the typed heap first
         * (docs/hw/bringup.md "Known gaps"). */
        os_err("bo: memtype %02x refused: bank-swizzled kinds need a typed VRAM heap", in->memtype);
        return NV50_ERR_UNSUPP;
    }
    if (in->flags & NV50_BO_FLAG_COMPRESS) {
        comp = nv50_comptag_mode_for(c, in->memtype);
        if (in->domain != NV50_BO_DOMAIN_VRAM) {
            os_err("bo: COMPRESS refused: system memory cannot be compressed");
            return NV50_ERR_INVAL;
        }
        if (in->flags & (NV50_BO_FLAG_CPU_MAP | NV50_BO_FLAG_ZERO)) {
            os_err("bo: COMPRESS refused with CPU_MAP or ZERO: a CPU mapping would see the raw sectors");
            return NV50_ERR_INVAL;
        }
        if (comp == NV_G80_COMPRESSION_NONE) {
            os_err("bo: COMPRESS refused: kind %02x has no compressed form here (comptag.c)", in->memtype);
            return NV50_ERR_INVAL;
        }
        if (in->size < 0x10000) {
            os_err("bo: COMPRESS refused: %u bytes take 4 KiB pages, which cannot carry compression", (u32)in->size);
            return NV50_ERR_INVAL;
        }
    }
    if (!c->vram_ready) return NV50_ERR_HW;
    nv50_bo_reap(c);
    if (c->n_orphans || c->n_chan_orphans) nv50_owner_reap(c);   /* a destroyed process's channels and buffers, if nothing can use them now */

    b = (struct nv50_bo *)os_malloc(sizeof *b);
    if (!b) return NV50_ERR_NOMEM;
    os_memset(b, 0, sizeof *b);
    b->handle = c->next_handle++;
    b->domain = in->domain;
    b->layout = in->layout;
    b->tile_mode = in->tile_mode;
    b->memtype = in->memtype;
    b->owner = owner;
    b->bar1_off = ~0ull;
    b->page_shift = (in->domain == NV50_BO_DOMAIN_VRAM && in->size >= 0x10000) ? 16 : 12;
    b->size = NV_ALIGN(in->size, (u64)1 << b->page_shift);
    align = in->align ? in->align : 4096;
    if (align < ((u64)1 << b->page_shift)) align = (u64)1 << b->page_shift;

    if (in->domain == NV50_BO_DOMAIN_VRAM) {
        r = vram_alloc(&c->vram, b->size, align, &b->vram_offset);
        if (r) { os_free(b); return r; }
    } else {
        if (os_pinned_alloc(b->size, (in->flags & NV50_BO_FLAG_CONTIG) ? NV_TRUE : NV_FALSE, &b->sys)) {
            os_free(b);
            return NV50_ERR_NOMEM;
        }
        if (!b->sys.contiguous) {
            /* os.h has no page list yet; the VxD's _PageAllocate path brings one */
            os_err("bo: non-contiguous sysmem cannot be mapped yet");
            os_pinned_free(&b->sys);
            os_free(b);
            return NV50_ERR_UNSUPP;
        }
        b->cpu = b->sys.cpu;
    }

    if (comp != NV_G80_COMPRESSION_NONE) {
        u32 want = (u32)(b->size >> 16) * comp;
        if (nv50_comptag_alloc(c, want, &b->tag) == NV50_OK) {
            b->comp = comp;
            b->ntags = want;
        } else {
            os_warn("bo %u: %u tag cells wanted, %u free (largest run %u, pool %u): uncompressed", b->handle, want,
                    nv50_comptag_free_cells(c), nv50_comptag_largest_free(c), c->ntags);
        }
    }
    if (c->mmu_ready) {
        r = nv50_mmu_map_comp(c, b->domain, b->domain == NV50_BO_DOMAIN_VRAM ? b->vram_offset : b->sys.bus,
                              b->size, b->memtype, b->page_shift, b->comp, b->tag, &b->gpu);
        if (r) { bo_release(c, b); return r; }
    }
    if (in->domain == NV50_BO_DOMAIN_VRAM && (in->flags & NV50_BO_FLAG_CPU_MAP)) {
        if (c->bar_ready) {
            r = nv50_bar1_map(c, b->vram_offset, b->size, b->memtype, &b->bar1_off);
            if (r) { bo_release(c, b); return r; }
            b->cpu = (void *)(c->bar1.cpu + b->bar1_off);
        } else if (b->vram_offset + b->size <= c->bar1.size) {
            /* before nv50_bar_init BAR1 is a linear window onto VRAM */
            b->cpu = (void *)(c->bar1.cpu + b->vram_offset);
        } else {
            os_warn("bo %u: VRAM %llx beyond the linear BAR1 window and no BAR1 VM", b->handle,
                    (unsigned long long)b->vram_offset);
        }
    }
    if ((in->flags & NV50_BO_FLAG_ZERO) && b->cpu)
        os_memset(b->cpu, 0, (u32)b->size);

    b->next = c->bos;
    c->bos = b;

    os_memset(out, 0, sizeof *out);
    out->handle = b->handle;
    out->cpu_lin = (u32)(uptr)b->cpu;
    out->gpu = b->gpu;
    out->size = b->size;
    out->vram_offset = b->vram_offset;
    return NV50_OK;
}

int nv50_bo_alloc(struct nv50_core *c, const struct nv50_bo_alloc_in *in, u32 owner, struct nv50_bo_alloc_out *out)
{
    int r;
    os_lock();
    r = nv50_bo_alloc_locked(c, in, owner, out);
    os_unlock();
    return r;
}

struct nv50_bo *nv50_bo_new_kernel(struct nv50_core *c, u64 size, u32 flags)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    os_memset(&in, 0, sizeof in);
    in.size = size;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.flags = flags | NV50_BO_FLAG_CPU_MAP;
    struct nv50_bo *b;
    if (nv50_bo_alloc(c, &in, 0, &out) != NV50_OK) return NULL;
    b = nv50_bo_lookup(c, out.handle);
    if (b) b->kernel = NV_TRUE;
    return b;
}

static int nv50_bo_free_locked(struct nv50_core *c, u32 handle, u32 chan, u32 seq)
{
    struct nv50_bo **pp, *b;
    for (pp = &c->bos; (b = *pp) != NULL; pp = &b->next) {
        if (b->handle != handle) continue;
        if (chan && (s32)(nv50_fence_current(c, chan) - seq) < 0) {
            /* Deferred: freed by nv50_bo_reap once seq passes. */
            b->pending_free_chan = chan;
            b->pending_free_seq = seq;
            return NV50_ERR_BUSY;
        }
        *pp = b->next;
        bo_release(c, b);
        return NV50_OK;
    }
    return NV50_ERR_INVAL;
}

/* BO_FREE from a client: a wrong handle must not take a channel's own
 * buffers (review 2026-11-06: freeing a channel's fence page left
 * ch->fence dangling), and a channel number the reaper cannot look up is
 * refused. A free deferred until the fence passes is a success. */
int nv50_bo_free_client(struct nv50_core *c, u32 handle, u32 chan, u32 seq)
{
    struct nv50_bo *b;
    int r;
    if (chan >= NV50_MAX_CHANNELS) return NV50_ERR_INVAL;
    os_lock();
    b = nv50_bo_lookup(c, handle);
    if (!b || b->kernel) r = NV50_ERR_INVAL;
    else r = nv50_bo_free_locked(c, handle, chan, seq);
    os_unlock();
    return r == NV50_ERR_BUSY ? NV50_OK : r;
}

int nv50_bo_free(struct nv50_core *c, u32 handle, u32 chan, u32 seq)
{
    int r;
    os_lock();
    r = nv50_bo_free_locked(c, handle, chan, seq);
    os_unlock();
    return r;
}

static void nv50_bo_reap_locked(struct nv50_core *c)
{
    struct nv50_bo **pp, *b;
    for (pp = &c->bos; (b = *pp) != NULL; ) {
        if (b->pending_free_chan &&
            (!c->chans[b->pending_free_chan % NV50_MAX_CHANNELS].active ||
             (s32)(nv50_fence_current(c, b->pending_free_chan) - b->pending_free_seq) >= 0)) {
            *pp = b->next;
            bo_release(c, b);
            continue;
        }
        pp = &b->next;
    }
}

void nv50_bo_reap(struct nv50_core *c)
{
    os_lock();
    nv50_bo_reap_locked(c);
    os_unlock();
}

/* No lock: the VxD calls it from the interrupt handler (interrupts off,
 * the list cannot change under it); Linux from the polling thread. */
struct nv50_bo *nv50_bo_by_gpu(struct nv50_core *c, u64 va)
{
    struct nv50_bo *b;
    for (b = c->bos; b; b = b->next)
        if (b->gpu && va >= b->gpu && va - b->gpu < b->size) return b;
    return NULL;
}

void nv50_bo_describe_va(struct nv50_core *c, u64 va, const char *who)
{
    static const char *const mode[4] = { "none", "SINGLE", "DOUBLE", "?" };
    struct nv50_bo *b = nv50_bo_by_gpu(c, va);
    if (!b) {
        os_err("%s: VA %llx lies in no BO", who, (unsigned long long)va);
        return;
    }
    if (b->comp)
        os_err("%s: VA %llx is BO %u + %llx (%s %llx, %llx bytes, %u-bit pages, kind %02x, compression %s, "
               "tag cells %u..%u, cell of this page %u)", who, (unsigned long long)va, b->handle,
               (unsigned long long)(va - b->gpu), b->domain == NV50_BO_DOMAIN_VRAM ? "VRAM" : "sysmem",
               (unsigned long long)(b->domain == NV50_BO_DOMAIN_VRAM ? b->vram_offset : b->sys.bus),
               (unsigned long long)b->size, b->page_shift, b->memtype, mode[b->comp & 3], b->tag,
               b->tag + b->ntags - 1, b->tag + (u32)((va - b->gpu) >> 16) * b->comp);
    else
        os_err("%s: VA %llx is BO %u + %llx (%s %llx, %llx bytes, %u-bit pages, kind %02x, uncompressed)", who,
               (unsigned long long)va, b->handle, (unsigned long long)(va - b->gpu),
               b->domain == NV50_BO_DOMAIN_VRAM ? "VRAM" : "sysmem",
               (unsigned long long)(b->domain == NV50_BO_DOMAIN_VRAM ? b->vram_offset : b->sys.bus),
               (unsigned long long)b->size, b->page_shift, b->memtype);
}
