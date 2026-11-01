/*
 * stress.c - `nv50tool stress`: the phase-1 core stress test (DESIGN.md test
 * levels, "Core": fills, blits, memory copies, fence stress, map/unmap,
 * deliberately broken pushbuffers; 1 hour without a hang, traps reset only
 * the channel; risk table: multi-channel PGRAPH context save/restore).
 *
 * Several worker channels run at once, each with its own 3D/2D/M2MF state
 * and therefore its own PGRAPH context, so every round makes PGRAPH switch
 * contexts between them. Each worker owns two 2D surfaces and two linear
 * buffers; every operation is also applied to a CPU reference copy, and the
 * card's memory is compared with it through BAR1 after the round's fences.
 *
 *   fill   2D solid rectangle (as bringup_fill_test)
 *   blit   2D surface-to-surface copy, point sampled 1:1 (Mesa
 *          nv50_surface.c nv50_2d_texture_do_copy)
 *   copy   M2MF linear copy at byte offsets (as bringup_copy_test)
 *   fences bursts of fence-only submissions: many small IB entries, so the
 *          IB ring and the pushbuffer wrap (pushbuf/pb.c waits for the GPU)
 *
 * The last worker keeps its channel for the whole run and has a small ring
 * (4 KiB pushbuffer, 16 IB entries), so it wraps every few rounds and fills
 * its IB ring: pushbuf/pb.c's waits for the GPU run all the time.
 *
 * Churn: buffers freed and reallocated (VA reuse, TLB flushes), the other
 * workers' channels destroyed and recreated. Faults (unless disabled), each on
 * a short-lived channel of its own, between rounds while the workers are idle
 * (their channels and PGRAPH contexts exist, but no work is in flight): a
 * method to an empty subchannel (CACHE_ERROR, the channel continues), an
 * invalid command word (DMA_PUSHER, the channel is killed), an M2MF write to an
 * unmapped VA (VM fault and PGRAPH trap, the channel continues), as in
 * core/tests/sim/test_sim_faults.c. The workers' next round and verification
 * show whether a fault touched anything else. Faults under load are a later
 * step.
 *
 * Stops at the first wrong pixel/byte, missed fence or failed submission and
 * prints what it was doing; a fence timeout has already logged the PFIFO and
 * PGRAPH state (nv50_fence_wait, rule 7).
 */
#include "bringup.h"
#include "nv50_classes.h"
#include "hw/nv50_defs.h"
#include "os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NWORK   3
#define SW      256u                 /* surface width, pixels */
#define SH      128u
#define SPITCH  (SW * 4u)
#define SSIZE   (SPITCH * SH)
#define BSIZE   65536u               /* linear buffers */
#define FENCE_MS 2000u
#define SMALL_PB 4096u               /* the long-lived worker's ring */
#define SMALL_IB 16u

enum { OP_FILL, OP_BLIT, OP_COPY, OP_FENCES, NOPS };

u64 bringup_stress_wraps;            /* pushbuffer wraps in the last run (test_sim_stress checks it) */

struct surf {
    struct nv50_bo *bo;
    u32 *ref;
};

struct worker {
    struct bringup_chan bc;
    int open;
    struct surf s[2];
    struct nv50_bo *buf[2];
    u8 *bref[2];
    u32 seq;                         /* last fence of the round */
    u32 last_cur;                    /* to count pushbuffer wraps */
    char last_op[96];
};

struct stats {
    u64 ops[NOPS], fences, rounds, verifies, pixels, bytes;
    u64 wraps, ring_waits, chan_recreate, bo_churn, faults[3], faults_ok[3];
};

static u32 rng;
static u32 rnd(void)                 /* xorshift32 */
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}
static u32 rnd_below(u32 n) { return n ? rnd() % n : 0; }

static void wmb_bar1(void) { __sync_synchronize(); }

/* ---------------------------------------------------------------- memory */

static int surf_new(struct nv50_core *c, struct surf *s)
{
    volatile u32 *px;
    u32 i;
    s->bo = nv50_bo_new_kernel(c, SSIZE, 0);
    if (!s->bo || !s->bo->cpu) return 1;
    if (!s->ref) s->ref = (u32 *)malloc(SSIZE);
    if (!s->ref) return 1;
    px = (volatile u32 *)s->bo->cpu;
    for (i = 0; i < SSIZE / 4; i++) {
        s->ref[i] = rnd();
        px[i] = s->ref[i];
    }
    wmb_bar1();
    return 0;
}

static int buf_new(struct nv50_core *c, struct nv50_bo **bo, u8 **ref)
{
    volatile u8 *p;
    u32 i;
    *bo = nv50_bo_new_kernel(c, BSIZE, 0);
    if (!*bo || !(*bo)->cpu) return 1;
    if (!*ref) *ref = (u8 *)malloc(BSIZE);
    if (!*ref) return 1;
    p = (volatile u8 *)(*bo)->cpu;
    for (i = 0; i < BSIZE; i++) {
        (*ref)[i] = (u8)rnd();
        p[i] = (*ref)[i];
    }
    wmb_bar1();
    return 0;
}

static void free_bo(struct nv50_core *c, struct nv50_bo **bo)
{
    if (*bo) nv50_bo_free(c, (*bo)->handle, 0, 0);
    *bo = 0;
}

/* ---------------------------------------------------------------- ops */

static void surf_dst(struct pb *p, const struct surf *s, int src)
{
    /* nv50_2d_texture_set, linear: FORMAT, LINEAR, then PITCH..ADDRESS_LOW */
    u32 mthd = src ? NV50_2D_SRC_FORMAT : NV50_2D_DST_FORMAT;
    pb_begin(p, NV50_SUBCH_2D, mthd, 2);
    pb_push(p, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
    pb_push(p, 1);
    pb_begin(p, NV50_SUBCH_2D, src ? NV50_2D_SRC_PITCH : NV50_2D_DST_PITCH, 5);
    pb_push(p, SPITCH);
    pb_push(p, SW);
    pb_push(p, SH);
    pb_push64(p, s->bo->gpu);
}

static int op_fill(struct worker *w, struct stats *st)
{
    struct pb *p = &w->bc.pb;
    struct surf *s = &w->s[rnd_below(2)];
    u32 x0 = rnd_below(SW), y0 = rnd_below(SH);
    u32 x1 = x0 + 1 + rnd_below(SW - x0), y1 = y0 + 1 + rnd_below(SH - y0);
    u32 color = rnd(), x, y;
    if (!pb_space(p, 32)) return 1;
    surf_dst(p, s, 0);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_DRAW_SHAPE, 3);
    pb_push(p, NV50_2D_DRAW_SHAPE_RECTANGLES);
    pb_push(p, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
    pb_push(p, color);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_DRAW_POINT32_X(0), 4);
    pb_push(p, x0);
    pb_push(p, y0);
    pb_push(p, x1);
    pb_push(p, y1);
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++)
            s->ref[y * SW + x] = color;
    st->pixels += (u64)(x1 - x0) * (y1 - y0);
    snprintf(w->last_op, sizeof w->last_op, "fill surf %d (%u,%u)-(%u,%u) %08x",
             (int)(s - w->s), x0, y0, x1, y1, color);
    return 0;
}

static int op_blit(struct worker *w, struct stats *st)
{
    struct pb *p = &w->bc.pb;
    u32 a = rnd_below(2);
    struct surf *src = &w->s[a], *dst = &w->s[1 - a];
    u32 bw = 1 + rnd_below(SW), bh = 1 + rnd_below(SH);
    u32 sx = rnd_below(SW - bw + 1), sy = rnd_below(SH - bh + 1);
    u32 dx = rnd_below(SW - bw + 1), dy = rnd_below(SH - bh + 1), x, y;
    if (!pb_space(p, 48)) return 1;
    surf_dst(p, dst, 0);
    surf_dst(p, src, 1);
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_BLIT_CONTROL, NV50_2D_BLIT_CONTROL_FILTER_POINT_SAMPLE);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_BLIT_DST_X, 4);
    pb_push(p, dx);
    pb_push(p, dy);
    pb_push(p, bw);
    pb_push(p, bh);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_BLIT_DU_DX_FRACT, 4);
    pb_push(p, 0);
    pb_push(p, 1);
    pb_push(p, 0);
    pb_push(p, 1);
    pb_begin(p, NV50_SUBCH_2D, NV50_2D_BLIT_SRC_X_FRACT, 4);   /* SRC_Y_INT last: starts the blit */
    pb_push(p, 0);
    pb_push(p, sx);
    pb_push(p, 0);
    pb_push(p, sy);
    for (y = 0; y < bh; y++)
        for (x = 0; x < bw; x++)
            dst->ref[(dy + y) * SW + dx + x] = src->ref[(sy + y) * SW + sx + x];
    st->pixels += (u64)bw * bh;
    snprintf(w->last_op, sizeof w->last_op, "blit surf %u (%u,%u) -> surf %u (%u,%u) %ux%u",
             a, sx, sy, 1 - a, dx, dy, bw, bh);
    return 0;
}

static int op_copy(struct worker *w, struct stats *st)
{
    struct pb *p = &w->bc.pb;
    u32 len = 1 + rnd_below(BSIZE);
    u32 so = rnd_below(BSIZE - len + 1), d_o = rnd_below(BSIZE - len + 1);
    gpu_addr s = w->buf[0]->gpu + so, d = w->buf[1]->gpu + d_o;
    if (!pb_space(p, 32)) return 1;
    /* nv50_m2mf_copy_linear, one line (len <= 64 KiB < the 128 KiB chunk) */
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, NV50_M2MF_LAYOUT_IN_PITCH);
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, NV50_M2MF_LAYOUT_OUT_PITCH);
    pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
    pb_push(p, (u32)(s >> 32));
    pb_push(p, (u32)(d >> 32));
    pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 2);
    pb_push(p, (u32)s);
    pb_push(p, (u32)d);
    pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, 4);
    pb_push(p, len);
    pb_push(p, 1);
    pb_push(p, NV50_M2MF_FORMAT_OUTPUT_INC_1 | NV50_M2MF_FORMAT_INPUT_INC_1);
    pb_push(p, 0);
    memmove(w->bref[1] + d_o, w->bref[0] + so, len);
    st->bytes += len;
    snprintf(w->last_op, sizeof w->last_op, "copy buf0+%u -> buf1+%u, %u bytes", so, d_o, len);
    return 0;
}

static int op_fences(struct worker *w, struct stats *st)
{
    u32 n = 1 + rnd_below(32), i;
    for (i = 0; i < n; i++) {
        if (!pb_fence(&w->bc.pb) || pb_kick(&w->bc.pb)) return 1;
        st->fences++;
    }
    snprintf(w->last_op, sizeof w->last_op, "fence burst of %u", n);
    return 0;
}

/* ---------------------------------------------------------------- workers */

static int worker_open(struct nv50_core *c, struct worker *w, int small)
{
    if (bringup_chan_open_ex(c, &w->bc, small ? SMALL_PB : 0, small ? SMALL_IB : 0)) return 1;
    w->open = 1;
    w->last_cur = w->bc.pb.cur;
    return bringup_kick_wait(c, &w->bc, FENCE_MS);   /* channel state in */
}

static void worker_close(struct nv50_core *c, struct worker *w)
{
    if (w->open) bringup_chan_close(c, &w->bc);
    w->open = 0;
}

static int verify(struct worker *w, int wi, struct stats *st)
{
    u32 k, i, bad = 0;
    for (k = 0; k < 2; k++) {
        volatile u32 *px = (volatile u32 *)w->s[k].bo->cpu;
        for (i = 0; i < SW * SH; i++)
            if (px[i] != w->s[k].ref[i]) {
                if (bad < 4)
                    printf("stress: worker %d surf %u (%u,%u) = %08x, want %08x\n", wi, k,
                           i % SW, i / SW, px[i], w->s[k].ref[i]);
                bad++;
            }
    }
    for (k = 0; k < 2; k++) {
        volatile u32 *b = (volatile u32 *)w->buf[k]->cpu;   /* BAR1 reads are slow: by word */
        const u32 *r = (const u32 *)w->bref[k];
        for (i = 0; i < BSIZE / 4; i++)
            if (b[i] != r[i]) {
                if (bad < 8)
                    printf("stress: worker %d buf %u bytes %u..%u = %08x, want %08x\n", wi, k, i * 4, i * 4 + 3,
                           b[i], r[i]);
                bad++;
            }
    }
    st->verifies++;
    if (bad) printf("stress: worker %d: %u wrong pixels/bytes after \"%s\"\n", wi, bad, w->last_op);
    return bad != 0;
}

/* ---------------------------------------------------------------- faults */

static int fault_run(struct nv50_core *c, u32 kind, struct stats *st)
{
    struct bringup_chan bc;
    struct nv50_bo *src = 0;
    int r, ok;
    if (bringup_chan_open(c, &bc)) {
        printf("stress: fault channel: open FAILED\n");
        return 1;
    }
    if (bringup_kick_wait(c, &bc, FENCE_MS)) {
        printf("stress: fault channel: state round trip FAILED\n");
        bringup_chan_close(c, &bc);
        return 1;
    }
    st->faults[kind]++;
    switch (kind) {
    case 0:   /* method to a subchannel with no object: CACHE_ERROR, acked, channel goes on */
        if (!pb_space(&bc.pb, 4)) { r = -1; ok = 0; break; }
        pb_method1(&bc.pb, 5, 0x0100, 0);
        r = bringup_kick_wait(c, &bc, FENCE_MS);
        ok = (r == 0);
        break;
    case 1:   /* invalid command word: DMA_PUSHER, our policy kills the channel */
        if (!pb_space(&bc.pb, 4)) { r = -1; ok = 0; break; }
        pb_push(&bc.pb, 0x60000000);
        r = bringup_kick_wait(c, &bc, 200);
        ok = (r != 0 && c->chans[bc.out.chan].errored);
        break;
    default:  /* M2MF write to VA 0x1000 (never mapped): VM fault + PGRAPH TRAP, channel goes on */
        src = nv50_bo_new_kernel(c, 4096, 0);
        if (!src || !pb_space(&bc.pb, 32)) { r = -1; ok = 0; break; }
        pb_method1(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, NV50_M2MF_LAYOUT_IN_PITCH);
        pb_method1(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, NV50_M2MF_LAYOUT_OUT_PITCH);
        pb_begin(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
        pb_push(&bc.pb, (u32)(src->gpu >> 32));
        pb_push(&bc.pb, 0);
        pb_begin(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 2);
        pb_push(&bc.pb, (u32)src->gpu);
        pb_push(&bc.pb, 0x1000);
        pb_begin(&bc.pb, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, 4);
        pb_push(&bc.pb, 256);
        pb_push(&bc.pb, 1);
        pb_push(&bc.pb, NV50_M2MF_FORMAT_OUTPUT_INC_1 | NV50_M2MF_FORMAT_INPUT_INC_1);
        pb_push(&bc.pb, 0);
        r = bringup_kick_wait(c, &bc, FENCE_MS);
        ok = (r == 0);
        break;
    }
    bringup_chan_close(c, &bc);
    free_bo(c, &src);
    if (ok) st->faults_ok[kind]++;
    else printf("stress: fault %u did not behave as expected (kick/wait returned %d)\n", kind, r);
    return !ok;
}

/* ---------------------------------------------------------------- main loop */

static void report(const struct stats *st, const struct worker *wk, u64 t_us)
{
    u64 waits = st->ring_waits;
    u32 i;
    for (i = 0; i < NWORK; i++)
        if (wk[i].open) waits += wk[i].bc.waits;   /* closed channels were added to ring_waits */
    printf("stress: %4llu s, %llu rounds: fill %llu blit %llu copy %llu fences %llu (+%llu), "
           "%llu verifies, %llu Mpx, %llu MB, %llu pb wraps, %llu space waits, %llu chan re-creates, "
           "%llu BO re-allocs, faults %llu/%llu/%llu\n",
           (unsigned long long)(t_us / 1000000), (unsigned long long)st->rounds,
           (unsigned long long)st->ops[OP_FILL], (unsigned long long)st->ops[OP_BLIT],
           (unsigned long long)st->ops[OP_COPY], (unsigned long long)st->ops[OP_FENCES],
           (unsigned long long)st->fences, (unsigned long long)st->verifies,
           (unsigned long long)(st->pixels >> 20), (unsigned long long)(st->bytes >> 20),
           (unsigned long long)st->wraps, (unsigned long long)waits,
           (unsigned long long)st->chan_recreate, (unsigned long long)st->bo_churn,
           (unsigned long long)st->faults_ok[0], (unsigned long long)st->faults_ok[1],
           (unsigned long long)st->faults_ok[2]);
    fflush(stdout);
}

int bringup_stress(struct nv50_core *c, u32 seconds, u32 rounds_max, u32 seed, int faults)
{
    static struct worker wk[NWORK];
    struct stats st;
    u64 t0, next_report;
    u32 i, k, bad = 0, report_s = seconds >= 600 ? 60 : 10;

    memset(&st, 0, sizeof st);
    memset(wk, 0, sizeof wk);
    rng = seed ? seed : 1;
    printf("stress: %u workers, %u s / %u rounds max, seed %u, faults %s\n", NWORK, seconds, rounds_max,
           rng, faults ? "on" : "off");
    for (i = 0; i < NWORK && !bad; i++) {
        struct worker *w = &wk[i];
        bad = surf_new(c, &w->s[0]) || surf_new(c, &w->s[1]) ||
              buf_new(c, &w->buf[0], &w->bref[0]) || buf_new(c, &w->buf[1], &w->bref[1]) ||
              worker_open(c, w, i == NWORK - 1);
        if (bad) printf("stress: worker %u setup FAILED\n", i);
    }
    t0 = os_time_us();
    next_report = t0 + (u64)report_s * 1000000ull;
    while (!bad) {
        u64 now = os_time_us();
        if ((seconds && now - t0 >= (u64)seconds * 1000000ull) || (rounds_max && st.rounds >= rounds_max)) break;
        if (now >= next_report) {
            report(&st, wk, now - t0);
            next_report += (u64)report_s * 1000000ull;
        }
        /* work on every worker, then wait for all: PGRAPH switches between their contexts */
        for (i = 0; i < NWORK && !bad; i++) {
            struct worker *w = &wk[i];
            u32 n = 1 + rnd_below(8);
            for (k = 0; k < n && !bad; k++) {
                u32 op = rnd_below(NOPS);
                switch (op) {
                case OP_FILL:   bad = op_fill(w, &st); break;
                case OP_BLIT:   bad = op_blit(w, &st); break;
                case OP_COPY:   bad = op_copy(w, &st); break;
                default:        bad = op_fences(w, &st); break;
                }
                st.ops[op]++;
                if (w->bc.pb.cur < w->last_cur) st.wraps++;
                w->last_cur = w->bc.pb.cur;
                if (bad) printf("stress: worker %u: no ring space or submit failed during \"%s\"\n", i, w->last_op);
            }
            if (!bad && ((w->seq = pb_fence(&w->bc.pb)) == 0 || pb_kick(&w->bc.pb))) {
                printf("stress: worker %u: final fence/kick FAILED\n", i);
                bad = 1;
            }
        }
        for (i = 0; i < NWORK && !bad; i++)
            if (nv50_fence_wait(c, wk[i].bc.out.chan, wk[i].seq, FENCE_MS) != NV50_OK) {
                printf("stress: worker %u: fence %u not reached; last op \"%s\"\n", i, wk[i].seq, wk[i].last_op);
                bad = 1;
            }
        st.rounds++;
        if (bad) break;
        if (st.rounds % 4 == 0)
            for (i = 0; i < NWORK && !bad; i++) bad = verify(&wk[i], (int)i, &st);
        if (bad) break;
        /* churn, only with every worker idle (all fences above passed) */
        if (st.rounds % 16 == 0) {
            struct worker *w = &wk[rnd_below(NWORK)];
            if (!(bad = verify(w, (int)(w - wk), &st))) {
                k = rnd_below(2);
                free_bo(c, &w->s[k].bo);
                free_bo(c, &w->buf[k]);
                bad = surf_new(c, &w->s[k]) || buf_new(c, &w->buf[k], &w->bref[k]);
                if (bad) printf("stress: BO re-alloc FAILED\n");
                st.bo_churn++;
            }
        }
        if (!bad && st.rounds % 32 == 8) {
            /* the last worker keeps its channel for the whole run, so its
             * ring wraps (a re-created channel starts at word 0 again) */
            struct worker *w = &wk[rnd_below(NWORK - 1)];
            if (!(bad = verify(w, (int)(w - wk), &st))) {
                st.ring_waits += w->bc.waits;
                worker_close(c, w);
                bad = worker_open(c, w, 0);
                if (bad) printf("stress: channel re-create FAILED\n");
                st.chan_recreate++;
            }
        }
        if (!bad && faults && st.rounds % 24 == 12)
            bad = fault_run(c, (u32)(st.rounds / 24) % 3, &st);
    }
    for (i = 0; i < NWORK; i++)
        if (!bad && wk[i].open) bad = verify(&wk[i], (int)i, &st);
    report(&st, wk, os_time_us() - t0);
    bringup_stress_wraps = st.wraps;
    for (i = 0; i < NWORK; i++) {
        /* after a failure other workers may still have work in flight: let it
         * finish before their channels and buffers go (chan_drain only waits
         * for PFIFO to fetch it) */
        if (bad && wk[i].open && wk[i].seq && !c->chans[wk[i].bc.out.chan].errored)
            nv50_fence_wait(c, wk[i].bc.out.chan, wk[i].seq, FENCE_MS);
        worker_close(c, &wk[i]);
        for (k = 0; k < 2; k++) {
            if (wk[i].s[k].bo) free_bo(c, &wk[i].s[k].bo);
            if (wk[i].buf[k]) free_bo(c, &wk[i].buf[k]);
            free(wk[i].s[k].ref);
            free(wk[i].bref[k]);
        }
    }
    printf("stress: %s\n", bad ? "FAILED" : "ok");
    return bad;
}
