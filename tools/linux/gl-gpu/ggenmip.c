/* SPDX-License-Identifier: MIT */
/*
 * ggenmip.c - gl-gpu ggenmip: the 2D engine's bilinear 2:1 reduction on
 * the card, before gl/ generates mipmaps with it (docs/history/plans/gl14-plan.md
 * WP6, measurement H8). No GL here: the probe drives pushbuf/ (g3d_tex.h's
 * chain layout, pb_nv50.h's 2D surfaces and pb_nv50_2d_blit_ctl) on the
 * shader runner's channel (shader/tests/gpu/gpu3d.c) and judges every
 * texel on the CPU.
 *
 * A chain of each storage (the 2D engine's surface formats of gl/'s
 * storages: RGBA8_UNORM, RGBX8_UNORM, R8_UNORM, RG8_UNORM, R32_FLOAT; and
 * BGRA8_UNORM, the resolve's format, for comparison) is laid out as gl/
 * lays a 2D chain out (g3d_tex_level, kind 0x70, every level block-linear
 * at its tile mode), the whole buffer filled with a background byte, level
 * 0 written by the CPU through the buffer's mapping at the fake's layout
 * formula (gl/tests/fake.c, which gdxt holds against the card), and every
 * further level made by one bilinear blit from the level before it: DU =
 * DV = 2, or 1 along a dimension already 1. Two origins:
 *   corner   FILTER_BILINEAR | ORIGIN_CORNER, the source origin half a
 *            step in (1 at DU 2, 1/2 at DU 1): the multisample resolve's
 *            parameters (core/msaa.c nv50_ms_resolve_blit)
 *   center   FILTER_BILINEAR | ORIGIN_CENTER, the origin 0: Mesa's
 *            nv50_blit_eng2d for a scaled single-sample blit
 * Then every texel of every level is read back and compared with the box
 * mean of the 2 x 2 (2 x 1, 1 x 2) texels of the level before as the card
 * holds it (so a level is judged by its own reduction, not by the error of
 * the levels before): within one 8-bit step (H8), floats within 2^-20;
 * the bytes outside the levels' texels must keep the background; no
 * PGRAPH error. Sizes 64 x 64, 64 x 4, 4 x 64, 1 x 32, 32 x 1, 2 x 2, 256
 * x 256, texels random over the whole range and random among 0, 1, 254,
 * 255 (the ends, a mean of 127.5). The corner origin is judged (gl/'s);
 * the center origin's counts are printed (it misses by up to 191 steps).
 * Seven rounding models of the 8-bit result are counted: the card's rule
 * (model() MD_CARD, which gl/tests/fake.c follows; a check of its own
 * that it gives every value), the mean rounded or truncated, the pairs
 * first along x or y, each rounded or truncated. RG8_UNORM (gl/'s
 * luminance-alpha) is refused by the engine (DATA_ERROR INVALID_ENUM on
 * the surface formats): one 2 x 2 chain, its errors printed, no check.
 *
 * The timing part: chains of RGBA8 at 256, 1024 and 2048 a side made by
 * the blits, the time from the kick to the fence (the least of three)
 * against an empty kick's; info lines, nothing judged.
 *
 * Arguments (after `ggenmip`): fmt=<name> and mode=<name> narrow the
 * chains; `time` runs the timing part only.
 * Output as gl-gpu's: "gl-gpu: ok   ggenmip ..." / "gl-gpu: FAIL ggenmip
 * ..." and "gl-gpu: info ggenmip ..." lines.
 */
#include "ggenmip.h"
#include "gpu3d.h"
#include "g3d.h"
#include "g3d_tex.h"
#include "pb_nv50.h"
#include "fake.h"
#include "os/os.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BG 0xa5u

struct sfmt {
    const char *name;
    u32 fmt;                        /* NV_G80_SURFACE_FORMAT_* */
    u32 bpp;                        /* bytes a texel */
    u32 nch;                        /* channels judged (RGBX8: three, its X reported) */
    int flt;                        /* one float */
    int refused;                    /* the 2D engine refuses the format (DATA_ERROR INVALID_ENUM) */
};
static const struct sfmt sfmts[] = {
    { "rgba8", NV_G80_SURFACE_FORMAT_RGBA8_UNORM, 4, 4, 0, 0 },
    { "rgbx8", NV_G80_SURFACE_FORMAT_RGBX8_UNORM, 4, 3, 0, 0 },
    { "r8", NV_G80_SURFACE_FORMAT_R8_UNORM, 1, 1, 0, 0 },
    { "rg8", NV_G80_SURFACE_FORMAT_RG8_UNORM, 2, 2, 0, 1 },
    { "r32f", NV_G80_SURFACE_FORMAT_R32_FLOAT, 4, 1, 1, 0 },
    { "bgra8", NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, 4, 0, 0 },
};
#define NSF (sizeof sfmts / sizeof sfmts[0])

enum { MODE_CORNER, MODE_CENTER, MODE_COUNT };
static const char *const mode_name[MODE_COUNT] = { "corner", "center" };

/* the rounding models of an 8-bit result; MD_CARD is the rule the card
 * was measured to follow (gl/tests/fake.c models it) */
enum { MD_CARD, MD_ROUND, MD_FLOOR, MD_HV_ROUND, MD_VH_ROUND, MD_HV_FLOOR, MD_VH_FLOOR, MD_COUNT };
static const char *const md_name[MD_COUNT] = { "card", "round", "floor", "x-pairs-round", "y-pairs-round",
                                               "x-pairs-floor", "y-pairs-floor" };

static const struct { u16 w, h; } sizes[] = {
    { 64, 64 }, { 64, 4 }, { 4, 64 }, { 1, 32 }, { 32, 1 }, { 2, 2 }, { 256, 256 },
};
#define NSIZES (sizeof sizes / sizeof sizes[0])

static struct nv50_core *core;
static struct gpu3d g;
static unsigned *checks, *fails;
static u32 gr0;
static int lost;
static u32 rng = 0x6e4du;

static u32 rnd(void) { rng = rng * 1664525u + 1013904223u; return rng; }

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

static u32 minify(u32 v, u32 l) { return v >> l ? v >> l : 1; }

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

/* a chain as gl/ lays a 2D one out: the layout of texels of bpp bytes */
struct chain {
    const struct sfmt *S;
    struct g3d_tex_fmt f;
    u32 w, h, n, size;
    struct g3d_tex_level lv[G3D_TEX_MAX_LEVELS];
    struct nv50_bo *bo;
};

static int chain_make(struct chain *c, const struct sfmt *S, u32 w, u32 h)
{
    u32 l;
    memset(c, 0, sizeof *c);
    c->S = S;
    c->f.bw = 1;
    c->f.bpb = S->bpp;
    c->f.copy = S->fmt;
    c->f.cpb = S->bpp;
    c->w = w;
    c->h = h;
    c->n = g3d_tex_levels(w, h);
    for (l = 0; l < c->n; l++) g3d_tex_level(&c->f, w, h, l, &c->lv[l]);
    c->size = (g3d_tex_size(&c->f, w, h, c->n, 1) + 4095u) & ~4095u;
    if (!(c->bo = tex_bo(c->size))) return 1;
    memset(c->bo->cpu, BG, c->size);
    land((u8 *)c->bo->cpu + c->size - 1, 1);
    return 0;
}

static void chain_free(struct chain *c)
{
    if (c->bo) nv50_bo_free(core, c->bo->handle, 0, 0);
    c->bo = NULL;
}

/* where texel (x, y) of level l lies in the buffer */
static u32 texel_off(const struct chain *c, u32 l, u32 x, u32 y)
{
    const struct g3d_tex_level *lv = &c->lv[l];
    return lv->offset + (u32)fake_surf_off(lv->pitch, c->S->bpp, lv->tile_mode, x, y);
}

/* the blit of level l into level l + 1 */
static void reduce(const struct chain *c, u32 l, u32 mode)
{
    struct pb *p = &g.bc.pb;
    const struct g3d_tex_level *s = &c->lv[l], *d = &c->lv[l + 1];
    u32 du = s->bx / d->bx, dv = s->by / d->by;
    u32 ctl = NV50_2D_BLIT_CONTROL_FILTER_BILINEAR |
              (mode == MODE_CORNER ? NV50_2D_BLIT_CONTROL_ORIGIN_CORNER : NV50_2D_BLIT_CONTROL_ORIGIN_CENTER);
    s32 sxi = 0, syi = 0;
    u32 sxf = 0, syf = 0;
    if (mode == MODE_CORNER) {          /* half a step in: 1 at DU 2, 1/2 at DU 1 */
        if (du == 2) sxi = 1; else sxf = 0x80000000u;
        if (dv == 2) syi = 1; else syf = 0x80000000u;
    }
    pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_CTL_WORDS);
    pb_nv50_2d_surface_tiled(p, 0, c->bo->gpu + d->offset, d->tile_mode, d->bx, d->by, c->S->fmt);
    pb_nv50_2d_surface_tiled(p, 1, c->bo->gpu + s->offset, s->tile_mode, s->bx, s->by, c->S->fmt);
    pb_nv50_2d_blit_ctl(p, ctl, 0, 0, d->bx, d->by, du, 0, dv, 0, sxi, sxf, syi, syf);
}

/* the result of one rounding model for source texels a b / c d (n of them: 4, or 2 as a b) */
static u32 model(u32 md, u32 n, u32 a, u32 b, u32 c, u32 d)
{
    if (md == MD_CARD) {
        /* the mean to the nearest, a half down but where the value below
         * it, k, is 16 m + 15 below 127 (k = 15, 31, .., 111: up) */
        u32 s = n == 2 ? 2u * (a + b) : a + b + c + d, k = s >> 2;
        if ((s & 3u) == 2u) return (k & 15u) == 15u && k < 127u ? k + 1u : k;
        return (s + 1u) >> 2;
    }
    if (n == 2) return md == MD_FLOOR || md == MD_HV_FLOOR || md == MD_VH_FLOOR ? (a + b) >> 1 : (a + b + 1) >> 1;
    switch (md) {
    case MD_ROUND: return (a + b + c + d + 2) >> 2;
    case MD_FLOOR: return (a + b + c + d) >> 2;
    case MD_HV_ROUND: return (((a + b + 1) >> 1) + ((c + d + 1) >> 1) + 1) >> 1;
    case MD_VH_ROUND: return (((a + c + 1) >> 1) + ((b + d + 1) >> 1) + 1) >> 1;
    case MD_HV_FLOOR: return (((a + b) >> 1) + ((c + d) >> 1)) >> 1;
    default: return (((a + c) >> 1) + ((b + d) >> 1)) >> 1;
    }
}

struct judge {
    u32 texels, bad;                /* texels judged; beyond the tolerance */
    u32 md[MD_COUNT];               /* channel values each model gives exactly */
    u32 chans;                      /* channel values judged */
    double maxerr;                  /* the largest |result - mean| (8-bit steps, or the float) */
    u32 x255, x0, xother;           /* RGBX8's X byte */
    u32 fexact;                     /* floats equal to the mean rounded to float */
    char first[160];
};

static float fget(const u8 *p) { float f; memcpy(&f, p, 4); return f; }

/* level l + 1 against the box mean of level l, both as the buffer holds them */
static void judge_level(const struct chain *c, const u8 *buf, u32 l, struct judge *j)
{
    const struct sfmt *S = c->S;
    u32 sw = minify(c->w, l), sh = minify(c->h, l), dw = minify(c->w, l + 1), dh = minify(c->h, l + 1);
    u32 du = sw / dw, dv = sh / dh, x, y, k, m;
    for (y = 0; y < dh; y++)
        for (x = 0; x < dw; x++) {
            const u8 *o = buf + texel_off(c, l + 1, x, y);
            const u8 *t[4];
            u32 n, bad = 0;
            t[0] = buf + texel_off(c, l, x * du, y * dv);
            t[1] = buf + texel_off(c, l, x * du + du - 1, y * dv);
            t[2] = buf + texel_off(c, l, x * du, y * dv + dv - 1);
            t[3] = buf + texel_off(c, l, x * du + du - 1, y * dv + dv - 1);
            n = du * dv;
            if (n == 2 && du == 1) t[1] = t[2];         /* a 1 x 2 pair as a b */
            j->texels++;
            if (S->flt) {
                double mean = n == 4 ? ((double)fget(t[0]) + fget(t[1]) + fget(t[2]) + fget(t[3])) / 4.0
                                     : ((double)fget(t[0]) + fget(t[1])) / 2.0;
                double e = fabs((double)fget(o) - mean);
                if (fget(o) == (float)mean) j->fexact++;
                if (e > j->maxerr) j->maxerr = e;
                if (!(e <= 1.0 / 1048576.0)) bad = 1;
                if (bad && !j->first[0])
                    snprintf(j->first, sizeof j->first, "level %u (%u, %u): %.9g, the mean %.9g", l + 1, x, y,
                             (double)fget(o), mean);
            } else {
                for (k = 0; k < S->nch; k++) {
                    u32 a = t[0][k], b = t[1][k], cc = t[2][k], d = t[3][k], got = o[k];
                    double mean = n == 4 ? (a + b + cc + d) / 4.0 : (a + b) / 2.0, e = fabs(got - mean);
                    j->chans++;
                    for (m = 0; m < MD_COUNT; m++) j->md[m] += model(m, n, a, b, cc, d) == got;
                    if (e > j->maxerr) j->maxerr = e;
                    if (e > 1.0) {
                        if (!bad && !j->first[0])
                            snprintf(j->first, sizeof j->first, "level %u (%u, %u) channel %u: %u, the mean %.2f",
                                     l + 1, x, y, k, got, mean);
                        bad = 1;
                    }
                }
                if (S->nch == 3) {
                    if (o[3] == 255) j->x255++;
                    else if (o[3] == 0) j->x0++;
                    else j->xother++;
                }
            }
            j->bad += bad;
        }
}

/* a texel of level 0: random over the whole range, or among 0, 1, 254, 255 */
static void texel0(const struct sfmt *S, u32 pat, u8 *o)
{
    u32 k;
    if (S->flt) {
        float f = pat ? (float)(rnd() & 3u) / 3.0f : (float)(rnd() >> 8) / 16777215.0f;
        memcpy(o, &f, 4);
        return;
    }
    for (k = 0; k < S->bpp; k++) {
        static const u8 ends[4] = { 0, 1, 254, 255 };
        o[k] = pat ? ends[rnd() >> 30] : (u8)(rnd() >> 24);
    }
}

/* one chain: 0 right, else 1 with why */
static int run_chain(const struct sfmt *S, u32 w, u32 h, u32 mode, u32 pat, struct judge *jt, char *why, size_t nwhy)
{
    struct chain c;
    struct judge j;
    u8 *buf = NULL, *mask = NULL;
    u32 l, x, y, outside = 0, i, errs;
    int res = 0;
    why[0] = 0;
    memset(&j, 0, sizeof j);
    if (chain_make(&c, S, w, h)) {
        snprintf(why, nwhy, "no memory");
        return 1;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) texel0(S, pat, (u8 *)c.bo->cpu + texel_off(&c, 0, x, y));
    land((u8 *)c.bo->cpu + c.size - 1, 1);
    gr_errors();
    for (l = 0; l + 1 < c.n; l++) reduce(&c, l, mode);
    if (finish()) {
        snprintf(why, nwhy, "no fence (the hang dump is above)");
        chain_free(&c);
        return 1;
    }
    errs = gr_errors();
    if (!(buf = (u8 *)malloc(c.size)) || !(mask = (u8 *)calloc(1, c.size))) {
        free(buf);
        chain_free(&c);
        snprintf(why, nwhy, "no memory");
        return 1;
    }
    memcpy(buf, c.bo->cpu, c.size);
    for (l = 0; l + 1 < c.n; l++) judge_level(&c, buf, l, &j);
    /* the bytes outside every level's texels keep the background */
    for (l = 0; l < c.n; l++)
        for (y = 0; y < minify(h, l); y++)
            for (x = 0; x < minify(w, l); x++) memset(mask + texel_off(&c, l, x, y), 1, S->bpp);
    for (i = 0; i < c.size; i++)
        if (!mask[i] && buf[i] != BG) outside++;
    if (errs) {
        snprintf(why, nwhy, "%u PGRAPH error(s) (the core's log is above)", errs);
        res = 1;
    } else if (j.bad) {
        snprintf(why, nwhy, "%u of %u texels beyond the tolerance, the first %s", j.bad, j.texels, j.first);
        res = 1;
    } else if (outside) {
        snprintf(why, nwhy, "%u bytes outside the levels' texels changed", outside);
        res = 1;
    } else {
        snprintf(why, nwhy, "%u texels, largest error %.3g%s", j.texels, j.maxerr, S->flt ? "" : " steps");
    }
    /* the totals of the storage and mode */
    jt->texels += j.texels;
    jt->bad += j.bad;
    jt->chans += j.chans;
    for (i = 0; i < MD_COUNT; i++) jt->md[i] += j.md[i];
    if (j.maxerr > jt->maxerr) jt->maxerr = j.maxerr;
    jt->x255 += j.x255;
    jt->x0 += j.x0;
    jt->xother += j.xother;
    jt->fexact += j.fexact;
    free(buf);
    free(mask);
    chain_free(&c);
    return res;
}

/* ------------------------------------------------------------ the timing part */

static void timing(void)
{
    static const u32 side[3] = { 256, 1024, 2048 };
    u32 s, r, l;
    u64 t0, best_empty = ~0ull;
    for (r = 0; r < 3; r++) {
        t0 = os_time_us();
        pb_space(&g.bc.pb, 2);
        pb_method1(&g.bc.pb, NV50_SUBCH_3D, NV50_3D_GRAPH_SERIALIZE, 0);
        if (finish()) return;
        if (os_time_us() - t0 < best_empty) best_empty = os_time_us() - t0;
    }
    printf("gl-gpu: info ggenmip time: an empty kick to its fence %u us\n", (u32)best_empty);
    for (s = 0; s < 3; s++) {
        struct chain c;
        u64 best = ~0ull;
        if (chain_make(&c, &sfmts[0], side[s], side[s])) {
            printf("gl-gpu: info ggenmip time: %u x %u: no memory\n", side[s], side[s]);
            continue;
        }
        for (r = 0; r < 3 && !lost; r++) {
            t0 = os_time_us();
            for (l = 0; l + 1 < c.n; l++) reduce(&c, l, MODE_CORNER);
            if (finish()) break;
            if (os_time_us() - t0 < best) best = os_time_us() - t0;
        }
        printf("gl-gpu: info ggenmip time: RGBA8 %u x %u, its %u levels below by %u blits: %u us kick to fence "
               "(the least of three)\n", side[s], side[s], c.n - 1, c.n - 1, (u32)best);
        chain_free(&c);
    }
}

int ggenmip_run(struct nv50_core *cc, int argc, char **argv, unsigned *nchecks, unsigned *nfails)
{
    const char *only_fmt = NULL, *only_mode = NULL;
    u32 f, m, s, pat;
    int i, time_only = 0;
    char why[240], what[480];
    core = cc;
    checks = nchecks;
    fails = nfails;
    for (i = 0; i < argc; i++) {
        if (!strncmp(argv[i], "fmt=", 4)) only_fmt = argv[i] + 4;
        if (!strncmp(argv[i], "mode=", 5)) only_mode = argv[i] + 5;
        if (!strcmp(argv[i], "time")) time_only = 1;
    }
    if (gpu3d_open(&g, core)) {
        say(0, "ggenmip: a channel");
        return 1;
    }
    gr0 = core->gr_intrs;
    for (f = 0; f < NSF && !time_only && !lost; f++)
        for (m = 0; m < MODE_COUNT && !lost; m++) {
            const struct sfmt *S = &sfmts[f];
            struct judge jt;
            u32 judged = m == MODE_CORNER;      /* gl/'s origin; the other one's counts are information */
            if (only_fmt && strcmp(only_fmt, S->name)) continue;
            if (only_mode && strcmp(only_mode, mode_name[m])) continue;
            memset(&jt, 0, sizeof jt);
            if (S->refused) {                   /* one chain: what the engine answers */
                if (m != MODE_CORNER) continue;
                gr_errors();
                run_chain(S, 2, 2, m, 0, &jt, why, sizeof why);
                printf("gl-gpu: info ggenmip H8 %s: %s (Mesa's NV50_ENG2D_SUPPORTED_FORMATS lacks it; gl/ reduces "
                       "this storage on the CPU)\n", S->name, why);
                continue;
            }
            for (s = 0; s < NSIZES && !lost; s++)
                for (pat = 0; pat < 2 && !lost; pat++) {
                    int bad = run_chain(S, sizes[s].w, sizes[s].h, m, pat, &jt, why, sizeof why);
                    snprintf(what, sizeof what, "ggenmip %s %s %ux%u %s: %s%s", S->name, mode_name[m], sizes[s].w,
                             sizes[s].h, pat ? "ends" : "random", bad ? "wrong: " : "", why);
                    if (judged) say(!bad, what);
                }
            if (S->flt) {
                printf("gl-gpu: info ggenmip H8 %s %s: %u texels, %u beyond 2^-20, largest error %.3g, %u equal to "
                       "the mean as a float\n", S->name, mode_name[m], jt.texels, jt.bad, jt.maxerr, jt.fexact);
            } else {
                char md[400];
                u32 k;
                md[0] = 0;
                for (k = 0; k < MD_COUNT; k++)
                    snprintf(md + strlen(md), sizeof md - strlen(md), "%s%s %u", k ? ", " : "", md_name[k], jt.md[k]);
                printf("gl-gpu: info ggenmip H8 %s %s: %u texels, %u beyond one step, largest error %.2f; of %u "
                       "channel values the models give: %s\n", S->name, mode_name[m], jt.texels, jt.bad, jt.maxerr,
                       jt.chans, md);
                if (S->nch == 3)
                    printf("gl-gpu: info ggenmip H8 %s %s: the X byte 255 at %u texels, 0 at %u, other at %u\n",
                           S->name, mode_name[m], jt.x255, jt.x0, jt.xother);
                if (judged) {
                    snprintf(what, sizeof what, "ggenmip %s %s: the card's rounding (the fake's model) gives %u of %u "
                             "channel values", S->name, mode_name[m], jt.md[MD_CARD], jt.chans);
                    say(jt.md[MD_CARD] == jt.chans, what);
                }
            }
        }
    if (!lost && !only_fmt && !only_mode) timing();
    gpu3d_close(&g);
    return 0;
}
