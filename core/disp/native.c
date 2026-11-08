/*
 * native.c - the native display path behind the api.h display calls
 * (modesetting M7, docs/modeset-plan.md): what nv50tool disp-set does on
 * Linux, as nv50core.vxd does it for nv50.drv.
 *
 *  - The probe (nv50_native_probe, from the first MODE_LIST): the ROM from
 *    PROM, the DCB, the EDID of each TMDS output over its I2C port. The
 *    output is the first TMDS entry with an EDID (its preferred timing is
 *    the output timing), else the first TMDS entry with CEA 1080p60. Only
 *    reads and the I2C bit-bang: the VBIOS's picture is not touched. The
 *    result is kept, a failure too: then NV50_COREF_NATIVE_DISP stays
 *    clear and the display driver keeps its VBE path.
 *  - The mode table is fixed (the desktop sizes the 2D and D3D code run
 *    today at 8/16/32 bpp); the engine scales each onto the output timing
 *    (M6). The framebuffer starts at VRAM NV50_NATIVE_FB_OFFSET (1 MiB,
 *    above the VBIOS's head: rule 6, disp.h) inside the scanout window
 *    (BAR1 offset 0 / GET_INFO fb_gpu) with a 256-byte-multiple pitch;
 *    nv50.drv and nv50hal.dll take the base from GET_INFO fb_offset /
 *    mode_set_out.fb_offset (0 again on the VBE path).
 *  - MODE_SET initialises the engine on first use (nv50_disp_init: the
 *    VBIOS handover) and after a release. The VBIOS has initialised the
 *    display long before (POST, its VBE mode): the core never POSTs (a
 *    native set after a bare POST completes but the sink stays dark,
 *    STATUS.md 2026-11-08).
 *  - MODE_RELEASE parks the engine for the VBIOS (a DOS box, Disable):
 *    with every policy its interrupts go off and it is marked released
 *    (nv50_disp_release: the ISR acks nothing, no stage runs), then the
 *    policy decides about the channel and the handover registers
 *    (api.h). The next MODE_SET finishes the stale state and re-inits.
 *  - SCANOUT_BASE is HEAD_SET_OFFSET + UPDATE, SCANOUT_STATUS reads the
 *    head's raster (the sink's timing) and names the desktop's rows in
 *    it, PALETTE_SET writes the other half of a double-buffered LUT and
 *    points the head at it (nouveau's olut).
 *  - CURSOR_SET (M8, curs.c) converts USER's shape into the other half of
 *    a double-buffered cursor image BO and pushes the head's cursor
 *    methods with an UPDATE; the shape is kept and pushed again by every
 *    mode set (after a release too). CURSOR_MOVE writes the cursor PIO
 *    channel. MODE_RELEASE turns the cursor off and deactivates its
 *    channel before the engine is released.
 *
 * Portable (GCC and Open Watcom). Everything that touches the engine runs
 * outside os_lock (the waits poll with interrupts on).
 */
#include "disp/disp.h"
#include "disp/edid.h"
#include "disp/i2c.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_regs_extra.h"

static const struct { u16 w, h; } native_sizes[NV50_NATIVE_SIZES] = {
    { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 1024 }, { 1600, 1200 }, { 1920, 1080 }, { 1920, 1200 }
};
static const u8 native_depths[NV50_NATIVE_DEPTHS] = { 8, 16, 32 };

#define NATIVE_LUT_HALF     0x1000u     /* the two LUT tables, 4 KiB apart in one 8 KiB BO */
#define NATIVE_EDID_TRIES   3

void nv50_native_mode_table(struct nv50_mode_list_out *out)
{
    u32 i, j, n = 0;
    os_memset(out, 0, sizeof *out);
    for (i = 0; i < NV50_NATIVE_SIZES; i++) {
        for (j = 0; j < NV50_NATIVE_DEPTHS; j++) {
            struct nv50_mode *m = &out->modes[n];
            m->id = n;
            m->width = native_sizes[i].w;
            m->height = native_sizes[i].h;
            m->bpp = native_depths[j];
            m->pitch = (m->width * m->bpp / 8 + 255u) & ~255u;   /* the core surface's STORAGE pitch */
            m->refresh = 0;
            m->flags = NV50_MODEF_LFB | NV50_MODEF_NATIVE | (m->bpp == 8 ? NV50_MODEF_PALETTE : 0u);
            n++;
        }
    }
    out->count = n;
}

static u32 timing_hz(const struct nv50_disp_timing *t)
{
    u64 px = (u64)t->htotal * t->vtotal;
    if (!px) return 0;
    return (u32)(((u64)t->clock * 1000ull + px / 2) / px);
}

static struct nv50_native *native_get(struct nv50_core *c)
{
    struct nv50_native *n = c->native;
    if (n) return n;
    n = (struct nv50_native *)os_malloc(sizeof *n);
    if (!n) return NULL;
    os_memset(n, 0, sizeof *n);
    n->outp = ~0u;
    n->cur.id = ~0u;
    n->state = NV50_DISPS_OFF;
    c->native = n;
    return n;
}

static const char *state_name(u32 s)
{
    switch (s) {
    case NV50_DISPS_OFF: return "off";
    case NV50_DISPS_AVAIL: return "available";
    case NV50_DISPS_UP: return "up";
    case NV50_DISPS_RELEASED: return "released";
    default: return "FAILED";
    }
}

nv_bool nv50_native_avail(const struct nv50_core *c)
{
    const struct nv50_native *n = c->native;
    return n && (n->state == NV50_DISPS_AVAIL || n->state == NV50_DISPS_UP || n->state == NV50_DISPS_RELEASED);
}

nv_bool nv50_native_up(const struct nv50_core *c)
{
    const struct nv50_native *n = c->native;
    return n && n->state == NV50_DISPS_UP && c->disp && c->disp->init_done;
}

/* ---------------------------------------------------------------- probe */

static void sink_name(struct nv50_native *n, const struct nv50_edid *e)
{
    u32 i = 0, k;
    for (k = 0; e->mfg[k] && i < 3; k++) n->sink[i++] = e->mfg[k];
    n->sink[i++] = ' ';
    for (k = 0; e->name[k] && i < sizeof n->sink - 1; k++) n->sink[i++] = e->name[k];
    n->sink[i] = 0;
}

/* The EDID of DCB output `outp` over its I2C port. 0 with `t` filled, -1. */
static int probe_edid(struct nv50_core *c, struct nv50_native *n, u32 outp, const struct nv50_dcb_output *o,
                      struct nv50_disp_timing *t)
{
    struct nv50_i2c_bus bus;
    struct nv50_edid e;
    u8 *buf;
    u32 len = 0;
    int r = -1;

    if (nv50_i2c_bus_open(c, &n->bios, o->i2c_index, &bus) != NV50_OK) {
        os_warn("native: dcb %u: I2C index %u is not a bit-banged port we know", outp, o->i2c_index);
        return -1;
    }
    buf = (u8 *)os_malloc(NV50_EDID_MAX);
    if (!buf) return -1;
    nv50_i2c_bus_init(&bus);
    if (nv50_edid_read(&bus, buf, &len, NATIVE_EDID_TRIES) == 0 && nv50_edid_parse(buf, &e, t) == 0) {
        if (e.preferred_valid) {
            sink_name(n, &e);
            os_info("native: dcb %u (i2c %u, port %06x): EDID %s %04x \"%s\" 1.%u, %u block(s): preferred %ux%u @ %u kHz "
                    "(total %ux%u, %u Hz)", outp, o->i2c_index, bus.addr, e.mfg, e.product, e.name, e.revision,
                    (u32)e.extensions + 1, t->hdisplay, t->vdisplay, t->clock, t->htotal, t->vtotal, timing_hz(t));
            r = 0;
        } else {
            os_warn("native: dcb %u: EDID %s %04x \"%s\" has no usable detailed timing", outp, e.mfg, e.product, e.name);
        }
    } else {
        os_info("native: dcb %u (i2c %u, port %06x): no EDID", outp, o->i2c_index, bus.addr);
    }
    os_free(buf);
    return r;
}

int nv50_native_probe(struct nv50_core *c)
{
    struct nv50_native *n = native_get(c);
    struct nv50_dcb_output o;
    u32 i, first_tmds = ~0u, tmds = 0;
    u8 ver = 0xff, len;
    int r;

    if (!n) return NV50_ERR_NOMEM;
    if (n->state == NV50_DISPS_FAILED) return NV50_ERR_HW;
    if (n->state != NV50_DISPS_OFF) return NV50_OK;
    if (!c->vram_ready || !c->instmem_ready) {
        os_err("native: probe before the core is up (vram %d, instmem %d)", c->vram_ready, c->instmem_ready);
        return NV50_ERR_HW;
    }

    os_info("native: probe: display state 0x610024 %08x 0x6194e8 %08x 0x610010 %08x 0x610200 %08x SOR %08x %08x "
            "head0 total %08x clock %08x", nv_rd32(c, NV_PDISPLAY_INTR_1), nv_rd32(c, NV50_DISP_VBIOS_HANDOVER),
            nv_rd32(c, 0x610010), nv_rd32(c, 0x610200), nv_rd32(c, 0x610b70), nv_rd32(c, 0x610b74),
            nv_rd32(c, NV_PDISPLAY_HEAD_TOTAL(0) + 4), nv_rd32(c, NV_PDISPLAY_HEAD_CLOCK(0) + 4));

    if (!n->rom) n->rom = (u8 *)os_malloc(NV50_NATIVE_ROM_SIZE);
    if (!n->rom) return NV50_ERR_NOMEM;
    r = nv50_bios_load_prom(c, &n->bios, n->rom, NV50_NATIVE_ROM_SIZE);
    if (r != NV50_OK) {
        os_err("native: probe: no VBIOS image from PROM (%d): the VBE path stays", r);
        n->state = NV50_DISPS_FAILED;
        return r;
    }
    n->bios_ok = NV_TRUE;
    os_info("native: VBIOS %02x.%02x.%02x.%02x.%02x from PROM (%u bytes, BIT at %04x, crystal %u kHz)", n->bios.ver_major,
            n->bios.ver_chip, n->bios.ver_minor, n->bios.ver_micro, n->bios.ver_patch, n->bios.size, n->bios.bit_offset,
            n->bios.crystal);

    for (i = 0; i < NV50_DISP_OUTPS && nv50_dcb_outp_parse(&n->bios, (u8)i, &ver, &len, &o); i++) {
        if ((ver & 0xf0) != 0x40) {
            os_err("native: DCB %02x is not 4.x: the VBE path stays", ver);
            n->state = NV50_DISPS_FAILED;
            return NV50_ERR_UNSUPP;
        }
        if (o.type == NV50_DCB_OUTPUT_UNUSED) continue;
        if (o.type == NV50_DCB_OUTPUT_EOL) break;
        os_info("native: dcb %u: type %x or %x link %x heads %x connector %u i2c %u%s", i, o.type, o.or_, o.link, o.heads,
                o.connector, o.i2c_index, o.type == NV50_DCB_OUTPUT_TMDS ? " (TMDS)" : "");
        if (o.type != NV50_DCB_OUTPUT_TMDS || !(o.heads & 1u)) continue;
        tmds++;
        if (first_tmds == ~0u) first_tmds = i;
        if (n->outp == ~0u && probe_edid(c, n, i, &o, &n->timing) == 0) {
            n->outp = i;
            n->edid_ok = NV_TRUE;
        }
    }
    if (n->outp == ~0u) {
        if (first_tmds == ~0u) {
            os_err("native: no TMDS output on head 0 in the DCB (%u entries): the VBE path stays", i);
            n->state = NV50_DISPS_FAILED;
            return NV50_ERR_UNSUPP;
        }
        n->outp = first_tmds;
        nv50_disp_timing_1080p60(&n->timing);
        os_memcpy(n->sink, "no EDID", 8);
        os_warn("native: no EDID on any of %u TMDS output(s): dcb %u with the fixed CEA 1920x1080p60 timing", tmds, n->outp);
    }
    n->head = 0;
    n->state = NV50_DISPS_AVAIL;
    os_info("native: available: dcb %u, sink \"%s\", output timing %ux%u @ %u Hz; %u desktop modes", n->outp, n->sink,
            n->timing.hdisplay, n->timing.vdisplay, timing_hz(&n->timing), NV50_NATIVE_MODES);
    return NV50_OK;
}

int nv50_native_mode_list(struct nv50_core *c, struct nv50_mode_list_out *out)
{
    struct nv50_native *n;
    u32 hz, i;
    int r;
    if ((r = nv50_native_probe(c)) != NV50_OK) {
        os_memset(out, 0, sizeof *out);
        return r;
    }
    n = c->native;
    nv50_native_mode_table(out);
    hz = timing_hz(&n->timing);
    for (i = 0; i < out->count; i++) out->modes[i].refresh = hz;
    return NV50_OK;
}

/* ---------------------------------------------------------------- the LUT (8 bpp) */

static volatile u16 *lut_table(struct nv50_native *n, u32 half)
{
    return (volatile u16 *)((u8 *)n->lut->cpu + half * NATIVE_LUT_HALF);
}

static int lut_ensure(struct nv50_core *c, struct nv50_native *n)
{
    u32 i;
    nv_bool blank = NV_TRUE;
    if (n->lut) return NV50_OK;
    n->lut = nv50_bo_new_kernel(c, 2 * NATIVE_LUT_HALF, NV50_BO_FLAG_ZERO);
    if (!n->lut || !n->lut->cpu) {
        os_err("native: cannot allocate the 8 bpp LUT (CPU-mapped VRAM)");
        n->lut = NULL;
        return NV50_ERR_NOMEM;
    }
    for (i = 0; i < 256 && blank; i++) if (n->palette[i]) blank = NV_FALSE;
    if (blank)                          /* nothing set yet: a grey ramp, so the picture is visible */
        for (i = 0; i < 256; i++) n->palette[i] = i << 16 | i << 8 | i;
    nv50_disp_lut_write(lut_table(n, 0), 0, 256, n->palette);
    nv50_disp_lut_write(lut_table(n, 1), 0, 256, n->palette);
    n->lut_half = 0;
    os_wmb();
    os_info("native: LUT at VRAM %llx (two tables)", (unsigned long long)n->lut->vram_offset);
    return NV50_OK;
}

static void lut_free(struct nv50_core *c, struct nv50_native *n)
{
    if (!n->lut) return;
    nv50_bo_free(c, n->lut->handle, 0, 0);
    n->lut = NULL;
}

/* ---------------------------------------------------------------- the cursor (M8) */

static int curs_ensure(struct nv50_core *c, struct nv50_native *n)
{
    if (n->curs_bo) return NV50_OK;
    n->curs_bo = nv50_bo_new_kernel(c, 2 * NV50_CURS_IMAGE_BYTES, NV50_BO_FLAG_ZERO);
    if (!n->curs_bo || !n->curs_bo->cpu || (n->curs_bo->vram_offset & 0xff)) {
        os_err("native: cannot allocate the cursor images (CPU-mapped VRAM, 256-byte aligned)");
        n->curs_bo = NULL;
        return NV50_ERR_NOMEM;
    }
    n->curs_half = 0;
    os_info("native: cursor images at VRAM %llx (two)", (unsigned long long)n->curs_bo->vram_offset);
    return NV50_OK;
}

static const char *comp_name(u32 comp)
{
    return comp == NV50_CURSOR_COMP_XOR ? "xor" : comp == NV50_CURSOR_COMP_PREMULT ? "premult" : "alpha";
}

int nv50_native_cursor_set(struct nv50_core *c, const struct nv50_cursor_set_in *in, const u8 *bits,
                           struct nv50_cursor_set_out *out)
{
    struct nv50_native *n = c->native;
    struct nv50_cursor_conv cv;
    struct nv50_disp_cursor cur;
    u32 *img, half;
    int r;

    os_memset(out, 0, sizeof *out);
    if (!nv50_native_up(c)) {
        out->mode = NV50_CURSOR_SOFT;
        out->reason = NV50_CURSOR_WHY_NOCHAN;
        return NV50_ERR_HW;
    }
    n->curs_sets++;
    if (!c->disp->curs.init) {
        /* no cursor channel this session: the shape is the DIB engine's,
         * and the head shows no cursor */
        out->mode = NV50_CURSOR_SOFT;
        out->reason = NV50_CURSOR_WHY_NOCHAN;
        n->shape = *out;
        return NV50_OK;
    }
    if (in->flags & NV50_CURSORF_HIDE) {
        os_memset(&cur, 0, sizeof cur);
        r = n->hwcur.enable ? nv50_disp_set_cursor(c, n->head, &cur) : NV50_OK;
        if (r != NV50_OK) {
            os_err("native: cursor hide: push failed (%d)", r);
            return r;
        }
        n->hwcur = cur;
        out->mode = NV50_CURSOR_OFF;
        n->shape = *out;
        return NV50_OK;
    }
    if (!bits) return NV50_ERR_INVAL;
    if ((r = curs_ensure(c, n)) != NV50_OK) return r;
    img = (u32 *)os_malloc(NV50_CURS_IMAGE_BYTES);
    if (!img) return NV50_ERR_NOMEM;
    nv50_cursor_convert(in, bits, n->palette, img, &cv);
    out->mode = cv.mode;
    out->comp = cv.comp;
    out->size = cv.size;
    out->reason = cv.reason;
    os_memset(&cur, 0, sizeof cur);
    if (cv.mode == NV50_CURSOR_HW) {
        /* the other image: the engine may read the current one until the
         * vertical blank takes the UPDATE */
        half = n->curs_half ^ 1u;
        os_memcpy((u8 *)n->curs_bo->cpu + half * NV50_CURS_IMAGE_BYTES, img, cv.size * cv.size * 4u);
        os_wmb();
        cur.enable = NV_TRUE;
        cur.size = cv.size;
        cur.comp = cv.comp;
        cur.vram_offset = n->curs_bo->vram_offset + half * NV50_CURS_IMAGE_BYTES;
    } else {
        half = n->curs_half;
    }
    os_free(img);
    /* HW: show it; SOFT/OFF: the head's cursor goes off (the caller draws
     * the shape itself, or nothing) */
    if (cur.enable || n->hwcur.enable) {
        r = nv50_disp_set_cursor(c, n->head, &cur);
        if (r != NV50_OK) {
            os_err("native: cursor set: push failed (%d)", r);
            return r;
        }
    }
    n->curs_half = half;
    n->hwcur = cur;
    n->shape = *out;
    n->curs_hot_x = in->hot_x;
    n->curs_hot_y = in->hot_y;
    os_info("native: cursor %ux%u hot %u,%u %s xor %u bpp: %u opaque, %u inverting, %u clear -> %s (%s, %u x %u, image %u)",
            in->width, in->height, in->hot_x, in->hot_y, in->xor_bpp == 1 ? "mono" : "colour", in->xor_bpp, cv.n_opaque,
            cv.n_invert, cv.n_clear, cv.mode == NV50_CURSOR_HW ? "hardware" : cv.mode == NV50_CURSOR_OFF ? "off (empty)" :
            cv.reason == NV50_CURSOR_WHY_SIZE ? "SOFTWARE (too large)" : "SOFTWARE (format)",
            comp_name(cv.comp), cv.size, cv.size, half);
    /* the position again: the hot spot may have moved (CURSOR_MOVE clients;
     * the user-page clients re-send theirs) */
    if (cur.enable && n->curs_pos_known) nv50_curs_point(c, n->curs_x - (s32)n->curs_hot_x, n->curs_y - (s32)n->curs_hot_y);
    return NV50_OK;
}

int nv50_native_cursor_move(struct nv50_core *c, s32 x, s32 y)
{
    struct nv50_native *n = c->native;
    if (!nv50_native_up(c)) return NV50_ERR_HW;
    n->curs_x = x;
    n->curs_y = y;
    n->curs_pos_known = NV_TRUE;
    n->curs_moves++;
    if (!c->disp->curs.init) return NV50_ERR_HW;
    return nv50_curs_point(c, x - (s32)n->curs_hot_x, y - (s32)n->curs_hot_y);
}

u32 nv50_native_curs_lin(const struct nv50_core *c)
{
    if (!nv50_native_up(c) || !c->disp->curs.init || !c->bar0.cpu) return 0;
    return (u32)(uptr)c->bar0.cpu + 0x00640000u + NV50_DISP_CURS_CHID * 0x1000u;
}

/* before the engine is released or finished: the head's cursor off (an
 * UPDATE the release's drain waits for) and the cursor channel down; the
 * shape stays in n->hwcur for the next mode set. */
static void curs_park(struct nv50_core *c, struct nv50_native *n)
{
    struct nv50_disp_cursor off;
    if (!c->disp || c->disp->released || !c->disp->init_done) return;
    if (!c->disp->curs.init) return;
    os_memset(&off, 0, sizeof off);
    if (n->hwcur.enable && nv50_disp_set_cursor(c, n->head, &off) != NV50_OK)
        os_warn("native: release: the cursor-off push failed; the VBIOS inherits the cursor state");
    nv50_curs_chan_fini(c);
}

/* ---------------------------------------------------------------- mode set */

static void log_release_state(struct nv50_core *c, const char *when)
{
    os_info("native: %s: 0x610200 %08x 0x6194e8 %08x INTR_1 %08x 0x610010 %08x 0x61002c %08x SOR %08x %08x head0 %08x",
            when, nv_rd32(c, 0x610200), nv_rd32(c, NV50_DISP_VBIOS_HANDOVER), nv_rd32(c, NV_PDISPLAY_INTR_1),
            nv_rd32(c, 0x610010), nv_rd32(c, 0x61002c), nv_rd32(c, 0x610b70), nv_rd32(c, 0x610b74),
            nv_rd32(c, NV_PDISPLAY_HEAD_TOTAL(0) + 4));
}

int nv50_native_mode_set(struct nv50_core *c, const struct nv50_mode_set_in *in, struct nv50_mode_set_out *out)
{
    struct nv50_native *n = c->native;
    struct nv50_mode_list_out *tab;
    struct nv50_mode m;
    struct nv50_disp_fb fb;
    u64 size;
    int r;

    os_memset(out, 0, sizeof *out);
    if (!nv50_native_avail(c)) {
        os_err("native: mode set while the native path is %s", n ? state_name(n->state) : "not probed");
        return NV50_ERR_UNSUPP;
    }
    if (in->id >= NV50_NATIVE_MODES || in->scale > NV50_SCALE_ASPECT || in->flags) {
        os_err("native: mode set: bad request (id %u, scale %u, flags %x)", in->id, in->scale, in->flags);
        return NV50_ERR_INVAL;
    }
    tab = (struct nv50_mode_list_out *)os_malloc(sizeof *tab);
    if (!tab) return NV50_ERR_NOMEM;
    nv50_native_mode_table(tab);
    m = tab->modes[in->id];
    os_free(tab);

    os_memset(&fb, 0, sizeof fb);
    fb.vram_offset = NV50_NATIVE_FB_OFFSET;     /* above the VBIOS's head, inside the scanout window (disp.h) */
    fb.width = m.width;
    fb.height = m.height;
    fb.pitch = m.pitch;
    fb.bpp = m.bpp;
    size = (u64)fb.pitch * fb.height;
    if (!c->bar1_ident || fb.vram_offset + size > c->bar1_ident) {
        os_err("native: %ux%ux%u (pitch %u, %llu KiB at VRAM %llx) does not fit the scanout window (%llu KiB)", m.width,
               m.height, m.bpp, m.pitch, (unsigned long long)(size >> 10), (unsigned long long)fb.vram_offset,
               (unsigned long long)(c->bar1_ident >> 10));
        return NV50_ERR_NOMEM;
    }
    os_info("native: mode set %u: %ux%ux%u pitch %u at VRAM %llx, scale %u, onto dcb %u %ux%u (%s); engine %s, state %s",
            in->id, m.width, m.height, m.bpp, m.pitch, (unsigned long long)fb.vram_offset, in->scale, n->outp,
            n->timing.hdisplay, n->timing.vdisplay, n->sink, c->disp ? (c->disp->released ? "released" : "up") : "down",
            state_name(n->state));

    /* Released (any policy; LEAVE keeps the channel running) or, unexpected,
     * the VBIOS took the core channel for its own INT 10h mode set
     * (0x6194e8 bit 1, INTR_1 bit 8) while we thought it ours: our engine
     * state is stale. Finish it quietly (nv50_disp_fini leaves a
     * VBIOS-held channel alone, runs no stage of a released engine) and
     * come up again, with the handshake when the VBIOS asks for it
     * (STATUS.md 2026-11-08). */
    if (c->disp && (c->disp->released || (nv_rd32(c, NV50_DISP_VBIOS_HANDOVER) & 0x00000002) ||
                    (c->disp->intr1_unknown & 0x00000100))) {
        os_info("native: re-take after a release (0x6194e8 %08x, INTR_1 %08x, 0x610200 %08x): engine re-init",
                nv_rd32(c, NV50_DISP_VBIOS_HANDOVER), nv_rd32(c, NV_PDISPLAY_INTR_1), nv_rd32(c, 0x610200));
        lut_free(c, n);
        nv50_disp_fini(c);
    }
    if (!c->disp) {
        r = nv50_disp_init(c, n->bios_ok ? &n->bios : NULL);
        n->inits++;
        if (r != NV50_OK) {
            os_err("native: display engine init FAILED (%d): the native path is off, the VBE path may follow", r);
            log_release_state(c, "after the failed init");
            n->state = NV50_DISPS_FAILED;
            return r;
        }
        os_info("native: display engine up (init %u): VBIOS handover %s, 0x610010 was %08x, caps %08x %08x", n->inits,
                c->disp->vbios_handover ? "done" : "not needed", c->disp->vbios_610010, c->disp->caps[0], c->disp->caps[1]);
    }
    if (m.bpp == 8) {
        if ((r = lut_ensure(c, n)) != NV50_OK) return r;
        fb.lut_offset = n->lut->vram_offset + n->lut_half * NATIVE_LUT_HALF;
    }

    /* the cursor shape set before (across a mode change or a release) is
     * shown again by this set: the head's cursor methods go with the mode */
    if (n->hwcur.enable && (!n->curs_bo || !c->disp->curs.init)) {
        os_info("native: the cursor shape is dropped (%s)", n->curs_bo ? "no cursor channel" : "no image memory");
        os_memset(&n->hwcur, 0, sizeof n->hwcur);
        n->shape.mode = NV50_CURSOR_SOFT;
        n->shape.reason = NV50_CURSOR_WHY_NOCHAN;
    }
    r = nv50_disp_set_mode(c, n->head, 1u << n->outp, &n->timing, &fb, in->scale, n->hwcur.enable ? &n->hwcur : NULL);
    if (r != NV50_OK) {
        /* The engine is ours but shows nothing we can trust. Give it back
         * (nv50_native_release FULL) so the display driver's VBE fallback
         * runs against the state the VBIOS expects; and refuse from now on. */
        os_err("native: mode set %u FAILED (%d): releasing the engine for the VBE fallback", in->id, r);
        os_memset(&n->hwcur, 0, sizeof n->hwcur);
        nv50_native_release(c, NV50_RELEASE_OTHER, NV50_PARK_FULL);
        n->state = NV50_DISPS_FAILED;
        return r;
    }
    n->cur = m;
    n->scale = in->scale;
    n->fb = fb;
    n->scan_base = (u32)fb.vram_offset;
    nv50_disp_view_calc(fb.width, fb.height, n->timing.hdisplay, n->timing.vdisplay, in->scale, &n->view);
    c->fb_offset = (u32)fb.vram_offset;         /* GET_INFO: every client reads the base from here */
    c->fb_pitch = fb.pitch;
    c->fb_width = fb.width;
    c->fb_height = fb.height;
    c->fb_bpp = fb.bpp;
    n->state = NV50_DISPS_UP;
    n->sets++;
    if (n->hwcur.enable && n->curs_pos_known)
        nv50_curs_point(c, n->curs_x - (s32)n->curs_hot_x, n->curs_y - (s32)n->curs_hot_y);

    out->fb_offset = (u32)fb.vram_offset;
    out->fb_pitch = fb.pitch;
    out->width = m.width;
    out->height = m.height;
    out->bpp = m.bpp;
    out->flags = m.flags;
    out->out_width = n->timing.hdisplay;
    out->out_height = n->timing.vdisplay;
    out->view_width = n->view.ow;
    out->view_height = n->view.oh;
    os_info("native: mode %ux%ux%u up (set %u): framebuffer at VRAM %x pitch %u, picture %ux%u on %ux%u, %u supervisor stage(s) so far, %u forced ack(s), %u error(s)",
            m.width, m.height, m.bpp, n->sets, c->fb_offset, fb.pitch, n->view.ow, n->view.oh, n->timing.hdisplay,
            n->timing.vdisplay, c->disp->super_run, c->disp->super_forced, c->disp->errors);
    return NV50_OK;
}

int nv50_native_release(struct nv50_core *c, u32 reason, u32 policy)
{
    struct nv50_native *n = c->native;
    nv_bool handover = NV_FALSE;
    u32 v610010 = 1;

    if (policy == NV50_PARK_DEFAULT) policy = NV50_PARK_LEAVE;
    if (policy > NV50_PARK_FINI) return NV50_ERR_INVAL;
    os_info("native: release (reason %u, policy %s): state %s, engine %s, mode %s", reason,
            policy == NV50_PARK_FULL ? "full" : policy == NV50_PARK_LEAVE ? "leave" : "fini",
            n ? state_name(n->state) : "not probed", c->disp ? (c->disp->released ? "released" : "up") : "down",
            n && n->cur.id != ~0u ? "up" : "none");
    /* the VBIOS's VBE modes scan out from VRAM 0: GET_INFO's base follows
     * the display driver's fallback; the next native set moves it again */
    c->fb_offset = 0;
    if (!c->disp) {
        if (n && n->state == NV50_DISPS_UP) n->state = NV50_DISPS_RELEASED;
        return NV50_OK;
    }
    log_release_state(c, "before the release");
    handover = c->disp->vbios_handover;
    v610010 = c->disp->vbios_610010;
    if (n) curs_park(c, n);             /* M8: the cursor off, its channel down (the shape stays for the re-take) */
    /* every policy: interrupts off, nothing pending, the engine marked
     * released (the ISR acks nothing, the supervisor runs nothing from
     * here on: the VBIOS's INT 10h takes the channel itself and polls
     * INTR_1 bit 8 for its own handover, STATUS.md 2026-11-08) */
    nv50_disp_release(c);
    if (policy != NV50_PARK_LEAVE) {
        if (n) lut_free(c, n);
        nv50_disp_fini(c);              /* the channel deactivated: the picture goes (STATUS.md 2026-11-08) */
    }
    if (policy == NV50_PARK_FULL) {
        /* Ours, the inverse of nouveau's steal (nv50_disp_init): the VBIOS
         * had 0x6194e8 bit 0 set and 0x610010 = 1 before we came; its
         * INT 10h gets them back. Whether that is what it needs to light
         * the display again is the DOS-box test (modeset-plan.md M7). */
        os_lock();
        nv_wr32(c, 0x610010, v610010);
        nv_mask(c, NV50_DISP_VBIOS_HANDOVER, 0x00000001, 0x00000001);
        os_unlock();
        os_info("native: EVO handed back to the VBIOS: 0x6194e8 bit 0 set, 0x610010 = %08x (handover at init: %s)", v610010,
                handover ? "yes" : "no");
    }
    log_release_state(c, "after the release");
    if (n) {
        n->state = NV50_DISPS_RELEASED;
        n->cur.id = ~0u;
        n->releases++;
    }
    return NV50_OK;
}

/* ---------------------------------------------------------------- scanout */

int nv50_native_scanout_base(struct nv50_core *c, u32 vram_offset)
{
    struct nv50_native *n = c->native;
    int r;
    if (!nv50_native_up(c)) return NV50_ERR_HW;
    /* inside the window and never below the framebuffer's base (the
     * VBIOS's VRAM, rule 6): a flip chain's buffers are fb_offset + k * frame */
    if ((vram_offset & 0xff) || vram_offset < c->fb_offset || vram_offset >= c->bar1_ident) return NV50_ERR_INVAL;
    r = nv50_disp_set_offset(c, n->head, vram_offset);
    if (r == NV50_OK) n->scan_base = vram_offset;
    else os_err("native: scanout base %x: push failed (%d)", vram_offset, r);
    return r;
}

int nv50_native_scanout_status(struct nv50_core *c, struct nv50_scanout_status_out *out)
{
    struct nv50_native *n = c->native;
    u32 h, active;
    if (!nv50_native_up(c)) return NV50_ERR_HW;
    h = n->head;
    os_memset(out, 0, sizeof *out);
    out->head = h;
    /* the armed copies (+4) of the head state the mode set checked */
    out->line = nv_rd32(c, NV_PDISPLAY_HEAD_RG_VLINE(h)) & 0xffff;
    out->total = nv_rd32(c, NV_PDISPLAY_HEAD_TOTAL(h) + 4) >> 16;
    out->active_first = nv_rd32(c, NV_PDISPLAY_HEAD_VBLANK_END(h) + 4) >> 16;
    out->active_end = nv_rd32(c, NV_PDISPLAY_HEAD_VBLANK_START(h) + 4) >> 16;
    out->sync_end = nv_rd32(c, NV_PDISPLAY_HEAD_SYNC_END(h) + 4) >> 16;
    out->base = n->scan_base;
    /* An UPDATE is armed at the vertical blank: the display takes a new
     * offset when the raster reaches the blank, the conservative reading
     * of nouveau's vblank-synchronous flips (the VBE CRTC start was taken
     * active_first lines earlier, STATUS.md 2026-11-02). To measure on the
     * card; later is safe for the HAL's bookkeeping (a frame of waiting at
     * worst), earlier is not. */
    out->take_line = out->active_end;
    {
        u32 khz = nv_rd32(c, NV_PDISPLAY_HEAD_CLOCK(h) + 4) & 0x3fffff;
        u32 px = (nv_rd32(c, NV_PDISPLAY_HEAD_TOTAL(h) + 4) & 0xffff) * out->total;
        out->frame_us = khz ? px / khz * 1000 + px % khz * 1000 / khz : 0;
    }
    active = out->active_end > out->active_first ? out->active_end - out->active_first : 0;
    out->pic_lines = n->view.oh ? n->view.oh : active;
    if (out->pic_lines > active) out->pic_lines = active;
    out->pic_first = out->active_first + (active - out->pic_lines) / 2;    /* the hardware centres the out viewport */
    out->src_lines = n->fb.height;
    return NV50_OK;
}

int nv50_native_palette_set(struct nv50_core *c, u32 first, u32 count, const u32 *rgb)
{
    struct nv50_native *n = c->native;
    u32 i, half;
    int r;
    if (!nv50_native_up(c)) return NV50_ERR_HW;
    if (first > 256 || count > 256 - first) return NV50_ERR_INVAL;
    for (i = 0; i < count; i++) n->palette[first + i] = rgb[i] & 0xffffff;
    if (n->cur.bpp != 8 || !n->lut) return NV50_OK;        /* kept for the next 8 bpp mode */
    half = n->lut_half ^ 1u;
    nv50_disp_lut_write(lut_table(n, half), 0, 256, n->palette);
    os_wmb();
    r = nv50_disp_set_lut(c, n->head, n->lut->vram_offset + half * NATIVE_LUT_HALF);
    if (r != NV50_OK) {
        os_err("native: palette: LUT switch push failed (%d)", r);
        return r;
    }
    n->lut_half = half;
    n->fb.lut_offset = n->lut->vram_offset + half * NATIVE_LUT_HALF;
    return NV50_OK;
}

/* ---------------------------------------------------------------- info, fini */

void nv50_native_get_info(const struct nv50_core *c, struct nv50_info *out)
{
    const struct nv50_native *n = c->native;
    out->disp_outp = ~0u;
    if (!n) return;
    out->disp_state = n->state;
    if (nv50_native_avail(c)) {
        out->core_flags |= NV50_COREF_NATIVE_DISP;
        out->disp_outp = n->outp;
        out->disp_out_width = n->timing.hdisplay;
        out->disp_out_height = n->timing.vdisplay;
    }
}

void nv50_native_fini(struct nv50_core *c)
{
    struct nv50_native *n = c->native;
    if (!n) return;
    if (c->disp) os_warn("native: fini with the engine still up (the core's fini comes first)");
    n->lut = NULL;                      /* a kernel BO: nv50_core_fini freed it */
    n->curs_bo = NULL;                  /* the same */
    if (n->rom) os_free(n->rom);
    os_free(n);
    c->native = NULL;
}
