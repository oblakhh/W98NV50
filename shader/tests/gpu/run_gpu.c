/* SPDX-License-Identifier: MIT */
/*
 * run_gpu.c - the shader tests on the GTS 250 (README.md, phase 4).
 *
 *   build/shader-gpu smoke             S0: a triangle from a compiled vs/ps pair
 *   build/shader-gpu fixtures [name]   S1..: the shader fixtures on the card
 *   build/shader-gpu ff                S4: the fixed-function suite on the card
 *   build/shader-gpu filter            S4: the texture unit's linear filter weights
 *   build/shader-gpu msaa [2|4|8] [a2c] [lut] [edge] [zprobe]
 *                                      T10 F1: multisampled targets, the sample pattern,
 *                                      the 2D engine's resolve and upload (msaa_gpu.c);
 *                                      alpha to coverage where no API reaches it (a2c:
 *                                      that part alone; lut: COVERAGE_LUT too); the
 *                                      viewport's edges (edge: that part alone)
 *   build/shader-gpu bw                fsaa-compression-plan C0: the bus baseline, 2D and 3D
 *   build/shader-gpu bw z              C4: only the depth quads (uncompressed and compressed Z)
 *                                      bytes a second at the clocks the card runs (bw_gpu.c)
 *   build/shader-gpu comp [4|8] [render|write2d|exhaust|stale]
 *                                      C2: compressed multisampled targets against uncompressed
 *                                      ones, read back through the GPU (comp_gpu.c)
 *   build/shader-gpu comp zeta [4|8] [single|double] [z32|z32s8]
 *                                      C4: compressed Z (experiment, one mode a process)
 *
 * Needs the card bound to vfio-pci and the Win98 VM off (make hw-test).
 */
#include "gpu3d.h"
#include "fixtures_gpu.h"
#include "ff_gpu.h"
#include "assume_gpu.h"
#include "msaa_gpu.h"
#include "bw_gpu.h"
#include "zconv_gpu.h"
#include "z24_gpu.h"
#include "comp_gpu.h"
#include "g3d.h"
#include "pb_nv50.h"
#include "nv50_gpu.h"
#include "gpu_stage.h"
#include "d3dasm.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "ir/ir.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static struct nv50_core core;

static int compile(const char *text, struct sh_program *p)
{
    u32 toks[1024], n;
    char err[200];
    struct sh_diag d;
    if (d3dasm(text, toks, 1024, &n, err, sizeof err)) {
        printf("assembler: %s\n", err);
        return 1;
    }
    if (sh_compile_tokens(toks, n, SH_LEVEL_SM3, p, &d)) {
        printf("compiler: %s\n", d.msg);
        return 1;
    }
    return 0;
}

/* attribute (hardware) index of the vertex program input with semantic sem */
static int attr_of(const struct sh_program *vp, u32 sem)
{
    u32 i;
    for (i = 0; i < vp->nv50.ninput; i++)
        if (vp->nv50.in[i].sem == sem && vp->nv50.in[i].sem_index == 0) return vp->nv50.in[i].hw;
    return -1;
}

/* S0: clear to blue, a constant red triangle (8,8) (56,8) (8,56) in window
 * pixels; every pixel whose centre is clearly inside must be red, clearly
 * outside blue (centres within a pixel of an edge are not judged). */
static int smoke_one(struct gpu3d *g, const struct sh_program *vp, const struct sh_program *fp,
                     const struct sh_nv50_linkage *lk, u32 format, u32 bpp, const char *fname)
{
    static const float blue[4] = { 0, 0, 1, 1 }, red[4] = { 1, 0, 0, 1 };
    static const float pos[3][2] = { { 8, 8 }, { 56, 8 }, { 8, 56 } };
    struct gpu3d_vertex v[3];
    int apos = attr_of(vp, IR_SEM_POSITION), acol = attr_of(vp, IR_SEM_COLOR);
    u32 i, x, y, bad = 0, inside = 0, outside = 0, nattr;
    char map[17][17];

    if (apos < 0 || acol < 0) {
        printf("smoke: no position/colour input in the vertex program\n");
        return 1;
    }
    nattr = (u32)(apos > acol ? apos : acol) + 1;
    memset(v, 0, sizeof v);
    for (i = 0; i < 3; i++) {
        v[i].a[apos][0] = pos[i][0];
        v[i].a[apos][1] = pos[i][1];
        v[i].a[apos][2] = 0;
        v[i].a[apos][3] = 1;
        memcpy(v[i].a[acol], red, sizeof red);
    }
    if (gpu3d_targets(g, 1, 64, 64, format, bpp, 0)) return 1;
    gpu3d_clear(g, blue);
    if (gpu3d_programs(g, vp, fp, lk)) return 1;
    gpu3d_draw(g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, v, 3, nattr);
    if (gpu3d_finish(g, 2000)) {
        printf("smoke %s: no fence after the draw\n", fname);
        return 1;
    }
    memset(map, ' ', sizeof map);
    for (y = 0; y < 64; y++)
        for (x = 0; x < 64; x++) {
            float cx = x + 0.5f, cy = y + 0.5f, s = cx + cy;
            int in = cx > 8.0f && cy > 8.0f && s < 64.0f;
            int edge = (cx > 7.0f && cx < 9.0f) || (cy > 7.0f && cy < 9.0f) || (s > 62.5f && s < 65.5f);
            const float *want = in ? red : blue;
            int ok, isred, isblue;
            if (bpp == 4) {
                u32 px = *(const u32 *)gpu3d_pixel(g, 0, x, y);
                u32 w = in ? 0xffff0000u : 0xff0000ffu;
                ok = px == w;
                isred = px == 0xffff0000u;
                isblue = px == 0xff0000ffu;
                if (!edge && !ok && bad < 5)
                    printf("smoke %s: (%u,%u) = %08x, want %08x\n", fname, x, y, (unsigned)px, (unsigned)w);
            } else {
                const float *px = (const float *)gpu3d_pixel(g, 0, x, y);
                ok = !memcmp(px, want, 16);
                isred = !memcmp(px, red, 16);
                isblue = !memcmp(px, blue, 16);
                if (!edge && !ok && bad < 5)
                    printf("smoke %s: (%u,%u) = %g %g %g %g, want %g %g %g %g\n", fname, x, y, px[0], px[1], px[2],
                           px[3], want[0], want[1], want[2], want[3]);
            }
            if (!(x & 3) && !(y & 3)) map[y / 4][x / 4] = isred ? '#' : isblue ? '.' : '?';
            if (edge) continue;
            if (!ok) bad++;
            if (in) inside++;
            else outside++;
        }
    for (y = 0; y < 16; y++) {
        map[y][16] = 0;
        printf("  %s\n", map[y]);
    }
    printf("smoke %s: %u pixels inside, %u outside judged, %u wrong\n", fname, inside, outside, bad);
    return bad ? 1 : 0;
}

/* Linear filter weights: a 2x1 RGBA32F texture (texels 0 and 1 in every
 * channel), sampled at u = 0.25 + k / 2048, i.e. the
 * exact fraction f = k / 1024 between the two texel centres (ps_1_1 tex);
 * the result is
 * the card's weight for texel 1. */
static int filter_probe(void)
{
    static const char ps[] = "ps_1_1\n tex t0\n mov r0, t0\n";
    static const float texels[2][4] = { { 0, 0, 0, 0 }, { 1, 1, 1, 1 } };
    u32 toks[256], n, k, distinct = 0, worst_k = 0;
    char err[200];
    struct sh_parse_opts o;
    struct sh_ir_module m;
    struct sh_diag d;
    struct sh_interp_io io;
    struct sh_texture t;
    struct gpu_stage_result r;
    struct gpu3d g;
    float prev = -1, worst = 0, zero[1][4] = { { 0, 0, 0, 0 } };
    s32 in_slot = -1, out_slot = -1;
    if (d3dasm(ps, toks, 256, &n, err, sizeof err)) { printf("filter: %s\n", err); return 1; }
    sh_parse_opts_init(&o);
    o.level = SH_LEVEL_SM3;
    if (sh_parse_tokens(toks, n, &o, &m, &d)) { printf("filter: %s\n", d.msg); return 1; }
    in_slot = ir_find_input(&m, IR_SEM_TEXCOORD, 0);
    out_slot = ir_find_output(&m, IR_SEM_COLOR, 0);
    memset(&t, 0, sizeof t);
    t.target = IR_TEX_2D;
    t.width = 2;
    t.height = 1;
    t.depth = 1;
    t.texels = &texels[0][0];
    t.filter = SH_FILTER_LINEAR;
    t.address[0] = t.address[1] = t.address[2] = SH_ADDR_CLAMP;
    if (gpu3d_open(&g, &core)) return 1;
    gpu_stage_init(&g);
    for (k = 0; k <= 1024; k++) {
        float f = (float)k / 1024.0f, wgt, e;
        sh_interp_io_init(&io);
        io.fconst = (const float (*)[4])zero;
        io.nfconst = 1;
        io.tex[0] = &t;
        io.inputs[in_slot][0] = 0.25f + (float)k / 2048.0f;
        io.inputs[in_slot][1] = 0.5f;
        if (sh_interp_run(&m, &io, &d)) { printf("filter: interpreter: %s\n", d.msg); break; }
        gpu_run_stage(&m, &io, 1.0f, &r);
        wgt = r.out[out_slot][0];
        if (wgt != prev) distinct++;
        prev = wgt;
        e = wgt - f;
        if (e < 0) e = -e;
        if (e > worst) { worst = e; worst_k = k; }
        if (k % 64 == 0 || (k >= 1 && k <= 12) || (k >= 1012))
            printf("filter: f = %4u/1024 = %.6f -> card %.9g (x256 = %.4f), interpreter %.9g\n", k, f, wgt,
                   wgt * 256.0f, io.outputs[out_slot][0]);
    }
    printf("filter: %u distinct weights over 1025 fractions; worst |card - f| = %.9g at f = %u/1024\n", distinct,
           worst, worst_k);
    {
        /* texel precision inside the filter: arbitrary values at exact weights */
        static const float tv[2][4] = { { 0.123456789f, 0.333333343f, 0.777777791f, 0.987654321f },
                                        { 0.555555582f, 0.000123456f, 1.5f, -0.75f } };
        static const u32 ks[5] = { 0, 256, 512, 768, 1024 };
        u32 j, c;
        t.texels = &tv[0][0];
        for (j = 0; j < 5; j++) {
            float f = (float)ks[j] / 1024.0f;
            sh_interp_io_init(&io);
            io.fconst = (const float (*)[4])zero;
            io.nfconst = 1;
            io.tex[0] = &t;
            io.inputs[in_slot][0] = 0.25f + (float)ks[j] / 2048.0f;
            io.inputs[in_slot][1] = 0.5f;
            sh_interp_run(&m, &io, &d);
            gpu_run_stage(&m, &io, 1.0f, &r);
            for (c = 0; c < 4; c++) {
                float exact = tv[0][c] * (1.0f - f) + tv[1][c] * f, got = r.out[out_slot][c];
                u32 ge, gg;
                memcpy(&ge, &exact, 4);
                memcpy(&gg, &got, 4);
                printf("filter2: f %.2f ch %u: card %.9g (%08x), exact %.9g (%08x), diff %d ulp\n", f, c, got, gg, exact,
                       ge, (int)(gg - ge));
            }
        }
    }
    {
        /* the weight for non-dyadic coordinates: texels 0 1 0 1, u = j / 997
         * (wrap), so R is the weight of the right texel or 1 - it; which
         * rounding of which quantity reproduces the card? */
        static const float tw[4][4] = { { 0, 0, 0, 0 }, { 1, 1, 1, 1 }, { 0, 0, 0, 0 }, { 1, 1, 1, 1 } };
        static const char *const mname[6] = {
            "exact float weight", "weight = frac(u*w-0.5) rounded half up to 1/256",
            "weight = frac(u*w-0.5) truncated to 1/256", "u*w rounded half up to 1/256, then -0.5",
            "u*w truncated to 1/256, then -0.5", "u rounded to 1/2^16 first, then as model 1" };
        u32 j, mm, miss[6] = { 0, 0, 0, 0, 0, 0 }, shown = 0;
        t.width = 4;
        t.texels = &tw[0][0];
        t.address[0] = t.address[1] = SH_ADDR_WRAP;
        for (j = 0; j < 997; j++) {
            float u = (float)j / 997.0f, x = u * 4.0f - 0.5f, fl = floorf(x), got, wcard;
            int ix = (int)fl;
            double xd;
            sh_interp_io_init(&io);
            io.fconst = (const float (*)[4])zero;
            io.nfconst = 1;
            io.tex[0] = &t;
            io.inputs[in_slot][0] = u;
            io.inputs[in_slot][1] = 0.5f;
            sh_interp_run(&m, &io, &d);
            gpu_run_stage(&m, &io, 1.0f, &r);
            got = r.out[out_slot][0];
            wcard = ((ix % 2) + 2) % 2 == 0 ? got : 1.0f - got;       /* weight of texel ix + 1 */
            for (mm = 0; mm < 6; mm++) {
                float wm;
                switch (mm) {
                case 0: wm = x - fl; break;
                case 1: wm = floorf((x - fl) * 256.0f + 0.5f) / 256.0f; break;
                case 2: wm = floorf((x - fl) * 256.0f) / 256.0f; break;
                case 3: xd = floor((double)u * 4.0 * 256.0 + 0.5) / 256.0 - 0.5; wm = (float)(xd - floor(xd)); break;
                case 4: xd = floor((double)u * 4.0 * 256.0) / 256.0 - 0.5; wm = (float)(xd - floor(xd)); break;
                default: {
                    float uq = floorf(u * 65536.0f + 0.5f) / 65536.0f, xq = uq * 4.0f - 0.5f;
                    wm = floorf((xq - floorf(xq)) * 256.0f + 0.5f) / 256.0f;
                } break;
                }
                if (wm != wcard && !(wm == 1.0f && wcard == 0.0f)) miss[mm]++;
            }
            if (shown < 12 && (j % 83 == 0)) {
                shown++;
                printf("filter3: u = %u/997 = %.9g, u*4-0.5 = %.9g, card weight %.9g (x256 = %.3f), exact %.9g\n", j, u, x,
                       wcard, wcard * 256.0f, x - fl);
            }
        }
        for (mm = 0; mm < 6; mm++) printf("filter3: model %u (%s): %u of 997 differ\n", mm, mname[mm], miss[mm]);
    }
    {
        /* 2D: texel (x, y) = (x/4, y/4, 0, 1) on 4x4, wrap; R and G give the
         * weights the card used on each axis away from the seam */
        static float t2[16][4];
        static const float uv[6][2] = { { 0.4f, -0.3f }, { 0.4f, 0.7f }, { 0.1f, 0.2f }, { 0.6f, 0.45f },
                                        { 0.33f, 0.66f }, { 0.4f, 0.3f } };
        u32 j, x, y;
        for (y = 0; y < 4; y++)
            for (x = 0; x < 4; x++) {
                t2[y * 4 + x][0] = (float)x / 4.0f;
                t2[y * 4 + x][1] = (float)y / 4.0f;
                t2[y * 4 + x][2] = 0;
                t2[y * 4 + x][3] = 1;
            }
        t.width = 4;
        t.height = 4;
        t.texels = &t2[0][0];
        t.address[0] = t.address[1] = SH_ADDR_WRAP;
        for (j = 0; j < 6; j++) {
            float fu = uv[j][0] * 4.0f - 0.5f, fv = uv[j][1] * 4.0f - 0.5f;
            float a = fu - floorf(fu), b = fv - floorf(fv), got[4];
            sh_interp_io_init(&io);
            io.fconst = (const float (*)[4])zero;
            io.nfconst = 1;
            io.tex[0] = &t;
            io.inputs[in_slot][0] = uv[j][0];
            io.inputs[in_slot][1] = uv[j][1];
            sh_interp_run(&m, &io, &d);
            gpu_run_stage(&m, &io, 1.0f, &r);
            memcpy(got, r.out[out_slot], 16);
            printf("filter4: (u,v) = (%g, %g): card R %.9g G %.9g (x1024: %.3f %.3f), interp R %.9g G %.9g; "
                   "exact a %.6f b %.6f, model a*256 %.0f b*256 %.0f\n", uv[j][0], uv[j][1], got[0], got[1],
                   got[0] * 1024.0f, got[1] * 1024.0f, io.outputs[out_slot][0], io.outputs[out_slot][1], a, b,
                   floorf(a * 256.0f + 0.5f), floorf(b * 256.0f + 0.5f));
        }
    }
    {
        /* random texels (as test_ff's make_tex) at the failing coordinate */
        static float t5[16][4];
        static const float uv[4][2] = { { 0.4f, -0.3f }, { 0.25f, 0.75f }, { 0.1f, 0.2f }, { 0.6f, 0.45f } };
        u32 j, c, seed = 12345;
        for (j = 0; j < 64; j++) {
            seed = seed * 1103515245u + 12345u;
            (&t5[0][0])[j] = (float)((seed >> 8) % 1000001u) / 1000000.0f;
        }
        t.texels = &t5[0][0];
        for (j = 0; j < 4; j++) {
            struct sh_texture tq = t;
            float crd[3], model[4], got[4];
            crd[0] = uv[j][0];
            crd[1] = uv[j][1];
            crd[2] = 0;
            tq.weight_bits = 8;
            sh_tex_sample(&tq, crd, model);
            sh_interp_io_init(&io);
            io.fconst = (const float (*)[4])zero;
            io.nfconst = 1;
            io.tex[0] = &t;
            io.inputs[in_slot][0] = uv[j][0];
            io.inputs[in_slot][1] = uv[j][1];
            sh_interp_run(&m, &io, &d);
            gpu_run_stage(&m, &io, 1.0f, &r);
            memcpy(got, r.out[out_slot], 16);
            for (c = 0; c < 4; c++)
                printf("filter5: (%g, %g) ch %u: card %.9g, 8-bit model %.9g, exact %.9g, card - model %.3g\n", uv[j][0],
                       uv[j][1], c, got[c], model[c], io.outputs[out_slot][c], got[c] - model[c]);
        }
    }
    {
        /* the four bilinear weights directly: 2x2, texel (0,0) = (1,0,0,0),
         * (1,0) = (0,1,0,0), (0,1) = (0,0,1,0), (1,1) = (0,0,0,1); u, v in
         * (0.25, 0.75) so the four are texels (0..1, 0..1) */
        static const float t6[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
        u32 j, shown = 0, nsep = 0, nprod = 0, n = 0, nrule2 = 0;
        t.width = 2;
        t.height = 2;
        t.texels = &t6[0][0];
        t.address[0] = t.address[1] = SH_ADDR_CLAMP;
        for (j = 1; j < 400; j++) {
            float u = 0.25f + 0.5f * (float)((j * 37) % 401) / 401.0f, v = 0.25f + 0.5f * (float)((j * 91) % 409) / 409.0f;
            float a = u * 2.0f - 0.5f, b = v * 2.0f - 0.5f, A = floorf(a * 256.0f + 0.5f), B = floorf(b * 256.0f + 0.5f);
            float got[4], sep[4], prod[4], q[4];
            u32 c, okp = 1, oks = 1;
            sh_interp_io_init(&io);
            io.fconst = (const float (*)[4])zero;
            io.nfconst = 1;
            io.tex[0] = &t;
            io.inputs[in_slot][0] = u;
            io.inputs[in_slot][1] = v;
            sh_interp_run(&m, &io, &d);
            gpu_run_stage(&m, &io, 1.0f, &r);
            memcpy(got, r.out[out_slot], 16);
            sep[0] = (256 - A) * (256 - B) / 65536.0f;
            sep[1] = A * (256 - B) / 65536.0f;
            sep[2] = (256 - A) * B / 65536.0f;
            sep[3] = A * B / 65536.0f;
            for (c = 0; c < 4; c++) {
                q[c] = got[c] * 65536.0f;
                prod[c] = floorf(sep[c] * 256.0f + 0.5f) / 256.0f;
                if (fabsf(got[c] - sep[c]) > 1e-7f) oks = 0;
                if (fabsf(got[c] - prod[c]) > 1e-7f) okp = 0;
            }
            n++;
            nsep += oks;
            nprod += okp;
            {
                /* rule 2: w11 = A*B/256 rounded half up, the others from it */
                float w11 = floorf(A * B / 256.0f + 0.5f), r2[4];
                u32 okr = 1;
                r2[3] = w11;
                r2[1] = A - w11;
                r2[2] = B - w11;
                r2[0] = 256.0f - A - B + w11;
                for (c = 0; c < 4; c++)
                    if (fabsf(got[c] * 256.0f - r2[c]) > 1e-4f) okr = 0;
                nrule2 += okr;
                if (!okp)
                    printf("filter6: miss a %.5f b %.5f (A %3.0f B %3.0f): card x256 = %.2f %.2f %.2f %.2f; each rounded %.0f %.0f %.0f %.0f; "
                           "rule 2 %.0f %.0f %.0f %.0f\n", a, b, A, B, got[0] * 256, got[1] * 256, got[2] * 256, got[3] * 256,
                           prod[0] * 256, prod[1] * 256, prod[2] * 256, prod[3] * 256, r2[0], r2[1], r2[2], r2[3]);
            }
            if (shown < 10) {
                shown++;
                printf("filter6: a %.5f b %.5f (A %3.0f B %3.0f): card w x65536 = %.2f %.2f %.2f %.2f; separable %.0f %.0f %.0f %.0f\n",
                       a, b, A, B, q[0], q[1], q[2], q[3], sep[0] * 65536, sep[1] * 65536, sep[2] * 65536, sep[3] * 65536);
            }
        }
        printf("filter6: %u samples: %u match separable 8-bit weights, %u match products rounded to 1/256, %u rule 2 "
               "(w11 = A*B/256 rounded half up, w10 = A - w11, w01 = B - w11, w00 = 256 - A - B + w11)\n", n, nsep, nprod, nrule2);
    }
    gpu3d_close(&g);
    ir_module_fini(&m);
    return 0;
}

/* Two filtered textures in one program, the same draw repeated: does the
 * card give the same value every time? (the fixed-function suite's
 * run-to-run variation) */
static int tex2_probe(const char *text, int linear)
{
    static float ta[16][4], tb[16][4];
    u32 toks[256], n, k, j, seed = 777;
    char err[200];
    struct sh_parse_opts o;
    struct sh_ir_module m;
    struct sh_diag d;
    struct sh_interp_io io;
    struct sh_texture t0, t1;
    struct gpu_stage_result r;
    struct gpu3d g;
    float zero[1][4] = { { 0, 0, 0, 0 } };
    s32 s0, s1, oc;
    for (k = 0; k < 64; k++) {
        seed = seed * 1103515245u + 12345u;
        (&ta[0][0])[k] = (float)((seed >> 8) % 1000001u) / 1000000.0f;
        seed = seed * 1103515245u + 12345u;
        (&tb[0][0])[k] = (float)((seed >> 8) % 1000001u) / 1000000.0f;
    }
    if (d3dasm(text, toks, 256, &n, err, sizeof err)) { printf("tex2: %s\n", err); return 1; }
    sh_parse_opts_init(&o);
    if (sh_parse_tokens(toks, n, &o, &m, &d)) { printf("tex2: %s\n", d.msg); return 1; }
    s0 = ir_find_input(&m, IR_SEM_TEXCOORD, 0);
    s1 = ir_find_input(&m, IR_SEM_TEXCOORD, 1);
    oc = ir_find_output(&m, IR_SEM_COLOR, 0);
    memset(&t0, 0, sizeof t0);
    t0.target = IR_TEX_2D;
    t0.width = t0.height = 4;
    t0.depth = 1;
    t0.filter = linear ? SH_FILTER_LINEAR : SH_FILTER_POINT;
    t1 = t0;
    t0.texels = &ta[0][0];
    t1.texels = &tb[0][0];
    if (gpu3d_open(&g, &core)) return 1;
    gpu_stage_init(&g);
    for (j = 0; j < 12; j++) {
        sh_interp_io_init(&io);
        io.fconst = (const float (*)[4])zero;
        io.nfconst = 1;
        io.tex[0] = &t0;
        io.tex[1] = &t1;
        if (s0 >= 0) { io.inputs[s0][0] = 0.25f; io.inputs[s0][1] = 0.75f; }
        if (s1 >= 0) { io.inputs[s1][0] = 0.4f; io.inputs[s1][1] = -0.3f; }
        sh_interp_run(&m, &io, &d);
        gpu_run_stage(&m, &io, 1.0f / 16384.0f, &r);
        printf("tex2 %s, output %s: run %2u: card %.9g %.9g %.9g %.9g (verdict %d)\n", linear ? "linear" : "point",
               strstr(text, "mov r0, t1") ? "t1" : "t0", j, r.out[oc][0], r.out[oc][1], r.out[oc][2], r.out[oc][3],
               r.verdict);
    }
    gpu3d_close(&g);
    ir_module_fini(&m);
    return 0;
}

/* Cube maps: 4x4 faces whose texels say where they are, R = (face + 1) / 8,
 * G = (x + 0.5) / 4, B = (y + 0.5) / 4, A = 1; point sampled at every texel
 * centre of every face with a direction the interpreter maps to that
 * texel (sampler.c sample_cube, the OpenGL face table), and with the zero
 * direction. */
static int cube_probe(void)
{
    static const char ps[] = "ps_1_1\n tex t0\n mov r0, t0\n";
    static float tc[6 * 16][4];
    u32 toks[256], n, f, x, y, bad = 0;
    char err[200];
    struct sh_parse_opts o;
    struct sh_ir_module m;
    struct sh_diag d;
    struct sh_interp_io io;
    struct sh_texture t;
    struct gpu_stage_result r;
    struct gpu3d g;
    float zero[1][4] = { { 0, 0, 0, 0 } };
    s32 in_slot, out_slot;
    for (f = 0; f < 6; f++)
        for (y = 0; y < 4; y++)
            for (x = 0; x < 4; x++) {
                float *p = tc[(f * 4 + y) * 4 + x];
                p[0] = (float)(f + 1) / 8.0f;
                p[1] = ((float)x + 0.5f) / 4.0f;
                p[2] = ((float)y + 0.5f) / 4.0f;
                p[3] = 1.0f;
            }
    if (d3dasm(ps, toks, 256, &n, err, sizeof err)) { printf("cube: %s\n", err); return 1; }
    sh_parse_opts_init(&o);
    o.ps1_tex_target[0] = IR_TEX_CUBE;
    if (sh_parse_tokens(toks, n, &o, &m, &d)) { printf("cube: %s\n", d.msg); return 1; }
    in_slot = ir_find_input(&m, IR_SEM_TEXCOORD, 0);
    out_slot = ir_find_output(&m, IR_SEM_COLOR, 0);
    memset(&t, 0, sizeof t);
    t.target = IR_TEX_CUBE;
    t.width = t.height = 4;
    t.depth = 1;
    t.texels = &tc[0][0];
    t.filter = SH_FILTER_POINT;
    t.address[0] = t.address[1] = t.address[2] = SH_ADDR_CLAMP;
    if (gpu3d_open(&g, &core)) return 1;
    gpu_stage_init(&g);
    for (f = 0; f <= 6; f++)
        for (y = 0; y < 4; y++)
            for (x = 0; x < 4; x++) {
                /* the face's (sc, tc) for the texel centre, then the direction */
                float sc = ((float)x + 0.5f) / 2.0f - 1.0f, tcv = ((float)y + 0.5f) / 2.0f - 1.0f, dir[3] = { 0, 0, 0 };
                float *got;
                int cf, cx, cy, wf, wx, wy;
                if (f == 6 && (x || y)) continue;           /* the zero direction once */
                switch (f) {
                case 0: dir[0] = 1; dir[2] = -sc; dir[1] = -tcv; break;
                case 1: dir[0] = -1; dir[2] = sc; dir[1] = -tcv; break;
                case 2: dir[1] = 1; dir[0] = sc; dir[2] = tcv; break;
                case 3: dir[1] = -1; dir[0] = sc; dir[2] = -tcv; break;
                case 4: dir[2] = 1; dir[0] = sc; dir[1] = -tcv; break;
                case 5: dir[2] = -1; dir[0] = -sc; dir[1] = -tcv; break;
                default: break;
                }
                sh_interp_io_init(&io);
                io.fconst = (const float (*)[4])zero;
                io.nfconst = 1;
                io.tex[0] = &t;
                io.inputs[in_slot][0] = dir[0];
                io.inputs[in_slot][1] = dir[1];
                io.inputs[in_slot][2] = dir[2];
                sh_interp_run(&m, &io, &d);
                gpu_run_stage(&m, &io, 1.0f / 16384.0f, &r);
                got = r.out[out_slot];
                cf = (int)(got[0] * 8.0f + 0.5f) - 1;
                cx = (int)(got[1] * 4.0f);
                cy = (int)(got[2] * 4.0f);
                wf = (int)(io.outputs[out_slot][0] * 8.0f + 0.5f) - 1;
                wx = (int)(io.outputs[out_slot][1] * 4.0f);
                wy = (int)(io.outputs[out_slot][2] * 4.0f);
                if (f == 6)
                    printf("cube: zero direction: card face %d texel (%d,%d) = %g %g %g %g, interpreter %g %g %g %g\n", cf, cx,
                           cy, got[0], got[1], got[2], got[3], io.outputs[out_slot][0], io.outputs[out_slot][1],
                           io.outputs[out_slot][2], io.outputs[out_slot][3]);
                else if (cf != wf || cx != wx || cy != wy) {
                    if (bad++ < 24)
                        printf("cube: dir (%g %g %g): card face %d texel (%d,%d), interpreter face %d texel (%d,%d)\n",
                               dir[0], dir[1], dir[2], cf, cx, cy, wf, wx, wy);
                }
            }
    printf("cube: 96 texel centres on 6 faces: %u differ from the interpreter's face table\n", bad);
    {
        /* ties between axes of equal magnitude */
        static const float dirs[14][3] = { { 1, 1, 1 }, { -1, -1, -1 }, { 1, 1, 0 }, { -1, 1, 0 }, { 1, -1, 0 },
                                           { 0, 1, 1 }, { 0, -1, 1 }, { 0, 1, -1 }, { 1, 0, 1 }, { -1, 0, 1 },
                                           { 1, 0, -1 }, { 0.5f, 0.5f, 0.5f }, { 1, 1, -1 }, { -1, 1, 1 } };
        u32 j;
        for (j = 0; j < 14; j++) {
            float *got;
            sh_interp_io_init(&io);
            io.fconst = (const float (*)[4])zero;
            io.nfconst = 1;
            io.tex[0] = &t;
            io.inputs[in_slot][0] = dirs[j][0];
            io.inputs[in_slot][1] = dirs[j][1];
            io.inputs[in_slot][2] = dirs[j][2];
            sh_interp_run(&m, &io, &d);
            gpu_run_stage(&m, &io, 1.0f / 16384.0f, &r);
            got = r.out[out_slot];
            printf("cube: tie (%g %g %g): card face %d texel (%d,%d), interpreter face %d texel (%d,%d)\n", dirs[j][0],
                   dirs[j][1], dirs[j][2], (int)(got[0] * 8.0f + 0.5f) - 1, (int)(got[1] * 4.0f), (int)(got[2] * 4.0f),
                   (int)(io.outputs[out_slot][0] * 8.0f + 0.5f) - 1, (int)(io.outputs[out_slot][1] * 4.0f),
                   (int)(io.outputs[out_slot][2] * 4.0f));
        }
    }
    gpu3d_close(&g);
    ir_module_fini(&m);
    return 0;
}

/* Trilinear weights: 2x2x2 volume, one slice one-hot (R..A = the four
 * texels of the slice), the other zero; two draws per (u, v, w) give the
 * eight corner weights, compared exactly with the sampler's model
 * (sampler.c sample_3d, weight_bits 8). TRI_DUMP=1 prints them. Then a
 * random 4x4x4 volume with wrap at random coordinates. */
static int tri_probe(void)
{
    static const char ps[] = "ps_1_1\n tex t0\n mov r0, t0\n";
    static float tv[2][8][4];
    u32 toks[256], n, j, sl, k, total = 0, exact = 0, shown = 0;
    char err[200];
    struct sh_parse_opts o;
    struct sh_ir_module m;
    struct sh_diag d;
    struct sh_interp_io io;
    struct sh_texture t[2];
    struct gpu_stage_result r;
    struct gpu3d g;
    float zero[1][4] = { { 0, 0, 0, 0 } };
    s32 in_slot, out_slot;
    memset(tv, 0, sizeof tv);
    for (sl = 0; sl < 2; sl++)
        for (k = 0; k < 4; k++) tv[sl][sl * 4 + k][k] = 1.0f;
    if (d3dasm(ps, toks, 256, &n, err, sizeof err)) { printf("tri: %s\n", err); return 1; }
    sh_parse_opts_init(&o);
    o.ps1_tex_target[0] = IR_TEX_3D;
    if (sh_parse_tokens(toks, n, &o, &m, &d)) { printf("tri: %s\n", d.msg); return 1; }
    in_slot = ir_find_input(&m, IR_SEM_TEXCOORD, 0);
    out_slot = ir_find_output(&m, IR_SEM_COLOR, 0);
    for (sl = 0; sl < 2; sl++) {
        memset(&t[sl], 0, sizeof t[sl]);
        t[sl].target = IR_TEX_3D;
        t[sl].width = t[sl].height = t[sl].depth = 2;
        t[sl].texels = &tv[sl][0][0];
        t[sl].filter = SH_FILTER_LINEAR;
        t[sl].address[0] = t[sl].address[1] = t[sl].address[2] = SH_ADDR_CLAMP;
    }
    if (gpu3d_open(&g, &core)) return 1;
    gpu_stage_init(&g);
    for (j = 1; j < 300; j++) {
        float crd[3], cw[8], mw[8];
        int same = 1;
        crd[0] = 0.25f + 0.5f * (float)((j * 37) % 401) / 401.0f;
        crd[1] = 0.25f + 0.5f * (float)((j * 91) % 409) / 409.0f;
        crd[2] = 0.25f + 0.5f * (float)((j * 53) % 397) / 397.0f;
        for (sl = 0; sl < 2; sl++) {
            float model[4];
            sh_interp_io_init(&io);
            io.fconst = (const float (*)[4])zero;
            io.nfconst = 1;
            io.tex[0] = &t[sl];
            io.inputs[in_slot][0] = crd[0];
            io.inputs[in_slot][1] = crd[1];
            io.inputs[in_slot][2] = crd[2];
            sh_interp_run(&m, &io, &d);
            gpu_run_stage(&m, &io, 1.0f, &r);
            t[sl].weight_bits = 8;
            sh_tex_sample(&t[sl], crd, model);
            t[sl].weight_bits = 0;
            for (k = 0; k < 4; k++) {
                cw[sl * 4 + k] = r.out[out_slot][k] * 256.0f;
                mw[sl * 4 + k] = model[k] * 256.0f;
                if (cw[sl * 4 + k] != mw[sl * 4 + k]) same = 0;
            }
        }
        total++;
        exact += same;
        if (getenv("TRI_DUMP") || (!same && shown++ < 6))
            printf("tri: (%g %g %g) card x256: %g %g %g %g | %g %g %g %g; model %g %g %g %g | %g %g %g %g\n", crd[0],
                   crd[1], crd[2], cw[0], cw[1], cw[2], cw[3], cw[4], cw[5], cw[6], cw[7], mw[0], mw[1], mw[2], mw[3],
                   mw[4], mw[5], mw[6], mw[7]);
    }
    printf("tri: %u samples of a one-hot 2x2x2 volume: %u give the sampler model's eight weights exactly\n", total, exact);
    {
        /* random 4x4x4 volume, wrap, random coordinates: card vs the sampler model */
        static float tr[64][4];
        u32 seed = 4242, i, close = 0, cnt = 0, wrapc = 0, wrapcnt = 0;
        float worst = 0;
        struct sh_texture tq;
        for (i = 0; i < 256; i++) {
            seed = seed * 1103515245u + 12345u;
            (&tr[0][0])[i] = (float)((seed >> 8) % 1000001u) / 1000000.0f;
        }
        memset(&tq, 0, sizeof tq);
        tq.target = IR_TEX_3D;
        tq.width = tq.height = tq.depth = 4;
        tq.texels = &tr[0][0];
        tq.filter = SH_FILTER_LINEAR;
        for (j = 0; j < 400; j++) {
            float crd[3], model[4], e = 0;
            int interior;
            u32 c;
            for (c = 0; c < 3; c++) {
                seed = seed * 1103515245u + 12345u;
                crd[c] = (float)((seed >> 8) % 20001u) / 10000.0f - 0.5f;     /* [-0.5, 1.5] */
            }
            interior = crd[0] > 0.125f && crd[0] < 0.875f && crd[1] > 0.125f && crd[1] < 0.875f && crd[2] > 0.125f && crd[2] < 0.875f;
            tq.weight_bits = 8;
            sh_tex_sample(&tq, crd, model);
            sh_interp_io_init(&io);
            io.fconst = (const float (*)[4])zero;
            io.nfconst = 1;
            io.tex[0] = &tq;
            io.inputs[in_slot][0] = crd[0];
            io.inputs[in_slot][1] = crd[1];
            io.inputs[in_slot][2] = crd[2];
            sh_interp_run(&m, &io, &d);
            gpu_run_stage(&m, &io, 1.0f, &r);
            for (c = 0; c < 4; c++) {
                float dd = fabsf(r.out[out_slot][c] - model[c]);
                if (dd > e) e = dd;
            }
            if (interior) { cnt++; if (e < 1e-6f) close++; }
            else { wrapcnt++; if (e < 1e-6f) wrapc++; }
            if (e > worst) worst = e;
            if (getenv("TRI_VERBOSE") && e >= 1e-6f && cnt + wrapcnt < 60)
                printf("tri4: (%g %g %g) %s: card %g %g %g %g model %g %g %g %g\n", crd[0], crd[1], crd[2],
                       interior ? "interior" : "wraps", r.out[out_slot][0], r.out[out_slot][1], r.out[out_slot][2],
                       r.out[out_slot][3], model[0], model[1], model[2], model[3]);
        }
        printf("tri4: 4x4x4 wrap, 400 random coordinates: interior %u of %u within 1e-6 of the model, wrapping %u of %u; "
               "worst %g\n", close, cnt, wrapc, wrapcnt, worst);
    }
    gpu3d_close(&g);
    ir_module_fini(&m);
    return 0;
}

/* D3D render targets (phase 5 D1): a block-linear colour target filled
 * by two clears (the second limited to a rectangle by SCREEN_SCISSOR),
 * copied to a pitch buffer with the 2D engine and compared with what the
 * CPU reads of the block-linear layout; then a CPU pattern copied the
 * other way. BGRA8 and B5G6R5. */
static int rtcopy_probe(void)
{
    static const struct { u32 fmt, bpp; const char *name; } f[2] = {
        { NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, "BGRA8" }, { NV_G80_SURFACE_FORMAT_B5G6R5_UNORM, 2, "B5G6R5" } };
    static const float ca[4] = { 0.25f, 0.5f, 0.75f, 1.0f }, cb[4] = { 1.0f, 0.0f, 0.5f, 0.0f };
    const u32 w = 70, h = 45;
    struct gpu3d g;
    u32 k, x, y, bad = 0;
    if (gpu3d_open(&g, &core)) return 1;
    for (k = 0; k < 2; k++) {
        u32 pitch = (w * f[k].bpp + 63) & ~63u, wrong1 = 0, wrong2 = 0, wrong3 = 0;
        struct nv50_bo *lin;
        struct pb *p = &g.bc.pb;
        gpu3d_targets(&g, 1, w, h, f[k].fmt, f[k].bpp, GPU3D_TILED);
        g3d_clear(p, G3D_CLEAR_COLOR, ca, 0, 0, 0, 0, w, h, w, h);
        g3d_clear(p, G3D_CLEAR_COLOR, cb, 0, 0, 10, 5, 31, 22, w, h);
        if (!(lin = nv50_bo_new_kernel(&core, (u64)pitch * h, 0)) || !lin->cpu) { printf("rtcopy: no buffer\n"); return 1; }
        memset(lin->cpu, 0xee, (size_t)pitch * h);
        nv50_bar_flush(&core);
        pb_space(p, 40);
        pb_nv50_2d_operation(p, NV50_2D_OPERATION_SRCCOPY, 0);
        pb_nv50_2d_surface(p, 0, lin->gpu, pitch, w, h, f[k].fmt);
        pb_nv50_2d_surface_tiled(p, 1, g.rt[0]->gpu, 0, w, h, f[k].fmt);
        pb_nv50_2d_blit(p, 0, 0, w, h, 0, 0);
        if (gpu3d_finish(&g, 2000)) { printf("rtcopy: no fence\n"); return 1; }
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                const u8 *t = (const u8 *)gpu3d_pixel(&g, 0, x, y), *l = (const u8 *)lin->cpu + y * pitch + x * f[k].bpp;
                int inb = x >= 10 && x < 31 && y >= 5 && y < 22;
                u32 want = f[k].bpp == 4 ? (inb ? 0x00ff0080u : 0xff4080bfu) : (inb ? 0xf810u : 0x441bu);
                u32 got = 0;
                memcpy(&got, t, f[k].bpp);
                if (memcmp(t, l, f[k].bpp)) wrong1++;
                if (got != want && !(f[k].bpp == 4 && (got == (want | 0x00000000u) || ((got ^ want) & 0xfefefefe) == 0))) wrong2++;
            }
        printf("rtcopy %s: clears seen through the CPU: %u of %u pixels not as expected (pixel (0,0) %08x, (15,10) %08x); "
               "2D copy block-linear -> pitch: %u differ\n", f[k].name, wrong2, w * h,
               *(const u32 *)gpu3d_pixel(&g, 0, 0, 0) & (f[k].bpp == 4 ? 0xffffffffu : 0xffffu),
               *(const u32 *)gpu3d_pixel(&g, 0, 15, 10) & (f[k].bpp == 4 ? 0xffffffffu : 0xffffu), wrong1);
        /* the other way: a CPU pattern into the pitch buffer, copied to the block-linear target */
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                u32 v = (x * 0x01030507u) ^ (y * 0x11131719u);
                memcpy((u8 *)lin->cpu + y * pitch + x * f[k].bpp, &v, f[k].bpp);
            }
        nv50_bar_flush(&core);
        pb_space(p, 40);
        pb_nv50_2d_surface_tiled(p, 0, g.rt[0]->gpu, 0, w, h, f[k].fmt);
        pb_nv50_2d_surface(p, 1, lin->gpu, pitch, w, h, f[k].fmt);
        pb_nv50_2d_blit(p, 0, 0, w, h, 0, 0);
        if (gpu3d_finish(&g, 2000)) { printf("rtcopy: no fence\n"); return 1; }
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
                if (memcmp(gpu3d_pixel(&g, 0, x, y), (const u8 *)lin->cpu + y * pitch + x * f[k].bpp, f[k].bpp)) wrong3++;
        printf("rtcopy %s: 2D copy pitch -> block-linear: %u of %u pixels differ\n", f[k].name, wrong3, w * h);
        bad += wrong1 + wrong2 + wrong3;
        nv50_bo_free(&core, lin->handle, 0, 0);
    }
    gpu3d_close(&g);
    return bad ? 1 : 0;
}

static int smoke(void)
{
    static const char vs[] = "vs_1_1\n dcl_position v0\n dcl_color v1\n mov oPos, v0\n mov oD0, v1\n";
    static const char ps[] = "ps_1_1\n mov r0, v0\n";
    struct sh_program vp, fp;
    struct sh_nv50_linkage lk;
    struct sh_diag d;
    struct gpu3d g;
    int r = 1;
    if (compile(vs, &vp)) return 1;
    if (compile(ps, &fp)) return 1;
    if (sh_nv50_link(&vp, &fp, &lk, &d)) {
        printf("link: %s\n", d.msg);
        return 1;
    }
    printf("smoke: vp %u instructions (%u gpr, attr_en %08x %08x, %u results), fp %u instructions (%u gpr, "
           "%u results), result map %u words\n", vp.nv50.instructions, vp.nv50.gpr_count, vp.nv50.vp_attr_en[0],
           vp.nv50.vp_attr_en[1], vp.nv50.vp_result_count, fp.nv50.instructions, fp.nv50.gpr_count,
           fp.nv50.fp_result_count, lk.result_map_words);
    if (gpu3d_open(&g, &core) == 0) {
        r = smoke_one(&g, &vp, &fp, &lk, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, "BGRA8");
        r |= smoke_one(&g, &vp, &fp, &lk, NV_G80_SURFACE_FORMAT_RGBA32_FLOAT, 16, "RGBA32F");
        gpu3d_close(&g);
    }
    sh_program_free(&vp);
    sh_program_free(&fp);
    printf("smoke: %s\n", r ? "FAILED" : "ok");
    return r;
}

int main(int argc, char **argv)
{
    int r;
    if (argc < 2) {
        fprintf(stderr, "usage: shader-gpu smoke | fixtures [name-substring] | ff | nv50 | assume | msaa [2|4|8] [a2c] [lut] [edge] [zprobe] | bw [z] | comp [4|8] [render|write2d|exhaust|stale|zeta [single|double] [z32|z32s8]] | zconv [check|time] | z24 [reg|kinds|store|interp|offset|lean|range|fill] [kind=0x..] [fmt=0x..] [full] [mismatch]\n");
        return 2;
    }
    if (getenv("NV50_DEBUG")) os_log_set_level(OS_LOG_DBG);
    if ((r = nv50_core_open(&core)) != NV50_OK) {
        fprintf(stderr, "core open failed (%d)\n", r);
        return 1;
    }
    if (bringup_init(&core)) r = 1;
    else if (!strcmp(argv[1], "smoke")) r = smoke();
    else if (!strcmp(argv[1], "filter")) r = filter_probe();
    else if (!strcmp(argv[1], "cube")) r = cube_probe();
    else if (!strcmp(argv[1], "tri")) r = tri_probe();
    else if (!strcmp(argv[1], "rtcopy")) r = rtcopy_probe();
    else if (!strcmp(argv[1], "tex2")) {
        r = tex2_probe("ps_1_1\n tex t0\n tex t1\n mov r0, t1\n", 1);
        r |= tex2_probe("ps_1_1\n tex t0\n tex t1\n mov r0, t0\n", 1);
        r |= tex2_probe("ps_1_1\n tex t0\n tex t1\n mov r0, t1\n", 0);
    }
    else if (!strcmp(argv[1], "nv50")) {
        struct gpu3d g;
        if ((r = gpu3d_open(&g, &core)) == 0) {
            r = gpu_nv50(&g, argc - 1, argv + 1);
            gpu3d_close(&g);
        }
    }
    else if (!strcmp(argv[1], "assume")) {
        struct gpu3d g;
        if ((r = gpu3d_open(&g, &core)) == 0) {
            r = gpu_assume(&g, argc > 2 ? argv[2] : NULL);
            gpu3d_close(&g);
        }
    }
    else if (!strcmp(argv[1], "ff")) {
        struct gpu3d g;
        if ((r = gpu3d_open(&g, &core)) == 0) {
            r = gpu_ff(&g);
            gpu3d_close(&g);
        }
    }
    else if (!strcmp(argv[1], "fixtures")) {
        struct gpu3d g;
        if ((r = gpu3d_open(&g, &core)) == 0) {
            r = gpu_fixtures(&g, argc - 1, argv + 1);
            gpu3d_close(&g);
        }
    }
    else if (!strcmp(argv[1], "msaa")) {
        struct gpu3d g;
        if ((r = gpu3d_open(&g, &core)) == 0) {
            r = gpu_msaa(&g, argc - 1, argv + 1);
            gpu3d_close(&g);
        }
    }
    else if (!strcmp(argv[1], "bw")) {
        struct gpu3d g;
        if ((r = gpu3d_open(&g, &core)) == 0) {
            r = gpu_bw(&g, argc - 1, argv + 1);
            gpu3d_close(&g);
        }
    }
    else if (!strcmp(argv[1], "zconv")) {
        struct gpu3d g;
        if ((r = gpu3d_open(&g, &core)) == 0) {
            r = gpu_zconv(&g, argc - 1, argv + 1);
            gpu3d_close(&g);
        }
    }
    else if (!strcmp(argv[1], "z24")) {
        struct gpu3d g;
        if ((r = gpu3d_open(&g, &core)) == 0) {
            r = gpu_z24(&g, argc - 1, argv + 1);
            gpu3d_close(&g);
        }
    }
    else if (!strcmp(argv[1], "comp")) {
        struct gpu3d g;
        if ((r = gpu3d_open(&g, &core)) == 0) {
            r = gpu_comp(&g, argc - 1, argv + 1);
            gpu3d_close(&g);
        }
    }
    else {
        fprintf(stderr, "unknown command %s\n", argv[1]);
        r = 2;
    }
    nv50_core_close(&core);
    return r;
}
