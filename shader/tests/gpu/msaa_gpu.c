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
 *      of nv50_ms_upload_blit.
 *
 * Every line is a finding for docs/hw/STATUS.md; "FAIL" marks a check the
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

int gpu_msaa(struct gpu3d *g, int argc, char **argv)
{
    static const char vs[] = "vs_1_1\n dcl_position v0\n dcl_color v1\n mov oPos, v0\n mov oD0, v1\n";
    static const char ps[] = "ps_1_1\n mov r0, v0\n";
    struct ms m;
    struct sh_diag d;
    u32 only = argc > 1 ? (u32)strtoul(argv[1], NULL, 0) : 0, levels[3] = { 2, 4, 8 }, k;
    int r = 0;
    memset(&m, 0, sizeof m);
    m.g = g;
    if (compile(vs, &m.vp) || compile(ps, &m.fp)) return 1;
    if (sh_nv50_link(&m.vp, &m.fp, &m.lk, &d)) { printf("msaa: link: %s\n", d.msg); return 1; }
    m.apos = attr_of(&m.vp, IR_SEM_POSITION);
    m.acol = attr_of(&m.vp, IR_SEM_COLOR);
    if (m.apos < 0 || m.acol < 0) { printf("msaa: no position/colour input\n"); return 1; }
    m.nattr = (u32)(m.apos > m.acol ? m.apos : m.acol) + 1;
    for (k = 0; k < 3 && !r; k++) {
        u32 N = levels[k];
        if (only && only != N) continue;
        r = render_checks(&m, N);
        if (!r) r = resolve_checks(&m, N, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4);
        if (!r && N == 4) r = resolve_checks(&m, N, NV_G80_SURFACE_FORMAT_B5G6R5_UNORM, 2);
        if (!r) r = upload_checks(&m, N);
    }
    gpu3d_multisample(g, 0);
    printf("msaa: %s (%d check(s) failed%s)\n", r || m.fails ? "FAILED" : "ok", m.fails, r ? ", and a run aborted" : "");
    sh_program_free(&m.vp);
    sh_program_free(&m.fp);
    return r || m.fails ? 1 : 0;
}
