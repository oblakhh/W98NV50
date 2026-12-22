/* SPDX-License-Identifier: MIT */
/*
 * test_cardinfo.c - the card-information package's portable code
 * (tools/cardinfo): CRC-32 and SHA-256 against their published vectors,
 * the stored ZIP's structure, and the report on a synthetic G92 board
 * with a synthetic VBIOS (no real image: the VBIOS is NVIDIA's firmware).
 *
 * The card is core/tests/fake_os.c's in the GCC build (make test, built
 * with NV50_OS_MMIO_FUNCS like the core tests) and a register table in the
 * Open Watcom build (make watcom-check runs it built with wcc386 for
 * Linux). Checked: every register read lies outside the ranges of
 * docs/plans/tesla.md section 3.3 and the guard refused none; without
 * switches nothing is written while config 0x50 bit 0 (the ROM shadow) is
 * clear; with it set the PROM read clears it and puts it back (two
 * writes, the only ones without a switch), and says so loudly when it
 * does not read back; a running driver means no PROM read and no write;
 * /NOPROM and /PROM are no switches; a BOOT0 of 0 stops the walk after one
 * read; /DEEP writes and puts 0x1084 back; the decoded facts in
 * REPORT.TXT; BIOS.TXT (biosinfo.c): the image's facts, the tables decoded
 * and as hex, the init scripts walked in a dry run with their census, the
 * SUB and SUB_DIRECT targets, the conditions, the writes to the watched
 * registers, the THERM_EVENT_DETECT pattern, an unported opcode, the
 * runtime copy (its thermal table overwritten, as the real copies' are):
 * its scripts, thermal table, fan and performance table not judged, its
 * DCB, I2C and GPIO tables judged, a DCB nouveau repairs by subsystem (the
 * repaired entries, then the ROM's); the images in FIRMWARE/, not in
 * the ZIP; NV50INFO's screen lines (ci_screen_summary, ci_wrap) at most
 * 79 characters with the same words.
 *
 * With CI_OUT=dir the package of the first run is written there, with
 * CI_OUT_RT=dir the runtime copy's (tools/cardinfo/tests/test_check.py
 * reads their ZIPs back with Python's zipfile and runs
 * tools/cardinfo/check on them). With CI_SCREEN=REPORT.TXT it prints
 * NV50INFO's wrapped screen lines of that report and checks them.
 */
#include "report.h"
#include "pkg.h"
#include "nv50core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(NV50_OS_MMIO_FUNCS)
#include "fake_os.h"
#endif

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ---------------------------------------------------------------- the card */

#define ROM_SIZE 0x2000u
static u8 rom[ROM_SIZE];
static u8 cfg[256], bridge[64];
static u32 nreads, nwrites, bad_reads, prom_reads, ptimer;
static u32 last_bad;
static nv_bool shadow_on;
static nv_bool cfg50_stuck;                         /* bit 0 of config 0x50 cannot be set again */
static nv_bool c0_therm_damaged;                    /* the copy at C0000h has its thermal table overwritten */

#if defined(NV50_OS_MMIO_FUNCS)
static struct os_bar_map bar0;

static void card_reset(u32 boot0, u32 units)
{
    struct fake_cfg fc;
    memset(&fc, 0, sizeof fc);
    fc.boot0 = boot0 ? boot0 : 0xffffffffu;     /* fake_configure takes 0 as "the default" */
    fc.units = units;
    fc.vram_mb = 512;
    fake_configure(&fc);
    fake_log_quiet(1);
    os_device_open();
    os_bar_map(OS_BAR0_MMIO, 0, &bar0);
}
static void card_set(u32 off, u32 v) { fake_set_reg(off, v); }
static u32 card_rd(u32 off, u32 boot0) { return off == 0 ? boot0 : os_rd32(&bar0, off); }
static void card_wr(u32 off, u32 v) { os_wr32(&bar0, off, v); }
#else
/* a register table: what card_set stored, 0 elsewhere */
#define TAB_MAX 512u
static struct { u32 off, v; } tab[TAB_MAX];
static u32 ntab;

static void card_set(u32 off, u32 v)
{
    u32 i;
    for (i = 0; i < ntab; i++) if (tab[i].off == off) { tab[i].v = v; return; }
    if (ntab < TAB_MAX) { tab[ntab].off = off; tab[ntab].v = v; ntab++; }
}
static void card_reset(u32 boot0, u32 units)
{
    ntab = 0;
    card_set(0x001540, units);
    card_set(0x10020c, 0x20000000u);
    (void)boot0;
}
static u32 card_rd(u32 off, u32 boot0)
{
    u32 i;
    if (off == 0) return boot0;
    if (off >= 0x300000u && off < 0x300000u + ROM_SIZE)
        return (u32)rom[off - 0x300000u] | (u32)rom[off - 0x2fffffu] << 8 | (u32)rom[off - 0x2ffffeu] << 16 |
               (u32)rom[off - 0x2ffffdu] << 24;
    for (i = 0; i < ntab; i++) if (tab[i].off == off) return tab[i].v;
    return 0;
}
static void card_wr(u32 off, u32 v) { card_set(off, v); }
#endif

static u32 boot0_now;

/* docs/plans/tesla.md section 3.3, written out again for the check */
static int never_read(u32 off)
{
    if (off >= 0x0c0000u && off < 0x0c1000u) return 1;
    if (off >= 0x600000u && off < 0x610000u) return 1;
    if (off >= 0x002000u && off < 0x004000u) return 1;      /* PFIFO */
    if (off >= 0x400000u && off < 0x600000u) return 1;      /* PGRAPH */
    if (off >= 0x00a000u && off < 0x00b000u) return 1;      /* PCOUNTER */
    if (off >= 0x10a000u && off < 0x10b000u) return 1;      /* PDAEMON */
    if (off >= 0x700000u) return 1;                         /* PRAMIN, BAR0's upper half */
    if (off >= 0x100000u && off < 0x101000u)
        return !(off == 0x100200u || off == 0x100204u || off == 0x10020cu || off == 0x100250u || off == 0x100320u ||
                 off == 0x100714u);
    if (off >= 0x300000u && off < 0x400000u && shadow_on) return 1;
    return 0;
}

static u32 be_rd32(void *ctx, u32 off)
{
    (void)ctx;
    nreads++;
    if (never_read(off)) { bad_reads++; last_bad = off; }
    if (off >= 0x300000u && off < 0x400000u) prom_reads++;
    if (off == 0x009400u) return ptimer += 0x100u;          /* a running PTIMER */
    return card_rd(off, boot0_now);
}

static void be_wr32(void *ctx, u32 off, u32 v)
{
    (void)ctx;
    nwrites++;
    card_wr(off, v);
}

/* /BARSIZE: while ones are in a BAR it reads the size mask, as the
 * hardware: BAR0 16 MiB, BAR1 256 MiB and BAR3 32 MiB (64-bit), BAR5 128
 * bytes of I/O, the ROM 128 KiB */
static const u32 bar_mask[] = { 0xff000000u, 0xf000000cu, 0xffffffffu, 0xfe000004u, 0xffffffffu, 0xffffff81u };
static u32 sizing;                                  /* bit n: config dword 4 + n holds ones */

static int be_pci_rd8(void *ctx, u32 bus, u32 dev, u32 fn, u32 off, u8 *v)
{
    (void)ctx;
    if (off > 255u) return -1;
    if (bus == 1 && dev == 0 && fn == 0) {
        u32 d = off / 4u;
        *v = cfg[off];
        if (d >= 4u && d < 10u && (sizing & (1u << (d - 4u)))) *v = (u8)(bar_mask[d - 4u] >> ((off & 3u) * 8u));
        if (d == 12u && (sizing & (1u << 8))) *v = (u8)(0xfffe0000u >> ((off & 3u) * 8u));
        return 0;
    }
    if (bus == 0 && dev == 1 && fn == 0 && off < 64u) { *v = bridge[off]; return 0; }
    *v = 0xff;
    return 0;
}

static int be_pci_wr32(void *ctx, u32 off, u32 v)
{
    u32 bit = off == 0x30u ? 8u : (off / 4u) - 4u;
    (void)ctx;
    nwrites++;
    if (off == 0x50u) {                             /* the ROM shadow: PROM reads garbage while bit 0 is set */
        if (cfg50_stuck) v &= ~1u;
        cfg[0x50] = (u8)v; cfg[0x51] = (u8)(v >> 8); cfg[0x52] = (u8)(v >> 16); cfg[0x53] = (u8)(v >> 24);
        shadow_on = (v & 1u) != 0;
        return 0;
    }
    if (off < 0x10u || (off > 0x24u && off != 0x30u)) return 0;
    if (v == 0xffffffffu || v == 0xfffff800u) sizing |= 1u << bit;
    else sizing &= ~(1u << bit);
    return 0;
}

static int be_sysmem(void *ctx, u32 phys, u8 *buf, u32 len)
{
    (void)ctx;
    if (phys != 0xc0000u) return -1;
    memset(buf, 0, len);
    memcpy(buf, rom, len < ROM_SIZE ? len : ROM_SIZE);
    /* as the GTS 250's and the 8800 GT's copies (docs/hw/basics.md
     * "Image"): the POST reuses the thermal table's bytes */
    if (c0_therm_damaged && len >= 0x320u) {
        u32 i, sum = 0;
        for (i = 0x300; i < 0x320u; i++) sum += buf[i];
        memset(buf + 0x300, 0, 0x20);
        buf[0x31f] = (u8)sum;                       /* the image's checksum stays 00, as the copies' do */
    }
    return 0;
}

static void be_sleep(void *ctx, u32 us) { (void)ctx; (void)us; }

/* the sink: files kept in memory */
#define FILES 32u
static struct { char name[32]; u8 *data; u32 len; } files[FILES];
static u32 nfiles;

static int be_file(void *ctx, const char *name, const u8 *data, u32 len)
{
    (void)ctx;
    if (nfiles == FILES || strlen(name) >= sizeof files[0].name) return -1;
    strcpy(files[nfiles].name, name);
    files[nfiles].data = (u8 *)malloc(len ? len : 1u);
    if (!files[nfiles].data) return -1;
    memcpy(files[nfiles].data, data, len);
    files[nfiles].len = len;
    nfiles++;
    return 0;
}

static void files_free(void)
{
    u32 i;
    for (i = 0; i < nfiles; i++) free(files[i].data);
    nfiles = 0;
}

static const u8 *file(const char *name, u32 *len)
{
    u32 i;
    for (i = 0; i < nfiles; i++)
        if (!strcmp(files[i].name, name)) { if (len) *len = files[i].len; return files[i].data; }
    return NULL;
}

/* the file `name` holds `s` */
static int holds(const char *name, const char *s)
{
    u32 len, n = (u32)strlen(s), i;
    const u8 *p = file(name, &len);
    if (!p) return 0;
    for (i = 0; i + n <= len; i++) if (!memcmp(p + i, s, n)) return 1;
    return 0;
}

/* REPORT.TXT, BIOS.TXT have a line containing `s` */
static int has(const char *s) { return holds("NV50INFO/REPORT.TXT", s); }
static int bios(const char *s)
{
    int r = holds("NV50INFO/BIOS.TXT", s);
    if (!r) fprintf(stderr, "test_cardinfo: BIOS.TXT has no \"%s\"\n", s);
    return r;
}

/* With the variable `env` set to a folder, the package of the run is
 * written there (test_check.py makes NV50INFO/FIRMWARE in it first) */
static void save(const char *env)
{
    const char *dir = getenv(env);
    u32 i;
    if (!dir || strlen(dir) >= 400u) return;
    for (i = 0; i < nfiles; i++) {
        char path[512];
        FILE *f;
        strcpy(path, dir);
        strcat(path, "/");
        strcat(path, files[i].name);
        if ((f = fopen(path, "wb")) != NULL) {
            fwrite(files[i].data, 1, files[i].len, f);
            fclose(f);
        } else {
            fprintf(stderr, "test_cardinfo: cannot write %s (make %s/NV50INFO/FIRMWARE first)\n", path, dir);
            fails++;
        }
    }
}

/* NV50INFO's screen lines from a REPORT.TXT (ci_screen_summary, wrapped
 * by ci_wrap as say() does): each at most 79 characters, the same words
 * in the same order. Returns the number of lines that were longer */
static u32 screen_of(const u8 *rep, u32 len, struct ci_buf *w)
{
    struct ci_buf t;
    u32 i, col = 0, longer = 0, a = 0, b = 0;
    ci_buf_init(&t);
    ci_screen_summary(rep, len, &t);
    ci_wrap(w, t.p, t.len, 79);
    CHECK(!t.oom && !w->oom);
    for (i = 0; i < t.len; i++) {
        if (t.p[i] == '\n') { if (col > 79u) longer++; col = 0; } else col++;
    }
    col = 0;
    for (i = 0; i < w->len; i++) {
        if (w->p[i] == '\n') { CHECK(col <= 79u); col = 0; } else col++;
    }
    CHECK(col <= 79u);
    /* the words: every non-space character of both in the same order */
    for (;;) {
        while (a < t.len && (t.p[a] == ' ' || t.p[a] == '\n')) a++;
        while (b < w->len && (w->p[b] == ' ' || w->p[b] == '\n')) b++;
        if (a == t.len || b == w->len) break;
        if (t.p[a] != w->p[b]) break;
        a++;
        b++;
    }
    CHECK(a == t.len && b == w->len);
    ci_buf_free(&t);
    return longer;
}

static void screen_lines(void)
{
    static const char longw[] = "  0123456789012345678901234567890123456789012345678901234567890123456789"
                                "0123456789012345678901234567890123456789 end\nshort\n";
    struct ci_buf w;
    u32 len;
    const u8 *r = file("NV50INFO/REPORT.TXT", &len);
    ci_buf_init(&w);
    CHECK(r && screen_of(r, len, &w) > 0);                  /* the init scripts' line is longer than 79 */
    CHECK(holds("NV50INFO/REPORT.TXT", "\nInit scripts (the driver's interpreter, a dry run): 7 scripts, 16 opcodes, "));
    ci_buf_free(&w);
    /* a word longer than a line is cut; a short line stays */
    ci_buf_init(&w);
    ci_wrap(&w, longw, (u32)strlen(longw), 79);
    ci_put(&w, "", 1);
    CHECK(!w.oom && strlen(w.p) == strlen(longw) + 5u &&
          !memcmp(w.p + 79, "\n    ", 5) && !strcmp(w.p + strlen(w.p) - 11, " end\nshort\n"));
    ci_buf_free(&w);
}

/* ---------------------------------------------------------------- the synthetic board */

static void put16(u8 *p, u32 o, u32 v) { p[o] = (u8)v; p[o + 1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 o, u32 v) { put16(p, o, v & 0xffffu); put16(p, o + 2, v >> 16); }

static void rom_checksum(void)
{
    u32 i, sum;
    for (sum = 0, i = 0; i < ROM_SIZE - 1u; i++) sum += rom[i];
    rom[ROM_SIZE - 1u] = (u8)(0x100u - (sum & 0xffu));
}

static void put_pll(u32 at, u32 reg)
{
    static const u8 f[] = { 0xfa, 0x00, 0xf4, 0x01, 0xf4, 0x01, 0xe8, 0x03, 4, 0, 14, 0, 27, 0, 75, 0,
                            20, 255, 1, 2, 14, 255, 1, 255, 0, 6, 0 };
    put32(rom, at, reg);
    memcpy(&rom[at + 4u], f, sizeof f);             /* VCO1 250-500 MHz, VCO2 500-1000, P up to 6 */
}

/* A BIT image of 8 KiB with the tables the report decodes. Not a real
 * VBIOS: the layout follows nouveau's parsers (core/bios/tables.c). Its
 * init scripts, walked by BIOS.TXT's dry run: script 0 at 03a0 (a
 * CONDITION on 0xc040 around a write of 0x1540, a SUB_DIRECT to 03b8, a
 * SUB to script 3 at 03e0, which only the SUB reaches), script 1 at 03c8
 * (PTHERM's input 1 enabled with its divider: the 8800 GT's pattern), and
 * the display script table's three scripts (03e8, 03ea, 03ec). */
static void build_rom(void)
{
    static const u8 therm[][3] = { { 0x22, 0x1b, 0x64 }, { 0x46, 0x3c, 0x5a }, { 0x26, 0xc4, 0x09 }, { 0x04, 0x91, 0x46 } };
    static const u8 s0[] = { 0x75, 0x00, 0x7a, 0x40, 0x15, 0x00, 0x00, 0xff, 0x00, 0x0f, 0xf3, 0x72,
                             0x5b, 0xb8, 0x03, 0x6b, 0x03, 0x71 };
    static const u8 sd[] = { 0x7a, 0x00, 0x17, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x71 };
    static const u8 s1[] = { 0x7a, 0x04, 0x00, 0x02, 0x00, 0x02, 0x00, 0x00, 0x00,
                             0x7a, 0x74, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x00, 0x71 };
    static const u8 s3[] = { 0x74, 0x0a, 0x00, 0x71 };
    u32 i;
    memset(rom, 0, sizeof rom);
    rom[0] = 0x55; rom[1] = 0xaa; rom[2] = (u8)(ROM_SIZE / 512u);
    rom[3] = 0xeb; rom[4] = 0x4b;                   /* the x86 entry: never in BIOS.TXT */
    put16(rom, 0x18, 0x0040);
    put16(rom, 0x36, 0x0200);                       /* the DCB */
    memcpy(&rom[0x40], "PCIR", 4);
    put16(rom, 0x44, 0x10de); put16(rom, 0x46, 0x0611);
    put16(rom, 0x4a, 0x18);
    rom[0x4f] = 0x03;                               /* class 030000 */
    put16(rom, 0x50, ROM_SIZE / 512u);
    rom[0x54] = 0x00; rom[0x55] = 0x80;             /* x86, the last image */
    /* BIT: entries 'i' (version), 'I' (init tables), 'P' (thermal), 'S'
     * (strings), 'U' (display scripts), 'C' (PLL limits) */
    memcpy(&rom[0x100], "\xff\xb8" "BIT", 5);
    rom[0x108] = 12; rom[0x109] = 6; rom[0x10a] = 6;
    rom[0x10c] = 'i'; rom[0x10d] = 2; put16(rom, 0x10e, 0x19); put16(rom, 0x110, 0x0180);
    rom[0x112] = 'I'; rom[0x113] = 1; put16(rom, 0x114, 16); put16(rom, 0x116, 0x0380);
    rom[0x118] = 'P'; rom[0x119] = 2; put16(rom, 0x11a, 20); put16(rom, 0x11c, 0x01c0);
    rom[0x11e] = 'S'; rom[0x11f] = 2; put16(rom, 0x120, 21); put16(rom, 0x122, 0x01e0);
    rom[0x124] = 'U'; rom[0x125] = 1; put16(rom, 0x126, 3); put16(rom, 0x128, 0x01b0);
    rom[0x12a] = 'C'; rom[0x12b] = 1; put16(rom, 0x12c, 14); put16(rom, 0x12e, 0x0170);
    rom[0x180] = 0x00; rom[0x181] = 0x99; rom[0x182] = 0x92; rom[0x183] = 0x62; rom[0x184] = 0x01;   /* 62.92.99.00.01 */
    memcpy(&rom[0x18f], "12/14/26", 8);             /* BIT 'i' +0x0f: the date */
    put16(rom, 0x178, 0x0460);                      /* 'C' +8: the PLL limits */
    put16(rom, 0x1b0, 0x0420);                      /* 'U': the display script table */
    put16(rom, 0x1e0, 0x0500); rom[0x1e2] = 32;     /* 'S': sign-on, version, product */
    put16(rom, 0x1e3, 0x0520); rom[0x1e5] = 24;
    put16(rom, 0x1ef, 0x0540); rom[0x1f1] = 24;
    memcpy(&rom[0x500], "Synthetic test VGA BIOS\r\n", 25);
    memcpy(&rom[0x520], "Version 62.92.99.00.01 \r\n", 25);
    memcpy(&rom[0x540], "Test Board - 0000", 17);
    put32(rom, 0x1c0 + 16, 0x0300);                 /* the thermal table */
    /* DCB 4.0: two outputs on connector 0 and the end */
    rom[0x200] = 0x40; rom[0x201] = 0x17; rom[0x202] = 3; rom[0x203] = 8;
    put16(rom, 0x204, 0x0280);                      /* I2C */
    put32(rom, 0x206, 0x4edcbdcbu);
    put16(rom, 0x20a, 0x02a0);                      /* GPIO */
    put16(rom, 0x214, 0x02c0);                      /* connectors */
    put16(rom, 0x212, 0x02e0);                      /* external devices */
    put32(rom, 0x217, 0x01000300u);                 /* ANALOG, or 1, heads 3, connector 0, i2c 0 */
    put32(rom, 0x21f, 0x01000302u);                 /* TMDS, the same */
    put32(rom, 0x223, 0x00000010u);                 /* link 1 */
    put32(rom, 0x227, 0x0000000eu);                 /* EOL */
    rom[0x280] = 0x40; rom[0x281] = 5; rom[0x282] = 2; rom[0x283] = 4;
    rom[0x285] = 0x00; rom[0x288] = 0x05;           /* port 0: NVIO bit-banged, drive 0 (0xe138) */
    rom[0x289] = 0x01; rom[0x28c] = 0x05;           /* port 1: drive 1 (0xe150) */
    rom[0x2a0] = 0x40; rom[0x2a1] = 4; rom[0x2a2] = 3; rom[0x2a3] = 4;
    put32(rom, 0x2a4, 0x20000700u);                 /* hotplug (07) on line 0, log1 1 */
    put32(rom, 0x2a8, 0x80000904u);                 /* the fan (09), PWM, line 4 */
    put32(rom, 0x2ac, 0x58001109u);                 /* THERM_EVENT_DETECT (11) on line 9, log 3/2 */
    rom[0x2c0] = 0x40; rom[0x2c1] = 4; rom[0x2c2] = 1; rom[0x2c3] = 4;
    rom[0x2c4] = 0x30; rom[0x2c5] = 0x10;           /* DVI-I, hotplug bit 0 */
    rom[0x2e0] = 0x40; rom[0x2e1] = 4; rom[0x2e2] = 1; rom[0x2e3] = 4;
    rom[0x2e4] = 0x70; rom[0x2e5] = 0x5c;           /* an ADT7473 at 0x2e on the primary port */
    rom[0x300] = 0x23; rom[0x301] = 4; rom[0x302] = 3; rom[0x303] = (u8)NV_ARRAY_SIZE(therm);
    for (i = 0; i < NV_ARRAY_SIZE(therm); i++) memcpy(&rom[0x304 + i * 3u], therm[i], 3);
    /* init data: the condition table at 0370, the script table at 0390
     * (scripts 0 and 1, the end, and script 3 behind it) */
    put32(rom, 0x370, 0x0000c040u); put32(rom, 0x374, 0x00000300u); put32(rom, 0x378, 0);
    put16(rom, 0x380, 0x0390);
    put16(rom, 0x386, 0x0370);
    put16(rom, 0x390, 0x03a0); put16(rom, 0x392, 0x03c8); put16(rom, 0x394, 0); put16(rom, 0x396, 0x03e0);
    memcpy(&rom[0x3a0], s0, sizeof s0);
    memcpy(&rom[0x3b8], sd, sizeof sd);
    memcpy(&rom[0x3c8], s1, sizeof s1);
    memcpy(&rom[0x3e0], s3, sizeof s3);
    rom[0x3e8] = 0x71; rom[0x3ea] = 0x71; rom[0x3ec] = 0x71;
    /* the display script table: one TMDS output, one configuration whose
     * clock-compare list names 03ec for any clock */
    rom[0x420] = 0x20; rom[0x421] = 5; rom[0x422] = 2; rom[0x423] = 1; rom[0x424] = 0x0a;
    put16(rom, 0x425, 0x0430);
    put16(rom, 0x430, 0x0002); put32(rom, 0x432, 0x010303c1u); put16(rom, 0x436, 0x03e8); put16(rom, 0x438, 0x03ea);
    rom[0x43a] = 0x01; put16(rom, 0x43c, 0x0450);
    put16(rom, 0x450, 0); put16(rom, 0x452, 0x03ec);
    /* the PLL limits, version 0x21: the two VPLLs */
    rom[0x460] = 0x21; rom[0x461] = 5; rom[0x462] = 0x22; rom[0x463] = 2;
    put_pll(0x465, 0x614100u);
    put_pll(0x487, 0x614900u);
    rom_checksum();
}

static void build_cfg(void)
{
    memset(cfg, 0, sizeof cfg);
    put16(cfg, 0x00, 0x10de); put16(cfg, 0x02, 0x0611);
    put16(cfg, 0x04, 0x0007); put16(cfg, 0x06, 0x0010);
    cfg[0x08] = 0xa2; cfg[0x0b] = 0x03;
    put32(cfg, 0x10, 0xf6000000u);
    put32(cfg, 0x14, 0xe000000cu); put32(cfg, 0x18, 0);
    put32(cfg, 0x1c, 0xf4000004u); put32(cfg, 0x20, 0);
    put32(cfg, 0x24, 0x0000e001u);
    put16(cfg, 0x2c, 0x10de); put16(cfg, 0x2e, 0x053c);
    cfg[0x34] = 0x60;
    cfg[0x3c] = 0x0b; cfg[0x3d] = 0x01;
    cfg[0x60] = 0x01; cfg[0x61] = 0x78;            /* power management, then PCIe */
    cfg[0x78] = 0x10; cfg[0x79] = 0x00;
    put32(cfg, 0x78 + 0x0c, 0x00000102u);           /* up to x16 at 5 GT/s */
    put16(cfg, 0x78 + 0x12, 0x0101);                /* x16 at 2.5 GT/s */
    memset(bridge, 0, sizeof bridge);
    put16(bridge, 0x00, 0x8086); put16(bridge, 0x02, 0x0151);
    bridge[0x0e] = 0x01; bridge[0x19] = 0x01;
    put16(bridge, 0x3e, 0x0008);                    /* VGA forwarding: the primary VGA */
}

/* the registers of the board after its POST, a few from docs/hw/8800gt.md */
static void build_card(u32 boot0, u32 pmc_enable)
{
    boot0_now = boot0;
    card_reset(boot0, 0xf30f007fu);
    card_set(0x000200, pmc_enable);
    card_set(0x00154c, 0x00000004u);
    card_set(0x101000, 0x9f428486u);
    card_set(0x100714, 0x00000002u);
    card_set(0x100200, 0x01001000u);
    card_set(0x100320, 0x00000fbfu);
    card_set(0x00c040, 0x2c801c33u);
    card_set(0x004028, 0x80010000u); card_set(0x00402c, 0x00002505u);
    card_set(0x004020, 0x80010000u); card_set(0x004024, 0x00001e02u);
    card_set(0x004008, 0x90596400u); card_set(0x00400c, 0x00002504u);
    card_set(0x004800, 0x80000101u);
    card_set(0x00e81c, 0x00032001u);
    card_set(0x020048, 0x00011800u);                /* the 8800 GT's halved core clock */
    card_set(0x020004, 0x00000002u);
    card_set(0x020074, 0x10010000u);
    card_set(0x00e1f4, 0x0000002cu);
    card_set(0x02000c, 0x00009c43u);                /* the sensor off */
    card_set(0x00e104, 0x00000004u);                /* GPIO line 0 high */
    card_set(0x001700, 0x00003ff0u);
    card_set(0x610200, 0x48000008u);
    card_set(0x00e138, 0x00000007u);
    card_set(0x00e150, 0x00000007u);
#if defined(NV50_OS_MMIO_FUNCS)
    {
        u32 i;
        for (i = 0; i < ROM_SIZE; i += 4u)
            card_set(0x300000u + i, (u32)rom[i] | (u32)rom[i + 1] << 8 | (u32)rom[i + 2] << 16 | (u32)rom[i + 3] << 24);
    }
#endif
}

static void backend(struct ci_backend *be)
{
    memset(be, 0, sizeof *be);
    be->tool = "test_cardinfo";
    be->environment = "the test's synthetic card";
    be->time.year = 2026; be->time.month = 12; be->time.day = 14; be->time.hour = 12;
    be->bus = 1;
    be->rd32 = be_rd32;
    be->pci_rd8 = be_pci_rd8;
    be->file = be_file;
    be->sysmem_rd = be_sysmem;
    be->sleep_us = be_sleep;
    be->vbe_physbase = 0xf5000000u;
}

static void counts_reset(void)
{
    nreads = nwrites = bad_reads = prom_reads = 0;
    files_free();
}

/* ---------------------------------------------------------------- the tests */

static void test_vectors(void)
{
    static const char *const msg[3] = { "", "abc", "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq" };
    static const char *const sha[3] = {
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1" };
    char hex[65];
    u8 *a;
    u32 i;
    CHECK(ci_crc32(0, (const u8 *)"123456789", 9) == 0xcbf43926u);
    CHECK(ci_crc32(ci_crc32(0, (const u8 *)"1234", 4), (const u8 *)"56789", 5) == 0xcbf43926u);
    for (i = 0; i < 3u; i++) {
        ci_sha256_hex((const u8 *)msg[i], (u32)strlen(msg[i]), hex);
        CHECK(!strcmp(hex, sha[i]));
    }
    /* a million 'a' (FIPS 180-2 appendix B.3) */
    a = (u8 *)malloc(1000000u);
    if (a) {
        memset(a, 'a', 1000000u);
        ci_sha256_hex(a, 1000000u, hex);
        CHECK(!strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
        free(a);
    }
    {
        struct ci_buf b;
        ci_buf_init(&b);
        ci_printf(&b, "[%08x|%-4s|%4u|%d|%x|%c|%%]", 0xabcu, "ab", 7u, (s32)-12, 0u, 'z');
        CHECK(b.len == 30 && !memcmp(b.p, "[00000abc|ab  |   7|-12|0|z|%]", 30));
        ci_buf_free(&b);
    }
    CHECK(ci_dos_date(2026, 12, 14) == (u16)((46u << 9) | (12u << 5) | 14u));
    CHECK(ci_dos_time(12, 34, 56) == (u16)((12u << 11) | (34u << 5) | 28u));
}

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u32 le16(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8; }

static void test_zip(void)
{
    struct ci_zip_entry e[2];
    struct ci_buf z;
    const u8 *p, *end;
    u32 i, at, n;
    e[0].name = "D/A.TXT"; e[0].data = (const u8 *)"hello\n"; e[0].len = 6;
    e[1].name = "D/B.BIN"; e[1].data = (const u8 *)""; e[1].len = 0;
    ci_buf_init(&z);
    CHECK(ci_zip(&z, e, 2, ci_dos_time(1, 2, 4), ci_dos_date(2026, 1, 2)) == 0);
    p = (const u8 *)z.p;
    end = p + z.len - 22;
    CHECK(le32(end) == 0x06054b50u && le16(end + 8) == 2 && le16(end + 10) == 2);
    at = le32(end + 16);
    for (i = 0; i < 2u; i++) {
        const u8 *cd = p + at, *lh;
        CHECK(le32(cd) == 0x02014b50u && le16(cd + 10) == 0);       /* stored */
        CHECK(le32(cd + 16) == ci_crc32(0, e[i].data, e[i].len));
        CHECK(le32(cd + 20) == e[i].len && le32(cd + 24) == e[i].len);
        n = le16(cd + 28);
        CHECK(n == strlen(e[i].name) && !memcmp(cd + 46, e[i].name, n));
        lh = p + le32(cd + 42);
        CHECK(le32(lh) == 0x04034b50u && le32(lh + 14) == le32(cd + 16) && !memcmp(lh + 30, e[i].name, n));
        CHECK(!memcmp(lh + 30 + n, e[i].data, e[i].len));
        at += 46u + n;
    }
    CHECK(p + at == end);
    ci_buf_free(&z);
}

/* the default run with the ROM shadow off (as over VFIO): no switches, the
 * configuration writer there, nothing written, nothing forbidden read */
static void test_report(void)
{
    struct ci_backend be;
    struct ci_result res;
    u32 len;
    const u8 *z;
    counts_reset();
    build_card(0x092880a2u, 0xc0110111u);
    backend(&be);
    be.pci_wr32 = be_pci_wr32;
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(res.refused == 0 && bad_reads == 0);
    if (bad_reads) fprintf(stderr, "test_cardinfo: a read of %06x, a range section 3.3 forbids\n", last_bad);
    CHECK(res.writes == 0 && nwrites == 0 && !res.cfg50_cleared && !res.cfg50_differs);
    CHECK(res.reads == nreads && nreads > 20000u);
    CHECK(res.prom && res.c0000 && prom_reads > 0);
    /* REPORT, REGS, PCI, BIOS, the ZIP of them, and the firmware outside it */
    CHECK(res.files == 8 && nfiles == 8);
    CHECK(file("NV50INFO/REGS.TXT", NULL) && file("NV50INFO/PCI.TXT", NULL) && file("NV50INFO/BIOS.TXT", NULL));
    CHECK(file("NV50INFO/FIRMWARE/PROM.ROM", &len) && len == ROM_SIZE);
    CHECK(file("NV50INFO/FIRMWARE/C0000.ROM", NULL) != NULL && file("NV50INFO/FIRMWARE/README.TXT", NULL) != NULL);
    CHECK(!file("NV50INFO/PROM.ROM", NULL) && !file("NV50INFO/C0000.ROM", NULL));
    CHECK((z = file("NV50INFO.ZIP", &len)) != NULL && len > 2000u && le32(z) == 0x04034b50u);
    {
        /* the ZIP: four files, no image: neither its start with the x86
         * entry nor script 0's bytes are stored in it */
        static const u8 head[5] = { 0x55, 0xaa, 0x10, 0xeb, 0x4b }, s0[5] = { 0x75, 0x00, 0x7a, 0x40, 0x15 };
        u32 k, n = 0;
        for (k = 0; k + 4u <= len; k++) if (le32(z + k) == 0x04034b50u) n++;
        CHECK(n == 4);
        for (k = 0; k + 5u <= len; k++) CHECK(memcmp(z + k, head, 5) != 0 && memcmp(z + k, s0, 5) != 0);
    }
    CHECK(has("NV50INFO report, format 2\n"));
    CHECK(has("Switches: none\n") && !has("ROM shadow: config 0x50") && !has("WARNING"));
    CHECK(has("Card: 01:00.0, ID 10de:0611 rev a2, class 030000, subsystem 10de:053c"));
    CHECK(has("In the driver's INF: yes"));
    CHECK(has("\n== Verdict\nVerdict: supported. Install with NV50.INF (INSTALL.TXT section 4).\n"));
    CHECK(has("PCIe at 78: link up to x16 at 5 GT/s, now x16 at 2.5 GT/s"));
    CHECK(has("Bridge: 00:01.0, ID 8086:0151, bridge control 0008: VGA forwarding on"));
    CHECK(has("Primary VGA: yes (the bridge's VGA forwarding)"));
    CHECK(has("BOOT0: 092880a2, chipset 92 (G92"));
    CHECK(has("State: after POST only"));
    CHECK(has("Units 0x1540 f30f007f: TPCs 7 (mask 7f), partitions 4 (mask 0f), MPs per TPC 2"));
    CHECK(has("Context program: generated for mask 030f007f (0x1540 f30f007f), 240 words, context 0x66600 bytes; "
              "the mask is confirmed on the GeForce 8800 GT"));
    CHECK(has("VRAM 0x10020c 20000000: 512 MiB"));
    CHECK(has("RAM type 0x100714 00000002: GDDR3"));
    CHECK(has("crystal 27000 kHz"));
    CHECK(has("  core     399.600 MHz"));
    CHECK(has("  memory   499.500 MHz"));
    CHECK(has("THE CORE CLOCK IS DIVIDED BY 2 (thermal protection, input 1 asserted)"));
    CHECK(has("THE SENSOR IS OFF"));
    CHECK(has("PROM: read, 8192 bytes by the image chain (FIRMWARE/PROM.ROM, not in the ZIP)"));
    CHECK(has("Analysed: PROM, 8192 bytes, SHA-256 "));
    CHECK(has("Strings: Synthetic test VGA BIOS | Version 62.92.99.00.01 | Test Board - 0000\n"));
    CHECK(has("Init scripts (the driver's interpreter, a dry run): 7 scripts, 16 opcodes, 7 distinct, all ported, "
              "every walk ends at its DONE"));
    CHECK(has("Script 03a0 at 03a2 writes 0x001540 (bits ffffffff): f30f00ff if condition 00"));
    CHECK(has("Thermal input: THERM_EVENT_DETECT on GPIO 9, active low: the 8800 GT's case"));
    CHECK(has("Tables from BIOS.TXT's hex alone: decode the same"));
    CHECK(has("PROM and C0000h: equal over the first 8192 bytes"));
    CHECK(has("version 62.92.99.00.01, 8192 bytes"));
    CHECK(has("PCIR 10de:0611, checksum 00\n"));
    CHECK(has("PCIR ID against the card: the same"));
    CHECK(has("  0: ANALOG or 1 heads 3 connector 0 i2c 0"));
    CHECK(has("  1: TMDS   or 1 heads 3 connector 0 i2c 0 location 0 link 1"));
    CHECK(has("  0: DVI-I (type 30), location 0, hotplug bits 01 -> GPIO function 07 line 0: PLUGGED"));
    CHECK(has("  0: NVIO bit-banged, drive 0 sense 255 share ff auxch 255, port 00e138"));
    CHECK(has("type 70 ADT7473 (or LM64) at 2e (7-bit) on the primary I2C port"));
    CHECK(has("Fan: a PWM fan in linear mode on GPIO line 4: the driver runs its curve, 27-100 % over 60-90 C"));
    CHECK(has("THERM_EVENT_DETECT (GPIO function 11) on line 9, log 3/2: an active-low input"));
    CHECK(has("BAR3 + 16 MiB: 00000000f5000000"));
    CHECK(has("VBE PhysBasePtr f5000000: BAR3 + 16 MiB, as on the supported cards"));
    CHECK(has("sha256 "));
    CHECK(has(" REGS.TXT "));
    CHECK(has(", 0 refused by the guard, 0 writes"));
    {
        /* REGS.TXT: the format line and the ranges, "aaaaaa vvvvvvvv" lines */
        const u8 *r = file("NV50INFO/REGS.TXT", &len);
        CHECK(r && len > 30u && !memcmp(r, "# NV50INFO REGS format 2\n", 25));
    }
    /* BIOS.TXT: the image, the tables, the hex, the walk */
    CHECK(bios("# NV50INFO BIOS format 2\n"));
    CHECK(bios("\nprom 8192 ") && bios("\nc0000 8192 ") && bios("\ndiffer 0 of 8192 first 00000\n"));
    CHECK(bios("\nsource PROM\nchipset 92\nsize 8192\nsha256 "));
    CHECK(bios("\nimage 0 00000 8192 type 00 last checksum 00 ok pcir 10de:0611 class 030000\n"));
    CHECK(bios("\nversion 62.92.99.00.01\ndate 12/14/26\nstring signon Synthetic test VGA BIOS\n"
               "string version Version 62.92.99.00.01\nstring product Test Board - 0000\n"));
    CHECK(bios("\nbit 0100 version 0000 header 12 entry 6 count 6\nentry i 2 25 0180\nentry I 1 16 0380\n"));
    CHECK(bios("\nbmp none\n[tables]\nVBIOS 62.92.99.00.01, 8192 bytes, BIT at 0100\n"));
    CHECK(bios("\nVPLL0 limits: register 614100, VCO1 250000-500000 kHz, VCO2 500000-1000000 kHz, P 0-6\n"));
    CHECK(bios("\nPLL limits at 0460, version 21, 2 entries of 34 bytes:\n  614100 type 80: VCO1 250000-500000 kHz"));
    CHECK(bios("\nDisplay scripts at 0420, version 20, 1 outputs:\n  0: type 0002 mask 010303c1 scripts 03e8 03ea 0000, "
               "1 configurations: 01/00 0450 0000\n"));
    CHECK(bios("\n[hex]\nblock header 00000 3\nhex 00000 55 aa 10\n"));
    CHECK(bios("\nblock dcb 00200 47 version 40 header 23 count 3 length 8 parsed yes needed yes\nhex 00200 40 17 03 08"));
    CHECK(bios("\nblock disp 00420 7 version 20 header 5 count 1 length 2 sub 10 parsed yes needed yes\n"));
    CHECK(bios("\nblock pll 00460 73 version 21 header 5 count 2 length 34 parsed yes needed yes\n"));
    CHECK(bios("\nselfcheck same\n[scripts]\nanalysed yes\n"));
    CHECK(bios("\nscript 03a0 post-0 ops 6 done\ncensus 03a0 5b:1 6b:1 71:1 72:1 75:1 7a:1\n"
               "script 03c8 post-1 ops 3 done\ncensus 03c8 71:1 7a:2\n"
               "script 03e8 disp-0-0 ops 1 done\ncensus 03e8 71:1\n"
               "script 03ea disp-0-1 ops 1 done\ncensus 03ea 71:1\n"
               "script 03ec oclk-0-0-0 ops 1 done\ncensus 03ec 71:1\n"
               "script 03b8 subdirect ops 2 done\ncensus 03b8 71:1 7a:1\n"
               "script 03e0 sub-3 ops 2 done\ncensus 03e0 71:1 74:1\n"));
    CHECK(bios("\nopcode 5b SUB_DIRECT 1 ported\nopcode 6b SUB 1 ported\nopcode 71 DONE 7 ported\n"));
    CHECK(bios("\ncondition 00 R[00c040] & 00000300 == 00000000 uses 1 first 03a0\n"));
    CHECK(bios("\n[writes]\nwrite 03a0 03a2 ZM_REG 001540 ffffffff f30f00ff if condition 00\n"
               "write 03c8 03c8 ZM_REG 020004 ffffffff 00000002\nwrite 03c8 03d1 ZM_REG 020074 ffffffff 00010000\n"
               "[patterns]\n"));
    CHECK(bios("\ntherm_event line 9 log 3/2\ninput1 enabled-by 03c8 03c8\ninput1_div set-by 03c8 03d1 00010000\n"
               "neg1 not-set\nthermal_input known: "));
    CHECK(bios("\nfan pwm-linear line 4 duty 27-100 temp 60-90\ni2c_chip ADT7473 2e script none\n"));
    CHECK(bios("\n[summary]\nimage PROM 8192\nscripts 7 ops 16 distinct 7 unported 0 stopped 0\nselfcheck same\n"
               "thermal ok\nend\n"));
    save("CI_OUT");
    screen_lines();
}

/* the shadow bit set and a driver running (a Windows DOS box): PROM is
 * not read, nothing written; the driver's state is flagged. /NOPROM and
 * /PROM are gone: unknown arguments */
static void test_shadow_and_driver(void)
{
    struct ci_backend be;
    struct ci_result res;
    u32 sw = 0;
    counts_reset();
    build_card(0x092880a2u, 0xdff3d113u);
    card_set(0x001708, 0x80000422u);
    backend(&be);
    be.pci_wr32 = be_pci_wr32;
    be.driver_running = NV_TRUE;
    cfg[0x50] = 1;
    shadow_on = NV_TRUE;
    c0_therm_damaged = NV_TRUE;
    CHECK(ci_report(&be, 0, &res) == 0);
    c0_therm_damaged = NV_FALSE;
    CHECK(prom_reads == 0 && !res.prom && bad_reads == 0 && res.refused == 0);
    CHECK(res.writes == 0 && nwrites == 0 && cfg[0x50] == 1 && !res.cfg50_cleared);
    CHECK(res.c0000);                               /* the image still comes from C0000h */
    CHECK(has("PROM: not read: a vendor driver runs on the card"));
    CHECK(has("Decoded from the copy at C0000h"));
    CHECK(bios("\nprom none a vendor driver runs on the card\nc0000 8192 "));
    CHECK(bios("\nsource C0000h\n") && bios("\n[scripts]\nanalysed no runtime copy"));
    CHECK(bios("\nscripts not-analysed\nselfcheck same\n"));
    CHECK(has("Init scripts: not analysed: the copy at C0000h is the runtime image"));
    CHECK(file("NV50INFO/FIRMWARE/C0000.ROM", NULL) && !file("NV50INFO/FIRMWARE/PROM.ROM", NULL));
    CHECK(has("State: a driver has run: PGRAPH is on in PMC_ENABLE, BAR1 in VM mode (0x1708)\n"));
    /* the tables the runtime copy does not keep are not judged, the others are */
    CHECK(has("\nThermal table: not judged: runtime copy\nFan: not judged: runtime copy\n"));
    CHECK(has("\nPerformance levels: not judged: runtime copy\n") && !has("Fan: a PWM") && !has("Fan: no PWM"));
    CHECK(has("  0: ANALOG or 1 heads 3 connector 0 i2c 0") && has("THERM_EVENT_DETECT (GPIO function 11) on line 9"));
    CHECK(bios("\nThermal table: not judged: runtime copy\nFan: not judged: runtime copy\n"));
    CHECK(bios("\nPerformance table: not judged: runtime copy\n"));
    CHECK(bios("\nblock therm 00300 0 not-judged runtime-copy\n") && bios("\nfan not judged: runtime copy\n"));
    CHECK(bios("\nimage 0 00000 8192 type 00 last checksum 00 ok") && bios("\nselfcheck same\n[scripts]"));
    {
        struct ci_buf w;
        u32 len;
        const u8 *r = file("NV50INFO/REPORT.TXT", &len);
        ci_buf_init(&w);
        CHECK(r != NULL);
        if (r) (void)screen_of(r, len, &w);
        ci_buf_free(&w);
    }
    save("CI_OUT_RT");
    CHECK(!ci_parse_switch("/noprom", &sw) && !ci_parse_switch("/PROM", &sw) && sw == 0);
    cfg[0x50] = 0;
    shadow_on = NV_FALSE;
}

/* the default with the shadow bit set (plain DOS after the POST): it is
 * cleared around the PROM read, put back and read back, exactly two
 * writes. A BAR channel alone in
 * 0x1704 is a driver that ran before, not its state */
static void test_prom(void)
{
    struct ci_backend be;
    struct ci_result res;
    u32 sw = 0;
    counts_reset();
    build_card(0x092880a2u, 0xc0110111u);
    card_set(0x001704, 0x4001fee0u);
    backend(&be);
    be.pci_wr32 = be_pci_wr32;
    cfg[0x50] = 1;
    shadow_on = NV_TRUE;
    CHECK(ci_report(&be, sw, &res) == 0);
    CHECK(res.prom && prom_reads > 0 && bad_reads == 0 && res.refused == 0);
    CHECK(res.writes == 2 && nwrites == 2 && cfg[0x50] == 1 && shadow_on);
    CHECK(res.cfg50_cleared && !res.cfg50_differs && res.cfg50_was == 1u && res.cfg50_now == 1u);
    CHECK(has("Switches: none\n") && !has("WARNING"));
    CHECK(has("ROM shadow: config 0x50 was 00000001, bit 0 cleared for the PROM read and 00000001 written back: "
              "reads 00000001\n"));
    CHECK(has("PROM: read, "));
    CHECK(has("State: after POST, but a driver ran before: 0x1704 keeps a BAR channel"));
    /* the bit does not come back: loud at the top of REPORT.TXT */
    counts_reset();
    cfg50_stuck = NV_TRUE;
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(res.prom && res.writes == 2 && res.cfg50_differs && res.cfg50_was == 1u && res.cfg50_now == 0);
    CHECK(has("WARNING: CONFIG 0x50 NOT AS BEFORE: it was 00000001"));
    CHECK(has("written back: BUT IT READS 00000000\n"));
    cfg50_stuck = NV_FALSE;
    cfg[0x50] = 1;
    shadow_on = NV_TRUE;
    /* without the writer nothing is written and PROM not read */
    counts_reset();
    backend(&be);
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(!res.prom && prom_reads == 0 && res.writes == 0 && has("and the backend has no configuration writer"));
    cfg[0x50] = 0;
    shadow_on = NV_FALSE;
}

/* an opcode the core has not ported: the walk of its script stops there,
 * and BIOS.TXT and REPORT.TXT name it with its script and offset */
static void test_unported(void)
{
    struct ci_backend be;
    struct ci_result res;
    counts_reset();
    rom[0x3c8] = 0x47;                              /* ANDN_REG: nouveau has it, the core does not */
    rom_checksum();
    build_card(0x092880a2u, 0xc0110111u);
    backend(&be);
    be.pci_wr32 = be_pci_wr32;
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(res.refused == 0 && bad_reads == 0 && res.writes == 0);
    CHECK(bios("\nscript 03c8 post-1 ops 1 stopped 03c8 47 ANDN_REG unported\ncensus 03c8 47:1\n"));
    CHECK(bios("\nopcode 47 ANDN_REG 1 unported\n") && bios("\nunported 03c8 03c8 47 ANDN_REG\n"));
    CHECK(bios("\nscripts 7 ops 14 distinct 8 unported 1 stopped 1\n"));
    CHECK(bios("\ninput1 not-enabled\n"));
    CHECK(has("\nVerdict: not yet: the card's BIOS asks for steps the driver lacks.\n"));
    CHECK(has("1 NOT PORTED, 1 WALKS STOP\n") && has("  opcode 47 ANDN_REG at 03c8 (script 03c8) is not ported\n"));
    build_rom();
}

/* nouveau's DCB fixup by subsystem (core/bios/bios.h nv50_bios_set_board):
 * the XFX GeForce GTS 250 1682:2605's four entries in the synthetic ROM,
 * that board's IDs in configuration space: REPORT.TXT and BIOS.TXT list
 * the repaired entries, then the ROM's, and the hex decodes the same */
static void test_dcb_fixup(void)
{
    static const u32 xfx[5][2] = {
        { 0x02000300u, 0x00000028u }, { 0x01010312u, 0x00020030u }, { 0x04021310u, 0x00000028u },
        { 0x02021322u, 0x00020010u }, { 0x0000000eu, 0x00000000u },
    };
    struct ci_backend be;
    struct ci_result res;
    u32 i;
    counts_reset();
    rom[0x202] = 5;
    for (i = 0; i < 5u; i++) { put32(rom, 0x217 + i * 8u, xfx[i][0]); put32(rom, 0x21b + i * 8u, xfx[i][1]); }
    rom_checksum();
    put16(cfg, 0x02, 0x0615); put16(cfg, 0x2c, 0x1682); put16(cfg, 0x2e, 0x2605);
    build_card(0x092a80a2u, 0xc0110111u);
    backend(&be);
    be.pci_wr32 = be_pci_wr32;
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(res.refused == 0 && bad_reads == 0);
    CHECK(has("\n  0: ANALOG or 2 heads 3 connector 2 i2c 0 location 0 link 0 hash 0000/0302\n"));
    CHECK(has("\n  2: ANALOG or 4 heads 3 connector 0 i2c 1 location 0 link 0 hash 0000/0304\n"));
    CHECK(has("\nDCB repaired for the XFX GeForce GTS 250 (subsystem 1682:2605) as nouveau does"));
    CHECK(has("\n  ROM 0: ANALOG or 2 heads 3 connector 0 i2c 0 location 0 link 0 hash 0000/0302\n"));
    CHECK(has("\n  ROM 2: ANALOG or 4 heads 3 connector 1 i2c 1 location 0 link 0 hash 0000/0304\n"));
    CHECK(bios("\n  0: ANALOG or 2 heads 3 connector 2 i2c 0") && bios("\n  ROM 3: TMDS   or 2 heads 3 connector 1 i2c 2"));
    CHECK(bios("\nselfcheck same\n"));
    /* another subsystem: the ROM's entries alone */
    counts_reset();
    put16(cfg, 0x2e, 0x2606);
    build_card(0x092a80a2u, 0xc0110111u);
    backend(&be);
    be.pci_wr32 = be_pci_wr32;
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(has("\n  0: ANALOG or 2 heads 3 connector 0 i2c 0") && !has("DCB repaired") && !holds("NV50INFO/BIOS.TXT", "DCB repaired"));
    CHECK(has("\nVerdict: supported. Install with NV50.INF (INSTALL.TXT section 4).\n"));
    /* the verdict by ID: a 9800 GT is offered by the second INF, an ID no INF has is not */
    counts_reset();
    put16(cfg, 0x02, 0x0605);
    build_card(0x092a80a2u, 0xc0110111u);
    backend(&be);
    be.pci_wr32 = be_pci_wr32;
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(has("In the driver's INF: no, TRY\\NV50TRY.INF offers it (not confirmed)"));
    CHECK(has("\nVerdict: worth a try with TRY\\NV50TRY.INF (INSTALL.TXT section 10).\n"));
    counts_reset();
    put16(cfg, 0x02, 0x061f);
    build_card(0x092a80a2u, 0xc0110111u);
    backend(&be);
    be.pci_wr32 = be_pci_wr32;
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(has("\nVerdict: the chip fits, the kit has no entry for this ID. Send the report.\n"));
    build_rom();
    build_cfg();
}

/* A fan table with trip points (a Club3D 9800 GT's public image, its
 * 70 C point's duty bits made 5, duty_lut's 0) and a linear entry: the
 * report and BIOS.TXT name trip mode and the points as the driver runs
 * them; with a minimum duty of 0 the driver refuses them and says why */
static void test_fan_trip(void)
{
    static const u8 trips[][3] = {
        { 0x22, 0x23, 0x64 }, { 0x24, 0x13, 0x44 }, { 0x24, 0x63, 0x54 }, { 0x24, 0xb3, 0x84 },
        { 0x24, 0x03, 0xa5 }, { 0x24, 0x53, 0xc5 }, { 0x46, 0x3c, 0x5a },
    };
    struct ci_backend be;
    struct ci_result res;
    u32 i;
    counts_reset();
    rom[0x303] = (u8)NV_ARRAY_SIZE(trips);
    for (i = 0; i < NV_ARRAY_SIZE(trips); i++) memcpy(&rom[0x304 + i * 3u], trips[i], 3);
    rom_checksum();
    build_card(0x092a80a2u, 0xc0110111u);
    backend(&be);
    be.pci_wr32 = be_pci_wr32;
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(res.refused == 0 && bad_reads == 0);
    CHECK(has("Fan: a PWM fan with trip points on GPIO line 4: the driver runs them as nouveau does, 35-100 %, "
              "65 C 40 %, 70 C 40 %, 75 C 75 %, 80 C 85 %, 85 C 100 % (hysteresis 3 3 3 3 3 C) (trip mode runs on the GeForce 9800 GT)\n"));
    /* duty_lut[5] = 0 at 70 C: raised to the 40 % under it */
    CHECK(bios("\nfan pwm-trip line 4 duty 35-100 points 65/40/3 70/40/3 75/75/3 80/85/3 85/100/3 normalised\n"));
    CHECK(bios("\nselfcheck same\n"));
    counts_reset();
    rom[0x305] = 0x00;                              /* 0x22 = 6400: a minimum of 0 % */
    rom_checksum();
    build_card(0x092a80a2u, 0xc0110111u);
    backend(&be);
    be.pci_wr32 = be_pci_wr32;
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(has("Fan: a PWM fan with trip points on GPIO line 4 the driver leaves alone: a minimum duty of 0 %"));
    CHECK(bios("\nfan gpio-other line 4 pwm: the driver leaves it at its POST duty, trip points refused: a minimum duty of 0 %"));
    build_rom();
    build_cfg();
}

/* a card nothing has POSTed (PMC_ENABLE 40030000, as a UEFI host leaves
 * it): PMC and PTIMER's time, no PROM, nothing else */
static void test_cold(void)
{
    struct ci_backend be;
    struct ci_result res;
    counts_reset();
    build_card(0x092a00a2u, 0x40030000u);
    backend(&be);
    be.pci_wr32 = be_pci_wr32;
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(res.cold && !res.stopped && res.refused == 0 && bad_reads == 0);
    CHECK(nreads <= 9u && prom_reads == 0 && !res.prom && res.writes == 0 && nwrites == 0);
    CHECK(has("State: NOT POSTED") && has("Nothing else was read"));
    CHECK(has("\nVerdict: not known yet: nothing has started the card (not POSTed)"));
    CHECK(file("NV50INFO.ZIP", NULL) && file("NV50INFO/REGS.TXT", NULL));
    CHECK(holds("NV50INFO/REGS.TXT", "# skipped everything else: the card is not POSTed"));
    build_card(0x092880a2u, 0xc0110111u);
}

/* BOOT0 0 and a chip outside the family stop the walk after one read */
static void test_stop(void)
{
    struct ci_backend be;
    struct ci_result res;
    counts_reset();
    build_card(0, 0xc0110111u);
    backend(&be);
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(res.stopped && nreads == 1 && res.refused == 0 && !res.prom);
    CHECK(has("STOPPED: BOOT0 reads 0"));
    CHECK(has("\nVerdict: none: the card did not answer. Please send the report.\n"));
    CHECK(file("NV50INFO.ZIP", NULL) && file("NV50INFO/PCI.TXT", NULL));
    counts_reset();
    build_card(0x0c4000a1u, 0xc0110111u);           /* chipset c4: a Fermi */
    backend(&be);
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(res.stopped && nreads == 1 && has("not one of the NV50 family"));
    /* another NV50 chip: read, not decoded, no context program */
    counts_reset();
    build_card(0x084100a2u, 0xc0110111u);
    backend(&be);
    CHECK(ci_report(&be, 0, &res) == 0);
    CHECK(!res.stopped && res.refused == 0 && bad_reads == 0);
    CHECK(has("chipset 84 (G84") && has("The driver's chip: no") && has("Context program: generated for mask") &&
          has("the mask is NOT confirmed on a card"));
    CHECK(has("Clocks: chipset 84 is not decoded"));
}

/* /DEEP: the writes happen, 0x1084 is put back, the fuses are read */
static void test_deep(void)
{
    struct ci_backend be;
    struct ci_result res;
    u32 sw = 0;
    counts_reset();
    build_card(0x092880a2u, 0xc0110111u);
    card_set(0x001084, 0x00000010u);
    card_set(0x0211a8, 0x00000001u);
    backend(&be);
    be.wr32 = be_wr32;
    be.pci_wr32 = be_pci_wr32;
    CHECK(ci_parse_switch("/deep", &sw) && sw == CI_SW_ALL);
    CHECK(!ci_parse_switch("/nonsense", &sw));
    sw = 0;
    CHECK(ci_parse_switch("--fuse", &sw) && ci_parse_switch("-I2C", &sw) && sw == (CI_SW_FUSE | CI_SW_I2C));
    CHECK(ci_report(&be, CI_SW_ALL, &res) == 0);
    CHECK(res.writes > 0 && nwrites > 0 && res.refused == 0 && bad_reads == 0);
    CHECK(card_rd(0x001084, boot0_now) == 0x00000010u);
    CHECK(has("Switches: /FUSE /BARSIZE /DACSENSE /I2C /EDID\n"));
    CHECK(has("Fuse 0x1a8 (/FUSE): 1: the sensor is calibrated"));
    CHECK(has("/DACSENSE: DAC0 (DCB 0)"));
    CHECK(has("/I2C: port 0 (00e138): no answer"));
    CHECK(has("/EDID: port 0: no answer at 50"));
    CHECK(sizing == 0);
    CHECK(has("BAR0: memory f6000000, 32-bit, 16 MiB (/BARSIZE)"));
    CHECK(has("BAR1: memory 00000000e0000000, 64-bit, prefetchable, 256 MiB (/BARSIZE)"));
    CHECK(has("BAR3: memory 00000000f4000000, 64-bit, 32 MiB (/BARSIZE)"));
    CHECK(has("BAR5: I/O e000, 128 bytes (/BARSIZE)"));
    CHECK(has("ROM BAR: 00000000, 128 KiB (/BARSIZE)"));
}

/* CI_SCREEN=REPORT.TXT: NV50INFO's screen lines of that report, wrapped,
 * on stdout (test_check.py runs it on the local packages) */
static int screen_file(const char *path)
{
    static u8 buf[0x20000];
    struct ci_buf w;
    FILE *f = fopen(path, "rb");
    u32 n = f ? (u32)fread(buf, 1, sizeof buf, f) : 0;
    if (f) fclose(f);
    if (!n) { fprintf(stderr, "test_cardinfo: cannot read %s\n", path); return 1; }
    ci_buf_init(&w);
    (void)screen_of(buf, n, &w);
    if (!w.oom) fwrite(w.p, 1, w.len, stdout);
    ci_buf_free(&w);
    return fails ? 1 : 0;
}

int main(void)
{
#if !defined(NV50_OS_MMIO_FUNCS)
    os_log_set_level(OS_LOG_ERR);
#endif
    if (getenv("CI_SCREEN")) return screen_file(getenv("CI_SCREEN"));
    build_rom();
    build_cfg();
    test_vectors();
    test_zip();
    test_report();
    test_shadow_and_driver();
    test_prom();
    test_unported();
    test_dcb_fixup();
    test_fan_trip();
    test_stop();
    test_cold();
    test_deep();
    files_free();
    if (fails) { fprintf(stderr, "test_cardinfo: %d failures\n", fails); return 1; }
    printf("test_cardinfo: ok\n");
    return 0;
}
