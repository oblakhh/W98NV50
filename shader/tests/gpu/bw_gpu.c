/* SPDX-License-Identifier: MIT */
/*
 * bw_gpu.c - see bw_gpu.h (docs/history/plans/fsaa-compression-plan.md C0).
 *
 * How a number is taken: the whole batch is emitted into the ring first
 * (one pb_space for all of it, so no segment reaches the GPU early), then
 * the clock starts, the batch is submitted with its fence and the fence
 * waited for (bringup_kick_wait; the wait polls, then sleeps 100 us, so a
 * batch is made to last 10 ms and more). One untimed warm-up batch runs
 * before each kind of measurement; each is taken three times and the best
 * is printed with the spread.
 *
 * Bytes a pixel, the model the GB/s columns use (stated in every line):
 *   2D fill            4 (write)
 *   2D copy            8 (read + write)
 *   3D, no blending    4 x samples (colour write, no Z)
 *   3D, alpha blend    8 x samples (read + write)
 * The memory's peak is printed next to them: memory clock x 2 (GDDR3,
 * two transfers a clock) x 32 bytes (the G92's 256-bit bus; assumed, not
 * read from the card). docs/history/plans/fsaa-compression-plan.md section 0:
 * at the boot clock (399.6 MHz) that is 25.6 GB/s.
 */
#include "bw_gpu.h"
#include "g3d.h"
#include "pb_nv50.h"
#include "msaa.h"
#include "d3dasm.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "ir/ir.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S3D NV50_SUBCH_3D
#define RUNS 3

/* 2D: a 2048 x 2048 BGRA8 surface (16 MiB), REPS2D passes a batch */
#define W2D     2048u
#define H2D     2048u
#define REPS2D  16u
/* 3D: QUADS full-screen quads at 1024 x 768 */
#define W3D     1024u
#define H3D     768u
#define QUADS   64u

static double secs_best(const u64 *us, u32 n, double *worst)
{
    u64 b = us[0], w = us[0];
    u32 i;
    for (i = 1; i < n; i++) {
        if (us[i] < b) b = us[i];
        if (us[i] > w) w = us[i];
    }
    *worst = (double)w / 1e6;
    return (double)b / 1e6;
}

/* submit what is in the ring and time it to the fence; 0 = ok */
static int timed_kick(struct gpu3d *g, u64 *us)
{
    static int pc = -1;
    u32 i, n[8];
    u64 t0;
    if (pc < 0) {
        pc = getenv("BW_PCOUNTER") != NULL;
        if (pc)
            for (i = 0; i < 8; i++) nv_wr32(g->core, 0xa7c0 + i * 4, 1);
    }
    if (pc)
        for (i = 0; i < 8; i++) nv_wr32(g->core, 0xa420 + i * 4, 0xffff);
    t0 = os_time_us();
    if (bringup_kick_wait(g->core, &g->bc, 5000)) return 1;
    *us = os_time_us() - t0;
    if (*us == 0) *us = 1;
    if (pc) {
        /* BW_PCOUNTER: the PCOUNTER domains' cycle counts over the batch
         * (nv50tool clocks measure, docs/hw/8800gt.md "The halved core
         * clock"): the clocks while the engines work, in MHz */
        for (i = 0; i < 8; i++) nv_wr32(g->core, 0xa420 + i * 4, 0xffff);
        for (i = 0; i < 8; i++) n[i] = nv_rd32(g->core, 0xa600 + i * 4);
        printf("bw:   pcounter MHz over %.2f ms: host %.1f coreA %.1f coreB %.1f shader %.1f memory %.1f coreC %.1f vdec %.1f coreD %.1f\n",
               (double)*us / 1e3, n[0] / (double)*us, n[1] / (double)*us, n[2] / (double)*us, n[3] / (double)*us,
               n[4] / (double)*us, n[5] / (double)*us, n[6] / (double)*us, n[7] / (double)*us);
    }
    return 0;
}

static struct nv50_bo *bo_gpu(struct nv50_core *c, u64 size, u32 kind)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    memset(&in, 0, sizeof in);
    in.size = size;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.memtype = kind;
    in.layout = kind ? NV50_BO_LAYOUT_BLOCK : NV50_BO_LAYOUT_PITCH;
    if (nv50_bo_alloc(c, &in, 0, &out) != NV50_OK) {
        printf("bw: %llu bytes of kind %02x: allocation FAILED\n", (unsigned long long)size, kind);
        return NULL;
    }
    return nv50_bo_lookup(c, out.handle);
}

static void surf(struct pb *p, int src, const struct nv50_bo *b)
{
    if (b->memtype) pb_nv50_2d_surface_tiled(p, src, b->gpu, 0, W2D, H2D, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
    else pb_nv50_2d_surface(p, src, b->gpu, W2D * 4, W2D, H2D, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
}

/* one batch: REPS2D fills of dst, or REPS2D copies src -> dst */
static void batch_2d(struct gpu3d *g, const struct nv50_bo *dst, const struct nv50_bo *src)
{
    struct pb *p = &g->bc.pb;
    u32 i;
    pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_OPERATION_WORDS +
                REPS2D * (PB_NV50_2D_FILL_WORDS + PB_NV50_2D_BLIT_WORDS) + 64);
    pb_nv50_2d_operation(p, NV50_2D_OPERATION_SRCCOPY, 0);
    surf(p, 0, dst);
    if (src) surf(p, 1, src);
    for (i = 0; i < REPS2D; i++) {
        if (src) pb_nv50_2d_blit(p, 0, 0, W2D, H2D, 0, 0);
        else pb_nv50_2d_fill(p, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 0xff000000u | (i * 0x01030507u), 0, 0, W2D, H2D);
    }
}

static int measure_2d(struct gpu3d *g, const char *what, const struct nv50_bo *dst, const struct nv50_bo *src)
{
    u64 us[RUNS];
    double best, worst, bytes = (double)REPS2D * W2D * H2D * (src ? 8.0 : 4.0);
    u32 r;
    batch_2d(g, dst, src);
    if (bringup_kick_wait(g->core, &g->bc, 5000)) { printf("bw: %s: warm-up batch: no fence\n", what); return 1; }
    for (r = 0; r < RUNS; r++) {
        batch_2d(g, dst, src);
        if (timed_kick(g, &us[r])) { printf("bw: %s: no fence\n", what); return 1; }
    }
    best = secs_best(us, RUNS, &worst);
    printf("bw: 2D %-28s %6.2f GB/s  (%u x %ux%u BGRA8, %s B/pixel; %.2f ms, slowest of %u %.2f ms)\n", what,
           bytes / best / 1e9, REPS2D, W2D, H2D, src ? "8 = read + write" : "4 = write", best * 1e3, RUNS,
           worst * 1e3);
    return 0;
}

static int run_2d(struct gpu3d *g)
{
    struct nv50_core *c = g->core;
    struct nv50_bo *la = bo_gpu(c, (u64)W2D * H2D * 4, 0), *lb = bo_gpu(c, (u64)W2D * H2D * 4, 0);
    struct nv50_bo *ta = bo_gpu(c, (u64)W2D * H2D * 4, 0x70), *tb = bo_gpu(c, (u64)W2D * H2D * 4, 0x70);
    int r = 1;
    if (la && lb && ta && tb)
        r = measure_2d(g, "fill, pitch-linear", la, NULL) || measure_2d(g, "fill, block-linear 0x70", ta, NULL) ||
            measure_2d(g, "copy, pitch-linear", lb, la) || measure_2d(g, "copy, block-linear 0x70", tb, ta);
    if (la) nv50_bo_free(c, la->handle, 0, 0);
    if (lb) nv50_bo_free(c, lb->handle, 0, 0);
    if (ta) nv50_bo_free(c, ta->handle, 0, 0);
    if (tb) nv50_bo_free(c, tb->handle, 0, 0);
    return r;
}

/* --------------------------------------------------------- 3D */

struct q3d {
    struct gpu3d *g;
    struct sh_program vp, fp;
    struct sh_nv50_linkage lk;
    int apos, acol;
    u32 nattr;
    struct gpu3d_vertex v[4 * QUADS];
};

static int compile(const char *text, struct sh_program *p)
{
    u32 toks[1024], n;
    char err[200];
    struct sh_diag d;
    if (d3dasm(text, toks, 1024, &n, err, sizeof err)) { printf("bw: assembler: %s\n", err); return 1; }
    if (sh_compile_tokens(toks, n, SH_LEVEL_SM3, p, &d)) { printf("bw: compiler: %s\n", d.msg); return 1; }
    return 0;
}

static int attr_of(const struct sh_program *vp, u32 sem)
{
    u32 i;
    for (i = 0; i < vp->nv50.ninput; i++)
        if (vp->nv50.in[i].sem == sem && vp->nv50.in[i].sem_index == 0) return vp->nv50.in[i].hw;
    return -1;
}

static void blend(struct gpu3d *g, u32 on)
{
    struct pb *p = &g->bc.pb;
    pb_space(p, 16);
    pb_method1(p, S3D, NV50_3D_BLEND_ENABLE(0), on);
    pb_begin(p, S3D, NV50_3D_BLEND_EQUATION_RGB, 5);
    pb_push(p, NV50_3D_BLEND_EQUATION_RGB_FUNC_ADD);
    pb_push(p, on ? NV_G80_BLEND_FACTOR_SRC_ALPHA : NV_G80_BLEND_FACTOR_ONE);
    pb_push(p, on ? NV_G80_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : 0x4000u);   /* ZERO */
    pb_push(p, NV50_3D_BLEND_EQUATION_ALPHA_FUNC_ADD);
    pb_push(p, on ? NV_G80_BLEND_FACTOR_SRC_ALPHA : NV_G80_BLEND_FACTOR_ONE);
    pb_method1(p, S3D, NV50_3D_BLEND_FUNC_DST_ALPHA, on ? NV_G80_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : 0x4000u);
}

/* the quads as one QUADS primitive, all in the ring before the kick */
static void batch_3d(struct q3d *q, u32 nquads)
{
    pb_space(&q->g->bc.pb, nquads * 4 * (4 * q->nattr + 4) + 64);
    gpu3d_draw(q->g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_QUADS, q->v, 4 * nquads, q->nattr);
}

static int measure_3d(struct q3d *q, const char *what, u32 samples, u32 blending)
{
    struct gpu3d *g = q->g;
    static const float grey[4] = { 0.25f, 0.25f, 0.25f, 1 };
    u64 us[RUNS];
    double best, worst, px = (double)QUADS * W3D * H3D, bpp = (blending ? 8.0 : 4.0) * samples;
    u32 r;
    gpu3d_multisample(g, samples > 1);
    gpu3d_clear(g, grey);
    if (gpu3d_programs(g, &q->vp, &q->fp, &q->lk)) return 1;
    blend(g, blending);
    batch_3d(q, 4);
    if (bringup_kick_wait(g->core, &g->bc, 5000)) { printf("bw: 3D %s: warm-up batch: no fence\n", what); return 1; }
    for (r = 0; r < RUNS; r++) {
        batch_3d(q, QUADS);
        if (timed_kick(g, &us[r])) { printf("bw: 3D %s: no fence\n", what); return 1; }
    }
    blend(g, 0);
    best = secs_best(us, RUNS, &worst);
    printf("bw: 3D %ux %-24s %-11s %8.1f Mpixel/s %6.2f GB/s  (%u quads %ux%u BGRA8, %.0f B/pixel; %.2f ms, slowest "
           "%.2f ms)\n", samples, what, blending ? "alpha blend" : "no blend", px / best / 1e6, px * bpp / best / 1e9,
           QUADS, W3D, H3D, bpp, best * 1e3, worst * 1e3);
    return 0;
}

/* --------------------------------------------------------- 3D with Z (C4) */

static void depth(struct gpu3d *g, u32 test, u32 func, u32 write)
{
    struct pb *p = &g->bc.pb;
    pb_space(p, 8);
    pb_method1(p, S3D, NV50_3D_DEPTH_TEST_ENABLE, test);
    pb_method1(p, S3D, NV50_3D_DEPTH_TEST_FUNC, func);
    pb_method1(p, S3D, NV50_3D_DEPTH_WRITE_ENABLE, write);
}

/* the quads' z: quad i at z0 - i * dz */
static void quads_z(struct q3d *q, float z0, float dz)
{
    u32 i;
    for (i = 0; i < 4 * QUADS; i++) q->v[i].a[q->apos][2] = z0 - (float)(i / 4) * dz;
}

/* Z cases (docs/history/plans/fsaa-compression-plan.md C4), each after a
 * colour and depth clear that is waited for outside the timing:
 *   write   LESS with writes, every quad nearer than the last (all pass):
 *           Z read + Z write + colour write a sample
 *   pass    LESS, no writes, quads in front of the clear: Z read + colour
 *   reject  LESS, no writes, quads behind the clear (all fail): Z read only,
 *           the occlusion case */
static const char *const zcase[3] = { "Z write", "Z test pass", "Z test reject" };

static int measure_z(struct q3d *q, const char *what, u32 samples, u32 zbytes, u32 which)
{
    struct gpu3d *g = q->g;
    static const float grey[4] = { 0.25f, 0.25f, 0.25f, 1 };
    u64 us[RUNS];
    double best, worst, px = (double)QUADS * W3D * H3D, bpp;
    float clear_z = which == 2 ? 0.25f : 1.0f;
    u32 r;
    bpp = which == 0 ? (4.0 + 2.0 * zbytes) * samples : which == 1 ? (4.0 + zbytes) * samples : (double)zbytes * samples;
    if (which == 0) quads_z(q, 0.9f, 0.01f);
    else quads_z(q, 0.5f, 0.0f);
    gpu3d_multisample(g, samples > 1);
    if (gpu3d_programs(g, &q->vp, &q->fp, &q->lk)) return 1;
    for (r = 0; r <= RUNS; r++) {       /* run 0: the warm-up */
        g3d_clear(&g->bc.pb, G3D_CLEAR_COLOR | G3D_CLEAR_DEPTH | (zbytes == 8 ? G3D_CLEAR_STENCIL : 0), grey, clear_z, 0,
                  0, 0, W3D, H3D, W3D, H3D);
        depth(g, 1, NV50_3D_DEPTH_TEST_FUNC_LESS, which == 0);
        if (bringup_kick_wait(g->core, &g->bc, 5000)) { printf("bw: 3D %s: clear: no fence\n", what); return 1; }
        batch_3d(q, r ? QUADS : 4);
        if (r == 0) {
            if (bringup_kick_wait(g->core, &g->bc, 5000)) { printf("bw: 3D %s: warm-up batch: no fence\n", what); return 1; }
        } else if (timed_kick(g, &us[r - 1])) {
            printf("bw: 3D %s: no fence\n", what);
            return 1;
        }
    }
    depth(g, 1, NV50_3D_DEPTH_TEST_FUNC_ALWAYS, 1);
    best = secs_best(us, RUNS, &worst);
    printf("bw: 3D %ux %-40s %-13s %8.1f Mpixel/s %6.2f GB/s  (%.0f B/pixel uncompressed; %.2f ms, slowest %.2f ms)\n",
           samples, what, zcase[which], px / best / 1e6, px * bpp / best / 1e9, bpp, best * 1e3, worst * 1e3);
    return 0;
}

static int run_z(struct q3d *q)
{
    static const u32 levels[3] = { 1, 4, 8 };
    static const u32 modes[3] = { NV_G80_COMPRESSION_NONE, NV_G80_COMPRESSION_SINGLE, NV_G80_COMPRESSION_DOUBLE };
    struct gpu3d *g = q->g;
    struct nv50_core *c = g->core;
    u32 k, f, mo, w;
    int r = 0;
    for (k = 0; k < 3 && !r; k++)
        for (f = 0; f < 2 && !r; f++)
            for (mo = 0; mo < 3 && !r; mo++) {
                char what[64];
                const char *cname;
                if (f && modes[mo] == NV_G80_COMPRESSION_DOUBLE) continue;  /* Z32_S8_X24 DOUBLE traps (comp zeta) */
                c->comptag_zeta_try = modes[mo];
                g->rt_flags = levels[k] >= 4 ? NV50_BO_FLAG_COMPRESS : 0;   /* colour as the HAL has it (C5) */
                g->z_format = f ? NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT : 0;
                g->z_flags = modes[mo] ? NV50_BO_FLAG_COMPRESS : 0;
                r = gpu3d_targets_ms(g, 1, W3D, H3D, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, levels[k],
                                     GPU3D_TILED | GPU3D_ZETA);
                g->rt_flags = 0;
                g->z_format = 0;
                g->z_flags = 0;
                c->comptag_zeta_try = NV_G80_COMPRESSION_NONE;
                if (r) { printf("bw: 3D %ux Z targets: allocation FAILED\n", levels[k]); break; }
                cname = !modes[mo] ? "uncompressed" : !g->zeta->comp ? "COMPRESS refused/no cells" :
                        g->zeta->comp == NV_G80_COMPRESSION_DOUBLE ? "DOUBLE" : "SINGLE";
                snprintf(what, sizeof what, "kind %02x%s, Z kind %02x %s", g->rt[0]->memtype, g->rt[0]->comp ? " comp" : "",
                         g->zeta->memtype, cname);
                for (w = 0; w < 3 && !r; w++) r = measure_z(q, what, levels[k], f ? 8 : 4, w);
            }
    gpu3d_multisample(g, 0);
    gpu3d_targets_ms(g, 1, 16, 16, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, 1, GPU3D_TILED);   /* Z off again */
    return r;
}

static int run_3d(struct gpu3d *g, int only_z)
{
    static const char vs[] = "vs_1_1\n dcl_position v0\n dcl_color v1\n mov oPos, v0\n mov oD0, v1\n";
    static const char ps[] = "ps_1_1\n mov r0, v0\n";
    static const u32 levels[4] = { 1, 2, 4, 8 };
    static const float xy[4][2] = { { 0, 0 }, { W3D, 0 }, { W3D, H3D }, { 0, H3D } };
    struct q3d *q = (struct q3d *)calloc(1, sizeof *q);
    struct sh_diag d;
    u32 i, k, b;
    int r = 1;
    if (!q) return 1;
    q->g = g;
    if (compile(vs, &q->vp) || compile(ps, &q->fp)) goto out;
    if (sh_nv50_link(&q->vp, &q->fp, &q->lk, &d)) { printf("bw: link: %s\n", d.msg); goto out; }
    q->apos = attr_of(&q->vp, IR_SEM_POSITION);
    q->acol = attr_of(&q->vp, IR_SEM_COLOR);
    if (q->apos < 0 || q->acol < 0) { printf("bw: no position/colour input\n"); goto out; }
    q->nattr = (u32)(q->apos > q->acol ? q->apos : q->acol) + 1;
    for (i = 0; i < 4 * QUADS; i++) {
        float shade = (float)((i / 4) % 8) / 8.0f;
        q->v[i].a[q->apos][0] = xy[i % 4][0];
        q->v[i].a[q->apos][1] = xy[i % 4][1];
        q->v[i].a[q->apos][2] = 0.5f;
        q->v[i].a[q->apos][3] = 1.0f;
        q->v[i].a[q->acol][0] = shade;
        q->v[i].a[q->acol][1] = 0.5f;
        q->v[i].a[q->acol][2] = 1.0f - shade;
        q->v[i].a[q->acol][3] = 0.5f;
    }
    r = 0;
    if (only_z) goto z;
    /* 1x pitch-linear (the HAL's primary and back buffers), then the
     * block-linear kinds of every level as the HAL's shadows have them */
    if (gpu3d_targets_ms(g, 1, W3D, H3D, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, 1, 0)) { r = 1; goto out; }
    for (b = 0; b < 2 && !r; b++) r = measure_3d(q, "pitch-linear", 1, b);
    for (k = 0; k < 4 && !r; k++) {
        char what[40];
        if (gpu3d_targets_ms(g, 1, W3D, H3D, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, levels[k], GPU3D_TILED)) { r = 1; break; }
        snprintf(what, sizeof what, "kind %02x, uncompressed", nv50_ms_kind(0x70, 32, levels[k]));
        for (b = 0; b < 2 && !r; b++) r = measure_3d(q, what, levels[k], b);
    }
    /* C3 (docs/history/plans/fsaa-compression-plan.md): the same with
     * compression tags, 4x/8x on their own kinds, 1x/2x on kind 78 (envytools:
     * valid at MS1 and MS2, the only colour kind with compression below 4x) */
    for (k = 0; k < 4 && !r; k++) {
        char what[48];
        g->rt_flags = NV50_BO_FLAG_COMPRESS;
        g->rt_kind = levels[k] < 4 ? 0x78 : 0;
        r = gpu3d_targets_ms(g, 1, W3D, H3D, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, levels[k], GPU3D_TILED);
        g->rt_flags = 0;
        g->rt_kind = 0;
        if (r) break;
        snprintf(what, sizeof what, "kind %02x, %s", levels[k] < 4 ? 0x78 : nv50_ms_kind(0x70, 32, levels[k]),
                 g->rt[0]->comp ? "compressed" : "COMPRESS refused");
        for (b = 0; b < 2 && !r; b++) r = measure_3d(q, what, levels[k], b);
    }
    gpu3d_multisample(g, 0);
z:
    if (!r) r = run_z(q);
out:
    sh_program_free(&q->vp);
    sh_program_free(&q->fp);
    free(q);
    return r;
}

int gpu_bw(struct gpu3d *g, int argc, char **argv)
{
    struct nv50_clocks k;
    int r, only_z = argc > 1 && !strcmp(argv[1], "z");
    setvbuf(stdout, NULL, _IOLBF, 0);       /* a hang leaves every line before it on disk */
    nv50_clk_read(g->core, &k);
    printf("bw: clocks: core %u.%u MHz, shader %u.%u MHz, memory %u.%u MHz%s\n", k.core / 1000, (k.core % 1000) / 100,
           k.shader / 1000, (k.shader % 1000) / 100, k.memory / 1000, (k.memory % 1000) / 100,
           (k.flags & (NV50_CLKF_CORE | NV50_CLKF_SHADER | NV50_CLKF_MEMORY)) ==
                   (NV50_CLKF_CORE | NV50_CLKF_SHADER | NV50_CLKF_MEMORY) ? "" : " (not all decoded: see nv50tool clocks)");
    printf("bw: memory peak at this clock: %.2f GB/s (x 2 transfers x 32 bytes, 256-bit GDDR3 assumed)\n",
           (double)k.memory * 1e3 * 2.0 * 32.0 / 1e9);
    r = only_z ? 0 : run_2d(g);
    if (!r) r = run_3d(g, only_z);
    printf("bw: %s\n", r ? "FAILED (a batch did not finish: see the log above)" : "done (numbers only, nothing judged)");
    return r;
}
