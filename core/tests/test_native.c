/* SPDX-License-Identifier: MIT */
/*
 * test_native.c - the native display path behind the api.h calls
 * (core/disp/native.c, modesetting M7) over the fake OS layer: the API v4
 * layout, the fixed mode table, the scanout window against it (three-buffer
 * flip chains of every mode), the dispatch without a native path, and
 * with the card's ROM (NV50_TEST_ROM, default $VM_DIR/gts250.rom; skipped
 * with a message when absent) the whole sequence nv50.drv runs: the probe
 * (PROM, DCB, the EDID read that fails on the fake card and falls back to
 * CEA 1080p60), MODE_LIST, MODE_SET with the engine init and the VBIOS
 * handover (the registers the VM showed, docs/history/hardware-2026-12-13.md 2026-11-08), the
 * display policy (API 9, docs/display-policy.md) with the owner's two
 * screens' EDIDs on the ports (the capture card on port 1, the EIZO on
 * port 2) and with none (port 1 blind at the no-EDID cap), the
 * methods pushed for 32 and 8 bpp (format, LUT, usage bounds),
 * SCANOUT_BASE/STATUS, PALETTE_SET through the double-buffered LUT,
 * MODE_RELEASE's hand-back and the re-init on the next set; the API 5
 * framebuffer base (1 MiB, never the VBIOS's VRAM) in every answer, the
 * quiet release (interrupts off, nothing acked or run while released),
 * the re-init over the channel the VBIOS leaves without the 2 s wait, and
 * the engine's memory kept across releases; and the boards' socket
 * layouts (test_boards): the connectors, the DCB and the VBIOS connector
 * table of the GeForce GTS 250, 8800 GT, 9800 GT and the XFX GeForce GTS
 * 250 with one, two and three screens on every port, the primary, the
 * second screen, the blind port at takeover and the sockets' names. No
 * hardware.
 */
#include "testcore.h"
#include "disp/disp.h"
#include "bios/bios.h"
#include "edid_fixtures.h"

static struct nv50_core core;

static u32 bar1_32(u64 off)
{
    u8 *b = fake_bar1(NULL);
    u32 v;
    memcpy(&v, b + off, 4);
    return v;
}

/* a LUT word through the BO's CPU mapping (the fake's BAR1 is a plain
 * buffer, not a view of its VRAM) */
static u16 lut16(const struct nv50_native *n, u64 off)
{
    u16 x;
    memcpy(&x, (const u8 *)n->lut->cpu + off, 2);
    return x;
}

/* a GDI-layout ramp (768 words) into api.h's struct nv50_gamma */
static void gamma_pack(struct nv50_gamma *g, const u16 *ramp)
{
    u32 i;
    memset(g, 0, sizeof *g);
    for (i = 0; i < 384; i++) g->ramp[i] = (u32)ramp[2 * i] | (u32)ramp[2 * i + 1] << 16;
}

static u16 gamma_word(const struct nv50_gamma *g, u32 k)
{
    return (u16)(g->ramp[k / 2] >> (16 * (k & 1)));
}

/* the test ramp: red inverted, green identity (i << 8), blue halved */
static void gamma_test_ramp(u16 *r)
{
    u32 i;
    for (i = 0; i < 256; i++) {
        r[i] = (u16)(65535u - i * 257u);
        r[256 + i] = (u16)(i << 8);
        r[512 + i] = (u16)(i * 128u);
    }
}

/* api.h v4: the layout rule (u32/u64 only, explicit padding) and the sizes
 * every client was built with; tools/gen/abi_layout.py checks the four
 * compilers, this pins the numbers the VxD's size checks use. */
static void test_abi(void)
{
    CHECK_EQ(NV50CORE_API_VERSION, 10);                           /* API 10: a third port */
    CHECK_EQ(sizeof(struct nv50_info), 136);                      /* API 9: disp_refresh, curs_heads appended */
    CHECK_EQ(offsetof(struct nv50_info, disp_state), 92);
    CHECK_EQ(offsetof(struct nv50_info, curs_lin), 108);          /* API 6: was reserved[0] */
    CHECK_EQ(offsetof(struct nv50_info, disp_screens), 112);      /* API 7's disp_outputs */
    CHECK_EQ(offsetof(struct nv50_info, disp_secondary), 124);
    CHECK_EQ(offsetof(struct nv50_info, curs_heads), 132);
    CHECK_EQ(sizeof(struct nv50_mode_list_in), 8);
    CHECK_EQ(sizeof(struct nv50_port_info), 80);                  /* API 10: socket appended */
    CHECK_EQ(offsetof(struct nv50_port_info, socket), 76);
    CHECK_EQ(sizeof(struct nv50_disp_ports_out), 24 + 3 * 80);
    CHECK_EQ(NV50_PORT_MAX, NV50_NATIVE_PORTS);
    CHECK_EQ(sizeof(struct nv50_disp_identify_in), 8);
    CHECK_EQ(NV50_IOCTL_DISP_PORTS, 0x48);
    CHECK_EQ(NV50_IOCTL_DISP_IDENTIFY, 0x49);
    CHECK_EQ(NV50_ERR_RANGE, 10);
    CHECK_EQ(NV50_REFRESH_RATE(0), 56); CHECK_EQ(NV50_REFRESH_RATE(1), 60); CHECK_EQ(NV50_REFRESH_RATE(8), 120);
    CHECK_EQ(NV50_REFRESH_RATE(NV50_REFRESH_N), 0);
    CHECK_EQ(sizeof(struct nv50_cursor_set_in), 36);
    CHECK_EQ(sizeof(struct nv50_cursor_set_out), 16);
    CHECK_EQ(sizeof(struct nv50_cursor_move_in), 8);
    CHECK_EQ(NV50_IOCTL_CURSOR_SET, 0x46);
    CHECK_EQ(NV50_IOCTL_CURSOR_MOVE, 0x47);
    CHECK_EQ(sizeof(struct nv50_mode), 32);                       /* API 9: refresh_mask */
    CHECK_EQ(sizeof(struct nv50_mode_list_out), 4 + 64 * 32);
    CHECK_EQ(sizeof(struct nv50_mode_set_in), 32);                /* API 9: the policy; API 10: scale3 */
    CHECK_EQ(offsetof(struct nv50_mode_set_in, scale3), 28);
    CHECK_EQ(offsetof(struct nv50_mode_set_in, primary), 12);
    CHECK_EQ(offsetof(struct nv50_mode_set_in, scale2), 24);
    CHECK_EQ(sizeof(struct nv50_mode_set_out), 68);
    CHECK_EQ(offsetof(struct nv50_mode_set_out, primary), 40);
    CHECK_EQ(offsetof(struct nv50_mode_set_out, sec_refresh), 64);
    CHECK_EQ(sizeof(struct nv50_mode_release_in), 8);
    CHECK_EQ(sizeof(struct nv50_scanout_status_out), 48);
    CHECK_EQ(NV50_IOCTL_MODE_RELEASE, 0x45);
    CHECK_EQ(NV50_SCALE_NONE, NV50_DISP_SCALE_NONE);
    CHECK_EQ(NV50_SCALE_CENTRE, NV50_DISP_SCALE_CENTRE);
    CHECK_EQ(NV50_SCALE_FULL, NV50_DISP_SCALE_FULL);
    CHECK_EQ(NV50_SCALE_ASPECT, NV50_DISP_SCALE_ASPECT);
    /* gamma (API 9, no bump) */
    CHECK_EQ(NV50_IOCTL_GAMMA_SET, 0x4a);
    CHECK_EQ(NV50_IOCTL_GAMMA_GET, 0x4b);
    CHECK_EQ(NV50_IOCTL_GAMMA_LUT, 0x4c);
    CHECK_EQ(sizeof(struct nv50_gamma), 8 + 1536);                /* the ramp: GDI's WORD[3][256] as it is */
    CHECK_EQ(offsetof(struct nv50_gamma, ramp), 8);
    CHECK_EQ(sizeof(struct nv50_gamma_lut_out), 40 + 257 * 8);
    CHECK_EQ(offsetof(struct nv50_gamma_lut_out, table), 40);
}

/* the fixed table: 7 sizes x 3 depths, ids in order, 256-byte pitches */
static void test_table(void)
{
    struct nv50_mode_list_out out;
    u32 i;
    nv50_native_mode_table(&out);
    CHECK_EQ(out.count, NV50_NATIVE_MODES);
    CHECK_EQ(out.count, 21);
    for (i = 0; i < out.count; i++) {
        const struct nv50_mode *m = &out.modes[i];
        CHECK_EQ(m->id, i);
        CHECK_EQ(m->pitch & 0xff, 0);
        CHECK(m->pitch >= m->width * m->bpp / 8);
        CHECK(m->pitch < m->width * m->bpp / 8 + 256);
        CHECK(m->flags & NV50_MODEF_NATIVE);
        CHECK(m->flags & NV50_MODEF_LFB);
        CHECK_EQ(!!(m->flags & NV50_MODEF_PALETTE), m->bpp == 8);
        CHECK(m->bpp == 8 || m->bpp == 16 || m->bpp == 32);
    }
    CHECK_EQ(out.modes[0].width, 640);  CHECK_EQ(out.modes[0].height, 480);  CHECK_EQ(out.modes[0].bpp, 8);
    CHECK_EQ(out.modes[0].pitch, 768);                   /* 640 -> 768 */
    CHECK_EQ(out.modes[2].bpp, 32);     CHECK_EQ(out.modes[2].pitch, 2560);
    CHECK_EQ(out.modes[8].width, 1024); CHECK_EQ(out.modes[8].bpp, 32); CHECK_EQ(out.modes[8].pitch, 4096);
    CHECK_EQ(out.modes[6].width, 1024); CHECK_EQ(out.modes[6].bpp, 8);  CHECK_EQ(out.modes[6].pitch, 1024);
    CHECK_EQ(out.modes[10].width, 1280); CHECK_EQ(out.modes[10].bpp, 16); CHECK_EQ(out.modes[10].pitch, 2560);
    CHECK_EQ(out.modes[14].width, 1600); CHECK_EQ(out.modes[14].bpp, 32); CHECK_EQ(out.modes[14].pitch, 6400);
    CHECK_EQ(out.modes[17].width, 1920); CHECK_EQ(out.modes[17].height, 1080); CHECK_EQ(out.modes[17].pitch, 7680);
    CHECK_EQ(out.modes[20].width, 1920); CHECK_EQ(out.modes[20].height, 1200); CHECK_EQ(out.modes[20].bpp, 32);
    CHECK_EQ(out.modes[19].bpp, 16);    CHECK_EQ(out.modes[19].pitch, 3840);
}

/* The scanout window (core.h NV50_BAR1_IDENT_DEFAULT) on the card's layout
 * (1 GiB of VRAM, 256 MiB BAR1: neither clamp of bo.c's nv50_vram_init
 * applies): every mode of the native table fits a flip chain of three
 * buffers from NV50_NATIVE_FB_OFFSET, frames of pitch x height in 64 KiB
 * steps as the HAL's chain_alloc lays them out (hal32/surface.c). A mode
 * added to native_sizes that does not fails here. The heap starts after
 * the window and GET_INFO hands its size to every client (fb_gpu_size). */
static void test_window(void)
{
    struct nv50_mode_list_out *list = malloc(sizeof *list);
    struct fake_cfg cfg;
    struct nv50_info info;
    u64 need = 0;
    u32 i;

    memset(&cfg, 0, sizeof cfg);
    cfg.vram_mb = 1024;
    cfg.irq = 1;
    CHECK(test_bringup(&core, &cfg, 2) == NV50_OK);
    CHECK_EQ(core.bar1_ident, NV50_BAR1_IDENT_DEFAULT);
    CHECK_EQ(core.bar1_ident, 32u << 20);
    CHECK(core.vram.base >= core.bar1_ident);
    CHECK_EQ(nv50_scanout_map(&core), NV50_OK);
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.fb_gpu_size, core.bar1_ident);
    nv50_native_mode_table(list);
    for (i = 0; i < list->count; i++) {
        const struct nv50_mode *m = &list->modes[i];
        u64 frame = ((u64)m->pitch * m->height + 0xffffu) & ~(u64)0xffffu;
        u64 end = NV50_NATIVE_FB_OFFSET + 3 * frame;
        if (end > need) need = end;
        if (end > core.bar1_ident)
            fprintf(stderr, "test_window: %ux%ux%u: three frames of %llu KiB from VRAM %x end at %llu KiB, "
                    "past the window's %llu KiB\n", m->width, m->height, m->bpp, (unsigned long long)(frame >> 10),
                    NV50_NATIVE_FB_OFFSET, (unsigned long long)(end >> 10), (unsigned long long)(core.bar1_ident >> 10));
        CHECK(end <= core.bar1_ident);
    }
    CHECK_EQ(need, 0x1b70000);          /* 1920x1200x32: 1 MiB + 3 x 9024 KiB (27.44 MiB) */
    nv50_core_close(&core);
    free(list);
}

/* the display registers as the VBIOS leaves them with the desktop up in
 * the VM (QEMU xp, 2026-11-08): the handover path runs on our init */
static void fake_vbios_display(void)
{
    fake_set_reg(0x614004, 0x73704557);
    fake_set_reg(0x610184, 0x73704557);
    fake_set_reg(0x616100, 0x0000000b);
    fake_set_reg(0x61c000, 0x00000b0f);
    fake_set_reg(0x610024, 0x00000100);         /* INTR_1 bit 8: the VBIOS owns EVO */
    fake_set_reg(0x6194e8, 0x00000801);         /* the VM read 0x803; the fake cannot clear bit 1 itself */
    fake_set_reg(0x610010, 0x00000001);
    fake_set_reg(0x610200, 0x48070008);
    fake_set_reg(0x610b70, 0x00000101);
    fake_set_reg(0x610b74, 0x00000101);
    fake_set_reg(0x610ad0, 0x02824414);
    fake_set_reg(0x610af8, 0x04650898);
    fake_set_reg(0x101000, 0x00400000);         /* strap: 27 MHz crystal */
}

/* no ROM in the fake PROM: the probe fails, every call says so, nothing
 * is pushed and the VBE implementations keep answering */
static void test_no_native(void)
{
    struct nv50_mode_list_out *list = malloc(sizeof *list);
    struct nv50_mode_set_in in;
    struct nv50_mode_set_out out;
    struct nv50_scanout_status_out st;
    struct nv50_info info;

    CHECK(test_bringup(&core, NULL, 1) == NV50_OK);
    fake_vbios_display();
    CHECK_EQ(nv50_mode_list(&core, NULL, list), NV50_ERR_UNSUPP);
    CHECK(core.native != NULL);
    CHECK_EQ(core.native->state, NV50_DISPS_FAILED);
    CHECK(!nv50_native_avail(&core));
    memset(&in, 0, sizeof in);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_UNSUPP);
    CHECK(core.disp == NULL);
    {
        struct nv50_disp_ports_out po;
        CHECK_EQ(nv50_disp_ports(&core, &po), NV50_ERR_UNSUPP);
    }
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_SWITCH, NV50_PARK_FULL), NV50_OK);
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.core_flags & NV50_COREF_NATIVE_DISP, 0);
    CHECK_EQ(info.disp_state, NV50_DISPS_FAILED);
    CHECK_EQ(info.disp_outp, 0xffffffffu);
    /* the VBE scanout status: pic = active = src */
    fake_set_reg(0x610ae8, 41u << 16);
    fake_set_reg(0x610af0, 1121u << 16);
    CHECK_EQ(nv50_scanout_status(&core, &st), NV50_OK);
    CHECK_EQ(st.pic_first, 41); CHECK_EQ(st.pic_lines, 1080); CHECK_EQ(st.src_lines, 1080);
    CHECK_EQ(st.take_line, 1080);
    nv50_core_close(&core);
    CHECK(core.native == NULL);
    free(list);
}

static int load_rom_into_prom(void)
{
    const char *path = getenv("NV50_TEST_ROM");
    char buf[512];
    FILE *f;
    u8 *rom = malloc(NV50_NATIVE_ROM_SIZE);
    size_t n;
    u32 i;
    if (!path) path = test_vm_file(buf, sizeof buf, "gts250.rom");
    f = fopen(path, "rb");
    if (!f) { free(rom); return -1; }
    memset(rom, 0, NV50_NATIVE_ROM_SIZE);
    n = fread(rom, 1, NV50_NATIVE_ROM_SIZE, f);
    fclose(f);
    if (n < 0x200) { free(rom); return -1; }
    for (i = 0; i + 4 <= NV50_NATIVE_ROM_SIZE; i += 4)
        fake_set_reg(0x300000 + i, (u32)rom[i] | (u32)rom[i + 1] << 8 | (u32)rom[i + 2] << 16 | (u32)rom[i + 3] << 24);
    free(rom);
    return 0;
}

/* the mirror the mode set checks after its UPDATE (armed copies, +4) */
static void fake_armed_1080p(void)
{
    fake_set_reg(0x610b74, 0x00000101);         /* SOR0 armed: head 0, TMDS A */
    fake_set_reg(0x610ad4, 148500 | (2u << 22));
    fake_set_reg(0x610afc, 0x04650898);
    fake_set_reg(0x610aec, 41u << 16 | 191);    /* vblanke / hblanke */
    fake_set_reg(0x610af4, 1121u << 16 | 2111); /* vblanks / hblanks */
    fake_set_reg(0x610b04, 4u << 16 | 43);
    fake_set_reg(0x616340, 500);                /* RG_VLINE */
}

static void test_native_rom(void)
{
    struct nv50_mode_list_out *list = malloc(sizeof *list);
    struct nv50_mode_set_in in;
    struct nv50_mode_set_out out;
    struct nv50_scanout_status_out st;
    struct nv50_info info;
    struct nv50_disp *d;
    struct nv50_native *n;
    struct nv50_cursor_set_in ci;
    struct nv50_cursor_set_out co;
    u64 push, lut, inst_addr, curs;
    u32 p, i, rgb[256], first_cur;
    u8 cbits[256];
    int r;

    CHECK(test_bringup(&core, NULL, 1) == NV50_OK);
    fake_vbios_display();
    CHECK_EQ(load_rom_into_prom(), 0);
    nv50_disp_hooks.fake_update_done = 1;

    /* the cursor calls before a native mode: unsupported, the shape is the caller's */
    memset(&ci, 0, sizeof ci);
    CHECK_EQ(nv50_cursor_set(&core, &ci, cbits, &co), NV50_ERR_UNSUPP);
    CHECK_EQ(co.mode, NV50_CURSOR_SOFT); CHECK_EQ(co.reason, NV50_CURSOR_WHY_NOCHAN);
    CHECK_EQ(nv50_cursor_move(&core, 1, 1), NV50_ERR_UNSUPP);

    /* ---- the probe: ROM parsed, the DCB's two connectors as ports with
     * an ANALOG and a TMDS entry each; the owner's screens: the capture
     * card (digital) on port 1, the EIZO (analog) on port 2 (the fake I2C
     * answers nothing: the test hook supplies the EDIDs); the load detect
     * never completes on the fake card (0x61a80c reads back the test word,
     * bit 31 clear) ---- */
    nv50_native_hooks.edid[0] = edid_ms2130; nv50_native_hooks.edid_len[0] = 256;
    nv50_native_hooks.edid[1] = edid_ev2436w; nv50_native_hooks.edid_len[1] = 128;
    {
        struct nv50_mode_list_in li;
        li.primary = 1; li.reserved = 0;
        CHECK_EQ(nv50_mode_list(&core, &li, list), NV50_OK);
    }
    n = core.native;
    CHECK(n != NULL);
    if (!n) { free(list); return; }
    CHECK_EQ(n->state, NV50_DISPS_AVAIL);
    CHECK(n->bios_ok);
    CHECK_EQ(n->port[0].dac_outp, 0); CHECK_EQ(n->port[0].tmds_outp, 1); CHECK_EQ(n->port[0].i2c, 0);
    CHECK_EQ(n->port[1].dac_outp, 2); CHECK_EQ(n->port[1].tmds_outp, 3); CHECK_EQ(n->port[1].i2c, 1);
    CHECK_EQ(n->port[0].screen, NV50_SCREEN_DIGITAL);
    CHECK_EQ(n->port[1].screen, NV50_SCREEN_ANALOG);
    CHECK(strcmp(n->port[0].name, "HJW HD TO USB") == 0);
    CHECK(strcmp(n->port[1].name, "ENC EV2436W") == 0);
    CHECK_EQ(n->screens, 2);
    CHECK(!n->blind);
    CHECK_EQ(n->port[0].load, NV50_DACLOAD_NORESULT);
    CHECK_EQ(fake_reg(0x61a80c), 0);                     /* the test word cleared after the sense */
    CHECK(fake_reg_writes(0x61a80c) >= 2);
    CHECK_EQ(fake_reg(0x61a804) & 0x00550000, 0x00550000);   /* DAC1's not-attached state powered off again */
    CHECK_EQ(list->count, 21);
    /* the capture card as primary: every size fits, at its 60 Hz only */
    for (i = 0; i < list->count; i++) {
        CHECK(list->modes[i].flags & NV50_MODEF_FITS);
        CHECK_EQ(list->modes[i].refresh, 60);
        CHECK_EQ(list->modes[i].refresh_mask, 1u << 1);
    }
    CHECK(nv50_native_avail(&core));
    CHECK(!nv50_native_up(&core));
    CHECK(core.disp == NULL);                            /* the probe does not touch the engine */
    nv50_core_get_info(&core, &info);
    CHECK(info.core_flags & NV50_COREF_NATIVE_DISP);
    CHECK_EQ(info.disp_state, NV50_DISPS_AVAIL);
    CHECK_EQ(info.disp_screens, 3);
    CHECK_EQ(info.disp_heads, 0);
    CHECK_EQ(info.disp_primary, 0);
    CHECK_EQ(info.disp_outp, 0xffffffffu);
    /* the EIZO as primary: the DMT rates inside 55-76 Hz / 31-81 kHz, no
     * GTF (it does not declare it) */
    {
        struct nv50_mode_list_in li;
        li.primary = 2; li.reserved = 0;
        CHECK_EQ(nv50_mode_list(&core, &li, list), NV50_OK);
        CHECK_EQ(list->modes[2].width, 640);
        CHECK_EQ(list->modes[2].refresh_mask, (1u << 1) | (1u << 4) | (1u << 5));          /* 60 72 75 */
        CHECK_EQ(list->modes[5].refresh_mask, (1u << 0) | (1u << 1) | (1u << 4) | (1u << 5)); /* 800x600: 56 60 72 75 */
        CHECK_EQ(list->modes[8].refresh_mask, (1u << 1) | (1u << 3) | (1u << 5));          /* 1024x768: 60 70 75 */
        CHECK_EQ(list->modes[11].refresh_mask, (1u << 1) | (1u << 5));                     /* 1280x1024: 60 75 */
        CHECK_EQ(list->modes[14].refresh_mask, 1u << 1);                                   /* 1600x1200: 60 */
        CHECK_EQ(list->modes[20].refresh_mask, 1u << 1);                                   /* 1920x1200: 60 */
        for (i = 0; i < list->count; i++) {
            CHECK(list->modes[i].flags & NV50_MODEF_FITS);
            CHECK_EQ(list->modes[i].refresh, 60);
        }
    }
    {
        struct nv50_disp_ports_out po;
        CHECK_EQ(nv50_disp_ports(&core, &po), NV50_OK);
        CHECK_EQ(po.screens, 2); CHECK_EQ(po.blind, 0); CHECK_EQ(po.primary, 0); CHECK_EQ(po.sec_why, NV50_SEC_NOTSET);
        CHECK_EQ(po.port[0].screen, NV50_SCREEN_DIGITAL); CHECK_EQ(po.port[0].edid, 1);
        CHECK_EQ(po.port[0].pref_width, 1920); CHECK_EQ(po.port[0].pref_refresh, 60);
        CHECK_EQ(po.port[0].head, 0xffffffffu);
        CHECK(strcmp((const char *)po.port[1].name, "ENC EV2436W") == 0);
        CHECK_EQ(po.port[1].dcb_dac, 2); CHECK_EQ(po.port[1].pref_height, 1200);
    }

    /* ---- bad requests before anything is touched ---- */
    memset(&in, 0, sizeof in);
    in.id = 99;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_INVAL);
    in.id = 8; in.scale1 = 7;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_INVAL);
    in.scale1 = 0; in.flags = 1;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_INVAL);
    in.flags = 0; in.primary = 0; in.scale3 = 4;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_INVAL);
    in.scale3 = 0; in.primary = 4;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_INVAL);
    in.primary = 0; in.secondary = 2;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_INVAL);
    CHECK(core.disp == NULL);

    /* ---- 1024x768x32 on the capture card (primary 1, port 1's scaling
     * aspect): the engine init with the VBIOS handover, then the set ---- */
    fake_armed_1080p();
    memset(&in, 0, sizeof in);
    in.id = 8;
    in.primary = 1;
    in.scale1 = NV50_SCALE_ASPECT;
    r = nv50_mode_set(&core, &in, &out);
    CHECK_EQ(r, NV50_OK);
    d = core.disp;
    CHECK(d != NULL);
    if (!d) { free(list); return; }
    CHECK(d->vbios_handover);
    CHECK_EQ(d->vbios_610010, 1);
    inst_addr = d->mem.inst.addr;
    first_cur = d->core.cur;                             /* SET_CONTEXT_DMA_NOTIFIER, the mode, UPDATE */
    CHECK(core.disp_mem == d);
    CHECK_EQ(fake_reg(0x6194e8) & 1, 0);                /* the handshake cleared bit 0 */
    CHECK_EQ(fake_reg(0x610010), (u32)(d->mem.inst.addr >> 8) | 9);
    CHECK_EQ(fake_reg(0x61002c), 0x370);
    CHECK_EQ(n->state, NV50_DISPS_UP);
    CHECK_EQ(n->inits, 1); CHECK_EQ(n->sets, 1);
    CHECK(nv50_native_up(&core));
    CHECK_EQ(out.primary, 1); CHECK_EQ(out.refresh, 60); CHECK_EQ(out.secondary, 0); CHECK_EQ(out.sec_why, NV50_SEC_OFF);
    CHECK(out.flags & NV50_MODEF_FITS);
    CHECK(n->head[0].on); CHECK(!n->head[1].on);
    CHECK_EQ(n->head[0].port, 0); CHECK_EQ(n->head[0].outps, 1u << 1);
    CHECK_EQ(out.fb_offset, NV50_NATIVE_FB_OFFSET);          /* API 5: above the VBIOS's VRAM */
    CHECK_EQ(out.fb_pitch, 4096);
    CHECK_EQ(out.width, 1024); CHECK_EQ(out.height, 768); CHECK_EQ(out.bpp, 32);
    CHECK(out.flags & NV50_MODEF_NATIVE);
    CHECK_EQ(out.out_width, 1920); CHECK_EQ(out.out_height, 1080);
    CHECK_EQ(out.view_width, 1440); CHECK_EQ(out.view_height, 1080);
    CHECK_EQ(core.fb_pitch, 4096); CHECK_EQ(core.fb_width, 1024); CHECK_EQ(core.fb_height, 768); CHECK_EQ(core.fb_bpp, 32);
    CHECK_EQ(core.fb_offset, NV50_NATIVE_FB_OFFSET);
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.disp_state, NV50_DISPS_UP);
    CHECK_EQ(info.disp_heads, 1); CHECK_EQ(info.disp_primary, 1); CHECK_EQ(info.disp_secondary, 0);
    CHECK_EQ(info.disp_refresh, 60); CHECK_EQ(info.disp_outp, 1);
    CHECK_EQ(info.disp_out_width, 1920); CHECK_EQ(info.disp_out_height, 1080);
    CHECK_EQ(info.fb_pitch, 4096);
    CHECK_EQ(info.fb_offset, NV50_NATIVE_FB_OFFSET);         /* what nv50.drv and the HAL read */
    CHECK(info.fb_offset >= core.vram_rsvd_head);            /* rule 6 */
    CHECK(info.fb_offset + 4096 * 768 <= core.bar1_ident);
    /* SCREEN_GET/SET (api.h, opengl-plan G4): the set took FOREGROUND away
     * until nv50.drv reports, and a report is taken only as the mode up.
     * The window is not mapped here (no BAR VMs), so GET holds FOREGROUND
     * back: test_screen.c checks that half */
    {
        struct nv50_screen sc;
        u32 g;
        nv50_screen_get(&core, &sc);
        CHECK(sc.flags & NV50_SCREENF_NATIVE);
        CHECK(!(sc.flags & NV50_SCREENF_FOREGROUND));
        g = sc.gen;
        CHECK(g >= 1);
        memset(&sc, 0, sizeof sc);
        sc.flags = NV50_SCREENF_FOREGROUND;
        sc.width = 1024; sc.height = 768; sc.bpp = 32; sc.pitch = 4096; sc.fb_offset = 0;
        CHECK_EQ(nv50_screen_set(&core, &sc), NV50_ERR_INVAL);  /* the VBE path's base: not the mode up */
        sc.fb_offset = NV50_NATIVE_FB_OFFSET; sc.pitch = 4352;
        CHECK_EQ(nv50_screen_set(&core, &sc), NV50_ERR_INVAL);  /* another pitch */
        sc.pitch = 4096; sc.bpp = 16;
        CHECK_EQ(nv50_screen_set(&core, &sc), NV50_ERR_INVAL);  /* another depth */
        sc.bpp = 32;
        CHECK_EQ(nv50_screen_set(&core, &sc), NV50_OK);
        CHECK_EQ(core.screen.flags, NV50_SCREENF_FOREGROUND);   /* taken */
        nv50_screen_get(&core, &sc);
        CHECK_EQ(sc.gen, g + 4);
        CHECK_EQ(sc.flags, NV50_SCREENF_NATIVE);                /* held back: no window */
    }
    /* the pushed surface: OFFSET 1 MiB, SIZE 1024x768, STORAGE pitch 4096, A8R8G8B8, LUT off, bounds BPP_32 */
    push = d->core.push->vram_offset;
    for (p = 0; p < NV50_EVO_PUSH_MAX; p++) if (bar1_32(push + p * 4) == nv50_evo_hdr(0x0860, 1)) break;
    CHECK(p < NV50_EVO_PUSH_MAX);
    CHECK_EQ(bar1_32(push + (p + 1) * 4), NV50_NATIVE_FB_OFFSET >> 8);
    CHECK_EQ(bar1_32(push + (p + 2) * 4), nv50_evo_hdr(0x0868, 4));
    CHECK_EQ(bar1_32(push + (p + 3) * 4), 0x03000400);
    CHECK_EQ(bar1_32(push + (p + 4) * 4), 0x00101000);
    CHECK_EQ(bar1_32(push + (p + 5) * 4), 0x0000cf00);
    CHECK_EQ(bar1_32(push + (p + 9) * 4), nv50_evo_hdr(0x0840, 2));
    CHECK_EQ(bar1_32(push + (p + 10) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 12) * 4), nv50_evo_hdr(0x085c, 1));   /* LUT ctxdma off (827d) */
    CHECK_EQ(bar1_32(push + (p + 13) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 14) * 4), nv50_evo_hdr(0x0900, 1));
    CHECK_EQ(bar1_32(push + (p + 15) * 4), 0x00000301);
    /* the view: 1024x768 in, 1440x1080 out */
    for (p = 0; p < NV50_EVO_PUSH_MAX; p++) if (bar1_32(push + p * 4) == nv50_evo_hdr(0x08c8, 1)) break;
    CHECK_EQ(bar1_32(push + (p + 1) * 4), 0x03000400);
    CHECK_EQ(bar1_32(push + (p + 2) * 4), nv50_evo_hdr(0x08d8, 2));
    CHECK_EQ(bar1_32(push + (p + 3) * 4), 0x043805a0);
    nv50_core_get_info(&core, &info);

    /* ---- the EIZO as primary (port 2, analog): the desktop mode's own
     * DMT timing at the refresh asked, DAC2 (DCB 2) on head 0 with the
     * polarity, SOR0 (armed on the head by the fake) detached; 85 Hz is
     * above its 76 Hz: the nearest rate below that fits, 75 ---- */
    fake_set_reg(0x610b6c, 0x00000001);                  /* DAC2 armed to head 0 after the UPDATE */
    fake_set_reg(0x610ad4, 78750 | (2u << 22));
    fake_set_reg(0x610afc, 800u << 16 | 1312);
    in.primary = 2;
    in.refresh = 85;
    p = d->core.cur;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 2); CHECK_EQ(out.refresh, 75);
    CHECK_EQ(out.out_width, 1024); CHECK_EQ(out.out_height, 768);
    CHECK_EQ(out.view_width, 1024); CHECK_EQ(out.view_height, 768);   /* analog: 1:1, never scaled */
    CHECK_EQ(n->head[0].t.clock, 78750); CHECK(!n->head[0].t.nhsync); CHECK(!n->head[0].t.nvsync);
    CHECK_EQ(n->head[0].port, 1); CHECK_EQ(n->head[0].outps, 1u << 2);
    CHECK_EQ(n->inits, 1);                               /* no re-init for another port */
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0500, 2)) break;
    CHECK(i < d->core.cur);
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0x00000001);  /* OWNER HEAD0, RGB_CRT */
    CHECK_EQ(bar1_32(push + (i + 2) * 4), 0x00000000);  /* DMT 1024x768@75: both syncs positive */
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0600, 1)) break;
    CHECK(i < d->core.cur);
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0);           /* SOR0 OWNER NONE */
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0810, 7)) break;
    CHECK_EQ(bar1_32(push + (i + 2) * 4), 800u << 16 | 1312);     /* RASTER_SIZE: the DMT raster */
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.disp_primary, 2); CHECK_EQ(info.disp_refresh, 75); CHECK_EQ(info.disp_outp, 2);
    CHECK_EQ(info.disp_out_width, 1024); CHECK_EQ(info.disp_out_height, 768);
    /* Display Properties' "optimal": the rate the EDID prefers, 60 (its
     * preferred timing is 1920x1200 at 60; 75 fits too but an LCD on VGA
     * wants 60, owner 2026-11-09); and the default */
    fake_set_reg(0x610ad4, 65000 | (2u << 22));
    fake_set_reg(0x610afc, 806u << 16 | 1344);
    in.refresh = NV50_REFRESH_OPTIMAL;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.refresh, 60);
    CHECK_EQ(n->head[0].t.clock, 65000);
    in.refresh = 0;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.refresh, 60);
    CHECK_EQ(n->head[0].t.clock, 65000); CHECK(n->head[0].t.nhsync); CHECK(n->head[0].t.nvsync);
    CHECK_EQ(out.sec_why, NV50_SEC_OFF);

    /* ---- clone on two heads (the display policy's secondary): the
     * capture card on head 0 (1080p, aspect), the EIZO on head 1 at
     * 1024x768 at the rate its EDID prefers (DMT 60 Hz: its preferred
     * timing is 1920x1200 at 60; the owner's report of 2026-11-09 was 75),
     * DAC2 owned by head 1; both heads' methods in one UPDATE, the same
     * surface ---- */
    fake_armed_1080p();
    fake_set_reg(0x610b6c, 0x00000002);                  /* DAC2 armed to head 1 */
    fake_set_reg(0x611014, 65000 | (2u << 22));          /* head 1's armed clock and raster (+0x540) */
    fake_set_reg(0x61103c, 806u << 16 | 1344);
    in.primary = 1;
    in.secondary = 1;
    in.refresh = 0;
    p = d->core.cur;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 1); CHECK_EQ(out.refresh, 60);
    CHECK_EQ(out.secondary, 2); CHECK_EQ(out.sec_why, NV50_SEC_UP);
    CHECK_EQ(out.sec_width, 1024); CHECK_EQ(out.sec_height, 768); CHECK_EQ(out.sec_refresh, 60);
    CHECK(n->head[1].on); CHECK_EQ(n->head[1].port, 1); CHECK_EQ(n->head[1].outps, 1u << 2);
    CHECK_EQ(n->head[1].view.ow, 1024);                  /* analog: 1:1 */
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0500, 2)) break;
    CHECK(i < d->core.cur);
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0x00000002);  /* DAC2: OWNER HEAD1, RGB_CRT */
    CHECK_EQ(bar1_32(push + (i + 2) * 4), 0x00000003);  /* DMT 1024x768@60: -- */
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0600, 1)) break;
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0x00000101);  /* SOR0: head 0 */
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0c10, 7)) break;
    CHECK(i < d->core.cur);
    CHECK_EQ(bar1_32(push + (i + 2) * 4), 806u << 16 | 1344);     /* head 1's RASTER_SIZE */
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0c60, 1)) break;
    CHECK(i < d->core.cur);
    CHECK_EQ(bar1_32(push + (i + 1) * 4), NV50_NATIVE_FB_OFFSET >> 8);   /* the same framebuffer */
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0080, 2)) break;
    CHECK_EQ(i + 3, d->core.cur);                        /* one UPDATE, at the end */
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.disp_heads, 3); CHECK_EQ(info.disp_primary, 1); CHECK_EQ(info.disp_secondary, 2);
    CHECK_EQ(info.curs_heads, 2);                        /* both cursor channels up */
    CHECK(d->curs1.init);
    {
        struct nv50_disp_ports_out po;
        CHECK_EQ(nv50_disp_ports(&core, &po), NV50_OK);
        CHECK_EQ(po.primary, 1); CHECK_EQ(po.secondary, 2); CHECK_EQ(po.sec_why, NV50_SEC_UP);
        CHECK_EQ(po.port[0].head, 0); CHECK_EQ(po.port[1].head, 1);
        CHECK_EQ(po.port[1].width, 1024); CHECK_EQ(po.port[1].refresh, 60);
    }
    /* the flip goes to both heads in one UPDATE; the status follows head 0 */
    p = d->core.cur;
    CHECK_EQ(nv50_scanout_base(&core, NV50_NATIVE_FB_OFFSET, NV_FALSE), NV50_OK);
    CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x0860, 1));
    CHECK_EQ(bar1_32(push + (p + 2) * 4), nv50_evo_hdr(0x0c60, 1));
    CHECK_EQ(bar1_32(push + (p + 4) * 4), nv50_evo_hdr(0x0080, 2));
    CHECK_EQ(nv50_scanout_status(&core, &st), NV50_OK);
    CHECK_EQ(st.head, 0); CHECK_EQ(st.total, 1125);
    /* DISP_IDENTIFY: each head points at its own picture of its port's
     * number (one UPDATE), the desktop again on off and on a flip */
    p = d->core.cur;
    CHECK_EQ(nv50_disp_identify(&core, 1), NV50_OK);
    CHECK(n->ident_on);
    CHECK(n->ident_bo[0] != NULL && n->ident_bo[1] != NULL);
    if (n->ident_bo[0] && n->ident_bo[1]) {
        u32 w;
        CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x0860, 1));
        CHECK_EQ(bar1_32(push + (p + 1) * 4), (u32)(n->ident_bo[0]->vram_offset >> 8));
        CHECK_EQ(bar1_32(push + (p + 2) * 4), nv50_evo_hdr(0x0c60, 1));
        CHECK_EQ(bar1_32(push + (p + 3) * 4), (u32)(n->ident_bo[1]->vram_offset >> 8));
        CHECK_EQ(bar1_32(push + (p + 4) * 4), nv50_evo_hdr(0x0080, 2));
        CHECK(n->ident_bo[0]->vram_offset >= core.vram_rsvd_head);
        memcpy(&w, (const u8 *)n->ident_bo[0]->cpu, 4);
        CHECK_EQ(w, 0xff303030u);                        /* the dark grey ground */
        /* the "1" on head 0 (port 1): its stem, cell (2, 3) of the 5x7 glyph */
        {
            u32 cell = 768 * 6 / 10 / 7, x0 = (1024 - 5 * cell) / 2, y0 = (768 - 7 * cell) / 2;
            memcpy(&w, (const u8 *)n->ident_bo[0]->cpu + (y0 + 3 * cell + cell / 2) * 4096 + (x0 + 2 * cell + cell / 2) * 4, 4);
            CHECK_EQ(w, 0xffffffffu);
            /* the "2" on head 1 (port 2): its bottom bar, row 6 */
            memcpy(&w, (const u8 *)n->ident_bo[1]->cpu + (y0 + 6 * cell + cell / 2) * 4096 + (x0 + 0 * cell + cell / 2) * 4, 4);
            CHECK_EQ(w, 0xffffffffu);
            memcpy(&w, (const u8 *)n->ident_bo[0]->cpu + (y0 + 6 * cell + cell / 2) * 4096 + (x0 + 0 * cell + cell / 2) * 4, 4);
            CHECK_EQ(w, 0xff303030u);                    /* not in the "1" */
        }
    }
    p = d->core.cur;
    CHECK_EQ(nv50_disp_identify(&core, 0), NV50_OK);
    CHECK(!n->ident_on);
    CHECK_EQ(bar1_32(push + (p + 1) * 4), n->scan_base >> 8);
    CHECK_EQ(bar1_32(push + (p + 3) * 4), n->scan_base >> 8);
    p = d->core.cur;
    CHECK_EQ(nv50_disp_identify(&core, 0), NV50_OK);    /* off again: nothing */
    CHECK_EQ(d->core.cur, p);
    CHECK_EQ(nv50_disp_identify(&core, 1), NV50_OK);
    CHECK_EQ(nv50_scanout_base(&core, NV50_NATIVE_FB_OFFSET, NV_FALSE), NV50_OK);
    CHECK(!n->ident_on);                                 /* a flip ends it */
    /* the cursor to both channels */
    CHECK_EQ(nv50_cursor_move(&core, 10, 20), NV50_OK);
    CHECK_EQ(fake_reg(0x647084), (20u << 16) | 10u);
    CHECK_EQ(fake_reg(0x648084), (20u << 16) | 10u);
    n->curs_pos_known = NV_FALSE;

    /* the EIZO primary (60 Hz, the default), the capture card on head 1 at
     * its 1080p with port 1's scaling (aspect) */
    fake_set_reg(0x610b6c, 0x00000001);                  /* DAC2 on head 0 */
    fake_set_reg(0x610b74, 0x00000102);                  /* SOR0 on head 1 */
    fake_set_reg(0x610ad4, 65000 | (2u << 22));
    fake_set_reg(0x610afc, 806u << 16 | 1344);
    fake_set_reg(0x611014, 148500 | (2u << 22));
    fake_set_reg(0x61103c, 0x04650898);
    in.primary = 2;
    p = d->core.cur;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 2); CHECK_EQ(out.refresh, 60); CHECK_EQ(out.out_width, 1024);
    CHECK_EQ(out.secondary, 1); CHECK_EQ(out.sec_width, 1920); CHECK_EQ(out.sec_refresh, 60);
    CHECK_EQ(n->head[1].scale, NV50_SCALE_ASPECT);
    CHECK_EQ(n->head[1].view.ow, 1440);
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0600, 1)) break;
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0x00000102);  /* SOR0: head 1, TMDS A */
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0500, 2)) break;
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0x00000001);  /* DAC2: head 0 */
    CHECK_EQ(bar1_32(push + (i + 2) * 4), 0x00000003);  /* DMT 1024x768@60: -- */
    /* a mode the second screen cannot take keeps it off; the primary is up */
    in.secondary = 1;

    /* ---- back to the capture card alone for the rest: head 1 cleared
     * (no surface, cursor and LUT off), DAC2 detached ---- */
    fake_armed_1080p();
    fake_set_reg(0x610b6c, 0);                           /* detached after the UPDATE */
    in.primary = 1;
    in.secondary = 0;
    p = d->core.cur;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 1); CHECK_EQ(out.secondary, 0); CHECK_EQ(out.sec_why, NV50_SEC_OFF);
    CHECK(!n->head[1].on);
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0500, 1)) break;
    CHECK(i < d->core.cur);
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0);
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0c74, 1)) break;
    CHECK(i < d->core.cur);
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0);           /* head 1's ISO ctxdma: none */
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.disp_heads, 1); CHECK_EQ(info.curs_heads, 1);
    CHECK_EQ(n->sets, 7);
    CHECK(n->ident_bo[0] == NULL && n->ident_bo[1] == NULL);    /* freed by the mode set */

    /* ---- the mode set pushed the cursor off (no shape yet), the cursor
     * channel is up and GET_INFO maps its user page ---- */
    for (p = 0; p < NV50_EVO_PUSH_MAX; p++) if (bar1_32(push + p * 4) == nv50_evo_hdr(0x0880, 1)) break;
    CHECK(p < NV50_EVO_PUSH_MAX);
    CHECK_EQ(bar1_32(push + (p + 1) * 4), 0x05000000);
    CHECK(d->curs.init);
    CHECK_EQ(fake_reg(0x610270), 0x00010001);
    CHECK_EQ(info.curs_lin, (u32)(uptr)core.bar0.cpu + 0x647000);

    /* ---- CURSOR_SET: a 32x32 mono shape (a black 4x4 block at 2,2 with
     * an inverting pixel at 10,10, hot spot 1,1) into the first image of
     * the cursor BO (our VRAM, rule 6), shown by XOR composition; the
     * position through the channel, the hot spot subtracted ---- */
    memset(&ci, 0, sizeof ci);
    ci.width = ci.height = 32; ci.and_pitch = 4; ci.xor_bpp = 1; ci.bits_size = 256;
    ci.hot_x = 1; ci.hot_y = 1;
    memset(cbits, 0xff, 128); memset(cbits + 128, 0, 128);
    for (i = 2; i < 6; i++) cbits[i * 4 + 0] &= 0xc3;             /* AND 0 at columns 2..5 of rows 2..5 */
    cbits[128 + 10 * 4 + 1] |= 0x20;                               /* XOR 1 at column 10 of row 10 (AND 1: inverting) */
    CHECK_EQ(nv50_cursor_set(&core, &ci, cbits, &co), NV50_OK);
    CHECK_EQ(co.mode, NV50_CURSOR_HW);
    CHECK_EQ(co.comp, NV50_CURSOR_COMP_XOR);
    CHECK_EQ(co.size, 64);
    CHECK(n->curs_bo != NULL);
    if (n->curs_bo) {
        u32 w;
        curs = n->curs_bo->vram_offset;
        CHECK(curs >= core.vram_rsvd_head);
        CHECK(curs + 2 * NV50_CURS_IMAGE_BYTES <= core.vram_size - core.vram_rsvd_tail);
        CHECK_EQ(curs & 0xff, 0);
        CHECK_EQ(n->curs_half, 1);                               /* the first shape went into the second image */
        memcpy(&w, (const u8 *)n->curs_bo->cpu + NV50_CURS_IMAGE_BYTES + (2 * 64 + 2) * 4, 4);
        CHECK_EQ(w, 0xff000000u);
        memcpy(&w, (const u8 *)n->curs_bo->cpu + NV50_CURS_IMAGE_BYTES + (10 * 64 + 10) * 4, 4);
        CHECK_EQ(w, 0x00ffffffu);
        memcpy(&w, (const u8 *)n->curs_bo->cpu + NV50_CURS_IMAGE_BYTES + (0 * 64 + 0) * 4, 4);
        CHECK_EQ(w, 0);
        for (p = 0; p < NV50_EVO_PUSH_MAX; p++) if (bar1_32(push + p * 4) == nv50_evo_hdr(0x0880, 1) && bar1_32(push + (p + 1) * 4) == 0xa5000000u) break;
        CHECK(p < NV50_EVO_PUSH_MAX);
        CHECK_EQ(bar1_32(push + (p + 3) * 4), (u32)((curs + NV50_CURS_IMAGE_BYTES) >> 8));
        CHECK_EQ(bar1_32(push + (p + 5) * 4), NV50_DISP_HANDLE_VRAM);
        CHECK_EQ(bar1_32(push + (p + 6) * 4), nv50_evo_hdr(0x0080, 2));
    }
    CHECK(n->hwcur.enable);
    CHECK_EQ(n->curs_sets, 1);
    CHECK_EQ(nv50_cursor_move(&core, 100, 50), NV50_OK);
    CHECK_EQ(fake_reg(0x647084), (49u << 16) | 99u);             /* hot spot 1,1 subtracted */
    CHECK_EQ(nv50_cursor_move(&core, 0, 0), NV50_OK);
    CHECK_EQ(fake_reg(0x647084), 0xffffffffu);                   /* -1, -1 */
    CHECK_EQ(n->curs_moves, 3);
    /* a second shape goes into the other image; the position is re-sent
     * with its hot spot */
    ci.hot_x = 3; ci.hot_y = 7;
    CHECK_EQ(nv50_cursor_set(&core, &ci, cbits, &co), NV50_OK);
    CHECK_EQ(co.mode, NV50_CURSOR_HW);
    CHECK_EQ(n->curs_half, 0);
    CHECK_EQ(fake_reg(0x647084), (((u32)-7 & 0xffffu) << 16) | ((u32)-3 & 0xffffu));
    /* too large: the DIB engine's; the hardware cursor goes off */
    ci.width = 65; ci.and_pitch = 9; ci.bits_size = 9 * 32 * 2;
    CHECK_EQ(nv50_cursor_set(&core, &ci, cbits, &co), NV50_OK);
    CHECK_EQ(co.mode, NV50_CURSOR_SOFT); CHECK_EQ(co.reason, NV50_CURSOR_WHY_SIZE);
    CHECK(!n->hwcur.enable);
    /* hide, and show again */
    ci.flags = NV50_CURSORF_HIDE;
    CHECK_EQ(nv50_cursor_set(&core, &ci, NULL, &co), NV50_OK);
    CHECK_EQ(co.mode, NV50_CURSOR_OFF);
    ci.flags = 0; ci.width = 32; ci.and_pitch = 4; ci.bits_size = 256;
    CHECK_EQ(nv50_cursor_set(&core, &ci, cbits, &co), NV50_OK);
    CHECK_EQ(co.mode, NV50_CURSOR_HW);
    CHECK(n->hwcur.enable);
    CHECK_EQ(n->curs_sets, 5);

    /* ---- SCANOUT_STATUS: the sink's raster, the desktop's rows ---- */
    CHECK_EQ(nv50_scanout_status(&core, &st), NV50_OK);
    CHECK_EQ(st.head, 0);
    CHECK_EQ(st.line, 500);
    CHECK_EQ(st.total, 1125);
    CHECK_EQ(st.active_first, 41); CHECK_EQ(st.active_end, 1121); CHECK_EQ(st.sync_end, 4);
    CHECK_EQ(st.take_line, 1121);
    CHECK_EQ(st.base, NV50_NATIVE_FB_OFFSET);
    CHECK_EQ(st.pic_first, 41); CHECK_EQ(st.pic_lines, 1080); CHECK_EQ(st.src_lines, 768);
    CHECK(st.frame_us > 16600 && st.frame_us < 16700);

    /* ---- SCANOUT_BASE: HEAD_SET_OFFSET + UPDATE, 256-byte aligned, from
     * the framebuffer's base up (a flip chain's back buffer) ---- */
    p = d->core.cur;
    CHECK_EQ(nv50_scanout_base(&core, 0x00400000, NV_FALSE), NV50_OK);
    CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x0860, 1));
    CHECK_EQ(bar1_32(push + (p + 1) * 4), 0x00400000 >> 8);
    CHECK_EQ(bar1_32(push + (p + 2) * 4), nv50_evo_hdr(0x0080, 2));
    CHECK_EQ(bar1_32(push + (p + 3) * 4), 0);
    CHECK_EQ(d->core.cur, p + 5);
    CHECK_EQ(fake_reg(0x640000), (p + 5) << 2);
    CHECK_EQ(nv50_scanout_status(&core, &st), NV50_OK);
    CHECK_EQ(st.base, 0x00400000);
    CHECK_EQ(nv50_scanout_base(&core, 0x00400080, NV_FALSE), NV50_ERR_INVAL);     /* not 256-aligned */
    CHECK_EQ(nv50_scanout_base(&core, 0x00400000, NV_TRUE), NV50_ERR_INVAL);      /* wait_vblank */
    CHECK_EQ(nv50_scanout_base(&core, (u32)core.bar1_ident, NV_FALSE), NV50_ERR_INVAL);
    CHECK_EQ(nv50_scanout_base(&core, 0, NV_FALSE), NV50_ERR_INVAL);              /* below the base: the VBIOS's VRAM */
    CHECK_EQ(nv50_scanout_base(&core, NV50_NATIVE_FB_OFFSET - 0x100, NV_FALSE), NV50_ERR_INVAL);
    CHECK_EQ(nv50_scanout_base(&core, NV50_NATIVE_FB_OFFSET, NV_FALSE), NV50_OK); /* the front buffer */
    CHECK_EQ(d->core.cur, p + 10);
    p = d->core.cur;
    /* a 1920x1200x32 chain's third buffer (1 MiB + 2 x 9024 KiB, above
     * 16 MiB) and the last start inside the 32 MiB window */
    CHECK_EQ(nv50_scanout_base(&core, NV50_NATIVE_FB_OFFSET + 2 * 0x8d0000u, NV_FALSE), NV50_OK);
    CHECK_EQ(bar1_32(push + (p + 1) * 4), (NV50_NATIVE_FB_OFFSET + 2 * 0x8d0000u) >> 8);
    CHECK_EQ(nv50_scanout_base(&core, (u32)core.bar1_ident - 0x100, NV_FALSE), NV50_OK);
    CHECK_EQ(bar1_32(push + (p + 6) * 4), ((u32)core.bar1_ident - 0x100) >> 8);
    CHECK_EQ(nv50_scanout_status(&core, &st), NV50_OK);
    CHECK_EQ(st.base, (u32)core.bar1_ident - 0x100);
    CHECK_EQ(nv50_scanout_base(&core, NV50_NATIVE_FB_OFFSET, NV_FALSE), NV50_OK);
    CHECK_EQ(d->core.cur, p + 15);
    p = d->core.cur;
    /* a palette in a direct-colour mode is kept, nothing pushed */
    for (i = 0; i < 256; i++) rgb[i] = i << 16 | (255 - i) << 8 | 0x40;
    CHECK_EQ(nv50_palette_set(&core, 0, 256, rgb), NV50_OK);
    CHECK_EQ(d->core.cur, p);
    CHECK(n->lut == NULL);

    /* ---- 1024x768x8: the LUT allocated and both tables filled from the
     * palette set above, I8 format, LUT on, bounds BPP_8 ---- */
    in.id = 6;
    in.scale1 = NV50_SCALE_FULL;
    p = d->core.cur;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(n->inits, 1); CHECK_EQ(n->sets, 8);        /* the engine stays up across mode changes */
    CHECK_EQ(out.fb_pitch, 1024); CHECK_EQ(out.bpp, 8);
    CHECK(out.flags & NV50_MODEF_PALETTE);
    CHECK_EQ(out.view_width, 1920); CHECK_EQ(out.view_height, 1080);
    CHECK(n->lut != NULL);
    if (!n->lut) { free(list); return; }
    lut = n->lut->vram_offset;
    CHECK_EQ(lut & 0xff, 0);
    CHECK(lut >= core.vram_rsvd_head);
    CHECK_EQ(lut16(n, 1 * 8 + 0), 1u << 6);          /* entry 1: R 1, G 254, B 0x40, each << 6 */
    CHECK_EQ(lut16(n, 1 * 8 + 2), 254u << 6);
    CHECK_EQ(lut16(n, 1 * 8 + 4), 0x40u << 6);
    CHECK_EQ(lut16(n, 1 * 8 + 6), 0);
    CHECK_EQ(lut16(n, 256 * 8 + 0), 255u << 6);      /* entry 256 repeats 255 */
    CHECK_EQ(lut16(n, 256 * 8 + 2), 0);
    CHECK_EQ(lut16(n, 0x1000 + 1 * 8 + 0), 1u << 6); /* the second table too */
    for (; p < NV50_EVO_PUSH_MAX; p++) if (bar1_32(push + p * 4) == nv50_evo_hdr(0x0868, 4)) break;
    CHECK(p < NV50_EVO_PUSH_MAX);
    CHECK_EQ(bar1_32(push + (p + 2) * 4), 0x00100400);   /* pitch 1024 */
    CHECK_EQ(bar1_32(push + (p + 3) * 4), 0x00001e00);   /* I8 */
    CHECK_EQ(bar1_32(push + (p + 7) * 4), nv50_evo_hdr(0x0840, 2));
    CHECK_EQ(bar1_32(push + (p + 8) * 4), 0x80000000);   /* LUT enable, LORES */
    CHECK_EQ(bar1_32(push + (p + 9) * 4), (u32)(lut >> 8));
    CHECK_EQ(bar1_32(push + (p + 10) * 4), nv50_evo_hdr(0x085c, 1));
    CHECK_EQ(bar1_32(push + (p + 11) * 4), 0xf0000001);  /* LUT ctxdma: the VRAM handle (827d) */
    CHECK_EQ(bar1_32(push + (p + 12) * 4), nv50_evo_hdr(0x0900, 1));
    CHECK_EQ(bar1_32(push + (p + 13) * 4), 0x00000001);  /* USABLE, BPP_8 */
    CHECK_EQ(nv50_scanout_status(&core, &st), NV50_OK);
    CHECK_EQ(st.pic_first, 41); CHECK_EQ(st.pic_lines, 1080); CHECK_EQ(st.src_lines, 768);
    CHECK_EQ(st.base, NV50_NATIVE_FB_OFFSET);             /* a mode set starts at the base again */

    /* ---- PALETTE_SET in 8 bpp: the other table written, the head pointed
     * at it with an UPDATE ---- */
    p = d->core.cur;
    for (i = 0; i < 16; i++) rgb[i] = 0x00123456;
    CHECK_EQ(nv50_palette_set(&core, 16, 16, rgb), NV50_OK);
    CHECK_EQ(n->lut_half, 1);
    CHECK_EQ(lut16(n, 0x1000 + 20 * 8 + 0), 0x12u << 6);
    CHECK_EQ(lut16(n, 0x1000 + 20 * 8 + 2), 0x34u << 6);
    CHECK_EQ(lut16(n, 0x1000 + 20 * 8 + 4), 0x56u << 6);
    CHECK_EQ(lut16(n, 0x1000 + 1 * 8 + 0), 1u << 6);  /* the rest kept */
    CHECK_EQ(lut16(n, 20 * 8 + 0), 20u << 6);         /* the table on show untouched */
    CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x0840, 2));
    CHECK_EQ(bar1_32(push + (p + 1) * 4), 0x80000000);
    CHECK_EQ(bar1_32(push + (p + 2) * 4), (u32)((lut + 0x1000) >> 8));
    CHECK_EQ(bar1_32(push + (p + 3) * 4), nv50_evo_hdr(0x085c, 1));
    CHECK_EQ(bar1_32(push + (p + 4) * 4), 0xf0000001);
    CHECK_EQ(bar1_32(push + (p + 5) * 4), nv50_evo_hdr(0x0080, 2));
    CHECK_EQ(d->core.cur, p + 8);
    CHECK_EQ(nv50_palette_set(&core, 250, 7, rgb), NV50_ERR_INVAL);
    CHECK_EQ(nv50_palette_set(&core, 0, 256, rgb), NV50_OK);
    CHECK_EQ(n->lut_half, 0);

    /* ---- GAMMA_SET in 8 bpp: the palette through the ramp (entry p =
     * ramp[palette[p]] per colour, 11 bits << 3) into the other table,
     * LORES as before; GET and the LUT readback; the identity again gives
     * the palette's own format back ---- */
    {
        static u16 ramp[768];
        static struct nv50_gamma g, gg;
        static struct nv50_gamma_lut_out lo;
        u32 heads = (n->head[0].on ? 1u : 0u) | (n->head[1].on ? 2u : 0u);
        CHECK_EQ(nv50_disp_lut_extract11(0xffff), 0x3ff8);         /* drm_color_lut_extract(v, 11) << 3 */
        CHECK_EQ(nv50_disp_lut_extract11(0), 0);
        CHECK_EQ(nv50_disp_lut_extract11(0x8000), 0x400u << 3);
        CHECK_EQ(nv50_disp_lut_extract11(0x800f), 0x400u << 3);     /* rounded */
        CHECK_EQ(nv50_disp_lut_extract11(0x8010), 0x401u << 3);
        gamma_test_ramp(ramp);
        gamma_pack(&g, ramp);
        g.flags = 1;
        CHECK_EQ(nv50_gamma_set(&core, &g), NV50_ERR_INVAL);       /* flags and heads are 0 on SET */
        g.flags = 0;
        p = d->core.cur;
        CHECK_EQ(nv50_gamma_set(&core, &g), NV50_OK);
        CHECK(n->gamma_on);
        CHECK_EQ(n->lut_half, 1);
        /* palette[20] = 0x14eb40: R 0x14 inverted, G 0xeb (identity: 0xeb00), B 0x40 halved */
        CHECK_EQ(lut16(n, 0x1000 + 20 * 8 + 0), nv50_disp_lut_extract11(65535u - 0x14u * 257u));
        CHECK_EQ(lut16(n, 0x1000 + 20 * 8 + 2), nv50_disp_lut_extract11(0xeb00));
        CHECK_EQ(lut16(n, 0x1000 + 20 * 8 + 4), nv50_disp_lut_extract11(0x40u * 128u));
        CHECK_EQ(lut16(n, 0x1000 + 1 * 8 + 0), nv50_disp_lut_extract11(65535u - 0x12u * 257u));  /* palette[1] = 0x123456 */
        CHECK_EQ(lut16(n, 0x1000 + 256 * 8 + 2), lut16(n, 0x1000 + 255 * 8 + 2));
        CHECK_EQ(lut16(n, 20 * 8 + 0), 20u << 6);                  /* the table on show untouched */
        CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x0840, 2));
        CHECK_EQ(bar1_32(push + (p + 1) * 4), 0x80000000);         /* LORES: the I8 pixel indexes */
        CHECK_EQ(bar1_32(push + (p + 2) * 4), (u32)((lut + 0x1000) >> 8));
        CHECK_EQ(bar1_32(push + (p + 4) * 4), 0xf0000001);
        CHECK_EQ(bar1_32(push + (p + 5) * 4), nv50_evo_hdr(0x0080, 2));
        CHECK_EQ(nv50_gamma_get(&core, &gg), NV50_OK);
        CHECK_EQ(gg.flags, NV50_GAMMAF_ON | NV50_GAMMAF_NATIVE);
        CHECK_EQ(gg.heads, heads);
        CHECK(memcmp(gg.ramp, g.ramp, sizeof g.ramp) == 0);
        /* the readback follows the armed copy of the head's methods */
        fake_set_reg(0x610a28, 0x80000000);
        fake_set_reg(0x610a30, (u32)((lut + 0x1000) >> 8));
        fake_set_reg(0x610c60, 0xf0000001);
        CHECK_EQ(nv50_gamma_lut(&core, &lo), NV50_OK);
        CHECK_EQ(lo.lut_lo[0], 0x80000000); CHECK_EQ(lo.lut_ctxdma[0], 0xf0000001);
        CHECK_EQ(lo.bpp, 8); CHECK_EQ(lo.heads, heads);
        CHECK_EQ(lo.table_ok, 1); CHECK_EQ(lo.table_offset, (u32)(lut + 0x1000));
        CHECK_EQ(lo.table[20 * 2] & 0xffff, nv50_disp_lut_extract11(65535u - 0x14u * 257u));
        CHECK_EQ(lo.table[20 * 2] >> 16, nv50_disp_lut_extract11(0xeb00));
        fake_set_reg(0x610a30, (u32)((lut + 0x2000) >> 8));       /* not one of ours: no table */
        CHECK_EQ(nv50_gamma_lut(&core, &lo), NV50_OK);
        CHECK_EQ(lo.table_ok, 0);
        fake_set_reg(0x610a28, 0); fake_set_reg(0x610a30, 0); fake_set_reg(0x610c60, 0);
        /* the identity: the palette in its own format again */
        for (i = 0; i < 768; i++) ramp[i] = (u16)((i & 255u) * 257u);
        gamma_pack(&g, ramp);
        CHECK_EQ(nv50_gamma_set(&core, &g), NV50_OK);
        CHECK(!n->gamma_on);
        CHECK_EQ(n->lut_half, 0);
        CHECK_EQ(lut16(n, 20 * 8 + 0), 20u << 6);
        CHECK_EQ(lut16(n, 1 * 8 + 0), 0x12u << 6);
        CHECK_EQ(nv50_gamma_get(&core, &gg), NV50_OK);
        CHECK_EQ(gg.flags, NV50_GAMMAF_NATIVE); CHECK_EQ(gg.heads, 0);
        /* a ramp left on goes with the release below */
        gamma_test_ramp(ramp);
        gamma_pack(&g, ramp);
        CHECK_EQ(nv50_gamma_set(&core, &g), NV50_OK);
        CHECK(n->gamma_on);
    }

    /* ---- MODE_RELEASE full: the LUT freed, the engine finished (the
     * channel deactivated, interrupts off, c->disp gone, the memory kept),
     * EVO handed back (0x6194e8 bit 0, 0x610010 = 1), the base 0 again ---- */
    {   /* SCREEN: Windows' in the mode up; the release takes it away */
        struct nv50_screen sc;
        memset(&sc, 0, sizeof sc);
        sc.flags = NV50_SCREENF_FOREGROUND;
        sc.width = core.fb_width; sc.height = core.fb_height; sc.bpp = core.fb_bpp;
        sc.pitch = core.fb_pitch; sc.fb_offset = core.fb_offset;
        CHECK_EQ(nv50_screen_set(&core, &sc), NV50_OK);
        CHECK_EQ(core.screen.flags, NV50_SCREENF_FOREGROUND);
    }
    p = d->core.cur;
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_SWITCH, NV50_PARK_FULL), NV50_OK);
    CHECK(core.disp == NULL);
    {
        struct nv50_screen sc;
        nv50_screen_get(&core, &sc);
        CHECK_EQ(sc.flags, 0);                                  /* not Windows', no native mode */
        CHECK_EQ(sc.width, core.screen.width);                  /* the desktop it comes back to */
    }
    CHECK(core.disp_mem == d);                           /* the memory block outlives the engine */
    CHECK(n->lut == NULL);
    /* the cursor parked first (M8): the head's cursor off with an UPDATE,
     * the cursor channel deactivated; the shape and its images are kept */
    CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x0880, 1)); CHECK_EQ(bar1_32(push + (p + 1) * 4), 0x05000000);
    CHECK_EQ(bar1_32(push + (p + 6) * 4), nv50_evo_hdr(0x0080, 2));
    CHECK_EQ(fake_reg(0x610270) & 0x00030001, 0);
    CHECK(fake_reg_write_seq(0x610270) < fake_reg_write_seq(0x610200));
    CHECK(n->hwcur.enable);
    CHECK(n->curs_bo != NULL);
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.curs_lin, 0);
    CHECK_EQ(nv50_cursor_move(&core, 1, 1), NV50_ERR_UNSUPP);
    CHECK_EQ(n->state, NV50_DISPS_RELEASED);
    CHECK_EQ(n->releases, 1);
    CHECK_EQ(fake_reg(0x6194e8) & 1, 1);
    CHECK_EQ(fake_reg(0x610010), 1);
    CHECK_EQ(fake_reg(0x61002c), 0);
    CHECK_EQ(fake_reg(0x610028), 0);
    CHECK_EQ(fake_reg(0x610200) & 0x13, 0);
    CHECK_EQ(core.fb_offset, 0);
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.fb_offset, 0);
    CHECK(!nv50_native_up(&core));
    CHECK(nv50_native_avail(&core));
    CHECK_EQ(fake_lock_depth(), 0);
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.disp_state, NV50_DISPS_RELEASED);
    CHECK(info.core_flags & NV50_COREF_NATIVE_DISP);
    /* released: the scanout calls answer as the VBE path */
    CHECK_EQ(nv50_scanout_status(&core, &st), NV50_OK);
    CHECK_EQ(st.pic_lines, st.src_lines);
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_DISABLE, NV50_PARK_FULL), NV50_OK);   /* twice: harmless */
    CHECK_EQ(n->releases, 1);
    /* the ramp went with the release; released, the VBE path's answer:
     * the identity only */
    CHECK(!n->gamma_on);
    {
        static u16 ramp[768];
        static struct nv50_gamma g;
        gamma_test_ramp(ramp);
        gamma_pack(&g, ramp);
        CHECK_EQ(nv50_gamma_set(&core, &g), NV50_ERR_UNSUPP);
        for (i = 0; i < 768; i++) ramp[i] = (u16)((i & 255u) << 8);
        gamma_pack(&g, ramp);
        CHECK_EQ(nv50_gamma_set(&core, &g), NV50_OK);
        CHECK_EQ(nv50_gamma_get(&core, &g), NV50_OK);
        CHECK_EQ(g.flags, 0);
        CHECK_EQ(gamma_word(&g, 255), 0xffff); CHECK_EQ(gamma_word(&g, 256 + 128), 128u * 257u);
    }

    /* ---- the next set initialises again (RestoreDesktopMode after a DOS
     * box): the handover path once more when the VBIOS raised bit 8 ---- */
    fake_set_reg(0x610024, 0x00000100);
    fake_set_reg(0x610200, 0x48070008);
    fake_armed_1080p();
    in.id = 8;
    in.scale1 = NV50_SCALE_NONE;                         /* = centred */
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK(core.disp == d);                               /* the same block, the same memory */
    CHECK_EQ(d->mem.inst.addr, inst_addr);
    CHECK_EQ(d->mem.push->vram_offset, push);
    CHECK_EQ(n->inits, 2); CHECK_EQ(n->sets, 9);
    CHECK_EQ(n->state, NV50_DISPS_UP);
    CHECK_EQ(out.view_width, 1024); CHECK_EQ(out.view_height, 768);
    /* the cursor is back with the mode (M8): the channel up again, the
     * shape's image pushed with the mode's methods, the last position
     * (0,0 with hot spot 3,7) re-sent */
    CHECK(d->curs.init);
    CHECK_EQ(fake_reg(0x610270), 0x00010001);
    CHECK(n->hwcur.enable);
    for (p = 0; p < NV50_EVO_PUSH_MAX; p++) if (bar1_32(push + p * 4) == nv50_evo_hdr(0x0880, 1)) break;
    CHECK(p < NV50_EVO_PUSH_MAX);
    CHECK_EQ(bar1_32(push + (p + 1) * 4), 0xa5000000u);
    CHECK_EQ(bar1_32(push + (p + 3) * 4), (u32)(n->hwcur.vram_offset >> 8));
    CHECK_EQ(fake_reg(0x647084), (((u32)-7 & 0xffffu) << 16) | ((u32)-3 & 0xffffu));
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.curs_lin, (u32)(uptr)core.bar0.cpu + 0x647000);
    CHECK_EQ(out.fb_offset, NV50_NATIVE_FB_OFFSET); CHECK_EQ(core.fb_offset, NV50_NATIVE_FB_OFFSET);
    CHECK_EQ(nv50_scanout_status(&core, &st), NV50_OK);
    CHECK_EQ(st.pic_first, 41 + (1080 - 768) / 2); CHECK_EQ(st.pic_lines, 768); CHECK_EQ(st.src_lines, 768);

    /* ---- GAMMA_SET at 32 bpp: the ramp into a LUT table (allocated now),
     * HIRES on every head up with one UPDATE; the identity turns the LUT
     * off again (nothing pushed when it is off already); the VxD's reset
     * and a mode set put the identity back ---- */
    {
        static u16 ramp[768];
        static struct nv50_gamma g, gg;
        u64 t;
        CHECK(n->lut == NULL);                               /* freed by the full release, 32 bpp needs none */
        gamma_test_ramp(ramp);
        gamma_pack(&g, ramp);
        p = d->core.cur;
        CHECK_EQ(nv50_gamma_set(&core, &g), NV50_OK);
        CHECK(n->lut != NULL);
        if (!n->lut) { free(list); return; }
        CHECK(n->gamma_on);
        t = n->lut->vram_offset + n->lut_half * 0x1000;
        CHECK_EQ(n->lut_half, 1);
        CHECK_EQ(lut16(n, 0x1000 + 0 * 8 + 0), 0x3ff8);         /* red inverted: entry 0 full scale */
        CHECK_EQ(lut16(n, 0x1000 + 255 * 8 + 0), 0);
        CHECK_EQ(lut16(n, 0x1000 + 128 * 8 + 2), nv50_disp_lut_extract11(128u << 8));
        CHECK_EQ(lut16(n, 0x1000 + 255 * 8 + 4), nv50_disp_lut_extract11(255u * 128u));
        CHECK_EQ(lut16(n, 0x1000 + 256 * 8 + 4), lut16(n, 0x1000 + 255 * 8 + 4));   /* entry 256 repeats 255 */
        CHECK_EQ(lut16(n, 0x1000 + 7 * 8 + 6), 0);
        CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x0840, 2));
        CHECK_EQ(bar1_32(push + (p + 1) * 4), 0xc0000000);       /* ENABLE, HIRES */
        CHECK_EQ(bar1_32(push + (p + 2) * 4), (u32)(t >> 8));
        CHECK_EQ(bar1_32(push + (p + 3) * 4), nv50_evo_hdr(0x085c, 1));
        CHECK_EQ(bar1_32(push + (p + 4) * 4), 0xf0000001);
        CHECK_EQ(bar1_32(push + (p + 5) * 4), nv50_evo_hdr(0x0080, 2));
        CHECK_EQ(d->core.cur, p + 8);
        CHECK_EQ(n->fb.lut_mode, NV50_DISP_LUT_HIRES);
        CHECK_EQ(n->fb.lut_offset, t);
        /* the identity (i << 8 counts): the LUT off, its ctxdma 0 */
        for (i = 0; i < 768; i++) ramp[i] = (u16)((i & 255u) << 8);
        gamma_pack(&g, ramp);
        p = d->core.cur;
        CHECK_EQ(nv50_gamma_set(&core, &g), NV50_OK);
        CHECK(!n->gamma_on);
        CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x0840, 2));
        CHECK_EQ(bar1_32(push + (p + 1) * 4), 0);
        CHECK_EQ(bar1_32(push + (p + 2) * 4), 0);
        CHECK_EQ(bar1_32(push + (p + 4) * 4), 0);
        CHECK_EQ(n->fb.lut_mode, NV50_DISP_LUT_OFF);
        CHECK_EQ(nv50_gamma_get(&core, &gg), NV50_OK);
        CHECK_EQ(gg.flags, NV50_GAMMAF_NATIVE);
        CHECK(memcmp(gg.ramp, g.ramp, sizeof g.ramp) == 0);     /* the ramp as set */
        p = d->core.cur;
        CHECK_EQ(nv50_gamma_set(&core, &g), NV50_OK);            /* the identity again: nothing to push */
        CHECK_EQ(d->core.cur, p);
        /* the VxD's reset (a process died with buffers): LUT off, i * 257 */
        gamma_test_ramp(ramp);
        gamma_pack(&g, ramp);
        CHECK_EQ(nv50_gamma_set(&core, &g), NV50_OK);
        CHECK_EQ(n->lut_half, 0);
        p = d->core.cur;
        nv50_gamma_reset(&core, "test");
        CHECK(!n->gamma_on);
        CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x0840, 2));
        CHECK_EQ(bar1_32(push + (p + 1) * 4), 0);
        CHECK_EQ(nv50_gamma_get(&core, &gg), NV50_OK);
        CHECK_EQ(gamma_word(&gg, 0), 0); CHECK_EQ(gamma_word(&gg, 255), 0xffff); CHECK_EQ(gamma_word(&gg, 512 + 1), 257);
        p = d->core.cur;
        nv50_gamma_reset(&core, "test");                         /* nothing set: nothing pushed */
        CHECK_EQ(d->core.cur, p);
        /* a mode set: the identity, the LUT off in the mode's own methods */
        CHECK_EQ(nv50_gamma_set(&core, &g), NV50_OK);
        CHECK(n->gamma_on);
        p = d->core.cur;
        CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
        CHECK(!n->gamma_on);
        CHECK_EQ(n->fb.lut_mode, NV50_DISP_LUT_OFF);
        for (; p < NV50_EVO_PUSH_MAX; p++) if (bar1_32(push + p * 4) == nv50_evo_hdr(0x0840, 2)) break;
        CHECK(p < NV50_EVO_PUSH_MAX);
        CHECK_EQ(bar1_32(push + (p + 1) * 4), 0);
        CHECK_EQ(bar1_32(push + (p + 4) * 4), 0);
        CHECK_EQ(nv50_gamma_get(&core, &gg), NV50_OK);
        CHECK_EQ(gg.flags, NV50_GAMMAF_NATIVE); CHECK_EQ(gamma_word(&gg, 3), 3u * 257u);
        /* a ramp at 32 bpp, then 8 bpp: the table the 8 bpp mode shows
         * holds the palette alone (not the ramp a 32 bpp set left in it) */
        CHECK_EQ(nv50_gamma_set(&core, &g), NV50_OK);
        in.id = 6;
        CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
        CHECK(!n->gamma_on);
        CHECK_EQ(lut16(n, n->lut_half * 0x1000 + 20 * 8 + 0), 20u << 6);   /* palette[20] = 0x14eb40 */
        CHECK_EQ(lut16(n, n->lut_half * 0x1000 + 20 * 8 + 2), 0xebu << 6);
        CHECK_EQ(lut16(n, n->lut_half * 0x1000 + 0 * 8 + 0), 0x12u << 6);  /* not the inverted ramp's 0x3ff8 */
        in.id = 8;
        CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    }

    /* ---- the gamma rule (owner.c, K2): a ramp set by a process that
     * holds a buffer stays across mode sets while it holds it, loaded into
     * the new mode's LUT with one more UPDATE after the mode's own methods
     * (the last push); the buffer freed: the identity at once; a setter
     * that holds nothing (a calibration loader, a process the VxD cannot
     * name): the identity at the next mode set, as before the rule; the
     * setter's death; GammaDeathReset 0 forgets without the identity; an
     * identity from the setter ends the rule; 8 bpp: the palette through
     * the kept ramp ---- */
    {
        static u16 ramp[768];
        static struct nv50_gamma g, gg;
        struct nv50_bo_alloc_in bi;
        struct nv50_bo_alloc_out bo;
        const u32 P = 0xfffd2845u, Q = 0xfffd4fd1u;
        u32 q;
        gamma_test_ramp(ramp);
        gamma_pack(&g, ramp);
        memset(&bi, 0, sizeof bi);
        memset(&bo, 0, sizeof bo);
        bi.size = 0x10000;
        bi.domain = NV50_BO_DOMAIN_VRAM;
        CHECK_EQ(nv50_bo_alloc(&core, &bi, 0, &bo), NV50_OK);
        CHECK_EQ(nv50_bo_own(&core, bo.handle, P), NV50_OK);
        CHECK_EQ(nv50_gamma_set_by(&core, &g, P), NV50_OK);
        CHECK_EQ(core.gamma_pid, P);
        CHECK(n->gamma_on);
        CHECK(nv50_gamma_mode_set_keep(&core));
        CHECK(n->gamma_keep);
        CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
        CHECK(!n->gamma_keep);                          /* taken by that set */
        CHECK(n->gamma_on);
        CHECK_EQ(n->gamma_kept, 1);
        CHECK_EQ(n->fb.lut_mode, NV50_DISP_LUT_HIRES);
        q = d->core.cur - 8;                            /* the kept ramp's LUT switch, the last push */
        CHECK_EQ(bar1_32(push + (q + 0) * 4), nv50_evo_hdr(0x0840, 2));
        CHECK_EQ(bar1_32(push + (q + 1) * 4), 0xc0000000);
        CHECK_EQ(bar1_32(push + (q + 2) * 4), (u32)(n->fb.lut_offset >> 8));
        CHECK_EQ(bar1_32(push + (q + 5) * 4), nv50_evo_hdr(0x0080, 2));
        CHECK_EQ(lut16(n, n->lut_half * 0x1000 + 0 * 8 + 0), 0x3ff8);      /* red inverted: entry 0 full scale */
        CHECK_EQ(lut16(n, n->lut_half * 0x1000 + 128 * 8 + 2), nv50_disp_lut_extract11(128u << 8));
        CHECK_EQ(lut16(n, n->lut_half * 0x1000 + 255 * 8 + 4), nv50_disp_lut_extract11(255u * 128u));
        CHECK_EQ(nv50_gamma_get(&core, &gg), NV50_OK);
        CHECK_EQ(gg.flags, NV50_GAMMAF_ON | NV50_GAMMAF_NATIVE);
        CHECK(memcmp(gg.ramp, g.ramp, sizeof g.ramp) == 0);
        /* another process's death, or the setter still holding its buffer: nothing */
        CHECK(!nv50_gamma_owner_gone(&core, Q));
        CHECK(!nv50_gamma_owner_gone(&core, 0));
        /* the program gives up its last buffer: the identity at once */
        CHECK_EQ(nv50_bo_free_client(&core, bo.handle, 0, 0), NV50_OK);
        CHECK(nv50_gamma_owner_gone(&core, 0));
        p = d->core.cur;
        nv50_gamma_owner_end(&core, NV_TRUE, "test");
        CHECK(!n->gamma_on);
        CHECK_EQ(core.gamma_pid, 0);
        CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x0840, 2));
        CHECK_EQ(bar1_32(push + (p + 1) * 4), 0);       /* the LUT off */
        CHECK(!nv50_gamma_owner_gone(&core, 0));
        /* a setter that holds nothing, or none named: the next mode set loads the identity */
        CHECK_EQ(nv50_gamma_set_by(&core, &g, Q), NV50_OK);
        CHECK_EQ(core.gamma_pid, 0);
        CHECK(n->gamma_on);
        CHECK(!nv50_gamma_mode_set_keep(&core));
        CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
        CHECK(!n->gamma_on);
        CHECK_EQ(n->gamma_kept, 1);
        CHECK_EQ(nv50_gamma_set_by(&core, &g, 0), NV50_OK);
        CHECK_EQ(core.gamma_pid, 0);
        /* the setter's death (its buffer still owned, or gone first):
         * the identity; with GammaDeathReset 0 the setter is only forgotten */
        CHECK_EQ(nv50_bo_alloc(&core, &bi, 0, &bo), NV50_OK);
        CHECK_EQ(nv50_bo_own(&core, bo.handle, P), NV50_OK);
        CHECK_EQ(nv50_gamma_set_by(&core, &g, P), NV50_OK);
        CHECK_EQ(core.gamma_pid, P);
        CHECK(nv50_gamma_owner_gone(&core, P));
        nv50_gamma_owner_end(&core, NV_FALSE, "test");
        CHECK(n->gamma_on);
        CHECK_EQ(core.gamma_pid, 0);
        CHECK_EQ(nv50_gamma_set_by(&core, &g, P), NV50_OK);
        CHECK(nv50_gamma_owner_gone(&core, P));
        nv50_gamma_owner_end(&core, NV_TRUE, "test");
        CHECK(!n->gamma_on);
        /* the identity from the setter ends the rule */
        CHECK_EQ(nv50_gamma_set_by(&core, &g, P), NV50_OK);
        CHECK_EQ(core.gamma_pid, P);
        for (i = 0; i < 768; i++) ramp[i] = (u16)((i & 255u) * 257u);
        gamma_pack(&gg, ramp);
        CHECK_EQ(nv50_gamma_set_by(&core, &gg, P), NV50_OK);
        CHECK_EQ(core.gamma_pid, 0);
        CHECK(!n->gamma_on);
        /* 8 bpp: the palette through the kept ramp, LORES (palette[20] =
         * 0x14eb40: R inverted, G as it is, B halved) */
        CHECK_EQ(nv50_gamma_set_by(&core, &g, P), NV50_OK);
        CHECK(nv50_gamma_mode_set_keep(&core));
        in.id = 6;
        CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
        CHECK(n->gamma_on);
        CHECK_EQ(n->gamma_kept, 2);
        q = d->core.cur - 8;
        CHECK_EQ(bar1_32(push + (q + 0) * 4), nv50_evo_hdr(0x0840, 2));
        CHECK_EQ(bar1_32(push + (q + 1) * 4), 0x80000000);
        CHECK_EQ(lut16(n, n->lut_half * 0x1000 + 20 * 8 + 0), nv50_disp_lut_extract11(65535u - 0x14u * 257u));
        CHECK_EQ(lut16(n, n->lut_half * 0x1000 + 20 * 8 + 2), nv50_disp_lut_extract11(0xeb00));
        CHECK_EQ(lut16(n, n->lut_half * 0x1000 + 20 * 8 + 4), nv50_disp_lut_extract11(0x40u * 128u));
        /* back to 32 bpp, kept again; then armed before the release below,
         * which loads the identity whatever the rule says */
        CHECK(nv50_gamma_mode_set_keep(&core));
        in.id = 8;
        CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
        CHECK(n->gamma_on);
        CHECK_EQ(n->fb.lut_mode, NV50_DISP_LUT_HIRES);
        CHECK(nv50_gamma_mode_set_keep(&core));
        CHECK_EQ(nv50_bo_free_client(&core, bo.handle, 0, 0), NV50_OK);   /* freed, the rule not asked: the release decides */
    }

    /* ---- the leave policy (the default) keeps the channel running but
     * releases the engine quietly: interrupts off, nothing pending, the
     * ISR acks nothing from here on (the VBIOS polls INTR_1 bit 8), no
     * stage runs; the next set re-inits over the VBIOS's channel without
     * the 2 s deactivation wait, from the same memory ---- */
    {
        /* the VBIOS has the channel before the release comes (a full-screen
         * DOS box: its INT 10h runs first): nothing of ours is pushed into
         * it, the cursor channels still go down */
        u32 puts = fake_reg_writes(0x640000), cur = d->core.cur;
        nv_bool had = n->hwcur.enable;
        fake_set_reg(0x6194e8, 0x00000803);
        CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_SWITCH, NV50_PARK_DEFAULT), NV50_OK);
        CHECK_EQ(fake_reg_writes(0x640000), puts);
        CHECK_EQ(d->core.cur, cur);
        CHECK(!d->curs.init);
        CHECK_EQ(n->hwcur.enable, had);                  /* the shape stays for the re-take */
        fake_set_reg(0x6194e8, 0x00000000);
    }
    CHECK(core.disp == d);
    CHECK(d->released);
    CHECK_EQ(n->state, NV50_DISPS_RELEASED);
    CHECK_EQ(fake_reg(0x6194e8) & 1, 0);
    CHECK_EQ(fake_reg(0x61002c), 0);
    CHECK_EQ(fake_reg(0x610028), 0);
    CHECK_EQ(d->super_pending, 0);
    CHECK_EQ(fake_reg(0x610200) & 0x13, 0x13);           /* the channel runs on */
    CHECK_EQ(core.fb_offset, 0);
    CHECK(!n->gamma_on);                                 /* the kept ramp went with the release */
    CHECK(!nv50_gamma_owner_gone(&core, 0));
    CHECK_EQ(core.gamma_pid, 0);
    /* the VBIOS's INT 10h: it takes the channel, raises its handover
     * request and enables interrupts; ours acks nothing and clears the
     * enables again; a stage recorded earlier would not run */
    fake_set_reg(0x610024, 0x00000100);
    fake_set_reg(0x6194e8, 0x00000801);
    fake_set_reg(0x610200, 0x0d02001b);
    fake_set_reg(0x61002c, 0x00000370);
    {
        u32 acks = fake_reg_writes(0x610030);
        nv50_disp_intr(&core);
        CHECK_EQ(fake_reg(0x610024), 0x00000100);        /* not acked */
        CHECK_EQ(fake_reg(0x61002c), 0);
        CHECK_EQ(d->released_intr, 1);
        d->super_pending = 0x10;
        CHECK_EQ(nv50_disp_super_poll(&core), 0);
        CHECK_EQ(nv50_disp_super(&core), 0);
        CHECK(!nv50_disp_super_recover(&core, "test"));
        d->super_pending = 0;
        CHECK_EQ(fake_reg_writes(0x610030), acks);
    }
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK); /* the capped core-fini wait on the VBIOS's channel: test_disp.c */
    CHECK(!n->gamma_on);                                 /* the keep armed before the release found nothing to keep */
    CHECK(!n->gamma_keep);
    CHECK_EQ(n->inits, 3);                               /* re-init after every release */
    CHECK(core.disp == d);
    CHECK(!d->released);
    CHECK(d->vbios_handover);                            /* bit 8 was still in INTR_1 for the handshake */
    CHECK_EQ(fake_reg(0x6194e8) & 1, 0);
    CHECK_EQ(fake_reg(0x61002c), 0x370);
    CHECK_EQ(fake_reg(0x610200), 0x01000013);
    CHECK_EQ(d->mem.inst.addr, inst_addr);
    CHECK_EQ(fake_reg(0x610010), (u32)(inst_addr >> 8) | 9);
    CHECK_EQ(d->core.cur, first_cur);                    /* the push buffer started at 0 again: the same methods as the first set */
    CHECK_EQ(core.fb_offset, NV50_NATIVE_FB_OFFSET);

    /* ---- a set that dies once is tried again from a re-initialised
     * engine: the mode comes up, loudly ---- */
    {
        u32 inits = n->inits, sets = n->sets;
        nv50_disp_hooks.lose_updates = 1;
        fake_armed_1080p();
        CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
        CHECK_EQ(nv50_disp_hooks.lose_updates, 0);
        CHECK_EQ(n->set_retries, 1);
        CHECK_EQ(n->inits, inits + 1);                   /* the second attempt's init */
        CHECK_EQ(n->sets, sets + 1);
        CHECK_EQ(n->state, NV50_DISPS_UP);
        CHECK(core.disp == d && !d->released && d->init_done);
        CHECK_EQ(core.fb_offset, NV50_NATIVE_FB_OFFSET);
    }

    /* ---- the fini policy finishes it without touching the handover
     * registers ---- */
    fake_set_reg(0x610010, 0x12345678);
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_DISABLE, NV50_PARK_FINI), NV50_OK);
    CHECK(core.disp == NULL);
    CHECK_EQ(fake_reg(0x6194e8) & 1, 0);
    CHECK_EQ(fake_reg(0x610010), 0x12345678);
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_DISABLE, 9), NV50_ERR_INVAL);

    /* ---- a failed set (every UPDATE dies): rung 0, rung 1, then give-up
     * B (docs/history/plans/display-recovery-plan.md 8.2): the engine
     * initialised again without a mode and released LEAVE, never deactivated
     * on the way to the VBIOS; the path off ---- */
    fake_set_reg(0x610024, 0x00000100);
    fake_set_reg(0x610200, 0x48070008);
    nv50_disp_hooks.fake_update_done = 0;                /* the UPDATE never completes */
    fake_armed_1080p();
    r = nv50_mode_set(&core, &in, &out);
    CHECK_EQ(r, NV50_ERR_TIMEOUT);
    CHECK(core.disp == d);
    CHECK(d->released);
    CHECK_EQ(n->state, NV50_DISPS_FAILED);
    CHECK_EQ(fake_reg(0x6194e8) & 1, 0);                 /* bit 0 stays clear */
    CHECK_EQ(fake_reg(0x610200), 0x01000013);            /* running: the give-up's init */
    CHECK_EQ(fake_reg(0x61002c), 0);
    CHECK(!nv50_native_avail(&core));
    CHECK(nv50_native_settable(&core));                  /* give-up B: a later set tries again (test_ladder) */
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.core_flags & NV50_COREF_NATIVE_DISP, 0);
    CHECK_EQ(info.disp_state, NV50_DISPS_FAILED);
    CHECK_EQ(info.fb_offset, 0);                         /* the VBE fallback draws at VRAM 0 */

    nv50_core_close(&core);
    CHECK(core.native == NULL);
    CHECK(core.disp == NULL);
    CHECK(core.disp_mem == NULL);
    memset(&nv50_native_hooks, 0, sizeof nv50_native_hooks);
    free(list);
}

/* ---------------------------------------------------------------- the recovery ladder
 * docs/history/plans/display-recovery-plan.md section 10, tests 6-11: each on
 * a fresh core with the card's ROM (a failed path stays off for the
 * session), the capture card and the EIZO on the ports, 1024x768x32 */

static struct nv50_native *ladder_fresh(struct nv50_mode_set_in *in, nv_bool set_first)
{
    struct nv50_mode_list_out *list = malloc(sizeof *list);
    struct nv50_mode_list_in li;
    struct nv50_mode_set_out out;
    memset(&nv50_disp_hooks, 0, sizeof nv50_disp_hooks);
    CHECK(test_bringup(&core, NULL, 1) == NV50_OK);
    fake_vbios_display();
    CHECK_EQ(load_rom_into_prom(), 0);
    nv50_disp_hooks.fake_update_done = 1;
    nv50_native_hooks.edid[0] = edid_ms2130; nv50_native_hooks.edid_len[0] = 256;
    nv50_native_hooks.edid[1] = edid_ev2436w; nv50_native_hooks.edid_len[1] = 128;
    li.primary = 1; li.reserved = 0;
    CHECK_EQ(nv50_mode_list(&core, &li, list), NV50_OK);
    free(list);
    memset(in, 0, sizeof *in);
    in->id = 8;
    in->primary = 1;
    in->scale1 = NV50_SCALE_ASPECT;
    if (set_first) {
        fake_armed_1080p();
        CHECK_EQ(nv50_mode_set(&core, in, &out), NV50_OK);
    }
    fake_log_clear();
    return core.native;
}

static void ladder_done(void)
{
    nv50_core_close(&core);
    memset(&nv50_disp_hooks, 0, sizeof nv50_disp_hooks);
    memset(&nv50_native_hooks, 0, sizeof nv50_native_hooks);
}

static void test_ladder(void)
{
    struct nv50_mode_set_in in;
    struct nv50_mode_set_out out;
    struct nv50_native *n;
    struct nv50_disp *d;
    u32 w200, w10, wh, inits;
    u64 t0, el;

    /* 6. E8: the VBIOS never answers the handover (0x6194e8 bit 1 stays):
     * give-up A, NV50_ERR_BUSY, bit 0 set again, 0x610010 and 0x610200 not
     * written, no second init */
    if (!(n = ladder_fresh(&in, NV_FALSE))) return;
    fake_set_reg(0x6194e8, 0x00000803);
    fake_reg_sticky(0x6194e8, 0x00000002);
    fake_set_reg(0x610024, 0x00000100);
    w200 = fake_reg_writes(0x610200);
    w10 = fake_reg_writes(0x610010);
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_BUSY);
    CHECK(core.disp == NULL);
    CHECK_EQ(fake_reg(0x6194e8) & 3, 3);
    CHECK_EQ(fake_reg_writes(0x610010), w10);
    CHECK_EQ(fake_reg_writes(0x610200), w200);
    CHECK_EQ(n->inits, 1);
    CHECK_EQ(n->state, NV50_DISPS_FAILED);
    CHECK_EQ(core.fb_offset, 0);
    CHECK_EQ(fake_log_count("E8, the VBIOS never answered"), 1);
    CHECK_EQ(fake_log_count("give-up A: the VBIOS never answered"), 1);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_UNSUPP);     /* off for the session */
    ladder_done();

    /* 7. the init fails once (fail_init 3, count 1): rung 1, the mode up */
    if (!(n = ladder_fresh(&in, NV_FALSE))) return;
    nv50_disp_hooks.fail_init = 3;
    nv50_disp_hooks.fail_init_count = 1;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(n->set_retries, 1);
    CHECK_EQ(n->inits, 2);
    CHECK_EQ(nv50_disp_hooks.fail_init, 0);
    CHECK_EQ(n->state, NV50_DISPS_UP);
    CHECK_EQ(core.fb_offset, NV50_NATIVE_FB_OFFSET);
    CHECK_EQ(fake_log_count("rung 0 (set) failed at the engine init"), 1);
    CHECK_EQ(fake_log_count("needed 2 attempts"), 1);
    ladder_done();

    /* 8. a set fails with the channel busy (a lost request; the engine
     * moves on after the ack): rung 2, then rung 1, the mode up */
    if (!(n = ladder_fresh(&in, NV_TRUE))) return;
    inits = n->inits;
    fake_disp_ack_idles(1);
    fake_set_reg(0x610200, fake_reg(0x610200) | 0x80000000u);
    fake_set_reg(0x610030, 0x2a0);
    nv50_disp_hooks.fail_set = 1;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(fake_log_count("E4, busy with nothing recorded"), 1);
    CHECK_EQ(fake_log_count("-> rung 2 (drain)"), 1);
    CHECK_EQ(fake_log_count("rung 2: the core channel is idle"), 1);
    CHECK_EQ(fake_log_count("acked without a stage"), 1);
    CHECK_EQ(n->set_retries, 1);
    CHECK_EQ(n->inits, inits + 1);
    CHECK_EQ(n->state, NV50_DISPS_UP);
    CHECK_EQ(fake_log_count("needed 3 attempts"), 1);
    ladder_done();

    /* 9. busy for good (0x610200 bit 31 sticky): rung 2's ack does not
     * help: give-up C, nothing written to 0x610200, 0x610010, 0x6194e8,
     * the enables off, under 30 s */
    if (!(n = ladder_fresh(&in, NV_TRUE))) return;
    d = core.disp;
    fake_set_reg(0x610200, fake_reg(0x610200) | 0x80000000u);
    fake_reg_sticky(0x610200, 0x80000000u);
    fake_set_reg(0x610030, 0x2a0);
    nv50_disp_hooks.fail_set = 1;
    w200 = fake_reg_writes(0x610200);
    w10 = fake_reg_writes(0x610010);
    wh = fake_reg_writes(0x6194e8);
    fake_armed_1080p();
    t0 = os_time_us();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_TIMEOUT);
    el = os_time_us() - t0;
    CHECK(el < 30000000ull);
    CHECK(el < 5000000ull);                              /* rung 2: 2 s + 2 s, the release 100 ms */
    CHECK_EQ(fake_reg_writes(0x610200), w200);
    CHECK_EQ(fake_reg_writes(0x610010), w10);
    CHECK_EQ(fake_reg_writes(0x6194e8), wh);
    CHECK(core.disp == d && d->released);
    CHECK_EQ(fake_reg(0x61002c), 0);
    CHECK_EQ(fake_reg(0x610028), 0);
    CHECK_EQ(n->state, NV50_DISPS_FAILED);
    CHECK_EQ(core.fb_offset, 0);
    CHECK_EQ(fake_log_count("STILL BUSY: busy for good (E5)"), 1);
    CHECK_EQ(fake_log_count("give-up C: the core channel is busy for good"), 1);
    ladder_done();

    /* 10. three sets fail on a healthy engine (fail_set 3): rung 1, the
     * safe set, then give-up B: the channel initialised again (0x01000013,
     * the last write to it), the cursor channels down, released: enables
     * 0, 0x6194e8 bit 0 clear */
    if (!(n = ladder_fresh(&in, NV_TRUE))) return;
    inits = n->inits;
    nv50_disp_hooks.fail_set = 3;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_TIMEOUT);
    d = core.disp;
    CHECK(d != NULL && d->released);
    if (!d) { ladder_done(); return; }
    CHECK_EQ(fake_reg(0x610200), 0x01000013);
    CHECK(fake_reg_write_seq(0x610200) < fake_reg_write_seq(0x61002c));
    CHECK_EQ(fake_reg(0x61002c), 0);
    CHECK_EQ(fake_reg(0x610028), 0);
    CHECK_EQ(fake_reg(0x6194e8) & 1, 0);
    CHECK(!d->curs.init);
    CHECK_EQ(n->inits, inits + 3);                       /* rung 1's, the safe set's and the give-up's */
    CHECK_EQ(n->safe_sets, 1);
    CHECK_EQ(fake_log_count("-> the safe set"), 1);
    CHECK_EQ(fake_log_count("the safe set failed at the mode set"), 1);
    CHECK_EQ(n->state, NV50_DISPS_FAILED);
    CHECK(!nv50_native_avail(&core));
    CHECK_EQ(fake_log_count("give-up B: the engine initialised again without a mode"), 1);
    ladder_done();

    /* 11. DispFallback 1: the old path, the FULL release (the channel
     * deactivated, c->disp gone, 0x6194e8 bit 0 handed back); 2: LEAVE
     * without the re-init */
    if (!(n = ladder_fresh(&in, NV_TRUE))) return;
    nv50_disp_hooks.fallback = 1;
    nv50_disp_hooks.fake_update_done = 0;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_TIMEOUT);
    CHECK(core.disp == NULL);
    CHECK_EQ(n->state, NV50_DISPS_FAILED);
    CHECK_EQ(fake_reg(0x6194e8) & 1, 1);
    CHECK_EQ(fake_reg(0x610200) & 0x13, 0);
    CHECK_EQ(core.fb_offset, 0);
    ladder_done();
    if (!(n = ladder_fresh(&in, NV_TRUE))) return;
    inits = n->inits;
    nv50_disp_hooks.fallback = 2;
    nv50_disp_hooks.fail_set = 3;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_TIMEOUT);
    CHECK(core.disp != NULL && core.disp->released);
    CHECK_EQ(n->inits, inits + 2);                       /* rung 1's and the safe set's only */
    CHECK_EQ(fake_reg(0x6194e8) & 1, 0);
    CHECK_EQ(n->state, NV50_DISPS_FAILED);
    ladder_done();

    /* a stall found on entry (G4) goes to rung 1 without a push */
    if (!(n = ladder_fresh(&in, NV_TRUE))) return;
    core.disp->core.stalled = NV_TRUE;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(fake_log_count("latched stalled: nothing pushed"), 1);
    CHECK_EQ(n->set_retries, 1);
    ladder_done();

    /* give-up C's two causes kept apart (core/disp/design.md 16): every
     * init fails (nv50tool native-set --fail-init 3), so rung 0, rung 1
     * and give-up B's re-init fail on an idle engine: both lines name B's
     * failed re-init, none says busy for good; the path stays off */
    if (!(n = ladder_fresh(&in, NV_FALSE))) return;
    nv50_disp_hooks.fail_init = 3;
    fake_armed_1080p();
    CHECK(nv50_mode_set(&core, &in, &out) != NV50_OK);
    CHECK(core.disp == NULL);
    CHECK_EQ(n->inits, 4);                               /* rung 0, rung 1, the safe set, give-up B */
    CHECK_EQ(n->state, NV50_DISPS_FAILED);
    CHECK_EQ(fake_log_count("give-up B's init FAILED"), 1);
    CHECK_EQ(fake_log_count("the core channel idle (0x610200"), 1);
    CHECK_EQ(fake_log_count("give-up C (B's re-init failed)"), 2);
    CHECK_EQ(fake_log_count("give-up C (B's re-init failed): the native path is off until the next boot"), 1);
    CHECK_EQ(fake_log_count("busy for good"), 0);
    nv50_disp_hooks.fail_init = 0;
    CHECK(!nv50_native_settable(&core));
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_UNSUPP);
    CHECK_EQ(fake_log_count("after a final give-up"), 1);
    CHECK_EQ(n->inits, 4);                               /* nothing touched */
    ladder_done();
    /* and E5 keeps its text (test 9's give-up C), and no retry */
    if (!(n = ladder_fresh(&in, NV_TRUE))) return;
    fake_set_reg(0x610200, fake_reg(0x610200) | 0x80000000u);
    fake_reg_sticky(0x610200, 0x80000000u);
    fake_set_reg(0x610030, 0x2a0);
    nv50_disp_hooks.fail_set = 1;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_TIMEOUT);
    CHECK_EQ(fake_log_count("give-up C (busy for good): the native path is off until the next boot"), 1);
    CHECK_EQ(fake_log_count("B's re-init failed"), 0);
    CHECK(!nv50_native_settable(&core));
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_UNSUPP);
    CHECK_EQ(fake_log_count("retry"), 0);
    ladder_done();

    /* the native path after give-up B (robustness D3): the state stays
     * FAILED (GET_INFO, the tab as before), a later MODE_SET runs the
     * ladder once more and a set the engine takes brings the path back */
    if (!(n = ladder_fresh(&in, NV_TRUE))) return;
    nv50_disp_hooks.fail_set = 3;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_TIMEOUT);
    CHECK_EQ(n->state, NV50_DISPS_FAILED);
    CHECK_EQ(n->gave_up, 11u);                           /* GIVE_UP_B */
    CHECK(!nv50_native_avail(&core));
    CHECK(nv50_native_settable(&core));
    CHECK_EQ(fake_log_count("a later mode set tries it again (0 of 2 retries a session used)"), 1);
    {
        struct nv50_info info;
        nv50_core_get_info(&core, &info);
        CHECK_EQ(info.core_flags & NV50_COREF_NATIVE_DISP, 0);
        CHECK_EQ(info.disp_state, NV50_DISPS_FAILED);
    }
    inits = n->inits;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(n->state, NV50_DISPS_UP);
    CHECK_EQ(n->gave_up, 0);
    CHECK_EQ(n->path_retries, 1);
    CHECK_EQ(n->inits, inits + 1);                       /* rung 0's re-take of the released engine */
    CHECK_EQ(out.fb_offset, NV50_NATIVE_FB_OFFSET);
    CHECK_EQ(core.fb_offset, NV50_NATIVE_FB_OFFSET);
    CHECK(core.disp != NULL && !core.disp->released);
    CHECK_EQ(fake_log_count("retry 1 of 2 of the native path after give-up B"), 1);
    CHECK_EQ(fake_log_count("the native path is back after give-up B (retry 1 of 2)"), 1);
    CHECK(nv50_native_avail(&core));
    ladder_done();

    /* two failed retries, then the path is off for the session: the
     * third MODE_SET is refused before anything is touched */
    if (!(n = ladder_fresh(&in, NV_TRUE))) return;
    nv50_disp_hooks.fail_set = 3;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_TIMEOUT);
    nv50_disp_hooks.fail_set = 3;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_TIMEOUT);    /* retry 1 */
    CHECK_EQ(n->path_retries, 1);
    CHECK(nv50_native_settable(&core));
    CHECK_EQ(fake_log_count("a later mode set tries it again (1 of 2 retries a session used)"), 1);
    nv50_disp_hooks.fail_set = 3;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_TIMEOUT);    /* retry 2 */
    CHECK_EQ(n->path_retries, 2);
    CHECK_EQ(fake_log_count("retry 2 of 2 of the native path"), 1);
    CHECK_EQ(fake_log_count("give-up B (alive): the native path is off until the next boot (its retries are used)"), 1);
    CHECK(!nv50_native_settable(&core));
    inits = n->inits;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_UNSUPP);
    CHECK_EQ(n->inits, inits);
    CHECK_EQ(n->state, NV50_DISPS_FAILED);
    CHECK_EQ(fake_log_count("after give-up B with its retries used"), 1);
    /* a release does not lift the give-up */
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_SWITCH, NV50_PARK_LEAVE), NV50_OK);
    CHECK_EQ(n->state, NV50_DISPS_FAILED);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_UNSUPP);
    ladder_done();

    /* give-up A is final too (test 6), at once */
    if (!(n = ladder_fresh(&in, NV_FALSE))) return;
    fake_set_reg(0x6194e8, 0x00000803);
    fake_reg_sticky(0x6194e8, 0x00000002);
    fake_set_reg(0x610024, 0x00000100);
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_BUSY);
    CHECK(!nv50_native_settable(&core));
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_UNSUPP);
    CHECK_EQ(n->inits, 1);
    CHECK_EQ(fake_log_count("retry"), 0);
    ladder_done();
}

/* No screen found (no EDID on either port, the load detect without a
 * result): port 1 is driven blind, both of its signals (DAC1 and SOR0) on
 * head 0 at the no-EDID cap: 640x480 .. 1024x768 at 60 Hz fit, larger
 * modes are refused before anything is touched (the display driver then
 * starts in 640x480 at 60 Hz). */
static void test_blind(void)
{
    struct nv50_mode_list_out *list = malloc(sizeof *list);
    struct nv50_mode_set_in in;
    struct nv50_mode_set_out out;
    struct nv50_native *n;
    u32 i;

    memset(&nv50_native_hooks, 0, sizeof nv50_native_hooks);
    CHECK(test_bringup(&core, NULL, 1) == NV50_OK);
    fake_vbios_display();
    CHECK_EQ(load_rom_into_prom(), 0);
    nv50_disp_hooks.fake_update_done = 1;
    CHECK_EQ(nv50_mode_list(&core, NULL, list), NV50_OK);
    n = core.native;
    CHECK(n != NULL);
    if (!n) { free(list); return; }
    CHECK_EQ(n->screens, 0);
    CHECK(n->blind);
    CHECK_EQ(n->port[0].screen, NV50_SCREEN_NONE);
    for (i = 0; i < list->count; i++) {
        const struct nv50_mode *m = &list->modes[i];
        nv_bool small = m->width <= 1024 && m->height <= 768;
        CHECK_EQ(!!(m->flags & NV50_MODEF_FITS), small);
        CHECK_EQ(m->refresh, small ? 60u : 0u);
        CHECK_EQ(m->refresh_mask, !small ? 0u : m->width == 800 ? (1u << 0) | (1u << 1) : 1u << 1);    /* 800x600@56 is under the cap */
    }
    /* 1280x1024: refused, nothing touched */
    memset(&in, 0, sizeof in);
    in.id = 11;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_RANGE);
    CHECK(core.disp == NULL);
    CHECK_EQ(n->state, NV50_DISPS_AVAIL);
    /* 1024x768 at 75 Hz asked: 60 (the cap), both signals of port 1 */
    in.id = 8;
    in.refresh = 75;
    fake_set_reg(0x610b64, 0x00000001);                  /* DAC1 armed after the UPDATE */
    fake_set_reg(0x610b74, 0x00000101);                  /* SOR0 */
    fake_set_reg(0x610ad4, 65000 | (2u << 22));
    fake_set_reg(0x610afc, 806u << 16 | 1344);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 1); CHECK_EQ(out.refresh, 60);
    CHECK_EQ(out.out_width, 1024); CHECK_EQ(out.view_width, 1024);
    CHECK_EQ(n->head[0].outps, (1u << 0) | (1u << 1));
    CHECK_EQ(n->head[0].t.clock, 65000);
    CHECK_EQ(out.sec_why, NV50_SEC_OFF);
    in.secondary = 1;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.sec_why, NV50_SEC_NOSCREEN);
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_DISABLE, NV50_PARK_FINI), NV50_OK);
    nv50_core_close(&core);
    free(list);
}

/* DISP_RESCAN (a screen plugged in or pulled while Windows runs): the
 * ports but the primary's are looked at again, nothing is touched; the
 * next mode set applies it, and head 0 stays where the session put it
 * while the requests name the same primary. */
static void rescan_fresh(const u8 *e0, u32 l0, const u8 *e1, u32 l1)
{
    struct nv50_mode_list_out *list = malloc(sizeof *list);
    struct nv50_mode_list_in li;
    memset(&nv50_disp_hooks, 0, sizeof nv50_disp_hooks);
    memset(&nv50_native_hooks, 0, sizeof nv50_native_hooks);
    CHECK(test_bringup(&core, NULL, 1) == NV50_OK);
    fake_vbios_display();
    CHECK_EQ(load_rom_into_prom(), 0);
    nv50_disp_hooks.fake_update_done = 1;
    nv50_native_hooks.edid[0] = e0; nv50_native_hooks.edid_len[0] = l0;
    nv50_native_hooks.edid[1] = e1; nv50_native_hooks.edid_len[1] = l1;
    li.primary = 1; li.reserved = 0;
    CHECK_EQ(nv50_mode_list(&core, &li, list), NV50_OK);
    free(list);
}

/* Before a full-screen DOS box (nv50_native_dos_prepare, the mini-VDD's
 * PRE_HIRES_TO_VGA): the second screen's outputs join head 0 or head 1
 * goes off, then the release finds nothing more to park; a second release
 * (nv50.drv's SwitchToBgnd) is answered at once. */
static void dos_two_screens(struct nv50_mode_set_in *in)
{
    struct nv50_mode_set_out out;
    /* the capture card (digital) on port 1, an analog screen on port 2 */
    rescan_fresh(edid_ms2130, 256, edid_ev2436w, 128);
    memset(in, 0, sizeof *in);
    in->id = 8; in->primary = 1; in->secondary = 1; in->scale1 = in->scale2 = NV50_SCALE_ASPECT;
    fake_armed_1080p();
    fake_set_reg(0x610b6c, 0x00000002);                  /* DAC2 armed to head 1 */
    fake_set_reg(0x611014, 65000 | (2u << 22));
    fake_set_reg(0x61103c, 806u << 16 | 1344);
    CHECK_EQ(nv50_mode_set(&core, in, &out), NV50_OK);
    CHECK_EQ(out.primary, 1); CHECK_EQ(out.secondary, 2); CHECK_EQ(out.sec_why, NV50_SEC_UP);
}

/* The safe set before give-up B (core/disp/design.md 16) */
static void test_safe_set(void)
{
    struct nv50_mode_set_in in;
    struct nv50_mode_set_out out;
    struct nv50_native *n;
    u32 inits;

    /* the safe set (robustness D2): two sets fail on a healthy engine with
     * the second screen up: the third, head 0 alone without cursor
     * channels and without the second screen, brings the mode up; the
     * next release and set bring both back */
    dos_two_screens(&in);
    if (!(n = core.native)) return;
    CHECK(n->head[1].on);
    CHECK(core.disp->curs.init);
    inits = n->inits;
    nv50_disp_hooks.fail_set = 2;
    fake_log_clear();
    fake_armed_1080p();
    fake_set_reg(0x610b6c, 0);                           /* the armed state the safe set's UPDATE leaves: DAC2 off head 1 */
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(n->state, NV50_DISPS_UP);
    CHECK_EQ(n->safe_sets, 1);
    CHECK_EQ(n->inits, inits + 2);                       /* rung 1's and the safe set's */
    CHECK(core.disp != NULL && !core.disp->curs.init && !core.disp->curs1.init);
    CHECK(!core.disp_no_curs);
    CHECK(!n->head[1].on);
    CHECK_EQ(out.secondary, 0);
    CHECK_EQ(out.sec_why, NV50_SEC_FAILED);
    CHECK_EQ(out.fb_offset, NV50_NATIVE_FB_OFFSET);
    CHECK_EQ(out.width, 1024);
    CHECK_EQ(nv50_native_curs_lin(&core), 0);
    CHECK_EQ(fake_log_count("rung 1 (re-init) failed at the mode set"), 1);
    CHECK_EQ(fake_log_count("-> the safe set"), 1);
    CHECK_EQ(fake_log_count("the safe set: the engine finished and initialised again without cursor channels"), 1);
    CHECK_EQ(fake_log_count("disp: no cursor channel (the safe set)"), 1);
    CHECK_EQ(fake_log_count("up through the safe set"), 1);
    CHECK_EQ(fake_log_count("give-up"), 0);
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_SWITCH, NV50_PARK_LEAVE), NV50_OK);
    fake_armed_1080p();
    fake_set_reg(0x610b6c, 0x00000002);                  /* DAC2 armed to head 1 again */
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK(core.disp->curs.init);
    CHECK(n->head[1].on);
    nv50_core_close(&core);
    memset(&nv50_disp_hooks, 0, sizeof nv50_disp_hooks);
    memset(&nv50_native_hooks, 0, sizeof nv50_native_hooks);

}

static void test_dos_prepare(void)
{
    struct nv50_mode_set_in in;
    struct nv50_mode_set_out out;
    struct nv50_native *n;
    u32 h0, h1, rel;

    /* 1: the same picture: head 0 takes the second screen's DAC too */
    dos_two_screens(&in);
    n = core.native;
    h0 = n->head[0].outps; h1 = n->head[1].outps;
    CHECK(h0 && h1 && !(h0 & h1));
    fake_set_reg(0x610b6c, 0x00000001);                  /* DAC2 armed to head 0 after the UPDATE */
    fake_log_clear();
    CHECK_EQ(nv50_native_dos_prepare(&core, NV50_DOS2ND_SAME), NV50_OK);
    CHECK_EQ(fake_log_count("DAC2 <- head 0"), 1);
    CHECK_EQ(fake_log_count("head 1 -> off"), 1);
    CHECK_EQ(n->head[0].outps, h0 | h1);
    CHECK(!n->head[1].on);
    CHECK_EQ(n->state, NV50_DISPS_UP);
    CHECK_EQ(nv50_native_dos_prepare(&core, NV50_DOS2ND_SAME), NV50_OK);     /* again: nothing to do */
    CHECK_EQ(fake_log_count("head 1 -> off"), 1);
    rel = n->releases;
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_SWITCH, NV50_PARK_LEAVE), NV50_OK);
    CHECK_EQ(n->releases, rel + 1);
    CHECK_EQ(fake_log_count("turned off first"), 0);     /* the release had no head 1 to park */
    CHECK(core.disp && core.disp->released);
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_SWITCH, NV50_PARK_LEAVE), NV50_OK);   /* nv50.drv's, later */
    CHECK_EQ(n->releases, rel + 1);
    CHECK_EQ(fake_log_count("released already"), 1);
    CHECK_EQ(nv50_native_dos_prepare(&core, NV50_DOS2ND_SAME), NV50_OK);     /* released: nothing */
    /* the way back: both heads again */
    fake_set_reg(0x610b6c, 0x00000002);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.secondary, 2); CHECK_EQ(out.sec_why, NV50_SEC_UP);
    CHECK_EQ(n->head[0].outps, h0); CHECK_EQ(n->head[1].outps, h1);
    nv50_core_close(&core);

    /* 2: dark: head 1 off, head 0's outputs as they were */
    dos_two_screens(&in);
    n = core.native;
    h0 = n->head[0].outps;
    fake_set_reg(0x610b6c, 0);
    fake_log_clear();
    CHECK_EQ(nv50_native_dos_prepare(&core, NV50_DOS2ND_DARK), NV50_OK);
    CHECK_EQ(fake_log_count("turned off first"), 1);
    CHECK_EQ(fake_log_count("DAC2 <- head 0"), 0);
    CHECK_EQ(n->head[0].outps, h0); CHECK(!n->head[1].on);
    nv50_core_close(&core);

    /* the release for a DOS box does it itself (nv50.drv's SwitchToBgnd
     * before the mini-VDD's call: a VBE program coming back); a release for
     * Disable turns head 1 off whatever the setting */
    dos_two_screens(&in);
    n = core.native;
    h0 = n->head[0].outps; h1 = n->head[1].outps;
    core.dos_second = NV50_DOS2ND_SAME;
    fake_set_reg(0x610b6c, 0x00000001);
    fake_log_clear();
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_SWITCH, NV50_PARK_LEAVE), NV50_OK);
    CHECK_EQ(fake_log_count("DAC2 <- head 0"), 1);
    CHECK_EQ(fake_log_count("turned off first"), 0);
    fake_set_reg(0x610b6c, 0x00000002);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(n->head[0].outps, h0); CHECK_EQ(n->head[1].outps, h1);
    fake_set_reg(0x610b6c, 0);
    fake_log_clear();
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_DISABLE, NV50_PARK_LEAVE), NV50_OK);
    CHECK_EQ(fake_log_count("DAC2 <- head 0"), 0);
    CHECK_EQ(fake_log_count("turned off first"), 1);
    nv50_core_close(&core);

    /* 3: the VBIOS there first: nothing pushed; a value that is no setting */
    dos_two_screens(&in);
    n = core.native;
    fake_log_clear();
    CHECK_EQ(nv50_native_dos_prepare(&core, 2), NV50_ERR_INVAL);
    fake_set_reg(0x6194e8, 0x00000803);
    CHECK_EQ(nv50_native_dos_prepare(&core, NV50_DOS2ND_SAME), NV50_ERR_BUSY);
    CHECK(n->head[1].on);
    CHECK_EQ(fake_log_count("disp: head"), 0);
    nv50_core_close(&core);
    memset(&nv50_disp_hooks, 0, sizeof nv50_disp_hooks);
    memset(&nv50_native_hooks, 0, sizeof nv50_native_hooks);
}

static void test_rescan(void)
{
    struct nv50_mode_set_in in;
    struct nv50_mode_set_out out;
    struct nv50_disp_rescan_out rs;
    struct nv50_disp_ports_out po;
    struct nv50_native *n;

    CHECK_EQ(NV50_IOCTL_DISP_RESCAN, 0x4f);
    CHECK_EQ(sizeof(struct nv50_disp_rescan_out), 16);

    /* the EdidTest read (the VxD's probe hook): every port's EDID read and
     * logged once more, the primary's too, nothing kept */
    rescan_fresh(edid_ms2130, 256, NULL, 0);
    n = core.native;
    fake_log_clear();
    nv50_native_hooks.edid[0] = edid_ev2436w; nv50_native_hooks.edid_len[0] = 128;
    nv50_native_edid_test(&core);
    CHECK_EQ(fake_log_count("EdidTest: port 1's DDC lines read once more"), 1);
    CHECK_EQ(fake_log_count("EdidTest: port 2's DDC lines read once more"), 1);
    CHECK_EQ(fake_log_count("native: port 1 (i2c"), 1);
    CHECK_EQ(fake_log_count("EV2436W"), 1);
    CHECK_EQ(fake_log_count("native: port 2 (i2c"), 1);                  /* "no EDID" */
    CHECK_EQ(fake_log_count("EdidTest: port 1: address 0x50 acknowledged"), 1);
    CHECK_EQ(fake_log_count("EdidTest: port 2: address 0x50 not acknowledged"), 1);  /* the fake card's bus */
    CHECK_EQ(n->port[0].screen, NV50_SCREEN_DIGITAL);                    /* the capture card's, kept */
    CHECK(!n->port[1].caps.valid);
    nv50_core_close(&core);

    /* 1: the capture card on port 1 at boot, the second screen wanted;
     * the EIZO plugged into port 2 later, pulled again */
    rescan_fresh(edid_ms2130, 256, NULL, 0);
    n = core.native;
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);    /* before any set: looked at, nothing new */
    CHECK_EQ(rs.state, NV50_DISPS_AVAIL); CHECK_EQ(rs.changed, 0); CHECK_EQ(rs.stale, 0); CHECK_EQ(rs.screens, 1);
    memset(&in, 0, sizeof in);
    in.id = 8; in.primary = 1; in.secondary = 1; in.scale1 = in.scale2 = NV50_SCALE_ASPECT;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 1); CHECK_EQ(out.secondary, 0); CHECK_EQ(out.sec_why, NV50_SEC_NOSCREEN);
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 0); CHECK_EQ(rs.stale, 0); CHECK_EQ(rs.screens, 1);
    nv50_native_hooks.edid[1] = edid_ev2436w; nv50_native_hooks.edid_len[1] = 128;
    nv50_native_hooks.edid[0] = NULL; nv50_native_hooks.edid_len[0] = 0;     /* the primary's port is not read again */
    fake_log_clear();
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.state, NV50_DISPS_UP); CHECK_EQ(rs.changed, 1); CHECK_EQ(rs.stale, 1); CHECK_EQ(rs.screens, 2);
    CHECK_EQ(fake_log_count("rescan: port 2:"), 2);
    CHECK_EQ(n->port[0].screen, NV50_SCREEN_DIGITAL);
    CHECK_EQ(n->port[1].screen, NV50_SCREEN_ANALOG);
    CHECK_EQ(nv50_disp_ports(&core, &po), NV50_OK);
    CHECK_EQ(po.screens, 2); CHECK_EQ(po.port[1].screen, NV50_SCREEN_ANALOG); CHECK_EQ(po.port[1].pref_width, 1920);
    CHECK_EQ(po.secondary, 0);                           /* no head touched */
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);    /* again: nothing new, still stale */
    CHECK_EQ(rs.changed, 0); CHECK_EQ(rs.stale, 1);
    fake_set_reg(0x610b6c, 0x00000002);                  /* DAC2 armed to head 1 */
    fake_set_reg(0x611014, 65000 | (2u << 22));          /* head 1's armed clock and raster */
    fake_set_reg(0x61103c, 806u << 16 | 1344);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 1); CHECK_EQ(out.secondary, 2); CHECK_EQ(out.sec_why, NV50_SEC_UP);
    CHECK_EQ(out.sec_width, 1024); CHECK_EQ(out.sec_height, 768);       /* the test's EIZO EDID is its analog one */
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 0); CHECK_EQ(rs.stale, 0); CHECK_EQ(rs.screens, 2);
    /* pulled while head 1 shows the desktop on it: the DAC a head drives
     * cannot be load tested, so its DDC lines decide. One rescan without
     * an answer keeps the screen (a bad read turns no head off), the
     * second in a row takes it away (core/disp/design.md 14) */
    nv50_native_hooks.edid[1] = NULL; nv50_native_hooks.edid_len[1] = 0;
    fake_log_clear();
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 0); CHECK_EQ(rs.stale, 0); CHECK_EQ(rs.screens, 2);
    CHECK_EQ(n->port[1].screen, NV50_SCREEN_ANALOG); CHECK(n->port[1].caps.valid);
    CHECK_EQ(n->port[1].ddc_silent, 1);
    CHECK_EQ(fake_log_count("port 2: no answer on the DDC lines (1 of 2 in a row): \"ENC EV2436W\" stays listed"), 1);
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 1); CHECK_EQ(rs.stale, 1); CHECK_EQ(rs.screens, 1);
    CHECK_EQ(n->port[1].screen, NV50_SCREEN_NONE); CHECK(!n->port[1].caps.valid); CHECK(n->port[1].pulled);
    CHECK_EQ(fake_log_count("port 2: no answer on the DDC lines in 2 rescans in a row: \"ENC EV2436W\" is gone"), 1);
    CHECK_EQ(fake_log_count("rescan: port 2: analog screen \"ENC EV2436W\" -> none screen \"nothing\""), 1);
    /* head 1 still drives DAC2 until the next mode set: that is not "a
     * screen without EDID" (the settings escape rescans before its set) */
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 0); CHECK_EQ(rs.stale, 1); CHECK_EQ(rs.screens, 1);
    CHECK_EQ(n->port[1].screen, NV50_SCREEN_NONE);
    fake_set_reg(0x610b6c, 0);                           /* DAC2 detached after the UPDATE */
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 1); CHECK_EQ(out.secondary, 0); CHECK_EQ(out.sec_why, NV50_SEC_NOSCREEN);
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);    /* the idle DAC's load test: nothing */
    CHECK_EQ(rs.changed, 0); CHECK_EQ(rs.stale, 0); CHECK_EQ(rs.screens, 1);
    CHECK(!n->port[1].pulled);
    /* plugged in again: found at the next rescan, head 1 on it again */
    nv50_native_hooks.edid[1] = edid_ev2436w; nv50_native_hooks.edid_len[1] = 128;
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 1); CHECK_EQ(rs.stale, 1); CHECK_EQ(rs.screens, 2);
    fake_set_reg(0x610b6c, 0x00000002);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.secondary, 2); CHECK_EQ(out.sec_why, NV50_SEC_UP);
    /* a bad read with the DDC answering keeps the screen, one line for a
     * run of them; one silent rescan between good reads starts over */
    nv50_native_hooks.edid[1] = NULL; nv50_native_hooks.edid_len[1] = 0;
    nv50_native_hooks.ddc_ack[1] = 1;
    fake_log_clear();
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 0); CHECK_EQ(rs.stale, 0); CHECK_EQ(rs.screens, 2);
    CHECK_EQ(n->port[1].screen, NV50_SCREEN_ANALOG); CHECK(n->port[1].caps.valid);
    CHECK_EQ(n->port[1].ddc_silent, 0); CHECK_EQ(n->port[1].edid_misses, 3);
    CHECK_EQ(fake_log_count("port 2: still plugged in, the EDID did not read"), 1);
    nv50_native_hooks.ddc_ack[1] = 0;
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);    /* silent once */
    CHECK_EQ(rs.changed, 0); CHECK_EQ(n->port[1].ddc_silent, 1);
    nv50_native_hooks.edid[1] = edid_ev2436w; nv50_native_hooks.edid_len[1] = 128;
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);    /* read again: the count starts over */
    CHECK_EQ(rs.changed, 0); CHECK_EQ(n->port[1].ddc_silent, 0); CHECK_EQ(n->port[1].edid_misses, 0);
    nv50_native_hooks.edid[1] = NULL; nv50_native_hooks.edid_len[1] = 0;
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 0); CHECK_EQ(rs.screens, 2); CHECK_EQ(n->port[1].ddc_silent, 1);
    /* released to the VBIOS (a DOS box): not looked at */
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_SWITCH, NV50_PARK_LEAVE), NV50_OK);
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.state, NV50_DISPS_RELEASED); CHECK_EQ(rs.changed, 0); CHECK_EQ(rs.screens, 2);
    CHECK(n->port[1].caps.valid); CHECK_EQ(n->port[1].ddc_silent, 1);
    nv50_core_close(&core);

    /* a screen without EDID (the load test's, as RescanTest makes one) on
     * a DAC head 1 drives stays listed whatever its DDC lines do: the
     * accepted limit */
    rescan_fresh(edid_ms2130, 256, NULL, 0);
    n = core.native;
    memset(&in, 0, sizeof in);
    in.id = 8; in.primary = 1; in.secondary = 1; in.scale1 = in.scale2 = NV50_SCALE_ASPECT;
    fake_armed_1080p();
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    nv50_native_hooks.load[1] = 1;
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 1); CHECK_EQ(rs.screens, 2);
    CHECK_EQ(n->port[1].screen, NV50_SCREEN_ANALOG); CHECK(!n->port[1].caps.valid);
    fake_set_reg(0x610b6c, 0x00000002);                  /* DAC2 armed to head 1 */
    fake_set_reg(0x611014, 65000 | (2u << 22));
    fake_set_reg(0x61103c, 806u << 16 | 1344);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.secondary, 2); CHECK_EQ(out.sec_why, NV50_SEC_UP);
    nv50_native_hooks.load[1] = 0;                       /* "pulled": the driven DAC is not tested */
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 0); CHECK_EQ(rs.stale, 0); CHECK_EQ(rs.screens, 2);
    CHECK_EQ(n->port[1].screen, NV50_SCREEN_ANALOG); CHECK(!n->port[1].pulled);
    nv50_core_close(&core);

    /* 2: the EIZO alone on port 2 at boot (the primary although the
     * setting says port 1), the capture card plugged into port 1 later:
     * the desktop stays on port 2 until a request names another primary */
    rescan_fresh(NULL, 0, edid_ev2436w, 128);
    n = core.native;
    memset(&in, 0, sizeof in);
    in.id = 8; in.primary = 1; in.secondary = 1; in.scale1 = in.scale2 = NV50_SCALE_ASPECT;
    fake_set_reg(0x610b6c, 0x00000001);                  /* DAC2 on head 0 (the test's EIZO EDID is its analog one) */
    fake_set_reg(0x610ad4, 65000 | (2u << 22));
    fake_set_reg(0x610afc, 806u << 16 | 1344);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 2); CHECK_EQ(out.sec_why, NV50_SEC_NOSCREEN);
    nv50_native_hooks.edid[0] = edid_ms2130; nv50_native_hooks.edid_len[0] = 256;
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 1); CHECK_EQ(rs.stale, 1); CHECK_EQ(rs.screens, 2);
    fake_set_reg(0x610b74, 0x00000102);                  /* SOR0 on head 1 */
    fake_set_reg(0x611014, 148500 | (2u << 22));
    fake_set_reg(0x61103c, 0x04650898);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 2); CHECK_EQ(out.secondary, 1); CHECK_EQ(out.sec_why, NV50_SEC_UP);
    in.primary = 2;                                      /* the tab names port 2: the same */
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 2); CHECK_EQ(out.secondary, 1);
    nv50_native_hooks.edid[0] = NULL; nv50_native_hooks.edid_len[0] = 0;     /* the capture card pulled */
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);    /* its DDC silent once: still listed */
    CHECK_EQ(rs.changed, 0); CHECK_EQ(rs.stale, 0); CHECK_EQ(rs.screens, 2);
    CHECK_EQ(n->port[0].screen, NV50_SCREEN_DIGITAL);
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);    /* twice: gone */
    CHECK_EQ(rs.changed, 1); CHECK_EQ(rs.stale, 1); CHECK_EQ(rs.screens, 1);
    CHECK_EQ(n->port[0].screen, NV50_SCREEN_NONE);
    fake_set_reg(0x610b74, 0);                           /* SOR0 detached after the UPDATE */
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 2); CHECK_EQ(out.secondary, 0); CHECK_EQ(out.sec_why, NV50_SEC_NOSCREEN);
    nv50_native_hooks.edid[0] = edid_ms2130; nv50_native_hooks.edid_len[0] = 256;   /* and back */
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 1); CHECK_EQ(rs.stale, 1); CHECK_EQ(rs.screens, 2);
    in.primary = 1;                                      /* the tab names port 1 again: now it moves */
    fake_armed_1080p();
    fake_set_reg(0x610b6c, 0x00000002);                  /* DAC2 armed to head 1 */
    fake_set_reg(0x611014, 65000 | (2u << 22));          /* head 1's armed clock and raster */
    fake_set_reg(0x61103c, 806u << 16 | 1344);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 1); CHECK_EQ(out.secondary, 2); CHECK_EQ(out.sec_why, NV50_SEC_UP);
    nv50_core_close(&core);

    /* 3: nothing at boot (port 1 driven blind), a screen plugged into
     * port 2: it becomes the second screen, port 1 stays blind */
    rescan_fresh(NULL, 0, NULL, 0);
    n = core.native;
    CHECK(n->blind);
    memset(&in, 0, sizeof in);
    in.id = 8; in.secondary = 1; in.scale2 = NV50_SCALE_ASPECT;
    fake_set_reg(0x610b64, 0x00000001);
    fake_set_reg(0x610b74, 0x00000101);
    fake_set_reg(0x610ad4, 65000 | (2u << 22));
    fake_set_reg(0x610afc, 806u << 16 | 1344);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 1); CHECK_EQ(out.sec_why, NV50_SEC_NOSCREEN);
    nv50_native_hooks.edid[1] = edid_ev2436w; nv50_native_hooks.edid_len[1] = 128;
    nv50_native_hooks.edid[0] = edid_ms2130; nv50_native_hooks.edid_len[0] = 256;   /* not read: the primary's */
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 1); CHECK_EQ(rs.stale, 1); CHECK_EQ(rs.screens, 1);
    CHECK(n->blind);
    CHECK_EQ(n->port[0].screen, NV50_SCREEN_NONE);
    fake_set_reg(0x610b6c, 0x00000002);                  /* DAC2 armed to head 1 */
    fake_set_reg(0x611014, 65000 | (2u << 22));          /* head 1's armed clock and raster */
    fake_set_reg(0x61103c, 806u << 16 | 1344);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 1); CHECK_EQ(out.out_width, 1024);
    CHECK_EQ(n->head[0].outps, (1u << 0) | (1u << 1));
    CHECK_EQ(out.secondary, 2); CHECK_EQ(out.sec_why, NV50_SEC_UP); CHECK_EQ(out.sec_width, 1024);  /* analog: the mode's own timing */
    nv50_core_close(&core);
    memset(&nv50_disp_hooks, 0, sizeof nv50_disp_hooks);
    memset(&nv50_native_hooks, 0, sizeof nv50_native_hooks);
}

/* A CRT's EDID 1.3 (synthetic): analog input, no GTF, preferred timing
 * DMT 1024x768 at 85 Hz (94.5 MHz, 1376 x 808), range limits 50-120 Hz,
 * 30-96 kHz, 160 MHz, a name descriptor; the checksum made. */
static void crt_edid(u8 *e, u32 pref_clock_10khz)
{
    static const u8 head[8] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };
    static const u8 range[18] = { 0, 0, 0, 0xfd, 0, 50, 120, 30, 96, 16, 0x00, 0x0a, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20 };
    static const u8 name[18] = { 0, 0, 0, 0xfc, 0, 'C', 'R', 'T', ' ', 'T', 'E', 'S', 'T', 0x0a, 0x20, 0x20, 0x20, 0x20 };
    u8 *d = e + 54, sum = 0;
    u32 i;
    memset(e, 0, 128);
    memcpy(e, head, 8);
    e[8] = 0x0e; e[9] = 0x14;                            /* a manufacturer id */
    e[18] = 1; e[19] = 3;                                /* EDID 1.3 */
    e[20] = 0x68;                                        /* analog, 0.7 V */
    e[21] = 40; e[22] = 30;
    e[24] = 0xea & ~1u;                                  /* no default GTF */
    e[35] = 0x21; e[36] = 0x08;                          /* established: 640x480@60, 800x600@60, 1024x768@60 */
    for (i = 38; i < 54; i++) e[i] = 1;                  /* no standard timings */
    d[0] = (u8)pref_clock_10khz; d[1] = (u8)(pref_clock_10khz >> 8);
    d[2] = 1024 & 0xff; d[3] = 352 & 0xff; d[4] = (u8)((1024 >> 8) << 4 | (352 >> 8));
    d[5] = 768 & 0xff; d[6] = 40; d[7] = (u8)((768 >> 8) << 4);
    d[8] = 48; d[9] = 96; d[10] = (u8)(1 << 4 | 3); d[11] = 0;
    d[17] = 0x1e;                                        /* separate syncs, both positive (DMT 1024x768@85) */
    memcpy(e + 72, range, 18);
    memcpy(e + 90, name, 18);
    e[108 + 3] = 0x10;                                   /* a dummy descriptor */
    for (i = 0; i < 127; i++) sum = (u8)(sum + e[i]);
    e[127] = (u8)(0x100 - sum);
}

/* The refresh a screen gets when nobody chose one (the secondary; the
 * primary's "Optimal"): its preferred timing's rate, or the highest it
 * takes below that, clamped to what it takes (owner, 2026-11-09). The
 * EIZO EV2436W, an LCD on VGA preferring 1920x1200 at 60, got 75 at
 * 1024x768 as the secondary; a CRT preferring 85 gets 85. */
static void test_optimal(void)
{
    static struct nv50_port ports[NV50_NATIVE_PORTS];
    static u8 crt[128];
    u32 def, mask, i, lowest;
    FILE *f;

    /* the fixtures are the committed dumps, byte for byte (when ref/dumps is there) */
    {
        static u8 buf[256];
        static const struct { const char *path; const u8 *fix; u32 len; } bins[2] = {
            { "ref/dumps/2026-11-08-ev2436w-edid.bin", edid_ev2436w, 128 },
            { "ref/dumps/2026-11-08-ms2130-edid.bin", edid_ms2130, 256 },
        };
        for (i = 0; i < 2; i++) {
            size_t n;
            f = fopen(bins[i].path, "rb");
            if (!f) continue;
            n = fread(buf, 1, sizeof buf, f);
            fclose(f);
            CHECK(n >= bins[i].len && !memcmp(buf, bins[i].fix, bins[i].len));
        }
    }

    memset(ports, 0, sizeof ports);
    ports[0].id = 1; ports[1].id = 2;
    /* the EV2436W: 60 at every size it takes (75 fits at 1024x768 and below) */
    ports[1].screen = NV50_SCREEN_ANALOG;
    CHECK_EQ(nv50_edid_caps_parse(edid_ev2436w, 128, &ports[1].caps), 0);
    CHECK(ports[1].caps.preferred_valid);
    CHECK_EQ(nv50_timing_hz(&ports[1].caps.dtd[0]), 60);
    CHECK_EQ(ports[1].caps.dtd[0].hdisplay, 1920); CHECK_EQ(ports[1].caps.dtd[0].vdisplay, 1200);
    mask = nv50_native_port_rates(&ports[1], NV_FALSE, 1024, 768, &def);
    CHECK(mask & (1u << 5));                             /* 75 is inside its range... */
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1024, 768, NV50_REFRESH_OPTIMAL), 60);   /* ...60 is chosen */
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 640, 480, NV50_REFRESH_OPTIMAL), 60);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 800, 600, NV50_REFRESH_OPTIMAL), 60);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1280, 1024, NV50_REFRESH_OPTIMAL), 60);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1920, 1200, NV50_REFRESH_OPTIMAL), 60);   /* the preferred size */
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1024, 768, 75), 75);   /* a rate asked still counts */
    /* the capture card (digital): its preferred timing whatever is asked */
    ports[0].screen = NV50_SCREEN_DIGITAL;
    CHECK_EQ(nv50_edid_caps_parse(edid_ms2130, 256, &ports[0].caps), 0);
    CHECK_EQ(nv50_native_pick_hz(&ports[0], NV_FALSE, 1024, 768, NV50_REFRESH_OPTIMAL), 60);

    /* a CRT preferring 1024x768 at 85 */
    crt_edid(crt, 9450);
    CHECK_EQ(nv50_edid_block_ok(crt, NV_TRUE), 0);
    CHECK_EQ(nv50_edid_caps_parse(crt, 128, &ports[1].caps), 0);
    CHECK(!ports[1].caps.digital); CHECK(ports[1].caps.range); CHECK(!ports[1].caps.gtf);
    CHECK_EQ(ports[1].caps.vmin, 50); CHECK_EQ(ports[1].caps.vmax, 120);
    CHECK_EQ(ports[1].caps.hmin, 30); CHECK_EQ(ports[1].caps.hmax, 96);
    CHECK(ports[1].caps.preferred_valid);
    CHECK_EQ(nv50_timing_hz(&ports[1].caps.dtd[0]), 85);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1024, 768, NV50_REFRESH_OPTIMAL), 85);   /* the preferred size */
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 640, 480, NV50_REFRESH_OPTIMAL), 85);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 800, 600, NV50_REFRESH_OPTIMAL), 85);
    mask = nv50_native_port_rates(&ports[1], NV_FALSE, 640, 480, &def);
    CHECK_EQ(mask, (1u << 1) | (1u << 4) | (1u << 5) | (1u << 6));   /* DMT 640x480: 60, 72, 75, 85 */
    /* 1280x1024: 85 is DMT 91.1 kHz, 157.5 MHz (inside); 1600x1200: 85 is
     * 106.3 kHz, 75 is 202.5 MHz over the 160, 60 is 162 MHz too: nothing */
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1280, 1024, NV50_REFRESH_OPTIMAL), 85);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1600, 1200, NV50_REFRESH_OPTIMAL), 0);
    /* the range clamps: an EDID whose range stops at 75 gets 75, the
     * highest it takes below its preferred rate */
    ports[1].caps.vmax = 75;
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 800, 600, NV50_REFRESH_OPTIMAL), 75);
    ports[1].caps.vmax = 120;
    /* a preferred rate under everything it takes: the lowest it takes */
    crt_edid(crt, 4725);                                 /* 47.25 MHz over 1376 x 808: 42 Hz */
    CHECK_EQ(nv50_edid_caps_parse(crt, 128, &ports[1].caps), 0);
    CHECK_EQ(nv50_timing_hz(&ports[1].caps.dtd[0]), 42);
    mask = nv50_native_port_rates(&ports[1], NV_FALSE, 800, 600, &def);
    for (i = 0, lowest = 0; i < NV50_REFRESH_N && !lowest; i++) if (mask & (1u << i)) lowest = NV50_REFRESH_RATE(i);
    CHECK_EQ(lowest, 56);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 800, 600, NV50_REFRESH_OPTIMAL), 56);
    /* a CRT preferring 60 (66.71 MHz over 1376 x 808) gets 60 at every
     * size, though 72, 75 and 85 fit; without a preferred timing the
     * highest it takes */
    crt_edid(crt, 6671);
    CHECK_EQ(nv50_edid_caps_parse(crt, 128, &ports[1].caps), 0);
    CHECK_EQ(nv50_timing_hz(&ports[1].caps.dtd[0]), 60);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 800, 600, NV50_REFRESH_OPTIMAL), 60);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1024, 768, NV50_REFRESH_OPTIMAL), 60);
    ports[1].caps.preferred_valid = NV_FALSE;
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 800, 600, NV50_REFRESH_OPTIMAL), 85);
    /* no EDID: the cap (60) */
    nv50_edid_caps_none(&ports[1].caps);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1024, 768, NV50_REFRESH_OPTIMAL), 60);
    /* blind: the cap whatever the EDID prefers */
    CHECK_EQ(nv50_native_pick_hz(&ports[0], NV_TRUE, 800, 600, NV50_REFRESH_OPTIMAL), 60);
}

/* the policy's pure decisions for one port */
static void test_policy(void)
{
    static struct nv50_port ports[NV50_NATIVE_PORTS];
    struct nv50_disp_timing t;
    u32 why, def, mask;
    memset(ports, 0, sizeof ports);
    ports[0].id = 1; ports[1].id = 2;
    /* the primary: the only screen, else the preference */
    CHECK_EQ(nv50_native_primary(ports, 2), 0);          /* none: port 1 (blind) */
    ports[1].screen = NV50_SCREEN_ANALOG;
    CHECK_EQ(nv50_native_primary(ports, 1), 1);          /* the only screen, whatever the preference */
    ports[0].screen = NV50_SCREEN_DIGITAL;
    CHECK_EQ(nv50_native_primary(ports, 1), 0);
    CHECK_EQ(nv50_native_primary(ports, 2), 1);
    CHECK_EQ(nv50_native_primary(ports, 0), 0);
    CHECK_EQ(nv50_native_primary(ports, 7), 0);
    ports[1].screen = NV50_SCREEN_NONE;
    CHECK_EQ(nv50_native_primary(ports, 2), 0);
    /* digital: the preferred timing whatever the size and rate */
    CHECK_EQ(nv50_edid_caps_parse(edid_ms2130, 256, &ports[0].caps), 0);
    CHECK_EQ(nv50_native_port_timing(&ports[0], NV_FALSE, 640, 480, 85, &t, &why), 0);
    CHECK_EQ(t.hdisplay, 1920); CHECK_EQ(t.clock, 148500);
    CHECK_EQ(nv50_native_pick_hz(&ports[0], NV_FALSE, 1920, 1200, 75), 60);
    mask = nv50_native_port_rates(&ports[0], NV_FALSE, 1600, 1200, &def);
    CHECK_EQ(mask, 1u << 1); CHECK_EQ(def, 60);
    /* a digital screen whose preferred timing needs dual link: the largest
     * listed DTD one link carries */
    CHECK_EQ(ports[0].caps.ndtd, 3);                     /* 1080p, and two 2560x1440 from the CEA block (241.7, 256.25 MHz) */
    ports[0].caps.dtd[1] = ports[0].caps.dtd[0];
    ports[0].caps.dtd[0].clock = 241500;
    CHECK_EQ(nv50_native_port_timing(&ports[0], NV_FALSE, 640, 480, 60, &t, &why), 0);
    CHECK_EQ(t.clock, 148500); CHECK_EQ(t.hdisplay, 1920);
    ports[0].caps.ndtd = 1;
    CHECK_EQ(nv50_native_port_timing(&ports[0], NV_FALSE, 640, 480, 60, &t, &why), -1);
    CHECK_EQ(why, NV50_NATIVE_WHY_CARD);
    /* analog: the EIZO */
    ports[1].screen = NV50_SCREEN_ANALOG;
    CHECK_EQ(nv50_edid_caps_parse(edid_ev2436w, 128, &ports[1].caps), 0);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1024, 768, 0), 60);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1024, 768, 75), 75);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1024, 768, 72), 70);   /* 72 is not DMT at 1024x768: below it */
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1024, 768, 50), 60);   /* nothing below: the lowest above */
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1024, 768, NV50_REFRESH_OPTIMAL), 60);
    CHECK_EQ(nv50_native_port_timing(&ports[1], NV_FALSE, 1024, 768, 85, &t, &why), -1);
    CHECK_EQ(why, NV50_EDID_WHY_VFREQ);
    CHECK_EQ(nv50_native_port_timing(&ports[1], NV_FALSE, 1920, 1080, 70, &t, &why), -1);
    CHECK_EQ(why, NV50_EDID_WHY_NOGTF);                  /* GTF, inside the range, but not declared */
    CHECK_EQ(nv50_native_port_timing(&ports[1], NV_FALSE, 1920, 1200, 60, &t, &why), 0);
    CHECK_EQ(t.clock, 193250);
    /* a CRT that declares GTF gets the GTF rates inside its range */
    ports[1].caps.gtf = NV_TRUE;
    CHECK_EQ(nv50_native_port_timing(&ports[1], NV_FALSE, 1920, 1080, 70, &t, &why), 0);
    mask = nv50_native_port_rates(&ports[1], NV_FALSE, 640, 480, &def);
    CHECK(mask & (1u << 2));                             /* 640x480@65 (GTF) */
    /* the card's DAC limit */
    ports[1].caps.range = NV_FALSE;
    ports[1].caps.vmax = 200;
    /* no EDID: the cap */
    nv50_edid_caps_none(&ports[1].caps);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1024, 768, 85), 60);
    CHECK_EQ(nv50_native_pick_hz(&ports[1], NV_FALSE, 1280, 1024, 60), 0);
    /* blind: the cap, whatever the EDID says */
    CHECK_EQ(nv50_native_pick_hz(&ports[0], NV_TRUE, 1920, 1080, 60), 0);
    CHECK_EQ(nv50_native_pick_hz(&ports[0], NV_TRUE, 800, 600, 0), 60);
}

/* ---------------------------------------------------------------- the boards' sockets */

/* A board's DCB (its entries' two words each, as the ROM has them) and
 * connector table (its entries), put into the loaded ROM's own tables, and
 * the ports they make */
struct board {
    const char *name;
    u32 pci_id, subsys;
    u32 dcb[10];                    /* entries 0-4, the rest end the table */
    u32 conn[6];                    /* the entries' four bytes, little-endian; 0xff ends it */
    struct { u32 dac, tmds, i2c, socket; } port[3];
    u32 dac_or[3], sor_or[3];       /* the DAC and the SOR of each port */
};
#define NO 0xffffffffu
static const struct board boards[5] = {
    { "GeForce 9800 GT", 0x061410deu, 0,        /* VBIOS 62.92.63.00.10 */
      { 0x04011310, 0x00000028, 0x02000300, 0x00020028, 0x01000302, 0x00020030, 0x02022322, 0x00020010, 0xff, 0 },
      { 0x00000100, 0x00001030, 0x00002261, 0xff, 0xff, 0xff },
      { { 1, 2, 0, NV50_SOCKET_DVI }, { 0, NO, 1, NV50_SOCKET_VGA }, { NO, 3, 2, NV50_SOCKET_HDMI } },
      { 2, 4, 0 }, { 1, 0, 2 } },
    { "GeForce GTS 250", 0x061510deu, 0,        /* VBIOS 62.92.af.00.0b */
      { 0x02000300, 0x00000028, 0x01000302, 0x00020030, 0x04011310, 0x00000028, 0x02011312, 0x00020030, 0xff, 0 },
      { 0x00001030, 0x00002130, 0xff, 0xff, 0xff, 0xff },
      { { 0, 1, 0, 0 }, { 2, 3, 1, 0 }, { NO, NO, NO, 0 } },
      { 2, 4, 0 }, { 1, 2, 0 } },
    { "GeForce 8800 GT", 0x061110deu, 0,        /* VBIOS 62.92.12.00.04: connector 2 is its TV output */
      { 0x02000300, 0x00000028, 0x01000302, 0x00000030, 0x04011310, 0x00000028, 0x02011312, 0x00000030, 0x010223f1, 0x00c0c080 },
      { 0x00001030, 0x00002130, 0x00000210, 0x00000211, 0x00000213, 0xff },
      { { 0, 1, 0, 0 }, { 2, 3, 1, 0 }, { NO, NO, NO, 0 } },
      { 2, 4, 0 }, { 1, 2, 0 } },
    { "XFX GeForce GTS 250", 0x061510deu, 0x26051682u,  /* VBIOS 62.92.79.00.06, its DCB repaired as nouveau does */
      { 0x02000300, 0x00000028, 0x01010312, 0x00020030, 0x04021310, 0x00000028, 0x02021322, 0x00020010, 0xff, 0 },
      { 0x00001030, 0x00002130, 0xff, 0xff, 0xff, 0xff },
      { { 2, 1, 1, 0 }, { NO, 3, 2, 0 }, { 0, NO, 0, 0 } },
      { 4, 0, 2 }, { 1, 2, 0 } },
    /* the reference 9800 GT with 1 GB: DVI-I and HDMI in the connector
     * table, but both connectors of the DCB analog and digital: no names */
    { "GeForce 9800 GT, reference board", 0x061410deu, 0,
      { 0x02000300, 0x00000028, 0x01000302, 0x00020030, 0x04011310, 0x00000028, 0x02011312, 0x00020030, 0x010223f1, 0x00c0c080 },
      { 0x00001030, 0x00002161, 0x00000210, 0x00000211, 0x00000213, 0xff },
      { { 0, 1, 0, 0 }, { 2, 3, 1, 0 }, { NO, NO, NO, 0 } },
      { 2, 4, 0 }, { 1, 2, 0 } },
};

static u32 prom_rd(u32 off, u32 n)
{
    u32 v = 0, i;
    for (i = 0; i < n; i++) v |= ((fake_reg(0x300000 + ((off + i) & ~3u)) >> (8 * ((off + i) & 3))) & 0xff) << (8 * i);
    return v;
}

static void prom_wr32(u32 off, u32 v)
{
    u32 i;
    for (i = 0; i < 4; i++) {
        u32 a = 0x300000 + ((off + i) & ~3u), s = 8 * ((off + i) & 3);
        fake_set_reg(a, (fake_reg(a) & ~(0xffu << s)) | ((v >> (8 * i)) & 0xff) << s);
    }
}

/* The fake card as board b, `mask` its ports with a screen: a digital one
 * where the port has a TMDS entry (`analog`: where it has a DAC), an analog
 * one on the others. `sor`, `dac`: the OR the VBIOS drives head 0 with at
 * takeover (~0 none). The probe has run. */
static struct nv50_native *board_up(const struct board *b, u32 mask, nv_bool analog, u32 sor, u32 dac)
{
    static struct nv50_mode_list_out list;
    u32 dcb, conn, hdr, cnt, i;
    memset(&nv50_disp_hooks, 0, sizeof nv50_disp_hooks);
    memset(&nv50_native_hooks, 0, sizeof nv50_native_hooks);
    CHECK(test_bringup(&core, NULL, 1) == NV50_OK);
    fake_vbios_display();
    for (i = 0; i < 2; i++) fake_set_reg(0x610b74 + i * 8, i == sor ? 0x00000101 : 0);
    for (i = 0; i < 3; i++) fake_set_reg(0x610b5c + i * 8, i == dac ? 0x00000001 : 0);
    CHECK_EQ(load_rom_into_prom(), 0);
    core.pci_id = b->pci_id;
    core.subsys = b->subsys;
    dcb = prom_rd(0x36, 2);
    hdr = prom_rd(dcb + 1, 1); cnt = prom_rd(dcb + 2, 1);
    CHECK_EQ(prom_rd(dcb, 1), 0x40); CHECK_EQ(prom_rd(dcb + 3, 1), 8);
    for (i = 0; i < cnt; i++) {
        prom_wr32(dcb + hdr + i * 8, i < 5 && b->dcb[2 * i] != 0xff ? b->dcb[2 * i] : 0x0000000e);
        prom_wr32(dcb + hdr + i * 8 + 4, i < 5 ? b->dcb[2 * i + 1] : 0);
    }
    conn = prom_rd(dcb + 0x14, 2);
    hdr = prom_rd(conn + 1, 1); cnt = prom_rd(conn + 2, 1);
    CHECK_EQ(prom_rd(conn, 1), 0x40); CHECK_EQ(prom_rd(conn + 3, 1), 4);
    for (i = 0; i < cnt; i++) prom_wr32(conn + hdr + i * 4, i < 6 ? b->conn[i] : 0xff);
    nv50_disp_hooks.fake_update_done = 1;
    for (i = 0; i < 3; i++) {
        nv_bool dig = b->port[i].tmds != NO && !(analog && b->port[i].dac != NO);
        if (!(mask & (1u << i))) continue;
        nv50_native_hooks.edid[i] = dig ? edid_ms2130 : edid_ev2436w;
        nv50_native_hooks.edid_len[i] = dig ? 256 : 128;
    }
    CHECK_EQ(nv50_mode_list(&core, NULL, &list), NV50_OK);
    return core.native;
}

/* what the engine shows armed after the UPDATE: head h's outputs are port
 * p's (a digital screen its SOR, an analog one its DAC; both: `blind`) */
static void board_arm(const struct board *b, const struct nv50_native *n, u32 h, u32 p, nv_bool blind)
{
    u32 i, k = h * 0x540;
    nv_bool dig = n->port[p].screen == NV50_SCREEN_DIGITAL;
    if (!h) {
        for (i = 0; i < 2; i++) fake_set_reg(0x610b74 + i * 8, 0);
        for (i = 0; i < 3; i++) fake_set_reg(0x610b5c + i * 8, 0);
    }
    for (i = 0; i < 2 && (dig || blind); i++) if (b->sor_or[p] & (1u << i)) fake_set_reg(0x610b74 + i * 8, 0x100u | 1u << h);
    for (i = 0; i < 3 && (!dig || blind); i++) if (b->dac_or[p] & (1u << i)) fake_set_reg(0x610b5c + i * 8, 1u << h);
    dig = dig && n->port[p].caps.valid;         /* without EDID: the desktop mode's timing */
    fake_set_reg(0x610ad4 + k, (dig ? 148500 : 65000) | (2u << 22));
    fake_set_reg(0x610afc + k, dig ? 0x04650898 : (806u << 16 | 1344));
}

static u32 board_outps(const struct board *b, const struct nv50_native *n, u32 p)
{
    return 1u << (n->port[p].screen == NV50_SCREEN_DIGITAL ? b->port[p].tmds : b->port[p].dac);
}

static void test_board(const struct board *b)
{
    struct nv50_mode_set_in in;
    struct nv50_mode_set_out out;
    struct nv50_disp_ports_out po;
    struct nv50_disp_rescan_out rs;
    struct nv50_native *n;
    struct nv50_info info;
    u32 have = 0, mask, pref, i, k;
    int before = fails;

    for (i = 0; i < 3; i++) if (b->port[i].dac != NO || b->port[i].tmds != NO) have |= 1u << i;
    /* every set of screens the board can have, each port named the primary:
     * with one screen that screen; with more the named port's, else the
     * lowest; the second screen the lowest other */
    for (mask = 1; mask < 8; mask++) {
        if (mask & ~have) continue;
        for (k = 0; k < 2; k++) {
            n = board_up(b, mask, k ? NV_TRUE : NV_FALSE, NO, NO);
            CHECK(n != NULL);
            if (!n) return;
            CHECK(!n->blind);
            CHECK_EQ(nv50_disp_ports(&core, &po), NV50_OK);
            CHECK_EQ(po.blind, 0);
            for (i = 0; i < 3; i++) {
                CHECK_EQ(n->port[i].dac_outp, b->port[i].dac); CHECK_EQ(n->port[i].tmds_outp, b->port[i].tmds);
                CHECK_EQ(n->port[i].i2c, b->port[i].i2c);
                CHECK_EQ(po.port[i].dcb_dac, b->port[i].dac); CHECK_EQ(po.port[i].dcb_tmds, b->port[i].tmds);
                CHECK_EQ(po.port[i].socket, b->port[i].socket);
                CHECK_EQ(po.port[i].screen != NV50_SCREEN_NONE, (mask >> i) & 1u);
            }
            for (pref = 0; pref <= 3; pref++) {
                u32 prim, sec, lo = mask & 1 ? 0 : mask & 2 ? 1 : 2, rest;
                prim = pref && (mask & (1u << (pref - 1))) ? pref - 1 : lo;
                rest = mask & ~(1u << prim);
                sec = !rest ? NO : rest & 1 ? 0 : rest & 2 ? 1 : 2;
                CHECK_EQ(nv50_native_primary(n->port, pref), prim);
                CHECK_EQ(nv50_native_second(n->port, prim), sec);
                memset(&in, 0, sizeof in);
                in.id = 8; in.primary = pref; in.secondary = 1;
                /* each port its own scaling, so a mix-up shows */
                in.scale1 = NV50_SCALE_CENTRE; in.scale2 = NV50_SCALE_FULL; in.scale3 = NV50_SCALE_ASPECT;
                board_arm(b, n, 0, prim, NV_FALSE);
                if (sec != NO) board_arm(b, n, 1, sec, NV_FALSE);
                CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
                CHECK_EQ(out.primary, prim + 1);
                CHECK_EQ(n->head[0].outps, board_outps(b, n, prim));
                CHECK_EQ(n->head[0].scale, n->port[prim].screen == NV50_SCREEN_DIGITAL ? prim + 1 : NV50_SCALE_CENTRE);
                CHECK_EQ(out.sec_why, sec == NO ? NV50_SEC_NOSCREEN : NV50_SEC_UP);
                CHECK_EQ(out.secondary, sec == NO ? 0 : sec + 1);
                if (sec != NO) {
                    CHECK_EQ(n->head[1].outps, board_outps(b, n, sec));
                    CHECK_EQ(n->head[1].scale, n->port[sec].screen == NV50_SCREEN_DIGITAL ? sec + 1 : NV50_SCALE_CENTRE);
                }
                nv50_core_get_info(&core, &info);
                CHECK_EQ(info.disp_screens, mask);
                CHECK_EQ(info.disp_primary, prim + 1); CHECK_EQ(info.disp_secondary, sec == NO ? 0 : sec + 1);
            }
            nv50_core_close(&core);
        }
    }
    /* no screen: the port the VBIOS drives is driven blind, with what it
     * has; nothing driven: port 1 */
    for (i = 0; i < 4; i++) {
        u32 p = i < 3 ? i : 0, want = 0, r;
        if (i < 3 && !(have & (1u << i))) continue;
        if (i < 3 && !b->sor_or[i]) continue;   /* a DAC in use is "a screen without EDID", below */
        n = board_up(b, 0, NV_FALSE, i < 3 ? b->sor_or[i] - 1 : NO, NO);       /* SOR0 is or 1, SOR1 or 2 */
        CHECK(n->blind); CHECK_EQ(n->blind_port, p); CHECK_EQ(n->screens, 0);
        CHECK_EQ(nv50_disp_ports(&core, &po), NV50_OK);
        CHECK_EQ(po.blind, p + 1);
        memset(&in, 0, sizeof in);
        in.id = 8; in.primary = 3; in.secondary = 1;     /* what the setting names has no screen either */
        board_arm(b, n, 0, p, NV_TRUE);
        CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
        CHECK_EQ(out.primary, p + 1); CHECK_EQ(out.sec_why, NV50_SEC_NOSCREEN);
        if (b->port[p].dac != NO) want |= 1u << b->port[p].dac;
        if (b->port[p].tmds != NO) want |= 1u << b->port[p].tmds;
        CHECK_EQ(n->head[0].outps, want);
        CHECK_EQ(n->head[0].t.clock, 65000);
        in.id = 11;                                     /* 1280x1024 is over the cap */
        CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_RANGE);
        /* a screen found on another port later: the second screen; the
         * blind port is not looked at, the desktop stays */
        for (r = 0; r < 3; r++) {
            nv50_native_hooks.edid[r] = b->port[r].tmds != NO ? edid_ms2130 : edid_ev2436w;
            nv50_native_hooks.edid_len[r] = b->port[r].tmds != NO ? 256 : 128;
        }
        CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
        CHECK_EQ(rs.changed, 1); CHECK_EQ(n->port[p].screen, NV50_SCREEN_NONE); CHECK_EQ(n->blind_port, p);
        r = nv50_native_second(n->port, p);
        CHECK_EQ(r, p ? 0 : (have & 2) ? 1 : 2);
        if (r > 2) { nv50_core_close(&core); continue; }
        in.id = 8;
        board_arm(b, n, 0, p, NV_TRUE);
        board_arm(b, n, 1, r, NV_FALSE);
        CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
        CHECK_EQ(out.primary, p + 1); CHECK_EQ(out.secondary, r + 1); CHECK_EQ(n->head[0].outps, want);
        nv50_core_close(&core);
    }
    /* a DAC the VBIOS drives, no EDID: an analog screen on its port */
    for (i = 0; i < 3; i++) {
        if (!b->dac_or[i]) continue;
        n = board_up(b, 0, NV_FALSE, NO, b->dac_or[i] == 1 ? 0 : b->dac_or[i] == 2 ? 1 : 2);
        CHECK(!n->blind); CHECK_EQ(n->screens, 1); CHECK_EQ(n->port[i].screen, NV50_SCREEN_ANALOG);
        CHECK_EQ(n->blind_port, i);
        CHECK_EQ(nv50_native_primary(n->port, 1), i);
        nv50_core_close(&core);
    }
    memset(&nv50_disp_hooks, 0, sizeof nv50_disp_hooks);
    memset(&nv50_native_hooks, 0, sizeof nv50_native_hooks);
    if (fails != before) fprintf(stderr, "test_native: ... on the %s\n", b->name);
}

/* A screen on the HDMI socket that sends no EDID: the socket's hotplug pin
 * says it is there (the 9800 GT's: function 0x08, GPIO line 1, whose level
 * is bit 6 of 0xe104). A DVI-I socket's pin says nothing. */
static void test_hdmi_pin(void)
{
    const struct board *b = &boards[0];
    struct nv50_mode_set_in in;
    struct nv50_mode_set_out out;
    struct nv50_disp_rescan_out rs;
    struct nv50_native *n;
    struct nv50_disp_timing t;
    u32 why, i;

    /* both pins read "plugged" after the probe found nothing: a rescan
     * finds the HDMI socket's screen, not one on the DVI-I socket */
    n = board_up(b, 2, NV_FALSE, NO, NO);
    CHECK_EQ(n->port[0].hpd, 0); CHECK_EQ(n->port[1].hpd, 0); CHECK_EQ(n->port[2].hpd, 0x08);
    CHECK_EQ(n->screens, 1); CHECK_EQ(n->port[2].screen, NV50_SCREEN_NONE);
    fake_set_reg(0xe104, 0x00000044);
    fake_log_clear();
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 1); CHECK_EQ(rs.screens, 2);
    CHECK_EQ(fake_log_count("(hotplug pin)"), 1);
    CHECK_EQ(n->port[0].screen, NV50_SCREEN_NONE);
    CHECK_EQ(n->port[2].screen, NV50_SCREEN_DIGITAL); CHECK(!n->port[2].caps.valid);
    CHECK_EQ(nv50_native_port_timing(&n->port[2], NV_FALSE, 1024, 768, 60, &t, &why), 0);
    CHECK_EQ(t.clock, 65000);
    CHECK_EQ(nv50_native_port_timing(&n->port[2], NV_FALSE, 1280, 1024, 60, &t, &why), -1);
    /* it comes up as the second screen on its SOR */
    memset(&in, 0, sizeof in);
    in.id = 8; in.primary = 1; in.secondary = 1;
    board_arm(b, n, 0, 1, NV_FALSE);
    board_arm(b, n, 1, 2, NV_FALSE);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 2); CHECK_EQ(out.secondary, 3);
    CHECK_EQ(n->head[1].outps, 1u << 3); CHECK_EQ(n->head[1].t.clock, 65000);
    /* its EDID reads later, stops reading while plugged, then it is pulled */
    nv50_native_hooks.edid[2] = edid_ms2130; nv50_native_hooks.edid_len[2] = 256;
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.changed, 1); CHECK(n->port[2].caps.valid);
    nv50_native_hooks.edid[2] = NULL; nv50_native_hooks.edid_len[2] = 0;
    for (i = 0; i < 4; i++) {
        CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
        CHECK_EQ(rs.changed, 0); CHECK(n->port[2].caps.valid);
    }
    fake_set_reg(0xe104, 0);
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK); CHECK_EQ(rs.changed, 0);
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK); CHECK_EQ(rs.changed, 1);
    CHECK_EQ(n->port[2].screen, NV50_SCREEN_NONE); CHECK_EQ(rs.screens, 1);
    nv50_core_close(&core);
    /* the VGA socket's DAC driven by the VBIOS and the HDMI pin, no EDID on
     * either: both guessed, both get the picture with the setting off; with
     * an EDID on one of them the setting decides */
    n = board_up(b, 0, NV_FALSE, NO, 2);
    CHECK_EQ(n->port[1].screen, NV50_SCREEN_ANALOG); CHECK(n->port[1].assumed);
    fake_set_reg(0xe104, 0x00000040);
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    CHECK_EQ(rs.screens, 2); CHECK_EQ(n->port[2].screen, NV50_SCREEN_DIGITAL);
    in.id = 8; in.secondary = 0;
    board_arm(b, n, 0, 1, NV_FALSE);
    board_arm(b, n, 1, 2, NV_FALSE);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.primary, 2); CHECK_EQ(out.secondary, 3); CHECK_EQ(out.sec_why, NV50_SEC_UP);
    nv50_native_hooks.edid[2] = edid_ms2130; nv50_native_hooks.edid_len[2] = 256;
    CHECK_EQ(nv50_disp_rescan(&core, &rs), NV50_OK);
    board_arm(b, n, 0, 1, NV_FALSE);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.secondary, 0); CHECK_EQ(out.sec_why, NV50_SEC_OFF);
    nv50_core_close(&core);
    /* the boards without an HDMI socket look at no pin */
    for (i = 1; i < 5; i++) {
        n = board_up(&boards[i], 1, NV_FALSE, NO, NO);
        CHECK_EQ(n->port[0].hpd | n->port[1].hpd | n->port[2].hpd, 0);
        nv50_core_close(&core);
    }
    memset(&nv50_disp_hooks, 0, sizeof nv50_disp_hooks);
    memset(&nv50_native_hooks, 0, sizeof nv50_native_hooks);
}

/* the ports' numbers as DISP_IDENTIFY draws them: three pictures */
static void test_ident_digits(void)
{
    static u8 pix[3][70 * 50];
    u32 i, k, on;
    for (i = 0; i < 3; i++) nv50_native_ident_draw(pix[i], 70, 50, 70, 8, i + 1, 1, 0);
    CHECK(memcmp(pix[0], pix[1], sizeof pix[0]) && memcmp(pix[0], pix[2], sizeof pix[0]) && memcmp(pix[1], pix[2], sizeof pix[0]));
    for (i = 0; i < 3; i++) {
        for (k = on = 0; k < sizeof pix[i]; k++) on += pix[i][k];
        CHECK(on >= 4 * 4 * 10);        /* cells of 4 x 4 */
    }
}

int main(void)
{
    test_ident_digits();
    test_abi();
    test_table();
    test_window();
    test_policy();
    test_optimal();
    test_no_native();
    {
        const char *path = getenv("NV50_TEST_ROM");
        char buf[512];
        FILE *f;
        if (!path) path = test_vm_file(buf, sizeof buf, "gts250.rom");
        f = fopen(path, "rb");
        if (f) { fclose(f); test_native_rom(); test_blind(); test_rescan(); test_dos_prepare(); test_ladder(); test_safe_set();
                 test_board(&boards[0]); test_board(&boards[1]); test_board(&boards[2]);
                 test_board(&boards[3]); test_board(&boards[4]); test_hdmi_pin(); }
        else fprintf(stderr, "test_native: no ROM image (NV50_TEST_ROM or $VM_DIR/gts250.rom): native sequence skipped\n");
    }
    if (fails) { fprintf(stderr, "test_native: %d failure(s)\n", fails); return 1; }
    printf("test_native: ok\n");
    return 0;
}
