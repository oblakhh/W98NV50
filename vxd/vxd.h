/*
 * vxd.h - declarations shared by the nv50core.vxd sources (not an ABI;
 * the ABI is core/include/nv50core/api.h).
 */
#ifndef NV50_VXD_H
#define NV50_VXD_H

#include "nv50core/core.h"
#include "settings.h"
#include "vmm9x.h"

#define NV50VXD_MAJOR 0
#define NV50VXD_MINOR 1

/* The VxD's one device. */
struct vxd_state {
    struct nv50_core core;
    nv_bool open;           /* nv50_core_open succeeded: BARs mapped */
    nv_bool init_tried;     /* nv50_core_init was attempted (once per load) */
    nv_bool ready;          /* engines initialised and the scanout mapped */
    /* the driver's settings (SETTINGS_GET/SET, api.h API 8): read from
     * the registry at load, the defaults (core/settings.c) for what is not
     * there; written back by every SETTINGS_SET that changes a value
     * (registry.c, docs/drivertab-plan.md T2) */
    struct nv50_settings settings;
};

/* registry.c: v->settings from HKLM\Software\nvlegacy\nv50 (defaults for
 * what is absent, then clamped; one COM1 line per value), and back. */
void vxd_settings_load(struct vxd_state *v);
void vxd_settings_save(struct vxd_state *v);

/* ioctl.c: one W32_DEVICEIOCONTROL request; returns 0 or a Win32 error
 * code (the caller's GetLastError). */
u32 vxd_ioctl(struct vxd_state *v, struct dioc_params *p);

/* The in/out struct sizes of an api.h code, for callers that pass bare
 * pointers (the 16-bit PM API). NV_FALSE for codes the VxD does not serve. */
nv_bool vxd_ioctl_sizes(u32 code, u32 *in_size, u32 *out_size);

/* main.c: the display supervisor tick (a global time-out every
 * NV50VXD_DISP_TICK_MS while the display engine is ours): runs
 * nv50_disp_super_poll, which reports what the ISR recorded and runs a
 * pending supervisor stage outside any wait. Idempotent. */
#define NV50VXD_DISP_TICK_MS 20u
void vxd_disp_tick_start(void);
void vxd_disp_tick_stop(void);

#endif
