/* SPDX-License-Identifier: MIT */
/* test_simgpu_gr.c - PGRAPH: ctxprog upload, engine context checks,
 * notifiers, M2MF copies, 2D fills and blits (pixel results), the 3D
 * query fence, PGRAPH interrupts and traps. */
#include "sgt.h"

#define SURF    (DATA + 0x10000u)
#define SW      64u
#define SH      32u

static u32 px32(struct sgt *t, u32 x, u32 y) { return vrd(t, SURF + y * SW * 4 + x * 4); }
static u32 px16(struct sgt *t, u32 x, u32 y)
{
    u16 v;
    memcpy(&v, t->vram + SURF + y * SW * 2 + x * 2, 2);
    return v;
}

static void fill_surface(struct sgt *t, u32 v)
{
    u32 i;
    for (i = 0; i < SW * SH; i++)
        vwr(t, SURF + i * 4, v);
}

static void test_ctxprog(void)
{
    struct sgt t;
    const u32 *code;
    u32 n, i;
    sgt_open(&t, NULL);
    simgpu_wr32(t.g, NV_PGRAPH_CTXCTL_INDEX, 0);
    for (i = 0; i < 300; i++)
        simgpu_wr32(t.g, NV_PGRAPH_CTXCTL_DATA, 0x1000 + i);
    code = simgpu_ctxprog(t.g, &n);
    CHECK_EQ(n, 300);
    CHECK_EQ(code[0], 0x1000);
    CHECK_EQ(code[299], 0x1000 + 299);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_CTXCTL_DATA), 0);      /* write-only */
    simgpu_wr32(t.g, NV_PGRAPH_CTXCTL_INDEX, 510);
    simgpu_wr32(t.g, NV_PGRAPH_CTXCTL_DATA, 1);
    simgpu_wr32(t.g, NV_PGRAPH_CTXCTL_DATA, 2);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    simgpu_wr32(t.g, NV_PGRAPH_CTXCTL_DATA, 3);                 /* word 512 */
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_CTXPROG), 1);
    code = simgpu_ctxprog(t.g, &n);
    CHECK_EQ(n, 512);
    CHECK_EQ(code[511], 2);
    /* PGRAPH reset through PMC_ENABLE clears the code RAM */
    simgpu_wr32(t.g, NV_PMC_ENABLE, simgpu_rd32(t.g, NV_PMC_ENABLE) & ~NV_PMC_ENABLE_PGRAPH);
    simgpu_wr32(t.g, NV_PMC_ENABLE, simgpu_rd32(t.g, NV_PMC_ENABLE) | NV_PMC_ENABLE_PGRAPH);
    simgpu_ctxprog(t.g, &n);
    CHECK_EQ(n, 0);
    sgt_close(&t);
}

/* one channel that binds M2MF on 1, 2D on 2, 3D on 3 */
static void bind_all(struct sgt *t)
{
    sgt_begin(t);
    sgt_m(t, 1, 0, H_M2MF);
    sgt_m(t, 2, 0, H_2D);
    sgt_m(t, 3, 0, H_3D);
    sgt_kick(t);
}

static void test_context(void)
{
    struct sgt t;
    /* no ctxprog: the first PGRAPH method cannot switch context */
    sgt_open(&t, NULL);
    sgt_global_init(&t);
    simgpu_wr32(t.g, NV_PMC_ENABLE, simgpu_rd32(t.g, NV_PMC_ENABLE) & ~NV_PMC_ENABLE_PGRAPH);
    simgpu_wr32(t.g, NV_PMC_ENABLE, simgpu_rd32(t.g, NV_PMC_ENABLE) | NV_PMC_ENABLE_PGRAPH);
    simgpu_wr32(t.g, NV_PGRAPH_FIFO_CONTROL, 1);
    simgpu_wr32(t.g, NV_PGRAPH_DEBUG_3, NV_PGRAPH_DEBUG_3_HW_CONTEXT_SWITCH);
    sgt_channel(&t);
    bind_all(&t);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_CTXPROG), 1);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_METHOD, ~0u), 0);
    CHECK(simgpu_rd32(t.g, NV_PFIFO_CHAN_TABLE(CH)) & NV_PFIFO_CHAN_TABLE_PENDING);
    sgt_close(&t);

    /* no engine context at channel structure + 0x20 */
    sgt_open(&t, NULL);
    sgt_global_init(&t);
    sgt_channel(&t);
    memset(t.vram + INST + 0x20, 0, 0x18);
    bind_all(&t);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_GR_CONTEXT), 1);
    CHECK_EQ(simgpu_error_count(t.g), 1);
    sgt_close(&t);

    /* engine context starting in VBIOS-owned VRAM */
    sgt_open(&t, NULL);
    sgt_global_init(&t);
    sgt_channel(&t);
    sgt_dmaobj(&t, INST + 0x20, NV_G80_DMAOBJ_FLAGS_TARGET_VRAM | NV_G80_DMAOBJ_FLAGS_ACCESSRW_READ_WRITE,
               0x10000, 0x10000 + GRCTX_SZ - 1);
    bind_all(&t);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_GR_CONTEXT), 1);
    sgt_close(&t);

    /* nouveau's engine block entry ORs lower_32_bits(start) into word 3
     * (docs/hw/ctxprog.md): a warning, and the documented decode */
    sgt_open(&t, NULL);
    sgt_global_init(&t);
    sgt_channel(&t);
    vwr(&t, INST + 0x2c, GRCTX);
    bind_all(&t);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    CHECK(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_DOC_AMBIGUOUS) >= 1);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_METHOD, ~0u), 3);
    sgt_close(&t);

    /* automatic context switches off: CONTEXT_SWITCH interrupt, stall */
    sgt_full(&t);
    simgpu_wr32(t.g, NV_PGRAPH_DEBUG_3, 0);
    bind_all(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_INTR), NV_PGRAPH_INTR_CONTEXT_SWITCH);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_METHOD, ~0u), 0);
    simgpu_wr32(t.g, NV_PGRAPH_DEBUG_3, NV_PGRAPH_DEBUG_3_HW_CONTEXT_SWITCH);
    simgpu_wr32(t.g, NV_PGRAPH_INTR, NV_PGRAPH_INTR_CONTEXT_SWITCH);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_METHOD, ~0u), 3);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_CTXCTL_CUR), INST >> 12 | NV_PGRAPH_CTXCTL_CUR_VALID);
    /* kick: PGRAPH unloads that channel */
    simgpu_wr32(t.g, NV_PFIFO_CACHE1_KICK_CHANNEL, INST >> 12);
    CHECK_EQ(simgpu_rd32(t.g, NV_PFIFO_CACHE1_KICK_CHANNEL), INST >> 12);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_CTXCTL_CUR) & NV_PGRAPH_CTXCTL_CUR_VALID, 0);
    /* PGRAPH FIFO pull off: methods wait, no error */
    simgpu_wr32(t.g, NV_PGRAPH_FIFO_CONTROL, 0);
    sgt_begin(&t);
    sgt_m(&t, 1, 0x100, 0);
    sgt_kick(&t);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_METHOD, ~0u), 3);
    simgpu_wr32(t.g, NV_PGRAPH_FIFO_CONTROL, 1);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_METHOD, ~0u), 4);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    sgt_close(&t);
}

static void test_notify(void)
{
    struct sgt t;
    sgt_full(&t);
    simgpu_wr32(t.g, NV_PMC_INTR_EN_HOST, NV_PMC_INTR_EN_HOST_HARDWARE);
    bind_all(&t);
    vwr(&t, DATA + 0xc, 0xffffffffu);
    /* NOTIFY WRITE_AND_AWAKEN is carried out after the next method */
    sgt_begin(&t);
    sgt_m(&t, 2, NV50_2D_DMA_NOTIFY, H_SMALL);
    sgt_m(&t, 2, NV50_2D_GRAPH_NOTIFY, NV50_2D_GRAPH_NOTIFY_WRITE_AND_AWAKEN);
    sgt_kick(&t);
    CHECK_EQ(vrd(&t, DATA + 0xc), 0xffffffffu);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_INTR), 0);
    sgt_begin(&t);
    sgt_m(&t, 2, NV50_2D_GRAPH_NOP, 0);
    sgt_kick(&t);
    CHECK_EQ(vrd(&t, DATA + 0xc), 0);
    CHECK(vrd(&t, DATA) != 0);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_INTR), NV_PGRAPH_INTR_NOTIFY);
    CHECK(simgpu_irq_line(t.g));
    simgpu_wr32(t.g, NV_PGRAPH_INTR, NV_PGRAPH_INTR_NOTIFY);
    CHECK(!simgpu_irq_line(t.g));
    CHECK_EQ(simgpu_error_count(t.g), 0);
    /* DOUBLE_NOTIFY */
    sgt_begin(&t);
    sgt_m(&t, 2, NV50_2D_GRAPH_NOTIFY, 0);
    sgt_m(&t, 2, NV50_2D_GRAPH_NOTIFY, 0);
    sgt_kick(&t);
    CHECK(simgpu_rd32(t.g, NV_PGRAPH_INTR) & NV_PGRAPH_INTR_DOUBLE_NOTIFY);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_GR_NOTIFY), 1);
    simgpu_wr32(t.g, NV_PGRAPH_INTR, 0xffffffffu);
    /* NOTIFY without a notify object (3D never got DMA_NOTIFY) */
    sgt_begin(&t);
    sgt_m(&t, 3, NV50_3D_GRAPH_NOTIFY, 0);
    sgt_kick(&t);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_GR_NOTIFY), 2);
    /* NOTIFY then a subchannel switch, NOTIFY then DMA_NOTIFY (intro.rst:
     * errors; the pending notifier is not written) */
    simgpu_wr32(t.g, NV_PGRAPH_INTR, 0xffffffffu);
    vwr(&t, DATA + 0xc, 0xffffffffu);
    sgt_begin(&t);
    sgt_m(&t, 2, NV50_2D_GRAPH_NOTIFY, 0);
    sgt_m(&t, 1, NV50_M2MF_GRAPH_NOP, 0);
    sgt_m(&t, 2, NV50_2D_GRAPH_NOTIFY, 0);
    sgt_m(&t, 2, NV50_2D_DMA_NOTIFY, H_SMALL);
    sgt_m(&t, 2, NV50_2D_GRAPH_NOP, 0);
    sgt_kick(&t);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_GR_NOTIFY), 4);
    CHECK_EQ(vrd(&t, DATA + 0xc), 0xffffffffu);
    /* a graph object where a DMA object belongs */
    sgt_begin(&t);
    sgt_m(&t, 3, NV50_3D_DMA_QUERY, H_2D);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_DATA_ERROR), NV_G80_PGRAPH_DATA_ERROR_INVALID_OBJECT);
    CHECK(simgpu_rd32(t.g, NV_PGRAPH_INTR) & NV_PGRAPH_INTR_DATA_ERROR);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_GR_DATA), 1);
    sgt_close(&t);
}

static void m2mf_setup(struct sgt *t, u32 in, u32 out, u32 pin, u32 pout, u32 len, u32 count)
{
    sgt_m(t, 1, NV50_M2MF_LAYOUT_IN, NV50_M2MF_LAYOUT_IN_PITCH);
    sgt_m(t, 1, NV50_M2MF_LAYOUT_OUT, NV50_M2MF_LAYOUT_OUT_PITCH);
    sgt_w(t, hdr_inc(1, NV50_M2MF_OFFSET_IN_HIGH, 2)); sgt_w(t, 0); sgt_w(t, 0);
    sgt_w(t, hdr_inc(1, NV50_M2MF_OFFSET_IN, 6));
    sgt_w(t, in); sgt_w(t, out); sgt_w(t, pin); sgt_w(t, pout); sgt_w(t, len); sgt_w(t, count);
}

static void test_m2mf(void)
{
    struct sgt t;
    u32 i, l;
    sgt_full(&t);
    bind_all(&t);
    for (i = 0; i < 0x400; i += 4)
        vwr(&t, DATA + 0x1000 + i, 0x10000000u + i);
    memset(t.vram + DATA + 0x8000, 0xee, 0x400);
    vwr(&t, DATA + 0x1c, 0xffffffffu);
    sgt_begin(&t);
    sgt_m(&t, 1, NV50_M2MF_DMA_NOTIFY, H_SMALL);
    sgt_w(&t, hdr_inc(1, NV50_M2MF_DMA_BUFFER_IN, 2)); sgt_w(&t, H_VM); sgt_w(&t, H_VM);
    m2mf_setup(&t, DATA + 0x1000, DATA + 0x8000, 0x100, 0x80, 0x40, 4);
    sgt_w(&t, hdr_inc(1, NV50_M2MF_FORMAT, 2));
    sgt_w(&t, NV50_M2MF_FORMAT_INPUT_INC_1 | NV50_M2MF_FORMAT_OUTPUT_INC_1);
    sgt_w(&t, 0);                                   /* BUF_NOTIFY: go */
    sgt_kick(&t);
    for (l = 0; l < 4; l++) {
        CHECK_EQ(vrd(&t, DATA + 0x8000 + l * 0x80), 0x10000000u + l * 0x100);
        CHECK_EQ(vrd(&t, DATA + 0x8000 + l * 0x80 + 0x3c), 0x10000000u + l * 0x100 + 0x3c);
        CHECK_EQ(vrd(&t, DATA + 0x8000 + l * 0x80 + 0x40), 0xeeeeeeeeu);
    }
    CHECK_EQ(vrd(&t, DATA + 0x1c), 0);              /* M2MF notifier at 0x10 */
    CHECK(vrd(&t, DATA + 0x10) != 0);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_INTR), 0);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    CHECK_EQ(simgpu_warn_count(t.g), 0);

    /* one long line across pages, BUF_NOTIFY 1 asks for the interrupt */
    for (i = 0; i < 0x3000; i += 4)
        vwr(&t, DATA + 0x20000 + i, i * 3);
    sgt_begin(&t);
    m2mf_setup(&t, DATA + 0x20010, DATA + 0x30ff0, 0, 0, 0x2ff0, 1);
    sgt_m(&t, 1, NV50_M2MF_BUF_NOTIFY, 1);
    sgt_kick(&t);
    CHECK(memcmp(t.vram + DATA + 0x20010, t.vram + DATA + 0x30ff0, 0x2ff0) == 0);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_INTR), NV_PGRAPH_INTR_BUFFER_NOTIFY);
    simgpu_wr32(t.g, NV_PGRAPH_INTR, NV_PGRAPH_INTR_BUFFER_NOTIFY);
    CHECK_EQ(simgpu_error_count(t.g), 0);

    /* errors: line longer than the pitch; a faulting destination */
    sgt_begin(&t);
    m2mf_setup(&t, DATA, DATA + 0x100, 0x10, 0x10, 0x20, 2);
    sgt_m(&t, 1, NV50_M2MF_BUF_NOTIFY, 0);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_DATA_ERROR), NV_G80_PGRAPH_DATA_ERROR_M2MF_LINE_LENGTH_EXCEEDS_PITCH_IN);
    simgpu_wr32(t.g, NV_PGRAPH_INTR, NV_PGRAPH_INTR_DATA_ERROR);
    sgt_begin(&t);
    m2mf_setup(&t, DATA, 0x1000, 0, 0, 0x20, 1);
    sgt_m(&t, 1, NV50_M2MF_BUF_NOTIFY, 0);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_TRAP), NV_PGRAPH_TRAP_M2MF);
    CHECK(simgpu_rd32(t.g, NV_PGRAPH_INTR) & NV_PGRAPH_INTR_TRAP);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_GR_TRAP), 1);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_FAULT, NV_G80_VM_FAULT_PAGE_NOT_PRESENT), 1);
    sgt_close(&t);
}

static void surf_dst(struct sgt *t, u32 fmt, u32 bpp)
{
    sgt_m(t, 2, NV50_2D_DMA_DST, H_VM);
    sgt_m(t, 2, NV50_2D_DST_FORMAT, fmt);
    sgt_m(t, 2, NV50_2D_DST_LINEAR, 1);
    sgt_w(t, hdr_inc(2, NV50_2D_DST_PITCH, 5));
    sgt_w(t, SW * bpp); sgt_w(t, SW); sgt_w(t, SH); sgt_w(t, 0); sgt_w(t, SURF);
}

static void rect(struct sgt *t, s32 x0, s32 y0, s32 x1, s32 y1)
{
    sgt_w(t, hdr_inc(2, NV50_2D_DRAW_POINT32_X(0), 4));
    sgt_w(t, (u32)x0); sgt_w(t, (u32)y0); sgt_w(t, (u32)x1); sgt_w(t, (u32)y1);
}

static void test_2d(void)
{
    struct sgt t;
    u32 x, y, bad;
    sgt_full(&t);
    bind_all(&t);
    fill_surface(&t, 0xdeadbeefu);
    sgt_begin(&t);
    surf_dst(&t, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4);
    sgt_m(&t, 2, NV50_2D_OPERATION, NV50_2D_OPERATION_SRCCOPY);
    sgt_m(&t, 2, NV50_2D_CLIP_ENABLE, 0);
    sgt_m(&t, 2, NV50_2D_DRAW_SHAPE, NV50_2D_DRAW_SHAPE_RECTANGLES);
    sgt_m(&t, 2, NV50_2D_DRAW_COLOR_FORMAT, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
    sgt_m(&t, 2, NV50_2D_DRAW_COLOR, 0x11223344u);
    rect(&t, 4, 2, 10, 5);
    sgt_kick(&t);
    bad = 0;
    for (y = 0; y < SH; y++)
        for (x = 0; x < SW; x++) {
            int in = x >= 4 && x < 10 && y >= 2 && y < 5;
            if (px32(&t, x, y) != (in ? 0x11223344u : 0xdeadbeefu)) bad++;
        }
    CHECK_EQ(bad, 0);

    /* clipped by the clip rectangle and by the surface */
    sgt_begin(&t);
    sgt_w(&t, hdr_inc(2, NV50_2D_CLIP_X, 5));
    sgt_w(&t, 30); sgt_w(&t, 0); sgt_w(&t, 100); sgt_w(&t, 3); sgt_w(&t, 1);
    sgt_m(&t, 2, NV50_2D_DRAW_COLOR, 0x55555555u);
    rect(&t, -5, -5, 1000, 1000);
    sgt_m(&t, 2, NV50_2D_CLIP_ENABLE, 0);
    sgt_kick(&t);
    CHECK_EQ(px32(&t, 29, 0), 0xdeadbeefu);
    CHECK_EQ(px32(&t, 30, 0), 0x55555555u);
    CHECK_EQ(px32(&t, 63, 2), 0x55555555u);
    CHECK_EQ(px32(&t, 63, 3), 0xdeadbeefu);
    CHECK_EQ(px32(&t, 4, 2), 0x11223344u);
    CHECK_EQ(vrd(&t, SURF + SW * SH * 4), 0);       /* nothing past the surface */

    /* ROP 0x66 = D xor S (no pattern term) */
    sgt_begin(&t);
    sgt_m(&t, 2, NV50_2D_OPERATION, NV50_2D_OPERATION_ROP);
    sgt_m(&t, 2, NV50_2D_ROP, 0x66);
    sgt_m(&t, 2, NV50_2D_DRAW_COLOR, 0xffff0000u);
    rect(&t, 4, 2, 5, 3);
    sgt_m(&t, 2, NV50_2D_OPERATION, NV50_2D_OPERATION_SRCCOPY);
    sgt_kick(&t);
    CHECK_EQ(px32(&t, 4, 2), 0x11223344u ^ 0xffff0000u);
    CHECK_EQ(px32(&t, 5, 2), 0x11223344u);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    CHECK_EQ(simgpu_warn_count(t.g), 0);

    /* vertices are a stream: any POINT32 pair, here entries 2 and 3; a
     * rectangle with a reversed second vertex draws nothing (warning) */
    sgt_begin(&t);
    sgt_m(&t, 2, NV50_2D_DRAW_COLOR, 0x66666666u);
    sgt_w(&t, hdr_inc(2, NV50_2D_DRAW_POINT32_X(2), 4));
    sgt_w(&t, 40); sgt_w(&t, 20); sgt_w(&t, 42); sgt_w(&t, 21);
    sgt_m(&t, 2, NV50_2D_DRAW_POINT32_X(5), 50);         /* one vertex now ... */
    sgt_m(&t, 2, NV50_2D_DRAW_POINT32_Y(5), 25);
    sgt_m(&t, 2, NV50_2D_DRAW_POINT32_X(9), 52);         /* ... the other later */
    sgt_m(&t, 2, NV50_2D_DRAW_POINT32_Y(9), 26);
    sgt_w(&t, hdr_inc(2, NV50_2D_DRAW_POINT32_X(0), 4));
    sgt_w(&t, 10); sgt_w(&t, 10); sgt_w(&t, 5); sgt_w(&t, 5);
    sgt_kick(&t);
    CHECK_EQ(px32(&t, 40, 20), 0x66666666u);
    CHECK_EQ(px32(&t, 41, 20), 0x66666666u);
    CHECK_EQ(px32(&t, 42, 20), 0xdeadbeefu);
    CHECK_EQ(px32(&t, 40, 21), 0xdeadbeefu);
    CHECK_EQ(px32(&t, 51, 25), 0x66666666u);
    CHECK_EQ(px32(&t, 52, 25), 0xdeadbeefu);
    CHECK_EQ(px32(&t, 7, 7), 0xdeadbeefu);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_DOC_AMBIGUOUS), 1);
    CHECK_EQ(simgpu_error_count(t.g), 0);

    /* blit, 1:1, CORNER origin: the first rectangle to (20,10) */
    sgt_begin(&t);
    sgt_m(&t, 2, NV50_2D_DMA_SRC, H_VM);
    sgt_m(&t, 2, NV50_2D_SRC_FORMAT, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
    sgt_m(&t, 2, NV50_2D_SRC_LINEAR, 1);
    sgt_w(&t, hdr_inc(2, NV50_2D_SRC_PITCH, 5));
    sgt_w(&t, SW * 4); sgt_w(&t, SW); sgt_w(&t, SH); sgt_w(&t, 0); sgt_w(&t, SURF);
    sgt_m(&t, 2, NV50_2D_BLIT_CONTROL, NV50_2D_BLIT_CONTROL_ORIGIN_CORNER);
    sgt_w(&t, hdr_inc(2, NV50_2D_BLIT_DST_X, 4)); sgt_w(&t, 20); sgt_w(&t, 10); sgt_w(&t, 8); sgt_w(&t, 4);
    sgt_w(&t, hdr_inc(2, NV50_2D_BLIT_DU_DX_FRACT, 4)); sgt_w(&t, 0); sgt_w(&t, 1); sgt_w(&t, 0); sgt_w(&t, 1);
    sgt_w(&t, hdr_inc(2, NV50_2D_BLIT_SRC_X_FRACT, 4)); sgt_w(&t, 0); sgt_w(&t, 3); sgt_w(&t, 0); sgt_w(&t, 1);
    sgt_kick(&t);
    bad = 0;
    for (y = 0; y < 4; y++)
        for (x = 0; x < 8; x++)
            if (px32(&t, 20 + x, 10 + y) != px32(&t, 3 + x, 1 + y)) bad++;
    CHECK_EQ(bad, 0);
    CHECK_EQ(px32(&t, 21, 11), 0x11223344u ^ 0xffff0000u);     /* source (4,2) */
    CHECK_EQ(px32(&t, 28, 11), 0xdeadbeefu);
    /* overlapping blit: shift row 2 right by one, as if copied at once */
    {
        u32 before[SW];
        for (x = 0; x < SW; x++) before[x] = px32(&t, x, 2);
        sgt_begin(&t);
        sgt_w(&t, hdr_inc(2, NV50_2D_BLIT_DST_X, 4)); sgt_w(&t, 1); sgt_w(&t, 2); sgt_w(&t, SW - 1); sgt_w(&t, 1);
        sgt_w(&t, hdr_inc(2, NV50_2D_BLIT_SRC_X_FRACT, 4)); sgt_w(&t, 0); sgt_w(&t, 0); sgt_w(&t, 0); sgt_w(&t, 2);
        sgt_kick(&t);
        bad = 0;
        for (x = 1; x < SW; x++)
            if (px32(&t, x, 2) != before[x - 1]) bad++;
        CHECK_EQ(bad, 0);
    }
    CHECK_EQ(simgpu_error_count(t.g), 0);

    /* R5G6B5 */
    fill_surface(&t, 0);
    sgt_begin(&t);
    surf_dst(&t, NV_G80_SURFACE_FORMAT_B5G6R5_UNORM, 2);
    sgt_m(&t, 2, NV50_2D_DRAW_COLOR_FORMAT, NV_G80_SURFACE_FORMAT_B5G6R5_UNORM);
    sgt_m(&t, 2, NV50_2D_DRAW_COLOR, 0xf81fu);
    rect(&t, 1, 1, 3, 2);
    sgt_kick(&t);
    CHECK_EQ(px16(&t, 0, 1), 0);
    CHECK_EQ(px16(&t, 1, 1), 0xf81f);
    CHECK_EQ(px16(&t, 2, 1), 0xf81f);
    CHECK_EQ(px16(&t, 3, 1), 0);
    CHECK_EQ(px16(&t, 1, 0), 0);
    CHECK_EQ(simgpu_error_count(t.g), 0);

    /* not modelled: warning, no pixels */
    sgt_begin(&t);
    sgt_m(&t, 2, NV50_2D_DST_LINEAR, 0);
    rect(&t, 0, 0, 2, 2);
    sgt_kick(&t);
    CHECK_EQ(px16(&t, 0, 0), 0);
    CHECK(sgt_count(&t, SIMGPU_EV_WARN, SIMGPU_ERR_UNMODELLED) >= 1);

    /* a fill into unmapped memory: TRAP PROP */
    sgt_begin(&t);
    sgt_m(&t, 2, NV50_2D_DST_LINEAR, 1);
    sgt_w(&t, hdr_inc(2, NV50_2D_DST_ADDRESS_HIGH, 2)); sgt_w(&t, 0); sgt_w(&t, 0x1000);
    rect(&t, 0, 0, 2, 2);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_TRAP), NV_PGRAPH_TRAP_PROP);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_GR_TRAP), 1);
    sgt_close(&t);
}

static void test_query(void)
{
    struct sgt t;
    u32 t0;
    sgt_full(&t);
    bind_all(&t);
    vwr(&t, DATA + 0x204, 0xabababab);
    t0 = (u32)simgpu_time_ns(t.g);
    sgt_begin(&t);
    sgt_m(&t, 3, NV50_3D_DMA_QUERY, H_VM);
    sgt_w(&t, hdr_inc(3, NV50_3D_QUERY_ADDRESS_HIGH, 4));
    sgt_w(&t, 0); sgt_w(&t, DATA + 0x200); sgt_w(&t, 0x1234);
    /* Mesa's fence word: MODE_WRITE_UNK0 | UNK4 | UNIT_CROP | QUERY/ZERO | SHORT */
    sgt_w(&t, NV50_3D_QUERY_GET_MODE_WRITE_UNK0 | NV50_3D_QUERY_GET_UNK4 | NV50_3D_QUERY_GET_UNIT_CROP |
              NV50_3D_QUERY_GET_TYPE_QUERY | NV50_3D_QUERY_GET_QUERY_SELECT_ZERO | NV50_3D_QUERY_GET_SHORT);
    /* a full report with an interrupt */
    sgt_w(&t, hdr_inc(3, NV50_3D_QUERY_ADDRESS_HIGH, 4));
    sgt_w(&t, 0); sgt_w(&t, DATA + 0x210); sgt_w(&t, 0x5678);
    sgt_w(&t, NV50_3D_QUERY_GET_UNIT_CROP | NV50_3D_QUERY_GET_INTR);
    sgt_kick(&t);
    CHECK_EQ(vrd(&t, DATA + 0x200), 0x1234);
    CHECK_EQ(vrd(&t, DATA + 0x204), 0xabababab);    /* SHORT: only the first word */
    CHECK_EQ(vrd(&t, DATA + 0x210 + NV_G80_QUERY_COUNTER), 0x5678);
    CHECK_EQ(vrd(&t, DATA + 0x210 + NV_G80_QUERY_RES), 0);
    CHECK(vrd(&t, DATA + 0x210 + NV_G80_QUERY_TIME) > t0);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_INTR), NV_PGRAPH_INTR_QUERY);
    simgpu_wr32(t.g, NV_PGRAPH_INTR, NV_PGRAPH_INTR_QUERY);
    CHECK_EQ(simgpu_error_count(t.g), 0);
    CHECK_EQ(simgpu_warn_count(t.g), 0);
    /* misaligned full report */
    sgt_begin(&t);
    sgt_m(&t, 3, NV50_3D_QUERY_ADDRESS_LOW, DATA + 0x224);
    sgt_m(&t, 3, NV50_3D_QUERY_GET, NV50_3D_QUERY_GET_UNIT_CROP);
    sgt_kick(&t);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_DATA_ERROR), NV_G80_PGRAPH_DATA_ERROR_INVALID_ADDRESS_ALIGNMENT);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_GR_DATA), 1);
    /* PGRAPH waits for the ack; then the query to an unmapped page traps */
    sgt_begin(&t);
    sgt_m(&t, 3, NV50_3D_QUERY_ADDRESS_LOW, 0x1000);
    sgt_m(&t, 3, NV50_3D_QUERY_GET, NV50_3D_QUERY_GET_SHORT);
    sgt_kick(&t);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_GR_TRAP), 0);
    simgpu_wr32(t.g, NV_PGRAPH_INTR, NV_PGRAPH_INTR_DATA_ERROR);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_GR_TRAP), 1);
    CHECK_EQ(simgpu_rd32(t.g, NV_PGRAPH_TRAP), NV_PGRAPH_TRAP_DISPATCH);
    sgt_close(&t);
}

/* rule 6 through an engine: a DMA object straight onto VRAM 0 */
static void test_vbios_engine(void)
{
    struct sgt t;
    sgt_full(&t);
    bind_all(&t);
    sgt_dmaobj(&t, INST + 0x10080, 0x3d | NV_G80_DMAOBJ_FLAGS_TARGET_VRAM | NV_G80_DMAOBJ_FLAGS_ACCESSRW_READ_WRITE,
               0, 0xffffff);
    sgt_ramht(&t, 0xd00000aa, 0, 0x10080);
    sgt_begin(&t);
    sgt_m(&t, 3, NV50_3D_DMA_QUERY, 0xd00000aa);
    sgt_w(&t, hdr_inc(3, NV50_3D_QUERY_ADDRESS_HIGH, 4));
    sgt_w(&t, 0); sgt_w(&t, 0x1000); sgt_w(&t, 1); sgt_w(&t, NV50_3D_QUERY_GET_SHORT);
    sgt_kick(&t);
    CHECK_EQ(vrd(&t, 0x1000), 1);
    CHECK_EQ(sgt_count(&t, SIMGPU_EV_ERROR, SIMGPU_ERR_VBIOS_VRAM), 1);
    CHECK_EQ(simgpu_error_count(t.g), 1);
    sgt_close(&t);
}

int main(void)
{
    test_ctxprog();
    test_context();
    test_notify();
    test_m2mf();
    test_2d();
    test_query();
    test_vbios_engine();
    if (sgt_fails) {
        fprintf(stderr, "%d check(s) failed\n", sgt_fails);
        return 1;
    }
    printf("ok\n");
    return 0;
}
