/* SPDX-License-Identifier: MIT */
/*
 * nv50tool - Linux user-space driver for bring-up over VFIO.
 *
 *   nv50tool info               open the card, print BOOT0/chipset/VRAM (phase 0 gate)
 *   nv50tool peek <off> [n]     read n (default 1) registers from BAR0
 *   nv50tool poke <off> <val>   write a register (dangerous)
 *   nv50tool dump <file>        dump the PMC/PBUS/PFIFO/PGRAPH/PFB ranges to a text file
 *                               in the same format as the nouveau dumps in ref/dumps/
 *   nv50tool rom <file>         save the 64 KB VBIOS shadow at PROM to a file
 *   nv50tool report [--out DIR] [/FUSE /BARSIZE /DACSENSE /I2C /EDID | /DEEP]
 *                               the card-information package (tools/cardinfo/README.md) into
 *                               DIR/NV50INFO/ and DIR/NV50INFO.ZIP: the card opened read-only
 *                               (no nv50_core_open), the register whitelist, PROM, the decoded
 *                               tables; the writes are the switches' and config 0x50 around
 *                               the PROM read when its bit 0 is set (report_vfio.c)
 *   nv50tool vram-test          allocate, write, read back through BAR1 (bo.c, no GPU engines)
 *   nv50tool vbe-fb             read only: where the VBE modes' PhysBasePtr (BAR3 + 16 MiB) points, before
 *                               init (BAR1/BAR3 linear, the VBIOS's state) and after it (BAR3 a VM: the
 *                               carve-out below 16 MiB, the VBE alias of VRAM 0 above): 4096 words at six
 *                               offsets against VRAM through BAR1 and, where the carve-out reaches that far,
 *                               against instance memory through the PRAMIN window (docs/hw/display.md
 *                               "Framebuffer address")
 *   nv50tool storm-state        test only: leaves a BAR fault pending with PMC_INTR_EN = 1 and the BARs in VM
 *                               mode, no fini (the frozen-boot reproduction; undo with disp-init before the
 *                               host's line has no handler for long)
 *   nv50tool init               PTHERM's thermal input as the VBIOS's GPIO table describes it
 *                               (nv50_therm_event_init, the GeForce 8800 GT's halved core clock), then
 *                               the full bring-up through PGRAPH (nv50_core_init), print a summary
 *   nv50tool chan-test          init, create a channel, bind M2MF/2D/3D, three fence round trips
 *   nv50tool fill-test          init, NV50_2D solid rectangle into a VRAM BO, read back via BAR1
 *   nv50tool copy-test          init, M2MF linear copy between VRAM BOs, compare via BAR1
 *   nv50tool sysmem-test        init, M2MF through host memory and a pushbuffer in host memory
 *   nv50tool hold-probe         the core lock's hold times: init, a channel created, fenced, destroyed;
 *                               a channel stuck on a semaphore acquire destroyed (and one beside it);
 *                               then the next channel's chan-test and fill-test
 *   nv50tool destroy-probe      a channel destroyed while PGRAPH runs ~800 ms of M2MF copies of it with
 *                               no fence waited for: when its last write lands, the next channel
 *   nv50tool stress [s] [seed] [faults]  init, then worker channels with fills, blits, copies
 *                               and fence bursts checked against a CPU reference, BO and channel
 *                               churn and (faults=1, default) injected faults, for s seconds
 *                               (default 60) or until the first failure (stress.c); the GPU's sensor
 *                               (and an ADT7473's readings) every report, a stop at STRESS_TEMP_MAX C
 *                               (default 95)
 *   nv50tool therm [auto|fixed N|vbios] [s]  fan mode (core's therm: auto curve, N percent, or
 *                               the VBIOS's control), then temperature and fan every 0.5 s for s seconds
 *   nv50tool fanctl [--rom f] [vbios] [s]  the board's own fan controller (an ADT7473 the VBIOS's
 *                               external-device table names, the GeForce 8800 GT): the VBIOS's thermal
 *                               table, fan GPIO and external devices, the chip's identity, registers,
 *                               mode, limits, then fan speed and temperatures every 2 s for s seconds.
 *                               Read only, unless "vbios" asks for the VBIOS's own init script for the
 *                               chip to run first, alone (docs/hw/8800gt.md "The 8800 GT's fan controller")
 *   nv50tool i2c scan|read|write [pri|busN] ...  the bit-banged I2C ports: scan probes the addresses
 *                               nouveau's therm/ic.c probes (a one-byte read each), read ADDR REG [n]
 *                               and write ADDR REG VAL are SMBus byte transfers (7-bit ADDR, hex)
 *   nv50tool bios-trace [--rom f] dry run of the VBIOS POST scripts (core/bios): nouveau-style
 *                               trace of every opcode on stderr, nothing written to the card;
 *                               the ROM from PROM, or from a file (then no card is needed); then
 *                               the census: the SUB_DIRECT and SUB targets the dry run does not
 *                               enter and every script of the display script table walked as
 *                               well, every opcode met by value, the refused ones
 *   nv50tool dcb [--rom f] [--c0000]  the VBIOS's tables as the card-information package's BIOS.TXT
 *                               lists them: DCB outputs, connectors, I2C ports, GPIO, external
 *                               devices, thermal table, the fan, VPLL limits, performance
 *                               levels, PLL limits, display scripts, RAM configurations
 *                               (--rom: no card; --c0000: a runtime copy, its thermal and
 *                               performance tables not judged)
 *   nv50tool bios-info --rom f [--c0000] [--subsys VVVV:DDDD]  BIOS.TXT for an image file, as NV50INFO writes it for
 *                               the image it read (tools/cardinfo/biosinfo.c): the tables
 *                               decoded and as hex, the init scripts walked in a dry run.
 *                               --c0000: the file is a runtime copy, its scripts, thermal
 *                               and performance tables not judged
 *   --chipset N (hex, with --rom): the chipset a file's image is parsed for (default 92); a file's
 *                               image is read up to 128 KiB
 *   --subsys VVVV:DDDD (with --rom): the subsystem of the board the image comes from (PCI config
 *                               0x2c); with the image's PCIR device it picks nouveau's DCB fixup
 *                               for that board, as the card's own IDs do (core/bios/bios.h
 *                               nv50_bios_set_board)
 *   nv50tool post [--force]     run the VBIOS init tables and the DCB display scripts as
 *                               nouveau does at device init, only when CR00/CR1A say the card
 *                               was never POSTed (--force: run them anyway;
 *                               docs/history/plans/modeset-plan.md M0)
 *   nv50tool post --part P[,P]... [--regs LO-HI]  only the parts named, in that order, POSTed
 *                               or not: sN (the init table's script N), unknown (the script at
 *                               the init table + 14), dcb (every DCB output's display script 0),
 *                               or a ROM offset in hex (the script there to its DONE); --regs
 *                               lets only register writes inside LO-HI run (bios.h's write
 *                               window: what restores the engine after disp-reset, the
 *                               robustness plan's S15). bios-trace takes the same options
 *   nv50tool hpd-state [--ack] [--watch s] [--rom f]  the hotplug pins: each connector's GPIO
 *                               line (engine/disp/conn.c) and its level (gpio/nv50.c
 *                               nv50_gpio_sense, nvkm_gpio_get), 0xe050/0xe054 (the GPIO
 *                               interrupt's enable and latched edges); --ack writes 0xe054 back
 *                               first, --watch prints every change for s seconds; --rom: the
 *                               table mapping only, no card
 *   nv50tool clocks [--rom f]   read only: the core, shader, memory, vdec, host clocks as the PLLs
 *                               are set (core/clk.c, nouveau's nv50_clk_read) and the VBIOS
 *                               performance levels (BIT 'P', bios/perf.c); --rom: the table from a
 *                               file alone, no card
 *   nv50tool clocks measure     PCOUNTER's eight domains counted over 0.5 s (envytools
 *                               nvatiming.c time_pcounter_nv84) and the G92 post dividers
 *                               0x4040-0x4070 (rnndb pm/g80_pclock.xml): writes only PCOUNTER
 *   nv50tool disp-probe [--save prefix]  DCB outputs, connectors, EDID over our I2C (M2); --save
 *                               writes each port's EDID to prefix-i2cN.bin
 *   nv50tool disp-state         read-only: PDISPLAY status and the core method mirror
 *   nv50tool disp-init [--dump f] [--hold s]  bring up the EVO core channel: notifier UPDATE,
 *                               GET_CAPABILITIES, supervisor interrupts counted (M3)
 *   nv50tool native-set [--primary 1|2|3] [--secondary on|off] [--scale1 m] [--scale2 m] [--scale3 m] [--refresh N|optimal] [--src WxH]
 *                       [--bpp 8|32] [--identify s] [--then-primary N] [--hold s] [--release leave|fini|full]
 *                             the VxD's own sequence through the api.h calls (core/disp/native.c, M5/M7, the
 *                             display policy: docs/display-policy.md); m = centre|full|aspect
 *   nv50tool disp-ports        the probe and DISP_PORTS: what is on each port (API 9)
 *   nv50tool disp-set [--out N[,M]] [--load-detect] [--src WxH] [--scale none|centre|full|aspect] [--mode WxH]
 *                     [--fill bars|grey|white|black] [--overscan RRGGBB] [--hold s] [--dump f]
 *                     [--bpp 8|32] [--lut ramp|inv] [--cursor quad|arrow|ibeam|mixed|colour] [--curs-at X,Y]
 *                     [--curs-comp alpha|premult|xor] [--curs-size 32|64] [--curs-walk] [--no-cursor]
 *                     [--out2 N[,M] [--mode2 WxH[@Hz]] [--scale2 m]] [--flip-test N]
 *                               native mode on the first TMDS output (or DCB entry N): the output
 *                               timing is the sink's EDID preferred mode (--mode 1920x1080 forces
 *                               the CEA fallback), the test pattern (or a flat --fill) is drawn at
 *                               the source size (default: the output size) in a VRAM BO and scaled
 *                               onto the timing (default aspect); --overscan sets the border colour
 *                               (default 010101, see core/disp/mode.c); --cycles N repeats
 *                               fini + init (+ mode set) N times in one process (M7 prep);
 *                               --fail-init N / --skip-super N arm the test hooks of
 *                               core/disp/disp.h (a failed init's unwind; a lost supervisor
 *                               interrupt and its forced ack); --keep leaves the core channel
 *                               running at exit so the picture stays (the fini's deactivation
 *                               blanks it); --hold keeps the process
 *                               (and its polling) up (M4, M6); --out2 drives DCB entries on head 1 as well (the display
 *                               policy's second screen) with their own timing (their EDID's
 *                               preferred, or --mode2: DMT, @Hz DMT/GTF) and scaling, the same
 *                               framebuffer, one UPDATE for both heads; --flip-test N times N base
 *                               flips on every head up (one UPDATE: one blank for both heads, or each its own?)
 *   nv50tool disp-reset          nouveau's PDISPLAY reset alone (the 0x3c3 sequence, nv50_disp_reset): the
 *                               state before, 0x610200, 0x610030, 0x6194e8, 0x610010 after; a set after it
 *                               needs post --part unknown,dcb first (docs/hw/display.md "Recovering a
 *                               wedged engine")
 *   The display recovery's test hooks (docs/history/plans/display-recovery-plan.md section 9), with
 *   disp-set and native-set: --fail-set N (the next N sets fail before they push), --early-take (the next
 *   core init takes its first idle read as up, nouveau's wait), --stick-intr (the next supervisor request
 *   left unacked: the storm guard trips), --fallback 0|1|2 (the mode set's give-up B: re-init and LEAVE,
 *   FULL, LEAVE as it is)
 *   --fail-init-count N (--fail-init fails the next N inits only, as the VxD's DispTest kind 3 does with 1;
 *   without it every init of the run fails and the ladder ends in its give-up),
 *   --skip-super-at 2|3 (the tool's own, with one set per run): the request of that stage of the first mode set is
 *   dropped; a watcher thread arms --skip-super 1 when the stage before it has run (--skip-super N alone drops
 *   the next N requests from stage 1 on; a dropped stage 1 over a mode left up by --keep ends busy for good:
 *   docs/hw/display.md "Recovering a wedged engine")
 *
 * The phase-1 commands are ports of nouveau's bring-up, verified on the card
 * since phase 1 (docs/hw/bringup.md).
 *
 * --force (anywhere on the command line): the open refuses a chipset but
 * 0x92 before its first write, and init and the tests refuse, before
 * writing anything, unless the context program generated for the card's
 * 0x1540 passes the sanity checks (nv50_core_check). --force opens any
 * chip (nv50_core_open_any), logs the mismatch and brings up MC, FB, MMU,
 * BARs and PFIFO anyway; PGRAPH init still refuses.
 * NV50_DEBUG=1 turns on debug logging.
 */
#include "nv50core/core.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_regs_extra.h"
#include "bios/bios.h"
#include "disp/i2c.h"
#include "adt7473.h"
#include "disp/disp.h"
#include "disp/edid.h"
#include "bringup.h"
#include "report_vfio.h"
#include "report.h"
#include "pkg.h"
#include "nv50_classes.h"
#include "board.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>

static struct nv50_core core;

/* --skip-super-at N: nv50_disp_hooks.skip_super counts requests from the
 * next one, which is stage 1 of the first set. To lose stage 2 or 3
 * instead, this thread watches the engine's count of stages run and arms
 * the hook when stage N - 1 has finished (the count goes up after the
 * stage's ack; the main thread's next poll is at least 10 us away). It
 * arms once and only on the exact count, so a missed moment drops nothing. */
static u32 skip_super_at;
static void *skip_super_watch(void *arg)
{
    (void)arg;
    for (;;) {
        struct nv50_disp *volatile *dp = (struct nv50_disp *volatile *)&core.disp;
        struct nv50_disp *d = *dp;
        u32 run;
        if (!d) continue;
        run = *(volatile u32 *)&d->super_run;
        if (run + 1 == skip_super_at) {
            nv50_disp_hooks.skip_super = 1;
            fprintf(stderr, "nv50tool: --skip-super-at %u: armed after %u stage(s)\n", skip_super_at, run);
            return NULL;
        }
        if (run >= skip_super_at) {
            fprintf(stderr, "nv50tool: --skip-super-at %u: missed (%u stages run already), nothing armed\n", skip_super_at, run);
            return NULL;
        }
    }
}

static int cmd_info(void)
{
    struct nv50_info inf;
    nv50_core_get_info(&core, &inf);
    printf("api_version  %u\n", inf.api_version);
    printf("boot0        %08x  (chipset NV%02x)\n", inf.boot0, inf.chipset);
    {
        char nb[40];
        const struct nv50_board *b = nv50_board_find(inf.pci_id);
        printf("pci          %04x:%04x  (%s, %s)\n", inf.pci_id & 0xffffu, NV50_PCI_DEVICE(inf.pci_id),
               nv50_board_name(inf.pci_id, inf.chipset, nb, sizeof nb), b && b->confirmed ? "confirmed" : "NOT confirmed");
    }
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

/* poke ADDR VALUE [ADDR VALUE]...: the pairs written in order, in one open
 * of the card (one open takes about 2 s; the display recovery plan's M2
 * writes back register groups, 2026-11-18). */
static int cmd_poke(int argc, char **argv)
{
    int i;
    if (argc < 2 || (argc & 1)) return 2;
    for (i = 0; i + 1 < argc; i += 2)
        nv_wr32(&core, (u32)strtoul(argv[i], NULL, 16), (u32)strtoul(argv[i + 1], NULL, 16));
    return 0;
}

struct range { const char *name; u32 start, len; };

static int dump_to(const char *file)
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
    f = fopen(file, "w");
    if (!f) { perror(file); return 1; }
    fprintf(f, "# nv50tool dump, boot0 %08x\n", core.boot0);
    for (r = 0; r < NV_ARRAY_SIZE(ranges); r++) {
        fprintf(f, "# %s\n", ranges[r].name);
        for (i = 0; i < ranges[r].len; i += 4)
            fprintf(f, "%06x %08x\n", ranges[r].start + i, nv_rd32(&core, ranges[r].start + i));
    }
    fclose(f);
    return 0;
}

static int cmd_dump(int argc, char **argv)
{
    if (argc < 1) return 2;
    return dump_to(argv[0]);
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
     * back to /sys/bus/pci/devices/.../rom as docs/environment.md describes. */
    return 0;
}

/* therm [auto|fixed N|vbios] [seconds]: core/therm.c on the card, as the
 * VxD runs it (docs/history/plans/drivertab-plan.md T4): init from the VBIOS,
 * the mode, a tick every 500 ms for the seconds given (default 0: one tick),
 * the fan registers before and after (0xe100 GPIO mode, 0xe114/0xe118 PWM 0,
 * 0x20400 the sensor), for the diff against nouveau's (rule 5;
 * ref/dumps/2026-11-10-nouveau-fan.txt). At the end the PWM goes back to
 * what init found (the VBIOS mode), since nothing drives the fan after the
 * tool exits. */
static void therm_regs(const char *when)
{
    printf("%-6s e100 %08x  e114 %08x  e118 %08x  20400 %08x\n", when, nv_rd32(&core, 0xe100), nv_rd32(&core, 0xe114),
           nv_rd32(&core, 0xe118), nv_rd32(&core, 0x20400));
}

static int cmd_therm(int argc, char **argv)
{
    u32 mode = NV50_FAN_AUTO, fixed = 50, secs = 0, i;
    struct nv50_therm_info_out inf;
    int a = 0;
    if (a < argc && !strcmp(argv[a], "auto")) a++;
    else if (a < argc && !strcmp(argv[a], "vbios")) { mode = NV50_FAN_VBIOS; a++; }
    else if (a + 1 < argc && !strcmp(argv[a], "fixed")) { mode = NV50_FAN_FIXED; fixed = (u32)strtoul(argv[a + 1], NULL, 0); a += 2; }
    if (a < argc) secs = (u32)strtoul(argv[a], NULL, 0);
    therm_regs("before");
    if (nv50_therm_init(&core) != NV50_OK) return 1;
    nv50_therm_set_mode(&core, mode, fixed);
    for (i = 0; i <= secs * 2u; i++) {
        if (i) os_sleep_us(500000);
        nv50_therm_tick(&core, 500);
    }
    nv50_therm_info(&core, &inf);
    printf("therm: %u C, fan %u %% (target %u %%), mode %u, fixed %u %%, VBIOS %u %%, %u-%u %% over %u-%u C\n",
           inf.temp, inf.duty, inf.target, inf.mode, inf.fixed, inf.vbios_duty, inf.min_duty, inf.max_duty, inf.t_lo,
           inf.t_hi);
    therm_regs("after");
    nv50_therm_set_mode(&core, NV50_FAN_VBIOS, 0);
    therm_regs("left");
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

/* ---------------------------------------------------------------- VBIOS (core/bios) */

/* A file's image up to 128 KiB, the size the image chain may reach (the
 * card-information package's PROM.ROM, tools/cardinfo); PROM is read at 64
 * KiB as always (the supported cards' images are smaller). */
static u8 rom_image[0x20000];
static u32 rom_chipset = 0x92;          /* --chipset N: the chipset a file's image is parsed for (pll.c's map) */
static u32 rom_subsys;                  /* --subsys VVVV:DDDD: config 0x2c of the board a file's image is from, 0 none */

/* The PCI ID in the image's PCIR (vendor 15:0, device 31:16), 0 without
 * one: a file's board for nv50_bios_set_board, beside --subsys */
static u32 pcir_id(const struct nv50_bios *b)
{
    u32 p = nv50_bios_rd16(b, 0x18);
    if (!p || p + 8u > b->size || memcmp(b->data + p, "PCIR", 4)) return 0;
    return (u32)nv50_bios_rd16(b, p + 4u) | (u32)nv50_bios_rd16(b, p + 6u) << 16;
}

/* The image from a file (bios-trace --rom) or from PROM (the card open).
 * A file's board is its PCIR's device with --subsys's subsystem: the DCB
 * fixups by subsystem (bios.h nv50_bios_set_board) apply as on the card. */
static int bios_load(struct nv50_core *c, const char *file, struct nv50_bios *b)
{
    if (file) {
        FILE *f = fopen(file, "rb");
        size_t n = f ? fread(rom_image, 1, sizeof rom_image, f) : 0;
        if (f) fclose(f);
        if (n < 0x200) { perror(file); return 1; }
        if (nv50_bios_parse(b, rom_image, (u32)n, rom_chipset)) return 1;
        b->crystal = 27000;
        if (rom_subsys) (void)nv50_bios_set_board(b, pcir_id(b), rom_subsys);
        return 0;
    }
    return nv50_bios_load_prom(c, b, rom_image, 0x10000) ? 1 : 0;
}

/* trace_stat: the opcodes walked, and for bios-trace's census every
 * opcode by value and the SUB_DIRECT and SUB targets met (the dry run does
 * not enter them, as nouveau's does not: init_sub_direct and init_sub run
 * only when executing) */
#define CENSUS_SUBS 256u
struct trace_stat {
    u32 ops, refused;
    u32 count[256];
    const struct nv50_bios *b;
    u32 subs[CENSUS_SUBS], nsubs;
};

static void census_add(struct trace_stat *st, u32 t)
{
    u32 k;
    for (k = 0; k < st->nsubs && st->subs[k] != t; k++)
        ;
    if (k == st->nsubs && st->nsubs < CENSUS_SUBS && t) st->subs[st->nsubs++] = t;
}

static void trace_op(void *ctx, const struct nv50_bios_init *init, u8 opcode, const char *name)
{
    struct trace_stat *st = (struct trace_stat *)ctx;
    st->ops++;
    st->count[opcode]++;
    if (!nv50_bios_opcode_ported(opcode)) st->refused++;
    if ((opcode == 0x5b || opcode == 0x6b) && st->b && init->offset + 3 <= st->b->size) {
        /* SUB_DIRECT: a ROM offset; SUB: an init table script by index */
        u32 t = opcode == 0x5b ? nv50_bios_rd16(st->b, init->offset + 1) :
                nv50_bios_script(st->b, nv50_bios_rd08(st->b, init->offset + 1));
        census_add(st, t);
    }
    (void)name;
}

/* --part LIST and --regs LO-HI (post and bios-trace; the robustness plan's
 * S15 part 2: which part of the VBIOS's scripts restores the engine after
 * the PDISPLAY reset). A part is "sN" (the init table's script N), "unknown"
 * (the script at the init table + 14, nvbios_post runs it after them), "dcb"
 * (the first display script of every DCB output, nv50_devinit_init) or a
 * ROM offset in hex (a script there, run to its DONE: a script's tail).
 * --regs sets the interpreter's write window (bios.h). */
#define POST_PARTS_MAX 16
struct post_part { char kind; u32 n; };     /* 's', 'u', 'd', 'o' */
static struct post_part post_parts[POST_PARTS_MAX];
static u32 post_nparts, post_wr_lo, post_wr_hi;

static int parse_parts(const char *s)
{
    while (*s) {
        struct post_part *p = &post_parts[post_nparts];
        char *end;
        if (post_nparts == POST_PARTS_MAX) { fprintf(stderr, "--part: at most %u parts\n", POST_PARTS_MAX); return -1; }
        if (!strncmp(s, "unknown", 7)) { p->kind = 'u'; end = (char *)s + 7; }
        else if (!strncmp(s, "dcb", 3)) { p->kind = 'd'; end = (char *)s + 3; }
        else if (s[0] == 's' && s[1] >= '0' && s[1] <= '9') { p->kind = 's'; p->n = (u32)strtoul(s + 1, &end, 10); }
        else {
            p->kind = 'o';
            p->n = (u32)strtoul(s, &end, 16);
            if (end == s || !p->n) { fprintf(stderr, "--part: \"%s\" is not sN, unknown, dcb or a ROM offset in hex\n", s); return -1; }
        }
        if (*end && *end != ',') { fprintf(stderr, "--part: bad part at \"%s\"\n", s); return -1; }
        post_nparts++;
        s = *end ? end + 1 : end;
    }
    return post_nparts ? 0 : -1;
}

static int parse_regs(const char *s)
{
    char *end;
    post_wr_lo = (u32)strtoul(s, &end, 16);
    if (*end != '-') return -1;
    post_wr_hi = (u32)strtoul(end + 1, &end, 16);
    return (*end || !post_wr_hi || post_wr_hi < post_wr_lo) ? -1 : 0;
}

struct run_stat { u32 ops, writes, skipped; };

static int run_script(struct nv50_core *c, const struct nv50_bios *b, u32 offset, nv_bool execute,
                      const struct nv50_dcb_output *outp, struct trace_stat *st, struct run_stat *rs)
{
    struct nv50_bios_init init;
    int r;
    nv50_bios_init_setup(&init, b, c, offset, execute);
    if (outp) {
        int bit;
        init.outp = outp;
        for (bit = 0; bit < 8; bit++)
            if (outp->or_ & (1u << bit)) { init.or_ = bit; break; }      /* ffs(outp.or) - 1 */
        init.link = outp->sorconf_link == 2;
    }
    init.on_op = trace_op;
    init.on_op_ctx = st;
    init.wr_lo = post_wr_lo;
    init.wr_hi = post_wr_hi;
    r = nv50_bios_exec(&init);
    rs->ops += init.ops;
    rs->writes += init.writes;
    rs->skipped += init.skipped;
    return r;
}

/* the DCB display scripts as nv50_devinit_init runs them after a POST */
static int run_dcb_scripts(struct nv50_core *c, const struct nv50_bios *b, nv_bool execute,
                           struct trace_stat *st, struct run_stat *rs)
{
    struct nv50_dcb_output outp;
    struct nv50_bios_outp info;
    u8 ver = 0xff, hdr, cnt, len;
    int i, r = 0;
    for (i = 0; !r && nv50_dcb_outp_parse(b, (u8)i, &ver, &len, &outp); i++) {
        if (!nv50_bios_outp_match(b, outp.hasht, outp.hashm, &ver, &hdr, &cnt, &len, &info)) continue;
        os_log(execute ? OS_LOG_INFO : OS_LOG_DBG, "vbios: dcb %d type %x or %x: display script 0 at 0x%04x", i,
               outp.type, outp.or_, info.script[0]);
        r = run_script(c, b, info.script[0], execute, &outp, st, rs);
    }
    return r;
}

/* The parts of --part in their order, executed or walked; one line each. */
static int run_parts(struct nv50_core *c, const struct nv50_bios *b, nv_bool execute, struct trace_stat *st, u32 *writes)
{
    u32 k;
    int r = 0;
    if (post_wr_hi)
        printf("%s: the write window 0x%06x-0x%06x: writes outside it are skipped\n", execute ? "post" : "bios-trace",
               post_wr_lo, post_wr_hi);
    for (k = 0; k < post_nparts && !r; k++) {
        struct run_stat rs;
        const struct post_part *p = &post_parts[k];
        u32 off = 0;
        char name[24];
        memset(&rs, 0, sizeof rs);
        switch (p->kind) {
        case 's': off = nv50_bios_script(b, (int)p->n); snprintf(name, sizeof name, "s%u", p->n); break;
        case 'u': off = nv50_bios_unknown_script(b); snprintf(name, sizeof name, "unknown"); break;
        case 'o': off = p->n < b->size ? p->n : 0; snprintf(name, sizeof name, "%04x", p->n); break;
        default:  snprintf(name, sizeof name, "dcb"); break;
        }
        if (p->kind == 'd') {
            r = run_dcb_scripts(c, b, execute, st, &rs);
        } else if (!off) {
            fprintf(stderr, "part %s: no such script in this ROM\n", name);
            return 1;
        } else {
            os_log(execute ? OS_LOG_INFO : OS_LOG_DBG, "vbios: part %s at 0x%04x", name, off);
            r = run_script(c, b, off, execute, NULL, st, &rs);
        }
        if (p->kind == 'd') printf("part dcb (every DCB output's display script 0)");
        else                printf("part %s (0x%04x)", name, off);
        printf(": %u opcodes, %u writes, %u skipped by the window%s\n", rs.ops, rs.writes, rs.skipped,
               r ? ", STOPPED (refused opcode or budget)" : "");
        if (writes) *writes += rs.writes;
    }
    return r;
}

/* bios-trace: nvbios_post with execute 0, then the DCB display scripts the
 * same way; the trace lines are os_log debug output (stderr). With --part,
 * only the parts named are walked. */
static int cmd_bios_trace(struct nv50_core *c, const char *file)
{
    struct nv50_bios b;
    struct trace_stat st;
    struct run_stat rs;
    enum os_log_level prev = getenv("NV50_DEBUG") ? OS_LOG_DBG : OS_LOG_WARN;
    u32 ops, writes = 0;
    int i = 0, r;

    if (bios_load(c, file, &b)) return 1;
    memset(&st, 0, sizeof st);
    memset(&rs, 0, sizeof rs);
    printf("vbios %02x.%02x.%02x.%02x.%02x, %u bytes, BIT at %04x, init table scripts:",
           b.ver_major, b.ver_chip, b.ver_minor, b.ver_micro, b.ver_patch, b.size, b.bit_offset);
    for (i = 0; nv50_bios_script(&b, i); i++) printf(" %04x", nv50_bios_script(&b, i));
    printf(", unknown %04x\n", nv50_bios_unknown_script(&b));
    if (c) printf("strap 0x101000 = %08x: ramcfg group %u of %u\n", nv_rd32(c, 0x101000),
                  nv50_bios_ramcfg_index(&b, nv_rd32(c, 0x101000)), nv50_bios_ramcfg_count(&b));
    else   printf("no card: strap reads as 0, ramcfg group %u of %u\n", nv50_bios_ramcfg_index(&b, 0), nv50_bios_ramcfg_count(&b));

    os_log_set_level(OS_LOG_DBG);
    st.b = &b;
    if (post_nparts) {
        r = run_parts(c, &b, NV_FALSE, &st, &writes);
    } else {
        r = nv50_bios_post_scripts(&b, c, NV_FALSE, trace_op, &st, &ops, &writes);
        if (!r) r = run_dcb_scripts(c, &b, NV_FALSE, &st, &rs);
    }
    os_log_set_level(prev);
    printf("bios-trace: %u opcodes walked, %u register writes, %u refused%s\n", st.ops, writes, st.refused,
           r ? " (STOPPED: the POST would fail at the first one)" : "");
    if (post_nparts || r) return r ? 1 : 0;
    {
        /* the census: the SUB_DIRECT and SUB targets and every script of
         * the display script table walked as well (they may name more),
         * then every opcode met, by value. The scripts walked above are
         * marked first, so a target among them is not walked twice */
        u32 k, walked = st.ops, refused = st.refused, distinct = 0, nwalked, ndisp = 0;
        int rr = 0;
        u8 ver, hdr, cnt, len, sub;
        u32 targets[CENSUS_SUBS], ntargets = st.nsubs;
        memcpy(targets, st.subs, sizeof targets);
        st.nsubs = 0;
        for (k = 0; nv50_bios_script(&b, (int)k) && k < 64; k++) census_add(&st, nv50_bios_script(&b, (int)k));
        census_add(&st, nv50_bios_unknown_script(&b));
        nwalked = st.nsubs;
        if (nv50_bios_disp_table(&b, &ver, &hdr, &cnt, &len, &sub)) {
            for (k = 0; k < cnt; k++) {
                struct nv50_bios_outp o;
                u8 ov, oh, oc, ol;
                u32 d = nv50_bios_outp_parse(&b, (u8)k, &ov, &oh, &oc, &ol, &o), j, m, n;
                if (!d) continue;
                for (j = 0; j < 3; j++) census_add(&st, o.script[j]);
                for (j = 0; j < oc; j++) {
                    struct nv50_bios_ocfg oc_;
                    if (!nv50_bios_ocfg_parse(&b, d, (u8)j, &ov, &oh, &oc, &ol, &oc_)) continue;
                    for (m = 0; m < 2; m++)
                        for (n = 0; oc_.clkcmp[m] && n < 16; n++) {
                            census_add(&st, nv50_bios_rd16(&b, oc_.clkcmp[m] + n * 4 + 2));
                            if (!nv50_bios_rd16(&b, oc_.clkcmp[m] + n * 4)) break;
                        }
                }
            }
        }
        ndisp = st.nsubs - nwalked;
        for (k = 0; k < ntargets; k++) census_add(&st, targets[k]);
        os_log_set_level(getenv("NV50_DEBUG") ? OS_LOG_DBG : OS_LOG_WARN);
        for (k = nwalked; k < st.nsubs && !rr; k++) {
            struct run_stat srs;
            memset(&srs, 0, sizeof srs);
            rr = run_script(c, &b, st.subs[k], NV_FALSE, NULL, &st, &srs);
        }
        os_log_set_level(prev);
        printf("census: %u display-table scripts and %u SUB_DIRECT and SUB targets walked as well: %u opcodes, "
               "%u refused%s\n", ndisp, st.nsubs - nwalked - ndisp, st.ops - walked, st.refused - refused,
               rr ? " (STOPPED in one)" : "");
        printf("census: opcodes (value name count):");
        for (k = 0; k < 256; k++)
            if (st.count[k]) {
                const char *nm = nv50_bios_opcode_name((u8)k);
                printf(" %02x %s %u%s", k, nm ? nm : "?", st.count[k], nv50_bios_opcode_ported((u8)k) ? "" : " REFUSED");
                distinct++;
            }
        printf("\ncensus: %u distinct opcodes, %u refused in all\n", distinct, st.refused);
        return (rr || st.refused) ? 1 : 0;
    }
}

/* dcb [--rom f] [--c0000]: the VBIOS's tables as the card-information
 * report lists them (tools/cardinfo/report.c ci_vbios_tables): DCB
 * outputs, connectors, I2C ports, GPIO, external devices, thermal table,
 * the fan as the driver sees it, VPLL limits. With --rom no card is
 * needed. --c0000: the image is a runtime copy, its thermal and
 * performance tables not judged */
static int cmd_dcb(struct nv50_core *c, const char *file, nv_bool c0000)
{
    struct nv50_bios b;
    struct ci_buf out;
    if (bios_load(c, file, &b)) return 1;
    ci_buf_init(&out);
    ci_vbios_tables(&b, &out, c0000);
    if (out.oom) return 1;
    fwrite(out.p, 1, out.len, stdout);
    ci_buf_free(&out);
    return 0;
}

/* bios-info --rom f [--c0000]: BIOS.TXT for an image file, as the
 * card-information report writes it for the image it read
 * (tools/cardinfo/biosinfo.c); check --rom compares it with a package's */
static int cmd_bios_info(const char *file, nv_bool c0000)
{
    struct ci_bios_src src;
    struct ci_bios_sum sum;
    struct ci_buf txt, rep;
    FILE *f = fopen(file, "rb");
    size_t n = f ? fread(rom_image, 1, sizeof rom_image, f) : 0;
    int r;
    if (f) fclose(f);
    if (n < 0x200) { fprintf(stderr, "bios-info: %s: not an image (%u bytes)\n", file, (unsigned)n); return 1; }
    memset(&src, 0, sizeof src);
    if (c0000) { src.c0 = rom_image; src.c0_len = (u32)n; src.prom_why = "not given"; }
    else { src.prom = rom_image; src.prom_len = (u32)n; src.prom_name = "file"; src.c0_why = "not given"; }
    src.chipset = rom_chipset;
    src.tool = "nv50tool bios-info";
    if (rom_subsys) {
        /* --subsys: the board, its device from the image's PCIR */
        struct nv50_bios b;
        if (nv50_bios_parse(&b, rom_image, (u32)n, rom_chipset) == NV50_OK) src.pci_id = pcir_id(&b);
        src.subsys = rom_subsys;
    }
    ci_buf_init(&txt);
    ci_buf_init(&rep);
    r = ci_bios_txt(&src, &txt, &rep, &sum);
    if (!r) fwrite(txt.p, 1, txt.len, stdout);
    ci_buf_free(&txt);
    ci_buf_free(&rep);
    return r || !sum.decoded ? 1 : 0;
}

static int cmd_post(struct nv50_core *c, int force)
{
    struct nv50_bios b;
    struct trace_stat st;
    nv_bool posted = NV_FALSE;
    u32 writes = 0;
    int r;

    if (bios_load(c, NULL, &b)) return 1;
    memset(&st, 0, sizeof st);
    if (!getenv("NV50_DEBUG")) os_log_set_level(OS_LOG_INFO);
    if (post_nparts) {
        /* the parts named, POSTed or not: the heuristic is only reported;
         * the extended CRTC registers unlocked first, as the POST does */
        (void)nv50_devinit_needs_post(c);
        nv50_vga_lock(c, NV_FALSE);
        r = run_parts(c, &b, NV_TRUE, &st, &writes);
        printf("post: %u part(s) RUN, %u opcodes, %u register writes, %s\n", post_nparts, st.ops, writes,
               r ? "FAILED on a refused opcode or the budget" : "ok");
        return r ? 1 : 0;
    }
    if (post_wr_hi) { fprintf(stderr, "post: --regs needs --part\n"); return 2; }
    r = nv50_devinit_post(c, &b, force ? NV_TRUE : NV_FALSE, &posted, trace_op, &st);
    printf("post: %s, %u opcodes, %s\n", posted ? "init tables and display scripts RUN" : "card already POSTed, scripts walked only (--force to run them)",
           st.ops, r ? "FAILED on a refused opcode" : "ok");
    return r ? 1 : 0;
}

/* ------------------------------------------------- i2c (the external monitoring chip) */

/* The DCB I2C table's primary port (nouveau's NVKM_I2C_BUS_PRI, i2c/base.c
 * nvkm_i2c_bus_find: the low nibble of the table header's byte 4), where
 * therm/ic.c looks for the monitoring chip */
static int i2c_pri_index(const struct nv50_bios *b)
{
    u8 ver, hdr, cnt, len;
    u32 i2c = nv50_dcb_i2c_table(b, &ver, &hdr, &cnt, &len);
    if (i2c && ver >= 0x30) return b->data[i2c + 4] & 0x0f;
    return 2;
}

/* i2c scan [bus]: a one-byte read of register 0 (nvkm_probe_i2c) at every
 * address nouveau's therm/ic.c nv_board_infos names, read only.
 * i2c read [bus] ADDR REG [n]: n register bytes, one SMBus read-byte each.
 * i2c write [bus] ADDR REG VAL: one SMBus write-byte (dangerous).
 * bus: a DCB I2C table index, default "pri". ADDR is the 7-bit address. */
static int cmd_i2c(struct nv50_core *c, int argc, char **argv)
{
    static const u8 probe[] = { 0x18, 0x19, 0x1a, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x4c, 0x4d, 0x4e };
    struct nv50_bios b;
    struct nv50_i2c_bus bus;
    int idx, a = 1;
    u32 i;
    if (argc < 1) return 2;
    if (bios_load(c, NULL, &b)) return 1;
    idx = i2c_pri_index(&b);
    if (a < argc && !strcmp(argv[a], "pri")) a++;
    else if (a < argc && !strncmp(argv[a], "bus", 3)) idx = (int)strtoul(argv[a++] + 3, NULL, 0);
    if (nv50_i2c_bus_open(c, &b, (u8)idx, &bus)) { fprintf(stderr, "i2c: bus %d is not a bit-banged port\n", idx); return 1; }
    printf("i2c: bus %d (primary %d), port %06x reads %02x\n", idx, i2c_pri_index(&b), bus.addr, nv_rd32(c, bus.addr) & 0xff);
    nv50_i2c_bus_init(&bus);
    if (!strcmp(argv[0], "scan")) {
        for (i = 0; i < sizeof probe; i++)
            printf("  %02x: %s\n", probe[i], nv50_i2c_probe(&bus, probe[i]) ? "answers" : "-");
        return 0;
    }
    if (!strcmp(argv[0], "read") && a + 1 < argc) {
        u8 addr = (u8)strtoul(argv[a], NULL, 16), reg = (u8)strtoul(argv[a + 1], NULL, 16), val;
        u32 n = a + 2 < argc ? (u32)strtoul(argv[a + 2], NULL, 0) : 1;
        for (i = 0; i < n; i++, reg++) {
            if (nv50_i2c_bus_write_read(&bus, addr, &reg, 1, &val, 1)) { printf("  %02x[%02x]: no answer\n", addr, reg); return 1; }
            printf("  %02x[%02x] = %02x\n", addr, reg, val);
        }
        return 0;
    }
    if (!strcmp(argv[0], "write") && a + 2 < argc) {
        u8 addr = (u8)strtoul(argv[a], NULL, 16), buf[2], val;
        buf[0] = (u8)strtoul(argv[a + 1], NULL, 16);
        buf[1] = (u8)strtoul(argv[a + 2], NULL, 16);
        if (nv50_i2c_bus_write(&bus, addr, buf, 2)) { printf("  %02x[%02x]: write not acknowledged\n", addr, buf[0]); return 1; }
        if (nv50_i2c_bus_write_read(&bus, addr, buf, 1, &val, 1)) return 1;
        printf("  %02x[%02x] <- %02x, reads %02x\n", addr, buf[0], buf[1], val);
        return 0;
    }
    return 2;
}

/* fanctl [--rom f] [vbios] [s]: read only without "vbios". What the VBIOS says about cooling (the
 * BIT 'P' thermal table's entries, the fan GPIO, the external-device
 * table) and, with a card, the ADT7473 the table names on the primary I2C
 * port: identity, the fan's mode, duty and speed, the temperatures, the
 * limits of its automatic mode (core/adt7473.c). With s, one line every
 * 2 s for s seconds. The GPU's own sensor (0x20400) is printed beside it:
 * it reads 0 while 0x2000c bits 1:0 are set (nouveau's g84_sensor_setup
 * clears them, this command does not). "vbios" first runs the VBIOS's
 * own init script for the chip, alone: the registers the POST writes to
 * it, which put a fan that runs at the chip's power-on full speed under
 * its automatic control. */
static void print_adt7473_line(struct nv50_core *c, const struct nv50_adt7473_state *s)
{
    printf("fan %3u %% (%3u of 255), %4u rpm; GPU diode %d.%02u C, board %d.%02u C; GPU sensor 0x20400 %u C (0x2000c %08x)\n",
           nv50_adt7473_percent(s->pwm), s->pwm, s->rpm, s->temp_remote1 / 1000, (u32)(s->temp_remote1 % 1000) / 10,
           s->temp_local / 1000, (u32)(s->temp_local % 1000) / 10, nv_rd32(c, NV_PTHERM_SENSOR_TEMP),
           nv_rd32(c, NV_PTHERM_SENSOR_CFG1));
}

/* The VBIOS's own script for the chip: the SUB_DIRECT (0x5b) of the POST
 * scripts whose target starts with a ZM_I2C_BYTE (0x4d) to the chip's
 * address. Found on a dry walk of the POST, nothing written. */
struct i2c_chip_script { const struct nv50_bios *b; u8 addr; u32 at; };   /* addr: 8-bit, as the script writes it */

static void find_i2c_chip_script_op(void *ctx, const struct nv50_bios_init *init, u8 opcode, const char *name)
{
    struct i2c_chip_script *f = (struct i2c_chip_script *)ctx;
    const u8 *d = f->b->data;
    u32 target;
    (void)name;
    if (opcode != 0x5b || f->at || init->offset + 3 > f->b->size) return;
    target = (u32)d[init->offset + 1] | (u32)d[init->offset + 2] << 8;
    if (target + 4 < f->b->size && d[target] == 0x4d && d[target + 2] == f->addr) f->at = target;
}

static int cmd_fanctl(struct nv50_core *c, const char *rom_file, int argc, char **argv)
{
    static const char *const bhvr[8] = { "automatic by the remote 1 diode", "automatic by the local sensor",
        "automatic by the remote 2 diode", "full speed (the chip's power-on state)", "off",
        "automatic by local and remote 2", "automatic by all three", "manual" };
    struct nv50_bios b;
    struct nv50_bit_entry P;
    struct nv50_dcb_gpio g;
    struct nv50_bios_extdev x;
    struct nv50_i2c_bus bus;
    struct nv50_adt7473_state s;
    u8 regs[NV50_ADT7473_REGS], ver, len;
    struct i2c_chip_script fs;
    nv_bool apply = argc > 0 && !strcmp(argv[0], "vbios");
    u32 secs, therm = 0, i, t, ops, writes;
    int idx;

    if (apply) { argc--; argv++; }
    secs = argc > 0 ? (u32)strtoul(argv[0], NULL, 0) : 0;
    if (bios_load(c, rom_file, &b)) return 1;
    printf("vbios %02x.%02x.%02x.%02x.%02x\n", b.ver_major, b.ver_chip, b.ver_minor, b.ver_micro, b.ver_patch);
    /* bios/therm.c therm_table */
    if (nv50_bit_entry(&b, 'P', &P) && (P.version == 1 || P.version == 2)) {
        u32 at = P.offset + (P.version == 1 ? 12u : 16u);
        therm = (u32)b.data[at] | (u32)b.data[at + 1] << 8 | (u32)b.data[at + 2] << 16 | (u32)b.data[at + 3] << 24;
    }
    if (therm && therm + 4 < b.size) {
        u32 hdr = b.data[therm + 1], elen = b.data[therm + 2], cnt = b.data[therm + 3];
        printf("thermal table at %04x, version %02x:", therm, b.data[therm]);
        for (i = 0; i < cnt && elen >= 3; i++) {
            const u8 *e = &b.data[therm + hdr + i * elen];
            u32 v = (u32)e[1] | (u32)e[2] << 8;
            if (e[0] == 0xff) continue;
            printf(" %02x=%04x", e[0], v);
            if (e[0] == 0x04) printf(" (critical %u C, hysteresis %u)", (v & 0xff0) >> 4, v & 0xf);
            if (e[0] == 0x22) printf(" (duty %u-%u %%)", v & 0xff, v >> 8);
            if (e[0] == 0x46) printf(" (linear %u-%u C)", v & 0xff, v >> 8);
            if (e[0] == 0x24) printf(" (trip point)");
        }
        printf("\n");
    } else {
        printf("thermal table: none\n");
    }
    if (nv50_dcb_gpio_match(&b, NV50_DCB_GPIO_FAN, 0xff, &ver, &len, &g))
        printf("fan GPIO: line %u, %s\n", g.line, g.param ? "PWM" : "toggle");
    else
        printf("fan GPIO: none (the GPU's PWM drives no fan)\n");
    for (idx = 0; !nv50_bios_extdev_parse(&b, idx, &x); idx++)
        if (x.type != NV50_EXTDEV_NONE)
            printf("external device %d: type %02x%s at %02x on the %s I2C port\n", idx, x.type,
                   x.type == NV50_EXTDEV_ADT7473 ? " (ADT7473)" : "", x.addr >> 1, x.bus ? "secondary" : "primary");
    if (nv50_bios_extdev_find(&b, NV50_EXTDEV_ADT7473, &x)) { printf("no ADT7473 in the external-device table\n"); return 0; }
    fs.b = &b; fs.addr = x.addr; fs.at = 0;
    {
        enum os_log_level prev = getenv("NV50_DEBUG") ? OS_LOG_DBG : OS_LOG_INFO;
        os_log_set_level(OS_LOG_WARN);
        (void)nv50_bios_post_scripts(&b, NULL, NV_FALSE, find_i2c_chip_script_op, &fs, &ops, &writes);
        os_log_set_level(prev);
    }
    if (fs.at) printf("the VBIOS's script for the chip: 0x%04x, %u registers (a SUB_DIRECT of the POST)\n", fs.at, b.data[fs.at + 3]);
    else       printf("the VBIOS's POST has no script for the chip\n");
    if (!c) return 0;
    if (nv50_i2c_bus_open(c, &b, (u8)i2c_pri_index(&b), &bus)) { printf("the primary I2C port is not a bit-banged one\n"); return 1; }
    nv50_i2c_bus_init(&bus);
    if (nv50_adt7473_read(&bus, (u8)(x.addr >> 1), regs)) { printf("no answer at %02x on bus %u\n", x.addr >> 1, bus.index); return 1; }
    nv50_adt7473_decode(regs, &s);
    printf("chip at %02x on bus %u (port %06x): device %02x, company %02x, revision %02x: %s\n", x.addr >> 1, bus.index, bus.addr,
           s.devid, s.vendid, s.rev, s.devid == NV50_ADT7473_DEVID && s.vendid == NV50_ADT7473_VENDID ? "ADT7473" : "NOT an ADT7473");
    if (s.devid != NV50_ADT7473_DEVID || s.vendid != NV50_ADT7473_VENDID) return 1;
    if (apply) {
        /* the script alone, and of it only the writes to this I2C port
         * (bios.h's write window): what the POST does to the chip */
        struct nv50_bios_init init;
        int r;
        if (!fs.at) { printf("fanctl vbios: no script to run, nothing written\n"); return 1; }
        nv50_bios_init_setup(&init, &b, c, fs.at, NV_TRUE);
        init.wr_lo = init.wr_hi = bus.addr;
        r = nv50_bios_exec(&init);
        printf("fanctl vbios: the script at 0x%04x run, %s\n", fs.at, r ? "FAILED" : "ok");
        if (r) return 1;
        if (nv50_adt7473_read(&bus, (u8)(x.addr >> 1), regs)) { printf("no answer after the script\n"); return 1; }
        nv50_adt7473_decode(regs, &s);
    }
    printf("registers 20-7f:");
    for (i = 0; i < NV50_ADT7473_REGS; i++) printf("%s%02x", i % 16 ? " " : "\n  ", regs[i]);
    printf("\n");
    printf("monitoring %s, temperatures in %s\n", s.started ? "on" : "OFF", s.twos ? "two's complement" : "offset 64");
    printf("PWM1: %s%s; %u %% below %d C, rising over %u.%02u C (at a 33 %% minimum) to at most %u %%; full speed above %d C (THERM)\n",
           bhvr[s.behaviour & 7], s.pwm_invert ? ", inverted" : "", nv50_adt7473_percent(s.pwm_min), s.tmin,
           s.range_mc / 1000, s.range_mc % 1000 / 10, nv50_adt7473_percent(s.pwm_max), s.therm);
    printf("status %02x %02x\n", s.status1, s.status2);
    print_adt7473_line(c, &s);
    for (t = 0; t < secs; t += 2) {
        os_sleep_us(2000000);
        if (nv50_adt7473_read(&bus, (u8)(x.addr >> 1), regs)) { printf("no answer\n"); return 1; }
        nv50_adt7473_decode(regs, &s);
        printf("%4u s: ", t + 2);
        print_adt7473_line(c, &s);
        fflush(stdout);
    }
    return 0;
}

/* stress: the temperatures after each progress report (every 60 s from
 * 600 s on), the ADT7473's too where the VBIOS names one (the GeForce 8800
 * GT), and the run stopped when the GPU's sensor reaches STRESS_TEMP_MAX
 * (default 95) C. Set up before the engines: the ROM is read once. */
static struct {
    nv_bool has_adt7473;        /* the VBIOS's external-device table names one, and its I2C port opens */
    u8 adt7473_addr;            /* 7-bit */
    u32 temp_max;               /* degrees C on the GPU's sensor: the run stops there */
    struct nv50_i2c_bus bus;    /* the primary I2C port, for the ADT7473 */
} stress_watch_state;

static int stress_watch(struct nv50_core *c)
{
    struct nv50_therm_info_out o;
    struct nv50_adt7473_state s;
    u8 regs[NV50_ADT7473_REGS];
    nv50_therm_info(c, &o);
    if (stress_watch_state.has_adt7473 &&
        !nv50_adt7473_read(&stress_watch_state.bus, stress_watch_state.adt7473_addr, regs)) {
        nv50_adt7473_decode(regs, &s);
        printf("stress: ");
        print_adt7473_line(c, &s);
    } else {
        printf("stress: GPU sensor %u C\n", o.temp);
    }
    fflush(stdout);
    if (o.temp != NV50_THERM_NOTEMP && o.temp >= stress_watch_state.temp_max) {
        printf("stress: the GPU's sensor reads %u C, the limit is %u C: stopping\n", o.temp, stress_watch_state.temp_max);
        return 1;
    }
    return 0;
}

static void stress_watch_setup(struct nv50_core *c)
{
    struct nv50_bios b;
    struct nv50_bios_extdev x;
    const char *e = getenv("STRESS_TEMP_MAX");
    stress_watch_state.temp_max = e ? (u32)strtoul(e, NULL, 0) : 95;
    if (!bios_load(c, NULL, &b) && !nv50_bios_extdev_find(&b, NV50_EXTDEV_ADT7473, &x) &&
        !nv50_i2c_bus_open(c, &b, (u8)i2c_pri_index(&b), &stress_watch_state.bus)) {
        nv50_i2c_bus_init(&stress_watch_state.bus);
        stress_watch_state.adt7473_addr = (u8)(x.addr >> 1);
        stress_watch_state.has_adt7473 = NV_TRUE;
    }
    printf("stress: temperatures every report%s, stop at %u C on the GPU's sensor\n",
           stress_watch_state.has_adt7473 ? " (the ADT7473 too)" : "", stress_watch_state.temp_max);
    bringup_stress_watch = stress_watch;
}

/* ------------------------------------------------- disp-probe (modeset M2) */

/* clocks: what the PLLs are set to, against the VBIOS's performance
 * levels. Reads only (the PROM read toggles the ROM shadow as nouveau's
 * nvbios_prom_init does, like every command that loads the image). */
static void mhz(const char *name, u32 khz, nv_bool ok)
{
    if (ok) printf("  %-8s %4u.%03u MHz\n", name, khz / 1000, khz % 1000);
    else    printf("  %-8s unknown source\n", name);
}

/* clocks measure: what the clock domains really run at, for a board whose
 * throughput does not fit its decoded clocks (docs/hw/8800gt.md "The GeForce
 * 8800 GT"). Each PCOUNTER domain's CTRL = 1, then its PRE_OP written twice
 * 0xffff a timed window apart latches CTR_CYCLES (envytools nva/nvatiming.c
 * time_pcounter_nv84; the domain names from envytools
 * docs/hw/pcounter/tesla.rst). Whether a counter counts every clock of
 * its domain is not established: compare boards with the same command.
 * At idle core A, B and C count half of the core clock whether PTHERM's
 * divider acts or not: the divider shows only under load (BW_PCOUNTER=1
 * shader-gpu bw, docs/hw/8800gt.md "The halved core clock"). */
static void clocks_measure(struct nv50_core *c)
{
    static const char *const dom[8] = { "host", "core A", "core B", "shader", "memory", "core C", "vdec", "core D" };
    static const u32 post[] = { 0x4040, 0x4044, 0x4050, 0x4054, 0x4060, 0x4064, 0x4070 };
    struct timespec t0, t1, w = { 0, 500000000 };
    double dt;
    u32 i, n[8];
    for (i = 0; i < 8; i++) nv_wr32(c, 0xa7c0 + i * 4, 1);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (i = 0; i < 8; i++) nv_wr32(c, 0xa420 + i * 4, 0xffff);
    nanosleep(&w, NULL);
    for (i = 0; i < 8; i++) nv_wr32(c, 0xa420 + i * 4, 0xffff);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    for (i = 0; i < 8; i++) n[i] = nv_rd32(c, 0xa600 + i * 4);
    dt = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) * 1e-9;
    printf("PCOUNTER cycles over %.4f s:\n", dt);
    for (i = 0; i < 8; i++) printf("  domain %u %-7s %10u  %8.2f MHz\n", i, dom[i], n[i], n[i] / dt / 1e6);
    printf("post dividers:");
    for (i = 0; i < sizeof post / sizeof post[0]; i++) printf(" %04x %08x", post[i], nv_rd32(c, post[i]));
    printf("\n");
}

/* PTHERM's clock divider (envytools rnndb pm/ptherm.xml g84_therm, read
 * only): the PLL registers above do not show it. FSRM_STATUS 0x20048 says
 * whether the thermal protection divides the core clock and by how much,
 * CTRL_1 0x20004 and FSRM_CFG_5 0x20074 which input or threshold is armed
 * for it, 0xe1f4 the three inputs' polarity and state (GPIO lines 8, 9
 * and 12, envytools docs/hw/io/g80-gpio.rst). The GeForce 8800 GT's
 * VBIOS arms input 1 (docs/hw/8800gt.md "The GeForce 8800 GT"). */
static void clocks_fsrm(struct nv50_core *c)
{
    static const char *const divn[8] = { "none", "2", "4", "8", "16", "8", "16", "16" };
    u32 st = nv_rd32(c, NV_PTHERM_FSRM_STATUS), en = nv_rd32(c, NV_PTHERM_CTRL_1);
    u32 cfg = nv_rd32(c, NV_PTHERM_FSRM_CFG_5), in = nv_rd32(c, NV_PNVIO_PTHERM_INPUT);
    u32 div = NV_PTHERM_FSRM_STATUS_DIV(st);
    nv_bool protect = (st & NV_PTHERM_FSRM_STATUS_PROTECT) != 0, forced = (st & NV_PTHERM_FSRM_STATUS_FORCED) != 0;
    nv_bool input1 = (en & NV_PTHERM_CTRL_1_ENABLE_INPUT_1) && (cfg & NV_PTHERM_FSRM_CFG_5_INPUT_1_DIV) &&
                     (in & NV_PNVIO_PTHERM_INPUT_STATE_1);
    printf("  thermal clock divider: 20048 %08x  20004 %08x  20074 %08x  e1f4 %08x\n", st, en, cfg, in);
    if (div || protect || forced)
        printf("  THE CORE CLOCK IS DIVIDED BY %s%s%s: the engines run slower than the clocks above\n", divn[div],
               protect ? " (thermal protection" : forced ? " (forced" : "",
               protect ? (input1 ? ", input 1 on GPIO 9 asserted)" : ")") : forced ? ")" : "");
    else
        printf("  no thermal clock divider active\n");
}

static int cmd_clocks(struct nv50_core *c, const char *rom_file)
{
    struct nv50_clocks k;
    struct nv50_bios b;
    struct nv50_bios_perf e;
    u8 ver, hdr, cnt, len, snr, ssz;
    int i, best = -1;
    u32 best_d = 0xffffffffu;
    memset(&k, 0, sizeof k);
    if (!c) goto table;                 /* clocks --rom: the table alone, no card */
    nv50_clk_read(c, &k);
    printf("clocks (crystal %u kHz, strap %08x):\n", k.crystal, k.r_strap);
    mhz("core", k.core, (k.flags & NV50_CLKF_CORE) != 0);
    mhz("shader", k.shader, (k.flags & NV50_CLKF_SHADER) != 0);
    mhz("memory", k.memory, (k.flags & NV50_CLKF_MEMORY) != 0);
    mhz("vdec", k.vdec, (k.flags & NV50_CLKF_VDEC) != 0);
    mhz("host", k.host, (k.flags & NV50_CLKF_HOST) != 0);
    mhz("dom6", k.dom6, (k.flags & NV50_CLKF_DOM6) != 0);
    printf("  registers: c040 %08x  nvpll 4028 %08x %08x  spll 4020 %08x %08x  mpll 4008 %08x %08x\n"
           "             xpll 4030 %08x %08x  divs 4800 %08x  refpll e81c %08x\n",
           k.r_mast, k.r_core[0], k.r_core[1], k.r_shader[0], k.r_shader[1], k.r_mem[0], k.r_mem[1], k.r_xpll[0],
           k.r_xpll[1], k.r_divs, k.r_refpll);
    clocks_fsrm(c);
table:
    if (bios_load(rom_file ? NULL : c, rom_file, &b)) { fprintf(stderr, "clocks: no VBIOS image\n"); return 1; }
    if (!nv50_bios_perf_table(&b, &ver, &hdr, &cnt, &len, &snr, &ssz)) {
        printf("VBIOS: no performance table (BIT 'P')\n");
        return 0;
    }
    printf("VBIOS %02x.%02x.%02x.%02x.%02x performance table version %02x, %u entries of %u bytes:\n", b.ver_major,
           b.ver_chip, b.ver_minor, b.ver_micro, b.ver_patch, ver, cnt, len);
    for (i = 0; i < cnt; i++) {
        u32 d;
        if (!nv50_bios_perf_parse(&b, i, &ver, &e)) continue;
        if (e.pstate == 0xff) { printf("  %d: unused (pstate ff)\n", i); continue; }
        printf("  %d: pstate %02x  core %4u  shader %4u  memory %4u  vdec %4u  disp %4u MHz  fan %u %%  voltage id %02x\n",
               i, e.pstate, e.core / 1000, e.shader / 1000, e.memory / 1000, e.vdec / 1000, e.disp / 1000, e.fanspeed,
               e.voltage);
        if (!c) continue;
        d = (e.core > k.core ? e.core - k.core : k.core - e.core) + (e.shader > k.shader ? e.shader - k.shader : k.shader - e.shader) +
            (e.memory > k.memory ? e.memory - k.memory : k.memory - e.memory);
        if (d < best_d) { best_d = d; best = i; }
    }
    if (!c)
        ;
    else if (best >= 0 && best_d < 3000)
        printf("the card runs at entry %d's clocks\n", best);
    else
        printf("the card runs at none of the levels (the VBIOS's boot clocks; nothing has reclocked it)\n");
    return 0;
}

static const char *dcb_type_name(u8 t)
{
    switch (t) {
    case 0: return "ANALOG";
    case 1: return "TV";
    case 2: return "TMDS";
    case 3: return "LVDS";
    case 6: return "DP";
    case 0xe: return "EOL";
    case 0xf: return "UNUSED";
    }
    return "?";
}

/* the parsed block 0 (core/disp/edid.c) on one or two lines */
static void edid_describe(const u8 *e)
{
    struct nv50_edid id;
    struct nv50_disp_timing t;
    if (nv50_edid_parse(e, &id, &t)) { printf("    not a valid EDID block 0\n"); return; }
    printf("    vendor %s, product %04x, EDID %u.%u, name \"%s\", %u extension block(s)\n", id.mfg, id.product,
           id.version, id.revision, id.name, id.extensions);
    if (id.preferred_valid) {
        u64 hz = (u64)t.clock * 100000u / ((u64)t.htotal * t.vtotal);   /* refresh in 1/100 Hz */
        printf("    preferred %ux%u, %u kHz, total %ux%u, sync %c%c, %u.%02u Hz\n", t.hdisplay, t.vdisplay, t.clock,
               t.htotal, t.vtotal, t.nhsync ? '-' : '+', t.nvsync ? '-' : '+', (unsigned)(hz / 100), (unsigned)(hz % 100));
    } else {
        printf("    no usable preferred timing in descriptor 1\n");
    }
}

/* disp-probe [--save file]: the DCB outputs and connectors, then the EDID
 * of every I2C port an output uses (address 0x50, retried). Reads the
 * card only through the I2C port registers. */
static int disp_load_detect;        /* --load-detect: nv50_dac_sense on the DACs (M5) */

/* nv50_dac_sense on DAC `dac` unless a head owns it (0x610b58 + dac * 8 +
 * 4, the armed DAC_SET_CONTROL: the test drives the output). Prints the
 * verdict; returns the sense value, -1 none, -2 skipped. */
static int dac_load_detect(struct nv50_core *c, const struct nv50_bios *b, u32 dac)
{
    u32 armed = nv_rd32(c, 0x610b5c + dac * 8) & 3, loadval = nv50_bios_dactestval(b);
    int r;
    if (!loadval) loadval = NV50_DAC_LOADVAL_DEFAULT;
    if (armed) {
        printf("DAC%u: load detect skipped, head mask %x owns it (0x%06x = %08x)\n", dac, armed, 0x610b5c + dac * 8,
               nv_rd32(c, 0x610b5c + dac * 8));
        return -2;
    }
    r = nv50_dac_sense(c, dac, loadval);
    printf("DAC%u: load detect (test value %u%s): %s%s (power 0x%06x = %08x)\n", dac, loadval,
           nv50_bios_dactestval(b) ? ", BIT A" : ", nouveau's default", r < 0 ? "no result" : r ? "LOAD SEEN, sense bits " : "no load",
           r > 0 ? (r == 7 ? "RGB" : r == 1 ? "R" : r == 2 ? "G" : r == 4 ? "B" : "some") : "", 0x61a004 + dac * 0x800,
           nv_rd32(c, 0x61a004 + dac * 0x800));
    return r;
}

static int cmd_disp_probe(struct nv50_core *c, const char *save)
{
    struct nv50_bios b;
    struct nv50_dcb_output o;
    struct nv50_conn_entry ce;
    u8 ver = 0xff, len, ports = 0, edid[256];
    u32 dacs = 0;
    int i, found = 0;
    if (bios_load(c, NULL, &b)) return 1;
    printf("DCB outputs:\n");
    for (i = 0; nv50_dcb_outp_parse(&b, (u8)i, &ver, &len, &o); i++) {
        if (o.type == 0xe) break;
        if (o.type == 0xf) continue;
        printf("  %d: %-6s or %x link %x heads %x connector %u i2c %u bus %u\n", i, dcb_type_name(o.type), o.or_,
               o.link, o.heads, o.connector, o.i2c_index, o.bus);
        if (o.i2c_index < 8) ports |= (u8)(1u << o.i2c_index);
        if (o.type == NV50_DCB_OUTPUT_ANALOG) dacs |= o.or_;
    }
    printf("connectors:\n");
    for (i = 0; nv50_conn_parse(&b, (u8)i, &ver, &len, &ce); i++)
        if (ce.type != 0xff)            /* DCB_CONNECTOR_NONE */
            printf("  %d: type %02x location %u hpd %02x\n", i, ce.type, ce.location, ce.hpd);
    for (i = 0; i < 8; i++) {
        struct nv50_i2c_bus bus;
        u32 len;
        if (!(ports & (1u << i))) continue;
        if (nv50_i2c_bus_open(c, &b, (u8)i, &bus)) {
            printf("i2c %d: not a bit-banged port this tool drives\n", i);
            continue;
        }
        nv50_i2c_bus_init(&bus);
        /* nouveau_connector_ddc_detect's nvkm_probe_i2c (the rescan's DDC
         * probe, core/disp/i2c.c): a one-byte read of register 0; an answer
         * means a DDC device is there */
        {
            int ack = nv50_i2c_probe(&bus, 0x50);
            printf("i2c %d (port %06x reads %02x): DDC address 0x50 %s\n", i, bus.addr, nv_rd32(c, bus.addr) & 0xff,
                   ack ? "acknowledged" : "NOT acknowledged (nothing answers, or no pull-up)");
        }
        if (nv50_edid_read(&bus, edid, &len, 20)) {
            printf("i2c %d (port %06x): no EDID\n", i, bus.addr);
            continue;
        }
        found++;
        printf("i2c %d (port %06x): EDID, %u bytes\n", i, bus.addr, len);
        edid_describe(edid);
        if (save) {                     /* every port's EDID: PREFIX-i2cN.bin */
            char name[512];
            FILE *f;
            snprintf(name, sizeof name, "%s-i2c%d.bin", save, i);
            f = fopen(name, "wb");
            if (!f || fwrite(edid, 1, len, f) != len) perror(name);
            else printf("    %u bytes saved to %s\n", len, name);
            if (f) fclose(f);
        }
    }
    printf("disp-probe: %d display(s) with an EDID\n", found);
    /* M5: nouveau's DAC load detection on every DAC the DCB names (the
     * armed state of 0x610b5c read first: a DAC a head owns is skipped) */
    printf("DAC load detect (BIT A test value %u; 0 = nouveau's default %u used; the SOR/DAC owners: 0x610b70 %08x 0x610b74 %08x 0x610b5c %08x 0x610b64 %08x 0x610b6c %08x):\n",
           nv50_bios_dactestval(&b), NV50_DAC_LOADVAL_DEFAULT, nv_rd32(c, 0x610b70), nv_rd32(c, 0x610b74),
           nv_rd32(c, 0x610b5c), nv_rd32(c, 0x610b64), nv_rd32(c, 0x610b6c));
    for (i = 0; i < NV50_DISP_DACS; i++)
        if (dacs & (1u << i)) dac_load_detect(c, &b, (u32)i);
    return 0;
}

/* ------------------------------------------------- disp-init / disp-set / disp-state (M3, M4) */

static struct nv50_bios disp_bios;
static int disp_keep;               /* --keep: leave the channel running at exit (the picture stays) */

/* What the display engine needs from the core, and no more: the gate, the
 * interrupt line, the VRAM heap and instance memory (through the PRAMIN
 * window; no MMU, no BAR VMs, nothing of PFIFO/PGRAPH is touched). The
 * ROM from PROM for the IED scripts and the VPLL limits. */
static int disp_core_up(struct nv50_core *c)
{
    int r;
    if ((r = nv50_core_check(c)) != NV50_OK) { fprintf(stderr, "disp: card check failed (%d)\n", r); return 1; }
    if ((r = nv50_intr_init(c)) != NV50_OK) { fprintf(stderr, "disp: intr init failed (%d)\n", r); return 1; }
    if ((r = nv50_vram_init(c)) != NV50_OK) { fprintf(stderr, "disp: vram init failed (%d)\n", r); return 1; }
    if ((r = nv50_instmem_init(c)) != NV50_OK) { fprintf(stderr, "disp: instmem init failed (%d)\n", r); return 1; }
    if (bios_load(c, NULL, &disp_bios)) { fprintf(stderr, "disp: no VBIOS image from PROM\n"); return 1; }
    return 0;
}

static int disp_engine_up(struct nv50_core *c)
{
    int r;
    if ((r = nv50_disp_init(c, &disp_bios)) == NV50_OK) c->disp->keep_channel = disp_keep ? NV_TRUE : NV_FALSE;
    if (r != NV50_OK) {
        fprintf(stderr, "disp: init FAILED (%d); undone: c->disp %s, 0x61002c %08x, 0x610200 %08x\n", r,
                c->disp ? "STILL SET" : "cleared", nv_rd32(c, 0x61002c), nv_rd32(c, 0x610200));
        return 1;
    }
    return 0;
}

static int disp_bringup(struct nv50_core *c)
{
    return disp_core_up(c) || disp_engine_up(c);
}

/* Polls interrupts and supervisors for `ms` (nv50_disp_super_poll, the
 * VxD's timer entry); returns the stages run. */
static u32 disp_poll(struct nv50_core *c, u32 ms)
{
    static u64 last_watch;
    u64 start = os_time_us();
    u32 run = 0;
    while (os_time_us() - start < (u64)ms * 1000ull) {
        if (nv50_disp_super_poll(c)) run++;
        if (os_time_us() - last_watch >= 20000ull) {    /* the VxD's tick: every 20 ms */
            nv50_disp_watch(c);
            last_watch = os_time_us();
        }
        os_sleep_us(1000);
    }
    return run;
}

/* The explicit fini at the end of a disp command (nv50_core_close would do
 * it too): the state it leaves is the point of the M7 preparation. */
static void disp_down(struct nv50_core *c, const char *what)
{
    u64 t0 = os_time_us();
    nv50_disp_fini(c);
    printf("%s: fini took %llu ms: 0x610200 %08x, 0x61002c %08x 0x610028 %08x, INTR_1 %08x SUPERVISOR %08x, head 0 raster %08x/%08x SOR0 %08x/%08x (assembly/armed)\n",
           what, (unsigned long long)((os_time_us() - t0) / 1000), nv_rd32(c, 0x610200), nv_rd32(c, 0x61002c),
           nv_rd32(c, 0x610028), nv_rd32(c, 0x610024), nv_rd32(c, 0x610030), nv_rd32(c, 0x610af8), nv_rd32(c, 0x610afc),
           nv_rd32(c, 0x610b70), nv_rd32(c, 0x610b74));
}

static u32 disp_cycles = 1;         /* --cycles N */

static void disp_summary(struct nv50_core *c, const char *what)
{
    struct nv50_disp *d = c->disp;
    printf("%s: supervisors seen %u run %u pending %02x, errors %u, vblanks %u/%u, INTR_1 %08x SUPERVISOR %08x, core 0x610200 %08x\n",
           what, d->super_seen, d->super_run, d->super_pending, d->errors, d->vblank[0], d->vblank[1],
           nv_rd32(c, 0x610024), nv_rd32(c, 0x610030), nv_rd32(c, 0x610200));
}

/* disp-reset: the PDISPLAY reset alone (the display recovery plan's 12.3:
 * M1, does it clear a channel busy for good; M2, does a disp-set after it
 * show a picture). The gate only: nothing else of the card is brought up. */
static int cmd_disp_reset(struct nv50_core *c)
{
    int r;
    if ((r = nv50_core_check(c)) != NV50_OK) { fprintf(stderr, "disp-reset: card check failed (%d)\n", r); return 1; }
    nv50_disp_reset(c);
    printf("disp-reset: 0x610200 %08x 0x610030 %08x 0x6194e8 %08x 0x610010 %08x PMC_ENABLE %08x INTR_1 %08x\n",
           nv_rd32(c, 0x610200), nv_rd32(c, 0x610030), nv_rd32(c, 0x6194e8), nv_rd32(c, 0x610010), nv_rd32(c, 0x000200),
           nv_rd32(c, 0x610024));
    return 0;
}

/* hpd-state [--watch s] [--ack] (the robustness plan's S15 part 3, RQ5):
 * the hotplug pins through the registers of nouveau's gpio/nv50.c. A
 * connector's hpd bits name a GPIO function (nv50_conn_hpd_func), the GPIO
 * table names its line, the line's input level is bit 2 of its nibble in
 * 0xe104/0xe108/0xe280/0xe284 (nv50_gpio_sense), and "plugged" is that
 * level against the entry's log1 (nv50_gpio_get). 0xe050 enables the GPIO
 * interrupt, 0xe054 latches its edges: bits 0-15 HI on lines 0-15
 * (nouveau's PLUG for a hotplug line), bits 16-31 LO (UNPLUG)
 * (nv50_gpio_intr_stat, nvkm_uconn_uevent_gpio). Reads only, but --ack
 * writes 0xe054 back first, the ack of nouveau's handler, so that the
 * latches show only what comes after. --watch s polls every 20 ms for s
 * seconds (at most 3600) and prints every change of a hotplug pin or of
 * 0xe054. With --rom f and no card: the connectors' lines only. */
#define HPD_MAX 8
struct hpd_pin { u32 conn, line; u8 type, func, log1; int sense, plugged; };

static const char *conn_type_name(u8 t)
{
    switch (t) {
    case NV50_DCB_CONNECTOR_VGA:   return "VGA";
    case NV50_DCB_CONNECTOR_DVI_I: return "DVI-I";
    case NV50_DCB_CONNECTOR_DVI_D: return "DVI-D";
    case NV50_DCB_CONNECTOR_NONE:  return "none";
    default:                       return "other";
    }
}

static void hpd_edges(u32 v)
{
    u32 i;
    for (i = 0; i < 16; i++) {
        if (v & (1u << i))         printf(" line %u HI", i);
        if (v & (0x10000u << i))   printf(" line %u LO", i);
    }
    if (!v) printf(" none");
}

static u32 hpd_read(struct nv50_core *c, const struct nv50_bios *b, struct hpd_pin *pin, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++) {
        pin[i].sense = nv50_gpio_sense(c, pin[i].line);
        pin[i].plugged = nv50_gpio_get(c, b, pin[i].func, (u8)pin[i].line);
    }
    return nv_rd32(c, 0x00e054);
}

static int cmd_hpd_state(struct nv50_core *c, const char *rom_file, u32 watch_s, int ack)
{
    struct nv50_bios b;
    struct nv50_conn_entry ce;
    struct nv50_dcb_gpio g;
    struct hpd_pin pin[HPD_MAX], was[HPD_MAX];
    u8 ver, hdr, cnt, len, i;
    u32 n = 0, k, intr, intr_was;
    u64 t0;

    if (bios_load(rom_file ? NULL : c, rom_file, &b)) return 1;
    if (!nv50_conn_table(&b, &ver, &hdr, &cnt, &len)) { fprintf(stderr, "hpd-state: no connector table\n"); return 1; }
    printf("hpd-state: connector table %x.%x, %u entries; the GPIO table's used entries:\n", ver >> 4, ver & 15, cnt);
    for (k = 0; nv50_dcb_gpio_parse(&b, (int)k, &ver, &len, &g); k++) {
        if (g.func == NV50_DCB_GPIO_UNUSED) continue;
        printf("  gpio %u: func %02x line %u log0 %u log1 %u", k, g.func, g.line, g.log0, g.log1);
        if (c && !rom_file && g.func != NV50_DCB_GPIO_UNUSED && g.line < 32) printf(", pin %d", nv50_gpio_sense(c, g.line));
        printf("\n");
    }
    for (i = 0; i < cnt; i++) {
        u8 f;
        if (!nv50_conn_parse(&b, i, &ver, &len, &ce) || ce.type == NV50_DCB_CONNECTOR_NONE) continue;
        f = nv50_conn_hpd_func(ce.hpd);
        printf("connector %u (%s, type %02x): hpd bits %02x", i, conn_type_name(ce.type), ce.type, ce.hpd);
        if (f == NV50_DCB_GPIO_UNUSED) { printf(": no hotplug function\n"); continue; }
        if (!nv50_dcb_gpio_match(&b, f, 0xff, &ver, &len, &g)) { printf(": func %02x, NOT in the GPIO table\n", f); continue; }
        printf(" -> func %02x -> line %u (log1 %u)\n", f, g.line, g.log1);
        if (n < HPD_MAX) {
            pin[n].conn = i; pin[n].line = g.line; pin[n].type = ce.type; pin[n].func = f; pin[n].log1 = g.log1;
            n++;
        }
    }
    if (rom_file) return 0;

    printf("0xe050 (enable) %08x, 0xe054 (latched) %08x:", nv_rd32(c, 0x00e050), nv_rd32(c, 0x00e054));
    hpd_edges(nv_rd32(c, 0x00e054));
    printf("\n");
    if (ack) {
        NV_SRC("subdev/gpio/nv50.c:101 nv50_gpio_intr_stat ack");
        nv_wr32(c, 0x00e054, nv_rd32(c, 0x00e054));
        printf("--ack: 0xe054 written back, now %08x\n", nv_rd32(c, 0x00e054));
    }
    intr = hpd_read(c, &b, pin, n);
    for (k = 0; k < n; k++)
        printf("connector %u line %u: pin %d, %s\n", pin[k].conn, pin[k].line, pin[k].sense,
               pin[k].plugged > 0 ? "PLUGGED (nvkm_gpio_get 1)" : pin[k].plugged == 0 ? "not plugged (nvkm_gpio_get 0)" : "unknown");
    if (!watch_s) return 0;
    if (watch_s > 3600) watch_s = 3600;
    printf("hpd-state: watching for %u s (every 20 ms)\n", watch_s);
    fflush(stdout);
    t0 = os_time_us();
    while (os_time_us() - t0 < (u64)watch_s * 1000000ull) {
        os_memcpy(was, pin, sizeof was);
        intr_was = intr;
        os_sleep_us(20000);
        intr = hpd_read(c, &b, pin, n);
        for (k = 0; k < n; k++)
            if (pin[k].sense != was[k].sense)
                printf("+%8.3f s: connector %u line %u: pin %d -> %d, %s\n", (os_time_us() - t0) / 1e6, pin[k].conn,
                       pin[k].line, was[k].sense, pin[k].sense, pin[k].plugged > 0 ? "PLUGGED" : "not plugged");
        if (intr != intr_was) {
            printf("+%8.3f s: 0xe054 %08x -> %08x:", (os_time_us() - t0) / 1e6, intr_was, intr);
            hpd_edges(intr & ~intr_was);
            printf(" newly latched\n");
        }
        fflush(stdout);
    }
    printf("hpd-state: watch over; 0xe054 %08x\n", intr);
    for (k = 0; k < n; k++)
        printf("connector %u line %u: pin %d, %s\n", pin[k].conn, pin[k].line, pin[k].sense,
               pin[k].plugged > 0 ? "PLUGGED" : "not plugged");
    return 0;
}

/* disp-init [--dump f] [--hold s]: M3's check. The core channel comes up,
 * SET_NOTIFIER + UPDATE completes, GET_CAPABILITIES reads back, and the
 * supervisor/vblank interrupts seen are counted. */
static int cmd_disp_init(struct nv50_core *c, const char *dump_file, u32 hold)
{
    int r, bad = 0;
    u32 cycle;
    if (disp_core_up(c)) return 1;
    for (cycle = 0; cycle < disp_cycles; cycle++) {
        if (cycle) {
            disp_down(c, "cycle fini");
            printf("--- cycle %u ---\n", cycle + 1);
        }
        if (disp_engine_up(c)) return 1;
        disp_summary(c, "after init");
        r = nv50_evo_update(c, NV_TRUE, 2000);
        printf("update with notifier: %s\n", r ? "TIMEOUT" : "complete");
        if (r) bad = 1;
        r = nv50_evo_read_caps(c, 2000);
        printf("GET_CAPABILITIES: %s (%08x %08x)\n", r ? "TIMEOUT" : "read back", c->disp->caps[0], c->disp->caps[1]);
        if (r) bad = 1;
        disp_poll(c, hold ? hold * 1000 : 300);
        disp_summary(c, "after poll");
        if (c->disp->errors) bad = 1;
    }
    nv50_disp_log_mthd(c);
    if (dump_file) dump_to(dump_file);
    disp_down(c, "disp-init");
    printf("disp-init: %s\n", bad ? "FAILED" : "ok");
    return bad;
}

/* Colour bars (SMPTE order) with a 1-pixel white border and a 1-pixel
 * black line inside it, so cropping or scaling shows at the edges. */
static const char *fill_name = "bars";      /* --fill bars|grey|white: the picture inside the border */

static void fill_pattern(volatile u32 *p, u32 w, u32 h, u32 pitch)
{
    static const u32 bars[8] = { 0xffffff, 0xffff00, 0x00ffff, 0x00ff00, 0xff00ff, 0xff0000, 0x0000ff, 0x000000 };
    u32 x, y;
    for (y = 0; y < h; y++) {
        volatile u32 *row = p + (y * pitch) / 4;
        for (x = 0; x < w; x++) {
            u32 v;
            if (y == 0 || y == h - 1 || x == 0 || x == w - 1) v = 0xffffff;
            else if (y == 1 || y == h - 2 || x == 1 || x == w - 2) v = 0x000000;
            else if (!strcmp(fill_name, "grey")) v = 0x808080;
            else if (!strcmp(fill_name, "white")) v = 0xffffff;
            else if (!strcmp(fill_name, "black")) v = 0x000000;
            else if (y >= h * 3 / 4) v = ((x * 255) / (w - 1)) * 0x010101;   /* grey ramp */
            else v = bars[(x * 8) / w];
            row[x] = 0xff000000u | v;
        }
    }
}

/* "WxH" -> w, h; 0 on success */
static int parse_wh(const char *s, u32 *w, u32 *h)
{
    char *end;
    unsigned long a, b;
    if (!s) return -1;
    a = strtoul(s, &end, 10);
    if (end == s || *end != 'x') return -1;
    b = strtoul(end + 1, &end, 10);
    if (*end || !a || !b || a > 0x7fff || b > 0x7fff) return -1;
    *w = (u32)a;
    *h = (u32)b;
    return 0;
}

static int parse_scale(const char *s, u32 *scale)
{
    if (!s || !strcmp(s, "aspect")) *scale = NV50_DISP_SCALE_ASPECT;
    else if (!strcmp(s, "full")) *scale = NV50_DISP_SCALE_FULL;
    else if (!strcmp(s, "none")) *scale = NV50_DISP_SCALE_NONE;
    else if (!strcmp(s, "centre") || !strcmp(s, "center")) *scale = NV50_DISP_SCALE_CENTRE;
    else return -1;
    return 0;
}

/* The output timing (M6): the preferred detailed timing of the EDID read
 * over the output's I2C port, else CEA 1080p60 (also forced by --mode
 * 1920x1080, with no EDID read). 0, or -1 for an unusable --mode. */
static int output_timing(struct nv50_core *c, u32 outps, const char *mode, u32 src_w, u32 src_h, struct nv50_disp_timing *t)
{
    struct nv50_i2c_bus bus;
    struct nv50_edid id;
    u8 edid[NV50_EDID_MAX];
    u32 len, i, tried = 0, analog_only = 1;
    if (mode && strchr(mode, '@')) {          /* WxH@Hz: the analog policy's DMT/GTF timing */
        char wh[32];
        u32 w, h, hz = (u32)strtoul(strchr(mode, '@') + 1, NULL, 10), n = (u32)(strchr(mode, '@') - mode);
        if (n >= sizeof wh) n = sizeof wh - 1;
        memcpy(wh, mode, n);
        wh[n] = 0;
        if (parse_wh(wh, &w, &h) || nv50_disp_timing_std(w, h, hz, t) < 0) {
            fprintf(stderr, "disp-set: %s: no DMT or GTF timing\n", mode);
            return -1;
        }
        printf("output timing: %ux%u@%u (--mode): %u kHz, total %ux%u, sync %c%c, %u.%03u Hz\n", w, h, hz, t->clock, t->htotal,
               t->vtotal, t->nhsync ? '-' : '+', t->nvsync ? '-' : '+', nv50_timing_mhz(t) / 1000, nv50_timing_mhz(t) % 1000);
        return 0;
    }
    if (mode) {
        u32 w, h;
        if (parse_wh(mode, &w, &h) || nv50_disp_timing_dmt(w, h, t)) {
            fprintf(stderr, "disp-set: --mode takes a size of the DMT table (640x480, 800x600, 1024x768, 1280x1024, 1600x1200, 1920x1080, 1920x1200); the output timing comes from the EDID otherwise\n");
            return -1;
        }
        printf("output timing: %s %ux%u@60 (--mode): %u kHz, total %ux%u, sync %c%c\n", w == 1920 && h == 1080 ? "CEA" : "DMT", w, h,
               t->clock, t->htotal, t->vtotal, t->nhsync ? '-' : '+', t->nvsync ? '-' : '+');
        return 0;
    }
    /* the first output in the mask with an EDID gives the timing (the
     * TMDS sink's in a clone; M6) */
    for (i = 0; i < NV50_DISP_OUTPS; i++) {
        const struct nv50_dcb_output *o = &c->disp->outp[i];
        if (!(outps & (1u << i))) continue;
        if (o->type != NV50_DCB_OUTPUT_ANALOG) analog_only = 0;
        if (nv50_i2c_bus_open(c, &disp_bios, o->i2c_index, &bus)) continue;
        tried |= 1u << o->i2c_index;
        nv50_i2c_bus_init(&bus);
        if (nv50_edid_read(&bus, edid, &len, 20) == 0 && nv50_edid_parse(edid, &id, t) == 0 && id.preferred_valid) {
            printf("output timing: EDID preferred of %s %04x \"%s\" (dcb %u, i2c %u): %ux%u, %u kHz, total %ux%u\n", id.mfg,
                   id.product, id.name, i, o->i2c_index, t->hdisplay, t->vdisplay, t->clock, t->htotal, t->vtotal);
            return 0;
        }
    }
    /* no EDID: an analog monitor alone gets the source's own DMT raster
     * (it scales itself, as under VBE); anything with a TMDS sink CEA 1080p60 */
    if (analog_only && src_w && nv50_disp_timing_dmt(src_w, src_h, t) == 0) {
        printf("output timing: no EDID on i2c mask %x, analog only: DMT %ux%u@60 of the source (%u kHz, total %ux%u)\n", tried,
               src_w, src_h, t->clock, t->htotal, t->vtotal);
        return 0;
    }
    nv50_disp_timing_1080p60(t);
    printf("output timing: no usable EDID on i2c mask %x: CEA 1920x1080p60 fallback\n", tried);
    return 0;
}

/* ------------------------------------------------- the cursor (M8) */

static const char *curs_name;           /* --cursor quad|arrow|ibeam|mixed|colour */
static const char *curs_comp_name;      /* --curs-comp alpha|premult|xor (quad: default alpha; shapes: the converter's choice) */
static u32 curs_size = 64;              /* --curs-size for quad */
static s32 curs_x = 100, curs_y = 100;  /* --curs-at: the hot spot's position */
static int curs_walk;                   /* --curs-walk: move it around during --hold */
static u32 fb_bpp = 32;                 /* --bpp 8|32 */
static const char *lut_name = "ramp";   /* --lut ramp|inv (8 bpp) */

/* The quadrant test image: what each composition mode does with alpha
 * and colour. TL alpha ff white, TR alpha ff black, BL alpha 00 white,
 * BR alpha 80 red; a 2-pixel green (alpha ff) frame. */
static void curs_quad(u32 *img, u32 size)
{
    u32 x, y;
    for (y = 0; y < size; y++)
        for (x = 0; x < size; x++) {
            u32 v;
            if (x < 2 || y < 2 || x >= size - 2 || y >= size - 2) v = 0xff00ff00u;
            else if (x < size / 2 && y < size / 2) v = 0xffffffffu;
            else if (y < size / 2) v = 0xff000000u;
            else if (x < size / 2) v = 0x00ffffffu;
            else v = 0x80ff0000u;
            img[y * size + x] = v;
        }
}

/* A 32x32 mono CURSORSHAPE (AND then XOR, 4 bytes a row) as USER hands
 * them to SetCursor: "arrow" (black outline, white fill: opaque only),
 * "ibeam" (inverting only), "mixed" (the arrow with an inverting shadow),
 * "colour" (a 32 bpp colour cursor: AND then xRGB rows). */
static void setbit(u8 *m, u32 x, u32 y, int v)
{
    if (v) m[y * 4 + x / 8] |= (u8)(0x80 >> (x & 7));
    else   m[y * 4 + x / 8] &= (u8)~(0x80 >> (x & 7));
}

static u32 curs_shape(const char *name, u8 *bits, struct nv50_cursor_set_in *in)
{
    u8 *and_ = bits, *xor_ = bits + 128;
    u32 x, y;
    memset(in, 0, sizeof *in);
    in->width = in->height = 32;
    in->and_pitch = 4;
    in->xor_bpp = 1;
    in->hot_x = in->hot_y = 0;
    memset(and_, 0xff, 128);            /* all transparent */
    memset(xor_, 0x00, 128);
    if (!strcmp(name, "ibeam")) {
        in->hot_x = 7; in->hot_y = 15;
        for (y = 0; y < 32; y++) { setbit(and_, 7, y, 1); setbit(xor_, 7, y, 1); setbit(and_, 8, y, 1); setbit(xor_, 8, y, 1); }
        for (x = 3; x < 13; x++) { setbit(xor_, x, 0, 1); setbit(xor_, x, 1, 1); setbit(xor_, x, 30, 1); setbit(xor_, x, 31, 1); }
        return 128 + 128;
    }
    /* the arrow: rows 0..19, the outline black (AND 0 XOR 0), inside white (AND 0 XOR 1) */
    for (y = 0; y < 20; y++) {
        u32 w = y < 12 ? y + 1 : (y < 16 ? 12 - (y - 12) * 2 : 4);
        for (x = 0; x < w; x++) {
            int edge = (x == 0 || x == w - 1 || y == 19 || (y >= 12 && x >= w - 1));
            setbit(and_, x, y, 0);
            setbit(xor_, x, y, edge ? 0 : 1);
        }
    }
    if (!strcmp(name, "mixed"))         /* an inverting shadow to the right */
        for (y = 2; y < 20; y++) { u32 w = y < 12 ? y + 1 : 4; setbit(and_, w + 1, y, 1); setbit(xor_, w + 1, y, 1); }
    if (!strcmp(name, "colour")) {
        u8 *px = bits + 128;
        in->xor_bpp = 32;
        memset(px, 0, 32 * 32 * 4);
        for (y = 0; y < 20; y++) {
            u32 w = y < 12 ? y + 1 : (y < 16 ? 12 - (y - 12) * 2 : 4);
            for (x = 0; x < w; x++) {
                int edge = (x == 0 || x == w - 1 || y == 19 || (y >= 12 && x >= w - 1));
                u32 c = edge ? 0x000000 : (y < 10 ? 0xff8000 : 0x0080ff);
                memcpy(px + (y * 32 + x) * 4, &c, 4);
            }
        }
        return 128 + 32 * 32 * 4;
    }
    return 128 + 128;
}

static int parse_comp(const char *s, u32 *comp)
{
    if (!s) return -1;
    if (!strcmp(s, "alpha")) *comp = NV50_CURSOR_COMP_ALPHA;
    else if (!strcmp(s, "premult")) *comp = NV50_CURSOR_COMP_PREMULT;
    else if (!strcmp(s, "xor")) *comp = NV50_CURSOR_COMP_XOR;
    else return 1;
    return 0;
}

/* --cursor: the image into a BO, `cur` for the mode set; 0 ok, 1 error, 2 bad option */
static int curs_prepare(struct nv50_core *c, struct nv50_disp_cursor *cur, u32 *hot_x, u32 *hot_y)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    struct nv50_bo *bo;
    u32 *img = calloc(64 * 64, 4), comp;
    int r;

    memset(cur, 0, sizeof *cur);
    *hot_x = *hot_y = 0;
    if (!curs_name || !strcmp(curs_name, "none")) { free(img); return 0; }
    if (!strcmp(curs_name, "quad")) {
        if (curs_size != 32 && curs_size != 64) { fprintf(stderr, "disp-set: --curs-size takes 32 or 64\n"); free(img); return 2; }
        curs_quad(img, curs_size);      /* --curs-size 32: a packed 32x32 image, the layout the card does not read (docs/history/hardware-2026-12-13.md M8) */
        cur->size = curs_size;
        cur->comp = NV50_CURSOR_COMP_ALPHA;
    } else {
        struct nv50_cursor_set_in si;
        struct nv50_cursor_conv cv;
        u8 *bits = calloc(1, 128 + 32 * 32 * 4);
        si.bits_size = curs_shape(curs_name, bits, &si);
        nv50_cursor_convert(&si, bits, NULL, img, &cv);
        printf("cursor %s: %u opaque, %u inverting, %u clear -> %s (comp %u, %ux%u)%s\n", curs_name, cv.n_opaque, cv.n_invert,
               cv.n_clear, cv.mode == NV50_CURSOR_HW ? "hardware" : cv.mode == NV50_CURSOR_OFF ? "off" : "SOFTWARE", cv.comp,
               cv.size, cv.size, cv.mode == NV50_CURSOR_SOFT && !curs_comp_name ? " (shown anyway for the test; --curs-comp picks the mode)" : "");
        free(bits);
        cur->size = cv.size;
        cur->comp = cv.comp;
        *hot_x = si.hot_x;
        *hot_y = si.hot_y;
    }
    if (curs_comp_name) {
        if (parse_comp(curs_comp_name, &comp)) { fprintf(stderr, "disp-set: --curs-comp takes alpha, premult or xor\n"); free(img); return 2; }
        cur->comp = comp;
    }
    memset(&in, 0, sizeof in);
    in.size = NV50_CURS_IMAGE_BYTES;
    in.align = 0x1000;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.flags = NV50_BO_FLAG_CPU_MAP;
    if ((r = nv50_bo_alloc(c, &in, 0, &out)) != NV50_OK || !(bo = nv50_bo_lookup(c, out.handle)) || !bo->cpu) {
        fprintf(stderr, "disp-set: cursor BO alloc failed (%d)\n", r);
        free(img);
        return 1;
    }
    bo->kernel = NV_TRUE;
    memcpy((void *)bo->cpu, img, NV50_CURS_IMAGE_BYTES);
    os_wmb();
    cur->enable = NV_TRUE;
    cur->vram_offset = bo->vram_offset;
    printf("cursor: %s %ux%u comp %u at VRAM %llx, hot spot %u,%u, position %d,%d\n", curs_name, cur->size, cur->size, cur->comp,
           (unsigned long long)cur->vram_offset, *hot_x, *hot_y, curs_x, curs_y);
    free(img);
    return 0;
}

/* --curs-walk: a lap around the source rectangle, past the edges (negative
 * coordinates at the top-left, off the bottom-right), one position every
 * 20 ms, during the hold; then back to the --curs-at position */
static void curs_walk_run(struct nv50_core *c, u32 src_w, u32 src_h, u32 hot_x, u32 hot_y, u32 ms)
{
    u64 start = os_time_us();
    u32 step = 0;
    while (os_time_us() - start < (u64)ms * 1000ull) {
        s32 x, y, t = (s32)(step % 400);
        if (t < 100)      { x = -40 + t * ((s32)src_w + 80) / 100; y = -40; }
        else if (t < 200) { x = (s32)src_w + 40; y = -40 + (t - 100) * ((s32)src_h + 80) / 100; }
        else if (t < 300) { x = (s32)src_w + 40 - (t - 200) * ((s32)src_w + 80) / 100; y = (s32)src_h + 40; }
        else              { x = -40; y = (s32)src_h + 40 - (t - 300) * ((s32)src_h + 80) / 100; }
        nv50_curs_point(c, x - (s32)hot_x, y - (s32)hot_y);
        disp_poll(c, 20);
        step++;
    }
    nv50_curs_point(c, curs_x - (s32)hot_x, curs_y - (s32)hot_y);
    printf("cursor walk: %u positions written (%u waited for FREE, %u gave up)\n", step, c->disp->curs.free_waits,
           c->disp->curs.free_timeouts);
}

/* an 8 bpp framebuffer: the 32 bpp pattern reduced to a grey index (its
 * luma), and the LUT a grey ramp or its inverse (--lut inv) */
static void fill_pattern8(volatile u8 *p, u32 w, u32 h, u32 pitch)
{
    u32 *tmp = malloc(w * 4), x, y;
    for (y = 0; y < h; y++) {
        fill_pattern((volatile u32 *)tmp, w, 1, w * 4);
        for (x = 0; x < w; x++) {
            u32 v = tmp[x];
            u32 r = (v >> 16) & 0xff, g = (v >> 8) & 0xff, b = v & 0xff;
            p[y * pitch + x] = (u8)((r * 77 + g * 151 + b * 28) >> 8);
        }
        if (y >= h * 3 / 4) for (x = 0; x < w; x++) p[y * pitch + x] = (u8)((x * 255) / (w - 1));
    }
    free(tmp);
}

/* --out2 / --mode2 / --scale2: head 1 (the display policy's second screen) */
static u32 disp_outps2;
static const char *disp_mode2, *disp_scale2;
static u32 disp_flips;                  /* --flip-test N: N base flips on every head up, each timed per head */

/* --flip-test: HEAD_SET_OFFSET on every head up in one UPDATE (SCANOUT_BASE's
 * push), alternating between the framebuffer and a second offset, and for
 * each head the raster line at the push and when its OFFSET mirror (the
 * g84 list's 0x610a84 + h * 0x540 and the +4 copy) shows the new value:
 * does one UPDATE wait for both heads' vertical blanks, or does each head
 * take its own at its own blank? */
static void flip_test(struct nv50_core *c, u32 heads, u64 a, u64 b, u32 n)
{
    u32 k, h;
    for (k = 0; k < n; k++) {
        u64 target = (k & 1) ? b : a;
        u32 want = (u32)(target >> 8), line0[2], seen_line[2], seen_us[2], other[2];
        u64 t0;
        int r;
        for (h = 0; h < 2; h++) { line0[h] = nv_rd32(c, NV_PDISPLAY_HEAD_RG_VLINE(h)) & 0xffff; seen_us[h] = ~0u; seen_line[h] = 0; other[h] = 0; }
        t0 = os_time_us();
        r = nv50_disp_set_offset(c, heads, target);
        while (os_time_us() - t0 < 60000ull) {
            for (h = 0; h < 2; h++) {
                if (!(heads & (1u << h)) || seen_us[h] != ~0u) continue;
                if (nv_rd32(c, 0x610a88 + h * 0x540) == want) {
                    seen_us[h] = (u32)(os_time_us() - t0);
                    seen_line[h] = nv_rd32(c, NV_PDISPLAY_HEAD_RG_VLINE(h)) & 0xffff;
                    other[h] = nv_rd32(c, NV_PDISPLAY_HEAD_RG_VLINE(h ^ 1u)) & 0xffff;
                }
            }
            if ((!(heads & 1u) || seen_us[0] != ~0u) && (!(heads & 2u) || seen_us[1] != ~0u)) break;
        }
        printf("flip %u -> %llx (%d): pushed at lines %u/%u; head 0 took it after %d us at line %u (head 1 at %u); "
               "head 1 after %d us at line %u (head 0 at %u); mirrors %08x/%08x %08x/%08x\n", k, (unsigned long long)target, r,
               line0[0], line0[1], (int)seen_us[0], seen_line[0], other[0], (int)seen_us[1], seen_line[1], other[1],
               nv_rd32(c, 0x610a84), nv_rd32(c, 0x610a88), nv_rd32(c, 0x610a84 + 0x540), nv_rd32(c, 0x610a88 + 0x540));
        /* the same with the notifier: when does the UPDATE complete? */
        for (h = 0; h < 2; h++) line0[h] = nv_rd32(c, NV_PDISPLAY_HEAD_RG_VLINE(h)) & 0xffff;
        t0 = os_time_us();
        if (nv50_evo_wait(c, 2 * 2 + 3) == 0) {
            for (h = 0; h < 2; h++)
                if (heads & (1u << h)) nv50_evo_mthd1(c, 0x0860 + h * 0x400, (u32)(target >> 8));
            r = nv50_evo_update(c, NV_TRUE, 100);
            printf("        with the notifier (%d): pushed at lines %u/%u, done after %u us at lines %u/%u\n", r, line0[0], line0[1],
                   (u32)(os_time_us() - t0), nv_rd32(c, NV_PDISPLAY_HEAD_RG_VLINE(0)) & 0xffff,
                   nv_rd32(c, NV_PDISPLAY_HEAD_RG_VLINE(1)) & 0xffff);
        }
        disp_poll(c, 5 + (k % 7) * 3);           /* the next push at another point of the frames */
    }
}

/* disp-set [--out N] [--src WxH] [--scale m] [--mode 1920x1080] [--hold s] [--dump f]: M4, M6. */
static int cmd_disp_set(struct nv50_core *c, u32 outps, const char *mode, const char *src, const char *scale_name,
                        u32 hold, const char *dump_file)
{
    struct nv50_disp_timing t, t2;
    u32 scale2 = NV50_DISP_SCALE_ASPECT;
    struct nv50_disp_fb fb;
    struct nv50_disp_cursor cur;
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    struct nv50_bo *bo, *lut = NULL;
    u32 scale, src_w = 0, src_h = 0, cycle, hot_x = 0, hot_y = 0;
    int r, bad = 0;

    if (parse_scale(scale_name, &scale)) {
        fprintf(stderr, "disp-set: --scale takes none, centre, full or aspect\n");
        return 2;
    }
    if (src && parse_wh(src, &src_w, &src_h)) {
        fprintf(stderr, "disp-set: --src takes WxH\n");
        return 2;
    }
    if (disp_bringup(c)) return 1;
    disp_summary(c, "after init");

    if (!outps) {           /* the first TMDS output */
        u32 i;
        for (i = 0; i < NV50_DISP_OUTPS; i++)
            if (c->disp->outp_valid[i] && c->disp->outp[i].type == NV50_DCB_OUTPUT_TMDS) { outps = 1u << i; break; }
        if (!outps) { fprintf(stderr, "disp-set: no TMDS output in the DCB\n"); return 1; }
    }
    {
        u32 i;
        for (i = 0; i < NV50_DISP_OUTPS; i++) {
            if (!(outps & (1u << i))) continue;
            if (!c->disp->outp_valid[i]) { fprintf(stderr, "disp-set: no DCB entry %u\n", i); return 1; }
            printf("output: dcb %u %s or %x i2c %u\n", i, dcb_type_name(c->disp->outp[i].type), c->disp->outp[i].or_,
                   c->disp->outp[i].i2c_index);
            /* M5: the load detect before the DAC is attached (it would
             * disturb a driven output), the verdict recorded, never a condition */
            if (disp_load_detect && c->disp->outp[i].type == NV50_DCB_OUTPUT_ANALOG) {
                u32 dac;
                for (dac = 0; dac < NV50_DISP_DACS; dac++) if (c->disp->outp[i].or_ & (1u << dac)) break;
                if (dac < NV50_DISP_DACS) dac_load_detect(c, &disp_bios, dac);
            }
        }
    }
    if (output_timing(c, outps, mode, src_w, src_h, &t)) return 2;
    if (!src) { src_w = t.hdisplay; src_h = t.vdisplay; }
    if (disp_outps2) {
        u32 i;
        if (disp_scale2 && parse_scale(disp_scale2, &scale2)) { fprintf(stderr, "disp-set: --scale2 takes none, centre, full or aspect\n"); return 2; }
        for (i = 0; i < NV50_DISP_OUTPS; i++) {
            if (!(disp_outps2 & (1u << i))) continue;
            if (!c->disp->outp_valid[i]) { fprintf(stderr, "disp-set: no DCB entry %u\n", i); return 1; }
            printf("head 1 output: dcb %u %s or %x i2c %u\n", i, dcb_type_name(c->disp->outp[i].type), c->disp->outp[i].or_,
                   c->disp->outp[i].i2c_index);
        }
        printf("head 1: ");
        if (output_timing(c, disp_outps2, disp_mode2, src_w, src_h, &t2)) return 2;
    }

    if (fb_bpp != 8 && fb_bpp != 32) { fprintf(stderr, "disp-set: --bpp takes 8 or 32\n"); return 2; }
    memset(&in, 0, sizeof in);
    fb.pitch = (src_w * fb_bpp / 8 + 255) & ~255u;     /* the core surface pitch is a 256-byte multiple */
    in.size = (u64)fb.pitch * src_h;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.flags = NV50_BO_FLAG_CPU_MAP;
    if ((r = nv50_bo_alloc(c, &in, 0, &out)) != NV50_OK || !(bo = nv50_bo_lookup(c, out.handle)) || !bo->cpu) {
        fprintf(stderr, "disp-set: framebuffer BO alloc failed (%d)\n", r);
        return 1;
    }
    bo->kernel = NV_TRUE;
    fb.vram_offset = bo->vram_offset;
    fb.width = src_w;
    fb.height = src_h;
    fb.bpp = fb_bpp;
    fb.lut_offset = 0;
    fb.lut_mode = NV50_DISP_LUT_OFF;    /* 8 bpp: LORES regardless */
    if (fb_bpp == 8) {
        u32 pal[256], i;
        fill_pattern8((volatile u8 *)bo->cpu, fb.width, fb.height, fb.pitch);
        lut = nv50_bo_new_kernel(c, 0x1000, NV50_BO_FLAG_ZERO);
        if (!lut || !lut->cpu) { fprintf(stderr, "disp-set: LUT BO alloc failed\n"); return 1; }
        for (i = 0; i < 256; i++) {
            u32 v = !strcmp(lut_name, "inv") ? 255 - i : i;
            pal[i] = v << 16 | v << 8 | v;
        }
        nv50_disp_lut_write((volatile u16 *)lut->cpu, 0, 256, pal);
        os_wmb();
        fb.lut_offset = lut->vram_offset;
        printf("8 bpp: LUT %s at VRAM %llx\n", lut_name, (unsigned long long)fb.lut_offset);
    } else {
        fill_pattern((volatile u32 *)bo->cpu, fb.width, fb.height, fb.pitch);
    }
    printf("framebuffer: %ux%u pitch %u %u bpp at VRAM %llx (test pattern written through BAR1), scale %s\n", fb.width,
           fb.height, fb.pitch, fb.bpp, (unsigned long long)fb.vram_offset, scale_name ? scale_name : "aspect");
    if ((r = curs_prepare(c, &cur, &hot_x, &hot_y)) != 0) return r;

    for (cycle = 0; cycle < disp_cycles; cycle++) {
        if (cycle) {
            disp_down(c, "cycle fini");
            printf("--- cycle %u ---\n", cycle + 1);
            if (disp_engine_up(c)) return 1;
        }
        if (disp_outps2) {
            struct nv50_disp_head_cfg cfg[NV50_DISP_HEADS];
            memset(cfg, 0, sizeof cfg);
            cfg[0].state = NV50_HEADCFG_ON; cfg[0].outps = outps; cfg[0].t = t; cfg[0].scale = scale;
            cfg[0].cur = cur.enable ? &cur : NULL;
            cfg[1].state = NV50_HEADCFG_ON; cfg[1].outps = disp_outps2; cfg[1].t = t2; cfg[1].scale = scale2;
            cfg[1].cur = cur.enable ? &cur : NULL;
            r = nv50_disp_set_heads(c, cfg, &fb);
        } else {
            r = nv50_disp_set_mode(c, 0, outps, &t, &fb, scale, cur.enable ? &cur : NULL);
        }
        disp_summary(c, "after mode set");
        printf("disp-set: %s\n", r ? "FAILED" : "mode set complete");
        if (!r && disp_outps2) {
            u32 k;
            printf("head 1 armed: total %08x clock %08x; head 0 armed: total %08x clock %08x; owners SOR %08x %08x DAC %08x %08x %08x\n",
                   nv_rd32(c, 0x610afc + 0x540), nv_rd32(c, 0x610ad4 + 0x540), nv_rd32(c, 0x610afc), nv_rd32(c, 0x610ad4),
                   nv_rd32(c, 0x610b74), nv_rd32(c, 0x610b7c), nv_rd32(c, 0x610b5c), nv_rd32(c, 0x610b64), nv_rd32(c, 0x610b6c));
            for (k = 0; k < NV50_DISP_DACS; k++)
                printf("DAC%u power 0x%06x = %08x\n", k, 0x61a004 + k * 0x800, nv_rd32(c, 0x61a004 + k * 0x800));
        }
        if (!r && cur.enable) {
            r = nv50_curs_point(c, curs_x - (s32)hot_x, curs_y - (s32)hot_y);
            if (disp_outps2) nv50_curs_point_head(c, 1, curs_x - (s32)hot_x, curs_y - (s32)hot_y);
            printf("cursor: point %d,%d written (%d); 0x610270 %08x FREE %u, 0x610280 %08x FREE %u\n", curs_x - (s32)hot_x,
                   curs_y - (s32)hot_y, r, nv_rd32(c, 0x610270), nv_rd32(c, 0x647008) & 0x3f, nv_rd32(c, 0x610280),
                   nv_rd32(c, 0x648008) & 0x3f);
        }
        if (r) {
            /* the recovery after a failed set (the --skip-super demonstration:
             * the lost stage's request acked, the next stages run from the
             * poll): watch it for 3 s */
            bad = 1;
            printf("polling 3 s after the failure (supervisor recovery)\n");
            disp_poll(c, 3000);
            disp_summary(c, "after the recovery poll");
        }
    }
    if (!bad) nv50_disp_log_mthd(c);
    if (!bad && disp_flips) flip_test(c, disp_outps2 ? 3u : 1u, fb.vram_offset, fb.vram_offset + 0x100u * ((fb.pitch * 16u) >> 8), disp_flips);
    if (dump_file) dump_to(dump_file);
    if (hold) {
        printf("holding %u s (capshot now)\n", hold);
        fflush(stdout);
        if (cur.enable && curs_walk) curs_walk_run(c, src_w, src_h, hot_x, hot_y, hold * 1000);
        else disp_poll(c, hold * 1000);
        disp_summary(c, "after hold");
    }
    disp_down(c, "disp-set");
    return bad;
}

/* ------------------------------------------------- native-set (M5/M7, the display policy): the api.h path */

static u32 pol_primary = 1, pol_secondary = 0, pol_scale1 = NV50_SCALE_CENTRE, pol_scale2 = NV50_SCALE_CENTRE,
           pol_scale3 = NV50_SCALE_CENTRE;
static u32 pol_refresh;                 /* --refresh N|optimal: mode_set_in.refresh */
static u32 then_primary;                /* --then-primary N: a second MODE_SET with that primary */
static u32 identify_s;                  /* --identify S: DISP_IDENTIFY on for S seconds during the hold */

static const char *screen_str(u32 s)
{
    return s == NV50_SCREEN_DIGITAL ? "digital" : s == NV50_SCREEN_ANALOG ? "analog" : "none";
}

static const char *sec_str(u32 w)
{
    switch (w) {
    case NV50_SEC_UP: return "up";
    case NV50_SEC_OFF: return "off (setting)";
    case NV50_SEC_NOSCREEN: return "off (no second screen)";
    case NV50_SEC_NOFIT: return "off (nothing fits)";
    case NV50_SEC_FAILED: return "FAILED";
    default: return "no mode set yet";
    }
}

static void print_ports(struct nv50_core *c)
{
    struct nv50_disp_ports_out po;
    u32 i;
    int r = nv50_disp_ports(c, &po);
    printf("DISP_PORTS -> %d: state %u, %u screen(s)", r, po.state, po.screens);
    if (po.blind) printf(" (none found: port %u blind)", po.blind);
    printf(", primary port %u, secondary port %u (%s)\n", po.primary, po.secondary, sec_str(po.sec_why));
    for (i = 0; r == NV50_OK && i < NV50_PORT_MAX; i++) {
        static const char *const sockets[4] = { "", " (DVI)", " (VGA)", " (HDMI)" };
        const struct nv50_port_info *p = &po.port[i];
        if (p->dcb_dac == ~0u && p->dcb_tmds == ~0u) continue;      /* the board has no such port */
        printf("  port %u%s: %s screen \"%s\"%s, dcb DAC %d TMDS %d, preferred %ux%u@%u, head %d%s", i + 1, sockets[p->socket & 3], screen_str(p->screen),
               (const char *)p->name, p->edid ? " (EDID)" : "", (int)p->dcb_dac, (int)p->dcb_tmds, p->pref_width, p->pref_height,
               p->pref_refresh, (int)p->head, p->head != ~0u ? "" : " (not driven)");
        if (p->head != ~0u) printf(": %ux%u@%u scale %u", p->width, p->height, p->refresh, p->scale);
        printf("\n");
    }
}

/* native-set: what nv50core.vxd does for nv50.drv, on Linux: the full core
 * init (as the VxD's), MODE_LIST for the primary (the probe: ROM, DCB, the
 * ports' EDIDs and the DAC load detect; each mode's verdict), DISP_PORTS,
 * MODE_SET with the policy asked (--primary 1|2|3, --secondary on|off,
 * --scale1/--scale2/--scale3, --refresh), the pattern drawn at mode_set_out.fb_offset
 * through BAR1, a hold with the supervisor poll (the VxD's tick), then
 * MODE_RELEASE with the policy asked (fini by default, so the engine is
 * down at exit; leave keeps the picture). */
static int cmd_native_set(struct nv50_core *c, const char *src, u32 hold, const char *release_name)
{
    static struct nv50_mode_list_out list;
    struct nv50_mode_list_in li;
    struct nv50_mode_set_in in;
    struct nv50_mode_set_out out;
    struct nv50_info info;
    u32 src_w = 1024, src_h = 768, i, k, id = ~0u, policy;
    int r;

    if (src && parse_wh(src, &src_w, &src_h)) { fprintf(stderr, "native-set: --src takes WxH\n"); return 2; }
    if (fb_bpp != 8 && fb_bpp != 32) { fprintf(stderr, "native-set: --bpp takes 8 or 32\n"); return 2; }
    if (!release_name || !strcmp(release_name, "fini")) policy = NV50_PARK_FINI;
    else if (!strcmp(release_name, "leave")) policy = NV50_PARK_LEAVE;
    else if (!strcmp(release_name, "full")) policy = NV50_PARK_FULL;
    else { fprintf(stderr, "native-set: --release takes leave, fini or full\n"); return 2; }

    if (bringup_init(c)) return 1;
    memset(&li, 0, sizeof li);
    li.primary = pol_primary;
    r = nv50_mode_list(c, &li, &list);
    printf("MODE_LIST (primary %u) -> %d: %u mode(s)%s\n", pol_primary, r, list.count,
           list.count && (list.modes[0].flags & NV50_MODEF_NATIVE) ? " (native)" : "");
    if (r != NV50_OK) return 1;
    for (i = 0; i < list.count; i++) {
        const struct nv50_mode *m = &list.modes[i];
        if (m->width == src_w && m->height == src_h && m->bpp == fb_bpp) id = i;
        if (m->bpp != 32) continue;
        printf("  %4ux%-4u %s", m->width, m->height, m->flags & NV50_MODEF_FITS ? "fits" : "DOES NOT FIT");
        if (m->flags & NV50_MODEF_FITS) {
            printf(", default %u Hz, rates", m->refresh);
            for (k = 0; k < NV50_REFRESH_N; k++) if (m->refresh_mask & (1u << k)) printf(" %u", NV50_REFRESH_RATE(k));
        }
        printf("\n");
    }
    if (id == ~0u) { fprintf(stderr, "native-set: %ux%ux%u is not in the native table\n", src_w, src_h, fb_bpp); return 2; }
    print_ports(c);

    memset(&in, 0, sizeof in);
    in.id = id;
    in.refresh = pol_refresh;
    in.primary = pol_primary;
    in.secondary = pol_secondary;
    in.scale1 = pol_scale1;
    in.scale2 = pol_scale2;
    in.scale3 = pol_scale3;
    r = nv50_mode_set(c, &in, &out);
    printf("MODE_SET id %u (%ux%ux%u) refresh %u primary %u secondary %u scale %u/%u/%u -> %d: fb at VRAM %x pitch %u; "
           "head 0 port %u %ux%u@%u picture %ux%u; secondary port %u %ux%u@%u (%s)\n", id, src_w, src_h, fb_bpp, pol_refresh,
           pol_primary, pol_secondary, pol_scale1, pol_scale2, pol_scale3, r, out.fb_offset, out.fb_pitch, out.primary, out.out_width,
           out.out_height, out.refresh, out.view_width, out.view_height, out.secondary, out.sec_width, out.sec_height,
           out.sec_refresh, sec_str(out.sec_why));
    if (r != NV50_OK) {
        nv50_core_get_info(c, &info);
        printf("native-set: %s; disp state %u\n", r == NV50_ERR_RANGE ? "REFUSED (the primary cannot take the mode; the display "
               "driver would start in 640x480 at 60 Hz)" : "FAILED (the VBE fallback would run now)", info.disp_state);
        return 1;
    }
    nv50_core_get_info(c, &info);
    printf("GET_INFO after the set: state %u, screens %x, heads %x, primary port %u secondary port %u, %u Hz, dcb %d, fb_offset %x, "
           "timing %ux%u, curs_lin %s (%u page(s))\n", info.disp_state, info.disp_screens, info.disp_heads, info.disp_primary,
           info.disp_secondary, info.disp_refresh, (int)info.disp_outp, info.fb_offset, info.disp_out_width, info.disp_out_height,
           info.curs_lin ? "mapped" : "0", info.curs_heads);
    print_ports(c);
    /* the pattern where nv50.drv would draw: BAR1 offset fb_offset (the identity window) */
    if (!c->bar1.cpu || out.fb_offset + (u64)out.fb_pitch * out.height > c->bar1_ident) {
        fprintf(stderr, "native-set: no BAR1 mapping of the framebuffer\n");
    } else if (fb_bpp == 8) {
        fill_pattern8((volatile u8 *)((u8 *)c->bar1.cpu + out.fb_offset), out.width, out.height, out.fb_pitch);
    } else {
        fill_pattern((volatile u32 *)((u8 *)c->bar1.cpu + out.fb_offset), out.width, out.height, out.fb_pitch);
    }
    os_wmb();
    disp_summary(c, "after MODE_SET");
    if (identify_s) {
        r = nv50_disp_identify(c, 1);
        printf("DISP_IDENTIFY on -> %d: each screen shows its port's number for %u s (capshot now)\n", r, identify_s);
        fflush(stdout);
        disp_poll(c, identify_s * 1000);
        r = nv50_disp_identify(c, 0);
        printf("DISP_IDENTIFY off -> %d: the desktop again\n", r);
    }
    if (hold) {
        printf("holding %u s (capshot now; the supervisor poll runs as the VxD's tick does)\n", hold);
        fflush(stdout);
        disp_poll(c, hold * 1000);
        disp_summary(c, "after hold");
    }
    if (then_primary) {
        /* the other port primary in the same session: the ORs move between
         * the heads in one UPDATE (the tab's primary change) */
        in.primary = then_primary;
        r = nv50_mode_set(c, &in, &out);
        printf("MODE_SET again with primary %u -> %d: head 0 port %u %ux%u@%u; secondary port %u %ux%u@%u (%s)\n", then_primary, r,
               out.primary, out.out_width, out.out_height, out.refresh, out.secondary, out.sec_width, out.sec_height, out.sec_refresh,
               sec_str(out.sec_why));
        disp_summary(c, "after the second MODE_SET");
        if (hold) {
            printf("holding %u s again (capshot now)\n", hold);
            fflush(stdout);
            disp_poll(c, hold * 1000);
        }
    }
    r = nv50_mode_release(c, NV50_RELEASE_OTHER, policy);
    nv50_core_get_info(c, &info);
    printf("MODE_RELEASE (%s) -> %d: state %u, heads %x, engine %s\n", release_name ? release_name : "fini", r, info.disp_state,
           info.disp_heads, c->disp ? "still up" : "down");
    return 0;
}

/* vbe-fb: every VBE mode's PhysBasePtr is BAR3 + 16 MiB. Which memory is
 * behind it, before and after nv50_core_init? Reads only: BAR3 + 16 MiB +
 * off against BAR1 + off (VRAM off: BAR1 is linear before init and the
 * identity window after it) and, after init, against instance memory +
 * 16 MiB + off read through the PRAMIN window (0x1700), which does not go
 * through BAR3's VM, but only where the carve-out reaches: since BAR3's
 * split (bar.c, NV50_BAR3_VBE_OFFSET) it ends at BAR3 + 16 MiB, and the
 * same address would be the VBIOS's last 1 MiB (rule 6) or past the end
 * of VRAM. With the alias every offset should equal BAR1's. A block of
 * zeros or ones compares equal with anything, so the count of words that
 * are neither is printed. */
#define VBEFB_BASE  0x1000000u
#define VBEFB_WORDS 4096u
static void vbe_fb_pass(const char *when, int after_init)
{
    static const u32 offs[] = { 0x000000, 0x020000, 0x100000, 0x200000, 0x800000, 0xfe0000 };
    u32 k, i, same = 0;
    printf("%s: 0x1700 %08x  0x1704 %08x  0x1708 %08x  0x170c %08x\n", when, nv_rd32(&core, 0x1700), nv_rd32(&core, 0x1704),
           nv_rd32(&core, 0x1708), nv_rd32(&core, 0x170c));
    for (k = 0; k < NV_ARRAY_SIZE(offs); k++) {
        u32 off = offs[k], eq1 = 0, eqi = 0, live = 0, first = 0, first1 = 0, firsti = 0;
        nv_bool saved = core.bar3_ready;
        /* instance memory + 16 MiB + off only inside the carve-out */
        int in_im = after_init && core.im_size >= (u64)VBEFB_BASE + off + VBEFB_WORDS * 4;
        for (i = 0; i < VBEFB_WORDS; i++) {
            u32 a = os_rd32(&core.bar3, VBEFB_BASE + off + i * 4);
            u32 b = os_rd32(&core.bar1, off + i * 4);
            u32 m = 0;
            if (in_im) {
                core.bar3_ready = NV_FALSE;                 /* through the PRAMIN window, not BAR3 */
                m = nv50_instmem_rd32(&core, core.im_base + VBEFB_BASE + off + i * 4);
                core.bar3_ready = saved;
            }
            if (!i) { first = a; first1 = b; firsti = m; }
            if (a == b) eq1++;
            if (a == m) eqi++;
            if (a != 0 && a != 0xffffffffu) live++;
        }
        if (eq1 == VBEFB_WORDS) same++;
        printf("  BAR3+16M+%06x: %4u of %u words equal BAR1+%06x (VRAM %06x)", off, eq1, VBEFB_WORDS, off, off);
        if (in_im)
            printf(", %4u equal instmem+16M+%06x (VRAM %llx)", eqi, off, (unsigned long long)(core.im_base + VBEFB_BASE + off));
        else if (after_init)
            printf(", instmem: not there (the carve-out ends at BAR3 + %llu KiB)", (unsigned long long)(core.im_size >> 10));
        printf("; %u neither 0 nor ~0; first word %08x / BAR1 %08x", live, first, first1);
        if (in_im) printf(" / instmem %08x", firsti);
        printf("\n");
    }
    printf("  %s: BAR3 + 16 MiB %s VRAM 0 at %u of %u offsets\n", when, same == NV_ARRAY_SIZE(offs) ? "is" : "is NOT", same,
           NV_ARRAY_SIZE(offs));
}

static int cmd_vbe_fb(void)
{
    int r;
    if (!core.bar3.size || !core.bar1.size) { fprintf(stderr, "vbe-fb: BAR1 or BAR3 not mapped\n"); return 1; }
    vbe_fb_pass("before init (BARs linear)", 0);
    if ((r = bringup_init(&core)) != 0) return r;
    printf("instmem: %llu KiB at VRAM %llx, %llu KiB in use, BAR3 %u MiB; BAR3's VBE alias: VRAM [0, %llu KiB) at BAR3 + %u MiB\n",
           (unsigned long long)(core.im_size >> 10), (unsigned long long)core.im_base,
           (unsigned long long)(core.instmem.used >> 10), (u32)(core.bar3.size >> 20), (unsigned long long)(core.bar3_vbe >> 10),
           (u32)(NV50_BAR3_VBE_OFFSET >> 20));
    vbe_fb_pass("after init (BAR3 a VM)", 1);
    return 0;
}

/* storm-state: the card as the reproduction of the frozen boot found it
 * (docs/hw/display.md "What survives the VM's POST"), for the regression of
 * its fix: after init, with our interrupt service off, one read through
 * BAR1 at an address its VM does not map latches a BAR fault (0x100c90 bit
 * 31, PFIFO INTR bit 4, PMC_INTR bit 8); then PMC_INTR_EN = 1 and the
 * process ends without a fini, as a killed owner would: the BARs stay in VM
 * mode and the card asserts its line with nobody to take it. Undo with any
 * command that runs to its end (disp-init, init). Never leave the host
 * like this: with no handler on the line the kernel disables it. */
static int cmd_storm_state(void)
{
    u32 off, v;
    if (bringup_init(&core)) return 1;
    nv50_intr_fini(&core);
    off = (u32)core.bar1.size - 0x1000u;
    v = os_rd32(&core.bar1, off);
    printf("storm-state: BAR1 + %x (not mapped in its VM) read %08x: 0x100c90 %08x, PFIFO INTR %08x EN %08x, PMC_INTR %08x\n",
           off, v, nv_rd32(&core, 0x100c90), nv_rd32(&core, NV_PFIFO_INTR), nv_rd32(&core, NV_PFIFO_INTR_EN),
           nv_rd32(&core, NV_PMC_INTR_HOST));
    nv_wr32(&core, NV_PMC_INTR_EN_HOST, 0x00000001);
    printf("storm-state: PMC_INTR_EN %08x, 0x1708 %08x, 0x170c %08x; leaving without a fini\n", nv_rd32(&core, NV_PMC_INTR_EN_HOST),
           nv_rd32(&core, 0x1708), nv_rd32(&core, 0x170c));
    fflush(stdout);
    _exit(0);
}

/* ------------------------------------------------- hold-probe, destroy-probe */

/* What a step took and the core lock's longest hold in it
 * (os_lock_hold_take: the VxD holds it with interrupts off); the hold
 * returned, the step's time in hold_step_us. */
static u64 hold_step_us;
static u64 hold_line(const char *what, u64 t0)
{
    u32 n = 0;
    u64 m = os_lock_hold_take(&n);
    hold_step_us = os_time_us() - t0;
    printf("  %-46s %9.3f ms, the lock's longest hold %9.3f ms (%u holds)\n", what, hold_step_us / 1000.0, m / 1000.0, n);
    return m;
}

/* the bounds hw-test.sh checks: CHAN_DESTROY back within its wait (and
 * the lock let go meanwhile), each look of the reclaim brief */
#define HOLD_DESTROY_US     ((u64)(NV50_CHAN_DESTROY_MSEC + 100u) * 1000u)
#define HOLD_LOCK_US        ((u64)(NV50_CHAN_DESTROY_MSEC + 50u) * 1000u)
static int hold_check(const char *what, nv_bool bad)
{
    if (bad) printf("  BOUND EXCEEDED: %s\n", what);
    return bad ? 1 : 0;
}

static void chan_state(struct nv50_core *c, u32 id, const char *when)
{
    printf("  channel %u %s: IB get/put %u/%u, DMA get/put %08x/%08x, ref %u; CACHE1 channel %u, DMA get/put %08x/%08x, "
           "methods get/put %03x/%03x; PGRAPH_STATUS %08x, PFIFO_INTR %08x\n", id, when, nv_rd32(c, NV_USER_DMA_IB_GET(id)),
           nv_rd32(c, NV_USER_DMA_IB_PUT(id)), nv_rd32(c, NV_USER_DMA_DMA_GET(id)), nv_rd32(c, NV_USER_DMA_DMA_PUT(id)),
           nv_rd32(c, NV_USER_DMA_REF(id)), nv_rd32(c, NV_PFIFO_CACHE1_PUSH1) & NV_PFIFO_CACHE1_PUSH1_CHID__MASK,
           nv_rd32(c, NV_PFIFO_CACHE1_DMA_GET), nv_rd32(c, NV_PFIFO_CACHE1_DMA_PUT), nv_rd32(c, NV_PFIFO_CACHE1_GET),
           nv_rd32(c, NV_PFIFO_CACHE1_PUT), nv_rd32(c, NV_PGRAPH_STATUS), nv_rd32(c, NV_PFIFO_INTR));
}

/* hold-probe: how long the core lock is held by nv50_core_init, a channel's
 * creation (its run-list update and wait), fences and an idle channel's
 * destroy, and by the destroy of a channel stuck on a semaphore acquire
 * nothing releases (nouveau's nv84_fence_sync32 methods, the semaphore
 * word left at 0) with a tail of NOPs the pusher cannot fetch while it
 * waits; a channel created and fenced beside the stuck one; then whether
 * the next channel works (docs/hw/bringup.md "Known gaps"). */
#define HOLD_TAIL_PACKETS 16u       /* 16 x 2048 words after the acquire */
static int cmd_hold_probe(struct nv50_core *c)
{
    struct bringup_chan bc, b2;
    struct nv50_bo *sem;
    u64 t0, hold;
    u32 i, k, id;
    int bad = 0, r2;

    os_lock_hold_take(NULL);
    t0 = os_time_us();
    if (bringup_init(c)) return 1;
    printf("hold-probe: a working card\n");
    hold_line("nv50_core_init", t0);
    t0 = os_time_us();
    if (bringup_chan_open(c, &bc)) return 1;
    hold_line("CHAN_CREATE (run-list update and wait)", t0);
    t0 = os_time_us();
    for (i = 0; i < 3 && !bad; i++) bad = bringup_kick_wait(c, &bc, 2000);
    hold_line("three fence round trips", t0);
    t0 = os_time_us();
    bringup_chan_close(c, &bc);
    hold_line("CHAN_DESTROY, the channel idle", t0);
    if (bad) return 1;

    printf("hold-probe: a channel stuck on a semaphore acquire\n");
    sem = nv50_bo_new_kernel(c, 4096, NV50_BO_FLAG_ZERO);
    if (!sem || !sem->cpu) { printf("hold-probe: semaphore BO FAILED\n"); return 1; }
    if (bringup_chan_open(c, &bc) || bringup_kick_wait(c, &bc, 2000)) return 1;
    ((volatile u32 *)sem->cpu)[0] = 0;
    pb_space(&bc.pb, 8);
    pb_method1(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_SUBCHAN_DMA_SEMAPHORE, NV50_HANDLE_DMA_VRAM);
    pb_begin(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_SUBCHAN_SEMAPHORE_ADDRESS_HIGH, 4);
    pb_push(&bc.pb, (u32)(sem->gpu >> 32));
    pb_push(&bc.pb, (u32)sem->gpu);
    pb_push(&bc.pb, 1);
    pb_push(&bc.pb, NV50_M2MF_SUBCHAN_SEMAPHORE_TRIGGER_ACTION_ACQUIRE_GEQUAL);
    for (i = 0; i < HOLD_TAIL_PACKETS; i++) {
        if (!pb_space(&bc.pb, 2048)) { printf("hold-probe: no ring space\n"); return 1; }
        pb_begin_ni(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_GRAPH_NOP, 2047);
        for (k = 0; k < 2047; k++) pb_push(&bc.pb, 0);
    }
    if (pb_kick(&bc.pb)) { printf("hold-probe: kick FAILED\n"); return 1; }
    os_sleep_us(100000);
    chan_state(c, bc.out.chan, "100 ms after the kick");
    t0 = os_time_us();
    r2 = bringup_chan_open(c, &b2);
    hold_line("CHAN_CREATE beside it", t0);
    if (!r2) {
        t0 = os_time_us();
        r2 = bringup_kick_wait(c, &b2, 2000);
        hold_line(r2 ? "a fence beside it: NOT reached in 2 s" : "a fence beside it", t0);
        t0 = os_time_us();
        bringup_chan_close(c, &b2);
        hold_line("CHAN_DESTROY of that one", t0);
    }
    chan_state(c, bc.out.chan, "before its destroy");
    /* the ioctl's path (api.h CHAN_DESTROY), then the reaper as BO_STATS
     * runs it while the channel waits for it */
    id = bc.out.chan;
    t0 = os_time_us();
    r2 = nv50_chan_destroy_client(c, id);
    hold = hold_line(r2 ? "CHAN_DESTROY of the stuck channel: REFUSED" : "CHAN_DESTROY of the stuck channel", t0);
    bc.out.chan = 0;
    bad |= hold_check("CHAN_DESTROY's time or its lock hold", r2 || hold_step_us > HOLD_DESTROY_US || hold > HOLD_LOCK_US);
    if (c->chans[id].active) {
        printf("  channel %u handed to the reclaim (an orphan: %d)\n", id, c->chans[id].orphan);
        t0 = os_time_us();
        while (c->chans[id].active && os_time_us() - t0 < 15000000u) {
            os_sleep_us(500000);
            nv50_owner_reap(c);
        }
        hold = hold_line(c->chans[id].active ? "the reaper every 0.5 s: NOT destroyed in 15 s" :
                         "the reaper every 0.5 s until it is destroyed", t0);
        bad |= hold_check("the reclaim's teardown or its lock hold", c->chans[id].active || hold > HOLD_LOCK_US);
    }
    printf("  after: PGRAPH_STATUS %08x, PFIFO_INTR %08x, 0x32ec %08x\n", nv_rd32(c, NV_PGRAPH_STATUS),
           nv_rd32(c, NV_PFIFO_INTR), nv_rd32(c, NV_PFIFO_CACHE1_PLAYLIST_LEN));
    nv50_bo_free(c, sem->handle, 0, 0);

    printf("hold-probe: the next channel\n");
    t0 = os_time_us();
    r2 = bringup_chan_test(c) || bringup_fill_test(c);
    hold_line("chan-test and fill-test", t0);
    bad |= hold_check("the next channel", r2 != 0);
    printf("hold-probe: %s\n", bad ? "FAILED" : "done");
    return bad;
}

/* destroy-probe: a channel destroyed while PGRAPH runs a long job of it
 * that no fence was waited for. The job: M2MF copies of 32 MiB (pitch
 * 64 KiB, 512 lines), then the 3D query release (pb_fence's words) of a
 * token into a marker buffer that outlives the channel: its last write.
 * Calibrated first with a fresh channel, then the same job destroyed 20 ms
 * after its kick; the marker is read before, right after CHAN_DESTROY
 * returns and every 0.2 ms for twice the job's time, then a new channel's
 * chan-test and copy-test (docs/hw/bringup.md "Known gaps"). */
#define DP_LINE  65536u
#define DP_LINES 512u

static int dp_job(struct bringup_chan *bc, const struct nv50_bo *src, const struct nv50_bo *dst, const struct nv50_bo *mark,
                  u32 n, u32 token)
{
    struct pb *p = &bc->pb;
    u32 i;
    if (!pb_space(p, 4 + 12 * n + 5)) return 1;
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, NV50_M2MF_LAYOUT_IN_PITCH);
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, NV50_M2MF_LAYOUT_OUT_PITCH);
    for (i = 0; i < n; i++) {
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
        pb_push(p, (u32)(src->gpu >> 32));
        pb_push(p, (u32)(dst->gpu >> 32));
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 8);
        pb_push(p, (u32)src->gpu);
        pb_push(p, (u32)dst->gpu);
        pb_push(p, DP_LINE);            /* PITCH_IN */
        pb_push(p, DP_LINE);            /* PITCH_OUT */
        pb_push(p, DP_LINE);            /* LINE_LENGTH_IN */
        pb_push(p, DP_LINES);           /* LINE_COUNT */
        pb_push(p, NV50_M2MF_FORMAT_OUTPUT_INC_1 | NV50_M2MF_FORMAT_INPUT_INC_1);
        pb_push(p, 0);                  /* BUF_NOTIFY */
    }
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_QUERY_ADDRESS_HIGH, 4);
    pb_push64(p, mark->gpu);
    pb_push(p, token);
    pb_push(p, NV50_FENCE_QUERY_GET);
    return pb_kick(p);
}

/* the job of n copies with token on a fresh channel, waited for by its marker: ms, 0 none */
static u32 dp_timed(struct nv50_core *c, const struct nv50_bo *src, const struct nv50_bo *dst, const struct nv50_bo *mark,
                    u32 n, u32 token)
{
    struct bringup_chan bc;
    volatile u32 *m = (volatile u32 *)mark->cpu;
    u64 t0;
    u32 ms;
    if (bringup_chan_open(c, &bc) || bringup_kick_wait(c, &bc, 2000)) return 0;
    m[0] = 0;
    t0 = os_time_us();
    if (dp_job(&bc, src, dst, mark, n, token)) { bringup_chan_close(c, &bc); return 0; }
    while (m[0] != token && os_time_us() - t0 < 5000000u) os_sleep_us(100);
    ms = (u32)((os_time_us() - t0) / 1000u);
    bringup_chan_close(c, &bc);
    printf("destroy-probe: %u copies of 32 MiB: the marker %s after %u ms\n", n, m[0] == token ? "written" : "NOT written", ms);
    return m[0] == token ? (ms ? ms : 1) : 0;
}

static int cmd_destroy_probe(struct nv50_core *c)
{
    struct bringup_chan bc;
    struct nv50_bo *src, *dst, *mark;
    volatile u32 *m;
    u64 t0, t_ret, t_end, t_land = 0, t_idle = 0, t_reap = 0, hold;
    u32 n = 8, ms, full, before, after, id;
    int bad = 0, r;

    if (bringup_init(c)) return 1;
    src = nv50_bo_new_kernel(c, (u64)DP_LINE * DP_LINES, 0);
    dst = nv50_bo_new_kernel(c, (u64)DP_LINE * DP_LINES, 0);
    mark = nv50_bo_new_kernel(c, 4096, NV50_BO_FLAG_ZERO);
    if (!src || !dst || !mark || !mark->cpu) { printf("destroy-probe: BO alloc FAILED\n"); return 1; }
    m = (volatile u32 *)mark->cpu;
    if (!(ms = dp_timed(c, src, dst, mark, n, 1))) return 1;
    n = (n * 800u + ms - 1) / ms;
    if (n < 8) n = 8;
    if (n > 400) n = 400;
    if (!(full = dp_timed(c, src, dst, mark, n, 2))) return 1;

    printf("destroy-probe: the same job, its channel destroyed 20 ms after the kick, no fence waited for\n");
    if (bringup_chan_open(c, &bc) || bringup_kick_wait(c, &bc, 2000)) return 1;
    m[0] = 0;
    if (dp_job(&bc, src, dst, mark, n, 3)) { printf("destroy-probe: kick FAILED\n"); return 1; }
    os_sleep_us(20000);
    chan_state(c, bc.out.chan, "20 ms after the kick");
    before = m[0];
    id = bc.out.chan;
    bc.out.chan = 0;
    os_lock_hold_take(NULL);
    t0 = os_time_us();
    r = nv50_chan_destroy_client(c, id);          /* the ioctl's path (api.h CHAN_DESTROY) */
    t_ret = os_time_us();
    after = m[0];
    hold = hold_line(r ? "CHAN_DESTROY with the job running: REFUSED" : "CHAN_DESTROY with the job running", t0);
    bad |= hold_check("CHAN_DESTROY's time or its lock hold", r || hold_step_us > HOLD_DESTROY_US || hold > HOLD_LOCK_US);
    printf("  the marker: %08x before, %08x right after CHAN_DESTROY returned; PGRAPH_STATUS %08x; the channel %s\n", before,
           after, nv_rd32(c, NV_PGRAPH_STATUS), c->chans[id].active ? "handed to the reclaim" : "gone");
    t_end = t_ret + 2ull * full * 1000u + 500000u;
    if (after == 3) t_land = t_ret;
    while (os_time_us() < t_end) {
        u64 now = os_time_us();
        if (!t_land && m[0] == 3) t_land = now;
        if (!t_idle && !(nv_rd32(c, NV_PGRAPH_STATUS) & NV_PGRAPH_STATUS_ALL)) t_idle = now;
        if (t_land && t_idle && !c->chans[id].active) break;
        if (c->chans[id].active && now - t_reap >= 100000u) {   /* the reaper, as BO_ALLOC and BO_STATS run it */
            nv50_owner_reap(c);
            t_reap = now;
            if (!c->chans[id].active) printf("  the reaper destroyed it %.1f ms after CHAN_DESTROY returned\n", (now - t_ret) / 1000.0);
        }
        os_sleep_us(200);
    }
    if (t_reap) {
        hold = hold_line("the reaper every 0.1 s meanwhile", t_ret);
        bad |= hold_check("the reclaim's lock hold", hold > HOLD_LOCK_US);
    }
    bad |= hold_check("the channel reclaimed", c->chans[id].active);
    printf("  PGRAPH idle %s; the marker %08x; the channel %s\n", t_idle ? "seen" : "NOT seen", m[0],
           c->chans[id].active ? "STILL THERE" : "gone");
    if (t_idle) printf("  PGRAPH idle %.1f ms after CHAN_DESTROY returned, about %.1f ms after the kick (the job alone takes %u ms)\n",
                       (t_idle - t_ret) / 1000.0, (t_idle - t0) / 1000.0 + 20.0, full);
    if (after == 3)
        printf("destroy-probe: the job's last write landed BEFORE CHAN_DESTROY returned (it took %.1f ms)\n", (t_ret - t0) / 1000.0);
    else if (t_land)
        printf("destroy-probe: the job's last write landed %.1f ms AFTER CHAN_DESTROY returned\n", (t_land - t_ret) / 1000.0);
    else
        printf("destroy-probe: the job's last write NEVER landed (watched %.0f ms after CHAN_DESTROY returned)\n",
               (os_time_us() - t_ret) / 1000.0);

    printf("destroy-probe: the next channel\n");
    r = bringup_chan_test(c) || bringup_copy_test(c);
    bad |= hold_check("the next channel", r != 0);
    nv50_bo_free(c, mark->handle, 0, 0);
    nv50_bo_free(c, dst->handle, 0, 0);
    nv50_bo_free(c, src->handle, 0, 0);
    printf("destroy-probe: %s\n", bad ? "FAILED" : "done");
    return bad;
}

static int parse_scale_api(const char *s, u32 *v)
{
    if (!strcmp(s, "centre") || !strcmp(s, "center") || !strcmp(s, "centered") || !strcmp(s, "none")) *v = NV50_SCALE_CENTRE;
    else if (!strcmp(s, "full")) *v = NV50_SCALE_FULL;
    else if (!strcmp(s, "aspect")) *v = NV50_SCALE_ASPECT;
    else return -1;
    return 0;
}

int main(int argc, char **argv)
{
    int r, i, j, force = 0, hpd_ack = 0;
    u32 hold = 0, outps = 0, hpd_watch = 0;
    const char *rom_file = NULL, *save_file = NULL, *dump_file = NULL, *mode = NULL, *src = NULL, *scale = NULL;
    const char *release = NULL;
    /* report has its own arguments (its --out is a folder, not disp-set's
     * DCB index) and its own read-only open, never nv50_core_open */
    if (argc >= 2 && !strcmp(argv[1], "report")) {
        if (getenv("NV50_DEBUG")) os_log_set_level(OS_LOG_DBG);
        return cmd_report(argc - 2, argv + 2);
    }
    for (i = j = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--force")) force = 1;
        else if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom_file = argv[++i];
        else if (!strcmp(argv[i], "--chipset") && i + 1 < argc) rom_chipset = (u32)strtoul(argv[++i], NULL, 16);
        else if (!strcmp(argv[i], "--subsys") && i + 1 < argc) {
            unsigned v = 0, d = 0;
            char tail;
            if (sscanf(argv[++i], "%4x:%4x%c", &v, &d, &tail) != 2 || !(v | d)) {
                fprintf(stderr, "--subsys: VVVV:DDDD in hex, not %s\n", argv[i]);
                return 2;
            }
            rom_subsys = (u32)v | (u32)d << 16;
        }
        else if (!strcmp(argv[i], "--save") && i + 1 < argc) save_file = argv[++i];
        else if (!strcmp(argv[i], "--dump") && i + 1 < argc) dump_file = argv[++i];
        else if (!strcmp(argv[i], "--mode") && i + 1 < argc) mode = argv[++i];
        else if (!strcmp(argv[i], "--src") && i + 1 < argc) src = argv[++i];
        else if (!strcmp(argv[i], "--scale") && i + 1 < argc) scale = argv[++i];
        else if (!strcmp(argv[i], "--fill") && i + 1 < argc) fill_name = argv[++i];
        else if (!strcmp(argv[i], "--overscan") && i + 1 < argc) nv50_disp_overscan_color = (u32)strtoul(argv[++i], NULL, 16);
        else if (!strcmp(argv[i], "--hold") && i + 1 < argc) hold = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) {
            /* a DCB index, or a comma list of them (clone: --out 1,2); repeatable */
            const char *p = argv[++i];
            while (*p) {
                char *end;
                unsigned long v = strtoul(p, &end, 0);
                if (end == p || v >= NV50_DISP_OUTPS) { fprintf(stderr, "--out: bad DCB index in %s\n", argv[i]); return 2; }
                outps |= 1u << v;
                p = *end == ',' ? end + 1 : end;
            }
        }
        else if (!strcmp(argv[i], "--out2") && i + 1 < argc) {
            const char *p = argv[++i];
            while (*p) {
                char *end;
                unsigned long v = strtoul(p, &end, 0);
                if (end == p || v >= NV50_DISP_OUTPS) { fprintf(stderr, "--out2: bad DCB index in %s\n", argv[i]); return 2; }
                disp_outps2 |= 1u << v;
                p = *end == ',' ? end + 1 : end;
            }
        }
        else if (!strcmp(argv[i], "--mode2") && i + 1 < argc) disp_mode2 = argv[++i];
        else if (!strcmp(argv[i], "--flip-test") && i + 1 < argc) disp_flips = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--identify") && i + 1 < argc) identify_s = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--then-primary") && i + 1 < argc) then_primary = (u32)strtoul(argv[++i], NULL, 0);
        /* disp-set's head 1, or native-set's policy (parsed below, once the command is known) */
        else if (!strcmp(argv[i], "--scale2") && i + 1 < argc) disp_scale2 = argv[++i];
        else if (!strcmp(argv[i], "--load-detect")) disp_load_detect = 1;
        else if (!strcmp(argv[i], "--primary") && i + 1 < argc) pol_primary = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--secondary") && i + 1 < argc) { i++; pol_secondary = !strcmp(argv[i], "on") || !strcmp(argv[i], "1"); }
        else if (!strcmp(argv[i], "--scale1") && i + 1 < argc) {
            if (parse_scale_api(argv[i + 1], &pol_scale1)) { fprintf(stderr, "--scale1 takes centre, full or aspect\n"); return 2; }
            i++;
        }
        else if (!strcmp(argv[i], "--scale3") && i + 1 < argc) {
            if (parse_scale_api(argv[i + 1], &pol_scale3)) { fprintf(stderr, "--scale3 takes centre, full or aspect\n"); return 2; }
            i++;
        }
        else if (!strcmp(argv[i], "--refresh") && i + 1 < argc) { i++; pol_refresh = !strcmp(argv[i], "optimal") ? NV50_REFRESH_OPTIMAL : (u32)strtoul(argv[i], NULL, 0); }
        else if (!strcmp(argv[i], "--release") && i + 1 < argc) release = argv[++i];
        else if (!strcmp(argv[i], "--cycles") && i + 1 < argc) disp_cycles = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--keep")) disp_keep = 1;
        else if (!strcmp(argv[i], "--bpp") && i + 1 < argc) fb_bpp = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--lut") && i + 1 < argc) lut_name = argv[++i];
        else if (!strcmp(argv[i], "--cursor") && i + 1 < argc) curs_name = argv[++i];
        else if (!strcmp(argv[i], "--curs-comp") && i + 1 < argc) curs_comp_name = argv[++i];
        else if (!strcmp(argv[i], "--curs-size") && i + 1 < argc) curs_size = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--curs-at") && i + 1 < argc) { curs_x = (s32)strtol(argv[++i], NULL, 0); curs_y = strchr(argv[i], ',') ? (s32)strtol(strchr(argv[i], ',') + 1, NULL, 0) : curs_y; }
        else if (!strcmp(argv[i], "--curs-walk")) curs_walk = 1;
        else if (!strcmp(argv[i], "--no-cursor")) nv50_disp_hooks.no_curs = 1;
        else if (!strcmp(argv[i], "--fail-init") && i + 1 < argc) nv50_disp_hooks.fail_init = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--skip-super") && i + 1 < argc) nv50_disp_hooks.skip_super = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--fail-init-count") && i + 1 < argc) nv50_disp_hooks.fail_init_count = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--skip-super-at") && i + 1 < argc) skip_super_at = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--fail-set") && i + 1 < argc) nv50_disp_hooks.fail_set = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--early-take")) nv50_disp_hooks.early_take = 1;
        else if (!strcmp(argv[i], "--stick-intr")) nv50_disp_hooks.stick_intr = 1;
        else if (!strcmp(argv[i], "--fallback") && i + 1 < argc) nv50_disp_hooks.fallback = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--part") && i + 1 < argc) { if (parse_parts(argv[++i])) return 2; }
        else if (!strcmp(argv[i], "--regs") && i + 1 < argc) {
            if (parse_regs(argv[++i])) { fprintf(stderr, "--regs takes LO-HI in hex (610000-61ffff)\n"); return 2; }
        }
        else if (!strcmp(argv[i], "--watch") && i + 1 < argc) hpd_watch = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--ack")) hpd_ack = 1;
        else argv[j++] = argv[i];
    }
    argc = j;
    if (argc >= 2 && !strcmp(argv[1], "native-set") && disp_scale2 && parse_scale_api(disp_scale2, &pol_scale2)) {
        fprintf(stderr, "--scale2 takes centre, full or aspect\n");
        return 2;
    }
    if (argc < 2) {
        fprintf(stderr, "usage: nv50tool [--force] info|report [--out DIR] [/FUSE /BARSIZE /DACSENSE /I2C /EDID /DEEP]|clocks [--rom f] [measure]|peek|poke a v [a v]...|dump|rom|therm [auto|fixed N|vbios] [s]|fanctl [--rom f] [vbios] [s]|i2c scan|read A R [n]|write A R V [pri|busN]|vram-test|vbe-fb|storm-state|init|chan-test|fill-test|copy-test|sysmem-test|hold-probe|destroy-probe|stress|bios-trace [--rom f] [--chipset N] [--part P[,P]...] [--regs LO-HI]|dcb [--rom f] [--chipset N] [--subsys VVVV:DDDD] [--c0000]|bios-info --rom f [--chipset N] [--subsys VVVV:DDDD] [--c0000]|post [--force] [--part P[,P]...] [--regs LO-HI]|hpd-state [--rom f] [--ack] [--watch s]|disp-probe [--save f]|disp-state|disp-reset|disp-init [--dump f] [--hold s]|native-set [--primary 1|2|3] [--secondary on|off] [--scale1 m] [--scale2 m] [--scale3 m] [--refresh N|optimal] [--src WxH] [--bpp 8|32] [--identify s] [--then-primary N] [--hold s] [--release leave|fini|full]|disp-ports|disp-set [--out N[,M]] [--load-detect] [--src WxH] [--scale none|centre|full|aspect] [--mode WxH] [--out2 N[,M] [--mode2 WxH[@Hz]] [--scale2 m]] [--flip-test N] [--fill bars|grey|white|black] [--overscan RRGGBB] [--hold s] [--dump f] [--cycles N] [--keep] [--fail-init N] [--skip-super N] [--bpp 8|32] [--lut ramp|inv] [--cursor quad|arrow|ibeam|mixed|colour] [--curs-at X,Y] [--curs-comp alpha|premult|xor] [--curs-size 32|64] [--curs-walk] [--no-cursor] ...; recovery tests: [--fail-init N] [--skip-super N] [--fail-set N] [--early-take] [--stick-intr] [--fallback 0|1|2]\n");
        return 2;
    }
    if (getenv("NV50_DEBUG")) os_log_set_level(OS_LOG_DBG);
    if (!strcmp(argv[1], "bios-trace") && rom_file)
        return cmd_bios_trace(NULL, rom_file);       /* no card needed */
    if (!strcmp(argv[1], "fanctl") && rom_file)
        return cmd_fanctl(NULL, rom_file, argc - 2, argv + 2);   /* the tables, no card */
    if (!strcmp(argv[1], "hpd-state") && rom_file)
        return cmd_hpd_state(NULL, rom_file, 0, 0);  /* the table mapping, no card */
    if (!strcmp(argv[1], "clocks") && rom_file && !(argc > 2 && !strcmp(argv[2], "measure")))
        return cmd_clocks(NULL, rom_file);           /* the performance table, no card */
    if (!strcmp(argv[1], "dcb") && rom_file) {
        nv_bool c0 = NV_FALSE;
        for (i = 2; i < argc; i++) if (!strcmp(argv[i], "--c0000")) c0 = NV_TRUE;
        return cmd_dcb(NULL, rom_file, c0);          /* the tables, no card */
    }
    if (!strcmp(argv[1], "bios-info")) {
        nv_bool c0 = NV_FALSE;
        for (i = 2; i < argc; i++) if (!strcmp(argv[i], "--c0000")) c0 = NV_TRUE;
        if (!rom_file) { fprintf(stderr, "bios-info: --rom f is needed\n"); return 2; }
        return cmd_bios_info(rom_file, c0);
    }
    if ((r = force ? nv50_core_open_any(&core) : nv50_core_open(&core)) != NV50_OK) {
        fprintf(stderr, "core open failed (%d)\n", r);
        return 1;
    }
    core.force_init = force ? NV_TRUE : NV_FALSE;
    if (skip_super_at) {
        pthread_t th;
        if (skip_super_at < 2 || skip_super_at > 3) { fprintf(stderr, "--skip-super-at takes 2 or 3\n"); nv50_core_close(&core); return 2; }
        if (pthread_create(&th, NULL, skip_super_watch, NULL)) { perror("pthread_create"); nv50_core_close(&core); return 1; }
        pthread_detach(th);
    }
    if      (!strcmp(argv[1], "info"))      r = cmd_info();
    else if (!strcmp(argv[1], "bios-trace")) r = cmd_bios_trace(&core, NULL);
    else if (!strcmp(argv[1], "post"))      r = cmd_post(&core, force);
    else if (!strcmp(argv[1], "clocks") && argc > 2 && !strcmp(argv[2], "measure")) { clocks_measure(&core); r = 0; }
    else if (!strcmp(argv[1], "clocks"))    r = cmd_clocks(&core, rom_file);
    else if (!strcmp(argv[1], "disp-probe")) r = cmd_disp_probe(&core, save_file);
    else if (!strcmp(argv[1], "disp-state")) { nv50_disp_log_state(&core, "disp-state (read only)"); r = 0; }
    else if (!strcmp(argv[1], "disp-reset")) r = cmd_disp_reset(&core);
    else if (!strcmp(argv[1], "hpd-state")) r = cmd_hpd_state(&core, NULL, hpd_watch, hpd_ack);
    else if (!strcmp(argv[1], "dcb"))       r = cmd_dcb(&core, NULL, NV_FALSE);
    else if (!strcmp(argv[1], "disp-init"))  r = cmd_disp_init(&core, dump_file, hold);
    else if (!strcmp(argv[1], "disp-set"))   r = cmd_disp_set(&core, outps, mode, src, scale, hold, dump_file);
    else if (!strcmp(argv[1], "native-set")) r = cmd_native_set(&core, src, hold, release);
    else if (!strcmp(argv[1], "disp-ports")) { r = bringup_init(&core); if (!r) print_ports(&core); }
    else if (!strcmp(argv[1], "peek"))      r = cmd_peek(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "poke"))      r = cmd_poke(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "dump"))      r = cmd_dump(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "rom"))       r = cmd_rom(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "therm"))     r = cmd_therm(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "i2c"))       r = cmd_i2c(&core, argc - 2, argv + 2);
    else if (!strcmp(argv[1], "fanctl"))    r = cmd_fanctl(&core, NULL, argc - 2, argv + 2);
    else if (!strcmp(argv[1], "vram-test")) r = cmd_vram_test();
    else if (!strcmp(argv[1], "vbe-fb"))    r = cmd_vbe_fb();
    else if (!strcmp(argv[1], "storm-state")) r = cmd_storm_state();
    else if (!strcmp(argv[1], "init")) {
        nv50_therm_event_init(&core);   /* as the VxD at load (nv50_therm_init), before the engines */
        r = bringup_init(&core);
    }
    else if (!strcmp(argv[1], "chan-test")) r = bringup_init(&core) || bringup_chan_test(&core);
    else if (!strcmp(argv[1], "fill-test")) r = bringup_init(&core) || bringup_fill_test(&core);
    else if (!strcmp(argv[1], "copy-test")) r = bringup_init(&core) || bringup_copy_test(&core);
    else if (!strcmp(argv[1], "sysmem-test")) r = bringup_init(&core) || bringup_sysmem_test(&core);
    else if (!strcmp(argv[1], "hold-probe")) r = cmd_hold_probe(&core);
    else if (!strcmp(argv[1], "destroy-probe")) r = cmd_destroy_probe(&core);
    else if (!strcmp(argv[1], "stress"))
        /* stress [seconds=60] [seed=1] [faults=1] */
        r = (stress_watch_setup(&core), bringup_init(&core)) ||
            bringup_stress(&core, argc > 2 ? (u32)strtoul(argv[2], NULL, 0) : 60,
                           0, argc > 3 ? (u32)strtoul(argv[3], NULL, 0) : 1,
                           argc > 4 ? atoi(argv[4]) : 1);
    else { fprintf(stderr, "unknown command %s\n", argv[1]); r = 2; }
    nv50_core_close(&core);
    return r;
}
