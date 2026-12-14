/* SPDX-License-Identifier: MIT */
/*
 * mode.c - head and OR methods, the mode set (disp.h).
 *
 * Ports: dispnv50/head.c nv50_head_atomic_check_mode (the timing math),
 * nv50_head_atomic_check_view (the scaling math, M6)
 * and nv50_head_flush_set (method order: view, mode, core, base, ovly,
 * dither, procamp), dispnv50/head507d.c head507d_view/_mode/_core_set/
 * _base/_ovly/_dither/_procamp/_olut_clr, dispnv50/sor507d.c sor507d_ctrl,
 * dispnv50/dac507d.c dac507d_ctrl, dispnv50/disp.c nv50_sor_atomic_enable
 * (the TMDS protocol by link), nv50_dac_atomic_enable/_disable (M5:
 * DAC_SET_CONTROL OWNER + RGB_CRT, DAC_SET_POLARITY from the timing's
 * sync polarities), then nv50_disp_atomic_commit_core (UPDATE with the
 * notifier).
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Divergences (docs/history/plans/modeset-plan.md M4, M5):
 *  - Clone: the mode set takes a mask of DCB outputs and gives every one
 *    of them to the same head (one timing); nouveau's DRM state has one
 *    encoder per CRTC. The supervisor runs each OR's scripts and clock
 *    (disp.c super_ior_next).
 *  - No HDMI (nv50_hdmi_enable's infoframes and 0x6165a4 HDMI_CTRL): the
 *    sink is driven as DVI. nouveau's TMDS dump has them on.
 *  - Values nouveau's DRM state machine derives from connector properties
 *    are fixed to its defaults: dither 8 bits off (0x2), procamp saturation
 *    1024 (0x40000), no LUT, no overlay. The cursor (M8, curs.c) is part of
 *    the mode set's state: head827d_curs_set/_clr with every set.
 */
#include "disp/disp.h"

/* nv50_head_atomic_check_mode: DRM modes are defined in terms of a
 * repeating interval starting with the active display area; the hardware
 * modes start one unit into the sync pulse, so add bias. */
void nv50_disp_mode_calc(const struct nv50_disp_timing *t, struct nv50_head_mode *m)
{
    u32 blankus;
    os_memset(m, 0, sizeof *m);
    m->h.active = t->htotal;
    m->h.synce  = (u16)(t->hsync_end - t->hsync_start - 1);
    m->h.blanke = (u16)(t->htotal - t->hsync_start - 1);       /* crtc_hblank_end == crtc_htotal */
    m->h.blanks = (u16)(m->h.blanke + t->hdisplay);
    m->v.active = t->vtotal;
    m->v.synce  = (u16)(t->vsync_end - t->vsync_start - 1);
    m->v.blanke = (u16)(t->vtotal - t->vsync_start - 1);
    m->v.blanks = (u16)(m->v.blanke + t->vdisplay);
    /*XXX: Safe underestimate, even "0" works */
    blankus = (u32)(m->v.active - t->vdisplay - 2) * m->h.active;
    blankus *= 1000;
    blankus /= t->clock;
    m->v.blankus = (u16)blankus;
    m->v.blank2e = 0;           /* progressive */
    m->v.blank2s = 1;
    m->interlace = NV_FALSE;
    m->clock = t->clock;
}

/* CEA-861 mode 16, the MS2130's preferred timing (ref/dumps/2026-11-08-ms2130-edid.bin) */
void nv50_disp_timing_1080p60(struct nv50_disp_timing *t)
{
    os_memset(t, 0, sizeof *t);
    t->clock = 148500;
    t->hdisplay = 1920; t->hsync_start = 2008; t->hsync_end = 2052; t->htotal = 2200;
    t->vdisplay = 1080; t->vsync_start = 1084; t->vsync_end = 1089; t->vtotal = 1125;
    t->nhsync = NV_FALSE;
    t->nvsync = NV_FALSE;
}

/* The VESA DMT 60 Hz timings of the desktop sizes (640x480 .. 1600x1200
 * and 1920x1200 reduced blanking; 1920x1080 is CEA 1080p60): the output
 * timing for an analog monitor without an EDID, which has to take the
 * desktop's own raster like it did under VBE (M5). From the DMT 1.0 r13
 * tables (drm_edid.c's edid_est/dmt modes carry the same numbers). */
struct dmt_entry { u16 w, h; u32 clock; u16 hss, hse, ht, vss, vse, vt; u8 nh, nv; };
static const struct dmt_entry dmt_60[] = {
    {  640,  480,  25175,  656,  752,  800,  490,  492,  525, 1, 1 },
    {  800,  600,  40000,  840,  968, 1056,  601,  605,  628, 0, 0 },
    { 1024,  768,  65000, 1048, 1184, 1344,  771,  777,  806, 1, 1 },
    { 1280, 1024, 108000, 1328, 1440, 1688, 1025, 1028, 1066, 0, 0 },
    { 1600, 1200, 162000, 1664, 1856, 2160, 1201, 1204, 1250, 0, 0 },
    { 1920, 1080, 148500, 2008, 2052, 2200, 1084, 1089, 1125, 0, 0 },
    { 1920, 1200, 154000, 1968, 2000, 2080, 1203, 1209, 1235, 0, 1 }
};

int nv50_disp_timing_dmt(u32 w, u32 h, struct nv50_disp_timing *t)
{
    u32 i;
    for (i = 0; i < sizeof dmt_60 / sizeof dmt_60[0]; i++) {
        const struct dmt_entry *e = &dmt_60[i];
        if (e->w != w || e->h != h) continue;
        os_memset(t, 0, sizeof *t);
        t->clock = e->clock;
        t->hdisplay = e->w; t->hsync_start = e->hss; t->hsync_end = e->hse; t->htotal = e->ht;
        t->vdisplay = e->h; t->vsync_start = e->vss; t->vsync_end = e->vse; t->vtotal = e->vt;
        t->nhsync = e->nh ? NV_TRUE : NV_FALSE;
        t->nvsync = e->nv ? NV_TRUE : NV_FALSE;
        return 0;
    }
    return -1;
}

/* The VESA DMT timings of the desktop sizes at the refresh rates an
 * analog screen may get (the display policy: the desktop mode's own
 * timing at the refresh the user picked), normal blanking only (reduced
 * blanking is for digital inputs), from drm_edid.c drm_dmt_modes
 * (ref/linux, DMT 1.0 r13); 1920x1080@60 is CEA-861's (sync ++), as the
 * 60 Hz table above. */
static const struct { u16 w, h, hz; u32 clock; u16 hss, hse, ht, vss, vse, vt; u8 nh, nv; } dmt_std[] = {
    {  640,  480,  60,  25175,  656,  752,  800,  490,  492,  525, 1, 1 },   /* DMT 0x04 */
    {  640,  480,  72,  31500,  664,  704,  832,  489,  492,  520, 1, 1 },   /* DMT 0x05 */
    {  640,  480,  75,  31500,  656,  720,  840,  481,  484,  500, 1, 1 },   /* DMT 0x06 */
    {  640,  480,  85,  36000,  696,  752,  832,  481,  484,  509, 1, 1 },   /* DMT 0x07 */
    {  800,  600,  56,  36000,  824,  896, 1024,  601,  603,  625, 0, 0 },   /* DMT 0x08 */
    {  800,  600,  60,  40000,  840,  968, 1056,  601,  605,  628, 0, 0 },   /* DMT 0x09 */
    {  800,  600,  72,  50000,  856,  976, 1040,  637,  643,  666, 0, 0 },   /* DMT 0x0a */
    {  800,  600,  75,  49500,  816,  896, 1056,  601,  604,  625, 0, 0 },   /* DMT 0x0b */
    {  800,  600,  85,  56250,  832,  896, 1048,  601,  604,  631, 0, 0 },   /* DMT 0x0c */
    { 1024,  768,  60,  65000, 1048, 1184, 1344,  771,  777,  806, 1, 1 },   /* DMT 0x10 */
    { 1024,  768,  70,  75000, 1048, 1184, 1328,  771,  777,  806, 1, 1 },   /* DMT 0x11 */
    { 1024,  768,  75,  78750, 1040, 1136, 1312,  769,  772,  800, 0, 0 },   /* DMT 0x12 */
    { 1024,  768,  85,  94500, 1072, 1168, 1376,  769,  772,  808, 0, 0 },   /* DMT 0x13 */
    { 1280, 1024,  60, 108000, 1328, 1440, 1688, 1025, 1028, 1066, 0, 0 },   /* DMT 0x23 */
    { 1280, 1024,  75, 135000, 1296, 1440, 1688, 1025, 1028, 1066, 0, 0 },   /* DMT 0x24 */
    { 1280, 1024,  85, 157500, 1344, 1504, 1728, 1025, 1028, 1072, 0, 0 },   /* DMT 0x25 */
    { 1600, 1200,  60, 162000, 1664, 1856, 2160, 1201, 1204, 1250, 0, 0 },   /* DMT 0x33 */
    { 1600, 1200,  65, 175500, 1664, 1856, 2160, 1201, 1204, 1250, 0, 0 },   /* DMT 0x34 */
    { 1600, 1200,  70, 189000, 1664, 1856, 2160, 1201, 1204, 1250, 0, 0 },   /* DMT 0x35 */
    { 1600, 1200,  75, 202500, 1664, 1856, 2160, 1201, 1204, 1250, 0, 0 },   /* DMT 0x36 */
    { 1600, 1200,  85, 229500, 1664, 1856, 2160, 1201, 1204, 1250, 0, 0 },   /* DMT 0x37 */
    { 1920, 1080,  60, 148500, 2008, 2052, 2200, 1084, 1089, 1125, 0, 0 },   /* CEA VIC 16 (DMT 0x52) */
    { 1920, 1200,  60, 193250, 2056, 2256, 2592, 1203, 1209, 1245, 1, 0 },   /* DMT 0x45 */
    { 1920, 1200,  75, 245250, 2056, 2264, 2608, 1203, 1209, 1255, 1, 0 },   /* DMT 0x46 */
    { 1920, 1200,  85, 281250, 2064, 2272, 2624, 1203, 1209, 1262, 1, 0 }    /* DMT 0x47 */
};

/* VESA GTF 1.1 (the default secondary curve: M 600, C 40, K 128, J 20, so
 * C' 30, M' 300; 8-pixel cells, 1 line minimum porch, 3 lines of vsync,
 * 550 us minimum vsync + back porch, 8 % hsync), progressive, no margins,
 * in integer picoseconds. vmdisp9x's vxd_gtf.c (ref/vmdisp9x) is the same
 * computation in floating point. Checked against the GTF spreadsheet's
 * values that XFree86's gtf(1) prints (core/tests/test_edid.c): 1024x768@60
 * 64.11 MHz 1344x795, 800x600@60 38.22 MHz 1024x622, 1280x1024@85 159.36
 * MHz 1744x1075, sync positions included. Syncs: -h +v. */
int nv50_disp_timing_gtf(u32 w, u32 h, u32 hz, struct nv50_disp_timing *t)
{
    u64 hpe, vfe, hp, duty, blank, total, clock, sync, vbp, vt;
    if (!w || !h || hz < 20 || hz > 240 || w > 4096 || h > 4096) return -1;
    w = (w + 4u) / 8u * 8u;
    /* h_period_est = (1/vfreq - 550 us) / (lines + 1 porch) */
    hpe = (1000000000000ull / hz - 550000000ull) / (h + 1u);
    vbp = (550000000ull + hpe / 2) / hpe;                   /* vsync + back porch, lines */
    vt = h + vbp + 1u;
    vfe = 1000000000000000ull / (hpe * vt);                 /* the estimated field rate, mHz */
    hp = hpe * vfe / ((u64)hz * 1000u);                     /* h_period, ps */
    if (hp * 3u / 1000u >= 300000u) return -1;
    duty = 300000u - hp * 3u / 1000u;                       /* ideal duty cycle, 1e-6 */
    blank = ((u64)w * duty / (1000000u - duty) + 8u) / 16u * 16u;
    total = w + blank;
    clock = (total * 1000000000ull + hp / 2) / hp;          /* kHz */
    sync = (total * 8u / 100u + 4u) / 8u * 8u;
    if (vt > 0xffff || total > 0xffff || blank / 2 <= sync) return -1;
    os_memset(t, 0, sizeof *t);
    t->clock = (u32)clock;
    t->hdisplay = (u16)w;
    t->hsync_start = (u16)(w + blank / 2 - sync);
    t->hsync_end = (u16)(w + blank / 2);
    t->htotal = (u16)total;
    t->vdisplay = (u16)h;
    t->vsync_start = (u16)(h + 1u);
    t->vsync_end = (u16)(h + 4u);
    t->vtotal = (u16)vt;
    t->nhsync = NV_TRUE;
    t->nvsync = NV_FALSE;
    return 0;
}

int nv50_disp_timing_std(u32 w, u32 h, u32 hz, struct nv50_disp_timing *t)
{
    int r;
    u32 i;
    for (i = 0; i < sizeof dmt_std / sizeof dmt_std[0]; i++) {
        if (dmt_std[i].w != w || dmt_std[i].h != h || dmt_std[i].hz != hz) continue;
        os_memset(t, 0, sizeof *t);
        t->clock = dmt_std[i].clock;
        t->hdisplay = dmt_std[i].w; t->hsync_start = dmt_std[i].hss; t->hsync_end = dmt_std[i].hse; t->htotal = dmt_std[i].ht;
        t->vdisplay = dmt_std[i].h; t->vsync_start = dmt_std[i].vss; t->vsync_end = dmt_std[i].vse; t->vtotal = dmt_std[i].vt;
        t->nhsync = dmt_std[i].nh ? NV_TRUE : NV_FALSE;
        t->nvsync = dmt_std[i].nv ? NV_TRUE : NV_FALSE;
        return 0;
    }
    r = nv50_disp_timing_gtf(w, h, hz, t);
    return r ? r : 1;
}

/* nv50_head_atomic_check_view (dispnv50/head.c), the CENTER/ASPECT
 * switch: iW/iH from the user mode, oW/oH from the output mode, then
 * CENTER clamps the out viewport to the source and ASPECT shrinks one
 * out side by the source's aspect ratio in 13.19 fixed point, rounded.
 * FULL leaves out == the timing (stretch); NONE is CENTRE here (disp.h). */
void nv50_disp_view_calc(u32 src_w, u32 src_h, u32 out_w, u32 out_h, u32 scale, struct nv50_disp_view *v)
{
    v->iw = src_w;
    v->ih = src_h;
    v->ow = out_w;
    v->oh = out_h;
    switch (scale) {
    case NV50_DISP_SCALE_NONE:
    case NV50_DISP_SCALE_CENTRE:
        if (v->iw < v->ow) v->ow = v->iw;
        if (v->ih < v->oh) v->oh = v->ih;
        break;
    case NV50_DISP_SCALE_ASPECT:
        /* outputAR > inputAR <=> oW * iH > iW * oH: pillarbox (shrink
         * the width), else letterbox (shrink the height) */
        if (v->ow * v->ih > v->iw * v->oh) {
            u32 r = (v->iw << 19) / v->ih;
            v->ow = ((v->oh * r) + (r / 2)) >> 19;
        } else {
            u32 r = (v->ih << 19) / v->iw;
            v->oh = ((v->ow * r) + (r / 2)) >> 19;
        }
        break;
    default:                                /* FULL */
        break;
    }
}

#define HEAD(m, h) ((m) + (h) * 0x400u)

/* Not nouveau's 0: on the card (docs/history/hardware-2026-12-13.md 2026-11-08 M6) the
 * MS2130 capture card shows its no-signal picture whenever the border
 * around the out viewport is pure black and of certain widths (285, 287,
 * 292, 296, 150, 8 px a side, among others; 286, 288, 240, 640 are
 * fine), independent of the picture content, which may be black. Any
 * non-zero border colour, 0x010101 included, lights every one of those
 * cases. Nothing in PDISPLAY differs between a good and a bad width. */
u32 nv50_disp_overscan_color = 0x010101;

static u32 pack_wh(u32 w, u32 h) { return (w & 0x7fffu) | ((h & 0x7fffu) << 16); }

/* HEAD_SET_OVERSCAN_COLOR: RED 9:0, GRN 19:10, BLU 29:20 (cl507d.h) */
static u32 overscan_word(u32 rgb)
{
    u32 r = (rgb >> 16) & 0xff, g = (rgb >> 8) & 0xff, b = rgb & 0xff;
    return (r << 2) | (g << 12) | (b << 22);
}

/* head507d_view: the scaler control as nouveau programs it for 507d
 * (TAPS_1 both ways, response bias 0, whatever the ratio), then the in
 * and out viewports; OUT_MIN = OUT (the scaler never shrinks the picture
 * below the size asked). */
static void head_view(struct nv50_core *c, u32 h, const struct nv50_disp_view *v)
{
    u32 out[2];
    nv50_evo_mthd1(c, HEAD(0x08a4, h), 0x00000000);               /* OUTPUT_SCALER: taps 1, bias 0 */
    nv50_evo_mthd1(c, HEAD(0x08c8, h), pack_wh(v->iw, v->ih));    /* VIEWPORT_SIZE_IN */
    out[0] = pack_wh(v->ow, v->oh);                                /* VIEWPORT_SIZE_OUT */
    out[1] = pack_wh(v->ow, v->oh);                                /* VIEWPORT_SIZE_OUT_MIN */
    nv50_evo_mthd(c, HEAD(0x08d8, h), 2, out);
}

/* head507d_mode */
static void head_mode(struct nv50_core *c, u32 h, const struct nv50_head_mode *m)
{
    u32 v[7];
    v[0] = (m->clock & 0x3fffffu) | (2u << 22);                    /* PIXEL_CLOCK: FREQUENCY, MODE CLK_CUSTOM */
    v[1] = (m->interlace ? 1u : 0u) << 1;                          /* CONTROL: STRUCTURE */
    nv50_evo_mthd(c, HEAD(0x0804, h), 2, v);
    v[0] = overscan_word(nv50_disp_overscan_color);                /* OVERSCAN_COLOR */
    v[1] = pack_wh(m->h.active, m->v.active);                      /* RASTER_SIZE */
    v[2] = pack_wh(m->h.synce, m->v.synce);                        /* RASTER_SYNC_END */
    v[3] = pack_wh(m->h.blanke, m->v.blanke);                      /* RASTER_BLANK_END */
    v[4] = pack_wh(m->h.blanks, m->v.blanks);                      /* RASTER_BLANK_START */
    v[5] = pack_wh(m->v.blank2s, m->v.blank2e);                    /* RASTER_VERT_BLANK2: YSTART, YEND */
    v[6] = m->v.blankus & 0xfffu;                                  /* RASTER_VERT_BLANK_DMI: DURATION */
    nv50_evo_mthd(c, HEAD(0x0810, h), 7, v);
    nv50_evo_mthd1(c, HEAD(0x082c, h), 0x00000000);               /* DEFAULT_BASE_COLOR */
}

/* NV507D_HEAD_SET_PARAMS_FORMAT by depth (cl507d.h; base507c_format maps
 * DRM C8 / RGB565 / XRGB8888 to the same codes): I8 0x1e, R5G6B5 0xe8,
 * A8R8G8B8 0xcf. 0 for a depth the head cannot scan. */
static u32 core_format(u32 bpp)
{
    switch (bpp) {
    case 8:  return 0x1e;
    case 16: return 0xe8;
    case 32: return 0xcf;
    default: return 0;
    }
}

/* HEAD_SET_BASE_CHANNEL_USAGE_BOUNDS PIXEL_DEPTH by bytes per pixel
 * (head507d_base): BPP_8 0, BPP_16 1, BPP_32 3 */
static u32 base_depth(u32 bpp)
{
    return bpp == 8 ? 0u : bpp == 16 ? 1u : 3u;
}

/* head507d_core_set + head507d_core_calc: the format by depth, pitch layout */
static void head_core(struct nv50_core *c, u32 h, const struct nv50_disp_fb *fb)
{
    u32 v[4];
    nv50_evo_mthd1(c, HEAD(0x0860, h), (u32)(fb->vram_offset >> 8));   /* OFFSET(0): ORIGIN */
    v[0] = pack_wh(fb->width, fb->height);                         /* SIZE */
    v[1] = ((fb->pitch >> 8) << 8) | (1u << 20);                   /* STORAGE: BLOCK_HEIGHT ONE_GOB, PITCH, LAYOUT PITCH */
    v[2] = (core_format(fb->bpp) << 8) | (0u << 16) | (0u << 24);  /* PARAMS: FORMAT, KIND PITCH, PARTSTRIDE_256 */
    v[3] = NV50_DISP_HANDLE_VRAM;                                  /* CONTEXT_DMA_ISO */
    nv50_evo_mthd(c, HEAD(0x0868, h), 4, v);
    nv50_evo_mthd1(c, HEAD(0x08c0, h), 0x00000000);               /* VIEWPORT_POINT_IN(0): x 0, y 0 */
}

/* head827d_olut_set / head827d_olut_clr (the G84 class, this card's):
 * BASE_LUT_LO ENABLE (31), MODE (30: 0 LORES, 1 HIRES; head507d_olut picks
 * LORES for cpp 1, HIRES otherwise), ORIGIN 0; BASE_LUT_HI = offset >> 8;
 * and, unlike 507d, HEAD_SET_CONTEXT_DMA_LUT (0x85c) with the ctxdma the
 * table is read through (nouveau: the core's VRAM handle), 0 when off.
 * Without it the first 8 bpp mode set's UPDATE failed with ERROR 5
 * INVALID_STATE (VM, 2026-11-08). nouveau's olut_clr leaves BASE_LUT_HI as
 * it was; 0 here (no table). 5 dwords. */
static void head_lut(struct nv50_core *c, u32 h, u64 lut_offset, u32 mode)
{
    u32 v[2];
    v[0] = mode == NV50_DISP_LUT_OFF ? 0u : 0x80000000u | (mode == NV50_DISP_LUT_HIRES ? 0x40000000u : 0u);
    v[1] = mode == NV50_DISP_LUT_OFF ? 0u : (u32)(lut_offset >> 8);
    nv50_evo_mthd(c, HEAD(0x0840, h), 2, v);
    nv50_evo_mthd1(c, HEAD(0x085c, h), mode == NV50_DISP_LUT_OFF ? 0u : NV50_DISP_HANDLE_VRAM);
}

/* the LUT a head shows the framebuffer through: LORES at 8 bpp, the
 * caller's HIRES (a gamma ramp) or off at 16/32 */
static u32 fb_lut_mode(const struct nv50_disp_fb *fb)
{
    if (fb->bpp == 8) return NV50_DISP_LUT_LORES;
    return fb->lut_mode == NV50_DISP_LUT_HIRES ? NV50_DISP_LUT_HIRES : NV50_DISP_LUT_OFF;
}

/* head827d_olut_set (or _clr for OFF) on every head in `heads` (bit h),
 * one UPDATE: both heads read the same table (the desktop's palette, or
 * the gamma ramp) */
int nv50_disp_set_lut(struct nv50_core *c, u32 heads, u64 lut_offset, u32 mode)
{
    u32 h, n = 0;
    if (!c->disp || !c->disp->init_done || !heads || (heads >> NV50_DISP_HEADS)) return NV50_ERR_HW;
    if (mode > NV50_DISP_LUT_HIRES || (mode != NV50_DISP_LUT_OFF && (lut_offset & 0xff))) return NV50_ERR_INVAL;
    for (h = 0; h < NV50_DISP_HEADS; h++) if (heads & (1u << h)) n++;
    if (nv50_evo_wait(c, 5 * n + 3)) return NV50_ERR_HW;
    for (h = 0; h < NV50_DISP_HEADS; h++) if (heads & (1u << h)) head_lut(c, h, lut_offset, mode);
    return nv50_evo_update(c, NV_FALSE, 0);
}

/* drm_color_lut_extract(v, 11): rounded to 11 bits, clamped */
u16 nv50_disp_lut_extract11(u32 v)
{
    if (v > 0xffffu) v = 0xffffu;
    v = (v + (1u << 4)) >> 5;
    if (v > 0x7ffu) v = 0x7ffu;
    return (u16)(v << 3);
}

void nv50_disp_lut_entry16(volatile u16 *lut, u32 i, u32 r, u32 g, u32 b)
{
    if (i > 256) return;
    lut[i * 4 + 0] = nv50_disp_lut_extract11(r);
    lut[i * 4 + 1] = nv50_disp_lut_extract11(g);
    lut[i * 4 + 2] = nv50_disp_lut_extract11(b);
    lut[i * 4 + 3] = 0;
}

void nv50_disp_lut_repeat_last(volatile u16 *lut)
{
    lut[256 * 4 + 0] = lut[255 * 4 + 0];
    lut[256 * 4 + 1] = lut[255 * 4 + 1];
    lut[256 * 4 + 2] = lut[255 * 4 + 2];
    lut[256 * 4 + 3] = 0;
}

void nv50_disp_lut_write(volatile u16 *lut, u32 first, u32 count, const u32 *rgb)
{
    u32 i;
    if (first > 256 || count > 256 - first) return;
    for (i = 0; i < count; i++) {
        u32 v = rgb[i];
        lut[(first + i) * 4 + 0] = (u16)(((v >> 16) & 0xff) << 6);
        lut[(first + i) * 4 + 1] = (u16)(((v >> 8) & 0xff) << 6);
        lut[(first + i) * 4 + 2] = (u16)((v & 0xff) << 6);
        lut[(first + i) * 4 + 3] = 0;
    }
    if (first + count == 256) nv50_disp_lut_repeat_last(lut);   /* "replicate the last entry" (head507d_olut_load) */
}

/* a flip: HEAD_SET_OFFSET on every head in `heads` and one UPDATE without
 * a notifier, as nouveau's page flip on the base channel does; the display
 * takes it at the next vertical blank (nothing waits here, SCANOUT_STATUS
 * tells). With two heads both methods ride the same UPDATE (the display
 * policy's clone: both heads scan the same framebuffer). */
int nv50_disp_set_offset(struct nv50_core *c, u32 heads, u64 vram_offset)
{
    u32 h, n = 0;
    if (!c->disp || !c->disp->init_done || !heads || (heads >> NV50_DISP_HEADS)) return NV50_ERR_HW;
    if (vram_offset & 0xff) return NV50_ERR_INVAL;
    for (h = 0; h < NV50_DISP_HEADS; h++) if (heads & (1u << h)) n++;
    if (nv50_evo_wait(c, 2 * n + 3)) return NV50_ERR_HW;
    for (h = 0; h < NV50_DISP_HEADS; h++)
        if (heads & (1u << h)) nv50_evo_mthd1(c, HEAD(0x0860, h), (u32)(vram_offset >> 8));
    return nv50_evo_update(c, NV_FALSE, 0);
}

/* The OR of a DCB output: the first bit of its OR mask (nvkm_outp_acquire_or's
 * first choice, ior->id == __ffs(outp->info.or)); the IOR, or NULL with a log */
static struct nv50_ior *outp_ior(struct nv50_disp *d, u32 outp, u32 *id)
{
    const struct nv50_dcb_output *o = &d->outp[outp];
    u32 n = o->type == NV50_DCB_OUTPUT_ANALOG ? NV50_DISP_DACS : NV50_DISP_SORS;
    struct nv50_ior *tab = o->type == NV50_DCB_OUTPUT_ANALOG ? d->dac : d->sor;
    for (*id = 0; *id < n; (*id)++) if (o->or_ & (1u << *id)) break;
    if (*id >= n || !tab[*id].present) {
        os_err("disp: dcb %u: OR mask %x names no %s this board has (DACs %x, SORs %x)", outp, o->or_,
               o->type == NV50_DCB_OUTPUT_ANALOG ? "DAC" : "SOR", d->dac_mask, d->sor_mask);
        return NULL;
    }
    return &tab[*id];
}

/* head507d_core_clr + head507d_curs_clr + head827d_olut_clr: a head that
 * shows nothing (nouveau's nv50_head_flush_clr for a CRTC going inactive;
 * its ORs are detached by the caller). 2 + 6 + 5 dwords. */
static void head_clear(struct nv50_core *c, u32 h)
{
    nv50_evo_mthd1(c, HEAD(0x0874, h), 0x00000000);               /* HEAD_SET_CONTEXT_DMA_ISO: none */
    nv50_disp_head_cursor(c, h, NULL);                             /* cursor off */
    head_lut(c, h, 0, NV50_DISP_LUT_OFF);                          /* LUT off, its ctxdma 0 */
}

int nv50_disp_set_mode(struct nv50_core *c, u32 head, u32 outps, const struct nv50_disp_timing *t,
                       const struct nv50_disp_fb *fb, u32 scale, const struct nv50_disp_cursor *cur)
{
    struct nv50_disp_head_cfg cfg[NV50_DISP_HEADS];
    if (head >= NV50_DISP_HEADS) return NV50_ERR_INVAL;
    os_memset(cfg, 0, sizeof cfg);
    cfg[head].state = NV50_HEADCFG_ON;
    cfg[head].outps = outps;
    if (t) cfg[head].t = *t;
    cfg[head].scale = scale;
    cfg[head].cur = cur;
    return nv50_disp_set_heads(c, cfg, fb);
}

int nv50_disp_set_heads(struct nv50_core *c, const struct nv50_disp_head_cfg *cfg, const struct nv50_disp_fb *fb)
{
    struct nv50_disp *d = c->disp;
    struct nv50_head_mode m[NV50_DISP_HEADS];
    struct nv50_disp_view view[NV50_DISP_HEADS];
    u32 want_sor[NV50_DISP_HEADS], want_dac[NV50_DISP_HEADS];     /* OR masks each head attaches */
    u32 sor_ctrl[NV50_DISP_SORS], dac_pol[NV50_DISP_HEADS];
    u32 i, n, h, run0, nout = 0, touched = 0, on = 0;
    int r;

    if (!d || !d->init_done) return NV50_ERR_HW;
    if (nv50_disp_hooks.fail_set) {
        /* TEST HOOK (DispTest kind 1): a set that fails on a healthy engine */
        nv50_disp_hooks.fail_set--;
        os_warn("disp: TEST HOOK: mode set fails before anything is pushed (%u more)", nv50_disp_hooks.fail_set);
        return NV50_ERR_TIMEOUT;
    }
    for (i = 0; i < NV50_DISP_SORS; i++) sor_ctrl[i] = 0;
    for (h = 0; h < NV50_DISP_HEADS; h++) {
        want_sor[h] = want_dac[h] = 0;
        dac_pol[h] = 0;
        if (cfg[h].state > NV50_HEADCFG_ON) return NV50_ERR_INVAL;
        if (cfg[h].state != NV50_HEADCFG_KEEP) touched |= 1u << h;
        if (cfg[h].state == NV50_HEADCFG_ON) on |= 1u << h;
    }
    if (!on) {
        os_err("disp: mode set with no head to show anything");
        return NV50_ERR_INVAL;
    }
    for (h = 0; h < NV50_DISP_HEADS; h++) {
        const struct nv50_disp_timing *t = &cfg[h].t;
        u32 outps = cfg[h].outps;
        const struct nv50_disp_cursor *cur = cfg[h].cur;
        if (!(on & (1u << h))) continue;
        if (!outps || (outps >> NV50_DISP_OUTPS)) return NV50_ERR_INVAL;
        if (!t->clock || !t->htotal || !t->vtotal) {
            os_err("disp: head %u: no timing", h);
            return NV50_ERR_INVAL;
        }
        for (i = 0; i < NV50_DISP_OUTPS; i++) {
            const struct nv50_dcb_output *o = &d->outp[i];
            struct nv50_ior *ior;
            u32 id, proto, k;
            if (!(outps & (1u << i))) continue;
            if (!d->outp_valid[i]) {
                os_err("disp: no DCB entry %u", i);
                return NV50_ERR_INVAL;
            }
            if (o->type != NV50_DCB_OUTPUT_TMDS && o->type != NV50_DCB_OUTPUT_ANALOG) {
                os_err("disp: dcb %u type %x: only TMDS and ANALOG outputs are set natively", i, o->type);
                return NV50_ERR_UNSUPP;
            }
            if (!(o->heads & (1u << h))) {
                os_err("disp: dcb %u cannot be driven by head %u (heads %x)", i, h, o->heads);
                return NV50_ERR_INVAL;
            }
            if ((ior = outp_ior(d, i, &id)) == NULL) return NV50_ERR_INVAL;
            if (o->type == NV50_DCB_OUTPUT_TMDS) {
                for (k = 0; k < NV50_DISP_HEADS; k++)
                    if (want_sor[k] & (1u << id)) {
                        os_err("disp: dcb %u: SOR%u is already taken by another output of this set (head %u)", i, id, k);
                        return NV50_ERR_INVAL;
                    }
                /* nv50_sor_atomic_enable: the protocol by link; dual link at >=
                 * 165 MHz when the DCB allows both links (not for an HDMI sink:
                 * unknown here, so warn) */
                if (o->sorconf_link & 1) {
                    proto = 1;                                      /* SINGLE_TMDS_A */
                    if (t->clock >= 165000 && o->sorconf_link == 3) {
                        proto = 5;                                  /* DUAL_TMDS */
                        os_warn("disp: %u kHz: dual-link TMDS chosen; untested, and wrong for an HDMI sink", t->clock);
                    }
                } else {
                    proto = 2;                                      /* SINGLE_TMDS_B */
                }
                /* NV837D PIXEL_DEPTH (19:16): nouveau's asyh->or.depth is 0 for
                 * TMDS (ref/dumps/2026-11-08-nouveau-tmds.txt: 0x610b70 = 0x101) */
                sor_ctrl[id] = (1u << h) | (proto << 8) | ((t->nhsync ? 1u : 0u) << 12) | ((t->nvsync ? 1u : 0u) << 13);
                want_sor[h] |= 1u << id;
                ior->asy.link = o->sorconf_link;
            } else {
                for (k = 0; k < NV50_DISP_HEADS; k++)
                    if (want_dac[k] & (1u << id)) {
                        os_err("disp: dcb %u: DAC%u is already taken by another output of this set (head %u)", i, id, k);
                        return NV50_ERR_INVAL;
                    }
                want_dac[h] |= 1u << id;
                ior->asy.link = 0;
            }
            /* nvkm_outp_acquire_ior: asy.outp/link; the supervisor refreshes
             * the rest from the mirror at stage 1 */
            ior->asy.outp = (int)i;
            nout++;
        }
        if (cur && cur->enable && (cur->vram_offset & 0xff || (cur->size != 32 && cur->size != 64) || cur->comp > NV50_CURSOR_COMP_XOR ||
                                   cur->vram_offset < c->vram_rsvd_head ||
                                   cur->vram_offset + cur->size * cur->size * 4u > c->vram_size - c->vram_rsvd_tail)) {
            os_err("disp: cursor image at %llx size %u comp %u: bad, or not in our VRAM", (unsigned long long)cur->vram_offset,
                   cur->size, cur->comp);
            return NV50_ERR_INVAL;
        }
        if (cfg[h].scale > NV50_DISP_SCALE_ASPECT) {
            os_err("disp: head %u: scale %u: no such scaling mode", h, cfg[h].scale);
            return NV50_ERR_INVAL;
        }
    }
    if (!core_format(fb->bpp)) {
        os_err("disp: fb depth %u: only 8, 16 and 32 bpp can be scanned", fb->bpp);
        return NV50_ERR_INVAL;
    }
    if (fb->vram_offset & 0xff || fb->pitch & 0xff || fb->pitch < fb->width * (fb->bpp / 8)) {
        os_err("disp: fb at %llx pitch %u width %u depth %u: offset and pitch must be 256-byte multiples, pitch >= width * bytes",
               (unsigned long long)fb->vram_offset, fb->pitch, fb->width, fb->bpp);
        return NV50_ERR_INVAL;
    }
    if (fb_lut_mode(fb) != NV50_DISP_LUT_OFF && (fb->lut_offset & 0xff || fb->lut_offset < c->vram_rsvd_head ||
                                                 fb->lut_offset + NV50_DISP_LUT_BYTES > c->vram_size - c->vram_rsvd_tail)) {
        os_err("disp: 8 bpp (or a gamma ramp) needs a LUT in our VRAM, 256-byte aligned (%llx)", (unsigned long long)fb->lut_offset);
        return NV50_ERR_INVAL;
    }
    /* Rule 6: never the VBIOS's VRAM, the first 256 KB included. The
     * scanout window [0, bar1_ident) is where every client (GDI, the HAL's
     * flip chains) draws (BAR1 offset 0, core/design.md section 3), but
     * its first 256 KB hold the VBIOS's VGA planes, font and its own EVO
     * instance block (0x610010 = 1 at boot): a desktop at VRAM 0 overwrote
     * them (docs/history/hardware-2026-12-13.md 2026-11-08). So a framebuffer lies above the head,
     * inside the window (native.c: NV50_NATIVE_FB_OFFSET) or beyond it. */
    {
        u64 end = fb->vram_offset + (u64)fb->pitch * fb->height;
        if (fb->vram_offset < c->vram_rsvd_head || end > c->vram_size - c->vram_rsvd_tail) {
            os_err("disp: fb at %llx + %llu is in VRAM the VBIOS owns (head %llx, window %llx) or beyond VRAM",
                   (unsigned long long)fb->vram_offset, (unsigned long long)fb->pitch * fb->height,
                   (unsigned long long)c->vram_rsvd_head, (unsigned long long)c->bar1_ident);
            return NV50_ERR_INVAL;
        }
    }
    if (!fb->width || !fb->height || fb->width > 0x7fff || fb->height > 0x7fff) {
        os_err("disp: source %ux%u: bad size", fb->width, fb->height);
        return NV50_ERR_INVAL;
    }

    for (h = 0; h < NV50_DISP_HEADS; h++) {
        const struct nv50_disp_timing *t = &cfg[h].t;
        if (!(on & (1u << h))) {
            if (touched & (1u << h)) os_info("disp: head %u -> off (its ORs detached, no surface, no cursor, no LUT)", h);
            continue;
        }
        nv50_disp_mode_calc(t, &m[h]);
        nv50_disp_view_calc(fb->width, fb->height, t->hdisplay, t->vdisplay, cfg[h].scale, &view[h]);
        /* dac507d_ctrl's DAC_SET_POLARITY: HSYNC bit 0, VSYNC bit 1, NEGATIVE_TRUE = 1 */
        dac_pol[h] = (t->nhsync ? 1u : 0u) | ((t->nvsync ? 1u : 0u) << 1);
        os_info("disp: head %u -> dcb mask %02x (SORs %x, DACs %x%s): %ux%u@%u kHz (total %ux%u, sync %c%c), fb VRAM %llx pitch %u %u bpp",
                h, cfg[h].outps, want_sor[h], want_dac[h], (want_sor[h] && want_dac[h]) || (want_dac[h] & (want_dac[h] - 1)) ? ", clone" : "",
                t->hdisplay, t->vdisplay, t->clock, t->htotal, t->vtotal, t->nhsync ? '-' : '+', t->nvsync ? '-' : '+',
                (unsigned long long)fb->vram_offset, fb->pitch, fb->bpp);
        os_info("disp: head %u view: source %ux%u -> %ux%u on %ux%u (scale %u)", h, view[h].iw, view[h].ih, view[h].ow, view[h].oh,
                t->hdisplay, t->vdisplay, cfg[h].scale);
    }

    /* room per head shown: view 7 + mode 2+1+8+2 + core 2+5+2 + lut 5 +
     * base 2 + ovly 2 + dither 2 + procamp 2 + cursor 6 = 48; per head
     * cleared 2 + 6 + 5 = 13; ORs: dacs 3*(2+2) + sors 2*2 = 16; UPDATE */
    if (nv50_evo_wait(c, 2 * 48 + 16 + 3)) return NV50_ERR_HW;
    /* nv50_head_flush_set order, head by head */
    for (h = 0; h < NV50_DISP_HEADS; h++) {
        if (!(touched & (1u << h))) continue;
        if (!(on & (1u << h))) {
            head_clear(c, h);
            continue;
        }
        head_view(c, h, &view[h]);
        head_mode(c, h, &m[h]);
        head_core(c, h, fb);
        head_lut(c, h, fb->lut_offset, fb_lut_mode(fb));             /* head507d_olut_set / _clr */
        nv50_evo_mthd1(c, HEAD(0x0900, h), 0x00000001 | (base_depth(fb->bpp) << 8));  /* head507d_base: USABLE, BPP */
        nv50_evo_mthd1(c, HEAD(0x0904, h), 1u << 8);                 /* head507d_ovly: no overlay, BPP_16 */
        nv50_evo_mthd1(c, HEAD(0x08a0, h), 0x00000002);              /* head507d_dither: off, 8 bits */
        nv50_evo_mthd1(c, HEAD(0x08a8, h), 0x400u << 8);             /* head507d_procamp: RGB, sat cos 1024 */
        nv50_disp_head_cursor(c, h, cfg[h].cur);                      /* head827d_curs_set / _clr (M8) */
    }
    /* the DACs: nv50_dac_atomic_enable for those a head takes (OWNER that
     * head, PROTOCOL RGB_CRT 0, its timing's polarity), nv50_dac_atomic_
     * disable for any other the hardware shows on a head this set touches */
    for (i = 0; i < NV50_DISP_DACS; i++) {
        u32 v[2], owner = ~0u;
        if (!d->dac[i].present) continue;
        for (h = 0; h < NV50_DISP_HEADS; h++) if (want_dac[h] & (1u << i)) owner = h;
        if (owner != ~0u) {
            v[0] = 1u << owner;                                     /* DAC_SET_CONTROL: OWNER HEADn, RGB_CRT */
            v[1] = dac_pol[owner];                                  /* DAC_SET_POLARITY */
            nv50_evo_mthd(c, 0x0400 + i * 0x80, 2, v);
            os_info("disp: DAC%u <- head %u (dcb %d), polarity %x", i, owner, d->dac[i].asy.outp, dac_pol[owner]);
        } else if (d->dac[i].arm.head & touched) {
            os_info("disp: detaching DAC%u from head mask %x", i, d->dac[i].arm.head);
            nv50_evo_mthd1(c, 0x0400 + i * 0x80, 0x00000000);     /* DAC_SET_CONTROL: OWNER NONE */
            d->dac[i].asy.outp = -1;
        }
    }
    /* the SORs: SOR_SET_CONTROL for those a head takes, OWNER NONE for any
     * other the hardware shows on a head this set touches */
    for (i = 0; i < NV50_DISP_SORS; i++) {
        u32 owner = ~0u;
        if (!d->sor[i].present) continue;
        for (h = 0; h < NV50_DISP_HEADS; h++) if (want_sor[h] & (1u << i)) owner = h;
        if (owner != ~0u) {
            nv50_evo_mthd1(c, 0x0600 + i * 0x40, sor_ctrl[i]);
            os_info("disp: SOR%u <- head %u (dcb %d), SOR_SET_CONTROL %08x", i, owner, d->sor[i].asy.outp, sor_ctrl[i]);
        } else if (d->sor[i].arm.head & touched) {
            os_info("disp: detaching SOR%u from head mask %x", i, d->sor[i].arm.head);
            nv50_evo_mthd1(c, 0x0600 + i * 0x40, 0x00000000);
            d->sor[i].asy.outp = -1;
        }
    }

    /* nv50_disp_atomic_commit_core: UPDATE with the notifier; the three
     * supervisor stages run inside the wait (IED scripts, VPLL, clocks;
     * each stage serves every head that changed) */
    run0 = d->super_run;
    r = nv50_evo_update(c, NV_TRUE, 4000);
    if (r) {
        os_err("disp: mode set: UPDATE did not complete (%d)", r);
        return r;
    }
    /* nvkm_outp_route: the assembly state is armed now */
    nv50_disp_read_state(c);
    for (n = 0; n < NV50_DISP_SORS; n++) d->sor[n].arm.outp = d->sor[n].arm.head ? d->sor[n].asy.outp : -1;
    for (n = 0; n < NV50_DISP_DACS; n++) d->dac[n].arm.outp = d->dac[n].arm.head ? d->dac[n].asy.outp : -1;
    for (h = 0; h < NV50_DISP_HEADS; h++) {
        const struct nv50_head_state *s = &d->head[h].arm;
        nv_bool ok = NV_TRUE;
        if (!(touched & (1u << h))) continue;
        if (on & (1u << h)) {
            ok = s->htotal == m[h].h.active && s->vtotal == m[h].v.active && s->hz / 1000 == m[h].clock;
            os_info("disp: head %u armed: %ux%u total, blank %u-%u/%u-%u, sync end %u/%u, %u kHz", h, s->htotal, s->vtotal,
                    s->hblanks, s->hblanke, s->vblanks, s->vblanke, s->hsynce, s->vsynce, s->hz / 1000);
        }
        for (n = 0; n < NV50_DISP_SORS; n++) {
            nv_bool want = (want_sor[h] & (1u << n)) != 0, armed = (d->sor[n].arm.head & (1u << h)) != 0;
            if (want) os_info("disp:   SOR%u owner %x proto %u", n, d->sor[n].arm.head, d->sor[n].arm.proto_evo);
            if ((want && !armed) || (!(on & (1u << h)) && armed)) ok = NV_FALSE;    /* taken, or a head turned off left it */
        }
        for (n = 0; n < NV50_DISP_DACS; n++) {
            nv_bool want = (want_dac[h] & (1u << n)) != 0, armed = (d->dac[n].arm.head & (1u << h)) != 0;
            if (want)
                os_info("disp:   DAC%u owner %x proto %u, power 0x%06x %08x", n, d->dac[n].arm.head, d->dac[n].arm.proto_evo,
                        0x61a004 + n * 0x800, nv_rd32(c, 0x61a004 + n * 0x800));
            if ((want && !armed) || (!(on & (1u << h)) && armed)) ok = NV_FALSE;
        }
        if (!ok) {
            os_err("disp: mode set: head %u's armed state does not match the request", h);
            nv50_disp_log_state(c, "mode set mismatch");
            return NV50_ERR_HW;
        }
    }
    if (d->super_run - run0 != 3)
        os_warn("disp: %u supervisor stage(s) ran during this mode set (3 expected)", d->super_run - run0);
    (void)nout;
    return NV50_OK;
}
