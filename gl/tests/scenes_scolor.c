/* SPDX-License-Identifier: MIT */
/*
 * scenes_scolor.c - the scenes of GL 1.4's secondary colour and fog
 * coordinate (docs/history/plans/gl14-plan.md WP5, section 5; GL 1.4 2.7, 2.8,
 * 2.12, 2.13.1, 3.6.4, 3.7, 3.9, 3.10, appendix G.5, G.8): `scolor`
 * (GL_EXT_secondary_color), `fogcoord` (GL_EXT_fog_coord).
 * Written against the GL API and judged against GL's rules (scenes_int.h).
 * A scene runs while its entries are given: the core ones while version 14
 * is in force, else the EXT names (gls_bind_ext gives them while the row is
 * reported, or pending under GL_OPT_EXT_TEST in gl-gpu and test_gl_scenes);
 * refused while the name is in GL_EXTENSIONS or 1.4 is in force: a FAIL;
 * refused otherwise: "not offered" and no check.
 *
 * The model: 3.9's colour sum, c = clamp(c_pri.rgb + c_sec.rgb), alpha
 * c_pri's, where GL_COLOR_SUM is on without lighting (the vertex's
 * secondary colour: the current one or its array's, clamped, 2.13.1) and
 * always under lighting (the lit secondary colour: the specular term under
 * GL_SEPARATE_SPECULAR_COLOR, 0 under GL_SINGLE_COLOR); after texturing
 * (3.8.13), before fog (3.10). 3.10's fog by the fog coordinate: f of the
 * interpolated coordinate as it is (no absolute value), clamped, per
 * fragment (Mesa's and gl/'s). The vertices lie at window positions (the
 * scenes' orthographic projection, w 1: every attribute interpolates
 * linearly in the window); a cell is 12 x 12 pixels on whole pixel edges.
 * The secondary colour's integer forms take table 2.6 (a signed type's
 * value chosen so that (2c + 1) / (2^n - 1) is a byte's: the conversion of
 * Mesa's arrays, c / (2^(n-1) - 1), lands within one step of it, the
 * tolerance of a computed colour).
 *
 * - scolor/sum: the colour sum with GL_COLOR_SUM on and off, the sixteen
 *   forms of glSecondaryColor3 (8 scalar, 8 vector), the clamp of the sum
 *   and of a value out of [0, 1];
 * - scolor/array: glSecondaryColorPointer of each type of table 2.4,
 *   packed and padded, Unreal Tournament's 8-byte records and Deus Ex's
 *   36-byte ones (unsigned bytes fetched as they are, H7), the array off
 *   (the current value), GL_COLOR_SUM off with the array on, glDrawElements;
 *   unsigned bytes at a stride of 4, and arrays of four components (gl/
 *   takes them beyond 1.4's table 2.4, as Mesa does: their RGB);
 * - scolor/lit: lighting on: the vertex's secondary colour (current and
 *   array) not read, GL_COLOR_SUM off changes nothing, the specular term
 *   added under the separate colour, nothing under the single one, the
 *   back face's own under GL_LIGHT_MODEL_TWO_SIDE;
 * - scolor/textured: the sum after GL_MODULATE, GL_REPLACE and two units;
 * - scolor/fog-order: fog after the sum, the sum clamped first (gl-ref's
 *   known: Mesa fogs the unclamped sum);
 * - scolor/flat: GL_FLAT's provoking vertex's secondary colour, GL_SMOOTH's
 *   interpolated one;
 * - scolor/rasterpos: the raster secondary colour of glRasterPos (the
 *   current one without lighting, the lit one with) and of glWindowPos
 *   (clamped), seen through a bitmap (3.7: its fragments have the raster
 *   position's data; no 1.4 query reads it);
 * - scolor/bitmap: a bitmap's colour sum with GL_COLOR_SUM on and off,
 *   under lighting; glDrawPixels has no secondary colour (3.6.4);
 * - scolor/immediate: a secondary colour each vertex inside glBegin,
 *   glArrayElement's;
 * - scolor/interleaved: glInterleavedArrays turns the array off (2.8);
 * - scolor/list, scolor/attrib, scolor/state: lists (the commands
 *   compiled, a draw compiled with the array's values at compile time),
 *   GL_CURRENT_BIT, GL_ENABLE_BIT, GL_FOG_BIT, GL_CLIENT_VERTEX_ARRAY_BIT,
 *   the initial values, glGet, the refusals;
 * - fogcoord/coord: GL_LINEAR, GL_EXP, GL_EXP2 by each cell's own
 *   coordinate and interpolated across a quad;
 * - fogcoord/negative: negative coordinates and one crossing 0 (no
 *   absolute value);
 * - fogcoord/array: glFogCoordPointer of floats (packed, padded: fetched
 *   as they are, H7) and doubles, the array off, glDrawElements;
 * - fogcoord/source: GL_FRAGMENT_DEPTH against GL_FOG_COORDINATE on the
 *   same quads, switched back;
 * - fogcoord/rasterpos: GL_CURRENT_RASTER_DISTANCE of glRasterPos and
 *   glWindowPos under either source (2.12);
 * - fogcoord/bitmap: a bitmap and a pixel rectangle fogged by the raster
 *   distance, the fog coordinate at glRasterPos (3.6.4, 3.7; gl-ref's
 *   known: Mesa does not fog a bitmap's fragments, as bitmap/fog);
 * - fogcoord/fog-distance-mode: GL_NV_fog_distance's mode has no effect
 *   under the coordinate;
 * - fogcoord/list, fogcoord/attrib, fogcoord/state: as scolor's.
 *
 * No C runtime (gltest links none): the loops, exponentials and copies are
 * the scene's own.
 */
#include "scenes_int.h"

#define SROW "GL_EXT_secondary_color"
#define FROW "GL_EXT_fog_coord"
#define CELL 12
#define EDGE 0.05                       /* as scenes.c: closer to an edge is not judged */

/* the core entry, else the EXT one (NULL: neither is given) */
#define SC(e, f) ((e)->gl.SecondaryColor##f ? (e)->gl.SecondaryColor##f : (e)->gl.SecondaryColor##f##EXT)
#define FC(e, f) ((e)->gl.FogCoord##f ? (e)->gl.FogCoord##f : (e)->gl.FogCoord##f##EXT)

static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

static void set4(double *d, double a, double b, double c, double w)
{
    d[0] = a;
    d[1] = b;
    d[2] = c;
    d[3] = w;
}

static void cp4(double *d, const double *s)
{
    int k;
    for (k = 0; k < 4; k++) d[k] = s[k];
}

static double clamp01(double v)
{
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

/* e^x without libm */
static double m_exp(double x)
{
    double s = 1, term = 1;
    int n = 0, i;
    while (x > 0.25 || x < -0.25) { x *= 0.5; n++; }
    for (i = 1; i < 16; i++) { term *= x / i; s += term; }
    while (n-- > 0) s *= s;
    return s;
}

/* ------------------------------------------------------------ offered */

static int sc_offered(struct gls *e, const char *what)
{
    if (SC(e, 3f) && SC(e, 3fv) && SC(e, Pointer)) return 1;
    if (e->core >= 14 || gls_has_ext(e, SROW)) {
        gls_say(e, 0, what, "the entries refused while %s is in force", e->core >= 14 ? "GL 1.4" : SROW);
        return 0;
    }
    gls_note(e, "not offered: GL 1.4 or %s", SROW);
    return 0;
}

static int fc_offered(struct gls *e, const char *what)
{
    if (FC(e, f) && FC(e, fv) && FC(e, Pointer)) return 1;
    if (e->core >= 14 || gls_has_ext(e, FROW)) {
        gls_say(e, 0, what, "the entries refused while %s is in force", e->core >= 14 ? "GL 1.4" : FROW);
        return 0;
    }
    gls_note(e, "not offered: GL 1.4 or %s", FROW);
    return 0;
}

/* ------------------------------------------------------------ the model */

/* cell k of 4 x 3: its lower left window pixel */
static void cell_at(int k, int *x0, int *y0)
{
    *x0 = 2 + 15 * (k % 4);
    *y0 = 2 + 15 * (k / 4);
}

/* pixel (x, y) of a primitive covering it whole (no edge within EDGE of
 * its samples, the box's edges on whole pixels): colour c, judged `how` */
static void m_px(struct gls *e, int x, int y, int x0, int y0, int x1, int y1, const double *c, int how)
{
    int n = gls_ms_n();
    if (n > 1) {
        double d[16];
        int s;
        for (s = 0; s < n && s < 16; s++) {
            double sx = x + gls_ms_off[s][0], sy = y + gls_ms_off[s][1], v = sx - x0;
            if (x1 - sx < v) v = x1 - sx;
            if (sy - y0 < v) v = sy - y0;
            if (y1 - sy < v) v = y1 - sy;
            d[s] = v;
        }
        gls_m_cover(e, x, y, d, c, how);
        return;
    }
    gls_m_set(e, x, y, c, how);
}

/* the box [x0, x1) x [y0, y1) in colour c */
static void m_box(struct gls *e, int x0, int y0, int x1, int y1, const double *c, int how)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) m_px(e, x, y, x0, y0, x1, y1, c, how);
}

/* the box with colour cl at x0 to cr at x1, each pixel's at its centre */
static void m_grad(struct gls *e, int x0, int y0, int x1, int y1, const double *cl, const double *cr, int how)
{
    int x, y, k;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            double t = (x + 0.5 - x0) / (double)(x1 - x0), c[4];
            for (k = 0; k < 4; k++) c[k] = cl[k] + t * (cr[k] - cl[k]);
            m_px(e, x, y, x0, y0, x1, y1, c, how);
        }
}

/* 3.9: the colour sum of c_pri and c_sec */
static void m_sum(const double *pri, const double *sec, double *o)
{
    int k;
    for (k = 0; k < 3; k++) o[k] = clamp01(pri[k] + sec[k]);
    o[3] = pri[3];
}

/* 3.10: fog of colour c by factor f to colour fc */
static void m_fogc(double f, const double *c, const double *fc, double *o)
{
    int k;
    f = clamp01(f);
    for (k = 0; k < 3; k++) o[k] = f * c[k] + (1 - f) * fc[k];
    o[3] = c[3];
}

/* 3.10's factor of mode m at coordinate z */
static double m_factor(GLenum m, double z, double s, double en, double d)
{
    if (m == GL_LINEAR) return clamp01(en != s ? (en - z) / (en - s) : 0.0);
    if (m == GL_EXP) return clamp01(m_exp(-d * z));
    return clamp01(m_exp(-(d * z) * (d * z)));
}

/* bytes as a colour */
static void ub4(double *c, int r, int g, int b, int a)
{
    set4(c, r / 255.0, g / 255.0, b / 255.0, a / 255.0);
}

/* ------------------------------------------------------------ drawing */

static void quad(struct gls *e, int x0, int y0, int x1, int y1)
{
    const struct gls_gl *g = &e->gl;
    g->Begin(GL_QUADS);
    g->Vertex2f((GLfloat)x0, (GLfloat)y0);
    g->Vertex2f((GLfloat)x1, (GLfloat)y0);
    g->Vertex2f((GLfloat)x1, (GLfloat)y1);
    g->Vertex2f((GLfloat)x0, (GLfloat)y1);
    g->End();
}

/* cell k's quad in the primary colour p (bytes) with the current secondary colour */
static void cell_quad(struct gls *e, int k, const GLubyte *p)
{
    int x0, y0;
    cell_at(k, &x0, &y0);
    e->gl.Color4ub(p[0], p[1], p[2], p[3]);
    quad(e, x0, y0, x0 + CELL, y0 + CELL);
}

/* the primary colours of the cells: the palette, half of them darkened so
 * that some sums stay below 1 */
static void pri_of(int k, double *c, GLubyte *b)
{
    int i;
    gls_colour_of(1 + k % 6, c, b);
    if (k & 1)
        for (i = 0; i < 3; i++) {
            b[i] = (GLubyte)(b[i] / 4);
            c[i] = b[i] / 255.0;
        }
    b[3] = (GLubyte)(255 - 16 * k);     /* the sum keeps the primary alpha */
    c[3] = b[3] / 255.0;
}

/* the secondary colours of the cells: odd bytes (the signed forms' exact values) */
static const GLubyte sec_b[12][3] = {
    { 31, 95, 159 }, { 63, 1, 191 }, { 127, 63, 33 }, { 15, 225, 77 }, { 63, 127, 1 }, { 95, 31, 15 },
    { 31, 255, 129 }, { 201, 7, 63 }, { 31, 127, 255 }, { 1, 99, 151 }, { 255, 33, 65 }, { 129, 171, 3 },
};

/* the raw integer value whose table 2.6 conversion is byte v / 255 (v odd for the signed ones) */
static double raw_of(GLenum t, int v)
{
    switch (t) {
    case GL_BYTE: return (v - 1) / 2;
    case GL_UNSIGNED_BYTE: return v;
    case GL_SHORT: return (257.0 * v - 1.0) / 2.0;
    case GL_UNSIGNED_SHORT: return 257.0 * v;
    case GL_INT: return (16843009.0 * v - 1.0) / 2.0;
    case GL_UNSIGNED_INT: return 16843009.0 * v;
    }
    return v / 255.0;
}

static unsigned tsize(GLenum t)
{
    switch (t) {
    case GL_BYTE: case GL_UNSIGNED_BYTE: return 1;
    case GL_SHORT: case GL_UNSIGNED_SHORT: return 2;
    case GL_DOUBLE: return 8;
    }
    return 4;
}

/* the value v as type t at p (bytes in the host's order) */
static void put(GLubyte *p, GLenum t, double v)
{
    union { GLbyte b; GLubyte ub; GLshort s; GLushort us; GLint i; GLuint ui; GLfloat f; GLdouble d; GLubyte raw[8]; } u;
    unsigned k;
    switch (t) {
    case GL_BYTE: u.b = (GLbyte)v; break;
    case GL_UNSIGNED_BYTE: u.ub = (GLubyte)v; break;
    case GL_SHORT: u.s = (GLshort)v; break;
    case GL_UNSIGNED_SHORT: u.us = (GLushort)v; break;
    case GL_INT: u.i = (GLint)v; break;
    case GL_UNSIGNED_INT: u.ui = (GLuint)v; break;
    case GL_DOUBLE: u.d = v; break;
    default: u.f = (GLfloat)v; break;
    }
    for (k = 0; k < tsize(t); k++) p[k] = u.raw[k];
}

/* the secondary colour of cell k by form f (0..15: 3b, 3bv, 3d, 3dv, 3f,
 * 3fv, 3i, 3iv, 3s, 3sv, 3ub, 3ubv, 3ui, 3uiv, 3us, 3usv) */
static void sec_form(struct gls *e, int f, const GLubyte *v)
{
    GLbyte b[3];
    GLdouble d[3];
    GLfloat fl[3];
    GLint i[3];
    GLshort s[3];
    GLuint ui[3];
    GLushort us[3];
    int k;
    for (k = 0; k < 3; k++) {
        b[k] = (GLbyte)raw_of(GL_BYTE, v[k]);
        d[k] = v[k] / 255.0;
        fl[k] = (GLfloat)(v[k] / 255.0);
        i[k] = (GLint)raw_of(GL_INT, v[k]);
        s[k] = (GLshort)raw_of(GL_SHORT, v[k]);
        ui[k] = (GLuint)raw_of(GL_UNSIGNED_INT, v[k]);
        us[k] = (GLushort)raw_of(GL_UNSIGNED_SHORT, v[k]);
    }
    switch (f) {
    case 0: SC(e, 3b)(b[0], b[1], b[2]); break;
    case 1: SC(e, 3bv)(b); break;
    case 2: SC(e, 3d)(d[0], d[1], d[2]); break;
    case 3: SC(e, 3dv)(d); break;
    case 4: SC(e, 3f)(fl[0], fl[1], fl[2]); break;
    case 5: SC(e, 3fv)(fl); break;
    case 6: SC(e, 3i)(i[0], i[1], i[2]); break;
    case 7: SC(e, 3iv)(i); break;
    case 8: SC(e, 3s)(s[0], s[1], s[2]); break;
    case 9: SC(e, 3sv)(s); break;
    case 10: SC(e, 3ub)(v[0], v[1], v[2]); break;
    case 11: SC(e, 3ubv)(v); break;
    case 12: SC(e, 3ui)(ui[0], ui[1], ui[2]); break;
    case 13: SC(e, 3uiv)(ui); break;
    case 14: SC(e, 3us)(us[0], us[1], us[2]); break;
    default: SC(e, 3usv)(us); break;
    }
}

static int forms_given(struct gls *e)
{
    return SC(e, 3b) && SC(e, 3bv) && SC(e, 3d) && SC(e, 3dv) && SC(e, 3f) && SC(e, 3fv) && SC(e, 3i) && SC(e, 3iv) &&
           SC(e, 3s) && SC(e, 3sv) && SC(e, 3ub) && SC(e, 3ubv) && SC(e, 3ui) && SC(e, 3uiv) && SC(e, 3us) &&
           SC(e, 3usv);
}

/* ------------------------------------------------------------ scolor */

/* the colour sum (3.9) without lighting: cells of a primary and a
 * secondary colour, each set by another of the sixteen forms (two
 * pictures), GL_COLOR_SUM on but in two cells; then values out of [0, 1]
 * (clamped by 2.13: the vertex's colours) */
static void s_sum(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int pass, k;
    if (!sc_offered(e, "glSecondaryColor3f") || !forms_given(e)) return;
    for (pass = 0; pass < 2; pass++) {
        gls_clear_to(e, 0, 0, 0, 255);
        for (k = 0; k < 12; k++) {
            double p[4], s[4], o[4];
            GLubyte pb[4];
            int x0, y0, on = k != 3 && k != 10;
            pri_of(k, p, pb);
            ub4(s, sec_b[k][0], sec_b[k][1], sec_b[k][2], 255);
            if (on) g->Enable(GL_COLOR_SUM);
            else g->Disable(GL_COLOR_SUM);
            sec_form(e, (2 * k + pass) % 16, sec_b[k]);
            cell_quad(e, k, pb);
            cell_at(k, &x0, &y0);
            if (on) m_sum(p, s, o);
            else cp4(o, p);
            m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
        }
        g->Disable(GL_COLOR_SUM);
        gls_check(e, pass ? "GL_COLOR_SUM, the vector forms" : "GL_COLOR_SUM, the scalar forms");
    }
    /* values out of [0, 1]: the secondary colour clamped, then the sum */
    gls_clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_COLOR_SUM);
    for (k = 0; k < 4; k++) {
        static const GLfloat v[4][3] = { { 1.5f, -0.5f, 0.25f }, { -2.0f, 0.5f, 3.0f }, { 0.75f, 0.75f, -0.01f },
                                         { 0.0f, 0.0f, 0.0f } };
        double p[4], s[4], o[4];
        GLubyte pb[4];
        int x0, y0, i;
        pri_of(k + 1, p, pb);
        SC(e, 3fv)(v[k]);
        cell_quad(e, k, pb);
        for (i = 0; i < 3; i++) s[i] = clamp01(v[k][i]);
        s[3] = 1;
        m_sum(p, s, o);
        cell_at(k, &x0, &y0);
        m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
    }
    g->Disable(GL_COLOR_SUM);
    SC(e, 3f)(0, 0, 0);
    gls_check(e, "a secondary colour out of [0, 1] clamped");
}

/* client memory for the arrays (static: gltest has no allocator) */
static GLubyte abuf[4096];
static GLfloat apos[16][2];
static GLushort aidx[64];

/* cell k's quad as arrays: positions (2 floats), the secondary colour
 * array of n components of type t at stride `stride` (0: packed) from
 * abuf + off with the cell's colour v at its four vertices (a fourth
 * component 0.5, which the colour sum does not read); glDrawArrays, or
 * glDrawElements (idx) */
static void cell_arrays_n(struct gls *e, int k, int n, GLenum t, unsigned stride, unsigned off, const GLubyte *v,
                          int idx)
{
    const struct gls_gl *g = &e->gl;
    unsigned es = (unsigned)n * tsize(t), st = stride ? stride : es, i, c;
    int x0, y0;
    cell_at(k, &x0, &y0);
    apos[0][0] = (GLfloat)x0; apos[0][1] = (GLfloat)y0;
    apos[1][0] = (GLfloat)(x0 + CELL); apos[1][1] = (GLfloat)y0;
    apos[2][0] = (GLfloat)(x0 + CELL); apos[2][1] = (GLfloat)(y0 + CELL);
    apos[3][0] = (GLfloat)x0; apos[3][1] = (GLfloat)(y0 + CELL);
    for (i = 0; i < 8 * st + off && i < sizeof abuf; i++) abuf[i] = 0xcd;
    for (i = 0; i < 4; i++)
        for (c = 0; c < (unsigned)n; c++) put(abuf + off + i * st + c * tsize(t), t, raw_of(t, c < 3 ? v[c] : 127));
    g->VertexPointer(2, GL_FLOAT, 0, apos);
    g->EnableClientState(GL_VERTEX_ARRAY);
    SC(e, Pointer)(n, t, (GLsizei)stride, abuf + off);
    g->EnableClientState(GL_SECONDARY_COLOR_ARRAY);
    if (idx) {
        aidx[0] = 0; aidx[1] = 1; aidx[2] = 2; aidx[3] = 3;
        g->DrawElements(GL_QUADS, 4, GL_UNSIGNED_SHORT, aidx);
    } else {
        g->DrawArrays(GL_QUADS, 0, 4);
    }
    g->DisableClientState(GL_SECONDARY_COLOR_ARRAY);
    g->DisableClientState(GL_VERTEX_ARRAY);
}

static void cell_arrays(struct gls *e, int k, GLenum t, unsigned stride, unsigned off, const GLubyte *v, int idx)
{
    cell_arrays_n(e, k, 3, t, stride, off, v, idx);
}

static const GLenum ctypes[8] = { GL_BYTE, GL_UNSIGNED_BYTE, GL_SHORT, GL_UNSIGNED_SHORT, GL_INT, GL_UNSIGNED_INT,
                                  GL_FLOAT, GL_DOUBLE };

/* the array (2.8): each type packed (one picture), padded (another), the
 * games' records, the array off, GL_COLOR_SUM off with the array on; then
 * unsigned bytes at a stride of 4 and arrays of four components (a third
 * picture) */
static void s_array(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int pass, k;
    if (!sc_offered(e, "glSecondaryColorPointer")) return;
    gls_clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_COLOR_SUM);
    for (k = 0; k < 8; k++) {
        static const GLenum t4[8] = { GL_UNSIGNED_BYTE, GL_UNSIGNED_BYTE, GL_UNSIGNED_BYTE, GL_UNSIGNED_BYTE,
                                      GL_UNSIGNED_BYTE, GL_FLOAT, GL_SHORT, GL_DOUBLE };
        static const int n4[8] = { 3, 3, 4, 4, 4, 4, 4, 4 };
        static const unsigned st4[8] = { 4, 4, 0, 8, 4, 0, 12, 0 }, off4[8] = { 0, 8, 0, 4, 4, 0, 0, 0 };
        double p[4], s[4], o[4];
        GLubyte pb[4];
        int x0, y0;
        pri_of(k, p, pb);
        g->Color4ub(pb[0], pb[1], pb[2], pb[3]);
        ub4(s, sec_b[k][0], sec_b[k][1], sec_b[k][2], 255);
        cell_arrays_n(e, k, n4[k], t4[k], st4[k], off4[k], sec_b[k], k & 1);
        cell_at(k, &x0, &y0);
        m_sum(p, s, o);
        m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
    }
    g->Disable(GL_COLOR_SUM);
    gls_check(e, "unsigned bytes at a stride of 4; four components, their RGB");
    for (pass = 0; pass < 2; pass++) {
        gls_clear_to(e, 0, 0, 0, 255);
        g->Enable(GL_COLOR_SUM);
        for (k = 0; k < 12; k++) {
            double p[4], s[4], o[4];
            GLubyte pb[4];
            int x0, y0, on = 1;
            pri_of(k, p, pb);
            g->Color4ub(pb[0], pb[1], pb[2], pb[3]);
            ub4(s, sec_b[k][0], sec_b[k][1], sec_b[k][2], 255);
            if (k < 8) {
                unsigned es = 3 * tsize(ctypes[k]);
                cell_arrays(e, k, ctypes[k], pass ? es + (4 - es % 4) % 4 + 4 : 0, 0, sec_b[k], pass);
            } else if (k == 8) {        /* Unreal Tournament: 4 bytes of colour, 3 of secondary colour, at 8 */
                cell_arrays(e, k, GL_UNSIGNED_BYTE, 8, 4, sec_b[k], pass);
            } else if (k == 9) {        /* Deus Ex: a stride of 36 */
                cell_arrays(e, k, GL_UNSIGNED_BYTE, 36, pass ? 12 : 0, sec_b[k], pass);
            } else if (k == 10) {       /* the array off: the current value */
                sec_form(e, 10, sec_b[k]);
                g->VertexPointer(2, GL_FLOAT, 0, apos);
                g->EnableClientState(GL_VERTEX_ARRAY);
                cell_at(k, &x0, &y0);
                apos[0][0] = (GLfloat)x0; apos[0][1] = (GLfloat)y0;
                apos[1][0] = (GLfloat)(x0 + CELL); apos[1][1] = (GLfloat)y0;
                apos[2][0] = (GLfloat)(x0 + CELL); apos[2][1] = (GLfloat)(y0 + CELL);
                apos[3][0] = (GLfloat)x0; apos[3][1] = (GLfloat)(y0 + CELL);
                g->DrawArrays(GL_QUADS, 0, 4);
                g->DisableClientState(GL_VERTEX_ARRAY);
                SC(e, 3f)(0, 0, 0);
            } else {                    /* GL_COLOR_SUM off: the array not added */
                g->Disable(GL_COLOR_SUM);
                cell_arrays(e, k, GL_FLOAT, 0, 0, sec_b[k], pass);
                g->Enable(GL_COLOR_SUM);
                on = 0;
            }
            cell_at(k, &x0, &y0);
            if (on) m_sum(p, s, o);
            else cp4(o, p);
            m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
        }
        g->Disable(GL_COLOR_SUM);
        gls_check(e, pass ? "every type padded, glDrawElements; the games' records" :
                            "every type packed, glDrawArrays; the games' records");
    }
}

/* one directional light along +z, the infinite viewer, shininess 0: the
 * normal (0, 0, 1)'s colour is emission 0 + ambient 0 + diffuse ld x md
 * + specular ls x ms (2.13.1: N.L = N.H = 1) */
static const double lit_ld[4] = { 0.5, 0.375, 0.25, 1 }, lit_md[4] = { 0.75, 0.5, 1, 0.5 };
static const double lit_ls[4] = { 0.5, 0.75, 0.25, 1 }, lit_ms[4] = { 0.5, 0.5, 1, 1 };
static const double lit_bd[4] = { 1, 0.25, 0.5, 0.75 }, lit_bs[4] = { 0.25, 1, 0.5, 1 };

static void fv4(GLfloat *f, const double *d)
{
    int k;
    for (k = 0; k < 4; k++) f[k] = (GLfloat)d[k];
}

static void lit_on(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat zero[4] = { 0, 0, 0, 1 }, pos[4] = { 0, 0, 1, 0 };
    GLfloat f[4];
    g->LightModelfv(GL_LIGHT_MODEL_AMBIENT, zero);
    g->Lightfv(GL_LIGHT0, GL_AMBIENT, zero);
    fv4(f, lit_ld); g->Lightfv(GL_LIGHT0, GL_DIFFUSE, f);
    fv4(f, lit_ls); g->Lightfv(GL_LIGHT0, GL_SPECULAR, f);
    g->Lightfv(GL_LIGHT0, GL_POSITION, pos);
    g->Materialfv(GL_FRONT_AND_BACK, GL_AMBIENT, zero);
    g->Materialfv(GL_FRONT_AND_BACK, GL_EMISSION, zero);
    fv4(f, lit_md); g->Materialfv(GL_FRONT, GL_DIFFUSE, f);
    fv4(f, lit_ms); g->Materialfv(GL_FRONT, GL_SPECULAR, f);
    fv4(f, lit_bd); g->Materialfv(GL_BACK, GL_DIFFUSE, f);
    fv4(f, lit_bs); g->Materialfv(GL_BACK, GL_SPECULAR, f);
    g->Materialf(GL_FRONT_AND_BACK, GL_SHININESS, 0.0f);
    g->Normal3f(0, 0, 1);
    g->Enable(GL_LIGHT0);
    g->Enable(GL_LIGHTING);
}

static void lit_off(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat amb[4] = { 0.2f, 0.2f, 0.2f, 1 }, dif[4] = { 0.8f, 0.8f, 0.8f, 1 }, blk[4] = { 0, 0, 0, 1 };
    static const GLfloat la[4] = { 0, 0, 0, 1 }, l1[4] = { 1, 1, 1, 1 }, pos[4] = { 0, 0, 1, 0 };
    g->Disable(GL_LIGHTING);
    g->Disable(GL_LIGHT0);
    g->LightModelfv(GL_LIGHT_MODEL_AMBIENT, amb);
    g->Lightfv(GL_LIGHT0, GL_AMBIENT, la);
    g->Lightfv(GL_LIGHT0, GL_DIFFUSE, l1);
    g->Lightfv(GL_LIGHT0, GL_SPECULAR, l1);
    g->Lightfv(GL_LIGHT0, GL_POSITION, pos);
    g->Materialfv(GL_FRONT_AND_BACK, GL_AMBIENT, amb);
    g->Materialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, dif);
    g->Materialfv(GL_FRONT_AND_BACK, GL_SPECULAR, blk);
    g->Materialfv(GL_FRONT_AND_BACK, GL_EMISSION, blk);
    g->Materialf(GL_FRONT_AND_BACK, GL_SHININESS, 0.0f);
    g->LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 0);
    g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    g->Normal3f(0, 0, 1);
}

/* the lit colours of a face with diffuse md and specular ms: the primary
 * and secondary colour under `sep` (else the one colour, secondary 0) */
static void m_litc(int sep, const double *md, const double *ms, double *pri, double *sec)
{
    int k;
    for (k = 0; k < 3; k++) {
        double d = lit_ld[k] * md[k], s = lit_ls[k] * ms[k];
        pri[k] = clamp01(sep ? d : d + s);
        sec[k] = sep ? clamp01(s) : 0;
    }
    pri[3] = clamp01(md[3]);
    sec[3] = 0;
}

/* lighting (2.13.1, 3.9): the colour sum always applied, of the lit
 * secondary colour; the vertex's own (current, array) never read; the
 * back face's own under two-sided lighting */
static void s_lit(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte bright[3] = { 255, 255, 255 };
    int sep, k;
    if (!sc_offered(e, "glSecondaryColor3f")) return;
    for (sep = 0; sep < 2; sep++) {
        gls_clear_to(e, 0, 0, 0, 255);
        lit_on(e);
        g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, sep ? GL_SEPARATE_SPECULAR_COLOR : GL_SINGLE_COLOR);
        g->LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 1);
        for (k = 0; k < 8; k++) {
            double pri[4], sec[4], o[4];
            int x0, y0, back = k >= 6;
            cell_at(k, &x0, &y0);
            if (k & 1) g->Enable(GL_COLOR_SUM);
            else g->Disable(GL_COLOR_SUM);
            SC(e, 3ubv)(bright);        /* a vertex secondary colour that must not show */
            if (k == 4 || k == 5) {
                cell_arrays(e, k, GL_UNSIGNED_BYTE, 4, 0, bright, 0);
            } else if (back) {          /* clockwise: the back face, its normal turned to the light */
                g->Normal3f(0, 0, -1);
                g->Begin(GL_QUADS);
                g->Vertex2f((GLfloat)x0, (GLfloat)y0);
                g->Vertex2f((GLfloat)x0, (GLfloat)(y0 + CELL));
                g->Vertex2f((GLfloat)(x0 + CELL), (GLfloat)(y0 + CELL));
                g->Vertex2f((GLfloat)(x0 + CELL), (GLfloat)y0);
                g->End();
                g->Normal3f(0, 0, 1);
            } else {
                quad(e, x0, y0, x0 + CELL, y0 + CELL);
            }
            m_litc(sep, back ? lit_bd : lit_md, back ? lit_bs : lit_ms, pri, sec);
            m_sum(pri, sec, o);
            m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
        }
        g->Disable(GL_COLOR_SUM);
        SC(e, 3f)(0, 0, 0);
        lit_off(e);
        gls_check(e, sep ? "lighting, GL_SEPARATE_SPECULAR_COLOR: the specular term added, GL_COLOR_SUM or not" :
                           "lighting, GL_SINGLE_COLOR: no secondary colour, the vertex's not read");
    }
}

/* a w x h texture of one texel colour t (bytes), GL_NEAREST, on unit u */
static GLuint tex_names[2];

static void tex1(struct gls *e, int u, const GLubyte *t, GLenum env)
{
    const struct gls_gl *g = &e->gl;
    if (u && !e->ext.ActiveTextureARB) return;
    if (e->ext.ActiveTextureARB) e->ext.ActiveTextureARB(GL_TEXTURE0_ARB + (GLenum)u);
    g->GenTextures(1, &tex_names[u]);
    g->BindTexture(GL_TEXTURE_2D, tex_names[u]);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, t);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)env);
    g->Enable(GL_TEXTURE_2D);
    if (e->ext.ActiveTextureARB) e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
}

static void tex1_off(struct gls *e, int u)
{
    const struct gls_gl *g = &e->gl;
    if (u && !e->ext.ActiveTextureARB) return;
    if (e->ext.ActiveTextureARB) e->ext.ActiveTextureARB(GL_TEXTURE0_ARB + (GLenum)u);
    g->Disable(GL_TEXTURE_2D);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &tex_names[u]);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    if (e->ext.ActiveTextureARB) e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
}

/* after texturing (3.9: c_pri "which texturing may have modified"):
 * GL_MODULATE, GL_REPLACE of an RGB texture, two units modulating */
static void s_textured(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte t0[4] = { 128, 192, 64, 255 }, t1[4] = { 255, 128, 192, 255 };
    int pass, k;
    if (!sc_offered(e, "glSecondaryColor3f")) return;
    for (pass = 0; pass < 3; pass++) {
        if (pass == 2 && !e->ext.ActiveTextureARB) {
            gls_note(e, "no second unit: two units not judged");
            break;
        }
        gls_clear_to(e, 0, 0, 0, 255);
        tex1(e, 0, t0, pass == 1 ? GL_REPLACE : GL_MODULATE);
        if (pass == 2) tex1(e, 1, t1, GL_MODULATE);
        g->Enable(GL_COLOR_SUM);
        for (k = 0; k < 12; k++) {
            double p[4], s[4], c[4], o[4];
            GLubyte pb[4];
            int x0, y0, i;
            pri_of(k, p, pb);
            ub4(s, sec_b[k][0], sec_b[k][1], sec_b[k][2], 255);
            sec_form(e, 4, sec_b[k]);
            cell_quad(e, k, pb);
            for (i = 0; i < 3; i++) {
                c[i] = pass == 1 ? t0[i] / 255.0 : p[i] * (t0[i] / 255.0);
                if (pass == 2) c[i] *= t1[i] / 255.0;
            }
            c[3] = p[3];                /* an RGB texture: the fragment's alpha */
            m_sum(c, s, o);
            cell_at(k, &x0, &y0);
            m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
        }
        g->Disable(GL_COLOR_SUM);
        SC(e, 3f)(0, 0, 0);
        if (pass == 2) tex1_off(e, 1);
        tex1_off(e, 0);
        gls_check(e, pass == 0 ? "after GL_MODULATE" : pass == 1 ? "after GL_REPLACE" : "after two units");
    }
}

/* glOrtho(0, w, 0, h, -100, 100): object x, y are window coordinates,
 * object z the eye z */
static void ortho_deep(struct gls *e)
{
    e->gl.MatrixMode(GL_PROJECTION);
    e->gl.LoadIdentity();
    e->gl.Ortho(0.0, e->w, 0.0, e->h, -100.0, 100.0);
    e->gl.MatrixMode(GL_MODELVIEW);
}

static void ortho_back(struct gls *e)
{
    e->gl.MatrixMode(GL_PROJECTION);
    e->gl.LoadIdentity();
    e->gl.Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
    e->gl.MatrixMode(GL_MODELVIEW);
}

static const GLfloat fog_col[4] = { 0.125f, 0.5f, 0.875f, 0.25f };

static void fog_linear(struct gls *e, double s, double en)
{
    const struct gls_gl *g = &e->gl;
    g->Fogi(GL_FOG_MODE, GL_LINEAR);
    g->Fogf(GL_FOG_START, (GLfloat)s);
    g->Fogf(GL_FOG_END, (GLfloat)en);
    g->Fogfv(GL_FOG_COLOR, fog_col);
    g->Enable(GL_FOG);
}

static void fog_off(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat zero[4] = { 0, 0, 0, 0 };
    g->Disable(GL_FOG);
    g->Fogi(GL_FOG_MODE, GL_EXP);
    g->Fogf(GL_FOG_DENSITY, 1.0f);
    g->Fogf(GL_FOG_START, 0.0f);
    g->Fogf(GL_FOG_END, 1.0f);
    g->Fogfv(GL_FOG_COLOR, zero);
}

static void fogc_d(double *c)
{
    int k;
    for (k = 0; k < 4; k++) c[k] = fog_col[k];
}

/* fog after the colour sum (3.9, 3.10): linear fog by each cell's depth;
 * the sums below 1, then above it (clamped before fog) */
static void s_fog_order(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int pass, k;
    double fc[4];
    if (!sc_offered(e, "glSecondaryColor3f")) return;
    fogc_d(fc);
    for (pass = 0; pass < 2; pass++) {
        gls_clear_to(e, 0, 0, 0, 255);
        ortho_deep(e);
        fog_linear(e, 5.0, 60.0);
        g->Enable(GL_COLOR_SUM);
        for (k = 0; k < 12; k++) {
            double p[4], s[4], c[4], o[4], z = 4.0 + 5.0 * k;
            GLubyte pb[4], sb[3];
            int x0, y0, i;
            pri_of(k, p, pb);
            for (i = 0; i < 3; i++) {   /* below 1 together (pass 0), or the brightest (pass 1) */
                sb[i] = pass ? (GLubyte)(255 - pb[i] / 2) : (GLubyte)((255 - pb[i]) / 2);
                pb[i] = pass ? pb[i] : (GLubyte)(pb[i] / 2);
            }
            ub4(p, pb[0], pb[1], pb[2], pb[3]);
            ub4(s, sb[0], sb[1], sb[2], 255);
            SC(e, 3ubv)(sb);
            cell_at(k, &x0, &y0);
            g->Color4ub(pb[0], pb[1], pb[2], pb[3]);
            g->Begin(GL_QUADS);
            g->Vertex3f((GLfloat)x0, (GLfloat)y0, (GLfloat)-z);
            g->Vertex3f((GLfloat)(x0 + CELL), (GLfloat)y0, (GLfloat)-z);
            g->Vertex3f((GLfloat)(x0 + CELL), (GLfloat)(y0 + CELL), (GLfloat)-z);
            g->Vertex3f((GLfloat)x0, (GLfloat)(y0 + CELL), (GLfloat)-z);
            g->End();
            m_sum(p, s, c);
            m_fogc((60.0 - z) / 55.0, c, fc, o);
            m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
        }
        g->Disable(GL_COLOR_SUM);
        fog_off(e);
        ortho_back(e);
        SC(e, 3f)(0, 0, 0);
        gls_check(e, pass ? "fog after the colour sum: the sum clamped first" : "fog after the colour sum");
    }
}

/* GL_FLAT (2.13.7): the provoking vertex's secondary colour, the last of
 * a triangle; GL_SMOOTH: interpolated (the sums below 1) */
static void s_flat(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte vp[3][4] = { { 64, 32, 0, 255 }, { 0, 96, 32, 255 }, { 32, 0, 128, 255 } };
    static const GLubyte vs[3][3] = { { 128, 0, 64 }, { 32, 128, 0 }, { 0, 64, 96 } };
    int pass, t;
    if (!sc_offered(e, "glSecondaryColor3f")) return;
    for (pass = 0; pass < 2; pass++) {
        gls_clear_to(e, 0, 0, 0, 255);
        g->ShadeModel(pass ? GL_SMOOTH : GL_FLAT);
        g->Enable(GL_COLOR_SUM);
        g->Begin(GL_TRIANGLES);
        for (t = 0; t < 4; t++) {
            static const double corner[3][2] = { { 0.1, 0.1 }, { 0.9, 0.15 }, { 0.45, 0.9 } };
            struct mv m[3];
            double flat[4];
            int q, k;
            for (q = 0; q < 3; q++) {
                int v = (t + q) % 3;
                double p[4], s[4], wx = ((t % 2) + corner[q][0]) * e->w * 0.5, wy = ((t / 2) + corner[q][1]) * e->h * 0.5;
                g->Color4ub(vp[v][0], vp[v][1], vp[v][2], vp[v][3]);
                SC(e, 3ubv)(vs[v]);
                g->Vertex2f((GLfloat)wx, (GLfloat)wy);
                ub4(p, vp[v][0], vp[v][1], vp[v][2], vp[v][3]);
                ub4(s, vs[v][0], vs[v][1], vs[v][2], 255);
                m[q] = gls_wv(wx, wy, NULL);
                m_sum(p, s, m[q].c);
                if (q == 2) for (k = 0; k < 4; k++) flat[k] = m[q].c[k];
            }
            gls_m_tri(e, &m[0], &m[1], &m[2], pass ? NULL : flat);
        }
        g->End();
        g->ShadeModel(GL_SMOOTH);
        g->Disable(GL_COLOR_SUM);
        SC(e, 3f)(0, 0, 0);
        gls_check(e, pass ? "GL_SMOOTH: the secondary colours interpolated" :
                            "GL_FLAT: the provoking vertex's secondary colour");
    }
}

/* a 12 x 12 bitmap of ones (rows of 4 bytes: the unpack alignment) */
static const GLubyte ones[CELL * 4] = {
    0xff, 0xf0, 0, 0, 0xff, 0xf0, 0, 0, 0xff, 0xf0, 0, 0, 0xff, 0xf0, 0, 0, 0xff, 0xf0, 0, 0, 0xff, 0xf0, 0, 0,
    0xff, 0xf0, 0, 0, 0xff, 0xf0, 0, 0, 0xff, 0xf0, 0, 0, 0xff, 0xf0, 0, 0, 0xff, 0xf0, 0, 0, 0xff, 0xf0, 0, 0,
};

/* the bitmap at cell k from the current raster position (set at its
 * corner + 0.5 by the caller) */
static void bitmap_cell(struct gls *e)
{
    e->gl.Bitmap(CELL, CELL, 0.0f, 0.0f, 0.0f, 0.0f, ones);
}

static void rpos_cell(struct gls *e, int k)
{
    int x0, y0;
    cell_at(k, &x0, &y0);
    e->gl.RasterPos2f((GLfloat)(x0 + 0.5), (GLfloat)(y0 + 0.5));
}

static gl_pfn_WindowPos2f wpos2f(struct gls *e)
{
    return e->gl.WindowPos2f ? e->gl.WindowPos2f : e->gl.WindowPos2fARB;
}

/* the raster secondary colour (2.12): glRasterPos keeps the current one
 * (no lighting) or the lit one, glWindowPos the current one clamped; a
 * secondary colour set afterwards does not change it. Seen through a
 * bitmap's colour sum (3.7) */
static void s_rasterpos(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    gl_pfn_WindowPos2f wp = wpos2f(e);
    int k;
    if (!sc_offered(e, "glSecondaryColor3f")) return;
    gls_clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_COLOR_SUM);
    for (k = 0; k < 8; k++) {
        double p[4], s[4], o[4];
        GLubyte pb[4];
        int x0, y0;
        cell_at(k, &x0, &y0);
        pri_of(k, p, pb);
        g->Color4ub(pb[0], pb[1], pb[2], pb[3]);
        ub4(s, sec_b[k][0], sec_b[k][1], sec_b[k][2], 255);
        if (k == 6 || k == 7) {         /* glWindowPos: the current one clamped */
            GLfloat v[3];
            int i;
            if (!wp) {
                gls_note(e, "no glWindowPos: its raster secondary colour not judged");
                continue;
            }
            for (i = 0; i < 3; i++) v[i] = (GLfloat)(k == 7 ? s[i] * 3.0 - 1.0 : s[i]);
            SC(e, 3fv)(v);
            for (i = 0; i < 3; i++) s[i] = clamp01(v[i]);
            wp((GLfloat)(x0 + 0.5), (GLfloat)(y0 + 0.5));
        } else {
            sec_form(e, 10 + k % 6, sec_b[k]);
            rpos_cell(e, k);
        }
        SC(e, 3f)(1, 1, 1);             /* after the position: not the raster's */
        bitmap_cell(e);
        m_sum(p, s, o);
        m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
    }
    /* under lighting: the raster colours are the lit ones (separate: the
     * specular term the secondary one; single: none) */
    lit_on(e);
    for (k = 8; k < 12; k++) {
        double pri[4], sec[4], o[4];
        int x0, y0, sep = k & 1;
        cell_at(k, &x0, &y0);
        g->LightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, sep ? GL_SEPARATE_SPECULAR_COLOR : GL_SINGLE_COLOR);
        if (k >= 10) g->Disable(GL_COLOR_SUM);     /* the sum applied all the same under lighting (3.9) */
        SC(e, 3f)(1, 1, 1);
        rpos_cell(e, k);
        bitmap_cell(e);
        m_litc(sep, lit_md, lit_ms, pri, sec);
        m_sum(pri, sec, o);
        m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
    }
    lit_off(e);
    g->Disable(GL_COLOR_SUM);
    SC(e, 3f)(0, 0, 0);
    gls_check(e, "the raster secondary colour: glRasterPos, glWindowPos, lit");
}

/* a bitmap's colour sum (3.7, 3.9): on, off; glDrawPixels: no secondary
 * colour (3.6.4: the group's colour) */
static GLubyte img[CELL * CELL * 4];

static void s_bitmap(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int k, i;
    if (!sc_offered(e, "glSecondaryColor3f")) return;
    gls_clear_to(e, 0, 0, 0, 255);
    for (k = 0; k < 8; k++) {
        double p[4], s[4], o[4];
        GLubyte pb[4];
        int x0, y0, on = k < 4 || k >= 6;
        cell_at(k, &x0, &y0);
        pri_of(k, p, pb);
        ub4(s, sec_b[k][0], sec_b[k][1], sec_b[k][2], 255);
        g->Color4ub(pb[0], pb[1], pb[2], pb[3]);
        sec_form(e, 11, sec_b[k]);
        if (on) g->Enable(GL_COLOR_SUM);
        else g->Disable(GL_COLOR_SUM);
        rpos_cell(e, k);
        if (k < 6) {
            bitmap_cell(e);
            if (on) m_sum(p, s, o);
            else cp4(o, p);
        } else {                        /* a pixel rectangle: the image's colour, nothing added */
            for (i = 0; i < CELL * CELL; i++) {
                img[i * 4 + 0] = pb[0];
                img[i * 4 + 1] = pb[1];
                img[i * 4 + 2] = pb[2];
                img[i * 4 + 3] = pb[3];
            }
            g->DrawPixels(CELL, CELL, GL_RGBA, GL_UNSIGNED_BYTE, img);
            cp4(o, p);
        }
        m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
    }
    g->Disable(GL_COLOR_SUM);
    SC(e, 3f)(0, 0, 0);
    gls_check(e, "a bitmap's colour sum on and off; glDrawPixels without a secondary colour");
}

/* each vertex its own secondary colour inside glBegin (2.7), interpolated
 * across a quad (left and right edges), the sums below 1; glArrayElement
 * inside glBegin with the array */
static void s_immediate(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte left[3] = { 0, 64, 160 }, right[3] = { 192, 32, 0 };
    static const GLubyte pri[4] = { 48, 96, 64, 200 };
    double p[4], sl[4], sr[4], cl[4], cr[4];
    int x0 = 2, y0 = 2, x1 = e->w - 2, y1 = e->h / 2 - 1, k;
    if (!sc_offered(e, "glSecondaryColor3f")) return;
    gls_clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_COLOR_SUM);
    ub4(p, pri[0], pri[1], pri[2], pri[3]);
    ub4(sl, left[0], left[1], left[2], 255);
    ub4(sr, right[0], right[1], right[2], 255);
    m_sum(p, sl, cl);
    m_sum(p, sr, cr);
    g->Color4ub(pri[0], pri[1], pri[2], pri[3]);
    g->Begin(GL_QUADS);
    SC(e, 3ubv)(left);
    g->Vertex2f((GLfloat)x0, (GLfloat)y0);
    SC(e, 3ubv)(right);
    g->Vertex2f((GLfloat)x1, (GLfloat)y0);
    g->Vertex2f((GLfloat)x1, (GLfloat)y1);
    SC(e, 3ubv)(left);
    g->Vertex2f((GLfloat)x0, (GLfloat)y1);
    g->End();
    m_grad(e, x0, y0, x1, y1, cl, cr, 2);
    /* glArrayElement: the elements' secondary colours (2.8) */
    y0 = e->h / 2 + 1;
    y1 = e->h - 2;
    for (k = 0; k < 4; k++) {
        const GLubyte *v = (k == 0 || k == 3) ? left : right;
        abuf[k * 4 + 0] = v[0];
        abuf[k * 4 + 1] = v[1];
        abuf[k * 4 + 2] = v[2];
    }
    apos[0][0] = (GLfloat)x0; apos[0][1] = (GLfloat)y0;
    apos[1][0] = (GLfloat)x1; apos[1][1] = (GLfloat)y0;
    apos[2][0] = (GLfloat)x1; apos[2][1] = (GLfloat)y1;
    apos[3][0] = (GLfloat)x0; apos[3][1] = (GLfloat)y1;
    g->VertexPointer(2, GL_FLOAT, 0, apos);
    SC(e, Pointer)(3, GL_UNSIGNED_BYTE, 4, abuf);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_SECONDARY_COLOR_ARRAY);
    g->Begin(GL_QUADS);
    for (k = 0; k < 4; k++) g->ArrayElement(k);
    g->End();
    g->DisableClientState(GL_SECONDARY_COLOR_ARRAY);
    g->DisableClientState(GL_VERTEX_ARRAY);
    m_grad(e, x0, y0, x1, y1, cl, cr, 2);
    {
        GLfloat c[4] = { -1, -1, -1, -1 };
        g->GetFloatv(GL_CURRENT_SECONDARY_COLOR, c);   /* the last element's (2.8) */
        gls_say(e, c[0] == (GLfloat)(left[0] / 255.0) && c[1] == (GLfloat)(left[1] / 255.0) &&
                   c[2] == (GLfloat)(left[2] / 255.0) && err(e) == GL_NO_ERROR,
                "glArrayElement sets the current secondary colour", "%d %d %d (1/255)", (int)(c[0] * 255 + 0.5),
                (int)(c[1] * 255 + 0.5), (int)(c[2] * 255 + 0.5));
    }
    g->Disable(GL_COLOR_SUM);
    SC(e, 3f)(0, 0, 0);
    gls_check(e, "a secondary colour a vertex, inside glBegin and by glArrayElement");
}

/* glInterleavedArrays turns the secondary colour array off (2.8): the
 * current value is drawn */
static void s_interleaved(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat v3[4][3];
    static const GLubyte cur[3] = { 33, 66, 99 }, arr[3] = { 200, 200, 200 };
    double p[4], s[4], o[4];
    int x0, y0;
    GLboolean on = GL_TRUE;
    if (!sc_offered(e, "glSecondaryColorPointer")) return;
    gls_clear_to(e, 0, 0, 0, 255);
    cell_at(5, &x0, &y0);
    v3[0][0] = (GLfloat)x0; v3[0][1] = (GLfloat)y0;
    v3[1][0] = (GLfloat)(x0 + CELL); v3[1][1] = (GLfloat)y0;
    v3[2][0] = (GLfloat)(x0 + CELL); v3[2][1] = (GLfloat)(y0 + CELL);
    v3[3][0] = (GLfloat)x0; v3[3][1] = (GLfloat)(y0 + CELL);
    abuf[0] = abuf[4] = abuf[8] = abuf[12] = arr[0];
    abuf[1] = abuf[5] = abuf[9] = abuf[13] = arr[1];
    abuf[2] = abuf[6] = abuf[10] = abuf[14] = arr[2];
    SC(e, Pointer)(3, GL_UNSIGNED_BYTE, 4, abuf);
    g->EnableClientState(GL_SECONDARY_COLOR_ARRAY);
    g->InterleavedArrays(GL_V3F, 0, v3);
    on = g->IsEnabled(GL_SECONDARY_COLOR_ARRAY);
    gls_say(e, on == GL_FALSE && err(e) == GL_NO_ERROR, "glInterleavedArrays: GL_SECONDARY_COLOR_ARRAY off", "%u", on);
    SC(e, 3ubv)(cur);
    g->Color4ub(64, 32, 128, 255);
    g->Enable(GL_COLOR_SUM);
    g->DrawArrays(GL_QUADS, 0, 4);
    g->Disable(GL_COLOR_SUM);
    g->DisableClientState(GL_VERTEX_ARRAY);
    ub4(p, 64, 32, 128, 255);
    ub4(s, cur[0], cur[1], cur[2], 255);
    m_sum(p, s, o);
    m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
    SC(e, 3f)(0, 0, 0);
    gls_check(e, "after glInterleavedArrays the current secondary colour");
}

static int near(GLfloat a, double b)
{
    return a > b - 0.002 && a < b + 0.002;
}

static int near3(const GLfloat *c, double r, double g, double b)
{
    return near(c[0], r) && near(c[1], g) && near(c[2], b);
}

/* lists (5.4): glSecondaryColor and glEnable(GL_COLOR_SUM) compiled, not
 * executed under GL_COMPILE, executed by glCallList; a draw of the array
 * compiled with the values it has then; the pointer executed at once */
static void s_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte v0[3] = { 40, 80, 120 }, v1[3] = { 250, 10, 70 };
    GLfloat c[4];
    GLuint list;
    GLvoid *ptr = NULL;
    double p[4], s[4], o[4];
    int x0, y0, k;
    if (!sc_offered(e, "glSecondaryColor3f")) return;
    list = g->GenLists(2);
    g->NewList(list, GL_COMPILE);
    SC(e, 3f)(0.5f, 0.25f, 0.125f);
    g->Enable(GL_COLOR_SUM);
    g->EndList();
    g->GetFloatv(GL_CURRENT_SECONDARY_COLOR, c);
    gls_say(e, near3(c, 0, 0, 0) && !g->IsEnabled(GL_COLOR_SUM), "compiled, not executed", "%d %d %d (1/1000)",
            (int)(c[0] * 1000), (int)(c[1] * 1000), (int)(c[2] * 1000));
    g->CallList(list);
    g->GetFloatv(GL_CURRENT_SECONDARY_COLOR, c);
    gls_say(e, near3(c, 0.5, 0.25, 0.125) && c[3] == 1.0f && g->IsEnabled(GL_COLOR_SUM), "glCallList",
            "%d %d %d %d (1/1000)", (int)(c[0] * 1000), (int)(c[1] * 1000), (int)(c[2] * 1000), (int)(c[3] * 1000));
    g->Disable(GL_COLOR_SUM);
    /* a draw compiled: the array's values at glNewList's time (5.4) */
    gls_clear_to(e, 0, 0, 0, 255);
    cell_at(6, &x0, &y0);
    apos[0][0] = (GLfloat)x0; apos[0][1] = (GLfloat)y0;
    apos[1][0] = (GLfloat)(x0 + CELL); apos[1][1] = (GLfloat)y0;
    apos[2][0] = (GLfloat)(x0 + CELL); apos[2][1] = (GLfloat)(y0 + CELL);
    apos[3][0] = (GLfloat)x0; apos[3][1] = (GLfloat)(y0 + CELL);
    for (k = 0; k < 4; k++) {
        abuf[k * 3 + 0] = v0[0];
        abuf[k * 3 + 1] = v0[1];
        abuf[k * 3 + 2] = v0[2];
    }
    g->VertexPointer(2, GL_FLOAT, 0, apos);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->NewList(list + 1, GL_COMPILE);
    SC(e, Pointer)(3, GL_UNSIGNED_BYTE, 0, abuf);      /* executed at once (5.4: client state) */
    g->EnableClientState(GL_SECONDARY_COLOR_ARRAY);
    g->DrawArrays(GL_QUADS, 0, 4);
    g->EndList();
    g->GetPointerv(GL_SECONDARY_COLOR_ARRAY_POINTER, &ptr);
    gls_say(e, ptr == (GLvoid *)abuf && g->IsEnabled(GL_SECONDARY_COLOR_ARRAY) && err(e) == GL_NO_ERROR,
            "glSecondaryColorPointer inside a list: executed", "");
    for (k = 0; k < 4; k++) {
        abuf[k * 3 + 0] = v1[0];
        abuf[k * 3 + 1] = v1[1];
        abuf[k * 3 + 2] = v1[2];
    }
    g->DisableClientState(GL_SECONDARY_COLOR_ARRAY);
    g->Color4ub(32, 64, 96, 255);
    g->Enable(GL_COLOR_SUM);
    g->CallList(list + 1);
    g->Disable(GL_COLOR_SUM);
    g->DisableClientState(GL_VERTEX_ARRAY);
    ub4(p, 32, 64, 96, 255);
    ub4(s, v0[0], v0[1], v0[2], 255);
    m_sum(p, s, o);
    m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
    g->DeleteLists(list, 2);
    SC(e, 3f)(0, 0, 0);
    gls_check(e, "a draw compiled with the array's secondary colours of its time");
}

/* the attribute groups (6.1.14, table 6.5, 6.9): the current secondary
 * colour in GL_CURRENT_BIT, GL_COLOR_SUM in GL_ENABLE_BIT and GL_FOG_BIT
 * (not GL_CURRENT_BIT), the array in GL_CLIENT_VERTEX_ARRAY_BIT */
static void s_attrib(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat c[4];
    GLint v[2];
    GLvoid *ptr = NULL;
    if (!sc_offered(e, "glSecondaryColor3f")) return;
    SC(e, 3f)(0.25f, 0.5f, 0.75f);
    g->PushAttrib(GL_CURRENT_BIT);
    SC(e, 3f)(1, 0, 0);
    g->Enable(GL_COLOR_SUM);
    g->PopAttrib();
    g->GetFloatv(GL_CURRENT_SECONDARY_COLOR, c);
    gls_say(e, near3(c, 0.25, 0.5, 0.75) && g->IsEnabled(GL_COLOR_SUM), "GL_CURRENT_BIT: the secondary colour back",
            "%d %d %d (1/1000)", (int)(c[0] * 1000), (int)(c[1] * 1000), (int)(c[2] * 1000));
    g->PushAttrib(GL_ENABLE_BIT);
    g->Disable(GL_COLOR_SUM);
    g->PopAttrib();
    gls_say(e, g->IsEnabled(GL_COLOR_SUM), "GL_ENABLE_BIT: GL_COLOR_SUM back", "");
    g->PushAttrib(GL_FOG_BIT);
    g->Disable(GL_COLOR_SUM);
    g->PopAttrib();
    gls_say(e, g->IsEnabled(GL_COLOR_SUM), "GL_FOG_BIT: GL_COLOR_SUM back", "");
    g->Disable(GL_COLOR_SUM);
    SC(e, Pointer)(3, GL_SHORT, 8, abuf);
    g->EnableClientState(GL_SECONDARY_COLOR_ARRAY);
    g->PushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
    SC(e, Pointer)(3, GL_FLOAT, 0, apos);
    g->DisableClientState(GL_SECONDARY_COLOR_ARRAY);
    g->PopClientAttrib();
    g->GetIntegerv(GL_SECONDARY_COLOR_ARRAY_TYPE, v);
    g->GetIntegerv(GL_SECONDARY_COLOR_ARRAY_STRIDE, v + 1);
    g->GetPointerv(GL_SECONDARY_COLOR_ARRAY_POINTER, &ptr);
    gls_say(e, v[0] == GL_SHORT && v[1] == 8 && ptr == (GLvoid *)abuf && g->IsEnabled(GL_SECONDARY_COLOR_ARRAY),
            "GL_CLIENT_VERTEX_ARRAY_BIT: the array back", "type 0x%x stride %d", (unsigned)v[0], v[1]);
    g->DisableClientState(GL_SECONDARY_COLOR_ARRAY);
    SC(e, Pointer)(3, GL_FLOAT, 0, NULL);
    SC(e, 3f)(0, 0, 0);
    gls_expect_error(e, GL_NO_ERROR, "the groups");
}

/* the state (2.7, 2.8, tables 6.5, 6.6, 6.9): the initial values, each
 * form's value (table 2.6, alpha 1, not clamped), glGet of every type,
 * the refusals */
static void s_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat c[4];
    GLint iv[4];
    GLvoid *ptr = (GLvoid *)abuf;
    int f, ok = 1;
    if (!sc_offered(e, "glSecondaryColor3f") || !forms_given(e)) return;
    gls_expect_error(e, GL_NO_ERROR, "before");
    g->GetFloatv(GL_CURRENT_SECONDARY_COLOR, c);
    gls_say(e, near3(c, 0, 0, 0) && c[3] == 1.0f, "initial (0, 0, 0, 1)", "%d %d %d %d (1/1000)", (int)(c[0] * 1000),
            (int)(c[1] * 1000), (int)(c[2] * 1000), (int)(c[3] * 1000));
    g->GetIntegerv(GL_SECONDARY_COLOR_ARRAY_SIZE, iv);
    g->GetIntegerv(GL_SECONDARY_COLOR_ARRAY_TYPE, iv + 1);
    g->GetIntegerv(GL_SECONDARY_COLOR_ARRAY_STRIDE, iv + 2);
    g->GetPointerv(GL_SECONDARY_COLOR_ARRAY_POINTER, &ptr);
    gls_say(e, iv[0] == 3 && iv[1] == GL_FLOAT && iv[2] == 0 && ptr == NULL && !g->IsEnabled(GL_SECONDARY_COLOR_ARRAY) &&
            !g->IsEnabled(GL_COLOR_SUM), "the array's and the enables' initial values", "%d 0x%x %d", iv[0],
            (unsigned)iv[1], iv[2]);
    for (f = 0; f < 16; f++) {
        const GLubyte *v = sec_b[f % 12];
        g->Begin(GL_POINTS);            /* allowed inside glBegin (2.7) */
        sec_form(e, f, v);
        g->End();
        g->GetFloatv(GL_CURRENT_SECONDARY_COLOR, c);
        if (!near3(c, v[0] / 255.0, v[1] / 255.0, v[2] / 255.0) || c[3] != 1.0f || err(e) != GL_NO_ERROR) {
            gls_say(e, 0, "the sixteen forms", "form %d: %d %d %d (1/255), alpha %d (1/1000)", f, (int)(c[0] * 255 + 0.5),
                    (int)(c[1] * 255 + 0.5), (int)(c[2] * 255 + 0.5), (int)(c[3] * 1000));
            ok = 0;
        }
    }
    if (ok) gls_say(e, 1, "the sixteen forms", "table 2.6, alpha 1");
    SC(e, 3f)(1.5f, -0.25f, 2.0f);
    g->GetFloatv(GL_CURRENT_SECONDARY_COLOR, c);
    gls_say(e, c[0] == 1.5f && c[1] == -0.25f && c[2] == 2.0f, "kept as given, not clamped (2.7)", "%d %d %d (1/1000)",
            (int)(c[0] * 1000), (int)(c[1] * 1000), (int)(c[2] * 1000));
    SC(e, 3f)(0.5f, 0.25f, 1.0f);
    g->GetIntegerv(GL_CURRENT_SECONDARY_COLOR, iv);
    gls_say(e, iv[2] == 2147483647 && iv[0] > 1073741000 && iv[0] < 1073742000, "glGetIntegerv: a colour's mapping",
            "%d %d %d", iv[0], iv[1], iv[2]);
    /* the refusals: size, stride, type (2.8, table 2.4), the enable inside glBegin */
    SC(e, Pointer)(2, GL_FLOAT, 0, abuf);
    gls_expect_error(e, GL_INVALID_VALUE, "glSecondaryColorPointer of size 2");
    SC(e, Pointer)(3, GL_FLOAT, -1, abuf);
    gls_expect_error(e, GL_INVALID_VALUE, "glSecondaryColorPointer with a negative stride");
    SC(e, Pointer)(3, GL_BITMAP, 0, abuf);
    gls_expect_error(e, GL_INVALID_ENUM, "glSecondaryColorPointer of GL_BITMAP");
    g->GetIntegerv(GL_SECONDARY_COLOR_ARRAY_SIZE, iv);
    g->GetIntegerv(GL_SECONDARY_COLOR_ARRAY_TYPE, iv + 1);
    gls_say(e, iv[0] == 3 && iv[1] == GL_FLOAT, "the refused pointers changed nothing", "size %d type 0x%x", iv[0],
            (unsigned)iv[1]);
    SC(e, Pointer)(5, GL_UNSIGNED_BYTE, 0, abuf);
    gls_expect_error(e, GL_INVALID_VALUE, "glSecondaryColorPointer of size 5");
    /* size 4: 1.4's table 2.4 has 3 only; gl/ takes 4 as Mesa and the
     * later versions do (arrays.c) */
    SC(e, Pointer)(4, GL_UNSIGNED_BYTE, 0, abuf);
    g->GetIntegerv(GL_SECONDARY_COLOR_ARRAY_SIZE, iv);
    gls_say(e, err(e) == GL_NO_ERROR && iv[0] == 4, "glSecondaryColorPointer of size 4 taken", "size %d", iv[0]);
    SC(e, Pointer)(3, GL_FLOAT, 0, NULL);
    g->Begin(GL_POINTS);
    g->Enable(GL_COLOR_SUM);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glEnable(GL_COLOR_SUM) inside glBegin");
    SC(e, 3f)(0, 0, 0);
    gls_expect_error(e, GL_NO_ERROR, "after");
}

const struct gls_scene gls_scenes_scolor[] = {
    { "scolor", "sum", s_sum },
    { "scolor", "array", s_array },
    { "scolor", "lit", s_lit },
    { "scolor", "textured", s_textured },
    { "scolor", "fog-order", s_fog_order },
    { "scolor", "flat", s_flat },
    { "scolor", "rasterpos", s_rasterpos },
    { "scolor", "bitmap", s_bitmap },
    { "scolor", "immediate", s_immediate },
    { "scolor", "interleaved", s_interleaved },
    { "scolor", "list", s_list },
    { "scolor", "attrib", s_attrib },
    { "scolor", "state", s_state },
    { NULL, NULL, NULL },
};

/* before every scene: GL_COLOR_SUM off, the current secondary colour
 * (0, 0, 0, 1), the array off with its initial format (errors where the
 * feature is not offered: cleared after the reset) */
void gls_reset_scolor(struct gls *e)
{
    e->gl.Disable(GL_COLOR_SUM);
    e->gl.DisableClientState(GL_SECONDARY_COLOR_ARRAY);
    if (SC(e, 3f)) SC(e, 3f)(0, 0, 0);
    if (SC(e, Pointer)) SC(e, Pointer)(3, GL_FLOAT, 0, NULL);
}

/* ------------------------------------------------------------ fogcoord */

static void fog_src(struct gls *e, int coord)
{
    e->gl.Fogi(GL_FOG_COORDINATE_SOURCE, coord ? GL_FOG_COORDINATE : GL_FRAGMENT_DEPTH);
}

static const GLenum fmodes[3] = { GL_LINEAR, GL_EXP, GL_EXP2 };

static void fog_mode(struct gls *e, GLenum m, double s, double en, double d)
{
    const struct gls_gl *g = &e->gl;
    g->Fogi(GL_FOG_MODE, (GLint)m);
    g->Fogf(GL_FOG_START, (GLfloat)s);
    g->Fogf(GL_FOG_END, (GLfloat)en);
    g->Fogf(GL_FOG_DENSITY, (GLfloat)d);
    g->Fogfv(GL_FOG_COLOR, fog_col);
    g->Enable(GL_FOG);
}

/* a quad over [x0, x1) x [y0, y1) with fog coordinate cl at x0 and cr at
 * x1 (glFogCoordf before each vertex), eye z `z` */
static void fquad(struct gls *e, int x0, int y0, int x1, int y1, double cl, double cr, double z)
{
    const struct gls_gl *g = &e->gl;
    g->Begin(GL_QUADS);
    FC(e, f)((GLfloat)cl);
    g->Vertex3f((GLfloat)x0, (GLfloat)y0, (GLfloat)z);
    FC(e, f)((GLfloat)cr);
    g->Vertex3f((GLfloat)x1, (GLfloat)y0, (GLfloat)z);
    g->Vertex3f((GLfloat)x1, (GLfloat)y1, (GLfloat)z);
    FC(e, f)((GLfloat)cl);
    g->Vertex3f((GLfloat)x0, (GLfloat)y1, (GLfloat)z);
    g->End();
}

/* its model: each pixel fogged by its interpolated coordinate (3.10) */
static void m_fquad(struct gls *e, int x0, int y0, int x1, int y1, double cl, double cr, const double *c, GLenum m,
                    double s, double en, double d)
{
    double fc[4];
    int x, y;
    fogc_d(fc);
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            double t = (x + 0.5 - x0) / (double)(x1 - x0), z = cl + t * (cr - cl), o[4];
            m_fogc(m_factor(m, z, s, en, d), c, fc, o);
            m_px(e, x, y, x0, y0, x1, y1, o, 2);
        }
}

/* the three modes by the fog coordinate (3.10): a cell each at its own
 * coordinate, then quads interpolating it; the eye z far from both */
static void s_coord(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double cv[4] = { 0.5, 3.0, 7.5, 14.0 };
    int m, k;
    if (!fc_offered(e, "glFogCoordf")) return;
    gls_clear_to(e, 0, 0, 0, 255);
    ortho_deep(e);
    fog_src(e, 1);
    for (m = 0; m < 3; m++) {
        fog_mode(e, fmodes[m], 1.0, 12.0, m == 1 ? 0.2 : 0.12);
        for (k = 0; k < 4; k++) {
            double c[4];
            GLubyte b[4];
            int x0, y0;
            cell_at(m * 4 + k, &x0, &y0);
            gls_colour_of(1 + k, c, b);
            g->Color4ub(b[0], b[1], b[2], b[3]);
            fquad(e, x0, y0, x0 + CELL, y0 + CELL, cv[k], cv[k], -50.0);
            m_fquad(e, x0, y0, x0 + CELL, y0 + CELL, cv[k], cv[k], c, fmodes[m], 1.0, 12.0, m == 1 ? 0.2 : 0.12);
        }
    }
    gls_check(e, "GL_LINEAR, GL_EXP, GL_EXP2 by the fog coordinate");
    gls_clear_to(e, 0, 0, 0, 255);
    for (m = 0; m < 3; m++) {
        double c[4];
        GLubyte b[4];
        int y0 = 2 + m * (e->h - 4) / 3, y1 = y0 + (e->h - 4) / 3 - 1;
        fog_mode(e, fmodes[m], 0.0, 16.0, m == 1 ? 0.25 : 0.15);
        gls_colour_of(2 + m, c, b);
        g->Color4ub(b[0], b[1], b[2], b[3]);
        fquad(e, 2, y0, e->w - 2, y1, 0.0, 18.0, 30.0);
        m_fquad(e, 2, y0, e->w - 2, y1, 0.0, 18.0, c, fmodes[m], 0.0, 16.0, m == 1 ? 0.25 : 0.15);
    }
    fog_off(e);
    fog_src(e, 0);
    ortho_back(e);
    FC(e, f)(0);
    gls_check(e, "the fog coordinate interpolated, the factor per pixel");
}

/* negative coordinates: as they are (3.10; no absolute value): linear fog
 * from -10 to 10, a quad from -9 to 9 (|c| would fold it), cells at -6
 * and 6; GL_EXP's factor above 1 clamped */
static void s_negative(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte b[4];
    int k;
    if (!fc_offered(e, "glFogCoordf")) return;
    gls_clear_to(e, 0, 0, 0, 255);
    ortho_deep(e);
    fog_src(e, 1);
    fog_mode(e, GL_LINEAR, -10.0, 10.0, 1.0);
    gls_colour_of(3, c, b);
    g->Color4ub(b[0], b[1], b[2], b[3]);
    fquad(e, 2, 2, e->w - 2, e->h / 2 - 1, -9.0, 9.0, -3.0);
    m_fquad(e, 2, 2, e->w - 2, e->h / 2 - 1, -9.0, 9.0, c, GL_LINEAR, -10.0, 10.0, 1.0);
    for (k = 0; k < 4; k++) {
        static const double cv[4] = { -6.0, 6.0, -0.5, 0.5 };
        int x0 = 2 + k * 15, y0 = e->h / 2 + 2;
        gls_colour_of(4 + k, c, b);
        g->Color4ub(b[0], b[1], b[2], b[3]);
        if (k >= 2) fog_mode(e, GL_EXP, 0.0, 1.0, 0.5);
        fquad(e, x0, y0, x0 + CELL, y0 + CELL, cv[k], cv[k], -3.0);
        m_fquad(e, x0, y0, x0 + CELL, y0 + CELL, cv[k], cv[k], c, k >= 2 ? GL_EXP : GL_LINEAR, -10.0, 10.0, 0.5);
    }
    fog_off(e);
    fog_src(e, 0);
    ortho_back(e);
    FC(e, f)(0);
    gls_check(e, "negative coordinates as they are, one crossing 0");
}

/* glFogCoordPointer (2.8): floats packed and padded (fetched as they are,
 * H7), doubles packed and padded, a float array at an odd address, the
 * array off; glDrawArrays and glDrawElements */
static void s_farray(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int pass, k;
    if (!fc_offered(e, "glFogCoordPointer")) return;
    for (pass = 0; pass < 2; pass++) {
        gls_clear_to(e, 0, 0, 0, 255);
        ortho_deep(e);
        fog_src(e, 1);
        fog_mode(e, GL_LINEAR, -2.0, 20.0, 1.0);
        for (k = 0; k < 6; k++) {
            static const GLenum ft[6] = { GL_FLOAT, GL_FLOAT, GL_DOUBLE, GL_DOUBLE, GL_FLOAT, GL_FLOAT };
            static const unsigned pad[6] = { 0, 8, 0, 4, 0, 0 };
            double c[4], cl = -1.5 + 3.0 * k, cr = 18.0 - 2.5 * k;
            GLubyte b[4];
            unsigned es = tsize(ft[k]), st = es + pad[k], off = k == 4 ? 1 : 0, i;
            int x0 = 2, y0 = 2 + k * ((e->h - 4) / 6), x1 = e->w - 2, y1 = y0 + (e->h - 4) / 6 - 1;
            gls_colour_of(1 + k, c, b);
            g->Color4ub(b[0], b[1], b[2], b[3]);
            apos[0][0] = (GLfloat)x0; apos[0][1] = (GLfloat)y0;
            apos[1][0] = (GLfloat)x1; apos[1][1] = (GLfloat)y0;
            apos[2][0] = (GLfloat)x1; apos[2][1] = (GLfloat)y1;
            apos[3][0] = (GLfloat)x0; apos[3][1] = (GLfloat)y1;
            for (i = 0; i < 4; i++) put(abuf + off + i * st, ft[k], (i == 0 || i == 3) ? cl : cr);
            g->VertexPointer(2, GL_FLOAT, 0, apos);
            g->EnableClientState(GL_VERTEX_ARRAY);
            FC(e, Pointer)(ft[k], pad[k] ? (GLsizei)st : 0, abuf + off);
            if (k == 5) {               /* the array off: the current coordinate */
                FC(e, f)((GLfloat)cl);
                cr = cl;
                g->DisableClientState(GL_FOG_COORDINATE_ARRAY);
            } else {
                g->EnableClientState(GL_FOG_COORDINATE_ARRAY);
            }
            if (pass) {
                aidx[0] = 0; aidx[1] = 1; aidx[2] = 2; aidx[3] = 3;
                g->DrawElements(GL_QUADS, 4, GL_UNSIGNED_SHORT, aidx);
            } else {
                g->DrawArrays(GL_QUADS, 0, 4);
            }
            g->DisableClientState(GL_FOG_COORDINATE_ARRAY);
            g->DisableClientState(GL_VERTEX_ARRAY);
            m_fquad(e, x0, y0, x1, y1, cl, cr, c, GL_LINEAR, -2.0, 20.0, 1.0);
        }
        fog_off(e);
        fog_src(e, 0);
        ortho_back(e);
        FC(e, f)(0);
        gls_check(e, pass ? "the arrays by glDrawElements" : "floats and doubles, packed and padded, glDrawArrays");
    }
}

/* the source (3.10): the same quads by the fragment depth (|z_eye|) and
 * by the coordinate, switched to and fro; fog off: no fog either way */
static void s_source(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int pass, k;
    if (!fc_offered(e, "glFogCoordf")) return;
    for (pass = 0; pass < 3; pass++) {
        int coord = pass == 1;
        gls_clear_to(e, 0, 0, 0, 255);
        ortho_deep(e);
        fog_src(e, coord);
        fog_mode(e, GL_LINEAR, 0.0, 40.0, 1.0);
        for (k = 0; k < 12; k++) {
            double c[4], z = 3.0 * k + 2.0, fcv = 37.0 - 3.0 * k, o[4], fc[4];
            GLubyte b[4];
            int x0, y0;
            cell_at(k, &x0, &y0);
            gls_colour_of(1 + k % 6, c, b);
            g->Color4ub(b[0], b[1], b[2], b[3]);
            if (k == 11) g->Disable(GL_FOG);
            fquad(e, x0, y0, x0 + CELL, y0 + CELL, fcv, fcv, -z);
            fogc_d(fc);
            if (k == 11) cp4(o, c);
            else m_fogc((40.0 - (coord ? fcv : z)) / 40.0, c, fc, o);
            m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
        }
        fog_off(e);
        fog_src(e, 0);
        ortho_back(e);
        FC(e, f)(0);
        gls_check(e, pass == 0 ? "GL_FRAGMENT_DEPTH: the eye distance, the coordinate not read" :
                     pass == 1 ? "GL_FOG_COORDINATE: the coordinate, not the eye distance" :
                                 "GL_FRAGMENT_DEPTH again");
    }
}

/* the raster distance (2.12): glRasterPos keeps the current fog
 * coordinate under GL_FOG_COORDINATE, else the eye distance; glWindowPos
 * the coordinate, else 0 */
static void s_frasterpos(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    gl_pfn_WindowPos2f wp = wpos2f(e);
    GLfloat d = -1;
    if (!fc_offered(e, "glFogCoordf")) return;
    g->MatrixMode(GL_PROJECTION);       /* the eye's axis through the drawable: the eye distance |z| */
    g->LoadIdentity();
    g->Ortho(-10.0, 10.0, -10.0, 10.0, -100.0, 100.0);
    g->MatrixMode(GL_MODELVIEW);
    FC(e, f)(-3.25f);
    fog_src(e, 1);
    g->RasterPos3f(0.0f, 0.0f, -20.0f);
    g->GetFloatv(GL_CURRENT_RASTER_DISTANCE, &d);
    gls_say(e, d == -3.25f, "glRasterPos under GL_FOG_COORDINATE: the coordinate", "%d (1/1000)", (int)(d * 1000));
    FC(e, f)(8.0f);
    g->GetFloatv(GL_CURRENT_RASTER_DISTANCE, &d);
    gls_say(e, d == -3.25f, "a coordinate set after: not the raster's", "%d (1/1000)", (int)(d * 1000));
    fog_src(e, 0);
    g->RasterPos3f(0.0f, 0.0f, -20.0f);
    g->GetFloatv(GL_CURRENT_RASTER_DISTANCE, &d);
    gls_say(e, near(d, 20.0), "glRasterPos under GL_FRAGMENT_DEPTH: the eye distance", "%d (1/1000)", (int)(d * 1000));
    if (wp) {
        fog_src(e, 1);
        wp(5.0f, 5.0f);
        g->GetFloatv(GL_CURRENT_RASTER_DISTANCE, &d);
        gls_say(e, d == 8.0f, "glWindowPos under GL_FOG_COORDINATE: the coordinate", "%d (1/1000)", (int)(d * 1000));
        fog_src(e, 0);
        wp(5.0f, 5.0f);
        g->GetFloatv(GL_CURRENT_RASTER_DISTANCE, &d);
        gls_say(e, d == 0.0f, "glWindowPos under GL_FRAGMENT_DEPTH: 0", "%d (1/1000)", (int)(d * 1000));
    } else {
        gls_note(e, "no glWindowPos: its raster distance not judged");
    }
    ortho_back(e);
    FC(e, f)(0);
    gls_expect_error(e, GL_NO_ERROR, "the raster distance");
}

/* a bitmap and a pixel rectangle fogged by the raster distance (3.6.4,
 * 3.7): the fog coordinate at glRasterPos under GL_FOG_COORDINATE, a
 * negative one too, whatever the coordinate afterwards */
static void s_fbitmap(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int k, i;
    double fc[4];
    if (!fc_offered(e, "glFogCoordf")) return;
    fogc_d(fc);
    gls_clear_to(e, 0, 0, 0, 255);
    fog_src(e, 1);
    fog_mode(e, GL_LINEAR, -8.0, 24.0, 1.0);
    for (k = 0; k < 8; k++) {
        double c[4], o[4], cv = -6.0 + 4.0 * k;
        GLubyte b[4];
        int x0, y0;
        cell_at(k, &x0, &y0);
        gls_colour_of(1 + k % 6, c, b);
        g->Color4ub(b[0], b[1], b[2], b[3]);
        FC(e, f)((GLfloat)cv);
        rpos_cell(e, k);
        FC(e, f)(100.0f);               /* after: not the raster's */
        if (k < 4) {
            bitmap_cell(e);
        } else {
            for (i = 0; i < CELL * CELL; i++) {
                img[i * 4 + 0] = b[0];
                img[i * 4 + 1] = b[1];
                img[i * 4 + 2] = b[2];
                img[i * 4 + 3] = b[3];
            }
            g->DrawPixels(CELL, CELL, GL_RGBA, GL_UNSIGNED_BYTE, img);
        }
        m_fogc((24.0 - cv) / 32.0, c, fc, o);
        m_box(e, x0, y0, x0 + CELL, y0 + CELL, o, 2);
    }
    fog_off(e);
    fog_src(e, 0);
    FC(e, f)(0);
    gls_check(e, "a bitmap and a pixel rectangle fogged by the raster's fog coordinate");
}

/* GL_NV_fog_distance's mode (the fragment depth's) plays no part under
 * the coordinate; where the extension is not given: not judged */
static void s_fogdist(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum dm[3] = { GL_EYE_RADIAL_NV, GL_EYE_PLANE, GL_EYE_PLANE_ABSOLUTE_NV };
    int k;
    if (!fc_offered(e, "glFogCoordf")) return;
    g->Fogi(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE_ABSOLUTE_NV);
    if (err(e) != GL_NO_ERROR) {
        gls_note(e, "GL_NV_fog_distance not given: its modes under the coordinate not judged");
        return;
    }
    gls_clear_to(e, 0, 0, 0, 255);
    ortho_deep(e);
    fog_src(e, 1);
    fog_mode(e, GL_EXP, 0.0, 1.0, 0.15);
    for (k = 0; k < 3; k++) {
        double c[4];
        GLubyte b[4];
        int y0 = 2 + k * (e->h - 4) / 3, y1 = y0 + (e->h - 4) / 3 - 1;
        g->Fogi(GL_FOG_DISTANCE_MODE_NV, (GLint)dm[k]);
        gls_colour_of(2 + k, c, b);
        g->Color4ub(b[0], b[1], b[2], b[3]);
        fquad(e, 2, y0, e->w - 2, y1, -2.0, 15.0, -40.0);       /* the quad's eye distance 40 */
        m_fquad(e, 2, y0, e->w - 2, y1, -2.0, 15.0, c, GL_EXP, 0.0, 1.0, 0.15);
    }
    g->Fogi(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE_ABSOLUTE_NV);
    fog_off(e);
    fog_src(e, 0);
    ortho_back(e);
    FC(e, f)(0);
    gls_check(e, "GL_NV_fog_distance's three modes under the coordinate: no effect");
}

/* lists (5.4): glFogCoord and glFog(GL_FOG_COORDINATE_SOURCE) compiled,
 * executed by glCallList; a draw compiled with the array's coordinates of
 * its time */
static void s_flist(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat f = -1;
    GLint src = 0;
    GLuint list;
    double c[4];
    GLubyte b[4];
    int x0 = 2, y0 = 2, x1 = e->w - 2, y1 = e->h - 2, k;
    if (!fc_offered(e, "glFogCoordf")) return;
    list = g->GenLists(2);
    g->NewList(list, GL_COMPILE);
    FC(e, f)(6.5f);
    fog_src(e, 1);
    g->EndList();
    g->GetFloatv(GL_CURRENT_FOG_COORDINATE, &f);
    g->GetIntegerv(GL_FOG_COORDINATE_SOURCE, &src);
    gls_say(e, f == 0.0f && src == GL_FRAGMENT_DEPTH, "compiled, not executed", "%d (1/1000), 0x%x", (int)(f * 1000),
            (unsigned)src);
    g->CallList(list);
    g->GetFloatv(GL_CURRENT_FOG_COORDINATE, &f);
    g->GetIntegerv(GL_FOG_COORDINATE_SOURCE, &src);
    gls_say(e, f == 6.5f && src == GL_FOG_COORDINATE, "glCallList", "%d (1/1000), 0x%x", (int)(f * 1000), (unsigned)src);
    /* a draw compiled with the array's values of glNewList's time */
    gls_clear_to(e, 0, 0, 0, 255);
    ortho_deep(e);
    fog_mode(e, GL_LINEAR, 0.0, 20.0, 1.0);
    apos[0][0] = (GLfloat)x0; apos[0][1] = (GLfloat)y0;
    apos[1][0] = (GLfloat)x1; apos[1][1] = (GLfloat)y0;
    apos[2][0] = (GLfloat)x1; apos[2][1] = (GLfloat)y1;
    apos[3][0] = (GLfloat)x0; apos[3][1] = (GLfloat)y1;
    for (k = 0; k < 4; k++) put(abuf + 4 * k, GL_FLOAT, (k == 0 || k == 3) ? 2.0 : 17.0);
    g->VertexPointer(2, GL_FLOAT, 0, apos);
    g->EnableClientState(GL_VERTEX_ARRAY);
    FC(e, Pointer)(GL_FLOAT, 0, abuf);
    g->EnableClientState(GL_FOG_COORDINATE_ARRAY);
    g->NewList(list + 1, GL_COMPILE);
    g->DrawArrays(GL_QUADS, 0, 4);
    g->EndList();
    for (k = 0; k < 4; k++) put(abuf + 4 * k, GL_FLOAT, 30.0);
    g->DisableClientState(GL_FOG_COORDINATE_ARRAY);
    gls_colour_of(5, c, b);
    g->Color4ub(b[0], b[1], b[2], b[3]);
    g->CallList(list + 1);
    g->DisableClientState(GL_VERTEX_ARRAY);
    m_fquad(e, x0, y0, x1, y1, 2.0, 17.0, c, GL_LINEAR, 0.0, 20.0, 1.0);
    g->DeleteLists(list, 2);
    fog_off(e);
    fog_src(e, 0);
    ortho_back(e);
    FC(e, f)(0);
    gls_check(e, "a draw compiled with the array's coordinates of its time");
}

/* the groups: the coordinate in GL_CURRENT_BIT, the source in GL_FOG_BIT,
 * the array in GL_CLIENT_VERTEX_ARRAY_BIT */
static void s_fattrib(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat f = 0;
    GLint v[2] = { 0, 0 };
    GLvoid *ptr = NULL;
    if (!fc_offered(e, "glFogCoordf")) return;
    FC(e, f)(4.5f);
    fog_src(e, 1);
    g->PushAttrib(GL_CURRENT_BIT);
    FC(e, f)(-1.0f);
    fog_src(e, 0);
    g->PopAttrib();
    g->GetFloatv(GL_CURRENT_FOG_COORDINATE, &f);
    g->GetIntegerv(GL_FOG_COORDINATE_SOURCE, v);
    gls_say(e, f == 4.5f && v[0] == GL_FRAGMENT_DEPTH, "GL_CURRENT_BIT: the coordinate back, not the source",
            "%d (1/1000), 0x%x", (int)(f * 1000), (unsigned)v[0]);
    g->PushAttrib(GL_FOG_BIT);
    fog_src(e, 1);
    FC(e, f)(2.0f);
    g->PopAttrib();
    g->GetFloatv(GL_CURRENT_FOG_COORDINATE, &f);
    g->GetIntegerv(GL_FOG_COORDINATE_SOURCE, v);
    gls_say(e, f == 2.0f && v[0] == GL_FRAGMENT_DEPTH, "GL_FOG_BIT: the source back, not the coordinate",
            "%d (1/1000), 0x%x", (int)(f * 1000), (unsigned)v[0]);
    FC(e, Pointer)(GL_DOUBLE, 16, abuf);
    g->EnableClientState(GL_FOG_COORDINATE_ARRAY);
    g->PushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
    FC(e, Pointer)(GL_FLOAT, 0, apos);
    g->DisableClientState(GL_FOG_COORDINATE_ARRAY);
    g->PopClientAttrib();
    g->GetIntegerv(GL_FOG_COORDINATE_ARRAY_TYPE, v);
    g->GetIntegerv(GL_FOG_COORDINATE_ARRAY_STRIDE, v + 1);
    g->GetPointerv(GL_FOG_COORDINATE_ARRAY_POINTER, &ptr);
    gls_say(e, v[0] == GL_DOUBLE && v[1] == 16 && ptr == (GLvoid *)abuf && g->IsEnabled(GL_FOG_COORDINATE_ARRAY),
            "GL_CLIENT_VERTEX_ARRAY_BIT: the array back", "type 0x%x stride %d", (unsigned)v[0], v[1]);
    g->DisableClientState(GL_FOG_COORDINATE_ARRAY);
    FC(e, Pointer)(GL_FLOAT, 0, NULL);
    FC(e, f)(0);
    gls_expect_error(e, GL_NO_ERROR, "the groups");
}

/* the state (2.7, 2.8, 3.10, tables 6.5, 6.6, 6.8): the initial values,
 * the four forms, glGet, the refusals */
static void s_fstate(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat f = -1;
    GLdouble d = 2.75;
    GLint iv[3] = { 0, 0, 0 };
    GLvoid *ptr = (GLvoid *)abuf;
    if (!fc_offered(e, "glFogCoordf") || !FC(e, d) || !FC(e, dv)) return;
    gls_expect_error(e, GL_NO_ERROR, "before");
    g->GetFloatv(GL_CURRENT_FOG_COORDINATE, &f);
    g->GetIntegerv(GL_FOG_COORDINATE_SOURCE, iv);
    g->GetIntegerv(GL_FOG_COORDINATE_ARRAY_TYPE, iv + 1);
    g->GetIntegerv(GL_FOG_COORDINATE_ARRAY_STRIDE, iv + 2);
    g->GetPointerv(GL_FOG_COORDINATE_ARRAY_POINTER, &ptr);
    gls_say(e, f == 0 && iv[0] == GL_FRAGMENT_DEPTH && iv[1] == GL_FLOAT && iv[2] == 0 && ptr == NULL &&
            !g->IsEnabled(GL_FOG_COORDINATE_ARRAY), "the initial values", "%d (1/1000), 0x%x 0x%x %d", (int)(f * 1000),
            (unsigned)iv[0], (unsigned)iv[1], iv[2]);
    FC(e, f)(-2.5f);
    g->GetFloatv(GL_CURRENT_FOG_COORDINATE, &f);
    gls_say(e, f == -2.5f, "glFogCoordf", "%d (1/1000)", (int)(f * 1000));
    f = 1e6f;
    FC(e, fv)(&f);
    f = 0;
    g->GetFloatv(GL_CURRENT_FOG_COORDINATE, &f);
    gls_say(e, f == 1e6f, "glFogCoordfv", "%d", (int)f);
    g->Begin(GL_POINTS);                /* allowed inside glBegin (2.7) */
    FC(e, d)(-0.125);
    g->End();
    g->GetFloatv(GL_CURRENT_FOG_COORDINATE, &f);
    gls_say(e, f == -0.125f && err(e) == GL_NO_ERROR, "glFogCoordd inside glBegin", "%d (1/1000)", (int)(f * 1000));
    FC(e, dv)(&d);
    d = 0;
    g->GetDoublev(GL_CURRENT_FOG_COORDINATE, &d);
    gls_say(e, d == 2.75, "glFogCoorddv, glGetDoublev", "%d (1/1000)", (int)(d * 1000));
    fog_src(e, 1);
    g->GetIntegerv(GL_FOG_COORDINATE_SOURCE, iv);
    gls_say(e, iv[0] == GL_FOG_COORDINATE, "glFogi(GL_FOG_COORDINATE_SOURCE)", "0x%x", (unsigned)iv[0]);
    /* the refusals */
    g->Fogi(GL_FOG_COORDINATE_SOURCE, GL_EYE_PLANE);
    gls_expect_error(e, GL_INVALID_ENUM, "the source GL_EYE_PLANE");
    g->Begin(GL_POINTS);
    fog_src(e, 0);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glFog inside glBegin");
    g->GetIntegerv(GL_FOG_COORDINATE_SOURCE, iv);
    gls_say(e, iv[0] == GL_FOG_COORDINATE, "the source kept after the refusals", "0x%x", (unsigned)iv[0]);
    FC(e, Pointer)(GL_INT, 0, abuf);
    gls_expect_error(e, GL_INVALID_ENUM, "glFogCoordPointer of GL_INT");
    FC(e, Pointer)(GL_FLOAT, -4, abuf);
    gls_expect_error(e, GL_INVALID_VALUE, "glFogCoordPointer with a negative stride");
    fog_src(e, 0);
    FC(e, f)(0);
    gls_expect_error(e, GL_NO_ERROR, "after");
}

const struct gls_scene gls_scenes_fogcoord[] = {
    { "fogcoord", "coord", s_coord },
    { "fogcoord", "negative", s_negative },
    { "fogcoord", "array", s_farray },
    { "fogcoord", "source", s_source },
    { "fogcoord", "rasterpos", s_frasterpos },
    { "fogcoord", "bitmap", s_fbitmap },
    { "fogcoord", "fog-distance-mode", s_fogdist },
    { "fogcoord", "list", s_flist },
    { "fogcoord", "attrib", s_fattrib },
    { "fogcoord", "state", s_fstate },
    { NULL, NULL, NULL },
};

/* before every scene: the source GL_FRAGMENT_DEPTH, the coordinate 0, the
 * array off at its initial format (errors where it is not offered: cleared) */
void gls_reset_fogcoord(struct gls *e)
{
    e->gl.Fogi(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);
    e->gl.DisableClientState(GL_FOG_COORDINATE_ARRAY);
    if (FC(e, f)) FC(e, f)(0);
    if (FC(e, Pointer)) FC(e, Pointer)(GL_FLOAT, 0, NULL);
}
