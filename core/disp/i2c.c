/* SPDX-License-Identifier: MIT */
/* i2c.c - see i2c.h. busnv50.c for the port, bit.c for the protocol.
 * nouveau's copyright and permission notices: core/LICENSE.nouveau. */
#include "nv50core/core.h"
#include "bios/bios.h"
#include "disp/i2c.h"

/* bit.c */
#define T_TIMEOUT   2200000     /* ns */
#define T_RISEFALL  1000
#define T_HOLD      5000

/* nv50_i2c_bus_new: the port registers by `drive` */
static const u32 nv50_i2c_port[] = {
    0x00e138, 0x00e150, 0x00e168, 0x00e180,
    0x00e254, 0x00e274, 0x00e764, 0x00e780,
    0x00e79c, 0x00e7b8
};

int nv50_i2c_bus_open(struct nv50_core *c, const struct nv50_bios *b, u8 index, struct nv50_i2c_bus *bus)
{
    struct nv50_dcb_i2c ent;
    os_memset(bus, 0, sizeof *bus);
    if (nv50_dcb_i2c_parse(b, index, &ent)) return NV50_ERR_INVAL;
    /* base.c nvkm_i2c_ctor: NV4E_BIT, NVIO_BIT and NVIO_AUX entries get a
     * bus through pad->func->bus_new_4; only the bit-banged ones work here */
    if (ent.type != NV50_DCB_I2C_NVIO_BIT && ent.type != NV50_DCB_I2C_NV4E_BIT) return NV50_ERR_INVAL;
    if (ent.drive >= NV_ARRAY_SIZE(nv50_i2c_port)) {
        os_warn("i2c: bus %u unknown (drive %u)", index, ent.drive);
        return NV50_ERR_INVAL;
    }
    bus->core = c;
    bus->index = index;
    bus->addr = nv50_i2c_port[ent.drive];
    bus->data = 0x00000007;
    return NV50_OK;
}

void nv50_i2c_bus_init(struct nv50_i2c_bus *bus)
{
    NV_SRC("subdev/i2c/busnv50.c:73 nv50_i2c_bus_init");
    bus->data = 0x00000007;
    nv_wr32(bus->core, bus->addr, bus->data);
}

/* ---------------------------------------------------------------- lines (busnv50.c) */

static void drive_scl(struct nv50_i2c_bus *bus, int state)
{
    if (state) bus->data |= 0x01; else bus->data &= 0xfe;
    nv_wr32(bus->core, bus->addr, bus->data);
}

static void drive_sda(struct nv50_i2c_bus *bus, int state)
{
    if (state) bus->data |= 0x02; else bus->data &= 0xfd;
    nv_wr32(bus->core, bus->addr, bus->data);
}

static int sense_scl(struct nv50_i2c_bus *bus) { return (nv_rd32(bus->core, bus->addr) & 0x00000001) != 0; }
static int sense_sda(struct nv50_i2c_bus *bus) { return (nv_rd32(bus->core, bus->addr) & 0x00000002) != 0; }

/* ---------------------------------------------------------------- protocol (bit.c) */

static void i2c_delay(u32 nsec) { os_sleep_us((nsec + 500) / 1000); }

static nv_bool raise_scl(struct nv50_i2c_bus *bus)
{
    u32 timeout = T_TIMEOUT / T_RISEFALL;
    drive_scl(bus, 1);
    do {
        i2c_delay(T_RISEFALL);
    } while (!sense_scl(bus) && --timeout);
    return timeout != 0;
}

static int i2c_start(struct nv50_i2c_bus *bus)
{
    int ret = 0;
    if (!sense_scl(bus) || !sense_sda(bus)) {
        drive_scl(bus, 0);
        drive_sda(bus, 1);
        if (!raise_scl(bus)) ret = -1;   /* -EBUSY */
    }
    drive_sda(bus, 0);
    i2c_delay(T_HOLD);
    drive_scl(bus, 0);
    i2c_delay(T_HOLD);
    return ret;
}

static void i2c_stop(struct nv50_i2c_bus *bus)
{
    drive_scl(bus, 0);
    drive_sda(bus, 0);
    i2c_delay(T_RISEFALL);
    drive_scl(bus, 1);
    i2c_delay(T_HOLD);
    drive_sda(bus, 1);
    i2c_delay(T_HOLD);
}

static int i2c_bitw(struct nv50_i2c_bus *bus, int sda)
{
    drive_sda(bus, sda);
    i2c_delay(T_RISEFALL);
    if (!raise_scl(bus)) return -1;      /* -ETIMEDOUT */
    i2c_delay(T_HOLD);
    drive_scl(bus, 0);
    i2c_delay(T_HOLD);
    return 0;
}

static int i2c_bitr(struct nv50_i2c_bus *bus)
{
    int sda;
    drive_sda(bus, 1);
    i2c_delay(T_RISEFALL);
    if (!raise_scl(bus)) return -1;
    i2c_delay(T_HOLD);
    sda = sense_sda(bus);
    drive_scl(bus, 0);
    i2c_delay(T_HOLD);
    return sda;
}

static int get_byte(struct nv50_i2c_bus *bus, u8 *byte, nv_bool last)
{
    int i, bit;
    *byte = 0;
    for (i = 7; i >= 0; i--) {
        bit = i2c_bitr(bus);
        if (bit < 0) return bit;
        *byte |= (u8)(bit << i);
    }
    return i2c_bitw(bus, last ? 1 : 0);
}

static int put_byte(struct nv50_i2c_bus *bus, u8 byte)
{
    int i, ret;
    for (i = 7; i >= 0; i--) {
        ret = i2c_bitw(bus, (byte & (1 << i)) != 0);
        if (ret < 0) return ret;
    }
    ret = i2c_bitr(bus);
    if (ret == 1) ret = -1;     /* nack: -EIO */
    return ret;
}

/* nvkm_i2c_bit_xfer for the two message shapes the callers use */
static int xfer(struct nv50_i2c_bus *bus, u8 addr, const u8 *wbuf, u32 wlen, u8 *rbuf, u32 rlen)
{
    int ret;
    u32 i;
    const char *stage = "start (bus busy)";     /* ours: which step failed, for the DDC question (M5) */

    ret = i2c_start(bus);
    if (ret == 0) { stage = "address not acknowledged"; ret = put_byte(bus, (u8)(addr << 1)); }
    for (i = 0; !ret && i < wlen; i++) { stage = "data byte not acknowledged"; ret = put_byte(bus, wbuf[i]); }

    if (!ret && rbuf) {
        stage = "repeated start (bus busy)";
        ret = i2c_start(bus);
        if (ret == 0) { stage = "read address not acknowledged"; ret = put_byte(bus, (u8)((addr << 1) | 1)); }
        for (i = 0; !ret && i < rlen; i++) { stage = "read (clock stuck)"; ret = get_byte(bus, &rbuf[i], i + 1 == rlen); }
    }

    i2c_stop(bus);
    if (ret) os_dbg("i2c: bus %u addr %02x: transfer failed: %s (port %06x reads %02x)", bus->index, addr, stage, bus->addr,
                    nv_rd32(bus->core, bus->addr) & 0xff);
    return ret ? -1 : 0;
}

int nv50_i2c_bus_write(struct nv50_i2c_bus *bus, u8 addr, const u8 *buf, u32 len)
{
    NV_SRC_SCOPE("subdev/i2c/bit.c:189 nvkm_i2c_bit_xfer");
    int r = xfer(bus, addr, buf, len, NULL, 0);
    NV_SRC_END();
    return r;
}

int nv50_i2c_bus_write_read(struct nv50_i2c_bus *bus, u8 addr, const u8 *wbuf, u32 wlen, u8 *rbuf, u32 rlen)
{
    NV_SRC_SCOPE("subdev/i2c/bit.c:189 nvkm_i2c_bit_xfer");
    int r = xfer(bus, addr, wbuf, wlen, rbuf, rlen);
    NV_SRC_END();
    return r;
}

nv_bool nv50_i2c_probe(struct nv50_i2c_bus *bus, u8 addr)
{
    u8 reg = 0, val = 0;
    NV_SRC("include/nvkm/subdev/i2c.h:152 nvkm_probe_i2c");
    return nv50_i2c_bus_write_read(bus, addr, &reg, 1, &val, 1) == 0 ? NV_TRUE : NV_FALSE;
}
