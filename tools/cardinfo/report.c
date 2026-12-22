/* SPDX-License-Identifier: MIT */
/*
 * report.c - the card-information package (report.h). The order of a
 * run: the configuration space of the card and its bridge, /BARSIZE,
 * BOOT0 (the walk stops there on 0, ffffffff or a chip outside the NV50
 * family), the register whitelist of docs/plans/tesla.md section 3.1 (a
 * unit PMC_ENABLE or 0x154c calls off is skipped), /FUSE, the VBIOS
 * images and their analysis (biosinfo.c), /DACSENSE, /I2C, /EDID, then the
 * files: REPORT.TXT, REGS.TXT, PCI.TXT, BIOS.TXT, the ZIP of them, and the
 * images in FIRMWARE/ outside the ZIP.
 *
 * Every register read goes through rd(), whose guard refuses the ranges
 * of the plan's section 3.3; every write through wr() or cfg_wr(), which
 * only the switches call and, for config 0x50 around the PROM read,
 * images(). The decoding reads nothing more: it works on the values the
 * walk recorded.
 */
#include "report.h"
#include "pkg.h"
#include "nv50core/core.h"
#include "nv50core/version.h"
#include "bios/bios.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_regs_extra.h"
#include "board.h"
#include "grctx.h"
#include <stdlib.h>
#include <string.h>

#define PROM_MAX        0x20000u    /* the images are read up to 128 KiB */
#define C0000_BASE      0x000c0000u
#define PMC_EN_PTIMER   0x00010000u
#define PMC_EN_PFB      0x00100000u
#define PMC_EN_PGRAPH   0x00001000u
#define PMC_EN_PDISPLAY 0x40000000u
#define EDID_PORTS      16u

/* ---------------------------------------------------------------- the chips */

struct chip { u32 id; const char *name, *cards; };

/* nouveau's NV50 family (nvkm/engine/device/base.c, docs/plans/tesla.md section 4) */
static const struct chip chips[] = {
    { 0x50, "G80", "8800 GTX, Ultra, GTS 320/640" },
    { 0x84, "G84", "8600 GTS, 8600 GT" },
    { 0x86, "G86", "8400 GS, 8500 GT, 8300 GS" },
    { 0x92, "G92", "8800 GT, 8800 GTS 512, 9800 GT/GTX, GTS 250" },
    { 0x94, "G94", "9600 GT, 9600 GSO 512" },
    { 0x96, "G96", "9500 GT, 9400 GT, GT 120" },
    { 0x98, "G98", "8400 GS, 9300 GS, G 100" },
    { 0xa0, "GT200", "GTX 260, 275, 280, 285, 295" },
    { 0xa3, "GT215", "GT 240" },
    { 0xa5, "GT216", "GT 220" },
    { 0xa8, "GT218", "GT 210" },
    { 0xaa, "MCP77/78", "GeForce 8200 integrated" },
    { 0xac, "MCP79/7A", "GeForce 9300/9400 integrated, ION" },
    { 0xaf, "MCP89", "GeForce 320M integrated" },
};

static const struct chip *chip_find(u32 id)
{
    u32 i;
    for (i = 0; i < NV_ARRAY_SIZE(chips); i++)
        if (chips[i].id == id) return &chips[i];
    return NULL;
}

static nv_bool is_gt21x(u32 cs) { return cs == 0xa3 || cs == 0xa5 || cs == 0xa8 || cs == 0xaf; }
static nv_bool is_mcp(u32 cs) { return cs == 0xaa || cs == 0xac || cs == 0xaf; }
/* the PNVIO sweep: G84 to G92 (section 3.1) */
static nv_bool pnvio_sweep(u32 cs) { return cs == 0x84 || cs == 0x86 || cs == 0x92; }

/* which of the driver's INFs offers the card (core/board.c): "yes" for
 * drv16/nv50.inf (the confirmed cards), the kit's second INF for the
 * others in the table, "no" */
static const char *inf_offers(u32 pci_id)
{
    const struct nv50_board *b = pci_id ? nv50_board_find(pci_id) : NULL;
    return !b ? "no" : b->confirmed ? "yes" : "no, TRY\\NV50TRY.INF offers it (not confirmed)";
}

/* ---------------------------------------------------------------- state */

struct reg { u32 addr, val; };
struct edid { u32 port, len; u8 data[256]; };

struct ci {
    const struct ci_backend *be;
    u32 sw;
    struct ci_result *res;
    struct reg *regs;
    u32 nregs, capregs;
    int oom;
    struct ci_buf regs_txt, pci_txt, rep, swtxt;
    /* the chip */
    u32 boot0, chipset, pmc_enable, units, u154c;
    nv_bool stopped, walk_done, display, fuse_on, prom_on;
    nv_bool cold;           /* not POSTed: only the registers of cold_ok() read */
    u32 ptimer0_lo, ptimer0_hi;
    nv_bool ptimer0;
    /* configuration space */
    u8 cfg[256];
    nv_bool cfg_ok;
    u8 br[64];
    nv_bool br_ok;
    u32 br_bus, br_dev, br_fn;
    nv_bool primary;
    u64 barsize[7];
    u8 barsize_how[7];          /* 0 unknown, 1 the backend, 2 /BARSIZE */
    /* the images */
    u8 *prom, *c0;
    u32 prom_len, c0_len;
    const char *prom_why, *c0_why;
    struct nv50_bios bios;
    nv_bool bios_ok;
    nv_bool bios_runtime;       /* decoded from the copy at C0000h: its thermal and performance tables not judged */
    const char *bios_src;
    struct ci_buf bios_txt, bios_rep;   /* BIOS.TXT and REPORT.TXT's lines on it */
    struct ci_bios_sum bsum;
    /* /EDID */
    struct edid edid[EDID_PORTS];
    u32 nedid;
};

static void note(struct ci *c, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    ci_vprintf(&c->swtxt, fmt, ap);
    va_end(ap);
}

/* ---------------------------------------------------------------- the guard and the walk */

/* PFB's registers in section 3.1; the rest of 0x100000-0x100fff can raise
 * PBUS MMIO faults (docs/hw/basics.md "MMIO quirks") */
static nv_bool pfb_named(const struct ci *c, u32 off)
{
    switch (off) {
    case 0x100200: case 0x100204: case 0x10020c: case 0x100250: case 0x100320: case 0x100714:
        return NV_TRUE;
    case 0x100e10: case 0x100e14:
        return is_mcp(c->chipset);
    default:
        return NV_FALSE;
    }
}

/* A card nothing has POSTed (PFB off in PMC_ENABLE): its clocks and units
 * are as the power-on left them, and a read of the wrong one can hang the
 * PC. A GeForce 9800 GT in a UEFI host froze it during the walk
 * (docs/hw/basics.md "POST and reset behaviour"). Only what `nv50tool
 * info` reads on such a card is read: PMC and PTIMER's time (PFB, off in
 * PMC_ENABLE, the guard refuses anyway) */
static nv_bool cold_ok(u32 off)
{
    return off == 0x000000u || off == 0x000100u || off == 0x000140u || off == 0x000200u || off == 0x009400u ||
           off == 0x009410u;
}

/* Section 3.3: what is never read. NULL when `off` may be read now. */
static const char *denied(const struct ci *c, u32 off)
{
    if (c->stopped) return "BOOT0 stopped the walk";
    if (c->cold && !cold_ok(off)) return "the card is not POSTed";
    if (off & 3u) return "unaligned";
    if (off >= 0x01000000u) return "outside BAR0";
    if (off >= 0x0c0000u && off < 0x0c1000u) return "a VGA port mirror";
    if (off >= 0x600000u && off < 0x610000u) return "a VGA port mirror";
    if (off >= 0x002000u && off < 0x004000u) return "PFIFO";
    if (off >= 0x400000u && off < 0x600000u) return "PGRAPH";
    if (off >= 0x00a000u && off < 0x00b000u) return "PCOUNTER";
    if (off >= 0x10a000u && off < 0x10b000u) return "PDAEMON";
    if (off >= 0x088000u && off < 0x089000u) return "the PCI mirror";
    if (off >= 0x700000u) return "PRAMIN and the channels";
    if (off >= 0x620000u) return "past PDISPLAY";
    if (off >= 0x100000u && off < 0x101000u) {
        if (!(c->pmc_enable & PMC_EN_PFB)) return "PFB, off in PMC_ENABLE";
        if (!pfb_named(c, off)) return "PFB beyond section 3.1's registers";
    }
    if (off >= 0x009000u && off < 0x00a000u && !(c->pmc_enable & PMC_EN_PTIMER)) return "PTIMER, off in PMC_ENABLE";
    if (off >= 0x610000u && off < 0x620000u && !c->display) return "PDISPLAY, off or absent";
    if (off >= 0x300000u && off < 0x400000u && !c->prom_on) return "PROM";
    if (off >= 0x021000u && off < 0x022000u && !c->fuse_on) return "the fuses without /FUSE";
    return NULL;
}

static u32 rd(struct ci *c, u32 off)
{
    if (denied(c, off)) {
        c->res->refused++;
        return 0;
    }
    c->res->reads++;
    return c->be->rd32(c->be->ctx, off);
}

static void wr(struct ci *c, u32 off, u32 v)
{
    if (!c->be->wr32 || !c->sw) return;
    c->res->writes++;
    c->be->wr32(c->be->ctx, off, v);
}

static void keep(struct ci *c, u32 addr, u32 val)
{
    if (c->nregs == c->capregs) {
        u32 cap = c->capregs ? c->capregs * 2u : 4096u;
        struct reg *n = (struct reg *)realloc(c->regs, cap * sizeof(struct reg));
        if (!n) { c->oom = 1; return; }
        c->regs = n;
        c->capregs = cap;
    }
    c->regs[c->nregs].addr = addr;
    c->regs[c->nregs].val = val;
    c->nregs++;
}

/* one register into REGS.TXT and the table the decoding reads */
static u32 rec(struct ci *c, u32 off)
{
    u32 v;
    if (denied(c, off)) { c->res->refused++; return 0; }
    v = rd(c, off);
    keep(c, off, v);
    ci_printf(&c->regs_txt, "%06x %08x\n", off, v);
    return v;
}

static void range(struct ci *c, const char *name, u32 lo, u32 hi)
{
    u32 a;
    ci_printf(&c->regs_txt, "# range %s %06x-%06x\n", name, lo, hi);
    for (a = lo; a <= hi; a += 4u) rec(c, a);
}

static void skipped(struct ci *c, const char *name, const char *why)
{
    ci_printf(&c->regs_txt, "# skipped %s: %s\n", name, why);
}

/* the value the walk recorded: 1, or 0 when it was not read */
static int rv(const struct ci *c, u32 addr, u32 *v)
{
    u32 i;
    for (i = c->nregs; i-- > 0;)
        if (c->regs[i].addr == addr) { *v = c->regs[i].val; return 1; }
    *v = 0;
    return 0;
}

static u32 r0(const struct ci *c, u32 addr)
{
    u32 v;
    rv(c, addr, &v);
    return v;
}

/* PNVIO's registers on a chip without the sweep (section 3.1) */
static void pnvio_named(struct ci *c)
{
    static const u32 named[][2] = {
        { 0xe050, 0xe074 }, { 0xe100, 0xe10c }, { 0xe114, 0xe120 }, { 0xe138, 0xe138 }, { 0xe150, 0xe150 },
        { 0xe168, 0xe168 }, { 0xe180, 0xe180 }, { 0xe18c, 0xe18c }, { 0xe1f4, 0xe1f4 }, { 0xe254, 0xe254 },
        { 0xe274, 0xe274 }, { 0xe280, 0xe28c }, { 0xe764, 0xe764 }, { 0xe780, 0xe780 }, { 0xe79c, 0xe79c },
        { 0xe7b8, 0xe7b8 }, { 0xe810, 0xe8ac },
    };
    u32 i;
    for (i = 0; i < NV_ARRAY_SIZE(named); i++) range(c, "PNVIO", named[i][0], named[i][1]);
    if (is_gt21x(c->chipset)) range(c, "PNVIO tachometer", 0xe720, 0xe728);
}

static void walk(struct ci *c)
{
    const struct chip *ch;

    ci_printf(&c->regs_txt, "# range PMC 000000-000000\n");
    c->boot0 = rec(c, 0x000000);
    c->chipset = (c->boot0 & NV_PMC_ID_CHIPSET__MASK) >> NV_PMC_ID_CHIPSET__SHIFT;
    c->res->boot0 = c->boot0;
    c->res->chipset = c->chipset;
    ch = chip_find(c->chipset);
    if (c->boot0 == 0 || c->boot0 == 0xffffffffu || !ch) {
        skipped(c, "everything past BOOT0",
                c->boot0 == 0 ? "BOOT0 reads 0" : c->boot0 == 0xffffffffu ? "BOOT0 reads ffffffff" :
                "the chipset is not one of the NV50 family");
        c->stopped = NV_TRUE;
        c->res->stopped = NV_TRUE;
        return;
    }
    ci_printf(&c->regs_txt, "# range PMC 000100-000200\n");
    rec(c, 0x000100);
    rec(c, 0x000140);
    c->pmc_enable = rec(c, 0x000200);
    if (c->pmc_enable & PMC_EN_PTIMER) {
        /* PTIMER's first reading: running means POSTed (compared with the sweep's) */
        c->ptimer0_lo = rd(c, 0x009400);
        c->ptimer0_hi = rd(c, 0x009410);
        c->ptimer0 = NV_TRUE;
        ci_printf(&c->regs_txt, "# ptimer first reading 009400 %08x 009410 %08x\n", c->ptimer0_lo, c->ptimer0_hi);
    }
    if (!(c->pmc_enable & PMC_EN_PFB)) {
        /* not POSTed: the time once more (running or not) and the VRAM size, then nothing */
        ci_printf(&c->regs_txt, "# range PTIMER 009400-009410\n");
        rec(c, 0x009400);
        rec(c, 0x009410);
        c->cold = NV_TRUE;
        c->res->cold = NV_TRUE;
        skipped(c, "everything else", "the card is not POSTed (PFB off in PMC_ENABLE): its units may hang a read");
        c->walk_done = NV_TRUE;
        return;
    }
    range(c, "PBUS", 0x001100, 0x001100);
    range(c, "PBUS", 0x001140, 0x001140);
    range(c, "HWUNITS", 0x001540, 0x00154c);
    c->units = r0(c, 0x001540);
    c->u154c = r0(c, 0x00154c);
    range(c, "PBUS BARs", 0x001700, 0x00170c);
    /* g84 nv50_devinit_disable: 0x154c bit 2 is the display; G80 has no such bit */
    c->display = (c->pmc_enable & PMC_EN_PDISPLAY) && (c->chipset == 0x50 || (c->u154c & 4u));

    range(c, "PCLOCK", 0x004000, 0x0040fc);
    range(c, "PCLOCK", 0x00410c, 0x00410c);
    if (is_gt21x(c->chipset)) range(c, "PCLOCK GT21x", 0x004120, 0x00423c);
    range(c, "PCLOCK", 0x004600, 0x004600);
    range(c, "PCLOCK", 0x004700, 0x004700);
    range(c, "PCLOCK", 0x00471c, 0x00471c);
    range(c, "PCLOCK", 0x004800, 0x004800);
    range(c, "PCLOCK", 0x00c040, 0x00c05c);
    if (pnvio_sweep(c->chipset)) range(c, "PNVIO", 0x00e000, 0x00effc);
    else pnvio_named(c);
    range(c, "PTHERM", 0x020000, 0x020ffc);
    if (c->pmc_enable & PMC_EN_PFB) {
        ci_printf(&c->regs_txt, "# range PFB 100200-100714\n");
        rec(c, 0x100200);
        rec(c, 0x100204);
        rec(c, 0x10020c);
        rec(c, 0x100250);
        rec(c, 0x100320);
        rec(c, 0x100714);
        if (is_mcp(c->chipset)) range(c, "PFB MCP", 0x100e10, 0x100e14);
    } else {
        skipped(c, "PFB", "off in PMC_ENABLE (bit 20)");
    }
    range(c, "PEXTDEV strap", 0x101000, 0x101000);
    if (c->pmc_enable & PMC_EN_PTIMER) range(c, "PTIMER", 0x009000, 0x009ffc);
    else skipped(c, "PTIMER", "off in PMC_ENABLE (bit 16)");

    if (c->sw & CI_SW_FUSE) {
        if (!c->be->wr32) {
            skipped(c, "FUSE", "the backend has no writer");
        } else {
            /* fuse/nv50.c nv50_fuse_read: 0x1084 bit 11 set around the read */
            u32 en = rd(c, 0x001084);
            wr(c, 0x001084, en | 0x800u);
            c->fuse_on = NV_TRUE;
            range(c, "FUSE", 0x021000, 0x021ffc);
            c->fuse_on = NV_FALSE;
            wr(c, 0x001084, en);
            ci_printf(&c->regs_txt, "# /FUSE: 001084 was %08x, bit 11 set for the read and put back\n", en);
        }
    }
    if (c->display) {
        range(c, "PDISPLAY", 0x610000, 0x61fffc);
    } else {
        skipped(c, "PDISPLAY", !(c->pmc_enable & PMC_EN_PDISPLAY) ? "off in PMC_ENABLE (bit 30)" :
                "0x154c bit 2 calls the display absent");
    }
    c->walk_done = NV_TRUE;
}

/* ---------------------------------------------------------------- configuration space */

static u32 cfg16(const u8 *p, u32 o) { return (u32)p[o] | (u32)p[o + 1] << 8; }
static u32 cfg32(const u8 *p, u32 o) { return cfg16(p, o) | cfg16(p, o + 2) << 16; }

static int pci_read(struct ci *c, u32 bus, u32 dev, u32 fn, u8 *buf, u32 len)
{
    u32 i;
    for (i = 0; i < len; i++)
        if (c->be->pci_rd8(c->be->ctx, bus, dev, fn, i, &buf[i])) return -1;
    return 0;
}

static void dump_cfg(struct ci *c, const char *what, u32 bus, u32 dev, u32 fn, const u8 *p, u32 len)
{
    u32 i;
    ci_printf(&c->pci_txt, "# %s %02x:%02x.%u\n", what, bus, dev, fn);
    for (i = 0; i < len; i++) {
        if (!(i & 15u)) ci_printf(&c->pci_txt, "%02x:", i);
        ci_printf(&c->pci_txt, " %02x", (u32)p[i]);
        if ((i & 15u) == 15u) ci_puts(&c->pci_txt, "\n");
    }
}

/* the bridge above the card: the type-1 header whose secondary bus is the card's */
static void find_bridge(struct ci *c)
{
    u32 bus, dev, fn;
    u8 b[4];
    for (bus = 0; bus < c->be->bus && bus < 256u; bus++)
        for (dev = 0; dev < 32u; dev++)
            for (fn = 0; fn < 8u; fn++) {
                u8 ht;
                if (c->be->pci_rd8(c->be->ctx, bus, dev, fn, 0, &b[0]) || c->be->pci_rd8(c->be->ctx, bus, dev, fn, 1, &b[1]))
                    break;
                if (b[0] == 0xff && b[1] == 0xff) { if (!fn) break; continue; }
                if (c->be->pci_rd8(c->be->ctx, bus, dev, fn, 0x0e, &ht)) break;
                if ((ht & 0x7fu) == 1u && !c->be->pci_rd8(c->be->ctx, bus, dev, fn, 0x19, &b[2]) && b[2] == c->be->bus) {
                    if (pci_read(c, bus, dev, fn, c->br, 64) == 0) {
                        c->br_ok = NV_TRUE;
                        c->br_bus = bus; c->br_dev = dev; c->br_fn = fn;
                    }
                    return;
                }
                if (!fn && !(ht & 0x80u)) break;        /* not multi-function */
            }
}

static void pci_part(struct ci *c)
{
    ci_printf(&c->pci_txt, "# NV50INFO PCI format %u\n", CI_FORMAT);
    c->cfg_ok = pci_read(c, c->be->bus, c->be->dev, c->be->fn, c->cfg, 256) == 0;
    if (c->cfg_ok) dump_cfg(c, "card", c->be->bus, c->be->dev, c->be->fn, c->cfg, 256);
    else ci_puts(&c->pci_txt, "# card: configuration space not readable\n");
    if (c->be->bus) find_bridge(c);
    if (c->br_ok) dump_cfg(c, "bridge", c->br_bus, c->br_dev, c->br_fn, c->br, 64);
    else ci_puts(&c->pci_txt, c->be->bus ? "# bridge: not found\n" : "# bridge: none, the card is on bus 0\n");
    /* the primary VGA: the bridge forwards the legacy VGA ranges to it
     * (bridge control 0x3e bit 3), or on bus 0 the card decodes them */
    if (c->be->primary_known) c->primary = c->be->primary_vga;
    else if (c->br_ok) c->primary = (c->br[0x3e] & 0x08u) != 0;
    else if (c->cfg_ok) c->primary = (c->cfg[0x04] & 0x03u) == 0x03u;
}

static void cfg_wr(struct ci *c, u32 off, u32 v)
{
    c->res->writes++;
    c->be->pci_wr32(c->be->ctx, off, v);
}

static u32 cfg_rd32(struct ci *c, u32 off)
{
    u8 b[4];
    u32 k;
    for (k = 0; k < 4u; k++)
        if (c->be->pci_rd8(c->be->ctx, c->be->bus, c->be->dev, c->be->fn, off + k, &b[k])) b[k] = 0;
    return cfg32(b, 0);
}

/* /BARSIZE: all ones into each BAR with the decode off, read back, put
 * back; the command register's decode bits last (its status half written
 * as 0: those bits clear by writing ones) */
static void barsize(struct ci *c)
{
    u32 cmd = cfg16(c->cfg, 4), i;
    if (!c->be->pci_wr32) { note(c, "/BARSIZE: the backend has no configuration writer\n"); return; }
    cfg_wr(c, 0x04, cmd & ~3u);
    for (i = 0; i < 7u; i++) {
        u32 reg = i < 6u ? 0x10u + i * 4u : 0x30u, old = cfg32(c->cfg, reg), got, hi = 0;
        nv_bool io = i < 6u && (old & 1u), is64 = i < 5u && !io && (old & 6u) == 4u;
        u64 m;
        cfg_wr(c, reg, i < 6u ? 0xffffffffu : 0xfffff800u);
        got = cfg_rd32(c, reg);
        cfg_wr(c, reg, old);
        if (is64) {
            u32 oldhi = cfg32(c->cfg, reg + 4u);
            cfg_wr(c, reg + 4u, 0xffffffffu);
            hi = cfg_rd32(c, reg + 4u);
            cfg_wr(c, reg + 4u, oldhi);
        }
        ci_printf(&c->pci_txt, "# /BARSIZE %02x: ones written, read %08x", reg, got);
        if (is64) ci_printf(&c->pci_txt, " and %08x", hi);
        ci_printf(&c->pci_txt, ", put back %08x\n", old);
        got &= io ? ~3u : i < 6u ? ~15u : ~0x7ffu;
        if (got) {
            m = ((u64)(is64 ? hi : 0xffffffffu) << 32) | got;
            c->barsize[i] = ~m + 1u;
            if (io) c->barsize[i] &= 0xffffu;
            c->barsize_how[i] = 2;
        }
        if (is64) i++;
    }
    cfg_wr(c, 0x04, cmd);
}

/* ---------------------------------------------------------------- the images */

/* PROM into buf (PROM_MAX bytes): at most PROM_MAX / 4 register reads,
 * nothing else, then the length of the image chain; 4 when PROM does not
 * start with 55 aa */
static u32 read_prom(struct ci *c, u8 *buf)
{
    u32 i, size = PROM_MAX;
    struct nv50_bios t;
    struct nv50_bios_image im;
    int idx;
    c->prom_on = NV_TRUE;
    for (i = 0; i < PROM_MAX; i += 4u) {
        u32 w = rd(c, NV_PROM + i);
        buf[i] = (u8)w; buf[i + 1] = (u8)(w >> 8); buf[i + 2] = (u8)(w >> 16); buf[i + 3] = (u8)(w >> 24);
        if (i == 0 && (buf[0] != 0x55 || buf[1] != 0xaa)) { size = 4; break; }
    }
    c->prom_on = NV_FALSE;
    if (size == 4) return 4;
    /* the image chain's total (bios/shadow.c), as nv50_bios_parse sizes it */
    os_memset(&t, 0, sizeof t);
    t.data = buf;
    t.size = PROM_MAX;
    size = 0;
    for (idx = 0; nv50_bios_image(&t, idx, &im); idx++) {
        size = im.base + im.size;
        if (im.last) break;
    }
    if (!size || size > PROM_MAX) size = buf[2] ? (u32)buf[2] * 512u : PROM_MAX;
    if (size > PROM_MAX) size = PROM_MAX;
    return size;
}

static void images(struct ci *c)
{
    u32 shadow = c->cfg_ok ? (c->cfg[0x50] & 1u) : 1u;
    struct ci_result *res = c->res;
    /* PROM: config 0x50 bit 0 clear, no vendor driver running (section 3.2).
     * The VBIOS's POST sets the bit (the VM's SeaBIOS run, a PC's BIOS):
     * the report clears it for the read, puts the old value back and reads
     * it back, as nouveau's nvkm_pci_rom_shadow around
     * nvbios_prom_init/fini (pci/base.c). The buffer comes first: between
     * the clear and the restore lies only read_prom's bounded loop of
     * reads. */
    if (c->stopped) c->prom_why = "BOOT0 stopped the walk";
    else if (c->cold) c->prom_why = "the card is not POSTed";
    else if (!c->cfg_ok) c->prom_why = "the configuration space (0x50) was not readable";
    else if (c->be->driver_running) c->prom_why = "a vendor driver runs on the card";
    else if (shadow && !c->be->pci_wr32)
        c->prom_why = "the ROM shadow is on (config 0x50 bit 0) and the backend has no configuration writer";
    else if ((c->prom = (u8 *)malloc(PROM_MAX)) == NULL)
        c->oom = 1;
    else {
        u32 old = cfg32(c->cfg, 0x50);
        if (shadow) cfg_wr(c, 0x50, old & ~1u);
        c->prom_len = read_prom(c, c->prom);
        if (shadow) {
            cfg_wr(c, 0x50, old);
            res->cfg50_cleared = NV_TRUE;
            res->cfg50_was = old;
            res->cfg50_now = cfg_rd32(c, 0x50);
            res->cfg50_differs = res->cfg50_now != old;
        }
        if (c->prom_len <= 4u) c->prom_why = "PROM does not start with 55 aa";
    }
    /* the copy at C0000h: system memory, only on the primary VGA card */
    if (!c->be->sysmem_rd) c->c0_why = "the backend cannot read system memory";
    else if (!c->primary) c->c0_why = "the card is not the primary VGA";
    else {
        u8 hdr[0x200], pcir[8];
        if (c->be->sysmem_rd(c->be->ctx, C0000_BASE, hdr, sizeof hdr) || hdr[0] != 0x55 || hdr[1] != 0xaa) {
            c->c0_why = "no 55 aa at C0000h";
        } else {
            u32 n = hdr[2] ? (u32)hdr[2] * 512u : 0x10000u, p = cfg16(hdr, 0x18);
            if (n > PROM_MAX) n = PROM_MAX;
            /* the PCIR structure, also past the first 512 bytes (SeaBIOS's VGA BIOS has it there) */
            if (p + 8u <= sizeof hdr) memcpy(pcir, &hdr[p], 8);
            else if (p + 8u > 0x10000u || c->be->sysmem_rd(c->be->ctx, C0000_BASE + p, pcir, 8)) memset(pcir, 0, 8);
            if (memcmp(pcir, "PCIR", 4) != 0) {
                c->c0_why = "the image at C0000h has no PCIR structure";
            } else if (cfg16(pcir, 4) != cfg16(c->cfg, 0) || cfg16(pcir, 6) != cfg16(c->cfg, 2)) {
                c->c0_why = "the image at C0000h is not this card's (its PCIR ID differs)";
            } else if ((c->c0 = (u8 *)malloc(n)) == NULL) {
                c->oom = 1;
            } else if (c->be->sysmem_rd(c->be->ctx, C0000_BASE, c->c0, n)) {
                free(c->c0);
                c->c0 = NULL;
                c->c0_why = "C0000h could not be read";
            } else {
                c->c0_len = n;
            }
        }
    }
    if (c->prom && c->prom_len > 4u && nv50_bios_parse(&c->bios, c->prom, c->prom_len, c->chipset) == NV50_OK) {
        c->bios_ok = NV_TRUE;
        c->bios_src = "PROM";
    } else if (c->c0 && nv50_bios_parse(&c->bios, c->c0, c->c0_len, c->chipset) == NV50_OK) {
        c->bios_ok = NV_TRUE;
        c->bios_runtime = NV_TRUE;
        c->bios_src = "the copy at C0000h";
    }
    if (c->bios_ok) {
        c->bios.crystal = nv50_clk_crystal(r0(c, 0x101000));
        (void)nv50_bios_set_board(&c->bios, cfg32(c->cfg, 0), cfg32(c->cfg, 0x2c));
    }
    c->res->prom = c->prom && c->prom_len > 4u;
    c->res->c0000 = c->c0 != NULL;
    {
        /* BIOS.TXT: the image analysed here, so that the package needs none */
        struct ci_bios_src bs;
        memset(&bs, 0, sizeof bs);
        bs.prom = c->res->prom ? c->prom : NULL;
        bs.prom_len = c->res->prom ? c->prom_len : 0;
        bs.prom_why = c->prom_why ? c->prom_why : c->oom ? "out of memory" : NULL;
        bs.prom_name = "PROM";
        bs.c0 = c->c0;
        bs.c0_len = c->c0_len;
        bs.c0_why = c->c0_why;
        bs.chipset = c->chipset;
        bs.tool = c->be->tool;
        bs.pci_id = cfg32(c->cfg, 0);
        bs.subsys = cfg32(c->cfg, 0x2c);
        if (ci_bios_txt(&bs, &c->bios_txt, &c->bios_rep, &c->bsum)) c->oom = 1;
    }
}

/* ---------------------------------------------------------------- the switches on the outputs */

static void sleep_us(struct ci *c, u32 us)
{
    if (c->be->sleep_us) c->be->sleep_us(c->be->ctx, us);
}

/* engine/disp/nv50.c nv50_dac_power's wait: bit 31 clear, 2 s at most */
static nv_bool dac_wait(struct ci *c, u32 reg)
{
    u32 ms;
    for (ms = 0; ms < 2000u; ms++) {
        if (!(rd(c, reg) & 0x80000000u)) return NV_TRUE;
        sleep_us(c, 1000);
    }
    return NV_FALSE;
}

static void dac_power(struct ci *c, u32 dac, nv_bool pu)
{
    /* nv50_dac_power(normal false, pu, data/vsync/hsync false): the
     * "not attached" state in bits 22:16 */
    const u32 reg = 0x61a004u + dac * 0x800u;
    u32 state = 0x80000000u | ((0x40u * !pu) | 0x10u | 0x04u | 0x01u) << 16, field = 0xc0000000u | 0x00550000u, v;
    dac_wait(c, reg);
    v = rd(c, reg);
    wr(c, reg, (v & ~field) | state);
    dac_wait(c, reg);
}

/* /DACSENSE: engine/disp/nv50.c nv50_dac_sense (core/disp/disp.c) on each
 * DAC of an analog DCB output that no head owns */
static void dacsense(struct ci *c)
{
    u32 done = 0, i, loadval;
    if (!c->be->wr32 || !c->be->sleep_us) { note(c, "/DACSENSE: the backend has no writer or no sleep\n"); return; }
    if (!c->display) { note(c, "/DACSENSE: the display is off or absent\n"); return; }
    if (!c->bios_ok) { note(c, "/DACSENSE: no VBIOS image for the DCB\n"); return; }
    loadval = nv50_bios_dactestval(&c->bios);
    if (!loadval) loadval = 340;        /* dispnv50/disp.c nv50_dac_detect's default */
    for (i = 0; i < 32u; i++) {
        struct nv50_dcb_output o;
        u8 ver, len;
        u32 dac, armed, v;
        if (!nv50_dcb_outp_parse(&c->bios, (u8)i, &ver, &len, &o) || o.type == NV50_DCB_OUTPUT_EOL) break;
        if (o.type != NV50_DCB_OUTPUT_ANALOG) continue;
        for (dac = 0; dac < 3u; dac++) {
            if (!(o.or_ & (1u << dac)) || (done & (1u << dac))) continue;
            done |= 1u << dac;
            armed = rd(c, 0x610b5cu + dac * 8u) & 3u;
            if (armed) {
                note(c, "/DACSENSE: DAC%u skipped, head mask %x owns it\n", dac, armed);
                continue;
            }
            dac_power(c, dac, NV_TRUE);
            wr(c, 0x61a00cu + dac * 0x800u, 0x00100000u | (loadval & 0x000fffffu));
            sleep_us(c, 9500);
            v = rd(c, 0x61a00cu + dac * 0x800u);
            wr(c, 0x61a00cu + dac * 0x800u, 0);
            dac_power(c, dac, NV_FALSE);
            note(c, "/DACSENSE: DAC%u (DCB %u) with test value %u: 0x61a00c read %08x: %s\n", dac, i, loadval, v,
                 !(v & 0x80000000u) ? "no result" : (v & 0x38000000u) ? "LOAD SEEN" : "no load");
        }
    }
}

/* ---------------------------------------------------------------- I2C (subdev/i2c/bit.c over busnv50.c) */

static const u32 i2c_port_reg[] = {      /* busnv50.c by the I2C table's `drive` */
    0x00e138, 0x00e150, 0x00e168, 0x00e180, 0x00e254, 0x00e274, 0x00e764, 0x00e780, 0x00e79c, 0x00e7b8
};

struct bus { struct ci *c; u32 reg, data; };

static void drive(struct bus *b, u32 bit, int state)
{
    if (state) b->data |= bit; else b->data &= ~bit;
    wr(b->c, b->reg, b->data);
}
static int sense(struct bus *b, u32 bit) { return (rd(b->c, b->reg) & bit) != 0; }
static void dly(struct bus *b, u32 ns) { sleep_us(b->c, (ns + 500u) / 1000u); }

static int raise_scl(struct bus *b)
{
    u32 t = 2200u;                      /* T_TIMEOUT / T_RISEFALL */
    drive(b, 1, 1);
    do { dly(b, 1000); } while (!sense(b, 1) && --t);
    return t != 0;
}

static int i2c_start(struct bus *b)
{
    int r = 0;
    if (!sense(b, 1) || !sense(b, 2)) {
        drive(b, 1, 0);
        drive(b, 2, 1);
        if (!raise_scl(b)) r = -1;
    }
    drive(b, 2, 0);
    dly(b, 5000);
    drive(b, 1, 0);
    dly(b, 5000);
    return r;
}

static void i2c_stop(struct bus *b)
{
    drive(b, 1, 0);
    drive(b, 2, 0);
    dly(b, 1000);
    drive(b, 1, 1);
    dly(b, 5000);
    drive(b, 2, 1);
    dly(b, 5000);
}

static int bitw(struct bus *b, int sda)
{
    drive(b, 2, sda);
    dly(b, 1000);
    if (!raise_scl(b)) return -1;
    dly(b, 5000);
    drive(b, 1, 0);
    dly(b, 5000);
    return 0;
}

static int bitr(struct bus *b)
{
    int sda;
    drive(b, 2, 1);
    dly(b, 1000);
    if (!raise_scl(b)) return -1;
    dly(b, 5000);
    sda = sense(b, 2);
    drive(b, 1, 0);
    dly(b, 5000);
    return sda;
}

static int put_byte(struct bus *b, u32 byte)
{
    int i, r;
    for (i = 7; i >= 0; i--)
        if ((r = bitw(b, (byte >> i) & 1u)) < 0) return r;
    r = bitr(b);
    return r == 1 ? -1 : r;
}

static int get_byte(struct bus *b, u8 *byte, int last)
{
    int i, bit;
    *byte = 0;
    for (i = 7; i >= 0; i--) {
        if ((bit = bitr(b)) < 0) return bit;
        *byte = (u8)(*byte | bit << i);
    }
    return bitw(b, last);
}

/* a register read: write `reg`, repeated start, read n bytes */
static int i2c_rd(struct bus *b, u32 addr, u32 reg, u8 *buf, u32 n)
{
    u32 i;
    int r = i2c_start(b);
    if (!r) r = put_byte(b, addr << 1);
    if (!r) r = put_byte(b, reg);
    if (!r) r = i2c_start(b);
    if (!r) r = put_byte(b, (addr << 1) | 1u);
    for (i = 0; !r && i < n; i++) r = get_byte(b, &buf[i], i + 1u == n);
    i2c_stop(b);
    return r ? -1 : 0;
}

static int bus_open(struct ci *c, u32 index, struct bus *b, struct nv50_dcb_i2c *e)
{
    if (nv50_dcb_i2c_parse(&c->bios, (u8)index, e)) return -1;
    if ((e->type != NV50_DCB_I2C_NVIO_BIT && e->type != NV50_DCB_I2C_NV4E_BIT) || e->drive >= NV_ARRAY_SIZE(i2c_port_reg))
        return -1;
    b->c = c;
    b->reg = i2c_port_reg[e->drive];
    b->data = 0x00000007u;              /* busnv50.c nv50_i2c_bus_init */
    wr(c, b->reg, b->data);
    return 0;
}

/* /I2C: the addresses nouveau's therm/ic.c probes, one-byte reads of
 * register 0 (nvkm_probe_i2c), and the ID registers of an answer */
static void i2c_scan(struct ci *c)
{
    static const u8 addrs[] = { 0x18, 0x19, 0x1a, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x4c, 0x4d, 0x4e };
    u32 p, k;
    if (!c->be->wr32 || !c->be->sleep_us) { note(c, "/I2C: the backend has no writer or no sleep\n"); return; }
    if (!c->bios_ok) { note(c, "/I2C: no VBIOS image for the I2C table\n"); return; }
    for (p = 0; p < 16u; p++) {
        struct bus b;
        struct nv50_dcb_i2c e;
        u32 found = 0;
        if (bus_open(c, p, &b, &e)) continue;
        note(c, "/I2C: port %u (%06x):", p, b.reg);
        for (k = 0; k < sizeof addrs; k++) {
            u8 v, id[5];
            if (i2c_rd(&b, addrs[k], 0, &v, 1)) continue;
            found++;
            note(c, " %02x answers (reg 00 = %02x", (u32)addrs[k], (u32)v);
            if (!i2c_rd(&b, addrs[k], 0x3d, id, 3))
                note(c, ", 3d-3f %02x %02x %02x", (u32)id[0], (u32)id[1], (u32)id[2]);
            if (!i2c_rd(&b, addrs[k], 0xfe, &id[3], 2))
                note(c, ", fe-ff %02x %02x", (u32)id[3], (u32)id[4]);
            note(c, ")");
        }
        note(c, found ? "\n" : " no answer\n");
    }
}

/* /EDID: 128 bytes at 0x50 on each output's I2C port, and the first
 * extension block when the base block names one */
static void edid_read(struct ci *c)
{
    u32 i, ports = 0;
    if (!c->be->wr32 || !c->be->sleep_us) { note(c, "/EDID: the backend has no writer or no sleep\n"); return; }
    if (!c->bios_ok) { note(c, "/EDID: no VBIOS image for the DCB\n"); return; }
    for (i = 0; i < 32u && c->nedid < EDID_PORTS; i++) {
        struct nv50_dcb_output o;
        struct nv50_dcb_i2c e;
        struct bus b;
        struct edid *x;
        u8 ver, len;
        if (!nv50_dcb_outp_parse(&c->bios, (u8)i, &ver, &len, &o) || o.type == NV50_DCB_OUTPUT_EOL) break;
        if (o.type == NV50_DCB_OUTPUT_UNUSED || o.i2c_index >= 16u || (ports & (1u << o.i2c_index))) continue;
        ports |= 1u << o.i2c_index;
        if (bus_open(c, o.i2c_index, &b, &e)) { note(c, "/EDID: port %u is no bit-banged port\n", (u32)o.i2c_index); continue; }
        x = &c->edid[c->nedid];
        x->port = o.i2c_index;
        if (i2c_rd(&b, 0x50, 0, x->data, 128)) { note(c, "/EDID: port %u: no answer at 50\n", x->port); continue; }
        x->len = 128;
        if (x->data[126] && !i2c_rd(&b, 0x50, 0x80, x->data + 128, 128)) x->len = 256;
        c->nedid++;
    }
}

/* ---------------------------------------------------------------- the report: names */

static const char *outp_name(u32 t)
{
    switch (t) {
    case NV50_DCB_OUTPUT_ANALOG: return "ANALOG";
    case NV50_DCB_OUTPUT_TV: return "TV";
    case NV50_DCB_OUTPUT_TMDS: return "TMDS";
    case NV50_DCB_OUTPUT_LVDS: return "LVDS";
    case NV50_DCB_OUTPUT_DP: return "DP";
    default: return "other";
    }
}

static const char *conn_name(u32 t)
{
    switch (t) {
    case 0x00: return "VGA";
    case 0x01: return "DVI-A";
    case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x16: case 0x17: return "TV";
    case 0x20: case 0x21: case 0x22: return "DVI-I with TV";
    case 0x30: return "DVI-I";
    case 0x31: return "DVI-D";
    case 0x38: case 0x39: return "DMS-59";
    case 0x40: case 0x41: case 0x42: case 0x43: return "LVDS";
    case 0x45: return "TMDS (internal)";
    case 0x46: return "DisplayPort";
    case 0x47: return "eDP";
    case 0x48: return "mini DisplayPort";
    case 0x60: case 0x61: return "HDMI";
    case 0x63: return "mini HDMI";
    case 0xff: return "none";
    default: return "other";
    }
}

static const char *i2c_type_name(u32 t)
{
    switch (t) {
    case NV50_DCB_I2C_NV04_BIT: return "NV04 bit-banged";
    case NV50_DCB_I2C_NV4E_BIT: return "NV4E bit-banged";
    case NV50_DCB_I2C_NVIO_BIT: return "NVIO bit-banged";
    case NV50_DCB_I2C_NVIO_AUX: return "NVIO AUX (DisplayPort)";
    case NV50_DCB_I2C_UNUSED: return "unused";
    default: return "other";
    }
}

static const char *gpio_func_name(u32 f)
{
    switch (f) {
    case 0x04: case 0x05: case 0x06: case 0x1a: return "VID (voltage)";
    case 0x07: case 0x08: case 0x51: case 0x52: case 0x5e: case 0x5f: case 0x60: return "hotplug";
    case 0x09: return "fan";
    case 0x0c: return "TV DAC";
    case 0x11: return "THERM_EVENT_DETECT";
    case 0x3d: return "fan sense";
    case 0x4c: return "power alert";
    default: return "";
    }
}

static const char *extdev_name(u32 t)
{
    switch (t) {
    case 0x02: return "LM89";
    case 0x40: return "VT1103M";
    case 0x41: return "PX3540";
    case 0x42: return "VT1105M";
    case 0x4c: return "INA219";
    case 0x4d: return "INA209";
    case 0x4e: return "INA3221";
    case 0x70: return "ADT7473 (or LM64)";
    case 0x90: return "HDCP EEPROM";
    default: return "unknown to nouveau";
    }
}

static u32 popcount(u32 v)
{
    u32 n = 0;
    while (v) { n += v & 1u; v >>= 1; }
    return n;
}

static void mhz(struct ci_buf *r, const char *name, u32 khz, nv_bool ok)
{
    if (ok) ci_printf(r, "  %-8s %u.%03u MHz\n", name, khz / 1000u, khz % 1000u);
    else    ci_printf(r, "  %-8s not decoded\n", name);
}

/* ---------------------------------------------------------------- the report: sections */

static void sec(struct ci_buf *r, const char *name)
{
    ci_printf(r, "\n== %s\n", name);
}

static void rep_head(struct ci *c)
{
    struct ci_buf *r = &c->rep;
    const struct ci_time *t = &c->be->time;
    char sw[96];
    ci_printf(r, "NV50INFO report, format %u\n", CI_FORMAT);
    ci_printf(r, "Tool: %s, %s %s\n", c->be->tool ? c->be->tool : "?", W98NV50_NAME_STR, W98NV50_VERSION_STR);
    if (t->year) ci_printf(r, "Date: %04u-%02u-%02u %02u:%02u:%02u\n", t->year, t->month, t->day, t->hour, t->minute, t->second);
    else ci_puts(r, "Date: unknown\n");
    ci_printf(r, "Environment: %s\n", c->be->environment ? c->be->environment : "?");
    ci_printf(r, "Switches: %s\n", ci_switch_names(c->sw, sw, sizeof sw));
    if (c->res->cfg50_differs)
        ci_printf(r, "WARNING: CONFIG 0x50 NOT AS BEFORE: it was %08x, the PROM read cleared bit 0 and wrote %08x back, "
                  "and it reads %08x. Restart the PC before you use the graphics card.\n",
                  c->res->cfg50_was, c->res->cfg50_was, c->res->cfg50_now);
}

static void rep_pci(struct ci *c)
{
    struct ci_buf *r = &c->rep;
    const u8 *p = c->cfg;
    u32 i, cap, guard = 0;
    sec(r, "PCI");
    if (!c->cfg_ok) { ci_puts(r, "Card: the configuration space could not be read\n"); return; }
    ci_printf(r, "Card: %02x:%02x.%u, ID %04x:%04x rev %02x, class %02x%02x%02x, subsystem %04x:%04x\n", c->be->bus,
              c->be->dev, c->be->fn, cfg16(p, 0), cfg16(p, 2), (u32)p[8], (u32)p[11], (u32)p[10], (u32)p[9], cfg16(p, 0x2c),
              cfg16(p, 0x2e));
    ci_printf(r, "In the driver's INF: %s\n", inf_offers((u32)cfg16(p, 0) | (u32)cfg16(p, 2) << 16));
    ci_printf(r, "Command %04x, status %04x, IRQ line %02x pin %02x\n", cfg16(p, 4), cfg16(p, 6), (u32)p[0x3c], (u32)p[0x3d]);
    for (i = 0; i < 6u; i++) {
        u32 v = cfg32(p, 0x10 + i * 4u);
        nv_bool is64 = i < 5u && (v & 7u) == 4u;
        if (!v && !c->barsize_how[i]) continue;
        if (v & 1u) ci_printf(r, "BAR%u: I/O %04x", i, v & ~3u);
        else if ((v & 6u) == 4u) ci_printf(r, "BAR%u: memory %08x%08x, 64-bit%s", i, cfg32(p, 0x14 + i * 4u), v & ~15u,
                                          v & 8u ? ", prefetchable" : "");
        else ci_printf(r, "BAR%u: memory %08x, 32-bit%s", i, v & ~15u, v & 8u ? ", prefetchable" : "");
        if (c->barsize_how[i]) {
            u64 s = c->barsize[i];
            if (s >= 0x100000u) ci_printf(r, ", %u MiB", (u32)(s >> 20));
            else ci_printf(r, ", %u bytes", (u32)s);
            ci_puts(r, c->barsize_how[i] == 2 ? " (/BARSIZE)\n" : " (the backend)\n");
        } else {
            ci_puts(r, ", size unknown\n");
        }
        if (is64) i++;
    }
    ci_printf(r, "ROM BAR: %08x", cfg32(p, 0x30));
    if (c->barsize_how[6]) ci_printf(r, ", %u KiB%s", (u32)(c->barsize[6] >> 10), c->barsize_how[6] == 2 ? " (/BARSIZE)" : "");
    ci_puts(r, "\n");
    ci_printf(r, "ROM shadow (config 0x50 bit 0): %s\n", (p[0x50] & 1u) ? "ON: PROM reads garbage" : "off");
    cap = (cfg16(p, 6) & 0x10u) ? p[0x34] & 0xfcu : 0;
    while (cap >= 0x40u && cap < 0xfcu && guard++ < 48u) {
        u32 id = p[cap];
        if (id == 0x10u && cap + 0x14u <= 256u) {
            static const char *const gts[] = { "?", "2.5", "5", "8", "16" };
            u32 lc = cfg32(p, cap + 0x0cu), ls = cfg16(p, cap + 0x12u), ms = lc & 15u, cs = ls & 15u;
            ci_printf(r, "PCIe at %02x: link up to x%u at %s GT/s, now x%u at %s GT/s\n", cap, (lc >> 4) & 0x3fu,
                      gts[ms < 5u ? ms : 0], (ls >> 4) & 0x3fu, gts[cs < 5u ? cs : 0]);
        } else {
            ci_printf(r, "Capability %02x at %02x\n", id, cap);
        }
        cap = p[cap + 1u] & 0xfcu;
    }
    if (c->br_ok)
        ci_printf(r, "Bridge: %02x:%02x.%u, ID %04x:%04x, bridge control %04x: VGA forwarding %s\n", c->br_bus, c->br_dev,
                  c->br_fn, cfg16(c->br, 0), cfg16(c->br, 2), cfg16(c->br, 0x3e), (c->br[0x3e] & 8u) ? "on" : "off");
    else
        ci_printf(r, "Bridge: %s\n", c->be->bus ? "not found" : "none (bus 0)");
    ci_printf(r, "Primary VGA: %s (%s)\n", c->primary ? "yes" : "no", c->be->primary_known ? "the backend's knowledge" :
              c->br_ok ? "the bridge's VGA forwarding" : "the card's I/O and memory decode");
}

static void rep_ctxprog(struct ci *c);

static void rep_chip(struct ci *c)
{
    struct ci_buf *r = &c->rep;
    const struct chip *ch = chip_find(c->chipset);
    u32 i, now_lo, now_hi;
    nv_bool posted, drv = NV_FALSE;
    sec(r, "Chip");
    ci_printf(r, "BOOT0: %08x, chipset %02x", c->boot0, c->chipset);
    if (ch) ci_printf(r, " (%s: %s)\n", ch->name, ch->cards);
    else ci_puts(r, "\n");
    if (c->stopped) {
        ci_printf(r, "STOPPED: %s. No other register was read.\n",
                  c->boot0 == 0 ? "BOOT0 reads 0 (no card, or one that is off)" :
                  c->boot0 == 0xffffffffu ? "BOOT0 reads ffffffff (the card does not answer)" :
                  "the chipset is not one of the NV50 family (Tesla)");
        return;
    }
    ci_printf(r, "The driver's chip: %s\n", c->chipset == 0x92 ? "yes (G92 and G92b)" :
              "no (it runs chipset 92, the G92, only: docs/plans/tesla.md section 4)");
    ci_printf(r, "PMC_ENABLE %08x, PMC_INTR %08x, PMC_INTR_EN %08x\n", c->pmc_enable, r0(c, 0x100), r0(c, 0x140));
    /* the state flags (docs/plans/tesla.md section 3.4) */
    rv(c, 0x009400, &now_lo);
    rv(c, 0x009410, &now_hi);
    if (c->ptimer0)
        ci_printf(r, "PTIMER: %08x%08x, then %08x%08x: %s\n", c->ptimer0_hi, c->ptimer0_lo, now_hi, now_lo,
                  now_lo != c->ptimer0_lo || now_hi != c->ptimer0_hi ? "running" : "STANDS STILL");
    posted = c->ptimer0 && (now_lo != c->ptimer0_lo || now_hi != c->ptimer0_hi) && (c->pmc_enable & PMC_EN_PFB) &&
             r0(c, 0x10020c) != 0;
    ci_puts(r, "State:");
    if (!posted) {
        ci_puts(r, " NOT POSTED (PTIMER stands still, PFB off or VRAM size 0): nothing has run the VBIOS's init scripts\n");
        if (c->cold) {
            ci_puts(r, "Nothing else was read: on a card nobody has POSTed a read can hang the PC.\n");
            return;
        }
    } else {
        /* a driver's state now: PGRAPH on, BAR1 or BAR3 in VM mode. A BAR
         * channel in 0x1704 alone outlives the driver: a POST does not clear
         * it, nor does the VM's bus reset (docs/hw/basics.md "POST and reset
         * behaviour"), so it says a driver ran, not that its state is here */
        static const char *const what[] = { "PGRAPH is on in PMC_ENABLE", "BAR1 in VM mode (0x1708)",
                                             "BAR3 in VM mode (0x170c)", "a BAR channel (0x1704)" };
        nv_bool on[4];
        on[0] = (c->pmc_enable & PMC_EN_PGRAPH) != 0;
        on[1] = (r0(c, 0x001708) & 0x80000000u) != 0;
        on[2] = (r0(c, 0x00170c) & 0x80000000u) != 0;
        on[3] = r0(c, 0x001704) != 0;
        if (on[0] || on[1] || on[2]) {
            ci_puts(r, " a driver has run:");
            for (i = 0; i < 4u; i++)
                if (on[i]) { ci_printf(r, "%s %s", drv ? "," : "", what[i]); drv = NV_TRUE; }
        } else if (on[3]) {
            ci_puts(r, " after POST, but a driver ran before: 0x1704 keeps a BAR channel (PGRAPH is off, BAR1 and BAR3 "
                    "are linear; neither a POST nor a VM's bus reset clears 0x1704)");
        } else {
            ci_puts(r, " after POST only (the VBIOS's state, what the driver meets)");
        }
        ci_puts(r, "\n");
    }
    ci_printf(r, "PBUS 0x1700 %08x (PRAMIN window), 0x1704 %08x, 0x1708 %08x (BAR1 %s), 0x170c %08x (BAR3 %s)\n",
              r0(c, 0x1700), r0(c, 0x1704), r0(c, 0x1708), (r0(c, 0x1708) & 0x80000000u) ? "VM" : "linear", r0(c, 0x170c),
              (r0(c, 0x170c) & 0x80000000u) ? "VM" : "linear");
    ci_printf(r, "PBUS 0x1100 %08x, 0x1140 %08x\n", r0(c, 0x1100), r0(c, 0x1140));
    ci_printf(r, "Units 0x1540 %08x: TPCs %u (mask %02x), partitions %u (mask %02x), MPs per TPC %u\n", c->units,
              popcount(c->units & 0xffffu), c->units & 0xffffu, popcount((c->units >> 16) & 0xffu), (c->units >> 16) & 0xffu,
              popcount((c->units >> 24) & 3u));
    ci_printf(r, "0x1544 %08x, 0x1548 %08x, 0x154c %08x: display %s\n", r0(c, 0x1544), r0(c, 0x1548), c->u154c,
              c->chipset == 0x50 || (c->u154c & 4u) ? "present" : "ABSENT");
    rep_ctxprog(c);
}

/* The context program the driver's core generates for this chip and
 * 0x1540 (core/grctx.h, docs/hw/ctxprog.md "The generator in the core"):
 * the program's words and the context's size, what the core refuses, and
 * whether a card of ours has run the mask. The program only, no image. */
static void rep_ctxprog(struct ci *c)
{
    static u32 prog[NV50_GRCTX_PROG_MAX];
    struct ci_buf *r = &c->rep;
    struct nv50_grctx_dev dev;
    u32 len = 0, size = 0;
    const char *why, *card;
    int e;
    if (!nv50_grctx_known(c->chipset)) {
        ci_printf(r, "Context program: NONE: the generator knows no chipset %02x\n", c->chipset);
        return;
    }
    dev.chipset = c->chipset;
    dev.units = c->units;
    /* the generator reads the RAM type from 0xa0 on, and only GDDR5 matters
     * (fb/ramnv50.c nv50_ram_ctor: 0x100714 bits 2:0 = 4) */
    dev.ram_type = is_mcp(c->chipset) ? NV50_GRCTX_RAM_STOLEN :
                   (c->pmc_enable & PMC_EN_PFB) && (r0(c, 0x100714) & 7u) == 4u ? NV50_GRCTX_RAM_GDDR5 :
                   NV50_GRCTX_RAM_UNKNOWN;
    e = nv50_grctx_init(&dev, prog, NV50_GRCTX_PROG_MAX, &len, &size);
    why = e == NV50_GRCTX_ERR_PROG ? "a program longer than the code RAM's 512 words" :
          e != NV50_GRCTX_OK ? "the generator failed" : nv50_grctx_refuse(c->units, len, size);
    if (why) {
        ci_printf(r, "Context program: REFUSED for 0x1540 %08x: %s (%u words, context 0x%x bytes)\n", c->units, why,
                  len, size);
        return;
    }
    card = nv50_grctx_confirmed(c->chipset, c->units);
    ci_printf(r, "Context program: generated for mask %08x (0x1540 %08x), %u words, context 0x%x bytes; ",
              c->units & nv50_grctx_units_mask(c->chipset), c->units, len, size);
    if (card) ci_printf(r, "the mask is confirmed on %s\n", card);
    else ci_puts(r, "the mask is NOT confirmed on a card\n");
}

static void rep_memory(struct ci *c)
{
    struct ci_buf *r = &c->rep;
    static const char *const types[] = { "DDR1", "DDR2 or DDR3 (the VBIOS tells)", "GDDR3", "GDDR4", "GDDR5" };
    u32 amount, t, strap;
    sec(r, "Memory");
    if (!(c->pmc_enable & PMC_EN_PFB)) {
        ci_puts(r, "PFB is off in PMC_ENABLE: not read\n");
    } else {
        amount = r0(c, 0x10020c);
        t = r0(c, 0x100714) & 7u;
        /* fb/ramnv50.c nv50_ram_ctor */
        ci_printf(r, "VRAM 0x10020c %08x: %u MiB\n", amount, ((amount & 0xffffff00u) >> 20) | ((amount & 0xffu) << 12));
        ci_printf(r, "RAM type 0x100714 %08x: %s\n", r0(c, 0x100714), t < 5u ? types[t] : "unknown");
        ci_printf(r, "Partitions %u (0x1540 bits 23:16), ranks %u (0x100200 bit 2)\n", popcount((c->units >> 16) & 0xffu),
                  (r0(c, 0x100200) & 4u) ? 2u : 1u);
        ci_printf(r, "PFB 0x100200 %08x, 0x100204 %08x, 0x100250 %08x\n", r0(c, 0x100200), r0(c, 0x100204), r0(c, 0x100250));
        ci_printf(r, "Tag RAM 0x100320 %08x: %u cells\n", r0(c, 0x100320), r0(c, 0x100320) + 1u);
        if (is_mcp(c->chipset)) ci_printf(r, "Stolen memory 0x100e10 %08x, 0x100e14 %08x\n", r0(c, 0x100e10), r0(c, 0x100e14));
    }
    strap = r0(c, 0x101000);
    ci_printf(r, "Strap 0x101000 %08x: crystal %u kHz", strap, nv50_clk_crystal(strap));
    if (c->bios_ok && nv50_bios_ramcfg_count(&c->bios))
        ci_printf(r, ", VBIOS ramcfg group %u of %u", (u32)nv50_bios_ramcfg_index(&c->bios, strap), (u32)nv50_bios_ramcfg_count(&c->bios));
    else if (c->bios_ok)
        ci_puts(r, ", no ramcfg table in the VBIOS");
    ci_puts(r, "\n");
}

static void rep_clocks(struct ci *c)
{
    struct ci_buf *r = &c->rep;
    static const char *const divn[8] = { "none", "2", "4", "8", "16", "8", "16", "16" };
    struct nv50_clocks k;
    u32 st, en, cfg, in, div, temp, s1;
    sec(r, "Clocks and thermal");
    os_memset(&k, 0, sizeof k);
    k.r_strap = r0(c, 0x101000);
    k.r_mast = r0(c, 0x00c040);
    k.r_core[0] = r0(c, 0x004028); k.r_core[1] = r0(c, 0x00402c);
    k.r_shader[0] = r0(c, 0x004020); k.r_shader[1] = r0(c, 0x004024);
    k.r_mem[0] = r0(c, 0x004008); k.r_mem[1] = r0(c, 0x00400c);
    k.r_xpll[0] = r0(c, 0x004030); k.r_xpll[1] = r0(c, 0x004034);
    k.r_divs = r0(c, 0x004800);
    k.r_refpll = r0(c, 0x00e81c);
    nv50_clk_decode(c->chipset, &k);
    if (k.flags) {
        ci_puts(r, "Clocks as the PLLs are set (core/clk.c, nouveau's nv50_clk_read):\n");
        mhz(r, "core", k.core, (k.flags & NV50_CLKF_CORE) != 0);
        mhz(r, "shader", k.shader, (k.flags & NV50_CLKF_SHADER) != 0);
        mhz(r, "memory", k.memory, (k.flags & NV50_CLKF_MEMORY) != 0);
        mhz(r, "vdec", k.vdec, (k.flags & NV50_CLKF_VDEC) != 0);
        mhz(r, "host", k.host, (k.flags & NV50_CLKF_HOST) != 0);
    } else {
        ci_printf(r, "Clocks: chipset %02x is not decoded (core/clk.c knows 92); the registers are in REGS.TXT\n", c->chipset);
    }
    ci_printf(r, "  c040 %08x  nvpll 4028 %08x %08x  spll 4020 %08x %08x  mpll 4008 %08x %08x\n", k.r_mast, k.r_core[0],
              k.r_core[1], k.r_shader[0], k.r_shader[1], k.r_mem[0], k.r_mem[1]);
    ci_printf(r, "  xpll 4030 %08x %08x  divs 4800 %08x  refpll e81c %08x\n", k.r_xpll[0], k.r_xpll[1], k.r_divs, k.r_refpll);
    if (c->bios_ok && c->bios_runtime) {
        ci_puts(r, "Performance levels: " CI_NOT_JUDGED "\n");
    } else if (c->bios_ok) {
        u8 ver, hdr, cnt, len, snr, ssz;
        int i, best = -1;
        u32 best_d = 0xffffffffu;
        if (nv50_bios_perf_table(&c->bios, &ver, &hdr, &cnt, &len, &snr, &ssz)) {
            ci_printf(r, "Performance levels (VBIOS table version %02x, %u entries of %u bytes):\n", (u32)ver, (u32)cnt, (u32)len);
            for (i = 0; i < cnt; i++) {
                struct nv50_bios_perf e;
                u32 d;
                if (!nv50_bios_perf_parse(&c->bios, i, &ver, &e) || e.pstate == 0xff) continue;
                ci_printf(r, "  %u: pstate %02x  core %u  shader %u  memory %u  vdec %u MHz  fan %u %%  voltage id %02x\n",
                          (u32)i, (u32)e.pstate, e.core / 1000u, e.shader / 1000u, e.memory / 1000u, e.vdec / 1000u,
                          (u32)e.fanspeed, (u32)e.voltage);
                d = (e.core > k.core ? e.core - k.core : k.core - e.core) +
                    (e.shader > k.shader ? e.shader - k.shader : k.shader - e.shader) +
                    (e.memory > k.memory ? e.memory - k.memory : k.memory - e.memory);
                if (d < best_d) { best_d = d; best = i; }
            }
            if (k.flags && best >= 0 && best_d < 3000u) ci_printf(r, "The card runs at level %u's clocks\n", (u32)best);
            else if (k.flags) ci_puts(r, "The card runs at none of the levels: the VBIOS's boot clocks\n");
        } else {
            ci_puts(r, "Performance levels: no table (BIT 'P')\n");
        }
    }
    /* PTHERM's divider, as `nv50tool clocks` prints it (docs/hw/8800gt.md "The halved core clock") */
    st = r0(c, NV_PTHERM_FSRM_STATUS);
    en = r0(c, NV_PTHERM_CTRL_1);
    cfg = r0(c, NV_PTHERM_FSRM_CFG_5);
    in = r0(c, NV_PNVIO_PTHERM_INPUT);
    div = NV_PTHERM_FSRM_STATUS_DIV(st);
    ci_printf(r, "Thermal clock divider: 20048 %08x  20004 %08x  20074 %08x  e1f4 %08x  20000 %08x\n", st, en, cfg, in,
              r0(c, 0x020000));
    if (div || (st & (NV_PTHERM_FSRM_STATUS_PROTECT | NV_PTHERM_FSRM_STATUS_FORCED))) {
        nv_bool in1 = (en & NV_PTHERM_CTRL_1_ENABLE_INPUT_1) && (cfg & NV_PTHERM_FSRM_CFG_5_INPUT_1_DIV) &&
                      (in & NV_PNVIO_PTHERM_INPUT_STATE_1);
        ci_printf(r, "  THE CORE CLOCK IS DIVIDED BY %s%s\n", divn[div],
                  (st & NV_PTHERM_FSRM_STATUS_PROTECT) ? (in1 ? " (thermal protection, input 1 asserted)" : " (thermal protection)")
                                                       : " (forced)");
    } else {
        ci_puts(r, "  no divider active\n");
    }
    ci_printf(r, "Thermal input 1: %s, polarity bit NEG_1 %s, line %s\n",
              (en & NV_PTHERM_CTRL_1_ENABLE_INPUT_1) ? "ENABLED (0x20004 bit 1)" : "not enabled",
              (in & NV_PNVIO_PTHERM_INPUT_NEG_1) ? "set" : "clear", (in & NV_PNVIO_PTHERM_INPUT_STATE_1) ? "high" : "low");
    temp = r0(c, c->chipset == 0x50 ? 0x020014u : NV_PTHERM_SENSOR_TEMP);
    s1 = r0(c, NV_PTHERM_SENSOR_CFG1);
    ci_printf(r, "Sensor %06x: %u (degrees C when fuse 1a8 is 1)%s; 0x2000c %08x\n",
              c->chipset == 0x50 ? 0x020014u : NV_PTHERM_SENSOR_TEMP, temp,
              (!temp && (s1 & NV_PTHERM_SENSOR_CFG1_OFF)) ? ": THE SENSOR IS OFF (0x2000c bits 1:0)" : "", s1);
    {
        u32 f;
        if (rv(c, 0x0211a8, &f)) ci_printf(r, "Fuse 0x1a8 (/FUSE): %u: %s\n", f, f == 1u ? "the sensor is calibrated" : "the sensor is NOT used by nouveau");
    }
    ci_printf(r, "PWM 0: e114 %08x e118 %08x, PWM 1: e11c %08x e120 %08x, GPIO e100 %08x\n", r0(c, 0xe114), r0(c, 0xe118),
              r0(c, 0xe11c), r0(c, 0xe120), r0(c, 0xe100));
    if (is_gt21x(c->chipset))
        ci_printf(r, "Tachometer e720 %08x e724 %08x e728 %08x\n", r0(c, 0xe720), r0(c, 0xe724), r0(c, 0xe728));
}

static u8 img_rd8(void *ctx, u32 off)
{
    const struct nv50_bios *b = (const struct nv50_bios *)ctx;
    return off < b->size ? b->data[off] : 0;
}

/* gpio/nv50.c nv50_gpio_sense, from the recorded registers: -1 unknown */
static int gpio_sense(const struct ci *c, u32 line)
{
    static const u32 regs[4] = { 0xe104, 0xe108, 0xe280, 0xe284 };
    u32 v;
    if (line >= 32u || !rv(c, regs[line >> 3], &v)) return -1;
    return (v & (4u << ((line & 7u) << 2))) != 0;
}

static void vbios_tables(struct ci_buf *r, const struct nv50_bios *b, const struct ci *c, nv_bool runtime);

static void rep_vbios(struct ci *c)
{
    struct ci_buf *r = &c->rep;
    const struct nv50_bios *b = &c->bios;
    struct nv50_bios_image im;
    int i;
    sec(r, "VBIOS");
    if (c->prom && c->prom_len > 4u)
        ci_printf(r, "PROM: read, %u bytes by the image chain (FIRMWARE/PROM.ROM, not in the ZIP)\n", c->prom_len);
    else ci_printf(r, "PROM: not read: %s\n", c->prom_why ? c->prom_why : c->oom ? "out of memory" : "?");
    if (c->res->cfg50_cleared)
        ci_printf(r, "ROM shadow: config 0x50 was %08x, bit 0 cleared for the PROM read and %08x written back: %s %08x\n",
                  c->res->cfg50_was, c->res->cfg50_was, c->res->cfg50_differs ? "BUT IT READS" : "reads", c->res->cfg50_now);
    if (c->c0) ci_printf(r, "C0000h: read, %u bytes (FIRMWARE/C0000.ROM, not in the ZIP)\n", c->c0_len);
    else ci_printf(r, "C0000h: not read: %s\n", c->c0_why ? c->c0_why : "?");
    if (c->prom && c->prom_len > 4u && c->c0) {
        u32 n = c->prom_len < c->c0_len ? c->prom_len : c->c0_len, k, diff = 0, first = 0;
        for (k = 0; k < n; k++) if (c->prom[k] != c->c0[k]) { if (!diff) first = k; diff++; }
        if (diff) ci_printf(r, "PROM and C0000h: %u of the first %u bytes differ, the first at %05x\n", diff, n, first);
        else ci_printf(r, "PROM and C0000h: equal over the first %u bytes\n", n);
    }
    if (c->bios_rep.len) ci_put(r, c->bios_rep.p, c->bios_rep.len);
    if (!c->bios_ok) { ci_puts(r, "No image to decode\n"); return; }
    ci_printf(r, "Decoded from %s: version %02x.%02x.%02x.%02x.%02x, %u bytes, BIT at %04x\n", c->bios_src, (u32)b->ver_major,
              (u32)b->ver_chip, (u32)b->ver_minor, (u32)b->ver_micro, (u32)b->ver_patch, b->size, b->bit_offset);
    for (i = 0; nv50_bios_image(b, i, &im); i++) {
        u32 p = im.base + cfg16(b->data, im.base + 0x18u), sum = 0, k;
        for (k = im.base; k < im.base + im.size && k < b->size; k++) sum += b->data[k];
        ci_printf(r, "Image %u at %05x: %u bytes, code type %02x%s", (u32)i, im.base, im.size, (u32)im.type, im.last ? ", the last" : "");
        if (p + 8u <= b->size && !memcmp(&b->data[p], "PCIR", 4))
            ci_printf(r, ", PCIR %04x:%04x", cfg16(b->data, p + 4u), cfg16(b->data, p + 6u));
        ci_printf(r, ", checksum %02x%s\n", sum & 0xffu, (sum & 0xffu) ? " (NOT 0)" : "");
        if (im.last) break;
    }
    if (c->cfg_ok) {
        u32 p = cfg16(b->data, 0x18);
        if (p + 8u <= b->size && !memcmp(&b->data[p], "PCIR", 4))
            ci_printf(r, "PCIR ID against the card: %s\n", cfg16(b->data, p + 4u) == cfg16(c->cfg, 0) &&
                      cfg16(b->data, p + 6u) == cfg16(c->cfg, 2) ? "the same" : "DIFFERENT");
    }
    vbios_tables(r, b, c, c->bios_runtime);
}

/* The DCB's output entries, each line after `pre` */
static void dcb_entries(struct ci_buf *r, const struct nv50_bios *b, const char *pre)
{
    u8 ver, len;
    int i;
    for (i = 0; i < 32; i++) {
        struct nv50_dcb_output o;
        if (!nv50_dcb_outp_parse(b, (u8)i, &ver, &len, &o) || o.type == NV50_DCB_OUTPUT_EOL) break;
        if (o.type == NV50_DCB_OUTPUT_UNUSED) continue;
        ci_printf(r, "%s%u: %-6s or %x heads %x connector %u i2c %u location %u link %u hash %04x/%04x%s\n", pre, (u32)i,
                  outp_name(o.type), (u32)o.or_, (u32)o.heads, (u32)o.connector, (u32)o.i2c_index, (u32)o.location,
                  (u32)o.sorconf_link, (u32)o.hasht, (u32)o.hashm,
                  o.type == NV50_DCB_OUTPUT_ANALOG || o.type == NV50_DCB_OUTPUT_TMDS ? "" : " (not driven by core/disp)");
    }
}

/* The VBIOS's tables as the driver's parsers read them. `c` NULL: no card
 * (ci_vbios_tables, nv50tool dcb --rom): no line levels. A board whose
 * IDs pick a DCB fixup (nv50_bios_set_board) has the repaired entries
 * listed, then the ROM's. `runtime`: the copy at C0000h, whose thermal
 * table is reused or cut off (docs/hw/basics.md "Image"): the table and
 * the fan read "not judged" */
static void vbios_tables(struct ci_buf *r, const struct nv50_bios *b, const struct ci *c, nv_bool runtime)
{
    struct nv50_bit_entry P;
    u8 ver, hdr, cnt, len;
    int i;
    if (nv50_bios_dactestval(b)) ci_printf(r, "DAC load test value (BIT 'A'): %u\n", nv50_bios_dactestval(b));
    else ci_puts(r, "DAC load test value: none in BIT 'A' (nouveau's default 340)\n");
    /* DCB outputs and what core/disp drives */
    if (nv50_dcb_table(b, &ver, &hdr, &cnt, &len)) {
        ci_printf(r, "DCB %u.%u, %u entries of %u bytes:\n", (u32)ver >> 4, (u32)ver & 15u, (u32)cnt, (u32)len);
        dcb_entries(r, b, "  ");
        if (nv50_dcb_fixup(b)) {
            /* the board's IDs pick nouveau's fixup: the entries above are
             * the repaired ones the driver uses, the ROM's follow */
            struct nv50_bios rom = *b;
            rom.pci_id = rom.subsys = 0;
            ci_printf(r, "DCB repaired for the %s as nouveau does (nouveau_bios.c apply_dcb_encoder_quirks); "
                         "the ROM's entries:\n", nv50_dcb_fixup(b));
            dcb_entries(r, &rom, "  ROM ");
        }
    } else {
        ci_puts(r, "DCB: none\n");
    }
    if (nv50_conn_table(b, &ver, &hdr, &cnt, &len)) {
        ci_printf(r, "Connectors (table %u.%u):\n", (u32)ver >> 4, (u32)ver & 15u);
        for (i = 0; i < cnt; i++) {
            struct nv50_conn_entry ce;
            struct nv50_dcb_gpio g;
            u8 f, gv, gl;
            if (!nv50_conn_parse(b, (u8)i, &ver, &len, &ce) || ce.type == 0xff) continue;
            f = nv50_conn_hpd_func(ce.hpd);
            ci_printf(r, "  %u: %s (type %02x), location %u, hotplug bits %02x", (u32)i, conn_name(ce.type), (u32)ce.type,
                      (u32)ce.location, (u32)ce.hpd);
            if (f != NV50_DCB_GPIO_UNUSED && nv50_dcb_gpio_match(b, f, 0xff, &gv, &gl, &g)) {
                int s = c ? gpio_sense(c, g.line) : -1;
                ci_printf(r, " -> GPIO function %02x line %u: %s\n", (u32)f, (u32)g.line,
                          !c ? "no card" : s < 0 ? "level not read" : s == (g.log1 & 1) ? "PLUGGED" : "not plugged");
            } else {
                ci_puts(r, ": no hotplug line\n");
            }
        }
    }
    if (nv50_dcb_i2c_table(b, &ver, &hdr, &cnt, &len)) {
        ci_printf(r, "I2C ports (table %u.%u, header byte 4 = %02x):\n", (u32)ver >> 4, (u32)ver & 15u,
                  (u32)nv50_bios_rd08(b, nv50_dcb_i2c_table(b, &ver, &hdr, &cnt, &len) + 4u));
        for (i = 0; i < cnt; i++) {
            struct nv50_dcb_i2c e;
            if (nv50_dcb_i2c_parse(b, (u8)i, &e) || e.type == NV50_DCB_I2C_UNUSED) continue;
            ci_printf(r, "  %u: %s, drive %u sense %u share %02x auxch %u", (u32)i, i2c_type_name(e.type), (u32)e.drive,
                      (u32)e.sense, (u32)e.share, (u32)e.auxch);
            if ((e.type == NV50_DCB_I2C_NVIO_BIT || e.type == NV50_DCB_I2C_NV4E_BIT) && e.drive < NV_ARRAY_SIZE(i2c_port_reg)) {
                ci_printf(r, ", port %06x", i2c_port_reg[e.drive]);
                if (c) ci_printf(r, " (reads %08x)", r0(c, i2c_port_reg[e.drive]));
            }
            ci_puts(r, "\n");
        }
    }
    if (nv50_dcb_gpio_table(b, &ver, &hdr, &cnt, &len)) {
        ci_printf(r, "GPIO (table %u.%u):\n", (u32)ver >> 4, (u32)ver & 15u);
        for (i = 0; i < cnt; i++) {
            struct nv50_dcb_gpio g;
            int s;
            if (!nv50_dcb_gpio_parse(b, i, &ver, &len, &g) || g.func == NV50_DCB_GPIO_UNUSED) continue;
            s = c ? gpio_sense(c, g.line) : -1;
            ci_printf(r, "  %u: function %02x%s%s, line %u, log %u/%u, param %u", (u32)i, (u32)g.func,
                      *gpio_func_name(g.func) ? " " : "", gpio_func_name(g.func), (u32)g.line, (u32)g.log0, (u32)g.log1,
                      (u32)g.param);
            if (c) ci_printf(r, ", level %s", s < 0 ? "?" : s ? "1" : "0");
            ci_puts(r, "\n");
        }
    }
    {
        struct nv50_bios_extdev x;
        u32 n = 0;
        ci_puts(r, "External devices:");
        for (i = 0; !nv50_bios_extdev_parse(b, i, &x) && i < 64; i++)
            if (x.type != NV50_EXTDEV_NONE) {
                ci_printf(r, "\n  %u: type %02x %s at %02x (7-bit) on the %s I2C port", (u32)i, (u32)x.type, extdev_name(x.type),
                          (u32)x.addr >> 1, x.bus ? "secondary" : "primary");
                n++;
            }
        ci_puts(r, n ? "\n" : " none\n");
    }
    /* bios/therm.c therm_table: every entry, raw */
    if (runtime) {
        ci_puts(r, "Thermal table: " CI_NOT_JUDGED "\n");
    } else if (nv50_bit_entry(b, 'P', &P) && (P.version == 1 || P.version == 2)) {
        u32 t = nv50_bios_rd32(b, P.offset + (P.version == 1 ? 12u : 16u));
        if (t && t + 4u < b->size) {
            u32 th = b->data[t + 1u], el = b->data[t + 2u], ec = b->data[t + 3u], k;
            ci_printf(r, "Thermal table at %04x, version %02x:", t, (u32)b->data[t]);
            for (k = 0; k < ec && el >= 3u && t + th + k * el + 3u <= b->size; k++) {
                const u8 *e = &b->data[t + th + k * el];
                u32 v = (u32)e[1] | (u32)e[2] << 8;
                if (e[0] == 0xff) continue;
                ci_printf(r, " %02x=%04x", (u32)e[0], v);
                if (e[0] == 0x04) ci_printf(r, " (critical %u C, hysteresis %u)", (v & 0xff0u) >> 4, v & 15u);
                if (e[0] == 0x22) ci_printf(r, " (duty %u-%u %%)", v & 0xffu, v >> 8);
                if (e[0] == 0x46) ci_printf(r, " (linear %u-%u C)", v & 0xffu, v >> 8);
                if (e[0] == 0x24) ci_puts(r, " (trip point)");
            }
            ci_puts(r, "\n");
        }
    }
    {
        struct nv50_rom rom;
        struct nv50_therm t;
        u32 line, l0, l1;
        rom.rd8 = img_rd8;
        rom.ctx = (void *)b;
        rom.size = b->size;
        char pts[200];
        int tr = runtime ? 0 : nv50_therm_parse(&rom, &t);
        if (runtime)
            ci_puts(r, "Fan: " CI_NOT_JUDGED "\n");
        else if (tr == NV50_OK && t.trip_mode) {
            nv50_therm_trip_text(&t, pts, sizeof pts);
            ci_printf(r, "Fan: a PWM fan with trip points on GPIO line %u: the driver runs them as nouveau does, %u-%u %%, "
                      "%s (trip mode runs on the GeForce 9800 GT)\n", t.line, (u32)t.min_duty, (u32)t.max_duty, pts);
        } else if (tr == NV50_OK)
            ci_printf(r, "Fan: a PWM fan in linear mode on GPIO line %u: the driver runs its curve, %u-%u %% over %u-%u C\n",
                      t.line, (u32)t.min_duty, (u32)t.max_duty, (u32)t.t_lo, (u32)t.t_hi);
        else if (t.trip_refused)
            ci_printf(r, "Fan: a PWM fan with trip points on GPIO line %u the driver leaves alone: %s\n", t.line,
                      t.trip_refused);
        else
            ci_puts(r, "Fan: no PWM fan with a curve in the VBIOS: the driver leaves the fan alone\n");
        if (nv50_therm_event_parse(&rom, &line, &l0, &l1))
            ci_printf(r, "THERM_EVENT_DETECT (GPIO function 11) on line %u, log %u/%u%s\n", line, l0, l1,
                      line == 9u && l0 == 3u && l1 == 2u ? ": an active-low input on PTHERM's input 1, as the 8800 GT's" : "");
    }
    {
        struct nv50_pll_limits pl;
        u32 k;
        for (k = 0; k < 2u; k++)
            if (!nv50_bios_pll_parse(b, NV50_PLL_VPLL0 + k, &pl))
                ci_printf(r, "VPLL%u limits: register %06x, VCO1 %u-%u kHz, VCO2 %u-%u kHz, P %u-%u\n", k, pl.reg,
                          pl.vco1.min_freq, pl.vco1.max_freq, pl.vco2.min_freq, pl.vco2.max_freq, (u32)pl.min_p, (u32)pl.max_p);
    }
}

static void rep_display(struct ci *c)
{
    struct ci_buf *r = &c->rep;
    u32 i;
    sec(r, "Display");
    if (!c->display) { ci_puts(r, "Not read: the display is off in PMC_ENABLE or absent in 0x154c\n"); return; }
    ci_printf(r, "0x610010 %08x, 0x610184 %08x, 0x610200 %08x (core channel), 0x6194e8 %08x, 0x619f04 %08x (ROM window)\n",
              r0(c, 0x610010), r0(c, 0x610184), r0(c, 0x610200), r0(c, 0x6194e8), r0(c, 0x619f04));
    for (i = 0; i < 3u; i++)
        ci_printf(r, "DAC%u 0x%06x %08x, control 0x%06x %08x\n", i, 0x61a004u + i * 0x800u, r0(c, 0x61a004u + i * 0x800u),
                  0x610b5cu + i * 8u, r0(c, 0x610b5cu + i * 8u));
    for (i = 0; i < 4u; i++)
        ci_printf(r, "SOR%u 0x%06x %08x, 0x%06x %08x\n", i, 0x61c004u + i * 0x800u, r0(c, 0x61c004u + i * 0x800u),
                  0x61c030u + i * 0x800u, r0(c, 0x61c030u + i * 0x800u));
    for (i = 0; i < 3u; i++)
        ci_printf(r, "PIOR%u 0x%06x %08x\n", i, 0x61e004u + i * 0x800u, r0(c, 0x61e004u + i * 0x800u));
    for (i = 0; i < 2u; i++)
        ci_printf(r, "VPLL%u 0x%06x %08x %08x %08x\n", i, 0x614100u + i * 0x800u, r0(c, 0x614100u + i * 0x800u),
                  r0(c, 0x614104u + i * 0x800u), r0(c, 0x614108u + i * 0x800u));
    if (c->cfg_ok) {
        u32 lo = cfg32(c->cfg, 0x1c), hi = (lo & 6u) == 4u ? cfg32(c->cfg, 0x20) : 0, bar3 = lo & ~15u;
        ci_printf(r, "BAR3 + 16 MiB: %08x%08x (the VBE framebuffer's address on the supported cards)\n", hi, bar3 + 0x1000000u);
        if (c->be->vbe_physbase)
            ci_printf(r, "VBE PhysBasePtr %08x: %s\n", c->be->vbe_physbase,
                      !hi && c->be->vbe_physbase == bar3 + 0x1000000u ? "BAR3 + 16 MiB, as on the supported cards" : "NOT BAR3 + 16 MiB");
    }
}

/* does REPORT.TXT so far hold this text? */
static nv_bool rep_has(const struct ci *c, const char *what)
{
    u32 n = (u32)strlen(what), i;
    for (i = 0; i + n <= c->rep.len; i++)
        if (c->rep.p[i] == what[0] && !memcmp(c->rep.p + i, what, n)) return NV_TRUE;
    return NV_FALSE;
}

/* One line for the person at the screen: what to expect of the driver on
 * this card. It judges what the report above it found and nothing more:
 * tools/cardinfo/check gives the verdict a maintainer answers with. Every
 * line fits a screen row behind the summary's two spaces. */
static void rep_verdict(struct ci *c)
{
    struct ci_buf *r = &c->rep;
    const u8 *p = c->cfg;
    const struct nv50_board *b;
    sec(r, "Verdict");
    if (!c->cfg_ok) { ci_puts(r, "Verdict: none: the card could not be read. Please send the report.\n"); return; }
    if (cfg16(p, 0) != 0x10deu) { ci_puts(r, "Verdict: no: this is not an NVIDIA card.\n"); return; }
    if (c->stopped && (c->boot0 == 0 || c->boot0 == 0xffffffffu)) {
        ci_puts(r, "Verdict: none: the card did not answer. Please send the report.\n");
        return;
    }
    if (c->stopped) { ci_puts(r, "Verdict: no: the driver does not support this card's chip.\n"); return; }
    if (c->chipset != 0x92u) {
        ci_puts(r, "Verdict: not yet: the driver runs on the G92 chip only. Send the report.\n");
        return;
    }
    if (c->cold) {
        ci_puts(r, "Verdict: not known yet: nothing has started the card (not POSTed), so only its ID was read. Make it "
                   "the PC's display card, start the PC and run NV50INFO again (on Linux: nv50tool post, or a VM start, "
                   "first).\n");
        return;
    }
    if (rep_has(c, "NOT PORTED") || rep_has(c, "WALKS STOP")) {
        ci_puts(r, "Verdict: not yet: the card's BIOS asks for steps the driver lacks.\n");
        return;
    }
    b = nv50_board_find((u32)cfg16(p, 0) | (u32)cfg16(p, 2) << 16);
    if (!b) ci_puts(r, "Verdict: the chip fits, the kit has no entry for this ID. Send the report.\n");
    else if (b->confirmed) ci_puts(r, "Verdict: supported. Install with NV50.INF (INSTALL.TXT section 4).\n");
    else ci_puts(r, "Verdict: worth a try with TRY\\NV50TRY.INF (INSTALL.TXT section 10).\n");
}

static void rep_switches(struct ci *c)
{
    struct ci_buf *r = &c->rep;
    u32 i, k;
    if (!c->swtxt.len && !c->nedid) return;
    sec(r, "Switches");
    if (c->swtxt.len) ci_put(r, c->swtxt.p, c->swtxt.len);
    for (i = 0; i < c->nedid; i++) {
        const u8 *e = c->edid[i].data;
        u32 sum = 0;
        for (k = 0; k < 128u; k++) sum += e[k];
        ci_printf(r, "/EDID: port %u: %u bytes (EDID%c.BIN), header %s, checksum %s", c->edid[i].port, c->edid[i].len,
                  (int)"0123456789ABCDEF"[c->edid[i].port & 15u], e[0] == 0 && e[1] == 0xff && e[7] == 0 ? "ok" : "BAD", (sum & 0xffu) ? "BAD" : "ok");
        ci_printf(r, ", maker %c%c%c, product %04x\n", (u32)('@' + ((e[8] >> 2) & 31u)),
                  (u32)('@' + (((e[8] & 3u) << 3) | (e[9] >> 5))), (u32)('@' + (e[9] & 31u)), cfg16(e, 10));
    }
}

void ci_vbios_tables(const struct nv50_bios *b, struct ci_buf *out, nv_bool runtime)
{
    ci_printf(out, "VBIOS %02x.%02x.%02x.%02x.%02x, %u bytes, BIT at %04x\n", (u32)b->ver_major, (u32)b->ver_chip,
              (u32)b->ver_minor, (u32)b->ver_micro, (u32)b->ver_patch, b->size, b->bit_offset);
    vbios_tables(out, b, NULL, runtime);
    ci_vbios_more(b, out, runtime);
}

void ci_screen_summary(const u8 *data, u32 len, struct ci_buf *out)
{
    static const char *const want[] = {
        "Card: ", "In the driver's INF: ", "BOOT0: ", "STOPPED: ", "State: ", "VRAM ", "Context program: ",
        "PROM: ", "C0000h: ", "ROM shadow: ", "WARNING: ", "Init scripts", "Thermal input: ", "Verdict: ",
    };
    u32 i = 0, k;
    while (i < len) {
        u32 j = i;
        while (j < len && data[j] != '\n') j++;
        for (k = 0; k < NV_ARRAY_SIZE(want); k++) {
            u32 n = (u32)strlen(want[k]);
            if (j - i >= n && !memcmp(data + i, want[k], n)) {
                ci_puts(out, "  ");
                ci_put(out, data + i, j - i);
                ci_puts(out, "\n");
            }
        }
        i = j + 1;
    }
}

/* ---------------------------------------------------------------- switches */

static const struct { const char *name; u32 bit; } switches[] = {
    { "FUSE", CI_SW_FUSE }, { "BARSIZE", CI_SW_BARSIZE }, { "DACSENSE", CI_SW_DACSENSE },
    { "I2C", CI_SW_I2C }, { "EDID", CI_SW_EDID }, { "DEEP", CI_SW_ALL },
};

static int upper_eq(const char *a, const char *b)
{
    while (*a && *b) {
        char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a;
        if (x != *b) return 0;
        a++; b++;
    }
    return !*a && !*b;
}

int ci_parse_switch(const char *arg, u32 *sw)
{
    u32 i;
    if (*arg == '/' || *arg == '-') arg++;
    if (*arg == '-') arg++;
    for (i = 0; i < NV_ARRAY_SIZE(switches); i++)
        if (upper_eq(arg, switches[i].name)) { *sw |= switches[i].bit; return 1; }
    return 0;
}

const char *ci_switch_names(u32 sw, char *buf, u32 size)
{
    u32 i, n = 0;
    buf[0] = 0;
    for (i = 0; i + 1u < NV_ARRAY_SIZE(switches); i++) {
        u32 l = (u32)strlen(switches[i].name);
        if (!(sw & switches[i].bit) || n + l + 3u > size) continue;
        if (n) buf[n++] = ' ';
        buf[n++] = '/';
        memcpy(buf + n, switches[i].name, l);
        n += l;
        buf[n] = 0;
    }
    if (!n && size > 4u) memcpy(buf, "none", 5);
    return buf;
}

/* ---------------------------------------------------------------- the files */

#define MAX_FILES 32u

struct pkg {
    struct ci_zip_entry e[MAX_FILES];
    char names[MAX_FILES][24];
    u32 n;
};

static void add(struct pkg *p, const char *name, const u8 *data, u32 len)
{
    if (p->n == MAX_FILES || strlen(name) >= sizeof p->names[0]) return;
    strcpy(p->names[p->n], name);
    p->e[p->n].name = p->names[p->n];
    p->e[p->n].data = data;
    p->e[p->n].len = len;
    p->n++;
}

static int put(struct ci *c, const char *name, const u8 *data, u32 len)
{
    char path[40];
    if (strlen(name) > 28u) return -1;
    strcpy(path, "NV50INFO/");
    strcat(path, name);
    c->res->files++;
    if (c->be->file(c->be->ctx, path, data, len)) { c->res->sink_error = 1; return -1; }
    return 0;
}

/* FIRMWARE/README.TXT, beside the images, for the card's owner (CR LF:
 * Notepad reads it) */
static const char firmware_readme[] =
    "NV50INFO: your graphics card's BIOS\r\n"
    "\r\n"
    "PROM.ROM is your card's BIOS as NV50INFO read it from the card's BIOS\r\n"
    "chip. C0000.ROM, when it is here, is the copy the PC runs from its\r\n"
    "memory. Keep them.\r\n"
    "\r\n"
    "They are not in NV50INFO.ZIP: the BIOS is the card maker's firmware,\r\n"
    "and NV50INFO has already read in it what we need. Please do not\r\n"
    "attach them to the issue. If the report shows something unexpected,\r\n"
    "we may ask you for them in your issue.\r\n";

int ci_report(const struct ci_backend *be, u32 switches, struct ci_result *res)
{
    struct ci *c;
    struct pkg *p;
    struct ci_buf zip;
    char hex[65], nm[24];
    u32 i;
    int rc = 0;

    memset(res, 0, sizeof *res);
    c = (struct ci *)calloc(1, sizeof *c);
    p = (struct pkg *)calloc(1, sizeof *p);
    if (!c || !p) { free(c); free(p); return -1; }
    c->be = be;
    c->sw = switches;
    c->res = res;
    ci_buf_init(&c->regs_txt);
    ci_buf_init(&c->pci_txt);
    ci_buf_init(&c->rep);
    ci_buf_init(&c->swtxt);
    ci_buf_init(&c->bios_txt);
    ci_buf_init(&c->bios_rep);
    ci_buf_init(&zip);

    pci_part(c);
    for (i = 0; i < 7u; i++)
        if (be->bar_size && !be->bar_size(be->ctx, i, &c->barsize[i]) && c->barsize[i]) c->barsize_how[i] = 1;
    if ((switches & CI_SW_BARSIZE) && c->cfg_ok) barsize(c);

    ci_printf(&c->regs_txt, "# NV50INFO REGS format %u\n", CI_FORMAT);
    ci_printf(&c->regs_txt, "# tool %s, %s %s\n", be->tool ? be->tool : "?", W98NV50_NAME_STR, W98NV50_VERSION_STR);
    walk(c);
    images(c);
    if (!c->stopped && !c->cold) {
        if (switches & CI_SW_DACSENSE) dacsense(c);
        if (switches & CI_SW_I2C) i2c_scan(c);
        if (switches & CI_SW_EDID) edid_read(c);
    }
    ci_printf(&c->regs_txt, "# end: %u registers\n", c->nregs);

    rep_head(c);
    rep_pci(c);
    rep_chip(c);
    if (!c->stopped && !c->cold) {
        rep_memory(c);
        rep_clocks(c);
        rep_display(c);
    }
    rep_vbios(c);
    rep_switches(c);
    rep_verdict(c);
    if (be->extra_text) {
        sec(&c->rep, "Backend");
        ci_puts(&c->rep, be->extra_text);
        if (c->rep.len && c->rep.p[c->rep.len - 1] != '\n') ci_puts(&c->rep, "\n");
    }

    /* the files, their hashes in REPORT.TXT, then REPORT.TXT and the ZIP */
    add(p, "NV50INFO/REGS.TXT", (const u8 *)c->regs_txt.p, c->regs_txt.len);
    add(p, "NV50INFO/PCI.TXT", (const u8 *)c->pci_txt.p, c->pci_txt.len);
    add(p, "NV50INFO/BIOS.TXT", (const u8 *)c->bios_txt.p, c->bios_txt.len);
    for (i = 0; i < c->nedid; i++) {
        /* EDIDn.BIN, n the I2C port in hex */
        strcpy(nm, "NV50INFO/EDID0.BIN");
        nm[13] = "0123456789ABCDEF"[c->edid[i].port & 15u];
        add(p, nm, c->edid[i].data, c->edid[i].len);
    }
    for (i = 0; i < be->n_extra_files; i++) {
        char full[24];
        if (strlen(be->extra_files[i].name) > 12u) continue;
        strcpy(full, "NV50INFO/");
        strcat(full, be->extra_files[i].name);
        add(p, full, be->extra_files[i].data, be->extra_files[i].len);
    }
    sec(&c->rep, "Files");
    for (i = 0; i < p->n; i++) {
        ci_sha256_hex(p->e[i].data, p->e[i].len, hex);
        ci_printf(&c->rep, "sha256 %s %s %u bytes\n", hex, p->e[i].name + 9, p->e[i].len);
    }
    sec(&c->rep, "Reads");
    ci_printf(&c->rep, "%u BAR0 reads, %u refused by the guard, %u writes; %u registers in REGS.TXT\n", res->reads,
              res->refused, res->writes, c->nregs);
    ci_puts(&c->rep, "End of report\n");

    if (c->oom || c->regs_txt.oom || c->pci_txt.oom || c->rep.oom || c->swtxt.oom || c->bios_txt.oom || c->bios_rep.oom) {
        rc = -1;
    } else {
        /* REPORT.TXT first in the ZIP: the file a person opens */
        struct ci_zip_entry all[MAX_FILES + 1];
        u32 n = 0;
        all[n].name = "NV50INFO/REPORT.TXT";
        all[n].data = (const u8 *)c->rep.p;
        all[n].len = c->rep.len;
        n++;
        for (i = 0; i < p->n; i++) all[n++] = p->e[i];
        for (i = 0; i < n && !rc; i++) rc = put(c, all[i].name + 9, all[i].data, all[i].len);
        if (!rc && ci_zip(&zip, all, n, ci_dos_time(be->time.hour, be->time.minute, be->time.second),
                          be->time.year ? ci_dos_date(be->time.year, be->time.month, be->time.day) : ci_dos_date(0, 0, 0)))
            rc = -1;
        if (!rc) {
            res->files++;
            if (be->file(be->ctx, "NV50INFO.ZIP", (const u8 *)zip.p, zip.len)) { res->sink_error = 1; rc = -1; }
        }
        /* the firmware: on the disk for its owner, never in the ZIP */
        if (!rc && c->prom && c->prom_len > 4u) rc = put(c, "FIRMWARE/PROM.ROM", c->prom, c->prom_len);
        if (!rc && c->c0) rc = put(c, "FIRMWARE/C0000.ROM", c->c0, c->c0_len);
        if (!rc && ((c->prom && c->prom_len > 4u) || c->c0))
            rc = put(c, "FIRMWARE/README.TXT", (const u8 *)firmware_readme, (u32)sizeof firmware_readme - 1u);
    }
    ci_buf_free(&zip);
    ci_buf_free(&c->regs_txt);
    ci_buf_free(&c->pci_txt);
    ci_buf_free(&c->rep);
    ci_buf_free(&c->swtxt);
    ci_buf_free(&c->bios_txt);
    ci_buf_free(&c->bios_rep);
    free(c->regs);
    free(c->prom);
    free(c->c0);
    free(c);
    free(p);
    return rc;
}
