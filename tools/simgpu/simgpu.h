/* SPDX-License-Identifier: MIT */
/*
 * simgpu.h - a G92 (NV92, Tesla) device model for hardware-free tests of
 * the GPU core. Linux only, C99. The functions down to "additions" are
 * the contract agreed with the core's tests; what is modelled and how
 * faithfully: tools/simgpu/README.md.
 *
 * The model decodes hardware structures from envytools' hardware
 * documentation (docs/hw/) and the committed rnndb snapshot
 * (core/hw/gen/rnndb, generated headers core/hw/nv50_*.h), independently
 * of the core, which encodes them the way nouveau does. A disagreement
 * between the two is a bug in one of them.
 *
 * Everything the model knows about the hardware is "from source,
 * unverified on hardware".
 */
#ifndef SIMGPU_H
#define SIMGPU_H

#include "nv50core/types.h"

#ifdef __cplusplus
extern "C" {
#endif

struct simgpu;

struct simgpu_config {
    u32 chipset;       /* 0x92; PMC_ID CHIPSET field. Other PMC_ID fields: only
                          what a source documents for G92, else 0 */
    u32 vram_mb;       /* modelled VRAM; default 64 (keeps tests small).
                          PFB MEM_AMOUNT reports it */
    u32 hwunits;       /* value of 0x1540 (PBUS HWUNITS_0); default
                          0x030f00ff | the always-set bits a source documents */
    u32 bar1_mb;       /* default 256 */
    u32 bar3_mb;       /* PCI BAR3 (nouveau's "bar2") size; from sources */
    int strict;        /* 1: accesses to unmodelled registers count as errors */
};

/* Defaults for config fields left 0 (cfg == NULL: all defaults). */
#define SIMGPU_DEFAULT_CHIPSET   0x92
#define SIMGPU_DEFAULT_VRAM_MB   64
/* 0x030f00ff: 8 TPCs, 4 partitions, 2 MPs per TPC, the G92 maxima of
 * envytools docs/hw/gpu.rst (derivation: docs/hw/ctxprog.md). Bit 28:
 * rnndb bus/pbus.xml HWUNITS_0.UNK28 "Not setting bit 28 causes the card
 * to die", the only bit a source documents as always set. */
#define SIMGPU_DEFAULT_HWUNITS   0x130f00ffu
#define SIMGPU_DEFAULT_BAR1_MB   256
/* envytools docs/hw/bus/bars.rst: the RAMIN BAR "size is at least 16MB and
 * is set via straps". 16 is the documented minimum; the GTS 250's actual
 * strap is not known from any source in ref/. */
#define SIMGPU_DEFAULT_BAR3_MB   16

struct simgpu *simgpu_create(const struct simgpu_config *cfg); /* NULL = defaults */
void simgpu_destroy(struct simgpu *g);

/* BAR0 MMIO. Includes the PRAMIN window (0x700000, moved by 0x1700), PROM
   (0x300000, returns a small fake VBIOS image the test can supply), the
   channel USER areas (0xc00000 + chid*0x2000), PTIMER, and every register
   the core touches. */
u32  simgpu_rd32(struct simgpu *g, u32 off);
void simgpu_wr32(struct simgpu *g, u32 off, u32 v);
u8   simgpu_rd08(struct simgpu *g, u32 off);
void simgpu_wr08(struct simgpu *g, u32 off, u8 v);

/* CPU windows for PCI BAR1 and BAR3. Host mappings that alias the modelled
   VRAM exactly as the hardware would: before the BAR VM is configured BAR1
   is a linear window onto VRAM (the VESA framebuffer view); once the core
   programs the BAR VM (0x1704/0x1708/0x170c + page tables + flush), each
   page of the window is re-mapped (mmap MAP_FIXED|MAP_SHARED onto a memfd
   backing VRAM, at 4 KiB granularity) to the physical VRAM page the page
   tables select. Unmapped pages are PROT_NONE: touching them crashes the
   test, loudly. Pointers stay valid for the life of the simgpu.
   Read-only PTEs map PROT_READ. Returns NULL for any other bar number. */
volatile u8 *simgpu_bar(struct simgpu *g, int bar /* 1 or 3 */, u64 *size);

/* Physical VRAM for test inspection (the same memfd). */
u8 *simgpu_vram(struct simgpu *g, u64 *size);

/* System memory the GPU may access by bus address (pinned allocations
   registered by the OS layer). Returns 0, or -1 if the range overlaps a
   registered one or the arguments are invalid. Ranges need not be page
   aligned. */
int  simgpu_sysmem_add(struct simgpu *g, u64 bus, void *host, u64 size);
void simgpu_sysmem_remove(struct simgpu *g, u64 bus);

/* Legacy INTx line: level of (PMC interrupt sources & enables). */
int  simgpu_irq_line(struct simgpu *g);

/* Execution. A write to a channel's IB_PUT queues work. With autorun on
   (default) the model processes it synchronously inside simgpu_wr32; with
   autorun off, simgpu_step() processes up to `budget` methods across all
   channels and returns how many it ran (0 = idle).
   With autorun on, every simgpu_rd32/wr32 also retries channels blocked in
   a semaphore acquire, so polling the CPU side makes progress.
   simgpu_step() returns at least 1 when it made any progress (an IB entry
   fetched, a header decoded) even if no method was delivered. */
void simgpu_set_autorun(struct simgpu *g, int on);
u32  simgpu_step(struct simgpu *g, u32 budget);

/* Observation. */
enum simgpu_ev { SIMGPU_EV_MMIO_RD, SIMGPU_EV_MMIO_WR, SIMGPU_EV_METHOD,
                 SIMGPU_EV_FAULT, SIMGPU_EV_ERROR,
                 SIMGPU_EV_WARN     /* addition: valid use of something the
                                       model does not implement, or a doc
                                       ambiguity hit; not counted as error */
};
struct simgpu_event {
    u32 seq;           /* global, monotonic */
    u32 kind;          /* enum simgpu_ev */
    u32 a, b, c, d;    /* MMIO: a=offset b=value; METHOD: a=chid b=subc<<16|class
                          c=method d=data; FAULT/ERROR: a=code, b..d detail */
    const char *what;  /* short static description for FAULT/ERROR, else NULL */
};
/* FAULT detail: a = G80_VM_FAULT reason (NV_G80_VM_FAULT_*),
   b = vm engine | client << 8 | subclient << 16 | write << 24,
   c = address bits 0..31, d = address bits 32..39 (logical address as
   given to the DMA object). ERROR/WARN: a = enum simgpu_err. */
typedef void (*simgpu_observer)(void *ctx, const struct simgpu_event *e);
void simgpu_observe(struct simgpu *g, simgpu_observer fn, void *ctx);
u32  simgpu_error_count(const struct simgpu *g);

/* ---------------------------------------------------------------- additions
 * Everything below is outside the agreed contract; the functions above are
 * exactly the agreed signatures. */

enum simgpu_err {
    SIMGPU_ERR_NONE = 0,
    SIMGPU_ERR_MMIO_UNMODELLED,  /* strict: offset outside every modelled unit */
    SIMGPU_ERR_MMIO_READONLY,    /* write to a register rnndb marks read-only */
    SIMGPU_ERR_MMIO_DISABLED,    /* access to PFIFO/PGRAPH while PMC_ENABLE bit is 0 */
    SIMGPU_ERR_MMIO_ALIGN,       /* 32-bit access not 4-byte aligned */
    SIMGPU_ERR_VBIOS_VRAM,       /* GPU-side write into VBIOS-owned VRAM (rule 6) */
    SIMGPU_ERR_VRAM_RANGE,       /* physical VRAM address beyond the modelled size */
    SIMGPU_ERR_SYSMEM_UNMAPPED,  /* sysram bus address not registered */
    SIMGPU_ERR_BAD_TARGET,       /* memory target 1 ("invalid, do not use") */
    SIMGPU_ERR_VM_FAULT,         /* a GPU access faulted; FAULT event has details */
    SIMGPU_ERR_BAR_MAP,          /* a BAR page cannot be modelled (sysram target) */
    SIMGPU_ERR_CHAN_USER,        /* bad USER area use (chid 0/127, IB_PUT range) */
    SIMGPU_ERR_CHAN_SETUP,       /* bad channel table entry / RAMFC / playlist */
    SIMGPU_ERR_IB_ENTRY,         /* DMA_PUSHER IB_EMPTY */
    SIMGPU_ERR_PB_CMD,           /* DMA_PUSHER INVALID_CMD (and CALL/RET errors) */
    SIMGPU_ERR_PB_MTHD,          /* DMA_PUSHER INVALID_MTHD */
    SIMGPU_ERR_PB_MEM_FAULT,     /* DMA_PUSHER MEM_FAULT */
    SIMGPU_ERR_EMPTY_SUBCHANNEL, /* CACHE_ERROR: method to a subchannel bound to no engine */
    SIMGPU_ERR_RAMHT_MISS,       /* CACHE_ERROR: handle not found in RAMHT */
    SIMGPU_ERR_SEMAPHORE,        /* PFIFO SEMAPHORE error */
    SIMGPU_ERR_CTXPROG,          /* ctxprog upload over 512 words / none uploaded */
    SIMGPU_ERR_GR_CONTEXT,       /* channel's PGRAPH engine context unusable */
    SIMGPU_ERR_GR_CLASS,         /* PGRAPH ILLEGAL_CLASS */
    SIMGPU_ERR_GR_DATA,          /* PGRAPH DATA_ERROR (bad object / value) */
    SIMGPU_ERR_GR_NOTIFY,        /* PGRAPH DOUBLE_NOTIFY / NOTIFY without DMA_NOTIFY */
    SIMGPU_ERR_GR_TRAP,          /* PGRAPH access faulted (TRAP) */
    SIMGPU_ERR_UNMODELLED,       /* WARN only: valid but not implemented by the model */
    SIMGPU_ERR_DOC_AMBIGUOUS,    /* WARN only: input lands where the sources disagree */
    SIMGPU_ERR_RUNAWAY           /* PFIFO progressed without going idle past the bound */
};

/* Number of SIMGPU_EV_WARN events so far. */
u32  simgpu_warn_count(const struct simgpu *g);
/* `what` of the most recent ERROR, or NULL. */
const char *simgpu_last_error(const struct simgpu *g);
/* stderr logging: 0 silent, 1 errors (default), 2 errors and warnings. */
void simgpu_set_log(struct simgpu *g, int level);

/* PROM image at 0x300000. The model copies it. Default: a 512-byte image
   with the PCI expansion ROM signature 0x55 0xaa, length byte 1 and a
   zero checksum, rest 0. Reads past the image return 0. */
void simgpu_set_rom(struct simgpu *g, const void *img, u32 len);

/* VBIOS-owned VRAM (CLAUDE.md rule 6): [0, head) and [size - tail, size).
   Defaults 256 KiB and 1 MiB. Any GPU-side write there (PRAMIN, engines,
   PFIFO RAMFC save) is SIMGPU_ERR_VBIOS_VRAM. CPU writes through the BAR
   windows are plain memory stores and cannot be seen. */
void simgpu_set_vbios_reserved(struct simgpu *g, u64 head, u64 tail);

/* Virtual time in ns (PTIMER counts this, low 5 bits of TIME_LOW read 0).
   Every simgpu_rd32/wr32/rd08/wr08 advances it by the step (default
   1000 ns), every delivered method by 32 ns. */
u64  simgpu_time_ns(const struct simgpu *g);
void simgpu_advance(struct simgpu *g, u64 ns);
void simgpu_set_time_step(struct simgpu *g, u32 ns);

/* The uploaded ctxprog code RAM (CTXCTL_INDEX/CTXCTL_DATA), *len = number
   of words written (highest index + 1). */
const u32 *simgpu_ctxprog(const struct simgpu *g, u32 *len);

#ifdef __cplusplus
}
#endif

#endif /* SIMGPU_H */
