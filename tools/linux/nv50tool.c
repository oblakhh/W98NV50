/*
 * nv50tool - Linux user-space driver for bring-up over VFIO.
 *
 *   nv50tool info               open the card, print BOOT0/chipset/VRAM (phase 0 gate)
 *   nv50tool peek <off> [n]     read n (default 1) registers from BAR0
 *   nv50tool poke <off> <val>   write a register (dangerous)
 *   nv50tool dump <file>        dump the PMC/PBUS/PFIFO/PGRAPH/PFB ranges to a text file
 *                               in the same format as the nouveau dumps in ref/dumps/
 *   nv50tool rom <file>         save the 64 KB VBIOS shadow at PROM to a file
 *   nv50tool vram-test          allocate, write, read back through BAR1 (bo.c, no GPU engines)
 *   nv50tool init               full bring-up through PGRAPH (nv50_core_init), print a summary
 *   nv50tool chan-test          init, create a channel, bind M2MF/2D/3D, three fence round trips
 *   nv50tool fill-test          init, NV50_2D solid rectangle into a VRAM BO, read back via BAR1
 *   nv50tool copy-test          init, M2MF linear copy between VRAM BOs, compare via BAR1
 *
 * The phase-1 commands are ports of nouveau's bring-up, from source and
 * unverified on hardware; run them per docs/hw/bringup.md, not blind.
 *
 * --force (anywhere on the command line): init and the tests normally
 * refuse, before writing anything, unless the card is chipset 0x92 with a
 * 0x1540 unit mask the committed context program accepts
 * (nv50_core_check). --force logs the mismatch and brings up MC, FB, MMU,
 * BARs and PFIFO anyway; PGRAPH init still refuses.
 * NV50_DEBUG=1 turns on debug logging.
 */
#include "nv50core/core.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_regs_extra.h"
#include "bringup.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct nv50_core core;

static int cmd_info(void)
{
    struct nv50_info inf;
    nv50_core_get_info(&core, &inf);
    printf("api_version  %u\n", inf.api_version);
    printf("boot0        %08x  (chipset NV%02x)\n", inf.boot0, inf.chipset);
    printf("vram         %llu MB (usable %llu MB)\n",
           (unsigned long long)(inf.vram_size >> 20), (unsigned long long)(inf.vram_usable >> 20));
    printf("bar1         %u MB\n", inf.bar1_size >> 20);
    printf("ptimer       %08x%08x\n", nv_rd32(&core, NV_PTIMER_TIME_HIGH), nv_rd32(&core, NV_PTIMER_TIME_LOW));
    printf("pmc_enable   %08x\n", nv_rd32(&core, NV_PMC_ENABLE));
    return inf.chipset == NV_CHIPSET_G92 ? 0 : 2;
}

static int cmd_peek(int argc, char **argv)
{
    u32 off, n = 1, i;
    if (argc < 1) return 2;
    off = (u32)strtoul(argv[0], NULL, 16);
    if (argc > 1) n = (u32)strtoul(argv[1], NULL, 0);
    for (i = 0; i < n; i++)
        printf("%06x: %08x\n", off + i * 4, nv_rd32(&core, off + i * 4));
    return 0;
}

static int cmd_poke(int argc, char **argv)
{
    if (argc < 2) return 2;
    nv_wr32(&core, (u32)strtoul(argv[0], NULL, 16), (u32)strtoul(argv[1], NULL, 16));
    return 0;
}

struct range { const char *name; u32 start, len; };

static int cmd_dump(int argc, char **argv)
{
    static const struct range ranges[] = {
        { "PMC",     0x000000, 0x001000 },
        { "PBUS",    0x001000, 0x001000 },
        { "PFIFO",   0x002000, 0x002000 },
        { "PTIMER",  0x009000, 0x001000 },
        { "PFB",     0x100000, 0x001000 },
        { "PGRAPH",  0x400000, 0x010000 },
        { "PDISPLAY",0x610000, 0x010000 },
    };
    FILE *f;
    u32 r, i;
    if (argc < 1) return 2;
    f = fopen(argv[0], "w");
    if (!f) { perror(argv[0]); return 1; }
    fprintf(f, "# nv50tool dump, boot0 %08x\n", core.boot0);
    for (r = 0; r < NV_ARRAY_SIZE(ranges); r++) {
        fprintf(f, "# %s\n", ranges[r].name);
        for (i = 0; i < ranges[r].len; i += 4)
            fprintf(f, "%06x %08x\n", ranges[r].start + i, nv_rd32(&core, ranges[r].start + i));
    }
    fclose(f);
    return 0;
}

static int cmd_rom(int argc, char **argv)
{
    FILE *f;
    u32 i;
    if (argc < 1) return 2;
    f = fopen(argv[0], "wb");
    if (!f) { perror(argv[0]); return 1; }
    /* 64 KB is the VBIOS image size this tool has always dumped; the PROM
     * window itself is NV_PROM__LEN (1 MB) long. */
    for (i = 0; i < 0x10000u; i++) fputc(os_rd08(&core.bar0, NV_PROM + i), f);
    fclose(f);
    /* nouveau (bios/shadowrom.c nvbios_prom_init) clears bit 0 of PCI
     * config 0x50 (nvkm_pci_rom_shadow) before reading PROM; if the file
     * starts with 00 00 instead of 55 aa, fall
     * back to /sys/bus/pci/devices/.../rom as docs/SETUP.md describes. */
    return 0;
}

static int cmd_vram_test(void)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    u32 i, bad = 0;
    volatile u32 *p;
    int r;

    /* Heap only: no instmem, no VM, so BAR1 is still the linear VBE window
     * and the heap starts above the VBE framebuffer (bo.c nv50_vram_init). */
    r = nv50_vram_init(&core);
    if (r) { fprintf(stderr, "heap init failed\n"); return 1; }

    memset(&in, 0, sizeof in);
    in.size = 1 << 20;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.flags = NV50_BO_FLAG_CPU_MAP;
    if ((r = nv50_bo_alloc(&core, &in, 0, &out)) != NV50_OK || !out.cpu_lin) {
        fprintf(stderr, "bo alloc failed: %d\n", r);
        return 1;
    }
    p = (volatile u32 *)nv50_bo_lookup(&core, out.handle)->cpu;
    for (i = 0; i < (1u << 20) / 4; i++) p[i] = i * 0x9e3779b9u;
    for (i = 0; i < (1u << 20) / 4; i++) if (p[i] != i * 0x9e3779b9u) bad++;
    printf("vram-test: 1 MB at VRAM %llx via BAR1: %u mismatches\n", (unsigned long long)out.vram_offset, bad);
    nv50_bo_free(&core, out.handle, 0, 0);
    return bad ? 1 : 0;
}

int main(int argc, char **argv)
{
    int r, i, j, force = 0;
    for (i = j = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--force")) force = 1;
        else argv[j++] = argv[i];
    }
    argc = j;
    if (argc < 2) {
        fprintf(stderr, "usage: nv50tool [--force] info|peek|poke|dump|rom|vram-test|init|chan-test|fill-test|copy-test|sysmem-test|stress ...\n");
        return 2;
    }
    if (getenv("NV50_DEBUG")) os_log_set_level(OS_LOG_DBG);
    if ((r = nv50_core_open(&core)) != NV50_OK) {
        fprintf(stderr, "core open failed (%d)\n", r);
        return 1;
    }
    core.force_init = force ? NV_TRUE : NV_FALSE;
    if      (!strcmp(argv[1], "info"))      r = cmd_info();
    else if (!strcmp(argv[1], "peek"))      r = cmd_peek(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "poke"))      r = cmd_poke(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "dump"))      r = cmd_dump(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "rom"))       r = cmd_rom(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "vram-test")) r = cmd_vram_test();
    else if (!strcmp(argv[1], "init"))      r = bringup_init(&core);
    else if (!strcmp(argv[1], "chan-test")) r = bringup_init(&core) || bringup_chan_test(&core);
    else if (!strcmp(argv[1], "fill-test")) r = bringup_init(&core) || bringup_fill_test(&core);
    else if (!strcmp(argv[1], "copy-test")) r = bringup_init(&core) || bringup_copy_test(&core);
    else if (!strcmp(argv[1], "sysmem-test")) r = bringup_init(&core) || bringup_sysmem_test(&core);
    else if (!strcmp(argv[1], "stress"))
        /* stress [seconds=60] [seed=1] [faults=1] */
        r = bringup_init(&core) ||
            bringup_stress(&core, argc > 2 ? (u32)strtoul(argv[2], NULL, 0) : 60,
                           0, argc > 3 ? (u32)strtoul(argv[3], NULL, 0) : 1,
                           argc > 4 ? atoi(argv[4]) : 1);
    else { fprintf(stderr, "unknown command %s\n", argv[1]); r = 2; }
    nv50_core_close(&core);
    return r;
}
