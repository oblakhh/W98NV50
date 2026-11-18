/* SPDX-License-Identifier: MIT */
/* test_simgpu_mmio.c - PMC, PBUS, PTIMER, PFB, PROM, the PRAMIN window,
 * interrupt line semantics, PMC_ENABLE and strict mode. */
#include "sgt.h"

static void test_identity(void)
{
    struct sgt t;
    struct simgpu_config cfg;
    u8 img[4] = { 0x55, 0xaa, 0x7e, 0x01 };
    sgt_open(&t, NULL);
    /* PMC_ID CHIPSET field (rnndb 28:20) */
    CHECK_EQ((simgpu_rd32(t.g, NV_PMC_ID) & NV_PMC_ID_CHIPSET__MASK) >> NV_PMC_ID_CHIPSET__SHIFT, 0x92);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFB_MEM_AMOUNT), 64u << 20);
    CHECK_EQ(simgpu_rd32(t.g, NV_PBUS_HWUNITS_0), 0x130f00ffu);
    /* default PROM: PCI expansion ROM header, checksum 0 */
    CHECK_EQ(simgpu_rd08(t.g, NV_PROM + 0), 0x55);
    CHECK_EQ(simgpu_rd08(t.g, NV_PROM + 1), 0xaa);
    {
        u32 i, sum = 0;
        for (i = 0; i < 512; i++) sum += simgpu_rd08(t.g, NV_PROM + i);
        CHECK_EQ(sum & 0xff, 0);
    }
    simgpu_set_rom(t.g, img, 4);
    CHECK_EQ(simgpu_rd32(t.g, NV_PROM), 0x017eaa55u);
    simgpu_set_rom(t.g, NULL, 16);          /* rejected: image kept */
    CHECK_EQ(simgpu_rd32(t.g, NV_PROM), 0x017eaa55u);
    CHECK_EQ(simgpu_rd32(t.g, NV_PROM + 4), 0);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    simgpu_wr32(t.g, NV_PROM, 1);           /* PROM is read-only */
    CHECK_EQ(simgpu_error_count(t.g), 1);
    sgt_close(&t);

    memset(&cfg, 0, sizeof(cfg));
    cfg.vram_mb = 32;
    cfg.chipset = 0x94;
    cfg.hwunits = 0x1303000fu;
    sgt_open(&t, &cfg);
    CHECK_EQ(simgpu_rd32(t.g, NV_PMC_ID), 0x94u << 20);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFB_MEM_AMOUNT), 32u << 20);
    CHECK_EQ(simgpu_rd32(t.g, NV_PBUS_HWUNITS_0), 0x1303000fu);
    sgt_close(&t);
}

static void test_ptimer(void)
{
    struct sgt t, u;
    u32 lo1, lo2, hi;
    sgt_open(&t, NULL);
    sgt_open(&u, NULL);
    /* deterministic: the same access sequence reads the same times */
    lo1 = simgpu_rd32(t.g, NV_PTIMER_TIME_LOW);
    lo2 = simgpu_rd32(u.g, NV_PTIMER_TIME_LOW);
    CHECK_EQ(lo1, lo2);
    CHECK_EQ(lo1 & 0x1f, 0);                /* ptimer.rst: bits 0-4 always 0 */
    CHECK(simgpu_rd32(t.g, NV_PTIMER_TIME_LOW) > lo1);
    simgpu_set_time_step(t.g, 0);
    simgpu_advance(t.g, 0x100000000ull);
    hi = simgpu_rd32(t.g, NV_PTIMER_TIME_HIGH);
    CHECK_EQ(hi, 1);
    CHECK_EQ(simgpu_time_ns(t.g) >> 32, 1);
    /* writing the time */
    simgpu_wr32(t.g, NV_PTIMER_TIME_HIGH, 0);
    simgpu_wr32(t.g, NV_PTIMER_TIME_LOW, 0x1000);
    CHECK_EQ(simgpu_rd32(t.g, NV_PTIMER_TIME_LOW), 0x1000);
    /* alarm: INTR.ALARM when TIME_LOW reaches ALARM; PMC line 20 only
     * with INTR_EN; the INTx line only with PMC INTR_EN_HOST.HARDWARE */
    simgpu_wr32(t.g, NV_PTIMER_ALARM, 0x3000);
    /* the 2^32 ns jump above passed the default ALARM 0 */
    CHECK_EQ(simgpu_rd32(t.g, NV_PTIMER_INTR), NV_PTIMER_INTR_ALARM);
    simgpu_wr32(t.g, NV_PTIMER_INTR, NV_PTIMER_INTR_ALARM);
    simgpu_advance(t.g, 0x1000);
    CHECK_EQ(simgpu_rd32(t.g, NV_PTIMER_INTR), 0);
    simgpu_advance(t.g, 0x1000);
    CHECK_EQ(simgpu_rd32(t.g, NV_PTIMER_INTR), NV_PTIMER_INTR_ALARM);
    CHECK_EQ(simgpu_rd32(t.g, NV_PMC_INTR_HOST) & NV_PMC_INTR_HOST_PTIMER, 0);
    simgpu_wr32(t.g, NV_PTIMER_INTR_EN, NV_PTIMER_INTR_EN_ALARM);
    CHECK_EQ(simgpu_rd32(t.g, NV_PMC_INTR_HOST), NV_PMC_INTR_HOST_PTIMER);
    CHECK_EQ(simgpu_irq_line(t.g), 0);
    CHECK_EQ(simgpu_rd32(t.g, NV_PMC_INTR_LN_HOST), 1);     /* pmc.rst: 1 = inactive */
    simgpu_wr32(t.g, NV_PMC_INTR_EN_HOST, NV_PMC_INTR_EN_HOST_HARDWARE);
    CHECK_EQ(simgpu_irq_line(t.g), 1);
    CHECK_EQ(simgpu_rd32(t.g, NV_PMC_INTR_LN_HOST), 0);
    simgpu_wr32(t.g, NV_PMC_INTR_HOST, 0xffffffffu);        /* bits 0-30 read-only: stays */
    CHECK_EQ(simgpu_irq_line(t.g), 1);
    simgpu_wr32(t.g, NV_PTIMER_INTR, NV_PTIMER_INTR_ALARM); /* write 1 to clear */
    CHECK_EQ(simgpu_rd32(t.g, NV_PTIMER_INTR), 0);
    /* the PMC software interrupt is bit 31 and needs enable bit 1 */
    simgpu_wr32(t.g, NV_PMC_INTR_HOST, NV_PMC_INTR_HOST_SOFTWARE);
    CHECK_EQ(simgpu_rd32(t.g, NV_PMC_INTR_HOST), NV_PMC_INTR_HOST_SOFTWARE);
    CHECK_EQ(simgpu_irq_line(t.g), 0);
    simgpu_wr32(t.g, NV_PMC_INTR_EN_HOST, NV_PMC_INTR_EN_HOST_SOFTWARE);
    CHECK_EQ(simgpu_irq_line(t.g), 1);
    simgpu_wr32(t.g, NV_PMC_INTR_HOST, 0);
    CHECK_EQ(simgpu_irq_line(t.g), 0);
    /* PBUS USER interrupt -> PMC bit 28 */
    simgpu_wr32(t.g, NV_PMC_INTR_EN_HOST, NV_PMC_INTR_EN_HOST_HARDWARE);
    simgpu_wr32(t.g, NV_PBUS_INTR_EN, NV_PBUS_INTR_EN_USER);
    simgpu_wr32(t.g, NV_PBUS_INTR_USER0_TRIGGER, 1);
    CHECK_EQ(simgpu_rd32(t.g, NV_PMC_INTR_HOST), NV_PMC_INTR_HOST_PBUS);
    CHECK_EQ(simgpu_irq_line(t.g), 1);
    simgpu_wr32(t.g, NV_PBUS_INTR, NV_PBUS_INTR_USER);
    CHECK_EQ(simgpu_irq_line(t.g), 0);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    sgt_close(&t);
    sgt_close(&u);
}

static void test_pramin(void)
{
    struct sgt t;
    sgt_open(&t, NULL);
    /* NV_PBUS_HOST_MEM_PMEM: OFFSET = address >> 16, target VRAM */
    simgpu_wr32(t.g, NV_PBUS_HOST_MEM_PMEM, 0x100000u >> 16);
    simgpu_wr32(t.g, NV_PMEM + 0x1234, 0xcafef00du);
    CHECK_EQ(vrd(&t, 0x101234), 0xcafef00du);
    vwr(&t, 0x1ffffc, 0x11223344u);
    CHECK_EQ(simgpu_rd32(t.g, NV_PMEM + 0xffffc), 0x11223344u);
    CHECK_EQ(simgpu_rd08(t.g, NV_PMEM + 0xffffd), 0x33);
    simgpu_wr08(t.g, NV_PMEM + 0xffffc, 0x99);
    CHECK_EQ(vrd(&t, 0x1ffffc), 0x11223399u);
    /* moving the window */
    simgpu_wr32(t.g, NV_PBUS_HOST_MEM_PMEM, 0x1f0000u >> 16);
    CHECK_EQ(simgpu_rd32(t.g, NV_PMEM + 0xfffc), 0x11223399u);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    /* rule 6: PRAMIN writes into the first 256K or the last 1M */
    simgpu_wr32(t.g, NV_PBUS_HOST_MEM_PMEM, 0);
    CHECK_EQ(simgpu_rd32(t.g, NV_PMEM + 0x100), 0);         /* reading is fine */
    CHECK_EQ(simgpu_error_count(t.g), 0);
    simgpu_wr32(t.g, NV_PMEM + 0x100, 1);
    CHECK_EQ(simgpu_error_count(t.g), 1);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_VBIOS_VRAM), 1);
    simgpu_wr32(t.g, NV_PBUS_HOST_MEM_PMEM, (u32)((t.vram_size - 0x100000) >> 16));
    simgpu_wr32(t.g, NV_PMEM + 0x10, 1);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_VBIOS_VRAM), 2);
    /* beyond VRAM */
    simgpu_wr32(t.g, NV_PBUS_HOST_MEM_PMEM, (u32)(t.vram_size >> 16));
    CHECK_EQ(simgpu_rd32(t.g, NV_PMEM), 0);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_VRAM_RANGE), 1);
    /* sysram target through a registered range */
    {
        static u32 host[1024];
        CHECK_EQ(simgpu_sysmem_add(t.g, 0x7f000000ull, host, sizeof(host)), 0);
        CHECK(simgpu_sysmem_add(t.g, 0x7f000800ull, host, 16) != 0);     /* overlap */
        simgpu_wr32(t.g, NV_PBUS_HOST_MEM_PMEM, (0x7f000000u >> 16) | NV_PBUS_HOST_MEM_PMEM_TARGET_SYSRAM);
        simgpu_wr32(t.g, NV_PMEM + 8, 0xabcdef01u);
        CHECK_EQ(host[2], 0xabcdef01u);
        simgpu_sysmem_remove(t.g, 0x7f000000ull);
        simgpu_wr32(t.g, NV_PMEM + 8, 1);
        CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_SYSMEM_UNMAPPED), 1);
    }
    sgt_close(&t);
}

static void test_enable_strict(void)
{
    struct sgt t;
    struct simgpu_config cfg;
    sgt_open(&t, NULL);
    simgpu_wr32(t.g, NV_PFIFO_INTR_EN, 0x1234);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_INTR_EN), 0x1234);
    /* PMC_ENABLE: disabling resets the engine; while off, accesses are errors */
    simgpu_wr32(t.g, NV_PMC_ENABLE, simgpu_rd32(t.g, NV_PMC_ENABLE) & ~NV_PMC_ENABLE_PFIFO);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_INTR_EN), 0);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_MMIO_DISABLED), 1);
    simgpu_wr32(t.g, NV_PMC_ENABLE, simgpu_rd32(t.g, NV_PMC_ENABLE) | NV_PMC_ENABLE_PFIFO);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_INTR_EN), 0);
    CHECK_EQ(simgpu_error_count(t.g), 1);
    /* unaligned */
    simgpu_rd32(t.g, 0x1002);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_MMIO_ALIGN), 1);
    /* non-strict: unknown registers are plain storage */
    simgpu_wr32(t.g, 0x00a000, 5);
    CHECK_EQ(simgpu_rd32(t.g, 0x00a000), 5);
    CHECK_EQ(simgpu_error_count(t.g), 2);
    sgt_close(&t);

    memset(&cfg, 0, sizeof(cfg));
    cfg.strict = 1;
    sgt_open(&t, &cfg);
    simgpu_wr32(t.g, 0x00a000, 5);
    simgpu_rd32(t.g, 0x00a000);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_MMIO_UNMODELLED), 2);
    simgpu_rd32(t.g, NV_PGRAPH_DEBUG_3);    /* inside a modelled unit: fine */
    CHECK_EQ(simgpu_error_count(t.g), 2);
    sgt_close(&t);
}

static void test_events(void)
{
    struct sgt t;
    u32 seq0;
    sgt_open(&t, NULL);
    simgpu_observe(t.g, NULL, NULL);
    simgpu_rd32(t.g, NV_PMC_ID);
    t.nev = 0;
    simgpu_observe(t.g, sgt_observer, &t);
    simgpu_wr32(t.g, NV_PROM, 0);           /* MMIO_WR (filtered) + ERROR */
    CHECK_EQ(t.nev, 1);
    CHECK_EQ(t.ev[0].kind, SIMGPU_EV_ERROR);
    CHECK_EQ(t.ev[0].a, SIMGPU_ERR_MMIO_READONLY);
    CHECK(t.ev[0].what != NULL);
    CHECK(simgpu_last_error(t.g) == t.ev[0].what);
    seq0 = t.ev[0].seq;
    simgpu_wr32(t.g, NV_PROM, 0);
    CHECK_EQ(t.ev[1].seq, seq0 + 2);        /* the MMIO_WR event in between */
    sgt_close(&t);
}

int main(void)
{
    test_identity();
    test_ptimer();
    test_pramin();
    test_enable_strict();
    test_events();
    if (sgt_fails) {
        fprintf(stderr, "%d check(s) failed\n", sgt_fails);
        return 1;
    }
    printf("ok\n");
    return 0;
}
