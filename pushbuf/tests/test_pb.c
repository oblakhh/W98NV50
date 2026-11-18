/* SPDX-License-Identifier: MIT */
/* test_pb.c - method header encoding and IB entry layout, against a fake channel. */
#include "pb.h"
#include "nv50_classes.h"
#include "hw/nv50_regs.h"
#include "hw/nv50_defs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static u32 ctrl[1024];          /* fake control page: MGET 0x58/0x5c, IB_GET 0x88, IB_PUT 0x8c */

static void set_mget(gpu_addr a, int valid)
{
    ctrl[0x58 / 4] = (u32)a;
    ctrl[0x5c / 4] = (u32)(a >> 32) & 0xff;
    if (valid) ctrl[0x5c / 4] |= 0x80000000u;
}

/* wait callback: counts calls; on call `advance_at` it moves the GPU (MGET
 * and/or IB_GET); returns `give_up` once calls reach `give_up_at`. */
static struct { u32 calls, advance_at, give_up_at; gpu_addr new_mget; u32 new_ib_get; int mget, ib; } w;

static int wait_cb(struct pb *p, u32 polls, void *ctx)
{
    (void)ctx;
    if (polls != w.calls) { fails++; fprintf(stderr, "FAIL: polls %u at call %u\n", polls, w.calls); }
    w.calls++;
    if (w.calls == w.advance_at) {
        if (w.mget) set_mget(w.new_mget, 1);
        if (w.ib) ctrl[0x88 / 4] = w.new_ib_get;
    }
    return w.give_up_at && w.calls >= w.give_up_at;
}

static struct { u32 calls, first, count; } sub;

static int submit_cb(struct pb *p, u32 first, u32 count, void *ctx)
{
    (void)ctx;
    sub.calls++; sub.first = first; sub.count = count;
    *(volatile u32 *)(p->ctrl + NV50_CHAN_IB_PUT) = p->ib_put;
    return 0;
}

int main(void)
{
    static u32 ring[1024], ib[64], fence[1024];
    struct pb p;
    u32 r, k;

    pb_init_ptrs(&p, ring, 0x2000000ull, sizeof ring, ib, 0x3000000ull, 32,
                 (volatile u8 *)ctrl, fence, 0x4000000ull, 3);

    /* header encoding matches Mesa's BEGIN_NV04: (n<<18)|(subc<<13)|mthd */
    CHECK(PB_HDR_INCR(2, 0x1b00, 4) == 0x00105b00u);
    CHECK(PB_HDR_NI(1, 0x0860, 16) == 0x40402860u);

    /* generated method offsets used by pb.c, against Mesa's nv50 headers */
    CHECK(NV50_2D_SUBCHAN_OBJECT == 0x0000);
    CHECK(NV50_3D_QUERY_ADDRESS_HIGH == 0x1b00);
    CHECK(NV50_3D_QUERY_SEQUENCE == 0x1b08);
    CHECK(NV50_3D_QUERY_GET == 0x1b0c);
    /* Mesa nv50_screen_fence_emit() QUERY_GET word, computed by hand from
     * Mesa nv50_3d.xml.h: UNK4 0x10 | UNIT_CROP 0xf000 | SHORT 0x10000000 */
    CHECK(NV50_FENCE_QUERY_GET == 0x1000f010u);
    /* class ids: nouveau include/nvif/class.h */
    CHECK(NV50_CLASS_M2MF == 0x5039 && NV50_CLASS_2D == 0x502d && NV84_CLASS_3D == 0x8297);
    /* api.h control-page offsets agree with rnndb USER_DMA (fifo/g80_pfifo.xml) */
    CHECK(NV50_CHAN_IB_PUT == NV_USER_DMA_IB_PUT(0) - NV_USER_DMA(0));
    CHECK(NV50_CHAN_IB_GET == NV_USER_DMA_IB_GET(0) - NV_USER_DMA(0));
    CHECK(NV_USER_DMA(3) == 0xc00000u + 3 * 0x2000u);

    pb_method1(&p, NV50_SUBCH_2D, NV50_2D_SUBCHAN_OBJECT, NV50_HANDLE_2D);
    CHECK(ring[0] == PB_HDR_INCR(1, 0, 1) && ring[1] == NV50_HANDLE_2D);

    CHECK(pb_fence(&p) == 1);
    CHECK(ring[2] == PB_HDR_INCR(2, 0x1b00, 4));
    CHECK(ring[3] == 0x0 && ring[4] == 0x4000000u && ring[5] == 1);
    CHECK(ring[6] == 0x1000f010u);   /* QUERY_GET as Mesa emits it for its fence */
    pb_kick(&p);
    /* one IB entry: address 0x2000000, 7 words (2 for the object bind, 5 for the fence) */
    CHECK(ib[0] == 0x02000000u && ib[1] == (7u << 10));
    CHECK(ctrl[NV50_CHAN_IB_PUT / 4] == 1);

    /* a segment above 4 GB (40-bit VA): address bits 39:32 go into the low
     * byte of the entry's high word, length in words at bit 42 (bit 10 of
     * the high word), as nouveau nvif_chan506f_gpfifo_push() builds it */
    p.gpu = 0x2345678000ull; p.cur = p.seg_start = 0;
    pb_push(&p, 0); pb_push(&p, 0);
    pb_kick(&p);
    CHECK(ib[2] == 0x45678000u && ib[3] == (0x23u | (2u << 10)));
    CHECK(ctrl[NV50_CHAN_IB_PUT / 4] == 2);

    /* control-page offsets pb.c reads, against rnndb USER_DMA */
    CHECK(NV_USER_DMA_DMA_MGET(0) - NV_USER_DMA(0) == 0x58);
    CHECK(NV_USER_DMA_DMA_MGET_HIGH(0) - NV_USER_DMA(0) == 0x5c);
    CHECK(NV_USER_DMA_DMA_MGET_HIGH_VALID == 0x80000000u);
    CHECK(p.user == (volatile u8 *)ctrl && p.ib_kicked == p.ib_put);

    /* wrap after the GPU caught up at 1020: continue at word 0, free up to
     * one word before the GPU */
    p.wait = wait_cb; memset(&w, 0, sizeof w);
    p.cur = p.seg_start = 1020;
    set_mget(p.gpu + 1020 * 4, 1);
    r = pb_space(&p, 8);
    CHECK(p.cur == 0 && r == 1019 && w.calls == 0);

    /* an MGET outside the ring (not ours) and an invalid one are ignored */
    set_mget(p.gpu + 2048 * 4, 1);
    CHECK(pb_space(&p, 8) == 1019);
    set_mget(p.gpu + 5 * 4, 0);
    CHECK(pb_space(&p, 8) == 1019);

    /* the wrap waits while the GPU is still at word 0, then continues */
    p.cur = p.seg_start = 1020; p.hw_get = 0;
    set_mget(p.gpu, 1);
    memset(&w, 0, sizeof w); w.advance_at = 3; w.mget = 1; w.new_mget = p.gpu + 600 * 4;
    r = pb_space(&p, 8);
    CHECK(w.calls == 3 && p.cur == 0 && r == 599);

    /* after the wrap, space ends one word before the GPU: wait until it moves */
    memset(&w, 0, sizeof w); w.advance_at = 2; w.mget = 1; w.new_mget = p.gpu + 1000 * 4;
    r = pb_space(&p, 700);
    CHECK(w.calls == 2 && r == 999);

    /* giving up: pb_space returns 0, nothing moves (the GPU is still at
     * 11 of the previous lap, as the client last read it: hw_get) */
    p.cur = p.seg_start = 10; p.hw_get = 11;
    set_mget(p.gpu + 11 * 4, 1);
    memset(&w, 0, sizeof w); w.give_up_at = 5;
    CHECK(pb_space(&p, 8) == 0 && w.calls == 5 && p.cur == 10);
    /* a request larger than the ring can never be met */
    CHECK(pb_space(&p, 1024) == 0);

    /* no callback: bounded polling, then give up */
    p.wait = 0;
    CHECK(pb_space(&p, 8) == 0);
    p.wait = wait_cb;

    /* full IB ring: pb_kick hands over pending entries, waits for IB_GET,
     * then writes the entry and IB_PUT */
    p.cur = p.seg_start = 0; p.hw_get = 0; set_mget(p.gpu, 1);
    k = p.ib_put;
    ctrl[0x88 / 4] = (k + 1) % 32;                       /* GET one ahead of PUT: no free slot */
    p.ib_get_seen = ctrl[0x88 / 4];                      /* ... as last read */
    memset(&w, 0, sizeof w); w.advance_at = 2; w.ib = 1; w.new_ib_get = (k + 5) % 32;
    pb_push(&p, 0x11); pb_push(&p, 0x22);
    CHECK(pb_kick(&p) == 0);
    CHECK(w.calls == 2 && p.ib_put == (k + 1) % 32 && ctrl[NV50_CHAN_IB_PUT / 4] == p.ib_put);
    CHECK(p.ib_kicked == p.ib_put);
    /* still full and the wait gives up: pb_kick fails, the segment stays open */
    ctrl[0x88 / 4] = (p.ib_put + 1) % 32;
    p.ib_get_seen = ctrl[0x88 / 4];
    memset(&w, 0, sizeof w); w.give_up_at = 3;
    pb_push(&p, 0x33);
    CHECK(pb_kick(&p) != 0 && w.calls == 3 && p.cur - p.seg_start == 1);

    /* submit hook: gets the range of entries not handed over yet */
    ctrl[0x88 / 4] = p.ib_put;                           /* GPU caught up: all slots free */
    p.submit = submit_cb; memset(&sub, 0, sizeof sub);
    k = p.ib_put;
    CHECK(pb_kick(&p) == 0);
    pb_push(&p, 0x44);
    CHECK(pb_kick(&p) == 0);
    CHECK(sub.calls == 2 && sub.first == (k + 1) % 32 && sub.count == 1);

    /* wrapped lap, GPU idle at the old wrap point 1020, 1010 words of this
     * lap not handed over: pb_space must hand them over before it waits,
     * else the GPU never moves (the wait callback models the GPU fetching
     * whatever was handed over) */
    p.submit = submit_cb; memset(&sub, 0, sizeof sub);
    ctrl[0x88 / 4] = p.ib_put;
    p.cur = p.seg_start = 0; p.hw_get = 1020; set_mget(p.gpu + 1020 * 4, 1);
    for (k = 0; k < 1010; k++) pb_push(&p, k);
    memset(&w, 0, sizeof w); w.advance_at = 1; w.mget = 1; w.new_mget = p.gpu + 1010 * 4;
    r = pb_space(&p, 20);
    CHECK(sub.calls == 1 && sub.count == 1);           /* handed over before the first wait */
    CHECK(w.calls == 1 && p.cur == 0 && r == 1009);     /* then wrapped behind the GPU */
    ctrl[0x88 / 4] = p.ib_put;

    /* before the first submission DMA_MGET is not read */
    {
        struct pb q;
        static u32 ring2[64], ib2[8], ctrl2[1024];
        pb_init_ptrs(&q, ring2, 0x10000ull, sizeof ring2, ib2, 0x20000ull, 8, (volatile u8 *)ctrl2, fence, 0x4000000ull, 4);
        ctrl2[0x58 / 4] = 0x10000u + 30 * 4; ctrl2[0x5c / 4] = 0x80000000u;   /* stale, valid-looking */
        CHECK(q.submitted == 0 && pb_space(&q, 8) == 64 && q.hw_get == 0);
        pb_push(&q, 1);
        CHECK(pb_kick(&q) == 0 && q.submitted == 1);
        /* while the room known from the last read suffices, DMA_MGET is not
         * read at all (pb_space's fast path) */
        CHECK(pb_space(&q, 8) == 63 && q.hw_get == 0);
        /* needing more than the last read promises reads it: at cur 40 the
         * tail has 24 words, MGET says 30 (behind cur: this lap), so the
         * ring wraps to 0, where 30 - 0 - 1 = 29 < 30 words: wait, give up */
        q.cur = q.seg_start = 40;
        q.wait = wait_cb; memset(&w, 0, sizeof w); w.give_up_at = 1;
        CHECK(pb_space(&q, 30) == 0 && q.hw_get == 30);
    }

    /* pb_fence returns 0 when there is no room */
    p.cur = p.seg_start = 10; p.hw_get = 11; set_mget(p.gpu + 11 * 4, 1);
    memset(&w, 0, sizeof w); w.give_up_at = 1;
    k = p.fence_seq;
    CHECK(pb_fence(&p) == 0 && p.fence_seq == k);

    /* words of a writer that died before its kick: dropped, the closed
     * segments not handed over too; what was kicked stays */
    {
        u32 put0, ib0;
        p.wait = NULL; p.submit = NULL;
        p.cur = p.seg_start = 100; p.hw_get = 100; set_mget(p.gpu + 100 * 4, 1);
        ctrl[0x88 / 4] = p.ib_put;      /* the GPU has taken every IB entry */
        pb_push(&p, 1); pb_push(&p, 2);
        CHECK(pb_kick(&p) == 0);
        put0 = p.ib_put; ib0 = ctrl[NV50_CHAN_IB_PUT / 4];
        CHECK(p.cur == 102 && pb_drop_unkicked(&p) == 0 && p.cur == 102 && p.ib_put == put0);
        pb_push(&p, 3); pb_push(&p, 4); pb_push(&p, 5);
        CHECK(pb_drop_unkicked(&p) == 3 && p.cur == 102 && p.seg_start == 102 && p.ib_put == put0);
        pb_push(&p, 6); pb_push(&p, 7);
        p.ib[p.ib_put * 2] = 0; p.ib[p.ib_put * 2 + 1] = 0;
        /* a segment closed (an IB entry written) but not handed over, then more words */
        p.cur = 104; {
            u64 e = ((p.gpu + 102 * 4) & NV_IB_ENTRY_ADDRESS__MASK) | ((u64)2 << NV_IB_ENTRY_SIZE__SHIFT);
            p.ib[p.ib_put * 2] = (u32)e; p.ib[p.ib_put * 2 + 1] = (u32)(e >> 32);
            p.ib_put = (p.ib_put + 1) % p.ib_entries; p.seg_start = 104;
        }
        pb_push(&p, 8);
        CHECK(pb_drop_unkicked(&p) == 3 && p.cur == 102 && p.ib_put == put0 && p.ib_kicked == put0);
        CHECK(ctrl[NV50_CHAN_IB_PUT / 4] == ib0);   /* nothing handed over */
    }

    /* fence passed test is wrap safe */
    fence[0] = 0xfffffffeu; p.fence_seq = 0xfffffffdu;
    CHECK(pb_fence_passed(&p, 0xfffffffdu));
    CHECK(!pb_fence_passed(&p, 0x1));

    if (fails) return 1;
    printf("ok\n");
    return 0;
}
