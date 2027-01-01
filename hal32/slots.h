/* SPDX-License-Identifier: MIT */
/*
 * slots.h - which part of a large table is in use: the surface records
 * (surface.c), the texture records (d3d/texture.c) and the surface handles
 * (d3d/context.c). Header only and free of Windows types, so that
 * hal32/tests/test_slots.c checks it on Linux.
 *
 * A new entry takes the lowest free slot, so the slots in use stay
 * together at the table's start. A walk over the table ends at `top`, and
 * the pages behind it, which Windows gives memory only when they are
 * touched, cost nothing. Zeroed memory is an empty table. The table stays
 * the caller's, and so does the word that says whether slot i is in use:
 *
 *     for (i = s.low; i < s.top && used(i); i++) ;       the slot for a new entry,
 *     s.low = i;                                         or the table's size: full
 *     slots_took(&s, i);                                 once it is in use
 *
 *     slots_freed(&s, i);                                once it is not
 *     while (s.top && !used(s.top - 1)) s.top--;
 */
#ifndef NV50HAL_SLOTS_H
#define NV50HAL_SLOTS_H

#include "nv50core/types.h"

struct slots {
    u32 low;                            /* no slot below it is free */
    u32 top;                            /* every slot in use is below it */
};

static __inline void slots_took(struct slots *s, u32 i)
{
    if (i == s->low) s->low = i + 1u;
    if (i >= s->top) s->top = i + 1u;
}

static __inline void slots_freed(struct slots *s, u32 i)
{
    if (i < s->low) s->low = i;
}

#endif
