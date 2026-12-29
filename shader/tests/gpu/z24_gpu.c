/* SPDX-License-Identifier: MIT */
/*
 * z24_gpu.c - see z24_gpu.h.
 *
 * Every draw has the viewport transform on and VIEW_VOLUME_CLIP_CTRL 0x80
 * (G3D_CLIP_SCISSOR), as the Direct3D HAL draws (hal32/d3d/draw.c
 * emit_viewport). Positions go in as NDC of a 2048 x 2048 viewport whose
 * scale and translate are 1024, so window x and y are exact for every
 * coordinate used here, and the scissor (the target) bounds the draw.
 * Window depth is VIEWPORT_SCALE_Z * z + VIEWPORT_TRANSLATE_Z with
 * DEPTH_RANGE [translate, translate + scale]: for a Direct3D XYZRHW
 * vertex at z that is s z on [0, s], s = 65535 g / (2^24 - 1).
 *
 * Depth is read back as the HAL's Z lock reads it (hal32/d3d/shadow.c
 * zeta_resolve, the CPU path): GRAPH_SERIALIZE, then M2MF of the
 * block-linear Z buffer into a pitch-linear buffer in system memory,
 * 4 bytes an element. Faults: the core's interrupt handler prints the
 * decode (DATA_ERROR, TRAP_PROP ...), a fence that does not come makes the
 * core log PGRAPH and PFIFO (rule 7), and the probe takes a new channel
 * when the old one was killed, so the next case starts on an engine that
 * works.
 */
#include "z24_gpu.h"
#include "g3d.h"
#include "pb_nv50.h"
#include "msaa.h"
#include "d3dasm.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "hw/nv50_regs.h"
#include "ir/ir.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S3D       NV50_SUBCH_3D
#define N24       16777215.0
#define VPH       1024.0f              /* viewport scale and translate in x and y */
#define SYS_BYTES (4u << 20)
#define VB_QUADS  512u
#define RUNS      3
#define FMT_Z32F  NV_G80_ZETA_FORMAT_Z32_FLOAT

struct zt {
    struct gpu3d *g;
    struct nv50_core *c;
    struct sh_program vp, fp, vpd, fpd;
    struct sh_nv50_linkage lk, lkd;
    int apos, apos_d;
    u32 prog;                           /* bound programs: 0 plain, 1 depth output, 2 none yet */
    struct nv50_bo *sys;                /* read-backs land here (system memory, pitch-linear) */
    u32 *buf;                           /* the last read-back, ew x eh words */
    struct gpu3d_vertex *vb;
    u32 nq;                             /* quads waiting in vb */
    u32 kind, fmt;                      /* the Z24 pair of parts store to fill (kind at 1x) */
    u32 zshift;                         /* Z in bits zshift .. zshift + 23 */
    u32 lay_kind, lay_fmt;              /* the pair zshift was found for */
    float tz0;                          /* VIEWPORT_TRANSLATE_Z every scaled draw adds: 0, or half a step
                                         * if the card truncates (store) */
    u32 full, given, mismatch;
    const char *dump;                   /* dump=DIR: P3's raw values into DIR */                    /* every v in store; kind= or fmt= on the command line */
    u32 vm_mark, gr_mark;
    u32 fails;
};

static u32 fu(float f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

static float uf(u32 u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}

/* s for g: one 16-bit step is g Z24 steps */
static float scale_g(u32 g)
{
    return (float)(65535.0 * g / N24);
}

static void verdict(struct zt *t, int ok, const char *fmt, ...)
{
    va_list ap;
    printf("z24: %s ", ok ? "PASS" : "FAIL");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    if (!ok) t->fails++;
}

static void m1(struct zt *t, u32 mthd, u32 v)
{
    pb_method1(&t->g->bc.pb, S3D, mthd, v);
}

static int compile(const char *text, struct sh_program *p)
{
    u32 toks[1024], n;
    char err[200];
    struct sh_diag d;
    if (d3dasm(text, toks, 1024, &n, err, sizeof err)) { printf("z24: assembler: %s\n", err); return 1; }
    if (sh_compile_tokens(toks, n, SH_LEVEL_SM3, p, &d)) { printf("z24: compiler: %s\n", d.msg); return 1; }
    return 0;
}

static int attr_of(const struct sh_program *vp, u32 sem)
{
    u32 i;
    for (i = 0; i < vp->nv50.ninput; i++)
        if (vp->nv50.in[i].sem == sem && vp->nv50.in[i].sem_index == 0) return (int)vp->nv50.in[i].hw;
    return -1;
}

/* ------------------------------------------------------------ the engine */

/* Fence and wait, then the interrupt handler and the fault counters.
 * 0: done without a fault. 1: a PGRAPH interrupt or a VM fault came (the
 * core has printed its decode). 2: no fence (the core has logged PGRAPH
 * and PFIFO). */
static int faults(struct zt *t, const char *what, int nofence)
{
    struct nv50_core *c = t->c;
    u32 vm, gr;
    if (!c->have_irq) nv50_intr(c);
    else os_sleep_us(2000);             /* the VFIO interrupt thread */
    vm = c->vm_faults - t->vm_mark;
    gr = c->gr_intrs - t->gr_mark;
    t->vm_mark = c->vm_faults;
    t->gr_mark = c->gr_intrs;
    if (nofence) {
        printf("z24: %s: no fence (PGRAPH and PFIFO state above)\n", what);
        return 2;
    }
    if (vm || gr) {
        printf("z24: %s: %u PGRAPH interrupt(s), %u VM fault(s) (decoded above), PGRAPH_STATUS now %08x\n", what, gr, vm,
               nv_rd32(c, NV_PGRAPH_STATUS));
        return 1;
    }
    return 0;
}

static int finish(struct zt *t, const char *what)
{
    return faults(t, what, gpu3d_finish(t->g, 2000) != 0);
}

/* After a fault: the same channel if it still finishes a fence, else a new
 * one. 0 = the engine works again. */
static int recover(struct zt *t)
{
    struct gpu3d *g = t->g;
    t->nq = 0;
    if (!t->c->chans[g->bc.out.chan].errored && finish(t, "the fence after a fault") == 0) return 0;
    printf("z24: the channel is gone: a new one\n");
    gpu3d_close(g);
    if (gpu3d_open(g, t->c)) {
        printf("z24: FAIL no new channel: the run ends\n");
        return 1;
    }
    t->prog = 2;
    t->lay_kind = 0;
    t->vm_mark = t->c->vm_faults;
    t->gr_mark = t->c->gr_intrs;
    return 0;
}

/* binds one pair and its constant images (the defs: the vertex program's
 * colour c0, the contract of shader/backend/nv50/design.md section 1) */
static int programs(struct zt *t, u32 depth)
{
    const struct sh_program *vp = depth ? &t->vpd : &t->vp, *fp = depth ? &t->fpd : &t->fp;
    static float cb[256][4], aux[IR_MAX_AUX][4], none[IR_MAX_AUX][4];
    if (t->prog == depth) return 0;
    t->prog = depth;
    if (gpu3d_programs(t->g, vp, fp, depth ? &t->lkd : &t->lk)) return 1;
    sh_nv50_build_user_cb(vp, NULL, 0, cb, 256);
    gpu3d_constants(t->g, 0, SH_NV50_CB_USER, (const float (*)[4])cb, vp->nv50.user_cb_vec4 ? vp->nv50.user_cb_vec4 : 1);
    sh_nv50_build_user_cb(fp, NULL, 0, cb, 256);
    gpu3d_constants(t->g, 1, SH_NV50_CB_USER, (const float (*)[4])cb, fp->nv50.user_cb_vec4 ? fp->nv50.user_cb_vec4 : 1);
    if (vp->nv50.aux_count) {
        sh_nv50_build_aux_cb(vp, (const float (*)[4])none, aux, IR_MAX_AUX);
        gpu3d_constants(t->g, 0, SH_NV50_CB_AUX, (const float (*)[4])aux, IR_MAX_AUX);
    }
    if (fp->nv50.aux_count) {
        sh_nv50_build_aux_cb(fp, (const float (*)[4])none, aux, IR_MAX_AUX);
        gpu3d_constants(t->g, 1, SH_NV50_CB_AUX, (const float (*)[4])aux, IR_MAX_AUX);
    }
    return 0;
}

/* a BGRA8 colour target (kind 0x70 + ms) and the Z buffer of `kind`
 * (the sample count's own) in `fmt`, w x h pixels at `samples`, no
 * compression */
static int targets(struct zt *t, u32 kind, u32 fmt, u32 samples, u32 w, u32 h)
{
    struct gpu3d *g = t->g;
    int r;
    g->z_kind = kind;
    g->z_format = fmt == FMT_Z32F ? 0 : fmt;
    g->z_flags = 0;
    r = gpu3d_targets_ms(g, 1, w, h, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4, samples, GPU3D_TILED | GPU3D_ZETA);
    g->z_kind = 0;
    g->z_format = 0;
    if (r) {
        printf("z24: targets %ux%u at %ux, Z kind %02x format %02x: FAILED\n", w, h, samples, kind, fmt);
        return 1;
    }
    gpu3d_multisample(g, samples > 1);
    return programs(t, 0);
}

static void viewport(struct zt *t, float sz, float tz, float zn, float zf, u32 clip)
{
    struct pb *p = &t->g->bc.pb;
    pb_space(p, 20);
    m1(t, NV50_3D_VIEWPORT_TRANSFORM_EN, 1);
    m1(t, NV50_3D_VIEW_VOLUME_CLIP_CTRL, clip);
    pb_begin(p, S3D, NV50_3D_VIEWPORT_SCALE_X(0), 3);
    pb_push(p, fu(VPH));
    pb_push(p, fu(VPH));
    pb_push(p, fu(sz));
    pb_begin(p, S3D, NV50_3D_VIEWPORT_TRANSLATE_X(0), 3);
    pb_push(p, fu(VPH));
    pb_push(p, fu(VPH));
    pb_push(p, fu(tz));
    pb_begin(p, S3D, NV50_3D_DEPTH_RANGE_NEAR(0), 2);
    pb_push(p, fu(zn));
    pb_push(p, fu(zf));
}

/* the HAL's XYZRHW viewport for scale sz: [tz0, tz0 + sz] */
static void viewport_s(struct zt *t, float sz)
{
    viewport(t, sz, t->tz0, t->tz0, t->tz0 + sz, G3D_CLIP_SCISSOR);
}

static void zstate(struct zt *t, u32 func, u32 write)
{
    struct pb *p = &t->g->bc.pb;
    pb_space(p, 8);
    m1(t, NV50_3D_DEPTH_TEST_ENABLE, 1);
    m1(t, NV50_3D_DEPTH_TEST_FUNC, func);
    m1(t, NV50_3D_DEPTH_WRITE_ENABLE, write);
}

static void poffset(struct zt *t, float units, float factor)
{
    struct pb *p = &t->g->bc.pb;
    u32 on = units != 0.0f || factor != 0.0f;
    pb_space(p, 12);
    pb_begin(p, S3D, NV50_3D_POLYGON_OFFSET_POINT_ENABLE, 3);
    pb_push(p, on);
    pb_push(p, on);
    pb_push(p, on);
    m1(t, NV50_3D_POLYGON_OFFSET_FACTOR, fu(factor));
    m1(t, NV50_3D_POLYGON_OFFSET_UNITS, fu(units));
    m1(t, NV50_3D_POLYGON_OFFSET_CLAMP, fu(0.0f));
}

static void cmask(struct zt *t, u32 on)
{
    pb_space(&t->g->bc.pb, 2);
    m1(t, NV50_3D_COLOR_MASK(0), on ? 0x1111u : 0);
}

/* ------------------------------------------------------------ geometry */

static u32 pos_attr(const struct zt *t)
{
    return (u32)(t->prog == 1 ? t->apos_d : t->apos);
}

static void q_flush(struct zt *t)
{
    if (t->nq) gpu3d_draw(t->g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_QUADS, t->vb, 4 * t->nq, pos_attr(t) + 1);
    t->nq = 0;
}

static float ndc(double w)
{
    return (float)((w - VPH) / VPH);
}

static void vtx(const struct zt *t, struct gpu3d_vertex *v, float nx, float ny, float z)
{
    u32 a = pos_attr(t);
    v->a[a][0] = nx;
    v->a[a][1] = ny;
    v->a[a][2] = z;
    v->a[a][3] = 1.0f;
}

/* the window rectangle [x0, x1) x [y0, y1), corners (x0,y0) (x1,y0) (x1,y1)
 * (x0,y1) at the depths z[0..3]; ny, when given, replaces the corners' NDC y */
static void q_rect(struct zt *t, double x0, double y0, double x1, double y1, const float z[4], const float *ny)
{
    struct gpu3d_vertex *v = t->vb + 4 * t->nq;
    vtx(t, v + 0, ndc(x0), ny ? ny[0] : ndc(y0), z[0]);
    vtx(t, v + 1, ndc(x1), ny ? ny[1] : ndc(y0), z[1]);
    vtx(t, v + 2, ndc(x1), ny ? ny[2] : ndc(y1), z[2]);
    vtx(t, v + 3, ndc(x0), ny ? ny[3] : ndc(y1), z[3]);
    if (++t->nq == VB_QUADS) q_flush(t);
}

static void q_flat(struct zt *t, double x0, double y0, double x1, double y1, float z)
{
    float zz[4];
    zz[0] = zz[1] = zz[2] = zz[3] = z;
    q_rect(t, x0, y0, x1, y1, zz, NULL);
}

/* ------------------------------------------------------------ read-back */

static u32 ew_of(const struct zt *t) { return t->g->w << t->g->ms_x; }
static u32 eh_of(const struct zt *t) { return t->g->h << t->g->ms_y; }

/* the Z buffer (zeta) or colour target 0 into t->buf, ew x eh elements */
static int read_back(struct zt *t, int zeta, const char *what)
{
    struct gpu3d *g = t->g;
    struct pb *p = &g->bc.pb;
    u32 ew = ew_of(t), eh = eh_of(t);
    struct nv50_bo *src = zeta ? g->zeta : g->rt[0];
    int r;
    q_flush(t);
    if ((u64)ew * eh * 4 > SYS_BYTES || eh > 2047) {
        printf("z24: %s: %ux%u elements do not fit the read-back\n", what, ew, eh);
        return 2;
    }
    pb_space(p, 2 + PB_NV50_M2MF_RECT_WORDS);
    m1(t, NV50_3D_GRAPH_SERIALIZE, 0);
    pb_nv50_m2mf_rect(p, t->sys->gpu, ew * 4, 0, src->gpu, 0, 0, ew, eh, 4);
    if ((r = finish(t, what)) != 0) return r;
    memcpy(t->buf, t->sys->cpu, (size_t)ew * eh * 4);
    return 0;
}

static u32 zfield(const struct zt *t, u32 w)
{
    return t->zshift ? w >> 8 : w & 0xffffffu;
}

static int is_green(u32 bgra)
{
    return ((bgra >> 8) & 0xff) > 0x80 && (bgra & 0xff) < 0x80;
}

/* Z's place in the word of the bound Z24 format: 0.5 and 0.25 cleared
 * into two halves and read back. Once a pair. */
static int find_layout(struct zt *t)
{
    static const float black[4] = { 0, 0, 0, 0 };
    struct gpu3d *g = t->g;
    u32 w = g->w, h = g->h, a, b, sh;
    if (t->lay_kind == t->kind && t->lay_fmt == t->fmt) return 0;
    g3d_clear(&g->bc.pb, G3D_CLEAR_DEPTH, black, 0.5f, 0, 0, 0, w, h / 2, w, h);
    g3d_clear(&g->bc.pb, G3D_CLEAR_DEPTH, black, 0.25f, 0, 0, h / 2, w, h, w, h);
    if (read_back(t, 1, "the layout clears")) return 1;
    a = t->buf[0];
    b = t->buf[(size_t)(eh_of(t) - 1) * ew_of(t)];
    for (sh = 0; sh <= 8; sh += 8) {
        u32 fa = sh ? a >> 8 : a & 0xffffff, fb = sh ? b >> 8 : b & 0xffffff;
        if ((fa == 0x800000 || fa == 0x7fffff) && (fb == 0x400000 || fb == 0x3fffff)) {
            t->zshift = sh;
            t->lay_kind = t->kind;
            t->lay_fmt = t->fmt;
            return 0;
        }
    }
    printf("z24: kind %02x format %02x: no Z field in %08x (0.5) and %08x (0.25)\n", t->kind, t->fmt, a, b);
    return 1;
}

/* ------------------------------------------------------------ P9: registers */

static void part_reg(struct zt *t)
{
    struct nv50_core *c = t->c;
    u32 r200 = nv_rd32(c, 0x100200), r204 = nv_rd32(c, NV_PFB_CFG1), r250 = nv_rd32(c, NV_PFB_BANKCFG);
    u32 r1540 = nv_rd32(c, 0x1540), r20c = nv_rd32(c, NV_PFB_MEM_AMOUNT);
    u32 colbits = (r204 >> 12) & 0xf, banks = 1u << (((r204 >> 24) & 3) + 2), parts = 0, m;
    u64 rowsize, rblock;
    for (m = (r1540 >> 16) & 0xff; m; m >>= 1) parts += m & 1;
    rowsize = (u64)parts * banks * (1u << colbits) * 8;
    rblock = rowsize * ((r250 & 1) ? 3 : 1);
    printf("z24: info P9 registers: 0x100250 BANKCFG %08x (%s), 0x100200 %08x, 0x100204 %08x, 0x10020c %08x, "
           "0x1540 %08x\n", r250, (r250 & 1) ? "REORDER_TIMES3" : "REORDER_SIMPLE", r200, r204, r20c, r1540);
    printf("z24: info P9 rblock (nouveau nv50_fb_vram_rblock): %u partitions x %u banks x %u columns x 8 = %llu KiB a "
           "row, x %u = %llu KiB\n", parts, banks, 1u << colbits, (unsigned long long)(rowsize >> 10), (r250 & 1) ? 3 : 1,
           (unsigned long long)(rblock >> 10));
}

/* ------------------------------------------------------------ P1, P2: kinds and layout */

/* mismatch: a format of the other family. Its first clear raises
 * TRAP_PROP ZETA_STORAGE_TYPE_MISMATCH, and on 2026-12-18 the second such
 * pair left PGRAPH busy for good (BUSY DISPATCH TPC_MP) until the next
 * core open reset it: run only with the argument `mismatch`. */
struct pairdef { u32 kind, fmt, stencil, mismatch; const char *name; };
static const struct pairdef pairs[] = {
    { 0x20, NV_G80_ZETA_FORMAT_Z24_X8_UNORM, 0, 0, "Z24_X8_UNORM" },
    { 0x20, NV_G80_ZETA_FORMAT_Z24_S8_UNORM, 1, 0, "Z24_S8_UNORM" },
    { 0x10, NV_G80_ZETA_FORMAT_S8_Z24_UNORM, 1, 0, "S8_Z24_UNORM" },
    { 0x40, FMT_Z32F, 0, 0, "Z32_FLOAT (control)" },
    { 0x20, NV_G80_ZETA_FORMAT_S8_Z24_UNORM, 1, 1, "S8_Z24_UNORM" },
    { 0x10, NV_G80_ZETA_FORMAT_Z24_X8_UNORM, 0, 1, "Z24_X8_UNORM" },
    { 0x10, NV_G80_ZETA_FORMAT_Z24_S8_UNORM, 1, 1, "Z24_S8_UNORM" },
};
#define NPAIRS (sizeof pairs / sizeof pairs[0])

static u32 ms_log(u32 samples)
{
    return samples == 8 ? 3 : samples == 4 ? 2 : samples == 2 ? 1 : 0;
}

/* One pair at one sample count: the layout clears, then a quad at 0.5
 * (LESS, writes), one at 0.25 over it (passes), one at 0.75 (rejected).
 * 1 = it draws as a depth buffer should, 0 = not, -1 = the run ends. */
static int kinds_one(struct zt *t, const struct pairdef *pd, u32 samples)
{
    static const float black[4] = { 0, 0, 0, 0 };
    static const float vals[4] = { 0.5f, 1.0f, 0.0f, 0.25f };
    struct gpu3d *g;
    struct pb *p;
    u32 kind = pd->kind + ms_log(samples), isf = pd->fmt == FMT_Z32F, ew, eh, b, x, y, sh = 99;
    u32 word[4], uniform = 1, n_in = 0, ok_in = 0, n_out = 0, ok_out = 0, green = 0, kin = 0, first_bad = 0, nbad = 0;
    u32 bad_word = 0;
    int r, laid;
    char what[96];
    snprintf(what, sizeof what, "kind %02x %s %ux", kind, pd->name, samples);
    if (targets(t, kind, pd->fmt, samples, 64, 64)) {
        verdict(t, 0, "P1 %s: no targets", what);
        return recover(t) ? -1 : 0;
    }
    g = t->g;
    p = &g->bc.pb;
    ew = ew_of(t);
    eh = eh_of(t);
    viewport(t, 1.0f, 0.0f, 0.0f, 1.0f, G3D_CLIP_SCISSOR);
    gpu3d_clear(g, black);
    for (b = 0; b < 4; b++)
        g3d_clear(p, G3D_CLEAR_DEPTH | (b == 0 && pd->stencil ? G3D_CLEAR_STENCIL : 0), black, vals[b], 0x5a, 0, b * 16,
                  64, b * 16 + 16, 64, 64);
    if ((r = read_back(t, 1, what)) != 0) {
        verdict(t, 0, "P1 %s: %s at the clears: the pair does not work", what, r == 2 ? "no fence" : "a fault");
        return recover(t) ? -1 : 0;
    }
    for (b = 0; b < 4; b++) {
        u32 y0 = (b * 16) << g->ms_y, y1 = (b * 16 + 16) << g->ms_y;
        word[b] = t->buf[(size_t)y0 * ew];
        for (y = y0; y < y1; y++)
            for (x = 0; x < ew; x++)
                if (t->buf[(size_t)y * ew + x] != word[b]) uniform = 0;
    }
    if (isf) laid = uf(word[0]) == 0.5f && uf(word[1]) == 1.0f && uf(word[2]) == 0.0f && uf(word[3]) == 0.25f;
    else {
        laid = 0;
        for (sh = 0; sh <= 8 && !laid; sh += 8) {
            u32 f[4];
            for (b = 0; b < 4; b++) f[b] = sh ? word[b] >> 8 : word[b] & 0xffffff;
            if ((f[0] == 0x800000 || f[0] == 0x7fffff) && f[1] == 0xffffff && f[2] == 0 &&
                (f[3] == 0x400000 || f[3] == 0x3fffff))
                laid = 1;
        }
        sh -= 8;
    }
    if (samples == 1 || !laid) {
        if (isf) printf("z24: info P2 %s: words after clears to 0.5, 1.0, 0.0, 0.25: %08x %08x %08x %08x%s\n", what, word[0],
                        word[1], word[2], word[3], uniform ? "" : " (NOT uniform over the band)");
        else if (laid)
            printf("z24: info P2 %s: words after clears to 0.5%s, 1.0, 0.0, 0.25: %08x %08x %08x %08x: Z in bits %u-%u, "
                   "bits %u-%u %02x after the 0.5 clear%s\n", what, pd->stencil ? " (stencil 0x5a)" : "", word[0], word[1],
                   word[2], word[3], sh, sh + 23, sh ? 0 : 24, sh ? 7 : 31, sh ? word[0] & 0xff : word[0] >> 24,
                   uniform ? "" : " (NOT uniform over the band)");
        else
            printf("z24: info P2 %s: words after clears to 0.5, 1.0, 0.0, 0.25: %08x %08x %08x %08x: no 24-bit Z field\n",
                   what, word[0], word[1], word[2], word[3]);
    }
    if (samples == 1 && laid && !isf && g->zeta->cpu) {
        /* the same words through BAR1, whose PTEs carry the kind */
        u32 zp = (ew * 4 + 63) & ~63u, same = 0, i;
        static const u32 pt[4][2] = { { 0, 0 }, { 13, 7 }, { 40, 21 }, { 63, 63 } };
        for (i = 0; i < 4; i++) {
            u32 v = *(volatile const u32 *)((const u8 *)g->zeta->cpu + gpu3d_tiled_off(zp, 4, pt[i][0], pt[i][1]));
            same += v == t->buf[pt[i][1] * ew + pt[i][0]];
        }
        printf("z24: info P2 %s: through BAR1 (the kind's PTEs, tile mode 0 offsets) %u of 4 words read as M2MF reads "
               "them\n", what, same);
    }
    /* the draws */
    gpu3d_clear(g, black);
    g3d_clear_depth(p, 1.0f);
    zstate(t, NV50_3D_DEPTH_TEST_FUNC_LESS, 1);
    q_flat(t, 8, 8, 56, 56, 0.5f);
    q_flat(t, 8, 8, 56, 56, 0.25f);
    q_flat(t, 8, 8, 56, 56, 0.75f);
    r = read_back(t, 1, what);
    zstate(t, NV50_3D_DEPTH_TEST_FUNC_ALWAYS, 1);
    if (r) {
        verdict(t, 0, "P1 %s: %s while drawing: the pair does not work", what, r == 2 ? "no fence" : "a fault");
        return recover(t) ? -1 : 0;
    }
    for (y = 0; y < eh; y++)
        for (x = 0; x < ew; x++) {
            u32 w = t->buf[(size_t)y * ew + x], in = x >= (8u << g->ms_x) && x < (56u << g->ms_x) &&
                                                  y >= (8u << g->ms_y) && y < (56u << g->ms_y);
            int good;
            if (isf) good = in ? uf(w) == 0.25f || fabs(uf(w) - 0.25) < 3e-7 : uf(w) == 1.0f;
            else if (!laid) good = 0;
            else {
                u32 f = sh ? w >> 8 : w & 0xffffff;
                good = in ? f == 0x400000 || f == 0x3fffff : f == 0xffffff;
                if (in && x == (8u << g->ms_x) && y == (8u << g->ms_y)) kin = f;
            }
            if (in) { n_in++; ok_in += good; }
            else { n_out++; ok_out += good; }
            if (!good && nbad++ == 0) {
                first_bad = y * ew + x;
                bad_word = w;
            }
        }
    if (read_back(t, 0, what)) return recover(t) ? -1 : 0;
    for (y = 8u << g->ms_y; y < (56u << g->ms_y); y++)
        for (x = 8u << g->ms_x; x < (56u << g->ms_x); x++) green += is_green(t->buf[(size_t)y * ew + x]);
    r = laid && uniform && ok_in == n_in && ok_out == n_out && green == n_in;
    if (isf)
        verdict(t, r, "P1 %s: no trap; %u of %u elements under the quads hold 0.25 (0.75 rejected), %u of %u outside "
                "1.0, %u green", what, ok_in, n_in, ok_out, n_out, green);
    else
        verdict(t, r, "P1 %s: no trap; %u of %u elements under the quads hold Z 0.25 (%06x; 0.75 rejected), %u of %u "
                "outside 0xffffff, %u green%s", what, ok_in, n_in, kin, ok_out, n_out, green,
                nbad ? " (first wrong element below)" : "");
    if (nbad && !isf) printf("z24:      element %u, %u: %08x\n", first_bad % ew, first_bad / ew, bad_word);
    return r ? 1 : 0;
}

/* P1 and P2. Picks the first Z24 pair that draws at 1x (its MS levels
 * noted) for the parts after it. Returns 1 when none does. */
static int part_kinds(struct zt *t)
{
    static const u32 levels[4] = { 1, 2, 4, 8 };
    u32 i, l, chosen = 0, okmask[NPAIRS];
    for (i = 0; i < NPAIRS; i++) {
        okmask[i] = 0;
        if (pairs[i].mismatch && !t->mismatch) continue;
        for (l = 0; l < 4; l++) {
            int r = kinds_one(t, &pairs[i], levels[l]);
            if (r < 0) return 1;
            if (r) okmask[i] |= 1u << l;
        }
    }
    for (i = 0; i < NPAIRS; i++)
        if (!pairs[i].mismatch || t->mismatch)
            printf("z24: info P1 kind %02x + ms with %-20s draws at%s%s%s%s%s\n", pairs[i].kind, pairs[i].name,
               okmask[i] & 1 ? " 1x" : "", okmask[i] & 2 ? " 2x" : "", okmask[i] & 4 ? " 4x" : "",
               okmask[i] & 8 ? " 8x" : "", okmask[i] ? "" : " no level");
    for (i = 0; i < NPAIRS; i++)
        if (pairs[i].fmt != FMT_Z32F && (okmask[i] & 1)) {
            if (!chosen && t->given) {
                chosen = 1;
                printf("z24: info P1 the parts after this one use kind %02x with format %02x from the command line\n",
                       t->kind, t->fmt);
            }
            if (!chosen) {
                t->kind = pairs[i].kind;
                t->fmt = pairs[i].fmt;
                chosen = 1;
                printf("z24: info P1 the parts after this one use kind %02x + ms with %s%s\n", pairs[i].kind,
                       pairs[i].name, okmask[i] == 15 ? " (every level draws)" : " (NOT every level draws)");
            }
        }
    printf("z24: info P1 conclusion: %s\n", chosen ? "a Z24 kind of type 0x01 draws: no typed heap needed for it"
                                                   : "no Z24 kind of type 0x01 draws: the typed heap (LSR kinds) is needed");
    return chosen ? 0 : 1;
}

/* ------------------------------------------------------------ P3: the store rule */

/* MD_F32, MD_F32E: the product zw (2^24-1) rounded to a float first, then
 * to an integer with halves up / to even */
enum { MD_NEAR, MD_TRUNC, MD_NEAR2, MD_TRUNC2, MD_F32, MD_F32E, MD_D16, MD_COUNT };
static const char *const mdname[MD_COUNT] = { "round(zw (2^24-1))", "floor(zw (2^24-1))", "round(zw 2^24)",
                                              "floor(zw 2^24)", "round(fl(zw (2^24-1)))", "rint(fl(zw (2^24-1)))",
                                              "round(65535 g z)" };

/* the value each model stores for window depth zw (a float), application
 * depth z, scale g (0: no D16 model) */
static u32 model(u32 m, double zw, double z, u32 g)
{
    double x;
    switch (m) {
    case MD_NEAR:   x = floor(zw * N24 + 0.5); break;
    case MD_TRUNC:  x = floor(zw * N24); break;
    case MD_NEAR2:  x = floor(zw * 16777216.0 + 0.5); break;
    case MD_TRUNC2: x = floor(zw * 16777216.0); break;
    case MD_F32:    x = floor((double)((float)zw * 16777215.0f) + 0.5); break;
    case MD_F32E:   x = nearbyint((double)((float)zw * 16777215.0f)); break;
    default:        x = floor(z * 65535.0 * g + 0.5); break;
    }
    if (x < 0) x = 0;
    if (x > N24) x = N24;
    return (u32)x;
}

struct tally {
    u32 n, g, bad[MD_COUNT], shown[MD_COUNT];
    double d16_edge;                    /* the D16 model's differences: the largest distance from an edge, in 16-bit steps */
    float ex_z[MD_COUNT][3];
    u32 ex_k[MD_COUNT][3], ex_m[MD_COUNT][3];
};

static void tally_init(struct tally *tl, u32 g)
{
    memset(tl, 0, sizeof *tl);
    tl->g = g;
}

static void tally_add(struct tally *tl, u32 k, float zw, float z)
{
    u32 m;
    tl->n++;
    for (m = 0; m < MD_COUNT; m++) {
        u32 want;
        if (m == MD_D16 && !tl->g) continue;
        want = model(m, zw, z, tl->g);
        if (want != k) {
            if (tl->shown[m] < 3) {
                tl->ex_z[m][tl->shown[m]] = z;
                tl->ex_k[m][tl->shown[m]] = k;
                tl->ex_m[m][tl->shown[m]] = want;
                tl->shown[m]++;
            }
            tl->bad[m]++;
            if (m == MD_D16) {
                double x = (double)z * 65535.0 * tl->g, e = fabs(x - floor(x) - 0.5) / tl->g;
                if (e > tl->d16_edge) tl->d16_edge = e;
            }
        }
    }
}

/* the exit criterion of docs/history/plans/z24.md: the D16 rule, apart from
 * values within 1/64 of a 16-bit step of its edges */
#define D16_OK(tl) ((tl)->bad[MD_D16] == 0 || (tl)->d16_edge <= 1.0 / 64)

/* prints the tally; returns the bitmask of the models with no difference */
static u32 tally_print(const struct tally *tl, const char *what)
{
    u32 m, fit = 0, best = 0;
    printf("z24: info P3 %s: %u values; differ from", what, tl->n);
    for (m = 0; m < MD_COUNT; m++) {
        if (m == MD_D16 && !tl->g) continue;
        printf(" %s %u%s", mdname[m], tl->bad[m], m + 1 < MD_COUNT && !(m + 1 == MD_D16 && !tl->g) ? "," : "");
        if (!tl->bad[m]) fit |= 1u << m;
        if (tl->bad[m] < tl->bad[best]) best = m;
    }
    printf("\n");
    if (tl->g && tl->bad[MD_D16])
        printf("z24:      the values that differ from round(65535 g z) lie within %.5f 16-bit step of its edges\n",
               tl->d16_edge);
    if (!fit && tl->n) {
        u32 i;
        printf("z24:      nearest model %s, its first differences:", mdname[best]);
        for (i = 0; i < tl->shown[best]; i++)
            printf(" z %.9g (%08x) stored %u model %u;", tl->ex_z[best][i], fu(tl->ex_z[best][i]), tl->ex_k[best][i],
                   tl->ex_m[best][i]);
        printf("\n");
    }
    return fit;
}

/* n depths drawn as flat cw x ch quads (cell i at column i % (256 / cw),
 * row i / (256 / cw)) at window depth sz z + tz, ALWAYS with writes, the
 * pair t->kind / t->fmt at 1x. k[i]: the Z field of the cell's first
 * element; *mixed: the cells whose elements differ. */
static int flat_cells(struct zt *t, u32 n, const float *z, float sz, float tz, u32 cw, u32 ch, u32 *k, u32 *mixed,
                      const char *what)
{
    u32 per = 256 / cw, h = ((n + per - 1) / per) * ch, i, x, y;
    h = (h + 3) & ~3u;
    if (h > 1024) return 2;
    if (targets(t, t->kind, t->fmt, 1, 256, h) || find_layout(t)) return 1;
    viewport(t, sz, tz, tz, tz + sz, G3D_CLIP_SCISSOR);
    g3d_clear_depth(&t->g->bc.pb, 1.0f);
    zstate(t, NV50_3D_DEPTH_TEST_FUNC_ALWAYS, 1);
    for (i = 0; i < n; i++) q_flat(t, (i % per) * cw, (i / per) * ch, (i % per) * cw + cw, (i / per) * ch + ch, z[i]);
    if (read_back(t, 1, what)) return 1;
    *mixed = 0;
    for (i = 0; i < n; i++) {
        u32 x0 = (i % per) * cw, y0 = (i / per) * ch, w0 = t->buf[(size_t)y0 * 256 + x0], diff = 0;
        for (y = y0; y < y0 + ch; y++)
            for (x = x0; x < x0 + cw; x++) diff |= t->buf[(size_t)y * 256 + x] != w0;
        *mixed += diff;
        k[i] = zfield(t, w0);
    }
    return 0;
}

/* n CLEAR_DEPTH values, one scissored 1-pixel clear each */
static int clear_cells(struct zt *t, u32 n, const float *zc, u32 *k, const char *what)
{
    static const float black[4] = { 0, 0, 0, 0 };
    u32 h = ((n + 255) / 256 + 3) & ~3u, i;
    struct pb *p;
    if (h > 1024) return 2;
    if (targets(t, t->kind, t->fmt, 1, 256, h) || find_layout(t)) return 1;
    p = &t->g->bc.pb;
    g3d_clear_depth(p, 1.0f);
    for (i = 0; i < n; i++)
        g3d_clear(p, G3D_CLEAR_DEPTH, black, zc[i], 0, i % 256, i / 256, i % 256 + 1, i / 256 + 1, 256, h);
    if (read_back(t, 1, what)) return 1;
    for (i = 0; i < n; i++) k[i] = zfield(t, t->buf[i]);
    return 0;
}

/* the raw pairs for an offline fit (argument dump=DIR): z, zw, stored */
static void dump(const struct zt *t, const char *name, u32 n, const float *z, const float *zw, const u32 *k)
{
    char path[512];
    FILE *f;
    u32 i;
    if (!t->dump) return;
    snprintf(path, sizeof path, "%s/%s.txt", t->dump, name);
    if (!(f = fopen(path, "w"))) { printf("z24: %s: cannot write\n", path); return; }
    for (i = 0; i < n; i++) fprintf(f, "%08x %08x %u\n", fu(z[i]), fu(zw[i]), k[i]);
    fclose(f);
}

static u32 count_diff(const u32 *a, const u32 *b, u32 n)
{
    u32 i, d = 0;
    for (i = 0; i < n; i++) d += a[i] != b[i];
    return d;
}

static const u32 subv[] = { 0, 1, 2, 1000, 32767, 32768, 65000, 65534, 65535 };
#define NSUBV (sizeof subv / sizeof subv[0])
#define NSUBF 256u                      /* f = -1 + j / 128 */

static int part_store(struct zt *t)
{
    static const u32 rawk[] = { 0, 1, 255, 1000, 32767, 65535, 1048575, 8388608, 16776215 };
    static const u32 gs[3] = { 1, 4, 16 };
    u32 nraw = 9 * 256, i, j, gi, mixed, n, fit;
    float *z = (float *)malloc(sizeof(float) * 262144), *zw = (float *)malloc(sizeof(float) * 262144);
    u32 *k = (u32 *)malloc(sizeof(u32) * 262144), *kd = (u32 *)malloc(sizeof(u32) * 4096);
    struct tally tl;
    char what[128];
    int r = 1, trunc = 0;
    if (!z || !zw || !k || !kd) goto out;
    /* raw: window depth (k + j / 256) / (2^24 - 1) as a float, scale 1 */
    for (i = 0; i < 9; i++)
        for (j = 0; j < 256; j++) z[i * 256 + j] = (float)((rawk[i] + j / 256.0) / N24);
    if (flat_cells(t, nraw, z, 1.0f, 0.0f, 4, 2, k, &mixed, "P3 raw draws")) goto out;
    tally_init(&tl, 0);
    for (i = 0; i < nraw; i++) tally_add(&tl, k[i], z[i], z[i]);
    snprintf(what, sizeof what, "draws at window depth (k + j/256)/(2^24-1), scale 1, 4x2-pixel quads (%u not uniform)",
             mixed);
    fit = tally_print(&tl, what);
    dump(t, "raw-draws", nraw, z, z, k);
    memcpy(kd, k, sizeof(u32) * nraw);
    verdict(t, mixed == 0, "P3 every 4x2 flat quad stores one value (%u of %u differ inside)", mixed, nraw);
    for (i = 0; i < 9; i++) {
        double lo1 = 2, hi0 = -1;
        for (j = 0; j < 256; j++) {
            double x = (double)z[i * 256 + j] * N24, fl = floor(x), fr = x - fl;
            if (k[i * 256 + j] == (u32)fl && fr > hi0) hi0 = fr;
            if (k[i * 256 + j] == (u32)fl + 1 && fr < lo1) lo1 = fr;
        }
        printf("z24: info P3 raw k %8u: stores the integer below for fractions up to %.5f, the one above from %.5f\n",
               rawk[i], hi0, lo1 > 1 ? -1.0 : lo1);
    }
    if (clear_cells(t, nraw, z, k, "P3 raw clears")) goto out;
    tally_init(&tl, 0);
    for (i = 0; i < nraw; i++) tally_add(&tl, k[i], z[i], z[i]);
    tally_print(&tl, "CLEAR_DEPTH (k + j/256)/(2^24-1)");
    dump(t, "raw-clears", nraw, z, z, k);
    i = count_diff(k, kd, nraw);
    verdict(t, i == 0, "P3 CLEAR_DEPTH stores what a draw at the same window depth stores (%u of %u differ)", i, nraw);
    trunc = (fit & 2) && !(fit & 1);

    /* scaled: every v (g = 1), at f = 0, 1/4, 3/4 */
    for (gi = 0; gi < 3; gi++) {
        u32 g = gs[gi], step = g == 1 || t->full ? 1 : 4, f;
        float s = scale_g(g);
        static const double fs[3] = { 0.0, 0.25, 0.75 };
        tally_init(&tl, g);
        for (f = 0; f < 3; f++) {
            n = 0;
            for (i = 0; i <= 65535; i += step) {
                z[n] = (float)((i + fs[f]) / 65535.0);
                if (z[n] > 1.0f) z[n] = 1.0f;
                zw[n] = s * z[n];
                n++;
            }
            snprintf(what, sizeof what, "P3 g=%u f=%.2f", g, fs[f]);
            if (flat_cells(t, n, z, s, 0.0f, 1, 1, k, &mixed, what)) goto out;
            for (i = 0; i < n; i++) tally_add(&tl, k[i], zw[i], z[i]);
            if (f == 0 && g == 1) dump(t, "g1-f0", n, z, zw, k);
        }
        snprintf(what, sizeof what, "draws g=%u (s = %.9g = %08x) at z = (v + f)/65535, f = 0, 1/4, 3/4, v every %u", g, s,
                 fu(s), step);
        fit = tally_print(&tl, what);
        verdict(t, D16_OK(&tl), "P3 g=%u: every draw stores round(65535 g z), but within 1/64 step of an edge (%u of %u "
                "differ)", g, tl.bad[MD_D16], tl.n);
        if (g == 1 && (fit & 2) && !(fit & 1)) trunc = 1;
    }
    /* sub-step sweeps around a few steps */
    for (gi = 0; gi < 3; gi++) {
        u32 g = gs[gi];
        float s = scale_g(g);
        n = 0;
        for (i = 0; i < NSUBV; i++)
            for (j = 0; j < NSUBF; j++) {
                double zz = (subv[i] + (-1.0 + j / 128.0)) / 65535.0;
                z[n] = (float)(zz < 0 ? 0 : zz > 1 ? 1 : zz);
                zw[n] = s * z[n];
                n++;
            }
        snprintf(what, sizeof what, "P3 sub-step g=%u", g);
        if (flat_cells(t, n, z, s, 0.0f, 1, 1, k, &mixed, what)) goto out;
        tally_init(&tl, g);
        for (i = 0; i < n; i++) tally_add(&tl, k[i], zw[i], z[i]);
        snprintf(what, sizeof what, "draws g=%u, z = (v + f)/65535 for f from -1 to 1 in 1/128, v = 0 1 2 1000 32767 "
                 "32768 65000 65534 65535", g);
        fit = tally_print(&tl, what);
        snprintf(what, sizeof what, "substep-g%u", g);
        dump(t, what, n, z, zw, k);
        memcpy(kd, k, sizeof(u32) * n);
        verdict(t, D16_OK(&tl), "P3 g=%u sub-step: round(65535 g z), but within 1/64 step of an edge (%u of %u differ)",
                g, tl.bad[MD_D16], tl.n);
        if (g == 1)
            for (i = 3; i < 5; i++) {
                printf("z24: info P3 g=1 v=%u: the stored value changes at f =", subv[i]);
                for (j = 1; j < NSUBF; j++)
                    if (k[i * NSUBF + j] != k[i * NSUBF + j - 1])
                        printf(" %+.4f (%u->%u)", -1.0 + j / 128.0, k[i * NSUBF + j - 1], k[i * NSUBF + j]);
                printf("\n");
            }
        if (g == 1) {
            /* the clears of the same window depths, and the specials */
            float cz[NSUBV * NSUBF + 8];
            u32 nc = n;
            for (i = 0; i < n; i++) cz[i] = zw[i];
            cz[nc++] = scale_g(1);
            cz[nc++] = scale_g(1) + (float)(0.5 / N24);
            cz[nc++] = scale_g(4);
            cz[nc++] = scale_g(16);
            cz[nc++] = 0.0f;
            cz[nc++] = 1.0f;
            if (clear_cells(t, nc, cz, k, "P3 scaled clears")) goto out;
            tally_init(&tl, 1);
            for (i = 0; i < n; i++) tally_add(&tl, k[i], zw[i], z[i]);
            tally_print(&tl, "CLEAR_DEPTH fl(s z), g=1, the sub-step depths");
            i = count_diff(k, kd, n);
            verdict(t, i == 0, "P3 CLEAR_DEPTH fl(s z) stores what the draw at z stores (%u of %u differ)", i, n);
            printf("z24: info P3 CLEAR_DEPTH s (g=1, %08x) stores %u, s + 0.5/(2^24-1) %u, s (g=4) %u, s (g=16) %u, 0.0 "
                   "%u, 1.0 %u\n", fu(scale_g(1)), k[n], k[n + 1], k[n + 2], k[n + 3], k[n + 4], k[n + 5]);
            verdict(t, k[n] == 65535 && k[n + 2] == 4 * 65535 && k[n + 3] == 16 * 65535,
                    "P3 a clear to the far plane (s) stores 65535 g for g = 1, 4, 16");
        }
    }
    /* the half step for a truncating card */
    if (trunc) {
        float s = scale_g(1), h = (float)(0.5 / N24);
        printf("z24: info P3 the card truncates: g=1 again with VIEWPORT_TRANSLATE_Z + 0.5/(2^24-1)\n");
        n = 0;
        for (i = 0; i <= 65535; i += 3) {
            z[n] = (float)((i + (i % 4) * 0.25) / 65535.0);
            if (z[n] > 1.0f) z[n] = 1.0f;
            zw[n] = s * z[n] + h;
            n++;
        }
        if (flat_cells(t, n, z, s, h, 1, 1, k, &mixed, "P3 half step")) goto out;
        tally_init(&tl, 1);
        for (i = 0; i < n; i++) tally_add(&tl, k[i], zw[i], z[i]);
        fit = tally_print(&tl, "draws g=1 with the half step");
        verdict(t, D16_OK(&tl), "P3 the half step gives round(65535 z) (%u of %u differ)", tl.bad[MD_D16],
                tl.n);
        t->tz0 = h;
    } else
        printf("z24: info P3 the half step is not needed: the card does not truncate\n");
    r = 0;
out:
    free(z);
    free(zw);
    free(k);
    free(kd);
    return r;
}

/* ------------------------------------------------------------ P4: interpolation */

/* A triangle (0,0) (512,0) (0,512) over a 256 x 256 target, its window
 * depth zw0 + (mx x + my y) / (2^24 - 1) at window (x, y) before the
 * vertices are rounded to floats; the stored values against the exact
 * plane through the vertices' window depths at each pixel centre. */
static int interp_case(struct zt *t, const char *what, float sz, double zw0, double mx, double my)
{
    static const double px[3] = { 0, 512, 0 }, py[3] = { 0, 0, 512 };
    struct gpu3d_vertex v[3];
    double zv[3], lo = 1e30, hi = -1e30, maxerr = 0, edge[2] = { 0, 0 }, sum = 0;
    u32 i, x, y, bad[2] = { 0, 0 }, a;
    int best;
    if (targets(t, t->kind, t->fmt, 1, 256, 256) || find_layout(t)) return 1;
    viewport(t, sz, 0.0f, 0.0f, sz, G3D_CLIP_SCISSOR);
    g3d_clear_depth(&t->g->bc.pb, 1.0f);
    zstate(t, NV50_3D_DEPTH_TEST_FUNC_ALWAYS, 1);
    memset(v, 0, sizeof v);
    a = pos_attr(t);
    for (i = 0; i < 3; i++) {
        double want = zw0 + (mx * px[i] + my * py[i]) / N24;
        float za = (float)(want / sz);
        zv[i] = (double)(sz * za);
        vtx(t, &v[i], ndc(px[i]), ndc(py[i]), za);
    }
    gpu3d_draw(t->g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, v, 3, a + 1);
    if (read_back(t, 1, what)) return 1;
    for (y = 0; y < 256; y++)
        for (x = 0; x < 256; x++) {
            double kx = N24 * (zv[0] + (zv[1] - zv[0]) * (x + 0.5) / 512.0 + (zv[2] - zv[0]) * (y + 0.5) / 512.0);
            double fr = kx - floor(kx), e;
            u32 k = zfield(t, t->buf[y * 256 + x]);
            e = (double)k - kx;
            sum += e;
            if (fabs(e) > maxerr) maxerr = fabs(e);
            if (kx < lo) lo = kx;
            if (kx > hi) hi = kx;
            if (k != (u32)floor(kx + 0.5)) {
                bad[0]++;
                if (fabs(fr - 0.5) > edge[0]) edge[0] = fabs(fr - 0.5);
            }
            if (k != (u32)floor(kx)) {
                bad[1]++;
                e = fr < 0.5 ? fr : 1.0 - fr;
                if (e > edge[1]) edge[1] = e;
            }
        }
    best = bad[1] < bad[0];
    printf("z24: info P4 %s: plane k %.0f..%.0f, slope %.4g, %.4g steps a pixel: %u of 65536 pixels differ from %s(plane), "
           "all within %.5f step of an edge; |stored - plane| up to %.4f, mean %+.4f steps\n", what, lo, hi, mx, my,
           bad[best], best ? "floor" : "round", edge[best], maxerr, sum / 65536.0);
    if (sz < 1.0f)                      /* the unscaled cases are the comparison */
        verdict(t, edge[best] <= 1.0 / 64, "P4 %s: every pixel stores the plane rounded, but within 1/64 step of an edge",
            what);
    return 0;
}

static int part_interp(struct zt *t)
{
    static const double ms[4] = { 1.0 / 16, 1, 16, 64 };
    float s = scale_g(1);
    u32 i;
    char what[96];
    for (i = 0; i < 4; i++) {
        snprintf(what, sizeof what, "g=1 near z=0, m=%g", ms[i]);
        if (interp_case(t, what, s, 16.0 / N24, ms[i] / 3, ms[i])) return 1;
        snprintf(what, sizeof what, "g=1 near z=1, m=%g", ms[i]);
        if (interp_case(t, what, s, (65535.0 - 16.0) / N24, -ms[i] / 3, -ms[i])) return 1;
    }
    if (interp_case(t, "g=16 near z=1, m=16", scale_g(16), (16.0 * 65535.0 - 16.0) / N24, -16.0 / 3, -16.0)) return 1;
    if (interp_case(t, "unscaled near window z 0.001, m=1", 1.0f, 0.001, 1.0 / 3, 1.0)) return 1;
    if (interp_case(t, "unscaled near window z 0.5, m=1", 1.0f, 0.5, 1.0 / 3, 1.0)) return 1;
    if (interp_case(t, "unscaled near window z 0.5, m=16", 1.0f, 0.5, 16.0 / 3, 16.0)) return 1;
    return 0;
}

/* ------------------------------------------------------------ P5: polygon offset */

static int part_offset(struct zt *t)
{
    static const float units[] = { 0, 0.125f, -0.125f, 0.25f, -0.25f, 0.5f, -0.5f, 1, -1, 2, -2, 4, -4 };
    static const u32 base[3] = { 1000, 30000, 65000 };
    const u32 nu = sizeof units / sizeof units[0], per = 3 * 128;
    float s = scale_g(1);
    double d[sizeof units / sizeof units[0]][3], c = 0;
    u32 ui, b, j, h = ((nu * per + 255) / 256 + 3) & ~3u, frac_ok = 1, frac_zero = 1;
    if (targets(t, t->kind, t->fmt, 1, 256, h) || find_layout(t)) return 1;
    viewport_s(t, s);
    g3d_clear_depth(&t->g->bc.pb, 1.0f);
    zstate(t, NV50_3D_DEPTH_TEST_FUNC_ALWAYS, 1);
    for (ui = 0; ui < nu; ui++) {
        q_flush(t);
        poffset(t, units[ui], 0.0f);
        for (b = 0; b < 3; b++)
            for (j = 0; j < 128; j++) {
                u32 i = ui * per + b * 128 + j;
                q_flat(t, i % 256, i / 256, i % 256 + 1, i / 256 + 1, (float)((base[b] - 1.0 + j / 64.0) / 65535.0));
            }
    }
    q_flush(t);
    poffset(t, 0.0f, 0.0f);
    if (read_back(t, 1, "P5 units")) return 1;
    for (ui = 0; ui < nu; ui++)
        for (b = 0; b < 3; b++) {
            double sum = 0;
            for (j = 0; j < 128; j++) {
                u32 i = ui * per + b * 128 + j, i0 = b * 128 + j;
                sum += (double)zfield(t, t->buf[i]) - (double)zfield(t, t->buf[i0]);
            }
            d[ui][b] = sum / 128.0;
        }
    for (ui = 1; ui < nu; ui++)
        printf("z24: info P5 UNITS %+6.3f, FACTOR 0: the stored values move by %+.4f %+.4f %+.4f Z24 steps (k near 1000, "
               "30000, 65000; mean over 2 steps in 1/64)\n", units[ui], d[ui][0], d[ui][1], d[ui][2]);
    c = (d[7][0] + d[7][1] + d[7][2] - d[8][0] - d[8][1] - d[8][2]) / 6.0;   /* UNITS +-1 */
    for (ui = 1; ui < 7; ui++)
        for (b = 0; b < 3; b++) {
            if (fabs(d[ui][b] - units[ui] * c) > 1.0 / 32) frac_ok = 0;
            if (fabs(d[ui][b]) > 1.0 / 64) frac_zero = 0;
        }
    printf("z24: info P5 conclusion: one unit moves depth by %.4f Z24 steps; fractional units %s\n", c,
           frac_ok ? "count (added before the conversion)" : frac_zero ? "are lost" : "move it neither by U c nor by 0");
    verdict(t, frac_ok, "P5 UNITS of 1/8, 1/4, 1/2 move the stored values by that fraction of a unit (within 1/32 step)");
    /* the factor's term on a sloped surface */
    {
        static const double slopes[3] = { 1, 4, 16 };
        u32 si, x, y, pass, k2;
        if (targets(t, t->kind, t->fmt, 1, 256, 64) || find_layout(t)) return 1;
        for (si = 0; si < 3; si++)
            for (k2 = 0; k2 < 2; k2++) {
                double mean[2];
                double mx = k2 ? slopes[si] : 0, my = slopes[si];
                for (pass = 0; pass < 2; pass++) {
                    float zc[4];
                    double sum = 0;
                    static const double cx[4] = { 0, 256, 256, 0 }, cy[4] = { 0, 0, 64, 64 };
                    for (x = 0; x < 4; x++) zc[x] = (float)((20000.0 + mx * cx[x] + my * cy[x]) / 65535.0);
                    viewport_s(t, s);
                    g3d_clear_depth(&t->g->bc.pb, 1.0f);
                    zstate(t, NV50_3D_DEPTH_TEST_FUNC_ALWAYS, 1);
                    poffset(t, 0.0f, pass ? 1.0f : 0.0f);
                    q_rect(t, 0, 0, 256, 64, zc, NULL);
                    q_flush(t);
                    poffset(t, 0.0f, 0.0f);
                    if (read_back(t, 1, "P5 factor")) return 1;
                    for (y = 0; y < 64; y++)
                        for (x = 0; x < 256; x++) sum += zfield(t, t->buf[y * 256 + x]);
                    mean[pass] = sum / (256.0 * 64.0);
                }
                printf("z24: info P5 FACTOR 1, UNITS 0, slope %g steps a pixel in y and %g in x: the stored values move by "
                       "%+.3f steps (%.3f times the larger slope)\n", my, mx, mean[1] - mean[0],
                       (mean[1] - mean[0]) / my);
            }
    }
    return 0;
}

/* ------------------------------------------------------------ P6: the lean */

#define LW 1024u
#define LH 768u

struct surf { const char *name; float za, bx, by; };

/* the surface's corners: x at 0 and LW, y at -1/512 and LH + 1/512 (on the
 * 1/256-pixel grid's rounding points, where 1 ulp of NDC y moves a vertex
 * across one) */
static void lean_corners(const struct surf *sf, float dz, int nulp, int yulp, float zc[4], float ny[4])
{
    static const double cx[4] = { 0, LW, LW, 0 }, cy[4] = { -1.0 / 512, -1.0 / 512, LH + 1.0 / 512, LH + 1.0 / 512 };
    u32 i;
    int n;
    for (i = 0; i < 4; i++) {
        zc[i] = sf->za + sf->bx * (float)cx[i] + sf->by * (float)cy[i] + dz;
        for (n = 0; n < nulp; n++) zc[i] = nextafterf(zc[i], 2.0f);
        ny[i] = ndc(cy[i]);
        if (yulp > 0) ny[i] = nextafterf(ny[i], 2.0f);
        if (yulp < 0) ny[i] = nextafterf(ny[i], -2.0f);
    }
}

static int part_lean(struct zt *t)
{
    static const struct surf surfs[2] = {
        { "steep (z 0.90 to 0.99 down the screen, 7.7 steps a pixel)", 0.90f, 0.002f / LW, 0.09f / LH },
        { "gentle (z 0.95 to 0.952, 0.17 steps a pixel)", 0.95f, 0.0005f / LW, 0.002f / LH },
    };
    static const u32 gs[3] = { 1, 4, 16 };
    static const float us[4] = { 0, 0.125f, 0.25f, 0.5f };
    static const char *const uname[4] = { "0  ", "1/8", "1/4", "1/2" };
    enum { V_Z1, V_Z12, V_ZY_DOWN, V_ZY_UP, V_EQ, V_BEHIND1, V_BEHIND2, V_COUNT };
    static const float black[4] = { 0, 0, 0, 0 };
    u32 gi, si, ui, vi, x, y, cnt[V_COUNT], total = LW * LH;
    if (targets(t, t->kind, t->fmt, 1, LW, LH) || find_layout(t)) return 1;
    for (gi = 0; gi < 3; gi++)
        for (si = 0; si < 2; si++) {
            float s = scale_g(gs[gi]), zc[4], ny[4];
            /* pass 1: depth only */
            viewport_s(t, s);
            gpu3d_clear(t->g, black);
            g3d_clear_depth(&t->g->bc.pb, 1.0f);
            cmask(t, 0);
            zstate(t, NV50_3D_DEPTH_TEST_FUNC_ALWAYS, 1);
            lean_corners(&surfs[si], 0.0f, 0, 0, zc, ny);
            q_rect(t, 0, 0, LW, 0, zc, ny);
            q_flush(t);
            for (ui = 0; ui < 4; ui++) {
                float tz = t->tz0 - (float)(us[ui] * gs[gi] / N24);
                for (vi = 0; vi < V_COUNT; vi++) {
                    if (vi == V_EQ && ui) { cnt[vi] = 0; continue; }
                    cmask(t, 1);
                    gpu3d_clear(t->g, black);
                    viewport(t, s, tz, t->tz0, t->tz0 + s, G3D_CLIP_SCISSOR);
                    zstate(t, vi == V_EQ ? NV50_3D_DEPTH_TEST_FUNC_EQUAL : NV50_3D_DEPTH_TEST_FUNC_LEQUAL, 0);
                    lean_corners(&surfs[si], vi == V_BEHIND1 ? (float)(1.0 / 65535) : vi == V_BEHIND2 ? (float)(2.0 / 65535)
                                                                                                        : 0.0f,
                                 vi == V_Z12 ? 12 : vi <= V_EQ ? 1 : 0, vi == V_ZY_DOWN ? 1 : vi == V_ZY_UP ? -1 : 0, zc,
                                 ny);
                    q_rect(t, 0, 0, LW, 0, zc, ny);
                    if (read_back(t, 0, "P6 pass 2")) return 1;
                    cnt[vi] = 0;
                    for (y = 0; y < LH; y++)
                        for (x = 0; x < LW; x++) cnt[vi] += is_green(t->buf[y * LW + x]);
                    if (vi < V_BEHIND1) cnt[vi] = total - cnt[vi];      /* failing pixels */
                }
                printf("z24: info P6 g=%-2u u=%s %-6.6s: fail z+1ulp %6u, z+12ulp %6u, z+1ulp y down %6u, y up %6u",
                       gs[gi], uname[ui], surfs[si].name, cnt[V_Z1], cnt[V_Z12], cnt[V_ZY_DOWN], cnt[V_ZY_UP]);
                if (ui == 0) printf(", EQUAL z+1ulp %6u", cnt[V_EQ]);
                printf("; shown 1 step behind %6u, 2 steps %6u (of %u)\n", cnt[V_BEHIND1], cnt[V_BEHIND2], total);
                if (ui)
                    verdict(t, !cnt[V_Z1] && !cnt[V_Z12] && !cnt[V_ZY_DOWN] && !cnt[V_ZY_UP] && !cnt[V_BEHIND2],
                            "P6 g=%u u=%s %.6s: the second pass 1 to 12 ulp behind passes everywhere, 2 steps behind it "
                            "stays hidden", gs[gi], uname[ui], surfs[si].name);
            }
            cmask(t, 1);
        }
    zstate(t, NV50_3D_DEPTH_TEST_FUNC_ALWAYS, 1);
    printf("z24: info P6 surfaces: %s; %s\n", surfs[0].name, surfs[1].name);
    return 0;
}

/* ------------------------------------------------------------ P7: depth range and clamp */

static int part_range(struct zt *t)
{
    static const float black[4] = { 0, 0, 0, 0 };
    float s = scale_g(1), t0 = (float)(100.0 / N24);
    static const double za[3] = { 500, 1500, 3000 };
    static const float zb[3] = { -0.0005f, 0.5f, 1.0005f };
    u32 clamp, i;
    if (targets(t, t->kind, t->fmt, 1, 64, 64) || find_layout(t)) return 1;
    for (clamp = 0; clamp < 3; clamp++) {
        /* 2: Mesa's depth clamp (nv50_state.c, depth_clip_near off) adds UNK12_UNK1 */
        u32 clip = G3D_CLIP_SCISSOR | (clamp ? NV50_3D_VIEW_VOLUME_CLIP_CTRL_DEPTH_CLAMP_NEAR |
                                                   NV50_3D_VIEW_VOLUME_CLIP_CTRL_DEPTH_CLAMP_FAR : 0) |
                   (clamp == 2 ? NV50_3D_VIEW_VOLUME_CLIP_CTRL_UNK12_UNK1 : 0);
        u32 k[6], gr[6];
        gpu3d_clear(t->g, black);
        g3d_clear_depth(&t->g->bc.pb, 1.0f);
        zstate(t, NV50_3D_DEPTH_TEST_FUNC_ALWAYS, 1);
        /* a: scale s, DEPTH_RANGE [1000, 2000] steps, quads at 500, 1500, 3000 steps (inside the clip volume) */
        viewport(t, s, 0.0f, (float)(1000.0 / N24), (float)(2000.0 / N24), clip);
        for (i = 0; i < 3; i++) q_flat(t, i * 16, 0, i * 16 + 16, 16, (float)(za[i] / 65535.0));
        q_flush(t);
        /* b: scale s, translate 100 steps, DEPTH_RANGE [100, 100 + 65535] steps, z = -0.0005, 0.5, 1.0005 */
        viewport(t, s, t0, t0, t0 + s, clip);
        for (i = 0; i < 3; i++) q_flat(t, i * 16, 32, i * 16 + 16, 48, zb[i]);
        if (read_back(t, 1, "P7 depth")) return 1;
        for (i = 0; i < 3; i++) {
            k[i] = zfield(t, t->buf[8 * 64 + i * 16 + 8]);
            k[3 + i] = zfield(t, t->buf[40 * 64 + i * 16 + 8]);
        }
        if (read_back(t, 0, "P7 colour")) return 1;
        for (i = 0; i < 3; i++) {
            gr[i] = is_green(t->buf[8 * 64 + i * 16 + 8]);
            gr[3 + i] = is_green(t->buf[40 * 64 + i * 16 + 8]);
        }
        printf("z24: info P7 clip ctrl %04x, DEPTH_RANGE [1000, 2000] steps: z at 500 stores %u%s, at 1500 %u%s, at 3000 "
               "%u%s\n", clip, k[0], gr[0] ? "" : " (not drawn)", k[1], gr[1] ? "" : " (not drawn)", k[2],
               gr[2] ? "" : " (not drawn)");
        printf("z24: info P7 clip ctrl %04x, translate 100 steps, DEPTH_RANGE [100, 65635] steps: z -0.0005 stores %u%s "
               "(unclamped 67, clamped 100), 0.5 %u%s, 1.0005 %u%s (unclamped 65668, clamped 65635)\n", clip, k[3],
               gr[3] ? "" : " (not drawn)", k[4], gr[4] ? "" : " (not drawn)", k[5], gr[5] ? "" : " (not drawn)");
    }
    return 0;
}

/* ------------------------------------------------------------ P8: fill rate */

#define FW 1024u
#define FH 768u
#define FQUADS 64u

/* the fence's wait alone is timed; the fault check follows it */
static int timed_kick(struct zt *t, u64 *us)
{
    u64 t0 = os_time_us();
    int nofence = gpu3d_finish(t->g, 5000) != 0;
    *us = os_time_us() - t0;
    if (*us == 0) *us = 1;
    return faults(t, "P8 batch", nofence);
}

static int fill_case(struct zt *t, const char *what, u32 kind, u32 fmt, u32 samples, u32 depth_out, float sz)
{
    static const float grey[4] = { 0.25f, 0.25f, 0.25f, 1 };
    u32 order, r, i;
    if (targets(t, kind, fmt, samples, FW, FH) || programs(t, depth_out)) return 1;
    viewport(t, sz, 0.0f, 0.0f, sz, G3D_CLIP_SCISSOR);
    for (order = 0; order < 2; order++) {
        u64 us[RUNS], best = ~0ull, worst = 0;
        for (r = 0; r <= RUNS; r++) {
            g3d_clear(&t->g->bc.pb, G3D_CLEAR_COLOR | G3D_CLEAR_DEPTH, grey, 1.0f, 0, 0, 0, FW, FH, FW, FH);
            zstate(t, NV50_3D_DEPTH_TEST_FUNC_LESS, 1);
            if (finish(t, "P8 clear")) return 1;
            pb_space(&t->g->bc.pb, FQUADS * 4 * 8 + 64);
            for (i = 0; i < (r ? FQUADS : 4); i++)
                q_flat(t, 0, 0, FW, FH, order ? 0.27f + i * 0.01f : 0.9f - i * 0.01f);
            q_flush(t);
            if (r == 0) {
                if (finish(t, "P8 warm-up")) return 1;
            } else {
                if (timed_kick(t, &us[r - 1])) return 1;
                if (us[r - 1] < best) best = us[r - 1];
                if (us[r - 1] > worst) worst = us[r - 1];
            }
        }
        printf("z24: info P8 %ux %-40s %-13s %8.1f Mpixel/s (%u quads %ux%u; %.2f ms, slowest %.2f ms)\n", samples, what,
               order ? "front to back" : "back to front", (double)FQUADS * FW * FH / (double)best, FQUADS, FW, FH,
               best / 1e3, worst / 1e3);
    }
    zstate(t, NV50_3D_DEPTH_TEST_FUNC_ALWAYS, 1);
    return programs(t, 0);
}

static int part_fill(struct zt *t)
{
    static const u32 levels[2] = { 1, 4 };
    u32 l;
    char what[64];
    for (l = 0; l < 2; l++) {
        u32 ms = ms_log(levels[l]);
        snprintf(what, sizeof what, "Z24 kind %02x format %02x, scale s", t->kind + ms, t->fmt);
        if (fill_case(t, what, t->kind + ms, t->fmt, levels[l], 0, scale_g(1))) return 1;
        snprintf(what, sizeof what, "Z32_FLOAT kind %02x", 0x40 + ms);
        if (fill_case(t, what, 0x40 + ms, FMT_Z32F, levels[l], 0, 1.0f)) return 1;
        snprintf(what, sizeof what, "Z32_FLOAT kind %02x, depth from the program", 0x40 + ms);
        if (fill_case(t, what, 0x40 + ms, FMT_Z32F, levels[l], 1, 1.0f)) return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ the runner */

int gpu_z24(struct gpu3d *g, int argc, char **argv)
{
    static const char *const names[] = { "reg", "kinds", "store", "interp", "offset", "lean", "range", "fill" };
    const u32 nparts = sizeof names / sizeof names[0];
    static const char vs[] = "vs_1_1\n dcl_position v0\n def c0, 0, 1, 0, 1\n mov oPos, v0\n mov oD0, c0\n";
    static const char ps[] = "ps_1_1\n mov r0, v0\n";
    /* depth from the program: texdepth's r5.r / r5.g = z / 1 (ps_1_4) */
    static const char vsd[] = "vs_1_1\n dcl_position v0\n def c0, 0, 1, 0, 1\n mov oPos, v0\n mov oD0, c0\n"
                              " mov oT0, v0.zwzw\n";
    static const char psd[] = "ps_1_4\n texcrd r5.rgb, t0.xyz\n phase\n texdepth r5\n mov r0, v0\n";
    struct zt *t = (struct zt *)calloc(1, sizeof *t);
    struct sh_diag d;
    u32 want = 0, p, i;
    int r = 0;
    if (!t) return 1;
    setvbuf(stdout, NULL, _IOLBF, 0);       /* a hang leaves every line before it on disk */
    t->g = g;
    t->c = g->core;
    t->kind = 0x20;
    t->fmt = NV_G80_ZETA_FORMAT_Z24_X8_UNORM;
    t->prog = 2;
    for (i = 1; i < (u32)argc; i++) {
        if (!strncmp(argv[i], "kind=", 5)) { t->kind = (u32)strtoul(argv[i] + 5, NULL, 0); t->given = 1; continue; }
        if (!strncmp(argv[i], "fmt=", 4)) { t->fmt = (u32)strtoul(argv[i] + 4, NULL, 0); t->given = 1; continue; }
        if (!strcmp(argv[i], "full")) { t->full = 1; continue; }
        if (!strcmp(argv[i], "mismatch")) { t->mismatch = 1; continue; }
        if (!strncmp(argv[i], "dump=", 5)) { t->dump = argv[i] + 5; continue; }
        for (p = 0; p < nparts && strcmp(argv[i], names[p]); p++) {}
        if (p == nparts) {
            printf("z24: unknown argument %s (reg kinds store interp offset lean range fill, kind=0x.., fmt=0x.., full, "
                   "mismatch, dump=DIR)\n",
                   argv[i]);
            free(t);
            return 2;
        }
        want |= 1u << p;
    }
    if (!want) want = (1u << nparts) - 1;
    if (compile(vs, &t->vp) || compile(ps, &t->fp) || compile(vsd, &t->vpd) || compile(psd, &t->fpd)) { r = 1; goto out; }
    if (sh_nv50_link(&t->vp, &t->fp, &t->lk, &d) || sh_nv50_link(&t->vpd, &t->fpd, &t->lkd, &d)) {
        printf("z24: link: %s\n", d.msg);
        r = 1;
        goto out;
    }
    t->apos = attr_of(&t->vp, IR_SEM_POSITION);
    t->apos_d = attr_of(&t->vpd, IR_SEM_POSITION);
    if (t->apos < 0 || t->apos_d < 0) { printf("z24: no position input\n"); r = 1; goto out; }
    {
        struct nv50_bo_alloc_in in;
        struct nv50_bo_alloc_out out;
        memset(&in, 0, sizeof in);
        in.size = SYS_BYTES;
        in.align = 0x10000;
        in.domain = NV50_BO_DOMAIN_SYSMEM;
        in.layout = NV50_BO_LAYOUT_PITCH;
        in.flags = NV50_BO_FLAG_CPU_MAP | NV50_BO_FLAG_CONTIG;
        if (nv50_bo_alloc(t->c, &in, 0, &out) != NV50_OK || !(t->sys = nv50_bo_lookup(t->c, out.handle)) || !t->sys->cpu) {
            printf("z24: read-back buffer: allocation FAILED\n");
            t->sys = NULL;
            r = 1;
            goto out;
        }
    }
    t->buf = (u32 *)malloc(SYS_BYTES);
    t->vb = (struct gpu3d_vertex *)calloc(4 * VB_QUADS, sizeof *t->vb);
    if (!t->buf || !t->vb) { r = 1; goto out; }
    t->vm_mark = t->c->vm_faults;
    t->gr_mark = t->c->gr_intrs;
    printf("z24: programs: %u + %u instructions (user constants %u + %u vec4, aux %u + %u), with depth output %u + %u "
           "(%u + %u, %u + %u)\n", t->vp.nv50.instructions, t->fp.nv50.instructions, t->vp.nv50.user_cb_vec4,
           t->fp.nv50.user_cb_vec4, t->vp.nv50.aux_count, t->fp.nv50.aux_count, t->vpd.nv50.instructions,
           t->fpd.nv50.instructions, t->vpd.nv50.user_cb_vec4, t->fpd.nv50.user_cb_vec4, t->vpd.nv50.aux_count,
           t->fpd.nv50.aux_count);
    for (p = 0; p < nparts && !r; p++) {
        u64 t0 = os_time_us();
        if (!(want & (1u << p))) continue;
        printf("z24: == %s\n", names[p]);
        switch (p) {
        case 0: part_reg(t); break;
        case 1:
            if (part_kinds(t)) {
                printf("z24: no Z24 pair draws: the parts after kinds are skipped\n");
                want &= 3;
            }
            break;
        case 2: r = part_store(t); break;
        case 3: r = part_interp(t); break;
        case 4: r = part_offset(t); break;
        case 5: r = part_lean(t); break;
        case 6: r = part_range(t); break;
        case 7: r = part_fill(t); break;
        }
        if (r) printf("z24: FAIL %s stopped (a fault or no fence, above)\n", names[p]);
        printf("z24: %s took %.1f s\n", names[p], (double)(os_time_us() - t0) / 1e6);
    }
out:
    if (t->sys) nv50_bo_free(t->c, t->sys->handle, 0, 0);
    sh_program_free(&t->vp);
    sh_program_free(&t->fp);
    sh_program_free(&t->vpd);
    sh_program_free(&t->fpd);
    free(t->buf);
    free(t->vb);
    printf("z24: %s (%u judged line(s) failed%s)\n", r || t->fails ? "FAILED" : "done", t->fails,
           r ? ", and a part stopped" : "");
    r = r || t->fails;
    free(t);
    return r;
}
