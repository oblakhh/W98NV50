/* SPDX-License-Identifier: MIT */
/*
 * bios.h - the VBIOS image, its tables, and nouveau's init-script
 * interpreter, for the native modesetting track
 * (docs/history/plans/modeset-plan.md M0).
 *
 * Ported from nvkm/subdev/bios (base.c, image.c, pcir.c, npde.c, bit.c,
 * dcb.c, conn.c, i2c.c, gpio.c, disp.c, pll.c, ramcfg.c, init.c) and the
 * devinit pieces that execute the scripts (nvkm/subdev/devinit/nv50.c and
 * nv04.c, nvkm/subdev/clk/pllnv04.c, nvkm/engine/disp/vga.c,
 * nvkm/subdev/gpio/nv50.c). Layout:
 *
 *   core/bios/tables.c   the image and its tables, read-only on the ROM:
 *                        image chain, BIT, version, DCB, connectors, I2C,
 *                        GPIO, display script table, PLL limits, ramcfg
 *   core/bios/init.c     the interpreter (nvbios_exec, nvbios_post): the
 *                        opcodes this card's ROM uses execute as nouveau's
 *                        do; every other opcode is traced and refused
 *   core/bios/devinit.c  what the scripts need from the card: VGA ports
 *                        through the 0x601000 mirror, PLL set, GPIO reset,
 *                        I2C; the ROM from PROM; the POST sequence with
 *                        nouveau's "already POSTed" guard
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Portable (GCC and Open Watcom, CLAUDE.md rule 2): the same code runs in
 * nv50tool on Linux and in the VxD. The image is a flat buffer the caller
 * owns (64 KB from PROM, or a file); nothing here allocates.
 */
#ifndef NV50_BIOS_H
#define NV50_BIOS_H

#include "nv50core/types.h"

struct nv50_core;

/* ---------------------------------------------------------------- image */

struct nv50_bios {
    const u8 *data;
    u32 size;
    u32 image0_size, imaged_addr;   /* bios/base.c: pointers past image 0 go to the 0xe0 image */
    u32 bit_offset;                 /* 0: no BIT table (BMP ROMs are not supported here) */
    u8 ver_major, ver_chip, ver_minor, ver_micro, ver_patch;
    u32 chipset;                    /* 0x92: pll.c pll_map and the card_type tests */
    u32 crystal;                    /* kHz, from the 0x101000 strap; 27000 when unknown */
    /* the board, for nouveau's DCB fixups (nv50_bios_set_board): PCI
     * config dword 0 (vendor 15:0, device 31:16) and dword 0x2c (subsystem
     * vendor 15:0, subsystem 31:16); 0 when unknown, then no fixup */
    u32 pci_id, subsys;
};

/* Takes a shadowed image; sizes it from the PCIR image chain when that is
 * valid (bios/shadow.c). Returns NV50_ERR_INVAL without the 55 aa signature
 * or a BIT table. */
int  nv50_bios_parse(struct nv50_bios *b, const u8 *data, u32 size, u32 chipset);

u8   nv50_bios_rd08(const struct nv50_bios *b, u32 addr);   /* 0 when out of bounds, like nvbios_rd08 */
u16  nv50_bios_rd16(const struct nv50_bios *b, u32 addr);
u32  nv50_bios_rd32(const struct nv50_bios *b, u32 addr);

struct nv50_bios_image { u32 base, size; u8 type; nv_bool last; };
nv_bool nv50_bios_image(const struct nv50_bios *b, int idx, struct nv50_bios_image *out);

/* ---------------------------------------------------------------- BIT */

struct nv50_bit_entry { u8 id, version; u16 length, offset; };
nv_bool nv50_bit_entry(const struct nv50_bios *b, u8 id, struct nv50_bit_entry *out);
/* nouveau_bios.c parse_bit_A_tbl_entry: the DAC load-detect test value
 * from the BIT 'A' (analog) table's loadval table (version 1.0, header 4,
 * entry 4, 2 entries: the first is the CRT DAC's, the second TV-out's).
 * 0 when the table is absent or not understood (then the caller uses
 * nouveau's default 340). */
u32  nv50_bios_dactestval(const struct nv50_bios *b);

/* ---------------------------------------------------------------- DCB */

#define NV50_DCB_OUTPUT_ANALOG  0x0
#define NV50_DCB_OUTPUT_TV      0x1
#define NV50_DCB_OUTPUT_TMDS    0x2
#define NV50_DCB_OUTPUT_LVDS    0x3
#define NV50_DCB_OUTPUT_DP      0x6
#define NV50_DCB_OUTPUT_EOL     0xe
#define NV50_DCB_OUTPUT_UNUSED  0xf

struct nv50_dcb_output {            /* dcb.h struct dcb_output, the fields dcb_outp_parse fills */
    u16 hasht, hashm;
    u8 type, i2c_index, heads, connector, bus, location, or_, link, extdev;
    u8 sorconf_link;                /* TMDS/LVDS/DP: the link bits (sorconf.link) */
    u8 dp_link_nr, dp_link_bw;
};

u32  nv50_dcb_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len);
/* One DCB entry. On a board nouveau repairs (nv50_bios_set_board) the
 * entry is the repaired one, not the ROM's. */
u32  nv50_dcb_outp_parse(const struct nv50_bios *b, u8 idx, u8 *ver, u8 *len, struct nv50_dcb_output *out);
/* nouveau_bios.c apply_dcb_encoder_quirks, for the boards the driver
 * offers: the XFX GeForce GTS 250 with subsystem 1682:2605 (its DCB pairs
 * a VGA, a DVI-I and an HDMI connector wrongly). Sets the board (pci_id,
 * subsys as in struct nv50_bios) after nv50_bios_parse, logs one line
 * when a fixup applies and returns the board's name, else NULL. From then
 * on nv50_dcb_outp_parse gives the repaired entries. */
const char *nv50_bios_set_board(struct nv50_bios *b, u32 pci_id, u32 subsys);
/* the board a DCB fixup applies to, NULL for none (no log line) */
const char *nv50_dcb_fixup(const struct nv50_bios *b);

/* ---------------------------------------------------------------- connectors (conn.c) */

#define NV50_DCB_CONNECTOR_VGA    0x00
#define NV50_DCB_CONNECTOR_DVI_I  0x30
#define NV50_DCB_CONNECTOR_DVI_D  0x31
#define NV50_DCB_CONNECTOR_eDP    0x47
#define NV50_DCB_CONNECTOR_HDMI_0 0x60
#define NV50_DCB_CONNECTOR_HDMI_1 0x61
#define NV50_DCB_CONNECTOR_HDMI_C 0x63
#define NV50_DCB_CONNECTOR_NONE   0xff

struct nv50_conn_entry { u8 type, location, hpd, dp, di, sr, lcdid; };
u32  nv50_conn_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len);
u32  nv50_conn_parse(const struct nv50_bios *b, u8 idx, u8 *ver, u8 *len, struct nv50_conn_entry *out);
/* engine/disp/conn.c nvkm_conn_ctor: the GPIO function a connector's hpd
 * bits name (the lowest bit set: 0x07, 0x08, 0x51, 0x52, 0x5e, 0x5f, 0x60),
 * NV50_DCB_GPIO_UNUSED for none or an unknown bit. The line is the GPIO
 * table's entry of that function (nv50_dcb_gpio_match). */
u8   nv50_conn_hpd_func(u8 hpd);

/* ---------------------------------------------------------------- I2C ports (i2c.c) */

#define NV50_DCB_I2C_NV04_BIT   0x00
#define NV50_DCB_I2C_NV4E_BIT   0x04
#define NV50_DCB_I2C_NVIO_BIT   0x05
#define NV50_DCB_I2C_NVIO_AUX   0x06
#define NV50_DCB_I2C_UNUSED     0xff

struct nv50_dcb_i2c { u8 type, drive, sense, share, auxch; };
u32  nv50_dcb_i2c_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len);
int  nv50_dcb_i2c_parse(const struct nv50_bios *b, u8 idx, struct nv50_dcb_i2c *out);   /* 0, or -1 past the end */

/* ---------------------------------------------------------------- GPIO (gpio.c) */

#define NV50_DCB_GPIO_FAN     0x09
#define NV50_DCB_GPIO_UNUSED  0xff

struct nv50_dcb_gpio { u8 func, line, log0, log1, param; };
u32  nv50_dcb_gpio_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len);
u32  nv50_dcb_gpio_entry(const struct nv50_bios *b, int ent, u8 *ver, u8 *len);   /* the main table only (idx 0) */
u32  nv50_dcb_gpio_parse(const struct nv50_bios *b, int ent, u8 *ver, u8 *len, struct nv50_dcb_gpio *out);
u32  nv50_dcb_gpio_match(const struct nv50_bios *b, u8 func, u8 line, u8 *ver, u8 *len, struct nv50_dcb_gpio *out);

/* ---------------------------------------------------------------- external devices (extdev.c) */

#define NV50_EXTDEV_ADT7473   0x70    /* a fan controller and temperature monitor on the primary I2C port */
#define NV50_EXTDEV_NONE      0xff

/* addr is the 8-bit bus address (the 7-bit one shifted left), bus 0 the
 * primary port, 1 the secondary */
struct nv50_bios_extdev { u8 type, addr, bus; };
int  nv50_bios_extdev_parse(const struct nv50_bios *b, int idx, struct nv50_bios_extdev *out);  /* 0, or -1 past the end */
int  nv50_bios_extdev_find(const struct nv50_bios *b, u8 type, struct nv50_bios_extdev *out);   /* 0, or -1 */

/* ---------------------------------------------------------------- display scripts (disp.c) */

struct nv50_bios_outp { u16 type; u32 mask; u16 script[3]; };
struct nv50_bios_ocfg { u8 proto; u8 flags; u16 clkcmp[2]; };   /* flags is u8 as in nouveau (rd16 truncated) */

u32  nv50_bios_disp_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len, u8 *sub);
u32  nv50_bios_outp_parse(const struct nv50_bios *b, u8 idx, u8 *ver, u8 *hdr, u8 *cnt, u8 *len, struct nv50_bios_outp *out);
u32  nv50_bios_outp_match(const struct nv50_bios *b, u16 type, u16 mask, u8 *ver, u8 *hdr, u8 *cnt, u8 *len, struct nv50_bios_outp *out);
u32  nv50_bios_ocfg_parse(const struct nv50_bios *b, u32 outp, u8 idx, u8 *ver, u8 *hdr, u8 *cnt, u8 *len, struct nv50_bios_ocfg *out);
u32  nv50_bios_ocfg_match(const struct nv50_bios *b, u32 outp, u8 proto, u8 flags, u8 *ver, u8 *hdr, u8 *cnt, u8 *len, struct nv50_bios_ocfg *out);
u32  nv50_bios_oclk_match(const struct nv50_bios *b, u32 cmp, u32 khz);

/* ---------------------------------------------------------------- PLL limits (pll.c) and calc (pllnv04.c) */

#define NV50_PLL_CORE    0x01
#define NV50_PLL_SHADER  0x02
#define NV50_PLL_UNK03   0x03
#define NV50_PLL_MEMORY  0x04
#define NV50_PLL_VDEC    0x05
#define NV50_PLL_UNK40   0x40
#define NV50_PLL_UNK41   0x41
#define NV50_PLL_UNK42   0x42
#define NV50_PLL_VPLL0   0x80
#define NV50_PLL_VPLL1   0x81
#define NV50_PLL_MAX     0xff

struct nv50_pll_vco { u32 min_freq, max_freq, min_inputfreq, max_inputfreq; u8 min_m, max_m, min_n, max_n; };
struct nv50_pll_limits {
    u32 type, reg, refclk;
    u8 min_p, max_p, bias_p, max_p_usable;
    struct nv50_pll_vco vco1, vco2;
};

/* `type` is a PLL type above, or a register address (> NV50_PLL_MAX). */
int  nv50_bios_pll_parse(const struct nv50_bios *b, u32 type, struct nv50_pll_limits *out);
/* nv04_pll_calc: returns the clock reached in kHz, 0 when no coefficients fit. */
u32  nv50_pll_calc(const struct nv50_bios *b, const struct nv50_pll_limits *info, u32 khz,
                   int *N1, int *M1, int *N2, int *M2, int *P);

/* ---------------------------------------------------------------- ramcfg (ramcfg.c) */

u8   nv50_bios_ramcfg_count(const struct nv50_bios *b);
u8   nv50_bios_ramcfg_index(const struct nv50_bios *b, u32 strap);   /* strap = the 0x101000 value */

/* ---------------------------------------------------------------- performance levels (perf.c) */

/* nvbios_perf_table: the BIT 'P' table (version <= 2, pointer at +0) with
 * its version, header, entries and entry length (snr/ssz: subentries, a
 * version 0x40 thing); 0 when absent. BMP ROMs are not supported here. */
u32  nv50_bios_perf_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len, u8 *snr, u8 *ssz);
struct nv50_bios_perf {             /* perf.h struct nvbios_perfE */
    u8 pstate, fanspeed, voltage;   /* voltage: an entry of the voltage table (its id), not volts */
    u32 core, shader, memory, vdec, disp;   /* kHz */
    u32 script;
};
/* nvbios_perfEp: entry idx; its address, 0 past the end or for a version
 * nouveau does not parse (it knows 0x12-0x14, 0x21-0x25, 0x30, 0x35, 0x40) */
u32  nv50_bios_perf_parse(const struct nv50_bios *b, int idx, u8 *ver, struct nv50_bios_perf *out);

/* ---------------------------------------------------------------- the interpreter (init.c) */

struct nv50_bios_init;
typedef void (*nv50_bios_op_fn)(void *ctx, const struct nv50_bios_init *init, u8 opcode, const char *name);

struct nv50_bios_init {             /* init.h struct nvbios_init */
    const struct nv50_bios *bios;
    struct nv50_core *core;         /* NULL: no card; only execute == 0 may run */
    u32 offset;
    const struct nv50_dcb_output *outp;
    int or_, link, head;
    u8 execute;                     /* bit 0 run, bit 1 condition failed, bit 2 forced */
    u32 nested, repeat, repend, ramcfg;
    /* ours */
    nv_bool i2c_enabled;            /* I2C opcodes may drive the bus (on with a card: nouveau's buses exist before POST) */
    nv50_bios_op_fn on_op;          /* called once per opcode before it runs, known or not */
    void *on_op_ctx;
    u32 ops, writes;                /* opcodes dispatched, register writes made */
    int error;                      /* first refusal (NV50_ERR_UNSUPP), or NV50_ERR_HW: the budget below stopped the run */
    /* ours, the write window (nv50tool post --regs): with wr_hi nonzero a
     * write executes only when its registers lie in [wr_lo, wr_hi]. A VGA
     * port counts as 0x601000 + port, a PLL program as its PLL's register,
     * the GPIO reset as 0xe100-0xe28c, an I2C write as its bus's register.
     * The others are traced and counted in `skipped`. Reads and waits run
     * as always. 0 (nv50_bios_init_setup): every write runs, as in nouveau. */
    u32 wr_lo, wr_hi, skipped;
};

/* The script budget (ours, docs/history/plans/display-recovery-plan.md G5;
 * nouveau's nvbios_exec has none): a run is bounded only by the ROM's
 * content otherwise (REPEAT counts, SUB/SUB_DIRECT nesting), and a damaged
 * image could loop in ring 0. One top-level run (nv50_bios_init_setup to
 * nv50_bios_exec's return, sub-scripts and repeats included) stops,
 * loudly, with NV50_ERR_HW at NV50_BIOS_OPS_MAX opcodes or at a nesting
 * depth of NV50_BIOS_NEST_MAX; every level returns at once then. M7
 * (2026-11-15, test_bios on the fake card): the largest run is script 0 of
 * card A's ROM (62.92.89.00.07) with 210 opcodes, card B's (62.92.af.00.0b)
 * 209; the deepest nesting 3. The budget is four times the largest. */
#define NV50_BIOS_OPS_MAX   840u
#define NV50_BIOS_NEST_MAX  16u

/* nvbios_init(): offset, or -1, link 0, head -1, execute 1 (or 0 = dry run) */
void nv50_bios_init_setup(struct nv50_bios_init *init, const struct nv50_bios *b, struct nv50_core *c,
                          u32 offset, nv_bool execute);
/* nvbios_exec: NV50_OK, NV50_ERR_UNSUPP (refused opcode), NV50_ERR_INVAL,
 * NV50_ERR_HW (the budget above) */
int  nv50_bios_exec(struct nv50_bios_init *init);
/* nvbios_post: the init script table's scripts, then the "unknown" script at
 * table + 14; execute 0 walks them without touching the card. */
int  nv50_bios_post_scripts(const struct nv50_bios *b, struct nv50_core *c, nv_bool execute,
                            nv50_bios_op_fn on_op, void *ctx, u32 *ops, u32 *writes);
u32  nv50_bios_script(const struct nv50_bios *b, int index);    /* init.c init_script; 0 = none */
u32  nv50_bios_unknown_script(const struct nv50_bios *b);       /* init_unknown_script */

const char *nv50_bios_opcode_name(u8 opcode);   /* nouveau's trace name; NULL if nouveau has no handler either */
nv_bool     nv50_bios_opcode_ported(u8 opcode); /* executes here */

/* ---------------------------------------------------------------- devinit.c */

/* The image through PROM with the PCI ROM shadow off (bios/shadowrom.c),
 * `size` bytes into buf (64 KB is enough for this card), then parse, and
 * the board from c's PCI IDs (nv50_bios_set_board: a DCB fixup). */
int  nv50_bios_load_prom(struct nv50_core *c, struct nv50_bios *b, u8 *buf, u32 size);

/* engine/disp/vga.c for NV50+: the legacy ports through 0x601000 */
u8   nv50_vga_rd(struct nv50_core *c, u16 port);
void nv50_vga_wr(struct nv50_core *c, u16 port, u8 v);
u8   nv50_vga_rdi(struct nv50_core *c, u16 port, u8 index);        /* nvkm_rdvgai: 0x3c4, 0x3ce, 0x3d4 */
void nv50_vga_wri(struct nv50_core *c, u16 port, u8 index, u8 v);
nv_bool nv50_vga_lock(struct nv50_core *c, nv_bool lock);          /* nvkm_lockvgac: CR3F 0x99/0x57, returns "was locked" */

/* devinit/nv50.c nv50_devinit_pll_set over nv50_pll_calc */
int  nv50_devinit_pll_set(struct nv50_core *c, const struct nv50_bios *b, u32 type, u32 khz);

/* gpio/nv50.c nv50_gpio_reset: every GPIO table entry (match 0xff) or one function */
void nv50_gpio_reset(struct nv50_core *c, const struct nv50_bios *b, u8 match);
/* gpio/nv50.c nv50_gpio_sense: the line's input level (0 or 1), -1 past line 31 */
int  nv50_gpio_sense(struct nv50_core *c, u32 line);
/* gpio/base.c nvkm_gpio_get: the GPIO table entry's logic state (the sense
 * against log1's bit 0: 1 = active, for a hotplug function "plugged"), -1
 * when the table has no entry for func (and line, 0xff = any) */
int  nv50_gpio_get(struct nv50_core *c, const struct nv50_bios *b, u8 func, u8 line);

/* devinit/nv50.c:96-103: CR00 and CR1A both zero = "adaptor not initialised" */
nv_bool nv50_devinit_needs_post(struct nv50_core *c);

/* The POST as nouveau does it at device preinit/init: the heuristic (or
 * `force`), the CRTC unlock, nvbios_post with execute = post, then the first
 * display script of every DCB output when posted (devinit/nv50.c:120-135).
 * *posted says whether the scripts wrote to the card. */
int  nv50_devinit_post(struct nv50_core *c, const struct nv50_bios *b, nv_bool force, nv_bool *posted,
                       nv50_bios_op_fn on_op, void *ctx);

#endif /* NV50_BIOS_H */
