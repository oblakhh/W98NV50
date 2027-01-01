/* SPDX-License-Identifier: MIT */
/*
 * test_dblend.c - hal32/d3d/dblend.h: which blend states get the dither
 * carried through the blend, and the source factor sent with it. Every
 * other state keeps its own factor and the plain dither.
 */
#include <stdio.h>
#include "d3d/dblend.h"

int main(void)
{
    u32 dither, blend, op, src, dst, fails = 0, n = 0;
    for (dither = 0; dither <= FFPS_DITHER_444; dither++)
        for (blend = 0; blend < 2; blend++)
            for (op = 0; op <= 5; op++)
                for (src = 0; src <= 13; src++)
                    for (dst = 0; dst <= 13; dst++) {
                        u32 form = dblend_form(dither, blend, op, src, dst), sent = dblend_src(form, src);
                        int want = dither && blend && op <= 1 && src == 5 && dst == 6;
                        n += want;
                        if (form != (want ? FFPS_DBLEND_SRCALPHA : FFPS_DBLEND_NONE) || sent != (want ? 2u : src)) {
                            printf("FAIL dither %u blend %u op %u factors %u %u: form %u, sent %u\n", dither, blend, op, src, dst,
                                   form, sent);
                            fails++;
                        }
                    }
    if (n != 6) { printf("FAIL %u states with the form, expected 6\n", n); fails++; }
    if (!fails) printf("test_dblend: ok\n");
    return fails != 0;
}
