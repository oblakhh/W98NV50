/* SPDX-License-Identifier: MIT */
/*
 * nv50_modes.h - the documented hardware behaviours of the NV50 simulator
 * (shader/backend/nv50/design.md section 5) as test modes, and the search
 * that explains a simulator/interpreter mismatch by the smallest set of
 * them. Shared by test_nv50.c and test_ff_nv50.c (Linux test code only).
 *
 * Mode 0 is the HAL configuration: ISA_FLAGS.MUL_ZERO_WINS set, G92
 * saturate (keeps NaN), hardware SFU approximation, mad product
 * truncation, hardware min/max zero-sign rule. Each flag switches one
 * behaviour to the interpreter's:
 */
#ifndef NV50_TEST_MODES_H
#define NV50_TEST_MODES_H

#include "backend/nv50/sim/sim.h"

#define NV50_MODE_IEEE   1    /* IEEE multiply instead of MUL_ZERO_WINS (0 * inf/NaN) */
#define NV50_MODE_FNZ    2    /* NaN-flushing saturate (GT200; G92 keeps NaN) */
#define NV50_MODE_LIBM   4    /* correctly rounded SFU results */
#define NV50_MODE_RANGE  8    /* ps 1.x range clamp's NaN rule (handled by the caller: IR rewrite) */
#define NV50_MODE_MADRN 16    /* mad product rounded to nearest (hardware truncates) */
#define NV50_MODE_ZSIGN 32    /* min/max of two zeros return the first operand (glibc) */
#define NV50_MODE_ALL   63

static __inline void nv50_modes_sim(struct nv50_sim *s, int mode)
{
    s->zero_wins = (mode & NV50_MODE_IEEE) == 0;
    s->sat_fnz = (mode & NV50_MODE_FNZ) != 0;
    s->sfu_libm = (mode & NV50_MODE_LIBM) != 0;
    s->mad_rn = (mode & NV50_MODE_MADRN) != 0;
    s->minmax_libm = (mode & NV50_MODE_ZSIGN) != 0;
}

static __inline void nv50_modes_io(struct nv50_sim_io *s, int mode)
{
    s->zero_wins = (mode & NV50_MODE_IEEE) == 0;
    s->sat_fnz = (mode & NV50_MODE_FNZ) != 0;
    s->sfu_libm = (mode & NV50_MODE_LIBM) != 0;
    s->mad_rn = (mode & NV50_MODE_MADRN) != 0;
    s->minmax_libm = (mode & NV50_MODE_ZSIGN) != 0;
}

static __inline int nv50_mode_bits(int mode)
{
    int n = 0;
    for (; mode; mode >>= 1) n += mode & 1;
    return n;
}

/*
 * try(ctx, mode) runs the comparison in that mode and returns 0 on a
 * match. Returns 0 if the HAL configuration (mode 0) matches, otherwise
 * the smallest set of flags within allowed that makes it match (fewest
 * flags first, then lowest value), or -1 if none does.
 */
static __inline int nv50_explain(int (*try_mode)(void *ctx, int mode), void *ctx, int allowed)
{
    int n, f;
    if (try_mode(ctx, 0) == 0) return 0;
    for (n = 1; n <= 6; n++)
        for (f = 1; f <= NV50_MODE_ALL; f++)
            if (nv50_mode_bits(f) == n && !(f & ~allowed) && try_mode(ctx, f) == 0) return f;
    return -1;
}

#endif /* NV50_TEST_MODES_H */
