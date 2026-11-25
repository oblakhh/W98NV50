/* SPDX-License-Identifier: MIT */
/*
 * scenes_core13.c - the scenes of GL 1.3's entries without new hardware and
 * its version (docs/history/plans/gl13-plan.md WP6, WP8, section 5; GL 1.3 2.7,
 * 2.10.2, 3.8.1, 3.8.3, 4.1.3, 6.1.3, 6.1.4, appendix F): `core13` (names,
 * transpose, multisample-state, compressed, cube-proxy; WP8: version).
 * Written against the GL API and judged against GL's rules
 * (scenes_int.h); a scene asks gls_core for its version first and prints "not
 * offered" without a check when it is not in force (cube-proxy asks for the
 * cube maps instead: GL_ARB_texture_cube_map has the proxy too). Every 1.3
 * glGet name is walked by basic/get-all at the version in force
 * (scenes_get.c, gettab.h).
 *
 * - names: the 34 core-named multitexture entries do what their ARB names
 *   do: the unit selectors and their queries, the current coordinates of
 *   each glMultiTexCoord form on both units, a picture of two units
 *   selected and given coordinates by the core names, drawn and compiled
 *   into a list.
 * - transpose: glLoadTransposeMatrix and glMultTransposeMatrix (f and d)
 *   on the projection, modelview and texture matrices are glLoadMatrix
 *   and glMultMatrix of the transposes (2.10.2): the pictures, the plain
 *   and the GL_TRANSPOSE_*_MATRIX queries (6.1.2), the commands compiled
 *   into a list, and a vertex in feedback (the CPU pipeline).
 * - multisample-state: the four enables (GL_MULTISAMPLE on at first),
 *   glSampleCoverage's value clamped to [0, 1] and its invert flag, the
 *   GL_MULTISAMPLE_BIT group, the command in a list; with GL_SAMPLE_BUFFERS
 *   0 (every gl/ pixel format, X4: the driver's forced FSAA included) no
 *   setting of them changes a picture (4.1.3).
 * - compressed: GL_NUM_COMPRESSED_TEXTURE_FORMATS and the list of that many
 *   formats, none of them generic; the compression hint; the six generic
 *   internal formats (table 3.18) in glTexImage1D/2D/3D, glCopyTexImage2D,
 *   a proxy and a list: a level not stored compressed is its base format
 *   (3.8.1: the internal format answered, the picture sampled like the
 *   base format, GL_TEXTURE_COMPRESSED false and _IMAGE_SIZE
 *   GL_INVALID_OPERATION); the errors 1.3 names: generic formats in
 *   glCompressedTex*Image* (GL_INVALID_ENUM), glGetCompressedTexImage of an
 *   uncompressed level and the image size of a proxy (GL_INVALID_OPERATION);
 *   with no format listed (gl/: X3), S3TC's numbers GL_INVALID_ENUM; a
 *   compressed image compiled into a list raises its error when called.
 * - cube-proxy: GL_PROXY_TEXTURE_CUBE_MAP (3.8.1): a square level recorded
 *   with its sizes, one beyond GL_MAX_CUBE_MAP_TEXTURE_SIZE and one that is
 *   not square zeroed without an error (a face's error is GL_INVALID_VALUE),
 *   the 2D proxy apart, no sub-image or read-back of it, executed rather
 *   than compiled in a list (5.4).
 * - version: GL_VERSION's form and the version in force; every addition of
 *   1.3's appendix F by its core names, no extension name looked up: the 46
 *   entries, multitexture, cube maps, compressed textures, multisample, the
 *   add, combine and dot3 environments with table 6.17's initial combine
 *   state, the border clamp, the transpose matrices (state only: the
 *   pictures are the other core13 and tex13 scenes'). test_gl_scenes also
 *   runs it with every extension row off (GL_OPT_CORE_ONLY).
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

static double absd(double v) { return v < 0 ? -v : v; }

/* the model's components of a texel of base `base` from RGBA bytes
 * (table 3.15, as scenes.c keeps them) */
static void keep_base(int base, unsigned char *px)
{
    if (base == MB_A) px[0] = px[1] = px[2] = 0;
    if (base == MB_L || base == MB_I) { px[1] = px[2] = 0; px[3] = base == MB_I ? px[0] : 255; }
    if (base == MB_LA) px[1] = px[2] = 0;
    if (base == MB_RGB) px[3] = 255;
}

/* a 2 x 2 texture model of distinct bytes, nearest filtering, no mipmaps */
static void tex_2x2(struct mt *t, int base, int seed)
{
    static const unsigned char v[8] = { 255, 32, 224, 64, 192, 96, 160, 128 };
    int j, k;
    gls_mt_init(t, 2, 2, base);
    t->minf = t->magf = GL_NEAREST;
    for (j = 0; j < 4; j++) {
        for (k = 0; k < 4; k++) t->tx[0][j * 4 + k] = v[(j * 3 + k * 5 + seed) % 8];
        keep_base(base, &t->tx[0][j * 4]);
    }
}

/* ------------------------------------------------------------ core13/names */

/* glMultiTexCoord form k (glext.in's order: 1d 1dv 1f 1fv 1i 1iv 1s 1sv,
 * then 2, 3, 4) for `target` with values that every type holds exactly;
 * want: the current coordinates it leaves (2.7: missing ones 0, q 1) */
static int mtc(struct gls *e, unsigned k, GLenum target, double *want)
{
    const struct gls_gl *g = &e->gl;
    unsigned n = k / 8 + 1, j;
    GLdouble d[4];
    GLfloat f[4];
    GLint i[4];
    GLshort s[4];
    for (j = 0; j < 4; j++) {
        d[j] = (GLdouble)((int)(k + 2u + 3u * j) * (j & 1 ? -1 : 1));
        f[j] = (GLfloat)d[j];
        i[j] = (GLint)d[j];
        s[j] = (GLshort)d[j];
        want[j] = j < n ? d[j] : j == 3 ? 1.0 : 0.0;
    }
    switch (k) {
    case 0: if (!g->MultiTexCoord1d) return 0; g->MultiTexCoord1d(target, d[0]); break;
    case 1: if (!g->MultiTexCoord1dv) return 0; g->MultiTexCoord1dv(target, d); break;
    case 2: if (!g->MultiTexCoord1f) return 0; g->MultiTexCoord1f(target, f[0]); break;
    case 3: if (!g->MultiTexCoord1fv) return 0; g->MultiTexCoord1fv(target, f); break;
    case 4: if (!g->MultiTexCoord1i) return 0; g->MultiTexCoord1i(target, i[0]); break;
    case 5: if (!g->MultiTexCoord1iv) return 0; g->MultiTexCoord1iv(target, i); break;
    case 6: if (!g->MultiTexCoord1s) return 0; g->MultiTexCoord1s(target, s[0]); break;
    case 7: if (!g->MultiTexCoord1sv) return 0; g->MultiTexCoord1sv(target, s); break;
    case 8: if (!g->MultiTexCoord2d) return 0; g->MultiTexCoord2d(target, d[0], d[1]); break;
    case 9: if (!g->MultiTexCoord2dv) return 0; g->MultiTexCoord2dv(target, d); break;
    case 10: if (!g->MultiTexCoord2f) return 0; g->MultiTexCoord2f(target, f[0], f[1]); break;
    case 11: if (!g->MultiTexCoord2fv) return 0; g->MultiTexCoord2fv(target, f); break;
    case 12: if (!g->MultiTexCoord2i) return 0; g->MultiTexCoord2i(target, i[0], i[1]); break;
    case 13: if (!g->MultiTexCoord2iv) return 0; g->MultiTexCoord2iv(target, i); break;
    case 14: if (!g->MultiTexCoord2s) return 0; g->MultiTexCoord2s(target, s[0], s[1]); break;
    case 15: if (!g->MultiTexCoord2sv) return 0; g->MultiTexCoord2sv(target, s); break;
    case 16: if (!g->MultiTexCoord3d) return 0; g->MultiTexCoord3d(target, d[0], d[1], d[2]); break;
    case 17: if (!g->MultiTexCoord3dv) return 0; g->MultiTexCoord3dv(target, d); break;
    case 18: if (!g->MultiTexCoord3f) return 0; g->MultiTexCoord3f(target, f[0], f[1], f[2]); break;
    case 19: if (!g->MultiTexCoord3fv) return 0; g->MultiTexCoord3fv(target, f); break;
    case 20: if (!g->MultiTexCoord3i) return 0; g->MultiTexCoord3i(target, i[0], i[1], i[2]); break;
    case 21: if (!g->MultiTexCoord3iv) return 0; g->MultiTexCoord3iv(target, i); break;
    case 22: if (!g->MultiTexCoord3s) return 0; g->MultiTexCoord3s(target, s[0], s[1], s[2]); break;
    case 23: if (!g->MultiTexCoord3sv) return 0; g->MultiTexCoord3sv(target, s); break;
    case 24: if (!g->MultiTexCoord4d) return 0; g->MultiTexCoord4d(target, d[0], d[1], d[2], d[3]); break;
    case 25: if (!g->MultiTexCoord4dv) return 0; g->MultiTexCoord4dv(target, d); break;
    case 26: if (!g->MultiTexCoord4f) return 0; g->MultiTexCoord4f(target, f[0], f[1], f[2], f[3]); break;
    case 27: if (!g->MultiTexCoord4fv) return 0; g->MultiTexCoord4fv(target, f); break;
    case 28: if (!g->MultiTexCoord4i) return 0; g->MultiTexCoord4i(target, i[0], i[1], i[2], i[3]); break;
    case 29: if (!g->MultiTexCoord4iv) return 0; g->MultiTexCoord4iv(target, i); break;
    case 30: if (!g->MultiTexCoord4s) return 0; g->MultiTexCoord4s(target, s[0], s[1], s[2], s[3]); break;
    default: if (!g->MultiTexCoord4sv) return 0; g->MultiTexCoord4sv(target, s); break;
    }
    return 1;
}

static struct mt nm_t0, nm_t1;

/* a quad over [x0, x1) x [y0, y1): unit 0's coordinates (0, 0)..(1, 1),
 * unit 1's mirrored in s, by the core names */
static void nm_quad(struct gls *e, int x0, int y0, int x1, int y1)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat u[4][2] = { { 1, 0 }, { 0, 0 }, { 0, 1 }, { 1, 1 } };
    g->Begin(GL_QUADS);
    g->MultiTexCoord2f(GL_TEXTURE0, 0.0f, 0.0f); g->MultiTexCoord2fv(GL_TEXTURE1, u[0]); gls_vtx(e, x0, y0);
    g->MultiTexCoord2f(GL_TEXTURE0, 1.0f, 0.0f); g->MultiTexCoord2fv(GL_TEXTURE1, u[1]); gls_vtx(e, x1, y0);
    g->MultiTexCoord2f(GL_TEXTURE0, 1.0f, 1.0f); g->MultiTexCoord2fv(GL_TEXTURE1, u[2]); gls_vtx(e, x1, y1);
    g->MultiTexCoord2f(GL_TEXTURE0, 0.0f, 1.0f); g->MultiTexCoord2fv(GL_TEXTURE1, u[3]); gls_vtx(e, x0, y1);
    g->End();
}

/* its model: both units GL_MODULATE on a white fragment */
static void nm_model(struct gls *e, int x0, int y0, int x1, int y1)
{
    static const double white[4] = { 1, 1, 1, 1 }, zero[4] = { 0, 0, 0, 0 };
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            double fx = (x + 0.5 - x0) / (x1 - x0), fy = (y + 0.5 - y0) / (y1 - y0), a[4], b[4], c0[4], c1[4];
            gls_mt_sample(e, &nm_t0, fx, fy, -1, a);
            gls_m_env(GL_MODULATE, nm_t0.base, white, a, zero, c0);
            gls_mt_sample(e, &nm_t1, 1 - fx, fy, -1, b);
            gls_m_env(GL_MODULATE, nm_t1.base, c0, b, zero, c1);
            gls_m_set(e, x, y, c1, 2);
        }
}

static void s_names(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint n = 0, a = 0, c = 0;
    GLuint names[2] = { 1301, 1302 };
    unsigned k, bad = 0, missing = 0, worst = 0;
    int u;
    if (!gls_core(e, 13)) return;
    if (!g->ActiveTexture || !g->ClientActiveTexture || !g->MultiTexCoord2f || !g->MultiTexCoord2fv) {
        gls_say(e, 0, "glActiveTexture, glClientActiveTexture, glMultiTexCoord2f(v)", "no entry at GL 1.3");
        return;
    }
    g->GetIntegerv(GL_MAX_TEXTURE_UNITS, &n);
    gls_say(e, err_of(e) == GL_NO_ERROR && n >= 2, "GL_MAX_TEXTURE_UNITS", "%d (1.3's minimum 2)", n);
    g->ActiveTexture(GL_TEXTURE1);
    g->ClientActiveTexture(GL_TEXTURE1);
    g->GetIntegerv(GL_ACTIVE_TEXTURE, &a);
    g->GetIntegerv(GL_CLIENT_ACTIVE_TEXTURE, &c);
    gls_say(e, err_of(e) == GL_NO_ERROR && a == GL_TEXTURE1 && c == GL_TEXTURE1, "glActiveTexture, glClientActiveTexture",
            "GL_ACTIVE_TEXTURE 0x%x, GL_CLIENT_ACTIVE_TEXTURE 0x%x", a, c);
    g->ActiveTexture(GL_TEXTURE0 + 32);  /* no unit's enum (the GL_TEXTUREi run 32 long) */
    gls_expect_error(e, GL_INVALID_ENUM, "glActiveTexture of no unit");
    g->ClientActiveTexture(GL_TEXTURE0 + 32);
    gls_expect_error(e, GL_INVALID_ENUM, "glClientActiveTexture of no unit");
    g->GetIntegerv(GL_ACTIVE_TEXTURE, &a);
    g->GetIntegerv(GL_CLIENT_ACTIVE_TEXTURE, &c);
    gls_say(e, a == GL_TEXTURE1 && c == GL_TEXTURE1, "the selectors after an error", "0x%x, 0x%x", a, c);
    g->ActiveTexture(GL_TEXTURE0);
    g->ClientActiveTexture(GL_TEXTURE0);
    /* each form on each unit: the current coordinates (the active unit's, 6.1.2) */
    for (u = 0; u < 2; u++)
        for (k = 0; k < 32; k++) {
            double want[4];
            GLfloat v[4] = { -99, -99, -99, -99 };
            unsigned j, ok = 1;
            if (!mtc(e, k, GL_TEXTURE0 + (GLenum)u, want)) {
                missing++;
                continue;
            }
            g->ActiveTexture(GL_TEXTURE0 + (GLenum)u);
            g->GetFloatv(GL_CURRENT_TEXTURE_COORDS, v);
            g->ActiveTexture(GL_TEXTURE0);
            for (j = 0; j < 4; j++) ok &= v[j] == (GLfloat)want[j];
            if (!ok && !bad) worst = k;
            if (!ok) bad++;
        }
    gls_say(e, missing == 0 && bad == 0 && err_of(e) == GL_NO_ERROR, "the 32 glMultiTexCoord forms on both units",
            "%u entries missing, %u wrong (the first: form %u)", missing, bad, worst);
    /* the other unit keeps its own: unit 0's from the last loop, unit 1's set now */
    {
        GLfloat v0[4] = { 0, 0, 0, 0 }, v1[4] = { 0, 0, 0, 0 };
        g->MultiTexCoord2f(GL_TEXTURE1, 0.5f, 0.25f);
        g->GetFloatv(GL_CURRENT_TEXTURE_COORDS, v0);
        g->ActiveTexture(GL_TEXTURE1);
        g->GetFloatv(GL_CURRENT_TEXTURE_COORDS, v1);
        g->ActiveTexture(GL_TEXTURE0);
        gls_say(e, err_of(e) == GL_NO_ERROR && v0[0] == 33.0f && v1[0] == 0.5f && v1[1] == 0.25f && v1[3] == 1.0f,
                "each unit's current coordinates", "unit 0 s %d, unit 1 (%d/100, %d/100)", (int)v0[0],
                (int)(v1[0] * 100), (int)(v1[1] * 100));
    }
    /* a picture: the units chosen, given textures and coordinates by the core names */
    gls_clear_to(e, 0, 0, 0, 255);
    g->ActiveTexture(GL_TEXTURE0);
    tex_2x2(&nm_t0, MB_RGBA, 0);
    g->BindTexture(GL_TEXTURE_2D, names[0]);
    gls_tex_params(e, &nm_t0);
    gls_tex_upload(e, &nm_t0, 0, GL_RGBA, GL_RGBA);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    g->ActiveTexture(GL_TEXTURE1);
    tex_2x2(&nm_t1, MB_RGBA, 3);
    g->BindTexture(GL_TEXTURE_2D, names[1]);
    gls_tex_params(e, &nm_t1);
    gls_tex_upload(e, &nm_t1, 0, GL_RGBA, GL_RGBA);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    g->ActiveTexture(GL_TEXTURE0);
    g->Color4f(1.0f, 1.0f, 1.0f, 1.0f);
    nm_quad(e, 4, 4, 28, 28);
    nm_model(e, 4, 4, 28, 28);
    /* the same in a list, unit 1 disabled and enabled again through glActiveTexture inside it */
    g->NewList(1301, GL_COMPILE);
    g->ActiveTexture(GL_TEXTURE1);
    g->Disable(GL_TEXTURE_2D);
    g->Enable(GL_TEXTURE_2D);
    g->ActiveTexture(GL_TEXTURE0);
    nm_quad(e, 34, 4, 58, 28);
    g->EndList();
    g->CallList(1301);
    g->DeleteLists(1301, 1);
    nm_model(e, 34, 4, 58, 28);
    gls_expect_error(e, GL_NO_ERROR, "the two units by the core names");
    g->ActiveTexture(GL_TEXTURE1);
    g->Disable(GL_TEXTURE_2D);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->ActiveTexture(GL_TEXTURE0);
    g->Disable(GL_TEXTURE_2D);
    g->BindTexture(GL_TEXTURE_2D, 0);
    gls_check(e, "two units by glActiveTexture and glMultiTexCoord2f(v), drawn and from a list");
    g->DeleteTextures(2, names);
}

/* ------------------------------------------------------------ core13/transpose */

/* row-major m (2.10.2's a1 .. a16) as GL's column-major r */
static void tr_cols(const double *m, double *r)
{
    int i, j;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) r[j * 4 + i] = m[i * 4 + j];
}

/* row-major translate (tx, ty) after a scale (sx, sy) */
static void tr_ts(double *m, double tx, double ty, double sx, double sy)
{
    int i;
    for (i = 0; i < 16; i++) m[i] = (i % 5) == 0;
    m[0] = sx;
    m[5] = sy;
    m[3] = tx;
    m[7] = ty;
}

/* 16 floats of query q against column-major `cols` (and the transposed
 * query against the same matrix row by row) */
static int tr_query(struct gls *e, GLenum q, GLenum qt, const double *cols)
{
    GLfloat m[16], t[16];
    int i, j, ok = 1;
    for (i = 0; i < 16; i++) m[i] = t[i] = -999.0f;
    e->gl.GetFloatv(q, m);
    e->gl.GetFloatv(qt, t);
    if (err_of(e) != GL_NO_ERROR) return 0;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            double c = cols[j * 4 + i], tol = 1e-5 * (1 + absd(c));
            ok &= absd(m[j * 4 + i] - c) <= tol && absd(t[i * 4 + j] - c) <= tol;
        }
    return ok;
}

static void s_transpose(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double p[16], m1[16], m2[16], c[16], cp[16], t2[16], col[4];
    GLfloat f[16];
    GLdouble d[16];
    GLubyte b[4];
    int i;
    if (!gls_core(e, 13)) return;
    if (!g->LoadTransposeMatrixf || !g->LoadTransposeMatrixd || !g->MultTransposeMatrixf || !g->MultTransposeMatrixd) {
        gls_say(e, 0, "glLoadTransposeMatrix, glMultTransposeMatrix", "no entry at GL 1.3");
        return;
    }
    gls_clear_to(e, 0, 0, 0, 255);
    /* the projection: glOrtho(0, w, 0, h, -1, 1) given row by row, in doubles */
    for (i = 0; i < 16; i++) p[i] = 0;
    p[0] = 2.0 / e->w;
    p[3] = -1;
    p[5] = 2.0 / e->h;
    p[7] = -1;
    p[10] = -1;
    p[15] = 1;
    for (i = 0; i < 16; i++) d[i] = p[i];
    g->MatrixMode(GL_PROJECTION);
    g->LoadTransposeMatrixd(d);
    tr_cols(p, cp);
    gls_say(e, tr_query(e, GL_PROJECTION_MATRIX, GL_TRANSPOSE_PROJECTION_MATRIX, cp), "glLoadTransposeMatrixd",
            "GL_PROJECTION_MATRIX and GL_TRANSPOSE_PROJECTION_MATRIX");
    g->MatrixMode(GL_MODELVIEW);
    /* the modelview: a unit square scaled 10 x 8 and moved to (3, 4), then 1.5 units on in x */
    tr_ts(m1, 3, 4, 10, 8);
    for (i = 0; i < 16; i++) f[i] = (GLfloat)m1[i];
    g->LoadTransposeMatrixf(f);
    tr_cols(m1, c);
    gls_say(e, tr_query(e, GL_MODELVIEW_MATRIX, GL_TRANSPOSE_MODELVIEW_MATRIX, c), "glLoadTransposeMatrixf",
            "GL_MODELVIEW_MATRIX and GL_TRANSPOSE_MODELVIEW_MATRIX");
    gls_colour_of(1, col, b);
    gls_col(e, b);
    g->Rectf(0.0f, 0.0f, 1.0f, 1.0f);
    gls_m_rect(e, 3, 4, 13, 12, col);
    tr_ts(m2, 1.5, 0, 1, 1);
    for (i = 0; i < 16; i++) f[i] = (GLfloat)m2[i];
    g->MultTransposeMatrixf(f);
    gls_colour_of(2, col, b);
    gls_col(e, b);
    g->Rectf(0.0f, 0.0f, 1.0f, 1.0f);
    gls_m_rect(e, 18, 4, 28, 12, col);
    /* times a scale of 2 in y and half a unit up, by the d form */
    tr_ts(m2, 0, 0.5, 1, 2);
    for (i = 0; i < 16; i++) d[i] = m2[i];
    g->MultTransposeMatrixd(d);
    gls_colour_of(3, col, b);
    gls_col(e, b);
    g->Rectf(0.0f, 0.75f, 1.0f, 1.25f);  /* window y 4 + 8 (0.5 + 2 * 0.75) = 20 .. 28 */
    gls_m_rect(e, 18, 20, 28, 28, col);
    {   /* the product row by row: m1 * (1.5, 0) * (0, 0.5; 1, 2) */
        double r[16];
        tr_ts(r, 3 + 15, 4 + 4, 10, 16);
        tr_cols(r, c);
        gls_say(e, tr_query(e, GL_MODELVIEW_MATRIX, GL_TRANSPOSE_MODELVIEW_MATRIX, c),
                "glMultTransposeMatrixf, glMultTransposeMatrixd", "the product, plain and transposed");
    }
    /* in a list: compiled, nothing done until it is called */
    tr_ts(m1, 34, 4, 20, 10);
    for (i = 0; i < 16; i++) f[i] = (GLfloat)m1[i];
    tr_ts(m2, 0, 1, 1, 1);
    for (i = 0; i < 16; i++) d[i] = m2[i];
    g->NewList(1311, GL_COMPILE);
    g->LoadTransposeMatrixf(f);
    g->MultTransposeMatrixd(d);
    g->EndList();
    {
        double r[16];
        tr_ts(r, 3 + 15, 4 + 4, 10, 16);
        tr_cols(r, c);
        gls_say(e, tr_query(e, GL_MODELVIEW_MATRIX, GL_TRANSPOSE_MODELVIEW_MATRIX, c), "the transposes compiled",
                "the modelview as it was");
    }
    g->CallList(1311);
    g->DeleteLists(1311, 1);
    gls_colour_of(4, col, b);
    gls_col(e, b);
    g->Rectf(0.0f, 0.0f, 1.0f, 1.0f);    /* window (34, 14) to (54, 24) */
    gls_m_rect(e, 34, 14, 54, 24, col);
    /* the texture matrix: s moved by a half, a 2 x 1 texture's second texel */
    {
        static struct mt t;
        static const double zero[4] = { 0, 0, 0, 0 };
        double tm[16], tc[16];
        GLuint name = 1312;
        gls_mt_init(&t, 2, 1, MB_RGBA);
        t.minf = t.magf = GL_NEAREST;
        t.ws = t.wt = GL_CLAMP;
        for (i = 0; i < 8; i++) t.tx[0][i] = (unsigned char)(i < 4 ? 32 : 224 - 32 * (i - 4));
        t.tx[0][3] = t.tx[0][7] = 255;
        g->BindTexture(GL_TEXTURE_2D, name);
        gls_tex_params(e, &t);
        gls_tex_upload(e, &t, 0, GL_RGBA, GL_RGBA);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        g->Enable(GL_TEXTURE_2D);
        g->MatrixMode(GL_TEXTURE);
        tr_ts(tm, 0.5, 0, 1, 1);
        for (i = 0; i < 16; i++) f[i] = (GLfloat)tm[i];
        g->LoadTransposeMatrixf(f);
        tr_cols(tm, tc);
        gls_say(e, tr_query(e, GL_TEXTURE_MATRIX, GL_TRANSPOSE_TEXTURE_MATRIX, tc), "glLoadTransposeMatrixf (texture)",
                "GL_TEXTURE_MATRIX and GL_TRANSPOSE_TEXTURE_MATRIX");
        g->MatrixMode(GL_MODELVIEW);
        g->LoadIdentity();
        g->Begin(GL_QUADS);
        g->TexCoord2f(0.25f, 0.5f); gls_vtx(e, 4, 36);
        g->TexCoord2f(0.25f, 0.5f); gls_vtx(e, 14, 36);
        g->TexCoord2f(0.25f, 0.5f); gls_vtx(e, 14, 44);
        g->TexCoord2f(0.25f, 0.5f); gls_vtx(e, 4, 44);
        g->End();
        {
            double tx[4], o[4];
            int x, y;
            gls_mt_texel(&t, 0, 1, 0, tx);
            gls_m_env(GL_REPLACE, MB_RGBA, zero, tx, zero, o);
            for (y = 36; y < 44; y++)
                for (x = 4; x < 14; x++) gls_m_set(e, x, y, o, 2);
        }
        g->Disable(GL_TEXTURE_2D);
        g->BindTexture(GL_TEXTURE_2D, 0);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        g->DeleteTextures(1, &name);
        g->MatrixMode(GL_TEXTURE);
        g->LoadIdentity();
        g->MatrixMode(GL_MODELVIEW);
    }
    gls_expect_error(e, GL_NO_ERROR, "the transposed matrices");
    gls_check(e, "rectangles under transposed projection, modelview and texture matrices, and from a list");
    /* feedback: the CPU pipeline transforms by the same matrices */
    {
        static GLfloat fb[16];
        GLint n;
        tr_ts(t2, 5.25, 6.5, 4, 2);
        for (i = 0; i < 16; i++) f[i] = (GLfloat)t2[i];
        for (i = 0; i < 16; i++) fb[i] = -1.0f;
        g->LoadTransposeMatrixf(f);
        g->FeedbackBuffer(16, GL_2D, fb);
        g->RenderMode(GL_FEEDBACK);
        g->Begin(GL_POINTS);
        g->Vertex2f(1.0f, 3.0f);         /* window (9.25, 12.5) */
        g->End();
        n = g->RenderMode(GL_RENDER);
        gls_say(e, err_of(e) == GL_NO_ERROR && n == 3 && fb[0] == (GLfloat)GL_POINT_TOKEN &&
                       absd(fb[1] - 9.25) < 1e-3 && absd(fb[2] - 12.5) < 1e-3,
                "feedback under a transposed modelview", "%d values: (%d/100, %d/100)", n, (int)(fb[1] * 100),
                (int)(fb[2] * 100));
        g->LoadIdentity();
    }
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
    g->MatrixMode(GL_MODELVIEW);
}

/* ------------------------------------------------------------ core13/multisample-state */

static void ms_state(struct gls *e, const char *what, int ms, int a2c, int a2o, int cov, double value, int inv)
{
    const struct gls_gl *g = &e->gl;
    GLfloat v = -1.0f;
    GLboolean b = 7;
    int on[4];
    g->GetFloatv(GL_SAMPLE_COVERAGE_VALUE, &v);
    g->GetBooleanv(GL_SAMPLE_COVERAGE_INVERT, &b);
    on[0] = g->IsEnabled(GL_MULTISAMPLE) == GL_TRUE;
    on[1] = g->IsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE) == GL_TRUE;
    on[2] = g->IsEnabled(GL_SAMPLE_ALPHA_TO_ONE) == GL_TRUE;
    on[3] = g->IsEnabled(GL_SAMPLE_COVERAGE) == GL_TRUE;
    gls_say(e, err_of(e) == GL_NO_ERROR && on[0] == ms && on[1] == a2c && on[2] == a2o && on[3] == cov &&
                   absd(v - value) < 1e-6 && b == (inv ? GL_TRUE : GL_FALSE),
            what, "enables %d%d%d%d, value %d/1000, invert %u", on[0], on[1], on[2], on[3], (int)(v * 1000), b);
}

/* three rectangles of palette colours at alpha 128 / 255 (unblended) */
static void ms_draw(struct gls *e)
{
    static const int ci[3] = { 1, 3, 4 };
    int k;
    for (k = 0; k < 3; k++) {
        double c[4];
        GLubyte b[4];
        gls_colour_of(ci[k], c, b);
        b[3] = 128;
        c[3] = 128 / 255.0;
        gls_col(e, b);
        e->gl.Rectf((GLfloat)(4 + 18 * k), 6.0f, (GLfloat)(18 + 18 * k), 30.0f);
        gls_m_rect(e, 4 + 18 * k, 6, 18 + 18 * k, 30, c);
    }
}

static void s_multisample_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint sb = -1, sn = -1;
    if (!gls_core(e, 13)) return;
    if (!g->SampleCoverage) {
        gls_say(e, 0, "glSampleCoverage", "no entry at GL 1.3");
        return;
    }
    ms_state(e, "the initial state", 1, 0, 0, 0, 1.0, 0);
    g->GetIntegerv(GL_SAMPLE_BUFFERS, &sb);
    g->GetIntegerv(GL_SAMPLES, &sn);
    /* the drawable's sample buffers as GL sees them (gls.app_ms): forced
     * FSAA is below GL (0 and 0) */
    gls_say(e, err_of(e) == GL_NO_ERROR && (e->app_ms ? sb == 1 && sn >= 2 : sb == 0 && sn == 0),
            "GL_SAMPLE_BUFFERS, GL_SAMPLES", "%d, %d (sample buffers %d)", sb, sn, e->app_ms);
    g->SampleCoverage(2.5f, GL_TRUE);
    ms_state(e, "glSampleCoverage(2.5, GL_TRUE): clamped", 1, 0, 0, 0, 1.0, 1);
    g->SampleCoverage(-0.5f, GL_FALSE);
    ms_state(e, "glSampleCoverage(-0.5, GL_FALSE): clamped", 1, 0, 0, 0, 0.0, 0);
    g->SampleCoverage(0.375f, GL_TRUE);
    g->Enable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    ms_state(e, "glSampleCoverage(0.375, GL_TRUE)", 1, 1, 0, 0, 0.375, 1);
    /* the attribute group */
    g->PushAttrib(GL_MULTISAMPLE_BIT);
    g->Disable(GL_MULTISAMPLE);
    g->Disable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    g->Enable(GL_SAMPLE_ALPHA_TO_ONE);
    g->Enable(GL_SAMPLE_COVERAGE);
    g->SampleCoverage(0.75f, GL_FALSE);
    ms_state(e, "changed under glPushAttrib(GL_MULTISAMPLE_BIT)", 0, 0, 1, 1, 0.75, 0);
    g->PopAttrib();
    ms_state(e, "back after glPopAttrib", 1, 1, 0, 0, 0.375, 1);
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~(GLbitfield)(GL_MULTISAMPLE_BIT | GL_ENABLE_BIT));
    g->SampleCoverage(0.5f, GL_FALSE);
    g->Disable(GL_MULTISAMPLE);
    g->PopAttrib();
    ms_state(e, "kept by a pop of the other groups", 0, 1, 0, 0, 0.5, 0);
    g->Enable(GL_MULTISAMPLE);
    g->Disable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    /* in a list */
    g->NewList(1321, GL_COMPILE);
    g->SampleCoverage(0.25f, GL_TRUE);
    g->Enable(GL_SAMPLE_COVERAGE);
    g->EndList();
    ms_state(e, "compiled, not done", 1, 0, 0, 0, 0.5, 0);
    g->CallList(1321);
    g->DeleteLists(1321, 1);
    ms_state(e, "the list called", 1, 0, 0, 1, 0.25, 1);
    g->Disable(GL_SAMPLE_COVERAGE);
    g->SampleCoverage(1.0f, GL_FALSE);
    if (e->app_ms) {
        gls_note(e, "a multisample buffer: 4.1.3 applies, the pictures are not judged here (the msaa group)");
        return;
    }
    /* no multisample buffer: no setting changes what is drawn (4.1.3) */
    gls_clear_to(e, 0, 0, 0, 255);
    ms_draw(e);
    gls_check(e, "drawn with GL_MULTISAMPLE on (the initial state)");
    gls_clear_to(e, 0, 0, 0, 255);
    g->Disable(GL_MULTISAMPLE);
    ms_draw(e);
    gls_check(e, "drawn with GL_MULTISAMPLE off");
    gls_clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_MULTISAMPLE);
    g->Enable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    g->Enable(GL_SAMPLE_ALPHA_TO_ONE);
    g->Enable(GL_SAMPLE_COVERAGE);
    g->SampleCoverage(0.0f, GL_FALSE);
    ms_draw(e);
    gls_check(e, "drawn with alpha to coverage, alpha to one and a coverage of 0: no multisample buffer, no change");
    gls_clear_to(e, 0, 0, 0, 255);
    g->SampleCoverage(1.0f, GL_TRUE);
    ms_draw(e);
    gls_check(e, "drawn with a coverage of 1 inverted: no change");
    g->Disable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    g->Disable(GL_SAMPLE_ALPHA_TO_ONE);
    g->Disable(GL_SAMPLE_COVERAGE);
    g->SampleCoverage(1.0f, GL_FALSE);
    gls_expect_error(e, GL_NO_ERROR, "the multisample state");
}

/* ------------------------------------------------------------ core13/compressed */

#define CF_MAX 256

static void s_compressed(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { GLint generic; GLenum base_enum; int base; GLenum size; const char *name; } gen[6] = {
        { GL_COMPRESSED_ALPHA, GL_ALPHA, MB_A, GL_TEXTURE_ALPHA_SIZE, "GL_COMPRESSED_ALPHA" },
        { GL_COMPRESSED_LUMINANCE, GL_LUMINANCE, MB_L, GL_TEXTURE_LUMINANCE_SIZE, "GL_COMPRESSED_LUMINANCE" },
        { GL_COMPRESSED_LUMINANCE_ALPHA, GL_LUMINANCE_ALPHA, MB_LA, GL_TEXTURE_LUMINANCE_SIZE,
          "GL_COMPRESSED_LUMINANCE_ALPHA" },
        { GL_COMPRESSED_INTENSITY, GL_INTENSITY, MB_I, GL_TEXTURE_INTENSITY_SIZE, "GL_COMPRESSED_INTENSITY" },
        { GL_COMPRESSED_RGB, GL_RGB, MB_RGB, GL_TEXTURE_RED_SIZE, "GL_COMPRESSED_RGB" },
        { GL_COMPRESSED_RGBA, GL_RGBA, MB_RGBA, GL_TEXTURE_ALPHA_SIZE, "GL_COMPRESSED_RGBA" },
    };
    static const double white[4] = { 1, 1, 1, 1 }, zero[4] = { 0, 0, 0, 0 };
    static GLint fmts[CF_MAX + 4];
    static struct mt t;
    static GLubyte img[64 * 4], out[64];
    GLint n = -1, v = -7, w = -7, k, judged = 0;
    GLuint name = 1331;
    unsigned i;
    int ok;
    if (!gls_core(e, 13)) return;
    if (!g->CompressedTexImage2D || !g->CompressedTexSubImage2D || !g->GetCompressedTexImage ||
        !g->CompressedTexImage1D || !g->CompressedTexImage3D) {
        gls_say(e, 0, "glCompressedTexImage*, glGetCompressedTexImage", "no entry at GL 1.3");
        return;
    }
    /* the formats offered: as many as the number says, none generic */
    g->GetIntegerv(GL_NUM_COMPRESSED_TEXTURE_FORMATS, &n);
    ok = err_of(e) == GL_NO_ERROR && n >= 0 && n <= CF_MAX;
    if (ok) {
        for (k = 0; k < CF_MAX + 4; k++) fmts[k] = -7;
        g->GetIntegerv(GL_COMPRESSED_TEXTURE_FORMATS, fmts);
        ok = err_of(e) == GL_NO_ERROR;
        for (k = 0; ok && k < n + 4; k++)
            ok = k < n ? fmts[k] != -7 && (fmts[k] < GL_COMPRESSED_ALPHA || fmts[k] > GL_COMPRESSED_RGBA) : fmts[k] == -7;
    }
    gls_say(e, ok, "GL_NUM_COMPRESSED_TEXTURE_FORMATS, GL_COMPRESSED_TEXTURE_FORMATS", "%d formats, none generic", n);
    /* the hint (5.6) */
    g->Hint(GL_TEXTURE_COMPRESSION_HINT, GL_NICEST);
    g->GetIntegerv(GL_TEXTURE_COMPRESSION_HINT, &v);
    gls_say(e, err_of(e) == GL_NO_ERROR && v == GL_NICEST, "glHint(GL_TEXTURE_COMPRESSION_HINT, GL_NICEST)", "0x%x", v);
    g->Hint(GL_TEXTURE_COMPRESSION_HINT, GL_TEXTURE_2D);
    gls_expect_error(e, GL_INVALID_ENUM, "glHint(GL_TEXTURE_COMPRESSION_HINT) of no mode");
    g->Hint(GL_TEXTURE_COMPRESSION_HINT, GL_DONT_CARE);
    /* the generic formats: each a 2 x 2 texture drawn on a white fragment */
    gls_clear_to(e, 0, 0, 0, 255);
    g->BindTexture(GL_TEXTURE_2D, name);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Color4f(1.0f, 1.0f, 1.0f, 1.0f);
    for (i = 0; i < 6; i++) {
        GLint cmp = -7, ifmt = -7, bits = -7, x0 = 4 + 10 * (GLint)(i % 6), y0 = 4;
        tex_2x2(&t, gen[i].base, (int)i);
        gls_tex_params(e, &t);
        {   /* the client image: RGBA bytes whose base-format components are the model's */
            unsigned j, c;
            static const unsigned char vv[8] = { 255, 32, 224, 64, 192, 96, 160, 128 };
            for (j = 0; j < 4; j++)
                for (c = 0; c < 4; c++) img[j * 4 + c] = vv[(j * 3 + c * 5 + i) % 8];
        }
        g->TexImage2D(GL_TEXTURE_2D, 0, gen[i].generic, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        gls_expect_error(e, GL_NO_ERROR, gen[i].name);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED, &cmp);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, gen[i].size, &bits);
        if (err_of(e) != GL_NO_ERROR || (cmp != GL_FALSE && cmp != GL_TRUE)) {
            gls_say(e, 0, gen[i].name, "the level's parameters: an error, GL_TEXTURE_COMPRESSED %d", cmp);
            continue;
        }
        if (cmp == GL_TRUE) {           /* the GL chose a specific format: compressed, lossy, not judged */
            g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE, &w);
            gls_say(e, err_of(e) == GL_NO_ERROR && w > 0 && (ifmt < GL_COMPRESSED_ALPHA || ifmt > GL_COMPRESSED_RGBA),
                    gen[i].name, "stored compressed as 0x%x, %d bytes (not drawn)", ifmt, w);
            continue;
        }
        /* not compressed: 3.8.1 replaced the format by its base format */
        gls_say(e, ifmt == (GLint)gen[i].base_enum && bits > 0, gen[i].name,
                "not compressed: GL_TEXTURE_INTERNAL_FORMAT 0x%x (the base format 0x%x), %d bits", ifmt,
                gen[i].base_enum, bits);
        w = -7;
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE, &w);
        gls_say(e, err_of(e) == GL_INVALID_OPERATION && w == -7, gen[i].name,
                "GL_TEXTURE_COMPRESSED_IMAGE_SIZE of an uncompressed level: GL_INVALID_OPERATION");
        for (k = 0; k < 64; k++) out[k] = 0x5a;
        g->GetCompressedTexImage(GL_TEXTURE_2D, 0, out);
        gls_say(e, err_of(e) == GL_INVALID_OPERATION && out[0] == 0x5a, gen[i].name,
                "glGetCompressedTexImage of an uncompressed level: GL_INVALID_OPERATION, nothing written");
        g->Enable(GL_TEXTURE_2D);
        gls_tquad(e, x0, y0, x0 + 8, y0 + 8, 0, 0, 1, 1);
        g->Disable(GL_TEXTURE_2D);
        gls_m_tquad(e, &t, x0, y0, x0 + 8, y0 + 8, 0, 0, 1, 1, -1, GL_MODULATE, white, zero, NULL, 2);
        judged++;
    }
    /* compiled into a list: the generic format kept as given, the image its base format's */
    tex_2x2(&t, MB_LA, 5);
    {
        unsigned j, c;
        static const unsigned char vv[8] = { 255, 32, 224, 64, 192, 96, 160, 128 };
        for (j = 0; j < 4; j++)
            for (c = 0; c < 4; c++) img[j * 4 + c] = vv[(j * 3 + c * 5 + 5) % 8];
    }
    g->NewList(1331, GL_COMPILE);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_LUMINANCE_ALPHA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    g->EndList();
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, out);     /* overwritten by the list */
    g->CallList(1331);
    g->DeleteLists(1331, 1);
    {
        GLint cmp = -7;
        g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED, &cmp);
        if (err_of(e) == GL_NO_ERROR && cmp == GL_FALSE) {
            g->Enable(GL_TEXTURE_2D);
            gls_tquad(e, 4, 20, 12, 28, 0, 0, 1, 1);
            g->Disable(GL_TEXTURE_2D);
            gls_m_tquad(e, &t, 4, 20, 12, 28, 0, 0, 1, 1, -1, GL_MODULATE, white, zero, NULL, 2);
            judged++;
        }
    }
    gls_expect_error(e, GL_NO_ERROR, "the generic formats drawn");
    if (judged) gls_check(e, "the generic compressed formats sampled as their base formats (not compressed)");
    /* 1D, 3D, a copy and a proxy take them too */
    g->BindTexture(GL_TEXTURE_1D, 1332);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_COMPRESSED_RGBA, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    gls_expect_error(e, GL_NO_ERROR, "glTexImage1D(GL_COMPRESSED_RGBA)");
    if (g->TexImage3D) {
        g->BindTexture(GL_TEXTURE_3D, 1333);
        g->TexImage3D(GL_TEXTURE_3D, 0, GL_COMPRESSED_RGB, 2, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        gls_expect_error(e, GL_NO_ERROR, "glTexImage3D(GL_COMPRESSED_RGB)");
        g->BindTexture(GL_TEXTURE_3D, 0);
    }
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_INTENSITY, 0, 0, 4, 4, 0);
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage2D(GL_COMPRESSED_INTENSITY)");
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_COMPRESSED_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    v = w = -7;
    g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &v);
    gls_say(e, err_of(e) == GL_NO_ERROR && v == 64, "GL_PROXY_TEXTURE_2D, GL_COMPRESSED_RGBA", "width %d", v);
    g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED_IMAGE_SIZE, &w);
    gls_say(e, err_of(e) == GL_INVALID_OPERATION && w == -7, "GL_TEXTURE_COMPRESSED_IMAGE_SIZE of a proxy",
            "GL_INVALID_OPERATION (6.1.3)");
    /* the compressed commands with a generic format (3.8.3) */
    g->BindTexture(GL_TEXTURE_2D, name);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    for (i = 0; i < 6; i++) {
        g->CompressedTexImage2D(GL_TEXTURE_2D, 0, (GLenum)gen[i].generic, 4, 4, 0, 16, img);
        gls_say(e, err_of(e) == GL_INVALID_ENUM, "glCompressedTexImage2D", "%s: GL_INVALID_ENUM", gen[i].name);
    }
    g->CompressedTexImage1D(GL_TEXTURE_1D, 0, GL_COMPRESSED_RGB, 4, 0, 8, img);
    gls_expect_error(e, GL_INVALID_ENUM, "glCompressedTexImage1D(GL_COMPRESSED_RGB)");
    g->CompressedTexImage3D(GL_TEXTURE_3D, 0, GL_COMPRESSED_RGB, 4, 4, 4, 0, 32, img);
    gls_expect_error(e, GL_INVALID_ENUM, "glCompressedTexImage3D(GL_COMPRESSED_RGB)");
    g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_COMPRESSED_RGBA, 16, img);
    gls_expect_error(e, GL_INVALID_ENUM, "glCompressedTexSubImage2D(GL_COMPRESSED_RGBA)");
    g->CompressedTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, 64, img);
    gls_expect_error(e, GL_INVALID_ENUM, "glCompressedTexImage2D(GL_RGBA): an uncompressed format");
    if (n == 0) {                       /* no specific format: S3TC's numbers are none (gl/: X3) */
        g->CompressedTexImage2D(GL_TEXTURE_2D, 0, 0x83f1, 4, 4, 0, 16, img);
        gls_expect_error(e, GL_INVALID_ENUM, "glCompressedTexImage2D(0x83f1) with no format offered");
        g->CompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, 0x83f0, 8, img);
        gls_expect_error(e, GL_INVALID_ENUM, "glCompressedTexSubImage2D(0x83f0) with no format offered");
    }
    for (k = 0; k < 64; k++) out[k] = 0x5a;
    g->GetCompressedTexImage(GL_TEXTURE_2D, 0, out);
    gls_say(e, err_of(e) == GL_INVALID_OPERATION && out[0] == 0x5a, "glGetCompressedTexImage of GL_RGBA",
            "GL_INVALID_OPERATION, nothing written (6.1.4)");
    v = -7;
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED, &v);
    gls_say(e, err_of(e) == GL_NO_ERROR && v == GL_FALSE, "GL_TEXTURE_COMPRESSED of GL_RGBA", "%d", v);
    /* compiled: no error until the list runs */
    g->NewList(1334, GL_COMPILE);
    g->CompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB, 4, 4, 0, 8, img);
    g->EndList();
    gls_expect_error(e, GL_NO_ERROR, "glCompressedTexImage2D compiled");
    g->CallList(1334);
    g->DeleteLists(1334, 1);
    gls_expect_error(e, GL_INVALID_ENUM, "glCompressedTexImage2D(GL_COMPRESSED_RGB) from a list");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->BindTexture(GL_TEXTURE_1D, 0);
    {
        GLuint del[3] = { 1331, 1332, 1333 };
        g->DeleteTextures(3, del);
    }
}

/* ------------------------------------------------------------ core13/cube-proxy */

static GLint cp_lvp(struct gls *e, GLint level, GLenum p)
{
    GLint v = -7;
    e->gl.GetTexLevelParameteriv(GL_PROXY_TEXTURE_CUBE_MAP, level, p, &v);
    return v;
}

static void s_cube_proxy(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte px[16];
    GLint b = -1, max = 0, wv, hv, rv;
    g->GetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &b);
    if (err_of(e) != GL_NO_ERROR || b < 0) {
        if (!gls_core(e, 13)) return;
        gls_say(e, 0, "GL_TEXTURE_CUBE_MAP", "no cube maps at GL 1.3");
        return;
    }
    g->GetIntegerv(GL_MAX_CUBE_MAP_TEXTURE_SIZE, &max);
    gls_say(e, err_of(e) == GL_NO_ERROR && max >= 16, "GL_MAX_CUBE_MAP_TEXTURE_SIZE", "%d", max);
    if (max < 16) return;
    g->TexImage2D(GL_PROXY_TEXTURE_CUBE_MAP, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    wv = cp_lvp(e, 0, GL_TEXTURE_WIDTH);
    hv = cp_lvp(e, 0, GL_TEXTURE_HEIGHT);
    rv = cp_lvp(e, 0, GL_TEXTURE_RED_SIZE);
    gls_say(e, err_of(e) == GL_NO_ERROR && wv == 64 && hv == 64 && rv > 0, "GL_PROXY_TEXTURE_CUBE_MAP 64 x 64",
            "recorded: %d x %d, %d red bits", wv, hv, rv);
    g->TexImage2D(GL_PROXY_TEXTURE_CUBE_MAP, 1, GL_LUMINANCE, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    wv = cp_lvp(e, 1, GL_TEXTURE_WIDTH);
    rv = cp_lvp(e, 1, GL_TEXTURE_LUMINANCE_SIZE);
    gls_say(e, err_of(e) == GL_NO_ERROR && wv == 16 && rv > 0, "GL_PROXY_TEXTURE_CUBE_MAP level 1, GL_LUMINANCE",
            "%d wide, %d luminance bits", wv, rv);
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    wv = cp_lvp(e, 0, GL_TEXTURE_WIDTH);
    gls_say(e, err_of(e) == GL_NO_ERROR && wv == 64, "the 2D proxy apart", "the cube map proxy's level 0 %d wide", wv);
    g->TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, GL_RGBA, 64, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gls_expect_error(e, GL_INVALID_VALUE, "a face of 64 x 32: not square");
    g->TexImage2D(GL_PROXY_TEXTURE_CUBE_MAP, 0, GL_RGBA, 64, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    wv = cp_lvp(e, 0, GL_TEXTURE_WIDTH);
    hv = cp_lvp(e, 0, GL_TEXTURE_HEIGHT);
    gls_say(e, err_of(e) == GL_NO_ERROR && wv == 0 && hv == 0, "GL_PROXY_TEXTURE_CUBE_MAP 64 x 32",
            "not square, not supported: zeroed, no error (3.8.1): %d x %d", wv, hv);
    if (max <= (1 << 14)) {
        g->TexImage2D(GL_PROXY_TEXTURE_CUBE_MAP, 0, GL_RGBA, 2 * max, 2 * max, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        wv = cp_lvp(e, 0, GL_TEXTURE_WIDTH);
        hv = cp_lvp(e, 0, GL_TEXTURE_HEIGHT);
        gls_say(e, err_of(e) == GL_NO_ERROR && wv == 0 && hv == 0, "GL_PROXY_TEXTURE_CUBE_MAP beyond the largest size",
                "zeroed, no error: %d x %d", wv, hv);
    }
    g->TexSubImage2D(GL_PROXY_TEXTURE_CUBE_MAP, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_ENUM, "glTexSubImage2D of the proxy");
    g->GetTexImage(GL_PROXY_TEXTURE_CUBE_MAP, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gls_expect_error(e, GL_INVALID_ENUM, "glGetTexImage of the proxy");
    g->TexImage1D(GL_PROXY_TEXTURE_CUBE_MAP, 0, GL_RGBA, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gls_expect_error(e, GL_INVALID_ENUM, "glTexImage1D of the cube map proxy");
    /* 5.4: executed, not compiled */
    g->NewList(1341, GL_COMPILE);
    g->TexImage2D(GL_PROXY_TEXTURE_CUBE_MAP, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    g->EndList();
    wv = cp_lvp(e, 0, GL_TEXTURE_WIDTH);
    gls_say(e, err_of(e) == GL_NO_ERROR && wv == 8, "GL_PROXY_TEXTURE_CUBE_MAP while a list is compiled",
            "executed (5.4): %d wide", wv);
    g->DeleteLists(1341, 1);
}

/* ------------------------------------------------------------ core13/version */

/* 6.1.11: "major.minor" or "major.minor.release", then nothing or a space
 * and vendor information; *v: 10 major + minor (as written: 45 for Mesa's
 * "4.5 ...") */
static int vf13(const GLubyte *s, int *v)
{
    int i = 0, major = 0, minor = 0, n;
    *v = 0;
    if (!s) return 0;
    for (n = 0; s[i] >= '0' && s[i] <= '9'; i++, n++) major = major * 10 + (s[i] - '0');
    if (!n || s[i++] != '.') return 0;
    for (n = 0; s[i] >= '0' && s[i] <= '9'; i++, n++) minor = minor * 10 + (s[i] - '0');
    if (!n) return 0;
    if (s[i] == '.') {
        for (i++, n = 0; s[i] >= '0' && s[i] <= '9'; i++) n++;
        if (!n) return 0;
    }
    if (s[i] != 0 && s[i] != ' ') return 0;
    *v = 10 * major + minor;
    return 1;
}

/* is `name` a word of GL_EXTENSIONS (compared as it is walked) */
static int ext13(struct gls *e, const char *name)
{
    const char *s = (const char *)e->gl.GetString(GL_EXTENSIONS);
    unsigned i;
    if (!s) return 0;
    while (*s) {
        while (*s == ' ') s++;
        for (i = 0; s[i] && s[i] != ' ' && s[i] == name[i]; i++) {
        }
        if ((!s[i] || s[i] == ' ') && !name[i]) return 1;
        while (*s && *s != ' ') s++;
    }
    return 0;
}

static GLint env_get(struct gls *e, GLenum pname)
{
    GLint v = -1;
    e->gl.GetTexEnviv(GL_TEXTURE_ENV, pname, &v);
    return v;
}

/* The version (appendix F of 1.3, every addition over 1.2.1, by its core
 * names only; no extension name is looked up, and test_gl_scenes runs this
 * scene with every extension row off, GL_OPT_CORE_ONLY): GL_VERSION's form
 * and the version in force; the 46 core entries; multitexture (F.4: the
 * selectors, a unit's current coordinates, its coordinate array); cube
 * maps (F.2: the enable, the binding, the six faces, the proxy, the
 * limit, the two coordinate generations); compressed textures (F.1: the
 * count of formats, the hint, a generic internal format, the image's
 * GL_TEXTURE_COMPRESSED); multisample (F.3: the four enables, the coverage
 * and its group, the buffers' counts); the environments (F.5-F.7: GL_ADD,
 * GL_COMBINE with table 6.17's initial values of its fourteen names, the
 * ten functions with GL_SUBTRACT and the two dot3 ones, the four sources,
 * the operands, the scales); the border clamp (F.8: each wrap of a 2D,
 * cube map and 3D texture); the transpose matrices (F.9: loaded and
 * multiplied, the three queries) */
static void s_version13(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    const GLubyte *s = g->GetString(GL_VERSION);
    static const GLubyte px[4] = { 10, 20, 30, 40 };
    static const GLfloat rows[16] = { 1, 0, 0, 5, 0, 2, 0, 6, 0, 0, 3, 7, 0, 0, 0, 1 };
    static const GLdouble rowsd[16] = { 2, 0, 0, 1, 0, 2, 0, 2, 0, 0, 2, 3, 0, 0, 0, 1 };
    GLfloat fv[16], tv[16], f4[4];
    GLint iv = -1, iv2 = -1;
    GLboolean bv = GL_FALSE;
    GLuint tex[3] = { 1381, 1382, 1383 };
    unsigned n = 0, k;
    int v = 0, ok = vf13(s, &v), i;
    gls_say(e, ok, "GL_VERSION", "\"%s\": major.minor[.release][ vendor]", s ? (const char *)s : "(null)");
    gls_say(e, ok && (v > 13 ? 13 : v) <= e->core, "GL_VERSION's number", "names %d.%d, %d.%d in force", v / 10, v % 10,
            e->core / 10, e->core % 10);
    if (!gls_core(e, 13)) return;
    (void)err_of(e);
    /* the 46 entries by their core names (34 multitexture, 4 transpose, 1 coverage, 7 compressed) */
#define E13(f) n += g->f != NULL
    E13(ActiveTexture); E13(ClientActiveTexture);
    E13(MultiTexCoord1d); E13(MultiTexCoord1dv); E13(MultiTexCoord1f); E13(MultiTexCoord1fv);
    E13(MultiTexCoord1i); E13(MultiTexCoord1iv); E13(MultiTexCoord1s); E13(MultiTexCoord1sv);
    E13(MultiTexCoord2d); E13(MultiTexCoord2dv); E13(MultiTexCoord2f); E13(MultiTexCoord2fv);
    E13(MultiTexCoord2i); E13(MultiTexCoord2iv); E13(MultiTexCoord2s); E13(MultiTexCoord2sv);
    E13(MultiTexCoord3d); E13(MultiTexCoord3dv); E13(MultiTexCoord3f); E13(MultiTexCoord3fv);
    E13(MultiTexCoord3i); E13(MultiTexCoord3iv); E13(MultiTexCoord3s); E13(MultiTexCoord3sv);
    E13(MultiTexCoord4d); E13(MultiTexCoord4dv); E13(MultiTexCoord4f); E13(MultiTexCoord4fv);
    E13(MultiTexCoord4i); E13(MultiTexCoord4iv); E13(MultiTexCoord4s); E13(MultiTexCoord4sv);
    E13(LoadTransposeMatrixf); E13(LoadTransposeMatrixd); E13(MultTransposeMatrixf); E13(MultTransposeMatrixd);
    E13(SampleCoverage);
    E13(CompressedTexImage3D); E13(CompressedTexImage2D); E13(CompressedTexImage1D);
    E13(CompressedTexSubImage3D); E13(CompressedTexSubImage2D); E13(CompressedTexSubImage1D);
    E13(GetCompressedTexImage);
#undef E13
    gls_say(e, n == 46, "the 1.3 entries", "%u of 46 given by their core names", n);
    if (!g->ActiveTexture || !g->ClientActiveTexture || !g->MultiTexCoord4f || !g->SampleCoverage ||
        !g->LoadTransposeMatrixf || !g->MultTransposeMatrixd)
        return;
    /* F.4 multitexture: the selectors, unit 1's coordinates and array */
    g->GetIntegerv(GL_MAX_TEXTURE_UNITS, &iv);
    gls_say(e, err_of(e) == GL_NO_ERROR && iv >= 2, "GL_MAX_TEXTURE_UNITS", "%d", iv);
    g->ActiveTexture(GL_TEXTURE1);
    g->ClientActiveTexture(GL_TEXTURE1);
    g->MultiTexCoord4f(GL_TEXTURE1, 0.25f, 0.5f, 0.75f, 2.0f);
    g->GetFloatv(GL_CURRENT_TEXTURE_COORDS, f4);
    g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    bv = g->IsEnabled(GL_TEXTURE_COORD_ARRAY);
    g->DisableClientState(GL_TEXTURE_COORD_ARRAY);
    g->GetIntegerv(GL_ACTIVE_TEXTURE, &iv);
    g->GetIntegerv(GL_CLIENT_ACTIVE_TEXTURE, &iv2);
    g->MultiTexCoord4f(GL_TEXTURE1, 0.0f, 0.0f, 0.0f, 1.0f);
    g->ActiveTexture(GL_TEXTURE0);
    g->ClientActiveTexture(GL_TEXTURE0);
    gls_say(e, err_of(e) == GL_NO_ERROR && iv == GL_TEXTURE1 && iv2 == GL_TEXTURE1 && f4[0] == 0.25f && f4[3] == 2.0f &&
                   bv == GL_TRUE,
            "multitexture", "GL_ACTIVE_TEXTURE 0x%x, GL_CLIENT_ACTIVE_TEXTURE 0x%x, unit 1's s %d/100, q %d/100, its array %d",
            iv, iv2, (int)(f4[0] * 100), (int)(f4[3] * 100), bv);
    /* F.2 cube maps */
    g->BindTexture(GL_TEXTURE_CUBE_MAP, tex[0]);
    for (i = 0; i < 6; i++)
        g->TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + (GLenum)i, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    g->Enable(GL_TEXTURE_CUBE_MAP);
    bv = g->IsEnabled(GL_TEXTURE_CUBE_MAP);
    g->Disable(GL_TEXTURE_CUBE_MAP);
    g->GetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &iv);
    gls_say(e, err_of(e) == GL_NO_ERROR && bv == GL_TRUE && iv == (GLint)tex[0], "cube maps",
            "the six faces, glIsEnabled(GL_TEXTURE_CUBE_MAP) %d, GL_TEXTURE_BINDING_CUBE_MAP %d", bv, iv);
    g->TexImage2D(GL_PROXY_TEXTURE_CUBE_MAP, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_CUBE_MAP, 0, GL_TEXTURE_WIDTH, &iv);
    g->GetIntegerv(GL_MAX_CUBE_MAP_TEXTURE_SIZE, &iv2);
    gls_say(e, err_of(e) == GL_NO_ERROR && iv == 8 && iv2 >= 16, "GL_PROXY_TEXTURE_CUBE_MAP, GL_MAX_CUBE_MAP_TEXTURE_SIZE",
            "%d wide, %d", iv, iv2);
    g->TexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP);
    g->TexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_NORMAL_MAP);
    g->GetTexGeniv(GL_S, GL_TEXTURE_GEN_MODE, &iv);
    g->GetTexGeniv(GL_T, GL_TEXTURE_GEN_MODE, &iv2);
    g->TexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    g->TexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    gls_say(e, err_of(e) == GL_NO_ERROR && iv == GL_REFLECTION_MAP && iv2 == GL_NORMAL_MAP,
            "GL_REFLECTION_MAP, GL_NORMAL_MAP", "0x%x, 0x%x", iv, iv2);
    /* F.8 the border clamp on each target's wraps */
    ok = 1;
    {
        static const GLenum wr[3] = { GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R };
        for (i = 0; i < 3; i++) {
            g->TexParameteri(GL_TEXTURE_CUBE_MAP, wr[i], GL_CLAMP_TO_BORDER);
            g->GetTexParameteriv(GL_TEXTURE_CUBE_MAP, wr[i], &iv);
            if (iv != GL_CLAMP_TO_BORDER) ok = 0;
        }
    }
    g->BindTexture(GL_TEXTURE_CUBE_MAP, 0);
    g->BindTexture(GL_TEXTURE_2D, tex[1]);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLfloat)GL_CLAMP_TO_BORDER);
    g->GetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &iv);
    if (iv != GL_CLAMP_TO_BORDER) ok = 0;
    if (g->TexImage3D) {
        g->BindTexture(GL_TEXTURE_3D, tex[2]);
        g->TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_BORDER);
        g->GetTexParameteriv(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, &iv);
        if (iv != GL_CLAMP_TO_BORDER) ok = 0;
        g->BindTexture(GL_TEXTURE_3D, 0);
    }
    gls_say(e, err_of(e) == GL_NO_ERROR && ok, "GL_CLAMP_TO_BORDER", "s, t, r of a cube map, s, t of a 2D texture%s",
            g->TexImage3D ? ", r of a 3D texture" : "");
    /* F.1 compressed textures: with or without formats, a generic one is taken */
    g->GetIntegerv(GL_NUM_COMPRESSED_TEXTURE_FORMATS, &iv);
    g->Hint(GL_TEXTURE_COMPRESSION_HINT, GL_NICEST);
    g->GetIntegerv(GL_TEXTURE_COMPRESSION_HINT, &iv2);
    g->Hint(GL_TEXTURE_COMPRESSION_HINT, GL_DONT_CARE);
    gls_say(e, err_of(e) == GL_NO_ERROR && iv >= 0 && iv2 == GL_NICEST,
            "GL_NUM_COMPRESSED_TEXTURE_FORMATS, GL_TEXTURE_COMPRESSION_HINT", "%d, 0x%x", iv, iv2);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    iv = -1;
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED, &iv);
    gls_say(e, err_of(e) == GL_NO_ERROR && (iv == GL_TRUE || iv == GL_FALSE), "GL_COMPRESSED_RGB",
            "taken, GL_TEXTURE_COMPRESSED %d", iv);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(3, tex);
    /* F.3 multisample: the state, whatever the pixel format has */
    bv = g->IsEnabled(GL_MULTISAMPLE);
    g->Enable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    g->Enable(GL_SAMPLE_ALPHA_TO_ONE);
    g->Enable(GL_SAMPLE_COVERAGE);
    g->PushAttrib(GL_MULTISAMPLE_BIT);
    g->SampleCoverage(0.5f, GL_TRUE);
    g->GetFloatv(GL_SAMPLE_COVERAGE_VALUE, f4);
    g->GetIntegerv(GL_SAMPLE_COVERAGE_INVERT, &iv);
    g->PopAttrib();
    g->GetFloatv(GL_SAMPLE_COVERAGE_VALUE, &f4[1]);
    ok = g->IsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE) && g->IsEnabled(GL_SAMPLE_ALPHA_TO_ONE) && g->IsEnabled(GL_SAMPLE_COVERAGE);
    g->Disable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    g->Disable(GL_SAMPLE_ALPHA_TO_ONE);
    g->Disable(GL_SAMPLE_COVERAGE);
    g->GetIntegerv(GL_SAMPLE_BUFFERS, &iv2);
    gls_say(e, err_of(e) == GL_NO_ERROR && bv == GL_TRUE && ok && f4[0] == 0.5f && iv == GL_TRUE && f4[1] == 1.0f &&
                   iv2 >= 0,
            "multisample", "GL_MULTISAMPLE %d at first, the three enables %d, coverage %d/100 inverted %d, popped %d/100, "
            "GL_SAMPLE_BUFFERS %d", bv, ok, (int)(f4[0] * 100), iv, (int)(f4[1] * 100), iv2);
    /* F.5-F.7: the environments on unit 1 (its combine state as table 6.17 begins it) */
    g->ActiveTexture(GL_TEXTURE1);
    {
        static const GLenum nm[14] = { GL_COMBINE_RGB, GL_COMBINE_ALPHA, GL_SOURCE0_RGB, GL_SOURCE1_RGB, GL_SOURCE2_RGB,
                                       GL_SOURCE0_ALPHA, GL_SOURCE1_ALPHA, GL_SOURCE2_ALPHA, GL_OPERAND0_RGB,
                                       GL_OPERAND1_RGB, GL_OPERAND2_RGB, GL_OPERAND0_ALPHA, GL_OPERAND1_ALPHA,
                                       GL_OPERAND2_ALPHA };
        static const GLint init[14] = { GL_MODULATE, GL_MODULATE, GL_TEXTURE, GL_PREVIOUS, GL_CONSTANT, GL_TEXTURE,
                                        GL_PREVIOUS, GL_CONSTANT, GL_SRC_COLOR, GL_SRC_COLOR, GL_SRC_ALPHA,
                                        GL_SRC_ALPHA, GL_SRC_ALPHA, GL_SRC_ALPHA };
        unsigned bad = 0;
        GLfloat sc[2] = { 0, 0 };
        for (k = 0; k < 14; k++)
            if (env_get(e, nm[k]) != init[k]) bad++;
        g->GetTexEnvfv(GL_TEXTURE_ENV, GL_RGB_SCALE, &sc[0]);
        g->GetTexEnvfv(GL_TEXTURE_ENV, GL_ALPHA_SCALE, &sc[1]);
        gls_say(e, err_of(e) == GL_NO_ERROR && !bad && sc[0] == 1.0f && sc[1] == 1.0f, "table 6.17's combine state",
                "unit 1's sixteen names at their initial values: %u wrong, scales %d/10, %d/10", bad, (int)(sc[0] * 10),
                (int)(sc[1] * 10));
    }
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
    iv = env_get(e, GL_TEXTURE_ENV_MODE);
    gls_say(e, err_of(e) == GL_NO_ERROR && iv == GL_ADD, "GL_ADD", "GL_TEXTURE_ENV_MODE 0x%x", iv);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    {
        static const GLenum rgbf[8] = { GL_REPLACE, GL_MODULATE, GL_ADD, GL_ADD_SIGNED, GL_INTERPOLATE, GL_SUBTRACT,
                                         GL_DOT3_RGB, GL_DOT3_RGBA };
        static const GLenum srcs[4] = { GL_TEXTURE, GL_CONSTANT, GL_PRIMARY_COLOR, GL_PREVIOUS };
        static const GLenum ops[4] = { GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA };
        unsigned bad = 0;
        GLfloat sc[2] = { 0, 0 };
        for (k = 0; k < 8; k++) {
            g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, (GLint)rgbf[k]);
            if (err_of(e) != GL_NO_ERROR || env_get(e, GL_COMBINE_RGB) != (GLint)rgbf[k]) bad++;
            if (k < 6) {
                g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, (GLint)rgbf[k]);
                if (err_of(e) != GL_NO_ERROR || env_get(e, GL_COMBINE_ALPHA) != (GLint)rgbf[k]) bad++;
            }
        }
        for (k = 0; k < 4; k++) {
            g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB + k % 3, (GLint)srcs[k]);
            g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA + k % 3, (GLint)srcs[k]);
            g->TexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB + k % 3, (GLint)ops[k]);
            g->TexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA + k % 3, (GLint)ops[2 + (k & 1)]);
            if (err_of(e) != GL_NO_ERROR || env_get(e, GL_SOURCE0_RGB + k % 3) != (GLint)srcs[k] ||
                env_get(e, GL_SOURCE0_ALPHA + k % 3) != (GLint)srcs[k] ||
                env_get(e, GL_OPERAND0_RGB + k % 3) != (GLint)ops[k] ||
                env_get(e, GL_OPERAND0_ALPHA + k % 3) != (GLint)ops[2 + (k & 1)])
                bad++;
        }
        g->TexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 4.0f);
        g->TexEnvf(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 2.0f);
        g->GetTexEnvfv(GL_TEXTURE_ENV, GL_RGB_SCALE, &sc[0]);
        g->GetTexEnvfv(GL_TEXTURE_ENV, GL_ALPHA_SCALE, &sc[1]);
        gls_say(e, err_of(e) == GL_NO_ERROR && !bad && sc[0] == 4.0f && sc[1] == 2.0f, "GL_COMBINE",
                "the eight RGB and six alpha functions (GL_SUBTRACT, GL_DOT3_RGB, GL_DOT3_RGBA), the four sources, the "
                "four operands, GL_RGB_SCALE 4, GL_ALPHA_SCALE 2: %u wrong", bad);
        /* a texture unit as a source is GL 1.4's (GL_ARB_texture_env_crossbar) or GL_NV_texture_env_combine4's;
         * the version in force (e->core: 14 where it is built under GL_OPT_EXT_TEST, the string still 1.3) */
        if (v <= 13 && e->core <= 13 && !ext13(e, "GL_ARB_texture_env_crossbar") &&
            !ext13(e, "GL_NV_texture_env_combine4")) {
            g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE0);
            gls_expect_error(e, GL_INVALID_ENUM, "GL_TEXTURE0 as a source (not GL 1.3's)");
        }
        g->TexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
        g->TexEnvf(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 1.0f);
    }
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->ActiveTexture(GL_TEXTURE0);
    (void)err_of(e);
    /* F.9 the transpose matrices: loaded and multiplied, the plain and the transposed queries */
    g->MatrixMode(GL_MODELVIEW);
    g->PushMatrix();
    g->LoadTransposeMatrixf(rows);
    g->MultTransposeMatrixd(rowsd);
    g->GetFloatv(GL_MODELVIEW_MATRIX, fv);
    g->GetFloatv(GL_TRANSPOSE_MODELVIEW_MATRIX, tv);
    g->PopMatrix();
    ok = 1;
    {
        /* rows * rowsd, row-major, then column-major in fv */
        double m[16];
        int r, c, q;
        for (r = 0; r < 4; r++)
            for (c = 0; c < 4; c++) {
                m[r * 4 + c] = 0;
                for (q = 0; q < 4; q++) m[r * 4 + c] += (double)rows[r * 4 + q] * rowsd[q * 4 + c];
            }
        for (r = 0; r < 4; r++)
            for (c = 0; c < 4; c++)
                if (absd(fv[c * 4 + r] - m[r * 4 + c]) > 1e-5 || absd(tv[r * 4 + c] - m[r * 4 + c]) > 1e-5) ok = 0;
    }
    g->GetFloatv(GL_TRANSPOSE_PROJECTION_MATRIX, tv);
    g->GetFloatv(GL_TRANSPOSE_TEXTURE_MATRIX, fv);
    gls_say(e, err_of(e) == GL_NO_ERROR && ok && fv[0] == 1.0f && fv[3] == 0.0f, "the transpose matrices",
            "glLoadTransposeMatrixf, glMultTransposeMatrixd: GL_MODELVIEW_MATRIX and GL_TRANSPOSE_MODELVIEW_MATRIX %s; "
            "GL_TRANSPOSE_PROJECTION_MATRIX, _TEXTURE_MATRIX answered", ok ? "agree" : "differ");
}

const struct gls_scene gls_scenes_core13[] = {
    { "core13", "names", s_names },
    { "core13", "transpose", s_transpose },
    { "core13", "multisample-state", s_multisample_state },
    { "core13", "compressed", s_compressed },
    { "core13", "cube-proxy", s_cube_proxy },
    { "core13", "version", s_version13 },
    { NULL, NULL, NULL },
};

/* before every scene, while GL 1.3 is in force: the multisample state and
 * the compression hint at 1.3's initial values, both units' current
 * coordinates (0, 0, 0, 1), unit 0 active */
void gls_reset_core13(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    if (e->core < 13) return;           /* none of it is in force (an error would be logged) */
    if (g->SampleCoverage) g->SampleCoverage(1.0f, GL_FALSE);
    g->Enable(GL_MULTISAMPLE);
    g->Disable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    g->Disable(GL_SAMPLE_ALPHA_TO_ONE);
    g->Disable(GL_SAMPLE_COVERAGE);
    g->Hint(GL_TEXTURE_COMPRESSION_HINT, GL_DONT_CARE);
    if (g->MultiTexCoord4f) {
        g->MultiTexCoord4f(GL_TEXTURE0, 0.0f, 0.0f, 0.0f, 1.0f);
        g->MultiTexCoord4f(GL_TEXTURE1, 0.0f, 0.0f, 0.0f, 1.0f);
    }
    if (g->ActiveTexture) g->ActiveTexture(GL_TEXTURE0);
    if (g->ClientActiveTexture) g->ClientActiveTexture(GL_TEXTURE0);
}
