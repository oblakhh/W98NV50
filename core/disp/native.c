/* SPDX-License-Identifier: MIT */
/*
 * native.c - the native display path behind the api.h display calls
 * (modesetting M7, docs/history/plans/modeset-plan.md) under the display
 * policy (docs/display-policy.md, API 10): what nv50tool native-set does on
 * Linux, as nv50core.vxd does it for nv50.drv.
 *
 *  - The probe (nv50_native_probe, from the first MODE_LIST or DISP_PORTS):
 *    the ROM from PROM; the DCB's entries grouped by connector into port 1
 *    (connector 0), 2 (connector 1) and 3 (connector 2), each with an
 *    ANALOG (DAC) or a TMDS entry or both, sharing the connector's DDC
 *    lines (a port the board does not have has none); each port's EDID (one
 *    read per port) and nouveau's load detect on its DAC when no head
 *    drives it. A port's screen is DIGITAL or ANALOG by the EDID's input
 *    byte, ANALOG without an EDID when the load detect saw a termination,
 *    else none. Only reads, the I2C bit-bang and the ~10 ms load test on an
 *    idle DAC: the VBIOS's picture is not touched. The result is kept, a
 *    failure too: then NV50_COREF_NATIVE_DISP stays clear and the display
 *    driver keeps its VBE path. The limits are applied at every MODE_LIST
 *    and MODE_SET.
 *  - The rescan (nv50_native_rescan, DISP_RESCAN: the GeForce tab when it
 *    is shown, nv50.drv on the settings escape): the same look at every
 *    port but the primary's, while the path is available or up; a screen
 *    found with an EDID goes when its DDC lines answer nothing in two
 *    rescans in a row (edid_lost: a DAC a head drives has no load test),
 *    one without an EDID stays while a head drives its DAC. Hot-plug
 *    interrupts are not used (nouveau takes them from the GPIO lines'
 *    interrupt, 0xe050/0xe054, and then probes DDC as this does). The
 *    primary's port is never looked at again and head 0 stays on it while
 *    the requests name the same `primary` (session_primary): a screen
 *    plugged in later can become the second screen at once and the primary
 *    from the next start (or when the tab names another primary). A rescan
 *    touches no head; the next mode set applies what it found.
 *  - The primary (nv50_native_primary): the only screen, or with more the
 *    port mode_set_in.primary names when it has one, else the lowest port
 *    with one; none found: the port the VBIOS drives at the probe "blind"
 *    (takeover_port: the socket the start-up screens showed on), else port
 *    1, all its signals at the no-EDID cap. Head 0 drives it: a digital screen at
 *    its EDID preferred timing (single-link TMDS; the largest listed DTD
 *    that fits one link otherwise) with the desktop scaled in by the port's
 *    scaling, an analog one (and the blind port) at the desktop mode's own
 *    DMT/GTF timing at the refresh asked, inside the EDID's range limits
 *    or listed modes (nv50_edid_check) and the DAC's 400 MHz. A mode the
 *    primary cannot take at any rate is refused with NV50_ERR_RANGE before
 *    anything is touched; MODE_LIST says so per mode (NV50_MODEF_FITS) with
 *    the rates (refresh_mask) for Display Properties.
 *  - The mode table is fixed (the desktop sizes the 2D and D3D code run
 *    today at 8/16/32 bpp). The framebuffer starts at VRAM
 *    NV50_NATIVE_FB_OFFSET (1 MiB, above the VBIOS's head: rule 6, disp.h)
 *    inside the scanout window (BAR1 offset 0 / GET_INFO fb_gpu) with a
 *    256-byte-multiple pitch; nv50.drv and nv50hal.dll take the base from
 *    GET_INFO fb_offset / mode_set_out.fb_offset (0 again on the VBE path).
 *  - MODE_SET initialises the engine on first use (nv50_disp_init: the
 *    VBIOS handover) and after a release. The VBIOS has initialised the
 *    display long before (POST, its VBE mode): the core never POSTs (a
 *    native set after a bare POST completes but the sink stays dark,
 *    docs/history/hardware-2026-12-13.md 2026-11-08).
 *  - MODE_RELEASE parks the engine for the VBIOS (a DOS box, Disable):
 *    with every policy its interrupts go off and it is marked released
 *    (nv50_disp_release: the ISR acks nothing, no stage runs), then the
 *    policy decides about the channel and the handover registers
 *    (api.h). The next MODE_SET finishes the stale state and re-inits.
 *  - The secondary (mode_set_in.secondary on, a second screen: the lowest
 *    other port with one, nv50_native_second; a third stays dark): head 1
 *    shows the same framebuffer on it with its own timing, scaler and OR
 *    (a digital screen its preferred timing with its port's
 *    scaling, an analog one the desktop mode at the highest rate inside its
 *    limits), set with head 0 in one UPDATE (nv50_disp_set_heads); off when
 *    nothing fits (NV50_SEC_NOFIT) or the setting is off, head 1 then
 *    cleared with its ORs detached. A combined set that fails for another
 *    reason than a timeout is tried again with the primary alone.
 *  - A set that fails goes through the recovery ladder
 *    (docs/history/plans/display-recovery-plan.md section 8: rung 1 re-init,
 *    rung 2 drain, each once, every rung with its own time budget) and gives
 *    up by what it reached: A never taken, B alive (re-initialised without a
 *    mode, released LEAVE: never deactivated on the way to the VBIOS), C
 *    busy for good (nothing more written). The path is FAILED then; after
 *    give-up B a later MODE_SET runs the ladder again, twice a session
 *    (nv50_native_settable, core/disp/design.md 16).
 *  - SCANOUT_BASE is HEAD_SET_OFFSET on every head up + one UPDATE,
 *    SCANOUT_STATUS reads head 0's raster (the primary's timing: vsync,
 *    GetScanLine and the frame limit follow the primary) and names the
 *    desktop's rows in it, PALETTE_SET writes the other half of a
 *    double-buffered LUT and points the heads at it (nouveau's olut).
 *  - CURSOR_SET (M8, curs.c) converts USER's shape into the other half of
 *    a double-buffered cursor image BO and pushes the cursor methods of
 *    every head up with an UPDATE; the shape is kept and pushed again by
 *    every mode set (after a release too). CURSOR_MOVE writes each head's
 *    cursor PIO channel (nv50.drv writes the pages GET_INFO maps). Before
 *    the engine is released head 1 is turned off (the VBIOS finds its own
 *    boot state: one head) and the cursors with their channels.
 *
 * Portable (GCC and Open Watcom). Everything that touches the engine runs
 * outside os_lock (the waits poll with interrupts on).
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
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

struct nv50_native_hooks nv50_native_hooks;
#define NATIVE_EDID_TRIES   3

/* a rescan looks at the ports every few seconds while the tab is shown:
 * the probe's lines only when something changed (the rescan's own line) */
static nv_bool probe_quiet;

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

static struct nv50_native *native_get(struct nv50_core *c)
{
    struct nv50_native *n = c->native;
    u32 i;
    if (n) return n;
    n = (struct nv50_native *)os_malloc(sizeof *n);
    if (!n) return NULL;
    os_memset(n, 0, sizeof *n);
    for (i = 0; i < NV50_NATIVE_PORTS; i++) {
        n->port[i].id = i + 1;
        n->port[i].dac_outp = n->port[i].tmds_outp = n->port[i].i2c = ~0u;
        n->port[i].load = NV50_DACLOAD_NOTRUN;
        nv50_edid_caps_none(&n->port[i].caps);
        os_memcpy(n->port[i].name, "nothing", 8);
    }
    for (i = 0; i < 768; i++) n->gamma[i] = (u16)((i & 255u) * 257u);
    n->cur.id = ~0u;
    n->state = NV50_DISPS_OFF;
    n->sec_why = NV50_SEC_NOTSET;
    n->pol_primary = 1;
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

static const char *screen_name(u32 s)
{
    return s == NV50_SCREEN_DIGITAL ? "digital" : s == NV50_SCREEN_ANALOG ? "analog" : "none";
}

static const char *sec_name(u32 w)
{
    switch (w) {
    case NV50_SEC_UP: return "up";
    case NV50_SEC_OFF: return "off (setting)";
    case NV50_SEC_NOSCREEN: return "off (no second screen)";
    case NV50_SEC_NOFIT: return "off (nothing inside its limits fits)";
    case NV50_SEC_FAILED: return "FAILED";
    default: return "no mode set yet";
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

/* ---------------------------------------------------------------- the policy (pure) */

u32 nv50_native_primary(const struct nv50_port *ports, u32 pref)
{
    u32 i;
    if (pref >= 1 && pref <= NV50_NATIVE_PORTS && ports[pref - 1].screen != NV50_SCREEN_NONE) return pref - 1;
    for (i = 0; i < NV50_NATIVE_PORTS; i++) if (ports[i].screen != NV50_SCREEN_NONE) return i;
    return 0;
}

u32 nv50_native_second(const struct nv50_port *ports, u32 prim)
{
    u32 i;
    for (i = 0; i < NV50_NATIVE_PORTS; i++) if (i != prim && ports[i].screen != NV50_SCREEN_NONE) return i;
    return NV50_NATIVE_NOPORT;
}

/* a digital screen's timing: the preferred DTD when one TMDS link sends
 * it, else the largest listed DTD that fits one link */
static int digital_timing(const struct nv50_port *p, struct nv50_disp_timing *t, u32 *why)
{
    u32 i, best = ~0u;
    if (p->caps.preferred_valid && p->caps.dtd[0].clock <= NV50_NATIVE_TMDS_MAX) best = 0;
    for (i = p->caps.preferred_valid ? 1u : 0u; best != 0 && i < p->caps.ndtd; i++) {
        const struct nv50_disp_timing *d = &p->caps.dtd[i];
        if (d->clock > NV50_NATIVE_TMDS_MAX) continue;
        if (best == ~0u || (u32)d->hdisplay * d->vdisplay > (u32)p->caps.dtd[best].hdisplay * p->caps.dtd[best].vdisplay)
            best = i;
    }
    if (best == ~0u) {
        *why = p->caps.ndtd ? NV50_NATIVE_WHY_CARD : NV50_NATIVE_WHY_NOTIME;
        return -1;
    }
    *t = p->caps.dtd[best];
    *why = nv50_edid_check(&p->caps, t);
    return *why ? -1 : 0;
}

int nv50_native_port_timing(const struct nv50_port *p, nv_bool blind, u32 w, u32 h, u32 hz, struct nv50_disp_timing *t,
                            u32 *why)
{
    struct nv50_edid_caps none;
    const struct nv50_edid_caps *caps = &p->caps;
    int std;
    *why = 0;
    if (!blind && p->screen == NV50_SCREEN_DIGITAL && p->caps.valid) return digital_timing(p, t, why);
    /* analog, or the blind port (both signals: the no-EDID cap, which also
     * keeps the TMDS link far below its limit) */
    if (blind) {
        nv50_edid_caps_none(&none);
        caps = &none;
    }
    std = nv50_disp_timing_std(w, h, hz, t);
    if (std < 0) {
        *why = NV50_NATIVE_WHY_NOTIME;
        return -1;
    }
    *why = nv50_edid_check(caps, t);
    /* a GTF timing (no DMT entry for this size and rate) only for a screen
     * that declares GTF; the EV2436W does not (feature byte 0xea) */
    if (std == 1 && !*why && !(caps->valid && caps->gtf)) *why = NV50_EDID_WHY_NOGTF;
    if (t->clock > (blind ? NV50_NATIVE_TMDS_MAX : NV50_NATIVE_DAC_MAX)) *why |= NV50_NATIVE_WHY_CARD;
    return *why ? -1 : 0;
}

u32 nv50_native_port_rates(const struct nv50_port *p, nv_bool blind, u32 w, u32 h, u32 *def)
{
    struct nv50_disp_timing t;
    u32 i, why, mask = 0, best = 0;
    *def = 0;
    if (!blind && p->screen == NV50_SCREEN_DIGITAL && p->caps.valid) {
        if (digital_timing(p, &t, &why)) return 0;
        *def = nv50_timing_hz(&t);
        for (i = 0; i < NV50_REFRESH_N; i++) if (NV50_REFRESH_RATE(i) == *def) mask |= 1u << i;
        return mask;
    }
    for (i = 0; i < NV50_REFRESH_N; i++) {
        if (nv50_native_port_timing(p, blind, w, h, NV50_REFRESH_RATE(i), &t, &why)) continue;
        mask |= 1u << i;
        best = NV50_REFRESH_RATE(i);
    }
    if (mask & (1u << 1)) *def = 60;            /* NV50_REFRESH_RATE(1) */
    else *def = best;
    return mask;
}

/* The rate a screen gets when nobody chose one (the secondary, the
 * primary's "Optimal"; docs/display-policy.md, owner 2026-11-09): its
 * preferred timing's rate, which is also the rate at the preferred size,
 * or the highest rate inside its limits below that (an LCD on VGA wants
 * 60 at every size; a CRT whose preferred timing is 85 gets 85); the
 * lowest it takes when its preferred rate is under all of them; the
 * highest without a preferred timing (no EDID, or one without DTDs). */
static u32 optimal_hz(const struct nv50_port *p, nv_bool blind, u32 mask)
{
    u32 pref = 0, i, best = 0, lowest = 0;
    if (!blind && p->caps.valid && p->caps.preferred_valid) pref = nv50_timing_hz(&p->caps.dtd[0]);
    for (i = 0; i < NV50_REFRESH_N; i++) {
        u32 r = NV50_REFRESH_RATE(i);
        if (!(mask & (1u << i))) continue;
        if (!lowest) lowest = r;                /* the list is ascending */
        if (!pref || r <= pref) best = r;
    }
    return best ? best : lowest;
}

u32 nv50_native_pick_hz(const struct nv50_port *p, nv_bool blind, u32 w, u32 h, u32 req)
{
    u32 def, mask = nv50_native_port_rates(p, blind, w, h, &def), i, below = 0, above = 0;
    if (!mask && !def) return 0;
    if (!blind && p->screen == NV50_SCREEN_DIGITAL && p->caps.valid) return def;
    if (req == 0) return def;
    if (req == NV50_REFRESH_OPTIMAL) return optimal_hz(p, blind, mask);
    for (i = 0; i < NV50_REFRESH_N; i++) {
        u32 r = NV50_REFRESH_RATE(i);
        if (!(mask & (1u << i))) continue;
        if (r == req) return r;
        if (r < req) below = r;                 /* the list is ascending: the last one below */
        else if (!above) above = r;
    }
    return below ? below : above;
}

/* ---------------------------------------------------------------- probe */

static void port_name(struct nv50_port *p)
{
    const struct nv50_edid *e = &p->caps.id;
    u32 i = 0, k;
    if (!p->caps.valid) {
        os_memcpy(p->name, p->screen == NV50_SCREEN_NONE ? "nothing" : "no EDID", 8);
        return;
    }
    for (k = 0; e->mfg[k] && i < 3; k++) p->name[i++] = e->mfg[k];
    p->name[i++] = ' ';
    for (k = 0; e->name[k] && i < sizeof p->name - 1; k++) p->name[i++] = e->name[k];
    if (!e->name[0]) {                          /* no name descriptor: the product code */
        static const char hex[] = "0123456789ABCDEF";
        for (k = 0; k < 4 && i < sizeof p->name - 1; k++) p->name[i++] = hex[(e->product >> (12 - 4 * k)) & 15];
    }
    p->name[i] = 0;
}

/* The EDID on the port's DDC lines into p->caps. 0, -1 none. */
static int probe_edid(struct nv50_core *c, struct nv50_native *n, struct nv50_port *p)
{
    struct nv50_i2c_bus bus;
    u8 *buf;
    u32 len = 0;
    int r = -1;

    if (p->i2c == ~0u) return -1;
    os_memset(&bus, 0, sizeof bus);
    if (nv50_native_hooks.edid[p->id - 1]) {
        buf = (u8 *)os_malloc(NV50_EDID_MAX);
        if (!buf) return -1;
        len = nv50_native_hooks.edid_len[p->id - 1];
        if (len > NV50_EDID_MAX) len = NV50_EDID_MAX;
        os_memcpy(buf, nv50_native_hooks.edid[p->id - 1], len);
        if (!probe_quiet) os_warn("native: TEST HOOK: port %u's EDID is the test's", p->id);
        goto parse;
    }
    if (nv50_i2c_bus_open(c, &n->bios, (u8)p->i2c, &bus) != NV50_OK) {
        if (!probe_quiet) os_warn("native: port %u: I2C index %u is not a bit-banged port we know", p->id, p->i2c);
        return -1;
    }
    buf = (u8 *)os_malloc(NV50_EDID_MAX);
    if (!buf) return -1;
    nv50_i2c_bus_init(&bus);
    if (nv50_edid_read(&bus, buf, &len, NATIVE_EDID_TRIES)) len = 0;
parse:
    if (len && nv50_edid_caps_parse(buf, len, &p->caps) == 0) {
        const struct nv50_edid_caps *e = &p->caps;
        r = 0;
        if (probe_quiet) goto done;
        os_info("native: port %u (i2c %u, port %06x): EDID %s %04x \"%s\" 1.%u, %u block(s), %s input, %u DTD(s), %u listed mode(s)",
                p->id, p->i2c, bus.addr, e->id.mfg, e->id.product, e->id.name, e->id.revision, len / NV50_EDID_BLOCK,
                e->digital ? "digital" : "analog", e->ndtd, e->nmodes);
        if (e->preferred_valid)
            os_info("native: port %u: preferred %ux%u @ %u kHz (total %ux%u, %u Hz)", p->id, e->dtd[0].hdisplay, e->dtd[0].vdisplay,
                    e->dtd[0].clock, e->dtd[0].htotal, e->dtd[0].vtotal, nv50_timing_hz(&e->dtd[0]));
        if (e->range)
            os_info("native: port %u: range limits %u-%u Hz, %u-%u kHz, %u MHz", p->id, e->vmin, e->vmax, e->hmin, e->hmax,
                    e->max_clock / 1000);
        else
            os_info("native: port %u: no range limits: listed modes only", p->id);
    } else {
        nv50_edid_caps_none(&p->caps);
        if (!probe_quiet) os_info("native: port %u (i2c %u, port %06x): no EDID", p->id, p->i2c, bus.addr);
    }
done:
    os_free(buf);
    return r;
}

/* nouveau's DAC load detect for the port's ANALOG entry (its first OR), on
 * a DAC no head drives (the armed DAC_SET_CONTROL mirror 0x610b5c + id *
 * 8: the test drives the output). NV50_DACLOAD_*; a DAC a head drives
 * (the VBIOS lit an analog screen there) answers NOTRUN and sets *driven. */
static u32 probe_dac_load(struct nv50_core *c, struct nv50_native *n, struct nv50_port *p, nv_bool *driven)
{
    u32 dac, loadval = nv50_bios_dactestval(&n->bios), armed;
    int r;
    for (dac = 0; dac < NV50_DISP_DACS; dac++) if (p->dac_or & (1u << dac)) break;
    if (dac >= NV50_DISP_DACS) return NV50_DACLOAD_NOTRUN;
    armed = nv_rd32(c, 0x610b5c + dac * 8) & 3;
    if (armed) {
        if (!probe_quiet)
            os_info("native: port %u: DAC%u is driven by head mask %x now: load detect skipped, an analog screen assumed",
                    p->id, dac, armed);
        *driven = NV_TRUE;
        return NV50_DACLOAD_NOTRUN;
    }
    if (!loadval) loadval = NV50_DAC_LOADVAL_DEFAULT;
    if (nv50_native_hooks.load[p->id - 1]) {
        if (!probe_quiet)
            os_warn("native: TEST HOOK: port %u's load detect answers %x", p->id, nv50_native_hooks.load[p->id - 1]);
        return nv50_native_hooks.load[p->id - 1];
    }
    r = nv50_dac_sense(c, dac, loadval);
    if (!probe_quiet)
        os_info("native: port %u: DAC%u load detect (test value %u): %s", p->id, dac, loadval,
                r < 0 ? "no result" : r ? "monitor seen" : "no monitor");
    return r < 0 ? NV50_DACLOAD_NORESULT : (u32)r;
}

static nv_bool load_seen(u32 load)
{
    return load != NV50_DACLOAD_NOTRUN && load != NV50_DACLOAD_NORESULT && load != 0;
}

/* nouveau_connector_ddc_detect's question (nvkm_probe_i2c at 0x50): does
 * anything answer on the port's DDC lines? A test's EDID answers. */
static nv_bool ddc_answers(struct nv50_core *c, struct nv50_native *n, const struct nv50_port *p)
{
    struct nv50_i2c_bus bus;
    if (nv50_native_hooks.edid[p->id - 1] || nv50_native_hooks.ddc_ack[p->id - 1]) return NV_TRUE;
    if (p->i2c == ~0u || nv50_i2c_bus_open(c, &n->bios, (u8)p->i2c, &bus) != NV50_OK) return NV_FALSE;
    nv50_i2c_bus_init(&bus);
    return nv50_i2c_probe(&bus, 0x50);
}

/* Does the HDMI socket's hotplug pin say "plugged"? Only that socket's
 * tells: a DVI-I connector's follows an empty VGA adapter as well
 * (docs/hw/display.md "Outputs and connectors"). */
static nv_bool hpd_plugged(struct nv50_core *c, const struct nv50_native *n, const struct nv50_port *p)
{
    return p->hpd && nv50_gpio_get(c, &n->bios, (u8)p->hpd, 0xff) == 1 ? NV_TRUE : NV_FALSE;
}

/* A rescan of a port whose screen was found with an EDID, and the EDID
 * did not read this time (core/disp/design.md 14): the screen stays as it
 * was while the DDC lines answer (a read that failed) or the HDMI
 * socket's hotplug pin says it is plugged in, and after one
 * rescan in which they do not; the second such rescan in a row takes it
 * away, also from a DAC a head drives, which the load test cannot look at.
 * Its caps are already cleared (probe_edid). */
static void edid_lost(struct nv50_core *c, struct nv50_native *n, struct nv50_port *p, const struct nv50_port *was)
{
    nv_bool answers = ddc_answers(c, n, p) || hpd_plugged(c, n, p) ? NV_TRUE : NV_FALSE;
    u32 silent = answers ? 0u : was->ddc_silent + 1u, misses = was->edid_misses + 1u;
    if (silent < NV50_NATIVE_DDC_GONE) {
        *p = *was;
        p->ddc_silent = silent;
        p->edid_misses = misses;
        if (!answers)
            os_info("native: rescan: port %u: no answer on the DDC lines (%u of %u in a row): \"%s\" stays listed", p->id,
                    silent, NV50_NATIVE_DDC_GONE, p->name);
        else if (misses == 1)
            os_info("native: rescan: port %u: still plugged in, the EDID did not read: \"%s\" stays listed", p->id,
                    p->name);
        return;
    }
    os_info("native: rescan: port %u: no answer on the DDC lines in %u rescans in a row: \"%s\" is gone", p->id,
            NV50_NATIVE_DDC_GONE, was->name);
    p->screen = NV50_SCREEN_NONE;
    p->load = NV50_DACLOAD_NOTRUN;
    p->ddc_silent = 0;
    p->edid_misses = 0;
    p->pulled = NV_TRUE;
    port_name(p);
}

/* What is on one port: its EDID, else its DAC's load; the screen and its
 * name into *p. `was`: what a rescan found there before (NULL at the
 * probe), for the rule of edid_lost. */
static void port_detect(struct nv50_core *c, struct nv50_native *n, struct nv50_port *p, const struct nv50_port *was)
{
    nv_bool driven = NV_FALSE;
    p->load = NV50_DACLOAD_NOTRUN;
    probe_edid(c, n, p);
    if (was && was->caps.valid && was->screen != NV50_SCREEN_NONE && !p->caps.valid) {
        edid_lost(c, n, p, was);
        return;
    }
    p->ddc_silent = 0;
    p->edid_misses = 0;
    /* the load test drives the DAC for 10 ms: at boot on every idle DAC
     * (DISP_PORTS reports it), in a rescan only where no EDID answers */
    if (p->dac_outp != ~0u && !(probe_quiet && p->caps.valid)) p->load = probe_dac_load(c, n, p, &driven);
    /* a screen edid_lost took away while a head still drives the DAC is
     * not "a screen without EDID": the next mode set turns that head off */
    if (p->pulled && !p->caps.valid && driven) driven = NV_FALSE;
    else p->pulled = NV_FALSE;
    p->assumed = driven && !p->caps.valid ? NV_TRUE : NV_FALSE;
    if (p->caps.valid) p->screen = p->caps.digital ? NV50_SCREEN_DIGITAL : NV50_SCREEN_ANALOG;
    else if (load_seen(p->load) || driven) p->screen = NV50_SCREEN_ANALOG;
    else if (hpd_plugged(c, n, p)) p->screen = NV50_SCREEN_DIGITAL;     /* it does not say what it is: the no-EDID cap */
    else p->screen = NV50_SCREEN_NONE;
    /* the entry the signal needs */
    if (p->screen == NV50_SCREEN_DIGITAL && p->tmds_outp == ~0u) {
        if (!probe_quiet) os_warn("native: port %u: a digital screen but no TMDS entry: not usable", p->id);
        p->screen = NV50_SCREEN_NONE;
    }
    if (p->screen == NV50_SCREEN_ANALOG && p->dac_outp == ~0u) {
        if (!probe_quiet) os_warn("native: port %u: an analog screen but no DAC entry: not usable", p->id);
        p->screen = NV50_SCREEN_NONE;
    }
    port_name(p);
}

static nv_bool port_there(const struct nv50_port *p)
{
    return p->dac_outp != ~0u || p->tmds_outp != ~0u;
}

/* nouveau's connector types (dcb.h) as NV50_SOCKET_*: 0 for a kind the
 * driver does not name (TV, LVDS, DisplayPort) */
static u32 socket_of_type(u32 type)
{
    switch (type) {
    case NV50_DCB_CONNECTOR_VGA: return NV50_SOCKET_VGA;
    case NV50_DCB_CONNECTOR_DVI_I: case NV50_DCB_CONNECTOR_DVI_D: return NV50_SOCKET_DVI;
    case NV50_DCB_CONNECTOR_HDMI_0: case NV50_DCB_CONNECTOR_HDMI_1: case NV50_DCB_CONNECTOR_HDMI_C: return NV50_SOCKET_HDMI;
    default: return NV50_SOCKET_UNKNOWN;
    }
}

void nv50_native_sockets(const struct nv50_bios *b, struct nv50_port *ports)
{
    u32 table[NV50_SOCKET_HDMI + 1], used[NV50_SOCKET_HDMI + 1], i, kind;
    struct nv50_conn_entry e;
    u8 ver = 0, hdr = 0, cnt = 0, len = 0;

    os_memset(table, 0, sizeof table);
    os_memset(used, 0, sizeof used);
    for (i = 0; i < NV50_NATIVE_PORTS; i++) ports[i].socket = NV50_SOCKET_UNKNOWN;
    if (!nv50_conn_table(b, &ver, &hdr, &cnt, &len)) return;
    for (i = 0; i < cnt; i++)
        if (nv50_conn_parse(b, (u8)i, &ver, &len, &e)) table[socket_of_type(e.type)]++;
    for (i = NV50_SOCKET_DVI; i <= NV50_SOCKET_HDMI; i++) if (table[i] > 1) return;     /* two of a kind: not told apart */
    for (i = 0; i < NV50_NATIVE_PORTS; i++) {
        const struct nv50_port *p = &ports[i];
        if (!port_there(p)) continue;
        if (p->tmds_outp == ~0u) kind = NV50_SOCKET_VGA;
        else if (p->dac_outp != ~0u) kind = NV50_SOCKET_DVI;
        else kind = table[NV50_SOCKET_HDMI] ? NV50_SOCKET_HDMI : NV50_SOCKET_DVI;
        if (!table[kind]) continue;
        ports[i].socket = kind;
        used[kind]++;
    }
    for (i = 0; i < NV50_NATIVE_PORTS; i++) if (used[ports[i].socket] > 1) ports[i].socket = NV50_SOCKET_UNKNOWN;
}

/* The hotplug function of the port that is the HDMI socket: the connector
 * table's HDMI entry names it (one such entry, or no port is that socket) */
static void hdmi_hpd(const struct nv50_bios *b, struct nv50_port *ports)
{
    struct nv50_conn_entry e;
    u8 ver = 0, hdr = 0, cnt = 0, len = 0, f = NV50_DCB_GPIO_UNUSED;
    u32 i;
    if (!nv50_conn_table(b, &ver, &hdr, &cnt, &len)) return;
    for (i = 0; i < cnt; i++)
        if (nv50_conn_parse(b, (u8)i, &ver, &len, &e) && socket_of_type(e.type) == NV50_SOCKET_HDMI) f = nv50_conn_hpd_func(e.hpd);
    for (i = 0; i < NV50_NATIVE_PORTS; i++)
        ports[i].hpd = ports[i].socket == NV50_SOCKET_HDMI && f != NV50_DCB_GPIO_UNUSED ? f : 0u;
}

static const char *socket_name(u32 s)
{
    return s == NV50_SOCKET_DVI ? "DVI" : s == NV50_SOCKET_VGA ? "VGA" : s == NV50_SOCKET_HDMI ? "HDMI" : "not named";
}

/* The port the VBIOS drives now, before the engine is ours: an output
 * resource armed on a head (the *_SET_CONTROL mirror disp.c's ior_state
 * decodes, nv50_dac_state / nv50_sor_state) with the protocol and link of
 * one of the port's DCB entries, as disp.c's route_from_hw tells it at the
 * init. The lowest port when several are driven; else the first port the
 * board has. */
static u32 takeover_port(struct nv50_core *c, const struct nv50_native *n)
{
    u32 i, k, ctrl, proto, link;
    for (i = 0; i < NV50_NATIVE_PORTS; i++) {
        const struct nv50_port *p = &n->port[i];
        for (k = 0; k < NV50_DISP_DACS && p->dac_outp != ~0u; k++) {
            ctrl = nv_rd32(c, 0x610b5c + k * 8);
            if ((p->dac_or & (1u << k)) && (ctrl & 3u) && !(ctrl & 0xf00u)) return i;
        }
        for (k = 0; k < NV50_DISP_SORS && p->tmds_outp != ~0u; k++) {
            ctrl = nv_rd32(c, 0x610b74 + k * 8);
            proto = (ctrl & 0xf00u) >> 8;
            link = proto == 1 ? 1u : proto == 2 ? 2u : proto == 5 ? 3u : 0u;       /* TMDS A, B, dual */
            if ((p->tmds_or & (1u << k)) && (ctrl & 3u) && (link & p->tmds_link)) return i;
        }
    }
    for (i = 0; i < NV50_NATIVE_PORTS; i++) if (port_there(&n->port[i])) return i;
    return 0;
}

int nv50_native_probe(struct nv50_core *c)
{
    struct nv50_native *n = native_get(c);
    struct nv50_dcb_output o;
    u32 i, entries = 0;
    u8 ver = 0xff, len;
    int r;

    if (!n) return NV50_ERR_NOMEM;
    if (n->state == NV50_DISPS_FAILED) return NV50_ERR_HW;
    if (n->state != NV50_DISPS_OFF) return NV50_OK;
    if (!c->vram_ready || !c->instmem_ready) {
        os_err("native: probe before the core is up (vram %d, instmem %d)", c->vram_ready, c->instmem_ready);
        return NV50_ERR_HW;
    }

    os_info("native: probe: display state 0x610024 %08x 0x6194e8 %08x 0x610010 %08x 0x610200 %08x SOR %08x %08x %08x %08x DAC %08x %08x %08x "
            "head0 total %08x clock %08x", nv_rd32(c, NV_PDISPLAY_INTR_1), nv_rd32(c, NV50_DISP_VBIOS_HANDOVER),
            nv_rd32(c, 0x610010), nv_rd32(c, 0x610200), nv_rd32(c, 0x610b70), nv_rd32(c, 0x610b74), nv_rd32(c, 0x610b78),
            nv_rd32(c, 0x610b7c), nv_rd32(c, 0x610b5c), nv_rd32(c, 0x610b64), nv_rd32(c, 0x610b6c), nv_rd32(c, NV_PDISPLAY_HEAD_TOTAL(0) + 4),
            nv_rd32(c, NV_PDISPLAY_HEAD_CLOCK(0) + 4));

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

    /* the ports: DCB connectors 0 to 2, an ANALOG and a TMDS entry each */
    for (i = 0; i < NV50_DISP_OUTPS && nv50_dcb_outp_parse(&n->bios, (u8)i, &ver, &len, &o); i++) {
        struct nv50_port *p;
        if ((ver & 0xf0) != 0x40) {
            os_err("native: DCB %02x is not 4.x: the VBE path stays", ver);
            n->state = NV50_DISPS_FAILED;
            return NV50_ERR_UNSUPP;
        }
        if (o.type == NV50_DCB_OUTPUT_UNUSED) continue;
        if (o.type == NV50_DCB_OUTPUT_EOL) break;
        entries++;
        os_info("native: dcb %u: type %x or %x link %x heads %x connector %u i2c %u%s", i, o.type, o.or_, o.link, o.heads,
                o.connector, o.i2c_index, o.type == NV50_DCB_OUTPUT_TMDS ? " (TMDS)" : o.type == NV50_DCB_OUTPUT_ANALOG ? " (ANALOG)" : "");
        if (o.connector >= NV50_NATIVE_PORTS || (o.heads & 3u) != 3u) continue;    /* both heads: either may drive it */
        p = &n->port[o.connector];
        if (o.type == NV50_DCB_OUTPUT_ANALOG && p->dac_outp == ~0u) { p->dac_outp = i; p->dac_or = o.or_; }
        else if (o.type == NV50_DCB_OUTPUT_TMDS && p->tmds_outp == ~0u) {
            p->tmds_outp = i;
            p->tmds_or = o.or_;
            p->tmds_link = o.sorconf_link;
        }
        else continue;
        if (p->i2c == ~0u) p->i2c = o.i2c_index;
        else if (p->i2c != o.i2c_index)
            os_warn("native: port %u: dcb %u names I2C %u, the port's other entry %u: the first is read", p->id, i, o.i2c_index, p->i2c);
    }
    for (i = 0; i < NV50_NATIVE_PORTS; i++) if (port_there(&n->port[i])) break;
    if (i == NV50_NATIVE_PORTS) {
        os_err("native: no DAC or TMDS entry on connectors 0 to 2 for both heads in the DCB (%u entries): the VBE path stays", entries);
        n->state = NV50_DISPS_FAILED;
        return NV50_ERR_UNSUPP;
    }
    nv50_native_sockets(&n->bios, n->port);
    for (i = 0; i < NV50_NATIVE_PORTS; i++)
        if (n->port[i].socket != NV50_SOCKET_UNKNOWN)
            os_info("native: port %u is the %s socket", n->port[i].id, socket_name(n->port[i].socket));
    hdmi_hpd(&n->bios, n->port);
    n->blind_port = takeover_port(c, n);
    /* what is on each port */
    n->screens = 0;
    for (i = 0; i < NV50_NATIVE_PORTS; i++) {
        struct nv50_port *p = &n->port[i];
        if (!port_there(p)) continue;
        port_detect(c, n, p, NULL);
        if (p->screen != NV50_SCREEN_NONE) n->screens++;
        os_info("native: port %u (dcb DAC %d, TMDS %d): %s screen \"%s\"%s", p->id, (int)p->dac_outp, (int)p->tmds_outp,
                screen_name(p->screen), p->name, p->caps.valid ? "" : load_seen(p->load) ? " (load detect)" :
                p->screen == NV50_SCREEN_DIGITAL ? " (hotplug pin)" : "");
    }
    n->blind = n->screens == 0 ? NV_TRUE : NV_FALSE;
    if (n->blind)
        os_warn("native: no screen found on any port: port %u is driven blind (%s) at the no-EDID cap, "
                "640x480 at 60 Hz first", n->port[n->blind_port].id,
                n->port[n->blind_port].dac_outp == ~0u ? "digital" : n->port[n->blind_port].tmds_outp == ~0u ? "analog" : "both signals");
    n->state = NV50_DISPS_AVAIL;
    os_info("native: available: %u screen(s), %u desktop modes", n->screens, NV50_NATIVE_MODES);
    return NV50_OK;
}

/* Is port i the one driven blind? A port the probe found a screen on is
 * not, nor is the blind port once another port became the primary. */
static nv_bool port_blind(const struct nv50_native *n, u32 i)
{
    return n->blind && i == n->blind_port ? NV_TRUE : NV_FALSE;
}

/* The primary port's index for a request: the port head 0 drove at the
 * last set while the request names the same `primary` as that set did
 * (a rescan may have found other screens since: the desktop does not move
 * by itself, and a mode set after a DOS box never meets a primary that
 * cannot take the desktop mode); else the policy's choice among the
 * screens known now. Without a rescan both are the same. */
static u32 session_primary(const struct nv50_native *n, u32 pref)
{
    if (n->prim_held && (pref ? pref : 1u) == n->prim_pref) return n->prim_port;
    if (n->blind && !n->screens) return n->blind_port;
    return nv50_native_primary(n->port, pref);
}

/* the primary port for a policy (the blind port when nothing was found) */
static struct nv50_port *primary_port(struct nv50_native *n, u32 pref)
{
    return &n->port[session_primary(n, pref)];
}

/* ---------------------------------------------------------------- the rescan */

static nv_bool same_screen(const struct nv50_port *a, const struct nv50_port *b)
{
    u32 i;
    if (a->screen != b->screen || a->caps.valid != b->caps.valid) return NV_FALSE;
    if (!a->caps.valid) return NV_TRUE;
    if (a->caps.checksum != b->caps.checksum || a->caps.ndtd != b->caps.ndtd || a->caps.nmodes != b->caps.nmodes ||
        a->caps.preferred_valid != b->caps.preferred_valid)
        return NV_FALSE;
    for (i = 0; i < sizeof a->name; i++) if (a->name[i] != b->name[i]) return NV_FALSE;
    return NV_TRUE;
}

int nv50_native_rescan(struct nv50_core *c, struct nv50_disp_rescan_out *out)
{
    struct nv50_native *n = c->native;
    struct nv50_port *old;
    u32 i, changed = 0;

    os_memset(out, 0, sizeof *out);
    out->state = n ? n->state : NV50_DISPS_OFF;
    if (!n) return NV50_OK;
    out->stale = n->stale ? 1u : 0u;
    out->screens = n->screens;
    /* not before the probe, not after a failure, not while the VBIOS has
     * the display (a DOS box: its own DDC reads, its DACs) */
    if (!n->bios_ok || (n->state != NV50_DISPS_AVAIL && n->state != NV50_DISPS_UP)) return NV50_OK;
    old = (struct nv50_port *)os_malloc(sizeof *old);
    if (!old) return NV50_ERR_NOMEM;
    n->rescans++;
    for (i = 0; i < NV50_NATIVE_PORTS; i++) {
        struct nv50_port *p = &n->port[i];
        if (!port_there(p)) continue;
        if (n->prim_held ? i == n->prim_port : port_blind(n, i)) continue;     /* the primary's port */
        *old = *p;
        probe_quiet = NV_TRUE;
        port_detect(c, n, p, old);
        probe_quiet = NV_FALSE;
        if (same_screen(old, p)) continue;
        changed++;
        os_info("native: rescan: port %u: %s screen \"%s\" -> %s screen \"%s\"%s", p->id, screen_name(old->screen), old->name,
                screen_name(p->screen), p->name, p->caps.valid ? "" : load_seen(p->load) ? " (load detect)" :
                p->screen == NV50_SCREEN_DIGITAL ? " (hotplug pin)" : "");
        if (p->caps.valid && p->caps.preferred_valid)
            os_info("native: rescan: port %u: preferred %ux%u @ %u kHz (total %ux%u, %u Hz)", p->id, p->caps.dtd[0].hdisplay,
                    p->caps.dtd[0].vdisplay, p->caps.dtd[0].clock, p->caps.dtd[0].htotal, p->caps.dtd[0].vtotal,
                    nv50_timing_hz(&p->caps.dtd[0]));
    }
    os_free(old);
    if (changed) {
        n->screens = 0;
        for (i = 0; i < NV50_NATIVE_PORTS; i++) if (n->port[i].screen != NV50_SCREEN_NONE) n->screens++;
        n->rescan_changes++;
        if (n->state == NV50_DISPS_UP) n->stale = NV_TRUE;
        if (n->blind)
            os_info("native: rescan %u: port %u is still driven blind", n->rescans, n->port[n->blind_port].id);
        os_info("native: rescan %u: %u screen(s) now%s", n->rescans, n->screens,
                n->stale ? "; the mode up was set with the old ones (the next mode set applies the new)" : "");
    }
    out->changed = changed ? 1u : 0u;
    out->stale = n->stale ? 1u : 0u;
    out->screens = n->screens;
    return NV50_OK;
}

/* The VxD's EdidTest (a probe's test read, docs/testing.md 2.3): every
 * port's EDID read once more through the core's DDC code and logged with
 * the answer to the rescan's address probe, the primary's too (the rescan
 * skips it); nothing is kept */
void nv50_native_edid_test(struct nv50_core *c)
{
    struct nv50_native *n = c->native;
    struct nv50_port *t;
    u32 i;
    if (!n || !n->bios_ok) {
        os_warn("native: TEST HOOK: EdidTest: the ports are not probed: nothing read");
        return;
    }
    t = (struct nv50_port *)os_malloc(sizeof *t);
    if (!t) return;
    for (i = 0; i < NV50_NATIVE_PORTS; i++) {
        if (n->port[i].i2c == ~0u) continue;
        *t = n->port[i];
        os_warn("native: TEST HOOK: EdidTest: port %u's DDC lines read once more (state %s)", t->id, state_name(n->state));
        probe_edid(c, n, t);
        os_warn("native: TEST HOOK: EdidTest: port %u: address 0x50 %s (the rescan's DDC probe)", t->id,
                ddc_answers(c, n, t) ? "acknowledged" : "not acknowledged");
    }
    os_free(t);
}

int nv50_native_mode_list(struct nv50_core *c, const struct nv50_mode_list_in *in, struct nv50_mode_list_out *out)
{
    struct nv50_native *n;
    struct nv50_port *p;
    u32 i, fits = 0;
    nv_bool blind;
    int r;
    if ((r = nv50_native_probe(c)) != NV50_OK) {
        os_memset(out, 0, sizeof *out);
        return r;
    }
    n = c->native;
    p = primary_port(n, in ? in->primary : 1);
    blind = port_blind(n, p->id - 1);
    nv50_native_mode_table(out);
    for (i = 0; i < out->count; i++) {
        struct nv50_mode *m = &out->modes[i];
        u32 def;
        m->refresh_mask = nv50_native_port_rates(p, blind, m->width, m->height, &def);
        m->refresh = def;
        if (def) { m->flags |= NV50_MODEF_FITS; fits++; }
    }
    os_info("native: mode list for primary port %u (%s, \"%s\"%s): %u of %u modes fit", p->id, screen_name(p->screen), p->name,
            blind ? ", blind" : "", fits, out->count);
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

/* ---------------------------------------------------------------- the gamma ramp (api.h GAMMA_*) */

static u32 heads_up(const struct nv50_native *n);

nv_bool nv50_gamma_is_identity(const u16 *ramp)
{
    u32 i;
    for (i = 0; i < 768; i++) if ((u32)(ramp[i] >> 8) != (i & 255u)) return NV_FALSE;
    return NV_TRUE;
}

/* what the heads' LUT does in the mode up: the palette (8 bpp), the gamma
 * ramp (16/32 bpp, not the identity) or nothing */
static u32 lut_mode_now(const struct nv50_native *n)
{
    if (n->cur.bpp == 8) return NV50_DISP_LUT_LORES;
    return n->gamma_on ? NV50_DISP_LUT_HIRES : NV50_DISP_LUT_OFF;
}

/* table `half` for the mode up: 8 bpp the palette (through the ramp when
 * one is set: entry p = ramp[palette[p]], per colour), 16/32 the ramp */
static void lut_fill(struct nv50_native *n, u32 half)
{
    volatile u16 *t = lut_table(n, half);
    const u16 *g = n->gamma;
    u32 i;
    if (n->cur.bpp == 8 && !n->gamma_on) {
        nv50_disp_lut_write(t, 0, 256, n->palette);    /* the M7 format, bit for bit */
        return;
    }
    for (i = 0; i < 256; i++) {
        u32 v = n->palette[i];
        if (n->cur.bpp == 8) nv50_disp_lut_entry16(t, i, g[(v >> 16) & 255u], g[256 + ((v >> 8) & 255u)], g[512 + (v & 255u)]);
        else                 nv50_disp_lut_entry16(t, i, g[i], g[256 + i], g[512 + i]);
    }
    nv50_disp_lut_repeat_last(t);
}

/* the ramp back to the identity in the state only (a mode set's own
 * methods, or a release, follow) */
static void gamma_forget(struct nv50_native *n, const char *why)
{
    u32 i;
    if (n->gamma_on) {
        n->gamma_resets++;
        os_info("native: gamma: the ramp goes back to the identity (%s; %u reset(s))", why, n->gamma_resets);
    }
    for (i = 0; i < 768; i++) n->gamma[i] = (u16)((i & 255u) * 257u);
    n->gamma_on = NV_FALSE;
}

/* the table for the mode up into the half not on show, the heads pointed
 * at it with one UPDATE (taken at the next vertical blank) */
static int lut_show(struct nv50_core *c, struct nv50_native *n, const char *what)
{
    u32 half, mode = lut_mode_now(n), heads = heads_up(n);
    int r;
    if (mode == NV50_DISP_LUT_OFF) {
        if (n->fb.lut_mode == NV50_DISP_LUT_OFF) return NV50_OK;    /* off already */
        r = nv50_disp_set_lut(c, heads, 0, NV50_DISP_LUT_OFF);
        if (r == NV50_OK) n->fb.lut_mode = NV50_DISP_LUT_OFF;
        else os_err("native: %s: LUT-off push failed (%d)", what, r);
        return r;
    }
    if ((r = lut_ensure(c, n)) != NV50_OK) return r;
    half = n->lut_half ^ 1u;
    lut_fill(n, half);
    os_wmb();
    r = nv50_disp_set_lut(c, heads, n->lut->vram_offset + half * NATIVE_LUT_HALF, mode);
    if (r != NV50_OK) {
        os_err("native: %s: LUT switch push failed (%d)", what, r);
        return r;
    }
    n->lut_half = half;
    n->fb.lut_offset = n->lut->vram_offset + half * NATIVE_LUT_HALF;
    n->fb.lut_mode = mode == NV50_DISP_LUT_HIRES ? NV50_DISP_LUT_HIRES : NV50_DISP_LUT_OFF;
    return NV50_OK;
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

static void ident_free(struct nv50_core *c, struct nv50_native *n);

/* the heads showing the desktop (bit h) */
static u32 heads_up(const struct nv50_native *n)
{
    return (n->head[0].on ? 1u : 0u) | (n->head[1].on ? 2u : 0u);
}

/* the heads up that have a cursor channel (bit h) */
static u32 curs_heads(const struct nv50_core *c, const struct nv50_native *n)
{
    return heads_up(n) & (c->disp && c->disp->curs1.init ? 3u : 1u);
}

/* the last CURSOR_MOVE on every head up with a cursor channel; head 0's result */
static int curs_points(struct nv50_core *c, struct nv50_native *n)
{
    s32 x = n->curs_x - (s32)n->curs_hot_x, y = n->curs_y - (s32)n->curs_hot_y;
    int r = nv50_curs_point_head(c, 0, x, y);
    if (n->head[1].on && c->disp->curs1.init) nv50_curs_point_head(c, 1, x, y);
    return r;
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
        r = n->hwcur.enable ? nv50_disp_set_cursor_heads(c, curs_heads(c, n), &cur) : NV50_OK;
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
        r = nv50_disp_set_cursor_heads(c, curs_heads(c, n), &cur);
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
    if (cur.enable && n->curs_pos_known) curs_points(c, n);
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
    return curs_points(c, n);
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
    if (n->hwcur.enable && nv50_disp_set_cursor_heads(c, heads_up(n) ? heads_up(n) : 1u, &off) != NV50_OK)
        os_warn("native: release: the cursor-off push failed; the VBIOS inherits the cursor state");
    nv50_curs_chan_fini(c);
}

/* before the engine is released: head 1 off with its ORs (the VBIOS's own
 * mode sets drive head 0 only; it finds the state it booted with) */
static void head1_park(struct nv50_core *c, struct nv50_native *n)
{
    struct nv50_disp_head_cfg cfg[NV50_DISP_HEADS];
    int r;
    if (!c->disp || c->disp->released || !c->disp->init_done || !n->head[1].on || !n->head[0].on) return;
    os_memset(cfg, 0, sizeof cfg);
    cfg[0].state = NV50_HEADCFG_ON;             /* head 0 as it is: the same methods again */
    cfg[0].outps = n->head[0].outps;
    cfg[0].t = n->head[0].t;
    cfg[0].scale = n->head[0].scale;
    cfg[1].state = NV50_HEADCFG_OFF;
    r = nv50_disp_set_heads(c, cfg, &n->fb);
    os_info("native: release: head 1 (port %u) turned off first (%d)", n->port[n->head[1].port].id, r);
    n->head[1].on = NV_FALSE;
}

/* The VBIOS took the core channel for a mode set of its own: 0x6194e8
 * bit 1 while it holds it, INTR_1 bit 8 its request (seen by our ISR, or
 * still in the register). */
static nv_bool vbios_took_evo(struct nv50_core *c)
{
    if (!c->disp) return NV_FALSE;
    return (nv_rd32(c, NV50_DISP_VBIOS_HANDOVER) & 0x00000002) || (c->disp->intr1_unknown & 0x00000100) ||
           (nv_rd32(c, NV_PDISPLAY_INTR_1) & 0x00000100);
}

/* Before a full-screen DOS box, while the engine is still ours: from the
 * release (nv50_native_release, reason SWITCH), which the mini-VDD's
 * PRE_HIRES_TO_VGA asks for before the VBIOS's mode set (vxd/minivdd.c;
 * docs/history/plans/minivdd-plan.md 3.2). The VBIOS's mode set programs head
 * 0 and attaches the output it lit at POST to it; an output on head 1 it
 * leaves there (the test PC, 2026-11-18), and of the outputs it finds on
 * head 0 it kept a connected screen's there and detached one nothing is
 * connected to in the VM (docs/hw/display.md "Release and DOS boxes"). A
 * second screen left on head 1 would go on showing the desktop's surface.
 * So, with one up, by `second`:
 *   NV50_DOS2ND_SAME  its outputs onto head 0 beside the primary's, head 1
 *                     off, in one UPDATE: the VBIOS finds what it finds
 *                     with port 2 the primary, where both screens show the
 *                     DOS program. For the moment until the VBIOS's set
 *                     the second screen gets the primary's timing. Not
 *                     with a digital second screen and head 0 above a
 *                     single TMDS link's 165 MHz: head 1 off then.
 *   NV50_DOS2ND_DARK  head 1 off with its outputs (the second screen has
 *                     no signal in the DOS box); what the release does by
 *                     itself when it comes before the VBIOS.
 * Ours: nouveau drives one output resource per head; the method stream is
 * nv50_disp_set_heads' clone case. NV50_OK when nothing was to do or it
 * was done; the release follows in every case. */
int nv50_native_dos_prepare(struct nv50_core *c, u32 second)
{
    struct nv50_native *n = c->native;
    struct nv50_disp_head_cfg cfg[NV50_DISP_HEADS];
    nv_bool own;
    u32 i;
    int r;
    if (!n || n->state != NV50_DISPS_UP || !c->disp || c->disp->released || !c->disp->init_done) return NV50_OK;
    if (!n->head[0].on || !n->head[1].on) return NV50_OK;
    if (second > NV50_DOS2ND_SAME) return NV50_ERR_INVAL;
    if (vbios_took_evo(c)) {
        os_warn("native: dos box: the VBIOS has the engine already (0x6194e8 %08x): the second screen stays as it is",
                nv_rd32(c, NV50_DISP_VBIOS_HANDOVER));
        return NV50_ERR_BUSY;
    }
    if (second == NV50_DOS2ND_SAME && n->head[0].t.clock > 165000u) {
        for (i = 0; i < NV50_DISP_OUTPS; i++)
            if ((n->head[1].outps & (1u << i)) && c->disp->outp_valid[i] && c->disp->outp[i].type == NV50_DCB_OUTPUT_TMDS) {
                os_warn("native: dos box: head 0 runs %u kHz, above one TMDS link: the digital second screen (port %u) is "
                        "turned off instead of joining it", n->head[0].t.clock, n->port[n->head[1].port].id);
                second = NV50_DOS2ND_DARK;
                break;
            }
    }
    own = nv50_disp_attempt_begin(c, NV_FALSE, "dos box");
    r = NV50_ERR_INVAL;
    if (second == NV50_DOS2ND_SAME) {
        os_memset(cfg, 0, sizeof cfg);
        cfg[0].state = NV50_HEADCFG_ON;
        cfg[0].outps = n->head[0].outps | n->head[1].outps;
        cfg[0].t = n->head[0].t;
        cfg[0].scale = n->head[0].scale;
        cfg[1].state = NV50_HEADCFG_OFF;
        r = nv50_disp_set_heads(c, cfg, &n->fb);
        os_info("native: dos box: the second screen's outputs (port %u, dcb mask %02x) onto head 0 beside port %u's (%02x), "
                "head 1 off (%d)", n->port[n->head[1].port].id, n->head[1].outps, n->port[n->head[0].port].id,
                n->head[0].outps, r);
        if (r == NV50_OK) {
            n->head[0].outps = cfg[0].outps;
            n->head[1].on = NV_FALSE;
        } else if (r != NV50_ERR_TIMEOUT && !vbios_took_evo(c)) {
            os_err("native: dos box: that set FAILED (%d): head 1 off instead", r);
        }
    }
    /* dark, or the fold refused before it pushed: head 1 off (a set that
     * timed out is not followed by another) */
    if (n->head[1].on && r != NV50_ERR_TIMEOUT && !vbios_took_evo(c)) {
        head1_park(c, n);
        r = NV50_OK;
    }
    if (own) nv50_disp_attempt_end(c);
    return r;
}

/* ---------------------------------------------------------------- mode set */

static void log_release_state(struct nv50_core *c, const char *when)
{
    os_info("native: %s: 0x610200 %08x 0x6194e8 %08x INTR_1 %08x 0x610010 %08x 0x61002c %08x SOR %08x %08x head0 %08x",
            when, nv_rd32(c, 0x610200), nv_rd32(c, NV50_DISP_VBIOS_HANDOVER), nv_rd32(c, NV_PDISPLAY_INTR_1),
            nv_rd32(c, 0x610010), nv_rd32(c, 0x61002c), nv_rd32(c, 0x610b70), nv_rd32(c, 0x610b74),
            nv_rd32(c, NV_PDISPLAY_HEAD_TOTAL(0) + 4));
}

/* ---- the recovery ladder of nv50_native_mode_set (docs/history/plans/display-recovery-plan.md
 * section 8): every attempt gets its own time budget (disp.h G3); what
 * failed and the registers decide the next rung, each logged as an error
 * with what it saw. Rung 3 (the PDISPLAY reset, nv50_disp_reset) is not on
 * the ladder until it is measured (the plan's M1, M2). */
#define RUNG_SET        0u      /* rung 0: re-take after a release, init if needed, set */
#define RUNG_REINIT     1u      /* rung 1: the channel idle: fini, init, set; once */
#define RUNG_DRAIN      2u      /* rung 2: the channel busy: drain with the stages, one forced ack (E4); once */
#define RUNG_SAFE       4u      /* the safe set before give-up B: fini, init without cursor channels, head 0 alone; once
                                 * (not "rung 3": that names the PDISPLAY reset, core/disp/design.md 16) */
#define GIVE_UP_A       10u     /* the handover never answered (E8): the VBIOS's state untouched */
#define GIVE_UP_B       11u     /* alive, the sets fail: init without a set, released LEAVE (DispFallback) */
#define GIVE_UP_C       12u     /* busy for good (E5): nothing more written but the enables */
#define GIVE_UP_C_INIT  13u     /* give-up B's re-init failed: as C, nothing more written (the engine need not be busy) */
#define STEP_NONE       0u      /* not the engine (no memory for the LUT): no ladder */
#define STEP_INIT       1u
#define STEP_ENTRY      2u      /* the channel found stalled, errored, or busy after a busy release */
#define STEP_SET        3u

static const char *rung_name(u32 rung)
{
    switch (rung) {
    case RUNG_SET: return "rung 0 (set)";
    case RUNG_REINIT: return "rung 1 (re-init)";
    case RUNG_DRAIN: return "rung 2 (drain)";
    case RUNG_SAFE: return "the safe set";
    case GIVE_UP_A: return "give-up A (never taken)";
    case GIVE_UP_B: return "give-up B (alive)";
    case GIVE_UP_C_INIT: return "give-up C (B's re-init failed)";
    default: return "give-up C (busy for good)";
    }
}

/* After give-up B the engine takes a set again (docs/hw/display.md
 * "Recovering a wedged engine"), so a later MODE_SET runs the ladder once
 * more, at most NV50_NATIVE_RETRIES times a session; give-up A and C are
 * final (core/disp/design.md 16) */
nv_bool nv50_native_settable(const struct nv50_core *c)
{
    const struct nv50_native *n = c->native;
    if (nv50_native_avail(c)) return NV_TRUE;
    return n && n->state == NV50_DISPS_FAILED && n->gave_up == GIVE_UP_B && n->path_retries < NV50_NATIVE_RETRIES;
}

/* After rung 1 (or rung 2's drain after it) the engine is idle and the
 * sets still fail: the safe set once, while the MODE_SET has spent less
 * than NV50_NATIVE_SAFE_BEFORE_MS (its attempt then ends inside the
 * ladder's 30 s), else give-up B */
#define NV50_NATIVE_SAFE_BEFORE_MS  16000u
static u32 after_reinit(struct nv50_core *c, u32 id, u32 used)
{
    struct nv50_native *n = c->native;
    u64 spent = (os_time_us() - n->ladder_t0) / 1000u;
    if (used & (1u << RUNG_SAFE)) return GIVE_UP_B;
    if (spent >= NV50_NATIVE_SAFE_BEFORE_MS) {
        os_err("native: mode set %u: the safe set is left out: the ladder has spent %llu ms already", id,
               (unsigned long long)spent);
        return GIVE_UP_B;
    }
    return RUNG_SAFE;
}

static const char *step_name(u32 step)
{
    return step == STEP_INIT ? "engine init" : step == STEP_ENTRY ? "entry check" : "mode set";
}

/* the next rung after `rung` failed at `step` with `r` (`used`: rungs run, bit n) */
static u32 native_recover(struct nv50_core *c, u32 id, u32 rung, u32 step, int r, u32 used)
{
    struct nv50_disp *d = c->disp;
    u32 ctrl = nv_rd32(c, 0x610200), hand = nv_rd32(c, NV50_DISP_VBIOS_HANDOVER);
    u32 super = nv_rd32(c, 0x610030), intr1 = nv_rd32(c, NV_PDISPLAY_INTR_1), next;
    const char *sig;

    if (step == STEP_INIT && r == NV50_ERR_BUSY && (hand & 0x00000002)) {
        sig = "E8, the VBIOS never answered the handover";
        next = GIVE_UP_A;
    } else if (ctrl & NV50_DISP_CHAN_BUSY) {
        sig = (super & NV50_DISP_SUPER_ACK) ? "E5, busy with an ack latched in 0x610030" :
              ((intr1 & 0x00000070) || (d && d->super_pending)) ? "E3, busy with a request on its way" :
              "E4, busy with nothing recorded";
        /* a failed init is unwound already (its fini drained and acked a
         * lost request, as rung 2 would): busy after that is E5 */
        next = (step == STEP_INIT || !d || d->released || (used & (1u << RUNG_DRAIN))) ? GIVE_UP_C : RUNG_DRAIN;
    } else {
        sig = d && d->core.errored ? "E6, a method refused (ERROR interrupt)" :
              d && d->core.stalled ? "the channel stalled (no room)" :
              step == STEP_INIT ? "the init failed, the channel idle" : "E7, no completion, the channel idle";
        next = (used & (1u << RUNG_REINIT)) ? after_reinit(c, id, used) : RUNG_REINIT;
    }
    os_err("native: mode set %u: %s failed at the %s (%d), %s: 0x610200 %08x 0x6194e8 %08x 0x610030 %08x INTR_1 %08x -> %s",
           id, rung_name(rung), step_name(step), r, sig, ctrl, hand, super, intr1, rung_name(next));
    return next;
}

/* rung 2: the drain (evo.c nv50_evo_core_drain: the stages run, one
 * forced ack at the timeout, then the drain again in an attempt of its
 * own); idle afterwards: rung 1, else E5 */
static u32 native_drain(struct nv50_core *c, u32 id, u32 used)
{
    nv_bool idle;
    os_err("native: mode set %u: rung 2: draining the busy core channel (0x610200 %08x, 0x610030 %08x)", id,
           nv_rd32(c, 0x610200), nv_rd32(c, 0x610030));
    idle = c->disp && !c->disp->released && nv50_evo_core_drain(c, "rung 2");
    os_err("native: mode set %u: rung 2: the core channel is %s (0x610200 %08x, 0x610030 %08x, %u forced ack(s))", id,
           idle ? "idle" : "STILL BUSY: busy for good (E5)", nv_rd32(c, 0x610200), nv_rd32(c, 0x610030),
           c->disp ? c->disp->super_forced : 0);
    if (!idle) return GIVE_UP_C;
    return (used & (1u << RUNG_REINIT)) ? after_reinit(c, id, used) : RUNG_REINIT;
}

/* The end of a failed ladder (plan 8.2): what is left written to the
 * engine depends on how far it got; in every case the path is FAILED, the
 * framebuffer base 0 (the VBE fallback's), nv50.drv tries 4F02. */
static void native_give_up(struct nv50_core *c, struct nv50_native *n, u32 id, u32 how)
{
    u32 fallback = nv50_disp_hooks.fallback;
    int r;

    os_memset(&n->hwcur, 0, sizeof n->hwcur);
    os_memset(n->head, 0, sizeof n->head);      /* no head-1 park, no cursor push on an engine that just failed */
    nv50_disp_attempt_begin(c, NV_TRUE, rung_name(how));
    log_release_state(c, "before the give-up");
    if (how == GIVE_UP_B && fallback == 1) {
        /* DispFallback 1: the old path, for the plan's M3 */
        os_err("native: mode set %u: give-up B with DispFallback 1: the engine released FULL (the channel deactivated, "
               "0x6194e8 bit 0 and 0x610010 handed back)", id);
        nv50_native_release(c, NV50_RELEASE_OTHER, NV50_PARK_FULL);
    } else if (how == GIVE_UP_B) {
        /* never deactivate on the way to the VBIOS (plan section 6): the
         * engine as a DOS-box switch finds it, the channel running and idle,
         * interrupts off, released LEAVE; DispFallback 2 skips the re-init */
        if (fallback != 2) {
            os_err("native: mode set %u: give-up B: the engine initialised again without a mode, then released LEAVE for "
                   "the VBE fallback", id);
            lut_free(c, n);
            nv50_disp_fini(c);
            r = nv50_disp_init(c, n->bios_ok ? &n->bios : NULL);
            n->inits++;
            if (r != NV50_OK) {
                u32 ctrl = nv_rd32(c, 0x610200);
                os_err("native: mode set %u: give-up B's init FAILED (%d), the core channel %s (0x610200 %08x): %s, nothing "
                       "more is written", id, r, (ctrl & NV50_DISP_CHAN_BUSY) ? "BUSY" : "idle", ctrl, rung_name(GIVE_UP_C_INIT));
                how = GIVE_UP_C_INIT;
            }
        } else {
            os_err("native: mode set %u: give-up B with DispFallback 2: released LEAVE as it is (no re-init)", id);
        }
        if (c->disp && !c->disp->released) {
            if (c->disp->init_done) nv50_curs_chan_fini(c);
            nv50_disp_release(c);
        }
    } else if (how == GIVE_UP_C) {
        os_err("native: mode set %u: give-up C: the core channel is busy for good (0x610200 %08x): nothing more is "
               "written but the interrupt enables; only a power cycle (or a VM start's POST) brings the engine back, and the "
               "VBE fallback's INT 10h may not answer", id, nv_rd32(c, 0x610200));
        if (c->disp && !c->disp->released) nv50_disp_release(c);
    } else {
        os_err("native: mode set %u: give-up A: the VBIOS never answered the handover; its state is untouched (0x6194e8 "
               "bit 0 set again by the init's unwind, no deactivation), the VBE path of every boot follows", id);
    }
    nv50_disp_attempt_end(c);
    n->ident_on = NV_FALSE;
    ident_free(c, n);
    gamma_forget(n, "give-up");
    n->fb.lut_mode = NV50_DISP_LUT_OFF;
    n->cur.id = ~0u;
    c->fb_offset = 0;
    n->state = NV50_DISPS_FAILED;
    n->gave_up = how;
    log_release_state(c, "after the give-up");
    if (how == GIVE_UP_B && n->path_retries < NV50_NATIVE_RETRIES)
        os_err("native: mode set %u: %s: the native path is off; a later mode set tries it again (%u of %u retries a session "
               "used)", id, rung_name(how), n->path_retries, NV50_NATIVE_RETRIES);
    else
        os_err("native: mode set %u: %s: the native path is off until the next boot%s", id, rung_name(how),
               how == GIVE_UP_B ? " (its retries are used)" : "");
}

/* the DCB entries a port's screen needs: TMDS for a digital screen, the
 * DAC for an analog one, both for the blind port */
static u32 port_outps(const struct nv50_port *p, nv_bool blind)
{
    u32 m = 0;
    if ((blind || p->screen == NV50_SCREEN_DIGITAL) && p->tmds_outp != ~0u) m |= 1u << p->tmds_outp;
    if ((blind || p->screen == NV50_SCREEN_ANALOG) && p->dac_outp != ~0u) m |= 1u << p->dac_outp;
    return m;
}

/* A port's scaling for a w x h desktop on timing t: analog screens and the
 * blind port get the mode's own timing (1:1); centred is 1:1 in a border,
 * and for a desktop larger than the screen (1920x1200 on the capture
 * card's 1080p) the largest picture with the desktop's proportions
 * instead of nouveau's CENTER squash (each side clamped on its own). */
static u32 port_scale(const struct nv50_port *p, nv_bool blind, u32 scale, u32 w, u32 h, const struct nv50_disp_timing *t)
{
    if (blind || p->screen != NV50_SCREEN_DIGITAL) return NV50_SCALE_CENTRE;   /* the mode's own timing: 1:1 */
    if (scale == NV50_SCALE_NONE) scale = NV50_SCALE_CENTRE;
    if (scale == NV50_SCALE_CENTRE && (w > t->hdisplay || h > t->vdisplay)) scale = NV50_SCALE_ASPECT;
    return scale;
}

/* Two screens the probe only guesses at: an analog one because the VBIOS
 * drives its DAC (it does that too when it finds no screen at all), and
 * one on the HDMI socket that sends no EDID. Which of them is really there
 * nothing tells, so both get the picture, whatever the setting says. */
static nv_bool both_guessed(const struct nv50_port *a, const struct nv50_port *b)
{
    if (a->caps.valid || b->caps.valid) return NV_FALSE;
    return (a->assumed && b->screen == NV50_SCREEN_DIGITAL) || (b->assumed && a->screen == NV50_SCREEN_DIGITAL) ? NV_TRUE : NV_FALSE;
}

static void why_log(char *buf, u32 len, u32 why)
{
    static const struct { u32 bit; const char *name; } names[] = {
        { NV50_EDID_WHY_NOEDID, "over the no-EDID cap (1024x768 at 60 Hz)" }, { NV50_EDID_WHY_HFREQ, "horizontal frequency" },
        { NV50_EDID_WHY_VFREQ, "vertical frequency" }, { NV50_EDID_WHY_CLOCK, "pixel clock" },
        { NV50_EDID_WHY_UNLISTED, "not a listed mode" }, { NV50_NATIVE_WHY_CARD, "beyond the card's DAC/TMDS link" },
        { NV50_EDID_WHY_NOGTF, "a GTF timing the screen does not declare" }, { NV50_NATIVE_WHY_NOTIME, "no timing" }
    };
    u32 i, k = 0;
    buf[0] = 0;
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        const char *s = names[i].name;
        if (!(why & names[i].bit)) continue;
        if (k && k + 2 < len) { buf[k++] = ','; buf[k++] = ' '; }
        while (*s && k + 1 < len) buf[k++] = *s++;
        buf[k] = 0;
    }
}

int nv50_native_mode_set(struct nv50_core *c, const struct nv50_mode_set_in *in, struct nv50_mode_set_out *out)
{
    struct nv50_native *n = c->native;
    struct nv50_mode_list_out *tab;
    struct nv50_mode m;
    struct nv50_disp_fb fb;
    struct nv50_disp_timing t;
    struct nv50_disp_head_cfg cfg[NV50_DISP_HEADS];
    struct nv50_port *p, *sp;
    nv_bool blind;
    u32 prim, second, scales[NV50_NATIVE_PORTS], hz, why, scale, outps, sec_why, shz = 0, i, attempt, rung, step, used;
    u64 size;
    int r;
    nv_bool retry, safe, keep = n && n->gamma_keep;
    char whys[160];

    os_memset(out, 0, sizeof *out);
    if (n) n->gamma_keep = NV_FALSE;    /* armed for this request only (owner.c's rule arms it before each) */
    if (!nv50_native_settable(c)) {
        os_err("native: mode set while the native path is %s%s", n ? state_name(n->state) : "not probed",
               !n || n->state != NV50_DISPS_FAILED || !n->gave_up ? "" :
               n->gave_up != GIVE_UP_B ? " after a final give-up" : " after give-up B with its retries used");
        return NV50_ERR_UNSUPP;
    }
    retry = !nv50_native_avail(c);     /* FAILED by give-up B: the ladder once more (D3) */
    if (in->id >= NV50_NATIVE_MODES || in->flags || in->primary > NV50_NATIVE_PORTS || in->secondary > NV50_SECONDARY_ON ||
        in->scale1 > NV50_SCALE_ASPECT || in->scale2 > NV50_SCALE_ASPECT || in->scale3 > NV50_SCALE_ASPECT) {
        os_err("native: mode set: bad request (id %u, flags %x, primary %u, secondary %u, scale %u/%u/%u)", in->id, in->flags,
               in->primary, in->secondary, in->scale1, in->scale2, in->scale3);
        return NV50_ERR_INVAL;
    }
    tab = (struct nv50_mode_list_out *)os_malloc(sizeof *tab);
    if (!tab) return NV50_ERR_NOMEM;
    nv50_native_mode_table(tab);
    m = tab->modes[in->id];
    os_free(tab);

    scales[0] = in->scale1;
    scales[1] = in->scale2;
    scales[2] = in->scale3;

    /* the primary and its timing, before anything is touched */
    prim = session_primary(n, in->primary);
    p = &n->port[prim];
    blind = port_blind(n, prim);        /* no screen on it; a rescan may have found one on another port */
    hz = nv50_native_pick_hz(p, blind, m.width, m.height, in->refresh);
    if (!hz || nv50_native_port_timing(p, blind, m.width, m.height, hz, &t, &why)) {
        nv50_native_port_timing(p, blind, m.width, m.height, in->refresh && in->refresh != NV50_REFRESH_OPTIMAL ? in->refresh : 60,
                                &t, &why);
        why_log(whys, sizeof whys, why);
        os_warn("native: mode set %u: %ux%u: the primary screen (port %u, %s, \"%s\"%s) cannot take it at any rate (%s): refused, "
                "the display driver starts in 640x480 at 60 Hz", in->id, m.width, m.height, p->id, screen_name(p->screen), p->name,
                blind ? ", blind" : "", whys);
        return NV50_ERR_RANGE;
    }
    if (in->refresh && in->refresh != NV50_REFRESH_OPTIMAL && hz != in->refresh)
        os_warn("native: mode set %u: %u Hz asked, port %u's screen takes %u Hz for %ux%u", in->id, in->refresh, p->id, hz, m.width,
                m.height);
    outps = port_outps(p, blind);
    scale = port_scale(p, blind, scales[prim], m.width, m.height, &t);
    /* the secondary on head 1 (two display controllers, each with its own
     * timing): a digital screen its preferred timing (the desktop scaled
     * in), an analog one the mode at the rate its EDID prefers (optimal_hz) */
    os_memset(cfg, 0, sizeof cfg);
    second = nv50_native_second(n->port, prim);
    sp = second == NV50_NATIVE_NOPORT ? NULL : &n->port[second];
    if (!in->secondary && !(sp && both_guessed(p, sp))) sec_why = NV50_SEC_OFF;
    else if (!sp) sec_why = NV50_SEC_NOSCREEN;     /* (a blind primary is no screen either) */
    else {
        shz = nv50_native_pick_hz(sp, NV_FALSE, m.width, m.height, NV50_REFRESH_OPTIMAL);
        if (!shz || nv50_native_port_timing(sp, NV_FALSE, m.width, m.height, shz, &cfg[1].t, &why)) {
            if (!shz) nv50_native_port_timing(sp, NV_FALSE, m.width, m.height, 60, &cfg[1].t, &why);
            why_log(whys, sizeof whys, why);
            os_warn("native: mode set %u: the second screen (port %u, %s, \"%s\") cannot take %ux%u at any rate (%s): it stays off",
                    in->id, sp->id, screen_name(sp->screen), sp->name, m.width, m.height, whys);
            sec_why = NV50_SEC_NOFIT;
        } else {
            sec_why = NV50_SEC_UP;
            cfg[1].state = NV50_HEADCFG_ON;
            cfg[1].outps = port_outps(sp, NV_FALSE);
            cfg[1].scale = port_scale(sp, NV_FALSE, scales[second], m.width, m.height, &cfg[1].t);
        }
    }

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
    os_info("native: mode set %u: %ux%ux%u pitch %u at VRAM %llx; primary port %u (%s, \"%s\"%s, dcb mask %02x) %ux%u @ %u Hz "
            "(%u kHz), scale %u; secondary %s; engine %s, state %s", in->id, m.width, m.height, m.bpp, m.pitch,
            (unsigned long long)fb.vram_offset, p->id, screen_name(p->screen), p->name, blind ? ", blind" : "", outps,
            t.hdisplay, t.vdisplay, hz, t.clock, scale, sec_name(sec_why),
            c->disp ? (c->disp->released ? "released" : "up") : "down", state_name(n->state));
    if (sec_why == NV50_SEC_UP)
        os_info("native: mode set %u: secondary port %u (%s, \"%s\", dcb mask %02x) on head 1: %ux%u @ %u Hz (%u kHz), scale %u",
                in->id, sp->id, screen_name(sp->screen), sp->name, cfg[1].outps, cfg[1].t.hdisplay, cfg[1].t.vdisplay,
                nv50_timing_hz(&cfg[1].t), cfg[1].t.clock, cfg[1].scale);
    if (retry) {
        n->path_retries++;
        os_err("native: mode set %u: retry %u of %u of the native path after give-up B: the ladder runs once more", in->id,
               n->path_retries, NV50_NATIVE_RETRIES);
    }

    /* The ladder (plan section 8.2): rung 0 is the path as it always was;
     * a failure goes to rung 1 (the channel idle: fini, init, set; the
     * measured recovery of a set that died in a channel taken too early,
     * 8 of 8, 2026-11-14) or rung 2 (the channel busy: drain with the
     * stages, one forced ack; then rung 1), each once; with the engine
     * idle and the sets still failing the safe set (head 0 alone, no
     * cursor channel, no second screen) once; then a give-up by what was
     * reached. Every rung is an attempt of its own (G3: at most 8 s, 50 ms
     * limits after its first timeout). */
    rung = RUNG_SET;
    used = 0;
    attempt = 0;
    safe = NV_FALSE;
    r = NV50_OK;
    n->ladder_t0 = os_time_us();
    for (;;) {
        attempt++;
        used |= 1u << rung;
        nv50_disp_attempt_begin(c, NV_TRUE, rung_name(rung));
        if (rung == RUNG_DRAIN) {
            rung = native_drain(c, in->id, used);
            if (rung >= GIVE_UP_A) break;
            continue;
        }
        if (rung == RUNG_REINIT) {
            os_err("native: mode set %u: rung 1: the engine is finished and initialised again for one more try "
                   "(0x610200 = %08x, 0x6194e8 = %08x)", in->id, nv_rd32(c, 0x610200), nv_rd32(c, NV50_DISP_VBIOS_HANDOVER));
            lut_free(c, n);
            nv50_disp_fini(c);
            n->set_retries++;
        }
        if (rung == RUNG_SAFE) {
            /* everything optional left out: the cursor channels (no
             * init), the second screen (head 1 off), the gamma ramp (the
             * identity: the LUT off at 16/32 bpp, the palette alone at 8) */
            os_err("native: mode set %u: the safe set: the engine finished and initialised again without cursor channels, "
                   "%ux%ux%u on head 0 alone, no second screen, no gamma (0x610200 = %08x, 0x6194e8 = %08x)", in->id, m.width,
                   m.height, m.bpp, nv_rd32(c, 0x610200), nv_rd32(c, NV50_DISP_VBIOS_HANDOVER));
            lut_free(c, n);
            nv50_disp_fini(c);
            n->set_retries++;
            n->safe_sets++;
            safe = NV_TRUE;
        }
        step = STEP_INIT;
        /* Released (any policy; LEAVE keeps the channel running) or, unexpected,
         * the VBIOS took the core channel for its own INT 10h mode set
         * (0x6194e8 bit 1, INTR_1 bit 8) while we thought it ours: our engine
         * state is stale. Finish it quietly (nv50_disp_fini leaves a
         * VBIOS-held channel alone, runs no stage of a released engine) and
         * come up again, with the handshake when the VBIOS asks for it
         * (docs/history/hardware-2026-12-13.md 2026-11-08). */
        if (c->disp && (c->disp->released || (nv_rd32(c, NV50_DISP_VBIOS_HANDOVER) & 0x00000002) ||
                        (c->disp->intr1_unknown & 0x00000100))) {
            os_info("native: re-take after a release (0x6194e8 %08x, INTR_1 %08x, 0x610200 %08x): engine re-init",
                    nv_rd32(c, NV50_DISP_VBIOS_HANDOVER), nv_rd32(c, NV_PDISPLAY_INTR_1), nv_rd32(c, 0x610200));
            lut_free(c, n);
            nv50_disp_fini(c);
        }
        if (!c->disp) {
            c->disp_no_curs = safe;
            r = nv50_disp_init(c, n->bios_ok ? &n->bios : NULL);
            c->disp_no_curs = NV_FALSE;
            n->inits++;
            if (r != NV50_OK) {
                os_err("native: display engine init FAILED (%d)", r);
                log_release_state(c, "after the failed init");
                goto failed;
            }
            os_info("native: display engine up (init %u): VBIOS handover %s, 0x610010 was %08x, caps %08x %08x", n->inits,
                    c->disp->vbios_handover ? "done" : "not needed", c->disp->vbios_610010, c->disp->caps[0], c->disp->caps[1]);
        }
        /* the entry check (G4): a channel latched stalled or errored takes
         * no methods; a release that left it busy (n->released_busy) may
         * have left a request outstanding: rung 2 before anything is pushed */
        step = STEP_ENTRY;
        if (c->disp->core.stalled || c->disp->core.errored) {
            os_err("native: mode set %u: the core channel is %s: nothing pushed into it", in->id,
                   c->disp->core.stalled ? "latched stalled" : "errored");
            r = NV50_ERR_HW;
            goto failed;
        }
        if (n->released_busy) {
            n->released_busy = NV_FALSE;
            if (nv_rd32(c, 0x610200) & NV50_DISP_CHAN_BUSY) {
                os_err("native: mode set %u: the last release left the core channel busy and it still is (0x610200 = %08x)",
                       in->id, nv_rd32(c, 0x610200));
                r = NV50_ERR_BUSY;
                goto failed;
            }
        }
        step = STEP_SET;
        n->ident_on = NV_FALSE;             /* the mode set shows the desktop again (its pictures are freed after it) */
        /* the identity: its methods (the LUT off at 16/32 bpp, the palette
         * alone at 8) go with the mode. A ramp kept (the gamma rule, its
         * program holds buffers) stays in the state and is loaded with one
         * more UPDATE once the mode is up; the safe set takes none. */
        if (!keep || safe) gamma_forget(n, "mode set");
        if (m.bpp == 8) {
            nv_bool had = n->lut != NULL;
            if ((r = lut_ensure(c, n)) != NV50_OK) {
                step = STEP_NONE;           /* no memory: not the engine's failure, no ladder */
                break;
            }
            /* a table from before may hold a ramp (a 16/32 bpp mode's, or the
             * palette through one): the palette alone, in the M7 format */
            if (had) nv50_disp_lut_write(lut_table(n, n->lut_half), 0, 256, n->palette);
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
        cfg[0].state = NV50_HEADCFG_ON;
        cfg[0].outps = outps;
        cfg[0].t = t;
        cfg[0].scale = scale;
        cfg[0].cur = n->hwcur.enable ? &n->hwcur : NULL;
        if (safe && cfg[1].state == NV50_HEADCFG_ON) {
            sec_why = NV50_SEC_FAILED;      /* the safe set leaves the second screen out */
            cfg[1].state = NV50_HEADCFG_KEEP;
        }
        if (cfg[1].state == NV50_HEADCFG_ON) {
            cfg[1].cur = n->hwcur.enable && c->disp->curs1.init ? &n->hwcur : NULL;
        } else {
            /* head 1 cleared when it showed something (the last set's
             * secondary, or anything the hardware has on it) */
            nv_bool busy = n->head[1].on;
            for (i = 0; i < NV50_DISP_DACS; i++) if (c->disp->dac[i].arm.head & 2u) busy = NV_TRUE;
            for (i = 0; i < NV50_DISP_SORS; i++) if (c->disp->sor[i].arm.head & 2u) busy = NV_TRUE;
            cfg[1].state = busy ? NV50_HEADCFG_OFF : NV50_HEADCFG_KEEP;
        }
        r = nv50_disp_set_heads(c, cfg, &fb);
        if (r != NV50_OK && r != NV50_ERR_TIMEOUT && cfg[1].state == NV50_HEADCFG_ON) {
            os_err("native: mode set %u with the second screen FAILED (%d): again with the primary alone", in->id, r);
            cfg[1].state = NV50_HEADCFG_OFF;
            sec_why = NV50_SEC_FAILED;
            r = nv50_disp_set_heads(c, cfg, &fb);
        }
        if (r == NV50_OK) break;
    failed:
        rung = native_recover(c, in->id, rung, step, r, used);
        if (rung >= GIVE_UP_A) break;
    }
    nv50_disp_attempt_end(c);
    if (r != NV50_OK && step == STEP_NONE) return r;
    if (r != NV50_OK) {
        os_err("native: mode set %u FAILED (%d) after %u attempt(s)", in->id, r, attempt);
        native_give_up(c, n, in->id, rung);
        return r;
    }
    ident_free(c, n);                   /* DISP_IDENTIFY's pictures: the old size, and no head shows them now */
    n->cur = m;
    n->fb = fb;
    n->pol_primary = in->primary ? in->primary : 1;
    n->prim_held = NV_TRUE;
    n->prim_port = prim;
    n->prim_pref = n->pol_primary;
    n->stale = NV_FALSE;
    n->pol_secondary = in->secondary;
    for (i = 0; i < NV50_NATIVE_PORTS; i++) n->pol_scale[i] = scales[i];
    os_memset(n->head, 0, sizeof n->head);
    n->head[0].on = NV_TRUE;
    n->head[0].port = prim;
    n->head[0].outps = outps;
    n->head[0].t = t;
    n->head[0].scale = scale;
    nv50_disp_view_calc(fb.width, fb.height, t.hdisplay, t.vdisplay, scale, &n->head[0].view);
    if (cfg[1].state == NV50_HEADCFG_ON) {
        n->head[1].on = NV_TRUE;
        n->head[1].port = second;
        n->head[1].outps = cfg[1].outps;
        n->head[1].t = cfg[1].t;
        n->head[1].scale = cfg[1].scale;
        nv50_disp_view_calc(fb.width, fb.height, cfg[1].t.hdisplay, cfg[1].t.vdisplay, cfg[1].scale, &n->head[1].view);
    }
    n->sec_why = sec_why;
    n->refresh = hz;
    n->scan_base = (u32)fb.vram_offset;
    c->fb_offset = (u32)fb.vram_offset;         /* GET_INFO: every client reads the base from here */
    c->fb_pitch = fb.pitch;
    c->fb_width = fb.width;
    c->fb_height = fb.height;
    c->fb_bpp = fb.bpp;
    n->state = NV50_DISPS_UP;
    n->gave_up = 0;
    n->sets++;
    if (n->hwcur.enable && n->curs_pos_known) curs_points(c, n);
    if (keep && n->gamma_on) {
        n->gamma_kept++;
        os_info("native: gamma: the ramp is kept across mode set %u: loaded into the %u bpp mode's LUT (%u kept)", in->id,
                m.bpp, n->gamma_kept);
        if (lut_show(c, n, "gamma kept") != NV50_OK) gamma_forget(n, "its LUT push failed");
    }

    out->fb_offset = (u32)fb.vram_offset;
    out->fb_pitch = fb.pitch;
    out->width = m.width;
    out->height = m.height;
    out->bpp = m.bpp;
    out->flags = m.flags | NV50_MODEF_FITS;
    out->out_width = t.hdisplay;
    out->out_height = t.vdisplay;
    out->view_width = n->head[0].view.ow;
    out->view_height = n->head[0].view.oh;
    out->primary = p->id;
    out->refresh = hz;
    out->sec_why = sec_why;
    if (n->head[1].on) {
        out->secondary = sp->id;
        out->sec_width = n->head[1].t.hdisplay;
        out->sec_height = n->head[1].t.vdisplay;
        out->sec_refresh = nv50_timing_hz(&n->head[1].t);
    }
    os_info("native: mode %ux%ux%u up (set %u): framebuffer at VRAM %x pitch %u; head 0: port %u, picture %ux%u on %ux%u @ %u Hz; "
            "secondary %s; %u supervisor stage(s) so far, %u forced ack(s), %u error(s)%s", m.width, m.height, m.bpp, n->sets,
            c->fb_offset, fb.pitch, p->id, n->head[0].view.ow, n->head[0].view.oh, t.hdisplay, t.vdisplay, hz, sec_name(sec_why),
            c->disp->super_run, c->disp->super_forced, c->disp->errors, attempt > 1 ? "; AFTER A FAILED FIRST ATTEMPT" : "");
    if (attempt > 1)
        os_err("native: mode set %u needed %u attempts (%u retried set(s) since the load): the first one's state is in the log above",
               in->id, attempt, n->set_retries);
    if (retry)
        os_err("native: mode set %u: the native path is back after give-up B (retry %u of %u)", in->id, n->path_retries,
               NV50_NATIVE_RETRIES);
    if (safe)
        os_err("native: mode set %u: up through the safe set: head 0 alone, no second screen, the software cursor until the "
               "engine is initialised again (a DOS box, a restart)", in->id);
    if (n->head[1].on)
        os_info("native: head 1: port %u, picture %ux%u on %ux%u @ %u Hz", sp->id, n->head[1].view.ow, n->head[1].view.oh,
                n->head[1].t.hdisplay, n->head[1].t.vdisplay, out->sec_refresh);
    return NV50_OK;
}

int nv50_native_release(struct nv50_core *c, u32 reason, u32 policy)
{
    struct nv50_native *n = c->native;
    nv_bool handover = NV_FALSE, own;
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
    /* released already (the mini-VDD's PRE_HIRES_TO_VGA came before
     * nv50.drv's SwitchToBgnd; a second Disable): nothing more to quiet */
    if (c->disp->released && n && n->state == NV50_DISPS_RELEASED) {
        os_info("native: release: released already (0x6194e8 %08x, 0x610200 %08x)", nv_rd32(c, NV50_DISP_VBIOS_HANDOVER),
                nv_rd32(c, 0x610200));
        return NV50_OK;
    }
    own = nv50_disp_attempt_begin(c, NV_FALSE, "release");     /* G3: the parks, the drain and a fini within one budget */
    log_release_state(c, "before the release");
    handover = c->disp->vbios_handover;
    v610010 = c->disp->vbios_610010;
    if (n && n->ident_on) nv50_native_identify(c, NV_FALSE);
    if (n) ident_free(c, n);
    if (vbios_took_evo(c)) {
        /* The VBIOS's INT 10h has taken the core channel already (a
         * full-screen DOS box: its mode set runs ~0.7 s after the key, our
         * release comes from SwitchToBgnd after it; 2026-11-08). The head
         * state is its own now: no method of ours goes into the channel
         * any more. The cursor-off UPDATE pushed here until 2026-11-14
         * landed on the VBIOS's state and left 0x610200 bit 25 set
         * (0x0d07001b -> 0x0f07001b); its text mode shows no cursor of
         * ours without it. (Not what made the re-take fail: that was the
         * core init's busy wait, evo.c core_wait_inactive.) The cursor PIO
         * channels are ours alone and go down. */
        os_info("native: release: the VBIOS has taken EVO already (0x6194e8 %08x, INTR_1 seen %08x): no head or cursor "
                "methods pushed, 0x610200 %08x", nv_rd32(c, NV50_DISP_VBIOS_HANDOVER), c->disp->intr1_unknown,
                nv_rd32(c, 0x610200));
        if (!c->disp->released && c->disp->init_done) nv50_curs_chan_fini(c);
        if (n) n->head[1].on = NV_FALSE;
    } else {
        /* a second screen: for a DOS box as nv50_core.dos_second says (its
         * outputs onto head 0, or off); else off: the VBIOS knows one head */
        if (n && reason == NV50_RELEASE_SWITCH) nv50_native_dos_prepare(c, c->dos_second);
        if (n) head1_park(c, n);
        if (n) curs_park(c, n);         /* M8: the cursor off, its channel down (the shape stays for the re-take) */
    }
    /* every policy: interrupts off, nothing pending, the engine marked
     * released (the ISR acks nothing, the supervisor runs nothing from
     * here on: the VBIOS's INT 10h takes the channel itself and polls
     * INTR_1 bit 8 for its own handover, docs/history/hardware-2026-12-13.md 2026-11-08). A channel
     * still busy after the drain (W5) may leave a request outstanding: the
     * next mode set checks before it pushes (plan 8.3) */
    if (!nv50_disp_release(c) && n) n->released_busy = NV_TRUE;
    if (policy != NV50_PARK_LEAVE) {
        if (n) lut_free(c, n);
        nv50_disp_fini(c);              /* the channel deactivated: the picture goes (docs/history/hardware-2026-12-13.md 2026-11-08) */
    }
    if (policy == NV50_PARK_FULL) {
        /* Ours, the inverse of nouveau's steal (nv50_disp_init): the VBIOS
         * had 0x6194e8 bit 0 set and 0x610010 = 1 before we came; its
         * INT 10h gets them back. Whether that is what it needs to light
         * the display again is the DOS-box test
         * (docs/history/plans/modeset-plan.md M7). */
        os_lock();
        nv_wr32(c, 0x610010, v610010);
        nv_mask(c, NV50_DISP_VBIOS_HANDOVER, 0x00000001, 0x00000001);
        os_unlock();
        os_info("native: EVO handed back to the VBIOS: 0x6194e8 bit 0 set, 0x610010 = %08x (handover at init: %s)", v610010,
                handover ? "yes" : "no");
    }
    log_release_state(c, "after the release");
    if (own) nv50_disp_attempt_end(c);
    if (n) {
        gamma_forget(n, "release");     /* the VBIOS's modes know no LUT; the next mode set starts from the identity */
        n->fb.lut_mode = NV50_DISP_LUT_OFF;
        if (n->state != NV50_DISPS_FAILED) n->state = NV50_DISPS_RELEASED;     /* a release never lifts a give-up */
        n->cur.id = ~0u;
        os_memset(n->head, 0, sizeof n->head);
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
    r = nv50_disp_set_offset(c, heads_up(n), vram_offset);
    if (r == NV50_OK) n->scan_base = vram_offset;
    if (r == NV50_OK) n->ident_on = NV_FALSE;   /* a flip ends DISP_IDENTIFY */
    else if (!c->disp->core.stalled)            /* a stalled channel's refusals are logged by evo.c, every 256th */
        os_err("native: scanout base %x: push failed (%d)", vram_offset, r);
    return r;
}

int nv50_native_scanout_status(struct nv50_core *c, struct nv50_scanout_status_out *out)
{
    struct nv50_native *n = c->native;
    const u32 h = 0;                    /* the primary's head: vsync, GetScanLine and the frame limit follow it */
    u32 active;
    if (!nv50_native_up(c)) return NV50_ERR_HW;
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
     * active_first lines earlier, docs/history/hardware-2026-12-13.md 2026-11-02). To measure on the
     * card; later is safe for the HAL's bookkeeping (a frame of waiting at
     * worst), earlier is not. */
    out->take_line = out->active_end;
    {
        u32 khz = nv_rd32(c, NV_PDISPLAY_HEAD_CLOCK(h) + 4) & 0x3fffff;
        u32 px = (nv_rd32(c, NV_PDISPLAY_HEAD_TOTAL(h) + 4) & 0xffff) * out->total;
        out->frame_us = khz ? px / khz * 1000 + px % khz * 1000 / khz : 0;
    }
    active = out->active_end > out->active_first ? out->active_end - out->active_first : 0;
    out->pic_lines = n->head[h].view.oh ? n->head[h].view.oh : active;
    if (out->pic_lines > active) out->pic_lines = active;
    out->pic_first = out->active_first + (active - out->pic_lines) / 2;    /* the hardware centres the out viewport */
    out->src_lines = n->fb.height;
    return NV50_OK;
}

int nv50_native_palette_set(struct nv50_core *c, u32 first, u32 count, const u32 *rgb)
{
    struct nv50_native *n = c->native;
    u32 i;
    if (!nv50_native_up(c)) return NV50_ERR_HW;
    if (first > 256 || count > 256 - first) return NV50_ERR_INVAL;
    for (i = 0; i < count; i++) n->palette[first + i] = rgb[i] & 0xffffff;
    if (n->cur.bpp != 8 || !n->lut) return NV50_OK;        /* kept for the next 8 bpp mode */
    return lut_show(c, n, "palette");
}

/* GAMMA_SET (api.h): the ramp kept; shown when it changes what the heads
 * show (any ramp at 8 bpp: the palette goes through it; at 16/32 bpp a
 * ramp other than the identity, or the identity after one) */
int nv50_native_gamma_set(struct nv50_core *c, const u16 *ramp)
{
    struct nv50_native *n = c->native;
    nv_bool on, was;
    u32 i;
    int r;
    if (!nv50_native_up(c)) return NV50_ERR_HW;
    on = !nv50_gamma_is_identity(ramp);
    was = n->gamma_on;
    for (i = 0; i < 768; i++) n->gamma[i] = ramp[i];
    n->gamma_on = on;
    n->gamma_sets++;
    if (n->gamma_sets <= 8 || on != was)
        os_info("native: gamma set %u: %s (R %04x %04x %04x, G %04x %04x %04x, B %04x %04x %04x at 0/128/255), %u bpp, heads %x",
                n->gamma_sets, on ? "a ramp" : "the identity", ramp[0], ramp[128], ramp[255], ramp[256], ramp[384], ramp[511],
                ramp[512], ramp[640], ramp[767], n->cur.bpp, heads_up(n));
    if (n->cur.bpp != 8 && !on && !was) return NV50_OK;   /* the identity again: the LUT stays off */
    if (n->cur.bpp == 8 && !n->lut) return NV50_OK;      /* no palette table yet (the mode set makes one) */
    r = lut_show(c, n, "gamma");
    if (r != NV50_OK) gamma_forget(n, "its LUT push failed");   /* GET says what the heads can show */
    return r;
}

void nv50_native_gamma_get(struct nv50_core *c, struct nv50_gamma *out)
{
    struct nv50_native *n = c->native;
    u32 i;
    os_memset(out, 0, sizeof *out);
    for (i = 0; i < 384; i++)
        out->ramp[i] = n ? (u32)n->gamma[2 * i] | (u32)n->gamma[2 * i + 1] << 16
                         : ((2 * i) & 255u) * 257u | (((2 * i + 1) & 255u) * 257u) << 16;
    if (!n || !nv50_native_up(c)) return;
    out->flags = NV50_GAMMAF_NATIVE | (n->gamma_on ? NV50_GAMMAF_ON : 0u);
    out->heads = n->gamma_on ? heads_up(n) : 0u;
}

/* GAMMA_LUT (api.h): the core channel's armed copy of each head's LUT
 * methods (evo.c's method mirror: g84_disp_core_mthd_head, 0x0840 at
 * 0x610a24, 0x0844 at 0x610a2c, 0x085c at 0x610c5c, head stride 0x540,
 * the armed copy at +4), and the table head 0 reads when it is ours */
void nv50_native_gamma_lut(struct nv50_core *c, struct nv50_gamma_lut_out *out)
{
    struct nv50_native *n = c->native;
    u32 h, i;
    u64 off;
    os_memset(out, 0, sizeof *out);
    if (!c->disp || c->disp->released) return;
    for (h = 0; h < NV50_DISP_HEADS; h++) {
        out->lut_lo[h] = nv_rd32(c, 0x610a24 + h * 0x540 + 4);
        out->lut_hi[h] = nv_rd32(c, 0x610a2c + h * 0x540 + 4);
        out->lut_ctxdma[h] = nv_rd32(c, 0x610c5c + h * 0x540 + 4);
    }
    if (!n) return;
    out->heads = heads_up(n);
    out->bpp = n->cur.id != ~0u ? n->cur.bpp : 0u;
    off = (u64)out->lut_hi[0] << 8;
    out->table_offset = (u32)off;
    if (!(out->lut_lo[0] & 0x80000000u) || !n->lut || !n->lut->cpu) return;
    for (h = 0; h < 2; h++) {
        u64 t = n->lut->vram_offset + h * NATIVE_LUT_HALF;
        if (off != t) continue;
        for (i = 0; i < 514; i++) out->table[i] = (u32)lut_table(n, h)[2 * i] | (u32)lut_table(n, h)[2 * i + 1] << 16;
        out->table_ok = 1;
    }
}

void nv50_native_gamma_reset(struct nv50_core *c, const char *why)
{
    struct nv50_native *n = c->native;
    if (!n || !n->gamma_on) return;
    gamma_forget(n, why);
    if (!nv50_native_up(c) || (n->cur.bpp == 8 && !n->lut)) return;
    lut_show(c, n, "gamma reset");          /* 16/32 bpp: the LUT off; 8 bpp: the palette alone */
}

void nv50_native_gamma_keep(struct nv50_core *c, nv_bool keep)
{
    if (c->native) c->native->gamma_keep = keep;
}

nv_bool nv50_native_gamma_is_on(struct nv50_core *c)
{
    return c->native && nv50_native_up(c) && c->native->gamma_on;
}

/* ---------------------------------------------------------------- identify (API 9, 3 since 10) */

/* 5 x 7 glyphs, bit 4 the left column */
static const u8 ident_glyph[NV50_NATIVE_PORTS][7] = {
    { 0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e },      /* 1 */
    { 0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f },      /* 2 */
    { 0x1f, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0e }       /* 3 */
};

static void ident_put(u8 *row, u32 x, u32 bpp, u32 v)
{
    if (bpp == 8) row[x] = (u8)v;
    else if (bpp == 16) { row[x * 2] = (u8)v; row[x * 2 + 1] = (u8)(v >> 8); }
    else { row[x * 4] = (u8)v; row[x * 4 + 1] = (u8)(v >> 8); row[x * 4 + 2] = (u8)(v >> 16); row[x * 4 + 3] = 0xff; }
}

void nv50_native_ident_draw(u8 *pix, u32 w, u32 h, u32 pitch, u32 bpp, u32 digit, u32 fg, u32 bg)
{
    /* the digit 60 % of the height (7 cells), centred */
    u32 cell = h * 6u / 10u / 7u, x0, y0, x, y;
    const u8 *g = ident_glyph[digit >= 1 && digit <= NV50_NATIVE_PORTS ? digit - 1 : 0];
    if (!cell) cell = 1;
    x0 = w > 5 * cell ? (w - 5 * cell) / 2 : 0;
    y0 = h > 7 * cell ? (h - 7 * cell) / 2 : 0;
    for (y = 0; y < h; y++) {
        u8 *row = pix + y * pitch;
        u32 gy = y >= y0 ? (y - y0) / cell : 7;
        for (x = 0; x < w; x++) {
            u32 gx = x >= x0 ? (x - x0) / cell : 5;
            nv_bool on = gy < 7 && gx < 5 && ((g[gy] >> (4 - gx)) & 1u);
            ident_put(row, x, bpp, on ? fg : bg);
        }
    }
}

/* the colours as pixel values of the desktop's format: white on dark grey
 * (white on dark blue, 0x000060, made the MS2130 show the whole frame in
 * false colours, purple and green, docs/history/hardware-2026-12-13.md 2026-11-08 the display policy);
 * at 8 bpp the palette's entries nearest to them */
static void ident_colours(const struct nv50_native *n, u32 bpp, u32 *fg, u32 *bg)
{
    u32 i, best_fg = 0, best_bg = 0, dfg = ~0u, dbg = ~0u;
    if (bpp == 32) { *fg = 0xffffff; *bg = 0x303030; return; }
    if (bpp == 16) { *fg = 0xffff; *bg = 0x3186; return; }
    for (i = 0; i < 256; i++) {
        u32 v = n->palette[i], r = (v >> 16) & 0xff, g = (v >> 8) & 0xff, b = v & 0xff;
        u32 d1 = (255 - r) * (255 - r) + (255 - g) * (255 - g) + (255 - b) * (255 - b);
        u32 d2 = (r > 48 ? r - 48 : 48 - r) * (r > 48 ? r - 48 : 48 - r) + (g > 48 ? g - 48 : 48 - g) * (g > 48 ? g - 48 : 48 - g) +
                 (b > 48 ? b - 48 : 48 - b) * (b > 48 ? b - 48 : 48 - b);
        if (d1 < dfg) { dfg = d1; best_fg = i; }
        if (d2 < dbg) { dbg = d2; best_bg = i; }
    }
    *fg = best_fg;
    *bg = best_bg;
}

static void ident_free(struct nv50_core *c, struct nv50_native *n)
{
    u32 h;
    n->ident_on = NV_FALSE;
    for (h = 0; h < NV50_DISP_HEADS; h++)
        if (n->ident_bo[h]) {
            nv50_bo_free(c, n->ident_bo[h]->handle, 0, 0);
            n->ident_bo[h] = NULL;
        }
}

int nv50_native_identify(struct nv50_core *c, nv_bool on)
{
    struct nv50_native *n = c->native;
    u32 h, heads, size, fg, bg, k = 0;
    int r;
    if (!nv50_native_up(c)) return NV50_ERR_HW;
    heads = heads_up(n);
    if (!on) {
        if (!n->ident_on) return NV50_OK;
        r = nv50_disp_set_offset(c, heads, n->scan_base);
        n->ident_on = NV_FALSE;
        os_info("native: identify off: the desktop again at VRAM %x (%d)", n->scan_base, r);
        return r;
    }
    size = n->fb.pitch * n->fb.height;
    ident_colours(n, n->fb.bpp, &fg, &bg);
    for (h = 0; h < NV50_DISP_HEADS; h++) {
        struct nv50_bo *bo;
        if (!(heads & (1u << h))) continue;
        if (n->ident_bo[h] && n->ident_bo[h]->size < size) {
            nv50_bo_free(c, n->ident_bo[h]->handle, 0, 0);
            n->ident_bo[h] = NULL;
        }
        if (!n->ident_bo[h]) {
            n->ident_bo[h] = nv50_bo_new_kernel(c, size, 0);
            if (!n->ident_bo[h] || !n->ident_bo[h]->cpu || (n->ident_bo[h]->vram_offset & 0xff)) {
                os_err("native: identify: no %u KiB of CPU-mapped VRAM for head %u's picture", size >> 10, h);
                n->ident_bo[h] = NULL;
                return NV50_ERR_NOMEM;
            }
        }
        bo = n->ident_bo[h];
        nv50_native_ident_draw((u8 *)bo->cpu, n->fb.width, n->fb.height, n->fb.pitch, n->fb.bpp, n->port[n->head[h].port].id,
                               fg, bg);
    }
    os_wmb();
    if (nv50_evo_wait(c, 2 * NV50_DISP_HEADS + 3)) return NV50_ERR_HW;
    for (h = 0; h < NV50_DISP_HEADS; h++) {
        if (!(heads & (1u << h))) continue;
        nv50_evo_mthd1(c, 0x0860 + h * 0x400u, (u32)(n->ident_bo[h]->vram_offset >> 8));   /* HEAD_SET_OFFSET */
        k++;
    }
    r = nv50_evo_update(c, NV_FALSE, 0);
    if (r == NV50_OK) n->ident_on = NV_TRUE;
    os_info("native: identify on: %u head(s) show their port's number (%d)", k, r);
    return r;
}

/* ---------------------------------------------------------------- info, ports, fini */

void nv50_native_get_info(const struct nv50_core *c, struct nv50_info *out)
{
    const struct nv50_native *n = c->native;
    u32 i;
    out->disp_outp = ~0u;
    if (!n) return;
    out->disp_state = n->state;
    if (!nv50_native_avail(c)) return;
    out->core_flags |= NV50_COREF_NATIVE_DISP;
    for (i = 0; i < NV50_NATIVE_PORTS; i++)
        if (n->port[i].screen != NV50_SCREEN_NONE) out->disp_screens |= 1u << i;
    if (n->state == NV50_DISPS_UP) {
        const struct nv50_native_head *h0 = &n->head[0];
        for (i = 0; i < 32 && h0->on; i++) if (h0->outps & (1u << i)) { out->disp_outp = i; break; }
        out->disp_out_width = h0->t.hdisplay;
        out->disp_out_height = h0->t.vdisplay;
        out->disp_primary = h0->on ? n->port[h0->port].id : 0;
        out->disp_secondary = n->head[1].on ? n->port[n->head[1].port].id : 0;
        out->disp_heads = (h0->on ? 1u : 0u) | (n->head[1].on ? 2u : 0u);
        out->disp_refresh = n->refresh;
        out->curs_heads = !c->disp || !c->disp->curs.init ? 0u : n->head[1].on && c->disp->curs1.init ? 2u : 1u;
    }
}

static void name_words(u32 *w, const char *s)
{
    u8 *b = (u8 *)w;
    u32 i;
    os_memset(w, 0, 6 * 4);
    for (i = 0; s[i] && i < 6 * 4 - 1; i++) b[i] = (u8)s[i];
}

int nv50_native_ports(struct nv50_core *c, struct nv50_disp_ports_out *out)
{
    struct nv50_native *n;
    u32 i, h;
    int r;
    os_memset(out, 0, sizeof *out);
    if ((r = nv50_native_probe(c)) != NV50_OK) {
        /* failed this session after a good probe (an engine failure): the
         * ports are still known, the tab offers them for the next start */
        if (!c->native || !c->native->bios_ok || (!c->native->screens && !c->native->blind)) {
            out->state = c->native ? c->native->state : NV50_DISPS_FAILED;
            return r;
        }
    }
    n = c->native;
    out->state = n->state;
    out->screens = n->screens;
    out->blind = n->blind ? n->port[n->blind_port].id : 0u;
    out->sec_why = n->state == NV50_DISPS_UP ? n->sec_why : NV50_SEC_NOTSET;
    for (i = 0; i < NV50_NATIVE_PORTS; i++) {
        const struct nv50_port *p = &n->port[i];
        struct nv50_port_info *o = &out->port[i];
        o->screen = p->screen;
        o->edid = p->caps.valid ? 1u : 0u;
        o->head = ~0u;
        o->dcb_dac = p->dac_outp;
        o->dcb_tmds = p->tmds_outp;
        o->load = p->load;
        o->socket = p->socket;
        if (p->caps.preferred_valid) {
            o->pref_width = p->caps.dtd[0].hdisplay;
            o->pref_height = p->caps.dtd[0].vdisplay;
            o->pref_refresh = nv50_timing_hz(&p->caps.dtd[0]);
        }
        name_words(o->name, p->screen == NV50_SCREEN_NONE && !p->caps.valid ? "" : p->name);
    }
    for (h = 0; n->state == NV50_DISPS_UP && h < NV50_DISP_HEADS; h++) {
        const struct nv50_native_head *hd = &n->head[h];
        struct nv50_port_info *o;
        if (!hd->on) continue;
        o = &out->port[hd->port];
        o->head = h;
        o->width = hd->t.hdisplay;
        o->height = hd->t.vdisplay;
        o->refresh = nv50_timing_hz(&hd->t);
        o->scale = hd->scale;
        if (h == 0) out->primary = n->port[hd->port].id;
        else out->secondary = n->port[hd->port].id;
    }
    return NV50_OK;
}

void nv50_native_fini(struct nv50_core *c)
{
    struct nv50_native *n = c->native;
    if (!n) return;
    if (c->disp) os_warn("native: fini with the engine still up (the core's fini comes first)");
    n->lut = NULL;                      /* a kernel BO: nv50_core_fini freed it */
    n->curs_bo = NULL;                  /* the same */
    n->ident_bo[0] = n->ident_bo[1] = NULL;
    if (n->rom) os_free(n->rom);
    os_free(n);
    c->native = NULL;
}
