/* SPDX-License-Identifier: MIT */
/*
 * nvvxd.h - nv50.drv's calls into nv50core.vxd through its protected-mode
 * API entry (core/include/nv50core/api.h "16-bit callers"; proven by
 * pm16test, a probe since removed).
 */
#ifndef NV50_DRV16_NVVXD_H
#define NV50_DRV16_NVVXD_H

#include <windows.h>
#include "nv50core/api.h"

/* INT 2Fh AX=1684h BX=NV50CORE_VXD_ID; FALSE when the VxD is not loaded. */
BOOL  nvvxd_connect(void);

/* One api.h request: code, its in struct (or NULL), its out struct (or
 * NULL). Returns 0 or the Win32 error code the VxD reported. */
DWORD nvvxd_call(DWORD code, void FAR *in, void FAR *out);

/* Nonzero while a call is in progress: the statics above hold its
 * arguments, so a call from interrupt time meanwhile would clobber them
 * (dbgprint.c's ring path checks it). */
extern WORD nvvxd_busy;

#endif
