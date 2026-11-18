/* SPDX-License-Identifier: MIT */
/*
 * gr.c - PGRAPH: interrupt/trap registers, ctxprog code upload, the
 * per-channel engine context binding check, object binding, and the
 * classes the model executes: G80_M2MF (0x5039) linear copies, G80_2D
 * (0x502d) solid rectangles and blits on pitch-linear 32/16 bpp surfaces,
 * G84_3D (0x8297) query writes, plus the NOTIFY mechanism of every class.
 * It does not run ctxprogs, shaders or 3D rendering.
 *
 * Sources: rnndb graph/g80_pgraph/pgraph.xml (registers, INTR/TRAP docs),
 * graph/nv_m2mf.xml, graph/g80_2d.xml, graph/g80_3d.xml (methods and their
 * docs), g80_defs.xml (G80_SURFACE_FORMAT, G80_QUERY, DATA_ERROR codes);
 * envytools docs/hw/graph/intro.rst (notifiers, NOTIFY, DMA_NOTIFY, NOP),
 * docs/hw/memory/g80-vm.rst (G84 engine context DMA object at 0x20),
 * docs/hw/fifo/puller.rst (FIFO objects: class in the first 16 bits).
 * docs/hw/graph/tesla/pgraph.rst, ctxctl.rst and m2mf.rst are "todo".
 */
#include "sg_internal.h"

#include <stdlib.h>
#include <string.h>

/* Interrupts that stop PGRAPH until the host acknowledges them (model
 * choice: these report a failed command; the others are completion
 * notifications). */
#define GR_STALL_BITS (NV_PGRAPH_INTR_ILLEGAL_MTHD | NV_PGRAPH_INTR_ILLEGAL_CLASS | \
                       NV_PGRAPH_INTR_DOUBLE_NOTIFY | NV_PGRAPH_INTR_CONTEXT_SWITCH | \
                       NV_PGRAPH_INTR_DATA_ERROR | NV_PGRAPH_INTR_TRAP)

int sg_gr_line(const struct simgpu *g)
{
    return (g->gr_intr & g->gr_intr_en) != 0;
}

void sg_gr_reset(struct simgpu *g)
{
    memset(&g->regs[0x400000 >> 2], 0, 0x10000);
    g->gr_intr = g->gr_intr_en = g->gr_trap = g->gr_trap_en = 0;
    memset(g->ctxprog, 0, sizeof(g->ctxprog));
    g->ctx_index = g->ctx_len = 0;
    g->gr_cur = -1;
    g->gr_cur_desc = 0;
}

void sg_gr_kick(struct simgpu *g, u32 desc)
{
    if (g->gr_cur >= 0) {
        const struct sg_chan *ch = &g->chan[g->gr_cur];
        if (ch->inst == sg_desc_addr(desc) && ch->inst_tgt == sg_desc_tgt(desc)) {
            g->gr_cur = -1;
            g->gr_cur_desc &= ~NV_PGRAPH_CTXCTL_CUR_VALID;
        }
    }
}

void sg_gr_chan_gone(struct simgpu *g, struct sg_chan *ch)
{
    if (g->gr_cur == (int)ch->id) {
        g->gr_cur = -1;
        g->gr_cur_desc &= ~NV_PGRAPH_CTXCTL_CUR_VALID;
    }
}

static void trapped(struct simgpu *g, u32 subc, u32 mthd, u32 data)
{
    g->regs[NV_PGRAPH_TRAPPED_ADDR >> 2] = (mthd & 0x1ffc) | (subc & 7) << 16;
    g->regs[NV_PGRAPH_TRAPPED_DATA_LOW >> 2] = data;
}

static int data_error(struct simgpu *g, struct sg_chan *ch, u32 subc, u32 mthd, u32 data,
                      u32 code, const char *what)
{
    g->regs[NV_PGRAPH_DATA_ERROR >> 2] = code;
    g->gr_intr |= NV_PGRAPH_INTR_DATA_ERROR;
    trapped(g, subc, mthd, data);
    sg_error(g, SIMGPU_ERR_GR_DATA, ch->id, mthd, data, what);
    return SG_FAIL;
}

/* A PGRAPH memory access faulted: TRAP (pgraph.xml: "A PGRAPH command
 * failed in the middle of execution. TRAP register will tell you which
 * subunit reports the trap"), gated by TRAP_EN. */
static int trap(struct simgpu *g, struct sg_chan *ch, u32 subc, u32 mthd, u32 data, u32 unit, const char *what)
{
    if (g->gr_trap_en & unit) {
        g->gr_trap |= unit;
        g->gr_intr |= NV_PGRAPH_INTR_TRAP;
    }
    trapped(g, subc, mthd, data);
    sg_error(g, SIMGPU_ERR_GR_TRAP, ch->id, mthd, unit, what);
    return SG_FAIL;
}

/* ------------------------------------------------------------ registers */

u32 sg_gr_rd(struct simgpu *g, u32 off)
{
    switch (off) {
    case NV_PGRAPH_INTR: return g->gr_intr;
    case NV_PGRAPH_INTR_EN: return g->gr_intr_en;
    case NV_PGRAPH_TRAP: return g->gr_trap;
    case NV_PGRAPH_TRAP_EN: return g->gr_trap_en;
    case NV_PGRAPH_CTXCTL_CUR: return g->gr_cur_desc;
    case NV_PGRAPH_CTXCTL_INDEX:
    case NV_PGRAPH_CTXCTL_DATA:
        return 0;           /* access="w" in rnndb */
    case NV_PGRAPH_STATUS:
        return 0;           /* the model executes synchronously: always idle */
    }
    return g->regs[off >> 2];
}

void sg_gr_wr(struct simgpu *g, u32 off, u32 v)
{
    switch (off) {
    case NV_PGRAPH_INTR:
        g->gr_intr &= ~v;   /* pgraph.xml: "Write 1 to a bit to reset it" */
        return;
    case NV_PGRAPH_INTR_EN:
        g->gr_intr_en = v;
        return;
    case NV_PGRAPH_TRAP:
        g->gr_trap &= ~v;
        return;
    case NV_PGRAPH_TRAP_EN:
        g->gr_trap_en = v;
        return;
    case NV_PGRAPH_CTXCTL_INDEX:
        /* pgraph.xml: "Code upload index. Selects address to write in
         * ctxprog code, counted in insns." */
        g->ctx_index = v;
        return;
    case NV_PGRAPH_CTXCTL_DATA:
        /* "Writes given insn to code storage and autoincrements upload
         * index." The code RAM holds 512 instructions: envytools
         * envydis/ctx.c header comment, "PC has 9 valid bits. So you can
         * have ctxprogs of max. 512 insns." (nouveau ctxnv50.c agrees:
         * ctxprog_max = 512, docs/hw/ctxprog.md). */
        if (g->ctx_index >= SG_CTXPROG_MAX) {
            sg_error(g, SIMGPU_ERR_CTXPROG, g->ctx_index, v, 0, "ctxprog upload over 512 words");
            g->ctx_index++;
            return;
        }
        g->ctxprog[g->ctx_index++] = v;
        if (g->ctx_index > g->ctx_len)
            g->ctx_len = g->ctx_index;
        return;
    case NV_PGRAPH_CTXCTL_CUR:
        g->gr_cur_desc = v;
        if (!(v & NV_PGRAPH_CTXCTL_CUR_VALID))
            g->gr_cur = -1;
        return;
    case NV_PGRAPH_STATUS:
        sg_error(g, SIMGPU_ERR_MMIO_READONLY, off, v, 0, "write to PGRAPH.STATUS");
        return;
    }
    g->regs[off >> 2] = v;
}

/* ------------------------------------------------------------ context */

/* Can PGRAPH take a method from channel ch now? Performs the context
 * switch to ch if needed: the channel's PGRAPH engine context is the DMA
 * object at offset 0x20 of the G84 channel structure (g80-vm.rst, fifo
 * engine context DMA objects, "0x0002 0x00020 all PGRAPH"). The model
 * checks that it is there and usable, that a ctxprog was uploaded, and
 * that automatic context switches are on (pgraph.xml DEBUG_3
 * HW_CONTEXT_SWITCH; INTR.CONTEXT_SWITCH "PGRAPH needs a context switch,
 * and automatic context switches are disabled"). It does not run the
 * ctxprog. */
int sg_gr_ready(struct simgpu *g, struct sg_chan *ch)
{
    struct sg_dmaobj o;
    if (!(g->pmc_enable & NV_PMC_ENABLE_PGRAPH))
        return 0;
    /* pgraph.xml FIFO.CONTROL.PULL: "Enables executing commands incoming
     * through DISPATCH_CMD." */
    if (!(g->regs[NV_PGRAPH_FIFO_CONTROL >> 2] & 1))
        return 0;
    if (g->gr_intr & GR_STALL_BITS)
        return 0;
    if (g->gr_cur == (int)ch->id)
        return 1;
    if (ch->gr_bad)
        return 0;
    if (!(g->regs[NV_PGRAPH_DEBUG_3 >> 2] & NV_PGRAPH_DEBUG_3_HW_CONTEXT_SWITCH)) {
        g->gr_intr |= NV_PGRAPH_INTR_CONTEXT_SWITCH;
        return 0;
    }
    if (g->ctx_len == 0) {
        sg_error(g, SIMGPU_ERR_CTXPROG, ch->id, 0, 0, "PGRAPH context switch but no ctxprog was uploaded");
        ch->gr_bad = 1;
        return 0;
    }
    sg_dmaobj_read(g, ch->inst, ch->inst_tgt, 0x20 >> 4, &o);
    if (o.w[0] == 0 && o.w[1] == 0 && o.w[2] == 0) {
        sg_error(g, SIMGPU_ERR_GR_CONTEXT, ch->id, (u32)ch->inst, 0,
                 "channel has no PGRAPH engine context (channel structure + 0x20 is empty)");
        ch->gr_bad = 1;
        return 0;
    }
    if (o.target == 0)  /* DMA object TARGET: 0 VM, 1 VRAM, 2/3 SYSRAM */
        sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, ch->id, o.w[0], 0,
                "paged PGRAPH engine context: no source says whether that works");
    if (o.limit < o.base + 0xfff) {
        sg_error(g, SIMGPU_ERR_GR_CONTEXT, ch->id, (u32)o.base, (u32)o.limit,
                 "PGRAPH engine context smaller than one page");
        ch->gr_bad = 1;
        return 0;
    }
    if (o.target == 1) {
        u64 tail0 = g->vram_size - g->rsvd_tail;
        if (o.base >= g->vram_size || o.base < g->rsvd_head || o.base >= tail0) {
            sg_error(g, SIMGPU_ERR_GR_CONTEXT, ch->id, (u32)o.base, (u32)(o.base >> 32),
                     "PGRAPH engine context starts outside usable VRAM");
            ch->gr_bad = 1;
            return 0;
        }
        if (o.limit >= tail0)
            sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, ch->id, (u32)o.limit, (u32)(o.limit >> 32),
                    "PGRAPH engine context limit (as documented) reaches into VBIOS-owned VRAM");
    }
    g->gr_cur = (int)ch->id;
    g->gr_cur_desc = (u32)(ch->inst >> 12) | ch->inst_tgt << 28 | NV_PGRAPH_CTXCTL_CUR_VALID;
    return 1;
}

/* ------------------------------------------------------------ objects */

static int kind_of(u32 cls)
{
    switch (cls) {
    case NV50_M2MF_CLASS: return SG_K_M2MF;
    case NV50_2D_CLASS:   return SG_K_2D;
    case NV50_3D_CLASS:   return SG_K_3D;
    /* NV50_COMPUTE: not in the rnndb snapshot; nouveau
     * include/nvif/class.h and gr/g84.c sclass. Recorded only. */
    case 0x50c0:          return SG_K_COMPUTE;
    default:              return SG_K_NONE;
    }
}

static struct sg_grclass *gk(struct sg_chan *ch, int kind)
{
    if (!ch->gr) {
        ch->gr = calloc(1, sizeof(*ch->gr));
        if (!ch->gr)
            abort();
    }
    return &ch->gr->k[kind];
}

/* OBJECT method on a PGRAPH subchannel. puller.rst: the object address
 * from RAMHT is passed to the engine; "The first few bits of a FIFO object
 * determine its 'class'. Class is ... 16 bits on NV40:GF100." The class
 * list the G92 accepts: model follows nouveau here:
 * nvkm/engine/gr/g84.c:g84_gr sclass (NULL 0x30, 0x502d, 0x5039, 0x50c0,
 * 0x8297), no independent source. */
int sg_gr_bind(struct simgpu *g, struct sg_chan *ch, u32 subc, u32 addr)
{
    u32 w = sg_inst_rd32(g, ch->inst_tgt, ch->inst + ((u64)addr << 4));
    u32 cls = w & 0xffff;
    int k;
    if (ch->gr && ch->gr->notify_pending) {
        /* intro.rst: NOTIFY "followed by ... an object bind" is an error
         * (CTXSW_NOTIFY); rnndb has no matching G80 INTR bit. The pending
         * notifier is dropped. */
        sg_error(g, SIMGPU_ERR_GR_NOTIFY, ch->id, subc, cls, "object bind while a NOTIFY is pending");
        ch->gr->notify_pending = 0;
    }
    if (cls == 0x30) {
        ch->cls[subc] = cls;
        return SG_OK;
    }
    k = kind_of(cls);
    if (k == SG_K_NONE) {
        g->gr_intr |= NV_PGRAPH_INTR_ILLEGAL_CLASS;
        trapped(g, subc, 0, addr);
        sg_error(g, SIMGPU_ERR_GR_CLASS, ch->id, subc, cls, "object of a class G92 PGRAPH does not have");
        ch->cls[subc] = 0;
        return SG_FAIL;
    }
    ch->cls[subc] = cls;
    gk(ch, k);
    return SG_OK;
}

/* ------------------------------------------------------------ helpers */

static struct sg_vmctx gctx(const struct sg_chan *ch, u32 client, u32 sub)
{
    struct sg_vmctx c;
    c.inst = ch->inst;
    c.inst_tgt = ch->inst_tgt;
    c.eng = NV_G80_VM_ENGINE_PGRAPH;
    c.client = client;
    c.sub = sub;
    return c;
}

#define SLOT(m) (((m) - NV50_2D_DMA_NOTIFY) >> 2)  /* DMA slots from 0x180 */
#define M(k, mthd) ((k)->m[(mthd) >> 2])

/* intro.rst "Notifiers": 16 bytes at idx*0x10 of the notify DMA object:
 * 64-bit PTIMER timestamp, then two zero words. DMA slot 0/3/1 NOTIFY. */
static int write_notifier(struct simgpu *g, struct sg_chan *ch, struct sg_grclass *k, u32 off)
{
    struct sg_vmctx c = gctx(ch, NV_G80_VM_CLIENT_DISPATCH, 1);
    u8 b[16];
    u64 t = sg_ptimer(g);
    sg_wr32le(b, (u32)t);
    sg_wr32le(b + 4, (u32)(t >> 32));
    sg_wr32le(b + 8, 0);
    sg_wr32le(b + 12, 0);
    return sg_dma_write(g, &c, &k->dma[SLOT(NV50_2D_DMA_NOTIFY)], off, b, 16);
}

static int fmt_bpp(u32 f)
{
    switch (f) {
    case NV_G80_SURFACE_FORMAT_BGRA8_UNORM:     /* A8R8G8B8 */
    case NV_G80_SURFACE_FORMAT_BGRX8_UNORM:     /* X8R8G8B8 */
        return 4;
    case NV_G80_SURFACE_FORMAT_B5G6R5_UNORM:    /* R5G6B5 */
        return 2;
    default:
        return 0;
    }
}

/* ------------------------------------------------------------ M2MF */

/* Copy LINE_COUNT lines of LINE_LENGTH_IN bytes from OFFSET_IN (through
 * DMA_BUFFER_IN, PITCH_IN apart) to OFFSET_OUT (DMA_BUFFER_OUT, PITCH_OUT).
 * m2mf.rst is "todo" and rnndb only names the methods. A write to
 * BUF_NOTIFY starts the transfer: NVIDIA's class header (nouveau
 * include/nvhw/class/cl5039.h) has BUFFER_NOTIFY as the only action method
 * besides NO_OPERATION (all others are SET_*), TYPE WRITE_ONLY 0 /
 * WRITE_THEN_AWAKEN 1, and FORMAT IN/OUT "ONE"; Mesa
 * nv50/nv50_transfer.c:nv50_m2mf_transfer_rect ends every copy with it. */
static int m2mf_exec(struct simgpu *g, struct sg_chan *ch, u32 subc, struct sg_grclass *k, u32 data)
{
    u64 src = M(k, NV50_M2MF_OFFSET_IN) | (u64)(M(k, NV50_M2MF_OFFSET_IN_HIGH) & 0xff) << 32;
    u64 dst = M(k, NV50_M2MF_OFFSET_OUT) | (u64)(M(k, NV50_M2MF_OFFSET_OUT_HIGH) & 0xff) << 32;
    s32 pin = (s32)M(k, NV50_M2MF_PITCH_IN), pout = (s32)M(k, NV50_M2MF_PITCH_OUT);
    u32 len = M(k, NV50_M2MF_LINE_LENGTH_IN), count = M(k, NV50_M2MF_LINE_COUNT);
    u32 fmt = M(k, NV50_M2MF_FORMAT), l;
    struct sg_vmctx cin = gctx(ch, NV_G80_VM_CLIENT_DISPATCH, 4);
    struct sg_vmctx cout = gctx(ch, NV_G80_VM_CLIENT_DISPATCH, 5);
    u8 *buf;

    if (M(k, NV50_M2MF_LAYOUT_IN) != NV50_M2MF_LAYOUT_IN_PITCH ||
        M(k, NV50_M2MF_LAYOUT_OUT) != NV50_M2MF_LAYOUT_OUT_PITCH) {
        sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, M(k, NV50_M2MF_LAYOUT_IN), M(k, NV50_M2MF_LAYOUT_OUT),
                "M2MF blocklinear layout (or LAYOUT_IN/OUT never set to PITCH): copy not executed");
        return SG_OK;
    }
    if (fmt != (NV50_M2MF_FORMAT_INPUT_INC_1 | NV50_M2MF_FORMAT_OUTPUT_INC_1)) {
        sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, fmt, 0,
                "M2MF FORMAT other than INPUT_INC_1|OUTPUT_INC_1: copy not executed");
        return SG_OK;
    }
    /* G80_PGRAPH_DATA_ERROR M2MF_LINE_LENGTH_EXCEEDS_PITCH_IN/OUT */
    if (count > 1 && len > (u32)(pin < 0 ? -pin : pin))
        return data_error(g, ch, subc, NV50_M2MF_BUF_NOTIFY, data,
                          NV_G80_PGRAPH_DATA_ERROR_M2MF_LINE_LENGTH_EXCEEDS_PITCH_IN, "M2MF line longer than PITCH_IN");
    if (count > 1 && len > (u32)(pout < 0 ? -pout : pout))
        return data_error(g, ch, subc, NV50_M2MF_BUF_NOTIFY, data,
                          NV_G80_PGRAPH_DATA_ERROR_M2MF_LINE_LENGTH_EXCEEDS_PITCH_OUT, "M2MF line longer than PITCH_OUT");
    buf = malloc(len ? len : 1);
    if (!buf)
        abort();
    for (l = 0; l < count; l++) {
        if (sg_dma_read(g, &cin, &k->dma[SLOT(NV50_M2MF_DMA_BUFFER_IN)], src + (s64)pin * l, buf, len) ||
            sg_dma_write(g, &cout, &k->dma[SLOT(NV50_M2MF_DMA_BUFFER_OUT)], dst + (s64)pout * l, buf, len)) {
            free(buf);
            return trap(g, ch, subc, NV50_M2MF_BUF_NOTIFY, data, NV_PGRAPH_TRAP_M2MF, "M2MF transfer faulted");
        }
    }
    free(buf);
    /* intro.rst: "M2MF notifiers are written on M2MF transfer completion.
     * M2MF notifiers cannot be turned off", at 0x10 of the notify object.
     * BUF_NOTIFY parameter 1 (cl5039.h WRITE_THEN_AWAKEN) also raises
     * INTR.BUFFER_NOTIFY ("You asked for m2mf transfer with interrupt after
     * finish", pgraph.xml). */
    if (k->dma[SLOT(NV50_2D_DMA_NOTIFY)].valid) {
        if (write_notifier(g, ch, k, 0x10))
            return trap(g, ch, subc, NV50_M2MF_BUF_NOTIFY, data, NV_PGRAPH_TRAP_M2MF, "M2MF notifier write faulted");
    } else {
        sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, ch->id, 0, 0,
                "M2MF transfer without DMA_NOTIFY (intro.rst: M2MF notifiers cannot be turned off)");
    }
    if (data == 1)
        g->gr_intr |= NV_PGRAPH_INTR_BUFFER_NOTIFY;
    return SG_OK;
}

/* ------------------------------------------------------------ 2D */

struct surf {
    u32 fmt, bpp, pitch, w, h;
    u64 addr;
    struct sg_dmaobj *dma;
};

static int get_surf(struct simgpu *g, struct sg_chan *ch, struct sg_grclass *k, int src, struct surf *s)
{
    u32 base = src ? NV50_2D_SRC_FORMAT : NV50_2D_DST_FORMAT;
    /* SRC_* mirror DST_* at +0x30 (rnndb g80_2d.xml) */
    s->fmt = k->m[(base + 0x00) >> 2];
    s->pitch = k->m[(base + 0x14) >> 2];
    s->w = k->m[(base + 0x18) >> 2];
    s->h = k->m[(base + 0x1c) >> 2];
    s->addr = k->m[(base + 0x24) >> 2] | (u64)(k->m[(base + 0x20) >> 2] & 0xff) << 32;
    /* DMA_DST 0x184, DMA_SRC 0x188 as in rnndb and NVIDIA cl502d.h
     * (SET_DST_CONTEXT_DMA 0x184, SET_SRC_CONTEXT_DMA 0x188); envytools
     * graph/2d/intro.rst lists them swapped, marked [XXX]. */
    s->dma = &k->dma[SLOT(src ? NV50_2D_DMA_SRC : NV50_2D_DMA_DST)];
    s->bpp = (u32)fmt_bpp(s->fmt);
    if (!k->m[(base + 0x04) >> 2]) {
        sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, src, 0,
                "2D surface not LINEAR (blocklinear, or *_LINEAR never set): operation not executed");
        return -1;
    }
    if (!s->bpp) {
        sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, src, s->fmt,
                "2D surface format not modelled (only BGRA8, BGRX8, B5G6R5): operation not executed");
        return -1;
    }
    return 0;
}

/* Clip [x0,x1)x[y0,y1) to the surface and, if CLIP_ENABLE, to the clip
 * rectangle. Clipping to the surface size is the model's assumption. */
static int clip(struct sg_grclass *k, const struct surf *d, s64 *x0, s64 *y0, s64 *x1, s64 *y1)
{
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
    if (*x1 > (s64)d->w) *x1 = d->w;
    if (*y1 > (s64)d->h) *y1 = d->h;
    if (M(k, NV50_2D_CLIP_ENABLE)) {
        s64 cx = (s32)M(k, NV50_2D_CLIP_X), cy = (s32)M(k, NV50_2D_CLIP_Y);
        s64 cx1 = cx + (s32)M(k, NV50_2D_CLIP_W), cy1 = cy + (s32)M(k, NV50_2D_CLIP_H);
        if (*x0 < cx) *x0 = cx;
        if (*y0 < cy) *y0 = cy;
        if (*x1 > cx1) *x1 = cx1;
        if (*y1 > cy1) *y1 = cy1;
    }
    return *x0 < *x1 && *y0 < *y1;
}

/* The per-pixel operation for a solid source. OPERATION and the ROP
 * formula are rnndb g80_2d.xml's: ROP(D,S,P) = ROP >> (D | S << 1 | P << 2)
 * & 1, bitwise. Supported: SRCCOPY, and ROP when the result does not
 * depend on the pattern. Returns -1 when not modelled. */
static int op_kind(struct sg_grclass *k, u32 *rop)
{
    u32 op = M(k, NV50_2D_OPERATION);
    if (op == NV50_2D_OPERATION_SRCCOPY) {
        *rop = 0xcc;
        return 0;
    }
    if (op == NV50_2D_OPERATION_ROP) {
        *rop = M(k, NV50_2D_ROP) & 0xff;
        if ((*rop & 0x0f) != (*rop >> 4))
            return -1;          /* uses the pattern */
        return 0;
    }
    return -1;
}

static u32 apply_rop(u32 rop, u32 d, u32 s)
{
    u32 r = 0, i;
    for (i = 0; i < 4; i++) {
        /* i = D | S << 1 over all bit positions at once */
        u32 dm = (i & 1) ? d : ~d, sm = (i & 2) ? s : ~s;
        if ((rop >> i) & 1)
            r |= dm & sm;
    }
    return r;
}

static int rows_rw(struct simgpu *g, struct sg_chan *ch, const struct surf *s, u32 sub,
                   s64 x, s64 y, u32 n, u8 *row, int wr)
{
    struct sg_vmctx c = gctx(ch, wr ? NV_G80_VM_CLIENT_PROP : NV_G80_VM_CLIENT_TEXTURE, sub);
    u64 a = s->addr + (u64)y * s->pitch + (u64)x * s->bpp;
    return wr ? sg_dma_write(g, &c, s->dma, a, row, n * s->bpp)
              : sg_dma_read(g, &c, s->dma, a, row, n * s->bpp);
}

static void put_px(u8 *p, u32 bpp, u32 v)
{
    if (bpp == 4) sg_wr32le(p, v);
    else { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
}

static u32 get_px(const u8 *p, u32 bpp)
{
    return bpp == 4 ? sg_rd32le(p) : (u32)p[0] | (u32)p[1] << 8;
}

/* DRAW_SHAPE RECTANGLES: each pair of submitted vertices spans one
 * rectangle; a vertex is submitted by every DRAW_POINT32_Y(j) write (NVIDIA
 * cl502d.h: RENDER_SOLID_PRIM_POINT_Y(j) is an action, POINT_SET_X(j)
 * state). That the second vertex is exclusive ([x0,x1) x [y0,y1)) is in no
 * source (envytools 2d/solid.rst G80 methods "todo", rnndb only names the
 * methods, Mesa never draws 2D rectangles): model's assumption, as the
 * DDX xf86-video-nouveau is remembered to use it (not in ref/,
 * unverified). Writing DRAW_SHAPE restarts the vertex count (also an
 * assumption). DST2D: DMA slot 0/b/c. */
static int fill_rect(struct simgpu *g, struct sg_chan *ch, u32 subc, struct sg_grclass *k, u32 mthd, u32 data)
{
    struct surf d;
    s64 x0 = k->vtx_x[0], y0 = k->vtx_y[0], x1 = k->vtx_x[1], y1 = k->vtx_y[1];
    u32 cfmt = M(k, NV50_2D_DRAW_COLOR_FORMAT), color = M(k, NV50_2D_DRAW_COLOR), rop, y;
    u8 *row;
    if (get_surf(g, ch, k, 0, &d))
        return SG_OK;
    if ((u32)fmt_bpp(cfmt) != d.bpp) {
        sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, cfmt, d.fmt,
                "DRAW_COLOR_FORMAT size differs from the destination format: conversion not modelled");
        return SG_OK;
    }
    if (op_kind(k, &rop)) {
        sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, M(k, NV50_2D_OPERATION), M(k, NV50_2D_ROP),
                "2D OPERATION/ROP not modelled for solid fills (SRCCOPY and pattern-free ROPs only)");
        return SG_OK;
    }
    if (x1 <= x0 || y1 <= y0) {
        sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, ch->id, (u32)x1, (u32)y1,
                "rectangle whose second vertex is not below-right of the first: the model draws nothing");
        return SG_OK;
    }
    if (!clip(k, &d, &x0, &y0, &x1, &y1))
        return SG_OK;
    row = malloc((size_t)(x1 - x0) * d.bpp);
    if (!row)
        abort();
    for (y = (u32)y0; y < (u32)y1; y++) {
        u32 x, n = (u32)(x1 - x0);
        if (rop != 0xcc && rows_rw(g, ch, &d, 0xc, x0, y, n, row, 0))
            goto fault;
        for (x = 0; x < n; x++) {
            u32 dv = rop != 0xcc ? get_px(row + x * d.bpp, d.bpp) : 0;
            put_px(row + x * d.bpp, d.bpp, apply_rop(rop, dv, color));
        }
        if (rows_rw(g, ch, &d, 0xc, x0, y, n, row, 1))
            goto fault;
    }
    free(row);
    return SG_OK;
fault:
    free(row);
    return trap(g, ch, subc, mthd, data, NV_PGRAPH_TRAP_PROP, "2D fill faulted");
}

/* Blit (SIFM-style "pixels from memory"): BLIT_DST_X/Y/W/H in destination
 * pixels, BLIT_DU_DX/DV_DY and BLIT_SRC_X/Y as 32.32 fixed point (INT is
 * the high word: Mesa nv50_surface.c:nv50_blit_eng2d writes du_dx then
 * du_dx >> 32). Writing BLIT_SRC_Y_INT starts it: NVIDIA cl502d.h calls it
 * PIXELS_FROM_MEMORY_SRC_Y0_INT, the only non-SET_ method of the group
 * (an action); Mesa nv50_surface.c:nv50_blit_eng2d writes it as the
 * "trigger". Point sampling:
 * CORNER samples at src + i * du, CENTER at src + (i + 1/2) * du (model's
 * assumption; for 1:1 blits both pick the same pixel). Source and
 * destination may overlap (the model reads the whole source first, as if
 * SAFE_OVERLAP were set). SRC2D: DMA slot 0/a/0. */
static int blit(struct simgpu *g, struct sg_chan *ch, u32 subc, struct sg_grclass *k, u32 data)
{
    struct surf d, s;
    s64 dx0 = (s32)M(k, NV50_2D_BLIT_DST_X), dy0 = (s32)M(k, NV50_2D_BLIT_DST_Y);
    s64 dx1 = dx0 + (s32)M(k, NV50_2D_BLIT_DST_W), dy1 = dy0 + (s32)M(k, NV50_2D_BLIT_DST_H);
    s64 du = (s64)((u64)M(k, NV50_2D_BLIT_DU_DX_INT) << 32 | M(k, NV50_2D_BLIT_DU_DX_FRACT));
    s64 dv = (s64)((u64)M(k, NV50_2D_BLIT_DV_DY_INT) << 32 | M(k, NV50_2D_BLIT_DV_DY_FRACT));
    s64 sx = (s64)((u64)M(k, NV50_2D_BLIT_SRC_X_INT) << 32 | M(k, NV50_2D_BLIT_SRC_X_FRACT));
    s64 sy = (s64)((u64)data << 32 | M(k, NV50_2D_BLIT_SRC_Y_FRACT));
    int center = (M(k, NV50_2D_BLIT_CONTROL) & NV50_2D_BLIT_CONTROL_ORIGIN__MASK) ==
                 NV50_2D_BLIT_CONTROL_ORIGIN_CENTER;
    u32 rop, w, h, i, j;
    s64 ox0 = dx0, oy0 = dy0;
    u8 *src, *row;
    int fault = 0;

    if (get_surf(g, ch, k, 0, &d) || get_surf(g, ch, k, 1, &s))
        return SG_OK;
    if (d.fmt != s.fmt) {
        sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, s.fmt, d.fmt, "blit with format conversion: not modelled");
        return SG_OK;
    }
    if (op_kind(k, &rop) || rop != 0xcc) {
        sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, M(k, NV50_2D_OPERATION), M(k, NV50_2D_ROP),
                "blit OPERATION other than SRCCOPY: not modelled");
        return SG_OK;
    }
    if (M(k, NV50_2D_BLIT_CONTROL) & NV50_2D_BLIT_CONTROL_FILTER__MASK)
        sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, 0, 0, "bilinear blit filter: the model point-samples");
    if (du != (s64)1 << 32 || dv != (s64)1 << 32)
        sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, ch->id, (u32)(du >> 16), (u32)(dv >> 16),
                "scaled blit: sampling positions are the model's assumption");
    if (!clip(k, &d, &dx0, &dy0, &dx1, &dy1))
        return SG_OK;
    w = (u32)(dx1 - dx0);
    h = (u32)(dy1 - dy0);
    src = malloc((size_t)w * h * d.bpp);
    row = malloc((size_t)(s.w ? s.w : 1) * s.bpp);
    if (!src || !row)
        abort();
    /* gather */
    for (j = 0; j < h && !fault; j++) {
        s64 vj = (s64)(dy0 - oy0 + j);
        s64 v = center ? sy + vj * dv + dv / 2 : sy + vj * dv;
        s64 py = v >> 32;
        if (py < 0 || py >= (s64)s.h) {
            sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, ch->id, (u32)py, 0, "blit source row outside the source surface");
            memset(src + (size_t)j * w * d.bpp, 0, (size_t)w * d.bpp);
            continue;
        }
        if (rows_rw(g, ch, &s, 0, 0, py, s.w, row, 0)) {
            fault = 1;
            break;
        }
        for (i = 0; i < w; i++) {
            s64 ui = (s64)(dx0 - ox0 + i);
            s64 u = center ? sx + ui * du + du / 2 : sx + ui * du;
            s64 px = u >> 32;
            u32 val = (px >= 0 && px < (s64)s.w) ? get_px(row + px * s.bpp, s.bpp) : 0;
            put_px(src + ((size_t)j * w + i) * d.bpp, d.bpp, val);
        }
    }
    /* scatter */
    for (j = 0; j < h && !fault; j++)
        if (rows_rw(g, ch, &d, 0xc, dx0, dy0 + j, w, src + (size_t)j * w * d.bpp, 1))
            fault = 1;
    free(src);
    free(row);
    if (fault)
        return trap(g, ch, subc, NV50_2D_BLIT_SRC_Y_INT, data, NV_PGRAPH_TRAP_PROP, "2D blit faulted");
    return SG_OK;
}

/* ------------------------------------------------------------ 3D query */

/* QUERY_GET, rnndb g80_3d.xml: MODE (WRITE_UNK0/SYNC/WRITE_UNK2), TYPE
 * QUERY ("Writes QUERY_ID at word 0, queried value at word 1") or COUNTER
 * ("Writes queried counter at word 0, zero at word 1"), SHORT ("writes
 * only the first word"), INTR. The full report is G80_QUERY (COUNTER,
 * RES, 64-bit TIME). Address: QUERY_ADDRESS_HIGH/LOW through DMA_QUERY
 * (DMA slot 0/3/2). Counters other than QUERY/ZERO read 0 (no rendering).
 * The alignment check (4 bytes short, 16 bytes full) is the model's. */
static int query_get(struct simgpu *g, struct sg_chan *ch, u32 subc, struct sg_grclass *k, u32 get)
{
    u64 addr = M(k, NV50_3D_QUERY_ADDRESS_LOW) | (u64)(M(k, NV50_3D_QUERY_ADDRESS_HIGH) & 0xff) << 32;
    u32 seq = M(k, NV50_3D_QUERY_SEQUENCE);
    int counter = (get & NV50_3D_QUERY_GET_TYPE__MASK) == NV50_3D_QUERY_GET_TYPE_COUNTER;
    int shrt = !!(get & NV50_3D_QUERY_GET_SHORT);
    u32 sel = (get >> 24) & 0xf;
    struct sg_vmctx c = gctx(ch, NV_G80_VM_CLIENT_DISPATCH, 2);
    u8 b[16];
    u64 t = sg_ptimer(g);

    if ((get & NV50_3D_QUERY_GET_MODE__MASK) == NV50_3D_QUERY_GET_MODE_SYNC) {
        sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, get, 0, "QUERY_GET MODE SYNC: not modelled, ignored");
        return SG_OK;
    }
    if (counter || sel != 0)
        sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, get, 0, "query/counter other than QUERY/ZERO: reports 0");
    if (addr & (shrt ? 3 : 15))
        return data_error(g, ch, subc, NV50_3D_QUERY_GET, get,
                          NV_G80_PGRAPH_DATA_ERROR_INVALID_ADDRESS_ALIGNMENT, "query address misaligned");
    sg_wr32le(b, counter ? 0 : seq);
    sg_wr32le(b + 4, 0);
    sg_wr32le(b + 8, (u32)t);
    sg_wr32le(b + 12, (u32)(t >> 32));
    if (sg_dma_write(g, &c, &k->dma[SLOT(NV50_3D_DMA_QUERY)], addr, b, shrt ? 4 : 16))
        return trap(g, ch, subc, NV50_3D_QUERY_GET, get, NV_PGRAPH_TRAP_DISPATCH, "query write faulted");
    if (get & NV50_3D_QUERY_GET_INTR)
        g->gr_intr |= NV_PGRAPH_INTR_QUERY;
    return SG_OK;
}

/* ------------------------------------------------------------ methods */

int sg_gr_method(struct simgpu *g, struct sg_chan *ch, u32 subc, u32 mthd, u32 data)
{
    int kind = kind_of(ch->cls[subc]);
    struct sg_grclass *k;
    struct sg_grchan *gc;
    int r = SG_OK, notify_mthd = 0;

    if (kind == SG_K_NONE)
        return SG_OK;   /* NULL object: recorded only */
    k = gk(ch, kind);
    gc = ch->gr;
    if (mthd >= 0x2000)
        return SG_OK;

    /* intro.rst: "It is an error if a NOTIFY method is followed by another
     * NOTIFY method, a DMA_NOTIFY method, an object bind, or a subchannel
     * switch." Only DOUBLE_NOTIFY has a G80 INTR bit (rnndb); for the
     * others the model reports an error and drops the pending notifier. */
    if (gc->notify_pending && mthd != NV50_2D_GRAPH_NOTIFY) {
        if (subc != gc->notify_subc) {
            sg_error(g, SIMGPU_ERR_GR_NOTIFY, ch->id, subc, gc->notify_subc,
                     "subchannel switch while a NOTIFY is pending");
            gc->notify_pending = 0;
        } else if (mthd == NV50_2D_DMA_NOTIFY) {
            sg_error(g, SIMGPU_ERR_GR_NOTIFY, ch->id, subc, data, "DMA_NOTIFY right after NOTIFY");
            gc->notify_pending = 0;
        }
    }
    k->m[mthd >> 2] = data;

    /* Methods common to all graph objects, intro.rst. */
    if (mthd == NV50_2D_GRAPH_NOTIFY) {
        notify_mthd = 1;
        if (gc->notify_pending) {
            g->gr_intr |= NV_PGRAPH_INTR_DOUBLE_NOTIFY;
            trapped(g, subc, mthd, data);
            sg_error(g, SIMGPU_ERR_GR_NOTIFY, ch->id, subc, data, "NOTIFY right after NOTIFY (DOUBLE_NOTIFY)");
            gc->notify_pending = 0;     /* intro.rst: "XXX: what state is changed?"; the model drops it */
            r = SG_FAIL;
        } else if (!k->dma[SLOT(NV50_2D_DMA_NOTIFY)].valid) {
            sg_error(g, SIMGPU_ERR_GR_NOTIFY, ch->id, subc, data, "NOTIFY without a notify DMA object");
            r = SG_FAIL;
        } else if (data > NV50_2D_GRAPH_NOTIFY_WRITE_AND_AWAKEN) {
            r = data_error(g, ch, subc, mthd, data, NV_G80_PGRAPH_DATA_ERROR_INVALID_VALUE,
                           "NOTIFY parameter > 1");
        } else {
            gc->notify_pending = 1;
            gc->notify_type = data;
            gc->notify_subc = subc;
            gc->notify_kind = kind;
        }
        return r;
    }
    if (mthd >= 0x180 && mthd < 0x200) {
        /* DMA object binding: data is the object's offset >> 4 from the
         * puller's RAMHT lookup. Classes 2/3/0x3d are DMA objects, 0x30 the
         * NULL object (puller.rst); anything else: DATA_ERROR INVALID_OBJECT. */
        struct sg_dmaobj *o = &k->dma[SLOT(mthd)];
        sg_dmaobj_read(g, ch->inst, ch->inst_tgt, data, o);
        if (o->cls != 2 && o->cls != 3 && o->cls != 0x3d && o->cls != 0x30) {
            o->valid = 0;
            return data_error(g, ch, subc, mthd, data, NV_G80_PGRAPH_DATA_ERROR_INVALID_OBJECT,
                              "DMA method bound an object that is not a DMA object");
        }
        notify_mthd = mthd == NV50_2D_DMA_NOTIFY;
    }

    switch (kind) {
    case SG_K_M2MF:
        if (mthd == NV50_M2MF_BUF_NOTIFY)
            r = m2mf_exec(g, ch, subc, k, data);
        break;
    case SG_K_2D:
        if (mthd == NV50_2D_DRAW_SHAPE) {
            k->vtx_n = 0;   /* model's assumption: a new mode starts a new primitive */
        } else if (mthd >= NV50_2D_DRAW_POINT32_X(0) && mthd < NV50_2D_DRAW_POINT32_X(64) &&
                   ((mthd - NV50_2D_DRAW_POINT32_X(0)) & 4)) {
            /* NVIDIA cl502d.h names DRAW_POINT32_X(j) SET_..._POINT_SET_X
             * (state) and DRAW_POINT32_Y(j) RENDER_SOLID_PRIM_POINT_Y (an
             * action): every Y write submits one vertex. */
            u32 idx = (mthd - NV50_2D_DRAW_POINT32_X(0)) >> 3;
            if (M(k, NV50_2D_DRAW_SHAPE) == NV50_2D_DRAW_SHAPE_RECTANGLES) {
                k->vtx_x[k->vtx_n] = (s32)M(k, NV50_2D_DRAW_POINT32_X(idx));
                k->vtx_y[k->vtx_n] = (s32)data;
                if (++k->vtx_n == 2) {
                    k->vtx_n = 0;
                    r = fill_rect(g, ch, subc, k, mthd, data);
                }
            } else {
                sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, M(k, NV50_2D_DRAW_SHAPE), 0,
                        "2D DRAW_SHAPE other than RECTANGLES: not drawn");
            }
        } else if (mthd == NV50_2D_DRAW_POINT16) {
            sg_warn(g, SIMGPU_ERR_UNMODELLED, ch->id, data, 0, "2D DRAW_POINT16: not drawn");
        } else if (mthd == NV50_2D_BLIT_SRC_Y_INT) {
            r = blit(g, ch, subc, k, data);
        }
        break;
    case SG_K_3D:
        if (mthd == NV50_3D_QUERY_GET)
            r = query_get(g, ch, subc, k, data);
        break;
    default:
        break;
    }

    /* intro.rst: "After every method other than NOTIFY and DMA_NOTIFY" a
     * pending notifier is written, then NOTIFY interrupt for type 1. */
    if (!notify_mthd && gc->notify_pending) {
        gc->notify_pending = 0;
        if (write_notifier(g, ch, &gc->k[gc->notify_kind], 0))
            return trap(g, ch, subc, mthd, data, NV_PGRAPH_TRAP_DISPATCH, "notifier write faulted");
        if (gc->notify_type == NV50_2D_GRAPH_NOTIFY_WRITE_AND_AWAKEN)
            g->gr_intr |= NV_PGRAPH_INTR_NOTIFY;
    }
    return r;
}
