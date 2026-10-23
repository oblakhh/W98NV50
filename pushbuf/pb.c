/* pb.c - ring management, IB entries, fences. See pb.h. */
#include "pb.h"
#include "nv50_classes.h"

/* pushbuf is linked into ring-3 clients that have no OS layer, so it stays
 * freestanding: no os.h, no libc. */
static void pb_zero(void *d, u32 n) { u8 *p = (u8 *)d; while (n--) *p++ = 0; }

#if defined(__GNUC__)
#  define PB_WMB() __sync_synchronize()
#elif defined(__WATCOMC__)
   void pb_wmb_(void);
#  pragma aux pb_wmb_ = "lock or dword ptr [esp], 0" modify exact [] ;
#  define PB_WMB() pb_wmb_()
#else
#  define PB_WMB() ((void)0)
#endif

void pb_init_ptrs(struct pb *p, volatile u32 *base, gpu_addr gpu, u32 size_bytes,
                  volatile u32 *ib, gpu_addr ib_gpu, u32 ib_entries,
                  volatile u8 *ctrl, volatile u32 *fence, gpu_addr fence_gpu, u32 chan)
{
    pb_zero(p, sizeof *p);
    p->base = base;
    p->gpu = gpu;
    p->size_words = size_bytes / 4;
    p->ib = ib;
    p->ib_gpu = ib_gpu;
    p->ib_entries = ib_entries;
    p->ctrl = ctrl;
    p->fence = fence;
    p->fence_gpu = fence_gpu;
    p->chan = chan;
    /* Read back the hardware IB_PUT so a re-opened channel continues where it was. */
    p->ib_put = *(volatile u32 *)(p->ctrl + NV50_CHAN_IB_PUT) % p->ib_entries;
}

void pb_init(struct pb *p, const struct nv50_chan_create_out *ch)
{
    pb_init_ptrs(p, (volatile u32 *)(uptr)ch->pb_lin, ch->pb_gpu, ch->pb_size,
                 (volatile u32 *)(uptr)ch->ib_lin, ch->ib_gpu, ch->ib_entries,
                 (volatile u8 *)(uptr)ch->ctrl_lin, (volatile u32 *)(uptr)ch->fence_lin,
                 ch->fence_gpu, ch->chan);
}

static void pb_close_segment(struct pb *p)
{
    u32 words = p->cur - p->seg_start;
    u64 addr, entry;
    if (words == 0) return;
    addr = p->gpu + (u64)p->seg_start * 4;
    /* IB entry: bits 39:2 address, bits 63:42 length in words (nouveau nv50_dma.c nv50_dma_push). */
    entry = (addr & 0xfffffffffcull) | ((u64)words << 42);
    p->ib[p->ib_put * 2 + 0] = (u32)entry;
    p->ib[p->ib_put * 2 + 1] = (u32)(entry >> 32);
    p->ib_put = (p->ib_put + 1) % p->ib_entries;
    p->seg_start = p->cur;
}

u32 pb_space(struct pb *p, u32 words_needed)
{
    /* Wrap to the start when the tail cannot hold the request. The reader
     * is the GPU via IB entries, so wrapping is free; overwriting data the
     * GPU has not consumed is what fences are for, and the caller waits on
     * the fence that covered the region before reusing it. Phase 1 adds
     * that bookkeeping (per-segment fence sequences). */
    if (p->cur + words_needed > p->size_words) {
        pb_close_segment(p);
        p->cur = 0;
        p->seg_start = 0;
    }
    return p->size_words - p->cur;
}

u32 pb_fence(struct pb *p)
{
    u32 seq = ++p->fence_seq;
    pb_space(p, 8);
    /* NV50_3D semaphore release: QUERY_ADDRESS_HIGH/LOW, QUERY_SEQUENCE, QUERY_GET
     * (Mesa nv50_query.c nv50_hw_query_fifo_wait / nv50_screen_fence_emit:
     *  BEGIN_NV04(push, NV50_3D(QUERY_ADDRESS_HIGH), 4); PUSH_DATAh/l(addr);
     *  PUSH_DATA(seq); PUSH_DATA(NV50_3D_QUERY_GET_MODE_WRITE_UNK0 | ...)).
     * Method offsets from nv50_3d.xml.h: QUERY_ADDRESS_HIGH 0x1b00. */
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_QUERY_ADDRESS_HIGH, 4);
    pb_push64(p, p->fence_gpu);
    pb_push(p, seq);
    pb_push(p, NV50_3D_QUERY_GET_FENCE);
    return seq;
}

u32 pb_fence_m2mf(struct pb *p, gpu_addr seq_src)
{
    /* Before 3D is up: M2MF copies 4 bytes from seq_src (a word the CPU
     * wrote with the sequence) to the fence page. Method layout: see
     * Mesa nv50_transfer.c nv50_m2mf_transfer_rect and nv_m2mf.xml.h. */
    u32 seq = ++p->fence_seq;
    (void)seq_src;
    (void)p;
    return seq;   /* phase 1: emit the M2MF copy */
}

void pb_kick(struct pb *p)
{
    pb_close_segment(p);
    PB_WMB();
    *(volatile u32 *)(p->ctrl + NV50_CHAN_IB_PUT) = p->ib_put;
}
