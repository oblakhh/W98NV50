/* SPDX-License-Identifier: MIT */
/*
 * dither.h - what the blend form of the dither (dither.c, the key's
 * `dblend`) takes from the card: how a 16-bit target stores the sum the
 * blend makes. This is the one place for it. dither.c emits it and the
 * tests' reference reads it; `d3dtest dither` measures it ("blend:").
 *
 * The rule as measured on a GTS 250, red and green (docs/hw/3d.md "ROP:
 * writing colour"):
 *
 *     S   = round(255 floor(4096 c) / 4096)     the source, c in 0..1
 *     D   = the stored level with its top bits repeated, 8 bits
 *     sum = round(S f + D g)                    f, g: the factors
 *     q   = sum >> (8 - bits)
 *
 * The program makes the sum's first part itself (f is 1), so what it
 * writes is rounded to 8 bits before the background comes to it.
 */
#ifndef NV50_SH_DITHER_H
#define NV50_SH_DITHER_H

/* the alpha, in 1/255, from which a layer carries the whole dither. Below
 * it the dither fades with the layer, so that alpha 0 changes nothing */
#define DBLEND_WHOLE  8.0f
/* the steps of the source the card keeps, before it rounds to 8 bits */
#define DBLEND_SRC    4096.0f
/* what the card's rounding adds to the source and to the sum, in 1/255 */
#define DBLEND_ROUND  0.5f
/* and what keeps the sum off a tie, which the card cuts down */
#define DBLEND_TIE    0.02f
/* the card cuts at every s = 2^(8 - bits), a level is 255 / n with n =
 * 2^bits - 1: the part of a value by which the two differ (8.23 to 8 on
 * 5 bits). 0 would be a card that stores the nearest level */
#define DBLEND_CUT(s, n) (1.0f - (s) * (n) / 255.0f)

#endif
