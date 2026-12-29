/* SPDX-License-Identifier: MIT */
/*
 * volume.h - the arithmetic of volume textures (hal32/design.md 18,
 * "Volume textures"): the box a Lock asks for and VOLUMEBLT's boxes.
 * Portable, host-tested (hal32/tests/test_volume.c).
 */
#ifndef HAL32_D3D_VOLUME_H
#define HAL32_D3D_VOLUME_H

#include "nv50core/types.h"

/* a level's size in texels; its blocks: their side (DXT: 4, else 1) and
 * bytes, and the bytes of a row of blocks and of a slice */
struct vol_level {
    u32 w, h, d;
    u32 side, bpb, pitch, slice;
};

/* The offset of a locked box's first texel. The runtime packs the box
 * into the rectangle of DDHAL_LOCKDATA: left and right in the low 16
 * bits, front and back in the high ones. ~0: the box is not in the
 * level. */
static __inline u32 vol_lock_offset(const struct vol_level *v, u32 left, u32 top, u32 right, u32 bottom)
{
    u32 x0 = left & 0xffffu, z0 = left >> 16, x1 = right & 0xffffu, z1 = right >> 16;
    if (x0 >= x1 || top >= bottom || z0 >= z1 || x1 > v->w || bottom > v->h || z1 > v->d) return ~0u;
    return z0 * v->slice + top / v->side * v->pitch + x0 / v->side * v->bpb;
}

/* A copy between two volumes: the source box, the destination's corner. */
struct vol_copy {
    u32 x0, y0, z0, x1, y1, z1;     /* source, ends not included */
    u32 x, y, z;                    /* destination */
};

/* The part of c inside both levels: its size in w, h, d. 0: nothing. */
static __inline int vol_clip(const struct vol_copy *c, const struct vol_level *s, const struct vol_level *t, u32 *w,
                             u32 *h, u32 *d)
{
    u32 x1 = c->x1 < s->w ? c->x1 : s->w, y1 = c->y1 < s->h ? c->y1 : s->h, z1 = c->z1 < s->d ? c->z1 : s->d;
    if (c->x0 >= x1 || c->y0 >= y1 || c->z0 >= z1 || c->x >= t->w || c->y >= t->h || c->z >= t->d) return 0;
    *w = x1 - c->x0 < t->w - c->x ? x1 - c->x0 : t->w - c->x;
    *h = y1 - c->y0 < t->h - c->y ? y1 - c->y0 : t->h - c->y;
    *d = z1 - c->z0 < t->d - c->z ? z1 - c->z0 : t->d - c->z;
    return 1;
}

/* the same copy in the next mip level: starts rounded down, ends up */
static __inline void vol_next(struct vol_copy *c)
{
    c->x0 /= 2; c->y0 /= 2; c->z0 /= 2;
    c->x1 = (c->x1 + 1) / 2; c->y1 = (c->y1 + 1) / 2; c->z1 = (c->z1 + 1) / 2;
    c->x /= 2; c->y /= 2; c->z /= 2;
}

#endif
