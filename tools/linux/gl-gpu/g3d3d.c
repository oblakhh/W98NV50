/* SPDX-License-Identifier: MIT */
/*
 * g3d3d.c - gl-gpu g3d3d: 3D texture storage on the card, before gl/ uses
 * it (docs/history/plans/gl13-plan.md WP2, measurements M1-M3). No GL here: the
 * probe drives pushbuf/ (g3d_tex.h's 3D chain and TIC, pb_nv50.h's layered
 * 2D surface) on the shader runner's small 3D driver (shader/tests/gpu/
 * gpu3d.c: a channel, a render target, a program pair, immediate draws).
 *
 * For each texture (a size, a storage format, a write path):
 *   1. the chain is made in Mesa's layout (g3d_tex_level3d), its memory
 *      filled with a background byte, and every slice of every level is
 *      written with texels that name their level, slice, row and column,
 *      through one write path:
 *        2d-layer   the 2D engine, DST_DEPTH and DST_LAYER (M1's first path)
 *        2d-offset  the 2D engine, the slice's offset in the address, layer 0
 *                   (how Mesa's nv50_2d_texture_set addresses a source)
 *        m2mf       M2MF's block-linear output with DEPTH and POSITION_Z
 *                   (Mesa nv50_m2mf_transfer_rect; M1's first fallback)
 *        cpu        the CPU through the buffer's mapping at the fake's
 *                   formula (gl/tests/fake.c fake_surf_off3d; the second)
 *   2. raw: the buffer read through its mapping equals, byte for byte, the
 *      picture the fake's formula gives (the background where no texel
 *      lies: nothing is written outside the texels);
 *   3. nearest: a TIC of type THREE_D samples every texel of every slice
 *      of every level (the level by the sampler's LOD clamp), r at the
 *      slice's centre;
 *   4. between: with the linear filter and r between two slices the two
 *      texels' mean (M2);
 *   5. wrap-r: repeat, mirror, edge and border on r one slice before the
 *      first and after the last (M3);
 *   6. lod: the level the hardware picks itself when the largest axis is
 *      minified 2^l times (M2: a depth that halves, levels whose depth
 *      reached 1 before width and height or after them);
 *   7. sub-box: a box at odd offsets rewritten through the same path, then
 *      2 and 3 again;
 *   8. read: every slice (of a deep level: eight) and a sub-rectangle read
 *      back through the 2D engine with the slice's offset in the source's
 *      address and through M2MF's block-linear input. The 2D engine's
 *      SRC_LAYER takes only 0 (`srclayer` shows the DATA_ERROR).
 * One texture is also sampled into a 4x multisampled target.
 *
 * Output as gl-gpu's: "gl-gpu: ok   g3d3d ..." / "gl-gpu: FAIL g3d3d ..."
 * a texture, "gl-gpu: info g3d3d ..." the summary per path and format.
 */
#include "g3d3d.h"
#include "gpu3d.h"
#include "g3d.h"
#include "g3d_tex.h"
#include "pb_nv50.h"
#include "fake.h"
#include "ir/ir.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_m2mf.h"
#include "hw/nv50_defs.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RT_W 512u
#define RT_H 512u
#define STAGE_SIZE (32u << 20)
#define BG 0xa5u

enum { P_2D_LAYER, P_2D_OFFSET, P_M2MF, P_CPU, P_COUNT };
static const char *const path_name[P_COUNT] = { "2d-layer", "2d-offset", "m2mf", "cpu" };

/* the storages gl/ uses and the HAL's 16-bit ones: what a texel's bytes
 * sample as (r, g, b, a in [0, 1]) */
struct fmt {
    const char *name;
    struct g3d_tex_fmt f;
    void (*sampled)(const u8 *t, float o[4]);
    int border_known;               /* the border colour reaches the result unpermuted (M5 is WP7's) */
};

static void s_rgba8(const u8 *t, float o[4])
{
    u32 k;
    for (k = 0; k < 4; k++) o[k] = (float)t[k] / 255.0f;
}
/* a 5- or 6-bit component reads as its bits replicated into 8, over 255
 * (docs/hw/3d.md "Formats"), not as v / 31 */
static void s_565(const u8 *t, float o[4])
{
    u32 v = t[0] | (u32)t[1] << 8, r = v >> 11, gr = (v >> 5) & 63u, b = v & 31u;
    o[0] = (float)(r << 3 | r >> 2) / 255.0f;
    o[1] = (float)(gr << 2 | gr >> 4) / 255.0f;
    o[2] = (float)(b << 3 | b >> 2) / 255.0f;
    o[3] = 1.0f;
}
static void s_4444(const u8 *t, float o[4])
{
    u32 v = t[0] | (u32)t[1] << 8;
    o[0] = (float)((v >> 8) & 15u) / 15.0f;
    o[1] = (float)((v >> 4) & 15u) / 15.0f;
    o[2] = (float)(v & 15u) / 15.0f;
    o[3] = (float)(v >> 12) / 15.0f;
}
static void s_l8(const u8 *t, float o[4])
{
    o[0] = o[1] = o[2] = (float)t[0] / 255.0f;
    o[3] = 1.0f;
}

#define NFMT 4u
static struct fmt fmts[NFMT];

static void fmts_init(void)
{
    /* gl/tex.c's L8: one byte, copied raw as R8_UNORM */
    static const struct g3d_tex_fmt l8 = { G3D_TIC0(R8, UNORM, UNORM, UNORM, UNORM, R, R, R, ONE_FLOAT), 1, 1,
                                           NV_G80_SURFACE_FORMAT_R8_UNORM, 1 };
    fmts[0].name = "rgba8";  fmts[0].f = g3d_tex_fmts[G3D_TF_RGBA8];  fmts[0].sampled = s_rgba8; fmts[0].border_known = 1;
    fmts[1].name = "b5g6r5"; fmts[1].f = g3d_tex_fmts[G3D_TF_B5G6R5]; fmts[1].sampled = s_565;
    fmts[2].name = "bgra4";  fmts[2].f = g3d_tex_fmts[G3D_TF_BGRA4];  fmts[2].sampled = s_4444;
    fmts[3].name = "l8";     fmts[3].f = l8;                           fmts[3].sampled = s_l8;
}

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
static int opt_srclayer;            /* also read through SRC_LAYER (the measurement of its error) */
static int lost;                    /* a fence did not come: the channel is gone */
static const float border[4] = { 0.25f, 0.5f, 0.75f, 1.0f };

/* a texture under test */
struct tex {
    const struct fmt *F;
    u32 w, h, d, n;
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

/* PGRAPH errors and traps since the last call (the core logs each) */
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

/* the texel at (x, y, z) of level l, generation gen: bpb bytes that name
 * their place */
static void texel(const struct tex *t, u32 l, u32 x, u32 y, u32 z, u32 gen, u8 *o)
{
    u32 v = (x + 1) * 2654435761u ^ (y + 1) * 0x9e3779b1u ^ (z + 1) * 0x85ebca6bu ^ (l + 1) * 0xc2b2ae35u ^ gen * 0x27d4eb2fu;
    u32 k;
    v ^= v >> 15;
    v *= 0x2c1b3c6du;
    v ^= v >> 12;
    v *= 0x297a2d39u;
    v ^= v >> 15;
    for (k = 0; k < t->F->f.bpb; k++) o[k] = (u8)(v >> (8 * k));
}

static u32 minify(u32 v, u32 l) { return v >> l ? v >> l : 1; }

/* where the fake's formula puts a texel, from the texture's start */
static u32 want_off(const struct tex *t, u32 l, u32 x, u32 y, u32 z)
{
    const struct g3d_tex_level *lv = &t->lv[l];
    return lv->offset + (u32)fake_surf_off3d(lv->pitch, t->F->f.bpb, lv->tile_mode, lv->by, x, y, z);
}

/* ------------------------------------------------------------ writes and reads */

/* stage bytes for w x h texels at a 64-byte pitch; NULL: the stage is
 * full (finish first) */
static u8 *stage_get(u32 pitch, u32 h, gpu_addr *gpu)
{
    u32 need = (pitch * h + 255u) & ~255u;
    u8 *p;
    if (stage_used + need > STAGE_SIZE) {
        if (finish()) return NULL;
    }
    p = (u8 *)stage->cpu + stage_used;
    *gpu = stage->gpu + stage_used;
    stage_used += need;
    return p;
}

/* Mesa nv50_m2mf_transfer_rect with one side slice z of a 3D level: bw
 * x bh texels at (x, y) to or from a pitch-linear buffer */
static void m2mf3d(const struct tex *t, u32 l, u32 x, u32 y, u32 z, u32 bw, u32 bh, gpu_addr lin, u32 pitch, int out)
{
    struct pb *p = &g.bc.pb;
    const struct g3d_tex_level *lv = &t->lv[l];
    u32 cpp = t->F->f.bpb;
    gpu_addr a = t->bo->gpu + lv->offset;
    pb_space(p, 24);
    pb_begin(p, NV50_SUBCH_M2MF, out ? NV50_M2MF_LAYOUT_OUT : NV50_M2MF_LAYOUT_IN, 6);
    pb_push(p, 0);
    pb_push(p, lv->tile_mode);
    pb_push(p, lv->bx * cpp);
    pb_push(p, lv->by);
    pb_push(p, lv->depth);
    pb_push(p, z);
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

/* the 2D engine's surface for slice z of level l, by the layer or by the
 * slice's offset */
static void surf3d(const struct tex *t, int src, u32 l, u32 z, int by_offset)
{
    const struct g3d_tex_level *lv = &t->lv[l];
    gpu_addr a = t->bo->gpu + lv->offset;
    if (by_offset) pb_nv50_2d_surface_tiled3d(&g.bc.pb, src, a + g3d_tex_zslice(lv, z), lv->tile_mode, lv->depth, 0, lv->bx, lv->by,
                                              t->F->f.copy);
    else pb_nv50_2d_surface_tiled3d(&g.bc.pb, src, a, lv->tile_mode, lv->depth, z, lv->bx, lv->by, t->F->f.copy);
}

/* writes the box (x, y, z) + (bw, bh, bd) of level l with generation
 * gen through `path`, and into t->want; 0, or 1: no fence */
static int write_box(struct tex *t, u32 path, u32 l, u32 x, u32 y, u32 z, u32 bw, u32 bh, u32 bd, u32 gen)
{
    struct pb *p = &g.bc.pb;
    u32 bpb = t->F->f.bpb, pitch = (bw * bpb + 63u) & ~63u, i, j, k;
    for (k = 0; k < bd; k++) {
        gpu_addr src = 0;
        u8 *s = NULL;
        if (path != P_CPU && !(s = stage_get(pitch, bh, &src))) return 1;
        for (j = 0; j < bh; j++)
            for (i = 0; i < bw; i++) {
                u8 px[4];
                texel(t, l, x + i, y + j, z + k, gen, px);
                memcpy(t->want + want_off(t, l, x + i, y + j, z + k), px, bpb);
                if (path == P_CPU) memcpy((u8 *)t->bo->cpu + want_off(t, l, x + i, y + j, z + k), px, bpb);
                else memcpy(s + j * pitch + i * bpb, px, bpb);
            }
        if (path == P_CPU) continue;
        land(s, pitch * bh);
        if (path == P_M2MF) {
            m2mf3d(t, l, x, y, z + k, bw, bh, src, pitch, 1);
        } else {
            pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS);
            surf3d(t, 0, l, z + k, path == P_2D_OFFSET);
            pb_nv50_2d_surface(p, 1, src, pitch, bw, bh, t->F->f.copy);
            pb_nv50_2d_blit(p, x, y, bw, bh, 0, 0);
        }
    }
    if (path == P_CPU) land((u8 *)t->bo->cpu + t->size - 1, 1);
    return 0;
}

/* the buffer against the fake's picture: differing bytes */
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

/* ------------------------------------------------------------ sampling */

/* TSC entries: one per (wrap on r, filter, level); level `nolod`: the
 * hardware's own choice between the levels */
#define LV_AUTO G3D_TEX_MAX_LEVELS
static u32 tsc_index(u32 wrap, u32 linear, u32 lvl) { return 1 + (wrap * 2 + linear) * (G3D_TEX_MAX_LEVELS + 1) + lvl; }

static void tsc_write_all(void)
{
    u32 wrap, lin, lvl;
    for (wrap = 0; wrap < 6; wrap++)
        for (lin = 0; lin < 2; lin++)
            for (lvl = 0; lvl <= G3D_TEX_MAX_LEVELS; lvl++) {
                struct g3d_sampler s;
                u32 k[8];
                memset(&s, 0, sizeof s);
                s.wrap_u = s.wrap_v = G3D_WRAP_EDGE;
                s.wrap_p = wrap;
                s.mag = s.min = lin ? G3D_FILTER_LINEAR : G3D_FILTER_NEAREST;
                s.mip = G3D_MIP_NEAREST;
                s.min_lod = lvl == LV_AUTO ? 0.0f : (float)lvl;
                s.max_lod = lvl == LV_AUTO ? 15.0f : (float)lvl;
                memcpy(s.border, border, sizeof border);
                g3d_tsc_entry(k, &s);
                memcpy((u8 *)g.txc->cpu + G3D_TSC_OFF + 32 * tsc_index(wrap, lin, lvl), k, 32);
            }
    land((u8 *)g.txc->cpu + G3D_TSC_OFF + 32 * tsc_index(5, 1, LV_AUTO), 32);
}

static void tic_write(const struct tex *t)
{
    struct g3d_tic tic;
    u32 e[8];
    memset(&tic, 0, sizeof tic);
    tic.tic0 = t->F->f.tic0;
    tic.addr = t->bo->gpu;
    tic.target = G3D_TEX_3D;
    tic.tile_mode = t->lv[0].tile_mode;
    tic.width = t->w;
    tic.height = t->h;
    tic.depth = t->d;
    tic.levels = t->n;
    g3d_tic_entry(e, &tic);
    memcpy(g.txc->cpu, e, 32);
    land(g.txc->cpu, 32);
    nv50_bar_flush(core);
    g3d_tex_flush(&g.bc.pb);
}

/* A tile of the target: tw x th pixels at (x0, y0); pixel (i, j) samples
 * level l at texel i of axis ax and texel j of axis ay, the third axis
 * at texel `fix` (or between fix and fix2, or outside: the coordinate c3
 * says where); it must show texel (..) of slice / row / column `e1`, the
 * mean with `e2` (e2 >= 0), or the border colour (e1 < 0). */
struct tile {
    u32 x0, y0, tw, th, l, ax, ay;
    float c3;
    int e1, e2;
};
#define MAX_TILES 4096
static struct tile tiles[MAX_TILES];
static u32 ntiles, pen_x, pen_y, pen_h;

static void tiles_reset(void)
{
    static const float clear[4] = { 1.0f, 0.0f, 1.0f, 0.0f };
    ntiles = pen_x = pen_y = pen_h = 0;
    gpu3d_clear(&g, clear);
}

static u32 axis_size(const struct tex *t, u32 l, u32 a)
{
    return minify(a == 0 ? t->w : a == 1 ? t->h : t->d, l);
}

static void sampled_at(const struct tex *t, const struct tile *q, u32 i, u32 j, int third, float o[4])
{
    u32 c[3], a3 = 3 - q->ax - q->ay;
    c[q->ax] = i;
    c[q->ay] = j;
    c[a3] = (u32)third;
    t->F->sampled(t->want + want_off(t, q->l, c[0], c[1], c[2]), o);
}

/* compares the tiles drawn; returns the wrong pixels */
static u32 tiles_check(const struct tex *t, u32 tol, char *why, size_t n)
{
    u32 bad = 0, k, i, j, c, ex, ey;
    u32 nx = 1u << g.ms_x, ny = 1u << g.ms_y;
    if (!ntiles) return 0;
    if (finish()) {
        snprintf(why, n, "no fence after the draws (the hang dump is above)");
        return 1;
    }
    for (k = 0; k < ntiles; k++) {
        const struct tile *q = &tiles[k];
        for (j = 0; j < q->th; j++)
            for (i = 0; i < q->tw; i++) {
                float a[4], b[4];
                u8 want[4];
                if (q->e1 < 0) memcpy(a, border, sizeof a);
                else sampled_at(t, q, i, j, q->e1, a);
                if (q->e2 >= 0) {
                    sampled_at(t, q, i, j, q->e2, b);
                    for (c = 0; c < 4; c++) a[c] = 0.5f * (a[c] + b[c]);
                }
                want[0] = (u8)(a[2] * 255.0f + 0.5f);       /* the target is BGRA8 */
                want[1] = (u8)(a[1] * 255.0f + 0.5f);
                want[2] = (u8)(a[0] * 255.0f + 0.5f);
                want[3] = (u8)(a[3] * 255.0f + 0.5f);
                for (ey = 0; ey < ny; ey++)
                    for (ex = 0; ex < nx; ex++) {
                        const u8 *got = (const u8 *)gpu3d_pixel(&g, 0, ((q->x0 + i) << g.ms_x) + ex, ((q->y0 + j) << g.ms_y) + ey);
                        u8 px[4];
                        int off = 0;
                        memcpy(px, got, 4);
                        for (c = 0; c < 4; c++)
                            if ((u32)abs((int)px[c] - (int)want[c]) > tol) off = 1;
                        if (off && !bad++)
                            snprintf(why, n, "level %u axes %u,%u third %d%s%d at (%u, %u): bgra %02x%02x%02x%02x, wanted "
                                     "%02x%02x%02x%02x", q->l, q->ax, q->ay, q->e1, q->e2 >= 0 ? "+" : " ", q->e2, i, j, px[0],
                                     px[1], px[2], px[3], want[0], want[1], want[2], want[3]);
                    }
            }
    }
    tiles_reset();
    return bad;
}

/* draws one tile with sampler entry tsc; *bad collects tiles_check when
 * the target is full */
static void tile_draw(const struct tex *t, u32 tsc, u32 l, u32 ax, u32 ay, float c3, int e1, int e2, u32 tol, u32 *bad,
                      char *why, size_t n)
{
    struct gpu3d_vertex v[6];
    static const u32 cx[6] = { 0, 1, 1, 0, 1, 0 }, cy[6] = { 0, 0, 1, 0, 1, 1 };
    u32 tw = axis_size(t, l, ax), th = axis_size(t, l, ay), a3 = 3 - ax - ay, k;
    struct tile *q;
    if (pen_x + tw > g.w) {
        pen_x = 0;
        pen_y += pen_h;
        pen_h = 0;
    }
    if (pen_y + th > g.h || ntiles == MAX_TILES) {
        char w2[200];
        u32 b = tiles_check(t, tol, w2, sizeof w2);
        if (b && !*bad) snprintf(why, n, "%s", w2);
        *bad += b;
    }
    q = &tiles[ntiles++];
    q->x0 = pen_x; q->y0 = pen_y; q->tw = tw; q->th = th; q->l = l; q->ax = ax; q->ay = ay; q->c3 = c3; q->e1 = e1; q->e2 = e2;
    pen_x += tw;
    if (th > pen_h) pen_h = th;
    memset(v, 0, sizeof v);
    for (k = 0; k < 6; k++) {
        v[k].a[hw_pos][0] = (float)(q->x0 + cx[k] * tw);
        v[k].a[hw_pos][1] = (float)(q->y0 + cy[k] * th);
        v[k].a[hw_pos][3] = 1.0f;
        v[k].a[hw_tex][ax] = (float)cx[k];
        v[k].a[hw_tex][ay] = (float)cy[k];
        v[k].a[hw_tex][a3] = c3;
        v[k].a[hw_tex][3] = 1.0f;
    }
    g3d_tex_bind(&g.bc.pb, 2, 0, 0, tsc);
    gpu3d_draw(&g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, v, 6, nattr);
}

/* every texel of levels l0 .. l1 - 1 with the nearest filter */
static u32 sample_nearest(const struct tex *t, u32 l0, u32 l1, char *why, size_t n)
{
    u32 bad = 0, l, z;
    char w2[200];
    for (l = l0; l < l1; l++)
        for (z = 0; z < t->lv[l].depth; z++)
            tile_draw(t, tsc_index(G3D_WRAP_EDGE, 0, l), l, 0, 1, ((float)z + 0.5f) / (float)t->lv[l].depth, (int)z, -1, 0, &bad,
                      why, n);
    z = tiles_check(t, 0, w2, sizeof w2);
    if (z && !bad) snprintf(why, n, "%s", w2);
    return bad + z;
}

static u32 sample_between(const struct tex *t, char *why, size_t n)
{
    u32 bad = 0, l, z, step;
    char w2[200];
    for (l = 0; l < t->n; l++) {
        u32 d = t->lv[l].depth;
        step = d > 9 ? (d - 1) / 8 : 1;
        for (z = 0; z + 1 < d; z += step)
            tile_draw(t, tsc_index(G3D_WRAP_EDGE, 1, l), l, 0, 1, ((float)z + 1.0f) / (float)d, (int)z, (int)z + 1, 1, &bad, why,
                      n);
    }
    z = tiles_check(t, 1, w2, sizeof w2);
    if (z && !bad) snprintf(why, n, "%s", w2);
    return bad + z;
}

/* one slice before the first and after the last, nearest; `mode`'s
 * answer per GL 1.2 3.8.5 (and the mirror's reflection) */
static u32 sample_wrap(const struct tex *t, u32 mode, char *why, size_t n)
{
    u32 bad = 0, l, z, tol = mode == G3D_WRAP_BORDER ? 1 : 0;      /* the border's 0.5 may round either way */
    char w2[200];
    for (l = 0; l < t->n; l++) {
        int d = (int)t->lv[l].depth, lo, hi;
        switch (mode) {
        case G3D_WRAP_REPEAT: lo = d - 1; hi = 0; break;
        case G3D_WRAP_BORDER: lo = hi = -1; break;
        default: lo = 0; hi = d - 1; break;         /* edge, and the mirror of slice -1 is slice 0 */
        }
        tile_draw(t, tsc_index(mode, 0, l), l, 0, 1, -0.5f / (float)d, lo, -1, tol, &bad, why, n);
        tile_draw(t, tsc_index(mode, 0, l), l, 0, 1, ((float)d + 0.5f) / (float)d, hi, -1, tol, &bad, why, n);
    }
    z = tiles_check(t, tol, w2, sizeof w2);
    if (z && !bad) snprintf(why, n, "%s", w2);
    return bad + z;
}

/* The hardware's own level: the largest axis A along x at one texel of
 * level l a pixel (2^l texels of level 0), the next along y, the third at
 * its middle texel's centre. Only for powers of two. */
static u32 sample_lod(const struct tex *t, char *why, size_t n)
{
    u32 bad = 0, l, z, sz[3], a, b, c;
    char w2[200];
    sz[0] = t->w; sz[1] = t->h; sz[2] = t->d;
    a = sz[2] > sz[0] && sz[2] > sz[1] ? 2 : sz[1] > sz[0] ? 1 : 0;
    b = a == 0 ? (sz[2] > sz[1] ? 2 : 1) : a == 1 ? (sz[2] > sz[0] ? 2 : 0) : (sz[1] > sz[0] ? 1 : 0);
    c = 3 - a - b;
    for (l = 0; l < t->n; l++) {
        u32 s3 = axis_size(t, l, c), mid = s3 / 2;
        tile_draw(t, tsc_index(G3D_WRAP_EDGE, 0, LV_AUTO), l, a, b, ((float)mid + 0.5f) / (float)s3, (int)mid, -1, 0, &bad, why,
                  n);
    }
    z = tiles_check(t, 0, w2, sizeof w2);
    if (z && !bad) snprintf(why, n, "%s", w2);
    return bad + z;
}

/* every slice (big levels: eight of them) read back whole through
 * `path`'s way, and one sub-rectangle */
static u32 read_back(const struct tex *t, u32 path, char *why, size_t n)
{
    struct pb *p = &g.bc.pb;
    u32 bad = 0, l, z, i, j, bpb = t->F->f.bpb, pass;
    for (pass = 0; pass < 2; pass++)
        for (l = 0; l < t->n; l++) {
            const struct g3d_tex_level *lv = &t->lv[l];
            u32 x = pass ? lv->bx / 3 : 0, y = pass ? lv->by / 3 : 0;
            u32 bw = pass ? (lv->bx + 1) / 2 : lv->bx, bh = pass ? (lv->by + 1) / 2 : lv->by;
            u32 pitch = (bw * bpb + 63u) & ~63u, step = lv->depth > 8 ? lv->depth / 8 : 1;
            for (z = pass ? lv->depth / 2 : 0; z < lv->depth; z += pass ? lv->depth : step) {
                gpu_addr dst;
                u8 *s;
                stage_used = 0;
                if (!(s = stage_get(pitch, bh, &dst))) return 1;
                memset(s, 0x5a, pitch * bh);
                land(s, pitch * bh);
                nv50_bar_flush(core);
                if (path == P_M2MF) {
                    m2mf3d(t, l, x, y, z, bw, bh, dst, pitch, 0);
                } else {
                    pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS);
                    pb_nv50_2d_surface(p, 0, dst, pitch, bw, bh, t->F->f.copy);
                    surf3d(t, 1, l, z, path == P_2D_OFFSET);
                    pb_nv50_2d_blit(p, 0, 0, bw, bh, x, y);
                }
                if (finish()) {
                    snprintf(why, n, "read: no fence (the hang dump is above)");
                    return 1;
                }
                for (j = 0; j < bh; j++)
                    for (i = 0; i < bw; i++)
                        if (memcmp(s + j * pitch + i * bpb, t->want + want_off(t, l, x + i, y + j, z), bpb) && !bad++)
                            snprintf(why, n, "read: level %u slice %u %s(%u, %u): %02x.., the texel is %02x..", l, z,
                                     pass ? "sub-rectangle " : "", x + i, y + j, s[j * pitch + i * bpb],
                                     t->want[want_off(t, l, x + i, y + j, z)]);
            }
        }
    return bad;
}

/* ------------------------------------------------------------ a texture */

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

static int pot(u32 v) { return (v & (v - 1)) == 0; }

/* result bits of one texture run */
#define R_RAW 1u
#define R_NEAREST 2u
#define R_BETWEEN 4u
#define R_WRAP 8u
#define R_LOD 16u
#define R_SUBBOX 32u
#define R_READ 64u
#define R_ERR 128u

static u32 run_tex(const struct fmt *F, u32 w, u32 h, u32 d, u32 path, u32 samples, char *why, size_t n)
{
    struct tex t;
    u32 l, res = 0, size, bad;
    char w2[200];
    memset(&t, 0, sizeof t);
    why[0] = 0;
    t.F = F;
    t.w = w; t.h = h; t.d = d;
    t.n = g3d_tex_levels3d(w, h, d);
    for (l = 0; l < t.n; l++) g3d_tex_level3d(&F->f, w, h, d, l, &t.lv[l]);
    t.size = g3d_tex_size3d(&F->f, w, h, d, t.n);
    size = (t.size + 4095u) & ~4095u;
    if (!(t.want = (u8 *)malloc(size)) || !(t.bo = tex_bo(size))) {
        free(t.want);
        snprintf(why, n, "no memory for %u bytes", size);
        return R_ERR;
    }
    t.size = size;                              /* the page's rest is checked too */
    memset(t.want, BG, size);
    memset(t.bo->cpu, BG, size);
    land((u8 *)t.bo->cpu + size - 1, 1);
    nv50_bar_flush(core);
    gr_errors();

    if (samples > 1) gpu3d_targets_ms(&g, 1, RT_W / 4, RT_H / 4, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, samples, 0);
    else gpu3d_targets(&g, 1, RT_W, RT_H, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, 0);
    gpu3d_programs(&g, &vp, &fp, &lk);
    tic_write(&t);
    tiles_reset();

    for (l = 0; l < t.n; l++)
        if (write_box(&t, path, l, 0, 0, 0, t.lv[l].bx, t.lv[l].by, t.lv[l].depth, 0)) goto hung;
    if (finish()) goto hung;
    g3d_tex_flush(&g.bc.pb);                    /* the texture unit's cache has the old texels */
    if (raw_check(&t, w2, sizeof w2)) { res |= R_RAW; if (!why[0]) snprintf(why, n, "%s", w2); }
    if (sample_nearest(&t, 0, t.n, w2, sizeof w2)) { res |= R_NEAREST; if (!why[0]) snprintf(why, n, "nearest: %s", w2); }
    if (lost) goto hung;
    if (samples <= 1) {
        u32 m;
        if (sample_between(&t, w2, sizeof w2)) { res |= R_BETWEEN; if (!why[0]) snprintf(why, n, "between: %s", w2); }
        for (m = G3D_WRAP_REPEAT; m <= G3D_WRAP_BORDER; m++) {
            if (m == G3D_WRAP_BORDER && !F->border_known) continue;
            if (sample_wrap(&t, m, w2, sizeof w2)) { res |= R_WRAP; if (!why[0]) snprintf(why, n, "wrap-r %u: %s", m, w2); }
        }
        if (pot(w) && pot(h) && pot(d) && sample_lod(&t, w2, sizeof w2)) { res |= R_LOD; if (!why[0]) snprintf(why, n, "lod: %s", w2); }
        /* a box at odd offsets in the two largest levels */
        for (l = 0; l < t.n && l < 2; l++) {
            const struct g3d_tex_level *lv = &t.lv[l];
            if (write_box(&t, path, l, lv->bx / 3, lv->by / 3, lv->depth / 3, (lv->bx + 1) / 2, (lv->by + 1) / 2,
                          (lv->depth + 1) / 2, 1)) goto hung;
        }
        if (finish()) goto hung;
        g3d_tex_flush(&g.bc.pb);
        bad = raw_check(&t, w2, sizeof w2);
        if (!bad) bad = sample_nearest(&t, 0, t.n < 2 ? t.n : 2, w2, sizeof w2);
        if (bad) { res |= R_SUBBOX; if (!why[0]) snprintf(why, n, "sub-box: %s", w2); }
        /* out again: the 2D engine with the slice's offset, and M2MF. SRC_LAYER is not a way: any
         * value but 0 is a DATA_ERROR INVALID_VALUE (asked for with `srclayer`) */
        if (read_back(&t, P_2D_OFFSET, w2, sizeof w2)) { res |= R_READ; if (!why[0]) snprintf(why, n, "2d-offset %s", w2); }
        if (read_back(&t, P_M2MF, w2, sizeof w2)) { res |= R_READ; if (!why[0]) snprintf(why, n, "m2mf %s", w2); }
        if (opt_srclayer && read_back(&t, P_2D_LAYER, w2, sizeof w2)) { res |= R_READ; if (!why[0]) snprintf(why, n, "2d-layer %s", w2); }
    }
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
    nv50_bo_free(core, t.bo->handle, 0, 0);
    free(t.want);
    return res;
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
    m.sampler_target[0] = IR_TEX_3D;
    m.sampler_mask = 1;
    tmp = ir_new_temp(&m);
    a = ir_input_slot(&m, IR_SEM_TEXCOORD, 0);
    o = ir_output_slot(&m, IR_SEM_COLOR, 0);
    in = ir_emit(&m, IR_OP_TEX);
    in->dst = ir_dst_reg(IR_FILE_TEMP, tmp, 15);
    in->src[0] = ir_src_reg(IR_FILE_INPUT, a);
    in->sampler = 0;
    in->tex_target = IR_TEX_3D;
    in = ir_emit(&m, IR_OP_MOV);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 15);
    in->src[0] = ir_src_reg(IR_FILE_TEMP, tmp);
    ir_compute_usage(&m);
    r = ir_validate(&m, &dg) || sh_nv50_compile(&m, &fp, &dg);
    ir_module_fini(&m);
    if (r) { printf("gl-gpu: g3d3d: pixel program: %s\n", dg.msg); return 1; }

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
    if (r) { ir_module_fini(&m); printf("gl-gpu: g3d3d: vertex program: %s\n", dg.msg); return 1; }
    hw_pos = hw_tex = 0xff;
    for (i = 0; i < vp.nv50.ninput; i++) {
        if ((s32)vp.nv50.in[i].ir_slot == a) hw_pos = vp.nv50.in[i].hw;
        if ((s32)vp.nv50.in[i].ir_slot == b) hw_tex = vp.nv50.in[i].hw;
    }
    ir_module_fini(&m);
    if (hw_pos != 0 || hw_tex >= GPU3D_MAX_ATTR) { printf("gl-gpu: g3d3d: vertex inputs at %u, %u\n", hw_pos, hw_tex); return 1; }
    nattr = hw_tex + 1;
    if (sh_nv50_link(&vp, &fp, &lk, &dg)) { printf("gl-gpu: g3d3d: link: %s\n", dg.msg); return 1; }
    return 0;
}

/* ------------------------------------------------------------ the run */

/* big 1: in RGBA8 through 2d-layer and m2mf only; 2: that, and only when
 * `deep` is given (two minutes: 73 MiB read through the mapping, 256
 * slices of 256 x 256 sampled) */
static const struct { u16 w, h, d; u8 big; } sizes[] = {
    { 1, 1, 1, 0 }, { 2, 2, 2, 0 }, { 4, 4, 4, 0 }, { 8, 8, 8, 0 }, { 16, 16, 16, 0 }, { 32, 32, 32, 0 }, { 64, 64, 64, 0 },
    { 32, 16, 1, 0 }, { 16, 8, 3, 0 }, { 8, 8, 64, 0 }, { 64, 4, 2, 0 }, { 4, 64, 16, 0 }, { 64, 4, 32, 0 }, { 5, 7, 3, 0 },
    { 17, 9, 33, 0 }, { 2, 1, 1, 0 }, { 1, 1, 8, 0 }, { 128, 128, 128, 1 }, { 256, 256, 16, 1 }, { 512, 4, 4, 1 },
    { 4, 512, 4, 1 }, { 4, 4, 512, 1 }, { 512, 512, 2, 1 }, { 256, 256, 256, 2 },
};
#define NSIZES (sizeof sizes / sizeof sizes[0])

static const char *res_text(u32 res, char *b, size_t n)
{
    static const char *const nm[8] = { "raw", "nearest", "between", "wrap-r", "lod", "sub-box", "read", "error" };
    u32 k;
    b[0] = 0;
    for (k = 0; k < 8; k++)
        if (res & (1u << k)) snprintf(b + strlen(b), n - strlen(b), "%s%s", b[0] ? ", " : "", nm[k]);
    return b;
}

int g3d3d_run(struct nv50_core *c, int argc, char **argv, unsigned *nchecks, unsigned *nfails)
{
    static u32 pass[P_COUNT][NFMT], total[P_COUNT][NFMT];
    u32 s, f, p;
    char why[240], what[480], rb[80];
    const char *only_fmt = NULL, *only_path = NULL;
    int only_size = -1, i, deep = 0;
    core = c;
    checks = nchecks;
    fails = nfails;
    /* fmt=rgba8 path=m2mf size=6: one of each, for a closer look; deep: 256 x 256 x 256 too;
     * srclayer: the read through SRC_LAYER as well (it fails: the measurement) */
    for (i = 0; i < argc; i++) {
        if (!strncmp(argv[i], "fmt=", 4)) only_fmt = argv[i] + 4;
        if (!strncmp(argv[i], "path=", 5)) only_path = argv[i] + 5;
        if (!strncmp(argv[i], "size=", 5)) only_size = atoi(argv[i] + 5);
        if (!strcmp(argv[i], "srclayer")) opt_srclayer = 1;
        if (!strcmp(argv[i], "deep")) deep = 1;
    }
    fmts_init();
    if (programs()) { say(0, "g3d3d: the program pair"); return 1; }
    if (gpu3d_open(&g, core)) { say(0, "g3d3d: a channel and the 3D state"); return 1; }
    if (!(stage = nv50_bo_new_kernel(core, STAGE_SIZE, 0)) || !stage->cpu) {
        say(0, "g3d3d: the staging buffer");
        gpu3d_close(&g);
        return 1;
    }
    tsc_write_all();
    nv50_bar_flush(core);
    gr0 = core->gr_intrs;
    for (s = 0; s < NSIZES; s++)
        for (f = 0; f < NFMT; f++)
            for (p = 0; p < P_COUNT; p++) {
                u32 res;
                if (only_size >= 0 && (u32)only_size != s) continue;
                if (only_fmt && strcmp(only_fmt, fmts[f].name)) continue;
                if (only_path && strcmp(only_path, path_name[p])) continue;
                if (sizes[s].big && !only_path && (f != 0 || p == P_2D_OFFSET || p == P_CPU)) continue;
                if (sizes[s].big == 2 && !deep && only_size < 0) continue;
                res = run_tex(&fmts[f], sizes[s].w, sizes[s].h, sizes[s].d, p, 1, why, sizeof why);
                total[p][f]++;
                if (!res) pass[p][f]++;
                snprintf(what, sizeof what, "g3d3d %ux%ux%u %s %s (%u levels)%s%s%s%s", sizes[s].w, sizes[s].h, sizes[s].d,
                         fmts[f].name, path_name[p], g3d_tex_levels3d(sizes[s].w, sizes[s].h, sizes[s].d),
                         res ? ": wrong: "
                         : pot(sizes[s].w) && pot(sizes[s].h) && pot(sizes[s].d) ? ": raw, nearest, between, wrap-r, lod, sub-box, read"
                         : ": raw, nearest, between, wrap-r, sub-box, read (no lod: not powers of two)",
                         res ? res_text(res, rb, sizeof rb) : "", res ? "; " : "", res ? why : "");
                say(!res, what);
                if (res & R_ERR) {
                    /* a hung channel: nothing more can run on it */
                    if (lost) goto done;
                }
            }
    if (!only_path && only_size < 0) {
        u32 res = run_tex(&fmts[0], 16, 16, 16, P_2D_LAYER, 4, why, sizeof why);
        snprintf(what, sizeof what, "g3d3d 16x16x16 rgba8 2d-layer into a 4x multisampled target: every sample of every "
                 "pixel%s%s", res ? ": wrong: " : "", res ? why : "");
        say(!res, what);
    }
done:
    for (p = 0; p < P_COUNT; p++)
        for (f = 0; f < NFMT; f++)
            if (total[p][f])
                printf("gl-gpu: info g3d3d M1: path %-9s format %-6s: %u of %u textures right\n", path_name[p], fmts[f].name,
                       pass[p][f], total[p][f]);
    nv50_bo_free(core, stage->handle, 0, 0);
    gpu3d_close(&g);
    sh_program_free(&vp);
    sh_program_free(&fp);
    return 0;
}
