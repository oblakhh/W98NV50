/*
 * mode.c - head and OR methods, the mode set (disp.h).
 *
 * Ports: dispnv50/head.c nv50_head_atomic_check_mode (the timing math),
 * nv50_head_atomic_check_view (the scaling math, M6)
 * and nv50_head_flush_set (method order: view, mode, core, base, ovly,
 * dither, procamp), dispnv50/head507d.c head507d_view/_mode/_core_set/
 * _base/_ovly/_dither/_procamp/_olut_clr, dispnv50/sor507d.c sor507d_ctrl,
 * dispnv50/dac507d.c dac507d_ctrl, dispnv50/disp.c nv50_sor_atomic_enable
 * (the TMDS protocol by link) and nv50_dac_atomic_disable, then
 * nv50_disp_atomic_commit_core (UPDATE with the notifier).
 *
 * Divergences (docs/modeset-plan.md M4):
 *  - No HDMI (nv50_hdmi_enable's infoframes and 0x6165a4 HDMI_CTRL): the
 *    sink is driven as DVI. nouveau's TMDS dump has them on.
 *  - Values nouveau's DRM state machine derives from connector properties
 *    are fixed to its defaults: dither 8 bits off (0x2), procamp saturation
 *    1024 (0x40000), no LUT, no cursor, no overlay.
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

/* Not nouveau's 0: on the card (docs/hw/STATUS.md 2026-11-08 M6) the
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

/* head507d_core_set + head507d_core_calc: A8R8G8B8, pitch layout */
static void head_core(struct nv50_core *c, u32 h, const struct nv50_disp_fb *fb)
{
    u32 v[4];
    nv50_evo_mthd1(c, HEAD(0x0860, h), (u32)(fb->vram_offset >> 8));   /* OFFSET(0): ORIGIN */
    v[0] = pack_wh(fb->width, fb->height);                         /* SIZE */
    v[1] = ((fb->pitch >> 8) << 8) | (1u << 20);                   /* STORAGE: BLOCK_HEIGHT ONE_GOB, PITCH, LAYOUT PITCH */
    v[2] = (0xcfu << 8) | (0u << 16) | (0u << 24);                 /* PARAMS: FORMAT A8R8G8B8, KIND PITCH, PARTSTRIDE_256 */
    v[3] = NV50_DISP_HANDLE_VRAM;                                  /* CONTEXT_DMA_ISO */
    nv50_evo_mthd(c, HEAD(0x0868, h), 4, v);
    nv50_evo_mthd1(c, HEAD(0x08c0, h), 0x00000000);               /* VIEWPORT_POINT_IN(0): x 0, y 0 */
}

int nv50_disp_set_mode(struct nv50_core *c, u32 head, u32 outp, const struct nv50_disp_timing *t,
                       const struct nv50_disp_fb *fb, u32 scale)
{
    struct nv50_disp *d = c->disp;
    const struct nv50_dcb_output *o;
    struct nv50_head_mode m;
    struct nv50_disp_view view;
    struct nv50_ior *sor;
    u32 sor_id, proto, ctrl, i, n, run0;
    int r;

    if (!d || !d->init_done) return NV50_ERR_HW;
    if (head >= NV50_DISP_HEADS || outp >= NV50_DISP_OUTPS || !d->outp_valid[outp]) return NV50_ERR_INVAL;
    o = &d->outp[outp];
    if (o->type != NV50_DCB_OUTPUT_TMDS) {
        os_err("disp: dcb %u type %x: only TMDS is set natively yet (M5 adds the DAC)", outp, o->type);
        return NV50_ERR_UNSUPP;
    }
    if (!(o->heads & (1u << head))) {
        os_err("disp: dcb %u cannot be driven by head %u (heads %x)", outp, head, o->heads);
        return NV50_ERR_INVAL;
    }
    /* identity SOR assignment: the DCB's OR (nvkm_outp_acquire_or's first
     * choice, ior->id == __ffs(outp->info.or)) */
    for (sor_id = 0; sor_id < NV50_DISP_SORS; sor_id++) if (o->or_ & (1u << sor_id)) break;
    if (sor_id >= NV50_DISP_SORS || !d->sor[sor_id].present) {
        os_err("disp: dcb %u: OR mask %x names no SOR this board has (%x)", outp, o->or_, d->sor_mask);
        return NV50_ERR_INVAL;
    }
    sor = &d->sor[sor_id];
    if (fb->vram_offset & 0xff || fb->pitch & 0xff || fb->pitch < fb->width * 4) {
        os_err("disp: fb at %llx pitch %u width %u: offset and pitch must be 256-byte multiples, pitch >= width * 4",
               (unsigned long long)fb->vram_offset, fb->pitch, fb->width);
        return NV50_ERR_INVAL;
    }
    if (fb->vram_offset < c->vram_rsvd_head || fb->vram_offset + (u64)fb->pitch * fb->height > c->vram_size - c->vram_rsvd_tail) {
        os_err("disp: fb at %llx + %llu is in VRAM the VBIOS owns or beyond VRAM", (unsigned long long)fb->vram_offset,
               (unsigned long long)fb->pitch * fb->height);
        return NV50_ERR_INVAL;          /* rule 6: never the VBIOS's VRAM */
    }
    if (!fb->width || !fb->height || fb->width > 0x7fff || fb->height > 0x7fff || scale > NV50_DISP_SCALE_ASPECT) {
        os_err("disp: source %ux%u scale %u: bad size or scaling mode", fb->width, fb->height, scale);
        return NV50_ERR_INVAL;
    }

    nv50_disp_mode_calc(t, &m);
    nv50_disp_view_calc(fb->width, fb->height, t->hdisplay, t->vdisplay, scale, &view);

    /* nv50_sor_atomic_enable: the protocol by link; dual link at >= 165 MHz
     * when the DCB allows both links (not for an HDMI sink: unknown here,
     * so warn) */
    if (o->sorconf_link & 1) {
        proto = 1;                                              /* SINGLE_TMDS_A */
        if (t->clock >= 165000 && o->sorconf_link == 3) {
            proto = 5;                                          /* DUAL_TMDS */
            os_warn("disp: %u kHz: dual-link TMDS chosen; untested, and wrong for an HDMI sink", t->clock);
        }
    } else {
        proto = 2;                                              /* SINGLE_TMDS_B */
    }
    ctrl = (1u << head) | (proto << 8) | ((t->nhsync ? 1u : 0u) << 12) | ((t->nvsync ? 1u : 0u) << 13);
    /* NV837D PIXEL_DEPTH (19:16): nouveau's asyh->or.depth is 0 for TMDS
     * (ref/dumps/2026-11-08-nouveau-tmds.txt: 0x610b70 = 0x101) */

    /* nvkm_outp_acquire_ior: asy.outp/link; the supervisor refreshes the
     * rest from 0x610b70 at stage 1 */
    sor->asy.outp = (int)outp;
    sor->asy.link = o->sorconf_link;

    os_info("disp: head %u -> dcb %u on %s: %ux%u@%u kHz (total %ux%u), SOR_SET_CONTROL %08x, fb VRAM %llx pitch %u",
            head, outp, sor_id ? "SOR1" : "SOR0", t->hdisplay, t->vdisplay, t->clock, t->htotal, t->vtotal, ctrl,
            (unsigned long long)fb->vram_offset, fb->pitch);
    os_info("disp: view: source %ux%u -> %ux%u on %ux%u (scale %u)", view.iw, view.ih, view.ow, view.oh,
            t->hdisplay, t->vdisplay, scale);

    /* room: view 7 + mode 2+1+8+2 + core 2+5+2 + lut 2 + base 2 + ovly 2 +
     * dither 2 + procamp 2 + dacs 2*3 + sor 2 = 47 */
    if (nv50_evo_wait(c, 48)) return NV50_ERR_HW;
    /* nv50_head_flush_set order */
    head_view(c, head, &view);
    head_mode(c, head, &m);
    head_core(c, head, fb);
    nv50_evo_mthd1(c, HEAD(0x0840, head), 0x00000000);           /* head507d_olut_clr: BASE_LUT_LO disable */
    nv50_evo_mthd1(c, HEAD(0x0900, head), 0x00000001 | (3u << 8)); /* head507d_base: USABLE, BPP_32 */
    nv50_evo_mthd1(c, HEAD(0x0904, head), 1u << 8);              /* head507d_ovly: no overlay, BPP_16 */
    nv50_evo_mthd1(c, HEAD(0x08a0, head), 0x00000002);           /* head507d_dither: off, 8 bits */
    nv50_evo_mthd1(c, HEAD(0x08a8, head), 0x400u << 8);          /* head507d_procamp: RGB, sat cos 1024 */
    /* nv50_dac_atomic_disable for any DAC the hardware shows on this head */
    for (i = 0; i < NV50_DISP_DACS; i++) {
        if (d->dac[i].present && (d->dac[i].arm.head & (1u << head))) {
            os_info("disp: detaching DAC%u from head %u", i, head);
            nv50_evo_mthd1(c, 0x0400 + i * 0x80, 0x00000000);     /* DAC_SET_CONTROL: OWNER NONE */
            d->dac[i].asy.outp = -1;
        }
    }
    nv50_evo_mthd1(c, 0x0600 + sor_id * 0x40, ctrl);             /* SOR_SET_CONTROL */

    /* nv50_disp_atomic_commit_core: UPDATE with the notifier; the three
     * supervisor stages run inside the wait (IED scripts, VPLL, clocks) */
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
    {
        const struct nv50_head_state *s = &d->head[head].arm;
        os_info("disp: head %u armed: %ux%u total, blank %u-%u/%u-%u, sync end %u/%u, %u kHz; %s owner %x proto %u",
                head, s->htotal, s->vtotal, s->hblanks, s->hblanke, s->vblanks, s->vblanke, s->hsynce, s->vsynce,
                s->hz / 1000, sor_id ? "SOR1" : "SOR0", sor->arm.head, sor->arm.proto_evo);
        if (s->htotal != m.h.active || s->vtotal != m.v.active || s->hz / 1000 != m.clock || !(sor->arm.head & (1u << head))) {
            os_err("disp: mode set: the armed state does not match the request");
            nv50_disp_log_state(c, "mode set mismatch");
            return NV50_ERR_HW;
        }
    }
    if (d->super_run - run0 != 3)
        os_warn("disp: %u supervisor stage(s) ran during this mode set (3 expected)", d->super_run - run0);
    return NV50_OK;
}
