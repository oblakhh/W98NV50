/* SPDX-License-Identifier: MIT */
/* test_gl_teximage.c - WP4's texture image commands on the host
 * (docs/history/plans/gl11-plan.md 5): the fake channel carries out the 2D blits
 * (fake.h), so a picture written into the block-linear colour buffer comes
 * through glCopyTex*'s staging copy, the y flip and the conversion into
 * every storage format, and a level through glGetTexImage's copy out and
 * pack; 1D textures, proxies, borders (E4), glGetTexLevelParameter,
 * priorities and residency, the errors GL 1.1 gives. */
#include "gltest.h"
#include "tex_int.h"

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
    CHECK(err() == GL_INVALID_ENUM);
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
    return done("test_gl_teximage");
}
