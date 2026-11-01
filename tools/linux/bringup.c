/*
 * bringup.c - channel, fill and copy checks shared by nv50tool (real card
 * over VFIO) and the simgpu integration tests.
 *
 * Pushbuffer contents follow Mesa (src/gallium/drivers/nouveau/nv50):
 *   channel state      nv50_screen.c nv50_screen_init_hwctx (subset: object
 *                      binds, DMA_NOTIFY = the notifier ctxdma, DMA slots,
 *                      2D operation/clip/keying/cond, 3D cond mode, DMA slots,
 *                      REG_MODE)
 *   fence              nv50_screen.c nv50_screen_fence_emit (pushbuf/pb.c)
 *   copy               nv50_transfer.c nv50_m2mf_copy_linear
 *   2D surface         nv50_surface.c nv50_2d_texture_set (linear case)
 * The 2D solid rectangle (DRAW_SHAPE RECTANGLES, DRAW_COLOR_FORMAT,
 * DRAW_COLOR, then two DRAW_POINT32 corners; the second point draws, the
 * corner (x1, y1) exclusive) is NOT in any reference under ref/: Mesa does
 * not use it, envytools documents only the method offsets (rnndb
 * graph/g80_2d.xml) and not the drawing rule. It follows
 * xf86-video-nouveau's nv50_exa.c NV50EXASolid from memory; unverified,
 * the fill test is the check.
 */
#include "bringup.h"
#include "nv50_classes.h"
#include "hw/nv50_defs.h"
#include "hw/nv50_regs.h"
#include "os/os.h"
#include <stdio.h>
#include <string.h>

int bringup_init(struct nv50_core *c)
{
    struct nv50_info inf;
    int r = nv50_core_init(c);
    if (r != NV50_OK) {
        printf("init: FAILED (%d)\n", r);
        return 1;
    }
    nv50_core_get_info(c, &inf);
    printf("init: chipset NV%x, VRAM %llu MiB, instmem %llu KiB at %llx, BAR1 identity %llu KiB\n",
           inf.chipset, (unsigned long long)(inf.vram_size >> 20), (unsigned long long)(c->im_size >> 10),
           (unsigned long long)c->im_base, (unsigned long long)(c->bar1_ident >> 10));
    printf("init: 0x1540 = %08x, ctxprog uploaded, context %x bytes, PMC_ENABLE %08x\n",
           c->units, c->grctx_size, nv_rd32(c, 0x000200));
    return 0;
}

/* pb callbacks. Space waits time out like fence waits (rule 7: log the
 * PFIFO/PGRAPH state before anything else happens), and give up at once on
 * a channel the interrupt handler marked errored. */
static int bringup_pb_wait(struct pb *p, u32 polls, void *ctx)
{
    struct bringup_chan *bc = (struct bringup_chan *)ctx;
    struct nv50_core *c = bc->core;
    u64 now = os_time_us();
    if (polls == 0) {
        bc->wait_start_us = now;
        bc->waits++;
    }
    if (p->user == (volatile u8 *)bc->user_shadow) {
        /* no CPU mapping of BAR0 (simgpu): refresh the three GET pointers pb reads */
        u32 base = c->chans[p->chan].user;
        bc->user_shadow[0x58 / 4] = nv_rd32(c, base + 0x58);
        bc->user_shadow[0x5c / 4] = nv_rd32(c, base + 0x5c);
        bc->user_shadow[0x88 / 4] = nv_rd32(c, base + 0x88);
    }
    /* as nv50_fence_wait: without an interrupt line, nothing else acks the
     * traps that would mark the channel errored */
    if (!c->have_irq) nv50_intr(c);
    if (c->chans[p->chan].errored) {
        os_err("pb: chan %u waiting for ring space: channel errored", p->chan);
        nv50_dump_hang_state(c, p->chan);
        return 1;
    }
    if (now - bc->wait_start_us >= (u64)bc->wait_timeout_ms * 1000ull) {
        os_err("pb: chan %u: no ring/IB space after %u ms (cur %u, GPU at %u, IB put %u)",
               p->chan, bc->wait_timeout_ms, p->cur, p->hw_get, p->ib_put);
        nv50_dump_hang_state(c, p->chan);
        return 1;
    }
    os_sleep_us(polls < 100 ? 1 : 50);
    return 0;
}

static int bringup_pb_submit(struct pb *p, u32 first, u32 count, void *ctx)
{
    struct bringup_chan *bc = (struct bringup_chan *)ctx;
    u32 cur;
    int r = nv50_chan_submit(bc->core, p->chan, first, count, &cur);
    if (r != NV50_OK) printf("submit: FAILED (%d), entries %u+%u\n", r, first, count);
    return r != NV50_OK;
}

int bringup_chan_open(struct nv50_core *c, struct bringup_chan *bc)
{
    return bringup_chan_open_ex(c, bc, 0, 0);
}

int bringup_chan_open_ex(struct nv50_core *c, struct bringup_chan *bc, u32 pb_size, u32 ib_entries)
{
    struct nv50_chan_create_in in;
    struct nv50_chan *ch;
    struct pb *p = &bc->pb;
    u32 i;
    int r;

    memset(bc, 0, sizeof *bc);
    memset(&in, 0, sizeof in);
    in.client_type = NV50_CLIENT_TOOL;
    in.pb_size = pb_size;
    in.ib_entries = ib_entries;
    if ((r = nv50_chan_create(c, &in, 0, &bc->out)) != NV50_OK) {
        printf("chan: create FAILED (%d)\n", r);
        return 1;
    }
    ch = &c->chans[bc->out.chan];
    pb_init_ptrs(p, (volatile u32 *)ch->pb->cpu, bc->out.pb_gpu, bc->out.pb_size,
                 (volatile u32 *)ch->ib->cpu, bc->out.ib_gpu, bc->out.ib_entries,
                 (volatile u8 *)bc->ctrl_dummy, (volatile u32 *)ch->fence->cpu, bc->out.fence_gpu,
                 bc->out.chan);
    /* GET pointers from the real control page; entries through the core */
    p->user = c->bar0.cpu ? (volatile u8 *)c->bar0.cpu + ch->user : (volatile u8 *)bc->user_shadow;
    p->wait = bringup_pb_wait;
    p->submit = bringup_pb_submit;
    p->cb_ctx = bc;
    bc->core = c;
    bc->wait_timeout_ms = 2000;

    /* nv50_screen_init_hwctx */
    if (!pb_space(p, 64)) {
        bringup_chan_close(c, bc);
        return 1;
    }
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_SUBCHAN_OBJECT, NV50_HANDLE_M2MF);
    pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_DMA_NOTIFY, 3);
    pb_push(p, NV50_HANDLE_NOTIFY);
    pb_push(p, NV50_HANDLE_DMA_VRAM);
    pb_push(p, NV50_HANDLE_DMA_VRAM);

    pb_method1(p, NV50_SUBCH_2D, NV50_2D_SUBCHAN_OBJECT, NV50_HANDLE_2D);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_DMA_NOTIFY, 4);
    pb_push(p, NV50_HANDLE_NOTIFY);
    pb_push(p, NV50_HANDLE_DMA_VRAM);
    pb_push(p, NV50_HANDLE_DMA_VRAM);
    pb_push(p, NV50_HANDLE_DMA_VRAM);
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_OPERATION, NV50_2D_OPERATION_SRCCOPY);
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_CLIP_ENABLE, 0);
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_COLOR_KEY_ENABLE, 0);
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_SET_PIXELS_FROM_MEMORY_SAFE_OVERLAP, 1);
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_COND_MODE, NV50_2D_COND_MODE_ALWAYS);

    pb_method1(p, NV50_SUBCH_3D, NV50_3D_SUBCHAN_OBJECT, NV50_HANDLE_3D);
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_COND_MODE, NV50_3D_COND_MODE_ALWAYS);
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_DMA_NOTIFY, NV50_HANDLE_NOTIFY);
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_DMA_ZETA, 11);   /* ZETA .. CLIPID, includes DMA_QUERY */
    for (i = 0; i < 11; i++)
        pb_push(p, NV50_HANDLE_DMA_VRAM);
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_DMA_COLOR(0), NV50_3D_DMA_COLOR__LEN);
    for (i = 0; i < NV50_3D_DMA_COLOR__LEN; i++)
        pb_push(p, NV50_HANDLE_DMA_VRAM);
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_REG_MODE, NV50_3D_REG_MODE_STRIPED);
    return 0;
}

int bringup_kick_wait(struct nv50_core *c, struct bringup_chan *bc, u32 timeout_ms)
{
    struct pb *p = &bc->pb;
    u32 seq;
    int r;

    if ((seq = pb_fence(p)) == 0 || pb_kick(p)) {
        printf("kick: FAILED (no ring space or submit refused)\n");
        return 1;
    }
    r = nv50_fence_wait(c, bc->out.chan, seq, timeout_ms);
    if (r != NV50_OK) {
        printf("fence: seq %u not reached (%d), fence page %u\n", seq, r, nv50_fence_current(c, bc->out.chan));
        return 1;
    }
    return 0;
}

void bringup_chan_close(struct nv50_core *c, struct bringup_chan *bc)
{
    if (bc->out.chan) nv50_chan_destroy(c, bc->out.chan);
    bc->out.chan = 0;
}

int bringup_chan_test(struct nv50_core *c)
{
    struct bringup_chan bc;
    u32 i;
    int bad = 0;

    if (bringup_chan_open(c, &bc)) return 1;
    printf("chan-test: channel %u, IB %u entries at %llx, pushbuffer %u KiB at %llx, fence page at %llx\n",
           bc.out.chan, bc.out.ib_entries, (unsigned long long)bc.out.ib_gpu, bc.out.pb_size >> 10,
           (unsigned long long)bc.out.pb_gpu, (unsigned long long)bc.out.fence_gpu);
    printf("chan-test: M2MF %04x, 2D %04x, 3D %04x bound on subchannels %u/%u/%u\n",
           NV50_CLASS_M2MF, NV50_CLASS_2D, NV84_CLASS_3D, NV50_SUBCH_M2MF, NV50_SUBCH_2D, NV50_SUBCH_3D);
    /* round trips: the first carries the channel state */
    for (i = 0; i < 3 && !bad; i++) {
        if (bringup_kick_wait(c, &bc, 2000)) bad = 1;
        else printf("chan-test: fence %u reached (fence page reads %u)\n", bc.pb.fence_seq,
                    nv50_fence_current(c, bc.out.chan));
    }
    bringup_chan_close(c, &bc);
    printf("chan-test: %s\n", bad ? "FAILED" : "ok");
    return bad;
}

int bringup_fill_test(struct nv50_core *c)
{
    const u32 w = 256, h = 64, pitch = w * 4, color = 0xff3366cc;
    const u32 x0 = 16, y0 = 8, x1 = 200, y1 = 40;
    struct bringup_chan bc;
    struct nv50_bo *bo;
    volatile u32 *px;
    u32 x, y, bad = 0;

    if (bringup_chan_open(c, &bc)) return 1;
    bo = nv50_bo_new_kernel(c, (u64)pitch * h, 0);
    if (!bo || !bo->cpu) { printf("fill-test: BO alloc FAILED\n"); bringup_chan_close(c, &bc); return 1; }
    px = (volatile u32 *)bo->cpu;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            px[y * w + x] = 0x01010101u * (x & 0xff);   /* known background */

    pb_space(&bc.pb, 32);
    /* nv50_2d_texture_set, linear */
    pb_begin(&bc.pb, NV50_SUBCH_2D, NV50_2D_DST_FORMAT, 2);
    pb_push(&bc.pb, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
    pb_push(&bc.pb, 1);   /* DST_LINEAR */
    pb_begin(&bc.pb, NV50_SUBCH_2D, NV50_2D_DST_PITCH, 5);
    pb_push(&bc.pb, pitch);
    pb_push(&bc.pb, w);
    pb_push(&bc.pb, h);
    pb_push64(&bc.pb, bo->gpu);
    /* solid rectangle */
    pb_begin(&bc.pb, NV50_SUBCH_2D, NV50_2D_DRAW_SHAPE, 3);
    pb_push(&bc.pb, NV50_2D_DRAW_SHAPE_RECTANGLES);
    pb_push(&bc.pb, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
    pb_push(&bc.pb, color);
    pb_begin(&bc.pb, NV50_SUBCH_2D, NV50_2D_DRAW_POINT32_X(0), 4);
    pb_push(&bc.pb, x0);
    pb_push(&bc.pb, y0);
    pb_push(&bc.pb, x1);
    pb_push(&bc.pb, y1);
    if (bringup_kick_wait(c, &bc, 2000)) {
        printf("fill-test: FAILED (no fence)\n");
        bringup_chan_close(c, &bc);
        return 1;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            u32 want = (x >= x0 && x < x1 && y >= y0 && y < y1) ? color : 0x01010101u * (x & 0xff);
            if (px[y * w + x] != want) {
                if (bad < 5) printf("fill-test: (%u,%u) = %08x, want %08x\n", x, y, px[y * w + x], want);
                bad++;
            }
        }
    printf("fill-test: %ux%u A8R8G8B8 pitch-linear surface at GPU %llx / VRAM %llx, rect (%u,%u)-(%u,%u) = %08x, "
           "read back through BAR1: %u wrong pixels\n", w, h, (unsigned long long)bo->gpu,
           (unsigned long long)bo->vram_offset, x0, y0, x1, y1, color, bad);
    nv50_bo_free(c, bo->handle, 0, 0);
    bringup_chan_close(c, &bc);
    printf("fill-test: %s\n", bad ? "FAILED" : "ok");
    return bad ? 1 : 0;
}

int bringup_copy_test(struct nv50_core *c)
{
    const u32 size = 3 * 65536 + 4096;   /* more than one 64 KiB page, not a multiple */
    struct bringup_chan bc;
    struct nv50_bo *src, *dst;
    volatile u32 *s, *d;
    u32 i, bad = 0, done = 0;

    if (bringup_chan_open(c, &bc)) return 1;
    src = nv50_bo_new_kernel(c, size, 0);
    dst = nv50_bo_new_kernel(c, size, 0);
    if (!src || !dst || !src->cpu || !dst->cpu) { printf("copy-test: BO alloc FAILED\n"); bringup_chan_close(c, &bc); return 1; }
    s = (volatile u32 *)src->cpu;
    d = (volatile u32 *)dst->cpu;
    for (i = 0; i < size / 4; i++) {
        s[i] = i * 0x9e3779b9u;
        d[i] = 0xdeadbeef;
    }
    /* nv50_m2mf_copy_linear */
    pb_space(&bc.pb, 64);
    pb_method1(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, NV50_M2MF_LAYOUT_IN_PITCH);
    pb_method1(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, NV50_M2MF_LAYOUT_OUT_PITCH);
    while (done < size) {
        u32 bytes = size - done > (1u << 17) ? (1u << 17) : size - done;
        pb_begin(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
        pb_push(&bc.pb, (u32)((src->gpu + done) >> 32));
        pb_push(&bc.pb, (u32)((dst->gpu + done) >> 32));
        pb_begin(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 2);
        pb_push(&bc.pb, (u32)(src->gpu + done));
        pb_push(&bc.pb, (u32)(dst->gpu + done));
        pb_begin(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, 4);
        pb_push(&bc.pb, bytes);
        pb_push(&bc.pb, 1);
        pb_push(&bc.pb, NV50_M2MF_FORMAT_OUTPUT_INC_1 | NV50_M2MF_FORMAT_INPUT_INC_1);   /* (1 << 8) | (1 << 0) */
        pb_push(&bc.pb, 0);   /* BUF_NOTIFY */
        done += bytes;
    }
    if (bringup_kick_wait(c, &bc, 2000)) {
        printf("copy-test: FAILED (no fence)\n");
        bringup_chan_close(c, &bc);
        return 1;
    }
    for (i = 0; i < size / 4; i++)
        if (d[i] != i * 0x9e3779b9u) {
            if (bad < 5) printf("copy-test: word %u = %08x, want %08x\n", i, d[i], i * 0x9e3779b9u);
            bad++;
        }
    printf("copy-test: M2MF %u bytes GPU %llx -> %llx (VRAM %llx -> %llx), compared through BAR1: %u wrong words\n",
           size, (unsigned long long)src->gpu, (unsigned long long)dst->gpu,
           (unsigned long long)src->vram_offset, (unsigned long long)dst->vram_offset, bad);
    nv50_bo_free(c, src->handle, 0, 0);
    nv50_bo_free(c, dst->handle, 0, 0);
    bringup_chan_close(c, &bc);
    printf("copy-test: %s\n", bad ? "FAILED" : "ok");
    return bad ? 1 : 0;
}

/* ---------------------------------------------------------------- sysmem */

/* HANDOVER.md §5.4 "System-memory paths": pinned host memory mapped into the
 * GPU VM with aperture 2 (core/mmu.c, NVKM_MEM_TARGET_HOST, snooped). Part 1:
 * M2MF host -> VRAM -> host. Part 2: the GPU fetches a pushbuffer segment
 * from host memory; the IB entry and IB_PUT are written directly, as a ring-3
 * client does (nv50_chan_submit accepts only the channel's VRAM pushbuffer). */
static struct nv50_bo *bo_sysmem(struct nv50_core *c, u64 size)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    memset(&in, 0, sizeof in);
    in.size = size;
    in.domain = NV50_BO_DOMAIN_SYSMEM;
    in.flags = NV50_BO_FLAG_CPU_MAP;
    if (nv50_bo_alloc(c, &in, 0, &out) != NV50_OK) return NULL;
    return nv50_bo_lookup(c, out.handle);
}

static void m2mf_copy(struct pb *p, gpu_addr src, gpu_addr dst, u32 size)
{
    u32 done = 0;
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, NV50_M2MF_LAYOUT_IN_PITCH);
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, NV50_M2MF_LAYOUT_OUT_PITCH);
    while (done < size) {
        u32 bytes = size - done > (1u << 17) ? (1u << 17) : size - done;
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
        pb_push(p, (u32)((src + done) >> 32));
        pb_push(p, (u32)((dst + done) >> 32));
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 2);
        pb_push(p, (u32)(src + done));
        pb_push(p, (u32)(dst + done));
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, 4);
        pb_push(p, bytes);
        pb_push(p, 1);
        pb_push(p, NV50_M2MF_FORMAT_OUTPUT_INC_1 | NV50_M2MF_FORMAT_INPUT_INC_1);
        pb_push(p, 0);
        done += bytes;
    }
}

/* pb submit hook for a pushbuffer outside the channel's own: IB_PUT direct */
static int bringup_pb_submit_direct(struct pb *p, u32 first, u32 count, void *ctx)
{
    struct bringup_chan *bc = (struct bringup_chan *)ctx;
    nv_wr32(bc->core, NV_USER_DMA_IB_PUT(p->chan), (first + count) % p->ib_entries);
    return 0;
}

int bringup_sysmem_test(struct nv50_core *c)
{
    const u32 size = 3 * 65536 + 4096;
    const u32 w = 64, h = 32, color = 0xff11aa55;
    struct bringup_chan bc;
    struct nv50_bo *s = 0, *v = 0, *d = 0, *pbo = 0, *surf = 0;
    struct nv50_chan *ch;
    struct pb p2;
    volatile u32 *sv, *vv, *dv, *px;
    u32 i, bad1 = 0, bad2 = 0, seq;
    int fail = 0;

    if (bringup_chan_open(c, &bc) || bringup_kick_wait(c, &bc, 2000)) return 1;
    ch = &c->chans[bc.out.chan];

    /* part 1: M2MF host -> VRAM -> host */
    s = bo_sysmem(c, size);
    d = bo_sysmem(c, size);
    v = nv50_bo_new_kernel(c, size, 0);
    if (!s || !d || !v || !s->cpu || !d->cpu || !v->cpu) { printf("sysmem-test: BO alloc FAILED\n"); fail = 1; goto out; }
    sv = (volatile u32 *)s->cpu;
    vv = (volatile u32 *)v->cpu;
    dv = (volatile u32 *)d->cpu;
    for (i = 0; i < size / 4; i++) {
        sv[i] = i * 0x2545f491u + 7;
        vv[i] = 0;
        dv[i] = 0xdeadbeef;
    }
    __sync_synchronize();
    if (!pb_space(&bc.pb, 64)) { fail = 1; goto out; }
    m2mf_copy(&bc.pb, s->gpu, v->gpu, size);
    m2mf_copy(&bc.pb, v->gpu, d->gpu, size);
    if (bringup_kick_wait(c, &bc, 2000)) { printf("sysmem-test: copy fence FAILED\n"); fail = 1; goto out; }
    for (i = 0; i < size / 4; i++) {
        u32 want = i * 0x2545f491u + 7;
        if (vv[i] != want || dv[i] != want) {
            if (bad1 < 5) printf("sysmem-test: word %u: VRAM %08x host %08x, want %08x\n", i, vv[i], dv[i], want);
            bad1++;
        }
    }
    printf("sysmem-test: M2MF %u bytes host (bus %llx, GPU %llx) -> VRAM %llx -> host (GPU %llx): %u wrong words\n",
           size, (unsigned long long)s->sys.bus, (unsigned long long)s->gpu, (unsigned long long)v->vram_offset,
           (unsigned long long)d->gpu, bad1);

    /* part 2: a pushbuffer segment in host memory */
    pbo = bo_sysmem(c, 4096);
    surf = nv50_bo_new_kernel(c, (u64)w * 4 * h, 0);
    if (!pbo || !surf || !surf->cpu) { printf("sysmem-test: BO alloc FAILED\n"); fail = 1; goto out; }
    px = (volatile u32 *)surf->cpu;
    for (i = 0; i < w * h; i++) px[i] = 0x12345678;
    __sync_synchronize();
    pb_init_ptrs(&p2, (volatile u32 *)pbo->cpu, pbo->gpu, 4096,
                 (volatile u32 *)ch->ib->cpu, bc.out.ib_gpu, bc.out.ib_entries,
                 (volatile u8 *)bc.ctrl_dummy, (volatile u32 *)ch->fence->cpu, bc.out.fence_gpu, bc.out.chan);
    p2.user = bc.pb.user;                       /* DMA_MGET points into the VRAM ring: ignored as "not ours" */
    p2.ib_put = p2.ib_kicked = bc.pb.ib_put;    /* continue where the channel's own ring left the IB */
    p2.fence_seq = bc.pb.fence_seq;
    p2.wait = bc.pb.wait;
    p2.submit = bringup_pb_submit_direct;
    p2.cb_ctx = &bc;
    if (!pb_space(&p2, 32)) { fail = 1; goto out; }
    pb_begin(&p2, NV50_SUBCH_2D, NV50_2D_DST_FORMAT, 2);
    pb_push(&p2, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
    pb_push(&p2, 1);
    pb_begin(&p2, NV50_SUBCH_2D, NV50_2D_DST_PITCH, 5);
    pb_push(&p2, w * 4);
    pb_push(&p2, w);
    pb_push(&p2, h);
    pb_push64(&p2, surf->gpu);
    pb_begin(&p2, NV50_SUBCH_2D, NV50_2D_DRAW_SHAPE, 3);
    pb_push(&p2, NV50_2D_DRAW_SHAPE_RECTANGLES);
    pb_push(&p2, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
    pb_push(&p2, color);
    pb_begin(&p2, NV50_SUBCH_2D, NV50_2D_DRAW_POINT32_X(0), 4);
    pb_push(&p2, 0);
    pb_push(&p2, 0);
    pb_push(&p2, w);
    pb_push(&p2, h);
    seq = pb_fence(&p2);
    if (!seq || pb_kick(&p2) || nv50_fence_wait(c, bc.out.chan, seq, 2000) != NV50_OK) {
        printf("sysmem-test: host pushbuffer: fence %u FAILED\n", seq);
        fail = 1;
        goto out;
    }
    for (i = 0; i < w * h; i++)
        if (px[i] != color) bad2++;
    printf("sysmem-test: pushbuffer in host memory (bus %llx, GPU %llx), %u words: fill %ux%u, fence %u, %u wrong pixels\n",
           (unsigned long long)pbo->sys.bus, (unsigned long long)pbo->gpu, p2.cur, w, h, seq, bad2);
    /* keep the channel's own ring consistent for anything after this */
    bc.pb.ib_put = bc.pb.ib_kicked = p2.ib_put;
    bc.pb.fence_seq = p2.fence_seq;
out:
    if (s) nv50_bo_free(c, s->handle, 0, 0);
    if (d) nv50_bo_free(c, d->handle, 0, 0);
    if (v) nv50_bo_free(c, v->handle, 0, 0);
    if (pbo) nv50_bo_free(c, pbo->handle, 0, 0);
    if (surf) nv50_bo_free(c, surf->handle, 0, 0);
    bringup_chan_close(c, &bc);
    fail |= bad1 || bad2;
    printf("sysmem-test: %s\n", fail ? "FAILED" : "ok");
    return fail;
}
