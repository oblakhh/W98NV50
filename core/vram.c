/*
 * vram.c - first-fit heap with free-list coalescing.
 *
 * Used for the VRAM heap and for instance memory. OS-independent apart
 * from os_malloc/os_free for the block list; tested in core/tests/test_vram.c.
 *
 * Blocks form a doubly linked list sorted by offset, covering the whole
 * range with no gaps. Allocation splits a free block (possibly leaving a
 * small free block in front for alignment); free merges with free
 * neighbours. O(n) in the number of blocks, which is fine for the few
 * thousand surfaces a Win98 game has.
 */
#include "nv50core/core.h"

static struct vram_block *new_block(u64 offset, u64 size, nv_bool used)
{
    struct vram_block *b = (struct vram_block *)os_malloc(sizeof *b);
    if (!b) return NULL;
    b->offset = offset;
    b->size = size;
    b->used = used;
    b->prev = b->next = NULL;
    return b;
}

int vram_heap_init(struct vram_heap *h, u64 base, u64 size)
{
    os_memset(h, 0, sizeof *h);
    if (size == 0) return NV50_ERR_INVAL;
    h->base = base;
    h->size = size;
    h->head = new_block(base, size, NV_FALSE);
    if (!h->head) return NV50_ERR_NOMEM;
    h->nblocks = 1;
    return NV50_OK;
}

void vram_heap_fini(struct vram_heap *h)
{
    struct vram_block *b = h->head;
    while (b) {
        struct vram_block *n = b->next;
        os_free(b);
        b = n;
    }
    os_memset(h, 0, sizeof *h);
}

int vram_alloc(struct vram_heap *h, u64 size, u64 align, u64 *out_offset)
{
    struct vram_block *b;

    if (size == 0) return NV50_ERR_INVAL;
    if (align == 0) align = 1;
    if (align & (align - 1)) return NV50_ERR_INVAL;
    size = NV_ALIGN(size, 4096);
    if (align < 4096) align = 4096;

    for (b = h->head; b; b = b->next) {
        u64 start, pad;
        if (b->used) continue;
        start = NV_ALIGN(b->offset, align);
        pad = start - b->offset;
        if (pad >= b->size || b->size - pad < size) continue;

        /* split off the alignment padding in front */
        if (pad) {
            struct vram_block *f = new_block(b->offset, pad, NV_FALSE);
            if (!f) return NV50_ERR_NOMEM;
            f->prev = b->prev;
            f->next = b;
            if (b->prev) b->prev->next = f; else h->head = f;
            b->prev = f;
            b->offset += pad;
            b->size -= pad;
            h->nblocks++;
        }
        /* split off the tail */
        if (b->size > size) {
            struct vram_block *t = new_block(b->offset + size, b->size - size, NV_FALSE);
            if (!t) return NV50_ERR_NOMEM;
            t->prev = b;
            t->next = b->next;
            if (b->next) b->next->prev = t;
            b->next = t;
            b->size = size;
            h->nblocks++;
        }
        b->used = NV_TRUE;
        h->used += size;
        *out_offset = b->offset;
        return NV50_OK;
    }
    return NV50_ERR_NOMEM;
}

static void merge_into(struct vram_heap *h, struct vram_block *keep, struct vram_block *gone)
{
    keep->size += gone->size;
    keep->next = gone->next;
    if (gone->next) gone->next->prev = keep;
    os_free(gone);
    h->nblocks--;
}

int vram_free(struct vram_heap *h, u64 offset)
{
    struct vram_block *b;
    for (b = h->head; b; b = b->next) {
        if (b->offset != offset) continue;
        if (!b->used) return NV50_ERR_INVAL;   /* double free */
        b->used = NV_FALSE;
        h->used -= b->size;
        if (b->next && !b->next->used) merge_into(h, b, b->next);
        if (b->prev && !b->prev->used) merge_into(h, b->prev, b);
        return NV50_OK;
    }
    return NV50_ERR_INVAL;
}

u64 vram_largest_free(const struct vram_heap *h)
{
    u64 best = 0;
    const struct vram_block *b;
    for (b = h->head; b; b = b->next)
        if (!b->used && b->size > best) best = b->size;
    return best;
}

int vram_check(const struct vram_heap *h)
{
    const struct vram_block *b;
    u64 expect = h->base, used = 0;
    u32 n = 0;
    for (b = h->head; b; b = b->next) {
        if (b->offset != expect) return -1;               /* gap or overlap */
        if (b->size == 0) return -2;
        if (b->prev && !b->prev->used && !b->used) return -3;   /* unmerged free neighbours */
        if (b->next && b->next->prev != b) return -4;
        if (b->used) used += b->size;
        expect += b->size;
        n++;
    }
    if (expect != h->base + h->size) return -5;
    if (used != h->used) return -6;
    if (n != h->nblocks) return -7;
    return 0;
}
