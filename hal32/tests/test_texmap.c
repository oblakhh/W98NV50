/* SPDX-License-Identifier: MIT */
/*
 * test_texmap.c - the texture layout, TIC and TSC words of
 * hal32/d3d/texture.c before and after step G3 of the OpenGL phase moved
 * their D3D-independent parts into pushbuf/g3d_tex.c
 * (docs/history/plans/opengl-plan.md section 8): byte for byte the same.
 *
 * tex_old.h holds texture.c's functions as they were (commit 955e74b);
 * the new path is texmap.h (the D3D side, which texture.c includes) over
 * g3d_tex.c, called as texture.c calls them. Every case is computed both
 * ways and compared word by word; the old outputs are also pinned by one
 * FNV-1a digest per group, recorded from the old code before the move
 * (commit 64d3243), and the new outputs must give the same digests:
 *   formats  every row of the format table (17 Direct3D formats): masks,
 *            FOURCC, name, conversion, and the hardware side (TIC word 0,
 *            block size, bytes per block, the 2D-engine copy format);
 *   layouts  every format x 46 widths x 46 heights (1 to 4096, powers of
 *            two and their neighbours) x every mip count down to 1x1 x
 *            one face or six: each level's offset in every face, its tile
 *            mode, row bytes and rows, the 2D-engine copy's width and
 *            format, L6V5U5's staging pitch and row bytes, the chain's
 *            size, the face stride, the BO's size;
 *   TIC      the same formats, sizes and mip counts, 2D and cube, at four
 *            GPU addresses (one above 4 GB): the eight words;
 *   TSC      every address mode (D3D's five and three invalid values) on
 *            every axis with and without the cube rule and PsDebug's
 *            CLAMP; every MAG x MIN x MIP filter (valid and invalid
 *            values) x MAXANISOTROPY x the forced anisotropy x PsDebug's
 *            POINT; LOD bias (NaN, infinities, out of range) x
 *            MAXMIPLEVEL; border colours; two million random
 *            combinations of all of them: the eight words;
 *   zpass    the Z lock pass's depth TIC and TSC entry (d3d/zpass.c, which
 *            wrote them by hand until G3: copied below, digest taken in
 *            G3), 47 x 47 Z buffer sizes x four addresses.
 * Not covered here: texture.c's and zpass.c's few lines of glue between
 * the two (level(), tic_write(), sampler() filling struct texmap_ts,
 * tic()), which only the guest runs.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tex_old.h"
#include "d3d/texmap.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; if (fails < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

/* ------------------------------------------------------------ digests */

struct digest {
    u64 h;
    u32 cases;
};

static void dg_init(struct digest *d)
{
    d->h = 0xcbf29ce484222325ull;
    d->cases = 0;
}

static void dg_word(struct digest *d, u32 v)
{
    u32 i;
    for (i = 0; i < 4; i++) {
        d->h ^= (v >> (8 * i)) & 0xffu;
        d->h *= 0x100000001b3ull;
    }
}

/* the digests of texture.c at 955e74b over the cases below (64d3243) */
#define REC_FORMATS 0x9ed8dd5514bb6970ull
#define REC_LAYOUTS 0xc954aebeb45b93e5ull
#define REC_TIC     0x7073729779fb841dull
#define REC_TSC     0x2077b3d76f513b23ull

/* the words one case produces */
struct words {
    u32 n;
    u32 w[1024];
};

static void put(struct words *o, u32 v)
{
    if (o->n < sizeof o->w / sizeof o->w[0]) o->w[o->n] = v;
    o->n++;
}

static void put_str(struct words *o, const char *s)
{
    while (*s) put(o, (u8)*s++);
    put(o, 0);
}

/* one case: both ways compared, each into its digest */
struct group {
    struct digest old, now;
    u32 first_bad;
};

static void both(struct group *g, const struct words *o, const struct words *n, const char *what, u32 a, u32 b,
                 u32 c, u32 d)
{
    u32 i;
    int same = o->n == n->n;
    for (i = 0; i < o->n && i < sizeof o->w / sizeof o->w[0]; i++) dg_word(&g->old, o->w[i]);
    for (i = 0; i < n->n && i < sizeof n->w / sizeof n->w[0]; i++) dg_word(&g->now, n->w[i]);
    for (i = 0; same && i < o->n; i++) same = o->w[i] == n->w[i];
    CHECK(o->n <= sizeof o->w / sizeof o->w[0], "%s: case too big", what);
    CHECK(same, "%s case %u (%u %u %u %u): word %u of %u differs: old %08x, new %08x", what, g->old.cases, a, b, c, d,
          i ? i - 1 : 0, o->n, i && i <= o->n ? o->w[i - 1] : 0, i && i <= n->n ? n->w[i - 1] : 0);
    g->old.cases++;
    g->now.cases++;
}

static void report(const struct group *g, const char *what, u64 rec)
{
    printf("  %s: %u cases, old digest %016llx, new %016llx\n", what, g->old.cases, (unsigned long long)g->old.h,
           (unsigned long long)g->now.h);
    CHECK(g->old.h == rec, "%s: old digest %016llx, recorded %016llx (the recorded code changed?)", what,
          (unsigned long long)g->old.h, (unsigned long long)rec);
    CHECK(g->now.h == rec, "%s: new digest %016llx, recorded %016llx", what, (unsigned long long)g->now.h, (unsigned long long)rec);
}

/* ------------------------------------------------------------ the cases */

static const u32 sizes[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 12, 15, 16, 17, 24, 31, 32, 33, 48, 63, 64, 65, 96, 100,
                             127, 128, 129, 200, 255, 256, 257, 300, 511, 512, 513, 640, 768, 1000, 1023, 1024,
                             1025, 2000, 2047, 2048, 2049, 4095, 4096 };
#define NSIZES (sizeof sizes / sizeof sizes[0])

/* the levels of a w x h chain down to 1 x 1, at most MAX_LEVELS */
static u32 full_chain(u32 w, u32 h)
{
    u32 n = 1, m = w > h ? w : h;
    while (m > 1 && n < MAX_LEVELS) { m >>= 1; n++; }
    return n;
}

/* a texture as create() leaves it: level l of every face max(1, top >> l) */
static void old_tex(old_TEX *t, old_SURFREC *lv, u32 f, u32 w, u32 h, u32 nlvl, u32 nface)
{
    u32 k, l;
    memset(t, 0, sizeof *t);
    t->fmt = f;
    t->nlvl = nlvl;
    t->nface = nface;
    for (k = 0; k < nface; k++)
        for (l = 0; l < nlvl; l++) {
            old_SURFREC *r = &lv[k * MAX_LEVELS + l];
            r->width = w >> l ? w >> l : 1;
            r->height = h >> l ? h >> l : 1;
            t->lvl[k * MAX_LEVELS + l] = r;
        }
}

static void old_format_words(u32 f, struct words *o)
{
    const old_TXFMT *x = &old_fmts[f];
    put(o, x->bpp);
    put(o, x->rmask);
    put(o, x->amask);
    put(o, x->fourcc);
    put(o, x->bw);
    put(o, x->bpb);
    put(o, x->tic0);
    put(o, x->copy);
    put(o, x->cpb);
    put_str(o, x->name);
    put(o, x->conv);
}

static void new_format_words(u32 f, struct words *o)
{
    const struct texmap_fmt *x = &texmap_fmts[f];
    const struct g3d_tex_fmt *h = &g3d_tex_fmts[x->hw];
    put(o, x->bpp);
    put(o, x->rmask);
    put(o, x->amask);
    put(o, x->fourcc);
    put(o, h->bw);
    put(o, h->bpb);
    put(o, h->tic0);
    put(o, h->copy);
    put(o, h->cpb);
    put_str(o, x->name);
    put(o, x->conv);
}

/* what upload(), upload_conv() and create() compute from the layout
 * (old texture.c lines 360, 710, 737-738, 758) */
static void old_layout_words(u32 f, u32 w, u32 h, u32 nlvl, u32 nface, struct words *o)
{
    static old_SURFREC lv[6 * MAX_LEVELS];
    old_TEX t;
    const old_TXFMT *x = &old_fmts[f];
    u32 k, l, tm, off;
    old_tex(&t, lv, f, w, h, nlvl, nface);
    for (k = 0; k < nface; k++)
        for (l = 0; l < nlvl; l++) {
            u32 row = old_blocks_x(&t, l) * x->bpb, rows = old_blocks_y(&t, l);
            off = old_level_offset(&t, l, &tm) + (k ? k * old_face_stride(&t) : 0);
            put(o, off);
            put(o, tm);
            put(o, row);
            put(o, rows);
            put(o, row / x->cpb);
            put(o, x->copy);
            if (x->conv) {
                u32 bw = old_blocks_x(&t, l);
                put(o, (u32)((bw * x->bpb + 63) & ~63ul));
                put(o, bw * (x->bpp / 8));
            }
        }
    put(o, old_level_offset(&t, t.nlvl, NULL));
    put(o, old_face_stride(&t));
    put(o, (u32)(((t.nface == 6 ? 6 * old_face_stride(&t) : old_level_offset(&t, t.nlvl, NULL)) + 4095) & ~4095ul));
}

/* the same as the new texture.c computes it: upload() (level(),
 * face_stride()), upload_conv() (the level's pitch and blocks), create()
 * (g3d_tex_size rounded to 4 KB) */
static void new_layout_words(u32 f, u32 w, u32 h, u32 nlvl, u32 nface, struct words *o)
{
    const struct texmap_fmt *x = &texmap_fmts[f];
    const struct g3d_tex_fmt *hw = &g3d_tex_fmts[x->hw];
    u32 k, l;
    for (k = 0; k < nface; k++)
        for (l = 0; l < nlvl; l++) {
            struct g3d_tex_level lv;
            u32 off = g3d_tex_level(hw, w, h, l, &lv) + (k ? k * g3d_tex_face_stride(hw, w, h, nlvl) : 0);
            u32 row = lv.bx * hw->bpb, rows = lv.by;
            put(o, off);
            put(o, lv.tile_mode);
            put(o, row);
            put(o, rows);
            put(o, row / hw->cpb);
            put(o, hw->copy);
            if (x->conv) {
                put(o, lv.pitch);
                put(o, lv.bx * (x->bpp / 8));
            }
        }
    put(o, g3d_tex_level(hw, w, h, nlvl, NULL));
    put(o, g3d_tex_face_stride(hw, w, h, nlvl));
    put(o, (u32)((g3d_tex_size(hw, w, h, nlvl, nface) + 4095) & ~4095ul));
}

static const u64 addrs[] = { 0x0ull, 0x20000000ull, 0x123456000ull, 0xfffffff000ull };
#define NADDRS (sizeof addrs / sizeof addrs[0])

/* create()'s tic_write call (old texture.c lines 387-388) */
static void old_tic_words(u32 f, u32 w, u32 h, u32 nlvl, int cube, u64 addr, struct words *o)
{
    static old_SURFREC lv[6 * MAX_LEVELS];
    old_TEX t;
    u32 tm0, e[8], i;
    old_tex(&t, lv, f, w, h, nlvl, cube ? 6 : 1);
    old_level_offset(&t, 0, &tm0);
    old_tic_write(e, f, addr, tm0, cube, w, h, nlvl);
    for (i = 0; i < 8; i++) put(o, e[i]);
}

/* the new tic_write */
static void new_tic_words(u32 f, u32 w, u32 h, u32 nlvl, int cube, u64 addr, struct words *o)
{
    const struct g3d_tex_fmt *hw = &g3d_tex_fmts[texmap_fmts[f].hw];
    struct g3d_tex_level l0;
    struct g3d_tic d;
    u32 e[8], i;
    g3d_tex_level(hw, w, h, 0, &l0);
    d.tic0 = hw->tic0;
    d.addr = addr;
    d.target = cube ? G3D_TEX_CUBE : G3D_TEX_2D;
    d.tile_mode = l0.tile_mode;
    d.width = w;
    d.height = h;
    d.levels = nlvl;
    memset(e, 0xee, sizeof e);
    g3d_tic_entry(e, &d);
    for (i = 0; i < 8; i++) put(o, e[i]);
}

/* the stage's sampler states, as sampler() reads them */
struct tsc_case {
    u32 au, av, aw, mag, min, mip, aniso, bias, maxmip, border, dbg, force;
    int cube;
};

static void old_tsc_words(const struct tsc_case *c, struct words *o)
{
    DWORD s[32], k[8], i;
    memset(s, 0, sizeof s);
    s[D3DTSS_ADDRESSU] = c->au;
    s[D3DTSS_ADDRESSV] = c->av;
    s[TS_ADDRESSW] = c->aw;
    s[D3DTSS_MAGFILTER] = c->mag;
    s[D3DTSS_MINFILTER] = c->min;
    s[D3DTSS_MIPFILTER] = c->mip;
    s[D3DTSS_MAXANISOTROPY] = c->aniso;
    s[D3DTSS_MIPMAPLODBIAS] = c->bias;
    s[D3DTSS_MAXMIPLEVEL] = c->maxmip;
    s[D3DTSS_BORDERCOLOR] = c->border;
    old_sampler(s, c->dbg, c->cube, c->force, k);
    for (i = 0; i < 8; i++) put(o, k[i]);
}

/* the new sampler() */
static void new_tsc_words(const struct tsc_case *c, struct words *o)
{
    struct texmap_ts in;
    struct g3d_sampler g;
    u32 k[8], i;
    in.address_u = c->au;
    in.address_v = c->av;
    in.address_w = c->aw;
    in.mag = c->mag;
    in.min = c->min;
    in.mip = c->mip;
    in.max_anisotropy = c->aniso;
    in.lod_bias = c->bias;
    in.max_mip_level = c->maxmip;
    in.border = c->border;
    texmap_sampler(&g, &in, (c->dbg & D3D_PSDBG_POINT) != 0, (c->dbg & D3D_PSDBG_CLAMP) != 0, c->cube, c->force);
    memset(k, 0xee, sizeof k);
    g3d_tsc_entry(k, &g);
    for (i = 0; i < 8; i++) put(o, k[i]);
}

/* ------------------------------------------------------------ groups */

static struct words wo, wn;

static void test_formats(void)
{
    struct group g;
    u32 f;
    memset(&g, 0, sizeof g);
    dg_init(&g.old);
    dg_init(&g.now);
    /* texture.c's formats before the move, then P8 (docs/history/plans/paletted.md), the last */
    CHECK(TEXMAP_NFMT == NFMT + 1, "texmap.h has %u formats, texture.c had %u and P8 came after them", (unsigned)TEXMAP_NFMT,
          (unsigned)NFMT);
    CHECK(TEXMAP_NFMT > NFMT && texmap_fmts[NFMT].bpp == 8 && texmap_fmts[NFMT].fourcc == TM_PAL8 &&
          texmap_fmts[NFMT].hw == G3D_TF_BGRA8 && texmap_fmts[NFMT].conv == TM_CONV_P8 && !texmap_fmts[NFMT].rmask &&
          !texmap_fmts[NFMT].amask, "the P8 row: 8 bits, TM_PAL8, an A8R8G8B8 copy through TM_CONV_P8");
    for (f = 0; f < NFMT && f < TEXMAP_NFMT; f++) {
        wo.n = wn.n = 0;
        old_format_words(f, &wo);
        new_format_words(f, &wn);
        both(&g, &wo, &wn, "format", f, 0, 0, 0);
    }
    report(&g, "formats", REC_FORMATS);
}

static void test_layouts(void)
{
    struct group g;
    u32 f, i, j, n, nface;
    memset(&g, 0, sizeof g);
    dg_init(&g.old);
    dg_init(&g.now);
    for (f = 0; f < NFMT; f++)
        for (i = 0; i < NSIZES; i++)
            for (j = 0; j < NSIZES; j++)
                for (n = 1; n <= full_chain(sizes[i], sizes[j]); n++)
                    for (nface = 1; nface <= 6; nface += 5) {
                        wo.n = wn.n = 0;
                        old_layout_words(f, sizes[i], sizes[j], n, nface, &wo);
                        new_layout_words(f, sizes[i], sizes[j], n, nface, &wn);
                        both(&g, &wo, &wn, "layout", f, sizes[i], sizes[j], n * 10 + nface);
                    }
    report(&g, "layouts", REC_LAYOUTS);
}

static void test_tic(void)
{
    struct group g;
    u32 f, i, j, n, a;
    int cube;
    memset(&g, 0, sizeof g);
    dg_init(&g.old);
    dg_init(&g.now);
    for (f = 0; f < NFMT; f++)
        for (i = 0; i < NSIZES; i++)
            for (j = 0; j < NSIZES; j++)
                for (n = 1; n <= full_chain(sizes[i], sizes[j]); n++)
                    for (cube = 0; cube < 2; cube++)
                        for (a = 0; a < NADDRS; a++) {
                            wo.n = wn.n = 0;
                            old_tic_words(f, sizes[i], sizes[j], n, cube, addrs[a], &wo);
                            new_tic_words(f, sizes[i], sizes[j], n, cube, addrs[a], &wn);
                            both(&g, &wo, &wn, "TIC", f, sizes[i], sizes[j], n * 10 + (u32)cube);
                        }
    report(&g, "TIC", REC_TIC);
}

/* the values each sampler state takes: D3D's own, the invalid ones a
 * runtime could pass through, and the edges of the clamps */
static const u32 v_addr[] = { 0, D3DTADDRESS_WRAP, D3DTADDRESS_MIRROR, D3DTADDRESS_CLAMP, D3DTADDRESS_BORDER, 5, 6,
                              0xffffffffu };
static const u32 v_mag[] = { 0, 1, 2, 3, 4, 5, 6 };
static const u32 v_min[] = { 0, 1, 2, 3, 4 };
static const u32 v_mip[] = { 0, 1, 2, 3, 4 };
static const u32 v_aniso[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 12, 13, 15, 16, 17, 0xffffffffu };
static const u32 v_bias[] = {
    0x00000000u, 0x80000000u, 0x3e800000u /* 0.25 */, 0xbe800000u /* -0.25 */, 0x3f800000u /* 1 */,
    0xbf800000u /* -1 */, 0x3b800000u /* 1/256 */, 0x3b000000u /* 1/512 */, 0xbb000000u /* -1/512 */,
    0x407fdf3bu /* 3.998 */, 0x416e6666u /* 14.9 */, 0x41700000u /* 15 */, 0x41700419u /* 15.001 */,
    0x41800000u /* 16 */, 0x42c80000u /* 100 */, 0xc17fd70au /* -15.99 */, 0xc1800000u /* -16 */,
    0xc18028f6u /* -16.02 */, 0xc1880000u /* -17 */, 0xc47a0000u /* -1000 */, 0x7f800000u /* +inf */,
    0xff800000u /* -inf */, 0x7fc00000u /* NaN */, 0xffc00000u /* -NaN */, 0x00000001u /* denormal */,
    0x7f7fffffu /* FLT_MAX */
};
static const u32 v_maxmip[] = { 0, 1, 2, 3, 7, 12, 13, 14, 15, 16, 255, 0x7fffffffu, 0xffffffffu };
static const u32 v_border[] = { 0, 0xffffffffu, 0x80402010u, 0x00ff0000u, 0xff000000u, 0x12345678u, 0x7f7f7f7fu };
static const u32 v_dbg[] = { 0, D3D_PSDBG_POINT, D3D_PSDBG_CLAMP, D3D_PSDBG_POINT | D3D_PSDBG_CLAMP };
static const u32 v_force[] = { 0, 1, 2, 3, 4, 8, 16, 17 };
#define N(a) (sizeof (a) / sizeof (a)[0])

static void tsc_default(struct tsc_case *c)
{
    memset(c, 0, sizeof *c);
    c->au = c->av = c->aw = D3DTADDRESS_WRAP;
    c->mag = D3DTFG_LINEAR;
    c->min = D3DTFN_LINEAR;
    c->mip = D3DTFP_LINEAR;
    c->aniso = 1;
    c->bias = 0;
    c->maxmip = 0;
    c->border = 0;
}

static struct group tsc_g;

static void tsc_case(const struct tsc_case *c)
{
    wo.n = wn.n = 0;
    old_tsc_words(c, &wo);
    new_tsc_words(c, &wn);
    both(&tsc_g, &wo, &wn, "TSC", c->au | c->av << 8 | c->aw << 16, c->mag | c->min << 8 | c->mip << 16, c->bias,
         c->dbg | c->force << 16 | (u32)c->cube << 31);
}

static u64 rng = 0x9e3779b97f4a7c15ull;
static u32 pick(u32 n)
{
    rng = rng * 6364136223846793005ull + 1442695040888963407ull;
    return (u32)(rng >> 33) % n;
}

static void test_tsc(void)
{
    struct tsc_case c;
    u32 a, b, e, g, i;
    memset(&tsc_g, 0, sizeof tsc_g);
    dg_init(&tsc_g.old);
    dg_init(&tsc_g.now);
    /* the address modes on each axis, the cube rule, PsDebug's CLAMP */
    for (a = 0; a < N(v_addr); a++)
        for (b = 0; b < N(v_addr); b++)
            for (e = 0; e < N(v_addr); e++)
                for (g = 0; g < 2 * N(v_dbg); g++) {
                    tsc_default(&c);
                    c.au = v_addr[a];
                    c.av = v_addr[b];
                    c.aw = v_addr[e];
                    c.cube = (int)(g & 1);
                    c.dbg = v_dbg[g >> 1];
                    tsc_case(&c);
                }
    /* the filters, the anisotropy and its forcing, PsDebug's POINT */
    for (a = 0; a < N(v_mag) * N(v_min) * N(v_mip); a++)
        for (b = 0; b < N(v_aniso); b++)
            for (e = 0; e < N(v_force); e++)
                for (g = 0; g < N(v_dbg); g++) {
                    tsc_default(&c);
                    c.mag = v_mag[a % N(v_mag)];
                    c.min = v_min[a / N(v_mag) % N(v_min)];
                    c.mip = v_mip[a / (N(v_mag) * N(v_min))];
                    c.aniso = v_aniso[b];
                    c.force = v_force[e];
                    c.dbg = v_dbg[g];
                    tsc_case(&c);
                }
    /* LOD bias and MAXMIPLEVEL */
    for (a = 0; a < N(v_bias); a++)
        for (b = 0; b < N(v_maxmip); b++)
            for (g = 0; g < N(v_dbg); g++) {
                tsc_default(&c);
                c.bias = v_bias[a];
                c.maxmip = v_maxmip[b];
                c.dbg = v_dbg[g];
                tsc_case(&c);
            }
    /* border colours */
    for (a = 0; a < N(v_border); a++)
        for (g = 0; g < N(v_dbg); g++) {
            tsc_default(&c);
            c.border = v_border[a];
            c.dbg = v_dbg[g];
            tsc_case(&c);
        }
    /* everything at once */
    for (i = 0; i < 2000000; i++) {
        c.au = v_addr[pick(N(v_addr))];
        c.av = v_addr[pick(N(v_addr))];
        c.aw = v_addr[pick(N(v_addr))];
        c.mag = v_mag[pick(N(v_mag))];
        c.min = v_min[pick(N(v_min))];
        c.mip = v_mip[pick(N(v_mip))];
        c.aniso = v_aniso[pick(N(v_aniso))];
        c.bias = v_bias[pick(N(v_bias))];
        c.maxmip = v_maxmip[pick(N(v_maxmip))];
        c.border = pick(4) ? v_border[pick(N(v_border))] : (u32)(rng >> 16);
        c.dbg = v_dbg[pick(N(v_dbg))];
        c.force = v_force[pick(N(v_force))];
        c.cube = (int)pick(2);
        tsc_case(&c);
    }
    report(&tsc_g, "TSC", REC_TSC);
}

/* ------------------------------------------------------------ zpass.c's depth entries */

/* zpass.c's tic() at 955e74b (lines 120-138, the table addresses as
 * buffers): the Z lock pass's TIC and TSC entry, written by hand */
struct zsurf {
    u64 gpu;
    DWORD width, height;
};

static void old_zpass_words(const struct zsurf *z, struct words *o)
{
    DWORD e[8], k[8], i;
    e[0] = NV_TIC_0_COMPONENTS_SIZES_ZF32 | NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_R_DATA_TYPE__SHIFT |
           NV_G80_TIC_TYPE_UINT << NV_TIC_0_G_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_UINT << NV_TIC_0_B_DATA_TYPE__SHIFT |
           NV_G80_TIC_TYPE_UINT << NV_TIC_0_A_DATA_TYPE__SHIFT | NV_G80_TIC_SOURCE_R << NV_TIC_0_X_SOURCE__SHIFT |
           NV_G80_TIC_SOURCE_R << NV_TIC_0_Y_SOURCE__SHIFT | NV_G80_TIC_SOURCE_R << NV_TIC_0_Z_SOURCE__SHIFT |
           NV_G80_TIC_SOURCE_ONE_FLOAT << NV_TIC_0_W_SOURCE__SHIFT;
    e[1] = (DWORD)z->gpu;
    e[2] = 0x00001000u | NV_TIC_2_BORDER_SOURCE_COLOR | NV_TIC_2_TEXTURE_TYPE_TWO_D_NO_MIPMAP | NV_TIC_2_LAYOUT_BLOCKLINEAR |
           ((DWORD)(z->gpu >> 32) & 0xFF);      /* tile mode 0, no NORMALIZED_COORDS: texel coordinates */
    e[3] = 0x00300000;
    e[4] = 0x80000000u | z->width;
    e[5] = z->height | 1u << 16;
    e[6] = 0x03000000;
    e[7] = 0;
    k[0] = 0x00026000u | NV_G80_TSC_WRAP_CLAMP_TO_EDGE << NV_TSC_0_ADDRESS_U__SHIFT |
           NV_G80_TSC_WRAP_CLAMP_TO_EDGE << NV_TSC_0_ADDRESS_V__SHIFT | NV_G80_TSC_WRAP_CLAMP_TO_EDGE << NV_TSC_0_ADDRESS_P__SHIFT;
    k[1] = NV_TSC_1_MAG_FILTER_NEAREST | NV_TSC_1_MIN_FILTER_NEAREST | NV_TSC_1_MIP_FILTER_NONE;
    k[2] = k[3] = k[4] = k[5] = k[6] = k[7] = 0;
    for (i = 0; i < 8; i++) put(o, e[i]);
    for (i = 0; i < 8; i++) put(o, k[i]);
}

/* the new tic() of zpass.c */
static void new_zpass_words(const struct zsurf *z, struct words *o)
{
    struct g3d_tic d;
    struct g3d_sampler s;
    u32 e[8], k[8], i;
    memset(e, 0xee, sizeof e);
    memset(k, 0xee, sizeof k);
    d.tic0 = G3D_TIC0_Z32F;
    d.addr = z->gpu;
    d.target = G3D_TEX_RECT;
    d.tile_mode = 0;
    d.width = z->width;
    d.height = z->height;
    d.levels = 1;
    g3d_tic_entry(e, &d);
    memset(&s, 0, sizeof s);
    s.wrap_u = s.wrap_v = s.wrap_p = G3D_WRAP_EDGE;
    s.mag = s.min = G3D_FILTER_NEAREST;
    s.mip = G3D_MIP_NONE;
    g3d_tsc_entry(k, &s);
    for (i = 0; i < 8; i++) put(o, e[i]);
    for (i = 0; i < 8; i++) put(o, k[i]);
}

/* every Z buffer size of the size list (D3D's depth buffers go to 4096,
 * 1600x1200 among them) at the four addresses */
#define REC_ZPASS 0xba28f6a1181f6379ull         /* from old_zpass_words, step G3 */

static void test_zpass(void)
{
    struct group g;
    struct zsurf z;
    u32 i, j, a;
    memset(&g, 0, sizeof g);
    dg_init(&g.old);
    dg_init(&g.now);
    for (i = 0; i <= NSIZES; i++)
        for (j = 0; j <= NSIZES; j++)
            for (a = 0; a < NADDRS; a++) {
                z.gpu = addrs[a];
                z.width = i < NSIZES ? sizes[i] : 1600;
                z.height = j < NSIZES ? sizes[j] : 1200;
                wo.n = wn.n = 0;
                old_zpass_words(&z, &wo);
                new_zpass_words(&z, &wn);
                both(&g, &wo, &wn, "zpass", z.width, z.height, a, 0);
            }
    report(&g, "zpass", REC_ZPASS);
}

/* ------------------------------------------------------------ the D3D numbers */

static char *slurp(const char *path)
{
    FILE *fp = fopen(path, "rb");
    char *buf;
    long n;
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    buf = (char *)malloc((size_t)n + 1);
    if (buf && fread(buf, 1, (size_t)n, fp) != (size_t)n) { free(buf); buf = NULL; }
    if (buf) buf[n] = 0;
    fclose(fp);
    return buf;
}

/* NAME = value or #define NAME (value) in a header text; -1 if absent */
static long header_value(const char *text, const char *name)
{
    const char *p = text;
    size_t len = strlen(name);
    while ((p = strstr(p, name)) != NULL) {
        const char *q = p + len;
        int ok = (p == text || !(p[-1] == '_' || (p[-1] >= 'A' && p[-1] <= 'Z') || (p[-1] >= '0' && p[-1] <= '9'))) &&
                 !(*q == '_' || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9'));
        p = q;
        if (!ok) continue;
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '=') q++;
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '(') q++;
        if (*q >= '0' && *q <= '9') return strtol(q, NULL, 0);
    }
    return -1;
}

struct num {
    const char *name;
    long v;
};

static void compare(const char *const *paths, const struct num *vals, u32 n, const char *what)
{
    char *text = NULL;
    u32 i;
    for (i = 0; paths[i] && !text; i++) text = slurp(paths[i]);
    if (!text) { printf("  %s not installed: numbers not compared\n", what); return; }
    for (i = 0; i < n; i++) {
        long v = header_value(text, vals[i].name);
        CHECK(v == vals[i].v, "%s: %s %ld, here %ld", vals[i].name, what, v, vals[i].v);
    }
    printf("  %u numbers match MinGW %s\n", (unsigned)n, what);
    free(text);
}

/* tex_old.h's and texmap.h's numbers against MinGW's headers (texture.c
 * checks texmap.h's against the DDK headers it compiles with) */
static void test_numbers(void)
{
    static const char *const d3dtypes[] = { "/usr/i686-w64-mingw32/include/d3dtypes.h",
                                            "/usr/share/mingw-w64/include/d3dtypes.h", NULL };
    static const char *const d3d8types[] = { "/usr/i686-w64-mingw32/include/d3d8types.h",
                                             "/usr/share/mingw-w64/include/d3d8types.h", NULL };
    static const struct num old7[] = {
        { "D3DTSS_ADDRESSU", D3DTSS_ADDRESSU }, { "D3DTSS_ADDRESSV", D3DTSS_ADDRESSV },
        { "D3DTSS_BORDERCOLOR", D3DTSS_BORDERCOLOR }, { "D3DTSS_MAGFILTER", D3DTSS_MAGFILTER },
        { "D3DTSS_MINFILTER", D3DTSS_MINFILTER }, { "D3DTSS_MIPFILTER", D3DTSS_MIPFILTER },
        { "D3DTSS_MIPMAPLODBIAS", D3DTSS_MIPMAPLODBIAS }, { "D3DTSS_MAXMIPLEVEL", D3DTSS_MAXMIPLEVEL },
        { "D3DTSS_MAXANISOTROPY", D3DTSS_MAXANISOTROPY }, { "D3DTADDRESS_WRAP", D3DTADDRESS_WRAP },
        { "D3DTADDRESS_MIRROR", D3DTADDRESS_MIRROR }, { "D3DTADDRESS_CLAMP", D3DTADDRESS_CLAMP },
        { "D3DTADDRESS_BORDER", D3DTADDRESS_BORDER }, { "D3DTFG_POINT", D3DTFG_POINT },
        { "D3DTFG_LINEAR", D3DTFG_LINEAR }, { "D3DTFG_ANISOTROPIC", D3DTFG_ANISOTROPIC },
        { "D3DTFN_POINT", D3DTFN_POINT }, { "D3DTFN_LINEAR", D3DTFN_LINEAR },
        { "D3DTFN_ANISOTROPIC", D3DTFN_ANISOTROPIC }, { "D3DTFP_NONE", D3DTFP_NONE },
        { "D3DTFP_POINT", D3DTFP_POINT }, { "D3DTFP_LINEAR", D3DTFP_LINEAR },
        { "D3DTADDRESS_WRAP", TM_ADDR_WRAP }, { "D3DTADDRESS_MIRROR", TM_ADDR_MIRROR },
        { "D3DTADDRESS_CLAMP", TM_ADDR_CLAMP }, { "D3DTADDRESS_BORDER", TM_ADDR_BORDER },
        { "D3DTFG_POINT", TM_TFG_POINT }, { "D3DTFG_LINEAR", TM_TFG_LINEAR },
        { "D3DTFG_ANISOTROPIC", TM_TFG_ANISOTROPIC }, { "D3DTFN_POINT", TM_TFN_POINT },
        { "D3DTFN_LINEAR", TM_TFN_LINEAR }, { "D3DTFN_ANISOTROPIC", TM_TFN_ANISOTROPIC },
        { "D3DTFP_NONE", TM_TFP_NONE }, { "D3DTFP_POINT", TM_TFP_POINT }, { "D3DTFP_LINEAR", TM_TFP_LINEAR }
    };
    static const struct num old8[] = {
        { "D3DTSS_ADDRESSW", TS_ADDRESSW }, { "D3DTADDRESS_MIRRORONCE", 5 },
        { "D3DFMT_Q8W8V8U8", D3DFMT_Q8W8V8U8 }, { "D3DFMT_V16U16", D3DFMT_V16U16 },
        { "D3DTADDRESS_MIRRORONCE", TM_ADDR_MIRRORONCE }, { "D3DFMT_L6V5U5", TM_FMT_L6V5U5 },
        { "D3DFMT_Q8W8V8U8", TM_FMT_Q8W8V8U8 }, { "D3DFMT_V16U16", TM_FMT_V16U16 }
    };
    compare(d3dtypes, old7, N(old7), "d3dtypes.h");
    compare(d3d8types, old8, N(old8), "d3d8types.h");
}

int main(void)
{
    test_numbers();
    test_formats();
    test_layouts();
    test_tic();
    test_tsc();
    test_zpass();
    printf("test_texmap: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
