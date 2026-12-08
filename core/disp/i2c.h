/* SPDX-License-Identifier: MIT */
/*
 * i2c.h - the NV50 bit-banged I2C ports (PNVIO), nvkm/subdev/i2c/busnv50.c
 * over the bit algorithm of nvkm/subdev/i2c/bit.c. Used by the VBIOS
 * interpreter (ZM_I2C_BYTE) and, from M2 on, for EDID reads.
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * A bus is a DCB I2C table entry of type NVIO_BIT: its `drive` selects the
 * port register (0xe138 + n * 0x18 for the first four), and a software
 * copy of that register's low bits (SCL = bit 0, SDA = bit 1) is kept
 * because the register reads back the sensed lines, not what was driven.
 */
#ifndef NV50_DISP_I2C_H
#define NV50_DISP_I2C_H

#include "nv50core/types.h"

struct nv50_core;
struct nv50_bios;

struct nv50_i2c_bus {
    struct nv50_core *core;
    u32 addr;       /* the port register */
    u32 data;       /* driven state (nv50_i2c_bus.data), starts at 0x07 */
    u8 index;       /* DCB I2C table index */
};

/* Opens DCB I2C entry `index` as a bit-banged bus (nv50_i2c_bus_new over
 * the table: the entry must be NVIO_BIT with a known port). Returns
 * NV50_ERR_INVAL otherwise. Nothing is written to the card. */
int  nv50_i2c_bus_open(struct nv50_core *c, const struct nv50_bios *b, u8 index, struct nv50_i2c_bus *bus);
/* nvkm_i2c_bus_init: drive both lines high (the register = 7) */
void nv50_i2c_bus_init(struct nv50_i2c_bus *bus);

/* nvkm_i2c_bit_xfer with one or two messages: a write of `len` bytes to
 * the 7-bit address, or a write then a read (the EDID idiom). Return 0,
 * or -1 on a NACK / a stuck clock (logged). */
int  nv50_i2c_bus_write(struct nv50_i2c_bus *bus, u8 addr, const u8 *buf, u32 len);
int  nv50_i2c_bus_write_read(struct nv50_i2c_bus *bus, u8 addr, const u8 *wbuf, u32 wlen, u8 *rbuf, u32 rlen);
/* nvkm_probe_i2c (nouveau_connector_ddc_detect's test at 0x50): a one-byte
 * read of register 0 (nvkm_rdi2cr). NV_TRUE when the device answered. */
nv_bool nv50_i2c_probe(struct nv50_i2c_bus *bus, u8 addr);

#endif
