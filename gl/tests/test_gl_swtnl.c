/* SPDX-License-Identifier: MIT */
/* test_gl_swtnl.c - the CPU's vertex pipeline (gl/swtnl.c; docs/history/plans/
 * gl11-plan.md WP7a) on the host:
 *   - the differential test: random GL state (modelview, projection,
 *     lights of every type, materials of both faces, the colour material,
 *     the viewer, normalisation, coordinate generation and texture
 *     matrices of both units, clip planes, the fog distance) set through
 *     the API, random vertices through gl_tnl_vertex and through the
 *     generated vertex program in the interpreter with the keys and
 *     constants a draw would get (ffmap.c): clip position, lit colour,
 *     both units' coordinates, the fog distance, the clip planes' sides,
 *     the back colour (the program's BCOLOR0 under two-sided lighting),
 *     GL 1.2's separate specular colour (the secondary colours against
 *     the program's COLOR1 and BCOLOR1, the primary ones without the
 *     term), GL 1.4's secondary colour without lighting (the program's
 *     COLOR1 under GL_COLOR_SUM) and fog coordinate (the program's FOG0
 *     under GL_FOG_COORDINATE_SOURCE GL_FOG_COORDINATE), with positions of
 *     any w;
 *   - GL's letter: a w other than 1, the window coordinates, lighting
 *     cases worked by hand, the inputs from the current values, an array
 *     element and the immediate layouts;
 *   - clipping: lines and convex polygons against the view volume and
 *     clip planes, judged by sampling the primitive in doubles (a point
 *     of it is inside the volume if and only if it is in what is left),
 *     the attributes' interpolation, the edge flags, facing. */
#include "gltest.h"
#include "interp/interp.h"
#include "frontend/ffconst.h"
#include "ir/ir.h"
#include <math.h>

#define X(name) ((gl_pfn_##name)gl_ext_table[GL_X_##name])

static GLenum err(void)
{
    GLenum e = G(GetError)();
    while (G(GetError)() != GL_NO_ERROR) { }
    return e;
}

static u32 rng = 20261120u;
static u32 rnu(void)
{
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
}
static double rnd(double lo, double hi)
{
    return lo + (hi - lo) * (double)(rnu() & 0xffff) / 65535.0;
}
static int chance(double p)
{
    return rnd(0, 1) < p;
}

static int close_f(double a, double b, double tol)
{
    if (isnan(a) || isnan(b)) return isnan(a) && isnan(b);
    return fabs(a - b) <= tol * (1.0 + (fabs(a) > fabs(b) ? fabs(a) : fabs(b)));
}

/* ------------------------------------------------------------ random state */

static void rand_color(GLfloat *f, double lo, double hi)
{
    f[0] = (GLfloat)rnd(lo, hi);
    f[1] = (GLfloat)rnd(lo, hi);
    f[2] = (GLfloat)rnd(lo, hi);
    f[3] = (GLfloat)rnd(0, 1);
}

static void rand_matrix(int kind)
{
    GLfloat m[16];
    u32 k;
    G(LoadIdentity)();
    switch (kind) {
    case 0: break;
    case 1:                             /* rigid */
        G(Translatef)((GLfloat)rnd(-2, 2), (GLfloat)rnd(-2, 2), (GLfloat)rnd(-6, -2));
        G(Rotatef)((GLfloat)rnd(0, 360), (GLfloat)rnd(-1, 1), (GLfloat)rnd(-1, 1), (GLfloat)rnd(0.1, 1));
        break;
    case 2: {                           /* a uniform scale */
        GLfloat s = (GLfloat)rnd(0.3, 3);
        G(Translatef)((GLfloat)rnd(-2, 2), (GLfloat)rnd(-2, 2), (GLfloat)rnd(-6, -2));
        G(Rotatef)((GLfloat)rnd(0, 360), (GLfloat)rnd(-1, 1), (GLfloat)rnd(0.1, 1), (GLfloat)rnd(-1, 1));
        G(Scalef)(s, s, s);
        break;
    }
    case 3:                             /* scales and a shear */
        G(Translatef)((GLfloat)rnd(-2, 2), (GLfloat)rnd(-2, 2), (GLfloat)rnd(-6, -2));
        G(Rotatef)((GLfloat)rnd(0, 360), (GLfloat)rnd(0.1, 1), (GLfloat)rnd(-1, 1), (GLfloat)rnd(-1, 1));
        G(Scalef)((GLfloat)rnd(0.4, 2), (GLfloat)rnd(0.4, 2), (GLfloat)rnd(0.4, 2));
        for (k = 0; k < 16; k++) m[k] = (k % 5) == 0 ? 1.0f : 0.0f;
        m[4] = (GLfloat)rnd(-0.5, 0.5);
        m[9] = (GLfloat)rnd(-0.5, 0.5);
        G(MultMatrixf)(m);
        break;
    default:                            /* anything, a w row too */
        for (k = 0; k < 16; k++) m[k] = (GLfloat)rnd(-1.5, 1.5);
        m[15] = (GLfloat)rnd(0.5, 2);
        G(LoadMatrixf)(m);
        break;
    }
}

static void rand_projection(void)
{
    double l = rnd(-2, -0.5), r = rnd(0.5, 2), b = rnd(-2, -0.5), t = rnd(0.5, 2), n = rnd(0.5, 2), f = n + rnd(4, 40);
    G(MatrixMode)(GL_PROJECTION);
    G(LoadIdentity)();
    switch (rnu() % 4) {
    case 0: G(Frustum)(l, r, b, t, n, f); break;
    case 1: G(Ortho)(l * 3, r * 3, b * 3, t * 3, n, f); break;
    case 2: break;
    default: rand_matrix(4); break;
    }
    G(MatrixMode)(GL_MODELVIEW);
}

static void rand_light(GLenum li)
{
    GLfloat f[4];
    int type = (int)(rnu() % 4);        /* directional, point, spot, directional with a cutoff */
    G(Enable)(li);
    rand_color(f, 0, 0.3); G(Lightfv)(li, GL_AMBIENT, f);
    rand_color(f, 0.1, 1); G(Lightfv)(li, GL_DIFFUSE, f);
    rand_color(f, 0, 1);
    if (chance(0.25)) f[0] = f[1] = f[2] = 0.0f;
    G(Lightfv)(li, GL_SPECULAR, f);
    f[0] = (GLfloat)rnd(-4, 4); f[1] = (GLfloat)rnd(-4, 4); f[2] = (GLfloat)rnd(-4, 4);
    f[3] = type == 0 || type == 3 ? 0.0f : (GLfloat)rnd(0.5, 2);
    G(Lightfv)(li, GL_POSITION, f);
    f[0] = (GLfloat)rnd(-1, 1); f[1] = (GLfloat)rnd(-1, 1); f[2] = (GLfloat)rnd(-1, 1);
    G(Lightfv)(li, GL_SPOT_DIRECTION, f);
    G(Lightf)(li, GL_SPOT_CUTOFF, type >= 2 ? (GLfloat)rnd(15, 90) : 180.0f);
    G(Lightf)(li, GL_SPOT_EXPONENT, type >= 2 && chance(0.7) ? (GLfloat)rnd(0, 20) : 0.0f);
    G(Lightf)(li, GL_CONSTANT_ATTENUATION, (GLfloat)rnd(0.5, 1.5));
    G(Lightf)(li, GL_LINEAR_ATTENUATION, chance(0.5) ? (GLfloat)rnd(0, 0.3) : 0.0f);
    G(Lightf)(li, GL_QUADRATIC_ATTENUATION, chance(0.5) ? (GLfloat)rnd(0, 0.05) : 0.0f);
}

static void rand_material(GLenum face, double shininess)
{
    GLfloat f[4];
    rand_color(f, 0, 1); G(Materialfv)(face, GL_AMBIENT, f);
    rand_color(f, 0, 1); G(Materialfv)(face, GL_DIFFUSE, f);
    rand_color(f, 0, 1);
    if (chance(0.3)) f[0] = f[1] = f[2] = 0.0f;
    G(Materialfv)(face, GL_SPECULAR, f);
    rand_color(f, 0, 0.2); G(Materialfv)(face, GL_EMISSION, f);
    G(Materialf)(face, GL_SHININESS, chance(0.2) ? 0.0f : (GLfloat)rnd(0, shininess));
}

struct st_info {
    int lighting, two, cm, fog_dist, sep;
    int sum, fogcoord;                  /* GL 1.4: GL_COLOR_SUM on, the fog coordinate as the fog source */
};

static void rand_state(struct st_info *si)
{
    static const GLenum coords[4] = { GL_S, GL_T, GL_R, GL_Q };
    static const GLenum cmm[5] = { GL_AMBIENT, GL_DIFFUSE, GL_SPECULAR, GL_EMISSION, GL_AMBIENT_AND_DIFFUSE };
    static const GLenum cmf[3] = { GL_FRONT, GL_BACK, GL_FRONT_AND_BACK };
    static const GLenum fdm[3] = { GL_EYE_PLANE_ABSOLUTE_NV, GL_EYE_PLANE, GL_EYE_RADIAL_NV };
    GLfloat f[4];
    GLdouble d[4];
    u32 i, u, k, mvkind = rnu() % 5, nz;
    double shin;
    memset(si, 0, sizeof *si);
    /* the normals: as transformed, GL_NORMALIZE or GL_RESCALE_NORMAL. A
     * normal longer than 2 can overflow the specular power, which both
     * keep finite (ffvs.c GL_POW_MAX; letter() has the case) */
    nz = chance(0.5) ? 1 : chance(0.3) ? 2 : 0;
    shin = 128;
    rand_projection();
    G(MatrixMode)(GL_MODELVIEW);
    rand_matrix((int)mvkind);
    G(Viewport)((GLint)(rnu() % 8), (GLint)(rnu() % 8), (GLsizei)(1 + rnu() % 24), (GLsizei)(1 + rnu() % 24));
    G(DepthRange)(rnd(0, 0.5), rnd(0.5, 1));
    /* lighting */
    si->lighting = chance(0.75);
    if (si->lighting) G(Enable)(GL_LIGHTING);
    else G(Disable)(GL_LIGHTING);
    {
        u32 nl = chance(0.1) ? 0 : chance(0.15) ? 8 : 1 + rnu() % 3;
        for (i = 0; i < 8; i++) G(Disable)(GL_LIGHT0 + i);
        for (i = 0; i < nl; i++) rand_light(GL_LIGHT0 + (nl == 8 ? i : rnu() % 8));
    }
    G(Disable)(GL_COLOR_MATERIAL);
    rand_material(GL_FRONT, shin);
    rand_material(GL_BACK, shin);
    rand_color(f, 0, 0.4);
    G(LightModelfv)(GL_LIGHT_MODEL_AMBIENT, f);
    G(LightModeli)(GL_LIGHT_MODEL_LOCAL_VIEWER, chance(0.5));
    si->two = chance(0.5);
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, si->two);
    /* GL 1.2's colour control (GL_EXT_separate_specular_color's row under GL_OPT_EXT_TEST) */
    si->sep = chance(0.5);
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, si->sep ? GL_SEPARATE_SPECULAR_COLOR : GL_SINGLE_COLOR);
    si->cm = chance(0.5);
    if (si->cm) {
        G(ColorMaterial)(cmf[rnu() % 3], cmm[rnu() % 5]);
        G(Enable)(GL_COLOR_MATERIAL);
    }
    G(Disable)(GL_NORMALIZE);
    G(Disable)(GL_RESCALE_NORMAL_EXT);
    if (nz == 1) G(Enable)(GL_NORMALIZE);
    else if (nz == 2) G(Enable)(GL_RESCALE_NORMAL_EXT);
    /* coordinate generation and the texture matrices of every unit */
    for (u = 0; u < GL_TEX_UNITS; u++) {
        X(ActiveTextureARB)(GL_TEXTURE0_ARB + u);
        for (k = 0; k < 4; k++) {
            GLenum m = GL_EYE_LINEAR;
            switch (rnu() % 6) {
            case 0: m = GL_OBJECT_LINEAR; break;
            case 1: m = GL_EYE_LINEAR; break;
            case 2: if (k < 2) m = GL_SPHERE_MAP; break;
            case 3: if (k < 3) m = GL_REFLECTION_MAP_ARB; break;
            case 4: if (k < 3) m = GL_NORMAL_MAP_ARB; break;
            default: m = GL_OBJECT_LINEAR; break;
            }
            G(TexGeni)(coords[k], GL_TEXTURE_GEN_MODE, (GLint)m);
            for (i = 0; i < 4; i++) d[i] = rnd(-1, 1);
            G(TexGendv)(coords[k], GL_OBJECT_PLANE, d);
            for (i = 0; i < 4; i++) d[i] = rnd(-1, 1);
            if (mvkind != 4) G(TexGendv)(coords[k], GL_EYE_PLANE, d);
            if (chance(0.45)) G(Enable)(GL_TEXTURE_GEN_S + k);
            else G(Disable)(GL_TEXTURE_GEN_S + k);
        }
        G(MatrixMode)(GL_TEXTURE);
        switch (rnu() % 3) {
        case 0: G(LoadIdentity)(); break;
        case 1: rand_matrix(3); break;
        default: rand_matrix(4); break;
        }
        G(MatrixMode)(GL_MODELVIEW);
    }
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    /* clip planes (through the inverse modelview, 2.11) */
    for (i = 0; i < GL_CLIP_PLANES; i++) {
        if (chance(0.25)) {
            for (k = 0; k < 4; k++) d[k] = rnd(-1, 1);
            d[3] += 2;                  /* most of the vertices inside */
            G(ClipPlane)(GL_CLIP_PLANE0 + i, d);
            G(Enable)(GL_CLIP_PLANE0 + i);
        } else {
            G(Disable)(GL_CLIP_PLANE0 + i);
        }
    }
    G(Enable)(GL_FOG);
    si->fog_dist = (int)fdm[rnu() % 3];
    G(Fogi)(GL_FOG_DISTANCE_MODE_NV, si->fog_dist);
    /* GL 1.4 (the pending rows under GL_OPT_EXT_TEST): the colour sum, the fog source */
    si->sum = chance(0.5);
    if (si->sum) G(Enable)(GL_COLOR_SUM);
    else G(Disable)(GL_COLOR_SUM);
    si->fogcoord = chance(0.3);
    G(Fogi)(GL_FOG_COORDINATE_SOURCE, si->fogcoord ? GL_FOG_COORDINATE : GL_FRAGMENT_DEPTH);
}

/* ------------------------------------------------------------ the differential test */

/* how close a colour or a coordinate must be to the program's (relative
 * to 1 + its size): the two differ by util.c's powers and square roots
 * against libm's (over 60000 states and 21 million values: one beyond
 * 1e-5, at 2e-5; 89 of 7 million beyond 1e-6). The position is the same
 * arithmetic */
#ifndef SWTNL_TOL
#define SWTNL_TOL 1e-4
#endif

static u32 nstate, nvert, ncmp, nmis, nback, nnormfix, nwne1, nwdiv, nsec, nbsec, nunlit, nfogc;

struct prog {
    struct ffvs_key vk;
    struct sh_ir_module vs;
    GLfloat vc[256][4];
    int ok;
};

/* the vertex program and constants a draw of context k would get */
static void prog_build(struct prog *p, const struct gl_context *k)
{
    struct ffps_key pk;
    struct sh_diag d;
    gl_ffmap_keys(k, &p->vk, &pk);
    /* GL_NORMALIZE (2.10.3: the normal is normalised whatever reads it,
     * a light or a sphere, reflection or normal map without lighting):
     * the key has it wherever it reads the normal */
    if (p->vk.normal && !p->vk.normalize && ((k->st.en >> GLC_NORMALIZE) & 1)) nnormfix++;
    p->ok = sh_build_ffvs(&p->vk, &p->vs, &d) == SH_OK;
    CHECKF(p->ok, "ffvs: %s", d.msg);
    gl_ffmap_vs_constants(k, p->vc, 256);
}

static int prog_run(struct prog *p, const struct gl_tnl_in *in, struct sh_interp_io *io)
{
    struct sh_diag d;
    u32 i, k;
    sh_interp_io_init(io);
    io->fconst = (const float (*)[4])p->vc;
    io->nfconst = 256;
    for (i = 0; i < p->vs.ninput; i++) {
        float *x = io->inputs[i];
        x[0] = x[1] = x[2] = 0;
        x[3] = 1;
        switch (p->vs.inputs[i].usage) {
        case IR_SEM_POSITION: for (k = 0; k < 4; k++) x[k] = in->pos[k]; break;
        case IR_SEM_NORMAL: for (k = 0; k < 3; k++) x[k] = in->normal[k]; break;
        case IR_SEM_COLOR:
            for (k = 0; k < 4; k++) x[k] = p->vs.inputs[i].usage_index ? in->scolor[k] : in->color[k];
            break;
        case IR_SEM_FOG: x[0] = in->fog; break;
        case IR_SEM_TEXCOORD: for (k = 0; k < 4; k++) x[k] = in->tc[p->vs.inputs[i].usage_index][k]; break;
        default: break;
        }
    }
    if (sh_interp_run(&p->vs, io, &d) != SH_OK) {
        CHECKF(0, "vs run: %s", d.msg);
        return 0;
    }
    return 1;
}

/* one component pair; a mismatch is counted and the first few are shown */
static void cmp(const char *what, u32 state, u32 v, u32 comp, double got, double want, double tol)
{
    ncmp++;
    if (close_f(got, want, tol)) return;
    if (nmis++ < 12)
        fprintf(stderr, "  state %u vertex %u: %s[%u] is %.9g, the vertex program says %.9g\n", state, v, what, comp,
                got, want);
}

static void differential(u32 states, u32 verts)
{
    static struct gl_context K;         /* the context as a draw with both units sampling would see it */
    static struct prog P;
    u32 s, v, k, u;
    for (s = 0; s < states; s++) {
        struct st_info si;
        rand_state(&si);
        CHECKF(err() == GL_NO_ERROR, "state %u: a GL error", s);
        /* every unit's coordinates with their four components: both units
         * on, q in the sources (ffmap.c texcoords) */
        K = *C;
        for (u = 0; u < GL_TEX_UNITS; u++) {
            K.unit_on[u] = 1;
            K.unit_cube[u] = 0;
            K.unit_base[u] = GL_BASE_RGBA;
        }
        K.src_q = (1u << GL_TEX_UNITS) - 1u;
        prog_build(&P, &K);
        if (!P.ok) continue;
        /* the back colours are the program's under two-sided lighting, and only then */
        CHECKF((ir_find_output(&P.vs, IR_SEM_BCOLOR, 0) >= 0) == (si.lighting && si.two) &&
               (ir_find_output(&P.vs, IR_SEM_BCOLOR, 1) >= 0) == (si.lighting && si.two) && P.vk.gl_pos_w == 1,
               "state %u: the key's two sides or position w", s);
        for (v = 0; v < verts; v++) {
            struct gl_tnl_in in;
            struct gl_tnl_out out, pos;
            struct sh_interp_io io;
            s32 o;
            in.pos[0] = (GLfloat)rnd(-3, 3); in.pos[1] = (GLfloat)rnd(-3, 3); in.pos[2] = (GLfloat)rnd(-3, 3);
            /* w: 1 for most, else any, negative ones and 0 among them */
            in.pos[3] = chance(0.6) ? 1.0f : chance(0.1) ? 0.0f : (GLfloat)(rnd(0.25, 3) * (chance(0.25) ? -1 : 1));
            if (in.pos[3] != 1.0f) nwne1++;
            for (k = 0; k < 3; k++) in.normal[k] = (GLfloat)rnd(-1, 1);
            if (chance(0.5)) {          /* a unit normal */
                double l = sqrt(in.normal[0] * in.normal[0] + in.normal[1] * in.normal[1] + in.normal[2] * in.normal[2]);
                if (l > 0) for (k = 0; k < 3; k++) in.normal[k] = (GLfloat)(in.normal[k] / l);
            }
            for (k = 0; k < 4; k++) in.color[k] = (GLfloat)rnd(-0.2, 1.2);
            for (k = 0; k < 4; k++) in.scolor[k] = (GLfloat)rnd(-0.2, 1.2);
            in.fog = (GLfloat)rnd(-20, 20);
            for (u = 0; u < GL_TEX_UNITS; u++)
                for (k = 0; k < 4; k++) in.tc[u][k] = (GLfloat)rnd(-2, 2);
            memset(&out, 0xa5, sizeof out);
            gl_tnl_vertex(C, &in, &out);
            if (!prog_run(&P, &in, &io)) break;
            nvert++;
            /* the position, exactly the program's arithmetic */
            o = ir_find_output(&P.vs, IR_SEM_POSITION, 0);
            for (k = 0; k < 4; k++) cmp("clip", s, v, k, out.clip[k], io.outputs[o][k], 1e-6);
            o = ir_find_output(&P.vs, IR_SEM_COLOR, 0);
            /* an eye w other than 1 (the position's, the arbitrary
             * modelview's): both light and reflect at eye / w (2.13.1, 2.10.4) */
            if (out.eye[3] != 1.0f) nwdiv++;
            for (k = 0; k < 4; k++) cmp("colour", s, v, k, out.color[0][k], io.outputs[o][k], SWTNL_TOL);
            for (u = 0; u < GL_TEX_UNITS; u++) {
                static const char *const tcn[4] = { "tc0", "tc1", "tc2", "tc3" };
                o = ir_find_output(&P.vs, IR_SEM_TEXCOORD, u);
                if (o < 0) { CHECKF(0, "state %u: no TEXCOORD%u", s, u); continue; }
                for (k = 0; k < 4; k++) cmp(tcn[u & 3], s, v, k, out.tc[u][k], io.outputs[o][k], SWTNL_TOL);
            }
            o = ir_find_output(&P.vs, IR_SEM_FOG, 0);
            if (o < 0) {
                CHECKF(0, "state %u: no FOG0", s);
            } else if (si.fogcoord) {           /* GL 1.4: the fog coordinate as it is, exactly */
                cmp("fog coordinate", s, v, 0, out.dist, io.outputs[o][0], 0);
                CHECK(out.dist == in.fog);
                nfogc++;
            } else {
                cmp("dist", s, v, 0, out.dist, si.fog_dist == GL_EYE_PLANE_ABSOLUTE_NV ? fabs(io.outputs[o][0])
                                                                                       : io.outputs[o][0], 1e-5);
            }
            /* the clip planes: the program's distances' signs */
            for (k = 0; k < GL_CLIP_PLANES; k++) {
                int on = G(IsEnabled)(GL_CLIP_PLANE0 + k);
                o = ir_find_output(&P.vs, IR_SEM_CLIPDIST, k);
                if (!on) { CHECK(o < 0 && !(out.clipmask & GL_TNL_CLIP_USER(k))); continue; }
                if (o < 0) { CHECKF(0, "state %u: no CLIPDIST%u", s, k); continue; }
                ncmp++;
                if (((out.clipmask & GL_TNL_CLIP_USER(k)) != 0) != !(io.outputs[o][0] >= 0.0f) && nmis++ < 12)
                    fprintf(stderr, "  state %u vertex %u: clip plane %u: mask 0x%x, CLIPDIST %.9g\n", s, v, k,
                            out.clipmask, (double)io.outputs[o][0]);
            }
            /* the view volume's bits and the window coordinates from the program's position, in doubles */
            o = ir_find_output(&P.vs, IR_SEM_POSITION, 0);
            {
                const float *q = io.outputs[o];
                u32 want = 0;
                GLint vp[4];
                GLfloat dr[2];
                if (!(q[3] + q[0] >= 0)) want |= 1;
                if (!(q[3] - q[0] >= 0)) want |= 2;
                if (!(q[3] + q[1] >= 0)) want |= 4;
                if (!(q[3] - q[1] >= 0)) want |= 8;
                if (!(q[3] + q[2] >= 0)) want |= 16;
                if (!(q[3] - q[2] >= 0)) want |= 32;
                ncmp++;
                if ((out.clipmask & GL_TNL_CLIP_VIEW) != want && nmis++ < 12)
                    fprintf(stderr, "  state %u vertex %u: view volume mask 0x%x, expected 0x%x\n", s, v, out.clipmask, want);
                G(GetIntegerv)(GL_VIEWPORT, vp);
                G(GetFloatv)(GL_DEPTH_RANGE, dr);
                if (!want && q[3] > 0) {
                    double w = q[3];
                    cmp("win", s, v, 0, out.win[0], vp[0] + (q[0] / w + 1) * vp[2] / 2.0, 1e-5);
                    cmp("win", s, v, 1, out.win[1], vp[1] + (q[1] / w + 1) * vp[3] / 2.0, 1e-5);
                    cmp("win", s, v, 2, out.win[2], dr[0] + (q[2] / w + 1) * ((double)dr[1] - dr[0]) / 2.0, 1e-5);
                    cmp("win", s, v, 3, out.win[3], w, 1e-6);
                } else {
                    CHECK(out.win[0] == 0 && out.win[1] == 0 && out.win[2] == 0 && out.win[3] == 0);
                }
            }
            CHECK(out.edge == 1);
            /* the secondary colour: the program's COLOR1 under GL 1.2's
             * separate specular colour (its alpha, which nothing reads, is
             * the material's; GL's is 0), else 0 as GL 1.1's one colour;
             * GL 1.4 without lighting the current one, clamped, alpha too:
             * the program's COLOR1 under GL_COLOR_SUM (else the program
             * writes 0, the colour sum not reading it) */
            o = ir_find_output(&P.vs, IR_SEM_COLOR, 1);
            if (o < 0) {
                CHECKF(0, "state %u: no COLOR1", s);
            } else if (!si.lighting) {
                for (k = 0; k < 4; k++) {
                    double w = in.scolor[k] < 0 ? 0 : in.scolor[k] > 1 ? 1 : in.scolor[k];
                    CHECK(out.spec[0][k] == (GLfloat)w && out.spec[1][k] == (GLfloat)w);
                    if (si.sum) cmp("secondary (unlit)", s, v, k, out.spec[0][k], io.outputs[o][k], 0);
                    else CHECK(io.outputs[o][k] == 0.0f);
                }
                if (si.sum) nunlit++;
            } else {
                for (k = 0; k < 3; k++) cmp("secondary", s, v, k, out.spec[0][k], io.outputs[o][k], SWTNL_TOL);
                CHECK(out.spec[0][3] == 0.0f);
                if (!si.sep) CHECK(out.spec[0][0] == 0 && out.spec[0][1] == 0 && out.spec[0][2] == 0);
                if (si.sep && (out.spec[0][0] > 0 || out.spec[0][1] > 0 || out.spec[0][2] > 0)) nsec++;
            }
            /* the back colours: the program's own (its BCOLOR1 0 under GL 1.1's one colour) */
            o = ir_find_output(&P.vs, IR_SEM_BCOLOR, 0);
            if (o >= 0) {
                s32 o1 = ir_find_output(&P.vs, IR_SEM_BCOLOR, 1);
                for (k = 0; k < 4; k++) cmp("back colour", s, v, k, out.color[1][k], io.outputs[o][k], SWTNL_TOL);
                if (o1 < 0) CHECKF(0, "state %u: no BCOLOR1", s);
                else if (!si.sep)
                    CHECK(io.outputs[o1][0] == 0 && io.outputs[o1][1] == 0 && io.outputs[o1][2] == 0 && io.outputs[o1][3] == 0);
                if (o1 >= 0)
                    for (k = 0; k < 3; k++) cmp("back secondary", s, v, k, out.spec[1][k], io.outputs[o1][k], SWTNL_TOL);
                CHECK(out.spec[1][3] == 0.0f);
                if (si.sep && (out.spec[1][0] > 0 || out.spec[1][1] > 0 || out.spec[1][2] > 0)) nbsec++;
                nback++;
            } else {
                CHECK(memcmp(out.color[0], out.color[1], sizeof out.color[0]) == 0 &&
                      memcmp(out.spec[0], out.spec[1], sizeof out.spec[0]) == 0);
            }
            /* the position alone is the same position */
            gl_tnl_position(C, in.pos, &pos);
            CHECK(memcmp(pos.eye, out.eye, sizeof pos.eye) == 0 && memcmp(pos.clip, out.clip, sizeof pos.clip) == 0 &&
                  memcmp(pos.win, out.win, sizeof pos.win) == 0 && pos.clipmask == out.clipmask && pos.edge == 1);
        }
        ir_module_fini(&P.vs);
        nstate++;
    }
    CHECKF(nmis == 0, "%u of %u compared values differ from the vertex program's", nmis, ncmp);
    CHECKF(nnormfix == 0, "%u programs read a normal without GL_NORMALIZE's normalisation", nnormfix);
}

/* ------------------------------------------------------------ GL's letter */

/* GL's initial state for what this file changes */
static void reset(void)
{
    static const GLenum coords[4] = { GL_S, GL_T, GL_R, GL_Q };
    static const GLfloat black[4] = { 0, 0, 0, 1 }, amb[4] = { 0.2f, 0.2f, 0.2f, 1 }, dif[4] = { 0.8f, 0.8f, 0.8f, 1 };
    u32 i, u, k;
    G(MatrixMode)(GL_PROJECTION);
    G(LoadIdentity)();
    for (u = 0; u < GL_TEX_UNITS; u++) {
        X(ActiveTextureARB)(GL_TEXTURE0_ARB + u);
        G(MatrixMode)(GL_TEXTURE);
        G(LoadIdentity)();
        for (k = 0; k < 4; k++) {
            G(Disable)(GL_TEXTURE_GEN_S + k);
            G(TexGeni)(coords[k], GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
        }
    }
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    G(Viewport)(0, 0, 32, 32);
    G(DepthRange)(0, 1);
    G(Disable)(GL_LIGHTING);
    G(Disable)(GL_COLOR_MATERIAL);
    G(Disable)(GL_NORMALIZE);
    G(Disable)(GL_RESCALE_NORMAL_EXT);
    G(Disable)(GL_FOG);
    G(Fogi)(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE_ABSOLUTE_NV);
    G(Disable)(GL_COLOR_SUM);
    G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);
    X(SecondaryColor3f)(0, 0, 0);
    X(FogCoordf)(0);
    for (i = 0; i < 8; i++) G(Disable)(GL_LIGHT0 + i);
    for (i = 0; i < GL_CLIP_PLANES; i++) G(Disable)(GL_CLIP_PLANE0 + i);
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 0);
    G(LightModeli)(GL_LIGHT_MODEL_LOCAL_VIEWER, 0);
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    G(LightModelfv)(GL_LIGHT_MODEL_AMBIENT, amb);
    G(Materialfv)(GL_FRONT_AND_BACK, GL_AMBIENT, amb);
    G(Materialfv)(GL_FRONT_AND_BACK, GL_DIFFUSE, dif);
    G(Materialfv)(GL_FRONT_AND_BACK, GL_SPECULAR, black);
    G(Materialfv)(GL_FRONT_AND_BACK, GL_EMISSION, black);
    G(Materialf)(GL_FRONT_AND_BACK, GL_SHININESS, 0.0f);
    G(ColorMaterial)(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
    G(FrontFace)(GL_CCW);
    G(Color4f)(1, 1, 1, 1);
    G(Normal3f)(0, 0, 1);
    G(TexCoord4f)(0, 0, 0, 1);
    X(MultiTexCoord4fARB)(GL_TEXTURE1_ARB, 0, 0, 0, 1);
    CHECK(err() == GL_NO_ERROR);
}

static int near4(const GLfloat *a, double x, double y, double z, double w, double tol)
{
    return fabs(a[0] - x) <= tol && fabs(a[1] - y) <= tol && fabs(a[2] - z) <= tol && fabs(a[3] - w) <= tol;
}

static void letter(void)
{
    struct gl_tnl_in in;
    struct gl_tnl_out o;
    GLfloat f[4];
    GLdouble d[4];
    reset();

    /* 2.10: the position with its w; 2.10.1: the window coordinates of
     * viewport (4, 8, 16, 20) and depth range (0.25, 0.75) */
    gl_tnl_in_current(C, &in);
    CHECK(near4(in.pos, 0, 0, 0, 1, 0) && near4(in.color, 1, 1, 1, 1, 0) && in.normal[2] == 1.0f &&
          near4(in.tc[0], 0, 0, 0, 1, 0) && near4(in.tc[1], 0, 0, 0, 1, 0));
    G(Translatef)(1, 2, 3);
    G(MatrixMode)(GL_PROJECTION);
    G(Frustum)(-1, 1, -1, 1, 1, 10);
    G(MatrixMode)(GL_MODELVIEW);
    G(Viewport)(4, 8, 16, 20);
    G(DepthRange)(0.25, 0.75);
    in.pos[0] = -2; in.pos[1] = -6; in.pos[2] = -14; in.pos[3] = 2;    /* eye (0, -2, -8, 2): (0, -1, -4) */
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.eye, 0, -2, -8, 2, 1e-6));
    /* the frustum: x' = x, y' = y, z' = -(11 z + 20 w) / 9, w' = -z */
    CHECK(near4(o.clip, 0, -2, (88 - 40) / 9.0, 8, 1e-5) && o.clipmask == 0);
    CHECK(near4(o.win, 4 + 8, 8 + 10 * (1 - 0.25), 0.5 + 0.25 * (48 / 9.0 / 8), 8, 1e-5));
    CHECK(o.dist == 8.0f && near4(o.color[0], 1, 1, 1, 1, 0) && near4(o.color[1], 1, 1, 1, 1, 0) && o.edge == 1);
    in.pos[2] = -40;                    /* beyond the far plane: z' > w' */
    gl_tnl_vertex(C, &in, &o);
    CHECK(o.clipmask == 0x20 && near4(o.win, 0, 0, 0, 0, 0));
    in.pos[0] = 60; in.pos[2] = -14;    /* right of the volume */
    gl_tnl_vertex(C, &in, &o);
    CHECK(o.clipmask == 0x02);
    in.pos[0] = -2; in.pos[2] = 4;      /* behind the eye: w' < 0, outside every plane pair's one side */
    gl_tnl_vertex(C, &in, &o);
    CHECK((o.clipmask & 0x10) && o.clip[3] < 0);
    /* a clip plane y >= -0.5 in eye coordinates (given under the identity) */
    G(PushMatrix)();
    G(LoadIdentity)();
    d[0] = 0; d[1] = 1; d[2] = 0; d[3] = 0.5;
    G(ClipPlane)(GL_CLIP_PLANE0 + 2, d);
    G(PopMatrix)();
    in.pos[0] = -2; in.pos[1] = -6; in.pos[2] = -14; in.pos[3] = 2;
    gl_tnl_vertex(C, &in, &o);
    CHECK(o.clipmask == 0);
    G(Enable)(GL_CLIP_PLANE0 + 2);
    gl_tnl_vertex(C, &in, &o);          /* 0 * 0 + 1 * -2 + 0.5 * 2 < 0 */
    CHECK(o.clipmask == GL_TNL_CLIP_USER(2) && o.win[3] == 8.0f);
    G(Disable)(GL_CLIP_PLANE0 + 2);
    /* the unlit colour is clamped (2.13.6) */
    in.color[0] = 1.5f; in.color[1] = -0.5f; in.color[2] = 0.25f; in.color[3] = 2;
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.color[0], 1, 0, 0.25, 1, 0) && near4(o.color[1], 1, 0, 0.25, 1, 0));
    /* the fog distances of eye (3, -4, -12, 1) */
    G(LoadIdentity)();
    in.pos[0] = 3; in.pos[1] = -4; in.pos[2] = -12; in.pos[3] = 1;
    gl_tnl_vertex(C, &in, &o);
    CHECK(o.dist == 12.0f);
    G(Fogi)(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE);
    gl_tnl_vertex(C, &in, &o);
    CHECK(o.dist == -12.0f);
    G(Fogi)(GL_FOG_DISTANCE_MODE_NV, GL_EYE_RADIAL_NV);
    gl_tnl_vertex(C, &in, &o);
    CHECK(fabs(o.dist - 13.0) < 1e-5);
    G(Fogi)(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE_ABSOLUTE_NV);

    /* 2.10.4 with w: an object plane's fourth term takes the vertex's w;
     * a unit's coordinates are generated though no texture is enabled;
     * 2.10.2: the texture matrix on all four */
    reset();
    d[0] = 1; d[1] = 2; d[2] = 3; d[3] = 4;
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    G(TexGendv)(GL_S, GL_OBJECT_PLANE, d);
    G(Enable)(GL_TEXTURE_GEN_S);
    d[0] = 0; d[1] = 0; d[2] = 1; d[3] = 0.5;
    G(TexGendv)(GL_Q, GL_EYE_PLANE, d);
    G(Enable)(GL_TEXTURE_GEN_Q);
    G(Translatef)(0, 0, -5);
    gl_tnl_in_current(C, &in);
    in.pos[0] = 1; in.pos[1] = 1; in.pos[2] = 1; in.pos[3] = 0.5f;
    in.tc[0][1] = 7; in.tc[0][2] = 8;
    in.tc[1][0] = 0.5f; in.tc[1][1] = 0.25f; in.tc[1][2] = -1; in.tc[1][3] = 2;
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(MatrixMode)(GL_TEXTURE);
    G(Translatef)(1, 2, 3);
    G(Scalef)(2, 2, 2);
    G(MatrixMode)(GL_MODELVIEW);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    gl_tnl_vertex(C, &in, &o);
    /* s = 1 + 2 + 3 + 4 * 0.5; q = z_eye + 0.5 w_eye = (1 - 2.5) + 0.25 */
    CHECK(near4(o.tc[0], 8, 7, 8, -1.25, 1e-6));
    CHECK(near4(o.tc[1], 2 * 0.5 + 2, 2 * 0.25 + 4, -2 + 6, 2, 1e-6));

    /* 2.13.1 by hand: one directional light from +z, white diffuse 0.5,
     * ambient 0.25 red; material ambient (1, 1, 1), diffuse (0.5, 1, 0.25,
     * 0.75), emission (0, 0, 0.125); the scene ambient 0.
     * front, n = (0, 0.6, 0.8): r = 0.25 + 0.5 * 0.8 * 0.5, g = 0.5 * 0.8,
     * b = 0.125 + 0.5 * 0.8 * 0.25; the back is not lit by it */
    reset();
    f[0] = f[1] = f[2] = 0; f[3] = 1;
    G(LightModelfv)(GL_LIGHT_MODEL_AMBIENT, f);
    f[0] = 0.25f; G(Lightfv)(GL_LIGHT0, GL_AMBIENT, f);
    f[0] = f[1] = f[2] = 0.5f; G(Lightfv)(GL_LIGHT0, GL_DIFFUSE, f);
    f[0] = f[1] = f[2] = 0; G(Lightfv)(GL_LIGHT0, GL_SPECULAR, f);
    f[0] = 0; f[1] = 0; f[2] = 2; f[3] = 0; G(Lightfv)(GL_LIGHT0, GL_POSITION, f);
    f[0] = f[1] = f[2] = f[3] = 1; G(Materialfv)(GL_FRONT, GL_AMBIENT, f);
    f[0] = 0.5f; f[1] = 1; f[2] = 0.25f; f[3] = 0.75f; G(Materialfv)(GL_FRONT, GL_DIFFUSE, f);
    f[0] = 0; f[1] = 0; f[2] = 0.125f; f[3] = 1; G(Materialfv)(GL_FRONT, GL_EMISSION, f);
    f[0] = 0; f[1] = 0; f[2] = 0; f[3] = 0.5f; G(Materialfv)(GL_BACK, GL_AMBIENT, f);
    f[0] = 1; f[1] = 0.5f; f[2] = 0.25f; f[3] = 0.25f; G(Materialfv)(GL_BACK, GL_DIFFUSE, f);
    f[0] = 0.125f; f[1] = 0; f[2] = 0; f[3] = 1; G(Materialfv)(GL_BACK, GL_EMISSION, f);
    G(Enable)(GL_LIGHT0);
    G(Enable)(GL_LIGHTING);
    gl_tnl_in_current(C, &in);
    in.normal[0] = 0; in.normal[1] = 0.6f; in.normal[2] = 0.8f;
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.color[0], 0.25 + 0.2, 0.4, 0.125 + 0.1, 0.75, 1e-6));
    CHECK(memcmp(o.color[0], o.color[1], sizeof o.color[0]) == 0);      /* one-sided: the back is the front */
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 1);
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.color[0], 0.45, 0.4, 0.225, 0.75, 1e-6));
    CHECK(near4(o.color[1], 0.125, 0, 0, 0.25, 1e-6));                  /* -n faces away: emission + 0 * ambient */
    in.normal[2] = -0.8f;               /* now the back faces the light */
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.color[0], 0.25, 0, 0.125, 0.75, 1e-6));
    CHECK(near4(o.color[1], 0.125 + 0.4, 0.2, 0.1, 0.25, 1e-6));
    /* the colour material of the back face only (2.13.3) */
    G(ColorMaterial)(GL_BACK, GL_DIFFUSE);
    G(Enable)(GL_COLOR_MATERIAL);
    in.color[0] = 0.5f; in.color[1] = 0.5f; in.color[2] = 1; in.color[3] = 0.5f;
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.color[0], 0.25, 0, 0.125, 0.75, 1e-6));
    CHECK(near4(o.color[1], 0.125 + 0.2, 0.2, 0.4, 0.5, 1e-6));
    G(Disable)(GL_COLOR_MATERIAL);
    /* a specular term: n = h = (0, 0, 1) gives 1^shininess; n at 60
     * degrees to h gives 0.5^2 with shininess 2 */
    f[0] = f[1] = f[2] = 1; f[3] = 1; G(Lightfv)(GL_LIGHT0, GL_SPECULAR, f);
    f[0] = 0.5f; f[1] = 0.25f; f[2] = 0; G(Materialfv)(GL_FRONT, GL_SPECULAR, f);
    G(Materialf)(GL_FRONT, GL_SHININESS, 2.0f);
    f[0] = f[1] = f[2] = 0; G(Materialfv)(GL_FRONT, GL_DIFFUSE, f);
    G(Materialfv)(GL_FRONT, GL_EMISSION, f);
    G(Materialfv)(GL_FRONT, GL_AMBIENT, f);
    in.normal[0] = 0; in.normal[1] = 0; in.normal[2] = 1;
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.color[0], 0.5, 0.25, 0, 1, 1e-6));
    in.normal[1] = 0.8660254f; in.normal[2] = 0.5f;
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.color[0], 0.125, 0.0625, 0, 1, 1e-6));
    CHECK(near4(o.spec[0], 0, 0, 0, 0, 0) && near4(o.spec[1], 0, 0, 0, 0, 0));     /* GL 1.1's one colour */
    /* GL 1.2's separate specular colour (2.13.1): the same term is the
     * secondary colour, alpha 0, and the primary one is without it; the
     * back face (the reversed normal faces away: its emission) has none.
     * The back diffuse material as before the colour material tracked it */
    f[0] = 1; f[1] = 0.5f; f[2] = 0.25f; f[3] = 0.25f; G(Materialfv)(GL_BACK, GL_DIFFUSE, f);
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.color[0], 0, 0, 0, 1, 1e-6) && near4(o.spec[0], 0.125, 0.0625, 0, 0, 1e-6));
    CHECK(near4(o.color[1], 0.125, 0, 0, 0.25, 1e-6) && near4(o.spec[1], 0, 0, 0, 0, 0));
    /* a specular term on the back face alone: n.l of the reversed normal
     * 0.5, n.h 0.5, the back shininess 2: 0.25 x 0.5; its diffuse term
     * (1, 0.5, 0.25) x 0.5 x 0.5 and emission (0.125, 0, 0) the primary */
    f[0] = f[1] = f[2] = 0.5f; f[3] = 1; G(Materialfv)(GL_BACK, GL_SPECULAR, f);
    G(Materialf)(GL_BACK, GL_SHININESS, 2.0f);
    in.normal[2] = -0.5f;
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.color[0], 0, 0, 0, 1, 1e-6) && near4(o.spec[0], 0, 0, 0, 0, 0));
    CHECK(near4(o.color[1], 0.375, 0.125, 0.0625, 0.25, 1e-6) && near4(o.spec[1], 0.125, 0.125, 0.125, 0, 1e-6));
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.color[1], 0.5, 0.25, 0.1875, 0.25, 1e-6) && near4(o.spec[1], 0, 0, 0, 0, 0));
    /* without lighting the secondary colour is the current one, clamped
     * (GL 1.4 2.13.1; 1.2's had none), whatever the colour control */
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
    G(Disable)(GL_LIGHTING);
    in.scolor[0] = 1.5f; in.scolor[1] = -0.5f; in.scolor[2] = 0.25f; in.scolor[3] = 0.75f;
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.spec[0], 1, 0, 0.25, 0.75, 0) && near4(o.spec[1], 1, 0, 0.25, 0.75, 0));
    in.scolor[0] = in.scolor[1] = in.scolor[2] = 0; in.scolor[3] = 1;
    G(Enable)(GL_LIGHTING);
    /* under lighting the vertex's own is not read (2.13.1) */
    in.scolor[1] = 0.5f;
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.spec[0], 0, 0, 0, 0, 0));
    in.scolor[1] = 0;
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    f[0] = f[1] = f[2] = 0; f[3] = 1; G(Materialfv)(GL_BACK, GL_SPECULAR, f);
    G(Materialf)(GL_BACK, GL_SHININESS, 0.0f);
    in.normal[2] = 0.5f;
    /* a specular power that overflows on a face turned away from the
     * light: the light from (0, 0.8, -0.6), h = normalize((0, 0.8, 0.4)),
     * n = 16 (0, -0.3, 0.954): n.l < 0, n.h = 2.53, 2.53^128 is beyond a
     * float. GL's term is f = 0 times it: the colour is the ambient term
     * alone (2.13.1). (The generated program computes inf * 0 here.) */
    f[0] = 0.5f; f[1] = 0.25f; f[2] = 0.125f; f[3] = 1; G(Materialfv)(GL_FRONT, GL_AMBIENT, f);
    G(Materialf)(GL_FRONT, GL_SHININESS, 128.0f);
    f[0] = 0; f[1] = 0.8f; f[2] = -0.6f; f[3] = 0; G(Lightfv)(GL_LIGHT0, GL_POSITION, f);
    in.normal[0] = 0; in.normal[1] = 16 * -0.3f; in.normal[2] = 16 * 0.954f;
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.color[0], 0.25 * 0.5, 0, 0, 1, 1e-6));
    /* 2.13.1 with a w other than 1: the lights see the point x / w. A
     * point light at (1, 0, 0), diffuse 1, attenuation 1 + 0.5 d; the
     * vertex (2, 0, -4, 2) is the point (1, 0, -2): the light straight
     * along n = (0, 0, 1) at d = 2, so the colour is the material's
     * diffuse (0.5, 1, 0.25) / 2. (From the undivided (2, 0, -4): n.l =
     * 0.97, d = 4.1.) The same point as (-2, 0, 4, -2). The reflection of
     * the eye ray about n (2.10.4, ARB_texture_cube_map): u = (1, 0, -2) /
     * sqrt(5), r = u - 2 (n.u) n = (1, 0, 2) / sqrt(5) for both */
    reset();
    f[0] = f[1] = f[2] = 0; f[3] = 1;
    G(LightModelfv)(GL_LIGHT_MODEL_AMBIENT, f);
    G(Lightfv)(GL_LIGHT0, GL_SPECULAR, f);
    G(Lightfv)(GL_LIGHT0, GL_AMBIENT, f);
    f[0] = f[1] = f[2] = 1; G(Lightfv)(GL_LIGHT0, GL_DIFFUSE, f);
    f[0] = 1; f[1] = 0; f[2] = 0; f[3] = 1; G(Lightfv)(GL_LIGHT0, GL_POSITION, f);
    G(Lightf)(GL_LIGHT0, GL_LINEAR_ATTENUATION, 0.5f);
    f[0] = 0.5f; f[1] = 1; f[2] = 0.25f; f[3] = 1; G(Materialfv)(GL_FRONT, GL_DIFFUSE, f);
    G(Enable)(GL_LIGHT0);
    G(Enable)(GL_LIGHTING);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP_ARB);
    G(TexGeni)(GL_T, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP_ARB);
    G(TexGeni)(GL_R, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP_ARB);
    G(Enable)(GL_TEXTURE_GEN_S);
    G(Enable)(GL_TEXTURE_GEN_T);
    G(Enable)(GL_TEXTURE_GEN_R);
    CHECK(err() == GL_NO_ERROR);
    gl_tnl_in_current(C, &in);
    in.pos[0] = 2; in.pos[1] = 0; in.pos[2] = -4; in.pos[3] = 2;
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.eye, 2, 0, -4, 2, 0));                /* the eye coordinates stay as they are */
    CHECK(near4(o.color[0], 0.25, 0.5, 0.125, 1, 1e-6));
    CHECK(near4(o.tc[0], 1 / sqrt(5.0), 0, 2 / sqrt(5.0), 1, 1e-6));
    in.pos[0] = -2; in.pos[2] = 4; in.pos[3] = -2;
    gl_tnl_vertex(C, &in, &o);
    CHECK(near4(o.color[0], 0.25, 0.5, 0.125, 1, 1e-6));
    CHECK(near4(o.tc[0], 1 / sqrt(5.0), 0, 2 / sqrt(5.0), 1, 1e-6));
    G(Lightf)(GL_LIGHT0, GL_LINEAR_ATTENUATION, 0.0f);
    reset();
}

/* the inputs from an array element and the immediate layouts (GL 1.4's
 * secondary colour and fog coordinate: the arrays', the wide layout's, the
 * current ones elsewhere) */
static void inputs(void)
{
    static const GLfloat pos[2][3] = { { 1, 2, 3 }, { 4, 5, 6 } };
    static const GLubyte col[2][4] = { { 255, 0, 51, 255 }, { 0, 102, 255, 153 } };
    static const GLfloat tc1[2][2] = { { 0.5f, 0.25f }, { 0.75f, 1 } };
    static const GLubyte sc[2][3] = { { 51, 102, 153 }, { 204, 0, 255 } };
    static const GLdouble fc[2] = { -2.5, 7.25 };
    struct gl_arr_elem e;
    struct gl_tnl_in in;
    struct gl_vtx cv;
    struct gl_vtxw wv;
    reset();
    G(Color4f)(0.5f, 0.25f, 0.125f, 1);
    G(Normal3f)(0, 1, 0);
    G(TexCoord4f)(1, 2, 3, 4);
    G(VertexPointer)(3, GL_FLOAT, 0, pos);
    G(ColorPointer)(4, GL_UNSIGNED_BYTE, 0, col);
    X(ClientActiveTextureARB)(GL_TEXTURE1_ARB);
    G(TexCoordPointer)(2, GL_FLOAT, 0, tc1);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    G(EnableClientState)(GL_COLOR_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE1_ARB);
    G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    CHECK(err() == GL_NO_ERROR);
    X(SecondaryColor3f)(0.25f, 0.5f, 0.75f);
    X(FogCoordf)(3.5f);
    gl_arr_element(C, 1, &e);
    gl_tnl_in_elem(C, &e, &in);
    /* the arrays that are on, the current values for the rest */
    CHECK(near4(in.pos, 4, 5, 6, 1, 0) && near4(in.color, 0, 0.4, 1, 0.6, 1e-6) && in.normal[1] == 1.0f &&
          near4(in.tc[0], 1, 2, 3, 4, 0) && near4(in.tc[1], 0.75, 1, 0, 1, 0));
    CHECK(near4(in.scolor, 0.25, 0.5, 0.75, 1, 0) && in.fog == 3.5f);
    X(SecondaryColorPointer)(3, GL_UNSIGNED_BYTE, 0, sc);
    X(FogCoordPointer)(GL_DOUBLE, 0, fc);
    G(EnableClientState)(GL_SECONDARY_COLOR_ARRAY);
    G(EnableClientState)(GL_FOG_COORDINATE_ARRAY);
    CHECK(err() == GL_NO_ERROR);
    gl_arr_element(C, 1, &e);
    gl_tnl_in_elem(C, &e, &in);
    CHECK(near4(in.scolor, 0.8, 0, 1, 1, 1e-6) && in.fog == 7.25f && near4(in.color, 0, 0.4, 1, 0.6, 1e-6));
    G(DisableClientState)(GL_SECONDARY_COLOR_ARRAY);
    G(DisableClientState)(GL_FOG_COORDINATE_ARRAY);
    G(DisableClientState)(GL_VERTEX_ARRAY);
    G(DisableClientState)(GL_COLOR_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE1_ARB);
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    /* the compact layout: s and t, the current normal */
    memset(&cv, 0, sizeof cv);
    cv.pos[0] = 1; cv.pos[1] = 2; cv.pos[2] = 3; cv.pos[3] = 1;
    cv.col[0] = 255; cv.col[1] = 51; cv.col[3] = 102;
    cv.tc0[0] = 0.5f; cv.tc0[1] = 0.25f; cv.tc1[0] = 2; cv.tc1[1] = 3;
    gl_tnl_in_imm(C, &cv, 0, &in);
    CHECK(near4(in.pos, 1, 2, 3, 1, 0) && near4(in.color, 1, 0.2, 0, 0.4, 1e-6) && in.normal[1] == 1.0f &&
          near4(in.tc[0], 0.5, 0.25, 0, 1, 0) && near4(in.tc[1], 2, 3, 0, 1, 0));
    CHECK(near4(in.scolor, 0.25, 0.5, 0.75, 1, 0) && in.fog == 3.5f);  /* the compact layout has neither */
    memset(&wv, 0, sizeof wv);
    wv.pos[0] = -1; wv.pos[3] = 2;
    wv.col[2] = 255;
    wv.nrm[0] = 1;
    wv.tc[0][0] = 1; wv.tc[0][3] = 2; wv.tc[1][1] = 3; wv.tc[1][2] = 4; wv.tc[1][3] = 5;
    wv.scol[0] = 255; wv.scol[1] = 51; wv.scol[3] = 255;
    wv.fog = -9.5f;
    gl_tnl_in_imm(C, &wv, 1, &in);
    CHECK(near4(in.pos, -1, 0, 0, 2, 0) && near4(in.color, 0, 0, 1, 0, 0) && in.normal[0] == 1.0f && in.normal[1] == 0.0f &&
          near4(in.tc[0], 1, 0, 0, 2, 0) && near4(in.tc[1], 0, 3, 4, 5, 0));
    CHECK(near4(in.scolor, 1, 0.2, 0, 1, 1e-6) && in.fog == -9.5f);
    reset();
}

/* ------------------------------------------------------------ clipping */

/* plane p's distance of a point given its eye and clip coordinates, in doubles */
static double pdist(u32 p, const double *eye, const double *clip)
{
    switch (p) {
    case 0: return clip[3] + clip[0];
    case 1: return clip[3] - clip[0];
    case 2: return clip[3] + clip[1];
    case 3: return clip[3] - clip[1];
    case 4: return clip[3] + clip[2];
    case 5: return clip[3] - clip[2];
    }
    return eye[0] * C->st.clip[p - 6][0] + eye[1] * C->st.clip[p - 6][1] + eye[2] * C->st.clip[p - 6][2] +
           eye[3] * C->st.clip[p - 6][3];
}

/* the smallest distance of the point from the planes in force: > 0 inside */
static double inside(const double *eye, const double *clip)
{
    double m = 1e30;
    u32 p;
    for (p = 0; p < GL_TNL_CLIP_PLANES; p++) {
        double d;
        if (p >= 6 && !G(IsEnabled)(GL_CLIP_PLANE0 + (p - 6))) continue;
        d = pdist(p, eye, clip);
        if (d < m) m = d;
    }
    return m;
}

static double scale_of(const struct gl_tnl_out *v)
{
    double m = 1;
    u32 k;
    for (k = 0; k < 4; k++) {
        if (fabs(v->clip[k]) > m) m = fabs(v->clip[k]);
        if (fabs(v->eye[k]) > m) m = fabs(v->eye[k]);
    }
    return m;
}

/* a vertex the clipping left: inside every plane, its window coordinates its clip coordinates' */
static int left_ok(const struct gl_tnl_out *v)
{
    double e[4], q[4], tol = 2e-5 * scale_of(v);
    GLint vp[4];
    u32 k;
    for (k = 0; k < 4; k++) { e[k] = v->eye[k]; q[k] = v->clip[k]; }
    if (v->clipmask || inside(e, q) < -tol || !(q[3] > 0)) return 0;
    G(GetIntegerv)(GL_VIEWPORT, vp);
    return close_f(v->win[0], vp[0] + (q[0] / q[3] + 1) * vp[2] / 2.0, 1e-4) &&
           close_f(v->win[1], vp[1] + (q[1] / q[3] + 1) * vp[3] / 2.0, 1e-4) && close_f(v->win[3], q[3], 1e-6);
}

/* random vertices for a primitive: positions that straddle the volume;
 * colour[0] carries the vertex's weights (which vertex it is), so that
 * what clipping interpolates tells where on the primitive a new vertex is */
static void clip_vertex(struct gl_tnl_out *v, u32 i, double spread)
{
    struct gl_tnl_in in;
    gl_tnl_in_current(C, &in);
    in.pos[0] = (GLfloat)rnd(-spread, spread);
    in.pos[1] = (GLfloat)rnd(-spread, spread);
    in.pos[2] = (GLfloat)rnd(-spread - 3, spread - 3);
    gl_tnl_vertex(C, &in, v);
    memset(v->color, 0, sizeof v->color);
    v->color[0][i] = 1.0f;
    v->tc[0][0] = in.pos[0];            /* any attribute: linear in the weights */
    v->tc[1][3] = in.pos[1];
    v->color[1][2] = in.pos[2];
}

static void clip_state(void)
{
    GLdouble d[4];
    u32 i, k;
    rand_projection();
    G(MatrixMode)(GL_PROJECTION);
    if (chance(0.5)) {
        G(LoadIdentity)();
        G(Frustum)(-1, 1, -1, 1, 1, 8);
    }
    G(MatrixMode)(GL_MODELVIEW);
    rand_matrix(chance(0.5) ? 0 : 1);
    if (chance(0.5)) G(LoadIdentity)();
    for (i = 0; i < GL_CLIP_PLANES; i++) {
        if (chance(0.25)) {
            for (k = 0; k < 4; k++) d[k] = rnd(-1, 1);
            d[3] += 1.5;
            G(ClipPlane)(GL_CLIP_PLANE0 + i, d);
            G(Enable)(GL_CLIP_PLANE0 + i);
        } else {
            G(Disable)(GL_CLIP_PLANE0 + i);
        }
    }
}

static u32 nline, nline_in, nline_cut, npoly, npoly_in, npoly_cut, nsample;

static void clip_lines(u32 count)
{
    u32 n, k, j;
    for (n = 0; n < count; n++) {
        struct gl_tnl_out a, b, a0, b0;
        double ta = 0, tb = 1, tol;
        int r;
        if ((n % 8) == 0) clip_state();
        clip_vertex(&a, 0, chance(0.3) ? 1 : 6);
        clip_vertex(&b, 1, chance(0.3) ? 1 : 6);
        a.edge = 0;
        a0 = a;
        b0 = b;
        tol = 2e-5 * (scale_of(&a) > scale_of(&b) ? scale_of(&a) : scale_of(&b));
        r = gl_tnl_clip_line(C, &a, &b, NULL);
        nline++;
        if (r) {
            int ok = left_ok(&a) && left_ok(&b);
            nline_in++;
            /* the ends by their weights: on the line, in order, every attribute at the same place */
            ta = a.color[0][1];
            tb = b.color[0][1];
            ok = ok && ta >= 0 && tb <= 1 && ta <= tb + 1e-6 && fabs(a.color[0][0] - (1 - ta)) < 1e-5 &&
                 fabs(b.color[0][0] - (1 - tb)) < 1e-5 && a.edge == 0 && b.edge == 1;
            for (k = 0; k < 4 && ok; k++) {
                ok = ok && close_f(a.clip[k], a0.clip[k] + ta * ((double)b0.clip[k] - a0.clip[k]), 2e-5) &&
                     close_f(b.clip[k], a0.clip[k] + tb * ((double)b0.clip[k] - a0.clip[k]), 2e-5) &&
                     close_f(a.eye[k], a0.eye[k] + ta * ((double)b0.eye[k] - a0.eye[k]), 2e-5) &&
                     close_f(b.eye[k], a0.eye[k] + tb * ((double)b0.eye[k] - a0.eye[k]), 2e-5);
            }
            ok = ok && close_f(a.tc[0][0], a0.tc[0][0] + ta * ((double)b0.tc[0][0] - a0.tc[0][0]), 2e-5) &&
                 close_f(b.tc[1][3], a0.tc[1][3] + tb * ((double)b0.tc[1][3] - a0.tc[1][3]), 2e-5) &&
                 close_f(a.color[1][2], a0.color[1][2] + ta * ((double)b0.color[1][2] - a0.color[1][2]), 2e-5) &&
                 close_f(b.dist, a0.dist + tb * ((double)b0.dist - a0.dist), 2e-5);
            if (!a0.clipmask) ok = ok && memcmp(&a, &a0, sizeof a) == 0;    /* an end inside is not touched */
            if (!b0.clipmask) ok = ok && memcmp(&b, &b0, sizeof b) == 0;
            if (a0.clipmask || b0.clipmask) nline_cut++;
            CHECKF(ok, "line %u: the clipped ends (%g .. %g)", n, ta, tb);
        }
        /* points of the line: inside the volume exactly between the ends left */
        for (j = 0; j < 24; j++) {
            double t = rnd(0, 1), e[4], q[4], in;
            for (k = 0; k < 4; k++) {
                e[k] = a0.eye[k] + t * ((double)b0.eye[k] - a0.eye[k]);
                q[k] = a0.clip[k] + t * ((double)b0.clip[k] - a0.clip[k]);
            }
            in = inside(e, q);
            if (fabs(in) < tol || (r && (fabs(t - ta) < 1e-4 || fabs(t - tb) < 1e-4))) continue;
            nsample++;
            CHECKF((in > 0) == (r && t > ta && t < tb), "line %u: the point at %g is %s the volume, the line left is %g .. %g",
                   n, t, in > 0 ? "inside" : "outside", r ? ta : 1.0, r ? tb : 0.0);
        }
    }
}

/* is the point of weights w inside the convex polygon of the vertices'
 * weights (in the plane of the first two weights); -1: too near an edge */
static int in_poly(const struct gl_tnl_out *v, u32 n, const double *w)
{
    u32 i, pos = 0, neg = 0;
    for (i = 0; i < n; i++) {
        const GLfloat *p = v[i].color[0], *q = v[i + 1 < n ? i + 1 : 0].color[0];
        double cr = ((double)q[0] - p[0]) * (w[1] - p[1]) - ((double)q[1] - p[1]) * (w[0] - p[0]);
        double len = sqrt(((double)q[0] - p[0]) * ((double)q[0] - p[0]) + ((double)q[1] - p[1]) * ((double)q[1] - p[1]));
        if (len < 1e-7) continue;
        if (fabs(cr) < 2e-4 * len) return -1;
        if (cr > 0) pos++;
        else neg++;
    }
    return !(pos && neg) && (pos || neg);
}

static void clip_polys(u32 count)
{
    static struct gl_tnl_out v[4 + GL_TNL_CLIP_PLANES], tmp[4 + GL_TNL_CLIP_PLANES], v0[4];
    u32 n, i, k, j;
    for (n = 0; n < count; n++) {
        u32 nv = 3, m, anymask = 0;
        double tol = 0;
        int ok = 1;
        if ((n % 8) == 0) clip_state();
        for (i = 0; i < nv; i++) {
            clip_vertex(&v[i], i, chance(0.3) ? 1 : 6);
            v[i].edge = 0;              /* only the clipping's edges are boundary edges */
            anymask |= v[i].clipmask;
            if (2e-5 * scale_of(&v[i]) > tol) tol = 2e-5 * scale_of(&v[i]);
        }
        memcpy(v0, v, sizeof v0);
        m = gl_tnl_clip_poly(C, v, nv, tmp, 4 + GL_TNL_CLIP_PLANES, NULL);
        npoly++;
        if (m) npoly_in++;
        if (m && anymask) npoly_cut++;
        if (!anymask) CHECKF(m == nv && memcmp(v, v0, sizeof v0) == 0, "polygon %u: inside, yet changed", n);
        CHECKF(m == 0 || (m >= 3 && m <= nv + GL_TNL_CLIP_PLANES), "polygon %u: %u vertices", n, m);
        for (i = 0; i < m && ok; i++) {
            const struct gl_tnl_out *a = &v[i], *b = &v[i + 1 < m ? i + 1 : 0];
            const GLfloat *w = a->color[0];
            double e[4], q[4];
            ok = ok && left_ok(a) && w[0] > -1e-5 && w[1] > -1e-5 && w[2] > -1e-5 && fabs(w[0] + w[1] + w[2] - 1) < 1e-5;
            /* every attribute at the vertex's weights */
            for (k = 0; k < 4; k++) {
                e[k] = w[0] * v0[0].eye[k] + w[1] * v0[1].eye[k] + w[2] * v0[2].eye[k];
                q[k] = w[0] * v0[0].clip[k] + w[1] * v0[1].clip[k] + w[2] * v0[2].clip[k];
                ok = ok && close_f(a->eye[k], e[k], 5e-5) && close_f(a->clip[k], q[k], 5e-5);
            }
            ok = ok && close_f(a->tc[0][0], w[0] * v0[0].tc[0][0] + w[1] * v0[1].tc[0][0] + w[2] * v0[2].tc[0][0], 5e-5) &&
                 close_f(a->tc[1][3], w[0] * v0[0].tc[1][3] + w[1] * v0[1].tc[1][3] + w[2] * v0[2].tc[1][3], 5e-5) &&
                 close_f(a->dist, w[0] * v0[0].dist + w[1] * v0[1].dist + w[2] * v0[2].dist, 5e-5);
            /* a boundary edge lies along a plane both its ends are on */
            if (a->edge) {
                int on = 0;
                u32 p;
                for (p = 0; p < GL_TNL_CLIP_PLANES; p++) {
                    double ea[4], qa[4], eb[4], qb[4];
                    if (p >= 6 && !G(IsEnabled)(GL_CLIP_PLANE0 + (p - 6))) continue;
                    for (k = 0; k < 4; k++) { ea[k] = a->eye[k]; qa[k] = a->clip[k]; eb[k] = b->eye[k]; qb[k] = b->clip[k]; }
                    if (fabs(pdist(p, ea, qa)) < 4 * tol && fabs(pdist(p, eb, qb)) < 4 * tol) on = 1;
                }
                ok = ok && on;
            } else {
                /* an original edge: both ends on one edge of the triangle (a weight 0 at both) */
                const GLfloat *x = b->color[0];
                ok = ok && ((fabs(w[0]) < 1e-5 && fabs(x[0]) < 1e-5) || (fabs(w[1]) < 1e-5 && fabs(x[1]) < 1e-5) ||
                            (fabs(w[2]) < 1e-5 && fabs(x[2]) < 1e-5));
            }
        }
        CHECKF(ok, "polygon %u: the %u vertices left", n, m);
        if (m && anymask) {
            u32 edges = 0;
            for (i = 0; i < m; i++) edges += v[i].edge;
            CHECKF(edges >= 1, "polygon %u: cut without a boundary edge", n);
        }
        /* points of the triangle: inside the volume exactly where the polygon left is */
        for (j = 0; j < 32; j++) {
            double w[3], e[4], q[4], in;
            int ip;
            w[0] = rnd(0, 1);
            w[1] = rnd(0, 1);
            if (w[0] + w[1] > 1) { w[0] = 1 - w[0]; w[1] = 1 - w[1]; }
            w[2] = 1 - w[0] - w[1];
            for (k = 0; k < 4; k++) {
                e[k] = w[0] * v0[0].eye[k] + w[1] * v0[1].eye[k] + w[2] * v0[2].eye[k];
                q[k] = w[0] * v0[0].clip[k] + w[1] * v0[1].clip[k] + w[2] * v0[2].clip[k];
            }
            in = inside(e, q);
            if (fabs(in) < 4 * tol) continue;
            ip = m ? in_poly(v, m, w) : 0;
            if (ip < 0) continue;
            nsample++;
            CHECKF((in > 0) == ip, "polygon %u: the point (%g, %g, %g) is %s the volume and %s the %u vertices left", n,
                   w[0], w[1], w[2], in > 0 ? "inside" : "outside", ip ? "in" : "not in", m);
        }
    }
}

static void clip_cases(void)
{
    static struct gl_tnl_out v[8 + GL_TNL_CLIP_PLANES], tmp[8 + GL_TNL_CLIP_PLANES];
    struct gl_tnl_in in;
    struct gl_tnl_out a, b;
    GLdouble d[4];
    GLfloat area;
    u32 i, n;
    static const GLfloat quad[4][2] = { { -2, -2 }, { 2, -2 }, { 2, 2 }, { -2, 2 } };
    reset();
    /* the identity: the volume is the cube [-1, 1]^3; a quad of 4 x 4
     * around it leaves the square, every edge a boundary edge */
    gl_tnl_in_current(C, &in);
    for (i = 0; i < 4; i++) {
        in.pos[0] = quad[i][0];
        in.pos[1] = quad[i][1];
        gl_tnl_vertex(C, &in, &v[i]);
        v[i].edge = 0;
        v[i].tc[0][0] = quad[i][0] * 3;
    }
    n = gl_tnl_clip_poly(C, v, 4, tmp, 8 + GL_TNL_CLIP_PLANES, NULL);
    CHECK(n == 4);
    for (i = 0; i < n; i++) {
        CHECK(fabs(fabs(v[i].clip[0]) - 1) < 1e-6 && fabs(fabs(v[i].clip[1]) - 1) < 1e-6 && v[i].edge == 1);
        CHECK(fabs(v[i].tc[0][0] - v[i].clip[0] * 3) < 1e-5);
        CHECK(fabs(v[i].win[0] - (16 + 16 * v[i].clip[0])) < 1e-4 && fabs(v[i].win[1] - (16 + 16 * v[i].clip[1])) < 1e-4 &&
              fabs(v[i].win[2] - 0.5) < 1e-6);
    }
    /* counter-clockwise in the window: front under GL_CCW, back under GL_CW; the area in pixels */
    CHECK(gl_tnl_front(C, v, n, &area) == 1 && fabs(area - 32 * 32) < 1e-2);
    G(FrontFace)(GL_CW);
    CHECK(gl_tnl_front(C, v, n, NULL) == 0);
    {
        struct gl_tnl_out t = v[1];
        v[1] = v[3];
        v[3] = t;                       /* clockwise */
    }
    CHECK(gl_tnl_front(C, v, n, &area) == 1 && fabs(area + 32 * 32) < 1e-2);
    G(FrontFace)(GL_CCW);
    CHECK(gl_tnl_front(C, v, n, NULL) == 0);
    v[2] = v[0];
    v[1] = v[0];
    CHECK(gl_tnl_front(C, v, 3, &area) == 0 && area == 0.0f);          /* no area: back facing (3.5.1) */
    /* a clip plane x <= 0.5 cuts a corner triangle: (0, 0), (1, 0), (0, 1) keeps a quad */
    d[0] = -1; d[1] = 0; d[2] = 0; d[3] = 0.5;
    G(ClipPlane)(GL_CLIP_PLANE0 + 5, d);
    G(Enable)(GL_CLIP_PLANE0 + 5);
    in.pos[0] = 0; in.pos[1] = 0; gl_tnl_vertex(C, &in, &v[0]);
    in.pos[0] = 1; in.pos[1] = 0; gl_tnl_vertex(C, &in, &v[1]);
    in.pos[0] = 0; in.pos[1] = 1; gl_tnl_vertex(C, &in, &v[2]);
    v[0].edge = 1; v[1].edge = 0; v[2].edge = 1;
    CHECK(v[1].clipmask == GL_TNL_CLIP_USER(5));
    n = gl_tnl_clip_poly(C, v, 3, tmp, 8 + GL_TNL_CLIP_PLANES, NULL);
    CHECK(n == 4 && v[0].clip[0] == 0.0f && fabs(v[1].clip[0] - 0.5) < 1e-6 && v[1].clip[1] == 0.0f &&
          fabs(v[2].clip[0] - 0.5) < 1e-6 && fabs(v[2].clip[1] - 0.5) < 1e-6 && v[3].clip[1] == 1.0f);
    /* the edge 0-1 keeps its flag to the cut, the cut is a boundary edge,
     * the rest of the edge 1-2 keeps that edge's flag, 2-0 its own */
    CHECK(v[0].edge == 1 && v[1].edge == 1 && v[2].edge == 0 && v[3].edge == 1);
    /* a line through it: (-3, 0) to (3, 0) is left from x = -1 to 0.5 */
    in.pos[0] = -3; in.pos[1] = 0; gl_tnl_vertex(C, &in, &a);
    in.pos[0] = 3; gl_tnl_vertex(C, &in, &b);
    CHECK(gl_tnl_clip_line(C, &a, &b, NULL) == 1 && fabs(a.clip[0] + 1) < 1e-6 && fabs(b.clip[0] - 0.5) < 1e-6 &&
          a.clipmask == 0 && b.clipmask == 0 && fabs(a.win[0]) < 1e-4 && fabs(b.win[0] - 24) < 1e-4);
    /* both ends outside one plane; outside different planes past a corner */
    in.pos[0] = 2; in.pos[1] = -3; gl_tnl_vertex(C, &in, &a);
    in.pos[0] = 3; in.pos[1] = 3; gl_tnl_vertex(C, &in, &b);
    CHECK(gl_tnl_clip_line(C, &a, &b, NULL) == 0);
    G(Disable)(GL_CLIP_PLANE0 + 5);
    in.pos[0] = 0.5f; in.pos[1] = -2; gl_tnl_vertex(C, &in, &a);
    in.pos[0] = 2; in.pos[1] = -0.5f; gl_tnl_vertex(C, &in, &b);
    CHECK(a.clipmask == 0x04 && b.clipmask == 0x02 && gl_tnl_clip_line(C, &a, &b, NULL) == 0);
    /* GL_FLAT (2.13.7): every vertex left has the provoking vertex's two
     * colours, a new one too; without it a new vertex's are interpolated */
    {
        struct gl_tnl_out a0, b0;
        in.pos[0] = -3; in.pos[1] = 0; gl_tnl_vertex(C, &in, &a0);
        in.pos[0] = 3; gl_tnl_vertex(C, &in, &b0);
        a0.color[0][0] = 1; a0.color[0][1] = 0; a0.color[1][2] = 0.5f;
        b0.color[0][0] = 0; b0.color[0][1] = 1; b0.color[1][2] = 0.25f;
        a0.spec[0][1] = 0.75f; a0.spec[1][0] = 0;       /* the secondary colours (GL 1.2) alike */
        b0.spec[0][1] = 0; b0.spec[1][0] = 0.375f;
        a = a0; b = b0;
        CHECK(gl_tnl_clip_line(C, &a, &b, NULL) == 1 && fabs(a.color[0][0] - 2 / 3.0) < 1e-6 &&
              fabs(b.color[0][1] - 2 / 3.0) < 1e-6 && fabs(a.spec[0][1] - 0.5) < 1e-6 &&
              fabs(b.spec[1][0] - 0.25) < 1e-6);
        a = a0; b = b0;
        CHECK(gl_tnl_clip_line(C, &a, &b, &b) == 1 && fabs(a.clip[0] + 1) < 1e-6 &&
              memcmp(a.color, b0.color, sizeof a.color) == 0 && memcmp(b.color, b0.color, sizeof b.color) == 0 &&
              memcmp(a.spec, b0.spec, sizeof a.spec) == 0 && memcmp(b.spec, b0.spec, sizeof b.spec) == 0);
        /* a line wholly inside takes them too */
        in.pos[0] = -0.5f; gl_tnl_vertex(C, &in, &a);
        in.pos[0] = 0.5f; gl_tnl_vertex(C, &in, &b);
        memcpy(a.color, a0.color, sizeof a.color);
        memcpy(b.color, b0.color, sizeof b.color);
        CHECK(gl_tnl_clip_line(C, &a, &b, &b) == 1 && memcmp(a.color, b0.color, sizeof a.color) == 0);
        /* a triangle with a corner outside, the last vertex provoking, itself the one clipped away */
        in.pos[0] = 0; in.pos[1] = 0; gl_tnl_vertex(C, &in, &v[0]);
        in.pos[0] = 0; in.pos[1] = 0.5f; gl_tnl_vertex(C, &in, &v[1]);
        in.pos[0] = 2; in.pos[1] = 0; gl_tnl_vertex(C, &in, &v[2]);
        memset(v[0].color, 0, sizeof v[0].color);
        memset(v[1].color, 0, sizeof v[1].color);
        memcpy(v[2].color, b0.color, sizeof b0.color);
        memcpy(v[2].spec, b0.spec, sizeof b0.spec);
        memcpy(v + 10, v, 3 * sizeof v[0]);
        n = gl_tnl_clip_poly(C, v, 3, tmp, 8 + GL_TNL_CLIP_PLANES, &v[2]);
        CHECK(n == 4);
        for (i = 0; i < n; i++)
            CHECK(memcmp(v[i].color, b0.color, sizeof b0.color) == 0 && memcmp(v[i].spec, b0.spec, sizeof b0.spec) == 0);
        memcpy(v, v + 10, 3 * sizeof v[0]);
        n = gl_tnl_clip_poly(C, v, 3, tmp, 8 + GL_TNL_CLIP_PLANES, NULL);
        CHECK(n == 4 && v[0].color[0][1] == 0.0f && fabs(v[2].color[0][1] - 0.5) < 1e-6 &&
              fabs(v[3].color[0][1] - 0.5) < 1e-6);
        /* inside: unchanged but for the colours */
        in.pos[0] = 0.5f; gl_tnl_vertex(C, &in, &v[2]);
        memcpy(v[2].color, b0.color, sizeof b0.color);
        n = gl_tnl_clip_poly(C, v, 3, tmp, 8 + GL_TNL_CLIP_PLANES, &v[2]);
        CHECK(n == 3 && memcmp(v[0].color, b0.color, sizeof b0.color) == 0);
    }
    /* a coordinate that is not a number: the primitive is dropped,
     * whichever vertex has it and whatever the others are */
    {
        GLfloat bad[4] = { 0, 0, 0, 1 }, good[4] = { 0.25f, 0.25f, 0, 1 }, out2[4] = { 3, 0.25f, 0, 1 };
        bad[0] = (GLfloat)NAN;
        gl_tnl_position(C, bad, &a);
        gl_tnl_position(C, good, &b);
        CHECK(a.clipmask != 0 && b.clipmask == 0);
        CHECK(gl_tnl_clip_line(C, &a, &b, NULL) == 0);
        gl_tnl_position(C, bad, &a);
        gl_tnl_position(C, good, &b);
        CHECK(gl_tnl_clip_line(C, &b, &a, NULL) == 0);
        gl_tnl_position(C, good, &v[0]);
        gl_tnl_position(C, bad, &v[1]);
        good[1] = -0.25f;
        gl_tnl_position(C, good, &v[2]);
        CHECK(gl_tnl_clip_poly(C, v, 3, tmp, 8 + GL_TNL_CLIP_PLANES, NULL) == 0);
        /* between two vertices outside the same plane */
        gl_tnl_position(C, out2, &v[0]);
        gl_tnl_position(C, bad, &v[1]);
        out2[1] = -0.25f;
        gl_tnl_position(C, out2, &v[2]);
        gl_tnl_position(C, good, &v[3]);
        CHECK(gl_tnl_clip_poly(C, v, 4, tmp, 8 + GL_TNL_CLIP_PLANES, NULL) == 0);
        /* an infinite one */
        bad[0] = (GLfloat)INFINITY;
        gl_tnl_position(C, bad, &a);
        gl_tnl_position(C, good, &b);
        if (gl_tnl_clip_line(C, &a, &b, NULL))
            CHECK(a.clip[0] == a.clip[0] && b.clip[0] == b.clip[0] && fabs(a.clip[0]) <= 1.0f + 1e-5f);
    }
    /* fewer than three vertices, everything outside, and a cap too small for the result */
    CHECK(gl_tnl_clip_poly(C, v, 2, tmp, 8, NULL) == 0);
    for (i = 0; i < 3; i++) {
        in.pos[0] = 3 + (GLfloat)i; in.pos[1] = (GLfloat)i * (GLfloat)i;
        gl_tnl_vertex(C, &in, &v[i]);
    }
    CHECK(gl_tnl_clip_poly(C, v, 3, tmp, 8, NULL) == 0);
    in.pos[0] = 1.5f; in.pos[1] = 0; gl_tnl_vertex(C, &in, &v[0]);    /* a triangle over three sides: 6 vertices */
    in.pos[0] = -0.5f; in.pos[1] = 1.5f; gl_tnl_vertex(C, &in, &v[1]);
    in.pos[0] = -0.5f; in.pos[1] = -1.5f; gl_tnl_vertex(C, &in, &v[2]);
    memcpy(v + 10, v, 3 * sizeof v[0]);
    n = gl_tnl_clip_poly(C, v, 3, tmp, 8 + GL_TNL_CLIP_PLANES, NULL);
    CHECK(n == 6);
    memset(&v[4], 0x5a, sizeof v[4]);
    memset(&tmp[4], 0x5a, sizeof tmp[4]);
    memcpy(v, v + 10, 3 * sizeof v[0]);
    n = gl_tnl_clip_poly(C, v, 3, tmp, 4, NULL);
    CHECK(n <= 4 && ((const u8 *)&v[4])[0] == 0x5a && ((const u8 *)&tmp[4])[0] == 0x5a);
    reset();
}

int main(int argc, char **argv)
{
    u32 states = argc > 1 ? (u32)atoi(argv[1]) : 1500;
    setup_opts = GL_OPT_EXT_TEST;       /* unit 1's entries, the cube map's generation modes, the fog distance */
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    letter();
    inputs();
    clip_cases();
    differential(states, 16);
    reset();
    clip_lines(4000);
    clip_polys(4000);
    reset();
    CHECK(err() == GL_NO_ERROR);
    CHECK(F.bad_headers == 0);
    teardown();
    printf("test_gl_swtnl: %u states, %u vertices (%u back colours from BCOLOR0; %u front and %u back secondary "
           "colours not 0 from COLOR1 and BCOLOR1; %u unlit secondary colours, %u fog coordinates (GL 1.4); %u with a "
           "w other than 1, %u with an "
           "eye w other than 1), %u values against the vertex program, %u differ, %u programs without GL_NORMALIZE's "
           "normalisation; %u lines (%u left, %u cut), %u polygons (%u left, %u cut), %u sampled points\n",
           nstate, nvert, nback, nsec, nbsec, nunlit, nfogc, nwne1, nwdiv, ncmp, nmis, nnormfix, nline, nline_in,
           nline_cut, npoly, npoly_in, npoly_cut, nsample);
    CHECKF(nsec > 0 && nbsec > 0, "the differential test drew no secondary colour");
    CHECKF(nunlit > 0 && nfogc > 0, "the differential test drew no unlit secondary colour or fog coordinate");
    return done("test_gl_swtnl");
}
