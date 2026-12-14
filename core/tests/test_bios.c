/* SPDX-License-Identifier: MIT */
/* test_bios.c - the VBIOS tables and init-script interpreter (core/bios)
 * against the fake BAR0.
 *
 * Always: a synthetic BIT ROM whose scripts use every ported opcode,
 * executed on the fake card, every register write checked; the
 * refusal of an opcode that is not ported; the PLL calculator against the
 * coefficients nouveau programmed on the card (ref/dumps/
 * 2026-11-01-after-modeset.txt: 0x614104/0x614108 for 65000 kHz); the
 * script budget (G5 of docs/history/plans/display-recovery-plan.md) on a
 * script that calls itself and one that repeats for ever; the dry run of every
 * script of the synthetic ROM, and its POST, against nvbios's listing of
 * it (core/tests/bios/synthetic-scripts.txt, make gen-bios). With each
 * card ROM in $VM_DIR (or NV50_TEST_ROM), its largest run against the
 * budget (M7).
 *
 * With card A's ROM, VBIOS 62.92.89.00.07 (NV50_TEST_ROM, else
 * $VM_DIR/vbios-62.92.89.00.07.rom, else $VM_DIR/gts250.rom when that is
 * the same version; skipped with a message otherwise, docs/hw/gts250.md
 * "The two boards"): the tables against docs/hw/gts250.md, the whole POST
 * executed on the fake card, the POST guard, and, when nvbios is built
 * (ref/envytools, or NVBIOS), the dry run of every script against nvbios's
 * listing of that image, made at test time (tools/gen/nvbios_fixture.py;
 * the ROM is NVIDIA's, so neither it nor its listing is committed). */
#include "testcore.h"
#include "bios/bios.h"
#include "disp/i2c.h"
#include "hw/nv50_regs_extra.h"

/* ---------------------------------------------------------------- opcode recorder */

struct op { u32 offset; char name[32]; };
static struct op ops[8192];
static u32 nops;
static int verbose;     /* NV50_TEST_VERBOSE: the interpreter's trace and the op list */

static void on_op(void *ctx, const struct nv50_bios_init *init, u8 opcode, const char *name)
{
    (void)ctx; (void)opcode;
    if (verbose) fprintf(stderr, "  op %04x %s\n", init->offset, name);
    if (nops < NV_ARRAY_SIZE(ops)) {
        ops[nops].offset = init->offset;
        strncpy(ops[nops].name, name, sizeof ops[nops].name - 1);
        ops[nops].name[sizeof ops[nops].name - 1] = 0;
    }
    nops++;
}

/* first visits, in order */
static u32 first_visits(struct op *out, u32 max)
{
    u32 i, j, n = 0;
    for (i = 0; i < nops && i < NV_ARRAY_SIZE(ops); i++) {
        for (j = 0; j < n; j++) if (out[j].offset == ops[i].offset) break;
        if (j == n && n < max) out[n++] = ops[i];
    }
    return n;
}

/* ---------------------------------------------------------------- synthetic ROM */

static u8 rom[0x4000];

static void put8(u32 o, u32 v) { rom[o] = (u8)v; }
static void put16(u32 o, u32 v) { rom[o] = (u8)v; rom[o + 1] = (u8)(v >> 8); }
static void put32(u32 o, u32 v) { put16(o, v & 0xffff); put16(o + 2, v >> 16); }

/* script writer */
static u32 sp;
static void b8(u32 v) { rom[sp++] = (u8)v; }
static void b16(u32 v) { put16(sp, v); sp += 2; }
static void b32(u32 v) { put32(sp, v); sp += 4; }

#define S_MAIN0     0x2000
#define S_MAIN1     0x2200
#define S_SUB       0x2300
#define S_PLLSUB    0x2340
#define S_UNKNOWN   0x2380
#define S_REFUSED   0x23c0
#define S_DISP      0x2400
#define S_I2C       0x2440
#define S_IORESTR   0x2480
#define T_COND      0x1800
#define T_IOCOND    0x1880
#define T_IOFLAG    0x18a0
#define T_IOFLAGDATA 0x18c0
#define T_MACRO     0x1900
#define T_XLAT      0x1980
#define T_XLAT0     0x19a0
#define T_RAMXLAT   0x19c0
#define T_PLL       0x1a00
#define T_PLLREC    0x1a40

static void build_rom(void)
{
    memset(rom, 0, sizeof rom);
    rom[0] = 0x55; rom[1] = 0xaa; rom[2] = (u8)(sizeof rom / 512);
    /* PCIR at 0x1f0: size in 512-byte blocks, type 0, last */
    put16(0x18, 0x1f0);
    put32(0x1f0, 0x52494350u); put16(0x1f4, 0x10de); put16(0x1f6, 0x0615); put16(0x1fa, 0x1c);
    put16(0x200, sizeof rom / 512); put8(0x204, 0x00); put8(0x205, 0x80);

    /* DCB 4.0 at 0x1000: 2 outputs (ANALOG OR1 I2C0 conn0, TMDS OR0 I2C0 conn0 link 3) */
    put16(0x36, 0x1000);
    put8(0x1000, 0x40); put8(0x1001, 0x27); put8(0x1002, 2); put8(0x1003, 8);
    put16(0x1004, 0x1100);              /* i2c table */
    put32(0x1006, 0x4edcbdcbu);
    put16(0x100a, 0x1180);              /* gpio table */
    put16(0x1014, 0x1200);              /* connector table */
    put32(0x1027 + 0, 0x02000300u);     /* ANALOG: or mask 2 (DAC1), heads 3, i2c 0, conn 0 */
    put32(0x1027 + 4, 0x00000000u);
    put32(0x102f + 0, 0x01000302u);     /* TMDS: or mask 1 (SOR0), heads 3, i2c 0, conn 0 */
    put32(0x102f + 4, 0x00000030u);     /* link 3 */
    /* I2C table 4.0: 3 NVIO ports loc 0, 1, 3; defaults byte: PRI = 2, SEC = 0 */
    put8(0x1100, 0x40); put8(0x1101, 5); put8(0x1102, 3); put8(0x1103, 4); put8(0x1104, 0x02);
    put8(0x1105 + 0, 0x00); put8(0x1105 + 3, 0x05);
    put8(0x1109 + 0, 0x01); put8(0x1109 + 3, 0x05);
    put8(0x110d + 0, 0x03); put8(0x110d + 3, 0x05);
    /* GPIO table 4.0: two entries */
    put8(0x1180, 0x40); put8(0x1181, 6); put8(0x1182, 2); put8(0x1183, 4);
    put32(0x1186, 0x07e00700u);         /* line 0 func 0x07 (HPD_0), log0 0 log1 3 -> in */
    put32(0x118a, 0xa34009e4u);         /* line 4 func 0x09 (FAN_PWM): log0 2 (in), log1 1 (out hi); defs bit24 = 1 */
    /* connector table 4.0 */
    put8(0x1200, 0x40); put8(0x1201, 5); put8(0x1202, 1); put8(0x1203, 4);
    put8(0x1205, 0x30); put8(0x1206, 0x10); put8(0x1207, 0x00); put8(0x1208, 0x00);   /* DVI-I, hpd bit 0 */

    /* external-device table 4.0 (DCB + 18), the 8800 GT's: an ADT7473 at
     * 0x2e and a type 0x41 at 0x70 on the primary port, two unused */
    put16(0x1012, 0x1280);
    put8(0x1280, 0x40); put8(0x1281, 5); put8(0x1282, 4); put8(0x1283, 4);
    put32(0x1285, 0x00005c70u); put32(0x1289, 0x0000e041u); put32(0x128d, 0x000000ffu); put32(0x1291, 0x000000ffu);

    /* BIT at 0x400: entries of 6 bytes */
    put8(0x400, 0xff); put8(0x401, 0xb8); put8(0x402, 'B'); put8(0x403, 'I'); put8(0x404, 'T');
    put16(0x406, 0x0100); put8(0x408, 12); put8(0x409, 6); put8(0x40a, 6);
    { u32 i; u8 sum = 0; for (i = 0x400; i < 0x40b; i++) sum = (u8)(sum + rom[i]); put8(0x40b, 0x100 - sum); }   /* BIT 1.0 header checksum (nvbios checks it) */
    /* 'i' version 1: version bytes */
    put8(0x40c, 'i'); put8(0x40d, 2); put16(0x40e, 0x30); put16(0x410, 0x500);
    put8(0x500, 0x07); put8(0x501, 0x00); put8(0x502, 0x92); put8(0x503, 0x62); put8(0x504, 0x89);
    /* 'I' version 1: init tables at 0x600 (len 0x12 so the unknown script pointer is there) */
    put8(0x412, 'I'); put8(0x413, 1); put16(0x414, 0x12); put16(0x416, 0x600);
    put16(0x600 + 0x00, 0x700);         /* script table */
    put16(0x600 + 0x04, T_MACRO);
    put16(0x600 + 0x06, T_COND);
    put16(0x600 + 0x08, T_IOCOND);
    put16(0x600 + 0x0a, T_IOFLAG);
    put16(0x600 + 0x10, T_XLAT);
    put16(0x600 + 0x0e, S_UNKNOWN);
    /* 'M' version 1: ramcfg count 4 at +2, xlat at +3 */
    put8(0x418, 'M'); put8(0x419, 1); put16(0x41a, 0x0d); put16(0x41c, 0x680);
    put8(0x682, 4); put16(0x683, T_RAMXLAT);
    /* 'C' version 1: pll limits pointer at +8 */
    put8(0x41e, 'C'); put8(0x41f, 1); put16(0x420, 0x0e); put16(0x422, 0x690);
    put16(0x698, T_PLL);
    /* 'U' version 1: display script table */
    put8(0x424, 'U'); put8(0x425, 1); put16(0x426, 0x03); put16(0x428, 0x6a0);
    put16(0x6a0, 0x1b00);
    /* 'P' unused filler */
    put8(0x42a, 'P'); put8(0x42b, 1); put16(0x42c, 0x19); put16(0x42e, 0x6c0);

    /* script table: 0 = main0, 1 = main1, 2 = 0 (end); 3 = pll sub (INIT_SUB target) */
    put16(0x700, S_MAIN0); put16(0x702, S_MAIN1); put16(0x704, 0); put16(0x706, S_PLLSUB);

    /* condition table (12 bytes each), on BOOT0 (the fake reads 0x092a00a2 at 0):
     * 0: chipset byte == 0x92 (true); 1: == 0 (false); 2: R[0x9100] & 1 == 1 (never) */
    put32(T_COND + 0, 0x000000); put32(T_COND + 4, 0x0ff00000); put32(T_COND + 8, 0x09200000);
    put32(T_COND + 12, 0x000000); put32(T_COND + 16, 0x0ff00000); put32(T_COND + 20, 0x00);
    put32(T_COND + 24, 0x009100); put32(T_COND + 28, 0x01); put32(T_COND + 32, 0x01);
    /* io condition table (5 bytes): 0: CR[0x28] & 0x80 == 0x80 */
    put16(T_IOCOND, 0x3d4); put8(T_IOCOND + 2, 0x28); put8(T_IOCOND + 3, 0x80); put8(T_IOCOND + 4, 0x80);
    /* io flag condition (9 bytes): 0: (CR[0x3c] & 0xf0) >> 4 -> data[T_IOFLAGDATA + v] & 1 == 1 */
    put16(T_IOFLAG, 0x3d4); put8(T_IOFLAG + 2, 0x3c); put8(T_IOFLAG + 3, 0xf0); put8(T_IOFLAG + 4, 4);
    put16(T_IOFLAG + 5, T_IOFLAGDATA); put8(T_IOFLAG + 7, 0x01); put8(T_IOFLAG + 8, 0x01);
    put8(T_IOFLAGDATA + 0, 0); put8(T_IOFLAGDATA + 1, 1);
    /* macro table (8 bytes): 0: R[0x9200] = 0x144 */
    put32(T_MACRO + 0, 0x009200); put32(T_MACRO + 4, 0x144);
    /* xlat table: entry 0 -> T_XLAT0: byte i -> 0xf - i */
    put16(T_XLAT, T_XLAT0);
    { u32 i; for (i = 0; i < 16; i++) put8(T_XLAT0 + i, 0xf - i); }
    /* ramcfg xlat: strap s -> group (s + 1) & 3 */
    { u32 i; for (i = 0; i < 16; i++) put8(T_RAMXLAT + i, (i + 1) & 3); }

    /* PLL limits table v0x30: header 4, entry len 10, 3 entries: VPLL0 and
     * MEMORY as the GTS 250's ROM has them (nvbios -p pll), and a CORE
     * record with a usable input range */
    put8(T_PLL, 0x30); put8(T_PLL + 1, 4); put8(T_PLL + 2, 10); put8(T_PLL + 3, 3);
    put8(T_PLL + 4, NV50_PLL_VPLL0); put16(T_PLL + 5, T_PLLREC); put32(T_PLL + 7, 0x614100);
    put8(T_PLL + 14, NV50_PLL_MEMORY); put16(T_PLL + 15, T_PLLREC + 0x20); put32(T_PLL + 17, 0x004008);
    put8(T_PLL + 24, NV50_PLL_CORE); put16(T_PLL + 25, T_PLLREC + 0x40); put32(T_PLL + 27, 0x004028);
    /* VCO1 250-500 MHz in 4-14, N 20-255 M 1-2; VCO2 500-1000 in 27-75, N 14-255 M 1-255; P max 6; ref 27000 */
    put16(T_PLLREC + 0, 250); put16(T_PLLREC + 2, 500); put16(T_PLLREC + 4, 500); put16(T_PLLREC + 6, 1000);
    put16(T_PLLREC + 8, 4); put16(T_PLLREC + 10, 27); put16(T_PLLREC + 12, 14); put16(T_PLLREC + 14, 75);
    put8(T_PLLREC + 16, 20); put8(T_PLLREC + 17, 255); put8(T_PLLREC + 18, 1); put8(T_PLLREC + 19, 2);
    put8(T_PLLREC + 20, 14); put8(T_PLLREC + 21, 255); put8(T_PLLREC + 22, 1); put8(T_PLLREC + 23, 255);
    put8(T_PLLREC + 25, 6); put8(T_PLLREC + 27, 0); put32(T_PLLREC + 28, 27000);
    /* MEMORY as on the card: VCO1 550-1100 MHz, input 14-0 MHz (max 0!), N 14-255 M 1-255;
     * VCO2 fixed N 1 M 1; P max 7, bias 3; ref 108000. With max_inputfreq 0 nouveau's
     * getMNP_double skips every M1 and the PLL is never programmed (a warning). */
    put16(T_PLLREC + 0x20, 550); put16(T_PLLREC + 0x22, 1100); put16(T_PLLREC + 0x24, 550); put16(T_PLLREC + 0x26, 1100);
    put16(T_PLLREC + 0x28, 14); put16(T_PLLREC + 0x2a, 75); put16(T_PLLREC + 0x2c, 0); put16(T_PLLREC + 0x2e, 65535);
    put8(T_PLLREC + 0x30, 14); put8(T_PLLREC + 0x31, 255); put8(T_PLLREC + 0x32, 1); put8(T_PLLREC + 0x33, 255);
    put8(T_PLLREC + 0x34, 1); put8(T_PLLREC + 0x35, 1); put8(T_PLLREC + 0x36, 1); put8(T_PLLREC + 0x37, 1);
    put8(T_PLLREC + 0x39, 7); put8(T_PLLREC + 0x3b, 3); put32(T_PLLREC + 0x3c, 108000);
    /* CORE, usable: VCO1 550-1100 MHz, input 14-65535 MHz, N 14-255 M 1-8; VCO2 fixed; P max 5; ref 108000 */
    put16(T_PLLREC + 0x40, 550); put16(T_PLLREC + 0x42, 1100); put16(T_PLLREC + 0x44, 550); put16(T_PLLREC + 0x46, 1100);
    put16(T_PLLREC + 0x48, 14); put16(T_PLLREC + 0x4a, 75); put16(T_PLLREC + 0x4c, 65535); put16(T_PLLREC + 0x4e, 65535);
    put8(T_PLLREC + 0x50, 14); put8(T_PLLREC + 0x51, 255); put8(T_PLLREC + 0x52, 1); put8(T_PLLREC + 0x53, 8);
    put8(T_PLLREC + 0x54, 1); put8(T_PLLREC + 0x55, 1); put8(T_PLLREC + 0x56, 1); put8(T_PLLREC + 0x57, 1);
    put8(T_PLLREC + 0x59, 5); put8(T_PLLREC + 0x5b, 0); put32(T_PLLREC + 0x5c, 108000);

    /* display script table v0x21 at 0x1b00: hdr 5, len 2, cnt 2, sub 0x0c; subtables at 0x1b20 (type 0, DAC) and 0x1b40 (type 2, TMDS) */
    put8(0x1b00, 0x21); put8(0x1b01, 5); put8(0x1b02, 2); put8(0x1b03, 2); put8(0x1b04, 0x0c);
    put16(0x1b05, 0x1b20); put16(0x1b07, 0x1b40);
    put16(0x1b20, 0x0000); put32(0x1b22, 0x10103cf); put8(0x1b25, 1); put16(0x1b26, 0); put16(0x1b28, 0); put16(0x1b2a, 0);
    /* configs are 6 bytes: proto, flags, clkcmp[0], clkcmp[1] (nouveau reads flags as rd16 and keeps the low byte) */
    put8(0x1b2c, 0xff); put8(0x1b2d, 0xff); put16(0x1b2e, 0x1b60); put16(0x1b30, 0);
    put16(0x1b40, 0x0002); put32(0x1b42, 0x30103c1); put8(0x1b45, 2); put16(0x1b46, S_DISP); put16(0x1b48, 0); put16(0x1b4a, 0);
    put8(0x1b4c, 0x00); put8(0x1b4d, 0x01); put16(0x1b4e, 0x1b60); put16(0x1b50, 0);
    put8(0x1b52, 0x00); put8(0x1b53, 0x05); put16(0x1b54, 0x1b68); put16(0x1b56, 0);
    /* clock compare arrays (khz / 10 >= entry): 0x1b60: >= 10800 kHz -> 0x1c00, else 0x1c10; 0x1b68: any -> 0x1c20 */
    put16(0x1b60, 1080); put16(0x1b62, 0x1c00); put16(0x1b64, 0); put16(0x1b66, 0x1c10);
    put16(0x1b68, 0); put16(0x1b6a, 0x1c20);
    put8(0x1c00, 0x71); put8(0x1c10, 0x71); put8(0x1c20, 0x71);   /* the clock-compare scripts: DONE */

    /* ---- script 0: everything but the sub/pll/i2c/io pieces */
    sp = S_MAIN0;
    b8(0x7a); b32(0x000200); b32(0x00000000);          /* ZM_REG R[0x200] = 0 (-> 1) */
    b8(0x33); b8(3);                                    /* REPEAT 3 */
    b8(0x6e); b32(0x009400); b32(0xffffffff); b32(0x1); /* NV_REG R[0x9400] |= 1 */
    b8(0x36);                                           /* END_REPEAT */
    b8(0x75); b8(0);                                    /* CONDITION 0: chipset byte == 0x92 (true) */
    b8(0x7a); b32(0x009404); b32(0x11111111);           /* ZM_REG */
    b8(0x38);                                           /* NOT */
    b8(0x7a); b32(0x009408); b32(0x22222222);           /* skipped */
    b8(0x72);                                           /* RESUME */
    b8(0x75); b8(1);                                    /* CONDITION 1: == 0x00 (false) */
    b8(0x7a); b32(0x00940c); b32(0x33333333);           /* skipped */
    b8(0x5b); b16(S_SUB);                               /* SUB_DIRECT not followed while not executing */
    b8(0x72);                                           /* RESUME */
    b8(0x5b); b16(S_SUB);                               /* SUB_DIRECT */
    b8(0x6f); b8(0);                                    /* MACRO 0: R[0x9200] = 0x144 */
    b8(0x90); b32(0x009200); b32(0x009204);             /* COPY_ZM_REG R[0x9204] = R[0x9200] */
    b8(0x5f); b32(0x009200); b8(0x04); b32(0x000000ff); b32(0x00000001); b32(0x009208); b32(0x000000ff);
                                                        /* COPY_NV_REG R[0x9208] &= ~0xff |= ((0x144 >> 4) & 0xff) ^ 1 = 0x15 */
    b8(0x96); b32(0x000000); b8(0x14); b8(0x0f); b8(0); b32(0x00920c); b32(0x000000f0); b8(4);
                                                        /* INIT_XLAT R[0x920c] &= ~0xf0 |= X0((boot0 >> 20) & 0xf = 2) << 4 = 0xd0 */
    b8(0x8f); b32(0x009210); b8(4); b8(2);              /* RAM_RESTRICT_ZM_REG_GROUP: 2 regs, 4 groups */
    b32(0xa0); b32(0xa1); b32(0xa2); b32(0xa3);
    b32(0xb0); b32(0xb1); b32(0xb2); b32(0xb3);
    b8(0x58); b32(0x009220); b8(2); b32(0xc0); b32(0xc1);   /* ZM_REG_SEQUENCE */
    b8(0x74); b16(0x03e8);                              /* TIME 1000 us */
    b8(0x56); b8(2); b8(1);                             /* CONDITION_TIME cond 2 retry 1: R[0x9100] bit 0 never set -> stops executing */
    b8(0x7a); b32(0x009224); b32(0x44444444);           /* skipped */
    b8(0x72);                                           /* RESUME */
    b8(0x53); b8(0x3f); b8(0x57);                       /* ZM_CR CR3F = 0x57 */
    b8(0x52); b8(0x40); b8(0x0f); b8(0x50);             /* CR CR40 &= 0x0f |= 0x50 */
    b8(0x51); b8(0x41); b8(0x42); b8(0x10); b8(2); b8(0xaa); b8(0xbb);   /* CR_INDEX_ADDR */
    b8(0x37); b32(0x000000); b8(0x14); b8(0x0f); b16(0x3d4); b8(0x43); b8(0xf0);   /* COPY CR43 &= 0xf0 |= (boot0 >> 20) & 0xf = 2 */
    b8(0x63);                                           /* COMPUTE_MEM */
    b8(0x8e);                                           /* GPIO */
    b8(0x71);                                           /* DONE */
    CHECK(sp < S_MAIN1);

    /* ---- script 1: sub scripts, pll, io, i2c, io conditions */
    sp = S_MAIN1;
    b8(0x6b); b8(3);                                    /* SUB 3 -> pll sub */
    b8(0x69); b16(0x03c3); b8(0x00); b8(0x01);          /* IO I[0x3c3] = 1: the 0x614100 sequence */
    b8(0x76); b8(0);                                    /* IO_CONDITION 0: CR28 & 0x80 (false on the fake) */
    b8(0x4d); b8(0x80); b8(0xd4); b8(1); b8(0x80); b8(0x86);   /* ZM_I2C_BYTE (skipped) */
    b8(0x72);
    b8(0x39); b8(0);                                    /* IO_FLAG_CONDITION 0: CR3C >> 4 = 0 -> data 0 -> false */
    b8(0x7a); b32(0x009228); b32(0x55555555);           /* skipped */
    b8(0x72);
    b8(0x71);
    CHECK(sp < S_SUB);

    sp = S_SUB;
    b8(0x7a); b32(0x009230); b32(0x5b5b5b5b);
    b8(0x71);

    sp = S_PLLSUB;
    b8(0x87); b8(NV50_PLL_MEMORY);                      /* RAM_RESTRICT_PLL: 4 groups, group 1 = 1100000 kHz: fails (see the limits) */
    b32(1000000); b32(1100000); b32(900000); b32(800000);
    b8(0x87); b8(NV50_PLL_CORE);                        /* RAM_RESTRICT_PLL CORE 1100000 kHz: programmed */
    b32(1000000); b32(1100000); b32(900000); b32(800000);
    b8(0x71);

    sp = S_UNKNOWN;
    b8(0x7a); b32(0x009234); b32(0x0ddb0ddb);
    b8(0x71);

    sp = S_REFUSED;
    b8(0x7a); b32(0x009238); b32(0x00000001);
    b8(0x47); b32(0x009238); b32(0x00000001);           /* ANDN_REG: nouveau has it, we refuse */
    b8(0x7a); b32(0x00923c); b32(0x00000002);           /* never reached */
    b8(0x71);

    sp = S_DISP;                                        /* TMDS display script: OR-relative registers */
    b8(0x58); b32(0x4061c040); b8(2); b32(0x1f000000); b32(0x1e000000);
    b8(0x71);

    sp = S_I2C;
    b8(0x4d); b8(0x80); b8(0xd4); b8(1); b8(0x80); b8(0x86);   /* ZM_I2C_BYTE I2C[PRI][0x6a] reg 0x80 = 0x86 */
    b8(0x71);
    CHECK(sp < S_IORESTR);

    sp = S_IORESTR;                                     /* the choices by a CR strap (the 8800 GT's ROM, CR88) */
    b8(0x53); b8(0x88); b8(0x02);                       /* ZM_CR CR88 = 0x02 */
    b8(0x32); b16(0x03d4); b8(0x88); b8(0x07); b8(0); b8(4); b32(0x009240);   /* IO_RESTRICT_PROG: entry 2 of 4 */
    b32(0xe0); b32(0xe1); b32(0xe2); b32(0xe3);
    b8(0x4a); b16(0x03d4); b8(0x88); b8(0x06); b8(1); b8(2); b32(0x004028);   /* IO_RESTRICT_PLL2: entry 1 of 2 on CORE */
    b32(1000000); b32(1100000);
    b8(0x7a); b32(0x009244); b32(0x000000e4);           /* ZM_REG: the walk goes on behind both lists */
    b8(0x7a); b32(0x009248); b32(0x1234fff0);           /* ZM_REG, then ZM_MASK_ADD (a G94 image's opcode): */
    b8(0x97); b32(0x009248); b32(0xffff0000); b32(0x00000020);   /* the low half + 0x20, its carry dropped */
    b8(0x71);
    CHECK(sp < 0x2500);
}

/* NV50_TEST_WRITE_ROM: the synthetic ROM as a file, the input of
 * tools/gen/bios-fixture.sh (nvbios lists it into core/tests/bios/) */
static int write_rom(const char *path)
{
    FILE *f = fopen(path, "wb");
    build_rom();
    if (!f || fwrite(rom, 1, sizeof rom, f) != sizeof rom) { fprintf(stderr, "test_bios: cannot write %s\n", path); if (f) fclose(f); return 1; }
    fclose(f);
    return 0;
}

static u32 vga_dword(void) { return fake_reg(0x6013d4); }

static void test_synthetic(void)
{
    struct nv50_core c;
    struct nv50_bios b;
    struct nv50_bios_init init;
    struct nv50_dcb_output outp;
    struct nv50_bios_outp oinfo;
    struct nv50_pll_limits pll;
    struct nv50_i2c_bus bus;
    u8 ver, hdr, cnt, len;
    nv_bool posted = NV_FALSE;
    int N1, M1, N2, M2, P;
    u32 ops_n, writes;

    build_rom();
    fake_log_quiet(!verbose);
    CHECK_EQ(nv50_bios_parse(&b, rom, sizeof rom, 0x92), NV50_OK);
    CHECK_EQ(b.size, sizeof rom);
    CHECK_EQ(b.bit_offset, 0x400);
    CHECK_EQ(b.ver_major, 0x62);
    CHECK_EQ(b.ver_chip, 0x92);
    CHECK_EQ(nv50_bios_script(&b, 0), S_MAIN0);
    CHECK_EQ(nv50_bios_script(&b, 1), S_MAIN1);
    CHECK_EQ(nv50_bios_script(&b, 2), 0);
    CHECK_EQ(nv50_bios_unknown_script(&b), S_UNKNOWN);
    CHECK_EQ(nv50_bios_ramcfg_count(&b), 4);
    CHECK_EQ(nv50_bios_ramcfg_index(&b, 0), 1);          /* strap 0 -> xlat -> 1 */
    CHECK_EQ(nv50_bios_ramcfg_index(&b, 0x3c), 0);       /* strap 15 -> 0 */

    /* tables */
    CHECK(nv50_dcb_outp_parse(&b, 0, &ver, &len, &outp));
    CHECK_EQ(outp.type, NV50_DCB_OUTPUT_ANALOG); CHECK_EQ(outp.or_, 2); CHECK_EQ(outp.hashm, 0x302);
    CHECK(nv50_dcb_outp_parse(&b, 1, &ver, &len, &outp));
    CHECK_EQ(outp.type, NV50_DCB_OUTPUT_TMDS); CHECK_EQ(outp.or_, 1); CHECK_EQ(outp.link, 3);
    CHECK_EQ(outp.hasht, 0x0002); CHECK_EQ(outp.hashm, 0x3c1);
    CHECK(!nv50_dcb_outp_parse(&b, 2, &ver, &len, &outp));
    CHECK(nv50_bios_outp_match(&b, 0x0002, 0x3c1, &ver, &hdr, &cnt, &len, &oinfo));
    CHECK_EQ(oinfo.script[0], S_DISP);
    CHECK_EQ(cnt, 2);
    {
        struct nv50_bios_ocfg ocfg;
        u32 outp_ptr = 0x1b40;
        CHECK(nv50_bios_ocfg_match(&b, outp_ptr, 0, 0x05, &ver, &hdr, &cnt, &len, &ocfg));
        CHECK_EQ(ocfg.clkcmp[0], 0x1b68);
        CHECK_EQ(nv50_bios_oclk_match(&b, 0x1b60, 162000), 0x1c00);
        CHECK_EQ(nv50_bios_oclk_match(&b, 0x1b60, 5000), 0x1c10);    /* 500 < 1080: the second entry */
    }
    {
        struct nv50_dcb_i2c i2c;
        struct nv50_conn_entry conn;
        struct nv50_dcb_gpio g;
        CHECK_EQ(nv50_dcb_i2c_parse(&b, 2, &i2c), 0);
        CHECK_EQ(i2c.type, NV50_DCB_I2C_NVIO_BIT); CHECK_EQ(i2c.drive, 3);
        CHECK_EQ(nv50_dcb_i2c_parse(&b, 3, &i2c), -1);
        CHECK(nv50_conn_parse(&b, 0, &ver, &len, &conn)); CHECK_EQ(conn.type, 0x30);
        CHECK(nv50_dcb_gpio_match(&b, NV50_DCB_GPIO_FAN, 0xff, &ver, &len, &g));
        CHECK_EQ(g.line, 4); CHECK_EQ(g.log0, 0); CHECK_EQ(g.log1, 1); CHECK_EQ(g.param, 1);
    }

    /* the PLL calculator against nouveau's programming of the card
     * (ref/dumps/2026-11-01-after-modeset.txt: 0x614104 00020022, 0x614108 300f0011 at 65000 kHz) */
    CHECK_EQ(nv50_bios_pll_parse(&b, NV50_PLL_VPLL0, &pll), NV50_OK);
    CHECK_EQ(pll.reg, 0x614100); CHECK_EQ(pll.refclk, 27000); CHECK_EQ(pll.vco2.max_freq, 1000000);
    CHECK_EQ(nv50_pll_calc(&b, &pll, 65000, &N1, &M1, &N2, &M2, &P), 65025);
    CHECK_EQ(N1, 34); CHECK_EQ(M1, 2); CHECK_EQ(N2, 17); CHECK_EQ(M2, 15); CHECK_EQ(P, 3);
    CHECK_EQ(nv50_bios_pll_parse(&b, 0x004008, &pll), NV50_OK);   /* by register */
    CHECK_EQ(pll.type, NV50_PLL_MEMORY); CHECK_EQ(pll.bias_p, 3); CHECK_EQ(pll.refclk, 108000);

    /* dry run without a card: every opcode visited, nothing written, no error */
    nops = 0;
    nv50_bios_init_setup(&init, &b, NULL, S_MAIN0, NV_FALSE);
    init.on_op = on_op;
    CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
    CHECK_EQ(init.writes, 0);
    CHECK_EQ(nops, 31 + 2 * 2);          /* 31 instructions, the REPEAT body (2) twice more; SUB_DIRECT not followed */
    CHECK_EQ(ops[0].offset, S_MAIN0); CHECK(!strcmp(ops[0].name, "ZM_REG"));
    CHECK(!strcmp(ops[nops - 1].name, "DONE"));
    /* executing without a card is refused */
    nv50_bios_init_setup(&init, &b, NULL, S_MAIN0, NV_TRUE);
    CHECK_EQ(nv50_bios_exec(&init), NV50_ERR_INVAL);

    /* on the fake card */
    memset(&c, 0, sizeof c);
    fake_configure(NULL);
    CHECK(nv50_core_open(&c) == NV50_OK);
    nops = 0;
    nv50_bios_init_setup(&init, &b, &c, S_MAIN0, NV_TRUE);
    init.on_op = on_op;
    CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
    CHECK_EQ(fake_reg(0x000200), 1);                    /* ZM_REG keeps bit 0 */
    CHECK_EQ(fake_reg(0x009400), 1); CHECK_EQ(fake_reg_writes(0x009400), 3);   /* REPEAT 3 */
    CHECK_EQ(fake_reg(0x009404), 0x11111111);           /* CONDITION true */
    CHECK_EQ(fake_reg(0x009408), 0);                    /* NOT */
    CHECK_EQ(fake_reg(0x00940c), 0);                    /* CONDITION false */
    CHECK_EQ(fake_reg(0x009230), 0x5b5b5b5b); CHECK_EQ(fake_reg_writes(0x009230), 1);   /* SUB_DIRECT once */
    CHECK_EQ(fake_reg(0x009200), 0x144);                /* MACRO */
    CHECK_EQ(fake_reg(0x009204), 0x144);                /* COPY_ZM_REG */
    CHECK_EQ(fake_reg(0x009208), 0x15);                 /* COPY_NV_REG */
    CHECK_EQ(fake_reg(0x00920c), 0xd0);                 /* INIT_XLAT: boot0 & 0xf = 2 -> X0[2] = 0xd */
    CHECK_EQ(fake_reg(0x009210), 0xa1); CHECK_EQ(fake_reg(0x009214), 0xb1);   /* ramcfg group 1 */
    CHECK_EQ(fake_reg(0x009220), 0xc0); CHECK_EQ(fake_reg(0x009224), 0xc1);   /* sequence; CONDITION_TIME failed: no 0x44444444 */
    CHECK_EQ(fake_reg(0x009228), 0);
    /* VGA through the 0x601000 mirror: the fake keeps one byte per port, so
     * the dword at 0x6013d4 holds the last index (byte 0) and the last data
     * byte (byte 1): COPY on CR43 read the CR opcode's 0x50 back and ORed 2 */
    CHECK_EQ(vga_dword() & 0xffff, 0x5243);
    /* GPIO reset: HPD_0 line 0 (log0 0: out lo), fan line 4 defs 1 -> log1 1 (out hi) */
    CHECK_EQ(fake_reg(0x00e104) & 0x3, 0x2);            /* line 0: dir 0 -> (0^1)<<1 | 0 = 2 */
    CHECK_EQ((fake_reg(0x00e104) >> 16) & 0x3, 0x3);    /* line 4: out hi: 2 | 1 */
    CHECK_EQ(fake_reg(0x00e100) & 0x00010001, 0x00010001);    /* line 0: 0x07e00700 has unk0 and unk1 set */
    CHECK_EQ((fake_reg(0x00e100) >> 4) & 0x00010001, 0x00000001);   /* line 4: 0xa34009e4: unk0 1, unk1 0 */
    CHECK_EQ(nops, 31 + 2 * 2 + 2);     /* plus the SUB_DIRECT body (ZM_REG, DONE) once */

    /* script 1: SUB, the PLL, IO's 0x3c3 sequence, conditions on VGA state */
    nv50_bios_init_setup(&init, &b, &c, S_MAIN1, NV_TRUE);
    CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
    /* fake strap 0 -> ramcfg group 1 -> 1100000 kHz. MEMORY: no coefficients (as
     * nouveau on this ROM), nothing written, the script goes on. CORE: the
     * closest is N1 61 M1 6 P 0 (108000 * 61 / 6 = 1098000 kHz) */
    CHECK_EQ(fake_reg_writes(0x00400c), 0); CHECK_EQ(fake_reg_writes(0x004008), 0);
    CHECK_EQ(fake_reg_writes(0x00402c), 1);
    CHECK_EQ(fake_reg(0x00402c), (61u << 8) | 6u);
    CHECK_EQ(fake_reg(0x004028) & 0x00070000, 0);
    CHECK_EQ(fake_reg(0x614100), 0x10000018); CHECK_EQ(fake_reg(0x614900), 0x10000018);
    CHECK_EQ(fake_reg(0x000200) & 0x40000000, 0x40000000);
    CHECK_EQ(fake_reg(0x6013c0) & 0xff000000, 0x01000000);    /* I[0x3c3] = 1 is byte 3 of the 0x6013c0 dword */
    CHECK_EQ(fake_reg(0x009228), 0);                    /* IO_FLAG_CONDITION false */
    CHECK_EQ(fake_reg(0x00e180), 0);                    /* ZM_I2C_BYTE under a false IO_CONDITION: nothing */

    /* ZM_I2C_BYTE executing: on by default with a card (nouveau's buses
     * exist before POST); dropped when switched off, bit-banged on PRI =
     * port 2 = 0xe180 when on */
    nv50_bios_init_setup(&init, &b, &c, S_I2C, NV_TRUE);
    CHECK_EQ(init.i2c_enabled, NV_TRUE);
    init.i2c_enabled = NV_FALSE;
    CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
    CHECK_EQ(fake_reg_writes(0x00e180), 0);
    init.i2c_enabled = NV_TRUE;
    init.offset = S_I2C;
    CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
    CHECK(fake_reg_writes(0x00e180) > 20);              /* start, address, two bytes, stop */
    CHECK_EQ(fake_reg(0x00e180), 0x7);                  /* stop leaves SCL and SDA high (bit 2 of the initial 7 stays) */
    CHECK_EQ(nv50_i2c_bus_open(&c, &b, 0, &bus), NV50_OK); CHECK_EQ(bus.addr, 0xe138);
    CHECK_EQ(nv50_i2c_bus_open(&c, &b, 3, &bus), NV50_ERR_INVAL);

    /* IO_RESTRICT_PROG and IO_RESTRICT_PLL2: the entry the CR88 strap
     * names (2, then (2 & 6) >> 1 = 1), the others only walked. The PLL is
     * CORE by its register: 1100000 kHz, the coefficients as above */
    nv50_bios_init_setup(&init, &b, &c, S_IORESTR, NV_TRUE);
    CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
    CHECK_EQ(fake_reg(0x009240), 0xe2); CHECK_EQ(fake_reg_writes(0x009240), 1);
    CHECK_EQ(fake_reg_writes(0x00402c), 2);
    CHECK_EQ(fake_reg(0x00402c), (61u << 8) | 6u);
    CHECK_EQ(fake_reg(0x009244), 0xe4);
    /* ZM_MASK_ADD (init_zm_mask_add): (0x1234fff0 & 0xffff0000) |
     * ((0x1234fff0 + 0x20) & 0x0000ffff) = 0x12340010, one write */
    CHECK_EQ(fake_reg(0x009248), 0x12340010u); CHECK_EQ(fake_reg_writes(0x009248), 2);
    CHECK(nv50_bios_opcode_ported(0x97));
    /* not executing: reads give 0, nothing is written, the walk ends at the same DONE */
    nv50_bios_init_setup(&init, &b, &c, S_IORESTR, NV_FALSE);
    CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
    CHECK_EQ(fake_reg_writes(0x009240), 1); CHECK_EQ(fake_reg_writes(0x00402c), 2); CHECK_EQ(fake_reg_writes(0x009244), 1);
    CHECK_EQ(fake_reg_writes(0x009248), 2);

    /* the external-device table (bios/extdev.c) */
    {
        struct nv50_bios_extdev x;
        CHECK_EQ(nv50_bios_extdev_parse(&b, 0, &x), 0);
        CHECK_EQ(x.type, NV50_EXTDEV_ADT7473); CHECK_EQ(x.addr, 0x5c); CHECK_EQ(x.bus, 0);
        CHECK_EQ(nv50_bios_extdev_parse(&b, 1, &x), 0);
        CHECK_EQ(x.type, 0x41); CHECK_EQ(x.addr, 0xe0);
        CHECK_EQ(nv50_bios_extdev_parse(&b, 3, &x), 0); CHECK_EQ(x.type, NV50_EXTDEV_NONE);
        CHECK_EQ(nv50_bios_extdev_parse(&b, 4, &x), -1);
        CHECK_EQ(nv50_bios_extdev_find(&b, NV50_EXTDEV_ADT7473, &x), 0); CHECK_EQ(x.addr >> 1, 0x2e);
        CHECK_EQ(nv50_bios_extdev_find(&b, 0x02, &x), -1);      /* no LM89 */
    }

    /* an opcode nouveau implements and we do not: traced, refused, script stopped */
    nops = 0;
    nv50_bios_init_setup(&init, &b, &c, S_REFUSED, NV_TRUE);
    init.on_op = on_op;
    CHECK_EQ(nv50_bios_exec(&init), NV50_ERR_UNSUPP);
    CHECK_EQ(init.error, NV50_ERR_UNSUPP);
    CHECK_EQ(fake_reg(0x009238), 1);                    /* the ZM_REG before it ran */
    CHECK_EQ(fake_reg(0x00923c), 0);                    /* nothing after it */
    CHECK_EQ(nops, 2);
    CHECK(!strcmp(ops[1].name, "ANDN_REG"));
    CHECK(nv50_bios_opcode_ported(0x7a)); CHECK(!nv50_bios_opcode_ported(0x47)); CHECK(!nv50_bios_opcode_ported(0x00));
    CHECK(!strcmp(nv50_bios_opcode_name(0x5b), "SUB_DIRECT")); CHECK(nv50_bios_opcode_name(0x01) == NULL);

    /* nvbios_post: scripts 0, 1 and the unknown one; the display script via devinit */
    build_rom();
    CHECK(nv50_core_open(&c) == NV50_OK);
    CHECK_EQ(nv50_bios_post_scripts(&b, &c, NV_FALSE, NULL, NULL, &ops_n, &writes), NV50_OK);
    CHECK_EQ(writes, 0);
    CHECK_EQ(ops_n, 35 + 9 + 2);                        /* scripts 0 and 1 (dry: SUB not followed), the unknown one */
    CHECK_EQ(fake_reg(0x009234), 0);
    CHECK_EQ(nv50_devinit_post(&c, &b, NV_FALSE, &posted, NULL, NULL), NV50_OK);
    CHECK(posted);                                      /* CR00 and CR1A read 0 on the fake */
    CHECK_EQ(fake_reg(0x009234), 0x0ddb0ddb);           /* the unknown script ran */
    CHECK_EQ(fake_reg(0x061c040), 0x1f000000);          /* TMDS display script, OR 0 */
    CHECK_EQ(fake_reg(0x061c044), 0x1e000000);
    CHECK_EQ(fake_reg(0x061c840), 0);                   /* not OR 1 */
    /* already POSTed: CR00 nonzero -> the dry run only; CR3F unlock still written */
    CHECK(nv50_core_open(&c) == NV50_OK);
    fake_set_reg(0x6013d4, 0x00005f00);                 /* CR data byte reads 0x5f whatever the index */
    CHECK(!nv50_devinit_needs_post(&c));
    CHECK_EQ(nv50_devinit_post(&c, &b, NV_FALSE, &posted, NULL, NULL), NV50_OK);
    CHECK(!posted);
    CHECK_EQ(fake_reg(0x009234), 0);
    CHECK_EQ(fake_reg(0x061c040), 0);
    /* needs_post twice (ours and devinit's): 2 x (CR00, CR1A index writes); then CR1F read, CR3F index + data */
    CHECK_EQ(fake_reg_writes(0x6013d4), 7);
    CHECK_EQ(nv50_devinit_post(&c, &b, NV_TRUE, &posted, NULL, NULL), NV50_OK);
    CHECK(posted);
    CHECK_EQ(fake_reg(0x009234), 0x0ddb0ddb);
}

/* ---------------------------------------------------------------- the write window and the hotplug pins */

/* bios.h's write window (nv50tool post --regs): only writes inside it run,
 * in sub-scripts too, and the PLL, GPIO and I2C paths obey it; and the
 * hotplug pin's line (engine/disp/conn.c) and level (gpio/nv50.c) on the
 * fake card */
static void test_window_hpd(void)
{
    struct nv50_core c;
    struct nv50_bios b;
    struct nv50_bios_init init;
    struct nv50_conn_entry conn;
    struct nv50_dcb_gpio g;
    u8 ver, len;

    build_rom();
    fake_log_quiet(!verbose);
    CHECK_EQ(nv50_bios_parse(&b, rom, sizeof rom, 0x92), NV50_OK);
    memset(&c, 0, sizeof c);
    fake_configure(NULL);

    /* script 0 with the window 0x9200-0x920c: MACRO, COPY_ZM_REG,
     * COPY_NV_REG and INIT_XLAT run (their values as without a window, the
     * reads unaffected), nothing else does */
    CHECK(nv50_core_open(&c) == NV50_OK);
    nv50_bios_init_setup(&init, &b, &c, S_MAIN0, NV_TRUE);
    CHECK_EQ(init.wr_hi, 0);                            /* no window by default */
    init.wr_lo = 0x9200;
    init.wr_hi = 0x920c;
    CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
    CHECK_EQ(fake_reg(0x009200), 0x144); CHECK_EQ(fake_reg(0x009204), 0x144);
    CHECK_EQ(fake_reg(0x009208), 0x15); CHECK_EQ(fake_reg(0x00920c), 0xd0);
    CHECK_EQ(init.writes, 4);
    CHECK_EQ(fake_reg_writes(0x000200), 0);             /* ZM_REG */
    CHECK_EQ(fake_reg_writes(0x009400), 0);             /* the REPEAT body */
    CHECK_EQ(fake_reg_writes(0x009404), 0);
    CHECK_EQ(fake_reg_writes(0x009230), 0);             /* the SUB_DIRECT body: the window holds in sub-scripts */
    CHECK_EQ(fake_reg_writes(0x009210), 0);             /* RAM_RESTRICT_ZM_REG_GROUP */
    CHECK_EQ(fake_reg_writes(0x009220), 0);             /* ZM_REG_SEQUENCE */
    CHECK_EQ(vga_dword() & 0xff00, 0);                  /* no CR data byte written (a CR read still selects its index) */
    CHECK_EQ(fake_reg_writes(0x00e104), 0);             /* the GPIO reset */
    CHECK_EQ(fake_reg_writes(0x00e100), 0);
    CHECK(init.skipped >= 15);

    /* script 1 with a PDISPLAY window: the IO 0x3c3 sequence's VPLL words
     * run, its PMC_ENABLE and 0xe18c writes and the port write do not, and
     * the PLLs of the SUB (0x4008, 0x4028) are not programmed */
    CHECK(nv50_core_open(&c) == NV50_OK);
    nv50_bios_init_setup(&init, &b, &c, S_MAIN1, NV_TRUE);
    init.wr_lo = 0x610000;
    init.wr_hi = 0x61ffff;
    CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
    CHECK_EQ(fake_reg(0x614100), 0x10000018); CHECK_EQ(fake_reg(0x614900), 0x10000018);
    CHECK_EQ(fake_reg_writes(0x000200), 0);
    CHECK_EQ(fake_reg_writes(0x00e18c), 0);
    CHECK_EQ(fake_reg(0x6013c0) & 0xff000000, 0);       /* I[0x3c3] not written */
    CHECK_EQ(fake_reg_writes(0x00402c), 0);
    /* a window over the core PLL: CORE programmed as without one, the IO sequence skipped */
    CHECK(nv50_core_open(&c) == NV50_OK);
    nv50_bios_init_setup(&init, &b, &c, S_MAIN1, NV_TRUE);
    init.wr_lo = 0x4000;
    init.wr_hi = 0x4fff;
    CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
    CHECK_EQ(fake_reg(0x00402c), (61u << 8) | 6u);
    CHECK_EQ(fake_reg_writes(0x614100), 0);
    /* an I2C write outside the window: no bus traffic */
    CHECK(nv50_core_open(&c) == NV50_OK);
    nv50_bios_init_setup(&init, &b, &c, S_I2C, NV_TRUE);
    init.wr_lo = 0x610000;
    init.wr_hi = 0x61ffff;
    CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
    CHECK_EQ(fake_reg_writes(0x00e180), 0);
    CHECK_EQ(init.skipped, 1);

    /* the connector's hotplug function: the lowest hpd bit picks from
     * nouveau's { 0x07, 0x08, 0x51, 0x52, 0x5e, 0x5f, 0x60 } */
    CHECK_EQ(nv50_conn_hpd_func(0x00), NV50_DCB_GPIO_UNUSED);
    CHECK_EQ(nv50_conn_hpd_func(0x01), 0x07);
    CHECK_EQ(nv50_conn_hpd_func(0x02), 0x08);
    CHECK_EQ(nv50_conn_hpd_func(0x06), 0x08);
    CHECK_EQ(nv50_conn_hpd_func(0x08), 0x52);
    CHECK_EQ(nv50_conn_hpd_func(0x40), 0x60);
    CHECK_EQ(nv50_conn_hpd_func(0x80), NV50_DCB_GPIO_UNUSED);   /* a bit nouveau does not know */
    CHECK(nv50_conn_parse(&b, 0, &ver, &len, &conn));
    CHECK_EQ(conn.hpd, 0x01);
    CHECK_EQ(nv50_conn_hpd_func(conn.hpd), 0x07);
    CHECK(nv50_dcb_gpio_match(&b, nv50_conn_hpd_func(conn.hpd), 0xff, &ver, &len, &g));
    CHECK_EQ(g.line, 0);

    /* nv50_gpio_sense: bit 2 of the line's nibble in 0xe104, 0xe108, 0xe280, 0xe284 */
    CHECK(nv50_core_open(&c) == NV50_OK);
    fake_set_reg(0x00e104, 0x00000004);                 /* line 0 */
    fake_set_reg(0x00e108, 0x40000000);                 /* line 15 */
    fake_set_reg(0x00e280, 0x00000040);                 /* line 17 */
    fake_set_reg(0x00e284, 0x00000003);                 /* line 24: the drive bits only */
    CHECK_EQ(nv50_gpio_sense(&c, 0), 1);
    CHECK_EQ(nv50_gpio_sense(&c, 1), 0);
    CHECK_EQ(nv50_gpio_sense(&c, 15), 1);
    CHECK_EQ(nv50_gpio_sense(&c, 8), 0);
    CHECK_EQ(nv50_gpio_sense(&c, 17), 1);
    CHECK_EQ(nv50_gpio_sense(&c, 24), 0);
    CHECK_EQ(nv50_gpio_sense(&c, 32), -1);
    /* nv50_gpio_get: the sense against log1 & 1 (this entry's log1 is 0:
     * active low), -1 without an entry */
    CHECK(nv50_dcb_gpio_match(&b, 0x07, 0xff, &ver, &len, &g));
    CHECK_EQ(nv50_gpio_get(&c, &b, 0x07, 0xff), 1 == (g.log1 & 1));
    fake_set_reg(0x00e104, 0x00000000);
    CHECK_EQ(nv50_gpio_get(&c, &b, 0x07, 0xff), 0 == (g.log1 & 1));
    CHECK_EQ(nv50_gpio_get(&c, &b, 0x51, 0xff), -1);
    CHECK_EQ(nv50_gpio_get(&c, &b, 0xff, 0xff), -1);
}

/* ---------------------------------------------------------------- the DCB fixup by subsystem */

/* nouveau_bios.c apply_dcb_encoder_quirks for the XFX GeForce GTS 250 with
 * subsystem 1682:2605 (bios.h nv50_bios_set_board): the synthetic ROM's
 * DCB with that board's entries (VBIOS 62.92.79.00.06, nv50tool bios-info,
 * 2026-12-14), on the fake card with its IDs in configuration space. */
static void check_outp(const struct nv50_bios *b, u8 idx, u32 type, u32 or_, u32 conn, u32 i2c, u32 bus, u32 link)
{
    struct nv50_dcb_output o;
    u8 ver, len;
    CHECK(nv50_dcb_outp_parse(b, idx, &ver, &len, &o));
    CHECK_EQ(o.type, type); CHECK_EQ(o.or_, or_); CHECK_EQ(o.connector, conn); CHECK_EQ(o.i2c_index, i2c);
    CHECK_EQ(o.bus, bus); CHECK_EQ(o.link, link); CHECK_EQ(o.heads, type == NV50_DCB_OUTPUT_EOL ? 0 : 3);
}

static void test_dcb_fixup(void)
{
    /* the ROM's entries (conn, conf): 0 ANALOG DAC1 connector 0 I2C 0,
     * 1 TMDS SOR0 connector 0 I2C 1, 2 ANALOG DAC2 connector 1 I2C 1,
     * 3 TMDS SOR1 connector 1 I2C 2, 4 an unused one, 5 unused */
    static const u32 xfx[6][2] = {
        { 0x02000300u, 0x00000028u }, { 0x01010312u, 0x00020030u }, { 0x04021310u, 0x00000028u },
        { 0x02021322u, 0x00020010u }, { 0x010223ffu, 0x00c0c080u }, { 0x0000000fu, 0x00000000u },
    };
    static u8 buf[sizeof rom];
    struct nv50_core c;
    struct nv50_bios b;
    u32 i, k;

    build_rom();
    put8(0x1002, 6);
    for (i = 0; i < 6; i++) { put32(0x1027 + i * 8, xfx[i][0]); put32(0x1027 + i * 8 + 4, xfx[i][1]); }
    fake_log_quiet(!verbose);

    /* the ROM's table: no board, or another board, sees it as it is */
    CHECK_EQ(nv50_bios_parse(&b, rom, sizeof rom, 0x92), NV50_OK);
    CHECK(nv50_dcb_fixup(&b) == NULL);
    for (k = 0; k < 3; k++) {
        static const u32 board[3][2] = { { 0, 0 }, { 0x061510deu, 0x26061682u }, { 0x061110deu, 0x26051682u } };
        CHECK(nv50_bios_set_board(&b, board[k][0], board[k][1]) == NULL);
        check_outp(&b, 0, NV50_DCB_OUTPUT_ANALOG, 2, 0, 0, 0, 0);
        check_outp(&b, 1, NV50_DCB_OUTPUT_TMDS, 1, 0, 1, 1, 3);
        check_outp(&b, 2, NV50_DCB_OUTPUT_ANALOG, 4, 1, 1, 2, 0);
        check_outp(&b, 3, NV50_DCB_OUTPUT_TMDS, 2, 1, 2, 2, 1);
        check_outp(&b, 4, NV50_DCB_OUTPUT_UNUSED, 1, 2, 15, 2, 0);
    }

    /* the board's IDs in configuration space: the core reads them at the
     * open and nv50_bios_load_prom hands them to the table. nouveau's
     * entries decoded (parse_dcb20_entry's fields): 0 02002300/28 ANALOG
     * DAC1 heads 3 connector 2 I2C 0 bus 0; 1 01010312/00020030 TMDS SOR0
     * connector 0 I2C 1 bus 1 link 3; 2 04020310/28 ANALOG DAC2 connector 0
     * I2C 1 bus 2; 3 02021322/00020010 TMDS SOR1 connector 1 I2C 2 bus 2
     * link 1; from 4 on 0000000e, the end of the table */
    memset(&c, 0, sizeof c);
    fake_configure(NULL);
    fake_set_pci(0x00, 0x061510deu);
    fake_set_pci(0x2c, 0x26051682u);
    CHECK(nv50_core_open(&c) == NV50_OK);
    CHECK_EQ(c.pci_id, 0x061510deu); CHECK_EQ(c.subsys, 0x26051682u);
    for (i = 0; i < sizeof rom; i += 4)
        fake_set_reg(NV_PROM + i, (u32)rom[i] | (u32)rom[i + 1] << 8 | (u32)rom[i + 2] << 16 | (u32)rom[i + 3] << 24);
    fake_log_clear();
    CHECK_EQ(nv50_bios_load_prom(&c, &b, buf, sizeof buf), NV50_OK);
    CHECK_EQ(fake_log_count("XFX GeForce GTS 250 (subsystem 1682:2605)"), 1);
    CHECK_EQ(fake_log_count("apply_dcb_encoder_quirks"), 1);
    CHECK(nv50_dcb_fixup(&b) != NULL);
    check_outp(&b, 0, NV50_DCB_OUTPUT_ANALOG, 2, 2, 0, 0, 0);
    check_outp(&b, 1, NV50_DCB_OUTPUT_TMDS, 1, 0, 1, 1, 3);
    check_outp(&b, 2, NV50_DCB_OUTPUT_ANALOG, 4, 0, 1, 2, 0);
    check_outp(&b, 3, NV50_DCB_OUTPUT_TMDS, 2, 1, 2, 2, 1);
    check_outp(&b, 4, NV50_DCB_OUTPUT_EOL, 0, 0, 0, 0, 0);
    check_outp(&b, 5, NV50_DCB_OUTPUT_EOL, 0, 0, 0, 0, 0);
    {
        /* the hashes the display scripts are matched by do not move */
        struct nv50_dcb_output o;
        u8 ver, len;
        CHECK(nv50_dcb_outp_parse(&b, 0, &ver, &len, &o)); CHECK_EQ(o.hasht, 0x0000); CHECK_EQ(o.hashm, 0x0302);
        CHECK(nv50_dcb_outp_parse(&b, 2, &ver, &len, &o)); CHECK_EQ(o.hasht, 0x0000); CHECK_EQ(o.hashm, 0x0304);
        CHECK(nv50_dcb_outp_parse(&b, 3, &ver, &len, &o)); CHECK_EQ(o.hasht, 0x0002); CHECK_EQ(o.hashm, 0x0342);
        CHECK(!nv50_dcb_outp_parse(&b, 6, &ver, &len, &o));     /* past the table's count */
    }
    nv50_core_close(&c);

    /* the same ROM without the subsystem in configuration space: unchanged */
    fake_configure(NULL);
    fake_set_pci(0x00, 0x061510deu);
    CHECK(nv50_core_open(&c) == NV50_OK);
    for (i = 0; i < sizeof rom; i += 4)
        fake_set_reg(NV_PROM + i, (u32)rom[i] | (u32)rom[i + 1] << 8 | (u32)rom[i + 2] << 16 | (u32)rom[i + 3] << 24);
    fake_log_clear();
    CHECK_EQ(nv50_bios_load_prom(&c, &b, buf, sizeof buf), NV50_OK);
    CHECK_EQ(fake_log_count("apply_dcb_encoder_quirks"), 0);
    check_outp(&b, 0, NV50_DCB_OUTPUT_ANALOG, 2, 0, 0, 0, 0);
    check_outp(&b, 2, NV50_DCB_OUTPUT_ANALOG, 4, 1, 1, 2, 0);
    check_outp(&b, 4, NV50_DCB_OUTPUT_UNUSED, 1, 2, 15, 2, 0);
    nv50_core_close(&c);
}

/* ---------------------------------------------------------------- the script budget (G5) */

#define S_SELF      0x3800      /* SUB_DIRECT to itself */
#define S_LOOP      0x3840      /* three nested REPEAT 0xff around a ZM_REG */

/* docs/history/plans/display-recovery-plan.md G5: a script that calls itself
 * stops at the nesting limit, one that repeats for ever at the opcode
 * budget; both with NV50_ERR_HW, loudly, every level returning at once */
static void test_budget(void)
{
    struct nv50_bios b;
    struct nv50_bios_init init;
    struct nv50_core c;
    u32 i;

    build_rom();
    sp = S_SELF;
    b8(0x5b); b16(S_SELF);                              /* SUB_DIRECT S_SELF */
    b8(0x71);                                           /* DONE (never reached) */
    sp = S_LOOP;
    for (i = 0; i < 3; i++) { b8(0x33); b8(0xff); }     /* REPEAT 0xff, three deep */
    b8(0x7a); b32(0x009240); b32(0x00000001);           /* ZM_REG R[0x9240] = 1 */
    for (i = 0; i < 3; i++) b8(0x36);                   /* END_REPEAT */
    b8(0x71);
    CHECK_EQ(nv50_bios_parse(&b, rom, sizeof rom, 0x92), NV50_OK);
    memset(&c, 0, sizeof c);
    fake_configure(NULL);
    fake_log_quiet(!verbose);
    CHECK(nv50_core_open(&c) == NV50_OK);

    nv50_bios_init_setup(&init, &b, &c, S_SELF, NV_TRUE);
    fake_log_clear();
    CHECK_EQ(nv50_bios_exec(&init), NV50_ERR_HW);
    CHECK_EQ(init.error, NV50_ERR_HW);
    CHECK_EQ(init.nested, 0);
    CHECK_EQ(init.ops, NV50_BIOS_NEST_MAX);             /* one SUB_DIRECT per level */
    CHECK_EQ(fake_log_count("nested 16 deep"), 1);
    CHECK(fake_log_count("error parsing sub-table") <= NV50_BIOS_NEST_MAX);

    nv50_bios_init_setup(&init, &b, &c, S_LOOP, NV_TRUE);
    fake_log_clear();
    CHECK_EQ(nv50_bios_exec(&init), NV50_ERR_HW);
    CHECK_EQ(init.error, NV50_ERR_HW);
    CHECK_EQ(init.nested, 0);
    CHECK_EQ(init.ops, NV50_BIOS_OPS_MAX);
    CHECK_EQ(fake_log_count("the budget is spent"), 1);
    CHECK_EQ(fake_reg(0x009240), 1);                    /* it ran, then stopped */
    CHECK(init.writes < NV50_BIOS_OPS_MAX);

    /* a script of normal size from the same ROM: untouched */
    nv50_bios_init_setup(&init, &b, &c, S_MAIN0, NV_TRUE);
    CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
    CHECK_EQ(init.error, 0);
    nv50_core_close(&c);
}

/* M7: the largest run of each card ROM there is (init table scripts and
 * the unknown script, executed on the fake card) against the budget */
static void test_rom_budget(const char *path)
{
    static u8 img[0x10000];
    struct nv50_bios b;
    struct nv50_bios_init init;
    struct nv50_core c;
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(img, 1, sizeof img, f) : 0;
    u32 off, max = 0, at = 0;
    int s;

    if (f) fclose(f);
    if (n < 0x1000 || nv50_bios_parse(&b, img, (u32)n, 0x92) != NV50_OK) return;
    memset(&c, 0, sizeof c);
    fake_configure(NULL);
    fake_log_quiet(!verbose);
    CHECK(nv50_core_open(&c) == NV50_OK);
    for (s = 0; s <= 16; s++) {
        off = s < 16 ? nv50_bios_script(&b, s) : nv50_bios_unknown_script(&b);
        if (!off) { if (s < 16) s = 15; continue; }
        nv50_bios_init_setup(&init, &b, &c, off, NV_TRUE);
        CHECK_EQ(nv50_bios_exec(&init), NV50_OK);
        if (init.ops > max) { max = init.ops; at = off; }
    }
    printf("test_bios: VBIOS 62.92.%02x.%02x.%02x: the largest script run is %u opcodes (0x%04x); budget %u\n",
           b.ver_minor, b.ver_micro, b.ver_patch, max, at, NV50_BIOS_OPS_MAX);
    CHECK(max < NV50_BIOS_OPS_MAX);
    nv50_core_close(&c);
}

/* ---------------------------------------------------------------- a ROM against its nvbios listing */

/* An nvbios listing (tools/gen/nvbios_fixture.py) is an independent
 * decoder's view of a ROM: for the synthetic ROM it is committed
 * (core/tests/bios/synthetic-scripts.txt, make gen-bios); for a card's
 * ROM, which is NVIDIA's and stays out of the repository, it is made
 * here from the ROM when nvbios is built (ref/envytools, or $NVBIOS). */
#define SYNTH_LISTING "core/tests/bios/synthetic-scripts.txt"

struct section { char kind[8]; int index; u32 start; u32 first, count; };
static struct section secs[256];
static struct op fix[8192];
static u32 nsecs, nfix, table_count;

static int load_listing(FILE *f)
{
    char line[512];
    nsecs = nfix = table_count = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned a, b2;
        char name[32];
        if (line[0] == '#' || line[0] == '\n') continue;
        if (sscanf(line, "table %x %u", &a, &b2) == 2) { table_count = b2; continue; }
        if (sscanf(line, "script %u %x", &a, &b2) == 2) {
            if (nsecs == NV_ARRAY_SIZE(secs)) break;
            strcpy(secs[nsecs].kind, "script"); secs[nsecs].index = (int)a; secs[nsecs].start = b2;
            secs[nsecs].first = nfix; secs[nsecs].count = 0; nsecs++; continue;
        }
        if (sscanf(line, "sub %x", &a) == 1 || sscanf(line, "unknown %x", &a) == 1 || sscanf(line, "display %x", &a) == 1) {
            if (nsecs == NV_ARRAY_SIZE(secs)) break;
            sscanf(line, "%7s", secs[nsecs].kind); secs[nsecs].index = -1; secs[nsecs].start = a;
            secs[nsecs].first = nfix; secs[nsecs].count = 0; nsecs++; continue;
        }
        if (sscanf(line, "%x %31s", &a, name) == 2 && nsecs && nfix < NV_ARRAY_SIZE(fix)) {
            fix[nfix].offset = a; strcpy(fix[nfix].name, name); nfix++; secs[nsecs - 1].count++;
        }
    }
    return nsecs ? 0 : -1;
}

/* a card ROM's listing, made now: nvbios -p scripts ROM | nvbios_fixture.py */
static int load_rom_listing(const char *rom_path)
{
    static char cmd[1024];
    const char *nvbios = getenv("NVBIOS");
    FILE *p, *f;
    int r;
    if (!nvbios) nvbios = "ref/envytools/build/nvbios/nvbios";
    if ((f = fopen(nvbios, "rb")) == NULL) {
        printf("test_bios: SKIP the nvbios comparison: %s not built (tools/gen/fetch-refs.sh, or NVBIOS)\n", nvbios);
        return -1;
    }
    fclose(f);
    if (strchr(rom_path, '\'') || strchr(nvbios, '\'')) { printf("test_bios: SKIP the nvbios comparison: a quote in the path\n"); return -1; }
    snprintf(cmd, sizeof cmd, "'%s' -p scripts '%s' 2>/dev/null | python3 -I tools/gen/nvbios_fixture.py", nvbios, rom_path);
    if ((p = popen(cmd, "r")) == NULL) { fails++; fprintf(stderr, "FAIL: cannot run %s\n", cmd); return -1; }
    r = load_listing(p);
    if (pclose(p) != 0 || r) { fails++; fprintf(stderr, "FAIL: no listing from %s\n", cmd); return -1; }
    return 0;
}

static nv_bool in_listing(const struct op *o)
{
    u32 i;
    for (i = 0; i < nfix; i++)
        if (fix[i].offset == o->offset && !strcmp(fix[i].name, o->name)) return NV_TRUE;
    return NV_FALSE;
}

/* the dry run from `start` visits exactly the section's instructions, in order */
static void check_section(const struct nv50_bios *b, const struct section *s)
{
    static struct op visits[2048];
    struct nv50_bios_init init;
    u32 n, i, bad = 0;
    nops = 0;
    nv50_bios_init_setup(&init, b, NULL, s->start, NV_FALSE);
    init.on_op = on_op;
    if (nv50_bios_exec(&init) != NV50_OK) { fails++; fprintf(stderr, "FAIL: %s %04x: refused opcode\n", s->kind, s->start); return; }
    n = first_visits(visits, NV_ARRAY_SIZE(visits));
    if (n != s->count) { bad++; fprintf(stderr, "FAIL: %s %04x: %u instructions visited, nvbios lists %u\n", s->kind, s->start, n, s->count); }
    for (i = 0; i < n && i < s->count; i++) {
        const struct op *f = &fix[s->first + i];
        if (visits[i].offset != f->offset || strcmp(visits[i].name, f->name)) {
            bad++;
            fprintf(stderr, "FAIL: %s %04x: #%u ours %04x %s, nvbios %04x %s\n", s->kind, s->start, i,
                    visits[i].offset, visits[i].name, f->offset, f->name);
            break;
        }
    }
    if (bad) fails++;
}

/* against the loaded listing: 1. every listed section, dry run from its
 * start; 2. the POST dry run (nvbios_post) = scripts 0..table_count-1 then
 * the unknown script, in order */
static void check_listing(const struct nv50_bios *b, const char *what)
{
    static struct op visits[4096];
    u32 i, nv, expect, ops_n, writes;

    for (i = 0; i < nsecs; i++) check_section(b, &secs[i]);

    nops = 0;
    CHECK_EQ(nv50_bios_post_scripts(b, NULL, NV_FALSE, on_op, NULL, &ops_n, &writes), NV50_OK);
    CHECK_EQ(writes, 0);
    nv = first_visits(visits, NV_ARRAY_SIZE(visits));
    expect = 0;
    for (i = 0; i < nsecs; i++) {
        u32 j;
        if (!(!strcmp(secs[i].kind, "script") && secs[i].index >= 0 && (u32)secs[i].index < table_count) &&
            strcmp(secs[i].kind, "unknown"))
            continue;
        for (j = 0; j < secs[i].count && expect + j < nv; j++) {
            const struct op *fo = &fix[secs[i].first + j];
            if (visits[expect + j].offset != fo->offset || strcmp(visits[expect + j].name, fo->name)) {
                fails++;
                fprintf(stderr, "FAIL: POST dry run: %s %d #%u ours %04x %s, nvbios %04x %s\n", secs[i].kind, secs[i].index, j,
                        visits[expect + j].offset, visits[expect + j].name, fo->offset, fo->name);
                break;
            }
        }
        expect += secs[i].count;
    }
    CHECK_EQ(nv, expect);
    printf("test_bios: %s: %u sections, POST dry run: %u opcodes, %u distinct instructions, as nvbios lists them\n",
           what, nsecs, ops_n, nv);
}

/* after an executed POST (ops[] holds its trace): every instruction it
 * reached is a listed one; returns how many it reached */
static u32 check_executed_listed(void)
{
    static struct op visits[4096];
    u32 i, nv = first_visits(visits, NV_ARRAY_SIZE(visits)), covered = 0;
    for (i = 0; i < nv; i++) {
        if (!in_listing(&visits[i])) { fails++; fprintf(stderr, "FAIL: executed %04x %s is not in the nvbios listing\n", visits[i].offset, visits[i].name); }
        else covered++;
    }
    return covered;
}

/* the synthetic ROM against its committed nvbios listing */
static void test_synthetic_listing(void)
{
    struct nv50_core c;
    struct nv50_bios b;
    nv_bool posted = NV_FALSE;
    FILE *f = fopen(SYNTH_LISTING, "r");
    u32 covered;
    int r;

    if (!f) { fails++; fprintf(stderr, "FAIL: %s missing (make gen-bios)\n", SYNTH_LISTING); return; }
    r = load_listing(f);
    fclose(f);
    if (r) { fails++; fprintf(stderr, "FAIL: %s: no sections\n", SYNTH_LISTING); return; }
    build_rom();
    CHECK_EQ(nv50_bios_parse(&b, rom, sizeof rom, 0x92), NV50_OK);
    CHECK_EQ(table_count, 2);
    check_listing(&b, "synthetic ROM");

    memset(&c, 0, sizeof c);
    fake_configure(NULL);
    fake_log_quiet(!verbose);
    CHECK(nv50_core_open(&c) == NV50_OK);
    nops = 0;
    CHECK_EQ(nv50_devinit_post(&c, &b, NV_FALSE, &posted, on_op, NULL), NV50_OK);
    CHECK(posted);
    covered = check_executed_listed();
    printf("test_bios: synthetic ROM: POST executed on the fake card: %u opcodes, %u of %u listed instructions reached\n",
           nops, covered, nfix);
    nv50_core_close(&c);
}

/* ---------------------------------------------------------------- the card's ROM */

static void test_real_rom(const char *path)
{
    static u8 img[0x10000];
    struct nv50_core c;
    struct nv50_bios b;
    struct nv50_dcb_output outp;
    struct nv50_bios_outp oinfo;
    struct nv50_pll_limits pll;
    struct nv50_dcb_i2c i2c;
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(img, 1, sizeof img, f) : 0;
    u8 ver, hdr, cnt, len;
    u32 covered;
    nv_bool posted = NV_FALSE, listed;
    int N1, M1, N2, M2, P;

    if (f) fclose(f);
    if (n < 0x1000) { printf("test_bios: SKIP the card's ROM: %s not readable\n", path); return; }

    CHECK_EQ(nv50_bios_parse(&b, img, (u32)n, 0x92), NV50_OK);
    if (b.ver_minor != 0x89 || b.ver_patch != 0x07) {   /* the checks are card A's */
        printf("test_bios: SKIP the card's ROM: %s is VBIOS 62.92.%02x.%02x.%02x; the checks describe card A's "
               "62.92.89.00.07 (NV50_TEST_ROM or $VM_DIR/vbios-62.92.89.00.07.rom)\n", path, b.ver_minor,
               b.ver_micro, b.ver_patch);
        return;
    }
    CHECK_EQ(b.size, 0xee00);                           /* nvbios: size 0xee00 */
    CHECK_EQ(b.ver_major, 0x62); CHECK_EQ(b.ver_chip, 0x92); CHECK_EQ(b.ver_minor, 0x89);
    CHECK_EQ(b.ver_micro, 0x00); CHECK_EQ(b.ver_patch, 0x07);
    /* DCB (docs/history/hardware-2026-12-13.md 2026-11-01): 0 ANALOG OR1 I2C0 conn0; 1 TMDS SOR0 I2C0; 2 ANALOG OR2 I2C1; 3 TMDS SOR1 I2C1 */
    CHECK(nv50_dcb_outp_parse(&b, 0, &ver, &len, &outp)); CHECK_EQ(ver, 0x40);
    CHECK_EQ(outp.type, 0); CHECK_EQ(outp.or_, 2); CHECK_EQ(outp.i2c_index, 0); CHECK_EQ(outp.connector, 0);   /* or is a mask: DAC1 */
    CHECK(nv50_dcb_outp_parse(&b, 1, &ver, &len, &outp));
    CHECK_EQ(outp.type, 2); CHECK_EQ(outp.or_, 1); CHECK_EQ(outp.link, 3); CHECK_EQ(outp.hashm, 0x3c1);   /* SOR0 */
    CHECK(nv50_bios_outp_match(&b, outp.hasht, outp.hashm, &ver, &hdr, &cnt, &len, &oinfo));
    CHECK_EQ(oinfo.script[0], 0xb822); CHECK_EQ(oinfo.script[1], 0xb826); CHECK_EQ(oinfo.script[2], 0xb827);
    CHECK(nv50_dcb_outp_parse(&b, 2, &ver, &len, &outp)); CHECK_EQ(outp.or_, 4); CHECK_EQ(outp.i2c_index, 1);   /* DAC2 */
    CHECK(nv50_dcb_outp_parse(&b, 3, &ver, &len, &outp)); CHECK_EQ(outp.type, 2); CHECK_EQ(outp.or_, 2);        /* SOR1 */
    CHECK(nv50_bios_outp_match(&b, outp.hasht, outp.hashm, &ver, &hdr, &cnt, &len, &oinfo));
    CHECK_EQ(oinfo.script[0], 0xb822);
    CHECK(nv50_dcb_outp_parse(&b, 4, &ver, &len, &outp)); CHECK_EQ(outp.type, 0xf);   /* unused slot before EOL */
    CHECK(nv50_dcb_outp_parse(&b, 5, &ver, &len, &outp)); CHECK_EQ(outp.type, 0xe);   /* EOL */
    /* the DAC subtable matches with empty scripts */
    CHECK(nv50_dcb_outp_parse(&b, 0, &ver, &len, &outp));
    CHECK(nv50_bios_outp_match(&b, outp.hasht, outp.hashm, &ver, &hdr, &cnt, &len, &oinfo));
    CHECK_EQ(oinfo.script[0], 0);
    /* I2C ports: PNVIO loc 0, 1, 3; defaults PRI 2 */
    CHECK_EQ(nv50_dcb_i2c_parse(&b, 0, &i2c), 0); CHECK_EQ(i2c.type, 5); CHECK_EQ(i2c.drive, 0);
    CHECK_EQ(nv50_dcb_i2c_parse(&b, 1, &i2c), 0); CHECK_EQ(i2c.drive, 1);
    CHECK_EQ(nv50_dcb_i2c_parse(&b, 2, &i2c), 0); CHECK_EQ(i2c.drive, 3);
    CHECK_EQ(nv50_bios_ramcfg_count(&b), 8);            /* RAM_RESTRICT groups of 8 in the listing */
    /* VPLL0 limits and nouveau's coefficients for 65000 kHz */
    CHECK_EQ(nv50_bios_pll_parse(&b, NV50_PLL_VPLL0, &pll), NV50_OK);
    CHECK_EQ(pll.reg, 0x614100); CHECK_EQ(pll.refclk, 27000);
    CHECK_EQ(pll.vco1.min_freq, 250000); CHECK_EQ(pll.vco2.max_freq, 1000000); CHECK_EQ(pll.max_p, 6);
    CHECK_EQ(nv50_pll_calc(&b, &pll, 65000, &N1, &M1, &N2, &M2, &P), 65025);
    CHECK_EQ(N1, 34); CHECK_EQ(M1, 2); CHECK_EQ(N2, 17); CHECK_EQ(M2, 15); CHECK_EQ(P, 3);
    CHECK_EQ(nv50_bios_pll_parse(&b, 0x004008, &pll), NV50_OK); CHECK_EQ(pll.type, 4); CHECK_EQ(pll.bias_p, 3);

    /* the dry runs against nvbios's listing of this ROM */
    listed = load_rom_listing(path) == 0;
    if (listed) check_listing(&b, "card A's ROM");

    /* the whole POST executed on the fake card: completes, visits only
     * listed instructions, and the writes nouveau makes unconditionally */
    memset(&c, 0, sizeof c);
    fake_configure(NULL);
    fake_log_quiet(1);
    CHECK(nv50_core_open(&c) == NV50_OK);
    nops = 0;
    CHECK_EQ(nv50_devinit_post(&c, &b, NV_FALSE, &posted, on_op, NULL), NV50_OK);
    CHECK(posted);
    if (listed) {
        covered = check_executed_listed();
        printf("test_bios: POST executed on the fake card: %u opcodes, %u of %u listed instructions reached\n", nops, covered, nfix);
    }
    CHECK_EQ(fake_reg(0x000200) & 1, 1);                /* script 0: ZM_REG R[0x200] = 0 -> 1, then 0xc0110111 */
    CHECK_EQ(fake_reg(0x000200), 0xc0110111);
    CHECK_EQ(fake_reg(0x009220), 0x00000009);           /* PTIMER numerator/denominator from script 0 */
    CHECK_EQ(fake_reg(0x009200), 0x00000144);
    CHECK_EQ(fake_reg(0x009210), 0x0000007d);
    CHECK_EQ(fake_reg(0x001538), 0x00010010);
    CHECK_EQ(fake_reg(0x0c800), 0x80000122); CHECK_EQ(fake_reg(0x0c804), 0x2);   /* script 0's last sequence */
    CHECK(fake_reg_writes(0x1009c0) >= 1);              /* the RAM_RESTRICT subroutine */
    CHECK_EQ(fake_reg(0x061c040), 0x1f000000);          /* display script 0xb842 on SOR 0 ... */
    CHECK_EQ(fake_reg(0x061c840), 0x1f000000);          /* ... and SOR 1 */
    CHECK_EQ(fake_reg(0x061c07c), 0x1f008000);
    CHECK_EQ(fake_reg(0x614100) & 0xf0000000, 0x10000000);   /* IO 0x3c3 sequence or a VPLL program */
    CHECK_EQ(fake_reg_writes(0x00e180), 0);             /* ZM_I2C_BYTE: no bus traffic at POST (nouveau) */
    CHECK(fake_lock_depth() == 0);
}

int main(void)
{
    const char *rom_path = getenv("NV50_TEST_ROM");
    static char dflt[512];

    verbose = getenv("NV50_TEST_VERBOSE") != NULL;
    if (verbose) os_log_set_level(OS_LOG_DBG);
    if (getenv("NV50_TEST_WRITE_ROM")) return write_rom(getenv("NV50_TEST_WRITE_ROM"));
    test_synthetic();
    test_window_hpd();
    test_dcb_fixup();
    test_budget();
    test_synthetic_listing();
    {
        static const char *roms[] = { "vbios-62.92.89.00.07.rom", "vbios-62.92.af.00.0b.rom",
                                      "vbios-62.92.12.00.04.rom" };   /* card A, card B, the 8800 GT */
        u32 i;
        if (rom_path) test_rom_budget(rom_path);
        for (i = 0; i < 3 && !rom_path; i++) test_rom_budget(test_vm_file(dflt, sizeof dflt, roms[i]));
    }
    if (!rom_path) {
        FILE *f;
        test_vm_file(dflt, sizeof dflt, "vbios-62.92.89.00.07.rom");
        if ((f = fopen(dflt, "rb")) != NULL) fclose(f);
        else test_vm_file(dflt, sizeof dflt, "gts250.rom");
        rom_path = dflt;
    }
    test_real_rom(rom_path);

    if (fails) { fprintf(stderr, "test_bios: %d failures\n", fails); return 1; }
    printf("test_bios: ok\n");
    return 0;
}
