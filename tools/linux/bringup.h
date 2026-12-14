/* SPDX-License-Identifier: MIT */
/*
 * bringup.h - the bring-up checks nv50tool runs on the card and the simgpu
 * integration tests run on the model (core/tests/sim/). Each prints what it
 * checked and returns 0 on success.
 */
#ifndef NV50_BRINGUP_H
#define NV50_BRINGUP_H

#include "nv50core/core.h"
#include "pb.h"

struct bringup_chan {
    struct nv50_chan_create_out out;
    struct pb pb;
    u32 ctrl_dummy[0x2000 / 4];   /* pb writes IB_PUT nowhere: entries go through nv50_chan_submit */
    struct nv50_core *core;
    u64 wait_start_us;            /* pb wait callback: start of the current wait */
    u32 wait_timeout_ms;          /* default 2000 */
    u32 waits;                    /* waits for ring/IB space so far (stress statistics) */
    u32 user_shadow[0x100 / 4];   /* GET pointers copied by the wait callback when BAR0 has no CPU mapping (simgpu) */
};

int  bringup_init(struct nv50_core *c);                                   /* nv50_core_init + summary */
int  bringup_chan_open(struct nv50_core *c, struct bringup_chan *bc);   /* create, bind classes, init state */
int  bringup_chan_open_ex(struct nv50_core *c, struct bringup_chan *bc, u32 pb_size, u32 ib_entries);   /* 0 = default */
int  bringup_kick_wait(struct nv50_core *c, struct bringup_chan *bc, u32 timeout_ms);   /* fence, submit, wait */
void bringup_chan_close(struct nv50_core *c, struct bringup_chan *bc);
int  bringup_chan_test(struct nv50_core *c);
int  bringup_fill_test(struct nv50_core *c);
int  bringup_copy_test(struct nv50_core *c);
int  bringup_sysmem_test(struct nv50_core *c);  /* M2MF through host memory; a pushbuffer in host memory */
/* stress.c: worker channels with fills/blits/copies/fence bursts checked
 * against a CPU reference, BO and channel churn, injected faults. Runs until
 * `seconds` or `rounds_max` (0 = no limit) or the first failure. */
int  bringup_stress(struct nv50_core *c, u32 seconds, u32 rounds_max, u32 seed, int faults);
extern u64 bringup_stress_wraps;     /* pushbuffer wraps in the last run */
/* Called after each progress report when set (nv50tool: the temperatures
 * and a limit); non-zero ends the run as a failure. NULL by default. */
extern int (*bringup_stress_watch)(struct nv50_core *c);

#endif
