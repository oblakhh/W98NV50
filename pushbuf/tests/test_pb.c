/* test_pb.c - method header encoding and IB entry layout, against a fake channel. */
#include "pb.h"
#include "nv50_classes.h"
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

    pb_method1(&p, NV50_SUBCH_2D, NV01_OBJECT, NV50_HANDLE_2D);
    CHECK(ring[0] == PB_HDR_INCR(1, 0, 1) && ring[1] == NV50_HANDLE_2D);

    CHECK(pb_fence(&p) == 1);
    CHECK(ring[2] == PB_HDR_INCR(2, 0x1b00, 4));
    CHECK(ring[3] == 0x0 && ring[4] == 0x4000000u && ring[5] == 1);
    pb_kick(&p);
    /* one IB entry: address 0x2000000, 7 words (2 for the object bind, 5 for the fence) */
    CHECK(ib[0] == 0x02000000u && ib[1] == (7u << 10));
    CHECK(ctrl[NV50_CHAN_IB_PUT / 4] == 1);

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
