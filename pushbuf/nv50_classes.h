/*
 * nv50_classes.h - object classes, subchannel assignments and the handful
 * of method offsets the shared code needs. Full method lists are the
 * generated core/hw/nv50_{2d,3d,m2mf}.h.
 *
 * Class numbers: nouveau nvif/class.h; subchannels: api.h NV50_SUBCH_*.
 */
#ifndef NV50_CLASSES_H
#define NV50_CLASSES_H

#define NV50_CLASS_M2MF      0x5039
#define NV50_CLASS_2D        0x502d
#define NV84_CLASS_3D        0x8297   /* G84..G98 incl. G92 (gr/nv50.c sclass table) */
#define NV50_CLASS_COMPUTE   0x50c0
#define NV50_CLASS_DMA_MEM   0x003d   /* DMA_IN_MEMORY object class for RAMHT */

/* RAMHT handles clients bind the classes under; arbitrary but shared. */
#define NV50_HANDLE_M2MF     0xbeef0000u
#define NV50_HANDLE_2D       0xbeef0001u
#define NV50_HANDLE_3D       0xbeef0002u
#define NV50_HANDLE_DMA_VRAM 0xbeef0010u
#define NV50_HANDLE_DMA_GART 0xbeef0011u

/* Methods used by pushbuf itself (verify against generated headers). */
#define NV01_OBJECT                   0x0000   /* bind object handle to subchannel */
#define NV50_3D_QUERY_ADDRESS_HIGH    0x1b00
#define NV50_3D_QUERY_ADDRESS_LOW     0x1b04
#define NV50_3D_QUERY_SEQUENCE        0x1b08
#define NV50_3D_QUERY_GET             0x1b0c
#define NV50_3D_QUERY_GET_FENCE       0x0000f010u  /* MODE_WRITE_UNK0 | UNK4 | UNK12 | UNK16 as Mesa emits for fences; recheck in nv50_3d.xml */

#endif /* NV50_CLASSES_H */
