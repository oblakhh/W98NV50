/* SPDX-License-Identifier: MIT */
/*
 * g3d_pal.c - see g3d_pal.h. Tested by pushbuf/tests/test_g3d_pal.c.
 */
#include "g3d_pal.h"
#include "g3d_tex.h"

u32 g3d_pal_word(u32 tf, u32 r, u32 g, u32 b, u32 a)
{
    r &= 0xffu;
    g &= 0xffu;
    b &= 0xffu;
    a &= 0xffu;
    if (tf == G3D_TF_RGBA8) return r | g << 8 | b << 16 | a << 24;
    return b | g << 8 | r << 16 | a << 24;
}

void g3d_pal_table(u32 *table, u32 tf, const u8 *rgba, u32 width)
{
    u32 i, m = width ? width - 1u : 0u;
    for (i = 0; i < G3D_PAL_N; i++) {
        const u8 *p = rgba + (i & m) * 4u;
        table[i] = g3d_pal_word(tf, p[0], p[1], p[2], p[3]);
    }
}

void g3d_pal_table_dd(u32 *table, u32 start, const u8 *pe, u32 n, int alpha)
{
    u32 i;
    for (i = 0; i < n && start + i < G3D_PAL_N; i++, pe += 4)
        table[start + i] = g3d_pal_word(G3D_TF_BGRA8, pe[0], pe[1], pe[2], alpha ? pe[3] : 0xffu);
}

void g3d_pal_row(u32 *dst, const u8 *idx, u32 n, const u32 *table)
{
    u32 i;
    /* four at a time: the loop the games' 256-texel rows spend their time in */
    for (i = 0; i + 4 <= n; i += 4) {
        dst[i] = table[idx[i]];
        dst[i + 1] = table[idx[i + 1]];
        dst[i + 2] = table[idx[i + 2]];
        dst[i + 3] = table[idx[i + 3]];
    }
    for (; i < n; i++) dst[i] = table[idx[i]];
}
