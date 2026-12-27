/* SPDX-License-Identifier: MIT */
/*
 * paltab.h - the HAL's palettes for P8 textures (hal32/design.md 18,
 * "Paletted textures"; docs/history/plans/paletted.md 3.2). Header only, free of
 * Windows types: hal32/tests/test_pal.c checks it on the host.
 *
 * A palette is keyed by two words, the DirectDraw local and the palette's
 * handle, as the surface handles are (d3d/hidx.h): two DirectDraw objects
 * number their palettes alike. An entry keeps the 256 entries as the
 * runtime gave them (PALETTEENTRY as a DWORD: peRed in the low byte,
 * peFlags in the high one) and a generation that every change increments
 * and that is never 0. A texture's record keeps the generation its copy
 * was made with, so it sees a change once, at the next draw that samples
 * it. The copy's G3D_TF_BGRA8 words (pushbuf/g3d_pal.h) are made when
 * asked for and kept for the palettes asked last (paltab_words). Grand
 * Theft Auto III has a palette for each texture, over 512 in its city, so
 * the lookup goes through a hash index (hidx.h).
 */
#ifndef NV50HAL_PALTAB_H
#define NV50HAL_PALTAB_H

#include "nv50core/types.h"
#include "g3d_pal.h"
#include "g3d_tex.h"
#include "hidx.h"

#ifndef PALTAB_N
#define PALTAB_N 4096                   /* palettes for all DirectDraw objects together (4 MB), at most HIDX_SLOTS */
#endif
#define PALTAB_WORDS 64u                /* palettes whose words are kept, a power of two (64 KB) */

/* D3DDP2OP_UPDATEPALETTE's payload: one D3DHAL_DP2UPDATEPALETTE (a DWORD
 * handle, WORD start, WORD count), then count entries of a DWORD, however
 * many the command's wStateCount says (the DDK, as vmhal9x's
 * mesa3d_draw6.c quotes it; the runtimes send a count of 1,
 * docs/ddi/runtime.md 6). Where the payload starting at p ends, or NULL
 * when it would pass end. */
#define PALTAB_UPDATE_HDR 8u
static __inline const u8 *paltab_update_end(const u8 *p, const u8 *end)
{
    u32 n;
    if (end - p < (long)PALTAB_UPDATE_HDR) return 0;
    n = (u32)p[6] | (u32)p[7] << 8;
    if ((u32)(end - p) - PALTAB_UPDATE_HDR < n * 4u) return 0;
    return p + PALTAB_UPDATE_HDR + n * 4u;
}

struct paltab_entry {
    u32 a, b;                           /* the key: DirectDraw local, palette handle; a == 0: free */
    u32 owner;                          /* the process instance that made it (the census's key) */
    u32 gen;                            /* changes with every change of the entries or their alpha, never 0 */
    u32 alpha;                          /* the palette has alpha (DDRAWIPAL_ALPHA): peFlags is it */
    u32 raw[256];                       /* PALETTEENTRYs as given */
};

struct paltab {
    struct paltab_entry e[PALTAB_N];
    u32 used;                           /* entries 0 .. used - 1 may be in use */
    u32 gen;                            /* the last generation handed out */
    u32 full;                           /* lookups that found no free entry */
    u32 low;                            /* no entry below it is free */
    struct hidx idx;                    /* (a, b) -> entry */
    u32 wgen[PALTAB_WORDS];             /* the generation words[] slot was made from, 0: none */
    u32 words[PALTAB_WORDS][256];
};

static __inline u32 paltab_next_gen(struct paltab *t)
{
    if (!++t->gen) t->gen = 1;
    return t->gen;
}

/* the entry of (a, b), or -1 */
static __inline int paltab_find(const struct paltab *t, u32 a, u32 b)
{
    u32 i;
    if (!a) return -1;
    for (i = hidx_first(&t->idx, a, b); i != HIDX_END; i = hidx_next(&t->idx, i))
        if (t->e[i].a == a && t->e[i].b == b) return (int)i;
    return -1;
}

/* entry i's 256 texels of the copy, G3D_TF_BGRA8: valid until the next
 * call for another palette */
static __inline const u32 *paltab_words(struct paltab *t, int i)
{
    struct paltab_entry *e = &t->e[i];
    u32 s = (u32)i & (PALTAB_WORDS - 1);
    if (t->wgen[s] != e->gen) {
        g3d_pal_table_dd(t->words[s], 0, (const u8 *)e->raw, 256, (int)e->alpha);
        t->wgen[s] = e->gen;
    }
    return t->words[s];
}

/* the entry of (a, b), made if it is not there (opaque white entries, as a
 * palette never written) for process instance owner, or -1 when the table
 * is full */
static __inline int paltab_get(struct paltab *t, u32 a, u32 b, u32 owner)
{
    int i = paltab_find(t, a, b);
    u32 k;
    if (i >= 0 || !a) return i;
    for (k = t->low; k < t->used && t->e[k].a; k++)
        ;
    t->low = k;
    if (k == PALTAB_N) {
        t->full++;
        return -1;
    }
    if (k == t->used) t->used++;
    t->e[k].a = a;
    t->e[k].b = b;
    t->e[k].owner = owner;
    t->e[k].alpha = 0;
    for (i = 0; i < 256; i++) t->e[k].raw[i] = 0xFFFFFFFFu;
    hidx_insert(&t->idx, k, a, b);
    t->e[k].gen = paltab_next_gen(t);
    return (int)k;
}

/* entries start .. start + n - 1 of entry i from PALETTEENTRYs; those past
 * 255 are dropped. A change of nothing keeps the generation. */
static __inline void paltab_update(struct paltab *t, int i, u32 start, const u32 *pe, u32 n)
{
    struct paltab_entry *e;
    u32 k, changed = 0;
    if (i < 0 || (u32)i >= t->used || start >= 256) return;
    e = &t->e[i];
    if (n > 256 - start) n = 256 - start;
    for (k = 0; k < n; k++)
        if (e->raw[start + k] != pe[k]) {
            e->raw[start + k] = pe[k];
            changed = 1;
        }
    if (!changed) return;
    e->gen = paltab_next_gen(t);
}

/* the palette has alpha or not (DDRAWIPAL_ALPHA) */
static __inline void paltab_set_alpha(struct paltab *t, int i, u32 alpha)
{
    struct paltab_entry *e;
    if (i < 0 || (u32)i >= t->used) return;
    e = &t->e[i];
    alpha = alpha != 0;
    if (e->alpha == alpha) return;
    e->alpha = alpha;
    e->gen = paltab_next_gen(t);
}

/* entry i goes */
static __inline void paltab_free(struct paltab *t, int i)
{
    if (i < 0 || (u32)i >= t->used || !t->e[i].a) return;
    hidx_remove(&t->idx, (u32)i, t->e[i].a, t->e[i].b);
    if ((u32)i < t->low) t->low = (u32)i;
    t->e[i].a = t->e[i].b = 0;
    t->e[i].gen = 0;
    while (t->used && !t->e[t->used - 1].a) t->used--;
}

/* every entry of DirectDraw local a (DestroyDDLocal), or, with a == 0, of
 * process instance owner (a process gone without DestroyDDLocal) goes */
static __inline u32 paltab_free_local(struct paltab *t, u32 a, u32 owner)
{
    u32 i, n = 0;
    for (i = 0; i < t->used; i++)
        if (t->e[i].a && (a ? t->e[i].a == a : t->e[i].owner == owner)) {
            paltab_free(t, (int)i);
            n++;
        }
    return n;
}

#endif /* NV50HAL_PALTAB_H */
