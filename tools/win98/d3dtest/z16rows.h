/* SPDX-License-Identifier: MIT */
/*
 * z16rows.h - the rows of d3dtest legacy's 16-bit Z scenes
 * (hal32/design.md 14), shared with hal32/tests/test_z16rows.c, which
 * models the HAL's scaled 24-bit buffer (g = 4, lean 1/8 of a step) on
 * them. It must draw every row as `shown` says.
 *
 * Depths are in quarter steps q = 2^-18. The 24-bit buffer's quarter
 * step is 1/262140, so the two drift apart by 4 z quarter steps over
 * the range: they meet where 4 z is close to a whole number, and the
 * rows sit there (z near 0.25, 0.5, 0.75 and 1). Every expectation keeps
 * 0.05 q from an edge of the buffer's grid and of the grid of 2^-18.
 *
 * No Windows types: D3DCMPFUNC values as numbers.
 */
#ifndef D3DTEST_Z16ROWS_H
#define D3DTEST_Z16ROWS_H

#define Z16_Q        262144.0           /* quarter steps in 1.0 */
#define Z16_LESS     2u
#define Z16_EQUAL    3u
#define Z16_LESSEQ   4u
#define Z16_GREATEREQ 7u

/* a first pass that writes (painted red, LESSEQUAL) at q1, then a second
 * one at q2 with ZWRITEENABLE off, under func: one that modulates
 * (ZERO x SRCCOLOR: half red where it passes) or one that paints green */
typedef struct {
    double q1, q2;
    unsigned func, modulate, shown;
} Z16ROW;

#define Z16_EDGE_BASE 65600.0           /* the edge rows' q1 and q2 are added to it: z = 0.2502 */
#define Z16_EDGE_ROWS 14
static const Z16ROW z16_edge[Z16_EDGE_ROWS] = {
    /* lscene_twopass_edge */
    { 0.45, 0.55, Z16_LESSEQ, 1, 1 },   /* either side of an edge, modulating: the lean covers it */
    { 0.45, 1.65, Z16_LESSEQ, 1, 0 },   /* 1.2 q behind */
    { 0.55, 0.45, Z16_GREATEREQ, 1, 1 },
    { 0.10, 0.10, Z16_LESS, 1, 0 },     /* over itself */
    { 0.45, 0.55, Z16_LESSEQ, 0, 0 },   /* painting across the edge: no lean */
    { 0.10, 0.10, Z16_LESSEQ, 0, 1 },
    { 0.40, 3.32, Z16_LESSEQ, 0, 0 },   /* 0.73 of a step behind: Half-Life's gate in its wall */
    /* lscene_zsteps */
    { 0.10, 4.10, Z16_LESSEQ, 1, 0 },   /* modulating, a whole step behind */
    { 0.10, 0.10, Z16_EQUAL, 0, 1 },
    { 0.45, 0.55, Z16_EQUAL, 0, 0 },    /* EQUAL has no tolerance across an edge */
    { 0.20, 0.40, Z16_EQUAL, 1, 1 },    /* within one quarter step */
    { 0.05, 0.95, Z16_LESSEQ, 1, 1 },   /* 0.9 q behind, modulating */
    { 0.95, 0.05, Z16_GREATEREQ, 1, 1 },
    { 0.30, -0.70, Z16_LESS, 0, 1 },    /* one q in front */
};

/* the far plane: the buffer cleared to 1.0 (IDirect3DDevice3's Clear2,
 * IDirect3DDevice2 a quad 0.1 q in front of it with ZFUNC ALWAYS, which
 * the buffer stores as 1.0), then a painting pass at q2. No draw lies at
 * 1.0 itself: while clipping is on, the runtime passes no XYZRHW draw at
 * z 1.0 to the driver (hal32/design.md 14, "Depths outside [0, 1] and the
 * far plane"). scene_farplane draws at 1.0 with it off */
#define Z16_FAR_ROWS 7
static const Z16ROW z16_far[Z16_FAR_ROWS] = {
    { Z16_Q, Z16_Q - 0.3, Z16_EQUAL, 0, 1 },
    { Z16_Q, Z16_Q - 0.3, Z16_LESSEQ, 0, 1 },
    { Z16_Q, Z16_Q - 0.3, Z16_LESS, 0, 0 },
    { Z16_Q, Z16_Q - 0.7, Z16_LESS, 0, 1 },
    { Z16_Q, Z16_Q - 0.7, Z16_EQUAL, 0, 0 },
    { Z16_Q, Z16_Q - 1.3, Z16_LESS, 0, 1 },
    { Z16_Q, Z16_Q - 1.3, Z16_EQUAL, 0, 0 },
};
#define Z16_FAR_BASE (Z16_Q - 0.1)      /* IDirect3DDevice2's stand-in for the clear */

/* ZBIAS: a base painted at q (red), a blocker m4 quarter steps nearer
 * (blue, LESSEQUAL, writes), a painting decal with ZBIAS n at q under
 * LESSEQUAL: green (shown) when the blocker lies less than n steps in
 * front, blue when more */
typedef struct {
    unsigned n, m4, shown;
} Z16BIAS;
#define Z16_BIAS_Z 2
static const double z16_bias_q[Z16_BIAS_Z] = { 131072.0 + 64.0, 196608.0 + 64.0 };
#define Z16_BIAS_COLS 4
static const Z16BIAS z16_bias[Z16_BIAS_COLS] = { { 1, 3, 1 }, { 1, 5, 0 }, { 2, 7, 1 }, { 2, 9, 0 } };

/* the Z lock: v written through a Lock, then painting draws at v / 65535
 * under EQUAL (shown) and LESS (hidden); and draws at (v + f) / 65535
 * read back through a Lock as `read`. The values lie off the grid of
 * 2^-18 */
#define Z16_LOCK_COLS 6
static const unsigned z16_lock_v[Z16_LOCK_COLS] = { 1000, 19661, 30000, 40000, 50000, 65000 };
static const double z16_lock_f[Z16_LOCK_COLS] = { 0.0, 0.3, 0.0, 0.7, 0.3, 0.0 };
static const unsigned z16_lock_read[Z16_LOCK_COLS] = { 1000, 19661, 30000, 40001, 50000, 65000 };

/* DDBLT_DEPTHFILL: the depths filled and drawn at under EQUAL (shown) and
 * LESS (hidden). 0x4CCD lies off the grid of 2^-18 */
#define Z16_FILLS 3
static const unsigned z16_fill_v[Z16_FILLS] = { 0xFFFF, 0x4CCD, 0 };

/* where the draws over a fill lie: v / 65535, and 0.3 q in front of 1.0
 * for 0xFFFF (no draw at 1.0, as above) */
static double z16_fill_z(unsigned v)
{
    return v == 0xFFFF ? (Z16_Q - 0.3) / Z16_Q : (double)v / 65535.0;
}

#endif
