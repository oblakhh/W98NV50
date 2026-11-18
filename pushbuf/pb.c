/* SPDX-License-Identifier: MIT */
/* pb.c - ring management, IB entries, fences. See pb.h. */
#include "pb.h"
#include "nv50_classes.h"
#include "hw/nv50_defs.h"

/* pushbuf is linked into ring-3 clients that have no OS layer, so it stays
 * freestanding: no os.h, no libc. */
static void pb_zero(void *d, u32 n) { u8 *p = (u8 *)d; while (n--) *p++ = 0; }

#if defined(__GNUC__)
#  define PB_WMB() __sync_synchronize()
#elif defined(__WATCOMC__) && defined(__386__)
   void pb_wmb_(void);
#  pragma aux pb_wmb_ = "lock or dword ptr [esp], 0" modify exact [] ;
#  define PB_WMB() pb_wmb_()
#elif defined(__WATCOMC__)
/* 16-bit (nv50.drv): [esp] means SS with all 32 bits of ESP, whose upper
 * half is undefined in 16-bit code (it faulted, exception 0B, 2026-11-01).
 * A locked read-modify-write of a word in DS orders the stores the same. */
static u16 pb_wmb_word;
static void pb_wmb16(void) { _asm { lock or pb_wmb_word, 0 } }
#  define PB_WMB() pb_wmb16()
#else
#  define PB_WMB() ((void)0)
#endif

void pb_init_ptrs(struct pb *p, volatile u32 PB_FAR *base, gpu_addr gpu, u32 size_bytes,
                  volatile u32 PB_FAR *ib, gpu_addr ib_gpu, u32 ib_entries,
                  volatile u8 PB_FAR *ctrl, volatile u32 PB_FAR *fence, gpu_addr fence_gpu, u32 chan)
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
    p->user = ctrl;
    /* Read back the hardware IB_PUT so a re-opened channel continues where it was. */
    p->ib_put = PB_RD32(p->ctrl + NV50_CHAN_IB_PUT) % p->ib_entries;
    p->ib_kicked = p->ib_put;
    p->ib_get_seen = PB_RD32(p->ctrl + NV50_CHAN_IB_GET) % p->ib_entries;
}

#if !(defined(__WATCOMC__) && !defined(__386__))
void pb_init(struct pb *p, const struct nv50_chan_create_out *ch)
{
    pb_init_ptrs(p, (volatile u32 *)(uptr)ch->pb_lin, ch->pb_gpu, ch->pb_size,
                 (volatile u32 *)(uptr)ch->ib_lin, ch->ib_gpu, ch->ib_entries,
                 (volatile u8 *)(uptr)ch->ctrl_lin, (volatile u32 *)(uptr)ch->fence_lin,
                 ch->fence_gpu, ch->chan);
}
#endif

/* Control-page offsets of the GET pointers (rnndb fifo/g80_pfifo.xml
 * USER_DMA: DMA_MGET 0x58, DMA_MGET_HIGH 0x5c with VALID bit 31 and
 * ADDR_HIGH 7:0, IB_GET 0x88; test_pb.c checks them against the generated
 * header). nouveau nvif/chan506f.c reads the same three. */
#define PB_USER_MGET        0x58
#define PB_USER_MGET_HIGH   0x5c
#define PB_MGET_VALID       0x80000000u
#define PB_POLLS_NO_WAITFN  1000000u

static u32 pb_rd_user(const struct pb *p, u32 off)
{
    return PB_RD32(p->user + off);
}

/* Give the client a chance to wait; non-zero = give up. n counts this
 * wait's calls from 0 (callers pass polls++). By value, not by pointer: in
 * the 16-bit driver (-zu, SS != DS) the address of a local is not a near
 * pointer. */
static int pb_wait(struct pb *p, u32 n)
{
    if (p->wait) return p->wait(p, n, p->cb_ctx);
    return n + 1 >= PB_POLLS_NO_WAITFN;
}

/* The GPU's fetch position in the ring, in words (nvif_chan506f_read_get:
 * keep the last value while DMA_MGET is not valid). A position outside the
 * ring (another buffer) is ignored: nv50_chan_submit only accepts entries
 * inside it. */
static u32 pb_read_get(struct pb *p)
{
    u32 lo, hi;
    /* Before our first submission the value is not about our data (the core
     * creates RAMFC zeroed, so it should read invalid anyway). */
    if (!p->submitted) return p->hw_get;
    lo = pb_rd_user(p, PB_USER_MGET);
    hi = pb_rd_user(p, PB_USER_MGET_HIGH);
    if (hi & PB_MGET_VALID) {
        u64 a = (u64)(hi & 0xffu) << 32 | lo;
        if (a >= p->gpu && a <= p->gpu + (u64)p->size_words * 4)
            p->hw_get = (u32)((a - p->gpu) >> 2);
    }
    return p->hw_get;
}

/* Before the kick, as nouveau's WRITE_PUT for pushbuffers in VRAM
 * (nouveau_dma.h: mb(), then nouveau_bo_rd32(push.buffer, 0)): a barrier
 * and a read through BAR1, which returns only after the writes before it.
 * (Not the cause of the IB_EMPTY hang of 2026-11-01, which was split
 * 16-bit stores to IB_PUT, see PB_WR32; neither this nor a g84_bar_flush
 * changed it.) nv50hal.dll's and nv50gl.dll's vertex rings rely on it for
 * the vertices they copy through BAR1 before a kick: no copy reads itself
 * back (hal32/d3d/vtx.h; gl/arrays.c since 2026-11-16). */
static u32 pb_flush_sink;
static void pb_flush_writes(struct pb *p)
{
    u32 last = (p->ib_put + p->ib_entries - 1) % p->ib_entries;
    PB_WMB();
    pb_flush_sink += PB_RD32(&p->ib[last * 2 + 1]);
}

/* Hands the entries not handed over yet to the GPU. */
static int pb_submit_pending(struct pb *p)
{
    u32 count = (p->ib_put + p->ib_entries - p->ib_kicked) % p->ib_entries;
    int r = 0;
    if (count == 0) return 0;
    pb_flush_writes(p);
    if (p->submit) r = p->submit(p, p->ib_kicked, count, p->cb_ctx);
    else PB_WR32(p->ctrl + NV50_CHAN_IB_PUT, p->ib_put);
    if (r == 0) {
        p->ib_kicked = p->ib_put;
        p->submitted = 1;
    }
    return r;
}

/* Waits for a free IB slot (nvif_chan_gpfifo_wait: free = GET - PUT - 1).
 * Entries not handed over are handed over first, or the GPU would never
 * free one. */
static int pb_ib_wait(struct pb *p)
{
    u32 polls = 0;
    /* By the IB_GET read last time: GET only moves towards PUT, so this
     * never finds room that is not there, and it spares a read of the
     * control page (uncached, about 1.3 us under VFIO) per kick. */
    if ((p->ib_get_seen + p->ib_entries - p->ib_put - 1) % p->ib_entries) return 0;
    for (;;) {
        u32 get = pb_rd_user(p, NV50_CHAN_IB_GET) % p->ib_entries;
        p->ib_get_seen = get;
        if ((get + p->ib_entries - p->ib_put - 1) % p->ib_entries) return 0;
        if (pb_submit_pending(p)) return 1;
        if (pb_wait(p, polls++)) return 1;
    }
}

static int pb_close_segment(struct pb *p)
{
    u32 words = p->cur - p->seg_start;
    u64 addr, entry;
    if (words == 0) return 0;
    if (pb_ib_wait(p)) return 1;
    addr = p->gpu + (u64)p->seg_start * 4;
    /* IB entry (rnndb fifo/g80_pfifo.xml bitset IB_ENTRY, nv50_defs.h):
     * ADDRESS bits 39:2 hold the byte address, SIZE bits 63:42 hold the
     * length in bytes >> 2, i.e. in words. Matches nouveau
     * nvif/chan506f.c nvif_chan506f_gpfifo_push(): high word =
     * upper_32_bits(addr) | (size >> 2) << 10. NON_MAIN (bit 41) stays 0. */
    entry = (addr & NV_IB_ENTRY_ADDRESS__MASK) |
            (((u64)words << NV_IB_ENTRY_SIZE__SHIFT) & NV_IB_ENTRY_SIZE__MASK);
    PB_WR32(&p->ib[p->ib_put * 2 + 0], (u32)entry);
    PB_WR32(&p->ib[p->ib_put * 2 + 1], (u32)(entry >> 32));
    p->ib_put = (p->ib_put + 1) % p->ib_entries;
    p->seg_start = p->cur;
    return 0;
}

u32 pb_space(struct pb *p, u32 words_needed)
{
    u32 polls = 0;
    /* One word always stays free so that GET == cur means "all consumed". */
    if (words_needed + 1 > p->size_words) return 0;
    /* By the fetch position read last time: the GPU only moves on from
     * there, so the room this finds is there (it may find too little; then
     * the loop below reads the hardware). Spares two uncached reads per
     * call while the ring has room, which is nearly always. */
    {
        u32 get = p->hw_get, free = get <= p->cur ? p->size_words - p->cur : get - p->cur - 1;
        if (free >= words_needed) return free;
    }
    for (;;) {
        u32 get = pb_read_get(p), free;
        if (get <= p->cur) {
            /* The GPU is behind us in this lap (or has caught up): the tail
             * is free. nvif_chan_dma_wait: if the tail is too short, submit
             * what we have and continue at word 0 once the GPU has left it. */
            free = p->size_words - p->cur;
            if (free >= words_needed) return free;
            if (pb_close_segment(p) || pb_submit_pending(p)) return 0;
            if (get == 0) {
                if (pb_wait(p, polls++)) return 0;
                continue;
            }
            p->cur = 0;
            p->seg_start = 0;
            continue;
        }
        /* Wrapped: free up to one word before the GPU. Everything between
         * here and GET was handed over in the previous lap. If that is not
         * enough, the GPU may already be idle at the wrap point with this
         * lap's words not handed over yet: hand them over before waiting,
         * or it never moves (review 2026-11-01). */
        free = get - p->cur - 1;
        if (free >= words_needed) return free;
        if (pb_close_segment(p) || pb_submit_pending(p)) return 0;
        if (pb_wait(p, polls++)) return 0;
    }
}

u32 pb_fence(struct pb *p)
{
    u32 seq;
    if (!pb_space(p, 5)) return 0;
    seq = ++p->fence_seq;
    if (seq == 0) seq = ++p->fence_seq;   /* 0 means "no fence" to callers */
    /* Same five words as Mesa nv50/nv50_screen.c nv50_screen_fence_emit():
     * NV50_FIFO_PKHDR(NV50_3D(QUERY_ADDRESS_HIGH), 4); PUSH_DATAh(addr);
     * PUSH_DATA(addr); PUSH_DATA(seq); PUSH_DATA(QUERY_GET bits), with the
     * QUERY_GET value in nv50_classes.h NV50_FENCE_QUERY_GET. Mesa puts 3D
     * on subchannel 3 (nv50_winsys.h SUBC_3D); we use api.h NV50_SUBCH_3D. */
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_QUERY_ADDRESS_HIGH, 4);
    pb_push64(p, p->fence_gpu);
    pb_push(p, seq);
    pb_push(p, NV50_FENCE_QUERY_GET);
    return seq;
}

u32 pb_ref(struct pb *p)
{
    u32 seq;
    if (!pb_space(p, 2)) return 0;
    seq = ++p->fence_seq;
    if (seq == 0) seq = ++p->fence_seq;   /* 0 means "no fence" to callers */
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_SUBCHAN_REF_CNT, seq);
    return seq;
}

u32 pb_drop_unkicked(struct pb *p)
{
    u32 start = p->seg_start, dropped;
    if (p->ib_put != p->ib_kicked) {    /* closed segments not handed over: the first one's start */
        u64 addr = (u64)PB_RD32(&p->ib[p->ib_kicked * 2 + 0]) | (u64)PB_RD32(&p->ib[p->ib_kicked * 2 + 1]) << 32;
        u64 at = (addr & NV_IB_ENTRY_ADDRESS__MASK) - p->gpu;
        if (at / 4 < p->size_words) start = (u32)(at / 4);
        p->ib_put = p->ib_kicked;
    }
    dropped = p->cur >= start ? p->cur - start : 0;
    if (start <= p->cur) p->cur = start;
    p->seg_start = p->cur;
    return dropped;
}

int pb_kick(struct pb *p)
{
    if (pb_close_segment(p)) return 1;
    return pb_submit_pending(p);
}
