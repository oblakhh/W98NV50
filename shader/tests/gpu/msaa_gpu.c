/* SPDX-License-Identifier: MIT */
/*
 * msaa_gpu.c - see msaa_gpu.h (docs/history/plans/fsaa-plan.md F1, section 5).
 * What it measures, per level 2x / 4x / 8x on a 64x64 BGRA8 target:
 *
 *   1. the clear reaches every element (colour and Z);
 *   2. edge cuts: a half-plane triangle with an edge of a given slope and
 *      sub-pixel offset, drawn with MULTISAMPLE_ENABLE; each element of
 *      every pixel is in or out, which narrows the sample position of
 *      that element (on the 1/16 grid) to the candidates consistent with
 *      every cut; the result is compared with the table of core/msaa.h
 *      (Mesa's), and the best candidates printed either way;
 *   3. the conformance triangle (8,8) (56,8) (8,56): per-pixel coverage
 *      counts and per-sample in/out against nv50_ms_tri_cover, the Z
 *      elements of covered samples at the triangle's depth;
 *   4. MULTISAMPLE_ENABLE 0: whole-pixel coverage replicated into every
 *      element (D3DRS_MULTISAMPLEANTIALIAS FALSE);
 *   5. the resolve: a Gouraud triangle (every sample a different colour)
 *      resolved by the 2D engine's bilinear blit into a linear surface,
 *      for a sweep of source phases (core/msaa.h NV50_MS_RESOLVE_PHASE16)
 *      and both origins, compared with the exact box mean of the elements
 *      computed on the CPU: the phase with the smallest error is what
 *      nv50_ms_resolve_blit must use; B5G6R5 at 4x; 8x as two passes;
 *   6. the replication upload (linear -> every element) with both rules
 *      of nv50_ms_upload_blit;
 *   7. alpha to coverage (MULTISAMPLE_CTRL bit 0) where no API reaches it
 *      (docs/history/plans/transparency-aa-plan.md TQ5, TQ6, TQ11): a pixel
 *      program's alpha of -0.5 and 1.5 (ps 1.x leaves r0 unclamped),
 *      MULTISAMPLE_ENABLE 0 on the multisampled target, a 1x target; with
 *      the argument `lut` also COVERAGE_LUT (0x1670) written, each write
 *      followed by a draw and a look at PGRAPH's interrupt status;
 *   8. the viewport's edges (`edge` alone): the HAL's viewport (D3D's
 *      pixel centres as half a pixel in VIEWPORT_TRANSLATE) and gl/'s under
 *      VIEW_VOLUME_CLIP_CTRL's settings, the scissor on the viewport: the
 *      samples of the viewport's first row and column a rectangle on its
 *      corner, one across its edges and a triangle 1e6 pixels out cover,
 *      per sample; depth and w clipping alike under both settings; the
 *      HAL's setting for XYZRHW draws (G3D_CLIP_SCISSOR_ZCLAMP): its edges,
 *      and depths outside [0, 1] and at the far plane drawn and clamped
 *      (edge_depth). `zprobe` [n] prints edge_depth and the edges for the
 *      other candidate settings at n samples (default 1).
 *
 * Every line is a finding for docs/history/hardware-2026-12-13.md; "FAIL" marks a check the
 * model does not survive (the table, a phase, a rule), which then changes
 * core/msaa.h, not this test.
 */
#include "msaa_gpu.h"
#include "g3d.h"
#include "pb_nv50.h"
#include "msaa.h"
#include "d3dasm.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "ir/ir.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TW 64u
#define TH 64u
#define RED  0xffff0000u
#define BLUE 0xff0000ffu

struct ms {
    struct gpu3d *g;
    struct sh_program vp, fp;
    struct sh_nv50_linkage lk;
    struct sh_program fpd, fpz;         /* edge_depth: depth = the colour's x; depth = the colour's x times z */
    struct sh_nv50_linkage lkd, lkz;
    int apos, acol;
    u32 nattr;
    int fails;
};

static int compile(const char *text, struct sh_program *p)
{
    u32 toks[1024], n;
    char err[200];
    struct sh_diag d;
    if (d3dasm(text, toks, 1024, &n, err, sizeof err)) { printf("msaa: assembler: %s\n", err); return 1; }
    if (sh_compile_tokens(toks, n, SH_LEVEL_SM3, p, &d)) { printf("msaa: compiler: %s\n", d.msg); return 1; }
    return 0;
}

static int attr_of(const struct sh_program *vp, u32 sem)
{
    u32 i;
    for (i = 0; i < vp->nv50.ninput; i++)
        if (vp->nv50.in[i].sem == sem && vp->nv50.in[i].sem_index == 0) return vp->nv50.in[i].hw;
    return -1;
}

static void check(struct ms *m, int ok, const char *fmt, ...)
{
    va_list ap;
    if (!ok) m->fails++;
    printf("msaa: %s ", ok ? "ok  " : "FAIL");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

/* a triangle with vertices in 1/16 pixel, the given depth and per-vertex colours */
static void draw_tri(struct ms *m, const s32 v[3][2], float z, const float (*rgba)[4])
{
    struct gpu3d_vertex vx[3];
    u32 i;
    memset(vx, 0, sizeof vx);
    for (i = 0; i < 3; i++) {
        vx[i].a[m->apos][0] = (float)v[i][0] / 16.0f;
        vx[i].a[m->apos][1] = (float)v[i][1] / 16.0f;
        vx[i].a[m->apos][2] = z;
        vx[i].a[m->apos][3] = 1.0f;
        memcpy(vx[i].a[m->acol], rgba[i], 16);
    }
    gpu3d_draw(m->g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, vx, 3, m->nattr);
}

/* element (ex, ey) of the target as a 32-bit word (16 bpp: the low half) */
static u32 elem(const struct gpu3d *g, u32 ex, u32 ey)
{
    u32 v = 0;
    memcpy(&v, gpu3d_pixel(g, 0, ex, ey), g->bpp);
    return v;
}

/* the sign of the edge function of the directed edge a -> b at point s */
static int side(const s32 a[2], const s32 b[2], s64 sx, s64 sy)
{
    s64 e = (s64)(b[0] - a[0]) * (sy - a[1]) - (s64)(b[1] - a[1]) * (sx - a[0]);
    return e > 0 ? 1 : e < 0 ? -1 : 0;
}

/* inside the triangle v (any winding): all three edges on the same side;
 * 0 on an edge; 1 in; -1 out */
static int inside(const s32 v[3][2], s64 sx, s64 sy)
{
    int s0 = side(v[0], v[1], sx, sy), s1 = side(v[1], v[2], sx, sy), s2 = side(v[2], v[0], sx, sy);
    int pos = s0 > 0 || s1 > 0 || s2 > 0, neg = s0 < 0 || s1 < 0 || s2 < 0;
    if (pos && neg) return -1;
    if (!s0 || !s1 || !s2) return 0;
    return 1;
}

static const s32 conf_tri[3][2] = { { 8 * 16, 8 * 16 }, { 56 * 16, 8 * 16 }, { 8 * 16, 56 * 16 } };
static const float red3[3][4] = { { 1, 0, 0, 1 }, { 1, 0, 0, 1 }, { 1, 0, 0, 1 } };
static const float blue4[4] = { 0, 0, 1, 1 };

/* --------------------------------------------------------- 1-4: rendering */

/* an edge through P with direction d (both in 1/16 pixel), the inside on
 * the side of the normal (-dy, dx): the triangle P - t d, P + t d, P + n */
static void cut_tri(s32 v[3][2], s32 px, s32 py, s32 dx, s32 dy)
{
    const s32 t = 200;
    v[0][0] = px - t * dx; v[0][1] = py - t * dy;
    v[1][0] = px + t * dx; v[1][1] = py + t * dy;
    v[2][0] = px - 100 * dy; v[2][1] = py + 100 * dx;
}

static int render_checks(struct ms *m, u32 N)
{
    static const s32 dirs[12][2] = { { 1, -1 }, { 1, 1 }, { 3, 1 }, { 1, 3 }, { -3, 1 }, { 1, -3 },
                                     { 1, 0 }, { 0, 1 }, { 5, 2 }, { 2, -5 }, { 7, 3 }, { -3, 7 } };
    static const s32 offs[12][2] = { { 0, 0 }, { 5, 3 }, { 9, 13 }, { 2, 11 }, { 7, 7 }, { 14, 1 },
                                     { 3, 9 }, { 11, 6 }, { 1, 15 }, { 8, 4 }, { 13, 10 }, { 6, 2 } };
    struct gpu3d *g = m->g;
    u32 mx = nv50_ms_shift_x(N), my = nv50_ms_shift_y(N), bx = 1u << mx, by = 1u << my;
    static u32 mism[8][256], tests[8][256];
    u32 c, px, py, ex, ey, i, bad, x16, y16;
    s32 v[3][2];
    int edge;

    if (gpu3d_targets_ms(g, 1, TW, TH, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, N, GPU3D_ZETA)) return 1;
    printf("msaa: %ux: target %ux%u elements, kind %02x, zeta kind %02x, mode %u\n", N, TW << mx, TH << my,
           nv50_ms_kind(0x70, 32, N), nv50_ms_kind(0x40, 32, N), nv50_ms_mode(N));

    /* 1. the clear, with MULTISAMPLE_ENABLE 0 (what the HAL's first Clear of
     * a fresh device runs under) and 1 */
    for (i = 0; i < 2; i++) {
        static const float red4[4] = { 1, 0, 0, 1 };
        gpu3d_multisample(g, i);
        gpu3d_clear(g, red4);           /* something else first, so a missed element shows */
        gpu3d_clear_depth(g, 0.5f);
        gpu3d_clear(g, blue4);
        gpu3d_clear_depth(g, 1.0f);
        if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after the clear\n"); return 1; }
        for (ey = 0, bad = 0; ey < TH << my; ey++)
            for (ex = 0; ex < TW << mx; ex++)
                if (elem(g, ex, ey) != BLUE || gpu3d_depth(g, ex, ey) != 1.0f) bad++;
        check(m, bad == 0, "%ux: the clear with MULTISAMPLE_ENABLE %u reaches every element: %u of %u wrong (colour or Z)",
              N, i, bad, (TW << mx) * (TH << my));
    }

    /* 2. the cuts: candidates per element slot */
    memset(mism, 0, sizeof mism);
    memset(tests, 0, sizeof tests);
    for (c = 0; c < 12; c++) {
        cut_tri(v, 32 * 16 + offs[c][0], 32 * 16 + offs[c][1], dirs[c][0], dirs[c][1]);
        gpu3d_clear(g, blue4);
        gpu3d_clear_depth(g, 1.0f);
        if (gpu3d_programs(g, &m->vp, &m->fp, &m->lk)) return 1;
        draw_tri(m, (const s32 (*)[2])v, 0.5f, red3);
        if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after cut %u\n", c); return 1; }
        for (py = 1; py < TH - 1; py++)
            for (px = 1; px < TW - 1; px++)
                for (ey = 0; ey < by; ey++)
                    for (ex = 0; ex < bx; ex++) {
                        u32 e = elem(g, px * bx + ex, py * by + ey), slot = ey * 4 + ex, cand;
                        int in = e == RED ? 1 : e == BLUE ? 0 : -1;
                        if (in < 0) continue;       /* neither: counted below */
                        for (cand = 0; cand < 256; cand++) {
                            int want = inside((const s32 (*)[2])v, (s64)px * 16 + (cand & 15), (s64)py * 16 + (cand >> 4));
                            if (want == 0) continue;
                            tests[slot][cand]++;
                            if ((want > 0) != in) mism[slot][cand]++;
                        }
                    }
    }
    for (ey = 0; ey < by; ey++)
        for (ex = 0; ex < bx; ex++) {
            u32 slot = ey * 4 + ex, best = 0xffffffffu, nbest = 0, cand, tx = 0, ty = 0;
            int si = nv50_ms_sample_at(N, ex, ey);
            char list[200];
            list[0] = 0;
            for (cand = 0; cand < 256; cand++)
                if (mism[slot][cand] < best) best = mism[slot][cand];
            for (cand = 0; cand < 256; cand++)
                if (mism[slot][cand] == best) {
                    if (nbest < 8) snprintf(list + strlen(list), sizeof list - strlen(list), " (%x,%x)", cand & 15, cand >> 4);
                    nbest++;
                }
            if (si >= 0) nv50_ms_sample_pos(N, (u32)si, &tx, &ty, NULL, NULL);
            check(m, si >= 0 && mism[slot][ty * 16 + tx] == best && best == 0,
                  "%ux: element (%u,%u) = sample %d, table position (%x,%x): %u best candidate(s) with %u mismatches of "
                  "%u tests:%s%s", N, ex, ey, si, tx, ty, nbest, best, tests[slot][ty * 16 + tx], list,
                  nbest > 8 ? " ..." : "");
        }

    /* 3. the conformance triangle: counts and samples against the model, Z */
    gpu3d_clear(g, blue4);
    gpu3d_clear_depth(g, 1.0f);
    if (gpu3d_programs(g, &m->vp, &m->fp, &m->lk)) return 1;
    draw_tri(m, conf_tri, 0.25f, red3);
    if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after the triangle\n"); return 1; }
    {
        u32 cbad = 0, sbad = 0, zbad = 0, other = 0, judged = 0;
        for (py = 0; py < TH; py++)
            for (px = 0; px < TW; px++) {
                u32 want = nv50_ms_tri_cover(N, conf_tri, px, py, &edge), got = 0;
                for (ey = 0; ey < by; ey++)
                    for (ex = 0; ex < bx; ex++) {
                        u32 e = elem(g, px * bx + ex, py * by + ey);
                        float z = gpu3d_depth(g, px * bx + ex, py * by + ey);
                        if (e == RED) got++;
                        else if (e != BLUE) other++;
                        if ((e == RED && z != 0.25f) || (e == BLUE && z != 1.0f)) zbad++;
                    }
                if (edge) continue;
                judged++;
                if (got != want) {
                    if (cbad < 4) printf("msaa: %ux: pixel (%u,%u): %u of %u samples covered, the table says %u\n", N, px, py, got, N, want);
                    cbad++;
                }
                for (i = 0; i < N; i++) {
                    nv50_ms_sample_pos(N, i, &x16, &y16, &ex, &ey);
                    if ((elem(g, px * bx + ex, py * by + ey) == RED) !=
                        (inside(conf_tri, (s64)px * 16 + x16, (s64)py * 16 + y16) > 0)) sbad++;
                }
            }
        check(m, cbad == 0 && other == 0, "%ux: conformance triangle: %u of %u pixels with a coverage count other than "
              "the table's, %u elements neither red nor blue", N, cbad, judged, other);
        check(m, sbad == 0, "%ux: conformance triangle: %u samples in/out other than the table's position says", N, sbad);
        check(m, zbad == 0, "%ux: Z elements: %u not at the triangle's depth (covered) or the clear's (not)", N, zbad);
    }

    /* 4. MULTISAMPLE_ENABLE 0: whole pixels */
    gpu3d_multisample(g, 0);
    gpu3d_clear(g, blue4);
    gpu3d_clear_depth(g, 1.0f);
    if (gpu3d_programs(g, &m->vp, &m->fp, &m->lk)) return 1;
    draw_tri(m, conf_tri, 0.25f, red3);
    if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after the MULTISAMPLE_ENABLE 0 triangle\n"); return 1; }
    gpu3d_multisample(g, 1);
    {
        u32 mixed = 0, wrong = 0, onedge_in = 0, onedge = 0;
        for (py = 0; py < TH; py++)
            for (px = 0; px < TW; px++) {
                u32 reds = 0;
                int centre = inside(conf_tri, (s64)px * 16 + 8, (s64)py * 16 + 8);
                for (ey = 0; ey < by; ey++)
                    for (ex = 0; ex < bx; ex++)
                        if (elem(g, px * bx + ex, py * by + ey) == RED) reds++;
                if (reds != 0 && reds != N) mixed++;
                if (centre == 0) { onedge++; if (reds == N) onedge_in++; continue; }
                if ((reds == N) != (centre > 0)) wrong++;
            }
        check(m, mixed == 0 && wrong == 0, "%ux: MULTISAMPLE_ENABLE 0: %u pixels partly covered, %u not by the pixel "
              "centre rule (%u of %u centre-on-edge pixels drawn: the fill rule)", N, mixed, wrong, onedge_in, onedge);
    }
    return 0;
}

/* --------------------------------------------------------- 5: the resolve */

struct variant { u32 control; s32 phase16; const char *name; };

/* the box mean of the N elements of pixel (px, py), per channel, rounded */
static u32 box_mean(const struct gpu3d *g, u32 N, u32 px, u32 py, u32 bpp16)
{
    u32 mx = nv50_ms_shift_x(N), my = nv50_ms_shift_y(N), ex, ey, c, out = 0;
    u32 sum[4] = { 0, 0, 0, 0 };
    for (ey = 0; ey < (1u << my); ey++)
        for (ex = 0; ex < (1u << mx); ex++) {
            u32 e = elem(g, (px << mx) + ex, (py << my) + ey);
            if (bpp16) { sum[0] += e & 31; sum[1] += (e >> 5) & 63; sum[2] += (e >> 11) & 31; }
            else for (c = 0; c < 4; c++) sum[c] += (e >> (8 * c)) & 255;
        }
    if (bpp16) return ((sum[2] + N / 2) / N) << 11 | ((sum[1] + N / 2) / N) << 5 | ((sum[0] + N / 2) / N);
    for (c = 0; c < 4; c++) out |= ((sum[c] + N / 2) / N) << (8 * c);
    return out;
}

static u32 chan_err(u32 a, u32 b, u32 bpp16)
{
    u32 c, e = 0, d;
    if (bpp16) {
        d = (a & 31) > (b & 31) ? (a & 31) - (b & 31) : (b & 31) - (a & 31); if (d > e) e = d;
        d = ((a >> 5) & 63) > ((b >> 5) & 63) ? ((a >> 5) & 63) - ((b >> 5) & 63) : ((b >> 5) & 63) - ((a >> 5) & 63); if (d > e) e = d;
        d = ((a >> 11) & 31) > ((b >> 11) & 31) ? ((a >> 11) & 31) - ((b >> 11) & 31) : ((b >> 11) & 31) - ((a >> 11) & 31); if (d > e) e = d;
        return e;
    }
    for (c = 0; c < 4; c++) {
        u32 x = (a >> (8 * c)) & 255, y = (b >> (8 * c)) & 255;
        d = x > y ? x - y : y - x;
        if (d > e) e = d;
    }
    return e;
}

static void surface_2d(struct pb *p, int src, const struct nv50_bo *b, u32 pitch, u32 w, u32 h, u32 fmt)
{
    if (pitch) pb_nv50_2d_surface(p, src, b->gpu, pitch, w, h, fmt);
    else pb_nv50_2d_surface_tiled(p, src, b->gpu, 0, w, h, fmt);
}

static void blit_2d(struct pb *p, const struct nv50_ms_blit *b, u32 control)
{
    pb_nv50_2d_blit_ctl(p, control, 0, 0, b->dw, b->dh, b->du_int, b->du_frac, b->dv_int, b->dv_frac, b->sx_int,
                        b->sx_frac, b->sy_int, b->sy_frac);
}

static int resolve_checks(struct ms *m, u32 N, u32 fmt, u32 bpp)
{
    static const struct variant var[] = {
        { NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER, 0, "corner, Mesa's origin" },
        { NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER, -8, "corner, -1/2 element" },
        { NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER, 8, "corner, +1/2 element" },
        { NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER, -4, "corner, -1/4 element" },
        { NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER, 4, "corner, +1/4 element" },
        { NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER, -1, "corner, -1/16 element" },
        { NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER, 1, "corner, +1/16 element" },
        { NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CENTER, 0, "centre, Mesa's origin" },
        { NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CENTER, -8, "centre, -1/2 element" },
        { NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CENTER, 8, "centre, +1/2 element" },
    };
    static const float gouraud[3][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 } };
    static const float grey[4] = { 0.125f, 0.25f, 0.375f, 1 };
    static u32 want[TH][TW];
    struct gpu3d *g = m->g;
    struct pb *p = &g->bc.pb;
    struct nv50_bo *lin, *tmp = NULL;
    u32 pitch = (TW * bpp + 63) & ~63u, bpp16 = bpp == 2;
    u32 i, px, py, best = 0, best_err = 0xffffffffu, best_exact = 0;
    const char *fname = bpp16 ? "B5G6R5" : "BGRA8";

    if (gpu3d_targets_ms(g, 1, TW, TH, fmt, bpp, N, 0)) return 1;
    gpu3d_multisample(g, 1);
    gpu3d_clear(g, grey);
    if (gpu3d_programs(g, &m->vp, &m->fp, &m->lk)) return 1;
    draw_tri(m, conf_tri, 0.5f, gouraud);
    if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after the Gouraud triangle\n"); return 1; }
    for (py = 0; py < TH; py++)
        for (px = 0; px < TW; px++) want[py][px] = box_mean(g, N, px, py, bpp16);
    if (!(lin = nv50_bo_new_kernel(g->core, (u64)pitch * TH, 0)) || !lin->cpu) { printf("msaa: no linear buffer\n"); return 1; }
    if (N == 8) {
        u32 tp = nv50_ms_pitch(TW, bpp * 8, 2), tr = nv50_ms_rows(TH, 2);
        struct nv50_bo_alloc_in in;
        struct nv50_bo_alloc_out out;
        memset(&in, 0, sizeof in);
        in.size = (u64)tp * tr;
        in.domain = NV50_BO_DOMAIN_VRAM;
        in.memtype = 0x70;
        in.layout = NV50_BO_LAYOUT_BLOCK;
        if (nv50_bo_alloc(g->core, &in, 0, &out) != NV50_OK || !(tmp = nv50_bo_lookup(g->core, out.handle))) {
            printf("msaa: no 8x intermediate\n");
            return 1;
        }
    }
    for (i = 0; i < sizeof var / sizeof var[0]; i++) {
        struct nv50_ms_blit b;
        u32 err = 0, exact = 0, within1 = 0, worst_x = 0, worst_y = 0, worst_got = 0;
        memset(lin->cpu, 0xee, (size_t)pitch * TH);
        nv50_bar_flush(g->core);
        pb_space(p, 120);
        pb_nv50_2d_operation(p, NV50_2D_OPERATION_SRCCOPY, 0);
        if (N == 8) {
            nv50_ms_resolve_blit(TW, TH, N, 0, var[i].phase16, &b);
            surface_2d(p, 0, tmp, 0, b.dw, b.dh, fmt);
            surface_2d(p, 1, g->rt[0], 0, b.sw, b.sh, fmt);
            blit_2d(p, &b, var[i].control);
            nv50_ms_resolve_blit(TW, TH, N, 1, var[i].phase16, &b);
            surface_2d(p, 0, lin, pitch, b.dw, b.dh, fmt);
            surface_2d(p, 1, tmp, 0, b.sw, b.sh, fmt);
            blit_2d(p, &b, var[i].control);
        } else {
            nv50_ms_resolve_blit(TW, TH, N, 0, var[i].phase16, &b);
            surface_2d(p, 0, lin, pitch, b.dw, b.dh, fmt);
            surface_2d(p, 1, g->rt[0], 0, b.sw, b.sh, fmt);
            blit_2d(p, &b, var[i].control);
        }
        if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after the resolve\n"); return 1; }
        for (py = 0; py < TH; py++)
            for (px = 0; px < TW; px++) {
                u32 got = 0, e;
                memcpy(&got, (const u8 *)lin->cpu + py * pitch + px * bpp, bpp);
                e = chan_err(got, want[py][px], bpp16);
                if (e == 0) exact++;
                if (e <= 1) within1++;
                if (e > err) { err = e; worst_x = px; worst_y = py; worst_got = got; }
            }
        printf("msaa: %ux %s resolve, %s (phase %d/16): max error %u, %u of %u pixels exact, %u within 1; worst at "
               "(%u,%u): %0*x, box mean %0*x\n", N, fname, var[i].name, var[i].phase16, err, exact, TW * TH, within1,
               worst_x, worst_y, (int)bpp * 2, (unsigned)worst_got, (int)bpp * 2, (unsigned)want[worst_y][worst_x]);
        if (err < best_err || (err == best_err && exact > best_exact)) { best = i; best_err = err; best_exact = exact; }
    }
    check(m, best_err <= 1, "%ux %s resolve: best is %s (phase %d/16) with max error %u (want <= 1); core/msaa.h uses "
          "corner, phase %d: %s", N, fname, var[best].name, var[best].phase16, best_err, NV50_MS_RESOLVE_PHASE16,
          var[best].phase16 == NV50_MS_RESOLVE_PHASE16 &&
                  var[best].control == (NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER)
              ? "the same" : "CHANGE NV50_MS_RESOLVE_PHASE16 / the origin to the best");
    nv50_bo_free(g->core, lin->handle, 0, 0);
    if (tmp) nv50_bo_free(g->core, tmp->handle, 0, 0);
    return 0;
}

/* --------------------------------------------------------- 7: alpha to coverage */

/* the target's elements: none (0), all (2) or some (1) of each pixel's
 * samples hold `col` in colour (the alpha left out); counts per kind in
 * n[3] */
static void a2c_count(struct gpu3d *g, u32 N, u32 col, u32 n[3])
{
    u32 mx = nv50_ms_shift_x(N), my = nv50_ms_shift_y(N), px, py, ex, ey;
    n[0] = n[1] = n[2] = 0;
    for (py = 0; py < TH; py++)
        for (px = 0; px < TW; px++) {
            u32 k = 0;
            for (ey = 0; ey < 1u << my; ey++)
                for (ex = 0; ex < 1u << mx; ex++)
                    if (((elem(g, (px << mx) + ex, (py << my) + ey) ^ col) & 0xffffffu) == 0) k++;
            n[k == 0 ? 0 : k == N ? 2 : 1]++;
        }
}

/* each pixel's mask of the samples holding `col` (the alpha left out) */
static void a2c_masks(struct gpu3d *g, u32 N, u32 col, u8 (*m)[TW])
{
    u32 px, py, s, ex = 0, ey = 0;
    for (py = 0; py < TH; py++)
        for (px = 0; px < TW; px++) {
            m[py][px] = 0;
            for (s = 0; s < N; s++) {
                nv50_ms_sample_pos(N, s, NULL, NULL, &ex, &ey);
                if (((elem(g, (px << nv50_ms_shift_x(N)) + ex, (py << nv50_ms_shift_y(N)) + ey) ^ col) & 0xffffffu) == 0)
                    m[py][px] |= (u8)(1u << s);
            }
        }
}

/* the whole target, two triangles of the vertex colour rgba */
static void a2c_quad(struct ms *m, const float rgba[4])
{
    static const s32 q[2][3][2] = { { { 0, 0 }, { TW * 16, 0 }, { 0, TH * 16 } },
                                    { { TW * 16, 0 }, { TW * 16, TH * 16 }, { 0, TH * 16 } } };
    float c[3][4];
    u32 i;
    for (i = 0; i < 3; i++) memcpy(c[i], rgba, 16);
    draw_tri(m, q[0], 0.5f, (const float (*)[4])c);
    draw_tri(m, q[1], 0.5f, (const float (*)[4])c);
}

static int a2c_checks(struct ms *m, u32 N, int lut)
{
    /* ps 1.x: r0 is the colour output as it is, not saturated
     * (shader/frontend/d3dsm.c); the vertex colour (clamped to [0, 1] by
     * the vertex stage) doubled, and biased and doubled */
    static const char ps_hi[] = "ps_1_1\n add r0, v0, v0\n";       /* (0.5, 0.5, 0.5, 0.75) -> alpha 1.5 */
    static const char ps_lo[] = "ps_1_1\n mov r0, v0_bx2\n";       /* (1, 1, 1, 0.25) -> alpha -0.5 */
    static const float half[4] = { 1, 1, 1, 0.5f }, hi[4] = { 0.5f, 0.5f, 0.5f, 0.75f }, lo[4] = { 1, 1, 1, 0.25f };
    struct gpu3d *g = m->g;
    struct pb *p = &g->bc.pb;
    struct sh_program fhi, flo;
    struct sh_nv50_linkage lhi, llo;
    struct sh_diag d;
    u32 n[3], white = 0xffffffffu, i;
    int r = 0;
    memset(&fhi, 0, sizeof fhi);
    memset(&flo, 0, sizeof flo);
    if (compile(ps_hi, &fhi) || compile(ps_lo, &flo)) return 1;
    if (sh_nv50_link(&m->vp, &fhi, &lhi, &d) || sh_nv50_link(&m->vp, &flo, &llo, &d)) {
        printf("msaa: link: %s\n", d.msg);
        r = 1;
        goto out;
    }
    if (gpu3d_targets_ms(g, 1, TW, TH, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, N, GPU3D_ZETA)) { r = 1; goto out; }
    gpu3d_multisample(g, 1);
    /* TQ5: alpha outside [0, 1] from the pixel program */
    for (i = 0; i < 2; i++) {
        gpu3d_clear(g, blue4);
        if (gpu3d_programs(g, &m->vp, i ? &flo : &fhi, i ? &llo : &lhi)) { r = 1; goto out; }
        g3d_ms_ctrl(p, 1, 0);
        a2c_quad(m, i ? lo : hi);
        g3d_ms_ctrl(p, 0, 0);
        if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after the alpha-to-coverage draw\n"); r = 1; goto out; }
        a2c_count(g, N, white, n);
        check(m, i ? n[1] == 0 && n[2] == 0 : n[2] == TW * TH,
              "%ux alpha to coverage: a pixel program's alpha %s covers %s (pixels: %u none, %u some, %u every sample)",
              N, i ? "-0.5" : "1.5", i ? "no sample" : "every sample", n[0], n[1], n[2]);
    }
    if (gpu3d_programs(g, &m->vp, &m->fp, &m->lk)) { r = 1; goto out; }
    /* TQ6: MULTISAMPLE_ENABLE 0 on the multisampled target, alpha 1/2 */
    for (i = 0; i < 2; i++) {
        gpu3d_clear(g, blue4);
        gpu3d_multisample(g, i);
        g3d_ms_ctrl(p, 1, 0);
        a2c_quad(m, half);
        g3d_ms_ctrl(p, 0, 0);
        if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after the alpha-to-coverage draw\n"); r = 1; goto out; }
        a2c_count(g, N, white, n);
        printf("msaa: info %ux alpha to coverage, alpha 1/2, MULTISAMPLE_ENABLE %u: %u pixels with no sample written, "
               "%u with some, %u with every one (of %u)\n", N, i, n[0], n[1], n[2], TW * TH);
    }
    gpu3d_multisample(g, 1);
    /* TQ11: COVERAGE_LUT (no description in the rnndb, written by nobody) */
    if (lut) {
        static const u32 v[4] = { 0x00000000u, 0xffffffffu, 0x03020100u, 0x0f0f0f0fu };
        static u8 m0[TH][TW], m1[TH][TW];
        u32 k, base[3], intr, x, y, diff;
        gpu3d_clear(g, blue4);
        g3d_ms_ctrl(p, 1, 0);
        a2c_quad(m, half);
        if (gpu3d_finish(g, 2000)) { r = 1; goto out; }
        a2c_count(g, N, white, base);
        a2c_masks(g, N, white, m0);
        for (k = 0; k < 4; k++) {
            pb_space(p, 8);
            pb_begin(p, NV50_SUBCH_3D, NV50_3D_COVERAGE_LUT(0), 4);
            for (i = 0; i < 4; i++) pb_push(p, v[k]);
            gpu3d_clear(g, blue4);
            a2c_quad(m, half);
            if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after COVERAGE_LUT %08x\n", v[k]); r = 1; goto out; }
            intr = nv_rd32(g->core, 0x400100);
            a2c_count(g, N, white, n);
            a2c_masks(g, N, white, m1);
            for (diff = 0, y = 0; y < TH; y++)
                for (x = 0; x < TW; x++)
                    if (m0[y][x] != m1[y][x]) diff++;
            printf("msaa: info %ux COVERAGE_LUT[0..3] = %08x: PGRAPH_INTR %08x; alpha 1/2 under alpha to coverage: "
                   "%u/%u/%u pixels none/some/every sample (without the write %u/%u/%u), %u pixels' masks changed "
                   "(mask at 0,0 %02x, at 1,1 %02x)\n", N, v[k], intr, n[0], n[1], n[2], base[0], base[1], base[2], diff,
                   m1[0][0], m1[1][1]);
            if (intr) { printf("msaa: PGRAPH reports an interrupt: COVERAGE_LUT not tried further\n"); break; }
        }
        g3d_ms_ctrl(p, 0, 0);
    }
    /* TQ6 at 1x: a single-sampled target */
    if (gpu3d_targets(g, 1, TW, TH, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, GPU3D_ZETA)) { r = 1; goto out; }
    for (i = 0; i < 2; i++) {
        u32 x, y, w = 0;
        gpu3d_clear(g, blue4);
        gpu3d_multisample(g, i);
        g3d_ms_ctrl(p, 1, 0);
        a2c_quad(m, half);
        g3d_ms_ctrl(p, 0, 0);
        if (gpu3d_finish(g, 2000)) { r = 1; goto out; }
        for (y = 0; y < TH; y++)
            for (x = 0; x < TW; x++)
                if (((elem(g, x, y) ^ white) & 0xffffffu) == 0) w++;
        printf("msaa: info 1x alpha to coverage, alpha 1/2, MULTISAMPLE_ENABLE %u: %u of %u pixels written\n", i, w,
               TW * TH);
    }
    gpu3d_multisample(g, 0);
out:
    g3d_ms_ctrl(p, 0, 0);
    sh_program_free(&fhi);
    sh_program_free(&flo);
    return r;
}

/* --------------------------------------------------------- 6: the upload */

static int upload_checks(struct ms *m, u32 N)
{
    struct gpu3d *g = m->g;
    struct pb *p = &g->bc.pb;
    struct nv50_bo *lin;
    u32 pitch = (TW * 4 + 63) & ~63u, mx = nv50_ms_shift_x(N), my = nv50_ms_shift_y(N), rule, x, y;
    u32 bad[2] = { 0, 0 };
    if (gpu3d_targets_ms(g, 1, TW, TH, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, N, 0)) return 1;
    if (!(lin = nv50_bo_new_kernel(g->core, (u64)pitch * TH, 0)) || !lin->cpu) { printf("msaa: no linear buffer\n"); return 1; }
    for (y = 0; y < TH; y++)
        for (x = 0; x < TW; x++) {
            u32 v = 0xff000000u | (((x * 0x010307u) ^ (y * 0x111319u)) & 0x00ffffffu);
            memcpy((u8 *)lin->cpu + y * pitch + x * 4, &v, 4);
        }
    nv50_bar_flush(g->core);
    for (rule = 0; rule < 2; rule++) {
        struct nv50_ms_blit b;
        u32 first = 0, fx = 0, fy = 0, fw = 0;
        nv50_ms_upload_blit(TW, TH, N, rule, &b);
        gpu3d_clear(g, blue4);
        pb_space(p, 80);
        pb_nv50_2d_operation(p, NV50_2D_OPERATION_SRCCOPY, 0);
        surface_2d(p, 0, g->rt[0], 0, b.dw, b.dh, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
        surface_2d(p, 1, lin, pitch, b.sw, b.sh, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
        blit_2d(p, &b, b.control);
        if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after the upload\n"); return 1; }
        for (y = 0; y < TH << my; y++)
            for (x = 0; x < TW << mx; x++) {
                u32 want = 0, got = elem(g, x, y);
                memcpy(&want, (const u8 *)lin->cpu + (y >> my) * pitch + (x >> mx) * 4, 4);
                if (got != want) {
                    if (!bad[rule]) { first = got; fx = x; fy = y; fw = want; }
                    bad[rule]++;
                }
            }
        printf("msaa: %ux upload rule %s (SRC %d.%08x, DU %u.%08x): %u of %u elements not their pixel's value%s",
               N, rule == NV50_MS_UPLOAD_CORNER ? "corner, SRC 0" : "centre, SRC -(1/2 - 1/(2N))", b.sx_int, b.sx_frac,
               b.du_int, b.du_frac, bad[rule], (TW << mx) * (TH << my), bad[rule] ? "; first " : "\n");
        if (bad[rule]) printf("at element (%u,%u): %08x, want %08x\n", fx, fy, first, fw);
    }
    check(m, bad[NV50_MS_UPLOAD_RULE] == 0, "%ux upload: the rule core/msaa.h uses (%s) replicates exactly%s", N,
          NV50_MS_UPLOAD_RULE == NV50_MS_UPLOAD_CORNER ? "corner" : "centre",
          bad[NV50_MS_UPLOAD_RULE] && !bad[1 - NV50_MS_UPLOAD_RULE] ? " (the other one does: CHANGE NV50_MS_UPLOAD_RULE)" : "");
    nv50_bo_free(g->core, lin->handle, 0, 0);
    return 0;
}

/* ------------------------------------------------- 8: the viewport's edges */

#define EDGE_CLIP_MESA 0x0000u         /* Mesa's (nv50_stateobj.h defines NV50_SCISSORS_CLIPPING; screen.c:607-612) */

/* A clip-space vertex for window position (wx, wy) (pixel (x, y) spans
 * [x, x + 1)) under the viewport edge_viewport set, at depth z, scaled by
 * w (the same point after the divide) */
struct edge_vp { float sx, sy, tx, ty; };

static void edge_viewport(struct gpu3d *g, struct edge_vp *v, u32 clip, int d3d, u32 vx, u32 vy, u32 vw, u32 vh)
{
    struct pb *p = &g->bc.pb;
    float half = d3d ? 0.5f : 0.0f;
    union { float f; u32 u; } c[6];
    u32 i;
    v->sx = (float)vw * 0.5f;
    v->sy = -(float)vh * 0.5f;
    v->tx = (float)vx + (float)vw * 0.5f + half;
    v->ty = (float)vy + (float)vh * 0.5f + half;
    c[0].f = v->sx; c[1].f = v->sy; c[2].f = 1.0f;
    c[3].f = v->tx; c[4].f = v->ty; c[5].f = 0.0f;
    pb_space(p, 20);
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_VIEWPORT_TRANSFORM_EN, 1);
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_VIEW_VOLUME_CLIP_CTRL, clip);
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_VIEWPORT_SCALE_X(0), 3);
    for (i = 0; i < 3; i++) pb_push(p, c[i].u);
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_VIEWPORT_TRANSLATE_X(0), 3);
    for (i = 3; i < 6; i++) pb_push(p, c[i].u);
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_SCISSOR_HORIZ(0), 2);   /* the viewport, as the HAL and gl/ keep it */
    pb_push(p, vx | (vx + vw) << 16);
    pb_push(p, vy | (vy + vh) << 16);
}

static void edge_restore(struct gpu3d *g)
{
    struct pb *p = &g->bc.pb;
    pb_space(p, 8);
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_VIEWPORT_TRANSFORM_EN, 0);   /* g3d_init's */
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_VIEW_VOLUME_CLIP_CTRL, 0x1);
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_SCISSOR_HORIZ(0), 2);
    pb_push(p, g->w << 16);
    pb_push(p, g->h << 16);
}

static void edge_vtx(const struct ms *m, struct gpu3d_vertex *o, const struct edge_vp *v, double wx, double wy, float z,
                     float w)
{
    o->a[m->apos][0] = (float)((wx - v->tx) / v->sx) * w;
    o->a[m->apos][1] = (float)((wy - v->ty) / v->sy) * w;
    o->a[m->apos][2] = z * w;
    o->a[m->apos][3] = w;
    memcpy(o->a[m->acol], red3[0], 16);
}

/* the window rectangle [x0, x1) x [y0, y1) as two triangles, at w */
static void edge_rect(struct ms *m, const struct edge_vp *v, double x0, double y0, double x1, double y1, float w)
{
    struct gpu3d_vertex q[6];
    memset(q, 0, sizeof q);
    edge_vtx(m, &q[0], v, x0, y0, 0.5f, w);
    edge_vtx(m, &q[1], v, x1, y0, 0.5f, w);
    edge_vtx(m, &q[2], v, x0, y1, 0.5f, w);
    q[3] = q[1];
    edge_vtx(m, &q[4], v, x1, y1, 0.5f, w);
    q[5] = q[2];
    gpu3d_draw(m->g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, q, 6, m->nattr);
}

/* the samples' tally of one scene against the window rectangle [ax0, ax1)
 * x [ay0, ay1) clipped to the viewport (vx, vy, vw, vh): every sample in
 * it red, none outside. Returns the samples lost plus those drawn outside;
 * the masks of the sample indices lost in the viewport's first row and
 * first column (the corner apart) and in its corner pixel. */
struct edge_tally { u32 lost, extra, lost_row, lost_col, lost_other, row_mask, col_mask, corner_mask; };

static void edge_count(const struct gpu3d *g, u32 N, int ax0, int ay0, int ax1, int ay1, u32 vx, u32 vy, u32 vw, u32 vh,
                       struct edge_tally *t)
{
    u32 px, py, s, ex, ey;
    memset(t, 0, sizeof *t);
    for (py = 0; py < g->h; py++)
        for (px = 0; px < g->w; px++)
            for (s = 0; s < N; s++) {
                int want = (int)px >= ax0 && (int)px < ax1 && (int)py >= ay0 && (int)py < ay1 && px >= vx &&
                           px < vx + vw && py >= vy && py < vy + vh;
                int got;
                nv50_ms_sample_pos(N, s, NULL, NULL, &ex, &ey);
                got = elem(g, (px << g->ms_x) + ex, (py << g->ms_y) + ey) == RED;
                if (got && !want) t->extra++;
                if (!want || got) continue;
                t->lost++;
                if (px == vx && py == vy) t->corner_mask |= 1u << s;
                else if (py == vy) { t->lost_row++; t->row_mask |= 1u << s; }
                else if (px == vx) { t->lost_col++; t->col_mask |= 1u << s; }
                else t->lost_other++;
            }
}

static void edge_mask_str(char *b, size_t n, u32 mask)
{
    u32 s;
    b[0] = 0;
    if (!mask) { snprintf(b, n, "none"); return; }
    for (s = 0; s < 8; s++)
        if (mask & 1u << s) snprintf(b + strlen(b), n - strlen(b), "%s%u", b[0] ? "," : "", s);
}

/* One clip setting and convention: the scenes on two viewports, judged
 * where bit n of `judge` is set for scene n (else an info line). 1 when
 * the run could not go on. */
static int edge_case(struct ms *m, u32 N, u32 clip, int d3d, const char *name, u32 judge)
{
    static const u32 vps[2][4] = { { 0, 0, TW, TH }, { 8, 4, 40, 48 } };
    struct gpu3d *g = m->g;
    struct edge_vp v;
    struct edge_tally t;
    u32 k, sc;
    for (k = 0; k < 2; k++) {
        u32 vx = vps[k][0], vy = vps[k][1], vw = vps[k][2], vh = vps[k][3];
        for (sc = 0; sc < 5; sc++) {
            static const char *const scn[5] = { "16x16 rectangle on the corner", "rectangle 1 viewport beyond each edge",
                                                "triangle with vertices 1e6 pixels out",
                                                "triangle with vertices 1e4 pixels out",
                                                "triangle with vertices 1e5 pixels out" };
            static const double far_[5] = { 0, 0, 1e6, 1e4, 1e5 };
            char rm[24], cm[24], km[24];
            int ax0 = (int)vx, ay0 = (int)vy, ax1 = (int)vx + 16, ay1 = (int)vy + 16;
            gpu3d_clear(g, blue4);
            gpu3d_clear_depth(g, 1.0f);
            if (gpu3d_programs(g, &m->vp, &m->fp, &m->lk)) return 1;
            edge_viewport(g, &v, clip, d3d, vx, vy, vw, vh);
            if (sc == 0) edge_rect(m, &v, vx, vy, vx + 16, vy + 16, 1.0f);
            else if (sc == 1) {
                edge_rect(m, &v, (double)vx - vw, (double)vy - vh, (double)vx + 2.0 * vw, (double)vy + 2.0 * vh, 1.0f);
                ax0 = ay0 = -1000; ax1 = ay1 = 1000;
            } else {
                struct gpu3d_vertex q[3];
                memset(q, 0, sizeof q);
                edge_vtx(m, &q[0], &v, -far_[sc], -far_[sc], 0.5f, 1.0f);
                edge_vtx(m, &q[1], &v, 3.0 * far_[sc], -far_[sc], 0.5f, 1.0f);
                edge_vtx(m, &q[2], &v, -far_[sc], 3.0 * far_[sc], 0.5f, 1.0f);
                gpu3d_draw(g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, q, 3, m->nattr);
                ax0 = ay0 = -1000; ax1 = ay1 = 1000;
            }
            edge_restore(g);
            if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after an edge scene\n"); return 1; }
            edge_count(g, N, ax0, ay0, ax1, ay1, vx, vy, vw, vh, &t);
            edge_mask_str(km, sizeof km, t.corner_mask);
            edge_mask_str(rm, sizeof rm, t.row_mask);
            edge_mask_str(cm, sizeof cm, t.col_mask);
            if (judge & 1u << sc)
                check(m, t.lost == 0 && t.extra == 0, "%ux edge: %s, clip ctrl %04x, viewport %u,%u %ux%u, %s: %u samples "
                      "lost (corner pixel: samples %s; first row: samples %s, %u lost; first column: samples %s, %u lost; "
                      "elsewhere: %u), %u drawn outside", N, name, clip, vx, vy, vw, vh, scn[sc], t.lost, km, rm, t.lost_row, cm, t.lost_col,
                      t.lost_other, t.extra);
            else
                printf("msaa: info %ux edge: %s, clip ctrl %04x, viewport %u,%u %ux%u, %s: %u samples lost (corner pixel: "
                       "samples %s; first row: samples %s, %u lost; first column: samples %s, %u lost; elsewhere: %u), %u "
                       "drawn outside\n", N, name,
                       clip, vx, vy, vw, vh, scn[sc], t.lost, km, rm, t.lost_row, cm, t.lost_col, t.lost_other, t.extra);
        }
    }
    return 0;
}

/* Depth and w clipping under two clip settings: a quad whose depth runs
 * from -0.5 to 1.5 across the viewport and a triangle with a vertex
 * behind the eye (w < 0), each drawn under `a` and `b`; the elements
 * away from the viewport's first row and column must match. */
static int edge_zw(struct ms *m, u32 N, u32 a, u32 b, int judge)
{
    struct gpu3d *g = m->g;
    u32 *img[2], sc, k, ex, ey, n = (TW << g->ms_x) * (TH << g->ms_y);
    struct edge_vp v;
    for (k = 0; k < 2; k++)
        if (!(img[k] = malloc(n * sizeof(u32)))) return 1;
    for (sc = 0; sc < 2; sc++) {
        u32 diff = 0, drawn = 0, xmin = 0xffffffffu, xmax = 0;
        for (k = 0; k < 2; k++) {
            struct gpu3d_vertex q[6];
            gpu3d_clear(g, blue4);
            gpu3d_clear_depth(g, 1.0f);
            if (gpu3d_programs(g, &m->vp, &m->fp, &m->lk)) { free(img[0]); free(img[1]); return 1; }
            edge_viewport(g, &v, k ? b : a, 1, 0, 0, TW, TH);
            memset(q, 0, sizeof q);
            if (sc == 0) {
                edge_vtx(m, &q[0], &v, -8.0, -8.0, -0.5f - 16.0f / TW, 1.0f);
                edge_vtx(m, &q[1], &v, TW + 8.0, -8.0, 1.5f + 16.0f / TW, 1.0f);
                edge_vtx(m, &q[2], &v, -8.0, TH + 8.0, -0.5f - 16.0f / TW, 1.0f);
                q[3] = q[1];
                edge_vtx(m, &q[4], &v, TW + 8.0, TH + 8.0, 1.5f + 16.0f / TW, 1.0f);
                q[5] = q[2];
                gpu3d_draw(g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, q, 6, m->nattr);
            } else {
                edge_vtx(m, &q[0], &v, 8.0, 8.0, 0.25f, 1.0f);
                edge_vtx(m, &q[1], &v, 56.0, 8.0, 0.25f, 1.0f);
                edge_vtx(m, &q[2], &v, 32.0, 120.0, 0.75f, 1.0f);
                q[2].a[m->apos][3] = -0.5f;     /* behind the eye: clipped where w and z cross */
                q[2].a[m->apos][2] = -0.75f;
                gpu3d_draw(g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, q, 3, m->nattr);
            }
            edge_restore(g);
            if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after a depth scene\n"); free(img[0]); free(img[1]); return 1; }
            for (ey = 0; ey < TH << g->ms_y; ey++)
                for (ex = 0; ex < TW << g->ms_x; ex++) img[k][ey * (TW << g->ms_x) + ex] = elem(g, ex, ey);
        }
        for (ey = 1u << g->ms_y; ey < TH << g->ms_y; ey++)
            for (ex = 1u << g->ms_x; ex < TW << g->ms_x; ex++) {
                u32 i = ey * (TW << g->ms_x) + ex;
                if (img[0][i] != img[1][i]) diff++;
                if (img[1][i] == RED) {
                    drawn++;
                    if ((ex >> g->ms_x) < xmin) xmin = ex >> g->ms_x;
                    if ((ex >> g->ms_x) > xmax) xmax = ex >> g->ms_x;
                }
            }
        if (judge)
            check(m, diff == 0 && drawn > 0, "%ux edge: %s under clip ctrl %04x as under %04x: %u elements differ (the "
                  "viewport's first row and column apart), %u drawn, columns %d to %d", N,
                  sc ? "a triangle with a vertex behind the eye (w -0.5)" : "a quad of depth -0.5 to 1.5 (D3D's [0, 1] kept)",
                  b, a, diff, drawn, drawn ? (int)xmin : -1, drawn ? (int)xmax : -1);
        else
            printf("msaa: info %ux edge: %s under clip ctrl %04x as under %04x: %u elements differ (the viewport's first "
                   "row and column apart), %u drawn, columns %d to %d\n", N,
                   sc ? "a triangle with a vertex behind the eye (w -0.5)" : "a quad of depth -0.5 to 1.5 (D3D's [0, 1] kept)",
                   b, a, diff, drawn, drawn ? (int)xmin : -1, drawn ? (int)xmax : -1);
    }
    free(img[0]);
    free(img[1]);
    return 0;
}

/* Points and lines across the viewport's edges: an 8-pixel sprite
 * (POINT_SPRITE_ENABLE, the HAL's points of a size) centred 2 pixels
 * outside the left, the top and the right edge of the inner viewport and
 * one 2 pixels inside the left edge; a one-pixel line from 6 pixels
 * outside the left edge to 16 inside, and one from 8 above the top edge
 * to 16 below it: the samples each draws under each setting (info
 * lines). */
static int edge_points(struct ms *m, u32 N)
{
    static const u32 clips[5] = { G3D_CLIP_FRUSTUM, G3D_CLIP_SCISSOR, 0x1000u, EDGE_CLIP_MESA, G3D_CLIP_SCISSOR_ZCLAMP };
    static const double ctr[6][4] = { { 6.0, 24.0, 0, 0 }, { 24.0, 2.0, 0, 0 }, { 50.0, 24.0, 0, 0 },
                                      { 10.0, 24.0, 0, 0 }, { 2.0, 24.5, 24.0, 24.5 }, { 20.5, -4.0, 20.5, 20.0 } };
    static const char *const cn[6] = { "point 2 out left", "2 out top", "2 out right", "2 in left", "line across the left",
                                       "across the top" };
    struct gpu3d *g = m->g;
    struct pb *p = &g->bc.pb;
    struct edge_vp v;
    u32 c, d3d, i, px, py, s, ex, ey;
    for (d3d = 0; d3d < 2; d3d++)
        for (c = 0; c < NV_ARRAY_SIZE(clips); c++) {
            char line[300];
            line[0] = 0;
            for (i = 0; i < 6; i++) {
                struct gpu3d_vertex q[2];
                double o = d3d ? 0.5 : 0.0;
                u32 n = 0;
                gpu3d_clear(g, blue4);
                gpu3d_clear_depth(g, 1.0f);
                if (gpu3d_programs(g, &m->vp, &m->fp, &m->lk)) return 1;
                edge_viewport(g, &v, clips[c], (int)d3d, 8, 4, 40, 48);
                memset(q, 0, sizeof q);
                edge_vtx(m, &q[0], &v, ctr[i][0] + o, ctr[i][1] + o, 0.5f, 1.0f);
                if (i < 4) {
                    pb_space(p, 4);
                    pb_method1(p, NV50_SUBCH_3D, NV50_3D_POINT_SPRITE_ENABLE, 1);
                    gpu3d_point_size(g, 8.0f);
                    gpu3d_draw(g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_POINTS, q, 1, m->nattr);
                    pb_space(p, 2);
                    pb_method1(p, NV50_SUBCH_3D, NV50_3D_POINT_SPRITE_ENABLE, 0);
                    gpu3d_point_size(g, 1.0f);
                } else {
                    edge_vtx(m, &q[1], &v, ctr[i][2] + o, ctr[i][3] + o, 0.5f, 1.0f);
                    gpu3d_draw(g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINES, q, 2, m->nattr);
                }
                edge_restore(g);
                if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after a point or line\n"); return 1; }
                for (py = 0; py < TH; py++)
                    for (px = 0; px < TW; px++)
                        for (s = 0; s < N; s++) {
                            nv50_ms_sample_pos(N, s, NULL, NULL, &ex, &ey);
                            if (elem(g, (px << g->ms_x) + ex, (py << g->ms_y) + ey) == RED) n++;
                        }
                snprintf(line + strlen(line), sizeof line - strlen(line), "%s%s: %u", i ? ", " : "", cn[i], n);
            }
            printf("msaa: info %ux edge: %s, clip ctrl %04x, viewport 8,4 40x48, samples drawn (an 8-pixel sprite: 64 x "
                   "%u): %s\n", N, d3d ? "D3D's half pixel" : "GL's viewport", clips[c], N, line);
        }
    return 0;
}

/* Depths outside [0, 1] and at the far plane under the HAL's viewport for
 * XYZRHW draws (scale z 1, translate 0, DEPTH_RANGE [0, 1]): a quad over
 * the viewport at one window depth z, at w 1, 2, 3, 1/0.7, 10.3, 0.37
 * and 7 (rhw 1 / w), drawn under `clip` (a) with ZFUNC ALWAYS and writes
 * over a Z buffer cleared to 0.5, (b) with LEQUAL over one cleared to
 * 1.0, (c) the same with the depth 0.75 exported by the pixel program,
 * (d) ALWAYS with the program exporting 0.75 z, and a quad whose depth
 * runs from -0.5 to 1.5 across the viewport (ALWAYS). With `judge`:
 * every element drawn, (a) and (b) store z clamped to [0, 1], (c) 0.75
 * and (d) 0.75 z clamped to [0, 1] within 4 ulps (the colour's 0.75 is
 * interpolated; the program sees the fragment's z unclamped), the ramp 0
 * to 1; else info lines. */
static int edge_depth(struct ms *m, u32 N, u32 clip, int judge)
{
    static const float zs[] = { 0.0f, 0.5f, 1.0f, 1.00000012f, 1.2f, 5.0f, -0.1f, -1e-7f };
    static const float ws[] = { 1.0f, 2.0f, 3.0f, 1.42857146f, 10.3f, 0.37f, 7.0f };
    static const float c75[4] = { 0.75f, 0.0f, 0.0f, 1.0f };
    static const char *const pn[4] = { "ALWAYS over 0.5", "LEQUAL over 1.0", "LEQUAL over 1.0, depth 0.75 exported",
                                       "ALWAYS, depth 0.75 z exported" };
    struct gpu3d *g = m->g;
    struct pb *p = &g->bc.pb;
    struct edge_vp v;
    u32 iz, iw, pass, ex, ey, ew = TW << g->ms_x, eh = TH << g->ms_y, nz = NV_ARRAY_SIZE(zs);
    for (iz = 0; iz <= nz; iz++)
        for (iw = 0; iw < (iz < nz ? NV_ARRAY_SIZE(ws) : 1u); iw++)
            for (pass = 0; pass < (iz < nz ? 4u : 1u); pass++) {
                const struct sh_program *fp = pass == 3 ? &m->fpz : pass == 2 ? &m->fpd : &m->fp;
                const struct sh_nv50_linkage *lk = pass == 3 ? &m->lkz : pass == 2 ? &m->lkd : &m->lk;
                struct gpu3d_vertex q[6];
                float w = ws[iw], z = iz < nz ? zs[iz] : 0.0f, zmin = 9.0f, zmax = -9.0f, want, tol = 0.0f;
                u32 drawn = 0, i;
                int ok;
                char line[300];
                gpu3d_clear(g, blue4);
                gpu3d_clear_depth(g, pass == 1 || pass == 2 ? 1.0f : 0.5f);
                if (gpu3d_programs(g, &m->vp, fp, lk)) return 1;
                edge_viewport(g, &v, clip, 1, 0, 0, TW, TH);
                pb_space(p, 4);
                pb_method1(p, NV50_SUBCH_3D, NV50_3D_DEPTH_TEST_ENABLE, 1);
                pb_method1(p, NV50_SUBCH_3D, NV50_3D_DEPTH_TEST_FUNC,
                           pass == 1 || pass == 2 ? NV50_3D_DEPTH_TEST_FUNC_LEQUAL : NV50_3D_DEPTH_TEST_FUNC_ALWAYS);
                memset(q, 0, sizeof q);
                if (iz < nz) {
                    edge_vtx(m, &q[0], &v, -8.0, -8.0, z, w);
                    edge_vtx(m, &q[1], &v, TW + 8.0, -8.0, z, w);
                    edge_vtx(m, &q[2], &v, -8.0, TH + 8.0, z, w);
                    edge_vtx(m, &q[4], &v, TW + 8.0, TH + 8.0, z, w);
                } else {
                    edge_vtx(m, &q[0], &v, 0.0, 0.0, -0.5f, 1.0f);
                    edge_vtx(m, &q[1], &v, TW, 0.0, 1.5f, 1.0f);
                    edge_vtx(m, &q[2], &v, 0.0, TH, -0.5f, 1.0f);
                    edge_vtx(m, &q[4], &v, TW, TH, 1.5f, 1.0f);
                }
                for (i = 0; i < 6; i += i == 2 ? 2 : 1) memcpy(q[i].a[m->acol], c75, 16);
                q[3] = q[1];
                q[5] = q[2];
                gpu3d_draw(g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, q, 6, m->nattr);
                pb_space(p, 4);
                pb_method1(p, NV50_SUBCH_3D, NV50_3D_DEPTH_TEST_FUNC, NV50_3D_DEPTH_TEST_FUNC_ALWAYS);   /* gpu3d_targets' */
                edge_restore(g);
                if (gpu3d_finish(g, 2000)) { printf("msaa: no fence after a depth scene\n"); return 1; }
                for (ey = 0; ey < eh; ey++)
                    for (ex = 0; ex < ew; ex++) {
                        float d = gpu3d_depth(g, ex, ey);
                        if (elem(g, ex, ey) != BLUE) drawn++;
                        if (d < zmin) zmin = d;
                        if (d > zmax) zmax = d;
                    }
                if (iz == nz) {
                    ok = drawn == ew * eh && zmin == 0.0f && zmax == 1.0f;
                    snprintf(line, sizeof line, "a quad of depth -0.5 to 1.5 (ALWAYS)");
                } else {
                    want = pass == 3 ? 0.75f * z : pass == 2 ? 0.75f : z;
                    if (pass >= 2) tol = 4.0f * 1.2e-7f;    /* the colour, interpolated at w != 1 */
                    want = want < 0.0f ? 0.0f : want > 1.0f ? 1.0f : want;
                    ok = drawn == ew * eh && fabsf(zmin - want) <= tol && fabsf(zmax - want) <= tol;
                    snprintf(line, sizeof line, "z %.9g w %g, %s", (double)z, (double)w, pn[pass]);
                }
                if (judge)
                    check(m, ok, "%ux edge: depth: clip ctrl %04x, %s: %u of %u elements drawn, stored %.9g to %.9g", N,
                          clip, line, drawn, ew * eh, (double)zmin, (double)zmax);
                else
                    printf("msaa: info %ux edge: depth: clip ctrl %04x, %s: %u of %u elements drawn, stored %.9g to "
                           "%.9g\n", N, clip, line, drawn, ew * eh, (double)zmin, (double)zmax);
            }
    return 0;
}

/* edge_depth's pixel programs: the colour, and as the depth the colour's
 * x (fpd) or the colour's x times the fragment's z (fpz) */
static int depth_programs(struct ms *m)
{
    u32 k;
    for (k = 0; k < 2; k++) {
        struct sh_ir_module fm;
        struct sh_diag d;
        struct ir_inst *in;
        s32 ip, ic, oc, od;
        int r;
        if (ir_module_init(&fm, SH_STAGE_PIXEL)) return 1;
        ip = k ? ir_input_slot(&fm, IR_SEM_POSITION, 0) : -1;
        ic = ir_input_slot(&fm, IR_SEM_COLOR, 0);
        oc = ir_output_slot(&fm, IR_SEM_COLOR, 0);
        od = ir_output_slot(&fm, IR_SEM_DEPTH, 0);
        fm.outputs[od].flags |= IR_IOF_SCALAR;
        in = ir_emit(&fm, IR_OP_MOV);
        in->dst = ir_dst_reg(IR_FILE_OUTPUT, oc, 0xf);
        in->src[0] = ir_src_reg(IR_FILE_INPUT, ic);
        in = ir_emit(&fm, k ? IR_OP_MUL : IR_OP_MOV);
        in->dst = ir_dst_reg(IR_FILE_OUTPUT, od, 0x1);
        in->src[0] = ir_src_reg(IR_FILE_INPUT, ic);
        if (k) {
            in->src[1] = ir_src_reg(IR_FILE_INPUT, ip);
            in->src[1].swz[0] = IR_SWZ_Z;
        }
        ir_compute_usage(&fm);
        r = ir_validate(&fm, &d) || sh_nv50_compile(&fm, k ? &m->fpz : &m->fpd, &d) ||
            sh_nv50_link(&m->vp, k ? &m->fpz : &m->fpd, k ? &m->lkz : &m->lkd, &d);
        ir_module_fini(&fm);
        if (r) { printf("msaa: depth program %u: %s\n", (unsigned)k, d.msg); return 1; }
    }
    return 0;
}

/* The HAL's viewport (hal32/d3d/draw.c emit_viewport: D3D's pixel centres
 * as half a pixel in VIEWPORT_TRANSLATE) and gl/'s (gl/hwstate.c: none)
 * under VIEW_VOLUME_CLIP_CTRL's settings: which samples of the viewport's
 * first row and column a primitive on or across its edges covers (judged
 * for the HAL's setting, G3D_CLIP_SCISSOR, and gl/'s, G3D_CLIP_FRUSTUM;
 * the others printed), points and lines across the edges, depth and w. */
static int edge_checks(struct ms *m, u32 N)
{
    if (gpu3d_targets_ms(m->g, 1, TW, TH, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, N, GPU3D_ZETA)) return 1;
    gpu3d_multisample(m->g, 1);
    if (edge_case(m, N, G3D_CLIP_FRUSTUM, 1, "D3D's half pixel", 0) || edge_case(m, N, 0x1000u, 1, "D3D's half pixel", 0) ||
        edge_case(m, N, EDGE_CLIP_MESA, 1, "D3D's half pixel", 0) ||
        edge_case(m, N, G3D_CLIP_SCISSOR, 1, "D3D's half pixel (the HAL's)", 0x1f))
        return 1;
    /* gl/: the frustum's edges on pixel edges; the 1e6 triangle only printed
     * (the clipper's precision, docs/hw/3d.md "Rasterisation and interpolation") */
    if (edge_case(m, N, G3D_CLIP_FRUSTUM, 0, "GL's viewport (gl/'s)", 0x1b)) return 1;
    if (edge_points(m, N)) return 1;
    if (edge_zw(m, N, G3D_CLIP_FRUSTUM, 0x1000u, 0) || edge_zw(m, N, G3D_CLIP_FRUSTUM, EDGE_CLIP_MESA, 0)) return 1;
    if (edge_zw(m, N, G3D_CLIP_FRUSTUM, G3D_CLIP_SCISSOR, 1)) return 1;
    /* XYZRHW draws (G3D_CLIP_SCISSOR_ZCLAMP): the edges as under
     * G3D_CLIP_SCISSOR, every depth drawn and clamped; G3D_CLIP_SCISSOR's
     * depths printed (z outside [0, 1] dropped) */
    if (edge_case(m, N, G3D_CLIP_SCISSOR_ZCLAMP, 1, "D3D's half pixel, XYZRHW (the HAL's)", 0x1f)) return 1;
    if (edge_depth(m, N, G3D_CLIP_SCISSOR, 0)) return 1;
    return edge_depth(m, N, G3D_CLIP_SCISSOR_ZCLAMP, 1);
}

int gpu_msaa(struct gpu3d *g, int argc, char **argv)
{
    static const char vs[] = "vs_1_1\n dcl_position v0\n dcl_color v1\n mov oPos, v0\n mov oD0, v1\n";
    static const char ps[] = "ps_1_1\n mov r0, v0\n";
    struct ms m;
    struct sh_diag d;
    u32 only = 0, levels[3] = { 2, 4, 8 }, k;
    int r = 0, a2c_only = 0, lut = 0, edge_only = 0, zprobe = 0, i;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "zprobe")) zprobe = 1;
        else if (!strcmp(argv[i], "a2c")) a2c_only = 1;
        else if (!strcmp(argv[i], "lut")) a2c_only = lut = 1;
        else if (!strcmp(argv[i], "edge")) edge_only = 1;
        else only = (u32)strtoul(argv[i], NULL, 0);
    }
    memset(&m, 0, sizeof m);
    m.g = g;
    if (compile(vs, &m.vp) || compile(ps, &m.fp)) return 1;
    if (sh_nv50_link(&m.vp, &m.fp, &m.lk, &d)) { printf("msaa: link: %s\n", d.msg); return 1; }
    m.apos = attr_of(&m.vp, IR_SEM_POSITION);
    m.acol = attr_of(&m.vp, IR_SEM_COLOR);
    if (m.apos < 0 || m.acol < 0) { printf("msaa: no position/colour input\n"); return 1; }
    m.nattr = (u32)(m.apos > m.acol ? m.apos : m.acol) + 1;
    if (depth_programs(&m)) return 1;
    if (zprobe) {
        /* every candidate setting's depths and edges, info lines only */
        static const u32 cl[] = { G3D_CLIP_SCISSOR, 0x0098, 0x1098, 0x1018, 0x0018, G3D_CLIP_SCISSOR_ZCLAMP, 0x2018, 0x2080,
                                  0x2000, 0x1080, 0x1000 };
        u32 c, n = only ? only : 1;
        if (gpu3d_targets_ms(g, 1, TW, TH, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, n, GPU3D_ZETA)) return 1;
        gpu3d_multisample(g, 1);
        for (c = 0; c < NV_ARRAY_SIZE(cl) && !r; c++)
            r = edge_depth(&m, n, cl[c], 0) || edge_case(&m, n, cl[c], 1, "D3D's half pixel", 0);
    } else if (edge_only && only == 1) {
        r = edge_checks(&m, 1);         /* 1x: the same scenes, one sample at the centre */
    }    /* 1x: the same scenes, one sample at the centre */
    for (k = zprobe ? 3 : 0; k < 3 && !r; k++) {
        u32 N = levels[k];
        if (only && only != N) continue;
        if (edge_only) {
            r = edge_checks(&m, N);
            continue;
        }
        if (!a2c_only) {
            r = render_checks(&m, N);
            if (!r) r = edge_checks(&m, N);
            if (!r) r = resolve_checks(&m, N, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4);
            if (!r && N == 4) r = resolve_checks(&m, N, NV_G80_SURFACE_FORMAT_B5G6R5_UNORM, 2);
            if (!r) r = upload_checks(&m, N);
        }
        if (!r) r = a2c_checks(&m, N, lut);
    }
    gpu3d_multisample(g, 0);
    printf("msaa: %s (%d check(s) failed%s)\n", r || m.fails ? "FAILED" : "ok", m.fails, r ? ", and a run aborted" : "");
    sh_program_free(&m.vp);
    sh_program_free(&m.fp);
    sh_program_free(&m.fpd);
    sh_program_free(&m.fpz);
    return r || m.fails ? 1 : 0;
}
