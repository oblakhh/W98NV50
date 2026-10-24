/*
 * gr_ctxprog.h - PGRAPH context program and initial context values
 *
 * GENERATED FILE - DO NOT EDIT. Regenerate with `make gen-ctxprog`
 * (tools/gen/extract-ctxprog.sh). UNVERIFIED ON HARDWARE.
 *
 * Output of nouveau's NV50-family PGRAPH context program generator,
 * nvkm/engine/gr/ctxnv50.c + ctxnv40.h from torvalds/linux @ 5b0764a53235d3c77e1ed674e836e1b3fe1a4b1f,
 * run on the host by tools/gen/ctxprog/harness.c from the verbatim copy in
 * tools/gen/ctxprog/nouveau/ (MIT, Copyright 2009 Marcin Koscielnicki).
 *
 * generator      nouveau nvkm/engine/gr/ctxnv50.c (torvalds/linux @ 5b0764a53235)
 * chipset        0x92 (device->chipset)
 * hardware inputs read by the generator:
 *   input                      value        reads  bits that change output
 *   nvkm_rd32(0x001540)         0x030f00ff       6  0x03ff03ff
 *   device->fb->ram->type      gddr3            -  none (same output for every RAM type)
 * ctxprog        259 words (limit 512)
 * context size   419584 bytes (0x66700), 104896 words
 * ctxvals        2463 nvkm_wo32 calls, highest offset 0x65100
 *                2463 non-zero words in 978 runs
 *
 * The 0x1540 value 0x030f00ff is the EXPECTED full-G92 unit mask derived from
 * source (envytools rnndb/bus/pbus.xml HWUNITS_0 bit layout; envytools
 * docs/hw/gpu.rst: G92 = 8 TPCs x 2 MPs/TPC, 4 partitions), NOT read from a
 * card. See docs/hw/ctxprog.md.
 */
#ifndef NV50CORE_GR_CTXPROG_H
#define NV50CORE_GR_CTXPROG_H

#include "nv50core/types.h"
#include "hw/nv50_regs.h"

/* Inputs the program was generated for. */
#define NV92_CTXPROG_CHIPSET      0x92u
#define NV92_CTXPROG_UNITS_REG    NV_PBUS_HWUNITS_0        /* 0x001540, nvkm_rd32(device, 0x1540) */
#define NV92_CTXPROG_UNITS_1540   0x030f00ffu   /* expected full G92, unverified on hardware */
#define NV92_CTXPROG_UNITS_MASK   0x03ff03ffu   /* bits of 0x1540 that change the output */

/* Program. */
#define NV92_CTXPROG_MAX          512u         /* PGRAPH ctxprog code RAM, nv50_grctx_init .ctxprog_max */
#define NV92_CTXPROG_LEN          259u
#define NV92_CTXPROG_UPLOAD_INDEX NV_PGRAPH_CTXCTL_INDEX   /* 0x400324: write 0 first, code upload index */
#define NV92_CTXPROG_UPLOAD_DATA  NV_PGRAPH_CTXCTL_DATA    /* 0x400328: then each word, index auto-increments */

/* Initial context image (ctxvals). */
#define NV92_CTXVALS_SIZE         0x66700u      /* bytes, nv50_grctx_init *size = ctxvals_pos * 4 */
#define NV92_CTXVALS_ALLOC_SIZE   0x67000u      /* bytes nouveau actually allocates: ALIGN(size, 4 KiB), see gr_ctxprog.c */
#define NV92_CTXVALS_COUNT        2463u        /* non-zero words = entries in nv92_ctxvals[] */

/*
 * One non-zero word of the initial context image: byte offset from the
 * start of the context object, and value. Sorted by offset, offsets unique.
 * Every word not listed is zero, so the image is: zero
 * NV92_CTXVALS_SIZE bytes, then write each pair.
 */
struct nv50_ctxval {
    u32 off;
    u32 val;
};

extern const u32 nv92_ctxprog_chipset;
extern const u32 nv92_ctxprog_units_1540;
extern const u32 nv92_ctxprog_units_mask;
extern const u32 nv92_ctxprog[];
extern const u32 nv92_ctxprog_len;
extern const u32 nv92_ctxvals_size;
extern const struct nv50_ctxval nv92_ctxvals[];
extern const u32 nv92_ctxvals_count;

/* NV_TRUE if a live 0x1540 value matches the one this program was generated
 * for in every bit the generator looks at. Refuse to load it otherwise. */
nv_bool nv92_ctxprog_units_ok(u32 live_1540);

/* The initial context word at byte offset off (0 for unlisted offsets). */
u32 nv92_ctxvals_word(u32 off);

#endif /* NV50CORE_GR_CTXPROG_H */
