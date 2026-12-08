/* SPDX-License-Identifier: MIT */
/*
 * intr.c - PMC, the FB (VM fault) subdev, interrupt dispatch and decoding,
 * hang diagnostics, and small helpers.
 *
 * Ports of nouveau (torvalds/linux @ 5b0764a53235):
 *   subdev/mc/base.c nvkm_mc_reset, mc/nv04.c nv04_mc_device_*,
 *   mc/nv50.c nv50_mc_init, mc/g84.c g84_mc_intrs / g84_mc_reset
 *   core/intr.c nvkm_intr (unarm, pending, handlers in list order, rearm)
 *   subdev/fb/base.c nvkm_fb_init, fb/nv50.c nv50_fb_init / nv50_fb_intr
 *     (trap 0x001d07ff from fb/g84.c)
 *   engine/fifo/nv04.c nv04_fifo_intr (g84_fifo .intr), _cache_error,
 *     _dma_pusher, nv_dma_state_err, nv04_fifo_swmthd (no SW engine)
 *   subdev/timer/nv04.c nv04_timer_intr
 *   core/enum.c nvkm_snprintbf / nvkm_enum_find
 * From source, unverified on hardware.
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Under VFIO, INTx stays masked until the handler returns, so every pending
 * source must be cleared here or the line wedges (docs/design.md direction 6).
 * Handler order is nouveau's: the legacy per-subdev handlers in
 * g84_mc_intrs order (GR, then FB for any of 0x0002d101, then TIMER), then
 * FIFO, whose handler nvkm_fifo_oneinit adds later. Sources nouveau handles
 * in subdevs we do not port (DISP, BUS, GPIO/I2C, VP/BSP/CIPHER/MPEG) are
 * logged and, having no per-source PMC mask (nv04_mc_intr has none), make
 * us drop the PMC master enable rather than wedge the line; fences then
 * poll.
 */
#include "nv50core/core.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_defs.h"
#include "disp/disp.h"      /* the storm guard: nv50_disp_log_storm, nv50_disp_hooks.stuck_passes */

/* engine/fifo/nv04.c nv04_fifo_intr_cache_error: on NV_50 (card_type >=
 * NV_40) the cache is NV40_PFIFO_CACHE1_METHOD/DATA(i) = 0x90000/0x90004 +
 * i * 8 (fifo/regsnv04.h). Not in the rnndb snapshot. */
#define NV40_PFIFO_CACHE1_METHOD(i)   (0x00090000u + (u32)(i) * 8u)
#define NV40_PFIFO_CACHE1_DATA(i)     (0x00090004u + (u32)(i) * 8u)

/* ---------------------------------------------------------------- helpers */

static u32 str_append(char *buf, u32 len, u32 at, const char *s)
{
    while (*s && at + 1 < len) buf[at++] = *s++;
    if (len) buf[at < len ? at : len - 1] = 0;
    return at;
}

/* core/enum.c nvkm_snprintbf: names of the set bits, space separated, then
 * any unnamed remainder in hex. */
void nv50_snprintbf(char *buf, u32 len, const struct nv50_bitfield *bf, u32 value)
{
    static const char hex[] = "0123456789abcdef";
    u32 at = 0;
    int sh;
    if (!len) return;
    buf[0] = 0;
    while (bf && bf->name) {
        if (value & bf->mask) {
            if (at) at = str_append(buf, len, at, " ");
            at = str_append(buf, len, at, bf->name);
            value &= ~bf->mask;
        }
        bf++;
    }
    if (value) {
        char tmp[12];
        u32 n = 0;
        tmp[n++] = ' ';
        tmp[n++] = '0';
        tmp[n++] = 'x';
        for (sh = 28; sh >= 0; sh -= 4)
            tmp[n++] = hex[(value >> sh) & 0xf];
        tmp[n] = 0;
        at = str_append(buf, len, at, at ? tmp : tmp + 1);
    }
}

const struct nv50_enum *nv50_enum_find(const struct nv50_enum *en, u32 value)
{
    while (en && en->name) {
        if (en->value == value) return en;
        en++;
    }
    return NULL;
}

/* nvkm_msec(device, ms, if (cond) break;) */
int nv50_wait_eq(struct nv50_core *c, u32 reg, u32 mask, u32 val, u32 ms)
{
    u64 start = os_time_us();
    for (;;) {
        if ((nv_rd32(c, reg) & mask) == val) return 0;
        if (os_time_us() - start > (u64)ms * 1000ull) return -1;
    }
}

int nv50_wait_ne(struct nv50_core *c, u32 reg, u32 mask, u32 val, u32 ms)
{
    u64 start = os_time_us();
    for (;;) {
        if ((nv_rd32(c, reg) & mask) != val) return 0;
        if (os_time_us() - start > (u64)ms * 1000ull) return -1;
    }
}

/* ---------------------------------------------------------------- PMC */

/* subdev/mc/base.c nvkm_mc_reset -> mc/nv04.c nv04_mc_device_disable/enable */
void nv50_mc_reset(struct nv50_core *c, u32 pmc_mask)
{
    NV_SRC("subdev/mc/nv04.c:36 nv04_mc_device_disable");
    nv_mask(c, NV_PMC_ENABLE, pmc_mask, 0x00000000);
    NV_SRC("subdev/mc/nv04.c:44 nv04_mc_device_enable");
    nv_mask(c, NV_PMC_ENABLE, pmc_mask, pmc_mask);
    NV_SRC("subdev/mc/nv04.c:45 nv04_mc_device_enable");
    (void)nv_rd32(c, NV_PMC_ENABLE);
}

/* subdev/mc/nv50.c nv50_mc_init */
void nv50_mc_init(struct nv50_core *c)
{
    NV_SRC("subdev/mc/nv50.c:44 nv50_mc_init");
    nv_wr32(c, NV_PMC_ENABLE, 0xffffffff);   /* everything on */
}

/* ---------------------------------------------------------------- FB */

/* subdev/fb/base.c nvkm_fb_init: sysmem flush page (fb/nv50.c
 * nv50_fb_sysmem_flush_page_init), then nv50_fb_init with g84's trap value. */
int nv50_fb_init(struct nv50_core *c)
{
    if (!c->fb_flush_page.cpu &&
        os_pinned_alloc(4096, NV_TRUE, &c->fb_flush_page)) {   /* fb/base.c: alloc_page(GFP_DMA32 | __GFP_ZERO) */
        os_err("fb: no sysmem flush page");
        return NV50_ERR_NOMEM;
    }
    NV_SRC("subdev/fb/nv50.c:220 nv50_fb_sysmem_flush_page_init");
    nv_wr32(c, NV_PFB_NISO_UNK08_SYSRAM_ADDR, (u32)(c->fb_flush_page.bus >> 8));
    /* "This is needed to get meaningful information from 100c90 on traps." */
    NV_SRC("subdev/fb/nv50.c:202 nv50_fb_init");
    nv_wr32(c, NV_PFB_MMU_VM_FAULT, 0x001d07ff);   /* fb/g84.c g84_fb .trap */
    return NV50_OK;
}

void nv50_fb_fini(struct nv50_core *c)
{
    if (c->fb_flush_page.cpu) os_pinned_free(&c->fb_flush_page);
    os_memset(&c->fb_flush_page, 0, sizeof c->fb_flush_page);
}

/* fb/nv50.c tables (envytools rnndb memory/g80_vm.xml names some
 * differently: fault 3 is PAGE_SUPERVISOR_ONLY there, PAGE_SYSTEM_ONLY in
 * nouveau; rnndb also has 5 NO_CHANNEL). */
static const struct nv50_enum vm_dispatch_subclients[] = {
    { 0, "GRCTX", NULL }, { 1, "NOTIFY", NULL }, { 2, "QUERY", NULL }, { 3, "COND", NULL },
    { 4, "M2M_IN", NULL }, { 5, "M2M_OUT", NULL }, { 6, "M2M_NOTIFY", NULL }, { 0, NULL, NULL }
};
static const struct nv50_enum vm_ccache_subclients[] = {
    { 0, "CB", NULL }, { 1, "TIC", NULL }, { 2, "TSC", NULL }, { 0, NULL, NULL }
};
static const struct nv50_enum vm_prop_subclients[] = {
    { 0, "RT0", NULL }, { 1, "RT1", NULL }, { 2, "RT2", NULL }, { 3, "RT3", NULL },
    { 4, "RT4", NULL }, { 5, "RT5", NULL }, { 6, "RT6", NULL }, { 7, "RT7", NULL },
    { 8, "ZETA", NULL }, { 9, "LOCAL", NULL }, { 10, "GLOBAL", NULL }, { 11, "STACK", NULL },
    { 12, "DST2D", NULL }, { 0, NULL, NULL }
};
static const struct nv50_enum vm_pfifo_subclients[] = {
    { 0, "PUSHBUF", NULL }, { 1, "SEMAPHORE", NULL }, { 0, NULL, NULL }
};
static const struct nv50_enum vm_bar_subclients[] = {
    { 0, "FB", NULL }, { 1, "IN", NULL }, { 0, NULL, NULL }
};
static const struct nv50_enum vm_client[] = {
    { 0x00, "STRMOUT", NULL }, { 0x03, "DISPATCH", vm_dispatch_subclients },
    { 0x04, "PFIFO_WRITE", NULL }, { 0x05, "CCACHE", vm_ccache_subclients },
    { 0x06, "PMSPPP", NULL }, { 0x07, "CLIPID", NULL }, { 0x08, "PFIFO_READ", NULL },
    { 0x09, "VFETCH", NULL }, { 0x0a, "TEXTURE", NULL }, { 0x0b, "PROP", vm_prop_subclients },
    { 0x0c, "PVP", NULL }, { 0x0d, "PBSP", NULL }, { 0x0e, "PCRYPT", NULL },
    { 0x0f, "PCOUNTER", NULL }, { 0x11, "PDAEMON", NULL }, { 0, NULL, NULL }
};
static const struct nv50_enum vm_engine[] = {
    { 0x00, "PGRAPH", NULL }, { 0x01, "PVP", NULL }, { 0x04, "PEEPHOLE", NULL },
    { 0x05, "PFIFO", vm_pfifo_subclients }, { 0x06, "BAR", vm_bar_subclients },
    { 0x08, "PMSPPP", NULL }, { 0x08, "PMPEG", NULL }, { 0x09, "PBSP", NULL },
    { 0x0a, "PCRYPT", NULL }, { 0x0b, "PCOUNTER", NULL }, { 0x0c, "SEMAPHORE_BG", NULL },
    { 0x0d, "PCE0", NULL }, { 0x0e, "PMU", NULL }, { 0, NULL, NULL }
};
static const struct nv50_enum vm_fault[] = {
    { 0x00, "PT_NOT_PRESENT", NULL }, { 0x01, "PT_TOO_SHORT", NULL },
    { 0x02, "PAGE_NOT_PRESENT", NULL }, { 0x03, "PAGE_SYSTEM_ONLY", NULL },
    { 0x04, "PAGE_READ_ONLY", NULL }, { 0x06, "NULL_DMAOBJ", NULL },
    { 0x07, "WRONG_MEMTYPE", NULL }, { 0x0b, "VRAM_LIMIT", NULL },
    { 0x0f, "DMAOBJ_LIMIT", NULL }, { 0, NULL, NULL }
};

/* fb/nv50.c nv50_fb_intr */
void nv50_fb_intr(struct nv50_core *c)
{
    const struct nv50_enum *en, *re, *cl, *sc;
    struct nv50_chan *ch;
    u32 trap[6], idx, inst, i;
    u32 st0, st1, st2, st3;

    idx = nv_rd32(c, NV_PFB_MMU_VM_FAULT);
    if (!(idx & 0x80000000))
        return;
    idx &= 0x00ffffff;

    NV_SRC("subdev/fb/nv50.c:153-156 nv50_fb_intr");
    for (i = 0; i < 6; i++) {
        nv_wr32(c, NV_PFB_MMU_VM_FAULT, idx | i << 24);
        trap[i] = nv_rd32(c, NV_PFB_MMU_VM_FAULT_DATA);
    }
    nv_wr32(c, NV_PFB_MMU_VM_FAULT, idx | 0x80000000);

    /* decode status bits into something more useful (chipset < 0xa3) */
    st0 = (trap[0] & 0x0000000f) >> 0;
    st1 = (trap[0] & 0x000000f0) >> 4;
    st2 = (trap[0] & 0x00000f00) >> 8;
    st3 = (trap[0] & 0x0000f000) >> 12;
    inst = ((trap[2] << 16) | trap[1]) << 12;

    en = nv50_enum_find(vm_engine, st0);
    re = nv50_enum_find(vm_fault, st1);
    cl = nv50_enum_find(vm_client, st2);
    if      (cl && cl->data) sc = nv50_enum_find(cl->data, st3);
    else if (en && en->data) sc = nv50_enum_find(en->data, st3);
    else                     sc = NULL;

    ch = nv50_chan_by_inst(c, inst);
    os_err("fb: trapped %s at %llx on channel %d [%08x] engine %x [%s] client %x [%s] "
           "subclient %x [%s] reason %08x [%s]",
           (trap[5] & 0x00000100) ? "read" : "write",
           (unsigned long long)(((u64)(trap[5] & 0xff) << 32) | ((trap[4] & 0xffff) << 16) | (trap[3] & 0xffff)),
           ch ? (int)ch->id : -1, inst,
           st0, en ? en->name : "", st2, cl ? cl->name : "", st3, sc ? sc->name : "",
           st1, re ? re->name : "");
    /* ours: which BO, and its kind / compression / tags, so a fault of a
     * compressed mapping reads as one
     * (docs/history/plans/fsaa-compression-plan.md 5) */
    nv50_bo_describe_va(c, ((u64)(trap[5] & 0xff) << 32) | ((trap[4] & 0xffff) << 16) | (trap[3] & 0xffff), "fb");
    c->vm_faults++;
}

/* ---------------------------------------------------------------- PFIFO */

/* engine/fifo/nv04.c nv_dma_state_err */
static const char *dma_state_err(u32 state)
{
    static const char * const desc[] = {
        "NONE", "CALL_SUBR_ACTIVE", "INVALID_MTHD", "RET_SUBR_INACTIVE",
        "INVALID_CMD", "IB_EMPTY"/* NV50+ */, "MEM_FAULT", "UNK"
    };
    return desc[(state >> 29) & 0x7];
}

/* engine/fifo/nv04.c nv04_fifo_swmthd, with no SW engine (we have no
 * software classes): only the register side effects remain, never handled. */
static nv_bool fifo_swmthd(struct nv50_core *c, u32 addr)
{
    const u32 subc = (addr & 0x0000e000) >> 13;
    const u32 mthd = (addr & 0x00001ffc);
    const u32 mask = 0x0000000fu << (subc * 4);
    u32 engine = nv_rd32(c, NV_PFIFO_CACHE1_ENGINE);

    if (mthd == 0x0000) {
        nv_wr32(c, NV_PFIFO_CACHE1_ENGINE, (engine &= ~mask));
        (void)nv_rd32(c, NV_PFIFO_CACHE1_HASH);
    } else if (mthd >= 0x0180 && mthd <= 0x01fc) {
        (void)nv_rd32(c, NV_PFIFO_CACHE1_HASH);
    }
    return NV_FALSE;
}

/* engine/fifo/nv04.c nv04_fifo_intr_cache_error */
static void fifo_cache_error(struct nv50_core *c, u32 chid, u32 get)
{
    u32 pull0 = nv_rd32(c, NV_PFIFO_CACHE1_PULL0);
    u32 mthd, data, ptr;

    /* NV_PFIFO_CACHE1_GET actually goes to 0xffc before wrapping on my G80
     * chips, but CACHE1 isn't big enough for this much data.. Tests show
     * that it wraps around to the start at GET=0x800.. No clue as to why.. */
    ptr = (get & 0x7ff) >> 2;
    mthd = nv_rd32(c, NV40_PFIFO_CACHE1_METHOD(ptr));
    data = nv_rd32(c, NV40_PFIFO_CACHE1_DATA(ptr));

    if (!(pull0 & 0x00000100) || !fifo_swmthd(c, mthd)) {
        os_err("fifo: CACHE_ERROR - ch %u subc %u mthd %04x data %08x",
               chid, (mthd >> 13) & 7, mthd & 0x1ffc, data);
    }

    nv_wr32(c, NV_PFIFO_CACHE1_DMA_PUSH, 0);
    nv_wr32(c, NV_PFIFO_INTR, NV_PFIFO_INTR_CACHE_ERROR);

    nv_wr32(c, NV_PFIFO_CACHE1_PUSH0, nv_rd32(c, NV_PFIFO_CACHE1_PUSH0) & ~1u);
    nv_wr32(c, NV_PFIFO_CACHE1_GET, get + 4);
    nv_wr32(c, NV_PFIFO_CACHE1_PUSH0, nv_rd32(c, NV_PFIFO_CACHE1_PUSH0) | 1);
    nv_wr32(c, NV_PFIFO_CACHE1_HASH, 0);

    nv_wr32(c, NV_PFIFO_CACHE1_DMA_PUSH, nv_rd32(c, NV_PFIFO_CACHE1_DMA_PUSH) | 1);
    nv_wr32(c, NV_PFIFO_CACHE1_PULL0, 1);
}

/* engine/fifo/nv04.c nv04_fifo_intr_dma_pusher, card_type == NV_50 */
static void fifo_dma_pusher(struct nv50_core *c, u32 chid)
{
    u32 dma_get = nv_rd32(c, NV_PFIFO_CACHE1_DMA_GET);
    u32 dma_put = nv_rd32(c, NV_PFIFO_CACHE1_DMA_PUT);
    u32 push = nv_rd32(c, NV_PFIFO_CACHE1_DMA_PUSH);
    u32 state = nv_rd32(c, NV_PFIFO_CACHE1_DMA_STATE);
    u32 ho_get = nv_rd32(c, NV_PFIFO_CACHE1_DMA_GET_HIGH);
    u32 ho_put = nv_rd32(c, NV_PFIFO_CACHE1_DMA_PUT_HIGH);
    u32 ib_get = nv_rd32(c, NV_PFIFO_CACHE1_IB_GET);
    u32 ib_put = nv_rd32(c, NV_PFIFO_CACHE1_IB_PUT);

    os_err("fifo: DMA_PUSHER - ch %u get %x%08x put %x%08x ib_get %08x ib_put %08x state %08x (err: %s) push %08x",
           chid, ho_get, dma_get, ho_put, dma_put, ib_get, ib_put, state, dma_state_err(state), push);

    /* METHOD_COUNT, in DMA_STATE on earlier chipsets */
    nv_wr32(c, NV_PFIFO_CACHE1_METHOD_COUNT, 0x00000000);
    if (dma_get != dma_put || ho_get != ho_put) {
        nv_wr32(c, NV_PFIFO_CACHE1_DMA_GET, dma_put);
        nv_wr32(c, NV_PFIFO_CACHE1_DMA_GET_HIGH, ho_put);
    } else if (ib_get != ib_put) {
        nv_wr32(c, NV_PFIFO_CACHE1_IB_GET, ib_put);
    }

    nv_wr32(c, NV_PFIFO_CACHE1_DMA_STATE, 0x00000000);
    nv_wr32(c, NV_PFIFO_CACHE1_DMA_PUSH, 0x00000001);
    nv_wr32(c, NV_PFIFO_INTR, NV_PFIFO_INTR_DMA_PUSHER);
}

/* engine/fifo/nv04.c nv04_fifo_intr */
void nv50_fifo_intr(struct nv50_core *c)
{
    u32 mask = nv_rd32(c, NV_PFIFO_INTR_EN);
    u32 stat = nv_rd32(c, NV_PFIFO_INTR) & mask;
    u32 reassign, chid, get, sem;

    NV_SRC("engine/fifo/nv04.c:411-419 nv04_fifo_intr");
    reassign = nv_rd32(c, NV_PFIFO_CACHES) & 1;
    nv_wr32(c, NV_PFIFO_CACHES, 0);

    chid = nv_rd32(c, NV_PFIFO_CACHE1_PUSH1) & 127;   /* fifo->chid->mask = nr - 1 */
    get  = nv_rd32(c, NV_PFIFO_CACHE1_GET);

    if (stat & NV_PFIFO_INTR_CACHE_ERROR) {
        fifo_cache_error(c, chid, get);
        stat &= ~NV_PFIFO_INTR_CACHE_ERROR;
    }

    if (stat & NV_PFIFO_INTR_DMA_PUSHER) {
        fifo_dma_pusher(c, chid);
        stat &= ~NV_PFIFO_INTR_DMA_PUSHER;
        nv50_chan_kill(c, chid);   /* ours: docs/design.md "Interrupts and traps" */
    }

    if (stat & NV_PFIFO_INTR_SEMAPHORE) {
        stat &= ~NV_PFIFO_INTR_SEMAPHORE;
        nv_wr32(c, NV_PFIFO_INTR, NV_PFIFO_INTR_SEMAPHORE);

        sem = nv_rd32(c, NV_PFIFO_CACHE1_SEMAPHORE);
        nv_wr32(c, NV_PFIFO_CACHE1_SEMAPHORE, sem | 0x1);

        nv_wr32(c, NV_PFIFO_CACHE1_GET, get + 4);
        nv_wr32(c, NV_PFIFO_CACHE1_PULL0, 1);
    }

    /* card_type == NV_50. rnndb calls bit 4 BAR_FAULT; nouveau acks it
     * silently. */
    if (stat & 0x00000010) {
        stat &= ~0x00000010;
        nv_wr32(c, NV_PFIFO_INTR, 0x00000010);
    }
    if (stat & 0x40000000) {
        nv_wr32(c, NV_PFIFO_INTR, 0x40000000);   /* non-stall: fence waiters poll */
        stat &= ~0x40000000;
    }

    if (stat) {
        os_warn("fifo: intr %08x", stat);
        nv_mask(c, NV_PFIFO_INTR_EN, stat, 0x00000000);
        nv_wr32(c, NV_PFIFO_INTR, stat);
    }

    nv_wr32(c, NV_PFIFO_CACHES, reassign);
}

/* subdev/timer/nv04.c nv04_timer_intr (no alarms are used here) */
static void timer_intr(struct nv50_core *c)
{
    u32 stat = nv_rd32(c, NV_PTIMER_INTR);
    if (stat & 0x00000001) {
        nv_wr32(c, NV_PTIMER_INTR, 0x00000001);
        stat &= ~0x00000001;
    }
    if (stat) {
        os_err("timer: intr %08x", stat);
        nv_wr32(c, NV_PTIMER_INTR, stat);
    }
}

/* ---------------------------------------------------------------- dispatch */

/* PNVIO interrupt registers, G80:GK104 (rnndb io/pnvio.xml; not in the
 * generated selection, docs/hw/bringup.md "Missing registers"). nouveau
 * uses 0xe050/0xe054 in subdev/gpio/nv50.c. From source, unverified. */
#define NV50_PNVIO_GPIO_INTR_EN_0   0x0000e050u
#define NV50_PNVIO_GPIO_INTR_0      0x0000e054u
#define NV50_PNVIO_I2C_INTR_EN      0x0000e058u
#define NV50_PNVIO_I2C_INTR         0x0000e05cu
#define NV50_PNVIO_UNK_INTR_EN      0x0000e060u   /* G84:GK104 */
#define NV50_PNVIO_UNK_INTR         0x0000e064u

/* subdev/gpio/nv50.c nv50_gpio_intr_stat (+ base.c nvkm_gpio_intr). The
 * core subscribes to no GPIO line, so the lines that fired are then masked,
 * as nouveau keeps unsubscribed lines masked (nvkm_gpio_intr_fini ->
 * nv50_gpio_intr_mask). The rest of PNVIO's 0x00200000 (I2C, UNK) has no
 * nouveau handler on G92 (nv50_i2c has no interrupt code): the firing
 * sources are masked in their INTR_EN (rnndb), so one stray source costs
 * neither the PMC master enable nor the other units. Loud either way. */
static void pnvio_intr(struct nv50_core *c)
{
    u32 intr, stat, en;

    NV_SRC("subdev/gpio/nv50.c:99 nv50_gpio_intr_stat");
    intr = nv_rd32(c, NV50_PNVIO_GPIO_INTR_0);
    NV_SRC("subdev/gpio/nv50.c:100 nv50_gpio_intr_stat");
    stat = nv_rd32(c, NV50_PNVIO_GPIO_INTR_EN_0) & intr;
    NV_SRC("subdev/gpio/nv50.c:103 nv50_gpio_intr_stat");
    nv_wr32(c, NV50_PNVIO_GPIO_INTR_0, intr);
    if (stat) {
        os_warn("gpio: interrupt on lines hi %04x lo %04x, no listener: masking them", stat & 0xffff, stat >> 16);
        NV_SRC("subdev/gpio/nv50.c:110 nv50_gpio_intr_mask");
        en = nv_rd32(c, NV50_PNVIO_GPIO_INTR_EN_0);
        NV_SRC("subdev/gpio/nv50.c:115 nv50_gpio_intr_mask");
        nv_wr32(c, NV50_PNVIO_GPIO_INTR_EN_0, en & ~stat);
    }
    NV_SRC("ours: intr.c pnvio_intr (rnndb io/pnvio.xml I2C_INTR, UNK_INTR)");
    stat = nv_rd32(c, NV50_PNVIO_I2C_INTR) & nv_rd32(c, NV50_PNVIO_I2C_INTR_EN);
    if (stat) {
        os_err("pnvio: I2C interrupt %08x, no handler: masking it in I2C_INTR_EN", stat);
        nv_mask(c, NV50_PNVIO_I2C_INTR_EN, stat, 0);
    }
    stat = nv_rd32(c, NV50_PNVIO_UNK_INTR) & nv_rd32(c, NV50_PNVIO_UNK_INTR_EN);
    if (stat) {
        os_err("pnvio: UNK interrupt %08x, no handler: masking it in UNK_INTR_EN", stat);
        nv_mask(c, NV50_PNVIO_UNK_INTR_EN, stat, 0);
    }
}

/* subdev/bus/nv50.c nv50_bus_intr (no therm subdev here: its alarm is
 * acknowledged and logged) */
static void bus_intr(struct nv50_core *c)
{
    u32 stat;
    NV_SRC("subdev/bus/nv50.c:57 nv50_bus_intr");
    stat = nv_rd32(c, NV_PBUS_INTR) & nv_rd32(c, NV_PBUS_INTR_EN);
    if (stat & NV_PBUS_INTR_MMIO_FAULT) {
        u32 addr, data;
        NV_SRC("subdev/bus/nv50.c:60 nv50_bus_intr");
        addr = nv_rd32(c, NV_PTIMER_MMIO_FAULT_ADDRESS);
        NV_SRC("subdev/bus/nv50.c:61 nv50_bus_intr");
        data = nv_rd32(c, NV_PTIMER_MMIO_FAULT_DATA);
        os_err("bus: MMIO %s of %08x FAULT at %06x", (addr & 0x00000002) ? "write" : "read", data,
               addr & 0x00fffffc);
        stat &= ~NV_PBUS_INTR_MMIO_FAULT;
        NV_SRC("subdev/bus/nv50.c:68 nv50_bus_intr");
        nv_wr32(c, NV_PBUS_INTR, NV_PBUS_INTR_MMIO_FAULT);
    }
    if (stat & NV_PBUS_INTR_THERM_ALARM) {
        os_warn("bus: therm alarm (no therm handler here)");
        stat &= ~NV_PBUS_INTR_THERM_ALARM;
        NV_SRC("subdev/bus/nv50.c:76 nv50_bus_intr");
        nv_wr32(c, NV_PBUS_INTR, NV_PBUS_INTR_THERM_ALARM);
    }
    if (stat) {
        os_err("bus: intr %08x", stat);
        NV_SRC("subdev/bus/nv50.c:81 nv50_bus_intr");
        nv_mask(c, NV_PBUS_INTR_EN, stat, 0);
    }
}

/* mc/g84.c g84_mc_intrs masks */
#define G84_MC_INTR_GR      0x00001000u
#define G84_MC_INTR_FB      0x0002d101u
#define G84_MC_INTR_TIMER   0x00100000u
#define G84_MC_INTR_FIFO    0x00000100u
#define G84_MC_INTR_PNVIO   0x00200000u   /* GPIO and I2C share it */
#define G84_MC_INTR_BUS     0x10000000u
#define G84_MC_INTR_DISP    0x04000000u   /* NV_PMC_INTR_HOST_PDISPLAY; handled once disp/disp.c owns the engine */

/* the other g84_mc_intrs sources, for the log */
static const struct nv50_bitfield g84_mc_unhandled[] = {
    { 0x04000000, "DISP" }, { 0x00020000, "VP" }, { 0x00008000, "BSP" },
    { 0x00004000, "CIPHER" }, { 0x00000001, "MPEG" }, { 0, NULL }
};

/* The storm guard (ours; docs/history/plans/display-recovery-plan.md G1; Linux
 * has the same for unhandled lines only, kernel/irq/spurious.c). A source
 * a handler counts as handled but that is still set after it keeps the
 * level-triggered line asserted: the re-arm takes the interrupt again at
 * once, for ever, and nothing else runs (the VxD's irq_service claims it
 * every time). NV50_INTR_STUCK passes in a row with a handled source still
 * pending (NV50_DISP_INTR_STORM's value; 1000 passes of a level-triggered
 * line take milliseconds) and the source is treated as an unhandled one:
 * logged as errors with the units' status and enable words, the PMC
 * master enable left off, fences, traps and the display supervisor poll
 * from then on. nv50_disp_hooks.stuck_passes replaces the count (the
 * VxD's DispTest kind 6). */
#define NV50_INTR_STUCK     1000u

static const struct { u32 pmc; const char *name; u32 intr, en; } stuck_unit[] = {
    { G84_MC_INTR_GR,    "PGRAPH", NV_PGRAPH_INTR, NV_PGRAPH_INTR_EN },
    { G84_MC_INTR_FIFO,  "PFIFO",  NV_PFIFO_INTR,  NV_PFIFO_INTR_EN },
    { G84_MC_INTR_TIMER, "PTIMER", NV_PTIMER_INTR, NV_PTIMER_INTR_EN },
    { G84_MC_INTR_PNVIO, "PNVIO",  NV50_PNVIO_GPIO_INTR_0, NV50_PNVIO_GPIO_INTR_EN_0 },
    { G84_MC_INTR_BUS,   "PBUS",   NV_PBUS_INTR,   NV_PBUS_INTR_EN },
};

/* in interrupt context, under os_lock: os_log is built for that (whole
 * lines under cli, the VxD's ring and COM1) */
static void intr_storm(struct nv50_core *c, u32 stat, u32 stuck, u32 passes)
{
    u32 i;
    os_err("intr: STORM: PMC source(s) %08x still pending after their handler, %u passes in a row: PMC interrupts "
           "OFF, fences, traps and the display poll from now on", stuck, passes);
    os_err("intr: PMC_INTR_HOST %08x (%08x at the start of the pass), PMC_INTR_EN_HOST %08x (unarmed during the pass)",
           nv_rd32(c, NV_PMC_INTR_HOST), stat, nv_rd32(c, NV_PMC_INTR_EN_HOST));
    for (i = 0; i < NV_ARRAY_SIZE(stuck_unit); i++)
        if (stuck & stuck_unit[i].pmc)
            os_err("intr: %s INTR %08x INTR_EN %08x", stuck_unit[i].name, nv_rd32(c, stuck_unit[i].intr),
                   nv_rd32(c, stuck_unit[i].en));
    if (stuck & G84_MC_INTR_DISP) nv50_disp_log_storm(c);
}

/* core/intr.c nvkm_intr with mc/nv04.c's unarm/pending/rearm */
static void nv50_intr_locked(struct nv50_core *c)
{
    u32 stat, handled = 0;

    nv_wr32(c, NV_PMC_INTR_EN_HOST, 0x00000000);   /* nv04_mc_intr_unarm */
    (void)nv_rd32(c, NV_PMC_INTR_EN_HOST);
    stat = nv_rd32(c, NV_PMC_INTR_HOST);            /* nv04_mc_intr_pending */
    if (!stat) {
        c->intr_stuck_n = 0;
        goto done;
    }
    /* Check that GPU is still on the bus by reading NV_PMC_BOOT_0. */
    if (nv_rd32(c, NV_PMC_ID) == 0xffffffff) {
        os_err("intr: PMC_BOOT_0 reads ffffffff, card fell off the bus");
        goto done;
    }

    if (stat & G84_MC_INTR_GR)    { nv50_gr_intr(c);   handled |= G84_MC_INTR_GR; }
    if (stat & G84_MC_INTR_FB)    { nv50_fb_intr(c); }
    if (stat & G84_MC_INTR_TIMER) { timer_intr(c);     handled |= G84_MC_INTR_TIMER; }
    if (stat & G84_MC_INTR_FIFO)  { nv50_fifo_intr(c); handled |= G84_MC_INTR_FIFO; }
    if (stat & G84_MC_INTR_PNVIO) { pnvio_intr(c);     handled |= G84_MC_INTR_PNVIO; }
    if (stat & G84_MC_INTR_BUS)   { bus_intr(c);       handled |= G84_MC_INTR_BUS; }
    if (stat & G84_MC_INTR_DISP) {
        if (c->disp) {
            nv50_disp_intr(c);
        } else {
            /* Ours (M7): nobody owns the engine, it was released for the
             * VBIOS (a DOS box) or never taken, and something (the VBIOS
             * enabling interrupts for its INT 10h) raised a PDISPLAY
             * interrupt with the enables we left at 0. Silence the engine's
             * enables, once and loudly, rather than turn every PMC
             * interrupt off for the rest of the session. Nothing is acked:
             * the status bits are the VBIOS's (it polls INTR_1 bit 8 for
             * its own handover; the line drops with the enables). */
            u32 i0 = nv_rd32(c, NV_PDISPLAY_INTR_0), i1 = nv_rd32(c, NV_PDISPLAY_INTR_1);
            nv_wr32(c, 0x61002c, 0);
            nv_wr32(c, NV_PDISPLAY_INTR_EN_0, 0);
            if (!c->disp_orphan_intr++)
                os_warn("intr: PDISPLAY interrupt (INTR_0 %08x INTR_1 %08x) with no owner of the engine: enables cleared, nothing acked",
                        i0, i1);
        }
        handled |= G84_MC_INTR_DISP;
    }

    if (stat & ~handled) {
        /* A unit we have no handler (and no nouveau-sourced mask) for: the
         * PMC has only the master enable, so the line stays asserted. Stop
         * taking interrupts; fences and traps are polled from here on. */
        u32 fresh = stat & ~handled & ~c->intr_unhandled;
        if (fresh) {    /* once per source: the polled waits come through here again and again */
            char buf[96];
            nv50_snprintbf(buf, sizeof buf, g84_mc_unhandled, fresh);
            os_err("intr: unhandled PMC sources %08x [%s]; PMC interrupts OFF, fences and traps poll from now on",
                   fresh, buf);
            c->intr_unhandled |= fresh;
        }
        c->have_irq = NV_FALSE;
        return;   /* stays unarmed */
    }
    /* the storm guard (above): only while the line is ours to re-arm */
    if (c->have_irq) {
        u32 stuck = nv_rd32(c, NV_PMC_INTR_HOST) & handled;
        u32 max = nv50_disp_hooks.stuck_passes ? nv50_disp_hooks.stuck_passes : NV50_INTR_STUCK;
        if (!stuck) {
            c->intr_stuck_n = 0;
        } else if (++c->intr_stuck_n >= max) {
            intr_storm(c, stat, stuck, c->intr_stuck_n);
            c->intr_unhandled |= stuck;
            c->intr_stuck_n = 0;
            c->have_irq = NV_FALSE;
            return;   /* stays unarmed: irq_service answers "not ours" from now on */
        }
    }
done:
    if (c->have_irq)
        nv_wr32(c, NV_PMC_INTR_EN_HOST, NV_PMC_INTR_EN_HOST_HARDWARE);   /* nv04_mc_intr_rearm */
}

void nv50_intr(struct nv50_core *c)
{
    os_lock();
    nv50_intr_locked(c);
    os_unlock();
}

static void intr_handler(void *ctx)
{
    nv50_intr((struct nv50_core *)ctx);
}

/* engine/device/base.c nvkm_device_init -> core/intr.c nvkm_intr_rearm */
int nv50_intr_init(struct nv50_core *c)
{
    if (os_irq_hook(intr_handler, c)) {
        os_warn("no IRQ; fences will poll only");
        c->have_irq = NV_FALSE;
        return NV50_OK;
    }
    c->have_irq = NV_TRUE;
    NV_SRC("subdev/mc/nv04.c:78 nv04_mc_intr_rearm");
    nv_wr32(c, NV_PMC_INTR_EN_HOST, NV_PMC_INTR_EN_HOST_HARDWARE);
    return NV50_OK;
}

void nv50_intr_fini(struct nv50_core *c)
{
    /* engine/device/base.c nvkm_device_fini: nvkm_intr_unarm, armed by us
     * or not (a polled core may have found the enable set by somebody
     * else's storm-state; it survives a bus reset and the POST) */
    os_lock();
    NV_SRC("subdev/mc/nv04.c:88 nv04_mc_intr_unarm");
    nv_wr32(c, NV_PMC_INTR_EN_HOST, 0x00000000);
    (void)nv_rd32(c, NV_PMC_INTR_EN_HOST);
    c->have_irq = NV_FALSE;
    os_unlock();
    /* not under the lock: unhooking waits for a running handler, which
     * may be waiting for the lock (linux_vfio.c joins its IRQ thread) */
    os_irq_unhook();
}

/* ---------------------------------------------------------------- hang dump */

/* CLAUDE.md rule 7: everything is read and logged before anything is
 * written. Only the VM fault decode (fb/nv50.c) acknowledges, after it has
 * logged, because selecting the fault words requires writing 0x100c90. */
static void nv50_dump_hang_state_locked(struct nv50_core *c, u32 chan)
{
    struct nv50_chan *ch = (chan && chan < NV50_MAX_CHANNELS && c->chans[chan].active) ? &c->chans[chan] : NULL;
    u32 state;

    os_err("--- hang state, channel %u ---", chan);
    os_err("PMC_INTR %08x EN %08x ENABLE %08x", nv_rd32(c, NV_PMC_INTR_HOST),
           nv_rd32(c, NV_PMC_INTR_EN_HOST), nv_rd32(c, NV_PMC_ENABLE));
    state = nv_rd32(c, NV_PFIFO_CACHE1_DMA_STATE);
    os_err("PFIFO INTR %08x EN %08x CACHES %08x PUSH1 %08x (chid %u) PULL0 %08x",
           nv_rd32(c, NV_PFIFO_INTR), nv_rd32(c, NV_PFIFO_INTR_EN), nv_rd32(c, NV_PFIFO_CACHES),
           nv_rd32(c, NV_PFIFO_CACHE1_PUSH1), nv_rd32(c, NV_PFIFO_CACHE1_PUSH1) & 127,
           nv_rd32(c, NV_PFIFO_CACHE1_PULL0));
    os_err("PFIFO DMA get %x%08x put %x%08x ib_get %08x ib_put %08x state %08x (err: %s) push %08x",
           nv_rd32(c, NV_PFIFO_CACHE1_DMA_GET_HIGH), nv_rd32(c, NV_PFIFO_CACHE1_DMA_GET),
           nv_rd32(c, NV_PFIFO_CACHE1_DMA_PUT_HIGH), nv_rd32(c, NV_PFIFO_CACHE1_DMA_PUT),
           nv_rd32(c, NV_PFIFO_CACHE1_IB_GET), nv_rd32(c, NV_PFIFO_CACHE1_IB_PUT),
           state, dma_state_err(state), nv_rd32(c, NV_PFIFO_CACHE1_DMA_PUSH));
    os_err("PFIFO playlist %08x len %08x", nv_rd32(c, NV_PFIFO_CACHE1_PLAYLIST),
           nv_rd32(c, NV_PFIFO_CACHE1_PLAYLIST_LEN));
    if (ch) {
        os_err("chan %u (%s, owner %08x%s): table %08x IB_GET %08x IB_PUT %08x (sw put %08x)%s", chan,
               nv50_client_name(ch->client_type), ch->owner, ch->orphan ? ", destroyed" : "",
               nv_rd32(c, NV_PFIFO_CHAN_TABLE(chan)), nv_rd32(c, NV_USER_DMA_IB_GET(chan)),
               nv_rd32(c, NV_USER_DMA_IB_PUT(chan)), ch->ib_put, ch->errored ? " ERRORED" : "");
    }
    nv50_gr_dump(c);
    os_err("PFB_VM_FAULT %08x", nv_rd32(c, NV_PFB_MMU_VM_FAULT));
    nv50_fb_intr(c);
    os_err("--- end of hang state ---");
}

void nv50_dump_hang_state(struct nv50_core *c, u32 chan)
{
    os_lock();
    nv50_dump_hang_state_locked(c, chan);
    os_unlock();
}
