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

struct pb {
    volatile u32 *base;     /* pushbuffer ring, CPU writable */
    gpu_addr gpu;           /* its GPU address */
    u32 size_words;
    u32 cur;                /* next free word */
    u32 seg_start;          /* first word of the segment not yet in an IB entry */

    volatile u32 *ib;       /* IB ring, 2 words per entry */
    gpu_addr ib_gpu;
    u32 ib_entries;
    u32 ib_put;             /* software copy of the IB_PUT index */

    volatile u8 *ctrl;      /* channel control page */
    volatile u32 *fence;    /* fence page word 0 */
    gpu_addr fence_gpu;
    u32 fence_seq;
    u32 chan;
};

#define PB_HDR_INCR(subc, mthd, n)   ((u32)(n) << 18 | (u32)(subc) << 13 | (u32)(mthd))
#define PB_HDR_NI(subc, mthd, n)     (0x40000000u | PB_HDR_INCR(subc, mthd, n))

/* Space check: callers must ensure room before emitting; pb_space() wraps
 * the ring when the tail is too small and returns the words available. */
u32  pb_space(struct pb *p, u32 words_needed);
void pb_init(struct pb *p, const struct nv50_chan_create_out *ch);
/* Same, from pointers; used by pb_init and by hosts where the u32 lin fields cannot hold a pointer (Linux tests). */
void pb_init_ptrs(struct pb *p, volatile u32 *base, gpu_addr gpu, u32 size_bytes,
                  volatile u32 *ib, gpu_addr ib_gpu, u32 ib_entries,
                  volatile u8 *ctrl, volatile u32 *fence, gpu_addr fence_gpu, u32 chan);

static __inline void pb_push(struct pb *p, u32 v)
{
    p->base[p->cur++] = v;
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
u32  pb_fence(struct pb *p);

/* Closes the current segment into an IB entry and rings the doorbell. */
void pb_kick(struct pb *p);

/* Is sequence `seq` complete? Wrap-safe. */
static __inline nv_bool pb_fence_passed(const struct pb *p, u32 seq)
{
    return (s32)(*p->fence - seq) >= 0;
}

#endif /* NV50_PB_H */
