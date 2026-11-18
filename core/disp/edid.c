/* SPDX-License-Identifier: MIT */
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

/* ---------------------------------------------------------------- capabilities */

u32 nv50_timing_mhz(const struct nv50_disp_timing *t)
{
    u64 px = (u64)t->htotal * t->vtotal;
    if (!px) return 0;
    return (u32)(((u64)t->clock * 1000000ull + px / 2) / px);
}

u32 nv50_timing_hz(const struct nv50_disp_timing *t)
{
    return (nv50_timing_mhz(t) + 500u) / 1000u;
}

u32 nv50_timing_hfreq(const struct nv50_disp_timing *t)
{
    if (!t->htotal) return 0;
    return (u32)(((u64)t->clock * 1000ull + t->htotal / 2) / t->htotal);
}

void nv50_edid_caps_none(struct nv50_edid_caps *caps)
{
    os_memset(caps, 0, sizeof *caps);
}

static void caps_add_mode(struct nv50_edid_caps *caps, u32 w, u32 h, u32 hz, u32 src)
{
    u32 i;
    if (!w || !h || !hz) return;
    for (i = 0; i < caps->nmodes; i++)
        if (caps->mode[i].w == w && caps->mode[i].h == h && caps->mode[i].hz == hz) return;
    if (caps->nmodes >= NV50_EDID_MODES) return;
    caps->mode[caps->nmodes].w = (u16)w;
    caps->mode[caps->nmodes].h = (u16)h;
    caps->mode[caps->nmodes].hz = (u16)hz;
    caps->mode[caps->nmodes].src = (u16)src;
    caps->nmodes++;
}

static void caps_add_dtd(struct nv50_edid_caps *caps, const u8 *d)
{
    struct nv50_disp_timing t;
    if (caps->ndtd >= NV50_EDID_DTDS || nv50_edid_dtd(d, &t)) return;
    caps->dtd[caps->ndtd++] = t;
}

/* a standard timing (two bytes; 01 01 unused): width (b0 + 31) * 8, the
 * height by the aspect bits (EDID 1.3+: 00 16:10, 01 4:3, 10 5:4, 11
 * 16:9; before 1.3 00 meant 1:1), refresh (b1 & 0x3f) + 60 */
static void caps_add_std(struct nv50_edid_caps *caps, u8 b0, u8 b1, u8 revision)
{
    u32 w, h;
    if (b0 <= 0x01) return;                             /* 01 01 unused; 01 00 and 00 00 seen too (the MS2130) */
    w = ((u32)b0 + 31u) * 8u;
    switch (b1 >> 6) {
    case 0: h = revision < 3 ? w : w * 10u / 16u; break;
    case 1: h = w * 3u / 4u; break;
    case 2: h = w * 4u / 5u; break;
    default: h = w * 9u / 16u; break;
    }
    caps_add_mode(caps, w, h, (b1 & 0x3fu) + 60u, NV50_EDID_SRC_STD);
}

/* E-EDID 1.4 table 3.18: the established timings I and II, bit 7 first
 * (1024x768@87 interlaced left out: the head here drives progressive only) */
static const struct { u16 w, h, hz; } est_timings[17] = {
    {  720, 400, 70 }, {  720, 400, 88 }, {  640, 480, 60 }, {  640, 480, 67 },
    {  640, 480, 72 }, {  640, 480, 75 }, {  800, 600, 56 }, {  800, 600, 60 },
    {  800, 600, 72 }, {  800, 600, 75 }, {  832, 624, 75 }, {    0,   0,  0 },
    { 1024, 768, 60 }, { 1024, 768, 70 }, { 1024, 768, 75 }, { 1280, 1024, 75 },
    { 1152, 870, 75 }
};

/* CEA-861 VICs of the progressive modes a capture card or a TV lists */
static const struct { u8 vic; u16 w, h, hz; } cea_vics[] = {
    { 1, 640, 480, 60 }, { 2, 720, 480, 60 }, { 3, 720, 480, 60 }, { 4, 1280, 720, 60 }, { 16, 1920, 1080, 60 },
    { 17, 720, 576, 50 }, { 18, 720, 576, 50 }, { 19, 1280, 720, 50 }, { 31, 1920, 1080, 50 },
    { 32, 1920, 1080, 24 }, { 33, 1920, 1080, 25 }, { 34, 1920, 1080, 30 }
};

static void caps_cea(struct nv50_edid_caps *caps, const u8 *x)
{
    u32 dtd = x[2], i, k;
    if (x[0] != 0x02 || dtd > 127) return;
    /* the data block collection, bytes 4 .. dtd - 1: the video data
     * block's (tag 2) short descriptors */
    for (i = 4; x[1] >= 3 && dtd >= 4 && i < dtd; ) {      /* revisions 1-2 have no data block collection */
        u32 tag = x[i] >> 5, n = x[i] & 0x1fu;
        if (tag == 2)
            for (k = 1; k <= n && i + k < dtd; k++) {
                u32 vic = x[i + k] & 0x7fu, j;
                for (j = 0; j < sizeof cea_vics / sizeof cea_vics[0]; j++)
                    if (cea_vics[j].vic == vic) caps_add_mode(caps, cea_vics[j].w, cea_vics[j].h, cea_vics[j].hz, NV50_EDID_SRC_CEA);
            }
        i += n + 1;
    }
    for (i = dtd; dtd >= 4 && i + 18 <= 127; i += 18) {
        if (!x[i] && !x[i + 1]) break;
        caps_add_dtd(caps, x + i);
    }
}

int nv50_edid_caps_parse(const u8 *edid, u32 len, struct nv50_edid_caps *caps)
{
    u32 i, k;
    nv50_edid_caps_none(caps);
    if (len < NV50_EDID_BLOCK || nv50_edid_parse(edid, &caps->id, NULL)) return -1;
    caps->valid = NV_TRUE;
    caps->digital = (edid[20] & 0x80) ? NV_TRUE : NV_FALSE;
    caps->checksum = edid[127] | (u32)caps->id.product << 8 | (u32)edid[12] << 24;
    /* descriptor 1 is the preferred timing when it is one */
    caps_add_dtd(caps, edid + 54);
    caps->preferred_valid = caps->ndtd ? NV_TRUE : NV_FALSE;
    for (i = 1; i < 4; i++) {
        const u8 *d = edid + 54 + 18 * i;
        if (d[0] || d[1]) { caps_add_dtd(caps, d); continue; }
        if (d[3] == 0xfd) {                             /* range limits */
            u32 off = caps->id.revision >= 4 ? d[4] : 0;
            caps->range = NV_TRUE;
            caps->vmin = d[5] + ((off & 3u) == 3u ? 255u : 0u);
            caps->vmax = d[6] + ((off & 2u) ? 255u : 0u);
            caps->hmin = d[7] + (((off >> 2) & 3u) == 3u ? 255u : 0u);
            caps->hmax = d[8] + (((off >> 2) & 2u) ? 255u : 0u);
            caps->max_clock = (u32)d[9] * 10000u;
            if (caps->id.revision >= 4) caps->gtf = (edid[24] & 1u) && (d[10] == 0x00 || d[10] == 0x02);
            else caps->gtf = (edid[24] & 1u) ? NV_TRUE : NV_FALSE;
        } else if (d[3] == 0xfa) {                      /* six more standard timings */
            for (k = 0; k < 6; k++) caps_add_std(caps, d[5 + 2 * k], d[6 + 2 * k], caps->id.revision);
        }
    }
    for (i = 0; i < 17; i++) {
        u32 byte = 35 + i / 8, bit = 7 - (i % 8);
        if (est_timings[i].w && (edid[byte] >> bit) & 1u)
            caps_add_mode(caps, est_timings[i].w, est_timings[i].h, est_timings[i].hz, NV50_EDID_SRC_EST);
    }
    for (i = 0; i < 8; i++) caps_add_std(caps, edid[38 + 2 * i], edid[39 + 2 * i], caps->id.revision);
    if (len >= NV50_EDID_MAX && edid[126] && nv50_edid_block_ok(edid + NV50_EDID_BLOCK, NV_FALSE) == 0)
        caps_cea(caps, edid + NV50_EDID_BLOCK);
    return 0;
}

/* a DTD the screen lists, the same raster within 0.5 % of its clock */
static nv_bool caps_has_dtd(const struct nv50_edid_caps *caps, const struct nv50_disp_timing *t)
{
    u32 i;
    for (i = 0; i < caps->ndtd; i++) {
        const struct nv50_disp_timing *d = &caps->dtd[i];
        u32 lo = d->clock - d->clock / 200u, hi = d->clock + d->clock / 200u;
        if (d->hdisplay == t->hdisplay && d->vdisplay == t->vdisplay && d->htotal == t->htotal && d->vtotal == t->vtotal &&
            t->clock >= lo && t->clock <= hi)
            return NV_TRUE;
    }
    return NV_FALSE;
}

static nv_bool caps_listed(const struct nv50_edid_caps *caps, const struct nv50_disp_timing *t)
{
    u32 i, mhz = nv50_timing_mhz(t);
    if (caps_has_dtd(caps, t)) return NV_TRUE;
    for (i = 0; i < caps->nmodes; i++) {
        const struct nv50_edid_mode *m = &caps->mode[i];
        if (m->w == t->hdisplay && m->h == t->vdisplay && mhz + 1000u >= (u32)m->hz * 1000u && mhz <= (u32)m->hz * 1000u + 1000u)
            return NV_TRUE;
    }
    return NV_FALSE;
}

u32 nv50_edid_check(const struct nv50_edid_caps *caps, const struct nv50_disp_timing *t)
{
    u32 why = 0, hz, mhz;
    if (!t->clock || !t->htotal || !t->vtotal) return NV50_EDID_WHY_UNLISTED;
    mhz = nv50_timing_mhz(t);
    if (!caps->valid) {
        if (t->hdisplay > NV50_EDID_NONE_W || t->vdisplay > NV50_EDID_NONE_H || mhz > NV50_EDID_NONE_MHZ ||
            t->clock > NV50_EDID_NONE_CLOCK)
            why |= NV50_EDID_WHY_NOEDID;
        return why;
    }
    if (caps->digital) return caps_listed(caps, t) ? NV50_EDID_FITS : NV50_EDID_WHY_UNLISTED;
    if (!caps->range) return caps_listed(caps, t) ? NV50_EDID_FITS : NV50_EDID_WHY_UNLISTED;
    /* the range descriptor's integers: half a unit below the minimum is
     * inside (59.94 Hz against "60"), a fifth of one above the maximum
     * (60.004 Hz against "60"; DMT 1600x1200@65's 81.25 kHz is not inside
     * "81") */
    hz = nv50_timing_hfreq(t);
    if (hz + 500u < caps->hmin * 1000u || hz > caps->hmax * 1000u + 200u) why |= NV50_EDID_WHY_HFREQ;
    if (mhz + 500u < caps->vmin * 1000u || mhz > caps->vmax * 1000u + 200u) why |= NV50_EDID_WHY_VFREQ;
    if (caps->max_clock && t->clock > caps->max_clock) why |= NV50_EDID_WHY_CLOCK;
    if (why && caps_has_dtd(caps, t)) why = 0;          /* a detailed timing the screen lists is declared too */
    return why;
}
