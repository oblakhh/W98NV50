/*
 * fake.c - see fake.h.
 */
#include "fake.h"
#include "pb.h"
#include "nv50_classes.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_m2mf.h"
#include "hw/nv50_defs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RING_WORDS (1u << 18)           /* 1 MiB, as the ICD's channel (4.3) */
#define IB_N 2048u
#define RING_GPU  0x10000000ull
#define IB_GPU    0x20000000ull
#define FENCE_GPU 0x30000000ull

static u32 ring[RING_WORDS], ib[IB_N * 2], ctrl[0x2000 / 4], fence_page[1024];
static struct pb pb;

struct fbo { gpu_addr gpu; u64 size; u8 *cpu; u32 handle; u32 kind; };
static struct fbo bos[4096];
static u32 nbos, next_handle;
static gpu_addr next_va;

void *fake_cpu(struct fake *f, gpu_addr a)
{
    u32 i;
    (void)f;
    for (i = 0; i < nbos; i++)
        if (bos[i].cpu && a >= bos[i].gpu && a < bos[i].gpu + bos[i].size) return bos[i].cpu + (a - bos[i].gpu);
    return NULL;
}

/* ------------------------------------------------------------ the models */

static u32 bpp_of(u32 fmt)
{
    return fmt == NV_G80_SURFACE_FORMAT_B5G6R5_UNORM ? 2 : fmt == NV_G80_SURFACE_FORMAT_R8_UNORM ? 1 : 4;
}

/* byte offset of (x, y) in a surface: pitch-linear, or block-linear with
 * blocks of one GOB (64 B x 4 rows, linear inside) across and 1 << th
 * GOBs down, row-major (docs/hw/3d.md "Layout and storage types"; Mesa's
 * tile_mode th << 4; gpu3d.c surf_off for th 0) */
static u64 surf_off(int tiled, u32 pitch, u32 bpp, u32 x, u32 y, u32 th)
{
    u32 bh = 4u << th, xb = x * bpp;
    if (!tiled) return (u64)y * pitch + xb;
    return ((u64)(y / bh) * (pitch / 64) + xb / 64) * (256u << th) + ((y % bh) / 4) * 256 + (y % 4) * 64 + xb % 64;
}

u64 fake_surf_off(u32 pitch, u32 bpp, u32 tile_mode, u32 x, u32 y)
{
    return surf_off(1, pitch, bpp, x, y, (tile_mode >> 4) & 15);
}

static u32 unorm(u32 bits_f, u32 n)
{
    float f;
    memcpy(&f, &bits_f, 4);
    if (!(f > 0.0f)) return 0;
    if (f > 1.0f) f = 1.0f;
    return (u32)(f * (float)n + 0.5f);
}

static void do_clear(struct fake *f, u32 mode)
{
    const u32 *m = f->last[NV50_SUBCH_3D];
    gpu_addr rt = (u64)m[NV50_3D_RT_ADDRESS_HIGH(0) / 4] << 32 | m[NV50_3D_RT_ADDRESS_HIGH(0) / 4 + 1];
    u32 fmt = m[NV50_3D_RT_FORMAT(0) / 4], bpp = bpp_of(fmt), w = m[NV50_3D_RT_HORIZ(0) / 4] & 0x0fffffff;
    u32 sh = m[NV50_3D_SCREEN_SCISSOR_HORIZ / 4], sv = m[NV50_3D_SCREEN_SCISSOR_VERT / 4];
    u32 x0 = sh & 0xffff, x1 = x0 + (sh >> 16), y0 = sv & 0xffff, y1 = y0 + (sv >> 16), x, y;
    u32 pitch = (w * bpp + 63) & ~63u;
    u8 *base = (u8 *)fake_cpu(f, rt);
    const u32 *cc = &m[NV50_3D_CLEAR_COLOR(0) / 4];
    if (!base || !(mode & 0x3c)) return;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            u8 *p = base + surf_off(1, pitch, bpp, x, y, 0);
            if (bpp == 4) {             /* B, G, R, A */
                if (mode & NV50_3D_CLEAR_BUFFERS_B) p[0] = (u8)unorm(cc[2], 255);
                if (mode & NV50_3D_CLEAR_BUFFERS_G) p[1] = (u8)unorm(cc[1], 255);
                if (mode & NV50_3D_CLEAR_BUFFERS_R) p[2] = (u8)unorm(cc[0], 255);
                if (mode & NV50_3D_CLEAR_BUFFERS_A) p[3] = (u8)unorm(cc[3], 255);
            } else {
                u32 v = (u32)p[0] | (u32)p[1] << 8;
                if (mode & NV50_3D_CLEAR_BUFFERS_R) v = (v & 0x07ff) | unorm(cc[0], 31) << 11;
                if (mode & NV50_3D_CLEAR_BUFFERS_G) v = (v & 0xf81f) | unorm(cc[1], 63) << 5;
                if (mode & NV50_3D_CLEAR_BUFFERS_B) v = (v & 0xffe0) | unorm(cc[2], 31);
                p[0] = (u8)v;
                p[1] = (u8)(v >> 8);
            }
        }
}

/* the depth/stencil part of CLEAR_BUFFERS: Z32_S8_X24_FLOAT elements of 8
 * bytes, the depth float in the first four, the stencil in the fifth (as
 * gl/fb.c reads them; docs/hw/3d.md), block-linear tile mode 0 */
static void do_clear_zs(struct fake *f, u32 mode)
{
    const u32 *m = f->last[NV50_SUBCH_3D];
    gpu_addr za = (u64)m[NV50_3D_ZETA_ADDRESS_HIGH / 4] << 32 | m[NV50_3D_ZETA_ADDRESS_LOW / 4];
    u32 w = m[NV50_3D_ZETA_HORIZ / 4], pitch = (w * 8 + 63) & ~63u;
    u32 sh = m[NV50_3D_SCREEN_SCISSOR_HORIZ / 4], sv = m[NV50_3D_SCREEN_SCISSOR_VERT / 4];
    u32 x0 = sh & 0xffff, x1 = x0 + (sh >> 16), y0 = sv & 0xffff, y1 = y0 + (sv >> 16), x, y;
    u8 *base = (u8 *)fake_cpu(f, za);
    if (!base || !m[NV50_3D_ZETA_ENABLE / 4] || !(mode & (NV50_3D_CLEAR_BUFFERS_Z | NV50_3D_CLEAR_BUFFERS_S))) return;
    if (m[NV50_3D_ZETA_FORMAT / 4] != NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT) {
        f->bad_blits++;
        return;
    }
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            u8 *p = base + surf_off(1, pitch, 8, x, y, 0);
            if (mode & NV50_3D_CLEAR_BUFFERS_Z) memcpy(p, &m[NV50_3D_CLEAR_DEPTH / 4], 4);
            if (mode & NV50_3D_CLEAR_BUFFERS_S) p[4] = (u8)m[NV50_3D_CLEAR_STENCIL / 4];
        }
}

/* M2MF (pb_nv50_m2mf_rows/_out): LINE_COUNT lines of LINE_LENGTH_IN bytes,
 * each side pitch-linear or block-linear (tile mode 0..5 of 4-row GOBs),
 * the block-linear side from its POSITION (x in bytes) */
static void do_m2mf(struct fake *f)
{
    const u32 *m = f->last[NV50_SUBCH_M2MF];
    gpu_addr src = (u64)m[NV50_M2MF_OFFSET_IN_HIGH / 4] << 32 | m[NV50_M2MF_OFFSET_IN / 4];
    gpu_addr dst = (u64)m[NV50_M2MF_OFFSET_OUT_HIGH / 4] << 32 | m[NV50_M2MF_OFFSET_OUT / 4];
    int slin = m[NV50_M2MF_LAYOUT_IN / 4] != 0, dlin = m[NV50_M2MF_LAYOUT_OUT / 4] != 0;
    u32 len = m[NV50_M2MF_LINE_LENGTH_IN / 4], n = m[NV50_M2MF_LINE_COUNT / 4], l, b;
    u32 spos = m[NV50_M2MF_BLOCKLINEAR_POSITION_IN / 4], dpos = m[NV50_M2MF_BLOCKLINEAR_POSITION_OUT / 4];
    u32 sp = slin ? m[NV50_M2MF_PITCH_IN / 4] : (m[NV50_M2MF_BLOCKLINEAR_PITCH_IN / 4] + 63) & ~63u;
    u32 dp = dlin ? m[NV50_M2MF_PITCH_OUT / 4] : (m[NV50_M2MF_BLOCKLINEAR_PITCH_OUT / 4] + 63) & ~63u;
    u32 sth = (m[NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN / 4] >> 4) & 15, dth = (m[NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT / 4] >> 4) & 15;
    u8 *s = (u8 *)fake_cpu(f, src), *d = (u8 *)fake_cpu(f, dst);
    if (!s || !d) {
        f->bad_blits++;
        return;
    }
    for (l = 0; l < n; l++)
        for (b = 0; b < len; b++) {
            u64 so = slin ? (u64)l * sp + b : surf_off(1, sp, 1, (spos & 0xffff) + b, (spos >> 16) + l, sth);
            u64 dof = dlin ? (u64)l * dp + b : surf_off(1, dp, 1, (dpos & 0xffff) + b, (dpos >> 16) + l, dth);
            d[dof] = s[so];
        }
    f->m2mf++;
}

static void do_blit(struct fake *f)
{
    const u32 *m = f->last[NV50_SUBCH_2D];
    gpu_addr dst = (u64)m[NV50_2D_DST_ADDRESS_HIGH / 4] << 32 | m[NV50_2D_DST_ADDRESS_LOW / 4];
    gpu_addr src = (u64)m[NV50_2D_SRC_ADDRESS_HIGH / 4] << 32 | m[NV50_2D_SRC_ADDRESS_LOW / 4];
    int dlin = m[NV50_2D_DST_LINEAR / 4] != 0, slin = m[NV50_2D_SRC_LINEAR / 4] != 0;
    u32 bpp = bpp_of(m[NV50_2D_DST_FORMAT / 4]);
    u32 dpitch = dlin ? m[NV50_2D_DST_PITCH / 4] : (m[NV50_2D_DST_WIDTH / 4] * bpp + 63) & ~63u;
    u32 spitch = slin ? m[NV50_2D_SRC_PITCH / 4] : (m[NV50_2D_SRC_WIDTH / 4] * bpp + 63) & ~63u;
    u32 dx = m[NV50_2D_BLIT_DST_X / 4], dy = m[NV50_2D_BLIT_DST_Y / 4];
    u32 w = m[NV50_2D_BLIT_DST_W / 4], h = m[NV50_2D_BLIT_DST_H / 4];
    u32 sx = m[NV50_2D_BLIT_SRC_X_INT / 4], sy = m[NV50_2D_BLIT_SRC_Y_INT / 4], x, y;
    u32 dth = (m[NV50_2D_DST_BLOCK_DIMENSIONS / 4] & NV50_2D_DST_BLOCK_DIMENSIONS_HEIGHT__MASK) >> 4;
    u32 sth = (m[NV50_2D_SRC_BLOCK_DIMENSIONS / 4] & NV50_2D_DST_BLOCK_DIMENSIONS_HEIGHT__MASK) >> 4;
    u8 *d = (u8 *)fake_cpu(f, dst), *s = (u8 *)fake_cpu(f, src);
    if (dlin) dth = 0;
    if (slin) sth = 0;
    if (!d || !s || m[NV50_2D_SRC_FORMAT / 4] != m[NV50_2D_DST_FORMAT / 4]) {
        f->bad_blits++;
        return;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            memcpy(d + surf_off(!dlin, dpitch, bpp, dx + x, dy + y, dth), s + surf_off(!slin, spitch, bpp, sx + x, sy + y, sth),
                   bpp);
    f->blits++;
}

/* ------------------------------------------------------------ the vertex fetch */

static void draw_index(struct fake *f, u32 idx)
{
    struct fake_draw *d = &f->draw;
    if (d->n == d->cap) {
        u32 cap = d->cap ? d->cap * 2 : 1024;
        u32 *ni = (u32 *)realloc(d->index, cap * sizeof *ni);
        float (*na)[16][4];
        if (!ni) return;
        d->index = ni;
        na = (float (*)[16][4])realloc(d->attr, cap * sizeof *na);
        if (!na) return;
        d->attr = na;
        d->cap = cap;
    }
    d->index[d->n++] = idx;
}

static float f32_of(u32 v)
{
    float x;
    memcpy(&x, &v, 4);
    return x;
}

/* attribute a of vertex idx as the bound arrays deliver it */
static void fetch_attr(struct fake *f, u32 a, u32 idx, float o[4])
{
    const u32 *m = f->last[NV50_SUBCH_3D];
    u32 at = m[NV50_3D_VERTEX_ARRAY_ATTRIB(a) / 4], b, fe, stride, ncomp, csize, k;
    u32 fmt = at & NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT__MASK, type = at & NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE__MASK;
    u64 start, limit, addr;
    const u8 *p;
    o[0] = o[1] = o[2] = 0.0f;
    o[3] = 1.0f;
    if (at & NV50_3D_VERTEX_ARRAY_ATTRIB_CONST) {
        for (k = 0; k < 4; k++) o[k] = f32_of(m[NV50_3D_VTX_ATTR_4F_X(a) / 4 + k]);
        return;
    }
    b = at & NV50_3D_VERTEX_ARRAY_ATTRIB_BUFFER__MASK;
    fe = m[NV50_3D_VERTEX_ARRAY_FETCH(b) / 4];
    if (!(fe & NV50_3D_VERTEX_ARRAY_FETCH_ENABLE)) {
        f->draw.off++;
        return;
    }
    stride = fe & NV50_3D_VERTEX_ARRAY_FETCH_STRIDE__MASK;
    start = (u64)m[NV50_3D_VERTEX_ARRAY_START_HIGH(b) / 4] << 32 | m[NV50_3D_VERTEX_ARRAY_START_LOW(b) / 4];
    limit = (u64)m[NV50_3D_VERTEX_ARRAY_LIMIT_HIGH(b) / 4] << 32 | m[NV50_3D_VERTEX_ARRAY_LIMIT_LOW(b) / 4];
    switch (fmt) {
    case NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32_32: ncomp = 4; csize = 4; break;
    case NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32: ncomp = 3; csize = 4; break;
    case NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32: ncomp = 2; csize = 4; break;
    case NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32: ncomp = 1; csize = 4; break;
    case NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8_8: ncomp = 4; csize = 1; break;
    default: f->draw.badfmt++; return;
    }
    if ((csize == 4 && type != NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT) ||
        (csize == 1 && type != NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_UNORM)) {
        f->draw.badfmt++;
        return;
    }
    addr = start + (u64)idx * stride + ((at & NV50_3D_VERTEX_ARRAY_ATTRIB_OFFSET__MASK) >> NV50_3D_VERTEX_ARRAY_ATTRIB_OFFSET__SHIFT);
    if (addr + ncomp * csize - 1 > limit || !(p = (const u8 *)fake_cpu(f, addr)) || !fake_cpu(f, addr + ncomp * csize - 1)) {
        f->draw.oob++;
        o[0] = o[1] = o[2] = o[3] = 0.0f;
        return;
    }
    for (k = 0; k < ncomp; k++) {
        if (csize == 4) {
            u32 v;
            memcpy(&v, p + 4 * k, 4);
            o[k] = f32_of(v);
        } else {
            o[k] = p[k] / 255.0f;
        }
    }
}

static void draw_end(struct fake *f)
{
    struct fake_draw *d = &f->draw;
    u32 i, a;
    for (i = 0; i < d->n; i++)
        for (a = 0; a < 16; a++) fetch_attr(f, a, d->index[i], d->attr[i][a]);
    d->draws++;
}

/* ------------------------------------------------------------ the decoder */

static void record(struct fake *f, u32 subc, u32 mthd, u32 val)
{
    if (mthd >= 0x2000) return;
    f->last[subc][mthd / 4] = val;
    if (f->nlog == f->caplog) {
        u32 cap = f->caplog ? f->caplog * 2 : 65536;
        struct fake_rec *n = (struct fake_rec *)realloc(f->log, cap * sizeof *n);
        if (!n) return;
        f->log = n;
        f->caplog = cap;
    }
    f->log[f->nlog].subc = (u8)subc;
    f->log[f->nlog].mthd = (u16)mthd;
    f->log[f->nlog].val = val;
    f->nlog++;
    if (subc == NV50_SUBCH_3D && mthd == NV50_3D_CLEAR_BUFFERS) {
        do_clear(f, val);
        do_clear_zs(f, val);
    }
    if (subc == NV50_SUBCH_M2MF && mthd == NV50_M2MF_BUF_NOTIFY) do_m2mf(f);
    if (subc == NV50_SUBCH_2D && mthd == NV50_2D_BLIT_SRC_Y_INT) do_blit(f);
    if (subc == NV50_SUBCH_3D) {
        u32 k;
        switch (mthd) {
        case NV50_3D_VERTEX_BEGIN_GL:
            f->in_draw = 1;
            f->draw.prim = val;
            f->draw.n = 0;
            f->draw.oob = f->draw.off = f->draw.badfmt = 0;
            break;
        case NV50_3D_VB_ELEMENT_U32:
            if (f->in_draw) draw_index(f, val);
            break;
        case NV50_3D_VB_ELEMENT_U16:
            if (f->in_draw) {
                draw_index(f, val & 0xffffu);
                draw_index(f, val >> 16);
            }
            break;
        case NV50_3D_VERTEX_BUFFER_COUNT:
            if (f->in_draw)
                for (k = 0; k < val; k++) draw_index(f, f->last[NV50_SUBCH_3D][NV50_3D_VERTEX_BUFFER_FIRST / 4] + k);
            break;
        case NV50_3D_VERTEX_END_GL:
            if (f->in_draw) draw_end(f);
            f->in_draw = 0;
            break;
        }
    }
}

static void decode(struct fake *f, const u32 *w, u32 n)
{
    u32 i = 0;
    while (i < n) {
        u32 h = w[i++], type = h >> 29, cnt = (h >> 18) & 0x7ff, subc = (h >> 13) & 7, mthd = h & 0x1ffc, k;
        if ((type != 0 && type != 2) || (h & 3)) {
            f->bad_headers++;
            continue;
        }
        for (k = 0; k < cnt && i < n; k++, i++) record(f, subc, type == 2 ? mthd : mthd + 4 * k, w[i]);
    }
}

static int fake_submit(struct pb *p, u32 first, u32 count, void *ctx)
{
    struct fake *f = (struct fake *)ctx;
    u32 i;
    for (i = 0; i < count; i++) {
        u32 e = (first + i) % IB_N;
        u64 addr = (u64)ib[2 * e] | (u64)(ib[2 * e + 1] & 0xff) << 32;
        u32 len = (ib[2 * e + 1] >> 10) & 0x1fffff;
        u64 end = addr + (u64)len * 4;
        if (addr < RING_GPU || end > RING_GPU + sizeof ring) {
            f->bad_headers++;
            continue;
        }
        decode(f, ring + (addr - RING_GPU) / 4, len);
        /* consumed at once: the GET pointers move to the end */
        ctrl[0x58 / 4] = (u32)end;
        ctrl[0x5c / 4] = (u32)(end >> 32 & 0xff) | 0x80000000u;
    }
    ctrl[NV50_CHAN_IB_GET / 4] = (first + count) % IB_N;
    ctrl[NV50_CHAN_IB_PUT / 4] = p->ib_put;
    return 0;
}

/* ------------------------------------------------------------ the hooks */

static void *mem_alloc(void *ctx, u32 bytes) { (void)ctx; return calloc(1, bytes ? bytes : 1); }
static void mem_free(void *ctx, void *p) { (void)ctx; free(p); }

static void log_line(void *ctx, const char *line)
{
    struct fake *f = (struct fake *)ctx;
    f->lines++;
    strncpy(f->last_line, line, sizeof f->last_line - 1);
    f->last_line[sizeof f->last_line - 1] = 0;
    if (f->echo) printf("  [%s]\n", line);
}

static int bo_alloc(void *ctx, u64 size, u32 memtype, u32 flags, struct gl_bo *out)
{
    struct fake *f = (struct fake *)ctx;
    struct fbo *b;
    f->nbo_calls++;
    memset(out, 0, sizeof *out);
    if ((f->fail_bo && f->nbo_calls >= (u32)f->fail_bo) || nbos == sizeof bos / sizeof bos[0]) return 1;
    b = &bos[nbos++];
    b->cpu = (u8 *)calloc(1, (size_t)size);
    if (!b->cpu) return 1;
    b->size = size;
    b->gpu = next_va;
    b->kind = memtype;
    b->handle = ++next_handle;
    next_va += (size + 0xffff) & ~0xffffull;
    out->handle = b->handle;
    out->gpu = b->gpu;
    out->cpu = (flags & GL_BO_CPU) ? b->cpu : NULL;
    out->size = size;
    return 0;
}

static void bo_free(void *ctx, struct gl_bo *bo)
{
    u32 i;
    (void)ctx;
    for (i = 0; i < nbos; i++)
        if (bos[i].handle == bo->handle && bos[i].cpu) {
            free(bos[i].cpu);
            bos[i].cpu = NULL;
        }
}

static int chan_open(void *ctx, struct pb **out)
{
    struct fake *f = (struct fake *)ctx;
    memset(ctrl, 0, sizeof ctrl);
    pb_init_ptrs(&pb, ring, RING_GPU, sizeof ring, ib, IB_GPU, IB_N, (volatile u8 *)ctrl, fence_page, FENCE_GPU, 7);
    pb.submit = fake_submit;
    pb.cb_ctx = f;
    *out = &pb;
    return 0;
}

static void chan_close(void *ctx) { (void)ctx; }

static u32 kick(void *ctx)
{
    struct fake *f = (struct fake *)ctx;
    u32 seq = pb_ref(&pb);
    if (!seq || pb_kick(&pb)) return 0;
    f->kicks++;
    f->seq = seq;
    return seq;
}

static int wait(void *ctx, u32 seq) { (void)ctx; (void)seq; return 0; }
static int passed(void *ctx, u32 seq) { (void)ctx; (void)seq; return 1; }
static u64 time_us(void *ctx) { (void)ctx; return 0; }
static u32 aniso(void *ctx) { return ((struct fake *)ctx)->aniso; }

void fake_init(struct fake *f)
{
    memset(f, 0, sizeof *f);
    nbos = 0;
    next_va = 0x100000000ull;
    f->os.ctx = f;
    f->os.mem_alloc = mem_alloc;
    f->os.mem_free = mem_free;
    f->os.log = log_line;
    f->os.bo_alloc = bo_alloc;
    f->os.bo_free = bo_free;
    f->os.chan_open = chan_open;
    f->os.chan_close = chan_close;
    f->os.kick = kick;
    f->os.wait = wait;
    f->os.passed = passed;
    f->os.time_us = time_us;
    f->os.aniso = aniso;
}

u32 fake_live_bos(void)
{
    u32 i, n = 0;
    for (i = 0; i < nbos; i++) n += bos[i].cpu != NULL;
    return n;
}

void fake_fini(struct fake *f)
{
    u32 i;
    for (i = 0; i < nbos; i++) free(bos[i].cpu);
    nbos = 0;
    free(f->log);
    f->log = NULL;
    f->nlog = f->caplog = 0;
    free(f->draw.index);
    free(f->draw.attr);
    memset(&f->draw, 0, sizeof f->draw);
}

void fake_log_reset(struct fake *f)
{
    f->nlog = 0;
}

u32 fake_count(const struct fake *f, u32 subc, u32 mthd)
{
    u32 i, n = 0;
    for (i = 0; i < f->nlog; i++)
        if (f->log[i].subc == subc && f->log[i].mthd == mthd) n++;
    return n;
}

u32 fake_nth(const struct fake *f, u32 subc, u32 mthd, u32 nth)
{
    u32 i, n = 0;
    for (i = 0; i < f->nlog; i++)
        if (f->log[i].subc == subc && f->log[i].mthd == mthd && n++ == nth) return f->log[i].val;
    return ~0u;
}
