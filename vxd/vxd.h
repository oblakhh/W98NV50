/* SPDX-License-Identifier: MIT */
/*
 * vxd.h - declarations shared by the nv50core.vxd sources (not an ABI;
 * the ABI is core/include/nv50core/api.h).
 */
#ifndef NV50_VXD_H
#define NV50_VXD_H

#include "nv50core/core.h"
#include "settings.h"
#include "vmm9x.h"
#include "nv50core/version.h"

/* the DDB's device version: the release's major and minor (version.h) */
#define NV50VXD_MAJOR W98NV50_VERSION_MAJOR
#define NV50VXD_MINOR W98NV50_VERSION_MINOR

/* The VxD's one device. */
struct vxd_state {
    struct nv50_core core;
    nv_bool open;           /* nv50_core_open succeeded: BARs mapped */
    nv_bool init_tried;     /* nv50_core_init was attempted (once per load) */
    nv_bool ready;          /* engines initialised and the scanout mapped */
    u32 in_request;         /* requests being served (ioctl.c vxd_ioctl): the mini-VDD's calls do not touch the engine inside one */
    nv_bool exited;         /* System_Exit seen: the card is quiesced (nv50_core_quiesce), no request is served */
    /* the driver's settings (SETTINGS_GET/SET, api.h API 8): read from
     * the registry at load, the defaults (core/settings.c) for what is not
     * there; written back by every SETTINGS_SET that changes a value
     * (registry.c, docs/history/plans/drivertab-plan.md T2) */
    struct nv50_settings settings;
    /* API 9: the refresh rates last written into the MODES keys
     * (registry.c vxd_modes_refresh), by a hash of MODE_LIST's verdicts */
    nv_bool modes_written;
    u32 modes_sum;
    /* nv50.drv's start failed this boot and StartFails counted it
     * (registry.c vxd_start_report: one count per boot) */
    nv_bool start_failed;
};

/* registry.c: v->settings from HKLM\Software\W98NV50\nv50 (defaults for
 * what is absent, then clamped; one COM1 line per value), and back. */
void vxd_settings_load(struct vxd_state *v);
void vxd_settings_save(struct vxd_state *v);
/* registry.c: MODE_LIST's refresh rates for the primary into the display
 * class key's MODES\bpp\w,h default values, for Display Properties
 * (API 9, the display policy); only when they changed since the last write */
void vxd_modes_refresh(struct vxd_state *v, const struct nv50_mode_list_out *list);
/* registry.c: nv50.drv's start report (its text after "nv50drv: start: ")
 * into StartLast, StartFails and StartGood (vxd/design.md 6) */
void vxd_start_report(struct vxd_state *v, const char *line);
/* registry.c, at load: the record into the log, and Windows' display
 * settings put back once after a failed start that sent it to 16 colours */
void vxd_start_check(struct vxd_state *v);

/* ioctl.c: one W32_DEVICEIOCONTROL request; returns 0 or a Win32 error
 * code (the caller's GetLastError). */
u32 vxd_ioctl(struct vxd_state *v, struct dioc_params *p);

/* The in/out struct sizes of an api.h code, for callers that pass bare
 * pointers (the 16-bit PM API). NV_FALSE for codes the VxD does not serve. */
nv_bool vxd_ioctl_sizes(u32 code, u32 *in_size, u32 *out_size);

/* process.c: the Win32 processes Windows announced (Create_Process) and
 * has not destroyed (Destroy_Process), EDX of those messages; a destroyed
 * process's owned channels and buffers go to core/owner.c, which waits up
 * to NV50VXD_RECLAIM_WAIT_MS for the GPU to go idle (then the reaper at
 * the next CHAN_CREATE / BO_ALLOC / BO_STATS). */
#define NV50VXD_RECLAIM_WAIT_MS 200u
void vxd_process_created(struct vxd_state *v, u32 pid);
void vxd_process_destroyed(struct vxd_state *v, u32 pid);
nv_bool vxd_process_alive(u32 pid);
u32  vxd_processes(void);
/* BO_OWN's or CHAN_OWN's refusal for a pid not in the table, logged a few times */
void vxd_process_refused(const char *call, const char *what, u32 id, u32 pid, u32 tag);
/* a BO_OWN or CHAN_OWN accepted: the caller's ring-0 handle (VWIN32) kept
 * with its pid */
void vxd_process_learn(u32 pid, u32 tag);
/* the pid of the process that calls now, 0 when none of the table's
 * known handles is its (a process without a BO_OWN or CHAN_OWN);
 * *handle (may be NULL) VWIN32's ring-0 handle of it */
u32  vxd_process_current(u32 *handle);
/* GAMMA_SET for the process that calls (core/owner.c nv50_gamma_set_by,
 * the gamma rule), its setter and what it holds logged (pm: through
 * nv50.drv's PM API); the core's answer */
int  vxd_process_gamma(struct vxd_state *v, const struct nv50_gamma *g, nv_bool pm);
/* before a MODE_SET: the gamma rule arms the native set's keep */
void vxd_process_gamma_mode_set(struct vxd_state *v);
/* after a BO_FREE or CHAN_DESTROY (dead 0) and at a process's death (its
 * pid): the identity when the ramp's program gave up its last buffer or
 * ended (GammaDeathReset 0: only logged) */
void vxd_process_gamma_check(struct vxd_state *v, u32 dead);

/* main.c: the display supervisor tick (a global time-out every
 * NV50VXD_DISP_TICK_MS while the display engine is ours): runs
 * nv50_disp_super_poll, which reports what the ISR recorded and runs a
 * pending supervisor stage outside any wait. Idempotent. */
#define NV50VXD_DISP_TICK_MS 20u
void vxd_disp_tick_start(void);
void vxd_disp_tick_stop(void);

/* minivdd.c: the VDD's mini-VDD functions registered (Init_Complete of a
 * boot load; the `MiniVDD` registry switch) */
void vxd_minivdd_register(struct vxd_state *v);
void vxd_minivdd_switches(void);                 /* DosSecond, DosFlip: at every MODE_SET and SETTINGS_SET */
void vxd_minivdd_vm_gone(u32 vm);                /* VM_Not_Executeable */

u32  vxd_minivdd_crtc_vm(void);                  /* the VM that owns the display */
u32  vxd_minivdd_flip_vm(void);                  /* the VM whose display start is trapped, 0: none */

/* shadow.c: the shadow of the VBE modes' linear framebuffer (ShadowLfb,
 * default 0: nothing of it runs) */
extern nv_bool vxd_shadow_on;
nv_bool vxd_shadow_switches(struct vxd_state *v, nv_bool need);     /* at every MODE_SET */
void vxd_shadow_minivdd(u32 fn, u32 vm, const struct client_regs *r, u32 edx);
void vxd_shadow_flip(u32 vm, u32 start);         /* before a display start (4-byte units) is written */
void vxd_shadow_bank(u32 vm);                    /* a write to CR1C to CR1F */
void vxd_shadow_vm_gone(u32 vm, const char *why);
void vxd_shadow_stop(void);                      /* Windows goes down */

/* dostrace.c: TEST HOOK, DosTrace: what comes around a full-screen DOS
 * program, logged; off (NV_FALSE, nothing registered) in normal use */
extern nv_bool vxd_dostrace_on;
nv_bool vxd_dostrace_start(struct vxd_state *v);
void vxd_dostrace_minivdd(u32 fn, u32 vm, struct client_regs *r, u32 eax, u32 edx);
void vxd_dostrace_control(u32 msg, u32 vm, u32 edx, u32 esi);
void vxd_dostrace_crtc(u32 index, u32 data);
void vxd_dostrace_inside(u32 in);

#endif
