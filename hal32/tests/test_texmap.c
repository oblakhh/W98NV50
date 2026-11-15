/*
 * test_texmap.c - the texture layout, TIC and TSC words of
 * hal32/d3d/texture.c, recorded before step G3 of the OpenGL phase moved
 * their D3D-independent parts into pushbuf/g3d_tex.c
 * (docs/plans/opengl-plan.md section 8).
 *
 * tex_old.h holds texture.c's functions as they were (commit 6545b0e).
 * This test runs them over a broad set of cases and pins what they
 * produce with one FNV-1a digest per group, taken from that code:
 *   formats  every row of the format table (17 Direct3D formats);
 *   layouts  every format x 46 widths x 46 heights (1 to 4096, powers of
 *            two and their neighbours) x every mip count down to 1x1 x
 *            one face or six: each level's offset in every face, its tile
 *            mode, row bytes and rows, the 2D-engine copy's width and
 *            format, the chain's size, the face stride, the BO's size;
 *   TIC      the same formats, sizes and mip counts, 2D and cube, at four
 *            GPU addresses (one above 4 GB): the eight words;
 *   TSC      every address mode (D3D's five and three invalid values) on
 *            every axis with and without the cube rule and PsDebug's
 *            CLAMP; every MAG x MIN x MIP filter (valid and invalid
 *            values) x MAXANISOTROPY x the forced anisotropy x PsDebug's
 *            POINT; LOD bias (NaN, infinities, out of range) x
 *            MAXMIPLEVEL; border colours; two million random
 *            combinations of all of them: the eight words.
 * The digests make the record independent of tex_old.h staying as it is.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tex_old.h"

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

static void dg_str(struct digest *d, const char *s)
{
    while (*s) dg_word(d, (u8)*s++);
    dg_word(d, 0);
}

/* the digests of texture.c at 6545b0e over the cases below */
#define REC_FORMATS 0x9ed8dd5514bb6970ull
#define REC_LAYOUTS 0xc954aebeb45b93e5ull
#define REC_TIC     0x7073729779fb841dull
#define REC_TSC     0x2077b3d76f513b23ull

/* ------------------------------------------------------------ the old code's cases */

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

static void old_format_words(u32 f, struct digest *d)
{
    const old_TXFMT *x = &old_fmts[f];
    dg_word(d, x->bpp);
    dg_word(d, x->rmask);
    dg_word(d, x->amask);
    dg_word(d, x->fourcc);
    dg_word(d, x->bw);
    dg_word(d, x->bpb);
    dg_word(d, x->tic0);
    dg_word(d, x->copy);
    dg_word(d, x->cpb);
    dg_str(d, x->name);
    dg_word(d, x->conv);
}

/* what upload(), upload_conv() and create() compute from the layout
 * (texture.c lines 360, 710, 737-738, 758) */
static void old_layout_words(u32 f, u32 w, u32 h, u32 nlvl, u32 nface, struct digest *d)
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
            dg_word(d, off);
            dg_word(d, tm);
            dg_word(d, row);
            dg_word(d, rows);
            dg_word(d, row / x->cpb);
            dg_word(d, x->copy);
            if (x->conv) {
                u32 bw = old_blocks_x(&t, l);
                dg_word(d, (u32)((bw * x->bpb + 63) & ~63ul));
                dg_word(d, bw * (x->bpp / 8));
            }
        }
    dg_word(d, old_level_offset(&t, t.nlvl, NULL));
    dg_word(d, old_face_stride(&t));
    dg_word(d, (u32)(((t.nface == 6 ? 6 * old_face_stride(&t) : old_level_offset(&t, t.nlvl, NULL)) + 4095) & ~4095ul));
}

static const u64 addrs[] = { 0x0ull, 0x20000000ull, 0x123456000ull, 0xfffffff000ull };
#define NADDRS (sizeof addrs / sizeof addrs[0])

/* create()'s tic_write call (texture.c lines 387-388) */
static void old_tic_words(u32 f, u32 w, u32 h, u32 nlvl, int cube, u64 addr, u32 e[8])
{
    static old_SURFREC lv[6 * MAX_LEVELS];
    old_TEX t;
    u32 tm0;
    old_tex(&t, lv, f, w, h, nlvl, cube ? 6 : 1);
    old_level_offset(&t, 0, &tm0);
    old_tic_write(e, f, addr, tm0, cube, w, h, nlvl);
}

/* the stage's sampler states, as sampler() reads them */
struct tsc_case {
    u32 au, av, aw, mag, min, mip, aniso, bias, maxmip, border, dbg, force;
    int cube;
};

static void old_tsc_words(const struct tsc_case *c, u32 k[8])
{
    DWORD s[32];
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
}

/* ------------------------------------------------------------ groups */

static void test_formats(void)
{
    struct digest d;
    u32 f;
    dg_init(&d);
    for (f = 0; f < NFMT; f++) {
        old_format_words(f, &d);
        d.cases++;
    }
    printf("  formats: %u, digest %016llx\n", d.cases, (unsigned long long)d.h);
    CHECK(d.h == REC_FORMATS, "formats digest %016llx, recorded %016llx", (unsigned long long)d.h, REC_FORMATS);
}

static void test_layouts(void)
{
    struct digest d;
    u32 f, i, j, n, nface;
    dg_init(&d);
    for (f = 0; f < NFMT; f++)
        for (i = 0; i < NSIZES; i++)
            for (j = 0; j < NSIZES; j++)
                for (n = 1; n <= full_chain(sizes[i], sizes[j]); n++)
                    for (nface = 1; nface <= 6; nface += 5) {
                        old_layout_words(f, sizes[i], sizes[j], n, nface, &d);
                        d.cases++;
                    }
    printf("  layouts: %u, digest %016llx\n", d.cases, (unsigned long long)d.h);
    CHECK(d.h == REC_LAYOUTS, "layouts digest %016llx, recorded %016llx", (unsigned long long)d.h, REC_LAYOUTS);
}

static void test_tic(void)
{
    struct digest d;
    u32 f, i, j, n, a, w, e[8];
    int cube;
    dg_init(&d);
    for (f = 0; f < NFMT; f++)
        for (i = 0; i < NSIZES; i++)
            for (j = 0; j < NSIZES; j++)
                for (n = 1; n <= full_chain(sizes[i], sizes[j]); n++)
                    for (cube = 0; cube < 2; cube++)
                        for (a = 0; a < NADDRS; a++) {
                            old_tic_words(f, sizes[i], sizes[j], n, cube, addrs[a], e);
                            for (w = 0; w < 8; w++) dg_word(&d, e[w]);
                            d.cases++;
                        }
    printf("  TIC: %u, digest %016llx\n", d.cases, (unsigned long long)d.h);
    CHECK(d.h == REC_TIC, "TIC digest %016llx, recorded %016llx", (unsigned long long)d.h, REC_TIC);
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

static void tsc_case(const struct tsc_case *c, struct digest *d)
{
    u32 k[8], w;
    old_tsc_words(c, k);
    for (w = 0; w < 8; w++) dg_word(d, k[w]);
    d->cases++;
}

static u64 rng = 0x9e3779b97f4a7c15ull;
static u32 pick(u32 n)
{
    rng = rng * 6364136223846793005ull + 1442695040888963407ull;
    return (u32)(rng >> 33) % n;
}

static void test_tsc(void)
{
    struct digest d;
    struct tsc_case c;
    u32 a, b, e, g, i;
    dg_init(&d);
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
                    tsc_case(&c, &d);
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
                    tsc_case(&c, &d);
                }
    /* LOD bias and MAXMIPLEVEL */
    for (a = 0; a < N(v_bias); a++)
        for (b = 0; b < N(v_maxmip); b++)
            for (g = 0; g < N(v_dbg); g++) {
                tsc_default(&c);
                c.bias = v_bias[a];
                c.maxmip = v_maxmip[b];
                c.dbg = v_dbg[g];
                tsc_case(&c, &d);
            }
    /* border colours */
    for (a = 0; a < N(v_border); a++)
        for (g = 0; g < N(v_dbg); g++) {
            tsc_default(&c);
            c.border = v_border[a];
            c.dbg = v_dbg[g];
            tsc_case(&c, &d);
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
        tsc_case(&c, &d);
    }
    printf("  TSC: %u, digest %016llx\n", d.cases, (unsigned long long)d.h);
    CHECK(d.h == REC_TSC, "TSC digest %016llx, recorded %016llx", (unsigned long long)d.h, REC_TSC);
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
        { "D3DTFP_POINT", D3DTFP_POINT }, { "D3DTFP_LINEAR", D3DTFP_LINEAR }
    };
    static const struct num old8[] = {
        { "D3DTSS_ADDRESSW", TS_ADDRESSW }, { "D3DTADDRESS_MIRRORONCE", 5 },
        { "D3DFMT_Q8W8V8U8", D3DFMT_Q8W8V8U8 }, { "D3DFMT_V16U16", D3DFMT_V16U16 }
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
    printf("test_texmap: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
