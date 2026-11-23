/* SPDX-License-Identifier: MIT */
/*
 * gdxt.c - gl-gpu gdxt: S3TC storage on the card (docs/history/plans/s3tc-plan.md
 * WP2, measurements T1-T5). No GL here: the probe drives pushbuf/
 * (g3d_tex.h's block chains and TIC, pb_nv50.h's 2D surfaces) on the
 * shader runner's small 3D driver (shader/tests/gpu/gpu3d.c), as g3d3d.c
 * does for the 3D textures, and judges every sampled texel with gl/'s
 * decoder (gl/dxtc.c gl_dxt_decode, the card's decode by docs/hw/3d.md
 * "Formats"), every byte with the fake's layout (gl/tests/fake.c).
 *
 * The four storages of gl/ (GL_TH_DXT1_RGB, _DXT1, _DXT3, _DXT5 as
 * G3D_TF_DXT1_RGB, _DXT1, _DXT3, _DXT5). For each chain (1 x 1 to 256 x
 * 256, 64 x 4, 4 x 64) and write path:
 *   1. every level of the chain is filled with blocks (random bytes, and
 *      every fourth block one of T1-T3's: a three-colour block with index
 *      3, a DXT5 alpha block in six-value mode with indices 6 and 7, a DXT3
 *      or DXT5 colour block with c0 <= c1) through one path:
 *        2d     the 2D engine's raw copy of the rows of blocks as BGRA8
 *               pixels (2 a DXT1 block, 4 a DXT3/5 block) from a 64-byte
 *               pitch, the level described as bx * bytes / 4 x by pixels of
 *               its tile mode: what gl/tex.c gl_tex_put_blocks sends (T5)
 *        m2mf   M2MF's block-linear output (Mesa's nv50_m2mf_transfer_rect,
 *               how Mesa uploads compressed levels: T5's fallback)
 *        cpu    the CPU through the buffer's mapping at the fake's formula
 *   2. raw: the buffer equals the fake's layout byte for byte;
 *   3. nearest: a TWO_D TIC samples every texel of every level (the level
 *      by the sampler's LOD clamp) at its centre; each must be gl/'s
 *      decode of its block exactly (T1-T4: levels of 2 x 2 and 1 x 1, the
 *      last column and row of blocks);
 *   4. sub-rectangle: blocks at block offsets rewritten, 2 and 3 again;
 *   5. read: every level and a sub-rectangle read back raw by the 2D
 *      engine and by M2MF, byte for byte (T5).
 * Then the decode tables (T1-T3): one 1024 x 1024 level a storage whose
 * 65536 blocks are block k = (k & 255, k >> 8): every pair of endpoints of
 * each colour channel (red's from k's bits 0-9, green's 4-15, blue's
 * 6-15) in the mode the pair gives, the indices (texel i: (i + k) & 3),
 * DXT3's nibbles (i + k) & 15, DXT5's (alpha0, alpha1) = (k >> 8, k & 255)
 * with every index twice: 1048576 texels sampled, each judged exactly,
 * the mismatches counted by channel and (DXT5) by mode and index.
 *
 * Arguments (after `gdxt`): fmt=<name> path=<name> size=<index> narrow
 * the chains; `tables` runs the decode tables only; dump=<dir> writes
 * each table's sampled texels (RGBA, 1024 x 1024, rows from t = 0) as
 * <dir>/gdxt-<fmt>.rgba for a closer look.
 *
 * Output as gl-gpu's: "gl-gpu: ok   gdxt ..." / "gl-gpu: FAIL gdxt ..."
 * and "gl-gpu: info gdxt ..." lines.
 */
#include "gdxt.h"
#include "gpu3d.h"
#include "g3d.h"
#include "g3d_tex.h"
#include "pb_nv50.h"
#include "fake.h"
#include "dxtc.h"
#include "dxtref.h"
#include "ir/ir.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_m2mf.h"
#include "hw/nv50_defs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RT_W 512u
#define RT_H 512u
#define STAGE_SIZE (16u << 20)
#define BG 0xa5u
#define TAB_W 1024u                 /* the decode tables' level: 256 x 256 blocks */

enum { P_2D, P_M2MF, P_CPU, P_COUNT };
static const char *const path_name[P_COUNT] = { "2d", "m2mf", "cpu" };

struct fmt {
    const char *name;
    u32 tf;                         /* G3D_TF_* */
    u32 th;                         /* gl/'s storage (enum gl_th), gl_dxt_decode's */
    int ref;                        /* dxtref's format */
};
static const struct fmt fmts[4] = {
    { "dxt1-rgb", G3D_TF_DXT1_RGB, GL_TH_DXT1_RGB, DXTREF_DXT1_RGB },
    { "dxt1", G3D_TF_DXT1, GL_TH_DXT1, DXTREF_DXT1 },
    { "dxt3", G3D_TF_DXT3, GL_TH_DXT3, DXTREF_DXT3 },
    { "dxt5", G3D_TF_DXT5, GL_TH_DXT5, DXTREF_DXT5 },
};
#define NFMT 4u

/* ------------------------------------------------------------ state */

static struct nv50_core *core;
static struct gpu3d g;
static struct nv50_bo *stage;
static u32 stage_used;
static struct sh_program vp, fp;
static struct sh_nv50_linkage lk;
static u32 hw_pos, hw_tex, nattr;
static unsigned *checks, *fails;
static u32 gr0;
static int lost;
static u32 ref_differs;             /* texels where gl/'s decoder and dxtref's card model disagree */

struct tex {
    const struct fmt *F;
    const struct g3d_tex_fmt *f;
    u32 w, h, n;
    struct nv50_bo *bo;
    u32 size;
    struct g3d_tex_level lv[G3D_TEX_MAX_LEVELS];
    u8 *want;                       /* the buffer as the fake's formula lays it out */
};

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
    stage_used = 0;
    return 0;
}

static void land(const void *p, size_t n)
{
    volatile const u8 *q = (volatile const u8 *)p;
    if (n) (void)q[n - 1];
}

static u32 mix32(u32 v)
{
    v ^= v >> 15;
    v *= 0x2c1b3c6du;
    v ^= v >> 12;
    v *= 0x297a2d39u;
    v ^= v >> 15;
    return v;
}

static u32 minify(u32 v, u32 l) { return v >> l ? v >> l : 1; }

/* where the fake's formula puts block (x, y) of level l, from the texture's start */
static u32 want_off(const struct tex *t, u32 l, u32 x, u32 y)
{
    const struct g3d_tex_level *lv = &t->lv[l];
    return lv->offset + (u32)fake_surf_off(lv->pitch, t->f->bpb, lv->tile_mode, x, y);
}

/* the bytes of block (x, y) of level l, generation gen: random, and every
 * fourth one of T1-T3's */
static void block_of(const struct tex *t, u32 l, u32 x, u32 y, u32 gen, u8 *o)
{
    u32 v = mix32((x + 1) * 2654435761u ^ (y + 1) * 0x9e3779b1u ^ (l + 1) * 0xc2b2ae35u ^ (gen + 1) * 0x27d4eb2fu), k;
    u8 *c = t->f->bpb == 16 ? o + 8 : o;
    for (k = 0; k < t->f->bpb; k++) o[k] = (u8)mix32(v + k * 0x85ebca6bu);
    if ((v & 3) != 3) return;
    /* the colour block with c0 <= c1 (three-colour in DXT1, T1; T3 in DXT3/5),
     * every index 3 at least four times */
    if ((c[0] | (u32)c[1] << 8) > (c[2] | (u32)c[3] << 8)) {
        u8 s0 = c[0], s1 = c[1];
        c[0] = c[2]; c[1] = c[3]; c[2] = s0; c[3] = s1;
    }
    c[4] |= 0xc3;
    c[6] |= 0x0c;
    if (t->F->th == GL_TH_DXT5) {       /* six-value mode with indices 6 and 7 */
        if (o[0] > o[1]) { u8 s = o[0]; o[0] = o[1]; o[1] = s; }
        o[2] = (u8)(o[2] & ~7u) | 6u;   /* texel 0: index 6 */
        o[2] = (u8)(o[2] & ~0x38u) | 7u << 3;   /* texel 1: index 7 */
    }
}

/* ------------------------------------------------------------ writes and reads */

static u8 *stage_get(u32 pitch, u32 h, gpu_addr *gpu)
{
    u32 need = (pitch * h + 255u) & ~255u;
    u8 *p;
    if (need > STAGE_SIZE) return NULL;
    if (stage_used + need > STAGE_SIZE && finish()) return NULL;
    p = (u8 *)stage->cpu + stage_used;
    *gpu = stage->gpu + stage_used;
    stage_used += need;
    return p;
}

/* Mesa nv50_m2mf_transfer_rect with one side level l (a 2D level, its
 * blocks the elements): bw x bh blocks at block (x, y) to or from a
 * pitch-linear buffer */
static void m2mf2d(const struct tex *t, u32 l, u32 x, u32 y, u32 bw, u32 bh, gpu_addr lin, u32 pitch, int out)
{
    struct pb *p = &g.bc.pb;
    const struct g3d_tex_level *lv = &t->lv[l];
    u32 cpp = t->f->bpb;
    gpu_addr a = t->bo->gpu + lv->offset;
    pb_space(p, 24);
    pb_begin(p, NV50_SUBCH_M2MF, out ? NV50_M2MF_LAYOUT_OUT : NV50_M2MF_LAYOUT_IN, 6);
    pb_push(p, 0);
    pb_push(p, lv->tile_mode);
    pb_push(p, lv->bx * cpp);
    pb_push(p, lv->by);
    pb_push(p, 1);
    pb_push(p, 0);
    pb_method1(p, NV50_SUBCH_M2MF, out ? NV50_M2MF_LAYOUT_IN : NV50_M2MF_LAYOUT_OUT, 1);
    pb_method1(p, NV50_SUBCH_M2MF, out ? NV50_M2MF_PITCH_IN : NV50_M2MF_PITCH_OUT, pitch);
    pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
    pb_push(p, (u32)((out ? lin : a) >> 32));
    pb_push(p, (u32)((out ? a : lin) >> 32));
    pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 2);
    pb_push(p, (u32)(out ? lin : a));
    pb_push(p, (u32)(out ? a : lin));
    pb_method1(p, NV50_SUBCH_M2MF, out ? NV50_M2MF_BLOCKLINEAR_POSITION_OUT : NV50_M2MF_BLOCKLINEAR_POSITION_IN,
               y << 16 | x * cpp);
    pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, 4);
    pb_push(p, bw * cpp);
    pb_push(p, bh);
    pb_push(p, (1u << 8) | 1u);
    pb_push(p, 0);
}

/* level l as the 2D engine's surface: its blocks as RAW32 pixels (gl/tex.c
 * gl_tex_put_blocks and the block read-back) */
static void surf_level(const struct tex *t, int src, u32 l)
{
    const struct g3d_tex_level *lv = &t->lv[l];
    pb_nv50_2d_surface_tiled(&g.bc.pb, src, t->bo->gpu + lv->offset, lv->tile_mode, lv->bx * t->f->bpb / t->f->cpb,
                             lv->by, t->f->copy);
}

/* writes blocks (x, y) + (bw, bh) of level l with generation gen through
 * `path`, and into t->want; 0, or 1: no fence */
static int write_rect(struct tex *t, u32 path, u32 l, u32 x, u32 y, u32 bw, u32 bh, u32 gen)
{
    struct pb *p = &g.bc.pb;
    u32 bpb = t->f->bpb, pitch = (bw * bpb + 63u) & ~63u, i, j, ppb = bpb / t->f->cpb;
    gpu_addr src = 0;
    u8 *s = NULL;
    if (path != P_CPU && !(s = stage_get(pitch, bh, &src))) return 1;
    for (j = 0; j < bh; j++)
        for (i = 0; i < bw; i++) {
            u8 b[16];
            block_of(t, l, x + i, y + j, gen, b);
            memcpy(t->want + want_off(t, l, x + i, y + j), b, bpb);
            if (path == P_CPU) memcpy((u8 *)t->bo->cpu + want_off(t, l, x + i, y + j), b, bpb);
            else memcpy(s + j * pitch + i * bpb, b, bpb);
        }
    if (path == P_CPU) {
        land((u8 *)t->bo->cpu + t->size - 1, 1);
        return 0;
    }
    land(s, pitch * bh);
    if (path == P_M2MF) {
        m2mf2d(t, l, x, y, bw, bh, src, pitch, 1);
    } else {
        pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS);
        surf_level(t, 0, l);
        pb_nv50_2d_surface(p, 1, src, pitch, bw * ppb, bh, t->f->copy);
        pb_nv50_2d_blit(p, x * ppb, y, bw * ppb, bh, 0, 0);
    }
    return 0;
}

static u32 raw_check(const struct tex *t, char *why, size_t n)
{
    u8 *got = (u8 *)malloc(t->size);
    u32 bad = 0, i, first = 0;
    if (!got) return 1;
    memcpy(got, t->bo->cpu, t->size);
    for (i = 0; i < t->size; i++)
        if (got[i] != t->want[i] && !bad++) first = i;
    if (bad) {
        u32 l = 0;
        while (l + 1 < t->n && t->lv[l + 1].offset <= first) l++;
        snprintf(why, n, "raw: %u of %u bytes differ, the first at +0x%x (level %u +0x%x): %02x, the layout has %02x", bad,
                 t->size, first, l, first - t->lv[l].offset, got[first], t->want[first]);
    }
    free(got);
    return bad;
}

/* every level and a sub-rectangle read back through `path` (2d or m2mf) */
static u32 read_back(const struct tex *t, u32 path, char *why, size_t n)
{
    struct pb *p = &g.bc.pb;
    u32 bad = 0, l, i, j, bpb = t->f->bpb, ppb = bpb / t->f->cpb, pass;
    for (pass = 0; pass < 2; pass++)
        for (l = 0; l < t->n; l++) {
            const struct g3d_tex_level *lv = &t->lv[l];
            u32 x = pass ? lv->bx / 3 : 0, y = pass ? lv->by / 3 : 0;
            u32 bw = pass ? (lv->bx + 1) / 2 : lv->bx, bh = pass ? (lv->by + 1) / 2 : lv->by;
            u32 pitch = (bw * bpb + 63u) & ~63u;
            gpu_addr dst;
            u8 *s;
            stage_used = 0;
            if (!(s = stage_get(pitch, bh, &dst))) return 1;
            memset(s, 0x5a, pitch * bh);
            land(s, pitch * bh);
            nv50_bar_flush(core);
            if (path == P_M2MF) {
                m2mf2d(t, l, x, y, bw, bh, dst, pitch, 0);
            } else {
                pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS);
                pb_nv50_2d_surface(p, 0, dst, pitch, bw * ppb, bh, t->f->copy);
                surf_level(t, 1, l);
                pb_nv50_2d_blit(p, 0, 0, bw * ppb, bh, x * ppb, y);
            }
            if (finish()) {
                snprintf(why, n, "read: no fence (the hang dump is above)");
                return 1;
            }
            for (j = 0; j < bh; j++)
                for (i = 0; i < bw; i++)
                    if (memcmp(s + j * pitch + i * bpb, t->want + want_off(t, l, x + i, y + j), bpb) && !bad++)
                        snprintf(why, n, "read: level %u %sblock (%u, %u): %02x.., the layout has %02x..", l,
                                 pass ? "sub-rectangle " : "", x + i, y + j, s[j * pitch + i * bpb],
                                 t->want[want_off(t, l, x + i, y + j)]);
        }
    return bad;
}

/* ------------------------------------------------------------ sampling */

/* TSC entry 1 + l: nearest, clamp to edge, the LOD clamped to level l */
static void tsc_write_all(void)
{
    u32 l;
    for (l = 0; l < G3D_TEX_MAX_LEVELS; l++) {
        struct g3d_sampler s;
        u32 k[8];
        memset(&s, 0, sizeof s);
        s.wrap_u = s.wrap_v = s.wrap_p = G3D_WRAP_EDGE;
        s.mag = s.min = G3D_FILTER_NEAREST;
        s.mip = G3D_MIP_NEAREST;
        s.min_lod = s.max_lod = (float)l;
        g3d_tsc_entry(k, &s);
        memcpy((u8 *)g.txc->cpu + G3D_TSC_OFF + 32 * (1 + l), k, 32);
    }
    land((u8 *)g.txc->cpu + G3D_TSC_OFF + 32 * G3D_TEX_MAX_LEVELS, 32);
}

static void tic_write(const struct tex *t)
{
    struct g3d_tic tic;
    u32 e[8];
    memset(&tic, 0, sizeof tic);
    tic.tic0 = t->f->tic0;
    tic.addr = t->bo->gpu;
    tic.target = G3D_TEX_2D;
    tic.tile_mode = t->lv[0].tile_mode;
    tic.width = t->w;
    tic.height = t->h;
    tic.depth = 1;
    tic.levels = t->n;
    g3d_tic_entry(e, &tic);
    memcpy(g.txc->cpu, e, 32);
    land(g.txc->cpu, 32);
    nv50_bar_flush(core);
    g3d_tex_flush(&g.bc.pb);
}

/* gl/'s decode of texel (x, y) of level l (and dxtref's card model beside it) */
static void decoded(const struct tex *t, u32 l, u32 x, u32 y, u8 o[4])
{
    u8 rgba[64], r2[64];
    const u8 *b = t->want + want_off(t, l, x / 4, y / 4);
    u32 k = (y % 4) * 4 + x % 4;
    gl_dxt_decode(t->F->th, b, rgba);
    dxtref_block(t->F->ref, DXTREF_CARD, b, r2);
    if (memcmp(rgba + 4 * k, r2 + 4 * k, 4)) ref_differs++;
    memcpy(o, rgba + 4 * k, 4);
}

/* a quad over target pixels [x0, x0 + w) x [y0, y0 + h) with texture
 * coordinates s0..s1, t0..t1 through sampler entry tsc */
static void quad(u32 tsc, u32 x0, u32 y0, u32 w, u32 h, float s0, float t0, float s1, float t1)
{
    struct gpu3d_vertex v[6];
    static const u32 cx[6] = { 0, 1, 1, 0, 1, 0 }, cy[6] = { 0, 0, 1, 0, 1, 1 };
    u32 k;
    memset(v, 0, sizeof v);
    for (k = 0; k < 6; k++) {
        v[k].a[hw_pos][0] = (float)(x0 + cx[k] * w);
        v[k].a[hw_pos][1] = (float)(y0 + cy[k] * h);
        v[k].a[hw_pos][3] = 1.0f;
        v[k].a[hw_tex][0] = cx[k] ? s1 : s0;
        v[k].a[hw_tex][1] = cy[k] ? t1 : t0;
        v[k].a[hw_tex][3] = 1.0f;
    }
    g3d_tex_bind(&g.bc.pb, 2, 0, 0, tsc);
    gpu3d_draw(&g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, v, 6, nattr);
}

static void clear_rt(void)
{
    static const float clear[4] = { 1.0f, 0.0f, 1.0f, 0.0f };
    gpu3d_clear(&g, clear);
}

/* the target's pixel (x, y) as RGBA */
static void pixel(u32 x, u32 y, u8 o[4])
{
    const u8 *p = (const u8 *)gpu3d_pixel(&g, 0, x, y);
    o[0] = p[2];
    o[1] = p[1];
    o[2] = p[0];
    o[3] = p[3];
}

/* every texel of every level, nearest, each level texel for pixel */
static u32 sample_all(const struct tex *t, char *why, size_t n)
{
    u32 bad = 0, l, x, y, px = 0, py = 0, ph = 0, l0 = 0, xs[G3D_TEX_MAX_LEVELS], ys[G3D_TEX_MAX_LEVELS];
    clear_rt();
    for (l = 0; l <= t->n; l++) {
        u32 lw = l < t->n ? minify(t->w, l) : 0, lh = l < t->n ? minify(t->h, l) : 0;
        if (px + lw > RT_W) { px = 0; py += ph; ph = 0; }
        if (l == t->n || py + lh > RT_H) {      /* the target is full (or done): judge what is on it */
            u32 m;
            if (finish()) {
                snprintf(why, n, "nearest: no fence (the hang dump is above)");
                return bad + 1;
            }
            for (m = l0; m < l; m++)
                for (y = 0; y < minify(t->h, m); y++)
                    for (x = 0; x < minify(t->w, m); x++) {
                        u8 want[4], got[4];
                        decoded(t, m, x, y, want);
                        pixel(xs[m] + x, ys[m] + y, got);
                        if (memcmp(want, got, 4) && !bad++)
                            snprintf(why, n, "nearest: level %u texel (%u, %u): rgba %02x%02x%02x%02x, the decode "
                                     "%02x%02x%02x%02x", m, x, y, got[0], got[1], got[2], got[3], want[0], want[1],
                                     want[2], want[3]);
                    }
            if (l == t->n) break;
            clear_rt();
            px = py = ph = 0;
            l0 = l;
        }
        xs[l] = px;
        ys[l] = py;
        quad(1 + l, px, py, lw, lh, 0.0f, 0.0f, 1.0f, 1.0f);
        px += lw;
        if (lh > ph) ph = lh;
    }
    return bad;
}

/* ------------------------------------------------------------ a chain */

static struct nv50_bo *tex_bo(u32 size)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    struct nv50_bo *b;
    memset(&in, 0, sizeof in);
    in.size = size;
    in.align = 4096;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.memtype = G3D_TEX_KIND;
    in.layout = NV50_BO_LAYOUT_BLOCK;
    in.flags = NV50_BO_FLAG_CPU_MAP;
    if (nv50_bo_alloc(core, &in, 0, &out) != NV50_OK || !(b = nv50_bo_lookup(core, out.handle))) return NULL;
    if (!b->cpu) {
        nv50_bo_free(core, out.handle, 0, 0);
        return NULL;
    }
    return b;
}

static int tex_make(struct tex *t, const struct fmt *F, u32 w, u32 h, u32 nlvl)
{
    u32 l, size;
    memset(t, 0, sizeof *t);
    t->F = F;
    t->f = &g3d_tex_fmts[F->tf];
    t->w = w;
    t->h = h;
    t->n = nlvl ? nlvl : g3d_tex_levels(w, h);
    for (l = 0; l < t->n; l++) g3d_tex_level(t->f, w, h, l, &t->lv[l]);
    size = (g3d_tex_size(t->f, w, h, t->n, 1) + 4095u) & ~4095u;
    if (!(t->want = (u8 *)malloc(size)) || !(t->bo = tex_bo(size))) {
        free(t->want);
        return 1;
    }
    t->size = size;                     /* the page's rest is checked too */
    memset(t->want, BG, size);
    memset(t->bo->cpu, BG, size);
    land((u8 *)t->bo->cpu + size - 1, 1);
    nv50_bar_flush(core);
    return 0;
}

static void tex_free(struct tex *t)
{
    if (t->bo) nv50_bo_free(core, t->bo->handle, 0, 0);
    free(t->want);
}

#define R_RAW 1u
#define R_NEAREST 2u
#define R_SUB 4u
#define R_READ 8u
#define R_ERR 16u

static u32 run_chain(const struct fmt *F, u32 w, u32 h, u32 path, char *why, size_t n)
{
    struct tex t;
    u32 l, res = 0, bad;
    char w2[200];
    why[0] = 0;
    if (tex_make(&t, F, w, h, 0)) {
        snprintf(why, n, "no memory");
        return R_ERR;
    }
    gr_errors();
    tic_write(&t);
    for (l = 0; l < t.n; l++)
        if (write_rect(&t, path, l, 0, 0, t.lv[l].bx, t.lv[l].by, 0)) goto hung;
    if (finish()) goto hung;
    g3d_tex_flush(&g.bc.pb);
    if (raw_check(&t, w2, sizeof w2)) { res |= R_RAW; if (!why[0]) snprintf(why, n, "%s", w2); }
    if (sample_all(&t, w2, sizeof w2)) { res |= R_NEAREST; if (!why[0]) snprintf(why, n, "%s", w2); }
    if (lost) goto hung;
    /* blocks at block offsets in every level */
    for (l = 0; l < t.n; l++) {
        const struct g3d_tex_level *lv = &t.lv[l];
        if (write_rect(&t, path, l, lv->bx / 3, lv->by / 3, (lv->bx + 1) / 2, (lv->by + 1) / 2, 1)) goto hung;
    }
    if (finish()) goto hung;
    g3d_tex_flush(&g.bc.pb);
    bad = raw_check(&t, w2, sizeof w2);
    if (!bad) bad = sample_all(&t, w2, sizeof w2);
    if (bad) { res |= R_SUB; if (!why[0]) snprintf(why, n, "sub-rectangle: %s", w2); }
    if (read_back(&t, P_2D, w2, sizeof w2)) { res |= R_READ; if (!why[0]) snprintf(why, n, "2d %s", w2); }
    if (read_back(&t, P_M2MF, w2, sizeof w2)) { res |= R_READ; if (!why[0]) snprintf(why, n, "m2mf %s", w2); }
    if (finish()) goto hung;
    if (gr_errors()) {
        res |= R_ERR;
        if (!why[0]) snprintf(why, n, "PGRAPH reported an error (the core's log is above)");
    }
    goto out;
hung:
    res |= R_ERR;
    if (!why[0]) snprintf(why, n, "no fence (the hang dump is above)");
out:
    tex_free(&t);
    return res;
}

/* ------------------------------------------------------------ the decode tables (T1-T3) */

/* block k of a table: every endpoint pair of each channel, every index */
static void table_block(const struct fmt *F, u32 k, u8 *o)
{
    u32 r0 = k & 31, r1 = (k >> 5) & 31, g0 = (k >> 4) & 63, g1 = (k >> 10) & 63, b0 = (k >> 6) & 31, b1 = (k >> 11) & 31;
    u32 c0 = r0 << 11 | g0 << 5 | b0, c1 = r1 << 11 | g1 << 5 | b1, bits = 0, i;
    u8 *c = F->th == GL_TH_DXT3 || F->th == GL_TH_DXT5 ? o + 8 : o;
    for (i = 0; i < 16; i++) bits |= ((i + k) & 3u) << 2 * i;
    c[0] = (u8)c0; c[1] = (u8)(c0 >> 8); c[2] = (u8)c1; c[3] = (u8)(c1 >> 8);
    c[4] = (u8)bits; c[5] = (u8)(bits >> 8); c[6] = (u8)(bits >> 16); c[7] = (u8)(bits >> 24);
    if (F->th == GL_TH_DXT3) {
        for (i = 0; i < 8; i++) o[i] = (u8)(((2 * i + k) & 15u) | ((2 * i + 1 + k) & 15u) << 4);
    } else if (F->th == GL_TH_DXT5) {
        u32 lo = 0, hi = 0;
        o[0] = (u8)(k >> 8);
        o[1] = (u8)k;
        for (i = 0; i < 8; i++) {
            lo |= ((i + k) & 7u) << 3 * i;
            hi |= ((i + 8 + k) & 7u) << 3 * i;
        }
        o[2] = (u8)lo; o[3] = (u8)(lo >> 8); o[4] = (u8)(lo >> 16);
        o[5] = (u8)hi; o[6] = (u8)(hi >> 8); o[7] = (u8)(hi >> 16);
    }
}

static u32 run_table(const struct fmt *F, const char *dump, char *why, size_t n)
{
    struct tex t;
    u32 k, tx, ty, x, y, bad = 0, chan[4] = { 0, 0, 0, 0 }, maxd[4] = { 0, 0, 0, 0 };
    u32 amode[2][8], three_black = 0, three_n = 0, c4mode = 0, c4n = 0;
    u8 *pic = NULL;
    FILE *fo = NULL;
    why[0] = 0;
    memset(amode, 0, sizeof amode);
    if (tex_make(&t, F, TAB_W, TAB_W, 1)) {
        snprintf(why, n, "no memory");
        return 1;
    }
    for (k = 0; k < 65536u; k++) {
        u8 b[16];
        table_block(F, k, b);
        memcpy(t.want + want_off(&t, 0, k & 255u, k >> 8), b, t.f->bpb);
        memcpy((u8 *)t.bo->cpu + want_off(&t, 0, k & 255u, k >> 8), b, t.f->bpb);
    }
    land((u8 *)t.bo->cpu + t.size - 1, 1);
    nv50_bar_flush(core);
    if (dump) pic = (u8 *)malloc(TAB_W * TAB_W * 4);
    tic_write(&t);
    for (ty = 0; ty < TAB_W / RT_H; ty++)
        for (tx = 0; tx < TAB_W / RT_W; tx++) {
            clear_rt();
            quad(1, 0, 0, RT_W, RT_H, (float)(tx * RT_W) / TAB_W, (float)(ty * RT_H) / TAB_W, (float)((tx + 1) * RT_W) / TAB_W,
                 (float)((ty + 1) * RT_H) / TAB_W);
            if (finish()) {
                snprintf(why, n, "no fence (the hang dump is above)");
                tex_free(&t);
                free(pic);
                return 1;
            }
            for (y = 0; y < RT_H; y++)
                for (x = 0; x < RT_W; x++) {
                    u32 X = tx * RT_W + x, Y = ty * RT_H + y, c, off = 0;
                    u8 want[4], got[4];
                    const u8 *b = t.want + want_off(&t, 0, X / 4, Y / 4);
                    u32 kb = (X / 4) | (Y / 4) << 8, ti = (Y % 4) * 4 + X % 4;
                    decoded(&t, 0, X, Y, want);
                    pixel(x, y, got);
                    if (pic) memcpy(pic + (Y * TAB_W + X) * 4, got, 4);
                    for (c = 0; c < 4; c++) {
                        u32 d = got[c] > want[c] ? got[c] - want[c] : want[c] - got[c];
                        if (d) { chan[c]++; off = 1; }
                        if (d > maxd[c]) maxd[c] = d;
                    }
                    if (F->th == GL_TH_DXT5 && got[3] != want[3]) {
                        u32 lo = b[2] | (u32)b[3] << 8 | (u32)b[4] << 16, hi = b[5] | (u32)b[6] << 8 | (u32)b[7] << 16;
                        u32 idx = (ti < 8 ? lo >> 3 * ti : hi >> 3 * (ti - 8)) & 7u;
                        amode[b[0] > b[1] ? 0 : 1][idx]++;
                    }
                    /* T1: index 3 of a three-colour DXT1 block; T3: DXT3/5 with c0 <= c1 */
                    {
                        const u8 *cb = t.f->bpb == 16 ? b + 8 : b;
                        u32 c0 = cb[0] | (u32)cb[1] << 8, c1 = cb[2] | (u32)cb[3] << 8;
                        u32 idx = (cb[4 + ti / 4] >> 2 * (ti % 4)) & 3u;
                        if (c0 <= c1 && idx == 3 && t.f->bpb == 8) {
                            three_n++;
                            if (!got[0] && !got[1] && !got[2] && got[3] == (F->th == GL_TH_DXT1 ? 0 : 255)) three_black++;
                        }
                        if (c0 <= c1 && t.f->bpb == 16) {
                            c4n++;
                            if (!memcmp(got, want, 3)) c4mode++;
                        }
                    }
                    if (off && !bad++)
                        snprintf(why, n, "block %u texel %u: rgba %02x%02x%02x%02x, the decode %02x%02x%02x%02x", kb, ti, got[0],
                                 got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
                }
        }
    printf("gl-gpu: info gdxt %s table: %u of %u texels differ from gl/'s decode; by channel r %u g %u b %u a %u, the "
           "largest difference %u %u %u %u\n", F->name, bad, TAB_W * TAB_W, chan[0], chan[1], chan[2], chan[3], maxd[0],
           maxd[1], maxd[2], maxd[3]);
    if (t.f->bpb == 8)
        printf("gl-gpu: info gdxt %s T1: index 3 of a three-colour block sampled (0, 0, 0, %u) at %u of %u texels\n",
               F->name, F->th == GL_TH_DXT1 ? 0u : 1u, three_black, three_n);
    else
        printf("gl-gpu: info gdxt %s T3: colour blocks with c0 <= c1 decoded in four-colour mode at %u of %u texels\n",
               F->name, c4mode, c4n);
    if (F->th == GL_TH_DXT5) {
        u32 i;
        for (i = 0; i < 2; i++)
            printf("gl-gpu: info gdxt dxt5 T2: %s mode, alpha differing by index 0-7: %u %u %u %u %u %u %u %u\n",
                   i ? "six-value" : "eight-value", amode[i][0], amode[i][1], amode[i][2], amode[i][3], amode[i][4],
                   amode[i][5], amode[i][6], amode[i][7]);
    }
    if (pic) {
        char path[512];
        snprintf(path, sizeof path, "%s/gdxt-%s.rgba", dump, F->name);
        if ((fo = fopen(path, "wb")) != NULL) {
            fwrite(pic, 1, TAB_W * TAB_W * 4, fo);
            fclose(fo);
            printf("gl-gpu: info gdxt %s table written to %s\n", F->name, path);
        }
        free(pic);
    }
    tex_free(&t);
    return bad;
}

/* ------------------------------------------------------------ programs */

static int programs(void)
{
    struct sh_ir_module m;
    struct sh_diag dg;
    struct ir_inst *in;
    s32 a, b, o, tmp;
    u32 i;
    int r;
    if (ir_module_init(&m, SH_STAGE_PIXEL)) return 1;
    m.sampler_target[0] = IR_TEX_2D;
    m.sampler_mask = 1;
    tmp = ir_new_temp(&m);
    a = ir_input_slot(&m, IR_SEM_TEXCOORD, 0);
    o = ir_output_slot(&m, IR_SEM_COLOR, 0);
    in = ir_emit(&m, IR_OP_TEX);
    in->dst = ir_dst_reg(IR_FILE_TEMP, tmp, 15);
    in->src[0] = ir_src_reg(IR_FILE_INPUT, a);
    in->sampler = 0;
    in->tex_target = IR_TEX_2D;
    in = ir_emit(&m, IR_OP_MOV);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 15);
    in->src[0] = ir_src_reg(IR_FILE_TEMP, tmp);
    ir_compute_usage(&m);
    r = ir_validate(&m, &dg) || sh_nv50_compile(&m, &fp, &dg);
    ir_module_fini(&m);
    if (r) { printf("gl-gpu: gdxt: pixel program: %s\n", dg.msg); return 1; }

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
    if (r) { ir_module_fini(&m); printf("gl-gpu: gdxt: vertex program: %s\n", dg.msg); return 1; }
    hw_pos = hw_tex = 0xff;
    for (i = 0; i < vp.nv50.ninput; i++) {
        if ((s32)vp.nv50.in[i].ir_slot == a) hw_pos = vp.nv50.in[i].hw;
        if ((s32)vp.nv50.in[i].ir_slot == b) hw_tex = vp.nv50.in[i].hw;
    }
    ir_module_fini(&m);
    if (hw_pos != 0 || hw_tex >= GPU3D_MAX_ATTR) { printf("gl-gpu: gdxt: vertex inputs at %u, %u\n", hw_pos, hw_tex); return 1; }
    nattr = hw_tex + 1;
    if (sh_nv50_link(&vp, &fp, &lk, &dg)) { printf("gl-gpu: gdxt: link: %s\n", dg.msg); return 1; }
    return 0;
}

/* ------------------------------------------------------------ the run */

static const struct { u16 w, h; } sizes[] = {
    { 1, 1 }, { 2, 2 }, { 4, 4 }, { 8, 8 }, { 16, 16 }, { 32, 32 }, { 64, 64 }, { 128, 128 }, { 256, 256 },
    { 64, 4 }, { 4, 64 }, { 256, 8 }, { 2, 32 },
};
#define NSIZES (sizeof sizes / sizeof sizes[0])

static const char *res_text(u32 res, char *b, size_t n)
{
    static const char *const nm[5] = { "raw", "nearest", "sub-rectangle", "read", "error" };
    u32 k;
    b[0] = 0;
    for (k = 0; k < 5; k++)
        if (res & (1u << k)) snprintf(b + strlen(b), n - strlen(b), "%s%s", b[0] ? ", " : "", nm[k]);
    return b;
}

int gdxt_run(struct nv50_core *c, int argc, char **argv, unsigned *nchecks, unsigned *nfails)
{
    static u32 pass[P_COUNT][NFMT], total[P_COUNT][NFMT];
    u32 s, f, p;
    char why[240], what[480], rb[80];
    const char *only_fmt = NULL, *only_path = NULL, *dump = NULL;
    int only_size = -1, i, tables_only = 0;
    core = c;
    checks = nchecks;
    fails = nfails;
    for (i = 0; i < argc; i++) {
        if (!strncmp(argv[i], "fmt=", 4)) only_fmt = argv[i] + 4;
        if (!strncmp(argv[i], "path=", 5)) only_path = argv[i] + 5;
        if (!strncmp(argv[i], "size=", 5)) only_size = atoi(argv[i] + 5);
        if (!strncmp(argv[i], "dump=", 5)) dump = argv[i] + 5;
        if (!strcmp(argv[i], "tables")) tables_only = 1;
    }
    if (programs()) { say(0, "gdxt: the program pair"); return 1; }
    if (gpu3d_open(&g, core)) { say(0, "gdxt: a channel and the 3D state"); return 1; }
    if (!(stage = nv50_bo_new_kernel(core, STAGE_SIZE, 0)) || !stage->cpu) {
        say(0, "gdxt: the staging buffer");
        gpu3d_close(&g);
        return 1;
    }
    if (gpu3d_targets(&g, 1, RT_W, RT_H, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, 0) || gpu3d_programs(&g, &vp, &fp, &lk)) {
        say(0, "gdxt: the target and the programs");
        goto done;
    }
    tsc_write_all();
    nv50_bar_flush(core);
    gr0 = core->gr_intrs;
    for (s = 0; s < NSIZES && !tables_only; s++)
        for (f = 0; f < NFMT; f++)
            for (p = 0; p < P_COUNT; p++) {
                u32 res;
                if (only_size >= 0 && (u32)only_size != s) continue;
                if (only_fmt && strcmp(only_fmt, fmts[f].name)) continue;
                if (only_path && strcmp(only_path, path_name[p])) continue;
                res = run_chain(&fmts[f], sizes[s].w, sizes[s].h, p, why, sizeof why);
                total[p][f]++;
                if (!res) pass[p][f]++;
                snprintf(what, sizeof what, "gdxt %ux%u %s %s (%u levels)%s%s%s%s", sizes[s].w, sizes[s].h, fmts[f].name,
                         path_name[p], g3d_tex_levels(sizes[s].w, sizes[s].h),
                         res ? ": wrong: " : ": raw, nearest, sub-rectangle, read (2d, m2mf)",
                         res ? res_text(res, rb, sizeof rb) : "", res ? "; " : "", res ? why : "");
                say(!res, what);
                if ((res & R_ERR) && lost) goto done;
            }
    for (p = 0; p < P_COUNT; p++)
        for (f = 0; f < NFMT; f++)
            if (total[p][f])
                printf("gl-gpu: info gdxt T5: path %-4s format %-8s: %u of %u chains right\n", path_name[p], fmts[f].name,
                       pass[p][f], total[p][f]);
    if (only_path || only_size >= 0) goto done;
    for (f = 0; f < NFMT && !lost; f++) {
        u32 bad;
        if (only_fmt && strcmp(only_fmt, fmts[f].name)) continue;
        bad = run_table(&fmts[f], dump, why, sizeof why);
        snprintf(what, sizeof what, "gdxt %s decode table: 1024x1024 texels of every endpoint pair and index%s%s",
                 fmts[f].name, bad ? ": wrong: " : ", each gl/'s decode exactly", bad ? why : "");
        say(!bad, what);
    }
    if (ref_differs) printf("gl-gpu: info gdxt: gl/'s decoder and dxtref's card model differ at %u texels\n", ref_differs);
done:
    nv50_bo_free(core, stage->handle, 0, 0);
    gpu3d_close(&g);
    sh_program_free(&vp);
    sh_program_free(&fp);
    return 0;
}
