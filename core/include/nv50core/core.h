/*
 * core.h - internal API of the GPU core.
 *
 * One `struct nv50_core` per device. The VxD and nv50tool each own exactly
 * one. Clients of the core (inside the same address space: the VxD's ioctl
 * dispatcher, or the tool) call these functions; ring-3 clients only ever
 * see api.h.
 *
 * Bring-up order, mirroring nouveau's nvkm init:
 *   nv50_core_open      map BARs, read BOOT0, size VRAM          (bar.c)
 *   nv50_vram_init      heap over the usable VRAM range          (vram.c)
 *   nv50_instmem_init   instance memory for page tables, RAMHT    (instmem.c)
 *   nv50_mmu_init       page directory, identity map the VBE fb   (mmu.c)
 *   nv50_bar_init       BAR1/BAR3 VM channels                     (bar.c)
 *   nv50_intr_init      hook IRQ, enable PMC sources              (intr.c)
 *   nv50_fifo_init      PFIFO, playlist                            (fifo.c)
 *   nv50_gr_init        PGRAPH, ctxprog upload                     (gr.c)
 * then channels, fences and clients.
 */
#ifndef NV50CORE_CORE_H
#define NV50CORE_CORE_H

#include "nv50core/types.h"
#include "nv50core/api.h"
#include "os/os.h"

#define NV50_MAX_CHANNELS   32      /* hardware allows 128; keep it small for the owner table */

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
    struct vram_block *head;
    u32 nblocks;
};

/* First-fit allocator with free-list coalescing. OS-independent, unit
 * tested in core/tests/test_vram.c. `align` must be a power of two. */
int  vram_heap_init(struct vram_heap *h, u64 base, u64 size);
void vram_heap_fini(struct vram_heap *h);
int  vram_alloc(struct vram_heap *h, u64 size, u64 align, u64 *out_offset);
int  vram_free(struct vram_heap *h, u64 offset);
u64  vram_largest_free(const struct vram_heap *h);
int  vram_check(const struct vram_heap *h);   /* invariant check, returns 0 if consistent */

/* ---------------------------------------------------------------- buffers */

struct nv50_bo {
    u32 handle;
    u32 domain;                 /* enum nv50_bo_domain */
    u32 layout, tile_mode, memtype;
    u64 size;
    u64 vram_offset;            /* VRAM domain */
    struct os_pinned sys;       /* SYSMEM domain */
    gpu_addr gpu;
    void *cpu;                  /* CPU mapping if requested */
    u32 owner;                  /* process id on Win9x, 0 on Linux */
    u32 pending_free_chan, pending_free_seq;
    struct nv50_bo *next;
};

/* ---------------------------------------------------------------- channels */

struct nv50_chan {
    u32 id;                     /* hardware channel id, 1..NV50_MAX_CHANNELS-1 (0 reserved) */
    u32 client_type;
    u32 owner;
    struct nv50_bo *pb;         /* pushbuffer ring */
    struct nv50_bo *ib;         /* IB ring */
    struct nv50_bo *fence;      /* fence page */
    u64 ramfc;                  /* instmem offset of the channel's RAMFC */
    u64 ramht;                  /* instmem offset of RAMHT */
    u64 pgd;                    /* instmem offset of the page directory (shared VM at first) */
    u32 ib_put;                 /* software copy */
    u32 fence_seq;              /* last sequence emitted */
    volatile u8 *user;          /* control area in BAR0 */
    nv_bool active;
};

/* ---------------------------------------------------------------- the core */

struct nv50_core {
    struct os_bar_map bar0, bar1, bar3;
    u32 boot0, chipset;
    u64 vram_size, vram_rsvd_head, vram_rsvd_tail;
    u32 fb_offset, fb_pitch, fb_width, fb_height, fb_bpp;   /* VBE framebuffer at open */

    struct vram_heap vram;
    struct vram_heap instmem;   /* a VRAM region reserved for instance memory, addressed through BAR3 */
    u64 pgd;                    /* page directory, instmem offset */

    struct nv50_bo *bos;
    u32 next_handle;
    struct nv50_chan chans[NV50_MAX_CHANNELS];

    nv_bool debug;
    nv_bool have_irq;
    nv_bool fifo_ready, gr_ready;
};

/* bar.c */
int  nv50_core_open(struct nv50_core *c);
void nv50_core_close(struct nv50_core *c);
int  nv50_bar_init(struct nv50_core *c);
void nv50_core_get_info(const struct nv50_core *c, struct nv50_info *out);

/* instmem.c */
int  nv50_instmem_init(struct nv50_core *c);
u32  nv50_instmem_rd32(struct nv50_core *c, u64 off);
void nv50_instmem_wr32(struct nv50_core *c, u64 off, u32 v);

/* mmu.c */
int  nv50_mmu_init(struct nv50_core *c);
int  nv50_mmu_map(struct nv50_core *c, gpu_addr va, u64 phys, u64 size, u32 memtype, nv_bool sysmem);
int  nv50_mmu_unmap(struct nv50_core *c, gpu_addr va, u64 size);
void nv50_mmu_flush(struct nv50_core *c);

/* bo.c */
int  nv50_bo_alloc(struct nv50_core *c, const struct nv50_bo_alloc_in *in, u32 owner, struct nv50_bo_alloc_out *out);
int  nv50_bo_free(struct nv50_core *c, u32 handle, u32 chan, u32 seq);
struct nv50_bo *nv50_bo_lookup(struct nv50_core *c, u32 handle);

/* fifo.c */
int  nv50_fifo_init(struct nv50_core *c);
int  nv50_chan_create(struct nv50_core *c, const struct nv50_chan_create_in *in, u32 owner, struct nv50_chan_create_out *out);
int  nv50_chan_destroy(struct nv50_core *c, u32 chan);
int  nv50_chan_submit(struct nv50_core *c, u32 chan, u32 ib_first, u32 ib_count, u32 *fence_seq);

/* gr.c */
int  nv50_gr_init(struct nv50_core *c);
int  nv50_gr_bind_classes(struct nv50_core *c, struct nv50_chan *ch);

/* fence.c */
u32  nv50_fence_current(struct nv50_core *c, u32 chan);
int  nv50_fence_wait(struct nv50_core *c, u32 chan, u32 seq, u32 timeout_ms);

/* intr.c */
int  nv50_intr_init(struct nv50_core *c);
void nv50_intr_fini(struct nv50_core *c);
void nv50_dump_hang_state(struct nv50_core *c, u32 chan);

/* owner.c */
void nv50_owner_release_all(struct nv50_core *c, u32 owner);

/* mode_vbe.c */
int  nv50_mode_list(struct nv50_core *c, struct nv50_mode_list_out *out);
int  nv50_mode_set(struct nv50_core *c, const struct nv50_mode_set_in *in, struct nv50_mode_set_out *out);
int  nv50_scanout_base(struct nv50_core *c, u32 vram_offset, nv_bool wait_vblank);

/* convenience */
static __inline u32 nv_rd32(struct nv50_core *c, u32 off) { return os_rd32(&c->bar0, off); }
static __inline void nv_wr32(struct nv50_core *c, u32 off, u32 v) { os_wr32(&c->bar0, off, v); }
static __inline u32 nv_mask(struct nv50_core *c, u32 off, u32 mask, u32 val)
{
    u32 t = nv_rd32(c, off);
    nv_wr32(c, off, (t & ~mask) | val);
    return t;
}

#endif /* NV50CORE_CORE_H */
