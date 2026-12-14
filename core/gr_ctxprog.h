/*
 * gr_ctxprog.h - what the generated PGRAPH context programs share
 *
 * GENERATED FILE - DO NOT EDIT. Regenerate with `make gen-ctxprog`
 * (tools/gen/extract-ctxprog.sh, tools/gen/ctxprog/harness.c --emit-common).
 *
 * One program per chipset and 0x1540 unit mask lives beside this file as
 * gr_ctxprog_nvXX_NAME.c/.h with nvXX_NAME_ names: NAME says what sets the
 * mask apart on that chipset (tpc8, tpc7: the TPC count). core/gr.c lists
 * them in ctxprogs[] and picks one by the live 0x1540 (docs/hw/ctxprog.md
 * "The programs and how one is chosen").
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
