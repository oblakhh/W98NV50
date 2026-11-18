/* SPDX-License-Identifier: MIT */
/*
 * sgt.h - test fixture for simgpu's own tests. Builds the hardware
 * structures by hand, from envytools' documentation and rnndb (the
 * generated core/hw headers), never through the core:
 *   - a G84-style channel structure (g80-vm.rst "Channels": engine context
 *     DMA objects at 0x000-0x200, page directory at 0x200),
 *   - page tables (G80_PDE/G80_PTE), DMA objects (G80_DMAOBJ),
 *   - a RAMFC (G80_RAMFC), a RAMHT, a playlist,
 *   - an IB ring and pushbuffers (dma-pusher.rst command forms).
 *
 * Fixed VRAM layout (64 MiB model; VBIOS owns [0, 256K) and the last 1M):
 *   0x0c0000 RAMFC of channel CH          0x0d0000 playlist
 *   0x100000 channel structure of CH: +0x20 PGRAPH context DMA object,
 *            +0x200 page directory, +0x8000 RAMHT (4 KiB, 512 entries),
 *            +0x10000.. DMA objects, +0x11000.. graph objects
 *   0x200000 4K-page table for VA 0..64M (identity: VA == VRAM address)
 *   0x230000 64K-page table for VA 0x20000000..0x3fffffff
 *   0x300000 PGRAPH context (0x67000 bytes)
 *   0x400000 BAR channel structure (+0x200 page directory), 0x410000 its PT
 *   0x800000 IB ring (VA == address), 0x810000 pushbuffers
 *   0x1000000.. test data
 */
#ifndef SGT_H
#define SGT_H

#include "simgpu.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_defs.h"
#include "hw/nv50_regs_extra.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_m2mf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int sgt_fails;
#define CHECK(cond) do { if (!(cond)) { sgt_fails++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { unsigned long long _a = (unsigned long long)(a), _b = (unsigned long long)(b); \
    if (_a != _b) { sgt_fails++; fprintf(stderr, "FAIL %s:%d: %s == %s (0x%llx != 0x%llx)\n", \
    __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)

#define CH        3u
#define RAMFC     0x0c0000u
#define PLAYLIST  0x0d0000u
#define INST      0x100000u
#define RAMHT_OFF 0x8000u
#define PT4K      0x200000u
#define PT64K     0x230000u
#define GRCTX     0x300000u
#define GRCTX_SZ  0x67000u
#define BARINST   0x400000u
#define BARPT     0x410000u
#define IBRING    0x800000u
#define IB_ORDER  9u            /* 512 entries */
#define PBUF      0x810000u
#define DATA      0x1000000u

/* DMA object offsets in the channel structure, and their RAMHT handles */
#define DMA_VM_OFF   0x10000u   /* paged, whole VA space, RW */
#define DMA_RO_OFF   0x10020u   /* paged, read-only override */
#define DMA_SMALL_OFF 0x10040u  /* paged, base DATA, limit DATA+0xfff */
#define OBJ_M2MF_OFF 0x11000u
#define OBJ_2D_OFF   0x11010u
#define OBJ_3D_OFF   0x11020u
#define OBJ_BAD_OFF  0x11030u
#define H_VM    0xd0000001u
#define H_RO    0xd0000002u
#define H_SMALL 0xd0000003u
#define H_M2MF  0xbeef0000u
#define H_2D    0xbeef0001u
#define H_3D    0xbeef0002u
#define H_BAD   0xbeef00ffu
#define H_SWDMA 0xd0000009u     /* a DMA object entered with engine SOFTWARE */

struct sgt {
    struct simgpu *g;
    u8 *vram;
    u64 vram_size;
    u32 pb;                     /* next free pushbuffer byte (VA) */
    u32 ib_put;
    u32 seg;                    /* start of the segment being built */
    /* recorded events */
    struct simgpu_event ev[4096];
    u32 nev;
};

static inline void sgt_observer(void *ctx, const struct simgpu_event *e)
{
    struct sgt *t = ctx;
    if (e->kind == SIMGPU_EV_MMIO_RD || e->kind == SIMGPU_EV_MMIO_WR)
        return;
    if (t->nev < sizeof(t->ev) / sizeof(t->ev[0]))
        t->ev[t->nev++] = *e;
}

static inline u32 vrd(struct sgt *t, u64 a) { u32 v; memcpy(&v, t->vram + a, 4); return v; }
static inline void vwr(struct sgt *t, u64 a, u32 v) { memcpy(t->vram + a, &v, 4); }

/* g80-vm.rst PDE: word 0 type 1:0, target 3:2, size 6:5, address 31:12;
 * word 1 address 39:32 */
static inline void sgt_pde(struct sgt *t, u64 inst, u32 idx, u64 pt, u32 type, u32 size, u32 tgt)
{
    vwr(t, inst + 0x200 + idx * 8, (u32)(pt & 0xfffff000u) | size | tgt | type);
    vwr(t, inst + 0x200 + idx * 8 + 4, (u32)(pt >> 32) & 0xff);
}

/* g80-vm.rst PTE: present 0, RO 3, target 5:4, contig log2 9:7, address */
static inline void sgt_pte(struct sgt *t, u64 pt, u32 idx, u64 phys, u32 flags)
{
    vwr(t, pt + idx * 8, (u32)(phys & 0xfffff000u) | flags);
    vwr(t, pt + idx * 8 + 4, (u32)(phys >> 32) & 0xff);
}

/* g80-vm.rst DMA object: flags, limit, base, high bytes */
static inline void sgt_dmaobj(struct sgt *t, u64 at, u32 flags, u64 base, u64 limit)
{
    vwr(t, at + 0x00, flags);
    vwr(t, at + 0x04, (u32)limit);
    vwr(t, at + 0x08, (u32)base);
    vwr(t, at + 0x0c, (u32)(base >> 32 & 0xff) | (u32)(limit >> 32 & 0xff) << 24);
    vwr(t, at + 0x10, 0);
    vwr(t, at + 0x14, 0);
}

/* RAMHT insert, 512 entries: XOR-fold hash with linear probing, entry
 * { handle, engine << 20 | offset >> 4 } (the model's nouveau-derived
 * reading; see fifo.c). */
static inline void sgt_ramht(struct sgt *t, u32 handle, u32 engine, u32 off)
{
    u32 h = 0, x = handle, i;
    while (x) { h ^= x & 511; x >>= 9; }
    for (i = 0; i < 512; i++) {
        u64 e = INST + RAMHT_OFF + ((h + i) & 511) * 8;
        if (vrd(t, e + 4) == 0) {
            vwr(t, e, handle);
            vwr(t, e + 4, engine << 20 | off >> 4);
            return;
        }
    }
    abort();
}

#define DMA_FLAGS_VM_RW  (0x3d | NV_G80_DMAOBJ_FLAGS_TARGET_VM | NV_G80_DMAOBJ_FLAGS_ACCESSRW_READ_WRITE | \
                          NV_G80_DMAOBJ_FLAGS_ACCESSUS_USER_SUPERVISOR | 0x7fu << 22 | 3u << 29)
#define PTE_VRAM (NV_G80_PTE_PRESENT | NV_G80_PTE_TARGET_VRAM)

static inline void sgt_ctxprog(struct sgt *t, u32 n)
{
    u32 i;
    simgpu_wr32(t->g, NV_PGRAPH_CTXCTL_INDEX, 0);
    for (i = 0; i < n; i++)
        simgpu_wr32(t->g, NV_PGRAPH_CTXCTL_DATA, 0x00600000u + i);
}

/* Global init the way the documented registers say a driver must:
 * PFIFO caches/pusher/puller access, PGRAPH FIFO pull, automatic context
 * switches, a ctxprog. */
static inline void sgt_global_init(struct sgt *t)
{
    simgpu_wr32(t->g, NV_PFIFO_CACHES, NV_PFIFO_CACHES_REASSIGN);
    simgpu_wr32(t->g, NV_PFIFO_CACHE1_PUSH0, NV_PFIFO_CACHE1_PUSH0_ACCESS);
    simgpu_wr32(t->g, NV_PFIFO_CACHE1_PULL0, NV_PFIFO_CACHE1_PULL0_ACCESS);
    simgpu_wr32(t->g, NV_PGRAPH_FIFO_CONTROL, 1);
    simgpu_wr32(t->g, NV_PGRAPH_DEBUG_3, NV_PGRAPH_DEBUG_3_HW_CONTEXT_SWITCH);
    simgpu_wr32(t->g, NV_PFIFO_INTR_EN, 0xffffffffu);
    simgpu_wr32(t->g, NV_PGRAPH_INTR_EN, 0xffffffffu);
    simgpu_wr32(t->g, NV_PGRAPH_TRAP_EN, 0xffffffffu);
    /* PFB VM_FAULT bits 0-10: nouveau writes 0x001d07ff "to get meaningful
     * information from 100c90 on traps" (subdev/fb/nv50.c, fb/g84.c) */
    simgpu_wr32(t->g, NV_PFB_MMU_VM_FAULT, 0x001d07ffu);
    sgt_ctxprog(t, 16);
}

/* The channel structure, its VM and objects, RAMFC, channel table entry
 * and playlist for channel CH. */
static inline void sgt_channel(struct sgt *t)
{
    u32 i;
    /* PGRAPH engine context: DMA object at +0x20 (G84 selector 2), VRAM,
     * read-write, user-supervisor */
    sgt_dmaobj(t, INST + 0x20, NV_G80_DMAOBJ_FLAGS_TARGET_VRAM | NV_G80_DMAOBJ_FLAGS_ACCESSRW_READ_WRITE |
               NV_G80_DMAOBJ_FLAGS_ACCESSUS_USER_SUPERVISOR, GRCTX, GRCTX + GRCTX_SZ - 1);
    /* VA 0..64M -> VRAM 0..64M, 4K pages, PT_SIZE 64M (0x4000 entries);
     * the VBIOS-owned first 256K is not mapped */
    sgt_pde(t, INST, 0, PT4K, NV_G80_PDE_PT_TYPE_4K, NV_G80_PDE_PT_SIZE_64M, NV_G80_PDE_TARGET_VRAM);
    for (i = 0x40; i < 0x4000; i++)
        sgt_pte(t, PT4K, i, (u64)i << 12, PTE_VRAM);
    /* VA 0x20000000..: 64K pages */
    sgt_pde(t, INST, 1, PT64K, NV_G80_PDE_PT_TYPE_64K, 0, NV_G80_PDE_TARGET_VRAM);
    /* DMA objects */
    sgt_dmaobj(t, INST + DMA_VM_OFF, DMA_FLAGS_VM_RW, 0, 0xffffffffffull);
    sgt_dmaobj(t, INST + DMA_RO_OFF, (DMA_FLAGS_VM_RW & ~NV_G80_DMAOBJ_FLAGS_ACCESSRW__MASK) |
               NV_G80_DMAOBJ_FLAGS_ACCESSRW_READ_ONLY, 0, 0xffffffffffull);
    sgt_dmaobj(t, INST + DMA_SMALL_OFF, DMA_FLAGS_VM_RW, DATA, DATA + 0xfff);
    /* graph objects: class in the first 16 bits (puller.rst) */
    vwr(t, INST + OBJ_M2MF_OFF, NV50_M2MF_CLASS);
    vwr(t, INST + OBJ_2D_OFF, NV50_2D_CLASS);
    vwr(t, INST + OBJ_3D_OFF, NV50_3D_CLASS);
    vwr(t, INST + OBJ_BAD_OFF, 0x5097);     /* NV50_TESLA: G80 only */
    sgt_ramht(t, H_VM, 0, DMA_VM_OFF);
    sgt_ramht(t, H_RO, 0, DMA_RO_OFF);
    sgt_ramht(t, H_SMALL, 0, DMA_SMALL_OFF);
    sgt_ramht(t, H_SWDMA, 0, DMA_VM_OFF);
    sgt_ramht(t, H_M2MF, 1, OBJ_M2MF_OFF);
    sgt_ramht(t, H_2D, 1, OBJ_2D_OFF);
    sgt_ramht(t, H_3D, 1, OBJ_3D_OFF);
    sgt_ramht(t, H_BAD, 1, OBJ_BAD_OFF);
    /* RAMFC (rnndb G80_RAMFC) */
    memset(t->vram + RAMFC, 0, 0x100);
    vwr(t, RAMFC + NV_G80_RAMFC_DMA_FETCH, NV_PFIFO_CACHE1_DMA_FETCH_IB_ENABLE);
    vwr(t, RAMFC + NV_G80_RAMFC_DMA_INSTANCE, DMA_VM_OFF >> 4);
    vwr(t, RAMFC + NV_G80_RAMFC_IB_ADDRESS_LOW, IBRING);
    vwr(t, RAMFC + NV_G80_RAMFC_IB_CONFIG, IB_ORDER << NV_PFIFO_CACHE1_IB_CONFIG_ORDER__SHIFT);
    vwr(t, RAMFC + NV_G80_RAMFC_RAMHT, NV_PFIFO_RAMHT_SIZE_4K | NV_PFIFO_RAMHT_SEARCH_FULL | RAMHT_OFF >> 4);
    vwr(t, RAMFC + NV_G80_RAMFC_CHAN_INST, INST >> 12);
    vwr(t, RAMFC + NV_G80_RAMFC_CACHE_INST, (INST + 0x5000) >> 10);   /* G84+ PFIFO cache area */
    /* playlist: one 32-bit channel id */
    vwr(t, PLAYLIST, CH);
    simgpu_wr32(t->g, NV_PFIFO_CACHE1_PLAYLIST, PLAYLIST >> 12);
    simgpu_wr32(t->g, NV_PFIFO_CACHE1_PLAYLIST_LEN, 1);
    /* channel table: bind, then enable */
    simgpu_wr32(t->g, NV_PFIFO_CHAN_TABLE(CH), RAMFC >> 8);
    simgpu_wr32(t->g, NV_PFIFO_CHAN_TABLE(CH), RAMFC >> 8 | NV_PFIFO_CHAN_TABLE_ENABLE);
    t->pb = PBUF;
    t->ib_put = 0;
}

static inline void sgt_open(struct sgt *t, const struct simgpu_config *cfg)
{
    memset(t, 0, sizeof(*t));
    t->g = simgpu_create(cfg);
    if (!t->g) {
        fprintf(stderr, "simgpu_create failed\n");
        exit(1);
    }
    simgpu_set_log(t->g, getenv("SGT_LOG") ? atoi(getenv("SGT_LOG")) : 0);
    t->vram = simgpu_vram(t->g, &t->vram_size);
    simgpu_observe(t->g, sgt_observer, t);
}

static inline void sgt_full(struct sgt *t)
{
    sgt_open(t, NULL);
    sgt_global_init(t);
    sgt_channel(t);
}

static inline void sgt_close(struct sgt *t)
{
    simgpu_destroy(t->g);
    t->g = NULL;
}

/* ---- command stream (dma-pusher.rst "NV4 method submission commands") */


static inline void sgt_begin(struct sgt *t) { t->seg = t->pb; }
static inline void sgt_w(struct sgt *t, u32 w) { vwr(t, t->pb, w); t->pb += 4; }
static inline u32 hdr_inc(u32 subc, u32 mthd, u32 n) { return n << 18 | subc << 13 | mthd; }
static inline u32 hdr_ni(u32 subc, u32 mthd, u32 n) { return 0x40000000u | n << 18 | subc << 13 | mthd; }
static inline u32 hdr_long_ni(u32 subc, u32 mthd) { return 0x00030000u | subc << 13 | mthd; }
static inline void sgt_m(struct sgt *t, u32 subc, u32 mthd, u32 v) { sgt_w(t, hdr_inc(subc, mthd, 1)); sgt_w(t, v); }

/* IB entry (rnndb IB_ENTRY): address 39:2, NON_MAIN 41, size (words) 63:42 */
static inline void sgt_ib_entry(struct sgt *t, u64 addr, u32 words, u32 extra_hi)
{
    u64 e = (addr & NV_IB_ENTRY_ADDRESS__MASK) | (u64)words << NV_IB_ENTRY_SIZE__SHIFT;
    vwr(t, IBRING + t->ib_put * 8, (u32)e);
    vwr(t, IBRING + t->ib_put * 8 + 4, (u32)(e >> 32) | extra_hi);
    t->ib_put = (t->ib_put + 1) & ((1u << IB_ORDER) - 1);
}

/* close the segment into an IB entry and kick IB_PUT */
static inline void sgt_kick(struct sgt *t)
{
    sgt_ib_entry(t, t->seg, (t->pb - t->seg) / 4, 0);
    simgpu_wr32(t->g, NV_USER_DMA_IB_PUT(CH), t->ib_put);
}

static inline u32 sgt_count(struct sgt *t, u32 kind, u32 code)
{
    u32 i, n = 0;
    for (i = 0; i < t->nev; i++)
        if (t->ev[i].kind == kind && (code == ~0u || t->ev[i].a == code))
            n++;
    return n;
}

#endif /* SGT_H */
