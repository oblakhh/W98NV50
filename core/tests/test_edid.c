/*
 * test_edid.c - the screens' declared capabilities (core/disp/edid.c
 * nv50_edid_caps_parse / nv50_edid_check, docs/display-policy.md "What a
 * screen may receive") and the analog timings (core/disp/mode.c
 * nv50_disp_timing_std / _gtf), with the two real EDIDs of the owner's
 * setup and synthetic ones:
 *   - ref/dumps/2026-11-08-ms2130-edid.bin: the MS2130 capture card,
 *     digital, preferred CEA 1080p60, one CEA extension
 *   - ref/dumps/2026-11-08-ev2436w-edid.bin: the EIZO EV2436W through the
 *     DVI-I-to-VGA adapter, analog, range 55-76 Hz / 31-81 kHz, preferred
 *     DMT 1920x1200@60 (193.25 MHz)
 *   - a CRT: analog, range 50-120 Hz / 30-70 kHz, 140 MHz, preferred
 *     1024x768@85, no standard timings
 *   - an analog screen without range limits (listed modes only)
 *   - no EDID: at most 1024x768 at 60 Hz
 * No hardware.
 */
#include "testcore.h"
#include "disp/disp.h"
#include "disp/edid.h"

static const u8 edid_ms2130[256] = {
    0x00,0xff,0xff,0xff,0xff,0xff,0xff,0x00, 0x21,0x57,0x30,0x21,0x34,0xb4,0x34,0x01,
    0x34,0x21,0x01,0x03,0x80,0x46,0x27,0x78, 0x02,0x28,0x95,0xa7,0x55,0x4e,0xa3,0x26,
    0x0f,0x50,0x54,0x21,0x08,0x00,0xd1,0xc0, 0x81,0xc0,0x01,0x00,0x01,0x00,0x01,0x00,
    0x01,0x00,0x01,0x00,0x01,0x00,0x02,0x3a, 0x80,0x18,0x71,0x38,0x2d,0x40,0x58,0x2c,
    0x45,0x00,0xc4,0x8e,0x21,0x00,0x00,0x1e, 0x00,0x00,0x00,0xfd,0x00,0x18,0x55,0x1e,
    0x64,0x1e,0x00,0x0a,0x20,0x20,0x20,0x20, 0x20,0x20,0x00,0x00,0x00,0xfc,0x00,0x48,
    0x44,0x20,0x54,0x4f,0x20,0x55,0x53,0x42, 0x0a,0x20,0x20,0x20,0x00,0x00,0x00,0x10,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x01,0xf4,
    0x02,0x03,0x30,0x71,0x4e,0x10,0x1f,0x22, 0x21,0x20,0x04,0x13,0x3e,0x3d,0x3c,0x5f,
    0x64,0x05,0x14,0x23,0x09,0x07,0x07,0x83, 0x01,0x00,0x00,0x6e,0x03,0x0c,0x00,0x10,
    0x00,0x00,0x3c,0x20,0x00,0x80,0x01,0x02, 0x03,0x04,0xe5,0x0e,0x61,0x60,0x66,0x65,
    0x6a,0x5e,0x00,0xa0,0xa0,0xa0,0x29,0x50, 0x30,0x20,0x25,0x00,0xb0,0x13,0x32,0x00,
    0x00,0x18,0x19,0x64,0x00,0x80,0xa3,0xa0, 0x2c,0x50,0xb0,0x10,0x35,0x10,0xb0,0x13,
    0x32,0x00,0x00,0x18,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xaf,
};

/* read 2026-11-08 by `nv50tool disp-probe --save` from I2C 1 (connector 1) */
static const u8 edid_ev2436w[128] = {
    0x00,0xff,0xff,0xff,0xff,0xff,0xff,0x00, 0x15,0xc3,0x86,0x23,0x01,0x01,0x01,0x01,
    0x28,0x16,0x01,0x03,0x68,0x34,0x21,0x78, 0xea,0xf9,0x15,0xa3,0x54,0x50,0x9e,0x27,
    0x12,0x50,0x54,0xaf,0xcf,0x00,0xa9,0x40, 0x81,0x80,0x81,0x40,0xb3,0x00,0x81,0xc0,
    0x01,0x01,0x01,0x01,0x01,0x01,0x7d,0x4b, 0x80,0xa0,0x72,0xb0,0x2d,0x40,0x88,0xc8,
    0x36,0x00,0x07,0x44,0x21,0x00,0x00,0x1c, 0x00,0x00,0x00,0xff,0x00,0x30,0x30,0x30,
    0x30,0x30,0x30,0x30,0x30,0x0a,0x20,0x20, 0x20,0x20,0x00,0x00,0x00,0xfd,0x00,0x37,
    0x4c,0x1f,0x51,0xc8,0x00,0x0a,0x20,0x20, 0x20,0x20,0x20,0x20,0x00,0x00,0x00,0xfc,
    0x00,0x45,0x56,0x32,0x34,0x33,0x36,0x57, 0x0a,0x20,0x20,0x20,0x20,0x20,0x00,0xb6,
};

static void fix_checksum(u8 *blk)
{
    u8 sum = 0;
    u32 i;
    for (i = 0; i < 127; i++) sum = (u8)(sum + blk[i]);
    blk[127] = (u8)(0x100 - sum);
}

/* A CRT's EDID 1.3: analog input (byte 20 = 0x0e), preferred 1024x768@85
 * (DMT 0x13 as a DTD), range limits 50-120 Hz / 30-70 kHz / 140 MHz, the
 * name "TEST CRT"; established 640x480@60/75, 800x600@60, 1024x768@60;
 * no standard timings. `range` 0 leaves the range descriptor out (a dummy
 * descriptor instead). */
static void make_crt(u8 *e, int range)
{
    static const u8 hdr[8] = { 0x00,0xff,0xff,0xff,0xff,0xff,0xff,0x00 };
    static const u8 dtd85[18] = { 0xea,0x24, 0x00,0x60, 0x41, 0x00,0x28, 0x30, 0x30,0x60, 0x13, 0x00,
                                  0x00,0x00,0x00,0x00,0x00, 0x1e };
    u32 i;
    memset(e, 0, 128);
    memcpy(e, hdr, 8);
    e[8] = 0x4c; e[9] = 0x2d;                       /* "SAM" */
    e[10] = 0x34; e[11] = 0x12;
    e[18] = 1; e[19] = 3;
    e[20] = 0x0e;                                   /* analog, 0.7 V, separate/composite/sync-on-green */
    e[21] = 32; e[22] = 24;
    e[35] = 0x25;                                   /* 640x480@60, 640x480@75, 800x600@60 */
    e[36] = 0x08;                                   /* 1024x768@60 */
    for (i = 38; i < 54; i++) e[i] = 0x01;          /* standard timings unused */
    memcpy(e + 54, dtd85, 18);
    if (range) {
        static const u8 rd[18] = { 0,0,0,0xfd,0, 50,120, 30,70, 14, 0x00, 0x0a, 0x20,0x20,0x20,0x20,0x20,0x20 };
        memcpy(e + 72, rd, 18);
    } else {
        e[72 + 3] = 0x10;                           /* dummy descriptor */
    }
    {
        static const u8 nm[18] = { 0,0,0,0xfc,0, 'T','E','S','T',' ','C','R','T',0x0a,0x20,0x20,0x20,0x20 };
        memcpy(e + 90, nm, 18);
    }
    e[108 + 3] = 0x10;
    fix_checksum(e);
}

static void timing(u32 w, u32 h, u32 hz, struct nv50_disp_timing *t)
{
    memset(t, 0, sizeof *t);
    CHECK_EQ(nv50_disp_timing_std(w, h, hz, t), 0);
}

static void test_ms2130(void)
{
    static struct nv50_edid_caps c;
    struct nv50_disp_timing t, ref;
    u32 i, cea = 0;
    CHECK_EQ(nv50_edid_caps_parse(edid_ms2130, 256, &c), 0);
    CHECK(c.valid);
    CHECK(c.digital);
    CHECK(strcmp(c.id.name, "HD TO USB") == 0);
    CHECK(c.range);
    CHECK_EQ(c.vmin, 24); CHECK_EQ(c.vmax, 85); CHECK_EQ(c.hmin, 30); CHECK_EQ(c.hmax, 100); CHECK_EQ(c.max_clock, 300000);
    CHECK(c.preferred_valid);
    nv50_disp_timing_1080p60(&ref);
    CHECK(memcmp(&c.dtd[0], &ref, sizeof ref) == 0);
    CHECK(c.ndtd >= 2);                             /* block 0's and the extension's DTDs */
    for (i = 0; i < c.nmodes; i++) if (c.mode[i].src == NV50_EDID_SRC_CEA) cea++;
    CHECK(cea >= 3);
    /* digital: the preferred and the listed modes, nothing else */
    CHECK_EQ(nv50_edid_check(&c, &ref), NV50_EDID_FITS);
    timing(1024, 768, 60, &t);                      /* established 1024x768@60 */
    CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);
    timing(1600, 1200, 60, &t);
    CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_UNLISTED);
    timing(1024, 768, 75, &t);                      /* inside its range, but a digital screen takes listed modes only */
    CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_UNLISTED);
    timing(1920, 1080, 75, &t);
    CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_UNLISTED);
}

static void test_ev2436w(void)
{
    static struct nv50_edid_caps c;
    struct nv50_disp_timing t;
    CHECK_EQ(nv50_edid_caps_parse(edid_ev2436w, 128, &c), 0);
    CHECK(c.valid);
    CHECK(!c.digital);
    CHECK(strcmp(c.id.mfg, "ENC") == 0);
    CHECK(strcmp(c.id.name, "EV2436W") == 0);
    CHECK(c.range);
    CHECK_EQ(c.vmin, 55); CHECK_EQ(c.vmax, 76); CHECK_EQ(c.hmin, 31); CHECK_EQ(c.hmax, 81);
    CHECK_EQ(c.max_clock, 2000000);                 /* 0xc8: what the monitor states, 2 GHz (the card's DAC limit applies) */
    CHECK(c.preferred_valid);
    CHECK_EQ(c.dtd[0].clock, 193250); CHECK_EQ(c.dtd[0].hdisplay, 1920); CHECK_EQ(c.dtd[0].vdisplay, 1200);
    CHECK_EQ(c.dtd[0].htotal, 2592); CHECK_EQ(c.dtd[0].vtotal, 1245);
    CHECK(c.dtd[0].nhsync); CHECK(!c.dtd[0].nvsync);
    /* the preferred is DMT 1920x1200@60 exactly */
    timing(1920, 1200, 60, &t);
    CHECK(memcmp(&t, &c.dtd[0], sizeof t) == 0);
    CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);
    /* established 1024x768@75, 1280x1024@75; standard 1600x1200@60, 1280x1024@60, 1680x1050@60 */
    CHECK(c.nmodes >= 14);
    /* inside 55-76 Hz / 31-81 kHz */
    timing(640, 480, 60, &t);   CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);     /* 31.47 kHz */
    timing(640, 480, 75, &t);   CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);
    timing(800, 600, 56, &t);   CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);
    timing(1024, 768, 70, &t);  CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);
    timing(1024, 768, 75, &t);  CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);
    timing(1280, 1024, 75, &t); CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);     /* 79.98 kHz */
    timing(1600, 1200, 60, &t); CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);     /* 75 kHz */
    timing(1920, 1080, 60, &t); CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);
    /* outside */
    timing(640, 480, 85, &t);   CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_VFREQ);
    timing(1024, 768, 85, &t);  CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_VFREQ);
    timing(1280, 1024, 85, &t); CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_VFREQ | NV50_EDID_WHY_HFREQ);
    timing(1600, 1200, 65, &t); CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_HFREQ); /* 81.25 kHz > 81 */
    timing(1920, 1200, 75, &t); CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_HFREQ); /* 94 kHz */
}

static void test_crt(void)
{
    static struct nv50_edid_caps c;
    struct nv50_disp_timing t;
    u8 e[128];
    make_crt(e, 1);
    CHECK_EQ(nv50_edid_block_ok(e, NV_TRUE), 0);
    CHECK_EQ(nv50_edid_caps_parse(e, 128, &c), 0);
    CHECK(c.valid); CHECK(!c.digital); CHECK(c.range);
    CHECK_EQ(c.vmin, 50); CHECK_EQ(c.vmax, 120); CHECK_EQ(c.hmin, 30); CHECK_EQ(c.hmax, 70); CHECK_EQ(c.max_clock, 140000);
    CHECK(strcmp(c.id.name, "TEST CRT") == 0);
    CHECK(c.preferred_valid);
    CHECK_EQ(c.dtd[0].clock, 94500); CHECK_EQ(c.dtd[0].htotal, 1376); CHECK_EQ(c.dtd[0].vtotal, 808);
    CHECK_EQ(c.nmodes, 4);
    timing(1024, 768, 85, &t);  CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);     /* 68.7 kHz */
    timing(800, 600, 85, &t);   CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);
    timing(640, 480, 100, &t);  CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);     /* GTF, 50.9 kHz */
    timing(640, 480, 120, &t);  CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);     /* GTF, 61.8 kHz */
    timing(1280, 1024, 60, &t); CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);     /* 64 kHz, 108 MHz */
    timing(1280, 1024, 75, &t); CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_HFREQ);  /* 80 kHz */
    timing(1600, 1200, 60, &t); CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_HFREQ | NV50_EDID_WHY_CLOCK);
    timing(800, 600, 120, &t);  CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_HFREQ);  /* GTF, 76 kHz */
    timing(640, 480, 60, &t);   CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);

    /* the same screen without the range descriptor: only what it lists */
    make_crt(e, 0);
    CHECK_EQ(nv50_edid_caps_parse(e, 128, &c), 0);
    CHECK(!c.range);
    timing(1024, 768, 85, &t);  CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);     /* the DTD */
    timing(1024, 768, 60, &t);  CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);     /* established */
    timing(640, 480, 75, &t);   CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);
    timing(800, 600, 75, &t);   CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_UNLISTED);
    timing(1024, 768, 70, &t);  CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_UNLISTED);
}

static void test_none(void)
{
    static struct nv50_edid_caps c;
    struct nv50_disp_timing t;
    u8 bad[128];
    nv50_edid_caps_none(&c);
    CHECK(!c.valid);
    timing(640, 480, 60, &t);   CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);
    timing(800, 600, 60, &t);   CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);
    timing(1024, 768, 60, &t);  CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_FITS);
    timing(1024, 768, 70, &t);  CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_NOEDID);
    timing(640, 480, 72, &t);   CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_NOEDID);
    timing(1280, 1024, 60, &t); CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_NOEDID);
    nv50_disp_timing_1080p60(&t);
    CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_NOEDID);
    /* a corrupt EDID is no EDID */
    memcpy(bad, edid_ev2436w, 128);
    bad[30] ^= 0x40;
    CHECK_EQ(nv50_edid_caps_parse(bad, 128, &c), -1);
    CHECK(!c.valid);
    timing(1920, 1200, 60, &t); CHECK_EQ(nv50_edid_check(&c, &t), NV50_EDID_WHY_NOEDID);
}

/* the analog timings: DMT where it has the rate, GTF elsewhere (the
 * numbers XFree86's gtf(1) prints for the GTF spreadsheet) */
static void test_timings(void)
{
    struct nv50_disp_timing t;
    CHECK_EQ(nv50_disp_timing_std(1024, 768, 75, &t), 0);
    CHECK_EQ(t.clock, 78750); CHECK_EQ(t.htotal, 1312); CHECK_EQ(t.vtotal, 800); CHECK(!t.nhsync); CHECK(!t.nvsync);
    CHECK_EQ(nv50_timing_hz(&t), 75);
    CHECK_EQ(nv50_disp_timing_std(800, 600, 56, &t), 0);
    CHECK_EQ(t.clock, 36000); CHECK_EQ(nv50_timing_hz(&t), 56);
    CHECK_EQ(nv50_disp_timing_std(1920, 1080, 60, &t), 0);
    CHECK_EQ(t.clock, 148500); CHECK(!t.nhsync); CHECK(!t.nvsync);
    CHECK_EQ(nv50_disp_timing_gtf(1024, 768, 60, &t), 0);
    CHECK_EQ(t.clock, 64109);
    CHECK_EQ(t.hsync_start, 1080); CHECK_EQ(t.hsync_end, 1184); CHECK_EQ(t.htotal, 1344);
    CHECK_EQ(t.vsync_start, 769); CHECK_EQ(t.vsync_end, 772); CHECK_EQ(t.vtotal, 795);
    CHECK(t.nhsync); CHECK(!t.nvsync);
    CHECK_EQ(nv50_disp_timing_gtf(800, 600, 60, &t), 0);
    CHECK_EQ(t.clock, 38216); CHECK_EQ(t.hsync_start, 832); CHECK_EQ(t.hsync_end, 912); CHECK_EQ(t.htotal, 1024);
    CHECK_EQ(t.vtotal, 622);
    CHECK_EQ(nv50_disp_timing_gtf(1280, 1024, 85, &t), 0);
    CHECK_EQ(t.clock, 159358); CHECK_EQ(t.htotal, 1744); CHECK_EQ(t.vtotal, 1075);
    /* 1920x1080@75 is not in DMT: GTF */
    CHECK_EQ(nv50_disp_timing_std(1920, 1080, 75, &t), 0);
    CHECK_EQ(t.htotal, 2608); CHECK_EQ(t.vtotal, 1128); CHECK_EQ(nv50_timing_hz(&t), 75);
    CHECK_EQ(nv50_disp_timing_gtf(640, 480, 0, &t), -1);
    CHECK_EQ(nv50_disp_timing_gtf(0, 480, 60, &t), -1);
}

int main(void)
{
    fake_log_quiet(1);
    test_ms2130();
    test_ev2436w();
    test_crt();
    test_none();
    test_timings();
    if (fails) { fprintf(stderr, "test_edid: %d failure(s)\n", fails); return 1; }
    printf("test_edid: ok\n");
    return 0;
}
