/* SPDX-License-Identifier: MIT */
/* test_adt7473.c - the ADT7473 decode (core/adt7473.c) on the registers
 * read from the GeForce 8800 GT's chip after the VBIOS's init script has
 * programmed it (nv50tool fanctl, 2026-12-12; docs/hw/8800gt.md "The 8800
 * GT's fan controller"), the two temperature formats, and the read over a
 * port nothing answers on. */
#include "testcore.h"
#include "bios/bios.h"
#include "disp/i2c.h"
#include "adt7473.h"

/* registers 0x20-0x7f as read from the card */
static const u8 card[NV50_ADT7473_REGS] = {
    0x00, 0xff, 0xc0, 0x00, 0x00, 0x71, 0x6b, 0x71, 0x6a, 0x0c, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0x4c, 0xff, 0x00, 0x9a, 0x62, 0xa4, 0x20, 0x00, 0xff, 0xff, 0xff, 0x00, 0x00, 0x73, 0x41, 0x69,
    0x45, 0xd0, 0x10, 0x1f, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x90, 0xa4,
    0x54, 0x7c, 0x90, 0xa9, 0xff, 0xff, 0xff, 0xff, 0x00, 0x80, 0xff, 0xff, 0x02, 0x60, 0x80, 0xc8,
    0xcc, 0xcc, 0x20, 0x00, 0x4c, 0x80, 0x80, 0x8a, 0x64, 0x9a, 0xa4, 0xa4, 0xc8, 0x24, 0x40, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xcf, 0xff, 0x1c, 0xac, 0x1e, 0x00, 0x00, 0x57, 0x30, 0x01, 0x00, 0x00,
};

#define AT(reg) ((reg) - NV50_ADT7473_REG_LO)

int main(void)
{
    struct nv50_adt7473_state s;
    struct nv50_core c;
    struct nv50_i2c_bus bus;
    u8 regs[NV50_ADT7473_REGS];

    nv50_adt7473_decode(card, &s);
    CHECK_EQ(s.devid, NV50_ADT7473_DEVID); CHECK_EQ(s.vendid, NV50_ADT7473_VENDID); CHECK_EQ(s.rev, 0x69);
    CHECK(!s.twos); CHECK(s.started);
    CHECK_EQ(s.temp_remote1, 49750);            /* 0x71 and extension bits 11: (455 - 256) * 250 */
    CHECK_EQ(s.temp_local, 43500);              /* 0x6b, 10 */
    CHECK_EQ(s.temp_remote2, 49500);            /* 0x71, 10 */
    CHECK_EQ(s.rpm, 1699);                      /* 90000 * 60 / 0x0c6a */
    CHECK_EQ(s.pwm, 0x4c); CHECK_EQ(nv50_adt7473_percent(s.pwm), 30);
    CHECK_EQ(s.pwm_min, 0x4c); CHECK_EQ(s.pwm_max, 0xff);
    CHECK_EQ(s.behaviour, NV50_ADT7473_BHVR_REMOTE1); CHECK(!s.pwm_invert);
    CHECK_EQ(s.tmin, 74); CHECK_EQ(s.range_mc, 32000); CHECK_EQ(s.therm, 100);
    CHECK_EQ(s.status1, 0xd0); CHECK_EQ(s.status2, 0x10);
    CHECK_EQ(nv50_adt7473_percent(0), 0); CHECK_EQ(nv50_adt7473_percent(255), 100); CHECK_EQ(nv50_adt7473_percent(128), 50);

    /* the chip as it powers on: PWM1 at full speed, two's complement off
     * or on, a negative reading, no tach pulses, PWM1 by the local sensor */
    memcpy(regs, card, sizeof regs);
    regs[AT(0x5c)] = 0x62;
    regs[AT(0x7c)] = 0x01;
    regs[AT(0x25)] = 0xf6; regs[AT(0x77)] = 0x00;       /* -10 C */
    regs[AT(0x26)] = 0x2d;                              /* 45 C */
    regs[AT(0x6a)] = 0x64;
    regs[AT(0x28)] = 0xff; regs[AT(0x29)] = 0xff;
    nv50_adt7473_decode(regs, &s);
    CHECK(s.twos);
    CHECK_EQ(s.behaviour, NV50_ADT7473_BHVR_FULL);
    CHECK_EQ(s.temp_remote1, -10000); CHECK_EQ(s.temp_local, 45000); CHECK_EQ(s.therm, 100);
    CHECK_EQ(s.rpm, 0);
    regs[AT(0x5c)] = 0x32;                              /* local, inverted */
    regs[AT(0x68)] = 0x28; regs[AT(0x60)] = 0xf4;
    nv50_adt7473_decode(regs, &s);
    CHECK_EQ(s.behaviour, NV50_ADT7473_BHVR_LOCAL); CHECK(s.pwm_invert);
    CHECK_EQ(s.tmin, 40); CHECK_EQ(s.range_mc, 80000);

    /* nothing answers on the fake card's ports: the read fails, and it
     * writes nothing but the port's own lines */
    memset(&c, 0, sizeof c);
    fake_configure(NULL);
    fake_log_quiet(1);
    CHECK(nv50_core_open(&c) == NV50_OK);
    memset(&bus, 0, sizeof bus);
    bus.core = &c; bus.addr = 0x00e180; bus.data = 7; bus.index = 2;
    nv50_i2c_bus_init(&bus);
    CHECK_EQ(nv50_adt7473_read(&bus, 0x2e, regs), -1);
    nv50_core_close(&c);

    if (fails) fprintf(stderr, "test_adt7473: %d failure(s)\n", fails);
    else printf("test_adt7473: ok\n");
    return fails != 0;
}
