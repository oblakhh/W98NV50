/* SPDX-License-Identifier: MIT */
/*
 * test_sim_stress.c - `nv50tool stress` (tools/linux/stress.c) against the
 * simgpu model, round-limited so it fits in `make test`. Two runs on fresh
 * models: without faults the model must report no error at all; with
 * faults it must report exactly the injected kinds (EMPTY_SUBCHANNEL,
 * PB_CMD, VM_FAULT + GR_TRAP) and nothing else. Both runs wrap the
 * pushbuffer, so pb.c's ring/IB space waits (DMA_MGET, IB_GET) are covered.
 */
#include "nv50core/core.h"
#include "bringup.h"
#include "os/sim_os.h"
#include "simgpu.h"
#include <stdio.h>
#include <string.h>

static struct nv50_core core;
static u32 errs[32];
static int fails;

#define CHECK(cond) do { if (!(cond)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static void observer(void *ctx, const struct simgpu_event *e)
{
    (void)ctx;
    if (e->kind == SIMGPU_EV_ERROR) errs[e->a % 32]++;
}

static int run(u32 rounds, u32 seed, int faults)
{
    u32 i, total = 0;
    int r;
    memset(errs, 0, sizeof errs);
    sim_os_configure(NULL);
    if (nv50_core_open(&core) != NV50_OK) return 1;
    simgpu_set_log(sim_os_gpu(), 0);
    simgpu_observe(sim_os_gpu(), observer, NULL);
    os_log_set_level(OS_LOG_ERR);
    if (faults) sim_os_log_capture(0, 0);
    r = bringup_init(&core) || bringup_stress(&core, 0, rounds, seed, faults);
    for (i = 0; i < 32; i++) total += errs[i];
    printf("sim-stress: %u rounds, faults %s: %s, model errors %u (EMPTY_SUBCHANNEL %u, PB_CMD %u, VM_FAULT %u, GR_TRAP %u)\n",
           rounds, faults ? "on" : "off", r ? "FAILED" : "ok", total, errs[SIMGPU_ERR_EMPTY_SUBCHANNEL],
           errs[SIMGPU_ERR_PB_CMD], errs[SIMGPU_ERR_VM_FAULT], errs[SIMGPU_ERR_GR_TRAP]);
    printf("sim-stress: %llu pushbuffer wraps\n", (unsigned long long)bringup_stress_wraps);
    CHECK(bringup_stress_wraps > 0);   /* pb.c's wait-for-the-GPU path ran */
    if (!faults) CHECK(total == 0);
    else CHECK(total == errs[SIMGPU_ERR_EMPTY_SUBCHANNEL] + errs[SIMGPU_ERR_PB_CMD] +
                        errs[SIMGPU_ERR_VM_FAULT] + errs[SIMGPU_ERR_GR_TRAP] &&
               errs[SIMGPU_ERR_EMPTY_SUBCHANNEL] && errs[SIMGPU_ERR_PB_CMD] && errs[SIMGPU_ERR_VM_FAULT]);
    nv50_core_close(&core);
    return r;
}

int main(void)
{
    CHECK(run(1000, 7, 0) == 0);
    CHECK(run(800, 11, 1) == 0);
    if (fails) return 1;
    printf("ok\n");
    return 0;
}
