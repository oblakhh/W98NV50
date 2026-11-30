/* SPDX-License-Identifier: MIT */
/*
 * scenes_genmip.c - the scenes of GL 1.4's automatic mipmap generation
 * (docs/history/plans/gl14-plan.md WP6, section 5; GL 1.4 3.8.4, 3.8.8, 5.6,
 * appendix G.1): `genmip` (GL_SGIS_generate_mipmap).
 * Written against the GL API and judged against GL's rules (scenes_int.h).
 * A scene runs while the feature is given: version 14, or its row named in
 * GL_EXTENSIONS or pending under GL_OPT_EXT_TEST (gl-gpu, test_gl_scenes),
 * which glTexParameteri(GL_GENERATE_MIPMAP) probes; refused while 1.4 is
 * in force or the name is in GL_EXTENSIONS: a FAIL; refused otherwise:
 * "not offered" and no check.
 *
 * The levels are judged as the GL holds them (glGetTexImage, RGBA bytes by
 * table 6.1) and by their parameters (glGetTexLevelParameteriv): every
 * level from the base level + 1 to the last one 3.8.8 names has the size
 * the base level implies and its internal format, and each of its texels
 * lies within one 8-bit step of the box mean of its 2 x 2 (2 x 1, 2 x 2 x 2)
 * texels of the level before as read back (3.8.8 recommends a 2 x 2 box
 * filter and requires none: a level is judged by its own reduction, so the
 * rounding of the levels before does not add up; S3TC levels by the
 * encoder's bounds). gl/ reduces on the 2D engine within half a step (H8,
 * docs/hw/2d.md "Stretched blits") and on the CPU to the nearest.
 *
 * - genmip/state: GL_GENERATE_MIPMAP of every target (FALSE, a boolean
 *   through the four calls and both queries), GL_GENERATE_MIPMAP_HINT
 *   (GL_DONT_CARE, the three modes, others refused), inside glBegin.
 * - genmip/2d: 32 x 32 images of the six base formats (RGBA, RGB,
 *   luminance, alpha, intensity, luminance-alpha), random texels and
 *   texels among 0, 1, 254, 255; earlier levels replaced; the chain drawn
 *   under GL_NEAREST_MIPMAP_NEAREST at each level (complete, as given).
 * - genmip/1d, genmip/3d (16 x 8 x 4, 2 x 2 x 2 means), genmip/cube (each
 *   face's chain; a face re-specified changes its own levels only).
 * - genmip/subimage: glTexSubImage2D into the base level regenerates the
 *   whole chain; into another level nothing.
 * - genmip/copy: glCopyTexImage2D and glCopyTexSubImage2D of the base
 *   level from the colour buffer (RGB and luminance-alpha).
 * - genmip/base-level: GL_TEXTURE_BASE_LEVEL 1 and GL_TEXTURE_MAX_LEVEL 3:
 *   levels 2 and 3 from level 1, levels 0, 4, 5 as given; an image of
 *   level 0 generates nothing; the maximum level at the base level neither.
 * - genmip/npot-chain: 64 x 4, 4 x 64, 1 x 16 and 16 x 1 down to 1 x 1.
 * - genmip/depth: a depth texture's levels (GL 1.4's depth textures, while
 *   given): from glTexImage2D of floats and from glCopyTexSubImage2D of the
 *   depth buffer, judged by sampling each level as luminance (glGetTexImage
 *   cannot read depth, 6.1.4) against the model's chain of 2 x 2 means,
 *   their size, internal format and depth size.
 * - genmip/s3tc: each S3TC format (while GL_EXT_texture_compression_s3tc
 *   is given): an image glTexImage2D encodes, its blocks given again
 *   through glCompressedTexImage2D, a block replaced by
 *   glCompressedTexSubImage2D: compressed levels of the format, decoded
 *   within the encoder's bounds of the box mean.
 * - genmip/footprint: base levels of 16384 texels or more, where gl/
 *   makes only a sub-image's footprint again: a 128 x 128 luminance-alpha
 *   and a 128 x 128 DXT5 level (sub-images at odd offsets, at the far
 *   corner, 2 x 2 at the origin), a 32 x 32 x 16 RGBA8 3D level, every
 *   chain judged after each sub-image.
 * - genmip/proxy: a proxy's levels are never generated (3.8.8), the bound
 *   texture untouched; a proxy has no parameters.
 * - genmip/flag-off: no generation without the flag; setting it computes
 *   nothing; an image without pixels defines the levels (undefined
 *   texels) and a later glTexSubImage2D fills them.
 * - genmip/attrib: GL_TEXTURE_BIT and GL_HINT_BIT.
 * - genmip/list: glTexParameter and glHint compiled, not executed;
 *   glTexImage2D from a list generates.
 *
 * No C runtime (gltest links none): the loops are the scene's own.
 */
#include "scenes_int.h"
#include <string.h>                     /* memcpy, memset, memcmp: hal32/crt.c in gltest */

#define MAXT (128 * 128 * 4)            /* the largest image here: 128 x 128 RGBA, 32 x 32 x 16 RGBA */

static unsigned char img_a[MAXT], img_b[MAXT], img_c[MAXT], lv_p[MAXT], lv_q[MAXT];
static int touched;                     /* a scene changed the default textures' flags or the hint */

static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

/* the feature taken: glTexParameteri(GL_GENERATE_MIPMAP) of a 2D texture */
static int given(struct gls *e)
{
    GLuint t = 1699;
    GLenum r;
    err(e);
    e->gl.BindTexture(GL_TEXTURE_2D, t);
    e->gl.TexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    r = err(e);
    e->gl.BindTexture(GL_TEXTURE_2D, 0);
    e->gl.DeleteTextures(1, &t);
    if (r == GL_NO_ERROR) return 1;
    if (e->core >= 14 || gls_has_ext(e, "GL_SGIS_generate_mipmap")) {
        gls_say(e, 0, "GL_GENERATE_MIPMAP", "refused (%x) while %s is in force", r,
                e->core >= 14 ? "GL 1.4" : "GL_SGIS_generate_mipmap");
        return 0;
    }
    gls_note(e, "not offered: GL_SGIS_generate_mipmap");
    return 0;
}

static int has_3d(struct gls *e) { return e->core >= 12 && e->gl.TexImage3D; }
static int has_cube(struct gls *e) { return e->core >= 13 || gls_has_ext(e, "GL_ARB_texture_cube_map"); }
static int has_lod(struct gls *e) { return e->core >= 12 || gls_has_ext(e, "GL_SGIS_texture_lod"); }

static unsigned rng;
static unsigned char rnd8(void)
{
    rng = rng * 1664525u + 1013904223u;
    return (unsigned char)(rng >> 24);
}

/* n bytes: random over the whole range, or (ends) among 0, 1, 254, 255 */
static void fill(unsigned char *p, int n, unsigned seed, int ends)
{
    static const unsigned char e4[4] = { 0, 1, 254, 255 };
    int i;
    rng = seed * 2654435761u + 7u;
    for (i = 0; i < n; i++) p[i] = ends ? e4[rnd8() >> 6] : rnd8();
}

static int mini(int v, int k) { return v >> k ? v >> k : 1; }

static GLint lvparam(struct gls *e, GLenum target, int l, GLenum pname)
{
    GLint v = -7;
    e->gl.GetTexLevelParameteriv(target, l, pname, &v);
    return v;
}

static GLint tparam(struct gls *e, GLenum target, GLenum pname)
{
    GLint v = -7;
    e->gl.GetTexParameteriv(target, pname, &v);
    return v;
}

/* ------------------------------------------------------------ judging a chain */

struct chain_res {
    int levels, bad_size, bad_texel, worst;     /* worst: the largest distance from a mean, in 1/8 steps */
    double sq;                                  /* the squared distances (steps), over n components */
    int n;
    int first_l, first_x, first_y, first_got, first_want8;
};

/* level l of target as RGBA bytes (a 3D level's slices one after the other) */
static void get_level(struct gls *e, GLenum target, int l, unsigned char *o, int bytes)
{
    memset(o, 0x5a, (size_t)bytes);
    e->gl.GetTexImage(target, l, GL_RGBA, GL_UNSIGNED_BYTE, o);
}

/* Levels from+1 .. to of target (`get` the image target: a cube map's
 * face), level from being w x h x d (d 1 but for 3D; h 1 for 1D): each
 * the size the level before implies, internal format `internal` (0: not
 * checked), each texel within tol8 / 8 steps of the box mean of the level
 * before as read back; `s3tc`: compressed levels */
static void judge_chain(struct gls *e, GLenum target, int dims, int from, int to, int w, int h, int d, GLint internal,
                        int tol8, int s3tc, struct chain_res *r)
{
    unsigned char *p = lv_p, *q = lv_q, *t;
    int l, k;
    memset(r, 0, sizeof *r);
    r->first_l = -1;
    get_level(e, target, from, p, w * h * d * 4);
    for (l = from + 1, k = 1; l <= to; l++, k++) {
        int pw = mini(w, k - 1), ph = mini(h, k - 1), pd = mini(d, k - 1);
        int lw = mini(w, k), lh = mini(h, k), ld = mini(d, k), fx = pw / lw, fy = ph / lh, fz = pd / ld, n = fx * fy * fz;
        int x, y, z, c, i, j, m;
        r->levels++;
        if (lvparam(e, target, l, GL_TEXTURE_WIDTH) != lw || lvparam(e, target, l, GL_TEXTURE_HEIGHT) != lh ||
            (dims == 3 && lvparam(e, target, l, GL_TEXTURE_DEPTH) != ld) ||
            (internal && lvparam(e, target, l, GL_TEXTURE_INTERNAL_FORMAT) != internal) ||
            (s3tc && lvparam(e, target, l, GL_TEXTURE_COMPRESSED) != GL_TRUE))
            r->bad_size++;
        get_level(e, target, l, q, lw * lh * ld * 4);
        for (z = 0; z < ld; z++)
            for (y = 0; y < lh; y++)
                for (x = 0; x < lw; x++)
                    for (c = 0; c < 4; c++) {
                        int sum = 0, got = q[((z * lh + y) * lw + x) * 4 + c], dist;
                        for (m = 0; m < fz; m++)
                            for (j = 0; j < fy; j++)
                                for (i = 0; i < fx; i++)
                                    sum += p[(((z * fz + m) * ph + y * fy + j) * pw + x * fx + i) * 4 + c];
                        dist = got * n * 8 - sum * 8;
                        if (dist < 0) dist = -dist;
                        dist /= n;
                        r->sq += (double)dist * dist / 64.0;
                        r->n++;
                        if (dist > r->worst) r->worst = dist;
                        if (dist > tol8) {
                            if (!r->bad_texel++) {
                                r->first_l = l;
                                r->first_x = x;
                                r->first_y = y;
                                r->first_got = got;
                                r->first_want8 = sum * 8 / n;
                            }
                        }
                    }
        t = p;
        p = q;
        q = t;
    }
}

static void say_chain(struct gls *e, const struct chain_res *r, const char *what, const char *how)
{
    if (r->bad_texel)
        gls_say(e, !r->bad_size && !r->bad_texel, what,
                "%s: %d levels, %d of a wrong size or format, %d components beyond the tolerance (the first level %d "
                "(%d, %d): %d, the mean %d/8; the worst %d/8 steps)", how, r->levels, r->bad_size, r->bad_texel,
                r->first_l, r->first_x, r->first_y, r->first_got, r->first_want8, r->worst);
    else
        gls_say(e, !r->bad_size && !r->bad_texel && r->levels > 0, what,
                "%s: %d levels, %d of a wrong size or format, every component within the tolerance (the worst %d/8 "
                "steps)", how, r->levels, r->bad_size, r->worst);
}

/* the last level of a w x h x d base level at `base` */
static int last_of(int base, int w, int h, int d)
{
    int m = w > h ? w : h, n = 0;
    if (d > m) m = d;
    while (m > 1) {
        m >>= 1;
        n++;
    }
    return base + n;
}

static void flag(struct gls *e, GLenum target, int on)
{
    e->gl.TexParameteri(target, GL_GENERATE_MIPMAP, on ? GL_TRUE : GL_FALSE);
}

/* ------------------------------------------------------------ genmip/state */

static void s_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLenum targets[4];
    const char *tname[4] = { "GL_TEXTURE_1D", "GL_TEXTURE_2D", "GL_TEXTURE_3D", "GL_TEXTURE_CUBE_MAP" };
    int nt = 0, i, bad = 0, ti[4];
    GLint v;
    GLfloat f;
    if (!given(e)) return;
    touched = 1;
    targets[nt] = GL_TEXTURE_1D; ti[nt++] = 0;
    targets[nt] = GL_TEXTURE_2D; ti[nt++] = 1;
    if (has_3d(e)) { targets[nt] = GL_TEXTURE_3D; ti[nt++] = 2; }
    if (has_cube(e)) { targets[nt] = GL_TEXTURE_CUBE_MAP; ti[nt++] = 3; }
    for (i = 0; i < nt; i++) {
        GLenum t = targets[i];
        GLint p5 = 5;
        GLfloat one = 1.0f, quarter = 0.25f;
        int b0 = bad;
        g->BindTexture(t, 0);
        bad += tparam(e, t, GL_GENERATE_MIPMAP) != GL_FALSE;                  /* table 6.15 */
        g->TexParameteri(t, GL_GENERATE_MIPMAP, GL_TRUE);
        bad += tparam(e, t, GL_GENERATE_MIPMAP) != GL_TRUE;
        g->TexParameterf(t, GL_GENERATE_MIPMAP, 0.0f);
        bad += tparam(e, t, GL_GENERATE_MIPMAP) != GL_FALSE;
        g->TexParameteriv(t, GL_GENERATE_MIPMAP, &p5);                        /* any value but 0: TRUE */
        bad += tparam(e, t, GL_GENERATE_MIPMAP) != GL_TRUE;
        g->TexParameterfv(t, GL_GENERATE_MIPMAP_SGIS, &quarter);              /* rounds to 0 (Mesa) */
        bad += tparam(e, t, GL_GENERATE_MIPMAP) != GL_FALSE;
        g->TexParameterfv(t, GL_GENERATE_MIPMAP, &one);
        f = -1.0f;
        g->GetTexParameterfv(t, GL_GENERATE_MIPMAP_SGIS, &f);
        bad += f != 1.0f;
        g->TexParameteri(t, GL_GENERATE_MIPMAP, GL_FALSE);
        bad += err(e) != GL_NO_ERROR;
        if (bad != b0) gls_note(e, "%s: %d answers wrong", tname[ti[i]], bad - b0);
    }
    gls_say(e, bad == 0, "GL_GENERATE_MIPMAP", "FALSE on every target, set and answered through the four calls and both "
            "queries: %d wrong", bad);
    /* the hint (5.6, table 6.26) */
    bad = 0;
    v = -7;
    g->GetIntegerv(GL_GENERATE_MIPMAP_HINT, &v);
    bad += v != GL_DONT_CARE;
    g->Hint(GL_GENERATE_MIPMAP_HINT, GL_FASTEST);
    g->GetIntegerv(GL_GENERATE_MIPMAP_HINT_SGIS, &v);
    bad += v != GL_FASTEST;
    g->Hint(GL_GENERATE_MIPMAP_HINT_SGIS, GL_NICEST);
    g->GetIntegerv(GL_GENERATE_MIPMAP_HINT, &v);
    bad += v != GL_NICEST;
    bad += err(e) != GL_NO_ERROR;
    g->Hint(GL_GENERATE_MIPMAP_HINT, GL_LINEAR);
    gls_expect_error(e, GL_INVALID_ENUM, "glHint(GL_GENERATE_MIPMAP_HINT, GL_LINEAR)");
    g->GetIntegerv(GL_GENERATE_MIPMAP_HINT, &v);
    bad += v != GL_NICEST;
    g->Hint(GL_GENERATE_MIPMAP_HINT, GL_DONT_CARE);
    gls_say(e, bad == 0 && err(e) == GL_NO_ERROR, "GL_GENERATE_MIPMAP_HINT", "GL_DONT_CARE, then GL_FASTEST and "
            "GL_NICEST kept; a mode refused keeps it: %d wrong", bad);
    g->Begin(GL_POINTS);
    g->TexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glTexParameteri(GL_GENERATE_MIPMAP) inside glBegin");
    v = tparam(e, GL_TEXTURE_2D, GL_GENERATE_MIPMAP);
    gls_say(e, v == GL_FALSE, "GL_GENERATE_MIPMAP", "unchanged by the call inside glBegin: %d", (int)v);
    err(e);
}

/* ------------------------------------------------------------ genmip/2d */

/* a quad over [x, x + 8)^2 whose 8 pixels cover 8 x 2^l texels of the
 * bound 2D texture of side `side`: level l under GL_NEAREST_MIPMAP_NEAREST */
static void level_quad(struct gls *e, int x, int y, int l, int side)
{
    const struct gls_gl *g = &e->gl;
    GLfloat s1 = (GLfloat)(8 << l) / (GLfloat)side;
    g->Begin(GL_QUADS);
    g->TexCoord2f(0, 0); g->Vertex2f((GLfloat)x, (GLfloat)y);
    g->TexCoord2f(s1, 0); g->Vertex2f((GLfloat)(x + 8), (GLfloat)y);
    g->TexCoord2f(s1, s1); g->Vertex2f((GLfloat)(x + 8), (GLfloat)(y + 8));
    g->TexCoord2f(0, s1); g->Vertex2f((GLfloat)x, (GLfloat)(y + 8));
    g->End();
}

static void s_2d(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { GLint internal; GLenum fmt; int nc; const char *name; } fm[6] = {
        { GL_RGBA8, GL_RGBA, 4, "GL_RGBA8" },
        { GL_RGB8, GL_RGB, 3, "GL_RGB8" },
        { GL_LUMINANCE8, GL_LUMINANCE, 1, "GL_LUMINANCE8" },
        { GL_ALPHA8, GL_ALPHA, 1, "GL_ALPHA8" },
        { GL_INTENSITY8, GL_LUMINANCE, 1, "GL_INTENSITY8" },
        { GL_LUMINANCE8_ALPHA8, GL_LUMINANCE_ALPHA, 2, "GL_LUMINANCE8_ALPHA8" },
    };
    GLuint name = 1700;
    struct chain_res r;
    int f, ends, l;
    if (!given(e)) return;
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->BindTexture(GL_TEXTURE_2D, name);
    for (f = 0; f < 6; f++)
        for (ends = 0; ends < 2; ends++) {
            fill(img_a, 32 * 32 * fm[f].nc, (unsigned)(f * 2 + ends + 1), ends);
            flag(e, GL_TEXTURE_2D, 1);
            g->TexImage2D(GL_TEXTURE_2D, 0, fm[f].internal, 32, 32, 0, fm[f].fmt, GL_UNSIGNED_BYTE, img_a);
            gls_expect_error(e, GL_NO_ERROR, "glTexImage2D with GL_GENERATE_MIPMAP");
            judge_chain(e, GL_TEXTURE_2D, 2, 0, 5, 32, 32, 1, fm[f].internal, 8, 0, &r);
            say_chain(e, &r, fm[f].name, ends ? "32x32 of 0, 1, 254, 255" : "32x32 random");
        }
    /* the levels given before are replaced; the chain is complete and
     * samples each level as generated: one colour, every level the same */
    flag(e, GL_TEXTURE_2D, 0);
    for (l = 0; l < 6; l++) {
        int n = 32 >> l, i;
        for (i = 0; i < n * n; i++) {
            img_a[i * 4] = (unsigned char)(20 + 30 * l);
            img_a[i * 4 + 1] = 255;
            img_a[i * 4 + 2] = 0;
            img_a[i * 4 + 3] = 255;
        }
        g->TexImage2D(GL_TEXTURE_2D, l, GL_RGBA8, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    }
    flag(e, GL_TEXTURE_2D, 1);
    {
        int i;
        for (i = 0; i < 32 * 32; i++) {
            img_a[i * 4] = 64;
            img_a[i * 4 + 1] = 128;
            img_a[i * 4 + 2] = 192;
            img_a[i * 4 + 3] = 255;
        }
    }
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    gls_clear_to(e, 0, 0, 0, 255);
    for (l = 0; l < 6; l++) {
        static const double want[4] = { 64 / 255.0, 128 / 255.0, 192 / 255.0, 1 };
        int x = 2 + l * 10, y = 4, xx, yy;
        if (x + 8 > e->w) break;
        level_quad(e, x, y, l, 32);
        for (yy = y; yy < y + 8; yy++)
            for (xx = x; xx < x + 8; xx++) gls_m_set(e, xx, yy, want, 1);
    }
    gls_check(e, "levels 0 to 5 drawn under GL_NEAREST_MIPMAP_NEAREST: each generated from the base level, "
                 "replacing the levels given before (complete)");
    g->Disable(GL_TEXTURE_2D);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ genmip/1d, 3d, cube */

static void s_1d(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1701;
    struct chain_res r;
    if (!given(e)) return;
    g->BindTexture(GL_TEXTURE_1D, name);
    flag(e, GL_TEXTURE_1D, 1);
    fill(img_a, 64 * 4, 31, 0);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_RGBA8, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    judge_chain(e, GL_TEXTURE_1D, 1, 0, 6, 64, 1, 1, GL_RGBA8, 8, 0, &r);
    say_chain(e, &r, "glTexImage1D", "64 RGBA8 texels");
    fill(img_a, 64, 32, 0);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_LUMINANCE8, 64, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, img_a);
    judge_chain(e, GL_TEXTURE_1D, 1, 0, 6, 64, 1, 1, GL_LUMINANCE8, 8, 0, &r);
    say_chain(e, &r, "glTexImage1D", "64 GL_LUMINANCE8 texels");
    fill(img_b, 16 * 4, 33, 0);
    g->TexSubImage1D(GL_TEXTURE_1D, 0, 24, 16, GL_LUMINANCE, GL_UNSIGNED_BYTE, img_b);
    judge_chain(e, GL_TEXTURE_1D, 1, 0, 6, 64, 1, 1, GL_LUMINANCE8, 8, 0, &r);
    say_chain(e, &r, "glTexSubImage1D", "16 texels at 24 of the base level");
    g->BindTexture(GL_TEXTURE_1D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

static void s_3d(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1702;
    struct chain_res r;
    if (!given(e)) return;
    if (!has_3d(e)) {
        gls_note(e, "not offered: 3D textures (GL 1.2)");
        return;
    }
    g->BindTexture(GL_TEXTURE_3D, name);
    flag(e, GL_TEXTURE_3D, 1);
    fill(img_a, 16 * 8 * 4 * 4, 41, 0);
    g->TexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, 16, 8, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    gls_expect_error(e, GL_NO_ERROR, "glTexImage3D 16 x 8 x 4");
    judge_chain(e, GL_TEXTURE_3D, 3, 0, 4, 16, 8, 4, GL_RGBA8, 8, 0, &r);
    say_chain(e, &r, "glTexImage3D", "16x8x4 RGBA8, 2 x 2 x 2 means");
    fill(img_b, 4 * 4 * 2 * 4, 42, 1);
    g->TexSubImage3D(GL_TEXTURE_3D, 0, 4, 2, 1, 4, 4, 2, GL_RGBA, GL_UNSIGNED_BYTE, img_b);
    judge_chain(e, GL_TEXTURE_3D, 3, 0, 4, 16, 8, 4, GL_RGBA8, 8, 0, &r);
    say_chain(e, &r, "glTexSubImage3D", "4x4x2 at (4, 2, 1) of the base level");
    fill(img_a, 8 * 8 * 8 * 2, 43, 0);
    g->TexImage3D(GL_TEXTURE_3D, 0, GL_LUMINANCE8_ALPHA8, 8, 8, 8, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, img_a);
    judge_chain(e, GL_TEXTURE_3D, 3, 0, 3, 8, 8, 8, GL_LUMINANCE8_ALPHA8, 8, 0, &r);
    say_chain(e, &r, "glTexImage3D", "8x8x8 GL_LUMINANCE8_ALPHA8");
    g->BindTexture(GL_TEXTURE_3D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

static void s_cube(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1703;
    struct chain_res r;
    int f, bad = 0;
    if (!given(e)) return;
    if (!has_cube(e)) {
        gls_note(e, "not offered: cube maps");
        return;
    }
    g->BindTexture(GL_TEXTURE_CUBE_MAP, name);
    flag(e, GL_TEXTURE_CUBE_MAP, 1);
    for (f = 0; f < 6; f++) {
        fill(img_a, 16 * 16 * 4, (unsigned)(50 + f), 0);
        g->TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + (GLenum)f, 0, GL_RGBA8, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                      img_a);
    }
    gls_expect_error(e, GL_NO_ERROR, "six faces with GL_GENERATE_MIPMAP");
    for (f = 0; f < 6; f++) {
        judge_chain(e, GL_TEXTURE_CUBE_MAP_POSITIVE_X + (GLenum)f, 2, 0, 4, 16, 16, 1, GL_RGBA8, 8, 0, &r);
        bad += r.bad_size + r.bad_texel + (r.levels != 4);
    }
    gls_say(e, bad == 0, "six faces", "each face's levels 1 to 4 from its base level: %d wrong", bad);
    /* +Y's base level changed: its levels, no other face's */
    get_level(e, GL_TEXTURE_CUBE_MAP_POSITIVE_X, 2, img_c, 4 * 4 * 4);
    get_level(e, GL_TEXTURE_CUBE_MAP_NEGATIVE_Z, 1, img_c + 64, 8 * 8 * 4);
    fill(img_b, 8 * 8 * 4, 60, 1);
    g->TexSubImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_Y, 0, 4, 4, 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, img_b);
    judge_chain(e, GL_TEXTURE_CUBE_MAP_POSITIVE_Y, 2, 0, 4, 16, 16, 1, GL_RGBA8, 8, 0, &r);
    say_chain(e, &r, "+Y", "glTexSubImage2D of +Y's base level");
    get_level(e, GL_TEXTURE_CUBE_MAP_POSITIVE_X, 2, img_a, 4 * 4 * 4);
    get_level(e, GL_TEXTURE_CUBE_MAP_NEGATIVE_Z, 1, img_a + 64, 8 * 8 * 4);
    gls_say(e, !memcmp(img_a, img_c, 64 + 256), "+X, -Z", "their levels unchanged by +Y's base level");
    g->BindTexture(GL_TEXTURE_CUBE_MAP, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ genmip/depth */

static GLfloat zl[5][16 * 16];

/* the model's levels 1 .. 4 of zl[0] (16 x 16): each the mean of its 2 x 2 */
static void zchain(void)
{
    int l, i, j;
    for (l = 1; l < 5; l++) {
        int n = 16 >> l, p = n * 2;
        for (j = 0; j < n; j++)
            for (i = 0; i < n; i++)
                zl[l][j * n + i] = (GLfloat)(((double)zl[l - 1][2 * j * p + 2 * i] + zl[l - 1][2 * j * p + 2 * i + 1] +
                                               zl[l - 1][(2 * j + 1) * p + 2 * i] + zl[l - 1][(2 * j + 1) * p + 2 * i + 1]) / 4.0);
    }
}

/* every level of the bound 16 x 16 depth texture drawn as luminance, one
 * pixel a texel (level l: 16 >> l pixels over the texture, lambda l), the
 * model zl; the levels' parameters */
static void zjudge(struct gls *e, const char *what)
{
    const struct gls_gl *g = &e->gl;
    int l, i, j, x = 1, bad = 0;
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    gls_clear_to(e, 0, 0, 0, 0);
    for (l = 0; l < 5; l++) {
        int n = 16 >> l;
        g->Begin(GL_QUADS);
        g->TexCoord2f(0, 0); g->Vertex2f((GLfloat)x, 1);
        g->TexCoord2f(1, 0); g->Vertex2f((GLfloat)(x + n), 1);
        g->TexCoord2f(1, 1); g->Vertex2f((GLfloat)(x + n), (GLfloat)(1 + n));
        g->TexCoord2f(0, 1); g->Vertex2f((GLfloat)x, (GLfloat)(1 + n));
        g->End();
        for (j = 0; j < n; j++)
            for (i = 0; i < n; i++) {
                double v = zl[l][j * n + i], c[4];
                c[0] = c[1] = c[2] = v;
                c[3] = 1;
                gls_m_set(e, x + i, 1 + j, c, 2);
            }
        x += n + 1;
        if (lvparam(e, GL_TEXTURE_2D, l, GL_TEXTURE_WIDTH) != n || lvparam(e, GL_TEXTURE_2D, l, GL_TEXTURE_HEIGHT) != n ||
            lvparam(e, GL_TEXTURE_2D, l, GL_TEXTURE_INTERNAL_FORMAT) != GL_DEPTH_COMPONENT ||
            lvparam(e, GL_TEXTURE_2D, l, GL_TEXTURE_DEPTH_SIZE) <= 0)
            bad++;
    }
    g->Disable(GL_TEXTURE_2D);
    gls_say(e, bad == 0 && err(e) == GL_NO_ERROR, what, "levels 1 to 4 defined as the base level (size, "
            "GL_DEPTH_COMPONENT, a depth size): %d wrong", bad);
    gls_check(e, what);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

static void s_depth(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1714;
    GLenum r;
    int i;
    if (!given(e)) return;
    g->BindTexture(GL_TEXTURE_2D, name);
    flag(e, GL_TEXTURE_2D, 1);
    rng = 99;
    for (i = 0; i < 16 * 16; i++) zl[0][i] = (GLfloat)rnd8() / 255.0f * 0.75f + (GLfloat)rnd8() / 65280.0f;
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 16, 16, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zl[0]);
    r = err(e);
    if (r != GL_NO_ERROR) {
        if (e->core >= 14 || gls_has_ext(e, "GL_ARB_depth_texture"))
            gls_say(e, 0, "glTexImage2D(GL_DEPTH_COMPONENT)", "refused (%x) while depth textures are in force", r);
        else
            gls_note(e, "not offered: depth textures (GL_ARB_depth_texture)");
        g->BindTexture(GL_TEXTURE_2D, 0);
        g->DeleteTextures(1, &name);
        return;
    }
    zchain();
    zjudge(e, "glTexImage2D of 16 x 16 depths: levels 1 to 4 the 2 x 2 means, sampled as luminance");
    if (e->dbits) {
        /* the base level from the depth buffer: a sloped quad over a clear */
        g->MatrixMode(GL_PROJECTION);
        g->LoadIdentity();
        g->Ortho(0.0, e->w, 0.0, e->h, 1.0, -1.0);
        g->MatrixMode(GL_MODELVIEW);
        g->ClearDepth(0.25);
        g->Clear(GL_DEPTH_BUFFER_BIT);
        g->ClearDepth(1.0);
        g->Enable(GL_DEPTH_TEST);
        g->DepthFunc(GL_ALWAYS);
        g->Begin(GL_QUADS);
        g->Vertex3f(3, 2, -0.8f); g->Vertex3f(17, 2, 0.6f); g->Vertex3f(17, 13, 0.6f); g->Vertex3f(3, 13, -0.8f);
        g->End();
        g->Disable(GL_DEPTH_TEST);
        g->DepthFunc(GL_LESS);
        g->MatrixMode(GL_PROJECTION);
        g->LoadIdentity();
        g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
        g->MatrixMode(GL_MODELVIEW);
        g->PixelStorei(GL_PACK_ALIGNMENT, 4);
        g->ReadPixels(2, 1, 16, 16, GL_DEPTH_COMPONENT, GL_FLOAT, zl[0]);
        g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2, 1, 16, 16);
        gls_expect_error(e, GL_NO_ERROR, "glCopyTexSubImage2D of the depth buffer into the base level");
        zchain();
        zjudge(e, "glCopyTexSubImage2D of the depth buffer into the base level: the levels generated again");
    }
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    gls_clear_to(e, 0, 0, 0, 0);
    err(e);
}

/* ------------------------------------------------------------ genmip/subimage */

static void s_subimage(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1704;
    struct chain_res r;
    if (!given(e)) return;
    g->BindTexture(GL_TEXTURE_2D, name);
    flag(e, GL_TEXTURE_2D, 1);
    fill(img_a, 32 * 32 * 4, 70, 0);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    fill(img_b, 8 * 8 * 4, 71, 1);
    g->TexSubImage2D(GL_TEXTURE_2D, 0, 8, 16, 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, img_b);
    judge_chain(e, GL_TEXTURE_2D, 2, 0, 5, 32, 32, 1, GL_RGBA8, 8, 0, &r);
    say_chain(e, &r, "glTexSubImage2D", "8x8 at (8, 16) of the base level: the whole chain again");
    fill(img_b, 5 * 3 * 4, 72, 0);
    g->TexSubImage2D(GL_TEXTURE_2D, 0, 27, 29, 5, 3, GL_RGBA, GL_UNSIGNED_BYTE, img_b);
    judge_chain(e, GL_TEXTURE_2D, 2, 0, 5, 32, 32, 1, GL_RGBA8, 8, 0, &r);
    say_chain(e, &r, "glTexSubImage2D", "5x3 at (27, 29), the corner");
    /* another level: nothing generated from it */
    get_level(e, GL_TEXTURE_2D, 2, img_c, 8 * 8 * 4);
    memset(img_b, 7, 4 * 4 * 4);
    g->TexSubImage2D(GL_TEXTURE_2D, 1, 4, 4, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, img_b);
    get_level(e, GL_TEXTURE_2D, 2, img_a, 8 * 8 * 4);
    gls_say(e, !memcmp(img_a, img_c, 8 * 8 * 4) && err(e) == GL_NO_ERROR, "glTexSubImage2D of level 1",
            "level 2 unchanged (level 1 is not the base level)");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ genmip/copy */

/* the colour buffer: a background and scissored clears of the palette's
 * colours in 4 x 4 cells over [0, 32)^2 */
static void paint(struct gls *e, int seed)
{
    const struct gls_gl *g = &e->gl;
    int x, y;
    g->ClearColor(0.25f, 0.5f, 0.75f, 1.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);
    g->Enable(GL_SCISSOR_TEST);
    for (y = 0; y < 32; y += 4)
        for (x = 0; x < 32; x += 4) {
            int k = (x / 4 + y / 4 * 3 + seed) % 6;
            g->Scissor(x, y, 4, 4);
            g->ClearColor(gls_pal[k] / 255.0f, gls_pal[(k + 2) % 6] / 255.0f, gls_pal[(k + 4) % 6] / 255.0f, 1.0f);
            g->Clear(GL_COLOR_BUFFER_BIT);
        }
    g->Disable(GL_SCISSOR_TEST);
    g->Scissor(0, 0, e->w, e->h);
    g->ClearColor(0, 0, 0, 0);
}

static void s_copy(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1705;
    struct chain_res r;
    if (!given(e)) return;
    if (e->w < 40 || e->h < 40) {
        gls_note(e, "the drawable is smaller than 40 x 40");
        return;
    }
    g->BindTexture(GL_TEXTURE_2D, name);
    flag(e, GL_TEXTURE_2D, 1);
    paint(e, 0);
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 0, 0, 32, 32, 0);
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage2D");
    judge_chain(e, GL_TEXTURE_2D, 2, 0, 5, 32, 32, 1, GL_RGB8, 8, 0, &r);
    say_chain(e, &r, "glCopyTexImage2D", "GL_RGB8 32x32 from the colour buffer");
    paint(e, 3);
    g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 4, 8, 2, 6, 20, 16);
    judge_chain(e, GL_TEXTURE_2D, 2, 0, 5, 32, 32, 1, GL_RGB8, 8, 0, &r);
    say_chain(e, &r, "glCopyTexSubImage2D", "20x16 into (4, 8) of the base level");
    paint(e, 1);
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE8_ALPHA8, 0, 0, 32, 32, 0);
    judge_chain(e, GL_TEXTURE_2D, 2, 0, 5, 32, 32, 1, GL_LUMINANCE8_ALPHA8, 8, 0, &r);
    say_chain(e, &r, "glCopyTexImage2D", "GL_LUMINANCE8_ALPHA8 32x32 from the colour buffer");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    gls_clear_to(e, 0, 0, 0, 0);
    err(e);
}

/* ------------------------------------------------------------ genmip/base-level */

static void s_base_level(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1706;
    struct chain_res r;
    int l, i, bad = 0;
    if (!given(e)) return;
    if (!has_lod(e)) {
        gls_note(e, "not offered: GL_TEXTURE_BASE_LEVEL (GL 1.2)");
        return;
    }
    g->BindTexture(GL_TEXTURE_2D, name);
    for (l = 0; l < 6; l++) {           /* level l all of colour 30 l + 10 */
        int n = 32 >> l;
        memset(img_a, 30 * l + 10, (size_t)(n * n * 4));
        g->TexImage2D(GL_TEXTURE_2D, l, GL_RGBA8, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    }
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 1);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 3);
    flag(e, GL_TEXTURE_2D, 1);
    fill(img_a, 16 * 16 * 4, 80, 0);
    g->TexImage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    judge_chain(e, GL_TEXTURE_2D, 2, 1, 3, 16, 16, 1, GL_RGBA8, 8, 0, &r);
    say_chain(e, &r, "base level 1, maximum 3", "levels 2 and 3 from level 1");
    for (l = 0; l < 6; l += (l == 0 ? 4 : 1)) {       /* levels 0, 4, 5: as given */
        int n = 32 >> l;
        get_level(e, GL_TEXTURE_2D, l, img_b, n * n * 4);
        for (i = 0; i < n * n * 4; i++) bad += img_b[i] != (unsigned char)(30 * l + 10);
    }
    gls_say(e, bad == 0, "base level 1, maximum 3", "levels 0, 4 and 5 as given: %d bytes changed", bad);
    /* an image of level 0 (not the base level): nothing generated */
    get_level(e, GL_TEXTURE_2D, 2, img_c, 8 * 8 * 4);
    memset(img_a, 99, 32 * 32 * 4);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    get_level(e, GL_TEXTURE_2D, 2, img_b, 8 * 8 * 4);
    gls_say(e, !memcmp(img_b, img_c, 8 * 8 * 4), "glTexImage2D of level 0", "level 2 unchanged (the base level is 1)");
    /* the maximum level at the base level: nothing to generate */
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 1);
    fill(img_a, 16 * 16 * 4, 81, 0);
    g->TexSubImage2D(GL_TEXTURE_2D, 1, 0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    get_level(e, GL_TEXTURE_2D, 2, img_b, 8 * 8 * 4);
    gls_say(e, !memcmp(img_b, img_c, 8 * 8 * 4) && err(e) == GL_NO_ERROR, "maximum level 1 = base level 1",
            "level 2 unchanged by a new base level");
    /* base level 2 up to the end of the chain */
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 2);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 1000);
    fill(img_a, 8 * 8 * 4, 82, 1);
    g->TexImage2D(GL_TEXTURE_2D, 2, GL_RGBA8, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    judge_chain(e, GL_TEXTURE_2D, 2, 2, 5, 8, 8, 1, GL_RGBA8, 8, 0, &r);
    say_chain(e, &r, "base level 2", "levels 3 to 5 from level 2");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ genmip/npot-chain */

static void s_npot(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { int w, h; GLint internal; GLenum fmt; int nc; } sz[4] = {
        { 64, 4, GL_RGBA8, GL_RGBA, 4 }, { 4, 64, GL_RGB8, GL_RGB, 3 }, { 1, 16, GL_LUMINANCE8_ALPHA8,
        GL_LUMINANCE_ALPHA, 2 }, { 16, 1, GL_ALPHA8, GL_ALPHA, 1 },
    };
    GLuint name = 1707;
    struct chain_res r;
    char what[48];
    int i;
    if (!given(e)) return;
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (i = 0; i < 4; i++) {
        int q = last_of(0, sz[i].w, sz[i].h, 1), k = 0, v;
        g->BindTexture(GL_TEXTURE_2D, name);    /* a fresh object: a level keeps its image when level 0 changes */
        flag(e, GL_TEXTURE_2D, 1);
        fill(img_a, sz[i].w * sz[i].h * sz[i].nc, (unsigned)(90 + i), 0);
        g->TexImage2D(GL_TEXTURE_2D, 0, sz[i].internal, sz[i].w, sz[i].h, 0, sz[i].fmt, GL_UNSIGNED_BYTE, img_a);
        judge_chain(e, GL_TEXTURE_2D, 2, 0, q, sz[i].w, sz[i].h, 1, sz[i].internal, 8, 0, &r);
        /* "%dx%d" without the C library */
        v = sz[i].w;
        if (v >= 10) what[k++] = (char)('0' + v / 10);
        what[k++] = (char)('0' + v % 10);
        what[k++] = 'x';
        v = sz[i].h;
        if (v >= 10) what[k++] = (char)('0' + v / 10);
        what[k++] = (char)('0' + v % 10);
        what[k] = 0;
        say_chain(e, &r, what, "down to 1x1");
        /* nothing beyond the last level */
        gls_say(e, lvparam(e, GL_TEXTURE_2D, q + 1, GL_TEXTURE_WIDTH) == 0, what, "level %d not defined", q + 1);
        g->BindTexture(GL_TEXTURE_2D, 0);
        g->DeleteTextures(1, &name);
    }
    err(e);
}

/* ------------------------------------------------------------ genmip/s3tc */

static const struct { GLenum gl; int bytes; const char *name; } s3[4] = {
    { GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 8, "RGB DXT1" },
    { GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 8, "RGBA DXT1" },
    { GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 16, "DXT3" },
    { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16, "DXT5" },
};

static int s3_given(struct gls *e)
{
    static const unsigned char blk[8] = { 0x00, 0xf8, 0x1f, 0x00, 0xe4, 0xe4, 0xe4, 0xe4 };
    GLuint t = 1698;
    GLenum r;
    if (e->core < 13 || !e->gl.CompressedTexImage2D || !e->gl.GetCompressedTexImage) {
        gls_note(e, "not offered: compressed textures (GL 1.3)");
        return 0;
    }
    e->gl.BindTexture(GL_TEXTURE_2D, t);
    e->gl.CompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 4, 4, 0, 8, blk);
    r = err(e);
    e->gl.BindTexture(GL_TEXTURE_2D, 0);
    e->gl.DeleteTextures(1, &t);
    if (r == GL_NO_ERROR) return 1;
    gls_note(e, "not offered: GL_EXT_texture_compression_s3tc");
    return 0;
}

/* a 32 x 32 RGBA image whose colours lie on a line (x + y two steps a
 * texel: what a block's two endpoints keep within a sixth of its range,
 * at every level), opaque for DXT1, alpha the same ramp otherwise */
static void s3_image(unsigned char *p, int opaque)
{
    int x, y;
    for (y = 0; y < 32; y++)
        for (x = 0; x < 32; x++, p += 4) {
            int t = (x + y) * 2;
            p[0] = (unsigned char)(40 + t);
            p[1] = (unsigned char)(200 - t);
            p[2] = (unsigned char)(90 + t / 2);
            p[3] = (unsigned char)(opaque ? 255 : 250 - t);
        }
}

/* an S3TC chain: every component within 32 steps of the box mean of the
 * decoded level before, their mean squared distance at most 30 (the
 * bound of s3tc/encode for blocks of many colours on the card's decode;
 * 60 elsewhere) */
static void say_s3(struct gls *e, const struct chain_res *r, const char *what, const char *how)
{
    double mse = r->n ? r->sq / r->n : 0, bound = e->dxt_card ? 30.0 : 60.0;
    gls_say(e, !r->bad_size && !r->bad_texel && r->levels == 5 && mse <= bound, what,
            "%s: %d levels, %d of a wrong size, format or not compressed, %d components beyond 32 steps (the worst "
            "%d/8), the mean squared distance %d/100 (bound %d)", how, r->levels, r->bad_size, r->bad_texel, r->worst,
            (int)(mse * 100), (int)bound);
}

static void s_s3tc(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint names[2] = { 1708, 1709 };
    struct chain_res r;
    int f, tol8 = 8 * 32;
    if (!given(e) || !s3_given(e)) return;
    for (f = 0; f < 4; f++) {
        int bytes = 8 * 8 * s3[f].bytes;
        g->BindTexture(GL_TEXTURE_2D, names[0]);
        flag(e, GL_TEXTURE_2D, 1);
        s3_image(img_a, f < 2);
        g->TexImage2D(GL_TEXTURE_2D, 0, (GLint)s3[f].gl, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
        gls_expect_error(e, GL_NO_ERROR, "glTexImage2D into an S3TC format with GL_GENERATE_MIPMAP");
        judge_chain(e, GL_TEXTURE_2D, 2, 0, 5, 32, 32, 1, (GLint)s3[f].gl, tol8, 1, &r);
        say_s3(e, &r, s3[f].name, "glTexImage2D of a 32x32 image encoded");
        /* the same blocks through glCompressedTexImage2D */
        memset(img_b, 0, (size_t)bytes);
        g->GetCompressedTexImage(GL_TEXTURE_2D, 0, img_b);
        g->BindTexture(GL_TEXTURE_2D, names[1]);
        flag(e, GL_TEXTURE_2D, 1);
        g->CompressedTexImage2D(GL_TEXTURE_2D, 0, s3[f].gl, 32, 32, 0, bytes, img_b);
        gls_expect_error(e, GL_NO_ERROR, "glCompressedTexImage2D with GL_GENERATE_MIPMAP");
        judge_chain(e, GL_TEXTURE_2D, 2, 0, 5, 32, 32, 1, (GLint)s3[f].gl, tol8, 1, &r);
        say_s3(e, &r, s3[f].name, "glCompressedTexImage2D of its blocks");
        /* one block replaced: its 4x4 texels of one colour */
        g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 8, 12, 4, 4, s3[f].gl, s3[f].bytes, img_b + 3 * s3[f].bytes);
        gls_expect_error(e, GL_NO_ERROR, "glCompressedTexSubImage2D");
        judge_chain(e, GL_TEXTURE_2D, 2, 0, 5, 32, 32, 1, (GLint)s3[f].gl, tol8, 1, &r);
        say_s3(e, &r, s3[f].name, "glCompressedTexSubImage2D of a block at (8, 12)");
    }
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(2, names);
    err(e);
}

/* ------------------------------------------------------------ genmip/footprint */

/* an S3TC chain of `levels` levels judged as say_s3 judges one */
static void say_s3n(struct gls *e, const struct chain_res *r, int levels, const char *what, const char *how)
{
    double mse = r->n ? r->sq / r->n : 0, bound = e->dxt_card ? 30.0 : 60.0;
    gls_say(e, !r->bad_size && !r->bad_texel && r->levels == levels && mse <= bound, what,
            "%s: %d levels, %d of a wrong size, format or not compressed, %d components beyond 32 steps (the worst "
            "%d/8), the mean squared distance %d/100 (bound %d)", how, r->levels, r->bad_size, r->bad_texel, r->worst,
            (int)(mse * 100), (int)bound);
}

/* n texels of one RGBA colour */
static void solid(unsigned char *p, int n, int r, int g, int b, int a)
{
    int i;
    for (i = 0; i < n; i++, p += 4) {
        p[0] = (unsigned char)r;
        p[1] = (unsigned char)g;
        p[2] = (unsigned char)b;
        p[3] = (unsigned char)a;
    }
}

/* Base levels of 16384 texels or more, where gl/ makes a sub-image's
 * footprint again only (gl/genmip.c cpu_rect: the base level read back
 * over a box at an offset, as blocks, slice by slice; the small levels
 * from memory), each chain judged whole after every sub-image */
static void s_footprint(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint names[3] = { 1716, 1717, 1718 };
    struct chain_res r;
    int x, y;
    if (!given(e)) return;
    /* luminance-alpha, 128 x 128 */
    g->BindTexture(GL_TEXTURE_2D, names[0]);
    flag(e, GL_TEXTURE_2D, 1);
    fill(img_a, 128 * 128 * 2, 90, 0);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE8_ALPHA8, 128, 128, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, img_a);
    fill(img_b, 16 * 16 * 2, 91, 1);
    g->TexSubImage2D(GL_TEXTURE_2D, 0, 37, 21, 16, 16, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, img_b);
    gls_expect_error(e, GL_NO_ERROR, "glTexSubImage2D into a 128x128 GL_LUMINANCE8_ALPHA8 base level");
    judge_chain(e, GL_TEXTURE_2D, 2, 0, 7, 128, 128, 1, GL_LUMINANCE8_ALPHA8, 8, 0, &r);
    say_chain(e, &r, "glTexSubImage2D", "GL_LUMINANCE8_ALPHA8 16x16 at (37, 21) of a 128x128 base level");
    fill(img_b, 9 * 5 * 2, 92, 1);
    g->TexSubImage2D(GL_TEXTURE_2D, 0, 119, 123, 9, 5, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, img_b);
    judge_chain(e, GL_TEXTURE_2D, 2, 0, 7, 128, 128, 1, GL_LUMINANCE8_ALPHA8, 8, 0, &r);
    say_chain(e, &r, "glTexSubImage2D", "GL_LUMINANCE8_ALPHA8 9x5 at (119, 123), the far corner");
    /* DXT5, 128 x 128, greys of a small range (every block's colours on
     * one line, within the encoder's bounds): the first sub-image after the image makes the
     * whole chain, the next ones their footprint */
    if (s3_given(e)) {
        unsigned char *p = img_a;
        g->BindTexture(GL_TEXTURE_2D, names[1]);
        flag(e, GL_TEXTURE_2D, 1);
        for (y = 0; y < 128; y++)
            for (x = 0; x < 128; x++, p += 4) {
                p[0] = p[1] = p[2] = (unsigned char)(64 + (x + y) / 4);
                p[3] = (unsigned char)(255 - x / 2);
            }
        g->TexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 128, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                      img_a);
        solid(img_b, 16 * 8, 200, 200, 200, 255);
        g->TexSubImage2D(GL_TEXTURE_2D, 0, 40, 24, 16, 8, GL_RGBA, GL_UNSIGNED_BYTE, img_b);
        gls_expect_error(e, GL_NO_ERROR, "glTexSubImage2D into a 128x128 DXT5 base level");
        judge_chain(e, GL_TEXTURE_2D, 2, 0, 7, 128, 128, 1, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 8 * 32, 1, &r);
        say_s3n(e, &r, 7, "glTexSubImage2D", "DXT5 16x8 light grey at (40, 24) of a 128x128 base level");
        solid(img_b, 8 * 8, 24, 24, 24, 64);
        g->TexSubImage2D(GL_TEXTURE_2D, 0, 96, 64, 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, img_b);
        judge_chain(e, GL_TEXTURE_2D, 2, 0, 7, 128, 128, 1, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 8 * 32, 1, &r);
        say_s3n(e, &r, 7, "glTexSubImage2D", "DXT5 8x8 dark grey, alpha 64, at (96, 64)");
        solid(img_b, 2 * 2, 160, 160, 160, 160);
        g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, img_b);
        judge_chain(e, GL_TEXTURE_2D, 2, 0, 7, 128, 128, 1, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 8 * 32, 1, &r);
        say_s3n(e, &r, 7, "glTexSubImage2D", "DXT5 2x2 grey at the origin (its whole block grey)");
    }
    /* 3D, 32 x 32 x 16 RGBA8 */
    if (has_3d(e)) {
        g->BindTexture(GL_TEXTURE_3D, names[2]);
        flag(e, GL_TEXTURE_3D, 1);
        fill(img_a, 32 * 32 * 16 * 4, 93, 0);
        g->TexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, 32, 32, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
        fill(img_b, 5 * 7 * 3 * 4, 94, 1);
        g->TexSubImage3D(GL_TEXTURE_3D, 0, 10, 3, 2, 5, 7, 3, GL_RGBA, GL_UNSIGNED_BYTE, img_b);
        gls_expect_error(e, GL_NO_ERROR, "glTexSubImage3D into a 32x32x16 base level");
        judge_chain(e, GL_TEXTURE_3D, 3, 0, 5, 32, 32, 16, GL_RGBA8, 8, 0, &r);
        say_chain(e, &r, "glTexSubImage3D", "5x7x3 at (10, 3, 2) of a 32x32x16 base level");
        fill(img_b, 4 * 4 * 2 * 4, 95, 1);
        g->TexSubImage3D(GL_TEXTURE_3D, 0, 28, 28, 14, 4, 4, 2, GL_RGBA, GL_UNSIGNED_BYTE, img_b);
        judge_chain(e, GL_TEXTURE_3D, 3, 0, 5, 32, 32, 16, GL_RGBA8, 8, 0, &r);
        say_chain(e, &r, "glTexSubImage3D", "4x4x2 at (28, 28, 14), the far corner");
        g->BindTexture(GL_TEXTURE_3D, 0);
    }
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(3, names);
    err(e);
}

/* ------------------------------------------------------------ genmip/proxy */

static void s_proxy(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1710;
    GLint w0, w1, b1;
    if (!given(e)) return;
    g->BindTexture(GL_TEXTURE_2D, name);
    flag(e, GL_TEXTURE_2D, 1);
    fill(img_a, 32 * 32 * 4, 100, 0);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    get_level(e, GL_TEXTURE_2D, 1, img_c, 16 * 16 * 4);
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_RGBA8, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    w0 = lvparam(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH);
    w1 = lvparam(e, GL_PROXY_TEXTURE_2D, 1, GL_TEXTURE_WIDTH);
    b1 = lvparam(e, GL_TEXTURE_2D, 1, GL_TEXTURE_WIDTH);
    get_level(e, GL_TEXTURE_2D, 1, img_b, 16 * 16 * 4);
    gls_say(e, err(e) == GL_NO_ERROR && w0 == 64 && w1 == 0 && b1 == 16 && !memcmp(img_b, img_c, 16 * 16 * 4),
            "GL_PROXY_TEXTURE_2D", "level 0 recorded (%d), level 1 not generated (%d); the bound texture's level 1 "
            "unchanged (%d wide)", (int)w0, (int)w1, (int)b1);
    g->TexParameteri(GL_PROXY_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    gls_expect_error(e, GL_INVALID_ENUM, "glTexParameteri(GL_PROXY_TEXTURE_2D, GL_GENERATE_MIPMAP)");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ genmip/flag-off */

static void s_flag_off(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double white[4] = { 1, 1, 1, 1 };
    GLuint name = 1711;
    struct chain_res r;
    GLint w1, w5, f5;
    int xx, yy;
    if (!given(e)) return;
    g->BindTexture(GL_TEXTURE_2D, name);
    fill(img_a, 32 * 32 * 4, 110, 0);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    w1 = lvparam(e, GL_TEXTURE_2D, 1, GL_TEXTURE_WIDTH);
    gls_say(e, w1 == 0, "GL_GENERATE_MIPMAP FALSE", "level 1 not defined after level 0's image: %d", (int)w1);
    /* incomplete under a mipmapping filter: the unit is off (3.8.10) */
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    gls_clear_to(e, 0, 0, 0, 255);
    level_quad(e, 4, 4, 2, 32);
    for (yy = 4; yy < 12; yy++)
        for (xx = 4; xx < 12; xx++) gls_m_set(e, xx, yy, white, 1);
    gls_check(e, "the texture incomplete without the generated levels: the fragment's colour");
    g->Disable(GL_TEXTURE_2D);
    /* setting the flag computes nothing */
    flag(e, GL_TEXTURE_2D, 1);
    w1 = lvparam(e, GL_TEXTURE_2D, 1, GL_TEXTURE_WIDTH);
    gls_say(e, w1 == 0, "GL_GENERATE_MIPMAP TRUE", "level 1 still not defined after setting the flag alone: %d", (int)w1);
    /* an image without pixels defines the levels; a sub-image fills them */
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 32, 32, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
    w5 = lvparam(e, GL_TEXTURE_2D, 5, GL_TEXTURE_WIDTH);
    f5 = lvparam(e, GL_TEXTURE_2D, 5, GL_TEXTURE_INTERNAL_FORMAT);
    gls_say(e, err(e) == GL_NO_ERROR && w5 == 1 && f5 == GL_RGB8, "glTexImage2D without pixels",
            "level 5 defined: %d wide, internal format %x", (int)w5, (unsigned)f5);
    fill(img_a, 32 * 32 * 3, 111, 0);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 32, 32, GL_RGB, GL_UNSIGNED_BYTE, img_a);
    judge_chain(e, GL_TEXTURE_2D, 2, 0, 5, 32, 32, 1, GL_RGB8, 8, 0, &r);
    say_chain(e, &r, "glTexSubImage2D", "the whole base level after an image without pixels");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ genmip/attrib, genmip/list */

static void s_attrib(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1712;
    GLint a, b, h;
    if (!given(e)) return;
    touched = 1;
    g->BindTexture(GL_TEXTURE_2D, name);
    flag(e, GL_TEXTURE_2D, 0);
    g->PushAttrib(GL_TEXTURE_BIT);
    flag(e, GL_TEXTURE_2D, 1);
    a = tparam(e, GL_TEXTURE_2D, GL_GENERATE_MIPMAP);
    g->PopAttrib();
    b = tparam(e, GL_TEXTURE_2D, GL_GENERATE_MIPMAP);
    gls_say(e, err(e) == GL_NO_ERROR && a == GL_TRUE && b == GL_FALSE, "GL_TEXTURE_BIT",
            "the bound texture's flag TRUE, then FALSE again after the pop: %d, %d", (int)a, (int)b);
    flag(e, GL_TEXTURE_2D, 1);
    g->PushAttrib(GL_TEXTURE_BIT);
    flag(e, GL_TEXTURE_2D, 0);
    g->PopAttrib();
    b = tparam(e, GL_TEXTURE_2D, GL_GENERATE_MIPMAP);
    gls_say(e, err(e) == GL_NO_ERROR && b == GL_TRUE, "GL_TEXTURE_BIT", "TRUE after a pop: %d", (int)b);
    g->PushAttrib(GL_HINT_BIT);
    g->Hint(GL_GENERATE_MIPMAP_HINT, GL_NICEST);
    g->PopAttrib();
    h = -7;
    g->GetIntegerv(GL_GENERATE_MIPMAP_HINT, &h);
    gls_say(e, err(e) == GL_NO_ERROR && h == GL_DONT_CARE, "GL_HINT_BIT", "GL_GENERATE_MIPMAP_HINT back to "
            "GL_DONT_CARE: %x", (unsigned)h);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

static void s_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1713, list;
    struct chain_res r;
    GLint a, h;
    if (!given(e)) return;
    touched = 1;
    g->BindTexture(GL_TEXTURE_2D, name);
    list = g->GenLists(2);
    g->NewList(list, GL_COMPILE);
    g->TexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    g->Hint(GL_GENERATE_MIPMAP_HINT, GL_FASTEST);
    g->EndList();
    a = tparam(e, GL_TEXTURE_2D, GL_GENERATE_MIPMAP);
    h = -7;
    g->GetIntegerv(GL_GENERATE_MIPMAP_HINT, &h);
    gls_say(e, err(e) == GL_NO_ERROR && a == GL_FALSE && h == GL_DONT_CARE, "glNewList(GL_COMPILE)",
            "glTexParameteri and glHint compiled, not executed: %d, %x", (int)a, (unsigned)h);
    g->CallList(list);
    a = tparam(e, GL_TEXTURE_2D, GL_GENERATE_MIPMAP);
    g->GetIntegerv(GL_GENERATE_MIPMAP_HINT, &h);
    gls_say(e, err(e) == GL_NO_ERROR && a == GL_TRUE && h == GL_FASTEST, "glCallList", "then executed: %d, %x",
            (int)a, (unsigned)h);
    fill(img_a, 16 * 16 * 4, 120, 0);
    g->NewList(list + 1, GL_COMPILE);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, img_a);
    g->EndList();
    memset(img_a, 0, 16 * 16 * 4);      /* the list holds its own copy */
    g->CallList(list + 1);
    judge_chain(e, GL_TEXTURE_2D, 2, 0, 4, 16, 16, 1, GL_RGBA8, 8, 0, &r);
    say_chain(e, &r, "glCallList", "glTexImage2D from a list with GL_GENERATE_MIPMAP");
    g->DeleteLists(list, 2);
    g->Hint(GL_GENERATE_MIPMAP_HINT, GL_DONT_CARE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

const struct gls_scene gls_scenes_genmip[] = {
    { "genmip", "state", s_state },
    { "genmip", "2d", s_2d },
    { "genmip", "1d", s_1d },
    { "genmip", "3d", s_3d },
    { "genmip", "cube", s_cube },
    { "genmip", "subimage", s_subimage },
    { "genmip", "copy", s_copy },
    { "genmip", "base-level", s_base_level },
    { "genmip", "npot-chain", s_npot },
    { "genmip", "s3tc", s_s3tc },
    { "genmip", "footprint", s_footprint },
    { "genmip", "depth", s_depth },
    { "genmip", "proxy", s_proxy },
    { "genmip", "flag-off", s_flag_off },
    { "genmip", "attrib", s_attrib },
    { "genmip", "list", s_list },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial
 * values (the default textures' flags, the hint; errors are cleared after) */
void gls_reset_genmip(struct gls *e)
{
    if (!touched) return;
    touched = 0;
    e->gl.BindTexture(GL_TEXTURE_1D, 0);
    e->gl.TexParameteri(GL_TEXTURE_1D, GL_GENERATE_MIPMAP, GL_FALSE);
    e->gl.BindTexture(GL_TEXTURE_2D, 0);
    e->gl.TexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_FALSE);
    if (has_3d(e)) {
        e->gl.BindTexture(GL_TEXTURE_3D, 0);
        e->gl.TexParameteri(GL_TEXTURE_3D, GL_GENERATE_MIPMAP, GL_FALSE);
    }
    if (has_cube(e)) {
        e->gl.BindTexture(GL_TEXTURE_CUBE_MAP, 0);
        e->gl.TexParameteri(GL_TEXTURE_CUBE_MAP, GL_GENERATE_MIPMAP, GL_FALSE);
    }
    e->gl.Hint(GL_GENERATE_MIPMAP_HINT, GL_DONT_CARE);
}
