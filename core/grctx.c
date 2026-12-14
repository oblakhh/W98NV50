/* SPDX-License-Identifier: MIT */
/*
 * grctx.c - what the core makes of the context program generator's
 * products (grctx.h): the image's non-zero words, the chipsets the
 * generator knows, the bits of 0x1540 it reads, the unit masks confirmed on
 * a card and what the core refuses (docs/hw/ctxprog.md "The generator in
 * the core"). Ours, no nouveau code. No hardware access.
 */
#include "grctx.h"

u32 nv50_grctx_vals(const u32 *image, u32 size, struct nv50_grctx_val *out, u32 max)
{
    u32 i, n = 0;
    for (i = 0; i < size / 4u; i++) {
        if (!image[i]) continue;
        if (out && n < max) {
            out[n].off = i * 4u;
            out[n].val = image[i];
        }
        n++;
    }
    return n;
}

/* nouveau nvkm/engine/device/base.c: the chipsets whose .gr is nv50_gr_new,
 * g84_gr_new, gt200_gr_new, gt215_gr_new, mcp79_gr_new or mcp89_gr_new,
 * all of them built on ctxnv50.c (engine/gr/nv50.c nv50_gr_init) */
nv_bool nv50_grctx_known(u32 chipset)
{
    switch (chipset) {
    case 0x50: case 0x84: case 0x86: case 0x92: case 0x94: case 0x96: case 0x98:
    case 0xa0: case 0xa3: case 0xa5: case 0xa8: case 0xaa: case 0xac: case 0xaf:
        return NV_TRUE;
    default:
        return NV_FALSE;
    }
}

/* ctxnv50.c reads TP i from bit i (i < 10), the "ROP group" i from bit
 * 16 + i (i < 8) and MP j from bit 24 + j (j < 2 below 0xa0, j < 4 from
 * 0xa0 on): nv50_gr_construct_mmio, _xfer1 and _xfer2. The cross-check
 * measures it per chipset (tools/gen/ctxprog/crosscheck.c). */
u32 nv50_grctx_units_mask(u32 chipset)
{
    return chipset < 0xa0 ? 0x03ff03ffu : 0x0fff03ffu;
}

/* The masks the driver ran its generated program on, each on the card that
 * reads it (docs/hw/ctxprog.md "Confirmed masks"). A new one joins after a
 * run on a card. */
static const struct {
    u32 chipset, units;
    const char *card;
} confirmed[] = {
    { 0x92, 0x030f00ffu, "the GeForce GTS 250" },
    { 0x92, 0x030f007fu, "the GeForce 8800 GT" },
};

const char *nv50_grctx_confirmed(u32 chipset, u32 units)
{
    u32 i;
    for (i = 0; i < (u32)(sizeof confirmed / sizeof confirmed[0]); i++)
        if (confirmed[i].chipset == chipset && !((units ^ confirmed[i].units) & nv50_grctx_units_mask(chipset)))
            return confirmed[i].card;
    return 0;
}

const char *nv50_grctx_refuse(u32 units, u32 len, u32 size)
{
    if (!(units & 0x3ffu)) return "no TPC (0x1540 bits 9:0)";
    if (!(units & 0x00ff0000u)) return "no memory partition (0x1540 bits 23:16)";
    if (!len) return "an empty program";
    if (len > NV50_GRCTX_PROG_MAX) return "a program longer than the code RAM's 512 words";
    if (size < NV50_GRCTX_SIZE_MIN || size > NV50_GRCTX_SIZE_MAX || (size & 0xffu))
        return "an implausible context size";
    return 0;
}
