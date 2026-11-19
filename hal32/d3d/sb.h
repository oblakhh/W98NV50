/* SPDX-License-Identifier: MIT */
/*
 * sb.h - the state-block arena of DrawPrimitives2 (dp2.c STATESET): the
 * blocks' recorded tokens, one after the other in one arena of the
 * shared data, compacted when full. Header only and free of Windows
 * types, so hal32/tests/test_sb.c checks it on Linux.
 *
 * A recording is per context (docs/history/plans/hal-lock-plan.md section 7):
 * any number of contexts may record at once, each into its own entry, and a
 * recording spans DrawPrimitives2 calls. A recording grows at the arena
 * top; one that is not at the top when it grows (another block was begun
 * or grew after it) is first moved to the top, its old place a gap the
 * next compaction closes. Compaction moves the live blocks down in arena
 * order and keeps every entry's index, so a context's entry index stays
 * valid across it. Entries are found by (context, handle).
 */
#ifndef NV50HAL_SB_H
#define NV50HAL_SB_H

#include "nv50core/types.h"

#define SB_MAX 512                      /* entries */

struct sb_entry {
    u32 ctx, handle;                    /* the context that owns it and its block handle */
    u32 off, len;                       /* the recorded tokens: arena bytes [off, off + len) */
    u8 live, broken;                    /* broken: the arena was full, the recording is incomplete */
};

struct sb_arena {
    struct sb_entry e[SB_MAX];
    u8 *mem;                            /* size bytes (the caller's) */
    u32 size, top;                      /* bytes in use up to top (gaps of deleted or moved blocks below) */
};

static __inline void sb_copy(u8 *d, const u8 *s, u32 n)
{
    if (d < s)
        while (n--) *d++ = *s++;
    else if (d > s)
        while (n--) d[n] = s[n];
}

static __inline void sb_init(struct sb_arena *a, u8 *mem, u32 size)
{
    u32 i;
    for (i = 0; i < SB_MAX; i++) {
        a->e[i].ctx = a->e[i].handle = a->e[i].off = a->e[i].len = 0;
        a->e[i].live = a->e[i].broken = 0;
    }
    a->mem = mem;
    a->size = size;
    a->top = 0;
}

/* the live entry of (ctx, handle), -1: none */
static __inline int sb_find(const struct sb_arena *a, u32 ctx, u32 handle)
{
    int i;
    for (i = 0; i < SB_MAX; i++)
        if (a->e[i].live && a->e[i].ctx == ctx && a->e[i].handle == handle) return i;
    return -1;
}

/* live blocks moved down in arena order, the gaps closed. The next block
 * is the one after the last moved in (offset, index) order: an empty
 * block (a recording before its first token) sits where the next one
 * starts, and "the lowest at or above top" chose it again for ever (the
 * loop of dp2.c until 2026-11-14, test_sb) */
static __inline void sb_compact(struct sb_arena *a)
{
    u32 top = 0, last_off = 0;
    int last = -1;
    for (;;) {
        int i, low = -1;
        for (i = 0; i < SB_MAX; i++) {  /* the first live block after the last one moved */
            const struct sb_entry *e = &a->e[i];
            if (!e->live || !(e->off > last_off || (e->off == last_off && i > last))) continue;
            if (low < 0 || e->off < a->e[low].off) low = i;
        }
        if (low < 0) break;
        last_off = a->e[low].off;
        last = low;
        if (a->e[low].off != top) sb_copy(a->mem + top, a->mem + a->e[low].off, a->e[low].len);
        a->e[low].off = top;
        top += a->e[low].len;
    }
    a->top = top;
}

/* a new, empty block for (ctx, handle) at the top; its index, -1: no free entry */
static __inline int sb_begin(struct sb_arena *a, u32 ctx, u32 handle)
{
    int i;
    for (i = 0; i < SB_MAX && a->e[i].live; i++)
        ;
    if (i == SB_MAX) return -1;
    a->e[i].ctx = ctx;
    a->e[i].handle = handle;
    a->e[i].off = a->top;
    a->e[i].len = 0;
    a->e[i].broken = 0;
    a->e[i].live = 1;
    return i;
}

/* n bytes at the end of block i (moved to the top first if it is not
 * there); 0 when they do not fit even after a compaction: the block is
 * broken from here (nothing more is appended to it) */
static __inline int sb_append(struct sb_arena *a, int i, const void *data, u32 n)
{
    struct sb_entry *b = &a->e[i];
    if (b->broken) return 0;
    if (b->off + b->len != a->top) {    /* not at the top: moved there */
        if (a->top + b->len + n > a->size) sb_compact(a);
        if (b->off + b->len != a->top) {
            if (a->top + b->len + n > a->size) {
                b->broken = 1;
                return 0;
            }
            sb_copy(a->mem + a->top, a->mem + b->off, b->len);
            b->off = a->top;
            a->top += b->len;
        }
    }
    if (a->top + n > a->size) {
        sb_compact(a);                  /* keeps the top block at the top */
        if (a->top + n > a->size) {
            b->broken = 1;
            return 0;
        }
    }
    sb_copy(a->mem + a->top, (const u8 *)data, n);
    a->top += n;
    b->len += n;
    return 1;
}

static __inline void sb_delete(struct sb_arena *a, int i)
{
    if (i >= 0 && i < SB_MAX) a->e[i].live = 0;
}

/* every block of a context goes (ContextDestroy) */
static __inline void sb_forget_ctx(struct sb_arena *a, u32 ctx)
{
    int i;
    for (i = 0; i < SB_MAX; i++)
        if (a->e[i].live && a->e[i].ctx == ctx) a->e[i].live = 0;
}

#endif
