/* SPDX-License-Identifier: MIT */
/* test_gl_teximage.c - WP4's texture image commands on the host
 * (docs/history/plans/gl11-plan.md 5): the fake channel carries out the 2D blits
 * (fake.h), so a picture written into the block-linear colour buffer comes
 * through glCopyTex*'s staging copy, the y flip and the conversion into
 * every storage format, and a level through glGetTexImage's copy out and
 * pack; 1D textures, proxies, borders (E4), glGetTexLevelParameter,
 * priorities and residency, the errors GL 1.1 gives. GL 1.2's 3D textures
 * (docs/history/plans/gl13-plan.md WP3): the slices in the fake's 3D layout under
 * the image height and skip images, sub-images, borders (X2), the chain,
 * glGetTexImage, glCopyTexSubImage3D, proxies, the errors of 1.2.1 3.8.1
 * and 3.8.2, the TIC and TSC entries, the program, the enables' order and
 * GL_TEXTURE_BIT. GL 1.3's compressed commands with no format in force,
 * then S3TC's storage and raw path (docs/history/plans/s3tc-plan.md WP2): the
 * blocks in the fake's layout, sub-images, both read-backs, the level
 * parameters, proxies, cube faces, lists, the ARB names, every error.
 * GL 1.4's mipmap generation (docs/history/plans/gl14-plan.md WP6): every storage
 * on the 2D engine's path (the fake's bilinear blit by the card's
 * rounding) and the CPU's (the rounded box mean), each stored level
 * against the model's chain; what triggers it, what does not, the levels
 * defined, the read-backs, 3D, cube faces, S3TC from the client's blocks,
 * the hint. GL 1.4's depth textures (WP7): the client's depths of every
 * type, the transfer and the clamp as the stored floats, the pairing and
 * target errors, proxies, the level parameters, glGetTexImage of depth
 * and its refusals, the copies from the fake's depth buffer on both paths
 * (the 2D engine's RG32_FLOAT into R32_FLOAT, the read-back with a
 * transfer and under forced FSAA's means), no depth buffer, the TIC
 * swizzles of the modes,
 * the TSC's compare and border depth, the program's shadow stage and r,
 * the compare bypassed on a colour texture, mipmaps on both paths, the
 * SGIX names, GL_TEXTURE_BIT. */
#include "gltest.h"
#include "tex_int.h"
#include "dxtref.h"
#include "dxtc.h"
#include "ir/ir.h"

static GLenum err(void)
{
    GLenum e = G(GetError)(), x;
    while ((x = G(GetError)()) != GL_NO_ERROR) (void)x;
    return e;
}

/* window pixel (x, y) of the pattern as RGBA bytes (alpha 255 at 16 bpp) */
static void colour(int x, int y, GLubyte *c, int bpp)
{
    c[0] = (GLubyte)(x * 4 + 3);
    c[1] = (GLubyte)(y * 5 + 1);
    c[2] = (GLubyte)((x * 7 + y * 3) & 255);
    c[3] = (GLubyte)((x * 11 + y * 13) & 255);
    if (bpp == 2) {                     /* what B5G6R5 keeps of it, read back by 4.3.2 */
        int r = c[0] >> 3, g = c[1] >> 2, b = c[2] >> 3;
        c[0] = (GLubyte)((r * 255 * 2 + 31) / 62);
        c[1] = (GLubyte)((g * 255 * 2 + 63) / 126);
        c[2] = (GLubyte)((b * 255 * 2 + 31) / 62);
        c[3] = 255;
    }
}

/* the pattern written straight into the drawable's colour buffer (stored
 * top-down: window row y is drawable row h - 1 - y) */
static void paint(void)
{
    u32 bpp = D->bpp, pitch = (D->d.width * bpp + 63u) & ~63u, x, y;
    u8 *base = (u8 *)fake_cpu(&F, D->color.gpu);
    for (y = 0; y < D->d.height; y++)
        for (x = 0; x < D->d.width; x++) {
            GLubyte c[4];
            u8 *p = base + fake_surf_off(pitch, bpp, 0, x, D->d.height - 1 - y);
            colour((int)x, (int)y, c, 4);
            if (bpp == 4) {
                p[0] = c[2]; p[1] = c[1]; p[2] = c[0]; p[3] = c[3];
            } else {
                u32 v = (u32)(c[0] >> 3) << 11 | (u32)(c[1] >> 2) << 5 | (u32)(c[2] >> 3);
                p[0] = (u8)v;
                p[1] = (u8)(v >> 8);
            }
        }
    D->fresh = 0;                       /* no clear of new buffers over it */
}

/* texel (x, y) of level l of t, as stored */
static const u8 *stored(struct gl_texobj *t, u32 l, u32 x, u32 y)
{
    const struct g3d_tex_fmt *f = gl_tex_fmt(t->img[l].hw);
    struct g3d_tex_level lv;
    u32 off = g3d_tex_level(f, t->w0, t->h0, l, &lv);
    u8 *base = (u8 *)fake_cpu(&F, t->bo.gpu);
    if (!base) return NULL;
    return base + off + fake_surf_off(lv.pitch, f->bpb, lv.tile_mode, x, y);
}

/* the bytes storage th keeps of RGBA c */
static u32 keep(u32 th, const GLubyte *c, u8 *o)
{
    switch (th) {
    case GL_TH_RGBA8: memcpy(o, c, 4); return 4;
    case GL_TH_RGBX8: memcpy(o, c, 3); o[3] = 255; return 4;
    case GL_TH_A8: o[0] = c[3]; return 1;
    case GL_TH_L8: case GL_TH_I8: o[0] = c[0]; return 1;
    default: o[0] = c[0]; o[1] = c[3]; return 2;
    }
}

/* every texel of a w x h level from window (x, y): bad texels */
static int compare_copy(struct gl_texobj *t, u32 l, u32 tx, u32 ty, int x, int y, u32 w, u32 h, int bpp)
{
    u32 i, j, n;
    int bad = 0;
    G(Finish)();                        /* the fake writes the level at the kick */
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            GLubyte c[4];
            u8 k[4];
            const u8 *s = stored(t, l, tx + i, ty + j);
            colour(x + (int)i, y + (int)j, c, bpp);
            n = keep(t->img[l].hw, c, k);
            if (!s || memcmp(s, k, n)) {
                if (!bad && getenv("GL_TEST_ECHO"))
                    fprintf(stderr, "texel %u,%u: %02x %02x %02x %02x want %02x %02x %02x %02x\n", i, j, s[0], s[1],
                            s[2], s[3], k[0], k[1], k[2], k[3]);
                bad++;
            }
        }
    return bad;
}

static void copies(u32 color)
{
    static const GLint internal[6] = { GL_RGBA, GL_RGB8, GL_LUMINANCE, GL_ALPHA8, GL_LUMINANCE_ALPHA, GL_INTENSITY };
    int bpp = color == GL_DRV_COLOR_BGRA8 ? 4 : 2, i, bad;
    struct gl_texobj *t;
    u8 before[4];
    CHECK(setup(64, 48, color, 24, bpp == 4 ? 8 : 0) == 0);
    G(Clear)(GL_COLOR_BUFFER_BIT);      /* the drawable bound, its first clear done (the fake runs it at the kick) */
    G(Finish)();
    paint();
    G(BindTexture)(GL_TEXTURE_2D, 7);
    t = C->bound[0];
    for (i = 0; i < 6; i++) {
        G(CopyTexImage2D)(GL_TEXTURE_2D, 0, (GLenum)internal[i], 5, 3, 16, 8, 0);
        CHECK(err() == GL_NO_ERROR && t->img[0].w == 16 && t->img[0].h == 8 && t->img[0].internal == internal[i]);
        bad = compare_copy(t, 0, 0, 0, 5, 3, 16, 8, bpp);
        CHECKF(bad == 0, "%d bpp, internal 0x%x: %d texels wrong", bpp * 8, internal[i], bad);
    }
    /* level 1, then a sub-rectangle into it */
    G(CopyTexImage2D)(GL_TEXTURE_2D, 1, GL_INTENSITY, 40, 30, 8, 4, 0);
    CHECK(err() == GL_NO_ERROR && compare_copy(t, 1, 0, 0, 40, 30, 8, 4, bpp) == 0);
    G(CopyTexSubImage2D)(GL_TEXTURE_2D, 1, 2, 1, 11, 20, 3, 2);
    CHECK(err() == GL_NO_ERROR && compare_copy(t, 1, 2, 1, 11, 20, 3, 2, bpp) == 0 &&
          compare_copy(t, 1, 0, 0, 40, 30, 2, 1, bpp) == 0);
    /* clipped by the drawable: the texels outside stay as they were */
    G(CopyTexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 16, 16, 0);
    G(Finish)();
    memcpy(before, stored(t, 0, 0, 0), 4);
    G(CopyTexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, -1, 46, 4, 4);   /* window columns -1..2, rows 46..49 */
    CHECK(err() == GL_NO_ERROR && !memcmp(stored(t, 0, 0, 0), before, 4) &&     /* (-1, 46): outside */
          compare_copy(t, 0, 1, 0, 0, 46, 3, 2, bpp) == 0);
    /* errors (3.8.2) */
    G(CopyTexImage2D)(GL_TEXTURE_2D, 0, 3, 0, 0, 4, 4, 0);
    CHECK(err() == GL_INVALID_VALUE);   /* 1, 2, 3, 4 are not accepted */
    G(CopyTexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 3, 4, 0);
    CHECK(err() == GL_INVALID_VALUE);
    G(CopyTexSubImage2D)(GL_TEXTURE_2D, 5, 0, 0, 0, 0, 1, 1);
    CHECK(err() == GL_INVALID_OPERATION);
    G(Begin)(GL_POINTS);
    G(CopyTexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 4, 4, 0);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION);
    /* 1D */
    G(BindTexture)(GL_TEXTURE_1D, 8);
    G(CopyTexImage1D)(GL_TEXTURE_1D, 0, GL_RGB, 9, 17, 32, 0);
    t = C->bound_1d[0];
    CHECK(err() == GL_NO_ERROR && t->img[0].w == 32 && t->img[0].h == 1 && compare_copy(t, 0, 0, 0, 9, 17, 32, 1, bpp) == 0);
    G(CopyTexSubImage1D)(GL_TEXTURE_1D, 0, 30, 60, 2, 4);   /* texels 30..33 of 32: past the end */
    CHECK(err() == GL_INVALID_VALUE);
    G(CopyTexSubImage1D)(GL_TEXTURE_1D, 0, 28, 60, 2, 4);
    CHECK(err() == GL_NO_ERROR && compare_copy(t, 0, 28, 0, 60, 2, 4, 1, bpp) == 0);
    /* with a border (E4): the interior from (x + 1, y + 1) */
    G(BindTexture)(GL_TEXTURE_2D, 9);
    t = C->bound[0];
    G(CopyTexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 20, 10, 10, 6, 1);
    CHECK(err() == GL_NO_ERROR && t->img[0].w == 8 && t->img[0].h == 4 && t->img[0].border == 1 &&
          compare_copy(t, 0, 0, 0, 21, 11, 8, 4, bpp) == 0);
    G(CopyTexSubImage2D)(GL_TEXTURE_2D, 0, -1, -1, 30, 30, 3, 3);   /* the corner on the border dropped */
    CHECK(err() == GL_NO_ERROR && compare_copy(t, 0, 0, 0, 31, 31, 2, 2, bpp) == 0);
    CHECK(F.bad_blits == 0);
    teardown();
}

static void get_image(void)
{
    static u8 img[16 * 8 * 4], out[16 * 8 * 16 + 64];
    int i, bad = 0;
    GLfloat *fl = (GLfloat *)out;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    for (i = 0; i < 16 * 8 * 4; i++) img[i] = (u8)(i * 7 + 3);
    G(BindTexture)(GL_TEXTURE_2D, 3);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 16, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, out);
    CHECK(err() == GL_NO_ERROR && !memcmp(out, img, sizeof img));
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, out);
    for (i = 0; i < 16 * 8 * 4; i++)
        if (fl[i] != img[i] / 255.0f) bad++;
    CHECK(bad == 0);
    /* GL_RGB under alignment 8: rows of 48 bytes; luminance is R (Mesa's 6.1.4) */
    G(PixelStorei)(GL_PACK_ALIGNMENT, 8);
    memset(out, 0xcd, sizeof out);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_RGB, GL_UNSIGNED_BYTE, out);
    CHECK(out[48] == img[64] && out[50] == img[66] && out[47] == img[62]);
    G(PixelStorei)(GL_PACK_ALIGNMENT, 4);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, out);
    CHECK(out[0] == img[0] && out[1] == img[3] && out[2] == img[4]);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_SHORT, out);
    CHECK(((GLushort *)out)[1] == img[1] * 257u);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_RGBA, GL_INT, out);
    {   /* within the pixel core's float precision of ((2^32 - 1) c - 1) / 2 */
        double want = (img[1] / 255.0 * 4294967295.0 - 1) / 2, d = ((GLint *)out)[1] - want;
        CHECK(d > -512.0 && d < 512.0);
    }
    /* an alpha texture: (0, 0, 0, A) */
    G(BindTexture)(GL_TEXTURE_2D, 4);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_ALPHA, 8, 4, 0, GL_ALPHA, GL_UNSIGNED_BYTE, img);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, out);
    CHECK(err() == GL_NO_ERROR && out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == img[0] && out[7] == img[1]);
    /* errors */
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, out);
    CHECK(err() == GL_INVALID_ENUM);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_FLOAT, out);
    /* GL 1.1's error; of a colour level GL_ARB_depth_texture's 6.1.4 while
     * depth textures are in force (the 1.4 plan's D9) */
    CHECK(err() == (gl_has_depth_tex() ? GL_INVALID_OPERATION : GL_INVALID_ENUM));
    G(GetTexImage)(GL_TEXTURE_2D, 13, GL_RGBA, GL_UNSIGNED_BYTE, out);
    CHECK(err() == GL_INVALID_VALUE);
    G(GetTexImage)(GL_TEXTURE_1D, 0, GL_RGBA, GL_UNSIGNED_BYTE, out);     /* undefined: nothing, no error */
    CHECK(err() == GL_NO_ERROR);
    CHECK(F.bad_blits == 0);
    teardown();
}

static GLint lvp(GLenum target, GLint level, GLenum pname)
{
    GLint v = -7;
    G(GetTexLevelParameteriv)(target, level, pname, &v);
    return v;
}

static void levels(void)
{
    static u8 img[34 * 34 * 4];
    GLboolean res[2] = { 7, 7 };
    GLuint names[3] = { 2, 3, 99 };
    GLclampf pri[3] = { 0.25f, 2.0f, 0.5f };
    GLfloat f = 0;
    GLint b = -1;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    /* table 6.18's initial values: an undefined level */
    CHECK(lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) == 0 && lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPONENTS) == 1 &&
          lvp(GL_TEXTURE_1D, 3, GL_TEXTURE_HEIGHT) == 0 && lvp(GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_BORDER) == 0);
    /* borders (E4) */
    G(BindTexture)(GL_TEXTURE_2D, 2);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGB5, 34, 18, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_NO_ERROR && lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) == 34 && lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT) == 18 &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_BORDER) == 1 && lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGB5 &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_BLUE_SIZE) == 8 && lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_ALPHA_SIZE) == 0 &&
          C->bound[0]->w0 == 32 && C->bound[0]->h0 == 16);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 19, 18, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_VALUE);   /* 17 is not 2^n */
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, -1, -1, 34, 18, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_NO_ERROR);
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, -2, 0, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_VALUE);
    G(BindTexture)(GL_TEXTURE_1D, 3);
    G(TexImage1D)(GL_TEXTURE_1D, 0, 2, 66, 1, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_NO_ERROR && lvp(GL_TEXTURE_1D, 0, GL_TEXTURE_WIDTH) == 66 && lvp(GL_TEXTURE_1D, 0, GL_TEXTURE_HEIGHT) == 1 &&
          lvp(GL_TEXTURE_1D, 0, GL_TEXTURE_COMPONENTS) == 2 && lvp(GL_TEXTURE_1D, 0, GL_TEXTURE_LUMINANCE_SIZE) == 8 &&
          C->bound_1d[0]->w0 == 64 && C->bound_1d[0]->h0 == 1);
    G(GetIntegerv)(GL_TEXTURE_BINDING_1D, &b);
    CHECK(b == 3);
    G(GetTexLevelParameterfv)(GL_TEXTURE_1D, 0, GL_TEXTURE_WIDTH, &f);
    CHECK(f == 66.0f);
    /* proxies */
    G(TexImage2D)(GL_PROXY_TEXTURE_2D, 2, GL_INTENSITY, 1024, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_2D, 2, GL_TEXTURE_WIDTH) == 1024 &&
          lvp(GL_PROXY_TEXTURE_2D, 2, GL_TEXTURE_INTENSITY_SIZE) == 8);
    G(TexImage2D)(GL_PROXY_TEXTURE_2D, 2, GL_INTENSITY, 2048, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_2D, 2, GL_TEXTURE_WIDTH) == 0 &&
          lvp(GL_PROXY_TEXTURE_2D, 2, GL_TEXTURE_COMPONENTS) == 1);
    G(TexImage2D)(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, 3, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_INVALID_VALUE);   /* GL 1.1: 2^n also for proxies */
    G(TexImage1D)(GL_PROXY_TEXTURE_1D, 0, GL_RGBA, 4098, 1, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_WIDTH) == 4098 &&
          lvp(GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_BORDER) == 1);
    /* errors */
    lvp(GL_TEXTURE_CUBE_MAP_ARB, 0, GL_TEXTURE_WIDTH);
    CHECK(err() == GL_INVALID_ENUM);
    lvp(GL_TEXTURE_2D, 13, GL_TEXTURE_WIDTH);
    CHECK(err() == GL_INVALID_VALUE);
    /* priorities are kept, every texture resident (3.8.11) */
    G(PrioritizeTextures)(3, names, pri);
    CHECK(err() == GL_NO_ERROR && C->bound_1d[0]->priority == 1.0f);   /* clamped */
    G(BindTexture)(GL_TEXTURE_2D, 2);
    CHECK(C->bound[0]->priority == 0.25f);
    CHECK(G(AreTexturesResident)(2, names, res) == GL_TRUE && res[0] == 7 && err() == GL_NO_ERROR);
    CHECK(G(AreTexturesResident)(3, names, res) == GL_FALSE && err() == GL_INVALID_VALUE);   /* 99 is no texture */
    G(PrioritizeTextures)(-1, names, pri);
    CHECK(err() == GL_INVALID_VALUE);
    /* 1D sampled: t clamped to the one row */
    G(Enable)(GL_TEXTURE_1D);
    CHECK(err() == GL_NO_ERROR && !strstr(F.last_line, "0xde0"));
    G(TexParameteri)(GL_TEXTURE_1D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    G(TexParameteri)(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(Begin)(GL_TRIANGLES);
    G(Vertex2f)(0, 0); G(Vertex2f)(1, 0); G(Vertex2f)(0, 1);
    G(End)();
    CHECK(err() == GL_NO_ERROR && C->unit_on[0] && C->unit_obj[0] == C->bound_1d[0]);
    G(Enable)(GL_TEXTURE_2D);           /* incomplete: the 2D target wins, the unit is off */
    G(BindTexture)(GL_TEXTURE_2D, 0);
    G(Begin)(GL_TRIANGLES);
    G(Vertex2f)(0, 0); G(Vertex2f)(1, 0); G(Vertex2f)(0, 1);
    G(End)();
    CHECK(!C->unit_on[0]);
    teardown();
}

/* GL 1.3's compressed textures (3.8.1, 3.8.3, 6.1.3, 6.1.4;
 * docs/history/plans/gl13-plan.md WP6) with no specific format in force:
 * every extension row off (GL_OPT_CORE_ONLY), so the S3TC rows, reported
 * since docs/history/plans/s3tc-plan.md's VS step, are not in force: GL 1.3 by its
 * version alone (s3tc() below has the rows). While 1.3 is in
 * force the six generic formats are internal formats of glTexImage1D/2D/3D
 * and glCopyTexImage1D/2D (and proxies): stored as their base formats
 * (the storage, the component sizes), GL_TEXTURE_INTERNAL_FORMAT the
 * base format, GL_TEXTURE_COMPRESSED false, _IMAGE_SIZE
 * GL_INVALID_OPERATION; before 1.3 they are GL_INVALID_VALUE as any
 * unknown value. The compressed commands: their target, level and size
 * errors, then GL_INVALID_ENUM for every format;
 * glGetCompressedTexImage GL_INVALID_OPERATION and nothing written;
 * GL_NUM_COMPRESSED_TEXTURE_FORMATS 0, GL_COMPRESSED_TEXTURE_FORMATS
 * nothing; the hint kept */
static void compressed(void)
{
    static const struct { GLint generic; GLenum base_enum; u32 base, th; GLenum size; } gen[6] = {
        { GL_COMPRESSED_ALPHA, GL_ALPHA, GL_BASE_ALPHA, GL_TH_A8, GL_TEXTURE_ALPHA_SIZE },
        { GL_COMPRESSED_LUMINANCE, GL_LUMINANCE, GL_BASE_LUMINANCE, GL_TH_L8, GL_TEXTURE_LUMINANCE_SIZE },
        { GL_COMPRESSED_LUMINANCE_ALPHA, GL_LUMINANCE_ALPHA, GL_BASE_LUMINANCE_ALPHA, GL_TH_LA8, GL_TEXTURE_ALPHA_SIZE },
        { GL_COMPRESSED_INTENSITY, GL_INTENSITY, GL_BASE_INTENSITY, GL_TH_I8, GL_TEXTURE_INTENSITY_SIZE },
        { GL_COMPRESSED_RGB, GL_RGB, GL_BASE_RGB, GL_TH_RGBX8, GL_TEXTURE_BLUE_SIZE },
        { GL_COMPRESSED_RGBA, GL_RGBA, GL_BASE_RGBA, GL_TH_RGBA8, GL_TEXTURE_ALPHA_SIZE },
    };
    gl_pfn_CompressedTexImage2D ci2 = (gl_pfn_CompressedTexImage2D)gl_ext_table[GL_X_CompressedTexImage2D];
    gl_pfn_CompressedTexImage1D ci1 = (gl_pfn_CompressedTexImage1D)gl_ext_table[GL_X_CompressedTexImage1D];
    gl_pfn_CompressedTexImage3D ci3 = (gl_pfn_CompressedTexImage3D)gl_ext_table[GL_X_CompressedTexImage3D];
    gl_pfn_CompressedTexSubImage2D cs2 = (gl_pfn_CompressedTexSubImage2D)gl_ext_table[GL_X_CompressedTexSubImage2D];
    gl_pfn_CompressedTexSubImage1D cs1 = (gl_pfn_CompressedTexSubImage1D)gl_ext_table[GL_X_CompressedTexSubImage1D];
    gl_pfn_CompressedTexSubImage3D cs3 = (gl_pfn_CompressedTexSubImage3D)gl_ext_table[GL_X_CompressedTexSubImage3D];
    gl_pfn_GetCompressedTexImage gci = (gl_pfn_GetCompressedTexImage)gl_ext_table[GL_X_GetCompressedTexImage];
    static u8 img[8 * 8 * 4], out[16];
    GLint v[4] = { -7, -7, -7, -7 };
    u32 i;
    int core13;
    setup_opts = GL_OPT_CORE_ONLY;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    setup_opts = 0;
    CHECK(!gl_has_s3tc() && !gl_has_s3names());
    core13 = gl_caps_core(13);
    for (i = 0; i < sizeof img; i++) img[i] = (u8)(i * 13u + 5u);
    G(BindTexture)(GL_TEXTURE_2D, 5);
    for (i = 0; i < 6; i++) {
        G(TexImage2D)(GL_TEXTURE_2D, 0, gen[i].generic, 8, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        if (!core13) {
            CHECKF(err() == GL_INVALID_VALUE, "0x%x before GL 1.3", gen[i].generic);
            continue;
        }
        CHECKF(err() == GL_NO_ERROR && C->bound[0]->img[0].w == 8 && C->bound[0]->img[0].base == gen[i].base &&
               C->bound[0]->img[0].hw == gen[i].th && C->bound[0]->chain_hw == gen[i].th, "0x%x", gen[i].generic);
        CHECKF(lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == (GLint)gen[i].base_enum &&
               lvp(GL_TEXTURE_2D, 0, gen[i].size) == 8 && lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED) == GL_FALSE &&
               err() == GL_NO_ERROR, "0x%x: the level's parameters", gen[i].generic);
        CHECK(lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE) == -7 && err() == GL_INVALID_OPERATION);
        /* 1D, 3D, a proxy, a copy */
        G(TexImage1D)(GL_TEXTURE_1D, 0, gen[i].generic, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        CHECK(err() == GL_NO_ERROR && lvp(GL_TEXTURE_1D, 0, GL_TEXTURE_INTERNAL_FORMAT) == (GLint)gen[i].base_enum);
        ((gl_pfn_TexImage3D)gl_ext_table[GL_X_TexImage3D])(GL_TEXTURE_3D, 0, gen[i].generic, 2, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        CHECK(err() == GL_NO_ERROR && lvp(GL_TEXTURE_3D, 0, GL_TEXTURE_INTERNAL_FORMAT) == (GLint)gen[i].base_enum);
        G(TexImage2D)(GL_PROXY_TEXTURE_2D, 1, gen[i].generic, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_2D, 1, GL_TEXTURE_INTERNAL_FORMAT) == (GLint)gen[i].base_enum &&
              lvp(GL_PROXY_TEXTURE_2D, 1, GL_TEXTURE_COMPRESSED) == GL_FALSE);
        CHECK(lvp(GL_PROXY_TEXTURE_2D, 1, GL_TEXTURE_COMPRESSED_IMAGE_SIZE) == -7 && err() == GL_INVALID_OPERATION);
        G(CopyTexImage2D)(GL_TEXTURE_2D, 1, (GLenum)gen[i].generic, 0, 0, 4, 2, 0);
        CHECK(err() == GL_NO_ERROR && lvp(GL_TEXTURE_2D, 1, GL_TEXTURE_INTERNAL_FORMAT) == (GLint)gen[i].base_enum &&
              C->bound[0]->img[1].base == gen[i].base);
    }
    CHECKF(!strstr(F.last_line, "not implemented"), "logged: %s", F.last_line);
    /* the compressed commands: the errors before the format, then the format */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 8, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    (void)err();
    ci2(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA, 4, 4, 0, 16, img);
    CHECK(err() == GL_INVALID_ENUM);    /* a generic format (3.8.3) */
    ci2(GL_TEXTURE_2D, 0, 0x83f1, 4, 4, 0, 16, img);
    CHECK(err() == GL_INVALID_ENUM);    /* S3TC's DXT3: not offered */
    ci2(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, 16, img);
    CHECK(err() == GL_INVALID_ENUM);    /* an uncompressed format */
    ci2(GL_PROXY_TEXTURE_2D, 0, 0x83f0, 4, 4, 0, 8, img);
    CHECK(err() == GL_INVALID_ENUM);    /* a proxy is a target, the format is not */
    ci2(GL_TEXTURE_CUBE_MAP_POSITIVE_Y_ARB, 0, 0x83f0, 4, 4, 0, 8, img);
    CHECK(err() == GL_INVALID_ENUM);
    ci2(GL_TEXTURE_1D, 0, 0x83f0, 4, 4, 0, 8, img);
    CHECK(err() == GL_INVALID_ENUM);    /* the target */
    ci2(GL_TEXTURE_2D, -1, 0x83f0, 4, 4, 0, 8, img);
    CHECK(err() == GL_INVALID_VALUE);
    ci2(GL_TEXTURE_2D, 13, 0x83f0, 4, 4, 0, 8, img);
    CHECK(err() == GL_INVALID_VALUE);
    ci2(GL_TEXTURE_2D, 0, 0x83f0, -4, 4, 0, 8, img);
    CHECK(err() == GL_INVALID_VALUE);
    ci2(GL_TEXTURE_2D, 0, 0x83f0, 4, 4, 2, 8, img);
    CHECK(err() == GL_INVALID_VALUE);
    ci2(GL_TEXTURE_2D, 0, 0x83f0, 4, 4, 0, -1, img);
    CHECK(err() == GL_INVALID_VALUE);
    ci1(GL_TEXTURE_1D, 0, GL_COMPRESSED_LUMINANCE, 4, 0, 4, img);
    CHECK(err() == GL_INVALID_ENUM);
    ci1(GL_TEXTURE_2D, 0, GL_COMPRESSED_LUMINANCE, 4, 0, 4, img);
    CHECK(err() == GL_INVALID_ENUM);
    ci3(GL_TEXTURE_3D, 0, GL_COMPRESSED_RGB, 4, 4, 4, 0, 64, img);
    CHECK(err() == GL_INVALID_ENUM);
    ci3(GL_TEXTURE_3D, 0, GL_COMPRESSED_RGB, 4, 4, -1, 0, 64, img);
    CHECK(err() == GL_INVALID_VALUE);
    cs2(GL_TEXTURE_2D, 0, 0, 0, 4, 4, 0x83f0, 8, img);
    CHECK(err() == GL_INVALID_ENUM);
    cs2(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_RGBA, 8, img);
    CHECK(err() == GL_INVALID_ENUM);
    cs2(GL_PROXY_TEXTURE_2D, 0, 0, 0, 4, 4, 0x83f0, 8, img);
    CHECK(err() == GL_INVALID_ENUM);    /* no sub-image of a proxy */
    cs2(GL_TEXTURE_2D, 0, 0, 0, 4, -4, 0x83f0, 8, img);
    CHECK(err() == GL_INVALID_VALUE);
    cs1(GL_TEXTURE_1D, 0, 0, 4, GL_COMPRESSED_RGB, 4, img);
    CHECK(err() == GL_INVALID_ENUM);
    cs1(GL_TEXTURE_1D, 20, 0, 4, GL_COMPRESSED_RGB, 4, img);
    CHECK(err() == GL_INVALID_VALUE);
    cs3(GL_TEXTURE_3D, 0, 0, 0, 0, 2, 2, 2, GL_COMPRESSED_RGB, 4, img);
    CHECK(err() == GL_INVALID_ENUM);
    cs3(GL_TEXTURE_2D, 0, 0, 0, 0, 2, 2, 2, GL_COMPRESSED_RGB, 4, img);
    CHECK(err() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    ci2(GL_TEXTURE_2D, 0, 0x83f0, 4, 4, 0, 8, img);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION);
    /* nothing changed */
    CHECK(C->bound[0]->img[0].w == 8 && C->bound[0]->img[0].internal == GL_RGBA);
    /* glGetCompressedTexImage */
    memset(out, 0x5a, sizeof out);
    gci(GL_TEXTURE_2D, 0, out);
    CHECK(err() == GL_INVALID_OPERATION && out[0] == 0x5a);     /* uncompressed */
    gci(GL_TEXTURE_2D, 3, out);
    CHECK(err() == GL_INVALID_OPERATION);   /* not defined: internal format 1, uncompressed */
    gci(GL_TEXTURE_2D, -1, out);
    CHECK(err() == GL_INVALID_VALUE);
    gci(GL_PROXY_TEXTURE_2D, 0, out);
    CHECK(err() == GL_INVALID_ENUM);
    gci(GL_TEXTURE_CUBE_MAP_ARB, 0, out);
    CHECK(err() == GL_INVALID_ENUM);
    gci(GL_TEXTURE_CUBE_MAP_NEGATIVE_X_ARB, 0, out);
    CHECK(err() == GL_INVALID_OPERATION && out[0] == 0x5a);
    /* the queries */
    G(GetIntegerv)(GL_NUM_COMPRESSED_TEXTURE_FORMATS, v);
    G(GetIntegerv)(GL_COMPRESSED_TEXTURE_FORMATS, v + 1);
    G(Hint)(GL_TEXTURE_COMPRESSION_HINT, GL_NICEST);
    G(GetIntegerv)(GL_TEXTURE_COMPRESSION_HINT, v + 2);
    if (core13) {
        CHECKF(err() == GL_NO_ERROR && v[0] == 0 && v[1] == -7 && v[2] == GL_NICEST, "%d %d %d", v[0], v[1], v[2]);
        G(Hint)(GL_TEXTURE_COMPRESSION_HINT, GL_TEXTURE_2D);
        CHECK(err() == GL_INVALID_ENUM && C->st.hint_tex_compression == GL_NICEST);
    } else {
        CHECK(err() == GL_INVALID_ENUM && v[0] == -7 && v[1] == -7 && v[2] == -7);
    }
    teardown();
}

/* the pixel core under the images (WP3): the unpack's row length and
 * skips, the transfer on glTexImage and on a copy (the read-back path),
 * colour-index images through the I_TO_x maps, GL_BITMAP indices */
static void unpack(void)
{
    static u8 img[8 * 4 * 4];
    static const GLfloat ramp[4] = { 0.0f, 0.25f, 0.5f, 1.0f }, inv[4] = { 1.0f, 0.75f, 0.5f, 0.0f };
    static const u8 idx[4] = { 0, 1, 2, 3 }, bits[2] = { 0xa0, 0x40 };   /* rows 1 0 1 0 / 0 1 0 0 */
    struct gl_texobj *t;
    const u8 *s;
    int i, j, bad = 0;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    for (i = 0; i < 8 * 4 * 4; i++) img[i] = (u8)(i * 5 + 1);
    G(BindTexture)(GL_TEXTURE_2D, 5);
    t = C->bound[0];
    G(PixelStorei)(GL_UNPACK_ROW_LENGTH, 8);
    G(PixelStorei)(GL_UNPACK_SKIP_PIXELS, 2);
    G(PixelStorei)(GL_UNPACK_SKIP_ROWS, 1);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    G(Finish)();
    for (j = 0; j < 2; j++)
        for (i = 0; i < 4; i++)
            if (memcmp(stored(t, 0, (u32)i, (u32)j), &img[((1 + j) * 8 + 2 + i) * 4], 4)) bad++;
    CHECK(err() == GL_NO_ERROR && bad == 0);
    /* a sub-image under the same store */
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 1, 1, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE, img + 4);
    G(Finish)();
    CHECK(err() == GL_NO_ERROR && !memcmp(stored(t, 0, 1, 1), img + 4 + (8 + 2) * 4, 4));
    G(PixelStorei)(GL_UNPACK_ROW_LENGTH, 0);
    G(PixelStorei)(GL_UNPACK_SKIP_PIXELS, 0);
    G(PixelStorei)(GL_UNPACK_SKIP_ROWS, 0);
    /* the transfer: red halved, blue biased */
    G(PixelTransferf)(GL_RED_SCALE, 0.5f);
    G(PixelTransferf)(GL_BLUE_BIAS, 0.25f);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGB, 2, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    G(Finish)();
    s = stored(t, 0, 0, 0);
    CHECK(err() == GL_NO_ERROR && s[0] == (u8)(img[0] / 2.0 + 0.5) && s[1] == img[1] &&
          s[2] == (u8)((img[2] / 255.0 + 0.25) * 255.0 + 0.5));
    /* a copy under the transfer takes the read-back path */
    G(ClearColor)(0.8f, 0.4f, 0.2f, 1.0f);
    G(Clear)(GL_COLOR_BUFFER_BIT);
    G(CopyTexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 4, 4, 0);
    G(Finish)();
    s = stored(t, 0, 3, 3);
    CHECKF(err() == GL_NO_ERROR && s[0] == 102 && s[1] == 102 && s[2] == 115 && s[3] == 255, "%d %d %d %d", s[0], s[1],
           s[2], s[3]);    /* 204 / 2, 51 + 64 */
    G(PixelTransferf)(GL_RED_SCALE, 1.0f);
    G(PixelTransferf)(GL_BLUE_BIAS, 0.0f);
    /* colour indices through the maps */
    G(PixelMapfv)(GL_PIXEL_MAP_I_TO_R, 4, ramp);
    G(PixelMapfv)(GL_PIXEL_MAP_I_TO_G, 4, inv);
    G(PixelMapfv)(GL_PIXEL_MAP_I_TO_B, 4, ramp);
    G(PixelMapfv)(GL_PIXEL_MAP_I_TO_A, 4, inv);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, idx);
    G(Finish)();
    s = stored(t, 0, 1, 0);
    CHECKF(err() == GL_NO_ERROR && s[0] == 64 && s[1] == 191 && s[2] == 64 && s[3] == 191, "%d %d %d %d", s[0], s[1],
           s[2], s[3]);
    s = stored(t, 0, 1, 1);
    CHECK(s[0] == 255 && s[1] == 0 && s[3] == 0);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_LUMINANCE, 4, 2, 0, GL_COLOR_INDEX, GL_BITMAP, bits);
    G(Finish)();
    CHECK(err() == GL_NO_ERROR && stored(t, 0, 0, 0)[0] == 64 && stored(t, 0, 1, 0)[0] == 0 &&
          stored(t, 0, 1, 1)[0] == 64 && stored(t, 0, 0, 1)[0] == 0);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 2, 0, GL_RGBA, GL_BITMAP, bits);
    CHECK(err() == GL_INVALID_ENUM);    /* GL_BITMAP only with indices */
    CHECK(F.bad_blits == 0);
    teardown();
}

/* ------------------------------------------------------------ GL 1.2's 3D textures (docs/history/plans/gl13-plan.md WP3) */

#define X(name) ((gl_pfn_##name)gl_ext_table[GL_X_##name])
#define S3 NV50_SUBCH_3D

/* texel (x, y) of slice z of level l of 3D texture t, as stored: the
 * fake's layout (written apart from pushbuf/g3d_tex.c's) */
static const u8 *stored3d(struct gl_texobj *t, u32 l, u32 x, u32 y, u32 z)
{
    const struct g3d_tex_fmt *f = gl_tex_fmt(t->img[l].hw);
    struct g3d_tex_level lv;
    u32 off = g3d_tex_level3d(f, t->w0, t->h0, t->d0, l, &lv);
    u8 *base = (u8 *)fake_cpu(&F, t->bo.gpu);
    if (!base) return NULL;
    return base + off + fake_surf_off3d(lv.pitch, f->bpb, lv.tile_mode, lv.by, x, y, z);
}

/* group (i, j) of image k of a client image of w x h groups of 4 bytes,
 * images `ih` rows apart, under row length rl and the skips */
static const u8 *cl3(const u8 *img, u32 rl, u32 ih, u32 sp, u32 sr, u32 si, u32 i, u32 j, u32 k)
{
    return img + (((si + k) * ih + sr + j) * rl + sp + i) * 4u;
}

/* every texel of a w x h rectangle of slice tz of level 0 from window (x, y): bad texels */
static int compare_copy3(struct gl_texobj *t, u32 tz, u32 tx, u32 ty, int x, int y, u32 w, u32 h)
{
    u32 i, j;
    int bad = 0;
    G(Finish)();
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            GLubyte c[4];
            const u8 *p = stored3d(t, 0, tx + i, ty + j, tz);
            colour(x + (int)i, y + (int)j, c, 4);
            if (!p || memcmp(p, c, 4)) bad++;
        }
    return bad;
}

static void draw_tri(void)
{
    G(Begin)(GL_TRIANGLES);
    G(TexCoord3f)(0.5f, 0.5f, 0.5f);
    G(Vertex2f)(0, 0); G(Vertex2f)(1, 0); G(Vertex2f)(0, 1);
    G(End)();
    G(Flush)();
}

static const u32 *tic_words(u32 i) { return (const u32 *)((u8 *)fake_cpu(&F, gl_scr.txc.gpu) + i * 32); }
static const u32 *tsc_words(u32 i) { return (const u32 *)((u8 *)fake_cpu(&F, gl_scr.txc.gpu) + G3D_TSC_OFF + i * 32); }

/* the images: unpack image height and skip images, sub-images, a border
 * (X2), the chain's levels, glGetTexImage under the pack's image fields,
 * glCopyTexSubImage3D into a slice, proxies, glGetTexLevelParameter, the
 * errors of 1.2.1 3.8.1 and 3.8.2 */
static void tex3d_images(void)
{
    static u8 img[8 * 6 * 7 * 4], out[8 * 6 * 7 * 4 + 64];
    struct gl_texobj *t;
    u32 i, j, k, bad;
    GLint b = -1;
    setup_opts = GL_OPT_EXT_TEST;       /* GL_EXT_texture3D's row, pending: GL 1.2's 3D textures at core 11 too */
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    setup_opts = 0;
    for (i = 0; i < sizeof img; i++) img[i] = (u8)(i * 7 + 3);
    G(BindTexture)(GL_TEXTURE_3D, 5);
    t = C->bound_3d[0];
    CHECK(err() == GL_NO_ERROR && t->name == 5 && t->target == GL_TEXTURE_3D);
    G(GetIntegerv)(GL_TEXTURE_BINDING_3D, &b);
    CHECK(b == 5);
    /* 4 x 2 x 4 from a client image of 8 x 6 groups a row, images 5 rows apart (image height), one image skipped */
    G(PixelStorei)(GL_UNPACK_ROW_LENGTH, 8);
    G(PixelStorei)(GL_UNPACK_IMAGE_HEIGHT, 5);
    G(PixelStorei)(GL_UNPACK_SKIP_IMAGES, 1);
    G(PixelStorei)(GL_UNPACK_SKIP_ROWS, 2);
    G(PixelStorei)(GL_UNPACK_SKIP_PIXELS, 3);
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA, 4, 2, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    G(Finish)();
    CHECK(err() == GL_NO_ERROR && t->w0 == 4 && t->h0 == 2 && t->d0 == 4 && t->nlvl == 3 && t->img[0].d == 4);
    CHECK(t->bo.size >= g3d_tex_size3d(gl_tex_fmt(GL_TH_RGBA8), 4, 2, 4, 3));
    for (bad = 0, k = 0; k < 4; k++)
        for (j = 0; j < 2; j++)
            for (i = 0; i < 4; i++)
                if (memcmp(stored3d(t, 0, i, j, k), cl3(img, 8, 5, 3, 2, 1, i, j, k), 4)) bad++;
    CHECKF(bad == 0, "%u texels wrong", bad);
    /* a sub-image of 2 x 1 x 2 at (1, 1, 2) under the same store */
    X(TexSubImage3D)(GL_TEXTURE_3D, 0, 1, 1, 2, 2, 1, 2, GL_RGBA, GL_UNSIGNED_BYTE, img + 16);
    G(Finish)();
    for (bad = 0, k = 0; k < 4; k++)
        for (j = 0; j < 2; j++)
            for (i = 0; i < 4; i++) {
                int in = i >= 1 && i < 3 && j == 1 && k >= 2;
                const u8 *w = in ? cl3(img + 16, 8, 5, 3, 2, 1, i - 1, 0, k - 2) : cl3(img, 8, 5, 3, 2, 1, i, j, k);
                if (memcmp(stored3d(t, 0, i, j, k), w, 4)) bad++;
            }
    CHECKF(err() == GL_NO_ERROR && bad == 0, "%u texels wrong", bad);
    G(PixelStorei)(GL_UNPACK_ROW_LENGTH, 0);
    G(PixelStorei)(GL_UNPACK_IMAGE_HEIGHT, 0);
    G(PixelStorei)(GL_UNPACK_SKIP_IMAGES, 0);
    G(PixelStorei)(GL_UNPACK_SKIP_ROWS, 0);
    G(PixelStorei)(GL_UNPACK_SKIP_PIXELS, 0);
    /* the chain: levels 1 (2 x 1 x 2) and 2 (1 x 1 x 1); the depth halves with the rest */
    X(TexImage3D)(GL_TEXTURE_3D, 1, GL_RGBA, 2, 1, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    X(TexImage3D)(GL_TEXTURE_3D, 2, GL_RGBA, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, img + 64);
    G(Finish)();
    CHECK(err() == GL_NO_ERROR && t->img[1].in_bo && t->img[2].in_bo && !memcmp(stored3d(t, 1, 1, 0, 1), img + 12, 4) &&
          !memcmp(stored3d(t, 2, 0, 0, 0), img + 64, 4));
    G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    CHECK(gl_tex_complete(t));
    X(TexImage3D)(GL_TEXTURE_3D, 1, GL_RGBA, 2, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);  /* a depth that does not halve */
    CHECK(err() == GL_NO_ERROR && !t->img[1].in_bo && !gl_tex_complete(t));
    X(TexImage3D)(GL_TEXTURE_3D, 1, GL_RGBA, 2, 1, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(gl_tex_complete(t));
    /* glGetTexImage of each level; under the pack's image height and skip images */
    memset(out, 0xcd, sizeof out);
    G(GetTexImage)(GL_TEXTURE_3D, 1, GL_RGBA, GL_UNSIGNED_BYTE, out);
    CHECK(err() == GL_NO_ERROR && !memcmp(out, img, 16) && out[16] == 0xcd);
    memset(out, 0xcd, sizeof out);
    G(PixelStorei)(GL_PACK_IMAGE_HEIGHT, 3);
    G(PixelStorei)(GL_PACK_SKIP_IMAGES, 2);
    G(GetTexImage)(GL_TEXTURE_3D, 0, GL_RGBA, GL_UNSIGNED_BYTE, out);
    for (bad = 0, k = 0; k < 4; k++)
        for (j = 0; j < 3; j++)
            for (i = 0; i < 4; i++) {
                const u8 *g = out + (((2 + k) * 3 + j) * 4 + i) * 4;
                if (j == 2 ? g[0] != 0xcd : memcmp(g, stored3d(t, 0, i, j, k), 4)) bad++;
            }
    CHECKF(err() == GL_NO_ERROR && bad == 0 && out[0] == 0xcd, "%u groups wrong", bad);
    G(PixelStorei)(GL_PACK_IMAGE_HEIGHT, 0);
    G(PixelStorei)(GL_PACK_SKIP_IMAGES, 0);
    /* a luminance 3D texture: one byte a texel */
    G(BindTexture)(GL_TEXTURE_3D, 6);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_LUMINANCE, 8, 4, 2, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, img);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 4);
    G(Finish)();
    t = C->bound_3d[0];
    for (bad = 0, k = 0; k < 2; k++)
        for (j = 0; j < 4; j++)
            for (i = 0; i < 8; i++)
                if (*stored3d(t, 0, i, j, k) != img[(k * 4 + j) * 8 + i]) bad++;
    CHECKF(err() == GL_NO_ERROR && bad == 0 && t->chain_hw == GL_TH_L8, "%u texels wrong", bad);
    /* a border (X2): the interior stored, the sizes keep it; a sub-image on the border slice dropped */
    G(BindTexture)(GL_TEXTURE_3D, 7);
    t = C->bound_3d[0];
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGB, 4, 4, 3, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    G(Finish)();
    CHECK(err() == GL_NO_ERROR && t->w0 == 2 && t->h0 == 2 && t->d0 == 1 && lvp(GL_TEXTURE_3D, 0, GL_TEXTURE_DEPTH) == 3 &&
          lvp(GL_TEXTURE_3D, 0, GL_TEXTURE_WIDTH) == 4 && lvp(GL_TEXTURE_3D, 0, GL_TEXTURE_BORDER) == 1);
    CHECK(!memcmp(stored3d(t, 0, 1, 0, 0), cl3(img, 4, 4, 1, 1, 1, 1, 0, 0), 3));
    X(TexSubImage3D)(GL_TEXTURE_3D, 0, 0, 0, -1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, img + 100);
    G(Finish)();
    CHECK(err() == GL_NO_ERROR && !memcmp(stored3d(t, 0, 0, 0, 0), cl3(img, 4, 4, 1, 1, 1, 0, 0, 0), 3));
    X(TexSubImage3D)(GL_TEXTURE_3D, 0, 0, 0, -2, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_VALUE);
    X(TexSubImage3D)(GL_TEXTURE_3D, 0, 0, 0, 1, 1, 1, 2, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_VALUE);   /* z + d > d_s - b_s = 2 */
    /* glGetTexLevelParameter: GL_TEXTURE_DEPTH of the other targets (1, 0 undefined) */
    G(BindTexture)(GL_TEXTURE_2D, 8);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_DEPTH) == 1 && lvp(GL_TEXTURE_2D, 1, GL_TEXTURE_DEPTH) == 0 &&
          lvp(GL_TEXTURE_1D, 0, GL_TEXTURE_DEPTH) == 0 && lvp(GL_TEXTURE_3D, 5, GL_TEXTURE_DEPTH) == 0 &&
          err() == GL_NO_ERROR);
    /* glCopyTexSubImage3D: a window rectangle into slice 1 of a 4 x 4 x 2 texture (the read-back path) */
    G(BindTexture)(GL_TEXTURE_3D, 9);
    t = C->bound_3d[0];
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA, 4, 4, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    G(Clear)(GL_COLOR_BUFFER_BIT);
    G(Finish)();
    paint();
    X(CopyTexSubImage3D)(GL_TEXTURE_3D, 0, 1, 0, 1, 5, 3, 2, 3);
    CHECK(err() == GL_NO_ERROR && compare_copy3(t, 1, 1, 0, 5, 3, 2, 3) == 0);
    CHECK(!memcmp(stored3d(t, 0, 0, 0, 1), cl3(img, 4, 4, 0, 0, 0, 0, 0, 1), 4) &&
          !memcmp(stored3d(t, 0, 1, 0, 0), cl3(img, 4, 4, 0, 0, 0, 1, 0, 0), 4));
    X(CopyTexSubImage3D)(GL_TEXTURE_3D, 0, 0, 0, 2, 0, 0, 1, 1);
    CHECK(err() == GL_INVALID_VALUE);   /* zoffset beyond the depth */
    X(CopyTexSubImage3D)(GL_TEXTURE_3D, 0, 0, 0, -1, 0, 0, 1, 1);
    CHECK(err() == GL_INVALID_VALUE);
    X(CopyTexSubImage3D)(GL_TEXTURE_3D, 3, 0, 0, 0, 0, 0, 1, 1);
    CHECK(err() == GL_INVALID_OPERATION);   /* no such level */
    X(CopyTexSubImage3D)(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 0, 1, 1);
    CHECK(err() == GL_INVALID_ENUM);
    /* proxies: recorded, zeroed beyond GL_3D_MAX or 256 MiB */
    X(TexImage3D)(GL_PROXY_TEXTURE_3D, 0, GL_RGBA, 512, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_WIDTH) == 512 &&
          lvp(GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_DEPTH) == 16 && lvp(GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_RED_SIZE) == 8);
    X(TexImage3D)(GL_PROXY_TEXTURE_3D, 0, GL_RGBA, 1024, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_WIDTH) == 0 &&
          lvp(GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_DEPTH) == 0);
    X(TexImage3D)(GL_PROXY_TEXTURE_3D, 0, GL_RGBA, 512, 512, 512, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_WIDTH) == 0);     /* 512 MiB */
    X(TexImage3D)(GL_PROXY_TEXTURE_3D, 0, GL_LUMINANCE, 512, 512, 512, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_WIDTH) == 512);   /* 146 MiB */
    X(TexImage3D)(GL_PROXY_TEXTURE_3D, 1, GL_RGBA, 512, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_3D, 1, GL_TEXTURE_WIDTH) == 0);     /* beyond level 1's 256 */
    G(GetTexImage)(GL_PROXY_TEXTURE_3D, 0, GL_RGBA, GL_UNSIGNED_BYTE, out);
    CHECK(err() == GL_INVALID_ENUM);
    /* the errors of 3.8.1 */
    X(TexImage3D)(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_ENUM);
    G(TexImage2D)(GL_TEXTURE_3D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_ENUM);
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA, 2, 2, 3, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_VALUE);   /* 3 is not 2^n */
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA, 2, 2, -1, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_VALUE);
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA, 2, 2, 1024, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_INVALID_VALUE);   /* beyond GL_MAX_3D_TEXTURE_SIZE */
    X(TexImage3D)(GL_TEXTURE_3D, 10, GL_RGBA, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_INVALID_VALUE);   /* level 10 of a 512 chain */
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA, 2, 2, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_VALUE);
    X(TexImage3D)(GL_TEXTURE_3D, 0, 5, 2, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_VALUE);
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA, 2, 2, 2, 0, GL_DEPTH_COMPONENT, GL_FLOAT, img);
    /* no format of a colour texture; while GL 1.4's depth textures are
     * in force a format, which a colour texture does not take (3.8.1) */
    CHECK(err() == (gl_has_depth_tex() ? GL_INVALID_OPERATION : GL_INVALID_ENUM));
    X(TexSubImage3D)(GL_TEXTURE_3D, 0, 0, 0, 0, 1, 1, -1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_VALUE);
    X(TexSubImage3D)(GL_TEXTURE_3D, 4, 0, 0, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_OPERATION);
    X(TexSubImage3D)(GL_TEXTURE_2D, 0, 0, 0, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_ENUM);
    /* the levels a target has (3.8.1, 3.8.2, 6.1.3, 6.1.4): 0 .. 9 for 3D (GL_3D_MAX 512), 0 .. 11 for a cube
     * map's faces, 0 .. 12 for 2D; beyond, GL_INVALID_VALUE */
    X(TexImage3D)(GL_TEXTURE_3D, 10, GL_RGBA, 0, 0, 0, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_INVALID_VALUE);
    X(TexImage3D)(GL_PROXY_TEXTURE_3D, 12, GL_RGBA, 0, 0, 0, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_INVALID_VALUE);
    X(TexImage3D)(GL_TEXTURE_3D, 9, GL_RGBA, 0, 0, 0, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR);
    X(TexSubImage3D)(GL_TEXTURE_3D, 10, 0, 0, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_VALUE);
    X(TexSubImage3D)(GL_TEXTURE_3D, 9, 0, 0, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    CHECK(err() == GL_INVALID_OPERATION);   /* a level it has, not defined */
    X(CopyTexSubImage3D)(GL_TEXTURE_3D, 12, 0, 0, 0, 0, 0, 1, 1);
    CHECK(err() == GL_INVALID_VALUE);
    G(GetTexImage)(GL_TEXTURE_3D, 10, GL_RGBA, GL_UNSIGNED_BYTE, out);
    CHECK(err() == GL_INVALID_VALUE);
    CHECK(lvp(GL_TEXTURE_3D, 11, GL_TEXTURE_WIDTH) == -7 && err() == GL_INVALID_VALUE);
    CHECK(lvp(GL_PROXY_TEXTURE_3D, 10, GL_TEXTURE_DEPTH) == -7 && err() == GL_INVALID_VALUE);
    CHECK(lvp(GL_TEXTURE_3D, 9, GL_TEXTURE_WIDTH) == 0 && err() == GL_NO_ERROR);
    CHECK(lvp(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB, 12, GL_TEXTURE_WIDTH) == -7 && err() == GL_INVALID_VALUE);
    CHECK(lvp(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB, 11, GL_TEXTURE_WIDTH) == 0 && err() == GL_NO_ERROR);
    CHECK(lvp(GL_TEXTURE_2D, 12, GL_TEXTURE_WIDTH) == 0 && err() == GL_NO_ERROR);
    /* a zero-sized image: the level undefined */
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA, 4, 4, 0, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && !t->img[0].w && lvp(GL_TEXTURE_3D, 0, GL_TEXTURE_WIDTH) == 0);
    /* a name bound to 2D before is not a 3D texture (3.8.8) */
    G(BindTexture)(GL_TEXTURE_3D, 8);
    CHECK(err() == GL_INVALID_OPERATION);
    /* deleted while bound: the default 3D texture */
    {
        GLuint n = 9;
        G(DeleteTextures)(1, &n);
        CHECK(C->bound_3d[0] == C->def_3d && err() == GL_NO_ERROR);
    }
    CHECK(F.bad_blits == 0);
    teardown();
}

/* the draw: the TIC entry (THREE_D, the depth, the tile mode's depth
 * bits), the sampler's wrap on r, the program's 3D stage with four
 * coordinates; the enables' order cube map, 3D, 2D, 1D (1.3 3.8.15); the
 * attribute stack; without the row and the version none of it */
static void tex3d_draw(void)
{
    static u8 img[16 * 8 * 32 * 4];
    const struct g3d_tex_fmt *f = gl_tex_fmt(GL_TH_RGBA8);
    struct gl_texobj *t;
    struct g3d_tic d;
    struct g3d_sampler s;
    struct g3d_tex_level l0;
    u32 e[8], k[8], i, bind, tsc;
    GLboolean q;
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    setup_opts = 0;
    for (i = 0; i < sizeof img; i++) img[i] = (u8)(i * 13 + 1);
    G(BindTexture)(GL_TEXTURE_3D, 3);
    t = C->bound_3d[0];
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA, 16, 8, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    G(Enable)(GL_TEXTURE_3D);
    q = G(IsEnabled)(GL_TEXTURE_3D);
    CHECK(err() == GL_NO_ERROR && q == GL_TRUE && !strstr(F.last_line, "not implemented"));
    fake_log_reset(&F);
    draw_tri();
    CHECK(err() == GL_NO_ERROR && C->unit_on[0] && C->unit_3d[0] && !C->unit_cube[0] && C->unit_obj[0] == t);
    g3d_tex_level3d(f, 16, 8, 32, 0, &l0);
    CHECK((l0.tile_mode & 0xf00) != 0);  /* 32 slices: the tile has depth */
    memset(&d, 0, sizeof d);
    d.tic0 = f->tic0;
    d.addr = t->bo.gpu;
    d.target = G3D_TEX_3D;
    d.tile_mode = l0.tile_mode;
    d.width = 16;
    d.height = 8;
    d.depth = 32;
    d.levels = 6;
    g3d_tic_entry(e, &d);
    e[7] = 5u << 4;                     /* tex.c's first and last level (GL_SGIS_texture_lod's view) */
    bind = fake_nth(&F, S3, NV50_3D_BIND_TIC(2), 0);
    CHECK(bind != ~0u && (bind >> 9) == (u32)t->tic && !memcmp(tic_words((u32)t->tic), e, 32));
    CHECK((tic_words((u32)t->tic)[2] & NV_TIC_2_TEXTURE_TYPE__MASK) == NV_TIC_2_TEXTURE_TYPE_THREE_D &&
          ((tic_words((u32)t->tic)[5] & NV_TIC_5_DEPTH__MASK) >> NV_TIC_5_DEPTH__SHIFT) == 32);
    memset(&s, 0, sizeof s);
    s.wrap_u = s.wrap_v = G3D_WRAP_REPEAT;
    s.wrap_p = G3D_WRAP_EDGE;
    s.mag = G3D_FILTER_LINEAR;
    s.min = G3D_FILTER_NEAREST;
    s.mip = G3D_MIP_NONE;
    s.max_lod = 15.0f;
    g3d_tsc_entry(k, &s);
    tsc = fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) >> 12;
    CHECK(!memcmp(tsc_words(tsc), k, 32));
    {
        const struct ffps_key *pk = (const struct ffps_key *)gl_scr.fp->key;
        const struct ffvs_key *vk = (const struct ffvs_key *)gl_scr.vp->key;
        CHECK(pk->st[0].tex == IR_TEX_3D && !pk->st[0].proj && vk->tc_dims[0] == 4);
    }
    /* GL_TEXTURE_WRAP_R GL_REPEAT: a new sampler */
    G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_REPEAT);
    fake_log_reset(&F);
    draw_tri();
    s.wrap_p = G3D_WRAP_REPEAT;
    g3d_tsc_entry(k, &s);
    tsc = fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) >> 12;
    CHECK(tsc != (~0u >> 12) && !memcmp(tsc_words(tsc), k, 32));
    /* no anisotropy on a 3D texture, the application's nor the driver's forced level (tex.c aniso_of) */
    F.aniso = 16;
    G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    G(TexParameterf)(GL_TEXTURE_3D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 8.0f);
    G(Flush)();                         /* a new batch: the forced level asked again */
    fake_log_reset(&F);
    draw_tri();
    s.min = G3D_FILTER_LINEAR;
    s.max_aniso = 1;
    g3d_tsc_entry(k, &s);
    tsc = fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) >> 12;
    CHECK(err() == GL_NO_ERROR && gl_scr.aniso_force == 16 && tsc != (~0u >> 12) && !memcmp(tsc_words(tsc), k, 32));
    F.aniso = 0;
    G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    /* the order: a complete 2D texture loses to the 3D one, the cube map wins over it */
    G(BindTexture)(GL_TEXTURE_2D, 4);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(Enable)(GL_TEXTURE_2D);
    G(Enable)(GL_TEXTURE_1D);
    draw_tri();
    CHECK(C->unit_3d[0] && C->unit_obj[0] == t);
    G(BindTexture)(GL_TEXTURE_CUBE_MAP_ARB, 5);
    for (i = 0; i < 6; i++)
        G(TexImage2D)(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + i, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(Enable)(GL_TEXTURE_CUBE_MAP_ARB);
    draw_tri();
    CHECK(C->unit_cube[0] && !C->unit_3d[0] && C->unit_obj[0] == C->bound_cube[0]);
    G(Disable)(GL_TEXTURE_CUBE_MAP_ARB);
    /* an incomplete 3D texture: the unit off, the 2D one does not stand in */
    G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    draw_tri();
    CHECK(!C->unit_on[0] && !C->unit_3d[0]);
    G(Disable)(GL_TEXTURE_3D);
    draw_tri();
    CHECK(C->unit_on[0] && C->unit_obj[0] == C->bound[0]);
    /* GL_TEXTURE_BIT: the 3D binding, its enable and parameters */
    G(PushAttrib)(GL_TEXTURE_BIT);
    G(BindTexture)(GL_TEXTURE_3D, 6);
    G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP);
    G(Enable)(GL_TEXTURE_3D);
    G(PopAttrib)();
    CHECK(err() == GL_NO_ERROR && C->bound_3d[0] == t && !G(IsEnabled)(GL_TEXTURE_3D) &&
          C->bound_3d[0]->wrap_r == GL_REPEAT);
    G(BindTexture)(GL_TEXTURE_3D, 6);
    CHECK(C->bound_3d[0]->wrap_r == GL_CLAMP);  /* 6's own parameter is not the group's */
    G(Disable)(GL_TEXTURE_2D);
    G(Disable)(GL_TEXTURE_1D);
    CHECK(F.bad_blits == 0 && err() == GL_NO_ERROR);
    teardown();
    /* neither the row nor GL 1.2 in force (a build of core 11 without GL_OPT_EXT_TEST): GL_INVALID_ENUM */
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    if (!gl_has_tex3d()) {
        G(Enable)(GL_TEXTURE_3D);
        CHECK(err() == GL_INVALID_ENUM);
        G(BindTexture)(GL_TEXTURE_3D, 1);
        CHECK(err() == GL_INVALID_ENUM);
        X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        CHECK(err() == GL_INVALID_ENUM);
        G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_R, GL_REPEAT);
        CHECK(err() == GL_INVALID_ENUM || gl_caps_has_ext("GL_ARB_texture_cube_map"));
        G(PixelStorei)(GL_UNPACK_IMAGE_HEIGHT, 1);
        CHECK(err() == GL_INVALID_ENUM);
        CHECK(lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_DEPTH) == -7 && err() == GL_INVALID_ENUM);
    }
    teardown();
}

/* S3TC's storage and raw path (docs/history/plans/s3tc-plan.md WP2; GL 1.3 3.8.3,
 * 6.1.3, 6.1.4, GL_EXT_texture_compression_s3tc, GL_S3_s3tc,
 * GL_ARB_texture_compression) with the rows pending under GL_OPT_EXT_TEST:
 * glCompressedTexImage2D's blocks in the fake's block-linear layout (2D
 * levels down to 1x1, cube faces, the S3 names), glCompressedTexSubImage2D
 * at block offsets, glGetCompressedTexImage's bytes and
 * glGetTexImage's decode (dxtref's card model), the level parameters,
 * proxies, D7's base formats for 1D, 3D and bordered images, the TIC's
 * format, completeness, a list, the ARB entries, and every error of 3.8.3
 * and the extension (s3tc_encode below has the images WP3 encodes) */
static u8 *s3_stored(struct gl_texobj *t, u32 fc, u32 l, u32 bx, u32 by)
{
    const struct g3d_tex_fmt *f = gl_tex_fmt(t->chain_hw);
    struct g3d_tex_level lv;
    u32 off = g3d_tex_level(f, t->w0, t->h0, l, &lv) + fc * t->face_stride;
    u8 *base = (u8 *)fake_cpu(&F, t->bo.gpu);
    return base ? base + off + fake_surf_off(lv.pitch, f->bpb, lv.tile_mode, bx, by) : NULL;
}

/* blocks of a w x h level in their client order, each byte naming its block and the seed */
static void s3_blocks(u8 *d, u32 w, u32 h, u32 bytes, u32 seed)
{
    u32 n = (w + 3) / 4 * ((h + 3) / 4) * bytes, i;
    for (i = 0; i < n; i++) d[i] = (u8)(i * 7u + seed * 31u + (i / bytes) * 13u + 1u);
}

/* the level's blocks in the fake's layout are d (the client's order) */
static int s3_level_is(struct gl_texobj *t, u32 fc, u32 l, const u8 *d, u32 w, u32 h, u32 bytes)
{
    u32 nbx = (w + 3) / 4, nby = (h + 3) / 4, x, y;
    int bad = 0;
    G(Finish)();
    for (y = 0; y < nby; y++)
        for (x = 0; x < nbx; x++) {
            const u8 *s = s3_stored(t, fc, l, x, y);
            if (!s || memcmp(s, d + (y * nbx + x) * bytes, bytes)) bad++;
        }
    return bad;
}

static void s3tc(void)
{
    gl_pfn_CompressedTexImage2D ci2 = (gl_pfn_CompressedTexImage2D)gl_ext_table[GL_X_CompressedTexImage2D];
    gl_pfn_CompressedTexImage1D ci1 = (gl_pfn_CompressedTexImage1D)gl_ext_table[GL_X_CompressedTexImage1D];
    gl_pfn_CompressedTexImage3D ci3 = (gl_pfn_CompressedTexImage3D)gl_ext_table[GL_X_CompressedTexImage3D];
    gl_pfn_CompressedTexSubImage2D cs2 = (gl_pfn_CompressedTexSubImage2D)gl_ext_table[GL_X_CompressedTexSubImage2D];
    gl_pfn_CompressedTexSubImage1D cs1 = (gl_pfn_CompressedTexSubImage1D)gl_ext_table[GL_X_CompressedTexSubImage1D];
    gl_pfn_CompressedTexSubImage3D cs3 = (gl_pfn_CompressedTexSubImage3D)gl_ext_table[GL_X_CompressedTexSubImage3D];
    gl_pfn_GetCompressedTexImage gci = (gl_pfn_GetCompressedTexImage)gl_ext_table[GL_X_GetCompressedTexImage];
    gl_pfn_CompressedTexImage2DARB ci2a = (gl_pfn_CompressedTexImage2DARB)gl_ext_table[GL_X_CompressedTexImage2DARB];
    gl_pfn_GetCompressedTexImageARB gcia = (gl_pfn_GetCompressedTexImageARB)gl_ext_table[GL_X_GetCompressedTexImageARB];
    static const struct { GLenum f; u32 th, bytes, base; int ref; } fm[4] = {
        { GL_COMPRESSED_RGB_S3TC_DXT1_EXT, GL_TH_DXT1_RGB, 8, GL_BASE_RGB, DXTREF_DXT1_RGB },
        { GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, GL_TH_DXT1, 8, GL_BASE_RGBA, DXTREF_DXT1 },
        { GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, GL_TH_DXT3, 16, GL_BASE_RGBA, DXTREF_DXT3 },
        { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_TH_DXT5, 16, GL_BASE_RGBA, DXTREF_DXT5 },
    };
    static u8 d[64 * 64], out[64 * 64 + 64], px[32 * 32 * 4 + 64];
    struct gl_texobj *t;
    GLint v[4] = { -7, -7, -7, -7 };
    u32 i, l, k, x, y;
    int bad;
    setup_opts = GL_OPT_EXT_TEST;       /* the S3TC rows pending, as gl-gpu runs them */
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    setup_opts = 0;
    CHECK(gl_has_s3tc() && gl_has_s3names() && gl_caps_core(13) && ci2a && gcia);
    G(GetIntegerv)(GL_NUM_COMPRESSED_TEXTURE_FORMATS, v);
    G(GetIntegerv)(GL_COMPRESSED_TEXTURE_FORMATS, v + 1);
    CHECKF(err() == GL_NO_ERROR && v[0] == 3 && v[1] == GL_COMPRESSED_RGB_S3TC_DXT1_EXT &&
           v[2] == GL_COMPRESSED_RGBA_S3TC_DXT3_EXT && v[3] == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, "%d: %x %x %x", v[0], v[1],
           v[2], v[3]);
    G(BindTexture)(GL_TEXTURE_2D, 11);
    t = C->bound[0];
    /* each format: a 16 x 16 chain to 1 x 1, every level's blocks where the layout puts them */
    for (i = 0; i < 4; i++) {
        for (l = 0; l < 5; l++) {
            u32 w = 16u >> l;
            s3_blocks(d, w, w, fm[i].bytes, i * 8 + l);
            ci2(GL_TEXTURE_2D, (GLint)l, fm[i].f, (GLsizei)w, (GLsizei)w, 0, (GLsizei)((w + 3) / 4 * ((w + 3) / 4) * fm[i].bytes), d);
            CHECKF(err() == GL_NO_ERROR && t->img[l].w == w && t->img[l].hw == fm[i].th && t->img[l].in_bo &&
                   t->img[l].internal == (GLint)fm[i].f && t->img[l].base == fm[i].base, "%x level %u", fm[i].f, l);
            CHECKF(!s3_level_is(t, 0, l, d, w, w, fm[i].bytes), "%x level %u: the blocks", fm[i].f, l);
        }
        CHECK(t->chain_hw == fm[i].th && t->nlvl == 5 && t->w0 == 16);
        CHECK(lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED) == GL_TRUE &&
              lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE) == (GLint)(16 * fm[i].bytes) &&
              lvp(GL_TEXTURE_2D, 4, GL_TEXTURE_COMPRESSED_IMAGE_SIZE) == (GLint)fm[i].bytes &&
              lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == (GLint)fm[i].f &&
              lvp(GL_TEXTURE_2D, 3, GL_TEXTURE_WIDTH) == 2 && lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_RED_SIZE) == 4 &&
              lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_ALPHA_SIZE) == (fm[i].base == GL_BASE_RGB ? 0 : 4) &&
              lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_LUMINANCE_SIZE) == 0 && err() == GL_NO_ERROR);
        /* glGetCompressedTexImage: the level's bytes as given, tightly; level 4 (1 x 1) one block */
        for (l = 0; l < 5; l++) {
            u32 w = 16u >> l, n = (w + 3) / 4 * ((w + 3) / 4) * fm[i].bytes;
            s3_blocks(d, w, w, fm[i].bytes, i * 8 + l);
            memset(out, 0x5a, sizeof out);
            gci(GL_TEXTURE_2D, (GLint)l, out);
            CHECKF(err() == GL_NO_ERROR && !memcmp(out, d, n) && out[n] == 0x5a, "%x level %u read back", fm[i].f, l);
        }
        /* glGetTexImage: the card's decode of each texel (dxtref), level 0 and the 2 x 2 level */
        for (l = 0; l < 5; l += 3) {
            u32 w = 16u >> l;
            s3_blocks(d, w, w, fm[i].bytes, i * 8 + l);
            memset(px, 0x5a, sizeof px);
            G(GetTexImage)(GL_TEXTURE_2D, (GLint)l, GL_RGBA, GL_UNSIGNED_BYTE, px);
            for (y = 0, bad = 0; y < w; y++)
                for (x = 0; x < w; x++) {
                    u8 want[4];
                    dxtref_texel(fm[i].ref, DXTREF_CARD, d, (int)w, (int)x, (int)y, want);
                    if (memcmp(px + (y * w + x) * 4, want, 4)) bad++;
                }
            CHECKF(err() == GL_NO_ERROR && !bad && px[w * w * 4] == 0x5a, "%x level %u glGetTexImage: %d texels", fm[i].f,
                   l, bad);
        }
        /* as luminance: R (6.1.4, Mesa's reading) */
        s3_blocks(d, 16, 16, fm[i].bytes, i * 8);
        G(GetTexImage)(GL_TEXTURE_2D, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, px);
        for (y = 0, bad = 0; y < 16; y++)
            for (x = 0; x < 16; x++) {
                u8 want[4];
                dxtref_texel(fm[i].ref, DXTREF_CARD, d, 16, (int)x, (int)y, want);
                bad += px[y * 16 + x] != want[0];
            }
        CHECKF(err() == GL_NO_ERROR && !bad, "%x as GL_LUMINANCE: %d", fm[i].f, bad);
    }
    /* the TIC entry takes the storage's format (DXT5's, the last) and the texture is complete */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    G(Enable)(GL_TEXTURE_2D);
    draw_tri();
    CHECK(C->unit_on[0] && t->tic >= 0 && tic_words((u32)t->tic)[0] == g3d_tex_fmts[G3D_TF_DXT5].tic0);
    /* sub-images: block (1, 1) of level 0, then the 2 x 2 level whole (its width reached) */
    s3_blocks(d, 16, 16, 16, 24);
    for (k = 0; k < 16; k++) out[k] = (u8)(0xc0 + k);
    cs2(GL_TEXTURE_2D, 0, 4, 4, 4, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, out);
    CHECK(err() == GL_NO_ERROR);
    memcpy(d + (1 * 4 + 1) * 16, out, 16);
    CHECK(!s3_level_is(t, 0, 0, d, 16, 16, 16));
    /* 8 x 4 at (8, 12): blocks (2, 3) and (3, 3) */
    for (k = 0; k < 32; k++) out[k] = (u8)(0x80 + k);
    cs2(GL_TEXTURE_2D, 0, 8, 12, 8, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 32, out);
    CHECK(err() == GL_NO_ERROR);
    memcpy(d + (3 * 4 + 2) * 16, out, 32);
    CHECK(!s3_level_is(t, 0, 0, d, 16, 16, 16));
    s3_blocks(d, 2, 2, 16, 99);
    cs2(GL_TEXTURE_2D, 3, 0, 0, 2, 2, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, d);
    CHECK(err() == GL_NO_ERROR && !s3_level_is(t, 0, 3, d, 2, 2, 16));
    cs2(GL_TEXTURE_2D, 4, 0, 0, 1, 1, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, d);
    CHECK(err() == GL_NO_ERROR && !s3_level_is(t, 0, 4, d, 1, 1, 16));
    /* the sub-image errors: the block rule, the format, the bounds, the size, other dimensionalities */
    cs2(GL_TEXTURE_2D, 0, 2, 0, 4, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, out);
    CHECK(err() == GL_INVALID_OPERATION);   /* xoffset not a multiple of 4 */
    cs2(GL_TEXTURE_2D, 0, 0, 4, 2, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, out);
    CHECK(err() == GL_INVALID_OPERATION);   /* width 2 short of the edge */
    cs2(GL_TEXTURE_2D, 0, 12, 14, 4, 2, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, out);
    CHECK(err() == GL_INVALID_OPERATION);   /* yoffset 14 */
    cs2(GL_TEXTURE_2D, 1, 4, 6, 4, 2, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, out);
    CHECK(err() == GL_INVALID_OPERATION);   /* yoffset 6 */
    cs2(GL_TEXTURE_2D, 1, 4, 4, 4, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, out);
    CHECK(err() == GL_NO_ERROR);            /* level 1's last block */
    cs2(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 16, out);
    CHECK(err() == GL_INVALID_OPERATION);   /* another format than the level's */
    cs2(GL_TEXTURE_2D, 0, 12, 12, 8, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 32, out);
    CHECK(err() == GL_INVALID_VALUE);       /* beyond the level */
    cs2(GL_TEXTURE_2D, 0, -4, 0, 4, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, out);
    CHECK(err() == GL_INVALID_VALUE);
    cs2(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 8, out);
    CHECK(err() == GL_INVALID_VALUE);       /* imageSize */
    cs2(GL_TEXTURE_2D, 5, 0, 0, 4, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, out);
    CHECK(err() == GL_INVALID_OPERATION);   /* level 5: not defined */
    cs2(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_COMPRESSED_RGBA, 16, out);
    CHECK(err() == GL_INVALID_ENUM);
    cs1(GL_TEXTURE_1D, 0, 0, 4, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 8, out);
    CHECK(err() == GL_INVALID_ENUM);        /* the extension: S3TC is 2D only */
    cs3(GL_TEXTURE_3D, 0, 0, 0, 0, 4, 4, 1, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, out);
    CHECK(err() == GL_INVALID_ENUM);
    /* the image errors */
    ci2(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, 16, 1, 256, d);
    CHECK(err() == GL_INVALID_OPERATION);   /* a border */
    ci2(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, 16, 0, 255, d);
    CHECK(err() == GL_INVALID_VALUE);       /* imageSize */
    ci2(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 2, 2, 0, 2, d);
    CHECK(err() == GL_INVALID_VALUE);       /* w * h / 2 for 2 x 2 (UT 436's rule): one block is 8 bytes */
    ci2(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 12, 16, 0, 192, d);
    CHECK(err() == GL_INVALID_VALUE);       /* not a power of two (3.8.1) */
    ci2(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, 16, 2, 256, d);
    CHECK(err() == GL_INVALID_VALUE);
    ci2(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, 8, 0, 128, d);
    CHECK(err() == GL_INVALID_VALUE);       /* a face is square */
    ci2(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA, 16, 16, 0, 256, d);
    CHECK(err() == GL_INVALID_ENUM);
    ci2(GL_TEXTURE_3D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, 16, 0, 256, d);
    CHECK(err() == GL_INVALID_ENUM);
    ci1(GL_TEXTURE_1D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, 0, 64, d);
    CHECK(err() == GL_INVALID_ENUM);
    ci3(GL_TEXTURE_3D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 4, 4, 4, 0, 64, d);
    CHECK(err() == GL_INVALID_ENUM);
    CHECK(t->img[0].internal == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT && t->img[0].w == 16);
    /* glGetCompressedTexImage of an uncompressed level; GL_TEXTURE_COMPRESSED_IMAGE_SIZE of it */
    G(BindTexture)(GL_TEXTURE_2D, 12);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    memset(out, 0x5a, 16);
    gci(GL_TEXTURE_2D, 0, out);
    CHECK(err() == GL_INVALID_OPERATION && out[0] == 0x5a);
    CHECK(lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE) == -7 && err() == GL_INVALID_OPERATION);
    /* a mixed chain: a DXT1 level 0 and an RGBA level 1 (not in the chain): incomplete */
    s3_blocks(d, 4, 4, 8, 1);
    ci2(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 4, 4, 0, 8, d);
    G(TexImage2D)(GL_TEXTURE_2D, 1, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    G(TexImage2D)(GL_TEXTURE_2D, 2, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CHECK(err() == GL_NO_ERROR && !C->bound[0]->img[1].in_bo && !gl_tex_complete(C->bound[0]));
    /* the S3 names (D3): stored as RGB DXT1 and DXT3, answered as given */
    s3_blocks(d, 8, 8, 8, 5);
    ci2(GL_TEXTURE_2D, 0, GL_RGB4_S3TC, 8, 8, 0, 32, d);
    CHECK(err() == GL_NO_ERROR && C->bound[0]->img[0].hw == GL_TH_DXT1_RGB &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGB4_S3TC && !s3_level_is(C->bound[0], 0, 0, d, 8, 8, 8));
    cs2(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 8, d);
    CHECK(err() == GL_INVALID_OPERATION);   /* the format must be the level's as given */
    s3_blocks(d, 8, 8, 16, 6);
    ci2(GL_TEXTURE_2D, 0, GL_RGBA_S3TC, 8, 8, 0, 64, d);
    CHECK(err() == GL_NO_ERROR && C->bound[0]->img[0].hw == GL_TH_DXT3 &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGBA_S3TC);
    /* the ARB names do what the core ones do */
    s3_blocks(d, 8, 8, 8, 7);
    ci2a(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 8, 8, 0, 32, d);
    memset(out, 0x5a, 64);
    gcia(GL_TEXTURE_2D, 0, out);
    CHECK(err() == GL_NO_ERROR && !memcmp(out, d, 32) && out[32] == 0x5a);
    /* a cube map: DXT5 on each face, each face's blocks in its chain */
    G(BindTexture)(GL_TEXTURE_CUBE_MAP_ARB, 13);
    for (k = 0; k < 6; k++)
        for (l = 0; l < 4; l++) {
            u32 w = 8u >> l;
            s3_blocks(d, w, w, 16, k * 4 + l);
            ci2(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + k, (GLint)l, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, (GLsizei)w, (GLsizei)w,
                0, (GLsizei)((w + 3) / 4 * ((w + 3) / 4) * 16), d);
        }
    CHECK(err() == GL_NO_ERROR);
    for (k = 0, bad = 0; k < 6; k++)
        for (l = 0; l < 4; l++) {
            u32 w = 8u >> l;
            s3_blocks(d, w, w, 16, k * 4 + l);
            bad += s3_level_is(C->bound_cube[0], k, l, d, w, w, 16);
            memset(out, 0x5a, 80);
            gci(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + k, (GLint)l, out);
            bad += memcmp(out, d, (w + 3) / 4 * ((w + 3) / 4) * 16) != 0;
        }
    CHECKF(!bad && err() == GL_NO_ERROR && gl_tex_complete(C->bound_cube[0]), "cube: %d", bad);
    /* proxies: recorded compressed, the size not asked of a proxy; one too large zeroed */
    ci2(GL_PROXY_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 64, 32, 0, 64 * 32, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) == 64 &&
          lvp(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED) == GL_TRUE &&
          lvp(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_COMPRESSED_RGBA_S3TC_DXT3_EXT);
    CHECK(lvp(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE) == -7 && err() == GL_INVALID_OPERATION);
    ci2(GL_PROXY_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 8192, 8, 0, 8192 * 8, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) == 0 &&
          lvp(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED) == GL_FALSE);
    ci2(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 16, 16, 0, 128, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, GL_TEXTURE_WIDTH) == 16);
    /* glTexImage2D with an S3TC internal format and no pixels: the level defined in its storage
     * (s3tc_encode has images); D7: 1D, 3D and a border store the base format, uncompressed */
    G(BindTexture)(GL_TEXTURE_2D, 14);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && C->bound[0]->img[0].hw == GL_TH_DXT5 &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED) == GL_TRUE &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE) == 64);
    s3_blocks(d, 8, 8, 16, 3);
    cs2(GL_TEXTURE_2D, 0, 0, 0, 8, 8, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 64, d);
    CHECK(err() == GL_NO_ERROR && !s3_level_is(C->bound[0], 0, 0, d, 8, 8, 16));
    for (k = 0; k < 64; k++) px[k] = (u8)(k * 29u + 3u);
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gl_dxt_encode_row(GL_TH_DXT5, px, 16, 4, 4, d);     /* block (0, 0) encoded, the others kept */
    CHECK(err() == GL_NO_ERROR && !s3_level_is(C->bound[0], 0, 0, d, 8, 8, 16));
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 4, 4, 1, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && C->bound[0]->img[0].hw == GL_TH_RGBX8 &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGB && lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED) == GL_FALSE);
    G(TexImage1D)(GL_TEXTURE_1D, 0, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CHECK(err() == GL_NO_ERROR && lvp(GL_TEXTURE_1D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGBA &&
          C->bound_1d[0]->img[0].hw == GL_TH_RGBA8);
    ((gl_pfn_TexImage3D)gl_ext_table[GL_X_TexImage3D])(GL_TEXTURE_3D, 0, GL_RGB4_S3TC, 4, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_TEXTURE_3D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGB &&
          lvp(GL_TEXTURE_3D, 0, GL_TEXTURE_COMPRESSED) == GL_FALSE);
    /* the generic RGBA format is DXT5 (D2; s3tc_encode has the others) */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CHECK(err() == GL_NO_ERROR && lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT &&
          C->bound[0]->img[0].hw == GL_TH_DXT5);
    /* a list: the compiled image defines the level when it runs */
    s3_blocks(d, 4, 4, 8, 9);
    G(BindTexture)(GL_TEXTURE_2D, 15);
    G(NewList)(5, GL_COMPILE);
    ci2(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 4, 4, 0, 8, d);
    G(EndList)();
    CHECK(err() == GL_NO_ERROR && !C->bound[0]->img[0].w);
    memset(d, 0, 8);                        /* the list keeps its own copy */
    G(CallList)(5);
    CHECK(err() == GL_NO_ERROR && C->bound[0]->img[0].hw == GL_TH_DXT1_RGB);
    s3_blocks(d, 4, 4, 8, 9);
    CHECK(!s3_level_is(C->bound[0], 0, 0, d, 4, 4, 8));
    G(DeleteLists)(5, 1);
    CHECK(F.bad_blits == 0 && err() == GL_NO_ERROR);
    teardown();
}

/* Images into S3TC levels (docs/history/plans/s3tc-plan.md WP3; 3.8.1, 3.8.2,
 * GL_EXT_texture_compression_s3tc, GL_S3_s3tc) over the fake: each level's
 * blocks are what gl_dxt_encode_row makes of the image as the pixel core
 * gives it (RGBA, RGB, BGRA, luminance and packed client images, the
 * unpack state, a pixel transfer), chains to 1 x 1, the S3 names and the
 * generic formats (D2), sub-images under the extension's block rule and
 * its errors, glCopyTexImage2D and glCopyTexSubImage2D from the colour
 * buffer at 32 and 16 bpp (a rectangle partly outside the drawable), a
 * list, the statistics */
static u8 enc_src[64 * 64 * 4], enc_want[64 * 64], enc_rgba[64 * 64 * 4];

/* the blocks gl/'s encoder makes of a w x h RGBA image (rows `stride` bytes apart) */
static void enc_blocks(u32 th, const u8 *rgba, u32 stride, u32 w, u32 h, u8 *out)
{
    u32 y, nbx = (w + 3) / 4;
    for (y = 0; y < h; y += 4) {
        gl_dxt_encode_row(th, rgba + y * stride, stride, w, h - y < 4 ? h - y : 4, out);
        out += nbx * gl_th_bytes(th);
    }
}

/* a w x h test image of RGBA bytes: gradients, a few flat and two-colour blocks, alpha steps */
static void enc_image(u8 *img, u32 w, u32 h, u32 seed)
{
    u32 x, y;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            u8 *p = img + (y * w + x) * 4;
            u32 v = x * 37u + y * 11u + seed * 101u;
            p[0] = (u8)(x * 255 / (w > 1 ? w - 1 : 1));
            p[1] = (u8)((y * 7 + seed * 13) & 255);
            p[2] = (u8)((v ^ (v >> 3)) & 255);
            p[3] = (u8)((x + y) & 1 ? 255 : (x * 16 + y * 3) & 255);
            if (((x >> 2) + (y >> 2)) % 5 == 0) p[0] = p[1] = p[2] = (u8)(seed * 40);
        }
}

/* level l of face fc of t holds the blocks gl/'s encoder makes of `rgba` */
static int enc_level_is(struct gl_texobj *t, u32 fc, u32 l, const u8 *rgba, u32 stride, u32 w, u32 h)
{
    u32 th = t->img[l].hw;
    enc_blocks(th, rgba, stride, w, h, enc_want);
    return s3_level_is(t, fc, l, enc_want, w, h, gl_th_bytes(th));
}

static void s3tc_encode(void)
{
    static const struct { GLint f; u32 th; GLenum answer; } fm[9] = {
        { GL_COMPRESSED_RGB_S3TC_DXT1_EXT, GL_TH_DXT1_RGB, GL_COMPRESSED_RGB_S3TC_DXT1_EXT },
        { GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, GL_TH_DXT1, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT },
        { GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, GL_TH_DXT3, GL_COMPRESSED_RGBA_S3TC_DXT3_EXT },
        { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_TH_DXT5, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT },
        { GL_RGB_S3TC, GL_TH_DXT1_RGB, GL_RGB_S3TC },
        { GL_RGB4_S3TC, GL_TH_DXT1_RGB, GL_RGB4_S3TC },
        { GL_RGBA_S3TC, GL_TH_DXT3, GL_RGBA_S3TC },
        { GL_RGBA4_S3TC, GL_TH_DXT3, GL_RGBA4_S3TC },
        { GL_COMPRESSED_RGBA, GL_TH_DXT5, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT },
    };
    gl_pfn_GetCompressedTexImage gci = (gl_pfn_GetCompressedTexImage)gl_ext_table[GL_X_GetCompressedTexImage];
    static u8 cl[64 * 64 * 4], out[64 * 64];
    struct gl_texobj *t;
    u32 i, l, x, y, kt, tt;
    int bpp;
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    setup_opts = 0;
    G(BindTexture)(GL_TEXTURE_2D, 21);
    t = C->bound[0];
    /* the review's L3: Deus Ex's w * h / 2 for a 2 x 2 DXT1 level stays GL_INVALID_VALUE, its line names the size */
    ((gl_pfn_CompressedTexImage2D)gl_ext_table[GL_X_CompressedTexImage2D])(GL_TEXTURE_2D, 1,
                                                                           GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 2, 2, 0, 2, cl);
    CHECKF(err() == GL_INVALID_VALUE && strstr(F.last_line, "imageSize 2") && strstr(F.last_line, "takes 8 bytes"),
           "logged: %s", F.last_line);
    kt = C->stat.tc_kt;
    tt = C->stat.tc_t;
    /* each format from RGBA bytes: a 16 x 8 chain to 1 x 1 */
    for (i = 0; i < 9; i++) {
        for (l = 0; l < 5; l++) {
            u32 w = 16u >> l, h = 8u >> l ? 8u >> l : 1u;
            enc_image(enc_src, w, h, i * 8 + l);
            G(TexImage2D)(GL_TEXTURE_2D, (GLint)l, fm[i].f, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_src);
            CHECKF(err() == GL_NO_ERROR && t->img[l].hw == fm[i].th && t->img[l].in_bo, "%x level %u", fm[i].f, l);
            CHECKF(!enc_level_is(t, 0, l, enc_src, w * 4, w, h), "%x level %u: the blocks", fm[i].f, l);
        }
        CHECKF(lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == (GLint)fm[i].answer &&
               lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED) == GL_TRUE &&
               lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE) == (GLint)(8 * gl_th_bytes(fm[i].th)) &&
               gl_tex_complete(t) && err() == GL_NO_ERROR, "%x: the level's parameters", fm[i].f);
        /* glGetCompressedTexImage gives the encoder's blocks */
        enc_image(enc_src, 16, 8, i * 8);
        enc_blocks(fm[i].th, enc_src, 64, 16, 8, enc_want);
        memset(out, 0x5a, sizeof out);
        gci(GL_TEXTURE_2D, 0, out);
        CHECKF(err() == GL_NO_ERROR && !memcmp(out, enc_want, 8 * gl_th_bytes(fm[i].th)), "%x read back", fm[i].f);
    }
    /* 9 x (128 + 32 + 8 + 2 + 1) texels counted */
    CHECKF((C->stat.tc_kt - kt) * 1024 + C->stat.tc_t - tt == 9 * 171, "%u K + %u", C->stat.tc_kt - kt,
           C->stat.tc_t);
    /* the generic formats: RGB and RGBA compressed (D2), the others not; 1D, 3D, a border not */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_src);
    CHECK(err() == GL_NO_ERROR && t->img[0].hw == GL_TH_DXT1_RGB &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_COMPRESSED_RGB_S3TC_DXT1_EXT &&
          !enc_level_is(t, 0, 0, enc_src, 32, 8, 8));
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_LUMINANCE_ALPHA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_src);
    CHECK(err() == GL_NO_ERROR && t->img[0].hw == GL_TH_LA8 &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_LUMINANCE_ALPHA &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED) == GL_FALSE);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA, 6, 6, 1, GL_RGBA, GL_UNSIGNED_BYTE, enc_src);
    CHECK(err() == GL_NO_ERROR && t->img[0].hw == GL_TH_RGBA8 && lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGBA);
    G(TexImage1D)(GL_TEXTURE_1D, 0, GL_COMPRESSED_RGB, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_src);
    CHECK(err() == GL_NO_ERROR && lvp(GL_TEXTURE_1D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGB &&
          C->bound_1d[0]->img[0].hw == GL_TH_RGBX8);
    G(TexImage2D)(GL_PROXY_TEXTURE_2D, 0, GL_COMPRESSED_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT &&
          lvp(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED) == GL_TRUE);
    /* client formats and types through the pixel core: RGB, BGRA, luminance, 5_6_5, with a row length,
     * skips and an alignment of 1, and a red scale (the transfer) */
    enc_image(enc_src, 8, 8, 3);
    for (i = 0; i < 64; i++) {      /* RGB at alignment 1, row length 9, skip 1 pixel and 1 row */
        u32 px = i % 8, py = i / 8;
        u8 *o = cl + ((py + 1) * 9 + px + 1) * 3;
        memcpy(o, enc_src + i * 4, 3);
    }
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
    G(PixelStorei)(GL_UNPACK_ROW_LENGTH, 9);
    G(PixelStorei)(GL_UNPACK_SKIP_PIXELS, 1);
    G(PixelStorei)(GL_UNPACK_SKIP_ROWS, 1);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 8, 8, 0, GL_RGB, GL_UNSIGNED_BYTE, cl);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 4);
    G(PixelStorei)(GL_UNPACK_ROW_LENGTH, 0);
    G(PixelStorei)(GL_UNPACK_SKIP_PIXELS, 0);
    G(PixelStorei)(GL_UNPACK_SKIP_ROWS, 0);
    for (i = 0; i < 64; i++) {
        memcpy(enc_rgba + i * 4, enc_src + i * 4, 3);
        enc_rgba[i * 4 + 3] = 255;
    }
    CHECK(err() == GL_NO_ERROR && !enc_level_is(t, 0, 0, enc_rgba, 32, 8, 8));
    for (i = 0; i < 64; i++) {      /* BGRA */
        cl[i * 4] = enc_src[i * 4 + 2]; cl[i * 4 + 1] = enc_src[i * 4 + 1];
        cl[i * 4 + 2] = enc_src[i * 4]; cl[i * 4 + 3] = enc_src[i * 4 + 3];
    }
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 8, 8, 0, GL_BGRA_EXT, GL_UNSIGNED_BYTE, cl);
    CHECK(err() == GL_NO_ERROR && !enc_level_is(t, 0, 0, enc_src, 32, 8, 8));
    for (i = 0; i < 64; i++) {      /* luminance */
        cl[i] = enc_src[i * 4];
        enc_rgba[i * 4] = enc_rgba[i * 4 + 1] = enc_rgba[i * 4 + 2] = cl[i];
        enc_rgba[i * 4 + 3] = 255;
    }
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 8, 8, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, cl);
    CHECK(err() == GL_NO_ERROR && !enc_level_is(t, 0, 0, enc_rgba, 32, 8, 8));
    for (i = 0; i < 64; i++) {      /* 5_6_5: each field to 8 bits by c / (2^N - 1), rounded */
        u32 r = enc_src[i * 4] >> 3, g = enc_src[i * 4 + 1] >> 2, b = enc_src[i * 4 + 2] >> 3, v = r << 11 | g << 5 | b;
        cl[i * 2] = (u8)v;
        cl[i * 2 + 1] = (u8)(v >> 8);
        enc_rgba[i * 4] = (u8)((r * 255 * 2 + 31) / 62);
        enc_rgba[i * 4 + 1] = (u8)((g * 255 * 2 + 63) / 126);
        enc_rgba[i * 4 + 2] = (u8)((b * 255 * 2 + 31) / 62);
        enc_rgba[i * 4 + 3] = 255;
    }
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 8, 8, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, cl);
    CHECK(err() == GL_NO_ERROR && !enc_level_is(t, 0, 0, enc_rgba, 32, 8, 8));
    G(PixelTransferf)(GL_RED_SCALE, 0.5f);
    for (i = 0; i < 64; i++) {
        memcpy(enc_rgba + i * 4, enc_src + i * 4, 4);
        enc_rgba[i * 4] = gl_ubyte((GLfloat)enc_src[i * 4] / 255.0f * 0.5f);
    }
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_src);
    G(PixelTransferf)(GL_RED_SCALE, 1.0f);
    CHECK(err() == GL_NO_ERROR && !enc_level_is(t, 0, 0, enc_rgba, 32, 8, 8));
    /* sub-images: the block rule's errors (nothing written), whole blocks at block offsets, a
     * rectangle at (0, 0) of any size, the 2 x 2 level by its edge */
    enc_image(enc_src, 16, 16, 5);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_src);
    G(TexImage2D)(GL_TEXTURE_2D, 3, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_src);
    CHECK(err() == GL_NO_ERROR);
    enc_image(cl, 16, 16, 6);
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 1, 1, 3, 3, GL_RGBA, GL_UNSIGNED_BYTE, cl);
    CHECK(err() == GL_INVALID_OPERATION);       /* L1: offsets of 1 */
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 4, 0, 3, 4, GL_RGBA, GL_UNSIGNED_BYTE, cl);
    CHECK(err() == GL_INVALID_OPERATION);       /* a width of 3 short of the edge, off (0, 0) */
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 4, 4, 6, GL_RGBA, GL_UNSIGNED_BYTE, cl);
    CHECK(err() == GL_INVALID_OPERATION);       /* a height of 6 */
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 2, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, cl);
    CHECK(err() == GL_INVALID_OPERATION);       /* yoffset 2 */
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 12, 12, 8, 4, GL_RGBA, GL_UNSIGNED_BYTE, cl);
    CHECK(err() == GL_INVALID_VALUE);           /* beyond the level: the bounds first */
    CHECK(!enc_level_is(t, 0, 0, enc_src, 64, 16, 16));
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 4, 8, 8, 4, GL_RGBA, GL_UNSIGNED_BYTE, cl);
    CHECK(err() == GL_NO_ERROR);
    for (y = 0; y < 4; y++) memcpy(enc_src + ((8 + y) * 16 + 4) * 4, cl + y * 8 * 4, 8 * 4);
    CHECK(!enc_level_is(t, 0, 0, enc_src, 64, 16, 16));
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 12, 0, 4, 16, GL_RGBA, GL_UNSIGNED_BYTE, cl);
    CHECK(err() == GL_NO_ERROR);
    for (y = 0; y < 16; y++) memcpy(enc_src + (y * 16 + 12) * 4, cl + y * 4 * 4, 4 * 4);
    CHECK(!enc_level_is(t, 0, 0, enc_src, 64, 16, 16));
    /* (0, 0) 3 x 5: allowed (both offsets 0); blocks (0, 0) and (0, 1) from the rectangle alone */
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, 3, 5, GL_RGBA, GL_UNSIGNED_BYTE, cl);
    CHECK(err() == GL_NO_ERROR);
    G(Finish)();
    {
        u8 b[16];
        gl_dxt_encode_row(GL_TH_DXT5, cl, 12, 3, 4, b);
        CHECK(!memcmp(s3_stored(t, 0, 0, 0, 0), b, 16));
        gl_dxt_encode_row(GL_TH_DXT5, cl + 4 * 12, 12, 3, 1, b);
        CHECK(!memcmp(s3_stored(t, 0, 0, 0, 1), b, 16));
        enc_blocks(GL_TH_DXT5, enc_src, 64, 16, 16, enc_want);   /* the others kept */
        CHECK(!memcmp(s3_stored(t, 0, 0, 1, 0), enc_want + 16, 16) && !memcmp(s3_stored(t, 0, 0, 1, 1), enc_want + 5 * 16, 16));
    }
    G(TexSubImage2D)(GL_TEXTURE_2D, 3, 0, 0, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, cl);
    CHECK(err() == GL_NO_ERROR && !enc_level_is(t, 0, 3, cl, 8, 2, 2));
    G(TexSubImage2D)(GL_TEXTURE_2D, 3, 0, 1, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE, cl);
    CHECK(err() == GL_INVALID_OPERATION);       /* the 2 x 2 level's row 1: yoffset 1 */
    /* a list: glTexImage2D's image unpacked at compile time, encoded when the list runs */
    enc_image(enc_src, 8, 8, 9);
    G(NewList)(6, GL_COMPILE);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGB4_S3TC, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, enc_src);
    G(EndList)();
    memcpy(cl, enc_src, 8 * 8 * 4);
    memset(enc_src, 0, 8 * 8 * 4);
    G(CallList)(6);
    G(DeleteLists)(6, 1);
    CHECK(err() == GL_NO_ERROR && t->img[0].hw == GL_TH_DXT1_RGB && !enc_level_is(t, 0, 0, cl, 32, 8, 8));
    /* cube faces */
    G(BindTexture)(GL_TEXTURE_CUBE_MAP_ARB, 22);
    for (i = 0; i < 6; i++) {
        enc_image(enc_src, 8, 8, 30 + i);
        G(TexImage2D)(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + i, 0, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 8, 8, 0, GL_RGBA,
                      GL_UNSIGNED_BYTE, enc_src);
    }
    for (i = 0, x = 0; i < 6; i++) {
        enc_image(enc_src, 8, 8, 30 + i);
        x += enc_level_is(C->bound_cube[0], i, 0, enc_src, 32, 8, 8);
    }
    CHECKF(err() == GL_NO_ERROR && !x, "cube faces: %u", x);
    CHECK(F.bad_blits == 0);
    teardown();
    /* copies from the colour buffer at 32 and 16 bpp: glCopyTexImage2D, glCopyTexSubImage2D at a block
     * offset, a rectangle partly left of and below the drawable (its pixels there 0), the block rule */
    for (bpp = 4; bpp >= 2; bpp -= 2) {
        setup_opts = GL_OPT_EXT_TEST;
        CHECK(setup(64, 48, bpp == 4 ? GL_DRV_COLOR_BGRA8 : GL_DRV_COLOR_B5G6R5, 24, bpp == 4 ? 8 : 0) == 0);
        setup_opts = 0;
        G(Clear)(GL_COLOR_BUFFER_BIT);
        G(Finish)();
        paint();
        G(BindTexture)(GL_TEXTURE_2D, 23);
        t = C->bound[0];
        for (i = 0; i < 4; i++) {
            G(CopyTexImage2D)(GL_TEXTURE_2D, 0, (GLenum)fm[i].f, 5, 3, 16, 8, 0);
            CHECKF(err() == GL_NO_ERROR && t->img[0].hw == fm[i].th, "%d bpp %x", bpp * 8, fm[i].f);
            for (y = 0; y < 8; y++)
                for (x = 0; x < 16; x++) colour((int)(5 + x), (int)(3 + y), enc_rgba + (y * 16 + x) * 4, bpp);
            G(Finish)();
            CHECKF(!enc_level_is(t, 0, 0, enc_rgba, 64, 16, 8), "%d bpp %x: the copy's blocks", bpp * 8, fm[i].f);
        }
        G(CopyTexSubImage2D)(GL_TEXTURE_2D, 0, 8, 4, 30, 20, 4, 4);
        CHECK(err() == GL_NO_ERROR);
        for (y = 0; y < 4; y++)
            for (x = 0; x < 4; x++) colour((int)(30 + x), (int)(20 + y), enc_rgba + ((4 + y) * 16 + 8 + x) * 4, bpp);
        G(Finish)();
        CHECK(!enc_level_is(t, 0, 0, enc_rgba, 64, 16, 8));
        G(CopyTexSubImage2D)(GL_TEXTURE_2D, 0, 4, 2, 0, 0, 4, 4);
        CHECK(err() == GL_INVALID_OPERATION);
        G(CopyTexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, -2, -1, 8, 8);     /* partly outside: 0 there */
        CHECK(err() == GL_NO_ERROR);
        for (y = 0; y < 8; y++)
            for (x = 0; x < 8; x++) {
                u8 *p = enc_rgba + (y * 16 + x) * 4;
                if (x < 2 || y < 1) memset(p, 0, 4);
                else colour((int)x - 2, (int)y - 1, p, bpp);
            }
        G(Finish)();
        CHECK(!enc_level_is(t, 0, 0, enc_rgba, 64, 16, 8));
        CHECK(F.bad_blits == 0 && err() == GL_NO_ERROR);
        teardown();
    }
}

/* ------------------------------------------------------------ GL 1.4's mipmap generation (WP6) */

/* the card's rounding of a mean of quarters (docs/hw/2d.md "Stretched
 * blits"), as the fake models it */
static u32 gm_card(u32 s4)
{
    u32 k = s4 >> 2;
    if ((s4 & 3u) == 2u) return (k & 15u) == 15u && k < 127u ? k + 1u : k;
    return (s4 + 1u) >> 2;
}

/* level l + 1 of a model chain of b bytes a texel from level l (w x h), by
 * the CPU's rounding (gl/genmip.c reduce) or the 2D engine's (card); the
 * X byte of RGBX8 0 on the engine */
static void gm_reduce(const u8 *s, u32 w, u32 h, u8 *o, u32 b, int card, int rgbx)
{
    u32 dw = w > 1 ? w / 2 : 1, dh = h > 1 ? h / 2 : 1, fx = w / dw, fy = h / dh, x, y, k, i, j;
    for (y = 0; y < dh; y++)
        for (x = 0; x < dw; x++)
            for (k = 0; k < b; k++) {
                u32 sum = 0, n = fx * fy;
                for (j = 0; j < fy; j++)
                    for (i = 0; i < fx; i++) sum += s[((y * fy + j) * w + x * fx + i) * b + k];
                if (card && rgbx && k == 3) o[(y * dw + x) * b + k] = 0;
                else if (card) o[(y * dw + x) * b + k] = (u8)gm_card(sum * (4u / n));
                else o[(y * dw + x) * b + k] = (u8)((sum + n / 2u) / n);
            }
}

/* every stored texel of levels 1 .. of t (w x h at level 0, b bytes) equal to the model's chain from m0 */
static u32 gm_chain_is(struct gl_texobj *t, const u8 *m0, u32 w, u32 h, u32 b, int card, int rgbx)
{
    static u8 ma[64 * 64 * 4], mb[64 * 64 * 4];
    u8 *s = ma, *o = mb, *tmp;
    u32 l, x, y, bad = 0, lw = w, lh = h;
    memcpy(ma, m0, w * h * b);
    for (l = 1; lw > 1 || lh > 1; l++) {
        gm_reduce(s, lw, lh, o, b, card, rgbx);
        lw = lw > 1 ? lw / 2 : 1;
        lh = lh > 1 ? lh / 2 : 1;
        if (t->img[l].w != lw || t->img[l].h != lh || !t->img[l].in_bo || t->img[l].hw != t->img[0].hw) bad++;
        else
            for (y = 0; y < lh; y++)
                for (x = 0; x < lw; x++) {
                    const u8 *p = stored(t, l, x, y);
                    if (!p || memcmp(p, o + (y * lw + x) * b, b)) bad++;
                }
        tmp = s;
        s = o;
        o = tmp;
    }
    return bad;
}

static void genmip(void)
{
    static const struct { GLint internal; GLenum fmt; u32 th, nc, b; int gpu; } fm[6] = {
        { GL_RGBA8, GL_RGBA, GL_TH_RGBA8, 4, 4, 1 }, { GL_RGB8, GL_RGB, GL_TH_RGBX8, 3, 4, 1 },
        { GL_LUMINANCE8, GL_LUMINANCE, GL_TH_L8, 1, 1, 1 }, { GL_ALPHA8, GL_ALPHA, GL_TH_A8, 1, 1, 1 },
        { GL_INTENSITY8, GL_LUMINANCE, GL_TH_I8, 1, 1, 1 }, { GL_LUMINANCE8_ALPHA8, GL_LUMINANCE_ALPHA, GL_TH_LA8, 2, 2, 0 },
    };
    static u8 src[32 * 32 * 4], m0[32 * 32 * 4];
    struct gl_texobj *t;
    u32 i, f, path, n0, b0, r0, c0, x;
    setup_opts = GL_OPT_EXT_TEST;       /* GL_SGIS_generate_mipmap's row is pending */
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK(gl_has_genmip());
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
    G(BindTexture)(GL_TEXTURE_2D, 40);
    t = C->bound[0];
    /* each storage on both paths: the levels the model's chain from the
     * stored level 0, by the engine's rounding or the CPU's */
    for (f = 0; f < 6; f++)
        for (path = 0; path < 2; path++) {
            u32 rgbx = fm[f].th == GL_TH_RGBX8;
            for (i = 0; i < 32 * 32 * fm[f].nc; i++) src[i] = (u8)(i * 2654435761u >> 24);
            gl_genmip_path = path;
            G(TexParameteri)(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
            n0 = F.bilinear;
            c0 = C->stat.gm_cpu;
            r0 = C->stat.gm_rb;
            G(TexImage2D)(GL_TEXTURE_2D, 0, fm[f].internal, 32, 32, 0, fm[f].fmt, GL_UNSIGNED_BYTE, src);
            G(Finish)();
            CHECKF(err() == GL_NO_ERROR && t->img[0].hw == fm[f].th, "%x", fm[f].internal);
            for (i = 0; i < 32 * 32; i++) memcpy(m0 + i * fm[f].b, stored(t, 0, i % 32, i / 32), fm[f].b);
            CHECKF(!gm_chain_is(t, m0, 32, 32, fm[f].b, fm[f].gpu && !path, (int)rgbx), "%x path %u", fm[f].internal,
                   path);
            /* the engine's 5 blits, or one CPU chain from the client's image (no read-back) */
            CHECKF(F.bilinear - n0 == (fm[f].gpu && !path ? 5u : 0u) &&
                       C->stat.gm_cpu - c0 == (fm[f].gpu && !path ? 0u : 1u) && C->stat.gm_rb == r0,
                   "%x path %u: %u blits, %u CPU chains", fm[f].internal, path, F.bilinear - n0, C->stat.gm_cpu - c0);
            /* a sub-image of the base level: the chain again (the CPU's after a read-back) */
            for (i = 0; i < 8 * 4 * fm[f].nc; i++) src[i] = (u8)(i * 40503u >> 7);
            n0 = F.bilinear;
            G(TexSubImage2D)(GL_TEXTURE_2D, 0, 6, 9, 8, 4, fm[f].fmt, GL_UNSIGNED_BYTE, src);
            G(Finish)();
            for (i = 0; i < 32 * 32; i++) memcpy(m0 + i * fm[f].b, stored(t, 0, i % 32, i / 32), fm[f].b);
            CHECKF(!gm_chain_is(t, m0, 32, 32, fm[f].b, fm[f].gpu && !path, (int)rgbx), "%x path %u: the sub-image",
                   fm[f].internal, path);
            CHECKF(F.bilinear - n0 == (fm[f].gpu && !path ? 5u : 0u) &&
                       C->stat.gm_rb - r0 == (fm[f].gpu && !path ? 0u : 1u),
                   "%x path %u: the sub-image's blits and read-back", fm[f].internal, path);
        }
    gl_genmip_path = 0;
    CHECK(F.bad_blits == 0);
    /* the triggers: a sub-image of level 1 generates nothing; the flag off
     * nothing; an image without pixels defines the levels only */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
    G(Finish)();
    n0 = F.bilinear;
    G(TexSubImage2D)(GL_TEXTURE_2D, 1, 0, 0, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, src);
    G(Finish)();
    CHECK(F.bilinear == n0 && err() == GL_NO_ERROR);
    G(TexParameteri)(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_FALSE);
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, src);
    G(Finish)();
    CHECK(F.bilinear == n0);
    G(BindTexture)(GL_TEXTURE_2D, 41);
    t = C->bound[0];
    G(TexParameteri)(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    b0 = C->stat.gm_gpu + C->stat.gm_cpu;
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGB8, 16, 8, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
    G(Finish)();
    CHECK(F.bilinear == n0 && C->stat.gm_gpu + C->stat.gm_cpu == b0 && t->img[4].w == 1 && t->img[4].h == 1 &&
          t->img[4].in_bo && t->img[4].internal == GL_RGB8 && t->img[3].w == 2 && t->img[5].w == 0 && gl_tex_complete(t));
    /* the copies: glCopyTexSubImage2D and glCopyTexImage2D of the base level */
    paint();
    G(CopyTexSubImage2D)(GL_TEXTURE_2D, 0, 2, 1, 3, 4, 10, 6);
    G(Finish)();
    CHECK(F.bilinear - n0 == 4u && err() == GL_NO_ERROR);
    for (i = 0; i < 16 * 8; i++) memcpy(m0 + i * 4, stored(t, 0, i % 16, i / 16), 4);
    CHECK(!gm_chain_is(t, m0, 16, 8, 4, 1, 1));
    G(CopyTexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, 0, 0, 32, 32, 0);
    G(Finish)();
    CHECK(F.bilinear - n0 == 9u && err() == GL_NO_ERROR);
    for (i = 0; i < 32 * 32; i++) memcpy(m0 + i * 4, stored(t, 0, i % 32, i / 32), 4);
    CHECK(!gm_chain_is(t, m0, 32, 32, 4, 1, 0));
    /* base and maximum level: levels 2 and 3 from level 1 */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 1);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 3);
    n0 = F.bilinear;
    G(TexImage2D)(GL_TEXTURE_2D, 1, GL_RGBA8, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
    G(Finish)();
    CHECK(F.bilinear - n0 == 2u && err() == GL_NO_ERROR);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 1);
    G(TexSubImage2D)(GL_TEXTURE_2D, 1, 0, 0, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, src);
    G(Finish)();
    CHECK(F.bilinear - n0 == 2u);
    /* a proxy: nothing */
    G(TexImage2D)(GL_PROXY_TEXTURE_2D, 0, GL_RGBA8, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(C->proxy[1][0].w == 64 && C->proxy[1][1].w == 0 && F.bilinear - n0 == 2u);
    /* a cube map's face: its own chain (+Y) */
    G(BindTexture)(GL_TEXTURE_CUBE_MAP, 42);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_GENERATE_MIPMAP, GL_TRUE);
    G(TexImage2D)(GL_TEXTURE_CUBE_MAP_POSITIVE_Y, 0, GL_RGBA8, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
    G(Finish)();
    t = C->bound_cube[0];
    CHECK(gl_tex_image_of(t, 2, 4)->w == 1 && gl_tex_image_of(t, 2, 4)->in_bo && gl_tex_image_of(t, 0, 1)->w == 0 &&
          gl_tex_image_of(t, 3, 1)->w == 0 && F.bilinear - n0 == 6u);
    /* 3D: on the CPU, 2 x 2 x 2, from the client's image */
    c0 = C->stat.gm_cpu;
    r0 = C->stat.gm_rb;
    G(BindTexture)(GL_TEXTURE_3D, 43);
    G(TexParameteri)(GL_TEXTURE_3D, GL_GENERATE_MIPMAP, GL_TRUE);
    for (i = 0; i < 4 * 4 * 2 * 4; i++) src[i] = (u8)(i * 7);
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA8, 4, 4, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
    G(Finish)();
    t = C->bound_3d[0];
    CHECK(C->stat.gm_cpu - c0 == 1u && C->stat.gm_rb == r0 && t->img[1].w == 2 && t->img[1].d == 1 && t->img[2].w == 1 &&
          gl_tex_complete(t) && err() == GL_NO_ERROR);
    {
        /* level 1 texel (1, 0): the mean of x 2..3, y 0..1, z 0..1 */
        u32 k, sum[4] = { 0, 0, 0, 0 }, xx, yy, zz;
        GLubyte got[2 * 2 * 4];
        G(GetTexImage)(GL_TEXTURE_3D, 1, GL_RGBA, GL_UNSIGNED_BYTE, got);
        for (zz = 0; zz < 2; zz++)
            for (yy = 0; yy < 2; yy++)
                for (xx = 2; xx < 4; xx++)
                    for (k = 0; k < 4; k++) sum[k] += src[((zz * 4 + yy) * 4 + xx) * 4 + k];
        for (k = 0, x = 0; k < 4; k++) x += got[4 + k] != (sum[k] + 4) / 8;
        CHECK(x == 0);
    }
    /* S3TC from the client's blocks: no read-back; a block replaced: a read-back */
    {
        static u8 blocks[8 * 8 * 8];
        for (i = 0; i < sizeof blocks; i++) blocks[i] = (u8)(i * 13 + 5);
        G(BindTexture)(GL_TEXTURE_2D, 44);
        t = C->bound[0];
        G(TexParameteri)(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
        c0 = C->stat.gm_cpu;
        r0 = C->stat.gm_rb;
        X(CompressedTexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 32, 32, 0, 512, blocks);
        G(Finish)();
        CHECK(C->stat.gm_cpu - c0 == 1u && C->stat.gm_rb == r0 && t->img[5].w == 1 && t->img[5].hw == GL_TH_DXT1_RGB &&
              t->img[5].internal == GL_COMPRESSED_RGB_S3TC_DXT1_EXT && gl_tex_complete(t) && err() == GL_NO_ERROR);
        X(CompressedTexSubImage2D)(GL_TEXTURE_2D, 0, 4, 4, 4, 4, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 8, blocks);
        G(Finish)();
        CHECK(C->stat.gm_cpu - c0 == 2u && C->stat.gm_rb - r0 == 1u && err() == GL_NO_ERROR);
    }
    /* the hint: kept, answered, in GL_HINT_BIT */
    {
        GLint h = 0;
        G(Hint)(GL_GENERATE_MIPMAP_HINT, GL_NICEST);
        G(GetIntegerv)(GL_GENERATE_MIPMAP_HINT, &h);
        CHECK(h == GL_NICEST && C->st.hint_genmip == GL_NICEST && err() == GL_NO_ERROR);
        G(Hint)(GL_GENERATE_MIPMAP_HINT, GL_ZERO);
        CHECK(err() == GL_INVALID_ENUM && C->st.hint_genmip == GL_NICEST);
    }
    CHECK(F.bad_blits == 0);
    teardown();
    setup_opts = 0;
    /* without the row and below 1.4: neither the parameter nor the hint */
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    if (!gl_has_genmip()) {
        G(TexParameteri)(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
        CHECK(err() == GL_INVALID_ENUM && C->bound[0]->gen_mipmap == GL_FALSE);
        G(Hint)(GL_GENERATE_MIPMAP_HINT, GL_NICEST);
        CHECK(err() == GL_INVALID_ENUM);
    }
    teardown();
}

/* GL 1.4's mipmap generation over a sub-image's footprint (gl/genmip.c
 * cpu_rect): the same commands into two textures, A keeping what its
 * chains on the CPU made (gl_genmip_fp_min 0) and B making the whole chain
 * always (~0); after each command every level of every face of A byte for
 * byte B's. LA8, RGBA8 on the CPU's path, 3D RGBA8 and LA8, each S3TC
 * storage, bordered images, cube faces; sub-images (S3TC ones encoded, at
 * the origin of any size, and given as blocks), copies, a base level
 * from glCompressedTexImage2D; odd offsets and sizes, edges, single
 * texels, non-square, 1 x N and N x 1 levels, 1 x 1 x N 3D; each with no
 * level kept, the 1-texel ones, those of 16 texels or fewer, of 1024 or
 * fewer; the footprint taken where it is small, the whole chain where it
 * is not and after what drops or outdates a face's record (a sub-image and
 * an image of a level below, the flag off, another storage given without
 * pixels while the flag is off, the base and maximum levels). */
enum { GM_IMAGE, GM_SUB, GM_SUB0, GM_BLOCKS, GM_CIMG, GM_SUB1, GM_IMAGE1, GM_REDEF, GM_OFF, GM_ON, GM_MAX, GM_BASE,
       GM_COPY };

struct gm_case {
    GLint internal, alt;            /* the format, and the one GM_REDEF gives */
    GLenum fmt;
    u32 three, tc, cpu, border, cube;
};

/* texel (block) (x, y, z) of level l of face fc of t, as stored */
static const u8 *gm_at(struct gl_texobj *t, u32 fc, u32 l, u32 x, u32 y, u32 z)
{
    const struct g3d_tex_fmt *f = gl_tex_fmt(gl_tex_image_of(t, fc, l)->hw);
    struct g3d_tex_level lv;
    u8 *base = (u8 *)fake_cpu(&F, t->bo.gpu);
    u32 off;
    if (!base) return NULL;
    if (t->target == GL_TEXTURE_3D) return stored3d(t, l, x, y, z);
    off = g3d_tex_level(f, t->w0, t->h0, l, &lv) + fc * t->face_stride;
    return base + off + fake_surf_off(lv.pitch, f->bpb, lv.tile_mode, x, y);
}

/* every texel (block) of every level of every face of a and b the same */
static u32 gm_levels_differ(struct gl_texobj *a, struct gl_texobj *b)
{
    u32 nf = a->target == GL_TEXTURE_CUBE_MAP_ARB ? 6u : 1u, fc, l, x, y, z, bad = 0;
    for (fc = 0; fc < nf; fc++)
        for (l = 0; l < a->nlvl && l < GL_TEX_LEVELS; l++) {
            const struct gl_tex_image *ia = gl_tex_image_of(a, fc, l), *ib = gl_tex_image_of(b, fc, l);
            u32 tc, n, w, h, d;
            if (ia->w != ib->w || ia->h != ib->h || ia->d != ib->d || ia->in_bo != ib->in_bo || ia->hw != ib->hw) {
                bad++;
                continue;
            }
            if (!ia->w || !ia->in_bo) continue;
            tc = gl_th_block(ia->hw) != 1;
            n = gl_th_bytes(ia->hw);
            w = tc ? (ia->w + 3) / 4 : ia->w;
            h = tc ? (ia->h + 3) / 4 : ia->h;
            d = a->target == GL_TEXTURE_3D ? ia->d : 1;
            for (z = 0; z < d; z++)
                for (y = 0; y < h; y++)
                    for (x = 0; x < w; x++) {
                        const u8 *pa = gm_at(a, fc, l, x, y, z), *pb = gm_at(b, fc, l, x, y, z);
                        if (!pa || !pb || memcmp(pa, pb, n)) bad++;
                    }
        }
    return bad;
}

static u32 gm_dxt_bytes(GLint f)
{
    return f == GL_COMPRESSED_RGB_S3TC_DXT1_EXT || f == GL_COMPRESSED_RGBA_S3TC_DXT1_EXT ? 8u : 16u;
}

/* one command of the script on the bound texture, its images into face
 * `face`; `internal` the format in force; r is x, y, z, w, h, d, clamped
 * into the level (in S3TC whole blocks or to the edge, except at the
 * origin, where any size goes) */
static void gm_cmd(const struct gm_case *m, GLint internal, u32 face, u32 kind, const u32 *r, u32 W, u32 H, u32 D,
                   u32 seed)
{
    static u8 buf[72 * 72 * 4];
    GLenum bind = m->cube ? GL_TEXTURE_CUBE_MAP_ARB : m->three ? GL_TEXTURE_3D : GL_TEXTURE_2D;
    GLenum target = m->cube ? GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + face : bind;
    GLint bd = (GLint)m->border;
    u32 v[6], ext[3], i, k, at0 = r[0] == 0 && r[1] == 0;
    s32 sx, sy;
    for (i = 0; i < sizeof buf; i++) buf[i] = (u8)((i + seed * 977u) * 2654435761u >> 24);
    switch (kind) {
    case GM_OFF:
    case GM_ON:
        G(TexParameteri)(bind, GL_GENERATE_MIPMAP, kind == GM_ON ? GL_TRUE : GL_FALSE);
        return;
    case GM_MAX:
        G(TexParameteri)(bind, GL_TEXTURE_MAX_LEVEL, (GLint)r[0]);
        return;
    case GM_BASE:
        G(TexParameteri)(bind, GL_TEXTURE_BASE_LEVEL, (GLint)r[0]);
        return;
    case GM_IMAGE:
    case GM_IMAGE1:
    case GM_REDEF: {                    /* the base level, level 1 (no generation), another storage without pixels */
        GLint l = kind == GM_IMAGE1, f = kind == GM_REDEF ? m->alt : internal;
        GLsizei w = (GLsizei)(W >> l ? W >> l : 1) + 2 * bd, h = (GLsizei)(H >> l ? H >> l : 1) + 2 * bd;
        GLsizei d = (GLsizei)(D >> l ? D >> l : 1);
        const GLvoid *px = kind == GM_REDEF ? NULL : buf;
        u32 nf = kind == GM_IMAGE && m->cube ? 6u : 1u;
        for (i = 0; i < nf; i++) {      /* a cube map's image: every face */
            GLenum tg = nf > 1 ? GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + i : target;
            if (m->three) X(TexImage3D)(tg, l, f, w, h, d, 0, m->fmt, GL_UNSIGNED_BYTE, px);
            else G(TexImage2D)(tg, l, f, w, h, bd, m->fmt, GL_UNSIGNED_BYTE, px);
        }
        return;
    }
    case GM_CIMG:                       /* the base level as blocks (decoded for the levels: a record) */
        X(CompressedTexImage2D)(target, 0, (GLenum)internal, (GLsizei)W, (GLsizei)H, 0,
                                (GLsizei)((W + 3) / 4 * ((H + 3) / 4) * gm_dxt_bytes(internal)), buf);
        return;
    }
    ext[0] = W;
    ext[1] = H;
    ext[2] = m->three ? D : 1;
    if (kind == GM_SUB1)                /* level 1, from its corner */
        for (k = 0; k < 3; k++) ext[k] = ext[k] > 1 ? ext[k] / 2 : 1;
    for (k = 0; k < 3; k++) {
        u32 x = r[k], w = r[k + 3];
        if (x > ext[k] - 1) x = ext[k] - 1;
        if (m->tc && k < 2 && !at0) {
            x &= ~3u;
            w = (w + 3u) & ~3u;
        }
        if (w > ext[k] - x) w = ext[k] - x;
        v[k] = x;
        v[k + 3] = w;
    }
    if (!m->three) {
        v[2] = 0;
        v[5] = 1;
    }
    sx = (s32)v[0];
    sy = (s32)v[1];
    if (kind == GM_SUB0 && bd) {        /* into the border too: its part there dropped */
        sx = sy = -1;
        v[3]++;
        v[4]++;
    }
    if (kind == GM_BLOCKS) {
        X(CompressedTexSubImage2D)(target, 0, sx, sy, (GLsizei)v[3], (GLsizei)v[4], (GLenum)internal,
                                   (GLsizei)((v[3] + 3) / 4 * ((v[4] + 3) / 4) * gm_dxt_bytes(internal)), buf);
        return;
    }
    if (kind == GM_COPY) {              /* from the painted colour buffer (paint) */
        if (m->three) X(CopyTexSubImage3D)(target, 0, sx, sy, (GLint)v[2], 3, 2, (GLsizei)v[3], (GLsizei)v[4]);
        else G(CopyTexSubImage2D)(target, 0, sx, sy, 3, 2, (GLsizei)v[3], (GLsizei)v[4]);
        return;
    }
    if (m->three)
        X(TexSubImage3D)(target, kind == GM_SUB1 ? 1 : 0, sx, sy, (GLint)v[2], (GLsizei)v[3], (GLsizei)v[4],
                         (GLsizei)v[5], m->fmt, GL_UNSIGNED_BYTE, buf);
    else
        G(TexSubImage2D)(target, kind == GM_SUB1 ? 1 : 0, sx, sy, (GLsizei)v[3], (GLsizei)v[4], m->fmt,
                         GL_UNSIGNED_BYTE, buf);
}

static void genmip_fp(void)
{
    static const struct gm_case cs[13] = {
        { GL_LUMINANCE8_ALPHA8, GL_LUMINANCE8_ALPHA8, GL_LUMINANCE_ALPHA, 0, 0, 0, 0, 0 },
        { GL_RGBA8, GL_RGB8, GL_RGBA, 0, 0, 1, 0, 0 },
        { GL_RGBA8, GL_RGB8, GL_RGBA, 1, 0, 0, 0, 0 },
        { GL_LUMINANCE8_ALPHA8, GL_LUMINANCE8, GL_LUMINANCE_ALPHA, 1, 0, 0, 0, 0 },
        { GL_COMPRESSED_RGB_S3TC_DXT1_EXT, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, GL_RGBA, 0, 1, 0, 0, 0 },
        { GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_RGBA, 0, 1, 0, 0, 0 },
        { GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_RGBA, 0, 1, 0, 0, 0 },
        { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, GL_RGBA, 0, 1, 0, 0, 0 },
        { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, GL_RGBA, 0, 1, 1, 0, 0 },
        { GL_LUMINANCE8_ALPHA8, GL_LUMINANCE8_ALPHA8, GL_LUMINANCE_ALPHA, 0, 0, 0, 1, 0 },
        { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_RGB8, GL_RGBA, 0, 0, 1, 1, 0 },   /* bordered: RGBA8 (D7) */
        { GL_LUMINANCE8_ALPHA8, GL_LUMINANCE8_ALPHA8, GL_LUMINANCE_ALPHA, 0, 0, 0, 0, 1 },
        { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, GL_RGBA, 0, 1, 0, 0, 1 },
    };
    static const u32 sz2[5][2] = { { 64, 64 }, { 32, 8 }, { 8, 32 }, { 1, 64 }, { 64, 1 } };
    static const u32 szc[2] = { 64, 16 };
    static const u32 sz3[3][3] = { { 16, 8, 8 }, { 1, 1, 16 }, { 8, 4, 1 } };
    static const u32 keeps[4] = { 0, 1, 16, 1024 };
    /* the script: a command, its box (x, y, z, w, h, d), whether a 64 x 64
     * (16 x 8 x 8) base level keeping its levels of 1024 texels takes the
     * footprint (1; 2: but in S3TC, whose glTexImage2D keeps no record) */
    static const struct { u32 kind, r[6], fp; } sc[32] = {
        { GM_IMAGE, { 0 }, 0 },
        { GM_SUB, { 5, 3, 1, 7, 9, 3 }, 2 },        /* odd offsets and sizes */
        { GM_SUB, { 63, 59, 15, 3, 5, 2 }, 1 },     /* at the far edges */
        { GM_SUB, { 63, 0, 0, 1, 1, 1 }, 1 },       /* one texel (one block) */
        { GM_BLOCKS, { 4, 8, 0, 8, 4, 1 }, 1 },
        { GM_SUB, { 0, 0, 0, 64, 64, 16 }, 0 },     /* the whole level: the whole chain */
        { GM_SUB, { 2, 6, 1, 5, 4, 1 }, 1 },
        { GM_SUB1, { 0, 0, 0, 2, 2, 1 }, 0 },       /* a level below: the record goes */
        { GM_SUB, { 9, 2, 2, 3, 3, 1 }, 0 },
        { GM_SUB, { 1, 1, 0, 2, 2, 1 }, 1 },
        { GM_IMAGE1, { 0 }, 0 },                    /* level 1 again: the record goes */
        { GM_SUB, { 6, 5, 1, 3, 3, 1 }, 0 },
        { GM_SUB, { 11, 3, 0, 2, 5, 1 }, 1 },
        { GM_SUB0, { 0, 0, 0, 2, 2, 1 }, 1 },       /* 2 x 2 at the origin: a whole block in S3TC */
        { GM_COPY, { 0, 0, 0, 3, 2, 1 }, 1 },       /* the same by a copy */
        { GM_OFF, { 0 }, 0 },
        { GM_REDEF, { 0 }, 0 },                     /* another storage, no texels, no generation */
        { GM_ON, { 0 }, 0 },
        { GM_SUB, { 16, 16, 0, 8, 8, 1 }, 3 },      /* the record is of another storage (3: unless the same) */
        { GM_SUB, { 20, 4, 0, 3, 3, 1 }, 1 },
        { GM_BASE, { 1 }, 0 },
        { GM_SUB1, { 1, 1, 0, 3, 2, 1 }, 0 },       /* into the base level 1 */
        { GM_SUB1, { 5, 0, 0, 2, 3, 1 }, 1 },
        { GM_BASE, { 0 }, 0 },
        { GM_SUB, { 9, 9, 1, 2, 2, 1 }, 0 },        /* level 0, not the record's base level */
        { GM_SUB, { 3, 12, 0, 4, 1, 1 }, 1 },
        { GM_CIMG, { 0 }, 0 },                      /* blocks: a record (S3TC only) */
        { GM_SUB, { 8, 4, 0, 4, 4, 1 }, 1 },
        { GM_MAX, { 2 }, 0 },                       /* another last level */
        { GM_SUB, { 21, 13, 1, 9, 2, 2 }, 0 },
        { GM_SUB, { 3, 40, 6, 4, 4, 1 }, 1 },
        { GM_COPY, { 5, 9, 2, 6, 5, 1 }, 1 },       /* glCopyTexSubImage2D/3D */
    };
    static const GLuint names[2] = { 80, 81 };
    struct gl_texobj *ta, *tb;
    u32 ci, si, ki, st, nsz, W, H, D, fp_total = 0, face;
    setup_opts = GL_OPT_EXT_TEST;       /* GL_SGIS_generate_mipmap's and S3TC's rows pending */
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
    paint();
    for (ki = 0; ki < 4; ki++)
        for (ci = 0; ci < 13; ci++) {
            const struct gm_case *m = &cs[ci];
            GLenum bind = m->cube ? GL_TEXTURE_CUBE_MAP_ARB : m->three ? GL_TEXTURE_3D : GL_TEXTURE_2D;
            nsz = m->cube ? 2 : m->three ? 3 : 5;
            face = m->cube ? 1 : 0;     /* a cube map's commands into -X, its other faces kept */
            for (si = 0; si < nsz; si++) {
                GLint internal = m->internal;
                W = m->cube ? szc[si] : m->three ? sz3[si][0] : sz2[si][0];
                H = m->cube ? szc[si] : m->three ? sz3[si][1] : sz2[si][1];
                D = m->three ? sz3[si][2] : 1;
                gl_genmip_keep_max = keeps[ki];
                gl_genmip_path = m->cpu;
                for (st = 0; st < 32; st++) {
                    u32 fp0, fpa, kind = sc[st].kind, want;
                    if ((kind == GM_BLOCKS || kind == GM_CIMG) && !m->tc) continue;
                    G(BindTexture)(bind, names[0]);
                    ta = m->cube ? C->bound_cube[0] : m->three ? C->bound_3d[0] : C->bound[0];
                    if (st == 0) G(TexParameteri)(bind, GL_GENERATE_MIPMAP, GL_TRUE);
                    gl_genmip_fp_min = 0;
                    fp0 = C->stat.gm_fp;
                    gm_cmd(m, internal, face, kind, sc[st].r, W, H, D, st * 31u + si * 7u + ci);
                    fpa = C->stat.gm_fp - fp0;
                    G(BindTexture)(bind, names[1]);
                    tb = m->cube ? C->bound_cube[0] : m->three ? C->bound_3d[0] : C->bound[0];
                    if (st == 0) G(TexParameteri)(bind, GL_GENERATE_MIPMAP, GL_TRUE);
                    gl_genmip_fp_min = ~0u;
                    fp0 = C->stat.gm_fp;
                    gm_cmd(m, internal, face, kind, sc[st].r, W, H, D, st * 31u + si * 7u + ci);
                    G(Finish)();
                    if (kind == GM_REDEF) internal = m->alt;
                    CHECKF(err() == GL_NO_ERROR && C->stat.gm_fp == fp0, "%x %ux%ux%u keep %u step %u",
                           (u32)m->internal, W, H, D, keeps[ki], st);
                    CHECKF(!gm_levels_differ(ta, tb), "%x %ux%ux%u%s%s keep %u step %u: %u texels differ",
                           (u32)m->internal, W, H, D, m->border ? " bordered" : "", m->cube ? " cube" : "", keeps[ki],
                           st, gm_levels_differ(ta, tb));
                    fp_total += fpa;
                    want = sc[st].fp == 1 || (sc[st].fp == 2 && !m->tc) || (sc[st].fp == 3 && m->alt == m->internal);
                    if (ki == 3 && si == 0)
                        CHECKF(fpa == want, "%x%s%s keep %u step %u: %u footprints", (u32)m->internal,
                               m->border ? " bordered" : "", m->cube ? " cube" : "", keeps[ki], st, fpa);
                }
                G(DeleteTextures)(2, names);
            }
        }
    CHECK(fp_total > 400u);
    gl_genmip_fp_min = 16384u;
    gl_genmip_keep_max = 1024u;
    gl_genmip_path = 0;
    CHECK(F.bad_blits == 0);
    teardown();
    setup_opts = 0;
}

/* GL 1.4's depth textures (docs/history/plans/gl14-plan.md WP7; 3.8.1, 3.8.2,
 * 3.8.5, 3.8.14, 6.1.3, 6.1.4) with the four rows pending under
 * GL_OPT_EXT_TEST: the client's depths of every type through table 2.6,
 * GL_DEPTH_SCALE and _BIAS and the clamp into the level's floats, the
 * sub-image, the pairing and target errors, proxies, the level parameters,
 * glGetTexImage of depth (D9: GL_ARB_depth_texture's 6.1.4) and its
 * refusals, the copies from the fake's depth buffer
 * by the 2D engine (H5's RG32_FLOAT into R32_FLOAT, the rows reversed) and
 * by the read-back (transfer, forced FSAA), no depth buffer, the TIC
 * swizzles of the three modes, the TSC's compare and border depth, the
 * program's shadow stage and r, the compare bypassed on a colour texture,
 * mipmap generation on both paths, the SGIX names, GL_TEXTURE_BIT */
static GLfloat zf(const u8 *p)
{
    GLfloat v;
    memcpy(&v, p, 4);
    return v;
}

static GLfloat clamp01(GLfloat v)
{
    return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f;
}

/* the fake's depth buffer: window pixel (x, y)'s depth (row y is drawable row h - 1 - y) */
static u8 *zeta_at(u32 x, u32 y)
{
    u32 pitch = (D->d.width * 8u + 63u) & ~63u;
    return (u8 *)fake_cpu(&F, D->zeta.gpu) + fake_surf_off(pitch, 8, 0, x, D->d.height - 1 - y);
}

static GLfloat zpat(u32 x, u32 y)
{
    return (GLfloat)((x * 37u + y * 101u) % 1000u) / 999.0f;
}

static void zpaint(void)
{
    u32 x, y;
    for (y = 0; y < D->d.height; y++)
        for (x = 0; x < D->d.width; x++) {
            GLfloat v = zpat(x, y);
            memcpy(zeta_at(x, y), &v, 4);
            zeta_at(x, y)[4] = (u8)(x + y);
        }
    D->fresh = 0;
}

/* texels (tx, ty) .. of level l against window (x, y) .. of the pattern
 * (scale, bias, clamped): the wrong ones */
static int zcompare(struct gl_texobj *t, u32 l, u32 tx, u32 ty, u32 x, u32 y, u32 w, u32 h, GLfloat scale,
                    GLfloat bias)
{
    u32 i, j;
    int bad = 0;
    G(Finish)();
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            GLfloat want = zpat(x + i, y + j), got = zf(stored(t, l, tx + i, ty + j));
            if (scale != 1.0f || bias != 0.0f) want = clamp01(want * scale + bias);
            if (gl_fui(got) != gl_fui(want)) {
                if (!bad && getenv("GL_TEST_ECHO"))
                    fprintf(stderr, "depth texel %u,%u: %.9g want %.9g\n", tx + i, ty + j, (double)got, (double)want);
                bad++;
            }
        }
    return bad;
}

static void depth(void)
{
    static const GLenum types[7] = { GL_UNSIGNED_BYTE, GL_BYTE, GL_UNSIGNED_SHORT, GL_SHORT, GL_UNSIGNED_INT, GL_INT,
                                     GL_FLOAT };
    static u8 src[16 * 8 * 4], rgba[16 * 8 * 4];
    struct gl_texobj *t;
    u32 i, k, n0, m0;
    int bad, path;
    GLint v;
    GLfloat f;
    setup_opts = GL_OPT_EXT_TEST;       /* the four rows are pending */
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK(gl_has_depth_tex() && gl_has_shadow() && gl_has_sgix_shadow());
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
    G(BindTexture)(GL_TEXTURE_2D, 60);
    t = C->bound[0];
    /* every type of table 2.6, then scale and bias, each clamped */
    for (k = 0; k < 7; k++) {
        u32 es = types[k] == GL_UNSIGNED_BYTE || types[k] == GL_BYTE ? 1u : types[k] == GL_UNSIGNED_SHORT ||
                 types[k] == GL_SHORT ? 2u : 4u;
        for (i = 0; i < 16 * 8 * es; i++) src[i] = (u8)(i * 2654435761u >> 23);
        if (types[k] == GL_FLOAT)
            for (i = 0; i < 16 * 8; i++) {
                GLfloat x = (GLfloat)((int)(i * 37u % 61u) - 10) / 40.0f;     /* -0.25 .. 1.25 */
                memcpy(src + i * 4, &x, 4);
            }
        for (path = 0; path < 2; path++) {
            GLfloat sc = path ? 1.5f : 1.0f, bi = path ? -0.25f : 0.0f;
            G(PixelTransferf)(GL_DEPTH_SCALE, sc);
            G(PixelTransferf)(GL_DEPTH_BIAS, bi);
            G(TexImage2D)(GL_TEXTURE_2D, 0, k & 1 ? GL_DEPTH_COMPONENT24 : GL_DEPTH_COMPONENT, 16, 8, 0,
                          GL_DEPTH_COMPONENT, types[k], src);
            G(Finish)();
            CHECKF(err() == GL_NO_ERROR && t->img[0].base == GL_BASE_DEPTH && t->img[0].hw == GL_TH_Z32F &&
                       t->chain_hw == GL_TH_Z32F,
                   "type %x", types[k]);
            for (i = 0, bad = 0; i < 16 * 8; i++) {
                const u8 *p = src + i * es;
                GLfloat want;
                switch (types[k]) {
                case GL_UNSIGNED_BYTE: want = GL_NUB(*p); break;
                case GL_BYTE: want = GL_NB(*(const GLbyte *)p); break;
                case GL_UNSIGNED_SHORT: { GLushort q; memcpy(&q, p, 2); want = GL_NUS(q); break; }
                case GL_SHORT: { GLshort q; memcpy(&q, p, 2); want = GL_NS(q); break; }
                case GL_UNSIGNED_INT: { GLuint q; memcpy(&q, p, 4); want = GL_NUI(q); break; }
                case GL_INT: { GLint q; memcpy(&q, p, 4); want = GL_NI(q); break; }
                default: memcpy(&want, p, 4); break;
                }
                if (path) want = want * sc + bi;
                want = clamp01(want);
                if (gl_fui(zf(stored(t, 0, i % 16, i / 16))) != gl_fui(want)) bad++;
            }
            CHECKF(bad == 0, "type %x, scale %g bias %g: %d texels wrong", types[k], (double)sc, (double)bi, bad);
        }
    }
    G(PixelTransferf)(GL_DEPTH_SCALE, 1.0f);
    G(PixelTransferf)(GL_DEPTH_BIAS, 0.0f);
    /* a sub-image: depth data into a depth level */
    f = 0.375f;
    for (i = 0; i < 6; i++) memcpy(src + i * 4, &f, 4);
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 5, 2, 3, 2, GL_DEPTH_COMPONENT, GL_FLOAT, src);
    G(Finish)();
    CHECK(err() == GL_NO_ERROR && zf(stored(t, 0, 5, 2)) == 0.375f && zf(stored(t, 0, 7, 3)) == 0.375f);
    /* the pairing (3.8.1, 3.8.2): GL_INVALID_OPERATION both ways, the level untouched */
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_LUMINANCE, GL_FLOAT, src);
    CHECK(err() == GL_INVALID_OPERATION);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
    CHECK(err() == GL_INVALID_OPERATION && t->img[0].w == 16);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, src);
    CHECK(err() == GL_INVALID_OPERATION && t->img[0].w == 16);
    G(TexImage2D)(GL_TEXTURE_2D, 1, GL_RGBA8, 8, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, src);
    CHECK(err() == GL_INVALID_OPERATION && t->img[1].w == 0);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_DEPTH_COMPONENT, GL_BITMAP, src);
    CHECK(err() == GL_INVALID_ENUM);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT_5_6_5, src);
    CHECK(err() == GL_INVALID_OPERATION);
    /* the targets (3.8.1): 1D, 2D and their proxies; cube faces, 3D and their proxies GL_INVALID_OPERATION */
    G(TexImage2D)(GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, src);
    CHECK(err() == GL_INVALID_OPERATION && C->bound_cube[0]->img[0].w == 0);
    G(TexImage2D)(GL_PROXY_TEXTURE_CUBE_MAP, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    CHECK(err() == GL_INVALID_OPERATION);
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_DEPTH_COMPONENT16, 2, 2, 2, 0, GL_DEPTH_COMPONENT, GL_FLOAT, src);
    CHECK(err() == GL_INVALID_OPERATION && C->bound_3d[0]->img[0].w == 0);
    X(TexImage3D)(GL_PROXY_TEXTURE_3D, 0, GL_DEPTH_COMPONENT16, 2, 2, 2, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    CHECK(err() == GL_INVALID_OPERATION);
    G(TexImage2D)(GL_PROXY_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32, 64, 32, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) == 64 &&
          lvp(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_DEPTH_SIZE) == 32 &&
          lvp(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_DEPTH_COMPONENT32);
    G(TexImage1D)(GL_PROXY_TEXTURE_1D, 0, GL_DEPTH_COMPONENT16, 8192, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    CHECK(err() == GL_NO_ERROR && lvp(GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_WIDTH) == 0);
    /* the level parameters (6.1.3): 32 bits of depth, no colour */
    CHECK(lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_DEPTH_SIZE) == 32 && lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_LUMINANCE_SIZE) == 0 &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_RED_SIZE) == 0 && lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTENSITY_SIZE) == 0 &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_DEPTH_COMPONENT &&
          lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED) == GL_FALSE && lvp(GL_TEXTURE_2D, 1, GL_TEXTURE_DEPTH_SIZE) == 0);
    /* glGetTexImage (D9, GL_ARB_depth_texture's 6.1.4): GL_DEPTH_COMPONENT
     * the stored floats under the pack state, no transfer; a colour format
     * of a depth level, GL_DEPTH_COMPONENT of a colour level
     * GL_INVALID_OPERATION; colour and stencil indices GL_INVALID_ENUM;
     * nothing written by a refused call */
    {
        static GLfloat zo[20 * 10];
        static GLushort us[16 * 8];
        u32 x, y;
        G(PixelTransferf)(GL_DEPTH_SCALE, 0.5f);           /* not applied (6.1.4) */
        G(PixelStorei)(GL_PACK_ALIGNMENT, 1);
        G(PixelStorei)(GL_PACK_ROW_LENGTH, 20);
        G(PixelStorei)(GL_PACK_SKIP_PIXELS, 2);
        G(PixelStorei)(GL_PACK_SKIP_ROWS, 1);
        for (i = 0; i < 20 * 10; i++) zo[i] = -9.0f;
        G(GetTexImage)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zo);
        CHECK(err() == GL_NO_ERROR);
        for (y = 0, bad = 0; y < 10; y++)
            for (x = 0; x < 20; x++) {
                int in = x >= 2 && x < 18 && y >= 1 && y < 9;
                GLfloat want = in ? zf(stored(t, 0, x - 2, y - 1)) : -9.0f;
                if (gl_fui(zo[y * 20 + x]) != gl_fui(want)) bad++;
            }
        CHECKF(bad == 0, "glGetTexImage(GL_DEPTH_COMPONENT, GL_FLOAT) under a row length and skips: %d wrong", bad);
        G(PixelStorei)(GL_PACK_ROW_LENGTH, 0);
        G(PixelStorei)(GL_PACK_SKIP_PIXELS, 0);
        G(PixelStorei)(GL_PACK_SKIP_ROWS, 0);
        G(GetTexImage)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, us);
        CHECK(err() == GL_NO_ERROR);
        for (i = 0, bad = 0; i < 16 * 8; i++) {
            double want = (double)zf(stored(t, 0, i % 16, i / 16)) * 65535.0;
            if ((double)us[i] < want - 1.0 || (double)us[i] > want + 1.0) bad++;
        }
        CHECKF(bad == 0, "glGetTexImage(GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT): %d wrong", bad);
        G(PixelTransferf)(GL_DEPTH_SCALE, 1.0f);
        G(PixelStorei)(GL_PACK_ALIGNMENT, 4);
    }
    memset(rgba, 0x5a, sizeof rgba);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, rgba);
    CHECK(err() == GL_INVALID_OPERATION && rgba[0] == 0x5a && rgba[sizeof rgba - 1] == 0x5a);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, rgba);
    CHECK(err() == GL_INVALID_ENUM);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, rgba);
    CHECK(err() == GL_INVALID_ENUM);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT_5_6_5, rgba);
    CHECK(err() == GL_INVALID_OPERATION);
    G(BindTexture)(GL_TEXTURE_2D, 59);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
    G(GetTexImage)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_FLOAT, rgba);
    CHECK(err() == GL_INVALID_OPERATION && rgba[0] == 0x5a && rgba[sizeof rgba - 1] == 0x5a);
    G(BindTexture)(GL_TEXTURE_2D, 60);
    /* the copies from the depth buffer (3.8.2), both paths: whole, a
     * sub-image at odd offsets, a part outside the drawable */
    G(Clear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    G(Finish)();
    for (path = 0; path < 2; path++) {
        gl_tex_copy_path = (u32)path;
        zpaint();
        n0 = F.blits;
        m0 = F.m2mf;
        G(CopyTexImage2D)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 3, 5, 32, 16, 0);
        bad = zcompare(t, 0, 0, 0, 3, 5, 32, 16, 1.0f, 0.0f);
        CHECKF(err() == GL_NO_ERROR && bad == 0 && t->img[0].base == GL_BASE_DEPTH && t->img[0].w == 32,
               "path %d: glCopyTexImage2D: %d texels wrong", path, bad);
        CHECKF(path ? F.m2mf > m0 : F.blits == n0 + 1 && F.m2mf == m0, "path %d: %u blits, %u M2MF copies", path,
               F.blits - n0, F.m2mf - m0);
        G(CopyTexSubImage2D)(GL_TEXTURE_2D, 0, 7, 3, 41, 29, 13, 9);
        bad = zcompare(t, 0, 7, 3, 41, 29, 13, 9, 1.0f, 0.0f) + zcompare(t, 0, 0, 0, 3, 5, 7, 3, 1.0f, 0.0f);
        CHECKF(err() == GL_NO_ERROR && bad == 0, "path %d: glCopyTexSubImage2D at (7, 3): %d texels wrong", path, bad);
        /* from (60, 44): 4 x 4 inside the drawable, the rest of the texels kept */
        G(CopyTexSubImage2D)(GL_TEXTURE_2D, 0, 20, 8, 60, 44, 8, 8);
        bad = zcompare(t, 0, 20, 8, 60, 44, 4, 4, 1.0f, 0.0f) + zcompare(t, 0, 24, 12, 27, 17, 4, 4, 1.0f, 0.0f);
        CHECKF(err() == GL_NO_ERROR && bad == 0, "path %d: a rectangle partly outside: %d texels wrong", path, bad);
        G(BindTexture)(GL_TEXTURE_1D, 61);
        G(CopyTexImage1D)(GL_TEXTURE_1D, 0, GL_DEPTH_COMPONENT16, 9, 30, 16, 0);
        bad = zcompare(C->bound_1d[0], 0, 0, 0, 9, 30, 16, 1, 1.0f, 0.0f);
        CHECKF(err() == GL_NO_ERROR && bad == 0, "path %d: glCopyTexImage1D: %d texels wrong", path, bad);
    }
    gl_tex_copy_path = 0;
    /* with a transfer: the read-back, scaled, biased, clamped */
    G(PixelTransferf)(GL_DEPTH_SCALE, 2.0f);
    G(PixelTransferf)(GL_DEPTH_BIAS, -0.5f);
    m0 = F.m2mf;
    G(CopyTexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, 10, 10, 16, 8);
    bad = zcompare(t, 0, 0, 0, 10, 10, 16, 8, 2.0f, -0.5f);
    CHECKF(err() == GL_NO_ERROR && bad == 0 && F.m2mf > m0, "scale 2, bias -0.5: %d texels wrong", bad);
    G(PixelTransferf)(GL_DEPTH_SCALE, 1.0f);
    G(PixelTransferf)(GL_DEPTH_BIAS, 0.0f);
    /* into a cube face: GL_INVALID_OPERATION (3.8.1's targets) */
    G(CopyTexImage2D)(GL_TEXTURE_CUBE_MAP_POSITIVE_Z, 0, GL_DEPTH_COMPONENT, 0, 0, 8, 8, 0);
    CHECK(err() == GL_INVALID_OPERATION && C->bound_cube[0]->faces[3 * GL_TEX_LEVELS].w == 0);
    /* the TIC of each depth mode, the TSC's compare and border depth, the program */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(Enable)(GL_TEXTURE_2D);
    {
        static const GLenum modes[3] = { GL_LUMINANCE, GL_INTENSITY, GL_ALPHA };
        static const u32 bases[3] = { GL_BASE_LUMINANCE, GL_BASE_INTENSITY, GL_BASE_ALPHA };
        static const u32 tic0[3] = { G3D_TIC0(R32, FLOAT, FLOAT, FLOAT, FLOAT, R, R, R, ONE_FLOAT),
                                     G3D_TIC0(R32, FLOAT, FLOAT, FLOAT, FLOAT, R, R, R, R),
                                     G3D_TIC0(R32, FLOAT, FLOAT, FLOAT, FLOAT, ZERO, ZERO, ZERO, R) };
        static const GLfloat border[4] = { 0.625f, 0.25f, 0.5f, 0.75f };
        u32 m, cmp, bind, tsc;
        G(TexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
        for (cmp = 0; cmp < 3; cmp++)
            for (m = 0; m < 3; m++) {
                const struct ffps_key *pk;
                const struct ffvs_key *vk;
                struct g3d_sampler s;
                u32 kw[8];
                G(TexParameteri)(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, (GLint)modes[m]);
                G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, cmp ? GL_COMPARE_R_TO_TEXTURE : GL_NONE);
                G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, cmp == 2 ? GL_GEQUAL : GL_LEQUAL);
                CHECK(err() == GL_NO_ERROR);
                CHECK(((gl_ffmap_needs(C) & GL_NEED_TC4(0)) != 0) == (cmp != 0));
                fake_log_reset(&F);
                draw_tri();
                CHECKF(C->unit_on[0] && C->unit_base[0] == bases[m] && C->unit_shadow[0] == (cmp != 0),
                       "mode %x compare %u", modes[m], cmp);
                bind = fake_nth(&F, S3, NV50_3D_BIND_TIC(2), 0);
                CHECKF(bind != ~0u && tic_words(bind >> 9)[0] == tic0[m], "mode %x: TIC word 0 %x", modes[m],
                       bind != ~0u ? tic_words(bind >> 9)[0] : 0u);
                memset(&s, 0, sizeof s);
                s.wrap_u = s.wrap_v = G3D_WRAP_REPEAT;
                s.wrap_p = G3D_WRAP_REPEAT;
                s.mag = G3D_FILTER_LINEAR;
                s.min = G3D_FILTER_NEAREST;
                s.mip = G3D_MIP_NONE;
                s.max_lod = 15.0f;
                s.border[0] = s.border[1] = s.border[2] = s.border[3] = 0.625f;     /* the border depth: R in all four */
                s.compare = cmp == 0 ? 0u : cmp == 1 ? (u32)GL_LEQUAL : (u32)GL_GEQUAL;
                g3d_tsc_entry(kw, &s);
                tsc = fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) >> 12;
                CHECKF(tsc != (~0u >> 12) && !memcmp(tsc_words(tsc), kw, 32), "compare %u: the TSC entry", cmp);
                pk = (const struct ffps_key *)gl_scr.fp->key;
                vk = (const struct ffvs_key *)gl_scr.vp->key;
                CHECKF(pk->st[0].tex == IR_TEX_2D && pk->st[0].shadow == (cmp != 0) &&
                           (cmp == 0 || vk->tc_dims[0] == 4),
                       "compare %u: shadow %u, tc_dims %u", cmp, pk->st[0].shadow, vk->tc_dims[0]);
            }
        /* the compare bypassed on a colour texture (3.8.14): no reference, no TSC compare */
        G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
        for (i = 0; i < 4 * 4 * 4; i++) src[i] = (u8)i;
        G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
        CHECK((gl_ffmap_needs(C) & GL_NEED_TC4(0)) == 0);
        fake_log_reset(&F);
        draw_tri();
        tsc = fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) >> 12;
        CHECK(C->unit_on[0] && !C->unit_shadow[0] && C->unit_base[0] == GL_BASE_RGBA &&
              !((const struct ffps_key *)gl_scr.fp->key)->st[0].shadow && tsc != (~0u >> 12) &&
              !(tsc_words(tsc)[0] & (1u << 9)));
        /* the depth texture on unit 1 behind a colour one on unit 0 */
        X(ActiveTextureARB)(GL_TEXTURE1_ARB);
        G(BindTexture)(GL_TEXTURE_2D, 62);
        G(TexImage2D)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_BYTE, src);
        G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
        G(Enable)(GL_TEXTURE_2D);
        CHECK((gl_ffmap_needs(C) & (GL_NEED_TC4(0) | GL_NEED_TC4(1))) == GL_NEED_TC4(1));
        draw_tri();
        CHECK(C->unit_shadow[1] && !C->unit_shadow[0] && ((const struct ffps_key *)gl_scr.fp->key)->st[1].shadow &&
              !((const struct ffps_key *)gl_scr.fp->key)->st[0].shadow);
        /* incomplete: the unit off, nothing compares */
        G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        draw_tri();
        CHECK(!C->unit_on[1] && !C->unit_shadow[1]);
        G(Disable)(GL_TEXTURE_2D);
        X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    }
    G(Disable)(GL_TEXTURE_2D);
    /* the parameters (3.8.4, 3.8.5, 3.8.14; D8) and the SGIX names */
    G(BindTexture)(GL_TEXTURE_2D, 63);
    t = C->bound[0];
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, &v);
    CHECK(v == GL_LUMINANCE && t->compare_mode == GL_NONE && t->compare_func == GL_LEQUAL);
    G(TexParameteri)(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_RGBA);
    CHECK(err() == GL_INVALID_ENUM && t->depth_mode == GL_LUMINANCE);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LESS);
    CHECK(err() == GL_INVALID_ENUM && t->compare_func == GL_LEQUAL);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_LEQUAL);
    CHECK(err() == GL_INVALID_ENUM && t->compare_mode == GL_NONE);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_SGIX, 1.0f);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, &v);
    CHECK(err() == GL_NO_ERROR && v == GL_COMPARE_R_TO_TEXTURE);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_OPERATOR_SGIX, GL_TEXTURE_GEQUAL_R_SGIX);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, &v);
    CHECK(err() == GL_NO_ERROR && v == GL_GEQUAL);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_OPERATOR_SGIX, GL_LEQUAL);
    CHECK(err() == GL_INVALID_OPERATION && t->compare_func == GL_GEQUAL);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_OPERATOR_SGIX, &v);
    CHECK(v == GL_TEXTURE_LEQUAL_R_SGIX);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_SGIX, GL_FALSE);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_SGIX, &f);
    CHECK(err() == GL_NO_ERROR && f == 0.0f && t->compare_mode == GL_NONE);
    /* on every target, kept */
    G(BindTexture)(GL_TEXTURE_CUBE_MAP, 64);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_DEPTH_TEXTURE_MODE, GL_ALPHA);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA8, 2, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
    G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_COMPARE_FUNC, GL_GEQUAL);
    CHECK(err() == GL_NO_ERROR && C->bound_cube[0]->depth_mode == GL_ALPHA &&
          C->bound_cube[0]->compare_mode == GL_COMPARE_R_TO_TEXTURE && C->bound_3d[0]->compare_func == GL_GEQUAL);
    /* GL_TEXTURE_BIT */
    G(TexParameteri)(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_INTENSITY);
    G(PushAttrib)(GL_TEXTURE_BIT);
    G(TexParameteri)(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_ALPHA);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_GEQUAL);
    G(PopAttrib)();
    CHECK(err() == GL_NO_ERROR && t->depth_mode == GL_INTENSITY && t->compare_mode == GL_NONE &&
          t->compare_func == GL_LEQUAL);
    /* mipmap generation of a depth texture, both paths: each level's float the 2 x 2 mean */
    {
        static GLfloat zi[16 * 16], m[8 * 8];
        u32 l, x, y, w;
        for (i = 0; i < 16 * 16; i++) zi[i] = (GLfloat)(i * 2654435761u >> 8) / 16777216.0f;
        for (path = 0; path < 2; path++) {
            gl_genmip_path = (u32)path;
            G(TexParameteri)(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
            n0 = F.bilinear;
            G(TexImage2D)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 16, 16, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zi);
            G(Finish)();
            CHECKF(err() == GL_NO_ERROR && F.bilinear - n0 == (path ? 0u : 4u) && t->img[4].w == 1 &&
                       t->img[4].base == GL_BASE_DEPTH && gl_tex_complete(t),
                   "path %d: %u blits", path, F.bilinear - n0);
            for (l = 1, bad = 0; l <= 4; l++) {
                w = 16u >> l;
                for (y = 0; y < w; y++)
                    for (x = 0; x < w; x++) {
                        double s = (double)zf(stored(t, l - 1, 2 * x, 2 * y)) + zf(stored(t, l - 1, 2 * x + 1, 2 * y)) +
                                   zf(stored(t, l - 1, 2 * x, 2 * y + 1)) + zf(stored(t, l - 1, 2 * x + 1, 2 * y + 1));
                        m[y * w + x] = (GLfloat)(s / 4.0);
                        if (gl_fui(zf(stored(t, l, x, y))) != gl_fui(m[y * w + x])) bad++;
                    }
            }
            CHECKF(bad == 0, "path %d: %d depth texels off the 2 x 2 mean", path, bad);
        }
        gl_genmip_path = 0;
        G(TexParameteri)(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_FALSE);
    }
    CHECK(F.bad_blits == 0 && err() == GL_NO_ERROR);
    teardown();
    /* forced FSAA: the read-back, the mean of a pixel's samples */
    setup_fsaa = 4;
    CHECK(setup(32, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK(D->ms == 4);
    G(Clear)(GL_DEPTH_BUFFER_BIT);
    G(Finish)();
    G(BindTexture)(GL_TEXTURE_2D, 1);
    {
        /* each sample its own depth: (2 x 2 elements a pixel, drawable rows top-down) */
        u32 pitch = ((D->d.width << 1) * 8u + 63u) & ~63u, ex, ey, x, y;
        u8 *zb = (u8 *)fake_cpu(&F, D->zeta.gpu);
        for (ey = 0; ey < D->d.height * 2u; ey++)
            for (ex = 0; ex < D->d.width * 2u; ex++) {
                GLfloat z = (GLfloat)((ex * 3u + ey * 7u) % 16u) / 16.0f;
                memcpy(zb + fake_surf_off(pitch, 8, 0, ex, ey), &z, 4);
            }
        D->fresh = 0;
        m0 = F.m2mf;
        G(CopyTexImage2D)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 5, 3, 8, 4, 0);
        G(Finish)();
        CHECK(err() == GL_NO_ERROR && F.m2mf > m0);
        for (y = 0, bad = 0; y < 4; y++)
            for (x = 0; x < 8; x++) {
                u32 px = x + 5, row = D->d.height - 1 - (y + 3);
                double sum = 0.0;
                for (ey = 0; ey < 2; ey++)
                    for (ex = 0; ex < 2; ex++) sum += (double)(((px * 2 + ex) * 3u + (row * 2 + ey) * 7u) % 16u) / 16.0;
                if (zf(stored(C->bound[0], 0, x, y)) != (GLfloat)(sum / 4.0)) bad++;
            }
        CHECKF(bad == 0, "forced FSAA 4x: %d texels not the mean of their pixel's samples", bad);
    }
    teardown();
    setup_fsaa = 0;
    /* no depth buffer: the copies GL_INVALID_OPERATION */
    CHECK(setup(32, 16, GL_DRV_COLOR_BGRA8, 0, 0) == 0);
    G(BindTexture)(GL_TEXTURE_2D, 1);
    G(CopyTexImage2D)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 0, 0, 8, 4, 0);
    CHECK(err() == GL_INVALID_OPERATION && C->bound[0]->img[0].w == 0);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 8, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    G(CopyTexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 8, 4);
    CHECK(err() == GL_INVALID_OPERATION);
    teardown();
    setup_opts = 0;
    /* without the rows and below 1.4: no depth format, no parameter */
    CHECK(setup(32, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    if (!gl_has_depth_tex()) {
        G(TexImage2D)(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
        CHECK(err() == GL_INVALID_VALUE);
        G(TexImage2D)(GL_TEXTURE_2D, 0, GL_LUMINANCE, 4, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
        CHECK(err() == GL_INVALID_ENUM);
        G(TexParameteri)(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE);
        CHECK(err() == GL_INVALID_ENUM);
        G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        CHECK(err() == GL_INVALID_ENUM);
        G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_SGIX, GL_FALSE);
        CHECK(err() == GL_INVALID_ENUM);
        CHECK(lvp(GL_TEXTURE_2D, 0, GL_TEXTURE_DEPTH_SIZE) == -7 && err() == GL_INVALID_ENUM);
    }
    teardown();
}

int main(void)
{
    gl_tex_copy_path = 1;               /* the read-back path */
    copies(GL_DRV_COLOR_BGRA8);
    copies(GL_DRV_COLOR_B5G6R5);
    gl_tex_copy_path = 0;               /* the blit where it applies (the fake's model of M6) */
    copies(GL_DRV_COLOR_BGRA8);
    copies(GL_DRV_COLOR_B5G6R5);
    get_image();
    levels();
    unpack();
    tex3d_images();
    tex3d_draw();
    compressed();
    s3tc();
    s3tc_encode();
    genmip();
    genmip_fp();
    depth();
    setup_fail_flags = GL_BO_SYSMEM;    /* no read-back buffer: the copies, glGetTexImage, the mipmaps through BAR1 */
    gl_tex_copy_path = 1;
    copies(GL_DRV_COLOR_BGRA8);
    copies(GL_DRV_COLOR_B5G6R5);
    gl_tex_copy_path = 0;
    get_image();
    genmip();
    genmip_fp();
    depth();
    setup_fail_flags = 0;
    return done("test_gl_teximage");
}
