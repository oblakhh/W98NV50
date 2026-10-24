/*
 * shim/nv50.h - stands in for nvkm/engine/gr/nv50.h in the ctxprog harness.
 * ctxnv50.c only needs the prototypes of the two functions it defines.
 * MIT, see LICENSE at the repository root.
 */
#ifndef CTXPROG_SHIM_NV50_H
#define CTXPROG_SHIM_NV50_H

int  nv50_grctx_init(struct nvkm_device *, u32 *size);
void nv50_grctx_fill(struct nvkm_device *, struct nvkm_gpuobj *);

#endif
