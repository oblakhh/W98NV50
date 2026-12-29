/* SPDX-License-Identifier: MIT */
/* test_gl_pal.c - 8-bit paletted textures on the host (pal.c;
 * docs/history/plans/paletted.md S7, S8, the points G1-G12):
 *   - the switch: without GL_OPT_PAL (gl32's PalTextures 0) neither row
 *     is in force, also under GL_OPT_EXT_TEST: no entry, the index
 *     formats, the enable and the level parameter refused; with it a
 *     reported row is named and in force; GL_EXTENSIONS within the Unreal
 *     engine's 999 bytes with the switch on, the three names that give
 *     way left out while a paletted row is named;
 *   - the chain: an index image's texels in the chain are the table's
 *     entries (table 3.15 by the table's base), converted at the first
 *     draw, not again while the table stays, again after a change; a
 *     sub-image of a current chain converted at once;
 *   - the shared table: in force while enabled, each texture converted
 *     once after a change;
 *   - levels of other index precisions make the texture incomplete, no
 *     generated levels below an index image (G12), logged once. */
#include "gltest.h"

static GLenum err(void)
{
    GLenum e = G(GetError)();
    while (G(GetError)() != GL_NO_ERROR) { }
    return e;
}

static void draw(void)
{
    G(Begin)(GL_TRIANGLES);
    G(TexCoord2f)(0, 0); G(Vertex2f)(0, 0);
    G(TexCoord2f)(1, 0); G(Vertex2f)(1, 0);
    G(TexCoord2f)(1, 1); G(Vertex2f)(1, 1);
    G(End)();
    G(Flush)();
}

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

static u8 tab[256 * 4], tab2[256 * 4], ix[16 * 16];

static void fill(u8 *p, u32 n, u32 s)
{
    u32 i;
    for (i = 0; i < n; i++) {
        s = s * 1103515245u + 12345u;
        p[i] = (u8)(s >> 16);
    }
}

/* every texel of level l (w x h) is entry ix & (width - 1) of table t
 * made a texel of `base` by table 3.15 */
static int chain_is(u32 l, u32 w, u32 h, const u8 *idx, const u8 *t, u32 width, GLenum base)
{
    u32 x, y, bad = 0;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            const u8 *s = stored(l, x, y), *e = t + (idx[y * w + x] & (width - 1)) * 4;
            u8 want[4];
            switch (base) {
            case GL_ALPHA: want[0] = want[1] = want[2] = 0; want[3] = e[3]; break;
            case GL_LUMINANCE: want[0] = want[1] = want[2] = e[0]; want[3] = 255; break;
            case GL_LUMINANCE_ALPHA: want[0] = want[1] = want[2] = e[0]; want[3] = e[3]; break;
            case GL_INTENSITY: want[0] = want[1] = want[2] = want[3] = e[0]; break;
            case GL_RGB: want[0] = e[0]; want[1] = e[1]; want[2] = e[2]; want[3] = 255; break;
            default: memcpy(want, e, 4); break;
            }
            if (!s || memcmp(s, want, 4)) bad++;
        }
    if (bad) fprintf(stderr, "  level %u: %u of %u texels wrong\n", l, bad, w * h);
    return !bad;
}

/* ------------------------------------------------------------ the switch */

static void unreported(u32 opts)
{
    const char *x;
    GLint v = 5;
    setup_opts = opts;
    if (setup(64, 64, GL_DRV_COLOR_BGRA8, 24, 8)) { CHECK(0); return; }
    x = (const char *)G(GetString)(GL_EXTENSIONS);
    CHECK(!strstr(x, "GL_EXT_paletted_texture") && !strstr(x, "GL_EXT_shared_texture_palette"));
    /* the names that give way to them are named (caps.c GL_EXT_SW_GIVE) */
    CHECK(strstr(x, "GL_NV_blend_square ") && strstr(x, "GL_ARB_window_pos ") && strstr(x, "GL_SGIS_texture_lod "));
    CHECK(!gl_drv_get_proc("glColorTableEXT") && !gl_drv_get_proc("glColorSubTableEXT") &&
          !gl_drv_get_proc("glGetColorTableEXT") && !gl_drv_get_proc("glGetColorTableParameterivEXT") &&
          !gl_drv_get_proc("glGetColorTableParameterfvEXT"));
    G(BindTexture)(GL_TEXTURE_2D, 1);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 4, 4, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    CHECK(err() == GL_INVALID_VALUE);
    G(Enable)(GL_SHARED_TEXTURE_PALETTE_EXT);
    CHECK(err() == GL_INVALID_ENUM);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    G(GetTexLevelParameteriv)(GL_TEXTURE_2D, 0, GL_TEXTURE_INDEX_SIZE_EXT, &v);
    CHECK(err() == GL_INVALID_ENUM && v == 5);
    teardown();
}

/* the switch alone: the rows in force exactly while caps.c reports them
 * (exts[]; a pending row needs GL_OPT_EXT_TEST too) */
static void switch_only(void)
{
    const char *x;
    int named;
    setup_opts = GL_OPT_PAL;
    if (setup(64, 64, GL_DRV_COLOR_BGRA8, 24, 8)) { CHECK(0); return; }
    x = (const char *)G(GetString)(GL_EXTENSIONS);
    named = strstr(x, "GL_EXT_paletted_texture ") != NULL;
    printf("test_gl_pal: with PalTextures alone GL_EXT_paletted_texture is %s\n", named ? "reported" : "pending");
    CHECK(named == (gl_caps_has_ext("GL_EXT_paletted_texture") != 0));
    CHECK(named == (gl_drv_get_proc("glColorTableEXT") != NULL));
    CHECK((strstr(x, "GL_EXT_shared_texture_palette ") != NULL) == (gl_caps_has_ext("GL_EXT_shared_texture_palette") != 0));
    CHECKF(strlen(x) <= 999, "%u bytes", (unsigned)strlen(x));
    teardown();
}

static void offered(void)
{
    const char *x = (const char *)G(GetString)(GL_EXTENSIONS);
    CHECK(gl_drv_get_proc("glColorTableEXT") && gl_drv_get_proc("glColorSubTableEXT") &&
          gl_drv_get_proc("glGetColorTableEXT") && gl_drv_get_proc("glGetColorTableParameterivEXT") &&
          gl_drv_get_proc("glGetColorTableParameterfvEXT"));
    /* gl/design.md 7: the Unreal engine's renderers copy GL_EXTENSIONS into 1000 bytes */
    CHECKF(strlen(x) <= 999, "%u bytes", (unsigned)strlen(x));
    printf("test_gl_pal: GL_EXTENSIONS %u bytes with PalTextures on\n", (unsigned)strlen(x));
    /* reported (caps.c exts[]): both named, and three names give way to them with their features in force */
    if (strstr(x, "GL_EXT_paletted_texture ")) {
        CHECK(!strstr(x, "GL_NV_blend_square") && !strstr(x, "GL_ARB_window_pos") && !strstr(x, "GL_SGIS_texture_lod"));
        CHECK(strstr(x, "GL_SGIX_depth_texture ") && strstr(x, "GL_SGIX_shadow"));
        CHECK(gl_caps_has_ext("GL_NV_blend_square") && gl_caps_has_ext("GL_ARB_window_pos") &&
              gl_caps_has_ext("GL_SGIS_texture_lod"));
    }
    CHECK(!strstr(x, "GL_EXT_shared_texture_palette ") || strstr(x, "GL_EXT_paletted_texture "));
    G(Enable)(GL_SHARED_TEXTURE_PALETTE_EXT);
    CHECK(err() == GL_NO_ERROR && G(IsEnabled)(GL_SHARED_TEXTURE_PALETTE_EXT));
    G(Disable)(GL_SHARED_TEXTURE_PALETTE_EXT);
}

/* ------------------------------------------------------------ the chain */

static void chain(void)
{
    gl_pfn_ColorTableEXT ct = (gl_pfn_ColorTableEXT)gl_drv_get_proc("glColorTableEXT");
    gl_pfn_ColorSubTableEXT cst = (gl_pfn_ColorSubTableEXT)gl_drv_get_proc("glColorSubTableEXT");
    static u8 sub[5 * 3];
    u32 n0, i, j;
    if (!ct || !cst) { CHECK(0); return; }
    fill(tab, sizeof tab, 1);
    fill(tab2, sizeof tab2, 2);
    fill(ix, sizeof ix, 3);
    G(Enable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 10);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
    ct(GL_TEXTURE_2D, GL_RGBA, 256, GL_RGBA, GL_UNSIGNED_BYTE, tab);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 16, 16, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    CHECK(err() == GL_NO_ERROR && C->bound[0]->img[0].base == GL_BASE_INDEX && C->bound[0]->chain_hw == GL_TH_RGBA8);
    CHECK(C->stat.pal_conv == 0 && C->bound[0]->pal_conv == 0);    /* converted at the draw, not before */
    draw();
    CHECK(C->stat.pal_conv == 1 && chain_is(0, 16, 16, ix, tab, 256, GL_RGBA));
    CHECK(C->unit_on[0]);
    draw();
    CHECK(C->stat.pal_conv == 1);       /* the table stays: nothing converted */
    /* a sub-image of the current chain: converted at once */
    fill(sub, sizeof sub, 4);
    G(TexSubImage2D)(GL_TEXTURE_2D, 0, 6, 9, 5, 3, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, sub);
    for (j = 0; j < 3; j++)
        for (i = 0; i < 5; i++) ix[(9 + j) * 16 + 6 + i] = sub[j * 5 + i];
    G(Flush)();                         /* the 2D engine's copy carried out (fake.c) */
    CHECK(err() == GL_NO_ERROR && C->stat.pal_conv == 1 && chain_is(0, 16, 16, ix, tab, 256, GL_RGBA));
    /* a new table: converted at the next draw, as its base makes texels */
    ct(GL_TEXTURE_2D, GL_LUMINANCE_ALPHA, 64, GL_RGBA, GL_UNSIGNED_BYTE, tab2);
    CHECK(C->stat.pal_conv == 1);
    draw();
    CHECK(C->stat.pal_conv == 2 && chain_is(0, 16, 16, ix, tab2, 64, GL_LUMINANCE_ALPHA));
    /* a part of the table */
    cst(GL_TEXTURE_2D, 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, tab);
    memcpy(tab2 + 8 * 4, tab, 8 * 4);
    draw();
    CHECK(C->stat.pal_conv == 3 && chain_is(0, 16, 16, ix, tab2, 64, GL_LUMINANCE_ALPHA));
    /* the other bases */
    {
        static const GLenum b[4] = { GL_ALPHA, GL_LUMINANCE, GL_INTENSITY, GL_RGB };
        for (i = 0; i < 4; i++) {
            ct(GL_TEXTURE_2D, b[i], 16, GL_RGBA, GL_UNSIGNED_BYTE, tab);
            draw();
            CHECK(chain_is(0, 16, 16, ix, tab, 16, b[i]));
        }
    }
    /* a table changed while another texture is drawn: not converted till its own draw */
    n0 = C->stat.pal_conv;
    ct(GL_TEXTURE_2D, GL_RGBA, 256, GL_RGBA, GL_UNSIGNED_BYTE, tab2);
    G(BindTexture)(GL_TEXTURE_2D, 11);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    draw();
    CHECK(C->stat.pal_conv == n0);
    G(BindTexture)(GL_TEXTURE_2D, 10);
    draw();
    CHECK(C->stat.pal_conv == n0 + 1 && chain_is(0, 16, 16, ix, tab2, 256, GL_RGBA));
    /* a TIC entry of RGBA8 throughout: the chain is not made anew by a table's base */
    CHECK(C->bound[0]->chain_hw == GL_TH_RGBA8);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 4);
    G(Disable)(GL_TEXTURE_2D);
    {
        GLuint t[2] = { 10, 11 };
        G(DeleteTextures)(2, t);
    }
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ the shared table */

static void shared(void)
{
    gl_pfn_ColorTableEXT ct = (gl_pfn_ColorTableEXT)gl_drv_get_proc("glColorTableEXT");
    u32 k, n0;
    GLuint t[3] = { 20, 21, 22 };
    if (!ct) { CHECK(0); return; }
    fill(tab, sizeof tab, 5);
    fill(tab2, sizeof tab2, 6);
    fill(ix, sizeof ix, 7);
    G(Enable)(GL_TEXTURE_2D);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
    ct(GL_SHARED_TEXTURE_PALETTE_EXT, GL_RGB, 256, GL_RGBA, GL_UNSIGNED_BYTE, tab);
    G(Enable)(GL_SHARED_TEXTURE_PALETTE_EXT);
    for (k = 0; k < 3; k++) {
        G(BindTexture)(GL_TEXTURE_2D, t[k]);
        G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        if (k == 2) ct(GL_TEXTURE_2D, GL_RGBA, 256, GL_RGBA, GL_UNSIGNED_BYTE, tab2);     /* its own, not in force */
        G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 16, 16, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
        draw();
        CHECK(chain_is(0, 16, 16, ix, tab, 256, GL_RGB));
    }
    /* one change of the shared table: each texture once, at its draw */
    n0 = C->stat.pal_conv;
    ct(GL_SHARED_TEXTURE_PALETTE_EXT, GL_RGBA, 128, GL_RGBA, GL_UNSIGNED_BYTE, tab2);
    for (k = 0; k < 3; k++) {
        G(BindTexture)(GL_TEXTURE_2D, t[k]);
        draw();
        draw();
        CHECK(chain_is(0, 16, 16, ix, tab2, 128, GL_RGBA));
    }
    CHECK(C->stat.pal_conv == n0 + 3);
    /* the enable off: each texture's own table (texture 22's), the initial one for the others */
    G(Disable)(GL_SHARED_TEXTURE_PALETTE_EXT);
    {
        static const u8 white[4] = { 255, 255, 255, 255 };
        G(BindTexture)(GL_TEXTURE_2D, t[0]);
        draw();
        CHECK(chain_is(0, 16, 16, ix, white, 1, GL_RGBA));
        G(BindTexture)(GL_TEXTURE_2D, t[2]);
        draw();
        CHECK(chain_is(0, 16, 16, ix, tab2, 256, GL_RGBA));
    }
    /* GL_TEXTURE_BIT and GL_ENABLE_BIT keep the enable (G10) */
    G(Enable)(GL_SHARED_TEXTURE_PALETTE_EXT);
    G(PushAttrib)(GL_TEXTURE_BIT);
    G(Disable)(GL_SHARED_TEXTURE_PALETTE_EXT);
    G(PopAttrib)();
    CHECK(G(IsEnabled)(GL_SHARED_TEXTURE_PALETTE_EXT));
    G(PushAttrib)(GL_ENABLE_BIT);
    G(Disable)(GL_SHARED_TEXTURE_PALETTE_EXT);
    G(PopAttrib)();
    CHECK(G(IsEnabled)(GL_SHARED_TEXTURE_PALETTE_EXT));
    G(Disable)(GL_SHARED_TEXTURE_PALETTE_EXT);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 4);
    G(Disable)(GL_TEXTURE_2D);
    G(DeleteTextures)(3, t);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ levels */

static void levels(void)
{
    struct gl_texobj *t;
    GLint v = -1;
    u32 lines;
    fill(ix, sizeof ix, 8);
    G(BindTexture)(GL_TEXTURE_2D, 30);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 4, 4, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    G(TexImage2D)(GL_TEXTURE_2D, 1, GL_COLOR_INDEX8_EXT, 2, 2, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    G(TexImage2D)(GL_TEXTURE_2D, 2, GL_COLOR_INDEX8_EXT, 1, 1, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    t = C->bound[0];
    CHECK(err() == GL_NO_ERROR && gl_tex_complete(t));
    /* a level of another precision: incomplete */
    G(TexImage2D)(GL_TEXTURE_2D, 1, GL_COLOR_INDEX4_EXT, 2, 2, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    CHECK(err() == GL_NO_ERROR && !gl_tex_complete(t));
    G(TexImage2D)(GL_TEXTURE_2D, 1, GL_COLOR_INDEX8_EXT, 2, 2, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    CHECK(gl_tex_complete(t));
    /* a level of another base: incomplete */
    G(TexImage2D)(GL_TEXTURE_2D, 2, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, ix);
    CHECK(!gl_tex_complete(t));
    /* G12: GL_GENERATE_MIPMAP makes no levels below an index image, and says so once */
    G(TexParameteri)(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    CHECK(err() == GL_NO_ERROR);
    G(BindTexture)(GL_TEXTURE_2D, 31);
    G(TexParameteri)(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    lines = F.lines;
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 4, 4, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    G(GetTexLevelParameteriv)(GL_TEXTURE_2D, 1, GL_TEXTURE_WIDTH, &v);
    CHECK(err() == GL_NO_ERROR && v == 0 && F.lines == lines + 1 && strstr(F.last_line, "no levels generated"));
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, 4, 4, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, ix);
    CHECK(F.lines == lines + 1);
    /* an index image replaced by an RGBA one: its indices go */
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(C->bound[0]->img[0].idx == NULL && C->bound[0]->img[0].base == GL_BASE_RGBA);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 4);
    {
        GLuint n[2] = { 30, 31 };
        G(DeleteTextures)(2, n);
    }
    CHECK(err() == GL_NO_ERROR);
}

int main(void)
{
    u32 live;
    unreported(GL_OPT_EXT_TEST);        /* the rows pending, the switch off */
    unreported(0);
    switch_only();
    setup_opts = GL_OPT_EXT_TEST | GL_OPT_PAL;
    if (setup(64, 64, GL_DRV_COLOR_BGRA8, 24, 8)) { printf("test_gl_pal: setup failed\n"); return 1; }
    live = fake_live_bos();
    offered();
    chain();
    shared();
    levels();
    G(Finish)();
    CHECKF(fake_live_bos() == live, "%u buffers, %u before", fake_live_bos(), live);     /* the chains gone with them */
    teardown();
    return done("test_gl_pal");
}
