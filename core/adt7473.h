/* SPDX-License-Identifier: MIT */
/*
 * adt7473.h - the Analog Devices ADT7473 fan controller and temperature
 * monitor some G92 boards carry on the primary I2C port (the GeForce 8800
 * GT's reference board: docs/hw/8800gt.md "The 8800 GT's fan controller").
 * The VBIOS names it in the DCB's external-device table (nouveau
 * bios/extdev.c, type 0x70) and programs it from an init script; this
 * code only reads it. Registers as Linux drivers/hwmon/adt7475.c has
 * them.
 */
#ifndef NV50_ADT7473_H
#define NV50_ADT7473_H

#include "nv50core/types.h"

struct nv50_i2c_bus;

#define NV50_ADT7473_REG_LO     0x20u   /* the block nv50_adt7473_read fetches */
#define NV50_ADT7473_REG_HI     0x7fu
#define NV50_ADT7473_REGS       (NV50_ADT7473_REG_HI - NV50_ADT7473_REG_LO + 1u)

#define NV50_ADT7473_DEVID      0x73u   /* register 0x3d */
#define NV50_ADT7473_VENDID     0x41u   /* register 0x3e */

/* the three bits 7:5 of a PWM configuration register (adt7475.c
 * hw_set_pwm, adt7475_read_pwm) */
#define NV50_ADT7473_BHVR_REMOTE1   0u  /* automatic, by the remote 1 diode */
#define NV50_ADT7473_BHVR_LOCAL     1u
#define NV50_ADT7473_BHVR_REMOTE2   2u
#define NV50_ADT7473_BHVR_FULL      3u  /* full speed: the chip's power-on state */
#define NV50_ADT7473_BHVR_OFF       4u
#define NV50_ADT7473_BHVR_MANUAL    7u

struct nv50_adt7473_state {
    u8 devid, vendid, rev;
    nv_bool twos;               /* configuration 5 bit 0: two's complement, else offset 64 */
    nv_bool started;            /* configuration 1 bit 0: the chip monitors */
    s32 temp_remote1;           /* millidegrees C, 250 steps (adt7475.c reg2temp) */
    s32 temp_local, temp_remote2;
    u32 rpm;                    /* TACH1, 0: no pulses counted (adt7475.c tach2rpm) */
    u8 pwm;                     /* PWM1's duty now, of 255 */
    u8 pwm_min, pwm_max;        /* the automatic mode's lowest and highest duty, of 255 */
    u8 behaviour;               /* NV50_ADT7473_BHVR_* of PWM1 */
    nv_bool pwm_invert;         /* PWM1 configuration bit 4 */
    s32 tmin;                   /* degrees C: below it PWM1 stays at pwm_min (the PWM1 channel's diode) */
    u32 range_mc;               /* millidegrees C from tmin to full duty at pwm_min 33 % (adt7475.c autorange_table) */
    s32 therm;                  /* degrees C: the remote 1 THERM limit, every fan to full speed above it */
    u8 status1, status2;
};

/* The decode alone: regs[i] is register NV50_ADT7473_REG_LO + i. */
void nv50_adt7473_decode(const u8 *regs, struct nv50_adt7473_state *out);
/* PWM duty of 255 as a rounded percentage */
u32  nv50_adt7473_percent(u8 pwm);
/* Reads registers 0x20-0x7f, one SMBus read-byte each (the chip's address
 * pointer does not advance over a block), into regs[NV50_ADT7473_REGS].
 * 0, or -1 when the chip does not answer. Nothing is written to the chip. */
int  nv50_adt7473_read(struct nv50_i2c_bus *bus, u8 addr, u8 *regs);

#endif
