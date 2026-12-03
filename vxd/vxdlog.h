/* SPDX-License-Identifier: MIT */
/*
 * vxdlog.h - nv50core.vxd's log ring and log targets (vxd/log.c) and the
 * pieces of the OS layer's log it uses (core/os/win9x_vxd.c). Not an ABI;
 * what clients see is api.h's LOG_WRITE / LOG_READ.
 */
#ifndef NV50_VXDLOG_H
#define NV50_VXDLOG_H

#include "logring.h"
#include "vmm9x.h"

/* log.c. vxd_log_init first thing at load, before the first os_log: the
 * ring (locked pages), LogTo from the registry, the debugcon test; one
 * line says what it decided. vxd_log_fini after the last line of a
 * dynamic unload. */
void vxd_log_init(void);
void vxd_log_fini(void);
/* os_log: one formatted line (no stamp, '\n' at the end) into the ring,
 * called with interrupts off. */
void vxd_log_put(const char *line, u32 n);
/* os_log: whether the VxD's own lines go to COM1 too (until vxd_log_init
 * decides: yes, as always) */
nv_bool vxd_log_com1(void);
/* the ioctls (api.h); 0 or a Win32 error */
u32 vxd_log_write(struct dioc_params *p);
u32 vxd_log_read(struct dioc_params *p);
/* the start report the last LOG_WRITE carried (its text after
 * "nv50drv: start: ", NUL-terminated in out), and forgets it; 0 none */
u32 vxd_log_take_start(char *out, u32 max);

/* win9x_vxd.c */
void vxd_log_epoch(void);                   /* time 0 of the stamps: now */
u32  vxd_log_ms(void);                      /* ms since the epoch; 0 before the TSC is calibrated */
void vxd_com1_write(const char *s, u32 n);  /* bytes to COM1 ('\n' as CR LF); call with interrupts off */

/* registry.c: a number under HKLM\Software\nvlegacy\nv50 that is not a
 * setting; 0 or the registry's error */
u32 vxd_reg_number(const char *name, u32 *out);

#endif
