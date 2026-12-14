/* SPDX-License-Identifier: MIT */
/* test_therm.c - the fan control (core/therm.c) against the fake BAR0: VBIOS
 * tables read through PROM, the PWM registers it writes, the steps it
 * takes. The ROM is synthetic but carries the GTS 250's own fan GPIO entry
 * and thermal table entries (decoded with envytools' nvbios from the
 * card's ROM, docs/history/hardware-2026-12-13.md 2026-11-06). With NV50_TEST_ROM=path the
 * real image is parsed as well.
 *
 * PTHERM's thermal input 1 (therm_event_set_polarity, docs/hw/8800gt.md "The
 * halved core clock"): the same ROM with the GeForce 8800 GT's THERM_EVENT_DETECT
 * entry for GPIO 9 and that card's PTHERM registers after POST, and the
 * ROM images of the three boards from $VM_DIR when they are there
 * (test_clk's): the 8800 GT's gets the polarity bit, the GTS 250s' see no
 * access to the three registers. A line that idles low gets no write, and
 * a write that leaves the divider active is put back. */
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

static void load_prom(const u8 *img, u32 n)
{
    u32 i;
    for (i = 0; i + 3 < n; i += 4)
        fake_set_reg(NV_PROM + i, (u32)img[i] | (u32)img[i + 1] << 8 | (u32)img[i + 2] << 16 | (u32)img[i + 3] << 24);
}

/* PTHERM with thermal input 1 dividing the core clock: the input enabled,
 * its polarity bit clear, the line high, the divider active. The GeForce
 * 8800 GT's registers after its VBIOS's POST (docs/hw/8800gt.md "The halved
 * core clock", read 2026-12-12) */
static void ptherm_input1_dividing(void)
{
    fake_set_reg(NV_PTHERM_CTRL_1, NV_PTHERM_CTRL_1_ENABLE_INPUT_1);
    fake_set_reg(NV_PTHERM_FSRM_CFG_5, 0x10010000);
    fake_set_reg(NV_PTHERM_FSRM_STATUS, 0x00011800);
    fake_set_reg(NV_PNVIO_PTHERM_INPUT, 0x0000002c);
}

/* Whether therm init reads or writes 0x20004, 0x20048 or 0xe1f4 */
static int ptherm_touched(struct nv50_core *c, int (*run)(struct nv50_core *))
{
    char line[256];
    int hit = 0;
    FILE *f = tmpfile();
    CHECK(f != NULL);
    if (!f) return 1;
    fake_trace_open(f);
    run(c);
    fake_trace_close();
    rewind(f);
    while (fgets(line, sizeof line, f))
        if (strstr(line, " 00020004 ") || strstr(line, " 00020048 ") || strstr(line, " 0000e1f4 ")) hit = 1;
    fclose(f);
    return hit;
}

static int event_only(struct nv50_core *c)
{
    nv50_therm_event_init(c);
    return 0;
}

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

/* ---------------------------------------------------------------- trip mode */

/* The synthetic ROM's thermal table replaced by `n` entries (id, value low,
 * value high), into PROM */
static void set_therm(const u8 (*e)[3], u32 n)
{
    u32 i;
    rom[0x3003] = (u8)n;
    for (i = 0; i < n; i++) memcpy(&rom[0x3004 + i * 3], e[i], 3);
    load_prom(rom, 0x4000);
}

/* one tick at `temp` C: the target it aims for */
static u32 tick_at(struct nv50_core *c, u32 temp)
{
    fake_set_reg(0x20400, temp);
    nv50_therm_tick(c, 500);
    return c->therm.target;
}

/* Trip mode against nouveau's code worked out by hand. The table: duty
 * 30-100 % (0x22 = 641e), the GTS 250's periods, three trip points
 *   0x24 = 43c2: temperature (0x3c0 >> 4) 60 C, hysteresis 2, duty_lut[4] 40 %
 *   0x24 = 8463: 70 C, hysteresis 3, duty_lut[8] 75 %
 *   0x24 = c504: 80 C, hysteresis 4, duty_lut[12] 100 %
 * nvkm_therm_update_trip: cur = the last point with temp >= its
 * temperature; on the way down the last point stays while temp <= its
 * temperature and temp > its temperature less its hysteresis; no point:
 * duty 0, raised to min_duty by nvkm_fan_update's clamp. So, up from cold:
 * 40 and 59 C 30 %, 60 and 69 C 40 %, 70 and 79 C 75 %, 80 and 95 C 100 %.
 * Down from 95 C: 80 and 77 C 100 % (77 > 80 - 4), 76 C 75 % (76 > 76
 * fails; 70 C's point), 71 and 70 C 75 %, 68 C 75 % (68 <= 70, 68 > 67),
 * 67 C 40 % (60 C's point), 61 C 40 %, 59 C 40 % (59 > 58), 58 C 30 %
 * (none). Up again: 59 C 30 % (nothing in force), 60 C 40 %. */
static const u8 trip3[][3] = {
    { 0x22, 0x1e, 0x64 }, { 0x3b, 0xf4, 0x01 }, { 0x3c, 0xc4, 0x09 },
    { 0x24, 0xc2, 0x43 }, { 0x24, 0x63, 0x84 }, { 0x24, 0x04, 0xc5 }, { 0xff, 0x00, 0x00 },
};

static void test_trip(struct nv50_core *c)
{
    static const u32 sweep[][2] = {
        { 40, 30 }, { 59, 30 }, { 60, 40 }, { 69, 40 }, { 70, 75 }, { 79, 75 }, { 80, 100 }, { 95, 100 },
        { 80, 100 }, { 77, 100 }, { 76, 75 }, { 71, 75 }, { 70, 75 }, { 68, 75 }, { 67, 40 }, { 61, 40 },
        { 59, 40 }, { 58, 30 }, { 59, 30 }, { 60, 40 },
    };
    static const int in_force[] = { -1, -1, 0, 0, 1, 1, 2, 2, 2, 2, 1, 1, 1, 1, 0, 0, 0, -1, -1, 0 };
    struct nv50_rom r;
    struct nv50_therm t;
    char text[200];
    u32 i, w;
    u8 e[16][3];

    r.rd8 = buf_rd8; r.ctx = rom; r.size = sizeof rom;

    /* the parse: trip mode, the points as nouveau decodes them */
    set_therm(trip3, NV_ARRAY_SIZE(trip3));
    CHECK(nv50_therm_parse(&r, &t) == NV50_OK);
    CHECK(t.trip_mode); CHECK_EQ(t.ntrip, 3); CHECK_EQ(t.trip_fixed, 0); CHECK(t.trip_refused == NULL);
    CHECK_EQ(t.trip[0].temp, 60); CHECK_EQ(t.trip[0].hyst, 2); CHECK_EQ(t.trip[0].duty, 40);
    CHECK_EQ(t.trip[1].temp, 70); CHECK_EQ(t.trip[1].hyst, 3); CHECK_EQ(t.trip[1].duty, 75);
    CHECK_EQ(t.trip[2].temp, 80); CHECK_EQ(t.trip[2].hyst, 4); CHECK_EQ(t.trip[2].duty, 100);
    CHECK_EQ(t.min_duty, 30); CHECK_EQ(t.max_duty, 100); CHECK_EQ(t.t_lo, 60); CHECK_EQ(t.t_hi, 80);
    CHECK_EQ(t.last_trip, -1);
    nv50_therm_trip_text(&t, text, sizeof text);
    CHECK(!strcmp(text, "60 C 40 %, 70 C 75 %, 80 C 100 % (hysteresis 2 3 4 C)"));
    /* pure: the target with the point in force as it is */
    t.mode = NV50_FAN_AUTO;
    CHECK_EQ(nv50_therm_target(&t, 50), 30);
    CHECK_EQ(nv50_therm_target(&t, 65), 40);
    CHECK_EQ(nv50_therm_target(&t, 120), 100);
    CHECK_EQ(nv50_therm_target(&t, -1), 100);           /* no reading: max */
    t.last_trip = 2;
    CHECK_EQ(nv50_therm_target(&t, 77), 100);           /* within 80 C's hysteresis */
    CHECK_EQ(nv50_therm_target(&t, 76), 75);
    t.mode = NV50_FAN_FIXED; t.fixed = 50; t.last_trip = -1;
    CHECK_EQ(nv50_therm_target(&t, 65), 50);            /* the floor over 40 % */
    CHECK_EQ(nv50_therm_target(&t, 72), 75);            /* the point over the floor */
    t.fixed = 10;
    CHECK_EQ(nv50_therm_target(&t, 50), 30);            /* never below the VBIOS's minimum */

    /* on the fake card: init logs the mode and the points once, then the
     * sweep up and down shows the hysteresis */
    fake_set_reg(0x20400, 40);
    fake_set_reg(0xe114, 4155);
    fake_set_reg(0xe118, 3033);
    fake_log_clear();
    CHECK(nv50_therm_init(c) == NV50_OK);
    CHECK(c->therm.trip_mode);
    CHECK_EQ(fake_log_count("trip mode (nouveau's: the VBIOS's table has trip points) 30-100 %"), 1);
    CHECK_EQ(fake_log_count("therm: trip points 60 C 40 %, 70 C 75 %, 80 C 100 % (hysteresis 2 3 4 C)"), 1);
    CHECK_EQ(fake_log_count("linear"), 0);
    nv50_therm_set_mode(c, NV50_FAN_AUTO, 50);
    CHECK_EQ(fake_log_count("fan mode auto: the VBIOS's trip points, 30-100 % over 60-80 C"), 1);
    for (i = 0; i < NV_ARRAY_SIZE(sweep); i++) {
        u32 got = tick_at(c, sweep[i][0]);
        if (got != sweep[i][1] || c->therm.last_trip != in_force[i])
            fprintf(stderr, "trip sweep step %u: %u C\n", i, sweep[i][0]);
        CHECK_EQ(got, sweep[i][1]);
        CHECK_EQ(c->therm.last_trip, in_force[i]);
    }
    /* the ramp is linear mode's: 3 % a bump period up, a slow-down period
     * down; from the highest point up the step up is at once */
    ticks(c, 1000);
    CHECK_EQ(c->therm.percent, 40);
    CHECK_EQ(fake_reg(0xe118), duty_reg(4155, 40));
    CHECK_EQ(tick_at(c, 72), 75);
    CHECK_EQ(c->therm.percent, 43);
    CHECK_EQ(tick_at(c, 85), 100);
    CHECK_EQ(c->therm.percent, 100);                    /* at once */
    CHECK_EQ(fake_reg(0xe118), duty_reg(4155, 100));
    CHECK_EQ(tick_at(c, 75), 75);                       /* 75 <= 76: 70 C's point */
    for (i = 0; i < 4; i++) tick_at(c, 75);
    CHECK_EQ(c->therm.percent, 97);                     /* down after 2500 ms, 3 % */
    ticks(c, 1000);
    CHECK_EQ(c->therm.percent, 75);
    /* no reading: max at once, the point in force kept */
    CHECK_EQ(tick_at(c, 0x3fff), 100);
    CHECK_EQ(c->therm.percent, 100);
    CHECK_EQ(c->therm.last_trip, 1);
    /* THERM_GET: the tick's target, the range of the points */
    {
        struct nv50_therm_info_out inf;
        fake_set_reg(0x20400, 74);
        nv50_therm_info(c, &inf);
        CHECK_EQ(inf.ok, 1); CHECK_EQ(inf.target, 75); CHECK_EQ(inf.t_lo, 60); CHECK_EQ(inf.t_hi, 80);
        CHECK_EQ(inf.min_duty, 30); CHECK_EQ(inf.max_duty, 100);
    }
    /* FIXED and VBIOS as in linear mode */
    nv50_therm_set_mode(c, NV50_FAN_FIXED, 50);
    CHECK_EQ(tick_at(c, 40), 50);
    nv50_therm_set_mode(c, NV50_FAN_VBIOS, 50);
    w = fake_reg_writes(0xe118);
    tick_at(c, 95);
    CHECK_EQ(fake_reg_writes(0xe118), w);
    CHECK_EQ(fake_reg(0xe118), 3033u | 0x80000000u);
    nv50_therm_safe(c);
    CHECK(fake_lock_depth() == 0);

    /* trip and linear entries, the linear one first: nouveau's lowest mode,
     * trip. At 75 C the points give 75 %, the line 30 + 15 * 70 / 30 = 65 % */
    memcpy(e, trip3, sizeof trip3);
    e[6][0] = 0x46; e[6][1] = 60; e[6][2] = 90;         /* linear 60-90 C, after the points */
    set_therm((const u8 (*)[3])e, 7);
    CHECK(nv50_therm_parse(&r, &t) == NV50_OK);
    CHECK(t.trip_mode); CHECK_EQ(t.t_lo, 60); CHECK_EQ(t.t_hi, 80);
    t.mode = NV50_FAN_AUTO;
    CHECK_EQ(nv50_therm_target(&t, 75), 75);
    e[3][0] = 0x46; e[3][1] = 60; e[3][2] = 90;         /* the linear entry before them */
    e[6][0] = 0x24; e[6][1] = 0xc2; e[6][2] = 0x43;
    set_therm((const u8 (*)[3])e, 7);
    CHECK(nv50_therm_parse(&r, &t) == NV50_OK);
    CHECK(t.trip_mode); CHECK_EQ(t.ntrip, 3);
    CHECK_EQ(nv50_therm_target(&t, 75), 75);

    /* malformed tables, each against what nouveau would do */
    /* unsorted: 80 C, 60 C, 70 C. nouveau's loop takes the last point
     * reached in the table's order: at 85 C that is 70 C's, 75 %. Sorted,
     * 85 C is in 80 C's: 100 % */
    memcpy(e, trip3, sizeof trip3);
    memcpy(e[3], trip3[5], 3); memcpy(e[4], trip3[3], 3); memcpy(e[5], trip3[4], 3);
    set_therm((const u8 (*)[3])e, 7);
    CHECK(nv50_therm_parse(&r, &t) == NV50_OK);
    CHECK_EQ(t.trip_fixed, NV50_THERM_TRIP_SORTED);
    CHECK_EQ(t.trip[0].temp, 60); CHECK_EQ(t.trip[1].temp, 70); CHECK_EQ(t.trip[2].temp, 80);
    CHECK_EQ(t.trip[2].duty, 100); CHECK_EQ(t.trip[2].hyst, 4);
    t.mode = NV50_FAN_AUTO;
    CHECK_EQ(nv50_therm_target(&t, 85), 100);
    CHECK_EQ(nv50_therm_target(&t, 65), 40);
    /* a zero duty: 70 C's point with duty_lut[5] = 0 (0x5463). nouveau: 0
     * at 70-79 C, raised to min_duty 30 % by the clamp, less than 60 C's
     * 40 %. Here raised to 40 % */
    memcpy(e, trip3, sizeof trip3);
    e[4][2] = 0x54;
    set_therm((const u8 (*)[3])e, 7);
    CHECK(nv50_therm_parse(&r, &t) == NV50_OK);
    CHECK_EQ(t.trip_fixed, NV50_THERM_TRIP_RAISED);
    CHECK_EQ(t.trip[1].duty, 40);
    t.mode = NV50_FAN_AUTO;
    CHECK_EQ(nv50_therm_target(&t, 72), 40);
    CHECK_EQ(nv50_therm_target(&t, 80), 100);
    /* 0x25 sets the last point's duty: 60 after 70 C's; 300 (012c) is
     * 100 here (nouveau's u8 cast gives 44); one before any point is
     * ignored (nouveau writes trip[-1]) */
    {
        static const u8 t25[][3] = {
            { 0x25, 0x50, 0x00 }, { 0x22, 0x1e, 0x64 }, { 0x24, 0xc2, 0x43 }, { 0x24, 0x63, 0x84 },
            { 0x25, 0x3c, 0x00 }, { 0x24, 0x04, 0xc5 }, { 0x25, 0x2c, 0x01 }, { 0xff, 0x00, 0x00 },
        };
        set_therm(t25, NV_ARRAY_SIZE(t25));
        CHECK(nv50_therm_parse(&r, &t) == NV50_OK);
        CHECK_EQ(t.ntrip, 3);
        CHECK_EQ(t.trip[0].duty, 40); CHECK_EQ(t.trip[1].duty, 60); CHECK_EQ(t.trip[2].duty, 100);
        CHECK_EQ(t.trip_fixed, NV50_THERM_TRIP_CAPPED);
    }
    /* no point below the temperature: min_duty (nouveau's 0 after the
     * clamp); with min_duty 0 that stops the fan: not driven */
    memcpy(e, trip3, sizeof trip3);
    e[0][1] = 0x00;                                     /* 0x22 = 6400: 0-100 % */
    set_therm((const u8 (*)[3])e, 7);
    CHECK(nv50_therm_parse(&r, &t) == NV50_ERR_UNSUPP);
    CHECK(t.trip_refused != NULL && strstr(t.trip_refused, "minimum duty of 0 %") != NULL);
    fake_log_clear();
    w = fake_reg_writes(0xe118);
    CHECK(nv50_therm_init(c) == NV50_ERR_UNSUPP);
    CHECK(!c->therm.ok);
    CHECK_EQ(fake_log_count("trip points the driver does not drive: a minimum duty of 0 %"), 1);
    CHECK_EQ(fake_log_count("no PWM fan in linear mode in the VBIOS"), 1);
    tick_at(c, 90);
    CHECK_EQ(fake_reg_writes(0xe118), w);               /* the fan left at its POST duty */
    /* no 0x22 entry: nouveau's default range 0-100 % would stop the fan
     * below the first point (a G86 board's public image has one point at
     * 125 C and no range): not driven */
    memcpy(e, trip3, sizeof trip3);
    e[0][0] = 0x00;
    set_therm((const u8 (*)[3])e, 7);
    CHECK(nv50_therm_parse(&r, &t) == NV50_ERR_UNSUPP);
    CHECK(t.trip_refused != NULL && strstr(t.trip_refused, "no duty range") != NULL);
    /* nouveau's limit: 10 points run, 11 are refused (nouveau writes past
     * its array) */
    memcpy(e, trip3, 3 * 3);
    for (i = 0; i < 11; i++) { e[3 + i][0] = 0x24; e[3 + i][1] = (u8)(((40 + 4 * i) << 4) & 0xff); e[3 + i][2] = (u8)(0x40 | (40 + 4 * i) >> 4); }
    set_therm((const u8 (*)[3])e, 3 + 10);
    CHECK(nv50_therm_parse(&r, &t) == NV50_OK);
    CHECK_EQ(t.ntrip, 10); CHECK_EQ(t.t_lo, 40); CHECK_EQ(t.t_hi, 76);
    set_therm((const u8 (*)[3])e, 3 + 11);
    CHECK(nv50_therm_parse(&r, &t) == NV50_ERR_UNSUPP);
    CHECK(t.trip_refused != NULL && strstr(t.trip_refused, "more trip points than nouveau's 10") != NULL);
    CHECK(!t.trip_mode);

    build_rom();
    load_prom(rom, sizeof rom);
}

/* NV50_TEST_FAN_ROM=path: what the driver does with that image's fan
 * table (a local run on images that are not committed): the mode, the
 * points, the target at 40, 60, 80 and 100 C up from cold and down again */
static void test_fan_rom(struct nv50_core *c, const char *path)
{
    static const u32 at[] = { 40, 60, 80, 100, 80, 60, 40 };
    static u8 img[0x20000];
    struct nv50_rom r;
    struct nv50_therm t;
    char text[200];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(img, 1, sizeof img, f) : 0;
    u32 i;
    int rc;
    if (f) fclose(f);
    if (n < 0x1000) { printf("test_therm: %s not readable\n", path); return; }
    r.rd8 = buf_rd8; r.ctx = img; r.size = (u32)n;
    rc = nv50_therm_parse(&r, &t);
    if (rc != NV50_OK) {
        printf("test_therm: %s: not driven (%d)%s%s\n", path, rc, t.trip_refused ? ": " : "",
               t.trip_refused ? t.trip_refused : "");
        return;
    }
    nv50_therm_trip_text(&t, text, sizeof text);
    printf("test_therm: %s: GPIO %u, %s, duty %u-%u %%, %s %u-%u C%s%s, steps %u/%u ms\n", path, t.line,
           t.trip_mode ? "trip mode" : "linear mode", t.min_duty, t.max_duty, t.trip_mode ? "points" : "over",
           t.t_lo, t.t_hi, t.trip_mode ? ": " : "", t.trip_mode ? text : "", t.bump_ms, t.slow_ms);
    load_prom(img, (u32)(n < 0x10000 ? n : 0x10000));
    fake_set_reg(0x20400, 30);
    fake_set_reg(t.ctrl, fake_reg(t.ctrl) | 1u << t.bit); /* the PWM as a POST leaves it (therm/nv50.c) */
    fake_set_reg(0xe114 + t.pwm * 8, 4155);
    fake_set_reg(0xe118 + t.pwm * 8, 3033);
    CHECK(nv50_therm_init(c) == NV50_OK);
    printf("test_therm: %s: target", path);
    for (i = 0; i < NV_ARRAY_SIZE(at); i++) printf(" %u C %u %%%s", at[i], tick_at(c, at[i]), i == 3 ? " |" : "");
    printf("\n");
    nv50_therm_safe(c);
    load_prom(rom, sizeof rom);
}

/* PTHERM's input 1 on the fake card. The synthetic ROM is the GTS 250's
 * (no THERM_EVENT_DETECT entry) unless `present`: then its fan entry is
 * unused and a fourth entry is `entry`, the 8800 GT's own for GPIO 9 (e9 11 00 58:
 * function 0x11, log[0] 3, log[1] 2, an active-low input). */
static void set_therm_event_gpio(int present, u32 entry)
{
    rom[0x1102] = present ? 4 : 3;
    rom[0x110b] = present ? 0xff : 0x09;
    put32(0x1112, present ? entry : 0);
    load_prom(rom, 0x2000);
}

static void test_event(struct nv50_core *c)
{
    static u8 img[0x10000];
    static const char *const no_event_roms[3] = { "gts250.rom", "vbios-62.92.89.00.07.rom", "vbios-62.92.af.00.0b.rom" };
    char path[512];
    struct nv50_rom r;
    u32 line, l0, l1, i;
    size_t n;
    FILE *f;

    /* pure: the GTS 250's table has no such entry, the 8800 GT's has */
    r.rd8 = buf_rd8; r.ctx = rom; r.size = sizeof rom;
    set_therm_event_gpio(0, 0);
    CHECK_EQ(nv50_therm_event_parse(&r, &line, &l0, &l1), 0);
    set_therm_event_gpio(1, 0x580011e9u);
    CHECK_EQ(nv50_therm_event_parse(&r, &line, &l0, &l1), 1);
    CHECK_EQ(line, 9); CHECK_EQ(l0, 3); CHECK_EQ(l1, 2);

    fake_set_reg(0x2000c, 0x00009c40u);
    fake_set_reg(0x20400, 50);
    fake_set_reg(0x21000 + 0x1a8, 1);

    /* the GTS 250: not one access to the three registers, from either
     * entry point, whatever they hold */
    set_therm_event_gpio(0, 0);
    ptherm_input1_dividing();
    CHECK(!ptherm_touched(c, nv50_therm_init));
    CHECK(!ptherm_touched(c, event_only));
    CHECK_EQ(fake_reg(0xe1f4), 0x2c);

    /* the 8800 GT after POST: NEG_1 set once, logged once, and the
     * divider goes with it (the fake's 0x20048 follows the input) */
    set_therm_event_gpio(1, 0x580011e9u);
    ptherm_input1_dividing();
    fake_ptherm_follow(1);
    fake_log_clear();
    CHECK_EQ(nv50_therm_init(c), NV50_ERR_UNSUPP);         /* no PWM fan: the ADT7473's */
    CHECK_EQ(fake_reg(0xe1f4), 0x3c);
    CHECK_EQ(fake_reg(0x20048), 0xff);
    CHECK_EQ(fake_reg_writes(0xe1f4), 1);
    CHECK_EQ(fake_reg(0x20004), 2); CHECK_EQ(fake_reg_writes(0x20004), 0);
    CHECK_EQ(fake_reg_writes(0x20074), 0); CHECK_EQ(fake_reg_writes(0x20048), 0);
    CHECK_EQ(fake_log_count("NEG_1 set"), 1);
    CHECK_EQ(fake_log_count("no divider"), 1);
    CHECK_EQ(fake_log_count("STILL DIVIDED"), 0);
    CHECK(fake_lock_depth() == 0);
    /* again (a second init, a Windows restart without a POST): already set */
    CHECK_EQ(nv50_therm_init(c), NV50_ERR_UNSUPP);
    CHECK(ptherm_touched(c, event_only));                   /* reads them: the trace check sees accesses */
    CHECK_EQ(fake_reg_writes(0xe1f4), 1);
    CHECK_EQ(fake_log_count("already set"), 2);
    /* a board whose line idles low: input 1 enabled, NEG_1 clear, no
     * divider. Setting NEG_1 would assert the input, so nothing is written */
    ptherm_input1_dividing();
    fake_set_reg(0xe1f4, 0x0000000c);
    fake_set_reg(0x20048, 0x000000ff);
    fake_log_clear();
    nv50_therm_event_init(c);
    CHECK_EQ(fake_reg(0xe1f4), 0x0c);
    CHECK_EQ(fake_reg(0x20048), 0xff);
    CHECK_EQ(fake_reg_writes(0xe1f4), 1);
    CHECK_EQ(fake_log_count("the line is low"), 1);
    CHECK_EQ(fake_log_count("NEG_1 set"), 0);
    /* the line high but no divider active: nothing written either */
    ptherm_input1_dividing();
    fake_set_reg(0x20048, 0x000000ff);
    nv50_therm_event_init(c);
    CHECK_EQ(fake_reg(0xe1f4), 0x2c);
    CHECK_EQ(fake_reg_writes(0xe1f4), 1);
    CHECK_EQ(fake_log_count("no divider is active"), 1);
    /* a divider with another cause: the write does not clear it (the
     * fake's 0x20048 stays), so 0xe1f4 is put back and the line warns */
    fake_ptherm_follow(0);
    ptherm_input1_dividing();
    fake_log_clear();
    nv50_therm_event_init(c);
    CHECK_EQ(fake_reg(0xe1f4), 0x2c);
    CHECK_EQ(fake_reg(0x20048), 0x00011800);
    CHECK_EQ(fake_reg_writes(0xe1f4), 3);
    CHECK_EQ(fake_log_count("STILL DIVIDED"), 1);
    CHECK_EQ(fake_log_count("put back to 0000002c"), 1);
    CHECK_EQ(fake_log_count("no divider"), 0);
    CHECK(fake_lock_depth() == 0);
    fake_ptherm_follow(1);
    /* input 1 not enabled (the GTS 250s' 0x20004): nothing written */
    ptherm_input1_dividing();
    fake_set_reg(0x20004, 0);
    nv50_therm_event_init(c);
    CHECK_EQ(fake_reg_writes(0xe1f4), 3);
    CHECK_EQ(fake_log_count("not enabled"), 1);
    /* another line (only GPIO 9 is measured), an active-high input, the
     * wrong chipset: logged, nothing read or written */
    ptherm_input1_dividing();
    set_therm_event_gpio(1, 0x580011e8u);                           /* GPIO 8 */
    fake_log_clear();
    CHECK(!ptherm_touched(c, event_only));
    CHECK_EQ(fake_log_count("only GPIO 9"), 1);
    set_therm_event_gpio(1, 0x700011e9u);                           /* log 2/3: active high */
    CHECK(!ptherm_touched(c, event_only));
    CHECK_EQ(fake_log_count("no active-low input"), 1);
    set_therm_event_gpio(1, 0x580011e9u);
    c->chipset = 0x94;
    CHECK(!ptherm_touched(c, event_only));
    CHECK_EQ(fake_log_count("only GPIO 9"), 2);
    c->chipset = 0x92;
    CHECK_EQ(fake_reg_writes(0xe1f4), 3);
    set_therm_event_gpio(0, 0);

    /* the boards' own images, where $VM_DIR has them */
    for (i = 0; i < 4; i++) {
        test_vm_file(path, sizeof path, i < 3 ? no_event_roms[i] : "vbios-62.92.12.00.04.rom");
        f = fopen(path, "rb");
        if (!f) {
            printf("test_therm: %s not found, skipped\n", path);
            continue;
        }
        n = fread(img, 1, sizeof img, f);
        fclose(f);
        CHECK(n > 0x1000);
        r.ctx = img; r.size = (u32)n;
        load_prom(img, (u32)n);
        ptherm_input1_dividing();
        if (i < 3) {
            CHECK_EQ(nv50_therm_event_parse(&r, &line, &l0, &l1), 0);
            CHECK(!ptherm_touched(c, nv50_therm_init));
            CHECK_EQ(fake_reg(0xe1f4), 0x2c);
        } else {
            u32 w = fake_reg_writes(0xe1f4);
            CHECK_EQ(nv50_therm_event_parse(&r, &line, &l0, &l1), 1);
            CHECK_EQ(line, 9); CHECK_EQ(l0, 3); CHECK_EQ(l1, 2);
            CHECK_EQ(nv50_therm_init(c), NV50_ERR_UNSUPP);
            CHECK_EQ(fake_reg(0xe1f4), 0x3c);
            CHECK_EQ(fake_reg(0x20048), 0xff);
            CHECK_EQ(fake_reg_writes(0xe1f4), w + 1);
        }
        printf("test_therm: %s: THERM_EVENT_DETECT %s\n", path, i < 3 ? "none, PTHERM untouched" : "on GPIO 9, NEG_1 set");
    }
    fake_ptherm_follow(0);
    load_prom(rom, sizeof rom);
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

    CHECK(!t.trip_mode); CHECK_EQ(t.ntrip, 0); CHECK(t.trip_refused == NULL);
    /* a trip point (0x24) anywhere makes it nouveau's trip mode, its
     * linear entry or not (the lowest mode seen): here one at 0 C with
     * duty_lut[0] = 0, which the clamp raises to min_duty */
    rom[0x3004 + 11 * 3] = 0x24;
    CHECK(nv50_therm_parse(&r, &t) == NV50_OK);
    CHECK(t.trip_mode); CHECK_EQ(t.ntrip, 1); CHECK_EQ(t.trip[0].temp, 0); CHECK_EQ(t.trip[0].duty, 0);
    CHECK_EQ(t.t_lo, 0); CHECK_EQ(t.t_hi, 0);
    t.mode = NV50_FAN_AUTO;
    CHECK_EQ(nv50_therm_target(&t, 45), 27);
    rom[0x3004 + 11 * 3] = 0xff;
    /* a toggle fan (param 0) neither */
    rom[0x110d] &= 0x7f;
    CHECK(nv50_therm_parse(&r, &t) == NV50_ERR_UNSUPP);
    rom[0x110d] |= 0x80;

    /* the GeForce 8800 GT's ROM (62.92.12.00.04): no fan GPIO and a thermal
     * table without fan entries (01, 45, 00, 02, 04). An ADT7473 runs that
     * card's fan by itself (docs/hw/8800gt.md "The 8800 GT's fan
     * controller"), so the PWM is not ours: nothing is driven */
    {
        static const u8 gt[][3] = { { 0x01, 0x60, 0x10 }, { 0xff, 0x80, 0x00 }, { 0x45, 0x03, 0x00 }, { 0x00, 0x00, 0x00 },
                                    { 0x02, 0x80, 0x00 }, { 0x04, 0x45, 0x46 }, { 0xfe, 0x00, 0x00 } };
        u8 keep[12 * 3], gpio = rom[0x110b];
        memcpy(keep, &rom[0x3004], sizeof keep);
        memset(&rom[0x3004], 0, sizeof keep);
        for (i = 0; i < 12; i++) rom[0x3004 + i * 3] = 0xff;
        memcpy(&rom[0x3004], gt, sizeof gt);
        CHECK(nv50_therm_parse(&r, &t) == NV50_ERR_UNSUPP);     /* the fan GPIO is still there: no linear mode */
        rom[0x110b] = 0xff;                                     /* func 0x09 -> unused, as on that card */
        CHECK(nv50_therm_parse(&r, &t) == NV50_ERR_UNSUPP);
        memcpy(&rom[0x3004], keep, sizeof keep);
        CHECK(nv50_therm_parse(&r, &t) == NV50_ERR_UNSUPP);     /* a fan table without a fan GPIO neither */
        rom[0x110b] = gpio;
        CHECK(nv50_therm_parse(&r, &t) == NV50_OK);
        check_gts250(&t);
    }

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
    test_trip(&c);
    if (getenv("NV50_TEST_FAN_ROM")) test_fan_rom(&c, getenv("NV50_TEST_FAN_ROM"));
    /* back to the GTS 250's table for what follows */
    load_prom(rom, sizeof rom);
    fake_set_reg(0x20400, 41);
    fake_set_reg(0xe114, 4155);
    fake_set_reg(0xe118, 3033);
    CHECK(nv50_therm_init(&c) == NV50_OK);
    CHECK(!c.therm.trip_mode);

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

    /* a sensor the VBIOS left off (the 8800 GT's: 0x2000c bits 1:0 set,
     * 0x20400 reads 0): nouveau's g84_sensor_setup writes, once. A
     * running sensor (every init above) never saw them */
    CHECK_EQ(fake_reg_writes(0x2000c), 0); CHECK_EQ(fake_reg_writes(0x20008), 0);
    fake_set_reg(0x20400, 0);
    fake_set_reg(0x20008, 0xc0083718u);
    fake_set_reg(0x2000c, 0x00009c43u);
    CHECK(nv50_therm_init(&c) == NV50_OK);
    CHECK_EQ(fake_reg(0x2000c), 0x00009c40u); CHECK_EQ(fake_reg(0x20008), 0xc0083718u);
    CHECK_EQ(fake_reg_writes(0x2000c), 1);
    CHECK(nv50_therm_init(&c) == NV50_OK);                      /* reads 0 with the bits clear: a cold sensor, no write */
    CHECK_EQ(fake_reg_writes(0x2000c), 1);
    /* and on a card without a PWM fan (the 8800 GT's tables): the fan is
     * not ours, the sensor is still switched on for THERM_GET */
    {
        u8 gpio = rom[0x110b];
        rom[0x110b] = 0xff;
        fake_set_reg(NV_PROM + 0x1108, (u32)rom[0x1108] | (u32)rom[0x1109] << 8 | (u32)rom[0x110a] << 16 | (u32)rom[0x110b] << 24);
        fake_set_reg(0x2000c, 0x00009c43u);
        CHECK(nv50_therm_init(&c) == NV50_ERR_UNSUPP);
        CHECK(!c.therm.ok);
        CHECK_EQ(fake_reg(0x2000c), 0x00009c40u);
        CHECK_EQ(fake_reg_writes(0x2000c), 2);
        rom[0x110b] = gpio;
        fake_set_reg(NV_PROM + 0x1108, (u32)rom[0x1108] | (u32)rom[0x1109] << 8 | (u32)rom[0x110a] << 16 | (u32)rom[0x110b] << 24);
    }
    fake_set_reg(0x20400, 45);

    test_event(&c);
    fake_set_reg(0x20400, 45);

    /* no sensor: the fan is left alone */
    fake_set_reg(0x21000 + 0x1a8, 0);
    CHECK(nv50_therm_init(&c) == NV50_ERR_UNSUPP);
    CHECK(!c.therm.ok);

    nv50_core_close(&c);
    if (fails) fprintf(stderr, "test_therm: %d failure(s)\n", fails);
    else printf("test_therm: ok\n");
    return fails != 0;
}
