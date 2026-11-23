/* SPDX-License-Identifier: MIT */
/*
 * scenes_core12.c - the scenes of the rest of GL 1.2 and its version
 * (docs/history/plans/gl13-plan.md WP5, section 5; GL 1.2.1 2.8, 3.3, 3.4, 6.1.11,
 * tables 6.24-6.25): `core12` (range-max, ranges, version). Written
 * against the GL API and judged against GL's rules (scenes_int.h); a scene
 * asks gls_core for its version first and prints "not offered" without a
 * check when it is not in force. Every 1.2 glGet name is walked by
 * basic/get-all at the version in force (scenes_get.c, gettab.h).
 *
 * - range-max: one glDrawRangeElements of exactly GL_MAX_ELEMENTS_VERTICES
 *   vertices and GL_MAX_ELEMENTS_INDICES indices (2.8's recommended
 *   sizes, the limits' scene in caps.c), as GL_QUADS that each cover one
 *   pixel, the quads in layers over the drawable and every quad indexed
 *   in each of two permuted rounds: a pixel shows the colour of the last
 *   quad drawn on it, so a lost or reordered index changes the picture;
 *   with GL_UNSIGNED_INT and with GL_UNSIGNED_SHORT indices.
 * - ranges: the six point and line names of 1.2 against GL's rules: the
 *   smooth ones are GL 1.1's numbers, the aliased maxima at least the
 *   smooth ones rounded (3.3, 3.4). wide/points and wide/lines draw
 *   aliased points and lines up to the aliased maxima.
 * - version: GL_VERSION's form (6.1.11), the version named in force, and
 *   every 1.2 feature taken with no extension name asked: the entries,
 *   3D textures, BGRA, the packed types, edge clamping, the LOD control,
 *   GL_TEXTURE_WRAP_R on a 2D texture, normal rescaling, the separate
 *   specular colour, the pixel store's image fields.
 */
#include "scenes_int.h"

/* ------------------------------------------------------------ core12/range-max */

#define RM_VMAX 32768u                  /* gl/'s GL_MAX_ELEMENTS_VERTICES (gl_int.h GL_ELEMENTS_VMAX) */
#define RM_IMAX 65536u                  /* gl/'s GL_MAX_ELEMENTS_INDICES */

static GLfloat rm_v[RM_VMAX * 2];
static GLubyte rm_c[RM_VMAX * 4];
static GLuint rm_i[RM_IMAX];
static GLushort rm_s[RM_IMAX];
static int rm_last[GLS_MAX_W * GLS_MAX_H];

static unsigned gcd(unsigned a, unsigned b)
{
    while (b) {
        unsigned t = a % b;
        a = b;
        b = t;
    }
    return a;
}

/* quad k's palette colour: by its layer over the drawable */
static int rm_colour(unsigned k, unsigned cells)
{
    return 1 + (int)((k / cells) % 5u);
}

static void s_range_max(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint vmax = 0, imax = 0;
    unsigned nv, ni, nq, ns, cells = (unsigned)(e->w * e->h), a[2], q, k, r;
    double c[4], bg[4] = { 0, 0, 0, 1 };
    GLubyte cb[4];
    int x, y, round;
    if (!gls_core(e, 12)) return;
    if (!e->ext.DrawRangeElements) {
        gls_say(e, 0, "glDrawRangeElements", "no entry at GL 1.2");
        return;
    }
    g->GetIntegerv(GL_MAX_ELEMENTS_VERTICES, &vmax);
    g->GetIntegerv(GL_MAX_ELEMENTS_INDICES, &imax);
    gls_expect_error(e, GL_NO_ERROR, "GL_MAX_ELEMENTS_VERTICES, GL_MAX_ELEMENTS_INDICES");
    gls_say(e, vmax >= 4 && imax >= 4, "GL_MAX_ELEMENTS_VERTICES, _INDICES", "%d, %d", vmax, imax);
    if (vmax < 4 || imax < 4) return;
    /* gl/'s values are the buffers' sizes; a larger recommendation (Mesa's) is drawn at these */
    nv = (unsigned)vmax < RM_VMAX ? (unsigned)vmax : RM_VMAX;
    ni = (unsigned)imax < RM_IMAX ? (unsigned)imax : RM_IMAX;
    if ((unsigned)vmax > RM_VMAX || (unsigned)imax > RM_IMAX)
        gls_note(e, "drawn at %u vertices and %u indices (the scene's buffers)", nv, ni);
    nv &= ~3u;
    ni &= ~3u;
    nq = nv / 4;                        /* quads, each four vertices of its own */
    ns = ni / 4;                        /* quad slots in the index list */
    for (k = 0; k < nq; k++) {
        unsigned p = k % cells;
        GLfloat x0 = (GLfloat)(p % (unsigned)e->w), y0 = (GLfloat)(p / (unsigned)e->w);
        gls_colour_of(rm_colour(k, cells), c, cb);
        rm_v[k * 8 + 0] = x0;        rm_v[k * 8 + 1] = y0;
        rm_v[k * 8 + 2] = x0 + 1.0f; rm_v[k * 8 + 3] = y0;
        rm_v[k * 8 + 4] = x0 + 1.0f; rm_v[k * 8 + 5] = y0 + 1.0f;
        rm_v[k * 8 + 6] = x0;        rm_v[k * 8 + 7] = y0 + 1.0f;
        for (r = 0; r < 4; r++) {
            rm_c[k * 16 + r * 4 + 0] = cb[0];
            rm_c[k * 16 + r * 4 + 1] = cb[1];
            rm_c[k * 16 + r * 4 + 2] = cb[2];
            rm_c[k * 16 + r * 4 + 3] = cb[3];
        }
    }
    /* two permutations of the quads (multipliers prime to nq), one a round */
    a[0] = 4093u % nq;
    a[1] = 2731u % nq;
    for (r = 0; r < 2; r++)
        while (a[r] == 0 || gcd(a[r], nq) != 1) a[r] = (a[r] + 1) % nq;
    for (x = 0; x < (int)cells; x++) rm_last[x] = -1;
    for (q = 0; q < ns; q++) {
        unsigned rr = (q / nq) & 1u, j = q % nq;
        k = (j * a[rr] + q / nq) % nq;
        for (r = 0; r < 4; r++) {
            rm_i[q * 4 + r] = k * 4 + r;
            rm_s[q * 4 + r] = (GLushort)(k * 4 + r);
        }
        rm_last[k % cells] = (int)k;
    }
    g->VertexPointer(2, GL_FLOAT, 0, rm_v);
    g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, rm_c);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_COLOR_ARRAY);
    for (round = 0; round < 2; round++) {
        gls_clear_to(e, 0, 0, 0, 255);
        if (round == 0)
            e->ext.DrawRangeElements(GL_QUADS, 0, nv - 1, (GLsizei)ni, GL_UNSIGNED_INT, rm_i);
        else
            e->ext.DrawRangeElements(GL_QUADS, 0, nv - 1, (GLsizei)ni, GL_UNSIGNED_SHORT, rm_s);
        gls_expect_error(e, GL_NO_ERROR, round == 0 ? "the draw (GL_UNSIGNED_INT)" : "the draw (GL_UNSIGNED_SHORT)");
        for (y = 0; y < e->h; y++)
            for (x = 0; x < e->w; x++) {
                int l = rm_last[y * e->w + x];
                if (l < 0) {
                    gls_m_set(e, x, y, bg, 1);
                    continue;
                }
                gls_colour_of(rm_colour((unsigned)l, cells), c, cb);
                gls_m_set(e, x, y, c, 1);
            }
        gls_check(e, round == 0 ? "the recommended sizes in one draw, GL_UNSIGNED_INT indices"
                                : "the recommended sizes in one draw, GL_UNSIGNED_SHORT indices");
    }
    g->DisableClientState(GL_VERTEX_ARRAY);
    g->DisableClientState(GL_COLOR_ARRAY);
}

/* ------------------------------------------------------------ core12/ranges */

static int nearest(GLfloat f)
{
    return (int)(f + 0.5f);
}

static void s_ranges(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat pr[2] = { 0, 0 }, pg = 0, lr[2] = { 0, 0 }, lg = 0;
    GLfloat apr[2] = { 0, 0 }, spr[2] = { 0, 0 }, spg = 0, alr[2] = { 0, 0 }, slr[2] = { 0, 0 }, slg = 0;
    if (!gls_core(e, 12)) return;
    g->GetFloatv(GL_POINT_SIZE_RANGE, pr);
    g->GetFloatv(GL_POINT_SIZE_GRANULARITY, &pg);
    g->GetFloatv(GL_LINE_WIDTH_RANGE, lr);
    g->GetFloatv(GL_LINE_WIDTH_GRANULARITY, &lg);
    g->GetFloatv(GL_ALIASED_POINT_SIZE_RANGE, apr);
    g->GetFloatv(GL_SMOOTH_POINT_SIZE_RANGE, spr);
    g->GetFloatv(GL_SMOOTH_POINT_SIZE_GRANULARITY, &spg);
    g->GetFloatv(GL_ALIASED_LINE_WIDTH_RANGE, alr);
    g->GetFloatv(GL_SMOOTH_LINE_WIDTH_RANGE, slr);
    g->GetFloatv(GL_SMOOTH_LINE_WIDTH_GRANULARITY, &slg);
    gls_expect_error(e, GL_NO_ERROR, "the six names");
    gls_say(e, spr[0] == pr[0] && spr[1] == pr[1] && spg == pg && pg > 0.0f, "GL_SMOOTH_POINT_SIZE_RANGE, _GRANULARITY",
            "%d/100..%d/100, %d/10000 (GL 1.1's names)", (int)(spr[0] * 100), (int)(spr[1] * 100), (int)(spg * 10000));
    gls_say(e, slr[0] == lr[0] && slr[1] == lr[1] && slg == lg && lg > 0.0f, "GL_SMOOTH_LINE_WIDTH_RANGE, _GRANULARITY",
            "%d/100..%d/100, %d/10000 (GL 1.1's names)", (int)(slr[0] * 100), (int)(slr[1] * 100), (int)(slg * 10000));
    /* 3.3, 3.4: the aliased maximum is at least the smooth one rounded, and at least 1 */
    gls_say(e, apr[0] > 0.0f && apr[0] <= 1.0f && apr[1] >= 1.0f && (int)apr[1] >= nearest(spr[1]),
            "GL_ALIASED_POINT_SIZE_RANGE", "%d/100..%d/100 (smooth up to %d/100)", (int)(apr[0] * 100),
            (int)(apr[1] * 100), (int)(spr[1] * 100));
    gls_say(e, alr[0] > 0.0f && alr[0] <= 1.0f && alr[1] >= 1.0f && (int)alr[1] >= nearest(slr[1]),
            "GL_ALIASED_LINE_WIDTH_RANGE", "%d/100..%d/100 (smooth up to %d/100)", (int)(alr[0] * 100),
            (int)(alr[1] * 100), (int)(slr[1] * 100));
}

/* ------------------------------------------------------------ core12/version */

/* 6.1.11: "major.minor" or "major.minor.release", then nothing or a space
 * and vendor information; *v: 10 major + minor (13 above 1.3, as gls.core) */
static int version_form(const GLubyte *s, int *v)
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
    *v = major > 1 || minor >= 3 ? 13 : 10 * major + minor;
    return 1;
}

static GLenum err_of(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

static void s_version(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    const GLubyte *s = g->GetString(GL_VERSION);
    static GLubyte px[4 * 4 * 4 * 4];
    GLint iv = -1, iv2 = -1;
    GLfloat fv[2] = { 0, 0 };
    GLuint tex = 1201;
    int v = 0, ok = version_form(s, &v), i;
    static const GLenum types[3][2] = {
        { GL_BGRA, GL_UNSIGNED_BYTE }, { GL_RGB, GL_UNSIGNED_SHORT_5_6_5 }, { GL_RGBA, GL_UNSIGNED_INT_8_8_8_8_REV },
    };
    gls_say(e, ok, "GL_VERSION", "\"%s\": major.minor[.release][ vendor]", s ? (const char *)s : "(null)");
    gls_say(e, ok && v <= e->core, "GL_VERSION's number", "names %d.%d, %d.%d in force", v / 10, v % 10, e->core / 10,
            e->core % 10);
    if (!gls_core(e, 12)) return;
    /* the entries (the driver's lookup by their core names) */
    gls_say(e, g->TexImage3D && g->TexSubImage3D && g->CopyTexSubImage3D && e->ext.DrawRangeElements,
            "the 1.2 entries", "glTexImage3D %c, glTexSubImage3D %c, glCopyTexSubImage3D %c, glDrawRangeElements %c",
            g->TexImage3D ? 'y' : 'n', g->TexSubImage3D ? 'y' : 'n', g->CopyTexSubImage3D ? 'y' : 'n',
            e->ext.DrawRangeElements ? 'y' : 'n');
    (void)err_of(e);
    /* 3D textures: a proxy, the enable, the pixel store's image fields */
    if (g->TexImage3D) {
        g->TexImage3D(GL_PROXY_TEXTURE_3D, 0, GL_RGBA, 4, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        g->GetTexLevelParameteriv(GL_PROXY_TEXTURE_3D, 0, GL_TEXTURE_DEPTH, &iv);
        gls_say(e, err_of(e) == GL_NO_ERROR && iv == 4, "GL_PROXY_TEXTURE_3D", "GL_TEXTURE_DEPTH %d", iv);
    }
    g->Enable(GL_TEXTURE_3D);
    ok = g->IsEnabled(GL_TEXTURE_3D) == GL_TRUE;
    g->Disable(GL_TEXTURE_3D);
    gls_say(e, err_of(e) == GL_NO_ERROR && ok, "glEnable(GL_TEXTURE_3D)", "glIsEnabled %d", ok);
    g->PixelStorei(GL_UNPACK_IMAGE_HEIGHT, 3);
    g->PixelStorei(GL_PACK_SKIP_IMAGES, 2);
    g->GetIntegerv(GL_UNPACK_IMAGE_HEIGHT, &iv);
    g->GetIntegerv(GL_PACK_SKIP_IMAGES, &iv2);
    g->PixelStorei(GL_UNPACK_IMAGE_HEIGHT, 0);
    g->PixelStorei(GL_PACK_SKIP_IMAGES, 0);
    gls_say(e, err_of(e) == GL_NO_ERROR && iv == 3 && iv2 == 2, "GL_UNPACK_IMAGE_HEIGHT, GL_PACK_SKIP_IMAGES", "%d, %d",
            iv, iv2);
    /* BGRA and the packed types (3.6.4) */
    g->BindTexture(GL_TEXTURE_2D, tex);
    for (i = 0; i < 3; i++) {
        g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, types[i][0], types[i][1], px);
        gls_say(e, err_of(e) == GL_NO_ERROR, "glTexImage2D", "format 0x%x, type 0x%x", types[i][0], types[i][1]);
    }
    /* edge clamping, the LOD control, GL_TEXTURE_WRAP_R on a 2D texture (3.8.4) */
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    g->GetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_R, &iv);
    gls_say(e, err_of(e) == GL_NO_ERROR && iv == GL_CLAMP_TO_EDGE, "GL_CLAMP_TO_EDGE, GL_TEXTURE_WRAP_R", "0x%x", iv);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 1);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 3);
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_LOD, -2.0f);
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, 2.5f);
    g->GetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, &iv);
    g->GetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, &iv2);
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MIN_LOD, &fv[0]);
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, &fv[1]);
    gls_say(e, err_of(e) == GL_NO_ERROR && iv == 1 && iv2 == 3 && fv[0] == -2.0f && fv[1] == 2.5f,
            "GL_TEXTURE_BASE_LEVEL, _MAX_LEVEL, _MIN_LOD, _MAX_LOD", "%d, %d, %d/10, %d/10", iv, iv2, (int)(fv[0] * 10),
            (int)(fv[1] * 10));
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &tex);
    /* normal rescaling (2.10.3), the separate specular colour (2.13.1) */
    g->Enable(GL_RESCALE_NORMAL);
    ok = g->IsEnabled(GL_RESCALE_NORMAL) == GL_TRUE;
    g->Disable(GL_RESCALE_NORMAL);
    gls_say(e, err_of(e) == GL_NO_ERROR && ok, "glEnable(GL_RESCALE_NORMAL)", "glIsEnabled %d", ok);
    g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
    g->GetIntegerv(GL_LIGHT_MODEL_COLOR_CONTROL, &iv);
    g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    gls_say(e, err_of(e) == GL_NO_ERROR && iv == GL_SEPARATE_SPECULAR_COLOR, "GL_LIGHT_MODEL_COLOR_CONTROL", "0x%x", iv);
}

const struct gls_scene gls_scenes_core12[] = {
    { "core12", "range-max", s_range_max },
    { "core12", "ranges", s_ranges },
    { "core12", "version", s_version },
    { NULL, NULL, NULL },
};

/* before every scene: nothing; the scenes put back what they change
 * (scenes.c's reset turns the arrays off) */
void gls_reset_core12(struct gls *e)
{
    (void)e;
}
