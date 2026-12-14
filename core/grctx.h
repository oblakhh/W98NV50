/* SPDX-License-Identifier: MIT */
/*
 * grctx.h - the PGRAPH context program generator (grctx_nv50.c, the port of
 * nouveau's ctxnv50.c) and what the core makes of its products (grctx.c).
 *
 * The generator touches no hardware: its inputs are parameters and its two
 * products go into the caller's buffers, as nouveau's two calls make them
 * (docs/hw/ctxprog.md "The generator in the core"):
 *   nv50_grctx_init  the program, at most NV50_GRCTX_PROG_MAX words, and
 *                    the context's size in bytes (nouveau: at nv50_gr_init)
 *   nv50_grctx_fill  the context's default values into a zeroed image of
 *                    that size (nouveau: into each channel's context)
 * core/gr.c runs both on the live chipset and 0x1540 and keeps the
 * program and the image's non-zero words (nv50_grctx_vals).
 */
#ifndef NV50CORE_GRCTX_H
#define NV50CORE_GRCTX_H

#include "nv50core/types.h"

/* PGRAPH's ctxprog code RAM in words: nv50_grctx_init kmalloc(512 * 4),
 * .ctxprog_max = 512 (ctxnv50.c "a small [512 insns] area") */
#define NV50_GRCTX_PROG_MAX     512u

/* device->fb->ram->type: nouveau's enum nvkm_ram_type
 * (include/nvkm/subdev/fb.h), in its order. The generator reads it only for
 * chipset >= 0xa0, where GDDR5 changes one default (0x407d08). */
#define NV50_GRCTX_RAM_UNKNOWN  0u
#define NV50_GRCTX_RAM_STOLEN   1u
#define NV50_GRCTX_RAM_SGRAM    2u
#define NV50_GRCTX_RAM_SDRAM    3u
#define NV50_GRCTX_RAM_DDR1     4u
#define NV50_GRCTX_RAM_DDR2     5u
#define NV50_GRCTX_RAM_DDR3     6u
#define NV50_GRCTX_RAM_GDDR2    7u
#define NV50_GRCTX_RAM_GDDR3    8u
#define NV50_GRCTX_RAM_GDDR4    9u
#define NV50_GRCTX_RAM_GDDR5    10u

/* The generator's hardware inputs: every one ctxnv50.c reads */
struct nv50_grctx_dev {
    u32 chipset;    /* device->chipset: PMC_BOOT_0 bits 28:20 */
    u32 units;      /* nvkm_rd32(device, 0x1540): PBUS HWUNITS_0 as the card reads it */
    u32 ram_type;   /* device->fb->ram->type, NV50_GRCTX_RAM_* */
};

/* Results. nouveau BUG()s or writes past the object where these return. */
#define NV50_GRCTX_OK           0
#define NV50_GRCTX_ERR_PROG     1   /* the program needs more than `max` words (cp_out's BUG_ON) */
#define NV50_GRCTX_ERR_VALS     2   /* a default value outside the image */

/* grctx_nv50.c. The program into ucode[max], its length in words into *len
 * (more than max with NV50_GRCTX_ERR_PROG: ucode then holds the first max
 * words), the context size in bytes into *size. */
int nv50_grctx_init(const struct nv50_grctx_dev *device, u32 *ucode, u32 max, u32 *len, u32 *size);
/* grctx_nv50.c. Zeroes image[size / 4], then writes the default values. */
int nv50_grctx_fill(const struct nv50_grctx_dev *device, u32 *image, u32 size);

/* ---------------------------------------------------------------- grctx.c, ours */

/* One non-zero word of the default context: byte offset, value */
struct nv50_grctx_val {
    u32 off;
    u32 val;
};

/* The image's non-zero words in ascending offset: how many there are, and
 * the first `max` of them into out (out may be NULL to count). */
u32 nv50_grctx_vals(const u32 *image, u32 size, struct nv50_grctx_val *out, u32 max);

/* A chipset ctxnv50.c has code for (nouveau's chipset table: gr = nv50,
 * g84, gt200, gt215, mcp79 or mcp89) */
nv_bool nv50_grctx_known(u32 chipset);

/* The bits of 0x1540 the generator reads on a chipset: TPCs 9:0,
 * partitions 23:16, MPs 25:24 below 0xa0 and 27:24 from 0xa0 on. Measured
 * (docs/hw/ctxprog.md "Hardware inputs"). */
u32 nv50_grctx_units_mask(u32 chipset);

/* The card a unit mask is confirmed on (the driver ran its generated
 * program on it), or NULL: a mask no card of ours has shown */
const char *nv50_grctx_confirmed(u32 chipset, u32 units);

/* The bounds the core holds a generated context size to (bytes). Every
 * configuration of the cross-check lies inside (docs/hw/ctxprog.md). */
#define NV50_GRCTX_SIZE_MIN     0x00010000u
#define NV50_GRCTX_SIZE_MAX     0x00100000u

/* What the core refuses before its first write: a mask without a TPC or a
 * memory partition, a program of no word or more than NV50_GRCTX_PROG_MAX,
 * a context size outside the bounds or not in 256-byte steps. NULL when
 * none, else the reason. */
const char *nv50_grctx_refuse(u32 units, u32 len, u32 size);

#endif /* NV50CORE_GRCTX_H */
