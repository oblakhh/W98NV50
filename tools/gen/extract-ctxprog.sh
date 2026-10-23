#!/bin/sh
# extract-ctxprog.sh - produce core/gr_ctxprog.c from nouveau's generator.
#
# nouveau builds the NV50-family context program at runtime from
# nvkm/engine/gr/ctxnv50.c (nv50_grctx_init / nv50_grctx_generate). The
# cleanest way to obtain the exact program for NV92 is to compile that file
# as a host program with a small shim that provides the nvkm_device
# chipset field and records the emitted words. Steps:
#   1. copy ref/linux/drivers/gpu/drm/nouveau/nvkm/engine/gr/ctxnv50.c here
#   2. build tools/gen/ctxprog_shim.c + ctxnv50.c with -Dchipset=0x92
#   3. run; it prints `static const u32 nv92_ctxprog[] = { ... }` and the
#      ctxvals size, written to core/gr_ctxprog.c with the nouveau commit hash
# Not implemented yet: phase 1, after the dumps in ref/dumps exist to
# compare against (the ctxprog is also readable back from 0x400324 after
# nouveau has loaded it, which is the cross-check).
echo "not implemented (phase 1); see comments" >&2; exit 1
