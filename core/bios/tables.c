/* SPDX-License-Identifier: MIT */
/*
 * tables.c - the VBIOS image and its tables (bios.h). Each function names
 * the nouveau function it ports; the structure is kept so a diff against
 * nvkm/subdev/bios/ stays readable. Nothing here touches the card.
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 */
#include "nv50core/core.h"
#include "bios/bios.h"

/* ---------------------------------------------------------------- reads (bios/base.c) */

/* nvbios_addr: pointers past image 0 are relative to the 0xe0 image */
static nv_bool bios_addr(const struct nv50_bios *b, u32 *addr, u32 size)
{
    if (*addr >= b->image0_size && b->imaged_addr) {
        *addr -= b->image0_size;
        *addr += b->imaged_addr;
    }
    return *addr + size <= b->size;
}

u8 nv50_bios_rd08(const struct nv50_bios *b, u32 addr)
{
    return bios_addr(b, &addr, 1) ? b->data[addr] : 0;
}

u16 nv50_bios_rd16(const struct nv50_bios *b, u32 addr)
{
    if (!bios_addr(b, &addr, 2)) return 0;
    return (u16)((u16)b->data[addr] | (u16)b->data[addr + 1] << 8);
}

u32 nv50_bios_rd32(const struct nv50_bios *b, u32 addr)
{
    if (!bios_addr(b, &addr, 4)) return 0;
    return (u32)b->data[addr] | (u32)b->data[addr + 1] << 8 |
           (u32)b->data[addr + 2] << 16 | (u32)b->data[addr + 3] << 24;
}

#define rd08 nv50_bios_rd08
#define rd16 nv50_bios_rd16
#define rd32 nv50_bios_rd32

/* nvbios_findstr over the raw buffer (no image translation) */
static u32 findstr(const u8 *data, u32 size, const u8 *str, u32 len)
{
    u32 i, j;
    if (size < len) return 0;
    for (i = 0; i <= size - len; i++) {
        for (j = 0; j < len && data[i + j] == str[j]; j++)
            ;
        if (j == len) return i;
    }
    return 0;
}

/* ---------------------------------------------------------------- image chain (image.c, pcir.c, npde.c) */

/* nvbios_pcirTe/Tp: the PCI data structure of the image at base */
static u32 pcir(const struct nv50_bios *b, u32 base, u32 *image_size, u8 *image_type, nv_bool *last, u16 *hdr)
{
    u32 data = rd16(b, base + 0x18);
    if (!data) return 0;
    data += base;
    switch (rd32(b, data)) {
    case 0x52494350u: /* PCIR */
    case 0x53494752u: /* RGIS */
    case 0x5344504eu: /* NPDS */
        break;
    default:
        return 0;
    }
    *hdr = rd16(b, data + 0x0a);
    *image_size = (u32)rd16(b, data + 0x10) * 512u;
    *image_type = rd08(b, data + 0x14);
    *last = (rd08(b, data + 0x15) & 0x80) != 0;
    return data;
}

/* nvbios_npdeTe/Tp: the NVIDIA extension after the PCIR, 16-byte aligned */
static u32 npde(const struct nv50_bios *b, u32 base, u32 *image_size, nv_bool *last)
{
    u32 size; u8 type; nv_bool l; u16 hdr;
    u32 data = pcir(b, base, &size, &type, &l, &hdr);
    if (!data) return 0;
    data = (data + hdr + 0x0f) & ~0x0fu;
    if (rd32(b, data) != 0x4544504eu) return 0;   /* NPDE */
    *image_size = (u32)rd16(b, data + 0x08) * 512u;
    *last = (rd08(b, data + 0x0a) & 0x80) != 0;
    return data;
}

/* nvbios_imagen */
static nv_bool imagen(const struct nv50_bios *b, struct nv50_bios_image *image)
{
    u16 hdr;
    switch (rd16(b, image->base)) {
    case 0xaa55: case 0xbb77: case 0x4e56:
        break;
    default:
        return NV_FALSE;
    }
    if (!pcir(b, image->base, &image->size, &image->type, &image->last, &hdr))
        return NV_FALSE;
    if (image->type != 0x70) {
        u32 size; nv_bool last;
        if (npde(b, image->base, &size, &last)) {
            image->size = size;
            image->last = last;
        }
    } else {
        image->last = NV_TRUE;
    }
    return NV_TRUE;
}

/* nvbios_image: the idx'th image of the chain. Reads with the image
 * translation off, as nouveau does (imaged_addr cleared for the walk). */
nv_bool nv50_bios_image(const struct nv50_bios *b, int idx, struct nv50_bios_image *out)
{
    struct nv50_bios flat;
    flat = *b;
    flat.imaged_addr = 0;
    os_memset(out, 0, sizeof *out);
    do {
        out->base += out->size;
        if (out->last || !imagen(&flat, out)) return NV_FALSE;
    } while (idx--);
    return NV_TRUE;
}

/* ---------------------------------------------------------------- BIT (bit.c) */

nv_bool nv50_bit_entry(const struct nv50_bios *b, u8 id, struct nv50_bit_entry *out)
{
    u32 entries, entry;
    if (!b->bit_offset) return NV_FALSE;
    entries = rd08(b, b->bit_offset + 10);
    entry = b->bit_offset + 12;
    while (entries--) {
        if (rd08(b, entry) == id) {
            out->id = rd08(b, entry);
            out->version = rd08(b, entry + 1);
            out->length = rd16(b, entry + 2);
            out->offset = rd16(b, entry + 4);
            return NV_TRUE;
        }
        entry += rd08(b, b->bit_offset + 9);
    }
    return NV_FALSE;
}

u32 nv50_bios_dactestval(const struct nv50_bios *b)
{
    struct nv50_bit_entry a;
    u32 ptr;
    if (!nv50_bit_entry(b, 'A', &a) || a.length != 3) return 0;
    ptr = rd16(b, a.offset);
    if (!ptr || rd08(b, ptr) != 0x10) return 0;
    if (rd08(b, ptr + 1) != 4 || rd08(b, ptr + 2) != 4 || rd08(b, ptr + 3) != 2) return 0;
    return rd32(b, ptr + 4) & 0x3ff;
}

/* nvkm_bios_new, minus the shadow: image chain, BIT, version */
int nv50_bios_parse(struct nv50_bios *b, const u8 *data, u32 size, u32 chipset)
{
    static const u8 bit_sig[5] = { 0xff, 0xb8, 'B', 'I', 'T' };
    static const u8 bmp_sig[5] = { 0xff, 0x7f, 'N', 'V', 0 };
    struct nv50_bios_image image;
    struct nv50_bit_entry bit_i;
    int idx = 0;

    os_memset(b, 0, sizeof *b);
    b->data = data;
    b->size = size;
    b->chipset = chipset;
    b->crystal = 27000;
    if (size < 0x40 || rd16(b, 0) != 0xaa55) {
        os_err("vbios: no 55 aa signature (%04x)", rd16(b, 0));
        return NV50_ERR_INVAL;
    }

    /* bios/shadow.c: the chain's total is the image size when it fits */
    if (nv50_bios_image(b, idx++, &image)) {
        u32 total = image.base + image.size;
        b->image0_size = image.size;
        while (nv50_bios_image(b, idx++, &image)) {
            total = image.base + image.size;
            if (image.type == 0xe0 && !b->imaged_addr)
                b->imaged_addr = image.base;
        }
        if (total && total <= size) b->size = total;
        else os_warn("vbios: image chain says %x bytes, have %x", total, size);
    }

    if (findstr(data, b->size, bmp_sig, 5))
        os_warn("vbios: BMP structure present; only BIT tables are used");
    b->bit_offset = findstr(data, b->size, bit_sig, 5);
    if (!b->bit_offset) {
        os_err("vbios: no BIT table");
        return NV50_ERR_INVAL;
    }
    if (nv50_bit_entry(b, 'i', &bit_i) && bit_i.length >= 4) {
        b->ver_major = rd08(b, bit_i.offset + 3);
        b->ver_chip  = rd08(b, bit_i.offset + 2);
        b->ver_minor = rd08(b, bit_i.offset + 1);
        b->ver_micro = rd08(b, bit_i.offset + 0);
        b->ver_patch = rd08(b, bit_i.offset + 4);
    }
    os_info("vbios: version %02x.%02x.%02x.%02x.%02x, %u bytes, BIT at %04x",
            b->ver_major, b->ver_chip, b->ver_minor, b->ver_micro, b->ver_patch, b->size, b->bit_offset);
    return NV50_OK;
}

/* ---------------------------------------------------------------- performance levels (perf.c) */

/* perf.c:30 nvbios_perf_table, the BIT branch */
u32 nv50_bios_perf_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len, u8 *snr, u8 *ssz)
{
    struct nv50_bit_entry P;
    u32 perf;
    if (!nv50_bit_entry(b, 'P', &P) || P.version > 2) return 0;
    if (!(perf = rd32(b, P.offset))) return 0;
    *ver = rd08(b, perf + 0);
    *hdr = rd08(b, perf + 1);
    if (*ver >= 0x40 && *ver < 0x41) {
        *cnt = rd08(b, perf + 5);
        *len = rd08(b, perf + 2);
        *snr = rd08(b, perf + 4);
        *ssz = rd08(b, perf + 3);
        return perf;
    }
    if (*ver >= 0x20 && *ver < 0x40) {
        *cnt = rd08(b, perf + 2);
        *len = rd08(b, perf + 3);
        *snr = rd08(b, perf + 4);
        *ssz = rd08(b, perf + 5);
        return perf;
    }
    return 0;
}

/* perf.c:79 nvbios_perf_entry and :95 nvbios_perfEp (the chipset 0x49/0x4b
 * memory case of version 0x2x is not ours: G92 doubles) */
u32 nv50_bios_perf_parse(const struct nv50_bios *b, int idx, u8 *ver, struct nv50_bios_perf *o)
{
    u8 hdr, cnt, len, snr, ssz;
    u32 perf = nv50_bios_perf_table(b, ver, &hdr, &cnt, &len, &snr, &ssz);
    os_memset(o, 0, sizeof *o);
    if (!perf || idx < 0 || idx >= cnt) return 0;
    perf = perf + hdr + (u32)idx * ((u32)len + (u32)snr * ssz);
    o->pstate = rd08(b, perf + 0x00);
    switch (*ver) {
    case 0x12:
    case 0x13:
    case 0x14:
        o->core = rd32(b, perf + 0x01) * 10;
        o->memory = rd32(b, perf + 0x05) * 20;
        o->fanspeed = rd08(b, perf + 0x37);
        if (len > 0x38) o->voltage = rd08(b, perf + 0x38);
        break;
    case 0x21:
    case 0x23:
    case 0x24:
        o->fanspeed = rd08(b, perf + 0x04);
        o->voltage = rd08(b, perf + 0x05);
        o->shader = rd16(b, perf + 0x06) * 1000u;
        o->core = (u32)((s32)o->shader + (s32)(signed char)rd08(b, perf + 0x08) * 1000);
        o->memory = rd16(b, perf + 0x0b) * 2000u;
        break;
    case 0x25:
        o->fanspeed = rd08(b, perf + 0x04);
        o->voltage = rd08(b, perf + 0x05);
        o->core = rd16(b, perf + 0x06) * 1000u;
        o->shader = rd16(b, perf + 0x0a) * 1000u;
        o->memory = rd16(b, perf + 0x0c) * 1000u;
        break;
    case 0x30:
    case 0x35:
        if (*ver == 0x30) o->script = rd16(b, perf + 0x02);
        o->fanspeed = rd08(b, perf + 0x06);
        o->voltage = rd08(b, perf + 0x07);
        o->core = rd16(b, perf + 0x08) * 1000u;
        o->shader = rd16(b, perf + 0x0a) * 1000u;
        o->memory = rd16(b, perf + 0x0c) * 1000u;
        o->vdec = rd16(b, perf + 0x10) * 1000u;
        o->disp = rd16(b, perf + 0x14) * 1000u;
        break;
    case 0x40:
        o->voltage = rd08(b, perf + 0x02);
        break;
    default:
        return 0;
    }
    return perf;
}

/* ---------------------------------------------------------------- DCB (dcb.c) */

u32 nv50_dcb_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len)
{
    u32 dcb = rd16(b, 0x36);
    if (!dcb) {
        os_warn("vbios: DCB table not found");
        return 0;
    }
    *ver = rd08(b, dcb);
    if (*ver >= 0x42) {
        os_warn("vbios: DCB version %02x unknown", *ver);
        return 0;
    }
    if (*ver >= 0x30) {
        if (rd32(b, dcb + 6) == 0x4edcbdcbu) {
            *hdr = rd08(b, dcb + 1);
            *cnt = rd08(b, dcb + 2);
            *len = rd08(b, dcb + 3);
            return dcb;
        }
    } else if (*ver >= 0x20) {
        if (rd32(b, dcb + 4) == 0x4edcbdcbu) {
            u32 i2c = rd16(b, dcb + 2);
            *hdr = 8;
            *cnt = (u8)((i2c - dcb) / 8);
            *len = 8;
            return dcb;
        }
    } else {
        /* 1.x tables carry nothing this card needs (dcb.c explains) */
        os_warn("vbios: DCB %02x contains no useful data", *ver);
        return 0;
    }
    os_warn("vbios: DCB header validation failed");
    return 0;
}

static u32 dcb_outp(const struct nv50_bios *b, u8 idx, u8 *ver, u8 *len)
{
    u8 hdr, cnt;
    u32 dcb = nv50_dcb_table(b, ver, &hdr, &cnt, len);
    if (dcb && idx < cnt) return dcb + hdr + (u32)idx * *len;
    return 0;
}

/* nouveau_bios.c:1647 apply_dcb_encoder_quirks: the DCB entries (conn,
 * conf) nouveau puts in place of a board's own, by PCI device and
 * subsystem (nv_match_device: config space, the vendor not compared). Of
 * its fixups for the NV50 family only the one for an ID the driver offers
 * is here; the EVGA 8500 GT's (10de:0421) and the XFX GT 240's (10de:0ca3)
 * are for chips it refuses (docs/plans/tesla.md section 4). */
struct dcb_fix {
    u32 device, subsys;         /* config 0x02, config 0x2c (subsystem vendor 15:0, subsystem 31:16) */
    const char *name;
    u32 conn[4], conf[4];       /* entries 0-3; every later one is the end of the table */
};

static const struct dcb_fix dcb_fixes[] = {
    /* nouveau_bios.c:1707-1730, "Some other twisted XFX board (rhbz#694914)":
     * the DVI-I connector's DVI and VGA entries point at two connectors,
     * the HDMI one is paired with the VGA, and the connector table has no
     * VGA entry ("an invalid conntab entry 2 so we figure it out
     * ourself"). The ROM's entries 0-3 are 02000300/28, 01010312/00020030,
     * 04021310/28 and 02021322/00020010 (VBIOS 62.92.79.00.06, nv50tool
     * bios-info, 2026-12-14): only the connectors of entries 0 and 2 move */
    { 0x0615u, 0x26051682u, "XFX GeForce GTS 250 (subsystem 1682:2605)",
      { 0x02002300u,        /* VGA, connector 2 */
        0x01010312u,        /* DVI, connector 0 */
        0x04020310u,        /* VGA, connector 0 */
        0x02021322u },      /* HDMI, connector 1 */
      { 0x00000028u, 0x00020030u, 0x00000028u, 0x00020010u } },
};

static const struct dcb_fix *dcb_fix_find(const struct nv50_bios *b)
{
    u32 i;
    if (!b->pci_id && !b->subsys) return NULL;
    for (i = 0; i < NV_ARRAY_SIZE(dcb_fixes); i++)
        if (b->pci_id >> 16 == dcb_fixes[i].device && b->subsys == dcb_fixes[i].subsys) return &dcb_fixes[i];
    return NULL;
}

const char *nv50_dcb_fixup(const struct nv50_bios *b)
{
    const struct dcb_fix *f = dcb_fix_find(b);
    return f ? f->name : NULL;
}

const char *nv50_bios_set_board(struct nv50_bios *b, u32 pci_id, u32 subsys)
{
    const struct dcb_fix *f;
    b->pci_id = pci_id;
    b->subsys = subsys;
    f = dcb_fix_find(b);
    if (f)
        os_info("vbios: the %s, PCI %04x:%04x: its DCB entries 0-3 replaced by nouveau's, the later ones end the "
                "table (nouveau_bios.c apply_dcb_encoder_quirks)", f->name, pci_id & 0xffffu, pci_id >> 16);
    return f ? f->name : NULL;
}

u32 nv50_dcb_outp_parse(const struct nv50_bios *b, u8 idx, u8 *ver, u8 *len, struct nv50_dcb_output *o)
{
    u32 dcb = dcb_outp(b, idx, ver, len);
    const struct dcb_fix *f = dcb_fix_find(b);
    os_memset(o, 0, sizeof *o);
    if (!dcb) return 0;
    if (*ver >= 0x20) {
        u32 conn = rd32(b, dcb);
        /* nouveau_bios.c:1793 parse_dcb_entry -> apply_dcb_encoder_quirks */
        if (f) conn = idx < 4 ? f->conn[idx] : 0x0000000eu;        /* EOL */
        o->or_       = (u8)((conn & 0x0f000000u) >> 24);
        o->location  = (u8)((conn & 0x00300000u) >> 20);
        o->bus       = (u8)((conn & 0x000f0000u) >> 16);
        o->connector = (u8)((conn & 0x0000f000u) >> 12);
        o->heads     = (u8)((conn & 0x00000f00u) >> 8);
        o->i2c_index = (u8)((conn & 0x000000f0u) >> 4);
        o->type      = (u8)(conn & 0x0000000fu);
        o->link      = 0;
    } else {
        return 0;
    }
    if (*ver >= 0x40) {
        u32 conf = rd32(b, dcb + 4);
        if (f) conf = idx < 4 ? f->conf[idx] : 0;
        switch (o->type) {
        case NV50_DCB_OUTPUT_DP:
            switch (conf & 0x00e00000u) {
            case 0x00000000u: o->dp_link_bw = 0x06; break;
            case 0x00200000u: o->dp_link_bw = 0x0a; break;
            case 0x00400000u: o->dp_link_bw = 0x14; break;
            default:          o->dp_link_bw = 0x1e; break;
            }
            switch ((conf & 0x0f000000u) >> 24) {
            case 0xf: case 0x4: o->dp_link_nr = 4; break;
            case 0x3: case 0x2: o->dp_link_nr = 2; break;
            default:            o->dp_link_nr = 1; break;
            }
            /* fall through */
        case NV50_DCB_OUTPUT_TMDS:
        case NV50_DCB_OUTPUT_LVDS:
            o->link = (u8)((conf & 0x00000030u) >> 4);
            o->sorconf_link = o->link;
            o->extdev = 0;
            if (o->location != 0) o->extdev = (u8)((conf & 0x0000ff00u) >> 8);
            break;
        default:
            break;
        }
    }
    o->hasht = (u16)((u16)o->extdev << 8 | (u16)o->location << 4 | o->type);
    o->hashm = (u16)((u16)o->heads << 8 | (u16)o->link << 6 | o->or_);
    return dcb;
}

/* ---------------------------------------------------------------- connectors (conn.c) */

u32 nv50_conn_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len)
{
    u32 dcb = nv50_dcb_table(b, ver, hdr, cnt, len);
    if (dcb && *ver >= 0x30 && *hdr >= 0x16) {
        u32 data = rd16(b, dcb + 0x14);
        if (data) {
            *ver = rd08(b, data + 0);
            *hdr = rd08(b, data + 1);
            *cnt = rd08(b, data + 2);
            *len = rd08(b, data + 3);
            return data;
        }
    }
    return 0;
}

u32 nv50_conn_parse(const struct nv50_bios *b, u8 idx, u8 *ver, u8 *len, struct nv50_conn_entry *o)
{
    u8 hdr, cnt;
    u32 data = nv50_conn_table(b, ver, &hdr, &cnt, len);
    os_memset(o, 0, sizeof *o);
    if (!data || idx >= cnt) return 0;
    data += hdr + (u32)idx * *len;
    switch (*ver) {
    case 0x30:
    case 0x40:
        o->type     = rd08(b, data + 0);
        o->location = rd08(b, data + 1) & 0x0f;
        o->hpd      = (rd08(b, data + 1) & 0x30) >> 4;
        o->dp       = (rd08(b, data + 1) & 0xc0) >> 6;
        if (*len < 4) return data;
        o->hpd     |= (rd08(b, data + 2) & 0x03) << 2;
        o->dp      |=  rd08(b, data + 2) & 0x0c;
        o->di       = (rd08(b, data + 2) & 0xf0) >> 4;
        o->hpd     |= (rd08(b, data + 3) & 0x07) << 4;
        o->sr       = (rd08(b, data + 3) & 0x08) >> 3;
        o->lcdid    = (rd08(b, data + 3) & 0x70) >> 4;
        return data;
    default:
        return 0;
    }
}

/* engine/disp/conn.c nvkm_conn_ctor: ffs(hpd) - 1 indexes its hpd[] */
u8 nv50_conn_hpd_func(u8 hpd)
{
    static const u8 tags[7] = { 0x07, 0x08, 0x51, 0x52, 0x5e, 0x5f, 0x60 };
    u32 i;
    for (i = 0; i < 8; i++)
        if (hpd & (1u << i)) return i < 7 ? tags[i] : (u8)NV50_DCB_GPIO_UNUSED;
    return NV50_DCB_GPIO_UNUSED;
}

/* ---------------------------------------------------------------- I2C (i2c.c) */

u32 nv50_dcb_i2c_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len)
{
    u32 i2c = 0;
    u32 dcb = nv50_dcb_table(b, ver, hdr, cnt, len);
    if (dcb) {
        if (*ver >= 0x15) i2c = rd16(b, dcb + 2);
        if (*ver >= 0x30) i2c = rd16(b, dcb + 4);
    }
    if (i2c && *ver >= 0x42) {
        os_warn("vbios: ccb %02x not supported", *ver);
        return 0;
    }
    if (i2c && *ver >= 0x30) {
        *ver = rd08(b, i2c + 0);
        *hdr = rd08(b, i2c + 1);
        *cnt = rd08(b, i2c + 2);
        *len = rd08(b, i2c + 3);
    } else {
        *hdr = 0;
        *cnt = 16;
        *len = 4;
    }
    return i2c;
}

int nv50_dcb_i2c_parse(const struct nv50_bios *b, u8 idx, struct nv50_dcb_i2c *o)
{
    u8 ver, hdr, cnt, len;
    u32 ent = nv50_dcb_i2c_table(b, &ver, &hdr, &cnt, &len);
    os_memset(o, 0, sizeof *o);
    if (!ent || idx >= cnt) return -1;      /* no BMP fallback: BIT ROMs only */
    ent += hdr + (u32)idx * len;
    if (ver >= 0x41) {
        u32 v = rd32(b, ent);
        o->type = ((v & 0x1f) == 0x1f && ((v >> 5) & 0x1f) == 0x1f) ? NV50_DCB_I2C_UNUSED : 0x80;
    } else if (ver >= 0x30) {
        o->type = rd08(b, ent + 3);
    } else {
        o->type = rd08(b, ent + 3) & 0x07;
        if (o->type == 0x07) o->type = NV50_DCB_I2C_UNUSED;
    }
    o->drive = o->sense = o->share = o->auxch = NV50_DCB_I2C_UNUSED;
    switch (o->type) {
    case NV50_DCB_I2C_NV04_BIT:
        o->drive = rd08(b, ent + 0);
        o->sense = rd08(b, ent + 1);
        return 0;
    case NV50_DCB_I2C_NV4E_BIT:
        o->drive = rd08(b, ent + 1);
        return 0;
    case NV50_DCB_I2C_NVIO_BIT:
        o->drive = rd08(b, ent + 0) & 0x0f;
        if (rd08(b, ent + 1) & 0x01) o->share = rd08(b, ent + 1) >> 1;
        return 0;
    case NV50_DCB_I2C_NVIO_AUX:
        o->auxch = rd08(b, ent + 0) & 0x0f;
        if (rd08(b, ent + 1) & 0x01) o->share = o->auxch;
        return 0;
    case 0x80: /* DCB_I2C_PMGR, ccb 4.1+ */
        o->drive = rd16(b, ent) & 0x1f;
        if (o->drive == 0x1f) o->drive = NV50_DCB_I2C_UNUSED;
        o->auxch = (u8)((rd16(b, ent) & 0x3e0) >> 5);
        if (o->auxch == 0x1f) o->auxch = NV50_DCB_I2C_UNUSED;
        o->share = o->auxch;
        return 0;
    case NV50_DCB_I2C_UNUSED:
        return 0;
    default:
        os_warn("vbios: unknown i2c type %u", o->type);
        o->type = NV50_DCB_I2C_UNUSED;
        return 0;
    }
}

/* ---------------------------------------------------------------- GPIO (gpio.c) */

u32 nv50_dcb_gpio_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len)
{
    u32 data = 0;
    u32 dcb = nv50_dcb_table(b, ver, hdr, cnt, len);
    if (!dcb) return 0;
    if (*ver >= 0x30 && *hdr >= 0x0c)
        data = rd16(b, dcb + 0x0a);
    else if (*ver >= 0x22 && rd08(b, dcb - 1) >= 0x13)
        data = rd16(b, dcb - 0x0f);
    if (data) {
        *ver = rd08(b, data + 0);
        if (*ver < 0x30) {
            *hdr = 3;
            *cnt = rd08(b, data + 2);
            *len = rd08(b, data + 1);
        } else if (*ver <= 0x41) {
            *hdr = rd08(b, data + 1);
            *cnt = rd08(b, data + 2);
            *len = rd08(b, data + 3);
        } else {
            data = 0;
        }
    }
    return data;
}

u32 nv50_dcb_gpio_entry(const struct nv50_bios *b, int ent, u8 *ver, u8 *len)
{
    u8 hdr, cnt;
    u32 gpio = nv50_dcb_gpio_table(b, ver, &hdr, &cnt, len);
    if (gpio && ent >= 0 && ent < cnt) return gpio + hdr + (u32)ent * *len;
    return 0;
}

u32 nv50_dcb_gpio_parse(const struct nv50_bios *b, int ent, u8 *ver, u8 *len, struct nv50_dcb_gpio *g)
{
    u32 data = nv50_dcb_gpio_entry(b, ent, ver, len);
    os_memset(g, 0, sizeof *g);
    if (!data) return 0;
    if (*ver < 0x40) {
        u16 info = rd16(b, data);
        g->line = info & 0x001f;
        g->func = (info & 0x07e0) >> 5;
        g->log0 = (info & 0x1800) >> 11;
        g->log1 = (info & 0x6000) >> 13;
        g->param = (info & 0x8000) != 0;
    } else if (*ver < 0x41) {
        u32 info = rd32(b, data);
        g->line = info & 0x1f;
        g->func = (u8)((info & 0xff00) >> 8);
        g->log0 = (u8)((info & 0x18000000u) >> 27);
        g->log1 = (u8)((info & 0x60000000u) >> 29);
        g->param = (info & 0x80000000u) != 0;
    } else {
        u32 info = rd32(b, data);
        u8 info1 = (u8)rd32(b, data + 4);
        g->line = info & 0x3f;
        g->func = (u8)((info & 0xff00) >> 8);
        g->log0 = (info1 & 0x30) >> 4;
        g->log1 = (info1 & 0xc0) >> 6;
        g->param = (info & 0x80000000u) != 0;
    }
    return data;
}

u32 nv50_dcb_gpio_match(const struct nv50_bios *b, u8 func, u8 line, u8 *ver, u8 *len, struct nv50_dcb_gpio *g)
{
    int i = 0;
    u32 data;
    while ((data = nv50_dcb_gpio_parse(b, i++, ver, len, g)) != 0) {
        if ((line == 0xff || line == g->line) && (func == 0xff || func == g->func))
            return data;
    }
    /* the DCB 2.2 TVDAC fallback is pre-NV50; not ported */
    return 0;
}

/* ---------------------------------------------------------------- external devices (extdev.c) */

/* extdev_table: the DCB header's pointer at +18 */
static u32 extdev_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *len, u8 *cnt)
{
    u8 dver, dhdr, dcnt, dlen;
    u32 dcb = nv50_dcb_table(b, &dver, &dhdr, &dcnt, &dlen), ext;
    if (!dcb || (dver != 0x30 && dver != 0x40 && dver != 0x41)) return 0;
    ext = rd16(b, dcb + 18);
    if (!ext) return 0;
    *ver = rd08(b, ext + 0);
    *hdr = rd08(b, ext + 1);
    *cnt = rd08(b, ext + 2);
    *len = rd08(b, ext + 3);
    return ext + *hdr;
}

/* nvbios_extdev_parse */
int nv50_bios_extdev_parse(const struct nv50_bios *b, int idx, struct nv50_bios_extdev *out)
{
    u8 ver, hdr, len, cnt;
    u32 ent = extdev_table(b, &ver, &hdr, &len, &cnt);
    if (!ent || idx < 0 || idx >= (int)cnt) return -1;
    ent += (u32)idx * len;
    out->type = rd08(b, ent + 0);
    out->addr = rd08(b, ent + 1);
    out->bus = (u8)((rd08(b, ent + 2) >> 4) & 1);
    return 0;
}

/* nvbios_extdev_find */
int nv50_bios_extdev_find(const struct nv50_bios *b, u8 type, struct nv50_bios_extdev *out)
{
    int i = 0;
    while (!nv50_bios_extdev_parse(b, i++, out))
        if (out->type == type) return 0;
    return -1;
}

/* ---------------------------------------------------------------- display scripts (disp.c) */

u32 nv50_bios_disp_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len, u8 *sub)
{
    struct nv50_bit_entry U;
    if (nv50_bit_entry(b, 'U', &U) && U.version == 1) {
        u32 data = rd16(b, U.offset);
        if (data) {
            *ver = rd08(b, data + 0);
            switch (*ver) {
            case 0x20: case 0x21: case 0x22:
                *hdr = rd08(b, data + 1);
                *len = rd08(b, data + 2);
                *cnt = rd08(b, data + 3);
                *sub = rd08(b, data + 4);
                return data;
            default:
                break;
            }
        }
    }
    return 0;
}

/* nvbios_disp_entry + nvbios_disp_parse: *info = the subtable pointer */
static u32 disp_parse(const struct nv50_bios *b, u8 idx, u8 *ver, u8 *len, u8 *sub, u32 *info)
{
    u8 hdr, cnt;
    u32 data = nv50_bios_disp_table(b, ver, &hdr, &cnt, len, sub);
    if (data && idx < cnt) {
        data += hdr + (u32)idx * *len;
        if (*len >= 2) {
            *info = rd16(b, data);
            return data;
        }
        return 0;
    }
    *ver = 0;
    return 0;
}

/* nvbios_outp_entry */
static u32 outp_entry(const struct nv50_bios *b, u8 idx, u8 *ver, u8 *hdr, u8 *cnt, u8 *len)
{
    u32 info = 0;
    u32 data = disp_parse(b, idx, ver, len, hdr, &info);
    if (data) {
        *cnt = rd08(b, info + 0x05);
        *len = 0x06;
        data = info;
    }
    return data;
}

u32 nv50_bios_outp_parse(const struct nv50_bios *b, u8 idx, u8 *ver, u8 *hdr, u8 *cnt, u8 *len, struct nv50_bios_outp *o)
{
    u32 data = outp_entry(b, idx, ver, hdr, cnt, len);
    if (data && *hdr >= 0x0a) {
        o->type = rd16(b, data + 0x00);
        o->mask = rd32(b, data + 0x02);
        if (*ver <= 0x20) o->mask |= 0x00c0;   /* match any link */
        o->script[0] = rd16(b, data + 0x06);
        o->script[1] = rd16(b, data + 0x08);
        o->script[2] = 0;
        if (*hdr >= 0x0c) o->script[2] = rd16(b, data + 0x0a);
        return data;
    }
    return 0;
}

u32 nv50_bios_outp_match(const struct nv50_bios *b, u16 type, u16 mask, u8 *ver, u8 *hdr, u8 *cnt, u8 *len, struct nv50_bios_outp *o)
{
    u32 data;
    u8 idx = 0;
    while ((data = nv50_bios_outp_parse(b, idx++, ver, hdr, cnt, len, o)) != 0 || *ver) {
        if (data && o->type == type) {
            if ((o->mask & mask) == mask) break;
        }
        if (!idx) break;    /* 256 subtables: never, but no endless loop */
    }
    return data;
}

u32 nv50_bios_ocfg_parse(const struct nv50_bios *b, u32 outp, u8 idx, u8 *ver, u8 *hdr, u8 *cnt, u8 *len, struct nv50_bios_ocfg *o)
{
    u32 data = 0;
    (void)ver;
    if (idx < *cnt) data = outp + *hdr + (u32)idx * *len;
    if (data) {
        o->proto     = rd08(b, data + 0x00);
        o->flags     = (u8)rd16(b, data + 0x01);
        o->clkcmp[0] = rd16(b, data + 0x02);
        o->clkcmp[1] = rd16(b, data + 0x04);
    }
    return data;
}

u32 nv50_bios_ocfg_match(const struct nv50_bios *b, u32 outp, u8 proto, u8 flags, u8 *ver, u8 *hdr, u8 *cnt, u8 *len, struct nv50_bios_ocfg *o)
{
    u32 data;
    u8 idx = 0;
    while ((data = nv50_bios_ocfg_parse(b, outp, idx++, ver, hdr, cnt, len, o)) != 0) {
        if ((o->proto == proto || o->proto == 0xff) && o->flags == flags) break;
    }
    return data;
}

u32 nv50_bios_oclk_match(const struct nv50_bios *b, u32 cmp, u32 khz)
{
    while (cmp) {
        if (khz / 10 >= rd16(b, cmp + 0x00)) return rd16(b, cmp + 0x02);
        cmp += 0x04;
    }
    return 0;
}

/* ---------------------------------------------------------------- PLL limits (pll.c) */

struct pll_mapping { u8 type; u32 reg; };

/* chipset 0x50 */
static const struct pll_mapping nv50_pll_mapping[] = {
    { NV50_PLL_CORE,   0x004028 }, { NV50_PLL_SHADER, 0x004020 }, { NV50_PLL_UNK03, 0x004000 },
    { NV50_PLL_MEMORY, 0x004008 }, { NV50_PLL_UNK40,  0x00e810 }, { NV50_PLL_UNK41, 0x00e818 },
    { NV50_PLL_UNK42,  0x00e824 }, { NV50_PLL_VPLL0,  0x614100 }, { NV50_PLL_VPLL1, 0x614900 },
    { 0, 0 }
};

/* G84..GT200 (chipset < 0xa3, or 0xaa/0xac), so the GTS 250 */
static const struct pll_mapping g84_pll_mapping[] = {
    { NV50_PLL_CORE,   0x004028 }, { NV50_PLL_SHADER, 0x004020 }, { NV50_PLL_MEMORY, 0x004008 },
    { NV50_PLL_VDEC,   0x004030 }, { NV50_PLL_UNK41,  0x00e818 }, { NV50_PLL_VPLL0,  0x614100 },
    { NV50_PLL_VPLL1,  0x614900 },
    { 0, 0 }
};

static const struct pll_mapping *pll_map(const struct nv50_bios *b)
{
    if (b->chipset == 0x50) return nv50_pll_mapping;
    if (b->chipset < 0xa3 || b->chipset == 0xaa || b->chipset == 0xac) return g84_pll_mapping;
    return NULL;
}

static u32 pll_limits_table(const struct nv50_bios *b, u8 *ver, u8 *hdr, u8 *cnt, u8 *len)
{
    struct nv50_bit_entry C;
    u32 data = 0;
    if (nv50_bit_entry(b, 'C', &C)) {
        if (C.version == 1 && C.length >= 10) data = rd16(b, C.offset + 8);
        if (C.version == 2 && C.length >= 4)  data = rd32(b, C.offset + 0);
        if (data) {
            *ver = rd08(b, data + 0);
            *hdr = rd08(b, data + 1);
            *len = rd08(b, data + 2);
            *cnt = rd08(b, data + 3);
            return data;
        }
    }
    /* the BMP fallback is pre-BIT; not ported */
    *ver = 0;
    return 0;
}

static u32 pll_map_reg(const struct nv50_bios *b, u32 reg, u32 *type, u8 *ver, u8 *len)
{
    const struct pll_mapping *map;
    u8 hdr, cnt;
    u32 data = pll_limits_table(b, ver, &hdr, &cnt, len);
    if (data && *ver >= 0x30) {
        data += hdr;
        while (cnt--) {
            if (rd32(b, data + 3) == reg) {
                *type = rd08(b, data + 0);
                return data;
            }
            data += *len;
        }
        return 0;
    }
    map = pll_map(b);
    while (map && map->reg) {
        if (map->reg == reg && *ver >= 0x20) {
            u32 addr = (data += hdr);
            *type = map->type;
            while (cnt--) {
                if (rd32(b, data) == map->reg) return data;
                data += *len;
            }
            return addr;
        } else if (map->reg == reg) {
            *type = map->type;
            return data + 1;
        }
        map++;
    }
    return 0;
}

static u32 pll_map_type(const struct nv50_bios *b, u8 type, u32 *reg, u8 *ver, u8 *len)
{
    const struct pll_mapping *map;
    u8 hdr, cnt;
    u32 data = pll_limits_table(b, ver, &hdr, &cnt, len);
    if (data && *ver >= 0x30) {
        data += hdr;
        while (cnt--) {
            if (rd08(b, data + 0) == type) {
                *reg = *ver < 0x50 ? rd32(b, data + 3) : 0;
                return data;
            }
            data += *len;
        }
        return 0;
    }
    map = pll_map(b);
    while (map && map->reg) {
        if (map->type == type && *ver >= 0x20) {
            u32 addr = (data += hdr);
            *reg = map->reg;
            while (cnt--) {
                if (rd32(b, data) == map->reg) return data;
                data += *len;
            }
            return addr;
        } else if (map->type == type) {
            *reg = map->reg;
            return data + 1;
        }
        map++;
    }
    return 0;
}

/* nvbios_pll_parse. Table versions 0x10/0x11 (NV3x) and the no-table
 * fallback are pre-NV50 and not ported: they return NV50_ERR_UNSUPP. */
int nv50_bios_pll_parse(const struct nv50_bios *b, u32 type, struct nv50_pll_limits *info)
{
    u8 ver, len;
    u32 reg = type, data;

    if (type > NV50_PLL_MAX) data = pll_map_reg(b, reg, &type, &ver, &len);
    else                     data = pll_map_type(b, type, &reg, &ver, &len);
    if (ver && !data) return NV50_ERR_INVAL;

    os_memset(info, 0, sizeof *info);
    info->type = type;
    info->reg = reg;

    switch (ver) {
    case 0x00:
        break;
    case 0x20:
    case 0x21:
        info->vco1.min_freq = (u32)rd16(b, data + 4) * 1000;
        info->vco1.max_freq = (u32)rd16(b, data + 6) * 1000;
        info->vco2.min_freq = (u32)rd16(b, data + 8) * 1000;
        info->vco2.max_freq = (u32)rd16(b, data + 10) * 1000;
        info->vco1.min_inputfreq = (u32)rd16(b, data + 12) * 1000;
        info->vco2.min_inputfreq = (u32)rd16(b, data + 14) * 1000;
        info->vco1.max_inputfreq = (u32)rd16(b, data + 16) * 1000;
        info->vco2.max_inputfreq = (u32)rd16(b, data + 18) * 1000;
        info->vco1.min_n = rd08(b, data + 20);
        info->vco1.max_n = rd08(b, data + 21);
        info->vco1.min_m = rd08(b, data + 22);
        info->vco1.max_m = rd08(b, data + 23);
        info->vco2.min_n = rd08(b, data + 24);
        info->vco2.max_n = rd08(b, data + 25);
        info->vco2.min_m = rd08(b, data + 26);
        info->vco2.max_m = rd08(b, data + 27);
        info->max_p = rd08(b, data + 29);
        info->max_p_usable = info->max_p;
        if (b->ver_chip < 0x60) info->max_p_usable = 0x6;
        info->bias_p = rd08(b, data + 30);
        if (len > 0x22) info->refclk = rd32(b, data + 31);
        break;
    case 0x30:
        data = rd16(b, data + 1);
        info->vco1.min_freq = (u32)rd16(b, data + 0) * 1000;
        info->vco1.max_freq = (u32)rd16(b, data + 2) * 1000;
        info->vco2.min_freq = (u32)rd16(b, data + 4) * 1000;
        info->vco2.max_freq = (u32)rd16(b, data + 6) * 1000;
        info->vco1.min_inputfreq = (u32)rd16(b, data + 8) * 1000;
        info->vco2.min_inputfreq = (u32)rd16(b, data + 10) * 1000;
        info->vco1.max_inputfreq = (u32)rd16(b, data + 12) * 1000;
        info->vco2.max_inputfreq = (u32)rd16(b, data + 14) * 1000;
        info->vco1.min_n = rd08(b, data + 16);
        info->vco1.max_n = rd08(b, data + 17);
        info->vco1.min_m = rd08(b, data + 18);
        info->vco1.max_m = rd08(b, data + 19);
        info->vco2.min_n = rd08(b, data + 20);
        info->vco2.max_n = rd08(b, data + 21);
        info->vco2.min_m = rd08(b, data + 22);
        info->vco2.max_m = rd08(b, data + 23);
        info->max_p_usable = info->max_p = rd08(b, data + 25);
        info->bias_p = rd08(b, data + 27);
        info->refclk = rd32(b, data + 28);
        break;
    case 0x40:
        info->refclk = (u32)rd16(b, data + 9) * 1000;
        data = rd16(b, data + 1);
        info->vco1.min_freq = (u32)rd16(b, data + 0) * 1000;
        info->vco1.max_freq = (u32)rd16(b, data + 2) * 1000;
        info->vco1.min_inputfreq = (u32)rd16(b, data + 4) * 1000;
        info->vco1.max_inputfreq = (u32)rd16(b, data + 6) * 1000;
        info->vco1.min_m = rd08(b, data + 8);
        info->vco1.max_m = rd08(b, data + 9);
        info->vco1.min_n = rd08(b, data + 10);
        info->vco1.max_n = rd08(b, data + 11);
        info->min_p = rd08(b, data + 12);
        info->max_p = rd08(b, data + 13);
        break;
    default:
        os_err("vbios: pll limits version %02x not supported", ver);
        return NV50_ERR_UNSUPP;
    }

    if (!info->refclk) info->refclk = b->crystal;   /* the chipset 0x51 sel_clk case is NV5x-only */
    if (!info->vco1.max_freq) {
        os_err("vbios: pll %08x has no limits", reg);
        return NV50_ERR_UNSUPP;
    }
    return NV50_OK;
}

/* ---------------------------------------------------------------- PLL calc (clk/pllnv04.c) */

#define S32_MAX 0x7fffffff

static s32 sabs(s32 v) { return v < 0 ? -v : v; }

static s32 getMNP_single(const struct nv50_bios *b, const struct nv50_pll_limits *info, s32 clk, int *pN, int *pM, int *pP)
{
    s32 minvco = (s32)info->vco1.min_freq, maxvco = (s32)info->vco1.max_freq;
    s32 minM = info->vco1.min_m, maxM = info->vco1.max_m;
    s32 minN = info->vco1.min_n, maxN = info->vco1.max_n;
    s32 minU = (s32)info->vco1.min_inputfreq;
    s32 maxU = (s32)info->vco1.max_inputfreq;
    s32 minP = info->min_p;
    s32 maxP = info->max_p_usable;
    s32 crystal = (s32)info->refclk;
    s32 M, N, thisP, P;
    s32 clkP, calcclk;
    s32 delta, bestdelta = S32_MAX;
    s32 bestclk = 0;

    /* pre-NV60 maxM restrictions by clock */
    if (b->ver_major < 0x60) {
        s32 cv = b->ver_chip;
        if (cv < 0x17 || cv == 0x1a || cv == 0x20) {
            if (clk > 250000) maxM = 6;
            if (clk > 340000) maxM = 2;
        } else if (cv < 0x40) {
            if (clk > 150000) maxM = 6;
            if (clk > 200000) maxM = 4;
            if (clk > 340000) maxM = 2;
        }
    }

    P = 1 << maxP;
    if ((clk * P) < minvco) {
        minvco = clk * maxP;
        maxvco = minvco * 2;
    }
    if (clk + clk / 200 > maxvco) maxvco = clk + clk / 200;   /* +0.5% */

    for (thisP = minP; thisP <= maxP; thisP++) {
        P = 1 << thisP;
        clkP = clk * P;
        if (clkP < minvco) continue;
        if (clkP > maxvco) return bestclk;
        for (M = minM; M <= maxM; M++) {
            if (crystal / M < minU) return bestclk;
            if (crystal / M > maxU) continue;
            N = (clkP * M + crystal / 2) / crystal;     /* add crystal/2 to round better */
            if (N < minN) continue;
            if (N > maxN) break;
            calcclk = ((N * crystal + P / 2) / P + M / 2) / M;
            delta = sabs(calcclk - clk);
            if (delta < bestdelta) {
                bestdelta = delta;
                bestclk = calcclk;
                *pN = N;
                *pM = M;
                *pP = thisP;
                if (delta == 0) return bestclk;
            }
        }
    }
    return bestclk;
}

static s32 getMNP_double(const struct nv50_bios *b, const struct nv50_pll_limits *info, s32 clk,
                         int *pN1, int *pM1, int *pN2, int *pM2, int *pP)
{
    s32 chip_version = b->ver_chip;
    s32 minvco1 = (s32)info->vco1.min_freq, maxvco1 = (s32)info->vco1.max_freq;
    s32 minvco2 = (s32)info->vco2.min_freq, maxvco2 = (s32)info->vco2.max_freq;
    s32 minU1 = (s32)info->vco1.min_inputfreq, minU2 = (s32)info->vco2.min_inputfreq;
    s32 maxU1 = (s32)info->vco1.max_inputfreq, maxU2 = (s32)info->vco2.max_inputfreq;
    s32 minM1 = info->vco1.min_m, maxM1 = info->vco1.max_m;
    s32 minN1 = info->vco1.min_n, maxN1 = info->vco1.max_n;
    s32 minM2 = info->vco2.min_m, maxM2 = info->vco2.max_m;
    s32 minN2 = info->vco2.min_n, maxN2 = info->vco2.max_n;
    s32 maxlog2P = info->max_p_usable;
    s32 crystal = (s32)info->refclk;
    nv_bool fixedgain2 = (minM2 == maxM2 && minN2 == maxN2);
    s32 M1, N1, M2, N2, log2P;
    s32 clkP, calcclk1, calcclk2, calcclkout;
    s32 delta, bestdelta = S32_MAX;
    s32 bestclk = 0;
    s32 vco2 = (maxvco2 - maxvco2 / 200) / 2;

    for (log2P = 0; clk && log2P < maxlog2P && clk <= (vco2 >> log2P); log2P++)
        ;
    clkP = clk << log2P;

    if (maxvco2 < clk + clk / 200) maxvco2 = clk + clk / 200;   /* +0.5% */

    for (M1 = minM1; M1 <= maxM1; M1++) {
        if (crystal / M1 < minU1) return bestclk;
        if (crystal / M1 > maxU1) continue;
        for (N1 = minN1; N1 <= maxN1; N1++) {
            calcclk1 = crystal * N1 / M1;
            if (calcclk1 < minvco1) continue;
            if (calcclk1 > maxvco1) break;
            for (M2 = minM2; M2 <= maxM2; M2++) {
                if (calcclk1 / M2 < minU2) break;
                if (calcclk1 / M2 > maxU2) continue;
                N2 = (clkP * M2 + calcclk1 / 2) / calcclk1;     /* add calcclk1/2 to round better */
                if (N2 < minN2) continue;
                if (N2 > maxN2) break;
                if (!fixedgain2) {
                    if (chip_version < 0x60)
                        if (N2 / M2 < 4 || N2 / M2 > 10) continue;
                    calcclk2 = calcclk1 * N2 / M2;
                    if (calcclk2 < minvco2) break;
                    if (calcclk2 > maxvco2) continue;
                } else {
                    calcclk2 = calcclk1;
                }
                calcclkout = calcclk2 >> log2P;
                delta = sabs(calcclkout - clk);
                if (delta < bestdelta) {
                    bestdelta = delta;
                    bestclk = calcclkout;
                    *pN1 = N1;
                    *pM1 = M1;
                    *pN2 = N2;
                    *pM2 = M2;
                    *pP = log2P;
                    if (delta == 0) return bestclk;
                }
            }
        }
    }
    return bestclk;
}

u32 nv50_pll_calc(const struct nv50_bios *b, const struct nv50_pll_limits *info, u32 khz,
                  int *N1, int *M1, int *N2, int *M2, int *P)
{
    s32 ret;
    if (!info->vco2.max_freq || !N2) {
        ret = getMNP_single(b, info, (s32)khz, N1, M1, P);
        if (N2) { *N2 = 1; *M2 = 1; }
    } else {
        ret = getMNP_double(b, info, (s32)khz, N1, M1, N2, M2, P);
    }
    if (!ret) os_err("vbios: pll %08x: no coefficients for %u kHz", info->reg, khz);
    return (u32)ret;
}

/* ---------------------------------------------------------------- ramcfg (ramcfg.c) */

u8 nv50_bios_ramcfg_count(const struct nv50_bios *b)
{
    struct nv50_bit_entry M;
    if (nv50_bit_entry(b, 'M', &M)) {
        if (M.version == 1 && M.length >= 5) return rd08(b, M.offset + 2);
        if (M.version == 2 && M.length >= 3) return rd08(b, M.offset + 0);
    }
    return 0;
}

/* nvbios_ramcfg_index with the strap value passed in (the M0203 path of
 * BIT M version 2 is for later chips; version 2 falls back to its xlat) */
u8 nv50_bios_ramcfg_index(const struct nv50_bios *b, u32 strap_reg)
{
    struct nv50_bit_entry M;
    u8 strap = (u8)((strap_reg & 0x0000003cu) >> 2);
    u32 xlat = 0;
    if (nv50_bit_entry(b, 'M', &M)) {
        if (M.version == 1 && M.length >= 5) xlat = rd16(b, M.offset + 3);
        if (M.version == 2 && M.length >= 3) xlat = rd16(b, M.offset + 1);
    }
    if (xlat) strap = rd08(b, xlat + strap);
    return strap;
}
