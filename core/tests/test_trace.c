/* SPDX-License-Identifier: MIT */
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
/* The default fake device, or the one given by NV50_TRACE_VRAM_MB,
 * NV50_TRACE_BOOT0, NV50_TRACE_UNITS (hex): with the real card's values the
 * traces become directly comparable with a nouveau mmiotrace of that card
 * (VRAM-size-dependent addresses line up). The committed golden traces use
 * the defaults, and the set in traces/nv92-tpc7/ the BOOT0 and 0x1540 of
 * the 7-TPC chip (the Makefile's TRACE_NV92_TPC7). */
static struct fake_cfg fc = { 0x092a00a2, 0x030f00ff, 64, 256, 32, 1 };

static void card_from_env(void)
{
    const char *e;
    if ((e = getenv("NV50_TRACE_VRAM_MB")) && *e) fc.vram_mb = (u32)strtoul(e, NULL, 0);
    if ((e = getenv("NV50_TRACE_BOOT0")) && *e) fc.boot0 = (u32)strtoul(e, NULL, 16);
    if ((e = getenv("NV50_TRACE_UNITS")) && *e) fc.units = (u32)strtoul(e, NULL, 16);
}

static FILE *open_step(const char *name, const char *what)
{
    char path[512];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s.raw", dir, name);
    f = fopen(path, "w");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "# step: %s\n", what);
    fprintf(f, "# fake device: boot0 %08x, 0x1540 %08x, %u MiB VRAM, BAR1 %u MiB, BAR3 %u MiB\n",
            (unsigned)fc.boot0, (unsigned)fc.units, (unsigned)fc.vram_mb, (unsigned)fc.bar1_mb, (unsigned)fc.bar3_mb);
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

    card_from_env();
    fake_configure(&fc);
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
