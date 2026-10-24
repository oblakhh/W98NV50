/*
 * shim/core/gpuobj.h - host-side stand-in for the kernel and nvkm headers
 * that nouveau's ctxnv50.c reaches through ctxnv40.h (#include <core/gpuobj.h>).
 *
 * Part of the nvlegacy ctxprog harness (tools/gen/ctxprog). Provides exactly
 * what ctxnv50.c and ctxnv40.h use, nothing more:
 *
 *   u32                     kernel fixed-width type
 *   BUG_ON                  ctxnv40.h cp_out() (ucode overflow check)
 *   kmalloc/kfree/GFP_KERNEL, ENOMEM   nv50_grctx_init()
 *   struct nvkm_device      ->chipset (u32 in nvkm/core/device.h) and ->fb
 *   nvkm_rd32/nvkm_wr32     nv50_grctx_init() writes, three 0x1540 reads
 *   struct nvkm_gpuobj, nvkm_wo32   gr_def()/dd_emit()/xf_emit() in VALS mode
 *
 * nouveau's ctxnv50.c does not call nvkm_kmap/nvkm_done itself (gr/nv50.c
 * nv50_gr_chan_bind() brackets nv50_grctx_fill() with them), so they are
 * not provided. Every hardware access goes through harness.c, which logs
 * it and refuses any register it does not model.
 *
 * MIT, see LICENSE at the repository root.
 */
#ifndef CTXPROG_SHIM_GPUOBJ_H
#define CTXPROG_SHIM_GPUOBJ_H

#include <stdint.h>
#include <stddef.h>
#include <errno.h>

typedef uint32_t u32;

void shim_bug(const char *cond, const char *file, int line);
#define BUG_ON(c) do { if (c) shim_bug(#c, __FILE__, __LINE__); } while (0)

#define GFP_KERNEL 0
void *shim_kmalloc(size_t size);
void shim_kfree(const void *p);
#define kmalloc(size, gfp) shim_kmalloc(size)
#define kfree(p) shim_kfree(p)

struct nvkm_fb;   /* shim/subdev/fb.h */

struct nvkm_device {
	u32 chipset;
	struct nvkm_fb *fb;
};

u32  nvkm_rd32(struct nvkm_device *device, u32 addr);
void nvkm_wr32(struct nvkm_device *device, u32 addr, u32 data);

struct nvkm_gpuobj {
	u32 *map;    /* host copy of the object, zero-filled like nvkm_gpuobj_new(.., zero=true, ..) */
	u32 size;    /* bytes */
};

void nvkm_wo32(struct nvkm_gpuobj *obj, u32 offset, u32 data);

#endif
