/* SPDX-License-Identifier: MIT */
/* test_therm.c - the fan control (core/therm.c) against the fake BAR0: VBIOS
 * tables read through PROM, the PWM registers it writes, the steps it
 * takes. The ROM is synthetic but carries the GTS 250's own fan GPIO entry
 * and thermal table entries (decoded with envytools' nvbios from the
 * card's ROM, docs/hw/history.md 2026-11-06). With NV50_TEST_ROM=path the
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

static void ticks(struct nv50_core *c, u32 n)
{
    while (n--) nv50_therm_tick(c, 500);
}

/* The fan modes (docs/history/plans/drivertab-plan.md T4) on the fake card,
 * which init found at the VBIOS's 73 % (period 4155, duty 3033). */
static void test_modes(struct nv50_core *c)
{
    struct nv50_therm t = c->therm;
    struct nv50_therm_info_out inf;
    u32 w;

    /* the target per mode and temperature (pure) */
    t.mode = NV50_FAN_AUTO;
    CHECK_EQ(nv50_therm_target(&t, 40), 27);
    CHECK_EQ(nv50_therm_target(&t, 60), 27);
    CHECK_EQ(nv50_therm_target(&t, 75), 63);
    CHECK_EQ(nv50_therm_target(&t, 89), 97);
    CHECK_EQ(nv50_therm_target(&t, 90), 100);
    CHECK_EQ(nv50_therm_target(&t, 120), 100);
    CHECK_EQ(nv50_therm_target(&t, -1), 100);           /* no reading: max */
    t.mode = NV50_FAN_FIXED;
    t.fixed = 40;
    CHECK_EQ(nv50_therm_target(&t, 40), 40);            /* the floor */
    CHECK_EQ(nv50_therm_target(&t, 70), 51);            /* 27 + 10 * 73 / 30 = 51: the curve above the floor */
    CHECK_EQ(nv50_therm_target(&t, 66), 41);
    CHECK_EQ(nv50_therm_target(&t, 65), 40);            /* the curve says 39 */
    CHECK_EQ(nv50_therm_target(&t, 90), 100);
    CHECK_EQ(nv50_therm_target(&t, -1), 100);
    t.fixed = 85;
    CHECK_EQ(nv50_therm_target(&t, 20), 85);
    CHECK_EQ(nv50_therm_target(&t, 89), 97);
    t.fixed = 10;                                        /* never below the VBIOS's minimum */
    CHECK_EQ(nv50_therm_target(&t, 20), 27);
    t.fixed = 140;
    CHECK_EQ(nv50_therm_target(&t, 20), 100);
    t.mode = NV50_FAN_VBIOS;
    CHECK_EQ(nv50_therm_target(&t, 20), 73);
    CHECK_EQ(nv50_therm_target(&t, 95), 73);
    CHECK_EQ(nv50_therm_target(&t, -1), 73);
    CHECK_EQ(nv50_therm_clamp_fixed(&t, 0), 27);
    CHECK_EQ(nv50_therm_clamp_fixed(&t, 26), 27);
    CHECK_EQ(nv50_therm_clamp_fixed(&t, 27), 27);
    CHECK_EQ(nv50_therm_clamp_fixed(&t, 50), 50);
    CHECK_EQ(nv50_therm_clamp_fixed(&t, 100), 100);
    CHECK_EQ(nv50_therm_clamp_fixed(&t, 150), 100);

    /* AUTO at 45 C: 27 % */
    fake_set_reg(0x20400, 45);
    ticks(c, 200);
    CHECK_EQ(c->therm.percent, 27);

    /* FIXED 40: up 3 % a bump period (the first step at once), then held */
    nv50_therm_set_mode(c, NV50_FAN_FIXED, 40);
    CHECK_EQ(c->therm.mode, NV50_FAN_FIXED);
    CHECK_EQ(c->therm.fixed, 40);
    ticks(c, 1);
    CHECK_EQ(c->therm.percent, 30);
    ticks(c, 3);
    CHECK_EQ(c->therm.percent, 39);
    ticks(c, 1);
    CHECK_EQ(c->therm.percent, 40);
    CHECK_EQ(fake_reg(0xe118), duty_reg(4155, 40));
    ticks(c, 100);
    CHECK_EQ(c->therm.percent, 40);
    nv50_therm_info(c, &inf);
    CHECK_EQ(inf.ok, 1); CHECK_EQ(inf.temp, 45); CHECK_EQ(inf.duty, 40); CHECK_EQ(inf.target, 40);
    CHECK_EQ(inf.mode, NV50_FAN_FIXED); CHECK_EQ(inf.fixed, 40); CHECK_EQ(inf.vbios_duty, 73);
    CHECK_EQ(inf.min_duty, 27); CHECK_EQ(inf.max_duty, 100); CHECK_EQ(inf.t_lo, 60); CHECK_EQ(inf.t_hi, 90);
    /* hot: the curve lifts it above the floor; at the top max at once */
    fake_set_reg(0x20400, 80);                           /* 27 + 20 * 73 / 30 = 75 */
    ticks(c, 20);
    CHECK_EQ(c->therm.percent, 75);
    fake_set_reg(0x20400, 90);
    ticks(c, 1);
    CHECK_EQ(c->therm.percent, 100);
    /* cool again: down at the slow-down rate, to the floor and not below */
    fake_set_reg(0x20400, 45);
    ticks(c, 4);
    CHECK_EQ(c->therm.percent, 100);
    ticks(c, 1);
    CHECK_EQ(c->therm.percent, 97);
    ticks(c, 1000);
    CHECK_EQ(c->therm.percent, 40);
    /* an unreadable sensor: max at once */
    fake_set_reg(0x20400, 0x3fff);
    ticks(c, 1);
    CHECK_EQ(c->therm.percent, 100);
    nv50_therm_info(c, &inf);
    CHECK_EQ(inf.temp, NV50_THERM_NOTEMP); CHECK_EQ(inf.target, 100);
    fake_set_reg(0x20400, 45);
    ticks(c, 1000);
    CHECK_EQ(c->therm.percent, 40);
    /* below the VBIOS's minimum: clamped to it */
    nv50_therm_set_mode(c, NV50_FAN_FIXED, 20);
    CHECK_EQ(c->therm.fixed, 27);
    ticks(c, 1000);
    CHECK_EQ(c->therm.percent, 27);
    nv50_therm_set_mode(c, NV50_FAN_FIXED, 250);
    CHECK_EQ(c->therm.fixed, 100);
    ticks(c, 1);
    CHECK_EQ(c->therm.percent, 30);                      /* steps up, no jump */
    ticks(c, 100);
    CHECK_EQ(c->therm.percent, 100);
    /* back to AUTO: steps down, never jumps */
    nv50_therm_set_mode(c, NV50_FAN_AUTO, 50);
    ticks(c, 1);
    CHECK(c->therm.percent >= 97);
    ticks(c, 1000);
    CHECK_EQ(c->therm.percent, 27);
    /* an unknown mode is AUTO */
    nv50_therm_set_mode(c, 7, 50);
    CHECK_EQ(c->therm.mode, NV50_FAN_AUTO);

    /* VBIOS ("do not control"): the PWM back as init found it, at once,
     * and from then on not one register access from the tick */
    nv50_therm_set_mode(c, NV50_FAN_VBIOS, 50);
    CHECK_EQ(c->therm.mode, NV50_FAN_VBIOS);
    CHECK_EQ(fake_reg(0xe114), 4155);
    CHECK_EQ(fake_reg(0xe118), 3033u | 0x80000000u);     /* the raw duty, not 73 % recomputed (3034) */
    CHECK_EQ(fake_reg(0xe100) & 0x00010010, 0x10);
    CHECK_EQ(c->therm.percent, 73);
    w = fake_reg_writes(0xe118);
    fake_set_reg(0x20400, 95);                           /* even hot: the firmware's setting stands */
    ticks(c, 100);
    fake_set_reg(0x20400, 0x3fff);
    ticks(c, 100);
    CHECK_EQ(fake_reg_writes(0xe118), w);
    CHECK_EQ(fake_reg(0xe118), 3033u | 0x80000000u);
    CHECK_EQ(c->therm.percent, 73);
    fake_set_reg(0x20400, 52);
    nv50_therm_info(c, &inf);                            /* the sensor read by THERM_GET itself */
    CHECK_EQ(inf.ok, 1); CHECK_EQ(inf.temp, 52); CHECK_EQ(inf.duty, 73); CHECK_EQ(inf.target, 73);
    CHECK_EQ(inf.mode, NV50_FAN_VBIOS); CHECK_EQ(inf.vbios_duty, 73);
    /* again VBIOS: nothing written */
    nv50_therm_set_mode(c, NV50_FAN_VBIOS, 50);
    CHECK_EQ(fake_reg_writes(0xe118), w);
    /* out of VBIOS: driven again, the first step at once (52 C: down toward 27) */
    fake_set_reg(0x20400, 45);
    nv50_therm_set_mode(c, NV50_FAN_AUTO, 50);
    ticks(c, 1);
    CHECK_EQ(c->therm.percent, 70);
    CHECK_EQ(fake_reg(0xe118), duty_reg(4155, 70));
    /* unloading in VBIOS mode leaves the fan as the firmware set it */
    nv50_therm_set_mode(c, NV50_FAN_VBIOS, 50);
    w = fake_reg_writes(0xe118);
    nv50_therm_safe(c);
    CHECK_EQ(fake_reg_writes(0xe118), w);
    CHECK(!c->therm.ok);
    nv50_therm_info(c, &inf);
    CHECK_EQ(inf.ok, 0); CHECK_EQ(inf.temp, 45);
    /* stored while not driven: applies nothing */
    nv50_therm_set_mode(c, NV50_FAN_FIXED, 60);
    CHECK_EQ(fake_reg_writes(0xe118), w);
    CHECK(fake_lock_depth() == 0);
}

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
    CHECK_EQ(c.therm.percent, 73);      /* 3033 / 4155 = 72.99 %, rounded */
    CHECK_EQ(c.therm.vbios_percent, 73);
    CHECK_EQ(c.therm.mode, NV50_FAN_AUTO);
    CHECK_EQ(c.therm.divs, 4155);
    CHECK_EQ(fake_reg(0x88050), 1);     /* ROM shadow back on */
    CHECK(fake_reg_writes(0x88050) == 2);
    CHECK(fake_lock_depth() == 0);

    /* the first tick writes the current duty back (no step yet) */
    nv50_therm_tick(&c, 500);
    CHECK_EQ(fake_reg(0xe118), duty_reg(4155, 73));
    CHECK_EQ(fake_reg(0xe114), 4155);
    CHECK_EQ(fake_reg(0xe100) & 0x00010010, 0x10);
    /* 41 C: down toward 27 %, 3 % per 2500 ms */
    for (i = 0; i < 4; i++) nv50_therm_tick(&c, 500);
    CHECK_EQ(c.therm.percent, 73);
    nv50_therm_tick(&c, 500);
    CHECK_EQ(c.therm.percent, 70);
    CHECK_EQ(fake_reg(0xe118), duty_reg(4155, 70));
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

    test_modes(&c);

    /* an inverted line: duty = divs - duty */
    rom[0x110a + 3] |= 0x08;            /* log0 bit 0 (info bit 27) */
    for (i = 0; i < sizeof rom; i += 4)
        fake_set_reg(NV_PROM + i, (u32)rom[i] | (u32)rom[i + 1] << 8 | (u32)rom[i + 2] << 16 | (u32)rom[i + 3] << 24);
    fake_set_reg(0x20400, 41);
    fake_set_reg(0xe118, 4155 - 3033);
    CHECK(nv50_therm_init(&c) == NV50_OK);
    CHECK(c.therm.invert);
    CHECK_EQ(c.therm.percent, 73);
    nv50_therm_tick(&c, 500);
    CHECK_EQ(fake_reg(0xe118), (4155 - (4155 * 73 + 99) / 100) | 0x80000000u);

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
