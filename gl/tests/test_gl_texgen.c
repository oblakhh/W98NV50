/* SPDX-License-Identifier: MIT */
/* test_gl_texgen.c - texture coordinate generation, the texture matrix
 * and projected coordinates (GL 1.1 2.10.2, 2.10.4, 3.8; phase 8 steps
 * G12 and G21) on the host:
 *   - glTexGen's state per unit: table 6.14's initial values, the eye
 *     plane through the inverse of the modelview at the call, the six
 *     forms and the three queries, the errors (GL_SPHERE_MAP on r and q);
 *   - the keys: generated components of the units that sample
 *     (ffvs_key.tc_glgen), four components, the texture matrix as COUNT4,
 *     the projection (ffps_key's proj) where q may not be 1, the normal
 *     where the sphere map reads it, nothing for a unit that is off;
 *   - each vertex's coordinates out of the vertex program in the
 *     interpreter against 2.10.4 and 2.10.2 written here: every mode on
 *     every component it may have, mixtures, the planes under a modelview,
 *     an affine and a projective texture matrix, two units; then
 *     fragments: s/q, t/q of the interpolated coordinates, sampled by the
 *     pixel program, against the texel GL picks;
 *   - what a draw sends: a q other than 1 takes the immediate primitive
 *     into the wide layout (also in the middle of a primitive), all four
 *     coordinates fetched; arrays of four components fetched as they are;
 *     the current coordinates as a constant of four. */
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

static s32 hw_of(u32 sem, u32 idx)
{
    u32 k;
    if (!gl_scr.vp) return -1;
    for (k = 0; k < gl_scr.vp->info.ninput; k++)
        if (gl_scr.vp->info.in[k].sem == sem && gl_scr.vp->info.in[k].sem_index == idx) return (s32)gl_scr.vp->info.in[k].hw;
    return -1;
}

/* a 4 x 4 texture on unit u, GL_NEAREST, texel (i, j) = (16 i + 8, 16 j +
 * 8, 128, 255): its colour tells where it was sampled */
static GLubyte tex_px[4 * 4 * 4];
static void tex_on(u32 u, int on)
{
    u32 i, j;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++) {
            GLubyte *p = tex_px + (j * 4 + i) * 4;
            p[0] = (GLubyte)(16 * i * 4 + 8);
            p[1] = (GLubyte)(16 * j * 4 + 8);
            p[2] = 128;
            p[3] = 255;
        }
    X(ActiveTextureARB)(GL_TEXTURE0_ARB + u);
    G(BindTexture)(GL_TEXTURE_2D, 70 + u);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex_px);
    if (on) G(Enable)(GL_TEXTURE_2D);
    else G(Disable)(GL_TEXTURE_2D);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
}

static int near4(const GLfloat *a, double x, double y, double z, double w)
{
    return fabs(a[0] - x) < 1e-5 && fabs(a[1] - y) < 1e-5 && fabs(a[2] - z) < 1e-5 && fabs(a[3] - w) < 1e-5;
}

/* ------------------------------------------------------------ the state */

static void texgen_state(void)
{
    static const GLenum coords[4] = { GL_S, GL_T, GL_R, GL_Q };
    GLfloat f[4];
    GLdouble d[4];
    GLint iv[4];
    u32 u, k;
    for (u = 0; u < GL_TEX_UNITS; u++) {     /* table 6.14 on every unit */
        X(ActiveTextureARB)(GL_TEXTURE0_ARB + u);
        for (k = 0; k < 4; k++) {
            G(GetTexGeniv)(coords[k], GL_TEXTURE_GEN_MODE, iv); CHECK(iv[0] == GL_EYE_LINEAR);
            G(GetTexGenfv)(coords[k], GL_OBJECT_PLANE, f);
            CHECK(near4(f, k == 0, k == 1, 0, 0));
            G(GetTexGenfv)(coords[k], GL_EYE_PLANE, f);
            CHECK(near4(f, k == 0, k == 1, 0, 0));
            CHECK(!G(IsEnabled)(GL_TEXTURE_GEN_S + k));
        }
    }
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    CHECK(err() == GL_NO_ERROR);
    /* the forms */
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    G(TexGenf)(GL_T, GL_TEXTURE_GEN_MODE, (GLfloat)GL_SPHERE_MAP);
    d[0] = GL_OBJECT_LINEAR;
    G(TexGendv)(GL_R, GL_TEXTURE_GEN_MODE, d);
    G(TexGend)(GL_Q, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    G(GetTexGeniv)(GL_S, GL_TEXTURE_GEN_MODE, iv); CHECK(iv[0] == GL_OBJECT_LINEAR);
    G(GetTexGeniv)(GL_T, GL_TEXTURE_GEN_MODE, iv); CHECK(iv[0] == GL_SPHERE_MAP);
    G(GetTexGendv)(GL_R, GL_TEXTURE_GEN_MODE, d); CHECK(d[0] == GL_OBJECT_LINEAR);
    G(GetTexGenfv)(GL_Q, GL_TEXTURE_GEN_MODE, f); CHECK(f[0] == (GLfloat)GL_EYE_LINEAR);
    f[0] = 1.5f; f[1] = -2.0f; f[2] = 0.25f; f[3] = 3.0f;
    G(TexGenfv)(GL_R, GL_OBJECT_PLANE, f);
    G(GetTexGendv)(GL_R, GL_OBJECT_PLANE, d); CHECK(d[0] == 1.5 && d[1] == -2.0 && d[2] == 0.25 && d[3] == 3.0);
    iv[0] = 2; iv[1] = -3; iv[2] = 4; iv[3] = -5;
    G(TexGeniv)(GL_Q, GL_OBJECT_PLANE, iv);
    G(GetTexGeniv)(GL_Q, GL_OBJECT_PLANE, iv); CHECK(iv[0] == 2 && iv[1] == -3 && iv[2] == 4 && iv[3] == -5);
    /* the eye plane: p M^-1 at the call (2.10.4), M = Translate(1, 2, 3) Scale(2): M^-1 = Scale(0.5) Translate(-1, -2, -3) */
    G(MatrixMode)(GL_MODELVIEW);
    G(Translatef)(1.0f, 2.0f, 3.0f);
    G(Scalef)(2.0f, 2.0f, 2.0f);
    d[0] = 1; d[1] = 0; d[2] = 0; d[3] = 0;
    G(TexGendv)(GL_S, GL_EYE_PLANE, d);
    d[0] = 0; d[1] = 0; d[2] = 1; d[3] = 4;
    G(TexGendv)(GL_T, GL_EYE_PLANE, d);
    G(LoadIdentity)();
    G(GetTexGenfv)(GL_S, GL_EYE_PLANE, f); CHECK(near4(f, 0.5, 0, 0, -0.5));
    G(GetTexGenfv)(GL_T, GL_EYE_PLANE, f); CHECK(near4(f, 0, 0, 0.5, 2.5));
    /* each unit its own */
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(GetTexGeniv)(GL_S, GL_TEXTURE_GEN_MODE, iv); CHECK(iv[0] == GL_EYE_LINEAR);
    G(Enable)(GL_TEXTURE_GEN_Q);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    CHECK(!G(IsEnabled)(GL_TEXTURE_GEN_Q) && C->st.unit_en[1] & (1ull << GLC_TEXTURE_GEN_Q));
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    CHECK(G(IsEnabled)(GL_TEXTURE_GEN_Q));
    G(Disable)(GL_TEXTURE_GEN_Q);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    CHECK(err() == GL_NO_ERROR);
    /* errors leave the state alone */
    G(TexGeni)(GL_R, GL_TEXTURE_GEN_MODE, GL_SPHERE_MAP); CHECK(err() == GL_INVALID_ENUM);
    G(TexGeni)(GL_Q, GL_TEXTURE_GEN_MODE, GL_SPHERE_MAP); CHECK(err() == GL_INVALID_ENUM);
    G(GetTexGeniv)(GL_R, GL_TEXTURE_GEN_MODE, iv); CHECK(iv[0] == GL_OBJECT_LINEAR);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_LINEAR); CHECK(err() == GL_INVALID_ENUM);
    G(TexGeni)(0x2004, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR); CHECK(err() == GL_INVALID_ENUM);
    G(TexGenf)(GL_S, GL_OBJECT_PLANE, 1.0f); CHECK(err() == GL_INVALID_ENUM);   /* a plane: the v forms */
    G(TexGenfv)(GL_S, 0x1234, f); CHECK(err() == GL_INVALID_ENUM);
    G(GetTexGenfv)(GL_S, 0x1234, f); CHECK(err() == GL_INVALID_ENUM);
    G(GetTexGenfv)(0x1234, GL_EYE_PLANE, f); CHECK(err() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION);
    G(GetTexGeniv)(GL_S, GL_TEXTURE_GEN_MODE, iv); CHECK(iv[0] == GL_OBJECT_LINEAR);
    /* back to table 6.14 */
    for (k = 0; k < 4; k++) {
        G(TexGeni)(coords[k], GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
        f[0] = (GLfloat)(k == 0); f[1] = (GLfloat)(k == 1); f[2] = f[3] = 0;
        G(TexGenfv)(coords[k], GL_OBJECT_PLANE, f);
        G(TexGenfv)(coords[k], GL_EYE_PLANE, f);
    }
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ the keys */

static void texgen_keys(void)
{
    struct ffvs_key vk;
    struct ffps_key pk;
    struct gl_context *c = C;
    tex_on(0, 1);
    tex_on(1, 0);
    gl_validate(c);
    gl_ffmap_src(c, 0);
    gl_ffmap_keys(c, &vk, &pk);
    CHECK(vk.tc_out_mask == 1 && vk.tc_dims[0] == 2 && !vk.tc_xform[0] && !vk.tc_glgen[0][0] && !pk.st[0].proj);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    G(TexGeni)(GL_T, GL_TEXTURE_GEN_MODE, GL_SPHERE_MAP);
    G(Enable)(GL_TEXTURE_GEN_S);
    G(Enable)(GL_TEXTURE_GEN_T);
    gl_ffmap_keys(c, &vk, &pk);
    CHECK(vk.tc_glgen[0][0] == FFVS_GLGEN_OBJECT && vk.tc_glgen[0][1] == FFVS_GLGEN_SPHERE && !vk.tc_glgen[0][2] &&
          vk.tc_dims[0] == 4 && vk.normal && !pk.st[0].proj && !vk.tc_xform[0]);
    CHECK(gl_ffmap_needs(c) == (GL_NEED_NORMAL | GL_NEED_TC4(0)));
    G(Enable)(GL_TEXTURE_GEN_Q);                /* q generated (eye linear, plane 0): projected */
    gl_ffmap_keys(c, &vk, &pk);
    CHECK(vk.tc_glgen[0][3] == FFVS_GLGEN_EYE && pk.st[0].proj);
    G(Disable)(GL_TEXTURE_GEN_Q);
    G(Disable)(GL_TEXTURE_GEN_T);
    gl_ffmap_keys(c, &vk, &pk);
    CHECK(!vk.normal && vk.tc_glgen[0][0] == FFVS_GLGEN_OBJECT && !vk.tc_glgen[0][1]);
    G(Disable)(GL_TEXTURE_GEN_S);
    /* the texture matrix: COUNT4; projective: the pixel stage divides */
    G(MatrixMode)(GL_TEXTURE);
    G(Translatef)(0.5f, 0.0f, 0.0f);
    gl_ffmap_keys(c, &vk, &pk);
    CHECK(vk.tc_xform[0] == 4 && vk.tc_dims[0] == 4 && !pk.st[0].proj && gl_ffmap_needs(c) == GL_NEED_TC4(0));
    {
        GLfloat m[16];
        u32 i;
        for (i = 0; i < 16; i++) m[i] = (GLfloat)((i % 5) == 0);
        m[3] = 0.5f;                            /* row 3: q = 0.5 s + q */
        G(LoadMatrixf)(m);
    }
    gl_ffmap_keys(c, &vk, &pk);
    CHECK(vk.tc_xform[0] == 4 && pk.st[0].proj);
    G(LoadIdentity)();
    G(MatrixMode)(GL_MODELVIEW);
    gl_ffmap_keys(c, &vk, &pk);
    CHECK(!vk.tc_xform[0] && vk.tc_dims[0] == 2 && gl_ffmap_needs(c) == 0);
    /* a q in the draw's coordinates */
    gl_ffmap_src(c, 1);
    CHECK(c->dirty & GL_D_PROG);
    gl_ffmap_keys(c, &vk, &pk);
    CHECK(vk.tc_dims[0] == 4 && pk.st[0].proj && !vk.tc_xform[0]);
    gl_ffmap_src(c, 0);
    /* a unit that does not sample: none of it */
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(Enable)(GL_TEXTURE_GEN_S);
    G(MatrixMode)(GL_TEXTURE);
    G(Scalef)(2.0f, 2.0f, 2.0f);
    G(MatrixMode)(GL_MODELVIEW);
    gl_ffmap_keys(c, &vk, &pk);
    CHECK(vk.tc_out_mask == 1 && !vk.tc_glgen[1][0] && !vk.tc_xform[1] && gl_ffmap_needs(c) == 0);
    G(Disable)(GL_TEXTURE_GEN_S);
    G(MatrixMode)(GL_TEXTURE);
    G(LoadIdentity)();
    G(MatrixMode)(GL_MODELVIEW);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    G(TexGeni)(GL_T, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ the reference (2.10.4, 2.10.2) */

/* every unit's (docs/history/plans/gl14-plan.md WP9: units 2 and 3 as 0 and 1) */
struct rgen {
    GLenum mode[GL_TEX_UNITS][4];       /* 0: not generated */
    double obj[GL_TEX_UNITS][4][4], eye[GL_TEX_UNITS][4][4];  /* eye planes as given under the identity modelview */
    double texm[GL_TEX_UNITS][16];
    double mv[16];
};

static void unit3(double *v)
{
    double l = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0) { v[0] /= l; v[1] /= l; v[2] /= l; }
}

/* the coordinates of unit u for a vertex: object p, normal n, the current
 * coordinates tc (s, t, r, q), after generation and the texture matrix */
static void ref_tc(const struct rgen *g, u32 u, const double *p, const double *n, const double *tc, double *out)
{
    double E[4], N[3], I[3], R[3], m, a[4], nd;
    u32 r, k;
    for (r = 0; r < 4; r++) E[r] = g->mv[r] * p[0] + g->mv[4 + r] * p[1] + g->mv[8 + r] * p[2] + g->mv[12 + r];
    /* the normal through the inverse transpose of the upper 3x3: the modelviews here are rotations and translations */
    for (r = 0; r < 3; r++) N[r] = g->mv[r] * n[0] + g->mv[4 + r] * n[1] + g->mv[8 + r] * n[2];
    for (k = 0; k < 3; k++) I[k] = E[k];
    unit3(I);
    nd = N[0] * I[0] + N[1] * I[1] + N[2] * I[2];
    for (k = 0; k < 3; k++) R[k] = I[k] - 2 * nd * N[k];
    m = 2 * sqrt(R[0] * R[0] + R[1] * R[1] + (R[2] + 1) * (R[2] + 1));
    for (k = 0; k < 4; k++) {
        const double *pl;
        switch (g->mode[u][k]) {
        case GL_OBJECT_LINEAR:
            pl = g->obj[u][k];
            a[k] = pl[0] * p[0] + pl[1] * p[1] + pl[2] * p[2] + pl[3];
            break;
        case GL_EYE_LINEAR:
            pl = g->eye[u][k];
            a[k] = pl[0] * E[0] + pl[1] * E[1] + pl[2] * E[2] + pl[3] * E[3];
            break;
        case GL_SPHERE_MAP: a[k] = R[k] / m + 0.5; break;
        default: a[k] = tc[k]; break;
        }
    }
    for (r = 0; r < 4; r++)
        out[r] = g->texm[u][r] * a[0] + g->texm[u][4 + r] * a[1] + g->texm[u][8 + r] * a[2] + g->texm[u][12 + r] * a[3];
}

static void rgen_apply(const struct rgen *g)
{
    static const GLenum coords[4] = { GL_S, GL_T, GL_R, GL_Q };
    GLfloat f[16];
    u32 u, k;
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    for (u = 0; u < GL_TEX_UNITS; u++) {
        X(ActiveTextureARB)(GL_TEXTURE0_ARB + u);
        for (k = 0; k < 4; k++) {
            GLdouble d[4];
            u32 j;
            if (g->mode[u][k]) {
                G(TexGeni)(coords[k], GL_TEXTURE_GEN_MODE, (GLint)g->mode[u][k]);
                G(Enable)(GL_TEXTURE_GEN_S + k);
            } else {
                G(Disable)(GL_TEXTURE_GEN_S + k);
            }
            for (j = 0; j < 4; j++) d[j] = g->obj[u][k][j];
            G(TexGendv)(coords[k], GL_OBJECT_PLANE, d);
            for (j = 0; j < 4; j++) d[j] = g->eye[u][k][j];
            G(TexGendv)(coords[k], GL_EYE_PLANE, d);
        }
        G(MatrixMode)(GL_TEXTURE);
        for (k = 0; k < 16; k++) f[k] = (GLfloat)g->texm[u][k];
        G(LoadMatrixf)(f);
        G(MatrixMode)(GL_MODELVIEW);
    }
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    for (k = 0; k < 16; k++) f[k] = (GLfloat)g->mv[k];
    G(LoadMatrixf)(f);
}

static u32 nvert, nfrag, rng = 99;
static double rnd(double lo, double hi)
{
    rng = rng * 1103515245u + 12345u;
    return lo + (hi - lo) * (double)((rng >> 8) & 0xffff) / 65535.0;
}

/* the vertex program on random vertices against the reference */
static void run_case(const char *what, const struct rgen *g, u32 src_q)
{
    struct ffvs_key vk;
    struct ffps_key pk;
    struct sh_ir_module vs;
    struct sh_diag d;
    static GLfloat vc[256][4];
    u32 v, i, u, bad = 0;
    rgen_apply(g);
    gl_validate(C);
    gl_ffmap_src(C, src_q);
    gl_ffmap_keys(C, &vk, &pk);
    if (sh_build_ffvs(&vk, &vs, &d) != SH_OK) {
        CHECKF(0, "%s: ffvs: %s", what, d.msg);
        return;
    }
    gl_ffmap_vs_constants(C, vc, 256);
    for (v = 0; v < 16; v++) {
        struct sh_interp_io io;
        double p[3], n[3], tc[GL_TEX_UNITS][4], want[4];
        p[0] = rnd(-3, 3); p[1] = rnd(-3, 3); p[2] = rnd(-8, -1);
        n[0] = rnd(-1, 1); n[1] = rnd(-1, 1); n[2] = rnd(0.2, 1);
        unit3(n);
        for (u = 0; u < GL_TEX_UNITS; u++) {
            for (i = 0; i < 4; i++) tc[u][i] = rnd(-2, 2);
            if (!((src_q >> u) & 1)) tc[u][2] = 0, tc[u][3] = 1;   /* a compact source: (s, t, 0, 1) */
            else tc[u][3] = rnd(0.5, 2);
        }
        sh_interp_io_init(&io);
        io.fconst = (const float (*)[4])vc;
        io.nfconst = 256;
        for (i = 0; i < vs.ninput; i++) {
            float *x = io.inputs[i];
            u32 k;
            switch (vs.inputs[i].usage) {
            case IR_SEM_POSITION: x[0] = (float)p[0]; x[1] = (float)p[1]; x[2] = (float)p[2]; x[3] = 1; break;
            case IR_SEM_NORMAL: x[0] = (float)n[0]; x[1] = (float)n[1]; x[2] = (float)n[2]; x[3] = 1; break;
            case IR_SEM_TEXCOORD:
                /* the fetch: the components the source gives, (0, 0, 0, 1) for the others */
                for (k = 0; k < 4; k++) x[k] = (float)tc[vs.inputs[i].usage_index][k];
                break;
            default: x[3] = 1; break;
            }
        }
        if (sh_interp_run(&vs, &io, &d) != SH_OK) {
            CHECKF(0, "%s: vs run: %s", what, d.msg);
            break;
        }
        for (u = 0; u < GL_TEX_UNITS; u++) {
            s32 o = ir_find_output(&vs, IR_SEM_TEXCOORD, u);
            if (!(vk.tc_out_mask & (1u << u))) continue;
            ref_tc(g, u, p, n, tc[u], want);
            if (o < 0) { bad++; continue; }
            for (i = 0; i < 4; i++) {
                /* without a matrix and generation the program passes s, t only: r and q are not compared */
                if (vk.tc_dims[u] == 2 && i >= 2) continue;
                if (fabs(io.outputs[o][i] - want[i]) > 2e-4 * (1 + fabs(want[i]))) {
                    if (bad++ < 4)
                        fprintf(stderr, "  %s: vertex %u unit %u component %u is %.6f, GL says %.6f\n", what, v, u, i,
                                (double)io.outputs[o][i], want[i]);
                    break;
                }
            }
        }
        nvert++;
    }
    CHECKF(bad == 0, "%s: %u coordinates off", what, bad);
    ir_module_fini(&vs);
}

static void rgen_init(struct rgen *g)
{
    u32 u, k;
    memset(g, 0, sizeof *g);
    for (u = 0; u < GL_TEX_UNITS; u++) {
        for (k = 0; k < 4; k++) {
            g->obj[u][k][0] = rnd(-1, 1); g->obj[u][k][1] = rnd(-1, 1); g->obj[u][k][2] = rnd(-1, 1);
            g->obj[u][k][3] = rnd(-1, 1);
            g->eye[u][k][0] = rnd(-1, 1); g->eye[u][k][1] = rnd(-1, 1); g->eye[u][k][2] = rnd(-1, 1);
            g->eye[u][k][3] = rnd(-1, 1);
        }
        for (k = 0; k < 16; k++) g->texm[u][k] = (k % 5) == 0;
    }
    for (k = 0; k < 16; k++) g->mv[k] = (k % 5) == 0;
}

static void texgen_vertices(void)
{
    static const GLenum modes[3] = { GL_OBJECT_LINEAR, GL_EYE_LINEAR, GL_SPHERE_MAP };
    struct rgen g;
    char what[96];
    u32 m, k, x;
    tex_on(0, 1);
    tex_on(1, 1);
    tex_on(2, 1);
    tex_on(3, 1);
    /* every mode on every component it may have, alone (units 2 and 3 the
     * other way round) */
    for (m = 0; m < 3; m++)
        for (k = 0; k < 4; k++) {
            if (modes[m] == GL_SPHERE_MAP && k > 1) continue;
            rgen_init(&g);
            g.mode[0][k] = modes[m];
            g.mode[1][3 - k] = modes[m] == GL_SPHERE_MAP ? GL_EYE_LINEAR : modes[m];
            g.mode[2][modes[m] == GL_SPHERE_MAP ? 1 - k : (k + 1) & 3] = modes[m];
            g.mode[3][(k + 2) & 3] = modes[m] == GL_SPHERE_MAP ? GL_OBJECT_LINEAR : modes[m];
            snprintf(what, sizeof what, "mode 0x%x on component %u", modes[m], k);
            run_case(what, &g, 0);
        }
    /* mixtures under a rotated, translated modelview; with no, an affine,
     * a projective texture matrix; with q in the source */
    for (x = 0; x < 3; x++)
        for (k = 0; k < 2; k++) {
            rgen_init(&g);
            g.mode[0][0] = GL_SPHERE_MAP; g.mode[0][1] = GL_OBJECT_LINEAR; g.mode[0][3] = GL_EYE_LINEAR;
            g.mode[1][0] = GL_EYE_LINEAR; g.mode[1][2] = GL_OBJECT_LINEAR;
            g.mode[2][1] = GL_SPHERE_MAP; g.mode[2][2] = GL_EYE_LINEAR;
            g.mode[3][0] = GL_OBJECT_LINEAR; g.mode[3][1] = GL_EYE_LINEAR; g.mode[3][3] = GL_OBJECT_LINEAR;
            g.mv[0] = 0.8; g.mv[1] = 0.6; g.mv[4] = -0.6; g.mv[5] = 0.8;    /* a rotation about z */
            g.mv[12] = 0.5; g.mv[13] = -1; g.mv[14] = -2;
            if (x) {
                u32 u;
                for (u = 0; u < GL_TEX_UNITS; u++) {
                    g.texm[u][0] = 0.8; g.texm[u][1] = 0.2; g.texm[u][4] = -0.3; g.texm[u][5] = 1.1;
                    g.texm[u][9] = 0.4; g.texm[u][12] = 0.25; g.texm[u][13] = -0.5;
                    if (x == 2) { g.texm[u][3] = 0.3; g.texm[u][7] = -0.2; g.texm[u][15] = 1.5; }
                }
            }
            snprintf(what, sizeof what, "mixed modes, texture matrix %u, q in the source %u", x, k);
            run_case(what, &g, k ? 15u : 0u);
        }
    /* only the texture matrix */
    rgen_init(&g);
    g.texm[0][0] = 2; g.texm[0][13] = 0.5; g.texm[1][2] = 1; g.texm[1][8] = 0;
    g.texm[2][1] = -1; g.texm[2][12] = 0.75; g.texm[3][7] = 0.5; g.texm[3][15] = 2;
    run_case("texture matrices without generation", &g, 0);
    run_case("texture matrices, q in the source", &g, 15);
    run_case("texture matrices, q in units 1 and 3's source", &g, 10);
    /* back */
    rgen_init(&g);
    rgen_apply(&g);
    tex_on(3, 0);
    tex_on(2, 0);
    tex_on(1, 0);
    tex_on(0, 0);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ fragments: s/q, t/q */

/* A triangle with its coordinates projected (q 0.5 to 2 at its corners,
 * and a projective texture matrix): the vertex program, the outputs
 * interpolated perspective-correctly as the rasteriser does (w 1 to 4),
 * the pixel program sampling the 4 x 4 texture; against the texel of
 * (s/q, t/q) of the interpolated (s, t, q) (2.10.2, 3.8: the division per
 * fragment; dividing at the vertices would sample elsewhere) */
static void texgen_fragments(void)
{
    static const float tx[3][4] = { { 0.1f, 0.1f, 0, 0.5f }, { 1.8f, 0.2f, 0, 2.0f }, { 0.3f, 0.9f, 0, 1.0f } };
    static const float wv[3] = { 1.0f, 4.0f, 2.0f };
    struct ffvs_key vk;
    struct ffps_key pk;
    struct sh_ir_module vs, ps;
    struct sh_diag d;
    struct sh_texture t;
    static GLfloat vc[256][4], pc[16][4];
    float texels[16][4], out[3][4];
    u32 i, j, k, a, b, bad = 0, judged = 0;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++) {
            texels[j * 4 + i][0] = (16 * i * 4 + 8) / 255.0f;
            texels[j * 4 + i][1] = (16 * j * 4 + 8) / 255.0f;
            texels[j * 4 + i][2] = 128 / 255.0f;
            texels[j * 4 + i][3] = 1.0f;
        }
    memset(&t, 0, sizeof t);
    t.target = IR_TEX_2D;
    t.width = t.height = 4;
    t.depth = 1;
    t.texels = &texels[0][0];
    t.filter = SH_FILTER_POINT;
    tex_on(0, 1);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    G(MatrixMode)(GL_TEXTURE);
    {
        GLfloat m[16];
        for (i = 0; i < 16; i++) m[i] = (GLfloat)((i % 5) == 0);
        m[3] = 0.25f;                           /* q' = q + 0.25 s */
        m[12] = 0.05f;
        G(LoadMatrixf)(m);
    }
    G(MatrixMode)(GL_MODELVIEW);
    gl_validate(C);
    gl_ffmap_src(C, 1);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(pk.st[0].proj && vk.tc_xform[0] == 4);
    if (sh_build_ffvs(&vk, &vs, &d) != SH_OK || sh_build_ffps(&pk, &ps, &d) != SH_OK) {
        CHECKF(0, "fragments: %s", d.msg);
        return;
    }
    gl_ffmap_vs_constants(C, vc, 256);
    gl_ffmap_ps_constants(C, pc, 16);
    for (k = 0; k < 3; k++) {
        struct sh_interp_io io;
        s32 o = -1;
        sh_interp_io_init(&io);
        io.fconst = (const float (*)[4])vc;
        io.nfconst = 256;
        for (i = 0; i < vs.ninput; i++) {
            if (vs.inputs[i].usage == IR_SEM_TEXCOORD) memcpy(io.inputs[i], tx[k], 16);
            else io.inputs[i][3] = 1.0f;
            if (vs.inputs[i].usage == IR_SEM_COLOR) io.inputs[i][0] = io.inputs[i][1] = io.inputs[i][2] = 1.0f;
        }
        if (sh_interp_run(&vs, &io, &d) != SH_OK || (o = ir_find_output(&vs, IR_SEM_TEXCOORD, 0)) < 0) break;
        memcpy(out[k], io.outputs[o], 16);
    }
    for (a = 0; a <= 10; a++)
        for (b = 0; a + b <= 10; b++) {
            double l[3], w[3], sw = 0, c[4] = { 0, 0, 0, 0 }, s, tt;
            struct sh_interp_io io;
            s32 oc;
            u32 ti, tj;
            l[0] = a / 10.0; l[1] = b / 10.0; l[2] = 1 - l[0] - l[1];
            for (k = 0; k < 3; k++) { w[k] = l[k] / wv[k]; sw += w[k]; }
            for (k = 0; k < 3; k++)
                for (i = 0; i < 4; i++) c[i] += w[k] / sw * out[k][i];
            /* GL: the matrix on the interpolated (s, t, r, q) is the
             * interpolation of the vertices' (it is linear); then s/q, t/q */
            s = c[0] / c[3];
            tt = c[1] / c[3];
            if (fabs(s * 4 - floor(s * 4 + 0.5)) < 0.02 || fabs(tt * 4 - floor(tt * 4 + 0.5)) < 0.02) continue;
            ti = (u32)((s - floor(s)) * 4) & 3;     /* GL_REPEAT */
            tj = (u32)((tt - floor(tt)) * 4) & 3;
            sh_interp_io_init(&io);
            io.fconst = (const float (*)[4])pc;
            io.nfconst = 16;
            io.tex[0] = &t;
            for (i = 0; i < ps.ninput; i++) {
                if (ps.inputs[i].usage == IR_SEM_TEXCOORD)
                    for (k = 0; k < 4; k++) io.inputs[i][k] = (float)c[k];
                if (ps.inputs[i].usage == IR_SEM_COLOR) io.inputs[i][0] = io.inputs[i][1] = io.inputs[i][2] = io.inputs[i][3] = 1;
            }
            if (sh_interp_run(&ps, &io, &d) != SH_OK || (oc = ir_find_output(&ps, IR_SEM_COLOR, 0)) < 0) {
                bad++;
                continue;
            }
            judged++;
            if (fabs(io.outputs[oc][0] - texels[tj * 4 + ti][0]) > 1e-4 || fabs(io.outputs[oc][1] - texels[tj * 4 + ti][1]) > 1e-4) {
                if (bad++ < 3)
                    fprintf(stderr, "  projected: (%u, %u)/10: s/q %.4f t/q %.4f: got (%.3f %.3f), texel (%u, %u)\n", a, b, s,
                            tt, (double)io.outputs[oc][0], (double)io.outputs[oc][1], ti, tj);
            }
        }
    CHECKF(bad == 0 && judged > 30, "projected fragments: %u of %u off", bad, judged);
    nfrag += judged;
    ir_module_fini(&vs);
    ir_module_fini(&ps);
    G(MatrixMode)(GL_TEXTURE);
    G(LoadIdentity)();
    G(MatrixMode)(GL_MODELVIEW);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    gl_ffmap_src(C, 0);
    tex_on(0, 0);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ the draws */

static void texgen_draws(void)
{
    s32 ht;
    u32 v;
    tex_on(0, 1);
    /* q 1 throughout: the compact layout, s and t */
    G(Begin)(GL_TRIANGLES);
    for (v = 0; v < 3; v++) {
        G(TexCoord2f)(0.25f * v, 0.5f);
        G(Vertex2f)((GLfloat)v, 1.0f);
    }
    G(End)();
    G(Flush)();
    ht = hw_of(IR_SEM_TEXCOORD, 0);
    CHECK(!C->imm_wide && ht >= 0 && F.draw.n == 3 && F.draw.attr[2][ht][0] == 0.5f && !F.draw.badfmt);
    CHECK(!((const struct ffps_key *)gl_scr.fp->key)->st[0].proj);
    /* a q from the second vertex on: the primitive goes wide there, every
     * vertex keeps its coordinates, the stage projects */
    G(Begin)(GL_TRIANGLES);
    G(TexCoord2f)(0.1f, 0.2f);
    G(Vertex2f)(0.0f, 0.0f);
    G(TexCoord4f)(0.3f, 0.4f, 0.5f, 2.0f);
    G(Vertex2f)(1.0f, 0.0f);
    G(TexCoord4f)(0.6f, 0.7f, 0.0f, 0.5f);
    G(Vertex2f)(1.0f, 1.0f);
    G(End)();
    G(Flush)();
    ht = hw_of(IR_SEM_TEXCOORD, 0);
    CHECK(C->imm_wide && C->imm_q == 1 && ht >= 0 && F.draw.n == 3 && !F.draw.badfmt);
    if (ht >= 0) {
        CHECK(near4(F.draw.attr[0][ht], 0.1, 0.2, 0, 1));
        CHECK(near4(F.draw.attr[1][ht], 0.3, 0.4, 0.5, 2));
        CHECK(near4(F.draw.attr[2][ht], 0.6, 0.7, 0, 0.5));
    }
    CHECK(((const struct ffps_key *)gl_scr.fp->key)->st[0].proj);
    /* the current q not 1 at glBegin: wide from the start */
    G(Begin)(GL_POINTS);
    G(Vertex2f)(0.0f, 0.0f);
    G(End)();
    G(Flush)();
    ht = hw_of(IR_SEM_TEXCOORD, 0);
    CHECK(C->imm_wide && ht >= 0 && F.draw.n == 1 && near4(F.draw.attr[0][ht], 0.6, 0.7, 0, 0.5));
    /* arrays: four components fetched as they are; off: the current four */
    {
        static const GLfloat pos[3][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 } };
        static const GLfloat tc4[3][4] = { { 0.1f, 0.2f, 0.3f, 2.0f }, { 0.4f, 0.5f, 0.6f, 0.5f }, { 0.7f, 0.8f, 0.9f, 1.0f } };
        G(VertexPointer)(2, GL_FLOAT, 0, pos);
        G(TexCoordPointer)(4, GL_FLOAT, 0, tc4);
        G(EnableClientState)(GL_VERTEX_ARRAY);
        G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
        G(DrawArrays)(GL_TRIANGLES, 0, 3);
        G(Flush)();
        ht = hw_of(IR_SEM_TEXCOORD, 0);
        CHECK(ht >= 0 && F.draw.n == 3 && !F.draw.badfmt && near4(F.draw.attr[1][ht], 0.4, 0.5, 0.6, 0.5));
        CHECK(((const struct ffps_key *)gl_scr.fp->key)->st[0].proj && C->src_q == 1);
        G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
        G(DrawArrays)(GL_TRIANGLES, 0, 3);      /* the current (0.6, 0.7, 0, 0.5): a constant */
        G(Flush)();
        ht = hw_of(IR_SEM_TEXCOORD, 0);
        CHECK(ht >= 0 && F.draw.n == 3 && near4(F.draw.attr[2][ht], 0.6, 0.7, 0, 0.5));
        CHECK(((const struct ffps_key *)gl_scr.fp->key)->st[0].proj);
        G(TexCoord2f)(0.0f, 0.0f);
        G(DrawArrays)(GL_TRIANGLES, 0, 3);      /* q 1: nothing projected */
        G(Flush)();
        CHECK(!((const struct ffps_key *)gl_scr.fp->key)->st[0].proj && C->src_q == 0);
        G(DisableClientState)(GL_VERTEX_ARRAY);
    }
    /* generation draws wide: the four coordinates of the program's input */
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    G(Enable)(GL_TEXTURE_GEN_S);
    G(Begin)(GL_TRIANGLES);
    for (v = 0; v < 3; v++) G(Vertex2f)((GLfloat)v, 1.0f);
    G(End)();
    G(Flush)();
    CHECK(C->imm_wide && F.draw.n == 3 && ((const struct ffvs_key *)gl_scr.vp->key)->tc_glgen[0][0] == FFVS_GLGEN_OBJECT);
    G(Disable)(GL_TEXTURE_GEN_S);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    tex_on(0, 0);
    CHECK(err() == GL_NO_ERROR);
}

int main(void)
{
    setup_opts = GL_OPT_EXT_TEST;       /* GL_ARB_multitexture's entries for unit 1 (reported: no difference) */
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    texgen_state();
    texgen_keys();
    texgen_vertices();
    texgen_fragments();
    texgen_draws();
    CHECK(F.bad_headers == 0);
    teardown();
    printf("test_gl_texgen: %u vertices against 2.10.4 and 2.10.2, %u projected fragments\n", nvert, nfrag);
    return done("test_gl_texgen");
}
