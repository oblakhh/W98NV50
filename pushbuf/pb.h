/* SPDX-License-Identifier: MIT */
/*
 * pb.h - pushbuffer writer shared by every client (nv50.drv through a flat
 * selector, nv50hal.dll, nv50tool, tests).
 *
 * NV50-family pushbuffers use the NV04-style method header:
 *
 *   bit 31..29  type: 000 = incrementing, 010 = non-incrementing
 *   bit 28..18  count (number of data words)
 *   bit 15..13  subchannel
 *   bit 12..2   method >> 2  (methods are byte offsets, 4-byte aligned)
 *
 * (Mesa: src/gallium/drivers/nouveau/nv50/nv50_winsys.h BEGIN_NV04 /
 * BEGIN_NI04; envytools docs/fifo/puller.rst.)
 *
 * Submission in IB mode: the client fills a ring, then appends an IB entry
 * (64-bit: address | (length_in_words << 42); bit 41 is NON_MAIN, see
 * rnndb IB_ENTRY in core/hw/nv50_defs.h and nouveau nvif/chan506f.c) and
 * writes IB_PUT in the channel's control page. All of that is in pb_kick().
 *
 * This header is plain C89-compatible so the 16-bit driver can include it;
 * the ring arithmetic is 32-bit only. (Verified: make watcom-check compiles
 * it with wcc in nv50.drv's C89 mode. Open question for drv16: there, in
 * the small model, the pointers in struct pb are 16-bit near pointers, so
 * the inline writers can reach 64 KB of one segment, not a 256 KB ring
 * through a flat selector; see docs/toolchain.md.)
 */
#ifndef NV50_PB_H
#define NV50_PB_H

#include "nv50core/types.h"
#include "nv50core/api.h"

struct pb;

/* Pointers into the channel's memory. 32-bit clients use flat pointers.
 * The 16-bit display driver (Open Watcom, small model) gives each region a
 * selector, so the pointers are far and each region must fit one 64 KB
 * segment: nv50.drv asks for a 64 KB pushbuffer (docs/toolchain.md "The
 * 16-bit headers"). */
#if defined(__WATCOMC__) && !defined(__386__)
#define PB_FAR __far
#else
#define PB_FAR
#endif

/* One 32-bit load or store, for the channel's registers and for words the
 * GPU reads or writes (ring, IB, fence). 32-bit code does that anyway; the
 * 16-bit driver would split a u32 access into two 16-bit ones. The
 * control area takes only 32-bit accesses (envytools fifo/dma-pusher.rst:
 * "Everything in the area should be accessed as 32-bit integers, like
 * almost all of the MMIO space"): nv50.drv's split IB_PUT stores made the
 * pusher run into IB entries never written (DMA_PUSHER IB_EMPTY,
 * 2026-11-01, docs/history/hardware-2026-12-13.md). A split fence read can tear when the
 * sequence crosses 0xFFFF. */
#if defined(__WATCOMC__) && !defined(__386__)
/* The upper halves of the 32-bit registers are not ours: 16-bit code that
 * runs at interrupt time (nv50.drv's MoveCursor/CheckCursor wait for the
 * GPU) would otherwise change them under whatever 386 code it interrupted
 * (the DIB engine, KERNEL, or these very helpers). So the work is done in
 * ECX, saved and restored, and only AX and DX change. A first version used
 * EAX/EDX directly and hung Windows at random after a DOS box
 * (docs/history/hardware-2026-12-13.md 2026-11-02). */
u32  pb_rd32_16(volatile const void PB_FAR *a);
void pb_wr32_16(volatile void PB_FAR *a, u32 v);
#pragma aux pb_rd32_16 = \
    ".386"                \
    "push ecx"            \
    "mov ecx, es:[bx]"    \
    "mov ax, cx"          \
    "shr ecx, 16"         \
    "mov dx, cx"          \
    "pop ecx"             \
    parm [es bx] value [dx ax] modify exact [ax dx];
#pragma aux pb_wr32_16 = \
    ".386"                \
    "push ecx"            \
    "mov cx, dx"          \
    "shl ecx, 16"         \
    "mov cx, ax"          \
    "mov es:[bx], ecx"    \
    "pop ecx"             \
    parm [es bx] [dx ax] modify exact [];
#define PB_RD32(a)      pb_rd32_16((volatile const void PB_FAR *)(a))
#define PB_WR32(a, v)   pb_wr32_16((volatile void PB_FAR *)(a), (v))
#else
#define PB_RD32(a)      (*(volatile const u32 *)(a))
#define PB_WR32(a, v)   (*(volatile u32 *)(a) = (v))
#endif

/* Called while pb waits for the GPU to consume ring or IB space; `polls`
 * counts the calls of this wait, 0 on the first. Return 0 to poll again,
 * non-zero to give up (pb_space then returns 0, pb_kick fails). pb is
 * freestanding, so the client owns the delay, the timeout and the hang
 * report (CLAUDE.md rule 7). With no callback pb polls a bounded number of
 * times and gives up without any report, so every client that drives a real
 * card must set one. */
typedef int  (*pb_wait_fn)(struct pb *p, u32 polls, void *ctx);
/* Hands IB entries [first, first + count) (indices modulo ib_entries) to
 * the GPU. Default: write IB_PUT in the control page. nv50tool routes it
 * through nv50_chan_submit, which checks the entries first. */
typedef int  (*pb_submit_fn)(struct pb *p, u32 first, u32 count, void *ctx);

struct pb {
    volatile u32 PB_FAR *base;   /* pushbuffer ring, CPU writable */
    gpu_addr gpu;           /* its GPU address */
    u32 size_words;
    u32 cur;                /* next free word */
    u32 seg_start;          /* first word of the segment not yet in an IB entry */

    volatile u32 PB_FAR *ib;     /* IB ring, 2 words per entry */
    gpu_addr ib_gpu;
    u32 ib_entries;
    u32 ib_put;             /* software copy of the IB_PUT index */

    volatile u8 PB_FAR *ctrl;    /* channel control page */
    volatile u32 PB_FAR *fence;  /* fence page word 0 */
    gpu_addr fence_gpu;
    u32 fence_seq;
    u32 chan;

    /* Ring reuse (as nouveau nvif/chan.c nvif_chan_dma_wait and
     * nvif_chan_gpfifo_wait with chan506f.c's read_get functions): the
     * pushbuffer is free up to the GPU's fetch position, read from the
     * control page's DMA_MGET/DMA_MGET_HIGH (0x58/0x5c, valid when bit 31
     * is set), and the IB ring up to IB_GET (0x88). */
    volatile u8 PB_FAR *user;    /* control page the GET pointers are read from; pb_init sets it to ctrl */
    u32 hw_get;             /* last valid fetch position, in words from base */
    u32 ib_get_seen;        /* IB_GET as last read */
    u32 ib_kicked;          /* IB index up to which entries were handed to the GPU */
    u32 submitted;          /* entries were handed over at least once: DMA_MGET is ours from then on */
    pb_wait_fn wait;
    pb_submit_fn submit;
    void *cb_ctx;
};

#define PB_HDR_INCR(subc, mthd, n)   ((u32)(n) << 18 | (u32)(subc) << 13 | (u32)(mthd))
#define PB_HDR_NI(subc, mthd, n)     (0x40000000u | PB_HDR_INCR(subc, mthd, n))

/* Makes room for words_needed contiguous words and returns the words
 * available (>= words_needed), or 0 if the wait for the GPU was given up
 * (then nothing may be emitted). Reaching the end of the ring closes the
 * current segment, hands it to the GPU and continues at word 0 once the GPU
 * has moved past it. Callers must not emit more than they asked for. */
u32  pb_space(struct pb *p, u32 words_needed);
#if !(defined(__WATCOMC__) && !defined(__386__))
void pb_init(struct pb *p, const struct nv50_chan_create_out *ch);   /* flat clients only */
#endif
/* Same, from pointers; used by pb_init and by hosts where the u32 lin fields cannot hold a pointer (Linux tests). */
void pb_init_ptrs(struct pb *p, volatile u32 PB_FAR *base, gpu_addr gpu, u32 size_bytes,
                  volatile u32 PB_FAR *ib, gpu_addr ib_gpu, u32 ib_entries,
                  volatile u8 PB_FAR *ctrl, volatile u32 PB_FAR *fence, gpu_addr fence_gpu, u32 chan);

static __inline void pb_push(struct pb *p, u32 v)
{
    u32 i = p->cur++;
    PB_WR32(&p->base[i], v);
}

static __inline void pb_begin(struct pb *p, u32 subc, u32 mthd, u32 n)
{
    pb_push(p, PB_HDR_INCR(subc, mthd, n));
}

static __inline void pb_begin_ni(struct pb *p, u32 subc, u32 mthd, u32 n)
{
    pb_push(p, PB_HDR_NI(subc, mthd, n));
}

static __inline void pb_method1(struct pb *p, u32 subc, u32 mthd, u32 v)
{
    pb_begin(p, subc, mthd, 1);
    pb_push(p, v);
}

static __inline void pb_push64(struct pb *p, u64 v)   /* high word first, as the 3D class wants addresses */
{
    pb_push(p, (u32)(v >> 32));
    pb_push(p, (u32)v);
}

/* Emits a release that writes the next sequence number to word 0 of the
 * fence page and returns that number: the 3D class's query methods
 * (NV50_3D QUERY_ADDRESS/SEQUENCE/GET, SHORT) on subchannel NV50_SUBCH_3D,
 * exactly Mesa's screen fence. This is the project's only fence. It needs
 * the 3D object bound on NV50_SUBCH_3D and its DMA_QUERY slot set to a VM
 * ctxdma (Mesa nv50_screen_init_hwctx binds DMA_ZETA..DMA_CLIPID, which
 * includes DMA_QUERY, to its VRAM ctxdma); the core binds the 3D class in
 * every channel's RAMHT (core/gr.c), the client emits the bind. Why not an
 * M2MF copy or a PFIFO semaphore: docs/hw/bringup.md "Fences". */
u32  pb_fence(struct pb *p);   /* 0 if there was no room (the wait gave up) */

/* A cheaper fence: the channel's reference counter. The FIFO method
 * REF_CNT (0x50, any subchannel) makes the puller wait until the engine
 * is idle and then sets the counter, which the control area shows at
 * 0x48 (envytools fifo/puller.rst "Syncing with host: reference counter";
 * rnndb USER_DMA.REF; nouveau's nv10/nv50_fence). No memory write and no
 * 3D query, so no pipeline drain beyond the wait for idle. Takes the next
 * sequence number from the same counter as pb_fence. 2 words; 0 if there
 * was no room. */
#define PB_CHAN_REF 0x48
u32  pb_ref(struct pb *p);
static __inline nv_bool pb_ref_passed(const struct pb *p, u32 seq)
{
    return (s32)(PB_RD32(p->ctrl + PB_CHAN_REF) - seq) >= 0;
}

/* Closes the current segment into an IB entry and hands every entry not
 * yet handed over to the GPU (the submit callback, or IB_PUT). Returns 0,
 * or non-zero if an IB slot never became free or the submit failed. */
int  pb_kick(struct pb *p);

/* Forgets every word and IB entry not yet handed to the GPU: cur goes
 * back to where the first of them starts (a wrap hands everything over
 * first, so they are one run). For a writer that died between writing
 * methods and pb_kick (hal32: a process killed inside the HAL), whose
 * words may name memory that is gone. Returns the words dropped. */
u32  pb_drop_unkicked(struct pb *p);

/* Is sequence `seq` complete? Wrap-safe. */
static __inline nv_bool pb_fence_passed(const struct pb *p, u32 seq)
{
    return (s32)(PB_RD32(p->fence) - seq) >= 0;
}

#endif /* NV50_PB_H */
