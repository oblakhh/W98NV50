/* SPDX-License-Identifier: MIT */
/*
 * therm.c - temperature and PWM fan control, ported from nouveau for G92
 * (nvkm/engine/device/base.c nv92_chipset: g84_therm, nv50_gpio).
 *
 *   VBIOS tables   bios/bit.c bit_entry, bios/therm.c therm_table and
 *                  nvbios_therm_fan_parse, bios/dcb.c dcb_table,
 *                  bios/gpio.c dcb_gpio_table/dcb_gpio_parse; read through
 *                  PROM as bios/shadowrom.c nvbios_prom_read does
 *   sensor         therm/g84.c g84_temp_get (fuse 0x1a8, fuse/nv50.c)
 *   PWM            therm/nv50.c pwm_info, nv50_fan_pwm_get/set/ctrl;
 *                  therm/fanpwm.c nvkm_fanpwm_get/set (duty in percent)
 *   policy         therm/base.c nvkm_therm_compute_linear_duty (the
 *                  VBIOS's linear mode) and nvkm_therm_update_trip (its
 *                  trip points, chosen over the line when the table has
 *                  both, as bios/therm.c does), therm/fan.c
 *                  nvkm_fan_update (the clamp to the VBIOS's minimum and
 *                  maximum, 3 % steps, bump and slow-down periods)
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Why (owner, 2026-11-03): the VBIOS leaves the fan at a fixed duty (73 %
 * on the GTS 250, docs/history/hardware-2026-12-13.md 2026-11-06) and nothing under Win98
 * ever changes it. Differences from nouveau, all on the safe side:
 *   - the PWM period is the one the VBIOS programmed (nouveau computes
 *     pwm_clock / pwm_freq, 4166 against the VBIOS's 4155 on this card);
 *     nouveau's formula only when the VBIOS left none;
 *   - the sensor is used as the VBIOS set it up when it runs (the GTS
 *     250s': it reads sane values as it is). g84_sensor_setup's writes to
 *     0x20008/0x2000c are made only for a sensor the VBIOS left off (the
 *     GeForce 8800 GT's, temp_get_or_enable_sensor);
 *   - a VBIOS with no fan table, an unknown PWM line, a missing sensor or
 *     a reading above NV50_THERM_SANE_MAX leave the fan alone (or at
 *     max_duty). The 8800 GT is such a card: its board's ADT7473 runs the
 *     fan by itself (adt7473.h), and only the temperature is ours to
 *     report;
 *   - at or above the linear range's top the duty goes to max at once;
 *   - trip mode (parse_fan, trip_target): the points are sorted by
 *     temperature and a duty below the one under it is raised to it (a
 *     hotter GPU never gets a slower fan; nouveau takes the last point
 *     reached in the table's order). A table nouveau would run with the fan
 *     stopped below its first point (a minimum duty of 0, or no duty
 *     range) or with more points than its array holds (it writes past it)
 *     is not driven. An 0x25 entry's duty above 100 is 100 (nouveau's u8
 *     cast wraps it). From the highest point up a step up goes there at
 *     once. Trip mode
 *     has run on no card: the GTS 250s and the 8800 GT have none, public
 *     images of other G84 and G92 boards do (docs/plans/tesla.md section
 *     2), and test_therm checks it against nouveau's code by hand.
 * The modes (docs/history/plans/drivertab-plan.md T4, api.h NV50_FAN_*): AUTO
 * is the VBIOS's curve (nouveau's NVKM_THERM_CTRL_AUTO); FIXED is a user duty
 * as a floor under the curve, never below the VBIOS's minimum (nouveau's
 * MANUAL holds a duty whatever the temperature; ours does not); VBIOS
 * hands the fan back to the firmware's power-on setting: the PWM as init
 * found it, and no tick touches it (nouveau's NONE).
 * From source; verified on the GTS 250 as noted in docs/history/hardware-2026-12-13.md
 * (2026-11-06, and 2026-11-09 against nouveau's own register values,
 * ref/dumps/2026-11-10-nouveau-fan.txt).
 *
 * Not from nouveau: the polarity of PTHERM's thermal input 1
 * (therm_event_set_polarity below), for a VBIOS whose GPIO table makes
 * GPIO 9 an active-low THERM_EVENT_DETECT input but leaves the input's
 * polarity bit clear. The GeForce 8800 GT's 62.92.12.00.04 does, and its
 * core clock runs halved from POST on (docs/hw/8800gt.md "The halved core
 * clock").
 */
#include "nv50core/core.h"
#include "hw/nv50_regs_extra.h"

#define NV50_THERM_SANE_MAX   150     /* degrees C; above it the reading is not believed */
#define DCB_GPIO_FAN          0x09    /* nouveau include/nvkm/subdev/bios/gpio.h */
/* envytools nvbios/bios.h ENVY_BIOS_GPIO_THERM_EVENT_DETECT ("eg. ADT7473
 * THERM* input"); nouveau has no name for it */
#define DCB_GPIO_THERM_EVENT  0x11
#define DCB_GPIO_LOG_DIR_IN   0x02    /* nouveau include/nvkm/subdev/bios/gpio.h */
#define DCB_GPIO_LOG_VAL      0x01
/* PTHERM's registers (the sensor, the thermal inputs, the clock divider):
 * hw/nv50_regs_extra.h NV_PTHERM_* */

#define PCI_MIRROR_ROM_SHADOW 0x00088050u   /* PCI config 0x50 at 0x88000 (pci/g92.c cfg.addr) */
#define FUSE_ENABLE           0x00001084u   /* fuse/nv50.c */
#define FUSE_BASE             0x00021000u
#define PWM_DIVS(id)          (0x0000e114u + (u32)(id) * 8u)
#define PWM_DUTY(id)          (0x0000e118u + (u32)(id) * 8u)

/* ---------------------------------------------------------------- ROM */

static u8 rom8(const struct nv50_rom *r, u32 off)
{
    return off < r->size ? r->rd8(r->ctx, off) : 0;
}

static u32 rom16(const struct nv50_rom *r, u32 off)
{
    return (u32)rom8(r, off) | (u32)rom8(r, off + 1) << 8;
}

static u32 rom32(const struct nv50_rom *r, u32 off)
{
    return rom16(r, off) | rom16(r, off + 2) << 16;
}

/* bios/base.c: bit_offset = nvbios_findstr(data, size, "\xff\xb8""BIT", 5) */
static u32 bit_find(const struct nv50_rom *r)
{
    static const u8 sig[5] = { 0xff, 0xb8, 'B', 'I', 'T' };
    u32 i, j;
    for (i = 0; i + 5 <= r->size; i++) {
        for (j = 0; j < 5 && rom8(r, i + j) == sig[j]; j++)
            ;
        if (j == 5) return i;
    }
    return 0;
}

/* bios/bit.c bit_entry: entries from bit + 12, count at +10, size at +9 */
static nv_bool bit_entry(const struct nv50_rom *r, u32 bit, u8 id, u8 *ver, u32 *offset)
{
    u32 n = rom8(r, bit + 10), step = rom8(r, bit + 9), e = bit + 12;
    while (n--) {
        if (rom8(r, e) == id) {
            *ver = rom8(r, e + 1);
            *offset = rom16(r, e + 4);
            return NV_TRUE;
        }
        e += step;
    }
    return NV_FALSE;
}

/* bios/therm.c:159 duty_lut: a trip point's duty by its bits 15:12 */
static const u8 trip_duty_lut[16] = { 0, 0, 25, 0, 40, 0, 50, 0, 75, 0, 85, 0, 100, 0, 100, 0 };

/* Ours: the trip points in order of temperature (stable: of two at one
 * temperature the later stays the later, as nouveau's loop meets them),
 * then each duty at least the one below it, so that a hotter GPU never
 * gets a slower fan. nouveau takes the table as it comes: the last point
 * reached in the table's order wins, and a point's duty of 0 (an odd
 * index of duty_lut) gives min_duty. A table already in that shape is
 * unchanged. Returns the NV50_THERM_TRIP_* bits of what changed. */
static u32 trips_normalise(struct nv50_therm *t)
{
    struct nv50_therm_trip k;
    u32 i, j, how = 0;
    for (i = 1; i < t->ntrip; i++) {
        k = t->trip[i];
        for (j = i; j > 0 && t->trip[j - 1].temp > k.temp; j--) t->trip[j] = t->trip[j - 1];
        if (j != i) { t->trip[j] = k; how |= NV50_THERM_TRIP_SORTED; }
    }
    for (i = 1; i < t->ntrip; i++)
        if (t->trip[i].duty < t->trip[i - 1].duty) { t->trip[i].duty = t->trip[i - 1].duty; how |= NV50_THERM_TRIP_RAISED; }
    return how;
}

/* bios/therm.c therm_table + nvbios_therm_fan_parse (the fan part) */
static nv_bool parse_fan(const struct nv50_rom *r, struct nv50_therm *t)
{
    u32 bit = bit_find(r), p, therm, hdr, len, cnt, i, seen = 0;
    u8 ver;
    nv_bool linear = NV_FALSE, trip = NV_FALSE, range;
    if (!bit || !bit_entry(r, bit, 'P', &ver, &p)) return NV_FALSE;
    if (ver == 1) therm = rom32(r, p + 12);
    else if (ver == 2) therm = rom32(r, p + 16);
    else return NV_FALSE;
    if (!therm) return NV_FALSE;
    hdr = rom8(r, therm + 1);
    len = rom8(r, therm + 2);
    cnt = rom8(r, therm + 3);
    if (!len) return NV_FALSE;
    for (i = 0; i < cnt; i++) {
        u32 e = therm + hdr + i * len, v = rom16(r, e + 1);
        switch (rom8(r, e)) {
        case 0x22: t->min_duty = (u8)(v & 0xff); t->max_duty = (u8)(v >> 8); break;
        case 0x24:
            /* bios/therm.c:173-180: hysteresis in bits 3:0, the
             * temperature in 11:4, the duty by duty_lut[15:12]. nouveau
             * writes past its 10 points (NVKM_TEMP_FAN_TRIP_MAX): here
             * they are counted and the table refused below */
            trip = NV_TRUE;
            if (seen++ < NV50_THERM_TRIP_MAX) {
                struct nv50_therm_trip *tp = &t->trip[t->ntrip++];
                tp->hyst = (u8)(v & 0xfu);
                tp->temp = (u8)((v & 0xff0u) >> 4);
                tp->duty = trip_duty_lut[(v & 0xf000u) >> 12];
            }
            break;
        case 0x25:
            /* bios/therm.c:182-185: the last trip point's duty, the raw
             * value. nouveau indexes trip[-1] before the first point and
             * casts the duty to u8 at the clamp (fan.c:45: 300 % becomes
             * 44 %). Here an 0x25 before any point is ignored and a value
             * above 100 is 100 */
            if (seen && seen <= NV50_THERM_TRIP_MAX) {
                if (v > 100u) t->trip_fixed |= NV50_THERM_TRIP_CAPPED;
                t->trip[t->ntrip - 1].duty = (u8)(v > 100u ? 100u : v);
            }
            break;
        case 0x26: if (!t->pwm_freq) t->pwm_freq = v; break;
        case 0x3b: t->bump_ms = v; break;
        case 0x3c: t->slow_ms = v; break;
        case 0x46: linear = NV_TRUE; t->t_lo = rom8(r, e + 1); t->t_hi = rom8(r, e + 2); break;
        default: break;
        }
    }
    range = t->max_duty && t->max_duty <= 100 && t->min_duty <= t->max_duty;
    /* nouveau: fan_mode = the lowest of TRIP (0x24) and LINEAR (0x46) seen
     * (bios/therm.c:175, :197); TRIP < LINEAR, so a table with a trip
     * point runs trip mode whatever its linear entry says */
    if (!trip) return range && linear && t->t_lo < t->t_hi;
    if (seen > NV50_THERM_TRIP_MAX) {
        t->trip_refused = "more trip points than nouveau's 10";
        return NV_FALSE;
    }
    /* Ours: without an 0x22 entry nouveau runs 0-100 % (fan.c:187
     * nvkm_therm_fan_set_defaults), which stops the fan below the first
     * point, as a minimum of 0 does below */
    if (!range) {
        t->trip_refused = "no duty range of 1 to 100 % (entry 0x22) for the trip points";
        return NV_FALSE;
    }
    /* Ours: below the first point nouveau runs min_duty (duty 0 raised by
     * the clamp, fan.c:45); with min_duty 0 that stops the fan */
    if (!t->min_duty) {
        t->trip_refused = "a minimum duty of 0 % would stop the fan below the first trip point";
        return NV_FALSE;
    }
    t->trip_fixed |= trips_normalise(t);
    t->trip_mode = NV_TRUE;
    t->t_lo = t->trip[0].temp;
    t->t_hi = t->trip[t->ntrip - 1].temp;
    return NV_TRUE;
}

/* bios/dcb.c dcb_table + bios/gpio.c dcb_gpio_table: the GPIO table's
 * offset, 0 without one */
static u32 gpio_table(const struct nv50_rom *r, u8 *ver, u32 *hdr, u32 *cnt, u32 *len)
{
    u32 dcb = rom16(r, 0x36), g;
    u8 v;
    if (!dcb) return 0;
    v = rom8(r, dcb);
    if (v < 0x30 || v >= 0x42 || rom32(r, dcb + 6) != 0x4edcbdcbu) return 0;
    if (rom8(r, dcb + 1) < 0x0c) return 0;
    g = rom16(r, dcb + 0x0a);
    if (!g) return 0;
    v = rom8(r, g);
    if (v < 0x30 || v > 0x41) return 0;
    *ver = v;
    *hdr = rom8(r, g + 1);
    *cnt = rom8(r, g + 2);
    *len = rom8(r, g + 3);
    return g;
}

/* bios/gpio.c dcb_gpio_parse: one entry */
struct gpio_func {
    u32 line, func, log0, log1, param;
};

static void gpio_entry(const struct nv50_rom *r, u32 e, u8 ver, struct gpio_func *f)
{
    u32 info;
    if (ver < 0x40) {
        info = rom16(r, e);
        f->line = info & 0x1f; f->func = (info & 0x07e0) >> 5;
        f->log0 = (info & 0x1800) >> 11; f->log1 = (info & 0x6000) >> 13; f->param = (info >> 15) & 1;
    } else if (ver < 0x41) {
        info = rom32(r, e);
        f->line = info & 0x1f; f->func = (info & 0xff00) >> 8;
        f->log0 = (info & 0x18000000u) >> 27; f->log1 = (info & 0x60000000u) >> 29; f->param = info >> 31;
    } else {
        u32 info1;
        info = rom32(r, e);
        info1 = rom8(r, e + 4);
        f->line = info & 0x3f; f->func = (info & 0xff00) >> 8;
        f->log0 = (info1 & 0x30) >> 4; f->log1 = (info1 & 0xc0) >> 6; f->param = info >> 31;
    }
}

/* bios/gpio.c dcb_gpio_match(func, line 0xff): the first entry with that
 * function */
static nv_bool gpio_find(const struct nv50_rom *r, u32 func, struct gpio_func *f)
{
    u32 g, hdr, cnt, len, i;
    u8 ver;
    if (!(g = gpio_table(r, &ver, &hdr, &cnt, &len))) return NV_FALSE;
    for (i = 0; i < cnt; i++) {
        gpio_entry(r, g + hdr + i * len, ver, f);
        if (f->func == func) return NV_TRUE;
    }
    return NV_FALSE;
}

/* the fan: the first entry with func == DCB_GPIO_FAN */
static nv_bool parse_fan_gpio(const struct nv50_rom *r, struct nv50_therm *t)
{
    struct gpio_func f;
    if (!gpio_find(r, DCB_GPIO_FAN, &f)) return NV_FALSE;
    /* fanpwm.c nvkm_fanpwm_create: PWM only with param set (NvFanPWM
     * defaults to it); otherwise nouveau uses a toggle fan */
    if (!f.param) return NV_FALSE;
    t->line = f.line;
    t->invert = (f.log0 & 1) != 0;      /* fanpwm.c: duty = divs - duty when log[0] & 1 */
    return NV_TRUE;
}

int nv50_therm_event_parse(const struct nv50_rom *r, u32 *line, u32 *log0, u32 *log1)
{
    struct gpio_func f;
    if (rom16(r, 0) != 0xaa55u || !gpio_find(r, DCB_GPIO_THERM_EVENT, &f)) return 0;
    *line = f.line;
    *log0 = f.log0;
    *log1 = f.log1;
    return 1;
}

int nv50_therm_parse(const struct nv50_rom *r, struct nv50_therm *t)
{
    os_memset(t, 0, sizeof *t);
    t->last_trip = -1;
    if (rom16(r, 0) != 0xaa55u) return NV50_ERR_HW;
    if (!parse_fan_gpio(r, t) || !parse_fan(r, t)) return NV50_ERR_UNSUPP;
    /* therm/nv50.c pwm_info */
    if (t->line == 0x04) { t->ctrl = 0x00e100u; t->bit = 4; t->pwm = 0; }
    else if (t->line == 0x09) { t->ctrl = 0x00e100u; t->bit = 9; t->pwm = 1; }
    else if (t->line == 0x10) { t->ctrl = 0x00e28cu; t->bit = 0; t->pwm = 0; }
    else return NV50_ERR_UNSUPP;
    if (!t->bump_ms) t->bump_ms = 500;
    if (!t->slow_ms) t->slow_ms = 2000;
    return NV50_OK;
}

/* ---------------------------------------------------------------- PROM */

static u8 prom_rd8(void *ctx, u32 off)
{
    struct nv50_core *c = (struct nv50_core *)ctx;
    return (u8)(nv_rd32(c, NV_PROM + (off & ~3u)) >> ((off & 3u) * 8u));
}

/* ---------------------------------------------------------------- hardware */

/* therm/g84.c g84_temp_get: the sensor only when fuse 0x1a8 says 1 */
static int temp_get(struct nv50_core *c)
{
    u32 en, fuse, v;
    NV_SRC("subdev/fuse/nv50.c:35 nv50_fuse_read");
    en = nv_mask(c, FUSE_ENABLE, 0x800, 0x800);
    fuse = nv_rd32(c, FUSE_BASE + 0x1a8);
    nv_wr32(c, FUSE_ENABLE, en);
    if (fuse != 1) return -1;
    NV_SRC("subdev/therm/g84.c:35 g84_temp_get");
    v = nv_rd32(c, NV_PTHERM_SENSOR_TEMP);
    return v > NV50_THERM_SANE_MAX ? -1 : (int)v;
}

/* therm/g84.c g84_sensor_setup ("enable temperature reading for cards
 * with insane defaults"), for a VBIOS that leaves the sensor off: the
 * GeForce 8800 GT's 62.92.12.00.04 leaves 0x2000c bits 1:0 set and
 * 0x20400 reads 0 until they are cleared (docs/hw/8800gt.md "The 8800 GT's
 * fan controller"). nouveau makes the two writes on every card with the
 * fuse. Here only a sensor that reads 0 with those bits set gets them:
 * the GTS 250s come out of POST with a running sensor and see no new
 * register access. */
static int temp_get_or_enable_sensor(struct nv50_core *c)
{
    int t = temp_get(c);
    if (t != 0 || !(nv_rd32(c, NV_PTHERM_SENSOR_CFG1) & NV_PTHERM_SENSOR_CFG1_OFF)) return t;
    NV_SRC("subdev/therm/g84.c:41 g84_sensor_setup");
    nv_mask(c, NV_PTHERM_SENSOR_CFG0, 0x80008000u, 0x80000000u);
    nv_mask(c, NV_PTHERM_SENSOR_CFG1, 0x80000003u, 0x00000000u);
    os_sleep_us(20000);                 /* "wait for the temperature to stabilize" */
    t = temp_get(c);
    os_info("therm: the sensor was off (0x2000c bits 1:0), switched on as nouveau does: %d C", t);
    return t;
}

/* fanpwm.c nvkm_fanpwm_get over nv50_fan_pwm_get; -1 when the PWM is off */
static int duty_get(struct nv50_core *c, const struct nv50_therm *t, u32 *divs_out)
{
    u32 divs, duty;
    if (!(nv_rd32(c, t->ctrl) & (1u << t->bit))) return -1;
    divs = nv_rd32(c, PWM_DIVS(t->pwm));
    duty = nv_rd32(c, PWM_DUTY(t->pwm)) & 0x7fffffffu;
    if (divs_out) *divs_out = divs;
    if (!divs) return -1;
    if (duty > divs) divs = duty;
    if (t->invert) duty = divs - duty;
    /* rounded (nouveau truncates): 3033 of 4155 is the 73 % the VBIOS
     * means, and duty_set(73) gives 3034 back, not 2992 */
    return (int)((duty * 100u + divs / 2u) / divs);
}

/* fanpwm.c nvkm_fanpwm_set over nv50_fan_pwm_set + nv50_fan_pwm_ctrl */
static void duty_set(struct nv50_core *c, const struct nv50_therm *t, u32 percent)
{
    u32 duty = (t->divs * percent + 99u) / 100u;
    if (t->invert) duty = t->divs - duty;
    NV_SRC("subdev/therm/nv50.c:90 nv50_fan_pwm_set");
    nv_wr32(c, PWM_DIVS(t->pwm), t->divs);
    nv_wr32(c, PWM_DUTY(t->pwm), duty | 0x80000000u);
    NV_SRC("subdev/therm/nv50.c:61 nv50_fan_pwm_ctrl");
    nv_mask(c, t->ctrl, 0x00010001u << t->bit, 1u << t->bit);
}

/* therm/nv50.c nv50_fan_pwm_clock / bios pwm_freq, for a VBIOS that left
 * the PWM unprogrammed; 0 when it cannot be worked out (the crystal path) */
static u32 divs_from_freq(struct nv50_core *c, const struct nv50_therm *t)
{
    u32 clock;
    if (!t->pwm_freq || !(c->chipset > 0x50 && c->chipset < 0x94)) return 0;
    if (!(nv_rd32(c, 0x00c040) & 0x800000u)) return 0;
    clock = (100000000u >> (nv_rd32(c, 0x00410c) & 0xffu)) * 10u / 24u;
    return clock / t->pwm_freq;
}

/* therm/base.c nvkm_therm_compute_linear_duty */
static u32 linear_target(const struct nv50_therm *t, int temp)
{
    if (temp < 0) return t->max_duty;
    if ((u32)temp < t->t_lo) return t->min_duty;
    if ((u32)temp > t->t_hi) return t->max_duty;
    return t->min_duty + ((u32)temp - t->t_lo) * (t->max_duty - t->min_duty) / (t->t_hi - t->t_lo);
}

/* therm/base.c:37-67 nvkm_therm_update_trip: the trip point in force at
 * `temp` after `last`: the highest one reached, or `last` while the
 * temperature is at or below it but above it less its hysteresis (on the
 * way down). -1: none. Applied to its own result it gives that result
 * again, so THERM_GET's target is the tick's. */
static int trip_index(const struct nv50_therm *t, int temp, int last)
{
    int cur = -1, i;
    for (i = 0; i < (int)t->ntrip; i++)
        if (temp >= (int)t->trip[i].temp) cur = i;
    if (last >= 0 && last < (int)t->ntrip && temp <= (int)t->trip[last].temp &&
        temp > (int)t->trip[last].temp - (int)t->trip[last].hyst)
        cur = last;
    return cur;
}

/* The trip curve at `temp` with the point in force left as it is. No
 * point reached: nouveau's duty 0, which nvkm_fan_update (fan.c:45) raises
 * to min_duty; the parse refuses a min_duty of 0. No reading: max_duty
 * (nouveau takes the error code as a u8 temperature) */
static u32 trip_target(const struct nv50_therm *t, int temp)
{
    int cur;
    if (temp < 0) return t->max_duty;
    cur = trip_index(t, temp, t->last_trip);
    return cur < 0 ? t->min_duty : t->trip[cur].duty;
}

static u32 put_text(char *b, u32 at, u32 size, const char *s)
{
    while (*s && at + 1 < size) b[at++] = *s++;
    if (at < size) b[at] = 0;
    return at;
}

static u32 put_dec(char *b, u32 at, u32 size, u32 v)
{
    char d[10];
    u32 n = 0;
    do { d[n++] = (char)('0' + v % 10u); v /= 10u; } while (v && n < sizeof d);
    while (n && at + 1 < size) b[at++] = d[--n];
    if (at < size) b[at] = 0;
    return at;
}

void nv50_therm_trip_text(const struct nv50_therm *t, char *buf, u32 size)
{
    u32 i, n = 0;
    if (!size) return;
    buf[0] = 0;
    for (i = 0; i < t->ntrip && i < NV50_THERM_TRIP_MAX; i++) {
        if (i) n = put_text(buf, n, size, ", ");
        n = put_dec(buf, n, size, t->trip[i].temp);
        n = put_text(buf, n, size, " C ");
        n = put_dec(buf, n, size, t->trip[i].duty);
        n = put_text(buf, n, size, " %");
    }
    n = put_text(buf, n, size, " (hysteresis");
    for (i = 0; i < t->ntrip && i < NV50_THERM_TRIP_MAX; i++) {
        n = put_text(buf, n, size, " ");
        n = put_dec(buf, n, size, t->trip[i].hyst);
    }
    (void)put_text(buf, n, size, " C)");
}

u32 nv50_therm_clamp_fixed(const struct nv50_therm *t, u32 percent)
{
    if (percent < t->min_duty) return t->min_duty;
    if (percent > t->max_duty) return t->max_duty;
    return percent;
}

/* The curve clamped to min_duty..max_duty, as nvkm_fan_update (fan.c:45)
 * clamps any target */
u32 nv50_therm_target(const struct nv50_therm *t, int temp)
{
    u32 lin = t->trip_mode ? trip_target(t, temp) : linear_target(t, temp), f;
    if (lin < t->min_duty) lin = t->min_duty;
    if (lin > t->max_duty) lin = t->max_duty;
    switch (t->mode) {
    case NV50_FAN_VBIOS:
        return t->vbios_percent;
    case NV50_FAN_FIXED:
        f = nv50_therm_clamp_fixed(t, t->fixed);
        return f > lin ? f : lin;
    default:
        return lin;
    }
}

static const char *mode_name(u32 mode)
{
    return mode == NV50_FAN_FIXED ? "fixed" : mode == NV50_FAN_VBIOS ? "do not control" : "auto";
}

/* the curve's name for the mode's log line */
static const char *curve_name(const struct nv50_therm *t)
{
    return t->trip_mode ? "the VBIOS's trip points" : "the VBIOS's curve";
}

/* PROM with the ROM shadow off (shadowrom.c nvbios_prom_init), under
 * os_lock until rom_close; returns the shadow register to put back */
static u32 rom_open(struct nv50_core *c, struct nv50_rom *rom)
{
    u32 shadow;
    rom->rd8 = prom_rd8;
    rom->ctx = c;
    rom->size = 0x10000;
    os_lock();
    NV_SRC("subdev/bios/shadowrom.c:82 nvbios_prom_init -> pci/base.c:66 nvkm_pci_rom_shadow(false)");
    shadow = nv_rd32(c, PCI_MIRROR_ROM_SHADOW);
    nv_wr32(c, PCI_MIRROR_ROM_SHADOW, shadow & ~1u);
    if (prom_rd8(c, 0) == 0x55 && prom_rd8(c, 1) == 0xaa && prom_rd8(c, 2))
        rom->size = (u32)prom_rd8(c, 2) * 512u;
    return shadow;
}

static void rom_close(struct nv50_core *c, u32 shadow)
{
    NV_SRC("subdev/bios/shadowrom.c:61 nvbios_prom_fini -> nvkm_pci_rom_shadow(true)");
    nv_wr32(c, PCI_MIRROR_ROM_SHADOW, shadow);
    os_unlock();
}

/* PTHERM's thermal input 1 against the VBIOS's GPIO table. On G84 to G92
 * GPIO 9 is PTHERM's input 1 (envytools docs/hw/io/g80-gpio.rst "G84
 * GPIO NVIO specials"). With ENABLE_INPUT_1 (0x20004 bit 1) an asserted
 * input divides the core clock by FSRM_CFG_5's INPUT_1_DIV, and with
 * NEG_1 (0xe1f4 bit 4) clear PTHERM takes the high level as asserted. The
 * GeForce 8800 GT's VBIOS enables the input (init script 4) and gives the
 * line to THERM_EVENT_DETECT as an active-low input (the ADT7473's THERM
 * output), but leaves NEG_1 clear: the idle line halves the core clock
 * from POST on. With NEG_1 set the divider goes, and it comes back while
 * the line is low (GPIO 9 driven low through 0xe108 on the 8800 GT,
 * 2026-12-12), as the ADT7473 pulls it above its THERM limit. 0xe1f4's
 * STATE_1 is the line's level, CTRL_0's INPUT_1_STATE the input after
 * the polarity. The driver sets NEG_1 only in the state measured on the
 * 8800 GT: input 1 enabled, NEG_1 clear, the line high (STATE_1) and the
 * divider active. With the line low (a board whose line idles low, or a
 * hot ADT7473) NEG_1 would assert the input and switch the divider on, so
 * the bit stays clear. If the divider is still active after the write, it
 * has another cause: 0xe1f4 is put back and a warning logged. A board
 * without the GPIO entry (the GTS 250s) sees no access here; another line
 * or level is logged and left alone, since only input 1 on GPIO 9 is
 * measured (docs/hw/8800gt.md "The halved core clock"). */
static void therm_event_set_polarity(struct nv50_core *c, u32 line, u32 log0, u32 log1)
{
    u32 en, in, st, now;
    if (log0 != (DCB_GPIO_LOG_DIR_IN | DCB_GPIO_LOG_VAL) || log1 != DCB_GPIO_LOG_DIR_IN) {
        os_info("therm: THERM_EVENT_DETECT on GPIO %u is no active-low input (levels %u/%u); PTHERM left as the "
                "VBIOS set it", line, log0, log1);
        return;
    }
    if (line != 9 || c->chipset < 0x84 || c->chipset >= 0x94) {
        os_warn("therm: THERM_EVENT_DETECT on GPIO %u of NV%x: only GPIO 9 as PTHERM's input 1 on G84-G92 is known; "
                "PTHERM left as the VBIOS set it", line, c->chipset);
        return;
    }
    os_lock();
    NV_SRC("ours: therm.c therm_event_set_polarity (rnndb pm/ptherm.xml CTRL_1, FSRM_STATUS; io/pnvio.xml PTHERM_INPUT)");
    en = nv_rd32(c, NV_PTHERM_CTRL_1);
    in = nv_rd32(c, NV_PNVIO_PTHERM_INPUT);
    st = nv_rd32(c, NV_PTHERM_FSRM_STATUS);
    if (!(en & NV_PTHERM_CTRL_1_ENABLE_INPUT_1) || (in & NV_PNVIO_PTHERM_INPUT_NEG_1)) {
        os_unlock();
        os_info("therm: GPIO 9 (THERM_EVENT_DETECT, active low) is PTHERM's input 1: %s (0x20004 %08x, 0xe1f4 %08x, "
                "0x20048 %08x)", (en & NV_PTHERM_CTRL_1_ENABLE_INPUT_1) ? "its polarity is already set" : "not enabled", en, in, st);
        return;
    }
    if (!(in & NV_PNVIO_PTHERM_INPUT_STATE_1) || !(st & NV_PTHERM_FSRM_STATUS_DIV_ACTIVE)) {
        os_unlock();
        os_warn("therm: GPIO 9 (THERM_EVENT_DETECT, active low) is PTHERM's input 1, enabled with its polarity bit "
                "clear, but %s (0x20004 %08x, 0xe1f4 %08x, 0x20048 %08x): NEG_1 left clear",
                !(in & NV_PNVIO_PTHERM_INPUT_STATE_1) ? "the line is low" : "no divider is active", en, in, st);
        return;
    }
    nv_wr32(c, NV_PNVIO_PTHERM_INPUT, in | NV_PNVIO_PTHERM_INPUT_NEG_1);
    os_unlock();
    os_sleep_us(1000);
    now = nv_rd32(c, NV_PTHERM_FSRM_STATUS);
    if (now & NV_PTHERM_FSRM_STATUS_DIV_ACTIVE) {
        os_lock();
        nv_wr32(c, NV_PNVIO_PTHERM_INPUT, in);
        os_unlock();
        os_warn("therm: GPIO 9 (THERM_EVENT_DETECT, active low) is PTHERM's input 1: NEG_1 set (0xe1f4 %08x, 0x20048 "
                "%08x before), THE CORE CLOCK IS STILL DIVIDED (0x20048 %08x): the divider has another cause, 0xe1f4 "
                "put back to %08x", in, st, now, nv_rd32(c, NV_PNVIO_PTHERM_INPUT));
        return;
    }
    os_info("therm: GPIO 9 (THERM_EVENT_DETECT, active low) is PTHERM's input 1, enabled (0x20004 %08x) with its "
            "polarity bit clear (0xe1f4 %08x, 0x20048 %08x, the core clock divided): NEG_1 set, 0xe1f4 %08x, "
            "0x20048 %08x, no divider", en, in, st, nv_rd32(c, NV_PNVIO_PTHERM_INPUT), now);
}

void nv50_therm_event_init(struct nv50_core *c)
{
    struct nv50_rom rom;
    u32 shadow, line = 0, log0 = 0, log1 = 0;
    int found;
    shadow = rom_open(c, &rom);
    found = nv50_therm_event_parse(&rom, &line, &log0, &log1);
    rom_close(c, shadow);
    if (found) therm_event_set_polarity(c, line, log0, log1);
}

int nv50_therm_init(struct nv50_core *c)
{
    struct nv50_therm *t = &c->therm;
    struct nv50_rom rom;
    u32 shadow, divs = 0, line = 0, log0 = 0, log1 = 0;
    int r, now, event;

    os_memset(t, 0, sizeof *t);
    shadow = rom_open(c, &rom);
    r = nv50_therm_parse(&rom, t);
    event = nv50_therm_event_parse(&rom, &line, &log0, &log1);
    rom_close(c, shadow);
    if (event) therm_event_set_polarity(c, line, log0, log1);
    if (r != NV50_OK) {
        /* no fan of ours, but THERM_GET still reports the temperature */
        t->temp = temp_get_or_enable_sensor(c);
        if (t->trip_refused)
            os_warn("therm: a PWM fan on GPIO %u with trip points the driver does not drive: %s", t->line, t->trip_refused);
        os_warn("therm: no PWM fan in linear mode in the VBIOS (%d); fan left as the VBIOS set it", r);
        return r;
    }
    now = duty_get(c, t, &divs);
    if (now >= 0) {
        t->vbios_pwm = NV_TRUE;
        t->vbios_divs = divs;
        t->vbios_duty = nv_rd32(c, PWM_DUTY(t->pwm)) & 0x7fffffffu;
    }
    t->divs = divs ? divs : divs_from_freq(c, t);
    if (!t->divs) {
        os_warn("therm: fan PWM period unknown; fan left as the VBIOS set it");
        return NV50_ERR_UNSUPP;
    }
    t->temp = temp_get_or_enable_sensor(c);
    if (t->temp < 0) {
        os_warn("therm: no temperature sensor (fuse 0x1a8); fan left as the VBIOS set it");
        return NV50_ERR_UNSUPP;
    }
    t->percent = now >= 0 ? (u32)now : t->max_duty;
    /* VBIOS mode without a PWM to give back: max, the safe side */
    t->vbios_percent = now >= 0 ? (u32)now : t->max_duty;
    t->mode = NV50_FAN_AUTO;
    t->fixed = nv50_therm_clamp_fixed(t, 50);
    t->target = t->percent;
    t->ok = NV_TRUE;
    if (!t->trip_mode) {
        os_info("therm: %d C; fan on GPIO %u (PWM %u%s, period %u), %u %% now; linear %u-%u %% over %u-%u C, "
                "steps every %u ms up, %u ms down", t->temp, t->line, t->pwm, t->invert ? ", inverted" : "", t->divs,
                t->percent, t->min_duty, t->max_duty, t->t_lo, t->t_hi, t->bump_ms, t->slow_ms);
        return NV50_OK;
    }
    {
        char pts[NV50_THERM_TRIP_MAX * 16 + 48];
        nv50_therm_trip_text(t, pts, sizeof pts);
        /* two lines: the VxD's log cuts a line at 254 characters */
        os_info("therm: %d C; fan on GPIO %u (PWM %u%s, period %u), %u %% now; trip mode (nouveau's: the VBIOS's "
                "table has trip points) %u-%u %%, steps every %u ms up, %u ms down", t->temp, t->line, t->pwm,
                t->invert ? ", inverted" : "", t->divs, t->percent, t->min_duty, t->max_duty, t->bump_ms, t->slow_ms);
        os_info("therm: trip points %s", pts);
        if (t->trip_fixed)
            os_warn("therm: the VBIOS's trip points as the driver runs them:%s%s%s",
                    (t->trip_fixed & NV50_THERM_TRIP_SORTED) ? " sorted by temperature;" : "",
                    (t->trip_fixed & NV50_THERM_TRIP_RAISED) ? " a duty below the point under it raised to that one's;" : "",
                    (t->trip_fixed & NV50_THERM_TRIP_CAPPED) ? " a duty above 100 % taken as 100 %;" : "");
    }
    return NV50_OK;
}

/* In VBIOS mode the fan already runs as the firmware set it and nobody
 * ticks: left alone. */
void nv50_therm_safe(struct nv50_core *c)
{
    struct nv50_therm *t = &c->therm;
    if (!t->ok) return;
    if (t->mode != NV50_FAN_VBIOS) {
        os_lock();
        duty_set(c, t, t->max_duty);
        os_unlock();
        t->percent = t->max_duty;
    }
    t->ok = NV_FALSE;
}

void nv50_therm_set_mode(struct nv50_core *c, u32 mode, u32 fixed)
{
    struct nv50_therm *t = &c->therm;
    u32 was = t->mode, f;
    if (mode > NV50_FAN_VBIOS) mode = NV50_FAN_AUTO;
    f = nv50_therm_clamp_fixed(t, fixed);
    t->mode = mode;
    t->fixed = f;
    if (!t->ok) return;
    t->settle = NV_TRUE;
    if (mode == NV50_FAN_VBIOS) {
        if (was != NV50_FAN_VBIOS) {
            os_lock();
            if (t->vbios_pwm) {
                NV_SRC("subdev/therm/nv50.c:90 nv50_fan_pwm_set (the values init found)");
                nv_wr32(c, PWM_DIVS(t->pwm), t->vbios_divs);
                nv_wr32(c, PWM_DUTY(t->pwm), t->vbios_duty | 0x80000000u);
                nv_mask(c, t->ctrl, 0x00010001u << t->bit, 1u << t->bit);
            } else {
                duty_set(c, t, t->vbios_percent);
            }
            os_unlock();
        }
        t->percent = t->target = t->vbios_percent;
        t->settle = NV_FALSE;
        os_info("therm: fan mode do not control: the PWM as the VBIOS left it, %u %% (period %u, duty %u), not driven "
                "from now on", t->vbios_percent, t->vbios_divs, t->vbios_duty);
        return;
    }
    if (was == NV50_FAN_VBIOS) t->since_ms = t->bump_ms > t->slow_ms ? t->bump_ms : t->slow_ms;  /* the first step at once */
    if (mode == NV50_FAN_FIXED)
        os_info("therm: fan mode fixed %u %%%s: a floor under %s (%u-%u %% over %u-%u C)", f,
                f != fixed ? " (clamped to the VBIOS's range)" : "", t->trip_mode ? "the trip points" : "the curve",
                t->min_duty, t->max_duty, t->t_lo, t->t_hi);
    else
        os_info("therm: fan mode auto: %s, %u-%u %% over %u-%u C", curve_name(t), t->min_duty, t->max_duty, t->t_lo,
                t->t_hi);
}

void nv50_therm_info(struct nv50_core *c, struct nv50_therm_info_out *o)
{
    struct nv50_therm *t = &c->therm;
    int temp;
    os_memset(o, 0, sizeof *o);
    os_lock();
    temp = temp_get(c);
    os_unlock();
    o->temp = temp < 0 ? NV50_THERM_NOTEMP : (u32)temp;
    o->mode = t->mode;
    if (!t->ok) return;
    o->ok = 1;
    o->duty = t->percent;
    o->target = nv50_therm_target(t, temp);
    o->fixed = t->fixed;
    o->vbios_duty = t->vbios_percent;
    o->min_duty = t->min_duty;
    o->max_duty = t->max_duty;
    o->t_lo = t->t_lo;
    o->t_hi = t->t_hi;
}

/* therm/fan.c nvkm_fan_update, called every `ms`: 3 % toward the target
 * per bump period (up) or slow-down period (down); straight to max at the
 * top of the range or without a reading (trip mode: up to the highest
 * point's duty at once from that point on). */
void nv50_therm_tick(struct nv50_core *c, u32 ms)
{
    struct nv50_therm *t = &c->therm;
    u32 target, step;
    if (!t->ok || t->mode == NV50_FAN_VBIOS) return;
    os_lock();                          /* the fuse read is a read-modify-write of 0x1084 */
    t->temp = temp_get(c);
    os_unlock();
    /* trip mode: the point in force moves with the reading (nouveau's
     * therm->last_trip = cur_trip); without a reading it stays */
    if (t->trip_mode && t->temp >= 0) t->last_trip = trip_index(t, t->temp, t->last_trip);
    target = nv50_therm_target(t, t->temp);
    t->target = target;
    t->since_ms += ms;
    t->log_ms += ms;
    step = t->percent;
    /* at the top: linear mode goes to max_duty at once; trip mode from its
     * highest point up goes to that point's duty at once when it is a
     * step up (down it ramps as below) */
    if (t->temp < 0 || ((u32)t->temp >= t->t_hi && (!t->trip_mode || target > t->percent))) step = target;
    else if (target > t->percent && t->since_ms >= t->bump_ms) step = t->percent + 3 < target ? t->percent + 3 : target;
    else if (target < t->percent && t->since_ms >= t->slow_ms) step = t->percent > target + 3 ? t->percent - 3 : target;
    if (step != t->percent || !t->written) {
        os_lock();
        duty_set(c, t, step);
        os_unlock();
        t->percent = step;
        t->since_ms = 0;
        t->written = NV_TRUE;
    }
    if (t->log_ms >= 60000u || (t->settle && t->percent == target)) {
        t->log_ms = 0;
        if (t->trip_mode) {
            char at[40];
            u32 n = put_text(at, 0, sizeof at, t->last_trip < 0 ? "below the trip points" : "trip point ");
            if (t->last_trip >= 0) (void)put_text(at, put_dec(at, n, sizeof at, t->trip[t->last_trip].temp), sizeof at, " C");
            if (t->mode == NV50_FAN_FIXED)
                os_info("therm: %d C, fan %u %% (target %u %%, fixed %u %%, %s%s)", t->temp, t->percent, target, t->fixed,
                        at, t->settle ? ", reached" : "");
            else
                os_info("therm: %d C, fan %u %% (target %u %%, %s, %s%s)", t->temp, t->percent, target,
                        mode_name(t->mode), at, t->settle ? ", reached" : "");
        } else if (t->mode == NV50_FAN_FIXED)
            os_info("therm: %d C, fan %u %% (target %u %%, fixed %u %%%s)", t->temp, t->percent, target, t->fixed,
                    t->settle ? ", reached" : "");
        else
            os_info("therm: %d C, fan %u %% (target %u %%, %s%s)", t->temp, t->percent, target, mode_name(t->mode),
                    t->settle ? ", reached" : "");
        t->settle = NV_FALSE;
    }
}
