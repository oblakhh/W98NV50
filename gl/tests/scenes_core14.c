/* SPDX-License-Identifier: MIT */
/*
 * scenes_core14.c - the scenes of GL 1.4's version (docs/history/plans/gl14-plan.md
 * WP8, section 5; GL 1.4 6.1.11, 6.2, appendix G): `core14/version`
 * (GL_VERSION's form and the version in force, then every addition of
 * appendix G by its core names, with no extension name consulted).
 * `core14/get-all` (every glGet and glIsEnabled name of 1.4's state tables
 * answered by the version) is in scenes_get.c's table, beside basic/get-all,
 * whose walk it takes (gettab.h). Every 1.4 glGet name is also walked by
 * basic/get-all while its version or its row is in force.
 *
 * Written against the GL API and judged against GL's rules (scenes_int.h);
 * the scene asks gls_core for 1.4 and prints "not offered" without a check
 * of the additions otherwise. test_gl_scenes also runs it with every
 * extension row off (GL_OPT_CORE_ONLY): each addition is then taken by the
 * version alone. The pictures of the additions are their own groups'
 * (blend14, swrap, wpos, mdraw, tex14, point14, scolor, fogcoord, genmip,
 * depthtex, shadow), which use the core entries where 1.4 is in force; this
 * scene judges state, so it is judged on the host too.
 *
 * No C runtime (gltest links none): the loops are the scene's own.
 */
#include "scenes_int.h"

static GLenum err_of(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

static GLint geti(struct gls *e, GLenum p)
{
    GLint v = -1;
    e->gl.GetIntegerv(p, &v);
    return v;
}

static GLfloat getf(struct gls *e, GLenum p)
{
    GLfloat v = -1.0f;
    e->gl.GetFloatv(p, &v);
    return v;
}

static GLint tparam(struct gls *e, GLenum target, GLenum p)
{
    GLint v = -1;
    e->gl.GetTexParameteriv(target, p, &v);
    return v;
}

static GLint envi(struct gls *e, GLenum p)
{
    GLint v = -1;
    e->gl.GetTexEnviv(GL_TEXTURE_ENV, p, &v);
    return v;
}

/* the four components of a query against (a, b, c, d) exactly */
static int is4(const GLfloat *v, GLfloat a, GLfloat b, GLfloat c, GLfloat d)
{
    return v[0] == a && v[1] == b && v[2] == c && v[3] == d;
}

/* hundredths, for the lines */
static int h(GLfloat v) { return (int)(v * 100.0f + (v < 0 ? -0.5f : 0.5f)); }

/* ------------------------------------------------------------ core14/version */

/* 6.1.11: "major.minor" or "major.minor.release", then nothing or a space
 * and vendor information; *v: 10 major + minor (as written: 45 for Mesa's
 * "4.5 ..."), *rel: the release number's digits (0: none) */
static int vf14(const GLubyte *s, int *v, int *rel)
{
    int i = 0, major = 0, minor = 0, n;
    *v = 0;
    *rel = 0;
    if (!s) return 0;
    for (n = 0; s[i] >= '0' && s[i] <= '9'; i++, n++) major = major * 10 + (s[i] - '0');
    if (!n || s[i++] != '.') return 0;
    for (n = 0; s[i] >= '0' && s[i] <= '9'; i++, n++) minor = minor * 10 + (s[i] - '0');
    if (!n) return 0;
    if (s[i] == '.') {
        for (i++, n = 0; s[i] >= '0' && s[i] <= '9'; i++) n++;
        if (!n) return 0;
        *rel = n;
    }
    if (s[i] != 0 && s[i] != ' ') return 0;
    *v = 10 * major + minor;
    return 1;
}

/* The 47 core entries of 1.4 by their core names */
static unsigned entries14(const struct gls_gl *g)
{
    unsigned n = 0;
#define E14(f) n += g->f != NULL
    E14(BlendFuncSeparate); E14(MultiDrawArrays); E14(MultiDrawElements);
    E14(PointParameterf); E14(PointParameterfv); E14(PointParameteri); E14(PointParameteriv);
    E14(FogCoordf); E14(FogCoordfv); E14(FogCoordd); E14(FogCoorddv); E14(FogCoordPointer);
    E14(SecondaryColor3b); E14(SecondaryColor3bv); E14(SecondaryColor3d); E14(SecondaryColor3dv);
    E14(SecondaryColor3f); E14(SecondaryColor3fv); E14(SecondaryColor3i); E14(SecondaryColor3iv);
    E14(SecondaryColor3s); E14(SecondaryColor3sv); E14(SecondaryColor3ub); E14(SecondaryColor3ubv);
    E14(SecondaryColor3ui); E14(SecondaryColor3uiv); E14(SecondaryColor3us); E14(SecondaryColor3usv);
    E14(SecondaryColorPointer);
    E14(WindowPos2d); E14(WindowPos2dv); E14(WindowPos2f); E14(WindowPos2fv);
    E14(WindowPos2i); E14(WindowPos2iv); E14(WindowPos2s); E14(WindowPos2sv);
    E14(WindowPos3d); E14(WindowPos3dv); E14(WindowPos3f); E14(WindowPos3fv);
    E14(WindowPos3i); E14(WindowPos3iv); E14(WindowPos3s); E14(WindowPos3sv);
    E14(BlendColor); E14(BlendEquation);
#undef E14
    return n;
}

/* G.2, G.3, G.9: blend squaring, the constant colour and its four factors,
 * the five equations, the separate factor pairs (4.1.7, table 6.18) */
static void v_blend(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum eqs[5] = { GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX, GL_FUNC_ADD };
    static const GLenum sq[4][2] = { { GL_SRC_COLOR, GL_DST_COLOR },
                                     { GL_ONE_MINUS_SRC_COLOR, GL_ONE_MINUS_DST_COLOR },
                                     { GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR },
                                     { GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA } };
    GLfloat c4[4] = { -1, -1, -1, -1 };
    unsigned bad = 0, k;
    /* G.2 (table 4.1: SRC_COLOR and its complement as source factors, DST_COLOR and its complement as
     * destination factors) and G.3's constant factors on both sides */
    for (k = 0; k < 4; k++) {
        g->BlendFunc(sq[k][0], sq[k][1]);
        if (err_of(e) != GL_NO_ERROR || geti(e, GL_BLEND_SRC) != (GLint)sq[k][0] ||
            geti(e, GL_BLEND_DST) != (GLint)sq[k][1])
            bad++;
        g->BlendFunc(sq[k][1], sq[k][0]);
        if (err_of(e) != GL_NO_ERROR || geti(e, GL_BLEND_SRC) != (GLint)sq[k][1] ||
            geti(e, GL_BLEND_DST) != (GLint)sq[k][0])
            bad++;
    }
    gls_say(e, bad == 0, "blend factors",
            "G.2's squaring (GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR as destination, GL_DST_COLOR, "
            "GL_ONE_MINUS_DST_COLOR as source factors) and G.3's four constant factors, on both sides: %u wrong", bad);
    /* G.3: glBlendColor clamps (4.1.7), glBlendEquation's five */
    g->BlendColor(0.25f, 0.5f, -0.75f, 2.0f);
    g->GetFloatv(GL_BLEND_COLOR, c4);
    gls_say(e, err_of(e) == GL_NO_ERROR && is4(c4, 0.25f, 0.5f, 0.0f, 1.0f), "glBlendColor",
            "(0.25, 0.5, -0.75, 2): GL_BLEND_COLOR (%d, %d, %d, %d)/100, clamped to [0, 1]", h(c4[0]), h(c4[1]),
            h(c4[2]), h(c4[3]));
    for (bad = 0, k = 0; k < 5; k++) {
        g->BlendEquation(eqs[k]);
        if (err_of(e) != GL_NO_ERROR || geti(e, GL_BLEND_EQUATION) != (GLint)eqs[k]) bad++;
    }
    gls_say(e, bad == 0, "glBlendEquation",
            "GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX, GL_FUNC_ADD as GL_BLEND_EQUATION: %u wrong", bad);
    /* G.9: the pairs apart; GL_BLEND_SRC and _DST are the RGB pair (table 6.18) */
    g->BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_DST_ALPHA);
    k = err_of(e);
    gls_say(e, k == GL_NO_ERROR && geti(e, GL_BLEND_SRC_RGB) == GL_SRC_ALPHA &&
                   geti(e, GL_BLEND_DST_RGB) == GL_ONE_MINUS_SRC_ALPHA && geti(e, GL_BLEND_SRC_ALPHA) == GL_ONE &&
                   geti(e, GL_BLEND_DST_ALPHA) == GL_ONE_MINUS_DST_ALPHA && geti(e, GL_BLEND_SRC) == GL_SRC_ALPHA &&
                   geti(e, GL_BLEND_DST) == GL_ONE_MINUS_SRC_ALPHA && err_of(e) == GL_NO_ERROR,
            "glBlendFuncSeparate",
            "GL_BLEND_SRC_RGB 0x%x, _DST_RGB 0x%x, _SRC_ALPHA 0x%x, _DST_ALPHA 0x%x, GL_BLEND_SRC 0x%x (error 0x%x)",
            geti(e, GL_BLEND_SRC_RGB), geti(e, GL_BLEND_DST_RGB), geti(e, GL_BLEND_SRC_ALPHA),
            geti(e, GL_BLEND_DST_ALPHA), geti(e, GL_BLEND_SRC), k);
    g->BlendFunc(GL_ONE, GL_ZERO);
    (void)err_of(e);
}

/* G.10: GL_INCR_WRAP and GL_DECR_WRAP in each of the three places (4.1.5) */
static void v_stencil(struct gls *e)
{
    e->gl.StencilOp(GL_INCR_WRAP, GL_DECR_WRAP, GL_INCR_WRAP);
    gls_say(e, err_of(e) == GL_NO_ERROR && geti(e, GL_STENCIL_FAIL) == GL_INCR_WRAP &&
                   geti(e, GL_STENCIL_PASS_DEPTH_FAIL) == GL_DECR_WRAP &&
                   geti(e, GL_STENCIL_PASS_DEPTH_PASS) == GL_INCR_WRAP,
            "stencil wrap", "glStencilOp(GL_INCR_WRAP, GL_DECR_WRAP, GL_INCR_WRAP): 0x%x 0x%x 0x%x",
            geti(e, GL_STENCIL_FAIL), geti(e, GL_STENCIL_PASS_DEPTH_FAIL), geti(e, GL_STENCIL_PASS_DEPTH_PASS));
    e->gl.StencilOp(GL_DECR_WRAP, GL_INCR_WRAP, GL_DECR_WRAP);
    gls_say(e, err_of(e) == GL_NO_ERROR && geti(e, GL_STENCIL_FAIL) == GL_DECR_WRAP &&
                   geti(e, GL_STENCIL_PASS_DEPTH_FAIL) == GL_INCR_WRAP,
            "stencil wrap, the other way", "0x%x 0x%x", geti(e, GL_STENCIL_FAIL), geti(e, GL_STENCIL_PASS_DEPTH_FAIL));
    e->gl.StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
}

/* G.14: glWindowPos sets the raster position in window coordinates, past the
 * matrices (2.12): z by the depth range, valid */
static void v_window_pos(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLint iv[2] = { 7, 9 };
    static const GLdouble dv[3] = { 11.25, 12.5, 2.0 };
    GLfloat p[4] = { -1, -1, -1, -1 }, q[4] = { -1, -1, -1, -1 }, r[4] = { -1, -1, -1, -1 };
    GLboolean valid = GL_FALSE;
    g->MatrixMode(GL_MODELVIEW);
    g->PushMatrix();
    g->Translatef(100.0f, 100.0f, 0.0f);        /* bypassed */
    g->DepthRange(0.25, 0.75);
    g->WindowPos3f(5.5f, 6.0f, 0.5f);
    g->GetFloatv(GL_CURRENT_RASTER_POSITION, p);
    g->GetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &valid);
    g->WindowPos2iv(iv);
    g->GetFloatv(GL_CURRENT_RASTER_POSITION, q);
    g->WindowPos3dv(dv);                        /* z clamped to 1, then the range's far value */
    g->GetFloatv(GL_CURRENT_RASTER_POSITION, r);
    g->DepthRange(0.0, 1.0);
    g->PopMatrix();
    gls_say(e, err_of(e) == GL_NO_ERROR && valid == GL_TRUE && is4(p, 5.5f, 6.0f, 0.5f, 1.0f) &&
                   is4(q, 7.0f, 9.0f, 0.25f, 1.0f) && is4(r, 11.25f, 12.5f, 0.75f, 1.0f),
            "glWindowPos",
            "under a translation and the depth range [0.25, 0.75]: glWindowPos3f(5.5, 6, 0.5) (%d, %d, %d, %d)/100 "
            "valid %d, glWindowPos2iv(7, 9) (%d, %d, %d, %d)/100, glWindowPos3dv(11.25, 12.5, 2) "
            "(%d, %d, %d, %d)/100", h(p[0]), h(p[1]), h(p[2]), h(p[3]), valid, h(q[0]), h(q[1]), h(q[2]), h(q[3]),
            h(r[0]), h(r[1]), h(r[2]), h(r[3]));
}

/* G.6: glMultiDrawArrays and glMultiDrawElements (2.8), a count of 0 among
 * them; nothing reaches the buffers (the colour and depth writes off) */
static void v_multidraw(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat pos[8] = { 1.5f, 1.5f, 2.5f, 1.5f, 3.5f, 1.5f, 4.5f, 1.5f };
    static const GLubyte i0[2] = { 0, 3 };
    static const GLubyte i1[1] = { 2 };
    GLint first[3] = { 0, 1, 3 };
    GLsizei count[3] = { 1, 0, 1 }, ecount[2] = { 2, 1 };
    const GLvoid *idx[2];
    idx[0] = i0;
    idx[1] = i1;
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    g->DepthMask(GL_FALSE);
    g->VertexPointer(2, GL_FLOAT, 0, pos);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->MultiDrawArrays(GL_POINTS, first, count, 3);
    g->MultiDrawElements(GL_POINTS, ecount, GL_UNSIGNED_BYTE, idx, 2);
    g->DisableClientState(GL_VERTEX_ARRAY);
    g->VertexPointer(4, GL_FLOAT, 0, NULL);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->DepthMask(GL_TRUE);
    gls_say(e, err_of(e) == GL_NO_ERROR, "glMultiDrawArrays, glMultiDrawElements",
            "three arrays (one of 0 vertices), two lists of unsigned bytes: taken");
}

/* G.7: the point parameters by the four entries (3.3, table 6.12) */
static void v_points(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat att[3] = { 1.0f, 0.5f, 0.25f };
    static const GLint fade = 3;
    GLfloat a[3] = { -1, -1, -1 };
    GLfloat mn, mx, fd;
    g->PointParameterf(GL_POINT_SIZE_MIN, 2.0f);
    g->PointParameteri(GL_POINT_SIZE_MAX, 32);
    g->PointParameterfv(GL_POINT_DISTANCE_ATTENUATION, att);
    g->PointParameteriv(GL_POINT_FADE_THRESHOLD_SIZE, &fade);
    mn = getf(e, GL_POINT_SIZE_MIN);
    mx = getf(e, GL_POINT_SIZE_MAX);
    fd = getf(e, GL_POINT_FADE_THRESHOLD_SIZE);
    g->GetFloatv(GL_POINT_DISTANCE_ATTENUATION, a);
    gls_say(e, err_of(e) == GL_NO_ERROR && mn == 2.0f && mx == 32.0f && fd == 3.0f && a[0] == 1.0f && a[1] == 0.5f &&
                   a[2] == 0.25f,
            "point parameters",
            "glPointParameterf, i, fv, iv: GL_POINT_SIZE_MIN %d/100, _MAX %d/100, GL_POINT_FADE_THRESHOLD_SIZE %d/100, "
            "GL_POINT_DISTANCE_ATTENUATION (%d, %d, %d)/100", h(mn), h(mx), h(fd), h(a[0]), h(a[1]), h(a[2]));
}

/* G.5, G.8: the fog coordinate and the secondary colour: current values,
 * arrays, the fog source, the colour sum (2.7, 2.8, 3.9, 3.10; tables
 * 6.5, 6.6, 6.9) */
static void v_attributes(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte sc[12] = { 0 };
    static const GLfloat fc[4] = { 0 };
    static const GLdouble fd = -3.5;
    GLfloat c4[4] = { -1, -1, -1, -1 }, f;
    GLvoid *ptr = NULL, *ptr2 = NULL;
    GLboolean on, on2, sum;
    /* G.8 */
    g->SecondaryColor3f(0.25f, 0.5f, 0.75f);
    g->GetFloatv(GL_CURRENT_SECONDARY_COLOR, c4);
    gls_say(e, err_of(e) == GL_NO_ERROR && is4(c4, 0.25f, 0.5f, 0.75f, 1.0f), "glSecondaryColor3f",
            "GL_CURRENT_SECONDARY_COLOR (%d, %d, %d, %d)/100", h(c4[0]), h(c4[1]), h(c4[2]), h(c4[3]));
    g->SecondaryColor3ub(255, 0, 255);
    g->GetFloatv(GL_CURRENT_SECONDARY_COLOR, c4);
    gls_say(e, err_of(e) == GL_NO_ERROR && is4(c4, 1.0f, 0.0f, 1.0f, 1.0f), "glSecondaryColor3ub",
            "(255, 0, 255): (%d, %d, %d, %d)/100", h(c4[0]), h(c4[1]), h(c4[2]), h(c4[3]));
    g->SecondaryColor3f(0.0f, 0.0f, 0.0f);
    g->Enable(GL_COLOR_SUM);
    sum = g->IsEnabled(GL_COLOR_SUM);
    g->Disable(GL_COLOR_SUM);
    g->SecondaryColorPointer(3, GL_UNSIGNED_BYTE, 4, sc);
    g->EnableClientState(GL_SECONDARY_COLOR_ARRAY);
    on = g->IsEnabled(GL_SECONDARY_COLOR_ARRAY);
    g->GetPointerv(GL_SECONDARY_COLOR_ARRAY_POINTER, &ptr);
    gls_say(e, err_of(e) == GL_NO_ERROR && sum == GL_TRUE && on == GL_TRUE && ptr == (GLvoid *)sc &&
                   geti(e, GL_SECONDARY_COLOR_ARRAY_SIZE) == 3 &&
                   geti(e, GL_SECONDARY_COLOR_ARRAY_TYPE) == GL_UNSIGNED_BYTE &&
                   geti(e, GL_SECONDARY_COLOR_ARRAY_STRIDE) == 4,
            "GL_COLOR_SUM, the secondary colour array",
            "glIsEnabled(GL_COLOR_SUM) %d; glSecondaryColorPointer(3, GL_UNSIGNED_BYTE, 4): on %d, the pointer %s, "
            "size %d, type 0x%x, stride %d", sum, on, ptr == (GLvoid *)sc ? "kept" : "lost",
            geti(e, GL_SECONDARY_COLOR_ARRAY_SIZE), geti(e, GL_SECONDARY_COLOR_ARRAY_TYPE),
            geti(e, GL_SECONDARY_COLOR_ARRAY_STRIDE));
    g->DisableClientState(GL_SECONDARY_COLOR_ARRAY);
    g->SecondaryColorPointer(3, GL_FLOAT, 0, NULL);
    /* G.5 */
    g->FogCoordf(2.5f);
    f = getf(e, GL_CURRENT_FOG_COORDINATE);
    g->FogCoorddv(&fd);
    gls_say(e, err_of(e) == GL_NO_ERROR && f == 2.5f && getf(e, GL_CURRENT_FOG_COORDINATE) == -3.5f, "glFogCoord",
            "glFogCoordf(2.5): GL_CURRENT_FOG_COORDINATE %d/100; glFogCoorddv(-3.5): %d/100 (no clamp)", h(f),
            h(getf(e, GL_CURRENT_FOG_COORDINATE)));
    g->FogCoordf(0.0f);
    g->Fogi(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
    on2 = geti(e, GL_FOG_COORDINATE_SOURCE) == GL_FOG_COORDINATE;
    g->Fogi(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);
    g->FogCoordPointer(GL_FLOAT, 8, fc);
    g->EnableClientState(GL_FOG_COORDINATE_ARRAY);
    on = g->IsEnabled(GL_FOG_COORDINATE_ARRAY);
    g->GetPointerv(GL_FOG_COORDINATE_ARRAY_POINTER, &ptr2);
    gls_say(e, err_of(e) == GL_NO_ERROR && on2 && geti(e, GL_FOG_COORDINATE_SOURCE) == GL_FRAGMENT_DEPTH &&
                   on == GL_TRUE && ptr2 == (GLvoid *)fc && geti(e, GL_FOG_COORDINATE_ARRAY_TYPE) == GL_FLOAT &&
                   geti(e, GL_FOG_COORDINATE_ARRAY_STRIDE) == 8,
            "GL_FOG_COORDINATE_SOURCE, the fog coordinate array",
            "the source GL_FOG_COORDINATE %d and back; glFogCoordPointer(GL_FLOAT, 8): on %d, the pointer %s, type "
            "0x%x, stride %d", on2, on, ptr2 == (GLvoid *)fc ? "kept" : "lost", geti(e, GL_FOG_COORDINATE_ARRAY_TYPE),
            geti(e, GL_FOG_COORDINATE_ARRAY_STRIDE));
    g->DisableClientState(GL_FOG_COORDINATE_ARRAY);
    g->FogCoordPointer(GL_FLOAT, 0, NULL);
}

/* G.1, G.4, G.11, G.12, G.13: the texture state (3.8; tables 6.15-6.17,
 * 6.26, 6.27) */
static void v_textures(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte px[4 * 4 * 4] = { 0 };
    static const GLfloat dz[4 * 4] = { 0.0f, 0.25f, 0.5f, 1.0f };
    GLuint tex[4] = { 1481, 1482, 1483, 1484 };
    GLint w2 = -1, w1 = -1, dsz = -1, ifmt = -1, pw = -1, d1 = -1;
    GLfloat bias = -1, ubias = -1, maxb;
    int ok;
    /* G.1: the flag, the hint, the levels made by glTexImage2D of the base */
    g->BindTexture(GL_TEXTURE_2D, tex[0]);
    g->TexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    g->Hint(GL_GENERATE_MIPMAP_HINT, GL_NICEST);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 1, GL_TEXTURE_WIDTH, &w1);
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 2, GL_TEXTURE_WIDTH, &w2);
    gls_say(e, err_of(e) == GL_NO_ERROR && tparam(e, GL_TEXTURE_2D, GL_GENERATE_MIPMAP) == GL_TRUE &&
                   geti(e, GL_GENERATE_MIPMAP_HINT) == GL_NICEST && w1 == 2 && w2 == 1,
            "GL_GENERATE_MIPMAP", "the flag %d, GL_GENERATE_MIPMAP_HINT 0x%x; a 4 x 4 base level: levels 1 and 2 %d and "
            "%d wide", tparam(e, GL_TEXTURE_2D, GL_GENERATE_MIPMAP), geti(e, GL_GENERATE_MIPMAP_HINT), w1, w2);
    g->Hint(GL_GENERATE_MIPMAP_HINT, GL_DONT_CARE);
    /* G.13: mirrored repeat on s and t, and r of a 3D texture */
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLfloat)GL_MIRRORED_REPEAT);
    ok = tparam(e, GL_TEXTURE_2D, GL_TEXTURE_WRAP_S) == GL_MIRRORED_REPEAT &&
         tparam(e, GL_TEXTURE_2D, GL_TEXTURE_WRAP_T) == GL_MIRRORED_REPEAT;
    if (g->TexImage3D) {
        g->BindTexture(GL_TEXTURE_3D, tex[2]);
        g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_MIRRORED_REPEAT);
        if (tparam(e, GL_TEXTURE_3D, GL_TEXTURE_WRAP_R) != GL_MIRRORED_REPEAT) ok = 0;
        g->BindTexture(GL_TEXTURE_3D, 0);
    }
    gls_say(e, err_of(e) == GL_NO_ERROR && ok, "GL_MIRRORED_REPEAT", "s, t of a 2D texture%s",
            g->TexImage3D ? ", r of a 3D texture" : "");
    /* G.12: the object's bias, the unit's, the bound */
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, -1.5f);
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, &bias);
    g->TexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, 0.5f);
    g->GetTexEnvfv(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, &ubias);
    g->TexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, 0.0f);
    maxb = getf(e, GL_MAX_TEXTURE_LOD_BIAS);
    gls_say(e, err_of(e) == GL_NO_ERROR && bias == -1.5f && ubias == 0.5f && maxb >= 2.0f, "GL_TEXTURE_LOD_BIAS",
            "the object's %d/100, the unit's (GL_TEXTURE_FILTER_CONTROL) %d/100, GL_MAX_TEXTURE_LOD_BIAS %d/100 (at "
            "least 2)", h(bias), h(ubias), h(maxb));
    /* G.11: a unit's texture as a combine source on another unit */
    g->ActiveTexture(GL_TEXTURE1);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE0);
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE2_ALPHA, GL_TEXTURE1);
    ok = envi(e, GL_SOURCE0_RGB) == GL_TEXTURE0 && envi(e, GL_SOURCE2_ALPHA) == GL_TEXTURE1;
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE2_ALPHA, GL_CONSTANT);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->ActiveTexture(GL_TEXTURE0);
    gls_say(e, err_of(e) == GL_NO_ERROR && ok, "the texture crossbar",
            "unit 1 under GL_COMBINE: GL_SOURCE0_RGB GL_TEXTURE0, GL_SOURCE2_ALPHA GL_TEXTURE1 taken");
    /* G.4: the depth formats (1D, 2D, a proxy), the level's depth size, the mode, the compare */
    g->BindTexture(GL_TEXTURE_2D, tex[1]);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 4, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, dz);
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_DEPTH_SIZE, &dsz);
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_DEPTH_COMPONENT16, 8, 8, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, NULL);
    g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &pw);
    g->BindTexture(GL_TEXTURE_1D, tex[3]);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_DEPTH_COMPONENT, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, dz);
    g->GetTexLevelParameteriv(GL_TEXTURE_1D, 0, GL_TEXTURE_DEPTH_SIZE, &d1);
    g->BindTexture(GL_TEXTURE_1D, 0);
    gls_say(e, err_of(e) == GL_NO_ERROR && dsz > 0 && ifmt == GL_DEPTH_COMPONENT24 && pw == 8 && d1 > 0,
            "depth textures",
            "a 2D GL_DEPTH_COMPONENT24 level: GL_TEXTURE_DEPTH_SIZE %d, GL_TEXTURE_INTERNAL_FORMAT 0x%x; a "
            "GL_DEPTH_COMPONENT16 proxy %d wide; a 1D GL_DEPTH_COMPONENT level's depth size %d", dsz, ifmt, pw, d1);
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_INTENSITY);
    ok = tparam(e, GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE) == GL_INTENSITY;
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_ALPHA);
    ok = ok && tparam(e, GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE) == GL_ALPHA;
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_GEQUAL);
    ok = ok && tparam(e, GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE) == GL_COMPARE_R_TO_TEXTURE &&
         tparam(e, GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC) == GL_GEQUAL;
    gls_say(e, err_of(e) == GL_NO_ERROR && ok, "GL_DEPTH_TEXTURE_MODE, GL_TEXTURE_COMPARE_MODE, _FUNC",
            "GL_INTENSITY, GL_ALPHA; GL_COMPARE_R_TO_TEXTURE, GL_GEQUAL taken and answered");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(4, tex);
    (void)err_of(e);
}

/* The version (appendix G of 1.4, every addition over 1.3, by its core
 * names only; no extension name is looked up, and test_gl_scenes runs this
 * scene with every extension row off, GL_OPT_CORE_ONLY): GL_VERSION's form
 * and the version in force (gl/'s "1.4.0 nv50-legacy <release>" once it
 * names 1.4); the 47 core entries; G.1 mipmap generation (the flag, the
 * hint, the levels made); G.2 blend squaring; G.3 the blend colour (its
 * clamp), the five equations, the constant factors; G.4 depth textures
 * (1D, 2D, a proxy, GL_TEXTURE_DEPTH_SIZE, the mode) and the compare;
 * G.5 the fog coordinate (current, array, pointer, the source); G.6 the
 * multiple draws; G.7 the point parameters by the four entries; G.8 the
 * secondary colour (current, array, pointer, GL_COLOR_SUM); G.9 the
 * separate factor pairs; G.10 stencil wrap; G.11 the crossbar; G.12 the
 * object's and the unit's LOD bias and its bound; G.13 mirrored repeat;
 * G.14 the window position. Every state it changes is put back (the
 * attribute stacks and the values set again) */
static void s_version14(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    const GLubyte *s = g->GetString(GL_VERSION);
    unsigned n;
    int v = 0, rel = 0, ok = vf14(s, &v, &rel);
    gls_say(e, ok, "GL_VERSION", "\"%s\": major.minor[.release][ vendor]", s ? (const char *)s : "(null)");
    gls_say(e, ok && (v > 14 ? 14 : v) <= e->core, "GL_VERSION's number", "names %d.%d, %d.%d in force", v / 10,
            v % 10, e->core / 10, e->core % 10);
    if (ok && v == 14)      /* 6.1.11's form as gl/ gives it: "1.4.0" and the vendor's words */
        gls_say(e, rel == 1 && s[3] == '.' && s[4] == '0' && s[5] == ' ' && s[6] != 0, "GL_VERSION 1.4",
                "\"%s\": \"1.4.0 \" then the vendor information", (const char *)s);
    if (!gls_core(e, 14)) return;
    (void)err_of(e);
    n = entries14(g);
    gls_say(e, n == 47, "the 1.4 entries", "%u of 47 given by their core names", n);
    if (n != 47) return;
    g->PushAttrib(GL_ALL_ATTRIB_BITS);
    g->PushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
    v_blend(e);
    v_stencil(e);
    v_window_pos(e);
    v_multidraw(e);
    v_points(e);
    v_attributes(e);
    v_textures(e);
    g->PopClientAttrib();
    g->PopAttrib();
    gls_say(e, err_of(e) == GL_NO_ERROR && geti(e, GL_BLEND_EQUATION) == GL_FUNC_ADD &&
                   getf(e, GL_POINT_SIZE_MAX) >= 64.0f && geti(e, GL_FOG_COORDINATE_SOURCE) == GL_FRAGMENT_DEPTH,
            "the state put back", "GL_ALL_ATTRIB_BITS and GL_CLIENT_ALL_ATTRIB_BITS popped: GL_BLEND_EQUATION 0x%x, "
            "GL_POINT_SIZE_MAX %d/100, GL_FOG_COORDINATE_SOURCE 0x%x", geti(e, GL_BLEND_EQUATION),
            h(getf(e, GL_POINT_SIZE_MAX)), geti(e, GL_FOG_COORDINATE_SOURCE));
}

const struct gls_scene gls_scenes_core14[] = {
    { "core14", "version", s_version14 },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial
 * values. s_version14 puts its own back (the attribute stacks); the
 * current values outside them (the secondary colour and the fog coordinate
 * are GL_CURRENT_BIT's) and the hint are scolor's, fogcoord's and genmip's
 * resets' */
void gls_reset_core14(struct gls *e)
{
    (void)e;
}
