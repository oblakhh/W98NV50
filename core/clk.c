/* SPDX-License-Identifier: MIT */
/*
 * clk.c - the GPU's clocks as the PLLs are set, read only (api.h
 * NV50_IOCTL_CLOCKS_GET, `nv50tool clocks`).
 *
 * A port of nouveau's read paths for the G92 (chipset 0x92, g84_clk:
 * nvkm/subdev/clk/nv50.c nv50_clk_read with read_pll, read_pll_ref,
 * read_pll_src and read_div), and the timing crystal from the strap as
 * engine/device/base.c:3384-3399 determines it. Nothing here writes a
 * register: reclocking is a separate decision (the perf table's levels
 * are listed by nv50tool from the VBIOS, core/bios/tables.c
 * nv50_bios_perf_parse). Frequencies in kHz, as nouveau's.
 * nv50_clk_read reads the registers once, nv50_clk_decode works from
 * those values alone: the card-information report (tools/cardinfo)
 * decodes the registers it read itself.
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * The domains (nv50.c nv50_clk_read):
 *   core    0x004028/0x00402c "nvpll", post divider 0x004028 bits 18:16,
 *           source in 0x00c040 bits 1:0 (crystal, dom6, spll, nvpll)
 *   shader  0x004020/0x004024 "spll", post divider in 0x004020, source in
 *           0x00c040 bits 5:4
 *   memory  0x004008/0x00400c "mpll", post divider in 0x004008, bypass
 *           with 0x004008 bit 9
 *   vdec    a divider (0x004800 bits 10:8) of the core, the crystal or
 *           "xpll" 0x004030
 *   host    the PCIe reference (100 MHz) or hclk (277.78 MHz)
 *   dom6    href, hclk, or 3 * hclk divided (0x004800 bits 2:0)
 * Each PLL's reference is the PCIe clock or, on the G92, the reference
 * PLL 0x00e81c on the crystal: (crystal * N / M) >> P.
 */
#include "nv50core/core.h"

#define CLK_MAST    0x00c040u
#define CLK_DIVS    0x004800u           /* nv50.c read_div: 0x92, 0x94, 0x96 */
#define CLK_REFPLL  0x00e81cu
#define CLK_STRAP   0x101000u
#define CLK_HREF    100000u             /* nv_clk_src_href: the PCIe reference clock */

/* engine/device/base.c:3387-3399, chipset >= 0x17 */
u32 nv50_clk_crystal(u32 strap)
{
    switch (strap & 0x00400040u) {
    case 0x00000000u: return 13500;
    case 0x00000040u: return 14318;
    case 0x00400000u: return 27000;
    default:          return 25000;
    }
}

struct clk_ctx {
    const struct nv50_clocks *o;        /* the registers, read by nv50_clk_read */
    u32 crystal, mast;
};

static u32 hclk(void)
{
    return CLK_HREF * 27778u / 10000u;  /* nv_clk_src_hclk: 277780 kHz (fits u32: 2.78e9) */
}

/* nv50.c:52 read_pll_src, the 0x84/0x86/0x92 case */
static u32 pll_src(const struct clk_ctx *k)
{
    u32 coef = k->o->r_refpll, P = (coef & 0x00070000u) >> 16, N = (coef & 0x0000ff00u) >> 8,
        M = coef & 0x000000ffu;
    if (!M) return 0;
    return (k->crystal * N / M) >> P;
}

/* nv50.c:125 read_pll_ref */
static u32 pll_ref(const struct clk_ctx *k, u32 base)
{
    u32 src;
    switch (base) {
    case 0x004028u: src = (k->mast & 0x00200000u) != 0; break;
    case 0x004020u: src = (k->mast & 0x00400000u) != 0; break;
    case 0x004008u: src = (k->mast & 0x00010000u) != 0; break;
    case 0x004030u: src = (k->mast & 0x02000000u) != 0; break;
    default: return 0;
    }
    return src ? CLK_HREF : pll_src(k);
}

static u32 dom6(const struct clk_ctx *k);

/* a PLL's control and coefficient words as nv50_clk_read read them */
static const u32 *pll_regs(const struct clk_ctx *k, u32 base)
{
    switch (base) {
    case 0x004028u: return k->o->r_core;
    case 0x004020u: return k->o->r_shader;
    case 0x004008u: return k->o->r_mem;
    default:        return k->o->r_xpll;     /* 0x004030 */
    }
}

/* nv50.c:158 read_pll: VCO1 (N1/M1), and VCO2 (N2/M2) when bits 30 and 8
 * of the control word say so */
static u32 pll(const struct clk_ctx *k, u32 base)
{
    const u32 *r = pll_regs(k, base);
    u32 ctrl = r[0], coef = r[1], ref = pll_ref(k, base), freq = 0;
    u32 N2 = (coef & 0xff000000u) >> 24, M2 = (coef & 0x00ff0000u) >> 16, N1 = (coef & 0x0000ff00u) >> 8,
        M1 = coef & 0x000000ffu;
    if (base == 0x004028u && (k->mast & 0x00100000u)) return dom6(k);     /* not 0xa0 */
    if ((ctrl & 0x80000000u) && M1) {
        freq = ref * N1 / M1;
        if ((ctrl & 0x40000100u) == 0x40000000u) freq = M2 ? freq * N2 / M2 : 0;
    }
    return freq;
}

/* nv50.c:293 nv_clk_src_dom6, the 0x84..0x98 case; 0 for the source
 * nouveau does not know (0x04000000) */
static u32 dom6(const struct clk_ctx *k)
{
    u32 P = k->o->r_divs & 0x00000007u;
    switch (k->mast & 0x0c000000u) {
    case 0x00000000u: return CLK_HREF;
    case 0x08000000u: return hclk();
    case 0x0c000000u: return (hclk() * 3u) >> P;
    }
    return 0;
}

void nv50_clk_read(struct nv50_core *c, struct nv50_clocks *o)
{
    os_memset(o, 0, sizeof *o);
    o->r_strap = nv_rd32(c, CLK_STRAP);
    o->r_mast = nv_rd32(c, CLK_MAST);
    o->r_core[0] = nv_rd32(c, 0x004028u);
    o->r_core[1] = nv_rd32(c, 0x00402cu);
    o->r_shader[0] = nv_rd32(c, 0x004020u);
    o->r_shader[1] = nv_rd32(c, 0x004024u);
    o->r_mem[0] = nv_rd32(c, 0x004008u);
    o->r_mem[1] = nv_rd32(c, 0x00400cu);
    o->r_xpll[0] = nv_rd32(c, 0x004030u);
    o->r_xpll[1] = nv_rd32(c, 0x004034u);
    o->r_divs = nv_rd32(c, CLK_DIVS);
    o->r_refpll = nv_rd32(c, CLK_REFPLL);
    nv50_clk_decode(c->chipset, o);
}

void nv50_clk_decode(u32 chipset, struct nv50_clocks *o)
{
    struct clk_ctx k;
    u32 P;
    o->flags = 0;
    o->core = o->shader = o->memory = o->vdec = o->host = o->dom6 = 0;
    k.o = o;
    k.crystal = o->crystal = nv50_clk_crystal(o->r_strap);
    k.mast = o->r_mast;
    if (chipset != 0x92) return;        /* the paths below are the G92's (flags 0: nothing decoded) */

    /* nv50.c:211 host */
    switch (k.mast & 0x30000000u) {
    case 0x00000000u: o->host = CLK_HREF; break;
    case 0x20000000u:
    case 0x30000000u: o->host = hclk(); break;
    default: break;                     /* 0x10000000: unknown to nouveau */
    }
    if (o->host) o->flags |= NV50_CLKF_HOST;

    /* nv50.c:219 core */
    P = (k.mast & 0x00100000u) ? 0 : (o->r_core[0] & 0x00070000u) >> 16;
    switch (k.mast & 0x00000003u) {
    case 0x0u: o->core = k.crystal >> P; break;
    case 0x1u: o->core = dom6(&k); break;
    case 0x2u: o->core = pll(&k, 0x004020u) >> P; break;
    case 0x3u: o->core = pll(&k, 0x004028u) >> P; break;
    }
    if (o->core) o->flags |= NV50_CLKF_CORE;

    /* nv50.c:229 shader */
    P = (o->r_shader[0] & 0x00070000u) >> 16;
    switch (k.mast & 0x00000030u) {
    case 0x00u: o->shader = ((k.mast & 0x00000080u) ? o->host : k.crystal) >> P; break;
    case 0x20u: o->shader = pll(&k, 0x004028u) >> P; break;
    case 0x30u: o->shader = pll(&k, 0x004020u) >> P; break;
    default: break;                     /* 0x10: unknown */
    }
    if (o->shader) o->flags |= NV50_CLKF_SHADER;

    /* nv50.c:241 memory */
    P = (o->r_mem[0] & 0x00070000u) >> 16;
    if (o->r_mem[0] & 0x00000200u) {
        switch (k.mast & 0x0000c000u) {
        case 0x00000000u: o->memory = k.crystal >> P; break;
        case 0x00008000u:
        case 0x0000c000u: o->memory = CLK_HREF >> P; break;
        default: break;
        }
    } else {
        o->memory = pll(&k, 0x004008u) >> P;
    }
    if (o->memory) o->flags |= NV50_CLKF_MEMORY;

    /* nv50.c:255 vdec, the 0x92 case */
    P = (o->r_divs & 0x00000700u) >> 8;
    switch (k.mast & 0x00000c00u) {
    case 0x00000000u: o->vdec = k.crystal >> P; break;
    case 0x00000800u: o->vdec = ((k.mast & 0x01000000u) ? pll(&k, 0x004028u) : pll(&k, 0x004030u)) >> P; break;
    case 0x00000c00u: o->vdec = o->core >> P; break;
    default: break;                     /* 0x400: off */
    }
    if (o->vdec) o->flags |= NV50_CLKF_VDEC;

    o->dom6 = dom6(&k);
    if (o->dom6) o->flags |= NV50_CLKF_DOM6;
}
