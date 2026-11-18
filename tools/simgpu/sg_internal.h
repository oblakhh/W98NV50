/* SPDX-License-Identifier: MIT */
/*
 * sg_internal.h - simgpu's internal state, shared by simgpu.c (MMIO, PMC,
 * PBUS, PTIMER, PFB, events), vm.c (memory, DMA objects, page tables, TLB,
 * BAR windows), fifo.c (PFIFO) and gr.c (PGRAPH and the classes).
 *
 * Register offsets and fields come from the generated headers in core/hw
 * (rnndb names). Where a hardware fact comes from envytools' prose docs the
 * comment names the .rst file; where the docs are silent and the model
 * follows nouveau or Mesa the comment says
 *   "model follows nouveau here: <file:function>, no independent source".
 * tools/simgpu/README.md lists all of those spots.
 */
#ifndef SG_INTERNAL_H
#define SG_INTERNAL_H

#include "simgpu.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_defs.h"
#include "hw/nv50_regs_extra.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_m2mf.h"

/* Memory targets, rnndb g80_defs.xml g80_mem_target: 0 VRAM, 2 SYSRAM,
 * 3 SYSRAM_NO_SNOOP; 1 is "some other sysram" (rnndb) / "invalid, do not
 * use" (envytools docs/hw/memory/g80-vm.rst); the model rejects it. */
#define SG_TGT_VRAM   0u
#define SG_TGT_BAD    1u
#define SG_TGT_SYS    2u
#define SG_TGT_SYS_NS 3u

#define SG_NCHAN      128u   /* NV_PFIFO_CHAN_TABLE__LEN, NV_USER_DMA__LEN */
#define SG_NSUBC      8u
#define SG_CTXPROG_MAX 512u  /* see gr.c: CTXCTL code RAM size */
#define SG_TLB_ENTRIES 1024u
#define SG_NVMENG     16u    /* G80_VM_ENGINE is 4 bits (TLB_FLUSH ENGINE 19:16) */

/* Decoded DMA object (envytools docs/hw/memory/g80-vm.rst "DMA objects",
 * rnndb G80_DMAOBJ). Engines latch the object when it is bound; later
 * changes in memory are not seen until it is bound again (g80-vm.rst:
 * "Most engines cache the most recently bound DMA object"). */
struct sg_dmaobj {
    int valid;          /* 0: selector 0 or a NULL object: NULL_DMAOBJ fault */
    u32 sel;            /* offset in the channel structure >> 4 */
    u32 w[6];
    u32 cls;            /* FLAGS.CLASS */
    u32 target;         /* FLAGS.TARGET: 0 VM (paged), 1 VRAM, 2/3 SYSRAM */
    u32 accessrw;       /* FLAGS.ACCESSRW: 0 use PTE, 1 RO, 2 RW */
    u64 base, limit;    /* limit inclusive, see vm.c */
};

/* Who makes a GPU memory access: the channel whose page directory is used
 * and the VM engine/client/subclient triple of g80-vm.rst "VM users". */
struct sg_vmctx {
    u64 inst;           /* channel structure address */
    u32 inst_tgt;
    u32 eng, client, sub;
};

/* sg_xlate flags */
#define SG_XL_WRITE   1u
#define SG_XL_QUIET   2u   /* no fault record/event (BAR window build) */
#define SG_XL_NOTLB   4u   /* fresh walk, do not touch the TLB */
#define SG_XL_KIND_OUT 8u  /* on success *reason = resolved storage type | compression << 8 */

struct sg_tlbent {
    int valid;
    u64 pd;             /* inst | tgt */
    u64 vpn;            /* va >> 12 */
    u32 tgt, ro;
    u32 kind;           /* PTE storage type | compression << 8 */
    u64 phys;           /* 4 KiB page address */
};

struct sg_sysmem { u64 bus, size; u8 *host; };

/* PGRAPH per-channel state ("context"), per class kind. */
enum { SG_K_NONE = -1, SG_K_M2MF = 0, SG_K_2D, SG_K_3D, SG_K_COMPUTE, SG_NKIND };
struct sg_grclass {
    u32 m[0x2000 / 4];          /* last value written to each method */
    struct sg_dmaobj dma[32];   /* methods 0x180..0x1fc: DMA slots */
    u32 vtx_n;                  /* 2D: vertices of the primitive being built */
    s32 vtx_x[2], vtx_y[2];
};
struct sg_grchan {
    struct sg_grclass k[SG_NKIND];
    /* intro.rst NOTIFY state ("a notifier write is pending"): one per
     * PGRAPH context, not per class, so that a subchannel switch can be
     * detected while it is pending. */
    int notify_pending;
    u32 notify_type, notify_subc;
    int notify_kind;
};

/* halt reasons, cleared when the host acknowledges the PFIFO interrupt */
#define SG_HALT_PUSHER 1u
#define SG_HALT_CACHE  2u
#define SG_HALT_SEM    4u
#define SG_HALT_RUNAWAY 8u  /* cleared only by reloading the channel */

struct sg_chan {
    u32 id;
    u32 table;              /* CHAN_TABLE as written, PENDING masked off */
    int loaded;             /* RAMFC read into the model */
    u64 ramfc;
    u32 ramfc_tgt;
    u64 inst;               /* RAMFC.CHAN_INST: the channel structure */
    u32 inst_tgt;
    struct sg_dmaobj pushbuf;   /* RAMFC.DMA_INSTANCE */
    /* DMA pusher state, envytools docs/hw/fifo/dma-pusher.rst "Pusher state" */
    int ib_enable;
    u64 ib_addr;
    u32 ib_order, ib_get, ib_put;
    int user_put;           /* IB_PUT/DMA_PUT written through USER since load */
    u64 dma_get, dma_put, dma_mget, dma_limit;
    int mget_valid, nonmain;
    u32 put_high_ws, put_high_rs, get_high_rs, mget_high_rs;
    u32 mthd, subc, mcnt;   /* mthd in words (11 bits) */
    int ni, lenp;
    u32 dcount;
    int subr_active;
    u64 subr_return;
    int sli_enable, sli_active;
    u32 sli_mask;
    u32 rsvd_shadow, data_shadow;
    u32 push_err;           /* DMA_STATE.ERROR value while halted */
    /* puller, envytools docs/hw/fifo/puller.rst "Puller state" */
    u32 ramht;              /* RAMFC.RAMHT, PFIFO.RAMHT layout */
    u32 engines[SG_NSUBC];
    u32 last_engine;
    u32 ref;
    struct sg_dmaobj sem;
    u32 sem_off;
    int sem_off_valid;
    u64 sem_addr;
    u32 sem_seq;
    int acq_active, acq_mode, acq_source;
    u32 acq_value;
    u32 halt;
    u32 sem_err;            /* PULL0.SEMAPHORE_ERROR of the last error */
    int hash_failed;
    /* PGRAPH */
    u32 cls[SG_NSUBC];      /* class of the object bound per subchannel */
    int gr_bad;             /* engine context unusable; reported once */
    struct sg_grchan *gr;
};

struct simgpu {
    /* configuration */
    u32 chipset, hwunits;
    int strict;
    u64 vram_size, bar_size[2];
    u64 rsvd_head, rsvd_tail;
    /* memory */
    int memfd;
    u8 *vram;
    u8 *bar_cpu[2];         /* [0] BAR1, [1] BAR3 */
    u64 *bar_map[2];        /* per 4K page: 0 unmapped, else phys | 1 (| 2 RO) */
    struct sg_sysmem *sys;
    u32 nsys, capsys;
    u32 *regs;              /* 16 MiB BAR0 storage for plain registers */
    u8 *rom;
    u32 rom_len;
    /* observation */
    simgpu_observer obs;
    void *obs_ctx;
    u32 seq, errors, warns, warns_logged;
    const char *last_error;
    int log;
    /* time */
    u64 now;
    u32 step;
    int autorun, in_run;
    /* PMC / PBUS / PTIMER */
    u32 pmc_enable, pmc_intr_sw, pmc_intr_en;
    u32 pbus_intr, pbus_intr_en;
    u32 host_pmem, host_chan_peep, host_chan_bar, host_bar[2], host_peep;
    u32 timer_intr, timer_intr_en, timer_alarm;
    /* PFB MMU */
    u32 fault_ctl;          /* VM_FAULT bits 0..23 and INDEX as written */
    int fault_pending;
    u32 fault_words[6];
    struct sg_tlbent tlb[SG_NVMENG][SG_TLB_ENTRIES];
    /* PFIFO */
    u32 fifo_intr, fifo_intr_en;
    struct sg_chan chan[SG_NCHAN];
    u32 playlist[SG_NCHAN], playlist_n, rr, cur_chid;
    int cur_valid;
    /* PGRAPH */
    u32 gr_intr, gr_intr_en, gr_trap, gr_trap_en;
    u32 ctxprog[SG_CTXPROG_MAX], ctx_index, ctx_len;
    int gr_cur;             /* chid whose context is loaded, -1 none */
    u32 gr_cur_desc;        /* CTXCTL_CUR value */
};

/* ---- simgpu.c */
void sg_emit(struct simgpu *g, u32 kind, u32 a, u32 b, u32 c, u32 d, const char *what);
void sg_error(struct simgpu *g, u32 code, u32 b, u32 c, u32 d, const char *what);
void sg_warn(struct simgpu *g, u32 code, u32 b, u32 c, u32 d, const char *what);
u64  sg_ptimer(const struct simgpu *g);   /* 64-bit PTIMER value, low 5 bits 0 */
void sg_advance_method(struct simgpu *g);  /* virtual time cost of one method */

/* ---- vm.c */
int  sg_phys_read(struct simgpu *g, u32 tgt, u64 addr, void *buf, u32 len);
int  sg_phys_write(struct simgpu *g, u32 tgt, u64 addr, const void *buf, u32 len);
u32  sg_inst_rd32(struct simgpu *g, u32 tgt, u64 addr);
void sg_inst_wr32(struct simgpu *g, u32 tgt, u64 addr, u32 v);
void sg_dmaobj_read(struct simgpu *g, u64 inst, u32 inst_tgt, u32 sel, struct sg_dmaobj *o);
void sg_dmaobj_check_class(struct simgpu *g, const struct sg_dmaobj *o, const char *what);
int  sg_xlate(struct simgpu *g, const struct sg_vmctx *c, const struct sg_dmaobj *o,
              u64 logical, u32 len, u32 flags, u32 *tgt, u64 *phys, u32 *reason);
int  sg_dma_read(struct simgpu *g, const struct sg_vmctx *c, const struct sg_dmaobj *o,
                 u64 addr, void *buf, u32 len);
int  sg_dma_write(struct simgpu *g, const struct sg_vmctx *c, const struct sg_dmaobj *o,
                  u64 addr, const void *buf, u32 len);
void sg_tlb_flush(struct simgpu *g, u32 eng);
int  sg_bar_init(struct simgpu *g);
void sg_bar_fini(struct simgpu *g);
void sg_bar_remap(struct simgpu *g, int which);   /* 0 BAR1, 1 BAR3 */

/* ---- fifo.c */
u32  sg_fifo_rd(struct simgpu *g, u32 off);
void sg_fifo_wr(struct simgpu *g, u32 off, u32 v);
u32  sg_user_rd(struct simgpu *g, u32 off);
void sg_user_wr(struct simgpu *g, u32 off, u32 v);
void sg_fifo_reset(struct simgpu *g);
u32  sg_fifo_run(struct simgpu *g, u32 budget);
int  sg_fifo_line(const struct simgpu *g);
void sg_fifo_free(struct simgpu *g);

/* ---- gr.c */
#define SG_OK    0
#define SG_STALL 1   /* engine cannot accept now; method stays in the pushbuffer */
#define SG_FAIL  2   /* method consumed, an error was raised */
u32  sg_gr_rd(struct simgpu *g, u32 off);
void sg_gr_wr(struct simgpu *g, u32 off, u32 v);
void sg_gr_reset(struct simgpu *g);
int  sg_gr_ready(struct simgpu *g, struct sg_chan *ch);
int  sg_gr_bind(struct simgpu *g, struct sg_chan *ch, u32 subc, u32 addr);
int  sg_gr_method(struct simgpu *g, struct sg_chan *ch, u32 subc, u32 mthd, u32 data);
void sg_gr_kick(struct simgpu *g, u32 desc);
void sg_gr_chan_gone(struct simgpu *g, struct sg_chan *ch);
int  sg_gr_line(const struct simgpu *g);

/* small helpers */
static inline u32 sg_rd32le(const u8 *p)
{
    return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}
static inline void sg_wr32le(u8 *p, u32 v)
{
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
/* g80_channel descriptor (rnndb g80_defs.xml; g80-vm.rst "Channels"):
 * bits 0..27 address >> 12, bits 28..29 target. */
static inline u64 sg_desc_addr(u32 d) { return (u64)(d & 0x0fffffffu) << 12; }
static inline u32 sg_desc_tgt(u32 d)  { return (d >> 28) & 3u; }

#endif /* SG_INTERNAL_H */
