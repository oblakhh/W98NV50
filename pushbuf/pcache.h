/* SPDX-License-Identifier: MIT */
/*
 * pcache.h - the bookkeeping of a program cache (get_prog in
 * hal32/d3d/draw.c and gl/draw.c): which place of the program table is
 * free, which was used longest ago, where in its stage's code segment each
 * program's code is, and a hash index over the places. Header only,
 * pushbuf/tests/test_pcache.c checks it.
 *
 * The programs themselves are the caller's, in a table of PCACHE_PLACES
 * entries with the same numbers. A lookup walks the chain of the hash and
 * compares the caller's own entries:
 *
 *     for (i = pcache_first(x, hash); i != PCACHE_END; i = pcache_next(x, i))
 *         if (table[i] is the program) { pcache_use(x, i); break; }
 *
 * A segment is handed out in units of PCACHE_UNIT bytes, first fit. When
 * pcache_place finds no place or no room, the caller takes programs away
 * with pcache_drop, pcache_oldest first, after the GPU is done with them.
 */
#ifndef NV50_PCACHE_H
#define NV50_PCACHE_H

#include "nv50core/types.h"

#define PCACHE_PLACES  512u
#define PCACHE_BUCKETS 256u             /* a power of two */
#define PCACHE_UNIT    256u             /* bytes: programs start at multiples of it */
#define PCACHE_UNITS   4096u            /* of the largest segment (g3d.h G3D_VP_SIZE) */
#define PCACHE_END     0xFFFFFFFFu

/* zeroed memory is an empty cache */
struct pcache {
    u32 count;                          /* places in use */
    u32 clock;                          /* counts the uses */
    u16 head[PCACHE_BUCKETS];           /* first place + 1 of each chain, 0: empty */
    struct pcache_place {
        u32 hash, last;                 /* last: the clock at the last use */
        u16 next;                       /* next place + 1 in the chain, 0: the last */
        u16 unit, units;                /* its code in the segment, units 0: a free place */
        u16 stage;
    } p[PCACHE_PLACES];
    u32 map[2][PCACHE_UNITS / 32u];     /* the units taken, per stage */
};

static __inline u32 pcache_bucket(u32 hash)
{
    return (hash ^ hash >> 8 ^ hash >> 16 ^ hash >> 24) & (PCACHE_BUCKETS - 1u);
}

static __inline u32 pcache_first(const struct pcache *x, u32 hash)
{
    return (u32)x->head[pcache_bucket(hash)] - 1u;
}

static __inline u32 pcache_next(const struct pcache *x, u32 i)
{
    return (u32)x->p[i].next - 1u;
}

static __inline void pcache_use(struct pcache *x, u32 i)
{
    x->p[i].last = ++x->clock;
}

static __inline u32 pcache_offset(const struct pcache *x, u32 i)
{
    return x->p[i].unit * PCACHE_UNIT;
}

static __inline void pcache_mark(struct pcache *x, u32 i, int taken)
{
    u32 u, *map = x->map[x->p[i].stage];
    for (u = x->p[i].unit; u < (u32)x->p[i].unit + x->p[i].units; u++)
        if (taken) map[u / 32u] |= 1u << (u & 31u);
        else map[u / 32u] &= ~(1u << (u & 31u));
}

/* a place for a program of `bytes` in the first `limit` bytes of its
 * stage's segment, linked under its hash and just used; PCACHE_END: no
 * free place, or no gap that large (nothing changed) */
static __inline u32 pcache_place(struct pcache *x, u32 stage, u32 hash, u32 bytes, u32 limit)
{
    u32 need = (bytes + PCACHE_UNIT - 1u) / PCACHE_UNIT, end = limit / PCACHE_UNIT, u, run = 0, i, b;
    const u32 *map = x->map[stage];
    if (!need || x->count == PCACHE_PLACES) return PCACHE_END;
    if (end > PCACHE_UNITS) end = PCACHE_UNITS;
    for (u = 0; u < end && run < need; u++)
        run = map[u / 32u] & 1u << (u & 31u) ? 0 : run + 1u;
    if (run < need) return PCACHE_END;
    for (i = 0; x->p[i].units; i++) ;
    x->p[i].hash = hash;
    x->p[i].stage = (u16)stage;
    x->p[i].unit = (u16)(u - need);
    x->p[i].units = (u16)need;
    pcache_mark(x, i, 1);
    b = pcache_bucket(hash);
    x->p[i].next = x->head[b];
    x->head[b] = (u16)(i + 1u);
    x->count++;
    pcache_use(x, i);
    return i;
}

/* the place used longest ago; PCACHE_END: the cache is empty. The clock
 * may wrap: the distance to it counts */
static __inline u32 pcache_oldest(const struct pcache *x)
{
    u32 i, age, best = PCACHE_END, most = 0;
    for (i = 0; i < PCACHE_PLACES; i++) {
        if (!x->p[i].units) continue;
        age = x->clock - x->p[i].last;
        if (best == PCACHE_END || age > most) { best = i; most = age; }
    }
    return best;
}

/* the program at place i goes */
static __inline void pcache_drop(struct pcache *x, u32 i)
{
    u16 *link = &x->head[pcache_bucket(x->p[i].hash)];
    if (!x->p[i].units) return;
    while (*link && *link != i + 1u) link = &x->p[*link - 1u].next;
    if (*link) *link = x->p[i].next;
    pcache_mark(x, i, 0);
    x->p[i].units = 0;
    x->p[i].next = 0;
    x->count--;
}

#endif
