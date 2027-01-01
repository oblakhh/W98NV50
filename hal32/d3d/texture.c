/* SPDX-License-Identifier: MIT */
/*
 * texture.c - textures for the 3D engine (hal32/design.md section 18).
 *
 * DirectDraw gives every mip level its own pitch-linear surface, which the
 * CPU (Lock) and the 2D engine (Blt) write; DXT1-5 levels are rows of
 * 4x4 blocks packed one after the other. The 3D engine samples a
 * block-linear copy of the whole chain, laid out as Mesa lays out a 2D
 * miptree (nv50_miptree.c nv50_miptree_init_layout_tiled: per level a
 * tile mode from its height, pitch aligned to 64 bytes, rows to the tile
 * height, levels one after the other). The copy is made the first time a
 * draw samples the texture and brought up to date before a draw when a
 * level was written since (SURFREC.cpu_written, or drawn into: its render
 * target shadow is newer), by 2D-engine copies on the DirectDraw channel,
 * so they are in order with the draws around them. A level whose rows are
 * not 64-byte aligned (small DXT levels), which the 2D engine does not
 * take, goes through the vertex ring first, copied by the CPU.
 *
 * Cube maps (DX7: six faces, the root is +X, each face a mip chain) are
 * Mesa's cube layout: the faces one after the other in D3D's (and GL's)
 * order, each a 2D chain, the face stride the chain's size aligned to
 * the tile of level 0 (layer_stride).
 *
 * A texture's record lives as long as its surfaces: the records are as
 * many as the HAL's surfaces, so they never run out first. Its copy and
 * its TIC entry are caches. TIC entries 0..2046 go to the textures as
 * draws bind them, the least recently bound one taken over by a newly
 * bound texture (Mesa's nv50_screen_tic_alloc takes over entries the same
 * way, round robin). A copy is dropped when the GPU's budget runs short
 * (vid_gpu_room), the least recently used first, and made again from the
 * surfaces at the next bind. Either is taken only from a texture no
 * queued work samples (its last draw's fence passed, after a kick if that
 * draw is not out yet) and never from one the draw being built uses (the
 * last texture each stage looked up). Sampler states get TSC entries from
 * a cache. The CPU writes an entry only while no queued work can read it,
 * and the draw that first uses it is preceded by TIC_FLUSH / TSC_FLUSH
 * and the texture cache invalidation (g3d_tex_flush), as after every
 * upload.
 *
 * What does not depend on Direct3D is shared with the OpenGL driver
 * (step G3, docs/history/plans/opengl-plan.md 4.2): the layout, the formats'
 * hardware side and the TIC/TSC words are pushbuf/g3d_tex.c; the
 * Direct3D formats and sampler states mapped onto it are d3d/texmap.h;
 * this file keeps the DirectDraw surfaces, the slots, the TSC cache, the
 * bindings and the uploads. hal32/tests/test_texmap.c holds the two to
 * what this file wrote before the move.
 */
#include "d3d/d3d.h"
#include "g3d.h"
#include "g3d_tex.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "ir/ir.h"
#include "d3d/texconv.h"
#include "d3d/texmap.h"
#include "d3d/volume.h"
#include "g3d_pal.h"
#include "slots.h"

#define MAX_TEX    HAL_MAX_SURFACES     /* each texture has a surface of its own: never the first to run out */
#define MAX_CUBE   (HAL_MAX_SURFACES / 6 + 1)  /* a cube has six surfaces or more */
#define NTIC       2046                 /* TIC entries 0..2045 (the table has 2048, 2047 is zpass.c's) */
#define NULL_TIC   NTIC                 /* what an application's shader samples where no texture is set */
#define MAX_LEVELS 13                   /* 4096 x 4096 */
#define MAX_TSC    512
#define TS_ADDRESSW 25                  /* D3DTSS_ADDRESSW (DX8; DX7's d3dtypes.h stops at 24) */

/* Direct3D's formats over the shared g3d_tex formats, and its sampler
 * states over g3d_tex's sampler (texmap.h, portable and host-tested:
 * hal32/tests/test_texmap.c); the numbers there are the DDK headers'. */
#define fmts texmap_fmts
#define NFMT TEXMAP_NFMT
#define BUMP TM_BUMP
#define CONV_L6V5U5 TM_CONV_L6V5U5
#define CONV_P8 TM_CONV_P8
typedef char texmap_numbers[(TM_ADDR_WRAP == D3DTADDRESS_WRAP && TM_ADDR_MIRROR == D3DTADDRESS_MIRROR &&
                             TM_ADDR_CLAMP == D3DTADDRESS_CLAMP && TM_ADDR_BORDER == D3DTADDRESS_BORDER &&
                             TM_TFG_POINT == D3DTFG_POINT && TM_TFG_LINEAR == D3DTFG_LINEAR &&
                             TM_TFG_ANISOTROPIC == D3DTFG_ANISOTROPIC && TM_TFN_POINT == D3DTFN_POINT &&
                             TM_TFN_LINEAR == D3DTFN_LINEAR && TM_TFN_ANISOTROPIC == D3DTFN_ANISOTROPIC &&
                             TM_TFP_NONE == D3DTFP_NONE && TM_TFP_POINT == D3DTFP_POINT &&
                             TM_TFP_LINEAR == D3DTFP_LINEAR && TM_FMT_L6V5U5 == D3DFMT_L6V5U5 &&
                             TM_FMT_Q8W8V8U8 == D3DFMT_Q8W8V8U8 && TM_FMT_V16U16 == D3DFMT_V16U16 &&
                             TM_FOURCC('D', 'X', 'T', '1') == MAKEFOURCC('D', 'X', 'T', '1') &&
                             MAX_LEVELS == G3D_TEX_MAX_LEVELS) ? 1 : -1];

typedef struct {
    SURFREC *lvl[MAX_LEVELS];           /* face 0 (2D: the texture); lvl[0] == NULL: a free record */
    DWORD nlvl, nface, fmt;
    DWORD depth;                        /* a volume: level 0's slices, 0 = not one */
    DWORD cube;                         /* faces 1..5: cubes[cube - 1], 0 = none */
    DWORD bo, bytes;                    /* the copy's BO and its size (counted in vid_gpu_used); 0 = no copy */
    u64   gpu;
    DWORD tic;                          /* TIC entry + 1, 0 = none */
    DWORD seq;                          /* the fence after which no queued work reads the copy (0 = none; d3dtex_drawn) */
    DWORD used;                         /* use_tick at its last lookup: the copies' least recently used */
    DWORD pal_gen;                      /* P8: the palette generation the copy holds (pal.c), 0 = none yet */
} TEX;

static TEX tex[MAX_TEX];
static SURFREC *cubes[MAX_CUBE][5 * MAX_LEVELS];  /* face f (1..5) level l at (f - 1) * MAX_LEVELS + l */
static struct slots live;               /* tex[] in use: lvl[0] not NULL */
static DWORD use_tick;

static SURFREC **lvl_at(const TEX *t, DWORD f, DWORD l)
{
    return f ? &cubes[t->cube - 1][(f - 1) * MAX_LEVELS + l] : (SURFREC **)&t->lvl[l];
}
#define LVL(t, f, l) (*lvl_at((t), (f), (l)))

/* The TIC entries: owner (record index + 1, 0 = free), the fence of the
 * entry's last draw, and a list in order of the binds (tic_next from the
 * sentinel NTIC is the least recently bound) */
static DWORD tic_owner[NTIC], tic_seq[NTIC];
static WORD tic_prev[NTIC + 1], tic_next[NTIC + 1];
static TEX *cur[FF_MAX_STAGES];         /* the texture each stage looked up last: the draw being built */
static DWORD n_tic_taken, n_copy_dropped;

static DWORD tsc_tab[MAX_TSC][8], n_tsc;
static DWORD bound_tic[FF_MAX_STAGES], bound_tsc[FF_MAX_STAGES];
static BOOL flush_needed;
static BOOL null_tic;                   /* NULL_TIC is written */
static DWORD n_created, n_uploads;

/* the format of the texture's copy as the 3D engine samples it */
static const struct g3d_tex_fmt *hw_fmt(const TEX *t) { return &g3d_tex_fmts[fmts[t->fmt].hw]; }

/* level l of the block-linear copy (g3d_tex: Mesa's 2D miptree from level
 * 0's size, which create() made each level's surface follow): its offset
 * in a face, tile mode, size in blocks and pitch */
static DWORD level(const TEX *t, DWORD l, struct g3d_tex_level *lv)
{
    if (t->depth) return g3d_tex_level3d(hw_fmt(t), LVL(t, 0, 0)->width, LVL(t, 0, 0)->height, t->depth, l, lv);
    return g3d_tex_level(hw_fmt(t), LVL(t, 0, 0)->width, LVL(t, 0, 0)->height, l, lv);
}

/* bytes from one cube face to the next (Mesa's layer_stride) */
static DWORD face_stride(const TEX *t)
{
    return g3d_tex_face_stride(hw_fmt(t), LVL(t, 0, 0)->width, LVL(t, 0, 0)->height, t->nlvl);
}

static DWORD format_of(LPDDRAWI_DDRAWSURFACE_LCL s, const SURFREC *r)
{
    DWORD i, rmask, amask;
    if (r->fourcc) {
        for (i = 0; i < NFMT; i++)
            if (fmts[i].fourcc == r->fourcc || (r->fourcc == D3DFMT_L6V5U5 && fmts[i].conv == CONV_L6V5U5)) return i;
        return NFMT;
    }
    if ((s->dwFlags & DDRAWISURF_HASPIXELFORMAT) && (s->lpGbl->ddpfSurface.dwFlags & DDPF_BUMPDUDV)) {
        const DDPIXELFORMAT *pf = &s->lpGbl->ddpfSurface;
        DWORD lum = (pf->dwFlags & DDPF_BUMPLUMINANCE) ? pf->dwBumpLuminanceBitMask : 0;
        for (i = 0; i < NFMT; i++)
            if (fmts[i].fourcc == BUMP && fmts[i].bpp == pf->dwBumpBitCount && fmts[i].rmask == pf->dwBumpDuBitMask &&
                fmts[i].amask == lum)
                return i;
        return NFMT;
    }
    if (s->dwFlags & DDRAWISURF_HASPIXELFORMAT) {
        const DDPIXELFORMAT *pf = &s->lpGbl->ddpfSurface;
        if ((pf->dwFlags & DDPF_PALETTEINDEXED8) && r->bpp == 8 && hal_pal_on) {      /* P8: the last row */
            for (i = 0; i < NFMT; i++)
                if (fmts[i].fourcc == TM_PAL8) return i;
            return NFMT;
        }
        if (!(pf->dwFlags & DDPF_RGB) || (pf->dwFlags & (DDPF_PALETTEINDEXED8 | DDPF_FOURCC))) return NFMT;
        rmask = pf->dwRBitMask;
        amask = (pf->dwFlags & DDPF_ALPHAPIXELS) ? pf->dwRGBAlphaBitMask : 0;
    } else {                            /* the display's format */
        rmask = r->bpp == 16 ? 0xF800 : 0x00FF0000;
        amask = 0;
    }
    for (i = 0; i < NFMT; i++)
        if (!fmts[i].fourcc && fmts[i].bpp == r->bpp && fmts[i].rmask == rmask && fmts[i].amask == amask) return i;
    return NFMT;
}

/* a level's texels (a volume's narrow end gets smaller in depth only) */
static DWORD level_texels(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    DWORD d = vol_depth(s);
    return (DWORD)s->lpGbl->wWidth * s->lpGbl->wHeight * (d ? d : 1);
}

/* the next smaller mip level DirectDraw attached to s */
static LPDDRAWI_DDRAWSURFACE_LCL next_level(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    LPATTACHLIST a;
    for (a = s->lpAttachList; a; a = a->lpLink)
        if (a->lpAttached && a->lpAttached != s && (a->lpAttached->ddsCaps.dwCaps & DDSCAPS_MIPMAP) &&
            level_texels(a->lpAttached) < level_texels(s))
            return a->lpAttached;
    return NULL;
}

/* Has queued work stopped reading what the fence seq guards? A seq
 * after the last kick is in the pushbuffer still: kicked first. */
static void seq_wait(DWORD seq, int site)
{
    if (!seq || !chan_ready()) return;
    if ((LONG)(seq - blk->halLastSeq) > 0 && !chan_submit()) return;
    chan_wait(seq, site);
}

static BOOL seq_passed(DWORD seq)
{
    return !seq || !chan_ready() || ((LONG)(seq - blk->halLastSeq) <= 0 && chan_passed(seq));
}

/* the fence of what is in the pushbuffer now (0 is no fence) */
static DWORD next_seq(void)
{
    return blk->halLastSeq + 1 ? blk->halLastSeq + 1 : 1;
}

static BOOL in_draw(const TEX *t)
{
    DWORD k;
    for (k = 0; k < FF_MAX_STAGES; k++)
        if (cur[k] == t) return TRUE;
    return FALSE;
}

static void tic_unlink(DWORD e)
{
    tic_next[tic_prev[e]] = tic_next[e];
    tic_prev[tic_next[e]] = tic_prev[e];
}

/* e becomes the most recently bound entry (head: the least recently bound one) */
static void tic_touch(DWORD e, BOOL head)
{
    DWORD at = head ? tic_next[NTIC] : NTIC;    /* insert before it */
    tic_unlink(e);
    tic_next[e] = at;
    tic_prev[e] = tic_prev[at];
    tic_next[tic_prev[at]] = e;
    tic_prev[at] = e;
}

static void tic_init(void)
{
    DWORD e;
    for (e = 0; e <= NTIC; e++) {
        tic_next[e] = (WORD)(e == NTIC ? 0 : e + 1);
        tic_prev[e] = (WORD)(e == 0 ? NTIC : e - 1);
    }
    ZeroMemory(tic_owner, sizeof tic_owner);
    ZeroMemory(tic_seq, sizeof tic_seq);
}

/* t gives its TIC entry back; the entry's fence still guards it */
static void tic_release(TEX *t)
{
    DWORD e;
    if (!t->tic) return;
    e = t->tic - 1;
    tic_owner[e] = 0;
    t->tic = 0;
    tic_touch(e, TRUE);                 /* free entries are taken first */
}

/* the copy goes (its TIC entry too); the surfaces keep the texels, and
 * the next bind makes it again */
static void copy_drop(TEX *t, int site)
{
    struct nv50_bo_free_in in;
    DWORD k, l;
    if (!t->bo) return;
    seq_wait(t->seq, site);
    tic_release(t);
    ZeroMemory(&in, sizeof in);
    in.handle = t->bo;
    vxd_call(NV50_IOCTL_BO_FREE, &in, sizeof in, NULL, 0);
    vid_gpu_used -= t->bytes;
    t->bo = t->bytes = 0;
    t->gpu = 0;
    t->seq = 0;
    for (k = 0; k < t->nface; k++)
        for (l = 0; l < t->nlvl; l++) LVL(t, k, l)->cpu_written = TRUE;     /* all of it up again */
}

static void free_slot(DWORD i)
{
    TEX *t = &tex[i];
    DWORD k, l;
    copy_drop(t, PW_TEXFREE);           /* no queued draw samples it any more */
    for (k = 0; k < t->nface; k++)
        for (l = 0; l < t->nlvl; l++)
            if (LVL(t, k, l)) LVL(t, k, l)->tex_slot = 0;
    if (t->cube) ZeroMemory(cubes[t->cube - 1], sizeof cubes[0]);
    for (k = 0; k < FF_MAX_STAGES; k++)
        if (cur[k] == t) cur[k] = NULL;
    ZeroMemory(t, sizeof *t);
    slots_freed(&live, i);
    while (live.top && !tex[live.top - 1].lvl[0]) live.top--;
}

/* a surface goes away: so does the texture it is a level of */
void d3dtex_forget(SURFREC *r)
{
    if (r->tex_slot && r->tex_slot <= MAX_TEX) free_slot(r->tex_slot - 1);
}

/* The GPU budget is short by `need` bytes (vid_gpu_room): copies go, the
 * least recently used first, until it fits or none is left that the draw
 * being built does not use. */
void d3dtex_evict(DWORD need)
{
    DWORD i, n = 0, freed = 0;
    static DWORD n_log;
    while ((u64)vid_gpu_used + need > vid_gpu_total()) {
        TEX *v = NULL;
        for (i = 0; i < live.top; i++)
            if (tex[i].bo && !in_draw(&tex[i]) && (!v || (LONG)(tex[i].used - v->used) < 0)) v = &tex[i];
        if (!v) break;
        freed += v->bytes;
        copy_drop(v, PW_TEXFREE);
        n++;
    }
    n_copy_dropped += n;
    if (n && n_log++ < 8)
        hal_log("textures: copies dropped: %lu (%lu KB) for %lu KB in the GPU's budget: %lu of %lu MB in use; %lu dropped "
                "so far, made again at their next draw%s", n, freed >> 10, need >> 10, vid_gpu_used >> 20,
                vid_gpu_total() >> 20, n_copy_dropped, n_log == 8 ? " (not logged again)" : "");
}

/* the 3D context's tables are gone (d3dhw_fini) or new (d3dhw_ready) */
/* The GPU wrote a surface that may be sampled later (a render target
 * switched away from, a 2D blit, TEXBLT, a clear): the texture cache can
 * hold its old texels, so the next bind flushes it (TIC/TSC flush,
 * GRAPH_SERIALIZE, TEX_CACHE_CTL 0x20 in g3d_tex_flush). Mesa does the same
 * for a bound texture with NOUVEAU_BUFFER_STATUS_GPU_WRITING (nv50_tex.c
 * nv50_validate_tic). (Not the cause of 3DMark2001's APS water blocks:
 * those stay with a flush before every draw, docs/history/hardware-2026-12-13.md 2026-11-08.) */
void d3dtex_gpu_written(void)
{
    flush_needed = TRUE;
}

void d3dtex_reset(void)
{
    DWORD i;
    for (i = 0; i < live.top; i++)
        if (tex[i].lvl[0]) free_slot(i);
    tic_init();
    n_tsc = 0;
    null_tic = FALSE;
    for (i = 0; i < FF_MAX_STAGES; i++) bound_tic[i] = bound_tsc[i] = ~0ul;
    flush_needed = TRUE;
}

/* the binding cache no longer says what the hardware has */
void d3dtex_unbind(void)
{
    DWORD i;
    for (i = 0; i < FF_MAX_STAGES; i++) bound_tic[i] = bound_tsc[i] = ~0ul;
}

/* face k of a DX7 cube map whose root (+X) is s */
static LPDDRAWI_DDRAWSURFACE_LCL cube_face(LPDDRAWI_DDRAWSURFACE_LCL s, DWORD k)
{
    LPATTACHLIST a;
    DWORD want = DDSCAPS2_CUBEMAP_POSITIVEX << k;
    if (!k) return s;
    for (a = s->lpAttachList; a; a = a->lpLink)
        if (a->lpAttached && a->lpAttached->lpSurfMore && (a->lpAttached->lpSurfMore->ddsCapsEx.dwCaps2 & want))
            return a->lpAttached;
    return NULL;
}

static BOOL is_cube(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    return s->lpSurfMore && (s->lpSurfMore->ddsCapsEx.dwCaps2 & DDSCAPS2_CUBEMAP);
}

/* TIC entry `entry` for texture t (g3d_tic_entry: Mesa's
 * nv50_create_texture_view, block-linear, class > NV50_3D), its copy at
 * t->gpu, 2D or a cube, all its levels. Written only while no queued
 * work reads the entry (tic_take); the next bind flushes the TIC cache. */
static void tic_write(DWORD entry, const TEX *t)
{
    u32 *e = (u32 *)(d3dhw_txc_cpu() + entry * 32);
    struct g3d_tex_level l0;
    struct g3d_tic d;
    level(t, 0, &l0);
    d.tic0 = hw_fmt(t)->tic0;
    d.addr = t->gpu;
    d.target = t->depth ? G3D_TEX_3D : t->nface == 6 ? G3D_TEX_CUBE : G3D_TEX_2D;
    d.depth = t->depth;
    d.tile_mode = l0.tile_mode;
    d.width = LVL(t, 0, 0)->width;
    d.height = LVL(t, 0, 0)->height;
    d.levels = t->nlvl;
    g3d_tic_entry(e, &d);
    (void)*(volatile u32 *)&e[7];
    flush_needed = TRUE;
}

/* A TIC entry for t, which has its copy: a free one, else the least
 * recently bound one no queued work reads and the draw being built does
 * not use (its texture loses it), else, when every entry is read by
 * queued work, the least recently bound one after waiting for it. */
static void tic_take(TEX *t)
{
    DWORD e = tic_next[NTIC], n, k, wait = NTIC;
    static DWORD n_waits;
    for (n = 0; n < NTIC; n++, e = tic_next[e]) {
        if (tic_owner[e] && in_draw(&tex[tic_owner[e] - 1])) continue;
        if (wait == NTIC) wait = e;
        if (seq_passed(tic_seq[e])) break;
    }
    if (n == NTIC) {                    /* in queued work, every one: the oldest */
        e = wait;
        if (n_waits++ < 4) hal_log("textures: every TIC entry is in queued work: waiting for entry %lu", e);
        seq_wait(tic_seq[e], PW_TEXFREE);
    }
    if (tic_owner[e]) {
        tex[tic_owner[e] - 1].tic = 0;
        n_tic_taken++;
    }
    tic_owner[e] = (DWORD)(t - tex) + 1;
    t->tic = e + 1;
    tic_write(e, t);
    for (k = 0; k < FF_MAX_STAGES; k++)
        if (bound_tic[k] == e) bound_tic[k] = ~0ul;     /* bound again after the flush */
    tic_touch(e, FALSE);
}

/* Why the last create() or copy_make() failed: the reason for the stage's
 * log line, and each reason once in full (texture_failed). */
enum { TF_FORMAT, TF_LEVELS, TF_CUBE, TF_MEMORY, TF_ALLOC, TF_N };
static DWORD tf_why;
static BOOL tf_first(DWORD why)
{
    static BOOL said[TF_N];
    BOOL first = !said[why];
    tf_why = why;
    said[why] = TRUE;
    return first;
}
#define TF_LOG "texture not made (logged once for this reason): "

/* t's block-linear copy, in the GPU's budget (copies the least recently
 * used textures give up when it is short: d3dtex_evict through
 * vid_gpu_room), every level marked for upload */
static BOOL copy_make(TEX *t)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    SURFREC *top = LVL(t, 0, 0);
    DWORD e, k, l, tries;
    ZeroMemory(&in, sizeof in);
    in.size = ((t->depth ? g3d_tex_size3d(hw_fmt(t), top->width, top->height, t->depth, t->nlvl)
                         : g3d_tex_size(hw_fmt(t), top->width, top->height, t->nlvl, t->nface)) + 4095) & ~4095ul;
    in.align = 4096;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.layout = NV50_BO_LAYOUT_BLOCK;
    in.memtype = G3D_TEX_KIND;          /* nv50_mt_choose_storage_type: colour, 32 bits and less */
    for (tries = 0;; tries++) {
        if (!vid_gpu_room((DWORD)in.size)) {
            if (tf_first(TF_MEMORY)) hal_log(TF_LOG "%lux%lu %s, %lu levels: its copy (%lu KB) does not fit the GPU's budget, "
                           "%lu of %lu MB in use after dropping the copies the draw does not use",
                           top->width, top->height, fmts[t->fmt].name, t->nlvl, (DWORD)(in.size >> 10),
                           vid_gpu_used >> 20, vid_gpu_total() >> 20);
            return FALSE;
        }
        ZeroMemory(&out, sizeof out);
        if ((e = vxd_call(NV50_IOCTL_BO_ALLOC, &in, sizeof in, &out, sizeof out)) == 0 && out.handle) break;
        if (tries) {
            if (tf_first(TF_ALLOC)) hal_log(TF_LOG "%lux%lu %s, %lu levels: BO_ALLOC of its copy (%lu KB): error %lu", top->width,
                           top->height, fmts[t->fmt].name, t->nlvl, (DWORD)(in.size >> 10), e);
            return FALSE;
        }
        d3dtex_evict((DWORD)in.size);   /* the heap is fuller than the budget says: room once more */
    }
    t->bo = out.handle;
    vxd_bo_own(t->bo);                  /* the drawing process's, whose texture it is (hal.h) */
    t->gpu = out.gpu;
    t->bytes = (DWORD)out.size;
    vid_gpu_used += t->bytes;
    for (k = 0; k < t->nface; k++)
        for (l = 0; l < t->nlvl; l++) LVL(t, k, l)->cpu_written = TRUE;    /* everything goes up once */
    return TRUE;
}

/* The record of the texture whose top level is s (top) and its copy:
 * the levels and faces that are surfaces of ours of the sizes Mesa's
 * layout gives them. NULL with tf_why when it cannot be sampled. */
static TEX *create(LPDDRAWI_DDRAWSURFACE_LCL s, SURFREC *top)
{
    LPDDRAWI_DDRAWSURFACE_LCL l = s;
    DWORD i, f = format_of(s, top), k, n;
    TEX *t;
    if (f == NFMT) {
        const DDPIXELFORMAT *pf = &s->lpGbl->ddpfSurface;
        if (tf_first(TF_FORMAT)) hal_log(TF_LOG "%lux%lu: its format is not one the driver samples (%lu bpp, pixel format flags "
                       "%08lx, FourCC %08lx, masks %08lx %08lx %08lx %08lx)", top->width, top->height, top->bpp,
                       (s->dwFlags & DDRAWISURF_HASPIXELFORMAT) ? pf->dwFlags : 0, top->fourcc,
                       pf->dwRBitMask, pf->dwGBitMask, pf->dwBBitMask, pf->dwRGBAlphaBitMask);
        return NULL;
    }
    for (i = live.low; i < live.top && tex[i].lvl[0]; i++)
        ;
    live.low = i;
    if (i == MAX_TEX) {                 /* cannot happen: as many records as surfaces */
        if (tf_first(TF_MEMORY)) hal_log(TF_LOG "%lux%lu: no texture record left (%u)", top->width, top->height, MAX_TEX);
        return NULL;
    }
    t = &tex[i];
    ZeroMemory(t, sizeof *t);
    t->fmt = f;
    t->depth = top->depth;
    if (t->depth && (fmts[f].conv || is_cube(s))) {     /* never offered (init.c fmt8) */
        ZeroMemory(t, sizeof *t);
        if (tf_first(TF_FORMAT)) hal_log(TF_LOG "%lux%lux%lu %s: not a volume texture's format", top->width, top->height,
                                         top->depth, fmts[f].name);
        return NULL;
    }
    /* the levels, as long as each is a surface of ours with the size
     * Mesa's layout gives it (u_minify) */
    while (l && t->nlvl < MAX_LEVELS) {
        SURFREC *r = surf_of(l->lpGbl);
        DWORD want_w = top->width >> t->nlvl, want_h = top->height >> t->nlvl,
              want_d = top->depth >> t->nlvl;
        if (!want_w) want_w = 1;
        if (top->depth && !want_d) want_d = 1;
        if (!want_h) want_h = 1;
        if (!r || r->zeta || r->bpp != top->bpp || r->fourcc != top->fourcc || r->width != want_w ||
            r->height != want_h || r->depth != want_d ||
            (r->tex_slot && r->tex_slot != i + 1)) {
            static DWORD n_cut;
            if (r && t->nlvl && r->tex_slot && r->tex_slot != i + 1 && n_cut++ < 16)
                hal_log("texture %lux%lu: level %lu (%lux%lu) is already the top of a texture of its own (set as a "
                        "texture before this one was sampled): this one keeps %lu levels", top->width, top->height,
                        t->nlvl, r->width, r->height, t->nlvl);
            break;
        }
        t->lvl[t->nlvl++] = r;
        l = next_level(l);
    }
    if (!t->nlvl) {
        ZeroMemory(t, sizeof *t);
        if (tf_first(TF_LEVELS)) hal_log(TF_LOG "%lux%lu %s: its top level is not a surface the driver made", top->width, top->height,
                       fmts[f].name);
        return NULL;
    }
    t->nface = 1;
    if (is_cube(s)) {                   /* the other five faces, each with the same chain */
        for (k = 0; k < MAX_CUBE && cubes[k][0]; k++)
            ;
        if (k == MAX_CUBE) {            /* cannot happen: a cube has six surfaces or more */
            ZeroMemory(t, sizeof *t);
            if (tf_first(TF_CUBE)) hal_log(TF_LOG "cube map %lux%lu: no cube record left (%u)", top->width, top->height, MAX_CUBE);
            return NULL;
        }
        t->cube = k + 1;
        for (k = 1; k < 6; k++) {
            l = cube_face(s, k);
            for (n = 0; l && n < t->nlvl; n++) {
                SURFREC *r = surf_of(l->lpGbl);
                if (!r || r->width != LVL(t, 0, n)->width || r->height != LVL(t, 0, n)->height || r->bpp != top->bpp ||
                    (r->tex_slot && r->tex_slot != i + 1))
                    break;
                LVL(t, k, n) = r;
                l = next_level(l);
            }
            if (n < t->nlvl) {
                ZeroMemory(cubes[t->cube - 1], sizeof cubes[0]);
                ZeroMemory(t, sizeof *t);
                if (tf_first(TF_CUBE)) hal_log(TF_LOG "cube map %lux%lu: face %lu incomplete", top->width, top->height, k);
                return NULL;
            }
        }
        t->nface = 6;
    }
    if (!copy_make(t)) {
        if (t->cube) ZeroMemory(cubes[t->cube - 1], sizeof cubes[0]);
        ZeroMemory(t, sizeof *t);
        return NULL;
    }
    for (k = 0; k < t->nface; k++)
        for (n = 0; n < t->nlvl; n++) LVL(t, k, n)->tex_slot = i + 1;
    slots_took(&live, i);
    n_created++;
    if (fmts[f].fourcc == BUMP || fmts[f].hw == G3D_TF_RGBA8_SNORM || fmts[f].hw == G3D_TF_DUDV16 || t->nface == 6) {
        static DWORD n_sig;             /* signed formats and cubes (phase 6 bring-up): past the log budget */
        if (n_sig++ < 32) hal_log("texture %lu: %lux%lu %s%s, %lu levels, record %lu", n_created, top->width, top->height,
                                  fmts[f].name, t->nface == 6 ? " cube" : "", t->nlvl, i);
    } else
    D3D_LOG("texture %lu: %lux%lu %s%s, %lu levels, record %lu, %lu KB at %08lx", n_created, top->width, top->height,
            fmts[f].name, t->nface == 6 ? " cube" : "", t->nlvl, i, t->bytes >> 10, (DWORD)t->gpu);
    return t;
}

/* a stage whose texture does not resolve samples nothing (the stage
 * passes CURRENT on): logged once per context and handle (2026-11-07,
 * looking for 3DMark2001's black objects) */
static void miss(D3DCTX *c, DWORD stage, const char *why)
{
    static struct { DWORD ctx, handle; } seen[64];
    static DWORD n;
    DWORD i;
    for (i = 0; i < n; i++)
        if (seen[i].ctx == c->id && seen[i].handle == c->tex_handle[stage]) return;
    if (n < 64) { seen[n].ctx = c->id; seen[n].handle = c->tex_handle[stage]; n++; }
    else return;
    hal_log("ctx %lu stage %lu texture handle %lu: %s", c->id, stage, c->tex_handle[stage], why);
}

static const char *const tf_text[TF_N] = {
    "not drawn: its format is not one the driver samples",
    "not drawn: its top level is not a surface of the driver's",
    "not drawn: a cube face or level set before its cube was sampled, or an incomplete cube",
    "not drawn: no room for its copy in video memory",
    "not drawn: its copy's allocation failed",
};

/* the stage's texture with its copy, the draw's from now on (cur) */
static TEX *tex_of(D3DCTX *c, DWORD stage, LPDDRAWI_DDRAWSURFACE_LCL *lcl)
{
    SURFREC *r;
    TEX *t;
    if (c->tex_gen[stage] != d3d_handle_gen) {  /* the handle table changed: look it up again */
        c->tex_lcl[stage] = c->tex_handle[stage] ? d3d_surface(c->ddlcl, c->tex_handle[stage]) : NULL;
        c->tex_gen[stage] = d3d_handle_gen;
    }
    *lcl = c->tex_lcl[stage];
    if (!*lcl || !(r = surf_of((*lcl)->lpGbl))) {
        miss(c, stage, *lcl ? "not a surface of ours"
                       : c->tex_handle[stage] ? "no such handle"
                       : "no texture (handle 0: also what DX7 binds for a mip level or cube face set on its own)");
        return NULL;
    }
    if (r->tex_slot && r->tex_slot <= MAX_TEX && tex[r->tex_slot - 1].lvl[0] == r) {
        t = &tex[r->tex_slot - 1];
        if (!t->bo && !copy_make(t)) {
            miss(c, stage, tf_text[tf_why]);
            return NULL;
        }
    } else if (r->tex_slot) {
        /* A lower level or cube face of another texture on its own. No
         * runtime hands one over: DX7's SetTexture of a mip level or a
         * cube face succeeds and binds texture handle 0 (the "no texture"
         * line above; d3dtest, the card 2026-11-10), D3D8's takes only whole
         * textures. Only a handle of an older interface could; not drawn. */
        miss(c, stage, "a lower level or cube face of another texture: not a texture on its own, not drawn");
        return NULL;
    } else if (!(t = create(*lcl, r))) {
        miss(c, stage, tf_text[tf_why]);
        return NULL;
    }
    t->used = ++use_tick;
    if (stage < FF_MAX_STAGES) cur[stage] = t;
    return t;
}

/* the stage's texture as the 3D engine samples it (made here): IR_TEX_2D,
 * IR_TEX_CUBE, IR_TEX_3D, or 0 for none */
DWORD d3dtex_target(D3DCTX *c, DWORD stage)
{
    LPDDRAWI_DDRAWSURFACE_LCL lcl;
    TEX *t = stage < FF_MAX_STAGES ? tex_of(c, stage, &lcl) : NULL;
    return !t ? 0 : t->depth ? IR_TEX_3D : t->nface == 6 ? IR_TEX_CUBE : IR_TEX_2D;
}

/* Colour keying (D3DRENDERSTATE_COLORKEYENABLE, shader/frontend/design.md
 * "Colour keying"): does the stage's texture have a source colour key, and its
 * range for the pixel program (texconv_ckey). DirectDraw keeps the key in the
 * surface's local (DDSD_CKSRCBLT at CreateSurface, SetColorKey later),
 * so this is read at every draw that keys. Keys on the top level, in
 * RGB formats (masks from the pixel format, or the display's); a key on
 * another format (bump, DXT) is logged once and not applied. */
BOOL d3dtex_ckey(D3DCTX *c, DWORD stage, float lo[4], float hi[4])
{
    LPDDRAWI_DDRAWSURFACE_LCL lcl, live;
    u32 mask[4];
    TEX *t = stage < FF_MAX_STAGES ? tex_of(c, stage, &lcl) : NULL;
    if (!t) return FALSE;
    /* The handle table keeps a copy of the local taken at CreateSurfaceEx
     * (context.c); the key lives in the runtime's local, which pre-DX8
     * runtimes keep for the surface's life and DirectDraw updates on
     * SetColorKey. (2026-11-10, first VM run: read from the copy, no
     * keyed scene keyed.) */
    live = c->dxif < 4 ? d3d_surface_orig(c->ddlcl, c->tex_handle[stage]) : NULL;
    if (live) lcl = live;
    if (!(lcl->dwFlags & DDRAWISURF_HASCKEYSRCBLT)) {
        static DWORD n_nokey;
        if (n_nokey++ < 4)
            hal_log("ctx %lu: COLORKEYENABLE on, stage %lu texture handle %lu has no source colour key (local %s, flags "
                    "%08lx, key %08lx..%08lx)", c->id, stage, c->tex_handle[stage], live ? "the runtime's" : "our copy",
                    lcl->dwFlags, lcl->ddckCKSrcBlt.dwColorSpaceLowValue, lcl->ddckCKSrcBlt.dwColorSpaceHighValue);
        return FALSE;
    }
    if (fmts[t->fmt].conv == CONV_P8) {
        /* P8: the key is an index; its entry in the copy is the key colour,
         * all four channels (the copy's alpha is 0xff without an alpha
         * palette). Another entry of that colour is discarded too, logged
         * once (docs/history/plans/paletted.md R3) */
        static DWORD n_dup, n_range, scanned;
        DWORD gen, k = lcl->ddckCKSrcBlt.dwColorSpaceLowValue & 0xFF, i, dup = 0;
        const u32 *pal = d3dpal_of(LVL(t, 0, 0), &gen);
        u32 key = pal[k];
        if (lcl->ddckCKSrcBlt.dwColorSpaceHighValue != lcl->ddckCKSrcBlt.dwColorSpaceLowValue && n_range++ < 4)
            hal_log("colour key %08lx..%08lx on a P8 texture: index %lu alone keyed", lcl->ddckCKSrcBlt.dwColorSpaceLowValue,
                    lcl->ddckCKSrcBlt.dwColorSpaceHighValue, k);
        if (!n_dup && gen != scanned) {      /* each palette generation once, until one is found */
            scanned = gen;
            for (i = 0; i < 256; i++) dup += i != k && pal[i] == key;
            if (dup) {
                n_dup++;
                hal_log("colour key index %lu of a P8 texture: %lu other entries have its colour %08lx, their texels "
                        "are not drawn either (logged once)", k, dup, key);
            }
        }
        mask[0] = 0x00FF0000;
        mask[1] = 0x0000FF00;
        mask[2] = 0x000000FF;
        mask[3] = 0xFF000000;
        texconv_ckey(key, key, mask, lo, hi);
        return TRUE;
    }
    if (lcl->dwFlags & DDRAWISURF_HASPIXELFORMAT) {
        const DDPIXELFORMAT *pf = &lcl->lpGbl->ddpfSurface;
        if (!(pf->dwFlags & DDPF_RGB) || (pf->dwFlags & (DDPF_FOURCC | DDPF_PALETTEINDEXED8 | DDPF_BUMPDUDV))) {
            static DWORD n_log;
            if (n_log++ < 4) hal_log("colour key %08lx on a %s texture: not applied (RGB formats only)",
                                     lcl->ddckCKSrcBlt.dwColorSpaceLowValue, fmts[t->fmt].name);
            return FALSE;
        }
        mask[0] = pf->dwRBitMask;
        mask[1] = pf->dwGBitMask;
        mask[2] = pf->dwBBitMask;
        mask[3] = (pf->dwFlags & DDPF_ALPHAPIXELS) ? pf->dwRGBAlphaBitMask : 0;
    } else if (LVL(t, 0, 0)->bpp == 16) {      /* the display's format */
        mask[0] = 0xF800; mask[1] = 0x07E0; mask[2] = 0x001F; mask[3] = 0;
    } else {
        mask[0] = 0x00FF0000; mask[1] = 0x0000FF00; mask[2] = 0x000000FF; mask[3] = 0;
    }
    texconv_ckey(lcl->ddckCKSrcBlt.dwColorSpaceLowValue, lcl->ddckCKSrcBlt.dwColorSpaceHighValue, mask, lo, hi);
    return TRUE;
}

/* The stage's sampler as an entry of the TSC cache: texmap_sampler turns
 * the D3D states into g3d_tex's sampler, g3d_tsc_entry makes the words
 * (Mesa's nv50_sampler_state_create). dbg: PsDebug's sampler bits for
 * this draw (d3d.h D3D_PSDBG_*). cube: the stage's texture is a cube
 * map. Its faces are clamped to the edge on every axis whatever the
 * address states say: D3D cube maps filter within a face, and with WRAP
 * linear filtering on this card pulls in the same face's opposite edge
 * (docs/hw/3d.md "Cube maps"; d3d8test "cube map: WRAP addressing renders
 * as CLAMP_TO_EDGE"). The driver's settings may force anisotropic
 * filtering (api.h settings.aniso, texmap.h), read through hal_settings,
 * so a change reaches a running game within HAL_SETTINGS_MS. */
static DWORD sampler(const D3DCTX *c, DWORD stage, DWORD dbg, BOOL cube, BOOL volume)
{
    const DWORD *s = c->ts[stage];
    struct texmap_ts in;
    struct g3d_sampler g;
    u32 k[8];
    DWORD i, *w;
    in.address_u = s[D3DTSS_ADDRESSU];
    in.address_v = s[D3DTSS_ADDRESSV];
    in.address_w = s[TS_ADDRESSW];
    in.mag = s[D3DTSS_MAGFILTER];
    in.min = s[D3DTSS_MINFILTER];
    in.mip = s[D3DTSS_MIPFILTER];
    in.max_anisotropy = s[D3DTSS_MAXANISOTROPY];
    in.lod_bias = s[D3DTSS_MIPMAPLODBIAS];
    in.max_mip_level = s[D3DTSS_MAXMIPLEVEL];
    in.border = s[D3DTSS_BORDERCOLOR];
    texmap_sampler(&g, &in, (dbg & D3D_PSDBG_POINT) != 0, (dbg & D3D_PSDBG_CLAMP) != 0, cube,
                   volume ? 0 : hal_settings(FALSE)->aniso);
    if (volume) g.max_aniso = 1;        /* not offered for them (caps8) */
    g3d_tsc_entry(k, &g);
    for (i = 0; i < n_tsc; i++)
        if (!memcmp(tsc_tab[i], k, sizeof k)) return i;
    if (n_tsc == MAX_TSC) {             /* full: start again once nothing queued uses an entry */
        chan_wait(blk->halLastSeq, PW_TEXFREE);
        n_tsc = 0;
        d3dtex_unbind();
    }
    i = n_tsc++;
    CopyMemory(tsc_tab[i], k, sizeof k);
    w = (DWORD *)(d3dhw_txc_cpu() + G3D_TSC_OFF + i * 32);
    CopyMemory(w, k, sizeof k);
    (void)*(volatile DWORD *)&w[7];
    flush_needed = TRUE;
    return i;
}

/* ------------------------------------------------------------- TEXBLT */

/* where a surface's texels are for the CPU: pointer, row pitch, bytes per
 * block, block size; FALSE if it is nothing a texture copy can use */
static BOOL texels(LPDDRAWI_DDRAWSURFACE_LCL s, BYTE **p, DWORD *pitch, DWORD *bpb, DWORD *bw)
{
    LPDDRAWI_DDRAWSURFACE_GBL g = s->lpGbl;
    SURFREC *r = surf_of(g);
    DWORD bpp = (s->dwFlags & DDRAWISURF_HASPIXELFORMAT) ? format_bpp(&g->ddpfSurface) : blk->cur.bpp;
    if (!g->fpVidMem || !bpp || (r && r->zeta)) return FALSE;
    *p = (BYTE *)g->fpVidMem;
    *bw = 1;
    *bpb = bpp / 8;
    *pitch = (DWORD)g->lPitch;
    if ((s->dwFlags & DDRAWISURF_HASPIXELFORMAT) && (g->ddpfSurface.dwFlags & DDPF_FOURCC) &&
        is_dxt(g->ddpfSurface.dwFourCC)) {     /* not Q8W8V8U8 / V16U16: pixels with lPitch */
        *bw = 4;
        *bpb = bpp == 4 ? 8 : 16;
        *pitch = ((g->wWidth + 3) / 4) * *bpb;  /* rows of blocks packed (lPitch is the whole size) */
    }
    if (r) {                            /* ours: the GPU is done with it, drawings are in it */
        shadow_resolve(r);
        chan_wait(r->last_seq, PW_TEXBLT);
        *pitch = r->pitch;
    }
    return TRUE;
}

/* D3DDP2OP_TEXBLT (IDirect3DDevice7::Load): the rectangle of the source
 * texture to the point of the destination, in every mip level both have
 * (the rectangle halved per level); by the CPU, as the source is mostly
 * a system-memory texture. A destination handle of 0 asks to preload a
 * managed texture, which the runtime manages here: nothing to do. */
void d3dtex_blt(D3DCTX *c, const D3DHAL_DP2TEXBLT *b)
{
    LPDDRAWI_DDRAWSURFACE_LCL dst, src;
    LONG x = b->pDest.x, y = b->pDest.y, l = b->rSrc.left, t = b->rSrc.top, rr = b->rSrc.right, bb = b->rSrc.bottom;
    flush_needed = TRUE;                /* the copy writes texels the cache may hold */
    DWORD lv;
    if (!b->dwDDDestSurface) return;
    dst = d3d_surface(c->ddlcl, b->dwDDDestSurface);
    src = d3d_surface(c->ddlcl, b->dwDDSrcSurface);
    if (!dst || !src) {
        /* the destination keeps whatever its memory held (2026-11-14: the
         * texture released before it, when a handle had gone missing) */
        static DWORD n_lost;
        if (n_lost++ < 8)
            hal_log("ctx %lu: TEXBLT from handle %lu%s to handle %lu%s: not copied", c->id, b->dwDDSrcSurface,
                    src ? "" : " (no such handle)", b->dwDDDestSurface, dst ? "" : " (no such handle)");
        return;
    }
    if (rr <= l || bb <= t) {           /* an empty rectangle: the whole source */
        l = t = 0;
        rr = src->lpGbl->wWidth;
        bb = src->lpGbl->wHeight;
    }
    for (lv = 0; dst && src && lv < MAX_LEVELS; lv++) {
        BYTE *sp, *dp;
        DWORD spitch, dpitch, sbpb, dbpb, sbw, dbw, row, rows, k;
        SURFREC *dr = surf_of(dst->lpGbl);
        LONG w, h;
        if (!texels(src, &sp, &spitch, &sbpb, &sbw) || !texels(dst, &dp, &dpitch, &dbpb, &dbw) || sbpb != dbpb ||
            sbw != dbw)
            break;
        if (rr > (LONG)src->lpGbl->wWidth) rr = src->lpGbl->wWidth;
        if (bb > (LONG)src->lpGbl->wHeight) bb = src->lpGbl->wHeight;
        w = rr - l;
        h = bb - t;
        if (x + w > (LONG)dst->lpGbl->wWidth) w = (LONG)dst->lpGbl->wWidth - x;
        if (y + h > (LONG)dst->lpGbl->wHeight) h = (LONG)dst->lpGbl->wHeight - y;
        if (w <= 0 || h <= 0 || l < 0 || t < 0 || x < 0 || y < 0) break;
        row = ((DWORD)w + sbw - 1) / sbw * sbpb;
        rows = ((DWORD)h + sbw - 1) / sbw;
        PROF_BYTES(PB_CPUCOPY, row * rows);
        for (k = 0; k < rows; k++)
            CopyMemory(dp + ((DWORD)y / dbw + k) * dpitch + (DWORD)x / dbw * dbpb,
                       sp + ((DWORD)t / sbw + k) * spitch + (DWORD)l / sbw * sbpb, row);
        if (dr) {
            dr->cpu_written = TRUE;
            if (dr->sh_handle) dr->sh_lin_newer = TRUE;
        }
        /* the next level: half of everything */
        x /= 2; y /= 2; l /= 2; t /= 2;
        rr = (rr + 1) / 2;
        bb = (bb + 1) / 2;
        dst = next_level(dst);
        src = next_level(src);
    }
}

/* D3DDP2OP_VOLUMEBLT (UpdateTexture of a volume, and the runtime's own
 * copy of a managed one): a box of the source volume to a corner of the
 * destination, in every mip level both have, by the CPU like TEXBLT. */
void d3dtex_volume_blt(D3DCTX *c, const D3DHAL_DP2VOLUMEBLT *b)
{
    LPDDRAWI_DDRAWSURFACE_LCL dst = b->dwDDDestSurface ? d3d_surface(c->ddlcl, b->dwDDDestSurface) : NULL,
                              src = b->dwDDSrcSurface ? d3d_surface(c->ddlcl, b->dwDDSrcSurface) : NULL;
    struct vol_copy v;
    DWORD lv;
    static DWORD n_lost;
    flush_needed = TRUE;                /* the copy writes texels the cache may hold */
    if (!b->dwDDDestSurface) return;
    v.x0 = b->srcBox.Left;
    v.y0 = b->srcBox.Top;
    v.z0 = b->srcBox.Front;
    v.x1 = b->srcBox.Right;
    v.y1 = b->srcBox.Bottom;
    v.z1 = b->srcBox.Back;
    v.x = b->dwDestX;
    v.y = b->dwDestY;
    v.z = b->dwDestZ;
    D3D_LOG("VOLUMEBLT: handle %lu to handle %lu, box %lu,%lu,%lu - %lu,%lu,%lu to %lu,%lu,%lu", b->dwDDSrcSurface,
            b->dwDDDestSurface, (DWORD)v.x0, (DWORD)v.y0, (DWORD)v.z0, (DWORD)v.x1, (DWORD)v.y1, (DWORD)v.z1, (DWORD)v.x,
            (DWORD)v.y, (DWORD)v.z);
    if (!dst || !src || !vol_depth(dst) || !vol_depth(src)) {
        if (n_lost++ < 8)
            hal_log("ctx %lu: VOLUMEBLT from handle %lu to handle %lu: no such volume, not copied", c->id, b->dwDDSrcSurface,
                    b->dwDDDestSurface);
        return;
    }
    for (lv = 0; dst && src && lv < MAX_LEVELS; lv++) {
        struct vol_level s, t;
        BYTE *sp, *dp;
        DWORD sbpb, dbpb, sbw, dbw, spitch, dpitch, row, rows, y, z;
        u32 w, h, d;
        SURFREC *sr = surf_of(src->lpGbl), *dr = surf_of(dst->lpGbl);
        if (!texels(src, &sp, &spitch, &sbpb, &sbw) || !texels(dst, &dp, &dpitch, &dbpb, &dbw) || sbpb != dbpb || sbw != dbw)
            break;
        s.w = src->lpGbl->wWidth;
        s.h = src->lpGbl->wHeight;
        s.d = vol_depth(src);
        s.slice = sr ? sr->slice : (DWORD)src->lpGbl->lSlicePitch;
        t.w = dst->lpGbl->wWidth;
        t.h = dst->lpGbl->wHeight;
        t.d = vol_depth(dst);
        t.slice = dr ? dr->slice : (DWORD)dst->lpGbl->lSlicePitch;
        if (!vol_clip(&v, &s, &t, &w, &h, &d)) break;
        row = (w + sbw - 1) / sbw * sbpb;
        rows = (h + sbw - 1) / sbw;
        PROF_BYTES(PB_CPUCOPY, row * rows * d);
        for (z = 0; z < d; z++)
            for (y = 0; y < rows; y++)
                CopyMemory(dp + (v.z + z) * t.slice + (v.y / dbw + y) * dpitch + v.x / dbw * dbpb,
                           sp + (v.z0 + z) * s.slice + (v.y0 / sbw + y) * spitch + v.x0 / sbw * sbpb, row);
        if (dr) dr->cpu_written = TRUE;
        vol_next(&v);
        dst = next_level(dst);
        src = next_level(src);
    }
}

/* A level whose copy is not its texels (CONV_L6V5U5, CONV_P8): the CPU
 * converts the surface's rows into the vertex ring, in bands of at most
 * CONV_BAND bytes, and the 2D engine copies each band into its rows of
 * the block-linear copy. The surface is read through its CPU mapping
 * after the GPU is done writing it (a Blt): uncached video memory one row
 * at a time into a buffer with wide reads, then converted; a P8 texture's
 * system memory directly. pal: a P8 level's palette, G3D_TF_BGRA8 words
 * (g3d_pal_row). */
#define CONV_BAND (1u << 20)
static void upload_conv(TEX *t, SURFREC *r, const struct g3d_tex_level *lv, DWORD off, const u32 *pal)
{
    static BYTE row[4096 * 2];
    const struct g3d_tex_fmt *f = hw_fmt(t);
    DWORD w = lv->bx, h = lv->by, aligned = lv->pitch, sbytes = w * (fmts[t->fmt].bpp / 8), tm = lv->tile_mode;
    DWORD band = CONV_BAND / aligned, y0, y, n;
    if (sbytes > sizeof row) return;
    if (!band) band = 1;
    chan_wait(r->last_seq, PW_TEXCONV);
    for (y0 = 0; y0 < h; y0 += n) {
        u64 src;
        BYTE *dst;
        n = h - y0 < band ? h - y0 : band;
        if (!(dst = d3dhw_ring(aligned * n + 256, &src))) return;
        dst += (DWORD)((256 - (src & 255)) & 255);
        src = (src + 255) & ~(u64)255;
        PROF_BYTES(PB_CPUCOPY, sbytes * n);
        for (y = 0; y < n; y++) {
            const BYTE *src = (const BYTE *)r->cpu + (y0 + y) * r->pitch;
            if (pal && r->sys) {
                g3d_pal_row((u32 *)(dst + y * aligned), src, w, pal);
                continue;
            }
            CopyMemory(row, src, sbytes);
            if (pal) g3d_pal_row((u32 *)(dst + y * aligned), row, w, pal);
            else texconv_l6v5u5(row, dst + y * aligned, w);
        }
        PROF_BYTES(PB_GPUCOPY, w * f->bpb * n);
        blt_copy_rows(t->gpu + off, tm, w, h, y0, src, aligned, n, f->copy);
    }
}

/* face k level l from its DirectDraw surface into the block-linear copy
 * (pal: a P8 texture's palette) */
static void upload(TEX *t, DWORD k, DWORD l, const u32 *pal)
{
    SURFREC *r = LVL(t, k, l);
    const struct g3d_tex_fmt *f = hw_fmt(t);
    struct g3d_tex_level lv;
    DWORD off = level(t, l, &lv) + (k ? k * face_stride(t) : 0), tm = lv.tile_mode, row = lv.bx * f->bpb,
          rows = lv.by;
    u64 src = r->gpu;
    DWORD pitch = r->pitch;
    if (fmts[t->fmt].conv) {
        PROF_COUNT(PK_TEXUP, 1);
        upload_conv(t, r, &lv, off, pal);
        return;
    }
    if (r->depth) {                     /* a volume: slice by slice */
        DWORD y, z, aligned = (row + 63) & ~63ul;
        PROF_COUNT(PK_TEXUP, 1);
        PROF_BYTES(PB_GPUCOPY, row * rows * r->depth);
        for (z = 0; z < r->depth; z++) {
            BOOL ring = pitch % 64 || (z * r->slice) % 256;     /* packed DXT rows, or a start the 2D engine does not take */
            src = r->gpu + z * r->slice;
            if (ring) {
                BYTE *dst = d3dhw_ring(aligned * rows + 256, &src);
                if (!dst) return;
                dst += (DWORD)((256 - (src & 255)) & 255);
                src = (src + 255) & ~(u64)255;
                for (y = 0; y < rows; y++)
                    CopyMemory(dst + y * aligned, (const BYTE *)r->cpu + z * r->slice + y * pitch, row);
            }
            blt_copy_slice(t->gpu + off + g3d_tex_zslice(&lv, z), tm, lv.depth, src, ring ? aligned : pitch,
                           row / f->cpb, rows, f->copy);
        }
        return;
    }
    if (pitch % 64) {                   /* rows the 2D engine does not take: realigned by the CPU */
        DWORD y, aligned = (row + 63) & ~63ul;
        BYTE *dst = d3dhw_ring(aligned * rows + 256, &src);
        if (!dst) return;
        dst += (DWORD)((256 - (src & 255)) & 255);
        src = (src + 255) & ~(u64)255;
        PROF_BYTES(PB_CPUCOPY, row * rows);
        for (y = 0; y < rows; y++) CopyMemory(dst + y * aligned, (const BYTE *)r->cpu + y * pitch, row);
        pitch = aligned;
    }
    PROF_COUNT(PK_TEXUP, 1);
    PROF_BYTES(PB_GPUCOPY, row * rows);
    blt_copy(t->gpu + off, 0, tm, src, pitch, 0, row / f->cpb, rows, f->copy);
}

/* An application's pixel shader samples a stage without a texture:
 * opaque black, as DirectX 8 and 9 have it (Wine's dummy textures,
 * WINED3D_LEGACY_UNBOUND_RESOURCE_COLOR). Without a binding of its own the
 * unit keeps the texture of an earlier draw: Halo's lights showed one
 * (d3d8test, "a stage without a texture"). A 1x1 texture whose components
 * come from the entry, 0 0 0 1, never from its texel. Its address is the
 * table's own, linear memory: so the entry says pitch layout (Mesa's
 * nv50_create_texture_view without a memtype), else the card traps
 * LINEAR_MISMATCH at each draw. */
static void bind_null(D3DCTX *c, DWORD stage, DWORD dbg)
{
    DWORD tsc;
    if (!null_tic) {
        u32 *e = (u32 *)(d3dhw_txc_cpu() + NULL_TIC * 32);
        u64 at = d3dhw_txc_gpu();
        e[0] = G3D_TIC0(A8B8G8R8, UNORM, UNORM, UNORM, UNORM, ZERO, ZERO, ZERO, ONE_FLOAT);
        e[1] = (u32)at;
        e[2] = 0x00001000u | NV_TIC_2_BORDER_SOURCE_COLOR | NV_TIC_2_NORMALIZED_COORDS | NV_TIC_2_LAYOUT_PITCH |
               NV_TIC_2_TEXTURE_TYPE_TWO_D_NO_MIPMAP | ((u32)(at >> 32) & 0xffu);
        e[3] = 256;                     /* pitch */
        e[4] = 1;                       /* width */
        e[5] = 1u << 16 | 1u;           /* depth, height */
        e[6] = e[7] = 0;
        (void)*(volatile u32 *)&e[7];
        null_tic = TRUE;
        flush_needed = TRUE;
    }
    tsc = sampler(c, stage, dbg, TRUE, FALSE); /* clamped: a border colour never shows */
    if (flush_needed) {
        g3d_tex_flush(chan_pb());
        PROF_COUNT(PK_TEXFLUSH, 1);
        flush_needed = FALSE;
    }
    if (bound_tic[stage] != NULL_TIC || bound_tsc[stage] != tsc) {
        g3d_tex_bind(chan_pb(), 2, stage, NULL_TIC, tsc);
        PROF_COUNT(PK_TEXBINDHW, 1);
        bound_tic[stage] = NULL_TIC;
        bound_tsc[stage] = tsc;
    }
}

/* Before a draw that samples the stage's texture as texture unit `stage`
 * of the fragment program: the block-linear copy brought up to date, the
 * sampler, the binding. */
void d3dtex_bind(D3DCTX *c, DWORD stage, DWORD dbg)
{
    LPDDRAWI_DDRAWSURFACE_LCL lcl;
    TEX *t;
    DWORD l, k, slot, tsc, n = 0, seq, gen;
    const u32 *pal = NULL;
    PROF_PUSH(PC_TEX);
    PROF_COUNT(PK_TEXBIND, 1);
    if (!(t = tex_of(c, stage, &lcl))) {
        bind_null(c, stage, dbg);
        PROF_POP(PC_TEX);
        return;
    }
    if (!t->tic) tic_take(t);
    else tic_touch(t->tic - 1, FALSE);
    slot = t->tic - 1;
    if (fmts[t->fmt].conv == CONV_P8) {
        /* the palette changed since the copy was made: every level again,
         * converted with the palette now in force (pal.c) */
        pal = d3dpal_of(LVL(t, 0, 0), &gen);
        if (gen != t->pal_gen) {
            for (k = 0; k < t->nface; k++)
                for (l = 0; l < t->nlvl; l++) LVL(t, k, l)->cpu_written = TRUE;
            t->pal_gen = gen;
        }
    }
    for (k = 0; k < t->nface; k++)
        for (l = 0; l < t->nlvl; l++) {
            SURFREC *r = LVL(t, k, l);
            if (r->sh_handle && r->sh_gpu_newer) {  /* rendered into: that first */
                shadow_resolve(r);
                r->cpu_written = TRUE;
            }
            if (!r->cpu_written) continue;
            if (pal && !n && !seq_passed(t->seq)) {
                /* a queued draw samples the old copy: it reads it before
                 * the 2D engine writes the new one (gl/tex.c does the same) */
                pb_space(chan_pb(), 2);
                pb_method1(chan_pb(), NV50_SUBCH_3D, NV50_3D_GRAPH_SERIALIZE, 0);
            }
            upload(t, k, l, pal);
            r->cpu_written = FALSE;
            n++;
            if (pal) {
                PROF_COUNT(PK_PALCONV, 1);
                c->pal_conv++;
                c->pal_texels += r->width * r->height;
                if (!c->pal_conv_logged) {
                    c->pal_conv_logged = TRUE;
                    hal_log("texture: P8 %lux%lu, %lu levels: ctx %lu (interface %lu, pid %lx) draws paletted textures",
                            LVL(t, 0, 0)->width, LVL(t, 0, 0)->height, t->nlvl, c->id, c->dxif, GetCurrentProcessId());
                }
            }
        }
    if (n) {
        n_uploads += n;
        if ((seq = chan_submit()) != 0) {
            for (k = 0; k < t->nface; k++)
                for (l = 0; l < t->nlvl; l++) LVL(t, k, l)->last_seq = seq;   /* a Lock waits for the copy */
            d3dhw_ring_fence(seq);      /* staged rows */
        }
        flush_needed = TRUE;
    }
    tsc = sampler(c, stage, dbg, t->nface == 6, t->depth != 0);
    if (flush_needed) {
        g3d_tex_flush(chan_pb());
        PROF_COUNT(PK_TEXFLUSH, 1);
        flush_needed = FALSE;
    }
    if (bound_tic[stage] != slot || bound_tsc[stage] != tsc) {
        g3d_tex_bind(chan_pb(), 2, stage, slot, tsc);
        PROF_COUNT(PK_TEXBINDHW, 1);
        bound_tic[stage] = slot;
        bound_tsc[stage] = tsc;
    }
    t->seq = tic_seq[slot] = next_seq();    /* the upload's, and the draw's if nothing kicks before it: d3dtex_drawn */
    PROF_POP(PC_TEX);
}

/* The draw that samples the stages in mask is written: what it reads is
 * read until the next kick. d3dtex_bind could not know that kick yet,
 * since a later stage's upload or resolve and the vertex ring may have
 * kicked after it. Until here in_draw() kept the draw's textures. */
void d3dtex_drawn(DWORD mask)
{
    DWORD k, seq = next_seq();
    for (k = 0; k < FF_MAX_STAGES; k++)
        if ((mask & (1u << k)) && cur[k] && cur[k]->tic) cur[k]->seq = tic_seq[cur[k]->tic - 1] = seq;
}
