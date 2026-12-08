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
 *                  VBIOS's linear mode), therm/fan.c nvkm_fan_update
 *                  (3 % steps, bump and slow-down periods from the VBIOS)
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Why (owner, 2026-11-03): the VBIOS leaves the fan at a fixed duty (73 %
 * on the GTS 250, docs/hw/history.md 2026-11-06) and nothing under Win98
 * ever changes it. Differences from nouveau, all on the safe side:
 *   - the PWM period is the one the VBIOS programmed (nouveau computes
 *     pwm_clock / pwm_freq, 4166 against the VBIOS's 4155 on this card);
 *     nouveau's formula only when the VBIOS left none;
 *   - the sensor is used as the VBIOS set it up (g84_sensor_setup's writes
 *     to 0x20008/0x2000c are not made; it reads sane values as it is);
 *   - only the linear mode is driven; a VBIOS with trip points or no fan
 *     table, an unknown PWM line, a missing sensor or a reading above
 *     NV50_THERM_SANE_MAX leave the fan alone (or at max_duty);
 *   - at or above the linear range's top the duty goes to max at once.
 * The modes (docs/history/plans/drivertab-plan.md T4, api.h NV50_FAN_*): AUTO
 * is the linear curve (nouveau's NVKM_THERM_CTRL_AUTO); FIXED is a user duty
 * as a floor under the curve, never below the VBIOS's minimum (nouveau's
 * MANUAL holds a duty whatever the temperature; ours does not); VBIOS
 * hands the fan back to the firmware's power-on setting: the PWM as init
 * found it, and no tick touches it (nouveau's NONE).
 * From source; verified on the GTS 250 as noted in docs/hw/history.md
 * (2026-11-06, and 2026-11-09 against nouveau's own register values,
 * ref/dumps/2026-11-10-nouveau-fan.txt).
 */
#include "nv50core/core.h"
#include "hw/nv50_regs_extra.h"

#define NV50_THERM_SANE_MAX   150     /* degrees C; above it the reading is not believed */
#define DCB_GPIO_FAN          0x09    /* nouveau include/nvkm/subdev/bios/gpio.h */

#define PCI_MIRROR_ROM_SHADOW 0x00088050u   /* PCI config 0x50 at 0x88000 (pci/g92.c cfg.addr) */
#define FUSE_ENABLE           0x00001084u   /* fuse/nv50.c */
#define FUSE_BASE             0x00021000u
#define THERM_SENSOR_G84      0x00020400u   /* therm/g84.c */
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

/* bios/therm.c therm_table + nvbios_therm_fan_parse (the fan part) */
static nv_bool parse_fan(const struct nv50_rom *r, struct nv50_therm *t)
{
    u32 bit = bit_find(r), p, therm, hdr, len, cnt, i;
    u8 ver;
    nv_bool linear = NV_FALSE, trip = NV_FALSE;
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
        case 0x24: trip = NV_TRUE; break;
        case 0x26: if (!t->pwm_freq) t->pwm_freq = v; break;
        case 0x3b: t->bump_ms = v; break;
        case 0x3c: t->slow_ms = v; break;
        case 0x46: linear = NV_TRUE; t->t_lo = rom8(r, e + 1); t->t_hi = rom8(r, e + 2); break;
        default: break;
        }
    }
    /* nouveau: fan_mode = the lowest of TRIP (0x24) and LINEAR (0x46) seen;
     * TRIP < LINEAR, so a table with trip points runs trip mode. Not ported. */
    if (trip || !linear) return NV_FALSE;
    return t->max_duty && t->max_duty <= 100 && t->min_duty <= t->max_duty && t->t_lo < t->t_hi;
}

/* bios/dcb.c dcb_table + bios/gpio.c dcb_gpio_table/dcb_gpio_parse, the
 * first entry with func == DCB_GPIO_FAN (dcb_gpio_match, line 0xff) */
static nv_bool parse_fan_gpio(const struct nv50_rom *r, struct nv50_therm *t)
{
    u32 dcb = rom16(r, 0x36), g, hdr, cnt, len, i;
    u8 ver;
    if (!dcb) return NV_FALSE;
    ver = rom8(r, dcb);
    if (ver < 0x30 || ver >= 0x42 || rom32(r, dcb + 6) != 0x4edcbdcbu) return NV_FALSE;
    if (rom8(r, dcb + 1) < 0x0c) return NV_FALSE;
    g = rom16(r, dcb + 0x0a);
    if (!g) return NV_FALSE;
    ver = rom8(r, g);
    if (ver < 0x30 || ver > 0x41) return NV_FALSE;
    hdr = rom8(r, g + 1);
    cnt = rom8(r, g + 2);
    len = rom8(r, g + 3);
    for (i = 0; i < cnt; i++) {
        u32 e = g + hdr + i * len, info, line, func, log0, param;
        if (ver < 0x40) {
            info = rom16(r, e);
            line = info & 0x1f; func = (info & 0x07e0) >> 5; log0 = (info & 0x1800) >> 11; param = (info >> 15) & 1;
        } else if (ver < 0x41) {
            info = rom32(r, e);
            line = info & 0x1f; func = (info & 0xff00) >> 8; log0 = (info & 0x18000000u) >> 27; param = info >> 31;
        } else {
            info = rom32(r, e);
            line = info & 0x3f; func = (info & 0xff00) >> 8; log0 = (rom8(r, e + 4) & 0x30) >> 4; param = info >> 31;
        }
        if (func != DCB_GPIO_FAN) continue;
        /* fanpwm.c nvkm_fanpwm_create: PWM only with param set (NvFanPWM
         * defaults to it); otherwise nouveau uses a toggle fan */
        if (!param) return NV_FALSE;
        t->line = line;
        t->invert = (log0 & 1) != 0;    /* fanpwm.c: duty = divs - duty when log[0] & 1 */
        return NV_TRUE;
    }
    return NV_FALSE;
}

int nv50_therm_parse(const struct nv50_rom *r, struct nv50_therm *t)
{
    os_memset(t, 0, sizeof *t);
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
    v = nv_rd32(c, THERM_SENSOR_G84);
    return v > NV50_THERM_SANE_MAX ? -1 : (int)v;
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

u32 nv50_therm_clamp_fixed(const struct nv50_therm *t, u32 percent)
{
    if (percent < t->min_duty) return t->min_duty;
    if (percent > t->max_duty) return t->max_duty;
    return percent;
}

u32 nv50_therm_target(const struct nv50_therm *t, int temp)
{
    u32 lin = linear_target(t, temp), f;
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

int nv50_therm_init(struct nv50_core *c)
{
    struct nv50_therm *t = &c->therm;
    struct nv50_rom rom;
    u32 shadow, divs = 0;
    int r, now;

    os_memset(t, 0, sizeof *t);
    rom.rd8 = prom_rd8;
    rom.ctx = c;
    rom.size = 0x10000;
    os_lock();
    NV_SRC("subdev/bios/shadowrom.c:82 nvbios_prom_init -> pci/base.c:66 nvkm_pci_rom_shadow(false)");
    shadow = nv_rd32(c, PCI_MIRROR_ROM_SHADOW);
    nv_wr32(c, PCI_MIRROR_ROM_SHADOW, shadow & ~1u);
    if (prom_rd8(c, 0) == 0x55 && prom_rd8(c, 1) == 0xaa && prom_rd8(c, 2))
        rom.size = (u32)prom_rd8(c, 2) * 512u;
    r = nv50_therm_parse(&rom, t);
    NV_SRC("subdev/bios/shadowrom.c:61 nvbios_prom_fini -> nvkm_pci_rom_shadow(true)");
    nv_wr32(c, PCI_MIRROR_ROM_SHADOW, shadow);
    os_unlock();
    if (r != NV50_OK) {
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
    t->temp = temp_get(c);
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
    os_info("therm: %d C; fan on GPIO %u (PWM %u%s, period %u), %u %% now; linear %u-%u %% over %u-%u C, "
            "steps every %u ms up, %u ms down", t->temp, t->line, t->pwm, t->invert ? ", inverted" : "", t->divs,
            t->percent, t->min_duty, t->max_duty, t->t_lo, t->t_hi, t->bump_ms, t->slow_ms);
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
        os_info("therm: fan mode fixed %u %%%s: a floor under the curve (%u-%u %% over %u-%u C)", f,
                f != fixed ? " (clamped to the VBIOS's range)" : "", t->min_duty, t->max_duty, t->t_lo, t->t_hi);
    else
        os_info("therm: fan mode auto: the VBIOS's curve, %u-%u %% over %u-%u C", t->min_duty, t->max_duty, t->t_lo, t->t_hi);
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
 * top of the range or without a reading. */
void nv50_therm_tick(struct nv50_core *c, u32 ms)
{
    struct nv50_therm *t = &c->therm;
    u32 target, step;
    if (!t->ok || t->mode == NV50_FAN_VBIOS) return;
    os_lock();                          /* the fuse read is a read-modify-write of 0x1084 */
    t->temp = temp_get(c);
    os_unlock();
    target = nv50_therm_target(t, t->temp);
    t->target = target;
    t->since_ms += ms;
    t->log_ms += ms;
    step = t->percent;
    if (t->temp < 0 || (u32)t->temp >= t->t_hi) step = target;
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
        if (t->mode == NV50_FAN_FIXED)
            os_info("therm: %d C, fan %u %% (target %u %%, fixed %u %%%s)", t->temp, t->percent, target, t->fixed,
                    t->settle ? ", reached" : "");
        else
            os_info("therm: %d C, fan %u %% (target %u %%, %s%s)", t->temp, t->percent, target, mode_name(t->mode),
                    t->settle ? ", reached" : "");
        t->settle = NV_FALSE;
    }
}
