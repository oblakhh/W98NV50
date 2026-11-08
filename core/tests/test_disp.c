/*
 * test_disp.c - the display engine (core/disp) over the fake OS layer: the
 * 507c push buffer encoding, the head timing math against the values
 * nouveau left in the card (ref/dumps/2026-11-08-nouveau-tmds.txt), the
 * init register sequence, the display RAMHT and ctxdma words, the UPDATE
 * and GET_CAPABILITIES pushes, the interrupt and supervisor decode. With
 * the card's ROM (NV50_TEST_ROM, default ~/win98/gts250.rom; skipped with a
 * message when absent): the mode set's methods and the supervisor stages
 * with the IED scripts and the VPLL on the fake card. No hardware.
 */
#include "testcore.h"
#include "disp/disp.h"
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
    inst = d->inst.addr;
    CHECK_EQ(inst & 0xffff, 0);
    CHECK(inst >= core.im_base && inst + 0x10000 <= core.im_base + core.im_size);
    CHECK(inst + 0x10000 <= core.vram_size - (1u << 20));
    CHECK_EQ(fake_reg(0x610010), (u32)(inst >> 8) | 9);
    CHECK_EQ(fake_reg(0x61002c), 0x00000370);
    CHECK_EQ(fake_reg(0x610028), 0x00010000);          /* core channel error intr (nv50_disp_chan_intr) */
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
    CHECK_EQ(d->ramht.offset, 0);
    CHECK_EQ(d->ramht_bits, 9);
    CHECK_EQ(d->ramht_n, 2);
    co = nv50_ramht_hash(9, 0, NV50_DISP_HANDLE_SYNCBUF);
    CHECK_EQ(co, 0x1e);
    CHECK_EQ(vram32(inst + (co << 3)), NV50_DISP_HANDLE_SYNCBUF);
    ctx = vram32(inst + (co << 3) + 4);
    CHECK_EQ(ctx, d->ramht_ent[0].inst.offset << 10);  /* chid 0 << 28 | 0 | offset << 10 */
    CHECK_EQ(d->ramht_ent[0].inst.offset, 0x1000);      /* first 16-byte slot after the 4 KiB RAMHT */
    co = nv50_ramht_hash(9, 0, NV50_DISP_HANDLE_VRAM);
    CHECK_EQ(co, 0x1f);
    CHECK_EQ(vram32(inst + (co << 3)), NV50_DISP_HANDLE_VRAM);
    CHECK_EQ(vram32(inst + (co << 3) + 4), d->ramht_ent[1].inst.offset << 10);
    /* the sync ctxdma: TARGET_VRAM, ACCESS_RW, PRIV_US, PART_256, class 0x3d, [sync, sync + 0xfff] */
    {
        u64 o = inst + d->ramht_ent[0].inst.offset, s = d->core.sync->vram_offset;
        CHECK_EQ(vram32(o + 0x00), 0x0019003d);
        CHECK_EQ(vram32(o + 0x04), (u32)(s + 0xfff));
        CHECK_EQ(vram32(o + 0x08), (u32)s);
        CHECK_EQ(vram32(o + 0x0c), 0);
        CHECK_EQ(vram32(o + 0x10), 0);
        CHECK_EQ(vram32(o + 0x14), 0x00010000);
        o = inst + d->ramht_ent[1].inst.offset;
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
    CHECK_EQ(fake_reg(0x610030), 0x80000000);
    CHECK_EQ(nv50_disp_super(&core), 0);
    /* stage 2 with the VPLL bit and no VBIOS: logged, no crash, acked */
    fake_set_reg(0x610ad0, 148500 | (2u << 22));
    fake_set_reg(0x610030, 0x20 | 0x80 | 0x200);
    d->super_pending = 0x20;
    CHECK_EQ(nv50_disp_super(&core), 0x20);
    CHECK_EQ(fake_reg(0x610030), 0x80000000);
    /* an ERROR on the core channel: decoded, acked, the channel marked */
    fake_set_reg(0x610020, 0x00010000);
    fake_set_reg(0x610080, (7u << 12) | 0x0088);
    fake_set_reg(0x610084, 0xf0000000);
    nv50_disp_intr(&core);
    CHECK_EQ(d->errors, 1);
    CHECK(d->core.errored);
    CHECK_EQ(fake_reg(0x610080), 0x90000000);
    CHECK(nv50_evo_wait(&core, 2) != 0);                 /* refused on an errored channel */
    fake_set_reg(0x610020, 0);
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
    fb.vram_offset = 0x01000000;
    fb.width = 1920; fb.height = 1080; fb.pitch = 7680;
    push = d->core.push->vram_offset;
    p = d->core.cur;
    r = nv50_disp_set_mode(&core, 0, outp, &t, &fb);     /* the fake completes no UPDATE */
    CHECK_EQ(r, NV50_ERR_TIMEOUT);
    /* the methods, in nv50_head_flush_set order, with the dump's values */
    CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x08a4, 1)); CHECK_EQ(bar1_32(push + (p + 1) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 2) * 4), nv50_evo_hdr(0x08c8, 1)); CHECK_EQ(bar1_32(push + (p + 3) * 4), 0x04380780);
    CHECK_EQ(bar1_32(push + (p + 4) * 4), nv50_evo_hdr(0x08d8, 2)); CHECK_EQ(bar1_32(push + (p + 5) * 4), 0x04380780);
    CHECK_EQ(bar1_32(push + (p + 6) * 4), 0x04380780);
    CHECK_EQ(bar1_32(push + (p + 7) * 4), nv50_evo_hdr(0x0804, 2)); CHECK_EQ(bar1_32(push + (p + 8) * 4), 0x00824414);
    CHECK_EQ(bar1_32(push + (p + 9) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 10) * 4), nv50_evo_hdr(0x0810, 7));
    CHECK_EQ(bar1_32(push + (p + 11) * 4), 0);           /* overscan */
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
    CHECK_EQ(bar1_32(push + (p + 29) * 4), nv50_evo_hdr(0x0840, 1)); CHECK_EQ(bar1_32(push + (p + 30) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 31) * 4), nv50_evo_hdr(0x0900, 1)); CHECK_EQ(bar1_32(push + (p + 32) * 4), 0x00000301);
    CHECK_EQ(bar1_32(push + (p + 33) * 4), nv50_evo_hdr(0x0904, 1)); CHECK_EQ(bar1_32(push + (p + 34) * 4), 0x00000100);
    CHECK_EQ(bar1_32(push + (p + 35) * 4), nv50_evo_hdr(0x08a0, 1)); CHECK_EQ(bar1_32(push + (p + 36) * 4), 0x00000002);
    CHECK_EQ(bar1_32(push + (p + 37) * 4), nv50_evo_hdr(0x08a8, 1)); CHECK_EQ(bar1_32(push + (p + 38) * 4), 0x00040000);
    CHECK_EQ(bar1_32(push + (p + 39) * 4), nv50_evo_hdr(0x0600, 1)); CHECK_EQ(bar1_32(push + (p + 40) * 4), 0x00000101);
    CHECK_EQ(bar1_32(push + (p + 41) * 4), nv50_evo_hdr(0x0084, 1)); CHECK_EQ(bar1_32(push + (p + 42) * 4), 0x80000000);
    CHECK_EQ(bar1_32(push + (p + 43) * 4), nv50_evo_hdr(0x0080, 2));
    CHECK_EQ(d->core.cur, p + 46);
    CHECK_EQ(fake_reg(0x640000), (p + 46) << 2);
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
    CHECK_EQ(fake_reg(0x610030), 0x80000000);
    CHECK_EQ(d->super_run, 3);
}

int main(void)
{
    struct nv50_bios b;
    test_encoding();
    test_mode_calc();
    test_init_regs();
    if (core.disp) {
        test_update_and_caps();
        test_wind();
        test_intr();
    }
    if (load_rom(&b) == 0) test_mode_set_rom(&b);
    else fprintf(stderr, "test_disp: no ROM image (NV50_TEST_ROM or ~/win98/gts250.rom): mode set test skipped\n");
    nv50_core_fini(&core);
    if (fails) { fprintf(stderr, "test_disp: %d failure(s)\n", fails); return 1; }
    printf("test_disp: ok\n");
    return 0;
}
