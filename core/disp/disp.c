/* SPDX-License-Identifier: MIT */
/*
 * disp.c - the display engine (disp.h): init/fini, interrupts, the
 * supervisor with the VBIOS IED scripts, IOR state/power/clock.
 *
 * Ports: nvkm/engine/disp/nv50.c (nv50_disp_oneinit, nv50_disp_init,
 * nv50_disp_fini, nv50_disp_intr, nv50_disp_intr_error, nv50_disp_super
 * and the 1.0/2.0/2.1/2.2/3.0 stages, nv50_disp_super_ied_on/off,
 * nv50_head_state, nv50_{dac,sor,pior}_state/power/clock,
 * nv50_head_rgclk), nvkm/engine/disp/base.c nvkm_disp_init (IOR power),
 * nvkm/engine/disp/outp.c nvkm_outp_init (the armed output from the
 * hardware) and nvkm_outp_route (arm = asy after a modeset). The g84 class
 * (g84.c) uses all of nv50's init, interrupt and supervisor code.
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Divergences (docs/history/plans/modeset-plan.md M3, section 4a):
 *  - nouveau runs the supervisor from a workqueue; here nv50_disp_intr
 *    only acks and records the stage, nv50_disp_super runs it when the
 *    caller polls: nv50_disp_super_poll from the waiters (nv50tool) or
 *    the VxD's timer/DPC (M7). The stages run with interrupts on (os_lock
 *    is cli in the VxD; the IED scripts take hundreds of ms); a busy flag
 *    keeps a re-entry out. The ISR logs nothing: it records, the poll
 *    reports (nv50_disp_log_isr).
 *  - A wait that times out or finds the channel errored, and the fini,
 *    poll once more on the way out and, when the channel is still busy
 *    with no supervisor request recorded (its interrupt lost), ack it
 *    without a stage, loudly, so no request ever stays pending (rnndb:
 *    "always ack ... Otherwise you get a nice lockup").
 *  - nv50_disp_fini deactivates the core channel (nv50_disp_core_fini)
 *    before the interrupts go off and the memory is freed, and a failed
 *    init unwinds through it.
 *  - The IOR counts come from 0x610184 as in nouveau, but when the VBIOS
 *    left it 0 the source register 0x614004 is read instead (the init
 *    copies it there anyway).
 *  - No DP, LVDS, TV: their supervisor branches log and skip.
 *  - Clone (M5): the supervisor stages run the scripts and clock of every
 *    IOR attached to the head, not the first one found (super_ior_next),
 *    so one head can drive a SOR and a DAC at once.
 */
#include "disp/disp.h"
#include "hw/nv50_regs.h"

#define NV50_PDISP_INTR_EN_1    0x0061002cu
#define NV50_PDISP_SUPERVISOR   0x00610030u
#define NV50_PDISP_ERR_ADDR(i)  (0x00610080u + (u32)(i) * 8u)
#define NV50_PDISP_ERR_DATA(i)  (0x00610084u + (u32)(i) * 8u)
#define NV50_PDISP_VBIOS_HANDOVER NV50_DISP_VBIOS_HANDOVER

struct nv50_disp_hooks nv50_disp_hooks;     /* zero: no hook */

static u32 ior_base(const struct nv50_ior *ior) { return ior->id * 0x800u; }   /* nv50_ior_base */

static int ffs32(u32 v)
{
    int i;
    if (!v) return 0;
    for (i = 0; i < 32; i++) if (v & (1u << i)) return i + 1;
    return 0;
}

/* ---------------------------------------------------------------- the time budget (G2, G3) */

nv_bool nv50_disp_attempt_begin(struct nv50_core *c, nv_bool fresh, const char *why)
{
    if (c->disp_att_open && !fresh) return NV_FALSE;
    c->disp_att_n++;
    c->disp_att_open = NV_TRUE;
    c->disp_att_spent = NV_FALSE;
    c->disp_att_timeouts = 0;
    c->disp_att_deadline_us = os_time_us() + (u64)NV50_DISP_ATTEMPT_MS * 1000ull;
    os_dbg("disp: attempt %u (%s): %u ms", c->disp_att_n, why, NV50_DISP_ATTEMPT_MS);
    return NV_TRUE;
}

void nv50_disp_attempt_end(struct nv50_core *c)
{
    if (c->disp_att_open && c->disp_att_timeouts)
        os_warn("disp: attempt %u ended after %u timeout(s)", c->disp_att_n, c->disp_att_timeouts);
    c->disp_att_open = NV_FALSE;
}

u32 nv50_disp_ms(struct nv50_core *c, u32 ms)
{
    u64 now, left;
    if (!c->disp_att_open) return ms;
    now = os_time_us();
    if (now >= c->disp_att_deadline_us) {
        if (!c->disp_att_spent) {
            c->disp_att_spent = NV_TRUE;
            os_err("disp: attempt %u: its %u ms are spent (%u timeout(s)): every wait is one read from here",
                   c->disp_att_n, NV50_DISP_ATTEMPT_MS, c->disp_att_timeouts);
        }
        return 0;
    }
    if (c->disp_att_timeouts && ms > NV50_DISP_LATE_MS) ms = NV50_DISP_LATE_MS;
    left = (c->disp_att_deadline_us - now) / 1000ull;
    if ((u64)ms > left) ms = (u32)left;
    return ms;
}

static nv_bool state_logged(struct nv50_core *c, const char *what)
{
    if (!c->disp_att_open || c->disp_att_logged != c->disp_att_n) return NV_FALSE;
    os_err("disp: %s: the PDISPLAY state is in the block above (attempt %u, %u timeout(s) in it)", what, c->disp_att_n,
           c->disp_att_timeouts);
    return NV_TRUE;
}

void nv50_disp_state_once(struct nv50_core *c, const char *why)
{
    if (state_logged(c, why)) return;
    nv50_disp_log_state(c, why);
    if (c->disp_att_open) c->disp_att_logged = c->disp_att_n;
}

void nv50_disp_timeout(struct nv50_core *c, const char *what)
{
    c->disp_att_timeouts++;
    nv50_disp_state_once(c, what);
}

/* ---------------------------------------------------------------- state readers */

/* nv50_head_state */
static void head_state(struct nv50_core *c, u32 id, nv_bool arm, struct nv50_head_state *s)
{
    u32 hoff = id * 0x540 + (arm ? 4 : 0), data;
    data = nv_rd32(c, 0x610ae8 + hoff);
    s->vblanke = (u16)(data >> 16);
    s->hblanke = (u16)data;
    data = nv_rd32(c, 0x610af0 + hoff);
    s->vblanks = (u16)(data >> 16);
    s->hblanks = (u16)data;
    data = nv_rd32(c, 0x610af8 + hoff);
    s->vtotal = (u16)(data >> 16);
    s->htotal = (u16)data;
    data = nv_rd32(c, 0x610b00 + hoff);
    s->vsynce = (u16)(data >> 16);
    s->hsynce = (u16)data;
    s->hz = (nv_rd32(c, 0x610ad0 + hoff) & 0x003fffff) * 1000;
}

/* nv50_dac_state / nv50_sor_state / nv50_pior_state: the *_SET_CONTROL mirror */
static void ior_state(struct nv50_core *c, struct nv50_ior *ior, nv_bool arm, struct nv50_ior_state *s)
{
    u32 coff = ior->id * 8 + (arm ? 4 : 0), ctrl, reg;
    switch (ior->type) {
    case NV50_IOR_DAC:  reg = 0x610b58; break;
    case NV50_IOR_SOR:  reg = 0x610b70; break;
    default:            reg = 0x610b80; break;
    }
    ctrl = nv_rd32(c, reg + coff);
    s->proto_evo = (ctrl & 0x00000f00) >> 8;
    s->proto = NV50_PROTO_UNKNOWN;
    s->rgdiv = 0;
    switch (ior->type) {
    case NV50_IOR_DAC:
        if (s->proto_evo == 0) s->proto = NV50_PROTO_CRT;
        break;
    case NV50_IOR_SOR:
        switch (s->proto_evo) {
        case 0: s->proto = NV50_PROTO_LVDS; s->link = 1; break;
        case 1: s->proto = NV50_PROTO_TMDS; s->link = 1; break;
        case 2: s->proto = NV50_PROTO_TMDS; s->link = 2; break;
        case 5: s->proto = NV50_PROTO_TMDS; s->link = 3; break;
        default: break;
        }
        break;
    default:
        s->rgdiv = 1;
        if (s->proto_evo == 0) s->proto = NV50_PROTO_TMDS;
        break;
    }
    s->head = ctrl & 0x00000003;
}

/* nv50_disp_super_1: every head and IOR, armed and assembly state */
void nv50_disp_read_state(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    u32 i;
    for (i = 0; i < NV50_DISP_HEADS; i++) {
        head_state(c, i, NV_TRUE, &d->head[i].arm);
        head_state(c, i, NV_FALSE, &d->head[i].asy);
    }
    for (i = 0; i < NV50_DISP_DACS; i++) if (d->dac[i].present) {
        ior_state(c, &d->dac[i], NV_TRUE, &d->dac[i].arm);
        ior_state(c, &d->dac[i], NV_FALSE, &d->dac[i].asy);
    }
    for (i = 0; i < NV50_DISP_PIORS; i++) if (d->pior[i].present) {
        ior_state(c, &d->pior[i], NV_TRUE, &d->pior[i].arm);
        ior_state(c, &d->pior[i], NV_FALSE, &d->pior[i].asy);
    }
    for (i = 0; i < NV50_DISP_SORS; i++) if (d->sor[i].present) {
        ior_state(c, &d->sor[i], NV_TRUE, &d->sor[i].arm);
        ior_state(c, &d->sor[i], NV_FALSE, &d->sor[i].asy);
    }
}

/* nvkm's disp->iors list order: DACs, PIORs, SORs (oneinit creation order) */
static struct nv50_ior *ior_nth(struct nv50_disp *d, u32 n)
{
    if (n < NV50_DISP_DACS) return &d->dac[n];
    n -= NV50_DISP_DACS;
    if (n < NV50_DISP_PIORS) return &d->pior[n];
    n -= NV50_DISP_PIORS;
    if (n < NV50_DISP_SORS) return &d->sor[n];
    return NULL;
}

static const char *ior_name(const struct nv50_ior *ior)
{
    static const char *dac[] = { "DAC0", "DAC1", "DAC2" };
    static const char *sor[] = { "SOR0", "SOR1" };
    static const char *pior[] = { "PIOR0", "PIOR1", "PIOR2" };
    switch (ior->type) {
    case NV50_IOR_DAC: return dac[ior->id];
    case NV50_IOR_SOR: return sor[ior->id];
    default: return pior[ior->id];
    }
}

/* nv50_disp_super_ior_asy / _arm, extended for clone mode (M5): nouveau
 * returns the first IOR whose state names the head (DRM never gives a
 * CRTC two encoders), so with a SOR and a DAC both owned by head 0 its
 * stages would run the DAC's scripts and clock only and the TMDS stays
 * dark. Here every IOR attached to the head gets its scripts and clock
 * (each *_SET_CONTROL's OWNER names the head on its own; nothing in the
 * hardware limits a head to one OR). `*n` is the iterator, 0 to start;
 * NULL when there are no more. */
static struct nv50_ior *super_ior_next(struct nv50_disp *d, u32 head, nv_bool arm, u32 *n)
{
    struct nv50_ior *ior;
    while ((ior = ior_nth(d, *n)) != NULL) {
        const struct nv50_ior_state *s = arm ? &ior->arm : &ior->asy;
        (*n)++;
        if (ior->present && (s->head & (1u << head))) {
            os_dbg("disp: head %u %s %s", head, arm ? "on" : "to", ior_name(ior));
            return ior;
        }
    }
    return NULL;
}

/* ---------------------------------------------------------------- IOR power and clocks */

/* nouveau: 2 s, silent, goes on; a timeout does not fail the init here
 * either, it only shortens the attempt's later waits (G3) */
static void power_wait(struct nv50_core *c, u32 reg, const char *what)
{
    u32 ms = nv50_disp_ms(c, 2000);
    if (nv50_wait_eq(c, reg, 0x80000000, 0, ms)) {
        os_err("disp: %s power: %06x = %08x still pending after %u ms", what, reg, nv_rd32(c, reg), ms);
        nv50_disp_timeout(c, "IOR power");
    }
}

/* nv50_dac_power, nv50_sor_power, nv50_pior_power */
void nv50_ior_power(struct nv50_core *c, struct nv50_ior *ior, nv_bool normal, nv_bool pu,
                    nv_bool data, nv_bool vsync, nv_bool hsync)
{
    const u32 off = ior_base(ior);
    const u32 shift = normal ? 0 : 16;
    u32 state, field, reg;

    switch (ior->type) {
    case NV50_IOR_DAC:
        reg = 0x61a004 + off;
        state = 0x80000000 | ((0x40u * !pu) | (0x10u * !data) | (0x04u * !vsync) | (0x01u * !hsync)) << shift;
        field = 0xc0000000 | (0x00000055u << shift);
        break;
    case NV50_IOR_SOR:
        reg = 0x61c004 + off;
        state = 0x80000000 | (0x00000001u * !!pu) << shift;
        field = 0x80000000 | (0x00000001u << shift);
        break;
    default:
        reg = 0x61e004 + off;
        state = 0x80000000 | (0x00000001u * !!pu) << shift;
        field = 0x80000000 | (0x00000101u << shift);
        break;
    }
    NV_SRC("engine/disp/nv50.c nv50_{dac,sor,pior}_power");
    power_wait(c, reg, ior_name(ior));
    nv_mask(c, reg, field, state);
    power_wait(c, reg, ior_name(ior));
    if (ior->type == NV50_IOR_SOR) {
        NV_SRC("engine/disp/nv50.c:224-227 nv50_sor_power 0x61c030");
        u32 ms = nv50_disp_ms(c, 2000);
        if (nv50_wait_eq(c, 0x61c030 + off, 0x10000000, 0, ms)) {
            os_err("disp: %s: 0x61c030 = %08x bit 28 still set after %u ms", ior_name(ior), nv_rd32(c, 0x61c030 + off), ms);
            nv50_disp_timeout(c, "SOR power");
        }
    }
}

/* nv50_sor_clock: div = (link == 3) */
void nv50_sor_clock(struct nv50_core *c, u32 sor, u32 link)
{
    const u32 div = (link == 3) ? 1 : 0;
    NV_SRC("engine/disp/nv50.c:200 nv50_sor_clock");
    nv_mask(c, 0x614300 + sor * 0x800, 0x00000707, (div << 8) | div);
}

/* nv50_head_rgclk */
void nv50_head_rgclk(struct nv50_core *c, u32 head, u32 div)
{
    NV_SRC("engine/disp/nv50.c:381 nv50_head_rgclk");
    nv_mask(c, 0x614200 + head * 0x800, 0x0000000f, div);
}

static void ior_clock(struct nv50_core *c, struct nv50_ior *ior)
{
    switch (ior->type) {
    case NV50_IOR_DAC:
        NV_SRC("engine/disp/nv50.c:265 nv50_dac_clock");
        nv_mask(c, 0x614280 + ior_base(ior), 0x07070707, 0x00000000);
        break;
    case NV50_IOR_SOR:
        nv50_sor_clock(c, ior->id, ior->asy.link);
        break;
    default:
        NV_SRC("engine/disp/nv50.c:52 nv50_pior_clock");
        nv_mask(c, 0x614380 + ior_base(ior), 0x00000707, 0x00000001);
        break;
    }
}

/* nv50_dac_sense: the DAC's "not attached" power state goes to pu with
 * data/syncs off, the load test register 0x61a00c gets the test value
 * (0x100000 | loadval), ~9.5 ms later it reads back (bit 31: done, bits
 * 29:27: which of R/G/B saw a load), then the test is cleared and the
 * not-attached state is powered off again (nouveau leaves it there: the
 * card showed 0x10550000 for every DAC after nouveau, 2026-11-08). */
int nv50_dac_sense(struct nv50_core *c, u32 dac, u32 loadval)
{
    struct nv50_ior local, *ior;
    const u32 doff = dac * 0x800u;
    u32 v;
    if (dac >= NV50_DISP_DACS) return -1;
    if (c->disp && c->disp->dac[dac].present) {
        ior = &c->disp->dac[dac];
    } else {
        os_memset(&local, 0, sizeof local);
        local.type = NV50_IOR_DAC;
        local.id = dac;
        local.present = NV_TRUE;
        ior = &local;
    }
    NV_SRC("engine/disp/nv50.c:284-301 nv50_dac_sense");
    nv50_ior_power(c, ior, NV_FALSE, NV_TRUE, NV_FALSE, NV_FALSE, NV_FALSE);
    nv_wr32(c, 0x61a00c + doff, 0x00100000 | (loadval & 0x000fffff));
    os_sleep_us(9500);
    v = nv_rd32(c, 0x61a00c + doff);            /* nvkm_mask(.., 0xffffffff, 0) returns the old value */
    nv_wr32(c, 0x61a00c + doff, 0x00000000);
    nv50_ior_power(c, ior, NV_FALSE, NV_FALSE, NV_FALSE, NV_FALSE, NV_FALSE);
    os_info("disp: DAC%u load detect with %u: 0x61a00c read %08x -> %s", dac, loadval, v,
            !(v & 0x80000000) ? "no result (bit 31 clear)" : (v & 0x38000000) ? "load seen" : "no load");
    if (!(v & 0x80000000)) return -1;
    return (int)((v & 0x38000000) >> 27);
}

/* ---------------------------------------------------------------- IED scripts */

/* nv50_disp_super_iedt: the output's display script table entry for this
 * head/link/OR: mask = 0x0100 << head | ffs(link) << 6 | or */
static u32 super_iedt(struct nv50_core *c, u32 head, u32 outp, u8 *ver, u8 *hdr, u8 *cnt, u8 *len,
                      struct nv50_bios_outp *iedt)
{
    struct nv50_disp *d = c->disp;
    const struct nv50_dcb_output *o = &d->outp[outp];
    const u16 l = (u16)ffs32(o->link);
    const u16 t = o->hasht;
    const u16 m = (u16)((0x0100u << head) | (l << 6) | o->or_);
    u32 data;
    if (!d->bios) {
        os_err("disp: no VBIOS image: cannot run the display scripts for dcb %u", outp);
        return 0;
    }
    data = nv50_bios_outp_match(d->bios, t, m, ver, hdr, cnt, len, iedt);
    if (!data) os_warn("disp: dcb %u: missing IEDT for %04x:%04x", outp, t, m);
    return data;
}

static void run_script(struct nv50_core *c, u32 offset, u32 outp, int or_, int link, int head, const char *what)
{
    struct nv50_disp *d = c->disp;
    struct nv50_bios_init init;
    int r;
    if (!offset) {
        os_dbg("disp: dcb %u %s: no script", outp, what);
        return;
    }
    nv50_bios_init_setup(&init, d->bios, c, offset, NV_TRUE);
    init.outp = &d->outp[outp];
    init.or_ = or_;
    init.link = link;
    init.head = head;
    r = nv50_bios_exec(&init);
    os_info("disp: dcb %u %s script 0x%04x (or %d link %d head %d): %u opcodes, %u writes%s", outp, what, offset,
            or_, link, head, init.ops, init.writes,
            r == NV50_ERR_HW ? ", STOPPED (the script budget)" : r ? ", FAILED (refused opcode)" : "");
}

/* nv50_disp_super_ied_on: the OnInt[23] script for the current frequency */
static void super_ied_on(struct nv50_core *c, u32 head, struct nv50_ior *ior, int id, u32 khz)
{
    struct nv50_disp *d = c->disp;
    struct nv50_bios_ocfg iedtrs;
    struct nv50_bios_outp iedt;
    u8 ver, hdr, cnt, len, flags = 0x00;
    u32 data;

    if (ior->asy.outp < 0) {
        os_dbg("disp: %s: nothing to attach", ior_name(ior));
        return;
    }
    data = super_iedt(c, head, (u32)ior->asy.outp, &ver, &hdr, &cnt, &len, &iedt);
    if (!data) return;

    if (ior->type == NV50_IOR_SOR) {
        if (ior->asy.proto == NV50_PROTO_LVDS && ior->asy.depth == 24) flags |= 0x02;
        if (ior->asy.link == 3) flags |= 0x01;
    }
    data = nv50_bios_ocfg_match(d->bios, data, (u8)ior->asy.proto_evo, flags, &ver, &hdr, &cnt, &len, &iedtrs);
    if (!data) {
        os_warn("disp: dcb %d: missing IEDT RS for %02x:%02x", ior->asy.outp, ior->asy.proto_evo, flags);
        return;
    }
    data = nv50_bios_oclk_match(d->bios, iedtrs.clkcmp[id], khz);
    if (!data) {
        /* nouveau: OUTP_DBG. This ROM's TMDS entries have no OnInt3 clock
         * compare table (clkcmp[1] = 0), so stage 3.0 runs no script. */
        os_info("disp: dcb %d: missing IEDT RSS %d for %02x:%02x %u khz (clkcmp %04x %04x)", ior->asy.outp, id,
                ior->asy.proto_evo, flags, khz, iedtrs.clkcmp[0], iedtrs.clkcmp[1]);
        return;
    }
    run_script(c, data, (u32)ior->asy.outp, (int)ior->id, (int)ior->asy.link, (int)head, id ? "OnInt3" : "OnInt2");
}

/* nv50_disp_super_ied_off: OffInt[12] of the armed output */
static void super_ied_off(struct nv50_core *c, u32 head, struct nv50_ior *ior, int id)
{
    struct nv50_bios_outp iedt;
    u8 ver, hdr, cnt, len;
    u32 data;
    if (ior->arm.outp < 0) {
        os_dbg("disp: %s: nothing attached", ior_name(ior));
        return;
    }
    data = super_iedt(c, head, (u32)ior->arm.outp, &ver, &hdr, &cnt, &len, &iedt);
    if (!data) return;
    run_script(c, iedt.script[id], (u32)ior->arm.outp, (int)ior->id, (int)ior->arm.link, (int)head,
               id == 1 ? "OffInt1" : "OffInt2");
}

/* ---------------------------------------------------------------- supervisor stages */

static void super_1_0(struct nv50_core *c, u32 head)
{
    struct nv50_ior *ior;
    u32 n = 0, k = 0;
    os_dbg("disp: head %u supervisor 1.0", head);
    while ((ior = super_ior_next(c->disp, head, NV_TRUE, &n)) != NULL) { super_ied_off(c, head, ior, 1); k++; }
    if (!k) os_dbg("disp: head %u nothing attached", head);
}

static void super_2_0(struct nv50_core *c, u32 head)
{
    struct nv50_ior *ior;
    u32 n = 0, k = 0;
    os_dbg("disp: head %u supervisor 2.0", head);
    while ((ior = super_ior_next(c->disp, head, NV_TRUE, &n)) != NULL) { super_ied_off(c, head, ior, 2); k++; }
    if (!k) os_dbg("disp: head %u nothing attached", head);
}

static void super_2_1(struct nv50_core *c, u32 head)
{
    struct nv50_disp *d = c->disp;
    const u32 khz = d->head[head].asy.hz / 1000;
    os_dbg("disp: head %u supervisor 2.1 - %u khz", head, khz);
    if (!khz) return;
    if (!d->bios) {
        os_err("disp: head %u: no VBIOS image: cannot program VPLL%u for %u kHz", head, head, khz);
        return;
    }
    if (nv50_devinit_pll_set(c, d->bios, NV50_PLL_VPLL0 + head, khz))
        os_err("disp: head %u: VPLL%u for %u kHz FAILED", head, head, khz);
}

/* nv50_disp_super_2_2 for every IOR the head drives: OnInt2 script and OR
 * clock each; the RG clock divider once (nouveau takes it from the one
 * IOR; a DAC and a SOR both ask 0, a PIOR 1, so the largest wins) */
static void super_2_2(struct nv50_core *c, u32 head)
{
    struct nv50_disp *d = c->disp;
    const u32 khz = d->head[head].asy.hz / 1000;
    struct nv50_ior *ior;
    u32 n = 0, k = 0, rgdiv = 0;
    os_dbg("disp: head %u supervisor 2.2", head);
    while ((ior = super_ior_next(d, head, NV_FALSE, &n)) != NULL) {
        if (ior->type == NV50_IOR_SOR && ior->asy.proto == NV50_PROTO_LVDS)
            os_warn("disp: LVDS depth/link override not ported (no LVDS on this board)");
        super_ied_on(c, head, ior, 0, khz);
        if (ior->asy.rgdiv > rgdiv) rgdiv = ior->asy.rgdiv;
        if (!k) nv50_head_rgclk(c, head, ior->asy.rgdiv);
        if (ior->type == NV50_IOR_SOR && ior->asy.proto == NV50_PROTO_DP)
            os_err("disp: DP link configuration not ported");
        ior_clock(c, ior);
        k++;
    }
    if (!k) { os_dbg("disp: head %u nothing to attach", head); return; }
    if (k > 1) {
        nv50_head_rgclk(c, head, rgdiv);
        os_info("disp: head %u drives %u ORs (clone): scripts and clocks run for each", head, k);
    }
}

static void super_3_0(struct nv50_core *c, u32 head)
{
    struct nv50_ior *ior;
    u32 n = 0, k = 0;
    os_dbg("disp: head %u supervisor 3.0", head);
    while ((ior = super_ior_next(c->disp, head, NV_FALSE, &n)) != NULL) {
        super_ied_on(c, head, ior, 1, c->disp->head[head].asy.hz / 1000);
        k++;
    }
    if (!k) os_dbg("disp: head %u nothing to attach", head);
}

/* nv50_disp_super. The pending bits are claimed under os_lock (the ISR
 * writes them); the stages run outside it. */
u32 nv50_disp_super(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    u32 pending, super, h;

    if (!d) return 0;
    os_lock();
    if (d->super_busy || !d->super_pending || d->released) {
        os_unlock();
        return 0;
    }
    pending = d->super_pending;
    d->super_pending = 0;
    d->super_busy = 1;
    os_unlock();

    if (nv50_disp_hooks.skip_super) {
        nv50_disp_hooks.skip_super--;
        os_warn("disp: TEST HOOK: supervisor request %02x dropped, not run, not acked (a lost interrupt)", pending);
        d->super_busy = 0;
        return 0;
    }

    super = nv_rd32(c, NV50_PDISP_SUPERVISOR);
    os_info("disp: supervisor %08x %08x [+%llu ms after the UPDATE]", pending, super,
            (unsigned long long)((os_time_us() - d->update_us) / 1000));

    if (pending & 0x00000010) {
        if (c->debug) nv50_disp_log_mthd(c);
        nv50_disp_read_state(c);
        for (h = 0; h < NV50_DISP_HEADS; h++) {
            if (!(super & (0x00000020u << h))) continue;
            if (!(super & (0x00000080u << h))) continue;
            super_1_0(c, h);
        }
    } else if (pending & 0x00000020) {
        for (h = 0; h < NV50_DISP_HEADS; h++)
            if (super & (0x00000080u << h)) super_2_0(c, h);
        for (h = 0; h < NV50_DISP_HEADS; h++)
            if (super & (0x00000200u << h)) super_2_1(c, h);
        for (h = 0; h < NV50_DISP_HEADS; h++)
            if (super & (0x00000080u << h)) super_2_2(c, h);
    } else if (pending & 0x00000040) {
        for (h = 0; h < NV50_DISP_HEADS; h++)
            if (super & (0x00000080u << h)) super_3_0(c, h);
    }

    NV_SRC("engine/disp/nv50.c:1414 nv50_disp_super ack");
    nv_wr32(c, NV50_PDISP_SUPERVISOR, NV50_DISP_SUPER_ACK);
    d->super_run++;
    d->super_busy = 0;
    return pending;
}

/* The check is under os_lock so the ISR cannot be half way through
 * recording the request. */
nv_bool nv50_disp_super_recover(struct nv50_core *c, const char *why)
{
    struct nv50_disp *d = c->disp;
    u32 super, intr1, ctrl;
    nv_bool lost;

    if (!d || d->released) return NV_FALSE;
    os_lock();
    super = nv_rd32(c, NV50_PDISP_SUPERVISOR);
    intr1 = nv_rd32(c, NV_PDISPLAY_INTR_1);
    ctrl = nv_rd32(c, 0x610200);
    lost = (ctrl & NV50_DISP_CHAN_BUSY) && !(intr1 & 0x00000070) && !d->super_pending && !d->super_busy;
    os_unlock();
    if (!lost) return NV_FALSE;
    if (super & NV50_DISP_SUPER_ACK) {
        /* an ack written with no request outstanding stays latched here
         * (0x800002b0 on the card after a forced ack at the wrong moment,
         * the channel busy for good, 2026-11-08): another one cannot help */
        os_err("disp: %s: the core channel is busy (0x610200 = %08x) with an ack already latched in 0x610030 (%08x): "
               "not acking again; the engine is stuck until a deactivation", why, ctrl, super);
        return NV_FALSE;
    }
    os_err("disp: %s: the core channel is busy (0x610200 = %08x, 0x610030 = %08x) with no supervisor request recorded: "
           "its interrupt was lost; acked without a stage", why, ctrl, super);
    nv50_disp_state_once(c, "lost supervisor request");
    NV_SRC("engine/disp/nv50.c:1414 nv50_disp_super ack (ours: a lost request)");
    nv_wr32(c, NV50_PDISP_SUPERVISOR, NV50_DISP_SUPER_ACK);
    d->super_forced++;
    return NV_TRUE;
}

u32 nv50_disp_super_poll(struct nv50_core *c)
{
    if (!c->disp || c->disp->released) return 0;
    if (!c->have_irq) nv50_intr(c);
    nv50_disp_log_isr(c);
    return nv50_disp_super(c);
}

void nv50_disp_watch(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    u32 ctrl, intr1;
    nv_bool own;

    if (!d || d->released || !d->init_done) return;
    ctrl = nv_rd32(c, 0x610200);
    intr1 = nv_rd32(c, NV_PDISPLAY_INTR_1);
    /* the VBIOS has taken EVO for an INT 10h (a full-screen DOS box: its
     * mode set comes before our release, the test PC 2026-11-15): its channel and
     * its requests are not ours to ack */
    if ((nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER) & 0x00000002) || (d->intr1_unknown & 0x00000100) || (intr1 & 0x00000100))
        ctrl = 0;
    if (!(ctrl & NV50_DISP_CHAN_BUSY) || d->super_pending || d->super_busy || (intr1 & 0x00000070) ||
        d->super_seen != d->watch_seen) {
        d->watch_ticks = 0;
        d->watch_seen = d->super_seen;
        d->watch_fired = NV_FALSE;
        return;
    }
    if (d->watch_fired || ++d->watch_ticks < NV50_DISP_WATCH_TICKS) return;
    d->watch_fired = NV_TRUE;
    own = nv50_disp_attempt_begin(c, NV_FALSE, "tick watch");
    os_err("disp: tick: the core channel has been busy (0x610200 = %08x, 0x610030 = %08x) for %u ticks with no supervisor "
           "request recorded or raised", ctrl, nv_rd32(c, NV50_PDISP_SUPERVISOR), d->watch_ticks);
    nv50_disp_timeout(c, "tick watch");
    if (!nv50_disp_super_recover(c, "tick"))
        os_err("disp: tick: no ack written (see above); the channel stays busy until the next mode set's recovery");
    if (own) nv50_disp_attempt_end(c);
}

int nv50_disp_wait(struct nv50_core *c, nv50_disp_done_fn done, void *ctx, u32 ms)
{
    u64 start = os_time_us();
    u32 polls = 0;
    const char *fail = NULL;
    ms = nv50_disp_ms(c, ms);
    for (;;) {
        nv50_disp_super_poll(c);
        if (done(c, ctx)) return 0;
        if (c->disp->core.errored) {
            os_err("disp: wait abandoned: the core channel errored");
            fail = "wait, channel errored";
            break;
        }
        if (os_time_us() - start > (u64)ms * 1000ull) {
            os_err("disp: wait timed out after %u ms", ms);
            fail = "wait timeout";
            break;
        }
        os_sleep_us(polls++ < 1000 ? 10 : 200);
    }
    nv50_disp_timeout(c, fail);
    /* nothing may stay pending behind an errored exit: one more poll (a
     * stage recorded meanwhile runs), then a lost request is acked */
    if (!nv50_disp_super_poll(c)) nv50_disp_super_recover(c, fail);
    return -1;
}

/* ---------------------------------------------------------------- interrupts */

static const struct nv50_enum intr_error_type[] = {
    { 0, "NONE", NULL }, { 1, "PUSHBUFFER_ERR", NULL }, { 2, "TRAP", NULL }, { 3, "RESERVED_METHOD", NULL },
    { 4, "INVALID_ARG", NULL }, { 5, "INVALID_STATE", NULL }, { 7, "UNRESOLVABLE_HANDLE", NULL }, { 0, NULL, NULL }
};

/* nv50_disp_intr_error, split: the ISR acks and records, the poll decodes */
static void intr_error(struct nv50_core *c, u32 chid)
{
    struct nv50_disp *d = c->disp;
    u32 data = nv_rd32(c, NV50_PDISP_ERR_DATA(chid));
    u32 addr = nv_rd32(c, NV50_PDISP_ERR_ADDR(chid));

    NV_SRC("engine/disp/nv50.c:1466-1467 nv50_disp_intr_error ack");
    nv_wr32(c, NV_PDISPLAY_INTR_0, 0x00010000u << chid);
    /* The per-channel record and its ack exist for the DMA channels
     * (nouveau indexes 0x610080 + chid * 8 for chids 0-4; rnndb names one
     * TRAPPED_ADDR/DATA pair). For the PIO channels (bits 21-24: rnndb
     * FIFO_ERR_OVPOS_0/1, FIFO_ERR_CURSOR_0/1; nouveau's loop stops at bit
     * 20) the words at that index are read for the log but no ack is
     * written to an address nothing documents (ours, M8). */
    if (chid <= 4) nv_wr32(c, NV50_PDISP_ERR_ADDR(chid), 0x90000000);
    if (chid == 0) {
        d->core.err_addr = addr;
        d->core.err_data = data;
        d->core.errored = 1;
    } else if (chid == NV50_DISP_CURS_CHID || chid == NV50_DISP_CURS_CHID + 1) {
        struct nv50_evo_curs *k = chid == NV50_DISP_CURS_CHID ? &d->curs : &d->curs1;
        k->err_addr = addr;             /* a cursor channel (M8): recorded, not fatal (positions only) */
        k->err_data = data;
        k->errored++;
    }
    d->errors++;
}

void nv50_disp_log_isr(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    u32 n;
    if (!d) return;
    if (d->errors != d->errors_logged) {
        u32 addr = d->core.err_addr, data = d->core.err_data;
        u32 code = (addr & 0x00ff0000) >> 16;
        u32 type = (addr & 0x00007000) >> 12;
        u32 mthd = (addr & 0x00000ffc);
        const struct nv50_enum *et = nv50_enum_find(intr_error_type, type);
        n = d->errors;
        os_err("disp: ERROR %u [%s] %02x chid 0 mthd %04x data %08x (%u error interrupt%s since the last report%s)", type,
               et ? et->name : "", code, mthd, data, n - d->errors_logged, n - d->errors_logged == 1 ? "" : "s",
               d->core.errored ? "; the core channel is errored" : "");
        if (mthd == 0x0080) nv50_disp_log_mthd(c);
        if (d->curs.errored)
            os_err("disp: ...of which %u on head 0's cursor channel (chid 7): last addr %08x data %08x", d->curs.errored,
                   d->curs.err_addr, d->curs.err_data);
        if (d->curs1.errored)
            os_err("disp: ...of which %u on head 1's cursor channel (chid 8): last addr %08x data %08x", d->curs1.errored,
                   d->curs1.err_addr, d->curs1.err_data);
        d->errors_logged = n;
    }
    n = d->intr1_unknown_n + d->intr0_unknown_n;
    if (n != d->intr_logged_n) {
        /* INTR_1 bit 8 alone is the VBIOS taking EVO for an INT 10h mode
         * set: expected at every switch to a full-screen DOS box, where it
         * comes about 100 ms before MODE_RELEASE (the test PC, 2026-11-15); the
         * release and the next init handle it. Anything else is ours to
         * look at. */
        if (d->intr1_unknown == 0x00000100 && !d->intr0_unknown)
            os_info("disp: the VBIOS took EVO (INTR_1 bit 8, an INT 10h mode set: a full-screen DOS box?): %u interrupt%s "
                    "(%u in all, masked %08x)", n - d->intr_logged_n, n - d->intr_logged_n == 1 ? "" : "s",
                    d->intr1_unknown_n, d->intr1_masked);
        else
            os_err("disp: %u interrupt%s with bits we do not handle: INTR_1 %08x (%u, masked %08x), INTR_0 %08x (%u, masked %08x)%s",
                   n - d->intr_logged_n, n - d->intr_logged_n == 1 ? "" : "s", d->intr1_unknown, d->intr1_unknown_n,
                   d->intr1_masked, d->intr0_unknown, d->intr0_unknown_n, d->intr0_masked,
                   (d->intr1_unknown & 0x100) ? "; bit 8 is the VBIOS handover (nv50_disp_init)" : "");
        d->intr_logged_n = n;
    }
}

void nv50_disp_log_storm(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    os_err("disp: storm: INTR_0 %08x INTR_1 %08x INTR_EN_0 %08x INTR_EN_1 %08x SUPERVISOR %08x core 0x610200 %08x "
           "0x6194e8 %08x; engine %s", nv_rd32(c, NV_PDISPLAY_INTR_0), nv_rd32(c, NV_PDISPLAY_INTR_1),
           nv_rd32(c, NV_PDISPLAY_INTR_EN_0), nv_rd32(c, NV50_PDISP_INTR_EN_1), nv_rd32(c, NV50_PDISP_SUPERVISOR),
           nv_rd32(c, 0x610200), nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER),
           !d ? "not ours (c->disp NULL: released for the VBIOS or never taken)" : d->released ? "released to the VBIOS" : "up");
    if (d && d->stick_bits) {
        os_err("disp: storm: TEST HOOK stick_intr held INTR_1 %02x for %u passes; let go, the poll takes it from now on",
               d->stick_bits, d->stick_passes);
        d->stick_bits = 0;
    }
}

/* nv50_disp_intr, with the supervisor work left for nv50_disp_super and
 * the logging for nv50_disp_log_isr */
void nv50_disp_intr(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    u32 intr0, intr1, unknown;

    if (!d) return;
    if (d->released) {
        /* Released for the VBIOS (M7): nothing of the engine's is ours to
         * ack (it polls INTR_1 bit 8 for its own handover, and acking it
         * from here is what wedged the latched-ack path). The VBIOS may
         * have enabled interrupts for its INT 10h: ours go off again so
         * the PMC line drops; counted, reported by the fini's log line. */
        nv_wr32(c, NV50_PDISP_INTR_EN_1, 0x00000000);
        nv_wr32(c, NV_PDISPLAY_INTR_EN_0, 0x00000000);
        d->released_intr++;
        return;
    }
    intr0 = nv_rd32(c, NV_PDISPLAY_INTR_0);
    intr1 = nv_rd32(c, NV_PDISPLAY_INTR_1);

    while (intr0 & 0x01ff0000) {        /* nouveau: 0x001f0000, the DMA channels; ours adds the PIO channels' bits 21-24 (intr_error) */
        u32 chid = (u32)ffs32(intr0 & 0x01ff0000) - 1 - 16;
        intr_error(c, chid);
        intr0 &= ~(0x00010000u << chid);
    }
    while (intr0 & 0x0000001f) {
        /* channel "awaken" events: nouveau's uevent; nothing listens here,
         * so ack as nv50_disp_chan_uevent_fini does (ours) */
        u32 chid = (u32)ffs32(intr0 & 0x0000001f) - 1;
        nv_wr32(c, NV_PDISPLAY_INTR_0, 0x00000001u << chid);
        intr0 &= ~(0x00000001u << chid);
    }
    if (intr1 & 0x00000004) {
        d->vblank[0]++;
        nv_wr32(c, NV_PDISPLAY_INTR_1, 0x00000004);
    }
    if (intr1 & 0x00000008) {
        d->vblank[1]++;
        nv_wr32(c, NV_PDISPLAY_INTR_1, 0x00000008);
    }
    if (intr1 & 0x00000070) {
        u32 bits = intr1 & 0x00000070;
        if (nv50_disp_hooks.stick_intr && !d->stick_bits) {
            /* TEST HOOK (DispTest kind 5): this request is "handled"
             * without its ack, so the line stays asserted until the storm
             * guard lets it go (nv50_disp_log_storm) */
            nv50_disp_hooks.stick_intr--;
            d->stick_bits = bits;
        }
        if (bits & d->stick_bits) d->stick_passes++;
        bits &= ~d->stick_bits;
        if (bits) {
            d->super_pending = bits;
            d->super_seen++;
            NV_SRC("engine/disp/nv50.c:1499-1502 nv50_disp_intr supervisor ack");
            nv_wr32(c, NV_PDISPLAY_INTR_1, d->super_pending);
        }
    }
    /* Ours: anything else (bit 8: the VBIOS took EVO for an INT 10h mode
     * set, recorded in intr1_unknown for the fini and the next init; bit 9;
     * bits 0x370 never enables) is acked so the PMC line drops, and counted
     * for nv50_disp_log_isr. Not masked, as in nouveau, unless it storms. */
    unknown = intr1 & ~0x0000007cu;
    if (unknown) {
        nv_wr32(c, NV_PDISPLAY_INTR_1, unknown);
        d->intr1_unknown |= unknown;
        if (++d->intr1_unknown_n >= NV50_DISP_INTR_STORM && !(d->intr1_masked & unknown)) {
            nv_mask(c, NV50_PDISP_INTR_EN_1, unknown, 0);
            d->intr1_masked |= unknown;
        }
    }
    unknown = intr0 & ~0x01ff001fu;
    if (unknown) {
        nv_wr32(c, NV_PDISPLAY_INTR_0, unknown);
        d->intr0_unknown |= unknown;
        if (++d->intr0_unknown_n >= NV50_DISP_INTR_STORM && !(d->intr0_masked & unknown)) {
            nv_mask(c, NV_PDISPLAY_INTR_EN_0, unknown, 0);
            d->intr0_masked |= unknown;
        }
    }
}

/* ---------------------------------------------------------------- init / fini */

/* nvkm_outp_init -> nvkm_outp_init_route (ours, by DCB type and OR mask):
 * an IOR the hardware shows attached to a head with a protocol matching a
 * DCB output on that OR has that output armed. */
static void route_from_hw(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    struct nv50_ior *ior;
    u32 n, i;
    for (n = 0; (ior = ior_nth(d, n)) != NULL; n++) {
        ior->arm.outp = ior->asy.outp = -1;
        if (!ior->present || !ior->arm.head) continue;
        for (i = 0; i < NV50_DISP_OUTPS; i++) {
            const struct nv50_dcb_output *o = &d->outp[i];
            nv_bool match;
            if (!d->outp_valid[i] || !(o->or_ & (1u << ior->id))) continue;
            switch (o->type) {
            case NV50_DCB_OUTPUT_ANALOG: match = ior->type == NV50_IOR_DAC && ior->arm.proto == NV50_PROTO_CRT; break;
            case NV50_DCB_OUTPUT_TMDS:   match = ior->type != NV50_IOR_DAC && ior->arm.proto == NV50_PROTO_TMDS; break;
            case NV50_DCB_OUTPUT_LVDS:   match = ior->type == NV50_IOR_SOR && ior->arm.proto == NV50_PROTO_LVDS; break;
            default: match = NV_FALSE; break;
            }
            if (match) {
                ior->arm.outp = (int)i;
                os_info("disp: %s drives dcb %u (heads %x, proto %u) at takeover", ior_name(ior), i, ior->arm.head,
                        ior->arm.proto_evo);
                break;
            }
        }
    }
}

/* nv50_disp_init: the register side */
static int init_regs(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    u32 tmp, i;

    /* The below segments of code copying values from one register to
     * another appear to inform EVO of the display capabilities or
     * something similar.  NFI what the 0x614004 caps are for.. */
    NV_SRC("engine/disp/nv50.c:1548-1549 nv50_disp_init caps");
    tmp = nv_rd32(c, 0x614004);
    nv_wr32(c, 0x610184, tmp);
    for (i = 0; i < NV50_DISP_HEADS; i++) {
        NV_SRC("engine/disp/nv50.c:1553-1560 nv50_disp_init head caps");
        tmp = nv_rd32(c, 0x616100 + i * 0x800); nv_wr32(c, 0x610190 + i * 0x10, tmp);
        tmp = nv_rd32(c, 0x616104 + i * 0x800); nv_wr32(c, 0x610194 + i * 0x10, tmp);
        tmp = nv_rd32(c, 0x616108 + i * 0x800); nv_wr32(c, 0x610198 + i * 0x10, tmp);
        tmp = nv_rd32(c, 0x61610c + i * 0x800); nv_wr32(c, 0x61019c + i * 0x10, tmp);
    }
    for (i = 0; i < NV50_DISP_DACS; i++) {       /* disp->dac.nr = 3 */
        NV_SRC("engine/disp/nv50.c:1564-1566 nv50_disp_init DAC caps");
        tmp = nv_rd32(c, 0x61a000 + i * 0x800); nv_wr32(c, 0x6101d0 + i * 0x04, tmp);
    }
    for (i = 0; i < NV50_DISP_SORS; i++) {
        NV_SRC("engine/disp/nv50.c:1570-1572 nv50_disp_init SOR caps");
        tmp = nv_rd32(c, 0x61c000 + i * 0x800); nv_wr32(c, 0x6101e0 + i * 0x04, tmp);
    }
    for (i = 0; i < NV50_DISP_PIORS; i++) {
        NV_SRC("engine/disp/nv50.c:1576-1578 nv50_disp_init PIOR caps");
        tmp = nv_rd32(c, 0x61e000 + i * 0x800); nv_wr32(c, 0x6101f0 + i * 0x04, tmp);
    }

    /* steal display away from vbios, or something like that. In the VM
     * with the desktop up on a VBE mode (2026-11-08, QEMU xp): INTR_1 bit
     * 8 set, 0x6194e8 = 0x803, 0x610010 = 1, 0x610200 = 0x48070008, both
     * SORs armed (0x610b70/74 = 0x101), head 0 at CEA 1080p: this path
     * runs on the first native init in the VxD. Recorded for the release
     * (nv50_native_release hands the registers back). */
    tmp = nv_rd32(c, NV_PDISPLAY_INTR_1);
    d->vbios_610010 = nv_rd32(c, 0x610010);
    os_info("disp: takeover: INTR_1 %08x, 0x6194e8 %08x, 0x610010 %08x, core 0x610200 %08x, SOR %08x %08x%s", tmp,
            nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER), d->vbios_610010, nv_rd32(c, 0x610200), nv_rd32(c, 0x610b70),
            nv_rd32(c, 0x610b74),
            ((tmp & 0x100) || (nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER) & 2)) ? ": the VBIOS owns EVO, handshake" : "");
    /* nouveau looks at INTR_1 bit 8 only. After a full-screen DOS box the
     * VBIOS holds EVO (0x6194e8 bit 1 set) while bit 8 has long been
     * acknowledged by our interrupt handler; initialising over that
     * channel left the notifier dead (VM trace 2026-11-08). The hardware
     * clears bit 1 itself once bit 0 is cleared (3 us at the first boot),
     * so the handshake also runs on bit 1. */
    if ((tmp & 0x00000100) || (nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER) & 0x00000002)) {
        u64 t0 = os_time_us();
        u32 ms;
        d->vbios_handover = NV_TRUE;
        NV_SRC("engine/disp/nv50.c:1582-1588 nv50_disp_init steal from vbios");
        nv_wr32(c, NV_PDISPLAY_INTR_1, 0x00000100);
        nv_mask(c, NV50_PDISP_VBIOS_HANDOVER, 0x00000001, 0x00000000);
        ms = nv50_disp_ms(c, 2000);
        if (nv50_wait_eq(c, NV50_PDISP_VBIOS_HANDOVER, 0x00000002, 0, ms)) {
            os_err("disp: VBIOS handover: 0x6194e8 = %08x bit 1 still set after %u ms", nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER),
                   ms);
            nv50_disp_timeout(c, "vbios handover");
            /* ours (nouveau returns -EBUSY and leaves bit 0 clear): the one
             * write the init made goes back; the engine is still the
             * VBIOS's (the plan's E8 and give-up A) */
            nv_mask(c, NV50_PDISP_VBIOS_HANDOVER, 0x00000001, 0x00000001);
            os_err("disp: VBIOS handover: not answered; 0x6194e8 bit 0 set again (%08x), the engine left to the VBIOS",
                   nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER));
            return NV50_ERR_BUSY;
        }
        os_info("disp: VBIOS handover done in %llu us: 0x6194e8 %08x, INTR_1 %08x, 0x610200 %08x",
                (unsigned long long)(os_time_us() - t0), nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER),
                nv_rd32(c, NV_PDISPLAY_INTR_1), nv_rd32(c, 0x610200));
    }

    /* point at display engine memory area (hash table, objects) */
    NV_SRC("engine/disp/nv50.c:1592 nv50_disp_init");
    nv_wr32(c, 0x610010, (u32)(d->mem.inst.addr >> 8) | 9);

    /* enable supervisor interrupts, disable everything else */
    NV_SRC("engine/disp/nv50.c:1595-1596 nv50_disp_init");
    nv_wr32(c, NV50_PDISP_INTR_EN_1, 0x00000370);
    nv_wr32(c, NV_PDISPLAY_INTR_EN_0, 0x00000000);
    return NV50_OK;
}

static int init_body(struct nv50_core *c, const struct nv50_bios *bios)
{
    struct nv50_disp *d = c->disp;
    u32 caps, i, n;
    int r;

    /* ---- nv50_disp_oneinit ---- */
    caps = nv_rd32(c, 0x610184);                 /* nv50_{dac,sor,pior}_cnt */
    if (!caps) {
        caps = nv_rd32(c, 0x614004);
        os_warn("disp: 0x610184 reads 0 (the VBIOS never copied the caps): using 0x614004 = %08x", caps);
    }
    d->dac_mask  = (caps & 0x00700000) >> 20;
    d->sor_mask  = (caps & 0x03000000) >> 24;
    d->pior_mask = (caps & 0x70000000) >> 28;
    for (i = 0; i < NV50_DISP_HEADS; i++) d->head[i].id = i;
    for (i = 0; i < NV50_DISP_DACS; i++)  { d->dac[i].type = NV50_IOR_DAC;  d->dac[i].id = i;  d->dac[i].present = (d->dac_mask >> i) & 1; }
    for (i = 0; i < NV50_DISP_SORS; i++)  { d->sor[i].type = NV50_IOR_SOR;  d->sor[i].id = i;  d->sor[i].present = (d->sor_mask >> i) & 1; }
    for (i = 0; i < NV50_DISP_PIORS; i++) { d->pior[i].type = NV50_IOR_PIOR; d->pior[i].id = i; d->pior[i].present = (d->pior_mask >> i) & 1; }
    os_info("disp: heads 2, DACs %x, SORs %x, PIORs %x (0x610184 = %08x)", d->dac_mask, d->sor_mask, d->pior_mask, caps);

    /* the instance block, RAMHT, push buffer and notifier: allocated on
     * the first init, kept for the core's lifetime (disp.h nv50_disp_mem) */
    if ((r = nv50_evo_mem_init(c)) != NV50_OK) return r;
    d->ramht_bits = 9;
    if (nv50_disp_hooks.fail_init == 1) { os_warn("disp: TEST HOOK: init fails after the instance memory"); return NV50_ERR_HW; }

    /* Create output path objects for each VBIOS display path. */
    if (bios) {
        struct nv50_dcb_output o;
        u8 ver = 0xff, len;
        for (i = 0; i < NV50_DISP_OUTPS && nv50_dcb_outp_parse(bios, (u8)i, &ver, &len, &o); i++) {
            if ((ver & 0xf0) != 0x40) { os_err("disp: DCB %02x is not 4.x", ver); return NV50_ERR_UNSUPP; }
            if (o.type == NV50_DCB_OUTPUT_UNUSED) continue;
            if (o.type == NV50_DCB_OUTPUT_EOL) break;
            d->outp[i] = o;
            d->outp_valid[i] = NV_TRUE;
            d->outp_count++;
            os_info("disp: dcb %u: type %x or %x link %x heads %x connector %u", i, o.type, o.or_, o.link, o.heads, o.connector);
        }
    } else {
        os_warn("disp: no VBIOS image: no outputs, no IED scripts, no VPLL");
    }

    /* ---- nvkm_disp_init ---- */
    if ((r = init_regs(c)) != NV50_OK) return r;
    /* Set 'normal' (ie. when it's attached to a head) state for each output
     * resource to 'fully enabled'. */
    for (n = 0; ior_nth(d, n) != NULL; n++)
        if (ior_nth(d, n)->present) nv50_ior_power(c, ior_nth(d, n), NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE, NV_TRUE);
    if (nv50_disp_hooks.fail_init == 2) { os_warn("disp: TEST HOOK: init fails after the registers"); return NV50_ERR_HW; }

    /* the armed state the VBIOS left (nvkm_outp_init) */
    nv50_disp_read_state(c);
    route_from_hw(c);
    for (i = 0; i < NV50_DISP_HEADS; i++) {
        const struct nv50_head_state *s = &d->head[i].arm;
        os_info("disp: head %u armed: %ux%u total, blank %u-%u/%u-%u, sync end %u/%u, %u kHz", i, s->htotal, s->vtotal,
                s->hblanks, s->hblanke, s->vblanks, s->vblanke, s->hsynce, s->vsynce, s->hz / 1000);
    }

    if ((r = nv50_evo_core_init(c)) != NV50_OK) return r;
    if (nv50_disp_hooks.fail_init == 3) { os_warn("disp: TEST HOOK: init fails after the core channel"); return NV50_ERR_HW; }
    /* the cursor PIO channel (M8): not fatal, the engine runs without a
     * hardware cursor (CURSOR_SET then answers SOFT) */
    if (nv50_disp_hooks.no_curs) os_warn("disp: TEST HOOK: no cursor channel");
    else if (c->disp_no_curs) os_info("disp: no cursor channel (the safe set)");
    else if (nv50_curs_chan_init(c) != NV50_OK) os_err("disp: no hardware cursor this session (the cursor channel did not come up)");
    d->init_done = NV_TRUE;
    return NV50_OK;
}

int nv50_disp_init(struct nv50_core *c, const struct nv50_bios *bios)
{
    struct nv50_disp *d;
    nv_bool own;
    int r;

    if (!c->vram_ready || !c->instmem_ready) return NV50_ERR_HW;
    if (c->disp) return NV50_ERR_BUSY;
    d = c->disp_mem;
    if (!d) {
        d = (struct nv50_disp *)os_malloc(sizeof *d);
        if (!d) return NV50_ERR_NOMEM;
        os_memset(d, 0, sizeof *d);
        c->disp_mem = d;
    }
    /* the state after `mem` starts clean (released, the ISR's records, the
     * channel bookkeeping); the memory block is reused (nv50_evo_mem_init) */
    os_memset((u8 *)d + sizeof d->mem, 0, sizeof *d - sizeof d->mem);
    d->bios = bios;
    os_lock();
    c->disp = d;                /* the ISR dispatches to us from here on */
    os_unlock();
    own = nv50_disp_attempt_begin(c, NV_FALSE, "init");
    r = init_body(c, bios);
    if (nv50_disp_hooks.fail_init && nv50_disp_hooks.fail_init_count && !--nv50_disp_hooks.fail_init_count)
        nv50_disp_hooks.fail_init = 0;  /* the test hook's last occurrence */
    if (r != NV50_OK) {
        os_err("disp: init FAILED (%d): undoing it (interrupts off, the channel deactivated if started)", r);
        nv50_disp_fini(c);
    }
    if (own) nv50_disp_attempt_end(c);
    return r;
}

nv_bool nv50_disp_release(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    u64 start;
    u32 ctrl, ran = 0, ms;
    nv_bool own, idle = NV_TRUE;

    if (!d || d->released) return NV_TRUE;
    own = nv50_disp_attempt_begin(c, NV_FALSE, "release");
    /* an UPDATE in flight (a flip's) finishes with its stages first: a
     * stage left pending would otherwise be run on the VBIOS's state at
     * the next poll, or stay behind as a request nobody acks */
    start = os_time_us();
    ms = nv50_disp_ms(c, 100);
    while ((ctrl = nv_rd32(c, 0x610200)) & NV50_DISP_CHAN_BUSY) {
        if (nv50_disp_super_poll(c)) ran++;
        if (os_time_us() - start > (u64)ms * 1000ull) {
            os_warn("disp: release: the core channel is still busy (%08x) after %u ms (%u stage(s) run): left to the VBIOS",
                    ctrl, ms, ran);
            nv50_disp_timeout(c, "release");
            idle = NV_FALSE;
            break;
        }
        os_sleep_us(1000);
    }
    os_lock();
    NV_SRC("engine/disp/nv50.c:1511-1512 nv50_disp_fini (ours: the enables, at the release)");
    nv_wr32(c, NV50_PDISP_INTR_EN_1, 0x00000000);
    nv_wr32(c, NV_PDISPLAY_INTR_EN_0, 0x00000000);
    d->super_pending = 0;
    d->released = NV_TRUE;
    os_unlock();
    os_info("disp: released to the VBIOS: interrupts off, nothing pending (%u stage(s) drained), 0x610200 %08x, "
            "0x6194e8 %08x, INTR_1 %08x; the engine is not touched until the next init", ran, ctrl,
            nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER), nv_rd32(c, NV_PDISPLAY_INTR_1));
    if (own) nv50_disp_attempt_end(c);
    return idle;
}

void nv50_disp_reset(struct nv50_core *c)
{
    nv50_disp_log_state(c, "before the PDISPLAY reset");
    os_warn("disp: PDISPLAY reset (unmeasured, the plan's M1/M2): VPLLs parked, 0x00e18c bit 17, PMC_ENABLE bit 30 off "
            "for 10 ms, then the VPLL words");
    NV_SRC("subdev/bios/init.c:1640-1651 init_io 0x3c3 (the NV50 display reset)");
    nv_mask(c, 0x614100, 0xf0800000u, 0x00800000u);
    nv_mask(c, 0x00e18c, 0x00020000u, 0x00020000u);
    nv_mask(c, 0x614900, 0xf0800000u, 0x00800000u);
    nv_mask(c, 0x000200, 0x40000000u, 0x00000000u);
    os_sleep_us(10000);
    nv_mask(c, 0x00e18c, 0x00020000u, 0x00000000u);
    nv_mask(c, 0x000200, 0x40000000u, 0x40000000u);
    nv_wr32(c, 0x614100, 0x00800018u);
    nv_wr32(c, 0x614900, 0x00800018u);
    os_sleep_us(10000);
    nv_wr32(c, 0x614100, 0x10000018u);
    nv_wr32(c, 0x614900, 0x10000018u);
    os_warn("disp: after the PDISPLAY reset: 0x610200 %08x 0x610030 %08x 0x6194e8 %08x 0x610010 %08x PMC_ENABLE %08x "
            "INTR_1 %08x", nv_rd32(c, 0x610200), nv_rd32(c, NV50_PDISP_SUPERVISOR), nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER),
            nv_rd32(c, 0x610010), nv_rd32(c, 0x000200), nv_rd32(c, NV_PDISPLAY_INTR_1));
}

void nv50_disp_mem_free(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp_mem;
    if (!d) return;
    if (c->disp) {
        os_warn("disp: memory freed with the engine up: finishing it first");
        nv50_disp_fini(c);
    }
    nv50_evo_mem_free(c);
    c->disp_mem = NULL;
    os_free(d);
}

void nv50_disp_fini(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    u32 ctrl;
    nv_bool own;
    if (!d) return;
    own = nv50_disp_attempt_begin(c, NV_FALSE, "fini");

    /* nvkm_disp_chan_fini first: the channel we started (or got as far as
     * starting: the init's unwind) is deactivated while the interrupts
     * are still on, after an UPDATE in flight has finished (core_drain:
     * a stage recorded but not run, or a request whose interrupt was
     * lost, must not outlive the engine: rnndb, lockup). One the VBIOS
     * left idle is not touched. */
    ctrl = nv_rd32(c, 0x610200);
    /* the cursor channel first (M8, nvkm's chan fini order: the user
     * channels before the core); a released engine's is the VBIOS's now,
     * and nv50_native_release has deactivated ours before releasing */
    if ((d->curs.init || d->curs1.init) && !d->released) nv50_curs_chan_fini(c);
    if ((nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER) & 0x00000002) || (d->intr1_unknown & 0x00000100) ||
        (d->released && (nv_rd32(c, NV_PDISPLAY_INTR_1) & 0x00000100)))
        /* the VBIOS took the core channel for a mode set of its own (a
         * full-screen DOS box: INTR_1 bit 8, 0x6194e8 bit 1, VM trace
         * 2026-11-08): it is not ours to deactivate any more; trying timed
         * out for 2 s on its state 0x0d070008. A released engine's ISR
         * acks nothing, so bit 8 is still in INTR_1 (the init's handshake
         * reads it there, as nouveau does). */
        os_info("disp: fini: the VBIOS has taken the core channel (0x6194e8 = %08x, 0x610200 = %08x): left to it",
                nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER), ctrl);
    else if (d->keep_channel && d->core.push_ctrl && (ctrl & 0x00000013))
        os_warn("disp: fini: the core channel is LEFT RUNNING (keep): the picture stays, the next init deactivates it first");
    else if (d->core.push_ctrl && (ctrl & 0x00000013)) nv50_evo_core_fini(c, NV_FALSE);
    else if (d->core.push_ctrl) os_info("disp: core channel already inactive (0x610200 = %08x)", ctrl);

    /* nvkm_disp_fini -> nv50_disp_fini: "disable all interrupts". nouveau
     * writes the status registers 0x610024/0x610020 (a no-op); the enables
     * are what keeps the line quiet once the ISR stops dispatching. */
    os_lock();
    NV_SRC("engine/disp/nv50.c:1511-1512 nv50_disp_fini (ours: the enables, 0x61002c/0x610028)");
    nv_wr32(c, NV50_PDISP_INTR_EN_1, 0x00000000);
    nv_wr32(c, NV_PDISPLAY_INTR_EN_0, 0x00000000);
    if (!d->released) {
        /* status bits raised since the drain (the deactivation itself may
         * raise one): the line will not deliver them any more, collect
         * them. Not for a released engine: its state is the VBIOS's, no
         * stage of ours may run on it and nothing of its is acked (the
         * latched-ack wedge, docs/history/hardware-2026-12-13.md 2026-11-08). */
        nv_wr32(c, NV_PDISPLAY_INTR_1, 0x00000000);
        nv_wr32(c, NV_PDISPLAY_INTR_0, 0x00000000);
        nv50_disp_intr(c);
    }
    os_unlock();
    if (!d->released) {
        nv50_disp_log_isr(c);
        if (!nv50_disp_super(c) && nv50_disp_super_recover(c, "fini, interrupts off"))
            os_err("disp: fini: a supervisor request was raised by the deactivation");
    }

    /* the memory stays (disp.h nv50_disp_mem): the VBIOS may still use it */
    d->core.init = NV_FALSE;
    d->init_done = NV_FALSE;
    os_info("disp: fini%s: 0x610200 = %08x, head 0 raster %08x/%08x (assembly/armed), %u supervisor stage(s) run, %u forced ack(s), %u error(s), %u interrupt(s) while released",
            d->released ? " (released engine)" : "", nv_rd32(c, 0x610200), nv_rd32(c, 0x610af8), nv_rd32(c, 0x610afc),
            d->super_run, d->super_forced, d->errors, d->released_intr);
    os_lock();
    c->disp = NULL;
    os_unlock();
    if (own) nv50_disp_attempt_end(c);
}
