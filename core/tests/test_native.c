/*
 * test_native.c - the native display path behind the api.h calls
 * (core/disp/native.c, modesetting M7) over the fake OS layer: the API v4
 * layout, the fixed mode table, the dispatch without a native path, and
 * with the card's ROM (NV50_TEST_ROM, default ~/win98/gts250.rom; skipped
 * with a message when absent) the whole sequence nv50.drv runs: the probe
 * (PROM, DCB, the EDID read that fails on the fake card and falls back to
 * CEA 1080p60), MODE_LIST, MODE_SET with the engine init and the VBIOS
 * handover (the registers the VM showed, STATUS.md 2026-11-08), the
 * methods pushed for 32 and 8 bpp (format, LUT, usage bounds),
 * SCANOUT_BASE/STATUS, PALETTE_SET through the double-buffered LUT,
 * MODE_RELEASE's hand-back and the re-init on the next set; the API 5
 * framebuffer base (1 MiB, never the VBIOS's VRAM) in every answer, the
 * quiet release (interrupts off, nothing acked or run while released),
 * the re-init over the channel the VBIOS leaves without the 2 s wait, and
 * the engine's memory kept across releases. No hardware.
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

/* a LUT word through the BO's CPU mapping (the fake's BAR1 is a plain
 * buffer, not a view of its VRAM) */
static u16 lut16(const struct nv50_native *n, u64 off)
{
    u16 x;
    memcpy(&x, (const u8 *)n->lut->cpu + off, 2);
    return x;
}

/* api.h v4: the layout rule (u32/u64 only, explicit padding) and the sizes
 * every client was built with; tools/gen/abi_layout.py checks the four
 * compilers, this pins the numbers the VxD's size checks use. */
static void test_abi(void)
{
    CHECK_EQ(NV50CORE_API_VERSION, 8);                            /* API 8: settings appended (test_settings.c) */
    CHECK_EQ(sizeof(struct nv50_info), 128);                      /* API 7: four outputs words appended */
    CHECK_EQ(offsetof(struct nv50_info, disp_state), 92);
    CHECK_EQ(offsetof(struct nv50_info, curs_lin), 108);          /* API 6: was reserved[0] */
    CHECK_EQ(offsetof(struct nv50_info, disp_outputs), 112);
    CHECK_EQ(offsetof(struct nv50_info, disp_dac_load), 124);
    CHECK_EQ(sizeof(struct nv50_cursor_set_in), 36);
    CHECK_EQ(sizeof(struct nv50_cursor_set_out), 16);
    CHECK_EQ(sizeof(struct nv50_cursor_move_in), 8);
    CHECK_EQ(NV50_IOCTL_CURSOR_SET, 0x46);
    CHECK_EQ(NV50_IOCTL_CURSOR_MOVE, 0x47);
    CHECK_EQ(sizeof(struct nv50_mode), 28);
    CHECK_EQ(sizeof(struct nv50_mode_list_out), 4 + 64 * 28);
    CHECK_EQ(sizeof(struct nv50_mode_set_in), 20);                /* API 7: outputs */
    CHECK_EQ(offsetof(struct nv50_mode_set_in, outputs), 16);
    CHECK_EQ(sizeof(struct nv50_mode_set_out), 44);
    CHECK_EQ(offsetof(struct nv50_mode_set_out, outputs), 40);
    CHECK_EQ(sizeof(struct nv50_mode_release_in), 8);
    CHECK_EQ(sizeof(struct nv50_scanout_status_out), 48);
    CHECK_EQ(NV50_IOCTL_MODE_RELEASE, 0x45);
    CHECK_EQ(NV50_SCALE_NONE, NV50_DISP_SCALE_NONE);
    CHECK_EQ(NV50_SCALE_CENTRE, NV50_DISP_SCALE_CENTRE);
    CHECK_EQ(NV50_SCALE_FULL, NV50_DISP_SCALE_FULL);
    CHECK_EQ(NV50_SCALE_ASPECT, NV50_DISP_SCALE_ASPECT);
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
    CHECK_EQ(nv50_mode_list(&core, list), NV50_ERR_UNSUPP);
    CHECK(core.native != NULL);
    CHECK_EQ(core.native->state, NV50_DISPS_FAILED);
    CHECK(!nv50_native_avail(&core));
    memset(&in, 0, sizeof in);
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_UNSUPP);
    CHECK(core.disp == NULL);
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
    if (!path) {
        const char *home = getenv("HOME");
        snprintf(buf, sizeof buf, "%s/win98/gts250.rom", home ? home : ".");
        path = buf;
    }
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

    /* ---- the probe: ROM parsed, DCB 1 (TMDS, SOR0) chosen, no EDID on
     * the fake I2C port, so the CEA 1080p60 fallback ---- */
    CHECK_EQ(nv50_mode_list(&core, list), NV50_OK);
    n = core.native;
    CHECK(n != NULL);
    if (!n) { free(list); return; }
    CHECK_EQ(n->state, NV50_DISPS_AVAIL);
    CHECK(n->bios_ok);
    CHECK_EQ(n->outp, 1);
    CHECK(!n->edid_ok);
    CHECK_EQ(n->timing.hdisplay, 1920); CHECK_EQ(n->timing.vdisplay, 1080); CHECK_EQ(n->timing.clock, 148500);
    /* M5: both kinds of output on head 0; the DAC is DCB 0 (DAC1): no EDID
     * on the fake port, the load detect never completes on the fake card
     * (0x61a80c reads back the test word, bit 31 clear) */
    CHECK_EQ(n->tmds_outp, 1);
    CHECK_EQ(n->dac_outp, 0);
    CHECK_EQ(n->outputs_avail, NV50_OUTPUT_CLONE);
    CHECK(!n->dac_edid);
    CHECK_EQ(n->dac_load, NV50_DACLOAD_NORESULT);
    CHECK_EQ(fake_reg(0x61a80c), 0);                     /* the test word cleared after the sense */
    CHECK(fake_reg_writes(0x61a80c) >= 2);
    CHECK_EQ(fake_reg(0x61a804) & 0x00550000, 0x00550000);   /* DAC1's not-attached state powered off again */
    CHECK_EQ(n->outputs_up, 0);
    CHECK_EQ(list->count, 21);
    CHECK_EQ(list->modes[0].refresh, 60);
    CHECK(nv50_native_avail(&core));
    CHECK(!nv50_native_up(&core));
    CHECK(core.disp == NULL);                            /* the probe does not touch the engine */
    nv50_core_get_info(&core, &info);
    CHECK(info.core_flags & NV50_COREF_NATIVE_DISP);
    CHECK_EQ(info.disp_state, NV50_DISPS_AVAIL);
    CHECK_EQ(info.disp_outp, 1);
    CHECK_EQ(info.disp_out_width, 1920); CHECK_EQ(info.disp_out_height, 1080);
    CHECK_EQ(info.disp_outputs, NV50_OUTPUT_CLONE);
    CHECK_EQ(info.disp_outputs_up, 0);
    CHECK_EQ(info.disp_dac_outp, 0);
    CHECK_EQ(info.disp_dac_load, NV50_DACLOAD_NORESULT);
    /* a second list is the cached probe */
    CHECK_EQ(nv50_mode_list(&core, list), NV50_OK);

    /* ---- bad requests before anything is touched ---- */
    memset(&in, 0, sizeof in);
    in.id = 99;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_INVAL);
    in.id = 8; in.scale = 7;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_INVAL);
    in.scale = 0; in.flags = 1;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_INVAL);
    in.flags = 0; in.outputs = 4;                        /* not an NV50_OUTPUT_* */
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_INVAL);
    CHECK(core.disp == NULL);

    /* ---- 1024x768x32, aspect: the engine init with the VBIOS handover,
     * then the set ---- */
    fake_armed_1080p();
    memset(&in, 0, sizeof in);
    in.id = 8;
    in.scale = NV50_SCALE_ASPECT;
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
    CHECK_EQ(out.outputs, NV50_OUTPUT_TMDS);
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
    CHECK_EQ(info.fb_pitch, 4096);
    CHECK_EQ(info.fb_offset, NV50_NATIVE_FB_OFFSET);         /* what nv50.drv and the HAL read */
    CHECK(info.fb_offset >= core.vram_rsvd_head);            /* rule 6 */
    CHECK(info.fb_offset + 4096 * 768 <= core.bar1_ident);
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
    /* AUTO with no EDID anywhere and no load seen: TMDS with the fixed timing */
    CHECK_EQ(out.outputs, NV50_OUTPUT_TMDS);
    CHECK_EQ(n->outputs_up, NV50_OUTPUT_TMDS);
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.disp_outputs_up, NV50_OUTPUT_TMDS);

    /* ---- M5: the DAC alone (DCB 0, DAC1) at the same desktop mode: no
     * EDID on its port, so the output timing is the mode's own DMT raster
     * (1024x768@60: 65 MHz, 1344x806, -/-), the picture 1:1; the push has
     * DAC_SET_CONTROL(1) OWNER HEAD0 + the polarity and SOR0 (armed on the
     * head by the fake) detached ---- */
    fake_set_reg(0x610b64, 0x00000001);                  /* DAC1 armed to head 0 after the UPDATE */
    fake_set_reg(0x610ad4, 65000 | (2u << 22));
    fake_set_reg(0x610afc, 806u << 16 | 1344);
    in.outputs = NV50_OUTPUT_DAC;
    p = d->core.cur;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.outputs, NV50_OUTPUT_DAC);
    CHECK_EQ(out.out_width, 1024); CHECK_EQ(out.out_height, 768);
    CHECK_EQ(out.view_width, 1024); CHECK_EQ(out.view_height, 768);
    CHECK_EQ(n->timing.clock, 65000); CHECK(n->timing.nhsync); CHECK(n->timing.nvsync);
    CHECK_EQ(n->outputs_up, NV50_OUTPUT_DAC);
    CHECK_EQ(n->inits, 1);                               /* no re-init for an output change */
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0480, 2)) break;
    CHECK(i < d->core.cur);
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0x00000001);  /* OWNER HEAD0, RGB_CRT */
    CHECK_EQ(bar1_32(push + (i + 2) * 4), 0x00000003);  /* HSYNC and VSYNC negative */
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0600, 1)) break;
    CHECK(i < d->core.cur);
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0);           /* SOR0 OWNER NONE */
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0814, 1) || bar1_32(push + i * 4) == nv50_evo_hdr(0x0810, 7)) break;
    CHECK_EQ(bar1_32(push + (i + 2) * 4), 806u << 16 | 1344);     /* RASTER_SIZE: the DMT raster */
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.disp_outputs_up, NV50_OUTPUT_DAC);
    CHECK_EQ(info.disp_out_width, 1024); CHECK_EQ(info.disp_out_height, 768);

    /* ---- clone: both on head 0 with the TMDS sink's timing (the fixed
     * 1080p here), DAC polarity +/+, SOR_SET_CONTROL back ---- */
    fake_armed_1080p();
    in.outputs = NV50_OUTPUT_CLONE;
    p = d->core.cur;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.outputs, NV50_OUTPUT_CLONE);
    CHECK_EQ(out.out_width, 1920); CHECK_EQ(out.out_height, 1080);
    CHECK_EQ(out.view_width, 1440); CHECK_EQ(out.view_height, 1080);
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0480, 2)) break;
    CHECK(i < d->core.cur);
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0x00000001);
    CHECK_EQ(bar1_32(push + (i + 2) * 4), 0x00000000);
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0600, 1)) break;
    CHECK(i < d->core.cur);
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0x00000101);
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.disp_outputs_up, NV50_OUTPUT_CLONE);
    /* back to AUTO (TMDS) for the rest: DAC1 detached (OWNER NONE pushed) */
    fake_set_reg(0x610b64, 0);
    in.outputs = NV50_OUTPUT_AUTO;
    p = d->core.cur;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(out.outputs, NV50_OUTPUT_TMDS);
    for (i = p; i < d->core.cur; i++) if (bar1_32(push + i * 4) == nv50_evo_hdr(0x0480, 1)) break;
    CHECK(i < d->core.cur);
    CHECK_EQ(bar1_32(push + (i + 1) * 4), 0);
    CHECK_EQ(n->sets, 4);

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
    CHECK_EQ(n->curs_moves, 2);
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
    /* a palette in a direct-colour mode is kept, nothing pushed */
    for (i = 0; i < 256; i++) rgb[i] = i << 16 | (255 - i) << 8 | 0x40;
    CHECK_EQ(nv50_palette_set(&core, 0, 256, rgb), NV50_OK);
    CHECK_EQ(d->core.cur, p);
    CHECK(n->lut == NULL);

    /* ---- 1024x768x8: the LUT allocated and both tables filled from the
     * palette set above, I8 format, LUT on, bounds BPP_8 ---- */
    in.id = 6;
    in.scale = NV50_SCALE_FULL;
    p = d->core.cur;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK_EQ(n->inits, 1); CHECK_EQ(n->sets, 5);        /* the engine stays up across mode changes */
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

    /* ---- MODE_RELEASE full: the LUT freed, the engine finished (the
     * channel deactivated, interrupts off, c->disp gone, the memory kept),
     * EVO handed back (0x6194e8 bit 0, 0x610010 = 1), the base 0 again ---- */
    p = d->core.cur;
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_SWITCH, NV50_PARK_FULL), NV50_OK);
    CHECK(core.disp == NULL);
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

    /* ---- the next set initialises again (RestoreDesktopMode after a DOS
     * box): the handover path once more when the VBIOS raised bit 8 ---- */
    fake_set_reg(0x610024, 0x00000100);
    fake_set_reg(0x610200, 0x48070008);
    fake_armed_1080p();
    in.id = 8;
    in.scale = NV50_SCALE_NONE;
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_OK);
    CHECK(core.disp == d);                               /* the same block, the same memory */
    CHECK_EQ(d->mem.inst.addr, inst_addr);
    CHECK_EQ(d->mem.push->vram_offset, push);
    CHECK_EQ(n->inits, 2); CHECK_EQ(n->sets, 6);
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

    /* ---- the leave policy (the default) keeps the channel running but
     * releases the engine quietly: interrupts off, nothing pending, the
     * ISR acks nothing from here on (the VBIOS polls INTR_1 bit 8), no
     * stage runs; the next set re-inits over the VBIOS's channel without
     * the 2 s deactivation wait, from the same memory ---- */
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_SWITCH, NV50_PARK_DEFAULT), NV50_OK);
    CHECK(core.disp == d);
    CHECK(d->released);
    CHECK_EQ(n->state, NV50_DISPS_RELEASED);
    CHECK_EQ(fake_reg(0x6194e8) & 1, 0);
    CHECK_EQ(fake_reg(0x61002c), 0);
    CHECK_EQ(fake_reg(0x610028), 0);
    CHECK_EQ(d->super_pending, 0);
    CHECK_EQ(fake_reg(0x610200) & 0x13, 0x13);           /* the channel runs on */
    CHECK_EQ(core.fb_offset, 0);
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

    /* ---- the fini policy finishes it without touching the handover
     * registers ---- */
    fake_set_reg(0x610010, 0x12345678);
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_DISABLE, NV50_PARK_FINI), NV50_OK);
    CHECK(core.disp == NULL);
    CHECK_EQ(fake_reg(0x6194e8) & 1, 0);
    CHECK_EQ(fake_reg(0x610010), 0x12345678);
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_DISABLE, 9), NV50_ERR_INVAL);

    /* ---- a failed set releases the engine and turns the path off ---- */
    fake_set_reg(0x610024, 0x00000100);
    fake_set_reg(0x610200, 0x48070008);
    nv50_disp_hooks.fake_update_done = 0;                /* the UPDATE never completes */
    fake_armed_1080p();
    r = nv50_mode_set(&core, &in, &out);
    CHECK_EQ(r, NV50_ERR_TIMEOUT);
    CHECK(core.disp == NULL);
    CHECK_EQ(n->state, NV50_DISPS_FAILED);
    CHECK_EQ(fake_reg(0x6194e8) & 1, 1);
    CHECK(!nv50_native_avail(&core));
    CHECK_EQ(nv50_mode_set(&core, &in, &out), NV50_ERR_UNSUPP);
    nv50_core_get_info(&core, &info);
    CHECK_EQ(info.core_flags & NV50_COREF_NATIVE_DISP, 0);
    CHECK_EQ(info.disp_state, NV50_DISPS_FAILED);
    CHECK_EQ(info.fb_offset, 0);                         /* the VBE fallback draws at VRAM 0 */

    nv50_core_close(&core);
    CHECK(core.native == NULL);
    CHECK(core.disp == NULL);
    CHECK(core.disp_mem == NULL);
    free(list);
}

int main(void)
{
    test_abi();
    test_table();
    test_no_native();
    {
        const char *path = getenv("NV50_TEST_ROM");
        char buf[512];
        FILE *f;
        if (!path) {
            const char *home = getenv("HOME");
            snprintf(buf, sizeof buf, "%s/win98/gts250.rom", home ? home : ".");
            path = buf;
        }
        f = fopen(path, "rb");
        if (f) { fclose(f); test_native_rom(); }
        else fprintf(stderr, "test_native: no ROM image (NV50_TEST_ROM or ~/win98/gts250.rom): native sequence skipped\n");
    }
    if (fails) { fprintf(stderr, "test_native: %d failure(s)\n", fails); return 1; }
    printf("test_native: ok\n");
    return 0;
}
