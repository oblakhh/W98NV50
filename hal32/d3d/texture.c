/*
 * texture.c - textures for the 3D engine (hal32/README.md D3).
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
 * Each texture has a fixed TIC entry, its slot here; sampler states get
 * TSC entries from a cache. The CPU writes an entry only while no queued
 * work can read it (a free slot, or after waiting for the channel), and
 * the draw that first uses it is preceded by TIC_FLUSH / TSC_FLUSH and
 * the texture cache invalidation (g3d_tex_flush), as after every upload.
 */
#include "d3d/d3d.h"
#include "g3d.h"
#include "hw/nv50_defs.h"
#include "ir/ir.h"
#include "d3d/texconv.h"

#define MAX_TEX    1024                 /* TIC entries 0..1023 (the table has 2048) */
#define MAX_LEVELS 13                   /* 4096 x 4096 */
#define MAX_TSC    512
#define TS_ADDRESSW 25                  /* D3DTSS_ADDRESSW (DX8; DX7's d3dtypes.h stops at 24) */

/* Direct3D's formats and Mesa's TIC words for the matching gallium
 * formats (nv50_formats.c): D3DFMT_A8R8G8B8 is PIPE_FORMAT_B8G8R8A8_UNORM,
 * R5G6B5 B5G6R5_UNORM, A1R5G5B5 B5G5R5A1_UNORM, A4R4G4B4 B4G4R4A4_UNORM */
#define UNORM4 (NV_G80_TIC_TYPE_UNORM << NV_TIC_0_R_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_UNORM << NV_TIC_0_G_DATA_TYPE__SHIFT | \
                NV_G80_TIC_TYPE_UNORM << NV_TIC_0_B_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_UNORM << NV_TIC_0_A_DATA_TYPE__SHIFT)
#define SWZ(x, y, z, w) (NV_G80_TIC_SOURCE_##x << NV_TIC_0_X_SOURCE__SHIFT | NV_G80_TIC_SOURCE_##y << NV_TIC_0_Y_SOURCE__SHIFT | \
                         NV_G80_TIC_SOURCE_##z << NV_TIC_0_Z_SOURCE__SHIFT | NV_G80_TIC_SOURCE_##w << NV_TIC_0_W_SOURCE__SHIFT)
#define BUMP4 (NV_G80_TIC_TYPE_SNORM << NV_TIC_0_R_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_SNORM << NV_TIC_0_G_DATA_TYPE__SHIFT | \
               NV_G80_TIC_TYPE_UNORM << NV_TIC_0_B_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_UNORM << NV_TIC_0_A_DATA_TYPE__SHIFT)
#define SNORM4 (NV_G80_TIC_TYPE_SNORM << NV_TIC_0_R_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_SNORM << NV_TIC_0_G_DATA_TYPE__SHIFT | \
                NV_G80_TIC_TYPE_SNORM << NV_TIC_0_B_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_SNORM << NV_TIC_0_A_DATA_TYPE__SHIFT)
#define BUMP 0x80000000u                /* in .fourcc: a DDPF_BUMPDUDV format (rmask = du, amask = luminance) */
typedef struct {
    DWORD bpp, rmask, amask, fourcc;
    DWORD bw, bpb;                      /* block width and height (texels), bytes per block */
    DWORD tic0;
    DWORD copy, cpb;                    /* 2D-engine format of a raw copy, its bytes per pixel */
    const char *name;
    DWORD conv;                         /* CONV_*: the copy is not the surface's texels (bpb is the copy's) */
} TXFMT;
#define CONV_NONE   0
#define CONV_L6V5U5 1                   /* an L6V5U5 surface, an X8L8V8U8 copy (texconv.h) */
#define BGRA8 NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4
#define RAW16 NV_G80_SURFACE_FORMAT_B5G6R5_UNORM, 2
static const TXFMT fmts[] = {
    { 32, 0x00FF0000, 0xFF000000, 0, 1, 4, NV_TIC_0_COMPONENTS_SIZES_A8B8G8R8 | UNORM4 | SWZ(B, G, R, A), BGRA8,
      "A8R8G8B8", CONV_NONE },
    { 32, 0x00FF0000, 0, 0, 1, 4, NV_TIC_0_COMPONENTS_SIZES_A8B8G8R8 | UNORM4 | SWZ(B, G, R, ONE_FLOAT), BGRA8,
      "X8R8G8B8", CONV_NONE },
    { 16, 0xF800, 0, 0, 1, 2, NV_TIC_0_COMPONENTS_SIZES_B5G6R5 | UNORM4 | SWZ(B, G, R, ONE_FLOAT), RAW16,
      "R5G6B5", CONV_NONE },
    { 16, 0x7C00, 0x8000, 0, 1, 2, NV_TIC_0_COMPONENTS_SIZES_A1B5G5R5 | UNORM4 | SWZ(B, G, R, A), RAW16,
      "A1R5G5B5", CONV_NONE },
    { 16, 0x7C00, 0, 0, 1, 2, NV_TIC_0_COMPONENTS_SIZES_A1B5G5R5 | UNORM4 | SWZ(B, G, R, ONE_FLOAT), RAW16,
      "X1R5G5B5", CONV_NONE },
    { 16, 0x0F00, 0xF000, 0, 1, 2, NV_TIC_0_COMPONENTS_SIZES_A4B4G4R4 | UNORM4 | SWZ(B, G, R, A), RAW16,
      "A4R4G4B4", CONV_NONE },
    { 16, 0x0F00, 0, 0, 1, 2, NV_TIC_0_COMPONENTS_SIZES_A4B4G4R4 | UNORM4 | SWZ(B, G, R, ONE_FLOAT), RAW16,
      "X4R4G4B4", CONV_NONE },
    /* bump maps: du and dv signed, luminance unsigned in .z (FF.md: the
     * fixed-function programs read du, dv from .xy and L from .z) */
    { 16, 0x00FF, 0, BUMP, 1, 2, NV_TIC_0_COMPONENTS_SIZES_G8R8 | BUMP4 | SWZ(R, G, ONE_FLOAT, ONE_FLOAT), RAW16,
      "V8U8", CONV_NONE },
    /* L6V5U5: the G92 reads B6G5R5's 5-bit du/dv unsigned whatever the
     * TIC type says (STATUS.md 2026-11-03), so the copy is X8L8V8U8,
     * converted by the CPU on upload (upload_conv, texconv.h); the
     * surface keeps its 16-bit texels for Lock, Blt and TEXBLT */
    { 16, 0x001F, 0xFC00, BUMP, 1, 4, NV_TIC_0_COMPONENTS_SIZES_A8B8G8R8 | BUMP4 | SWZ(R, G, B, ONE_FLOAT), BGRA8,
      "L6V5U5", CONV_L6V5U5 },
    { 32, 0x00FF, 0x00FF0000, BUMP, 1, 4, NV_TIC_0_COMPONENTS_SIZES_A8B8G8R8 | BUMP4 | SWZ(R, G, B, ONE_FLOAT), BGRA8,
      "X8L8V8U8", CONV_NONE },
    /* DX8's four-component and 16-bit bump formats (normal maps for
     * pixel shaders, 3DMark2001's Nature and pixel shader tests): the
     * runtime passes the D3DFORMAT as the FOURCC; all components signed */
    { 32, 0, 0, D3DFMT_Q8W8V8U8, 1, 4, NV_TIC_0_COMPONENTS_SIZES_A8B8G8R8 | SNORM4 | SWZ(R, G, B, A), BGRA8,
      "Q8W8V8U8", CONV_NONE },
    { 32, 0, 0, D3DFMT_V16U16, 1, 4, NV_TIC_0_COMPONENTS_SIZES_R16_G16 | SNORM4 | SWZ(R, G, ONE_FLOAT, ONE_FLOAT), BGRA8,
      "V16U16", CONV_NONE },
    /* DXT: Mesa's DXT1_RGBA, DXT3_RGBA, DXT5_RGBA; DXT2 and DXT4 are the
     * same blocks with premultiplied colour, which sampling ignores */
    { 4, 0, 0, MAKEFOURCC('D', 'X', 'T', '1'), 4, 8, NV_TIC_0_COMPONENTS_SIZES_DXT1 | UNORM4 | SWZ(R, G, B, A), BGRA8,
      "DXT1", CONV_NONE },
    { 8, 0, 0, MAKEFOURCC('D', 'X', 'T', '2'), 4, 16, NV_TIC_0_COMPONENTS_SIZES_DXT23 | UNORM4 | SWZ(R, G, B, A),
      BGRA8, "DXT2", CONV_NONE },
    { 8, 0, 0, MAKEFOURCC('D', 'X', 'T', '3'), 4, 16, NV_TIC_0_COMPONENTS_SIZES_DXT23 | UNORM4 | SWZ(R, G, B, A),
      BGRA8, "DXT3", CONV_NONE },
    { 8, 0, 0, MAKEFOURCC('D', 'X', 'T', '4'), 4, 16, NV_TIC_0_COMPONENTS_SIZES_DXT45 | UNORM4 | SWZ(R, G, B, A),
      BGRA8, "DXT4", CONV_NONE },
    { 8, 0, 0, MAKEFOURCC('D', 'X', 'T', '5'), 4, 16, NV_TIC_0_COMPONENTS_SIZES_DXT45 | UNORM4 | SWZ(R, G, B, A),
      BGRA8, "DXT5", CONV_NONE },
};
#define NFMT (sizeof fmts / sizeof fmts[0])

typedef struct {
    SURFREC *lvl[6 * MAX_LEVELS];       /* face f level l at f * MAX_LEVELS + l; lvl[0] == NULL: free slot */
    DWORD nlvl, nface, fmt;
    DWORD bo, bytes;                    /* the copy's BO and its size (counted in vid_gpu_used) */
    u64   gpu;
} TEX;
#define LVL(t, f, l) ((t)->lvl[(f) * MAX_LEVELS + (l)])

static TEX tex[MAX_TEX];

static DWORD tsc_tab[MAX_TSC][8], n_tsc;
static DWORD bound_tic[FF_MAX_STAGES], bound_tsc[FF_MAX_STAGES];
static BOOL flush_needed;
static DWORD n_created, n_uploads;

/* nv50_tex_choose_tile_dims(nbx, nby, 1, false): the block height that
 * covers twice the level's rows, 4 to 64 rows (NV50_TILE_SIZE_Y) */
static DWORD tile_mode(DWORD h)
{
    DWORD ny = h * 2;
    return ny > 64 ? 0x40 : ny > 32 ? 0x30 : ny > 16 ? 0x20 : ny > 8 ? 0x10 : 0;
}

/* a level's size in blocks (texels for RGB formats) */
static DWORD blocks_x(const TEX *t, DWORD l) { return (t->lvl[l]->width + fmts[t->fmt].bw - 1) / fmts[t->fmt].bw; }
static DWORD blocks_y(const TEX *t, DWORD l) { return (t->lvl[l]->height + fmts[t->fmt].bw - 1) / fmts[t->fmt].bw; }

/* byte offset of level l in the block-linear copy and its tile mode
 * (Mesa: from the rows of blocks); l == nlvl gives the total size */
static DWORD level_offset(const TEX *t, DWORD l, DWORD *tm)
{
    DWORD i, off = 0;
    for (i = 0; i < t->nlvl; i++) {
        DWORD by = blocks_y(t, i), m = tile_mode(by), rows = 4u << (m >> 4);
        if (i == l) break;
        off += ((blocks_x(t, i) * fmts[t->fmt].bpb + 63) & ~63ul) * ((by + rows - 1) & ~(rows - 1));
    }
    if (tm) *tm = i < t->nlvl ? tile_mode(blocks_y(t, i)) : 0;
    return off;
}

/* bytes from one cube face to the next: Mesa's layer_stride, the chain
 * aligned to NV50_TILE_SIZE of level 0's tile mode (256 << (tm >> 4)) */
static DWORD face_stride(const TEX *t)
{
    DWORD tm0, a;
    level_offset(t, 0, &tm0);
    a = 256u << (tm0 >> 4);
    return (level_offset(t, t->nlvl, NULL) + a - 1) & ~(a - 1);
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

/* the next smaller mip level DirectDraw attached to s */
static LPDDRAWI_DDRAWSURFACE_LCL next_level(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    LPATTACHLIST a;
    for (a = s->lpAttachList; a; a = a->lpLink)
        if (a->lpAttached && a->lpAttached != s && (a->lpAttached->ddsCaps.dwCaps & DDSCAPS_MIPMAP) &&
            (DWORD)a->lpAttached->lpGbl->wWidth * a->lpAttached->lpGbl->wHeight <
                (DWORD)s->lpGbl->wWidth * s->lpGbl->wHeight)
            return a->lpAttached;
    return NULL;
}

static void free_slot(DWORD i)
{
    TEX *t = &tex[i];
    struct nv50_bo_free_in in;
    DWORD l;
    chan_wait(blk->halLastSeq, PW_TEXFREE);    /* no queued draw samples it any more */
    for (l = 0; l < 6 * MAX_LEVELS; l++)
        if (t->lvl[l]) t->lvl[l]->tex_slot = 0;
    if (t->bo) {
        ZeroMemory(&in, sizeof in);
        in.handle = t->bo;
        vxd_call(NV50_IOCTL_BO_FREE, &in, sizeof in, NULL, 0);
        vid_gpu_used -= t->bytes;
    }
    ZeroMemory(t, sizeof *t);
}

/* a surface goes away: so does the texture it is a level of */
void d3dtex_forget(SURFREC *r)
{
    if (r->tex_slot && r->tex_slot <= MAX_TEX) free_slot(r->tex_slot - 1);
}

/* the 3D context's tables are gone (d3dhw_fini) or new (d3dhw_ready) */
/* The GPU wrote a surface that may be sampled later (a render target
 * switched away from, a 2D blit, TEXBLT, a clear): the texture cache can
 * hold its old texels, so the next bind flushes it (TIC/TSC flush,
 * GRAPH_SERIALIZE, TEX_CACHE_CTL 0x20 in g3d_tex_flush). Mesa does the same
 * for a bound texture with NOUVEAU_BUFFER_STATUS_GPU_WRITING (nv50_tex.c
 * nv50_validate_tic). (Not the cause of 3DMark2001's APS water blocks:
 * those stay with a flush before every draw, STATUS.md 2026-11-08.) */
void d3dtex_gpu_written(void)
{
    flush_needed = TRUE;
}

void d3dtex_reset(void)
{
    DWORD i;
    for (i = 0; i < MAX_TEX; i++)
        if (tex[i].lvl[0]) free_slot(i);
    n_tsc = 0;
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

/* TIC entry `entry` (nv50_create_texture_view, block-linear, class >
 * NV50_3D): format fmts[f] at addr, level 0 w x h with tile mode tm,
 * nlvl levels, 2D or a cube. Written only while no queued work reads the
 * entry (a free one); the next bind flushes the TIC cache. */
static void tic_write(DWORD entry, DWORD f, u64 addr, DWORD tm, BOOL cube, DWORD w, DWORD h, DWORD nlvl)
{
    DWORD *e = (DWORD *)(d3dhw_txc_cpu() + entry * 32);
    e[0] = fmts[f].tic0;
    e[1] = (DWORD)addr;
    e[2] = 0x00001000u | NV_TIC_2_BORDER_SOURCE_COLOR | NV_TIC_2_NORMALIZED_COORDS |
           (cube ? NV_TIC_2_TEXTURE_TYPE_CUBEMAP : NV_TIC_2_TEXTURE_TYPE_TWO_D) | NV_TIC_2_LAYOUT_BLOCKLINEAR |
           ((DWORD)(addr >> 32) & 0xFF) | (tm & 0xF0) << 18;
    e[3] = 0x00300000;
    e[4] = 0x80000000u | w;
    e[5] = h | 1u << 16 | (nlvl - 1) << NV_TIC_5_MAP_MIP_LEVEL__SHIFT;      /* depth: cubes = 6 / 6 */
    e[6] = 0x03000000;
    e[7] = (nlvl - 1) << 4;             /* levels 0..nlvl-1 */
    (void)*(volatile DWORD *)&e[7];
    flush_needed = TRUE;
}

static TEX *create(LPDDRAWI_DDRAWSURFACE_LCL s, SURFREC *top)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    LPDDRAWI_DDRAWSURFACE_LCL l = s;
    DWORD i, f = format_of(s, top), e, tm0, k, n;
    TEX *t;
    if (f == NFMT) {
        D3D_LOG("texture %lux%lu, %lu bpp: format not supported", top->width, top->height, top->bpp);
        return NULL;
    }
    for (i = 0; i < MAX_TEX && tex[i].lvl[0]; i++)
        ;
    if (i == MAX_TEX) {
        D3D_LOG("texture %lux%lu: no TIC entry left", top->width, top->height);
        return NULL;
    }
    t = &tex[i];
    ZeroMemory(t, sizeof *t);
    t->fmt = f;
    /* the levels, as long as each is a surface of ours with the size
     * Mesa's layout gives it (u_minify) */
    while (l && t->nlvl < MAX_LEVELS) {
        SURFREC *r = surf_of(l->lpGbl);
        DWORD want_w = top->width >> t->nlvl, want_h = top->height >> t->nlvl;
        if (!want_w) want_w = 1;
        if (!want_h) want_h = 1;
        if (!r || r->zeta || r->bpp != top->bpp || r->fourcc != top->fourcc || r->width != want_w ||
            r->height != want_h ||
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
    if (!t->nlvl) { ZeroMemory(t, sizeof *t); return NULL; }
    t->nface = 1;
    if (is_cube(s)) {                   /* the other five faces, each with the same chain */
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
                D3D_LOG("cube map %lux%lu: face %lu incomplete", top->width, top->height, k);
                ZeroMemory(t, sizeof *t);
                return NULL;
            }
        }
        t->nface = 6;
    }
    ZeroMemory(&in, sizeof in);
    in.size = ((t->nface == 6 ? 6 * face_stride(t) : level_offset(t, t->nlvl, NULL)) + 4095) & ~4095ul;
    in.align = 4096;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.layout = NV50_BO_LAYOUT_BLOCK;
    in.memtype = 0x70;                  /* nv50_mt_choose_storage_type: colour, 32 bits and less */
    if (!vid_gpu_room((DWORD)in.size)) {
        hal_log("texture %lux%lu, %lu levels: its copy (%lu KB) does not fit the GPU budget (%lu of %lu MB in use)",
                top->width, top->height, t->nlvl, (DWORD)(in.size >> 10), vid_gpu_used >> 20, vid_gpu_total() >> 20);
        ZeroMemory(t, sizeof *t);
        return NULL;
    }
    ZeroMemory(&out, sizeof out);
    if ((e = vxd_call(NV50_IOCTL_BO_ALLOC, &in, sizeof in, &out, sizeof out)) != 0 || !out.handle) {
        hal_log("texture %lux%lu, %lu levels: BO_ALLOC error %lu", top->width, top->height, t->nlvl, e);
        ZeroMemory(t, sizeof *t);
        return NULL;
    }
    t->bo = out.handle;
    vxd_bo_own(t->bo);                  /* the drawing process's, whose texture it is (hal.h) */
    t->gpu = out.gpu;
    t->bytes = (DWORD)out.size;
    vid_gpu_used += t->bytes;
    for (k = 0; k < t->nface; k++)
        for (e = 0; e < t->nlvl; e++) {
            LVL(t, k, e)->tex_slot = i + 1;
            LVL(t, k, e)->cpu_written = TRUE;   /* everything goes up once */
        }
    level_offset(t, 0, &tm0);
    tic_write(i, f, t->gpu, tm0, t->nface == 6, top->width, top->height, t->nlvl);
    n_created++;
    if (fmts[f].fourcc == BUMP || fmts[f].tic0 == (NV_TIC_0_COMPONENTS_SIZES_A8B8G8R8 | SNORM4 | SWZ(R, G, B, A)) ||
        (fmts[f].tic0 & 0x7f) == NV_TIC_0_COMPONENTS_SIZES_R16_G16 || t->nface == 6) {
        static DWORD n_sig;             /* signed formats and cubes (phase 6 bring-up): past the log budget */
        if (n_sig++ < 32) hal_log("texture %lu: %lux%lu %s%s, %lu levels, TIC %lu", n_created, top->width, top->height,
                                  fmts[f].name, t->nface == 6 ? " cube" : "", t->nlvl, i);
    } else
    D3D_LOG("texture %lu: %lux%lu %s%s, %lu levels, TIC %lu, %lu KB at %08lx", n_created, top->width, top->height,
            fmts[f].name, t->nface == 6 ? " cube" : "", t->nlvl, i, (DWORD)(in.size >> 10), (DWORD)t->gpu);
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

/* the stage's texture and its TIC entry */
static TEX *tex_of(D3DCTX *c, DWORD stage, LPDDRAWI_DDRAWSURFACE_LCL *lcl, DWORD *tic)
{
    SURFREC *r;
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
        *tic = r->tex_slot - 1;
        return &tex[r->tex_slot - 1];
    }
    if (r->tex_slot) {
        /* A lower level or cube face of another texture on its own. No
         * runtime hands one over: DX7's SetTexture of a mip level or a
         * cube face succeeds and binds texture handle 0 (the "no texture"
         * line above; d3dtest, the card 2026-11-10), D3D8's takes only whole
         * textures. Only a handle of an older interface could; not drawn. */
        miss(c, stage, "a lower level or cube face of another texture: not a texture on its own, not drawn");
        return NULL;
    }
    {
        TEX *t = create(*lcl, r);
        if (!t) miss(c, stage, is_cube(*lcl) ? "create failed (a cube face or level set before its cube was sampled, "
                                               "an incomplete cube, or its format)"
                                             : "create failed (levels or format)");
        else *tic = (DWORD)(t - tex);
        return t;
    }
}

/* the stage's texture as the 3D engine samples it (made here): IR_TEX_2D,
 * IR_TEX_CUBE, or 0 for none */
DWORD d3dtex_target(D3DCTX *c, DWORD stage)
{
    LPDDRAWI_DDRAWSURFACE_LCL lcl;
    DWORD tic;
    TEX *t = stage < FF_MAX_STAGES ? tex_of(c, stage, &lcl, &tic) : NULL;
    return !t ? 0 : t->nface == 6 ? IR_TEX_CUBE : IR_TEX_2D;
}

/* Colour keying (D3DRENDERSTATE_COLORKEYENABLE, FF.md "Colour keying"):
 * does the stage's texture have a source colour key, and its range for
 * the pixel program (texconv_ckey). DirectDraw keeps the key in the
 * surface's local (DDSD_CKSRCBLT at CreateSurface, SetColorKey later),
 * so this is read at every draw that keys. Keys on the top level, in
 * RGB formats (masks from the pixel format, or the display's); a key on
 * another format (bump, DXT) is logged once and not applied. */
BOOL d3dtex_ckey(D3DCTX *c, DWORD stage, float lo[4], float hi[4])
{
    LPDDRAWI_DDRAWSURFACE_LCL lcl, live;
    DWORD tic;
    u32 mask[4];
    TEX *t = stage < FF_MAX_STAGES ? tex_of(c, stage, &lcl, &tic) : NULL;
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

static DWORD wrap(DWORD a)
{
    switch (a) {
    case D3DTADDRESS_MIRROR: return NV_G80_TSC_WRAP_MIRROR;
    case D3DTADDRESS_CLAMP: return NV_G80_TSC_WRAP_CLAMP_TO_EDGE;
    case D3DTADDRESS_BORDER: return NV_G80_TSC_WRAP_BORDER;
    case 5: return NV_G80_TSC_WRAP_MIRROR_ONCE_CLAMP_TO_EDGE;     /* D3DTADDRESS_MIRRORONCE (DX8) */
    }
    return NV_G80_TSC_WRAP_WRAP;
}

static float dwf(DWORD u)
{
    union { DWORD u; float f; } x;
    x.u = u;
    return x.f;
}

static DWORD fui(float f)
{
    union { DWORD u; float f; } x;
    x.f = f;
    return x.u;
}

/* nv50_sampler_state_create from the stage's sampler states; the entry.
 * dbg: PsDebug's sampler bits for this draw (d3d.h D3D_PSDBG_*).
 * cube: the stage's texture is a cube map. Its faces are clamped to the
 * edge on every axis whatever the address states say: D3D cube maps
 * filter within a face, and with WRAP linear filtering on this card pulls
 * in the same face's opposite edge (docs/hw/3d.md "Cube maps"; d3d8test
 * "cube map: WRAP addressing renders as CLAMP_TO_EDGE").
 * The driver's settings may force anisotropic filtering (api.h
 * settings.aniso, the tab and `nvset aniso`; drivertab-plan T9): a linear
 * minification becomes anisotropic at at least that level (an
 * application's higher MAXANISOTROPY stays); point minification is left
 * alone (pixel art, fonts, lookup tables). Read through hal_settings, so a
 * change reaches a running game within HAL_SETTINGS_MS. */
static DWORD sampler(const D3DCTX *c, DWORD stage, DWORD dbg, BOOL cube)
{
    const DWORD *s = c->ts[stage];
    DWORD k[8], i, mag = s[D3DTSS_MAGFILTER], min = s[D3DTSS_MINFILTER], mip = s[D3DTSS_MIPFILTER], aniso = 1, *w;
    DWORD force = hal_settings(FALSE)->aniso;
    DWORD au = s[D3DTSS_ADDRESSU], av = s[D3DTSS_ADDRESSV], aw = s[TS_ADDRESSW];
    float bias = dwf(s[D3DTSS_MIPMAPLODBIAS]), minlod = (float)s[D3DTSS_MAXMIPLEVEL];
    if (dbg & D3D_PSDBG_POINT) {        /* bisecting: one texel of level 0, whatever the derivatives say */
        mag = D3DTFG_POINT;
        min = D3DTFN_POINT;
        mip = D3DTFP_NONE;
        bias = 0.0f;
        minlod = 0.0f;
    }
    if ((dbg & D3D_PSDBG_CLAMP) || cube) au = av = aw = D3DTADDRESS_CLAMP;
    k[0] = 0x00026000u | wrap(au) << NV_TSC_0_ADDRESS_U__SHIFT | wrap(av) << NV_TSC_0_ADDRESS_V__SHIFT |
           wrap(aw) << NV_TSC_0_ADDRESS_P__SHIFT;
    k[1] = (mag == D3DTFG_POINT ? NV_TSC_1_MAG_FILTER_NEAREST : NV_TSC_1_MAG_FILTER_LINEAR) |
           (min == D3DTFN_POINT ? NV_TSC_1_MIN_FILTER_NEAREST : NV_TSC_1_MIN_FILTER_LINEAR) |
           (mip == D3DTFP_POINT ? NV_TSC_1_MIP_FILTER_NEAREST
            : mip == D3DTFP_LINEAR ? NV_TSC_1_MIP_FILTER_LINEAR : NV_TSC_1_MIP_FILTER_NONE);
    if (min == D3DTFN_ANISOTROPIC || mag == D3DTFG_ANISOTROPIC) aniso = s[D3DTSS_MAXANISOTROPY];
    if (force >= 2 && (min == D3DTFN_LINEAR || min == D3DTFN_ANISOTROPIC) && aniso < force) aniso = force;
    if (aniso >= 16) k[0] |= 7u << 20;
    else if (aniso >= 12) k[0] |= 6u << 20;
    else {
        k[0] |= (aniso >> 1) << 20;
        if (aniso >= 4) k[1] |= 6u << NV_TSC_1_TRILIN_OPT__SHIFT;
        else if (aniso >= 2) k[1] |= 4u << NV_TSC_1_TRILIN_OPT__SHIFT;
    }
    if (!(bias == bias)) bias = 0.0f;
    if (bias < -16.0f) bias = -16.0f;
    if (bias > 15.0f) bias = 15.0f;
    k[1] |= ((DWORD)(int)(bias * 256.0f) & 0x1FFF) << 12;
    if (minlod > 15.0f) minlod = 15.0f;  /* MAXMIPLEVEL: the largest level used */
    k[2] = (DWORD)((dbg & D3D_PSDBG_POINT) ? 0 : 15 * 256) << 12 | ((DWORD)(minlod * 256.0f) & 0xFFF);
    k[3] = 0;                           /* sRGB border bytes: no sRGB textures */
    k[4] = fui((float)((s[D3DTSS_BORDERCOLOR] >> 16) & 0xFF) / 255.0f);
    k[5] = fui((float)((s[D3DTSS_BORDERCOLOR] >> 8) & 0xFF) / 255.0f);
    k[6] = fui((float)(s[D3DTSS_BORDERCOLOR] & 0xFF) / 255.0f);
    k[7] = fui((float)(s[D3DTSS_BORDERCOLOR] >> 24) / 255.0f);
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

/* A level whose copy is not its texels (CONV_L6V5U5): the CPU converts
 * the surface's rows into the vertex ring, in bands of at most
 * CONV_BAND bytes, and the 2D engine copies each band into its rows of
 * the block-linear copy. The surface is read through its CPU mapping
 * (uncached video memory: one row at a time into a buffer with wide
 * reads, then converted), after the GPU is done writing it (a Blt). */
#define CONV_BAND (1u << 20)
static void upload_conv(TEX *t, SURFREC *r, DWORD l, DWORD off, DWORD tm)
{
    static BYTE row[4096 * 2];
    const TXFMT *f = &fmts[t->fmt];
    DWORD w = blocks_x(t, l), h = blocks_y(t, l), aligned = (w * f->bpb + 63) & ~63ul, sbytes = w * (f->bpp / 8);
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
            CopyMemory(row, (const BYTE *)r->cpu + (y0 + y) * r->pitch, sbytes);
            texconv_l6v5u5(row, dst + y * aligned, w);
        }
        PROF_BYTES(PB_GPUCOPY, w * f->bpb * n);
        blt_copy_rows(t->gpu + off, tm, w, h, y0, src, aligned, n, f->copy);
    }
}

/* face k level l from its DirectDraw surface into the block-linear copy */
static void upload(TEX *t, DWORD k, DWORD l)
{
    SURFREC *r = LVL(t, k, l);
    const TXFMT *f = &fmts[t->fmt];
    DWORD tm, off = level_offset(t, l, &tm) + (k ? k * face_stride(t) : 0), row = blocks_x(t, l) * f->bpb,
          rows = blocks_y(t, l);
    u64 src = r->gpu;
    DWORD pitch = r->pitch;
    if (f->conv) {
        PROF_COUNT(PK_TEXUP, 1);
        upload_conv(t, r, l, off, tm);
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

/* Before a draw that samples the stage's texture as texture unit `stage`
 * of the fragment program: the block-linear copy brought up to date, the
 * sampler, the binding. */
void d3dtex_bind(D3DCTX *c, DWORD stage, DWORD dbg)
{
    LPDDRAWI_DDRAWSURFACE_LCL lcl;
    TEX *t;
    DWORD l, k, slot, tsc, n = 0, seq;
    PROF_PUSH(PC_TEX);
    PROF_COUNT(PK_TEXBIND, 1);
    if (!(t = tex_of(c, stage, &lcl, &slot))) {
        PROF_POP(PC_TEX);
        return;
    }
    for (k = 0; k < t->nface; k++)
        for (l = 0; l < t->nlvl; l++) {
            SURFREC *r = LVL(t, k, l);
            if (r->sh_handle && r->sh_gpu_newer) {  /* rendered into: that first */
                shadow_resolve(r);
                r->cpu_written = TRUE;
            }
            if (!r->cpu_written) continue;
            upload(t, k, l);
            r->cpu_written = FALSE;
            n++;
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
    tsc = sampler(c, stage, dbg, t->nface == 6);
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
    PROF_POP(PC_TEX);
}
