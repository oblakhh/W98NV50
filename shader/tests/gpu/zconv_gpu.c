/* SPDX-License-Identifier: MIT */
/*
 * zconv_gpu.c - see zconv_gpu.h.
 *
 * The depth: W x H Z32_FLOAT values (kind 0x40, block-linear tile mode 0,
 * as the HAL allocates a Z buffer) put there by M2MF from a linear copy
 * in system memory, as the HAL's zeta_upload does, so no assumption about
 * the block-linear layout is made here. Its values: every v / 65535, the
 * float nearest every rounding edge (v + 0.5) / 65535 and the two floats
 * on each side of it, the specials (0, -0, 1 and its neighbours, 2,
 * 65535, infinities, NaNs, denormals, the largest float) and random bit
 * patterns for the rest.
 *
 * Each case binds the depth as texture 0 (TIC entry 0: COMPONENTS ZF32
 * as Mesa samples Z32_FLOAT, or R32 FLOAT on the same memory;
 * unnormalised coordinates, TWO_D_NO_MIPMAP; TSC 0 nearest, clamped),
 * draws one quad over the target with SH_POS_VP and the conversion
 * program, copies the target to system memory with M2MF (the HAL's way
 * out) and compares every pixel with zconv_to16 (hal32/d3d/zconv.h).
 *
 *   r16       R16_UNORM, block-linear (kind 0x70) in VRAM: the HAL's case
 *   r32tic    the same through an R32_FLOAT TIC on the depth's memory
 *   lin       R16_UNORM pitch-linear in VRAM
 *   sys       R16_UNORM pitch-linear in system memory (read by the CPU)
 *   rop       the depth cleared by the ROP inside a rectangle and sampled
 *             in the same batch (g3d_tex_flush between: GRAPH_SERIALIZE
 *             and the texture cache), as the HAL samples the frame's Z
 *
 * Timings (best of three batches, kick to fence, printed per pass):
 * the pass into each target kind, M2MF of the R16 result and of the raw
 * Z32_FLOAT (today's copy) into system memory, and pass + copy together.
 */
#include "zconv_gpu.h"
#include "g3d.h"
#include "pb_nv50.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "ir/ir.h"
#include "../../../hal32/d3d/zconv.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S3D NV50_SUBCH_3D
#define W 1600u
#define H 1200u
#define RUNS 3

struct zc {
    struct gpu3d *g;
    struct nv50_bo *zeta;           /* Z32_FLOAT, kind 0x40 */
    struct nv50_bo *zsrc;           /* its values, linear, system memory */
    struct nv50_bo *bl;             /* R16 target, block-linear kind 0x70 */
    struct nv50_bo *lin;            /* R16 target, pitch-linear VRAM */
    struct nv50_bo *sys;            /* R16 target or copy, pitch-linear system memory */
    float *z;                       /* the depths, W * H */
    u16 *want;                      /* zconv_to16 of them */
    u32 zpitch, pitch2, attr;
    struct sh_program vp, fp16;
    struct sh_nv50_linkage lk16;
};

static u32 rng = 2026;
static u32 rnd(void) { rng = rng * 1664525u + 1013904223u; return rng; }
static float fbits(u32 u) { float f; memcpy(&f, &u, 4); return f; }
static u32 ubits(float f) { u32 u; memcpy(&u, &f, 4); return u; }

static struct nv50_bo *zbo(struct nv50_core *c, u64 size, u32 domain, u32 kind, const char *what)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    struct nv50_bo *b;
    memset(&in, 0, sizeof in);
    in.size = size;
    in.align = 0x10000;
    in.domain = domain;
    in.memtype = kind;
    in.layout = kind ? NV50_BO_LAYOUT_BLOCK : NV50_BO_LAYOUT_PITCH;
    in.flags = NV50_BO_FLAG_CPU_MAP | (domain == NV50_BO_DOMAIN_SYSMEM ? NV50_BO_FLAG_CONTIG : 0);
    if (nv50_bo_alloc(c, &in, 0, &out) != NV50_OK || !(b = nv50_bo_lookup(c, out.handle)) || !b->cpu) {
        printf("zconv: %s (%llu bytes): allocation FAILED\n", what, (unsigned long long)size);
        return NULL;
    }
    return b;
}

static void bo_put(struct nv50_core *c, struct nv50_bo *b)
{
    if (b) nv50_bo_free(c, b->handle, 0, 0);
}

static void m1(struct gpu3d *g, u32 mthd, u32 v)
{
    pb_method1(&g->bc.pb, S3D, mthd, v);
}

static void land(const void *p, size_t n)
{
    volatile const u32 *q = (volatile const u32 *)p;
    if (n >= 4) (void)q[n / 4 - 1];
}

static void fill_depths(struct zc *z)
{
    static const u32 special[] = { 0x00000000u, 0x80000000u, 0x3f800000u, 0x3f800001u, 0x3f7fffffu, 0x40000000u,
                                   0x7f800000u, 0xff800000u, 0x7fc00000u, 0x7f800001u, 0xffc00000u, 0xffffffffu,
                                   0x7fbfffffu, 0x00000001u, 0x007fffffu, 0x80000001u, 0x807fffffu, 0x00800000u,
                                   0x37800000u, 0xbf800000u, 0x477fff00u, 0x477fff80u, 0x4f000000u, 0x7f7fffffu,
                                   0xff7fffffu, 0x33800000u, 0xb3800000u };
    u32 n = 0, v, k;
    for (v = 0; v <= 65535; v++) z->z[n++] = (float)v / 65535.0f;
    for (v = 0; v <= 65535; v++) {
        float e = ((float)v + 0.5f) / 65535.0f;
        z->z[n++] = e;
        z->z[n++] = nextafterf(e, 2.0f);
        z->z[n++] = nextafterf(e, -2.0f);
        z->z[n++] = nextafterf(nextafterf(e, 2.0f), 2.0f);
        z->z[n++] = nextafterf(nextafterf(e, -2.0f), -2.0f);
    }
    for (k = 0; k < sizeof special / sizeof special[0]; k++) z->z[n++] = fbits(special[k]);
    while (n < W * H) {
        u32 r = rnd();
        z->z[n++] = (r & 1) ? fbits(rnd()) : (float)(r >> 8) / (float)(1u << 24);     /* any bits, or in [0, 1) */
    }
    for (n = 0; n < W * H; n += W) zconv_to16(z->z + n, z->want + n, NULL, W);
}

/* the depth's values into the zeta (M2MF, linear system memory -> block-linear) */
static int upload_depth(struct zc *z)
{
    struct pb *p = &z->g->bc.pb;
    u32 y;
    for (y = 0; y < H; y++) memcpy((u8 *)z->zsrc->cpu + (size_t)y * z->zpitch, z->z + (size_t)y * W, W * 4);
    pb_space(p, PB_NV50_M2MF_RECT_WORDS);
    pb_nv50_m2mf_rect(p, z->zeta->gpu, 0, 0, z->zsrc->gpu, z->zpitch, 0, W, H, 4);
    return bringup_kick_wait(z->g->core, &z->g->bc, 5000);
}

/* TIC / TSC entry 0 for the depth, bound to fragment unit 0 */
static void bind_depth(struct zc *z, int r32)
{
    struct gpu3d *g = z->g;
    u32 tic[8], tsc[8];
    u64 a = z->zeta->gpu;
    tic[0] = (r32 ? NV_TIC_0_COMPONENTS_SIZES_R32 : NV_TIC_0_COMPONENTS_SIZES_ZF32) |
             NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_R_DATA_TYPE__SHIFT |
             (r32 ? NV_G80_TIC_TYPE_FLOAT : NV_G80_TIC_TYPE_UINT) << NV_TIC_0_G_DATA_TYPE__SHIFT |
             (r32 ? NV_G80_TIC_TYPE_FLOAT : NV_G80_TIC_TYPE_UINT) << NV_TIC_0_B_DATA_TYPE__SHIFT |
             (r32 ? NV_G80_TIC_TYPE_FLOAT : NV_G80_TIC_TYPE_UINT) << NV_TIC_0_A_DATA_TYPE__SHIFT |
             NV_G80_TIC_SOURCE_R << NV_TIC_0_X_SOURCE__SHIFT | NV_G80_TIC_SOURCE_R << NV_TIC_0_Y_SOURCE__SHIFT |
             NV_G80_TIC_SOURCE_R << NV_TIC_0_Z_SOURCE__SHIFT | NV_G80_TIC_SOURCE_ONE_FLOAT << NV_TIC_0_W_SOURCE__SHIFT;
    tic[1] = (u32)a;
    tic[2] = 0x00001000u | NV_TIC_2_BORDER_SOURCE_COLOR | NV_TIC_2_TEXTURE_TYPE_TWO_D_NO_MIPMAP |
             NV_TIC_2_LAYOUT_BLOCKLINEAR | ((u32)(a >> 32) & 0xff);     /* tile mode 0; no NORMALIZED_COORDS */
    tic[3] = 0x00300000u;
    tic[4] = 0x80000000u | W;
    tic[5] = H | 1u << 16;
    tic[6] = 0x03000000u;
    tic[7] = 0;
    tsc[0] = 0x00026000u | NV_G80_TSC_WRAP_CLAMP_TO_EDGE << NV_TSC_0_ADDRESS_U__SHIFT |
             NV_G80_TSC_WRAP_CLAMP_TO_EDGE << NV_TSC_0_ADDRESS_V__SHIFT |
             NV_G80_TSC_WRAP_CLAMP_TO_EDGE << NV_TSC_0_ADDRESS_P__SHIFT;
    tsc[1] = NV_TSC_1_MAG_FILTER_NEAREST | NV_TSC_1_MIN_FILTER_NEAREST | NV_TSC_1_MIP_FILTER_NONE;
    tsc[2] = tsc[3] = tsc[4] = tsc[5] = tsc[6] = tsc[7] = 0;
    memcpy(g->txc->cpu, tic, 32);
    memcpy((u8 *)g->txc->cpu + G3D_TSC_OFF, tsc, 32);
    land(g->txc->cpu, 32);
    land((u8 *)g->txc->cpu + G3D_TSC_OFF, 32);
    nv50_bar_flush(g->core);
    g3d_tex_flush(&g->bc.pb);
    g3d_tex_bind(&g->bc.pb, 2, 0, 0, 0);
}

/* the conversion's target: no zeta (a linear colour target with one is refused) */
static void target(struct zc *z, u64 addr, u32 tiled, u32 pitch, u32 fmt, u32 mask)
{
    struct g3d_rt rt;
    rt.addr = addr;
    rt.format = fmt;
    rt.tiled = tiled;
    rt.pitch = pitch;
    g3d_targets(&z->g->bc.pb, 1, &rt, W, H, 0, 0);
    g3d_zeta(&z->g->bc.pb, 0, 0, W, H, 0, 0);
    g3d_ms_mode(&z->g->bc.pb, NV50_3D_MULTISAMPLE_MODE_1X1);
    pb_space(&z->g->bc.pb, 4);
    m1(z->g, NV50_3D_COLOR_MASK(0), mask);
    m1(z->g, NV50_3D_BLEND_ENABLE(0), 0);
}

static void quad(struct zc *z)
{
    struct gpu3d_vertex v[4];
    static const float xy[4][2] = { { 0, 0 }, { W, 0 }, { W, H }, { 0, H } };
    u32 i;
    memset(v, 0, sizeof v);
    for (i = 0; i < 4; i++) {
        v[i].a[z->attr][0] = xy[i][0];
        v[i].a[z->attr][1] = xy[i][1];
        v[i].a[z->attr][2] = 0.5f;
        v[i].a[z->attr][3] = 1.0f;
    }
    gpu3d_draw(z->g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_QUADS, v, 4, z->attr + 1);
}

static void serialize(struct zc *z)
{
    pb_space(&z->g->bc.pb, 2);
    m1(z->g, NV50_3D_GRAPH_SERIALIZE, 0);
}

static void copy_out(struct zc *z, u64 src, u32 src_pitch, u32 cpp)
{
    pb_space(&z->g->bc.pb, PB_NV50_M2MF_RECT_WORDS);
    pb_nv50_m2mf_rect(&z->g->bc.pb, z->sys->gpu, z->pitch2, 0, src, src_pitch, 0, W, H, cpp);
}

/* the system-memory copy against want (inside the rectangle: rwant) */
static u32 compare(struct zc *z, const char *what, const u32 *rect, u16 rwant)
{
    u32 x, y, bad = 0, shown = 0;
    for (y = 0; y < H; y++) {
        const u16 *row = (const u16 *)((const u8 *)z->sys->cpu + (size_t)y * z->pitch2);
        for (x = 0; x < W; x++) {
            u16 want = z->want[y * W + x], got = row[x];
            if (rect && x >= rect[0] && y >= rect[1] && x < rect[2] && y < rect[3]) want = rwant;
            if (got != want) {
                bad++;
                if (shown++ < 8)
                    printf("zconv: %s: (%u, %u) z %08x (%.9g): %04x, the CPU %04x\n", what, x, y,
                           ubits(z->z[y * W + x]), z->z[y * W + x], got, want);
            }
        }
    }
    printf("zconv: %-8s %u of %u pixels differ from zconv.h%s\n", what, bad, W * H, bad ? "  FAIL" : "");
    return bad;
}

static int programs(struct zc *z)
{
    return gpu3d_programs(z->g, &z->vp, &z->fp16, &z->lk16);
}

/* one correctness case: 0 = ok */
static int run_case(struct zc *z, const char *what, int r32, int where)
{
    struct gpu3d *g = z->g;
    memset(z->sys->cpu, 0xA5, (size_t)z->pitch2 * H);
    if (programs(z)) return 1;
    bind_depth(z, r32);
    if (where == 0) target(z, z->bl->gpu, 1, 0, NV_G80_SURFACE_FORMAT_R16_UNORM, 0x0001u);
    else if (where == 1) target(z, z->lin->gpu, 0, z->pitch2, NV_G80_SURFACE_FORMAT_R16_UNORM, 0x0001u);
    else target(z, z->sys->gpu, 0, z->pitch2, NV_G80_SURFACE_FORMAT_R16_UNORM, 0x0001u);
    quad(z);
    serialize(z);
    if (where == 0) copy_out(z, z->bl->gpu, 0, 2);
    else if (where == 1) copy_out(z, z->lin->gpu, z->pitch2, 2);
    if (bringup_kick_wait(g->core, &g->bc, 5000)) { printf("zconv: %s: no fence  FAIL\n", what); return 1; }
    return compare(z, what, NULL, 0) != 0;
}

/* the ROP's depth: a clear inside a rectangle with the zeta bound, then
 * in the same batch the conversion of the whole buffer */
static int run_rop(struct zc *z)
{
    struct gpu3d *g = z->g;
    struct g3d_rt rt;
    static const u32 rect[4] = { 100, 64, 333, 211 };
    static const float none[4] = { 0, 0, 0, 0 };
    const float zc = 0.123456789f;
    u16 want;
    zconv_to16(&zc, &want, NULL, 1);
    memset(z->sys->cpu, 0xA5, (size_t)z->pitch2 * H);
    if (programs(z)) return 1;
    rt.addr = z->bl->gpu;
    rt.format = NV_G80_SURFACE_FORMAT_R16_UNORM;
    rt.tiled = 1;
    rt.pitch = 0;
    g3d_targets(&g->bc.pb, 1, &rt, W, H, 0, 0);
    g3d_zeta(&g->bc.pb, z->zeta->gpu, NV_G80_ZETA_FORMAT_Z32_FLOAT, W, H, 0, 0);
    g3d_clear(&g->bc.pb, G3D_CLEAR_DEPTH, none, zc, 0, rect[0], rect[1], rect[2], rect[3], W, H);
    bind_depth(z, 0);                   /* g3d_tex_flush: GRAPH_SERIALIZE, the texture cache */
    target(z, z->bl->gpu, 1, 0, NV_G80_SURFACE_FORMAT_R16_UNORM, 0x0001u);
    quad(z);
    serialize(z);
    copy_out(z, z->bl->gpu, 0, 2);
    if (bringup_kick_wait(g->core, &g->bc, 5000)) { printf("zconv: rop: no fence  FAIL\n"); return 1; }
    return compare(z, "rop", rect, want) != 0;
}

/* ------------------------------------------------------------ timings */

static int timed(struct gpu3d *g, u64 *us)
{
    u64 t0 = os_time_us();
    if (bringup_kick_wait(g->core, &g->bc, 5000)) return 1;
    *us = os_time_us() - t0;
    return 0;
}

enum { T_PASS_BL, T_PASS_LIN, T_PASS_SYS, T_COPY_R16, T_COPY_Z32, T_COPY_LIN, T_PASS_COPY, T_PASS_R32, T_OVERLAP, T_COUNT };
static const char *const tname[T_COUNT] = {
    "pass into R16 block-linear VRAM", "pass into R16 pitch-linear VRAM", "pass into R16 pitch-linear sysmem",
    "M2MF R16 block-linear VRAM -> sysmem", "M2MF Z32F block-linear VRAM -> sysmem (before)",
    "M2MF R16 pitch-linear VRAM -> sysmem", "pass block-linear + M2MF -> sysmem",
    "pass into R16 block-linear, R32 TIC", "pass + unrelated M2MF, no serialize" };

static void emit_timed(struct zc *z, u32 t, u32 reps)
{
    u32 i;
    for (i = 0; i < reps; i++) {
        switch (t) {
        case T_PASS_BL: case T_PASS_LIN: case T_PASS_SYS: case T_PASS_COPY: case T_PASS_R32: case T_OVERLAP:
            if (i == 0) {
                if (t == T_PASS_LIN) target(z, z->lin->gpu, 0, z->pitch2, NV_G80_SURFACE_FORMAT_R16_UNORM, 1);
                else if (t == T_PASS_SYS) target(z, z->sys->gpu, 0, z->pitch2, NV_G80_SURFACE_FORMAT_R16_UNORM, 1);
                else target(z, z->bl->gpu, 1, 0, NV_G80_SURFACE_FORMAT_R16_UNORM, 1);
            }
            g3d_tex_flush(&z->g->bc.pb);
            quad(z);
            if (t == T_PASS_COPY) {
                serialize(z);
                copy_out(z, z->bl->gpu, 0, 2);
            }
            if (t == T_OVERLAP) copy_out(z, z->lin->gpu, z->pitch2, 2);
            break;
        case T_COPY_R16: copy_out(z, z->bl->gpu, 0, 2); break;
        case T_COPY_LIN: copy_out(z, z->lin->gpu, z->pitch2, 2); break;
        case T_COPY_Z32:
            pb_space(&z->g->bc.pb, PB_NV50_M2MF_RECT_WORDS);
            pb_nv50_m2mf_rect(&z->g->bc.pb, z->zsrc->gpu, z->zpitch, 0, z->zeta->gpu, 0, 0, W, H, 4);
            break;
        }
    }
}

static int timings(struct zc *z)
{
    static const u32 reps[T_COUNT] = { 8, 2, 2, 4, 2, 4, 4, 8, 4 };
    u32 t, r;
    if (programs(z)) return 1;
    bind_depth(z, 0);
    for (t = 0; t < T_COUNT; t++) {
        u64 us[RUNS], best = ~0ull, worst = 0;
        if (t == T_PASS_R32) bind_depth(z, 1);
        if (t == T_OVERLAP) bind_depth(z, 0);
        emit_timed(z, t, 1);            /* warm-up */
        if (bringup_kick_wait(z->g->core, &z->g->bc, 5000)) { printf("zconv: %s: no fence\n", tname[t]); return 1; }
        for (r = 0; r < RUNS; r++) {
            emit_timed(z, t, reps[t]);
            if (timed(z->g, &us[r])) { printf("zconv: %s: no fence\n", tname[t]); return 1; }
            if (us[r] < best) best = us[r];
            if (us[r] > worst) worst = us[r];
        }
        {
            double each = (double)best / reps[t], bytes = (t == T_COPY_Z32 ? 4.0 : 2.0) * W * H;
            printf("zconv: time %-48s %7.3f ms each (%ux%u%s; %u a batch, slowest batch %.2f ms)", tname[t], each / 1e3,
                   W, H, "", reps[t], (double)worst / 1e3);
            if (t >= T_COPY_R16 && t <= T_COPY_LIN) printf(", %.2f GB/s", bytes / (each * 1e3));
            if (t <= T_PASS_SYS || t == T_PASS_R32) printf(", %.0f Mpixel/s", (double)W * H / each);
            printf("\n");
        }
    }
    return 0;
}

int gpu_zconv(struct gpu3d *g, int argc, char **argv)
{
    struct nv50_core *c = g->core;
    struct zc *z = (struct zc *)calloc(1, sizeof *z);
    struct sh_diag d;
    int fails = 0, only_time = argc > 1 && !strcmp(argv[1], "time"), only_check = argc > 1 && !strcmp(argv[1], "check");
    if (!z) return 1;
    z->g = g;
    z->zpitch = (W * 4 + 63) & ~63u;
    z->pitch2 = (W * 2 + 63) & ~63u;
    z->z = (float *)malloc(sizeof(float) * W * H);
    z->want = (u16 *)malloc(sizeof(u16) * W * H);
    if (!z->z || !z->want) { fails = 1; goto out; }
    if (sh_compile_internal(SH_INT_POS_VP, &z->vp, &d) || sh_compile_internal(SH_INT_ZCONV16_FP, &z->fp16, &d) ||
        sh_nv50_link(&z->vp, &z->fp16, &z->lk16, &d)) {
        printf("zconv: programs: %s  FAIL\n", d.msg);
        fails = 1;
        goto out;
    }
    z->attr = z->vp.nv50.in[0].hw;
    if (!(z->zeta = zbo(c, (u64)z->zpitch * ((H + 3) & ~3u), NV50_BO_DOMAIN_VRAM, NV_G80_STORAGE_TYPE_Z32_MS1, "zeta")) ||
        !(z->zsrc = zbo(c, (u64)z->zpitch * H, NV50_BO_DOMAIN_SYSMEM, 0, "depth values")) ||
        !(z->bl = zbo(c, (u64)z->pitch2 * ((H + 3) & ~3u), NV50_BO_DOMAIN_VRAM, NV_G80_STORAGE_TYPE_BLOCKLINEAR, "R16 block-linear")) ||
        !(z->lin = zbo(c, (u64)z->pitch2 * H, NV50_BO_DOMAIN_VRAM, 0, "R16 linear")) ||
        !(z->sys = zbo(c, (u64)z->pitch2 * H, NV50_BO_DOMAIN_SYSMEM, 0, "R16 system memory"))) {
        fails = 1;
        goto out;
    }
    printf("zconv: %ux%u, zeta kind %02x at %010llx, R16 kind %02x, programs %u + %u instructions\n", W, H,
           z->zeta->memtype, (unsigned long long)z->zeta->gpu, z->bl->memtype, z->vp.nv50.instructions,
           z->fp16.nv50.instructions);
    fill_depths(z);
    if (upload_depth(z)) { printf("zconv: depth upload: no fence  FAIL\n"); fails = 1; goto out; }
    if (!only_time) {
        fails += run_case(z, "r16", 0, 0);
        fails += run_case(z, "r32tic", 1, 0);
        fails += run_case(z, "lin", 0, 1);
        fails += run_case(z, "sys", 0, 2);
        fails += run_rop(z);
        if (upload_depth(z)) { printf("zconv: depth upload: no fence  FAIL\n"); fails++; goto out; }
    }
    if (!only_check && timings(z)) fails++;
    printf("zconv: %s\n", fails ? "FAILED" : "all cases match zconv.h");
out:
    bo_put(c, z->zeta);
    bo_put(c, z->zsrc);
    bo_put(c, z->bl);
    bo_put(c, z->lin);
    bo_put(c, z->sys);
    sh_program_free(&z->vp);
    sh_program_free(&z->fp16);
    free(z->z);
    free(z->want);
    free(z);
    return fails != 0;
}
