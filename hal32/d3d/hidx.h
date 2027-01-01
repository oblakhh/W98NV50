/* SPDX-License-Identifier: MIT */
/*
 * hidx.h - a hash index over a table of slots keyed by (owner, key), for
 * the DrawPrimitives2 surface handle table (context.c: owner = the
 * DirectDraw local, key = the handle). Header only and free of Windows
 * types, so hal32/tests/test_hidx.c checks it on Linux.
 *
 * The index holds slot numbers only: one chain per bucket through next[],
 * HIDX_END ends a chain. The table stays the caller's, and so does the
 * match: a lookup walks the chain of the key's bucket and compares the
 * caller's own entries,
 *
 *     for (i = hidx_first(x, owner, key); i != HIDX_END; i = hidx_next(x, i))
 *         if (table[i] is (owner, key)) break;
 *
 * so a slot that is in no chain is found by no lookup, and one that is in
 * the wrong chain is never taken for another key. A slot is linked
 * (hidx_insert) when the caller gives it a key and unlinked
 * (hidx_remove, with the same key) before the key changes or goes.
 */
#ifndef NV50HAL_HIDX_H
#define NV50HAL_HIDX_H

#include "nv50core/types.h"

#define HIDX_SLOTS   32768u             /* the largest table's size (context.c MAX_HANDLES), at most 65535 */
#define HIDX_BUCKETS 16384u             /* a power of two */
#define HIDX_END     0xFFFFu

struct hidx {
    u16 head[HIDX_BUCKETS];             /* first slot + 1 of each chain, 0: empty (zeroed memory is an empty index) */
    u16 next[HIDX_SLOTS];               /* next slot + 1 in the chain, 0: the last */
};

static __inline u32 hidx_bucket(u32 owner, u32 key)
{
    /* handles are small numbers counted up per owner; owners are
     * pointers 4-byte aligned or more */
    u32 h = key * 0x9E3779B1u ^ (owner >> 2) * 0x85EBCA77u;
    h ^= h >> 15;
    return h & (HIDX_BUCKETS - 1);
}

static __inline u32 hidx_first(const struct hidx *x, u32 owner, u32 key)
{
    u32 h = x->head[hidx_bucket(owner, key)];
    return h ? h - 1u : HIDX_END;
}

static __inline u32 hidx_next(const struct hidx *x, u32 slot)
{
    u32 n = x->next[slot];
    return n ? n - 1u : HIDX_END;
}

/* slot gets (owner, key): at the head of its chain */
static __inline void hidx_insert(struct hidx *x, u32 slot, u32 owner, u32 key)
{
    u32 b = hidx_bucket(owner, key);
    x->next[slot] = x->head[b];
    x->head[b] = (u16)(slot + 1u);
}

/* slot loses (owner, key), the key it was inserted with; 0: it was not in
 * that chain (nothing changed) */
static __inline int hidx_remove(struct hidx *x, u32 slot, u32 owner, u32 key)
{
    u16 *link = &x->head[hidx_bucket(owner, key)];
    while (*link) {
        if ((u32)*link - 1u == slot) {
            *link = x->next[slot];
            x->next[slot] = 0;
            return 1;
        }
        link = &x->next[*link - 1u];
    }
    return 0;
}

#endif
