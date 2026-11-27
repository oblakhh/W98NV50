/* SPDX-License-Identifier: MIT */
/*
 * swtnl.c - the CPU's vertex pipeline (docs/history/plans/gl11-plan.md WP7a):
 * one vertex through GL's transform (GL 1.1 2.10), lighting (2.13, both
 * faces), coordinate generation (2.10.4) and the texture matrices, the
 * clipping of points, lines and polygons against the view volume and the
 * clip planes (2.11, 2.13.8), the viewport (2.10.1) and a polygon's
 * facing (2.13.1, 3.5.1); for glRasterPos, selection and feedback, which
 * never reach the channel.
 *
 * It computes what the generated vertex program computes (shader/frontend/
 * ffvs.c with the keys and constants of ffmap.c), in single floats, with
 * the program's operations in the program's order: the dot products summed
 * from the left, the reciprocal square root of max(x, 1e-30), the lights
 * in the generators' order (directional, point, spot), a light's terms
 * accumulated before the material multiplies them. gl/tests/
 * test_gl_swtnl.c runs both over random states and compares.
 *
 * As the program (the key's gl_pos_w and FFVS_GLL_TWOSIDE):
 *   - the position's w is used (the eye and clip coordinates, an
 *     OBJECT_LINEAR plane's fourth term);
 *   - both faces are lit under GL_LIGHT_MODEL_TWO_SIDE: the back colour
 *     with the back material and the reversed normal (2.13.1);
 *   - GL 1.2's separate specular colour (2.13.1, without FFVS_GLL_SUMSPEC):
 *     the primary colour without the specular term, the secondary one the
 *     specular term alone (COLOR1, BCOLOR1), each clamped (2.13.6); its
 *     alpha is GL's 0 (the program's COLOR1.a, which nothing reads, is the
 *     material's). Feedback and the raster position take the primary
 *     colour (5.3, 2.12); the secondary one is kept for the clipping and
 *     flat shading like the primary (2.13.7, 2.13.8);
 *   - the lights, the local viewer and the reflection vector take the eye
 *     position divided by its w (2.13.1's and 2.10.4's point in eye
 *     coordinates; as it is where that w is 0). EYE_LINEAR, the clip
 *     planes and the fog distance take the eye coordinates as they are,
 *     as GL says;
 *   - a specular power is kept finite (POW_MAX): one that overflows on a
 *     face turned from the light is GL's 0, not an infinity times 0;
 *   - GL 1.4 (docs/history/plans/gl14-plan.md WP5): without lighting the
 *     secondary colour is the vertex's own, clamped (2.13.1; the
 *     program's COLOR1 under GL_COLOR_SUM, alpha too); the fog distance
 *     under GL_FOG_COORDINATE_SOURCE GL_FOG_COORDINATE is the vertex's
 *     fog coordinate as it is (3.10; the program's FOG0), which glRasterPos
 *     keeps as the raster distance (2.12).
 * Where it is GL's and not the draw path's:
 *   - the colour is taken as given: a tracked material (GL_COLOR_MATERIAL)
 *     is the float colour, where an immediate draw has it in bytes;
 *   - every unit's coordinates are generated and transformed, also of a
 *     unit that samples nothing (2.12: the raster position has them), all
 *     four components;
 *   - powers and the constant square roots come from util.c (no libm in
 *     the ICD), within a few units in the last place of the interpreter's.
 * As the program, and not to the letter: a spot light's edge is rho >
 * cos(cutoff) (Mesa's; GL: >=).
 * Clipping: a new vertex's attributes are interpolated in clip space; under
 * GL_FLAT the caller names the provoking vertex and every vertex left has
 * its colours (2.13.7). A primitive with a vertex that is not a number is
 * dropped.
 */
#include "gl_int.h"

#define TINY 1e-30f
#define POW_MAX 1e18f                   /* ffvs.c GL_POW_MAX */

/* ------------------------------------------------------------ the program's arithmetic */

static GLfloat dp3(const GLfloat *a, const GLfloat *b)
{
    GLfloat p0 = a[0] * b[0], p1 = a[1] * b[1], p2 = a[2] * b[2];
    return (p0 + p1) + p2;
}

static GLfloat dp4(const GLfloat *a, const GLfloat *b)
{
    GLfloat p0 = a[0] * b[0], p1 = a[1] * b[1], p2 = a[2] * b[2], p3 = a[3] * b[3];
    return ((p0 + p1) + p2) + p3;
}

/* 1 / sqrt(max(x, TINY)): what follows every DP3 the program takes a root of */
static GLfloat rsq(GLfloat x)
{
    return 1.0f / gl_sqrtf(x > TINY ? x : TINY);
}

/* d = s / |s|, a zero vector stays zero (ffvs.c normalize3) */
static void normalize3(GLfloat *d, const GLfloat *s)
{
    GLfloat r = rsq(dp3(s, s));
    d[0] = s[0] * r;
    d[1] = s[1] * r;
    d[2] = s[2] * r;
}

/* the interpreter's saturate: a NaN is 0 */
static GLfloat sat(GLfloat x)
{
    return x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f;
}

/* o = m v, each component the dot product of a row with v */
static void xform(const struct gl_mat *m, const GLfloat *v, GLfloat *o)
{
    u32 r;
    for (r = 0; r < 4; r++) {
        GLfloat p0 = m->m[r] * v[0], p1 = m->m[4 + r] * v[1], p2 = m->m[8 + r] * v[2], p3 = m->m[12 + r] * v[3];
        o[r] = ((p0 + p1) + p2) + p3;
    }
}

/* ------------------------------------------------------------ the state a vertex is computed with */

enum { L_DIR, L_POINT, L_SPOT };

/* a light as the program's constants (ffmap.c light_constants) */
struct tnl_light {
    GLfloat dif[3], spc[3], amb[3]; /* a directional light's with its constant spot factor */
    GLfloat pos[3];                 /* point, spot: the position */
    GLfloat dir[3];                 /* directional: the unit vector to it; spot: -normalize(spot direction) */
    GLfloat att[3];
    GLfloat cs, exponent;           /* spot: cos(cutoff), GL_SPOT_EXPONENT */
    u32 type;
};

struct tnl_setup {
    GLfloat nm[3][3];               /* the normal matrix: n'.k = dp3(n, nm[k]) (ffmap.c normal_matrix) */
    u32 need_n, normalize;
    u32 lighting, nlights, local, two, spec_light;
    u32 sep;                        /* GL_SEPARATE_SPECULAR_COLOR: the specular term is the secondary colour */
    struct tnl_light l[GL_LIGHTS];
    GLfloat lm_amb[3];
    u32 track[2];                   /* TR_*: the material components of each face that are the colour */
    u32 gen[GL_TEX_UNITS];          /* bit k: component k is generated */
    u32 texmat[GL_TEX_UNITS];
};

#define TR_AMB  1u
#define TR_DIF  2u
#define TR_SPC  4u
#define TR_EMI  8u

/* the components of face f's material GL_COLOR_MATERIAL tracks (2.13.3) */
static u32 tracked(const struct gl_context *c, u32 f)
{
    if (!((c->st.en >> GLC_COLOR_MATERIAL) & 1)) return 0;
    if ((f == 0 && c->st.cm_face == GL_BACK) || (f == 1 && c->st.cm_face == GL_FRONT)) return 0;
    switch (c->st.cm_mode) {
    case GL_AMBIENT: return TR_AMB;
    case GL_DIFFUSE: return TR_DIF;
    case GL_SPECULAR: return TR_SPC;
    case GL_EMISSION: return TR_EMI;
    default: return TR_AMB | TR_DIF;        /* GL_AMBIENT_AND_DIFFUSE */
    }
}

static void unit3(GLfloat *v)
{
    GLfloat l = gl_sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0.0f) {
        v[0] /= l;
        v[1] /= l;
        v[2] /= l;
    }
}

/* 2.10.3: n' = n M_u^-1, M_u the modelview's upper-left 3x3 (a singular
 * one: zero normals); with GL_RESCALE_NORMAL scaled by 1 / |the inverse's
 * third row|. ffmap.c normal_matrix's arithmetic */
static void normal_matrix(const struct gl_mat *mv, GLfloat (*k)[3], int rescale)
{
    double a[3][3], inv[3][3], det;
    u32 r, cc;
    for (r = 0; r < 3; r++)
        for (cc = 0; cc < 3; cc++) a[r][cc] = mv->m[cc * 4 + r];
    inv[0][0] = a[1][1] * a[2][2] - a[1][2] * a[2][1];
    inv[0][1] = a[0][2] * a[2][1] - a[0][1] * a[2][2];
    inv[0][2] = a[0][1] * a[1][2] - a[0][2] * a[1][1];
    inv[1][0] = a[1][2] * a[2][0] - a[1][0] * a[2][2];
    inv[1][1] = a[0][0] * a[2][2] - a[0][2] * a[2][0];
    inv[1][2] = a[0][2] * a[1][0] - a[0][0] * a[1][2];
    inv[2][0] = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    inv[2][1] = a[0][1] * a[2][0] - a[0][0] * a[2][1];
    inv[2][2] = a[0][0] * a[1][1] - a[0][1] * a[1][0];
    det = a[0][0] * inv[0][0] + a[0][1] * inv[1][0] + a[0][2] * inv[2][0];
    det = det != 0.0 ? 1.0 / det : 0.0;
    if (rescale) {
        double q = (inv[2][0] * inv[2][0] + inv[2][1] * inv[2][1] + inv[2][2] * inv[2][2]) * det * det;
        if (q > 0.0) det /= (double)gl_sqrtf((GLfloat)q);
    }
    for (cc = 0; cc < 3; cc++) {
        k[cc][0] = (GLfloat)(inv[0][cc] * det);
        k[cc][1] = (GLfloat)(inv[1][cc] * det);
        k[cc][2] = (GLfloat)(inv[2][cc] * det);
    }
}

/* the enabled lights in the generators' order: directional (w = 0), point
 * (a cutoff of 180), spot (ffmap.c lights_sorted, light_constants) */
static void lights(const struct gl_context *c, struct tnl_setup *s)
{
    u32 pass, i, k;
    for (pass = 0; pass < 3; pass++)
        for (i = 0; i < GL_LIGHTS; i++) {
            const struct gl_light *g = &c->st.light[i];
            struct tnl_light *l = &s->l[s->nlights];
            GLfloat f = 1.0f, p[3], d[3], sn, cs;
            u32 t = g->pos[3] == 0.0f ? L_DIR : g->cutoff == 180.0f ? L_POINT : L_SPOT;
            if (!((c->st.en >> (GLC_LIGHT0 + i)) & 1) || t != pass) continue;
            memcpy(p, g->pos, sizeof p);
            memcpy(d, g->dir, sizeof d);
            unit3(d);
            gl_sincos(g->cutoff * (3.14159265358979323846f / 180.0f), &sn, &cs);
            memset(l, 0, sizeof *l);
            l->type = t;
            if (t == L_DIR) {
                unit3(p);
                if (g->cutoff != 180.0f) {      /* the same spot factor at every vertex: into the colours */
                    GLfloat rho = -(p[0] * d[0] + p[1] * d[1] + p[2] * d[2]);
                    f = rho > cs ? gl_powf(rho, g->exponent) : 0.0f;
                }
                memcpy(l->dir, p, sizeof l->dir);
            } else {
                for (k = 0; k < 3; k++) l->pos[k] = p[k] / g->pos[3];
                if (t == L_SPOT) {
                    for (k = 0; k < 3; k++) l->dir[k] = -d[k];
                    l->cs = cs;
                    l->exponent = g->exponent;
                }
                memcpy(l->att, g->att, sizeof l->att);
            }
            for (k = 0; k < 3; k++) {
                l->dif[k] = g->diffuse[k] * f;
                l->spc[k] = g->specular[k] * f;
                l->amb[k] = g->ambient[k] * f;
            }
            if (g->specular[0] != 0.0f || g->specular[1] != 0.0f || g->specular[2] != 0.0f) s->spec_light = 1;
            s->nlights++;
        }
}

static void setup(const struct gl_context *c, struct tnl_setup *s, int attrs)
{
    u32 u, k;
    memset(s, 0, sizeof *s);
    if (!attrs) return;
    if ((c->st.en >> GLC_LIGHTING) & 1) {
        s->lighting = 1;
        lights(c, s);
        if (s->nlights) s->need_n = 1;
        s->local = c->st.lm_local ? 1u : 0u;
        s->two = c->st.lm_two ? 1u : 0u;
        s->sep = c->st.light_color_control == GL_SEPARATE_SPECULAR_COLOR ? 1u : 0u;
        memcpy(s->lm_amb, c->st.lm_ambient, sizeof s->lm_amb);
        s->track[0] = tracked(c, 0);
        s->track[1] = tracked(c, 1);
    }
    for (u = 0; u < GL_TEX_UNITS; u++) {
        s->gen[u] = (u32)(c->st.unit_en[u] >> GLC_TEXTURE_GEN_S) & 15u;
        s->texmat[u] = (u32)gl_texmat_on(c, u);
        for (k = 0; k < 4; k++) {
            GLenum m = c->st.gen_mode[u][k];
            if (((s->gen[u] >> k) & 1) && (m == GL_SPHERE_MAP || m == GL_REFLECTION_MAP_ARB || m == GL_NORMAL_MAP_ARB))
                s->need_n = 1;
        }
    }
    if (s->need_n) {
        normal_matrix(&c->mv[c->mv_n - 1], s->nm, (int)((c->st.en >> GLC_RESCALE_NORMAL) & 1));
        s->normalize = (u32)((c->st.en >> GLC_NORMALIZE) & 1);
    }
}

/* ------------------------------------------------------------ position, clip codes, window */

/* the distance of a vertex from clip plane p, >= 0 inside: the view
 * volume's six (2.11: -w <= x, y, z <= w), then the clip planes against
 * the eye coordinates (the program's CLIPDIST outputs) */
static GLfloat plane_dist(const struct gl_context *c, const struct gl_tnl_out *v, u32 p)
{
    const GLfloat *q = v->clip;
    switch (p) {
    case 0: return q[3] + q[0];
    case 1: return q[3] - q[0];
    case 2: return q[3] + q[1];
    case 3: return q[3] - q[1];
    case 4: return q[3] + q[2];
    case 5: return q[3] - q[2];
    }
    return dp4(v->eye, c->st.clip[p - 6]);
}

static u32 clip_planes_on(const struct gl_context *c)
{
    return (u32)(c->st.en >> GLC_CLIP_PLANE0) & ((1u << GL_CLIP_PLANES) - 1u);
}

static u32 clip_mask(const struct gl_context *c, const struct gl_tnl_out *v)
{
    u32 planes = GL_TNL_CLIP_VIEW | (clip_planes_on(c) << 6), mask = 0, p;
    for (p = 0; p < GL_TNL_CLIP_PLANES; p++)
        if (((planes >> p) & 1) && !(plane_dist(c, v, p) >= 0.0f)) mask |= 1u << p;     /* a NaN is outside */
    return mask;
}

/* 2.10.1: the normalised device coordinates through the viewport and the
 * depth range, as hwstate.c's viewport() gives them to the hardware (y
 * not flipped: GL's window) */
static void window(const struct gl_context *c, struct gl_tnl_out *v)
{
    const struct gl_state *s = &c->st;
    GLfloat w = (GLfloat)s->vp_w, h = (GLfloat)s->vp_h, n = s->depth_near, f = s->depth_far, rw;
    if ((v->clipmask & GL_TNL_CLIP_VIEW) || !(v->clip[3] > 0.0f)) {
        v->win[0] = v->win[1] = v->win[2] = v->win[3] = 0.0f;
        return;
    }
    rw = 1.0f / v->clip[3];
    v->win[0] = v->clip[0] * rw * (w * 0.5f) + ((GLfloat)s->vp_x + w * 0.5f);
    v->win[1] = v->clip[1] * rw * (h * 0.5f) + ((GLfloat)s->vp_y + h * 0.5f);
    v->win[2] = v->clip[2] * rw * ((f - n) * 0.5f) + (n + f) * 0.5f;
    v->win[3] = v->clip[3];
}

static void position(const struct gl_context *c, const GLfloat *pos, struct gl_tnl_out *out)
{
    xform(&c->mv[c->mv_n - 1], pos, out->eye);
    xform(&c->proj[c->proj_n - 1], out->eye, out->clip);
    out->clipmask = clip_mask(c, out);
    out->edge = 1;
    window(c, out);
}

void gl_tnl_position(const struct gl_context *c, const GLfloat *pos, struct gl_tnl_out *out)
{
    memset(out, 0, sizeof *out);
    position(c, pos, out);
}

/* ------------------------------------------------------------ lighting (2.13.1) */

/* one face's colours: the eye position V, its normal N (reversed for the
 * back face), the face's material with the tracked components the vertex
 * colour. ffvs.c gen_lighting with FFVS_GLL_MODEL and FFVS_GLL_SUMSPEC
 * (out the one colour, sec 0) or without it (out without the specular
 * term, sec = sat(Cs * the specular sum)) */
static void lit(const struct tnl_setup *s, const GLfloat *V, const GLfloat *N, const struct gl_material *m, u32 track,
                const GLfloat *col, GLfloat *out, GLfloat *sec)
{
    const GLfloat *ca = (track & TR_AMB) ? col : m->ambient, *cd = (track & TR_DIF) ? col : m->diffuse;
    const GLfloat *cs = (track & TR_SPC) ? col : m->specular, *ce = (track & TR_EMI) ? col : m->emission;
    GLfloat amb[3], dif[3], spc[3], vdir[3];
    u32 i, k;
    /* the specular term: where a light and this face's material have one */
    int spec = s->spec_light && s->nlights && ((track & TR_SPC) || cs[0] != 0.0f || cs[1] != 0.0f || cs[2] != 0.0f);
    for (k = 0; k < 3; k++) {
        amb[k] = s->lm_amb[k];
        dif[k] = spc[k] = 0.0f;
    }
    vdir[0] = vdir[1] = 0.0f;
    vdir[2] = 1.0f;                     /* the infinite viewer: the eye looks down -z */
    if (spec && s->local) {
        normalize3(vdir, V);
        for (k = 0; k < 3; k++) vdir[k] = -vdir[k];
    }
    for (i = 0; i < s->nlights; i++) {
        const struct tnl_light *l = &s->l[i];
        GLfloat L[3], att = 1.0f, nl, t;
        if (l->type == L_DIR) {
            memcpy(L, l->dir, sizeof L);
        } else {
            GLfloat d2, r, d;
            for (k = 0; k < 3; k++) L[k] = l->pos[k] + -V[k];
            d2 = dp3(L, L);
            r = rsq(d2);
            for (k = 0; k < 3; k++) L[k] *= r;
            d = d2 * r;
            att = 1.0f / ((l->att[0] + d * l->att[1]) + d2 * l->att[2]);
            if (l->type == L_SPOT) {    /* rho^exponent inside the cone, 0 outside */
                GLfloat rho = dp3(L, l->dir), in = l->cs < rho ? 1.0f : 0.0f;
                t = gl_powf(rho < 0.0f ? -rho : rho, l->exponent);
                t *= in;
                att *= t;
            }
        }
        for (k = 0; k < 3; k++) amb[k] = l->amb[k] * att + amb[k];
        nl = dp3(N, L);
        t = nl > 0.0f ? nl : 0.0f;
        t *= att;
        for (k = 0; k < 3; k++) dif[k] = l->dif[k] * t + dif[k];
        if (spec) {                     /* max(N.H, 0)^shininess where N.L > 0 (0^0 = 1) */
            GLfloat h[3], nh;
            for (k = 0; k < 3; k++) h[k] = L[k] + vdir[k];
            normalize3(h, h);
            nh = dp3(N, h);
            nh = nh > 0.0f ? nh : 0.0f;
            t = gl_powf(nh, m->shininess);
            if (!(t < POW_MAX)) t = POW_MAX;    /* the program's MIN: also of a NaN */
            t *= 0.0f < nl ? 1.0f : 0.0f;
            t *= att;
            for (k = 0; k < 3; k++) spc[k] = l->spc[k] * t + spc[k];
        }
    }
    for (k = 0; k < 3; k++) {
        GLfloat r = ca[k] * amb[k];
        r = cd[k] * dif[k] + r;
        if (spec && !s->sep) r = cs[k] * spc[k] + r;
        out[k] = sat(r + ce[k]);
        sec[k] = spec && s->sep ? sat(cs[k] * spc[k]) : 0.0f;
    }
    out[3] = sat(cd[3]);
    sec[3] = 0.0f;
}

/* ------------------------------------------------------------ texture coordinates (2.10.4, 2.10.2) */

/* the reflection of the eye ray about the normal: u - 2 (n.u) n, u =
 * normalize(eye position) (ffvs.c reflection) */
static void reflection(const GLfloat *V, const GLfloat *N, GLfloat *R)
{
    GLfloat t;
    u32 k;
    normalize3(R, V);
    t = dp3(N, R);
    t *= -2.0f;
    for (k = 0; k < 3; k++) R[k] = N[k] * t + R[k];
}

static void texcoords(const struct gl_context *c, const struct tnl_setup *s, u32 u, const struct gl_tnl_in *in,
                      const struct gl_tnl_out *o, const GLfloat *V, const GLfloat *N, GLfloat *out)
{
    GLfloat a[4], R[3], sph[2];
    int have_r = 0, have_sph = 0;
    u32 k;
    memcpy(a, in->tc[u], sizeof a);
    for (k = 0; k < 4; k++) {
        GLenum m = c->st.gen_mode[u][k];
        if (!((s->gen[u] >> k) & 1)) continue;
        if (m == GL_OBJECT_LINEAR) {
            a[k] = dp4(in->pos, c->st.gen_obj[u][k]);
        } else if (m == GL_EYE_LINEAR) {
            a[k] = dp4(o->eye, c->st.gen_eye[u][k]);
        } else if (m == GL_NORMAL_MAP_ARB) {
            if (k < 3) a[k] = N[k];
        } else if (m == GL_SPHERE_MAP || m == GL_REFLECTION_MAP_ARB) {
            if (!have_r) {
                reflection(V, N, R);
                have_r = 1;
            }
            if (m == GL_REFLECTION_MAP_ARB) {
                if (k < 3) a[k] = R[k];
            } else if (k < 2) {         /* r.xy / (2 |r + (0, 0, 1)|) + 0.5 */
                if (!have_sph) {
                    GLfloat t[3], d2, len, rm;
                    t[0] = R[0];
                    t[1] = R[1];
                    t[2] = R[2] + 1.0f;
                    d2 = dp3(t, t);
                    len = d2 * rsq(d2);
                    rm = 1.0f / (len * 2.0f);
                    sph[0] = R[0] * rm + 0.5f;
                    sph[1] = R[1] * rm + 0.5f;
                    have_sph = 1;
                }
                a[k] = sph[k];
            }
        }
    }
    if (s->texmat[u]) xform(&c->tex[u][c->tex_n[u] - 1], a, out);
    else memcpy(out, a, sizeof a);
}

/* ------------------------------------------------------------ the vertex */

void gl_tnl_vertex(struct gl_context *c, const struct gl_tnl_in *in, struct gl_tnl_out *out)
{
    struct tnl_setup s;
    GLfloat N[3], V[3];
    u32 k, u;
    setup(c, &s, 1);
    position(c, in->pos, out);
    /* the point in eye coordinates the lights and the reflection see
     * (ffvs.c eye_point: times the reciprocal of w, of 1 where w is 0) */
    {
        GLfloat rw = 1.0f / (out->eye[3] != 0.0f ? out->eye[3] : 1.0f);
        for (k = 0; k < 3; k++) V[k] = out->eye[k] * rw;
    }
    N[0] = N[1] = N[2] = 0.0f;
    if (s.need_n) {
        for (k = 0; k < 3; k++) N[k] = dp3(in->normal, s.nm[k]);
        if (s.normalize) normalize3(N, N);
    }
    if (s.lighting) {
        lit(&s, V, N, &c->st.mat[0], s.track[0], in->color, out->color[0], out->spec[0]);
        if (s.two) {
            GLfloat B[3];
            for (k = 0; k < 3; k++) B[k] = -N[k];
            lit(&s, V, B, &c->st.mat[1], s.track[1], in->color, out->color[1], out->spec[1]);
        } else {
            memcpy(out->color[1], out->color[0], sizeof out->color[1]);
            memcpy(out->spec[1], out->spec[0], sizeof out->spec[1]);
        }
    } else {
        /* the current colour is the primary one, the current secondary
         * colour the secondary one (GL 1.4 2.13.1), both clamped */
        for (k = 0; k < 4; k++) {
            out->color[0][k] = out->color[1][k] = sat(in->color[k]);
            out->spec[0][k] = out->spec[1][k] = sat(in->scolor[k]);
        }
    }
    for (u = 0; u < GL_TEX_UNITS; u++) texcoords(c, &s, u, in, out, V, N, out->tc[u]);
    /* the fog distance (3.10; GL_NV_fog_distance): what the vertex program
     * gives the pixel program, with EYE_PLANE_ABSOLUTE's absolute value;
     * GL 1.4's fog coordinate as it is */
    if (c->st.fog_src == GL_FOG_COORDINATE) {
        out->dist = in->fog;
    } else if (c->st.fog_dist == GL_EYE_RADIAL_NV) {
        GLfloat d2 = dp3(out->eye, out->eye);
        out->dist = d2 * rsq(d2);
    } else if (c->st.fog_dist == GL_EYE_PLANE) {
        out->dist = out->eye[2];
    } else {
        out->dist = out->eye[2] < 0.0f ? -out->eye[2] : out->eye[2];
    }
}

/* ------------------------------------------------------------ the inputs */

void gl_tnl_in_current(const struct gl_context *c, struct gl_tnl_in *in)
{
    in->pos[0] = in->pos[1] = in->pos[2] = 0.0f;
    in->pos[3] = 1.0f;
    memcpy(in->color, c->color, sizeof in->color);
    memcpy(in->normal, c->normal, sizeof in->normal);
    memcpy(in->tc, c->tc, sizeof in->tc);
    memcpy(in->scolor, c->scolor, sizeof in->scolor);
    in->fog = c->fogcoord;
}

void gl_tnl_in_elem(const struct gl_context *c, const struct gl_arr_elem *e, struct gl_tnl_in *in)
{
    u32 u;
    gl_tnl_in_current(c, in);
    if (e->has & (1u << GL_ARR_VERTEX)) memcpy(in->pos, e->pos, sizeof in->pos);
    if (e->has & (1u << GL_ARR_COLOR)) memcpy(in->color, e->color, sizeof in->color);
    if (e->has & (1u << GL_ARR_NORMAL)) memcpy(in->normal, e->normal, sizeof in->normal);
    for (u = 0; u < GL_TEX_UNITS; u++)
        if (e->has & (1u << (GL_ARR_TEX0 + u))) memcpy(in->tc[u], e->tc[u], sizeof in->tc[u]);
    if (e->has & (1u << GL_ARR_SCOLOR)) memcpy(in->scolor, e->scolor, sizeof in->scolor);
    if (e->has & (1u << GL_ARR_FOG)) in->fog = e->fog;
}

void gl_tnl_in_imm(const struct gl_context *c, const void *v, u32 layout, struct gl_tnl_in *in)
{
    u32 k;
    if (layout) {                       /* a whole wide vertex: every unit's coordinates */
        const struct gl_vtxw *w = (const struct gl_vtxw *)v;
        memcpy(in->pos, w->pos, sizeof in->pos);
        for (k = 0; k < 4; k++) in->color[k] = GL_NUB(w->col[k]);
        memcpy(in->normal, w->nrm, sizeof in->normal);
        memcpy(in->tc, w->tc, sizeof in->tc);
        for (k = 0; k < 4; k++) in->scolor[k] = GL_NUB(w->scol[k]);
        in->fog = w->fog;
    } else {
        const struct gl_vtx *x = (const struct gl_vtx *)v;
        memcpy(in->pos, x->pos, sizeof in->pos);
        for (k = 0; k < 4; k++) in->color[k] = GL_NUB(x->col[k]);
        memcpy(in->normal, c->normal, sizeof in->normal);
        in->tc[0][0] = x->tc0[0];
        in->tc[0][1] = x->tc0[1];
        in->tc[1][0] = x->tc1[0];
        in->tc[1][1] = x->tc1[1];
        in->tc[0][2] = in->tc[1][2] = 0.0f;
        in->tc[0][3] = in->tc[1][3] = 1.0f;
        for (k = 2; k < GL_TEX_UNITS; k++) memcpy(in->tc[k], c->tc[k], sizeof in->tc[k]);
        memcpy(in->scolor, c->scolor, sizeof in->scolor);   /* not in the compact layout: the current ones */
        in->fog = c->fogcoord;
    }
}

/* ------------------------------------------------------------ clipping (2.11, 2.13.8) */

/* o = a + t (b - a) in clip space, every attribute alike; a is the vertex
 * inside, so an edge gives the same vertex from either end */
static void lerp(struct gl_tnl_out *o, const struct gl_tnl_out *a, const struct gl_tnl_out *b, GLfloat t)
{
    u32 k, u;
    for (k = 0; k < 4; k++) {
        o->eye[k] = a->eye[k] + t * (b->eye[k] - a->eye[k]);
        o->clip[k] = a->clip[k] + t * (b->clip[k] - a->clip[k]);
        o->color[0][k] = a->color[0][k] + t * (b->color[0][k] - a->color[0][k]);
        o->color[1][k] = a->color[1][k] + t * (b->color[1][k] - a->color[1][k]);
        o->spec[0][k] = a->spec[0][k] + t * (b->spec[0][k] - a->spec[0][k]);
        o->spec[1][k] = a->spec[1][k] + t * (b->spec[1][k] - a->spec[1][k]);
        for (u = 0; u < GL_TEX_UNITS; u++) o->tc[u][k] = a->tc[u][k] + t * (b->tc[u][k] - a->tc[u][k]);
    }
    o->dist = a->dist + t * (b->dist - a->dist);
}

/* the provoking vertex's colours under flat shading, both faces' primary
 * and secondary ones (2.13.7), copied before the vertices change */
struct flatc {
    GLfloat color[2][4], spec[2][4];
};

static void flat_get(struct flatc *f, const struct gl_tnl_out *v)
{
    memcpy(f->color, v->color, sizeof f->color);
    memcpy(f->spec, v->spec, sizeof f->spec);
}

static void flat_put(struct gl_tnl_out *v, const struct flatc *f)
{
    memcpy(v->color, f->color, sizeof v->color);
    memcpy(v->spec, f->spec, sizeof v->spec);
}

/* a vertex the clipping leaves; under flat shading with the provoking
 * vertex's colours fc */
static void clipped(const struct gl_context *c, struct gl_tnl_out *v, const struct flatc *fc)
{
    v->clipmask = 0;
    if (fc) flat_put(v, fc);
    window(c, v);
}

/* a position that is not a number: nothing of its primitive is drawn (its
 * clipmask has every plane, a comparison with it being false) */
static int nan_vertex(const struct gl_tnl_out *v)
{
    u32 k;
    for (k = 0; k < 4; k++)
        if (v->clip[k] != v->clip[k] || v->eye[k] != v->eye[k]) return 1;
    return 0;
}

int gl_tnl_clip_line(const struct gl_context *c, struct gl_tnl_out *a, struct gl_tnl_out *b,
                     const struct gl_tnl_out *flat)
{
    u32 any = a->clipmask | b->clipmask, p;
    GLfloat t0 = 0.0f, t1 = 1.0f;
    struct flatc fc;
    struct gl_tnl_out na, nb;
    if (a->clipmask & b->clipmask) return 0;
    if (flat) flat_get(&fc, flat);      /* flat may be a or b */
    if (!any) {
        if (flat) {
            flat_put(a, &fc);
            flat_put(b, &fc);
        }
        return 1;
    }
    if (nan_vertex(a) || nan_vertex(b)) return 0;
    for (p = 0; p < GL_TNL_CLIP_PLANES; p++) {
        GLfloat da, db, t;
        int ia, ib;
        if (!((any >> p) & 1)) continue;
        da = plane_dist(c, a, p);
        db = plane_dist(c, b, p);
        ia = da >= 0.0f;
        ib = db >= 0.0f;
        if (!ia && !ib) return 0;
        if (ia && ib) continue;
        t = da / (da - db);
        if (!(t == t)) return 0;        /* a distance that is not a number */
        if (!ia) {
            if (t > t0) t0 = t;
        } else if (t < t1) {
            t1 = t;
        }
    }
    if (!(t0 <= t1)) return 0;          /* past a corner of the volume */
    /* each new end from the end it replaces */
    na = *a;
    nb = *b;
    if (t0 > 0.0f) lerp(&na, b, a, 1.0f - t0);
    if (t1 < 1.0f) lerp(&nb, a, b, t1);
    na.edge = a->edge;
    nb.edge = b->edge;
    *a = na;
    *b = nb;
    clipped(c, a, flat ? &fc : NULL);
    clipped(c, b, flat ? &fc : NULL);
    return 1;
}

/* Sutherland and Hodgman's, a plane at a time over the planes a vertex is
 * outside of. Edge flags (2.13.8): a new vertex that begins the edge along
 * the plane begins a boundary edge; one that ends it continues the cut
 * edge with that edge's flag */
u32 gl_tnl_clip_poly(const struct gl_context *c, struct gl_tnl_out *v, u32 n, struct gl_tnl_out *tmp, u32 cap,
                     const struct gl_tnl_out *flat)
{
    struct gl_tnl_out *src = v, *dst = tmp;
    u32 any = 0, all = ~0u, i, p;
    struct flatc fc;
    if (n < 3) return 0;
    if (flat) flat_get(&fc, flat);      /* flat may be one of v */
    for (i = 0; i < n; i++) {
        any |= v[i].clipmask;
        all &= v[i].clipmask;
    }
    if (all) return 0;
    if (!any) {
        if (flat)
            for (i = 0; i < n; i++) flat_put(&v[i], &fc);
        return n;
    }
    for (i = 0; i < n; i++)
        if (v[i].clipmask && nan_vertex(&v[i])) return 0;
    for (p = 0; p < GL_TNL_CLIP_PLANES; p++) {
        struct gl_tnl_out *sw;
        GLfloat da, db, t = 0.0f;
        u32 m = 0;
        if (!((any >> p) & 1)) continue;
        db = plane_dist(c, &src[0], p);
        for (i = 0; i < n; i++) {
            const struct gl_tnl_out *a = &src[i], *b = &src[i + 1 < n ? i + 1 : 0];
            int ia, ib;
            da = db;
            db = plane_dist(c, b, p);
            ia = da >= 0.0f;
            ib = db >= 0.0f;
            /* where the edge crosses the plane, from its end inside */
            if (ia != ib) {
                t = ia ? da / (da - db) : db / (db - da);
                if (!(t == t)) return 0;                /* a distance that is not a number */
            }
            if (ia) {
                if (m < cap) dst[m++] = *a;
                if (!ib && m < cap) {
                    lerp(&dst[m], a, b, t);
                    dst[m].edge = 1;
                    dst[m].clipmask = 0;
                    m++;
                }
            } else if (ib && m < cap) {
                lerp(&dst[m], b, a, t);
                dst[m].edge = a->edge;
                dst[m].clipmask = 0;
                m++;
            }
        }
        n = m;
        if (n < 3) return 0;
        sw = src;
        src = dst;
        dst = sw;
    }
    for (i = 0; i < n; i++) {
        if (src != v) v[i] = src[i];
        clipped(c, &v[i], flat ? &fc : NULL);
    }
    return n;
}

/* ------------------------------------------------------------ facing (2.13.1, 3.5.1) */

int gl_tnl_front(const struct gl_context *c, const struct gl_tnl_out *v, u32 n, GLfloat *area)
{
    double a = 0.0;
    u32 i;
    for (i = 0; i < n; i++) {
        const GLfloat *p = v[i].win, *q = v[i + 1 < n ? i + 1 : 0].win;
        a += (double)p[0] * q[1] - (double)q[0] * p[1];
    }
    a *= 0.5;
    if (area) *area = (GLfloat)a;
    /* 3.5.1: front facing if the area, its sign reversed under GL_CW, is
     * positive; a polygon without area is back facing */
    return c->st.front_face == GL_CCW ? a > 0.0 : a < 0.0;
}
