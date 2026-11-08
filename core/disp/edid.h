/*
 * edid.h - EDID 1.x block 0: identity and the preferred detailed timing
 * (modeset M6, docs/modeset-plan.md). Portable C; the sink's EDID is read
 * over the bit-banged I2C port of the output's DCB entry (disp/i2c.h).
 *
 * What the mode set needs from the EDID is one output timing: the first
 * detailed timing descriptor, which EDID 1.3+ defines as the preferred
 * mode (feature byte 0x18 bit 1; every sink we know sets it). Standard
 * and established timings are not parsed: the output timing is the
 * sink's native one, the desktop size is scaled onto it (nv50_disp_view).
 * Fixture: ref/dumps/2026-11-08-ms2130-edid.bin (also embedded in
 * core/tests/test_disp.c).
 */
#ifndef NV50_DISP_EDID_H
#define NV50_DISP_EDID_H

#include "nv50core/types.h"

struct nv50_disp_timing;
struct nv50_i2c_bus;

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

/* Reads block 0 and, when announced, the first extension block at I2C
 * 0x50 (segment 0), each tried `tries` times (the MS2130 NACKs now and
 * then). `out` holds NV50_EDID_MAX bytes; *len is 128 or 256. Returns 0,
 * or -1 when block 0 never came (logged); a failed extension read is
 * logged and dropped (*len = 128). */
int  nv50_edid_read(struct nv50_i2c_bus *bus, u8 *out, u32 *len, u32 tries);

#endif
