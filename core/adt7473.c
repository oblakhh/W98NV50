/* SPDX-License-Identifier: MIT */
/* adt7473.c - see adt7473.h. The conversions follow Linux
 * drivers/hwmon/adt7475.c (reg2temp, tach2rpm, autorange_table,
 * adt7475_read_pwm). */
#include "nv50core/core.h"
#include "disp/i2c.h"
#include "adt7473.h"

#define R(reg)  regs[(reg) - NV50_ADT7473_REG_LO]

/* adt7475.c reg2temp on the 10-bit reading (8 bits and two extension bits) */
static s32 temp_mc(nv_bool twos, u32 reg10)
{
    if (twos) return reg10 >= 512u ? ((s32)reg10 - 1024) * 250 : (s32)reg10 * 250;
    return ((s32)reg10 - 256) * 250;
}

static s32 temp_c(nv_bool twos, u8 reg) { return temp_mc(twos, (u32)reg << 2) / 1000; }

u32 nv50_adt7473_percent(u8 pwm) { return ((u32)pwm * 100u + 127u) / 255u; }

void nv50_adt7473_decode(const u8 *regs, struct nv50_adt7473_state *o)
{
    /* adt7475.c autorange_table, millidegrees */
    static const u16 range[16] = { 2000, 2500, 3330, 4000, 5000, 6670, 8000, 10000,
                                   13330, 16000, 20000, 26670, 32000, 40000, 53330, 0 };
    u32 tach, ext2 = R(0x77), ch, r;
    os_memset(o, 0, sizeof *o);
    o->devid = R(0x3d);
    o->vendid = R(0x3e);
    o->rev = R(0x3f);
    o->twos = (R(0x7c) & 0x01) != 0;
    o->started = (R(0x40) & 0x01) != 0;
    /* extended resolution 2 (0x77): remote 1 in bits 3:2, local 5:4, remote 2 7:6 */
    o->temp_remote1 = temp_mc(o->twos, ((u32)R(0x25) << 2) | ((ext2 >> 2) & 3u));
    o->temp_local   = temp_mc(o->twos, ((u32)R(0x26) << 2) | ((ext2 >> 4) & 3u));
    o->temp_remote2 = temp_mc(o->twos, ((u32)R(0x27) << 2) | ((ext2 >> 6) & 3u));
    tach = (u32)R(0x28) | (u32)R(0x29) << 8;
    o->rpm = (tach == 0 || tach == 0xffffu) ? 0 : 90000u * 60u / tach;
    o->pwm = R(0x30);
    o->pwm_max = R(0x38);
    o->pwm_min = R(0x64);
    o->behaviour = (u8)(R(0x5c) >> 5);
    o->pwm_invert = (R(0x5c) & 0x10) != 0;
    /* the channel that steers PWM1: its Tmin and range. The mixed modes
     * (5, 6) and the fixed ones show remote 1's. */
    ch = o->behaviour == NV50_ADT7473_BHVR_LOCAL ? 1u : o->behaviour == NV50_ADT7473_BHVR_REMOTE2 ? 2u : 0u;
    o->tmin = temp_c(o->twos, R(0x67 + ch));
    r = R(0x5f + ch) >> 4;
    o->range_mc = r == 15u ? 80000u : range[r];
    o->therm = temp_c(o->twos, R(0x6a));
    o->status1 = R(0x41);
    o->status2 = R(0x42);
}

int nv50_adt7473_read(struct nv50_i2c_bus *bus, u8 addr, u8 *regs)
{
    /* adt7475.c adt7475_update_measure: the two extended-resolution
     * registers first, the readings they belong to after them (the chip
     * holds a reading still from the one read to the other) */
    u32 i, n;
    for (n = 0; n < NV50_ADT7473_REGS; n++) {
        u8 reg;
        i = n < 2u ? 0x76u - NV50_ADT7473_REG_LO + n : n - 2u;
        if (n >= 2u && i >= 0x76u - NV50_ADT7473_REG_LO) i += 2u;
        reg = (u8)(NV50_ADT7473_REG_LO + i);
        if (nv50_i2c_bus_write_read(bus, addr, &reg, 1, &regs[i], 1)) return -1;
    }
    return 0;
}
