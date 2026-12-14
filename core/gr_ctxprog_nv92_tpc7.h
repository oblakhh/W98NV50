/*
 * gr_ctxprog_nv92_tpc7.h - PGRAPH context program and initial context values
 *
 * GENERATED FILE - DO NOT EDIT. Regenerate with `make gen-ctxprog`
 * (tools/gen/extract-ctxprog.sh). Verified on hardware: the GeForce 8800 GT, make hw-test, 2026-12-12.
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
 *   nvkm_rd32(0x001540)         0x030f007f       6  0x03ff03ff
 *   device->fb->ram->type      gddr3            -  none (same output for every RAM type)
 * ctxprog        240 words (limit 512)
 * context size   419328 bytes (0x66600), 104832 words
 * ctxvals        2232 nvkm_wo32 calls, highest offset 0x65000
 *                2232 non-zero words in 1002 runs
 *
 * The 0x1540 value 0x030f007f was read from the GeForce 8800 GT (10de:0611) on 2026-12-12 as f30f007f.
 */
#ifndef NV50CORE_GR_CTXPROG_NV92_TPC7_H
#define NV50CORE_GR_CTXPROG_NV92_TPC7_H

#include "gr_ctxprog.h"   /* struct nv50_ctxval, the registers and the code RAM's size */

/* Inputs the program was generated for. */
#define NV92_TPC7_CTXPROG_CHIPSET      0x92u
#define NV92_TPC7_CTXPROG_UNITS_1540   0x030f007fu   /* read from the card, see above */
#define NV92_TPC7_CTXPROG_UNITS_MASK   0x03ff03ffu   /* bits of 0x1540 that change the output */

/* Program. */
#define NV92_TPC7_CTXPROG_LEN          240u

/* Initial context image (ctxvals). */
#define NV92_TPC7_CTXVALS_SIZE         0x66600u      /* bytes, nv50_grctx_init *size = ctxvals_pos * 4 */
#define NV92_TPC7_CTXVALS_ALLOC_SIZE   0x67000u      /* bytes nouveau actually allocates: ALIGN(size, 4 KiB), see gr_ctxprog_nv92_tpc7.c */
#define NV92_TPC7_CTXVALS_COUNT        2232u        /* non-zero words = entries in nv92_tpc7_ctxvals[] */

/* The initial context image (struct nv50_ctxval, gr_ctxprog.h): zero
 * NV92_TPC7_CTXVALS_SIZE bytes, then write each pair of nv92_tpc7_ctxvals[]. */

extern const u32 nv92_tpc7_ctxprog_chipset;
extern const u32 nv92_tpc7_ctxprog_units_1540;
extern const u32 nv92_tpc7_ctxprog_units_mask;
extern const u32 nv92_tpc7_ctxprog[];
extern const u32 nv92_tpc7_ctxprog_len;
extern const u32 nv92_tpc7_ctxvals_size;
extern const struct nv50_ctxval nv92_tpc7_ctxvals[];
extern const u32 nv92_tpc7_ctxvals_count;

/* NV_TRUE if a live 0x1540 value matches the one this program was generated
 * for in every bit the generator looks at. Refuse to load it otherwise. */
nv_bool nv92_tpc7_ctxprog_units_ok(u32 live_1540);

/* The initial context word at byte offset off (0 for unlisted offsets). */
u32 nv92_tpc7_ctxvals_word(u32 off);

#endif /* NV50CORE_GR_CTXPROG_NV92_TPC7_H */
