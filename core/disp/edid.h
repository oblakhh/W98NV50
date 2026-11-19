/* SPDX-License-Identifier: MIT */
/*
 * edid.h - EDID 1.x: identity, the preferred detailed timing (modeset M6,
 * docs/history/plans/modeset-plan.md) and the screen's declared capabilities
 * (the display policy, docs/display-policy.md). Portable C; the sink's EDID is
 * read over the bit-banged I2C port of the output's DCB entry (disp/i2c.h).
 *
 * The output timing of a digital screen is its preferred mode, the first
 * detailed timing descriptor (EDID 1.3+: feature byte 0x18 bit 1; every
 * sink we know sets it); the desktop is scaled onto it (nv50_disp_view).
 * An analog screen gets the desktop mode's own timing, checked against
 * the range limits and the listed modes (nv50_edid_check).
 * Fixtures: ref/dumps/2026-11-08-ms2130-edid.bin (the capture card,
 * digital) and ref/dumps/2026-11-08-ev2436w-edid.bin (the owner's EIZO,
 * analog through a DVI-I-to-VGA adapter), embedded in core/tests.
 */
#ifndef NV50_DISP_EDID_H
#define NV50_DISP_EDID_H

#include "nv50core/types.h"

struct nv50_i2c_bus;

/* A mode as DRM describes it (drm_display_mode crtc_* fields): the input
 * of nv50_disp_mode_calc (disp.h), the EDID's detailed timings. */
struct nv50_disp_timing {
    u32 clock;          /* kHz */
    u16 hdisplay, hsync_start, hsync_end, htotal;
    u16 vdisplay, vsync_start, vsync_end, vtotal;
    nv_bool nhsync, nvsync;     /* negative sync polarity */
};

#define NV50_EDID_BLOCK     128
#define NV50_EDID_MAX       256     /* block 0 and one extension */

struct nv50_edid {
    char mfg[4];                /* PNP id, e.g. "HJW" */
    u16 product;
    u8 version, revision;       /* 1.3, 1.4 */
    u8 extensions;              /* extension block count (byte 126) */
    char name[14];              /* monitor name descriptor (0xfc), "" when absent */
    nv_bool preferred_valid;
    u16 width_mm, height_mm;    /* from bytes 21/22 (cm), 0 when unknown */
};

/* Checks the header and checksum of a 128-byte block; block 0 also needs
 * the 00 ff.. ff 00 header. 0 or -1. */
int  nv50_edid_block_ok(const u8 *blk, nv_bool first);
/* Parses block 0 (validity checked first). Fills `e`, and `preferred`
 * (may be NULL) with descriptor 1 when it is a usable detailed timing:
 * a non-zero pixel clock, progressive, digital separate sync (the only
 * sync type a TMDS or VGA head here can drive; others are refused).
 * Returns 0, or -1 when the block is not a valid EDID. */
int  nv50_edid_parse(const u8 *blk, struct nv50_edid *e, struct nv50_disp_timing *preferred);
/* One 18-byte detailed timing descriptor to a DRM-style timing. 0, or -1
 * when it is not a timing (pixel clock 0: a monitor descriptor) or one
 * the head cannot drive (interlaced, stereo, analogue sync). */
int  nv50_edid_dtd(const u8 *dtd, struct nv50_disp_timing *t);

/* ---------------------------------------------------------------- capabilities
 * What a screen declares it can take (docs/display-policy.md "What a
 * screen may receive"): the input type, the range-limit descriptor, and
 * the modes it lists (detailed timings of block 0 and of a CEA extension,
 * standard timings, established timings, CEA short video descriptors).
 * nv50_edid_check decides whether one timing may be sent:
 *   no EDID   at most 1024x768 at 60 Hz (65 MHz), never more
 *   digital   only a listed mode (a DTD exactly, or a size and refresh a
 *             standard/established/CEA entry names); the driver always
 *             sends the preferred DTD, so this is the guard, not the choice
 *   analog    inside the range limits when the EDID has them (horizontal
 *             and vertical frequency, maximum pixel clock), or a listed
 *             mode; without range limits only a listed mode
 * VESA E-EDID 1.4 sections 3.6-3.10 (EDID 1.3 is the same without the
 * range descriptor's +255 offsets), CEA-861 7.5 (the extension's DTDs and
 * its video data block). */
#define NV50_EDID_DTDS      8       /* detailed timings kept: 4 in block 0, the rest from a CEA extension */
#define NV50_EDID_MODES     40      /* established, standard and CEA entries kept */

struct nv50_edid_mode {
    u16 w, h;
    u16 hz;                     /* nominal refresh */
    u16 src;                    /* NV50_EDID_SRC_* */
};
#define NV50_EDID_SRC_EST   1u      /* established timings (bytes 35-37) */
#define NV50_EDID_SRC_STD   2u      /* standard timings (bytes 38-53, descriptor 0xfa) */
#define NV50_EDID_SRC_CEA   3u      /* a CEA short video descriptor */

struct nv50_edid_caps {
    nv_bool valid;              /* from an EDID; NV_FALSE: the no-EDID cap (nv50_edid_caps_none) */
    nv_bool digital;            /* byte 20 bit 7: a digital input (DVI, HDMI, DP) */
    nv_bool range;              /* a range-limit descriptor (0xfd) */
    nv_bool gtf;                /* GTF timings inside the range are declared too: EDID 1.3 feature byte 24
                                 * bit 0; 1.4 the same bit (continuous frequency) with the range
                                 * descriptor's default or secondary GTF (byte 10 = 0 or 2) */
    u32 vmin, vmax;             /* Hz, from the range descriptor */
    u32 hmin, hmax;             /* kHz */
    u32 max_clock;              /* kHz, 0 when not stated */
    nv_bool preferred_valid;    /* dtd[0] is the preferred timing (block 0's first descriptor) */
    u32 ndtd;
    struct nv50_disp_timing dtd[NV50_EDID_DTDS];
    u32 nmodes;
    struct nv50_edid_mode mode[NV50_EDID_MODES];
    struct nv50_edid id;        /* identity (nv50_edid_parse) */
    u32 checksum;               /* block 0's checksum byte and its product/serial, to tell screens apart in the log */
};

/* Parses `len` bytes (128 or 256) into `caps`. 0, or -1 when block 0 is
 * not a valid EDID (caps is then the no-EDID cap). */
int  nv50_edid_caps_parse(const u8 *edid, u32 len, struct nv50_edid_caps *caps);
/* The cap for a screen without an EDID (valid NV_FALSE). */
void nv50_edid_caps_none(struct nv50_edid_caps *caps);

/* nv50_edid_check: 0 (NV50_EDID_FITS) when the screen may receive `t`,
 * else the NV50_EDID_WHY_* bits that refuse it. */
#define NV50_EDID_FITS          0u
#define NV50_EDID_WHY_NOEDID    (1u << 0)   /* over the no-EDID cap (1024x768 at 60 Hz) */
#define NV50_EDID_WHY_HFREQ     (1u << 1)   /* horizontal frequency outside the range limits */
#define NV50_EDID_WHY_VFREQ     (1u << 2)   /* vertical frequency outside them */
#define NV50_EDID_WHY_CLOCK     (1u << 3)   /* pixel clock above the stated maximum */
#define NV50_EDID_WHY_UNLISTED  (1u << 4)   /* not a listed mode (digital, or analog without range limits) */
#define NV50_EDID_WHY_NOGTF     (1u << 5)   /* a GTF timing for a screen that does not declare GTF (the caller's check) */
u32  nv50_edid_check(const struct nv50_edid_caps *caps, const struct nv50_disp_timing *t);
/* the no-EDID cap's limits */
#define NV50_EDID_NONE_W        1024u
#define NV50_EDID_NONE_H        768u
#define NV50_EDID_NONE_MHZ      60500u      /* 60 Hz and the DMT/CEA rates just above it */
#define NV50_EDID_NONE_CLOCK    65000u      /* kHz: DMT 1024x768@60 */

/* A timing's vertical refresh in mHz and rounded to Hz, its line rate in Hz */
u32  nv50_timing_mhz(const struct nv50_disp_timing *t);
u32  nv50_timing_hz(const struct nv50_disp_timing *t);
u32  nv50_timing_hfreq(const struct nv50_disp_timing *t);

/* Reads block 0 and, when announced, the first extension block at I2C
 * 0x50 (segment 0), each tried `tries` times (the MS2130 NACKs now and
 * then). `out` holds NV50_EDID_MAX bytes; *len is 128 or 256. Returns 0,
 * or -1 when block 0 never came (logged); a failed extension read is
 * logged and dropped (*len = 128). */
int  nv50_edid_read(struct nv50_i2c_bus *bus, u8 *out, u32 *len, u32 tries);

#endif
