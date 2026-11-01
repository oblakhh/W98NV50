/*
 * vxd.h - declarations shared by the nv50core.vxd sources (not an ABI;
 * the ABI is core/include/nv50core/api.h).
 */
#ifndef NV50_VXD_H
#define NV50_VXD_H

#include "nv50core/core.h"
#include "vmm9x.h"

#define NV50VXD_MAJOR 0
#define NV50VXD_MINOR 1

/* ioctl.c: one W32_DEVICEIOCONTROL request; returns 0 or a Win32 error
 * code (the caller's GetLastError). core_open says whether
 * nv50_core_open succeeded. */
u32 vxd_ioctl(struct nv50_core *c, nv_bool core_open, struct dioc_params *p);

#endif
