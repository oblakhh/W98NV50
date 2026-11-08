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
 * Divergences (docs/modeset-plan.md M3):
 *  - nouveau runs the supervisor from a workqueue; here nv50_disp_intr
 *    only acks and records the stage, nv50_disp_super runs it when the
 *    caller polls (nv50tool) or, later, the VxD's timer/ISR (M7).
 *  - The IOR counts come from 0x610184 as in nouveau, but when the VBIOS
 *    left it 0 the source register 0x614004 is read instead (the init
 *    copies it there anyway).
 *  - No DP, LVDS, TV: their supervisor branches log and skip.
 */
#include "disp/disp.h"
#include "hw/nv50_regs.h"

#define NV50_PDISP_INTR_EN_1    0x0061002cu
#define NV50_PDISP_SUPERVISOR   0x00610030u
#define NV50_PDISP_ERR_ADDR(i)  (0x00610080u + (u32)(i) * 8u)
#define NV50_PDISP_ERR_DATA(i)  (0x00610084u + (u32)(i) * 8u)
#define NV50_PDISP_VBIOS_HANDOVER 0x006194e8u

static u32 ior_base(const struct nv50_ior *ior) { return ior->id * 0x800u; }   /* nv50_ior_base */

static int ffs32(u32 v)
{
    int i;
    if (!v) return 0;
    for (i = 0; i < 32; i++) if (v & (1u << i)) return i + 1;
    return 0;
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

/* nv50_disp_super_ior_asy / _arm */
static struct nv50_ior *super_ior(struct nv50_disp *d, u32 head, nv_bool arm)
{
    struct nv50_ior *ior;
    u32 n;
    for (n = 0; (ior = ior_nth(d, n)) != NULL; n++) {
        const struct nv50_ior_state *s = arm ? &ior->arm : &ior->asy;
        if (ior->present && (s->head & (1u << head))) {
            os_dbg("disp: head %u %s %s", head, arm ? "on" : "to", ior_name(ior));
            return ior;
        }
    }
    os_dbg("disp: head %u nothing %s", head, arm ? "attached" : "to attach");
    return NULL;
}

/* ---------------------------------------------------------------- IOR power and clocks */

static void power_wait(struct nv50_core *c, u32 reg, const char *what)
{
    if (nv50_wait_eq(c, reg, 0x80000000, 0, 2000))
        os_err("disp: %s power: %06x = %08x still pending after 2 s", what, reg, nv_rd32(c, reg));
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
        if (nv50_wait_eq(c, 0x61c030 + off, 0x10000000, 0, 2000))
            os_err("disp: %s: 0x61c030 = %08x bit 28 still set after 2 s", ior_name(ior), nv_rd32(c, 0x61c030 + off));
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
            or_, link, head, init.ops, init.writes, r ? ", FAILED (refused opcode)" : "");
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
    os_dbg("disp: head %u supervisor 1.0", head);
    if ((ior = super_ior(c->disp, head, NV_TRUE)) != NULL) super_ied_off(c, head, ior, 1);
}

static void super_2_0(struct nv50_core *c, u32 head)
{
    struct nv50_ior *ior;
    os_dbg("disp: head %u supervisor 2.0", head);
    if ((ior = super_ior(c->disp, head, NV_TRUE)) != NULL) super_ied_off(c, head, ior, 2);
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

static void super_2_2(struct nv50_core *c, u32 head)
{
    struct nv50_disp *d = c->disp;
    const u32 khz = d->head[head].asy.hz / 1000;
    struct nv50_ior *ior;
    os_dbg("disp: head %u supervisor 2.2", head);
    if ((ior = super_ior(d, head, NV_FALSE)) == NULL) return;
    if (ior->type == NV50_IOR_SOR && ior->asy.proto == NV50_PROTO_LVDS)
        os_warn("disp: LVDS depth/link override not ported (no LVDS on this board)");
    super_ied_on(c, head, ior, 0, khz);
    nv50_head_rgclk(c, head, ior->asy.rgdiv);
    if (ior->type == NV50_IOR_SOR && ior->asy.proto == NV50_PROTO_DP)
        os_err("disp: DP link configuration not ported");
    ior_clock(c, ior);
}

static void super_3_0(struct nv50_core *c, u32 head)
{
    struct nv50_ior *ior;
    os_dbg("disp: head %u supervisor 3.0", head);
    if ((ior = super_ior(c->disp, head, NV_FALSE)) == NULL) return;
    super_ied_on(c, head, ior, 1, c->disp->head[head].asy.hz / 1000);
}

/* nv50_disp_super */
u32 nv50_disp_super(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    u32 pending, super, h;

    if (!d) return 0;
    pending = d->super_pending;
    if (!pending) return 0;
    d->super_pending = 0;
    super = nv_rd32(c, NV50_PDISP_SUPERVISOR);
    os_info("disp: supervisor %08x %08x", pending, super);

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

    NV_SRC("engine/disp/nv50.c:1431 nv50_disp_super ack");
    nv_wr32(c, NV50_PDISP_SUPERVISOR, 0x80000000);
    d->super_run++;
    return pending;
}

int nv50_disp_wait(struct nv50_core *c, nv50_disp_done_fn done, void *ctx, u32 ms)
{
    u64 start = os_time_us();
    u32 polls = 0;
    for (;;) {
        if (!c->have_irq) nv50_intr(c);
        os_lock();
        nv50_disp_super(c);
        os_unlock();
        if (done(c, ctx)) return 0;
        if (c->disp->core.errored) {
            os_err("disp: wait abandoned: the core channel errored");
            nv50_disp_log_state(c, "wait, channel errored");
            return -1;
        }
        if (os_time_us() - start > (u64)ms * 1000ull) {
            os_err("disp: wait timed out after %u ms", ms);
            nv50_disp_log_state(c, "wait timeout");
            return -1;
        }
        os_sleep_us(polls++ < 1000 ? 10 : 200);
    }
}

/* ---------------------------------------------------------------- interrupts */

static const struct nv50_enum intr_error_type[] = {
    { 0, "NONE", NULL }, { 1, "PUSHBUFFER_ERR", NULL }, { 2, "TRAP", NULL }, { 3, "RESERVED_METHOD", NULL },
    { 4, "INVALID_ARG", NULL }, { 5, "INVALID_STATE", NULL }, { 7, "UNRESOLVABLE_HANDLE", NULL }, { 0, NULL, NULL }
};

/* nv50_disp_intr_error */
static void intr_error(struct nv50_core *c, u32 chid)
{
    struct nv50_disp *d = c->disp;
    u32 data = nv_rd32(c, NV50_PDISP_ERR_DATA(chid));
    u32 addr = nv_rd32(c, NV50_PDISP_ERR_ADDR(chid));
    u32 code = (addr & 0x00ff0000) >> 16;
    u32 type = (addr & 0x00007000) >> 12;
    u32 mthd = (addr & 0x00000ffc);
    const struct nv50_enum *et = nv50_enum_find(intr_error_type, type);

    os_err("disp: ERROR %u [%s] %02x chid %u mthd %04x data %08x", type, et ? et->name : "", code, chid, mthd, data);
    if (chid == 0 && mthd == 0x0080) nv50_disp_log_mthd(c);
    NV_SRC("engine/disp/nv50.c:1485-1486 nv50_disp_intr_error ack");
    nv_wr32(c, NV_PDISPLAY_INTR_0, 0x00010000u << chid);
    nv_wr32(c, NV50_PDISP_ERR_ADDR(chid), 0x90000000);
    d->errors++;
    if (chid == 0) d->core.errored = NV_TRUE;
}

/* nv50_disp_intr, with the supervisor work left for nv50_disp_super */
void nv50_disp_intr(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    u32 intr0, intr1, unknown;

    if (!d) return;
    intr0 = nv_rd32(c, NV_PDISPLAY_INTR_0);
    intr1 = nv_rd32(c, NV_PDISPLAY_INTR_1);

    while (intr0 & 0x001f0000) {
        u32 chid = (u32)ffs32(intr0 & 0x001f0000) - 1 - 16;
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
        d->super_pending = intr1 & 0x00000070;
        d->super_seen++;
        NV_SRC("engine/disp/nv50.c:1530 nv50_disp_intr supervisor ack");
        nv_wr32(c, NV_PDISPLAY_INTR_1, d->super_pending);
    }
    /* ours: anything else (the VBIOS handover bit 8, unknown bits) is acked
     * and masked, loudly, so the PMC line cannot stay asserted */
    unknown = intr1 & ~0x0000007cu;
    if (unknown) {
        os_err("disp: INTR_1 %08x: unknown bits %08x acked and masked in 0x61002c", intr1, unknown);
        nv_wr32(c, NV_PDISPLAY_INTR_1, unknown);
        nv_mask(c, NV50_PDISP_INTR_EN_1, unknown, 0);
    }
    if (intr0 & ~0x001f001fu) {
        os_err("disp: INTR_0 %08x: unknown bits %08x acked and masked in 0x610028", intr0, intr0 & ~0x001f001fu);
        nv_wr32(c, NV_PDISPLAY_INTR_0, intr0 & ~0x001f001fu);
        nv_mask(c, NV_PDISPLAY_INTR_EN_0, intr0 & ~0x001f001fu, 0);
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

    /* steal display away from vbios, or something like that */
    tmp = nv_rd32(c, NV_PDISPLAY_INTR_1);
    os_info("disp: takeover: INTR_1 %08x, 0x6194e8 %08x, 0x610010 %08x, core 0x610200 %08x%s", tmp,
            nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER), nv_rd32(c, 0x610010), nv_rd32(c, 0x610200),
            (tmp & 0x100) ? ": the VBIOS owns EVO, handshake" : "");
    if (tmp & 0x00000100) {
        NV_SRC("engine/disp/nv50.c:1582-1588 nv50_disp_init steal from vbios");
        nv_wr32(c, NV_PDISPLAY_INTR_1, 0x00000100);
        nv_mask(c, NV50_PDISP_VBIOS_HANDOVER, 0x00000001, 0x00000000);
        if (nv50_wait_eq(c, NV50_PDISP_VBIOS_HANDOVER, 0x00000002, 0, 2000)) {
            os_err("disp: VBIOS handover: 0x6194e8 = %08x bit 1 still set after 2 s", nv_rd32(c, NV50_PDISP_VBIOS_HANDOVER));
            nv50_disp_log_state(c, "vbios handover");
            return NV50_ERR_BUSY;
        }
    }

    /* point at display engine memory area (hash table, objects) */
    NV_SRC("engine/disp/nv50.c:1592 nv50_disp_init");
    nv_wr32(c, 0x610010, (u32)(d->inst.addr >> 8) | 9);

    /* enable supervisor interrupts, disable everything else */
    NV_SRC("engine/disp/nv50.c:1595-1596 nv50_disp_init");
    nv_wr32(c, NV50_PDISP_INTR_EN_1, 0x00000370);
    nv_wr32(c, NV_PDISPLAY_INTR_EN_0, 0x00000000);
    return NV50_OK;
}

int nv50_disp_init(struct nv50_core *c, const struct nv50_bios *bios)
{
    struct nv50_disp *d;
    u32 caps, i, n;
    int r;

    if (!c->vram_ready || !c->instmem_ready) return NV50_ERR_HW;
    if (c->disp) return NV50_ERR_BUSY;
    d = (struct nv50_disp *)os_malloc(sizeof *d);
    if (!d) return NV50_ERR_NOMEM;
    os_memset(d, 0, sizeof *d);
    c->disp = d;
    d->bios = bios;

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

    if ((r = nv50_gpuobj_new(c, 0x10000, 0x10000, NV_FALSE, NULL, &d->inst)) != NV50_OK) return r;
    /* nvkm_ramht_new(device, 0x1000, 0, disp->inst, ..): 512 entries, zeroed */
    if ((r = nv50_gpuobj_new(c, 0x1000, 0, NV_TRUE, &d->inst, &d->ramht)) != NV50_OK) return r;
    d->ramht_bits = 9;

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

    /* the armed state the VBIOS left (nvkm_outp_init) */
    nv50_disp_read_state(c);
    route_from_hw(c);
    for (i = 0; i < NV50_DISP_HEADS; i++) {
        const struct nv50_head_state *s = &d->head[i].arm;
        os_info("disp: head %u armed: %ux%u total, blank %u-%u/%u-%u, sync end %u/%u, %u kHz", i, s->htotal, s->vtotal,
                s->hblanks, s->hblanke, s->vblanks, s->vblanke, s->hsynce, s->vsynce, s->hz / 1000);
    }

    if ((r = nv50_evo_core_init(c)) != NV50_OK) return r;
    d->init_done = NV_TRUE;
    return NV50_OK;
}

/* nv50_disp_fini writes the status registers (no-ops as acks); the
 * channel is left running so the picture stays. */
void nv50_disp_fini(struct nv50_core *c)
{
    struct nv50_disp *d = c->disp;
    u32 i;
    if (!d) return;
    NV_SRC("engine/disp/nv50.c:1540-1541 nv50_disp_fini");
    nv_wr32(c, NV_PDISPLAY_INTR_1, 0x00000000);
    nv_wr32(c, NV_PDISPLAY_INTR_0, 0x00000000);
    for (i = 0; i < d->ramht_n; i++) nv50_gpuobj_del(c, &d->ramht_ent[i].inst);
    nv50_gpuobj_del(c, &d->ramht);
    nv50_gpuobj_del(c, &d->inst);
    /* the push and sync BOs are kernel BOs: nv50_core_fini frees them */
    c->disp = NULL;
    os_free(d);
}
