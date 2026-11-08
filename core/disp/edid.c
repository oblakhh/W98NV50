/*
 * edid.c - EDID block 0 parsing and the I2C read (edid.h).
 *
 * The descriptor layout follows VESA E-EDID 1.4 section 3.10 (the same
 * as drm_edid.c's struct detailed_pixel_timing): pixel clock in 10 kHz,
 * 12-bit active/blanking, 10-bit sync offsets/widths with their high
 * bits in byte 11, the flags in byte 17.
 */
#include "disp/edid.h"
#include "disp/disp.h"
#include "disp/i2c.h"

int nv50_edid_block_ok(const u8 *blk, nv_bool first)
{
    static const u8 hdr[8] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };
    u8 sum = 0;
    u32 i;
    for (i = 0; i < NV50_EDID_BLOCK; i++) sum = (u8)(sum + blk[i]);
    if (sum) return -1;
    if (first)
        for (i = 0; i < 8; i++) if (blk[i] != hdr[i]) return -1;
    return 0;
}

int nv50_edid_dtd(const u8 *dtd, struct nv50_disp_timing *t)
{
    u32 clock = (u32)(dtd[0] | dtd[1] << 8) * 10;      /* kHz */
    u32 ha = dtd[2] | (dtd[4] & 0xf0) << 4, hb = dtd[3] | (dtd[4] & 0x0f) << 8;
    u32 va = dtd[5] | (dtd[7] & 0xf0) << 4, vb = dtd[6] | (dtd[7] & 0x0f) << 8;
    u32 hso = dtd[8] | (dtd[11] & 0xc0) << 2, hsw = dtd[9] | (dtd[11] & 0x30) << 4;
    u32 vso = dtd[10] >> 4 | (dtd[11] & 0x0c) << 2, vsw = (dtd[10] & 0x0f) | (dtd[11] & 0x03) << 4;
    u8 flags = dtd[17];

    if (!clock) return -1;                              /* a monitor descriptor */
    if (!ha || !va || !hb || !vb || !hsw || !vsw) return -1;
    if (hso + hsw > hb || vso + vsw > vb) return -1;
    if (flags & 0x80) return -1;                        /* interlaced */
    if (flags & 0x60) return -1;                        /* stereo */
    if ((flags & 0x18) != 0x18) return -1;              /* not digital separate sync */
    os_memset(t, 0, sizeof *t);
    t->clock = clock;
    t->hdisplay = (u16)ha;
    t->hsync_start = (u16)(ha + hso);
    t->hsync_end = (u16)(ha + hso + hsw);
    t->htotal = (u16)(ha + hb);
    t->vdisplay = (u16)va;
    t->vsync_start = (u16)(va + vso);
    t->vsync_end = (u16)(va + vso + vsw);
    t->vtotal = (u16)(va + vb);
    t->nhsync = (flags & 0x02) ? NV_FALSE : NV_TRUE;    /* bit 1: hsync positive */
    t->nvsync = (flags & 0x04) ? NV_FALSE : NV_TRUE;    /* bit 2: vsync positive */
    return 0;
}

int nv50_edid_parse(const u8 *blk, struct nv50_edid *e, struct nv50_disp_timing *preferred)
{
    u16 mfg;
    u32 i, k;

    os_memset(e, 0, sizeof *e);
    if (nv50_edid_block_ok(blk, NV_TRUE)) return -1;
    mfg = (u16)(blk[8] << 8 | blk[9]);
    e->mfg[0] = (char)('@' + ((mfg >> 10) & 31));
    e->mfg[1] = (char)('@' + ((mfg >> 5) & 31));
    e->mfg[2] = (char)('@' + (mfg & 31));
    e->mfg[3] = 0;
    e->product = (u16)(blk[10] | blk[11] << 8);
    e->version = blk[18];
    e->revision = blk[19];
    e->width_mm = (u16)(blk[21] * 10);
    e->height_mm = (u16)(blk[22] * 10);
    e->extensions = blk[126];
    for (i = 0; i < 4; i++) {                           /* descriptors at 54, 72, 90, 108 */
        const u8 *d = blk + 54 + 18 * i;
        if (d[0] || d[1] || d[3] != 0xfc) continue;     /* monitor name */
        for (k = 0; k < 13 && d[5 + k] != 0x0a; k++) e->name[k] = (char)d[5 + k];
        e->name[k] = 0;
    }
    {
        struct nv50_disp_timing t;
        if (nv50_edid_dtd(blk + 54, &t) == 0) {
            e->preferred_valid = NV_TRUE;
            if (preferred) *preferred = t;
        }
    }
    return 0;
}

int nv50_edid_read(struct nv50_i2c_bus *bus, u8 *out, u32 *len, u32 tries)
{
    u32 t, fails = 0;
    u8 off = 0;
    nv_bool ok = NV_FALSE;

    *len = 0;
    for (t = 0; t < tries && !ok; t++) {
        if (nv50_i2c_bus_write_read(bus, 0x50, &off, 1, out, NV50_EDID_BLOCK) == 0 &&
            nv50_edid_block_ok(out, NV_TRUE) == 0)
            ok = NV_TRUE;
        else
            fails++;
    }
    if (!ok) {
        os_info("edid: i2c %u (port %06x): no EDID (%u tries)", bus->index, bus->addr, fails);
        return -1;
    }
    if (fails) os_info("edid: i2c %u: block 0 after %u failed tries", bus->index, fails);
    *len = NV50_EDID_BLOCK;
    if (!out[126]) return 0;
    off = NV50_EDID_BLOCK;
    for (t = 0, ok = NV_FALSE; t < tries && !ok; t++) {
        if (nv50_i2c_bus_write_read(bus, 0x50, &off, 1, out + NV50_EDID_BLOCK, NV50_EDID_BLOCK) == 0 &&
            nv50_edid_block_ok(out + NV50_EDID_BLOCK, NV_FALSE) == 0)
            ok = NV_TRUE;
    }
    if (ok) *len = NV50_EDID_MAX;
    else os_warn("edid: i2c %u: the extension block did not read (%u tries); block 0 kept", bus->index, tries);
    return 0;
}
