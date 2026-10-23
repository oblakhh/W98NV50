/*
 * bo.c - buffer objects over the VRAM heap and pinned system memory.
 *
 * Works today for the bookkeeping; GPU mapping (nv50_mmu_map) returns
 * UNSUPP until phase 1, so `gpu` stays 0 and only CPU access through
 * BAR1 is meaningful. BAR1 is 256 MB, so VRAM allocations above that are
 * not CPU-mappable until the BAR1 VM channel exists.
 */
#include "nv50core/core.h"

struct nv50_bo *nv50_bo_lookup(struct nv50_core *c, u32 handle)
{
    struct nv50_bo *b;
    for (b = c->bos; b; b = b->next)
        if (b->handle == handle) return b;
    return NULL;
}

int nv50_bo_alloc(struct nv50_core *c, const struct nv50_bo_alloc_in *in, u32 owner, struct nv50_bo_alloc_out *out)
{
    struct nv50_bo *b;
    int r;

    if (in->size == 0) return NV50_ERR_INVAL;
    if (in->domain != NV50_BO_DOMAIN_VRAM && in->domain != NV50_BO_DOMAIN_SYSMEM) return NV50_ERR_INVAL;

    b = (struct nv50_bo *)os_malloc(sizeof *b);
    if (!b) return NV50_ERR_NOMEM;
    b->handle = c->next_handle++;
    b->domain = in->domain;
    b->layout = in->layout;
    b->tile_mode = in->tile_mode;
    b->memtype = in->memtype;
    b->owner = owner;
    b->size = NV_ALIGN(in->size, 4096);

    if (in->domain == NV50_BO_DOMAIN_VRAM) {
        r = vram_alloc(&c->vram, b->size, in->align ? in->align : 4096, &b->vram_offset);
        if (r) { os_free(b); return r; }
        if (in->flags & NV50_BO_FLAG_CPU_MAP) {
            if (b->vram_offset + b->size <= c->bar1.size)
                b->cpu = (void *)(c->bar1.cpu + b->vram_offset);
            else
                os_warn("bo %u: VRAM offset %llx beyond BAR1, no CPU mapping yet", b->handle, (unsigned long long)b->vram_offset);
        }
        if ((in->flags & NV50_BO_FLAG_ZERO) && b->cpu)
            os_memset(b->cpu, 0, (u32)b->size);
    } else {
        if (os_pinned_alloc(b->size, (in->flags & NV50_BO_FLAG_CONTIG) ? NV_TRUE : NV_FALSE, &b->sys)) {
            os_free(b);
            return NV50_ERR_NOMEM;
        }
        b->cpu = b->sys.cpu;
    }

    /* GPU VA: phase 1. For now gpu = vram_offset for VRAM (identity) and bus for sysmem,
     * which is what a flat, unpaged view of the card would see; the mmu replaces this. */
    b->gpu = in->domain == NV50_BO_DOMAIN_VRAM ? b->vram_offset : b->sys.bus;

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

int nv50_bo_free(struct nv50_core *c, u32 handle, u32 chan, u32 seq)
{
    struct nv50_bo **pp, *b;
    for (pp = &c->bos; (b = *pp) != NULL; pp = &b->next) {
        if (b->handle != handle) continue;
        if (chan && nv50_fence_current(c, chan) < seq) {
            /* Deferred: freed by the fence path once seq passes. */
            b->pending_free_chan = chan;
            b->pending_free_seq = seq;
            return NV50_ERR_BUSY;
        }
        *pp = b->next;
        if (b->domain == NV50_BO_DOMAIN_VRAM) vram_free(&c->vram, b->vram_offset);
        else os_pinned_free(&b->sys);
        os_free(b);
        return NV50_OK;
    }
    return NV50_ERR_INVAL;
}
