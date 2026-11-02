/*
 * run_gpu.c - the shader tests on the GTS 250 (README.md, phase 4).
 *
 *   build/shader-gpu smoke             S0: a triangle from a compiled vs/ps pair
 *   build/shader-gpu fixtures [name]   S1..: the shader fixtures on the card
 *
 * Needs the card bound to vfio-pci and the Win98 VM off (make hw-test).
 */
#include "gpu3d.h"
#include "fixtures_gpu.h"
#include "d3dasm.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "ir/ir.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
        fprintf(stderr, "usage: shader-gpu smoke | fixtures [name-substring]\n");
        return 2;
    }
    if (getenv("NV50_DEBUG")) os_log_set_level(OS_LOG_DBG);
    if ((r = nv50_core_open(&core)) != NV50_OK) {
        fprintf(stderr, "core open failed (%d)\n", r);
        return 1;
    }
    if (bringup_init(&core)) r = 1;
    else if (!strcmp(argv[1], "smoke")) r = smoke();
    else if (!strcmp(argv[1], "fixtures")) {
        struct gpu3d g;
        if ((r = gpu3d_open(&g, &core)) == 0) {
            r = gpu_fixtures(&g, argc - 1, argv + 1);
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
