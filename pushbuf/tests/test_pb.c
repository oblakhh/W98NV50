/* test_pb.c - method header encoding and IB entry layout, against a fake channel. */
#include "pb.h"
#include "nv50_classes.h"
#include "hw/nv50_regs.h"
#include <stdio.h>
#include <stdlib.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
    static u32 ring[1024], ib[64], ctrl[1024], fence[1024];
    struct pb p;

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

    /* wrap: force a segment that does not fit */
    p.cur = p.seg_start = 1020;
    pb_space(&p, 8);
    CHECK(p.cur == 0);

    /* fence passed test is wrap safe */
    fence[0] = 0xfffffffeu; p.fence_seq = 0xfffffffdu;
    CHECK(pb_fence_passed(&p, 0xfffffffdu));
    CHECK(!pb_fence_passed(&p, 0x1));

    if (fails) return 1;
    printf("ok\n");
    return 0;
}
