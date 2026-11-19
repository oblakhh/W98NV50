/* SPDX-License-Identifier: MIT */
/*
 * comp_gpu.c - see comp_gpu.h (docs/history/plans/fsaa-compression-plan.md
 * C2).
 *
 * The scene, on a 256 x 256 BGRA8 picture (4x: 512 x 512 elements, 1 MiB,
 * 16 pages = 16 tag cells = one 16-page contig block, so nouveau's rule
 * for the cell inside a block is exercised; 8x: 1024 x 512, 2 MiB, 32
 * cells): a grey clear, a flat red triangle (interiors whose samples are
 * equal: the compressible case) and a Gouraud triangle over it (every
 * pixel a different colour, samples still equal inside a pixel), edges
 * between them. Every read goes through the GPU into a linear CPU-mapped
 * buffer (a compressed BO has no CPU mapping, C1):
 *   el   the 2D engine, point sampled, same size: the elements, row-major
 *   raw  M2MF, linear, the whole BO: the bytes in their block-linear order
 *   res  the 2D bilinear resolve (core/msaa.c nv50_ms_resolve_blit), the
 *        picture the HAL presents
 * and is compared byte for byte with the same scene on an uncompressed
 * target of the same kind.
 *
 * Checks, each one line, "ok" or "FAIL", "note" for what is recorded and
 * not judged:
 *   render   (per level) the readers agree on the uncompressed target (and
 *            with its BAR1 view); compressed with COMP_ENABLE 1: el, raw,
 *            res identical; the same VRAM through an uncompressed alias
 *            (nv50_mmu_map without comp, and BAR1, what CPU_MAP would
 *            give): the raw sectors differ = blocks are stored compressed
 *            (the point of the whole thing; FAIL if none is); COMP_ENABLE
 *            0 (note: does the method matter), then 1 again: identical
 *   write2d  (4x) the 2D engine writes into a compressed target: a solid
 *            fill and the replication upload (nv50_ms_upload_blit) read
 *            back as on an uncompressed one (C5's allocation fill)
 *   exhaust  (4x) the pool emptied with compressed BOs: the target falls
 *            back to uncompressed (logged by the core) and renders right;
 *            freed: the cells all come back, the target compresses again
 *   stale    (4x) a target freed and a new one on the same cells but other
 *            VRAM, its VRAM filled with a pattern through an uncompressed
 *            alias: what a read before the first write returns (note), and
 *            that a full write makes it right
 *   zeta     (C4, not in the default set; per level, per Z format z32 /
 *            z32s8, per mode single / double, each best its own process)
 *            the depth scene (zscene) with the colour target uncompressed
 *            and the Z buffer uncompressed, then compressed (the core's
 *            experiment switch comptag_zeta_try lets the Z kinds 0x4x/0x6x
 *            take COMPRESS): the colour (2D copy, resolve) and the Z bytes
 *            (M2MF, the decoded view) identical to the uncompressed run;
 *            the uncompressed alias says whether blocks are stored
 *            compressed; ZETA_COMP_ENABLE 0, then 1 again; colour and Z
 *            both compressed (what the HAL does); last, Z on cells the
 *            colour target had, drawn once without a Z clear (note), then
 *            the full scene. The first VM fault or PGRAPH interrupt ends
 *            the mode.
 * VM faults and PGRAPH interrupts are counted around every batch (the
 * core decodes them into the log, naming the BO's kind, compression and
 * cells): one during a judged batch is a FAIL. A batch without its fence
 * ends the run (the core has dumped PGRAPH and PFIFO).
 */
#include "comp_gpu.h"
#include "g3d.h"
#include "pb_nv50.h"
#include "msaa.h"
#include "d3dasm.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_m2mf.h"
#include "hw/nv50_defs.h"
#include "hw/nv50_regs.h"
#include "ir/ir.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TW 256u
#define TH 256u
#define FMT NV_G80_SURFACE_FORMAT_BGRA8_UNORM
#define LIN_BYTES (4u << 20)            /* the largest read: the 8x Z32_S8_X24 zeta (2 MiB the 8x colour) */
#define PATTERN 0x5aa5c33cu

struct cg {
    struct gpu3d *g;
    struct nv50_core *c;
    struct sh_program vp, fp;
    struct sh_nv50_linkage lk;
    int apos, acol;
    u32 nattr;
    int fails;
    struct nv50_bo *lin;                /* CPU-mapped linear read-back buffer */
    struct nv50_bo *tmp;                /* the 8x resolve's intermediate */
    u32 vm_mark, gr_mark;
    u32 N, ew, eh, pitch;               /* the level and its target in elements */
    u8 *ref_el, *ref_raw, *ref_res;     /* the uncompressed run */
    u8 *el, *raw, *res, *alias;         /* the run under test */
    u32 el_bytes, raw_bytes, res_bytes;
    u8 *ref_z, *z;                      /* zeta: the zeta BO's bytes by M2MF, uncompressed run / run under test */
    u32 z_bytes;
    u32 zs8;                            /* the zeta scene's Z buffer has stencil: zscene uses it too */
    u32 z_noclear;                      /* zscene clears the colour only (the stale-cells case) */
};

static void say(struct cg *m, const char *tag, const char *fmt, va_list ap)
{
    (void)m;
    printf("comp: %s ", tag);
    vprintf(fmt, ap);
    printf("\n");
}

static void check(struct cg *m, int ok, const char *fmt, ...)
{
    va_list ap;
    if (!ok) m->fails++;
    va_start(ap, fmt);
    say(m, ok ? "ok  " : "FAIL", fmt, ap);
    va_end(ap);
}

static void note(struct cg *m, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    say(m, "note", fmt, ap);
    va_end(ap);
}

static int compile(const char *text, struct sh_program *p)
{
    u32 toks[1024], n;
    char err[200];
    struct sh_diag d;
    if (d3dasm(text, toks, 1024, &n, err, sizeof err)) { printf("comp: assembler: %s\n", err); return 1; }
    if (sh_compile_tokens(toks, n, SH_LEVEL_SM3, p, &d)) { printf("comp: compiler: %s\n", d.msg); return 1; }
    return 0;
}

static int attr_of(const struct sh_program *vp, u32 sem)
{
    u32 i;
    for (i = 0; i < vp->nv50.ninput; i++)
        if (vp->nv50.in[i].sem == sem && vp->nv50.in[i].sem_index == 0) return vp->nv50.in[i].hw;
    return -1;
}

/* Fence and wait; then let the interrupt handler run and compare the
 * fault counters. Returns 1 when there was no fence (the run ends: the
 * core has logged PGRAPH/PFIFO), else 0; *faulted (may be NULL: then a
 * fault is a FAIL) says whether a VM fault or PGRAPH interrupt came. */
static int finish(struct cg *m, const char *what, int *faulted)
{
    u32 vm, gr;
    if (gpu3d_finish(m->g, 2000)) {
        printf("comp: FAIL no fence after %s: the run ends here (PGRAPH/PFIFO state above)\n", what);
        m->fails++;
        return 1;
    }
    if (!m->c->have_irq) nv50_intr(m->c);
    else os_sleep_us(2000);             /* the VFIO interrupt thread */
    vm = m->c->vm_faults - m->vm_mark;
    gr = m->c->gr_intrs - m->gr_mark;
    m->vm_mark = m->c->vm_faults;
    m->gr_mark = m->c->gr_intrs;
    if (faulted) *faulted = vm || gr;
    if (vm || gr) {
        if (faulted) note(m, "%u VM fault(s), %u PGRAPH interrupt(s) during %s (decoded above)", vm, gr, what);
        else check(m, 0, "%u VM fault(s), %u PGRAPH interrupt(s) during %s (decoded above)", vm, gr, what);
    }
    return 0;
}

/* --------------------------------------------------------- the scene */

static void draw_tri(struct cg *m, const s32 v[3][2], const float (*rgba)[4])
{
    struct gpu3d_vertex vx[3];
    u32 i;
    memset(vx, 0, sizeof vx);
    for (i = 0; i < 3; i++) {
        vx[i].a[m->apos][0] = (float)v[i][0] / 16.0f;
        vx[i].a[m->apos][1] = (float)v[i][1] / 16.0f;
        vx[i].a[m->apos][2] = 0.5f;
        vx[i].a[m->apos][3] = 1.0f;
        memcpy(vx[i].a[m->acol], rgba[i], 16);
    }
    gpu3d_draw(m->g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, vx, 3, m->nattr);
}

static int scene(struct cg *m, const char *what, int *faulted)
{
    static const s32 flat[3][2] = { { 32 * 16, 32 * 16 }, { 224 * 16, 32 * 16 + 5 }, { 32 * 16 + 3, 224 * 16 } };
    static const s32 smooth[3][2] = { { 250 * 16, 20 * 16 + 7 }, { 248 * 16 + 9, 250 * 16 }, { 60 * 16, 246 * 16 + 2 } };
    static const float red3[3][4] = { { 1, 0, 0, 1 }, { 1, 0, 0, 1 }, { 1, 0, 0, 1 } };
    static const float rgb3[3][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 } };
    static const float grey[4] = { 0.125f, 0.25f, 0.375f, 1 };
    gpu3d_multisample(m->g, 1);
    gpu3d_clear(m->g, grey);
    if (gpu3d_programs(m->g, &m->vp, &m->fp, &m->lk)) return 1;
    draw_tri(m, flat, red3);
    draw_tri(m, smooth, rgb3);
    return finish(m, what, faulted);
}

/* --------------------------------------------------------- the readers */

static void lin_poison(struct cg *m)
{
    memset(m->lin->cpu, 0xee, LIN_BYTES);
    nv50_bar_flush(m->c);
}

/* the elements of a w x h block-linear (tile mode 0) surface at va, point
 * sampled 1:1 by the 2D engine into the linear buffer, then to `out` */
static int read_el(struct cg *m, gpu_addr va, u8 *out, int *faulted)
{
    struct pb *p = &m->g->bc.pb;
    lin_poison(m);
    pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_OPERATION_WORDS + PB_NV50_2D_BLIT_WORDS + 8);
    pb_nv50_2d_operation(p, NV50_2D_OPERATION_SRCCOPY, 0);
    pb_nv50_2d_surface(p, 0, m->lin->gpu, m->ew * 4, m->ew, m->eh, FMT);
    pb_nv50_2d_surface_tiled(p, 1, va, 0, m->ew, m->eh, FMT);
    pb_nv50_2d_blit(p, 0, 0, m->ew, m->eh, 0, 0);
    if (finish(m, "the 2D read-back", faulted)) return 1;
    memcpy(out, m->lin->cpu, m->el_bytes);
    return 0;
}

/* `bytes` from va by M2MF, linear (nv50_transfer.c nv50_m2mf_copy_linear,
 * as tools/linux/bringup.c), into the linear buffer, then to `out` */
static int read_raw(struct cg *m, gpu_addr va, u32 bytes, u8 *out, int *faulted)
{
    struct pb *p = &m->g->bc.pb;
    u32 done = 0;
    lin_poison(m);
    pb_space(p, 8 + (bytes / (1u << 17) + 1) * 12);
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, NV50_M2MF_LAYOUT_IN_PITCH);
    pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, NV50_M2MF_LAYOUT_OUT_PITCH);
    while (done < bytes) {
        u32 n = bytes - done > (1u << 17) ? (1u << 17) : bytes - done;
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
        pb_push(p, (u32)((va + done) >> 32));
        pb_push(p, (u32)((m->lin->gpu + done) >> 32));
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 2);
        pb_push(p, (u32)(va + done));
        pb_push(p, (u32)(m->lin->gpu + done));
        pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, 4);
        pb_push(p, n);
        pb_push(p, 1);
        pb_push(p, NV50_M2MF_FORMAT_OUTPUT_INC_1 | NV50_M2MF_FORMAT_INPUT_INC_1);
        pb_push(p, 0);
        done += n;
    }
    if (finish(m, "the M2MF read-back", faulted)) return 1;
    memcpy(out, m->lin->cpu, bytes);
    return 0;
}

static void blit(struct pb *p, const struct nv50_ms_blit *b)
{
    pb_nv50_2d_blit_ctl(p, b->control, 0, 0, b->dw, b->dh, b->du_int, b->du_frac, b->dv_int, b->dv_frac, b->sx_int,
                        b->sx_frac, b->sy_int, b->sy_frac);
}

/* the HAL's resolve of the target at va into the TW x TH picture */
static int read_res(struct cg *m, gpu_addr va, u8 *out, int *faulted)
{
    struct pb *p = &m->g->bc.pb;
    struct nv50_ms_blit b;
    lin_poison(m);
    pb_space(p, 4 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_OPERATION_WORDS + 2 * PB_NV50_2D_BLIT_CTL_WORDS + 8);
    pb_nv50_2d_operation(p, NV50_2D_OPERATION_SRCCOPY, 0);
    if (m->N == 8) {
        nv50_ms_resolve_blit(TW, TH, 8, 0, NV50_MS_RESOLVE_PHASE16, &b);
        pb_nv50_2d_surface_tiled(p, 0, m->tmp->gpu, 0, b.dw, b.dh, FMT);
        pb_nv50_2d_surface_tiled(p, 1, va, 0, b.sw, b.sh, FMT);
        blit(p, &b);
        nv50_ms_resolve_blit(TW, TH, 8, 1, NV50_MS_RESOLVE_PHASE16, &b);
        pb_nv50_2d_surface(p, 0, m->lin->gpu, TW * 4, b.dw, b.dh, FMT);
        pb_nv50_2d_surface_tiled(p, 1, m->tmp->gpu, 0, b.sw, b.sh, FMT);
        blit(p, &b);
    } else {
        nv50_ms_resolve_blit(TW, TH, m->N, 0, NV50_MS_RESOLVE_PHASE16, &b);
        pb_nv50_2d_surface(p, 0, m->lin->gpu, TW * 4, b.dw, b.dh, FMT);
        pb_nv50_2d_surface_tiled(p, 1, va, 0, b.sw, b.sh, FMT);
        blit(p, &b);
    }
    if (finish(m, "the resolve", faulted)) return 1;
    memcpy(out, m->lin->cpu, m->res_bytes);
    return 0;
}

/* all three of the target at va into el/raw/res */
static int read_all(struct cg *m, gpu_addr va, u8 *el, u8 *raw, u8 *res, int *faulted)
{
    int f1 = 0, f2 = 0, f3 = 0, r;
    r = read_el(m, va, el, &f1) || read_raw(m, va, m->raw_bytes, raw, &f2) || read_res(m, va, res, &f3);
    if (faulted) *faulted = f1 || f2 || f3;
    else if (f1 || f2 || f3) check(m, 0, "%ux: a fault while reading the target back (above)", m->N);
    return r;
}

/* bytes that differ, and in how many 256-byte units (one GOB at tile
 * mode 0; for el/res just a measure of spread); *first the first offset */
static u32 diff(const u8 *a, const u8 *b, u32 n, u32 *gobs, u32 *first)
{
    u32 i, d = 0, g = 0, last_gob = 0xffffffffu;
    *first = 0xffffffffu;
    for (i = 0; i < n; i++)
        if (a[i] != b[i]) {
            if (!d) *first = i;
            d++;
            if (i / 256 != last_gob) { g++; last_gob = i / 256; }
        }
    if (gobs) *gobs = g;
    return d;
}

static u32 word_at(const u8 *p, u32 off)
{
    u32 v;
    memcpy(&v, p + (off & ~3u), 4);
    return v;
}

/* compare a run with the reference, one line; the first difference by
 * element (el), by byte offset (raw) and by pixel (res) */
static int same_as_ref(struct cg *m, const char *what)
{
    u32 fe, fr, fs, ge, gr, gs;
    u32 de = diff(m->el, m->ref_el, m->el_bytes, &ge, &fe), dr = diff(m->raw, m->ref_raw, m->raw_bytes, &gr, &fr);
    u32 ds = diff(m->res, m->ref_res, m->res_bytes, &gs, &fs);
    int ok = de == 0 && dr == 0 && ds == 0;
    check(m, ok, "%ux %s: against the uncompressed run, 2D copy %u of %u bytes differ, M2MF %u of %u (%u GOBs), "
          "resolve %u of %u", m->N, what, de, m->el_bytes, dr, m->raw_bytes, gr, ds, m->res_bytes);
    if (de) printf("comp:      first 2D difference at element (%u,%u): %08x, uncompressed %08x\n", (fe / 4) % m->ew,
                   (fe / 4) / m->ew, word_at(m->el, fe), word_at(m->ref_el, fe));
    if (dr) printf("comp:      first M2MF difference at byte %x (page %u): %08x, uncompressed %08x\n", fr, fr >> 16,
                   word_at(m->raw, fr), word_at(m->ref_raw, fr));
    if (ds) printf("comp:      first resolve difference at pixel (%u,%u): %08x, uncompressed %08x\n", (fs / 4) % TW,
                   (fs / 4) / TW, word_at(m->res, fs), word_at(m->ref_res, fs));
    return ok;
}

/* the BO's VRAM through a second, uncompressed VA (kind kept, no comp) */
static int alias_raw(struct cg *m, const struct nv50_bo *b, u8 *out, int *faulted)
{
    gpu_addr va;
    int r;
    if (nv50_mmu_map(m->c, NV50_BO_DOMAIN_VRAM, b->vram_offset, b->size, b->memtype, 16, &va) != NV50_OK) {
        check(m, 0, "%ux: no uncompressed alias of VRAM %llx", m->N, (unsigned long long)b->vram_offset);
        return 1;
    }
    r = read_raw(m, va, (u32)b->size, out, faulted);
    nv50_mmu_unmap(m->c, va, b->size, 16);
    return r;
}

/* --------------------------------------------------------- set-up per level */

static int level(struct cg *m, u32 N)
{
    m->N = N;
    m->ew = TW << nv50_ms_shift_x(N);
    m->eh = TH << nv50_ms_shift_y(N);
    m->pitch = m->ew * 4;
    m->el_bytes = m->ew * m->eh * 4;
    m->raw_bytes = m->pitch * ((m->eh + 3) & ~3u);
    m->res_bytes = TW * TH * 4;
    return m->raw_bytes > LIN_BYTES;
}

/* a target at N, compressed or not; NULL on failure */
static struct nv50_bo *target(struct cg *m, u32 comp)
{
    m->g->rt_flags = comp ? NV50_BO_FLAG_COMPRESS : 0;
    if (gpu3d_targets_ms(m->g, 1, TW, TH, FMT, 4, m->N, 0)) {
        m->g->rt_flags = 0;
        return NULL;
    }
    m->g->rt_flags = 0;
    if (m->g->rt[0]->size != m->raw_bytes) {
        printf("comp: target of %llu bytes, expected %u\n", (unsigned long long)m->g->rt[0]->size, m->raw_bytes);
        return NULL;
    }
    return m->g->rt[0];
}

static const char *mode_name(u32 comp)
{
    return comp == NV_G80_COMPRESSION_SINGLE ? "SINGLE" : comp == NV_G80_COMPRESSION_DOUBLE ? "DOUBLE" : "none";
}

static void describe(struct cg *m, const char *what, const struct nv50_bo *b)
{
    if (b->comp)
        note(m, "%ux %s: kind %02x, %llu KiB at VRAM %llx, GPU %llx, %s, tag cells %u..%u (%u free now)", m->N, what,
             b->memtype, (unsigned long long)(b->size >> 10), (unsigned long long)b->vram_offset,
             (unsigned long long)b->gpu, mode_name(b->comp), b->tag, b->tag + b->ntags - 1,
             nv50_comptag_free_cells(m->c));
    else
        note(m, "%ux %s: kind %02x, %llu KiB at VRAM %llx, GPU %llx, uncompressed (%u cells free)", m->N, what,
             b->memtype, (unsigned long long)(b->size >> 10), (unsigned long long)b->vram_offset,
             (unsigned long long)b->gpu, nv50_comptag_free_cells(m->c));
}

/* the uncompressed run: ref_el/raw/res, and the readers checked on it */
static int reference(struct cg *m)
{
    struct nv50_bo *b = target(m, 0);
    u32 x, y, bad = 0, grey = 0, red = 0, cpu_d, g, clear;
    if (!b || scene(m, "the uncompressed scene", NULL)) return 1;
    if (read_all(m, b->gpu, m->ref_el, m->ref_raw, m->ref_res, NULL)) return 1;
    clear = word_at(m->ref_el, 0);      /* element (0,0): no triangle reaches it */
    for (y = 0; y < m->eh; y++)
        for (x = 0; x < m->ew; x++) {
            u32 e = word_at(m->ref_el, (y * m->ew + x) * 4);
            if (e != word_at(m->ref_raw, (u32)gpu3d_tiled_off(m->pitch, 4, x, y))) bad++;
            if (e == clear) grey++;
            else if (e == 0xffff0000u) red++;
        }
    cpu_d = diff((const u8 *)b->cpu, m->ref_raw, m->raw_bytes, &g, &x);
    check(m, bad == 0 && cpu_d == 0 && grey > 0 && red > 0,
          "%ux uncompressed: the 2D copy and the untiled M2MF copy agree (%u of %u elements differ), the BAR1 view "
          "equals the M2MF bytes (%u differ); %u elements the clear's %08x, %u red (flat triangle)", m->N, bad,
          m->ew * m->eh, cpu_d, grey, clear, red);
    return 0;
}

/* --------------------------------------------------------- render */

static int render_check(struct cg *m)
{
    struct nv50_bo *b;
    u32 d, gobs, first, pass;
    if (reference(m)) return 1;
    if (!(b = target(m, 1))) { check(m, 0, "%ux: no compressed target", m->N); return 1; }
    describe(m, "compressed target", b);
    if (!b->comp) {
        check(m, 0, "%ux: the target got no tag cells (pool %u, %u free): nothing to test", m->N, m->c->ntags,
              nv50_comptag_free_cells(m->c));
        return 0;
    }
    /* pass 0: COMP_ENABLE 1 (g3d_init's, Mesa's); 1: 0; 2: 1 again */
    for (pass = 0; pass < 3; pass++) {
        u32 en = pass != 1;
        char what[64];
        int fs = 0, fr = 0, f;
        g3d_comp_enable(&m->g->bc.pb, en);
        snprintf(what, sizeof what, "compressed, COMP_ENABLE %u%s", en, pass == 2 ? " again" : "");
        if (scene(m, what, en ? NULL : &fs) || read_all(m, b->gpu, m->el, m->raw, m->res, en ? NULL : &fr)) return 1;
        f = fs || fr;
        if (en) same_as_ref(m, what);
        else {
            u32 de = diff(m->el, m->ref_el, m->el_bytes, NULL, &first), ds = diff(m->res, m->ref_res, m->res_bytes,
                                                                                     NULL, &first);
            note(m, "%ux %s: the picture %s (2D copy %u bytes differ, resolve %u)%s", m->N, what,
                 de || ds ? "DIFFERS from the uncompressed run" : "is identical to the uncompressed run", de, ds,
                 f ? ", with faults" : "");
        }
        /* the same VRAM uncompressed: the sectors as stored */
        if (alias_raw(m, b, m->alias, NULL)) return 1;
        d = diff(m->alias, m->raw, m->raw_bytes, &gobs, &first);
        if (pass == 0)
            check(m, d > 0, "%ux %s: the uncompressed alias reads %u of %u bytes (%u of %u GOBs) other than the "
                  "decoded picture: %s", m->N, what, d, m->raw_bytes, gobs, m->raw_bytes / 256,
                  d ? "blocks are stored compressed" : "NOTHING is stored compressed (C3 would gain nothing)");
        else
            note(m, "%ux %s: uncompressed alias, %u of %u GOBs differ from the decoded picture%s", m->N, what, gobs,
                 m->raw_bytes / 256, pass == 1 && !gobs ? " (with 0 the ROP wrote plain blocks: the method gates "
                 "compression)" : "");
        if (pass == 0 && d)
            printf("comp:      first stored difference at byte %x: stored %08x, decoded %08x\n", first,
                   word_at(m->alias, first), word_at(m->raw, first));
        if (pass == 0) {
            /* BAR1, as CPU_MAP would map it (4 KiB pages, no tags) */
            u64 off;
            if (nv50_bar1_map(m->c, b->vram_offset, b->size, b->memtype, &off) == NV50_OK) {
                const u8 *cpu = (const u8 *)m->c->bar1.cpu + off;
                u32 db = diff(cpu, m->raw, m->raw_bytes, &gobs, &first), da = diff(cpu, m->alias, m->raw_bytes, NULL,
                                                                                     &first);
                note(m, "%ux %s: through BAR1 (what CPU_MAP would see) %u bytes differ from the decoded picture, %u "
                     "from the uncompressed GPU alias: %s", m->N, what, db, da,
                     db ? "a CPU mapping reads raw sectors (why the core refuses CPU_MAP)" : "the CPU view decodes");
                nv50_bar1_unmap(m->c, off, b->size);
            } else {
                note(m, "%ux: no BAR1 alias (BAR1 space)", m->N);
            }
        }
    }
    g3d_comp_enable(&m->g->bc.pb, 1);
    return 0;
}

/* --------------------------------------------------------- write2d */

static int write2d_check(struct cg *m)
{
    struct pb *p = &m->g->bc.pb;
    struct nv50_bo *b, *src;
    struct nv50_ms_blit up;
    u32 x, y, bad = 0, gobs, first, pitch = TW * 4;
    u8 *ref_up = (u8 *)malloc(m->el_bytes);
    int r = 1;
    if (!ref_up) return 1;
    if (!(src = nv50_bo_new_kernel(m->c, (u64)pitch * TH, 0)) || !src->cpu) { printf("comp: no source\n"); goto out; }
    for (y = 0; y < TH; y++)
        for (x = 0; x < TW; x++) {
            u32 v = 0xff000000u | (((x * 0x010307u) ^ (y * 0x111319u)) & 0x00ffffffu);
            if ((x / 16 + y / 16) & 1) v = 0xff808080u;             /* flat squares: compressible */
            memcpy((u8 *)src->cpu + y * pitch + x * 4, &v, 4);
        }
    nv50_bar_flush(m->c);
    nv50_ms_upload_blit(TW, TH, m->N, NV50_MS_UPLOAD_RULE, &up);
    /* the upload into an uncompressed target, then a compressed one */
    for (x = 0; x < 2; x++) {
        int f = 0;
        if (!(b = target(m, x))) goto out;
        if (x) describe(m, "2D-written target", b);
        if (x && !b->comp) { check(m, 0, "%ux: the 2D target got no cells", m->N); r = 0; goto out; }
        pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + 2 * PB_NV50_2D_OPERATION_WORDS + PB_NV50_2D_FILL_WORDS + 8);
        pb_nv50_2d_operation(p, NV50_2D_OPERATION_SRCCOPY, 0);
        pb_nv50_2d_surface_tiled(p, 0, b->gpu, 0, m->ew, m->eh, FMT);
        pb_nv50_2d_fill(p, FMT, PATTERN, 0, 0, m->ew, m->eh);
        if (finish(m, "the 2D fill", NULL) || read_el(m, b->gpu, m->el, &f)) goto out;
        for (y = 0, bad = 0; y < m->ew * m->eh; y++)
            if (word_at(m->el, y * 4) != PATTERN) bad++;
        check(m, bad == 0 && !f, "%ux 2D fill of the whole %s target: %u of %u elements not the colour", m->N,
              x ? "compressed" : "uncompressed", bad, m->ew * m->eh);
        if (x) {
            if (read_raw(m, b->gpu, m->raw_bytes, m->raw, NULL) || alias_raw(m, b, m->alias, NULL)) goto out;
            diff(m->alias, m->raw, m->raw_bytes, &gobs, &first);
            note(m, "%ux 2D fill: %u of %u GOBs stored compressed-looking (raw differs from decoded)%s", m->N, gobs,
                 m->raw_bytes / 256, gobs ? "" : ": the 2D engine writes plain blocks");
        }
        pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_CTL_WORDS + 8);
        pb_nv50_2d_surface_tiled(p, 0, b->gpu, 0, up.dw, up.dh, FMT);
        pb_nv50_2d_surface(p, 1, src->gpu, pitch, up.sw, up.sh, FMT);
        blit(p, &up);
        if (finish(m, "the replication upload", NULL) || read_el(m, b->gpu, x ? m->el : ref_up, &f)) goto out;
    }
    bad = diff(m->el, ref_up, m->el_bytes, &gobs, &first);
    check(m, bad == 0, "%ux replication upload into the compressed target: %u of %u bytes differ from the same into "
          "an uncompressed one", m->N, bad, m->el_bytes);
    /* and the 3D engine drawing over a 2D-written compressed surface */
    if (reference(m)) goto out;
    if (!(b = target(m, 1))) goto out;
    pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_CTL_WORDS + 8);
    pb_nv50_2d_surface_tiled(p, 0, b->gpu, 0, up.dw, up.dh, FMT);
    pb_nv50_2d_surface(p, 1, src->gpu, pitch, up.sw, up.sh, FMT);
    blit(p, &up);
    if (finish(m, "the upload before the scene", NULL)) goto out;
    if (scene(m, "the scene over the upload", NULL) || read_all(m, b->gpu, m->el, m->raw, m->res, NULL)) goto out;
    same_as_ref(m, "scene drawn over a 2D upload, compressed");
    r = 0;
out:
    if (src) nv50_bo_free(m->c, src->handle, 0, 0);
    free(ref_up);
    return r;
}

/* --------------------------------------------------------- exhaust */

#define MAX_HOG 64

static struct nv50_bo *hog(struct cg *m, u64 size)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    memset(&in, 0, sizeof in);
    in.size = size;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.memtype = 0x78;
    in.layout = NV50_BO_LAYOUT_BLOCK;
    in.flags = NV50_BO_FLAG_COMPRESS;
    if (nv50_bo_alloc(m->c, &in, 0, &out) != NV50_OK) return NULL;
    return nv50_bo_lookup(m->c, out.handle);
}

static int exhaust_check(struct cg *m)
{
    static const u64 sizes[3] = { 16u << 20, 1u << 20, 64u << 10 };
    struct nv50_bo *hogs[MAX_HOG], *b;
    u32 n = 0, k, before, cells = 0;
    int r = 1;
    if (reference(m)) return 1;
    gpu3d_targets_ms(m->g, 1, 16, 16, FMT, 4, 1, GPU3D_TILED);    /* the reference target out of the way */
    before = nv50_comptag_free_cells(m->c);
    for (k = 0; k < 3; k++)
        while (n < MAX_HOG) {
            struct nv50_bo *h = hog(m, sizes[k]);
            if (!h) { printf("comp: exhaust: no VRAM for a %llu KiB BO\n", (unsigned long long)(sizes[k] >> 10)); break; }
            if (!h->comp) { nv50_bo_free(m->c, h->handle, 0, 0); break; }   /* the core logged the fallback */
            cells += h->ntags;
            hogs[n++] = h;
        }
    note(m, "exhaust: %u compressed BOs took %u of %u cells (%llu MiB), %u free", n, cells, before,
         (unsigned long long)cells / 16, nv50_comptag_free_cells(m->c));
    if (!(b = target(m, 1))) goto out;
    describe(m, "target with the pool exhausted", b);
    check(m, b->comp == NV_G80_COMPRESSION_NONE && b->gpu, "%ux exhaust: the target fell back to uncompressed (the "
          "core's warning above names the cells)", m->N);
    if (scene(m, "the scene on the fallback target", NULL) || read_all(m, b->gpu, m->el, m->raw, m->res, NULL)) goto out;
    same_as_ref(m, "fallback (pool empty)");
    for (k = 0; k < n; k++) nv50_bo_free(m->c, hogs[k]->handle, 0, 0);
    n = 0;
    gpu3d_targets_ms(m->g, 1, 16, 16, FMT, 4, 1, GPU3D_TILED);
    check(m, nv50_comptag_free_cells(m->c) == before, "exhaust: after the frees %u cells free, %u before",
          nv50_comptag_free_cells(m->c), before);
    if (!(b = target(m, 1))) goto out;
    check(m, b->comp == NV_G80_COMPRESSION_SINGLE, "%ux exhaust: the next target is compressed again (cells %u..%u)",
          m->N, b->tag, b->tag + b->ntags - 1);
    if (scene(m, "the scene after the pool came back", NULL) || read_all(m, b->gpu, m->el, m->raw, m->res, NULL)) goto out;
    same_as_ref(m, "compressed after the pool came back");
    r = 0;
out:
    for (k = 0; k < n; k++) nv50_bo_free(m->c, hogs[k]->handle, 0, 0);
    return r;
}

/* --------------------------------------------------------- stale */

static int stale_check(struct cg *m)
{
    struct pb *p = &m->g->bc.pb;
    struct nv50_bo *a, *b, *d = NULL;
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    u8 *old = (u8 *)malloc(m->raw_bytes);
    u64 a_vram;
    u32 a_tag, i, pat = 0, olds = 0, other = 0, gobs, first;
    gpu_addr va = 0;
    int r = 1, f = 0;
    if (!old) return 1;
    if (reference(m)) goto out;
    if (!(a = target(m, 1)) || !a->comp) { check(m, 0, "%ux stale: no compressed target", m->N); goto out; }
    if (scene(m, "the first owner's scene", NULL) || read_raw(m, a->gpu, m->raw_bytes, old, NULL)) goto out;
    a_vram = a->vram_offset;
    a_tag = a->tag;
    /* free it, put an uncompressed BO where its VRAM was, then the new
     * compressed target: the same cells (first fit), other VRAM */
    nv50_bo_free(m->c, a->handle, 0, 0);
    m->g->rt[0] = NULL;
    memset(&in, 0, sizeof in);
    in.size = m->raw_bytes;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.memtype = nv50_ms_kind(0x70, 32, m->N);
    in.layout = NV50_BO_LAYOUT_BLOCK;
    if (nv50_bo_alloc(m->c, &in, 0, &out) != NV50_OK || !(d = nv50_bo_lookup(m->c, out.handle))) goto out;
    if (!(b = target(m, 1))) goto out;
    describe(m, "second owner of the cells", b);
    if (!b->comp || b->tag != a_tag || b->vram_offset == a_vram) {
        note(m, "%ux stale: not the situation wanted (cells %u, first owner's %u; VRAM %llx, first owner's %llx): "
             "skipped", m->N, b->tag, a_tag, (unsigned long long)b->vram_offset, (unsigned long long)a_vram);
        r = 0;
        goto out;
    }
    /* its VRAM to a known pattern through an uncompressed alias: the tags
     * are not touched by a write without comp (the hypothesis) */
    if (nv50_mmu_map(m->c, NV50_BO_DOMAIN_VRAM, b->vram_offset, b->size, b->memtype, 16, &va) != NV50_OK) goto out;
    pb_space(p, PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_OPERATION_WORDS + PB_NV50_2D_FILL_WORDS + 8);
    pb_nv50_2d_operation(p, NV50_2D_OPERATION_SRCCOPY, 0);
    pb_nv50_2d_surface_tiled(p, 0, va, 0, m->ew, m->eh, FMT);
    pb_nv50_2d_fill(p, FMT, PATTERN, 0, 0, m->ew, m->eh);
    if (finish(m, "the pattern fill through the alias", NULL) || read_raw(m, va, m->raw_bytes, m->alias, NULL)) goto out;
    for (i = 0; i < m->raw_bytes; i += 4)
        if (word_at(m->alias, i) != PATTERN) pat++;
    check(m, pat == 0, "%ux stale: the pattern through the uncompressed alias reads back (%u words not)", m->N, pat);
    /* the read before the first write, through the compressed mapping */
    if (read_raw(m, b->gpu, m->raw_bytes, m->raw, &f)) goto out;
    for (i = 0, pat = 0; i < m->raw_bytes; i += 4) {
        u32 w = word_at(m->raw, i);
        if (w == PATTERN) pat++;
        else if (w == word_at(old, i)) olds++;
        else other++;
    }
    diff(m->raw, m->alias, m->raw_bytes, &gobs, &first);
    note(m, "%ux stale: read before the first write: %u words the stored pattern, %u the first owner's picture, %u "
         "other; %u of %u GOBs decode differently from what is stored%s", m->N, pat, olds, other, gobs,
         m->raw_bytes / 256, f ? "; it FAULTED (above)" : "");
    if (gobs) printf("comp:      first at byte %x: decoded %08x, stored %08x, first owner's %08x\n", first,
                     word_at(m->raw, first), word_at(m->alias, first), word_at(old, first));
    /* a full write: correct */
    if (scene(m, "the second owner's scene", NULL) || read_all(m, b->gpu, m->el, m->raw, m->res, NULL)) goto out;
    same_as_ref(m, "stale cells after a full write (clear + scene)");
    r = 0;
out:
    if (va) nv50_mmu_unmap(m->c, va, m->raw_bytes, 16);
    if (d) nv50_bo_free(m->c, d->handle, 0, 0);
    free(old);
    return r;
}

/* --------------------------------------------------------- zeta (C4) */

static void depth_state(struct cg *m, u32 func, u32 write)
{
    struct pb *p = &m->g->bc.pb;
    pb_space(p, 8);
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_DEPTH_TEST_ENABLE, 1);
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_DEPTH_TEST_FUNC, func);
    pb_method1(p, NV50_SUBCH_3D, NV50_3D_DEPTH_WRITE_ENABLE, write);
}

/* STENCIL_ENABLE .. FRONT_FUNC_MASK as the HAL's emit_rs sends them
 * (two-sided off: the front state for both faces); on 0 = off */
static void stencil_state(struct cg *m, u32 on, u32 fail, u32 zfail, u32 zpass, u32 func, u32 ref)
{
    struct pb *p = &m->g->bc.pb;
    pb_space(p, 12);
    pb_begin(p, NV50_SUBCH_3D, NV50_3D_STENCIL_ENABLE, 8);
    pb_push(p, on);
    pb_push(p, fail);
    pb_push(p, zfail);
    pb_push(p, zpass);
    pb_push(p, func);
    pb_push(p, ref);
    pb_push(p, 0xff);
    pb_push(p, 0xff);
}

static void draw_tri_z(struct cg *m, const s32 v[3][2], const float z[3], const float (*rgba)[4])
{
    struct gpu3d_vertex vx[3];
    u32 i;
    memset(vx, 0, sizeof vx);
    for (i = 0; i < 3; i++) {
        vx[i].a[m->apos][0] = (float)v[i][0] / 16.0f;
        vx[i].a[m->apos][1] = (float)v[i][1] / 16.0f;
        vx[i].a[m->apos][2] = z[i];
        vx[i].a[m->apos][3] = 1.0f;
        memcpy(vx[i].a[m->acol], rgba[i], 16);
    }
    gpu3d_draw(m->g, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, vx, 3, m->nattr);
}

/* The depth scene: colour, Z (1.0) and stencil (0) cleared; LESS with
 * writes: a near Gouraud triangle with a sloped Z (0.2-0.4), a far flat
 * red one (0.6, partly behind it), a third sloped through both (0.05-0.95:
 * intersection lines inside blocks); then a full-screen green quad at 0.5
 * with the test and no writes (it reads every block, cleared or drawn,
 * and shows where Z > 0.5). With stencil (Z32_S8_X24): the third
 * triangle writes 0x5a where it passes Z and 1 where it fails (INCR), the
 * green quad draws only where the stencil is 0, then a magenta quad over
 * the left half with Z ALWAYS where it is 1. Depth state back to
 * g3d_zeta's (ALWAYS, write), stencil off. */
static int zscene(struct cg *m, const char *what, int *faulted)
{
    static const s32 near_t[3][2] = { { 40 * 16, 20 * 16 + 7 }, { 230 * 16 + 9, 60 * 16 }, { 70 * 16, 200 * 16 + 2 } };
    static const s32 far_t[3][2] = { { 20 * 16, 120 * 16 }, { 250 * 16, 100 * 16 + 5 }, { 140 * 16 + 3, 250 * 16 } };
    static const s32 cut_t[3][2] = { { 5 * 16, 240 * 16 }, { 128 * 16 + 5, 4 * 16 }, { 252 * 16, 180 * 16 + 11 } };
    static const s32 full_a[3][2] = { { 0, 0 }, { TW * 16, 0 }, { TW * 16, TH * 16 } };
    static const s32 full_b[3][2] = { { 0, 0 }, { TW * 16, TH * 16 }, { 0, TH * 16 } };
    static const float z_near[3] = { 0.2f, 0.3f, 0.4f }, z_far[3] = { 0.6f, 0.6f, 0.6f };
    static const float z_cut[3] = { 0.05f, 0.95f, 0.5f }, z_half[3] = { 0.5f, 0.5f, 0.5f };
    static const float red3[3][4] = { { 1, 0, 0, 1 }, { 1, 0, 0, 1 }, { 1, 0, 0, 1 } };
    static const float rgb3[3][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 } };
    static const float yel3[3][4] = { { 1, 1, 0, 1 }, { 0.5f, 1, 0, 1 }, { 1, 0.5f, 0, 1 } };
    static const float grn3[3][4] = { { 0, 0.75f, 0, 1 }, { 0, 0.75f, 0, 1 }, { 0, 0.75f, 0, 1 } };
    static const float grey[4] = { 0.125f, 0.25f, 0.375f, 1 };
    gpu3d_multisample(m->g, 1);
    g3d_clear(&m->g->bc.pb, m->z_noclear ? G3D_CLEAR_COLOR : G3D_CLEAR_COLOR | G3D_CLEAR_DEPTH | G3D_CLEAR_STENCIL, grey,
              1.0f, 0, 0, 0, TW, TH, TW, TH);
    if (gpu3d_programs(m->g, &m->vp, &m->fp, &m->lk)) return 1;
    depth_state(m, NV50_3D_DEPTH_TEST_FUNC_LESS, 1);
    draw_tri_z(m, near_t, z_near, rgb3);
    draw_tri_z(m, far_t, z_far, red3);
    if (m->zs8)
        stencil_state(m, 1, NV50_3D_STENCIL_FRONT_OP_FAIL_KEEP, NV50_3D_STENCIL_FRONT_OP_ZFAIL_INCR,
                      NV50_3D_STENCIL_FRONT_OP_ZPASS_REPLACE, NV50_3D_STENCIL_FRONT_FUNC_FUNC_ALWAYS, 0x5a);
    draw_tri_z(m, cut_t, z_cut, yel3);
    depth_state(m, NV50_3D_DEPTH_TEST_FUNC_LESS, 0);
    if (m->zs8)
        stencil_state(m, 1, NV50_3D_STENCIL_FRONT_OP_FAIL_KEEP, NV50_3D_STENCIL_FRONT_OP_ZFAIL_KEEP,
                      NV50_3D_STENCIL_FRONT_OP_ZPASS_KEEP, NV50_3D_STENCIL_FRONT_FUNC_FUNC_EQUAL, 0);
    draw_tri_z(m, full_a, z_half, grn3);
    draw_tri_z(m, full_b, z_half, grn3);
    if (m->zs8) {
        static const s32 left_a[3][2] = { { 0, 0 }, { TW * 8, 0 }, { TW * 8, TH * 16 } };
        static const s32 left_b[3][2] = { { 0, 0 }, { TW * 8, TH * 16 }, { 0, TH * 16 } };
        static const float mag3[3][4] = { { 1, 0, 1, 1 }, { 1, 0, 1, 1 }, { 1, 0, 1, 1 } };
        depth_state(m, NV50_3D_DEPTH_TEST_FUNC_ALWAYS, 0);
        stencil_state(m, 1, NV50_3D_STENCIL_FRONT_OP_FAIL_KEEP, NV50_3D_STENCIL_FRONT_OP_ZFAIL_KEEP,
                      NV50_3D_STENCIL_FRONT_OP_ZPASS_KEEP, NV50_3D_STENCIL_FRONT_FUNC_FUNC_EQUAL, 1);
        draw_tri_z(m, left_a, z_half, mag3);
        draw_tri_z(m, left_b, z_half, mag3);
        stencil_state(m, 0, NV50_3D_STENCIL_FRONT_OP_FAIL_KEEP, NV50_3D_STENCIL_FRONT_OP_ZFAIL_KEEP,
                      NV50_3D_STENCIL_FRONT_OP_ZPASS_KEEP, NV50_3D_STENCIL_FRONT_FUNC_FUNC_ALWAYS, 0);
    }
    depth_state(m, NV50_3D_DEPTH_TEST_FUNC_ALWAYS, 1);
    return finish(m, what, faulted);
}

/* colour (2D copy, resolve) and the Z bytes (M2MF) of the current targets */
static int zread(struct cg *m, u8 *el, u8 *res, u8 *z, int *faulted)
{
    int f1 = 0, f2 = 0, f3 = 0, r;
    r = read_el(m, m->g->rt[0]->gpu, el, &f1) || read_res(m, m->g->rt[0]->gpu, res, &f2) ||
        read_raw(m, m->g->zeta->gpu, m->z_bytes, z, &f3);
    if (faulted) *faulted = f1 || f2 || f3;
    else if (f1 || f2 || f3) check(m, 0, "%ux zeta: a fault while reading back (above)", m->N);
    return r;
}

/* the current targets with the colour and Z compressed or not */
static int ztargets(struct cg *m, u32 s8, u32 rt_comp, u32 z_comp)
{
    struct gpu3d *g = m->g;
    int r;
    g->rt_flags = rt_comp ? NV50_BO_FLAG_COMPRESS : 0;
    g->z_format = s8 ? NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT : 0;
    g->z_flags = z_comp ? NV50_BO_FLAG_COMPRESS : 0;
    r = gpu3d_targets_ms(g, 1, TW, TH, FMT, 4, m->N, GPU3D_ZETA);
    g->rt_flags = 0;
    g->z_flags = 0;
    g->z_format = 0;
    if (r) { check(m, 0, "%ux zeta: targets (colour %s, Z %s) not allocated (above)", m->N, rt_comp ? "compressed" :
                   "uncompressed", z_comp ? "compressed" : "uncompressed"); return 1; }
    if (g->zeta->size != m->z_bytes) {
        check(m, 0, "%ux zeta: Z buffer of %llu bytes, expected %u", m->N, (unsigned long long)g->zeta->size, m->z_bytes);
        return 1;
    }
    return 0;
}

static int zsame(struct cg *m, const char *what)
{
    u32 fe, fs, fz, ge, gs, gz;
    u32 de = diff(m->el, m->ref_el, m->el_bytes, &ge, &fe), ds = diff(m->res, m->ref_res, m->res_bytes, &gs, &fs);
    u32 dz = diff(m->z, m->ref_z, m->z_bytes, &gz, &fz);
    int ok = de == 0 && ds == 0 && dz == 0;
    check(m, ok, "%ux %s: against the uncompressed run, colour 2D copy %u of %u bytes differ, resolve %u of %u, Z (M2MF) "
          "%u of %u (%u GOBs)", m->N, what, de, m->el_bytes, ds, m->res_bytes, dz, m->z_bytes, gz);
    if (de) printf("comp:      first colour difference at element (%u,%u): %08x, uncompressed %08x\n", (fe / 4) % m->ew,
                   (fe / 4) / m->ew, word_at(m->el, fe), word_at(m->ref_el, fe));
    if (dz) printf("comp:      first Z difference at byte %x (page %u): %08x, uncompressed %08x\n", fz, fz >> 16,
                   word_at(m->z, fz), word_at(m->ref_z, fz));
    return ok;
}

static int zeta_check(struct cg *m, u32 s8, u32 mode)
{
    struct nv50_bo *zb;
    u32 x, y, pass, zbpp = s8 ? 8 : 4, zpitch = m->ew * zbpp, ones = 0, nearer = 0, green = 0, magenta = 0;
    u32 fails0 = (u32)m->fails;
    int r;
    float z00;
    const char *fmt = s8 ? "Z32_S8_X24" : "Z32";
    char what[96];
    m->z_bytes = zpitch * ((m->eh + 3) & ~3u);
    m->zs8 = s8;
    if (m->z_bytes > LIN_BYTES) return 1;
    m->c->comptag_zeta_try = NV_G80_COMPRESSION_NONE;
    /* the uncompressed run */
    if (ztargets(m, s8, 0, 0)) return 1;
    snprintf(what, sizeof what, "the depth scene, %s uncompressed", fmt);
    if (zscene(m, what, NULL) || zread(m, m->ref_el, m->ref_res, m->ref_z, NULL)) return 1;
    memcpy(&z00, m->ref_z, 4);
    for (y = 0; y < m->eh; y++)
        for (x = 0; x < m->ew; x++) {
            float z;
            u32 e = word_at(m->ref_el, (y * m->ew + x) * 4);
            memcpy(&z, m->ref_z + gpu3d_tiled_off(zpitch, zbpp, x, y), 4);
            if (z == 1.0f) ones++;
            else if (z < 0.5f) nearer++;
            if (e == 0xff00bf00u) green++;
            else if (e == 0xffff00ffu) magenta++;
        }
    check(m, (s8 || z00 == 1.0f) && green > 0 && nearer > 0 && (!s8 || magenta > 0), "%ux %s uncompressed (kind %02x): "
          "%u elements green (Z > 0.5 under the quad), %u magenta (stencil 1), first Z word %08x; read as a float at "
          "the element's offset: %u at the clear's 1.0, %u below 0.5%s", m->N, fmt, m->g->zeta->memtype, green, magenta,
          word_at(m->ref_z, 0), ones, nearer,
          s8 ? " (the Z32_S8_X24 element layout is not known: counts only)" : "");
    if ((u32)m->fails != fails0) return 0;
    /* compressed Z, colour uncompressed */
    m->c->comptag_zeta_try = mode;
    if (ztargets(m, s8, 0, 1)) { m->c->comptag_zeta_try = 0; return 1; }
    zb = m->g->zeta;
    describe(m, "compressed Z", zb);
    if (!zb->comp) {
        check(m, 0, "%ux %s %s: the Z buffer got no tag cells (pool %u, %u free)", m->N, fmt, mode_name(mode), m->c->ntags,
              nv50_comptag_free_cells(m->c));
        m->c->comptag_zeta_try = 0;
        return 0;
    }
    for (pass = 0; pass < 3; pass++) {
        u32 en = pass != 1, d, gobs, first;
        int fs = 0, fr = 0;
        g3d_comp_enable(&m->g->bc.pb, en);
        snprintf(what, sizeof what, "%s %s, ZETA_COMP_ENABLE %u%s", fmt, mode_name(mode), en, pass == 2 ? " again" : "");
        if (zscene(m, what, &fs)) goto abort;
        if (fs) { check(m, 0, "%ux %s: a fault during the scene: the mode ends here", m->N, what); goto stop; }
        if (zread(m, m->el, m->res, m->z, &fr)) goto abort;
        if (fr) { check(m, 0, "%ux %s: a fault while reading back: the mode ends here", m->N, what); goto stop; }
        if (en) zsame(m, what);
        else {
            u32 de = diff(m->el, m->ref_el, m->el_bytes, NULL, &first), dz = diff(m->z, m->ref_z, m->z_bytes, NULL, &first);
            note(m, "%ux %s: colour %s (%u bytes differ), Z %u bytes differ", m->N, what,
                 de ? "DIFFERS from the uncompressed run" : "identical to the uncompressed run", de, dz);
        }
        if (alias_raw(m, zb, m->alias, &fr)) goto abort;
        if (fr) { check(m, 0, "%ux %s: a fault reading the uncompressed alias: the mode ends here", m->N, what); goto stop; }
        d = diff(m->alias, m->z, m->z_bytes, &gobs, &first);
        note(m, "%ux %s: uncompressed alias, %u of %u bytes (%u of %u GOBs) differ from the decoded Z: %s", m->N, what, d,
             m->z_bytes, gobs, m->z_bytes / 256, d ? "blocks are stored compressed" : "nothing stored compressed");
        if (d) printf("comp:      first stored difference at byte %x: stored %08x, decoded %08x\n", first,
                      word_at(m->alias, first), word_at(m->z, first));
        if ((u32)m->fails != fails0) goto stop;
    }
    g3d_comp_enable(&m->g->bc.pb, 1);
    /* both compressed: the HAL's case */
    if (ztargets(m, s8, 1, 1)) goto abort;
    describe(m, "compressed colour with it", m->g->rt[0]);
    describe(m, "compressed Z with it", m->g->zeta);
    snprintf(what, sizeof what, "%s %s with compressed colour", fmt, mode_name(mode));
    {
        int fs = 0, fr = 0;
        if (zscene(m, what, &fs)) goto abort;
        if (fs) { check(m, 0, "%ux %s: a fault during the scene: the mode ends here", m->N, what); goto stop; }
        if (zread(m, m->el, m->res, m->z, &fr)) goto abort;
        if (fr) { check(m, 0, "%ux %s: a fault while reading back: the mode ends here", m->N, what); goto stop; }
        zsame(m, what);
    }
    /* stale cells: colour uncompressed now, so the Z buffer takes the
     * cells the compressed colour target just had (first fit) over VRAM
     * that holds the previous Z; drawn once without a Z clear (note: what
     * a draw before the application's first Clear meets; a fault ends the
     * mode), then the full scene: identical */
    if (ztargets(m, s8, 0, 1)) goto abort;
    describe(m, "Z on reused cells", m->g->zeta);
    {
        int fs = 0, fr = 0;
        u32 de, first;
        snprintf(what, sizeof what, "%s %s, stale cells, no Z clear", fmt, mode_name(mode));
        m->z_noclear = 1;
        r = zscene(m, what, &fs);
        m->z_noclear = 0;
        if (r) goto abort;
        if (fs) { check(m, 0, "%ux %s: a fault drawing against stale cells: the mode ends here", m->N, what); goto stop; }
        if (zread(m, m->el, m->res, m->z, &fr)) goto abort;
        if (fr) { check(m, 0, "%ux %s: a fault reading back: the mode ends here", m->N, what); goto stop; }
        de = diff(m->el, m->ref_el, m->el_bytes, NULL, &first);
        note(m, "%ux %s: no fault; colour %u of %u bytes differ from the cleared run (the Z it met was not cleared)",
             m->N, what, de, m->el_bytes);
        snprintf(what, sizeof what, "%s %s, stale cells, then the full scene", fmt, mode_name(mode));
        if (zscene(m, what, &fs)) goto abort;
        if (fs) { check(m, 0, "%ux %s: a fault: the mode ends here", m->N, what); goto stop; }
        if (zread(m, m->el, m->res, m->z, &fr)) goto abort;
        if (fr) { check(m, 0, "%ux %s: a fault reading back: the mode ends here", m->N, what); goto stop; }
        zsame(m, what);
    }
stop:
    g3d_comp_enable(&m->g->bc.pb, 1);
    m->c->comptag_zeta_try = 0;
    check(m, (u32)m->fails == fails0, "%ux %s %s: verdict %s", m->N, fmt, mode_name(mode),
          (u32)m->fails == fails0 ? "PASSED" : "FAILED (above)");
    return 0;
abort:
    m->c->comptag_zeta_try = 0;
    return 1;
}

/* --------------------------------------------------------- driver */

int gpu_comp(struct gpu3d *g, int argc, char **argv)
{
    static const char vs[] = "vs_1_1\n dcl_position v0\n dcl_color v1\n mov oPos, v0\n mov oD0, v1\n";
    static const char ps[] = "ps_1_1\n mov r0, v0\n";
    static const char *const names[5] = { "render", "write2d", "exhaust", "stale", "zeta" };
    struct cg m;
    struct sh_diag d;
    u32 want_levels = 0, want_checks = 0, want_modes = 0, want_fmts = 0, k, ci;
    int r = 0, a;

    setvbuf(stdout, NULL, _IOLBF, 0);       /* a hang leaves every line before it on disk */
    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "4")) want_levels |= 1;
        else if (!strcmp(argv[a], "8")) want_levels |= 2;
        else if (!strcmp(argv[a], "single")) want_modes |= 1;
        else if (!strcmp(argv[a], "double")) want_modes |= 2;
        else if (!strcmp(argv[a], "z32")) want_fmts |= 1;
        else if (!strcmp(argv[a], "z32s8")) want_fmts |= 2;
        else {
            for (ci = 0; ci < 5 && strcmp(argv[a], names[ci]); ci++) {}
            if (ci == 5) {
                printf("comp: unknown argument %s (4, 8, render, write2d, exhaust, stale, zeta [single|double] "
                       "[z32|z32s8])\n", argv[a]);
                return 2;
            }
            want_checks |= 1u << ci;
        }
    }
    if (!want_levels) want_levels = 3;
    if (!want_checks) want_checks = 15;             /* zeta (C4) only when asked for */
    if (!want_modes) want_modes = 3;
    if (!want_fmts) want_fmts = 3;

    memset(&m, 0, sizeof m);
    m.g = g;
    m.c = g->core;
    m.vm_mark = m.c->vm_faults;
    m.gr_mark = m.c->gr_intrs;
    printf("comp: tag pool: NV_PFB_COMP_MAX_TAG = %08x, %u cells, %u free\n", nv_rd32(m.c, NV_PFB_COMP_MAX_TAG),
           m.c->ntags, nv50_comptag_free_cells(m.c));
    if (!m.c->ntags) { printf("comp: FAIL no tag RAM: nothing can be compressed\n"); return 1; }
    if (compile(vs, &m.vp) || compile(ps, &m.fp)) return 1;
    if (sh_nv50_link(&m.vp, &m.fp, &m.lk, &d)) { printf("comp: link: %s\n", d.msg); return 1; }
    m.apos = attr_of(&m.vp, IR_SEM_POSITION);
    m.acol = attr_of(&m.vp, IR_SEM_COLOR);
    if (m.apos < 0 || m.acol < 0) { printf("comp: no position/colour input\n"); return 1; }
    m.nattr = (u32)(m.apos > m.acol ? m.apos : m.acol) + 1;

    m.lin = nv50_bo_new_kernel(m.c, LIN_BYTES, 0);
    m.tmp = NULL;
    {
        struct nv50_bo_alloc_in in;
        struct nv50_bo_alloc_out out;
        memset(&in, 0, sizeof in);
        in.size = nv50_ms_temp_bytes(TW, TH, 32, 8);
        in.domain = NV50_BO_DOMAIN_VRAM;
        in.memtype = 0x70;
        in.layout = NV50_BO_LAYOUT_BLOCK;
        if (nv50_bo_alloc(m.c, &in, 0, &out) == NV50_OK) m.tmp = nv50_bo_lookup(m.c, out.handle);
    }
    m.ref_el = (u8 *)malloc(LIN_BYTES);
    m.ref_raw = (u8 *)malloc(LIN_BYTES);
    m.ref_res = (u8 *)malloc(LIN_BYTES);
    m.el = (u8 *)malloc(LIN_BYTES);
    m.raw = (u8 *)malloc(LIN_BYTES);
    m.res = (u8 *)malloc(LIN_BYTES);
    m.alias = (u8 *)malloc(LIN_BYTES);
    m.ref_z = (u8 *)malloc(LIN_BYTES);
    m.z = (u8 *)malloc(LIN_BYTES);
    if (!m.lin || !m.lin->cpu || !m.tmp || !m.ref_el || !m.ref_raw || !m.ref_res || !m.el || !m.raw || !m.res ||
        !m.alias || !m.ref_z || !m.z) {
        printf("comp: buffers: allocation FAILED\n");
        r = 1;
    }
    for (k = 0; k < 2 && !r; k++) {
        u32 N = k ? 8 : 4;
        if (!(want_levels & (1u << k))) continue;
        if (level(&m, N)) { r = 1; break; }
        for (ci = 0; ci < 5 && !r; ci++) {
            u32 f, mo;
            if (!(want_checks & (1u << ci))) continue;
            if (ci > 0 && ci < 4 && N != 4) continue;   /* write2d, exhaust, stale at 4x */
            if (ci == 4) {
                for (f = 0; f < 2 && !r; f++)
                    for (mo = 1; mo <= 2 && !r; mo++) {
                        if (!(want_fmts & (1u << f)) || !(want_modes & mo)) continue;
                        printf("comp: == %ux zeta %s %s\n", N, f ? "Z32_S8_X24" : "Z32", mode_name(mo));
                        r = zeta_check(&m, f, mo);
                    }
                continue;
            }
            printf("comp: == %ux %s\n", N, names[ci]);
            r = ci == 0 ? render_check(&m) : ci == 1 ? write2d_check(&m) : ci == 2 ? exhaust_check(&m) : stale_check(&m);
        }
    }
    m.c->comptag_zeta_try = 0;
    g3d_comp_enable(&g->bc.pb, 1);
    gpu3d_multisample(g, 0);
    g->rt_flags = 0;
    printf("comp: %s (%d check(s) failed%s)\n", r || m.fails ? "FAILED" : "ok", m.fails, r ? ", and a run aborted" : "");
    if (m.lin) nv50_bo_free(m.c, m.lin->handle, 0, 0);
    if (m.tmp) nv50_bo_free(m.c, m.tmp->handle, 0, 0);
    free(m.ref_el);
    free(m.ref_raw);
    free(m.ref_res);
    free(m.el);
    free(m.raw);
    free(m.res);
    free(m.alias);
    free(m.ref_z);
    free(m.z);
    sh_program_free(&m.vp);
    sh_program_free(&m.fp);
    return r || m.fails ? 1 : 0;
}
