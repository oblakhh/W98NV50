/*
 * test_trace.c - records the core's MMIO/instance-memory access sequences
 * over the fake OS layer into raw trace files, one per bring-up step, for
 * comparison with the committed golden traces in core/tests/traces/ (the
 * comparison is `tools/gen/mmt2trace.py check`, run by `make test`;
 * `make gen-traces` rewrites the fixtures). Every access carries the
 * NV_SRC tag of the nouveau line the core ported it from.
 *
 * Output directory: $NV50_TRACE_DIR, default build/traces.
 */
#include "nv50core/core.h"
#include "fake_os.h"
#include "hw/nv50_regs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static struct nv50_core core;
static const char *dir;

static FILE *open_step(const char *name, const char *what)
{
    char path[512];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s.raw", dir, name);
    f = fopen(path, "w");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "# step: %s\n", what);
    fprintf(f, "# fake device: boot0 092a00a2, 0x1540 030f00ff, 64 MiB VRAM, BAR1 256 MiB, BAR3 32 MiB\n");
    fake_trace_open(f);
    return f;
}

static void close_step(FILE *f)
{
    fake_trace_close();
    fclose(f);
}

static void check(int r, const char *what)
{
    if (r != NV50_OK) {
        fprintf(stderr, "FAIL: %s returned %d\n", what, r);
        exit(1);
    }
}

int main(void)
{
    struct nv50_chan_create_in in;
    struct nv50_chan_create_out out;
    FILE *f;

    dir = getenv("NV50_TRACE_DIR");
    if (!dir || !*dir) dir = "build/traces";
    mkdir(dir, 0777);

    fake_configure(NULL);
    fake_log_quiet(1);
    check(nv50_core_open(&core), "nv50_core_open");

    /* nv50_core_init, step by step */
    f = open_step("01-core-early", "card check (reads only), then nvkm_device_init up to the BAR: PMC resets, intr rearm, mc, fb, vram/instmem/mmu setup");
    check(nv50_core_check(&core), "core_check");
    nv50_mc_reset(&core, NV_PMC_ENABLE_PGRAPH | NV_PMC_ENABLE_PGRAPH_CHSW);
    nv50_mc_reset(&core, NV_PMC_ENABLE_PFIFO);
    check(nv50_intr_init(&core), "intr_init");
    nv50_mc_init(&core);
    check(nv50_vram_init(&core), "vram_init");
    check(nv50_instmem_init(&core), "instmem_init");
    check(nv50_fb_init(&core), "fb_init");
    check(nv50_mmu_init(&core), "mmu_init");
    close_step(f);

    fake_bar3_alias(core.im_base);   /* where BAR3 points once the BAR VM is up */

    f = open_step("02-bar-init", "nv50_bar_init: BAR channel, BAR3 VM over instmem, BAR1 VM with the VBE identity window");
    check(nv50_bar_init(&core), "bar_init");
    close_step(f);

    f = open_step("03-fifo-init", "nv50_fifo_init");
    check(nv50_fifo_init(&core), "fifo_init");
    close_step(f);

    f = open_step("04-gr-init", "nv50_gr_init: traps, ctxprog upload, ctxctl, zcull");
    check(nv50_gr_init(&core), "gr_init");
    close_step(f);

    memset(&in, 0, sizeof in);
    in.client_type = NV50_CLIENT_TOOL;
    in.pb_size = 0x10000;
    in.ib_entries = 512;
    f = open_step("05-chan-create", "nv50_chan_create: BOs, instance block, VM join, RAMFC, run list, ctxdmas, PGRAPH context, classes");
    check(nv50_chan_create(&core, &in, 0, &out), "chan_create");
    close_step(f);

    f = open_step("06-chan-destroy", "nv50_chan_destroy");
    check(nv50_chan_destroy(&core, out.chan), "chan_destroy");
    close_step(f);

    nv50_core_close(&core);
    printf("ok (raw traces in %s)\n", dir);
    return 0;
}
