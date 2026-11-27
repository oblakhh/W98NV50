/* SPDX-License-Identifier: MIT */
/* test_gl_mtex.c - the second texture unit (GL_ARB_multitexture) and the
 * user clip planes on the host:
 *   - the state each unit has of its own (binding, environment mode and
 *     colour, GL_TEXTURE_2D, the texture matrix, current coordinates, the
 *     coordinate array) and the queries, errors, and the enums refused
 *     while the extension is not reported;
 *   - every pair of environment modes (GL 1.1's four and GL_ADD) on every
 *     pair of base formats, through ffmap.c, the key builder and the
 *     generated pixel program in the interpreter with a texel on each
 *     sampler, against table 3.11 applied twice (unit 0 to the fragment,
 *     unit 1 to unit 0's result: 3.8.10 with ARB_multitexture), and unit 1
 *     alone after a unit 0 that is off;
 *   - what a draw with both units sends: a TIC and TSC entry bound for
 *     each sampler, the texture coordinates of each unit fetched (immediate
 *     mode's glMultiTexCoord, each unit's array);
 *   - glClipPlane: the plane taken through the inverse of the modelview
 *     at the call (2.11) against an inverse computed here, glGetClipPlane,
 *     the enables, the key's planes, CLIP_DISTANCE_ENABLE, and the vertex
 *     program in the interpreter writing plane . eye position for each. */
#include "gltest.h"
#include "interp/interp.h"
#include "frontend/ffconst.h"
#include "ir/ir.h"
#include <math.h>

#define S3 NV50_SUBCH_3D
#define X(name) ((gl_pfn_##name)gl_ext_table[GL_X_##name])

static GLenum err(void)
{
    GLenum e = G(GetError)();
    while (G(GetError)() != GL_NO_ERROR) { }
    return e;
}

/* ------------------------------------------------------------ the state of each unit */

static void unit_state(void)
{
    GLint v;
    GLfloat f[16];
    static const u8 px[4] = { 1, 2, 3, 4 };
    G(BindTexture)(GL_TEXTURE_2D, 5);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_DECAL);
    G(Enable)(GL_TEXTURE_2D);
    G(TexCoord2f)(0.5f, 0.25f);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    CHECK(err() == GL_NO_ERROR);
    G(GetIntegerv)(GL_ACTIVE_TEXTURE_ARB, &v); CHECK(v == GL_TEXTURE1_ARB);
    G(GetIntegerv)(GL_TEXTURE_BINDING_2D, &v); CHECK(v == 0);
    CHECK(!G(IsEnabled)(GL_TEXTURE_2D));
    G(GetIntegerv)(GL_TEXTURE_ENV_MODE, &v);    /* not a glGet in gl/ yet (G19): an error */
    err();
    G(BindTexture)(GL_TEXTURE_2D, 6);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);    /* GL_EXT_texture_env_add, pending */
    CHECK(err() == GL_NO_ERROR && C->env_mode[1] == GL_ADD && C->env_mode[0] == GL_DECAL);
    {
        GLfloat ec[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
        G(TexEnvfv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, ec);
        CHECK(C->env_color[1][1] == 0.5f && C->env_color[0][1] == 0.0f);
    }
    G(Enable)(GL_TEXTURE_2D);
    CHECK(gl_unit_on(C, 1, GLC_TEXTURE_2D) && gl_unit_on(C, 0, GLC_TEXTURE_2D));
    G(Disable)(GL_TEXTURE_2D);
    CHECK(!gl_unit_on(C, 1, GLC_TEXTURE_2D) && gl_unit_on(C, 0, GLC_TEXTURE_2D));
    G(Enable)(GL_TEXTURE_2D);
    /* the texture matrix stacks */
    G(MatrixMode)(GL_TEXTURE);
    G(Translatef)(2.0f, 0.0f, 0.0f);
    G(PushMatrix)();
    G(GetIntegerv)(GL_TEXTURE_STACK_DEPTH, &v); CHECK(v == 2);
    G(GetFloatv)(GL_TEXTURE_MATRIX, f); CHECK(f[12] == 2.0f);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    G(GetIntegerv)(GL_TEXTURE_STACK_DEPTH, &v); CHECK(v == 1);
    G(GetFloatv)(GL_TEXTURE_MATRIX, f); CHECK(f[12] == 0.0f);
    G(GetIntegerv)(GL_TEXTURE_BINDING_2D, &v); CHECK(v == 5);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(PopMatrix)();
    G(LoadIdentity)();
    G(MatrixMode)(GL_MODELVIEW);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    /* current coordinates of each unit: TexCoord is unit 0's */
    X(MultiTexCoord2fARB)(GL_TEXTURE1_ARB, 3.0f, 4.0f);
    X(MultiTexCoord4fvARB)(GL_TEXTURE0_ARB, f);         /* f: the identity's first column (1, 0, 0, 0) */
    CHECK(C->tc[0][0] == 1.0f && C->tc[0][3] == 0.0f && C->tc[1][0] == 3.0f && C->tc[1][1] == 4.0f &&
          C->tc[1][3] == 1.0f);
    X(MultiTexCoord1sARB)(GL_TEXTURE1_ARB, 7);
    CHECK(C->tc[1][0] == 7.0f && C->tc[1][1] == 0.0f && C->tc[1][3] == 1.0f);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(GetFloatv)(GL_CURRENT_TEXTURE_COORDS, f); CHECK(f[0] == 7.0f);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    G(GetFloatv)(GL_CURRENT_TEXTURE_COORDS, f); CHECK(f[0] == 1.0f);
    /* errors */
    X(ActiveTextureARB)(GL_TEXTURE0_ARB + GL_TEX_UNITS); CHECK(err() == GL_INVALID_ENUM && C->active_unit == 0);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB + GL_TEX_UNITS); CHECK(err() == GL_INVALID_ENUM);
    X(MultiTexCoord2fARB)(GL_TEXTURE0_ARB + GL_TEX_UNITS, 0, 0); CHECK(err() == GL_INVALID_ENUM);
    /* Quake III's r_primitives 3 gives the unit's number as the target:
     * taken as the unit's enum, logged once; GL_TEX_UNITS and up stay
     * errors (test_gl_tex4: units 2 and 3) */
    F.lines = 0;
    X(MultiTexCoord2fARB)(1, 5.0f, 6.0f);
    X(MultiTexCoord2fARB)(0, 8.0f, 9.0f);
    CHECK(err() == GL_NO_ERROR && C->tc[1][0] == 5.0f && C->tc[1][1] == 6.0f && C->tc[0][0] == 8.0f &&
          C->tc[0][1] == 9.0f && F.lines == 1 && strstr(F.last_line, "r_primitives 3"));
    X(MultiTexCoord2fARB)(GL_TEX_UNITS, 0, 0); CHECK(err() == GL_INVALID_ENUM && C->tc[0][0] == 8.0f && F.lines == 1);
    X(MultiTexCoord4fvARB)(GL_TEXTURE0_ARB, f);         /* back as above */
    G(Begin)(GL_POINTS);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    X(MultiTexCoord2fARB)(GL_TEXTURE1_ARB, 1, 1);      /* allowed inside */
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION && C->active_unit == 0);
    /* caps.c's pending row under GL_OPT_EXT_TEST (docs/history/plans/gl14-plan.md WP9) */
    G(GetIntegerv)(GL_MAX_TEXTURE_UNITS_ARB, &v); CHECK(v == GL_TEX_UNITS && err() == GL_NO_ERROR);
    /* the client unit: each unit's coordinate array */
    X(ClientActiveTextureARB)(GL_TEXTURE1_ARB);
    G(GetIntegerv)(GL_CLIENT_ACTIVE_TEXTURE_ARB, &v); CHECK(v == GL_TEXTURE1_ARB);
    G(TexCoordPointer)(3, GL_SHORT, 0, px);
    G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
    CHECK(C->arr[GL_ARR_TEX0 + 1].on && C->arr[GL_ARR_TEX0 + 1].size == 3 && !C->arr[GL_ARR_TEX0].on);
    CHECK(G(IsEnabled)(GL_TEXTURE_COORD_ARRAY));
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    CHECK(!G(IsEnabled)(GL_TEXTURE_COORD_ARRAY));
    X(ClientActiveTextureARB)(GL_TEXTURE1_ARB);
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(Disable)(GL_TEXTURE_2D);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    G(Disable)(GL_TEXTURE_2D);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ two units in the interpreter */

/* table 3.11 and GL_EXT_texture_env_add's table (as test_gl_tex.c's
 * ref_env, written from the specifications): f the incoming colour, t the
 * texture (L and I in t[0], A in t[3]), c the environment colour */
static void ref_env(GLenum mode, u32 base, const double *f, const double *t, const double *c, double *o)
{
    int k;
    double L = t[0], A = t[3];
    for (k = 0; k < 4; k++) o[k] = f[k];
    switch (base) {
    case GL_BASE_ALPHA:
        if (mode == GL_REPLACE) o[3] = A;
        else if (mode != GL_DECAL) o[3] = f[3] * A;
        break;
    case GL_BASE_LUMINANCE:
    case GL_BASE_LUMINANCE_ALPHA:
        for (k = 0; k < 3; k++) {
            if (mode == GL_REPLACE) o[k] = L;
            else if (mode == GL_MODULATE) o[k] = f[k] * L;
            else if (mode == GL_BLEND) o[k] = f[k] * (1 - L) + c[k] * L;
            else if (mode == GL_ADD) o[k] = f[k] + L;
        }
        if (base == GL_BASE_LUMINANCE_ALPHA && mode != GL_DECAL) o[3] = mode == GL_REPLACE ? A : f[3] * A;
        break;
    case GL_BASE_INTENSITY:
        for (k = 0; k < 4; k++) {
            if (mode == GL_REPLACE) o[k] = L;
            else if (mode == GL_MODULATE) o[k] = f[k] * L;
            else if (mode == GL_BLEND) o[k] = f[k] * (1 - L) + c[k] * L;
            else if (mode == GL_ADD) o[k] = f[k] + L;
        }
        break;
    default:
        for (k = 0; k < 3; k++) {
            if (mode == GL_REPLACE) o[k] = t[k];
            else if (mode == GL_MODULATE) o[k] = f[k] * t[k];
            else if (mode == GL_DECAL) o[k] = base == GL_BASE_RGB ? t[k] : f[k] * (1 - A) + t[k] * A;
            else if (mode == GL_BLEND) o[k] = f[k] * (1 - t[k]) + c[k] * t[k];
            else o[k] = f[k] + t[k];
        }
        if (base == GL_BASE_RGBA && mode != GL_DECAL) o[3] = mode == GL_REPLACE ? A : f[3] * A;
        break;
    }
    for (k = 0; k < 4; k++) o[k] = o[k] < 0 ? 0 : o[k] > 1 ? 1 : o[k];
}

/* a texel of base `base` as its TIC swizzle delivers it from bytes b, and
 * as GL's components (L, I in [0], A in [3]) */
static void texel(u32 base, const u8 *b, float *hw, double *gl)
{
    u32 k;
    double v[4];
    for (k = 0; k < 4; k++) v[k] = b[k] / 255.0;
    switch (base) {
    case GL_BASE_ALPHA: gl[0] = gl[1] = gl[2] = 0; gl[3] = v[0]; break;
    case GL_BASE_LUMINANCE: gl[0] = gl[1] = gl[2] = v[0]; gl[3] = 1; break;
    case GL_BASE_LUMINANCE_ALPHA: gl[0] = gl[1] = gl[2] = v[0]; gl[3] = v[1]; break;
    case GL_BASE_INTENSITY: gl[0] = gl[1] = gl[2] = gl[3] = v[0]; break;
    case GL_BASE_RGB: gl[0] = v[0]; gl[1] = v[1]; gl[2] = v[2]; gl[3] = 1; break;
    default: for (k = 0; k < 4; k++) gl[k] = v[k]; break;
    }
    for (k = 0; k < 4; k++) hw[k] = (float)gl[k];  /* (L, L, L, 1), (0, 0, 0, A), ...: what Mesa's swizzles give */
}

static int decal_defined(GLenum m, u32 b) { return m != GL_DECAL || b == GL_BASE_RGB || b == GL_BASE_RGBA; }

static void two_units(void)
{
    static const GLenum modes[5] = { GL_MODULATE, GL_DECAL, GL_BLEND, GL_REPLACE, GL_ADD };
    u32 m0, m1, b0, b1, trial, runs = 0;
    srand(23);
    for (m0 = 0; m0 < 5; m0++)
        for (m1 = 0; m1 < 5; m1++)
            for (b0 = GL_BASE_ALPHA; b0 <= GL_BASE_RGBA; b0++)
                for (b1 = GL_BASE_ALPHA; b1 <= GL_BASE_RGBA; b1++) {
                    if (!decal_defined(modes[m0], b0) || !decal_defined(modes[m1], b1)) continue;
                    for (trial = 0; trial < 3; trial++) {
                        struct ff_d3d_state s;
                        struct ffvs_key vk;
                        struct ffps_key pk;
                        struct sh_ir_module mod;
                        struct sh_interp_io io;
                        struct sh_diag d;
                        struct sh_texture tx[2];
                        static GLfloat k[16][4];
                        float hw[2][4], frag[4];
                        double gl0[4], gl1[4], fr[4], cc0[4], cc1[4], mid[4], want[4];
                        u8 bytes[2][4];
                        u32 i, u;
                        s32 oc;
                        for (i = 0; i < 4; i++) {
                            bytes[0][i] = (u8)(trial == 0 ? 255 : rand() & 255);
                            bytes[1][i] = (u8)(rand() & 255);
                            frag[i] = (float)((rand() & 255) / 255.0);
                            fr[i] = frag[i];
                            C->env_color[0][i] = (float)((rand() & 255) / 255.0);
                            C->env_color[1][i] = (float)((rand() & 255) / 255.0);
                            cc0[i] = C->env_color[0][i];
                            cc1[i] = C->env_color[1][i];
                        }
                        texel(b0, bytes[0], hw[0], gl0);
                        texel(b1, bytes[1], hw[1], gl1);
                        C->unit_on[0] = C->unit_on[1] = 1;
                        C->unit_base[0] = (u8)b0;
                        C->unit_base[1] = (u8)b1;
                        C->env_mode[0] = modes[m0];
                        C->env_mode[1] = modes[m1];
                        gl_ffmap_state(C, &s);
                        ff_build_keys(&s, &vk, &pk, NULL);
                        if (sh_build_ffps(&pk, &mod, &d) != SH_OK) {
                            CHECKF(0, "modes %x %x bases %u %u: ffps: %s", modes[m0], modes[m1], b0, b1, d.msg);
                            continue;
                        }
                        gl_ffmap_ps_constants(C, k, 16);
                        sh_interp_io_init(&io);
                        io.fconst = (const float (*)[4])k;
                        io.nfconst = 16;
                        for (u = 0; u < 2; u++) {
                            memset(&tx[u], 0, sizeof tx[u]);
                            tx[u].target = IR_TEX_2D;
                            tx[u].width = tx[u].height = tx[u].depth = 1;
                            tx[u].texels = hw[u];
                            io.tex[u] = &tx[u];
                        }
                        for (i = 0; i < mod.ninput; i++) {
                            if (mod.inputs[i].usage == IR_SEM_COLOR && mod.inputs[i].usage_index == 0) memcpy(io.inputs[i], frag, 16);
                            if (mod.inputs[i].usage == IR_SEM_TEXCOORD) {
                                io.inputs[i][0] = io.inputs[i][1] = 0.5f;
                                io.inputs[i][3] = 1.0f;
                            }
                        }
                        if (sh_interp_run(&mod, &io, &d) != SH_OK || (oc = ir_find_output(&mod, IR_SEM_COLOR, 0)) < 0) {
                            CHECKF(0, "modes %x %x: interp: %s", modes[m0], modes[m1], d.msg);
                            ir_module_fini(&mod);
                            continue;
                        }
                        ref_env(modes[m0], b0, fr, gl0, cc0, mid);
                        ref_env(modes[m1], b1, mid, gl1, cc1, want);
                        for (i = 0; i < 4; i++)
                            CHECKF(fabs(io.outputs[oc][i] - want[i]) < 1e-5, "modes %x %x bases %u %u: component %u is %f, "
                                   "GL says %f", modes[m0], modes[m1], b0, b1, i, io.outputs[oc][i], want[i]);
                        CHECK(pk.nstages == 2 && vk.tc_out_mask == ((pk.st[0].tex ? 1u : 0u) | (pk.st[1].tex ? 2u : 0u)));
                        ir_module_fini(&mod);
                        runs++;
                    }
                }
    printf("test_gl_mtex: %u two-unit environment programs run\n", runs);
    /* unit 1 alone: unit 0 passes the fragment on, unit 1 samples TEXCOORD1 through sampler 1 */
    {
        struct ff_d3d_state s;
        struct ffvs_key vk;
        struct ffps_key pk;
        C->unit_on[0] = 0;
        C->unit_on[1] = 1;
        C->unit_base[1] = GL_BASE_RGBA;
        C->env_mode[1] = GL_MODULATE;
        gl_ffmap_state(C, &s);
        ff_build_keys(&s, &vk, &pk, NULL);
        CHECK(pk.nstages == 2 && pk.st[0].tex == 0 && pk.st[1].tex == IR_TEX_2D && vk.tc_out_mask == 2 && vk.tc_src[1] == 1);
        C->unit_on[1] = 0;
        gl_ffmap_state(C, &s);
        ff_build_keys(&s, &vk, &pk, NULL);
        CHECK(pk.nstages == 0 && vk.tc_out_mask == 0);
    }
}

/* ------------------------------------------------------------ a draw with both units */

static s32 hw_of(u32 sem, u32 idx)
{
    u32 k;
    for (k = 0; gl_scr.vp && k < gl_scr.vp->info.ninput; k++)
        if (gl_scr.vp->info.in[k].sem == sem && gl_scr.vp->info.in[k].sem_index == idx) return (s32)gl_scr.vp->info.in[k].hw;
    return -1;
}

static void draw_both(void)
{
    static const u8 a[16] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 9, 9, 9, 9 };
    static const u8 b[4] = { 10, 20, 30, 40 };
    static const GLfloat tc1[8] = { 0.5f, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, 7.5f };
    static const GLfloat vtx[8] = { 0, 0, 1, 0, 1, 1, 0, 1 };
    u32 tic0, tic1, i;
    s32 t0, t1;
    G(BindTexture)(GL_TEXTURE_2D, 20);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, a);
    G(Enable)(GL_TEXTURE_2D);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(BindTexture)(GL_TEXTURE_2D, 21);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_LUMINANCE, 1, 1, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, b);
    G(Enable)(GL_TEXTURE_2D);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    fake_log_reset(&F);
    G(Begin)(GL_TRIANGLES);
    G(TexCoord2f)(0.25f, 0.75f);
    X(MultiTexCoord2fARB)(GL_TEXTURE1_ARB, -1.0f, 2.0f);
    G(Vertex2f)(0, 0);
    X(MultiTexCoord2fvARB)(GL_TEXTURE1_ARB, tc1);
    G(Vertex2f)(1, 0);
    G(Vertex2f)(1, 1);
    G(End)();
    G(Flush)();
    CHECK(err() == GL_NO_ERROR && C->unit_on[0] && C->unit_on[1] && C->unit_base[1] == GL_BASE_LUMINANCE);
    /* a TIC and TSC entry for each sampler of the pixel stage */
    CHECK(fake_count(&F, S3, NV50_3D_BIND_TIC(2)) >= 2 && fake_count(&F, S3, NV50_3D_BIND_TSC(2)) >= 2);
    tic0 = tic1 = ~0u;
    for (i = 0; i < fake_count(&F, S3, NV50_3D_BIND_TIC(2)); i++) {
        u32 v = fake_nth(&F, S3, NV50_3D_BIND_TIC(2), i);
        if (((v >> 1) & 0x7f) == 0) tic0 = v >> 9;
        if (((v >> 1) & 0x7f) == 1) tic1 = v >> 9;
    }
    CHECK(tic0 == (u32)C->bound[0]->tic && tic1 == (u32)C->bound[1]->tic && tic0 != tic1);
    CHECK(gl_scr.fp->info.ninput >= 3);       /* the colour and two sets of coordinates */
    t0 = hw_of(IR_SEM_TEXCOORD, 0);
    t1 = hw_of(IR_SEM_TEXCOORD, 1);
    CHECK(t0 >= 0 && t1 >= 0 && F.draw.n == 3);
    CHECK(F.draw.attr[0][t0][0] == 0.25f && F.draw.attr[0][t0][1] == 0.75f && F.draw.attr[0][t1][0] == -1.0f &&
          F.draw.attr[0][t1][1] == 2.0f && F.draw.attr[1][t1][0] == 0.5f && F.draw.attr[2][t1][1] == 1.5f &&
          F.draw.attr[2][t0][0] == 0.25f);
    /* each unit's coordinate array, unit 1's current coordinates when its array is off */
    G(VertexPointer)(2, GL_FLOAT, 0, vtx);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE1_ARB);
    G(TexCoordPointer)(2, GL_FLOAT, 0, tc1);
    G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    G(DrawArrays)(GL_QUADS, 0, 4);
    G(Flush)();
    CHECK(F.draw.n == 4);
    for (i = 0; i < 4; i++)
        CHECK(F.draw.attr[i][t1][0] == tc1[2 * i] && F.draw.attr[i][t1][1] == tc1[2 * i + 1] &&
              F.draw.attr[i][t0][0] == 0.25f && F.draw.attr[i][t0][1] == 0.75f);
    G(TexCoordPointer)(2, GL_FLOAT, 0, vtx);    /* unit 0's array now */
    G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE1_ARB);
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    G(DrawArrays)(GL_QUADS, 0, 4);
    G(Flush)();
    for (i = 0; i < 4; i++)
        CHECK(F.draw.attr[i][t0][0] == vtx[2 * i] && F.draw.attr[i][t1][0] == 0.5f && F.draw.attr[i][t1][1] == 1.5f);
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    G(DisableClientState)(GL_VERTEX_ARRAY);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(Disable)(GL_TEXTURE_2D);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    G(Disable)(GL_TEXTURE_2D);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ clip planes */

/* the inverse by Gauss-Jordan (not the cofactors matrix.c uses) */
static int inv_gj(const double *m, double *r)
{
    double a[4][8];
    int i, j, k;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            a[i][j] = m[j * 4 + i];     /* row i, column j of column-major m */
            a[i][4 + j] = i == j;
        }
    for (i = 0; i < 4; i++) {
        int p = i;
        double t;
        for (k = i + 1; k < 4; k++) if (fabs(a[k][i]) > fabs(a[p][i])) p = k;
        if (fabs(a[p][i]) < 1e-12) return 1;
        for (j = 0; j < 8; j++) { t = a[i][j]; a[i][j] = a[p][j]; a[p][j] = t; }
        t = a[i][i];
        for (j = 0; j < 8; j++) a[i][j] /= t;
        for (k = 0; k < 4; k++)
            if (k != i) {
                t = a[k][i];
                for (j = 0; j < 8; j++) a[k][j] -= t * a[i][j];
            }
    }
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) r[j * 4 + i] = a[i][4 + j];
    return 0;
}

static void clip_planes(void)
{
    static const GLdouble eq[6][4] = { { 1, 0, 0, 2 }, { 0, -1, 0, 3 }, { 0.5, 0.5, 0, -1 }, { 0, 0, 1, 0.25 },
                                       { -1, 2, -3, 4 }, { 0.1, 0.2, 0.3, 0.4 } };
    double mv[16], inv[16];
    GLdouble got[4];
    GLint v;
    u32 i, j, trial;
    /* a rotated, scaled, translated modelview at the calls */
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    G(Translatef)(3.0f, -2.0f, 5.0f);
    G(Rotatef)(30.0f, 0.3f, 0.5f, 0.8f);
    G(Scalef)(2.0f, 0.5f, 1.5f);
    {
        GLfloat f[16];
        G(GetFloatv)(GL_MODELVIEW_MATRIX, f);
        for (i = 0; i < 16; i++) mv[i] = f[i];
    }
    CHECK(inv_gj(mv, inv) == 0);
    for (i = 0; i < 6; i++) {
        G(ClipPlane)(GL_CLIP_PLANE0 + i, eq[i]);
        G(GetClipPlane)(GL_CLIP_PLANE0 + i, got);
        for (j = 0; j < 4; j++) {
            double want = eq[i][0] * inv[j * 4 + 0] + eq[i][1] * inv[j * 4 + 1] + eq[i][2] * inv[j * 4 + 2] +
                          eq[i][3] * inv[j * 4 + 3];
            CHECKF(fabs(got[j] - want) < 1e-4 * (1 + fabs(want)), "plane %u component %u: %f, want %f", i, j, got[j], want);
        }
    }
    CHECK(err() == GL_NO_ERROR);
    /* the plane stays what it was when the modelview changes later */
    G(LoadIdentity)();
    G(GetClipPlane)(GL_CLIP_PLANE0, got);
    CHECK(fabs(got[0] - (eq[0][0] * inv[0] + eq[0][1] * inv[1] + eq[0][2] * inv[2] + eq[0][3] * inv[3])) < 1e-4);
    /* the enables, the key, the hardware's clip distances */
    for (i = 0; i < 6; i += 2) G(Enable)(GL_CLIP_PLANE0 + i);
    CHECK(G(IsEnabled)(GL_CLIP_PLANE2) && !G(IsEnabled)(GL_CLIP_PLANE1) && err() == GL_NO_ERROR);
    {
        struct ff_d3d_state s;
        struct ffvs_key vk;
        struct ffps_key pk;
        gl_ffmap_state(C, &s);
        ff_build_keys(&s, &vk, &pk, NULL);
        CHECK(vk.clip_planes == 0x15);
    }
    G(Begin)(GL_POINTS);
    G(Vertex2f)(0, 0);
    G(End)();
    G(Flush)();
    CHECK(F.last[S3][NV50_3D_CLIP_DISTANCE_ENABLE / 4] == 0x15);
    /* the vertex program: CLIPDISTk = plane k . eye position, for vertices under another modelview */
    for (i = 0; i < 6; i++) G(Enable)(GL_CLIP_PLANE0 + i);
    G(Rotatef)(-70.0f, 1.0f, 0.0f, 0.5f);
    G(Translatef)(0.5f, 1.0f, -4.0f);
    {
        GLfloat f[16];
        G(GetFloatv)(GL_MODELVIEW_MATRIX, f);
        for (i = 0; i < 16; i++) mv[i] = f[i];
    }
    srand(3);
    for (trial = 0; trial < 50; trial++) {
        struct ff_d3d_state s;
        struct ffvs_key vk;
        struct ffps_key pk;
        struct sh_ir_module mod;
        struct sh_interp_io io;
        struct sh_diag d;
        static GLfloat k[256][4];
        double o[4], e[4];
        u32 n = 0;
        for (i = 0; i < 3; i++) o[i] = (rand() % 2001) / 100.0 - 10.0;
        o[3] = 1.0;
        for (i = 0; i < 4; i++) e[i] = mv[i] * o[0] + mv[4 + i] * o[1] + mv[8 + i] * o[2] + mv[12 + i] * o[3];
        gl_ffmap_state(C, &s);
        ff_build_keys(&s, &vk, &pk, NULL);
        CHECK(vk.clip_planes == 0x3f);
        if (sh_build_ffvs(&vk, &mod, &d) != SH_OK) {
            CHECKF(0, "ffvs: %s", d.msg);
            break;
        }
        gl_ffmap_vs_constants(C, k, 256);
        sh_interp_io_init(&io);
        io.fconst = (const float (*)[4])k;
        io.nfconst = 256;
        for (i = 0; i < mod.ninput; i++)
            if (mod.inputs[i].usage == IR_SEM_POSITION) {
                io.inputs[i][0] = (float)o[0]; io.inputs[i][1] = (float)o[1]; io.inputs[i][2] = (float)o[2];
                io.inputs[i][3] = 1.0f;
            }
        CHECK(sh_interp_run(&mod, &io, &d) == SH_OK);
        for (i = 0; i < mod.noutput; i++) {
            u32 p = mod.outputs[i].usage_index;
            double want;
            if (mod.outputs[i].usage != IR_SEM_CLIPDIST || p >= 6) continue;
            want = C->st.clip[p][0] * e[0] + C->st.clip[p][1] * e[1] + C->st.clip[p][2] * e[2] + C->st.clip[p][3] * e[3];
            CHECKF(fabs(io.outputs[i][0] - want) < 1e-3 * (1 + fabs(want)), "plane %u: distance %f, want %f", p,
                   io.outputs[i][0], want);
            n++;
        }
        CHECK(n == 6);
        ir_module_fini(&mod);
    }
    /* errors, the limit */
    G(ClipPlane)(GL_CLIP_PLANE0 + 6, eq[0]); CHECK(err() == GL_INVALID_ENUM);
    G(GetClipPlane)(GL_CLIP_PLANE0 - 1, got); CHECK(err() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    G(ClipPlane)(GL_CLIP_PLANE0, eq[0]);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION);
    G(GetIntegerv)(GL_MAX_CLIP_PLANES, &v); CHECK(v == 6 && err() == GL_NO_ERROR);   /* pending: GL_OPT_EXT_TEST */
    for (i = 0; i < 6; i++) G(Disable)(GL_CLIP_PLANE0 + i);
    G(LoadIdentity)();
}

int main(void)
{
    GLint v = 9;
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(Disable)(GL_DITHER);
    unit_state();
    two_units();
    teardown();
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    draw_both();
    clip_planes();
    CHECK(F.bad_headers == 0);
    teardown();
    /* without the option an extension's enums and a limit are there only when
     * caps.c reports them (rule 1) */
    setup_opts = 0;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    {
        int mt = gl_caps_has_ext("GL_ARB_multitexture"), add = gl_caps_has_ext("GL_EXT_texture_env_add");
        int planes = gl_caps_limit(GL_MAX_CLIP_PLANES) != NULL;
        G(GetIntegerv)(GL_ACTIVE_TEXTURE_ARB, &v);
        CHECK(mt ? err() == GL_NO_ERROR && v == GL_TEXTURE0_ARB : err() == GL_INVALID_ENUM && v == 9);
        v = 9;
        G(GetIntegerv)(GL_MAX_TEXTURE_UNITS_ARB, &v);
        CHECK(mt ? err() == GL_NO_ERROR && v >= 2 && v == (GLint)gl_units() : err() == GL_INVALID_ENUM && v == 9);
        v = 9;
        G(GetIntegerv)(GL_MAX_CLIP_PLANES, &v);
        CHECK(planes ? err() == GL_NO_ERROR && v == 6 : err() == GL_INVALID_ENUM && v == 9);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
        CHECK(err() == (add ? GL_NO_ERROR : GL_INVALID_ENUM));
    }
    teardown();
    return done("test_gl_mtex");
}
