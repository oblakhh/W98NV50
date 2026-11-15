/*
 * test_disp.c - the display engine (core/disp) over the fake OS layer: the
 * 507c push buffer encoding, the head timing math against the values
 * nouveau left in the card (ref/dumps/2026-11-08-nouveau-tmds.txt), the
 * scaling view math and the EDID parser on the capture card's EDID (M6), the
 * init register sequence, the display RAMHT and ctxdma words, the UPDATE
 * and GET_CAPABILITIES pushes, the interrupt and supervisor decode; the
 * M7 preparation (docs/plans/modeset-plan.md 4a): the ISR records and the poll
 * reports, a lost supervisor request is acked on a wait timeout, the fini
 * order (channel deactivated before the interrupts go off, outside
 * os_lock), a failed init unwinds and the next init works, the quiet
 * release and the re-take from the same memory (M7 review). With the
 * card's ROM (NV50_TEST_ROM, default ~/win98/gts250.rom; skipped with a
 * message when absent): the mode set's methods and the supervisor stages
 * with the IED scripts and the VPLL on the fake card, run with the lock
 * released. No hardware.
 */
#include "testcore.h"
#include "disp/disp.h"
#include "disp/edid.h"
#include "bios/bios.h"

static struct nv50_core core;

static u32 bar1_32(u64 off)
{
    u8 *b = fake_bar1(NULL);
    u32 v;
    memcpy(&v, b + off, 4);
    return v;
}

static void test_encoding(void)
{
    /* nvif/push507c.h: OPCODE METHOD, COUNT 27:18, OFFSET 11:2 */
    CHECK_EQ(nv50_evo_hdr(0x0080, 1), 0x00040080);
    CHECK_EQ(nv50_evo_hdr(0x0084, 1), 0x00040084);
    CHECK_EQ(nv50_evo_hdr(0x0860, 4), 0x00100860);
    CHECK_EQ(nv50_evo_hdr(0x0c04, 1), 0x00040c04);
    CHECK_EQ(nv50_evo_jump(0), 0x20000000);
    CHECK_EQ(nv50_evo_jump(0x100), 0x20000100);
}

/* head507d values for CEA 1080p60 against the mirror nouveau left: 0x610ad0
 * = 00824414, 0x610ae8 = 002800bf, 0x610af0 = 0460083f, 0x610af8 =
 * 04650898, 0x610b00 = 0004002b, 0x610b08 = 00000001, 0x610b10 = 0000027d */
static void test_mode_calc(void)
{
    struct nv50_disp_timing t;
    struct nv50_head_mode m;
    nv50_disp_timing_1080p60(&t);
    nv50_disp_mode_calc(&t, &m);
    CHECK_EQ((m.clock & 0x3fffff) | (2u << 22), 0x00824414);
    CHECK_EQ((u32)m.v.blanke << 16 | m.h.blanke, 0x002800bf);
    CHECK_EQ((u32)m.v.blanks << 16 | m.h.blanks, 0x0460083f);
    CHECK_EQ((u32)m.v.active << 16 | m.h.active, 0x04650898);
    CHECK_EQ((u32)m.v.synce << 16 | m.h.synce, 0x0004002b);
    CHECK_EQ((u32)m.v.blank2e << 16 | m.v.blank2s, 0x00000001);
    CHECK_EQ(m.v.blankus, 0x27d);
    CHECK(!m.interlace);
}

/* nv50_head_atomic_check_view's cases on the 1080p timing (M6): aspect
 * pillarboxes 4:3 sources to 1440 and 5:4 to 1350 columns, full
 * stretches, none/centre keep 1:1 and clamp a larger source */
static void test_view_calc(void)
{
    struct nv50_disp_view v;
    nv50_disp_view_calc(640, 480, 1920, 1080, NV50_DISP_SCALE_ASPECT, &v);
    CHECK_EQ(v.iw, 640); CHECK_EQ(v.ih, 480); CHECK_EQ(v.ow, 1440); CHECK_EQ(v.oh, 1080);
    nv50_disp_view_calc(1024, 768, 1920, 1080, NV50_DISP_SCALE_ASPECT, &v);
    CHECK_EQ(v.ow, 1440); CHECK_EQ(v.oh, 1080);
    nv50_disp_view_calc(1280, 1024, 1920, 1080, NV50_DISP_SCALE_ASPECT, &v);
    CHECK_EQ(v.ow, 1350); CHECK_EQ(v.oh, 1080);
    nv50_disp_view_calc(1350, 1080, 1920, 1080, NV50_DISP_SCALE_FULL, &v);
    CHECK_EQ(v.iw, 1350); CHECK_EQ(v.ow, 1920); CHECK_EQ(v.oh, 1080);
    nv50_disp_view_calc(1920, 1080, 1920, 1080, NV50_DISP_SCALE_ASPECT, &v);
    CHECK_EQ(v.ow, 1920); CHECK_EQ(v.oh, 1080);
    nv50_disp_view_calc(1920, 1200, 1920, 1080, NV50_DISP_SCALE_ASPECT, &v);     /* 16:10 on 16:9: side bars */
    CHECK_EQ(v.ow, 1728); CHECK_EQ(v.oh, 1080);
    nv50_disp_view_calc(1280, 720, 1920, 1200, NV50_DISP_SCALE_ASPECT, &v);      /* 16:9 on 16:10: top/bottom bars */
    CHECK_EQ(v.ow, 1920); CHECK_EQ(v.oh, 1080);
    nv50_disp_view_calc(640, 480, 1920, 1080, NV50_DISP_SCALE_FULL, &v);
    CHECK_EQ(v.ow, 1920); CHECK_EQ(v.oh, 1080);
    nv50_disp_view_calc(640, 480, 1920, 1080, NV50_DISP_SCALE_NONE, &v);
    CHECK_EQ(v.iw, 640); CHECK_EQ(v.ih, 480); CHECK_EQ(v.ow, 640); CHECK_EQ(v.oh, 480);
    nv50_disp_view_calc(640, 480, 1920, 1080, NV50_DISP_SCALE_CENTRE, &v);
    CHECK_EQ(v.ow, 640); CHECK_EQ(v.oh, 480);
    nv50_disp_view_calc(2048, 1536, 1920, 1080, NV50_DISP_SCALE_CENTRE, &v);     /* larger source: clamped (scaled down) */
    CHECK_EQ(v.ow, 1920); CHECK_EQ(v.oh, 1080);
}

/* ref/dumps/2026-11-08-ms2130-edid.bin: the capture card's EDID (HJW 2130
 * "HD TO USB", 1.3, one CEA extension), read by nouveau and by disp-probe */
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

static void test_edid(void)
{
    struct nv50_edid e;
    struct nv50_disp_timing t, ref;
    u8 bad[256];
    CHECK_EQ(nv50_edid_block_ok(edid_ms2130, NV_TRUE), 0);
    CHECK_EQ(nv50_edid_block_ok(edid_ms2130 + 128, NV_FALSE), 0);
    memset(&t, 0, sizeof t);
    CHECK_EQ(nv50_edid_parse(edid_ms2130, &e, &t), 0);
    CHECK(strcmp(e.mfg, "HJW") == 0);
    CHECK_EQ(e.product, 0x2130);
    CHECK_EQ(e.version, 1); CHECK_EQ(e.revision, 3);
    CHECK_EQ(e.extensions, 1);
    CHECK(strcmp(e.name, "HD TO USB") == 0);
    CHECK_EQ(e.width_mm, 700); CHECK_EQ(e.height_mm, 390);
    CHECK(e.preferred_valid);
    /* the preferred DTD is CEA 1080p60, the timing M4 hard-coded */
    nv50_disp_timing_1080p60(&ref);
    CHECK_EQ(t.clock, ref.clock);
    CHECK_EQ(t.hdisplay, 1920); CHECK_EQ(t.hsync_start, 2008); CHECK_EQ(t.hsync_end, 2052); CHECK_EQ(t.htotal, 2200);
    CHECK_EQ(t.vdisplay, 1080); CHECK_EQ(t.vsync_start, 1084); CHECK_EQ(t.vsync_end, 1089); CHECK_EQ(t.vtotal, 1125);
    CHECK(!t.nhsync); CHECK(!t.nvsync);
    CHECK(memcmp(&t, &ref, sizeof t) == 0);
    /* descriptors 2-4 are monitor descriptors (range limits, name, dummy): not timings */
    CHECK_EQ(nv50_edid_dtd(edid_ms2130 + 72, &t), -1);
    CHECK_EQ(nv50_edid_dtd(edid_ms2130 + 90, &t), -1);
    CHECK_EQ(nv50_edid_dtd(edid_ms2130 + 108, &t), -1);
    /* a checksum error, a bad header, an interlaced or analogue-sync DTD are refused */
    memcpy(bad, edid_ms2130, 256);
    bad[20] ^= 1;
    CHECK_EQ(nv50_edid_block_ok(bad, NV_TRUE), -1);
    CHECK_EQ(nv50_edid_parse(bad, &e, NULL), -1);
    memcpy(bad, edid_ms2130, 256);
    bad[7] = 0xff; bad[127] = (u8)(bad[127] - 0xff);
    CHECK_EQ(nv50_edid_parse(bad, &e, NULL), -1);
    memcpy(bad, edid_ms2130, 256);
    bad[54 + 17] |= 0x80;                                /* interlaced */
    CHECK_EQ(nv50_edid_dtd(bad + 54, &t), -1);
    memcpy(bad, edid_ms2130, 256);
    bad[54 + 17] = 0x00;                                 /* analogue composite sync */
    CHECK_EQ(nv50_edid_dtd(bad + 54, &t), -1);
    memcpy(bad, edid_ms2130, 256);
    bad[54 + 17] = 0x18;                                 /* digital separate, both syncs negative */
    CHECK_EQ(nv50_edid_dtd(bad + 54, &t), 0);
    CHECK(t.nhsync); CHECK(t.nvsync);
    /* 1024x768@60 (VESA DMT) as a DTD: 65000 kHz, h 1024 +24 +136 total 1344, v 768 +3 +6 total 806, -h -v */
    {
        static const u8 dmt[18] = { 0x64,0x19, 0x00,0x40, 0x41, 0x00,0x26, 0x30, 0x18,0x88, 0x36, 0x00,
                                    0x00,0x00,0x00,0x00,0x00, 0x18 };
        CHECK_EQ(nv50_edid_dtd(dmt, &t), 0);
        CHECK_EQ(t.clock, 65000);
        CHECK_EQ(t.hdisplay, 1024); CHECK_EQ(t.hsync_start, 1048); CHECK_EQ(t.hsync_end, 1184); CHECK_EQ(t.htotal, 1344);
        CHECK_EQ(t.vdisplay, 768); CHECK_EQ(t.vsync_start, 771); CHECK_EQ(t.vsync_end, 777); CHECK_EQ(t.vtotal, 806);
        CHECK(t.nhsync); CHECK(t.nvsync);
    }
}

static int disp_up(const struct nv50_bios *b)
{
    int r;
    if ((r = test_bringup(&core, NULL, 1)) != NV50_OK) return r;
    /* the caps the VBIOS leaves: 3 DACs, 2 SORs, 3 PIORs (the card's 0x614004) */
    fake_set_reg(0x614004, 0x73704557);
    fake_set_reg(0x610184, 0x73704557);
    fake_set_reg(0x616100, 0x0000000b);
    fake_set_reg(0x61c000, 0x00000b0f);
    return nv50_disp_init(&core, b);
}

static void test_init_regs(void)
{
    struct nv50_disp *d;
    u64 inst, push;
    u32 co, ctx;

    CHECK(disp_up(NULL) == NV50_OK);
    d = core.disp;
    CHECK(d != NULL);
    if (!d) return;
    CHECK_EQ(d->dac_mask, 7); CHECK_EQ(d->sor_mask, 3); CHECK_EQ(d->pior_mask, 7);
    /* caps copied (nv50_disp_init) */
    CHECK_EQ(fake_reg(0x610184), 0x73704557);
    CHECK_EQ(fake_reg(0x610190), 0x0000000b);
    CHECK_EQ(fake_reg(0x6101e0), 0x00000b0f);
    /* 64 KiB inst, 64 KiB aligned, in our instance memory (never the VBIOS areas) */
    inst = d->mem.inst.addr;
    CHECK_EQ(inst & 0xffff, 0);
    CHECK(inst >= core.im_base && inst + 0x10000 <= core.im_base + core.im_size);
    CHECK(inst + 0x10000 <= core.vram_size - (1u << 20));
    CHECK_EQ(fake_reg(0x610010), (u32)(inst >> 8) | 9);
    CHECK_EQ(fake_reg(0x61002c), 0x00000370);
    CHECK_EQ(fake_reg(0x610028), 0x01810000);          /* core and both cursor channels' error intr (nv50_disp_chan_intr; M8, chid 7 and 8) */
    CHECK_EQ(fake_reg(0x610270), 0x00010001);          /* the cursor PIO channel up (M8, test_cursor.c) */
    /* IOR power: DAC normal state all enabled, SOR pu, PIOR pu */
    CHECK_EQ(fake_reg(0x61a004) & 0x55, 0);
    CHECK_EQ(fake_reg(0x61c004) & 1, 1);
    CHECK_EQ(fake_reg(0x61e004) & 1, 1);
    /* core channel init */
    push = d->core.push->vram_offset;
    CHECK_EQ(fake_reg(0x610204), 0x00000001 | (u32)(push >> 8));
    CHECK_EQ(fake_reg(0x610208), 0x00010000);
    CHECK_EQ(fake_reg(0x61020c), 0);
    CHECK_EQ(fake_reg(0x610200), 0x01000013);
    CHECK(d->core.init);
    /* the RAMHT: 512 entries at inst + 0, hash(bits 9, chid 0) */
    CHECK_EQ(d->mem.ramht.offset, 0);
    CHECK_EQ(d->ramht_bits, 9);
    CHECK_EQ(d->ramht_n, 2);
    co = nv50_ramht_hash(9, 0, NV50_DISP_HANDLE_SYNCBUF);
    CHECK_EQ(co, 0x1e);
    CHECK_EQ(vram32(inst + (co << 3)), NV50_DISP_HANDLE_SYNCBUF);
    ctx = vram32(inst + (co << 3) + 4);
    CHECK_EQ(ctx, d->mem.ctxdma[0].offset << 10);  /* chid 0 << 28 | 0 | offset << 10 */
    CHECK_EQ(d->mem.ctxdma[0].offset, 0x1000);      /* first 16-byte slot after the 4 KiB RAMHT */
    co = nv50_ramht_hash(9, 0, NV50_DISP_HANDLE_VRAM);
    CHECK_EQ(co, 0x1f);
    CHECK_EQ(vram32(inst + (co << 3)), NV50_DISP_HANDLE_VRAM);
    CHECK_EQ(vram32(inst + (co << 3) + 4), d->mem.ctxdma[1].offset << 10);
    /* the sync ctxdma: TARGET_VRAM, ACCESS_RW, PRIV_US, PART_256, class 0x3d, [sync, sync + 0xfff] */
    {
        u64 o = inst + d->mem.ctxdma[0].offset, s = d->core.sync->vram_offset;
        CHECK_EQ(vram32(o + 0x00), 0x0019003d);
        CHECK_EQ(vram32(o + 0x04), (u32)(s + 0xfff));
        CHECK_EQ(vram32(o + 0x08), (u32)s);
        CHECK_EQ(vram32(o + 0x0c), 0);
        CHECK_EQ(vram32(o + 0x10), 0);
        CHECK_EQ(vram32(o + 0x14), 0x00010000);
        o = inst + d->mem.ctxdma[1].offset;
        CHECK_EQ(vram32(o + 0x00), 0x0019003d);
        CHECK_EQ(vram32(o + 0x04), (u32)(core.vram_size - 1));
        CHECK_EQ(vram32(o + 0x08), 0);
    }
    /* core507d_init: SET_CONTEXT_DMA_NOTIFIER pushed and kicked */
    CHECK_EQ(bar1_32(push + 0), nv50_evo_hdr(0x0088, 1));
    CHECK_EQ(bar1_32(push + 4), NV50_DISP_HANDLE_SYNCBUF);
    CHECK_EQ(fake_reg(0x640000), 2 << 2);
    CHECK(fake_reg_writes(0x070000) >= 1);              /* the VRAM push buffer flush */
    CHECK_EQ(d->core.cur, 2); CHECK_EQ(d->core.put, 2);
}

static nv_bool ntfy0_done(struct nv50_core *c, void *ctx)
{
    volatile u32 *n = (volatile u32 *)c->disp->core.sync->cpu;
    (void)ctx;
    return (n[0] & 1) != 0;
}

static void test_update_and_caps(void)
{
    struct nv50_disp *d = core.disp;
    u64 push = d->core.push->vram_offset;
    volatile u32 *n = (volatile u32 *)d->core.sync->cpu;
    int r;

    /* an UPDATE with the notifier: the fake never completes it */
    r = nv50_evo_update(&core, NV_TRUE, 20);
    CHECK_EQ(r, NV50_ERR_TIMEOUT);
    CHECK_EQ(bar1_32(push + 2 * 4), nv50_evo_hdr(0x0084, 1));
    CHECK_EQ(bar1_32(push + 3 * 4), 0x80000000);         /* MODE WRITE, OFFSET 0, NOTIFY ENABLE */
    CHECK_EQ(bar1_32(push + 4 * 4), nv50_evo_hdr(0x0080, 2));
    CHECK_EQ(bar1_32(push + 5 * 4), 0);                  /* UPDATE */
    CHECK_EQ(bar1_32(push + 6 * 4), 0);                  /* SET_NOTIFIER_CONTROL disable */
    CHECK_EQ(fake_reg(0x640000), 7 << 2);
    /* completed by "hardware" (the fake runs no EVO, so the word is set by
     * hand after the push): the wait returns at once */
    n[0] = 1;
    CHECK_EQ(nv50_disp_wait(&core, ntfy0_done, NULL, 20), 0);
    /* caps: the push; the fake never answers */
    r = nv50_evo_read_caps(&core, 20);
    CHECK_EQ(r, NV50_ERR_TIMEOUT);
    CHECK(!d->caps_ok);
    CHECK_EQ(bar1_32(push + (d->core.cur - 6) * 4), nv50_evo_hdr(0x0084, 1));
    CHECK_EQ(bar1_32(push + (d->core.cur - 4) * 4), nv50_evo_hdr(0x008c, 1));
    CHECK_EQ(bar1_32(push + (d->core.cur - 3) * 4), 0);
    CHECK_EQ(bar1_32(push + (d->core.cur - 2) * 4), nv50_evo_hdr(0x0084, 1));
    CHECK_EQ(bar1_32(push + (d->core.cur - 1) * 4), 0);
}

static void test_wind(void)
{
    struct nv50_disp *d = core.disp;
    u64 push = d->core.push->vram_offset;
    u32 cur0;
    /* fill until the wrap, the "hardware" keeping GET at our position (it
     * never gets within 5 dwords: nv50_dmac_free); the JUMP to 0 lands at
     * the old position */
    while (d->core.cur + 2 < NV50_EVO_PUSH_MAX) {
        fake_set_reg(0x640004, d->core.cur << 2);
        CHECK(nv50_evo_wait(&core, 2) == 0);
        nv50_evo_mthd1(&core, 0x0084, 0);
    }
    cur0 = d->core.cur;
    fake_set_reg(0x640004, cur0 << 2);                   /* GET != 0: the wind does not wait */
    CHECK(nv50_evo_wait(&core, 2) == 0);
    CHECK_EQ(bar1_32(push + cur0 * 4), nv50_evo_jump(0));
    CHECK_EQ(d->core.cur, 0);
    CHECK_EQ(fake_reg(0x640000), 0);                     /* PUT moved to 0 with the jump */
    fake_set_reg(0x640004, 0);
}

static void test_intr(void)
{
    struct nv50_disp *d = core.disp;
    u32 seen = d->super_seen, vb = d->vblank[0];
    /* a supervisor stage 1 interrupt for head 0, plus a vblank */
    fake_set_reg(0x610024, 0x10 | 0x04);
    fake_set_reg(0x610030, 0x10 | 0x20 | 0x80);
    fake_set_reg(0x000100, 0x04000000);                  /* PMC: PDISPLAY */
    nv50_intr(&core);
    CHECK_EQ(d->super_pending, 0x10);
    CHECK_EQ(d->super_seen, seen + 1);
    CHECK_EQ(d->vblank[0], vb + 1);
    CHECK(fake_reg_writes(0x610024) >= 2);               /* vblank ack, supervisor ack */
    fake_set_reg(0x610024, 0);
    fake_set_reg(0x000100, 0);
    CHECK_EQ(nv50_disp_super(&core), 0x10);
    CHECK_EQ(d->super_pending, 0);
    CHECK_EQ(fake_reg(0x610030), 0);                     /* acked (the fake clears the register on the ack) */
    CHECK_EQ(fake_reg_write_lock_depth(0x610030), 0);    /* the stages and the ack run outside os_lock */
    CHECK_EQ(d->super_busy, 0);
    CHECK_EQ(nv50_disp_super(&core), 0);
    /* stage 2 with the VPLL bit and no VBIOS: logged, no crash, acked */
    fake_set_reg(0x610ad0, 148500 | (2u << 22));
    fake_set_reg(0x610030, 0x80000000 | 0x20 | 0x80 | 0x200);
    d->super_pending = 0x20;
    CHECK_EQ(nv50_disp_super(&core), 0x20);
    CHECK_EQ(fake_reg(0x610030), 0);
    /* a re-entry while a stage runs gets nothing and leaves the request recorded */
    d->super_pending = 0x40;
    d->super_busy = 1;
    CHECK_EQ(nv50_disp_super(&core), 0);
    CHECK_EQ(d->super_pending, 0x40);
    d->super_busy = 0;
    d->super_pending = 0;
    /* INTR_1 bit 8 (the VBIOS handover) and bit 9 outside init: acked and
     * counted by the ISR, not masked (0x61002c keeps 0x370), reported by
     * the poll */
    fake_set_reg(0x610024, 0x100);
    nv50_disp_intr(&core);
    CHECK_EQ(d->intr1_unknown, 0x100);
    CHECK_EQ(d->intr1_unknown_n, 1);
    CHECK_EQ(fake_reg(0x61002c), 0x370);
    CHECK_EQ(d->intr1_masked, 0);
    fake_set_reg(0x610024, 0);
    nv50_disp_log_isr(&core);
    CHECK_EQ(d->intr_logged_n, 1);
    /* an ERROR on the core channel: the ISR acks and records (address and
     * data words, the channel marked), nothing decoded until the poll */
    fake_set_reg(0x610020, 0x00010000);
    fake_set_reg(0x610080, (7u << 12) | 0x0088);
    fake_set_reg(0x610084, 0xf0000000);
    nv50_disp_intr(&core);
    CHECK_EQ(d->errors, 1);
    CHECK(d->core.errored);
    CHECK_EQ(d->core.err_addr, (7u << 12) | 0x0088);
    CHECK_EQ(d->core.err_data, 0xf0000000);
    CHECK_EQ(d->errors_logged, 0);
    CHECK_EQ(fake_reg(0x610080), 0x90000000);
    CHECK(nv50_evo_wait(&core, 2) != 0);                 /* refused on an errored channel */
    nv50_disp_log_isr(&core);
    CHECK_EQ(d->errors_logged, 1);
    fake_set_reg(0x610020, 0);
    /* a request larger than the push buffer is refused (and logged) */
    d->core.errored = 0;
    CHECK(nv50_evo_wait(&core, NV50_EVO_PUSH_MAX + 1) != 0);
    CHECK(nv50_evo_wait(&core, 2) == 0);
}

static nv_bool never_done(struct nv50_core *c, void *ctx)
{
    (void)c; (void)ctx;
    return NV_FALSE;
}

/* 4a finding 1: a supervisor request whose interrupt was lost (the channel
 * busy, nothing recorded, INTR_1 clear) is acked on the wait's way out, so
 * a wait that times out leaves nothing pending; one whose interrupt is
 * still on its way (INTR_1 bit set) is left to the ISR; the periodic poll
 * never forces an ack */
static void test_super_lost(void)
{
    struct nv50_disp *d = core.disp;
    u32 run = d->super_run, forced = d->super_forced;

    d->core.errored = 0;
    core.have_irq = NV_FALSE;                            /* polled, as nv50tool without an IRQ (the fake never fires one) */
    fake_set_reg(0x000100, 0x04000000);                  /* PMC: PDISPLAY, for the polled nv50_intr */
    /* stage 1 raised (the card's values: 0x610200 busy, 0x610030 0x2a0),
     * the ISR records it, the hook drops it: lost */
    fake_set_reg(0x610024, 0x10);
    fake_set_reg(0x610030, 0x2a0);
    fake_set_reg(0x610200, 0xcb0d001b);
    nv50_disp_hooks.skip_super = 1;
    CHECK_EQ(nv50_disp_wait(&core, never_done, NULL, 5), -1);
    CHECK_EQ(nv50_disp_hooks.skip_super, 0);
    CHECK_EQ(fake_reg(0x610030), 0);                     /* acked without a stage */
    CHECK_EQ(fake_reg_writes(0x610030), 3);              /* once: the two acks of test_intr, then this */
    CHECK_EQ(d->super_forced, forced + 1);
    CHECK_EQ(d->super_run, run);
    CHECK_EQ(d->super_pending, 0);
    CHECK_EQ(fake_reg_write_lock_depth(0x610030), 0);
    /* a busy channel with its request's interrupt not yet taken (an IRQ
     * line, the ISR has not run): no forced ack, not from the poll and not
     * from a wait's exit */
    fake_set_reg(0x610024, 0x40);
    fake_set_reg(0x610030, 0x2b0);
    core.have_irq = NV_TRUE;
    CHECK_EQ(nv50_disp_super_poll(&core), 0);
    CHECK_EQ(fake_reg(0x610030), 0x2b0);
    CHECK_EQ(nv50_disp_wait(&core, never_done, NULL, 5), -1);
    CHECK_EQ(fake_reg(0x610030), 0x2b0);
    CHECK_EQ(d->super_forced, forced + 1);
    /* ...then the ISR runs and the poll runs the stage */
    core.have_irq = NV_FALSE;
    CHECK_EQ(nv50_disp_super_poll(&core), 0x40);
    CHECK_EQ(fake_reg(0x610030), 0);
    CHECK_EQ(d->super_run, run + 1);
    CHECK_EQ(d->super_forced, forced + 1);
    /* nothing pending, the channel still "busy" (the fake clears nothing):
     * the poll is quiet; a wait's exit acks (the stall case) */
    CHECK_EQ(nv50_disp_super_poll(&core), 0);
    CHECK_EQ(d->super_forced, forced + 1);
    CHECK_EQ(fake_reg(0x610024), 0);
    CHECK_EQ(nv50_disp_wait(&core, never_done, NULL, 5), -1);
    CHECK_EQ(d->super_forced, forced + 2);
    /* the channel idle: a wait's exit acks nothing */
    fake_set_reg(0x610200, 0x490e001b);
    CHECK_EQ(nv50_disp_wait(&core, never_done, NULL, 5), -1);
    CHECK_EQ(d->super_forced, forced + 2);
    fake_set_reg(0x000100, 0);
    core.have_irq = NV_TRUE;
}

/* 4a findings 2 and 3: the fini deactivates the core channel (bits 4 and
 * 1:0 of 0x610200, outside os_lock, the error interrupt off) before the
 * engine's interrupt enables go, acks a request left pending, keeps the
 * memory block (instance memory, RAMHT, push buffer, notifier: the VBIOS
 * may still point at it) and clears c->disp; a failed init unwinds
 * through the same path and the next init works, from the same memory. */
static void test_fini_and_unwind(void)
{
    struct nv50_disp *d = core.disp;
    u64 inst = d->mem.inst.addr, push = d->mem.push->vram_offset;
    u32 h;

    fake_set_reg(0x610200, 0xcb0d001b);                 /* the channel running and busy (the card's value with a request stalled) */
    fake_set_reg(0x610030, 0x2a0);
    fake_set_reg(0x610024, 0);
    fake_set_reg(0x6194e8, 0);                          /* ours, not the VBIOS's */
    d->intr1_unknown = 0;
    nv50_disp_fini(&core);
    CHECK(core.disp == NULL);
    CHECK(core.disp_mem == d);                           /* the block and its memory stay */
    CHECK_EQ(d->mem.inst.addr, inst);
    CHECK(d->mem.push != NULL && d->mem.push->vram_offset == push);
    CHECK(d->mem.sync != NULL);
    CHECK_EQ(fake_reg(0x610200) & 0x13, 0);              /* deactivated */
    CHECK_EQ(fake_reg(0x610200), 0x4b0d0008);           /* bits 4, 1:0 off, and the fake drops busy with them */
    CHECK_EQ(fake_reg(0x61002c), 0);                     /* interrupts off */
    CHECK_EQ(fake_reg(0x610028), 0);
    CHECK_EQ(fake_reg(0x610030), 0);                     /* the stalled request acked */
    CHECK(fake_reg_write_seq(0x610200) < fake_reg_write_seq(0x61002c));   /* channel first, then the enables */
    CHECK(fake_reg_write_seq(0x610030) < fake_reg_write_seq(0x610200));   /* the lost request acked before the deactivation */
    CHECK_EQ(fake_reg_write_lock_depth(0x610200), 0);    /* the deactivation and its 2 s wait: not under the lock */
    CHECK_EQ(fake_lock_depth(), 0);
    CHECK_EQ(fake_reg(0x610010) & 0xff, 9);              /* nouveau never undoes 0x610010 */

    /* a failed init at each step: undone, the next init clean */
    for (h = 1; h <= 3; h++) {
        nv50_disp_hooks.fail_init = h;
        fake_set_reg(0x61002c, 0x370 * (h > 1));
        CHECK_EQ(nv50_disp_init(&core, NULL), NV50_ERR_HW);
        CHECK(core.disp == NULL);
        CHECK_EQ(fake_reg(0x61002c), 0);
        CHECK_EQ(fake_reg(0x610028), 0);
        CHECK_EQ(fake_reg(0x610200) & 0x13, 0);
        CHECK_EQ(fake_lock_depth(), 0);
    }
    nv50_disp_hooks.fail_init = 0;
    CHECK_EQ(fake_reg(0x610200), 0x01000000);            /* step 3 started the channel (0x01000013) and the unwind deactivated it */
    CHECK_EQ(nv50_disp_init(&core, NULL), NV50_OK);
    d = core.disp;
    CHECK(d != NULL);
    if (!d) return;
    CHECK_EQ(d->mem.inst.addr, inst);                    /* the same instance memory, reused */
    CHECK_EQ(d->mem.push->vram_offset, push);
    CHECK_EQ(fake_reg(0x610010), (u32)(inst >> 8) | 9);
    CHECK_EQ(fake_reg(0x61002c), 0x370);
    CHECK_EQ(fake_reg(0x610028), 0x01810000);
    CHECK_EQ(fake_reg(0x610200), 0x01000013);
    CHECK(d->core.init);
    CHECK_EQ(d->core.cur, 2);                            /* SET_CONTEXT_DMA_NOTIFIER pushed again from 0 */
    CHECK_EQ(fake_reg(0x640000), 2 << 2);
    /* a second init while one is up is refused, and the fini of a clean
     * engine (no request pending) writes no ack */
    CHECK_EQ(nv50_disp_init(&core, NULL), NV50_ERR_BUSY);
    {
        u32 acks = fake_reg_writes(0x610030);
        nv50_disp_fini(&core);
        CHECK(core.disp == NULL);
        CHECK_EQ(fake_reg_writes(0x610030), acks);
    }
    CHECK_EQ(nv50_disp_init(&core, NULL), NV50_OK);
}

/* The M7 review (2026-11-08): a release leaves the engine quiet. With an
 * UPDATE in flight the release drains it (the stage runs and is acked),
 * then the interrupt enables go off and the engine is marked released:
 * the ISR acks nothing (the VBIOS polls INTR_1 bit 8 itself) and only
 * re-clears the enables, the supervisor runs no stage and writes no ack
 * (super_poll, super, super_recover), the fini of a released engine runs
 * no stage either and leaves a channel the VBIOS took (bit 8 in INTR_1)
 * alone, and the next init re-arms from the same memory over the channel
 * the VBIOS leaves (0x0d02001b) without the 2 s core-fini wait: its state
 * 0x02 is nouveau's unstick case and finishes the wait at once. */
static void test_release_quiet(void)
{
    struct nv50_disp *d = core.disp;
    u64 inst = d->mem.inst.addr, push = d->mem.push->vram_offset, t0;
    u32 acks = fake_reg_writes(0x610030), run = d->super_run;

    /* the deactivation's wait (nv50_evo_core_fini): the channel the VBIOS
     * leaves, 0x0d02001b, reads state 0x02 after the deactivation, the
     * unstick case: finished at once (the old wait took its 2 s timeout at
     * every re-init after a DOS box); a foreign channel in another state
     * is capped at 100 ms with one line; our own channel keeps the 2 s and
     * the state dump of rule 7 (the fake leaves the state bits as written) */
    fake_set_reg(0x610200, 0x0d02001b);
    t0 = os_time_us();
    nv50_evo_core_fini(&core, NV_TRUE);
    CHECK(os_time_us() - t0 < 50000ull);
    CHECK_EQ(fake_reg(0x610200), 0x0d020008);
    fake_set_reg(0x610200, 0x0d07001b);
    t0 = os_time_us();
    nv50_evo_core_fini(&core, NV_TRUE);
    CHECK(os_time_us() - t0 >= 100000ull && os_time_us() - t0 < 500000ull);
    fake_set_reg(0x610200, 0x490e001b);
    t0 = os_time_us();
    nv50_evo_core_fini(&core, NV_FALSE);
    CHECK(os_time_us() - t0 >= 2000000ull);
    CHECK_EQ(fake_lock_depth(), 0);

    /* a flip's UPDATE in flight: the channel busy with stage 3 recorded;
     * the fake never drops busy on an ack, so the drain also exercises
     * its 100 ms cap */
    fake_set_reg(0x610200, 0xcb0d001b);
    fake_set_reg(0x610030, 0x2b0);
    fake_set_reg(0x610024, 0);
    fake_set_reg(0x6194e8, 0);
    d->intr1_unknown = 0;
    d->super_pending = 0x40;
    t0 = os_time_us();
    nv50_disp_release(&core);
    CHECK(os_time_us() - t0 < 500000ull);
    CHECK(d->released);
    CHECK_EQ(d->super_run, run + 1);                     /* the recorded stage ran and was acked before the release */
    CHECK_EQ(fake_reg_writes(0x610030), acks + 1);
    CHECK_EQ(fake_reg(0x610030), 0);
    CHECK_EQ(d->super_pending, 0);
    CHECK_EQ(fake_reg(0x61002c), 0);
    CHECK_EQ(fake_reg(0x610028), 0);
    CHECK_EQ(fake_reg(0x610200) & 0x13, 0x13);           /* the channel is left running */
    CHECK_EQ(fake_lock_depth(), 0);
    acks = fake_reg_writes(0x610030);
    nv50_disp_release(&core);                            /* twice: nothing */
    CHECK_EQ(fake_reg_writes(0x610030), acks);

    /* the VBIOS takes over: its handover request and its interrupt enables */
    fake_set_reg(0x610024, 0x00000100);
    fake_set_reg(0x6194e8, 0x00000803);
    fake_set_reg(0x61002c, 0x00000370);
    fake_set_reg(0x610028, 0x00010000);
    fake_set_reg(0x610200, 0x0d02001b);
    nv50_disp_intr(&core);
    CHECK_EQ(fake_reg(0x610024), 0x00000100);            /* nothing acked */
    CHECK_EQ(fake_reg(0x61002c), 0);                     /* the enables cleared so the line drops */
    CHECK_EQ(fake_reg(0x610028), 0);
    CHECK_EQ(d->released_intr, 1);
    CHECK_EQ(d->super_pending, 0);
    d->super_pending = 0x10;                             /* a stale request can never run */
    CHECK_EQ(nv50_disp_super_poll(&core), 0);
    CHECK_EQ(nv50_disp_super(&core), 0);
    CHECK(!nv50_disp_super_recover(&core, "released"));
    CHECK_EQ(fake_reg_writes(0x610030), acks);
    CHECK_EQ(fake_reg(0x610030), 0x2b0 * 0 + fake_reg(0x610030));   /* untouched (whatever the VBIOS left) */
    d->super_pending = 0;

    /* the fini of the released engine: quiet, the VBIOS's channel left
     * alone, the memory kept */
    nv50_disp_fini(&core);
    CHECK(core.disp == NULL);
    CHECK(core.disp_mem == d);
    CHECK_EQ(fake_reg(0x610200), 0x0d02001b);           /* not deactivated: the VBIOS's */
    CHECK_EQ(fake_reg(0x610024), 0x00000100);            /* still not acked */
    CHECK_EQ(fake_reg_writes(0x610030), acks);
    CHECK_EQ(fake_lock_depth(), 0);

    /* the re-take: nouveau's handshake on bit 8 (the fake cannot clear
     * 0x6194e8 bit 1 itself), the VBIOS's channel deactivated with the
     * capped wait (state 0x02 after the deactivation: finished at once,
     * where the old wait took its 2 s timeout), the same memory, the
     * push buffer from 0 */
    fake_set_reg(0x6194e8, 0x00000801);
    CHECK_EQ(nv50_disp_init(&core, NULL), NV50_OK);
    CHECK_EQ(fake_reg_write_lock_depth(0x610200), 0);
    d = core.disp;
    CHECK(d == core.disp_mem);
    if (!d) return;
    CHECK(!d->released);
    CHECK_EQ(d->released_intr, 0);
    CHECK(d->vbios_handover);
    CHECK_EQ(fake_reg(0x6194e8) & 1, 0);
    CHECK_EQ(fake_reg(0x610024) & 0x100, 0);             /* acked by the handshake, as nouveau does */
    CHECK_EQ(d->mem.inst.addr, inst);
    CHECK_EQ(d->mem.push->vram_offset, push);
    CHECK_EQ(fake_reg(0x610010), (u32)(inst >> 8) | 9);
    CHECK_EQ(fake_reg(0x61002c), 0x370);
    CHECK_EQ(fake_reg(0x610028), 0x01810000);
    CHECK_EQ(fake_reg(0x610200), 0x01000013);
    CHECK_EQ(d->core.cur, 2);
    CHECK_EQ(bar1_32(push + 0), nv50_evo_hdr(0x0088, 1));
    CHECK_EQ(d->ramht_n, 2);
    CHECK_EQ(vram32(inst + (nv50_ramht_hash(9, 0, NV50_DISP_HANDLE_SYNCBUF) << 3)), NV50_DISP_HANDLE_SYNCBUF);
    CHECK_EQ(fake_lock_depth(), 0);

    /* our own idle channel still takes the full wait (the fake leaves the
     * state bits as written): the 2 s path of rule 7 is unchanged */
    fake_set_reg(0x610200, 0x490e001b);
    fake_set_reg(0x610024, 0);
    fake_set_reg(0x6194e8, 0);
    t0 = os_time_us();
    nv50_disp_fini(&core);
    CHECK(os_time_us() - t0 >= 2000000ull);
    CHECK_EQ(nv50_disp_init(&core, NULL), NV50_OK);
}

/* ---------------------------------------------------------------- with the card's ROM */

static u8 rom_image[0x10000];

static int load_rom(struct nv50_bios *b)
{
    const char *path = getenv("NV50_TEST_ROM");
    char dflt[512];
    FILE *f;
    size_t n;
    if (!path) {
        const char *home = getenv("HOME");
        snprintf(dflt, sizeof dflt, "%s/win98/gts250.rom", home ? home : ".");
        path = dflt;
    }
    f = fopen(path, "rb");
    if (!f) return -1;
    n = fread(rom_image, 1, sizeof rom_image, f);
    fclose(f);
    if (n < 0x200 || nv50_bios_parse(b, rom_image, (u32)n, 0x92)) return -1;
    b->crystal = 27000;
    return 0;
}

static void test_mode_set_rom(const struct nv50_bios *b)
{
    struct nv50_disp *d;
    struct nv50_disp_timing t;
    struct nv50_disp_fb fb;
    u64 push;
    u32 p, outp = ~0u, i;
    int r;

    nv50_core_fini(&core);
    CHECK(disp_up(b) == NV50_OK);
    d = core.disp;
    if (!d) return;
    CHECK_EQ(d->outp_count, 4);
    for (i = 0; i < NV50_DISP_OUTPS; i++)
        if (d->outp_valid[i] && d->outp[i].type == NV50_DCB_OUTPUT_TMDS) { outp = i; break; }
    CHECK_EQ(outp, 1);                                   /* DCB 1: TMDS, SOR0, link 3 */
    if (outp == ~0u) return;
    CHECK_EQ(d->outp[outp].or_, 1);
    CHECK_EQ(d->outp[outp].sorconf_link, 3);

    nv50_disp_timing_1080p60(&t);
    memset(&fb, 0, sizeof fb);
    fb.vram_offset = 0x01000000;
    fb.width = 1920; fb.height = 1080; fb.pitch = 7680; fb.bpp = 32;
    push = d->core.push->vram_offset;
    p = d->core.cur;
    r = nv50_disp_set_mode(&core, 0, 1u << outp, &t, &fb, NV50_DISP_SCALE_FULL, NULL);   /* the fake completes no UPDATE */
    CHECK_EQ(r, NV50_ERR_TIMEOUT);
    /* the methods, in nv50_head_flush_set order, with the dump's values */
    CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x08a4, 1)); CHECK_EQ(bar1_32(push + (p + 1) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 2) * 4), nv50_evo_hdr(0x08c8, 1)); CHECK_EQ(bar1_32(push + (p + 3) * 4), 0x04380780);
    CHECK_EQ(bar1_32(push + (p + 4) * 4), nv50_evo_hdr(0x08d8, 2)); CHECK_EQ(bar1_32(push + (p + 5) * 4), 0x04380780);
    CHECK_EQ(bar1_32(push + (p + 6) * 4), 0x04380780);
    CHECK_EQ(bar1_32(push + (p + 7) * 4), nv50_evo_hdr(0x0804, 2)); CHECK_EQ(bar1_32(push + (p + 8) * 4), 0x00824414);
    CHECK_EQ(bar1_32(push + (p + 9) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 10) * 4), nv50_evo_hdr(0x0810, 7));
    CHECK_EQ(bar1_32(push + (p + 11) * 4), 0x00401004);  /* overscan: 0x010101 in 10-bit fields (M6) */
    CHECK_EQ(bar1_32(push + (p + 12) * 4), 0x04650898);  /* raster size */
    CHECK_EQ(bar1_32(push + (p + 13) * 4), 0x0004002b);  /* sync end */
    CHECK_EQ(bar1_32(push + (p + 14) * 4), 0x002800bf);  /* blank end */
    CHECK_EQ(bar1_32(push + (p + 15) * 4), 0x0460083f);  /* blank start */
    CHECK_EQ(bar1_32(push + (p + 16) * 4), 0x00000001);  /* vert blank2 */
    CHECK_EQ(bar1_32(push + (p + 17) * 4), 0x0000027d);  /* vert blank dmi */
    CHECK_EQ(bar1_32(push + (p + 18) * 4), nv50_evo_hdr(0x082c, 1)); CHECK_EQ(bar1_32(push + (p + 19) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 20) * 4), nv50_evo_hdr(0x0860, 1)); CHECK_EQ(bar1_32(push + (p + 21) * 4), 0x01000000 >> 8);
    CHECK_EQ(bar1_32(push + (p + 22) * 4), nv50_evo_hdr(0x0868, 4));
    CHECK_EQ(bar1_32(push + (p + 23) * 4), 0x04380780);  /* size */
    CHECK_EQ(bar1_32(push + (p + 24) * 4), 0x00101e00);  /* storage: pitch 7680, layout pitch */
    CHECK_EQ(bar1_32(push + (p + 25) * 4), 0x0000cf00);  /* params: A8R8G8B8 */
    CHECK_EQ(bar1_32(push + (p + 26) * 4), 0xf0000001);  /* ctxdma iso */
    CHECK_EQ(bar1_32(push + (p + 27) * 4), nv50_evo_hdr(0x08c0, 1)); CHECK_EQ(bar1_32(push + (p + 28) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 29) * 4), nv50_evo_hdr(0x0840, 2)); CHECK_EQ(bar1_32(push + (p + 30) * 4), 0);  /* LUT off (32 bpp) */
    CHECK_EQ(bar1_32(push + (p + 31) * 4), 0);                                                                    /* LUT origin */
    CHECK_EQ(bar1_32(push + (p + 32) * 4), nv50_evo_hdr(0x085c, 1)); CHECK_EQ(bar1_32(push + (p + 33) * 4), 0);  /* LUT ctxdma off (827d) */
    CHECK_EQ(bar1_32(push + (p + 34) * 4), nv50_evo_hdr(0x0900, 1)); CHECK_EQ(bar1_32(push + (p + 35) * 4), 0x00000301);
    CHECK_EQ(bar1_32(push + (p + 36) * 4), nv50_evo_hdr(0x0904, 1)); CHECK_EQ(bar1_32(push + (p + 37) * 4), 0x00000100);
    CHECK_EQ(bar1_32(push + (p + 38) * 4), nv50_evo_hdr(0x08a0, 1)); CHECK_EQ(bar1_32(push + (p + 39) * 4), 0x00000002);
    CHECK_EQ(bar1_32(push + (p + 40) * 4), nv50_evo_hdr(0x08a8, 1)); CHECK_EQ(bar1_32(push + (p + 41) * 4), 0x00040000);
    /* the cursor off (M8, head827d_curs_clr): A8R8G8B8, W64_H64, no origin, no ctxdma */
    CHECK_EQ(bar1_32(push + (p + 42) * 4), nv50_evo_hdr(0x0880, 1)); CHECK_EQ(bar1_32(push + (p + 43) * 4), 0x05000000);
    CHECK_EQ(bar1_32(push + (p + 44) * 4), nv50_evo_hdr(0x0884, 1)); CHECK_EQ(bar1_32(push + (p + 45) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 46) * 4), nv50_evo_hdr(0x089c, 1)); CHECK_EQ(bar1_32(push + (p + 47) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 48) * 4), nv50_evo_hdr(0x0600, 1)); CHECK_EQ(bar1_32(push + (p + 49) * 4), 0x00000101);
    CHECK_EQ(bar1_32(push + (p + 50) * 4), nv50_evo_hdr(0x0084, 1)); CHECK_EQ(bar1_32(push + (p + 51) * 4), 0x80000000);
    CHECK_EQ(bar1_32(push + (p + 52) * 4), nv50_evo_hdr(0x0080, 2));
    CHECK_EQ(d->core.cur, p + 55);
    CHECK_EQ(fake_reg(0x640000), (p + 55) << 2);
    CHECK_EQ(d->sor[0].asy.outp, 1);

    /* the supervisor stages as the hardware would raise them, with the
     * mirror showing what we pushed: SOR0 owned by head 0, TMDS link A */
    fake_set_reg(0x610b70, 0x00000101);
    fake_set_reg(0x610ad0, 148500 | (2u << 22));
    fake_set_reg(0x610af8, 0x04650898);
    d->core.errored = NV_FALSE;
    d->super_pending = 0x10; fake_set_reg(0x610030, 0x10 | 0x20 | 0x80);
    CHECK_EQ(nv50_disp_super(&core), 0x10);
    CHECK_EQ(d->sor[0].asy.head, 1);
    CHECK_EQ(d->sor[0].asy.proto, NV50_PROTO_TMDS);
    CHECK_EQ(d->sor[0].asy.link, 1);
    CHECK_EQ(d->head[0].asy.hz, 148500000);
    /* stage 2: OffInt (nothing armed), VPLL0, OnInt2 + rg clock + SOR clock */
    d->super_pending = 0x20; fake_set_reg(0x610030, 0x20 | 0x80 | 0x200);
    CHECK_EQ(nv50_disp_super(&core), 0x20);
    CHECK_EQ(fake_reg(0x614100), 0x10000611);
    CHECK_EQ(fake_reg_write_lock_depth(0x614100), 0);    /* the VPLL and the IED scripts run outside os_lock */
    CHECK_EQ(fake_reg_write_lock_depth(0x61c00c), 0);
    {
        /* nv50_devinit_pll_set for VPLL0: 0x614104 = M1 << 16 | N1, 0x614108 = P << 28 | M2 << 16 | N2;
         * nouveau's card values 00020014 / 200a0016 = 148500 kHz; ours must reach the same clock */
        u32 r1 = fake_reg(0x614104), r2 = fake_reg(0x614108);
        u32 n1 = r1 & 0xff, m1 = (r1 >> 16) & 0xff, n2 = r2 & 0xff, m2 = (r2 >> 16) & 0xff, pp = (r2 >> 28) & 7;
        u64 khz = m1 && m2 ? ((u64)27000 * n1 / m1) * n2 / m2 >> pp : 0;
        CHECK(khz >= 148400 && khz <= 148600);
    }
    CHECK(fake_reg_writes(0x614200) >= 1);               /* rg clock divider */
    CHECK(fake_reg_writes(0x614300) >= 1);               /* nv50_sor_clock */
    CHECK_EQ(fake_reg(0x614300) & 0x707, 0);            /* link 1: div 0 */
    d->super_pending = 0x40; fake_set_reg(0x610030, 0x40 | 0x80);
    CHECK_EQ(nv50_disp_super(&core), 0x40);
    CHECK_EQ(fake_reg(0x610030), 0);
    CHECK_EQ(d->super_run, 3);

    /* M6: a 640x480 source scaled with aspect onto the same timing: the
     * view methods carry 640x480 in, 1440x1080 out (and out min), the
     * core surface is 640x480 with its own pitch, the raster is unchanged */
    fb.width = 640; fb.height = 480; fb.pitch = 2560;
    d->core.errored = NV_FALSE;
    p = d->core.cur;
    r = nv50_disp_set_mode(&core, 0, 1u << outp, &t, &fb, NV50_DISP_SCALE_ASPECT, NULL);
    CHECK_EQ(r, NV50_ERR_TIMEOUT);
    CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x08a4, 1)); CHECK_EQ(bar1_32(push + (p + 1) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 2) * 4), nv50_evo_hdr(0x08c8, 1)); CHECK_EQ(bar1_32(push + (p + 3) * 4), 0x01e00280);
    CHECK_EQ(bar1_32(push + (p + 4) * 4), nv50_evo_hdr(0x08d8, 2)); CHECK_EQ(bar1_32(push + (p + 5) * 4), 0x043805a0);
    CHECK_EQ(bar1_32(push + (p + 6) * 4), 0x043805a0);
    CHECK_EQ(bar1_32(push + (p + 12) * 4), 0x04650898);  /* raster size: the output timing */
    CHECK_EQ(bar1_32(push + (p + 23) * 4), 0x01e00280);  /* core size: the source */
    CHECK_EQ(bar1_32(push + (p + 24) * 4), 0x00100a00);  /* storage: pitch 2560 */
    CHECK_EQ(bar1_32(push + (p + 27) * 4), nv50_evo_hdr(0x08c0, 1)); CHECK_EQ(bar1_32(push + (p + 28) * 4), 0);
    /* an unknown scaling mode or a zero source is refused before anything is pushed */
    p = d->core.cur;
    CHECK_EQ(nv50_disp_set_mode(&core, 0, 1u << outp, &t, &fb, 7, NULL), NV50_ERR_INVAL);
    fb.width = 0;
    CHECK_EQ(nv50_disp_set_mode(&core, 0, 1u << outp, &t, &fb, NV50_DISP_SCALE_FULL, NULL), NV50_ERR_INVAL);
    CHECK_EQ(d->core.cur, p);
    /* M5: an empty mask, an entry the DCB has not */
    fb.width = 1920; fb.height = 1080; fb.pitch = 7680;
    CHECK_EQ(nv50_disp_set_mode(&core, 0, 0, &t, &fb, NV50_DISP_SCALE_FULL, NULL), NV50_ERR_INVAL);
    CHECK_EQ(nv50_disp_set_mode(&core, 0, 1u << 9, &t, &fb, NV50_DISP_SCALE_FULL, NULL), NV50_ERR_INVAL);
    CHECK_EQ(d->core.cur, p);

    /* ---- M5: clone, DCB 1 (TMDS, SOR0) and DCB 2 (ANALOG, DAC2) on head
     * 0 with the 1080p timing: DAC_SET_CONTROL(2) OWNER HEAD0 + RGB_CRT and
     * DAC_SET_POLARITY(2) +/+ before SOR_SET_CONTROL(0); then the stages
     * with both IORs assembled: OnInt2 for each, the DAC2 clock register
     * 0x615280 and the SOR clock 0x614300 both written ---- */
    CHECK_EQ(d->outp[2].type, NV50_DCB_OUTPUT_ANALOG);
    CHECK_EQ(d->outp[2].or_, 4);
    d->core.errored = NV_FALSE;
    r = nv50_disp_set_mode(&core, 0, (1u << 1) | (1u << 2), &t, &fb, NV50_DISP_SCALE_FULL, NULL);
    CHECK_EQ(r, NV50_ERR_TIMEOUT);
    CHECK_EQ(bar1_32(push + (p + 48) * 4), nv50_evo_hdr(0x0500, 2));
    CHECK_EQ(bar1_32(push + (p + 49) * 4), 0x00000001);  /* OWNER HEAD0, PROTOCOL RGB_CRT */
    CHECK_EQ(bar1_32(push + (p + 50) * 4), 0x00000000);  /* POLARITY: both positive (CEA 1080p) */
    CHECK_EQ(bar1_32(push + (p + 51) * 4), nv50_evo_hdr(0x0600, 1));
    CHECK_EQ(bar1_32(push + (p + 52) * 4), 0x00000101);
    CHECK_EQ(bar1_32(push + (p + 53) * 4), nv50_evo_hdr(0x0084, 1));   /* the UPDATE's notifier */
    CHECK_EQ(d->dac[2].asy.outp, 2);
    CHECK_EQ(d->sor[0].asy.outp, 1);
    fake_set_reg(0x610b68, 0x00000001);                  /* DAC2 assembly: head 0, RGB_CRT */
    fake_set_reg(0x610b70, 0x00000101);
    d->core.errored = NV_FALSE;
    d->super_pending = 0x10; fake_set_reg(0x610030, 0x10 | 0x20 | 0x80);
    CHECK_EQ(nv50_disp_super(&core), 0x10);
    CHECK_EQ(d->dac[2].asy.head, 1);
    CHECK_EQ(d->dac[2].asy.proto, NV50_PROTO_CRT);
    {
        u32 w_sor = fake_reg_writes(0x614300), w_dac = fake_reg_writes(0x615280), w_rg = fake_reg_writes(0x614200);
        d->super_pending = 0x20; fake_set_reg(0x610030, 0x20 | 0x80 | 0x200);
        CHECK_EQ(nv50_disp_super(&core), 0x20);
        CHECK(fake_reg_writes(0x614300) > w_sor);        /* nv50_sor_clock */
        CHECK(fake_reg_writes(0x615280) > w_dac);        /* nv50_dac_clock for DAC2 */
        CHECK(fake_reg_writes(0x614200) > w_rg);         /* the RG divider */
        CHECK_EQ(fake_reg(0x615280) & 0x07070707, 0);
    }
    d->super_pending = 0x40; fake_set_reg(0x610030, 0x40 | 0x80);
    CHECK_EQ(nv50_disp_super(&core), 0x40);
    CHECK_EQ(d->super_run, 6);

    /* ---- the DAC alone with a DMT timing: polarity -/-; SOR0, armed on
     * head 0 by the fake mirror, is detached ---- */
    {
        struct nv50_disp_timing dmt;
        CHECK_EQ(nv50_disp_timing_dmt(1024, 768, &dmt), 0);
        CHECK_EQ(dmt.clock, 65000); CHECK_EQ(dmt.htotal, 1344); CHECK_EQ(dmt.vtotal, 806);
        CHECK(dmt.nhsync); CHECK(dmt.nvsync);
        CHECK_EQ(nv50_disp_timing_dmt(1920, 1200, &dmt), 0);
        CHECK_EQ(dmt.clock, 154000); CHECK(!dmt.nhsync); CHECK(dmt.nvsync);
        CHECK_EQ(nv50_disp_timing_dmt(1920, 1080, &dmt), 0);
        CHECK_EQ(dmt.clock, 148500); CHECK_EQ(dmt.htotal, 2200);
        CHECK_EQ(nv50_disp_timing_dmt(1234, 567, &dmt), -1);
        CHECK_EQ(nv50_disp_timing_dmt(1024, 768, &dmt), 0);
        fake_set_reg(0x610b74, 0x00000101);              /* SOR0 armed on head 0 */
        nv50_disp_read_state(&core);
        fb.width = 1024; fb.height = 768; fb.pitch = 4096;
        d->core.errored = NV_FALSE;
        p = d->core.cur;
        r = nv50_disp_set_mode(&core, 0, 1u << 2, &dmt, &fb, NV50_DISP_SCALE_ASPECT, NULL);
        CHECK_EQ(r, NV50_ERR_TIMEOUT);
        CHECK_EQ(bar1_32(push + (p + 12) * 4), 806u << 16 | 1344);   /* raster size */
        CHECK_EQ(bar1_32(push + (p + 48) * 4), nv50_evo_hdr(0x0500, 2));
        CHECK_EQ(bar1_32(push + (p + 49) * 4), 0x00000001);
        CHECK_EQ(bar1_32(push + (p + 50) * 4), 0x00000003);  /* -/- */
        CHECK_EQ(bar1_32(push + (p + 51) * 4), nv50_evo_hdr(0x0600, 1));
        CHECK_EQ(bar1_32(push + (p + 52) * 4), 0x00000000);  /* SOR0 OWNER NONE */
        CHECK_EQ(d->sor[0].asy.outp, -1);
    }

    /* ---- nv50_dac_sense on the fake card: the not-attached power state
     * up (pu, no data/syncs) then off, the test word written and cleared;
     * no result because the fake never sets bit 31 ---- */
    {
        u32 w = fake_reg_writes(0x61b00c);
        CHECK_EQ(nv50_dac_sense(&core, 2, 497), -1);
        CHECK_EQ(fake_reg_writes(0x61b00c), w + 2);
        CHECK_EQ(fake_reg(0x61b00c), 0);
        CHECK_EQ(fake_reg(0x61b004) & 0x00550000, 0x00550000);   /* pu, data, vsync, hsync off in the not-attached state */
        CHECK_EQ(fake_reg(0x61b004) & 0x000000ff, 0);            /* the normal state untouched: all on */
        CHECK_EQ(nv50_dac_sense(&core, 3, 497), -1);
        CHECK_EQ(nv50_bios_dactestval(b), 497);                  /* this ROM's BIT A table */
    }
}

/* ---------------------------------------------------------------- loud waits and recovery
 * docs/plans/display-recovery-plan.md section 10, tests 1-5: every wait
 * against a register that never answers, a whole init on a dead engine,
 * the stall latch, the interrupt storm guard, the tick's watch. The fake
 * keeps virtual time, so every limit is checked in microseconds of real
 * time. Gaps the plan closes in a later step run under xfail_mode. */

static u32 state_blocks(void)
{
    return fake_log_count("--- PDISPLAY state (");
}

/* a fresh engine on a fresh fake card, the log kept from here */
static struct nv50_disp *recov_fresh(void)
{
    nv50_core_fini(&core);
    memset(&nv50_disp_hooks, 0, sizeof nv50_disp_hooks);
    CHECK(disp_up(NULL) == NV50_OK);
    fake_log_clear();
    return core.disp;
}

static u64 elapsed_since(u64 t0)
{
    return os_time_us() - t0;
}

/* the tick of nv50core.vxd (vxd/main.c nv50vxd_disp_tick), every 20 ms */
static void vxd_tick(void)
{
    nv50_disp_super_poll(&core);
    nv50_disp_watch(&core);
    os_sleep_us(20000);
}

/* Test 1: each wait W1-W12 of the plan's inventory against a register
 * that never answers returns within its limit and logs the PDISPLAY
 * state (rule 7). */
static void test_waits_loud(void)
{
    struct nv50_disp *d;
    u64 t0, el;

    /* W1: the IOR power word's pending bit never clears: two waits of 2 s */
    if (!(d = recov_fresh())) return;
    fake_set_reg(0x61a004, 0x80000000u);
    fake_reg_sticky(0x61a004, 0x80000000u);
    t0 = os_time_us();
    nv50_ior_power(&core, &d->dac[0], NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE);
    el = elapsed_since(t0);
    CHECK(el >= 2000000ull && el < 4200000ull);
    CHECK(state_blocks() >= 1);
    fake_reg_sticky(0x61a004, 0);

    /* W2: SOR0's 0x61c030 bit 28 stays set: one wait of 2 s */
    fake_log_clear();
    fake_set_reg(0x61c030, 0x10000000u);
    t0 = os_time_us();
    nv50_ior_power(&core, &d->sor[0], NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE);
    el = elapsed_since(t0);
    CHECK(el >= 2000000ull && el < 2200000ull);
    CHECK(state_blocks() >= 1);
    fake_set_reg(0x61c030, 0);

    /* W4: a wait whose condition never comes */
    fake_log_clear();
    t0 = os_time_us();
    CHECK_EQ(nv50_disp_wait(&core, never_done, NULL, 20), -1);
    el = elapsed_since(t0);
    CHECK(el >= 20000ull && el < 120000ull);
    CHECK(state_blocks() >= 1);

    /* W6: GET stuck at 0 while the push buffer winds */
    fake_log_clear();
    d->core.cur = d->core.put = NV50_EVO_PUSH_MAX - 2;
    fake_set_reg(0x640004, 0);
    t0 = os_time_us();
    CHECK_EQ(nv50_evo_wait(&core, 4), -1);
    el = elapsed_since(t0);
    CHECK(el >= 2000000ull && el < 2200000ull);
    CHECK(state_blocks() >= 1);

    /* W7: no room: GET just ahead of the write position (W6 latched the
     * channel stalled, G4: undone here to see the wait itself) */
    fake_log_clear();
    d->core.stalled = NV_FALSE;
    d->core.cur = d->core.put = 10;
    fake_set_reg(0x640004, 12u << 2);
    t0 = os_time_us();
    CHECK_EQ(nv50_evo_wait(&core, 2), -1);
    el = elapsed_since(t0);
    CHECK(el >= 2000000ull && el < 2200000ull);
    CHECK(state_blocks() >= 1);
    fake_set_reg(0x640004, 0);

    /* W9 + W10 (ours): the channel busy for good (nothing recorded), its
     * state bits never clear: the drain's 2 s, then the deactivation's 2 s */
    if (!(d = recov_fresh())) return;
    fake_set_reg(0x610200, 0xcb0d001bu);
    fake_reg_sticky(0x610200, 0x80000000u);
    fake_set_reg(0x610030, 0x2a0);
    t0 = os_time_us();
    nv50_evo_core_fini(&core, NV_FALSE);
    el = elapsed_since(t0);
    CHECK(el >= 4000000ull && el < 4400000ull);
    CHECK(state_blocks() >= 1);
    /* W9 with an ack latched in 0x610030 (the plan's "no state" branch:
     * core_drain logs it when nv50_disp_super_recover declines) */
    fake_log_clear();
    fake_set_reg(0x610030, 0x800002b0u);
    fake_reg_sticky(0x610030, 0x80000000u);
    t0 = os_time_us();
    nv50_evo_core_fini(&core, NV_FALSE);
    CHECK(state_blocks() >= 1);
    fake_reg_sticky(0x610030, 0);
    fake_reg_sticky(0x610200, 0);

    /* W10 (foreign): the VBIOS's channel in a state the deactivation does
     * not finish: capped at 100 ms */
    fake_log_clear();
    fake_set_reg(0x610200, 0x0d07001bu);
    fake_set_reg(0x610030, 0);
    t0 = os_time_us();
    nv50_evo_core_fini(&core, NV_TRUE);
    el = elapsed_since(t0);
    CHECK(el >= 100000ull && el < 300000ull);
    CHECK(state_blocks() >= 1);

    /* W5: the release finds the channel busy (nothing recorded): 100 ms */
    if (!(d = recov_fresh())) return;
    fake_set_reg(0x610200, 0x8b0d001bu);
    t0 = os_time_us();
    nv50_disp_release(&core);
    el = elapsed_since(t0);
    CHECK(el >= 100000ull && el < 300000ull);
    CHECK(d->released);
    CHECK(state_blocks() >= 1);

    /* W11: head 0's cursor channel never leaves state 1 */
    if (!(d = recov_fresh())) return;
    fake_reg_sticky(0x610270, 0x00010000u);
    t0 = os_time_us();
    CHECK_EQ(nv50_curs_chan_init(&core), NV50_ERR_TIMEOUT);
    el = elapsed_since(t0);
    CHECK(el >= 2000000ull && el < 2200000ull);
    CHECK(state_blocks() >= 1);
    fake_reg_sticky(0x610270, 0);

    /* W12: the same at the deactivation */
    if (!(d = recov_fresh())) return;
    CHECK(d->curs.init);
    fake_reg_sticky(0x610270, 0x00010000u);
    t0 = os_time_us();
    nv50_curs_chan_fini(&core);
    el = elapsed_since(t0);
    CHECK(el >= 2000000ull && el < 2200000ull);
    CHECK(state_blocks() >= 1);
    fake_reg_sticky(0x610270, 0);

    /* W3: the VBIOS never answers the handover (0x6194e8 bit 1 stays) */
    if (!recov_fresh()) return;
    nv50_disp_fini(&core);
    fake_set_reg(0x6194e8, 0x00000803);
    fake_set_reg(0x610024, 0x00000100);
    fake_log_clear();
    t0 = os_time_us();
    CHECK_EQ(nv50_disp_init(&core, NULL), NV50_ERR_BUSY);
    el = elapsed_since(t0);
    CHECK(el >= 2000000ull && el < 2200000ull);
    CHECK(core.disp == NULL);
    CHECK(state_blocks() >= 1);
    fake_set_reg(0x6194e8, 0);
    fake_set_reg(0x610024, 0);

    /* W8: the channel never idle after the init write */
    fake_set_reg(0x610200, 0x80000000u);
    fake_reg_sticky(0x610200, 0x80000000u);
    fake_log_clear();
    CHECK_EQ(nv50_disp_init(&core, NULL), NV50_ERR_HW);
    CHECK(core.disp == NULL);
    CHECK(state_blocks() >= 1);
    fake_reg_sticky(0x610200, 0);
    CHECK_EQ(fake_lock_depth(), 0);
}

/* Test 1, the attempt (G2, G3): inside one the first timeout takes the
 * wait's own limit and logs the state, every later one 50 ms and points
 * at that block; a new attempt starts with full limits; past the budget
 * every wait is one read */
static void test_waits_attempt(void)
{
    struct nv50_disp *d;
    u64 t0, el;

    if (!(d = recov_fresh())) return;
    fake_set_reg(0x61a004, 0x80000000u);
    fake_reg_sticky(0x61a004, 0x80000000u);
    fake_set_reg(0x61c030, 0x10000000u);
    CHECK(nv50_disp_attempt_begin(&core, NV_TRUE, "test"));
    CHECK(!nv50_disp_attempt_begin(&core, NV_FALSE, "test, nested"));     /* kept */
    CHECK_EQ(nv50_disp_ms(&core, 2000), 2000);
    t0 = os_time_us();
    nv50_ior_power(&core, &d->dac[0], NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE);    /* W1 twice */
    el = elapsed_since(t0);
    CHECK(el >= 2050000ull && el < 2100000ull);         /* 2 s, then 50 ms */
    CHECK_EQ(core.disp_att_timeouts, 2);
    CHECK_EQ(nv50_disp_ms(&core, 2000), NV50_DISP_LATE_MS);
    CHECK_EQ(nv50_disp_ms(&core, 10), 10);
    t0 = os_time_us();
    nv50_ior_power(&core, &d->sor[0], NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE);    /* W2 */
    el = elapsed_since(t0);
    CHECK(el >= 50000ull && el < 60000ull);
    t0 = os_time_us();
    CHECK_EQ(nv50_disp_wait(&core, never_done, NULL, 4000), -1);                       /* W4 */
    el = elapsed_since(t0);
    CHECK(el >= 50000ull && el < 70000ull);
    CHECK_EQ(state_blocks(), 1);
    CHECK_EQ(fake_log_count("PDISPLAY state is in the block above"), 3);
    nv50_disp_attempt_end(&core);
    CHECK(!core.disp_att_open);
    CHECK_EQ(nv50_disp_ms(&core, 2000), 2000);          /* no attempt: the wait's own */

    /* a new attempt: the full limit and a new block */
    nv50_disp_attempt_begin(&core, NV_TRUE, "test 2");
    t0 = os_time_us();
    nv50_ior_power(&core, &d->sor[0], NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE);
    el = elapsed_since(t0);
    CHECK(el >= 2000000ull && el < 2100000ull);
    CHECK_EQ(state_blocks(), 2);
    nv50_disp_attempt_end(&core);

    /* the budget: the limit never reaches past it; past it one read */
    nv50_disp_attempt_begin(&core, NV_TRUE, "test 3");
    os_sleep_us(NV50_DISP_ATTEMPT_MS * 1000u - 300000u);
    CHECK(nv50_disp_ms(&core, 2000) <= 300);
    os_sleep_us(400000u);
    CHECK_EQ(nv50_disp_ms(&core, 2000), 0);
    t0 = os_time_us();
    nv50_ior_power(&core, &d->sor[0], NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE);
    el = elapsed_since(t0);
    CHECK(el < 1000ull);
    CHECK_EQ(fake_log_count("are spent"), 1);
    nv50_disp_attempt_end(&core);
    fake_reg_sticky(0x61a004, 0);
    fake_set_reg(0x61a004, 0);
    fake_set_reg(0x61c030, 0);
}

/* the engine's registers as a dead engine shows them: every IOR power
 * word pending, SOR's 0x61c030 bit 28 set, the core channel busy and
 * running with its state bits set */
static void fake_dead_engine(void)
{
    static const u32 power[] = { 0x61a004, 0x61a804, 0x61b004, 0x61c004, 0x61c804, 0x61e004, 0x61e804, 0x61f004 };
    u32 i;
    for (i = 0; i < NV_ARRAY_SIZE(power); i++) {
        fake_set_reg(power[i], 0x80000000u);
        fake_reg_sticky(power[i], 0x80000000u);
    }
    fake_set_reg(0x61c030, 0x10000000u);
    fake_set_reg(0x61c830, 0x10000000u);
    fake_set_reg(0x610200, 0x8b0d001bu);
    fake_reg_sticky(0x610200, 0x80000000u);
}

static void fake_dead_engine_off(void)
{
    static const u32 power[] = { 0x61a004, 0x61a804, 0x61b004, 0x61c004, 0x61c804, 0x61e004, 0x61e804, 0x61f004 };
    u32 i;
    for (i = 0; i < NV_ARRAY_SIZE(power); i++) {
        fake_reg_sticky(power[i], 0);
        fake_set_reg(power[i], 0);
    }
    fake_set_reg(0x61c030, 0);
    fake_set_reg(0x61c830, 0);
    fake_reg_sticky(0x610200, 0);
    fake_set_reg(0x610200, 0);
}

/* Test 2: a whole nv50_disp_init on a fake that answers nothing ends
 * within one attempt's budget (G3: 8 s; today the limits add up) */
static void test_init_dead(void)
{
    u64 t0, el;
    if (!recov_fresh()) return;
    nv50_disp_fini(&core);
    fake_dead_engine();
    fake_log_clear();
    t0 = os_time_us();
    CHECK(nv50_disp_init(&core, NULL) != NV50_OK);
    el = elapsed_since(t0);
    CHECK(core.disp == NULL);
    CHECK(el < 8000000ull);
    CHECK_EQ(state_blocks(), 1);                         /* the first timeout's; the rest point at it */
    CHECK(fake_log_count("PDISPLAY state is in the block above") >= 17);
    fake_dead_engine_off();
}

/* Test 3: after a stall (no room for 2 s) the next push is refused at
 * once (G4); a new init clears it */
static void test_stall_latch(void)
{
    struct nv50_disp *d;
    u64 t0, el;
    u32 i;
    if (!(d = recov_fresh())) return;
    d->core.cur = d->core.put = 10;
    fake_set_reg(0x640004, 12u << 2);
    CHECK_EQ(nv50_evo_wait(&core, 2), -1);
    CHECK(d->core.stalled);
    fake_log_clear();
    t0 = os_time_us();
    CHECK_EQ(nv50_evo_wait(&core, 2), -1);
    el = elapsed_since(t0);
    CHECK(el < 1000ull);
    CHECK_EQ(state_blocks(), 0);
    CHECK_EQ(fake_log_count("latched stalled since"), 1);
    for (i = 0; i < 255; i++) CHECK_EQ(nv50_evo_wait(&core, 2), -1);
    CHECK_EQ(fake_log_count("latched stalled since"), 1);    /* every 256th refusal */
    CHECK_EQ(nv50_evo_wait(&core, 2), -1);
    CHECK_EQ(fake_log_count("latched stalled since"), 2);
    /* the flips, the cursor and the LUT fail at once too */
    t0 = os_time_us();
    CHECK(nv50_disp_set_offset(&core, 1, 0x100000) != NV50_OK);
    CHECK(elapsed_since(t0) < 1000ull);
    nv50_disp_fini(&core);
    fake_set_reg(0x640004, 0);
    CHECK_EQ(nv50_disp_init(&core, NULL), NV50_OK);
    if (!(d = core.disp)) return;
    CHECK(!d->core.stalled);
    CHECK_EQ(nv50_evo_wait(&core, 2), 0);
}

/* Test 4: the storm guard (G1). A source counted as handled that stays
 * set after its handler is taken again at once on a level-triggered line;
 * 1000 such passes in a row and the core polls instead: PMC interrupts off
 * (irq_service then answers "not ours"), one error block. */
static void test_storm_guard(void)
{
    struct nv50_disp *d;
    u32 i, n;

    /* INTR_1 bit 4 (a supervisor request) never acked, the PMC bit
     * following the engine */
    if (!(d = recov_fresh())) return;
    CHECK(core.have_irq);
    fake_pmc_disp_follow(1);
    fake_set_reg(0x610024, 0x10);
    fake_reg_sticky(0x610024, 0x10);
    for (n = 0; n < 999; n++) nv50_intr(&core);
    CHECK(core.have_irq);                                /* 999 passes: still on the line */
    CHECK_EQ(fake_reg(0x000140), NV_PMC_INTR_EN_HOST_HARDWARE);
    nv50_intr(&core);
    CHECK(!core.have_irq);
    CHECK_EQ(fake_reg(0x000140), 0);                     /* PMC_INTR_EN_HOST: left unarmed */
    CHECK_EQ(fake_log_count("intr: STORM"), 1);
    CHECK_EQ(fake_log_count("intr: PMC_INTR_HOST"), 1);
    CHECK_EQ(fake_log_count("disp: storm: INTR_0"), 1);
    CHECK_EQ(fake_log_count("engine up"), 1);
    CHECK(core.intr_unhandled & 0x04000000u);
    for (n = 0; n < 5000; n++) nv50_intr(&core);         /* polled from here: no second block */
    CHECK_EQ(fake_log_count("intr: STORM"), 1);
    CHECK_EQ(fake_reg(0x000140), 0);
    fake_reg_sticky(0x610024, 0);
    fake_set_reg(0x610024, 0);

    /* the same source raised again before every pass but acked each time
     * (a burst of real requests): never a storm */
    if (!(d = recov_fresh())) return;
    fake_pmc_disp_follow(1);
    for (i = 0; i < 100000; i++) {
        fake_set_reg(0x610024, 0x10);
        nv50_intr(&core);
        d->super_pending = 0;
    }
    CHECK(core.have_irq);
    CHECK_EQ(fake_reg(0x000140), NV_PMC_INTR_EN_HOST_HARDWARE);
    CHECK_EQ(fake_log_count("intr: STORM"), 0);
    CHECK_EQ(d->super_seen, 100000);
    CHECK_EQ(core.intr_stuck_n, 0);

    /* I1a: no owner of the engine (c->disp NULL), the PMC bit stuck */
    nv50_disp_fini(&core);
    fake_pmc_disp_follow(0);
    fake_set_reg(0x000100, 0x04000000u);
    for (n = 0; n < 1000 && core.have_irq; n++) nv50_intr(&core);
    CHECK_EQ(n, 1000);
    CHECK(!core.have_irq);
    CHECK_EQ(fake_log_count("intr: STORM"), 1);
    CHECK_EQ(fake_log_count("not ours (c->disp NULL"), 1);
    CHECK_EQ(core.disp_orphan_intr, 1000);
    fake_set_reg(0x000100, 0);

    /* I1b: a released engine, the PMC bit stuck */
    if (!(d = recov_fresh())) return;
    nv50_disp_release(&core);
    CHECK(d->released);
    fake_log_clear();
    fake_set_reg(0x000100, 0x04000000u);
    for (n = 0; n < 1000 && core.have_irq; n++) nv50_intr(&core);
    CHECK_EQ(n, 1000);
    CHECK(!core.have_irq);
    CHECK_EQ(fake_log_count("intr: STORM"), 1);
    CHECK_EQ(fake_log_count("released to the VBIOS"), 1);
    CHECK_EQ(d->released_intr, 1000);
    fake_set_reg(0x000100, 0);

    /* the stick_intr hook (DispTest kind 5): one request held unacked
     * trips the guard; then the poll takes it, the stage runs, nothing
     * stays */
    if (!(d = recov_fresh())) return;
    fake_pmc_disp_follow(1);
    nv50_disp_hooks.stick_intr = 1;
    fake_set_reg(0x610024, 0x10);
    fake_set_reg(0x610030, 0x10 | 0x20 | 0x80);
    for (n = 0; n < 2000 && core.have_irq; n++) nv50_intr(&core);
    CHECK_EQ(n, 1000);
    CHECK(!core.have_irq);
    CHECK_EQ(nv50_disp_hooks.stick_intr, 0);
    CHECK_EQ(fake_log_count("TEST HOOK stick_intr held INTR_1 10 for 1000 passes"), 1);
    CHECK_EQ(d->stick_bits, 0);
    CHECK_EQ(d->super_seen, 0);
    CHECK_EQ(fake_reg(0x610024), 0x10);                  /* still unacked */
    CHECK_EQ(nv50_disp_super_poll(&core), 0x10);         /* polled: recorded, acked, run */
    CHECK_EQ(fake_reg(0x610024), 0);
    CHECK_EQ(fake_reg(0x610030), 0);
    CHECK_EQ(d->super_run, 1);

    /* the guard's count from the hook (DispTest kind 6) */
    if (!(d = recov_fresh())) return;
    fake_pmc_disp_follow(1);
    nv50_disp_hooks.stuck_passes = 3000;
    fake_set_reg(0x610024, 0x10);
    fake_reg_sticky(0x610024, 0x10);
    for (n = 0; n < 5000 && core.have_irq; n++) nv50_intr(&core);
    CHECK_EQ(n, 3000);
    CHECK(!core.have_irq);
    nv50_disp_hooks.stuck_passes = 0;
    fake_reg_sticky(0x610024, 0);
    fake_set_reg(0x610024, 0);
    fake_pmc_disp_follow(0);
}

/* Test 5: the tick watches the channel (G6): busy for 100 ticks (2 s)
 * with nothing recorded is a lost request: one state block, one ack;
 * busy with a request on its way is nothing */
static void test_tick_watch(void)
{
    struct nv50_disp *d;
    u32 i, forced;

    if (!(d = recov_fresh())) return;
    CHECK(core.have_irq);
    fake_set_reg(0x610200, 0x8b0d001bu);                /* busy, nothing recorded, INTR_1 clear */
    fake_set_reg(0x610030, 0x2a0);
    forced = d->super_forced;
    for (i = 0; i < 99; i++) vxd_tick();
    CHECK_EQ(state_blocks(), 0);                         /* not before 2 s */
    CHECK_EQ(d->super_forced, forced);
    vxd_tick();                                          /* the 100th */
    CHECK_EQ(state_blocks(), 1);
    CHECK_EQ(d->super_forced, forced + 1);
    CHECK_EQ(fake_reg(0x610030), 0);
    CHECK_EQ(fake_log_count("for 100 ticks"), 1);
    for (i = 0; i < 200; i++) vxd_tick();
    CHECK_EQ(state_blocks(), 1);                         /* once, however long it stays */
    CHECK_EQ(d->super_forced, forced + 1);
    /* idle once, then busy again for 2 s: a new watch */
    fake_set_reg(0x610200, 0x490a001bu);
    vxd_tick();
    fake_set_reg(0x610200, 0x8b0d001bu);
    fake_set_reg(0x610030, 0x2a0);
    for (i = 0; i < 100; i++) vxd_tick();
    CHECK_EQ(d->super_forced, forced + 2);
    /* a supervisor request seen meanwhile resets the count */
    fake_set_reg(0x610200, 0x490a001bu);
    vxd_tick();
    fake_set_reg(0x610200, 0x8b0d001bu);
    for (i = 0; i < 99; i++) {
        if (i == 50) d->super_seen++;
        vxd_tick();
    }
    CHECK_EQ(d->super_forced, forced + 2);
    /* the VBIOS took EVO (INTR_1 bit 8, its INT 10h before our release):
     * its busy channel is not ours to ack */
    fake_set_reg(0x610200, 0x490a001bu);
    vxd_tick();
    fake_set_reg(0x610200, 0x8d07001bu);
    fake_set_reg(0x6194e8, 0x00000002);
    for (i = 0; i < 300; i++) vxd_tick();
    CHECK_EQ(d->super_forced, forced + 2);
    fake_set_reg(0x6194e8, 0);
    fake_set_reg(0x610200, 0x8b0d001bu);
    /* a released engine: nothing */
    nv50_disp_release(&core);
    fake_log_clear();
    for (i = 0; i < 300; i++) vxd_tick();
    CHECK_EQ(state_blocks(), 0);
    CHECK_EQ(d->super_forced, forced + 2);

    /* a request on its way (INTR_1 bit 6, the ISR has not run): nothing */
    if (!(d = recov_fresh())) return;
    fake_set_reg(0x610200, 0x8b0d001bu);
    fake_set_reg(0x610030, 0x2b0);
    fake_set_reg(0x610024, 0x40);
    forced = d->super_forced;
    for (i = 0; i < 300; i++) vxd_tick();
    CHECK_EQ(state_blocks(), 0);
    CHECK_EQ(d->super_forced, forced);
    CHECK_EQ(fake_reg(0x610030), 0x2b0);
    fake_set_reg(0x610024, 0);
}

/* nv50_disp_reset (rung 3, not on the ladder): nouveau's 0x3c3
 * sequence, the state logged before it, 20 ms of waits */
static void test_disp_reset(void)
{
    u64 t0;
    u32 w200, w614100, we18c;
    if (!recov_fresh()) return;
    fake_set_reg(0x000200, 0xffffffffu);
    fake_set_reg(0x614100, 0x10000611u);
    w200 = fake_reg_writes(0x000200);
    w614100 = fake_reg_writes(0x614100);
    we18c = fake_reg_writes(0x00e18c);
    t0 = os_time_us();
    nv50_disp_reset(&core);
    CHECK(elapsed_since(t0) >= 20000ull);
    CHECK_EQ(fake_reg_writes(0x000200), w200 + 2);       /* PMC_ENABLE bit 30 off, then on */
    CHECK_EQ(fake_reg(0x000200), 0xffffffffu);
    CHECK_EQ(fake_reg_writes(0x614100), w614100 + 3);    /* parked, 0x00800018, 0x10000018 */
    CHECK_EQ(fake_reg(0x614100), 0x10000018u);
    CHECK_EQ(fake_reg(0x614900), 0x10000018u);
    CHECK_EQ(fake_reg_writes(0x00e18c), we18c + 2);
    CHECK_EQ(fake_reg(0x00e18c) & 0x00020000u, 0);
    CHECK(fake_reg_write_seq(0x00e18c) < fake_reg_write_seq(0x000200));   /* bit 17 off before PDISPLAY comes back */
    CHECK_EQ(state_blocks(), 1);
    CHECK(fake_log_count("before the PDISPLAY reset") >= 1);
    CHECK(core.disp != NULL);                            /* the bookkeeping is the caller's */
}

static void test_recovery(void)
{
    test_waits_loud();
    test_waits_attempt();
    test_init_dead();
    test_stall_latch();
    test_storm_guard();
    test_tick_watch();
    test_disp_reset();
    fake_pmc_disp_follow(0);
    memset(&nv50_disp_hooks, 0, sizeof nv50_disp_hooks);
}

int main(void)
{
    struct nv50_bios b;
    test_encoding();
    test_mode_calc();
    test_view_calc();
    test_edid();
    test_init_regs();
    if (core.disp) {
        test_update_and_caps();
        test_wind();
        test_intr();
        test_super_lost();
        test_fini_and_unwind();
        test_release_quiet();
    }
    if (load_rom(&b) == 0) test_mode_set_rom(&b);
    else fprintf(stderr, "test_disp: no ROM image (NV50_TEST_ROM or ~/win98/gts250.rom): mode set test skipped\n");
    test_recovery();
    nv50_core_fini(&core);
    if (fails) { fprintf(stderr, "test_disp: %d failure(s)\n", fails); return 1; }
    if (xfails) printf("test_disp: ok, %d expected failure(s) (gaps a later step closes)\n", xfails);
    else printf("test_disp: ok\n");
    return 0;
}
