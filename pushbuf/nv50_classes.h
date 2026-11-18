/* SPDX-License-Identifier: MIT */
/*
 * nv50_classes.h - object classes, RAMHT handles and the composite method
 * values the shared code emits. Method offsets and fields come from the
 * generated core/hw/nv50_{2d,3d,m2mf}.h (envytools rnndb); nothing here
 * hand-defines a method. Subchannel assignments are api.h NV50_SUBCH_*.
 *
 * Needs core/ on the include path (-Icore), like the core itself.
 */
#ifndef NV50_CLASSES_H
#define NV50_CLASSES_H

#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_m2mf.h"

/* Class ids. The generated values come from rnndb's obj-class enum
 * (fifo/nv_object.xml: G80_M2MF 0x5039, G80_2D 0x502d, G84_3D 0x8297).
 * Cross-checked against nouveau include/nvif/class.h
 * (NV50_MEMORY_TO_MEMORY_FORMAT, NV50_TWOD, G82_TESLA) and the G92 engine
 * table: nvkm/engine/device/base.c nv92_chipset uses g84_gr_new, whose
 * sclass list (nvkm/engine/gr/g84.c g84_gr) offers G82_TESLA 0x8297, not
 * NV50_TESLA 0x5097 (that one is only in nvkm/engine/gr/nv50.c, chipset
 * 0x50). tools/gen/check_headers.py repeats this check. */
#define NV50_CLASS_M2MF      NV50_M2MF_CLASS     /* 0x5039 */
#define NV50_CLASS_2D        NV50_2D_CLASS       /* 0x502d */
#define NV84_CLASS_3D        NV50_3D_CLASS       /* 0x8297 */
/* Not generated (the compute class XML is not in the snapshot):
 * nouveau include/nvif/class.h NV50_COMPUTE, also in g84_gr sclass. */
#define NV50_CLASS_COMPUTE   0x50c0
/* DMA_IN_MEMORY object class for RAMHT: nouveau include/nvif/class.h
 * NV_DMA_IN_MEMORY 0x3d; rnndb fifo/nv_object.xml NV3_DMA_IN_MEMORY. */
#define NV50_CLASS_DMA_MEM   0x003d

/* RAMHT handles clients bind the classes under; arbitrary but shared. */
#define NV50_HANDLE_M2MF     0xbeef0000u
#define NV50_HANDLE_2D       0xbeef0001u
#define NV50_HANDLE_3D       0xbeef0002u
#define NV50_HANDLE_DMA_VRAM 0xbeef0010u
#define NV50_HANDLE_DMA_GART 0xbeef0011u
/* Notifier ctxdma: 32 bytes (Mesa's nv04_notify .length) at offset
 * NV50_NOTIFY_OFFSET of the channel's fence page, made by the core like
 * nouveau_abi16.c nouveau_abi16_ioctl_notifierobj_alloc (VM target). Bind
 * it to DMA_NOTIFY of every class: envytools docs/hw/graph/intro.rst, "M2MF
 * notifiers cannot be turned off"; the M2MF notifier lands at +0x10. */
#define NV50_HANDLE_NOTIFY   0xbeef0012u
#define NV50_NOTIFY_OFFSET   0x100u
#define NV50_NOTIFY_SIZE     32u

/* QUERY_GET word of the 3D-class fence, exactly what Mesa emits for its
 * screen fence: src/gallium/drivers/nouveau/nv50/nv50_screen.c
 * nv50_screen_fence_emit():
 *   QUERY_ADDRESS_HIGH/LOW, QUERY_SEQUENCE, then QUERY_GET =
 *   MODE_WRITE_UNK0 | UNK4 | UNIT_CROP | TYPE_QUERY | QUERY_SELECT_ZERO | SHORT
 * = 0x1000f010. rnndb graph/g80_3d.xml documents SHORT as "writes only the
 * first word" (the sequence), instead of the 16-byte G80_QUERY report
 * (NV_G80_QUERY_* in nv50_defs.h). */
#define NV50_FENCE_QUERY_GET  (NV50_3D_QUERY_GET_MODE_WRITE_UNK0 | NV50_3D_QUERY_GET_UNK4 | \
                               NV50_3D_QUERY_GET_UNIT_CROP | NV50_3D_QUERY_GET_TYPE_QUERY | \
                               NV50_3D_QUERY_GET_QUERY_SELECT_ZERO | NV50_3D_QUERY_GET_SHORT)

#endif /* NV50_CLASSES_H */
