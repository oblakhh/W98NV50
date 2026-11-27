/* SPDX-License-Identifier: MIT */
/* test_gl_tex.c - textures on the host (tex.c, ffmap.c), over the fake
 * channel, whose 2D engine model carries out the uploads into the
 * block-linear chains (fake.c: every tile mode, 1, 2 and 4 bytes a texel):
 *   - names: chosen by the application, glGenTextures, glIsTexture,
 *     glDeleteTextures of a bound texture, the errors;
 *   - every storage format from every client format and data type, each
 *     level of a chain at the offset and in the layout g3d_tex gives,
 *     against a conversion written here from GL 1.1 3.6.3 and table 3.15;
 *     unpack alignment; sub-images; re-specification;
 *   - completeness (3.8.9) and the unit it disables;
 *   - the environment: every mode times every base format, through
 *     ffmap.c, the key builder and the generated pixel program run by the
 *     interpreter on the texel the format's TIC swizzle delivers, against
 *     a reference written from table 3.11;
 *   - the TIC and TSC entries and bindings a draw sends, GL_CLAMP as
 *     clamp-to-edge and under GL_OPT_CLAMP_SPEC, the TIC cache going round
 *     its 2048 entries, buffers freed after their fence;
 *   - GL 1.3's GL_CLAMP_TO_BORDER (GL_ARB_texture_border_clamp's row):
 *     refused while neither is in force; the TSC's BORDER on s, t and a 3D
 *     texture's r, not on a cube map's; the border colour in the entry as
 *     each storage is to sample it (tex.c border_hw), also GL_CLAMP's under
 *     GL_OPT_CLAMP_SPEC, made again when the storage changes;
 *   - GL 1.4's GL_MIRRORED_REPEAT (the rows pending: GL_OPT_EXT_TEST) as
 *     the TSC's MIRROR on s, t and a 3D texture's r, a cube map's faces at
 *     the edge, and the object's GL_TEXTURE_LOD_BIAS (version 14 only)
 *     summed with the unit's into the TSC's bias field, clamped to 15;
 *   - gl_drv_share;
 *   - 3D chains (pushbuf/g3d_tex.h, GL 1.2's storage): the fake's layout
 *     of a 3D level, written from Mesa's formulas, against g3d_tex.c's for
 *     every texel of every level over the sizes up to 64 x 64 x 64 in a
 *     stride and the corners of the limit; slices and boxes written and
 *     read back through the fake's 2D engine and M2MF with the sequences
 *     the card passed (gl-gpu g3d3d), a source layer refused;
 *   - S3TC chains (docs/history/plans/s3tc-plan.md WP2): the fake's block layout
 *     against g3d_tex.c's for every level of every power-of-two size, the
 *     face stride; the four storages' border colour in the TSC entry. */
#include "gltest.h"
#include "pb_nv50.h"
#include "hw/nv50_m2mf.h"
#include "interp/interp.h"
#include "frontend/ffconst.h"
#include "ir/ir.h"
#include <math.h>

#define S3 NV50_SUBCH_3D

/* a point, and the batch kicked: the fake decodes (and blits) at the kick */
static void draw_point(void)
{
    G(Begin)(GL_POINTS);
    G(TexCoord2f)(0.5f, 0.5f);
    G(Vertex2f)(0.0f, 0.0f);
    G(End)();
    G(Flush)();
}

static GLenum err(void)
{
    return G(GetError)();
}

/* ------------------------------------------------------------ names */

static void names(void)
{
    GLuint n[8], k;
    GLint b;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    /* names the application chose (Quake's way): an object from the first bind */
    CHECK(G(IsTexture)(1153) == GL_FALSE);
    G(BindTexture)(GL_TEXTURE_2D, 1153);
    CHECK(err() == GL_NO_ERROR && G(IsTexture)(1153) == GL_TRUE);
    G(GetIntegerv)(GL_TEXTURE_BINDING_2D, &b);
    CHECK(b == 1153);
    G(GetIntegerv)(GL_MAX_TEXTURE_SIZE, &b);        /* caps.c, tex/max-size */
    CHECK(b == GL_TEX_MAX && err() == GL_NO_ERROR);
    G(BindTexture)(GL_TEXTURE_2D, 1);
    G(BindTexture)(GL_TEXTURE_2D, 0x7fffffff);
    CHECK(G(IsTexture)(1) && G(IsTexture)(0x7fffffff) && !G(IsTexture)(0) && !G(IsTexture)(2));
    /* glGenTextures: unused names, reserved, not textures until bound */
    G(GenTextures)(4, n);
    CHECK(err() == GL_NO_ERROR);
    for (k = 0; k < 4; k++) {
        CHECKF(n[k] != 0 && n[k] != 1 && n[k] != 1153 && n[k] != 0x7fffffff, "name %u", n[k]);
        CHECK(G(IsTexture)(n[k]) == GL_FALSE);
    }
    CHECK(n[0] != n[1] && n[1] != n[2] && n[2] != n[3] && n[0] != n[3]);
    G(GenTextures)(2, n + 4);
    CHECK(n[4] != n[0] && n[4] != n[1] && n[4] != n[2] && n[4] != n[3] && n[5] != n[4]);
    G(BindTexture)(GL_TEXTURE_2D, n[0]);
    CHECK(G(IsTexture)(n[0]) == GL_TRUE);
    /* deleting the bound texture binds the default one (3.8.8); its name is free */
    G(DeleteTextures)(1, n);
    G(GetIntegerv)(GL_TEXTURE_BINDING_2D, &b);
    CHECK(b == 0 && G(IsTexture)(n[0]) == GL_FALSE && err() == GL_NO_ERROR);
    k = 0;
    G(DeleteTextures)(1, &k);            /* 0 and unknown names: ignored */
    k = 999999;
    G(DeleteTextures)(1, &k);
    CHECK(err() == GL_NO_ERROR);
    /* errors */
    G(GenTextures)(-1, n);
    CHECK(err() == GL_INVALID_VALUE);
    G(DeleteTextures)(-1, n);
    CHECK(err() == GL_INVALID_VALUE);
    G(BindTexture)(GL_TEXTURE, 3);
    CHECK(err() == GL_INVALID_ENUM);
    G(BindTexture)(GL_TEXTURE_1D, 3);    /* 1D textures (WP4): a name of either target, not both */
    CHECK(err() == GL_NO_ERROR && C->bound_1d[0]->name == 3 && C->bound_1d[0]->target == GL_TEXTURE_1D);
    G(BindTexture)(GL_TEXTURE_2D, 3);
    CHECK(err() == GL_INVALID_OPERATION);
    G(BindTexture)(GL_TEXTURE_1D, 0);
    CHECK(err() == GL_NO_ERROR && C->bound_1d[0] == C->def_1d);
    G(Begin)(GL_POINTS);
    G(BindTexture)(GL_TEXTURE_2D, 5);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION && !G(IsTexture)(5));
    teardown();
}

/* ------------------------------------------------------------ images */

/* texel (x, y) of level l of the texture bound to unit 0, as stored */
static const u8 *stored(u32 l, u32 x, u32 y)
{
    struct gl_texobj *t = C->bound[0];
    const struct g3d_tex_fmt *f = gl_tex_fmt(t->img[l].hw);
    struct g3d_tex_level lv;
    u32 off = g3d_tex_level(f, t->w0, t->h0, l, &lv);
    u8 *base = (u8 *)fake_cpu(&F, t->bo.gpu);
    if (!base) return NULL;
    return base + off + fake_surf_off(lv.pitch, f->bpb, lv.tile_mode, x, y);
}

/* GL 1.1's colour formats and GL_EXT_bgra's two (formats() runs with
 * GL_OPT_EXT_TEST: the extension is pending in caps.c) */
#define NFMT 10
static const GLenum client_fmts[NFMT] = { GL_RGBA, GL_RGB, GL_LUMINANCE, GL_LUMINANCE_ALPHA, GL_ALPHA, GL_RED, GL_GREEN,
                                          GL_BLUE, GL_BGR_EXT, GL_BGRA_EXT };
static const u32 client_nc[NFMT] = { 4, 3, 1, 2, 1, 1, 1, 1, 3, 4 };
static const GLenum types[7] = { GL_UNSIGNED_BYTE, GL_BYTE, GL_UNSIGNED_SHORT, GL_SHORT, GL_UNSIGNED_INT, GL_INT,
                                 GL_FLOAT };
static const u32 type_size[7] = { 1, 1, 2, 2, 4, 4, 4 };

/* element e of the source data: an unsigned-byte value v as the type
 * (the largest values of the signed types are positive: v / 255 * max) */
static void put_elem(u8 *p, GLenum type, u32 v)
{
    switch (type) {
    case GL_UNSIGNED_BYTE: *p = (u8)v; break;
    case GL_BYTE: { GLbyte b = (GLbyte)(v / 2); memcpy(p, &b, 1); break; }          /* 0..127 */
    case GL_UNSIGNED_SHORT: { GLushort s = (GLushort)(v * 257u); memcpy(p, &s, 2); break; }
    case GL_SHORT: { GLshort s = (GLshort)(v * 128u); memcpy(p, &s, 2); break; }      /* 0..32640 */
    case GL_UNSIGNED_INT: { GLuint i = v * 16843009u; memcpy(p, &i, 4); break; }
    case GL_INT: { GLint i = (GLint)(v * 8388608u); memcpy(p, &i, 4); break; }        /* 0..2^31 - 2^23 */
    default: { GLfloat f = (GLfloat)v / 255.0f; memcpy(p, &f, 4); break; }
    }
}

/* the byte GL's conversion gives for that element (table 2.6 for the
 * signed types, then the clamp and round(255 c)) */
static int conv_elem(GLenum type, u32 v)
{
    double f;
    switch (type) {
    case GL_BYTE: f = (2.0 * (double)(v / 2) + 1.0) / 255.0; break;
    case GL_SHORT: f = (2.0 * (double)(v * 128u) + 1.0) / 65535.0; break;
    case GL_INT: f = (2.0 * (double)(v * 8388608u) + 1.0) / 4294967295.0; break;
    default: f = v / 255.0; break;
    }
    if (f > 1.0) f = 1.0;
    return (int)(f * 255.0f + 0.5f);
}

/* the stored bytes of a pixel of client format fmt for internal base `base`
 * (3.6.3: luminance into R, G, B; then table 3.15) */
static u32 expect_px(u32 base, GLenum fmt, const int c[4], u8 *o)
{
    int r = 0, g = 0, b = 0, a = 255;
    switch (fmt) {
    case GL_RGBA: r = c[0]; g = c[1]; b = c[2]; a = c[3]; break;
    case GL_RGB: r = c[0]; g = c[1]; b = c[2]; break;
    case GL_LUMINANCE: r = g = b = c[0]; break;
    case GL_LUMINANCE_ALPHA: r = g = b = c[0]; a = c[1]; break;
    case GL_ALPHA: a = c[0]; break;
    case GL_RED: r = c[0]; break;
    case GL_GREEN: g = c[0]; break;
    case GL_BGR_EXT: b = c[0]; g = c[1]; r = c[2]; break;              /* GL_EXT_bgra: blue first */
    case GL_BGRA_EXT: b = c[0]; g = c[1]; r = c[2]; a = c[3]; break;
    default: b = c[0]; break;
    }
    switch (base) {
    case GL_BASE_RGBA: o[0] = (u8)r; o[1] = (u8)g; o[2] = (u8)b; o[3] = (u8)a; return 4;
    case GL_BASE_RGB: o[0] = (u8)r; o[1] = (u8)g; o[2] = (u8)b; o[3] = 255; return 4;
    case GL_BASE_LUMINANCE: case GL_BASE_INTENSITY: o[0] = (u8)r; return 1;
    case GL_BASE_ALPHA: o[0] = (u8)a; return 1;
    default: o[0] = (u8)r; o[1] = (u8)a; return 2;
    }
}

/* source value of component k of texel (x, y) of level l */
static u32 val(u32 l, u32 x, u32 y, u32 k)
{
    return (x * 37u + y * 11u + k * 71u + l * 13u + 5u) & 255u;
}

static void formats(void)
{
    static const struct { GLint internal; u32 base; } ifs[] = {
        { GL_RGBA8, GL_BASE_RGBA }, { 4, GL_BASE_RGBA }, { GL_RGBA4, GL_BASE_RGBA }, { GL_RGB5_A1, GL_BASE_RGBA },
        { GL_RGB8, GL_BASE_RGB }, { 3, GL_BASE_RGB }, { GL_RGB5, GL_BASE_RGB }, { GL_R3_G3_B2, GL_BASE_RGB },
        { GL_LUMINANCE8, GL_BASE_LUMINANCE }, { 1, GL_BASE_LUMINANCE }, { GL_ALPHA8, GL_BASE_ALPHA },
        { GL_INTENSITY8, GL_BASE_INTENSITY }, { GL_LUMINANCE8_ALPHA8, GL_BASE_LUMINANCE_ALPHA },
        { 2, GL_BASE_LUMINANCE_ALPHA },
    };
    static u8 src[64 * 32 * 16 + 64];
    u32 i, f, t, l, x, y, bad, total = 0;
    /* GL_EXT_bgra's formats are refused while it is not reported */
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_BGRA_EXT, GL_UNSIGNED_BYTE, src);
    if (gl_caps_has_ext("GL_EXT_bgra")) CHECK(err() == GL_NO_ERROR && C->bound[0]->img[0].w == 1);
    else CHECK(err() == GL_INVALID_ENUM && C->bound[0]->img[0].w == 0);
    teardown();
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    setup_opts = 0;
    G(BindTexture)(GL_TEXTURE_2D, 7);
    for (i = 0; i < sizeof ifs / sizeof ifs[0]; i++)
        for (f = 0; f < NFMT; f++)
            for (t = 0; t < 7; t++) {
                /* a 64 x 16 chain down to 1 x 1, every level given; GL's
                 * default unpack alignment of 4 */
                u32 W = 64, H = 16, nl = 7;
                if (t && (i % 3) && f > 1) continue;     /* every type with a few formats, not the whole cube */
                bad = 0;
                for (l = 0; l < nl; l++) {
                    u32 w = W >> l ? W >> l : 1, h = H >> l ? H >> l : 1, es = type_size[t], nc = client_nc[f];
                    u32 row = w * nc * es, stride = es >= 4 ? row : (row + 3) / 4 * 4, k;
                    memset(src, 0xa5, sizeof src);
                    for (y = 0; y < h; y++)
                        for (x = 0; x < w; x++)
                            for (k = 0; k < nc; k++) put_elem(src + y * stride + (x * nc + k) * es, types[t], val(l, x, y, k));
                    G(TexImage2D)(GL_TEXTURE_2D, (GLint)l, ifs[i].internal, (GLsizei)w, (GLsizei)h, 0, client_fmts[f],
                                  types[t], src);
                }
                CHECKF(err() == GL_NO_ERROR, "internal %x format %x type %x", ifs[i].internal, client_fmts[f], types[t]);
                G(Finish)();
                CHECK(gl_tex_complete(C->bound[0]));
                for (l = 0; l < nl; l++) {
                    u32 w = W >> l ? W >> l : 1, h = H >> l ? H >> l : 1;
                    for (y = 0; y < h; y++)
                        for (x = 0; x < w; x++) {
                            int c[4];
                            u8 want[4];
                            const u8 *got = stored(l, x, y);
                            u32 k, n;
                            for (k = 0; k < 4; k++) c[k] = conv_elem(types[t], val(l, x, y, k));
                            n = expect_px(ifs[i].base, client_fmts[f], c, want);
                            if (!got || memcmp(got, want, n)) {
                                if (!bad)
                                    fprintf(stderr, "  internal %x format %x type %x: level %u texel %u,%u: %02x%02x%02x%02x, "
                                            "want %02x%02x%02x%02x\n", ifs[i].internal, client_fmts[f], types[t], l, x, y,
                                            got ? got[0] : 0, got ? got[1] : 0, got && n > 2 ? got[2] : 0, got && n > 3 ? got[3] : 0,
                                            want[0], n > 1 ? want[1] : 0, n > 2 ? want[2] : 0, n > 3 ? want[3] : 0);
                                bad++;
                            }
                            total++;
                        }
                }
                CHECKF(bad == 0, "internal %x format %x type %x: %u texels wrong", ifs[i].internal, client_fmts[f], types[t], bad);
            }
    printf("test_gl_tex: %u texels compared\n", total);
    CHECK(F.bad_blits == 0 && F.bad_headers == 0);
    teardown();
}

/* the unpack alignment (3.6.3) with rows of 1, 2 and 4 RGB texels, a
 * sub-image of every texel size, and re-specification */
static void unpack_sub(void)
{
    static u8 src[4096];
    u32 a, w, x, y, bad;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(BindTexture)(GL_TEXTURE_2D, 3);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    for (a = 1; a <= 8; a *= 2)
        for (w = 1; w <= 4; w *= 2) {
            u32 row = w * 3, stride = (row + a - 1) / a * a;
            memset(src, 0xee, sizeof src);
            for (y = 0; y < 4; y++)
                for (x = 0; x < w; x++) {
                    src[y * stride + x * 3 + 0] = (u8)(x + 10 * y);
                    src[y * stride + x * 3 + 1] = (u8)(x + 10 * y + 100);
                    src[y * stride + x * 3 + 2] = (u8)(200 - x - y);
                }
            G(PixelStorei)(GL_UNPACK_ALIGNMENT, (GLint)a);
            G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGB, (GLsizei)w, 4, 0, GL_RGB, GL_UNSIGNED_BYTE, src);
            G(Finish)();
            bad = 0;
            for (y = 0; y < 4; y++)
                for (x = 0; x < w; x++) {
                    const u8 *g = stored(0, x, y);
                    if (!g || g[0] != (u8)(x + 10 * y) || g[1] != (u8)(x + 10 * y + 100) || g[2] != (u8)(200 - x - y) ||
                        g[3] != 255)
                        bad++;
                }
            CHECKF(bad == 0, "alignment %u, %u texels a row: %u wrong", a, w, bad);
        }
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 4);
    CHECK(err() == GL_NO_ERROR);
    /* sub-images: a 32 x 16 L8 level, rectangles at odd places */
    {
        static const struct { u32 x, y, w, h; } r[4] = { { 3, 5, 7, 2 }, { 31, 0, 1, 1 }, { 0, 15, 32, 1 }, { 9, 1, 1, 13 } };
        static u8 want[16][32];
        u32 k;
        for (y = 0; y < 16; y++)
            for (x = 0; x < 32; x++) {
                want[y][x] = (u8)(x * 7 + y);
                src[y * 32 + x] = want[y][x];
            }
        G(TexImage2D)(GL_TEXTURE_2D, 0, GL_LUMINANCE, 32, 16, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, src);
        for (k = 0; k < 4; k++) {
            u32 i, j, stride = (r[k].w + 3) / 4 * 4;
            for (j = 0; j < r[k].h; j++)
                for (i = 0; i < r[k].w; i++) {
                    src[j * stride + i] = (u8)(250 - k * 20 - i - j);
                    want[r[k].y + j][r[k].x + i] = src[j * stride + i];
                }
            G(TexSubImage2D)(GL_TEXTURE_2D, 0, (GLint)r[k].x, (GLint)r[k].y, (GLsizei)r[k].w, (GLsizei)r[k].h, GL_LUMINANCE,
                             GL_UNSIGNED_BYTE, src);
        }
        CHECK(err() == GL_NO_ERROR);
        G(Finish)();
        bad = 0;
        for (y = 0; y < 16; y++)
            for (x = 0; x < 32; x++) {
                const u8 *g = stored(0, x, y);
                if (!g || *g != want[y][x]) bad++;
            }
        CHECKF(bad == 0, "L8 sub-images: %u texels wrong", bad);
        /* RGBA bytes into an LA8 level, and the errors */
        G(TexImage2D)(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, 8, 8, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, NULL);
        for (k = 0; k < 4 * 4 * 4; k++) src[k] = (u8)(k * 3);
        G(TexSubImage2D)(GL_TEXTURE_2D, 0, 4, 4, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, src);
        G(Finish)();
        bad = 0;
        for (y = 0; y < 4; y++)
            for (x = 0; x < 4; x++) {
                const u8 *g = stored(0, 4 + x, 4 + y);
                if (!g || g[0] != src[(y * 4 + x) * 4] || g[1] != src[(y * 4 + x) * 4 + 3]) bad++;
            }
        CHECKF(bad == 0, "RGBA into LA8: %u texels wrong", bad);
        CHECK(err() == GL_NO_ERROR);
        G(TexSubImage2D)(GL_TEXTURE_2D, 0, 6, 0, 4, 1, GL_RGBA, GL_UNSIGNED_BYTE, src);
        CHECK(err() == GL_INVALID_VALUE);
        G(TexSubImage2D)(GL_TEXTURE_2D, 1, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, src);
        CHECK(err() == GL_INVALID_OPERATION);   /* level 1 not defined */
        G(TexSubImage2D)(GL_TEXTURE_2D, 0, -1, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, src);
        CHECK(err() == GL_INVALID_VALUE);
        G(TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_BITMAP, src);
        CHECK(err() == GL_INVALID_ENUM);
    }
    /* image errors */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 3, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
    CHECK(err() == GL_INVALID_VALUE);               /* not a power of two */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 8192, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_INVALID_VALUE);               /* above GL_TEX_MAX */
    G(TexImage2D)(GL_TEXTURE_2D, 3, GL_RGBA, 1024, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_INVALID_VALUE);               /* level 3 of 8192 */
    G(TexImage2D)(GL_TEXTURE_2D, -1, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
    CHECK(err() == GL_INVALID_VALUE);
    G(TexImage2D)(GL_TEXTURE_2D, 0, 5, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
    CHECK(err() == GL_INVALID_VALUE);               /* internal format */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA8, GL_UNSIGNED_BYTE, src);
    CHECK(err() == GL_INVALID_ENUM);                /* format */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_DOUBLE, src);
    CHECK(err() == GL_INVALID_ENUM);                /* type */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 6, 6, 1, GL_RGBA, GL_UNSIGNED_BYTE, src);
    CHECK(err() == GL_NO_ERROR && strstr(F.last_line, "border") &&     /* E4: the 4 x 4 interior kept */
          C->bound[0]->img[0].w == 4 && C->bound[0]->img[0].border == 1);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 5, 5, 1, GL_RGBA, GL_UNSIGNED_BYTE, src);
    CHECK(err() == GL_INVALID_VALUE);               /* 3 + 2: not 2^n + 2 */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 2, GL_RGBA, GL_UNSIGNED_BYTE, src);
    CHECK(err() == GL_INVALID_VALUE);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, src);
    CHECK(err() == GL_NO_ERROR);                    /* WP4: indices through the I_TO_x maps (test_gl_teximage) */
    G(TexImage2D)(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && C->proxy[1][0].w == 4);    /* WP4: recorded (test_gl_teximage) */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4096, 4096, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && C->bound[0]->nlvl == 13);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 0, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && C->bound[0]->img[0].w == 0 && !gl_tex_complete(C->bound[0]));
    teardown();
}

/* ------------------------------------------------------------ completeness */

static void level(u32 l, u32 w, u32 h, GLint internal)
{
    static u8 px[64 * 64 * 4];
    G(TexImage2D)(GL_TEXTURE_2D, (GLint)l, internal, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
}

static void completeness(void)
{
    struct gl_texobj *t;
    u32 l;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(Enable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 9);
    t = C->bound[0];
    CHECK(!gl_tex_complete(t));                     /* no image */
    draw_point();
    CHECK(C->unit_on[0] == 0);
    level(0, 16, 4, GL_RGBA);
    CHECK(!gl_tex_complete(t));                     /* NEAREST_MIPMAP_LINEAR wants levels 1..4 */
    draw_point();
    CHECK(C->unit_on[0] == 0);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    CHECK(gl_tex_complete(t));
    draw_point();
    CHECK(C->unit_on[0] == 1 && C->unit_base[0] == GL_BASE_RGBA);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
    level(1, 8, 2, GL_RGBA);
    level(2, 4, 1, GL_RGBA);
    level(4, 1, 1, GL_RGBA);
    CHECK(!gl_tex_complete(t));                     /* level 3 missing */
    level(3, 2, 2, GL_RGBA);
    CHECK(!gl_tex_complete(t));                     /* level 3 of the wrong size */
    level(3, 2, 1, GL_RGB);
    CHECK(!gl_tex_complete(t));                     /* of another format */
    level(3, 2, 1, GL_RGBA8);
    CHECK(gl_tex_complete(t));                      /* the same storage, asked another way */
    draw_point();
    CHECK(C->unit_on[0] == 1);
    G(Disable)(GL_TEXTURE_2D);
    draw_point();
    CHECK(C->unit_on[0] == 0);
    G(Enable)(GL_TEXTURE_2D);
    /* level 0 again in another size: the other levels are dropped from the chain */
    level(0, 32, 8, GL_RGBA);
    CHECK(!gl_tex_complete(t) && t->w0 == 32 && t->h0 == 8 && t->nlvl == 6);
    for (l = 1; l <= 5; l++) level(l, 32 >> l, 8 >> l ? 8 >> l : 1, GL_RGBA);
    CHECK(gl_tex_complete(t));
    /* levels first, level 0 last: the chain is the one level 1 implies */
    G(BindTexture)(GL_TEXTURE_2D, 10);
    t = C->bound[0];
    level(2, 2, 2, GL_RGB);
    CHECK(t->w0 == 8 && t->h0 == 8 && t->img[2].in_bo);
    level(1, 4, 4, GL_RGB);
    level(3, 1, 1, GL_RGB);
    level(0, 8, 8, GL_RGB);
    CHECK(gl_tex_complete(t) && t->w0 == 8);
    draw_point();
    CHECK(C->unit_on[0] == 1 && C->unit_base[0] == GL_BASE_RGB);
    CHECK(err() == GL_NO_ERROR);
    teardown();
}

/* ------------------------------------------------------------ the environment */

/* GL 1.1 table 3.11 and GL_EXT_texture_env_add's table, written from the
 * specifications: f the fragment, t the texture's components (L and I in
 * t[0], A in t[3]), c the environment colour */
static void ref_env(GLenum mode, u32 base, const double *f, const double *t, const double *c, double *o)
{
    int k;
    double L = t[0], A = t[3];
    for (k = 0; k < 4; k++) o[k] = f[k];            /* what the table leaves alone */
    switch (base) {
    case GL_BASE_ALPHA:
        if (mode == GL_REPLACE) o[3] = A;
        else if (mode != GL_DECAL) o[3] = f[3] * A;
        break;
    case GL_BASE_LUMINANCE:
    case GL_BASE_LUMINANCE_ALPHA:
        for (k = 0; k < 3; k++) {
            if (mode == GL_REPLACE) o[k] = L;
            else if (mode == GL_MODULATE) o[k] = f[k] * L;
            else if (mode == GL_BLEND) o[k] = f[k] * (1 - L) + c[k] * L;
            else if (mode == GL_ADD) o[k] = f[k] + L;
        }
        if (base == GL_BASE_LUMINANCE_ALPHA && mode != GL_DECAL) o[3] = mode == GL_REPLACE ? A : f[3] * A;
        break;
    case GL_BASE_INTENSITY:
        for (k = 0; k < 4; k++) {
            if (mode == GL_REPLACE) o[k] = L;
            else if (mode == GL_MODULATE) o[k] = f[k] * L;
            else if (mode == GL_BLEND) o[k] = f[k] * (1 - L) + c[k] * L;
            else if (mode == GL_ADD) o[k] = f[k] + L;
        }
        break;
    case GL_BASE_RGB:
    case GL_BASE_RGBA:
        for (k = 0; k < 3; k++) {
            if (mode == GL_REPLACE) o[k] = t[k];
            else if (mode == GL_MODULATE) o[k] = f[k] * t[k];
            else if (mode == GL_DECAL) o[k] = base == GL_BASE_RGB ? t[k] : f[k] * (1 - A) + t[k] * A;
            else if (mode == GL_BLEND) o[k] = f[k] * (1 - t[k]) + c[k] * t[k];
            else o[k] = f[k] + t[k];
        }
        if (base == GL_BASE_RGBA && mode != GL_DECAL) o[3] = mode == GL_REPLACE ? A : f[3] * A;
        break;
    }
    for (k = 0; k < 4; k++) o[k] = o[k] < 0 ? 0 : o[k] > 1 ? 1 : o[k];
}

/* what the texture unit returns for stored bytes b of storage th: TIC
 * word 0's sizes say which byte each component is, its swizzle where
 * x, y, z, w come from (nv50_defs.h NV_G80_TIC_SOURCE_*) */
static void sample_hw(u32 th, const u8 *b, float out[4])
{
    u32 tic0 = gl_tex_fmt(th)->tic0, sizes = tic0 & NV_TIC_0_COMPONENTS_SIZES__MASK, k;
    float comp[4] = { 0, 0, 0, 0 };
    if (sizes == NV_TIC_0_COMPONENTS_SIZES_R8) comp[0] = b[0] / 255.0f;
    else if (sizes == NV_TIC_0_COMPONENTS_SIZES_G8R8) { comp[0] = b[0] / 255.0f; comp[1] = b[1] / 255.0f; }
    else for (k = 0; k < 4; k++) comp[k] = b[k] / 255.0f;
    for (k = 0; k < 4; k++) {
        static const u32 sh[4] = { NV_TIC_0_X_SOURCE__SHIFT, NV_TIC_0_Y_SOURCE__SHIFT, NV_TIC_0_Z_SOURCE__SHIFT,
                                   NV_TIC_0_W_SOURCE__SHIFT };
        u32 src = (tic0 >> sh[k]) & 7;
        out[k] = src == NV_G80_TIC_SOURCE_ZERO ? 0.0f : src >= NV_G80_TIC_SOURCE_ONE_INT ? 1.0f
                                                                                       : comp[src - NV_G80_TIC_SOURCE_R];
    }
}

static void environment(void)
{
    static const GLenum modes[5] = { GL_MODULATE, GL_DECAL, GL_BLEND, GL_REPLACE, GL_ADD };
    static const GLint internals[6] = { GL_ALPHA, GL_LUMINANCE, GL_LUMINANCE_ALPHA, GL_INTENSITY, GL_RGB, GL_RGBA };
    static const u32 bases[6] = { GL_BASE_ALPHA, GL_BASE_LUMINANCE, GL_BASE_LUMINANCE_ALPHA, GL_BASE_INTENSITY,
                                  GL_BASE_RGB, GL_BASE_RGBA };
    u32 m, b, trial, runs = 0;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(Disable)(GL_DITHER);
    srand(5);
    for (m = 0; m < 5; m++)
        for (b = 0; b < 6; b++)
            for (trial = 0; trial < 24; trial++) {
                struct ff_d3d_state s;
                struct ffvs_key vk;
                struct ffps_key pk;
                struct sh_ir_module mod;
                struct sh_interp_io io;
                struct sh_diag d;
                struct sh_texture tx;
                static GLfloat k[16][4];
                float texel[4], frag[4];
                double fr[4], te[4], cc[4], want[4];
                u8 bytes[4];
                u32 th = 0, i;
                s32 oc;
                for (i = 0; i < 4; i++) {
                    bytes[i] = (u8)(trial < 2 ? (trial ? 255 : 0) : rand() & 255);
                    frag[i] = (float)(trial == 3 ? 1.0 : (rand() & 255) / 255.0);
                    fr[i] = frag[i];
                    C->env_color[0][i] = (float)((rand() & 255) / 255.0);
                    cc[i] = C->env_color[0][i];
                }
                /* the stored bytes of a texel of this base: L, I in byte 0, LA in 0 and 1 */
                switch (bases[b]) {
                case GL_BASE_ALPHA: th = GL_TH_A8; te[0] = te[1] = te[2] = 0; te[3] = bytes[0] / 255.0; break;
                case GL_BASE_LUMINANCE: th = GL_TH_L8; te[0] = te[1] = te[2] = bytes[0] / 255.0; te[3] = 1; break;
                case GL_BASE_LUMINANCE_ALPHA: th = GL_TH_LA8; te[0] = te[1] = te[2] = bytes[0] / 255.0; te[3] = bytes[1] / 255.0; break;
                case GL_BASE_INTENSITY: th = GL_TH_I8; te[0] = te[1] = te[2] = te[3] = bytes[0] / 255.0; break;
                case GL_BASE_RGB: th = GL_TH_RGBX8; for (i = 0; i < 3; i++) te[i] = bytes[i] / 255.0; te[3] = 1; break;
                default: th = GL_TH_RGBA8; for (i = 0; i < 4; i++) te[i] = bytes[i] / 255.0; break;
                }
                CHECK(gl_tex_fmt(th) == gl_tex_fmt(th));
                (void)internals;
                C->unit_on[0] = 1;
                C->unit_base[0] = (u8)bases[b];
                C->env_mode[0] = modes[m];
                gl_ffmap_state(C, &s);
                ff_build_keys(&s, &vk, &pk, NULL);
                if (sh_build_ffps(&pk, &mod, &d) != SH_OK) {
                    CHECKF(0, "mode %x base %u: ffps: %s", modes[m], bases[b], d.msg);
                    continue;
                }
                sample_hw(th, bytes, texel);
                memset(&tx, 0, sizeof tx);
                tx.target = IR_TEX_2D;
                tx.width = tx.height = tx.depth = 1;
                tx.texels = texel;
                gl_ffmap_ps_constants(C, k, 16);
                sh_interp_io_init(&io);
                io.fconst = (const float (*)[4])k;
                io.nfconst = 16;
                io.tex[0] = &tx;
                for (i = 0; i < mod.ninput; i++) {
                    if (mod.inputs[i].usage == IR_SEM_COLOR && mod.inputs[i].usage_index == 0) memcpy(io.inputs[i], frag, 16);
                    if (mod.inputs[i].usage == IR_SEM_TEXCOORD) {
                        io.inputs[i][0] = io.inputs[i][1] = 0.5f;
                        io.inputs[i][3] = 1.0f;
                    }
                }
                if (sh_interp_run(&mod, &io, &d) != SH_OK || (oc = ir_find_output(&mod, IR_SEM_COLOR, 0)) < 0) {
                    CHECKF(0, "mode %x base %u: interp: %s", modes[m], bases[b], d.msg);
                    ir_module_fini(&mod);
                    continue;
                }
                ref_env(modes[m], bases[b], fr, te, cc, want);
                for (i = 0; i < 4; i++)
                    CHECKF(fabs(io.outputs[oc][i] - want[i]) < 1e-5, "mode %x base %u texel %02x%02x%02x%02x frag %.3f %.3f "
                           "%.3f %.3f env %.3f %.3f %.3f %.3f: component %u is %f, GL says %f", modes[m], bases[b], bytes[0],
                           bytes[1], bytes[2], bytes[3], fr[0], fr[1], fr[2], fr[3], cc[0], cc[1], cc[2], cc[3], i,
                           io.outputs[oc][i], want[i]);
                /* the stage samples exactly when GL's table reads the texture */
                CHECKF((pk.nstages == 1 && pk.st[0].tex == IR_TEX_2D) ==
                       !(modes[m] == GL_DECAL && bases[b] != GL_BASE_RGB && bases[b] != GL_BASE_RGBA),
                       "mode %x base %u: %u stages, tex %u", modes[m], bases[b], pk.nstages, pk.st[0].tex);
                CHECK(vk.tc_out_mask == (pk.st[0].tex ? 1u : 0u));
                ir_module_fini(&mod);
                runs++;
            }
    printf("test_gl_tex: %u environment programs run\n", runs);
    /* no texture: stage 0 off */
    {
        struct ff_d3d_state s;
        struct ffvs_key vk;
        struct ffps_key pk;
        C->unit_on[0] = 0;
        gl_ffmap_state(C, &s);
        ff_build_keys(&s, &vk, &pk, NULL);
        CHECK(pk.nstages == 0 && vk.tc_out_mask == 0);
    }
    /* the entry points */
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);    /* only while GL_EXT_texture_env_add is reported */
    CHECK(err() == (gl_caps_has_ext("GL_EXT_texture_env_add") ? GL_NO_ERROR : GL_INVALID_ENUM) &&
          C->env_mode[0] == GL_ADD);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_DECAL);
    CHECK(err() == GL_NO_ERROR && C->env_mode[0] == GL_DECAL);
    G(TexEnvf)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLfloat)GL_REPLACE);
    CHECK(err() == GL_NO_ERROR && C->env_mode[0] == GL_REPLACE);
    {
        GLfloat cf[4] = { 0.25f, 2.0f, -1.0f, 0.5f };
        GLint ci[4] = { 0x7fffffff, 0, -5, 0x3fffffff };
        G(TexEnvfv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, cf);
        CHECK(C->env_color[0][0] == 0.25f && C->env_color[0][1] == 1.0f && C->env_color[0][2] == 0.0f &&
              C->env_color[0][3] == 0.5f);
        G(TexEnviv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, ci);
        CHECK(C->env_color[0][0] == 1.0f && C->env_color[0][1] < 1e-6f && C->env_color[0][2] == 0.0f &&
              fabs(C->env_color[0][3] - 0.5f) < 1e-6f);
        G(TexEnvf)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, 1.0f);
        CHECK(err() == GL_INVALID_ENUM);
        G(TexEnvi)(GL_TEXTURE_2D, GL_TEXTURE_ENV_MODE, GL_DECAL);
        CHECK(err() == GL_INVALID_ENUM);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_LINEAR);
        CHECK(err() == GL_INVALID_ENUM && C->env_mode[0] == GL_REPLACE);
    }
    teardown();
}

/* ------------------------------------------------------------ entries on the channel */

static const u32 *tic_words(u32 i) { return (const u32 *)((u8 *)fake_cpu(&F, gl_scr.txc.gpu) + i * 32); }
static const u32 *tsc_words(u32 i) { return (const u32 *)((u8 *)fake_cpu(&F, gl_scr.txc.gpu) + G3D_TSC_OFF + i * 32); }

static void entries(void)
{
    static u8 px[16 * 16 * 4];
    struct g3d_sampler s;
    struct g3d_tic d;
    struct g3d_tex_level l0;
    u32 k[8], e[8], bind, tic, tsc, i;
    struct gl_texobj *t;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(Enable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 4);
    t = C->bound[0];
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    {
        GLfloat bc[4] = { 1.0f, 0.5f, 0.25f, 2.0f };
        G(TexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, bc);
    }
    for (i = 0; i < 5; i++) G(TexImage2D)(GL_TEXTURE_2D, (GLint)i, GL_RGBA, 16 >> i, 16 >> i, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CHECK(err() == GL_NO_ERROR && gl_tex_complete(t));
    fake_log_reset(&F);
    draw_point();
    /* the binding: the fragment stage's unit 0 */
    CHECK(fake_count(&F, S3, NV50_3D_BIND_TIC(2)) == 1 && fake_count(&F, S3, NV50_3D_BIND_TSC(2)) == 1);
    CHECK(fake_count(&F, S3, NV50_3D_TIC_FLUSH) == 1 && fake_count(&F, S3, NV50_3D_TEX_CACHE_CTL) == 1);
    bind = fake_nth(&F, S3, NV50_3D_BIND_TIC(2), 0);
    tic = bind >> 9;
    CHECK((bind & 0x1ff) == 1);          /* unit 0, valid */
    tsc = fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) >> 12;
    CHECK((fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) & 0xfff) == 1);
    /* the TIC entry is g3d_tex's for the chain */
    g3d_tex_level(gl_tex_fmt(GL_TH_RGBA8), 16, 16, 0, &l0);
    d.tic0 = g3d_tex_fmts[G3D_TF_RGBA8].tic0;
    d.addr = t->bo.gpu;
    d.target = G3D_TEX_2D;
    d.tile_mode = l0.tile_mode;
    d.width = d.height = 16;
    d.levels = 5;
    g3d_tic_entry(e, &d);
    CHECK(tic == (u32)t->tic && !memcmp(tic_words(tic), e, 32));
    /* the TSC entry: linear-mipmap-linear, nearest magnification, s clamped to the edge (D3) */
    memset(&s, 0, sizeof s);
    s.wrap_u = G3D_WRAP_EDGE;
    s.wrap_v = s.wrap_p = G3D_WRAP_REPEAT;
    s.mag = G3D_FILTER_NEAREST;
    s.min = G3D_FILTER_LINEAR;
    s.mip = G3D_MIP_LINEAR;
    s.max_lod = 15.0f;
    s.border[0] = 1.0f; s.border[1] = 0.5f; s.border[2] = 0.25f; s.border[3] = 1.0f;
    g3d_tsc_entry(k, &s);
    CHECK(!memcmp(tsc_words(tsc), k, 32));
    /* the program samples TEXCOORD0 */
    CHECK(gl_scr.fp && gl_scr.fp->info.ninput >= 2);
    /* a second draw sends no binding, an upload a cache flush */
    fake_log_reset(&F);
    draw_point();
    CHECK(fake_count(&F, S3, NV50_3D_BIND_TIC(2)) == 0 && fake_count(&F, S3, NV50_3D_TIC_FLUSH) == 0);
    G(TexSubImage2D)(GL_TEXTURE_2D, 1, 0, 0, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, px);
    draw_point();
    CHECK(fake_count(&F, S3, NV50_3D_BIND_TIC(2)) == 0 && fake_count(&F, S3, NV50_3D_TIC_FLUSH) == 1);
    CHECK(fake_count(&F, S3, NV50_3D_GRAPH_SERIALIZE) >= 2);   /* before the copy, in the flush */
    /* a parameter change: another TSC entry */
    fake_log_reset(&F);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    draw_point();
    CHECK(fake_count(&F, S3, NV50_3D_BIND_TSC(2)) == 1 && (fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) >> 12) == tsc + 1);
    CHECK(((tsc_words(tsc + 1)[0] >> NV_TSC_0_ADDRESS_V__SHIFT) & 7) == G3D_WRAP_EDGE);
    /* back to the first parameters: the first entry again */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    fake_log_reset(&F);
    draw_point();
    CHECK((fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) >> 12) == tsc && gl_scr.ntsc == tsc + 2);
    /* wraps and filters: the errors, and GL_CLAMP_TO_EDGE without its
     * extension (with it: test_gl_texlod) */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    if (gl_caps_has_ext("GL_EXT_texture_edge_clamp")) {
        CHECK(err() == GL_NO_ERROR && t->wrap_s == GL_CLAMP_TO_EDGE);
        G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    } else {
        CHECK(err() == GL_INVALID_ENUM && t->wrap_s == GL_CLAMP);
    }
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    CHECK(err() == GL_INVALID_ENUM);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, 1.0f);
    CHECK(err() == GL_INVALID_ENUM);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_PRIORITY, 0);
    CHECK(err() == GL_NO_ERROR && t->priority == 0.0f);
    G(TexParameteri)(GL_TEXTURE_2D, 0x1234, 0);
    CHECK(err() == GL_INVALID_ENUM);
    /* an incomplete texture: no sampling, the program without the stage */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    draw_point();
    CHECK(gl_scr.fp->info.ninput >= 2);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    draw_point();
    CHECK(C->unit_on[0] == 0 && gl_scr.fp->info.ninput == 1);
    teardown();

    /* GL_OPT_CLAMP_SPEC: GL_CLAMP to the letter (CLAMP_OGL), GL_REPEAT unchanged */
    fake_init(&F);
    F.os.options = GL_OPT_CLAMP_SPEC;
    {
        struct gl_drawable_desc dd;
        dd.width = dd.height = 16;
        dd.color = GL_DRV_COLOR_BGRA8;
        dd.depth_bits = 24;
        dd.stencil_bits = 8;
        dd.samples = 0;
        CHECK(gl_drv_open(&F.os) == 0 && (C = gl_drv_context_create()) != NULL && (D = gl_drv_drawable_create(&dd)) != NULL);
        CHECK(gl_drv_make_current(C, D) == 0);
    }
    G(Enable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 4);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_LUMINANCE, 4, 4, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, px);
    fake_log_reset(&F);
    draw_point();
    tsc = fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) >> 12;
    tic = fake_nth(&F, S3, NV50_3D_BIND_TIC(2), 0) >> 9;
    CHECK(((tsc_words(tsc)[0] >> NV_TSC_0_ADDRESS_U__SHIFT) & 7) == G3D_WRAP_CLAMP_GL);
    CHECK(((tsc_words(tsc)[0] >> NV_TSC_0_ADDRESS_V__SHIFT) & 7) == G3D_WRAP_REPEAT);
    CHECK(tic_words(tic)[0] == gl_tex_fmt(GL_TH_L8)->tic0);
    teardown();
}

/* ------------------------------------------------------------ GL 1.4's texture state */

static u32 tsc_bound(void);
static u32 tsc_wrap(u32 tsc, u32 shift);

/* the LOD bias field of TSC entry i (13 bits at bit 12 of word 1, two's
 * complement in 1/256) */
static s32 tsc_bias_of(u32 i)
{
    u32 f = (tsc_words(i)[1] >> 12) & 0x1fffu;
    return f & 0x1000u ? (s32)f - 0x2000 : (s32)f;
}

/* GL 1.4 (docs/history/plans/gl14-plan.md WP2): GL_MIRRORED_REPEAT (3.8.7)
 * refused while neither its rows nor 1.4 are in force, then the TSC's
 * MIRROR on s and t, on a 1D texture's s (t at the edge), on a 3D
 * texture's r, and a cube map's faces at the edge; the object's
 * GL_TEXTURE_LOD_BIAS (3.8.8) refused below version 14, at 14 kept as
 * given, answered, and summed with the unit's into the TSC entry's field,
 * the sum clamped to GL_MAX_TEXTURE_LOD_BIAS (15) */
static void tex14(void)
{
    static u8 px[4 * 4 * 4 * 4];
    gl_pfn_ActiveTextureARB active = (gl_pfn_ActiveTextureARB)gl_ext_table[GL_X_ActiveTextureARB];
    GLfloat f = -1.0f;
    GLint iv = -1;
    u32 tsc, i;
    setup_opts = 0;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(BindTexture)(GL_TEXTURE_2D, 5);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
    if (!gl_has_mirror()) CHECK(err() == GL_INVALID_ENUM && C->bound[0]->wrap_s == GL_REPEAT);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 1.0f);
    if (!gl_caps_core(14)) CHECK(err() == GL_INVALID_ENUM && C->bound[0]->lod_bias == 0.0f);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, &f);
    if (!gl_caps_core(14)) CHECK(err() == GL_INVALID_ENUM && f == -1.0f);
    teardown();
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK(gl_has_mirror() && err() == GL_NO_ERROR);
    /* 2D: s, t, both */
    G(Enable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 5);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
    fake_log_reset(&F);
    draw_point();
    tsc = tsc_bound();
    CHECK(err() == GL_NO_ERROR && C->bound[0]->wrap_s == GL_MIRRORED_REPEAT &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_MIRROR &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_V__SHIFT) == G3D_WRAP_REPEAT);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLfloat)GL_MIRRORED_REPEAT);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &iv);
    fake_log_reset(&F);
    draw_point();
    tsc = tsc_bound();
    CHECK(err() == GL_NO_ERROR && iv == GL_MIRRORED_REPEAT && tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_MIRROR &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_V__SHIFT) == G3D_WRAP_MIRROR);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    fake_log_reset(&F);
    draw_point();
    tsc = tsc_bound();
    CHECK(tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_EDGE &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_V__SHIFT) == G3D_WRAP_MIRROR);
    /* not a filter; the next enum no wrap */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_MIRRORED_REPEAT); CHECK(err() == GL_INVALID_ENUM);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT + 1); CHECK(err() == GL_INVALID_ENUM);
    CHECK(C->bound[0]->wrap_s == GL_CLAMP_TO_EDGE);
    G(Disable)(GL_TEXTURE_2D);
    /* 1D: s mirrored, its one row at the edge whatever t says */
    G(Enable)(GL_TEXTURE_1D);
    G(BindTexture)(GL_TEXTURE_1D, 6);
    G(TexParameteri)(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_1D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
    G(TexParameteri)(GL_TEXTURE_1D, GL_TEXTURE_WRAP_T, GL_MIRRORED_REPEAT);
    G(TexImage1D)(GL_TEXTURE_1D, 0, GL_RGBA, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    fake_log_reset(&F);
    draw_point();
    tsc = tsc_bound();
    CHECK(err() == GL_NO_ERROR && tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_MIRROR &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_V__SHIFT) == G3D_WRAP_EDGE);
    G(Disable)(GL_TEXTURE_1D);
    /* 3D: r mirrored */
    if (gl_has_tex3d()) {
        gl_pfn_TexImage3D ti3 = (gl_pfn_TexImage3D)gl_ext_table[GL_X_TexImage3D];
        G(Enable)(GL_TEXTURE_3D);
        G(BindTexture)(GL_TEXTURE_3D, 7);
        G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_MIRRORED_REPEAT);
        ti3(GL_TEXTURE_3D, 0, GL_RGBA, 4, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        fake_log_reset(&F);
        draw_point();
        tsc = tsc_bound();
        CHECK(err() == GL_NO_ERROR && C->bound_3d[0]->wrap_r == GL_MIRRORED_REPEAT &&
              tsc_wrap(tsc, NV_TSC_0_ADDRESS_P__SHIFT) == G3D_WRAP_MIRROR &&
              tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_REPEAT);
        G(Disable)(GL_TEXTURE_3D);
    }
    /* a cube map: taken and answered on s, t and r; the faces at the edge
     * (the face's s and t stay in [0, 1], where mirroring is the edge) */
    G(Enable)(GL_TEXTURE_CUBE_MAP);
    G(BindTexture)(GL_TEXTURE_CUBE_MAP, 8);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_MIRRORED_REPEAT);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_MIRRORED_REPEAT);
    for (i = 0; i < 6; i++)
        G(TexImage2D)(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    fake_log_reset(&F);
    draw_point();
    tsc = tsc_bound();
    CHECK(err() == GL_NO_ERROR && C->bound_cube[0]->wrap_s == GL_MIRRORED_REPEAT &&
          C->bound_cube[0]->wrap_r == GL_MIRRORED_REPEAT && tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_EDGE &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_V__SHIFT) == G3D_WRAP_EDGE &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_P__SHIFT) == G3D_WRAP_EDGE);
    G(Disable)(GL_TEXTURE_CUBE_MAP);
    /* the object's LOD bias, version 14 only (no row has it) */
    G(Enable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 5);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 2.5f);
    if (!gl_caps_core(14)) {
        CHECK(err() == GL_INVALID_ENUM && C->bound[0]->lod_bias == 0.0f);
        printf("test_gl_tex: GL_TEXTURE_LOD_BIAS of an object refused (version 14 not built)\n");
    } else {
        /* sums of the object's and the unit's: in range, clamped at +-15
         * (GL_MAX_TEXTURE_LOD_BIAS) whatever each is, not a number none */
        static const struct { GLfloat obj, unit; s32 field; } v[9] = {
            { 2.5f, 0.0f, 640 }, { 2.5f, -1.0f, 384 }, { -0.25f, 0.5f, 64 }, { 10.0f, 10.0f, 3840 },
            { -10.0f, -7.0f, -3840 }, { 100.0f, -90.0f, 2560 }, { -3.0f, 20.0f, 3840 }, { 1e30f, -1e30f, 0 },
            { 0.0f, 0.0f, 0 } };
        CHECK(err() == GL_NO_ERROR && C->bound[0]->lod_bias == 2.5f);
        G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, &f);
        G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, &iv);
        CHECK(err() == GL_NO_ERROR && f == 2.5f && iv == 3);
        for (i = 0; i < 9; i++) {
            G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, v[i].obj);
            G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, v[i].unit);
            G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, &f);
            fake_log_reset(&F);
            draw_point();
            tsc = C->bound[0]->tsc;             /* bound again only where it changed */
            CHECKF(err() == GL_NO_ERROR && f == v[i].obj && tsc_bias_of(tsc) == v[i].field,
                   "object %g unit %g: kept %g, TSC field %d, want %d", v[i].obj, v[i].unit, f, tsc_bias_of(tsc),
                   v[i].field);
        }
        /* the integer forms */
        iv = -2;
        G(TexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, &iv);
        CHECK(C->bound[0]->lod_bias == -2.0f);
        G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 3);
        G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, &iv);
        CHECK(err() == GL_NO_ERROR && iv == 3 && C->bound[0]->lod_bias == 3.0f);
        /* the same texture on both units, each with its own bias: two entries */
        G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 1.0f);
        G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 0.5f);
        active(GL_TEXTURE1_ARB);
        G(Enable)(GL_TEXTURE_2D);
        G(BindTexture)(GL_TEXTURE_2D, 5);
        G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, -3.0f);
        fake_log_reset(&F);
        draw_point();
        CHECKF(fake_count(&F, S3, NV50_3D_BIND_TSC(2)) == 2 &&
               tsc_bias_of(fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) >> 12) == 384 &&
               tsc_bias_of(fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 1) >> 12) == -512 &&
               ((fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 1) >> 4) & 0xf) == 1,
               "two units, one texture: %u bindings", fake_count(&F, S3, NV50_3D_BIND_TSC(2)));
        G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 0.0f);
        G(Disable)(GL_TEXTURE_2D);
        active(GL_TEXTURE0_ARB);
        G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 0.0f);
        /* a change of the object's bias alone makes the entry again; the same value nothing */
        fake_log_reset(&F);
        draw_point();
        G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 1.0f);
        fake_log_reset(&F);
        draw_point();
        CHECK(fake_count(&F, S3, NV50_3D_BIND_TSC(2)) == 0);
        G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, -1.0f);
        fake_log_reset(&F);
        draw_point();
        CHECK(fake_count(&F, S3, NV50_3D_BIND_TSC(2)) == 1 && tsc_bias_of(tsc_bound()) == -256);
        G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 0.0f);
        /* not a name of GL_TEXTURE_ENV */
        G(TexEnvf)(GL_TEXTURE_ENV, GL_TEXTURE_LOD_BIAS, 1.0f); CHECK(err() == GL_INVALID_ENUM);
        CHECK(err() == GL_NO_ERROR);
    }
    G(Disable)(GL_TEXTURE_2D);
    CHECK(err() == GL_NO_ERROR);
    teardown();
    setup_opts = 0;
}

/* ------------------------------------------------------------ GL_CLAMP_TO_BORDER */

static u32 tsc_bound(void)
{
    return fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) >> 12;
}

static u32 tsc_wrap(u32 tsc, u32 shift)
{
    return (tsc_words(tsc)[0] >> shift) & 7;
}

/* do the TSC entry's words 4-7 hold b */
static int tsc_border(u32 tsc, const float *b)
{
    u32 k;
    for (k = 0; k < 4; k++)
        if (tsc_words(tsc)[4 + k] != gl_fui(b[k])) return 0;
    return 1;
}

static void border_clamp(void)
{
    /* the border colour (0.25, 0.5, 0.75, 0.375) as each storage is to
     * sample it: table 3.15's components of the base format, made into
     * table 3.21's source colour (the TIC's swizzle does not reach the
     * TSC's colour: docs/hw/3d.md) */
    static const struct { GLint internal; u32 th; float b[4]; } f[10] = {
        { GL_ALPHA, GL_TH_A8, { 0.0f, 0.0f, 0.0f, 0.375f } },
        { GL_LUMINANCE, GL_TH_L8, { 0.25f, 0.25f, 0.25f, 1.0f } },
        { GL_LUMINANCE_ALPHA, GL_TH_LA8, { 0.25f, 0.25f, 0.25f, 0.375f } },
        { GL_INTENSITY, GL_TH_I8, { 0.25f, 0.25f, 0.25f, 0.25f } },
        { GL_RGB, GL_TH_RGBX8, { 0.25f, 0.5f, 0.75f, 1.0f } },
        { GL_RGBA, GL_TH_RGBA8, { 0.25f, 0.5f, 0.75f, 0.375f } },
        /* S3TC's storages (texcomp.c, its rows pending: GL_OPT_EXT_TEST), defined without an image */
        { GL_COMPRESSED_RGB_S3TC_DXT1_EXT, GL_TH_DXT1_RGB, { 0.25f, 0.5f, 0.75f, 1.0f } },
        { GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, GL_TH_DXT1, { 0.25f, 0.5f, 0.75f, 0.375f } },
        { GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, GL_TH_DXT3, { 0.25f, 0.5f, 0.75f, 0.375f } },
        { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_TH_DXT5, { 0.25f, 0.5f, 0.75f, 0.375f } } };
    static const GLfloat bc[4] = { 0.25f, 0.5f, 0.75f, 0.375f };
    static u8 px[8 * 8 * 8 * 4];
    u32 i, tsc, before;
    /* refused while neither GL 1.3 nor the row is in force (rule 1: no GL_OPT_EXT_TEST) */
    setup_opts = 0;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(BindTexture)(GL_TEXTURE_2D, 5);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    if (!gl_has_border_clamp()) CHECK(err() == GL_INVALID_ENUM && C->bound[0]->wrap_s == GL_REPEAT);
    teardown();
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK(gl_has_border_clamp());
    G(Enable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 5);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLfloat)GL_CLAMP_TO_BORDER);
    G(TexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, bc);
    CHECK(err() == GL_NO_ERROR && C->bound[0]->wrap_s == GL_CLAMP_TO_BORDER && C->bound[0]->wrap_t == GL_CLAMP_TO_BORDER);
    {
        GLint v = 0;
        G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &v);
        CHECK(v == GL_CLAMP_TO_BORDER);
    }
    /* each storage: BORDER on s and t, its colour; the same texture name
     * re-specified in each format in turn (a format of the same texel
     * size keeps the chain and changes the storage: a new entry still) */
    for (i = 0; i < 10; i++) {
        G(TexImage2D)(GL_TEXTURE_2D, 0, f[i].internal, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, i < 6 ? px : NULL);
        fake_log_reset(&F);
        draw_point();
        tsc = tsc_bound();
        CHECKF(C->bound[0]->chain_hw == f[i].th && tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_BORDER &&
               tsc_wrap(tsc, NV_TSC_0_ADDRESS_V__SHIFT) == G3D_WRAP_BORDER && tsc_border(tsc, f[i].b),
               "storage %u: TSC %u wraps %u %u border %08x %08x %08x %08x", f[i].th, tsc,
               tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT), tsc_wrap(tsc, NV_TSC_0_ADDRESS_V__SHIFT), tsc_words(tsc)[4],
               tsc_words(tsc)[5], tsc_words(tsc)[6], tsc_words(tsc)[7]);
    }
    /* L8 after I8 after A8: one byte each, the chain kept, the storage's entry */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_ALPHA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    draw_point();
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_LUMINANCE, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    fake_log_reset(&F);
    draw_point();
    CHECK(tsc_border(tsc_bound(), f[1].b));
    /* GL_REPEAT on t again: the entry's t, the colour kept */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    fake_log_reset(&F);
    draw_point();
    tsc = tsc_bound();
    CHECK(tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_BORDER &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_V__SHIFT) == G3D_WRAP_REPEAT && tsc_border(tsc, f[1].b));
    G(Disable)(GL_TEXTURE_2D);
    /* 1D: s to the border, its one row clamped to the edge */
    G(Enable)(GL_TEXTURE_1D);
    G(BindTexture)(GL_TEXTURE_1D, 6);
    G(TexParameteri)(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_1D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    G(TexParameteri)(GL_TEXTURE_1D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    G(TexParameterfv)(GL_TEXTURE_1D, GL_TEXTURE_BORDER_COLOR, bc);
    G(TexImage1D)(GL_TEXTURE_1D, 0, GL_LUMINANCE_ALPHA, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    fake_log_reset(&F);
    draw_point();
    tsc = tsc_bound();
    CHECK(err() == GL_NO_ERROR && tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_BORDER &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_V__SHIFT) == G3D_WRAP_EDGE && tsc_border(tsc, f[2].b));
    G(Disable)(GL_TEXTURE_1D);
    /* 3D (GL 1.2's target): r to the border */
    if (gl_has_tex3d()) {
        gl_pfn_TexImage3D ti3 = (gl_pfn_TexImage3D)gl_ext_table[GL_X_TexImage3D];
        G(Enable)(GL_TEXTURE_3D);
        G(BindTexture)(GL_TEXTURE_3D, 7);
        G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_BORDER);
        G(TexParameterfv)(GL_TEXTURE_3D, GL_TEXTURE_BORDER_COLOR, bc);
        ti3(GL_TEXTURE_3D, 0, GL_INTENSITY, 4, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        fake_log_reset(&F);
        draw_point();
        tsc = tsc_bound();
        CHECK(err() == GL_NO_ERROR && C->bound_3d[0]->wrap_r == GL_CLAMP_TO_BORDER &&
              tsc_wrap(tsc, NV_TSC_0_ADDRESS_P__SHIFT) == G3D_WRAP_BORDER &&
              tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_REPEAT && tsc_border(tsc, f[3].b));
        G(Disable)(GL_TEXTURE_3D);
    }
    /* a cube map: taken and answered on s, t and r; the sampler takes the
     * border on s and t (each face's edges, tex13/border-cube), r at the
     * edge; GL_REPEAT and GL_CLAMP to the edge as before */
    G(Enable)(GL_TEXTURE_CUBE_MAP);
    G(BindTexture)(GL_TEXTURE_CUBE_MAP, 8);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_BORDER);
    G(TexParameterfv)(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_BORDER_COLOR, bc);
    for (i = 0; i < 6; i++)
        G(TexImage2D)(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    fake_log_reset(&F);
    draw_point();
    tsc = tsc_bound();
    CHECK(err() == GL_NO_ERROR && C->bound_cube[0]->wrap_r == GL_CLAMP_TO_BORDER &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_BORDER &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_V__SHIFT) == G3D_WRAP_BORDER &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_P__SHIFT) == G3D_WRAP_EDGE && tsc_border(tsc, bc));
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_REPEAT);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP);
    fake_log_reset(&F);
    draw_point();
    tsc = tsc_bound();
    CHECK(err() == GL_NO_ERROR && tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_EDGE &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_V__SHIFT) == G3D_WRAP_EDGE &&
          tsc_wrap(tsc, NV_TSC_0_ADDRESS_P__SHIFT) == G3D_WRAP_EDGE);
    G(Disable)(GL_TEXTURE_CUBE_MAP);
    /* a parameter that changes nothing the entry holds makes no entry */
    G(Enable)(GL_TEXTURE_2D);
    fake_log_reset(&F);
    draw_point();
    before = gl_scr.ntsc;
    G(TexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, bc);
    draw_point();
    CHECK(gl_scr.ntsc == before);
    G(Disable)(GL_TEXTURE_2D);
    teardown();
    /* GL_OPT_CLAMP_SPEC: GL_CLAMP's border colour by the storage too */
    setup_opts = GL_OPT_CLAMP_SPEC;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(Enable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 5);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    G(TexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, bc);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_ALPHA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    fake_log_reset(&F);
    draw_point();
    tsc = tsc_bound();
    CHECK(tsc_wrap(tsc, NV_TSC_0_ADDRESS_U__SHIFT) == G3D_WRAP_CLAMP_GL && tsc_border(tsc, f[0].b));
    teardown();
    setup_opts = 0;
}

/* the TIC cache going round, buffers freed after their fence */
static void caches(void)
{
    static u8 px[4 * 4 * 4];
    u32 i, live0, first_tic = ~0u, bad = 0;
    GLuint name;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    live0 = fake_live_bos();
    G(Enable)(GL_TEXTURE_2D);
    for (i = 0; i < GL_TIC_N + 300; i++) {
        name = 100 + i;
        G(BindTexture)(GL_TEXTURE_2D, name);
        G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        px[0] = (u8)i;
        G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        draw_point();
        if (i == 0) first_tic = (u32)C->bound[0]->tic;
        if (C->bound[0]->tic < 0 || gl_scr.tic[C->bound[0]->tic].obj != C->bound[0] ||
            tic_words((u32)C->bound[0]->tic)[1] != (u32)C->bound[0]->bo.gpu)
            bad++;
        if (i % 100 == 99) G(Flush)();
    }
    CHECK(bad == 0);
    CHECK(fake_live_bos() == live0 + GL_TIC_N + 300);
    /* the first texture lost its entry to the hand going round: it gets one again */
    G(BindTexture)(GL_TEXTURE_2D, 100);
    CHECK(C->bound[0]->tic < 0);
    draw_point();
    CHECK(C->bound[0]->tic >= 0 && tic_words((u32)C->bound[0]->tic)[1] == (u32)C->bound[0]->bo.gpu);
    (void)first_tic;
    /* deleted textures go at once when no batch not yet kicked used them,
     * else at the next kick (the fake's fences pass at once) */
    G(Begin)(GL_POINTS);
    G(Vertex2f)(0.0f, 0.0f);
    G(End)();
    for (i = 0; i < GL_TIC_N + 300; i++) {
        name = 100 + i;
        G(DeleteTextures)(1, &name);
    }
    CHECK(err() == GL_NO_ERROR && fake_live_bos() == live0 + 1 && gl_scr.ndfree == 1);
    G(Flush)();
    CHECK(fake_live_bos() == live0 && gl_scr.ndfree == 0);
    /* a context going frees its default texture's chain */
    G(BindTexture)(GL_TEXTURE_2D, 0);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CHECK(fake_live_bos() == live0 + 1);
    teardown();
}

/* ------------------------------------------------------------ sharing */

static void sharing(void)
{
    struct gl_context *b, *x;
    static u8 px[4 * 4 * 4];
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK((b = gl_drv_context_create()) != NULL && (x = gl_drv_context_create()) != NULL);
    G(BindTexture)(GL_TEXTURE_2D, 7);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGB, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CHECK(gl_drv_share(C, b) == 0);      /* b had nothing: it takes C's names */
    CHECK(gl_drv_make_current(b, D) == 0);
    CHECK(G(IsTexture)(7) == GL_TRUE);
    G(BindTexture)(GL_TEXTURE_2D, 7);
    CHECK(C->bound[0] == b->bound[0] && b->bound[0]->img[0].w == 4);
    G(BindTexture)(GL_TEXTURE_2D, 8);
    G(BindTexture)(GL_TEXTURE_2D, 0);    /* the default texture is each context's */
    CHECK(b->bound[0] != C->def && b->bound[0] == b->def);
    /* x has a texture of its own: refused */
    CHECK(gl_drv_make_current(x, D) == 0);
    G(BindTexture)(GL_TEXTURE_2D, 3);
    CHECK(gl_drv_share(C, x) != 0 && strstr(F.last_line, "refused"));
    CHECK(G(IsTexture)(8) == GL_FALSE);
    /* a name deleted in one is gone in the other; the binding of the first stays until it binds again */
    CHECK(gl_drv_make_current(b, D) == 0);
    {
        GLuint n = 7;
        G(DeleteTextures)(1, &n);
    }
    CHECK(gl_drv_make_current(C, D) == 0);
    CHECK(G(IsTexture)(7) == GL_FALSE && G(IsTexture)(8) == GL_TRUE && C->bound[0]->name == 7);
    CHECK(gl_drv_share(b, C) == 0);      /* already shared */
    gl_drv_make_current(NULL, NULL);
    gl_drv_context_destroy(b);
    gl_drv_context_destroy(x);
    CHECK(gl_drv_make_current(C, D) == 0);
    CHECK(G(IsTexture)(8) == GL_TRUE);   /* C still holds the namespace */
    CHECK(err() == GL_NO_ERROR);
    teardown();
}

/* ------------------------------------------------------------ S3TC chains */

/* the S3TC storages' 2D and cube chains (docs/history/plans/s3tc-plan.md WP2): each
 * block of each level where the fake's formula puts it (fake_surf_off with
 * a block for a texel) is where g3d_tex.c's does, the level of 1 or 2
 * texels one block; the face stride a whole chain aligned to level 0's
 * tile; over every power-of-two size to 4096 a side */
static void chains_dxt(void)
{
    static const u32 tf[4] = { G3D_TF_DXT1_RGB, G3D_TF_DXT1, G3D_TF_DXT3, G3D_TF_DXT5 };
    u32 k, a, b, l, x, y, blocks = 0, chains = 0, bad = 0;
    for (k = 0; k < 4; k++) {
        const struct g3d_tex_fmt *f = &g3d_tex_fmts[tf[k]];
        CHECK(f->bw == 4 && f->bpb == (k < 2 ? 8u : 16u) && f->copy == NV_G80_SURFACE_FORMAT_BGRA8_UNORM && f->cpb == 4);
        for (a = 0; a <= 12; a++)
            for (b = 0; b <= 12; b++) {
                u32 w = 1u << a, h = 1u << b, n = g3d_tex_levels(w, h), off = 0, stride;
                struct g3d_tex_level l0;
                if (w * h > (1u << 20) && !(a == 12 && b == 12)) continue;
                chains++;
                for (l = 0; l < n; l++) {
                    struct g3d_tex_level lv;
                    u32 lw = w >> l ? w >> l : 1, lh = h >> l ? h >> l : 1;
                    if (g3d_tex_level(f, w, h, l, &lv) != off) bad++;
                    if (lv.bx != (lw + 3) / 4 || lv.by != (lh + 3) / 4 || lv.pitch != ((lv.bx * f->bpb + 63u) & ~63u)) bad++;
                    for (y = 0; y < lv.by; y += lv.by > 64 ? 61 : 1)
                        for (x = 0; x < lv.bx; x += lv.bx > 64 ? 59 : 1) {
                            if (fake_surf_off(lv.pitch, f->bpb, lv.tile_mode, x, y) != g3d_tex_block_off(&lv, f->bpb, x, y, 0))
                                bad++;
                            blocks++;
                        }
                    off += lv.pitch * lv.rows;
                }
                g3d_tex_level(f, w, h, 0, &l0);
                stride = g3d_tex_face_stride(f, w, h, n);
                if (stride < off || stride % (256u << (l0.tile_mode >> 4)) || stride - off >= (256u << (l0.tile_mode >> 4)))
                    bad++;
            }
    }
    CHECKF(!bad, "%u differences", bad);
    printf("  S3TC chains: the fake's layout and g3d_tex.c's agree on %u blocks of %u chains\n", blocks, chains);
}

/* ------------------------------------------------------------ 3D chains */

static u32 tx3(u32 l, u32 x, u32 y, u32 z) { return (l + 1) * 0x01000193u ^ (x + 1) * 0x9e3779b1u ^ (y + 1) * 0x85ebca6bu ^ (z + 1) * 0xc2b2ae35u; }

static void layout3d_fake(const struct g3d_tex_fmt *f, u32 w, u32 h, u32 d, u32 *texels)
{
    u32 n = g3d_tex_levels3d(w, h, d), l, x, y, z, bad = 0;
    for (l = 0; l < n; l++) {
        struct g3d_tex_level lv;
        g3d_tex_level3d(f, w, h, d, l, &lv);
        for (z = 0; z < lv.depth; z++)
            for (y = 0; y < lv.by; y++)
                for (x = 0; x < lv.bx; x++) {
                    if (fake_surf_off3d(lv.pitch, f->bpb, lv.tile_mode, lv.by, x, y, z) != g3d_tex_block_off(&lv, f->bpb, x, y, z))
                        bad++;
                    (*texels)++;
                }
        /* a level of one slice is laid out as a 2D level of its tile mode */
        if (lv.depth == 1)
            for (y = 0; y < lv.by; y++)
                for (x = 0; x < lv.bx; x++)
                    if (fake_surf_off3d(lv.pitch, f->bpb, lv.tile_mode, lv.by, x, y, 0) !=
                        fake_surf_off(lv.pitch, f->bpb, lv.tile_mode, x, y)) bad++;
    }
    CHECKF(!bad, "%ux%ux%u, %u bytes a texel: %u texels where the fake and g3d_tex.c differ", w, h, d, f->bpb, bad);
}

static void chains3d(void)
{
    static const struct g3d_tex_fmt one = { 0, 1, 1, NV_G80_SURFACE_FORMAT_R8_UNORM, 1 };
    static const u32 corner[] = { 1, 3, 128, 512 };
    static const u32 dims[][3] = { { 4, 4, 4 }, { 16, 8, 3 }, { 8, 8, 64 }, { 64, 4, 32 }, { 33, 17, 9 }, { 32, 16, 1 },
                                   { 64, 64, 64 }, { 1, 1, 1 }, { 2, 1, 1 }, { 1, 1, 8 } };
    const struct g3d_tex_fmt *fm[3];
    u32 k, w, h, d, texels = 0, cases = 0, i;
    fm[0] = &one;
    fm[1] = &g3d_tex_fmts[G3D_TF_B5G6R5];
    fm[2] = &g3d_tex_fmts[G3D_TF_RGBA8];
    for (k = 0; k < 3; k++) {
        for (w = 1; w <= 64; w++)
            for (h = 1; h <= 64; h++)
                for (d = 1; d <= 64; d++)
                    if ((w * 5 + h * 3 + d + k) % 251 == 0 || (w == h && h == d)) {
                        layout3d_fake(fm[k], w, h, d, &texels);
                        cases++;
                    }
        for (w = 0; w < 4; w++)
            for (h = 0; h < 4; h++)
                for (d = 0; d < 4; d++)
                    if ((u64)corner[w] * corner[h] * corner[d] <= (1u << 18)) {
                        layout3d_fake(fm[k], corner[w], corner[h], corner[d], &texels);
                        cases++;
                    }
    }
    printf("  3D chains: the fake's layout and g3d_tex.c's agree on %u texels of %u chains\n", texels, cases);

    /* the sequences the card passed, over the fake: every slice of every
     * level in through the 2D engine (the slice by DST_LAYER for even
     * slices, by its offset for odd ones) or M2MF, a box at odd offsets
     * over it, each slice out again by the 2D engine (offset) and M2MF */
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    for (i = 0; i < sizeof dims / sizeof dims[0]; i++)
        for (k = 0; k < 6; k++) {
            const struct g3d_tex_fmt *f = fm[k % 3];
            int m2mf = k >= 3;
            struct pb *p = gl_scr.pb;
            struct gl_bo tex, lin;
            u32 n, l, x, y, z, bad = 0, size, pass, bb = F.bad_blits;
            w = dims[i][0]; h = dims[i][1]; d = dims[i][2];
            n = g3d_tex_levels3d(w, h, d);
            size = g3d_tex_size3d(f, w, h, d, n);
            memset(&tex, 0, sizeof tex);
            memset(&lin, 0, sizeof lin);
            CHECK(!F.os.bo_alloc(F.os.ctx, size, G3D_TEX_KIND, GL_BO_CPU, &tex) &&
                  !F.os.bo_alloc(F.os.ctx, 2 * 64 * 4 * 64, 0, GL_BO_CPU, &lin));
            if (!tex.cpu || !lin.cpu) continue;
            memset(tex.cpu, 0xa5, size);
            for (pass = 0; pass < 2; pass++)
                for (l = 0; l < n; l++) {
                    struct g3d_tex_level lv;
                    u32 x0, y0, z0, bw, bh, bd, spitch;
                    g3d_tex_level3d(f, w, h, d, l, &lv);
                    x0 = pass ? lv.bx / 3 : 0; y0 = pass ? lv.by / 3 : 0; z0 = pass ? lv.depth / 3 : 0;
                    bw = pass ? (lv.bx + 1) / 2 : lv.bx; bh = pass ? (lv.by + 1) / 2 : lv.by;
                    bd = pass ? (lv.depth + 1) / 2 : lv.depth;
                    spitch = (bw * f->bpb + 63u) & ~63u;
                    for (z = z0; z < z0 + bd; z++) {
                        for (y = 0; y < bh; y++)
                            for (x = 0; x < bw; x++) {
                                u32 v = tx3(l + pass * 16, x0 + x, y0 + y, z);
                                memcpy((u8 *)lin.cpu + y * spitch + x * f->bpb, &v, f->bpb);
                            }
                        pb_space(p, 64);
                        if (m2mf) {
                            pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, 6);
                            pb_push(p, 0);
                            pb_push(p, lv.tile_mode);
                            pb_push(p, lv.bx * f->bpb);
                            pb_push(p, lv.by);
                            pb_push(p, lv.depth);
                            pb_push(p, z);
                            pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, 1);
                            pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_PITCH_IN, spitch);
                            pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
                            pb_push(p, (u32)(lin.gpu >> 32));
                            pb_push(p, (u32)((tex.gpu + lv.offset) >> 32));
                            pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 2);
                            pb_push(p, (u32)lin.gpu);
                            pb_push(p, (u32)(tex.gpu + lv.offset));
                            pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_OUT, y0 << 16 | x0 * f->bpb);
                            pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, 4);
                            pb_push(p, bw * f->bpb);
                            pb_push(p, bh);
                            pb_push(p, (1u << 8) | 1u);
                            pb_push(p, 0);
                        } else {
                            if (z & 1) pb_nv50_2d_surface_tiled3d(p, 0, tex.gpu + lv.offset + g3d_tex_zslice(&lv, z), lv.tile_mode,
                                                                  lv.depth, 0, lv.bx, lv.by, f->copy);
                            else pb_nv50_2d_surface_tiled3d(p, 0, tex.gpu + lv.offset, lv.tile_mode, lv.depth, z, lv.bx, lv.by, f->copy);
                            pb_nv50_2d_surface(p, 1, lin.gpu, spitch, bw, bh, f->copy);
                            pb_nv50_2d_blit(p, x0, y0, bw, bh, 0, 0);
                        }
                        gl_idle();
                    }
                }
            /* the buffer: each texel where g3d_tex.c puts it, the background elsewhere */
            {
                u8 *want = (u8 *)malloc(size);
                memset(want, 0xa5, size);
                for (l = 0; l < n; l++) {
                    struct g3d_tex_level lv;
                    g3d_tex_level3d(f, w, h, d, l, &lv);
                    for (z = 0; z < lv.depth; z++)
                        for (y = 0; y < lv.by; y++)
                            for (x = 0; x < lv.bx; x++) {
                                int in = x >= lv.bx / 3 && x < lv.bx / 3 + (lv.bx + 1) / 2 && y >= lv.by / 3 &&
                                         y < lv.by / 3 + (lv.by + 1) / 2 && z >= lv.depth / 3 && z < lv.depth / 3 + (lv.depth + 1) / 2;
                                u32 v = tx3(l + (in ? 16 : 0), x, y, z);
                                memcpy(want + lv.offset + g3d_tex_block_off(&lv, f->bpb, x, y, z), &v, f->bpb);
                            }
                }
                CHECKF(!memcmp(want, tex.cpu, size), "%ux%ux%u %u bytes a texel, %s: the buffer after the uploads", w, h, d, f->bpb,
                       m2mf ? "M2MF" : "the 2D engine");
                /* out again */
                for (l = 0; l < n; l++) {
                    struct g3d_tex_level lv;
                    u32 spitch;
                    g3d_tex_level3d(f, w, h, d, l, &lv);
                    spitch = (lv.bx * f->bpb + 63u) & ~63u;
                    for (z = 0; z < lv.depth; z++) {
                        memset(lin.cpu, 0, spitch * lv.by);
                        pb_space(p, 64);
                        if (m2mf) {
                            pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_IN, 6);
                            pb_push(p, 0);
                            pb_push(p, lv.tile_mode);
                            pb_push(p, lv.bx * f->bpb);
                            pb_push(p, lv.by);
                            pb_push(p, lv.depth);
                            pb_push(p, z);
                            pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_LAYOUT_OUT, 1);
                            pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_PITCH_OUT, spitch);
                            pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN_HIGH, 2);
                            pb_push(p, (u32)((tex.gpu + lv.offset) >> 32));
                            pb_push(p, (u32)(lin.gpu >> 32));
                            pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_OFFSET_IN, 2);
                            pb_push(p, (u32)(tex.gpu + lv.offset));
                            pb_push(p, (u32)lin.gpu);
                            pb_method1(p, NV50_SUBCH_M2MF, NV50_M2MF_BLOCKLINEAR_POSITION_IN, 0);
                            pb_begin(p, NV50_SUBCH_M2MF, NV50_M2MF_LINE_LENGTH_IN, 4);
                            pb_push(p, lv.bx * f->bpb);
                            pb_push(p, lv.by);
                            pb_push(p, (1u << 8) | 1u);
                            pb_push(p, 0);
                        } else {
                            pb_nv50_2d_surface(p, 0, lin.gpu, spitch, lv.bx, lv.by, f->copy);
                            pb_nv50_2d_surface_tiled3d(p, 1, tex.gpu + lv.offset + g3d_tex_zslice(&lv, z), lv.tile_mode, lv.depth, 0,
                                                       lv.bx, lv.by, f->copy);
                            pb_nv50_2d_blit(p, 0, 0, lv.bx, lv.by, 0, 0);
                        }
                        gl_idle();
                        for (y = 0; y < lv.by; y++)
                            for (x = 0; x < lv.bx; x++)
                                if (memcmp((u8 *)lin.cpu + y * spitch + x * f->bpb,
                                           want + lv.offset + g3d_tex_block_off(&lv, f->bpb, x, y, z), f->bpb)) bad++;
                    }
                }
                CHECKF(!bad, "%ux%ux%u %u bytes a texel, %s: %u texels read back wrong", w, h, d, f->bpb,
                       m2mf ? "M2MF" : "the 2D engine", bad);
                free(want);
            }
            CHECKF(F.bad_blits == bb, "%u copies refused", F.bad_blits - bb);
            F.os.bo_free(F.os.ctx, &tex);
            F.os.bo_free(F.os.ctx, &lin);
        }
    /* a source layer other than 0 is what the card refuses (DATA_ERROR): the fake copies nothing */
    {
        const struct g3d_tex_fmt *f = &g3d_tex_fmts[G3D_TF_RGBA8];
        struct pb *p = gl_scr.pb;
        struct g3d_tex_level lv;
        struct gl_bo tex, lin;
        u32 bb = F.bad_blits, done = F.blits;
        memset(&tex, 0, sizeof tex);
        memset(&lin, 0, sizeof lin);
        g3d_tex_level3d(f, 4, 4, 4, 0, &lv);
        CHECK(!F.os.bo_alloc(F.os.ctx, 4096, G3D_TEX_KIND, GL_BO_CPU, &tex) && !F.os.bo_alloc(F.os.ctx, 4096, 0, GL_BO_CPU, &lin));
        pb_space(p, 64);
        pb_nv50_2d_surface(p, 0, lin.gpu, 64, 4, 4, f->copy);
        pb_nv50_2d_surface_tiled3d(p, 1, tex.gpu, lv.tile_mode, lv.depth, 1, lv.bx, lv.by, f->copy);
        pb_nv50_2d_blit(p, 0, 0, 4, 4, 0, 0);
        gl_idle();
        CHECK(F.bad_blits == bb + 1 && F.blits == done);
        /* and a destination layer the level does not have */
        pb_space(p, 64);
        pb_nv50_2d_surface_tiled3d(p, 0, tex.gpu, lv.tile_mode, lv.depth, 4, lv.bx, lv.by, f->copy);
        pb_nv50_2d_surface(p, 1, lin.gpu, 64, 4, 4, f->copy);
        pb_nv50_2d_blit(p, 0, 0, 4, 4, 0, 0);
        gl_idle();
        CHECK(F.bad_blits == bb + 2 && F.blits == done);
        F.os.bo_free(F.os.ctx, &tex);
        F.os.bo_free(F.os.ctx, &lin);
    }
    teardown();
}

int main(void)
{
    names();
    formats();
    unpack_sub();
    completeness();
    environment();
    entries();
    border_clamp();
    tex14();
    caches();
    sharing();
    chains3d();
    chains_dxt();
    return done("test_gl_tex");
}
