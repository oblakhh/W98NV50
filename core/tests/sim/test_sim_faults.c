/*
 * test_sim_faults.c - integration: deliberate errors against simgpu, to
 * exercise the interrupt ports (intr.c: nv04_fifo_intr, nv50_gr_intr /
 * nv50_gr_trap_handler, nv50_fb_intr) end to end. Each case runs on a fresh
 * core and model and checks three things: the model saw exactly the error
 * we provoked, the core decoded it into the log line nouveau would print,
 * and the core acknowledged it so the line drops and work continues (or the
 * channel is killed, where that is our policy).
 */
#include "nv50core/core.h"
#include "bringup.h"
#include "os/sim_os.h"
#include "simgpu.h"
#include "nv50_classes.h"
#include "hw/nv50_regs.h"
#include <stdio.h>
#include <string.h>

static struct nv50_core core;
static int fails;
static char logbuf[16384];
static u32 errs[32];

#define CHECK(cond) do { if (!(cond)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static u32 watch_reg, watch_enables;   /* writes of watch_reg with CHAN_TABLE ENABLE set */

static void observer(void *ctx, const struct simgpu_event *e)
{
    (void)ctx;
    if (e->kind == SIMGPU_EV_ERROR) errs[e->a % 32]++;
    if (e->kind == SIMGPU_EV_MMIO_WR && watch_reg && e->a == watch_reg && (e->b & NV_PFIFO_CHAN_TABLE_ENABLE))
        watch_enables++;
}

static int start(struct bringup_chan *bc)
{
    memset(errs, 0, sizeof errs);
    sim_os_configure(NULL);
    if (nv50_core_open(&core) != NV50_OK) return 1;
    simgpu_set_log(sim_os_gpu(), 0);
    simgpu_observe(sim_os_gpu(), observer, NULL);
    os_log_set_level(OS_LOG_ERR);
    if (bringup_init(&core)) return 1;
    if (bringup_chan_open(&core, bc)) return 1;
    if (bringup_kick_wait(&core, bc, 2000)) return 1;   /* channel state in, fence 1 */
    sim_os_log_capture(logbuf, sizeof logbuf);
    return 0;
}

static void stop(struct bringup_chan *bc)
{
    sim_os_log_capture(NULL, 0);
    bringup_chan_close(&core, bc);
    nv50_core_close(&core);
}

/* A method to a subchannel no object is bound to: PFIFO CACHE_ERROR. */
static void test_cache_error(void)
{
    struct bringup_chan bc;
    int r;
    if (start(&bc)) { CHECK(0); return; }
    pb_method1(&bc.pb, 5, 0x0100, 0);   /* NOP on subchannel 5 */
    r = bringup_kick_wait(&core, &bc, 2000);
    printf("faults: cache error: fence %s; model errors %u (EMPTY_SUBCHANNEL %u)\n", r ? "NOT reached" : "reached",
           simgpu_error_count(sim_os_gpu()), errs[SIMGPU_ERR_EMPTY_SUBCHANNEL]);
    printf("%s", logbuf);
    CHECK(errs[SIMGPU_ERR_EMPTY_SUBCHANNEL] == 1);
    /* The method/data words come from 0x90000 + ptr * 8 (nouveau
     * nv04_fifo_intr_cache_error, NV40_PFIFO_CACHE1_METHOD/DATA for
     * card_type >= NV_40). Neither the rnndb snapshot nor the model has that
     * array (README "Not modelled: the PFIFO CACHE"), so the model reads 0
     * there and we can only check the channel. Open question for the card. */
    CHECK(strstr(logbuf, "CACHE_ERROR - ch 1 ") != NULL);
    CHECK(r == 0);   /* acknowledged: the puller drops the method and goes on */
    CHECK(!(nv_rd32(&core, NV_PFIFO_INTR) & NV_PFIFO_INTR_CACHE_ERROR));
    stop(&bc);
}

/* An invalid command word: PFIFO DMA_PUSHER; our policy kills the channel. */
static void test_dma_pusher(void)
{
    struct bringup_chan bc;
    int r;
    if (start(&bc)) { CHECK(0); return; }
    pb_push(&bc.pb, 0x60000000);   /* no command type in IB mode (dma-pusher.rst) */
    r = bringup_kick_wait(&core, &bc, 50);
    printf("faults: dma pusher: fence %s; model errors %u (PB_CMD %u)\n", r ? "not reached" : "REACHED",
           simgpu_error_count(sim_os_gpu()), errs[SIMGPU_ERR_PB_CMD]);
    printf("%s", logbuf);
    CHECK(errs[SIMGPU_ERR_PB_CMD] == 1);
    CHECK(strstr(logbuf, "DMA_PUSHER - ch 1") != NULL);
    CHECK(strstr(logbuf, "(err: INVALID_CMD)") != NULL);
    CHECK(strstr(logbuf, "errored - disabling channel") != NULL);
    CHECK(r != 0 && core.chans[bc.out.chan].errored);
    CHECK(!(nv_rd32(&core, NV_PFIFO_INTR) & NV_PFIFO_INTR_DMA_PUSHER));
    stop(&bc);
}

/* An M2MF write to an unmapped VA: VM fault, PGRAPH TRAP (M2MF). */
static void test_m2mf_fault(void)
{
    struct bringup_chan bc;
    struct nv50_bo *src;
    int r;
    if (start(&bc)) { CHECK(0); return; }
    src = nv50_bo_new_kernel(&core, 4096, 0);
    pb_method1(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, NV50_M2MF_LAYOUT_IN_PITCH);
    pb_method1(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, NV50_M2MF_LAYOUT_OUT_PITCH);
    pb_begin(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
    pb_push(&bc.pb, (u32)(src->gpu >> 32));
    pb_push(&bc.pb, 0);
    pb_begin(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 2);
    pb_push(&bc.pb, (u32)src->gpu);
    pb_push(&bc.pb, 0x1000);   /* VA 0x1000: below every mapping (NV50_VM_SMALL_BASE) */
    pb_begin(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, 4);
    pb_push(&bc.pb, 256);
    pb_push(&bc.pb, 1);
    pb_push(&bc.pb, NV50_M2MF_FORMAT_OUTPUT_INC_1 | NV50_M2MF_FORMAT_INPUT_INC_1);
    pb_push(&bc.pb, 0);
    r = bringup_kick_wait(&core, &bc, 200);
    printf("faults: m2mf to unmapped VA: fence %s; model errors %u (VM_FAULT %u, GR_TRAP %u)\n",
           r ? "not reached" : "reached", simgpu_error_count(sim_os_gpu()), errs[SIMGPU_ERR_VM_FAULT],
           errs[SIMGPU_ERR_GR_TRAP]);
    printf("%s", logbuf);
    CHECK(errs[SIMGPU_ERR_VM_FAULT] >= 1);
    CHECK(strstr(logbuf, "TRAP_M2MF") != NULL);
    CHECK(strstr(logbuf, "fb: trapped write at 1000 on channel 1") != NULL);
    CHECK(strstr(logbuf, "engine 0 [PGRAPH]") != NULL);
    CHECK(!(nv_rd32(&core, NV_PGRAPH_INTR) & 0x00200000));   /* TRAP acknowledged */
    stop(&bc);
}

/* Queue a fence without waiting for it (bringup_kick_wait minus the wait). */
static u32 queue_fence(struct bringup_chan *bc)
{
    u32 first = bc->pb.ib_put, count, seq, cur;
    seq = pb_fence(&bc->pb);
    pb_kick(&bc->pb);
    count = (bc->pb.ib_put + bc->pb.ib_entries - first) % bc->pb.ib_entries;
    CHECK(nv50_chan_submit(&core, bc->out.chan, first, count, &cur) == NV50_OK);
    return seq;
}

static u32 fence_vram(u64 vram_offset)
{
    u32 v;
    memcpy(&v, simgpu_vram(sim_os_gpu(), NULL) + vram_offset, sizeof v);
    return v;
}

/* Teardown with work still queued (not a fault, but the same harness):
 * nv50_chan_destroy waits until PFIFO has consumed it (fifo.c chan_drain,
 * nouveau_channel_idle's job), so the queued fence lands even though the
 * model only runs when the core sleeps. */
static void test_destroy_drains(void)
{
    struct bringup_chan bc;
    u64 fence;
    u32 seq;
    if (start(&bc)) { CHECK(0); return; }
    simgpu_set_autorun(sim_os_gpu(), 0);
    fence = core.chans[bc.out.chan].fence->vram_offset;
    seq = queue_fence(&bc);
    CHECK(fence_vram(fence) != seq);   /* nothing ran yet */
    CHECK(nv50_chan_destroy(&core, bc.out.chan) == NV50_OK);
    bc.out.chan = 0;
    printf("faults: destroy with fence %u queued: fence page reads %u after destroy\n", seq, fence_vram(fence));
    CHECK(fence_vram(fence) == seq);
    CHECK(strstr(logbuf, "not idle") == NULL);
    CHECK(simgpu_error_count(sim_os_gpu()) == 0);
    simgpu_set_autorun(sim_os_gpu(), 1);
    stop(&bc);
}

/* An errored (killed) channel is torn down without waiting, and nothing
 * re-enables it on the way (gr.c cctx_bind leaves it blocked, as
 * nvkm_chan_error/nvkm_chan_allow do). */
static void test_destroy_errored(void)
{
    struct bringup_chan bc;
    u64 fence, t0;
    u32 seq;
    if (start(&bc)) { CHECK(0); return; }
    simgpu_set_autorun(sim_os_gpu(), 0);
    fence = core.chans[bc.out.chan].fence->vram_offset;
    seq = queue_fence(&bc);
    nv50_chan_kill(&core, bc.out.chan);
    watch_reg = NV_PFIFO_CHAN_TABLE(bc.out.chan);
    watch_enables = 0;
    t0 = os_time_us();
    CHECK(nv50_chan_destroy(&core, bc.out.chan) == NV50_OK);
    bc.out.chan = 0;
    printf("faults: destroy of a killed channel: %llu us, fence page %u (queued %u), %u re-enables\n",
           (unsigned long long)(os_time_us() - t0), fence_vram(fence), seq, watch_enables);
    CHECK(os_time_us() - t0 < 100000);   /* no drain wait */
    CHECK(fence_vram(fence) != seq);
    CHECK(watch_enables == 0);
    CHECK(strstr(logbuf, "not idle") == NULL);
    watch_reg = 0;
    simgpu_set_autorun(sim_os_gpu(), 1);
    stop(&bc);
}

int main(void)
{
    test_cache_error();
    test_dma_pusher();
    test_m2mf_fault();
    test_destroy_drains();
    test_destroy_errored();
    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
