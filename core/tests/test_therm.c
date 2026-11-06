/* test_therm.c - the fan control (core/therm.c) against the fake BAR0: VBIOS
 * tables read through PROM, the PWM registers it writes, the steps it
 * takes. The ROM is synthetic but carries the GTS 250's own fan GPIO entry
 * and thermal table entries (decoded with envytools' nvbios from the
 * card's ROM, docs/hw/STATUS.md 2026-11-06). With NV50_TEST_ROM=path the
 * real image is parsed as well. */
#include "testcore.h"
#include "hw/nv50_regs_extra.h"

static u8 rom[0x10000];

static void put16(u32 o, u32 v) { rom[o] = (u8)v; rom[o + 1] = (u8)(v >> 8); }
static void put32(u32 o, u32 v) { put16(o, v & 0xffff); put16(o + 2, v >> 16); }

static void build_rom(void)
{
    /* the GTS 250's thermal table entries (id, data) in their order */
    static const u8 therm[][3] = {
        { 0x01, 0xe0, 0x0c }, { 0x01, 0x00, 0x00 }, { 0x21, 0x00, 0x05 }, { 0x26, 0xc4, 0x09 },
        { 0x20, 0x00, 0x00 }, { 0x22, 0x1b, 0x64 }, { 0x3b, 0xf4, 0x01 }, { 0x3c, 0xc4, 0x09 },
        { 0x00, 0x00, 0x00 }, { 0x46, 0x3c, 0x5a }, { 0x04, 0x91, 0x46 }, { 0xff, 0x00, 0x00 },
    };
    u32 i;
    memset(rom, 0, sizeof rom);
    rom[0] = 0x55; rom[1] = 0xaa; rom[2] = 0x80;
    /* DCB 4.0 at 0x1000, GPIO table 4.0 at 0x1100 */
    put16(0x36, 0x1000);
    rom[0x1000] = 0x40; rom[0x1001] = 0x27; rom[0x1002] = 0; rom[0x1003] = 8;
    put32(0x1006, 0x4edcbdcb);
    put16(0x100a, 0x1100);
    rom[0x1100] = 0x40; rom[0x1101] = 6; rom[0x1102] = 3; rom[0x1103] = 4;
    put32(0x1106, 0x07e00700);          /* HPD_0, line 0, func 0x07 */
    put32(0x110a, 0xa34009e4);          /* the GTS 250's FAN_PWM: line 4, func 0x09, log0 0, param 1 */
    put32(0x110e, 0x07e00405);          /* VID_0 */
    /* BIT at 0x2000 with 'P' version 1 -> thermal table at 0x3000 */
    rom[0x2000] = 0xff; rom[0x2001] = 0xb8; rom[0x2002] = 'B'; rom[0x2003] = 'I'; rom[0x2004] = 'T';
    rom[0x2009] = 6; rom[0x200a] = 2;
    rom[0x200c] = 'I'; rom[0x200d] = 1; put16(0x200e, 0x10); put16(0x2010, 0x2200);
    rom[0x2012] = 'P'; rom[0x2013] = 1; put16(0x2014, 0x40); put16(0x2016, 0x2100);
    put32(0x2100 + 12, 0x3000);
    rom[0x3000] = 0x23; rom[0x3001] = 4; rom[0x3002] = 3; rom[0x3003] = (u8)(sizeof therm / sizeof therm[0]);
    for (i = 0; i < sizeof therm / sizeof therm[0]; i++) memcpy(&rom[0x3004 + i * 3], therm[i], 3);
}

static u8 buf_rd8(void *ctx, u32 off) { return ((const u8 *)ctx)[off]; }

static void check_gts250(const struct nv50_therm *t)
{
    CHECK_EQ(t->line, 4);
    CHECK_EQ(t->ctrl, 0xe100);
    CHECK_EQ(t->bit, 4);
    CHECK_EQ(t->pwm, 0);
    CHECK(!t->invert);
    CHECK_EQ(t->min_duty, 27);
    CHECK_EQ(t->max_duty, 100);
    CHECK_EQ(t->t_lo, 60);
    CHECK_EQ(t->t_hi, 90);
    CHECK_EQ(t->bump_ms, 500);
    CHECK_EQ(t->slow_ms, 2500);
    CHECK_EQ(t->pwm_freq, 2500);
}

static u32 duty_reg(u32 divs, u32 pct) { return ((divs * pct + 99) / 100) | 0x80000000u; }

int main(void)
{
    struct nv50_core c;
    struct nv50_therm t;
    struct nv50_rom r;
    const char *real = getenv("NV50_TEST_ROM");
    u32 i;

    build_rom();
    r.rd8 = buf_rd8; r.ctx = rom; r.size = sizeof rom;
    CHECK(nv50_therm_parse(&r, &t) == NV50_OK);
    check_gts250(&t);

    /* trip points (0x24) are nouveau's trip mode: not driven */
    rom[0x3004 + 11 * 3] = 0x24;
    CHECK(nv50_therm_parse(&r, &t) == NV50_ERR_UNSUPP);
    rom[0x3004 + 11 * 3] = 0xff;
    /* a toggle fan (param 0) neither */
    rom[0x110d] &= 0x7f;
    CHECK(nv50_therm_parse(&r, &t) == NV50_ERR_UNSUPP);
    rom[0x110d] |= 0x80;

    if (real) {
        FILE *f = fopen(real, "rb");
        static u8 img[0x10000];
        size_t n = f ? fread(img, 1, sizeof img, f) : 0;
        if (f) fclose(f);
        CHECK(n > 0x1000);
        r.ctx = img; r.size = (u32)n;
        CHECK(nv50_therm_parse(&r, &t) == NV50_OK);
        check_gts250(&t);
    }

    /* on the fake card: the ROM in PROM, the VBIOS's PWM state and sensor */
    memset(&c, 0, sizeof c);
    fake_configure(NULL);
    fake_log_quiet(1);
    CHECK(nv50_core_open(&c) == NV50_OK);
    for (i = 0; i < sizeof rom; i += 4)
        fake_set_reg(NV_PROM + i, (u32)rom[i] | (u32)rom[i + 1] << 8 | (u32)rom[i + 2] << 16 | (u32)rom[i + 3] << 24);
    fake_set_reg(0x88050, 0x00000001);
    fake_set_reg(0x21000 + 0x1a8, 1);
    fake_set_reg(0x20400, 41);
    fake_set_reg(0xe100, 0x00005910);   /* as read on the card */
    fake_set_reg(0xe114, 4155);
    fake_set_reg(0xe118, 3033);
    CHECK(nv50_therm_init(&c) == NV50_OK);
    CHECK(c.therm.ok);
    CHECK_EQ(c.therm.percent, 72);
    CHECK_EQ(c.therm.divs, 4155);
    CHECK_EQ(fake_reg(0x88050), 1);     /* ROM shadow back on */
    CHECK(fake_reg_writes(0x88050) == 2);
    CHECK(fake_lock_depth() == 0);

    /* the first tick writes the current duty back (no step yet) */
    nv50_therm_tick(&c, 500);
    CHECK_EQ(fake_reg(0xe118), duty_reg(4155, 72));
    CHECK_EQ(fake_reg(0xe114), 4155);
    CHECK_EQ(fake_reg(0xe100) & 0x00010010, 0x10);
    /* 41 C: down toward 27 %, 3 % per 2500 ms */
    for (i = 0; i < 4; i++) nv50_therm_tick(&c, 500);
    CHECK_EQ(c.therm.percent, 72);
    nv50_therm_tick(&c, 500);
    CHECK_EQ(c.therm.percent, 69);
    CHECK_EQ(fake_reg(0xe118), duty_reg(4155, 69));
    for (i = 0; i < 200; i++) nv50_therm_tick(&c, 500);
    CHECK_EQ(c.therm.percent, 27);
    /* 75 C: target 27 + 15 * 73 / 30 = 63 %, up 3 % per 500 ms */
    fake_set_reg(0x20400, 75);
    nv50_therm_tick(&c, 500);
    CHECK_EQ(c.therm.percent, 30);
    for (i = 0; i < 20; i++) nv50_therm_tick(&c, 500);
    CHECK_EQ(c.therm.percent, 63);
    /* the top of the range: at once */
    fake_set_reg(0x20400, 90);
    nv50_therm_tick(&c, 500);
    CHECK_EQ(c.therm.percent, 100);
    CHECK_EQ(fake_reg(0xe118), duty_reg(4155, 100));
    /* no reading (fuse says no sensor, or nonsense): max */
    fake_set_reg(0x20400, 41);
    for (i = 0; i < 100; i++) nv50_therm_tick(&c, 500);
    CHECK(c.therm.percent < 100);
    fake_set_reg(0x20400, 0x3fff);
    nv50_therm_tick(&c, 500);
    CHECK_EQ(c.therm.percent, 100);
    CHECK(fake_lock_depth() == 0);

    /* an inverted line: duty = divs - duty */
    rom[0x110a + 3] |= 0x08;            /* log0 bit 0 (info bit 27) */
    for (i = 0; i < sizeof rom; i += 4)
        fake_set_reg(NV_PROM + i, (u32)rom[i] | (u32)rom[i + 1] << 8 | (u32)rom[i + 2] << 16 | (u32)rom[i + 3] << 24);
    fake_set_reg(0x20400, 41);
    fake_set_reg(0xe118, 4155 - 3033);
    CHECK(nv50_therm_init(&c) == NV50_OK);
    CHECK(c.therm.invert);
    CHECK_EQ(c.therm.percent, 72);
    nv50_therm_tick(&c, 500);
    CHECK_EQ(fake_reg(0xe118), (4155 - (4155 * 72 + 99) / 100) | 0x80000000u);

    /* we stop driving it (timer gone, VxD unloaded): max, and no more ticks */
    nv50_therm_safe(&c);
    CHECK_EQ(fake_reg(0xe118), (4155 - 4155) | 0x80000000u);   /* inverted: 100 % is duty 0 */
    CHECK(!c.therm.ok);
    fake_set_reg(0xe118, 1234);
    nv50_therm_tick(&c, 500);
    CHECK_EQ(fake_reg(0xe118), 1234);

    /* no sensor: the fan is left alone */
    fake_set_reg(0x21000 + 0x1a8, 0);
    CHECK(nv50_therm_init(&c) == NV50_ERR_UNSUPP);
    CHECK(!c.therm.ok);

    nv50_core_close(&c);
    if (fails) fprintf(stderr, "test_therm: %d failure(s)\n", fails);
    else printf("test_therm: ok\n");
    return fails != 0;
}
