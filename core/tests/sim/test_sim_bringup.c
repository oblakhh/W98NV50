/* SPDX-License-Identifier: MIT */
/*
 * test_sim_bringup.c - integration: the real core (built with
 * NV50_OS_MMIO_FUNCS, core/os/sim_os.c) against the independently written
 * device model tools/simgpu, running the same checks as nv50tool init,
 * chan-test, fill-test and copy-test, plus checks on model state the core
 * cannot see. Passes only with simgpu_error_count() == 0; every model
 * warning is printed and must be one explained in docs/hw/bringup.md.
 */
#include "nv50core/core.h"
#include "bringup.h"
#include "os/sim_os.h"
#include "simgpu.h"
#include "../ctxprog/gr_ctxprog_nv92_tpc8.h"   /* nouveau's program for the model's mask */
#include "nv50_classes.h"
#include "hw/nv50_regs.h"
#include <stdio.h>
#include <string.h>

static struct nv50_core core;
static int fails;
#define CHECK(cond) do { if (!(cond)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

/* Warnings the core is known to trigger, each explained in
 * docs/hw/bringup.md "simgpu warnings". Anything else fails the test. */
static u32 warn_by_code[32], err_by_code[32], explained_ctx, explained_limit;

/* 1. nouveau's engine-context entry, fifo/g84.c g84_ectx_bind: word 3 =
 * upper_32_bits(limit) << 24 | lower_32_bits(start). The model decodes
 * word 3 as documented and warns twice per context bind. Kept on purpose.
 * 2. The M2MF notifier write (16 bytes at DMA_NOTIFY + 0x10) ends on the
 * last byte of the 32-byte notifier ctxdma, whose limit is start + size - 1
 * as nouveau_abi16.c writes it; the model warns because g80-vm.rst reads
 * the limit as exclusive. Allowed only for the notifier object (limit low
 * bits = 0x100 + 32 - 1 in the fence page). Both: docs/hw/bringup.md
 * "simgpu warnings". */
static int explained_warning(const struct simgpu_event *e)
{
    if (e->a != SIMGPU_ERR_DOC_AMBIGUOUS || !e->what) return 0;
    if (strstr(e->what, "DMA object word 3 has bits 8..23 set") ||
        strstr(e->what, "PGRAPH engine context limit (as documented)")) {
        explained_ctx++;
        return 1;
    }
    if (strstr(e->what, "access ends on the DMA object limit byte") &&
        (e->c & 0xfff) == ((NV50_NOTIFY_OFFSET + NV50_NOTIFY_SIZE - 1) & 0xfff)) {
        explained_limit++;
        return 1;
    }
    return 0;
}

static void observer(void *ctx, const struct simgpu_event *e)
{
    (void)ctx;
    if (e->kind == SIMGPU_EV_WARN && explained_warning(e))
        return;
    if (e->kind == SIMGPU_EV_WARN || e->kind == SIMGPU_EV_ERROR) {
        u32 *tab = e->kind == SIMGPU_EV_WARN ? warn_by_code : err_by_code;
        if (tab[e->a % 32]++ < 3)
            printf("  model %s %u (%s) b=%08x c=%08x d=%08x [core at %s]\n",
                   e->kind == SIMGPU_EV_WARN ? "WARN" : "ERROR", e->a, e->what ? e->what : "",
                   e->b, e->c, e->d, sim_os_trace_src() ? sim_os_trace_src() : "-");
    }
}

static void check_physical(void)
{
    struct simgpu *g = sim_os_gpu();
    const u32 *code;
    u32 len, i, n = 0;
    u64 vsize;
    u8 *vram = simgpu_vram(g, &vsize);

    /* the model holds exactly nouveau's program for its mask: the core
     * generated it (core/grctx_nv50.c) */
    code = simgpu_ctxprog(g, &len);
    CHECK(len == NV92_TPC8_CTXPROG_LEN);
    for (i = 0; i < len && i < NV92_TPC8_CTXPROG_LEN; i++)
        if (code[i] != nv92_tpc8_ctxprog[i]) n++;
    CHECK(n == 0);
    printf("integration: model's ctxprog code RAM = nv92_tpc8_ctxprog[] (%u words, %u differ)\n", len, n);

    /* rule 6: nothing of ours in the VBIOS-owned range (the model would
     * also have counted a GPU-side write there as an error) */
    CHECK(core.im_base + core.im_size <= vsize - (1u << 20));
    (void)vram;
}

/* The card's BAR3 (32 MiB, docs/hw/display.md "Framebuffer address") and
 * enough VRAM for the largest carve-out: BAR3 [0, 16 MiB) is instance
 * memory and BAR3 + 16 MiB + x is VRAM x, read and written through the
 * model's BAR window, which follows the BAR VM's page tables as the model
 * walks them (tools/simgpu/vm.c sg_bar_remap), not as the core wrote them.
 * Then the channel and fill tests on that layout. */
static int bar3_vbe_alias(void)
{
    static const u32 offs[] = { 0x000000, 0x040000, 0x100000, 0x7ff000, 0xdfeff8, 0xfffff8 };
    struct simgpu_config sc;
    struct simgpu *g;
    u8 *vram;
    u64 vsize;
    u32 k, bad = 0;
    int r;

    memset(&sc, 0, sizeof sc);
    sc.vram_mb = 512;
    sc.bar3_mb = 32;
    sim_os_configure(&sc);
    if (nv50_core_open(&core) != NV50_OK) { printf("open (BAR3 32 MiB) failed\n"); return 1; }
    g = sim_os_gpu();
    simgpu_set_log(g, 0);
    simgpu_observe(g, observer, NULL);
    r = bringup_init(&core);
    CHECK(r == 0);
    if (r) { nv50_core_close(&core); return r; }
    vram = simgpu_vram(g, &vsize);
    CHECK(core.im_size == (16u << 20) && core.bar3_vbe == (16u << 20));
    CHECK(core.im_base + core.im_size <= vsize - (1u << 20));
    for (k = 0; k < NV_ARRAY_SIZE(offs); k++) {
        u32 x = offs[k], *v = (u32 *)(vram + x), want = 0xa11a5000u + k;
        if (x >= (256u << 10)) *v = want;          /* VRAM's first 256 KiB: read only (rule 6) */
        else want = *v;
        if (os_rd32(&core.bar3, NV50_BAR3_VBE_OFFSET + x) != want) bad++;
        if (x >= (256u << 10)) {
            os_wr32(&core.bar3, NV50_BAR3_VBE_OFFSET + x + 4, ~want);
            if (v[1] != ~want) bad++;
        }
    }
    /* the carve-out's ends, through BAR3 [0, im_size) */
    if (os_rd32(&core.bar3, 0) != *(u32 *)(vram + core.im_base)) bad++;
    if (os_rd32(&core.bar3, (u32)core.im_size - 4) != *(u32 *)(vram + core.im_base + core.im_size - 4)) bad++;
    printf("integration: BAR3 32 MiB: instance memory %llu KiB at VRAM %llx = BAR3 [0, %llu KiB), "
           "BAR3 + 16 MiB + x = VRAM x at %u offsets: %s\n", (unsigned long long)(core.im_size >> 10),
           (unsigned long long)core.im_base, (unsigned long long)(core.im_size >> 10), NV_ARRAY_SIZE(offs),
           bad ? "WRONG" : "ok");
    CHECK(bad == 0);
    r |= bringup_chan_test(&core);
    r |= bringup_fill_test(&core);
    CHECK(r == 0);
    CHECK(simgpu_error_count(g) == 0);
    nv50_core_close(&core);
    return r || bad;
}

int main(void)
{
    struct simgpu *g;
    u32 errors, warns, i;
    int r = 0;

    sim_os_configure(NULL);   /* model defaults: NV92, 64 MiB, HWUNITS 0x130f00ff, BAR3 16 MiB */
    if (nv50_core_open(&core) != NV50_OK) { printf("open failed\n"); return 1; }
    g = sim_os_gpu();
    simgpu_set_log(g, 0);
    simgpu_observe(g, observer, NULL);
    printf("integration: PMC_BOOT_0 %08x, 0x1540 %08x (ctxprog units ok: %s)\n", core.boot0,
           nv_rd32(&core, NV_PBUS_HWUNITS_0), nv92_tpc8_ctxprog_units_ok(nv_rd32(&core, NV_PBUS_HWUNITS_0)) ? "yes" : "NO");

    r |= bringup_init(&core);
    CHECK(r == 0);
    if (!r) {
        check_physical();
        r |= bringup_chan_test(&core);
        r |= bringup_fill_test(&core);
        r |= bringup_copy_test(&core);
        r |= bringup_sysmem_test(&core);
        /* several channels at once, then a round trip on each */
        {
            struct bringup_chan bc[3];
            for (i = 0; i < 3; i++) r |= bringup_chan_open(&core, &bc[i]);
            for (i = 0; i < 3; i++) r |= bringup_kick_wait(&core, &bc[i], 2000);
            for (i = 3; i-- > 0; ) bringup_chan_close(&core, &bc[i]);
            printf("integration: 3 concurrent channels, one fence round trip each: %s\n", r ? "FAILED" : "ok");
        }
    }
    CHECK(r == 0);
    /* VA reuse: a channel's pushbuffer VA comes back for a new channel
     * whose pushbuffer lives elsewhere in VRAM (a filler BO took the old
     * pages). Engine TLBs that were not flushed would still translate the
     * VA to the old pages (the model keeps stale per-engine TLBs,
     * g80-vm.rst "TLB flushes"). */
    if (!r) {
        struct bringup_chan a, b;
        u64 filler = 0;
        gpu_addr va_a, ib_a;
        u64 vram_a;
        r |= bringup_chan_open(&core, &a);
        r |= bringup_kick_wait(&core, &a, 2000);
        va_a = a.out.pb_gpu;
        ib_a = a.out.ib_gpu;
        vram_a = core.chans[a.out.chan].pb->vram_offset;
        bringup_chan_close(&core, &a);
        /* take A's VRAM, not its VAs: a raw heap reservation */
        CHECK(vram_alloc(&core.vram, 1u << 20, 4096, &filler) == NV50_OK);
        /* and clear it, so a stale translation reads zeros, not A's old
         * (valid) commands */
        memset(simgpu_vram(g, NULL) + filler, 0, 1u << 20);
        r |= bringup_chan_open(&core, &b);
        printf("integration: VA reuse: pushbuffer VA %llx -> VRAM %llx, then VRAM %llx (filler at %llx)\n",
               (unsigned long long)va_a, (unsigned long long)vram_a,
               (unsigned long long)core.chans[b.out.chan].pb->vram_offset,
               (unsigned long long)filler);
        CHECK(b.out.pb_gpu == va_a && b.out.ib_gpu == ib_a && core.chans[b.out.chan].pb->vram_offset != vram_a);
        r |= bringup_kick_wait(&core, &b, 2000);
        printf("integration: VA reuse round trip: %s\n", r ? "FAILED" : "ok");
        bringup_chan_close(&core, &b);
        vram_free(&core.vram, filler);
    }
    CHECK(r == 0);
    errors = simgpu_error_count(g);
    warns = simgpu_warn_count(g);
    printf("integration: simgpu errors %u, warnings %u (explained: %u engine-context word 3, %u notifier limit byte)\n",
           errors, warns, explained_ctx, explained_limit);
    CHECK(errors == 0);
    for (i = 0; i < 32; i++)
        if (warn_by_code[i]) {
            printf("integration: unexplained model warning code %u (%u times)\n", i, warn_by_code[i]);
            fails++;
        }
    nv50_core_close(&core);
    r = bar3_vbe_alias();
    for (i = 0; i < 32; i++)
        if (warn_by_code[i]) {
            printf("integration: unexplained model warning code %u (%u times) with BAR3 32 MiB\n", i, warn_by_code[i]);
            fails++;
        }
    CHECK(r == 0);
    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
