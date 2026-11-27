/* SPDX-License-Identifier: MIT */
/*
 * scenes_depth.c - the scenes of GL 1.4's depth textures and shadows
 * (docs/history/plans/gl14-plan.md WP7, section 5; GL 1.4 3.8.1, 3.8.2, 3.8.5,
 * 3.8.13, 3.8.14, 6.1.3, 6.1.4, appendix G.4): `depthtex`
 * (GL_ARB_depth_texture), `shadow` (GL_ARB_shadow; shadow/sgix:
 * GL_SGIX_depth_texture and GL_SGIX_shadow, "not offered" on gl-ref, whose
 * Mesa has no SGIX names).
 * Written against the GL API and judged against GL's rules (scenes_int.h).
 * A scene runs while its feature is given: version 14, or a row named in
 * GL_EXTENSIONS or pending under GL_OPT_EXT_TEST (gl-gpu, test_gl_scenes),
 * which a depth image (glTexImage2D of GL_DEPTH_COMPONENT) or the compare
 * mode probes; refused while 1.4 is in force or a name is in
 * GL_EXTENSIONS: a FAIL; refused otherwise: "not offered" and no check.
 *
 * A depth texture is judged by sampling: GL_NEAREST at texel centres (a
 * quad of one pixel a texel), the texel through its depth mode and the
 * environment (3.8.5, 3.8.13: luminance, intensity or alpha), or through
 * the compare (3.8.14). The bits of a texel are judged by the compare
 * itself (`exact`): with a constant r (which reaches the program
 * exactly at w = 1, docs/hw/3d.md "Depth compare") GL_LEQUAL passes at
 * r = d and fails at the float above it, GL_GEQUAL passes at d and fails
 * at the float below, which pins the texel to d; d is what glReadPixels
 * reads of the depth buffer (GL_FLOAT), so a copy is judged against the
 * buffer it came from, whatever its resolution. glGetTexImage reads a
 * depth texture with GL_DEPTH_COMPONENT as GL_ARB_depth_texture's 6.1.4
 * has it (the plan's D9 after the WP7 review; 1.4's own 6.1.4 calls the
 * format an error), so depthtex/getteximage reads the depths back.
 *
 * - depthtex/state: GL_DEPTH_TEXTURE_MODE on every target (luminance, the
 *   three modes through the four calls and both queries, others refused),
 *   GL_TEXTURE_DEPTH_SIZE of an undefined level, inside glBegin.
 * - depthtex/sample: each mode under GL_REPLACE, GL_MODULATE and GL_BLEND;
 *   GL_LINEAR filtering the depths without the compare.
 * - depthtex/upload: the seven types through table 2.6, GL_DEPTH_SCALE and
 *   GL_DEPTH_BIAS, the clamp to [0, 1], the unpack store.
 * - depthtex/copy, depthtex/copysub: glCopyTexImage2D and
 *   glCopyTexSubImage2D from drawn depths (clears, sloped quads), at odd
 *   offsets, partly outside the drawable, under a depth transfer: sampled,
 *   and the texels' bits where the compare is given.
 * - depthtex/1d: glTexImage1D, glCopyTexImage1D, glCopyTexSubImage1D.
 * - depthtex/mipmap: a chain of depth levels; a colour level among them
 *   (incomplete: the unit off).
 * - depthtex/level: glGetTexLevelParameter (a depth size, no colour
 *   sizes, the internal format as given), the four internal formats.
 * - depthtex/proxy: the 1D and 2D proxies take depth formats; the cube
 *   map and 3D proxies refuse them.
 * - depthtex/getteximage: GL_DEPTH_COMPONENT reads a depth level (as
 *   given, within its resolution and bit for bit; a copy as glReadPixels
 *   reads the buffer) under the pack state without transfer; a colour
 *   format of a depth level and GL_DEPTH_COMPONENT of a colour level
 *   GL_INVALID_OPERATION (D9).
 * - depthtex/errors: the targets, the pairing of format and base format
 *   both ways (glTexImage, glTexSubImage), GL_BITMAP, packed types, a copy
 *   into a cube face, a copy without a depth buffer.
 * - depthtex/attrib: GL_TEXTURE_BIT (the mode, the compare mode and
 *   function).
 * - depthtex/list: glTexParameter compiled, a depth image in a list, a
 *   copy in a list executed at its call.
 * - shadow/state: GL_TEXTURE_COMPARE_MODE and _FUNC on every target,
 *   1.4's two functions (D8: the other six refused), inside glBegin.
 * - shadow/compare: a ramp of depths against a constant r, GL_LEQUAL and
 *   GL_GEQUAL, each mode under GL_REPLACE and GL_MODULATE; the exact
 *   boundary at every texel.
 * - shadow/linear: GL_LINEAR, each texel compared and weighed (3.8.14's
 *   "proportional to the number of comparison passes"; docs/hw/3d.md
 *   "Depth compare"), in [0, 1], monotone along the ramp.
 * - shadow/projected: an occluder's depth copied from the depth buffer, a
 *   floor drawn through GL_EYE_LINEAR s, t, r and q and a projective
 *   texture matrix: the shadow's outline at r / q, also as Paul's
 *   Projects' tutorial draws it (GL_INTENSITY, alpha test).
 * - shadow/clamp-r: r beyond [0, 1] clamped before the compare (3.8.14).
 * - shadow/border: GL_CLAMP_TO_BORDER: the border colour's R the depth
 *   (3.8.7), nearest and linear, each mode.
 * - shadow/non-depth: the compare on a colour texture is bypassed.
 * - shadow/unit1: the compare on unit 1 behind a colour texture, and on
 *   both units.
 * - shadow/fsaa: a copy of depths with an edge inside pixels (forced FSAA
 *   and sample buffers: glReadPixels' and the copy's means alike).
 * - shadow/sgix: GL_TEXTURE_COMPARE_SGIX and
 *   GL_TEXTURE_COMPARE_OPERATOR_SGIX as other names of the compare mode
 *   and function (GL_TEXTURE_LEQUAL_R_SGIX: r <= texture), the state seen
 *   through both, the operator's refusal.
 *
 * No C runtime (gltest links none): the loops are the scene's own.
 */
#include "scenes_int.h"
#include <string.h>                     /* memcpy, memset: hal32/crt.c in gltest */

#define CW 16                           /* an exact check's tile of texels: 16 x 8, four blocks a row */
#define CH 8

static GLfloat zt[64 * 64], zr[64 * 64], zb[64 * 64];
static unsigned char ub[64 * 64 * 4];
static int touched;                     /* a scene changed the default textures' parameters or the transfer */

static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

/* ------------------------------------------------------------ what is given */

/* depth textures: glTexImage2D of GL_DEPTH_COMPONENT */
static int dt_given(struct gls *e)
{
    GLuint t = 1799;
    GLfloat z = 0.5f;
    GLenum r;
    err(e);
    e->gl.BindTexture(GL_TEXTURE_2D, t);
    e->gl.TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 1, 1, 0, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
    r = err(e);
    e->gl.BindTexture(GL_TEXTURE_2D, 0);
    e->gl.DeleteTextures(1, &t);
    if (r == GL_NO_ERROR) return 1;
    if (e->core >= 14 || gls_has_ext(e, "GL_ARB_depth_texture") || gls_has_ext(e, "GL_SGIX_depth_texture")) {
        gls_say(e, 0, "GL_DEPTH_COMPONENT", "refused (%x) while %s is in force", r,
                e->core >= 14 ? "GL 1.4" : "a depth texture extension");
        return 0;
    }
    gls_note(e, "not offered: GL_ARB_depth_texture");
    return 0;
}

/* the compare: GL_TEXTURE_COMPARE_MODE GL_COMPARE_R_TO_TEXTURE (with depth textures) */
static int sh_given(struct gls *e)
{
    GLuint t = 1798;
    GLenum r;
    if (!dt_given(e)) return 0;
    e->gl.BindTexture(GL_TEXTURE_2D, t);
    e->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
    r = err(e);
    e->gl.BindTexture(GL_TEXTURE_2D, 0);
    e->gl.DeleteTextures(1, &t);
    if (r == GL_NO_ERROR) return 1;
    if (e->core >= 14 || gls_has_ext(e, "GL_ARB_shadow")) {
        gls_say(e, 0, "GL_TEXTURE_COMPARE_MODE", "refused (%x) while %s is in force", r,
                e->core >= 14 ? "GL 1.4" : "GL_ARB_shadow");
        return 0;
    }
    gls_note(e, "not offered: GL_ARB_shadow");
    return 0;
}

static int has_edge(struct gls *e) { return e->core >= 12 || gls_has_ext(e, "GL_EXT_texture_edge_clamp"); }
static int has_border(struct gls *e) { return e->core >= 13 || gls_has_ext(e, "GL_ARB_texture_border_clamp"); }
static int has_3d(struct gls *e) { return e->core >= 12 && e->gl.TexImage3D; }
static int has_cube(struct gls *e) { return e->core >= 13 || gls_has_ext(e, "GL_ARB_texture_cube_map"); }

/* ------------------------------------------------------------ helpers */

static float fbits(unsigned u) { float f; memcpy(&f, &u, 4); return f; }
static unsigned ubits(float f) { unsigned u; memcpy(&u, &f, 4); return u; }

/* the float above d and below it, among the normal ones (a denormal
 * reference compares as 0 on the card, docs/hw/3d.md "Depth compare";
 * 3.8.14 clamps r first, so the float above 1 compares as 1) */
static float up(float d)
{
    if (d < 1.17549435e-38f && d > -1.17549435e-38f) return 1.17549435e-38f;
    return d > 0.0f ? fbits(ubits(d) + 1u) : fbits(ubits(d) - 1u);
}

static float down(float d)
{
    if (d < 1.17549435e-38f && d > -1.17549435e-38f) return -1.17549435e-38f;
    return d > 0.0f ? fbits(ubits(d) - 1u) : fbits(ubits(d) + 1u);
}

static double clamp01(double v) { return v > 0.0 ? (v < 1.0 ? v : 1.0) : 0.0; }

/* 3.8.14: 1 where clamp(r) <func> d */
static double cmp(GLenum func, double r, double d)
{
    r = clamp01(r);
    return func == GL_GEQUAL ? (r >= d ? 1.0 : 0.0) : (r <= d ? 1.0 : 0.0);
}

/* the model's base format of a depth mode */
static int mb_of(GLenum mode) { return mode == GL_INTENSITY ? MB_I : mode == GL_ALPHA ? MB_A : MB_L; }

/* pixel (x, y) of a depth texel or compare result v in `mode` under
 * environment `env` on fragment colour f (environment colour cc) */
static void m_px(struct gls *e, int x, int y, GLenum mode, GLenum env, const double *f, const double *cc, double v,
                 int how)
{
    double t[4], o[4];
    static const double none[4] = { 0, 0, 0, 0 };
    t[0] = t[1] = t[2] = t[3] = v;
    gls_m_env(env, mb_of(mode), f, t, cc ? cc : none, o);
    gls_m_set(e, x, y, o, how);
}

static const double white[4] = { 1, 1, 1, 1 };

/* the bound texture of `target`: nearest (or `filter`) and clamped to the edge */
static void params(struct gls *e, GLenum target, GLenum filter)
{
    const struct gls_gl *g = &e->gl;
    g->TexParameteri(target, GL_TEXTURE_MIN_FILTER, (GLint)filter);
    g->TexParameteri(target, GL_TEXTURE_MAG_FILTER, (GLint)filter);
    g->TexParameteri(target, GL_TEXTURE_WRAP_S, has_edge(e) ? GL_CLAMP_TO_EDGE : GL_CLAMP);
    g->TexParameteri(target, GL_TEXTURE_WRAP_T, has_edge(e) ? GL_CLAMP_TO_EDGE : GL_CLAMP);
}

/* a w x h depth texture of floats z as `name` (GL_DEPTH_COMPONENT), nearest */
static void dtex(struct gls *e, GLuint name, int w, int h, const GLfloat *z)
{
    const struct gls_gl *g = &e->gl;
    g->BindTexture(GL_TEXTURE_2D, name);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, w, h, 0, GL_DEPTH_COMPONENT, GL_FLOAT, z);
    params(e, GL_TEXTURE_2D, GL_NEAREST);
}

/* the compare of the bound 2D texture */
static void compare(struct gls *e, GLenum func)
{
    e->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, func ? GL_COMPARE_R_TO_TEXTURE : GL_NONE);
    if (func) e->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, (GLint)func);
}

/* a quad over window [x0, x1) x [y0, y1), (s, t) from (s0, t0) to (s1, t1), r constant */
static void rquad(struct gls *e, double x0, double y0, double x1, double y1, double s0, double t0, double s1,
                  double t1, double r)
{
    const struct gls_gl *g = &e->gl;
    g->Begin(GL_QUADS);
    g->TexCoord3f((GLfloat)s0, (GLfloat)t0, (GLfloat)r); g->Vertex2f((GLfloat)x0, (GLfloat)y0);
    g->TexCoord3f((GLfloat)s1, (GLfloat)t0, (GLfloat)r); g->Vertex2f((GLfloat)x1, (GLfloat)y0);
    g->TexCoord3f((GLfloat)s1, (GLfloat)t1, (GLfloat)r); g->Vertex2f((GLfloat)x1, (GLfloat)y1);
    g->TexCoord3f((GLfloat)s0, (GLfloat)t1, (GLfloat)r); g->Vertex2f((GLfloat)x0, (GLfloat)y1);
    g->End();
}

/* a depth pattern: distinct normal floats in (0, 1) */
static GLfloat zpat(int i, int j, int seed)
{
    unsigned k = ((unsigned)i * 37u + (unsigned)j * 101u + (unsigned)seed * 61u) % 997u;
    return (GLfloat)(k + 2u) / 1001.0f;
}

/* the bound 2D depth texture (tw x th, nearest, luminance) sampled at its
 * texels (tx0, ty0) .. + CW x CH by the compare, r = want[] (CW x CH, the
 * texels' depths) and the floats beside: blocks at window (0, y0), (CW,
 * y0), (2 CW, y0), (3 CW, y0): GL_LEQUAL at r = d (1) and the float above
 * (0), GL_GEQUAL at d (1) and the float below (0). The texture's compare
 * state is left at GL_LEQUAL; GL_REPLACE */
static void exact_draw(struct gls *e, int tw, int th, int tx0, int ty0, const GLfloat *want, int y0)
{
    const struct gls_gl *g = &e->gl;
    int b, i, j;
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE);
    g->Enable(GL_TEXTURE_2D);
    g->Color4ub(255, 255, 255, 255);
    for (b = 0; b < 4; b++) {
        compare(e, b < 2 ? GL_LEQUAL : GL_GEQUAL);
        g->Begin(GL_QUADS);
        for (j = 0; j < CH; j++)
            for (i = 0; i < CW; i++) {
                GLfloat d = want[j * CW + i], r = b == 0 || b == 2 ? d : b == 1 ? up(d) : down(d);
                GLfloat s = ((GLfloat)(tx0 + i) + 0.5f) / (GLfloat)tw, t = ((GLfloat)(ty0 + j) + 0.5f) / (GLfloat)th;
                GLfloat x = (GLfloat)(b * CW + i), y = (GLfloat)(y0 + j);
                g->TexCoord3f(s, t, r); g->Vertex2f(x, y);
                g->TexCoord3f(s, t, r); g->Vertex2f(x + 1, y);
                g->TexCoord3f(s, t, r); g->Vertex2f(x + 1, y + 1);
                g->TexCoord3f(s, t, r); g->Vertex2f(x, y + 1);
            }
        g->End();
    }
    g->Disable(GL_TEXTURE_2D);
    compare(e, GL_LEQUAL);
    compare(e, 0);
    for (b = 0; b < 4; b++)
        for (j = 0; j < CH; j++)
            for (i = 0; i < CW; i++) {
                GLfloat d = want[j * CW + i], r = b == 0 || b == 2 ? d : b == 1 ? up(d) : down(d);
                m_px(e, b * CW + i, y0 + j, GL_LUMINANCE, GL_REPLACE, white, NULL, cmp(b < 2 ? GL_LEQUAL : GL_GEQUAL, r, d),
                     1);
            }
}

/* the depths glReadPixels reads of window rectangle (x, y) w x h, rows from the lowest */
static void read_z(struct gls *e, int x, int y, int w, int h, GLfloat *o)
{
    e->gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    e->gl.ReadPixels(x, y, w, h, GL_DEPTH_COMPONENT, GL_FLOAT, o);
}

/* depths drawn into the buffer: a background clear, scissored clears,
 * two sloped quads (window depth from z0 at the left to z1 at the right);
 * the colour buffer untouched */
static void paint_z(struct gls *e, int seed)
{
    const struct gls_gl *g = &e->gl;
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    gls_zs_projection(e);
    gls_zs_clear(e, 0, 0, e->w, e->h, 0.875, 0, GL_DEPTH_BUFFER_BIT);
    gls_zs_clear(e, 3 + seed, 2, 19 + seed, 13, 0.25, 0, GL_DEPTH_BUFFER_BIT);
    gls_zs_clear(e, 30, 20 - seed, 44, 30, 1.0 / 3.0, 0, GL_DEPTH_BUFFER_BIT);
    g->Enable(GL_DEPTH_TEST);
    g->DepthFunc(GL_ALWAYS);
    gls_zquad(e, 8, 9 + seed, 40, 21, 0.1 + 0.05 * seed, 0.9);
    gls_zquad(e, 41, 3, 62, 40, 0.75, 0.0625);
    g->Disable(GL_DEPTH_TEST);
    g->DepthFunc(GL_LESS);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
    g->MatrixMode(GL_MODELVIEW);
}

/* ------------------------------------------------------------ depthtex/state */

static void s_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLenum targets[4];
    const char *tname[4] = { "GL_TEXTURE_1D", "GL_TEXTURE_2D", "GL_TEXTURE_3D", "GL_TEXTURE_CUBE_MAP" };
    GLuint names[4] = { 1801, 1802, 1803, 1804 };
    int nt = 0, i, bad = 0, ti[4];
    GLint v;
    GLfloat f;
    if (!dt_given(e)) return;
    targets[nt] = GL_TEXTURE_1D; ti[nt++] = 0;
    targets[nt] = GL_TEXTURE_2D; ti[nt++] = 1;
    if (has_3d(e)) { targets[nt] = GL_TEXTURE_3D; ti[nt++] = 2; }
    if (has_cube(e)) { targets[nt] = GL_TEXTURE_CUBE_MAP; ti[nt++] = 3; }
    for (i = 0; i < nt; i++) {
        GLenum t = targets[i];
        GLint p = GL_ALPHA;
        GLfloat pf = (GLfloat)GL_INTENSITY;
        int b0 = bad;
        g->BindTexture(t, names[i]);
        v = -7;
        g->GetTexParameteriv(t, GL_DEPTH_TEXTURE_MODE, &v);              /* table 6.15: GL_LUMINANCE */
        bad += v != GL_LUMINANCE;
        g->TexParameteri(t, GL_DEPTH_TEXTURE_MODE, GL_INTENSITY);
        g->GetTexParameteriv(t, GL_DEPTH_TEXTURE_MODE, &v);
        bad += v != GL_INTENSITY;
        g->TexParameteriv(t, GL_DEPTH_TEXTURE_MODE_ARB, &p);
        f = -1.0f;
        g->GetTexParameterfv(t, GL_DEPTH_TEXTURE_MODE, &f);
        bad += f != (GLfloat)GL_ALPHA;
        g->TexParameterf(t, GL_DEPTH_TEXTURE_MODE, (GLfloat)GL_LUMINANCE);
        g->GetTexParameteriv(t, GL_DEPTH_TEXTURE_MODE_ARB, &v);
        bad += v != GL_LUMINANCE;
        g->TexParameterfv(t, GL_DEPTH_TEXTURE_MODE, &pf);
        g->GetTexParameteriv(t, GL_DEPTH_TEXTURE_MODE, &v);
        bad += v != GL_INTENSITY;
        bad += err(e) != GL_NO_ERROR;
        g->TexParameteri(t, GL_DEPTH_TEXTURE_MODE, GL_RGBA);
        bad += err(e) != GL_INVALID_ENUM;
        g->TexParameteri(t, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE_ALPHA);
        bad += err(e) != GL_INVALID_ENUM;
        g->GetTexParameteriv(t, GL_DEPTH_TEXTURE_MODE, &v);
        bad += v != GL_INTENSITY;
        if (bad != b0) gls_note(e, "%s: %d answers wrong", tname[ti[i]], bad - b0);
        g->BindTexture(t, 0);
        g->DeleteTextures(1, &names[i]);
    }
    gls_say(e, bad == 0, "GL_DEPTH_TEXTURE_MODE", "GL_LUMINANCE on every target, the three modes through the four "
            "calls and both queries, GL_RGBA and GL_LUMINANCE_ALPHA refused and the mode kept: %d wrong", bad);
    v = -7;
    g->GetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_DEPTH_SIZE, &v);
    gls_say(e, err(e) == GL_NO_ERROR && v == 0, "GL_TEXTURE_DEPTH_SIZE", "0 for a level not defined: %d", (int)v);
    g->Begin(GL_POINTS);
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_ALPHA);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glTexParameteri(GL_DEPTH_TEXTURE_MODE) inside glBegin");
    v = -7;
    g->GetTexParameteriv(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, &v);
    gls_say(e, v == GL_LUMINANCE, "GL_DEPTH_TEXTURE_MODE", "unchanged by the call inside glBegin: %x", (unsigned)v);
    err(e);
}

/* ------------------------------------------------------------ depthtex/sample */

static void s_sample(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum modes[3] = { GL_LUMINANCE, GL_INTENSITY, GL_ALPHA };
    static const GLenum envs[3] = { GL_REPLACE, GL_MODULATE, GL_BLEND };
    static const GLfloat ecol[4] = { 0.25f, 0.75f, 0.5f, 0.625f };
    const double f[4] = { 128 / 255.0, 192 / 255.0, 64 / 255.0, 160 / 255.0 }, cc[4] = { 0.25, 0.75, 0.5, 0.625 };
    GLuint name = 1805;
    int m, v, i, j;
    if (!dt_given(e)) return;
    for (j = 0; j < 8; j++)
        for (i = 0; i < 16; i++) zt[j * 16 + i] = zpat(i, j, 1);
    zt[0] = 0.0f;
    zt[1] = 1.0f;
    dtex(e, name, 16, 8, zt);
    g->TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, ecol);
    g->Enable(GL_TEXTURE_2D);
    gls_clear_to(e, 0, 0, 0, 0);
    g->Color4ub(128, 192, 64, 160);
    for (m = 0; m < 3; m++) {
        g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, (GLint)modes[m]);
        for (v = 0; v < 3; v++) {
            int x0 = v * 16 + 1, y0 = m * 9 + 1;
            g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)envs[v]);
            gls_tquad(e, x0, y0, x0 + 16, y0 + 8, 0, 0, 1, 1);
            for (j = 0; j < 8; j++)
                for (i = 0; i < 16; i++) m_px(e, x0 + i, y0 + j, modes[m], envs[v], f, cc, zt[j * 16 + i], 2);
        }
    }
    /* GL_LINEAR without the compare: the depths filtered (16 texels over 32 pixels: weights 3/4 and 1/4) */
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    gls_tquad(e, 1, 29, 33, 45, 0, 0, 1, 1);
    for (j = 0; j < 16; j++)
        for (i = 0; i < 32; i++) {
            double u = (i + 0.5) / 2.0 - 0.5, v = (j + 0.5) / 2.0 - 0.5, a, b, d = 0;
            int i0 = u < 0 ? -1 : (int)u, j0 = v < 0 ? -1 : (int)v, di, dj;
            a = u - i0;
            b = v - j0;
            for (dj = 0; dj < 2; dj++)
                for (di = 0; di < 2; di++) {
                    int x = i0 + di < 0 ? 0 : i0 + di > 15 ? 15 : i0 + di, y = j0 + dj < 0 ? 0 : j0 + dj > 7 ? 7 : j0 + dj;
                    d += (di ? a : 1 - a) * (dj ? b : 1 - b) * zt[y * 16 + x];
                }
            m_px(e, 1 + i, 29 + j, GL_LUMINANCE, GL_REPLACE, f, NULL, d, 2);
        }
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "luminance, intensity and alpha (rows) under GL_REPLACE, GL_MODULATE and GL_BLEND (columns): the depth "
                 "as the mode's texel (3.8.5, table 3.22); GL_LINEAR filtering the depths (the top row)");
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ depthtex/upload */

static double el(GLenum type, const unsigned char *p)
{
    switch (type) {
    case GL_UNSIGNED_BYTE: return *p / 255.0;
    case GL_BYTE: return (2.0 * (signed char)*p + 1.0) / 255.0;
    case GL_UNSIGNED_SHORT: { unsigned short v; memcpy(&v, p, 2); return v / 65535.0; }
    case GL_SHORT: { short v; memcpy(&v, p, 2); return (2.0 * v + 1.0) / 65535.0; }
    case GL_UNSIGNED_INT: { unsigned v; memcpy(&v, p, 4); return v / 4294967295.0; }
    case GL_INT: { int v; memcpy(&v, p, 4); return (2.0 * v + 1.0) / 4294967295.0; }
    default: { float v; memcpy(&v, p, 4); return v; }
    }
}

static void s_upload(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum types[7] = { GL_UNSIGNED_BYTE, GL_BYTE, GL_UNSIGNED_SHORT, GL_SHORT, GL_UNSIGNED_INT, GL_INT,
                                     GL_FLOAT };
    static const GLint internal[4] = { GL_DEPTH_COMPONENT, GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT24,
                                       GL_DEPTH_COMPONENT32 };
    GLuint name = 1806;
    int c, i, j;
    if (!dt_given(e)) return;
    touched = 1;
    g->BindTexture(GL_TEXTURE_2D, name);
    params(e, GL_TEXTURE_2D, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    gls_clear_to(e, 0, 0, 0, 0);
    /* cells 16 x 4: the seven types, then GL_FLOAT under scale 1.5 and
     * bias -0.25, then a row length and skips with GL_UNSIGNED_SHORT */
    for (c = 0; c < 9; c++) {
        GLenum type = c < 7 ? types[c] : c == 7 ? GL_FLOAT : GL_UNSIGNED_SHORT;
        unsigned es = type == GL_UNSIGNED_BYTE || type == GL_BYTE ? 1u : type == GL_UNSIGNED_SHORT || type == GL_SHORT ? 2u : 4u;
        int x0 = (c % 3) * 20 + 1, y0 = (c / 3) * 6 + 1, rl = c == 8 ? 20 : 16, sp = c == 8 ? 3 : 0, sr = c == 8 ? 2 : 0;
        double sc = c == 7 ? 1.5 : 1.0, bi = c == 7 ? -0.25 : 0.0;
        unsigned k;
        for (k = 0; k < (unsigned)(rl * (4 + sr)) * es; k++) ub[k] = (unsigned char)(k * 2654435761u >> 23);
        if (type == GL_FLOAT)
            for (k = 0; k < (unsigned)(rl * (4 + sr)); k++) {
                GLfloat z = (GLfloat)((int)(k * 37u % 61u) - 10) / 40.0f;      /* -0.25 .. 1.25: clamped */
                memcpy(ub + k * 4, &z, 4);
            }
        g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        g->PixelStorei(GL_UNPACK_ROW_LENGTH, c == 8 ? rl : 0);
        g->PixelStorei(GL_UNPACK_SKIP_PIXELS, sp);
        g->PixelStorei(GL_UNPACK_SKIP_ROWS, sr);
        g->PixelTransferf(GL_DEPTH_SCALE, (GLfloat)sc);
        g->PixelTransferf(GL_DEPTH_BIAS, (GLfloat)bi);
        g->TexImage2D(GL_TEXTURE_2D, 0, internal[c % 4], 16, 4, 0, GL_DEPTH_COMPONENT, type, ub);
        g->PixelTransferf(GL_DEPTH_SCALE, 1.0f);
        g->PixelTransferf(GL_DEPTH_BIAS, 0.0f);
        g->PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        g->PixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
        g->PixelStorei(GL_UNPACK_SKIP_ROWS, 0);
        g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
        gls_expect_error(e, GL_NO_ERROR, "glTexImage2D(GL_DEPTH_COMPONENT)");
        gls_tquad(e, x0, y0, x0 + 16, y0 + 4, 0, 0, 1, 1);
        for (j = 0; j < 4; j++)
            for (i = 0; i < 16; i++) {
                double d = clamp01(el(type, ub + ((unsigned)((j + sr) * rl + i + sp)) * es) * sc + bi);
                m_px(e, x0 + i, y0 + j, GL_LUMINANCE, GL_REPLACE, white, NULL, d, 2);
                zr[j * 16 + i] = (GLfloat)d;     /* the last image's, for the sub-image below */
            }
    }
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "the seven types (table 2.6), a float image under GL_DEPTH_SCALE 1.5 and GL_DEPTH_BIAS -0.25, a row "
                 "length and skips: each depth clamped to [0, 1] (3.8.1), sampled as luminance");
    /* a sub-image of GL_UNSIGNED_INT depths */
    {
        unsigned k;
        for (k = 0; k < 6 * 2; k++) {
            unsigned v = 0x40000000u + k * 0x08000000u;
            memcpy(ub + k * 4, &v, 4);
        }
        g->TexSubImage2D(GL_TEXTURE_2D, 0, 5, 1, 6, 2, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, ub);
        gls_expect_error(e, GL_NO_ERROR, "glTexSubImage2D(GL_DEPTH_COMPONENT)");
        gls_clear_to(e, 0, 0, 0, 0);
        g->Enable(GL_TEXTURE_2D);
        gls_tquad(e, 1, 1, 17, 5, 0, 0, 1, 1);
        g->Disable(GL_TEXTURE_2D);
        for (j = 0; j < 4; j++)
            for (i = 0; i < 16; i++) {
                double d = zr[j * 16 + i];
                if (i >= 5 && i < 11 && j >= 1 && j < 3) {
                    unsigned v;
                    memcpy(&v, ub + ((j - 1) * 6 + (i - 5)) * 4, 4);
                    d = v / 4294967295.0;
                }
                m_px(e, 1 + i, 1 + j, GL_LUMINANCE, GL_REPLACE, white, NULL, d, 2);
            }
        gls_check(e, "glTexSubImage2D of six by two GL_UNSIGNED_INT depths at (5, 1), the other texels kept");
    }
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ depthtex/copy, copysub */

/* the bound 2D depth texture (tw x th) sampled one pixel a texel over
 * window (x0, y0) .. against want[] (tw x th), as luminance */
static void m_sampled(struct gls *e, int x0, int y0, int tw, int th, const GLfloat *want)
{
    int i, j;
    for (j = 0; j < th; j++)
        for (i = 0; i < tw; i++) m_px(e, x0 + i, y0 + j, GL_LUMINANCE, GL_REPLACE, white, NULL, want[j * tw + i], 2);
}

static void draw_sampled(struct gls *e, int x0, int y0, int tw, int th)
{
    const struct gls_gl *g = &e->gl;
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    g->Color4ub(255, 255, 255, 255);
    gls_tquad(e, x0, y0, x0 + tw, y0 + th, 0, 0, 1, 1);
    g->Disable(GL_TEXTURE_2D);
}

/* the exact check of tile (tx0, ty0) of the bound tw x th depth texture
 * against model m (tw x th), where the compare is given */
static void exact(struct gls *e, int sh, int tw, int th, int tx0, int ty0, const GLfloat *m, const char *what)
{
    static GLfloat tile[CW * CH];
    int i, j;
    if (!sh) return;
    for (j = 0; j < CH; j++)
        for (i = 0; i < CW; i++) tile[j * CW + i] = m[(ty0 + j) * tw + tx0 + i];
    gls_clear_to(e, 0, 0, 0, 0);
    exact_draw(e, tw, th, tx0, ty0, tile, 1);
    gls_check(e, what);
}

static void s_copy(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1807;
    int sh, i, j;
    if (!dt_given(e)) return;
    if (!e->dbits) {
        g->BindTexture(GL_TEXTURE_2D, name);
        g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 0, 0, 8, 8, 0);
        gls_expect_error(e, GL_INVALID_OPERATION, "glCopyTexImage2D(GL_DEPTH_COMPONENT) without a depth buffer");
        g->BindTexture(GL_TEXTURE_2D, 0);
        g->DeleteTextures(1, &name);
        return;
    }
    sh = sh_given(e);
    paint_z(e, 0);
    read_z(e, 5, 3, 32, 16, zr);
    g->BindTexture(GL_TEXTURE_2D, name);
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 5, 3, 32, 16, 0);
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage2D(GL_DEPTH_COMPONENT) 32x16 from (5, 3)");
    params(e, GL_TEXTURE_2D, GL_NEAREST);
    gls_clear_to(e, 0, 0, 0, 0);
    draw_sampled(e, 1, 1, 32, 16);
    m_sampled(e, 1, 1, 32, 16, zr);
    gls_check(e, "glCopyTexImage2D of clears and sloped quads, sampled as luminance against glReadPixels' depths");
    exact(e, sh, 32, 16, 0, 0, zr, "the texels' bits at (0, 0): glReadPixels' depths (GL_LEQUAL passes at d, fails "
                                   "above, GL_GEQUAL at d and below)");
    exact(e, sh, 32, 16, 16, 8, zr, "the texels' bits at (16, 8)");
    /* each sized format, 1D-sized and odd-sized rectangles */
    {
        static const GLint internal[3] = { GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT32 };
        int k;
        for (k = 0; k < 3; k++) {
            paint_z(e, k + 1);
            read_z(e, 13 + k, 7, 16, 8, zr);
            g->CopyTexImage2D(GL_TEXTURE_2D, 0, (GLenum)internal[k], 13 + k, 7, 16, 8, 0);
            gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage2D of a sized depth format");
            exact(e, sh, 16, 8, 0, 0, zr, k == 0 ? "GL_DEPTH_COMPONENT16 from (13, 7): the depths' bits"
                                        : k == 1 ? "GL_DEPTH_COMPONENT24 from (14, 7): the depths' bits"
                                                 : "GL_DEPTH_COMPONENT32 from (15, 7): the depths' bits");
            if (!sh) {
                gls_clear_to(e, 0, 0, 0, 0);
                draw_sampled(e, 1, 1, 16, 8);
                m_sampled(e, 1, 1, 16, 8, zr);
                gls_check(e, "a sized depth format copied, sampled as luminance");
            }
        }
    }
    /* a rectangle partly outside the drawable: those texels undefined (4.3.2), the rest the buffer's */
    paint_z(e, 2);
    read_z(e, 0, 0, e->w, e->h, zb);
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, e->w - 8, e->h - 4, 16, 8, 0);
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage2D partly outside the drawable");
    gls_clear_to(e, 0, 0, 0, 0);
    draw_sampled(e, 1, 1, 16, 8);
    for (j = 0; j < 8; j++)
        for (i = 0; i < 16; i++) {
            if (i < 8 && j < 4)
                m_px(e, 1 + i, 1 + j, GL_LUMINANCE, GL_REPLACE, white, NULL, zb[(e->h - 4 + j) * e->w + e->w - 8 + i], 2);
            else
                gls_m_dc(e, 1 + i, 1 + j);      /* outside the drawable: undefined (4.3.2) */
        }
    gls_check(e, "the texels inside the drawable of a copy that reaches beyond it");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    gls_clear_to(e, 0, 0, 0, 0);
    err(e);
}

static void s_copysub(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1808;
    int sh, i, j;
    if (!dt_given(e)) return;
    if (!e->dbits) {
        gls_note(e, "no depth buffer (depthtex/errors has the refusal)");
        return;
    }
    touched = 1;
    sh = sh_given(e);
    for (i = 0; i < 32 * 16; i++) zt[i] = 0.5f;
    dtex(e, name, 32, 16, zt);
    /* 13 x 9 from (41, 29) at (7, 3); the rest of the level kept */
    paint_z(e, 1);
    read_z(e, 41, 29, 13, 9, zr);
    g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 7, 3, 41, 29, 13, 9);
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexSubImage2D 13x9 from (41, 29) at (7, 3)");
    for (j = 0; j < 9; j++)
        for (i = 0; i < 13; i++) zt[(3 + j) * 32 + 7 + i] = zr[j * 13 + i];
    /* from beyond the drawable's corner: 4 x 3 of 8 x 6 inside */
    read_z(e, e->w - 4, e->h - 3, 4, 3, zr);
    g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 22, 1, e->w - 4, e->h - 3, 8, 6);
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexSubImage2D partly outside the drawable");
    for (j = 0; j < 3; j++)
        for (i = 0; i < 4; i++) zt[(1 + j) * 32 + 22 + i] = zr[j * 4 + i];
    gls_clear_to(e, 0, 0, 0, 0);
    draw_sampled(e, 1, 1, 32, 16);
    m_sampled(e, 1, 1, 32, 16, zt);
    for (j = 0; j < 6; j++)
        for (i = 0; i < 8; i++)
            if (i >= 4 || j >= 3) gls_m_dc(e, 1 + 22 + i, 1 + 1 + j);       /* undefined (4.3.2) */
    gls_check(e, "glCopyTexSubImage2D at odd offsets and partly outside the drawable, the other texels kept");
    exact(e, sh, 32, 16, 0, 3, zt, "the texels' bits around the rectangle at (7, 3)");
    /* under a depth transfer (GL_DEPTH_SCALE 2, GL_DEPTH_BIAS -0.5): scaled, biased and clamped (3.8.2) */
    paint_z(e, 0);
    read_z(e, 9, 11, 16, 8, zr);
    g->PixelTransferf(GL_DEPTH_SCALE, 2.0f);
    g->PixelTransferf(GL_DEPTH_BIAS, -0.5f);
    g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 16, 8, 9, 11, 16, 8);
    g->PixelTransferf(GL_DEPTH_SCALE, 1.0f);
    g->PixelTransferf(GL_DEPTH_BIAS, 0.0f);
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexSubImage2D under GL_DEPTH_SCALE and GL_DEPTH_BIAS");
    for (j = 0; j < 8; j++)
        for (i = 0; i < 16; i++) zt[(8 + j) * 32 + 16 + i] = (GLfloat)clamp01(zr[j * 16 + i] * 2.0f - 0.5f);
    gls_clear_to(e, 0, 0, 0, 0);
    draw_sampled(e, 1, 1, 32, 16);
    m_sampled(e, 1, 1, 32, 16, zt);
    for (j = 0; j < 6; j++)
        for (i = 0; i < 8; i++)
            if (i >= 4 || j >= 3) gls_m_dc(e, 1 + 22 + i, 1 + 1 + j);
    gls_check(e, "glCopyTexSubImage2D under scale 2 and bias -0.5: the depths clamped to [0, 1]");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    gls_clear_to(e, 0, 0, 0, 0);
    err(e);
}

/* ------------------------------------------------------------ depthtex/1d */

static void s_1d(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1809;
    int i;
    if (!dt_given(e)) return;
    for (i = 0; i < 32; i++) zt[i] = zpat(i, 3, 2);
    g->BindTexture(GL_TEXTURE_1D, name);
    g->TexImage1D(GL_TEXTURE_1D, 0, GL_DEPTH_COMPONENT24, 32, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zt);
    gls_expect_error(e, GL_NO_ERROR, "glTexImage1D(GL_DEPTH_COMPONENT24)");
    g->TexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_1D, GL_DEPTH_TEXTURE_MODE, GL_INTENSITY);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_1D);
    gls_clear_to(e, 0, 0, 0, 0);
    gls_tquad(e, 2, 2, 34, 6, 0, 0, 1, 1);
    for (i = 0; i < 32; i++) {
        int j;
        for (j = 0; j < 4; j++) m_px(e, 2 + i, 2 + j, GL_INTENSITY, GL_REPLACE, white, NULL, zt[i], 2);
    }
    if (e->dbits) {
        /* a row of the depth buffer, and a part of one into the level */
        paint_z(e, 0);
        read_z(e, 8, 15, 32, 1, zr);
        g->CopyTexImage1D(GL_TEXTURE_1D, 0, GL_DEPTH_COMPONENT, 8, 15, 32, 0);
        gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage1D(GL_DEPTH_COMPONENT)");
        read_z(e, 41, 30, 9, 1, zb);
        g->CopyTexSubImage1D(GL_TEXTURE_1D, 0, 20, 41, 30, 9);
        gls_expect_error(e, GL_NO_ERROR, "glCopyTexSubImage1D into a depth level");
        for (i = 0; i < 9; i++) zr[20 + i] = zb[i];
        g->TexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gls_tquad(e, 2, 10, 34, 14, 0, 0, 1, 1);
        for (i = 0; i < 32; i++) {
            int j;
            for (j = 0; j < 4; j++) m_px(e, 2 + i, 10 + j, GL_INTENSITY, GL_REPLACE, white, NULL, zr[i], 2);
        }
    }
    g->Disable(GL_TEXTURE_1D);
    gls_check(e, "a 1D depth texture as intensity: glTexImage1D, and from the depth buffer glCopyTexImage1D and "
                 "glCopyTexSubImage1D");
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_1D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ depthtex/mipmap */

static void s_mipmap(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1810;
    int l, i, j, x;
    if (!dt_given(e)) return;
    g->BindTexture(GL_TEXTURE_2D, name);
    for (l = 0; l < 6; l++) {           /* level l all at 0.1 + 0.15 l */
        int n = 32 >> l;
        for (i = 0; i < n * n; i++) zt[i] = (GLfloat)(0.1 + 0.15 * l);
        g->TexImage2D(GL_TEXTURE_2D, l, GL_DEPTH_COMPONENT, n, n, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zt);
    }
    gls_expect_error(e, GL_NO_ERROR, "six depth levels");
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    gls_clear_to(e, 0, 0, 0, 0);
    /* level l: a quad of 32 >> l pixels over the whole texture (lambda l) */
    for (l = 0, x = 1; l < 6; l++) {
        int n = 32 >> l, y = l < 2 ? 1 : 18;
        if (l == 2) x = 34;
        gls_tquad(e, x, y, x + n, y + n, 0, 0, 1, 1);
        for (j = 0; j < n; j++)
            for (i = 0; i < n; i++) m_px(e, x + i, y + j, GL_LUMINANCE, GL_REPLACE, white, NULL, 0.1 + 0.15 * l, 2);
        x += n + 1;
    }
    gls_check(e, "levels 0 to 5 of a depth chain under GL_NEAREST_MIPMAP_NEAREST");
    /* a colour level among them: incomplete (3.8.10), the fragment's colour */
    memset(ub, 255, 16 * 16 * 4);
    g->TexImage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, ub);
    gls_clear_to(e, 0, 0, 0, 0);
    g->Color4ub(64, 128, 192, 255);
    gls_tquad(e, 1, 1, 33, 33, 0, 0, 1, 1);
    {
        const double c[4] = { 64 / 255.0, 128 / 255.0, 192 / 255.0, 1 };
        for (j = 0; j < 32; j++)
            for (i = 0; i < 32; i++) gls_m_set(e, 1 + i, 1 + j, c, 1);
    }
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "a GL_RGBA8 level 1 in a depth chain: incomplete, the unit off");
    g->Color4ub(255, 255, 255, 255);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ depthtex/level, proxy, getteximage */

static GLint lvparam(struct gls *e, GLenum target, int l, GLenum pname)
{
    GLint v = -7;
    e->gl.GetTexLevelParameteriv(target, l, pname, &v);
    return v;
}

static void s_level(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLint internal[4] = { GL_DEPTH_COMPONENT, GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT24,
                                       GL_DEPTH_COMPONENT32 };
    static const char *const iname[4] = { "GL_DEPTH_COMPONENT", "GL_DEPTH_COMPONENT16", "GL_DEPTH_COMPONENT24",
                                          "GL_DEPTH_COMPONENT32" };
    GLuint name = 1811;
    int k;
    if (!dt_given(e)) return;
    g->BindTexture(GL_TEXTURE_2D, name);
    for (k = 0; k < 4; k++) {
        GLint d, w, h, in, r, l, a, i;
        g->TexImage2D(GL_TEXTURE_2D, 0, internal[k], 8, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
        d = lvparam(e, GL_TEXTURE_2D, 0, GL_TEXTURE_DEPTH_SIZE);
        w = lvparam(e, GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH);
        h = lvparam(e, GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT);
        in = lvparam(e, GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT);
        r = lvparam(e, GL_TEXTURE_2D, 0, GL_TEXTURE_RED_SIZE);
        l = lvparam(e, GL_TEXTURE_2D, 0, GL_TEXTURE_LUMINANCE_SIZE);
        a = lvparam(e, GL_TEXTURE_2D, 0, GL_TEXTURE_ALPHA_SIZE);
        i = lvparam(e, GL_TEXTURE_2D, 0, GL_TEXTURE_INTENSITY_SIZE);
        gls_say(e, err(e) == GL_NO_ERROR && d > 0 && w == 8 && h == 4 && in == internal[k] && !r && !l && !a && !i,
                iname[k], "depth size %d (the stored resolution), 8x4, the internal format as given (%x), colour sizes "
                "%d %d %d %d", (int)d, (unsigned)in, (int)r, (int)l, (int)a, (int)i);
    }
    g->TexImage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 4, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gls_say(e, lvparam(e, GL_TEXTURE_2D, 1, GL_TEXTURE_DEPTH_SIZE) == 0 && err(e) == GL_NO_ERROR, "GL_RGBA8 level",
            "GL_TEXTURE_DEPTH_SIZE 0 for a colour level");
    gls_say(e, lvparam(e, GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED) == GL_FALSE && err(e) == GL_NO_ERROR,
            "GL_TEXTURE_COMPRESSED", "false for a depth level");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

static void s_proxy(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint w;
    if (!dt_given(e)) return;
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 64, 32, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    w = lvparam(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH);
    gls_say(e, err(e) == GL_NO_ERROR && w == 64 && lvparam(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_DEPTH_SIZE) > 0 &&
                   lvparam(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT) == GL_DEPTH_COMPONENT24,
            "GL_PROXY_TEXTURE_2D", "a 64x32 GL_DEPTH_COMPONENT24 level recorded with its depth size: width %d", (int)w);
    g->TexImage1D(GL_PROXY_TEXTURE_1D, 0, GL_DEPTH_COMPONENT, 32, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, NULL);
    gls_say(e, err(e) == GL_NO_ERROR && lvparam(e, GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_WIDTH) == 32 &&
                   lvparam(e, GL_PROXY_TEXTURE_1D, 0, GL_TEXTURE_DEPTH_SIZE) > 0,
            "GL_PROXY_TEXTURE_1D", "a 32-texel depth level recorded");
    g->TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 1 << 20, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    gls_say(e, err(e) == GL_NO_ERROR && lvparam(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) == 0 &&
                   lvparam(e, GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_DEPTH_SIZE) == 0,
            "GL_PROXY_TEXTURE_2D", "a level too large zeroed, its depth size too");
    if (has_cube(e)) {
        g->TexImage2D(GL_PROXY_TEXTURE_CUBE_MAP, 0, GL_DEPTH_COMPONENT, 8, 8, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
        gls_expect_error(e, GL_INVALID_OPERATION, "GL_PROXY_TEXTURE_CUBE_MAP of GL_DEPTH_COMPONENT (3.8.1)");
    }
    if (has_3d(e)) {
        g->TexImage3D(GL_PROXY_TEXTURE_3D, 0, GL_DEPTH_COMPONENT, 4, 4, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
        gls_expect_error(e, GL_INVALID_OPERATION, "GL_PROXY_TEXTURE_3D of GL_DEPTH_COMPONENT (3.8.1)");
    }
    err(e);
}

static void s_getteximage(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat zo[20 * 10];
    static unsigned short us[16 * 8];
    GLuint name = 1812;
    int i, x, y, kept = 1, bad = 0, off = 0;
    if (!dt_given(e)) return;
    touched = 1;
    for (i = 0; i < 16 * 8; i++) zt[i] = zpat(i % 16, i / 16, 4);
    dtex(e, name, 16, 8, zt);
    /* GL_ARB_depth_texture's 6.1.4: the depths under the pack state (a row
     * length, skips, alignment 1) */
    g->PixelStorei(GL_PACK_ALIGNMENT, 1);
    g->PixelStorei(GL_PACK_ROW_LENGTH, 20);
    g->PixelStorei(GL_PACK_SKIP_PIXELS, 2);
    g->PixelStorei(GL_PACK_SKIP_ROWS, 1);
    for (i = 0; i < 20 * 10; i++) zo[i] = -9.0f;
    g->GetTexImage(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zo);
    g->PixelStorei(GL_PACK_ROW_LENGTH, 0);
    g->PixelStorei(GL_PACK_SKIP_PIXELS, 0);
    g->PixelStorei(GL_PACK_SKIP_ROWS, 0);
    gls_expect_error(e, GL_NO_ERROR, "glGetTexImage(GL_DEPTH_COMPONENT, GL_FLOAT) of a depth level");
    for (y = 0; y < 10; y++)
        for (x = 0; x < 20; x++) {
            int in = x >= 2 && x < 18 && y >= 1 && y < 9;
            double want = in ? zt[(y - 1) * 16 + x - 2] : -9.0, got = zo[y * 20 + x];
            if (!in && got != want) off++;
            if (in && (got < want - 1.0 / 32768 || got > want + 1.0 / 32768)) bad++;
        }
    gls_say(e, bad == 0 && off == 0, "glGetTexImage(GL_DEPTH_COMPONENT, GL_FLOAT)", "the depths given, within 2^-15 "
            "(the stored resolution), at the pack state's row length and skips: %d wrong, %d written outside", bad,
            off);
    for (y = 0, bad = 0; y < 8; y++)
        for (x = 0; x < 16; x++) bad += ubits(zo[(y + 1) * 20 + x + 2]) != ubits(zt[y * 16 + x]);
    gls_say(e, bad == 0, "glGetTexImage(GL_DEPTH_COMPONENT, GL_FLOAT) bits", "the floats given, bit for bit (32-bit "
            "float storage, the plan's D7): %d differ", bad);
    g->GetTexImage(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, us);
    gls_expect_error(e, GL_NO_ERROR, "glGetTexImage(GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT)");
    for (i = 0, bad = 0; i < 16 * 8; i++) {
        double want = zt[i] * 65535.0;
        if (us[i] < want - 1.5 || us[i] > want + 1.5) bad++;
    }
    gls_say(e, bad == 0, "glGetTexImage(GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT)", "each depth d as d (2^16 - 1) "
            "(table 4.7), within one: %d wrong", bad);
    /* no pixel transfer (6.1.4): GL_DEPTH_SCALE and _BIAS change nothing */
    g->PixelTransferf(GL_DEPTH_SCALE, 0.5f);
    g->PixelTransferf(GL_DEPTH_BIAS, 0.25f);
    g->GetTexImage(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, us);
    g->PixelTransferf(GL_DEPTH_SCALE, 1.0f);
    g->PixelTransferf(GL_DEPTH_BIAS, 0.0f);
    for (i = 0, bad = 0; i < 16 * 8; i++) {
        double want = zt[i] * 65535.0;
        if (us[i] < want - 1.5 || us[i] > want + 1.5) bad++;
    }
    gls_say(e, bad == 0 && err(e) == GL_NO_ERROR, "glGetTexImage under GL_DEPTH_SCALE 0.5, GL_DEPTH_BIAS 0.25",
            "no pixel transfer (6.1.4): the depths as without: %d wrong", bad);
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    /* a copy read back: glReadPixels' depths */
    if (e->dbits) {
        paint_z(e, 2);
        read_z(e, 21, 13, 16, 8, zr);
        g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 21, 13, 16, 8);
        for (i = 0; i < 16 * 8; i++) zo[i] = -9.0f;
        g->GetTexImage(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zo);
        gls_expect_error(e, GL_NO_ERROR, "glCopyTexSubImage2D, then glGetTexImage(GL_DEPTH_COMPONENT)");
        for (i = 0, bad = 0; i < 16 * 8; i++) bad += ubits(zo[i]) != ubits(zr[i]);
        gls_say(e, bad == 0, "glGetTexImage of a copy", "the copied depths read back are glReadPixels' floats, bit for "
                "bit: %d differ", bad);
    }
    /* the refusals: nothing written */
    memset(ub, 0x5a, 8 * 4 * 4);
    g->GetTexImage(GL_TEXTURE_2D, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, ub);
    gls_expect_error(e, GL_INVALID_OPERATION, "glGetTexImage(GL_LUMINANCE) of a depth level");
    g->GetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, ub);
    gls_expect_error(e, GL_INVALID_OPERATION, "glGetTexImage(GL_RGBA) of a depth level");
    /* (GL_STENCIL_INDEX and GL_COLOR_INDEX, GL_INVALID_ENUM, are
     * test_gl_teximage's: on a depth texture they crash llvmpipe, gl-ref) */
    g->TexImage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 8, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, ub + 256);
    g->GetTexImage(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT, GL_FLOAT, ub);
    gls_expect_error(e, GL_INVALID_OPERATION, "glGetTexImage(GL_DEPTH_COMPONENT) of a colour level");
    for (i = 0; i < 8 * 4 * 4; i++) kept &= ub[i] == 0x5a;
    gls_say(e, kept, "glGetTexImage", "nothing written by the refused calls");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ depthtex/errors */

static void s_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1813;
    GLint w;
    if (!dt_given(e)) return;
    for (w = 0; w < 64; w++) zt[w] = 0.5f;
    g->BindTexture(GL_TEXTURE_2D, name);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, ub);
    gls_expect_error(e, GL_INVALID_OPERATION, "glTexImage2D: GL_DEPTH_COMPONENT internal format, GL_RGBA data (3.8.1)");
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT16, 4, 4, 0, GL_LUMINANCE, GL_FLOAT, zt);
    gls_expect_error(e, GL_INVALID_OPERATION, "glTexImage2D: GL_DEPTH_COMPONENT16, GL_LUMINANCE data");
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE8, 4, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zt);
    gls_expect_error(e, GL_INVALID_OPERATION, "glTexImage2D: GL_LUMINANCE8, GL_DEPTH_COMPONENT data");
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_DEPTH_COMPONENT, GL_BITMAP, ub);
    gls_expect_error(e, GL_INVALID_ENUM, "glTexImage2D: GL_DEPTH_COMPONENT as GL_BITMAP");
    if (e->core >= 12) {
        g->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT_5_6_5, ub);
        gls_expect_error(e, GL_INVALID_OPERATION, "glTexImage2D: GL_DEPTH_COMPONENT as GL_UNSIGNED_SHORT_5_6_5");
    }
    w = lvparam(e, GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH);
    gls_say(e, w == 0, "the refused images", "level 0 not defined by them: width %d", (int)w);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zt);
    g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2, 2, GL_LUMINANCE, GL_FLOAT, zt);
    gls_expect_error(e, GL_INVALID_OPERATION, "glTexSubImage2D: GL_LUMINANCE data into a depth level (3.8.2)");
    g->TexImage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, ub);
    g->TexSubImage2D(GL_TEXTURE_2D, 1, 0, 0, 2, 2, GL_DEPTH_COMPONENT, GL_FLOAT, zt);
    gls_expect_error(e, GL_INVALID_OPERATION, "glTexSubImage2D: GL_DEPTH_COMPONENT data into a colour level");
    if (has_cube(e)) {
        g->BindTexture(GL_TEXTURE_CUBE_MAP, name + 1);
        g->TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zt);
        gls_expect_error(e, GL_INVALID_OPERATION, "glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X, GL_DEPTH_COMPONENT) (3.8.1)");
        if (e->dbits) {
            g->CopyTexImage2D(GL_TEXTURE_CUBE_MAP_NEGATIVE_Z, 0, GL_DEPTH_COMPONENT24, 0, 0, 4, 4, 0);
            gls_expect_error(e, GL_INVALID_OPERATION, "glCopyTexImage2D(GL_TEXTURE_CUBE_MAP_NEGATIVE_Z, "
                             "GL_DEPTH_COMPONENT24)");
        }
        g->BindTexture(GL_TEXTURE_CUBE_MAP, 0);
        name++;
        g->DeleteTextures(1, &name);
        name--;
    }
    if (has_3d(e)) {
        g->BindTexture(GL_TEXTURE_3D, name + 2);
        g->TexImage3D(GL_TEXTURE_3D, 0, GL_DEPTH_COMPONENT32, 2, 2, 2, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zt);
        gls_expect_error(e, GL_INVALID_OPERATION, "glTexImage3D(GL_DEPTH_COMPONENT32) (3.8.1)");
        g->BindTexture(GL_TEXTURE_3D, 0);
        name += 2;
        g->DeleteTextures(1, &name);
        name -= 2;
    }
    if (!e->dbits) {
        g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 0, 0, 4, 4, 0);
        gls_expect_error(e, GL_INVALID_OPERATION, "glCopyTexImage2D(GL_DEPTH_COMPONENT) without a depth buffer (3.8.2)");
        g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 2, 2);
        gls_expect_error(e, GL_INVALID_OPERATION, "glCopyTexSubImage2D into a depth level without a depth buffer");
    }
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ depthtex/attrib, list */

static GLint tparam(struct gls *e, GLenum target, GLenum pname)
{
    GLint v = -7;
    e->gl.GetTexParameteriv(target, pname, &v);
    return v;
}

static void s_attrib(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1814;
    int sh;
    GLint m, c, f;
    if (!dt_given(e)) return;
    sh = sh_given(e);
    g->BindTexture(GL_TEXTURE_2D, name);
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_INTENSITY);
    if (sh) g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_GEQUAL);
    g->PushAttrib(GL_TEXTURE_BIT);
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_ALPHA);
    if (sh) {
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    }
    g->PopAttrib();
    m = tparam(e, GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE);
    c = sh ? tparam(e, GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE) : GL_NONE;
    f = sh ? tparam(e, GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC) : GL_GEQUAL;
    gls_say(e, err(e) == GL_NO_ERROR && m == GL_INTENSITY && c == GL_NONE && f == GL_GEQUAL, "GL_TEXTURE_BIT",
            "the bound texture's depth mode%s back: %x, %x, %x", sh ? ", compare mode and function" : "", (unsigned)m,
            (unsigned)c, (unsigned)f);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

static void s_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1815, list;
    GLint m;
    int i;
    if (!dt_given(e)) return;
    g->BindTexture(GL_TEXTURE_2D, name);
    params(e, GL_TEXTURE_2D, GL_NEAREST);
    list = g->GenLists(3);
    g->NewList(list, GL_COMPILE);
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_ALPHA);
    g->EndList();
    m = tparam(e, GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE);
    gls_say(e, err(e) == GL_NO_ERROR && m == GL_LUMINANCE, "glNewList(GL_COMPILE)",
            "glTexParameteri(GL_DEPTH_TEXTURE_MODE) compiled, not executed: %x", (unsigned)m);
    g->CallList(list);
    m = tparam(e, GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE);
    gls_say(e, err(e) == GL_NO_ERROR && m == GL_ALPHA, "glCallList", "then executed: %x", (unsigned)m);
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE);
    /* a depth image in a list: the list keeps its own copy */
    for (i = 0; i < 16 * 8; i++) zt[i] = zpat(i % 16, i / 16, 3);
    g->NewList(list + 1, GL_COMPILE);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 16, 8, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zt);
    g->EndList();
    memcpy(zr, zt, 16 * 8 * sizeof zt[0]);
    for (i = 0; i < 16 * 8; i++) zt[i] = 0.0f;
    g->CallList(list + 1);
    gls_expect_error(e, GL_NO_ERROR, "glTexImage2D(GL_DEPTH_COMPONENT) from a list");
    gls_clear_to(e, 0, 0, 0, 0);
    draw_sampled(e, 1, 1, 16, 8);
    m_sampled(e, 1, 1, 16, 8, zr);
    if (e->dbits) {
        /* a copy in a list takes the depth buffer of its call */
        g->NewList(list + 2, GL_COMPILE);
        g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 20, 12, 16, 8);
        g->EndList();
        paint_z(e, 1);
        read_z(e, 20, 12, 16, 8, zb);
        g->CallList(list + 2);
        gls_expect_error(e, GL_NO_ERROR, "glCopyTexSubImage2D from a list");
        draw_sampled(e, 20, 1, 16, 8);
        m_sampled(e, 20, 1, 16, 8, zb);
    }
    gls_check(e, "a depth image compiled into a list, and a copy from the depth buffer when the list is called");
    g->DeleteLists(list, 3);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    gls_clear_to(e, 0, 0, 0, 0);
    err(e);
}

/* ------------------------------------------------------------ shadow/state */

static void s_sh_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum others[6] = { GL_NEVER, GL_LESS, GL_EQUAL, GL_GREATER, GL_NOTEQUAL, GL_ALWAYS };
    GLenum targets[4];
    GLuint names[4] = { 1821, 1822, 1823, 1824 };
    int nt = 0, i, k, bad = 0, refused = 0;
    GLint v;
    if (!sh_given(e)) return;
    targets[nt++] = GL_TEXTURE_1D;
    targets[nt++] = GL_TEXTURE_2D;
    if (has_3d(e)) targets[nt++] = GL_TEXTURE_3D;
    if (has_cube(e)) targets[nt++] = GL_TEXTURE_CUBE_MAP;
    for (i = 0; i < nt; i++) {
        GLenum t = targets[i];
        GLfloat f = -1.0f;
        g->BindTexture(t, names[i]);
        bad += tparam(e, t, GL_TEXTURE_COMPARE_MODE) != GL_NONE;                      /* table 6.15 */
        bad += tparam(e, t, GL_TEXTURE_COMPARE_FUNC) != GL_LEQUAL;
        g->TexParameteri(t, GL_TEXTURE_COMPARE_MODE_ARB, GL_COMPARE_R_TO_TEXTURE_ARB);
        bad += tparam(e, t, GL_TEXTURE_COMPARE_MODE) != GL_COMPARE_R_TO_TEXTURE;
        g->TexParameterf(t, GL_TEXTURE_COMPARE_FUNC, (GLfloat)GL_GEQUAL);
        g->GetTexParameterfv(t, GL_TEXTURE_COMPARE_FUNC_ARB, &f);
        bad += f != (GLfloat)GL_GEQUAL;
        bad += err(e) != GL_NO_ERROR;
        g->TexParameteri(t, GL_TEXTURE_COMPARE_MODE, GL_LEQUAL);
        bad += err(e) != GL_INVALID_ENUM;
        bad += tparam(e, t, GL_TEXTURE_COMPARE_MODE) != GL_COMPARE_R_TO_TEXTURE;
        g->TexParameteri(t, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        g->TexParameteri(t, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        bad += tparam(e, t, GL_TEXTURE_COMPARE_MODE) != GL_NONE || tparam(e, t, GL_TEXTURE_COMPARE_FUNC) != GL_LEQUAL;
        g->BindTexture(t, 0);
        g->DeleteTextures(1, &names[i]);
    }
    bad += err(e) != GL_NO_ERROR;
    gls_say(e, bad == 0, "GL_TEXTURE_COMPARE_MODE, _FUNC", "GL_NONE and GL_LEQUAL on every target, set and answered "
            "through the ARB names too, a function as the mode refused: %d wrong", bad);
    /* 1.4's two functions (table 3.19; the plan's D8): the six others refused, the function kept */
    g->BindTexture(GL_TEXTURE_2D, names[0]);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_GEQUAL);
    for (k = 0; k < 6; k++) {
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, (GLint)others[k]);
        refused += err(e) == GL_INVALID_ENUM;
    }
    v = tparam(e, GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC);
    gls_say(e, refused == 6 && v == GL_GEQUAL, "GL_TEXTURE_COMPARE_FUNC", "the six functions beyond 1.4's GL_LEQUAL "
            "and GL_GEQUAL refused (%d of 6), the function kept: %x", refused, (unsigned)v);
    g->Begin(GL_POINTS);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glTexParameteri(GL_TEXTURE_COMPARE_MODE) inside glBegin");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &names[0]);
    err(e);
}

/* ------------------------------------------------------------ shadow/compare */

static void s_compare(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum modes[3] = { GL_LUMINANCE, GL_INTENSITY, GL_ALPHA };
    const double f[4] = { 128 / 255.0, 192 / 255.0, 64 / 255.0, 160 / 255.0 };
    GLuint name = 1825;
    int m, v, i, j, k;
    if (!sh_given(e)) return;
    /* a ramp: depth (i + 0.5) / 16 + j / 1024 */
    for (j = 0; j < 8; j++)
        for (i = 0; i < 16; i++) zt[j * 16 + i] = (GLfloat)((i + 0.5) / 16.0 + j / 1024.0);
    dtex(e, name, 16, 8, zt);
    g->Enable(GL_TEXTURE_2D);
    gls_clear_to(e, 0, 0, 0, 0);
    g->Color4ub(128, 192, 64, 160);
    for (k = 0; k < 2; k++) {
        GLenum func = k ? GL_GEQUAL : GL_LEQUAL;
        compare(e, func);
        for (m = 0; m < 3; m++) {
            g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, (GLint)modes[m]);
            for (v = 0; v < 2; v++) {
                GLenum env = v ? GL_MODULATE : GL_REPLACE;
                int x0 = (k * 2 + v) * 16, y0 = m * 9 + 1;
                double r = 0.4 + 0.1 * m;
                if (x0 + 16 > e->w) continue;
                g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)env);
                rquad(e, x0, y0, x0 + 16, y0 + 8, 0, 0, 1, 1, r);
                for (j = 0; j < 8; j++)
                    for (i = 0; i < 16; i++) m_px(e, x0 + i, y0 + j, modes[m], env, f, NULL, cmp(func, r, zt[j * 16 + i]), 1);
            }
        }
    }
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "a ramp against r 0.4, 0.5, 0.6 (rows: luminance, intensity, alpha): GL_LEQUAL and GL_GEQUAL "
                 "(columns), each under GL_REPLACE and GL_MODULATE: 1 where r <= d (r >= d), else 0 (3.8.14)");
    /* the exact boundary at every texel */
    gls_clear_to(e, 0, 0, 0, 0);
    exact_draw(e, 16, 8, 0, 0, zt, 1);
    gls_check(e, "the exact boundary at each of 128 texels: GL_LEQUAL passes at r = d and fails at the float above, "
                 "GL_GEQUAL at d and the float below");
    g->Color4ub(255, 255, 255, 255);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ shadow/linear */

static void s_linear(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1826;
    int i, j, k, mono = 0;
    if (!sh_given(e)) return;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 8; i++) zt[j * 8 + i] = (GLfloat)((i + 1) / 9.0 + j / 64.0);
    dtex(e, name, 8, 4, zt);
    params(e, GL_TEXTURE_2D, GL_LINEAR);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    gls_clear_to(e, 0, 0, 0, 0);
    /* 8 x 4 texels over 48 x 12 pixels (6 and 3 a texel), r 0.45 and 0.6: each pixel the four nearest texels
     * compared, weighed by the bilinear weights */
    for (k = 0; k < 2; k++) {
        GLenum func = k ? GL_GEQUAL : GL_LEQUAL;
        double r = k ? 0.6 : 0.45;
        int y0 = 1 + k * 14;
        compare(e, func);
        rquad(e, 1, y0, 49, y0 + 12, 0, 0, 1, 1, r);
        for (j = 0; j < 12; j++)
            for (i = 0; i < 48; i++) {
                double u = (i + 0.5) / 48.0 * 8 - 0.5, v = (j + 0.5) / 12.0 * 4 - 0.5, a, b, s = 0;
                int i0 = u < 0 ? -1 : (int)u, j0 = v < 0 ? -1 : (int)v, di, dj;
                a = u - i0;
                b = v - j0;
                for (dj = 0; dj < 2; dj++)
                    for (di = 0; di < 2; di++) {
                        int x = i0 + di < 0 ? 0 : i0 + di > 7 ? 7 : i0 + di, y = j0 + dj < 0 ? 0 : j0 + dj > 3 ? 3 : j0 + dj;
                        s += (di ? a : 1 - a) * (dj ? b : 1 - b) * cmp(func, r, zt[y * 8 + x]);
                    }
                m_px(e, 1 + i, y0 + j, GL_LUMINANCE, GL_REPLACE, white, NULL, s, 3);
            }
    }
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "GL_LINEAR: the four texels compared and weighed (within a 4-bit step: the card's 8-bit weights)");
    /* in [0, 1] and monotone along the ramp (s up: more texels at or above r under GL_LEQUAL) */
    gls_read_all(e);
    for (j = 0; j < 12; j++)
        for (i = 1; i < 48; i++) {
            int a = gls_got[((1 + j) * e->w + i) * 4], b = gls_got[((1 + j) * e->w + 1 + i) * 4];
            int c = gls_got[((15 + j) * e->w + i) * 4], d = gls_got[((15 + j) * e->w + 1 + i) * 4];
            if (b < a) mono++;
            if (d > c) mono++;
        }
    gls_say(e, mono == 0, "GL_LINEAR", "monotone along the ramp, rising under GL_LEQUAL and falling under "
            "GL_GEQUAL: %d steps the wrong way", mono);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ shadow/projected */

/* the floor's texture coordinates at window (x, y): GL_EYE_LINEAR of the
 * eye coordinates (x, y, 0, 1) through the texture matrix below */
static void proj_coord(double x, double y, double *sp, double *tp, double *rq)
{
    double s = x / 40.0 - 0.1, t = y / 36.0 - 1.0 / 12.0, q = x / 80.0 + y / 160.0 + 0.95, r = x / 160.0 + 0.475;
    *sp = s / q;
    *tp = t / q;
    *rq = r / q;
}

static void s_projected(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    /* column-major: s = x/40 - 0.1, t = y/36 - 1/12, r = x/160 + 0.475, q = x/80 + y/160 + 0.95 */
    static const GLfloat mtx[16] = { 1.0f / 40, 0, 1.0f / 160, 1.0f / 80,  0, 1.0f / 36, 0, 1.0f / 160,
                                     0, 0, 0, 0,  -0.1f, -1.0f / 12, 0.475f, 0.95f };
    static const GLfloat ps[4] = { 1, 0, 0, 0 }, pt[4] = { 0, 1, 0, 0 }, pr[4] = { 0, 0, 1, 0 }, pq[4] = { 0, 0, 0, 1 };
    GLuint name = 1827;
    int pass, x, y, k;
    if (!sh_given(e)) return;
    if (!e->dbits) {
        gls_note(e, "no depth buffer");
        return;
    }
    if (e->w < 60 || e->h < 44) {
        gls_note(e, "the drawable is smaller than 60 x 44");
        return;
    }
    /* the light's view: the floor at 0.7, an occluder at 0.3 */
    gls_zs_projection(e);
    gls_zs_clear(e, 0, 0, e->w, e->h, 1.0, 0, GL_DEPTH_BUFFER_BIT);
    g->Enable(GL_DEPTH_TEST);
    g->DepthFunc(GL_ALWAYS);
    gls_zquad(e, 2, 2, 34, 34, 0.7, 0.7);
    gls_zquad(e, 10, 12, 22, 26, 0.3, 0.3);
    gls_zquad(e, 24, 4, 30, 9, 0.55, 0.35);
    g->Disable(GL_DEPTH_TEST);
    g->DepthFunc(GL_LESS);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
    g->MatrixMode(GL_MODELVIEW);
    read_z(e, 2, 2, 32, 32, zt);
    g->BindTexture(GL_TEXTURE_2D, name);
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 2, 2, 32, 32, 0);
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage2D of the light's depths");
    params(e, GL_TEXTURE_2D, GL_NEAREST);
    /* the floor from the eye: generated (s, t, r, q), the projective texture matrix */
    for (k = 0; k < 4; k++) {
        static const GLenum coord[4] = { GL_S, GL_T, GL_R, GL_Q };
        g->TexGeni(coord[k], GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
        g->TexGenfv(coord[k], GL_EYE_PLANE, k == 0 ? ps : k == 1 ? pt : k == 2 ? pr : pq);
        g->Enable(GL_TEXTURE_GEN_S + (GLenum)k);
    }
    g->MatrixMode(GL_TEXTURE);
    g->LoadMatrixf(mtx);
    g->MatrixMode(GL_MODELVIEW);
    g->Enable(GL_TEXTURE_2D);
    for (pass = 0; pass < 3; pass++) {
        /* 0: GL_LEQUAL, luminance, GL_REPLACE; 1: GL_GEQUAL; 2: Paul's
         * Projects' tutorial: intensity, GL_MODULATE, alpha test GL_GEQUAL 0.99 */
        GLenum func = pass == 1 ? GL_GEQUAL : GL_LEQUAL;
        const double fc[4] = { 1, 1, 1, 1 }, bg[4] = { 32 / 255.0, 0, 0, 1 };
        compare(e, func);
        g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, pass == 2 ? GL_INTENSITY : GL_LUMINANCE);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, pass == 2 ? GL_MODULATE : GL_REPLACE);
        if (pass == 2) {
            g->AlphaFunc(GL_GEQUAL, 0.99f);
            g->Enable(GL_ALPHA_TEST);
        }
        gls_clear_to(e, 32, 0, 0, 255);
        g->Color4ub(255, 255, 255, 255);
        g->Begin(GL_QUADS);
        g->Vertex2f(0, 0);
        g->Vertex2f((GLfloat)e->w, 0);
        g->Vertex2f((GLfloat)e->w, (GLfloat)e->h);
        g->Vertex2f(0, (GLfloat)e->h);
        g->End();
        g->Disable(GL_ALPHA_TEST);
        /* the model: each pixel's corners and centre at their texels; a
         * pixel whose texels give different results is not judged */
        for (y = 0; y < e->h; y++)
            for (x = 0; x < e->w; x++) {
                double res = -1;
                int c, mixed = 0;
                for (c = 0; c < 5; c++) {
                    double px = c == 4 ? x + 0.5 : x + (c & 1), py = c == 4 ? y + 0.5 : y + (c >> 1), sp, tp, rq, v;
                    int i, j;
                    proj_coord(px, py, &sp, &tp, &rq);
                    i = sp < 0 ? 0 : sp >= 1 ? 31 : (int)(sp * 32);
                    j = tp < 0 ? 0 : tp >= 1 ? 31 : (int)(tp * 32);
                    v = cmp(func, rq, zt[j * 32 + i]);
                    if (rq - zt[j * 32 + i] < 1e-4 && zt[j * 32 + i] - rq < 1e-4) mixed = 1;
                    if (res >= 0 && v != res) mixed = 1;
                    res = v;
                }
                if (mixed) {
                    gls_m_dc(e, x, y);
                    continue;
                }
                if (pass < 2) m_px(e, x, y, GL_LUMINANCE, GL_REPLACE, fc, NULL, res, 1);
                else if (res > 0.5) gls_m_set(e, x, y, fc, 1);
                else gls_m_set(e, x, y, bg, 1);
            }
        gls_check(e, pass == 0 ? "the floor through GL_EYE_LINEAR s, t, r, q and a projective texture matrix: lit "
                                 "where r / q <= the light's depth (GL_LEQUAL), the occluder's shadow"
                   : pass == 1 ? "the same under GL_GEQUAL: the shadow lit, the rest dark"
                               : "Paul's Projects' tutorial: GL_INTENSITY, GL_MODULATE, alpha test GL_GEQUAL 0.99: the "
                                 "shadowed fragments discarded");
    }
    g->Disable(GL_TEXTURE_2D);
    for (k = 0; k < 4; k++) g->Disable(GL_TEXTURE_GEN_S + (GLenum)k);
    g->MatrixMode(GL_TEXTURE);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    g->AlphaFunc(GL_ALWAYS, 0.0f);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    gls_clear_to(e, 0, 0, 0, 0);
    err(e);
}

/* ------------------------------------------------------------ shadow/clamp-r */

static void s_clamp_r(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { double d, r; GLenum func; } cs[8] = {
        { 1.0, 1.5, GL_LEQUAL }, { 1.0, 100.0, GL_LEQUAL }, { 0.9, 1.5, GL_LEQUAL }, { 0.0, -0.5, GL_GEQUAL },
        { 0.0, -8.0, GL_GEQUAL }, { 0.25, -0.5, GL_GEQUAL }, { 0.25, -0.5, GL_LEQUAL }, { 0.75, 2.0, GL_GEQUAL },
    };
    GLuint name = 1828;
    int k, i, j;
    if (!sh_given(e)) return;
    g->BindTexture(GL_TEXTURE_2D, name);
    params(e, GL_TEXTURE_2D, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    gls_clear_to(e, 0, 0, 0, 0);
    for (k = 0; k < 8; k++) {
        GLfloat z[4];
        int x0 = (k % 4) * 8 + 1, y0 = (k / 4) * 8 + 1;
        z[0] = z[1] = z[2] = z[3] = (GLfloat)cs[k].d;
        g->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 2, 2, 0, GL_DEPTH_COMPONENT, GL_FLOAT, z);
        compare(e, cs[k].func);
        g->Enable(GL_TEXTURE_2D);
        rquad(e, x0, y0, x0 + 6, y0 + 6, 0, 0, 1, 1, cs[k].r);
        g->Disable(GL_TEXTURE_2D);
        for (j = 0; j < 6; j++)
            for (i = 0; i < 6; i++)
                m_px(e, x0 + i, y0 + j, GL_LUMINANCE, GL_REPLACE, white, NULL, cmp(cs[k].func, cs[k].r, cs[k].d), 1);
    }
    gls_check(e, "r beyond [0, 1] clamped before the compare (3.8.14): 1.5 and 100 <= 1, 1.5 > 0.9, -0.5 and -8 >= 0, "
                 "-0.5 < 0.25, 2 >= 0.75");
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ shadow/border */

static void s_border(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum modes[3] = { GL_LUMINANCE, GL_INTENSITY, GL_ALPHA };
    static const GLfloat bc[4] = { 0.6f, 0.1f, 0.95f, 0.2f };      /* R the border depth; G, B, A not */
    const double f[4] = { 128 / 255.0, 192 / 255.0, 64 / 255.0, 160 / 255.0 };
    GLuint name = 1829;
    int m, k, i, j;
    if (!sh_given(e)) return;
    if (!has_border(e)) {
        gls_note(e, "not offered: GL_CLAMP_TO_BORDER");
        return;
    }
    for (i = 0; i < 16; i++) zt[i] = (GLfloat)((i + 0.5) / 16.0);
    dtex(e, name, 16, 1, zt);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    g->TexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, bc);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    gls_clear_to(e, 0, 0, 0, 0);
    g->Color4ub(128, 192, 64, 160);
    /* s from -0.5 to 1.5 over 32 pixels: texel i - 8 at pixel i's centre, the border outside */
    for (k = 0; k < 2; k++)
        for (m = 0; m < 3; m++) {
            GLenum filt = k ? GL_LINEAR : GL_NEAREST;
            int y0 = 1 + (k * 3 + m) * 4;
            double r = 0.55;
            g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)filt);
            g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)filt);
            g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, (GLint)modes[m]);
            compare(e, m == 1 ? GL_GEQUAL : GL_LEQUAL);
            rquad(e, 1, y0, 33, y0 + 3, -0.5, 0, 1.5, 1, r);
            for (j = 0; j < 3; j++)
                for (i = 0; i < 32; i++) {
                    int ti = i - 8;
                    double d = ti < 0 || ti > 15 ? bc[0] : zt[ti];
                    m_px(e, 1 + i, y0 + j, modes[m], GL_MODULATE, f, NULL, cmp(m == 1 ? GL_GEQUAL : GL_LEQUAL, r, d), 1);
                }
        }
    /* without the compare: the border depth sampled (luminance) */
    compare(e, 0);
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    rquad(e, 1, 26, 33, 29, -0.5, 0, 1.5, 1, 0.5);
    for (j = 0; j < 3; j++)
        for (i = 0; i < 32; i++) {
            int ti = i - 8;
            m_px(e, 1 + i, 26 + j, GL_LUMINANCE, GL_MODULATE, f, NULL, ti < 0 || ti > 15 ? bc[0] : zt[ti], 2);
        }
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "GL_CLAMP_TO_BORDER: the border colour's R the border depth (3.8.7), compared as a texel under "
                 "GL_NEAREST and GL_LINEAR in each mode, and sampled without the compare");
    g->Color4ub(255, 255, 255, 255);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ shadow/non-depth, unit1 */

static void s_non_depth(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1830;
    int i, j;
    if (!sh_given(e)) return;
    for (i = 0; i < 8 * 8 * 4; i++) ub[i] = (unsigned char)(i * 37 + 11);
    for (i = 0; i < 8 * 8; i++) ub[i * 4 + 3] = 255;
    g->BindTexture(GL_TEXTURE_2D, name);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, ub);
    params(e, GL_TEXTURE_2D, GL_NEAREST);
    compare(e, GL_LEQUAL);
    g->TexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_ALPHA);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    gls_clear_to(e, 0, 0, 0, 0);
    rquad(e, 2, 2, 10, 10, 0, 0, 1, 1, 2.0);
    rquad(e, 12, 2, 20, 10, 0, 0, 1, 1, -1.0);
    g->Disable(GL_TEXTURE_2D);
    for (j = 0; j < 8; j++)
        for (i = 0; i < 8; i++) {
            double c[4];
            int k;
            for (k = 0; k < 4; k++) c[k] = ub[(j * 8 + i) * 4 + k] / 255.0;
            gls_m_set(e, 2 + i, 2 + j, c, 1);
            gls_m_set(e, 12 + i, 2 + j, c, 1);
        }
    gls_check(e, "GL_COMPARE_R_TO_TEXTURE on a GL_RGBA8 texture: bypassed, the texels as they are (3.8.14), whatever r "
                 "and the depth mode");
    compare(e, 0);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

static void s_unit1(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint names[3] = { 1831, 1832, 1833 };
    int i, j, k;
    if (!sh_given(e)) return;
    if (!e->ext.ActiveTextureARB || !g->MultiTexCoord3f) {
        gls_note(e, "not offered: two texture units with r");
        return;
    }
    for (i = 0; i < 8 * 8 * 4; i++) ub[i] = (unsigned char)(i * 53 + 7);
    for (j = 0; j < 8; j++)
        for (i = 0; i < 8; i++) {
            zt[j * 8 + i] = (GLfloat)((i + 0.5) / 8.0);
            zb[j * 8 + i] = (GLfloat)((j + 0.5) / 8.0);
        }
    /* unit 0: a colour texture (GL_MODULATE); unit 1: a depth texture compared (GL_MODULATE) */
    g->BindTexture(GL_TEXTURE_2D, names[0]);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, ub);
    params(e, GL_TEXTURE_2D, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    dtex(e, names[1], 8, 8, zt);
    compare(e, GL_LEQUAL);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    gls_clear_to(e, 0, 0, 0, 0);
    for (k = 0; k < 2; k++) {
        int x0 = 2 + k * 20;
        if (k == 1) {               /* unit 0 a depth texture too, compared under GL_GEQUAL */
            e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
            dtex(e, names[2], 8, 8, zb);
            compare(e, GL_GEQUAL);
            e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        }
        g->Begin(GL_QUADS);
        g->TexCoord3f(0, 0, 0.3f); g->MultiTexCoord3f(GL_TEXTURE1, 0, 0, 0.5f); g->Vertex2f((GLfloat)x0, 2);
        g->TexCoord3f(1, 0, 0.3f); g->MultiTexCoord3f(GL_TEXTURE1, 1, 0, 0.5f); g->Vertex2f((GLfloat)x0 + 8, 2);
        g->TexCoord3f(1, 1, 0.3f); g->MultiTexCoord3f(GL_TEXTURE1, 1, 1, 0.5f); g->Vertex2f((GLfloat)x0 + 8, 10);
        g->TexCoord3f(0, 1, 0.3f); g->MultiTexCoord3f(GL_TEXTURE1, 0, 1, 0.5f); g->Vertex2f((GLfloat)x0, 10);
        g->End();
        for (j = 0; j < 8; j++)
            for (i = 0; i < 8; i++) {
                double c[4], s1 = cmp(GL_LEQUAL, 0.5, zt[j * 8 + i]);
                int q;
                for (q = 0; q < 4; q++) {
                    double t0 = k ? (q < 3 ? cmp(GL_GEQUAL, 0.3, zb[j * 8 + i]) : 1.0) : ub[(j * 8 + i) * 4 + q] / 255.0;
                    c[q] = q < 3 ? t0 * s1 : t0;
                }
                gls_m_set(e, x0 + i, 2 + j, c, 2);
            }
    }
    g->Disable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "the compare on unit 1 (r from glMultiTexCoord3f) behind a colour texture on unit 0, then on both "
                 "units (GL_GEQUAL on unit 0, GL_LEQUAL on unit 1)");
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(3, names);
    err(e);
}

/* ------------------------------------------------------------ shadow/fsaa */

static void s_fsaa(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1834;
    if (!sh_given(e)) return;
    if (!e->dbits) {
        gls_note(e, "no depth buffer");
        return;
    }
    /* a slanted edge through the pixels: a triangle at 0.2 over 0.8 */
    gls_zs_projection(e);
    gls_zs_clear(e, 0, 0, e->w, e->h, 0.8, 0, GL_DEPTH_BUFFER_BIT);
    g->Enable(GL_DEPTH_TEST);
    g->DepthFunc(GL_ALWAYS);
    g->Begin(GL_TRIANGLES);
    g->Vertex3f(1.3f, 0.7f, -0.6f);
    g->Vertex3f(30.6f, 6.2f, -0.6f);
    g->Vertex3f(4.1f, 9.9f, -0.6f);
    g->End();
    g->Disable(GL_DEPTH_TEST);
    g->DepthFunc(GL_LESS);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
    g->MatrixMode(GL_MODELVIEW);
    read_z(e, 0, 0, 32, 16, zr);
    g->BindTexture(GL_TEXTURE_2D, name);
    g->CopyTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 0, 0, 32, 16, 0);
    params(e, GL_TEXTURE_2D, GL_NEAREST);
    gls_expect_error(e, GL_NO_ERROR, "glCopyTexImage2D of an edge inside pixels");
    exact(e, 1, 32, 16, 0, 0, zr, e->ms > 1 ? "the copy's texels at the edge: the means of the pixels' samples, as "
                                              "glReadPixels reads them"
                                            : "the copy's texels at the edge: glReadPixels' depths");
    exact(e, 1, 32, 16, 16, 0, zr, "the texels at (16, 0)");
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    gls_clear_to(e, 0, 0, 0, 0);
    err(e);
}

/* ------------------------------------------------------------ shadow/sgix */

static void s_sgix(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint name = 1835;
    GLenum r;
    GLint v;
    GLfloat f;
    int k, i, j, sh;
    if (!dt_given(e)) return;
    g->BindTexture(GL_TEXTURE_2D, name);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_SGIX, GL_TRUE);
    r = err(e);
    if (r != GL_NO_ERROR) {
        if (gls_has_ext(e, "GL_SGIX_shadow")) gls_say(e, 0, "GL_TEXTURE_COMPARE_SGIX", "refused (%x) while GL_SGIX_shadow "
                                                      "is in force", r);
        else gls_note(e, "not offered: GL_SGIX_shadow");
        g->BindTexture(GL_TEXTURE_2D, 0);
        g->DeleteTextures(1, &name);
        return;
    }
    sh = sh_given(e);
    g->BindTexture(GL_TEXTURE_2D, name);
    /* the state through both names */
    v = tparam(e, GL_TEXTURE_2D, GL_TEXTURE_COMPARE_SGIX);
    f = -1;
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_OPERATOR_SGIX, &f);
    gls_say(e, err(e) == GL_NO_ERROR && v == GL_TRUE && f == (GLfloat)GL_TEXTURE_LEQUAL_R_SGIX &&
                   (!sh || tparam(e, GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE) == GL_COMPARE_R_TO_TEXTURE),
            "GL_TEXTURE_COMPARE_SGIX", "true; the operator GL_TEXTURE_LEQUAL_R_SGIX%s", sh ? "; the compare mode "
            "GL_COMPARE_R_TO_TEXTURE" : "");
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_OPERATOR_SGIX, GL_TEXTURE_GEQUAL_R_SGIX);
    gls_say(e, err(e) == GL_NO_ERROR && tparam(e, GL_TEXTURE_2D, GL_TEXTURE_COMPARE_OPERATOR_SGIX) == GL_TEXTURE_GEQUAL_R_SGIX &&
                   (!sh || tparam(e, GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC) == GL_GEQUAL),
            "GL_TEXTURE_COMPARE_OPERATOR_SGIX", "GL_TEXTURE_GEQUAL_R_SGIX%s", sh ? ", GL_TEXTURE_COMPARE_FUNC GL_GEQUAL" : "");
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_OPERATOR_SGIX, GL_LEQUAL);
    gls_expect_error(e, GL_INVALID_OPERATION, "GL_TEXTURE_COMPARE_OPERATOR_SGIX GL_LEQUAL (the extension's Errors)");
    if (sh) {
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        gls_say(e, tparam(e, GL_TEXTURE_2D, GL_TEXTURE_COMPARE_SGIX) == GL_FALSE &&
                       tparam(e, GL_TEXTURE_2D, GL_TEXTURE_COMPARE_OPERATOR_SGIX) == GL_TEXTURE_LEQUAL_R_SGIX &&
                       err(e) == GL_NO_ERROR,
                "GL_TEXTURE_COMPARE_MODE, _FUNC", "set through the ARB names, seen through the SGIX ones");
    }
    /* the compare through the SGIX names: GL_TEXTURE_LEQUAL_R_SGIX is r <= d */
    for (j = 0; j < 8; j++)
        for (i = 0; i < 16; i++) zt[j * 16 + i] = (GLfloat)((i + 0.5) / 16.0);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24_SGIX, 16, 8, 0, GL_DEPTH_COMPONENT, GL_FLOAT, zt);
    params(e, GL_TEXTURE_2D, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    gls_clear_to(e, 0, 0, 0, 0);
    for (k = 0; k < 2; k++) {
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_SGIX, GL_TRUE);
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_OPERATOR_SGIX,
                         k ? GL_TEXTURE_GEQUAL_R_SGIX : GL_TEXTURE_LEQUAL_R_SGIX);
        rquad(e, 1 + k * 20, 1, 17 + k * 20, 9, 0, 0, 1, 1, 0.5);
        for (j = 0; j < 8; j++)
            for (i = 0; i < 16; i++)
                m_px(e, 1 + k * 20 + i, 1 + j, GL_LUMINANCE, GL_REPLACE, white, NULL,
                     cmp(k ? GL_GEQUAL : GL_LEQUAL, 0.5, zt[j * 16 + i]), 1);
    }
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_SGIX, GL_FALSE);
    rquad(e, 1, 12, 17, 20, 0, 0, 1, 1, 0.5);
    for (j = 0; j < 8; j++)
        for (i = 0; i < 16; i++) m_px(e, 1 + i, 12 + j, GL_LUMINANCE, GL_REPLACE, white, NULL, zt[j * 16 + i], 2);
    g->Disable(GL_TEXTURE_2D);
    gls_check(e, "GL_DEPTH_COMPONENT24_SGIX compared through GL_TEXTURE_COMPARE_SGIX: GL_TEXTURE_LEQUAL_R_SGIX r <= d, "
                 "GL_TEXTURE_GEQUAL_R_SGIX r >= d (GL_ARB_shadow's issue 2); false: the depth sampled");
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
    err(e);
}

/* ------------------------------------------------------------ the tables */

const struct gls_scene gls_scenes_depthtex[] = {
    { "depthtex", "state", s_state },
    { "depthtex", "sample", s_sample },
    { "depthtex", "upload", s_upload },
    { "depthtex", "copy", s_copy },
    { "depthtex", "copysub", s_copysub },
    { "depthtex", "1d", s_1d },
    { "depthtex", "mipmap", s_mipmap },
    { "depthtex", "level", s_level },
    { "depthtex", "proxy", s_proxy },
    { "depthtex", "getteximage", s_getteximage },
    { "depthtex", "errors", s_errors },
    { "depthtex", "attrib", s_attrib },
    { "depthtex", "list", s_list },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial
 * values (the depth transfer, the unpack and pack stores; errors are
 * cleared after) */
void gls_reset_depthtex(struct gls *e)
{
    if (!touched) return;
    touched = 0;
    e->gl.PixelTransferf(GL_DEPTH_SCALE, 1.0f);
    e->gl.PixelTransferf(GL_DEPTH_BIAS, 0.0f);
    e->gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    e->gl.PixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    e->gl.PixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    e->gl.PixelStorei(GL_PACK_ROW_LENGTH, 0);
    e->gl.PixelStorei(GL_PACK_SKIP_PIXELS, 0);
    e->gl.PixelStorei(GL_PACK_SKIP_ROWS, 0);
}

const struct gls_scene gls_scenes_shadow[] = {
    { "shadow", "state", s_sh_state },
    { "shadow", "compare", s_compare },
    { "shadow", "linear", s_linear },
    { "shadow", "projected", s_projected },
    { "shadow", "clamp-r", s_clamp_r },
    { "shadow", "border", s_border },
    { "shadow", "non-depth", s_non_depth },
    { "shadow", "unit1", s_unit1 },
    { "shadow", "fsaa", s_fsaa },
    { "shadow", "sgix", s_sgix },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_shadow(struct gls *e)
{
    (void)e;
}
