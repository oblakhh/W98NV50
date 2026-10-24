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
    u32 ctrl_dummy[0x2000 / 4];   /* pb_kick writes here; nv50_chan_submit kicks */
};

int  bringup_init(struct nv50_core *c);                                   /* nv50_core_init + summary */
int  bringup_chan_open(struct nv50_core *c, struct bringup_chan *bc);   /* create, bind classes, init state */
int  bringup_kick_wait(struct nv50_core *c, struct bringup_chan *bc, u32 timeout_ms);   /* fence, submit, wait */
void bringup_chan_close(struct nv50_core *c, struct bringup_chan *bc);
int  bringup_chan_test(struct nv50_core *c);
int  bringup_fill_test(struct nv50_core *c);
int  bringup_copy_test(struct nv50_core *c);

#endif
