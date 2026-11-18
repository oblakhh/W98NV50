/* SPDX-License-Identifier: MIT */
/*
 * vm.c - simgpu memory: physical VRAM/sysram access, DMA objects, the NV50
 * two-level page tables, per-engine TLBs, VM faults and the BAR1/BAR3 CPU
 * windows.
 *
 * Sources: envytools docs/hw/memory/g80-vm.rst (channels, DMA objects, page
 * tables, TLB flush), rnndb memory/g80_vm.xml (G80_DMAOBJ, G80_PDE, G80_PTE,
 * G80_VM_ENGINE/CLIENT/FAULT), bus/pbus.xml (HOST_MEM), docs/hw/bus/bars.rst.
 */
#include "sg_internal.h"

#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* ------------------------------------------------------------ physical */

static int vbios_owned(const struct simgpu *g, u64 a, u64 len)
{
    u64 tail0 = g->vram_size > g->rsvd_tail ? g->vram_size - g->rsvd_tail : 0;
    return a < g->rsvd_head || a + len > tail0;
}

static u8 *sys_find(struct simgpu *g, u64 bus, u64 len)
{
    u32 i;
    for (i = 0; i < g->nsys; i++) {
        const struct sg_sysmem *s = &g->sys[i];
        if (bus >= s->bus && bus - s->bus < s->size && len <= s->size - (bus - s->bus))
            return s->host + (bus - s->bus);
    }
    return NULL;
}

static int phys_access(struct simgpu *g, u32 tgt, u64 addr, void *buf, u32 len, int wr)
{
    u8 *p;
    switch (tgt) {
    case SG_TGT_VRAM:
        if (addr >= g->vram_size || len > g->vram_size - addr) {
            sg_error(g, SIMGPU_ERR_VRAM_RANGE, (u32)addr, (u32)(addr >> 32), len,
                     "physical VRAM access beyond the modelled VRAM size");
            if (!wr) memset(buf, 0, len);
            return -1;
        }
        if (wr && vbios_owned(g, addr, len))
            sg_error(g, SIMGPU_ERR_VBIOS_VRAM, (u32)addr, (u32)(addr >> 32), len,
                     "GPU-side write into VBIOS-owned VRAM (CLAUDE.md rule 6)");
        p = g->vram + addr;
        break;
    case SG_TGT_SYS:
    case SG_TGT_SYS_NS:
        p = sys_find(g, addr, len);
        if (!p) {
            sg_error(g, SIMGPU_ERR_SYSMEM_UNMAPPED, (u32)addr, (u32)(addr >> 32), len,
                     "GPU access to a system memory bus address nobody registered");
            if (!wr) memset(buf, 0, len);
            return -1;
        }
        break;
    default:
        sg_error(g, SIMGPU_ERR_BAD_TARGET, tgt, (u32)addr, (u32)(addr >> 32),
                 "memory target 1 (g80-vm.rst: invalid, do not use)");
        if (!wr) memset(buf, 0, len);
        return -1;
    }
    if (wr) memcpy(p, buf, len);
    else    memcpy(buf, p, len);
    return 0;
}

int sg_phys_read(struct simgpu *g, u32 tgt, u64 addr, void *buf, u32 len)
{
    return phys_access(g, tgt, addr, buf, len, 0);
}

int sg_phys_write(struct simgpu *g, u32 tgt, u64 addr, const void *buf, u32 len)
{
    return phys_access(g, tgt, addr, (void *)buf, len, 1);
}

u32 sg_inst_rd32(struct simgpu *g, u32 tgt, u64 addr)
{
    u8 b[4];
    sg_phys_read(g, tgt, addr, b, 4);
    return sg_rd32le(b);
}

void sg_inst_wr32(struct simgpu *g, u32 tgt, u64 addr, u32 v)
{
    u8 b[4];
    sg_wr32le(b, v);
    sg_phys_write(g, tgt, addr, b, 4);
}

/* ------------------------------------------------------------ DMA objects */

/* g80-vm.rst: "The selector is shifted left by 4 bits and added to channel
 * structure base to obtain address of DMAobj structure, which is 0x18 bytes
 * long". Layout: rnndb G80_DMAOBJ (identical to the .rst word list). */
void sg_dmaobj_read(struct simgpu *g, u64 inst, u32 inst_tgt, u32 sel, struct sg_dmaobj *o)
{
    u32 i;
    memset(o, 0, sizeof(*o));
    o->sel = sel;
    if (sel == 0)
        return;     /* g80-vm.rst: selector 0 -> NULL_DMAOBJ fault on use */
    for (i = 0; i < 6; i++)
        o->w[i] = sg_inst_rd32(g, inst_tgt, inst + ((u64)sel << 4) + i * 4);
    o->cls = (o->w[0] & NV_G80_DMAOBJ_FLAGS_CLASS__MASK) >> NV_G80_DMAOBJ_FLAGS_CLASS__SHIFT;
    o->target = (o->w[0] & NV_G80_DMAOBJ_FLAGS_TARGET__MASK) >> NV_G80_DMAOBJ_FLAGS_TARGET__SHIFT;
    o->accessrw = (o->w[0] & NV_G80_DMAOBJ_FLAGS_ACCESSRW__MASK) >> NV_G80_DMAOBJ_FLAGS_ACCESSRW__SHIFT;
    o->base = o->w[2] | (u64)((o->w[3] & NV_G80_DMAOBJ_EXTRA_START_HIGH__MASK)
                              >> NV_G80_DMAOBJ_EXTRA_START_HIGH__SHIFT) << 32;
    o->limit = o->w[1] | (u64)((o->w[3] & NV_G80_DMAOBJ_EXTRA_LIMIT_HIGH__MASK)
                               >> NV_G80_DMAOBJ_EXTRA_LIMIT_HIGH__SHIFT) << 32;
    /* NULL object class 0x30 (puller.rst "used to effectively unbind"). */
    o->valid = o->cls != 0x30;
    /* Word 3 bits 8..23 are named neither by g80-vm.rst nor by rnndb
     * (EXTRA: START_HIGH 7:0, LIMIT_HIGH 31:24). nouveau's engine-context
     * entry ORs lower_32_bits(start) into this word (docs/hw/ctxprog.md),
     * which lands here and in LIMIT_HIGH. */
    if (o->w[3] & 0x00ffff00u)
        sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, sel, o->w[3], (u32)inst,
                "DMA object word 3 has bits 8..23 set (undocumented; LIMIT_HIGH decoded from 31:24 as documented)");
}

/* g80-vm.rst word 0 class: "Ignored by VM, but usually validated by fifo
 * engines - should be 0x2 [read-only], 0x3 [write-only], or 0x3d
 * [read-write]". Used for the objects PFIFO itself uses (pushbuffer,
 * semaphores); engine-context and BAR objects are not FIFO objects. */
void sg_dmaobj_check_class(struct simgpu *g, const struct sg_dmaobj *o, const char *what)
{
    if (o->sel && o->cls != 2 && o->cls != 3 && o->cls != 0x3d && o->cls != 0x30)
        sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, o->sel, o->cls, 0, what);
}

/* ------------------------------------------------------------ faults */

/* PFB.MMU.VM_FAULT / VM_FAULT_DATA (0x100c90/0x100c94). rnndb names the
 * PENDING bit and the INDEX field; envytools g80-vm.rst "VM faults" is
 * "todo: write me". The six-word record selected by INDEX:
 * model follows nouveau here: nvkm/subdev/fb/nv50.c:nv50_fb_intr, no
 * independent source.
 *   word 0: engine 3:0 | reason 7:4 | client 11:8 | subclient 15:12
 *   word 1/2: channel descriptor >> 12, low 16 / high bits
 *   word 3/4/5: address bits 0..15 / 16..31 / 32..39, word 5 bit 8 = read */
static void record_fault(struct simgpu *g, const struct sg_vmctx *c, u32 reason,
                         u64 logical, int write)
{
    u64 desc = (c->inst >> 12) | (u64)c->inst_tgt << 28;
    /* VM_FAULT bits 0..10 (rnndb PGRAPH_UNK0..10): nouveau writes 0x001d07ff
     * there at init, "needed to get meaningful information from 100c90 on
     * traps" (nvkm/subdev/fb/nv50.c:nv50_fb_init, fb/g84.c g84_fb.trap).
     * model follows nouveau here, no independent source: the record is
     * kept anyway, with a warning that real hardware may not fill it. */
    if (!(g->fault_ctl & 0x7ffu))
        sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, g->fault_ctl, reason, (u32)logical,
                "VM fault recorded while PFB VM_FAULT bits 0-10 are 0 (nouveau sets them for meaningful records)");
    if (!g->fault_pending) {
        g->fault_pending = 1;
        g->fault_words[0] = (c->eng & 0xf) | (reason & 0xf) << 4 | (c->client & 0xf) << 8 |
                            (c->sub & 0xf) << 12;
        g->fault_words[1] = (u32)(desc & 0xffff);
        g->fault_words[2] = (u32)(desc >> 16);
        g->fault_words[3] = (u32)(logical & 0xffff);
        g->fault_words[4] = (u32)((logical >> 16) & 0xffff);
        g->fault_words[5] = (u32)((logical >> 32) & 0xff) | (write ? 0 : 0x100u);
    }
    sg_emit(g, SIMGPU_EV_FAULT, reason,
            c->eng | c->client << 8 | c->sub << 16 | (write ? 1u << 24 : 0),
            (u32)logical, (u32)(logical >> 32), "VM fault");
    sg_error(g, SIMGPU_ERR_VM_FAULT, reason, (u32)logical, (u32)(logical >> 32),
             "GPU access faulted in the VM");
}

/* ------------------------------------------------------------ page tables */

static u32 tlb_index(u64 pd, u64 vpn)
{
    u64 h = vpn ^ (pd >> 12) * 0x9e3779b1u;
    return (u32)(h ^ (h >> 17)) & (SG_TLB_ENTRIES - 1);
}

void sg_tlb_flush(struct simgpu *g, u32 eng)
{
    if (eng < SG_NVMENG)
        memset(g->tlb[eng], 0, sizeof(g->tlb[eng]));
}

/* Walk the page directory of channel c for virtual address va.
 * g80-vm.rst "Page tables": the page directory is 0x800 PDEs of 8 bytes,
 * each covering 0x20000000 bytes, at offset 0x200 of the channel structure
 * on G84+ (0x1400 on the original G80; G92 is G84-style). PDE/PTE layout:
 * rnndb G80_PDE/G80_PTE (= the .rst word lists). Returns 0 or a fault
 * reason (NV_G80_VM_FAULT_*) + 1. */
static u32 walk(struct simgpu *g, const struct sg_vmctx *c, u64 va, u32 flags,
                u32 *tgt, u64 *page, u32 *ro, u32 *kind)
{
    u64 pd = c->inst | c->inst_tgt;
    u64 vpn = va >> 12;
    u32 ti = tlb_index(pd, vpn);
    struct sg_tlbent *te = (c->eng < SG_NVMENG) ? &g->tlb[c->eng][ti] : NULL;
    u32 w0, w1, pw0, pw1, type, pt_tgt, ptgt, shift, idx, entries, contig;
    u64 pt, addr;

    if (!(flags & SG_XL_NOTLB) && te && te->valid && te->pd == pd && te->vpn == vpn) {
        *tgt = te->tgt; *page = te->phys; *ro = te->ro; *kind = te->kind;
        return 0;
    }
    if (va >> 40)
        return NV_G80_VM_FAULT_PT_NOT_PRESENT + 1;
    w0 = sg_inst_rd32(g, c->inst_tgt, c->inst + 0x200 + (va >> 29) * 8);
    w1 = sg_inst_rd32(g, c->inst_tgt, c->inst + 0x200 + (va >> 29) * 8 + 4);
    type = (w0 & NV_G80_PDE_PT_TYPE__MASK) >> NV_G80_PDE_PT_TYPE__SHIFT;
    if (type == 0)
        return NV_G80_VM_FAULT_PT_NOT_PRESENT + 1;
    if (type == 2) {
        /* 16K pages: rnndb G80_PDE PT_TYPE 16K is variants="GT215-",
         * g80-vm.rst "medium pages [GT215-]". */
        if (!(flags & SG_XL_QUIET))
            sg_error(g, SIMGPU_ERR_BAD_TARGET, w0, w1, (u32)va,
                     "PDE uses 16K pages, which exist only on GT215+");
        return NV_G80_VM_FAULT_PT_NOT_PRESENT + 1;
    }
    pt_tgt = (w0 & NV_G80_PDE_TARGET__MASK) >> NV_G80_PDE_TARGET__SHIFT;
    if (pt_tgt == SG_TGT_BAD) {
        if (!(flags & SG_XL_QUIET))
            sg_error(g, SIMGPU_ERR_BAD_TARGET, w0, w1, (u32)va, "PDE page table target 1");
        return NV_G80_VM_FAULT_PT_NOT_PRESENT + 1;
    }
    pt = (w0 & 0xfffff000u) | (u64)(w1 & 0xffu) << 32;
    if (type == 3) {            /* small, 4 KiB pages */
        static const u32 size_entries[4] = { 0x20000, 0x8000, 0x4000, 0x2000 };
        shift = 12;
        idx = (u32)(va >> 12) & 0x1ffff;
        entries = size_entries[(w0 & NV_G80_PDE_PT_SIZE__MASK) >> NV_G80_PDE_PT_SIZE__SHIFT];
        if (idx >= entries)
            return NV_G80_VM_FAULT_PT_TOO_SHORT + 1;
    } else {                    /* type 1: large, 64 KiB pages, 0x2000 entries */
        shift = 16;
        idx = (u32)(va >> 16) & 0x1fff;
    }
    pw0 = sg_inst_rd32(g, pt_tgt, pt + (u64)idx * 8);
    pw1 = sg_inst_rd32(g, pt_tgt, pt + (u64)idx * 8 + 4);
    if (!(pw0 & NV_G80_PTE_PRESENT))
        return NV_G80_VM_FAULT_PAGE_NOT_PRESENT + 1;
    ptgt = (pw0 & NV_G80_PTE_TARGET__MASK) >> NV_G80_PTE_TARGET__SHIFT;
    if (ptgt == SG_TGT_BAD) {
        /* g80-vm.rst: "1: invalid, do not use"; rnndb G80_PTE: P2P. */
        if (!(flags & SG_XL_QUIET))
            sg_error(g, SIMGPU_ERR_BAD_TARGET, pw0, pw1, (u32)va,
                     "PTE target 1 (invalid per g80-vm.rst, P2P per rnndb; not modelled)");
        return NV_G80_VM_FAULT_PAGE_NOT_PRESENT + 1;
    }
    /* Address bits 12..31 for small, 16..31 for large pages; 32..39 in word 1. */
    addr = (pw0 & 0xfffff000u) | (u64)(pw1 & 0xffu) << 32;
    addr &= ~(((u64)1 << shift) - 1);
    /* Contig blocks (g80-vm.rst): all PTEs of a 2^o-page block hold the
     * address of the block's first page; the virtual address is aligned. */
    contig = (pw0 & NV_G80_PTE_CONTIG_BLOCK_LOG2__MASK) >> NV_G80_PTE_CONTIG_BLOCK_LOG2__SHIFT;
    addr += ((va >> shift) & ((1u << contig) - 1)) << shift;
    addr += va & (((u64)1 << shift) - 1) & ~(u64)0xfff;
    if (ptgt == SG_TGT_VRAM) {
        addr &= 0xffffffffu;    /* g80-vm.rst: VRAM linear addresses are 32-bit */
        if (addr >= g->vram_size)
            return NV_G80_VM_FAULT_VRAM_LIMIT + 1;
    }
    *tgt = ptgt;
    *page = addr;
    *ro = !!(pw0 & NV_G80_PTE_READ_ONLY);
    /* g80-vm.rst PTE word 1: "bits 40-46: storage type", "bits 47-48:
     * compression mode" (rnndb STORAGE_TYPE, COMPRESSION) */
    *kind = ((pw1 >> 8) & 0x7f) | ((pw1 >> 15) & 3) << 8;
    if (!(flags & SG_XL_NOTLB) && te) {
        te->valid = 1; te->pd = pd; te->vpn = vpn;
        te->tgt = ptgt; te->phys = addr; te->ro = *ro; te->kind = *kind;
    }
    return 0;
}

/* Logical -> linear translation through a DMA object (g80-vm.rst "DMA
 * objects"). [logical, logical+len) must not cross a 4 KiB boundary of
 * base+logical. Returns 0, or -1 with *reason set (and, unless
 * SG_XL_QUIET, the fault recorded). */
int sg_xlate(struct simgpu *g, const struct sg_vmctx *c, const struct sg_dmaobj *o,
             u64 logical, u32 len, u32 flags, u32 *tgt, u64 *phys, u32 *reason)
{
    int write = !!(flags & SG_XL_WRITE);
    u64 a;
    u32 r = 0, ro = 0, kind = 0, st, comp;

    /* A zero-length access is checked like a one-byte access at logical. */
    if (len == 0)
        len = 1;

    if (!o || !o->valid) {
        r = NV_G80_VM_FAULT_NULL_DMAOBJ + 1;
        goto fault;
    }
    a = o->base + logical;
    /* g80-vm.rst: "The resulting address is compared with the limit address
     * and, if larger or equal, DMAOBJ_LIMIT fault happens." The model treats
     * the limit as inclusive (the last valid byte), like the tag limit in
     * the same section ("if result <= limit tag address") and like every
     * driver that writes size - 1; see README, "disagreements". */
    if (a < o->base || a + len - 1 < a || a + len - 1 > o->limit) {
        r = NV_G80_VM_FAULT_DMAOBJ_LIMIT + 1;
        goto fault;
    }
    if (a + len - 1 == o->limit && !(flags & SG_XL_QUIET))
        sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, o->sel, (u32)o->limit, (u32)(o->limit >> 32),
                "access ends on the DMA object limit byte: allowed (inclusive), g80-vm.rst reads the limit as exclusive");
    if (o->target == 0) {       /* paged */
        u64 page;
        r = walk(g, c, a, flags, tgt, &page, &ro, &kind);
        if (r) goto fault;
        *phys = page + (a & 0xfff);
        if (o->accessrw == 1) ro = 1;
        else if (o->accessrw == 2) ro = 0;
    } else {
        *tgt = o->target == 1 ? SG_TGT_VRAM : o->target;
        *phys = a;
        ro = o->accessrw == 1;
        if (*tgt == SG_TGT_VRAM) {
            *phys &= 0xffffffffu;
            if (*phys + len > g->vram_size) {
                r = NV_G80_VM_FAULT_VRAM_LIMIT + 1;
                goto fault;
            }
        }
    }
    if (write && ro) {
        r = NV_G80_VM_FAULT_PAGE_READ_ONLY + 1;
        goto fault;
    }
    /* Storage type and compression: the DMA object's fields override the
     * PTE's unless they say "use VM" (STORAGE_TYPE 0x7f, COMPRESSION 3;
     * g80-vm.rst word 0 bits 22-28 / 29-30). Unpaged objects have no PTE.
     * The model keeps every kind linear and uncompressed, so anything but
     * PITCH/NONE is a warning. */
    st = (o->w[0] & NV_G80_DMAOBJ_FLAGS_STORAGE_TYPE__MASK) >> NV_G80_DMAOBJ_FLAGS_STORAGE_TYPE__SHIFT;
    comp = (o->w[0] & NV_G80_DMAOBJ_FLAGS_COMPRESSION__MASK) >> NV_G80_DMAOBJ_FLAGS_COMPRESSION__SHIFT;
    if (st == NV_G80_STORAGE_TYPE_USEVM)
        st = o->target == 0 ? (kind & 0x7f) : 0;
    if (comp == NV_G80_COMPRESSION_USEVM)
        comp = o->target == 0 ? (kind >> 8) & 3 : 0;
    if ((st || comp) && !(flags & SG_XL_QUIET))
        sg_warn(g, SIMGPU_ERR_UNMODELLED, st, comp, (u32)logical,
                "non-PITCH storage type or compression: the model stores data linear and uncompressed");
    if ((flags & SG_XL_KIND_OUT) && reason)
        *reason = st | comp << 8;
    return 0;
fault:
    if (reason) *reason = r - 1;
    if (!(flags & SG_XL_QUIET))
        record_fault(g, c, r - 1, logical, write);
    return -1;
}

static int dma_rw(struct simgpu *g, const struct sg_vmctx *c, const struct sg_dmaobj *o,
                  u64 addr, u8 *buf, u32 len, int wr)
{
    /* g80-vm.rst DMA object class: "0x2 [read-only], 0x3 [write-only], or
     * 0x3d [read-write]", "usually validated by fifo engines". */
    if (o && o->valid && ((o->cls == 2 && wr) || (o->cls == 3 && !wr)))
        sg_warn(g, SIMGPU_ERR_DOC_AMBIGUOUS, o->sel, o->cls, wr,
                wr ? "write through a DMA object of class 0x2 (read-only)"
                   : "read through a DMA object of class 0x3 (write-only)");
    while (len) {
        u64 lin = (o && o->valid ? o->base : 0) + addr;
        u32 chunk = 0x1000 - (u32)(lin & 0xfff);
        u32 tgt;
        u64 phys;
        if (chunk > len) chunk = len;
        if (sg_xlate(g, c, o, addr, chunk, wr ? SG_XL_WRITE : 0, &tgt, &phys, NULL))
            return -1;
        if (phys_access(g, tgt, phys, buf, chunk, wr))
            return -1;
        addr += chunk;
        buf += chunk;
        len -= chunk;
    }
    return 0;
}

int sg_dma_read(struct simgpu *g, const struct sg_vmctx *c, const struct sg_dmaobj *o,
                u64 addr, void *buf, u32 len)
{
    return dma_rw(g, c, o, addr, buf, len, 0);
}

int sg_dma_write(struct simgpu *g, const struct sg_vmctx *c, const struct sg_dmaobj *o,
                 u64 addr, const void *buf, u32 len)
{
    return dma_rw(g, c, o, addr, (u8 *)buf, len, 1);
}

/* ------------------------------------------------------------ BAR windows */

int sg_bar_init(struct simgpu *g)
{
    int i;
    for (i = 0; i < 2; i++) {
        void *p = mmap(NULL, g->bar_size[i], PROT_NONE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (p == MAP_FAILED)
            return -1;
        g->bar_cpu[i] = p;
        g->bar_map[i] = calloc(g->bar_size[i] >> 12, sizeof(u64));
        if (!g->bar_map[i])
            return -1;
        sg_bar_remap(g, i);
    }
    return 0;
}

void sg_bar_fini(struct simgpu *g)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (g->bar_cpu[i])
            munmap(g->bar_cpu[i], g->bar_size[i]);
        free(g->bar_map[i]);
        g->bar_cpu[i] = NULL;
        g->bar_map[i] = NULL;
    }
}

/* Apply one run of pages [p0, p1) that all changed. */
static void map_run(struct simgpu *g, int which, u64 p0, u64 p1, u64 e)
{
    u8 *va = g->bar_cpu[which] + (p0 << 12);
    size_t len = (size_t)((p1 - p0) << 12);
    void *r;
    if (!e)
        r = mmap(va, len, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE, -1, 0);
    else
        r = mmap(va, len, (e & 2) ? PROT_READ : PROT_READ | PROT_WRITE,
                 MAP_SHARED | MAP_FIXED, g->memfd, (off_t)(e & ~(u64)0xfff));
    if (r == MAP_FAILED)
        abort();    /* the address range is ours; failing here is a host problem */
}

/* Rebuild a BAR window from the current BAR configuration and page tables.
 * HOST_MEM.BAR1/BAR3 (rnndb bus/pbus.xml): MODE VRAM = linear window onto
 * VRAM (bars.rst: "with BAR1 VM disabled, BAR addresses map directly to
 * VRAM addresses"); MODE DMAOBJ = BAR offsets are logical addresses of the
 * DMA object at INST << 4 in the BAR channel (HOST_MEM.CHAN with WHICH=BAR).
 * VM engine BAR (6), clients PFIFO_READ/WRITE, subclient 0 = BAR1,
 * 1 = BAR3 (g80-vm.rst DMA slot list). This is the model's BAR TLB: it is
 * rebuilt only when the binding registers are written or the BAR engine's
 * TLB is flushed, so page table edits without a flush stay invisible. */
void sg_bar_remap(struct simgpu *g, int which)
{
    u64 n = g->bar_size[which] >> 12, p, run0 = 0;
    u32 reg = g->host_bar[which];
    int dmaobj = (reg & NV_PBUS_HOST_MEM_BAR1_MODE__MASK) == NV_PBUS_HOST_MEM_BAR1_MODE_DMAOBJ;
    struct sg_dmaobj o;
    struct sg_vmctx c;
    u64 *map = g->bar_map[which];
    u64 prev_new = 0;
    int in_run = 0, sys_pages = 0, kind_pages = 0;

    if (!map)
        return;
    memset(&c, 0, sizeof(c));
    if (dmaobj) {
        c.inst = sg_desc_addr(g->host_chan_bar);
        c.inst_tgt = sg_desc_tgt(g->host_chan_bar);
        c.eng = NV_G80_VM_ENGINE_BAR;
        c.client = NV_G80_VM_CLIENT_PFIFO_READ;
        c.sub = (u32)which;
        sg_dmaobj_read(g, c.inst, c.inst_tgt,
                       (reg & NV_PBUS_HOST_MEM_BAR1_INST__MASK) >> NV_PBUS_HOST_MEM_BAR1_INST__SHIFT, &o);
    }
    for (p = 0; p <= n; p++) {
        u64 e = 0;
        int changed;
        if (p < n) {
            if (!dmaobj) {
                if ((p << 12) < g->vram_size)
                    e = (p << 12) | 1;
            } else {
                u32 tgt, r;
                u64 phys;
                if (!sg_xlate(g, &c, &o, p << 12, 0x1000, SG_XL_QUIET | SG_XL_NOTLB | SG_XL_KIND_OUT,
                              &tgt, &phys, &r)) {
                    if (r)
                        kind_pages++;
                    if (tgt == SG_TGT_VRAM) {
                        e = (phys & ~(u64)0xfff) | 1;
                        /* writable unless the PTE/DMA object says RO */
                        if (sg_xlate(g, &c, &o, p << 12, 0x1000,
                                     SG_XL_QUIET | SG_XL_NOTLB | SG_XL_WRITE, &tgt, &phys, &r))
                            e |= 2;
                    } else {
                        sys_pages++;
                    }
                }
            }
        }
        changed = p < n && map[p] != e;
        /* extend the current run if this page continues it */
        if (in_run && changed && e == (prev_new ? prev_new + 0x1000 : 0) &&
            (e & 3) == (prev_new & 3))
            ;
        else if (in_run && changed && !e && !prev_new)
            ;
        else {
            if (in_run)
                map_run(g, which, run0, p, map[run0]);
            in_run = 0;
            if (changed) {
                in_run = 1;
                run0 = p;
            }
        }
        if (changed)
            map[p] = e;
        prev_new = e;
    }
    if (kind_pages)
        sg_warn(g, SIMGPU_ERR_UNMODELLED, (u32)which, (u32)kind_pages, 0,
                "BAR pages with a non-PITCH storage type or compression: the CPU sees them linear");
    if (sys_pages)
        sg_error(g, SIMGPU_ERR_BAR_MAP, (u32)which, (u32)sys_pages, 0,
                 "BAR pages that target system memory are not modelled (left PROT_NONE)");
}
