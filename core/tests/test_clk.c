/* SPDX-License-Identifier: MIT */
/* test_clk.c - the clock read paths (core/clk.c) against the fake BAR0, and
 * the VBIOS performance table (core/bios/tables.c nv50_bios_perf_parse).
 *
 * The registers are the GTS 250's as read on the card 2026-11-09
 * (docs/history/hardware-2026-12-13.md, `nv50tool clocks`); the expected frequencies are
 * nouveau's nv50_clk_read worked by hand on them. Variants cover the
 * other sources nv50.c decodes. The performance table is a synthetic
 * version 0x35 table with the card's two levels. The real tables are
 * checked in every ROM image found: NV50_TEST_ROM, $VM_DIR/gts250.rom
 * (the installed card's) and the archived $VM_DIR/vbios-<version>.rom
 * images, each against the levels of its VBIOS version (card A
 * 62.92.89.00.07, card B 62.92.af.00.0b, the GeForce 8800 GT
 * 62.92.12.00.04; docs/hw/gts250.md "The two boards", docs/hw/8800gt.md);
 * an image of another version is reported and skipped. */
#include "testcore.h"
#include "bios/bios.h"

static void card_regs(void)
{
    fake_set_reg(0x101000, 0x9f42949a);     /* strap: 27 MHz crystal */
    fake_set_reg(0x00c040, 0x2c801c33);
    fake_set_reg(0x004028, 0x80010000); fake_set_reg(0x00402c, 0x00002505);
    fake_set_reg(0x004020, 0x80010000); fake_set_reg(0x004024, 0x00001e02);
    fake_set_reg(0x004008, 0x90596400); fake_set_reg(0x00400c, 0x00002505);
    fake_set_reg(0x004030, 0xa0090000); fake_set_reg(0x004034, 0x00001903);
    fake_set_reg(0x004800, 0x80000101);
    fake_set_reg(0x00e81c, 0x00032001);
}

static void test_card(struct nv50_core *c)
{
    struct nv50_clocks k;
    card_regs();
    nv50_clk_read(c, &k);
    CHECK_EQ(k.crystal, 27000);
    /* refpll (27000 * 32 / 1) >> 3 = 108000; nvpll 108000 * 37 / 5 = 799200, P 1 */
    CHECK_EQ(k.core, 399600);
    CHECK_EQ(k.shader, 810000);             /* spll 108000 * 30 / 2, P 1 */
    CHECK_EQ(k.memory, 399600);             /* mpll as nvpll, P 1 */
    CHECK_EQ(k.vdec, 199800);               /* the core, divider 1 */
    CHECK_EQ(k.host, 277780);               /* hclk */
    CHECK_EQ(k.dom6, 416670);               /* 3 * hclk >> 1 */
    CHECK_EQ(k.flags, NV50_CLKF_CORE | NV50_CLKF_SHADER | NV50_CLKF_MEMORY | NV50_CLKF_VDEC | NV50_CLKF_HOST |
                      NV50_CLKF_DOM6);
    CHECK_EQ(k.r_mast, 0x2c801c33);
    CHECK_EQ(k.r_mem[0], 0x90596400);
    {
        /* nv50_clk_decode from the raw registers alone gives the same (tools/cardinfo's report decodes so),
         * and decodes nothing for another chipset */
        struct nv50_clocks d = k;
        d.core = d.shader = d.memory = d.vdec = d.host = d.dom6 = d.flags = d.crystal = 0;
        nv50_clk_decode(0x92, &d);
        CHECK(memcmp(&d, &k, sizeof d) == 0);
        nv50_clk_decode(0x94, &d);
        CHECK_EQ(d.flags, 0);
        CHECK_EQ(d.core, 0);
        CHECK_EQ(d.crystal, 27000);
        CHECK_EQ(d.r_mem[0], 0x90596400);
    }

    /* nvpll on the PCIe reference (0xc040 bit 21), two stages (0x40000000) */
    fake_set_reg(0x00c040, 0x2ca01c33);
    fake_set_reg(0x004028, 0xc0000000); fake_set_reg(0x00402c, 0x03020a01);
    nv50_clk_read(c, &k);
    CHECK_EQ(k.core, 100000u * 10 / 1 * 3 / 2);
    /* the memory PLL bypassed (bit 9): the crystal */
    fake_set_reg(0x004008, 0x90000200);
    nv50_clk_read(c, &k);
    CHECK_EQ(k.memory, 27000);
    /* core from dom6 (0xc040 bits 1:0 = 1), shader from an unknown source */
    fake_set_reg(0x00c040, 0x2c801c11);
    nv50_clk_read(c, &k);
    CHECK_EQ(k.core, 416670);
    CHECK_EQ(k.shader, 0);
    CHECK(!(k.flags & NV50_CLKF_SHADER));
    /* a PLL that is off reads 0 */
    fake_set_reg(0x00c040, 0x2c801c33);
    fake_set_reg(0x004020, 0x00010000);
    nv50_clk_read(c, &k);
    CHECK_EQ(k.shader, 0);

    CHECK_EQ(nv50_clk_crystal(0x00000000), 13500);
    CHECK_EQ(nv50_clk_crystal(0x00000040), 14318);
    CHECK_EQ(nv50_clk_crystal(0x00400040), 25000);
}

/* ---------------------------------------------------------------- the performance table */

static u8 rom[0x2000];

static void put16(u32 o, u32 v) { rom[o] = (u8)v; rom[o + 1] = (u8)(v >> 8); }
static void put32(u32 o, u32 v) { put16(o, v & 0xffff); put16(o + 2, v >> 16); }

/* version 0x35, header 12, 3 entries of 30 bytes: the card's two levels
 * and an unused one between them */
static void build_rom(void)
{
    u32 e;
    memset(rom, 0, sizeof rom);
    rom[0] = 0x55; rom[1] = 0xaa; rom[2] = (u8)(sizeof rom / 512);
    rom[0x400] = 0xff; rom[0x401] = 0xb8; rom[0x402] = 'B'; rom[0x403] = 'I'; rom[0x404] = 'T';
    rom[0x409] = 6; rom[0x40a] = 1;
    rom[0x40c] = 'P'; rom[0x40d] = 1; put16(0x40e, 0x19); put16(0x410, 0x500);
    put32(0x500, 0x1000);
    rom[0x1000] = 0x35; rom[0x1001] = 12; rom[0x1002] = 3; rom[0x1003] = 30; rom[0x1004] = 8; rom[0x1005] = 0;
    e = 0x1000 + 12;
    rom[e] = 0x03; rom[e + 6] = 100; rom[e + 7] = 0x5f;
    put16(e + 0x08, 300); put16(e + 0x0a, 600); put16(e + 0x0c, 100); put16(e + 0x10, 300); put16(e + 0x14, 416);
    e += 30;
    rom[e] = 0xff;
    e += 30;
    rom[e] = 0x0f; rom[e + 6] = 100; rom[e + 7] = 0x78;
    put16(e + 0x08, 760); put16(e + 0x0a, 1836); put16(e + 0x0c, 1150); put16(e + 0x10, 450); put16(e + 0x14, 416);
}

/* a board's two performance levels (the low one differs only in vdec) */
struct levels { u32 vdec_lo, core, shader, memory; u8 voltage; };
static const struct levels card_a = { 300000, 760000, 1836000, 1150000, 0x78 };   /* 62.92.89.00.07 */
static const struct levels card_b = { 200000, 675000, 1620000, 1000000, 0x70 };   /* 62.92.af.00.0b */

/* The GeForce 8800 GT's VBIOS 62.92.12.00.04: the same table version, 4
 * entries of 29 bytes, the first three unused, one level (nv50tool clocks
 * --rom, 2026-12-12) */
static void check_8800gt(const struct nv50_bios *b)
{
    struct nv50_bios_perf e;
    u8 ver, hdr, cnt, len, snr, ssz;
    int i;
    CHECK(nv50_bios_perf_table(b, &ver, &hdr, &cnt, &len, &snr, &ssz) != 0);
    CHECK_EQ(ver, 0x35);
    CHECK_EQ(cnt, 4);
    CHECK_EQ(len, 29);
    for (i = 0; i < 3; i++) {
        CHECK(nv50_bios_perf_parse(b, i, &ver, &e) != 0);
        CHECK_EQ(e.pstate, 0xff);
    }
    CHECK(nv50_bios_perf_parse(b, 3, &ver, &e) != 0);
    CHECK_EQ(e.pstate, 0x0f);
    CHECK_EQ(e.core, 600000); CHECK_EQ(e.shader, 1500000); CHECK_EQ(e.memory, 900000);
    CHECK_EQ(e.voltage, 0x69);
    CHECK(nv50_bios_perf_parse(b, 4, &ver, &e) == 0);         /* past the end */
}

static void check_levels(const struct nv50_bios *b, int hi, const struct levels *x)
{
    struct nv50_bios_perf e;
    u8 ver, hdr, cnt, len, snr, ssz;
    CHECK(nv50_bios_perf_table(b, &ver, &hdr, &cnt, &len, &snr, &ssz) != 0);
    CHECK_EQ(ver, 0x35);
    CHECK_EQ(len, 30);
    CHECK(nv50_bios_perf_parse(b, 0, &ver, &e) != 0);
    CHECK_EQ(e.pstate, 0x03);
    CHECK_EQ(e.core, 300000); CHECK_EQ(e.shader, 600000); CHECK_EQ(e.memory, 100000);
    CHECK_EQ(e.vdec, x->vdec_lo); CHECK_EQ(e.disp, 416000);
    CHECK_EQ(e.fanspeed, 100); CHECK_EQ(e.voltage, 0x5f);
    CHECK(nv50_bios_perf_parse(b, 1, &ver, &e) != 0);
    CHECK_EQ(e.pstate, 0xff);
    CHECK(nv50_bios_perf_parse(b, hi, &ver, &e) != 0);
    CHECK_EQ(e.pstate, 0x0f);
    CHECK_EQ(e.core, x->core); CHECK_EQ(e.shader, x->shader); CHECK_EQ(e.memory, x->memory);
    CHECK_EQ(e.vdec, 450000); CHECK_EQ(e.voltage, x->voltage);
    CHECK(nv50_bios_perf_parse(b, cnt, &ver, &e) == 0);      /* past the end */
}

static void test_perf(void)
{
    struct nv50_bios b;
    build_rom();
    CHECK_EQ(nv50_bios_parse(&b, rom, sizeof rom, 0x92), NV50_OK);
    check_levels(&b, 2, &card_a);
}

static int real_rom(const char *path)
{
    static u8 img[0x10000];
    struct nv50_bios b;
    FILE *f;
    size_t n;
    if (!(f = fopen(path, "rb"))) return 0;
    n = fread(img, 1, sizeof img, f);
    fclose(f);
    CHECK_EQ(nv50_bios_parse(&b, img, (u32)n, 0x92), NV50_OK);
    if (b.ver_minor == 0x89 && b.ver_patch == 0x07) check_levels(&b, 3, &card_a);
    else if (b.ver_minor == 0xaf && b.ver_patch == 0x0b) check_levels(&b, 3, &card_b);
    else if (b.ver_minor == 0x12 && b.ver_patch == 0x04) check_8800gt(&b);
    else {
        printf("test_clk: %s is VBIOS 62.92.%02x.%02x.%02x, no known levels: skipped\n", path, b.ver_minor,
               b.ver_micro, b.ver_patch);
        return 0;
    }
    printf("test_clk: performance table of %s (62.92.%02x.%02x.%02x) checked\n", path, b.ver_minor, b.ver_micro,
           b.ver_patch);
    return 1;
}

static void test_real_rom(void)
{
    static char p[4][512];
    const char *env = getenv("NV50_TEST_ROM");
    int i, n = 0;
    test_vm_file(p[0], sizeof p[0], "gts250.rom");
    test_vm_file(p[1], sizeof p[1], "vbios-62.92.89.00.07.rom");
    test_vm_file(p[2], sizeof p[2], "vbios-62.92.af.00.0b.rom");
    test_vm_file(p[3], sizeof p[3], "vbios-62.92.12.00.04.rom");   /* the GeForce 8800 GT's */
    if (env) n += real_rom(env);
    else for (i = 0; i < 4; i++) n += real_rom(p[i]);
    if (!n) printf("test_clk: no ROM image found, the real performance tables skipped\n");
}

int main(void)
{
    struct nv50_core c;
    fake_configure(NULL);
    fake_log_quiet(1);
    CHECK_EQ(nv50_core_open(&c), NV50_OK);
    test_card(&c);
    test_perf();
    test_real_rom();
    nv50_core_close(&c);
    if (fails) { fprintf(stderr, "test_clk: %d failures\n", fails); return 1; }
    printf("test_clk: ok\n");
    return 0;
}
