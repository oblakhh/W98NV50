/* SPDX-License-Identifier: MIT */
/*
 * handoff16.c - ddhandoff9x.h as the 16-bit display driver sees it.
 *
 * Built by tools/gen/ddi_layout_check.sh with Open Watcom wcc (16-bit,
 * large model, -zp2) and wcc386 when Open Watcom is installed; checks that
 * the header compiles without the rest of hal32/ddi and that the shared
 * structures have the 32-bit sizes asserted in layout.c.
 */
typedef unsigned long DWORD;
#include "ddhandoff9x.h"

#define NV_SASSERT(n, c) typedef char n[(c) ? 1 : -1]
NV_SASSERT(nv_dcicmd_size, sizeof(DCICMD) == 20);
NV_SASSERT(nv_dd32_size, sizeof(DD32BITDRIVERDATA) == 328);
NV_SASSERT(nv_ddver_size, sizeof(DDVERSIONDATA) == 12);
NV_SASSERT(nv_ddcreate, DDCREATEDRIVEROBJECT == 10 && DDVERSIONINFO == 13);
NV_SASSERT(nv_dcicommand, DCICOMMAND == 3075);

int nv_handoff16_dummy;
