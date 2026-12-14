/* SPDX-License-Identifier: MIT */
/*
 * devinit.c - what the VBIOS scripts need from the card, and the POST
 * sequence (bios.h). Ports: engine/disp/vga.c (NV50+ paths), devinit/
 * nv50.c (pll_set, preinit heuristic, init), gpio/nv50.c (reset),
 * bios/shadowrom.c (the image through PROM).
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Order, as nouveau's device init runs it (engine/device/base.c
 * nvkm_device_preinit/init with layout.h: devinit before gpio and i2c):
 *   1. nv50_devinit_preinit: post needed if CR00 and CR1A are both zero
 *      ("adaptor not initialised", devinit/nv50.c:96-103), or NvForcePost
 *   2. nvkm_lockvgac(false): CR3F = 0x57 (the extended CRTC registers)
 *   3. nv04_devinit_post -> nvbios_post(execute = post): nouveau walks the
 *      scripts even when not posting, without touching the card
 *   4. nv50_devinit_init: when posted, the first display script of every
 *      DCB output (devinit/nv50.c:120-135)
 * The GPIO and I2C subdevs initialise after this, which is why POST-time
 * I2C writes are dropped (init.c init_wri2cr).
 */
#include "nv50core/core.h"
#include "hw/nv50_regs_extra.h"
#include "bios/bios.h"

#define PCI_MIRROR_ROM_SHADOW 0x00088050u   /* PCI config 0x50 at 0x88000 (pci/g92.c cfg.addr) */

/* ---------------------------------------------------------------- VGA ports (vga.c, card_type >= NV_50) */

u8 nv50_vga_rd(struct nv50_core *c, u16 port)
{
    return nv_rd08(c, 0x601000u + port);
}

void nv50_vga_wr(struct nv50_core *c, u16 port, u8 v)
{
    nv_wr08(c, 0x601000u + port, v);
}

u8 nv50_vga_rdi(struct nv50_core *c, u16 port, u8 index)
{
    if (port == 0x03c4 || port == 0x03ce || port == 0x03d4) {
        nv50_vga_wr(c, port, index);
        return nv50_vga_rd(c, (u16)(port + 1));
    }
    return 0;
}

void nv50_vga_wri(struct nv50_core *c, u16 port, u8 index, u8 v)
{
    if (port == 0x03c4 || port == 0x03ce || port == 0x03d4) {
        nv50_vga_wr(c, port, index);
        nv50_vga_wr(c, (u16)(port + 1), v);
    }
}

nv_bool nv50_vga_lock(struct nv50_core *c, nv_bool lock)
{
    nv_bool locked;
    NV_SRC_SCOPE("engine/disp/vga.c:124 nvkm_lockvgac");
    locked = !nv50_vga_rdi(c, 0x03d4, 0x1f);
    nv50_vga_wri(c, 0x03d4, 0x3f, lock ? 0x99 : 0x57);
    NV_SRC_END();
    return locked;
}

/* ---------------------------------------------------------------- PLL (devinit/nv50.c nv50_devinit_pll_set) */

int nv50_devinit_pll_set(struct nv50_core *c, const struct nv50_bios *b, u32 type, u32 khz)
{
    struct nv50_pll_limits info;
    int N1 = 0, M1 = 0, N2 = 0, M2 = 0, P = 0;
    int ret;

    ret = nv50_bios_pll_parse(b, type, &info);
    if (ret) {
        os_err("vbios: pll %08x: failed to retrieve pll data, %d", type, ret);
        return ret;
    }
    if (!nv50_pll_calc(b, &info, khz, &N1, &M1, &N2, &M2, &P)) {
        os_err("vbios: pll %08x: failed pll calculation for %u kHz", info.reg, khz);
        return NV50_ERR_INVAL;
    }
    os_dbg("vbios: pll %08x (type %02x) = %u kHz: N1 %d M1 %d N2 %d M2 %d P %d",
           info.reg, info.type, khz, N1, M1, N2, M2, P);

    NV_SRC("subdev/devinit/nv50.c:56-77 nv50_devinit_pll_set");
    switch (info.type) {
    case NV50_PLL_VPLL0:
    case NV50_PLL_VPLL1:
        nv_wr32(c, info.reg + 0, 0x10000611);
        nv_mask(c, info.reg + 4, 0x00ff00ff, ((u32)M1 << 16) | (u32)N1);
        nv_mask(c, info.reg + 8, 0x7fff00ff, ((u32)P << 28) | ((u32)M2 << 16) | (u32)N2);
        break;
    case NV50_PLL_MEMORY:
        nv_mask(c, info.reg + 0, 0x01ff0000, ((u32)P << 22) | ((u32)info.bias_p << 19) | ((u32)P << 16));
        nv_wr32(c, info.reg + 4, ((u32)N1 << 8) | (u32)M1);
        break;
    default:
        nv_mask(c, info.reg + 0, 0x00070000, (u32)P << 16);
        nv_wr32(c, info.reg + 4, ((u32)N1 << 8) | (u32)M1);
        break;
    }
    return NV50_OK;
}

/* ---------------------------------------------------------------- GPIO (gpio/nv50.c) */

static const u32 nv50_gpio_reg[4] = { 0xe104, 0xe108, 0xe280, 0xe284 };

/* nv50_gpio_drive */
static void gpio_drive(struct nv50_core *c, u32 line, u32 dir, u32 out)
{
    u32 reg, shift;
    if (line >= 32) return;
    reg = nv50_gpio_reg[line >> 3];
    shift = (line & 7) << 2;
    nv_mask(c, reg, 3u << shift, (((dir ^ 1) << 1) | out) << shift);
}

int nv50_gpio_sense(struct nv50_core *c, u32 line)
{
    u32 shift, v;
    if (line >= 32) return -1;
    shift = (line & 7) << 2;
    NV_SRC("subdev/gpio/nv50.c:84-93 nv50_gpio_sense");
    v = nv_rd32(c, nv50_gpio_reg[line >> 3]);
    return (v & (4u << shift)) != 0;
}

/* nvkm_gpio_get: nvkm_gpio_find, the sense, compared with log[1] & 1 */
int nv50_gpio_get(struct nv50_core *c, const struct nv50_bios *b, u8 func, u8 line)
{
    struct nv50_dcb_gpio g;
    u8 ver, len;
    int s;
    if ((line == 0xff && func == 0xff) || !nv50_dcb_gpio_match(b, func, line, &ver, &len, &g)) return -1;
    s = nv50_gpio_sense(c, g.line);
    if (s < 0) return s;
    return s == (g.log1 & 1);
}

/* nvkm_gpio_set: the function's logic level for `state`, driven */
static void gpio_set(struct nv50_core *c, const struct nv50_bios *b, u8 func, u8 line, u32 state)
{
    struct nv50_dcb_gpio g;
    u8 ver, len, log;
    if (!nv50_dcb_gpio_match(b, func, line, &ver, &len, &g)) return;
    log = state ? g.log1 : g.log0;
    gpio_drive(c, g.line, (log & 0x02) != 0, log & 0x01);
}

void nv50_gpio_reset(struct nv50_core *c, const struct nv50_bios *b, u8 match)
{
    static const u32 regs[] = { 0xe100, 0xe28c };
    u8 ver, len;
    u32 entry;
    int ent = -1;

    NV_SRC("subdev/gpio/nv50.c:46-52 nv50_gpio_reset");
    while ((entry = nv50_dcb_gpio_entry(b, ++ent, &ver, &len)) != 0) {
        u32 data = nv50_bios_rd32(b, entry);
        u8  line = (u8)(data & 0x0000001f);
        u8  func = (u8)((data & 0x0000ff00) >> 8);
        u32 defs = (data & 0x01000000) != 0;
        u32 unk0 = (data & 0x02000000) != 0;
        u32 unk1 = (data & 0x04000000) != 0;
        u32 val = (unk1 << 16) | unk0;
        u32 reg = regs[line >> 4];
        u32 lsh = line & 0x0f;

        if (func == NV50_DCB_GPIO_UNUSED || (match != NV50_DCB_GPIO_UNUSED && match != func))
            continue;

        gpio_set(c, b, func, line, defs);
        nv_mask(c, reg, 0x00010001u << lsh, val << lsh);
    }
}

/* ---------------------------------------------------------------- the image (shadowrom.c) */

int nv50_bios_load_prom(struct nv50_core *c, struct nv50_bios *b, u8 *buf, u32 size)
{
    u32 shadow, i, strap;
    int r;

    /* nvbios_prom_init: the PCI ROM shadow off while reading PROM; the IFR
     * header check is for Turing+ (0x300000 then reads "NVGI"). */
    NV_SRC("subdev/bios/shadowrom.c:82 nvbios_prom_init -> pci/base.c:66 nvkm_pci_rom_shadow(false)");
    shadow = nv_rd32(c, PCI_MIRROR_ROM_SHADOW);
    nv_wr32(c, PCI_MIRROR_ROM_SHADOW, shadow & ~1u);
    NV_SRC("subdev/bios/shadowrom.c:42 nvbios_prom_read");
    for (i = 0; i + 4 <= size && i < NV_PROM__LEN; i += 4) {
        u32 v = nv_rd32(c, NV_PROM + i);
        buf[i + 0] = (u8)v;
        buf[i + 1] = (u8)(v >> 8);
        buf[i + 2] = (u8)(v >> 16);
        buf[i + 3] = (u8)(v >> 24);
    }
    NV_SRC("subdev/bios/shadowrom.c:61 nvbios_prom_fini -> nvkm_pci_rom_shadow(true)");
    nv_wr32(c, PCI_MIRROR_ROM_SHADOW, shadow);

    r = nv50_bios_parse(b, buf, size, c->chipset);
    if (r) return r;
    (void)nv50_bios_set_board(b, c->pci_id, c->subsys);

    /* engine/device/base.c:3385-3399: the timing crystal from the strap */
    strap = nv_rd32(c, 0x101000);
    b->crystal = nv50_clk_crystal(strap);   /* core/clk.c */
    return NV50_OK;
}

/* ---------------------------------------------------------------- POST (devinit/nv50.c, base.c) */

nv_bool nv50_devinit_needs_post(struct nv50_core *c)
{
    u8 cr00, cr1a;
    NV_SRC_SCOPE("subdev/devinit/nv50.c:98-99 nv50_devinit_preinit");
    cr00 = nv50_vga_rdi(c, 0x03d4, 0x00);
    cr1a = nv50_vga_rdi(c, 0x03d4, 0x1a);
    NV_SRC_END();
    os_info("vbios: CR00 %02x CR1A %02x: adaptor %s", cr00, cr1a,
            (!cr00 && !cr1a) ? "not initialised (POST needed)" : "initialised (already POSTed)");
    return !cr00 && !cr1a;
}

int nv50_devinit_post(struct nv50_core *c, const struct nv50_bios *b, nv_bool force, nv_bool *posted,
                      nv50_bios_op_fn on_op, void *ctx)
{
    struct nv50_dcb_output outp;
    struct nv50_bios_outp info;
    struct nv50_bios_init init;
    nv_bool post;
    u8 ver = 0xff, hdr, cnt, len;
    u32 ops, writes;
    int i = 0, ret;

    /* 1. nvkm_devinit_preinit: the heuristic, then the NvForcePost override */
    post = nv50_devinit_needs_post(c);
    if (force && !post) {
        os_warn("vbios: card looks POSTed; running the init tables anyway (--force)");
        post = NV_TRUE;
    }
    if (posted) *posted = post;

    /* 2. unlock the extended CRTC registers */
    nv50_vga_lock(c, NV_FALSE);

    /* 3. nvkm_devinit_post -> nvbios_post(execute = post) */
    ret = nv50_bios_post_scripts(b, c, post, on_op, ctx, &ops, &writes);
    os_info("vbios: init tables %s: %u opcodes, %u register writes%s", post ? "run" : "walked (dry run)",
            ops, writes, ret ? ", STOPPED on a refused opcode" : "");
    if (ret) return ret;
    if (!post) return NV50_OK;

    /* 4. nv50_devinit_init: the first display script of every DCB output */
    while (nv50_dcb_outp_parse(b, (u8)i, &ver, &len, &outp)) {
        if (nv50_bios_outp_match(b, outp.hasht, outp.hashm, &ver, &hdr, &cnt, &len, &info)) {
            int or_ = -1, bit;
            for (bit = 0; bit < 8; bit++)
                if (outp.or_ & (1u << bit)) { or_ = bit; break; }      /* ffs(outp.or) - 1 */
            os_info("vbios: dcb %d type %x or %x: display script 0 at 0x%04x", i, outp.type, outp.or_, info.script[0]);
            nv50_bios_init_setup(&init, b, c, info.script[0], NV_TRUE);
            init.outp = &outp;
            init.or_ = or_;
            init.link = outp.sorconf_link == 2;
            init.on_op = on_op;
            init.on_op_ctx = ctx;
            ret = nv50_bios_exec(&init);
            if (ret) return ret;
        }
        i++;
    }
    return NV50_OK;
}
