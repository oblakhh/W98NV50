/* SPDX-License-Identifier: MIT */
/*
 * core.h - internal API of the GPU core.
 *
 * One `struct nv50_core` per device. The VxD and nv50tool each own exactly
 * one. Clients of the core (inside the same address space: the VxD's ioctl
 * dispatcher, or the tool) call these functions; ring-3 clients only ever
 * see api.h.
 *
 * Bring-up, nv50_core_init(), in nouveau's order (engine/device/base.c
 * nvkm_device_init: initial fini with PMC resets, interrupt rearm, then the
 * subdevs in include/nvkm/core/layout.h order, then the engines on first
 * use):
 *   nv50_core_open      map BARs, read BOOT0, size VRAM          (bar.c)
 *   nv50_mc_reset       PMC_ENABLE off/on for GR and FIFO        (intr.c)
 *   nv50_intr_init      hook IRQ, rearm PMC                      (intr.c)
 *   nv50_mc_init        PMC_ENABLE = everything                  (intr.c)
 *   nv50_vram_init      heap over the usable VRAM range          (bo.c)
 *   nv50_instmem_init   instance memory carve-out                (instmem.c)
 *   nv50_fb_init        sysmem flush page, VM trap config        (intr.c)
 *   nv50_mmu_init       the shared GPU VM                        (mmu.c)
 *   nv50_bar_init       BAR3 and BAR1 VMs, BAR channel           (bar.c)
 *   nv50_fifo_init      PFIFO, run list                          (fifo.c)
 *   nv50_gr_init        PGRAPH, ctxprog upload                   (gr.c)
 * then channels, fences and clients.
 *
 * Everything ported from nouveau is "from source, unverified on hardware";
 * docs/hw/bringup.md lists what diverges and what to check on the card.
 */
#ifndef NV50CORE_CORE_H
#define NV50CORE_CORE_H

#include "nv50core/types.h"
#include "nv50core/api.h"
#include "os/os.h"

#define NV50_MAX_CHANNELS   32      /* hardware allows 128; keep it small for the owner table */
#define NV50_CHAN_NONE      127     /* PFIFO: no channel (fifo.c none_ramfc) */
#define NV50_NONE_RAMFC     0x800u  /* its RAMFC in runl_mem */

/* The one chipset the port is for, G92 (PMC_BOOT_0 bits 28:20): the gate
 * at the open (bar.c) and at the card check (gr.c). The generator knows 14
 * (grctx.h nv50_grctx_known): another one opens here after its own port
 * and run (docs/plans/tesla.md). */
#define NV50_CORE_CHIPSET   0x92u

/* VRAM layout policy (ours, not nouveau's; docs/hw/bringup.md). */
#define NV50_INSTMEM_MIN          (8ul << 20)    /* instance memory carve-out bounds */
#define NV50_INSTMEM_MAX          (16ul << 20)   /* = BAR3's instance view below the VBE alias */
/* BAR3 split (bar.c nv50_bar_init): [0, NV50_BAR3_VBE_OFFSET) the carve-out,
 * [NV50_BAR3_VBE_OFFSET, + NV50_BAR3_VBE_SIZE) VRAM [0, NV50_BAR3_VBE_SIZE).
 * The second is the VBIOS's own linear BAR3: every VBE mode's PhysBasePtr
 * is BAR3 + 16 MiB, and BAR3 + 16 MiB + x reads VRAM x while the BARs are
 * linear (docs/hw/display.md "Framebuffer address", 2026-11-15); the alias
 * keeps a DOS program's linear framebuffer on the screen while BAR3 is a
 * VM. Only with a BAR3 of at least 32 MiB. */
#define NV50_BAR3_VBE_OFFSET      (16ul << 20)
#define NV50_BAR3_VBE_SIZE        (16ul << 20)
/* The scanout window, VRAM [0, NV50_BAR1_IDENT_DEFAULT): identity-mapped in
 * BAR1 and at fb_gpu, kept out of the VRAM heap (bo.c). Sized for a flip
 * chain of three buffers of the largest native mode from
 * NV50_NATIVE_FB_OFFSET: 1 MiB + 3 x 1920x1200x32 (9024 KiB a frame in
 * 64 KiB steps) = 27.44 MiB (core/tests/test_native.c test_window checks
 * every mode of the table). */
#define NV50_BAR1_IDENT_DEFAULT   (32ul << 20)

/* Shared GPU VM: small-page and large-page windows never share a 512 MiB
 * page-directory block (nouveau mmu/vmmnv50.c .page_block = 1 << 29). */
#define NV50_VM_LIMIT             0x10000000000ull   /* 1 << 40: mmu/vmm.c nvkm_vmm_ctor, bits = 12 + 17 + 11 */
#define NV50_VM_SMALL_BASE        0x0020000000ull    /* 512 MiB: VA 0 stays unmapped */
#define NV50_VM_LARGE_BASE        0x4000000000ull    /* 256 GiB */

/* ---------------------------------------------------------------- VRAM heap */

struct vram_block {
    u64 offset;
    u64 size;
    nv_bool used;
    struct vram_block *prev, *next;
};

struct vram_heap {
    u64 base;                   /* first usable byte */
    u64 size;                   /* usable bytes */
    u64 used;                   /* bytes currently allocated */
    u64 gran;                   /* allocation granularity (power of two) */
    struct vram_block *head;
    u32 nblocks;
};

/* First-fit allocator with free-list coalescing. OS-independent, unit
 * tested in core/tests/test_vram.c. `align` must be a power of two. */
int  vram_heap_init(struct vram_heap *h, u64 base, u64 size);   /* granularity 4 KiB */
int  vram_heap_init_gran(struct vram_heap *h, u64 base, u64 size, u64 gran);
void vram_heap_fini(struct vram_heap *h);
int  vram_alloc(struct vram_heap *h, u64 size, u64 align, u64 *out_offset);       /* nvkm_mm_head */
int  vram_alloc_tail(struct vram_heap *h, u64 size, u64 align, u64 *out_offset);  /* nvkm_mm_tail */
int  vram_free(struct vram_heap *h, u64 offset);
u64  vram_largest_free(const struct vram_heap *h);
int  vram_check(const struct vram_heap *h);   /* invariant check, returns 0 if consistent */

/* ---------------------------------------------------------------- instance memory */

/* A block of instance memory: nouveau's nvkm_gpuobj. Top-level objects come
 * from the instmem carve-out (tail first, like nouveau's VRAM tail
 * allocation); children are sub-allocated inside their parent (head for
 * align >= 0, tail for align < 0, core/gpuobj.c nvkm_gpuobj_ctor). */
struct nv50_gpuobj {
    u64 addr;                   /* VRAM address */
    u32 size;                   /* bytes; top-level: rounded to 4 KiB like nvkm_memory_size() */
    u32 offset;                 /* offset inside the parent (node->offset), 0 for top-level */
    struct nv50_gpuobj *parent;
    struct vram_heap *heap;     /* children, created on first use */
};

/* ---------------------------------------------------------------- virtual memory */

#define NV50_VM_MAX_JOIN    (NV50_MAX_CHANNELS + 1)

struct nv50_vm_pgt {            /* one page directory entry's page table */
    struct nv50_gpuobj pt;
    u32 shift;                  /* 12 or 16; 0 = no page table */
};

struct nv50_vm {                /* nvkm_vmm for NV50: PD embedded in each joined instance block */
    const char *name;
    u64 start, limit;           /* VA range [start, limit) */
    u32 pde_first, pde_count;
    struct nv50_vm_pgt *pgt;
    u64 join[NV50_VM_MAX_JOIN]; /* VRAM addresses of joined instance blocks */
    u32 njoin;
    u32 engref_gr, engref_bar;  /* nvkm_vmm.engref for the engines nv50_vmm_flush knows */
    nv_bool gr_tlb_stale;       /* ours: changed while GR had no context (mmu.c nv50_vm_flush) */
    nv_bool chan_vm;            /* ours: the shared channel VM, PFIFO reads through it */
};

struct nv50_vm_map {            /* the nvkm_vmm_map fields nv50 uses (mmu/vmmnv50.c nv50_vmm_valid) */
    u32 shift;                  /* page size: 12 or 16 */
    u32 aper;                   /* 0 VRAM, 2 HOST (snooped), 3 NCOH */
    u32 kind;                   /* storage type (memtype) */
    nv_bool ro, priv;
    u32 comp;                   /* PTE COMPRESSION (bits 47-48): NV_G80_COMPRESSION_NONE/SINGLE/DOUBLE; 64 KiB VRAM pages only */
    u32 tag;                    /* PTE TAG (bits 49-60) of the first page; each page further takes `comp` cells more */
};

/* ---------------------------------------------------------------- buffers */

struct nv50_bo {
    u32 handle;
    u32 domain;                 /* enum nv50_bo_domain */
    u32 layout, tile_mode, memtype;
    u64 size;
    u64 vram_offset;            /* VRAM domain */
    struct os_pinned sys;       /* SYSMEM domain */
    u32 page_shift;             /* GPU VM page size */
    gpu_addr gpu;               /* VA in the shared GPU VM */
    u64 bar1_off;               /* offset in BAR1 when CPU-mapped through the BAR1 VM, else ~0 */
    void *cpu;                  /* CPU mapping if requested */
    u32 owner;                  /* process id on Win9x, 0 on Linux */
    nv_bool kernel;             /* the core's own (a channel's pb/ib/fence): clients cannot free it */
    u32 comp;                   /* NV_G80_COMPRESSION_* its PTEs carry (NONE also when COMPRESS fell back) */
    u32 tag, ntags;             /* its tag cells [tag, tag + ntags) when comp != NONE (comptag.c) */
    u32 pending_free_chan, pending_free_seq;
    nv_bool orphan;             /* its owner was destroyed: freed once nothing can use it (owner.c) */
    struct nv50_bo *next;
};

/* ---------------------------------------------------------------- channels */

#define NV50_RAMHT_MAX_OBJ  16  /* objects per channel we ever insert */

struct nv50_ramht_ent {
    u32 co;                     /* slot */
    u32 handle;
    struct nv50_gpuobj inst;    /* the object bound into the channel */
};

struct nv50_ramht {             /* core/ramht.c nvkm_ramht */
    struct nv50_gpuobj gpuobj;
    u32 size;                   /* entries */
    u32 bits;
    u32 n;
    struct nv50_ramht_ent ent[NV50_RAMHT_MAX_OBJ];
};

struct nv50_chan {
    u32 id;                     /* hardware channel id, 1..NV50_MAX_CHANNELS-1 (0 reserved) */
    u32 client_type;
    u32 owner;
    struct nv50_bo *pb;         /* pushbuffer ring */
    struct nv50_bo *ib;         /* IB ring */
    struct nv50_bo *fence;      /* fence page */
    u32 ib_entries;
    struct nv50_gpuobj inst;    /* instance block, 64 KiB */
    struct nv50_gpuobj push;    /* pushbuffer ctxdma */
    struct nv50_gpuobj eng, pgd, cache, ramfc;
    struct nv50_ramht ramht;
    struct nv50_gpuobj grctx;   /* PGRAPH context (vctx->inst) */
    nv_bool has_grctx, grctx_bound;
    u32 ib_put;                 /* software copy */
    u32 fence_seq;              /* last sequence emitted */
    u32 user;                   /* BAR0 offset of the control area (USER_DMA) */
    nv_bool active, errored;
    nv_bool orphan;             /* its owner (CHAN_OWN) was destroyed, or CHAN_DESTROY handed it over:
                                   destroyed once the GPU is idle on it (owner.c) */
    nv_bool handed;             /* handed over by CHAN_DESTROY, its work not done: torn down NV50_CHAN_MSEC after */
    u64 orphan_us;              /* os_time_us when it became one */
};

/* fifo.c: a destroy's wait for the channel's work. The core's own
 * (nv50_chan_destroy) waits NV50_CHAN_MSEC; CHAN_DESTROY (nv50_chan_destroy_client)
 * waits NV50_CHAN_DESTROY_MSEC with the core lock let go between its polls
 * and then hands the channel to the reclaim (owner.c), which destroys it
 * once the GPU is idle on it, or NV50_CHAN_MSEC after the handover with
 * its context save kick bounded by NV50_CHAN_DESTROY_MSEC
 * (core/design.md "Channel teardown"). */
#define NV50_CHAN_MSEC          10000u
#define NV50_CHAN_DESTROY_MSEC  200u

/* ---------------------------------------------------------------- the core */

struct nv50_disp;               /* disp/disp.h */
struct nv50_native;             /* disp/disp.h (native.c) */

/* therm.c: the VBIOS image, read a byte at a time (PROM on the card, a
 * buffer in the tests) */
struct nv50_rom {
    u8 (*rd8)(void *ctx, u32 off);
    void *ctx;
    u32 size;
};

/* therm.c: the fan as the VBIOS describes it, and its state */
#define NV50_THERM_TRIP_MAX 10   /* trip points at most: nouveau's NVKM_TEMP_FAN_TRIP_MAX */

/* a trip point of the VBIOS's thermal table (bios/therm.c, entry 0x24):
 * from `temp` C up the fan runs at `duty` percent, and it stays there
 * until the temperature is `hyst` C below `temp` */
struct nv50_therm_trip {
    u8 temp, hyst, duty;
};

struct nv50_therm {
    nv_bool ok, invert, written;
    u32 line, ctrl, bit, pwm;   /* GPIO line; therm/nv50.c pwm_info */
    u32 divs, pwm_freq;
    u8 min_duty, max_duty, t_lo, t_hi;     /* trip mode: t_lo, t_hi the lowest and the highest trip point */
    u32 bump_ms, slow_ms;
    /* nouveau's trip mode (therm/base.c nvkm_therm_update_trip), chosen
     * over the linear curve when the table has a trip point, as nouveau
     * does. The points sorted by temperature, a duty below the point
     * under it raised to that one's (core/therm.c parse_fan) */
    nv_bool trip_mode;
    u32 ntrip;
    struct nv50_therm_trip trip[NV50_THERM_TRIP_MAX];
    int last_trip;              /* the point in force, -1 none (nouveau's therm->last_trip) */
    u32 trip_fixed;             /* NV50_THERM_TRIP_*: what the parse changed in the table */
    const char *trip_refused;   /* why a table with trip points is not driven, NULL when it is or has none */
    u32 percent, since_ms, log_ms;
    int temp;
    /* the fan modes (docs/history/plans/drivertab-plan.md T4; api.h
     * NV50_FAN_*) */
    u32 mode;                   /* NV50_FAN_*: AUTO after init */
    u32 fixed;                  /* FIXED's floor, percent, inside min_duty..max_duty */
    u32 target;                 /* what the last tick aimed for */
    u32 vbios_percent;          /* the duty found at init (the VBIOS's power-on value), rounded */
    u32 vbios_divs, vbios_duty; /* 0xe114 and 0xe118 (without the trigger bit) as found at init */
    nv_bool vbios_pwm;          /* the PWM was on at init: VBIOS mode writes those two back */
    nv_bool settle;             /* a mode changed: log the tick that reaches its target */
};

struct nv50_grctx_val;          /* core/grctx.h: one non-zero word of the default context */

/* gr.c: the context program generated at the card check for the live
 * chipset and 0x1540 (core/grctx.h), kept until nv50_core_close */
struct nv50_ctxgen {
    u32 chipset, units;         /* what it was generated for */
    u32 *prog;                  /* NV50_GRCTX_PROG_MAX words, os_malloc */
    u32 len;                    /* the program's words */
    u32 size;                   /* the context's bytes */
    struct nv50_grctx_val *vals;    /* the default context's non-zero words, ascending offset, os_malloc */
    u32 count;
    const char *confirmed;      /* the card the mask is confirmed on, NULL if none */
    const char *refused;        /* why the last card check refused its program, NULL if it did not */
};

struct nv50_core {
    struct os_bar_map bar0, bar1, bar3;
    u32 boot0, chipset;
    u32 pci_id;                 /* PCI config dword 0 (GET_INFO pci_id): vendor 15:0, device 31:16 */
    u32 subsys;                 /* PCI config dword 0x2c: subsystem vendor 15:0, subsystem 31:16 (the DCB fixups, bios.h) */
    u64 vram_size, vram_rsvd_head, vram_rsvd_tail;
    u32 fb_offset, fb_pitch, fb_width, fb_height, fb_bpp;   /* GET_INFO's desktop framebuffer: native.c at a set, fb_offset 0 again on VBE */

    struct vram_heap vram;

    /* instmem.c */
    struct vram_heap instmem;   /* the carve-out, BAR3 [0, im_size) */
    u64 im_base, im_size;
    u64 bar3_vbe;               /* BAR3 [NV50_BAR3_VBE_OFFSET, + bar3_vbe) maps VRAM [0, bar3_vbe); 0: no alias */
    u64 pramin_base;            /* nv50_instmem.addr: PRAMIN window base, ~0 = unknown */
    nv_bool bar3_ready;         /* instance memory reachable through BAR3 */

    /* intr.c: fb */
    struct os_pinned fb_flush_page;

    /* bar.c */
    struct nv50_gpuobj bar_mem, bar_pad, bar_pgd, bar_dma3, bar_dma1;
    struct nv50_vm bar3_vm, bar1_vm;
    struct vram_heap bar1_va;
    u64 bar1_ident;             /* BAR1 [0, bar1_ident) maps VRAM [0, bar1_ident) */
    gpu_addr fb_gpu;            /* GPU VA of VRAM [0, bar1_ident), nv50_scanout_map; 0 = not mapped */

    /* mmu.c */
    struct nv50_vm vm;          /* shared by every channel */
    struct vram_heap va_small, va_large;

    /* comptag.c: the compression tag cells (NV_PFB_COMP_MAX_TAG + 1) */
    struct vram_heap comptags;  /* granularity 1, offsets = cell numbers */
    u32 ntags;                  /* 0 = no tag RAM: COMPRESS maps uncompressed */
    nv_bool comptag_ready;
    u32 comptag_zeta_try;       /* EXPERIMENT ONLY (plan C4, shader-gpu comp zeta): NONE (0, every client) =
                                 * the Z kinds take the table's mode; SINGLE/DOUBLE = the Z32 / Z32_S8_X24
                                 * kinds 0x40-0x43 / 0x60-0x63 get that mode with COMPRESS */

    /* fifo.c */
    struct nv50_gpuobj runl_mem;        /* the run lists, at NV50_NONE_RAMFC the RAMFC of NV50_CHAN_NONE */
    u32 runl_offset;
    u32 runl_order[NV50_MAX_CHANNELS];
    u32 runl_n;

    /* therm.c */
    struct nv50_therm therm;

    /* gr.c */
    u32 units;                  /* 0x1540 */
    u32 grctx_size;             /* nv50_gr.size */
    struct nv50_ctxgen ctxgen;  /* the generated program and default context for units */

    struct nv50_bo *bos;
    u32 next_handle;
    u32 n_orphans;                  /* BOs with orphan set (owner.c); the reaper looks only then */
    u32 reclaimed, reclaimed_kb;    /* orphans freed since open */
    u32 n_chan_orphans;             /* channels with orphan set (owner.c) */
    u32 chans_reclaimed;            /* orphan channels destroyed since open */
    u32 gamma_pid;                  /* the gamma rule (owner.c): the process whose ramp is on and kept, 0 none */
    struct nv50_chan chans[NV50_MAX_CHANNELS];

    /* screen.c: the desktop as nv50.drv reports it (api.h SCREEN_SET) and
     * the generation SCREEN_GET answers; fb_gpu is filled at the GET */
    struct nv50_screen screen;
    /* disp/native.c: what a release for a full-screen DOS box does with a
     * second screen (NV50_DOS2ND_*; 0, dark, unless the OS layer sets it) */
    u32 dos_second;

    /* disp/disp.c: the native display engine, NULL until nv50_disp_init
     * and again after nv50_disp_fini; while up it points at disp_mem */
    struct nv50_disp *disp;
    /* disp/native.c's safe set (core/disp/design.md 16): the next
     * nv50_disp_init brings up no cursor channel */
    nv_bool disp_no_curs;
    /* the engine's state block with its instance memory, RAMHT, push
     * buffer and notifier (struct nv50_disp_mem): allocated by the first
     * nv50_disp_init, kept until nv50_disp_mem_free at the core's fini (a
     * released engine's memory may still be referenced by the VBIOS) */
    struct nv50_disp *disp_mem;
    /* disp/native.c: the native display path's state (ROM, output, the
     * mode up); outlives c->disp across a MODE_RELEASE. NULL until the
     * probe (nv50_mode_list). */
    struct nv50_native *native;

    nv_bool debug;
    nv_bool force_init;     /* nv50_core_check logs a card mismatch instead of refusing (nv50tool --force) */
    nv_bool refuse_test;    /* the card check refuses this card: a test switch (the VxD's RefuseCardTest 1) */
    nv_bool have_irq;
    u32 intr_unhandled;         /* intr.c: PMC sources already reported as unhandled */
    u32 vm_faults;              /* intr.c: VM faults decoded so far (tests compare before/after) */
    u32 gr_intrs;               /* gr.c: PGRAPH interrupts (errors and traps) handled so far */
    u32 disp_orphan_intr;       /* intr.c: PDISPLAY interrupts with no c->disp (released for the VBIOS), silenced */
    u32 intr_stuck_n;           /* intr.c storm guard: passes in a row that left a handled PMC source pending */
    /* disp/disp.c, the display path's attempt
     * (docs/history/plans/display-recovery-plan.md G2, G3): its time budget,
     * its timeouts, whether its PDISPLAY state is logged. Here, not in
     * c->disp: an attempt spans a fini and the init that clears c->disp's
     * state. */
    u32 disp_att_n;             /* attempts opened since the core's open */
    nv_bool disp_att_open;
    nv_bool disp_att_spent;     /* its budget ran out (logged once) */
    u32 disp_att_timeouts;      /* timeouts in the open attempt */
    u32 disp_att_logged;        /* the attempt (disp_att_n) whose state is logged */
    u64 disp_att_deadline_us;   /* os_time_us at which its budget ends */
    nv_bool vram_ready, instmem_ready, mmu_ready, bar_ready, fifo_ready, gr_ready;
};

/* bar.c */
/* nv50_core_open refuses a chipset but NV50_CORE_CHIPSET before its first
 * write, and nv50_core_open_any (nv50tool --force, the card-information
 * tools) opens any NV50-family chip and leaves the refusal to
 * nv50_core_check */
int  nv50_core_open(struct nv50_core *c);
int  nv50_core_open_any(struct nv50_core *c);
void nv50_core_close(struct nv50_core *c);
int  nv50_core_check(struct nv50_core *c);          /* chipset gate and context program, reads only (gr.c) */
int  nv50_core_init(struct nv50_core *c);           /* full bring-up through gr, gate first */
void nv50_core_fini(struct nv50_core *c);           /* channels, BOs, VMs, heaps */
/* the owner leaves without a fini (Windows' shutdown): interrupts unarmed
 * and unhooked, BAR1/BAR3 linear, the display untouched; only
 * nv50_core_close may follow (bar.c) */
void nv50_core_quiesce(struct nv50_core *c);
int  nv50_bar_init(struct nv50_core *c);
void nv50_bar_flush(struct nv50_core *c);           /* g84_bar_flush */
int  nv50_bar1_map(struct nv50_core *c, u64 vram, u64 size, u32 kind, u64 *bar1_off);
void nv50_bar1_unmap(struct nv50_core *c, u64 bar1_off, u64 size);
void nv50_core_get_info(const struct nv50_core *c, struct nv50_info *out);

/* therm.c */
/* The PWM fan and its curve from the VBIOS (pure): NV50_OK for a fan the
 * driver drives, a linear curve or trip points (t->trip_mode), else
 * NV50_ERR_UNSUPP (t->trip_refused says why for trip points refused) */
int  nv50_therm_parse(const struct nv50_rom *r, struct nv50_therm *t);
/* the trip points as text, "65 C 40 %, 70 C 50 % (hysteresis 3 3 C)", into buf */
void nv50_therm_trip_text(const struct nv50_therm *t, char *buf, u32 size);
/* The GPIO table's THERM_EVENT_DETECT entry (function 0x11): 1 with its
 * line and logic levels (nouveau's log[0], log[1]), 0 without one. Pure. */
int  nv50_therm_event_parse(const struct nv50_rom *r, u32 *line, u32 *log0, u32 *log1);
/* PTHERM's thermal input 1 set to the polarity the GPIO table gives
 * GPIO 9 (an active-low THERM_EVENT_DETECT whose polarity bit the VBIOS
 * left clear halves the core clock): the ROM read through PROM, the
 * registers only on a board with the entry. nv50_therm_init does it too;
 * nv50tool's init calls it alone. */
void nv50_therm_event_init(struct nv50_core *c);
int  nv50_therm_init(struct nv50_core *c);          /* VBIOS fan tables through PROM; NV50_OK = we drive the fan */
void nv50_therm_safe(struct nv50_core *c);          /* we stop driving it: max duty, so it cannot stay low */
void nv50_therm_tick(struct nv50_core *c, u32 ms);  /* every `ms` (the VxD: 500); nothing in NV50_FAN_VBIOS */
#define NV50_THERM_TRIP_SORTED  1u  /* the trip points were not in order of temperature */
#define NV50_THERM_TRIP_RAISED  2u  /* a point's duty was below the one under it: raised to it */
#define NV50_THERM_TRIP_CAPPED  4u  /* an 0x25 entry's duty above 100: taken as 100 */
/* The duty the mode wants at `temp` (C, < 0 = no reading): AUTO the
 * VBIOS's curve (linear, or its trip points with the point in force,
 * last_trip, left as it is), FIXED the larger of the floor and the curve,
 * VBIOS the power-on duty; the curve gives max_duty without a reading and
 * from t_hi up in linear mode. Pure: for the tests and THERM_GET. */
u32  nv50_therm_target(const struct nv50_therm *t, int temp);
/* The fixed floor a percent becomes: inside min_duty..max_duty. */
u32  nv50_therm_clamp_fixed(const struct nv50_therm *t, u32 percent);
/* A mode now (THERM_SET, SETTINGS_SET, the settings at load): unknown
 * modes are AUTO, `fixed` is clamped. AUTO and FIXED step toward their
 * target at the curve's rate from the next tick; VBIOS writes the PWM
 * back as init found it and stops driving it. Stored even when the driver
 * does not drive the fan (t->ok 0), to apply nothing. */
void nv50_therm_set_mode(struct nv50_core *c, u32 mode, u32 fixed);
/* THERM_GET: the sensor read now, the rest as the fan is driven. */
void nv50_therm_info(struct nv50_core *c, struct nv50_therm_info_out *o);

/* clk.c: the clocks as the PLLs are set (read only, nvkm/subdev/clk/nv50.c) */
u32  nv50_clk_crystal(u32 strap);                   /* kHz, from the 0x101000 strap */
void nv50_clk_read(struct nv50_core *c, struct nv50_clocks *out);
/* the domains from out's raw registers (r_*) alone, as nv50_clk_read does after its reads */
void nv50_clk_decode(u32 chipset, struct nv50_clocks *out);

/* instmem.c */
int  nv50_instmem_init(struct nv50_core *c);
u32  nv50_instmem_rd32(struct nv50_core *c, u64 vram_addr);
void nv50_instmem_wr32(struct nv50_core *c, u64 vram_addr, u32 v);
void nv50_instmem_done(struct nv50_core *c);        /* nvkm_done: flush BAR writes */
void nv50_instmem_window_lost(struct nv50_core *c); /* after INT 10h: 0x1700 may have moved */
int  nv50_gpuobj_new(struct nv50_core *c, u32 size, int align, nv_bool zero,
                     struct nv50_gpuobj *parent, struct nv50_gpuobj *out);
void nv50_gpuobj_del(struct nv50_core *c, struct nv50_gpuobj *o);
u32  nv50_ro32(struct nv50_core *c, const struct nv50_gpuobj *o, u32 off);
void nv50_wo32(struct nv50_core *c, const struct nv50_gpuobj *o, u32 off, u32 v);
void nv50_wo64(struct nv50_core *c, const struct nv50_gpuobj *o, u32 off, u64 v);

/* mmu.c */
int  nv50_vm_new(struct nv50_core *c, struct nv50_vm *vm, const char *name, u64 start, u64 size);
void nv50_vm_del(struct nv50_core *c, struct nv50_vm *vm);
int  nv50_vm_join(struct nv50_core *c, struct nv50_vm *vm, const struct nv50_gpuobj *inst);
void nv50_vm_part(struct nv50_core *c, struct nv50_vm *vm, const struct nv50_gpuobj *inst);
int  nv50_vm_boot(struct nv50_core *c, struct nv50_vm *vm);
int  nv50_vm_get(struct nv50_core *c, struct nv50_vm *vm, u64 va, u64 size, u32 shift);
int  nv50_vm_map_vram(struct nv50_core *c, struct nv50_vm *vm, u64 va, u64 size,
                      u64 vram, const struct nv50_vm_map *map);
int  nv50_vm_map_dma(struct nv50_core *c, struct nv50_vm *vm, u64 va, u64 size,
                     u64 bus, const struct nv50_vm_map *map);
void nv50_vm_unmap(struct nv50_core *c, struct nv50_vm *vm, u64 va, u64 size, u32 shift);
void nv50_vm_flush(struct nv50_core *c, struct nv50_vm *vm);
int  nv50_vm_pde(const struct nv50_vm_pgt *pgt, u64 *pdata);   /* NV50_ERR_INVAL for an unexpected table */
u64  nv50_vm_pte(u64 addr, const struct nv50_vm_map *map, u32 log2blk);
u32  nv50_mmu_kind_type(u32 kind);                  /* 0x01 no bank swizzle, 0x02 swizzled, 0x7f invalid */
nv_bool nv50_mmu_kind_valid(u32 kind);
int  nv50_mmu_init(struct nv50_core *c);
int  nv50_mmu_map(struct nv50_core *c, u32 domain, u64 phys, u64 size, u32 memtype, u32 shift, gpu_addr *va);
/* The same with PTE compression: comp NV_G80_COMPRESSION_SINGLE/DOUBLE
 * needs 64 KiB pages (shift 16) and VRAM, and the cells
 * [tag, tag + (size >> 16) * comp) allocated as one run (comptag.c);
 * anything else is NV50_ERR_INVAL, logged. comp NONE = nv50_mmu_map. */
int  nv50_mmu_map_comp(struct nv50_core *c, u32 domain, u64 phys, u64 size, u32 memtype, u32 shift,
                       u32 comp, u32 tag, gpu_addr *va);
void nv50_mmu_unmap(struct nv50_core *c, gpu_addr va, u64 size, u32 shift);
void nv50_mmu_flush(struct nv50_core *c);
void nv50_mmu_fini(struct nv50_core *c);

/* comptag.c: the tag pool (docs/history/plans/fsaa-compression-plan.md C1) */
#define NV50_COMPTAG_MAX   4096u                    /* the PTE's TAG field is 12 bits */
int  nv50_comptag_init(struct nv50_core *c);        /* reads NV_PFB_COMP_MAX_TAG; nv50_vram_init calls it */
void nv50_comptag_fini(struct nv50_core *c);
u32  nv50_comptag_mode(u32 kind);                   /* the compression a kind gets with COMPRESS, NONE = refused */
nv_bool nv50_comptag_zeta_kind(u32 kind);           /* Z32 / Z32_S8_X24 at MS1..MS8 (0x40-0x43, 0x60-0x63) */
/* nv50_comptag_mode with the C4 experiment switch (c->comptag_zeta_try) applied: what nv50_bo_alloc uses */
u32  nv50_comptag_mode_for(const struct nv50_core *c, u32 kind);
int  nv50_comptag_alloc(struct nv50_core *c, u32 n, u32 *first);   /* n cells in one run; NV50_ERR_NOMEM if none */
void nv50_comptag_free(struct nv50_core *c, u32 first, u32 n);
nv_bool nv50_comptag_owned(const struct nv50_core *c, u32 first, u32 n);   /* exactly one allocated run */
u32  nv50_comptag_free_cells(const struct nv50_core *c);
u32  nv50_comptag_largest_free(const struct nv50_core *c);

/* bo.c */
int  nv50_vram_init(struct nv50_core *c);
int  nv50_bo_alloc(struct nv50_core *c, const struct nv50_bo_alloc_in *in, u32 owner, struct nv50_bo_alloc_out *out);
int  nv50_bo_free(struct nv50_core *c, u32 handle, u32 chan, u32 seq);
int  nv50_bo_free_client(struct nv50_core *c, u32 handle, u32 chan, u32 seq);  /* an ioctl: not kernel BOs; deferred = OK */
struct nv50_bo *nv50_bo_lookup(struct nv50_core *c, u32 handle);
struct nv50_bo *nv50_bo_new_kernel(struct nv50_core *c, u64 size, u32 flags);   /* core-owned VRAM BO, CPU-mapped */
void nv50_bo_reap(struct nv50_core *c);             /* free BOs whose gating fence passed */
struct nv50_bo *nv50_bo_by_gpu(struct nv50_core *c, u64 va);   /* the BO whose GPU VA range holds va */
/* A fault/trap address in words: which BO, its kind, compression and
 * tag cells (os_err, `who` first); callable from the interrupt handler. */
void nv50_bo_describe_va(struct nv50_core *c, u64 va, const char *who);

/* fifo.c */
int  nv50_fifo_init(struct nv50_core *c);
int  nv50_chan_create(struct nv50_core *c, const struct nv50_chan_create_in *in, u32 owner, struct nv50_chan_create_out *out);
int  nv50_chan_destroy(struct nv50_core *c, u32 chan);
int  nv50_chan_destroy_client(struct nv50_core *c, u32 chan);  /* an ioctl: not an orphan (owner.c's); see NV50_CHAN_DESTROY_MSEC */
int  nv50_chan_teardown(struct nv50_core *c, u32 chan);        /* owner.c: no drain, the kick bounded (the reclaim's destroy) */
void nv50_chan_kill(struct nv50_core *c, u32 chan);
int  nv50_chan_submit(struct nv50_core *c, u32 chan, u32 ib_first, u32 ib_count, u32 *fence_seq);
u32  nv50_ramht_hash(u32 bits, u32 chid, u32 handle);
/* RAMHT insert: allocate and write the object with `bind`, then the entry. */
typedef int (*nv50_bind_fn)(struct nv50_core *c, struct nv50_chan *ch, struct nv50_gpuobj *o, u32 arg);
int  nv50_ramht_add(struct nv50_core *c, struct nv50_chan *ch, u32 handle, u32 context, nv50_bind_fn bind, u32 arg);
void nv50_dmaobj_bind(struct nv50_core *c, struct nv50_gpuobj *o, u32 cls, u64 start, u64 limit);
struct nv50_chan *nv50_chan_by_inst(struct nv50_core *c, u64 inst);

/* gr.c */
int  nv50_gr_init(struct nv50_core *c);
void nv50_gr_close(struct nv50_core *c);            /* frees the generated context program (nv50_core_close) */
int  nv50_gr_bind_classes(struct nv50_core *c, struct nv50_chan *ch);
void nv50_gr_unbind(struct nv50_core *c, struct nv50_chan *ch, u32 kick_ms);   /* the context save kick's wait */
int  nv50_gr_tlb_flush(struct nv50_core *c);
void nv50_gr_intr(struct nv50_core *c);
int  nv50_gr_trap_handler(struct nv50_core *c, nv_bool display, nv_bool ack, int chid, u64 inst);
void nv50_gr_dump(struct nv50_core *c);

/* fence.c */
u32  nv50_fence_current(struct nv50_core *c, u32 chan);
int  nv50_fence_wait(struct nv50_core *c, u32 chan, u32 seq, u32 timeout_ms);

/* intr.c */
void nv50_mc_reset(struct nv50_core *c, u32 pmc_mask);
void nv50_mc_init(struct nv50_core *c);
int  nv50_fb_init(struct nv50_core *c);
void nv50_fb_fini(struct nv50_core *c);
void nv50_fb_intr(struct nv50_core *c);
void nv50_fifo_intr(struct nv50_core *c);
int  nv50_intr_init(struct nv50_core *c);
void nv50_intr_fini(struct nv50_core *c);
void nv50_intr(struct nv50_core *c);                 /* the handler body, callable for polling */
void nv50_dump_hang_state(struct nv50_core *c, u32 chan);

/* owner.c: the BOs (BO_OWN) and channels (CHAN_OWN) of a Win32 process
 * when Windows destroys it */
int  nv50_bo_own(struct nv50_core *c, u32 handle, u32 owner);   /* a client BO without an owner */
int  nv50_chan_own(struct nv50_core *c, u32 chan, u32 owner);   /* a client channel without an owner, not a shared one */
/* the owner's channels and BOs orphans; the channels the GPU is idle on
 * destroyed, then the BOs nothing can use freed (waiting up to wait_ms
 * for that); the number of channels and BOs it owned */
u32  nv50_owner_release_all(struct nv50_core *c, u32 owner, u32 wait_ms);
u32  nv50_owner_disown_all(struct nv50_core *c, u32 owner);     /* its BOs and channels nobody's (never reclaimed) */
/* what the owner holds now: its BOs (not orphans, not freed and waiting
 * for a fence) plus its channels; *kb (may be NULL) the BOs' size */
u32  nv50_owner_held(struct nv50_core *c, u32 owner, u32 *kb);
/* The gamma rule (core/disp/design.md section 10, rule K2): a
 * ramp set by a process that holds buffers or channels then is kept
 * across every native mode set while that process holds them; when it
 * ends or gives up the last one the identity goes back at once. A ramp
 * set by a process that holds nothing (pid 0: not known) goes at the next
 * mode set, as without the rule. The release to the VBIOS, a give-up and
 * the VBE path load the identity whatever the rule says.
 *   gamma_set_by: GAMMA_SET from `pid`, the setter recorded;
 *   gamma_mode_set_keep: before every MODE_SET, arms the native set's
 *     keep (disp/native.c) when the setter holds something now;
 *   gamma_owner_gone: the setter is dead_pid (its death) or, dead_pid 0,
 *     holds nothing now (after a free): the rule says the identity;
 *   gamma_owner_end: the setter forgotten and, with reset, the identity
 *     back (without: the VxD's test switch GammaDeathReset 0). */
int     nv50_gamma_set_by(struct nv50_core *c, const struct nv50_gamma *in, u32 pid);
nv_bool nv50_gamma_mode_set_keep(struct nv50_core *c);
nv_bool nv50_gamma_owner_gone(struct nv50_core *c, u32 dead_pid);
void    nv50_gamma_owner_end(struct nv50_core *c, nv_bool reset, const char *why);
void nv50_owner_reap(struct nv50_core *c);          /* free the orphans if nothing can use them now */
void nv50_bo_stats(struct nv50_core *c, struct nv50_bo_stats_out *out);    /* reaps first */
/* fifo.c: nothing queued on any channel (each fetched and drained) and
 * PGRAPH not busy */
nv_bool nv50_gpu_idle(struct nv50_core *c);
/* fifo.c: nothing of this channel can still run (all of it fetched and
 * drained, or stopped by the core) and PGRAPH not busy, twice 2 ms apart */
nv_bool nv50_chan_gpu_idle(struct nv50_core *c, u32 chan);
nv_bool nv50_chan_any_errored(struct nv50_core *c);  /* an active channel was killed (never drains) */
const char *nv50_client_name(u32 client_type);       /* "GDI", "D3D", ... for the log */

/* screen.c: api.h SCREEN_GET/SCREEN_SET. nv50_screen_lost: the display
 * is not Windows' until the next report (a native MODE_SET, MODE_RELEASE) */
int  nv50_screen_set(struct nv50_core *c, const struct nv50_screen *in);
void nv50_screen_get(struct nv50_core *c, struct nv50_screen *out);
void nv50_screen_lost(struct nv50_core *c, const char *why);

/* disp/disp.c (the rest of the display API is disp/disp.h) */
void nv50_disp_intr(struct nv50_core *c);           /* PMC source 0x04000000, when c->disp exists */
void nv50_disp_fini(struct nv50_core *c);
void nv50_disp_mem_free(struct nv50_core *c);       /* the core's fini: after nv50_disp_fini, before instmem goes */
/* disp/native.c */
void nv50_native_fini(struct nv50_core *c);         /* after nv50_core_fini: the ROM and the state */
void nv50_native_get_info(const struct nv50_core *c, struct nv50_info *out);
u32  nv50_native_curs_lin(const struct nv50_core *c);     /* GET_INFO curs_lin (M8) */

/* mode_vbe.c: the api.h display calls; each goes to disp/native.c when
 * the native path is in use (nv50_mode_list probes for it) */
int  nv50_mode_list(struct nv50_core *c, const struct nv50_mode_list_in *in, struct nv50_mode_list_out *out);
int  nv50_mode_set(struct nv50_core *c, const struct nv50_mode_set_in *in, struct nv50_mode_set_out *out);
int  nv50_mode_release(struct nv50_core *c, u32 reason, u32 policy);
/* disp/native.c: a second screen when the display is released for a
 * full-screen DOS box (MODE_RELEASE with NV50_RELEASE_SWITCH while the
 * engine is still ours: the mini-VDD's PRE_HIRES_TO_VGA, or nv50.drv's
 * SwitchToBgnd when it comes first): nv50_core.dos_second. The release
 * calls nv50_native_dos_prepare itself. Not an api.h request. */
#define NV50_DOS2ND_DARK    0u      /* head 1 off: the second screen without a signal */
#define NV50_DOS2ND_SAME    1u      /* its outputs onto head 0: both screens show the DOS program */
int  nv50_native_dos_prepare(struct nv50_core *c, u32 second);
int  nv50_disp_ports(struct nv50_core *c, struct nv50_disp_ports_out *out);     /* API 9: DISP_PORTS */
int  nv50_disp_identify(struct nv50_core *c, u32 on);                           /* API 9: DISP_IDENTIFY */
int  nv50_disp_rescan(struct nv50_core *c, struct nv50_disp_rescan_out *out);   /* API 9: DISP_RESCAN */
int  nv50_scanout_base(struct nv50_core *c, u32 vram_offset, nv_bool wait_vblank);
int  nv50_scanout_status(struct nv50_core *c, struct nv50_scanout_status_out *out);
int  nv50_palette_set(struct nv50_core *c, u32 first, u32 count, const u32 *rgb);
/* api.h GAMMA_SET/GET/LUT (native modes; the VBE path takes the identity
 * only). nv50_gamma_reset puts the identity back (the VxD: a process that
 * owned buffers died without its cleanup). */
int  nv50_gamma_set(struct nv50_core *c, const struct nv50_gamma *in);
int  nv50_gamma_get(struct nv50_core *c, struct nv50_gamma *out);
int  nv50_gamma_lut(struct nv50_core *c, struct nv50_gamma_lut_out *out);
void nv50_gamma_reset(struct nv50_core *c, const char *why);
/* M8: the hardware cursor (native only; NV50_ERR_UNSUPP on the VBE path).
 * `bits` is in->bits_lin resolved by the caller (the VxD: the client's
 * linear address; Linux: a pointer). */
int  nv50_cursor_set(struct nv50_core *c, const struct nv50_cursor_set_in *in, const u8 *bits, struct nv50_cursor_set_out *out);
int  nv50_cursor_move(struct nv50_core *c, s32 x, s32 y);
int  nv50_scanout_map(struct nv50_core *c);
void nv50_scanout_unmap(struct nv50_core *c);

/* util (intr.c): nvkm_snprintbf/nvkm_enum_find equivalents for log lines */
struct nv50_bitfield { u32 mask; const char *name; };
struct nv50_enum { u32 value; const char *name; const struct nv50_enum *data; };
void nv50_snprintbf(char *buf, u32 len, const struct nv50_bitfield *bf, u32 value);
const struct nv50_enum *nv50_enum_find(const struct nv50_enum *en, u32 value);

/* Waits (nvkm_msec): poll until a register condition holds or `ms` pass.
 * Returns 0 when (rd32(reg) & mask) == val, -1 on timeout. */
int  nv50_wait_eq(struct nv50_core *c, u32 reg, u32 mask, u32 val, u32 ms);
int  nv50_wait_ne(struct nv50_core *c, u32 reg, u32 mask, u32 val, u32 ms);

/* convenience */
static __inline u32 nv_rd32(struct nv50_core *c, u32 off) { return os_rd32(&c->bar0, off); }
static __inline void nv_wr32(struct nv50_core *c, u32 off, u32 v) { os_wr32(&c->bar0, off, v); }
static __inline u8 nv_rd08(struct nv50_core *c, u32 off) { return os_rd08(&c->bar0, off); }
static __inline void nv_wr08(struct nv50_core *c, u32 off, u8 v) { os_wr08(&c->bar0, off, v); }
static __inline u32 nv_mask(struct nv50_core *c, u32 off, u32 mask, u32 val)
{
    u32 t = nv_rd32(c, off);
    nv_wr32(c, off, (t & ~mask) | val);
    return t;
}

#endif /* NV50CORE_CORE_H */
