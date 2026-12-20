/*
 * gr_ctxprog.h - what the generated PGRAPH context programs share
 *
 * GENERATED FILE - DO NOT EDIT. Regenerate with `make gen-ctxprog`
 * (tools/gen/extract-ctxprog.sh, tools/gen/ctxprog/harness.c --emit-common).
 *
 * The reference programs, nouveau's for the unit masks confirmed on a card,
 * live beside this file as gr_ctxprog_nvXX_NAME.c/.h with nvXX_NAME_ names:
 * NAME says what sets the mask apart on that chipset (tpc8, tpc7: the TPC
 * count). The core generates its own (core/grctx_nv50.c), and
 * core/tests/test_ctxprog.c holds it to these byte for byte
 * (docs/hw/ctxprog.md "Cross-checks done (offline)").
 */
#ifndef NV50CORE_GR_CTXPROG_H
#define NV50CORE_GR_CTXPROG_H

#include "nv50core/types.h"
#include "hw/nv50_regs.h"

/* The generator's hardware input: the unit mask. */
#define NV50_CTXPROG_UNITS_REG    NV_PBUS_HWUNITS_0        /* 0x001540, nvkm_rd32(device, 0x1540) */

/* The upload. */
#define NV50_CTXPROG_MAX          512u         /* PGRAPH ctxprog code RAM, nv50_grctx_init .ctxprog_max */
#define NV50_CTXPROG_UPLOAD_INDEX NV_PGRAPH_CTXCTL_INDEX   /* 0x400324: write 0 first, code upload index */
#define NV50_CTXPROG_UPLOAD_DATA  NV_PGRAPH_CTXCTL_DATA    /* 0x400328: then each word, index auto-increments */

/*
 * One non-zero word of an initial context image: byte offset from the
 * start of the context object, and value. Sorted by offset, offsets unique.
 * Every word not listed is zero, so the image is: zero the program's
 * CTXVALS_SIZE bytes, then write each pair.
 */
struct nv50_ctxval {
    u32 off;
    u32 val;
};

#endif /* NV50CORE_GR_CTXPROG_H */
