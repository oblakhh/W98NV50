/* SPDX-License-Identifier: MIT */
/*
 * gdepth.c - gl-gpu gdepth: depth textures and the depth compare on the
 * card, before gl/ uses them (docs/history/plans/gl14-plan.md WP3, measurements
 * H4 and H5). No GL here: the probe drives pushbuf/ (g3d_tex.h's
 * G3D_TF_Z32F level, its TIC and the TSC's compare, pb_nv50.h's 2D
 * surfaces and M2MF) on the shader runner's small 3D driver
 * (shader/tests/gpu/gpu3d.c), with pixel programs built as IR and compiled
 * by the backend, and judges every pixel with the CPU interpreter
 * (shader/interp: sh_interp_run on the same IR, the texture as an
 * sh_texture with depth_mode, compare and the card's 8-bit filter
 * weights).
 *
 * Each case is one pixel of a 128 x 128 RGBA32F target: a quad over that
 * pixel whose texture coordinate (s, t, r, 1) is the same at its four
 * vertices (exact at w = 1: part `coords` checks it), r the reference of
 * a TEX with IR_INSTF_TEX_SHADOW. The texture: 16 x 16 depths written by
 * M2MF into a block-linear level (g3d_tex_level, four bytes a texel), one
 * image in [0, 1] (what GL's depth textures hold: 0, 1, 1/2, 1/3, the
 * float below 1, 2^-24, 1e-30, the rest random) and one of values outside
 * it (-0, denormals, -1/4, 5/4, 2, 100, the infinities, a NaN).
 *
 *   coords    the coordinates arrive exactly (a program writing them)
 *   nearest   NEAREST, GL_LEQUAL and GL_GEQUAL, every texel at its centre
 *             against the reference d, the floats beside d, 0, 1 and a
 *             random one, on the storages: R32_FLOAT in kind 0x70
 *             (G3D_TF_Z32F, gl/'s textures), ZF32 in kind 0x40 (a Z
 *             buffer's), R32_FLOAT pitch-linear (the shader runner's), all
 *             judged; ZF32 in kind 0x70 and pitch-linear, which trap and
 *             sample 0, reported with the traps counted
 *   swizzle   the depth modes as TIC swizzles (R R R ONE_FLOAT luminance,
 *             R R R R intensity, ZERO ZERO ZERO R alpha) with and without
 *             the compare
 *   funcs     the TSC's other functions (LESS, EQUAL, GREATER, NOTEQUAL)
 *   linear    LINEAR between texels, references below, at, between and
 *             above the four depths: the card's weighting against the
 *             interpreter's (each texel compared, then the 8-bit weights);
 *             the counts of two other models are printed
 *   border    GL_CLAMP_TO_BORDER, NEAREST and LINEAR, each depth mode: the
 *             border colour's component at the first output channel that
 *             reads R is the border depth (x under luminance and
 *             intensity, w under alpha)
 *   clamp     references outside [0, 1], and texels outside it, with a
 *             program that passes r as it is and with the program's
 *             saturate (D11): judged against the interpreter (no clamp,
 *             denormals as 0), where r arrives as a number under the
 *             saturate; the counts of four clamp models are printed
 *   off       a reference argument with no compare in the TSC
 *   1d        a 64 x 1 level as gl/ stores a 1D texture, the 1D lookup's
 *             (s, 0, ref)
 *   level     the compare on level 1 of a chain (the TSC's LOD clamp)
 *   copy      H5: the 2D engine's copy of a Z32_S8_X24_FLOAT buffer (kind
 *             0x60) taken as RG32_FLOAT into an R32_FLOAT level, whole and
 *             a rectangle at odd offsets, against what M2MF reads from the
 *             buffer, bit for bit, for depths the 3D engine wrote and for
 *             elements M2MF wrote; the copied level sampled with the
 *             compare; the same from a Z32_FLOAT buffer (kind 0x40)
 *
 * Arguments (after `gdepth`): part=<name> runs one part.
 * Output as gl-gpu's: "gl-gpu: ok   gdepth ..." / "gl-gpu: FAIL gdepth
 * ..." and "gl-gpu: info gdepth ..." lines.
 */
#include "gdepth.h"
#include "gpu3d.h"
#include "g3d.h"
#include "g3d_tex.h"
#include "pb_nv50.h"
#include "ir/ir.h"
#include "interp/interp.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RT_W 128u
#define RT_H 128u
#define RT_N (RT_W * RT_H)
#define TW 16u
#define TH 16u
#define T1W 64u
#define STAGE_SIZE (8u << 20)
#define MAXC 65536u

#define GL_NEVER    0x0200u
#define GL_LESS     0x0201u
#define GL_EQUAL    0x0202u
#define GL_LEQUAL   0x0203u
#define GL_GREATER  0x0204u
#define GL_NOTEQUAL 0x0205u
#define GL_GEQUAL   0x0206u

static struct nv50_core *core;
static struct gpu3d g;
static struct nv50_bo *stage;
static unsigned *checks, *fails;
static u32 gr0;
static int lost;
static u32 rng = 0x2026u;

static u32 rnd(void) { rng = rng * 1664525u + 1013904223u; return rng; }
static float rnd01(void) { return (float)(rnd() >> 8) / 16777215.0f; }
static float fbits(u32 u) { float f; memcpy(&f, &u, 4); return f; }
static u32 ubits(float f) { u32 u; memcpy(&u, &f, 4); return u; }
/* a denormal as the G92's float operations take it: 0 of its sign */
static float ftz(float f)
{
    u32 u = ubits(f);
    return (u & 0x7f800000u) == 0 ? fbits(u & 0x80000000u) : f;
}
/* a vertex attribute as the pixel program receives it: a denormal as 0
 * (shader/backend/nv50/design.md 5), an infinity as NaN (interpolating a constant
 * inf, docs/hw/3d.md "Coordinates") */
static float arrive(float f)
{
    f = ftz(f);
    return isinf(f) ? fbits(0x7fc00000u) : f;
}

static void say(int ok, const char *what)
{
    (*checks)++;
    if (!ok) (*fails)++;
    printf("gl-gpu: %s %s\n", ok ? "ok  " : "FAIL", what);
    fflush(stdout);
}

static u32 gr_errors(void)
{
    u32 n;
    if (!core->have_irq) nv50_intr(core);
    n = core->gr_intrs - gr0;
    gr0 = core->gr_intrs;
    return n;
}

static int finish(void)
{
    nv50_bar_flush(core);
    if (lost || gpu3d_finish(&g, 2000)) {       /* nv50_fence_wait dumps PGRAPH and PFIFO (rule 7) */
        lost = 1;
        return 1;
    }
    return 0;
}

static void land(const void *p, size_t n)
{
    volatile const u8 *q = (volatile const u8 *)p;
    if (n) (void)q[n - 1];
}

static void serialize(void)
{
    pb_space(&g.bc.pb, 2);
    pb_method1(&g.bc.pb, NV50_SUBCH_3D, NV50_3D_GRAPH_SERIALIZE, 0);
}

/* ------------------------------------------------------------ programs */

enum { FP_PLAIN, FP_SHADOW, FP_SHADOW_1D, FP_SHADOW_SAT, FP_COORD, FP_COUNT };
static const char *const fp_name[FP_COUNT] = { "plain", "shadow", "shadow-1d", "shadow-sat", "coord" };
static struct sh_ir_module fpm[FP_COUNT];
static s32 fp_in[FP_COUNT], fp_out[FP_COUNT];
static struct sh_program vp, fp[FP_COUNT];
static struct sh_nv50_linkage lk[FP_COUNT];
static u32 hw_pos, hw_tex, nattr;
static int cur_fp = -1;

static int build_fp(u32 k)
{
    struct sh_ir_module *m = &fpm[k];
    struct sh_diag dg;
    struct ir_inst *in;
    s32 tmp, a, o;
    if (ir_module_init(m, SH_STAGE_PIXEL)) return 1;
    tmp = ir_new_temp(m);
    a = ir_input_slot(m, IR_SEM_TEXCOORD, 0);
    o = ir_output_slot(m, IR_SEM_COLOR, 0);
    fp_in[k] = a;
    fp_out[k] = o;
    if (k == FP_COORD) {
        in = ir_emit(m, IR_OP_MOV);
        in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 15);
        in->src[0] = ir_src_reg(IR_FILE_INPUT, a);
    } else {
        struct ir_src c = ir_src_reg(IR_FILE_INPUT, a);
        u32 target = k == FP_SHADOW_1D ? IR_TEX_1D : IR_TEX_2D;
        if (k == FP_SHADOW_SAT) {
            /* D11: the reference saturated by the program before the fetch */
            s32 r = ir_new_temp(m);
            in = ir_emit(m, IR_OP_MOV);
            in->dst = ir_dst_reg(IR_FILE_TEMP, r, IR_MASK_X | IR_MASK_Y);
            in->src[0] = c;
            in = ir_emit(m, IR_OP_MOV);
            in->dst = ir_dst_reg(IR_FILE_TEMP, r, IR_MASK_Z);
            in->dst.sat = 1;
            in->src[0] = c;
            c = ir_src_reg(IR_FILE_TEMP, r);
        }
        m->sampler_target[0] = (u8)target;
        m->sampler_mask = 1;
        in = ir_emit(m, IR_OP_TEX);
        in->dst = ir_dst_reg(IR_FILE_TEMP, tmp, 15);
        in->src[0] = c;
        in->sampler = 0;
        in->tex_target = (u8)target;
        if (k != FP_PLAIN) in->flags |= IR_INSTF_TEX_SHADOW;
        in = ir_emit(m, IR_OP_MOV);
        in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 15);
        in->src[0] = ir_src_reg(IR_FILE_TEMP, tmp);
    }
    ir_compute_usage(m);
    if (ir_validate(m, &dg) || sh_nv50_compile(m, &fp[k], &dg)) {
        printf("gl-gpu: gdepth: pixel program %s: %s\n", fp_name[k], dg.msg);
        return 1;
    }
    if (sh_nv50_link(&vp, &fp[k], &lk[k], &dg)) {
        printf("gl-gpu: gdepth: link %s: %s\n", fp_name[k], dg.msg);
        return 1;
    }
    return 0;
}

static int programs(void)
{
    struct sh_ir_module m;
    struct sh_diag dg;
    struct ir_inst *in;
    s32 a, b, o;
    u32 i, k;
    int r;
    if (ir_module_init(&m, SH_STAGE_VERTEX)) return 1;
    a = ir_input_slot(&m, IR_SEM_POSITION, 0);
    b = ir_input_slot(&m, IR_SEM_TEXCOORD, 0);
    o = ir_output_slot(&m, IR_SEM_POSITION, 0);
    in = ir_emit(&m, IR_OP_MOV);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 15);
    in->src[0] = ir_src_reg(IR_FILE_INPUT, a);
    o = ir_output_slot(&m, IR_SEM_TEXCOORD, 0);
    in = ir_emit(&m, IR_OP_MOV);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 15);
    in->src[0] = ir_src_reg(IR_FILE_INPUT, b);
    ir_compute_usage(&m);
    r = ir_validate(&m, &dg) || sh_nv50_compile(&m, &vp, &dg);
    if (r) { ir_module_fini(&m); printf("gl-gpu: gdepth: vertex program: %s\n", dg.msg); return 1; }
    hw_pos = hw_tex = 0xff;
    for (i = 0; i < vp.nv50.ninput; i++) {
        if ((s32)vp.nv50.in[i].ir_slot == a) hw_pos = vp.nv50.in[i].hw;
        if ((s32)vp.nv50.in[i].ir_slot == b) hw_tex = vp.nv50.in[i].hw;
    }
    ir_module_fini(&m);
    if (hw_pos != 0 || hw_tex >= GPU3D_MAX_ATTR) { printf("gl-gpu: gdepth: vertex inputs at %u, %u\n", hw_pos, hw_tex); return 1; }
    nattr = hw_tex + 1;
    for (k = 0; k < FP_COUNT; k++)
        if (build_fp(k)) return 1;
    {
        /* the shadow lookup's words: argc 3 (s, t, ref), the 1D one's (s, 0, ref) */
        u32 w;
        for (w = 0; w + 1 < fp[FP_SHADOW].code_words; w += 2)
            if ((fp[FP_SHADOW].code[w] & 0xf0000003u) == 0xf0000001u && (fp[FP_SHADOW].code[w + 1] & 0xe0000000u) == 0)
                printf("gl-gpu: info gdepth: the shadow TEX %08x %08x: %u arguments\n", (unsigned)fp[FP_SHADOW].code[w],
                       (unsigned)fp[FP_SHADOW].code[w + 1], (unsigned)(((fp[FP_SHADOW].code[w] >> 22) & 3u) + 1u));
    }
    return 0;
}

static int use_fp(int k)
{
    if (cur_fp == k) return 0;
    if (gpu3d_programs(&g, &vp, &fp[k], &lk[k])) return 1;
    cur_fp = k;
    return 0;
}

/* ------------------------------------------------------------ textures */

/* the storages: gl/'s (G3D_TF_Z32F: the R32 TIC in kind 0x70), a Z
 * buffer's (the ZF32 TIC in kind 0x40), the R32 TIC pitch-linear (the
 * shader runner's), and the ZF32 TIC on the colour kinds (which trap) */
enum { S_R70, S_Z40, S_RPITCH, S_Z70, S_ZPITCH, S_COUNT };
static const char *const st_name[S_COUNT] = { "r32f/kind70", "zf32/kind40", "r32f/pitch", "zf32/kind70", "zf32/pitch" };
static const u32 st_kind[S_COUNT] = { NV_G80_STORAGE_TYPE_BLOCKLINEAR, NV_G80_STORAGE_TYPE_Z32_MS1, 0,
                                      NV_G80_STORAGE_TYPE_BLOCKLINEAR, 0 };
static int st_r32(u32 st) { return st == S_R70 || st == S_RPITCH; }
static int st_pitch(u32 st) { return st == S_RPITCH || st == S_ZPITCH; }

enum { SW_L, SW_I, SW_A, SW_COUNT };
static const char *const sw_name[SW_COUNT] = { "luminance", "intensity", "alpha" };
static const u32 sw_mode[SW_COUNT] = { SH_DEPTH_LUMINANCE, SH_DEPTH_INTENSITY, SH_DEPTH_ALPHA };

struct dtex {
    u32 st;                         /* S_* */
    u32 w, h, nlvl;
    struct nv50_bo *bo;
    struct g3d_tex_level lv[2];
    u32 pitch;                      /* a pitch-linear storage */
    float *d[2];                    /* each level's depths */
    float *rgba[2];                 /* the interpreter's texels: x the depth */
};

static struct nv50_bo *bo_of(u64 size, u32 kind)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    struct nv50_bo *b;
    memset(&in, 0, sizeof in);
    in.size = (size + 0xffffu) & ~0xffffull;
    in.align = 0x10000;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.memtype = kind;
    in.layout = kind ? NV50_BO_LAYOUT_BLOCK : NV50_BO_LAYOUT_PITCH;
    in.flags = NV50_BO_FLAG_CPU_MAP;
    if (nv50_bo_alloc(core, &in, 0, &out) != NV50_OK || !(b = nv50_bo_lookup(core, out.handle))) return NULL;
    if (!b->cpu) {
        nv50_bo_free(core, out.handle, 0, 0);
        return NULL;
    }
    return b;
}

static void tex_free(struct dtex *t)
{
    u32 l;
    if (t->bo) nv50_bo_free(core, t->bo->handle, 0, 0);
    for (l = 0; l < 2; l++) {
        free(t->d[l]);
        free(t->rgba[l]);
    }
    memset(t, 0, sizeof *t);
}

/* the image in [0, 1] (img 0) or outside it (img 1) */
static void fill(float *d, u32 n, int img, u32 salt)
{
    static const u32 in01[] = { 0x00000000u, 0x3f800000u, 0x3f000000u, 0x3eaaaaabu, 0x3f7fffffu, 0x33800000u,
                                0x0da24260u, 0x3e800001u, 0x3f7ffffeu, 0x00800000u };
    static const u32 out01[] = { 0x80000000u, 0x00000001u, 0x007fffffu, 0x80000001u, 0xbe800000u, 0x3fa00000u,
                                 0x40000000u, 0x42c80000u, 0x7f800000u, 0xff800000u, 0x7fc00000u, 0xbf800000u,
                                 0x3f800001u };
    u32 i;
    rng ^= salt;
    for (i = 0; i < n; i++) d[i] = img ? -0.5f + 2.0f * rnd01() : rnd01();
    if (!img)
        for (i = 0; i < NV_ARRAY_SIZE(in01) && i < n; i++) d[(i * 37u) % n] = fbits(in01[i]);
    else
        for (i = 0; i < NV_ARRAY_SIZE(out01) && i < n; i++) d[(i * 37u) % n] = fbits(out01[i]);
}

/* the level's depths into the storage: M2MF from a linear copy (block-linear) or the CPU (pitch) */
static int tex_upload(struct dtex *t, u32 l)
{
    u32 w = t->lv[l].bx, h = t->lv[l].by, y, x, sp = (w * 4 + 63) & ~63u;
    u32 k;
    for (k = 0; k < w * h; k++) {
        t->rgba[l][4 * k] = t->d[l][k];
        t->rgba[l][4 * k + 1] = t->rgba[l][4 * k + 2] = t->rgba[l][4 * k + 3] = 0.0f;
    }
    if (st_pitch(t->st)) {
        for (y = 0; y < h; y++) memcpy((u8 *)t->bo->cpu + (size_t)y * t->pitch, t->d[l] + y * w, w * 4);
        land((u8 *)t->bo->cpu + (size_t)(h - 1) * t->pitch, w * 4);
        nv50_bar_flush(core);
        return 0;
    }
    for (y = 0; y < h; y++) memcpy((u8 *)stage->cpu + (size_t)y * sp, t->d[l] + y * w, w * 4);
    land((u8 *)stage->cpu + (size_t)(h - 1) * sp, w * 4);
    nv50_bar_flush(core);
    pb_space(&g.bc.pb, PB_NV50_M2MF_RECT_WORDS);
    pb_nv50_m2mf_rect(&g.bc.pb, t->bo->gpu + t->lv[l].offset, 0, t->lv[l].tile_mode, stage->gpu, sp, 0, w, h, 4);
    if (finish()) return 1;
    (void)x;
    return 0;
}

static int tex_make(struct dtex *t, u32 st, u32 w, u32 h, u32 nlvl, int img)
{
    const struct g3d_tex_fmt *f = &g3d_tex_fmts[G3D_TF_Z32F];
    u32 l, size;
    memset(t, 0, sizeof *t);
    t->st = st;
    t->w = w;
    t->h = h;
    t->nlvl = nlvl;
    for (l = 0; l < nlvl; l++) g3d_tex_level(f, w, h, l, &t->lv[l]);
    if (st_pitch(st)) {
        t->pitch = (w * 4 + 63) & ~63u;
        size = t->pitch * h;
    } else {
        size = g3d_tex_size(f, w, h, nlvl, 1);
    }
    if (!(t->bo = bo_of(size, st_kind[st]))) return 1;
    for (l = 0; l < nlvl; l++) {
        u32 n = t->lv[l].bx * t->lv[l].by;
        if (!(t->d[l] = (float *)malloc(n * 4)) || !(t->rgba[l] = (float *)malloc(n * 16))) return 1;
        fill(t->d[l], n, img, 0x51u * (l + 1) + (u32)img);
        if (tex_upload(t, l)) return 1;
    }
    return 0;
}

/* the M2MF level against its depths through the CPU mapping (the layout of
 * g3d_tex_level; kind 0x70 and 0x40 alike) */
static u32 tex_raw_bad(const struct dtex *t, u32 l)
{
    u32 x, y, bad = 0;
    if (st_pitch(t->st)) return 0;
    for (y = 0; y < t->lv[l].by; y++)
        for (x = 0; x < t->lv[l].bx; x++) {
            u32 v;
            memcpy(&v, (const u8 *)t->bo->cpu + t->lv[l].offset + g3d_tex_block_off(&t->lv[l], 4, x, y, 0), 4);
            if (v != ubits(t->d[l][y * t->lv[l].bx + x])) bad++;
        }
    return bad;
}

static u32 tic0_of(u32 st, u32 sw)
{
    if (st_r32(st)) {
        /* Mesa's I32_FLOAT, A32_FLOAT and L32_FLOAT rows (G3D_TF_Z32F) */
        if (sw == SW_I) return G3D_TIC0(R32, FLOAT, FLOAT, FLOAT, FLOAT, R, R, R, R);
        if (sw == SW_A) return G3D_TIC0(R32, FLOAT, FLOAT, FLOAT, FLOAT, ZERO, ZERO, ZERO, R);
        return g3d_tex_fmts[G3D_TF_Z32F].tic0;
    }
    if (sw == SW_I) return G3D_TIC0(ZF32, FLOAT, UINT, UINT, UINT, R, R, R, R);
    if (sw == SW_A) return G3D_TIC0(ZF32, FLOAT, UINT, UINT, UINT, ZERO, ZERO, ZERO, R);
    return G3D_TIC0_Z32F;
}

/* TIC and TSC entry 0 (unit 0) for texture t: the swizzle, the filter, the
 * wrap on s and t, the compare (0 or GL's function), the border, the level */
struct samp {
    u32 sw, filter, wrap, compare, level;
    float border[4];
};

static void bind(const struct dtex *t, const struct samp *sp)
{
    u32 e[8], k[8];
    struct g3d_sampler s;
    if (st_pitch(t->st)) {
        e[0] = tic0_of(t->st, sp->sw);
        e[1] = (u32)t->bo->gpu;
        e[2] = 0x00001000u | NV_TIC_2_BORDER_SOURCE_COLOR | NV_TIC_2_NORMALIZED_COORDS | NV_TIC_2_LAYOUT_PITCH |
               NV_TIC_2_TEXTURE_TYPE_TWO_D_NO_MIPMAP | ((u32)(t->bo->gpu >> 32) & 0xffu);
        e[3] = t->pitch;
        e[4] = t->w;
        e[5] = 1u << 16 | t->h;
        e[6] = e[7] = 0;
    } else {
        struct g3d_tic tic;
        memset(&tic, 0, sizeof tic);
        tic.tic0 = tic0_of(t->st, sp->sw);
        tic.addr = t->bo->gpu;
        tic.target = G3D_TEX_2D;
        tic.tile_mode = t->lv[0].tile_mode;
        tic.width = t->w;
        tic.height = t->h;
        tic.depth = 1;
        tic.levels = t->nlvl;
        g3d_tic_entry(e, &tic);
    }
    memset(&s, 0, sizeof s);
    s.wrap_u = s.wrap_v = s.wrap_p = sp->wrap;
    s.mag = s.min = sp->filter;
    s.mip = t->nlvl > 1 ? G3D_MIP_NEAREST : G3D_MIP_NONE;
    s.min_lod = s.max_lod = (float)sp->level;
    memcpy(s.border, sp->border, sizeof s.border);
    s.compare = sp->compare;
    g3d_tsc_entry(k, &s);
    memcpy(g.txc->cpu, e, 32);
    memcpy((u8 *)g.txc->cpu + G3D_TSC_OFF, k, 32);
    land(g.txc->cpu, 32);
    land((u8 *)g.txc->cpu + G3D_TSC_OFF, 32);
    nv50_bar_flush(core);
    g3d_tex_flush(&g.bc.pb);
    g3d_tex_bind(&g.bc.pb, 2, 0, 0, 0);
}

static u32 cmp_of(u32 gl)
{
    switch (gl) {
    case GL_LESS: return IR_CMP_LT;
    case GL_EQUAL: return IR_CMP_EQ;
    case GL_LEQUAL: return IR_CMP_LE;
    case GL_GREATER: return IR_CMP_GT;
    case GL_NOTEQUAL: return IR_CMP_NE;
    case GL_GEQUAL: return IR_CMP_GE;
    default: return IR_CMP_NONE;
    }
}

static const char *func_name(u32 gl)
{
    static const char *const n[8] = { "never", "less", "equal", "lequal", "greater", "notequal", "gequal", "always" };
    return gl ? n[gl & 7u] : "none";
}

/* the interpreter's texture of t with sampler sp (the card's 8-bit weights) */
static void model_of(struct sh_texture *m, const struct dtex *t, const struct samp *sp)
{
    u32 l = sp->level < t->nlvl ? sp->level : 0;
    memset(m, 0, sizeof *m);
    m->target = IR_TEX_2D;
    m->width = t->lv[l].bx;
    m->height = t->lv[l].by;
    m->depth = 1;
    m->texels = t->rgba[l];
    m->filter = sp->filter == G3D_FILTER_LINEAR ? SH_FILTER_LINEAR : SH_FILTER_POINT;
    m->address[0] = m->address[1] = m->address[2] = sp->wrap == G3D_WRAP_BORDER ? SH_ADDR_BORDER : SH_ADDR_CLAMP;
    memcpy(m->border, sp->border, sizeof m->border);
    m->weight_bits = 8;
    m->depth_mode = sw_mode[sp->sw];
    /* the TIC's swizzle reaches the border colour too: the first output
     * channel that reads R takes its component (docs/hw/3d.md "Border
     * colour"), w under ZERO ZERO ZERO R */
    if (sp->sw == SW_A) m->border[0] = sp->border[3];
    m->compare = cmp_of(sp->compare);
}

/* ------------------------------------------------------------ cases */

struct cs {
    float c[3];                     /* s, t, r */
    float got[4], want[4];
};
static struct cs *cs;
static u32 ncs;

static void add(float s, float t, float r)
{
    if (ncs >= MAXC) return;
    cs[ncs].c[0] = s;
    cs[ncs].c[1] = t;
    cs[ncs].c[2] = r;
    ncs++;
}

static void clear_rt(void)
{
    static const float marker[4] = { -12345.0f, -12345.0f, -12345.0f, -12345.0f };
    gpu3d_clear(&g, marker);
}

/* the cases through program k and the bound texture (the card), and the
 * interpreter on the same IR with texture m (NULL: none) */
static int run(int k, const struct sh_texture *m)
{
    u32 base, i;
    if (use_fp(k)) { lost = 1; return 1; }
    for (base = 0; base < ncs; base += RT_N) {
        u32 n = ncs - base < RT_N ? ncs - base : RT_N;
        clear_rt();
        for (i = 0; i < n; i += 64) {
            struct gpu3d_vertex v[256];
            u32 q, j, nq = n - i < 64 ? n - i : 64;
            memset(v, 0, sizeof v);
            for (q = 0; q < nq; q++) {
                static const u32 cx[4] = { 0, 1, 1, 0 }, cy[4] = { 0, 0, 1, 1 };
                const struct cs *c = &cs[base + i + q];
                u32 px = (i + q) % RT_W, py = (i + q) / RT_W;
                for (j = 0; j < 4; j++) {
                    struct gpu3d_vertex *x = &v[4 * q + j];
                    x->a[hw_pos][0] = (float)(px + cx[j]);
                    x->a[hw_pos][1] = (float)(py + cy[j]);
                    x->a[hw_pos][2] = 0.5f;
                    x->a[hw_pos][3] = 1.0f;
                    x->a[hw_tex][0] = c->c[0];
                    x->a[hw_tex][1] = c->c[1];
                    x->a[hw_tex][2] = c->c[2];
                    x->a[hw_tex][3] = 1.0f;
                }
            }
            gpu3d_draw(&g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_QUADS, v, 4 * nq, nattr);
        }
        if (finish()) return 1;
        for (i = 0; i < n; i++) memcpy(cs[base + i].got, gpu3d_pixel(&g, 0, i % RT_W, i / RT_W), 16);
    }
    for (i = 0; i < ncs; i++) {
        struct sh_interp_io io;
        struct sh_diag dg;
        sh_interp_io_init(&io);
        /* what the program receives (arrive) */
        io.inputs[fp_in[k]][0] = arrive(cs[i].c[0]);
        io.inputs[fp_in[k]][1] = arrive(cs[i].c[1]);
        io.inputs[fp_in[k]][2] = arrive(cs[i].c[2]);
        io.inputs[fp_in[k]][3] = 1.0f;
        io.tex[0] = m;
        if (sh_interp_run(&fpm[k], &io, &dg)) {
            printf("gl-gpu: gdepth: interpreter: %s\n", dg.msg);
            return 1;
        }
        memcpy(cs[i].want, io.outputs[fp_out[k]], 16);
    }
    return 0;
}

static int same(const float *a, const float *b, float tol)
{
    u32 k;
    for (k = 0; k < 4; k++) {
        if (a[k] != a[k] && b[k] != b[k]) continue;
        if (tol == 0.0f ? ubits(a[k]) != ubits(b[k]) && a[k] != b[k] : !(fabsf(a[k] - b[k]) <= tol)) return 0;
    }
    return 1;
}

/* the cases that differ from the interpreter; the first into why */
static u32 judge(float tol, char *why, size_t n)
{
    u32 i, bad = 0;
    for (i = 0; i < ncs; i++)
        if (!same(cs[i].got, cs[i].want, tol) && !bad++)
            snprintf(why, n, "(s, t, r) = (%.9g, %.9g, %.9g [%08x]): (%.9g, %.9g, %.9g, %.9g), the interpreter (%.9g, %.9g, "
                     "%.9g, %.9g)", (double)cs[i].c[0], (double)cs[i].c[1], (double)cs[i].c[2], (unsigned)ubits(cs[i].c[2]),
                     (double)cs[i].got[0], (double)cs[i].got[1], (double)cs[i].got[2], (double)cs[i].got[3],
                     (double)cs[i].want[0], (double)cs[i].want[1], (double)cs[i].want[2], (double)cs[i].want[3]);
    return bad;
}

static void report(const char *what, float tol)
{
    char why[400], line[800];
    u32 bad;
    why[0] = 0;
    if (lost) { say(0, what); return; }
    bad = judge(tol, why, sizeof why);
    if (bad) snprintf(line, sizeof line, "gdepth %s: %u cases, wrong: %u of them; %s", what, ncs, bad, why);
    else snprintf(line, sizeof line, "gdepth %s: %u cases, each the interpreter's", what, ncs);
    say(!bad, line);
}

/* the texel centres of level l, each against references around its depth */
static void cases_centres(const struct dtex *t, u32 l, int around)
{
    u32 x, y, w = t->lv[l].bx, h = t->lv[l].by;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            float s = ((float)x + 0.5f) / (float)w, tt = ((float)y + 0.5f) / (float)h, d = t->d[l][y * w + x];
            add(s, tt, d);
            if (!around) continue;
            add(s, tt, nextafterf(d, -2.0f));
            add(s, tt, nextafterf(d, 2.0f));
            add(s, tt, 0.0f);
            add(s, tt, 1.0f);
            add(s, tt, rnd01());
        }
}

/* ------------------------------------------------------------ the parts */

static struct dtex tex[S_COUNT];

static void part_coords(void)
{
    u32 i;
    ncs = 0;
    for (i = 0; i < 4096; i++) {
        float v[3];
        u32 k;
        for (k = 0; k < 3; k++) {
            u32 r = rnd();
            v[k] = (r & 3) == 0 ? nextafterf(rnd01(), (r & 4) ? 2.0f : -2.0f) : -2.0f + 4.0f * rnd01();
        }
        add(v[0], v[1], v[2]);
    }
    /* denormals: the interpreter's inputs are flushed as the G92 does (run) */
    add(fbits(0x00000001u), fbits(0x807fffffu), fbits(0x00400000u));
    add(0.5f, fbits(0x00000001u), fbits(0x80000001u));
    if (run(FP_COORD, NULL)) { say(0, "gdepth coords: no fence"); return; }
    report("coords: (s, t, r, 1) constant over a pixel's quad arrive bit for bit (denormals as 0)", 0.0f);
}

static void part_nearest(void)
{
    u32 st, f;
    static const u32 funcs[2] = { GL_LEQUAL, GL_GEQUAL };
    for (st = 0; st < S_COUNT && !lost; st++)
        for (f = 0; f < 2 && !lost; f++) {
            struct samp sp;
            struct sh_texture m;
            char what[200];
            memset(&sp, 0, sizeof sp);
            sp.sw = SW_L;
            sp.filter = G3D_FILTER_NEAREST;
            sp.wrap = G3D_WRAP_EDGE;
            sp.compare = funcs[f];
            ncs = 0;
            cases_centres(&tex[st], 0, 1);
            if (st == S_Z70 || st == S_ZPITCH) ncs = 64;     /* they trap: a few cases */
            gr_errors();
            bind(&tex[st], &sp);
            model_of(&m, &tex[st], &sp);
            if (run(FP_SHADOW, &m)) { say(0, "gdepth nearest: no fence"); return; }
            snprintf(what, sizeof what, "nearest %s %s: every texel at its centre against d, its neighbours, 0, 1, random",
                     st_name[st], func_name(funcs[f]));
            if (st == S_Z70 || st == S_ZPITCH) {
                char why[400];
                u32 bad, i, zero = 0, traps;
                why[0] = 0;
                bad = judge(0.0f, why, sizeof why);
                for (i = 0; i < ncs; i++) {
                    struct sh_texture z = m;
                    float zt[4] = { 0, 0, 0, 0 }, o[4], ref = arrive(cs[i].c[2]);
                    z.width = z.height = 1;
                    z.texels = zt;
                    sh_tex_sample_ref(&z, cs[i].c, &ref, o);
                    if (same(cs[i].got, o, 0.0f)) zero++;
                }
                traps = gr_errors();
                printf("gl-gpu: info gdepth %s: %u of %u cases differ from the compare, %u are the compare of depth 0, "
                       "%u PGRAPH traps%s%s\n", what, bad, ncs, zero, traps, bad ? "; the first: " : "", why);
                continue;
            }
            report(what, 0.0f);
        }
}

static void part_swizzle(void)
{
    u32 sw, c;
    for (sw = 0; sw < SW_COUNT && !lost; sw++)
        for (c = 0; c < 2 && !lost; c++) {
            struct samp sp;
            struct sh_texture m;
            char what[200];
            memset(&sp, 0, sizeof sp);
            sp.sw = sw;
            sp.filter = c ? G3D_FILTER_NEAREST : G3D_FILTER_LINEAR;
            sp.wrap = G3D_WRAP_EDGE;
            sp.compare = c ? GL_LEQUAL : 0;
            ncs = 0;
            cases_centres(&tex[S_R70], 0, 1);
            bind(&tex[S_R70], &sp);
            model_of(&m, &tex[S_R70], &sp);
            if (run(c ? FP_SHADOW : FP_PLAIN, &m)) { say(0, "gdepth swizzle: no fence"); return; }
            snprintf(what, sizeof what, "swizzle %s %s: the depth mode as the TIC's swizzle", sw_name[sw],
                     c ? "with GL_LEQUAL" : "without a compare (linear at the centres)");
            report(what, 0.0f);
        }
}

static void part_funcs(void)
{
    static const u32 funcs[4] = { GL_LESS, GL_EQUAL, GL_GREATER, GL_NOTEQUAL };
    u32 f;
    for (f = 0; f < 4 && !lost; f++) {
        struct samp sp;
        struct sh_texture m;
        char what[200];
        memset(&sp, 0, sizeof sp);
        sp.sw = SW_L;
        sp.filter = G3D_FILTER_NEAREST;
        sp.wrap = G3D_WRAP_EDGE;
        sp.compare = funcs[f];
        ncs = 0;
        cases_centres(&tex[S_R70], 0, 1);
        bind(&tex[S_R70], &sp);
        model_of(&m, &tex[S_R70], &sp);
        if (run(FP_SHADOW, &m)) { say(0, "gdepth funcs: no fence"); return; }
        snprintf(what, sizeof what, "funcs %s: the TSC's function (GL's number & 7)", func_name(funcs[f]));
        report(what, 0.0f);
    }
}

static void sort4(float *v)
{
    u32 i, j;
    for (i = 0; i < 4; i++)
        for (j = i + 1; j < 4; j++)
            if (v[j] < v[i]) { float x = v[i]; v[i] = v[j]; v[j] = x; }
}

/* the depth at texel (x, y), clamped to the edge */
static float dat(const struct dtex *t, int x, int y)
{
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= (int)t->w) x = (int)t->w - 1;
    if (y >= (int)t->h) y = (int)t->h - 1;
    return t->d[0][(u32)y * t->w + (u32)x];
}

static void cases_linear(const struct dtex *t)
{
    static const float fr[10] = { 0.0f, 1.0f / 16, 3.0f / 16, 0.25f, 0.4f, 0.5f, 0.6f, 0.75f, 0.9f, 0.999f };
    u32 cell, i, j, k;
    for (cell = 0; cell < 18; cell++) {
        int x0 = cell < 16 ? (int)(rnd() % (TW - 1)) : cell == 16 ? (int)TW - 1 : 0;
        int y0 = cell < 16 ? (int)(rnd() % (TH - 1)) : cell == 16 ? (int)TH - 1 : -1;
        float v[4], refs[9];
        v[0] = dat(t, x0, y0); v[1] = dat(t, x0 + 1, y0); v[2] = dat(t, x0, y0 + 1); v[3] = dat(t, x0 + 1, y0 + 1);
        sort4(v);
        refs[0] = nextafterf(v[0], -2.0f);
        refs[8] = nextafterf(v[3], 2.0f);
        for (k = 0; k < 4; k++) refs[1 + 2 * k] = v[k];
        for (k = 0; k < 3; k++) refs[2 + 2 * k] = 0.5f * (v[k] + v[k + 1]);
        for (i = 0; i < 10; i++)
            for (j = 0; j < 10; j++)
                for (k = 0; k < 9; k++)
                    add(((float)x0 + 0.5f + fr[i]) / (float)t->w, ((float)y0 + 0.5f + fr[j]) / (float)t->h, refs[k]);
    }
}

/* how many cases two other models of the linear compare explain:
 * the weights exact (no 1/256 rounding), and one compare of the filtered depth */
static void linear_models(const struct sh_texture *m, const char *what)
{
    u32 i, exact = 0, after = 0, pcf = 0;
    for (i = 0; i < ncs; i++) {
        struct sh_texture a = *m;
        float o[4], d[4], ref = arrive(cs[i].c[2]);
        if (same(cs[i].got, cs[i].want, 0.0f)) pcf++;
        a.weight_bits = 0;
        sh_tex_sample_ref(&a, cs[i].c, &ref, o);
        if (same(cs[i].got, o, 0.0f)) exact++;
        a = *m;
        a.compare = IR_CMP_NONE;
        sh_tex_sample_ref(&a, cs[i].c, NULL, d);
        {
            u32 c = m->compare;
            float r = (c == IR_CMP_LE ? ref <= d[0] : c == IR_CMP_GE ? ref >= d[0] : 0) ? 1.0f : 0.0f;
            if (cs[i].got[0] == r) after++;
        }
    }
    printf("gl-gpu: info gdepth %s: of %u cases the models give: each texel compared then the 8-bit weights %u, the "
           "same with exact weights %u, one compare of the filtered depth %u\n", what, ncs, pcf, exact, after);
}

static void part_linear(void)
{
    static const u32 funcs[2] = { GL_LEQUAL, GL_GEQUAL };
    static const u32 sts[2] = { S_R70, S_Z40 };
    u32 f, s;
    for (s = 0; s < 2 && !lost; s++)
        for (f = 0; f < 2 && !lost; f++) {
            struct samp sp;
            struct sh_texture m;
            char what[200];
            memset(&sp, 0, sizeof sp);
            sp.sw = SW_L;
            sp.filter = G3D_FILTER_LINEAR;
            sp.wrap = G3D_WRAP_EDGE;
            sp.compare = funcs[f];
            ncs = 0;
            cases_linear(&tex[sts[s]]);
            bind(&tex[sts[s]], &sp);
            model_of(&m, &tex[sts[s]], &sp);
            if (run(FP_SHADOW, &m)) { say(0, "gdepth linear: no fence"); return; }
            snprintf(what, sizeof what, "linear %s %s: between texels and at the edge, references around the four depths",
                     st_name[sts[s]], func_name(funcs[f]));
            linear_models(&m, what);
            report(what, 0.0f);
        }
}

static void part_border(void)
{
    static const float pos[] = { -0.25f, -1.0f / 32, 0.5f / TW, 1.0f / TW, 0.5f, 1.0f - 1.0f / TW, 1.0f - 0.5f / TW,
                                 1.0f + 1.0f / 32, 1.25f };
    static const float refs[] = { 0.25f, 0.5f, 0.75f };
    u32 sw, fl, i, j, k;
    for (sw = 0; sw < SW_COUNT && !lost; sw++)
        for (fl = 0; fl < 2 && !lost; fl++) {
            struct samp sp;
            struct sh_texture m;
            char what[200];
            memset(&sp, 0, sizeof sp);
            sp.sw = sw;
            sp.filter = fl ? G3D_FILTER_LINEAR : G3D_FILTER_NEAREST;
            sp.wrap = G3D_WRAP_BORDER;
            sp.compare = GL_LEQUAL;
            /* four different components: which one is the border depth shows (model_of) */
            sp.border[0] = 0.5f;
            sp.border[1] = 0.9f;
            sp.border[2] = 0.1f;
            sp.border[3] = 0.3f;
            ncs = 0;
            for (i = 0; i < NV_ARRAY_SIZE(pos); i++)
                for (j = 0; j < NV_ARRAY_SIZE(pos); j++)
                    for (k = 0; k < NV_ARRAY_SIZE(refs); k++) add(pos[i], pos[j], refs[k]);
            bind(&tex[S_R70], &sp);
            model_of(&m, &tex[S_R70], &sp);
            if (run(FP_SHADOW, &m)) { say(0, "gdepth border: no fence"); return; }
            snprintf(what, sizeof what, "border %s %s: GL_CLAMP_TO_BORDER, the border depth the border colour's %s",
                     sw_name[sp.sw], fl ? "linear" : "nearest", sp.sw == SW_A ? "w (the alpha swizzle reads R into w)" : "x");
            report(what, 0.0f);
        }
}

/* which of four models of clamping explains the card: none, the reference
 * clamped to [0, 1], the reference and the texel, the texel only (sat:
 * the program saturated the reference first, as the interpreter does) */
static void clamp_models(const struct sh_texture *m, const char *what, int sat)
{
    u32 i, n[4] = { 0, 0, 0, 0 }, k, nan_ref = 0;
    static const char *const nm[4] = { "unclamped", "reference clamped", "both clamped", "texel clamped" };
    float *cl = (float *)malloc(m->width * m->height * 16);
    if (!cl) return;
    for (i = 0; i < m->width * m->height * 4; i++) {
        float v = m->texels[i];
        cl[i] = v != v ? v : v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    }
    for (i = 0; i < ncs; i++) {
        float ref = arrive(cs[i].c[2]), rc, o[4];
        if (ref != ref) nan_ref++;
        if (sat) ref = !(ref > 0.0f) ? 0.0f : ref > 1.0f ? 1.0f : ref;     /* sat: NaN 0 (shader/ir/design.md 5) */
        rc = ref != ref ? ref : ref < 0.0f ? 0.0f : ref > 1.0f ? 1.0f : ref;
        for (k = 0; k < 4; k++) {
            struct sh_texture a = *m;
            const float *r = (k == 1 || k == 2) ? &rc : &ref;
            if (k >= 2) a.texels = cl;
            sh_tex_sample_ref(&a, cs[i].c, r, o);
            if (same(cs[i].got, o, 0.0f)) n[k]++;
        }
    }
    printf("gl-gpu: info gdepth %s: of %u cases (%u with a NaN reference)", what, ncs, nan_ref);
    for (k = 0; k < 4; k++) printf("%s %s %u", k ? "," : "", nm[k], n[k]);
    printf("\n");
    free(cl);
}

static void part_clamp(void)
{
    static const u32 out_ref[] = { 0xbf800000u, 0xbf000000u, 0x80000001u, 0x80000000u, 0x3f800001u, 0x3fc00000u,
                                   0x40000000u, 0x42c80000u, 0x7f800000u, 0xff800000u, 0x7fc00000u, 0x00000001u };
    u32 img, f, prog;
    static const u32 funcs[2] = { GL_LEQUAL, GL_GEQUAL };
    struct dtex sp_tex;
    if (tex_make(&sp_tex, S_R70, TW, TH, 1, 1)) { say(0, "gdepth clamp: the texture outside [0, 1]"); tex_free(&sp_tex); return; }
    for (img = 0; img < 2 && !lost; img++)
        for (prog = 0; prog < 2 && !lost; prog++)
            for (f = 0; f < 2 && !lost; f++) {
                const struct dtex *t = img ? &sp_tex : &tex[S_R70];
                struct samp sp;
                struct sh_texture m;
                char what[240];
                u32 x, y, k;
                memset(&sp, 0, sizeof sp);
                sp.sw = SW_L;
                sp.filter = G3D_FILTER_NEAREST;
                sp.wrap = G3D_WRAP_EDGE;
                sp.compare = funcs[f];
                ncs = 0;
                for (y = 0; y < TH; y++)
                    for (x = 0; x < TW; x++) {
                        float s = ((float)x + 0.5f) / TW, tt = ((float)y + 0.5f) / TH;
                        for (k = 0; k < NV_ARRAY_SIZE(out_ref); k++)
                            if (((x + y + k) & 3u) == 0) add(s, tt, fbits(out_ref[k]));
                        if (img) {          /* the texels outside [0, 1] against references inside */
                            add(s, tt, 0.0f);
                            add(s, tt, 1.0f);
                            add(s, tt, 0.5f);
                        }
                    }
                bind(t, &sp);
                model_of(&m, t, &sp);
                if (run(prog ? FP_SHADOW_SAT : FP_SHADOW, &m)) { say(0, "gdepth clamp: no fence"); goto out; }
                snprintf(what, sizeof what, "clamp %s %s %s", img ? "texels outside [0, 1]" : "texels in [0, 1]",
                         prog ? "the program saturates r" : "r as it is", func_name(funcs[f]));
                clamp_models(&m, what, prog);
                if (prog) {
                    /* saturated by the program: judged where r arrives as a
                     * number (a NaN, and an infinity that arrives as one, stay
                     * NaN through the G92's saturate, 0 through the
                     * interpreter's: shader/backend/nv50/design.md 5) */
                    u32 i, kept = 0;
                    for (i = 0; i < ncs; i++)
                        if (arrive(cs[i].c[2]) == arrive(cs[i].c[2])) cs[kept++] = cs[i];
                    printf("gl-gpu: info gdepth %s: %u cases with a reference that arrives as NaN left out\n", what,
                           ncs - kept);
                    ncs = kept;
                }
                if (img) {
                    /* the texels outside [0, 1], the cases the interpreter
                     * (unclamped, denormals as 0) does not explain */
                    u32 i, shown = 0;
                    for (i = 0; i < ncs; i++) {
                        u32 tx = (u32)(cs[i].c[0] * TW), ty = (u32)(cs[i].c[1] * TH);
                        if (!same(cs[i].got, cs[i].want, 0.0f) && shown++ < 6)
                            printf("gl-gpu: info gdepth %s: texel %08x, reference %08x: %g, the interpreter %g\n", what,
                                   (unsigned)ubits(t->d[0][ty * TW + tx]), (unsigned)ubits(cs[i].c[2]),
                                   (double)cs[i].got[0], (double)cs[i].want[0]);
                    }
                }
                report(what, 0.0f);
            }
out:
    tex_free(&sp_tex);
}

static void part_off(void)
{
    u32 sw, fl;
    for (sw = 0; sw < SW_COUNT && !lost; sw++)
        for (fl = 0; fl < 2 && !lost; fl++) {
            struct samp sp;
            struct sh_texture m;
            char what[200];
            memset(&sp, 0, sizeof sp);
            sp.sw = sw;
            sp.filter = fl ? G3D_FILTER_LINEAR : G3D_FILTER_NEAREST;
            sp.wrap = G3D_WRAP_EDGE;
            sp.compare = 0;
            ncs = 0;
            if (fl) cases_linear(&tex[S_R70]);
            else cases_centres(&tex[S_R70], 0, 1);
            bind(&tex[S_R70], &sp);
            model_of(&m, &tex[S_R70], &sp);
            if (run(FP_SHADOW, &m)) { say(0, "gdepth off: no fence"); return; }
            snprintf(what, sizeof what, "off %s %s: a reference argument with no compare in the TSC samples the depth",
                     sw_name[sw], fl ? "linear" : "nearest");
            report(what, fl ? 1.0f / (1 << 20) : 0.0f);
        }
}

static void part_1d(void)
{
    struct dtex t;
    u32 fl, f, x, k;
    static const u32 funcs[2] = { GL_LEQUAL, GL_GEQUAL };
    static const float tvals[4] = { 0.7f, -3.0f, 5.0f, 0.0f };
    if (tex_make(&t, S_R70, T1W, 1, 1, 0)) { say(0, "gdepth 1d: the texture"); tex_free(&t); return; }
    for (fl = 0; fl < 2 && !lost; fl++)
        for (f = 0; f < 2 && !lost; f++) {
            struct samp sp;
            struct sh_texture m;
            char what[200];
            memset(&sp, 0, sizeof sp);
            sp.sw = SW_L;
            sp.filter = fl ? G3D_FILTER_LINEAR : G3D_FILTER_NEAREST;
            sp.wrap = G3D_WRAP_EDGE;
            sp.compare = funcs[f];
            ncs = 0;
            for (x = 0; x < T1W; x++) {
                float d = t.d[0][x], d1 = t.d[0][x + 1 < T1W ? x + 1 : x];
                for (k = 0; k < 8; k++) {
                    float s = ((float)x + 0.5f + (fl ? (float)k / 8.0f : 0.0f)) / T1W;
                    add(s, tvals[k & 3], k < 4 ? d : 0.5f * (d + d1));
                    add(s, tvals[(k + 1) & 3], nextafterf(d, k & 1 ? 2.0f : -2.0f));
                }
            }
            bind(&t, &sp);
            model_of(&m, &t, &sp);
            if (run(FP_SHADOW_1D, &m)) { say(0, "gdepth 1d: no fence"); break; }
            snprintf(what, sizeof what, "1d %s %s: a 64 x 1 level, the lookup's (s, 0, ref) whatever t is",
                     fl ? "linear" : "nearest", func_name(funcs[f]));
            report(what, 0.0f);
        }
    tex_free(&t);
}

static void part_level(void)
{
    struct dtex t;
    u32 f;
    static const u32 funcs[2] = { GL_LEQUAL, GL_GEQUAL };
    if (tex_make(&t, S_R70, 32, 32, 2, 0)) { say(0, "gdepth level: the chain"); tex_free(&t); return; }
    {
        u32 bad0 = tex_raw_bad(&t, 0), bad1 = tex_raw_bad(&t, 1);
        char what[200];
        snprintf(what, sizeof what, "gdepth level: M2MF wrote levels 0 and 1 of a 32 x 32 chain where g3d_tex_level "
                 "says (%u, %u texels differ)", bad0, bad1);
        say(!bad0 && !bad1, what);
    }
    for (f = 0; f < 2 && !lost; f++) {
        struct samp sp;
        struct sh_texture m;
        char what[200];
        memset(&sp, 0, sizeof sp);
        sp.sw = SW_L;
        sp.filter = G3D_FILTER_NEAREST;
        sp.wrap = G3D_WRAP_EDGE;
        sp.compare = funcs[f];
        sp.level = 1;
        ncs = 0;
        cases_centres(&t, 1, 1);
        bind(&t, &sp);
        model_of(&m, &t, &sp);
        if (run(FP_SHADOW, &m)) { say(0, "gdepth level: no fence"); break; }
        snprintf(what, sizeof what, "level 1 of 2 %s: the compare on the level the LOD clamp picks", func_name(funcs[f]));
        report(what, 0.0f);
    }
    tex_free(&t);
}

/* ------------------------------------------------------------ H5: the copy */

#define ZW 100u
#define ZH 75u
#define CW 128u
#define CH 96u

/* a float's class: 0 in [0, 1] (zero, normal), 1 the rest */
static int odd_float(u32 u)
{
    float f = fbits(u);
    if (u == 0) return 0;
    if ((u & 0x7f800000u) == 0) return 1;               /* denormal, -0 */
    return !(f >= 0.0f && f <= 1.0f);
}

/* the zeta's elements as M2MF reads them (zb bytes each) into z[] (the depths) */
static int zeta_read(u32 zb, u32 *z, u32 *g2)
{
    u32 sp = (ZW * zb + 63) & ~63u, x, y;
    memset(stage->cpu, 0x5a, (size_t)sp * ZH);
    land(stage->cpu, (size_t)sp * ZH);
    nv50_bar_flush(core);
    serialize();
    pb_space(&g.bc.pb, PB_NV50_M2MF_OUT_WORDS);
    pb_nv50_m2mf_out(&g.bc.pb, stage->gpu, sp, g.zeta->gpu, 0, ZW, ZH, 0, 0, ZW, ZH, zb);
    if (finish()) return 1;
    for (y = 0; y < ZH; y++)
        for (x = 0; x < ZW; x++) {
            const u8 *p = (const u8 *)stage->cpu + (size_t)y * sp + x * zb;
            memcpy(&z[y * ZW + x], p, 4);
            if (g2) memcpy(&g2[y * ZW + x], p + 4, 4);
        }
    return 0;
}

/* elements written by M2MF: depths of every class, random stencil and X24 bytes */
static int zeta_write(u32 zb)
{
    static const u32 sp_v[] = { 0x00000000u, 0x3f800000u, 0x80000000u, 0x00000001u, 0x007fffffu, 0x7fc00000u,
                                0x7f800000u, 0xff800000u, 0xbf800000u, 0x3eaaaaabu, 0x3f7fffffu, 0x7f800001u,
                                0xffffffffu, 0x40000000u };
    u32 sp = (ZW * zb + 63) & ~63u, x, y;
    for (y = 0; y < ZH; y++)
        for (x = 0; x < ZW; x++) {
            u8 *p = (u8 *)stage->cpu + (size_t)y * sp + x * zb;
            u32 i = y * ZW + x, v = (i % 7u) == 3 ? sp_v[(i / 7u) % NV_ARRAY_SIZE(sp_v)] : ubits(rnd01()), r = rnd();
            memcpy(p, &v, 4);
            if (zb == 8) memcpy(p + 4, &r, 4);
        }
    land(stage->cpu, (size_t)sp * ZH);
    nv50_bar_flush(core);
    serialize();
    pb_space(&g.bc.pb, PB_NV50_M2MF_RECT_WORDS);
    pb_nv50_m2mf_rect(&g.bc.pb, g.zeta->gpu, 0, 0, stage->gpu, sp, 0, ZW, ZH, zb);
    serialize();
    return finish();
}

/* depths the 3D engine wrote: clears of rectangles and two sloped quads */
static int zeta_draw(void)
{
    static const float none[4] = { 0, 0, 0, 0 };
    struct gpu3d_vertex v[8];
    u32 k;
    gpu3d_clear_depth(&g, 0.25f);
    g3d_clear(&g.bc.pb, G3D_CLEAR_DEPTH, none, 1.0f / 3.0f, 0, 7, 5, 41, 29, ZW, ZH);
    g3d_clear(&g.bc.pb, G3D_CLEAR_DEPTH, none, 1.0f, 0, 60, 50, 99, 74, ZW, ZH);
    if (use_fp(FP_COORD)) return 1;
    memset(v, 0, sizeof v);
    for (k = 0; k < 8; k++) {
        static const float xy[8][2] = { { 10, 30 }, { 90, 30 }, { 90, 70 }, { 10, 70 },
                                        { 45, 2 }, { 98, 10 }, { 80, 60 }, { 20, 40 } };
        static const float z[8] = { 0.1f, 0.9f, 0.9f, 0.1f, 0.0f, 0.37f, 0.999f, 0.6f };
        v[k].a[hw_pos][0] = xy[k][0];
        v[k].a[hw_pos][1] = xy[k][1];
        v[k].a[hw_pos][2] = z[k];
        v[k].a[hw_pos][3] = 1.0f;
    }
    gpu3d_draw(&g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_QUADS, v, 8, nattr);
    serialize();
    return finish();
}

/* the zeta (format zfmt, zb bytes an element) copied by the 2D engine into
 * the level of t: whole at (0, 0), then the rectangle (13, 7) + 50 x 33 at
 * (77, 61); bits against the depths z[]; returns the differing texels
 * (bad_odd those of depths outside [0, 1] or not normal) */
static u32 copy_check(struct dtex *t, u32 zfmt, const u32 *z, u32 *bad_odd, u32 *n_odd, char *why, size_t n)
{
    struct pb *p = &g.bc.pb;
    u32 *want = (u32 *)malloc(CW * CH * 4), x, y, bad = 0;
    const struct g3d_tex_level *lv = &t->lv[0];
    if (!want) return 1;
    *bad_odd = *n_odd = 0;
    for (x = 0; x < CW * CH; x++) want[x] = 0xa5a5a5a5u;
    memset(t->bo->cpu, 0xa5, g3d_tex_size(&g3d_tex_fmts[G3D_TF_Z32F], CW, CH, 1, 1));
    land(t->bo->cpu, g3d_tex_size(&g3d_tex_fmts[G3D_TF_Z32F], CW, CH, 1, 1));
    nv50_bar_flush(core);
    serialize();
    pb_space(p, 4 * PB_NV50_2D_SURFACE_WORDS + 2 * PB_NV50_2D_BLIT_WORDS);
    pb_nv50_2d_surface_tiled(p, 1, g.zeta->gpu, 0, ZW, ZH, zfmt);
    pb_nv50_2d_surface_tiled(p, 0, t->bo->gpu + lv->offset, lv->tile_mode, CW, CH, NV_G80_SURFACE_FORMAT_R32_FLOAT);
    pb_nv50_2d_blit(p, 0, 0, ZW, ZH, 0, 0);
    pb_nv50_2d_blit(p, 77, 61, 50, 33, 13, 7);
    serialize();
    if (finish()) {
        snprintf(why, n, "no fence (the hang dump is above)");
        free(want);
        return 1;
    }
    for (y = 0; y < ZH; y++)
        for (x = 0; x < ZW; x++) want[y * CW + x] = z[y * ZW + x];
    for (y = 0; y < 33; y++)
        for (x = 0; x < 50; x++) want[(61 + y) * CW + 77 + x] = z[(7 + y) * ZW + 13 + x];
    for (y = 0; y < CH; y++)
        for (x = 0; x < CW; x++) {
            u32 v, w = want[y * CW + x], odd = w != 0xa5a5a5a5u && odd_float(w);
            memcpy(&v, (const u8 *)t->bo->cpu + g3d_tex_block_off(lv, 4, x, y, 0), 4);
            if (odd) (*n_odd)++;
            if (v == w) continue;
            if (odd) {
                if (!(*bad_odd)++)
                    printf("gl-gpu: info gdepth copy: texel (%u, %u): %08x where M2MF read %08x\n", x, y, (unsigned)v,
                           (unsigned)w);
                continue;
            }
            if (!bad++)
                snprintf(why, n, "texel (%u, %u): %08x (%.9g) where M2MF read %08x (%.9g)", x, y, (unsigned)v,
                         (double)fbits(v), (unsigned)w, (double)fbits(w));
        }
    for (y = 0; y < CH; y++)
        for (x = 0; x < CW; x++) t->d[0][y * CW + x] = fbits(want[y * CW + x]);
    free(want);
    return bad;
}

static void part_copy(void)
{
    struct dtex t;
    u32 *z = (u32 *)malloc(ZW * ZH * 4), *z2 = (u32 *)malloc(ZW * ZH * 4), src, zb;
    char why[300], what[600];
    memset(&t, 0, sizeof t);
    if (!z || !z2 || tex_make(&t, S_R70, CW, CH, 1, 0)) { say(0, "gdepth copy: memory"); goto out; }
    for (zb = 8; zb >= 4 && !lost; zb -= 4)
        for (src = 0; src < 2 && !lost; src++) {
            u32 bad, bad_odd, n_odd, i, again;
            g.z_format = zb == 8 ? NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT : 0;
            if (gpu3d_targets(&g, 1, ZW, ZH, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, GPU3D_ZETA)) {
                say(0, "gdepth copy: the depth buffer");
                goto out;
            }
            gr_errors();
            if (src ? zeta_write(zb) : zeta_draw()) { say(0, "gdepth copy: filling the depth buffer: no fence"); goto out; }
            if (zeta_read(zb, z, NULL)) { say(0, "gdepth copy: M2MF read: no fence"); goto out; }
            why[0] = 0;
            bad = copy_check(&t, zb == 8 ? NV_G80_SURFACE_FORMAT_RG32_FLOAT : NV_G80_SURFACE_FORMAT_R32_FLOAT, z, &bad_odd,
                             &n_odd, why, sizeof why);
            /* the buffer unchanged by the copy: M2MF reads the same again */
            again = zeta_read(zb, z2, NULL) ? 1 : (u32)memcmp(z, z2, ZW * ZH * 4) != 0;
            i = gr_errors();
            snprintf(what, sizeof what, "gdepth copy (H5) %s (kind %x) as %s into an R32_FLOAT level, depths %s: whole and "
                     "a 50 x 33 rectangle from (13, 7) at (77, 61)%s%s%s%s", zb == 8 ? "Z32_S8_X24_FLOAT" : "Z32_FLOAT",
                     g.zeta->memtype, zb == 8 ? "RG32_FLOAT" : "R32_FLOAT",
                     src ? "M2MF wrote (every float class)" : "the 3D engine wrote (clears, sloped quads)",
                     bad ? ": wrong: " : ", every texel M2MF's bits", bad ? why : "", i ? "; PGRAPH errors (the log is above)" : "",
                     again ? "; the buffer changed" : "");
            if (zb == 8) say(!bad && !i && !again, what);
            else printf("gl-gpu: info %s\n", what);
            if (n_odd)
                printf("gl-gpu: info gdepth copy: %u of %u copied depths outside [0, 1] or not normal differ in their bits\n",
                       bad_odd, n_odd);
            if (zb == 8 && !src && !bad) {
                /* the copied level sampled with the compare: back to the probe's target */
                struct samp sp;
                struct sh_texture m;
                g.z_format = 0;
                if (gpu3d_targets(&g, 1, RT_W, RT_H, NV_G80_SURFACE_FORMAT_RGBA32_FLOAT, 16, 0)) goto out;
                cur_fp = -1;
                if (use_fp(FP_SHADOW)) goto out;
                for (i = 0; i < CW * CH; i++) {
                    t.rgba[0][4 * i] = t.d[0][i];
                    t.rgba[0][4 * i + 1] = t.rgba[0][4 * i + 2] = t.rgba[0][4 * i + 3] = 0.0f;
                }
                memset(&sp, 0, sizeof sp);
                sp.sw = SW_L;
                sp.filter = G3D_FILTER_NEAREST;
                sp.wrap = G3D_WRAP_EDGE;
                sp.compare = GL_LEQUAL;
                ncs = 0;
                for (i = 0; i < ZW * ZH; i += 3) {
                    u32 x = i % ZW, y = i / ZW;
                    float s = ((float)x + 0.5f) / CW, tt = ((float)y + 0.5f) / CH, d = t.d[0][y * CW + x];
                    add(s, tt, d);
                    add(s, tt, nextafterf(d, 2.0f));
                }
                bind(&t, &sp);
                model_of(&m, &t, &sp);
                if (run(FP_SHADOW, &m)) { say(0, "gdepth copy: sampling: no fence"); goto out; }
                report("copy: the copied level sampled with GL_LEQUAL at its depths and the float above", 0.0f);
            }
        }
out:
    g.z_format = 0;
    gpu3d_targets(&g, 1, RT_W, RT_H, NV_G80_SURFACE_FORMAT_RGBA32_FLOAT, 16, 0);
    cur_fp = -1;
    tex_free(&t);
    free(z);
    free(z2);
}

/* ------------------------------------------------------------ the run */

int gdepth_run(struct nv50_core *c, int argc, char **argv, unsigned *nchecks, unsigned *nfails)
{
    const char *part = NULL;
    u32 s, k;
    int i;
    core = c;
    checks = nchecks;
    fails = nfails;
    lost = 0;
    cur_fp = -1;
    for (i = 0; i < argc; i++)
        if (!strncmp(argv[i], "part=", 5)) part = argv[i] + 5;
    memset(fpm, 0, sizeof fpm);
    memset(tex, 0, sizeof tex);
    cs = NULL;
    stage = NULL;
    if (programs()) { say(0, "gdepth: the programs"); goto progs; }
    if (gpu3d_open(&g, core)) { say(0, "gdepth: a channel and the 3D state"); goto progs; }
    if (!(cs = (struct cs *)malloc(MAXC * sizeof *cs)) || !(stage = nv50_bo_new_kernel(core, STAGE_SIZE, 0)) || !stage->cpu) {
        say(0, "gdepth: memory");
        goto done;            /* frees what was allocated */
    }
    if (gpu3d_targets(&g, 1, RT_W, RT_H, NV_G80_SURFACE_FORMAT_RGBA32_FLOAT, 16, 0)) {
        say(0, "gdepth: the target");
        goto done;
    }
    gr0 = core->gr_intrs;
    for (s = 0; s < S_COUNT; s++) {
        char what[200];
        u32 bad;
        if (tex_make(&tex[s], s, TW, TH, 1, 0)) { say(0, "gdepth: a texture"); goto done; }
        bad = tex_raw_bad(&tex[s], 0);
        if (!st_pitch(s)) {
            snprintf(what, sizeof what, "gdepth storage %s: M2MF wrote the 16 x 16 depths where g3d_tex_level says (%u differ)",
                     st_name[s], bad);
            say(!bad, what);
        }
    }
    if (!part || !strcmp(part, "coords")) part_coords();
    if (!lost && (!part || !strcmp(part, "nearest"))) part_nearest();
    if (!lost && (!part || !strcmp(part, "swizzle"))) part_swizzle();
    if (!lost && (!part || !strcmp(part, "funcs"))) part_funcs();
    if (!lost && (!part || !strcmp(part, "linear"))) part_linear();
    if (!lost && (!part || !strcmp(part, "border"))) part_border();
    if (!lost && (!part || !strcmp(part, "clamp"))) part_clamp();
    if (!lost && (!part || !strcmp(part, "off"))) part_off();
    if (!lost && (!part || !strcmp(part, "1d"))) part_1d();
    if (!lost && (!part || !strcmp(part, "level"))) part_level();
    if (!lost && (!part || !strcmp(part, "copy"))) part_copy();
    if (!lost && gr_errors()) say(0, "gdepth: PGRAPH reported errors (the core's log is above)");
done:
    for (s = 0; s < S_COUNT; s++) tex_free(&tex[s]);
    if (stage) nv50_bo_free(core, stage->handle, 0, 0);
    stage = NULL;
    free(cs);
    cs = NULL;
    gpu3d_close(&g);
progs:
    for (k = 0; k < FP_COUNT; k++) {
        ir_module_fini(&fpm[k]);
        sh_program_free(&fp[k]);
    }
    sh_program_free(&vp);
    return 0;
}
