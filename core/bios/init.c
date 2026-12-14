/* SPDX-License-Identifier: MIT */
/*
 * init.c - the VBIOS init-script interpreter, nvkm/subdev/bios/init.c.
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Structure and semantics follow nouveau opcode by opcode: the execute
 * byte (init_exec/init_exec_set/init_exec_inv/init_exec_force), reads that
 * return 0 and writes that are dropped while not executing, the NV50
 * register mangling for head/OR/link, the 0x200 bit-0 fix-up in ZM_REG,
 * the 0x3c3 sequence in IO, repeat/sub/condition control flow.
 *
 * Only the opcodes the supported cards' ROMs use have handlers
 * (docs/history/plans/modeset-plan.md section 1 lists the GTS 250's,
 * core/bios/README.md the others), and ZM_MASK_ADD, the one more that
 * public images of other Tesla boards use (docs/plans/tesla.md section
 * 2). Every other opcode, including
 * ones nouveau implements, is traced by name and refused: the script
 * stops, nv50_bios_exec returns NV50_ERR_UNSUPP, and the error names the
 * offset and the opcode. A new opcode is added with its nouveau handler
 * and a case in core/tests/test_bios.c, never by guessing.
 *
 * Trace lines go through os_log at debug level in nouveau's format
 * ("0xOFFSET[N]: NAME\tdetail", N = nesting depth when executing, a blank
 * when not); the on_op hook gives tests and nv50tool the opcode sequence.
 */
#include "nv50core/core.h"
#include "bios/bios.h"
#include "disp/i2c.h"

#define rd08(init, a) nv50_bios_rd08((init)->bios, (a))
#define rd16(init, a) nv50_bios_rd16((init)->bios, (a))
#define rd32(init, a) nv50_bios_rd32((init)->bios, (a))

/* bioslog: "0x%08x[%c]: " prefix. The format needs at least one argument
 * after it (variadic macros without arguments are not portable). */
#define trace(init, fmt, ...) \
    os_log(OS_LOG_DBG, "0x%08x[%c]: " fmt, (init)->offset, exec_char(init), __VA_ARGS__)
#define warn(init, fmt, ...) \
    os_log(OS_LOG_WARN, "vbios 0x%08x[%c]: " fmt, (init)->offset, exec_char(init), __VA_ARGS__)
#define error(init, fmt, ...) \
    os_log(OS_LOG_ERR, "vbios 0x%08x[%c]: " fmt, (init)->offset, exec_char(init), __VA_ARGS__)

/* ---------------------------------------------------------------- control flow helpers */

static nv_bool init_exec(const struct nv50_bios_init *init)
{
    return init->execute == 1 || (init->execute & 5) == 5;
}

static char exec_char(const struct nv50_bios_init *init)
{
    return init_exec(init) ? (char)('0' + (init->nested - 1)) : ' ';
}

static void init_exec_set(struct nv50_bios_init *init, nv_bool exec)
{
    if (exec) init->execute &= 0xfd;
    else      init->execute |= 0x02;
}

static void init_exec_inv(struct nv50_bios_init *init)
{
    init->execute ^= 0x02;
}

static void init_exec_force(struct nv50_bios_init *init, nv_bool exec)
{
    if (exec) init->execute |= 0x04;
    else      init->execute &= 0xfb;
}

/* ---------------------------------------------------------------- register/port wrappers */

static int init_or(struct nv50_bios_init *init)
{
    if (init_exec(init)) {
        if (init->or_ >= 0) return init->or_;
        error(init, "script needs OR!!%s", "");
    }
    return 0;
}

static int init_link(struct nv50_bios_init *init)
{
    if (init_exec(init)) {
        if (init->link) return init->link == 2;
        error(init, "script needs OR link%s", "");
    }
    return 0;
}

static int init_head(struct nv50_bios_init *init)
{
    if (init_exec(init)) {
        if (init->head >= 0) return init->head;
        error(init, "script needs head%s", "");
    }
    return 0;
}

/* init_nvreg for card_type >= NV_50; nvkm_devinit_mmio is the identity here */
static u32 init_nvreg(struct nv50_bios_init *init, u32 reg)
{
    reg &= ~0x00000003u;
    if (reg & 0x80000000u) {
        reg += (u32)init_head(init) * 0x800;
        reg &= ~0x80000000u;
    }
    if (reg & 0x40000000u) {
        reg += (u32)init_or(init) * 0x800;
        reg &= ~0x40000000u;
        if (reg & 0x20000000u) {
            reg += (u32)init_link(init) * 0x80;
            reg &= ~0x20000000u;
        }
    }
    if (reg & ~0x00fffffcu) warn(init, "unknown bits in register 0x%08x", reg);
    return reg;
}

static u32 init_rd32(struct nv50_bios_init *init, u32 reg)
{
    reg = init_nvreg(init, reg);
    if (reg != ~0u && init_exec(init)) return nv_rd32(init->core, reg);
    return 0;
}

/* ours, the write window (bios.h): NV_TRUE when a write to registers
 * first..last may run; a write outside is traced and counted */
static nv_bool init_window(struct nv50_bios_init *init, u32 first, u32 last)
{
    if (!init->wr_hi || (first >= init->wr_lo && last <= init->wr_hi)) return NV_TRUE;
    init->skipped++;
    trace(init, "\twrite to 0x%06x outside the window 0x%06x-0x%06x: skipped", first, init->wr_lo, init->wr_hi);
    return NV_FALSE;
}

static void init_wr32(struct nv50_bios_init *init, u32 reg, u32 val)
{
    reg = init_nvreg(init, reg);
    if (reg != ~0u && init_exec(init) && init_window(init, reg, reg)) {
        nv_wr32(init->core, reg, val);
        init->writes++;
    }
}

static u32 init_mask(struct nv50_bios_init *init, u32 reg, u32 mask, u32 val)
{
    reg = init_nvreg(init, reg);
    if (reg != ~0u && init_exec(init)) {
        u32 tmp = nv_rd32(init->core, reg);
        if (!init_window(init, reg, reg)) return tmp;
        nv_wr32(init->core, reg, (tmp & ~mask) | val);
        init->writes++;
        return tmp;
    }
    return 0;
}

static u8 init_rdport(struct nv50_bios_init *init, u16 port)
{
    if (init_exec(init)) return nv50_vga_rd(init->core, port);
    return 0;
}

static void init_wrport(struct nv50_bios_init *init, u16 port, u8 value)
{
    if (init_exec(init) && init_window(init, 0x601000u + port, 0x601000u + port)) {
        nv50_vga_wr(init->core, port, value);
        init->writes++;
    }
}

static u8 init_rdvgai(struct nv50_bios_init *init, u16 port, u8 index)
{
    /* the head only matters below NV50 (vga.c); nv50_vga_* ignore it */
    if (init_exec(init)) return nv50_vga_rdi(init->core, port, index);
    return 0;
}

static void init_wrvgai(struct nv50_bios_init *init, u16 port, u8 index, u8 value)
{
    /* the cr44 head selection is card_type < NV_50 only */
    if (init_exec(init) && init_window(init, 0x601000u + port, 0x601000u + port + 1u)) {
        nv50_vga_wri(init->core, port, index, value);
        init->writes++;
    }
}

/* init_i2c: the bus index a script names, as nvkm_i2c_bus_find resolves it */
static int init_i2c_index(struct nv50_bios_init *init, u8 index)
{
    if (index == 0xff || index == 0x80 || index == 0x81) {
        /* NVKM_I2C_BUS_PRI/SEC: the I2C table's default ports (base.c:53-65);
         * i2c_upper_default is never set in nvkm, so 0xff is PRI */
        u8 ver, hdr, cnt, len;
        u32 i2c = nv50_dcb_i2c_table(init->bios, &ver, &hdr, &cnt, &len);
        if (i2c && ver >= 0x30) {
            u8 auxidx = rd08(init, i2c + 4);
            return index == 0x81 ? (auxidx & 0xf0) >> 4 : auxidx & 0x0f;
        }
        return 2;
    }
    return index;
}

/* init_wri2cr: nvkm_wri2cr = one write transfer {reg, val}. nouveau
 * initialises its I2C buses before nvbios_post ("as early as possible,
 * since they may be needed by the vbios init scripts", nvkm_i2c_preinit,
 * i2c/base.c:167-181, device/base.c:3010-3016), so POST-time writes do
 * reach the wire; i2c_enabled is on by default (nv50_bios_init_setup with
 * a card). This ROM's only ZM_I2C_BYTE (0xca1a) sits under IO_CONDITION 4
 * right after CR8F = 0, so it never executes (M0 review, 2026-11-08). */
static int init_wri2cr(struct nv50_bios_init *init, u8 index, u8 addr, u8 reg, u8 val)
{
    struct nv50_i2c_bus bus;
    u8 buf[2];
    if (!init_exec(init)) return -1;
    if (!init->i2c_enabled) {
        warn(init, "i2c bus %u not enabled, write dropped", index);
        return -1;
    }
    if (nv50_i2c_bus_open(init->core, init->bios, init_i2c_index(init, index), &bus)) {
        warn(init, "i2c bus %u not found", index);
        return -1;
    }
    if (!init_window(init, bus.addr, bus.addr)) return -1;
    buf[0] = reg;
    buf[1] = val;
    if (nv50_i2c_bus_write(&bus, addr, buf, 2)) {
        warn(init, "i2c wr failed%s", "");
        return -1;
    }
    return 0;
}

static void init_prog_pll(struct nv50_bios_init *init, u32 id, u32 freq)
{
    if (init_exec(init)) {
        if (init->wr_hi) {
            struct nv50_pll_limits info;
            if (nv50_bios_pll_parse(init->bios, id, &info)) info.reg = id;
            if (!init_window(init, info.reg, info.reg)) return;
        }
        if (nv50_devinit_pll_set(init->core, init->bios, id, freq))
            warn(init, "failed to prog pll 0x%08x to %ukHz", id, freq);
        else
            init->writes++;
    }
}

/* ---------------------------------------------------------------- tables the scripts use */

/* init_table: BIT 'I'; the BMP fallback is not ported */
static u32 init_table(const struct nv50_bios *b, u16 *len)
{
    struct nv50_bit_entry I;
    if (nv50_bit_entry(b, 'I', &I)) {
        *len = I.length;
        return I.offset;
    }
    return 0;
}

static u32 init_table_(struct nv50_bios_init *init, u16 offset, const char *name)
{
    u16 len;
    u32 data = init_table(init->bios, &len);
    if (data) {
        if (len >= offset + 2u) {
            data = rd16(init, data + offset);
            if (data) return data;
            warn(init, "%s pointer invalid", name);
            return 0;
        }
        warn(init, "init data too short for %s pointer", name);
        return 0;
    }
    warn(init, "init data not found%s", "");
    return 0;
}

#define init_script_table(i)            init_table_((i), 0x00, "script table")
#define init_macro_index_table(i)       init_table_((i), 0x02, "macro index table")
#define init_macro_table(i)             init_table_((i), 0x04, "macro table")
#define init_condition_table(i)         init_table_((i), 0x06, "condition table")
#define init_io_condition_table(i)      init_table_((i), 0x08, "io condition table")
#define init_io_flag_condition_table(i) init_table_((i), 0x0a, "io flag condition table")
#define init_function_table(i)          init_table_((i), 0x0c, "function table")
#define init_xlat_table(i)              init_table_((i), 0x10, "xlat table")

u32 nv50_bios_script(const struct nv50_bios *b, int index)
{
    struct nv50_bios_init init;
    u32 data;
    os_memset(&init, 0, sizeof init);
    init.bios = b;
    data = init_script_table(&init);
    if (data) return nv50_bios_rd16(b, data + (u32)index * 2);
    return 0;
}

u32 nv50_bios_unknown_script(const struct nv50_bios *b)
{
    u16 len;
    u32 data = init_table(b, &len);
    if (data && len >= 16) return nv50_bios_rd16(b, data + 14);
    return 0;
}

static u8 init_ram_restrict_group_count(struct nv50_bios_init *init)
{
    return nv50_bios_ramcfg_count(init->bios);
}

/* init_ram_restrict: the strap is re-read for every opcode on VBIOS
 * versions below 0x70 (this ROM is 0x62) and cached from 0x70 on. The
 * read is not gated by init_exec in nouveau; without a card it is 0. */
static u8 init_ram_restrict(struct nv50_bios_init *init)
{
    if (!init->ramcfg || init->bios->ver_major < 0x70) {
        u32 strap = init->core ? nv_rd32(init->core, 0x101000) : 0;
        init->ramcfg = 0x80000000u | nv50_bios_ramcfg_index(init->bios, strap);
    }
    return (u8)(init->ramcfg & 0x7fffffffu);
}

static u8 init_xlat_(struct nv50_bios_init *init, u8 index, u8 offset)
{
    u32 table = init_xlat_table(init);
    if (table) {
        u32 data = rd16(init, table + (u32)index * 2);
        if (data) return rd08(init, data + offset);
        warn(init, "xlat table pointer %u invalid", index);
    }
    return 0;
}

/* ---------------------------------------------------------------- utilities */

static nv_bool init_condition_met(struct nv50_bios_init *init, u8 cond)
{
    u32 table = init_condition_table(init);
    if (table) {
        u32 reg = rd32(init, table + (u32)cond * 12 + 0);
        u32 msk = rd32(init, table + (u32)cond * 12 + 4);
        u32 val = rd32(init, table + (u32)cond * 12 + 8);
        trace(init, "\t[0x%02x] (R[0x%06x] & 0x%08x) == 0x%08x", cond, reg, msk, val);
        return (init_rd32(init, reg) & msk) == val;
    }
    return NV_FALSE;
}

static nv_bool init_io_condition_met(struct nv50_bios_init *init, u8 cond)
{
    u32 table = init_io_condition_table(init);
    if (table) {
        u16 port  = rd16(init, table + (u32)cond * 5 + 0);
        u8  index = rd08(init, table + (u32)cond * 5 + 2);
        u8  mask  = rd08(init, table + (u32)cond * 5 + 3);
        u8  value = rd08(init, table + (u32)cond * 5 + 4);
        trace(init, "\t[0x%02x] (0x%04x[0x%02x] & 0x%02x) == 0x%02x", cond, port, index, mask, value);
        return (init_rdvgai(init, port, index) & mask) == value;
    }
    return NV_FALSE;
}

static nv_bool init_io_flag_condition_met(struct nv50_bios_init *init, u8 cond)
{
    u32 table = init_io_flag_condition_table(init);
    if (table) {
        u16 port  = rd16(init, table + (u32)cond * 9 + 0);
        u8  index = rd08(init, table + (u32)cond * 9 + 2);
        u8  mask  = rd08(init, table + (u32)cond * 9 + 3);
        u8  shift = rd08(init, table + (u32)cond * 9 + 4);
        u16 data  = rd16(init, table + (u32)cond * 9 + 5);
        u8  dmask = rd08(init, table + (u32)cond * 9 + 7);
        u8  value = rd08(init, table + (u32)cond * 9 + 8);
        u8  ioval = (u8)((init_rdvgai(init, port, index) & mask) >> shift);
        return (rd08(init, (u32)data + ioval) & dmask) == value;
    }
    return NV_FALSE;
}

static u32 init_shift(u32 data, u8 shift)
{
    if (shift < 0x80) return data >> shift;
    return data << (0x100 - shift);
}

/* ---------------------------------------------------------------- opcode handlers */

/* INIT_DONE 0x71 */
static void init_done(struct nv50_bios_init *init)
{
    trace(init, "DONE%s", "");
    init->offset = 0;
}

/* INIT_IO_RESTRICT_PROG 0x32: one of count dwords, chosen by a masked
 * VGA index register, written to reg (nouveau init.c init_io_restrict_prog) */
static void init_io_restrict_prog(struct nv50_bios_init *init)
{
    u16 port = rd16(init, init->offset + 1);
    u8 index = rd08(init, init->offset + 3);
    u8 mask = rd08(init, init->offset + 4);
    u8 shift = rd08(init, init->offset + 5);
    u8 count = rd08(init, init->offset + 6);
    u32 reg = rd32(init, init->offset + 7);
    u8 conf, i;

    trace(init, "IO_RESTRICT_PROG\tR[0x%06x] = ((0x%04x[0x%02x] & 0x%02x) >> %d) [{", reg, port, index, mask, shift);
    init->offset += 11;

    conf = (u8)((init_rdvgai(init, port, index) & mask) >> shift);
    for (i = 0; i < count; i++) {
        u32 data = rd32(init, init->offset);
        if (i == conf) {
            trace(init, "\t0x%08x *", data);
            init_wr32(init, reg, data);
        } else {
            trace(init, "\t0x%08x", data);
        }
        init->offset += 4;
    }
    trace(init, "}]%s", "");
}

/* INIT_IO_RESTRICT_PLL2 0x4a: one of count frequencies (kHz), chosen by a
 * masked VGA index register, programmed into the PLL at reg (nouveau
 * init.c init_io_restrict_pll2) */
static void init_io_restrict_pll2(struct nv50_bios_init *init)
{
    u16 port = rd16(init, init->offset + 1);
    u8 index = rd08(init, init->offset + 3);
    u8 mask = rd08(init, init->offset + 4);
    u8 shift = rd08(init, init->offset + 5);
    u8 count = rd08(init, init->offset + 6);
    u32 reg = rd32(init, init->offset + 7);
    u8 conf, i;

    trace(init, "IO_RESTRICT_PLL2\tR[0x%06x] =PLL= ((0x%04x[0x%02x] & 0x%02x) >> 0x%02x) [{", reg, port, index, mask, shift);
    init->offset += 11;

    conf = (u8)((init_rdvgai(init, port, index) & mask) >> shift);
    for (i = 0; i < count; i++) {
        u32 freq = rd32(init, init->offset);
        if (i == conf) {
            trace(init, "\t%ukHz *", freq);
            init_prog_pll(init, reg, freq);
        } else {
            trace(init, "\t%ukHz", freq);
        }
        init->offset += 4;
    }
    trace(init, "}]%s", "");
}

/* INIT_REPEAT 0x33 */
static void init_repeat(struct nv50_bios_init *init)
{
    u8 count = rd08(init, init->offset + 1);
    u32 repeat = init->repeat;

    trace(init, "REPEAT\t0x%02x", count);
    init->offset += 2;

    init->repeat = init->offset;
    init->repend = init->offset;
    while (count--) {
        init->offset = init->repeat;
        nv50_bios_exec(init);
        if (count) trace(init, "REPEAT\t0x%02x", count);
    }
    init->offset = init->repend;
    init->repeat = repeat;
}

/* INIT_END_REPEAT 0x36 */
static void init_end_repeat(struct nv50_bios_init *init)
{
    trace(init, "END_REPEAT%s", "");
    init->offset += 1;
    if (init->repeat) {
        init->repend = init->offset;
        init->offset = 0;
    }
}

/* INIT_COPY 0x37 */
static void init_copy(struct nv50_bios_init *init)
{
    u32 reg   = rd32(init, init->offset + 1);
    u8  shift = rd08(init, init->offset + 5);
    u8  smask = rd08(init, init->offset + 6);
    u16 port  = rd16(init, init->offset + 7);
    u8  index = rd08(init, init->offset + 9);
    u8  mask  = rd08(init, init->offset + 10);
    u8  data;

    trace(init, "COPY\t0x%04x[0x%02x] &= 0x%02x |= ((R[0x%06x] %s 0x%02x) & 0x%02x)",
          port, index, mask, reg, (shift & 0x80) ? "<<" : ">>",
          (shift & 0x80) ? (0x100 - shift) : shift, smask);
    init->offset += 11;

    data  = init_rdvgai(init, port, index) & mask;
    data |= (u8)(init_shift(init_rd32(init, reg), shift) & smask);
    init_wrvgai(init, port, index, data);
}

/* INIT_NOT 0x38 */
static void init_not(struct nv50_bios_init *init)
{
    trace(init, "NOT%s", "");
    init->offset += 1;
    init_exec_inv(init);
}

/* INIT_IO_FLAG_CONDITION 0x39 */
static void init_io_flag_condition(struct nv50_bios_init *init)
{
    u8 cond = rd08(init, init->offset + 1);
    trace(init, "IO_FLAG_CONDITION\t0x%02x", cond);
    init->offset += 2;
    if (!init_io_flag_condition_met(init, cond)) init_exec_set(init, NV_FALSE);
}

/* INIT_ZM_I2C_BYTE 0x4d */
static void init_zm_i2c_byte(struct nv50_bios_init *init)
{
    u8 index = rd08(init, init->offset + 1);
    u8 addr  = rd08(init, init->offset + 2) >> 1;
    u8 count = rd08(init, init->offset + 3);

    trace(init, "ZM_I2C_BYTE\tI2C[0x%02x][0x%02x]", index, addr);
    init->offset += 4;

    while (count--) {
        u8 reg  = rd08(init, init->offset + 0);
        u8 data = rd08(init, init->offset + 1);
        trace(init, "\t[0x%02x] = 0x%02x", reg, data);
        init->offset += 2;
        init_wri2cr(init, index, addr, reg, data);
    }
}

/* INIT_CR_INDEX_ADDRESS_LATCHED 0x51 */
static void init_cr_idx_adr_latch(struct nv50_bios_init *init)
{
    u8 addr0 = rd08(init, init->offset + 1);
    u8 addr1 = rd08(init, init->offset + 2);
    u8 base  = rd08(init, init->offset + 3);
    u8 count = rd08(init, init->offset + 4);
    u8 save0;

    trace(init, "CR_INDEX_ADDR C[%02x] C[%02x]", addr0, addr1);
    init->offset += 5;

    save0 = init_rdvgai(init, 0x03d4, addr0);
    while (count--) {
        u8 data = rd08(init, init->offset);
        trace(init, "\t\t[0x%02x] = 0x%02x", base, data);
        init->offset += 1;
        init_wrvgai(init, 0x03d4, addr0, base++);
        init_wrvgai(init, 0x03d4, addr1, data);
    }
    init_wrvgai(init, 0x03d4, addr0, save0);
}

/* INIT_CR 0x52 */
static void init_cr(struct nv50_bios_init *init)
{
    u8 addr = rd08(init, init->offset + 1);
    u8 mask = rd08(init, init->offset + 2);
    u8 data = rd08(init, init->offset + 3);
    u8 val;

    trace(init, "CR\t\tC[0x%02x] &= 0x%02x |= 0x%02x", addr, mask, data);
    init->offset += 4;

    val = init_rdvgai(init, 0x03d4, addr) & mask;
    init_wrvgai(init, 0x03d4, addr, val | data);
}

/* INIT_ZM_CR 0x53 */
static void init_zm_cr(struct nv50_bios_init *init)
{
    u8 addr = rd08(init, init->offset + 1);
    u8 data = rd08(init, init->offset + 2);

    trace(init, "ZM_CR\tC[0x%02x] = 0x%02x", addr, data);
    init->offset += 3;

    init_wrvgai(init, 0x03d4, addr, data);
}

/* INIT_CONDITION_TIME 0x56 */
static void init_condition_time(struct nv50_bios_init *init)
{
    u8 cond  = rd08(init, init->offset + 1);
    u8 retry = rd08(init, init->offset + 2);
    u16 wait = (u16)retry * 50;
    if (wait > 100) wait = 100;

    trace(init, "CONDITION_TIME\t0x%02x 0x%02x", cond, retry);
    init->offset += 3;

    if (!init_exec(init)) return;

    while (wait--) {
        if (init_condition_met(init, cond)) return;
        os_sleep_us(20000);
    }
    /* nouveau is silent here; rule 7: the writes up to RESUME are skipped */
    warn(init, "CONDITION_TIME 0x%02x not met after %u ms, skipping to RESUME", cond,
         (unsigned)((retry * 50u > 100u ? 100u : retry * 50u) * 20u));
    init_exec_set(init, NV_FALSE);
}

/* INIT_ZM_REG_SEQUENCE 0x58 */
static void init_zm_reg_sequence(struct nv50_bios_init *init)
{
    u32 base  = rd32(init, init->offset + 1);
    u8  count = rd08(init, init->offset + 5);

    trace(init, "ZM_REG_SEQUENCE\t0x%02x", count);
    init->offset += 6;

    while (count--) {
        u32 data = rd32(init, init->offset);
        trace(init, "\t\tR[0x%06x] = 0x%08x", base, data);
        init->offset += 4;
        init_wr32(init, base, data);
        base += 4;
    }
}

/* INIT_SUB_DIRECT 0x5b */
static void init_sub_direct(struct nv50_bios_init *init)
{
    u16 addr = rd16(init, init->offset + 1);
    u32 save;

    trace(init, "SUB_DIRECT\t0x%04x", addr);

    if (init_exec(init)) {
        save = init->offset;
        init->offset = addr;
        if (nv50_bios_exec(init)) {
            error(init, "error parsing sub-table%s", "");
            return;
        }
        init->offset = save;
    }
    init->offset += 3;
}

/* INIT_COPY_NV_REG 0x5f */
static void init_copy_nv_reg(struct nv50_bios_init *init)
{
    u32 sreg  = rd32(init, init->offset + 1);
    u8  shift = rd08(init, init->offset + 5);
    u32 smask = rd32(init, init->offset + 6);
    u32 sxor  = rd32(init, init->offset + 10);
    u32 dreg  = rd32(init, init->offset + 14);
    u32 dmask = rd32(init, init->offset + 18);
    u32 data;

    trace(init, "COPY_NV_REG\tR[0x%06x] &= 0x%08x |= ((R[0x%06x] %s 0x%02x) & 0x%08x ^ 0x%08x)",
          dreg, dmask, sreg, (shift & 0x80) ? "<<" : ">>",
          (shift & 0x80) ? (0x100 - shift) : shift, smask, sxor);
    init->offset += 22;

    data = init_shift(init_rd32(init, sreg), shift);
    init_mask(init, dreg, ~dmask, (data & smask) ^ sxor);
}

/* INIT_COMPUTE_MEM 0x63: nvkm_devinit_meminit; NV50 devinit has no meminit
 * (devinit/nv50.c has no .meminit), so nouveau does nothing here. */
static void init_compute_mem(struct nv50_bios_init *init)
{
    trace(init, "COMPUTE_MEM%s", "");
    init->offset += 1;
    init_exec_force(init, NV_TRUE);
    if (init_exec(init)) trace(init, "\tno meminit on NV50 (nouveau devinit/nv50.c): nothing done%s", "");
    init_exec_force(init, NV_FALSE);
}

/* INIT_IO 0x69 */
static void init_io(struct nv50_bios_init *init)
{
    u16 port = rd16(init, init->offset + 1);
    u8  mask = (u8)rd16(init, init->offset + 3);
    u8  data = (u8)rd16(init, init->offset + 4);
    u8  value;

    trace(init, "IO\t\tI[0x%04x] &= 0x%02x |= 0x%02x", port, mask, data);
    init->offset += 5;

    /* nouveau: "almost certainly wrong, but it also somehow makes things
     * work" (init.c init_io); NV50+ only */
    if (port == 0x03c3 && data == 0x01) {
        init_mask(init, 0x614100, 0xf0800000u, 0x00800000u);
        init_mask(init, 0x00e18c, 0x00020000u, 0x00020000u);
        init_mask(init, 0x614900, 0xf0800000u, 0x00800000u);
        init_mask(init, 0x000200, 0x40000000u, 0x00000000u);
        if (init_exec(init)) os_sleep_us(10000);
        init_mask(init, 0x00e18c, 0x00020000u, 0x00000000u);
        init_mask(init, 0x000200, 0x40000000u, 0x40000000u);
        init_wr32(init, 0x614100, 0x00800018u);
        init_wr32(init, 0x614900, 0x00800018u);
        if (init_exec(init)) os_sleep_us(10000);
        init_wr32(init, 0x614100, 0x10000018u);
        init_wr32(init, 0x614900, 0x10000018u);
    }

    value = init_rdport(init, port) & mask;
    init_wrport(init, port, data | value);
}

/* INIT_SUB 0x6b */
static void init_sub(struct nv50_bios_init *init)
{
    u8 index = rd08(init, init->offset + 1);
    u32 addr, save;

    trace(init, "SUB\t0x%02x", index);

    addr = nv50_bios_script(init->bios, index);
    if (addr && init_exec(init)) {
        save = init->offset;
        init->offset = addr;
        if (nv50_bios_exec(init)) {
            error(init, "error parsing sub-table%s", "");
            return;
        }
        init->offset = save;
    }
    init->offset += 2;
}

/* INIT_NV_REG 0x6e */
static void init_nv_reg(struct nv50_bios_init *init)
{
    u32 reg  = rd32(init, init->offset + 1);
    u32 mask = rd32(init, init->offset + 5);
    u32 data = rd32(init, init->offset + 9);

    trace(init, "NV_REG\tR[0x%06x] &= 0x%08x |= 0x%08x", reg, mask, data);
    init->offset += 13;

    init_mask(init, reg, ~mask, data);
}

/* INIT_MACRO 0x6f */
static void init_macro(struct nv50_bios_init *init)
{
    u8 macro = rd08(init, init->offset + 1);
    u32 table;

    trace(init, "MACRO\t0x%02x", macro);

    table = init_macro_table(init);
    if (table) {
        u32 addr = rd32(init, table + (u32)macro * 8 + 0);
        u32 data = rd32(init, table + (u32)macro * 8 + 4);
        trace(init, "\t\tR[0x%06x] = 0x%08x", addr, data);
        init_wr32(init, addr, data);
    }
    init->offset += 2;
}

/* INIT_RESUME 0x72 */
static void init_resume(struct nv50_bios_init *init)
{
    trace(init, "RESUME%s", "");
    init->offset += 1;
    init_exec_set(init, NV_TRUE);
}

/* INIT_TIME 0x74 */
static void init_time(struct nv50_bios_init *init)
{
    u16 usec = rd16(init, init->offset + 1);

    trace(init, "TIME\t0x%04x", usec);
    init->offset += 3;

    if (init_exec(init)) {
        if (usec < 1000) os_sleep_us(usec);
        else             os_sleep_us(((usec + 900u) / 1000u) * 1000u);
    }
}

/* INIT_CONDITION 0x75 */
static void init_condition(struct nv50_bios_init *init)
{
    u8 cond = rd08(init, init->offset + 1);
    trace(init, "CONDITION\t0x%02x", cond);
    init->offset += 2;
    if (!init_condition_met(init, cond)) init_exec_set(init, NV_FALSE);
}

/* INIT_IO_CONDITION 0x76 */
static void init_io_condition(struct nv50_bios_init *init)
{
    u8 cond = rd08(init, init->offset + 1);
    trace(init, "IO_CONDITION\t0x%02x", cond);
    init->offset += 2;
    if (!init_io_condition_met(init, cond)) init_exec_set(init, NV_FALSE);
}

/* INIT_ZM_REG 0x7a */
static void init_zm_reg(struct nv50_bios_init *init)
{
    u32 addr = rd32(init, init->offset + 1);
    u32 data = rd32(init, init->offset + 5);

    trace(init, "ZM_REG\tR[0x%06x] = 0x%08x", addr, data);
    init->offset += 9;

    if (addr == 0x000200) data |= 0x00000001;   /* keep ourselves out of reset */
    init_wr32(init, addr, data);
}

/* INIT_RAM_RESTRICT_PLL 0x87 */
static void init_ram_restrict_pll(struct nv50_bios_init *init)
{
    u8 type  = rd08(init, init->offset + 1);
    u8 count = init_ram_restrict_group_count(init);
    u8 strap = init_ram_restrict(init);
    u8 cconf;

    trace(init, "RAM_RESTRICT_PLL\t0x%02x", type);
    init->offset += 2;

    for (cconf = 0; cconf < count; cconf++) {
        u32 freq = rd32(init, init->offset);
        if (cconf == strap) {
            trace(init, "%ukHz *", freq);
            init_prog_pll(init, type, freq);
        } else {
            trace(init, "%ukHz", freq);
        }
        init->offset += 4;
    }
}

/* INIT_GPIO 0x8e */
static void init_gpio(struct nv50_bios_init *init)
{
    trace(init, "GPIO%s", "");
    init->offset += 1;
    if (init_exec(init) && init_window(init, 0x00e100, 0x00e28c)) {
        nv50_gpio_reset(init->core, init->bios, NV50_DCB_GPIO_UNUSED);
        init->writes++;
    }
}

/* INIT_RAM_RESTRICT_ZM_REG_GROUP 0x8f */
static void init_ram_restrict_zm_reg_group(struct nv50_bios_init *init)
{
    u32 addr  = rd32(init, init->offset + 1);
    u8  incr  = rd08(init, init->offset + 5);
    u8  num   = rd08(init, init->offset + 6);
    u8  count = init_ram_restrict_group_count(init);
    u8  index = init_ram_restrict(init);
    u8  i, j;

    trace(init, "RAM_RESTRICT_ZM_REG_GROUP\tR[0x%08x] 0x%02x 0x%02x", addr, incr, num);
    init->offset += 7;

    for (i = 0; i < num; i++) {
        trace(init, "\tR[0x%06x] = {", addr);
        for (j = 0; j < count; j++) {
            u32 data = rd32(init, init->offset);
            if (j == index) {
                trace(init, "\t\t0x%08x *", data);
                init_wr32(init, addr, data);
            } else {
                trace(init, "\t\t0x%08x", data);
            }
            init->offset += 4;
        }
        trace(init, "\t}%s", "");
        addr += incr;
    }
}

/* INIT_COPY_ZM_REG 0x90 */
static void init_copy_zm_reg(struct nv50_bios_init *init)
{
    u32 sreg = rd32(init, init->offset + 1);
    u32 dreg = rd32(init, init->offset + 5);

    trace(init, "COPY_ZM_REG\tR[0x%06x] = R[0x%06x]", dreg, sreg);
    init->offset += 9;

    init_wr32(init, dreg, init_rd32(init, sreg));
}

/* INIT_XLAT 0x96 */
static void init_xlat(struct nv50_bios_init *init)
{
    u32 saddr  = rd32(init, init->offset + 1);
    u8  sshift = rd08(init, init->offset + 5);
    u8  smask  = rd08(init, init->offset + 6);
    u8  index  = rd08(init, init->offset + 7);
    u32 daddr  = rd32(init, init->offset + 8);
    u32 dmask  = rd32(init, init->offset + 12);
    u8  shift  = rd08(init, init->offset + 16);
    u32 data;

    trace(init, "INIT_XLAT\tR[0x%06x] &= 0x%08x |= (X%02x((R[0x%06x] %s 0x%02x) & 0x%02x) << 0x%02x)",
          daddr, dmask, index, saddr, (sshift & 0x80) ? "<<" : ">>",
          (sshift & 0x80) ? (0x100 - sshift) : sshift, smask, shift);
    init->offset += 17;

    data = init_shift(init_rd32(init, saddr), sshift) & smask;
    data = (u32)init_xlat_(init, index, (u8)data) << shift;
    init_mask(init, daddr, ~dmask, data);
}

/* INIT_ZM_MASK_ADD 0x97: the bits outside mask get the register plus add,
 * the bits in it stay (init.c:2085 init_zm_mask_add). An MSI GeForce 9600
 * GT's image (G94, VBIOS 62.94.0d.00.02) uses it, no G92 image seen does */
static void init_zm_mask_add(struct nv50_bios_init *init)
{
    u32 addr = rd32(init, init->offset + 1);
    u32 mask = rd32(init, init->offset + 5);
    u32 add  = rd32(init, init->offset + 9);
    u32 data;

    trace(init, "ZM_MASK_ADD\tR[0x%06x] &= 0x%08x += 0x%08x", addr, mask, add);
    init->offset += 13;

    data = init_rd32(init, addr);
    data = (data & mask) | ((data + add) & ~mask);
    init_wr32(init, addr, data);
}

/* ---------------------------------------------------------------- dispatch */

struct opcode { u8 op; const char *name; void (*exec)(struct nv50_bios_init *); };

/* Every opcode nouveau's init.c knows, by its trace name. `exec` is set for
 * the ported ones (the header above); NULL = refused. */
static const struct opcode opcodes[] = {
    { 0x32, "IO_RESTRICT_PROG",          init_io_restrict_prog },
    { 0x33, "REPEAT",                    init_repeat },
    { 0x34, "IO_RESTRICT_PLL",           NULL },
    { 0x36, "END_REPEAT",                init_end_repeat },
    { 0x37, "COPY",                      init_copy },
    { 0x38, "NOT",                       init_not },
    { 0x39, "IO_FLAG_CONDITION",         init_io_flag_condition },
    { 0x3a, "GENERIC_CONDITION",         NULL },
    { 0x3b, "IO_MASK_OR",                NULL },
    { 0x3c, "IO_OR",                     NULL },
    { 0x47, "ANDN_REG",                  NULL },
    { 0x48, "OR_REG",                    NULL },
    { 0x49, "INDEX_ADDRESS_LATCHED",     NULL },
    { 0x4a, "IO_RESTRICT_PLL2",          init_io_restrict_pll2 },
    { 0x4b, "PLL2",                      NULL },
    { 0x4c, "I2C_BYTE",                  NULL },
    { 0x4d, "ZM_I2C_BYTE",               init_zm_i2c_byte },
    { 0x4e, "ZM_I2C",                    NULL },
    { 0x4f, "TMDS",                      NULL },
    { 0x50, "TMDS_ZM_GROUP",             NULL },
    { 0x51, "CR_INDEX_ADDR",             init_cr_idx_adr_latch },
    { 0x52, "CR",                        init_cr },
    { 0x53, "ZM_CR",                     init_zm_cr },
    { 0x54, "ZM_CR_GROUP",               NULL },
    { 0x56, "CONDITION_TIME",            init_condition_time },
    { 0x57, "LTIME",                     NULL },
    { 0x58, "ZM_REG_SEQUENCE",           init_zm_reg_sequence },
    { 0x59, "PLL_INDIRECT",              NULL },
    { 0x5a, "ZM_REG_INDIRECT",           NULL },
    { 0x5b, "SUB_DIRECT",                init_sub_direct },
    { 0x5c, "JUMP",                      NULL },
    { 0x5e, "I2C_IF",                    NULL },
    { 0x5f, "COPY_NV_REG",               init_copy_nv_reg },
    { 0x62, "ZM_INDEX_IO",               NULL },
    { 0x63, "COMPUTE_MEM",               init_compute_mem },
    { 0x65, "RESET",                     NULL },
    { 0x66, "CONFIGURE_MEM",             NULL },
    { 0x67, "CONFIGURE_CLK",             NULL },
    { 0x68, "CONFIGURE_PREINIT",         NULL },
    { 0x69, "IO",                        init_io },
    { 0x6b, "SUB",                       init_sub },
    { 0x6d, "RAM_CONDITION",             NULL },
    { 0x6e, "NV_REG",                    init_nv_reg },
    { 0x6f, "MACRO",                     init_macro },
    { 0x71, "DONE",                      init_done },
    { 0x72, "RESUME",                    init_resume },
    { 0x73, "STRAP_CONDITION",           NULL },
    { 0x74, "TIME",                      init_time },
    { 0x75, "CONDITION",                 init_condition },
    { 0x76, "IO_CONDITION",              init_io_condition },
    { 0x77, "ZM_REG16",                  NULL },
    { 0x78, "INDEX_IO",                  NULL },
    { 0x79, "PLL",                       NULL },
    { 0x7a, "ZM_REG",                    init_zm_reg },
    { 0x87, "RAM_RESTRICT_PLL",          init_ram_restrict_pll },
    { 0x8c, "RESET_BEGUN",               NULL },
    { 0x8d, "RESET_END",                 NULL },
    { 0x8e, "GPIO",                      init_gpio },
    { 0x8f, "RAM_RESTRICT_ZM_REG_GROUP", init_ram_restrict_zm_reg_group },
    { 0x90, "COPY_ZM_REG",               init_copy_zm_reg },
    { 0x91, "ZM_REG_GROUP",              NULL },
    { 0x92, "RESERVED",                  NULL },
    { 0x96, "INIT_XLAT",                 init_xlat },
    { 0x97, "ZM_MASK_ADD",               init_zm_mask_add },
    { 0x98, "AUXCH",                     NULL },
    { 0x99, "ZM_AUXCH",                  NULL },
    { 0x9a, "I2C_LONG_IF",               NULL },
    { 0xa9, "GPIO_NE",                   NULL },
    { 0xaa, "RESERVED",                  NULL },
};

static const struct opcode *opcode_find(u8 op)
{
    u32 i;
    for (i = 0; i < NV_ARRAY_SIZE(opcodes); i++)
        if (opcodes[i].op == op) return &opcodes[i];
    return NULL;
}

const char *nv50_bios_opcode_name(u8 op)
{
    const struct opcode *o = opcode_find(op);
    return o ? o->name : NULL;
}

nv_bool nv50_bios_opcode_ported(u8 op)
{
    const struct opcode *o = opcode_find(op);
    return o && o->exec;
}

void nv50_bios_init_setup(struct nv50_bios_init *init, const struct nv50_bios *b, struct nv50_core *c,
                          u32 offset, nv_bool execute)
{
    os_memset(init, 0, sizeof *init);
    init->bios = b;
    init->core = c;
    init->offset = offset;
    init->or_ = -1;
    init->link = 0;
    init->head = -1;
    init->execute = execute ? 1 : 0;
    init->i2c_enabled = c ? NV_TRUE : NV_FALSE;    /* nouveau's buses exist before POST (init_wri2cr) */
}

/* nvbios_exec */
int nv50_bios_exec(struct nv50_bios_init *init)
{
    if (!init->core && init->execute) {
        os_err("vbios: cannot execute scripts without a card (dry run only)");
        return NV50_ERR_INVAL;
    }
    /* the budget (bios.h, ours): once it stopped the run every level returns */
    if (init->error == NV50_ERR_HW) return NV50_ERR_HW;
    if (init->nested >= NV50_BIOS_NEST_MAX) {
        error(init, "scripts nested %u deep: the run is stopped (a script that calls itself? a damaged image?)",
              init->nested);
        init->error = NV50_ERR_HW;
        return NV50_ERR_HW;
    }
    init->nested++;
    while (init->offset) {
        u8 op;
        const struct opcode *o;
        if (init->error == NV50_ERR_HW) break;
        if (init->ops >= NV50_BIOS_OPS_MAX) {
            error(init, "%u opcodes in one run: the budget is spent, the run is stopped (a loop? a damaged image?)",
                  init->ops);
            init->error = NV50_ERR_HW;
            break;
        }
        op = rd08(init, init->offset);
        o = opcode_find(op);
        if (init->on_op) init->on_op(init->on_op_ctx, init, op, o ? o->name : "UNKNOWN");
        init->ops++;
        if (!o || !o->exec) {
            if (o) error(init, "opcode 0x%02x %s refused: not ported (nouveau has it); script stopped", op, o->name);
            else   error(init, "unknown opcode 0x%02x; script stopped", op);
            if (!init->error) init->error = NV50_ERR_UNSUPP;
            init->nested--;
            return NV50_ERR_UNSUPP;
        }
        o->exec(init);
    }
    init->nested--;
    return init->error == NV50_ERR_HW ? NV50_ERR_HW : NV50_OK;
}

/* nvbios_post: script table entries until a zero pointer, then the script
 * at init table + 14 ("the vbios parser runs it right after the normal
 * init tables, the binary driver appears to run it later") */
int nv50_bios_post_scripts(const struct nv50_bios *b, struct nv50_core *c, nv_bool execute,
                           nv50_bios_op_fn on_op, void *ctx, u32 *ops, u32 *writes)
{
    struct nv50_bios_init init;
    int ret = NV50_OK, i = -1;
    u32 data;

    if (ops) *ops = 0;
    if (writes) *writes = 0;
    os_info("vbios: %s init tables", execute ? "running" : "dry run of");
    while (!ret && (data = nv50_bios_script(b, ++i)) != 0) {
        nv50_bios_init_setup(&init, b, c, data, execute);
        init.on_op = on_op;
        init.on_op_ctx = ctx;
        os_dbg("vbios: script %d at 0x%04x", i, data);
        ret = nv50_bios_exec(&init);
        if (ops) *ops += init.ops;
        if (writes) *writes += init.writes;
    }
    if (!ret && (data = nv50_bios_unknown_script(b)) != 0) {
        nv50_bios_init_setup(&init, b, c, data, execute);
        init.on_op = on_op;
        init.on_op_ctx = ctx;
        os_dbg("vbios: unknown script at 0x%04x", data);
        ret = nv50_bios_exec(&init);
        if (ops) *ops += init.ops;
        if (writes) *writes += init.writes;
    }
    return ret;
}
